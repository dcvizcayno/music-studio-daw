#include "LiveSoundRig.h"

#include <views/EffectEditor.h>
#include <views/FrequencyView.h>
#include <views/MrAmpView.h>
#include <views/MrBossView.h>
#include <views/MrDoublerView.h>
#include <views/MrEchoDelayView.h>
#include <views/MrFlangerView.h>
#include <views/MrGlueView.h>
#include <views/MrLimiterView.h>
#include <views/MrMultiCompView.h>
#include <views/MrPoorManTecView.h>
#include <views/MrReverbView.h>
#include <views/MrSolidEqView.h>
#include <views/MrTapeView.h>
#include <views/MrToneShaperView.h>
#include <views/MrTremoloView.h>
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

TEST_CASE ("Studio EQ: sound after silence draws the spectrum instead of crashing", "[ui][live][studioEq]")
{
    // The display read its hold times before they existed whenever the first thing it heard was silence,
    // such as a song's quiet start or a gap in the track. That closed the app.
    LiveSoundRig rig ([] (double t, int side) { return t < 1.0 ? 0.0f : tone (t, side) * (side == 0 ? 1.0f : -0.5f); });
    const auto id = rig.add ("studioEq");
    StudioEqView v (rig.studio, id);
    Window window (v);
    REQUIRE (window.show());

    SECTION ("a song that starts with silence")
    {
        rig.play();
        rig.run (0.6);
        CHECK (v.hotSpots().empty());
        CHECK (rig.runUntil ([&] { return ! v.hotSpots().empty(); }, 3.0));
        CHECK (v.hotSpots().front().hz > 900.0);
        CHECK (v.hotSpots().front().hz < 1100.0);
    }
    SECTION ("a preset picked during the silence")
    {
        rig.play();
        rig.run (0.3);
        REQUIRE (v.applyFactoryPresetById ("track-acoustic-guitar-band-strum-complete"));
        CHECK (rig.runUntil ([&] { return ! v.hotSpots().empty(); }, 3.0));
    }
    SECTION ("Watch turned off and on again after playing")
    {
        rig.play();
        CHECK (rig.runUntil ([&] { return ! v.hotSpots().empty(); }, 3.0));
        rig.stop();
        CHECK (rig.runUntil ([&] { return ! v.isTimerRunningForTest(); }, 6.0));
        v.setWatching (false);
        v.setWatching (true);
        rig.play();
        CHECK (rig.runUntil ([&] { return ! v.hotSpots().empty(); }, 3.0));
    }
}

TEST_CASE ("Studio EQ: every built-in preset can be heard, picked and drawn while the song plays", "[ui][live][studioEq]")
{
    LiveSoundRig rig (tone);
    StudioEqView v (rig.studio, rig.add ("studioEq"));
    Window window (v);
    REQUIRE (window.show());
    rig.play();
    rig.run (0.1);

    v.openOverlay (StudioEqView::OverlayKind::presetBrowser);
    const auto count = v.presetBrowserShownCount();
    REQUIRE (count >= 152);
    for (int i = 0; i < count; ++i)
    {
        INFO ("preset " << i);
        v.openOverlay (StudioEqView::OverlayKind::presetBrowser);
        v.presetBrowserHoverPreview (i);
        rig.run (0.004, 1);
        if (i % 12 == 0)
            CHECK (v.createComponentSnapshot (v.getLocalBounds()).isValid());
        REQUIRE (v.presetBrowserCommit (i));
        CHECK (v.currentOverlay() == StudioEqView::OverlayKind::none);
        rig.run (0.012, 1);
        CHECK (v.createComponentSnapshot (v.getLocalBounds()).isValid());
    }
}

TEST_CASE ("Studio EQ: closing a panel is safe after the control that had the focus is gone", "[ui][live][studioEq]")
{
    LiveSoundRig rig (tone);
    StudioEqView v (rig.studio, rig.add ("studioEq"));
    Window window (v);
    window.focused = true;
    REQUIRE (window.show());

    auto field = std::make_unique<juce::TextEditor>();
    window.holder.addAndMakeVisible (*field);
    field->grabKeyboardFocus();
    REQUIRE (juce::Component::getCurrentlyFocusedComponent() == field.get());
    v.openOverlay (StudioEqView::OverlayKind::presetBrowser);
    field.reset();
    REQUIRE (v.presetBrowserCommit (0));
    CHECK (v.currentOverlay() == StudioEqView::OverlayKind::none);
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

// ADR-0209. The echoes, reverbs, sweeps and meters that drew only their settings.

namespace
{
    /** Pixels that differ inside `area`, looking at every second one. */
    int changedPixels (const juce::Image& a, const juce::Image& b, juce::Rectangle<int> area)
    {
        int n = 0;
        for (int y = area.getY(); y < area.getBottom(); y += 2)
            for (int x = area.getX(); x < area.getRight(); x += 2)
                n += a.getPixelAt (x, y) != b.getPixelAt (x, y) ? 1 : 0;
        return n;
    }

    /** A short hit every half second, silence between. */
    float hits (double t, int side)
    {
        const auto since = std::fmod (t, 0.5);
        return (side == 0 ? 0.6f : 0.3f) * static_cast<float> (std::exp (-since * 40.0) * std::sin (2.0 * std::numbers::pi * 220.0 * since));
    }
}

TEST_CASE ("Live displays: graphs that drew only settings now move with the song", "[ui][live]")
{
    LiveSoundRig rig (hits);

    // While the song plays the graph itself must change, not just a meter beside it.
    const auto moves = [&] (juce::Component& view, juce::Rectangle<int> graph)
    {
        view.setSize (960, dynamic_cast<MrReverbView*> (&view) != nullptr ? 654 : 508);
        Window window (view);
        REQUIRE (window.show());
        rig.run (0.4);   // meters appear with the engine, before play
        const auto still = view.createComponentSnapshot (view.getLocalBounds());
        rig.play();
        CHECK (rig.runUntil ([&] { return changedPixels (still, view.createComponentSnapshot (view.getLocalBounds()), graph) > 60; }, 3.0));
    };

    SECTION ("Mr Delay, repeats")      { EffectEditor v (rig.studio, rig.add ("delay"));        moves (v, { 66, 124, 452, 106 }); }
    SECTION ("Mr Delay, tone")         { EffectEditor v (rig.studio, rig.add ("delay"));        moves (v, { 600, 132, 316, 98 }); }
    SECTION ("Mr Echo Delay")          { MrEchoDelayView v (rig.studio, rig.add ("echoDelay")); moves (v, { 471, 170, 440, 84 }); }
    SECTION ("Mr Space Reverb")        { EffectEditor v (rig.studio, rig.add ("spaceReverb"));  moves (v, { 162, 140, 440, 90 }); }
    SECTION ("Mr Space Reverb, reflections")
    {
        EffectEditor v (rig.studio, rig.add ("spaceReverb"));
        v.setSpaceReverbViewMode (1);
        moves (v, { 162, 140, 440, 90 });
    }
    SECTION ("Mr Reverb")              { MrReverbView v (rig.studio, rig.add ("reverb"));       moves (v, { 60, 150, 640, 120 }); }
    SECTION ("Mr Soft Clipper")        { EffectEditor v (rig.studio, rig.add ("softClipper"));  moves (v, { 30, 150, 600, 160 }); }
    SECTION ("Mr Glue, detector")      { MrGlueView v (rig.studio, rig.add ("mrGlue"));         moves (v, { 44, 160, 150, 84 }); }
    SECTION ("Mr Doubler, wet filter") { MrDoublerView v (rig.studio, rig.add ("mrDoubler"));   moves (v, { 685, 135, 150, 90 }); }
    SECTION ("Mr Tape, tone")          { MrTapeView v (rig.studio, rig.add ("mrTape"));         moves (v, { 196, 132, 130, 42 }); }
}

TEST_CASE ("Live displays: levels follow the song, fall when it stops, and rest when bypassed", "[ui][live]")
{
    LiveSoundRig rig (tone);
    const auto id = rig.add ("delay");
    EffectEditor v (rig.studio, id);
    const auto* levels = v.liveLevelsShown();
    REQUIRE (levels != nullptr);
    CHECK_FALSE (levels->hasBeenLive());
    rig.play();
    rig.run (0.7);
    CHECK (std::abs (levels->inputPeak (0) - 0.25f) < 0.03f);
    CHECK (levels->outputPeak (0) > 0.1f);
    CHECK (std::abs (levels->inputAgo (0.2, 1) - 0.25f) < 0.03f);
    CHECK (levels->inputAgo (20.0, 0) == 0.0f);
    REQUIRE (v.delayLiveSpectrum() != nullptr);
    checkTone (*v.delayLiveSpectrum());

    SECTION ("stopped")  { rig.stop(); }
    SECTION ("bypassed") { rig.studio.project().findEffect (id)->bypassed = true; rig.studio.changed(); }
    rig.run (2.6);
    CHECK (levels->inputPeak (0) == 0.0f);
    CHECK (levels->inputAgo (0.5, 0) == 0.0f);
    // What was heard has moved on, not vanished. Its exact age depends on how busy the computer is: the
    // 0.7 s of sound must be somewhere past the silence just checked, not at one fixed moment.
    float loudest = 0.0f;
    for (double ago = 0.5; ago < 10.0; ago += 0.05)
        loudest = std::max (loudest, levels->inputAgo (ago, 0));
    CHECK (loudest > 0.1f);
    CHECK (levels->hasBeenLive());
}

TEST_CASE ("Live displays: the trail meets every repeat at the repeat's own level", "[ui][live]")
{
    for (const bool pingPong : { false, true })
        for (const auto& tap : EffectEditor::computeDelayRepeats (375.0, 0.5, 0.4, pingPong, false, 2400.0))
            if (tap.index > 0)
                for (int side = 0; side < 2; ++side)
                {
                    const bool here = tap.side == 0 || (tap.side < 0) == (side == 0);
                    const auto gain = EffectEditor::delayTrailGain (tap.timeMs, 375.0, 0.5, 0.4, pingPong, false, side);
                    CHECK (std::abs (gain - (here ? tap.gain : 0.0)) < 1.0e-6);
                }
    CHECK (EffectEditor::delayTrailGain (500.0, 375.0, 0.0, 0.4, false, false, 0) == 0.0);   // no feedback: one repeat
    CHECK (EffectEditor::delayTrailGain (100.0, 375.0, 0.5, 0.4, false, true, 0) == 0.0);    // bypassed

    MrEchoDelayView::TimingSnapshot timing;
    timing.leftMs = 250.0;
    timing.rightMs = 400.0;
    timing.feedback = 0.5f;
    for (const auto mode : { dsp::echo::Mode::stereo, dsp::echo::Mode::pingPong, dsp::echo::Mode::doubler })
    {
        timing.mode = mode;
        const auto plan = MrEchoDelayView::computeRepeatPlan (timing);
        for (const auto& ev : plan)
            CHECK (std::abs (MrEchoDelayView::trailGain (plan, timing, ev.timeMs, ev.channel) - ev.gain) < 1.0e-6);
    }
}

TEST_CASE ("Live displays: Chorus and Phaser show the engine's own sweep", "[ui][live]")
{
    LiveSoundRig rig (tone);
    SECTION ("Mr Chorus")
    {
        const auto id = rig.add ("chorus");
        EffectEditor v (rig.studio, id);
        Window window (v);
        REQUIRE (window.show());
        rig.play();
        rig.run (0.4);
        REQUIRE (v.chorusLiveSweep().has_value());
        const auto first = *v.chorusLiveSweep();
        CHECK (rig.runUntil ([&] { return v.chorusLiveSweep().has_value() && std::abs (*v.chorusLiveSweep() - first) > 0.02; }, 3.0));
        CHECK (v.chorusHasInsertTelemetry());

        rig.studio.project().findEffect (id)->bypassed = true;
        rig.studio.changed();
        rig.run (0.8);
        CHECK_FALSE (v.chorusLiveSweep().has_value());
    }
    SECTION ("Mr Phaser")
    {
        EffectEditor v (rig.studio, rig.add ("phaser"));
        Window window (v);
        REQUIRE (window.show());
        CHECK_FALSE (v.phaserHasLivePhaseTelemetry());
        rig.play();
        CHECK (rig.runUntil ([&] { return v.phaserHasLivePhaseTelemetry() && v.phaserHasInsertTelemetry(); }, 3.0));
    }
}

TEST_CASE ("Live displays: Tape, Flanger, Tremolo and Doubler meters are fed", "[ui][live]")
{
    LiveSoundRig rig (tone);
    rig.play();
    SECTION ("Mr Tape")
    {
        MrTapeView v (rig.studio, rig.add ("mrTape"));
        Window window (v);
        REQUIRE (window.show());
        rig.run (1.0);
        CHECK (v.currentInsertMeterTelemetry().available);
        CHECK (v.currentInsertMeterTelemetry().inVuL > 0.5f);
        CHECK (v.currentInsertMeterTelemetry().outVuR > 0.1f);
        rig.stop();
        rig.run (2.0);
        CHECK (v.currentInsertMeterTelemetry().inVuL < 0.05f);
    }
    SECTION ("Mr Flanger")
    {
        MrFlangerView v (rig.studio, rig.add ("mrFlanger"));
        Window window (v);
        REQUIRE (window.show());
        rig.run (0.7);
        CHECK (v.currentInsertTelemetry().hasPeaks);
        CHECK (v.currentInsertTelemetry().inPeakL > 0.2f);
    }
    SECTION ("Mr Tremolo")
    {
        MrTremoloView v (rig.studio, rig.add ("mrTremolo"));
        Window window (v);
        REQUIRE (window.show());
        rig.run (0.7);
        CHECK (v.hasInsertPeakTelemetry());
    }
    SECTION ("Mr Doubler")
    {
        MrDoublerView v (rig.studio, rig.add ("mrDoubler"));
        Window window (v);
        REQUIRE (window.show());
        rig.run (0.7);
        CHECK (v.hasInsertTelemetry());
        CHECK (v.liveDoublesSpectrum().isVisible());
    }
}

TEST_CASE ("Live displays: Mr Glue shows what its detector hears", "[ui][live]")
{
    LiveSoundRig rig (tone);
    MrGlueView v (rig.studio, rig.add ("mrGlue"));
    Window window (v);
    REQUIRE (window.show());
    rig.play();
    rig.run (0.7);
    checkTone (v.liveDetectorSpectrum());
}
