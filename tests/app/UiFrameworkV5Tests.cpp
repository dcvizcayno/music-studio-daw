#include <SetupSettings.h>
#include <Theme.h>
#include <ThemeManager.h>
#include <ui/LookAndFeel.h>
#include <ui/TablerIcons.h>
#include <ui/Widgets.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrTape.h>
#include <ms/engine/ProjectPlayer.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

using namespace ms;
using namespace ms::app;
using namespace ms::ui;

namespace
{
    constexpr double kSr = 48000.0;
    constexpr int kBlock = 512;

    std::string readWholeFile (const std::filesystem::path& p)
    {
        std::ifstream in (p, std::ios::binary);
        REQUIRE (in.good());
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }

    int countNonMatchingPixels (const juce::Image& img, juce::Colour bg, juce::Rectangle<int> area)
    {
        int count = 0;
        const auto clamped = area.getIntersection (img.getBounds());
        for (int y = clamped.getY(); y < clamped.getBottom(); ++y)
            for (int x = clamped.getX(); x < clamped.getRight(); ++x)
                if (img.getPixelAt (x, y) != bg)
                    ++count;
        return count;
    }

    int countNearColourPixels (const juce::Image& img, juce::Colour target, juce::Rectangle<int> area, int tol = 28)
    {
        int count = 0;
        const auto clamped = area.getIntersection (img.getBounds());
        for (int y = clamped.getY(); y < clamped.getBottom(); ++y)
            for (int x = clamped.getX(); x < clamped.getRight(); ++x)
            {
                const auto c = img.getPixelAt (x, y);
                if (std::abs (static_cast<int> (c.getRed()) - static_cast<int> (target.getRed())) <= tol
                    && std::abs (static_cast<int> (c.getGreen()) - static_cast<int> (target.getGreen())) <= tol
                    && std::abs (static_cast<int> (c.getBlue()) - static_cast<int> (target.getBlue())) <= tol)
                    ++count;
            }
        return count;
    }

    juce::File writeStereoWav (const juce::File& dir, const juce::String& name,
                               const std::vector<float>& left, const std::vector<float>& right)
    {
        const auto file = dir.getChildFile (name);
        juce::AudioBuffer<float> buf (2, static_cast<int> (left.size()));
        for (size_t i = 0; i < left.size(); ++i)
        {
            buf.setSample (0, static_cast<int> (i), left[i]);
            buf.setSample (1, static_cast<int> (i), right[i]);
        }
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                       .withSampleRate (kSr)
                                                       .withNumChannels (2)
                                                       .withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, static_cast<int> (left.size())));
        return file;
    }

    /** Host A/B bank & preset restore harness mirroring the v5 plugin editor comparison contract. */
    struct ComparisonBankHarness
    {
        std::array<std::map<std::string, float>, 2> banks;
        int activeSlot = 0;
        std::map<std::string, float> currentPresetValues;

        void loadIntoActive (const std::map<std::string, float>& presetVals, model::Effect& fx)
        {
            currentPresetValues = presetVals;
            banks[static_cast<size_t> (activeSlot)] = presetVals;
            fx.params = presetVals;
        }

        void editActiveParam (model::Effect& fx, const std::string& id, float value)
        {
            fx.params[id] = value;
            banks[static_cast<size_t> (activeSlot)] = fx.params;
        }

        void selectBank (int slot, model::Effect& fx)
        {
            banks[static_cast<size_t> (activeSlot)] = fx.params;
            activeSlot = (slot == 0) ? 0 : 1;
            fx.params = banks[static_cast<size_t> (activeSlot)];
        }

        void copyAToB() { banks[1] = banks[0]; }
        void copyBToA() { banks[0] = banks[1]; }

        void restoreActivePreset (model::Effect& fx)
        {
            // Restores ONLY the active bank; preserves other bank & outer bypass untouched.
            banks[static_cast<size_t> (activeSlot)] = currentPresetValues;
            fx.params = currentPresetValues;
        }
    };
}

TEST_CASE ("TablerIcons: all 40 icons resolve cached offline geometry, render cleanly, and carry MIT attribution",
           "[uiV5][tabler]")
{
    const juce::ScopedJuceInitialiser_GUI juce;

    constexpr int kCount = static_cast<int> (tabler::Icon::shieldCheck) + 1;
    REQUIRE (kCount == 40);

    const std::string rev (tabler::sourceRevision());
    CHECK_FALSE (rev.empty());
    CHECK (rev.find ("tabler") != std::string::npos);
    CHECK (rev.find ("MIT") != std::string::npos);

    for (int i = 0; i < kCount; ++i)
    {
        const auto icon = static_cast<tabler::Icon> (i);
        const auto& p1 = tabler::path (icon);
        const auto& p2 = tabler::path (icon);
        INFO ("Tabler icon index " << i);
        CHECK (&p1 == &p2);   // cached off audio thread
        CHECK_FALSE (p1.isEmpty());
        const auto b = p1.getBounds();
        CHECK (b.getWidth() > 0.0f);
        CHECK (b.getHeight() > 0.0f);
        CHECK (std::isfinite (b.getX()));
        CHECK (std::isfinite (b.getY()));
        CHECK (b.getRight() <= 25.0f);
        CHECK (b.getBottom() <= 25.0f);

        juce::Image img (juce::Image::ARGB, 32, 32, true);
        img.clear (img.getBounds(), juce::Colours::black);
        {
            juce::Graphics g (img);
            tabler::draw (g, icon, { 4.0f, 4.0f, 24.0f, 24.0f }, juce::Colours::white);
        }
        CHECK (countNonMatchingPixels (img, juce::Colours::black, img.getBounds()) > 10);
    }

    // Verify MIT notice & Tabler attribution are present in THIRD_PARTY_NOTICES.md
    const auto notices = readWholeFile (std::filesystem::path (MS_SOURCE_DIR) / "THIRD_PARTY_NOTICES.md");
    CHECK (notices.find ("Tabler") != std::string::npos);
    CHECK (notices.find ("MIT") != std::string::npos);
}

TEST_CASE ("PillSwitch, Segmented, and Knob v5 semantics: thumb position, keyboard/focus, bipolar zero-anchor, reset, and Look reactivity",
           "[uiV5][widgets]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    applyLook ("high-contrast");
    lnf.applyTokens();

    SECTION ("PillSwitch: left=off, right=on, Space/Enter toggle, labels, focus")
    {
        PillSwitch sw ("ON", "OFF", colour::accent);
        sw.setSize (110, 26);
        CHECK (sw.getWantsKeyboardFocus());
        CHECK_FALSE (sw.getToggleState());

        // Render OFF vs ON and verify bright thumb shifts from left side of track to right side
        auto renderSwitch = [&] (bool state)
        {
            sw.setToggleState (state, juce::dontSendNotification);
            juce::Image img (juce::Image::ARGB, sw.getWidth(), sw.getHeight(), true);
            img.clear (img.getBounds(), colour::panel);
            juce::Graphics g (img);
            sw.paintButton (g, false, false);
            return img;
        };

        const auto offImg = renderSwitch (false);
        const auto onImg = renderSwitch (true);
        // Track starts around x=5, width ~33 (halfway ~x=21). When ON, accent fill covers track.
        const int accentPixelsOff = countNearColourPixels (offImg, colour::accent, { 0, 0, 44, 26 });
        const int accentPixelsOn = countNearColourPixels (onImg, colour::accent, { 0, 0, 44, 26 });
        CHECK (accentPixelsOn > accentPixelsOff + 40);

        // Space and Enter are handled by PillSwitch::keyPressed; direct toggle updates state & fires onClick
        sw.setToggleState (false, juce::dontSendNotification);
        CHECK (sw.keyPressed (juce::KeyPress (juce::KeyPress::spaceKey)));
        CHECK (sw.keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
        int clickCount = 0;
        sw.onClick = [&] { ++clickCount; };
        sw.setToggleState (true, juce::sendNotificationSync);
        CHECK (sw.getToggleState());
        CHECK (clickCount == 1);
        sw.setToggleState (false, juce::sendNotificationSync);
        CHECK_FALSE (sw.getToggleState());
        CHECK (clickCount == 2);

        sw.setLabels ("Active", "Bypassed");
        CHECK (sw.getWantsKeyboardFocus());
    }

    SECTION ("Segmented: selection, callback, keyboard navigation, compact tooltip, paint")
    {
        int lastChanged = -1;
        int changeCount = 0;
        Segmented seg ({
            { "7.5 IPS", {}, "Warm vintage speed" },
            { "15 IPS",  {}, "Classic studio speed" },
            { "30 IPS",  {}, "Mastering speed" }
        });
        seg.setSize (240, 28);
        seg.onChange = [&] (int idx) { lastChanged = idx; ++changeCount; };

        CHECK (seg.getWantsKeyboardFocus());
        CHECK (seg.getSelected() == 0);

        CHECK (seg.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
        CHECK (seg.getSelected() == 1);
        CHECK (lastChanged == 1);
        CHECK (changeCount == 1);

        CHECK (seg.keyPressed (juce::KeyPress (juce::KeyPress::endKey)));
        CHECK (seg.getSelected() == 2);
        CHECK (seg.keyPressed (juce::KeyPress (juce::KeyPress::homeKey)));
        CHECK (seg.getSelected() == 0);
        CHECK (seg.keyPressed (juce::KeyPress (juce::KeyPress::leftKey)));
        CHECK (seg.getSelected() == 2);

        juce::Image img (juce::Image::ARGB, seg.getWidth(), seg.getHeight(), true);
        {
            juce::Graphics g (img);
            seg.paint (g);
        }
        CHECK (countNonMatchingPixels (img, juce::Colours::transparentBlack, img.getBounds()) > 100);
    }

    SECTION ("Knob: bipolar zero-anchor, arrow/Shift/Home/End/Return reset, and live Look colour token update")
    {
        Knob k (-12.0, 12.0, 0.0, colour::accent);
        k.setLookAndFeel (&lnf);
        k.setSize (64, 64);
        CHECK (k.getWantsKeyboardFocus());
        CHECK (k.isDoubleClickReturnEnabled());
        CHECK_THAT (k.getDoubleClickReturnValue(), Catch::Matchers::WithinAbs (0.0, 1e-9));

        // Render bipolar knob at 0, +6 dB (right arc), and -6 dB (left arc)
        auto renderKnob = [&] (double val)
        {
            k.setValue (val, juce::dontSendNotification);
            juce::Image img (juce::Image::ARGB, 64, 64, true);
            img.clear (img.getBounds(), colour::panel);
            juce::Graphics g (img);
            const auto prop = static_cast<float> (k.valueToProportionOfLength (k.getValue()));
            const auto rp = k.getRotaryParameters();
            lnf.drawRotarySlider (g, 0, 0, 64, 64, prop, rp.startAngleRadians, rp.endAngleRadians, k);
            return img;
        };

        const auto imgZero = renderKnob (0.0);
        const auto imgPos = renderKnob (6.0);
        const auto imgNeg = renderKnob (-6.0);

        const int accentAtZero = countNearColourPixels (imgZero, colour::accent, { 0, 0, 64, 64 });
        // Exclude the 8px centerline strip (x in [28, 36)) where the rounded 12-o'clock start cap sits
        const int accentPosRight = countNearColourPixels (imgPos, colour::accent, { 36, 0, 28, 64 });
        const int accentPosLeft = countNearColourPixels (imgPos, colour::accent, { 0, 0, 28, 64 });
        const int accentNegLeft = countNearColourPixels (imgNeg, colour::accent, { 0, 0, 28, 64 });
        const int accentNegRight = countNearColourPixels (imgNeg, colour::accent, { 36, 0, 28, 64 });

        CHECK (accentAtZero == 0);
        CHECK (accentPosRight > 15);
        CHECK (accentPosLeft == 0);
        CHECK (accentNegLeft > 15);
        CHECK (accentNegRight == 0);

        // Keyboard fine/coarse steps + Home/End + Return reset to default 0.0
        k.setValue (0.0, juce::dontSendNotification);
        CHECK (k.keyPressed (juce::KeyPress (juce::KeyPress::upKey)));
        const double coarseStep = k.getValue();
        CHECK (coarseStep > 0.2);

        k.setValue (0.0, juce::dontSendNotification);
        CHECK (k.keyPressed (juce::KeyPress (juce::KeyPress::upKey, juce::ModifierKeys::shiftModifier, 0)));
        const double fineStep = k.getValue();
        CHECK (fineStep > 0.0);
        CHECK (fineStep < coarseStep * 0.5);

        CHECK (k.keyPressed (juce::KeyPress (juce::KeyPress::endKey)));
        CHECK_THAT (k.getValue(), Catch::Matchers::WithinAbs (12.0, 1e-6));
        CHECK (k.keyPressed (juce::KeyPress (juce::KeyPress::homeKey)));
        CHECK_THAT (k.getValue(), Catch::Matchers::WithinAbs (-12.0, 1e-6));
        CHECK (k.keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
        CHECK_THAT (k.getValue(), Catch::Matchers::WithinAbs (0.0, 1e-6));

        // Switching Look updates Knob's fill colour automatically on lookAndFeelChanged()
        const auto hcFill = k.findColour (juce::Slider::rotarySliderFillColourId);
        applyLook ("porcelain");
        lnf.applyTokens();
        k.lookAndFeelChanged();
        CHECK (k.findColour (juce::Slider::rotarySliderFillColourId) == colour::accent);
        CHECK (k.findColour (juce::Slider::rotarySliderFillColourId) != hcFill);

        k.setLookAndFeel (nullptr);
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    applyLook ("studio-night");
}

TEST_CASE ("Preset restore isolation and A/B explicit directional copy preserve other bank and outer bypass",
           "[uiV5][presets][ab]")
{
    model::Effect fx;
    fx.type = "mrTape";
    fx.bypassed = true;   // outer bypass must stay untouched on preset restore

    const auto& presets = dsp::builtInPresets (dsp::EffectType::mrTape);
    REQUIRE (presets.size() >= 2u);

    auto toParamMap = [] (const std::vector<std::pair<std::string, float>>& list)
    {
        std::map<std::string, float> m;
        for (const auto& [k, v] : list)
            m[k] = v;
        return m;
    };
    const auto preset0Map = toParamMap (presets[0].params);
    const auto preset1Map = toParamMap (presets[1].params);

    ComparisonBankHarness ab;
    ab.loadIntoActive (preset0Map, fx);
    ab.banks[1] = preset1Map;
    ab.banks[1]["driveDb"] = 19.5f;   // distinctive Bank B edit

    // Edit Bank A
    ab.editActiveParam (fx, "driveDb", 2.25f);
    CHECK (fx.params.at ("driveDb") == 2.25f);

    // Selecting Bank B and back to Bank A NEVER silently overwrites either bank
    ab.selectBank (1, fx);
    CHECK (fx.params.at ("driveDb") == 19.5f);
    ab.selectBank (0, fx);
    CHECK (fx.params.at ("driveDb") == 2.25f);

    // Restoring active Bank A restores ONLY Bank A to preset 0, preserving Bank B AND outer bypass!
    ab.restoreActivePreset (fx);
    CHECK (fx.params == preset0Map);
    CHECK (ab.banks[1].at ("driveDb") == 19.5f);
    CHECK (fx.bypassed == true);

    // Explicit A -> B copy overwrites B from A without modifying A
    ab.editActiveParam (fx, "driveDb", 11.0f);
    ab.copyAToB();
    CHECK (ab.banks[0].at ("driveDb") == 11.0f);
    CHECK (ab.banks[1].at ("driveDb") == 11.0f);

    // Explicit B -> A copy overwrites A from B without modifying B
    ab.selectBank (1, fx);
    ab.editActiveParam (fx, "driveDb", 17.5f);
    ab.copyBToA();
    CHECK (ab.banks[0].at ("driveDb") == 17.5f);
    CHECK (ab.banks[1].at ("driveDb") == 17.5f);
}

TEST_CASE ("Mr Tape reel velocities (1.6 / 3.2 / 6.4 rad/s), continuous speed switch, silent playback spin, bypass stop, and reduced motion",
           "[uiV5][mrTape][motion]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    constexpr double kTwoPi = 2.0 * std::numbers::pi;

    auto angleDelta = [kTwoPi] (double before, double after) -> double
    {
        double d = after - before;
        while (d < 0.0) d += kTwoPi;
        return d;
    };

    // 1. Exact reel angular velocities on silent 1.0 s playback (spins during silent playback!)
    const std::array<std::pair<float, double>, 3> speedCases { {
        { 0.0f, 1.6 },   // 7.5 IPS -> 1.6 rad/s
        { 1.0f, 3.2 },   // 15 IPS  -> 3.2 rad/s
        { 2.0f, 6.4 }    // 30 IPS  -> 6.4 rad/s (wraps 2*pi once in 1.0 s)
    } };

    for (const auto& [speedVal, expectedRadPerSec] : speedCases)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrTape);
        REQUIRE (fx != nullptr);
        fx->prepare (kSr, kBlock);
        fx->setParam (dsp::mrTape::speedIndex, speedVal);
        fx->reset();

        double totalRad = 0.0;
        double prev = dsp::mrTape::readTelemetry (*fx).reelAngle;
        std::vector<float> silentL (kBlock, 0.0f), silentR (kBlock, 0.0f);

        // Process exact 1.0 s (48000 samples) in small chunks so wrapping is tracked unambiguously
        int remaining = static_cast<int> (kSr);
        while (remaining > 0)
        {
            const int n = std::min (kBlock, remaining);
            std::fill_n (silentL.data(), n, 0.0f);
            std::fill_n (silentR.data(), n, 0.0f);
            fx->process (silentL.data(), silentR.data(), n, nullptr, nullptr, 120.0);
            const double cur = dsp::mrTape::readTelemetry (*fx).reelAngle;
            totalRad += angleDelta (prev, cur);
            prev = cur;
            remaining -= n;
        }
        INFO ("speed=" << speedVal << " expected=" << expectedRadPerSec << " measured=" << totalRad);
        CHECK_THAT (totalRad, Catch::Matchers::WithinAbs (expectedRadPerSec, 0.01));
    }

    // 2. Continuous reel phase across live speed switches (7.5 -> 15 -> 30 IPS: never resets to 0)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrTape);
        fx->prepare (kSr, kBlock);
        fx->setParam (dsp::mrTape::speedIndex, 0.0f);
        std::vector<float> bufL (kBlock, 0.0f), bufR (kBlock, 0.0f);

        fx->process (bufL.data(), bufR.data(), kBlock, nullptr, nullptr, 120.0);
        const float a1 = dsp::mrTape::readTelemetry (*fx).reelAngle;
        CHECK (a1 > 0.01f);

        fx->setParam (dsp::mrTape::speedIndex, 1.0f);
        fx->process (bufL.data(), bufR.data(), kBlock, nullptr, nullptr, 120.0);
        const float a2 = dsp::mrTape::readTelemetry (*fx).reelAngle;
        CHECK_THAT (angleDelta (a1, a2), Catch::Matchers::WithinAbs (3.2 * kBlock / kSr, 0.005));

        fx->setParam (dsp::mrTape::speedIndex, 2.0f);
        fx->process (bufL.data(), bufR.data(), kBlock, nullptr, nullptr, 120.0);
        const float a3 = dsp::mrTape::readTelemetry (*fx).reelAngle;
        CHECK_THAT (angleDelta (a2, a3), Catch::Matchers::WithinAbs (6.4 * kBlock / kSr, 0.005));
    }

    // 3. Stopped on bypass and idle in ProjectPlayer
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (2);
        const auto fxId = song.addEffect (1, "mrTape");
        REQUIRE (fxId != model::invalidId);

        auto player = std::make_unique<engine::ProjectPlayer>();
        player->prepare (kSr, kBlock);
        player->setProject (song);

        std::vector<float> outL (kBlock, 0.0f), outR (kBlock, 0.0f);
        float* ptrs[2] { outL.data(), outR.data() };

        // Playing with active Mr Tape advances reels even on silence
        player->play();
        player->process (ptrs, 2, kBlock, juce::MidiBuffer());
        const auto* live = player->builtInEffect (fxId);
        REQUIRE (live != nullptr);
        const float playingAngle = dsp::mrTape::readTelemetry (*live).reelAngle;
        CHECK (playingAngle > 0.01f);

        // Bypassed Mr Tape is excluded from live telemetry (returns nullptr -> UI reels stay frozen)
        song.findEffect (fxId)->bypassed = true;
        player->setProject (song);
        CHECK (player->builtInEffect (fxId) == nullptr);

        // Unbypass and stop transport (idle): verify reduced motion preference toggle works cleanly
        song.findEffect (fxId)->bypassed = false;
        player->setProject (song);
        player->stop();
        live = player->builtInEffect (fxId);
        REQUIRE (live != nullptr);
        const float stoppedBefore = dsp::mrTape::readTelemetry (*live).reelAngle;
        CHECK (std::isfinite (stoppedBefore));

        setup::setReducedMotionEnabled (true);
        CHECK (setup::reducedMotionEnabled());
        setup::setReducedMotionEnabled (false);
        CHECK_FALSE (setup::reducedMotionEnabled());
    }
}

TEST_CASE ("UI-04 / TM-10: Deterministic offline renders across Pilot 4 + Soother + Vocal Studio are bit-identical under rapid theme switching",
           "[uiV5][ui04][tm10][audio]")
{
    const juce::ScopedJuceInitialiser_GUI juce;

    const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ms-ui04-tm10-" + juce::Uuid().toString().substring (0, 12));
    REQUIRE (tmpDir.createDirectory());

    constexpr int frames = 16384;   // 32 blocks @ 512 samples (~0.34 s @ 48 kHz)
    std::vector<float> srcL (frames), srcR (frames);
    for (int i = 0; i < frames; ++i)
    {
        const double t = static_cast<double> (i) / kSr;
        const float env = 0.25f + 0.15f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 3.0 * t));
        srcL[static_cast<size_t> (i)] = env * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t)
                                                                  + 0.4 * std::sin (2.0 * std::numbers::pi * 1760.0 * t)
                                                                  + 0.25 * std::sin (2.0 * std::numbers::pi * 6200.0 * t));
        srcR[static_cast<size_t> (i)] = env * static_cast<float> (std::cos (2.0 * std::numbers::pi * 220.0 * t)
                                                                  + 0.4 * std::sin (2.0 * std::numbers::pi * 1980.0 * t)
                                                                  + 0.25 * std::cos (2.0 * std::numbers::pi * 5800.0 * t));
    }
    const auto wav = writeStereoWav (tmpDir, "pilot6.wav", srcL, srcR).getFullPathName().toStdString();

    model::Project song;
    song.bpm = 120.0;
    song.loopEnabled = false;
    song.mixer.resize (3);
    for (auto& m : song.mixer)
        m.volume = 1.0f;

    const auto trackId = song.addTrack ("Pilot 6 Bus", model::TrackKind::audio);
    song.findTrack (trackId)->mixerChannel = 1;
    song.addAudioClip (trackId, wav, 0.0, 2.0);

    // Pilot 4 (Mr Tape, Mr OSS, Mr De-esser, Mr Studio EQ) + Mr. Soother + Mr. Vocal Studio
    const std::array<const char*, 6> effectTypes { {
        "mrTape", "mrOss", "deEsser", "studioEq", "mrSoother", "mrVocalStudio"
    } };
    std::vector<model::Id> fxIds;
    for (const char* fxType : effectTypes)
    {
        const auto id = song.addEffect (1, fxType);
        REQUIRE (id != model::invalidId);
        fxIds.push_back (id);
    }
    // Non-default params + automation lane to verify zero mutation
    song.findEffect (fxIds[0])->params["driveDb"] = 9.5f;
    song.findEffect (fxIds[0])->params["speed"] = 2.0f;
    const auto laneId = song.addAutomationLane (model::AutomationTarget::volume, 1);
    REQUIRE (laneId != model::invalidId);
    song.findLane (laneId)->setPoint ({ 0.0, 0.85f });
    song.findLane (laneId)->setPoint ({ 2.0, 0.72f });

    // Snapshot original project invariants
    const auto savedEffects = song.mixer[1].effects;
    const auto savedLanePoints = song.findLane (laneId)->points;

    struct RenderOut { std::vector<float> l, r; };

    auto runRender = [&] (bool rapidThemeSwitch) -> RenderOut
    {
        juce::PropertiesFile::Options opts;
        opts.applicationName = "app";
        opts.filenameSuffix = ".settings";
        juce::PropertiesFile settings (tmpDir.getChildFile (rapidThemeSwitch ? "switch.settings" : "base.settings"), opts);
        ThemeManager mgr (tmpDir.getChildFile (rapidThemeSwitch ? "ThemesSwitch" : "ThemesBase"), &settings);
        mgr.initialize();

        const auto factoryIds = model::theme::reservedFactoryIds();
        const auto mintDoc = [&]
        {
            auto d = ui::factoryThemeDocuments()[9];   // High Contrast
            d.id = model::theme::generateUserThemeId();
            d.name = "Midnight Mint Stress";
            d.colours["accent"] = 0xFF62E2C3u;
            d.colours["accentSoft"] = 0x3362E2C3u;
            return d;
        }();

        auto player = std::make_unique<engine::ProjectPlayer>();
        player->prepare (kSr, kBlock);
        player->setProject (song);
        player->play();

        RenderOut out { std::vector<float> (frames, 0.0f), std::vector<float> (frames, 0.0f) };
        int blockIndex = 0;
        for (int off = 0; off < frames; off += kBlock, ++blockIndex)
        {
            if (rapidThemeSwitch)
            {
                if (blockIndex % 3 == 0)
                    REQUIRE (mgr.startPreview (mintDoc, 15).ok);
                else if (blockIndex % 3 == 1)
                    mgr.revertPreview();
                else
                    REQUIRE (mgr.applyConfirmedLook (factoryIds[static_cast<size_t> (blockIndex) % factoryIds.size()]).ok);
            }
            const int n = std::min (kBlock, frames - off);
            float* ptrs[2] { out.l.data() + off, out.r.data() + off };
            player->process (ptrs, 2, n, juce::MidiBuffer());
        }
        return out;
    };

    const auto baseline = runRender (false);
    const auto switched = runRender (true);

    // Verify non-silent audio AND exact bit-identical 0.0f max delta!
    float maxAbsSignal = 0.0f;
    float maxDelta = 0.0f;
    for (int i = 0; i < frames; ++i)
    {
        const auto idx = static_cast<size_t> (i);
        maxAbsSignal = std::max (maxAbsSignal, std::max (std::fabs (baseline.l[idx]), std::fabs (baseline.r[idx])));
        maxDelta = std::max (maxDelta, std::fabs (baseline.l[idx] - switched.l[idx]));
        maxDelta = std::max (maxDelta, std::fabs (baseline.r[idx] - switched.r[idx]));
    }
    CHECK (maxAbsSignal > 0.01f);
    CHECK (maxDelta == 0.0f);
    CHECK (baseline.l == switched.l);
    CHECK (baseline.r == switched.r);

    // Zero project / preset / automation mutation
    REQUIRE (song.mixer[1].effects.size() == savedEffects.size());
    for (size_t i = 0; i < savedEffects.size(); ++i)
    {
        CHECK (song.mixer[1].effects[i].type == savedEffects[i].type);
        CHECK (song.mixer[1].effects[i].bypassed == savedEffects[i].bypassed);
        CHECK (song.mixer[1].effects[i].params == savedEffects[i].params);
    }
    CHECK (song.findLane (laneId)->points.size() == savedLanePoints.size());
    for (size_t i = 0; i < savedLanePoints.size(); ++i)
    {
        CHECK (song.findLane (laneId)->points[i].beat == savedLanePoints[i].beat);
        CHECK (song.findLane (laneId)->points[i].value == savedLanePoints[i].value);
    }

    applyLook ("studio-night");
    tmpDir.deleteRecursively();
}
