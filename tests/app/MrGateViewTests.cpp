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
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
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

    std::vector<float> renderGateDeterministic (const std::array<float, 5>& p, bool useExtKey, bool silentKey = false)
    {
        auto fx = dsp::createEffect (dsp::EffectType::gate);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        for (int i = 0; i < 5; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        constexpr int total = 9600; // 200 ms
        std::vector<float> l (total), r (total), scL (total), scR (total);
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            const float env = (i % 4800 < 1200) ? 0.50f : 0.0016f;
            l[static_cast<size_t> (i)] = env * (0.65f * std::sin (2.0 * std::numbers::pi * 140.0 * t)
                                              + 0.35f * std::sin (2.0 * std::numbers::pi * 1120.0 * t));
            r[static_cast<size_t> (i)] = env * (0.55f * std::cos (2.0 * std::numbers::pi * 180.0 * t)
                                              + 0.30f * std::sin (2.0 * std::numbers::pi * 1680.0 * t));
            if (silentKey)
            {
                scL[static_cast<size_t> (i)] = 0.0f;
                scR[static_cast<size_t> (i)] = 0.0f;
            }
            else
            {
                const float scEnv = (i % 3200 < 900) ? 0.70f : 0.0008f;
                scL[static_cast<size_t> (i)] = scEnv * std::sin (2.0 * std::numbers::pi * 90.0 * t);
                scR[static_cast<size_t> (i)] = scEnv * std::cos (2.0 * std::numbers::pi * 110.0 * t);
            }
        }

        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk,
                         useExtKey ? (scL.data() + pos) : nullptr,
                         useExtKey ? (scR.data() + pos) : nullptr,
                         120.0);
        }

        std::vector<float> out;
        out.reserve (static_cast<size_t> (total * 2 + 1));
        for (int i = 0; i < total; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        out.push_back (fx->gainReductionDb());
        return out;
    }

    void applyGatePresetToEffect (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::gate);
        const auto it = std::find_if (presets.begin(), presets.end(),
                                      [&] (const dsp::BuiltInPreset& p) { return p.id == presetId; });
        REQUIRE (it != presets.end());
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        for (const auto& [k, v] : it->params)
            e->params[k] = v;
        studio.changed();
    }

    std::vector<std::optional<float>> buildSampledGatedRoomHistory()
    {
        // Run the real Mr Gate DSP on a 4-second drum burst sequence at 48 kHz and sample gainReductionDb() at 30 Hz (120 frames)
        auto fx = dsp::createEffect (dsp::EffectType::gate);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 1600);
        fx->setParam (0, -29.0f);  // threshold
        fx->setParam (1,   1.0f);  // attack
        fx->setParam (2, 190.0f);  // hold
        fx->setParam (3,  65.0f);  // release
        fx->setParam (4, -45.0f);  // range
        fx->reset();

        std::vector<float> l (1600), r (1600);
        // Prime steady-state closed floor before capturing 120 frames
        for (int p = 0; p < 12; ++p)
        {
            std::fill (l.begin(), l.end(), 0.0005f);
            std::fill (r.begin(), r.end(), 0.0005f);
            fx->process (l.data(), r.data(), 1600, nullptr, nullptr, 120.0);
        }

        std::vector<std::optional<float>> trace;
        trace.reserve (120);
        for (int frame = 0; frame < 120; ++frame)
        {
            const bool hit = (frame == 8 || frame == 36 || frame == 68 || frame == 92);
            for (int i = 0; i < 1600; ++i)
            {
                const double t = static_cast<double> (frame * 1600 + i) / 48000.0;
                const float amp = hit ? (0.45f * std::exp (-static_cast<float> (i) / 900.0f)) : 0.0012f;
                l[static_cast<size_t> (i)] = amp * std::sin (2.0 * std::numbers::pi * 160.0 * t);
                r[static_cast<size_t> (i)] = amp * std::cos (2.0 * std::numbers::pi * 160.0 * t);
            }
            fx->process (l.data(), r.data(), 1600, nullptr, nullptr, 120.0);
            trace.push_back (fx->gainReductionDb());
        }
        return trace;
    }
}

TEST_CASE ("Mr Gate v5.1 contract, DSP extremes, meter/transfer math, interactive views, isolation and captures", "[ui][mrGate]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    StudioLookAndFeel lnf;
    applyLook ("dusk-rose");
    lnf.applyTokens();

    // 1. Five-parameter contract verification (exact storage order, ranges, defaults, logarithmic skew)
    const auto& specs = dsp::paramSpecs (dsp::EffectType::gate);
    REQUIRE (specs.size() == 5u);
    CHECK (specs[0].id == std::string ("threshold"));
    CHECK (specs[0].min == Approx (-80.0f));
    CHECK (specs[0].max == Approx (0.0f));
    CHECK (specs[0].defaultValue == Approx (-50.0f));
    CHECK_FALSE (specs[0].logarithmic);

    CHECK (specs[1].id == std::string ("attack"));
    CHECK (specs[1].min == Approx (0.1f));
    CHECK (specs[1].max == Approx (50.0f));
    CHECK (specs[1].defaultValue == Approx (1.0f));
    CHECK (specs[1].logarithmic);

    CHECK (specs[2].id == std::string ("hold"));
    CHECK (specs[2].min == Approx (0.0f));
    CHECK (specs[2].max == Approx (500.0f));
    CHECK (specs[2].defaultValue == Approx (50.0f));
    CHECK_FALSE (specs[2].logarithmic);

    CHECK (specs[3].id == std::string ("release"));
    CHECK (specs[3].min == Approx (5.0f));
    CHECK (specs[3].max == Approx (1000.0f));
    CHECK (specs[3].defaultValue == Approx (100.0f));
    CHECK (specs[3].logarithmic);

    CHECK (specs[4].id == std::string ("range"));
    CHECK (specs[4].min == Approx (-80.0f));
    CHECK (specs[4].max == Approx (0.0f));
    CHECK (specs[4].defaultValue == Approx (-60.0f));
    CHECK_FALSE (specs[4].logarithmic);

    CHECK (dsp::supportsSidechain (dsp::EffectType::gate));
    {
        auto fx = dsp::createEffect (dsp::EffectType::gate);
        REQUIRE (fx != nullptr);
        CHECK (fx->latencySamples() == 0);
    }

    // 2. DSP steady-state, range=0 unity, external vs silent key, and stereo link verification
    {
        // Range = 0 dB -> steady-state unity pass-through even below threshold
        auto fx = dsp::createEffect (dsp::EffectType::gate);
        fx->prepare (48000.0, 256);
        fx->setParam (0, -10.0f); // threshold
        fx->setParam (1,   0.1f); // fast attack
        fx->setParam (2,   0.0f);
        fx->setParam (3,   5.0f);
        fx->setParam (4,   0.0f); // range = 0 dB
        fx->reset();
        std::vector<float> l (2048, 0.01f), r (2048, 0.01f); // -40 dBFS < -10 dB threshold
        fx->process (l.data(), r.data(), 2048, nullptr, nullptr, 120.0); // settle from reset()
        std::fill (l.begin(), l.end(), 0.01f);
        std::fill (r.begin(), r.end(), 0.01f);
        fx->process (l.data(), r.data(), 2048, nullptr, nullptr, 120.0); // steady-state block
        CHECK (l.back() == Approx (0.01f).margin (1.0e-4f));
        CHECK (r.back() == Approx (0.01f).margin (1.0e-4f));
        CHECK (fx->gainReductionDb() == Approx (0.0f).margin (0.05f));

        // Stereo link: loud signal on Left only opens Right channel too
        fx->setParam (0, -20.0f);
        fx->setParam (4, -60.0f);
        fx->reset();
        std::vector<float> sl (2048, 0.5f), sr (2048, 0.005f); // L = -6 dBFS (> -20), R = -46 dBFS (< -20)
        fx->process (sl.data(), sr.data(), 2048, nullptr, nullptr, 120.0);
        CHECK (sr.back() == Approx (0.005f).margin (1.0e-4f));

        // Silent external key closes gate toward Range (-60 dB) even on loud main input
        fx->reset();
        std::vector<float> mainL (8192, 0.5f), mainR (8192, 0.5f);
        std::vector<float> zeroSc (8192, 0.0f);
        fx->process (mainL.data(), mainR.data(), 8192, zeroSc.data(), zeroSc.data(), 120.0);
        CHECK (mainL.back() < 0.002f);
        CHECK (fx->gainReductionDb() < -55.0f);
    }

    // 3. Meter scale math (0..-80 dB linear fill, clamped graphic, preserved signed over-range text) & Transfer math
    CHECK (EffectEditor::gateMeterFillFraction (0.0f) == Approx (0.0f));
    CHECK (EffectEditor::gateMeterFillFraction (-6.0f) == Approx (0.075f));
    CHECK (EffectEditor::gateMeterFillFraction (-24.0f) == Approx (0.30f));
    CHECK (EffectEditor::gateMeterFillFraction (-60.0f) == Approx (0.75f));
    CHECK (EffectEditor::gateMeterFillFraction (-80.0f) == Approx (1.00f));
    CHECK (EffectEditor::gateMeterFillFraction (-95.0f) == Approx (1.00f));
    CHECK (EffectEditor::gateMeterFillFraction (std::numeric_limits<float>::quiet_NaN()) == Approx (0.0f));

    CHECK (EffectEditor::formatGateGainReduction (0.0f, true, true) == "BYPASS");
    CHECK (EffectEditor::formatGateGainReduction (-24.0f, true, true) == "BYPASS");
    CHECK (EffectEditor::formatGateGainReduction (-12.0f, false, false) == "--");
    CHECK (EffectEditor::formatGateGainReduction (-0.01f, false, true) == "0.0 dB");
    CHECK (EffectEditor::formatGateGainReduction (-24.0f, false, true) == juce::String::fromUTF8 ("\xE2\x88\x92") + "24.0 dB");
    CHECK (EffectEditor::formatGateGainReduction (-95.4f, false, true) == juce::String::fromUTF8 ("\xE2\x88\x92") + "95.4 dB");

    CHECK (EffectEditor::gateTransferOutputDb (-60.0f, -50.0f, -60.0f) == Approx (-120.0f));
    CHECK (EffectEditor::gateTransferOutputDb (-50.0f, -50.0f, -60.0f) == Approx (-50.0f));
    CHECK (EffectEditor::gateTransferOutputDb (-10.0f, -50.0f, -60.0f) == Approx (-10.0f));
    CHECK (EffectEditor::gateTransferOutputDb (-65.0f, -50.0f, 0.0f) == Approx (-65.0f));

    // 4. All 20 factory presets (7 Vocals, 7 Drums, 6 Music) execute cleanly & deterministically
    const auto& presets = dsp::builtInPresets (dsp::EffectType::gate);
    REQUIRE (presets.size() == 20u);
    int vocals = 0, drums = 0, music = 0;
    for (const auto& p : presets)
    {
        if (p.group == "Vocals") ++vocals;
        else if (p.group == "Drums") ++drums;
        else if (p.group == "Music") ++music;
        const auto vals = dsp::valuesFor (dsp::EffectType::gate, p);
        REQUIRE (vals.size() == 5u);
        const std::array<float, 5> arr { vals[0], vals[1], vals[2], vals[3], vals[4] };
        const auto audio = renderGateDeterministic (arr, false);
        REQUIRE (std::isfinite (audio.back()));
    }
    CHECK (vocals == 7);
    CHECK (drums == 7);
    CHECK (music == 6);

    // 5. Real EffectEditor interaction: views, readouts, graph drags + Escape cancel + undo/redo, history ring, Looks & zoom
    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 5)
        song.mixer.resize (5);
    song.mixer[1].name = "Snare";
    song.mixer[4].name = "Drum bus";

    const auto gateId  = song.addEffect (1, "gate");
    const auto limId   = song.addEffect (1, "limiter");
    const auto compId  = song.addEffect (1, "compressor");
    const auto deEssId = song.addEffect (1, "deEsser");
    REQUIRE (gateId != model::invalidId);
    REQUIRE (limId != model::invalidId);
    REQUIRE (compId != model::invalidId);
    REQUIRE (deEssId != model::invalidId);
    studio.changed();

    EffectEditor gateEd (studio, gateId);
    gateEd.setLookAndFeel (&lnf);
    gateEd.setSize (960, 508);
    CHECK (gateEd.visiblePrimaryControlCount() == 5);
    CHECK (gateEd.controlsDrawerParamCount() == 5);

    auto paramOrDef = [&] (const char* id, float def) -> float
    {
        const auto* e = studio.project().findEffect (gateId);
        REQUIRE (e != nullptr);
        const auto it = e->params.find (id);
        return it != e->params.end() ? it->second : def;
    };

    // Controls drawer open/close
    gateEd.setControlsDrawerOpen (true);
    CHECK (gateEd.isControlsDrawerOpen());
    gateEd.setControlsDrawerOpen (false);
    CHECK_FALSE (gateEd.isControlsDrawerOpen());

    // View switching MUST leave parameter values and preset label / dirty state completely untouched
    const auto paramsBeforeViews = studio.project().findEffect (gateId)->params;
    const auto presetBeforeViews = gateEd.currentPresetLabel();
    gateEd.setGateViewMode (1);
    CHECK (gateEd.gateViewMode() == 1);
    gateEd.setGateViewMode (2);
    CHECK (gateEd.gateViewMode() == 2);
    gateEd.setGateViewMode (0);
    CHECK (gateEd.gateViewMode() == 0);
    CHECK (studio.project().findEffect (gateId)->params == paramsBeforeViews);
    CHECK (gateEd.currentPresetLabel() == presetBeforeViews);

    // Direct numeric entry for all 5 parameters (including seconds conversion & UTF-8 minus) + invalid rejection
    REQUIRE (gateEd.commitGateValueText (0, juce::String::fromUTF8 ("\xE2\x88\x92") + "36.5 dB"));
    REQUIRE (gateEd.commitGateValueText (1, "2.5 ms"));
    REQUIRE (gateEd.commitGateValueText (2, "0.2 s"));      // 200 ms
    REQUIRE (gateEd.commitGateValueText (3, "0.45 s"));     // 450 ms
    REQUIRE (gateEd.commitGateValueText (4, "-24.0 dB"));
    CHECK_FALSE (gateEd.commitGateValueText (0, "invalid"));
    CHECK (paramOrDef ("threshold", -50.0f) == Approx (-36.5f));
    CHECK (paramOrDef ("attack", 1.0f)      == Approx (2.5f));
    CHECK (paramOrDef ("hold", 50.0f)       == Approx (200.0f));
    CHECK (paramOrDef ("release", 100.0f)   == Approx (450.0f));
    CHECK (paramOrDef ("range", -60.0f)     == Approx (-24.0f));

    // Undo / Redo on direct numeric edit
    studio.undo();
    CHECK (paramOrDef ("range", -60.0f) == Approx (-60.0f));
    studio.redo();
    CHECK (paramOrDef ("range", -60.0f) == Approx (-24.0f));

    // Graph drag in Envelope view (vertical Threshold) + Escape cancel + commit + undo/redo
    gateEd.setGateViewMode (0);
    gateEd.beginGateGraphDrag();
    CHECK (gateEd.isGateGraphDragging());
    gateEd.updateGateGraphDrag (0.5f, 0.25f); // -20.0 dB
    CHECK (paramOrDef ("threshold", -50.0f) == Approx (-20.0f));
    gateEd.endGateGraphDrag (true); // Escape cancels back to -36.5 dB
    CHECK_FALSE (gateEd.isGateGraphDragging());
    CHECK (paramOrDef ("threshold", -50.0f) == Approx (-36.5f));

    gateEd.beginGateGraphDrag();
    gateEd.updateGateGraphDrag (0.5f, 0.50f); // -40.0 dB
    gateEd.endGateGraphDrag (false);
    CHECK (paramOrDef ("threshold", -50.0f) == Approx (-40.0f));
    studio.undo();
    CHECK (paramOrDef ("threshold", -50.0f) == Approx (-36.5f));
    studio.redo();
    CHECK (paramOrDef ("threshold", -50.0f) == Approx (-40.0f));

    // Graph drag in Transfer view (horizontal Threshold) + Escape cancel + commit + undo/redo
    gateEd.setGateViewMode (1);
    gateEd.beginGateGraphDrag();
    gateEd.updateGateGraphDrag (0.75f, 0.5f); // -80 + 60 = -20.0 dB
    CHECK (paramOrDef ("threshold", -50.0f) == Approx (-20.0f));
    gateEd.endGateGraphDrag (true);
    CHECK (paramOrDef ("threshold", -50.0f) == Approx (-40.0f));

    gateEd.beginGateGraphDrag();
    gateEd.updateGateGraphDrag (0.625f, 0.5f); // -30.0 dB
    gateEd.endGateGraphDrag (false);
    CHECK (paramOrDef ("threshold", -50.0f) == Approx (-30.0f));
    studio.undo();
    CHECK (paramOrDef ("threshold", -50.0f) == Approx (-40.0f));

    // Graph drag in History view (vertical Range) + Escape cancel + commit + undo/redo
    gateEd.setGateViewMode (2);
    gateEd.beginGateGraphDrag();
    gateEd.updateGateGraphDrag (0.5f, 0.75f); // -60.0 dB
    CHECK (paramOrDef ("range", -60.0f) == Approx (-60.0f));
    gateEd.endGateGraphDrag (true);
    CHECK (paramOrDef ("range", -60.0f) == Approx (-24.0f));

    gateEd.beginGateGraphDrag();
    gateEd.updateGateGraphDrag (0.5f, 0.50f); // -40.0 dB
    gateEd.endGateGraphDrag (false);
    CHECK (paramOrDef ("range", -60.0f) == Approx (-40.0f));
    studio.undo();
    CHECK (paramOrDef ("range", -60.0f) == Approx (-24.0f));

    // History ring buffer: 120-slot cap, blank missing spans, clear/reset
    gateEd.clearGateHistory();
    CHECK (gateEd.gateHistoryCapacity() == 120);
    CHECK (gateEd.gateHistoryValidCount() == 0);
    for (int i = 0; i < 60; ++i)
        gateEd.pushGateHistorySample (-30.0f);
    for (int i = 0; i < 20; ++i)
        gateEd.pushGateHistorySample (std::nullopt); // missing telemetry stays blank
    CHECK (gateEd.gateHistoryValidCount() == 60);
    for (int i = 0; i < 150; ++i)
        gateEd.pushGateHistorySample (-18.0f);
    CHECK (gateEd.gateHistoryValidCount() == 120); // capped at 120
    gateEd.clearGateHistory();
    CHECK (gateEd.gateHistoryValidCount() == 0);

    // A/B banks, copy, restore
    gateEd.selectBank (1);
    REQUIRE (gateEd.commitGateValueText (0, "-15.0 dB"));
    gateEd.selectBank (0);
    CHECK (paramOrDef ("threshold", -50.0f) == Approx (-40.0f));
    gateEd.copyActiveBankToOther();
    gateEd.selectBank (1);
    CHECK (paramOrDef ("threshold", -50.0f) == Approx (-40.0f));
    gateEd.restoreActiveBankToPreset();
    CHECK (paramOrDef ("threshold", -50.0f) == Approx (-50.0f));
    gateEd.selectBank (0);

    // Cycling all 14 built-in Looks & Zoom 50%..200% must NEVER mutate any parameter
    const auto paramsBeforeLooks = studio.project().findEffect (gateId)->params;
    for (const auto& lk : factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        gateEd.sendLookAndFeelChange();
        const auto snap = gateEd.createComponentSnapshot (gateEd.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 10000);
    }
    for (const float sc : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
    {
        gateEd.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (508.0f * sc));
        CHECK (gateEd.currentScale() == Approx (sc).margin (0.01f));
        const auto snap = gateEd.createComponentSnapshot (gateEd.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 5000);
    }
    CHECK (studio.project().findEffect (gateId)->params == paramsBeforeLooks);
    gateEd.setSize (960, 508);

    // 6. Optional capture of contract, deterministic audio, all 3 SVG panel targets, extra states & shared siblings
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRGATE_CAPTURE_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (capDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        {
            std::ofstream cf (outDir / "contract.txt", std::ios::binary);
            cf << "effect=gate\n";
            cf << "supportsSidechain=" << (dsp::supportsSidechain (dsp::EffectType::gate) ? 1 : 0) << "\n";
            auto fx = dsp::createEffect (dsp::EffectType::gate);
            cf << "latencySamples=" << fx->latencySamples() << "\n";
            for (size_t i = 0; i < specs.size(); ++i)
            {
                cf << i << "|" << specs[i].id << "|" << specs[i].name << "|" << specs[i].unit
                   << "|" << specs[i].min << "|" << specs[i].max << "|" << specs[i].defaultValue
                   << "|" << (specs[i].logarithmic ? 1 : 0) << "\n";
            }
            cf << "presets=" << presets.size() << "\n";
            for (const auto& p : presets)
            {
                const auto vals = dsp::valuesFor (dsp::EffectType::gate, p);
                cf << p.id << "|" << p.name << "|" << p.group;
                for (float v : vals)
                    cf << "|" << v;
                cf << "\n";
            }
        }

        std::vector<float> allAudio;
        auto append = [&] (const std::vector<float>& v) { allAudio.insert (allAudio.end(), v.begin(), v.end()); };
        append (renderGateDeterministic ({ -50.0f, 1.0f, 50.0f, 100.0f, -60.0f }, false));       // Default
        append (renderGateDeterministic ({ -33.0f, 0.3f, 55.0f, 95.0f, -32.0f }, false));        // Kick Bleed internal
        append (renderGateDeterministic ({ -33.0f, 0.3f, 55.0f, 95.0f, -32.0f }, true));         // Kick Bleed ext key
        append (renderGateDeterministic ({ -29.0f, 1.0f, 190.0f, 65.0f, -45.0f }, true));        // Gated Room ext key
        append (renderGateDeterministic ({ -80.0f, 0.1f, 0.0f, 5.0f, -80.0f }, false));          // Min extremes
        append (renderGateDeterministic ({ 0.0f, 50.0f, 500.0f, 1000.0f, 0.0f }, false));        // Max extremes
        append (renderGateDeterministic ({ -50.0f, 1.0f, 50.0f, 100.0f, -60.0f }, true, true));  // Silent ext key
        {
            std::ofstream af (outDir / "audio_mrgate.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (allAudio.data()),
                      static_cast<std::streamsize> (allAudio.size() * sizeof (float)));
        }

        // Reset gate to clean Default for Panel 1
        if (auto* e = studio.project().findEffect (gateId))
        {
            e->params.clear();
            e->sidechain = -1;
            e->bypassed = false;
        }
        studio.changed();

        // Target Panel 1: Dusk Rose + Default + Envelope + -60.0 dB meter
        applyLook ("dusk-rose");
        lnf.applyTokens();
        gateEd.setGateViewMode (0);
        gateEd.setGatePreviewMeterDb (-60.0f);
        gateEd.setSize (960, 508);
        gateEd.sendLookAndFeelChange();
        savePng (gateEd.createComponentSnapshot (gateEd.getLocalBounds(), false),
                 outDir / "gate-panel1-dusk-rose-default.png");

        // Target Panel 2: Afterglow + Kick Bleed + Transfer + -32.0 dB meter
        applyGatePresetToEffect (studio, gateId, "mrGateKickBleed");
        applyLook ("afterglow");
        lnf.applyTokens();
        gateEd.setGateViewMode (1);
        gateEd.setGatePreviewMeterDb (-32.0f);
        gateEd.sendLookAndFeelChange();
        savePng (gateEd.createComponentSnapshot (gateEd.getLocalBounds(), false),
                 outDir / "gate-panel2-afterglow-kick-bleed.png");

        // Target Panel 3: Sea Glass + Gated Room + Key: 4 Drum bus + History (measured DSP trace) + -45.0 dB meter
        applyGatePresetToEffect (studio, gateId, "mrGateGatedRoom");
        if (auto* e = studio.project().findEffect (gateId))
            e->sidechain = 4;
        studio.changed();
        applyLook ("sea-glass");
        lnf.applyTokens();
        gateEd.setGateViewMode (2);
        gateEd.setGatePreviewHistory (buildSampledGatedRoomHistory());
        gateEd.setGatePreviewMeterDb (-45.0f);
        gateEd.sendLookAndFeelChange();
        savePng (gateEd.createComponentSnapshot (gateEd.getLocalBounds(), false),
                 outDir / "gate-panel3-sea-glass-gated-room.png");

        // Extra QA state: History with blank missing telemetry gaps
        {
            auto gapped = buildSampledGatedRoomHistory();
            for (size_t i = 32; i < 54; ++i)
                gapped[i] = std::nullopt;
            gateEd.setGatePreviewHistory (gapped);
            savePng (gateEd.createComponentSnapshot (gateEd.getLocalBounds(), false),
                     outDir / "gate-extra-history-gaps.png");
        }

        // Extra QA state: Porcelain (light theme) + Default + Envelope
        if (auto* e = studio.project().findEffect (gateId))
        {
            e->params.clear();
            e->sidechain = -1;
            e->bypassed = false;
        }
        studio.changed();
        applyLook ("porcelain");
        lnf.applyTokens();
        gateEd.setGateViewMode (0);
        gateEd.setGatePreviewMeterDb (-24.0f);
        gateEd.sendLookAndFeelChange();
        savePng (gateEd.createComponentSnapshot (gateEd.getLocalBounds(), false),
                 outDir / "gate-extra-porcelain-light.png");

        // Extra QA state: High Contrast + Kick Bleed + Transfer
        applyGatePresetToEffect (studio, gateId, "mrGateKickBleed");
        applyLook ("high-contrast");
        lnf.applyTokens();
        gateEd.setGateViewMode (1);
        gateEd.setGatePreviewMeterDb (-32.0f);
        gateEd.sendLookAndFeelChange();
        savePng (gateEd.createComponentSnapshot (gateEd.getLocalBounds(), false),
                 outDir / "gate-extra-high-contrast.png");

        // Extra QA state: Bypassed (Dusk Rose — clears meter fill, displays BYPASS, dims accents)
        applyLook ("dusk-rose");
        lnf.applyTokens();
        if (auto* e = studio.project().findEffect (gateId))
            e->bypassed = true;
        studio.changed();
        gateEd.setGateViewMode (0);
        gateEd.setGatePreviewMeterDb (-60.0f);
        gateEd.sendLookAndFeelChange();
        savePng (gateEd.createComponentSnapshot (gateEd.getLocalBounds(), false),
                 outDir / "gate-extra-bypassed.png");

        // Extra QA state: Over-range below -80 dB (-95.0 dB retains numeric reading in warning ink, bar full at 100%)
        if (auto* e = studio.project().findEffect (gateId))
        {
            e->bypassed = false;
            e->params.clear();
        }
        studio.changed();
        gateEd.setGateViewMode (0);
        gateEd.setGatePreviewMeterDb (-95.0f);
        gateEd.sendLookAndFeelChange();
        savePng (gateEd.createComponentSnapshot (gateEd.getLocalBounds(), false),
                 outDir / "gate-extra-overrange-95db.png");

        // Extra QA state: 50% compact scale (480 x 254)
        gateEd.setGatePreviewMeterDb (-60.0f);
        gateEd.setSize (480, 254);
        gateEd.sendLookAndFeelChange();
        savePng (gateEd.createComponentSnapshot (gateEd.getLocalBounds(), false),
                 outDir / "gate-extra-50pct.png");
        gateEd.setSize (960, 508);

        // Shared-editor sibling regression captures (Dusk Rose, 960x508) — MUST match baseline bit-for-bit!
        applyLook ("dusk-rose");
        lnf.applyTokens();
        auto captureSibling = [&] (model::Id id, const char* filename)
        {
            EffectEditor ed (studio, id);
            ed.setLookAndFeel (&lnf);
            ed.setSize (960, 508);
            ed.sendLookAndFeelChange();
            const auto snap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 10000);
            savePng (snap, outDir / filename);
            ed.setLookAndFeel (nullptr);
        };
        captureSibling (limId, "shared-limiter.png");
        captureSibling (compId, "shared-compressor.png");
        captureSibling (deEssId, "shared-deesser.png");
    }

    gateEd.setLookAndFeel (nullptr);
    applyLook (savedLookBefore);
}
