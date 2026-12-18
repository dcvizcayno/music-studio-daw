#include <EffectPresets.h>
#include <GuideLibrary.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/MrReverbView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrReverb.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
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
    std::string getEnvStr (const char* name)
    {
        if (const char* v = std::getenv (name); v != nullptr && *v != '\0')
            return std::string (v);
        return {};
    }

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
        std::ifstream f (p, std::ios::binary);
        REQUIRE (f.good());
        std::ostringstream ss;
        ss << f.rdbuf();
        return ss.str();
    }

    void fillDeterministicStereoInput (std::vector<float>& l, std::vector<float>& r, double sr, int burstSamples)
    {
        const int n = static_cast<int> (l.size());
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
        const double freqs[4] { 146.83, 220.0, 293.66, 440.0 };
        constexpr double tau = 2.0 * std::numbers::pi;
        for (int i = 0; i < std::min (n, burstSamples); ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const double env = std::min (1.0, t * 200.0) * std::exp (-t * 7.5);
            double sl = 0.0, srVal = 0.0;
            for (int k = 0; k < 4; ++k)
            {
                const double w = tau * freqs[k] * t;
                sl += (0.22 - 0.03 * k) * std::sin (w + 0.12 * k);
                srVal += (0.20 - 0.025 * k) * std::sin (w * 1.003 + 0.27 * k);
            }
            if (i == 32)
            {
                sl += 0.55;
                srVal += 0.50;
            }
            l[static_cast<size_t> (i)] = static_cast<float> (sl * env);
            r[static_cast<size_t> (i)] = static_cast<float> (srVal * env);
        }
    }

    std::vector<float> renderFactory40AndDefault (double sr, int totalSamples, int burstSamples)
    {
        const auto& bank = dsp::builtInPresets (dsp::EffectType::reverb);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::reverb);
        std::vector<float> out;
        out.reserve (static_cast<size_t> (bank.size() + 1) * static_cast<size_t> (totalSamples) * 2u);

        auto renderOne = [&] (const std::vector<float>& vals)
        {
            auto fx = dsp::createEffect (dsp::EffectType::reverb);
            REQUIRE (fx != nullptr);
            fx->prepare (sr, 256);
            for (size_t i = 0; i < vals.size() && i < specs.size(); ++i)
                fx->setParam (static_cast<int> (i), vals[i]);
            std::vector<float> l (static_cast<size_t> (totalSamples), 0.0f);
            std::vector<float> r (static_cast<size_t> (totalSamples), 0.0f);
            fillDeterministicStereoInput (l, r, sr, burstSamples);
            for (int at = 0; at < totalSamples; at += 256)
            {
                const int n = std::min (256, totalSamples - at);
                fx->process (l.data() + at, r.data() + at, n, nullptr, nullptr, 120.0);
            }
            out.insert (out.end(), l.begin(), l.end());
            out.insert (out.end(), r.begin(), r.end());
        };

        std::vector<float> defVals;
        defVals.reserve (specs.size());
        for (const auto& sp : specs)
            defVals.push_back (sp.defaultValue);
        renderOne (defVals);

        for (const auto& preset : bank)
            renderOne (dsp::valuesFor (dsp::EffectType::reverb, preset));

        return out;
    }

    MrReverbView::PreviewTelemetry makeMusicalPreviewTelemetry (float peakDb, float duckDb, double bpm = 120.0)
    {
        MrReverbView::PreviewTelemetry pt;
        pt.active = true;
        pt.outputPeakDb = peakDb;
        pt.duckDb = duckDb;
        pt.bpm = bpm;
        // Realistic guitar/vocal harmonic spectrum profile across 20 Hz..20 kHz
        for (int i = 0; i < 129; ++i)
        {
            const double f = 20.0 * std::pow (1000.0, static_cast<double> (i) / 128.0);
            double env = 0.0;
            if (f > 55.0 && f < 2800.0)
            {
                const double band = std::exp (-std::pow (std::log (f / 260.0) / 1.15, 2.0));
                const double ripple = 0.55 + 0.45 * std::abs (std::sin (static_cast<double> (i) * 0.43));
                env = std::clamp (band * ripple * 0.82, 0.0, 0.90);
            }
            pt.specL[static_cast<size_t> (i)] = static_cast<float> (env);
            pt.specR[static_cast<size_t> (i)] = static_cast<float> (std::clamp (env * (0.92 + 0.14 * std::cos (static_cast<double> (i) * 0.37)), 0.0, 0.90));
        }
        return pt;
    }

    void applyReverbFactoryPreset (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto* preset = dsp::findBuiltInPreset (presetId);
        REQUIRE (preset != nullptr);
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::reverb);
        const auto vals = dsp::valuesFor (dsp::EffectType::reverb, *preset);
        e->params.clear();
        for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
            e->params[specs[i].id] = vals[i];
        studio.changed();
    }
}

TEST_CASE ("Mr Reverb v5.1 editor contract, interactions, overlays, Looks, scale, hygiene and captures", "[ui][mrReverb][reverb]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const bool savedReducedMotion = setup::reducedMotionEnabled();
    StudioLookAndFeel lnf;
    applyLook ("moss-signal");
    lnf.applyTokens();

    // 1. Parameter contract & 40 factory presets + 2 separate example sounds
    const auto& specs = dsp::paramSpecs (dsp::EffectType::reverb);
    REQUIRE (specs.size() == 39u);
    CHECK (dsp::builtInPresets (dsp::EffectType::reverb).size() == 40u);
    CHECK (MrReverbView::examplePresets().size() == 2u);
    CHECK (std::string (MrReverbView::examplePresets()[0].name) == "Velvet Hall");
    CHECK (std::string (MrReverbView::examplePresets()[1].name) == "Vocal Pocket");

    // 2. Construct MrReverbView at native 960x654
    Studio studio;
    model::Effect fx;
    fx.id = studio.project().newId();
    fx.type = dsp::toString (dsp::EffectType::reverb);
    studio.project().mixer[0].effects.push_back (fx);
    studio.changed();

    MrReverbView view (studio, fx.id);
    view.setLookAndFeel (&lnf);
    view.setSize (MrReverbView::baseWidth, MrReverbView::baseHeight);
    view.resized();

    CHECK (view.controlsDrawerParamCount() == 39);
    CHECK (view.graphView() == 0);
    CHECK (view.detailPane() == 0);
    CHECK (view.isTraceVisible());
    CHECK_FALSE (view.isHoldEnabled());
    CHECK_FALSE (view.isWetSoloEnabled());
    CHECK_FALSE (view.isMixLockEnabled());
    CHECK (view.isHeaderActiveOn());

    // 3. View & pane switching, Hold, Trace, Wet solo, Mix Lock
    view.setGraphView (1);
    CHECK (view.graphView() == 1);
    CHECK (view.detailPane() == 3);
    view.setGraphView (2);
    CHECK (view.graphView() == 2);
    CHECK (view.detailPane() == 3);
    view.setDetailPane (2);
    CHECK (view.detailPane() == 2);
    view.setGraphView (0);
    CHECK (view.graphView() == 0);
    CHECK (view.detailPane() == 0);

    view.setHoldEnabled (true);
    CHECK (view.isHoldEnabled());
    view.setHoldEnabled (false);
    CHECK_FALSE (view.isHoldEnabled());

    view.setWetSoloEnabled (true);
    CHECK (view.isWetSoloEnabled());
    // Bypass clears Wet solo automatically
    studio.project().findEffect (fx.id)->bypassed = true;
    studio.changed();
    CHECK_FALSE (view.isWetSoloEnabled());
    studio.project().findEffect (fx.id)->bypassed = false;
    studio.changed();

    // 4. Mix Lock preserves Mix on preset recall, Restore, and Init while permitting direct Mix edits
    REQUIRE (view.commitParamText (dsp::mrReverb::mixIndex, "42%"));
    CHECK (studio.project().findEffect (fx.id)->params["mix"] == Approx (0.42f).margin (1.0e-3f));
    view.setMixLockEnabled (true);
    view.recallExamplePreset ("velvet"); // Velvet Hall has mix 0.39, should remain 0.42!
    CHECK (studio.project().findEffect (fx.id)->params["mix"] == Approx (0.42f).margin (1.0e-3f));
    CHECK (studio.project().findEffect (fx.id)->params["space"] == Approx (3.20f).margin (1.0e-3f));
    view.initBank();
    CHECK (studio.project().findEffect (fx.id)->params["mix"] == Approx (0.42f).margin (1.0e-3f));
    REQUIRE (view.commitParamText (dsp::mrReverb::mixIndex, "18%"));
    CHECK (studio.project().findEffect (fx.id)->params["mix"] == Approx (0.18f).margin (1.0e-3f));
    view.setMixLockEnabled (false);

    // 5. Follow size toggle, Space unlink, Pre-delay clears Sync
    view.initBank();
    CHECK (studio.project().findEffect (fx.id)->params["follow"] == Approx (1.0f));
    view.toggleFollowSize();
    CHECK (studio.project().findEffect (fx.id)->params["follow"] == Approx (0.0f));
    CHECK (studio.project().findEffect (fx.id)->params["space"] == Approx (1.54f).margin (0.03f));
    view.toggleFollowSize();
    CHECK (studio.project().findEffect (fx.id)->params["follow"] == Approx (1.0f));
    REQUIRE (view.commitParamText (dsp::mrReverb::spaceIndex, "2.80 s"));
    CHECK (studio.project().findEffect (fx.id)->params["follow"] == Approx (0.0f));
    CHECK (studio.project().findEffect (fx.id)->params["space"] == Approx (2.80f).margin (0.01f));

    REQUIRE (view.commitParamText (dsp::mrReverb::syncIndex, "1/16"));
    CHECK (studio.project().findEffect (fx.id)->params["sync"] == Approx (4.0f));
    REQUIRE (view.commitParamText (dsp::mrReverb::predelayIndex, "32 ms"));
    CHECK (studio.project().findEffect (fx.id)->params["sync"] == Approx (0.0f));
    CHECK (studio.project().findEffect (fx.id)->params["predelay"] == Approx (32.0f));

    // 6. A/B independent banks, bidirectional copy, Undo/Redo
    view.initBank();
    REQUIRE (view.commitParamText (dsp::mrReverb::sizeIndex, "30%"));
    view.selectBank (1);
    REQUIRE (view.commitParamText (dsp::mrReverb::sizeIndex, "85%"));
    view.selectBank (0);
    CHECK (studio.project().findEffect (fx.id)->params["size"] == Approx (0.30f).margin (1.0e-3f));
    view.copyActiveBankToOther(); // A -> B
    view.selectBank (1);
    CHECK (studio.project().findEffect (fx.id)->params["size"] == Approx (0.30f).margin (1.0e-3f));
    REQUIRE (view.commitParamText (dsp::mrReverb::sizeIndex, "72%"));
    view.copyActiveBankToOther(); // B -> A
    view.selectBank (0);
    CHECK (studio.project().findEffect (fx.id)->params["size"] == Approx (0.72f).margin (1.0e-3f));
    CHECK (studio.canUndo());
    CHECK (studio.undo());

    // 7. Owner-contained overlays (Preset search, Help, Numeric, Controls drawer -- zero top-level windows)
    view.openPresetOverlay();
    CHECK (view.isPresetOverlayOpen());
    view.closeActiveOverlay();
    CHECK_FALSE (view.isOverlayOpen());

    view.openHelpOverlay();
    CHECK (view.isHelpOverlayOpen());
    view.closeActiveOverlay();
    CHECK_FALSE (view.isHelpOverlayOpen());

    view.setControlsDrawerOpen (true);
    CHECK (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (false);
    CHECK_FALSE (view.isControlsDrawerOpen());

    // 8. Reusable user preset save & delete (clean up test artifact immediately)
    const juce::String testPresetName ("QA Temp Reverb Check");
    const auto saveRes = view.saveUserPreset (testPresetName);
    CHECK (saveRes.wasOk());
    CHECK (view.currentPresetLabel() == testPresetName);
    CHECK (view.deleteCurrentUserPreset());

    // 9. Source hygiene: zero juce::Colours:: or hardcoded hex in MrReverbView.h/.cpp
    {
        const std::filesystem::path srcRoot (MS_SOURCE_DIR);
        for (const char* rel : { "src/app/views/MrReverbView.h", "src/app/views/MrReverbView.cpp" })
        {
            const auto content = readWholeFile (srcRoot / rel);
            CHECK (content.find ("juce::Colours::") == std::string::npos);
            CHECK (content.find ("juce::Colour (0x") == std::string::npos);
            CHECK (content.find ("juce::Colour(0x") == std::string::npos);
            CHECK (content.find ("DialogWindow") == std::string::npos);
            for (unsigned char ch : content)
                REQUIRE (ch <= 127u);
            CHECK (content.find ('\r') == std::string::npos);
        }
    }

    // 10. All 14 factory Looks + custom JSON Look + 50/100/150/200% zoom render cleanly
    for (const auto& lk : factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        auto img = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);
        CHECK (countNonUniformPixels (img) > 10000);
    }
    for (float sc : { 0.5f, 1.0f, 1.5f, 2.0f })
    {
        view.setSize (juce::roundToInt (static_cast<float> (MrReverbView::baseWidth) * sc),
                      juce::roundToInt (static_cast<float> (MrReverbView::baseHeight) * sc));
        view.resized();
        auto img = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);
        CHECK (countNonUniformPixels (img) > 5000);
    }

    // 11. Optional QA artifact capture & baseline 40-factory bit-identical audio parity check
    const auto capDirStr = getEnvStr ("MS_REVERB_CAPTURE_DIR");
    if (! capDirStr.empty())
    {
        const std::filesystem::path qaRoot (capDirStr);
        const std::filesystem::path baseDir = qaRoot / "baseline";
        const std::filesystem::path capDir  = qaRoot / "captures";
        std::filesystem::create_directories (capDir);

        // 11a. Verify 0.0f maxDiff parity against pre-change baseline across all 40 factory presets + Default
        float maxDiff48 = -1.0f;
        float maxDiff44 = -1.0f;
        if (std::filesystem::exists (baseDir / "factory_40_48k.bin"))
        {
            const auto cur48 = renderFactory40AndDefault (48000.0, 24000, 6000);
            std::ifstream f48 (baseDir / "factory_40_48k.bin", std::ios::binary);
            REQUIRE (f48.good());
            std::vector<float> ref48 (cur48.size(), 0.0f);
            f48.read (reinterpret_cast<char*> (ref48.data()), static_cast<std::streamsize> (ref48.size() * sizeof (float)));
            REQUIRE (f48.gcount() == static_cast<std::streamsize> (ref48.size() * sizeof (float)));
            maxDiff48 = 0.0f;
            for (size_t i = 0; i < cur48.size(); ++i)
                maxDiff48 = std::max (maxDiff48, std::abs (cur48[i] - ref48[i]));
            CHECK (maxDiff48 == 0.0f);
        }
        if (std::filesystem::exists (baseDir / "factory_40_44k1.bin"))
        {
            const auto cur44 = renderFactory40AndDefault (44100.0, 12000, 3000);
            std::ifstream f44 (baseDir / "factory_40_44k1.bin", std::ios::binary);
            REQUIRE (f44.good());
            std::vector<float> ref44 (cur44.size(), 0.0f);
            f44.read (reinterpret_cast<char*> (ref44.data()), static_cast<std::streamsize> (ref44.size() * sizeof (float)));
            REQUIRE (f44.gcount() == static_cast<std::streamsize> (ref44.size() * sizeof (float)));
            maxDiff44 = 0.0f;
            for (size_t i = 0; i < cur44.size(); ++i)
                maxDiff44 = std::max (maxDiff44, std::abs (cur44[i] - ref44[i]));
            CHECK (maxDiff44 == 0.0f);
        }

        // 11b. Measure new CPU (legacy neutral vs full extended 3-band Decay EQ + Post EQ + Mod + Duck)
        auto measureCpuMs = [] (bool extended)
        {
            constexpr double sr = 48000.0;
            constexpr int total = 480000;
            auto rev = dsp::createEffect (dsp::EffectType::reverb);
            rev->prepare (sr, 256);
            if (extended)
            {
                rev->setParam (dsp::mrReverb::followIndex, 0.0f);
                rev->setParam (dsp::mrReverb::spaceIndex, 3.2f);
                rev->setParam (dsp::mrReverb::earlyIndex, 0.25f);
                rev->setParam (dsp::mrReverb::duckIndex, 0.5f);
                rev->setParam (dsp::mrReverb::modIndex, 0.2f);
                rev->setParam (dsp::mrReverb::decayLowIndex, 1.38f);
                rev->setParam (dsp::mrReverb::decayHighIndex, 0.54f);
                rev->setParam (dsp::mrReverb::postLowIndex, -5.0f);
                rev->setParam (dsp::mrReverb::postMidIndex, 2.0f);
                rev->setParam (dsp::mrReverb::postHighIndex, -6.0f);
                rev->setParam (dsp::mrReverb::inputLPIndex, 16000.0f);
                rev->setParam (dsp::mrReverb::diffGainIndex, -6.0f);
            }
            std::vector<float> srcL (static_cast<size_t> (total), 0.0f), srcR (static_cast<size_t> (total), 0.0f);
            fillDeterministicStereoInput (srcL, srcR, sr, 48000);
            std::vector<double> runs;
            volatile float sink = 0.0f;
            for (int r = 0; r < 5; ++r)
            {
                rev->reset();
                auto l = srcL, rr = srcR;
                const auto t0 = std::chrono::steady_clock::now();
                for (int at = 0; at < total; at += 256)
                    rev->process (l.data() + at, rr.data() + at, std::min (256, total - at), nullptr, nullptr, 120.0);
                const auto t1 = std::chrono::steady_clock::now();
                sink = sink + l.back() + rr.back();
                runs.push_back (std::chrono::duration<double, std::milli> (t1 - t0).count());
            }
            std::sort (runs.begin(), runs.end());
            return runs[2];
        };
        const double cpuLegacyMs = measureCpuMs (false);
        const double cpuExtendedMs = measureCpuMs (true);

        std::ofstream meas (qaRoot / "measurements.txt");
        meas << std::fixed << std::setprecision (6);
        meas << "factory_40_48k_maxDiff=" << maxDiff48 << "\n";
        meas << "factory_40_44k1_maxDiff=" << maxDiff44 << "\n";
        meas << "new_legacy_neutral_10s_48k_median_ms=" << cpuLegacyMs << "\n";
        meas << "new_legacy_neutral_realtime_pct=" << (cpuLegacyMs / 10000.0 * 100.0) << "\n";
        meas << "new_full_extended_10s_48k_median_ms=" << cpuExtendedMs << "\n";
        meas << "new_full_extended_realtime_pct=" << (cpuExtendedMs / 10000.0 * 100.0) << "\n";

        // 11c. Capture all 6 SVG-equivalent native PNG frames at 100% (960x654)
        view.setSize (MrReverbView::baseWidth, MrReverbView::baseHeight);
        view.resized();

        // State 1: Moss & Signal -- Default, Reflections + Room, Size linked
        applyLook ("moss-signal");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        view.selectBank (0);
        view.setMixLockEnabled (false);
        view.setWetSoloEnabled (false);
        view.setHoldEnabled (false);
        view.setTraceVisible (true);
        view.initBank();
        view.setGraphView (0);
        view.setDetailPane (0);
        view.setPreviewTelemetry (makeMusicalPreviewTelemetry (-15.6f, 0.0f, 120.0));
        view.refreshImpulseProbeNow();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), capDir / "state_1_moss_reflections_room.png");

        // State 2: Studio Night -- Velvet Hall, Bank B, Decay EQ + EQ nodes, FFT on, Duck -2.4
        applyLook ("studio-night");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        view.selectBank (1);
        view.recallExamplePreset ("velvet");
        view.setGraphView (1);
        view.setDetailPane (3);
        view.setPreviewTelemetry (makeMusicalPreviewTelemetry (-18.4f, -2.4f, 120.0));
        savePng (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), capDir / "state_2_studio_night_decay_eq.png");

        // State 3: Porcelain -- Vocal Pocket, Bank B, Post EQ + EQ nodes, FFT on, Duck -7.4
        applyLook ("porcelain");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        view.selectBank (1);
        view.recallExamplePreset ("pocket");
        view.setGraphView (2);
        view.setDetailPane (3);
        view.setPreviewTelemetry (makeMusicalPreviewTelemetry (-15.9f, -7.4f, 120.0));
        savePng (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), capDir / "state_3_porcelain_post_eq.png");

        // State 4: Dusk Rose -- Vocal Pocket + Sync 1/16T, Reflections + Timing, Duck -8.4
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        view.selectBank (1);
        view.recallExamplePreset ("pocket");
        REQUIRE (view.commitParamText (dsp::mrReverb::syncIndex, "1/16T"));
        view.setGraphView (0);
        view.setDetailPane (1);
        view.setPreviewTelemetry (makeMusicalPreviewTelemetry (-9.7f, -8.4f, 120.0));
        view.refreshImpulseProbeNow();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), capDir / "state_4_dusk_rose_timing_sync.png");

        // State 5: Sea Glass -- Velvet Hall + Diff. gain -23 dB, Post EQ + Filters, Wet solo ON
        applyLook ("sea-glass");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        view.selectBank (0);
        view.recallExamplePreset ("velvet");
        REQUIRE (view.commitParamText (dsp::mrReverb::diffFreqIndex, "3.3 kHz"));
        REQUIRE (view.commitParamText (dsp::mrReverb::diffGainIndex, "-23.0 dB"));
        view.setGraphView (2);
        view.setDetailPane (2);
        view.setWetSoloEnabled (true);
        view.setPreviewTelemetry (makeMusicalPreviewTelemetry (-10.7f, -2.4f, 120.0));
        savePng (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), capDir / "state_5_sea_glass_filters_wet_solo.png");
        view.setWetSoloEnabled (false);

        // State 6: High Contrast -- Piano Return (100% Mix), Reflections + Room, Mix locked ON
        applyLook ("high-contrast");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        view.selectBank (0);
        applyReverbFactoryPreset (studio, fx.id, "mrReverbPianoReturn");
        view.setMixLockEnabled (true);
        view.setGraphView (0);
        view.setDetailPane (0);
        view.setPreviewTelemetry (makeMusicalPreviewTelemetry (-14.8f, 0.0f, 120.0));
        view.refreshImpulseProbeNow();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), capDir / "state_6_high_contrast_mix_locked.png");
        view.setMixLockEnabled (false);

        // Zoom + Overlay captures (Moss & Signal)
        applyLook ("moss-signal");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        view.initBank();
        view.setGraphView (0);
        view.setDetailPane (0);
        view.setPreviewTelemetry (makeMusicalPreviewTelemetry (-15.6f, 0.0f, 120.0));
        view.refreshImpulseProbeNow();

        view.setSize (480, 327);
        view.resized();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), capDir / "zoom_50.png");

        view.setSize (1440, 981);
        view.resized();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), capDir / "zoom_150.png");

        view.setSize (MrReverbView::baseWidth, MrReverbView::baseHeight);
        view.resized();
        view.setControlsDrawerOpen (true);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), capDir / "controls_drawer.png");
        view.setControlsDrawerOpen (false);

        view.openHelpOverlay();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f), capDir / "help_overlay.png");
        view.closeActiveOverlay();
    }

    view.setLookAndFeel (nullptr);
    setup::setReducedMotionEnabled (savedReducedMotion);
    applyLook (savedLookBefore);
}
