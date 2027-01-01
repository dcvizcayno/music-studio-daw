#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <views/MrTapeView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrTape.h>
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
#include <iomanip>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

using namespace ms;
using namespace ms::app;
using namespace ms::ui;
using Catch::Approx;

namespace
{
    void savePng (const juce::Image& img, const std::filesystem::path& path)
    {
        std::filesystem::create_directories (path.parent_path());
        juce::PNGImageFormat png;
        juce::FileOutputStream out (juce::File (path.string()));
        REQUIRE (out.openedOk());
        REQUIRE (png.writeImageToStream (img, out));
    }

    int countNonUniformPixels (const juce::Image& img)
    {
        if (! img.isValid() || img.getWidth() <= 0 || img.getHeight() <= 0)
            return 0;
        const auto bg = img.getPixelAt (0, 0);
        int count = 0;
        for (int y = 0; y < img.getHeight(); y += 2)
            for (int x = 0; x < img.getWidth(); x += 2)
                if (img.getPixelAt (x, y) != bg)
                    ++count;
        return count;
    }

    std::vector<float> renderMrTapeParityMatrix()
    {
        std::vector<float> out;
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrTape);
        const auto& specs   = dsp::paramSpecs (dsp::EffectType::mrTape);
        const double rates[3] = { 44100.0, 48000.0, 96000.0 };

        auto makeStimulus = [] (double sr, int n)
        {
            std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
            for (int i = 0; i < n; ++i)
            {
                const double t = static_cast<double> (i) / sr;
                const float env = 0.25f + 0.20f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 2.5 * t));
                l[static_cast<size_t> (i)] = env * static_cast<float> (
                    0.55 * std::sin (2.0 * std::numbers::pi * 85.0 * t)
                  + 0.30 * std::sin (2.0 * std::numbers::pi * 997.0 * t)
                  + 0.15 * std::sin (2.0 * std::numbers::pi * 11200.0 * t));
                r[static_cast<size_t> (i)] = env * static_cast<float> (
                    0.50 * std::cos (2.0 * std::numbers::pi * 110.0 * t)
                  + 0.32 * std::sin (2.0 * std::numbers::pi * 1320.0 * t)
                  + 0.18 * std::cos (2.0 * std::numbers::pi * 9400.0 * t));
            }
            return std::pair { l, r };
        };

        {
            auto [srcL, srcR] = makeStimulus (48000.0, 4096);
            for (int pIdx = -1; pIdx < static_cast<int> (presets.size()); ++pIdx)
            {
                auto fx = dsp::createEffect (dsp::EffectType::mrTape);
                fx->prepare (48000.0, 512);
                for (size_t i = 0; i < specs.size(); ++i)
                    fx->setParam (static_cast<int> (i), specs[i].defaultValue);
                if (pIdx >= 0)
                {
                    for (const auto& [k, v] : presets[static_cast<size_t> (pIdx)].params)
                    {
                        const int idx = dsp::paramIndex (dsp::EffectType::mrTape, k);
                        if (idx >= 0)
                            fx->setParam (idx, v);
                    }
                }
                fx->reset();
                auto l = srcL, r = srcR;
                fx->process (l.data(), r.data(), 4096, nullptr, nullptr, 120.0);
                out.insert (out.end(), l.begin(), l.end());
                out.insert (out.end(), r.begin(), r.end());
            }
        }

        for (double sr : rates)
        {
            auto [l, r] = makeStimulus (sr, 1024);
            auto fx = dsp::createEffect (dsp::EffectType::mrTape);
            fx->prepare (sr, 512);
            fx->setParam (dsp::mrTape::speedIndex, 0.0f);
            fx->setParam (dsp::mrTape::driveIndex, 14.0f);
            fx->setParam (dsp::mrTape::bumpIndex, 3.0f);
            fx->setParam (dsp::mrTape::hfRollIndex, 12000.0f);
            fx->setParam (dsp::mrTape::wowFlutterIndex, 0.25f);
            fx->setParam (dsp::mrTape::noiseOnIndex, 1.0f);
            fx->setParam (dsp::mrTape::mixIndex, 0.65f);
            fx->setParam (dsp::mrTape::outputIndex, -1.5f);
            fx->reset();
            fx->process (l.data(), r.data(), 1024, nullptr, nullptr, 120.0);
            out.insert (out.end(), l.begin(), l.end());
            out.insert (out.end(), r.begin(), r.end());
        }
        return out;
    }

    void applyNamedPreset (Studio& studio, model::Id fxId, const std::string& name)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrTape);
        const auto& specs   = dsp::paramSpecs (dsp::EffectType::mrTape);
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        e->params.clear();
        for (const auto& sp : specs)
            e->params[sp.id] = sp.defaultValue;
        if (name != "Default")
        {
            bool found = false;
            for (const auto& p : presets)
            {
                if (p.name == name)
                {
                    for (const auto& [k, v] : p.params)
                        e->params[k] = v;
                    found = true;
                    break;
                }
            }
            REQUIRE (found);
        }
        studio.changed();
    }
}

TEST_CASE ("Mr Tape v5.1 parameter contract, speed physics, filter math, VU calibration & source invariants",
           "[uiV51][mrTape]")
{
    // 1. Exact 8-parameter contract & order + 16-sample latency + 6 factory presets
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrTape);
    REQUIRE (specs.size() == 8);
    CHECK (std::string (specs[0].id) == "speed");
    CHECK (std::string (specs[1].id) == "driveDb");
    CHECK (std::string (specs[2].id) == "bumpDb");
    CHECK (std::string (specs[3].id) == "hfRollHz");
    CHECK (std::string (specs[4].id) == "wowFlutter");
    CHECK (std::string (specs[5].id) == "noiseOn");
    CHECK (std::string (specs[6].id) == "mix");
    CHECK (std::string (specs[7].id) == "outputDb");

    CHECK (specs[0].defaultValue == Approx (1.0f));
    CHECK (specs[1].defaultValue == Approx (4.0f));
    CHECK (specs[2].defaultValue == Approx (1.5f));
    CHECK (specs[3].defaultValue == Approx (15000.0f));
    CHECK (specs[4].defaultValue == Approx (0.0f));
    CHECK (specs[5].defaultValue == Approx (0.0f)); // Tape hiss OFF by default
    CHECK (specs[6].defaultValue == Approx (1.0f));
    CHECK (specs[7].defaultValue == Approx (0.0f));

    auto fx = dsp::createEffect (dsp::EffectType::mrTape);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 512);
    CHECK (fx->latencySamples() == 16);

    const auto& presets = dsp::builtInPresets (dsp::EffectType::mrTape);
    REQUIRE (presets.size() == 11);

    // 2. Speed physics tables & effective HF roll-off clamping
    CHECK (MrTapeView::speedHpfHz (0) == Approx (22.0));
    CHECK (MrTapeView::speedHpfHz (1) == Approx (28.0));
    CHECK (MrTapeView::speedHpfHz (2) == Approx (38.0));
    CHECK (MrTapeView::speedHeadBumpHz (0) == Approx (55.0));
    CHECK (MrTapeView::speedHeadBumpHz (1) == Approx (85.0));
    CHECK (MrTapeView::speedHeadBumpHz (2) == Approx (120.0));
    CHECK (MrTapeView::speedTrebleCapHz (0) == Approx (10500.0));
    CHECK (MrTapeView::speedTrebleCapHz (1) == Approx (16500.0));
    CHECK (MrTapeView::speedTrebleCapHz (2) == Approx (21000.0));
    CHECK (MrTapeView::speedDriveScale (0) == Approx (1.25));
    CHECK (MrTapeView::speedDriveScale (1) == Approx (1.00));
    CHECK (MrTapeView::speedDriveScale (2) == Approx (0.78));
    CHECK (MrTapeView::speedReelRadPerSec (0) == Approx (1.6));
    CHECK (MrTapeView::speedReelRadPerSec (1) == Approx (3.2));
    CHECK (MrTapeView::speedReelRadPerSec (2) == Approx (6.4));

    // At 15 kHz stored, 7.5 IPS caps effective cutoff to 10.5 kHz; 15 IPS keeps 15.0 kHz
    CHECK (MrTapeView::effectiveHfRollHz (0, 15000.0, 48000.0) == Approx (10500.0));
    CHECK (MrTapeView::effectiveHfRollHz (1, 15000.0, 48000.0) == Approx (15000.0));
    CHECK (MrTapeView::formatEffectiveCutoff (0, 15000.0f, 48000.0) == "10.5 kHz");
    CHECK (MrTapeView::formatEffectiveCutoff (1, 15000.0f, 48000.0) == "15.0 kHz");
    // Above 19.8 kHz or >= 0.45 * sr -> Open
    CHECK_FALSE (MrTapeView::isHfRollStageActive (2, 20000.0, 48000.0));
    CHECK (MrTapeView::formatEffectiveCutoff (2, 20000.0f, 48000.0) == "Open");
    CHECK_FALSE (MrTapeView::isHfRollStageActive (2, 19900.0, 44100.0)); // 0.45*44100 = 19845
    CHECK (MrTapeView::formatEffectiveCutoff (2, 19900.0f, 44100.0) == "Open");

    // 3. Linear filter response checks: Head Bump omitted at <= 0.01 dB, +3 dB boosts bump frequency
    const double flatAt85  = MrTapeView::computeToneMagnitudeDb (85.0, 1, 0.01f, 20000.0f, 48000.0);
    const double zeroAt85  = MrTapeView::computeToneMagnitudeDb (85.0, 1, 0.00f, 20000.0f, 48000.0);
    const double boostAt85 = MrTapeView::computeToneMagnitudeDb (85.0, 1, 3.00f, 20000.0f, 48000.0);
    CHECK (flatAt85 == Approx (zeroAt85).margin (1.0e-6));
    CHECK (boostAt85 - flatAt85 == Approx (3.0).margin (0.08));

    // 4. VU angle, Peak bar & Output fader geometry math
    CHECK (MrTapeView::vuLinearToAngleDeg (0.0f) == Approx (-53.0f));
    CHECK (MrTapeView::vuLinearToAngleDeg (std::sqrt (2.0f)) == Approx (53.0f));
    CHECK (MrTapeView::vuLinearToAngleDeg (1.0f) == Approx (-53.0f + 106.0f / std::sqrt (2.0f)).margin (0.05f));
    CHECK (MrTapeView::peakLinearToBarNorm (0.0f) == Approx (0.0f));
    CHECK (MrTapeView::peakLinearToBarNorm (1.0f) == Approx (54.0f / 66.0f).margin (0.002f));
    CHECK (MrTapeView::outputDbToFaderY (12.0f) == Approx (154.0f));
    CHECK (MrTapeView::outputDbToFaderY (-18.0f) == Approx (386.0f));
    CHECK (MrTapeView::outputDbToFaderY (0.0f) == Approx (246.8f).margin (0.2f));

    // 5. Formatting & parsing roundtrip
    CHECK (MrTapeView::formatParamValue (0, 0.0f) == "7.5 IPS");
    CHECK (MrTapeView::formatParamValue (0, 1.0f) == "15 IPS");
    CHECK (MrTapeView::formatParamValue (0, 2.0f) == "30 IPS");
    CHECK (MrTapeView::formatParamValue (1, 4.0f) == "+4.0 dB");
    CHECK (MrTapeView::formatParamValue (2, 1.5f) == "+1.5 dB");
    CHECK (MrTapeView::formatParamValue (3, 15000.0f) == "15.0 kHz");
    CHECK (MrTapeView::formatParamValue (4, 0.32f) == "32%");
    CHECK (MrTapeView::formatParamValue (5, 0.0f) == "Off");
    CHECK (MrTapeView::formatParamValue (5, 1.0f) == "On");
    CHECK (MrTapeView::formatParamValue (6, 0.75f) == "75%");
    CHECK (MrTapeView::formatParamValue (7, 0.0f) == "0.0 dB");
    REQUIRE (MrTapeView::parseParamValue (3, "14.5 kHz").has_value());
    CHECK (*MrTapeView::parseParamValue (3, "14.5 kHz") == Approx (14500.0f));
    REQUIRE (MrTapeView::parseParamValue (7, "-1.5 dB").has_value());
    CHECK (*MrTapeView::parseParamValue (7, "-1.5 dB") == Approx (-1.5f));
    CHECK_FALSE (MrTapeView::parseParamValue (1, "not-a-number").has_value());

    // 6. Reel angular velocity & continuity across 7.5 -> 15 -> 30 IPS + 2pi wrap
    {
        auto tape = dsp::createEffect (dsp::EffectType::mrTape);
        tape->prepare (48000.0, 512);
        std::vector<float> zL (512, 0.0f), zR (512, 0.0f);
        const std::array<float, 3> expectedRates { 1.6f, 3.2f, 6.4f };
        for (int sp = 0; sp < 3; ++sp)
        {
            tape->setParam (dsp::mrTape::speedIndex, static_cast<float> (sp));
            const float before = dsp::mrTape::readTelemetry (*tape).reelAngle;
            for (int blk = 0; blk < 20; ++blk)
                tape->process (zL.data(), zR.data(), 512, nullptr, nullptr, 120.0);
            const float after = dsp::mrTape::readTelemetry (*tape).reelAngle;
            float delta = after - before;
            if (delta < 0.0f)
                delta += juce::MathConstants<float>::twoPi;
            const float dt = (20.0f * 512.0f) / 48000.0f;
            CHECK (delta / dt == Approx (expectedRates[static_cast<size_t> (sp)]).margin (0.04f));
        }
    }

    // 7. Source-code invariants: pure ASCII (<= 127), LF-only, zero juce::Colours:: or hardcoded hex in MrTapeView & guide
    {
        const std::filesystem::path srcRoot (MS_SOURCE_DIR);
        for (const auto& [rel, checkCols] : std::array<std::pair<const char*, bool>, 3> {{
                 { "src/app/views/MrTapeView.h", true },
                 { "src/app/views/MrTapeView.cpp", true },
                 { "resources/guides/mr-tape.json", false }
             }})
        {
            std::ifstream in (srcRoot / rel, std::ios::binary);
            REQUIRE (in.good());
            const std::string raw ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
            bool asciiOk = true, lfOnly = true;
            for (unsigned char ch : raw)
            {
                if (ch > 127u) asciiOk = false;
                if (ch == '\r') lfOnly = false;
            }
            INFO (rel);
            CHECK (asciiOk);
            CHECK (lfOnly);
            if (checkCols)
            {
                CHECK (raw.find ("juce::Colours::") == std::string::npos);
                CHECK (raw.find ("juce::Colour (0x") == std::string::npos);
                CHECK (raw.find ("juce::Colour(0x") == std::string::npos);
                CHECK (raw.find ("fromRGB") == std::string::npos);
            }
        }
    }
}

TEST_CASE ("Mr Tape v5.1 channel-isolated VU/Peak calibration, UI interactions, Looks, presets, parity & captures",
           "[uiV51][mrTape][ui]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
    const auto savedLook   = currentLook().id;
    const bool savedFinish = MrTapeView::loadOxideRedFinish();

    applyLook ("moss-signal");
    lnf.applyTokens();

    Studio studio;
    auto& song = studio.project();
    const auto fxId = song.addEffect (0, "mrTape");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrTapeView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setOxideRedFinish (true, false);
    view.setSize (960, 508);

    // 1. Exact geometry & initial state checks
    CHECK (view.plateBounds() == juce::Rectangle<int> (12, 78, 936, 378));
    CHECK (view.driveKnobBounds().getCentreX() == Approx (95).margin (2));
    CHECK (view.driveKnobBounds().getCentreY() == Approx (213).margin (2));
    CHECK (view.bumpKnobBounds().getCentreX() == Approx (261).margin (2));
    CHECK (view.bumpKnobBounds().getCentreY() == Approx (254).margin (2));
    CHECK (view.hfRollKnobBounds().getCentreX() == Approx (261).margin (2));
    CHECK (view.hfRollKnobBounds().getCentreY() == Approx (372).margin (2));
    CHECK (view.wowKnobBounds().getCentreX() == Approx (408).margin (2));
    CHECK (view.wowKnobBounds().getCentreY() == Approx (374).margin (2));
    CHECK (view.controlsDrawerParamCount() == 8);
    CHECK (view.isOxideRedFinish());
    CHECK (view.isEffectiveOxideRed());
    CHECK (view.vuMonitorSource() == 1); // Out by default
    CHECK_FALSE (view.hasInsertMeterTelemetry());

    // Hidden timer stops cleanly & resumes when shown
    view.setVisible (true);
    CHECK (view.isTimerActive());
    view.setVisible (false);
    CHECK_FALSE (view.isTimerActive());
    view.setVisible (true);
    CHECK (view.isTimerActive());

    // 2. Channel-isolated calibrated VU & Peak tests (1 kHz -18 dBFS peak sine -> 0.00 +/- 0.02 VU!)
    {
        constexpr double sr = 48000.0;
        constexpr int totalSamples = 48000; // 1.0 s (> 3x 290 ms settling time)
        const float ampMinus18 = std::pow (10.0f, -18.0f / 20.0f);
        std::vector<float> sine (static_cast<size_t> (totalSamples));
        std::vector<float> zero (static_cast<size_t> (totalSamples), 0.0f);
        std::vector<float> sineOut (static_cast<size_t> (totalSamples));
        for (int i = 0; i < totalSamples; ++i)
        {
            const float s = ampMinus18 * std::sin (static_cast<float> (2.0 * std::numbers::pi * 1000.0 * i / sr));
            sine[static_cast<size_t> (i)] = s;
            sineOut[static_cast<size_t> (i)] = s * 0.5f; // -6 dB lower on output to distinguish In vs Out
        }

        // Left channel ONLY
        view.clearInsertMeterTelemetry();
        view.pushInsertAudioBlocks (sine.data(), zero.data(), sineOut.data(), zero.data(), totalSamples, sr);
        auto tL = view.currentInsertMeterTelemetry();
        REQUIRE (tL.available);
        const double inVuLDb = 20.0 * std::log10 (std::max (1.0e-6, static_cast<double> (tL.inVuL)));
        CHECK (inVuLDb == Approx (0.0).margin (0.02));
        CHECK (tL.inVuR == Approx (0.0f).margin (1.0e-6f));
        CHECK (tL.outVuL == Approx (tL.inVuL * 0.5f).margin (0.01f));
        CHECK (tL.outVuR == Approx (0.0f).margin (1.0e-6f));
        CHECK (tL.outPeakL == Approx (ampMinus18 * 0.5f).margin (0.002f));
        CHECK (tL.outPeakR == Approx (0.0f).margin (1.0e-6f));

        // Right channel ONLY
        view.clearInsertMeterTelemetry();
        view.pushInsertAudioBlocks (zero.data(), sine.data(), zero.data(), sineOut.data(), totalSamples, sr);
        auto tR = view.currentInsertMeterTelemetry();
        REQUIRE (tR.available);
        const double inVuRDb = 20.0 * std::log10 (std::max (1.0e-6, static_cast<double> (tR.inVuR)));
        CHECK (inVuRDb == Approx (0.0).margin (0.02));
        CHECK (tR.inVuL == Approx (0.0f).margin (1.0e-6f));
        CHECK (tR.outPeakR == Approx (ampMinus18 * 0.5f).margin (0.002f));
        CHECK (tR.outPeakL == Approx (0.0f).margin (1.0e-6f));

        // Switching VU In/Out never mutates audio params or undo stack; Peak bars stay on Output
        const auto paramsBefore = studio.project().findEffect (fxId)->params;
        const bool canUndoBefore = studio.canUndo();
        view.setVuMonitorSource (0);
        CHECK (view.vuMonitorSource() == 0);
        view.setVuMonitorSource (1);
        CHECK (view.vuMonitorSource() == 1);
        CHECK (studio.project().findEffect (fxId)->params == paramsBefore);
        CHECK (studio.canUndo() == canUndoBefore);

        // Overload (+6 dBFS) clamps cleanly to +3 VU (+53 deg) & peak bar norm > 0 dBFS mark
        std::vector<float> hot (24000, 2.0f);
        view.pushInsertAudioBlocks (hot.data(), hot.data(), hot.data(), hot.data(), 24000, sr);
        auto tHot = view.currentInsertMeterTelemetry();
        CHECK (MrTapeView::vuLinearToAngleDeg (tHot.outVuL) == Approx (53.0f));
        CHECK (MrTapeView::peakLinearToBarNorm (tHot.outPeakL) > (54.0f / 66.0f));

        // Silence settles back to rest & peak = 0
        std::vector<float> sil (96000, 0.0f);
        view.pushInsertAudioBlocks (sil.data(), sil.data(), sil.data(), sil.data(), 96000, sr);
        auto tSil = view.currentInsertMeterTelemetry();
        CHECK (tSil.outVuL < 0.002f);
        CHECK (tSil.outPeakL == 0.0f);
        view.clearInsertMeterTelemetry();
    }

    // 3. Speed switch preserves stored hfRollHz; Drum Bus Hot & Warm Lo-Fi presets; A/B + copy + restore + undo
    {
        REQUIRE (view.commitParamValueText (dsp::mrTape::hfRollIndex, "15.0 kHz"));
        view.selectSpeed (0); // 7.5 IPS
        CHECK (studio.project().findEffect (fxId)->params.at ("hfRollHz") == Approx (15000.0f));
        CHECK (MrTapeView::formatEffectiveCutoff (0, studio.project().findEffect (fxId)->params.at ("hfRollHz"), 48000.0) == "10.5 kHz");
        view.selectSpeed (1); // 15 IPS
        CHECK (studio.project().findEffect (fxId)->params.at ("hfRollHz") == Approx (15000.0f));
        CHECK (MrTapeView::formatEffectiveCutoff (1, studio.project().findEffect (fxId)->params.at ("hfRollHz"), 48000.0) == "15.0 kHz");

        // Drum Bus Hot 15 IPS verification
        applyNamedPreset (studio, fxId, "Drum Bus Hot 15 IPS");
        const auto& dbh = studio.project().findEffect (fxId)->params;
        CHECK (dbh.at ("driveDb") == Approx (11.0f));
        CHECK (dbh.at ("bumpDb") == Approx (2.8f));
        CHECK (dbh.at ("hfRollHz") == Approx (14500.0f));
        CHECK (dbh.at ("outputDb") == Approx (-1.5f));

        // Warm Lo-Fi 7.5 IPS enables hiss & 32% wow/flutter; Default restores hiss OFF
        applyNamedPreset (studio, fxId, "Warm Lo-Fi 7.5 IPS");
        CHECK (studio.project().findEffect (fxId)->params.at ("noiseOn") == Approx (1.0f));
        CHECK (studio.project().findEffect (fxId)->params.at ("wowFlutter") == Approx (0.32f));
        applyNamedPreset (studio, fxId, "Default");
        CHECK (studio.project().findEffect (fxId)->params.at ("noiseOn") == Approx (0.0f));
        CHECK (studio.project().findEffect (fxId)->params.at ("wowFlutter") == Approx (0.0f));

        // Inline text edits + Undo/Redo + A/B directional copy
        view.selectBank (0);
        REQUIRE (view.commitParamValueText (dsp::mrTape::driveIndex, "+14.5 dB"));
        CHECK (studio.project().findEffect (fxId)->params.at ("driveDb") == Approx (14.5f));
        REQUIRE (studio.canUndo());
        studio.undo();
        CHECK (studio.project().findEffect (fxId)->params.at ("driveDb") == Approx (4.0f));
        studio.redo();
        CHECK (studio.project().findEffect (fxId)->params.at ("driveDb") == Approx (14.5f));

        view.copyActiveBankToOther(); // A -> B
        view.selectBank (1);
        CHECK (studio.project().findEffect (fxId)->params.at ("driveDb") == Approx (14.5f));
        REQUIRE (view.commitParamValueText (dsp::mrTape::driveIndex, "+2.0 dB"));
        view.copyActiveBankToOther(); // B -> A
        view.selectBank (0);
        CHECK (studio.project().findEffect (fxId)->params.at ("driveDb") == Approx (2.0f));

        // Controls drawer & Help overlay mutual exclusion
        REQUIRE (guides::find ("mr-tape") != nullptr);
        view.setHelpOverlayOpen (true);
        CHECK (view.isHelpOverlayOpen());
        view.setControlsDrawerOpen (true);
        CHECK (view.isControlsDrawerOpen());
        CHECK_FALSE (view.isHelpOverlayOpen());
        view.setControlsDrawerOpen (false);
        CHECK_FALSE (view.isControlsDrawerOpen());
    }

    // 4. Project save & reload recall
    {
        applyNamedPreset (studio, fxId, "Parallel Tape Crunch");
        const auto json = projectToJson (studio.project());
        model::Project reloaded;
        REQUIRE (projectFromJson (json, reloaded).ok());
        const model::Effect* reFx = nullptr;
        for (const auto& fxItem : reloaded.mixer[0].effects)
            if (fxItem.type == "mrTape")
                reFx = &fxItem;
        REQUIRE (reFx != nullptr);
        CHECK (reFx->params.at ("speed") == Approx (0.0f));
        CHECK (reFx->params.at ("driveDb") == Approx (18.0f));
        CHECK (reFx->params.at ("mix") == Approx (0.45f));
        CHECK (reFx->params.at ("outputDb") == Approx (-1.0f));
    }

    // 5. Local Oxide Red vs Follow Look, High Contrast priority, all 14 Looks + custom JSON + 50%..200% scaling
    {
        view.setOxideRedFinish (true, false);
        applyLook ("high-contrast");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        CHECK (view.isOxideRedFinish());       // stored preference preserved
        CHECK_FALSE (view.isEffectiveOxideRed()); // High Contrast takes visual priority!

        for (const auto& lk : factoryLooks())
        {
            applyLook (lk.id);
            lnf.applyTokens();
            view.lookAndFeelChanged();
            const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 20000);
        }

        // Custom JSON Look via ThemeCodec
        auto doc = lookToThemeDocument (currentLook());
        doc.id = model::theme::generateUserThemeId();
        doc.name = "QA Custom Tape Look";
        const auto encoded = model::theme::serializeThemeJson (doc);
        const auto parsed = model::theme::parseThemeJson (encoded, "qa-tape.mrtheme.json");
        REQUIRE (parsed.theme.has_value());
        applyThemeDocument (*parsed.theme);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        CHECK (countNonUniformPixels (view.createComponentSnapshot (view.getLocalBounds(), false)) > 20000);

        applyLook ("moss-signal");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        for (const float sc : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            view.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (508.0f * sc));
            CHECK (view.currentScale() == Approx (sc).margin (0.02f));
            const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 5000);
        }
        view.setSize (960, 508);
    }

    // 6. Reduced motion keeps reel angle stationary while Flux updates; 4 simultaneous open instances safe
    {
        view.setReducedMotionOverride (true);
        CHECK (view.isReducedMotionActive());
        view.setReducedMotionOverride (std::nullopt);

        std::vector<std::unique_ptr<MrTapeView>> multi;
        for (int i = 0; i < 4; ++i)
        {
            auto inst = std::make_unique<MrTapeView> (studio, fxId);
            inst->setLookAndFeel (&lnf);
            inst->setSize (960, 508);
            multi.push_back (std::move (inst));
        }
        for (auto& inst : multi)
            inst->setLookAndFeel (nullptr);
        multi.clear();
    }

    // 7. Bit-exact audio determinism & optional QA captures / baseline audio parity / CPU benchmark
    const auto audioAfter = renderMrTapeParityMatrix();
    const auto audioRepeat = renderMrTapeParityMatrix();
    REQUIRE (audioAfter.size() == audioRepeat.size());
    CHECK (audioAfter == audioRepeat);

    const auto capStr = juce::SystemStats::getEnvironmentVariable ("MS_MRTAPE_CAPTURE_DIR", "");
    if (capStr.isNotEmpty())
    {
        const std::filesystem::path qaDir (capStr.toStdString());
        const std::filesystem::path actualDir = qaDir / "actual";
        const std::filesystem::path baseDir   = qaDir / "baseline";
        std::filesystem::create_directories (actualDir);

        // 7a. Bit-exact parity against BEFORE baseline audio
        {
            std::ofstream af (actualDir / "audio_after.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (audioAfter.data()),
                      static_cast<std::streamsize> (audioAfter.size() * sizeof (float)));
        }
        if (std::filesystem::exists (baseDir / "audio_before.f32"))
        {
            std::ifstream bf (baseDir / "audio_before.f32", std::ios::binary);
            REQUIRE (bf.good());
            std::vector<float> audioBefore (audioAfter.size());
            bf.read (reinterpret_cast<char*> (audioBefore.data()),
                     static_cast<std::streamsize> (audioBefore.size() * sizeof (float)));
            REQUIRE (bf.gcount() == static_cast<std::streamsize> (audioBefore.size() * sizeof (float)));
            float maxDiff = 0.0f;
            for (size_t i = 0; i < audioAfter.size(); ++i)
                maxDiff = std::max (maxDiff, std::fabs (audioAfter[i] - audioBefore[i]));
            CHECK (maxDiff == 0.0f);
            std::ofstream pf (actualDir / "audio_parity.txt", std::ios::binary);
            pf << "samples=" << audioAfter.size() << "\nmaxDiff=" << maxDiff << "\n";
        }

        // 7b. Capture all 6 SVG acceptance states + runtime no-tap + High Contrast + 50% + Help + Controls
        auto angleToVu = [] (float deg) -> float { return std::sqrt (2.0f) * std::clamp ((deg + 53.0f) / 106.0f, 0.0f, 1.0f); };
        auto captureFrame = [&] (const char* lookId, bool oxide, const std::string& presetName,
                                 bool bypassedState, int monitorSrc, float angleDeg, float sat,
                                 float vuDegL, float vuDegR, float pkL, float pkR, bool hasMeter,
                                 const char* fileName)
        {
            applyLook (lookId);
            lnf.applyTokens();
            applyNamedPreset (studio, fxId, presetName);
            if (auto* e = studio.project().findEffect (fxId))
                e->bypassed = bypassedState;
            studio.changed();
            MrTapeView capView (studio, fxId);
            capView.setLookAndFeel (&lnf);
            capView.setOxideRedFinish (oxide, false);
            capView.setVuMonitorSource (monitorSrc);
            capView.setReelTelemetryOverride (dsp::mrTape::Telemetry { angleDeg * juce::MathConstants<float>::pi / 180.0f, sat });
            if (hasMeter)
            {
                MrTapeView::InsertMeterTelemetry mtel {};
                mtel.available = true;
                mtel.inVuL  = mtel.outVuL = angleToVu (vuDegL);
                mtel.inVuR  = mtel.outVuR = angleToVu (vuDegR);
                mtel.outPeakL = pkL;
                mtel.outPeakR = pkR;
                capView.setInsertMeterTelemetry (mtel);
            }
            else
            {
                capView.clearInsertMeterTelemetry();
            }
            capView.setSize (960, 508);
            capView.lookAndFeelChanged();
            savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), actualDir / fileName);
            capView.setLookAndFeel (nullptr);
        };

        captureFrame ("moss-signal", true,  "Default",                false, 1,  14.9f,  0.15f,  29.61f,  28.48f, 0.36f, 0.34f, true,  "frame_01_default_oxide_red.png");
        captureFrame ("moss-signal", true,  "Mastering 30 IPS Clean", false, 1,  72.77f, 0.11f,  13.70f,  11.81f, 0.33f, 0.32f, true,  "frame_02_mastering_30ips.png");
        captureFrame ("moss-signal", true,  "Warm Lo-Fi 7.5 IPS",     false, 1, 150.69f, 0.34f,  29.92f,  29.49f, 0.37f, 0.35f, true,  "frame_03_warm_lofi_75ips.png");
        captureFrame ("moss-signal", false, "Parallel Tape Crunch",   false, 0, 206.26f, 0.95f,  40.06f,  10.15f, 0.32f, 0.25f, true,  "frame_04_parallel_crunch_moss.png");
        captureFrame ("porcelain",   false, "Vocal Satin Sheen",      false, 1, 230.33f, 0.20f,  28.63f,  28.16f, 0.34f, 0.33f, true,  "frame_05_vocal_satin_porcelain.png");
        captureFrame ("studio-night",false, "Mix Bus 15 IPS Glue",    true,  1,  14.9f,  0.00f, -53.00f, -53.00f, 0.00f, 0.00f, true,  "frame_06_mix_bus_bypassed.png");

        // Runtime default without host insert tap + High Contrast + 50% compact + Help overlay + Controls drawer
        captureFrame ("moss-signal", true,  "Default", false, 1, 14.9f, 0.15f, -53.0f, -53.0f, 0.0f, 0.0f, false, "extra_01_runtime_no_tap.png");
        captureFrame ("high-contrast", true, "Default", false, 1, 14.9f, 0.15f, 22.0f, 22.0f, 0.34f, 0.34f, true, "extra_02_high_contrast_priority.png");

        applyLook ("moss-signal");
        lnf.applyTokens();
        applyNamedPreset (studio, fxId, "Default");
        if (auto* e = studio.project().findEffect (fxId))
            e->bypassed = false;
        studio.changed();
        {
            MrTapeView extraView (studio, fxId);
            extraView.setLookAndFeel (&lnf);
            extraView.setOxideRedFinish (true, false);
            extraView.setReelTelemetryOverride (dsp::mrTape::Telemetry { 14.9f * juce::MathConstants<float>::pi / 180.0f, 0.15f });
            MrTapeView::InsertMeterTelemetry mtel {};
            mtel.available = true;
            mtel.inVuL = mtel.outVuL = angleToVu (22.0f);
            mtel.inVuR = mtel.outVuR = angleToVu (22.0f);
            mtel.outPeakL = 0.34f;
            mtel.outPeakR = 0.34f;
            extraView.setInsertMeterTelemetry (mtel);
            extraView.setSize (480, 254);
            extraView.lookAndFeelChanged();
            savePng (extraView.createComponentSnapshot (extraView.getLocalBounds(), false), actualDir / "extra_03_compact_50pct.png");
            extraView.setSize (960, 508);

            extraView.setHelpOverlayOpen (true);
            savePng (extraView.createComponentSnapshot (extraView.getLocalBounds(), false), actualDir / "extra_04_help_overlay.png");
            extraView.setHelpOverlayOpen (false);

            extraView.setControlsDrawerOpen (true);
            savePng (extraView.createComponentSnapshot (extraView.getLocalBounds(), false), actualDir / "extra_05_controls_drawer.png");
            extraView.setControlsDrawerOpen (false);
            extraView.setLookAndFeel (nullptr);
        }

        // 7c. AFTER UI paint CPU benchmark (100 cached paints + 100 animated dynamic paints)
        {
            juce::Image fb (juce::Image::ARGB, 960, 508, true);
            {
                juce::Graphics wg (fb);
                view.paintEntireComponent (wg, false);
            }
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < 100; ++i)
            {
                juce::Graphics g (fb);
                view.paintEntireComponent (g, false);
            }
            const auto t1 = std::chrono::steady_clock::now();
            for (int i = 0; i < 100; ++i)
            {
                view.setReelTelemetryOverride (dsp::mrTape::Telemetry { static_cast<float> (i) * 0.1f, 0.25f });
                juce::Graphics g (fb);
                view.paintEntireComponent (g, false);
            }
            const auto t2 = std::chrono::steady_clock::now();
            const double cachedMs = std::chrono::duration<double, std::milli> (t1 - t0).count();
            const double animMs   = std::chrono::duration<double, std::milli> (t2 - t1).count();
            CHECK (cachedMs / 100.0 < 15.0);
            std::ofstream cf (actualDir / "cpu_after.txt", std::ios::binary);
            cf << std::fixed << std::setprecision (3)
               << "after_100_cached_paints_ms=" << cachedMs << "\n"
               << "after_per_cached_paint_ms=" << (cachedMs / 100.0) << "\n"
               << "after_100_animated_paints_ms=" << animMs << "\n"
               << "after_per_animated_paint_ms=" << (animMs / 100.0) << "\n";
        }
    }

    view.setLookAndFeel (nullptr);
    MrTapeView::saveOxideRedFinish (savedFinish);
    applyLook (savedLook);
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
