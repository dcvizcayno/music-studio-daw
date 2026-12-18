#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ThemeManager.h>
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
#include <complex>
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

    int countDifferentPixels (const juce::Image& a, const juce::Image& b)
    {
        if (a.getWidth() != b.getWidth() || a.getHeight() != b.getHeight())
            return std::max (a.getWidth() * a.getHeight(), b.getWidth() * b.getHeight());
        int diff = 0;
        for (int y = 0; y < a.getHeight(); ++y)
            for (int x = 0; x < a.getWidth(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                    ++diff;
        return diff;
    }

    std::vector<float> renderPhaserCase (const std::array<float, 5>& p, double sampleRate, bool silentInput = false)
    {
        auto fx = dsp::createEffect (dsp::EffectType::phaser);
        REQUIRE (fx != nullptr);
        fx->prepare (sampleRate, 256);
        for (int i = 0; i < 5; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        constexpr int total = 4800;
        std::vector<float> l (total, 0.0f), r (total, 0.0f);
        if (! silentInput)
        {
            for (int i = 0; i < total; ++i)
            {
                const double t = static_cast<double> (i) / sampleRate;
                l[static_cast<size_t> (i)] = 0.22f * std::sin (2.0 * std::numbers::pi * 165.0 * t)
                                           + 0.22f * std::sin (2.0 * std::numbers::pi * 660.0 * t)
                                           + 0.22f * std::sin (2.0 * std::numbers::pi * 1980.0 * t)
                                           + 0.18f * std::sin (2.0 * std::numbers::pi * 5400.0 * t);
                r[static_cast<size_t> (i)] = 0.20f * std::cos (2.0 * std::numbers::pi * 220.0 * t)
                                           + 0.22f * std::sin (2.0 * std::numbers::pi * 780.0 * t + 0.35)
                                           + 0.22f * std::cos (2.0 * std::numbers::pi * 2400.0 * t)
                                           + 0.18f * std::sin (2.0 * std::numbers::pi * 6800.0 * t);
            }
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

    std::vector<float> buildPhaserAudioSuite()
    {
        std::vector<float> all;
        auto append = [&] (const std::vector<float>& v) { all.insert (all.end(), v.begin(), v.end()); };

        append (renderPhaserCase ({ 0.40f, 0.70f, 700.0f, 0.50f, 0.50f }, 48000.0));
        for (const auto& preset : dsp::builtInPresets (dsp::EffectType::phaser))
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::phaser, preset);
            REQUIRE (vals.size() == 5u);
            append (renderPhaserCase ({ vals[0], vals[1], vals[2], vals[3], vals[4] }, 48000.0));
        }
        append (renderPhaserCase ({ 5.86f, 0.66f, 1910.0f, 0.74f, 0.00f }, 48000.0));
        append (renderPhaserCase ({ 5.86f, 0.66f, 1910.0f, 0.74f, 0.76f }, 48000.0));
        append (renderPhaserCase ({ 5.86f, 0.66f, 1910.0f, 0.74f, 1.00f }, 48000.0));
        append (renderPhaserCase ({ 0.40f, 0.70f, 700.0f, 0.00f, 0.50f }, 48000.0));
        append (renderPhaserCase ({ 0.40f, 0.70f, 700.0f, 0.95f, 0.50f }, 48000.0));
        append (renderPhaserCase ({ 0.40f, 0.00f, 700.0f, 0.50f, 0.50f }, 48000.0));
        append (renderPhaserCase ({ 0.40f, 1.00f, 700.0f, 0.50f, 0.50f }, 48000.0));
        append (renderPhaserCase ({ 5.86f, 0.66f, 1910.0f, 0.74f, 0.76f }, 44100.0));
        append (renderPhaserCase ({ 5.86f, 0.66f, 1910.0f, 0.74f, 0.76f }, 96000.0));
        append (renderPhaserCase ({ 5.86f, 0.66f, 1910.0f, 0.74f, 0.76f }, 48000.0, true));
        return all;
    }

    double measureImpulseResponseDb (double sr, double centreHz, double fb, double mix, double freqHz)
    {
        auto fx = dsp::createEffect (dsp::EffectType::phaser);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        fx->setParam (0, 0.40f);
        fx->setParam (1, 0.0f); // Depth 0 -> stationary fixed-coefficient all-pass chain
        fx->setParam (2, static_cast<float> (centreHz));
        fx->setParam (3, static_cast<float> (fb));
        fx->setParam (4, static_cast<float> (mix));
        fx->reset();

        // Warm up glides with silence so mixGlide and fbGlide settle cleanly
        {
            std::vector<float> zL (4096, 0.0f), zR (4096, 0.0f);
            for (int pos = 0; pos < 4096; pos += 256)
                fx->process (zL.data() + pos, zR.data() + pos, 256, nullptr, nullptr, 120.0);
        }

        constexpr int irLen = 8192;
        std::vector<float> l (irLen, 0.0f), r (irLen, 0.0f);
        l[0] = 1.0f;
        r[0] = 1.0f;
        for (int pos = 0; pos < irLen; pos += 256)
            fx->process (l.data() + pos, r.data() + pos, 256, nullptr, nullptr, 120.0);

        // At Depth 0 both stereo channels must coincide
        for (int i = 0; i < irLen; ++i)
            REQUIRE (l[static_cast<size_t> (i)] == Approx (r[static_cast<size_t> (i)]).margin (1.0e-6f));

        // Exact DTFT at freqHz
        const double w = 2.0 * std::numbers::pi * freqHz / sr;
        std::complex<double> sum (0.0, 0.0);
        for (int n = 0; n < irLen; ++n)
        {
            const double ang = -w * static_cast<double> (n);
            sum += static_cast<double> (l[static_cast<size_t> (n)]) * std::complex<double> (std::cos (ang), std::sin (ang));
        }
        return 20.0 * std::log10 (std::max (std::abs (sum), 1.0e-6));
    }
}

TEST_CASE ("Mr Phaser v5.1 contract, 6-stage math, presets, interactions, Looks, isolation and captures", "[ui][mrPhaser]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    StudioLookAndFeel lnf;
    applyLook ("moss-signal");
    lnf.applyTokens();

    // 1. Exact 5-parameter contract (IDs, order, ranges, defaults, log flags, latency, sidechain)
    const auto& specs = dsp::paramSpecs (dsp::EffectType::phaser);
    REQUIRE (specs.size() == 5u);
    CHECK (specs[0].id == std::string ("rate"));
    CHECK (specs[0].min == Approx (0.02f));
    CHECK (specs[0].max == Approx (8.0f));
    CHECK (specs[0].defaultValue == Approx (0.4f));
    CHECK (specs[0].logarithmic);

    CHECK (specs[1].id == std::string ("depth"));
    CHECK (specs[1].min == Approx (0.0f));
    CHECK (specs[1].max == Approx (1.0f));
    CHECK (specs[1].defaultValue == Approx (0.7f));
    CHECK_FALSE (specs[1].logarithmic);

    CHECK (specs[2].id == std::string ("centre"));
    CHECK (specs[2].min == Approx (100.0f));
    CHECK (specs[2].max == Approx (4000.0f));
    CHECK (specs[2].defaultValue == Approx (700.0f));
    CHECK (specs[2].logarithmic);

    CHECK (specs[3].id == std::string ("feedback"));
    CHECK (specs[3].min == Approx (0.0f));
    CHECK (specs[3].max == Approx (0.95f));
    CHECK (specs[3].defaultValue == Approx (0.5f));
    CHECK_FALSE (specs[3].logarithmic);

    CHECK (specs[4].id == std::string ("mix"));
    CHECK (specs[4].min == Approx (0.0f));
    CHECK (specs[4].max == Approx (1.0f));
    CHECK (specs[4].defaultValue == Approx (0.5f));
    CHECK_FALSE (specs[4].logarithmic);

    CHECK_FALSE (dsp::supportsSidechain (dsp::EffectType::phaser));
    {
        auto fx = dsp::createEffect (dsp::EffectType::phaser);
        REQUIRE (fx != nullptr);
        CHECK (fx->latencySamples() == 0);
    }

    // 2. Factory preset bank integrity (20 named presets across Guitar/Keys/Rhythm/Texture)
    const auto& presets = dsp::builtInPresets (dsp::EffectType::phaser);
    REQUIRE (presets.size() == 20u);
    int nGuitar = 0, nKeys = 0, nRhythm = 0, nTexture = 0;
    for (const auto& p : presets)
    {
        const auto vals = dsp::valuesFor (dsp::EffectType::phaser, p);
        REQUIRE (vals.size() == 5u);
        for (size_t i = 0; i < 5u; ++i)
        {
            CHECK (vals[i] >= specs[i].min);
            CHECK (vals[i] <= specs[i].max);
        }
        if (p.group == "Guitar") ++nGuitar;
        else if (p.group == "Keys") ++nKeys;
        else if (p.group == "Rhythm") ++nRhythm;
        else if (p.group == "Texture") ++nTexture;
    }
    CHECK (nGuitar == 7);
    CHECK (nKeys == 5);
    CHECK (nRhythm == 4);
    CHECK (nTexture == 4);

    // 3. Exact 6-stage all-pass + 1-sample feedback transfer function & Mix law verification
    CHECK (EffectEditor::phaserNormXToHz (0.0) == Approx (20.0));
    CHECK (EffectEditor::phaserNormXToHz (0.5) == Approx (std::sqrt (20.0 * 20000.0)).margin (0.01));
    CHECK (EffectEditor::phaserNormXToHz (1.0) == Approx (20000.0));
    CHECK (EffectEditor::phaserNormXToHz (EffectEditor::phaserHzToNormX (1910.0)) == Approx (1910.0).margin (0.01));

    // Mix law strings
    CHECK (EffectEditor::formatPhaserMixBreakdown (0.00) == "100% dry / 0% wet");
    CHECK (EffectEditor::formatPhaserMixBreakdown (0.50) == "75% dry / 25% wet");
    CHECK (EffectEditor::formatPhaserMixBreakdown (0.76) == "62% dry / 38% wet");
    CHECK (EffectEditor::formatPhaserMixBreakdown (1.00) == "50% dry / 50% wet");
    CHECK (EffectEditor::formatPhaserMixBreakdown (0.39) == "80.5% dry / 19.5% wet");
    CHECK (EffectEditor::formatPhaserCycleDuration (5.86, false) == "Cycle 0.171 s");
    CHECK (EffectEditor::formatPhaserCycleDuration (0.40, false) == "Cycle 2.500 s");
    CHECK (EffectEditor::formatPhaserCycleDuration (0.05, false) == "Cycle 20.000 s");
    CHECK (EffectEditor::formatPhaserCycleDuration (0.13, true) == "Bypassed");

    // +90 deg quadrature LFO relationship (Frame 02: Default, phase 0.75 -> L at bottom of range ~265 Hz, R at 700 Hz)
    {
        const double lHz = EffectEditor::phaserSweepHz (700.0, 0.70, 0.75, 0, 48000.0);
        const double rHz = EffectEditor::phaserSweepHz (700.0, 0.70, 0.75, 1, 48000.0);
        CHECK (lHz == Approx (700.0 * std::pow (2.0, -1.4)).margin (0.05));
        CHECK (EffectEditor::formatPhaserFrequency (lHz) == "265 Hz");
        CHECK (rHz == Approx (700.0).margin (0.05));
        CHECK (EffectEditor::formatPhaserFrequency (rHz) == "700 Hz");
    }

    // High-depth upper frequency clamp (<= 0.45 * Fs)
    CHECK (EffectEditor::phaserSweepHz (4000.0, 1.0, 0.25, 0, 44100.0) <= 0.45 * 44100.0 + 1.0e-6);
    CHECK (EffectEditor::phaserSweepHz (4000.0, 1.0, 0.25, 0, 48000.0) <= 0.45 * 48000.0 + 1.0e-6);

    // Zero Mix -> exact 0.0 dB flat response; Phase view remains meaningful and independent of feedback/mix
    for (double f : { 40.0, 200.0, 760.0, 2500.0, 12000.0 })
    {
        const auto pMix0 = EffectEditor::computePhaserPoint (f, 760.0, 0.60, 0.74, 0.0, 0.35, 0, 48000.0);
        const auto pFb0  = EffectEditor::computePhaserPoint (f, 760.0, 0.60, 0.00, 0.80, 0.35, 0, 48000.0);
        const auto pFb95 = EffectEditor::computePhaserPoint (f, 760.0, 0.60, 0.95, 0.80, 0.35, 0, 48000.0);
        CHECK (pMix0.responseDb == Approx (0.0).margin (1.0e-6));
        CHECK (pMix0.unwrappedPhaseDeg == Approx (pFb0.unwrappedPhaseDeg).margin (1.0e-6));
        CHECK (pFb0.unwrappedPhaseDeg == Approx (pFb95.unwrappedPhaseDeg).margin (1.0e-6));
    }

    // Unwrapped Phase descends monotonically from 0 to -1080 deg without wrapping
    {
        double prevDeg = 1.0;
        for (double f : { 20.0, 60.0, 180.0, 500.0, 760.0, 1500.0, 4000.0, 10000.0, 18000.0 })
        {
            const auto pt = EffectEditor::computePhaserPoint (f, 760.0, 0.60, 0.39, 0.37, 0.56, 0, 48000.0);
            CHECK (pt.unwrappedPhaseDeg < prevDeg);
            CHECK (pt.unwrappedPhaseDeg <= 0.0);
            CHECK (pt.unwrappedPhaseDeg >= -1080.0);
            prevDeg = pt.unwrappedPhaseDeg;
        }
    }

    // Dynamic dB scale switching (12 dB vs 24 dB)
    CHECK (EffectEditor::phaserScaleDb (0.50, 0.50) == Approx (12.0));
    CHECK (EffectEditor::phaserScaleDb (0.74, 0.76) == Approx (12.0));
    CHECK (EffectEditor::phaserScaleDb (0.90, 0.50) == Approx (24.0));
    CHECK (EffectEditor::phaserScaleDb (0.85, 0.95) == Approx (24.0));

    // Compare graph model to fixed-coefficient live DSP impulse response at Depth 0 across 44.1, 48, 96 kHz
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        for (double f : { 120.0, 700.0, 1910.0, 4500.0, 11000.0 })
        {
            const double measuredDb = measureImpulseResponseDb (sr, 1200.0, 0.74, 0.76, f);
            const auto modeled = EffectEditor::computePhaserPoint (f, 1200.0, 0.0, 0.74, 0.76, 0.31, 0, sr);
            const auto modeledR = EffectEditor::computePhaserPoint (f, 1200.0, 0.0, 0.74, 0.76, 0.31, 1, sr);
            CHECK (modeled.responseDb == Approx (modeledR.responseDb).margin (1.0e-9));
            CHECK (modeled.responseDb == Approx (measuredDb).margin (0.15));
        }
    }

    // 4. Live Editor tests (Init defaults, gold marker parity, display-only invariance, A/B, Undo/Redo, Bypass, Save/Reload, Help, Visibility timer)
    Studio studio;
    model::Effect phaserFx;
    phaserFx.id = studio.project().newId();
    phaserFx.type = "phaser";
    studio.project().mixer[0].effects.push_back (phaserFx);

    model::Effect chorusFx;
    chorusFx.id = studio.project().newId();
    chorusFx.type = "chorus";
    studio.project().mixer[0].effects.push_back (chorusFx);
    studio.changed();

    EffectEditor ed (studio, phaserFx.id);
    ed.setLookAndFeel (&lnf);
    ed.setSize (960, 508);

    // Default opening state uses REAL defaults (never Custom screenshot values!)
    CHECK (ed.controlsDrawerParamCount() == 5);
    CHECK (ed.visiblePrimaryControlCount() == 5);
    CHECK (ed.currentPresetLabel() == "Default");
    CHECK_FALSE (ed.phaserHasLivePhaseTelemetry());
    CHECK_FALSE (ed.phaserHasInsertTelemetry());
    CHECK (ed.isPhaserTimerRunning());

    // Hidden timer stops cleanly in visibilityChanged() and resumes when shown
    ed.setVisible (true);
    CHECK (ed.isPhaserTimerRunning());
    ed.setVisible (false);
    CHECK_FALSE (ed.isPhaserTimerRunning());
    ed.setVisible (true);
    CHECK (ed.isPhaserTimerRunning());

    // Display-only controls (view tabs, LFO phase scrub, hover probe) NEVER mutate audio params or undo state
    {
        const auto paramsBefore = studio.project().findEffect (phaserFx.id)->params;
        const bool canUndoBefore = studio.canUndo();
        ed.setPhaserViewMode (1);
        CHECK (ed.phaserViewMode() == 1);
        ed.setPhaserInspectPhase (0.75);
        CHECK (ed.phaserInspectPhase() == Approx (0.75));
        ed.setPhaserHoverFreqHz (1400.0);
        REQUIRE (ed.phaserHoverFreqHz().has_value());
        CHECK (*ed.phaserHoverFreqHz() == Approx (1400.0));
        ed.setPhaserHoverFreqHz (std::nullopt);
        ed.setPhaserViewMode (0);
        CHECK (studio.project().findEffect (phaserFx.id)->params == paramsBefore);
        CHECK (studio.canUndo() == canUndoBefore);
    }

    // Gold Centre marker drag parity with typing Hz on the Centre dial + Shift fine + Escape cancel + single Undo checkpoint
    {
        REQUIRE (ed.commitPhaserValueText (2, "980 Hz"));
        CHECK (studio.project().findEffect (phaserFx.id)->params.at ("centre") == Approx (980.0f));
        const auto afterTyped = studio.project().findEffect (phaserFx.id)->params;

        // Drag to 1910 Hz, verify Escape cancel returns cleanly to 980 Hz
        const float norm1910 = static_cast<float> (EffectEditor::phaserHzToNormX (1910.0));
        ed.beginPhaserGraphDrag (norm1910, false);
        CHECK (ed.isPhaserGraphDragging());
        CHECK (studio.project().findEffect (phaserFx.id)->params.at ("centre") == Approx (1910.0f).margin (2.0f));
        ed.endPhaserGraphDrag (true);
        CHECK_FALSE (ed.isPhaserGraphDragging());
        CHECK (studio.project().findEffect (phaserFx.id)->params.at ("centre") == Approx (980.0f));

        // Drag to exact 980 Hz and verify identical parameter map to typed value
        const float norm980 = static_cast<float> (EffectEditor::phaserHzToNormX (980.0));
        ed.beginPhaserGraphDrag (static_cast<float> (EffectEditor::phaserHzToNormX (400.0)), false);
        ed.updatePhaserGraphDrag (norm980);
        ed.endPhaserGraphDrag (false);
        CHECK (studio.project().findEffect (phaserFx.id)->params.at ("centre") == Approx (afterTyped.at ("centre")).margin (1.0f));

        // Single undo checkpoint undoes the entire drag gesture in one step
        REQUIRE (studio.canUndo());
        studio.undo();
        CHECK (studio.project().findEffect (phaserFx.id)->params.at ("centre") == Approx (980.0f));
        studio.redo();
        CHECK (studio.project().findEffect (phaserFx.id)->params.at ("centre") == Approx (980.0f).margin (1.0f));

        // Direct text entry for all 5 parameters + invalid text rejection
        CHECK (ed.commitPhaserValueText (0, "1.40 Hz"));
        CHECK (ed.commitPhaserValueText (1, "65%"));
        CHECK (ed.commitPhaserValueText (2, "1.91 kHz"));
        CHECK (ed.commitPhaserValueText (3, "74%"));
        CHECK (ed.commitPhaserValueText (4, "76%"));
        CHECK_FALSE (ed.commitPhaserValueText (2, "not-a-number"));
        const auto& pm = studio.project().findEffect (phaserFx.id)->params;
        CHECK (pm.at ("rate") == Approx (1.40f));
        CHECK (pm.at ("depth") == Approx (0.65f));
        CHECK (pm.at ("centre") == Approx (1910.0f));
        CHECK (pm.at ("feedback") == Approx (0.74f));
        CHECK (pm.at ("mix") == Approx (0.76f));
    }

    // A/B banks & directional copy both ways (A->B and B->A)
    {
        ed.selectBank (0);
        REQUIRE (ed.commitPhaserValueText (2, "440 Hz"));
        ed.copyActiveBankToOther(); // A -> B
        ed.selectBank (1);
        CHECK (studio.project().findEffect (phaserFx.id)->params.at ("centre") == Approx (440.0f));
        REQUIRE (ed.commitPhaserValueText (2, "2200 Hz"));
        ed.copyActiveBankToOther(); // B -> A
        ed.selectBank (0);
        CHECK (studio.project().findEffect (phaserFx.id)->params.at ("centre") == Approx (2200.0f));
    }

    // Controls drawer opens cleanly on top with all 5 parameters
    ed.setControlsDrawerOpen (true);
    CHECK (ed.isControlsDrawerOpen());
    CHECK (ed.controlsDrawerParamCount() == 5);
    {
        const auto drawerSnap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
        REQUIRE (drawerSnap.isValid());
        CHECK (countNonUniformPixels (drawerSnap) > 10000);
    }
    ed.setControlsDrawerOpen (false);
    CHECK_FALSE (ed.isControlsDrawerOpen());

    // Help guide presence + non-modal Help dialog open/close (requires desktop display on Linux)
    REQUIRE (guides::find ("mr-phaser") != nullptr);
    {
        bool hasDesktopDisplay = true;
       #if JUCE_LINUX
        hasDesktopDisplay = juce::SystemStats::getEnvironmentVariable ("DISPLAY", "").isNotEmpty()
                         || juce::SystemStats::getEnvironmentVariable ("WAYLAND_DISPLAY", "").isNotEmpty();
       #endif
        if (hasDesktopDisplay)
        {
            CHECK (ed.openPhaserHelpDialog());
            CHECK (ed.isPhaserHelpDialogOpen());
            ed.closePhaserHelpDialog();
            CHECK_FALSE (ed.isPhaserHelpDialogOpen());
        }
    }

    // Project save & reload recall
    {
        if (auto* e = studio.project().findEffect (phaserFx.id))
        {
            e->params["rate"] = 5.86f;
            e->params["depth"] = 0.66f;
            e->params["centre"] = 1910.0f;
            e->params["feedback"] = 0.74f;
            e->params["mix"] = 0.76f;
            e->bypassed = false;
        }
        const auto json = projectToJson (studio.project());
        model::Project reloaded;
        REQUIRE (projectFromJson (json, reloaded).ok());
        const model::Effect* reloadedFx = nullptr;
        for (const auto& fx : reloaded.mixer[0].effects)
            if (fx.type == "phaser")
                reloadedFx = &fx;
        REQUIRE (reloadedFx != nullptr);
        CHECK (reloadedFx->params.at ("rate") == Approx (5.86f));
        CHECK (reloadedFx->params.at ("depth") == Approx (0.66f));
        CHECK (reloadedFx->params.at ("centre") == Approx (1910.0f));
        CHECK (reloadedFx->params.at ("feedback") == Approx (0.74f));
        CHECK (reloadedFx->params.at ("mix") == Approx (0.76f));
    }

    // 5. All 14 built-in Looks + Custom JSON Look + 50%..200% scale invariance
    {
        const auto paramsBefore = studio.project().findEffect (phaserFx.id)->params;
        for (const auto& lk : factoryLooks())
        {
            applyLook (lk.id);
            lnf.applyTokens();
            ed.sendLookAndFeelChange();
            const auto snap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 10000);
        }

        // Custom JSON Look via ThemeCodec -> applyThemeDocument
        {
            auto customDoc = lookToThemeDocument (currentLook());
            customDoc.id = model::theme::generateUserThemeId();
            customDoc.name = "QA Custom Phaser";
            customDoc.dark = true;
            const auto encoded = model::theme::serializeThemeJson (customDoc);
            const auto parsed = model::theme::parseThemeJson (encoded, "qa-custom.mrtheme.json");
            REQUIRE (parsed.theme.has_value());
            applyThemeDocument (*parsed.theme);
            lnf.applyTokens();
            ed.sendLookAndFeelChange();
            const auto snap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 10000);
        }

        applyLook ("moss-signal");
        lnf.applyTokens();
        ed.sendLookAndFeelChange();
        for (const float sc : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            ed.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (508.0f * sc));
            CHECK (ed.currentScale() == Approx (sc).margin (0.01f));
            const auto snap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 4000);
        }
        ed.setSize (960, 508);
        CHECK (studio.project().findEffect (phaserFx.id)->params == paramsBefore);
    }

    // 6. Source invariants: pure ASCII (<= 127), LF-only, zero juce::Colours:: or hardcoded hex in PhaserPresenter & guide
    {
        const std::filesystem::path srcRoot (MS_SOURCE_DIR);
        auto checkPureAsciiLf = [] (const std::filesystem::path& p, const std::string& startMarker, bool checkColours)
        {
            std::ifstream in (p, std::ios::binary);
            REQUIRE (in.good());
            const std::string content ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
            size_t start = 0;
            if (! startMarker.empty())
            {
                start = content.find (startMarker);
                REQUIRE (start != std::string::npos);
            }
            const std::string slice = content.substr (start);
            for (unsigned char ch : slice)
            {
                REQUIRE (ch <= 127);
                REQUIRE (ch != '\r');
            }
            if (checkColours)
            {
                CHECK (slice.find ("juce::Colours::") == std::string::npos);
                CHECK (slice.find ("juce::Colour (0x") == std::string::npos);
                CHECK (slice.find ("juce::Colour(0x") == std::string::npos);
            }
        };

        checkPureAsciiLf (srcRoot / "resources/guides/mr-phaser.json", "", false);
        checkPureAsciiLf (srcRoot / "src/app/views/EffectEditor.h", "Mr Phaser v5.1 helpers", true);
        // Check strictly the isolated PhaserPresenter block in EffectEditor.cpp
        {
            std::ifstream in (srcRoot / "src/app/views/EffectEditor.cpp", std::ios::binary);
            REQUIRE (in.good());
            const std::string content ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
            const size_t a = content.find ("Isolated Mr Phaser v5.1 Presenter");
            const size_t b = content.find ("EffectEditor::EffectEditor (Studio& s, model::Id id)", a);
            REQUIRE (a != std::string::npos);
            REQUIRE (b != std::string::npos);
            const std::string block = content.substr (a, b - a);
            for (unsigned char ch : block)
            {
                REQUIRE (ch <= 127);
                REQUIRE (ch != '\r');
            }
            CHECK (block.find ("juce::Colours::") == std::string::npos);
            CHECK (block.find ("juce::Colour (0x") == std::string::npos);
            CHECK (block.find ("juce::Colour(0x") == std::string::npos);
        }
    }

    // 7. QA Captures, Bit-Exact Audio Parity, Adjacent Mr Chorus Isolation, and UI CPU Benchmark
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRPHASER_CAPTURE_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (capDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        // 7a. Bit-exact audio parity against BEFORE baseline (maxDiff == 0.0)
        const auto afterAudio = buildPhaserAudioSuite();
        {
            std::ofstream af (outDir / "audio_after.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (afterAudio.data()),
                      static_cast<std::streamsize> (afterAudio.size() * sizeof (float)));
        }
        const auto baselineDir = outDir / "baseline";
        if (std::filesystem::exists (baselineDir / "audio_before.f32"))
        {
            std::ifstream bf (baselineDir / "audio_before.f32", std::ios::binary);
            REQUIRE (bf.good());
            std::vector<float> beforeAudio (afterAudio.size());
            bf.read (reinterpret_cast<char*> (beforeAudio.data()),
                     static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));
            REQUIRE (bf.gcount() == static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));
            float maxDiff = 0.0f;
            for (size_t i = 0; i < afterAudio.size(); ++i)
                maxDiff = std::max (maxDiff, std::abs (afterAudio[i] - beforeAudio[i]));
            CHECK (maxDiff == 0.0f);

            std::ofstream pf (outDir / "audio_parity.txt", std::ios::binary);
            pf << "samples=" << afterAudio.size() << "\nmaxDiff=" << maxDiff << "\n";
        }

        // 7b. Adjacent Mr Chorus pixel-identical isolation check
        {
            applyLook ("moss-signal");
            lnf.applyTokens();
            EffectEditor chorusEd (studio, chorusFx.id);
            chorusEd.setLookAndFeel (&lnf);
            chorusEd.setSize (960, 508);
            const auto chorusAfter = chorusEd.createComponentSnapshot (chorusEd.getLocalBounds(), false);
            savePng (chorusAfter, outDir / "chorus_after_moss.png");
            if (std::filesystem::exists (baselineDir / "chorus_before_moss.png"))
            {
                const auto chorusBefore = juce::ImageFileFormat::loadFrom (juce::File ((baselineDir / "chorus_before_moss.png").string()));
                REQUIRE (chorusBefore.isValid());
                const int diffPx = countDifferentPixels (chorusBefore, chorusAfter);
                CHECK (diffPx == 0);
                std::ofstream iso (outDir / "chorus_isolation.txt", std::ios::binary);
                iso << "chorus_diff_pixels=" << diffPx << "\n";
            }
            chorusEd.setLookAndFeel (nullptr);
        }

        // 7c. Capture all 6 SVG reference states + runtime no-meters view + Controls drawer open
        ed.setPhaserAnimationFrozen (true);
        ed.setPhaserPreviewSampleRate (48000.0);
        ed.setPhaserHoverFreqHz (std::nullopt);
        ed.setSize (960, 508);

        auto dbToLin = [] (double db) -> float { return static_cast<float> (std::pow (10.0, db / 20.0)); };
        auto setPose = [&] (const char* lookId, int viewMode, double phase,
                            float rate, float depth, float centre, float fb, float mix, bool bypassed,
                            std::optional<double> peakLDb, std::optional<double> peakRDb)
        {
            applyLook (lookId);
            lnf.applyTokens();
            ed.sendLookAndFeelChange();
            if (auto* e = studio.project().findEffect (phaserFx.id))
            {
                e->params["rate"] = rate;
                e->params["depth"] = depth;
                e->params["centre"] = centre;
                e->params["feedback"] = fb;
                e->params["mix"] = mix;
                e->bypassed = bypassed;
            }
            studio.changed();
            ed.setPhaserViewMode (viewMode);
            ed.setPhaserInspectPhase (phase);
            if (peakLDb.has_value() && peakRDb.has_value())
            {
                const float lLin = *peakLDb <= -119.0 ? 0.0f : dbToLin (*peakLDb);
                const float rLin = *peakRDb <= -119.0 ? 0.0f : dbToLin (*peakRDb);
                ed.setPhaserInsertTelemetry (lLin, rLin, lLin, rLin);
            }
            else
            {
                ed.clearPhaserInsertTelemetry();
            }
        };

        // Frame 01: Custom, Moss & Signal (with insert peak telemetry for 1:1 SVG comparison)
        setPose ("moss-signal", 0, 0.47, 5.86f, 0.66f, 1910.0f, 0.74f, 0.76f, false, -4.2, -4.4);
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "01_custom_moss.png");

        // Frame 01b: Runtime view without insert peak feed (Cycle + Sweep Range tiles)
        setPose ("moss-signal", 0, 0.47, 5.86f, 0.66f, 1910.0f, 0.74f, 0.76f, false, std::nullopt, std::nullopt);
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "01b_custom_moss_runtime_no_meters.png");

        // Frame 02: Default, phase 0.75, Moss & Signal
        setPose ("moss-signal", 0, 0.75, 0.40f, 0.70f, 700.0f, 0.50f, 0.50f, false, -5.7, -6.0);
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "02_default_phase075.png");

        // Frame 03: Funk Chops, Moss & Signal (exact SVG phase 0.30 -> L 2.31 kHz, R 742 Hz)
        setPose ("moss-signal", 0, 0.30, 1.40f, 0.65f, 980.0f, 0.42f, 0.39f, false, -4.5, -5.6);
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "03_funk_chops.png");

        // Frame 04: Electric Piano, Porcelain, Phase view (exact SVG phase 0.58 -> L 509 Hz, R 367 Hz)
        setPose ("porcelain", 1, 0.58, 0.32f, 0.60f, 760.0f, 0.39f, 0.37f, false, -5.8, -5.3);
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "04_electric_piano_porcelain_phase.png");

        // Frame 05: Slow Orbit, Studio Night (exact SVG phase 0.89 -> L 632 Hz, R 3.96 kHz)
        setPose ("studio-night", 0, 0.89, 0.05f, 0.94f, 1450.0f, 0.56f, 0.50f, false, -4.3, -4.6);
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "05_slow_orbit_studio_night.png");

        // Frame 06: Deep Hollow, bypassed, Moss & Signal (exact SVG phase 0.00 -> L 390 Hz, R 1.36 kHz)
        setPose ("moss-signal", 0, 0.00, 0.13f, 0.90f, 390.0f, 0.64f, 0.48f, true, -120.0, -120.0);
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "06_deep_hollow_bypassed.png");

        // Controls Drawer open on top of Custom Moss & Signal
        setPose ("moss-signal", 0, 0.47, 5.86f, 0.66f, 1910.0f, 0.74f, 0.76f, false, std::nullopt, std::nullopt);
        ed.setControlsDrawerOpen (true);
        savePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), outDir / "07_controls_drawer_open.png");
        ed.setControlsDrawerOpen (false);

        // 7d. CPU paint benchmark (100 full cached paints + 100 animated phase paints + hidden timer state)
        {
            setPose ("moss-signal", 0, 0.47, 5.86f, 0.66f, 1910.0f, 0.74f, 0.76f, false, -4.2, -4.4);
            juce::Image fb (juce::Image::ARGB, 960, 508, true);
            {
                juce::Graphics wg (fb);
                ed.paintEntireComponent (wg, false);
            }
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < 100; ++i)
            {
                juce::Graphics g (fb);
                ed.paintEntireComponent (g, false);
            }
            const auto t1 = std::chrono::steady_clock::now();
            for (int i = 0; i < 100; ++i)
            {
                ed.setPhaserInspectPhase (static_cast<double> (i) * 0.01);
                juce::Graphics g (fb);
                ed.paintEntireComponent (g, false);
            }
            const auto t2 = std::chrono::steady_clock::now();

            ed.setVisible (false);
            const bool hiddenTimerRunning = ed.isPhaserTimerRunning();
            ed.setVisible (true);

            const double cachedMs = std::chrono::duration<double, std::milli> (t1 - t0).count();
            const double animMs   = std::chrono::duration<double, std::milli> (t2 - t1).count();
            std::ofstream cf (outDir / "cpu_after.txt", std::ios::binary);
            cf << std::fixed << std::setprecision (3);
            cf << "after_100_cached_paints_ms=" << cachedMs << "\n";
            cf << "after_per_cached_paint_ms=" << (cachedMs / 100.0) << "\n";
            cf << "after_100_animated_paints_ms=" << animMs << "\n";
            cf << "after_per_animated_paint_ms=" << (animMs / 100.0) << "\n";
            cf << "hidden_timer_running=" << (hiddenTimerRunning ? 1 : 0) << "\n";
        }
    }

    ed.setLookAndFeel (nullptr);
    applyLook (savedLookBefore);
}
