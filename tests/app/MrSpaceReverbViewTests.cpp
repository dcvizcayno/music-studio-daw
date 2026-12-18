#include <GuideLibrary.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/EffectEditor.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/Space.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <regex>
#include <sstream>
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

    bool imagesEqual (const juce::Image& a, const juce::Image& b)
    {
        if (a.getWidth() != b.getWidth() || a.getHeight() != b.getHeight())
            return false;
        for (int y = 0; y < a.getHeight(); ++y)
            for (int x = 0; x < a.getWidth(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                    return false;
        return true;
    }

    std::vector<float> renderSpaceReverbParitySuite()
    {
        constexpr double sr = 48000.0;
        constexpr int frames = 12000;
        std::vector<float> out;
        out.reserve (static_cast<size_t> (frames) * 2 * 22);

        auto runCase = [&] (const std::array<float, 10>& params, bool extKey, bool silence)
        {
            auto fx = dsp::createEffect (dsp::EffectType::spaceReverb);
            for (int i = 0; i < 10; ++i)
                fx->setParam (i, params[static_cast<size_t> (i)]);
            fx->prepare (sr, 512);

            std::vector<float> l (frames, 0.0f), r (frames, 0.0f), scL (frames, 0.0f), scR (frames, 0.0f);
            if (! silence)
            {
                for (int i = 0; i < frames; ++i)
                {
                    const double t = static_cast<double> (i) / sr;
                    const float burst = (i < 4800) ? static_cast<float> (std::exp (-t * 14.0)) : 0.0f;
                    l[static_cast<size_t> (i)] = 0.45f * burst * static_cast<float> (std::sin (2.0 * std::numbers::pi * 330.0 * t));
                    r[static_cast<size_t> (i)] = 0.42f * burst * static_cast<float> (std::sin (2.0 * std::numbers::pi * 440.0 * t));
                    if (extKey)
                    {
                        const float k = ((i % 6000) < 1200) ? 0.8f : 0.0f;
                        scL[static_cast<size_t> (i)] = scR[static_cast<size_t> (i)] = k;
                    }
                }
            }
            for (int at = 0; at < frames; at += 512)
            {
                const int n = std::min (512, frames - at);
                fx->process (l.data() + at, r.data() + at, n,
                             extKey ? scL.data() + at : nullptr,
                             extKey ? scR.data() + at : nullptr, 120.0);
            }
            out.insert (out.end(), l.begin(), l.end());
            out.insert (out.end(), r.begin(), r.end());
        };

        runCase ({ 3.0f, 20.0f, 1.8f, 6000.0f, 0.2f, 1.0f, 20.0f, 20000.0f, 0.0f, 0.25f }, false, false);
        for (int t = 0; t < 6; ++t)
            runCase ({ static_cast<float> (t), 20.0f, 1.14f, 6000.0f, 0.2f, 1.0f, 20.0f, 20000.0f, 0.0f, 0.5f }, false, false);
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::spaceReverb))
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::spaceReverb, p);
            std::array<float, 10> arr {};
            for (size_t i = 0; i < 10 && i < vals.size(); ++i)
                arr[i] = vals[i];
            runCase (arr, p.id == "vocalBalladHall", false);
        }
        runCase ({ 3.0f, 0.0f, 0.1f, 1000.0f, 0.0f, 0.0f, 1000.0f, 1000.0f, -24.0f, 0.0f }, false, false);
        runCase ({ 3.0f, 250.0f, 12.0f, 16000.0f, 1.0f, 1.0f, 20.0f, 20000.0f, -12.0f, 1.0f }, true, false);
        runCase ({ 5.0f, 5.0f, 0.35f, 9000.0f, 0.05f, 0.7f, 250.0f, 9000.0f, 0.0f, 1.0f }, false, true);
        return out;
    }

    float dbToLin (float db) noexcept { return std::pow (10.0f, db / 20.0f); }
}

TEST_CASE ("Mr Space Reverb v5.1 parameter contract, tap timing, time span, formatting, Help guide and source invariants", "[ui][spaceReverb]")
{
    // 1. Exact 10-parameter contract in registered order
    const auto& specs = dsp::paramSpecs (dsp::EffectType::spaceReverb);
    REQUIRE (specs.size() == 10);
    const std::array<const char*, 10> expectedIds {
        "type", "preDelay", "decay", "damping", "modulation", "width", "lowCut", "highCut", "duck", "mix"
    };
    for (size_t i = 0; i < 10; ++i)
        CHECK (std::string (specs[i].id) == expectedIds[i]);
    CHECK (std::string (specs[dsp::space::modulationIndex].name) == "Movement");
    CHECK (specs[dsp::space::typeIndex].defaultValue == Approx (3.0f));
    CHECK (specs[dsp::space::preDelayIndex].defaultValue == Approx (20.0f));
    CHECK (specs[dsp::space::decayIndex].defaultValue == Approx (1.8f));
    CHECK (specs[dsp::space::dampingIndex].defaultValue == Approx (6000.0f));
    CHECK (specs[dsp::space::modulationIndex].defaultValue == Approx (0.2f));
    CHECK (specs[dsp::space::widthIndex].defaultValue == Approx (1.0f));
    CHECK (specs[dsp::space::lowCutIndex].defaultValue == Approx (20.0f));
    CHECK (specs[dsp::space::highCutIndex].defaultValue == Approx (20000.0f));
    CHECK (specs[dsp::space::duckIndex].defaultValue == Approx (0.0f));
    CHECK (specs[dsp::space::mixIndex].defaultValue == Approx (0.25f));

    // 2. All 10 factory presets exist, are 100% wet, and retain send metadata
    const auto& presets = dsp::builtInPresets (dsp::EffectType::spaceReverb);
    REQUIRE (presets.size() == 10);
    for (const auto& p : presets)
    {
        const auto vals = dsp::valuesFor (dsp::EffectType::spaceReverb, p);
        REQUIRE (vals.size() == 10);
        CHECK (vals[dsp::space::mixIndex] == Approx (1.0f));
        CHECK (p.sendDb.has_value());
        CHECK (*p.sendDb < 0.0f);
    }

    // 3. Early reflection tap timing & gains from Space.cpp constants
    {
        // Hall: spread=1.6, level=0.28 -> tap 1 = 11.36 ms (gain 0.238, L), tap 8 = 78.88 ms (gain 0.0784, R)
        const auto hallTaps = EffectEditor::spaceReverbEarlyTaps (3);
        REQUIRE (hallTaps.size() == 8);
        CHECK (hallTaps[0].timeMs == Approx (11.36f).margin (0.01f));
        CHECK (hallTaps[0].gain == Approx (0.238f).margin (0.001f));
        CHECK_FALSE (hallTaps[0].isRight);
        CHECK (hallTaps[7].timeMs == Approx (78.88f).margin (0.01f));
        CHECK (hallTaps[7].gain == Approx (0.0784f).margin (0.001f));
        CHECK (hallTaps[7].isRight);
        for (size_t i = 0; i < 8; ++i)
            CHECK (hallTaps[i].isRight == ((i % 2) != 0));

        // Room, Chamber, Ambience have 8 taps; Plate (2) and Spring (4) have ZERO separate taps
        CHECK (EffectEditor::spaceReverbEarlyTaps (0).size() == 8);
        CHECK (EffectEditor::spaceReverbEarlyTaps (1).size() == 8);
        CHECK (EffectEditor::spaceReverbEarlyTaps (2).empty());
        CHECK (EffectEditor::spaceReverbEarlyTaps (4).empty());
        CHECK (EffectEditor::spaceReverbEarlyTaps (5).size() == 8);
    }

    // 4. Time span covers minimum (0 ms + 0.10 s) through maximum (250 ms + 12.0 s = 12.25 s -> 12.50 s)
    CHECK (EffectEditor::spaceReverbTimeSpanMs (0.0f, 0.10f) == Approx (150.0f));
    CHECK (EffectEditor::spaceReverbTimeSpanMs (20.0f, 1.14f) == Approx (1250.0f));
    CHECK (EffectEditor::spaceReverbTimeSpanMs (65.0f, 2.80f) == Approx (3000.0f));
    CHECK (EffectEditor::spaceReverbTimeSpanMs (5.0f, 1.60f) == Approx (2000.0f));
    CHECK (EffectEditor::spaceReverbTimeSpanMs (5.0f, 0.35f) == Approx (400.0f));
    CHECK (EffectEditor::spaceReverbTimeSpanMs (250.0f, 12.0f) >= 12250.0f);

    // 5. Formatting & parsing precision across units (ms, s, Hz, kHz, dB, %, Type names)
    CHECK (EffectEditor::formatSpaceReverbParamValue ("type", 3.0) == "Hall");
    CHECK (EffectEditor::formatSpaceReverbParamValue ("preDelay", 20.0) == "20 ms");
    CHECK (EffectEditor::formatSpaceReverbParamValue ("decay", 1.14) == "1.14 s");
    CHECK (EffectEditor::formatSpaceReverbParamValue ("damping", 6000.0) == "6.00 kHz");
    CHECK (EffectEditor::formatSpaceReverbParamValue ("modulation", 0.20) == "20%");
    CHECK (EffectEditor::formatSpaceReverbParamValue ("width", 1.0) == "100%");
    CHECK (EffectEditor::formatSpaceReverbParamValue ("lowCut", 20.0) == "20 Hz");
    CHECK (EffectEditor::formatSpaceReverbParamValue ("highCut", 20000.0) == "20.00 kHz");
    CHECK (EffectEditor::formatSpaceReverbParamValue ("duck", 0.0) == "0.0 dB");
    CHECK (EffectEditor::formatSpaceReverbParamValue ("duck", -3.5) == "-3.5 dB");
    CHECK (EffectEditor::formatSpaceReverbParamValue ("mix", 0.25) == "25%");

    CHECK (EffectEditor::parseSpaceReverbParamText ("decay", "1.14 s").value_or (-1.0f) == Approx (1.14f));
    CHECK (EffectEditor::parseSpaceReverbParamText ("decay", "500 ms").value_or (-1.0f) == Approx (0.5f));
    CHECK (EffectEditor::parseSpaceReverbParamText ("preDelay", "45ms").value_or (-1.0f) == Approx (45.0f));
    CHECK (EffectEditor::parseSpaceReverbParamText ("damping", "4.5 kHz").value_or (-1.0f) == Approx (4500.0f));
    CHECK (EffectEditor::parseSpaceReverbParamText ("lowCut", "400 Hz").value_or (-1.0f) == Approx (400.0f));
    CHECK (EffectEditor::parseSpaceReverbParamText ("highCut", "20k").value_or (-1.0f) == Approx (20000.0f));
    CHECK (EffectEditor::parseSpaceReverbParamText ("modulation", "35%").value_or (-1.0f) == Approx (0.35f));
    CHECK (EffectEditor::parseSpaceReverbParamText ("duck", "-4.5 dB").value_or (1.0f) == Approx (-4.5f));
    CHECK (EffectEditor::parseSpaceReverbParamText ("duck", "4.5").value_or (1.0f) == Approx (-4.5f));
    CHECK (EffectEditor::parseSpaceReverbParamText ("type", "Plate").value_or (-1.0f) == Approx (2.0f));

    // 6. Meter fill & peak readout calibration
    CHECK (EffectEditor::spaceReverbMeterFillFraction (0.0f) == Approx (0.0f));
    CHECK (EffectEditor::spaceReverbMeterFillFraction (dbToLin (-48.0f)) == Approx (0.0f).margin (0.002f));
    CHECK (EffectEditor::spaceReverbMeterFillFraction (dbToLin (0.0f)) == Approx (48.0f / 54.0f).margin (0.002f));
    CHECK (EffectEditor::spaceReverbMeterFillFraction (dbToLin (6.0f)) == Approx (1.0f));
    CHECK (EffectEditor::formatSpaceReverbPeakDb (0.0f) == juce::String::fromUTF8 ("-\xe2\x88\x9e"));
    CHECK (EffectEditor::formatSpaceReverbPeakDb (dbToLin (-0.9f)) == "-0.9");

    // 7. Built-in Help guide registered and covers Decay/Reflections + Damping vs High cut
    const auto* guide = guides::find ("mr-space-reverb");
    REQUIRE (guide != nullptr);
    CHECK (guide->steps.size() >= 4);
    std::string combined = guide->summary;
    for (const auto& st : guide->steps)
        combined += " " + st.title + " " + st.body;
    CHECK (combined.find ("Decay") != std::string::npos);
    CHECK (combined.find ("Reflections") != std::string::npos);
    CHECK (combined.find ("Damping") != std::string::npos);
    CHECK (combined.find ("High cut") != std::string::npos);

    // 8. Static source hygiene on EffectEditor.h/.cpp & mr-space-reverb.json
    const std::filesystem::path srcRoot (MS_SOURCE_DIR);
    for (const auto& rel : { "src/app/views/EffectEditor.h", "src/app/views/EffectEditor.cpp", "resources/guides/mr-space-reverb.json" })
    {
        const auto p = srcRoot / rel;
        std::ifstream f (p, std::ios::binary);
        REQUIRE (f.good());
        const std::string raw ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char>());
        CHECK (raw.find ("\r\n") == std::string::npos);
        const bool allAscii = std::all_of (raw.begin(), raw.end(), [] (unsigned char c) { return c <= 127; });
        CHECK (allAscii);
        if (std::string (rel).rfind ("src/", 0) == 0)
        {
            CHECK (raw.find ("juce::Colours::") == std::string::npos);
            CHECK_FALSE (std::regex_search (raw, std::regex (R"(juce::Colour\s*\(\s*0x)")));
        }
    }
}

TEST_CASE ("Mr Space Reverb v5.1 UI interactions, expanded graph vs meters, presets, A/B, Looks, zoom, isolation & QA captures", "[ui][spaceReverb]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
    applyLook ("moss-signal");
    lnf.applyTokens();

    Studio studio;
    auto& song = studio.project();
    const auto fxId = song.addEffect (0, "spaceReverb");
    const auto fxCh4 = song.addEffect (1, "spaceReverb");
    const auto fxRev = song.addEffect (0, "reverb");
    const auto fxDel = song.addEffect (0, "delay");
    const auto fxEcho = song.addEffect (0, "echoDelay");

    EffectEditor editor (studio, fxId);
    editor.setLookAndFeel (&lnf);
    editor.setSize (960, 508);

    // 1. Default runtime lacks authoritative per-insert stereo peaks -> meters omitted & graph expanded!
    CHECK_FALSE (editor.spaceReverbMetersVisible());
    const auto expandedGraph = editor.spaceReverbGraphBoundsLogical();
    CHECK (expandedGraph.getX() == Approx (22.0f));
    CHECK (expandedGraph.getWidth() == Approx (698.0f));

    // Enabling authoritative insert telemetry reveals both meter wells and restores 520 px graph
    editor.setSpaceReverbInsertTelemetry (EffectEditor::SpaceReverbInsertTelemetry { true, dbToLin (-0.9f), dbToLin (-1.1f), dbToLin (-3.4f), dbToLin (-3.7f) });
    CHECK (editor.spaceReverbMetersVisible());
    const auto meteredGraph = editor.spaceReverbGraphBoundsLogical();
    CHECK (meteredGraph.getX() == Approx (112.0f));
    CHECK (meteredGraph.getWidth() == Approx (520.0f));
    editor.setSpaceReverbInsertTelemetry (std::nullopt);
    CHECK_FALSE (editor.spaceReverbMetersVisible());

    // 2. Switching Decay <-> Reflections never mutates parameters or dirties preset
    const auto paramsInit = song.findEffect (fxId)->params;
    CHECK (editor.spaceReverbViewMode() == 0);
    editor.setSpaceReverbViewMode (1);
    CHECK (editor.spaceReverbViewMode() == 1);
    CHECK (song.findEffect (fxId)->params == paramsInit);
    editor.setSpaceReverbViewMode (0);
    CHECK (editor.spaceReverbViewMode() == 0);

    // 3. Direct text commits for all 10 controls + Undo / Redo + A/B bank copy both ways
    REQUIRE (editor.commitSpaceReverbValueText ("type", "Plate"));
    CHECK (song.findEffect (fxId)->params["type"] == Approx (2.0f));
    REQUIRE (editor.commitSpaceReverbValueText ("preDelay", "45 ms"));
    CHECK (song.findEffect (fxId)->params["preDelay"] == Approx (45.0f));
    REQUIRE (editor.commitSpaceReverbValueText ("decay", "1.50 s"));
    CHECK (song.findEffect (fxId)->params["decay"] == Approx (1.50f));
    REQUIRE (editor.commitSpaceReverbValueText ("damping", "6.00 kHz"));
    CHECK (song.findEffect (fxId)->params["damping"] == Approx (6000.0f));
    REQUIRE (editor.commitSpaceReverbValueText ("modulation", "35%"));
    CHECK (song.findEffect (fxId)->params["modulation"] == Approx (0.35f));
    REQUIRE (editor.commitSpaceReverbValueText ("width", "85%"));
    CHECK (song.findEffect (fxId)->params["width"] == Approx (0.85f));
    REQUIRE (editor.commitSpaceReverbValueText ("lowCut", "400 Hz"));
    CHECK (song.findEffect (fxId)->params["lowCut"] == Approx (400.0f));
    REQUIRE (editor.commitSpaceReverbValueText ("highCut", "6.5 kHz"));
    CHECK (song.findEffect (fxId)->params["highCut"] == Approx (6500.0f));
    REQUIRE (editor.commitSpaceReverbValueText ("duck", "-3.5 dB"));
    CHECK (song.findEffect (fxId)->params["duck"] == Approx (-3.5f));
    REQUIRE (editor.commitSpaceReverbValueText ("mix", "100%"));
    CHECK (song.findEffect (fxId)->params["mix"] == Approx (1.0f));

    // Undo / Redo restores previous value cleanly
    studio.undo();
    CHECK (song.findEffect (fxId)->params.count ("mix") == 0);
    studio.redo();
    CHECK (song.findEffect (fxId)->params.at ("mix") == Approx (1.0f));

    // A/B bank independence & copy both directions
    editor.selectBank (1);
    REQUIRE (editor.commitSpaceReverbValueText ("decay", "4.20 s"));
    CHECK (song.findEffect (fxId)->params["decay"] == Approx (4.20f));
    editor.selectBank (0);
    CHECK (song.findEffect (fxId)->params["decay"] == Approx (1.50f));
    editor.copyActiveBankToOther(); // A -> B
    editor.selectBank (1);
    CHECK (song.findEffect (fxId)->params["decay"] == Approx (1.50f));
    REQUIRE (editor.commitSpaceReverbValueText ("decay", "0.40 s"));
    editor.copyActiveBankToOther(); // B -> A
    editor.selectBank (0);
    CHECK (song.findEffect (fxId)->params["decay"] == Approx (0.40f));

    // Controls - 10 drawer open/close
    CHECK (editor.controlsDrawerParamCount() == 10);
    editor.setControlsDrawerOpen (true);
    CHECK (editor.isControlsDrawerOpen());
    editor.setControlsDrawerOpen (false);

    // 4. All 6 types + all 10 factory presets render cleanly without crash
    for (int t = 0; t < 6; ++t)
    {
        REQUIRE (editor.commitSpaceReverbValueText ("type", juce::String (t)));
        editor.setSpaceReverbViewMode (0);
        CHECK (countNonUniformPixels (editor.createComponentSnapshot (editor.getLocalBounds(), false)) > 5000);
        editor.setSpaceReverbViewMode (1);
        CHECK (countNonUniformPixels (editor.createComponentSnapshot (editor.getLocalBounds(), false)) > 5000);
    }
    editor.setSpaceReverbViewMode (0);

    for (const auto& p : dsp::builtInPresets (dsp::EffectType::spaceReverb))
    {
        const auto vals = dsp::valuesFor (dsp::EffectType::spaceReverb, p);
        if (auto* e = studio.project().findEffect (fxId))
        {
            const auto& sp = dsp::space::specs();
            for (size_t i = 0; i < sp.size() && i < vals.size(); ++i)
                e->params[sp[i].id] = vals[i];
        }
        studio.changed();
        CHECK (countNonUniformPixels (editor.createComponentSnapshot (editor.getLocalBounds(), false)) > 5000);
    }

    // 5. All 6 zoom scales (50%, 75%, 100%, 125%, 150%, 200%) + all 14 factory Looks + custom JSON Look
    for (const float sc : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
    {
        editor.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (508.0f * sc));
        const auto snap = editor.createComponentSnapshot (editor.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 3000);
    }
    editor.setSize (960, 508);

    for (const auto& lk : factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        editor.sendLookAndFeelChange();
        const auto snap = editor.createComponentSnapshot (editor.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 5000);
    }

    // Custom portable JSON Look
    {
        auto doc = lookToThemeDocument (factoryLooks().front());
        doc.id = "custom-space-qa";
        doc.name = "Custom Space QA";
        applyThemeDocument (doc);
        lnf.applyTokens();
        editor.sendLookAndFeelChange();
        CHECK (countNonUniformPixels (editor.createComponentSnapshot (editor.getLocalBounds(), false)) > 5000);
    }

    applyLook ("moss-signal");
    lnf.applyTokens();
    editor.sendLookAndFeelChange();

    // 6. Hidden editor stops its timer cleanly
    editor.setVisible (true);
    CHECK (editor.spaceReverbTimerRunning());
    editor.setVisible (false);
    CHECK_FALSE (editor.spaceReverbTimerRunning());
    editor.setVisible (true);
    CHECK (editor.spaceReverbTimerRunning());

    // 7. Optional QA Evidence Captures, Audio Parity vs Baseline, CPU & Adjacent Isolation
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_SPACE_REVERB_CAPTURE_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (capDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        auto applyParams = [&] (model::Id targetId, const std::array<float, 10>& vals, bool bypassFlag)
        {
            if (auto* e = studio.project().findEffect (targetId))
            {
                e->bypassed = bypassFlag;
                const auto& sp = dsp::space::specs();
                for (size_t i = 0; i < 10; ++i)
                    e->params[sp[i].id] = vals[i];
            }
            studio.changed();
        };

        auto applyPresetById = [&] (model::Id targetId, const char* presetId, bool bypassFlag)
        {
            for (const auto& p : dsp::builtInPresets (dsp::EffectType::spaceReverb))
            {
                if (p.id == presetId)
                {
                    const auto vals = dsp::valuesFor (dsp::EffectType::spaceReverb, p);
                    std::array<float, 10> arr {};
                    for (size_t i = 0; i < 10; ++i) arr[i] = vals[i];
                    applyParams (targetId, arr, bypassFlag);
                    return;
                }
            }
            FAIL ("Preset not found");
        };

        // Frame 01: Hall Decay (Custom 1.14 s, Moss & Signal, metered) on a fresh editor so header reads Custom *
        {
            const auto fxCustom = song.addEffect (0, "spaceReverb");
            applyParams (fxCustom, { 3.0f, 20.0f, 1.14f, 6000.0f, 0.2f, 1.0f, 20.0f, 20000.0f, 0.0f, 0.25f }, false);
            EffectEditor customEd (studio, fxCustom);
            customEd.setLookAndFeel (&lnf);
            applyLook ("moss-signal"); lnf.applyTokens(); customEd.sendLookAndFeelChange();
            customEd.setSpaceReverbViewMode (0);
            customEd.setSpaceReverbInsertTelemetry (EffectEditor::SpaceReverbInsertTelemetry { true, dbToLin (-0.9f), dbToLin (-1.1f), dbToLin (-3.4f), dbToLin (-3.7f) });
            customEd.setSize (960, 508);
            savePng (customEd.createComponentSnapshot (customEd.getLocalBounds(), false), outDir / "actual_01_hall_decay.png");

            // Expanded production mode (no insert stereo telemetry -> graph expands cleanly!)
            customEd.setSpaceReverbInsertTelemetry (std::nullopt);
            savePng (customEd.createComponentSnapshot (customEd.getLocalBounds(), false), outDir / "actual_expanded_no_meters.png");

            // Frame 02: Hall Reflections (Moss & Signal, metered)
            customEd.setSpaceReverbInsertTelemetry (EffectEditor::SpaceReverbInsertTelemetry { true, dbToLin (-0.9f), dbToLin (-1.1f), dbToLin (-3.4f), dbToLin (-3.7f) });
            customEd.setSpaceReverbViewMode (1);
            savePng (customEd.createComponentSnapshot (customEd.getLocalBounds(), false), outDir / "actual_02_hall_reflections.png");
        }

        // Frame 03: Lead vocal plate (Porcelain, Reflections empty state)
        applyLook ("porcelain"); lnf.applyTokens(); editor.sendLookAndFeelChange();
        applyPresetById (fxId, "vocalLeadPlate", false);
        editor.setSpaceReverbViewMode (1);
        editor.setSpaceReverbInsertTelemetry (EffectEditor::SpaceReverbInsertTelemetry { true, dbToLin (-0.9f), dbToLin (-1.1f), dbToLin (-25.2f), dbToLin (-25.6f) });
        savePng (editor.createComponentSnapshot (editor.getLocalBounds(), false), outDir / "actual_03_plate_porcelain.png");

        // Frame 04: Lead vocal ballad hall (Studio Night, channel insert)
        {
            EffectEditor chEd (studio, fxCh4);
            chEd.setLookAndFeel (&lnf);
            applyLook ("studio-night"); lnf.applyTokens(); chEd.sendLookAndFeelChange();
            applyPresetById (fxCh4, "vocalBalladHall", false);
            chEd.setSpaceReverbViewMode (0);
            chEd.setSpaceReverbInsertTelemetry (EffectEditor::SpaceReverbInsertTelemetry { true, dbToLin (-0.9f), dbToLin (-1.1f), dbToLin (-24.1f), dbToLin (-24.4f) });
            chEd.setSize (960, 508);
            savePng (chEd.createComponentSnapshot (chEd.getLocalBounds(), false), outDir / "actual_04_ballad_hall_studio_night.png");

            // Frame 05: Electric guitar spring (Ember, mono return)
            applyLook ("ember"); lnf.applyTokens(); chEd.sendLookAndFeelChange();
            applyPresetById (fxCh4, "electricSpring", false);
            chEd.setSpaceReverbViewMode (0);
            chEd.setSpaceReverbInsertTelemetry (EffectEditor::SpaceReverbInsertTelemetry { true, dbToLin (-0.9f), dbToLin (-1.1f), dbToLin (-21.2f), dbToLin (-21.2f) });
            savePng (chEd.createComponentSnapshot (chEd.getLocalBounds(), false), outDir / "actual_05_spring_ember.png");

            // Frame 06: Tight ambience bypassed (Moss & Signal, empty silent meters)
            applyLook ("moss-signal"); lnf.applyTokens(); chEd.sendLookAndFeelChange();
            applyPresetById (fxCh4, "tightAmbience", true);
            chEd.setSpaceReverbViewMode (0);
            chEd.setSpaceReverbInsertTelemetry (EffectEditor::SpaceReverbInsertTelemetry { true, 0.0f, 0.0f, 0.0f, 0.0f });
            savePng (chEd.createComponentSnapshot (chEd.getLocalBounds(), false), outDir / "actual_06_ambience_bypassed.png");
        }

        // High Contrast + 50% Compact + Controls Drawer captures
        applyLook ("high-contrast"); lnf.applyTokens(); editor.sendLookAndFeelChange();
        applyParams (fxId, { 3.0f, 20.0f, 1.14f, 6000.0f, 0.2f, 1.0f, 20.0f, 20000.0f, 0.0f, 0.25f }, false);
        editor.setSpaceReverbViewMode (0);
        editor.setSpaceReverbInsertTelemetry (std::nullopt);
        editor.setSize (960, 508);
        savePng (editor.createComponentSnapshot (editor.getLocalBounds(), false), outDir / "actual_high_contrast.png");

        applyLook ("moss-signal"); lnf.applyTokens(); editor.sendLookAndFeelChange();
        editor.setSize (480, 254);
        savePng (editor.createComponentSnapshot (editor.getLocalBounds(), false), outDir / "actual_compact_50pct.png");
        editor.setSize (960, 508);
        editor.setControlsDrawerOpen (true);
        savePng (editor.createComponentSnapshot (editor.getLocalBounds(), false), outDir / "actual_controls_drawer.png");
        editor.setControlsDrawerOpen (false);

        // Adjacent plugin isolation check (pixel-identical vs baseline!)
        const auto baseDirStr = juce::SystemStats::getEnvironmentVariable ("MS_SPACE_REVERB_BASELINE_DIR", "");
        if (baseDirStr.isNotEmpty())
        {
            const std::filesystem::path baseDir (baseDirStr.toStdString());
            auto checkAdjacent = [&] (model::Id id, const std::string& basePngName)
            {
                EffectEditor adj (studio, id);
                adj.setLookAndFeel (&lnf);
                adj.setSize (960, 508);
                const auto afterImg = adj.createComponentSnapshot (adj.getLocalBounds(), false);
                const auto beforeImg = juce::ImageFileFormat::loadFrom (juce::File ((baseDir / basePngName).string()));
                REQUIRE (beforeImg.isValid());
                CHECK (imagesEqual (beforeImg, afterImg));
            };
            checkAdjacent (fxRev,  "before_legacy_reverb.png");
            checkAdjacent (fxDel,  "before_legacy_delay.png");
            checkAdjacent (fxEcho, "before_echo_delay.png");

            // Bit-exact deterministic audio parity check vs baseline
            const auto afterAudio = renderSpaceReverbParitySuite();
            std::vector<float> beforeAudio (afterAudio.size(), 0.0f);
            {
                std::ifstream bf (baseDir / "audio_before.f32", std::ios::binary);
                REQUIRE (bf.good());
                bf.read (reinterpret_cast<char*> (beforeAudio.data()),
                         static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));
                REQUIRE (bf.gcount() == static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));
            }
            float maxDiff = 0.0f;
            for (size_t i = 0; i < afterAudio.size(); ++i)
                maxDiff = std::max (maxDiff, std::fabs (afterAudio[i] - beforeAudio[i]));
            CHECK (maxDiff == 0.0f);
            std::ofstream pf (outDir / "parity_summary.txt");
            pf << "samples=" << afterAudio.size() << "\nmaxDiff=" << maxDiff << "\n";
        }

        // UI CPU benchmark (open 100 paints + idle timer ticks + hidden)
        {
            juce::Image buf (juce::Image::ARGB, 960, 508, true);
            juce::Graphics g (buf);
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < 100; ++i)
                editor.paintEntireComponent (g, false);
            const double activeMs = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();

            editor.setVisible (false);
            const bool timerRunningHidden = editor.spaceReverbTimerRunning();
            editor.setVisible (true);

            std::ofstream cf (outDir / "cpu_after.txt");
            cf << "after_100_paints_ms=" << activeMs << "\n"
               << "after_per_frame_ms=" << (activeMs / 100.0) << "\n"
               << "timer_running_when_hidden=" << (timerRunningHidden ? 1 : 0) << "\n";
        }
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
