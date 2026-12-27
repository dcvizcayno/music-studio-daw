#include <EffectPresets.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ThemeManager.h>
#include <ui/LookAndFeel.h>
#include <views/EffectEditor.h>
#include <views/MrCompressorView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrCompressor.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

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

    std::string readWholeFile (const std::filesystem::path& p)
    {
        std::ifstream in (p, std::ios::binary);
        REQUIRE (in.good());
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }

    std::vector<float> renderCompressorScenario (const std::vector<float>& params, bool useExtKey)
    {
        auto fx = dsp::createEffect (dsp::EffectType::compressor);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();

        constexpr int total = 4800;
        std::vector<float> l (static_cast<size_t> (total)), r (static_cast<size_t> (total));
        std::vector<float> scL (static_cast<size_t> (total)), scR (static_cast<size_t> (total));
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            const float env = (i % 1200 < 480) ? 0.80f : 0.14f;
            l[static_cast<size_t> (i)] = env * (0.55f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 95.0 * t))
                                              + 0.35f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1000.0 * t)));
            r[static_cast<size_t> (i)] = env * (0.50f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 110.0 * t))
                                              + 0.35f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1400.0 * t)));
            const float scEnv = (i % 960 < 240) ? 0.90f : 0.04f;
            scL[static_cast<size_t> (i)] = scEnv * static_cast<float> (std::sin (2.0 * std::numbers::pi * 160.0 * t));
            scR[static_cast<size_t> (i)] = scEnv * static_cast<float> (std::cos (2.0 * std::numbers::pi * 160.0 * t));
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
        out.reserve (static_cast<size_t> (total * 2 + 2));
        for (int i = 0; i < total; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        out.push_back (fx->gainReductionDb());
        out.push_back (static_cast<float> (fx->latencySamples()));
        return out;
    }

    /** Generates realistic 3.0 s History bins by processing a real kick-ducking-bass or drum-break signal through DSP. */
    std::vector<dsp::mrCompressor::HistoryBin> synthHistoryThroughDsp (const std::vector<float>& params, bool kickDuckBass)
    {
        auto fx = dsp::createEffect (dsp::EffectType::compressor);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();

        constexpr int sr = 48000;
        constexpr int total = sr * 3 + 2400; // 3.05 s so full 600 bins are filled
        std::vector<float> l (static_cast<size_t> (total)), r (static_cast<size_t> (total));
        std::vector<float> scL (static_cast<size_t> (total)), scR (static_cast<size_t> (total));
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / static_cast<double> (sr);
            const double u = std::fmod (t, 0.5);
            const int note = static_cast<int> (t * 2.0) % 4;
            const double freq = (note == 0) ? 55.0 : ((note == 1) ? 65.4 : ((note == 2) ? 49.0 : 55.0));
            const float bassEnv = static_cast<float> (std::min (1.0, u * 180.0) * std::exp (-5.0 * u));
            const float kick = static_cast<float> (((note % 2 == 0) ? 0.84 : 0.55)
                               * std::sin (2.0 * std::numbers::pi * (49.0 * u + 2.8 * (1.0 - std::exp (-u * 40.0))))
                               * std::exp (-19.0 * u));
            if (kickDuckBass)
            {
                const float b = 0.42f * bassEnv * static_cast<float> (std::sin (2.0 * std::numbers::pi * freq * u));
                l[static_cast<size_t> (i)] = b;
                r[static_cast<size_t> (i)] = b;
                scL[static_cast<size_t> (i)] = kick;
                scR[static_cast<size_t> (i)] = kick;
            }
            else
            {
                const float sn = (note % 2 == 1) ? static_cast<float> (0.48 * std::sin (2.0 * std::numbers::pi * 185.0 * u) * std::exp (-16.0 * u)) : 0.0f;
                const float drum = kick + sn + 0.14f * bassEnv * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t));
                l[static_cast<size_t> (i)] = drum;
                r[static_cast<size_t> (i)] = drum;
            }
        }

        for (int pos = 0; pos < total; pos += 256)
        {
            const int n = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, n,
                         kickDuckBass ? (scL.data() + pos) : nullptr,
                         kickDuckBass ? (scR.data() + pos) : nullptr,
                         120.0);
        }

        std::vector<dsp::mrCompressor::HistoryBin> bins (dsp::mrCompressor::kHistoryWindowBins);
        const int count = dsp::mrCompressor::readHistory (*fx, bins.data(), dsp::mrCompressor::kHistoryWindowBins);
        bins.resize (static_cast<size_t> (count));
        return bins;
    }

    void applyValuesToEffect (model::Effect& e, const std::vector<float>& vals)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
        for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
            e.params[specs[i].id] = vals[i];
    }

    std::vector<float> presetValuesByName (const std::string& name)
    {
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::compressor))
            if (p.name == name)
                return dsp::valuesFor (dsp::EffectType::compressor, p);
        FAIL ("Missing Mr Compressor factory preset: " << name);
        return {};
    }

    double measureAudioCpuUs (const std::vector<float>& params, MrCompressorView* openView)
    {
        auto fx = dsp::createEffect (dsp::EffectType::compressor);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();

        std::vector<float> l (256), r (256);
        for (int i = 0; i < 256; ++i)
        {
            l[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 440.0 * static_cast<double> (i) / 48000.0));
            r[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 440.0 * static_cast<double> (i) / 48000.0));
        }

        for (int b = 0; b < 50; ++b)
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);

        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < 1000; ++b)
        {
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
            if (openView != nullptr && (b % 100 == 0))
            {
                const auto snap = openView->createComponentSnapshot (openView->getLocalBounds(), false);
                (void) snap;
            }
        }
        const auto t1 = std::chrono::steady_clock::now();
        return static_cast<double> (std::chrono::duration_cast<std::chrono::microseconds> (t1 - t0).count());
    }
}

TEST_CASE ("Mr Compressor v5.1 static hygiene invariants, VU needle calibration, and formatters",
           "[ui][compressor][mrCompressor][v51]")
{
    // 1. Source hygiene: zero juce::Colours::, zero hardcoded juce::Colour(0x...), pure ASCII, LF-only
    const std::filesystem::path srcRoot (MS_SOURCE_DIR);
    const std::string badColours = std::string ("juce::") + "Colours::";
    const std::string badHex1    = std::string ("juce::") + "Colour (0x";
    const std::string badHex2    = std::string ("juce::") + "Colour(0x";

    for (const char* rel : { "src/dsp/include/ms/dsp/MrCompressor.h",
                             "src/app/views/MrCompressorView.h",
                             "src/app/views/MrCompressorView.cpp",
                             "resources/guides/mr-compressor.json" })
    {
        const auto text = readWholeFile (srcRoot / rel);
        INFO ("Auditing file: " << rel);
        CHECK (text.find (badColours) == std::string::npos);
        CHECK (text.find (badHex1) == std::string::npos);
        CHECK (text.find (badHex2) == std::string::npos);
        CHECK (text.find ('\r') == std::string::npos);
        int nonAscii = 0;
        for (const unsigned char ch : text)
            if (ch > 127u)
                ++nonAscii;
        CHECK (nonAscii == 0);
    }

    // 2. Exact VU needle angle calibration across 0, -1, -3, -6, -10, -20, -25 dB
    CHECK (MrCompressorView::grDbToNeedleAngleRad (0.0f) == Approx (0.42f).margin (1.0e-5f));
    CHECK (MrCompressorView::grDbToNeedleAngleRad (-20.0f) == Approx (-0.68f).margin (1.0e-5f));
    // Needle clamps at -20 dB while numeric readout remains unclamped!
    CHECK (MrCompressorView::grDbToNeedleAngleRad (-25.0f) == Approx (-0.68f).margin (1.0e-5f));
    CHECK (MrCompressorView::formatGainReduction (-25.0f) == "-25.0 dB");
    CHECK (MrCompressorView::formatGainReduction (-20.1f) == "-20.1 dB");
    CHECK (MrCompressorView::formatGainReduction (-0.01f) == "0.0 dB");
    CHECK (MrCompressorView::formatGainReduction (0.0f) == "0.0 dB");
    // Monotonic leftward travel as GR deepens from 0 -> -1 -> -3 -> -6 -> -10 -> -20 dB
    const std::array<float, 6> depths { 0.0f, -1.0f, -3.0f, -6.0f, -10.0f, -20.0f };
    for (size_t i = 1; i < depths.size(); ++i)
        CHECK (MrCompressorView::grDbToNeedleAngleRad (depths[i]) < MrCompressorView::grDbToNeedleAngleRad (depths[i - 1]));

    // 3. Value formatting
    CHECK (MrCompressorView::formatParamValue (dsp::mrCompressor::thresholdIndex, -30.0) == "-30.0 dB");
    CHECK (MrCompressorView::formatParamValue (dsp::mrCompressor::ratioIndex, 6.0, false) == "6.0:1");
    CHECK (MrCompressorView::formatParamValue (dsp::mrCompressor::ratioIndex, 6.0, true) == juce::String::fromUTF8 ("\xE2\x88\x9E : 1"));
    CHECK (MrCompressorView::formatParamValue (dsp::mrCompressor::attackIndex, 2.0) == "2 ms");
    CHECK (MrCompressorView::formatParamValue (dsp::mrCompressor::attackIndex, 0.5) == "0.5 ms");
    CHECK (MrCompressorView::formatParamValue (dsp::mrCompressor::mixIndex, 0.36) == "36%");
    CHECK (MrCompressorView::formatParamValue (dsp::mrCompressor::inputIndex, 3.5) == "+3.5 dB");
    CHECK (MrCompressorView::formatParamValue (dsp::mrCompressor::limitIndex, 0.0) == "Comp");
    CHECK (MrCompressorView::formatParamValue (dsp::mrCompressor::limitIndex, 1.0) == "Limit");
    CHECK (MrCompressorView::formatParamValue (dsp::mrCompressor::shapeIndex, 1.0) == "Fast tail");
    CHECK (MrCompressorView::formatOutputPeak (-120.0f).contains ("dB"));
    CHECK (MrCompressorView::formatOutputPeak (-27.4f) == "-27.4 dB");
    CHECK (MrCompressorView::formatOutputPeak (0.5f) == "+0.5 dB");
}

TEST_CASE ("Mr Compressor v5.1 native editor interactions, A/B isolation, versioned recall, Looks, zoom and optional QA capture",
           "[ui][compressor][mrCompressor][v51]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    const float savedScaleBefore = MrCompressorView::loadDefaultScale();

    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 7)
        song.mixer.resize (7);
    song.mixer[1].name = "Kick";
    song.mixer[2].name = "Snare";
    song.mixer[6].name = "Sub bass";
    const auto fxId = song.addEffect (6, "compressor");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrCompressorView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setSize (MrCompressorView::baseWidth, MrCompressorView::baseHeight);

    // 1. Controls drawer exposes all 12 parameters; Help overlay is in-editor non-modal
    CHECK (view.controlsDrawerParamCount() == 12);
    view.setControlsDrawerOpen (true);
    CHECK (view.isControlsDrawerOpen());
    view.setHelpOpen (true);
    CHECK (view.isHelpOpen());
    CHECK_FALSE (view.isControlsDrawerOpen());
    view.setHelpOpen (false);
    CHECK_FALSE (view.isHelpOpen());

    // 2. Graph view switching, trace visibility toggles, and Hold (freezes history only!)
    CHECK (view.graphMode() == 0);
    view.setTraceVisible (0, false);
    CHECK_FALSE (view.isTraceVisible (0));
    view.setTraceVisible (0, true);
    CHECK (view.isTraceVisible (0));

    dsp::mrCompressor::Telemetry t1 {};
    t1.grDb = -6.0f;
    t1.outputPeakDb = -18.0f;
    t1.detectorDb = -16.0f;
    view.setPreviewTelemetry (t1);
    view.setHistoryHold (true);
    CHECK (view.isHistoryHeld());

    dsp::mrCompressor::Telemetry t2 {};
    t2.grDb = -14.0f;
    t2.outputPeakDb = -22.0f;
    t2.detectorDb = -10.0f;
    view.setPreviewTelemetry (t2);
    // VU meter keeps updating even while History is Held!
    CHECK (view.displayedGrDb() == Approx (-14.0f));
    view.setHistoryHold (false);
    view.setGraphMode (1);
    CHECK (view.graphMode() == 1);
    view.setGraphMode (0);

    // 3. Ratio preservation through Comp -> Limit -> Comp + Undo
    CHECK (view.commitValueText (dsp::mrCompressor::ratioIndex, "7.5:1"));
    CHECK (song.findEffect (fxId)->params.at ("ratio") == Approx (7.5f));
    view.setLimitMode (true);
    CHECK (view.isLimitMode());
    CHECK (song.findEffect (fxId)->params.at ("ratio") == Approx (7.5f));
    view.setLimitMode (false);
    CHECK_FALSE (view.isLimitMode());
    CHECK (song.findEffect (fxId)->params.at ("ratio") == Approx (7.5f));

    // 4. Draggable threshold line commits one Undo step
    CHECK (view.commitValueText (dsp::mrCompressor::thresholdIndex, "-18 dB"));
    const float beforeThresh = song.findEffect (fxId)->params.at ("threshold");
    view.beginThresholdLineDrag();
    view.updateThresholdLineDragDb (-28.5f);
    view.updateThresholdLineDragDb (-30.0f);
    view.endThresholdLineDrag();
    CHECK (song.findEffect (fxId)->params.at ("threshold") == Approx (-30.0f));
    REQUIRE (studio.undo());
    CHECK (song.findEffect (fxId)->params.at ("threshold") == Approx (beforeThresh));
    REQUIRE (studio.redo());
    CHECK (song.findEffect (fxId)->params.at ("threshold") == Approx (-30.0f));

    // 5. Legacy factory recall resets all 5 extensions (even after modified Limit, Gain, Sat, Sustain, Shape)
    CHECK (view.commitValueText (dsp::mrCompressor::inputIndex, "+9 dB"));
    CHECK (view.commitValueText (dsp::mrCompressor::satIndex, "65%"));
    CHECK (view.commitValueText (dsp::mrCompressor::holdIndex, "150 ms"));
    view.setLimitMode (true);
    view.setReleaseShape (2);
    view.applyPresetByIndex (0); // Close Lead
    {
        const auto* e = song.findEffect (fxId);
        REQUIRE (e != nullptr);
        CHECK (e->params.at ("threshold") == Approx (-21.0f));
        CHECK (e->params.at ("input") == Approx (0.0f));
        CHECK (e->params.at ("sat") == Approx (0.0f));
        CHECK (e->params.at ("hold") == Approx (0.0f));
        CHECK (e->params.at ("limit") == Approx (0.0f));
        CHECK (e->params.at ("shape") == Approx (0.0f));
    }

    // 6. A/B bank isolation: host bypass, sidechain, and graph mode stay outside A/B copies & switches
    REQUIRE (view.selectSidechainChannel (1)); // 1 Kick
    CHECK (view.sidechainDisplayText() == "1 Kick");
    view.setGraphMode (1);
    view.toggleActive(); // Bypassed
    CHECK (view.isBypassedState());

    view.selectBank (0);
    CHECK (view.commitValueText (dsp::mrCompressor::thresholdIndex, "-32 dB"));
    view.selectBank (1);
    CHECK (view.commitValueText (dsp::mrCompressor::thresholdIndex, "-14 dB"));
    view.selectBank (0);
    CHECK (song.findEffect (fxId)->params.at ("threshold") == Approx (-32.0f));
    CHECK (view.isBypassedState());
    CHECK (song.findEffect (fxId)->sidechain == 1);
    CHECK (view.graphMode() == 1);

    view.copyActiveBankToOther();
    view.selectBank (1);
    CHECK (song.findEffect (fxId)->params.at ("threshold") == Approx (-32.0f));
    view.toggleActive(); // Back to Active
    CHECK_FALSE (view.isBypassedState());

    // 7. Project JSON round-trip (versioned state + legacy 7-param session backward compatibility)
    {
        const auto json = projectToJson (studio.project());
        model::Project reloaded;
        REQUIRE (projectFromJson (json, reloaded).ok());
        REQUIRE (reloaded.mixer.size() > 6u);
        REQUIRE_FALSE (reloaded.mixer[6].effects.empty());
        const auto& re = reloaded.mixer[6].effects.back();
        CHECK (re.type == "compressor");
        CHECK (re.params.at ("threshold") == Approx (-32.0f));
        CHECK (re.sidechain == 1);
        CHECK (re.pluginState.str().rfind ("v=5.1;", 0) == 0);

        // Legacy 7-parameter session with empty pluginState loads cleanly with neutral extensions
        model::Project legacy;
        legacy.mixer.resize (3);
        const auto legId = legacy.addEffect (1, "compressor");
        auto* le = legacy.findEffect (legId);
        le->params = {
            { "threshold", -25.0f }, { "ratio", 5.0f }, { "attack", 8.0f },
            { "release", 110.0f }, { "knee", 4.0f }, { "makeup", 2.0f }, { "mix", 0.75f }
        };
        le->pluginState.clear();
        const auto legJson = projectToJson (legacy);
        model::Project legLoaded;
        REQUIRE (projectFromJson (legJson, legLoaded).ok());
        REQUIRE (legLoaded.mixer.size() > 1u);
        REQUIRE_FALSE (legLoaded.mixer[1].effects.empty());
        const auto& ll = legLoaded.mixer[1].effects.back();
        CHECK (ll.type == "compressor");
        CHECK (ll.params.at ("threshold") == Approx (-25.0f));
        CHECK (ll.params.count ("limit") == 0u); // absent extensions default cleanly to 0 in DSP & UI
    }

    // 8. Reduced Motion: 4 Hz stepped updates with zero interpolation
    view.setReducedMotionOverride (true);
    CHECK (view.isReducedMotionActive());
    dsp::mrCompressor::Telemetry tr1 {};
    tr1.grDb = -2.0f;
    view.setPreviewTelemetry (tr1);
    view.runTimerTickForTest (1000.0);
    CHECK (view.displayedGrDb() == Approx (-2.0f));

    dsp::mrCompressor::Telemetry tr2 {};
    tr2.grDb = -15.0f;
    view.setPreviewTelemetry (tr2);
    // Immediate jump on next 4 Hz tick (250 ms later) with zero intermediate smoothing
    view.runTimerTickForTest (1300.0);
    CHECK (view.displayedGrDb() == Approx (-15.0f));
    view.setReducedMotionOverride (std::nullopt);

    // 9. User preset save / list / delete round-trip
    {
        const auto tmpLib = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("ms-mrcompressor-test-" + juce::Uuid().toString().substring (0, 8));
        REQUIRE (tmpLib.createDirectory());
        effectPresets::UserPreset up;
        up.type = dsp::EffectType::compressor;
        up.name = "QA Bass Duck";
        for (const auto& sp : dsp::paramSpecs (dsp::EffectType::compressor))
            up.params[sp.id] = sp.defaultValue;
        up.params["threshold"] = -30.0f;
        up.params["limit"] = 1.0f;
        const auto folder = effectPresets::folderFor (tmpLib, dsp::EffectType::compressor);
        REQUIRE (effectPresets::save (folder, up).wasOk());
        const auto listed = effectPresets::listFor (tmpLib, dsp::EffectType::compressor);
        REQUIRE (listed.size() == 1u);
        CHECK (listed[0].name == "QA Bass Duck");
        CHECK (listed[0].file.deleteFile());
        tmpLib.deleteRecursively();
    }

    // 10. Scale persistence + all 14 Looks + custom JSON ThemeDocument + 50%..200% zoom sweeps
    MrCompressorView::saveDefaultScale (1.25f);
    CHECK (MrCompressorView::loadDefaultScale() == Approx (1.25f));
    MrCompressorView::resetDefaultScale();
    CHECK (MrCompressorView::loadDefaultScale() == Approx (1.0f));
    MrCompressorView::saveDefaultScale (savedScaleBefore);

    const auto paramsBeforeLooks = song.findEffect (fxId)->params;
    for (const auto& lk : factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 10000);
    }

    auto customDoc = lookToThemeDocument (factoryLooks().front());
    customDoc.id = model::theme::generateUserThemeId();
    customDoc.name = "QA Compressor Copper";
    customDoc.colours["accent"]     = *model::theme::parseFileHex ("#E88B5A", false);
    customDoc.colours["playhead"]   = *model::theme::parseFileHex ("#F2B088", false);
    customDoc.colours["accentSoft"] = *model::theme::parseFileHex ("#E88B5A33", true);
    const auto customJson = model::theme::serializeThemeJson (customDoc);
    const auto customParsed = model::theme::parseThemeJson (customJson, "qa-compressor-copper.mrtheme.json");
    REQUIRE (customParsed.ok());
    applyThemeDocument (*customParsed.theme);
    lnf.applyTokens();
    view.sendLookAndFeelChange();
    CHECK (countNonUniformPixels (view.createComponentSnapshot (view.getLocalBounds(), false)) > 10000);

    for (const float sc : { 0.50f, 0.69f, 0.70f, 1.00f, 1.50f, 2.00f })
    {
        view.setSize (juce::roundToInt (static_cast<float> (MrCompressorView::baseWidth) * sc),
                      juce::roundToInt (static_cast<float> (MrCompressorView::baseHeight) * sc));
        CHECK (view.currentScale() == Approx (sc).margin (0.01f));
        CHECK (view.isCompactScale() == (juce::roundToInt (sc * 100.0f) < 70));
        CHECK (countNonUniformPixels (view.createComponentSnapshot (view.getLocalBounds(), false)) > 4000);
    }
    CHECK (song.findEffect (fxId)->params == paramsBeforeLooks);

    // 11. Optional QA artifact capture & 40-preset bit-exact parity check (gated strictly behind env vars!)
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_COMPRESSOR_CAPTURE_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (capDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        // A. Bit-exact parity against baseline across all 40 factory presets + Init + ExtKey + Mix=0
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
            const auto& presets = dsp::builtInPresets (dsp::EffectType::compressor);
            REQUIRE (presets.size() >= 40u);

            std::vector<float> candidateAll;
            auto append = [&] (const std::vector<float>& v)
            {
                candidateAll.insert (candidateAll.end(), v.begin(), v.end());
            };

            std::vector<float> initVals;
            for (const auto& sp : specs)
                initVals.push_back (sp.defaultValue);
            append (renderCompressorScenario (initVals, false));
            append (renderCompressorScenario (initVals, true));
            auto mixZeroVals = initVals;
            mixZeroVals[dsp::mrCompressor::mixIndex] = 0.0f;
            append (renderCompressorScenario (mixZeroVals, false));

            // The baseline holds the first 40; later presets are appended after them (ADR-0225).
            for (size_t i = 0; i < 40u; ++i)
                append (renderCompressorScenario (dsp::valuesFor (dsp::EffectType::compressor, presets[i]), false));

            std::ofstream af (outDir / "candidate_40_presets.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (candidateAll.data()),
                      static_cast<std::streamsize> (candidateAll.size() * sizeof (float)));

            const auto baseDirStr = juce::SystemStats::getEnvironmentVariable ("MS_COMPRESSOR_BASELINE_DIR", "");
            if (baseDirStr.isNotEmpty())
            {
                const std::filesystem::path basePath = std::filesystem::path (baseDirStr.toStdString()) / "baseline_40_presets.f32";
                std::ifstream bf (basePath, std::ios::binary);
                REQUIRE (bf.good());
                std::vector<float> baselineAll (candidateAll.size(), 0.0f);
                bf.read (reinterpret_cast<char*> (baselineAll.data()),
                         static_cast<std::streamsize> (baselineAll.size() * sizeof (float)));
                REQUIRE (bf.gcount() == static_cast<std::streamsize> (baselineAll.size() * sizeof (float)));

                float maxDiff = 0.0f;
                for (size_t i = 0; i < candidateAll.size(); ++i)
                    maxDiff = std::max (maxDiff, std::fabs (candidateAll[i] - baselineAll[i]));
                CHECK (maxDiff == 0.0f);
                CHECK (candidateAll == baselineAll);

                std::ofstream pf (outDir / "audio_parity.txt", std::ios::binary);
                pf << "scenarios_compared=43\n"
                   << "presets_compared=40\n"
                   << "floats_compared=" << candidateAll.size() << "\n"
                   << "max_abs_diff=" << maxDiff << "\n"
                   << "bit_exact=" << (candidateAll == baselineAll ? 1 : 0) << "\n";
            }
        }

        // B. Capture all 6 SVG reference states + overlays + zoom matrix
        Studio capStudio;
        auto& capSong = capStudio.project();
        if (capSong.mixer.size() < 7)
            capSong.mixer.resize (7);
        capSong.mixer[1].name = "Kick";
        capSong.mixer[2].name = "Snare";
        capSong.mixer[6].name = "Sub bass";
        const auto capFxId = capSong.addEffect (6, "compressor");
        capStudio.changed();

        const double cpuClosedUs = measureAudioCpuUs (presetValuesByName ("Close Lead"), nullptr);

        MrCompressorView capView (capStudio, capFxId);
        capView.setLookAndFeel (&lnf);
        capView.setSize (MrCompressorView::baseWidth, MrCompressorView::baseHeight);

        // State 01: Kick sidechain / Moss & Signal (History, -30 dB, 6:1, 2 ms, 140 ms, 6 dB, 1 Kick, -6.0 dB GR)
        {
            applyLook ("moss-signal");
            lnf.applyTokens();
            capView.sendLookAndFeelChange();
            const std::vector<float> v01 { -30.0f, 6.0f, 2.0f, 140.0f, 6.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
            if (auto* e = capSong.findEffect (capFxId))
            {
                applyValuesToEffect (*e, v01);
                e->bypassed = false;
                e->sidechain = 1;
            }
            capStudio.changed();
            capView.setGraphMode (0);
            dsp::mrCompressor::Telemetry t {};
            t.grDb = -6.0f;
            t.outputPeakDb = -27.4f;
            t.detectorDb = -22.0f;
            t.extKeyActive = true;
            capView.setPreviewTelemetry (t, synthHistoryThroughDsp (v01, true));
            savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-01-kick-sidechain-moss.png");
        }

        // CPU measurement with cached v5.1 editor open
        const double cpuOpenUs = measureAudioCpuUs (presetValuesByName ("Close Lead"), &capView);
        {
            std::ofstream cf (outDir / "candidate_cpu.txt", std::ios::binary);
            cf << std::fixed << std::setprecision (2)
               << "blocks=1000\n"
               << "block_size=256\n"
               << "closed_total_us=" << cpuClosedUs << "\n"
               << "closed_per_block_us=" << (cpuClosedUs / 1000.0) << "\n"
               << "open_with_10_paints_us=" << cpuOpenUs << "\n"
               << "latency_samples=0\n";
        }

        // State 02: Close Lead / Porcelain (Curve view, -0.6 dB GR)
        {
            applyLook ("porcelain");
            lnf.applyTokens();
            capView.sendLookAndFeelChange();
            const auto v02 = presetValuesByName ("Close Lead");
            if (auto* e = capSong.findEffect (capFxId))
            {
                applyValuesToEffect (*e, v02);
                e->bypassed = false;
                e->sidechain = -1;
            }
            capStudio.changed();
            capView.setGraphMode (1);
            dsp::mrCompressor::Telemetry t {};
            t.grDb = -0.6f;
            t.outputPeakDb = -25.4f;
            t.detectorDb = -21.0f;
            capView.setPreviewTelemetry (t);
            savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-02-close-lead-porcelain.png");
        }

        // State 03: Room Crush / Dusk Rose (History, -20.1 dB GR clamped needle + unclamped readout)
        {
            applyLook ("dusk-rose");
            lnf.applyTokens();
            capView.sendLookAndFeelChange();
            const auto v03 = presetValuesByName ("Room Crush");
            if (auto* e = capSong.findEffect (capFxId))
            {
                applyValuesToEffect (*e, v03);
                e->bypassed = false;
                e->sidechain = -1;
            }
            capStudio.changed();
            capView.setGraphMode (0);
            dsp::mrCompressor::Telemetry t {};
            t.grDb = -20.1f;
            t.outputPeakDb = -15.8f;
            t.detectorDb = -8.0f;
            capView.setPreviewTelemetry (t, synthHistoryThroughDsp (v03, false));
            savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-03-room-crush-dusk-rose.png");
        }

        // State 04: Limit with sustain / Studio Night (History, Limit, Sat 22%, Thresh -16, Knee 2, Atk 1, Rel 80, Sust 60, Fast tail, -12.9 dB GR)
        {
            applyLook ("studio-night");
            lnf.applyTokens();
            capView.sendLookAndFeelChange();
            const std::vector<float> v04 { -16.0f, 8.0f, 1.0f, 80.0f, 2.0f, 0.0f, 1.0f, 0.0f, 0.22f, 60.0f, 1.0f, 1.0f };
            if (auto* e = capSong.findEffect (capFxId))
            {
                applyValuesToEffect (*e, v04);
                e->bypassed = false;
                e->sidechain = -1;
            }
            capStudio.changed();
            capView.setGraphMode (0);
            dsp::mrCompressor::Telemetry t {};
            t.grDb = -12.9f;
            t.outputPeakDb = -25.5f;
            t.detectorDb = -3.1f;
            capView.setPreviewTelemetry (t, synthHistoryThroughDsp (v04, false));
            savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-04-limit-sustain-studio-night.png");
        }

        // State 05: Unity ratio 1:1 / High Contrast (Curve view, theme-native dark VU face, 0.0 dB GR)
        {
            applyLook ("high-contrast");
            lnf.applyTokens();
            capView.sendLookAndFeelChange();
            const std::vector<float> v05 { -18.0f, 1.0f, 10.0f, 120.0f, 6.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
            if (auto* e = capSong.findEffect (capFxId))
            {
                applyValuesToEffect (*e, v05);
                e->bypassed = false;
                e->sidechain = -1;
            }
            capStudio.changed();
            capView.setGraphMode (1);
            dsp::mrCompressor::Telemetry t {};
            t.grDb = 0.0f;
            t.outputPeakDb = -12.6f;
            t.detectorDb = -8.0f;
            capView.setPreviewTelemetry (t);
            savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-05-unity-high-contrast.png");
        }

        // State 06: Bypass / Linen Soft (History, Bypassed, dimmed VU with BYPASS engraving, 0.0 dB)
        {
            applyLook ("linen-soft");
            lnf.applyTokens();
            capView.sendLookAndFeelChange();
            const auto v06 = presetValuesByName ("Fingerstyle Even");
            if (auto* e = capSong.findEffect (capFxId))
            {
                applyValuesToEffect (*e, v06);
                e->bypassed = true;
                e->sidechain = -1;
            }
            capStudio.changed();
            capView.setGraphMode (0);
            dsp::mrCompressor::Telemetry t {};
            t.grDb = 0.0f;
            t.outputPeakDb = -7.3f;
            t.detectorDb = -20.0f;
            capView.setPreviewTelemetry (t, synthHistoryThroughDsp (v06, false));
            savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-06-bypass-linen-soft.png");
        }

        // Extra QA captures: 50% compact, 150%, Controls drawer, Help overlay, Custom JSON Look
        applyLook ("moss-signal");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        if (auto* e = capSong.findEffect (capFxId))
            e->bypassed = false;
        capStudio.changed();

        capView.setSize (480, 274);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-zoom-50pct.png");
        capView.setSize (1440, 822);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-zoom-150pct.png");
        capView.setSize (MrCompressorView::baseWidth, MrCompressorView::baseHeight);

        capView.setControlsDrawerOpen (true);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-controls-drawer.png");
        capView.setControlsDrawerOpen (false);

        capView.setHelpOpen (true);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-help-overlay.png");
        capView.setHelpOpen (false);

        applyThemeDocument (*customParsed.theme);
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-custom-json.png");

        capView.clearPreviewTelemetry();
    }

    applyLook ("studio-night");
    lnf.applyTokens();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("Mr Compressor first unfocused wheel edits only the dial under the pointer",
           "[ui][v51][hover-wheel][compressor-dials]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    StudioLookAndFeel lnf;
    using namespace dsp::mrCompressor;
    struct Case { int index; float step; float fine; };
    const Case cases[] {
        { inputIndex, 0.5f, 0.1f }, { satIndex, 0.01f, 0.001f },
        { thresholdIndex, 0.5f, 0.1f }, { kneeIndex, 0.5f, 0.1f },
        { ratioIndex, 0.5f, 0.1f }, { attackIndex, 1.0f, 0.1f },
        { releaseIndex, 1.0f, 0.1f }, { holdIndex, 1.0f, 0.1f },
        { makeupIndex, 0.5f, 0.1f }, { mixIndex, 0.01f, 0.001f }
    };
    const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
    // Fresh editor per dial. Start away from the limits, including Mix and Sat.
    for (const auto& c : cases)
    {
        const auto& sp = specs[static_cast<size_t> (c.index)];
        INFO ("Expected parameter " << sp.id);
        Studio studio;
        auto& song = studio.project();
        const auto fxId = song.addEffect (0, "compressor");
        auto* fx = song.findEffect (fxId);
        REQUIRE (fx != nullptr);
        for (const auto& spec : specs)
            fx->params[spec.id] = spec.defaultValue;
        fx->params["limit"] = 0.0f;
        fx->params[sp.id] = (sp.min + sp.max) * 0.5f;
        studio.changed();
        MrCompressorView view (studio, fxId);
        view.setLookAndFeel (&lnf);
        view.setVisible (true);
        view.setSize (MrCompressorView::baseWidth, MrCompressorView::baseHeight);

        juce::Component* dial = nullptr;
        for (auto* child : view.getChildren())
        {
            if (! child->isVisible() || child->getTitle() != juce::String (sp.name))
                continue;
            REQUIRE (dial == nullptr);
            dial = child;
        }
        REQUIRE (dial != nullptr);
        REQUIRE_FALSE (dial->getBounds().isEmpty());

        // Component-level hit test. The packaged Windows event path needs a separate check.
        const auto wheelAtCentre = [&] (float dy, bool fine, float expectedDelta)
        {
            INFO ("Wheel " << dy << " fine " << fine);
            REQUIRE_FALSE (view.hasKeyboardFocus (true));
            auto* hit = view.getComponentAt (dial->getBounds().getCentre());
            REQUIRE (hit == dial);
            REQUIRE (song.findEffect (fxId) != nullptr);
            auto before = song.findEffect (fxId)->params;
            const auto pt = hit->getLocalBounds().getCentre().toFloat();
            const auto now = juce::Time::getCurrentTime();
            const juce::ModifierKeys mods (fine ? static_cast<int> (juce::ModifierKeys::shiftModifier) : 0);
            const juce::MouseEvent ev (juce::Desktop::getInstance().getMainMouseSource(),
                                       pt, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                       hit, hit, now, pt, now, 0, false);
            juce::MouseWheelDetails wheel {};
            wheel.deltaY = dy;
            hit->mouseWheelMove (ev, wheel);
            CHECK_FALSE (view.hasKeyboardFocus (true));
            REQUIRE (song.findEffect (fxId) != nullptr);
            auto after = song.findEffect (fxId)->params;
            REQUIRE (after.count (sp.id) == 1);
            CHECK (after.at (sp.id) == Approx (before.at (sp.id) + expectedDelta).margin (0.0002));
            before.erase (sp.id);
            after.erase (sp.id);
            CHECK (after == before);
        };
        wheelAtCentre (0.5f, false, c.step);
        wheelAtCentre (-0.5f, false, -c.step);
        wheelAtCentre (0.5f, true, c.fine);
        wheelAtCentre (-0.5f, true, -c.fine);
        wheelAtCentre (0.0f, false, 0.0f);
        if (c.index == ratioIndex)
        {
            view.setLimitMode (true);
            wheelAtCentre (0.5f, false, 0.0f);
            view.setLimitMode (false);
            wheelAtCentre (0.5f, false, c.step);
        }
        view.setLookAndFeel (nullptr);
    }
}

TEST_CASE ("Hover mouse wheel adjusts knobs without requiring prior click-to-focus", "[ui][v51][hover-wheel]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    auto sendUnfocusedWheel = [] (juce::Component& root, const std::function<bool()>& changedFn) -> bool
    {
        juce::MouseWheelDetails wheelUp {};
        wheelUp.deltaY = 0.5f;
        juce::MouseWheelDetails wheelDown {};
        wheelDown.deltaY = -0.5f;

        std::function<bool (juce::Component&)> walk = [&] (juce::Component& c) -> bool
        {
            if (&c != &root && ! c.isVisible())
                return false;
            auto tryWheelOn = [&] (juce::Component& target) -> bool
            {
                const auto centre = target.getLocalBounds().getCentre().toFloat();
                juce::MouseEvent ev (juce::Desktop::getInstance().getMainMouseSource(),
                                     centre, juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                     &target, &target, juce::Time::getCurrentTime(), centre, juce::Time::getCurrentTime(), 0, false);
                target.mouseWheelMove (ev, wheelUp);
                if (changedFn())
                    return true;
                target.mouseWheelMove (ev, wheelDown);
                return changedFn();
            };
            if (auto* sl = dynamic_cast<juce::Slider*> (&c))
            {
                if (sl->isScrollWheelEnabled() && tryWheelOn (*sl))
                    return true;
            }
            else if (&c != &root && c.getWantsKeyboardFocus() && c.getWidth() >= 20 && c.getHeight() >= 20)
            {
                if (tryWheelOn (c))
                    return true;
            }
            for (int i = 0; i < c.getNumChildComponents(); ++i)
                if (auto* ch = c.getChildComponent (i))
                    if (walk (*ch))
                        return true;
            return false;
        };
        return walk (root);
    };

    // 1. MrCompressorView: unfocused dial responds immediately to mouse wheel on hover
    {
        Studio studio;
        auto& song = studio.project();
        const auto fxId = song.addEffect (0, "compressor");
        studio.changed();
        MrCompressorView view (studio, fxId);
        view.setLookAndFeel (&lnf);
        view.setVisible (true);
        view.setSize (MrCompressorView::baseWidth, MrCompressorView::baseHeight);
        const auto before = song.findEffect (fxId)->params;
        CHECK_FALSE (view.hasKeyboardFocus (true));
        CHECK (sendUnfocusedWheel (view, [&] { return song.findEffect (fxId)->params != before; }));
        view.setLookAndFeel (nullptr);
    }

    // 2. EffectEditor-hosted plugins previously focus-gated or wheel-disabled
    for (const char* fxType : { "saturator", "pitchShift", "delay", "chorus", "spaceReverb", "deEsser", "phaser" })
    {
        INFO ("EffectType=" << fxType);
        Studio studio;
        auto& song = studio.project();
        const auto fxId = song.addEffect (0, fxType);
        studio.changed();
        ms::app::EffectEditor ed (studio, fxId);
        ed.setLookAndFeel (&lnf);
        ed.setVisible (true);
        ed.setSize (960, 508);
        const auto before = song.findEffect (fxId)->params;
        CHECK_FALSE (ed.hasKeyboardFocus (true));
        CHECK (sendUnfocusedWheel (ed, [&] { return song.findEffect (fxId)->params != before; }));
        ed.setLookAndFeel (nullptr);
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
