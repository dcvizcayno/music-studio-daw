#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <ui/Widgets.h>
#include <views/EffectEditor.h>
#include <views/MrMachinistView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrMachinist.h>
#include <ms/dsp/MrTape.h>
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
#include <limits>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

using Catch::Approx;
using namespace ms;
using namespace ms::app;
using namespace ms::ui;
namespace mm = ms::dsp::mrMachinist;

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

    std::vector<float> defaultParamVector (dsp::EffectType type)
    {
        const auto& specs = dsp::paramSpecs (type);
        std::vector<float> v;
        v.reserve (specs.size());
        for (const auto& sp : specs)
            v.push_back (sp.defaultValue);
        return v;
    }

    std::vector<float> renderEffectCase (dsp::EffectType type,
                                         const std::vector<float>& params,
                                         double sr = 48000.0,
                                         int frames = 9600,
                                         bool bypassed = false,
                                         bool measureTelemetry = false)
    {
        auto fx = dsp::createEffect (type);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();

        std::vector<float> l (static_cast<size_t> (frames)), r (static_cast<size_t> (frames));
        for (int i = 0; i < frames; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float env = (i % 2400 < 1000) ? 0.55f : 0.14f;
            const float sLow  = 0.40f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 92.0 * t));
            const float sMid  = 0.35f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1000.0 * t));
            const float sHigh = 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 5400.0 * t));
            l[static_cast<size_t> (i)] = env * (sLow + sMid + sHigh);
            r[static_cast<size_t> (i)] = env * (0.92f * sLow + 1.04f * sMid - 0.88f * sHigh);
        }

        if (! bypassed)
        {
            for (int pos = 0; pos < frames; pos += 256)
            {
                const int chunk = std::min (256, frames - pos);
                fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
            }
        }

        std::vector<float> out;
        out.reserve (static_cast<size_t> (frames * 2 + 8));
        for (int i = 0; i < frames; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        out.push_back (static_cast<float> (fx->latencySamples()));
        if (measureTelemetry && type == dsp::EffectType::mrMachinist)
        {
            const auto tel = mm::readTelemetry (*fx);
            out.push_back (tel.vuDb);
            out.push_back (tel.outputPeakDb);
            out.push_back (tel.overload ? 1.0f : 0.0f);
            out.push_back (tel.driveActivity);
        }
        return out;
    }

    std::vector<float> renderMrMachinistParitySuite()
    {
        std::vector<float> all;
        auto append = [&] (const std::vector<float>& v) { all.insert (all.end(), v.begin(), v.end()); };

        append (renderEffectCase (dsp::EffectType::mrMachinist, defaultParamVector (dsp::EffectType::mrMachinist), 48000.0, 9600, false, true));

        if (const auto* d02 = dsp::findBuiltInPreset ("mrMachinistD02"))
            append (renderEffectCase (dsp::EffectType::mrMachinist, dsp::valuesFor (dsp::EffectType::mrMachinist, *d02), 48000.0, 9600, false, true));

        if (const auto* x04 = dsp::findBuiltInPreset ("mrMachinistX04"))
            append (renderEffectCase (dsp::EffectType::mrMachinist, dsp::valuesFor (dsp::EffectType::mrMachinist, *x04), 48000.0, 9600, false, true));

        {
            auto v = defaultParamVector (dsp::EffectType::mrMachinist);
            v[mm::inputDbIndex]  = 3.0f;
            v[mm::driveIndex]    = 4.6f;
            v[mm::outputDbIndex] = 11.0f;
            v[mm::ipsIndex]      = 0.0f;
            append (renderEffectCase (dsp::EffectType::mrMachinist, v, 48000.0, 9600, false, true));
        }

        append (renderEffectCase (dsp::EffectType::mrMachinist, defaultParamVector (dsp::EffectType::mrMachinist), 48000.0, 4800, true, false));
        append (renderEffectCase (dsp::EffectType::mrTape, defaultParamVector (dsp::EffectType::mrTape), 48000.0, 4800, false, false));
        for (const auto& tp : dsp::builtInPresets (dsp::EffectType::mrTape))
            append (renderEffectCase (dsp::EffectType::mrTape, dsp::valuesFor (dsp::EffectType::mrTape, tp), 48000.0, 2400, false, false));

        return all;
    }

    void writeFloatVector (const std::filesystem::path& path, const std::vector<float>& data)
    {
        std::filesystem::create_directories (path.parent_path());
        std::ofstream out (path, std::ios::binary);
        REQUIRE (out.good());
        out.write (reinterpret_cast<const char*> (data.data()), static_cast<std::streamsize> (data.size() * sizeof (float)));
        REQUIRE (out.good());
    }

    std::vector<float> readFloatVector (const std::filesystem::path& path)
    {
        std::ifstream in (path, std::ios::binary | std::ios::ate);
        REQUIRE (in.good());
        const auto bytes = static_cast<size_t> (in.tellg());
        in.seekg (0);
        std::vector<float> data (bytes / sizeof (float));
        in.read (reinterpret_cast<char*> (data.data()), static_cast<std::streamsize> (bytes));
        return data;
    }

    void applyPresetById (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto* p = dsp::findBuiltInPreset (presetId);
        REQUIRE (p != nullptr);
        const auto& specs = mm::specs();
        const auto vals = dsp::valuesFor (dsp::EffectType::mrMachinist, *p);
        auto* fx = studio.project().findEffect (fxId);
        REQUIRE (fx != nullptr);
        for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
            fx->params[specs[i].id] = vals[i];
        studio.changed();
    }

    double measureViewPaintAndTickMs (MrMachinistView* view, int frames)
    {
        const auto t0 = std::chrono::steady_clock::now();
        if (view != nullptr)
        {
            juce::Image scratch (juce::Image::ARGB, std::max (1, view->getWidth()), std::max (1, view->getHeight()), true);
            for (int i = 0; i < frames; ++i)
            {
                juce::Graphics g (scratch);
                view->paintEntireComponent (g, true);
            }
        }
        else
        {
            auto fx = dsp::createEffect (dsp::EffectType::mrMachinist);
            fx->prepare (48000.0, 256);
            std::vector<float> l (256, 0.1f), r (256, 0.1f);
            for (int i = 0; i < frames * 4; ++i)
                fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
        }
        const auto t1 = std::chrono::steady_clock::now();
        return std::chrono::duration<double, std::milli> (t1 - t0).count();
    }
}

TEST_CASE ("Mr Machinist v5.1 parameter contract, 82 noise steps, VU math, 45 presets and source invariants", "[ui][mrMachinist][v51]")
{
    // 1. Exact 7 parameter IDs, order, ranges, defaults
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrMachinist);
    REQUIRE (specs.size() == 7);

    const std::array<const char*, 7> ids { "inputDb", "drive", "outputDb", "ips", "wowFlutter", "noise", "bias" };
    for (size_t i = 0; i < ids.size(); ++i)
        CHECK (std::string (specs[i].id) == ids[i]);

    CHECK (specs[mm::inputDbIndex].min == Approx (-24.0f));
    CHECK (specs[mm::inputDbIndex].max == Approx (24.0f));
    CHECK (specs[mm::inputDbIndex].defaultValue == Approx (0.0f));
    CHECK (specs[mm::driveIndex].min == Approx (0.0f));
    CHECK (specs[mm::driveIndex].max == Approx (10.0f));
    CHECK (specs[mm::driveIndex].defaultValue == Approx (0.0f));
    CHECK (specs[mm::outputDbIndex].min == Approx (-24.0f));
    CHECK (specs[mm::outputDbIndex].max == Approx (24.0f));
    CHECK (specs[mm::outputDbIndex].defaultValue == Approx (0.0f));
    CHECK (specs[mm::ipsIndex].min == Approx (0.0f));
    CHECK (specs[mm::ipsIndex].max == Approx (1.0f));
    CHECK (specs[mm::ipsIndex].defaultValue == Approx (1.0f));
    CHECK (specs[mm::wowFlutterIndex].min == Approx (0.0f));
    CHECK (specs[mm::wowFlutterIndex].max == Approx (1.0f));
    CHECK (specs[mm::wowFlutterIndex].defaultValue == Approx (0.0f));
    CHECK (specs[mm::noiseIndex].min == Approx (0.0f));
    CHECK (specs[mm::noiseIndex].max == Approx (81.0f));
    CHECK (specs[mm::noiseIndex].defaultValue == Approx (0.0f));
    CHECK (specs[mm::biasIndex].min == Approx (-1.0f));
    CHECK (specs[mm::biasIndex].max == Approx (1.0f));
    CHECK (specs[mm::biasIndex].defaultValue == Approx (0.0f));

    // 2. All 82 noise steps: 0=Off, 1=-120 dBFS (enabled!), ..., 81=-40 dBFS
    CHECK (MrMachinistView::formatParamDisplay (mm::noiseIndex, 0.0f) == "Off");
    CHECK (MrMachinistView::formatParamDisplay (mm::noiseIndex, 1.0f) == "-120 dBFS");
    CHECK (MrMachinistView::formatParamDisplay (mm::noiseIndex, 59.0f) == "-62 dBFS");
    CHECK (MrMachinistView::formatParamDisplay (mm::noiseIndex, 81.0f) == "-40 dBFS");
    for (int idx = 0; idx < mm::noiseStepCount; ++idx)
    {
        const auto txt = MrMachinistView::formatParamDisplay (mm::noiseIndex, static_cast<float> (idx));
        const auto parsed = MrMachinistView::parseParamInput (mm::noiseIndex, txt);
        REQUIRE (parsed.has_value());
        CHECK (*parsed == Approx (static_cast<float> (idx)));
    }
    CHECK_FALSE (MrMachinistView::parseParamInput (mm::noiseIndex, "-121").has_value());
    CHECK_FALSE (MrMachinistView::parseParamInput (mm::noiseIndex, "-39").has_value());
    CHECK_FALSE (MrMachinistView::parseParamInput (mm::noiseIndex, "-62.5").has_value());

    // 3. Formatting & parsing for all other controls
    CHECK (MrMachinistView::formatParamDisplay (mm::inputDbIndex, 3.0f) == "+3.0 dB");
    CHECK (MrMachinistView::formatParamDisplay (mm::inputDbIndex, 0.0f) == "0.0 dB");
    CHECK (MrMachinistView::formatParamDisplay (mm::driveIndex, 4.6f) == "4.6");
    CHECK (MrMachinistView::formatParamDisplay (mm::outputDbIndex, -0.6f) == "-0.6 dB");
    CHECK (MrMachinistView::formatParamDisplay (mm::ipsIndex, 0.0f) == "7.5 IPS");
    CHECK (MrMachinistView::formatParamDisplay (mm::ipsIndex, 1.0f) == "15 IPS");
    CHECK (MrMachinistView::formatParamDisplay (mm::wowFlutterIndex, 0.55f) == "55%");
    CHECK (MrMachinistView::formatParamDisplay (mm::biasIndex, 0.28f) == "+28%");
    CHECK (MrMachinistView::formatParamDisplay (mm::biasIndex, -0.05f) == "-5%");

    // 4. VU angle mapping & signed over-range digits
    CHECK (MrMachinistView::vuNeedleAngleDeg (-40.0f) == Approx (-54.0f));
    CHECK (MrMachinistView::vuNeedleAngleDeg (-20.0f) == Approx (-54.0f));
    CHECK (MrMachinistView::vuNeedleAngleDeg (0.0f)   == Approx (-54.0f + 108.0f * 20.0f / 23.0f));
    CHECK (MrMachinistView::vuNeedleAngleDeg (3.0f)   == Approx (54.0f));
    CHECK (MrMachinistView::vuNeedleAngleDeg (8.5f)   == Approx (54.0f)); // needle stops at +3
    CHECK (MrMachinistView::formatVuReadout (8.5f, false)  == "+8.5 VU"); // digits preserve beyond +3
    CHECK (MrMachinistView::formatVuReadout (-40.0f, false) == "-40.0 VU"); // digits preserve below -20
    CHECK (MrMachinistView::formatVuReadout (-3.2f, true)  == "Bypassed");
    CHECK (MrMachinistView::formatPeakReadout (-96.0f, false) == juce::String::fromUTF8 ("\xe2\x89\xa4 -96 dBFS"));
    CHECK (MrMachinistView::formatPeakReadout (1.2f, false) == "+1.2 dBFS");
    CHECK (MrMachinistView::formatPeakReadout (1.2f, true)  == "Bypassed");

    // 5. Compact threshold & scale clamp
    CHECK (MrMachinistView::scaleIsCompact (0.50f));
    CHECK (MrMachinistView::scaleIsCompact (0.74f));
    CHECK_FALSE (MrMachinistView::scaleIsCompact (0.75f));
    CHECK_FALSE (MrMachinistView::scaleIsCompact (1.00f));

    // 6. All 45 factory presets & separate Mr Tape untouched
    const auto& bank = dsp::builtInPresets (dsp::EffectType::mrMachinist);
    REQUIRE (bank.size() == 45);
    CHECK (dsp::builtInPresets (dsp::EffectType::mrTape).size() == 11);

    // 7. Static source invariants (zero juce::Colours::, zero hex literals, pure ASCII)
    const std::filesystem::path root (MS_SOURCE_DIR);
    for (const char* rel : { "src/app/views/MrMachinistView.h", "src/app/views/MrMachinistView.cpp" })
    {
        const auto text = readWholeFile (root / rel);
        CHECK (text.find ("juce::Colours::") == std::string::npos);
        CHECK (text.find ("juce::Colour (0x") == std::string::npos);
        CHECK (text.find ("juce::Colour(0x") == std::string::npos);
        for (unsigned char c : text)
            CHECK (c <= 127);
    }
}

TEST_CASE ("Mr Machinist v5.1 UI behaviors: A/B, Reset, user presets, reel discipline, overload & Help", "[ui][mrMachinist][v51]")
{
    const juce::ScopedJuceInitialiser_GUI juceInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    const auto prevLook = currentLook().id;
    const bool prevReduced = setup::reducedMotionEnabled();
    const float prevDefaultScale = MrMachinistView::loadDefaultScale();

    auto restore = [&]
    {
        applyLook (prevLook);
        setup::setReducedMotionEnabled (prevReduced);
        MrMachinistView::saveDefaultScale (prevDefaultScale);
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    };

    try
    {
        applyLook ("dusk-rose");
        lnf.applyTokens();
        setup::setReducedMotionEnabled (false);

        Studio studio;
        auto& song = studio.project();
        if (song.mixer.size() < 3)
            song.mixer.resize (3);
        song.mixer[1].name = "Kick";
        const auto fxId = song.addEffect (1, "mrMachinist");
        REQUIRE (fxId != model::invalidId);
        studio.changed();

        MrMachinistView view (studio, fxId);
        view.setLookAndFeel (&lnf);
        view.setSize (900, 390);
        view.resized();

        // Real host channel context
        CHECK (view.currentChannelContextLabel() == "Ch 1 / Kick");

        // Help guide preserved
        auto helpComp = MrMachinistView::createHelpContent (640, 480);
        CHECK (helpComp != nullptr);

        // Controls - 7 inline drawer
        CHECK (view.controlsDrawerParamCount() == 7);
        CHECK_FALSE (view.isControlsDrawerOpen());
        view.setControlsDrawerOpen (true);
        CHECK (view.isControlsDrawerOpen());
        view.setControlsDrawerOpen (false);
        CHECK_FALSE (view.isControlsDrawerOpen());

        // Factory preset cannot be deleted
        CHECK (view.currentPresetLabel() == "Init / Clean");
        CHECK_FALSE (view.canDeleteCurrentPreset());
        CHECK_FALSE (view.deleteCurrentUserPresetDirect());

        // A/B banks & directional copy + Reset leaves host bypass intact
        applyPresetById (studio, fxId, "mrMachinistD02");
        CHECK (view.currentPresetLabel() == "Kick - Low Weight");
        CHECK (view.activeBankIndex() == 0);
        view.copyActiveBankToOther();
        view.selectBank (1);
        CHECK (view.activeBankIndex() == 1);
        applyPresetById (studio, fxId, "mrMachinistX04");
        CHECK (view.currentPresetLabel() == "Faded Interlude - Hiss");
        view.selectBank (0);
        CHECK (view.activeBankIndex() == 0);
        CHECK (view.currentPresetLabel() == "Kick - Low Weight");

        // Reset loads Init / Clean without changing host bypass
        song.findEffect (fxId)->bypassed = true;
        studio.changed();
        CHECK (view.isBypassedState());
        view.resetToInitClean();
        CHECK (view.currentPresetLabel() == "Init / Clean");
        CHECK (view.isBypassedState()); // bypass preserved!
        song.findEffect (fxId)->bypassed = false;
        studio.changed();

        // User preset save + user-only delete (leaves current sound intact)
        {
            auto* fx = song.findEffect (fxId);
            fx->params["inputDb"] = 4.5f;
            fx->params["drive"] = 5.2f;
            fx->params["noise"] = 59.0f;
            studio.changed();
            const juce::String testName ("QA Temp Tape Test");
            REQUIRE (view.saveUserPresetDirect (testName));
            CHECK (view.currentPresetLabel() == testName);
            CHECK (view.canDeleteCurrentPreset());
            REQUIRE (view.deleteCurrentUserPresetDirect());
            // Sound values stayed untouched after deleting the preset file
            CHECK (song.findEffect (fxId)->params["inputDb"] == Approx (4.5f));
            CHECK (song.findEffect (fxId)->params["drive"] == Approx (5.2f));
            CHECK (song.findEffect (fxId)->params["noise"] == Approx (59.0f));
            CHECK_FALSE (view.canDeleteCurrentPreset());
        }

        // Twin-reel motion discipline: stopped = frozen, 15 IPS = 2x 7.5 IPS, differential hub 72/58, bypassed/reduced-motion = frozen
        view.resetToInitClean();
        view.setPreviewTelemetryFull (-3.0f, -6.0f, false, 0.5f, false);
        const float s0 = view.supplyReelAngleDeg();
        const float t0 = view.takeupReelAngleDeg();
        view.stepTimerForTest (500.0);
        CHECK (view.supplyReelAngleDeg() == Approx (s0)); // stopped -> stationary
        CHECK (view.takeupReelAngleDeg() == Approx (t0));

        // Playing at 15 IPS
        view.setPreviewTelemetryFull (-3.0f, -6.0f, false, 0.5f, true);
        view.stepTimerForTest (1000.0);
        const float dSupply15 = view.supplyReelAngleDeg() - s0;
        const float dTakeup15 = view.takeupReelAngleDeg() - t0;
        CHECK (dSupply15 == Approx (46.0f).margin (0.05f));
        CHECK (dTakeup15 / dSupply15 == Approx (72.0f / 58.0f).margin (0.002f));

        // Playing at 7.5 IPS -> exact half travel speed
        song.findEffect (fxId)->params["ips"] = 0.0f;
        studio.changed();
        const float s1 = view.supplyReelAngleDeg();
        view.stepTimerForTest (1000.0);
        const float dSupply75 = view.supplyReelAngleDeg() - s1;
        CHECK (dSupply75 == Approx (dSupply15 * 0.5f).margin (0.05f));

        // Bypass freezes reels
        song.findEffect (fxId)->bypassed = true;
        studio.changed();
        const float s2 = view.supplyReelAngleDeg();
        view.stepTimerForTest (1000.0);
        CHECK (view.supplyReelAngleDeg() == Approx (s2));
        song.findEffect (fxId)->bypassed = false;
        studio.changed();

        // Reduced motion freezes reels & steps VU at ~4 Hz (250 ms)
        setup::setReducedMotionEnabled (true);
        const float s3 = view.supplyReelAngleDeg();
        view.setPreviewTelemetryFull (-10.0f, -14.0f, false, 0.2f, true);
        view.stepTimerForTest (100.0);
        CHECK (view.supplyReelAngleDeg() == Approx (s3)); // frozen in reduced motion
        setup::setReducedMotionEnabled (false);

        // Overload latches independently of VU < 0 and clears cleanly
        view.setPreviewTelemetryFull (-5.0f, 1.2f, true, 0.6f, false);
        CHECK (view.displayedOverload());
        view.triggerClearOverload();
        CHECK_FALSE (view.displayedOverload());
        view.clearPreviewTelemetry();

        // Default scale persistence (for new windows only)
        MrMachinistView::saveDefaultScale (1.25f);
        CHECK (MrMachinistView::loadDefaultScale() == Approx (1.25f));
        MrMachinistView::resetDefaultScale();
        CHECK (MrMachinistView::loadDefaultScale() == Approx (1.0f));
    }
    catch (...)
    {
        restore();
        throw;
    }
    restore();
}

TEST_CASE ("Mr Machinist v5.1 visual state captures, audio parity and CPU comparison", "[ui][mrMachinist][v51][capture]")
{
    const char* modeEnv = std::getenv ("MS_MACHINIST_CAPTURE_MODE");
    const char* outEnv  = std::getenv ("MS_MACHINIST_CAPTURE_DIR");
    if (modeEnv == nullptr || outEnv == nullptr)
        return;

    const std::string mode (modeEnv);
    const std::filesystem::path outDir (outEnv);
    std::filesystem::create_directories (outDir);

    juce::ScopedJuceInitialiser_GUI juceInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    const auto prevLook = currentLook().id;
    const bool prevReduced = setup::reducedMotionEnabled();
    const float prevDefaultScale = MrMachinistView::loadDefaultScale();

    auto restore = [&]
    {
        applyLook (prevLook);
        setup::setReducedMotionEnabled (prevReduced);
        MrMachinistView::saveDefaultScale (prevDefaultScale);
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    };

    try
    {
        Studio studio;
        auto& song = studio.project();
        if (song.mixer.size() < 3)
            song.mixer.resize (3);
        song.mixer[1].name = "Kick";
        const auto fxId = song.addEffect (1, "mrMachinist");
        REQUIRE (fxId != model::invalidId);
        studio.changed();

        // Contract & bit-exact audio parity (including separate Mr Tape)
        const auto audioVec = renderMrMachinistParitySuite();
        writeFloatVector (outDir / "audio_mrmachinist.f32", audioVec);

        if (const char* refEnv = std::getenv ("MS_MACHINIST_PARITY_REF"))
        {
            const auto refVec = readFloatVector (refEnv);
            REQUIRE (refVec.size() == audioVec.size());
            double maxDiff = 0.0;
            for (size_t i = 0; i < refVec.size(); ++i)
                maxDiff = std::max (maxDiff, std::fabs (static_cast<double> (refVec[i]) - static_cast<double> (audioVec[i])));
            CHECK (maxDiff == 0.0);
        }

        applyLook ("dusk-rose");
        lnf.applyTokens();
        MrMachinistView view (studio, fxId);
        view.setLookAndFeel (&lnf);

        auto snap = [&] (const std::string& filename, int w, int h)
        {
            view.setSize (w, h);
            view.resized();
            auto img = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);
            CHECK (countNonUniformPixels (img) > 100);
            savePng (img, outDir / filename);
        };

        if (mode == "after")
        {
            // Frame 01: Init / Clean in Dusk Rose, 15 IPS, idle needle at left stop
            applyLook ("dusk-rose");
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            view.resetToInitClean();
            view.setPreviewTelemetryFull (-40.0f, -96.0f, false, 0.0f, false);
            snap ("actual-01-init.png", 900, 390);

            // Frame 02: D02 Kick - Low Weight, 7.5 IPS, Dusk Rose
            applyPresetById (studio, fxId, "mrMachinistD02");
            view.setPreviewTelemetryFull (-3.2f, -6.8f, false, 0.65f, true);
            view.stepTimerForTest (850.0);
            snap ("actual-02-d02-75ips.png", 900, 390);

            // Frame 03: X04 Faded Interlude - Hiss in Paper Atelier (light Look), hiss -62 dBFS, +1.1 VU
            applyLook ("paper-atelier");
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            applyPresetById (studio, fxId, "mrMachinistX04");
            view.setPreviewTelemetryFull (1.1f, -4.7f, false, 0.85f, false);
            snap ("actual-03-x04-paper-hiss.png", 900, 390);

            // Frame 04: Modified X04 * in High Contrast, raised Output +11 dB latches Overload while VU < 0 (-5.0 VU)
            applyLook ("high-contrast");
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            song.findEffect (fxId)->params["outputDb"] = 11.0f;
            studio.changed();
            view.setPreviewTelemetryFull (-5.0f, 1.2f, true, 0.60f, false);
            snap ("actual-04-x04-hc-overload.png", 900, 390);

            // Frame 05: Lead - Pop Lift at 50% compact (450x195)
            applyLook ("midnight-studio");
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            applyPresetById (studio, fxId, "mrMachinistV02");
            view.setPreviewTelemetryFull (0.0f, -9.0f, false, 0.45f, false);
            snap ("actual-05-50pct.png", 450, 195);

            // Frame 06: Bypassed at 50% compact (450x195) in Dusk Rose
            applyLook ("dusk-rose");
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            song.findEffect (fxId)->bypassed = true;
            studio.changed();
            view.setPreviewTelemetryFull (-20.0f, -96.0f, false, 0.0f, false);
            snap ("actual-06-50pct-bypassed.png", 450, 195);

            // Restore active for additional scales & states
            song.findEffect (fxId)->bypassed = false;
            studio.changed();
            applyPresetById (studio, fxId, "mrMachinistD02");
            view.setPreviewTelemetryFull (-3.2f, -6.8f, false, 0.65f, false);
            snap ("actual-74pct.png", 666, 289);
            snap ("actual-75pct.png", 675, 293);
            snap ("actual-125pct.png", 1125, 488);
            snap ("actual-150pct.png", 1350, 585);
            snap ("actual-200pct.png", 1800, 780);

            // Reduced motion state (analog face & needle intact, reels frozen)
            setup::setReducedMotionEnabled (true);
            view.setPreviewTelemetryFull (-4.5f, -7.2f, false, 0.50f, true);
            snap ("actual-reduced-motion.png", 900, 390);
            setup::setReducedMotionEnabled (false);

            // Controls - 7 inline drawer open
            view.setControlsDrawerOpen (true);
            snap ("actual-controls-drawer.png", 900, 390);
            view.setControlsDrawerOpen (false);

            // External JSON ThemeDocument reload
            {
                const auto factoryDocs = factoryThemeDocuments();
                REQUIRE (factoryDocs.size() > 9u);
                auto customDoc = factoryDocs[0];
                customDoc.id = model::theme::generateUserThemeId();
                customDoc.name = "Cobalt Tape Lab (JSON)";
                customDoc.colours["accent"]     = 0xff22d3eeu;
                customDoc.colours["accentSoft"] = 0x3322d3eeu;
                const auto jsonStr = model::theme::serializeThemeJson (customDoc);
                const auto parsed = model::theme::parseThemeJson (jsonStr, "cobalt-tape-lab.mrtheme.json");
                REQUIRE (parsed.ok());
                applyThemeDocument (*parsed.theme);
                lnf.applyTokens();
                view.sendLookAndFeelChange();
                snap ("actual-external-json.png", 900, 390);
            }

            // CPU comparison matching cpu_before.txt methodology
            applyLook ("dusk-rose");
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            const double closedMs = measureViewPaintAndTickMs (nullptr, 30);
            view.setSize (900, 390);
            view.resized();
            view.setPreviewTelemetryFull (-40.0f, -96.0f, false, 0.0f, false);
            const double openIdleMs = measureViewPaintAndTickMs (&view, 30);
            view.setPreviewTelemetryFull (-3.2f, -6.8f, false, 0.55f, true);
            const double openPlayMs = measureViewPaintAndTickMs (&view, 30);
            std::ofstream cpu (outDir / "cpu_after.txt");
            cpu << std::fixed << std::setprecision (3)
                << "closed_dsp_ms=" << closedMs << "\n"
                << "open_idle_30f_ms=" << openIdleMs << "\n"
                << "open_active_30f_ms=" << openPlayMs << "\n";
        }
    }
    catch (...)
    {
        restore();
        throw;
    }
    restore();
}
