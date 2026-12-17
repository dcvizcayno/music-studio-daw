#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <ui/Widgets.h>
#include <views/EffectEditor.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/model/Project.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

using Catch::Approx;
using namespace ms;
using namespace ms::app;
using namespace ms::ui;

namespace
{
    void savePng (const juce::Image& img, const std::filesystem::path& path)
    {
        std::filesystem::create_directories (path.parent_path());
        juce::PNGImageFormat png;
        juce::FileOutputStream out (juce::File (path.string()));
        REQUIRE (out.openedOk());
        out.setPosition (0);
        out.truncate();
        REQUIRE (png.writeImageToStream (img, out));
    }

    int countNonUniformPixels (const juce::Image& img)
    {
        const auto ref = img.getPixelAt (0, 0);
        int diff = 0;
        for (int y = 0; y < img.getHeight(); ++y)
            for (int x = 0; x < img.getWidth(); ++x)
                if (img.getPixelAt (x, y) != ref)
                    ++diff;
        return diff;
    }

    std::vector<char> readAllBytes (const std::filesystem::path& p)
    {
        std::ifstream f (p, std::ios::binary);
        REQUIRE (f.good());
        return { std::istreambuf_iterator<char> (f), std::istreambuf_iterator<char>() };
    }

    std::vector<float> renderFilterDeterministic (const std::array<float, 4>& p, double sampleRate)
    {
        auto fx = dsp::createEffect (dsp::EffectType::filter);
        REQUIRE (fx != nullptr);
        fx->prepare (sampleRate, 256);
        for (int i = 0; i < 4; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        constexpr int total = 4800;
        std::vector<float> l (total), r (total);
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / sampleRate;
            l[static_cast<size_t> (i)] = 0.25f * std::sin (2.0 * std::numbers::pi * 120.0 * t)
                                       + 0.25f * std::sin (2.0 * std::numbers::pi * 1400.0 * t)
                                       + 0.25f * std::sin (2.0 * std::numbers::pi * 4200.0 * t)
                                       + 0.20f * std::sin (2.0 * std::numbers::pi * 9600.0 * t);
            r[static_cast<size_t> (i)] = 0.22f * std::cos (2.0 * std::numbers::pi * 180.0 * t)
                                       + 0.25f * std::sin (2.0 * std::numbers::pi * 1400.0 * t + 0.4)
                                       + 0.25f * std::cos (2.0 * std::numbers::pi * 3500.0 * t)
                                       + 0.20f * std::sin (2.0 * std::numbers::pi * 11200.0 * t);
        }

        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }

        std::vector<float> out;
        out.reserve (static_cast<size_t> (total * 2));
        for (int i = 0; i < total; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        return out;
    }

    double measureSteadyStateDb (dsp::Effect& fx, double sr, double freqHz)
    {
        constexpr int settle = 24000;
        constexpr int measure = 12000;
        std::vector<float> l (settle + measure), r (settle + measure);
        constexpr float amp = 0.25f;
        for (int i = 0; i < settle + measure; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float v = amp * std::sin (2.0 * std::numbers::pi * freqHz * t);
            l[static_cast<size_t> (i)] = v;
            r[static_cast<size_t> (i)] = v;
        }
        for (int pos = 0; pos < settle + measure; pos += 256)
        {
            const int chunk = std::min (256, settle + measure - pos);
            fx.process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }
        double sumSq = 0.0;
        for (int i = settle; i < settle + measure; ++i)
            sumSq += static_cast<double> (l[static_cast<size_t> (i)]) * static_cast<double> (l[static_cast<size_t> (i)]);
        const double outRms = std::sqrt (sumSq / static_cast<double> (measure));
        const double inRms = static_cast<double> (amp) / std::sqrt (2.0);
        return 20.0 * std::log10 (std::max (1.0e-12, outRms / inRms));
    }
}

TEST_CASE ("Mr Low-pass filter v5.1 contract, complex math, presets, interactions, slope audit and captures", "[ui][mrLowPass]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    StudioLookAndFeel lnf;
    applyLook ("dusk-rose");
    lnf.applyTokens();

    // 1. Exact 4-parameter contract (IDs, order, ranges, defaults, logarithmic skew, toggle, latency)
    const auto& specs = dsp::paramSpecs (dsp::EffectType::filter);
    REQUIRE (specs.size() == 4u);
    CHECK (specs[0].id == std::string ("cutoff"));
    CHECK (specs[0].min == Approx (20.0f));
    CHECK (specs[0].max == Approx (20000.0f));
    CHECK (specs[0].defaultValue == Approx (20000.0f));
    CHECK (specs[0].logarithmic);

    CHECK (specs[1].id == std::string ("resonance"));
    CHECK (specs[1].min == Approx (0.5f));
    CHECK (specs[1].max == Approx (10.0f));
    CHECK (specs[1].defaultValue == Approx (0.7071f));
    CHECK (specs[1].logarithmic);

    CHECK (specs[2].id == std::string ("steep"));
    CHECK (specs[2].min == Approx (0.0f));
    CHECK (specs[2].max == Approx (1.0f));
    CHECK (specs[2].defaultValue == Approx (0.0f));
    CHECK (specs[2].toggle);

    CHECK (specs[3].id == std::string ("mix"));
    CHECK (specs[3].min == Approx (0.0f));
    CHECK (specs[3].max == Approx (1.0f));
    CHECK (specs[3].defaultValue == Approx (1.0f));
    CHECK_FALSE (specs[3].logarithmic);

    CHECK_FALSE (dsp::supportsSidechain (dsp::EffectType::filter));
    {
        auto fx = dsp::createEffect (dsp::EffectType::filter);
        REQUIRE (fx != nullptr);
        CHECK (fx->latencySamples() == 0);
    }

    // 2. Exact steady-state complex frequency response model & DSP agreement
    // 2a. Log-frequency axis mapping
    CHECK (EffectEditor::filterNormXToHz (0.0) == Approx (20.0));
    CHECK (EffectEditor::filterNormXToHz (0.5) == Approx (std::sqrt (20.0 * 20000.0)).margin (0.01));
    CHECK (EffectEditor::filterNormXToHz (1.0) == Approx (20000.0));
    CHECK (EffectEditor::filterHzToNormX (1400.0) == Approx (std::log10 (1400.0 / 20.0) / 3.0));
    CHECK (EffectEditor::filterNormXToHz (EffectEditor::filterHzToNormX (1400.0)) == Approx (1400.0).margin (0.01));

    // 2b. SVG Panel 1 reference: 48 kHz, 1400 Hz, Q 2.79, 12 dB/oct, 100% Mix -> +8.91 dB at cutoff
    {
        const auto r = EffectEditor::computeFilterResponse (1400.0, 1400.0, 2.79, false, 1.0, 48000.0);
        CHECK (r.effectiveCutoffHz == Approx (1400.0));
        CHECK (r.wetDb == Approx (8.912).margin (0.02));
        CHECK (r.outDb == Approx (8.912).margin (0.02));
        CHECK (EffectEditor::formatFilterGainDb (r.outDb) == "+8.9 dB");
    }

    // 2c. SVG Panel 2 reference: 48 kHz, 1400 Hz, Q 2.79, 24 dB/oct, 70% Mix -> wet +8.91 dB, out +4.37 dB (+4.4 dB)
    //     Two stages at sqrt(2.79) invert phase (-180 deg) at cutoff: (1 - 0.7) + 0.7 * (-2.79) = -1.653 -> +4.37 dB
    {
        const auto r = EffectEditor::computeFilterResponse (1400.0, 1400.0, 2.79, true, 0.70, 48000.0);
        CHECK (r.wetDb == Approx (8.912).margin (0.02));
        CHECK (r.outDb == Approx (4.365).margin (0.05));
        CHECK (EffectEditor::formatFilterGainDb (r.outDb) == "+4.4 dB");

        // Verify live fresh DSP matches modeled complex output within 0.1 dB
        auto fx = dsp::createEffect (dsp::EffectType::filter);
        fx->prepare (48000.0, 256);
        fx->setParam (0, 1400.0f);
        fx->setParam (1, 2.79f);
        fx->setParam (2, 1.0f);
        fx->setParam (3, 0.70f);
        fx->reset();
        const double measuredOutDb = measureSteadyStateDb (*fx, 48000.0, 1400.0);
        CHECK (measuredOutDb == Approx (r.outDb).margin (0.1));
    }

    // 2d. Complex phase-cancellation deep notch: 24 dB/oct, Q = 1.0, Mix = 50% -> H_wet(fc) ~ -1.0 -> H_out(fc) ~ 0
    {
        const auto r = EffectEditor::computeFilterResponse (1400.0, 1400.0, 1.0, true, 0.50, 48000.0);
        CHECK (r.wetDb == Approx (0.0).margin (0.05));
        CHECK (r.outDb < -40.0); // Deep phase cancellation notch!

        // Confirm DSP really produces that deep cancellation notch
        auto fx = dsp::createEffect (dsp::EffectType::filter);
        fx->prepare (48000.0, 256);
        fx->setParam (0, 1400.0f);
        fx->setParam (1, 1.0f);
        fx->setParam (2, 1.0f);
        fx->setParam (3, 0.50f);
        fx->reset();
        const double measuredNotchDb = measureSteadyStateDb (*fx, 48000.0, 1400.0);
        CHECK (measuredNotchDb < -40.0);
    }

    // 2e. Zero Mix -> unity output (0 dB) while Wet still shows filter attenuation
    {
        const auto r = EffectEditor::computeFilterResponse (8000.0, 1400.0, 2.79, true, 0.0, 48000.0);
        CHECK (r.outDb == Approx (0.0).margin (1.0e-6));
        CHECK (r.wetDb < -55.0); // Numeric precision preserved even below -48 dB chart clip!
    }

    // 2f. Sample rate effective cutoff clamping (0.45 * Fs): 44.1 / 48 / 88.2 / 96 / 22.05 kHz
    {
        const auto r441 = EffectEditor::computeFilterResponse (19845.0, 20000.0, 0.7071, false, 1.0, 44100.0);
        CHECK (r441.effectiveCutoffHz == Approx (19845.0));
        const auto r48 = EffectEditor::computeFilterResponse (20000.0, 20000.0, 0.7071, false, 1.0, 48000.0);
        CHECK (r48.effectiveCutoffHz == Approx (20000.0));
        const auto r882 = EffectEditor::computeFilterResponse (20000.0, 20000.0, 0.7071, false, 1.0, 88200.0);
        CHECK (r882.effectiveCutoffHz == Approx (20000.0));
        const auto r96 = EffectEditor::computeFilterResponse (20000.0, 20000.0, 0.7071, false, 1.0, 96000.0);
        CHECK (r96.effectiveCutoffHz == Approx (20000.0));
        const auto rLow = EffectEditor::computeFilterResponse (5000.0, 20000.0, 0.7071, false, 1.0, 22050.0);
        CHECK (rLow.effectiveCutoffHz == Approx (9922.5));
    }

    // 2g. Value formatting helpers
    CHECK (EffectEditor::formatFilterFrequency (185.0) == "185 Hz");
    CHECK (EffectEditor::formatFilterFrequency (1400.0) == "1.40 kHz");
    CHECK (EffectEditor::formatFilterFrequency (20000.0) == "20.00 kHz");
    CHECK (EffectEditor::formatFilterGainDb (0.0) == "0.0 dB");
    CHECK (EffectEditor::formatFilterGainDb (8.91) == "+8.9 dB");
    CHECK (EffectEditor::formatFilterGainDb (-12.04) == juce::String::fromUTF8 ("\xE2\x88\x92") + "12.0 dB");
    CHECK (EffectEditor::formatFilterParamValue (0, 20000.0) == "20.00 kHz");
    CHECK (EffectEditor::formatFilterParamValue (1, 0.7071) == "0.71");
    CHECK (EffectEditor::formatFilterParamValue (2, 0.0) == "12 dB/oct");
    CHECK (EffectEditor::formatFilterParamValue (2, 1.0) == "24 dB/oct");
    CHECK (EffectEditor::formatFilterParamValue (3, 0.70) == "70%");

    // 3. All 15 factory presets (6 Tone, 4 Space, 5 Scenes)
    const auto& presets = dsp::builtInPresets (dsp::EffectType::filter);
    REQUIRE (presets.size() == 15u);
    int tone = 0, space = 0, scenes = 0;
    for (const auto& p : presets)
    {
        if (p.group == "Tone") ++tone;
        else if (p.group == "Space") ++space;
        else if (p.group == "Scenes") ++scenes;
        const auto vals = dsp::valuesFor (dsp::EffectType::filter, p);
        REQUIRE (vals.size() == 4u);
        CHECK (vals[0] >= 20.0f);
        CHECK (vals[0] <= 20000.0f);
        CHECK (vals[1] >= 0.5f);
        CHECK (vals[1] <= 10.0f);
        CHECK ((vals[2] == 0.0f || vals[2] == 1.0f));
        CHECK (vals[3] >= 0.0f);
        CHECK (vals[3] <= 1.0f);
        const auto audio = renderFilterDeterministic ({ vals[0], vals[1], vals[2], vals[3] }, 48000.0);
        REQUIRE (std::isfinite (audio.back()));
    }
    CHECK (tone == 6);
    CHECK (space == 4);
    CHECK (scenes == 5);

    // 4. Real EffectEditor UI tests: views, hover probe, slope no-op, numeric entry, precision, graph drag, cancel, undo/redo, A/B, song recall, Looks & zoom
    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 2)
        song.mixer.resize (2);
    song.mixer[1].name = "Kick";

    const auto filterId = song.addEffect (1, "filter");
    const auto gateId   = song.addEffect (1, "gate");
    const auto compId   = song.addEffect (1, "compressor");
    const auto eqId     = song.addEffect (1, "eq");
    REQUIRE (filterId != model::invalidId);
    studio.changed();

    EffectEditor ed (studio, filterId);
    ed.setLookAndFeel (&lnf);
    ed.setSize (960, 508);
    CHECK (ed.visiblePrimaryControlCount() == 4);
    CHECK (ed.controlsDrawerParamCount() == 4);

    auto paramOrDef = [&] (const char* id, float def) -> float
    {
        const auto* e = studio.project().findEffect (filterId);
        REQUIRE (e != nullptr);
        const auto it = e->params.find (id);
        return it != e->params.end() ? it->second : def;
    };

    // Real factory defaults preserved (NOT overwritten by screenshot pose!)
    CHECK (paramOrDef ("cutoff", 20000.0f) == Approx (20000.0f));
    CHECK (paramOrDef ("resonance", 0.7071f) == Approx (0.7071f).margin (1.0e-5f));
    CHECK (paramOrDef ("steep", 0.0f) == Approx (0.0f));
    CHECK (paramOrDef ("mix", 1.0f) == Approx (1.0f));

    // Controls drawer open/close
    ed.setControlsDrawerOpen (true);
    CHECK (ed.isControlsDrawerOpen());
    ed.setControlsDrawerOpen (false);
    CHECK_FALSE (ed.isControlsDrawerOpen());

    // View mode tabs (Output / Wet / Both) & Hover Probe MUST NEVER mutate params or dirty preset
    const auto paramsBeforeDisplay = studio.project().findEffect (filterId)->params;
    const auto presetBeforeDisplay = ed.currentPresetLabel();
    ed.setFilterViewMode (1);
    CHECK (ed.filterViewMode() == 1);
    ed.setFilterViewMode (2);
    CHECK (ed.filterViewMode() == 2);
    ed.setFilterViewMode (0);
    CHECK (ed.filterViewMode() == 0);
    ed.setFilterHoverProbeHz (2500.0);
    REQUIRE (ed.filterHoverProbeHz().has_value());
    CHECK (*ed.filterHoverProbeHz() == Approx (2500.0));
    ed.setFilterHoverProbeHz (std::nullopt);
    CHECK_FALSE (ed.filterHoverProbeHz().has_value());
    CHECK (studio.project().findEffect (filterId)->params == paramsBeforeDisplay);
    CHECK (ed.currentPresetLabel() == presetBeforeDisplay);

    // Slope selector: clicking ALREADY active slope (12 dB/oct) is a strict no-op (no undo step!)
    CHECK_FALSE (studio.canUndo());
    ed.setFilterSlope (false);
    CHECK_FALSE (studio.canUndo());
    CHECK (paramOrDef ("steep", 0.0f) == Approx (0.0f));

    // Switching to 24 dB/oct creates 1 undo step, clicking 24 again is a no-op
    ed.setFilterSlope (true);
    CHECK (studio.canUndo());
    CHECK (paramOrDef ("steep", 0.0f) == Approx (1.0f));
    ed.setFilterSlope (true);
    studio.undo();
    CHECK (paramOrDef ("steep", 0.0f) == Approx (0.0f));
    studio.redo();
    CHECK (paramOrDef ("steep", 0.0f) == Approx (1.0f));

    // Direct numeric entry for all 4 parameters + precision preservation + invalid rejection
    REQUIRE (ed.commitFilterValueText (0, "1.4 kHz"));
    CHECK (paramOrDef ("cutoff", 20000.0f) == Approx (1400.0f));
    REQUIRE (ed.commitFilterValueText (0, "850 Hz"));
    CHECK (paramOrDef ("cutoff", 20000.0f) == Approx (850.0f));
    REQUIRE (ed.commitFilterValueText (0, "1400"));
    CHECK (paramOrDef ("cutoff", 20000.0f) == Approx (1400.0f));
    REQUIRE (ed.commitFilterValueText (1, "0.7071"));
    CHECK (paramOrDef ("resonance", 0.7071f) == Approx (0.7071f).margin (1.0e-5f)); // Exact precision retained!
    REQUIRE (ed.commitFilterValueText (1, "2.79"));
    CHECK (paramOrDef ("resonance", 0.7071f) == Approx (2.79f));
    REQUIRE (ed.commitFilterValueText (3, "70%"));
    CHECK (paramOrDef ("mix", 1.0f) == Approx (0.70f));
    REQUIRE (ed.commitFilterValueText (3, "100"));
    CHECK (paramOrDef ("mix", 1.0f) == Approx (1.0f));
    REQUIRE (ed.commitFilterValueText (2, "12"));
    CHECK (paramOrDef ("steep", 0.0f) == Approx (0.0f));
    CHECK_FALSE (ed.commitFilterValueText (0, "not-a-number"));
    CHECK_FALSE (ed.commitFilterValueText (1, ""));
    CHECK_FALSE (ed.commitFilterValueText (3, "abc"));

    // Graph drag: down on empty plot sets Cutoff immediately WITHOUT jumping Resonance!
    const float resoBeforeClick = paramOrDef ("resonance", 0.7071f);
    ed.beginFilterGraphDrag (0.5f, 0.2f, false); // midpoint ~ 632.46 Hz, far from 1400 Hz node
    CHECK (ed.isFilterGraphDragging());
    CHECK (paramOrDef ("cutoff", 20000.0f) == Approx (632.4555f).margin (0.2f));
    CHECK (paramOrDef ("resonance", 0.7071f) == Approx (resoBeforeClick).margin (1.0e-5f)); // Q did NOT jump!

    // Moving vertically upward increases Resonance; Escape restores BOTH original Cutoff & Resonance!
    ed.updateFilterGraphDrag (0.6f, 0.05f);
    CHECK (paramOrDef ("cutoff", 20000.0f) > 1000.0f);
    CHECK (paramOrDef ("resonance", 0.7071f) > resoBeforeClick);
    ed.endFilterGraphDrag (true); // Escape cancels both
    CHECK_FALSE (ed.isFilterGraphDragging());
    CHECK (paramOrDef ("cutoff", 20000.0f) == Approx (1400.0f).margin (0.1f));
    CHECK (paramOrDef ("resonance", 0.7071f) == Approx (resoBeforeClick).margin (1.0e-5f));

    // Committed graph drag creates ONE undo checkpoint that restores BOTH Cutoff & Resonance
    ed.beginFilterGraphDrag (static_cast<float> (EffectEditor::filterHzToNormX (1400.0)), 0.5f, false);
    ed.updateFilterGraphDrag (static_cast<float> (EffectEditor::filterHzToNormX (1400.0)) + 0.15f, 0.30f);
    ed.endFilterGraphDrag (false);
    const float committedCutoff = paramOrDef ("cutoff", 20000.0f);
    const float committedReso = paramOrDef ("resonance", 0.7071f);
    CHECK (committedCutoff > 2500.0f);
    CHECK (committedReso > 3.5f);
    studio.undo();
    CHECK (paramOrDef ("cutoff", 20000.0f) == Approx (1400.0f).margin (0.1f));
    CHECK (paramOrDef ("resonance", 0.7071f) == Approx (2.79f).margin (1.0e-4f));
    studio.redo();
    CHECK (paramOrDef ("cutoff", 20000.0f) == Approx (committedCutoff).margin (0.1f));
    CHECK (paramOrDef ("resonance", 0.7071f) == Approx (committedReso).margin (1.0e-4f));

    // Shift fine drag adjusts much more finely than normal drag
    REQUIRE (ed.commitFilterValueText (0, "1000"));
    REQUIRE (ed.commitFilterValueText (1, "2.00"));
    ed.beginFilterGraphDrag (static_cast<float> (EffectEditor::filterHzToNormX (1000.0)), 0.5f, true);
    ed.updateFilterGraphDrag (static_cast<float> (EffectEditor::filterHzToNormX (1000.0)) + 0.10f, 0.40f);
    const float fineCutoff = paramOrDef ("cutoff", 20000.0f);
    const float fineReso = paramOrDef ("resonance", 0.7071f);
    ed.endFilterGraphDrag (false);
    CHECK (fineCutoff > 1000.0f);
    CHECK (fineCutoff < 1200.0f); // 1000 * 1000^(0.10*0.2) = 1148 Hz
    CHECK (fineReso > 2.0f);
    CHECK (fineReso < 2.3f);

    // A/B banks stay independent, copy both ways, restore active bank preserves opposite bank & bypass
    REQUIRE (ed.commitFilterValueText (0, "1400"));
    REQUIRE (ed.commitFilterValueText (1, "2.79"));
    ed.setFilterSlope (false);
    REQUIRE (ed.commitFilterValueText (3, "100%"));
    ed.selectBank (1);
    REQUIRE (ed.commitFilterValueText (0, "625"));
    REQUIRE (ed.commitFilterValueText (1, "1.85"));
    ed.setFilterSlope (true);
    REQUIRE (ed.commitFilterValueText (3, "70%"));
    ed.selectBank (0);
    CHECK (paramOrDef ("cutoff", 20000.0f) == Approx (1400.0f));
    CHECK (paramOrDef ("steep", 0.0f) == Approx (0.0f));
    ed.copyActiveBankToOther(); // A -> B
    ed.selectBank (1);
    CHECK (paramOrDef ("cutoff", 20000.0f) == Approx (1400.0f));
    ed.restoreActiveBankToPreset();
    CHECK (paramOrDef ("cutoff", 20000.0f) == Approx (20000.0f));
    CHECK (paramOrDef ("resonance", 0.7071f) == Approx (0.7071f).margin (1.0e-5f));
    ed.selectBank (0);
    CHECK (paramOrDef ("cutoff", 20000.0f) == Approx (1400.0f)); // Bank A preserved!

    // Song recall round-trip preserves exact 4 parameters including 0.7071f resonance
    {
        if (auto* e = studio.project().findEffect (filterId))
        {
            e->params["cutoff"] = 3800.0f;
            e->params["resonance"] = 0.7071f;
            e->params["steep"] = 1.0f;
            e->params["mix"] = 0.72f;
        }
        const auto json = projectToJson (studio.project());
        model::Project reloaded;
        REQUIRE (projectFromJson (json, reloaded).ok());
        REQUIRE (reloaded.mixer.size() > 1u);
        const model::Effect* reloadedFx = nullptr;
        for (const auto& fx : reloaded.mixer[1].effects)
            if (fx.type == "filter")
                reloadedFx = &fx;
        REQUIRE (reloadedFx != nullptr);
        CHECK (reloadedFx->params.at ("cutoff") == Approx (3800.0f));
        CHECK (reloadedFx->params.at ("resonance") == Approx (0.7071f).margin (1.0e-5f));
        CHECK (reloadedFx->params.at ("steep") == Approx (1.0f));
        CHECK (reloadedFx->params.at ("mix") == Approx (0.72f));
    }

    // Cycling all 14 built-in Looks & Zoom 50%..200% must NEVER mutate any parameter
    const auto paramsBeforeLooks = studio.project().findEffect (filterId)->params;
    for (const auto& lk : factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        ed.sendLookAndFeelChange();
        const auto snap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 10000);
    }
    for (const float sc : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
    {
        ed.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (508.0f * sc));
        CHECK (ed.currentScale() == Approx (sc).margin (0.01f));
        const auto snap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 5000);
    }
    CHECK (studio.project().findEffect (filterId)->params == paramsBeforeLooks);
    ed.setSize (960, 508);

    // 5. Capture artifacts, CPU cost check, slope-refresh report & bit-exact baseline parity check
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRLOWPASS_CAPTURE_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (capDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        // Contract
        {
            std::ofstream cf (outDir / "contract.txt", std::ios::binary);
            cf << "effect=filter\n";
            cf << "supportsSidechain=" << (dsp::supportsSidechain (dsp::EffectType::filter) ? 1 : 0) << "\n";
            auto fx = dsp::createEffect (dsp::EffectType::filter);
            cf << "latencySamples=" << fx->latencySamples() << "\n";
            for (size_t i = 0; i < specs.size(); ++i)
            {
                cf << i << "|" << specs[i].id << "|" << specs[i].name << "|" << specs[i].unit
                   << "|" << specs[i].min << "|" << specs[i].max << "|" << specs[i].defaultValue
                   << "|" << (specs[i].logarithmic ? 1 : 0) << "|" << (specs[i].toggle ? 1 : 0)
                   << "|" << (specs[i].choices ? specs[i].choices : "") << "\n";
            }
            cf << "presets=" << presets.size() << "\n";
            for (const auto& p : presets)
            {
                const auto vals = dsp::valuesFor (dsp::EffectType::filter, p);
                cf << p.id << "|" << p.name << "|" << p.group;
                for (float v : vals)
                    cf << "|" << v;
                cf << "\n";
            }
        }

        // Deterministic audio
        {
            std::vector<float> allAudio;
            auto append = [&] (const std::vector<float>& v) { allAudio.insert (allAudio.end(), v.begin(), v.end()); };
            append (renderFilterDeterministic ({ 20000.0f, 0.7071f, 0.0f, 1.0f }, 48000.0));
            append (renderFilterDeterministic ({ 1400.0f, 2.79f, 0.0f, 1.0f }, 48000.0));
            append (renderFilterDeterministic ({ 1400.0f, 2.79f, 1.0f, 0.70f }, 48000.0));
            append (renderFilterDeterministic ({ 20.0f, 0.5f, 0.0f, 0.0f }, 48000.0));
            append (renderFilterDeterministic ({ 20000.0f, 10.0f, 1.0f, 1.0f }, 48000.0));
            append (renderFilterDeterministic ({ 1400.0f, 2.79f, 0.0f, 0.50f }, 48000.0));
            append (renderFilterDeterministic ({ 1400.0f, 2.79f, 1.0f, 0.50f }, 48000.0));
            append (renderFilterDeterministic ({ 20000.0f, 2.79f, 0.0f, 1.0f }, 44100.0));
            append (renderFilterDeterministic ({ 1400.0f, 2.79f, 1.0f, 0.70f }, 88200.0));
            append (renderFilterDeterministic ({ 1400.0f, 2.79f, 1.0f, 0.70f }, 96000.0));
            for (const auto& p : presets)
            {
                const auto vals = dsp::valuesFor (dsp::EffectType::filter, p);
                append (renderFilterDeterministic ({ vals[0], vals[1], vals[2], vals[3] }, 48000.0));
            }
            std::ofstream af (outDir / "audio_mrlowpass.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (allAudio.data()),
                      static_cast<std::streamsize> (allAudio.size() * sizeof (float)));
        }

        // Separate DSP slope-only coefficient refresh audit (read-only measurement)
        {
            std::ofstream sf (outDir / "slope_refresh_finding.txt", std::ios::binary);
            sf << std::fixed << std::setprecision (3);
            const std::array<double, 4> testFreqs { 1000.0, 1400.0, 2000.0, 4000.0 };
            for (int dir = 0; dir < 2; ++dir)
            {
                const float startSteep = dir == 0 ? 0.0f : 1.0f;
                const float destSteep  = dir == 0 ? 1.0f : 0.0f;
                sf << (dir == 0 ? "Direction: 12 -> 24 dB/oct" : "Direction: 24 -> 12 dB/oct") << "\n";
                for (double f : testFreqs)
                {
                    auto fresh = dsp::createEffect (dsp::EffectType::filter);
                    fresh->prepare (48000.0, 256);
                    fresh->setParam (0, 1400.0f);
                    fresh->setParam (1, 2.79f);
                    fresh->setParam (2, destSteep);
                    fresh->setParam (3, 1.0f);
                    fresh->reset();
                    const double freshDb = measureSteadyStateDb (*fresh, 48000.0, f);

                    auto switched = dsp::createEffect (dsp::EffectType::filter);
                    switched->prepare (48000.0, 256);
                    switched->setParam (0, 1400.0f);
                    switched->setParam (1, 2.79f);
                    switched->setParam (2, startSteep);
                    switched->setParam (3, 1.0f);
                    switched->reset();
                    (void) measureSteadyStateDb (*switched, 48000.0, f);
                    switched->setParam (2, destSteep);
                    const double switchedDb = measureSteadyStateDb (*switched, 48000.0, f);
                    sf << "  freq=" << f << " Hz: fresh=" << freshDb << " dB, switched=" << switchedDb
                       << " dB, delta=" << (switchedDb - freshDb) << " dB\n";
                }
            }
        }

        // CPU cost benchmark: DSP closed vs DSP + editor repaints open (cached paths into reused framebuffer)
        {
            auto fx = dsp::createEffect (dsp::EffectType::filter);
            fx->prepare (48000.0, 256);
            fx->setParam (0, 1400.0f);
            fx->setParam (1, 2.79f);
            fx->setParam (2, 1.0f);
            fx->setParam (3, 0.70f);
            fx->reset();
            std::vector<float> l (256, 0.1f), r (256, 0.1f);
            const auto t0 = std::chrono::steady_clock::now();
            for (int b = 0; b < 375; ++b) // 2.0 s of audio at 48 kHz
                fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
            const auto t1 = std::chrono::steady_clock::now();

            ed.setSize (960, 508);
            ed.setFilterViewMode (2);
            juce::Image fb (juce::Image::ARGB, 960, 508, true);
            {
                juce::Graphics wg (fb);
                ed.paintEntireComponent (wg, false); // warm caches
            }
            const auto t2 = std::chrono::steady_clock::now();
            for (int f = 0; f < 60; ++f)
            {
                juce::Graphics g (fb);
                ed.paintEntireComponent (g, false);
            }
            const auto t3 = std::chrono::steady_clock::now();

            const double dspMs = std::chrono::duration<double, std::milli> (t1 - t0).count();
            const double uiPaintMs = std::chrono::duration<double, std::milli> (t3 - t2).count();
            std::ofstream cf (outDir / "cpu_timing.txt", std::ios::binary);
            cf << std::fixed << std::setprecision (3);
            cf << "dsp_closed_2s_audio_ms=" << dspMs << "\n";
            cf << "dsp_closed_cpu_pct=" << (dspMs / 2000.0 * 100.0) << "\n";
            cf << "ui_open_60_cached_paints_ms=" << uiPaintMs << "\n";
            cf << "ui_open_per_frame_ms=" << (uiPaintMs / 60.0) << "\n";
            cf << "dsp_plus_ui_open_2s_ms=" << (dspMs + uiPaintMs) << "\n";
        }

        auto setPose = [&] (float cutoff, float reso, float steep, float mix, bool bypassed)
        {
            if (auto* e = studio.project().findEffect (filterId))
            {
                e->params["cutoff"] = cutoff;
                e->params["resonance"] = reso;
                e->params["steep"] = steep;
                e->params["mix"] = mix;
                e->bypassed = bypassed;
            }
            studio.changed();
        };

        // 1. Default state (Dusk Rose, 48 kHz, real defaults: 20 kHz, Q 0.7071, 12 dB/oct, 100% Mix, Output)
        applyLook ("dusk-rose");
        lnf.applyTokens();
        ed.setFilterPreviewSampleRate (48000.0);
        ed.setFilterHoverProbeHz (std::nullopt);
        ed.selectBank (0);
        ed.setFilterViewMode (0);
        if (auto* e = studio.project().findEffect (filterId))
        {
            e->params.clear();
            e->bypassed = false;
        }
        studio.changed();
        ed.setSize (960, 508);
        ed.sendLookAndFeelChange();
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "actual-01-default.png");

        // 2. Target Panel 1 exact match (Dusk Rose, 48 kHz, 1400 Hz, Q 2.79, 12 dB/oct, 100% Mix, Output)
        setPose (1400.0f, 2.79f, 0.0f, 1.0f, false);
        ed.setFilterViewMode (0);
        ed.sendLookAndFeelChange();
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "actual-01-target-panel1-dusk-rose.png");

        // 3. Target Panel 2 exact match (Afterglow, 48 kHz, 1400 Hz, Q 2.79, 24 dB/oct, 70% Mix, Both, Bank B)
        applyLook ("afterglow");
        lnf.applyTokens();
        ed.selectBank (1);
        setPose (1400.0f, 2.79f, 1.0f, 0.70f, false);
        ed.setFilterViewMode (2);
        ed.sendLookAndFeelChange();
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "actual-02-custom-1400hz.png");

        // 4. Both view in Dusk Rose (1400 Hz, Q 2.79, 24 dB/oct, 70% Mix, Both)
        applyLook ("dusk-rose");
        lnf.applyTokens();
        ed.selectBank (0);
        setPose (1400.0f, 2.79f, 1.0f, 0.70f, false);
        ed.setFilterViewMode (2);
        ed.sendLookAndFeelChange();
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "actual-both-view.png");

        // 5. Wet view in Dusk Rose (1400 Hz, Q 2.79, 24 dB/oct, 70% Mix, Wet)
        ed.setFilterViewMode (1);
        ed.sendLookAndFeelChange();
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "actual-wet-view.png");

        // 6. Hover probe state (Dusk Rose, 1400 Hz, Q 2.79, 12 dB/oct, 100% Mix, Output, Probe at 2500 Hz)
        setPose (1400.0f, 2.79f, 0.0f, 1.0f, false);
        ed.setFilterViewMode (0);
        ed.setFilterHoverProbeHz (2500.0);
        ed.sendLookAndFeelChange();
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "actual-hover-probe.png");
        ed.setFilterHoverProbeHz (std::nullopt);

        // 7. Paper Atelier light Look (1400 Hz, Q 2.79, 24 dB/oct, 70% Mix, Both)
        applyLook ("paper-atelier");
        lnf.applyTokens();
        setPose (1400.0f, 2.79f, 1.0f, 0.70f, false);
        ed.setFilterViewMode (2);
        ed.sendLookAndFeelChange();
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "actual-paper-atelier.png");

        // 8. High Contrast Look (1400 Hz, Q 2.79, 24 dB/oct, 70% Mix, Both)
        applyLook ("high-contrast");
        lnf.applyTokens();
        ed.sendLookAndFeelChange();
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "actual-high-contrast.png");

        // 9. Compact 50% scale (480 x 254, Dusk Rose, 1400 Hz, Q 2.79, 12 dB/oct, 100% Mix)
        applyLook ("dusk-rose");
        lnf.applyTokens();
        setPose (1400.0f, 2.79f, 0.0f, 1.0f, false);
        ed.setFilterViewMode (0);
        ed.setSize (480, 254);
        ed.sendLookAndFeelChange();
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "actual-50pct.png");
        ed.setSize (960, 508);

        // 10. Bypassed state (Dusk Rose, flat unity curve, preserved settings)
        setPose (1400.0f, 2.79f, 0.0f, 1.0f, true);
        ed.setFilterViewMode (0);
        ed.sendLookAndFeelChange();
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "actual-bypassed.png");

        // 11. 44.1 kHz sample-rate effective cutoff clamping (requested 20 kHz -> effective 19.85 kHz)
        setPose (20000.0f, 2.79f, 0.0f, 1.0f, false);
        ed.setFilterPreviewSampleRate (44100.0);
        ed.sendLookAndFeelChange();
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "actual-44k1-clamp.png");
        ed.setFilterPreviewSampleRate (std::nullopt);

        // 12. Shared sibling regression captures (MUST match baseline bit-for-bit!)
        applyLook ("dusk-rose");
        lnf.applyTokens();
        auto captureSibling = [&] (model::Id id, const char* filename)
        {
            EffectEditor sib (studio, id);
            sib.setLookAndFeel (&lnf);
            sib.setSize (960, 508);
            sib.sendLookAndFeelChange();
            const auto snap = sib.createComponentSnapshot (sib.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 10000);
            savePng (snap, outDir / filename);
            sib.setLookAndFeel (nullptr);
        };
        captureSibling (gateId, "after-shared-gate.png");
        captureSibling (compId, "after-shared-compressor.png");
        captureSibling (eqId, "after-shared-eq.png");

        // 13. Bit-exact parity check against baseline if MS_MRLOWPASS_BASELINE_DIR is provided
        const auto baseDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRLOWPASS_BASELINE_DIR", "");
        if (baseDirStr.isNotEmpty())
        {
            const std::filesystem::path baseDir (baseDirStr.toStdString());
            CHECK (readAllBytes (outDir / "audio_mrlowpass.f32") == readAllBytes (baseDir / "audio_mrlowpass.f32"));
            CHECK (readAllBytes (outDir / "contract.txt") == readAllBytes (baseDir / "contract.txt"));
            CHECK (readAllBytes (outDir / "after-shared-gate.png") == readAllBytes (baseDir / "before-shared-gate.png"));
            CHECK (readAllBytes (outDir / "after-shared-compressor.png") == readAllBytes (baseDir / "before-shared-compressor.png"));
            CHECK (readAllBytes (outDir / "after-shared-eq.png") == readAllBytes (baseDir / "before-shared-eq.png"));
        }
    }

    ed.setLookAndFeel (nullptr);
    applyLook (savedLookBefore);
}
