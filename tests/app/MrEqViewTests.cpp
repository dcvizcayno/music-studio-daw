#include <EffectPresets.h>
#include <GuideLibrary.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/MrEqView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrEq.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

using Catch::Approx;
using namespace ms;
using namespace ms::app;
using namespace ms::ui;
namespace meq = ms::dsp::mrEq;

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
        std::ifstream f (p, std::ios::binary);
        REQUIRE (f.good());
        std::ostringstream ss;
        ss << f.rdbuf();
        return ss.str();
    }

    /** Generates a rich vocal-like harmonic + formant stereo clip and runs it through the real Mr EQ DSP
        instance matching `e.params`, then feeds the real Pre/Post audio and live dynamic deltas into `view`. */
    void feedRealDspAudioToView (MrEqView& view, const model::Effect& e)
    {
        constexpr double sr = 48000.0;
        constexpr int totalSamples = 24000; // 0.5 s so dynamic envelope settles naturally
        constexpr double tau = 2.0 * std::numbers::pi;

        std::vector<float> inL (static_cast<size_t> (totalSamples), 0.0f);
        std::vector<float> inR (static_cast<size_t> (totalSamples), 0.0f);
        uint32_t seed = 24611u;
        auto nextNoise = [&seed]() -> double
        {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<double> (seed) / 2147483648.0 - 1.0;
        };
        double low = 0.0;
        for (int i = 0; i < totalSamples; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const double z = nextNoise();
            low += 0.04 * (z - low);
            double y = 0.0;
            const double f0 = 146.83;
            for (int k = 1; k < 44; ++k)
            {
                const double fk = f0 * static_cast<double> (k);
                const double dist = (fk - 1550.0) / 360.0;
                const double amp = 0.045 / std::pow (static_cast<double> (k), 0.88) + 0.014 / (1.0 + dist * dist);
                y += std::sin (tau * fk * t + 0.37 * static_cast<double> (k)) * amp;
            }
            y += 0.05 * low + 0.008 * z + 0.03 * std::sin (tau * 205.0 * t);
            inL[static_cast<size_t> (i)] = static_cast<float> (y);
            inR[static_cast<size_t> (i)] = static_cast<float> (0.96 * y + 0.004 * nextNoise());
        }

        std::vector<float> outL = inL;
        std::vector<float> outR = inR;
        std::array<float, meq::bandCount> deltas {};

        if (! e.bypassed)
        {
            auto fx = dsp::createEffect (dsp::EffectType::eq);
            REQUIRE (fx != nullptr);
            fx->prepare (sr, 256);
            const auto& specs = dsp::paramSpecs (dsp::EffectType::eq);
            for (size_t i = 0; i < specs.size(); ++i)
            {
                const auto it = e.params.find (specs[i].id);
                fx->setParam (static_cast<int> (i), it != e.params.end() ? it->second : specs[i].defaultValue);
            }
            fx->reset();
            for (int pos = 0; pos < totalSamples; pos += 256)
                fx->process (outL.data() + pos, outR.data() + pos, std::min (256, totalSamples - pos), nullptr, nullptr, 120.0);
            deltas = meq::readTelemetry (*fx).bandDeltaDb;
        }

        view.feedRealAudioSnapshot (inL.data(), inR.data(), outL.data(), outR.data(), totalSamples, sr, deltas);
    }
}

TEST_CASE ("Mr EQ v5.1 Dynamic UI, interactions, presets, Looks, zoom and captures", "[ui][mreq]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const bool savedReducedMotion = setup::reducedMotionEnabled();
    const float savedDefaultScaleBefore = MrEqView::loadDefaultScale();

    StudioLookAndFeel lnf;
    applyLook ("studio-night");
    lnf.applyTokens();

    // 1. Source hygiene: zero hardcoded colours, zero juce::Colours::, pure ASCII across all Mr EQ files
    {
        const std::filesystem::path srcRoot (MS_SOURCE_DIR);
        const std::array<const char*, 5> eqFiles { {
            "src/dsp/include/ms/dsp/MrEq.h",
            "src/dsp/src/MrEq.cpp",
            "src/app/views/MrEqView.h",
            "src/app/views/MrEqView.cpp",
            "resources/guides/mr-eq.json"
        } };
        for (const char* rel : eqFiles)
        {
            const auto text = readWholeFile (srcRoot / rel);
            INFO ("Hygiene check: " << rel);
            CHECK (text.find ("juce::Colours::") == std::string::npos);
            CHECK (text.find ("juce::Colour (0x") == std::string::npos);
            CHECK (text.find ("juce::Colour(0x") == std::string::npos);
            int nonAscii = 0;
            for (unsigned char ch : text)
                if (ch > 127u)
                    ++nonAscii;
            CHECK (nonAscii == 0);
        }
    }

    // 2. Formatting and direct numeric entry parsing
    CHECK (MrEqView::formatFrequency (205.0) == "205 Hz");
    CHECK (MrEqView::formatFrequency (1550.0) == "1.55 kHz");
    CHECK (MrEqView::formatDb (6.8) == "+6.8 dB");
    CHECK (MrEqView::formatDb (-4.5) == "-4.5 dB");
    CHECK (MrEqView::formatDb (0.0) == "0.0 dB");
    CHECK (MrEqView::parseParamText (meq::bandIndex (4, meq::bFreq), "1.55 kHz").value_or (0.0f) == Approx (1550.0f));
    CHECK (MrEqView::parseParamText (meq::bandIndex (4, meq::bGain), "+6.8 dB").value_or (0.0f) == Approx (6.8f));
    CHECK (MrEqView::parseParamText (meq::bandIndex (4, meq::bRange), "-4.5").value_or (0.0f) == Approx (-4.5f));
    CHECK (MrEqView::parseParamText (meq::pMix, "50%").value_or (0.0f) == Approx (50.0f));
    CHECK_FALSE (MrEqView::parseParamText (meq::pMix, "not-a-number").has_value());

    // 3. Create Mr EQ with legacy 7-field Classic project data and verify Classic recall + 6-Band seed
    Studio studio;
    model::Effect fx;
    fx.id = studio.project().newId();
    fx.type = dsp::toString (dsp::EffectType::eq);
    fx.params = {
        { "lowCut", 82.0f }, { "lowGain", -0.5f }, { "midFreq", 290.0f },
        { "midGain", -2.0f }, { "midQ", 1.2f }, { "highGain", 1.0f }, { "highCut", 20000.0f }
    };
    studio.project().mixer[0].effects.push_back (fx);
    studio.changed();

    MrEqView view (studio, fx.id);
    view.setLookAndFeel (&lnf);
    view.setSize (MrEqView::baseWidth, MrEqView::baseHeight);
    view.resized();

    // Legacy 7-field effect opens in Classic
    CHECK (view.engineMode() == 0);
    CHECK (view.controlsDrawerParamCount() == 76);

    // Switching to 6 Band seeds 6 Band from Classic without erasing Classic parameters
    view.setEngineMode (1);
    CHECK (view.engineMode() == 1);
    {
        const auto* live = studio.project().findEffect (fx.id);
        REQUIRE (live != nullptr);
        CHECK (live->params.at ("lc") == Approx (82.0f));
        CHECK (live->params.at ("lcOn") == 1.0f);
        CHECK (live->params.at ("b3freq") == Approx (290.0f));
        CHECK (live->params.at ("b3gain") == Approx (-2.0f));
        CHECK (live->params.at ("b3q") == Approx (1.2f));
        // Classic params intact
        CHECK (live->params.at ("midFreq") == Approx (290.0f));
    }

    // Edit 6 Band independently, switch to Classic and back -> 6 Band edits retained!
    CHECK (view.commitValueText (meq::bandIndex (4, meq::bFreq), "1.55 kHz"));
    CHECK (view.commitValueText (meq::bandIndex (4, meq::bGain), "+6.8"));
    CHECK (view.commitValueText (meq::bandIndex (4, meq::bRange), "-4.5"));
    view.setEngineMode (0);
    CHECK (view.engineMode() == 0);
    view.setEngineMode (1);
    CHECK (view.engineMode() == 1);
    CHECK (studio.project().findEffect (fx.id)->params.at ("b4freq") == Approx (1550.0f));
    CHECK (studio.project().findEffect (fx.id)->params.at ("b4gain") == Approx (6.8f));
    CHECK (studio.project().findEffect (fx.id)->params.at ("b4range") == Approx (-4.5f));

    // 4. Band selection vs band enable, Solo clearing, Hold, traces & graph scale
    view.selectBand (4);
    CHECK (view.selectedBand() == 4);
    view.setSoloActive (true);
    CHECK (view.isSoloActive());
    // Changing band clears Solo automatically
    view.selectBand (2);
    CHECK_FALSE (view.isSoloActive());
    CHECK (view.selectedBand() == 2);

    // Toggling enable keeps selection distinct
    view.toggleBandEnabled (2);
    CHECK (studio.project().findEffect (fx.id)->params.at ("b2on") == 0.0f);
    CHECK (view.selectedBand() == 2);
    view.toggleBandEnabled (2);
    CHECK (studio.project().findEffect (fx.id)->params.at ("b2on") == 1.0f);

    view.setGraphSpanDb (24);
    CHECK (view.graphSpanDb() == 24);
    view.setGraphSpanDb (12);
    CHECK (view.graphSpanDb() == 12);

    view.setShowPre (false);
    CHECK_FALSE (view.isShowingPre());
    view.setShowPre (true);
    view.setShowPost (false);
    CHECK_FALSE (view.isShowingPost());
    view.setShowPost (true);
    view.setShowBands (false);
    CHECK_FALSE (view.isShowingBands());
    view.setShowBands (true);

    view.setHoldEnabled (true);
    CHECK (view.isHoldEnabled());
    view.setHoldEnabled (false);
    CHECK_FALSE (view.isHoldEnabled());

    // 5. A/B banks, directional copy, Undo/Redo, Restore, Init
    view.loadAuditionExample (0); // Vocal Detail in Bank A
    CHECK (view.activeBankIndex() == 0);
    CHECK (studio.project().findEffect (fx.id)->params.at ("b4freq") == Approx (1550.0f));
    view.copyActiveBankToOther();
    view.selectBank (1);
    CHECK (view.activeBankIndex() == 1);
    CHECK (studio.project().findEffect (fx.id)->params.at ("b4freq") == Approx (1550.0f));
    // Modify Bank B, confirm Bank A stays unchanged
    CHECK (view.commitValueText (meq::bandIndex (4, meq::bFreq), "3200"));
    CHECK (studio.project().findEffect (fx.id)->params.at ("b4freq") == Approx (3200.0f));
    view.selectBank (0);
    CHECK (studio.project().findEffect (fx.id)->params.at ("b4freq") == Approx (1550.0f));

    // Native Undo / Redo
    CHECK (view.commitValueText (meq::bandIndex (4, meq::bGain), "+10.0"));
    CHECK (studio.project().findEffect (fx.id)->params.at ("b4gain") == Approx (10.0f));
    REQUIRE (studio.undo());
    CHECK (studio.project().findEffect (fx.id)->params.at ("b4gain") == Approx (6.8f));
    REQUIRE (studio.redo());
    CHECK (studio.project().findEffect (fx.id)->params.at ("b4gain") == Approx (10.0f));
    view.restoreActiveBankToPreset();
    CHECK (studio.project().findEffect (fx.id)->params.at ("b4gain") == Approx (6.8f));

    // 6. User preset Save & Delete (factory read-only check)
    CHECK_FALSE (view.canDeleteCurrentPreset());
    const juce::String testPresetName = "MrEqUnitTestPreset_Temp";
    REQUIRE (view.saveUserPresetByName (testPresetName));
    CHECK (view.canDeleteCurrentPreset());
    REQUIRE (view.deleteCurrentUserPreset());
    CHECK_FALSE (view.canDeleteCurrentPreset());

    // 7. Non-modal in-editor Help overlay and Controls (76) drawer
    CHECK_FALSE (view.isHelpOpen());
    view.setHelpOpen (true);
    CHECK (view.isHelpOpen());
    view.setHelpOpen (false);
    CHECK_FALSE (view.isHelpOpen());

    CHECK_FALSE (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (true);
    CHECK (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (false);
    CHECK_FALSE (view.isControlsDrawerOpen());

    // 8. Exercise all 14 built-in Looks + custom JSON theme without crashing or blank renders
    view.loadAuditionExample (0);
    view.selectBand (4);
    feedRealDspAudioToView (view, *studio.project().findEffect (fx.id));

    const auto& allLooks = factoryLooks();
    REQUIRE (allLooks.size() == 14u);
    for (const auto& look : allLooks)
    {
        INFO ("Rendering Look: " << look.id.toStdString());
        applyLook (look.id);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        const auto img = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);
        CHECK (img.getWidth() == 960);
        CHECK (img.getHeight() == 640);
        CHECK (countNonUniformPixels (img) > 10000);
    }

    // Custom JSON theme test
    {
        const auto examplePath = std::filesystem::path (MS_SOURCE_DIR) / "resources/themes/examples/Midnight-Mint.mrtheme.json";
        if (std::filesystem::exists (examplePath))
        {
            const auto json = readWholeFile (examplePath);
            const auto parsed = model::theme::parseThemeJson (json, examplePath.filename().string());
            if (parsed.ok() && parsed.theme.has_value())
            {
                applyThemeDocument (*parsed.theme);
                lnf.applyTokens();
                view.lookAndFeelChanged();
                const auto img = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);
                CHECK (countNonUniformPixels (img) > 10000);
            }
        }
    }

    // 9. Scale clamping & persistence round-trip
    CHECK (MrEqView::clampScale (0.25f) == Approx (0.5f));
    CHECK (MrEqView::clampScale (2.75f) == Approx (2.0f));
    MrEqView::saveDefaultScale (1.25f);
    CHECK (MrEqView::loadDefaultScale() == Approx (1.25f));
    MrEqView::saveDefaultScale (savedDefaultScaleBefore);

    // 10. Env-gated QA screenshot captures (only written when MS_EQ_CAPTURE_DIR is set; CI skips disk writes)
    if (const char* capEnv = std::getenv ("MS_EQ_CAPTURE_DIR"); capEnv != nullptr && *capEnv != '\0')
    {
        const std::filesystem::path capDir (capEnv);
        auto captureState = [&] (const std::string& filename, const juce::String& lookId, float scale)
        {
            applyLook (lookId);
            lnf.applyTokens();
            view.setSize (juce::roundToInt (static_cast<float> (MrEqView::baseWidth) * scale),
                          juce::roundToInt (static_cast<float> (MrEqView::baseHeight) * scale));
            view.lookAndFeelChanged();
            view.resized();
            const auto img = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);
            CHECK (countNonUniformPixels (img) > 5000);
            savePng (img, capDir / filename);
        };

        // Hero Vocal Detail (Band 4 dynamic bell) across Studio Night, Porcelain, High Contrast & 50/100/150/200%
        view.loadAuditionExample (0);
        view.selectBand (4);
        feedRealDspAudioToView (view, *studio.project().findEffect (fx.id));
        captureState ("mr_eq_v51_vocal_detail_studio_night_100.png", "studio-night", 1.0f);
        captureState ("mr_eq_v51_vocal_detail_porcelain_100.png", "porcelain", 1.0f);
        captureState ("mr_eq_v51_vocal_detail_high_contrast_100.png", "high-contrast", 1.0f);
        captureState ("mr_eq_v51_vocal_detail_studio_night_50.png", "studio-night", 0.5f);
        captureState ("mr_eq_v51_vocal_detail_studio_night_150.png", "studio-night", 1.5f);
        captureState ("mr_eq_v51_vocal_detail_studio_night_200.png", "studio-night", 2.0f);

        // Classic mode (Clear Verse)
        view.initializeBank();
        if (auto* e = studio.project().findEffect (fx.id))
        {
            const auto* cv = dsp::findBuiltInPreset ("mrEqClearVerse", nullptr);
            REQUIRE (cv != nullptr);
            e->params.clear();
            for (const auto& [k, v] : cv->params)
                e->params[k] = v;
            studio.changed();
        }
        feedRealDspAudioToView (view, *studio.project().findEffect (fx.id));
        captureState ("mr_eq_v51_classic_studio_night_100.png", "studio-night", 1.0f);

        // Static Notch inspector (Resonance Control, Band 2)
        view.loadAuditionExample (1);
        view.selectBand (2);
        feedRealDspAudioToView (view, *studio.project().findEffect (fx.id));
        captureState ("mr_eq_v51_notch_studio_night_100.png", "studio-night", 1.0f);

        // Cut filter inspector (Low Cut with 12/24/48 dB/oct slopes)
        view.selectBand (0);
        captureState ("mr_eq_v51_cut_studio_night_100.png", "studio-night", 1.0f);

        // Help overlay & Controls (76) drawer
        view.loadAuditionExample (0);
        view.selectBand (4);
        feedRealDspAudioToView (view, *studio.project().findEffect (fx.id));
        view.setHelpOpen (true);
        captureState ("mr_eq_v51_help_overlay_100.png", "studio-night", 1.0f);
        view.setHelpOpen (false);

        view.setControlsDrawerOpen (true);
        captureState ("mr_eq_v51_controls_drawer_100.png", "studio-night", 1.0f);
        view.setControlsDrawerOpen (false);
    }

    view.setLookAndFeel (nullptr);
    setup::setReducedMotionEnabled (savedReducedMotion);
    applyLook (savedLookBefore);
}
