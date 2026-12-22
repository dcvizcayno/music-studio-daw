#include "LiveSoundRig.h"

#include <views/EffectEditor.h>
#include <views/FrequencyView.h>
#include <views/MrAmpView.h>
#include <views/MrBossView.h>
#include <views/MrLimiterView.h>
#include <views/MrMultiCompView.h>
#include <views/MrPoorManTecView.h>
#include <views/MrReverbView.h>
#include <views/MrSolidEqView.h>
#include <views/MrToneShaperView.h>
#include <views/StudioEqView.h>

#include <numbers>

using namespace ms;
using namespace ms::app;
using ms::app::test::LiveSoundRig;
using ms::app::test::Window;

// ADR-0208. These play a song through the engine and look at what the editor shows. The editors' own
// tests hand them data, which is how several displays passed while nothing in the app ever fed them.

namespace
{
    float tone (double t, int side)
    {
        // Out of phase between the sides: a mono sum would show nothing at all.
        return (side == 0 ? 0.25f : -0.25f) * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1000.0 * t));
    }

    /** The 1 kHz tone stands clear of an empty part of the spectrum. */
    void checkTone (const ui::LiveSpectrum& s)
    {
        CHECK (s.isVisible());
        CHECK (s.levelAt (1000.0) > -30.0f);
        CHECK (s.levelAt (1000.0) < 0.0f);
        CHECK (s.levelAt (60.0) < s.levelAt (1000.0) - 30.0f);
    }
}

TEST_CASE ("Live displays: the spectrum follows the song and empties when it stops", "[ui][live]")
{
    LiveSoundRig rig (tone);

    const auto follow = [&] (juce::Component& view, const ui::LiveSpectrum& spectrum)
    {
        view.setSize (960, 508);
        rig.run (0.2);
        CHECK_FALSE (spectrum.isVisible());
        const auto still = view.createComponentSnapshot (view.getLocalBounds());
        rig.play();
        rig.run (0.7);
        checkTone (spectrum);
        CHECK (rig.studio.isPlaying());
        const auto moving = view.createComponentSnapshot (view.getLocalBounds());
        int changed = 0;
        for (int y = 0; y < still.getHeight(); y += 2)
            for (int x = 0; x < still.getWidth(); x += 2)
                changed += still.getPixelAt (x, y) != moving.getPixelAt (x, y) ? 1 : 0;
        CHECK (changed > 200);
        rig.stop();
        rig.run (2.6);
        CHECK_FALSE (spectrum.isVisible());
    };

    SECTION ("Mr PoorMan Tec")
    {
        MrPoorManTecView v (rig.studio, rig.add ("mrPoorManTec"));
        follow (v, v.liveSpectrum());
    }
    SECTION ("Mr Tone Shaper")
    {
        MrToneShaperView v (rig.studio, rig.add ("mrToneShaper"));
        follow (v, v.liveSpectrum());
    }
    SECTION ("Mr MultiComp")
    {
        MrMultiCompView v (rig.studio, rig.add ("mrMultiComp"));
        follow (v, v.liveSpectrum());
    }
    SECTION ("Mr Low-pass Filter")
    {
        EffectEditor v (rig.studio, rig.add ("filter", { { "cutoff", 8000.0f } }));
        REQUIRE (v.filterLiveSpectrum() != nullptr);
        follow (v, *v.filterLiveSpectrum());
    }
    SECTION ("Mr Limiter")
    {
        MrLimiterView v (rig.studio, rig.add ("limiter"));
        v.setViewMode (MrLimiterView::ViewMode::spectrum);
        follow (v, v.liveOutputSpectrum());
    }
}

TEST_CASE ("Live displays: a bypassed effect shows no spectrum", "[ui][live]")
{
    LiveSoundRig rig (tone);
    const auto id = rig.add ("mrPoorManTec");
    MrPoorManTecView v (rig.studio, id);
    rig.play();
    rig.run (0.5);
    checkTone (v.liveSpectrum());
    rig.studio.project().findEffect (id)->bypassed = true;
    rig.studio.changed();
    rig.run (2.6);
    CHECK_FALSE (v.liveSpectrum().isVisible());
}

TEST_CASE ("Live displays: Mr Limiter compares in and out, and its history moves when it limits", "[ui][live]")
{
    LiveSoundRig rig (tone);
    MrLimiterView v (rig.studio, rig.add ("limiter", { { "gain", 18.0f }, { "ceiling", -6.0f } }));
    v.setViewMode (MrLimiterView::ViewMode::spectrum);
    rig.play();
    rig.run (0.7);
    checkTone (v.liveInputSpectrum());
    checkTone (v.liveOutputSpectrum());
    CHECK (v.liveOutputSpectrum().levelAt (1000.0) > v.liveInputSpectrum().levelAt (1000.0) + 3.0f);
    CHECK (v.observedWindowMaxReductionDb() < -3.0f);

    // The first live reading used to switch the live readings off: one dot, and a frozen meter.
    CHECK (rig.runUntil ([&] { return v.historySampleCount() > 5; }, 5.0));
    const int soFar = v.historySampleCount();
    CHECK (rig.runUntil ([&] { return v.historySampleCount() > soFar + 5; }, 5.0));
    rig.stop();
    rig.run (1.5, 125);   // about 8 ticks a second: the meter falls by time, not by tick
    CHECK (v.currentSmoothedReductionDb() > -0.5f);
}

TEST_CASE ("Live displays: Mr Transient Shaper leaves its model for the song", "[ui][live]")
{
    LiveSoundRig rig ([] (double t, int)
    {
        const auto since = std::fmod (t, 0.25);
        return 0.5f * static_cast<float> (std::exp (-since * 30.0) * std::sin (2.0 * std::numbers::pi * 180.0 * since));
    });
    EffectEditor v (rig.studio, rig.add ("transientShaper", { { "attack", 0.8f } }));
    rig.run (0.2);
    CHECK (v.transientIsModelMode());
    rig.play();
    rig.run (0.6);
    CHECK (v.transientDisplaySource() == EffectEditor::TransientDisplaySource::measured);

    rig.stop();   // the last window stays to be looked at
    rig.run (0.3);
    CHECK (v.transientDisplaySource() == EffectEditor::TransientDisplaySource::measured);
}

TEST_CASE ("Live displays: Amp, Boss, Saturator and Pitch Shifter get the engine's sound", "[ui][live]")
{
    LiveSoundRig rig (tone);
    SECTION ("Mr Amp")
    {
        MrAmpView v (rig.studio, rig.add ("mrAmp"));
        Window window (v);
        rig.run (0.2);   // stopped: the engine still runs (a guitar can be played), but it is silent
        CHECK (v.displayedSpectrumDbAtHz (1000.0) < -80.0f);
        rig.play();
        rig.run (0.8);
        CHECK (v.hasLiveInsertTap());
        CHECK (v.displayedSpectrumDbAtHz (1000.0) > -70.0f);
    }
    SECTION ("Mr Boss")
    {
        MrBossView v (rig.studio, rig.add ("mrBoss"));
        v.setSize (MrBossView::baseWidth, MrBossView::baseHeight);
        Window window (v);
        REQUIRE (window.show());
        rig.play();
        rig.run (0.5);
        CHECK (v.isTimerRunningForTest());
        CHECK (v.hasInsertSpectrum());
        CHECK (v.displayedInputPeakLinear() > 0.05f);
    }
    SECTION ("Mr Saturator")
    {
        EffectEditor v (rig.studio, rig.add ("saturator"));
        Window window (v);
        rig.play();
        rig.run (0.5);
        CHECK (v.saturatorHasTelemetry());
        CHECK (v.saturatorMetersVisible());
    }
    SECTION ("Mr Pitch Shifter")
    {
        EffectEditor v (rig.studio, rig.add ("pitchShift", { { "semitones", 5.0f } }));
        Window window (v);
        rig.play();
        rig.run (0.5);
        CHECK (v.pitchShiftHasTelemetry());
        rig.stop();
        rig.run (0.6);
        CHECK_FALSE (v.pitchShiftHasTelemetry());
    }
}

TEST_CASE ("Live displays: playing, opening and coming back restart the picture", "[ui][live]")
{
    LiveSoundRig rig (tone);

    SECTION ("Studio EQ opened while stopped wakes on play")
    {
        StudioEqView v (rig.studio, rig.add ("studioEq"));
        Window window (v);
        REQUIRE (window.show());
        rig.run (0.2);
        CHECK_FALSE (v.isTimerRunningForTest());
        rig.play();
        CHECK (v.isTimerRunningForTest());
    }
    SECTION ("Mr Reverb runs from the moment its window opens")
    {
        MrReverbView v (rig.studio, rig.add ("reverb"));
        Window window (v);
        REQUIRE (window.show());
        CHECK (v.isEditorTimerRunning());
        window.holder.setVisible (false);
        CHECK_FALSE (v.isEditorTimerRunning());
        window.holder.setVisible (true);
        CHECK (v.isEditorTimerRunning());
    }
    SECTION ("Frequency takes its channel again after the mixer was left, and after Mr Solid EQ lets go")
    {
        FrequencyView v (rig.studio);
        v.currentChannel = [&] { return rig.channel; };
        v.setSize (900, 500);
        Window window (v);
        REQUIRE (window.show());
        rig.play();
        rig.run (0.2);
        CHECK (rig.studio.player().spectrumChannelInUse() == rig.channel);

        window.holder.setVisible (false);
        rig.run (0.2);
        CHECK (rig.studio.player().spectrumChannelInUse() == -1);
        window.holder.setVisible (true);
        rig.run (0.2);
        CHECK (rig.studio.player().spectrumChannelInUse() == rig.channel);

        rig.studio.player().setSpectrumChannel (-1);   // what Mr Solid EQ does when it closes
        rig.run (0.2);
        CHECK (rig.studio.player().spectrumChannelInUse() == rig.channel);
    }
}

TEST_CASE ("Live displays: watching an effect does not change its sound", "[ui][live]")
{
    LiveSoundRig rig (tone);
    const auto id = rig.add ("saturator", { { "drive", 9.0f } });
    const auto render = [&] (bool watched)
    {
        auto& player = rig.studio.player();
        player.stop();
        player.prepare (LiveSoundRig::rate, LiveSoundRig::block);
        player.setProject (rig.studio.project());
        player.setPlayheadBeat (0.0);
        player.play();
        std::vector<float> all;
        juce::AudioBuffer<float> out (2, LiveSoundRig::block);
        const juce::MidiBuffer midi;
        for (int i = 0; i < 60; ++i)
        {
            if (watched)
                (void) player.builtInEffect (id)->insertTap().readLatest (64, nullptr, nullptr, nullptr, nullptr);
            out.clear();
            player.process (out.getArrayOfWritePointers(), 2, LiveSoundRig::block, midi);
            all.insert (all.end(), out.getReadPointer (0), out.getReadPointer (0) + LiveSoundRig::block);
        }
        return all;
    };
    const auto plain = render (false);
    CHECK (std::any_of (plain.begin(), plain.end(), [] (float v) { return std::abs (v) > 0.05f; }));
    const auto watched = render (true);
    CHECK (std::equal (plain.begin(), plain.end(), watched.begin(), watched.end()));
}
