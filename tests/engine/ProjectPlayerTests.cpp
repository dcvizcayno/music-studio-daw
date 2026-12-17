#include <ms/dsp/MrAmp.h>
#include <ms/dsp/MrMuComp.h>
#include <ms/dsp/MrDiodeCrush.h>
#include <ms/dsp/MrCompero.h>
#include <ms/dsp/MrOss.h>
#include <ms/dsp/MrBritie.h>
#include <ms/dsp/MrMachinist.h>
#include <ms/dsp/MrBoss.h>
#include <ms/dsp/MrFabPi.h>
#include <ms/dsp/MrSoother.h>
#include <ms/dsp/MrVocalStudio.h>
#include <ms/engine/ProjectPlayer.h>
#include <ms/model/AutomationClips.h>
#include <ms/model/Routing.h>
#include <ms/model/Scales.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstring>
#include <vector>

using namespace ms;
using Catch::Approx;

namespace
{
    constexpr double sr = 48000.0;
    constexpr int block = 256;

    struct Render
    {
        std::vector<float> left, right;
        float peak() const
        {
            float p = 0.0f;
            for (size_t i = 0; i < left.size(); ++i)
                p = std::max ({ p, std::fabs (left[i]), std::fabs (right[i]) });
            return p;
        }
        bool finite() const
        {
            for (size_t i = 0; i < left.size(); ++i)
                if (! std::isfinite (left[i]) || ! std::isfinite (right[i]))
                    return false;
            return true;
        }
    };

    Render render (engine::ProjectPlayer& player, int numBlocks, int blockLength = block)
    {
        Render r;
        r.left.resize (static_cast<size_t> (numBlocks * blockLength));
        r.right.resize (r.left.size());
        const juce::MidiBuffer none;
        for (int b = 0; b < numBlocks; ++b)
        {
            float* outs[2] { r.left.data() + b * blockLength, r.right.data() + b * blockLength };
            player.process (outs, 2, blockLength, none);
        }
        return r;
    }
}

TEST_CASE ("ProjectPlayer is silent when stopped and plays the demo song", "[player]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto project = model::Project::createDemo();
    player.setProject (project);

    CHECK (render (player, 20).peak() == 0.0f);

    player.play();
    const auto r = render (player, static_cast<int> (sr * 2.0 / block));  // two seconds
    CHECK (r.finite());
    CHECK (r.peak() > 0.05f);
    CHECK (r.peak() < 4.0f);

    // Two seconds at 92 bpm is about 3.07 beats.
    CHECK_THAT (player.playheadBeat(), Catch::Matchers::WithinAbs (2.0 * 92.0 / 60.0, 0.02));

    // Drum channel meters registered signal.
    const auto kickChannel = project.instruments.front().mixerChannel;
    const auto meter = player.takeChannelPeak (kickChannel);
    CHECK (meter.left > 0.0f);
    CHECK (player.takeChannelPeak (0).left > 0.0f);
}

TEST_CASE ("The audio logger keeps what the master played, before or after its fader", "[player][audiolog]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto project = model::Project::createDemo();
    project.mixer[0].volume = 0.5f;   // the master fader changes what reaches the output
    player.setProject (project);

    // Off until it has memory.
    player.play();
    (void) render (player, 8);
    CHECK (player.audioLog().held() == 0);

    player.audioLog().setCapacity (static_cast<std::int64_t> (block) * 16);
    const auto out = render (player, 8);
    REQUIRE (player.audioLog().held() == block * 8);
    std::vector<float> l, r;
    player.audioLog().copyLast (block * 8, l, r);
    // After the effects and fader (the default): exactly what went out.
    CHECK (l == out.left);
    CHECK (r == out.right);

    player.audioLog().clear();
    player.setAudioLogBeforeEffects (true);
    const auto out2 = render (player, 8);
    player.audioLog().copyLast (block * 8, l, r);
    REQUIRE (l.size() == out2.left.size());
    float logged = 0.0f, played = 0.0f;
    for (size_t i = 0; i < l.size(); ++i)
    {
        logged = std::max (logged, std::fabs (l[i]));
        played = std::max (played, std::fabs (out2.left[i]));
    }
    REQUIRE (played > 0.0f);
    CHECK (logged > played * 1.05f);   // before the fader turned it down
}

TEST_CASE ("Automation clips drive the mixer while they play", "[player][autoclips]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto project = model::Project::createDemo();
    model::AutomationLane master;
    master.target = model::AutomationTarget::volume;
    master.channel = 0;
    const auto curve = model::autoclips::create (project, master, "Silence", 16.0, { { 0.0, 0.0f, 0.0f } });
    const auto track = model::autoclips::trackNamed (project, "Automation");
    const auto clip = model::autoclips::place (project, track, curve, 0.0);
    player.setProject (project);

    player.play();
    CHECK (render (player, static_cast<int> (sr / block)).peak() == 0.0f);   // the master is held at 0

    project.findClip (clip)->muted = true;
    player.setProject (project);
    player.setPlayheadBeat (0.0);
    CHECK (render (player, static_cast<int> (sr / block)).peak() > 0.05f);
}

TEST_CASE ("ProjectPlayer wraps at the loop end", "[player]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto project = model::Project::createDemo();
    project.loopStartBeat = 0.0;
    project.loopEndBeat = 1.0;  // one beat loop
    player.setProject (project);
    player.play();

    // 1.5 beats of audio
    const auto samples = static_cast<int> (1.5 * 60.0 / 92.0 * sr);
    render (player, samples / block + 1);
    CHECK (player.playheadBeat() < 1.0);
    CHECK (player.playheadBeat() > 0.4);
}

TEST_CASE ("ProjectPlayer mutes, solos and stops cleanly", "[player]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto project = model::Project::createDemo();
    project.mixer[0].muted = true;
    player.setProject (project);
    player.play();
    CHECK (render (player, 200).peak() == 0.0f);

    project.mixer[0].muted = false;
    player.setProject (project);
    render (player, 4);  // gain ramps up
    CHECK (render (player, 200).peak() > 0.0f);

    // Soloing an empty channel silences the rest.
    for (auto& ch : project.mixer)
        ch.solo = false;
    project.mixer.back().solo = true;  // the Keys channel: silent in the first bars
    project.loopEnabled = false;
    player.setProject (project);
    player.setPlayheadBeat (0.0);
    render (player, 4);
    const auto soloRender = render (player, 100);
    CHECK (soloRender.finite());

    player.stop();
    render (player, static_cast<int> (sr / block) * 4);  // release and reverb-bus tails
    CHECK (render (player, 20).peak() < 1.0e-3f);
    player.collectGarbage();
}

TEST_CASE ("ProjectPlayer handles device blocks larger than prepared", "[player]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, 128);
    player.setProject (model::Project::createDemo());
    player.play();
    const auto r = render (player, 50, 1000);
    CHECK (r.finite());
    CHECK (r.peak() > 0.0f);
}

TEST_CASE ("Preview notes sound while stopped", "[player]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    const auto project = model::Project::createDemo();
    player.setProject (project);

    const auto keys = project.instruments.back().id;
    player.previewNote (keys, 60, 0.9f, true);
    CHECK (render (player, 40).peak() > 0.01f);
    player.previewNote (keys, 60, 0.0f, false);
}

TEST_CASE ("The metronome clicks on beats", "[player]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    model::Project empty;  // no content: anything audible is the click
    player.setProject (empty);
    player.setMetronome (true);
    player.play();
    CHECK (render (player, 20).peak() > 0.1f);
}

namespace
{
    /** Two synths (channels 1 and 2) plus an empty bus (channel 3). Notes come from previews. */
    model::Project routingSong (model::Id& a, model::Id& b)
    {
        model::Project p;
        a = p.addInstrument ("A", model::InstrumentKind::synth);
        b = p.addInstrument ("B", model::InstrumentKind::synth);
        p.mixer.push_back ({ "Bus", 1.0f, 0.0f, false, false, {}, {}, 0 });
        for (auto& m : p.mixer)
            m.volume = 1.0f;
        return p;
    }

    Render hold (engine::ProjectPlayer& player, model::Id instrument, int blocks = 40, int key = 48)
    {
        render (player, 2);     // let fader changes finish their de-click ramp
        player.previewNote (instrument, key, 1.0f, true);
        auto r = render (player, blocks);
        player.previewNote (instrument, key, 0.0f, false);
        render (player, 400);   // let the note and any tails die away between checks
        return r;
    }
}

TEST_CASE ("Channels routed into a bus play through it", "[player][routing]")
{
    model::Id a, b;
    auto song = routingSong (a, b);
    song.mixer[1].output = 3;
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    player.setProject (song);

    CHECK (hold (player, a).peak() > 0.01f);
    CHECK (player.takeChannelPeak (3).left > 0.0f);

    song.mixer[3].muted = true;            // muting the bus silences what feeds it
    player.setProject (song);
    CHECK (hold (player, a).peak() < 1.0e-4f);
    CHECK (hold (player, b).peak() > 0.01f);   // B still goes straight to the master
}

TEST_CASE ("Post-fader sends follow the fader, pre-fader sends do not", "[player][routing]")
{
    model::Id a, b;
    auto song = routingSong (a, b);
    song.mixer[1].volume = 0.0f;
    song.mixer[1].sends.push_back ({ 3, 1.0f, false });
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    player.setProject (song);
    CHECK (hold (player, a).peak() < 1.0e-4f);

    song.mixer[1].sends[0].preFader = true;
    player.setProject (song);
    CHECK (hold (player, a).peak() > 0.01f);

    song.mixer[1].muted = true;            // a muted channel sends nothing
    player.setProject (song);
    CHECK (hold (player, a).peak() < 1.0e-4f);
}

TEST_CASE ("A master limiter holds the output under its ceiling", "[player][effects]")
{
    model::Id a, b;
    auto song = routingSong (a, b);
    song.mixer[1].volume = 1.25f;
    song.mixer[2].volume = 1.25f;
    const auto lim = song.addEffect (0, "limiter");
    song.findEffect (lim)->params["ceiling"] = -6.0f;
    song.findEffect (lim)->params["gain"] = 18.0f;
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    player.setProject (song);

    player.previewNote (b, 52, 1.0f, true);
    const auto r = hold (player, a, 80);
    CHECK (r.finite());
    CHECK (r.peak() > 0.3f);
    CHECK (r.peak() <= 0.5012f);
    CHECK (player.builtInEffect (lim) != nullptr);
    CHECK (player.builtInEffect (lim)->gainReductionDb() <= 0.0f);

    song.findEffect (lim)->bypassed = true;  // bypassed effects are skipped
    player.setProject (song);
    CHECK (player.builtInEffect (lim) == nullptr);
}

TEST_CASE ("A sidechained compressor ducks under its key", "[player][effects]")
{
    model::Id a, b;
    auto song = routingSong (a, b);
    const auto comp = song.addEffect (1, "compressor");
    auto& fx = *song.findEffect (comp);
    fx.params["threshold"] = -40.0f;
    fx.params["ratio"] = 20.0f;
    fx.params["attack"] = 0.5f;
    fx.sidechain = 2;
    song.mixer[2].muted = true;            // the key is processed but not heard
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    player.setProject (song);

    const auto alone = hold (player, a).peak();
    player.previewNote (b, 36, 1.0f, true);
    const auto ducked = hold (player, a).peak();
    player.previewNote (b, 36, 0.0f, false);
    INFO ("alone " << alone << ", ducked " << ducked);
    CHECK (alone > 0.01f);
    CHECK (ducked < alone * 0.5f);
}

TEST_CASE ("Every built-in effect runs in the player", "[player][effects]")
{
    model::Id a, b;
    auto song = routingSong (a, b);
    for (const auto* type : { "eq", "compressor", "gate", "limiter", "reverb", "delay", "chorus", "saturator" })
        song.addEffect (1, type);
    REQUIRE (song.mixer[1].effects.size() == 8);
    song.addEffect (2, "fuzzbox");
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    player.setProject (song);
    const auto r = hold (player, a);
    CHECK (r.finite());
    CHECK (r.peak() > 0.001f);
    CHECK (r.peak() < 4.0f);
    const auto problems = player.problems();
    REQUIRE (problems.size() == 1);
    CHECK (problems[0].find ("fuzzbox") != std::string::npos);
}

TEST_CASE ("The master loudness meter reads the song and resets", "[player][loudness]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    player.setProject (model::Project::createDemo());
    player.play();
    render (player, static_cast<int> (sr * 4.0 / block));
    const auto reading = player.loudnessReading();
    CHECK (reading.integrated > -40.0f);
    CHECK (reading.integrated < 0.0f);
    CHECK (reading.truePeakDb > -40.0f);

    player.stop();
    player.resetLoudness();
    render (player, 4);
    CHECK (player.loudnessReading().integrated == dsp::LoudnessReading::silence);
}

TEST_CASE ("Soloing a track silences the other tracks", "[player][tracks]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto project = model::Project::createDemo();
    project.loopEnabled = false;
    const auto empty = project.addTrack ("Empty");
    project.findTrack (empty)->solo = true;
    player.setProject (project);
    player.setPlayheadBeat (0.0);
    player.play();
    CHECK (render (player, 200).peak() == 0.0f);

    project.findTrack (empty)->solo = false;      // back to everything
    player.setProject (project);
    player.setPlayheadBeat (0.0);
    render (player, 4);
    CHECK (render (player, 200).peak() > 0.0f);

    for (auto& t : project.tracks)                // every track muted: silence again
        t.muted = true;
    player.setProject (project);
    player.setPlayheadBeat (0.0);
    render (player, static_cast<int> (sr / block) * 4);  // let tails (reverb, delay) die
    CHECK (render (player, 50).peak() < 1.0e-4f);
    player.collectGarbage();
}

TEST_CASE ("Volume automation drives a channel's level over the song", "[player][automation]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto project = model::Project::createDemo();
    project.loopEnabled = false;
    project.automation.clear();
    const auto lane = project.addAutomationLane (model::AutomationTarget::volume, 0);   // the master
    project.findLane (lane)->setPoint ({ 0.0, 0.0f });    // silent for the first bar...
    project.findLane (lane)->setPoint ({ 4.0, 0.0f });
    project.findLane (lane)->setPoint ({ 4.01, 1.0f });   // ...then full level
    player.setProject (project);
    player.setPlayheadBeat (0.0);
    player.play();

    const auto oneBeat = static_cast<int> (sr * 60.0 / project.bpm / block);
    CHECK (render (player, oneBeat * 3).peak() == 0.0f);   // beats 0..3: silent
    render (player, oneBeat + 4);                          // past beat 4, gain ramps up
    CHECK (render (player, oneBeat * 2).peak() > 0.01f);

    project.findLane (lane)->enabled = false;              // off: the fader rules again
    player.setProject (project);
    player.setPlayheadBeat (0.0);
    render (player, 4);
    CHECK (render (player, oneBeat).peak() > 0.0f);
    player.collectGarbage();
}

TEST_CASE ("A volume lane being written hands the channel back to its fader", "[player][automation]")
{
    // Audit L5: the automated gain was written into the snapshot, so when the lane was taken over
    // for writing the channel stayed where the curve last put it instead of following its fader.
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto project = model::Project::createDemo();
    project.loopEnabled = false;
    project.automation.clear();
    const auto lane = project.addAutomationLane (model::AutomationTarget::volume, 0);   // the master
    project.findLane (lane)->setPoint ({ 0.0, 0.0f });
    project.findLane (lane)->setPoint ({ 64.0, 0.0f });    // silent all song
    player.setProject (project);
    player.setPlayheadBeat (0.0);
    player.play();

    const auto oneBeat = static_cast<int> (sr * 60.0 / project.bpm / block);
    CHECK (render (player, oneBeat).peak() == 0.0f);
    player.setAutomationOverride (lane, true);             // the user grabbed the fader to write
    render (player, 8);                                    // the fader ramp settles
    CHECK (render (player, oneBeat).peak() > 0.01f);       // the fader's own level, not the curve's
    player.setAutomationOverride (lane, false);
    render (player, 8);
    CHECK (render (player, oneBeat).peak() == 0.0f);       // the curve again
    player.collectGarbage();
}

TEST_CASE ("Effect automation sets the effect's parameter at the playhead", "[player][automation]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto project = model::Project::createDemo();
    project.automation.clear();
    const auto fx = project.addEffect (1, "delay");
    const auto lane = project.addAutomationLane (model::AutomationTarget::effectParam, 1, fx, "mix");
    project.findLane (lane)->setPoint ({ 0.0, 0.0f });
    project.findLane (lane)->setPoint ({ 8.0, 0.8f });
    player.setProject (project);

    auto* effect = player.builtInEffect (fx);
    REQUIRE (effect != nullptr);
    const auto index = dsp::paramIndex (effect->type(), "mix");
    player.setPlayheadBeat (4.0);   // stopped: automation still follows the playhead
    render (player, 2);
    CHECK_THAT (effect->param (index), Catch::Matchers::WithinAbs (0.4, 1.0e-4));
    player.setPlayheadBeat (8.0);
    render (player, 2);
    CHECK_THAT (effect->param (index), Catch::Matchers::WithinAbs (0.8, 1.0e-4));
    player.collectGarbage();
}

TEST_CASE ("A split pattern clip plays the same notes as before the split", "[player][clips]")
{
    auto project = model::Project::createDemo();
    project.loopEnabled = false;
    project.automation.clear();
    // Keep one track, one 2-bar stretch of the drum pattern.
    project.tracks.resize (1);
    auto& clips = project.tracks.front().clips;
    clips.resize (1);
    clips.front().startBeat = 0.0;
    clips.front().lengthBeats = 8.0;

    auto renderSong = [] (const model::Project& p)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (p);
        player.setPlayheadBeat (0.0);
        player.play();
        const auto beats = static_cast<int> (sr * 60.0 / p.bpm * 8.0 / block);
        auto r = render (player, beats);
        player.collectGarbage();
        return r;
    };

    const auto whole = renderSong (project);
    REQUIRE (project.splitClip (clips.front().id, 5.25) != model::invalidId);
    const auto split = renderSong (project);
    REQUIRE (whole.left.size() == split.left.size());
    float maxDiff = 0.0f;
    for (size_t i = 0; i < whole.left.size(); ++i)
        maxDiff = std::max (maxDiff, std::fabs (whole.left[i] - split.left[i]));
    CHECK (whole.peak() > 0.01f);
    CHECK (maxDiff < 1.0e-4f);   // same notes, same times
}

namespace
{
    std::string clapLevelState (float level)
    {
        unsigned char bytes[8] = { 'M', 'S', 'v', '1' };
        std::memcpy (bytes + 4, &level, 4);
        return juce::Base64::toBase64 (bytes, sizeof (bytes)).toStdString();
    }

    /** One CLAP test-synth instrument playing A4 for the first beat. */
    model::Project pluginSong (const std::string& state)
    {
        model::Project p;
        const auto inst = p.addInstrument ("Sine", model::InstrumentKind::plugin, MS_TEST_CLAP_PLUGIN);
        p.instruments.back().pluginState = state;
        const auto pattern = p.addPattern ("A");
        p.addNote (pattern, inst, { model::invalidId, 0.0, 1.0, 69, 1.0f });
        p.addPatternClip (p.addTrack ("T"), pattern, 0.0);
        return p;
    }

    float renderPeak (const model::Project& p)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (p);
        player.play();
        return render (player, static_cast<int> (0.3 * sr / block)).peak();
    }
}

TEST_CASE ("Stop, seek and loop end release plugin notes on their note group's channel", "[player][plugins][groups]")
{
    // Audit H7: held notes were tracked per key only and released on MIDI channel 1, so a note in
    // group 1..15 (channel 2..16) hung in any synth that honours channels.
    const juce::ScopedJuceInitialiser_GUI juce;

    auto song = pluginSong ({});
    song.loopEnabled = false;
    auto& note = song.patterns.back().notes.begin()->second.front();
    note.lengthBeats = 16.0;   // still sounding when we stop or seek
    note.group = 3;

    const int quarterSecond = static_cast<int> (0.25 * sr / block);
    auto lastBlockPeak = [] (const Render& r)
    {
        float p = 0.0f;
        for (size_t i = r.left.size() - block; i < r.left.size(); ++i)
            p = std::max (p, std::fabs (r.left[i]));
        return p;
    };

    SECTION ("stop")
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();
        REQUIRE (lastBlockPeak (render (player, quarterSecond)) > 0.01f);
        player.stop();
        CHECK (lastBlockPeak (render (player, quarterSecond)) == 0.0f);
    }
    SECTION ("seek past the note's end")
    {
        song.patterns.back().notes.begin()->second.front().lengthBeats = 2.0;
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();
        REQUIRE (lastBlockPeak (render (player, quarterSecond)) > 0.01f);
        player.setPlayheadBeat (8.0);
        CHECK (lastBlockPeak (render (player, quarterSecond)) == 0.0f);
    }
    SECTION ("loop end")
    {
        // Loop beats 0..2 at 120 BPM; the note starts on beat 1 and runs past the loop end. After the
        // wrap, beats 0..1 hold no note, so 1.25 s in (beat 0.5 of the second pass) must be silent.
        auto& n = song.patterns.back().notes.begin()->second.front();
        n.startBeat = 1.0;
        n.lengthBeats = 4.0;
        song.loopEnabled = true;
        song.loopStartBeat = 0.0;
        song.loopEndBeat = 2.0;
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();
        REQUIRE (lastBlockPeak (render (player, static_cast<int> (0.75 * sr / block))) > 0.01f);
        CHECK (lastBlockPeak (render (player, static_cast<int> (0.5 * sr / block))) == 0.0f);
        CHECK (player.loopCount() == 1);
    }
}

TEST_CASE ("ProjectPlayer restores plugin state from the song and captures it back", "[player][plugins][state]")
{
    const juce::ScopedJuceInitialiser_GUI juce;

    const auto quiet = renderPeak (pluginSong (clapLevelState (0.25f)));
    const auto normal = renderPeak (pluginSong ({}));
    REQUIRE (normal > 0.01f);
    CHECK_THAT (quiet / normal, Catch::Matchers::WithinAbs (0.5, 0.02));

    // Capturing fills an empty state and leaves an unchanged one alone.
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto song = pluginSong ({});
    player.setProject (song);
    CHECK (player.capturePluginStates (song) == 1);
    CHECK (song.instruments.back().pluginState == clapLevelState (0.5f));
    CHECK (player.capturePluginStates (song) == 0);

    // State is applied when the plugin loads, not on every edit (undo must not reset a plugin).
    song.instruments.back().pluginState = clapLevelState (0.25f);
    player.setProject (song);
    CHECK (player.capturePluginStates (song) == 1);
    CHECK (song.instruments.back().pluginState == clapLevelState (0.5f));

    // forgetRuntimes() reloads plugins with the song's state.
    song.instruments.back().pluginState = clapLevelState (0.25f);
    player.forgetRuntimes();
    player.setProject (song);
    CHECK (player.capturePluginStates (song) == 0);
    CHECK (player.problems().empty());

    // Damaged state: the plugin still loads, with a problem reported.
    song.instruments.back().pluginState = "!!not base64!!";
    player.forgetRuntimes();
    player.setProject (song);
    REQUIRE (player.problems().size() == 1);
    CHECK (player.problems().front().find ("defaults") != std::string::npos);
}

#include <ms/engine/TrackFreeze.h>

namespace
{
    model::Track& trackNamed (model::Project& p, const std::string& name)
    {
        for (auto& t : p.tracks)
            if (t.name == name)
                return t;
        FAIL ("no track " << name);
        return p.tracks.front();
    }

    Render playFor (const model::Project& p, double seconds)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (p);
        player.play();
        return render (player, static_cast<int> (seconds * sr / block));
    }
}

TEST_CASE ("A frozen track sounds the same as the live track", "[player][freeze]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const juce::TemporaryFile tempDir;
    const auto folder = tempDir.getFile();

    auto song = model::Project::createDemo();
    for (auto& t : song.tracks)
        t.muted = t.name != "Bass";
    auto& bass = trackNamed (song, "Bass");
    song.loopEnabled = false;

    const auto stems = engine::renderFrozenStems (song, bass.id, sr, folder);
    INFO (stems.error);
    REQUIRE (stems.ok());
    REQUIRE_FALSE (stems.stems.empty());
    CHECK (juce::File (stems.stems.front().file).existsAsFile());

    // Start at the bass's first bar so both renders contain notes.
    const auto firstBeat = stems.stems.front().startBeat;
    song.loopEnabled = false;

    auto live = song;
    auto frozen = song;
    auto& fb = trackNamed (frozen, "Bass");
    fb.frozen = true;
    fb.frozenStems = stems.stems;
    fb.frozenSignature = frozen.freezeSignature (fb);
    REQUIRE (frozen.playsFrozen (fb));

    auto renderFrom = [&] (const model::Project& p)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (p);
        player.setPlayheadBeat (firstBeat);
        player.play();
        auto r = render (player, static_cast<int> (3.0 * sr / block));
        CHECK (player.problems().empty());
        return r;
    };
    const auto a = renderFrom (live);
    const auto b = renderFrom (frozen);
    REQUIRE (a.peak() > 0.05f);
    float maxDiff = 0.0f;
    for (size_t i = 0; i < a.left.size(); ++i)
        maxDiff = std::max ({ maxDiff, std::fabs (a.left[i] - b.left[i]), std::fabs (a.right[i] - b.right[i]) });
    INFO ("largest difference " << maxDiff << " against a peak of " << a.peak());
    CHECK (maxDiff < 1.0e-4f);   // same samples, apart from float rounding

    // Any change to what the track plays makes it play live again; audio clips do not.
    {
        auto edited = frozen;
        auto& eb = trackNamed (edited, "Bass");
        const auto* pattern = edited.findPattern (eb.clips.front().patternId);
        REQUIRE (pattern != nullptr);
        REQUIRE_FALSE (pattern->notes.empty());
        edited.findInstrument (pattern->notes.begin()->first)->volume *= 0.5f;
        CHECK_FALSE (edited.playsFrozen (eb));

        auto tempo = frozen;
        tempo.bpm += 1.0;
        CHECK_FALSE (tempo.playsFrozen (trackNamed (tempo, "Bass")));

        auto withAudio = frozen;
        auto& wb = trackNamed (withAudio, "Bass");
        wb.clips.push_back ({ withAudio.newId(), model::ClipKind::audio, 0.0, 4.0, model::invalidId, "/x.wav" });
        CHECK (withAudio.playsFrozen (wb));
    }

    // A missing stem file: the track plays live and says why.
    {
        auto missing = frozen;
        trackNamed (missing, "Bass").frozenStems.front().file = folder.getChildFile ("gone.wav").getFullPathName().toStdString();
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (missing);
        REQUIRE_FALSE (player.problems().empty());
        CHECK (player.problems().front().find ("plays live") != std::string::npos);
        player.setPlayheadBeat (firstBeat);
        player.play();
        CHECK (render (player, static_cast<int> (1.0 * sr / block)).peak() > 0.05f);
    }

    // The frozen track's instrument sleeps, but still answers previews.
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (frozen);
        const auto* pattern = frozen.findPattern (fb.clips.front().patternId);
        const auto instrument = pattern->notes.begin()->first;
        player.previewNote (instrument, 48, 0.9f, true);
        CHECK (render (player, 20).peak() > 0.01f);
        player.previewNote (instrument, 48, 0.0f, false);
    }

    folder.deleteRecursively();
}

TEST_CASE ("Freezing a track without notes fails cleanly", "[player][freeze]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    auto song = model::Project::createDemo();
    const auto empty = song.addTrack ("Empty");
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-freeze-empty");
    const auto result = engine::renderFrozenStems (song, empty, sr, folder);
    CHECK_FALSE (result.ok());
    CHECK (result.stems.empty());
    CHECK_FALSE (engine::renderFrozenStems (song, 987654, sr, folder).ok());
    folder.deleteRecursively();
}

TEST_CASE ("Live MIDI is captured with its song position while recording", "[player][recording]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto song = model::Project::createDemo();
    player.setProject (song);

    juce::MidiBuffer live;
    live.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
    std::vector<float> l (block), r (block);
    float* outs[2] { l.data(), r.data() };

    // Not captured while capture is off, or while stopped.
    player.play();
    player.process (outs, 2, block, live);
    player.stop();
    player.setMidiCapture (true);
    player.process (outs, 2, block, live);
    std::vector<engine::ProjectPlayer::CapturedMidi> got;
    player.takeCapturedMidi (got);
    CHECK (got.empty());

    // Playing from beat 8: captured at about beat 8.
    player.setPlayheadBeat (8.0);
    player.play();
    const juce::MidiBuffer none;
    player.process (outs, 2, block, none);   // applies the seek
    player.process (outs, 2, block, live);
    player.takeCapturedMidi (got);
    REQUIRE (got.size() == 1);
    CHECK (got[0].data[0] == 0x90);
    CHECK (got[0].data[1] == 60);
    CHECK_THAT (got[0].beat, Catch::Matchers::WithinAbs (8.0, 0.05));

    player.setMidiCapture (false);
    player.process (outs, 2, block, live);
    got.clear();
    player.takeCapturedMidi (got);
    CHECK (got.empty());
}

TEST_CASE ("A count-in clicks first, then plays from the playhead", "[player][recording]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    model::Project song;   // nothing to play: only clicks are heard
    song.bpm = 120.0;      // one beat = 24000 samples
    player.setProject (song);
    player.setPlayheadBeat (8.0);
    render (player, 1);    // applies the seek

    player.playWithCountIn (4.0);
    CHECK (player.isPlaying());
    const auto clicks = render (player, 300);   // 76800 samples, 3.2 beats: still counting in
    CHECK (clicks.peak() > 0.1f);                // the metronome is off, but count-in clicks anyway
    CHECK_THAT (player.playheadBeat(), Catch::Matchers::WithinAbs (8.0, 1e-9));
    CHECK_THAT (player.countInBeatsLeft(), Catch::Matchers::WithinAbs (0.8, 0.01));

    // MIDI played now lands before the playhead (a pickup).
    player.setMidiCapture (true);
    juce::MidiBuffer live;
    live.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
    std::vector<float> l (block), r (block);
    float* outs[2] { l.data(), r.data() };
    player.process (outs, 2, block, live);
    std::vector<engine::ProjectPlayer::CapturedMidi> got;
    player.takeCapturedMidi (got);
    REQUIRE (got.size() == 1);
    CHECK_THAT (got[0].beat, Catch::Matchers::WithinAbs (8.0 - 0.8, 0.02));

    render (player, 100);   // past the end of the count-in
    CHECK (player.countInBeatsLeft() == 0.0);
    CHECK (player.playheadBeat() > 8.0);
    CHECK (player.playheadBeat() < 8.0 + 1.0);

    player.playWithCountIn (4.0);
    player.stop();
    CHECK (player.countInBeatsLeft() == 0.0);
}

TEST_CASE ("Input monitoring plays the input through the track's channel", "[player][recording]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto song = model::Project::createDemo();   // stopped: silent apart from the input
    REQUIRE (song.mixer.size() > 1);
    const auto track = song.addTrack ("Mic");
    song.findTrack (track)->mixerChannel = 1;

    std::vector<float> in (block, 0.25f), l (block), r (block);
    const float* ins[1] { in.data() };
    float* outs[2] { l.data(), r.data() };
    const juce::MidiBuffer none;
    auto peakWith = [&] (model::InputMonitor mode, bool armed)
    {
        song.findTrack (track)->monitor = mode;
        song.findTrack (track)->armed = armed;
        player.setProject (song);
        float peak = 0.0f;
        for (int b = 0; b < 8; ++b)   // let fader ramps settle
        {
            std::fill (l.begin(), l.end(), 0.0f);
            std::fill (r.begin(), r.end(), 0.0f);
            player.process (outs, 2, block, none, ins, 1);
            peak = std::max (std::fabs (l[block - 1]), std::fabs (r[block - 1]));
        }
        return peak;
    };

    CHECK (peakWith (model::InputMonitor::off, true) == 0.0f);
    CHECK (peakWith (model::InputMonitor::armed, false) == 0.0f);
    CHECK (peakWith (model::InputMonitor::armed, true) > 0.01f);
    CHECK (peakWith (model::InputMonitor::always, false) > 0.01f);
}

#if defined(__x86_64__) || defined(_M_X64) || defined(__aarch64__) || defined(_M_ARM64)
TEST_CASE ("The player flushes denormals to zero while it renders, and only then", "[player][denormals]")
{
    // Audit H1: decaying tails reach subnormal floats, which cost many times the CPU on x86.
    // A subnormal input monitored through a channel must come out as exact zero.
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto song = model::Project::createDemo();
    REQUIRE (song.mixer.size() > 1);
    const auto track = song.addTrack ("Mic");
    song.findTrack (track)->mixerChannel = 1;
    song.findTrack (track)->monitor = model::InputMonitor::always;
    player.setProject (song);

    volatile float tiny = 1.0e-39f;   // below FLT_MIN: subnormal
    REQUIRE (std::fpclassify (static_cast<float> (tiny)) == FP_SUBNORMAL);
    std::vector<float> in (block, static_cast<float> (tiny)), l (block), r (block);
    const float* ins[1] { in.data() };
    float* outs[2] { l.data(), r.data() };
    const juce::MidiBuffer none;
    for (int b = 0; b < 8; ++b)
    {
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
        player.process (outs, 2, block, none, ins, 1);
    }
    for (int i = 0; i < block; ++i)
    {
        CHECK (std::fpclassify (l[static_cast<size_t> (i)]) != FP_SUBNORMAL);
        CHECK (std::fpclassify (r[static_cast<size_t> (i)]) != FP_SUBNORMAL);
    }
    // The caller's floating-point mode is restored afterwards.
    volatile float half = 0.5f;
    CHECK (std::fpclassify (static_cast<float> (tiny * half)) == FP_SUBNORMAL);
}
#endif

namespace
{
    /** One synth playing a note on every beat of a 4-bar pattern, with an expression lane. */
    model::Project expressionSong (std::vector<model::ControlPoint> expression)
    {
        model::Project song;
        song.tracks.clear();
        song.patterns.clear();
        song.instruments.clear();
        song.automation.clear();
        song.loopEnabled = false;
        const auto inst = song.addInstrument ("Pad", model::InstrumentKind::synth);
        song.findInstrument (inst)->mixerChannel = 1;
        const auto pattern = song.addPattern ("Line");
        song.findPattern (pattern)->lengthSteps = 64;   // 16 beats
        for (int beat = 0; beat < 16; ++beat)   // a short note on every beat
        {
            model::Note n;
            n.startBeat = beat;
            n.lengthBeats = 0.5;
            n.key = 60;
            song.addNote (pattern, inst, n);
        }
        song.findPattern (pattern)->controls[inst][11] = std::move (expression);
        const auto track = song.addTrack ("Pad");
        song.addPatternClip (track, pattern, 0.0);
        return song;
    }
}

TEST_CASE ("Controller lanes play, and playback from the middle chases their value", "[player][controls]")
{
    // Expression: full for beats 0..4, silent from beat 4.
    const auto song = expressionSong ({ { 0.0, 1.0f }, { 4.0, 0.0f } });
    const auto blocksPerBeat = static_cast<int> (sr * 60.0 / song.bpm / block);

    engine::ProjectPlayer player;
    player.prepare (sr, block);
    player.setProject (song);
    player.setPlayheadBeat (0.0);
    player.play();
    CHECK (render (player, blocksPerBeat * 3).peak() > 0.01f);   // beats 0..3: sounding
    render (player, blocksPerBeat * 2);                          // past beat 4 (the gain glides down)
    CHECK (render (player, blocksPerBeat).peak() < 1.0e-4f);     // silenced by the lane

    // Starting at beat 8 must chase the silent value, not play at the default (full).
    player.stop();
    render (player, blocksPerBeat * 4);   // let the last notes ring out
    player.setPlayheadBeat (8.0);
    player.play();
    render (player, blocksPerBeat / 2);   // the gain glides down from the stopped default
    CHECK (render (player, blocksPerBeat).peak() < 1.0e-4f);   // the note on beat 9 is silent

    // Back to the start: full again.
    player.setPlayheadBeat (0.0);
    render (player, blocksPerBeat / 2);
    CHECK (render (player, blocksPerBeat).peak() > 0.01f);
    player.collectGarbage();
}

TEST_CASE ("A song without controller lanes sounds as it did before them", "[player][controls]")
{
    auto plain = expressionSong ({});
    auto neutral = expressionSong ({ { 0.0, 1.0f } });   // full expression is the default
    auto renderSong = [] (const model::Project& p)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (p);
        player.setPlayheadBeat (0.0);
        player.play();
        auto r = render (player, 200);
        player.collectGarbage();
        return r;
    };
    const auto a = renderSong (plain), b = renderSong (neutral);
    REQUIRE (a.finite());
    float maxDiff = 0.0f;
    for (size_t i = 0; i < a.left.size(); ++i)
        maxDiff = std::max (maxDiff, std::fabs (a.left[i] - b.left[i]));
    CHECK (a.peak() > 0.01f);
    CHECK (maxDiff < 1.0e-5f);
}

namespace
{
    /** Writes a mono WAV of `seconds` at a constant `level`, for clip tests. */
    juce::File writeConstantWav (const juce::File& folder, const juce::String& name, double seconds, float level)
    {
        const auto file = folder.getChildFile (name);
        juce::AudioBuffer<float> buffer (1, static_cast<int> (seconds * sr));
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            buffer.setSample (0, i, level);
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> out = std::make_unique<juce::FileOutputStream> (file);
        auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (1).withBitsPerSample (32));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples()));
        writer.reset();
        return file;
    }

    /** Level at `beat` (120 bpm: half a second per beat) in a render that started at beat 0. */
    float levelAt (const Render& r, double beat)
    {
        return r.left[static_cast<size_t> (beat * 0.5 * sr)];
    }
}

TEST_CASE ("A looping audio clip repeats its file, a plain one stops where the file ends", "[player][clips]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-loop-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());
    const auto wav = writeConstantWav (folder, "one-second.wav", 1.0, 0.5f).getFullPathName().toStdString();

    model::Project song;
    song.bpm = 120.0;
    song.loopEnabled = false;
    const auto track = song.addTrack ("Audio");
    const auto clip = song.addAudioClip (track, wav, 0.0, 8.0);   // 4 seconds of a 1 second file

    auto renderSong = [&] (const model::Project& p)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (p);
        player.setPlayheadBeat (0.0);
        player.play();
        return render (player, static_cast<int> (4.5 * sr / block));
    };

    const auto plain = renderSong (song);
    CHECK_THAT (levelAt (plain, 1.0), Catch::Matchers::WithinAbs (0.5, 0.01));
    CHECK (std::abs (levelAt (plain, 5.0)) < 1.0e-6f);         // past the file: silence

    song.findClip (clip)->loop = true;
    const auto looped = renderSong (song);
    for (const double beat : { 1.0, 3.0, 5.0, 7.5 })            // every pass of the file plays
        CHECK_THAT (levelAt (looped, beat), Catch::Matchers::WithinAbs (0.5, 0.01));
    CHECK (std::abs (levelAt (looped, 8.5)) < 1.0e-6f);         // and stops at the clip end
    folder.deleteRecursively();
}

TEST_CASE ("Overlapping audio clips crossfade unless one opts out, and fade shapes apply", "[player][clips]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-xfade-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());
    const auto wav = writeConstantWav (folder, "long.wav", 4.0, 0.5f).getFullPathName().toStdString();

    model::Project song;
    song.bpm = 120.0;
    song.loopEnabled = false;
    const auto track = song.addTrack ("Audio");
    const auto a = song.addAudioClip (track, wav, 0.0, 4.0);
    const auto b = song.addAudioClip (track, wav, 2.0, 4.0);     // overlaps beats 2-4

    auto renderSong = [&] (const model::Project& p)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (p);
        player.setPlayheadBeat (0.0);
        player.play();
        return render (player, static_cast<int> (3.5 * sr / block));
    };

    // Equal-power crossfade: in the middle each clip is at sin(45 deg), together about 0.707.
    const auto crossfaded = renderSong (song);
    CHECK_THAT (levelAt (crossfaded, 3.0), Catch::Matchers::WithinAbs (0.5 * 2.0 * std::sin (juce::MathConstants<double>::pi / 4.0), 0.01));
    CHECK_THAT (levelAt (crossfaded, 1.0), Catch::Matchers::WithinAbs (0.5, 0.01));
    CHECK_THAT (levelAt (crossfaded, 5.0), Catch::Matchers::WithinAbs (0.5, 0.01));

    song.findClip (b)->crossfade = false;
    const auto summed = renderSong (song);
    CHECK_THAT (levelAt (summed, 3.0), Catch::Matchers::WithinAbs (1.0, 0.01));   // both at full level

    // Fade shapes: halfway through a 2-beat fade-in, linear = 0.5, slow = 0.25, fast = 0.75 of the level.
    song.findClip (b)->crossfade = true;
    song.removeClip (b);
    auto* first = song.findClip (a);
    first->fadeInBeats = 2.0;
    for (const auto& [shape, expected] : { std::pair { model::FadeShape::linear, 0.5 }, std::pair { model::FadeShape::slow, 0.25 },
                                           std::pair { model::FadeShape::fast, 0.75 }, std::pair { model::FadeShape::sCurve, 0.5 } })
    {
        song.findClip (a)->fadeInShape = shape;
        const auto faded = renderSong (song);
        CHECK_THAT (levelAt (faded, 1.0), Catch::Matchers::WithinAbs (0.5 * expected, 0.01));
    }
    folder.deleteRecursively();
}

TEST_CASE ("The metronome follows tempo changes", "[player][tempo]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    model::Project song;   // empty: anything audible is the click
    song.bpm = 120.0;
    song.loopEnabled = false;
    REQUIRE (song.setTempoPoint (4.0, 60.0));
    player.setProject (song);
    player.setMetronome (true);
    player.play();
    const auto r = render (player, static_cast<int> (5.5 * sr) / block);

    std::vector<double> onsets;
    size_t quietSince = 0;
    for (size_t i = 0; i < r.left.size(); ++i)
    {
        if (std::fabs (r.left[i]) > 0.02f)
        {
            if (onsets.empty() || i - quietSince > static_cast<size_t> (0.1 * sr))
                onsets.push_back (static_cast<double> (i) / sr);
            quietSince = i;
        }
    }
    // 120 BPM for beats 0-3 (0.5 s apart), then 60 BPM from beat 4 (1 s apart).
    const std::vector<double> expected { 0.0, 0.5, 1.0, 1.5, 2.0, 3.0, 4.0, 5.0 };
    REQUIRE (onsets.size() == expected.size());
    for (size_t i = 0; i < expected.size(); ++i)
        CHECK (std::abs (onsets[i] - expected[i]) < 0.002);
}

TEST_CASE ("Step recording taps live note-ons while stopped", "[player][midi]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    model::Project song;
    const auto synth = song.addInstrument ("Keys", model::InstrumentKind::synth);
    player.setProject (song);
    player.setLiveInstrument (synth);

    auto feed = [&player] (std::initializer_list<juce::MidiMessage> messages)
    {
        juce::MidiBuffer live;
        for (const auto& m : messages)
            live.addEvent (m, 0);
        std::vector<float> l (block), r (block);
        float* outs[2] { l.data(), r.data() };
        player.process (outs, 2, block, live);
    };

    feed ({ juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100) });   // not tapping yet
    player.setNoteTap (true);
    feed ({ juce::MidiMessage::noteOff (1, 60), juce::MidiMessage::noteOn (1, 64, (juce::uint8) 90),
            juce::MidiMessage::controllerEvent (1, 1, 20), juce::MidiMessage::noteOn (1, 67, (juce::uint8) 0) });   // velocity 0 is an off
    std::vector<engine::ProjectPlayer::TappedNote> got;
    player.takeTappedNotes (got);
    REQUIRE (got.size() == 1);
    CHECK (got[0].key == 64);
    CHECK (got[0].velocity == 90);

    player.setNoteTap (false);
    feed ({ juce::MidiMessage::noteOn (1, 62, (juce::uint8) 100) });
    got.clear();
    player.takeTappedNotes (got);
    CHECK (got.empty());
}

TEST_CASE ("Plugin parameter automation reaches the plugin", "[player][automation][plugins]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto project = model::Project::createDemo();
    project.automation.clear();
    const auto fx = project.addEffect (1, "plugin", MS_TEST_CLAP_PLUGIN);
    REQUIRE (fx != model::invalidId);
    player.setProject (project);
    auto* plugin = player.effectPlugin (fx);
    REQUIRE (plugin != nullptr);
    const auto index = engine::ProjectPlayer::pluginParameterIndex (*plugin, "plugin:7");   // the fixture's Gain
    REQUIRE (index >= 0);
    CHECK (engine::ProjectPlayer::pluginParameterIndex (*plugin, "plugin:99") == -1);
    CHECK (engine::ProjectPlayer::pluginParameterIndex (*plugin, "7") == -1);

    const auto lane = project.addAutomationLane (model::AutomationTarget::effectParam, 1, fx, "plugin:7");
    project.findLane (lane)->setPoint ({ 0.0, 0.0f });
    project.findLane (lane)->setPoint ({ 8.0, 1.0f });
    player.setProject (project);
    player.setPlayheadBeat (4.0);
    render (player, 2);
    CHECK_THAT (plugin->parameterValue (index), Catch::Matchers::WithinAbs (0.5, 1.0e-3));
    player.setPlayheadBeat (8.0);
    render (player, 2);
    CHECK_THAT (plugin->parameterValue (index), Catch::Matchers::WithinAbs (1.0, 1.0e-3));
    player.collectGarbage();
}

namespace
{
    std::array<std::vector<float>, 4> renderFour (engine::ProjectPlayer& player, int numBlocks)
    {
        std::array<std::vector<float>, 4> out;
        for (auto& o : out) o.assign (static_cast<size_t> (numBlocks * block), 0.0f);
        const juce::MidiBuffer none;
        for (int b = 0; b < numBlocks; ++b)
        {
            float* outs[4];
            for (size_t c = 0; c < 4; ++c) outs[c] = out[c].data() + b * block;
            player.process (outs, 4, block, none);
        }
        return out;
    }

    /** Peak after the first few blocks (fader gains ramp in over the first block). */
    float peakOf (const std::vector<float>& x)
    {
        float p = 0.0f;
        for (size_t i = static_cast<size_t> (block) * 4; i < x.size(); ++i) p = std::max (p, std::fabs (x[i]));
        return p;
    }
}

TEST_CASE ("Direct outputs bypass the master; None is silent; send polarity and mute", "[player][routing]")
{
    auto project = model::Project::createDemo();
    project.loopEnabled = false;
    project.automation.clear();
    // Only the kick's channel (1) plays: every other channel goes nowhere, no sends.
    for (size_t c = 1; c < project.mixer.size(); ++c)
    {
        project.mixer[c].sends.clear();
        project.mixer[c].directOut = c == 1 ? 0 : -1;
    }
    auto play = [] (const model::Project& p)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (p);
        player.play();
        auto out = renderFour (player, static_cast<int> (sr / block));   // one second: the first beats
        player.collectGarbage();
        return out;
    };

    const auto normal = play (project);
    CHECK (peakOf (normal[0]) > 0.01f);
    CHECK (peakOf (normal[2]) == 0.0f);

    project.mixer[1].directOut = 2;   // straight to outputs 3/4
    const auto direct = play (project);
    CHECK (peakOf (direct[0]) < 1.0e-6f);
    CHECK (peakOf (direct[1]) < 1.0e-6f);
    CHECK (peakOf (direct[2]) > 0.01f);
    CHECK (peakOf (direct[3]) > 0.01f);

    project.mixer[1].directOut = -1;  // nowhere
    const auto none = play (project);
    for (const auto& ch : none)
        CHECK (peakOf (ch) < 1.0e-6f);

    // A unity send to an empty bus at unity, inverted, cancels the dry path in the master.
    project.mixer[1].directOut = 0;
    const auto bus = model::routing::addBus (project);
    REQUIRE (bus > 0);
    project.mixer[static_cast<size_t> (bus)].volume = 1.0f;
    project.mixer[1].volume = 1.0f;
    project.mixer[0].effects.clear();   // no master compressor or limiter in the way
    REQUIRE (model::routing::addSend (project, 1, bus, 1.0f));
    const auto doubled = play (project);
    project.mixer[1].sends[0].inverted = true;
    const auto cancelled = play (project);
    CHECK (peakOf (doubled[0]) > 0.02f);
    CHECK (peakOf (cancelled[0]) < peakOf (doubled[0]) * 0.01f);
    project.mixer[1].sends[0].inverted = false;
    project.mixer[1].sends[0].muted = true;
    const auto muted = play (project);
    CHECK (std::abs (peakOf (muted[0]) - peakOf (doubled[0]) * 0.5f) < peakOf (doubled[0]) * 0.05f);
}

TEST_CASE ("Mixer effect slots run effects only: a bundle's effect is picked, an instrument is refused", "[player][plugins][effects]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto project = model::Project::createDemo();
    project.automation.clear();

    // The CLAP fixture holds an instrument and an effect: the slot takes the effect.
    const auto gain = project.addEffect (1, "plugin", MS_TEST_CLAP_PLUGIN);
    // The VST3 fixture is only an instrument: the slot keeps it in the song but does not run it.
    const auto synth = project.addEffect (2, "plugin", MS_TEST_VST3_PLUGIN);
    REQUIRE (gain != model::invalidId);
    REQUIRE (synth != model::invalidId);
    player.setProject (project);

    auto* fx = player.effectPlugin (gain);
    REQUIRE (fx != nullptr);
    CHECK_FALSE (fx->info().isInstrument);
    CHECK (fx->info().name == "MS Test Gain");
    CHECK_FALSE (player.isInstrumentInEffectSlot (gain));

    CHECK (player.effectPlugin (synth) == nullptr);
    CHECK (player.isInstrumentInEffectSlot (synth));
    const auto mentions = [&player]
    {
        int n = 0;
        for (const auto& p : player.problems())
            if (p.find ("is an instrument") != std::string::npos) ++n;
        return n;
    };
    CHECK (mentions() == 1);

    // Later edits keep refusing it without loading it again, and the song still holds the slot.
    player.setProject (project);
    CHECK (player.isInstrumentInEffectSlot (synth));
    CHECK (mentions() == 1);
    CHECK (project.findEffect (synth) != nullptr);

    // The same CLAP file in the rack is still the instrument.
    const auto inst = project.addInstrument ("Sine", model::InstrumentKind::plugin, MS_TEST_CLAP_PLUGIN);
    player.setProject (project);
    auto* sine = player.instrumentPlugin (inst);
    REQUIRE (sine != nullptr);
    CHECK (sine->info().isInstrument);
    player.collectGarbage();
}

TEST_CASE ("Muted clips and muted notes are silent (ADR-0064)", "[player]")
{
    auto song = model::Project::createDemo();
    song.mixer[0].effects.clear();
    for (auto& ch : song.mixer)
        ch.sends.clear();   // no reverb tails from earlier notes

    auto play = [] (const model::Project& p)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (p);
        player.play();
        return render (player, static_cast<int> (sr * 2.0 / block)).peak();
    };
    REQUIRE (play (song) > 0.01f);

    auto clipsMuted = song;
    for (auto& t : clipsMuted.tracks)
        for (auto& c : t.clips)
            c.muted = true;
    CHECK (play (clipsMuted) == 0.0f);

    // A song of notes only (no steps), every note muted.
    auto notesMuted = song;
    for (auto& pattern : notesMuted.patterns)
    {
        pattern.steps.clear();
        for (auto& [instrument, notes] : pattern.notes)
            for (auto& n : notes)
                n.muted = true;
    }
    CHECK (play (notesMuted) == 0.0f);
}

namespace
{
    /** A song with no master effects or sends, one 16-step pattern clip at beat 0. */
    model::Project samplerSong (model::Id& pattern, model::Id& track)
    {
        model::Project song;
        song.instruments.clear();
        song.patterns.clear();
        song.tracks.clear();
        song.mixer.resize (1);
        song.mixer[0].effects.clear();
        song.mixer[0].sends.clear();
        song.bpm = 120.0;
        song.loopEnabled = false;
        pattern = song.addPattern ("A");
        track = song.addTrack ("Pattern", model::TrackKind::midi);
        song.addPatternClip (track, pattern, 0.0);
        return song;
    }

    float peakBetween (const Render& r, double fromBeat, double toBeat)
    {
        float p = 0.0f;
        for (auto i = static_cast<size_t> (fromBeat * 0.5 * sr); i < static_cast<size_t> (toBeat * 0.5 * sr) && i < r.left.size(); ++i)
            p = std::max (p, std::fabs (r.left[i]));
        return p;
    }
}

TEST_CASE ("A sampler channel plays its file on each step, and says when the file is missing (ADR-0065)", "[player][sampler]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-sampler-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());
    const auto wav = writeConstantWav (folder, "hit.wav", 0.25, 0.5f).getFullPathName().toStdString();

    model::Id pattern, track;
    auto song = samplerSong (pattern, track);
    const auto inst = song.addInstrument ("hit", model::InstrumentKind::sampler);
    song.findInstrument (inst)->sampler.file = wav;
    song.toggleStep (pattern, inst, 0);

    auto play = [] (const model::Project& p, std::vector<std::string>* problems = nullptr)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (p);
        player.play();
        auto r = render (player, static_cast<int> (sr * 1.0 / block));
        if (problems != nullptr)
            *problems = player.problems();
        return r;
    };

    const auto r = play (song);
    CHECK (r.finite());
    CHECK (peakBetween (r, 0.0, 0.4) > 0.05f);    // the quarter-second hit
    CHECK (peakBetween (r, 1.0, 2.0) < 1.0e-3f);  // one-shot: it ends with the file

    // Reversed, it still sounds; a missing file is silent and reported.
    song.findInstrument (inst)->sampler.reverse = true;
    CHECK (peakBetween (play (song), 0.0, 0.4) > 0.05f);
    song.findInstrument (inst)->sampler.file = folder.getChildFile ("missing.wav").getFullPathName().toStdString();
    std::vector<std::string> problems;
    CHECK (play (song, &problems).peak() == 0.0f);
    bool reported = false;
    for (const auto& p : problems)
        reported = reported || p.find ("missing.wav") != std::string::npos;
    CHECK (reported);
    folder.deleteRecursively();
}

TEST_CASE ("Samplers in one cut group stop each other; solo silences the rest (ADR-0065)", "[player][sampler]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-cut-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());
    const auto wav = writeConstantWav (folder, "long.wav", 4.0, 0.5f).getFullPathName().toStdString();

    model::Id pattern, track;
    auto song = samplerSong (pattern, track);
    const auto open = song.addInstrument ("open", model::InstrumentKind::sampler);
    const auto closed = song.addInstrument ("closed", model::InstrumentKind::sampler);
    for (const auto id : { open, closed })
        song.findInstrument (id)->sampler.file = wav;
    song.toggleStep (pattern, open, 0);
    song.toggleStep (pattern, closed, 8);   // beat 2

    auto play = [] (const model::Project& p)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (p);
        player.play();
        return render (player, static_cast<int> (sr * 2.0 / block));
    };

    const auto together = peakBetween (play (song), 2.5, 3.5);
    for (const auto id : { open, closed })
        song.findInstrument (id)->sampler.cutGroup = 1;
    const auto cut = peakBetween (play (song), 2.5, 3.5);
    CHECK (together > 0.05f);
    CHECK (cut < together * 0.75f);   // only the second sample is left

    // Solo on "open": "closed" never sounds, so after beat 2 only "open" plays on.
    for (const auto id : { open, closed })
        song.findInstrument (id)->sampler.cutGroup = 0;
    song.findInstrument (open)->solo = true;
    const auto solo = play (song);
    CHECK (peakBetween (solo, 2.5, 3.5) < together * 0.75f);
    CHECK (peakBetween (solo, 0.5, 1.5) > 0.05f);
    folder.deleteRecursively();
}

TEST_CASE ("Browser preview plays a file after the master, then stops by itself", "[player][browser]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    model::Project empty;
    player.setProject (empty);
    CHECK_FALSE (player.isPreviewingAudio());

    // Half a second of a 440 Hz tone at 24 kHz, so the preview resamples to the device rate.
    auto asset = std::make_shared<engine::AudioAsset>();
    asset->sampleRate = 24000.0;
    asset->buffer.setSize (1, 12000);
    for (int i = 0; i < 12000; ++i)
        asset->buffer.setSample (0, i, 0.5f * static_cast<float> (std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * i / 24000.0)));

    SECTION ("A cut-short preview fades and stops at the limit")
    {
        player.previewAudio (asset, 0.25, 1.0f);
        CHECK (player.isPreviewingAudio());
        const auto r = render (player, static_cast<int> (0.4 * sr / block));
        CHECK (r.finite());
        const auto at = [&] (double seconds) { return static_cast<size_t> (seconds * sr); };
        float early = 0.0f, late = 0.0f;
        for (auto i = at (0.05); i < at (0.2); ++i)
            early = std::max (early, std::fabs (r.left[i]));
        for (auto i = at (0.26); i < r.left.size(); ++i)
            late = std::max (late, std::fabs (r.left[i]));
        CHECK (early > 0.45f);
        CHECK (early < 0.55f);          // played at the file's level, not through a fader
        CHECK (late == 0.0f);           // stopped at 0.25 s
        CHECK (std::fabs (r.left[at (0.25) - 2]) < 0.05f);   // faded into the cut
        CHECK (r.right[at (0.1)] == r.left[at (0.1)]);       // mono file on both sides
        CHECK_FALSE (player.isPreviewingAudio());
    }

    SECTION ("The whole file plays without a limit, and stop silences it")
    {
        player.previewAudio (asset, 0.0, 1.0f);
        const auto r = render (player, static_cast<int> (0.45 * sr / block));
        CHECK (std::fabs (r.left[static_cast<size_t> (0.4 * sr)]) + std::fabs (r.left[static_cast<size_t> (0.4 * sr) + 20]) > 0.0f);
        CHECK (player.isPreviewingAudio());
        player.stopPreviewAudio();
        CHECK_FALSE (player.isPreviewingAudio());
        CHECK (render (player, 8).peak() == 0.0f);
    }

    SECTION ("The preview does not reach the master meter")
    {
        player.previewAudio (asset, 0.0, 1.0f);
        render (player, 20);
        CHECK (player.takeChannelPeak (0).left == 0.0f);
    }
}

#include "../../src/engine-juce/src/project/NoteExpression.h"

TEST_CASE ("Note expression messages round-trip and glide", "[player][expression]")
{
    using namespace engine::expression;
    std::uint8_t bytes[messageBytes];
    encode (bytes, Type::porta, 61, 64 - 12, 250);
    Message m;
    REQUIRE (decode (bytes, messageBytes, m));
    CHECK (m.type == Type::porta);
    CHECK (m.key == 61);
    CHECK (m.semitones() == -12);
    CHECK (m.value == 250);
    bytes[1] = 0x41;   // another manufacturer's message is not ours
    CHECK_FALSE (decode (bytes, messageBytes, m));

    Pending pending;
    CHECK (pending.store ({ Type::fine, 60, 64, 16383 }));
    CHECK (pending.store ({ Type::pan, 60, 64, 0 }));
    CHECK_FALSE (pending.store ({ Type::glide, 60, 76, 100 }));
    const auto next = pending.take (60);
    CHECK_THAT (next.fineSemitones, Catch::Matchers::WithinAbs (1.0, 1e-4));
    CHECK (next.pan == 0.0f);
    CHECK (pending.take (60).pan == 0.5f);   // taken once

    Glide g;
    g.start (-12.0f, 0.0f, 0.001f, 1000.0f);
    CHECK (g.advance());
    CHECK (g.semitones == 0.0f);
    CHECK_FALSE (g.advance());
    float l = 0.0f, r = 0.0f;
    panGains (0.5f, l, r);
    CHECK ((l == 1.0f && r == 1.0f));
    panGains (0.0f, l, r);
    CHECK ((l == 1.0f && r == 0.0f));
}

TEST_CASE ("Per-note pan and slides play on the sampler; songs without them are unchanged (ADR-0068)", "[player][sampler][expression]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-expr-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());
    const auto wav = writeConstantWav (folder, "second.wav", 1.0, 0.5f).getFullPathName().toStdString();

    model::Id pattern, track;
    auto song = samplerSong (pattern, track);
    const auto inst = song.addInstrument ("tone", model::InstrumentKind::sampler);
    song.findInstrument (inst)->sampler.file = wav;
    model::Note n;
    n.startBeat = 0.0;
    n.lengthBeats = 4.0;
    n.key = 60;
    song.addNote (pattern, inst, n);

    auto play = [] (const model::Project& p)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (p);
        player.play();
        return render (player, static_cast<int> (sr * 1.5 / block));
    };
    auto peakOf = [] (const std::vector<float>& ch, double fromSeconds, double toSeconds)
    {
        float p = 0.0f;
        for (auto i = static_cast<size_t> (fromSeconds * sr); i < static_cast<size_t> (toSeconds * sr) && i < ch.size(); ++i)
            p = std::max (p, std::fabs (ch[i]));
        return p;
    };

    const auto plain = play (song);
    CHECK (peakOf (plain.left, 0.1, 0.4) > 0.05f);
    CHECK (peakOf (plain.right, 0.1, 0.4) > 0.05f);
    CHECK (peakOf (plain.left, 0.7, 0.9) > 0.05f);   // the one-second file still plays

    // Hard left: the right side is silent.
    auto panned = song;
    panned.findPattern (pattern)->notes[inst][0].pan = 0.0f;
    const auto left = play (panned);
    CHECK (peakOf (left.left, 0.1, 0.4) > 0.05f);
    CHECK (peakOf (left.right, 0.1, 0.4) < 1.0e-4f);

    // A slide an octave up a quarter of a second in: the file plays twice as fast from there,
    // so it ends before 0.6 s; the slide note itself starts no voice.
    auto slid = song;
    model::Note slide;
    slide.startBeat = 0.5;
    slide.lengthBeats = 0.02;
    slide.key = 72;
    slide.slide = true;
    slid.addNote (pattern, inst, slide);
    const auto glide = play (slid);
    CHECK (peakOf (glide.left, 0.1, 0.2) > 0.05f);
    CHECK (peakOf (glide.left, 0.7, 0.9) < 1.0e-3f);

    // Fine pitch a semitone up: the file runs about 6% faster, so it is over by 0.97 s.
    auto fine = song;
    fine.findPattern (pattern)->notes[inst][0].finePitch = 1.0f;
    CHECK (peakOf (play (fine).left, 0.96, 0.99) < 1.0e-3f);
    CHECK (peakOf (plain.left, 0.96, 0.99) > 0.05f);
    folder.deleteRecursively();
}

// FL-style mixer (ADR-0069) ---------------------------------------------------------------
namespace
{
    /** Two audio tracks playing the same constant-level file from beat 1, on channels 1 and 2. */
    model::Project twoClipSong (const std::string& wav)
    {
        model::Project song;
        song.bpm = 120.0;
        song.loopEnabled = false;
        song.mixer.resize (1);
        for (int c = 1; c <= 2; ++c)
        {
            model::MixerChannel m;
            m.name = "Ch " + std::to_string (c);
            m.volume = 1.0f;
            song.mixer.push_back (m);
            const auto track = song.addTrack ("T" + std::to_string (c));
            song.findTrack (track)->mixerChannel = c;
            song.addAudioClip (track, wav, 1.0, 2.0);
        }
        song.mixer[0].volume = 1.0f;
        return song;
    }

    Render playSong (const model::Project& song, double seconds, engine::ProjectPlayer* keep = nullptr)
    {
        engine::ProjectPlayer local;
        auto& player = keep != nullptr ? *keep : local;
        player.prepare (sr, block);
        player.setProject (song);
        render (player, 4);   // faders settled
        player.setPlayheadBeat (0.0);
        player.play();
        return render (player, static_cast<int> (seconds * sr / block));
    }

    /** First sample at or above `level` (absolute), or -1. */
    int onset (const Render& r, float level)
    {
        for (size_t i = 0; i < r.left.size(); ++i)
            if (std::abs (r.left[i]) >= level)
                return static_cast<int> (i);
        return -1;
    }
}

TEST_CASE ("Plugin delay compensation lines a look-ahead channel up with a dry one", "[player][mixer][pdc]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-pdc-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());
    const auto wav = writeConstantWav (folder, "dc.wav", 2.0, 0.25f).getFullPathName().toStdString();

    auto song = twoClipSong (wav);
    song.mixer[2].invertPolarity = true;               // the two cancel exactly when they line up
    song.addEffect (1, "limiter");                     // look-ahead: latency, but no gain change at 0.25

    engine::ProjectPlayer player;
    const auto r = playSong (song, 1.0, &player);
    const auto latency = player.channelLatencySamples (1);
    CHECK (latency > 0);
    CHECK (player.channelLatencySamples (2) == 0);
    CHECK (player.outputLatencySamples() == latency);
    CHECK (r.finite());
    CHECK (r.peak() < 1.0e-3f);                        // compensated: nothing leaks through

    // Without the inverted twin the mix starts `latency` samples after the song's beat 1.
    song.mixer[2].muted = true;
    const auto alone = playSong (song, 1.0);
    CHECK (onset (alone, 0.1f) == Approx (static_cast<int> (0.5 * sr) + latency).margin (2));

    // Effects switched off: no latency, nothing to compensate, and the limiter does not run.
    song.mixer[2].muted = false;
    song.mixer[1].effectsOn = false;
    engine::ProjectPlayer off;
    CHECK (playSong (song, 1.0, &off).peak() < 1.0e-3f);
    CHECK (off.outputLatencySamples() == 0);
    folder.deleteRecursively();
}

TEST_CASE ("Delay compensation counts a plugin instrument's latency", "[player][mixer][pdc][plugins]")
{
    // Audit H5: plugin instruments that report latency were left out of delay compensation, so
    // they played late against everything else.
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-pdc-inst-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());
    const auto wav = writeConstantWav (folder, "dc.wav", 2.0, 0.25f).getFullPathName().toStdString();
    constexpr int synthLatency = 480;   // what MS Latency Synth reports (ClapTransportProbe.cpp)

    auto song = twoClipSong (wav);
    song.tracks.front().clips.clear();                 // channel 1: the synth only
    const auto inst = song.addInstrument ("Late", model::InstrumentKind::plugin, MS_TEST_CLAP_TRANSPORT_PROBE);
    song.findInstrument (inst)->mixerChannel = 1;
    const auto pattern = song.addPattern ("A");
    song.addNote (pattern, inst, { model::invalidId, 0.0, 2.0, 60, 1.0f });
    song.addPatternClip (song.tracks.front().id, pattern, 1.0);   // beat 1, like the audio clip

    engine::ProjectPlayer player;
    playSong (song, 0.1, &player);
    REQUIRE (player.instrumentPlugin (inst) != nullptr);
    CHECK (player.instrumentPlugin (inst)->info().latencySamples == synthLatency);
    CHECK (player.channelLatencySamples (1) == synthLatency);
    CHECK (player.channelLatencySamples (2) == 0);
    CHECK (player.outputLatencySamples() == synthLatency);
    CHECK_FALSE (player.latencyChanged());             // what it reported on loading is already counted

    // The synth sounds `synthLatency` late; the audio clip now waits for it.
    const auto start = static_cast<int> (0.5 * sr) + synthLatency;
    auto synthOnly = song;
    synthOnly.mixer[2].muted = true;
    CHECK (onset (playSong (synthOnly, 1.0), 0.1f) == Approx (start).margin (2));
    auto audioOnly = song;
    audioOnly.mixer[1].muted = true;
    CHECK (onset (playSong (audioOnly, 1.0), 0.1f) == Approx (start).margin (2));

    // Without the synth nothing waits.
    auto plain = audioOnly;
    plain.instruments.clear();
    engine::ProjectPlayer none;
    CHECK (onset (playSong (plain, 1.0, &none), 0.1f) == Approx (static_cast<int> (0.5 * sr)).margin (2));
    CHECK (none.outputLatencySamples() == 0);
    folder.deleteRecursively();
}

TEST_CASE ("A plugin effect hears its sidechain key", "[player][mixer][plugins]")
{
    // Audit H6: only built-in effects got the key; plugin effects heard silence on their key input.
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-key-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());
    const auto wav = writeConstantWav (folder, "dc.wav", 2.0, 0.25f).getFullPathName().toStdString();

    auto song = twoClipSong (wav);
    song.mixer[2].muted = true;                        // the key is processed but not heard
    const auto fx = song.addEffect (1, "plugin", MS_TEST_CLAP_TRANSPORT_PROBE);   // out = in + key

    engine::ProjectPlayer player;
    const auto unkeyed = playSong (song, 1.0, &player);
    REQUIRE (player.effectPlugin (fx) != nullptr);
    CHECK (player.effectPlugin (fx)->info().hasSidechainInput);
    CHECK (std::abs (unkeyed.left[static_cast<size_t> (0.75 * sr)]) == Approx (0.25).margin (0.01));

    song.findEffect (fx)->sidechain = 2;
    const auto keyed = playSong (song, 1.0);
    CHECK (std::abs (keyed.left[static_cast<size_t> (0.75 * sr)]) == Approx (0.5).margin (0.01));
    CHECK (std::abs (keyed.left[static_cast<size_t> (0.25 * sr)]) < 1.0e-4f);   // before either clip
    folder.deleteRecursively();
}

TEST_CASE ("Track delay shifts a channel, and the channel EQ and stereo tools run", "[player][mixer]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-delay-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());
    const auto wav = writeConstantWav (folder, "dc.wav", 2.0, 0.25f).getFullPathName().toStdString();

    auto song = twoClipSong (wav);
    song.mixer[2].muted = true;
    const auto plain = onset (playSong (song, 1.0), 0.1f);
    CHECK (plain == Approx (static_cast<int> (0.5 * sr)).margin (2));

    song.mixer[1].delayMs = 10.0f;
    engine::ProjectPlayer player;
    const auto delayed = playSong (song, 1.0, &player);
    CHECK (onset (delayed, 0.1f) == Approx (plain + 480).margin (2));
    CHECK (player.outputLatencySamples() == 0);       // track delay is not compensated away

    // A low shelf boost lifts a constant (0 Hz) signal by its gain once it settles.
    song.mixer[1].delayMs = 0.0f;
    song.mixer[1].eq.lowGain = 6.0f;
    const auto boosted = playSong (song, 1.5);
    CHECK (std::abs (boosted.left[static_cast<size_t> (1.4 * sr)]) == Approx (0.25 * 1.995).margin (0.01));

    // Polarity flips the signal; full separation toward mono leaves a mono source alone.
    song.mixer[1].eq = {};
    song.mixer[1].invertPolarity = true;
    song.mixer[1].separation = 1.0f;
    const auto flipped = playSong (song, 1.0);
    CHECK (flipped.left[static_cast<size_t> (0.8 * sr)] < -0.1f);
    CHECK (flipped.left[static_cast<size_t> (0.8 * sr)] == Approx (flipped.right[static_cast<size_t> (0.8 * sr)]));
    folder.deleteRecursively();
}

TEST_CASE ("The score log keeps every live note with its instrument and sample time, stopped or playing", "[player][midi]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    model::Project song;
    const auto synth = song.addInstrument ("Keys", model::InstrumentKind::synth);
    player.setProject (song);
    player.setLiveInstrument (synth);

    auto feed = [&player] (std::initializer_list<juce::MidiMessage> messages, int at)
    {
        juce::MidiBuffer live;
        for (const auto& m : messages)
            live.addEvent (m, at);
        std::vector<float> l (block), r (block);
        float* outs[2] { l.data(), r.data() };
        player.process (outs, 2, block, live);
    };

    feed ({ juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), juce::MidiMessage::controllerEvent (1, 1, 20) }, 10);
    feed ({}, 0);
    feed ({ juce::MidiMessage::noteOff (1, 60) }, 5);
    std::vector<engine::ProjectPlayer::LoggedMidi> got;
    player.takeLoggedMidi (got);
    REQUIRE (got.size() == 2);   // controllers are not part of the score
    CHECK (got[0].instrument == synth);
    CHECK (got[0].data[1] == 60);
    CHECK (got[0].sample == 10);
    CHECK ((got[1].data[0] & 0xf0) == 0x80);
    CHECK (got[1].sample == static_cast<std::uint64_t> (2 * block + 5));
}

TEST_CASE ("Song transpose moves pitched instruments only (ADR-0074)", "[player][transpose]")
{
    auto song = model::Project::createDemo();
    song.mixer[0].effects.clear();
    for (auto& ch : song.mixer)
        ch.sends.clear();
    auto play = [] (const model::Project& p)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (p);
        player.play();
        return render (player, static_cast<int> (sr * 2.0 / block));
    };
    const auto same = [] (const Render& a, const Render& b)
    {
        for (size_t i = 0; i < a.left.size(); ++i)
            if (a.left[i] != b.left[i] || a.right[i] != b.right[i])
                return false;
        return true;
    };

    auto up = song;
    up.transpose = 5;
    const auto plain = play (song);
    REQUIRE (plain.peak() > 0.01f);
    CHECK_FALSE (same (plain, play (up)));

    // Drums alone sound the same at any transpose.
    auto drums = song;
    for (auto& pattern : drums.patterns)
    {
        for (auto it = pattern.notes.begin(); it != pattern.notes.end();)
            it = model::scale::isPitched (drums, it->first) ? pattern.notes.erase (it) : std::next (it);
        for (auto it = pattern.steps.begin(); it != pattern.steps.end();)
            it = model::scale::isPitched (drums, it->first) ? pattern.steps.erase (it) : std::next (it);
    }
    auto drumsUp = drums;
    drumsUp.transpose = 5;
    const auto d = play (drums);
    REQUIRE (d.peak() > 0.01f);
    CHECK (same (d, play (drumsUp)));
}

TEST_CASE ("Main swing plays every second rack step late, by the channel's swing mix (ADR-0075)", "[player][swing]")
{
    model::Project song;
    song.bpm = 120.0;   // a step is 0.125 s
    song.loopEnabled = false;
    const auto kick = song.addInstrument ("Kick", model::InstrumentKind::kick);
    const auto pat = song.addPattern ("Beat");
    song.toggleStep (pat, kick, 1);   // the second step: the one swing moves
    const auto track = song.addTrack ("Drums", model::TrackKind::midi);
    song.addPatternClip (track, pat, 0.0);

    const auto straight = onset (playSong (song, 0.5), 0.01f);
    CHECK (straight == Approx (0.125 * sr).margin (0.003 * sr));

    song.swing = 1.0;   // half a step late: 0.0625 s
    const auto swung = onset (playSong (song, 0.5), 0.01f);
    CHECK (swung - straight == Approx (0.0625 * sr).margin (2));

    song.findInstrument (kick)->swingMix = 0.5f;
    CHECK (onset (playSong (song, 0.5), 0.01f) - straight == Approx (0.03125 * sr).margin (2));

    song.findInstrument (kick)->swingMix = 0.0f;
    CHECK (onset (playSong (song, 0.5), 0.01f) == Approx (straight).margin (2));

    // The first step never moves.
    song.findInstrument (kick)->swingMix = 1.0f;
    song.toggleStep (pat, kick, 1);
    song.toggleStep (pat, kick, 0);
    CHECK (onset (playSong (song, 0.5), 0.01f) < static_cast<int> (0.003 * sr));
}

TEST_CASE ("Articulation maps move a plugin's notes by their timing offset (ADR-0106)", "[player][plugins][articulation]")
{
    const juce::ScopedJuceInitialiser_GUI juce;

    // A4 at beat 1, asking for a technique that speaks 250 ms late (half a beat at 120 BPM).
    auto song = pluginSong ({});
    song.mixer[0].effects.clear();
    song.loopEnabled = false;
    auto& pattern = song.patterns.back();
    auto& notes = pattern.notes.begin()->second;
    notes.front().startBeat = 1.0;
    notes.front().articulation = "test.slow";

    auto onsetSeconds = [] (const model::Project& p)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (p);
        player.play();
        const auto r = render (player, static_cast<int> (1.0 * sr / block));
        for (size_t i = 0; i < r.left.size(); ++i)
            if (std::fabs (r.left[i]) > 0.01f)
                return static_cast<double> (i) / sr;
        return -1.0;
    };
    const auto plain = onsetSeconds (song);
    REQUIRE (plain == Catch::Approx (0.5).margin (0.01));   // no map: the note starts on beat 1

    model::articulation::Map map;
    map.name = "Test";
    map.groups = { { "technique", true } };
    model::articulation::Articulation slow;
    slow.id = "test.slow";
    slow.group = "technique";
    slow.timingOffsetMs = -250.0;
    slow.on = { { model::articulation::Step::Kind::cc, 32, 20 } };
    map.articulations = { slow };
    song.instruments.back().articulationMap = map;
    CHECK (onsetSeconds (song) == Catch::Approx (0.25).margin (0.01));
}

TEST_CASE ("P2-3: Bar-1 negative articulation timing offset adds PDC lookahead for companion tracks", "[player][plugins][articulation][p2-3]")
{
    const juce::ScopedJuceInitialiser_GUI juce;

    auto song = pluginSong ({});
    song.mixer[0].effects.clear();
    song.loopEnabled = false;
    if (song.mixer.size() < 3)
        song.mixer.resize (3);

    const int pluginCh = song.instruments.back().mixerChannel;
    REQUIRE (pluginCh > 0);
    auto& pattern = song.patterns.back();
    auto& notes = pattern.notes.begin()->second;
    notes.front().startBeat = 0.0;
    notes.front().articulation = "test.legato";

    model::articulation::Map map;
    map.name = "Test";
    map.groups = { { "technique", true } };
    model::articulation::Articulation legato;
    legato.id = "test.legato";
    legato.group = "technique";
    legato.timingOffsetMs = -100.0;
    legato.on = { { model::articulation::Step::Kind::cc, 32, 10 } };
    map.articulations = { legato };
    song.instruments.back().articulationMap = map;

    engine::ProjectPlayer player;
    player.prepare (sr, block);
    player.setProject (song);

    const int expectedSamples = static_cast<int> (std::llround (0.100 * sr));
    CHECK (player.channelLatencySamples (pluginCh) >= expectedSamples - 2);
    CHECK (player.outputLatencySamples() >= expectedSamples - 2);

    // Moving the note to beat 1.0 (500 ms headroom at 120 BPM) needs zero bar-1 pre-roll.
    notes.front().startBeat = 1.0;
    player.setProject (song);
    CHECK (player.channelLatencySamples (pluginCh) == 0);
    CHECK (player.outputLatencySamples() == 0);
}

TEST_CASE ("A live note lands at its own sample when a tempo change cuts the block", "[player][midi]")
{
    // Audit M2: a block cut at a tempo change gave the live MIDI to its first part only, so a
    // note later in the block was squeezed to the end of that part, early and off the grid.
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    model::Project song;
    song.mixer[0].effects.clear();
    const auto synth = song.addInstrument ("Keys", model::InstrumentKind::synth);
    song.tempoPoints = { { 0.25, 90.0 } };   // at 120 BPM, beat 0.25 is sample 6000: block 23 is cut at 112
    player.setProject (song);
    player.setLiveInstrument (synth);
    player.play();

    constexpr int cutBlock = 6000 / block, noteAt = 200;
    REQUIRE (cutBlock * block + 112 == 6000);
    std::vector<float> l (block), r (block);
    float* outs[2] { l.data(), r.data() };
    int first = -1;
    for (int b = 0; b < cutBlock + 4 && first < 0; ++b)
    {
        juce::MidiBuffer live;
        if (b == cutBlock)
            live.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110), noteAt);
        player.process (outs, 2, block, live);
        for (int i = 0; i < block && first < 0; ++i)
            if (std::fabs (l[static_cast<size_t> (i)]) > 1.0e-6f)
                first = b * block + i;
    }
    CHECK (first == cutBlock * block + noteAt);
}

TEST_CASE ("The player reports how much decoded audio the song holds", "[player][memory]")
{
    // Audit M1: every audio file is held whole in memory; the transport bar shows the total.
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-audio-memory-test");
    folder.createDirectory();
    const auto file = folder.getChildFile ("one-second.wav");
    {
        juce::AudioBuffer<float> one (2, 48000);
        one.clear();
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (16));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (one, 0, one.getNumSamples()));
    }

    engine::ProjectPlayer player;
    player.prepare (sr, block);
    CHECK (player.audioMemoryBytes() == 0);

    model::Project song;
    const auto track = song.addTrack ("Audio");
    song.addAudioClip (track, file.getFullPathName().toStdString(), 0.0, 2.0);
    player.setProject (song);
    // 48000 frames x 2 channels x 4 bytes, plus the waveform overview.
    CHECK (player.audioMemoryBytes() >= 48000 * 2 * 4);
    CHECK (player.audioMemoryBytes() < 48000 * 2 * 4 + 4096);

    song.findTrack (track)->clips.clear();
    player.setProject (song);
    CHECK (player.audioMemoryBytes() == 0);
    folder.deleteRecursively();
}

TEST_CASE ("A long file plays from disk exactly as it plays from memory", "[player][memory][streaming][threads]")
{
    // Audit M1, ADR-0120: files longer than the threshold are decoded to mapped cache files.
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-streaming-test");
    folder.deleteRecursively();
    folder.createDirectory();
    const auto file = folder.getChildFile ("two-seconds.wav");
    {
        juce::AudioBuffer<float> audio (2, 96000);
        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            audio.setSample (0, i, 0.5f * std::sin (0.031f * static_cast<float> (i)));
            audio.setSample (1, i, 0.25f * std::sin (0.017f * static_cast<float> (i)));
        }
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (24));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
    }

    model::Project song;
    song.mixer[0].effects.clear();
    const auto track = song.addTrack ("Audio");
    song.addAudioClip (track, file.getFullPathName().toStdString(), 0.5, 3.0);

    auto play = [&song] (double threshold, std::int64_t& streamed, std::int64_t& inMemory)
    {
        engine::ProjectPlayer player;
        player.setStreamingThresholdSeconds (threshold);
        player.setStreamingCacheFolder (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-streaming-test").getChildFile ("cache"));
        player.prepare (sr, block);
        player.setProject (song);
        streamed = player.audioStreamedBytes();
        inMemory = player.audioMemoryBytes();
        player.play();
        return render (player, static_cast<int> (sr * 2.5 / block));
    };
    std::int64_t streamed = 0, inMemory = 0;
    const auto memory = play (1000.0, streamed, inMemory);
    CHECK (streamed == 0);
    CHECK (inMemory >= 96000 * 2 * 4);
    const auto disk = play (1.0, streamed, inMemory);
    CHECK (streamed == 96000 * 2 * 4);
    CHECK (inMemory < 4096);   // only the waveform overview

    REQUIRE (memory.left.size() == disk.left.size());
    bool same = true, sound = false;
    for (size_t i = 0; i < memory.left.size(); ++i)
    {
        same = same && memory.left[i] == disk.left[i] && memory.right[i] == disk.right[i];
        sound = sound || std::fabs (disk.left[i]) > 0.1f;
    }
    CHECK (sound);
    CHECK (same);
    folder.deleteRecursively();
}

TEST_CASE ("The disk cache files go when the song lets go of them", "[player][memory][streaming][threads]")
{
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-streaming-cache-test");
    folder.deleteRecursively();
    folder.createDirectory();
    const auto file = folder.getChildFile ("long.wav");
    {
        juce::AudioBuffer<float> audio (1, 48000 * 2);
        audio.clear();
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (16));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
    }
    // A folder of its own: ctest runs other tests that stream at the same time.
    const auto cache = folder.getChildFile ("cache");
    auto cached = [&cache] { return cache.findChildFiles (juce::File::findFiles, false, "*.f32").size(); };
    const auto before = 0;

    engine::ProjectPlayer player;
    player.setStreamingThresholdSeconds (1.0);
    player.setStreamingCacheFolder (cache);
    player.prepare (sr, block);
    model::Project song;
    const auto track = song.addTrack ("Audio");
    song.addAudioClip (track, file.getFullPathName().toStdString(), 0.0, 4.0);
    player.setProject (song);
    CHECK (cached() == before + 1);   // one file per channel (a mono file)
    song.findTrack (track)->clips.clear();
    player.setProject (song);
    for (int i = 0; i < 2; ++i)
        player.process (nullptr, 0, 0, juce::MidiBuffer());   // two blocks later, retired snapshots may go
    player.setProject (song);
    // The read-ahead thread may hold the last copy for a moment.
    for (int i = 0; i < 100 && cached() != before; ++i)
        juce::Thread::sleep (10);
    CHECK (cached() == before);
    folder.deleteRecursively();
}

TEST_CASE ("ProjectPlayer stays small on the stack and plays the final sample of a clip", "[player]")
{
    CHECK (sizeof (engine::ProjectPlayer) < 150000);

    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-final-sample-test");
    folder.deleteRecursively();
    folder.createDirectory();
    const auto file = folder.getChildFile ("last.wav");
    constexpr int frames = 1024;
    {
        juce::AudioBuffer<float> audio (1, frames);
        audio.clear();
        audio.setSample (0, frames - 1, 0.75f);
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (1).withBitsPerSample (32).withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, frames));
    }

    auto player = std::make_unique<engine::ProjectPlayer>();
    player->prepare (sr, block);
    model::Project song;
    song.bpm = 120.0;
    const auto track = song.addTrack ("Audio");
    song.mixer[0].volume = 1.0f;
    song.addAudioClip (track, file.getFullPathName().toStdString(), 0.0, static_cast<double> (frames) / sr * 2.0);
    player->setProject (song);
    player->play();

    std::vector<float> outL (frames, 0.0f), outR (frames, 0.0f);
    for (int off = 0; off < frames; off += block)
    {
        float* outs[2] { outL.data() + off, outR.data() + off };
        player->process (outs, 2, block, juce::MidiBuffer());
    }
    CHECK (outL[frames - 1] == Catch::Approx (0.75f).margin (1.0e-5f));
    folder.deleteRecursively();
}

TEST_CASE ("Sidechain delay compensation aligns a keyed compressor behind linear-phase inserts (ADR-0126)", "[player][mixer][pdc]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-sc-pdc-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());

    // Target stem: steady 0.5 DC tone for 2.0 s; Key stem: 0.8 burst from 0.50 s to 0.70 s.
    const auto toneWav = writeConstantWav (folder, "tone.wav", 2.0, 0.5f).getFullPathName().toStdString();
    const auto keyFile = folder.getChildFile ("key.wav");
    {
        const int frames = static_cast<int> (2.0 * sr);
        juce::AudioBuffer<float> buf (2, frames);
        buf.clear();
        const int b0 = static_cast<int> (0.5 * sr), b1 = static_cast<int> (0.7 * sr);
        for (int i = b0; i < b1; ++i)
        {
            buf.setSample (0, i, 0.8f);
            buf.setSample (1, i, 0.8f);
        }
        std::unique_ptr<juce::OutputStream> stream = keyFile.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat fmt;
        auto writer = fmt.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, frames));
    }
    const auto keyWav = keyFile.getFullPathName().toStdString();

    auto makeSong = [&]
    {
        model::Project s;
        s.bpm = 120.0;
        s.mixer.resize (3);
        s.mixer[0].volume = 1.0f;
        s.mixer[1].volume = 1.0f;
        s.mixer[2].volume = 1.0f;
        s.mixer[2].muted = true;   // silent key
        const auto t1 = s.addTrack ("Target", model::TrackKind::audio);
        const auto t2 = s.addTrack ("Key", model::TrackKind::audio);
        s.findTrack (t1)->mixerChannel = 1;
        s.findTrack (t2)->mixerChannel = 2;
        s.addAudioClip (t1, toneWav, 0.0, 4.0);
        s.addAudioClip (t2, keyWav, 0.0, 4.0);
        return s;
    };

    auto duckingOnset = [] (const Render& r) -> int
    {
        for (size_t i = static_cast<size_t> (0.25 * sr); i < r.left.size(); ++i)
            if (std::abs (r.left[i]) < 0.35f)
                return static_cast<int> (i);
        return -1;
    };

    SECTION ("Linear-phase EQ ahead of sidechain compressor on target delays the key tap")
    {
        auto song = makeSong();
        const auto eq = song.addEffect (1, "studioEq");
        song.findEffect (eq)->params["linearPhase"] = 1.0f;
        const auto comp = song.addEffect (1, "compressor");
        auto& c = *song.findEffect (comp);
        c.params["threshold"] = -30.0f;
        c.params["ratio"] = 20.0f;
        c.params["attack"] = 0.5f;
        c.params["release"] = 20.0f;
        c.sidechain = 2;

        engine::ProjectPlayer player;
        const auto r = playSong (song, 1.2, &player);
        const auto lat = player.channelLatencySamples (1);
        REQUIRE (lat >= 4000);
        CHECK (player.outputLatencySamples() == lat);

        const int expected = static_cast<int> (0.5 * sr) + lat;
        const int actual = duckingOnset (r);
        INFO ("expected=" << expected << ", actual=" << actual << ", lat=" << lat);
        CHECK (actual == Approx (expected).margin (128));
    }

    SECTION ("Linear-phase EQ on key channel delays target input so key and target meet in time")
    {
        auto song = makeSong();
        const auto eq = song.addEffect (2, "studioEq");
        song.findEffect (eq)->params["linearPhase"] = 1.0f;
        const auto comp = song.addEffect (1, "compressor");
        auto& c = *song.findEffect (comp);
        c.params["threshold"] = -30.0f;
        c.params["ratio"] = 20.0f;
        c.params["attack"] = 0.5f;
        c.params["release"] = 20.0f;
        c.sidechain = 2;

        engine::ProjectPlayer player;
        const auto r = playSong (song, 1.2, &player);
        const auto lat = player.channelLatencySamples (2);
        REQUIRE (lat >= 4000);
        CHECK (player.outputLatencySamples() == lat);

        const int expected = static_cast<int> (0.5 * sr) + lat;
        const int actual = duckingOnset (r);
        INFO ("expected=" << expected << ", actual=" << actual << ", lat=" << lat);
        CHECK (actual == Approx (expected).margin (128));
    }

    folder.deleteRecursively();
}

TEST_CASE ("Bypass toggling, pre-fader mute, and transport loop wraps are click-free (ADR-0126)", "[player][declick]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-declick-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());
    const auto dcWav = writeConstantWav (folder, "dc.wav", 4.0, 0.5f).getFullPathName().toStdString();

    auto runBlocks = [] (engine::ProjectPlayer& player, int blocks, std::vector<float>& out)
    {
        std::vector<float> l (static_cast<size_t> (block)), r (static_cast<size_t> (block));
        float* ptrs[2] { l.data(), r.data() };
        for (int b = 0; b < blocks; ++b)
        {
            std::fill (l.begin(), l.end(), 0.0f);
            std::fill (r.begin(), r.end(), 0.0f);
            player.process (ptrs, 2, block, juce::MidiBuffer());
            out.insert (out.end(), l.begin(), l.end());
        }
    };
    auto maxJump = [] (const std::vector<float>& v, size_t from, size_t to) -> float
    {
        float best = 0.0f;
        for (size_t i = std::max<size_t> (1, from); i < std::min (v.size(), to); ++i)
            best = std::max (best, std::abs (v[i] - v[i - 1]));
        return best;
    };

    SECTION ("Insert bypass toggle crossfades smoothly without a step discontinuity")
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (2);
        song.mixer[0].volume = 1.0f;
        song.mixer[1].volume = 1.0f;
        const auto t = song.addTrack ("Audio", model::TrackKind::audio);
        song.findTrack (t)->mixerChannel = 1;
        song.addAudioClip (t, dcWav, 0.0, 8.0);
        const auto fx = song.addEffect (1, "studioEq");
        song.findEffect (fx)->params["output"] = -12.0f;   // wet ~0.125 vs dry 0.50

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();

        std::vector<float> out;
        runBlocks (player, 6, out);
        const auto toggleOff = out.size();
        CHECK (out.back() == Approx (0.125f).margin (0.02f));

        song.findEffect (fx)->bypassed = true;
        player.setProject (song);
        runBlocks (player, 6, out);
        const auto toggleOn = out.size();
        CHECK (out.back() == Approx (0.5f).margin (0.01f));

        song.findEffect (fx)->bypassed = false;
        player.setProject (song);
        runBlocks (player, 6, out);
        CHECK (out.back() == Approx (0.125f).margin (0.02f));

        const float jumpOff = maxJump (out, toggleOff - 2, toggleOff + 1024);
        const float jumpOn = maxJump (out, toggleOn - 2, toggleOn + 1024);
        INFO ("jumpOff=" << jumpOff << ", jumpOn=" << jumpOn);
        CHECK (jumpOff < 0.005f);   // < -46 dBFS
        CHECK (jumpOn < 0.005f);
    }

    SECTION ("Pre-fader send mute ramps smoothly instead of hard-cutting")
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (3);
        song.mixer[0].volume = 1.0f;
        song.mixer[1].volume = 0.0f;   // only the pre-fader send feeds the mix
        song.mixer[2].volume = 1.0f;
        song.mixer[1].sends.push_back ({ 2, 1.0f, true });
        const auto t = song.addTrack ("Audio", model::TrackKind::audio);
        song.findTrack (t)->mixerChannel = 1;
        song.addAudioClip (t, dcWav, 0.0, 8.0);

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();

        std::vector<float> out;
        runBlocks (player, 6, out);
        const auto muteAt = out.size();
        CHECK (out.back() == Approx (0.5f).margin (0.01f));

        song.mixer[1].muted = true;
        player.setProject (song);
        runBlocks (player, 6, out);
        const auto unmuteAt = out.size();
        CHECK (out.back() == Approx (0.0f).margin (1.0e-5f));

        song.mixer[1].muted = false;
        player.setProject (song);
        runBlocks (player, 6, out);
        CHECK (out.back() == Approx (0.5f).margin (0.01f));

        const float jumpMute = maxJump (out, muteAt - 2, muteAt + 1024);
        const float jumpUnmute = maxJump (out, unmuteAt - 2, unmuteAt + 1024);
        INFO ("jumpMute=" << jumpMute << ", jumpUnmute=" << jumpUnmute);
        CHECK (jumpMute < 0.005f);
        CHECK (jumpUnmute < 0.005f);
    }

    SECTION ("Transport loop wrap crossfades continuous audio stems without a click")
    {
        // Write a 217 Hz sine wave whose phase flips across the 0.5 s loop boundary.
        const auto sineFile = folder.getChildFile ("sine.wav");
        {
            const int frames = static_cast<int> (4.0 * sr);
            juce::AudioBuffer<float> buf (2, frames);
            for (int i = 0; i < frames; ++i)
            {
                const float s = 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi * 217.0f * static_cast<float> (i) / static_cast<float> (sr));
                buf.setSample (0, i, s);
                buf.setSample (1, i, s);
            }
            std::unique_ptr<juce::OutputStream> stream = sineFile.createOutputStream();
            REQUIRE (stream != nullptr);
            juce::WavAudioFormat fmt;
            auto writer = fmt.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (32)
                                                           .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
            REQUIRE (writer != nullptr);
            REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, frames));
        }

        model::Project song;
        song.bpm = 120.0;
        song.loopEnabled = true;
        song.loopStartBeat = 1.0;
        song.loopEndBeat = 2.0;   // 0.5 s loop (108.5 cycles of 217 Hz -> worst-case 180-degree phase flip!)
        song.mixer.resize (2);
        song.mixer[0].volume = 1.0f;
        song.mixer[1].volume = 1.0f;
        const auto t = song.addTrack ("Tone", model::TrackKind::audio);
        song.findTrack (t)->mixerChannel = 1;
        song.addAudioClip (t, sineFile.getFullPathName().toStdString(), 0.0, 8.0);

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.setPlayheadBeat (1.0);
        player.play();

        std::vector<float> out;
        runBlocks (player, 120, out);   // ~1.39 s -> crosses at least 2 loop wraps

        // Natural peak slope of 0.5 * sin(2*pi*217*t) at 44.1 kHz is ~0.0155 per sample.
        // Without crossfade, the 180-degree flip produces a jump > 0.35; with crossfade it stays near natural slope.
        const float worstJump = maxJump (out, 64, out.size());
        INFO ("worstJump across 180-deg loop wraps = " << worstJump);
        CHECK (worstJump < 0.03f);
    }

    folder.deleteRecursively();
}

TEST_CASE ("AudioAsset populates per-channel and mono min/max/RMS peaks for RAM and disk-streamed audio (ADR-0129)", "[engine][waveform]")
{
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ms-peaks-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
    REQUIRE (folder.createDirectory());

    const auto wavFile = folder.getChildFile ("asym_stereo.wav");
    constexpr double sr = 48000.0;
    constexpr int frames = 4096;
    {
        juce::AudioBuffer<float> buf (2, frames);
        for (int i = 0; i < frames; ++i)
        {
            // Left: +/- 0.8 square wave (lo=-0.8, hi=+0.8, rms=0.8); Right: constant +0.25 (lo=0, hi=+0.25, rms=0.25)
            buf.setSample (0, i, (i & 1) == 0 ? 0.8f : -0.8f);
            buf.setSample (1, i, 0.25f);
        }
        std::unique_ptr<juce::OutputStream> stream = wavFile.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat fmt;
        auto writer = fmt.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, frames));
    }

    auto verifyPeaks = [] (const engine::AudioAsset& asset)
    {
        const size_t expected = static_cast<size_t> (frames / engine::AudioAsset::framesPerPeak);
        REQUIRE (asset.channelPeaks[0].size() == expected);
        REQUIRE (asset.channelPeaks[1].size() == expected);

        const auto& l = asset.channelPeaks[0][0];
        const auto& r = asset.channelPeaks[1][0];

        CHECK (l.lo() == Catch::Approx (-0.8f).margin (0.01f));
        CHECK (l.hi() == Catch::Approx (0.8f).margin (0.01f));
        CHECK (l.rms() == Catch::Approx (0.8f).margin (0.01f));

        CHECK (r.lo() == Catch::Approx (0.0f).margin (0.01f));
        CHECK (r.hi() == Catch::Approx (0.25f).margin (0.01f));
        CHECK (r.rms() == Catch::Approx (0.25f).margin (0.01f));

        // Hot sample above 0 dBFS preserves overload flag (> 1.0)
        const auto hot = engine::AudioAsset::PeakStats::pack (-0.5f, 1.35f, 0.7f);
        CHECK (hot.hi() > 1.0f);
    };

    SECTION ("RAM-loaded audio asset")
    {
        engine::ProjectPlayer player;
        const auto asset = player.loadAudio (wavFile.getFullPathName().toStdString());
        REQUIRE (asset != nullptr);
        CHECK (asset->streamedBytes == 0);
        verifyPeaks (*asset);
    }

    SECTION ("Disk-streamed audio asset (ADR-0120)")
    {
        engine::ProjectPlayer player;
        const auto cacheDir = folder.getChildFile ("stream-cache");
        REQUIRE (cacheDir.createDirectory());
        player.setStreamingCacheFolder (cacheDir);
        player.setStreamingThresholdSeconds (0.01);
        const auto asset = player.loadAudio (wavFile.getFullPathName().toStdString());
        REQUIRE (asset != nullptr);
        CHECK (asset->streamedBytes > 0);
        verifyPeaks (*asset);
    }

    folder.deleteRecursively();
}

TEST_CASE ("F07 Mr Amp User IR A/B loads WAV off the audio thread, reports missing IR, and relinks cleanly", "[player][mrAmp][f07]")
{
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-f07-ir-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());

    auto writeImpulseWav = [&folder] (const juce::String& name, int impulseAt, double wavSr)
    {
        const auto f = folder.getChildFile (name);
        juce::AudioBuffer<float> buf (1, 256);
        buf.clear();
        buf.setSample (0, impulseAt, 1.0f);
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> out = f.createOutputStream();
        REQUIRE (out != nullptr);
        auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions {}.withSampleRate (wavSr).withNumChannels (1).withBitsPerSample (24));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples()));
        return f;
    };

    const auto irA = writeImpulseWav ("ir_a.wav", 4, 48000.0);
    const auto irB = writeImpulseWav ("ir_b_shifted.wav", 18, 48000.0);

    model::Project song;
    song.mixer.emplace_back();
    song.mixer.back().name = "Guitar";
    const int ch = static_cast<int> (song.mixer.size()) - 1;
    const auto ampId = song.addEffect (ch, "mrAmp");
    auto* amp = song.findEffect (ampId);
    REQUIRE (amp != nullptr);
    amp->params["cabMode"] = 1.0f;
    amp->params["irBlend"] = 0.5f;
    amp->params["irAlign"] = 1.0f;
    amp->irPathA = folder.getChildFile ("missing_ir_a.wav").getFullPathName().toStdString();
    amp->irPathB = irB.getFullPathName().toStdString();

    engine::ProjectPlayer player;
    player.prepare (48000.0, 256);
    player.setProject (song);

    // Missing Slot A is reported cleanly and does not crash or prevent playback.
    const auto problems = player.problems();
    bool reportedMissing = false;
    for (const auto& p : problems)
        if (p.find ("User IR A is missing") != std::string::npos)
            reportedMissing = true;
    CHECK (reportedMissing);
    const auto* running = player.builtInEffect (ampId);
    REQUIRE (running != nullptr);
    auto info = dsp::mrAmp::installedBankInfo (*running);
    CHECK (! info.hasA);
    CHECK (info.hasB);

    // Render audio while missing -> stays finite and safe.
    player.play();
    const auto safeRender = render (player, 4);
    for (float s : safeRender.left)
        CHECK (std::isfinite (s));

    // Relink Slot A to valid WAV -> off-audio-thread preparation aligns shifted Slot B (+14 smp) immediately!
    amp->irPathA = irA.getFullPathName().toStdString();
    player.setProject (song);
    CHECK (player.problems().empty());
    info = dsp::mrAmp::installedBankInfo (*running);
    CHECK (info.hasA);
    CHECK (info.hasB);
    CHECK (info.alignmentShiftSamples == 14);

    folder.deleteRecursively();
}

TEST_CASE ("Mr MUComp external sidechain bus, disconnected fallback, automation and bypass in ProjectPlayer", "[player][mucomp]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ms-mucomp-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());

    // Create two continuous sine WAVs: quiet main (-26 dBFS, amp 0.05) and loud sidechain key (-2 dBFS, amp 0.8)
    auto writeSineWav = [&folder] (const juce::String& name, float amp, double freqHz)
    {
        const auto f = folder.getChildFile (name);
        const int frames = static_cast<int> (sr * 1.5);
        juce::AudioBuffer<float> buf (2, frames);
        for (int i = 0; i < frames; ++i)
        {
            const float s = amp * static_cast<float> (std::sin (2.0 * juce::MathConstants<double>::pi * freqHz * static_cast<double> (i) / sr));
            buf.setSample (0, i, s);
            buf.setSample (1, i, s);
        }
        std::unique_ptr<juce::OutputStream> out = f.createOutputStream();
        REQUIRE (out != nullptr);
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions{}
                                                    .withSampleRate (sr).withNumChannels (2).withBitsPerSample (32)
                                                    .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, frames));
        return f;
    };

    const auto mainWav = writeSineWav ("main_quiet.wav", 0.05f, 440.0);
    const auto loudWav = writeSineWav ("main_loud.wav", 0.65f, 440.0);
    const auto keyWav  = writeSineWav ("sc_key.wav", 0.80f, 1000.0);

    auto makeSong = [] (const juce::File& ch1Wav, const juce::File& ch2Wav, bool routeKeyToMaster)
    {
        model::Project song;
        song.instruments.clear();
        song.patterns.clear();
        song.tracks.clear();
        song.mixer.resize (3); // 0=Master, 1=Main, 2=Key
        song.mixer[0].volume = 1.0f;
        song.mixer[0].effects.clear();
        song.mixer[1].name = "Main";
        song.mixer[1].volume = 1.0f;
        song.mixer[2].name = "Key";
        song.mixer[2].volume = 1.0f;
        song.mixer[2].directOut = routeKeyToMaster ? 0 : -1; // silent on master, still feeds sidechain tap
        song.bpm = 120.0;
        song.loopEnabled = false;

        const auto t1 = song.addTrack ("Main", model::TrackKind::audio);
        song.findTrack (t1)->mixerChannel = 1;
        song.addAudioClip (t1, ch1Wav.getFullPathName().toStdString(), 0.0, 3.0);

        const auto t2 = song.addTrack ("Key", model::TrackKind::audio);
        song.findTrack (t2)->mixerChannel = 2;
        song.addAudioClip (t2, ch2Wav.getFullPathName().toStdString(), 0.0, 3.0);
        return song;
    };

    auto measureRmsLate = [] (const Render& r)
    {
        double sum = 0.0;
        const size_t from = r.left.size() / 2;
        const size_t count = r.left.size() - from;
        for (size_t i = from; i < r.left.size(); ++i)
            sum += static_cast<double> (r.left[i]) * static_cast<double> (r.left[i]);
        return count > 0 ? static_cast<float> (std::sqrt (sum / static_cast<double> (count))) : 0.0f;
    };

    // 1. External sidechain bus ducks quiet main channel when ext_sc = 1 and sidechain = 2
    {
        auto song = makeSong (mainWav, keyWav, false);
        const auto fxId = song.addEffect (1, "mrMuComp");
        auto* fx = song.findEffect (fxId);
        REQUIRE (fx != nullptr);
        fx->sidechain = 2;
        fx->params["threshold"]     = 6.0f; // -24 dB
        fx->params["time_constant"] = 0.0f;
        fx->params["dc_bias"]       = 8.0f;
        fx->params["ext_sc"]        = 0.0f; // internal key first

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();
        const auto rInternal = render (player, 60);
        REQUIRE (rInternal.finite());
        const float rmsInternal = measureRmsLate (rInternal);

        // Enable external sidechain
        fx->params["ext_sc"] = 1.0f;
        player.setProject (song);
        player.setPlayheadBeat (0.0);
        const auto rExtSc = render (player, 60);
        REQUIRE (rExtSc.finite());
        const float rmsExtSc = measureRmsLate (rExtSc);

        const auto* running = player.builtInEffect (fxId);
        REQUIRE (running != nullptr);
        CHECK (running->latencySamples() == 0);
        CHECK (running->gainReductionDb() < -8.0f);
        CHECK (rmsExtSc < rmsInternal * 0.45f);
    }

    // 2. Disconnected fallback (ext_sc = 1, sidechain = -1) falls back cleanly to internal compression
    {
        auto song = makeSong (loudWav, keyWav, false);
        const auto fxId = song.addEffect (1, "mrMuComp");
        auto* fx = song.findEffect (fxId);
        REQUIRE (fx != nullptr);
        fx->sidechain = -1; // disconnected
        fx->params["threshold"]     = 6.0f;
        fx->params["time_constant"] = 0.0f;
        fx->params["dc_bias"]       = 8.0f;
        fx->params["ext_sc"]        = 1.0f;

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();
        const auto rFallback = render (player, 60);
        REQUIRE (rFallback.finite());
        const auto* running = player.builtInEffect (fxId);
        REQUIRE (running != nullptr);
        CHECK (running->gainReductionDb() < -6.0f);
    }

    // 3. Automation drives output_gain during playback and bypass cleanly restores dry signal
    {
        auto song = makeSong (mainWav, keyWav, false);
        const auto fxId = song.addEffect (1, "mrMuComp");
        auto* fx = song.findEffect (fxId);
        REQUIRE (fx != nullptr);
        fx->params["output_gain"] = 0.0f;
        const auto lane = song.addAutomationLane (model::AutomationTarget::effectParam, 1, fxId, "output_gain");
        song.findLane (lane)->setPoint ({ 0.0, 0.0f });
        song.findLane (lane)->setPoint ({ 2.0, 12.0f });

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.setPlayheadBeat (1.0);
        const auto rAuto = render (player, 16);
        REQUIRE (rAuto.finite());
        const auto* running = player.builtInEffect (fxId);
        REQUIRE (running != nullptr);
        CHECK (running->param (dsp::mrMuComp::outputGainIndex) == Catch::Approx (6.0f).margin (0.3f));

        // Bypass restores unboosted dry level cleanly
        fx->bypassed = true;
        player.setProject (song);
        player.setPlayheadBeat (1.0);
        player.play();
        const auto rBypass = render (player, 32);
        REQUIRE (rBypass.finite());
        const float rmsBypass = measureRmsLate (rBypass);
        CHECK (rmsBypass == Catch::Approx (0.05f / std::sqrt (2.0f)).margin (0.008f));
    }

    folder.deleteRecursively();
}

TEST_CASE ("Mr Di-ODECrush zero-latency playback, automation, and clickless power bypass in ProjectPlayer", "[player][diodecrush]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-diode-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());

    // Write a 2-second 440 Hz stereo sine WAV at 0.7 amplitude (-3.1 dBFS)
    const auto wavFile = folder.getChildFile ("tone440.wav");
    {
        constexpr int numFrames = static_cast<int> (sr * 2.0);
        juce::AudioBuffer<float> buf (2, numFrames);
        for (int i = 0; i < numFrames; ++i)
        {
            const float s = 0.7f * std::sin (2.0f * 3.14159265358979323846f * 440.0f * static_cast<float> (i) / static_cast<float> (sr));
            buf.setSample (0, i, s);
            buf.setSample (1, i, s);
        }
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> out = wavFile.createOutputStream();
        REQUIRE (out != nullptr);
        auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions {}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, numFrames));
    }

    model::Project song;
    song.bpm = 120.0;
    song.loopEnabled = false;
    song.mixer.resize (2);
    song.mixer[0].volume = 1.0f;
    song.mixer[1].name = "Drums";
    song.mixer[1].volume = 1.0f;
    const auto track = song.addTrack ("Drums");
    song.findTrack (track)->mixerChannel = 1;
    song.addAudioClip (track, wavFile.getFullPathName().toStdString(), 0.0, 4.0);

    const auto fxId = song.addEffect (1, "mrDiodeCrush");
    auto* fx = song.findEffect (fxId);
    REQUIRE (fx != nullptr);
    fx->params["ratio"]       = 4.0f;   // 6:1
    fx->params["threshold"]   = -28.0f;
    fx->params["attack"]      = 0.0f;   // 0.1 ms
    fx->params["release"]     = 0.0f;   // 100 ms
    fx->params["sc_filter"]   = 10.0f;
    fx->params["makeup_gain"] = 0.0f;
    fx->params["mix"]         = 1.0f;
    fx->params["power"]       = 1.0f;

    // Automate power Off at beat 1.0 (0.5 s) -> verify smooth de-click, VU reset to 0 dB, and dry level recovery
    model::AutomationLane powerLane;
    powerLane.id       = song.newId();
    powerLane.target   = model::AutomationTarget::effectParam;
    powerLane.channel  = 1;
    powerLane.effectId = fxId;
    powerLane.param    = "power";
    powerLane.setPoint ({ 0.0,  1.0f });
    powerLane.setPoint ({ 0.99, 1.0f });
    powerLane.setPoint ({ 1.0,  0.0f });
    song.automation.push_back (powerLane);

    engine::ProjectPlayer player;
    player.prepare (sr, block);
    player.setProject (song);
    REQUIRE (player.channelLatencySamples (1) == 0);
    REQUIRE (player.outputLatencySamples() == 0);

    const auto* liveFx = player.builtInEffect (fxId);
    REQUIRE (liveFx != nullptr);
    REQUIRE (liveFx->latencySamples() == 0);

    player.setPlayheadBeat (0.0);
    player.play();

    // First 0.45 s: Power is On -> strong compression active
    const auto activePart = render (player, static_cast<int> (0.45 * sr / block));
    REQUIRE (activePart.finite());
    const float grActive = liveFx->gainReductionDb();
    CHECK (grActive < -10.0f);

    // Cross beat 1.0 (0.5 s) through 0.9 s: Power automates Off -> smooth transition & VU resets to 0.0 dB
    const auto bypassPart = render (player, static_cast<int> (0.45 * sr / block));
    REQUIRE (bypassPart.finite());
    CHECK (liveFx->gainReductionDb() == 0.0f);

    // Measure peak in active compressed tail vs bypassed dry tail (bypassed dry is significantly louder)
    float activePeak = 0.0f;
    for (size_t i = activePart.left.size() / 2; i < activePart.left.size(); ++i)
        activePeak = std::max (activePeak, std::fabs (activePart.left[i]));
    float bypassPeak = 0.0f;
    for (size_t i = bypassPart.left.size() / 2; i < bypassPart.left.size(); ++i)
        bypassPeak = std::max (bypassPeak, std::fabs (bypassPart.left[i]));
    CHECK (bypassPeak > activePeak * 1.8f);
    CHECK (bypassPeak == Approx (0.7f).margin (0.05f));

    // Check de-click across the power-off automation boundary (no hard step jump)
    float maxJump = 0.0f;
    for (size_t i = 1; i < bypassPart.left.size(); ++i)
        maxJump = std::max (maxJump, std::fabs (bypassPart.left[i] - bypassPart.left[i - 1]));
    CHECK (maxJump < 0.09f);

    folder.deleteRecursively();
}

TEST_CASE ("Mr Compero engine integration: Stage 2 external sidechain + fallback, dynamic 4x OS PDC, automation, and click-free POWER bypass", "[player][compero]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ms-compero-engine-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());

    auto writeSineWav = [&folder] (const juce::String& name, double seconds, float freqHz, float amp, double startActiveSec = 0.0, double endActiveSec = -1.0)
    {
        const auto file = folder.getChildFile (name);
        const int frames = static_cast<int> (seconds * sr);
        const int s0 = static_cast<int> (startActiveSec * sr);
        const int s1 = endActiveSec < 0.0 ? frames : std::min (frames, static_cast<int> (endActiveSec * sr));
        juce::AudioBuffer<float> buf (2, frames);
        buf.clear();
        for (int i = s0; i < s1; ++i)
        {
            const float s = amp * std::sin (2.0f * juce::MathConstants<float>::pi * freqHz * static_cast<float> (i) / static_cast<float> (sr));
            buf.setSample (0, i, s);
            buf.setSample (1, i, s);
        }
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat fmt;
        auto writer = fmt.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, frames));
        return file.getFullPathName().toStdString();
    };

    auto rmsRange = [] (const std::vector<float>& v, size_t from, size_t to) -> float
    {
        const size_t a = std::min (from, v.size());
        const size_t b = std::min (to, v.size());
        if (b <= a)
            return 0.0f;
        double sum = 0.0;
        for (size_t i = a; i < b; ++i)
            sum += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return static_cast<float> (std::sqrt (sum / static_cast<double> (b - a)));
    };

    const auto toneWav = writeSineWav ("tone_440.wav", 3.0, 440.0f, 0.12f);                        // ~ -21 dBFS RMS
    const auto hotToneWav = writeSineWav ("hot_440.wav", 3.0, 440.0f, 0.65f);                      // ~ -6.7 dBFS RMS
    const auto keyBurstWav = writeSineWav ("key_burst.wav", 3.0, 120.0f, 0.85f, 0.35, 0.90);       // loud key pulse 0.35..0.90 s

    SECTION ("Stage 2 external sidechain bus routing ducks cleanly and falls back internally when disconnected")
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (3);
        song.mixer[0].volume = 1.0f;
        song.mixer[1].volume = 1.0f;
        song.mixer[2].volume = 1.0f;
        song.mixer[2].muted = true;   // silent external key source

        const auto tTarget = song.addTrack ("Pad", model::TrackKind::audio);
        const auto tKey    = song.addTrack ("KickKey", model::TrackKind::audio);
        song.findTrack (tTarget)->mixerChannel = 1;
        song.findTrack (tKey)->mixerChannel = 2;
        song.addAudioClip (tTarget, toneWav, 0.0, 6.0);
        song.addAudioClip (tKey, keyBurstWav, 0.0, 6.0);

        const auto fxId = song.addEffect (1, "mrCompero");
        REQUIRE (fxId != model::invalidId);
        auto& fx = *song.findEffect (fxId);
        // Stage 1 bypassed (0 active circuits); Stage 2 active in EXT sidechain mode.
        fx.params["s1_vca"] = 0.0f;
        fx.params["s1_fet"] = 0.0f;
        fx.params["s1_opto"] = 0.0f;
        fx.params["s2_vca"] = 1.0f;
        fx.params["s2_fet"] = 1.0f;
        fx.params["s2_opto"] = 0.0f;
        fx.params["s2_ext"] = 1.0f;
        fx.params["s2_threshold"] = -14.0f;
        fx.params["s2_ratio"] = 12.0f;
        fx.params["s2_attack"] = 0.5f;
        fx.params["s2_release"] = 0.05f;
        fx.params["mix"] = 1.0f;
        fx.params["power"] = 1.0f;
        fx.sidechain = 2;

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();

        const auto r = render (player, static_cast<int> (1.1 * sr / block));
        REQUIRE (r.finite());
        const float rmsBefore = rmsRange (r.left, static_cast<size_t> (0.10 * sr), static_cast<size_t> (0.30 * sr));
        const float rmsDuring = rmsRange (r.left, static_cast<size_t> (0.45 * sr), static_cast<size_t> (0.85 * sr));
        INFO ("EXT SC rmsBefore=" << rmsBefore << ", rmsDuring=" << rmsDuring);
        CHECK (rmsBefore > 0.05f);
        CHECK (rmsDuring < rmsBefore * 0.45f);   // > 7 dB ducking from external key

        const auto* running = player.builtInEffect (fxId);
        REQUIRE (running != nullptr);
        const auto telExt = dsp::mrCompero::readTelemetry (*running);
        CHECK (telExt.extScActive);
        CHECK (telExt.stage1GrDb == Approx (0.0f).margin (0.05f));

        // Disconnect external sidechain while s2_ext remains 1.0 -> falls back cleanly to internal Stage 2 input!
        song.findEffect (fxId)->sidechain = -1;
        song.tracks[0].clips.clear();
        song.addAudioClip (tTarget, hotToneWav, 0.0, 6.0);
        player.setProject (song);
        player.setPlayheadBeat (0.0);
        const auto rFallback = render (player, static_cast<int> (0.5 * sr / block));
        REQUIRE (rFallback.finite());
        const auto telFallback = dsp::mrCompero::readTelemetry (*running);
        CHECK_FALSE (telFallback.extScActive);
        CHECK (telFallback.stage2GrDb < -6.0f);   // hot internal signal compresses via fallback
    }

    SECTION ("Dynamic 4x OS toggles 0 <-> 16 sample PDC in ProjectPlayer and notifies latencyChanged()")
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (2);
        song.mixer[0].volume = 1.0f;
        song.mixer[1].volume = 1.0f;
        const auto fxId = song.addEffect (1, "mrCompero");
        REQUIRE (fxId != model::invalidId);
        song.findEffect (fxId)->params["oversample_4x"] = 0.0f;

        // Add an automation lane on oversample_4x: 0.0 at beat 0..0.5, 1.0 at beat 0.5..1.5, 0.0 at beat 1.5+.
        const auto laneId = song.addAutomationLane (model::AutomationTarget::effectParam, 1, fxId, "oversample_4x");
        REQUIRE (laneId != model::invalidId);
        auto* lane = song.findLane (laneId);
        lane->setPoint ({ 0.0, 0.0f });
        lane->setPoint ({ 0.5, 1.0f });
        lane->setPoint ({ 1.5, 0.0f });

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        CHECK (player.channelLatencySamples (1) == 0);
        CHECK (player.outputLatencySamples() == 0);
        CHECK_FALSE (player.latencyChanged());

        // Advance playback past beat 0.5 so host automation flips oversample_4x -> 1.0 on the live effect.
        player.setPlayheadBeat (0.6);
        player.play();
        (void) render (player, 2);
        CHECK (player.latencyChanged());

        // Pushing project (as Studio does when latencyChanged() fires) recomputes mixer APDC to 16 samples.
        song.findEffect (fxId)->params["oversample_4x"] = 1.0f;
        player.setProject (song);
        CHECK (player.channelLatencySamples (1) == 16);
        CHECK (player.outputLatencySamples() == 16);
        CHECK_FALSE (player.latencyChanged());

        // Advance playback past beat 1.5 so automation flips oversample_4x -> 0.0 -> latencyChanged() flags again.
        player.setPlayheadBeat (1.6);
        (void) render (player, 2);
        CHECK (player.latencyChanged());

        song.findEffect (fxId)->params["oversample_4x"] = 0.0f;
        player.setProject (song);
        CHECK (player.channelLatencySamples (1) == 0);
        CHECK (player.outputLatencySamples() == 0);
    }

    SECTION ("Host automation drives Mr Compero parameters smoothly")
    {
        model::Project song;
        song.bpm = 120.0;   // 2 beats = 1.0 s
        song.mixer.resize (2);
        song.mixer[0].volume = 1.0f;
        song.mixer[1].volume = 1.0f;
        const auto t = song.addTrack ("Tone", model::TrackKind::audio);
        song.findTrack (t)->mixerChannel = 1;
        song.addAudioClip (t, toneWav, 0.0, 6.0);

        const auto fxId = song.addEffect (1, "mrCompero");
        REQUIRE (fxId != model::invalidId);
        auto& fx = *song.findEffect (fxId);
        fx.params["s1_ratio"] = 1.0f;   // unity pass-through so s1_makeup directly scales output
        fx.params["s2_vca"] = 0.0f;
        fx.params["s2_fet"] = 0.0f;
        fx.params["s2_opto"] = 0.0f;
        fx.params["s1_makeup"] = -12.0f;

        const auto laneId = song.addAutomationLane (model::AutomationTarget::effectParam, 1, fxId, "s1_makeup");
        REQUIRE (laneId != model::invalidId);
        auto* lane = song.findLane (laneId);
        lane->setPoint ({ 0.0, -12.0f });
        lane->setPoint ({ 2.0,  +6.0f });

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();

        const auto r = render (player, static_cast<int> (1.2 * sr / block));
        REQUIRE (r.finite());
        const float rmsEarly = rmsRange (r.left, static_cast<size_t> (0.05 * sr), static_cast<size_t> (0.15 * sr));
        const float rmsLate  = rmsRange (r.left, static_cast<size_t> (0.95 * sr), static_cast<size_t> (1.10 * sr));
        INFO ("Automation rmsEarly=" << rmsEarly << ", rmsLate=" << rmsLate);
        CHECK (rmsLate > rmsEarly * 4.5f);   // ~ +18 dB ramp
    }

    SECTION ("Click-free POWER parameter bypass and host slot bypass crossfade cleanly")
    {
        // Use a low-slope 80 Hz sine so natural sample-to-sample step is tiny (~0.0052) and any step click stands out immediately.
        const auto lowSineWav = writeSineWav ("low_80hz.wav", 3.0, 80.0f, 0.5f);

        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (2);
        song.mixer[0].volume = 1.0f;
        song.mixer[1].volume = 1.0f;
        const auto t = song.addTrack ("Bass", model::TrackKind::audio);
        song.findTrack (t)->mixerChannel = 1;
        song.addAudioClip (t, lowSineWav, 0.0, 6.0);

        const auto fxId = song.addEffect (1, "mrCompero");
        REQUIRE (fxId != model::invalidId);
        auto& fx = *song.findEffect (fxId);
        fx.params["s1_threshold"] = -20.0f;
        fx.params["s1_ratio"] = 20.0f;
        fx.params["s1_attack"] = 0.2f;
        fx.params["s1_makeup"] = -12.0f;
        fx.params["power"] = 1.0f;

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();

        auto runInto = [&] (int numBlocks, std::vector<float>& out)
        {
            const auto part = render (player, numBlocks);
            REQUIRE (part.finite());
            out.insert (out.end(), part.left.begin(), part.left.end());
        };
        auto maxJump = [] (const std::vector<float>& v, size_t from, size_t to) -> float
        {
            float worst = 0.0f;
            for (size_t i = std::max<size_t> (1, from); i < std::min (v.size(), to); ++i)
                worst = std::max (worst, std::abs (v[i] - v[i - 1]));
            return worst;
        };

        std::vector<float> out;
        runInto (16, out);
        const float rmsActive = rmsRange (out, out.size() - 2048, out.size());

        // Toggle internal POWER = 0 (click-free 10 ms crossfade inside MrCompero)
        const size_t pwrOffAt = out.size();
        song.findEffect (fxId)->params["power"] = 0.0f;
        player.setProject (song);
        runInto (16, out);
        const float rmsPowerOff = rmsRange (out, out.size() - 2048, out.size());

        // Toggle internal POWER = 1
        const size_t pwrOnAt = out.size();
        song.findEffect (fxId)->params["power"] = 1.0f;
        player.setProject (song);
        runInto (16, out);

        // Toggle host model::Effect::bypassed = true
        const size_t hostBypAt = out.size();
        song.findEffect (fxId)->bypassed = true;
        player.setProject (song);
        runInto (16, out);
        const float rmsHostBypassed = rmsRange (out, out.size() - 2048, out.size());

        CHECK (rmsPowerOff > rmsActive * 3.0f);
        CHECK (rmsHostBypassed == Approx (rmsPowerOff).margin (0.02f));

        // Natural max sample slope of 0.5 * sin(2*pi*80*t) at 48 kHz is ~0.00524; a hard click would jump > 0.20.
        const float jumpPwrOff  = maxJump (out, pwrOffAt - 2, pwrOffAt + 1024);
        const float jumpPwrOn   = maxJump (out, pwrOnAt - 2, pwrOnAt + 1024);
        const float jumpHostByp = maxJump (out, hostBypAt - 2, hostBypAt + 1024);
        INFO ("jumpPwrOff=" << jumpPwrOff << ", jumpPwrOn=" << jumpPwrOn << ", jumpHostByp=" << jumpHostByp);
        CHECK (jumpPwrOff  < 0.02f);
        CHECK (jumpPwrOn   < 0.02f);
        CHECK (jumpHostByp < 0.02f);
    }

    folder.deleteRecursively();
}

TEST_CASE ("Mr OSS engine integration: EXT-SC ducking + disconnected 0 dB GR safety, dynamic 4x OS PDC, automation, and click-free POWER bypass", "[player][oss]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ms-oss-engine-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());

    auto writeSineWav = [&folder] (const juce::String& name, double seconds, float freqHz, float amp, double startActiveSec = 0.0, double endActiveSec = -1.0)
    {
        const auto file = folder.getChildFile (name);
        const int frames = static_cast<int> (seconds * sr);
        const int s0 = static_cast<int> (startActiveSec * sr);
        const int s1 = endActiveSec < 0.0 ? frames : std::min (frames, static_cast<int> (endActiveSec * sr));
        juce::AudioBuffer<float> buf (2, frames);
        buf.clear();
        for (int i = s0; i < s1; ++i)
        {
            const float s = amp * std::sin (2.0f * juce::MathConstants<float>::pi * freqHz * static_cast<float> (i) / static_cast<float> (sr));
            buf.setSample (0, i, s);
            buf.setSample (1, i, s);
        }
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat fmt;
        auto writer = fmt.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, frames));
        return file.getFullPathName().toStdString();
    };

    auto rmsRange = [] (const std::vector<float>& v, size_t from, size_t to) -> float
    {
        const size_t a = std::min (from, v.size());
        const size_t b = std::min (to, v.size());
        if (b <= a)
            return 0.0f;
        double sum = 0.0;
        for (size_t i = a; i < b; ++i)
            sum += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return static_cast<float> (std::sqrt (sum / static_cast<double> (b - a)));
    };

    const auto toneWav     = writeSineWav ("tone_440.wav", 3.0, 440.0f, 0.12f);
    const auto hotToneWav  = writeSineWav ("hot_440.wav", 3.0, 440.0f, 0.65f);
    const auto keyBurstWav = writeSineWav ("key_burst.wav", 3.0, 120.0f, 0.85f, 0.35, 0.90);

    SECTION ("EXT-SC active ducking from another mixer channel and safe 0.0 dB GR when disconnected")
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (3);
        song.mixer[0].volume = 1.0f;
        song.mixer[1].volume = 1.0f;
        song.mixer[2].volume = 1.0f;
        song.mixer[2].muted = true;   // silent external key source

        const auto tTarget = song.addTrack ("Bass", model::TrackKind::audio);
        const auto tKey    = song.addTrack ("KickKey", model::TrackKind::audio);
        song.findTrack (tTarget)->mixerChannel = 1;
        song.findTrack (tKey)->mixerChannel = 2;
        song.addAudioClip (tTarget, toneWav, 0.0, 6.0);
        song.addAudioClip (tKey, keyBurstWav, 0.0, 6.0);

        const auto fxId = song.addEffect (1, "mrOss");
        REQUIRE (fxId != model::invalidId);
        auto& fx = *song.findEffect (fxId);
        fx.params["input_db"]      = 42.0f;
        fx.params["output_db"]     = 0.0f;
        fx.params["ratio"]         = 3.0f;   // 12:1
        fx.params["attack_ms"]     = 0.1f;
        fx.params["release_ms"]    = 40.0f;
        fx.params["mix_pct"]       = 1.0f;
        fx.params["sc_hpf_hz"]     = 20.0f;
        fx.params["ext_sc"]        = 1.0f;
        fx.params["interstage"]    = 0.0f;
        fx.params["power"]         = 1.0f;
        fx.params["oversample_4x"] = 0.0f;
        fx.sidechain = 2;

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();

        const auto r = render (player, static_cast<int> (1.1 * sr / block));
        REQUIRE (r.finite());
        const float rmsBefore = rmsRange (r.left, static_cast<size_t> (0.10 * sr), static_cast<size_t> (0.30 * sr));
        const float rmsDuring = rmsRange (r.left, static_cast<size_t> (0.45 * sr), static_cast<size_t> (0.85 * sr));
        INFO ("Mr OSS EXT-SC rmsBefore=" << rmsBefore << ", rmsDuring=" << rmsDuring);
        CHECK (rmsBefore > 0.05f);
        CHECK (rmsDuring < rmsBefore * 0.45f);

        const auto* running = player.builtInEffect (fxId);
        REQUIRE (running != nullptr);
        const auto telExt = dsp::mrOss::readTelemetry (*running);
        CHECK (telExt.extScActive);

        // Disconnect external sidechain while ext_sc remains 1.0 -> Mr OSS fails safely to 0.0 dB GR!
        song.findEffect (fxId)->sidechain = -1;
        song.tracks[0].clips.clear();
        song.addAudioClip (tTarget, hotToneWav, 0.0, 6.0);
        player.setProject (song);
        player.setPlayheadBeat (0.0);
        const auto rDisc = render (player, static_cast<int> (0.5 * sr / block));
        REQUIRE (rDisc.finite());
        const auto telDisc = dsp::mrOss::readTelemetry (*running);
        CHECK_FALSE (telDisc.extScActive);
        CHECK (telDisc.gainReductionDb == Approx (0.0f).margin (0.05f));
    }

    SECTION ("Dynamic 4x OS toggles 0 <-> 16 sample PDC in ProjectPlayer and notifies latencyChanged()")
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (2);
        song.mixer[0].volume = 1.0f;
        song.mixer[1].volume = 1.0f;
        const auto fxId = song.addEffect (1, "mrOss");
        REQUIRE (fxId != model::invalidId);
        song.findEffect (fxId)->params["oversample_4x"] = 0.0f;

        const auto laneId = song.addAutomationLane (model::AutomationTarget::effectParam, 1, fxId, "oversample_4x");
        REQUIRE (laneId != model::invalidId);
        auto* lane = song.findLane (laneId);
        lane->setPoint ({ 0.0, 0.0f });
        lane->setPoint ({ 0.5, 1.0f });
        lane->setPoint ({ 1.5, 0.0f });

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        CHECK (player.channelLatencySamples (1) == 0);
        CHECK (player.outputLatencySamples() == 0);
        CHECK_FALSE (player.latencyChanged());

        player.setPlayheadBeat (0.6);
        player.play();
        (void) render (player, 2);
        CHECK (player.latencyChanged());

        song.findEffect (fxId)->params["oversample_4x"] = 1.0f;
        player.setProject (song);
        CHECK (player.channelLatencySamples (1) == 16);
        CHECK (player.outputLatencySamples() == 16);
        CHECK_FALSE (player.latencyChanged());

        player.setPlayheadBeat (1.6);
        (void) render (player, 2);
        CHECK (player.latencyChanged());

        song.findEffect (fxId)->params["oversample_4x"] = 0.0f;
        player.setProject (song);
        CHECK (player.channelLatencySamples (1) == 0);
        CHECK (player.outputLatencySamples() == 0);
    }

    SECTION ("Host automation drives Mr OSS output_db smoothly")
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (2);
        song.mixer[0].volume = 1.0f;
        song.mixer[1].volume = 1.0f;
        const auto t = song.addTrack ("Tone", model::TrackKind::audio);
        song.findTrack (t)->mixerChannel = 1;
        song.addAudioClip (t, toneWav, 0.0, 6.0);

        const auto fxId = song.addEffect (1, "mrOss");
        REQUIRE (fxId != model::invalidId);
        auto& fx = *song.findEffect (fxId);
        fx.params["input_db"]      = 12.0f;
        fx.params["output_db"]     = -12.0f;
        fx.params["interstage"]    = 0.0f;
        fx.params["mix_pct"]       = 1.0f;
        fx.params["oversample_4x"] = 0.0f;

        const auto laneId = song.addAutomationLane (model::AutomationTarget::effectParam, 1, fxId, "output_db");
        REQUIRE (laneId != model::invalidId);
        auto* lane = song.findLane (laneId);
        lane->setPoint ({ 0.0, -12.0f });
        lane->setPoint ({ 2.0,  +6.0f });

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();

        const auto r = render (player, static_cast<int> (1.2 * sr / block));
        REQUIRE (r.finite());
        const float rmsEarly = rmsRange (r.left, static_cast<size_t> (0.05 * sr), static_cast<size_t> (0.15 * sr));
        const float rmsLate  = rmsRange (r.left, static_cast<size_t> (0.95 * sr), static_cast<size_t> (1.10 * sr));
        INFO ("Mr OSS Automation rmsEarly=" << rmsEarly << ", rmsLate=" << rmsLate);
        CHECK (rmsLate > rmsEarly * 4.5f);
    }

    SECTION ("Click-free POWER parameter bypass and host slot bypass crossfade cleanly")
    {
        const auto lowSineWav = writeSineWav ("low_80hz.wav", 3.0, 80.0f, 0.5f);

        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (2);
        song.mixer[0].volume = 1.0f;
        song.mixer[1].volume = 1.0f;
        const auto t = song.addTrack ("Bass", model::TrackKind::audio);
        song.findTrack (t)->mixerChannel = 1;
        song.addAudioClip (t, lowSineWav, 0.0, 6.0);

        const auto fxId = song.addEffect (1, "mrOss");
        REQUIRE (fxId != model::invalidId);
        auto& fx = *song.findEffect (fxId);
        fx.params["input_db"]      = 36.0f;
        fx.params["output_db"]     = -12.0f;
        fx.params["ratio"]         = 3.0f;
        fx.params["attack_ms"]     = 0.2f;
        fx.params["interstage"]    = 1.0f;
        fx.params["power"]         = 1.0f;

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();

        auto runInto = [&] (int numBlocks, std::vector<float>& out)
        {
            const auto part = render (player, numBlocks);
            REQUIRE (part.finite());
            out.insert (out.end(), part.left.begin(), part.left.end());
        };
        auto maxJump = [] (const std::vector<float>& v, size_t from, size_t to) -> float
        {
            float worst = 0.0f;
            for (size_t i = std::max<size_t> (1, from); i < std::min (v.size(), to); ++i)
                worst = std::max (worst, std::abs (v[i] - v[i - 1]));
            return worst;
        };

        std::vector<float> out;
        runInto (16, out);
        const float rmsActive = rmsRange (out, out.size() - 2048, out.size());

        const size_t pwrOffAt = out.size();
        song.findEffect (fxId)->params["power"] = 0.0f;
        player.setProject (song);
        runInto (16, out);
        const float rmsPowerOff = rmsRange (out, out.size() - 2048, out.size());

        const size_t pwrOnAt = out.size();
        song.findEffect (fxId)->params["power"] = 1.0f;
        player.setProject (song);
        runInto (16, out);

        const size_t hostBypAt = out.size();
        song.findEffect (fxId)->bypassed = true;
        player.setProject (song);
        runInto (16, out);
        const float rmsHostBypassed = rmsRange (out, out.size() - 2048, out.size());

        CHECK (rmsPowerOff > rmsActive * 3.0f);
        CHECK (rmsHostBypassed == Approx (rmsPowerOff).margin (0.02f));

        const float jumpPwrOff  = maxJump (out, pwrOffAt - 2, pwrOffAt + 1024);
        const float jumpPwrOn   = maxJump (out, pwrOnAt - 2, pwrOnAt + 1024);
        const float jumpHostByp = maxJump (out, hostBypAt - 2, hostBypAt + 1024);
        INFO ("Mr OSS jumpPwrOff=" << jumpPwrOff << ", jumpPwrOn=" << jumpPwrOn << ", jumpHostByp=" << jumpHostByp);
        CHECK (jumpPwrOff  < 0.02f);
        CHECK (jumpPwrOn   < 0.02f);
        CHECK (jumpHostByp < 0.02f);
    }

    folder.deleteRecursively();
}

TEST_CASE ("Mr Britie engine integration: EXT-SC ducking, silent key, disconnected fallback, constant 48-sample PDC, RT vs block-size parity", "[player][britie]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ms-britie-engine-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());

    auto writeSineWav = [&folder] (const juce::String& name, double seconds, float freqHz, float amp, double startActiveSec = 0.0, double endActiveSec = -1.0)
    {
        const auto file = folder.getChildFile (name);
        const int frames = static_cast<int> (seconds * sr);
        const int s0 = static_cast<int> (startActiveSec * sr);
        const int s1 = endActiveSec < 0.0 ? frames : std::min (frames, static_cast<int> (endActiveSec * sr));
        juce::AudioBuffer<float> buf (2, frames);
        buf.clear();
        for (int i = s0; i < s1; ++i)
        {
            const float s = amp * std::sin (2.0f * juce::MathConstants<float>::pi * freqHz * static_cast<float> (i) / static_cast<float> (sr));
            buf.setSample (0, i, s);
            buf.setSample (1, i, s);
        }
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat fmt;
        auto writer = fmt.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, frames));
        return file.getFullPathName().toStdString();
    };

    auto rmsRange = [] (const std::vector<float>& v, size_t from, size_t to) -> float
    {
        const size_t a = std::min (from, v.size());
        const size_t b = std::min (to, v.size());
        if (b <= a)
            return 0.0f;
        double sum = 0.0;
        for (size_t i = a; i < b; ++i)
            sum += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return static_cast<float> (std::sqrt (sum / static_cast<double> (b - a)));
    };

    const auto toneWav     = writeSineWav ("tone_440.wav", 3.0, 440.0f, 0.12f);
    const auto hotToneWav  = writeSineWav ("hot_440.wav", 3.0, 440.0f, 0.65f);
    const auto keyBurstWav = writeSineWav ("key_burst.wav", 3.0, 120.0f, 0.85f, 0.35, 0.90);

    // Compressor-only strip with a sidechain key: Dynamics IN, compressor at -20 dBr, 6:1, limiter left at +15 dBr.
    auto makeBritie = [] (model::Project& song, model::Id& fxId, bool ext, int sidechain)
    {
        fxId = song.addEffect (1, "mrBritie");
        REQUIRE (fxId != model::invalidId);
        auto& fx = *song.findEffect (fxId);
        fx.params["dyn_in"]        = 1.0f;
        fx.params["comp_thresh"]   = 15.0f;   // -20 dBr
        fx.params["comp_ratio"]    = 4.0f;    // 6:1
        fx.params["comp_recovery"] = 0.0f;
        fx.params["dyn_mix"]       = 1.0f;
        fx.params["dyn_gain"]      = 0.0f;
        fx.params["dyn_ext"]       = ext ? 1.0f : 0.0f;
        fx.sidechain = sidechain;
    };

    auto threeChannelSong = [] ()
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (3);
        for (auto& ch : song.mixer)
            ch.volume = 1.0f;
        return song;
    };

    SECTION ("EXT-SC ducks the program under a routed key that is itself muted; disconnected EXT falls back to the internal detector")
    {
        auto song = threeChannelSong();
        song.mixer[2].muted = true;   // silent external key source
        const auto tTarget = song.addTrack ("Bass", model::TrackKind::audio);
        const auto tKey    = song.addTrack ("KickKey", model::TrackKind::audio);
        song.findTrack (tTarget)->mixerChannel = 1;
        song.findTrack (tKey)->mixerChannel = 2;
        song.addAudioClip (tTarget, toneWav, 0.0, 6.0);
        song.addAudioClip (tKey, keyBurstWav, 0.0, 6.0);
        model::Id fxId = model::invalidId;
        makeBritie (song, fxId, true, 2);

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();
        const auto r = render (player, static_cast<int> (1.1 * sr / block));
        REQUIRE (r.finite());
        const float rmsBefore = rmsRange (r.left, static_cast<size_t> (0.10 * sr), static_cast<size_t> (0.30 * sr));
        const float rmsDuring = rmsRange (r.left, static_cast<size_t> (0.45 * sr), static_cast<size_t> (0.85 * sr));
        INFO ("Mr Britie EXT-SC rmsBefore=" << rmsBefore << ", rmsDuring=" << rmsDuring);
        CHECK (rmsBefore > 0.05f);
        CHECK (rmsDuring < rmsBefore * 0.7f);

        const auto* running = player.builtInEffect (fxId);
        REQUIRE (running != nullptr);
        const auto telExt = dsp::mrBritie::readTelemetry (*running);
        CHECK (telExt.extRequested);
        CHECK (telExt.extConnected);

        // Disconnect the key while EXT stays requested: the compressor falls back to its internal detector.
        song.findEffect (fxId)->sidechain = -1;
        song.tracks[0].clips.clear();
        song.addAudioClip (tTarget, hotToneWav, 0.0, 6.0);
        player.setProject (song);
        player.setPlayheadBeat (0.0);
        const auto rDisc = render (player, static_cast<int> (0.5 * sr / block));
        REQUIRE (rDisc.finite());
        const auto telDisc = dsp::mrBritie::readTelemetry (*running);
        CHECK (telDisc.extRequested);
        CHECK_FALSE (telDisc.extConnected);
        CHECK (telDisc.compGrDb < -3.0f);   // the hot program now drives its own compressor
    }

    SECTION ("A hot routed key with no program stays exactly silent")
    {
        auto song = threeChannelSong();
        song.mixer[2].muted = true;
        const auto tKey = song.addTrack ("KickKey", model::TrackKind::audio);
        song.findTrack (tKey)->mixerChannel = 2;
        song.addAudioClip (tKey, keyBurstWav, 0.0, 6.0);
        model::Id fxId = model::invalidId;
        makeBritie (song, fxId, true, 2);

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();
        const auto r = render (player, static_cast<int> (1.0 * sr / block));
        REQUIRE (r.finite());
        CHECK (r.peak() < 1.0e-6f);   // below -120 dBFS: the key never leaks into the output
    }

    SECTION ("Latency is a constant 48 samples for all 8 oversampling combinations and never changes with automation")
    {
        for (int mask = 0; mask < 8; ++mask)
        {
            INFO ("OS mask " << mask);
            auto song = threeChannelSong();
            model::Id fxId = model::invalidId;
            makeBritie (song, fxId, false, -1);
            auto& fx = *song.findEffect (fxId);
            fx.params["pre_os"] = (mask & 1) != 0 ? 1.0f : 0.0f;
            fx.params["ch_os"]  = (mask & 2) != 0 ? 1.0f : 0.0f;
            fx.params["dyn_os"] = (mask & 4) != 0 ? 1.0f : 0.0f;
            engine::ProjectPlayer player;
            player.prepare (sr, block);
            player.setProject (song);
            CHECK (player.channelLatencySamples (1) == dsp::mrBritie::kLatencySamples);
            CHECK (player.channelLatencySamples (1) == 48);
            CHECK (player.outputLatencySamples() == 48);
        }

        auto song = threeChannelSong();
        model::Id fxId = model::invalidId;
        makeBritie (song, fxId, false, -1);
        const auto laneId = song.addAutomationLane (model::AutomationTarget::effectParam, 1, fxId, "dyn_os");
        REQUIRE (laneId != model::invalidId);
        auto* lane = song.findLane (laneId);
        lane->setPoint ({ 0.0, 0.0f });
        lane->setPoint ({ 0.5, 1.0f });
        lane->setPoint ({ 1.5, 0.0f });
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        CHECK (player.outputLatencySamples() == 48);
        CHECK_FALSE (player.latencyChanged());
        player.setPlayheadBeat (0.6);
        player.play();
        (void) render (player, 4);
        CHECK_FALSE (player.latencyChanged());
        CHECK (player.outputLatencySamples() == 48);
        player.setPlayheadBeat (1.6);
        (void) render (player, 4);
        CHECK_FALSE (player.latencyChanged());
        CHECK (player.outputLatencySamples() == 48);
    }

    SECTION ("Real-time block size and large-block (offline-style) rendering agree below -90 dBFS")
    {
        auto song = threeChannelSong();
        const auto t = song.addTrack ("Tone", model::TrackKind::audio);
        song.findTrack (t)->mixerChannel = 1;
        song.addAudioClip (t, hotToneWav, 0.0, 6.0);
        model::Id fxId = model::invalidId;
        makeBritie (song, fxId, false, -1);
        auto& fx = *song.findEffect (fxId);
        fx.params["ch_in"]  = 1.0f;
        fx.params["ch_gain"] = 6.0f;
        fx.params["dyn_os"] = 1.0f;

        const int totalSamples = 16384;
        auto renderWith = [&] (int blockLen)
        {
            engine::ProjectPlayer player;
            player.prepare (sr, 512);
            player.setProject (song);
            player.play();
            return render (player, totalSamples / blockLen, blockLen);
        };
        const auto rt  = renderWith (64);
        const auto off = renderWith (512);
        REQUIRE (rt.finite());
        REQUIRE (off.finite());
        REQUIRE (rt.left.size() == off.left.size());
        float worst = 0.0f;
        for (size_t i = 0; i < rt.left.size(); ++i)
            worst = std::max (worst, std::fabs (rt.left[i] - off.left[i]));
        INFO ("Mr Britie RT vs offline worst difference " << worst);
        CHECK (off.peak() > 0.05f);
        CHECK (worst < 3.1622777e-5f);   // -90 dBFS
    }

    folder.deleteRecursively();
}


TEST_CASE ("Mr Machinist engine integration: constant PDC, host bypass null, block parity, automation sweep, Mr Tape untouched", "[player][machinist]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ms-machinist-engine-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());

    auto writeWavFrom = [&folder] (const juce::String& name, const std::vector<float>& samples)
    {
        const auto file = folder.getChildFile (name);
        const int frames = static_cast<int> (samples.size());
        juce::AudioBuffer<float> buf (2, frames);
        for (int i = 0; i < frames; ++i)
        {
            buf.setSample (0, i, samples[static_cast<size_t> (i)]);
            buf.setSample (1, i, samples[static_cast<size_t> (i)]);
        }
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat fmt;
        auto writer = fmt.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, frames));
        return file.getFullPathName().toStdString();
    };

    std::vector<float> tone (static_cast<size_t> (4.0 * sr)), click (static_cast<size_t> (2.0 * sr), 0.0f);
    for (size_t i = 0; i < tone.size(); ++i)
        tone[i] = 0.25f * std::sin (2.0f * juce::MathConstants<float>::pi * 440.0f * static_cast<float> (i) / static_cast<float>(sr));
    const size_t clickAt = 4800;
    click[clickAt] = 0.5f;
    const auto toneWav = writeWavFrom ("tone_440.wav", tone);
    const auto clickWav = writeWavFrom ("click.wav", click);

    auto twoChannelSong = [] ()
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (3);
        for (auto& ch : song.mixer)
            ch.volume = 1.0f;
        return song;
    };
    auto addMachinist = [] (model::Project& song, int channel)
    {
        const auto id = song.addEffect (channel, "mrMachinist");
        REQUIRE (id != model::invalidId);
        return id;
    };
    auto maxAbsDiff = [] (const Render& a, const Render& b, size_t from = 0)
    {
        float m = 0.0f;
        for (size_t i = from; i < std::min (a.left.size(), b.left.size()); ++i)
            m = std::max ({ m, std::fabs (a.left[i] - b.left[i]), std::fabs (a.right[i] - b.right[i]) });
        return m;
    };
    auto peakIndex = [] (const Render& r)
    {
        size_t best = 0;
        float bestAbs = 0.0f;
        for (size_t i = 0; i < r.left.size(); ++i)
            if (std::fabs (r.left[i]) > bestAbs)
            {
                bestAbs = std::fabs (r.left[i]);
                best = i;
            }
        return best;
    };

    SECTION ("live render reports the constant 68-sample latency; host bypass is an exact null against no effect")
    {
        auto withFx = twoChannelSong();
        const auto t = withFx.addTrack ("Tone", model::TrackKind::audio);
        withFx.findTrack (t)->mixerChannel = 1;
        withFx.addAudioClip (t, toneWav, 0.0, 8.0);
        auto dry = withFx;   // identical song without the effect
        const auto fxId = addMachinist (withFx, 1);
        auto& fx = *withFx.findEffect (fxId);
        fx.params["inputDb"] = 3.0f;
        fx.params["drive"] = 6.0f;
        fx.params["outputDb"] = -1.0f;
        fx.params["bias"] = 0.2f;

        // Active: PDC reports the exact latency and the sound is coloured.
        engine::ProjectPlayer active;
        active.prepare (sr, block);
        active.setProject (withFx);
        CHECK (active.channelLatencySamples (1) == 68);
        CHECK (active.outputLatencySamples() == 68);
        active.play();
        const auto rActive = render (active, static_cast<int> (1.5 * sr / block));
        REQUIRE (rActive.finite());

        engine::ProjectPlayer plain;
        plain.prepare (sr, block);
        plain.setProject (dry);
        CHECK (plain.channelLatencySamples (1) == 0);
        plain.play();
        const auto rDry = render (plain, static_cast<int> (1.5 * sr / block));
        REQUIRE (rDry.finite());
        CHECK (rDry.peak() > 0.2f);
        CHECK (maxAbsDiff (rActive, rDry, 24000) > 0.01f);   // really processed

        const auto* running = active.builtInEffect (fxId);
        REQUIRE (running != nullptr);
        const auto tel = dsp::mrMachinist::readTelemetry (*running);
        INFO ("vu " << tel.vuDb);
        CHECK (tel.vuDb > 5.0f);   // -12 dBFS plus 3 dB INPUT is about +9 VU at the tap
        CHECK (tel.vuDb < 12.0f);

        // Bypassed: no latency, exact dry signal.
        withFx.findEffect (fxId)->bypassed = true;
        engine::ProjectPlayer bypassed;
        bypassed.prepare (sr, block);
        bypassed.setProject (withFx);
        CHECK (bypassed.channelLatencySamples (1) == 0);
        CHECK (bypassed.outputLatencySamples() == 0);
        bypassed.play();
        const auto rBypass = render (bypassed, static_cast<int> (1.5 * sr / block));
        REQUIRE (rBypass.finite());
        const float nullPeak = maxAbsDiff (rBypass, rDry);
        INFO ("bypass null peak " << nullPeak);
        CHECK (nullPeak < 3.2e-6f);   // below -110 dBFS
    }

    SECTION ("small and large block sizes render the same audio")
    {
        auto song = twoChannelSong();
        const auto t = song.addTrack ("Tone", model::TrackKind::audio);
        song.findTrack (t)->mixerChannel = 1;
        song.addAudioClip (t, toneWav, 0.0, 8.0);
        const auto fxId = addMachinist (song, 1);
        auto& fx = *song.findEffect (fxId);
        fx.params["drive"] = 5.0f;
        fx.params["wowFlutter"] = 0.4f;
        fx.params["ips"] = 0.0f;

        const int totalSamples = 32768;
        auto renderWith = [&] (int blockLen)
        {
            engine::ProjectPlayer player;
            player.prepare (sr, 512);
            player.setProject (song);
            player.play();
            return render (player, totalSamples / blockLen, blockLen);
        };
        const auto rt = renderWith (64);
        const auto off = renderWith (512);
        REQUIRE (rt.finite());
        REQUIRE (off.finite());
        CHECK (rt.peak() > 0.1f);
        CHECK (maxAbsDiff (rt, off) < 3.2e-5f);   // below -90 dBFS
    }

    SECTION ("other channels are delayed by the Machinist latency so a click stays aligned")
    {
        auto song = twoChannelSong();
        const auto t1 = song.addTrack ("Through", model::TrackKind::audio);
        const auto t2 = song.addTrack ("Parallel", model::TrackKind::audio);
        song.findTrack (t1)->mixerChannel = 1;
        song.findTrack (t2)->mixerChannel = 2;
        song.addAudioClip (t1, clickWav, 0.0, 4.0);
        song.addAudioClip (t2, clickWav, 0.0, 4.0);
        addMachinist (song, 1);

        auto peakFor = [&] (bool muteThrough)
        {
            auto s = song;
            s.mixer[1].muted = muteThrough;
            s.mixer[2].muted = ! muteThrough;
            engine::ProjectPlayer player;
            player.prepare (sr, block);
            player.setProject (s);
            CHECK (player.channelLatencySamples (1) == 68);
            CHECK (player.outputLatencySamples() == 68);
            player.play();
            const auto r = render (player, static_cast<int> (0.5 * sr / block));
            REQUIRE (r.finite());
            REQUIRE (r.peak() > 0.05f);
            return peakIndex (r);
        };
        const auto throughFx = peakFor (false);
        const auto parallel = peakFor (true);
        INFO ("through " << throughFx << " parallel " << parallel);
        CHECK (throughFx == parallel);
        CHECK (throughFx == clickAt + 68);
    }

    SECTION ("an automation sweep of DRIVE keeps latency constant and changes only the sound")
    {
        auto swept = twoChannelSong();
        const auto t = swept.addTrack ("Tone", model::TrackKind::audio);
        swept.findTrack (t)->mixerChannel = 1;
        swept.addAudioClip (t, toneWav, 0.0, 8.0);
        const auto fxId = addMachinist (swept, 1);
        swept.findEffect (fxId)->params["inputDb"] = 6.0f;
        auto still = swept;   // same song with DRIVE fixed at 0
        const auto laneId = swept.addAutomationLane (model::AutomationTarget::effectParam, 1, fxId, "drive");
        REQUIRE (laneId != model::invalidId);
        auto* lane = swept.findLane (laneId);
        lane->setPoint ({ 0.0, 0.0f });
        lane->setPoint ({ 1.0, 0.0f });
        lane->setPoint ({ 3.0, 10.0f });

        auto renderSong = [&] (const model::Project& song, int blockLen, int* latency = nullptr)
        {
            engine::ProjectPlayer player;
            player.prepare (sr, 512);
            player.setProject (song);
            if (latency != nullptr)
                *latency = player.outputLatencySamples();
            player.play();
            const auto r = render (player, static_cast<int> (2.0 * sr / blockLen), blockLen);
            CHECK_FALSE (player.latencyChanged());
            CHECK (player.outputLatencySamples() == 68);
            return r;
        };
        int latency = 0;
        const auto rSweep = renderSong (swept, 128, &latency);
        const auto rStill = renderSong (still, 128);
        CHECK (latency == 68);
        REQUIRE (rSweep.finite());
        REQUIRE (rStill.finite());
        // Before the sweep starts (first beat = 0.5 s) the renders agree; at full DRIVE they do not.
        float earlyDiff = 0.0f;
        for (size_t i = 0; i < static_cast<size_t> (0.45 * sr); ++i)
            earlyDiff = std::max (earlyDiff, std::fabs (rSweep.left[i] - rStill.left[i]));
        CHECK (earlyDiff < 1.0e-4f);
        float lateDiff = 0.0f;
        for (size_t i = static_cast<size_t> (1.6 * sr); i < rSweep.left.size(); ++i)
            lateDiff = std::max (lateDiff, std::fabs (rSweep.left[i] - rStill.left[i]));
        INFO ("late difference " << lateDiff);
        CHECK (lateDiff > 0.01f);
        CHECK (rSweep.peak() < 2.0f);
    }

    SECTION ("a Mr Tape insert renders exactly as before, with 16-sample latency, alone and chained")
    {
        auto song = twoChannelSong();
        const auto t = song.addTrack ("Tone", model::TrackKind::audio);
        song.findTrack (t)->mixerChannel = 1;
        song.addAudioClip (t, toneWav, 0.0, 8.0);
        const auto tapeId = song.addEffect (1, "mrTape");
        REQUIRE (tapeId != model::invalidId);
        song.findEffect (tapeId)->params["driveDb"] = 10.0f;
        song.findEffect (tapeId)->params["wowFlutter"] = 0.3f;

        auto renderTape = [&] (const model::Project& s)
        {
            engine::ProjectPlayer player;
            player.prepare (sr, block);
            player.setProject (s);
            CHECK (player.outputLatencySamples() == 16);
            player.play();
            return render (player, static_cast<int> (1.0 * sr / block));
        };
        const auto a = renderTape (song);
        const auto b = renderTape (song);
        REQUIRE (a.finite());
        CHECK (a.peak() > 0.1f);
        CHECK (a.left == b.left);
        CHECK (a.right == b.right);

        // Chained after a Machinist the two latencies add; the Mr Tape stage is not altered by its neighbour's presence.
        auto chain = song;
        addMachinist (chain, 1);
        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (chain);
        CHECK (player.channelLatencySamples (1) == 16 + 68);
        CHECK (player.outputLatencySamples() == 16 + 68);

        // The registry did not disturb Mr Tape's own parameters.
        CHECK (dsp::paramSpecs (dsp::EffectType::mrTape).size() == 8);
    }

    folder.deleteRecursively();
}

TEST_CASE ("Mr Boss engine integration: 16-sample PDC, live and offline parity, host and ACTIVE bypass null, automation sweep", "[player][boss]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ms-boss-engine-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());

    auto writeWavFrom = [&folder] (const juce::String& name, const std::vector<float>& samples)
    {
        const auto file = folder.getChildFile (name);
        const int frames = static_cast<int> (samples.size());
        juce::AudioBuffer<float> buf (2, frames);
        for (int i = 0; i < frames; ++i)
        {
            buf.setSample (0, i, samples[static_cast<size_t> (i)]);
            buf.setSample (1, i, samples[static_cast<size_t> (i)]);
        }
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat fmt;
        auto writer = fmt.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, frames));
        return file.getFullPathName().toStdString();
    };

    std::vector<float> tone (static_cast<size_t> (4.0 * sr)), click (static_cast<size_t> (2.0 * sr), 0.0f);
    for (size_t i = 0; i < tone.size(); ++i)
        tone[i] = 0.25f * std::sin (2.0f * juce::MathConstants<float>::pi * 440.0f * static_cast<float> (i) / static_cast<float> (sr));
    const size_t clickAt = 4800;
    click[clickAt] = 0.5f;
    const auto toneWav = writeWavFrom ("tone_440.wav", tone);
    const auto clickWav = writeWavFrom ("click.wav", click);

    auto twoChannelSong = [] ()
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (3);
        for (auto& ch : song.mixer)
            ch.volume = 1.0f;
        return song;
    };
    auto addBoss = [] (model::Project& song, int channel)
    {
        const auto id = song.addEffect (channel, "mrBoss");
        REQUIRE (id != model::invalidId);
        return id;
    };
    auto maxAbsDiff = [] (const Render& a, const Render& b, size_t from = 0, size_t shiftB = 0)
    {
        float m = 0.0f;
        for (size_t i = std::max (from, shiftB); i < std::min (a.left.size(), b.left.size() + shiftB); ++i)
            m = std::max ({ m, std::fabs (a.left[i] - b.left[i - shiftB]), std::fabs (a.right[i] - b.right[i - shiftB]) });
        return m;
    };
    auto peakIndex = [] (const Render& r)
    {
        size_t best = 0;
        float bestAbs = 0.0f;
        for (size_t i = 0; i < r.left.size(); ++i)
            if (std::fabs (r.left[i]) > bestAbs)
            {
                bestAbs = std::fabs (r.left[i]);
                best = i;
            }
        return best;
    };

    SECTION ("live render reports the constant 16-sample latency; telemetry is live; host bypass is an exact null against no effect")
    {
        auto withFx = twoChannelSong();
        const auto t = withFx.addTrack ("Tone", model::TrackKind::audio);
        withFx.findTrack (t)->mixerChannel = 1;
        withFx.addAudioClip (t, toneWav, 0.0, 8.0);
        auto dry = withFx;   // identical song without the effect
        const auto fxId = addBoss (withFx, 1);
        auto& fx = *withFx.findEffect (fxId);
        fx.params["type"] = 0.0f;
        fx.params["drive"] = 0.9f;
        fx.params["mix"] = 1.0f;
        fx.params["out_db"] = -1.0f;

        engine::ProjectPlayer active;
        active.prepare (sr, block);
        active.setProject (withFx);
        CHECK (active.channelLatencySamples (1) == 16);
        CHECK (active.outputLatencySamples() == 16);
        active.play();
        const auto rActive = render (active, static_cast<int> (1.5 * sr / block));
        REQUIRE (rActive.finite());

        engine::ProjectPlayer plain;
        plain.prepare (sr, block);
        plain.setProject (dry);
        CHECK (plain.channelLatencySamples (1) == 0);
        plain.play();
        const auto rDry = render (plain, static_cast<int> (1.5 * sr / block));
        REQUIRE (rDry.finite());
        CHECK (rDry.peak() > 0.2f);
        CHECK (maxAbsDiff (rActive, rDry, 24000, 16) > 0.01f);   // really processed, even once the delay is removed

        const auto* running = active.builtInEffect (fxId);
        REQUIRE (running != nullptr);
        const auto tel = dsp::mrBoss::readTelemetry (*running);
        CHECK (tel.inputRms > 0.1f);
        CHECK (tel.inputRms < 0.2f);
        CHECK (tel.outputRms > 0.05f);
        CHECK (tel.driveActivity > 0.1f);
        CHECK (tel.type == 0);
        CHECK (tel.oversample4x);
        CHECK (tel.active);

        // Host bypass: no latency, exact dry signal.
        withFx.findEffect (fxId)->bypassed = true;
        engine::ProjectPlayer bypassed;
        bypassed.prepare (sr, block);
        bypassed.setProject (withFx);
        CHECK (bypassed.channelLatencySamples (1) == 0);
        CHECK (bypassed.outputLatencySamples() == 0);
        bypassed.play();
        const auto rBypass = render (bypassed, static_cast<int> (1.5 * sr / block));
        REQUIRE (rBypass.finite());
        const float nullPeak = maxAbsDiff (rBypass, rDry);
        INFO ("host bypass null peak " << nullPeak);
        CHECK (nullPeak < 3.2e-6f);   // below -110 dBFS
    }

    SECTION ("ACTIVE off, MIX 0 and 1x oversampling null against the PDC-aligned dry below -110 dBFS")
    {
        auto base = twoChannelSong();
        const auto t = base.addTrack ("Tone", model::TrackKind::audio);
        base.findTrack (t)->mixerChannel = 1;
        base.addAudioClip (t, toneWav, 0.0, 8.0);
        engine::ProjectPlayer plain;
        plain.prepare (sr, block);
        plain.setProject (base);
        plain.play();
        const auto rDry = render (plain, static_cast<int> (1.0 * sr / block));
        REQUIRE (rDry.finite());

        struct Case { const char* name; float active, mix, os; int latency; };
        for (const auto& c : { Case { "ACTIVE off at full DRIVE and +12 dB", 0.0f, 1.0f, 1.0f, 16 },
                               Case { "MIX 0 percent", 1.0f, 0.0f, 1.0f, 16 },
                               Case { "ACTIVE off at 1x", 0.0f, 1.0f, 0.0f, 0 },
                               Case { "MIX 0 percent at 1x", 1.0f, 0.0f, 0.0f, 0 } })
        {
            INFO (c.name);
            auto song = base;
            const auto fxId = addBoss (song, 1);
            auto& fx = *song.findEffect (fxId);
            fx.params["drive"] = 1.0f;
            fx.params["out_db"] = c.active == 0.0f ? 12.0f : 0.0f;
            fx.params["active"] = c.active;
            fx.params["mix"] = c.mix;
            fx.params["oversample_4x"] = c.os;
            engine::ProjectPlayer player;
            player.prepare (sr, block);
            player.setProject (song);
            CHECK (player.channelLatencySamples (1) == c.latency);
            CHECK (player.outputLatencySamples() == c.latency);
            player.play();
            const auto r = render (player, static_cast<int> (1.0 * sr / block));
            REQUIRE (r.finite());
            // 1x: a loaded 1x setting crossfades in over its first 10 ms (the oversampling-mode switch), so compare once that has settled.
            const float nullPeak = maxAbsDiff (r, rDry, 1024, static_cast<size_t> (c.latency));
            INFO ("null peak " << nullPeak);
            CHECK (nullPeak < 3.2e-6f);
        }
    }

    SECTION ("small and large block sizes render the same audio")
    {
        auto song = twoChannelSong();
        const auto t = song.addTrack ("Tone", model::TrackKind::audio);
        song.findTrack (t)->mixerChannel = 1;
        song.addAudioClip (t, toneWav, 0.0, 8.0);
        const auto fxId = addBoss (song, 1);
        auto& fx = *song.findEffect (fxId);
        fx.params["type"] = 2.0f;
        fx.params["drive"] = 0.8f;
        fx.params["mix"] = 0.6f;

        const int totalSamples = 32768;
        auto renderWith = [&] (int blockLen)
        {
            engine::ProjectPlayer player;
            player.prepare (sr, 512);
            player.setProject (song);
            player.play();
            return render (player, totalSamples / blockLen, blockLen);
        };
        const auto rt = renderWith (64);
        const auto off = renderWith (512);
        REQUIRE (rt.finite());
        REQUIRE (off.finite());
        CHECK (rt.peak() > 0.1f);
        CHECK (maxAbsDiff (rt, off) < 3.2e-5f);   // below -90 dBFS
    }

    SECTION ("other channels are delayed by the Boss latency so a click stays aligned")
    {
        auto song = twoChannelSong();
        const auto t1 = song.addTrack ("Through", model::TrackKind::audio);
        const auto t2 = song.addTrack ("Parallel", model::TrackKind::audio);
        song.findTrack (t1)->mixerChannel = 1;
        song.findTrack (t2)->mixerChannel = 2;
        song.addAudioClip (t1, clickWav, 0.0, 4.0);
        song.addAudioClip (t2, clickWav, 0.0, 4.0);
        addBoss (song, 1);

        auto peakFor = [&] (bool muteThrough)
        {
            auto s = song;
            s.mixer[1].muted = muteThrough;
            s.mixer[2].muted = ! muteThrough;
            engine::ProjectPlayer player;
            player.prepare (sr, block);
            player.setProject (s);
            CHECK (player.channelLatencySamples (1) == 16);
            CHECK (player.outputLatencySamples() == 16);
            player.play();
            const auto r = render (player, static_cast<int> (0.5 * sr / block));
            REQUIRE (r.finite());
            REQUIRE (r.peak() > 0.05f);
            return peakIndex (r);
        };
        const auto throughFx = peakFor (false);
        const auto parallel = peakFor (true);
        INFO ("through " << throughFx << " parallel " << parallel);
        CHECK (throughFx == parallel);
        CHECK (throughFx == clickAt + 16);
    }

    SECTION ("an automation sweep of DRIVE keeps latency constant and changes only the sound")
    {
        auto swept = twoChannelSong();
        const auto t = swept.addTrack ("Tone", model::TrackKind::audio);
        swept.findTrack (t)->mixerChannel = 1;
        swept.addAudioClip (t, toneWav, 0.0, 8.0);
        const auto fxId = addBoss (swept, 1);
        swept.findEffect (fxId)->params["type"] = 0.0f;
        swept.findEffect (fxId)->params["drive"] = 0.0f;
        auto still = swept;   // same song with DRIVE fixed at 0
        const auto laneId = swept.addAutomationLane (model::AutomationTarget::effectParam, 1, fxId, "drive");
        REQUIRE (laneId != model::invalidId);
        auto* lane = swept.findLane (laneId);
        lane->setPoint ({ 0.0, 0.0f });
        lane->setPoint ({ 1.0, 0.0f });
        lane->setPoint ({ 3.0, 1.0f });

        auto renderSong = [&] (const model::Project& song, int blockLen, int* latency = nullptr)
        {
            engine::ProjectPlayer player;
            player.prepare (sr, 512);
            player.setProject (song);
            if (latency != nullptr)
                *latency = player.outputLatencySamples();
            player.play();
            const auto r = render (player, static_cast<int> (2.0 * sr / blockLen), blockLen);
            CHECK_FALSE (player.latencyChanged());
            CHECK (player.outputLatencySamples() == 16);
            return r;
        };
        int latency = 0;
        const auto rSweep = renderSong (swept, 128, &latency);
        const auto rStill = renderSong (still, 128);
        CHECK (latency == 16);
        REQUIRE (rSweep.finite());
        REQUIRE (rStill.finite());
        // Before the sweep starts (first beat = 0.5 s) the renders agree; at full DRIVE they do not.
        float earlyDiff = 0.0f;
        for (size_t i = 0; i < static_cast<size_t> (0.45 * sr); ++i)
            earlyDiff = std::max (earlyDiff, std::fabs (rSweep.left[i] - rStill.left[i]));
        CHECK (earlyDiff < 1.0e-4f);
        float lateDiff = 0.0f;
        for (size_t i = static_cast<size_t> (1.6 * sr); i < rSweep.left.size(); ++i)
            lateDiff = std::max (lateDiff, std::fabs (rSweep.left[i] - rStill.left[i]));
        INFO ("late difference " << lateDiff);
        CHECK (lateDiff > 0.01f);
        CHECK (rSweep.peak() < 2.0f);
    }

    folder.deleteRecursively();
}


TEST_CASE ("Mr Fab-pi engine integration: exact PDC in all modes, live and offline parity, bypass null, external side-chain, automation sweep", "[player][fabpi]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ms-fabpi-engine-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());

    auto writeWav = [&folder] (const juce::String& name, const std::vector<float>& samples)
    {
        const auto file = folder.getChildFile (name);
        const int frames = static_cast<int> (samples.size());
        juce::AudioBuffer<float> buf (2, frames);
        for (int i = 0; i < frames; ++i)
        {
            buf.setSample (0, i, samples[static_cast<size_t> (i)]);
            buf.setSample (1, i, samples[static_cast<size_t> (i)]);
        }
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat fmt;
        auto writer = fmt.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, frames));
        return file.getFullPathName().toStdString();
    };
    auto sineVec = [] (double seconds, double freq, float amp, double from = 0.0, double to = -1.0)
    {
        std::vector<float> v (static_cast<size_t> (seconds * sr), 0.0f);
        const size_t a = static_cast<size_t> (from * sr), b = to < 0.0 ? v.size() : std::min (v.size(), static_cast<size_t> (to * sr));
        for (size_t i = a; i < b; ++i)
            v[i] = amp * std::sin (2.0f * juce::MathConstants<float>::pi * static_cast<float> (freq) * static_cast<float> (i) / static_cast<float> (sr));
        return v;
    };

    const auto toneWav = writeWav ("tone_1k.wav", sineVec (4.0, 1000.0, 0.25f));
    const auto quietKHzWav = writeWav ("tone_3k_quiet.wav", sineVec (3.0, 3000.0, 0.1f));
    const auto keyWav = writeWav ("key_3k_burst.wav", sineVec (3.0, 3000.0, 0.8f, 0.35, 0.90));
    std::vector<float> click (static_cast<size_t> (2.0 * sr), 0.0f);
    const size_t clickAt = 4800;
    click[clickAt] = 0.5f;
    const auto clickWav = writeWav ("click.wav", click);

    auto channelSong = [] ()
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (3);
        for (auto& ch : song.mixer)
            ch.volume = 1.0f;
        return song;
    };
    auto addFab = [] (model::Project& song, int channel)
    {
        const auto id = song.addEffect (channel, "mrFabPi");
        REQUIRE (id != model::invalidId);
        return id;
    };
    auto setBell = [] (model::Project& song, model::Id id, float freq, float gain, float q = 1.0f)
    {
        auto& fx = *song.findEffect (id);
        fx.params["b01_enabled"] = 1.0f;
        fx.params["b01_shape"] = 0.0f;
        fx.params["b01_freq"] = freq;
        fx.params["b01_gain"] = gain;
        fx.params["b01_q"] = q;
    };
    auto maxAbsDiff = [] (const Render& a, const Render& b, size_t from = 0, size_t shiftA = 0)
    {
        // a is delayed by shiftA samples relative to b.
        float m = 0.0f;
        for (size_t i = std::max (from, shiftA); i < std::min (a.left.size(), b.left.size() + shiftA); ++i)
            m = std::max ({ m, std::fabs (a.left[i] - b.left[i - shiftA]), std::fabs (a.right[i] - b.right[i - shiftA]) });
        return m;
    };
    auto peakIdx = [] (const Render& r)
    {
        size_t best = 0;
        float bestAbs = 0.0f;
        for (size_t i = 0; i < r.left.size(); ++i)
            if (std::fabs (r.left[i]) > bestAbs)
            {
                bestAbs = std::fabs (r.left[i]);
                best = i;
            }
        return best;
    };
    auto rmsRange = [] (const std::vector<float>& v, size_t from, size_t to)
    {
        double sum = 0.0;
        for (size_t i = from; i < std::min (to, v.size()); ++i)
            sum += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return static_cast<float> (std::sqrt (sum / static_cast<double> (std::max<size_t> (1, to - from))));
    };

    struct ModeCase { const char* name; float mode; int latency; };
    const ModeCase modes[] {
        { "Zero Latency", 0.0f, 0 },
        { "Natural Phase", 1.0f, 16 },
        { "Linear Phase Medium", 2.0f, dsp::mrFabPi::linearPhaseLatency (1, sr) } };

    SECTION ("live render reports the exact delay of each mode; telemetry is live; host bypass is an exact null against no effect")
    {
        [&] ()
        {
        auto dry = channelSong();
        const auto t = dry.addTrack ("Tone", model::TrackKind::audio);
        dry.findTrack (t)->mixerChannel = 1;
        dry.addAudioClip (t, toneWav, 0.0, 8.0);
        engine::ProjectPlayer plain;
        plain.prepare (sr, block);
        plain.setProject (dry);
        CHECK (plain.channelLatencySamples (1) == 0);
        plain.play();
        const auto rDry = render (plain, static_cast<int> (1.5 * sr / block));
        REQUIRE (rDry.finite());
        CHECK (rDry.peak() > 0.2f);

        for (const auto& m : modes)
        {
            INFO (m.name);
            auto withFx = dry;
            const auto fxId = addFab (withFx, 1);
            setBell (withFx, fxId, 1000.0f, 6.0f);
            withFx.findEffect (fxId)->params["processingMode"] = m.mode;

            engine::ProjectPlayer active;
            active.prepare (sr, block);
            active.setProject (withFx);
            CHECK (active.channelLatencySamples (1) == m.latency);
            CHECK (active.outputLatencySamples() == m.latency);
            active.play();
            const auto rActive = render (active, static_cast<int> (1.5 * sr / block));
            REQUIRE (rActive.finite());
            // Really processed: a +6 dB bell at the tone's own frequency roughly doubles the level.
            const float rmsDry = rmsRange (rDry.left, static_cast<size_t> (0.9 * sr), static_cast<size_t> (1.4 * sr));
            const float rmsFx = rmsRange (rActive.left, static_cast<size_t> (0.9 * sr), static_cast<size_t> (1.4 * sr));
            INFO ("dry " << rmsDry << " fx " << rmsFx);
            CHECK (rmsFx > rmsDry * 1.8f);
            CHECK (rmsFx < rmsDry * 2.2f);

            const auto* running = active.builtInEffect (fxId);
            REQUIRE (running != nullptr);
            const auto tel = dsp::mrFabPi::readTelemetry (*running);
            CHECK (tel.latencySamples == m.latency);
            CHECK (tel.peakL > 0.2f);
            CHECK (tel.rmsL > 0.1f);
            CHECK (tel.active);

            // Host bypass: no latency, exact dry signal.
            withFx.findEffect (fxId)->bypassed = true;
            engine::ProjectPlayer bypassed;
            bypassed.prepare (sr, block);
            bypassed.setProject (withFx);
            CHECK (bypassed.channelLatencySamples (1) == 0);
            CHECK (bypassed.outputLatencySamples() == 0);
            bypassed.play();
            const auto rBypass = render (bypassed, static_cast<int> (1.5 * sr / block));
            REQUIRE (rBypass.finite());
            const float nullPeak = maxAbsDiff (rBypass, rDry);
            INFO ("host bypass null peak " << nullPeak);
            CHECK (nullPeak < 3.2e-6f);   // below -110 dBFS
        }
        } ();
    }

    SECTION ("ACTIVE off nulls against the PDC-aligned dry below -110 dBFS in every mode")
    {
        [&] ()
        {
        auto base = channelSong();
        const auto t = base.addTrack ("Tone", model::TrackKind::audio);
        base.findTrack (t)->mixerChannel = 1;
        base.addAudioClip (t, toneWav, 0.0, 8.0);
        engine::ProjectPlayer plain;
        plain.prepare (sr, block);
        plain.setProject (base);
        plain.play();
        const auto rDry = render (plain, static_cast<int> (1.0 * sr / block));
        REQUIRE (rDry.finite());

        for (const auto& m : modes)
        {
            INFO (m.name);
            auto song = base;
            const auto fxId = addFab (song, 1);
            setBell (song, fxId, 1000.0f, 12.0f);
            song.findEffect (fxId)->params["processingMode"] = m.mode;
            song.findEffect (fxId)->params["outputGainDb"] = 12.0f;
            song.findEffect (fxId)->params["active"] = 0.0f;
            engine::ProjectPlayer player;
            player.prepare (sr, block);
            player.setProject (song);
            CHECK (player.channelLatencySamples (1) == m.latency);   // the delay does not change with the switch
            CHECK (player.outputLatencySamples() == m.latency);
            player.play();
            const auto r = render (player, static_cast<int> (1.0 * sr / block));
            REQUIRE (r.finite());
            const float nullPeak = maxAbsDiff (r, rDry, 4096, static_cast<size_t> (m.latency));
            INFO ("null peak " << nullPeak);
            CHECK (nullPeak < 3.2e-6f);
        }
        } ();
    }

    SECTION ("other channels are delayed by the Fab-pi latency so a click stays aligned in every mode")
    {
        [&] ()
        {
        for (const auto& m : modes)
        {
            INFO (m.name);
            auto song = channelSong();
            const auto t1 = song.addTrack ("Through", model::TrackKind::audio);
            const auto t2 = song.addTrack ("Parallel", model::TrackKind::audio);
            song.findTrack (t1)->mixerChannel = 1;
            song.findTrack (t2)->mixerChannel = 2;
            song.addAudioClip (t1, clickWav, 0.0, 4.0);
            song.addAudioClip (t2, clickWav, 0.0, 4.0);
            const auto fxId = addFab (song, 1);
            song.findEffect (fxId)->params["processingMode"] = m.mode;   // no band active: the path is the delayed dry signal

            auto peakFor = [&] (bool muteThrough)
            {
                auto s = song;
                s.mixer[1].muted = muteThrough;
                s.mixer[2].muted = ! muteThrough;
                engine::ProjectPlayer player;
                player.prepare (sr, block);
                player.setProject (s);
                CHECK (player.channelLatencySamples (1) == m.latency);
                CHECK (player.outputLatencySamples() == m.latency);
                player.play();
                const auto r = render (player, static_cast<int> (0.5 * sr / block));
                REQUIRE (r.finite());
                REQUIRE (r.peak() > 0.05f);
                return peakIdx (r);
            };
            const auto through = peakFor (false);
            const auto parallel = peakFor (true);
            INFO ("through " << through << " parallel " << parallel);
            CHECK (through == parallel);
            CHECK (through == clickAt + static_cast<size_t> (m.latency));
        }
        } ();
    }

    SECTION ("small and large block sizes render the same audio")
    {
        [&] ()
        {
        for (const auto& m : { modes[0], modes[1] })
        {
            INFO (m.name);
            auto song = channelSong();
            const auto t = song.addTrack ("Tone", model::TrackKind::audio);
            song.findTrack (t)->mixerChannel = 1;
            song.addAudioClip (t, toneWav, 0.0, 8.0);
            const auto fxId = addFab (song, 1);
            setBell (song, fxId, 800.0f, 5.0f, 1.2f);
            song.findEffect (fxId)->params["processingMode"] = m.mode;
            song.findEffect (fxId)->params["characterMode"] = 1.0f;

            const int totalSamples = 32768;
            auto renderWith = [&] (int blockLen)
            {
                engine::ProjectPlayer player;
                player.prepare (sr, 512);
                player.setProject (song);
                player.play();
                return render (player, totalSamples / blockLen, blockLen);
            };
            const auto rt = renderWith (64);
            const auto off = renderWith (512);
            REQUIRE (rt.finite());
            REQUIRE (off.finite());
            CHECK (rt.peak() > 0.1f);
            CHECK (maxAbsDiff (rt, off) < 3.2e-5f);   // below -90 dBFS
        }
        } ();
    }

    SECTION ("external side-chain key ducks a dynamic band; an unconnected key leaves it alone")
    {
        [&] ()
        {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (3);
        for (auto& ch : song.mixer)
            ch.volume = 1.0f;
        song.mixer[2].muted = true;   // silent on the master, still feeds the key tap

        const auto tTarget = song.addTrack ("Pad", model::TrackKind::audio);
        const auto tKey = song.addTrack ("Key", model::TrackKind::audio);
        song.findTrack (tTarget)->mixerChannel = 1;
        song.findTrack (tKey)->mixerChannel = 2;
        song.addAudioClip (tTarget, quietKHzWav, 0.0, 6.0);
        song.addAudioClip (tKey, keyWav, 0.0, 6.0);

        const auto fxId = addFab (song, 1);
        setBell (song, fxId, 3000.0f, 0.0f, 2.0f);
        auto& fx = *song.findEffect (fxId);
        fx.params["processingMode"] = 1.0f;
        fx.params["b01_dynRange"] = -18.0f;
        fx.params["b01_dynThresh"] = -12.0f;    // the 3 kHz pad (-20 dBFS) is below it, the key (-2 dBFS) above
        fx.params["b01_dynExtSc"] = 1.0f;
        fx.sidechain = 2;

        engine::ProjectPlayer player;
        player.prepare (sr, block);
        player.setProject (song);
        player.play();
        const auto r = render (player, static_cast<int> (0.7 * sr / block));
        REQUIRE (r.finite());
        const auto* running = player.builtInEffect (fxId);
        REQUIRE (running != nullptr);
        const auto telDuring = dsp::mrFabPi::readTelemetry (*running);   // the key is still playing here
        CHECK (telDuring.bandDynGainDb[0] < -3.0f);
        const auto r2 = render (player, static_cast<int> (0.5 * sr / block));
        REQUIRE (r2.finite());

        const float rmsBefore = rmsRange (r.left, static_cast<size_t> (0.10 * sr), static_cast<size_t> (0.30 * sr));
        const float rmsDuring = rmsRange (r.left, static_cast<size_t> (0.55 * sr), static_cast<size_t> (0.69 * sr));
        INFO ("EXT SC rmsBefore=" << rmsBefore << ", rmsDuring=" << rmsDuring);
        CHECK (rmsBefore > 0.05f);
        CHECK (rmsDuring < rmsBefore * 0.6f);   // more than 4 dB of ducking from the external key

        // Disconnected: the band keys itself, and the quiet pad is under its threshold.
        song.findEffect (fxId)->sidechain = -1;
        engine::ProjectPlayer alone;
        alone.prepare (sr, block);
        alone.setProject (song);
        alone.play();
        const auto rAlone = render (alone, static_cast<int> (0.9 * sr / block));
        REQUIRE (rAlone.finite());
        const float aloneBefore = rmsRange (rAlone.left, static_cast<size_t> (0.10 * sr), static_cast<size_t> (0.30 * sr));
        const float aloneDuring = rmsRange (rAlone.left, static_cast<size_t> (0.55 * sr), static_cast<size_t> (0.85 * sr));
        INFO ("disconnected before=" << aloneBefore << ", during=" << aloneDuring);
        CHECK (aloneDuring > aloneBefore * 0.85f);
        CHECK (aloneDuring < aloneBefore * 1.15f);
        } ();
    }

    SECTION ("an automation sweep of a band's gain keeps latency constant and changes only the sound")
    {
        [&] ()
        {
        auto swept = channelSong();
        const auto t = swept.addTrack ("Tone", model::TrackKind::audio);
        swept.findTrack (t)->mixerChannel = 1;
        swept.addAudioClip (t, toneWav, 0.0, 8.0);
        const auto fxId = addFab (swept, 1);
        setBell (swept, fxId, 1000.0f, 0.0f);
        auto still = swept;   // the same song with the gain fixed at 0 dB
        const auto laneId = swept.addAutomationLane (model::AutomationTarget::effectParam, 1, fxId, "b01_gain");
        REQUIRE (laneId != model::invalidId);
        auto* lane = swept.findLane (laneId);
        lane->setPoint ({ 0.0, 0.0f });   // lane values are the parameter's own units: 0 dB, then up to +12 dB
        lane->setPoint ({ 1.0, 0.0f });
        lane->setPoint ({ 3.0, 12.0f });

        auto renderSong = [&] (const model::Project& s, int blockLen, int* latency = nullptr)
        {
            engine::ProjectPlayer player;
            player.prepare (sr, 512);
            player.setProject (s);
            if (latency != nullptr)
                *latency = player.outputLatencySamples();
            player.play();
            const auto r = render (player, static_cast<int> (2.0 * sr / blockLen), blockLen);
            CHECK_FALSE (player.latencyChanged());
            CHECK (player.outputLatencySamples() == 16);
            return r;
        };
        int latency = 0;
        const auto rSweep = renderSong (swept, 128, &latency);
        const auto rStill = renderSong (still, 128);
        CHECK (latency == 16);
        REQUIRE (rSweep.finite());
        REQUIRE (rStill.finite());
        float earlyDiff = 0.0f;
        for (size_t i = 0; i < static_cast<size_t> (0.45 * sr); ++i)
            earlyDiff = std::max (earlyDiff, std::fabs (rSweep.left[i] - rStill.left[i]));
        CHECK (earlyDiff < 1.0e-4f);
        float lateDiff = 0.0f;
        for (size_t i = static_cast<size_t> (1.6 * sr); i < rSweep.left.size(); ++i)
            lateDiff = std::max (lateDiff, std::fabs (rSweep.left[i] - rStill.left[i]));
        INFO ("late difference " << lateDiff);
        CHECK (lateDiff > 0.05f);
        CHECK (rSweep.peak() < 4.0f);
        } ();
    }

    folder.deleteRecursively();
}

TEST_CASE ("Mr Soother engine integration: exact PDC, bypass null, external key ducking and disconnected-key safety, block-size independence, audition exclusion", "[player][soother]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ms-soother-engine-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());

    auto writeWav = [&folder] (const juce::String& name, const std::vector<float>& samples)
    {
        const auto file = folder.getChildFile (name);
        const int frames = static_cast<int> (samples.size());
        juce::AudioBuffer<float> buf (2, frames);
        for (int i = 0; i < frames; ++i)
        {
            buf.setSample (0, i, samples[static_cast<size_t> (i)]);
            buf.setSample (1, i, samples[static_cast<size_t> (i)]);
        }
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat fmt;
        auto writer = fmt.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, frames));
        return file.getFullPathName().toStdString();
    };
    auto sineVec = [] (double seconds, double freq, float amp, double from = 0.0, double to = -1.0)
    {
        std::vector<float> v (static_cast<size_t> (seconds * sr), 0.0f);
        const size_t a = static_cast<size_t> (from * sr), b = to < 0.0 ? v.size() : std::min (v.size(), static_cast<size_t> (to * sr));
        for (size_t i = a; i < b; ++i)
            v[i] = amp * std::sin (2.0f * juce::MathConstants<float>::pi * static_cast<float> (freq) * static_cast<float> (i) / static_cast<float> (sr));
        return v;
    };
    auto noiseVec = [] (double seconds, float amp, std::uint32_t seed)
    {
        std::vector<float> v (static_cast<size_t> (seconds * sr), 0.0f);
        std::uint32_t s = seed;
        for (auto& x : v)
        {
            s = s * 1664525u + 1013904223u;
            x = amp * (static_cast<float> (s >> 8) / 8388608.0f - 1.0f);
        }
        return v;
    };
    auto plus = [] (std::vector<float> a, const std::vector<float>& b)
    {
        for (size_t i = 0; i < a.size() && i < b.size(); ++i)
            a[i] += b[i];
        return a;
    };

    // A tonal program (a prominent 3.15 kHz partial over a faint bed), a flat noise pad, a lead-like key and a click.
    const auto toneWav = writeWav ("tone_3k15.wav", plus (sineVec (4.0, 3150.0, 0.2f), noiseVec (4.0, 0.004f, 5u)));
    const auto padWav = writeWav ("pad_noise.wav", noiseVec (4.0, 0.05f, 9u));
    const auto keyWav = writeWav ("key_lead.wav", plus (sineVec (4.0, 1150.0, 0.5f, 0.35, 2.4), sineVec (4.0, 2600.0, 0.4f, 0.35, 2.4)));
    std::vector<float> click (static_cast<size_t> (2.0 * sr), 0.0f);
    const size_t clickAt = 4800;
    click[clickAt] = 0.5f;
    const auto clickWav = writeWav ("click.wav", click);

    auto channelSong = [] ()
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (3);
        for (auto& ch : song.mixer)
            ch.volume = 1.0f;
        return song;
    };
    auto addSoother = [] (model::Project& song, int channel)
    {
        const auto id = song.addEffect (channel, "mrSoother");
        REQUIRE (id != model::invalidId);
        return id;
    };
    // Strong, simple settings: the prominent partial is cut by the full 12 dB allowed.
    auto strong = [] (model::Project& song, model::Id id)
    {
        auto& fx = *song.findEffect (id);
        for (const char* band : { "b01_enabled", "b02_enabled" })
            fx.params[band] = 0.0f;
        fx.params["depth"] = 100.0f;
        fx.params["detail"] = 60.0f;
        fx.params["maxCutDb"] = 12.0f;
        fx.params["mix"] = 100.0f;
        fx.params["lowHz"] = 200.0f;
        fx.params["highHz"] = 8000.0f;
    };
    auto maxAbsDiff = [] (const Render& a, const Render& b, size_t from = 0, size_t shiftA = 0)
    {
        // a is delayed by shiftA samples relative to b.
        float m = 0.0f;
        for (size_t i = std::max (from, shiftA); i < std::min (a.left.size(), b.left.size() + shiftA); ++i)
            m = std::max ({ m, std::fabs (a.left[i] - b.left[i - shiftA]), std::fabs (a.right[i] - b.right[i - shiftA]) });
        return m;
    };
    auto peakIdx = [] (const Render& r)
    {
        size_t best = 0;
        float bestAbs = 0.0f;
        for (size_t i = 0; i < r.left.size(); ++i)
            if (std::fabs (r.left[i]) > bestAbs)
            {
                bestAbs = std::fabs (r.left[i]);
                best = i;
            }
        return best;
    };
    auto rmsRange = [] (const std::vector<float>& v, size_t from, size_t to)
    {
        double sum = 0.0;
        for (size_t i = from; i < std::min (to, v.size()); ++i)
            sum += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return static_cast<float> (std::sqrt (sum / static_cast<double> (std::max<size_t> (1, to - from))));
    };
    // Magnitude of the component at f over whole cycles starting at `from`.
    auto toneMag = [] (const std::vector<float>& v, double f, size_t from, double seconds)
    {
        const double cycles = std::floor (seconds * f);
        const size_t count = static_cast<size_t> (std::llround (cycles * sr / f));
        double re = 0.0, im = 0.0;
        for (size_t i = from; i < from + count && i < v.size(); ++i)
        {
            const double ph = 2.0 * 3.14159265358979323846 * f * static_cast<double> (i) / sr;
            re += static_cast<double> (v[i]) * std::cos (ph);
            im -= static_cast<double> (v[i]) * std::sin (ph);
        }
        return std::sqrt (re * re + im * im);
    };
    auto dbRatio = [] (double a, double b) { return 20.0 * std::log10 (std::max (1.0e-12, a) / std::max (1.0e-12, b)); };

    struct PathCase { const char* name; float quality; float phase; float lowLatency; int latency; };
    const PathCase paths[] {
        { "Normal, Minimum", 0.0f, 0.0f, 0.0f, 1024 },
        { "High, Linear", 1.0f, 1.0f, 0.0f, 1024 },
        { "Ultra, Minimum", 2.0f, 0.0f, 0.0f, 1024 },
        { "Low-latency tracking", 0.0f, 0.0f, 1.0f, 0 } };

    SECTION ("live render reports the exact delay of each path; telemetry is live; host bypass is an exact null against no effect")
    {
        [&] ()
        {
        auto dry = channelSong();
        const auto t = dry.addTrack ("Tone", model::TrackKind::audio);
        dry.findTrack (t)->mixerChannel = 1;
        dry.addAudioClip (t, toneWav, 0.0, 8.0);
        engine::ProjectPlayer plain;
        plain.prepare (sr, block);
        plain.setProject (dry);
        CHECK (plain.channelLatencySamples (1) == 0);
        plain.play();
        const auto rDry = render (plain, static_cast<int> (1.5 * sr / block));
        REQUIRE (rDry.finite());
        CHECK (rDry.peak() > 0.15f);

        for (const auto& m : paths)
        {
            INFO (m.name);
            auto withFx = dry;
            const auto fxId = addSoother (withFx, 1);
            strong (withFx, fxId);
            auto& fx = *withFx.findEffect (fxId);
            fx.params["quality"] = m.quality;
            fx.params["phase"] = m.phase;
            fx.params["lowLatency"] = m.lowLatency;

            engine::ProjectPlayer active;
            active.prepare (sr, block);
            active.setProject (withFx);
            CHECK (active.channelLatencySamples (1) == m.latency);
            CHECK (active.outputLatencySamples() == m.latency);
            active.play();
            const auto rActive = render (active, static_cast<int> (1.5 * sr / block));
            REQUIRE (rActive.finite());
            CHECK_FALSE (active.latencyChanged());   // the delay the player reported is the delay it kept

            // Really processed: the prominent partial is cut by at least 3 dB once the cut has settled.
            const size_t from = static_cast<size_t> (1.0 * sr);
            const double cut = dbRatio (toneMag (rActive.left, 3150.0, from + static_cast<size_t> (m.latency), 0.3), toneMag (rDry.left, 3150.0, from, 0.3));
            INFO ("3.15 kHz partial: " << cut << " dB");
            CHECK (cut <= -3.0);

            const auto* running = active.builtInEffect (fxId);
            REQUIRE (running != nullptr);
            const auto tel = dsp::mrSoother::readTelemetry (*running);
            CHECK (tel.latencySamples == m.latency);
            CHECK (tel.activeLowLatency == (m.lowLatency > 0.5f));
            CHECK (tel.peakDbL > -30.0f);
            CHECK (tel.deepestCutDb > 3.0f);
            CHECK (tel.keyStatus == dsp::mrSoother::KeyStatus::internal);

            // Host bypass: no latency, exact dry signal.
            withFx.findEffect (fxId)->bypassed = true;
            engine::ProjectPlayer bypassed;
            bypassed.prepare (sr, block);
            bypassed.setProject (withFx);
            CHECK (bypassed.channelLatencySamples (1) == 0);
            CHECK (bypassed.outputLatencySamples() == 0);
            bypassed.play();
            const auto rBypass = render (bypassed, static_cast<int> (1.5 * sr / block));
            REQUIRE (rBypass.finite());
            const float nullPeak = maxAbsDiff (rBypass, rDry);
            INFO ("host bypass null peak " << nullPeak);
            CHECK (nullPeak < 3.2e-6f);   // below -110 dBFS
        }
        } ();
    }

    SECTION ("Depth 0 and Mix 0 null against the PDC-aligned dry below -100 dBFS on every path")
    {
        [&] ()
        {
        auto base = channelSong();
        const auto t = base.addTrack ("Tone", model::TrackKind::audio);
        base.findTrack (t)->mixerChannel = 1;
        base.addAudioClip (t, toneWav, 0.0, 8.0);
        engine::ProjectPlayer plain;
        plain.prepare (sr, block);
        plain.setProject (base);
        plain.play();
        const auto rDry = render (plain, static_cast<int> (1.0 * sr / block));
        REQUIRE (rDry.finite());

        for (const auto& m : paths)
            for (const bool useMix : { false, true })
            {
                INFO (m.name << (useMix ? ", Mix 0" : ", Depth 0"));
                auto song = base;
                const auto fxId = addSoother (song, 1);
                strong (song, fxId);
                auto& fx = *song.findEffect (fxId);
                fx.params["quality"] = m.quality;
                fx.params["phase"] = m.phase;
                fx.params["lowLatency"] = m.lowLatency;
                fx.params[useMix ? "mix" : "depth"] = 0.0f;
                engine::ProjectPlayer player;
                player.prepare (sr, block);
                player.setProject (song);
                CHECK (player.channelLatencySamples (1) == m.latency);
                player.play();
                const auto r = render (player, static_cast<int> (1.0 * sr / block));
                REQUIRE (r.finite());
                const float nullPeak = maxAbsDiff (r, rDry, 4096, static_cast<size_t> (m.latency));
                INFO ("null peak " << nullPeak);
                CHECK (nullPeak < 1.0e-5f);
            }
        } ();
    }

    SECTION ("other channels are delayed by the Soother latency so a click stays aligned on every path")
    {
        [&] ()
        {
        for (const auto& m : paths)
        {
            INFO (m.name);
            auto song = channelSong();
            const auto t1 = song.addTrack ("Through", model::TrackKind::audio);
            const auto t2 = song.addTrack ("Parallel", model::TrackKind::audio);
            song.findTrack (t1)->mixerChannel = 1;
            song.findTrack (t2)->mixerChannel = 2;
            song.addAudioClip (t1, clickWav, 0.0, 4.0);
            song.addAudioClip (t2, clickWav, 0.0, 4.0);
            const auto fxId = addSoother (song, 1);
            auto& fx = *song.findEffect (fxId);
            fx.params["depth"] = 0.0f;   // nothing is cut: the path is the delayed dry signal
            fx.params["quality"] = m.quality;
            fx.params["phase"] = m.phase;
            fx.params["lowLatency"] = m.lowLatency;

            auto peakFor = [&] (bool muteThrough)
            {
                auto s = song;
                s.mixer[1].muted = muteThrough;
                s.mixer[2].muted = ! muteThrough;
                engine::ProjectPlayer player;
                player.prepare (sr, block);
                player.setProject (s);
                CHECK (player.channelLatencySamples (1) == m.latency);
                CHECK (player.outputLatencySamples() == m.latency);
                player.play();
                const auto r = render (player, static_cast<int> (0.5 * sr / block));
                REQUIRE (r.finite());
                REQUIRE (r.peak() > 0.05f);
                return peakIdx (r);
            };
            const auto through = peakFor (false);
            const auto parallel = peakFor (true);
            INFO ("through " << through << " parallel " << parallel);
            CHECK (through == parallel);
            CHECK (through == clickAt + static_cast<size_t> (m.latency));
        }
        } ();
    }

    SECTION ("small and large block sizes render the same audio")
    {
        [&] ()
        {
        for (const auto& m : { paths[0], paths[1], paths[3] })
        {
            INFO (m.name);
            auto song = channelSong();
            const auto t = song.addTrack ("Tone", model::TrackKind::audio);
            song.findTrack (t)->mixerChannel = 1;
            song.addAudioClip (t, toneWav, 0.0, 8.0);
            const auto fxId = addSoother (song, 1);
            strong (song, fxId);
            auto& fx = *song.findEffect (fxId);
            fx.params["quality"] = m.quality;
            fx.params["phase"] = m.phase;
            fx.params["lowLatency"] = m.lowLatency;

            const int totalSamples = 65536;
            auto renderWith = [&] (int blockLen)
            {
                engine::ProjectPlayer player;
                player.prepare (sr, 512);
                player.setProject (song);
                player.play();
                return render (player, totalSamples / blockLen, blockLen);
            };
            const auto rt = renderWith (64);
            const auto off = renderWith (512);
            REQUIRE (rt.finite());
            REQUIRE (off.finite());
            CHECK (rt.peak() > 0.05f);
            CHECK (maxAbsDiff (rt, off) < 3.2e-5f);   // below -90 dBFS
        }
        } ();
    }

    SECTION ("an external key ducks the program where the key is; a disconnected, silent or absent key never does")
    {
        [&] ()
        {
        auto build = [&] (bool withProgram, int keyChannel, bool keyHasAudio = true)
        {
            model::Project song;
            song.bpm = 120.0;
            song.mixer.resize (3);
            for (auto& ch : song.mixer)
                ch.volume = 1.0f;
            song.mixer[2].muted = true;   // the key is silent on the master but still feeds the key tap
            const auto tPad = song.addTrack ("Pad", model::TrackKind::audio);
            const auto tKey = song.addTrack ("Key", model::TrackKind::audio);
            song.findTrack (tPad)->mixerChannel = 1;
            song.findTrack (tKey)->mixerChannel = 2;
            if (withProgram)
                song.addAudioClip (tPad, padWav, 0.0, 6.0);
            if (keyHasAudio)
                song.addAudioClip (tKey, keyWav, 0.0, 6.0);
            const auto fxId = addSoother (song, 1);
            strong (song, fxId);
            auto& fx = *song.findEffect (fxId);
            fx.params["keyMode"] = 1.0f;
            fx.params["mode"] = 1.0f;
            fx.params["detail"] = 40.0f;
            fx.params["attackMs"] = 5.0f;
            fx.params["releaseMs"] = 100.0f;
            fx.sidechain = keyChannel;
            return std::make_pair (song, fxId);
        };
        auto renderSeconds = [&] (const model::Project& song, double seconds, std::vector<const dsp::Effect*>* tap = nullptr, model::Id id = model::invalidId)
        {
            engine::ProjectPlayer player;
            player.prepare (sr, block);
            player.setProject (song);
            player.play();
            auto r = render (player, static_cast<int> (seconds * sr / block));
            if (tap != nullptr)
                tap->push_back (player.builtInEffect (id));
            return r;
        };
        const size_t lat = 1024;

        // The pad on its own: the reference (no effect).
        auto noFx = build (true, 2).first;
        noFx.mixer[1].effects.clear();
        const auto rPlain = renderSeconds (noFx, 2.0);
        REQUIRE (rPlain.finite());

        // Connected to the key track: ducked at the key's partials, protected elsewhere, recovered after the key.
        {
            auto [song, fxId] = build (true, 2);
            engine::ProjectPlayer player;
            player.prepare (sr, block);
            player.setProject (song);
            player.play();
            const auto r = render (player, static_cast<int> (1.7 * sr / block));
            REQUIRE (r.finite());
            const auto* running = player.builtInEffect (fxId);
            REQUIRE (running != nullptr);
            const auto tel = dsp::mrSoother::readTelemetry (*running);
            CHECK (tel.keyStatus == dsp::mrSoother::KeyStatus::connectedActive);   // the key plays until 2.4 s
            CHECK (tel.deepestCutDb > 1.0f);
            const size_t from = static_cast<size_t> (1.0 * sr);
            const double duck1150 = dbRatio (toneMag (r.left, 1150.0, from + lat, 0.4), toneMag (rPlain.left, 1150.0, from, 0.4));
            const double duck2600 = dbRatio (toneMag (r.left, 2600.0, from + lat, 0.4), toneMag (rPlain.left, 2600.0, from, 0.4));
            const double keep5200 = dbRatio (toneMag (r.left, 5200.0, from + lat, 0.4), toneMag (rPlain.left, 5200.0, from, 0.4));
            INFO ("ducking at 1150 Hz " << duck1150 << " dB, 2600 Hz " << duck2600 << " dB, protected 5200 Hz " << keep5200 << " dB");
            CHECK (duck1150 <= -1.5);
            CHECK (duck2600 <= -1.0);
            CHECK (keep5200 >= -0.5);
        }

        // Disconnected: a request for an external key with no key route is Missing and never self-keys: an exact null.
        {
            auto [song, fxId] = build (true, -1);
            engine::ProjectPlayer player;
            player.prepare (sr, block);
            player.setProject (song);
            player.play();
            const auto r = render (player, static_cast<int> (2.0 * sr / block));
            REQUIRE (r.finite());
            const auto* running = player.builtInEffect (fxId);
            REQUIRE (running != nullptr);
            CHECK (dsp::mrSoother::readTelemetry (*running).keyStatus == dsp::mrSoother::KeyStatus::missing);
            const float nullPeak = maxAbsDiff (r, rPlain, 4096, lat);
            INFO ("disconnected key null " << nullPeak);
            CHECK (nullPeak < 1.0e-5f);
        }

        // Connected to a track that carries no audio: silent key, no cut.
        {
            auto [song, fxId] = build (true, 2, false);
            engine::ProjectPlayer player;
            player.prepare (sr, block);
            player.setProject (song);
            player.play();
            const auto r = render (player, static_cast<int> (1.5 * sr / block));
            REQUIRE (r.finite());
            const auto* running = player.builtInEffect (fxId);
            REQUIRE (running != nullptr);
            CHECK (dsp::mrSoother::readTelemetry (*running).keyStatus == dsp::mrSoother::KeyStatus::connectedSilent);
            CHECK (maxAbsDiff (r, rPlain, 4096, lat) < 1.0e-5f);
        }

        // A key route that loops back (the effect's own channel) or that no longer exists (a deleted track) is refused:
        // the effect is Missing, never self-keys, and the program passes through as an exact null.
        for (const int badKey : { 1, 7 })
        {
            auto [song, fxId] = build (true, badKey);
            INFO ("key route " << badKey);
            engine::ProjectPlayer player;
            player.prepare (sr, block);
            player.setProject (song);
            player.play();
            const auto r = render (player, static_cast<int> (2.0 * sr / block));
            REQUIRE (r.finite());
            const auto* running = player.builtInEffect (fxId);
            REQUIRE (running != nullptr);
            CHECK (dsp::mrSoother::readTelemetry (*running).keyStatus == dsp::mrSoother::KeyStatus::missing);
            CHECK (maxAbsDiff (r, rPlain, 4096, lat) < 1.0e-5f);
        }

        // A silent program with a loud key: the output stays silent (the key never leaks into the program).
        {
            auto [song, fxId] = build (false, 2);
            engine::ProjectPlayer player;
            player.prepare (sr, block);
            player.setProject (song);
            player.play();
            const auto r = render (player, static_cast<int> (1.5 * sr / block));
            REQUIRE (r.finite());
            CHECK (r.peak() < 1.0e-6f);
        }
        } ();
    }

    SECTION ("an automation sweep of Mix keeps the latency constant and changes only the sound")
    {
        [&] ()
        {
        auto swept = channelSong();
        const auto t = swept.addTrack ("Tone", model::TrackKind::audio);
        swept.findTrack (t)->mixerChannel = 1;
        swept.addAudioClip (t, toneWav, 0.0, 8.0);
        const auto fxId = addSoother (swept, 1);
        strong (swept, fxId);
        swept.findEffect (fxId)->params["mix"] = 0.0f;
        auto still = swept;   // the same song with Mix fixed at 0 %
        const auto laneId = swept.addAutomationLane (model::AutomationTarget::effectParam, 1, fxId, "mix");
        REQUIRE (laneId != model::invalidId);
        auto* lane = swept.findLane (laneId);
        lane->setPoint ({ 0.0, 0.0f });   // lane values are the parameter's own units: 0 %, then up to 100 %
        lane->setPoint ({ 1.0, 0.0f });
        lane->setPoint ({ 3.0, 100.0f });

        auto renderSong = [&] (const model::Project& s, int blockLen, int* latency = nullptr)
        {
            engine::ProjectPlayer player;
            player.prepare (sr, 512);
            player.setProject (s);
            if (latency != nullptr)
                *latency = player.outputLatencySamples();
            player.play();
            const auto r = render (player, static_cast<int> (2.0 * sr / blockLen), blockLen);
            CHECK_FALSE (player.latencyChanged());
            CHECK (player.outputLatencySamples() == 1024);
            return r;
        };
        int latency = 0;
        const auto rSweep = renderSong (swept, 128, &latency);
        const auto rStill = renderSong (still, 128);
        CHECK (latency == 1024);
        REQUIRE (rSweep.finite());
        REQUIRE (rStill.finite());
        float earlyDiff = 0.0f;
        for (size_t i = 0; i < static_cast<size_t> (0.45 * sr); ++i)
            earlyDiff = std::max (earlyDiff, std::fabs (rSweep.left[i] - rStill.left[i]));
        CHECK (earlyDiff < 1.0e-4f);
        float lateDiff = 0.0f;
        for (size_t i = static_cast<size_t> (1.7 * sr); i < rSweep.left.size(); ++i)
            lateDiff = std::max (lateDiff, std::fabs (rSweep.left[i] - rStill.left[i]));
        INFO ("late difference " << lateDiff);
        CHECK (lateDiff > 0.05f);
        CHECK (rSweep.peak() < 4.0f);
        } ();
    }

    SECTION ("live auditions never reach a fresh render (offline export, freeze, stems) or the saved state")
    {
        [&] ()
        {
        auto song = channelSong();
        const auto t = song.addTrack ("Tone", model::TrackKind::audio);
        song.findTrack (t)->mixerChannel = 1;
        song.addAudioClip (t, toneWav, 0.0, 8.0);
        const auto fxId = addSoother (song, 1);
        strong (song, fxId);

        engine::ProjectPlayer normal;
        normal.prepare (sr, block);
        normal.setProject (song);
        normal.play();
        const auto rNormal = render (normal, static_cast<int> (1.2 * sr / block));
        REQUIRE (rNormal.finite());

        // A live player with Delta engaged: the audition is audible there...
        engine::ProjectPlayer live;
        live.prepare (sr, block);
        live.setProject (song);
        auto* running = const_cast<dsp::Effect*> (live.builtInEffect (fxId));
        REQUIRE (running != nullptr);
        const auto savedBefore = running->saveState();
        dsp::mrSoother::setAuditionMode (*running, dsp::mrSoother::AuditionMode::delta);
        live.play();
        const auto rLive = render (live, static_cast<int> (1.2 * sr / block));
        REQUIRE (rLive.finite());
        CHECK (dsp::mrSoother::auditionMode (*running) == dsp::mrSoother::AuditionMode::delta);
        CHECK (maxAbsDiff (rLive, rNormal) > 0.05f);
        // Delta plays what was removed (the 12 dB cut of the partial), so it is far from the normal output.
        CHECK (rmsRange (rLive.left, static_cast<size_t> (0.8 * sr), static_cast<size_t> (1.1 * sr))
               > 1.5f * rmsRange (rNormal.left, static_cast<size_t> (0.8 * sr), static_cast<size_t> (1.1 * sr)));
        // ...but it is not part of the effect's saved state...
        CHECK (running->saveState() == savedBefore);

        // ...and a render that starts from the same project (offline export, freeze, stems) is the normal sound.
        engine::ProjectPlayer exported;
        exported.prepare (sr, 8192);
        exported.setProject (song);
        const auto* exportFx = exported.builtInEffect (fxId);
        REQUIRE (exportFx != nullptr);
        CHECK (dsp::mrSoother::auditionMode (*exportFx) == dsp::mrSoother::AuditionMode::normal);
        exported.play();
        const auto rExport = render (exported, static_cast<int> (1.2 * sr / 8192) + 1, 8192);
        REQUIRE (rExport.finite());
        float worst = 0.0f;
        for (size_t i = 0; i < rNormal.left.size(); ++i)
            worst = std::max (worst, std::fabs (rExport.left[i] - rNormal.left[i]));
        INFO ("export versus normal live render: " << worst);
        CHECK (worst < 3.2e-5f);
        } ();
    }

    folder.deleteRecursively();
}

TEST_CASE ("Mr Vocal Studio integrates with ProjectPlayer: PDC alignment, Tracking vs Mixing, bypass null, external sidechain to Mr. Soother child and offline export parity",
           "[player][vocalstudio]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ms-vocalstudio-player-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());

    auto writeWav = [&] (const char* name, const std::vector<float>& mono)
    {
        const auto file = folder.getChildFile (name);
        const int frames = static_cast<int> (mono.size());
        juce::AudioBuffer<float> buf (2, frames);
        for (int i = 0; i < frames; ++i)
        {
            buf.setSample (0, i, mono[static_cast<size_t> (i)]);
            buf.setSample (1, i, mono[static_cast<size_t> (i)]);
        }
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat fmt;
        auto writer = fmt.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                       .withSampleRate (sr)
                                                       .withNumChannels (2)
                                                       .withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, frames));
        return file.getFullPathName().toStdString();
    };

    auto sineVec = [] (double seconds, double freq, float amp, double from = 0.0, double to = -1.0)
    {
        std::vector<float> v (static_cast<size_t> (seconds * sr), 0.0f);
        const size_t a = static_cast<size_t> (from * sr);
        const size_t b = to < 0.0 ? v.size() : std::min (v.size(), static_cast<size_t> (to * sr));
        for (size_t i = a; i < b; ++i)
            v[i] = amp * std::sin (2.0f * juce::MathConstants<float>::pi * static_cast<float> (freq) * static_cast<float> (i) / static_cast<float> (sr));
        return v;
    };

    std::vector<float> click (static_cast<size_t> (2.0 * sr), 0.0f);
    const size_t clickAt = 4800;
    click[clickAt] = 0.5f;
    const auto clickWav = writeWav ("vs_click.wav", click);

    std::vector<float> pad (static_cast<size_t> (3.0 * sr), 0.0f);
    {
        std::uint32_t s = 17u;
        for (auto& x : pad)
        {
            s = s * 1664525u + 1013904223u;
            x = 0.05f * (static_cast<float> (s >> 8) / 8388608.0f - 1.0f);
        }
    }
    const auto padWav = writeWav ("vs_pad.wav", pad);
    const auto keyWav = writeWav ("vs_key.wav", sineVec (3.0, 1400.0, 0.45f, 0.2, 2.5));
    const auto toneWav = writeWav ("vs_tone.wav", sineVec (3.0, 260.0, 0.25f));

    auto makeSong = [] ()
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (3);
        for (auto& ch : song.mixer)
            ch.volume = 1.0f;
        return song;
    };

    auto peakIdx = [] (const Render& r)
    {
        size_t best = 0;
        float bestAbs = 0.0f;
        for (size_t i = 0; i < r.left.size(); ++i)
            if (std::fabs (r.left[i]) > bestAbs)
            {
                bestAbs = std::fabs (r.left[i]);
                best = i;
            }
        return best;
    };

    // Helper: build a rack state with ONLY 03b mrSoother enabled (either depth=0 for unity PDC or ext sidechain)
    auto makeSootherChildState = [] (float depth, float keyMode)
    {
        auto tmp = dsp::createEffect (dsp::EffectType::mrVocalStudio);
        REQUIRE (tmp != nullptr);
        const auto st = dsp::mrVocalStudio::readRackState (*tmp);
        std::string cid;
        for (const auto& c : st.children)
            if (c.effectType == "mrSoother")
                cid = c.childId;
        REQUIRE_FALSE (cid.empty());
        REQUIRE (dsp::mrVocalStudio::setChildBypass (*tmp, cid, false));
        REQUIRE (dsp::mrVocalStudio::setChildParam (*tmp, cid, "depth", depth));
        REQUIRE (dsp::mrVocalStudio::setChildParam (*tmp, cid, "detail", 60.0f));
        REQUIRE (dsp::mrVocalStudio::setChildParam (*tmp, cid, "maxCutDb", 10.0f));
        REQUIRE (dsp::mrVocalStudio::setChildParam (*tmp, cid, "keyMode", keyMode));
        REQUIRE (dsp::mrVocalStudio::setChildParam (*tmp, cid, "mode", 1.0f));
        return tmp->saveState();
    };

    SECTION ("PDC aligns parallel channels in Mixing and drops to 0 in Tracking; host bypass nulls dry")
    {
        const auto sootherUnityState = makeSootherChildState (0.0f, 0.0f);
        auto song = makeSong();
        const auto t1 = song.addTrack ("Through", model::TrackKind::audio);
        const auto t2 = song.addTrack ("Parallel", model::TrackKind::audio);
        song.findTrack (t1)->mixerChannel = 1;
        song.findTrack (t2)->mixerChannel = 2;
        song.addAudioClip (t1, clickWav, 0.0, 4.0);
        song.addAudioClip (t2, clickWav, 0.0, 4.0);
        const auto fxId = song.addEffect (1, "mrVocalStudio");
        REQUIRE (fxId != model::invalidId);
        song.findEffect (fxId)->pluginState = sootherUnityState;

        // Mixing mode: 1024-sample latency from active mrSoother child, parallel track aligned to exact sample
        {
            auto s1 = song; s1.mixer[2].muted = true;
            auto s2 = song; s2.mixer[1].muted = true;
            engine::ProjectPlayer p1, p2;
            p1.prepare (sr, block); p1.setProject (s1);
            p2.prepare (sr, block); p2.setProject (s2);
            CHECK (p1.channelLatencySamples (1) == 1024);
            CHECK (p1.outputLatencySamples() == 1024);
            p1.play(); p2.play();
            const auto r1 = render (p1, static_cast<int> (0.5 * sr / block));
            const auto r2 = render (p2, static_cast<int> (0.5 * sr / block));
            CHECK (peakIdx (r1) == peakIdx (r2));
            CHECK (peakIdx (r1) == clickAt + 1024);
        }

        // Tracking mode: mrSoother switches to 0-sample low-latency path
        {
            auto trk = song;
            trk.findEffect (fxId)->params["trackingMode"] = 1.0f;
            engine::ProjectPlayer p;
            p.prepare (sr, block);
            p.setProject (trk);
            CHECK (p.channelLatencySamples (1) == 0);
            CHECK (p.outputLatencySamples() == 0);
        }

        // Host bypass: 0 latency, exact dry null
        {
            auto dry = makeSong();
            const auto td = dry.addTrack ("Dry", model::TrackKind::audio);
            dry.findTrack (td)->mixerChannel = 1;
            dry.addAudioClip (td, toneWav, 0.0, 4.0);
            engine::ProjectPlayer pDry;
            pDry.prepare (sr, block); pDry.setProject (dry); pDry.play();
            const auto rDry = render (pDry, static_cast<int> (1.0 * sr / block));

            auto byp = dry;
            const auto bid = byp.addEffect (1, "mrVocalStudio");
            byp.findEffect (bid)->pluginState = sootherUnityState;
            byp.findEffect (bid)->params["inputTrimDb"] = 6.0f;
            byp.findEffect (bid)->bypassed = true;
            engine::ProjectPlayer pByp;
            pByp.prepare (sr, block); pByp.setProject (byp);
            CHECK (pByp.channelLatencySamples (1) == 0);
            pByp.play();
            const auto rByp = render (pByp, static_cast<int> (1.0 * sr / block));
            float worst = 0.0f;
            for (size_t i = 0; i < rDry.left.size(); ++i)
                worst = std::max (worst, std::fabs (rByp.left[i] - rDry.left[i]));
            CHECK (worst < 1.0e-5f);
        }
    }

    SECTION ("external sidechain passes through Mr Vocal Studio to nested Mr. Soother child and offline export matches live")
    {
        const auto extState = makeSootherChildState (90.0f, 1.0f);
        auto song = makeSong();
        song.mixer[2].muted = true; // key muted on master, still feeds sidechain tap
        const auto tPad = song.addTrack ("Pad", model::TrackKind::audio);
        const auto tKey = song.addTrack ("Key", model::TrackKind::audio);
        song.findTrack (tPad)->mixerChannel = 1;
        song.findTrack (tKey)->mixerChannel = 2;
        song.addAudioClip (tPad, padWav, 0.0, 4.0);
        song.addAudioClip (tKey, keyWav, 0.0, 4.0);
        const auto fxId = song.addEffect (1, "mrVocalStudio");
        REQUIRE (fxId != model::invalidId);
        song.findEffect (fxId)->pluginState = extState;
        song.findEffect (fxId)->sidechain = 2;

        engine::ProjectPlayer live;
        live.prepare (sr, 256);
        live.setProject (song);
        live.play();
        const auto rLive = render (live, static_cast<int> (1.5 * sr / 256), 256);
        REQUIRE (rLive.finite());
        const auto* running = live.builtInEffect (fxId);
        REQUIRE (running != nullptr);
        const auto tel = dsp::mrVocalStudio::readTelemetry (*running);
        CHECK (tel.sootherKeyStatus == dsp::mrSoother::KeyStatus::connectedActive);
        CHECK (tel.sootherDeepestCutDb > 0.5f);

        // Offline block size (4096) matches live (256)
        engine::ProjectPlayer offline;
        offline.prepare (sr, 4096);
        offline.setProject (song);
        offline.play();
        const auto rOff = render (offline, static_cast<int> (1.5 * sr / 4096) + 1, 4096);
        REQUIRE (rOff.finite());
        float diff = 0.0f;
        for (size_t i = 0; i < rLive.left.size(); ++i)
            diff = std::max (diff, std::fabs (rOff.left[i] - rLive.left[i]));
        CHECK (diff < 1.0e-4f);
    }

    folder.deleteRecursively();
}

TEST_CASE ("Mr Lovendor integrates with ProjectPlayer: 0-sample latency, host bypass ignores Master, automation and offline export parity",
           "[player][lovendor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ms-lovendor-player-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());

    auto writeStereoWav = [&] (const char* name, double seconds)
    {
        const auto file = folder.getChildFile (name);
        const int frames = static_cast<int> (seconds * sr);
        juce::AudioBuffer<float> buf (2, frames);
        for (int i = 0; i < frames; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float l = 0.25f * static_cast<float> (std::sin (2.0 * juce::MathConstants<double>::pi * 90.0 * t)
                                                        + 0.4 * std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * t));
            const float r = 0.25f * static_cast<float> (std::sin (2.0 * juce::MathConstants<double>::pi * 90.0 * t)
                                                        + 0.4 * std::cos (2.0 * juce::MathConstants<double>::pi * 330.0 * t));
            buf.setSample (0, i, l);
            buf.setSample (1, i, r);
        }
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat fmt;
        auto writer = fmt.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                       .withSampleRate (sr)
                                                       .withNumChannels (2)
                                                       .withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, frames));
        return file.getFullPathName().toStdString();
    };

    const auto wav = writeStereoWav ("lovendor_bass.wav", 2.0);

    auto makeSong = [&] ()
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (2);
        song.mixer[0].volume = 1.0f;
        song.mixer[1].volume = 1.0f;
        const auto t = song.addTrack ("Bass", model::TrackKind::audio);
        song.findTrack (t)->mixerChannel = 1;
        song.addAudioClip (t, wav, 0.0, 4.0);
        return song;
    };

    SECTION ("Global host bypass produces exact dry output and ignores Master Volume")
    {
        auto drySong = makeSong();
        engine::ProjectPlayer pDry;
        pDry.prepare (sr, block);
        pDry.setProject (drySong);
        pDry.play();
        const auto rDry = render (pDry, static_cast<int> (1.0 * sr / block));

        auto bypSong = makeSong();
        const auto fxId = bypSong.addEffect (1, "mrLovendor");
        REQUIRE (fxId != model::invalidId);
        auto& fx = *bypSong.findEffect (fxId);
        fx.params["diPower"] = 1.0f;
        fx.params["diLevel"] = 85.0f;
        fx.params["diMix"] = 100.0f;
        fx.params["ndPower"] = 1.0f;
        fx.params["ndBoost"] = 10.0f;
        fx.params["ndOutput"] = 8.0f;
        fx.params["masterVolume"] = 12.0f;
        fx.bypassed = true;

        engine::ProjectPlayer pByp;
        pByp.prepare (sr, block);
        pByp.setProject (bypSong);
        CHECK (pByp.channelLatencySamples (1) == 0);
        CHECK (pByp.outputLatencySamples() == 0);
        pByp.play();
        const auto rByp = render (pByp, static_cast<int> (1.0 * sr / block));

        float worst = 0.0f;
        for (size_t i = 0; i < rDry.left.size(); ++i)
        {
            worst = std::max (worst, std::fabs (rByp.left[i] - rDry.left[i]));
            worst = std::max (worst, std::fabs (rByp.right[i] - rDry.right[i]));
        }
        CHECK (worst < 1.0e-6f);
    }

    SECTION ("Realtime (256-sample) vs offline (4096-sample) export parity with automation")
    {
        auto song = makeSong();
        const auto fxId = song.addEffect (1, "mrLovendor");
        REQUIRE (fxId != model::invalidId);
        auto& fx = *song.findEffect (fxId);
        fx.params["diPower"] = 1.0f;
        fx.params["diLevel"] = 45.0f;
        fx.params["diMix"] = 50.0f;
        fx.params["ndPower"] = 1.0f;
        fx.params["ndFrequency"] = 90.0f;
        fx.params["ndBoost"] = 3.0f;
        fx.params["ndOutput"] = -0.5f;
        fx.params["masterVolume"] = -0.5f;

        const auto laneId = song.addAutomationLane (model::AutomationTarget::effectParam, 1, fxId, "ndBoost");
        REQUIRE (laneId != model::invalidId);
        song.findLane (laneId)->setPoint ({ 0.0, 0.0f });
        song.findLane (laneId)->setPoint ({ 2.0, 8.0f });

        engine::ProjectPlayer live;
        live.prepare (sr, 256);
        live.setProject (song);
        CHECK (live.channelLatencySamples (1) == 0);
        live.play();
        const auto rLive = render (live, static_cast<int> (1.0 * sr / 256), 256);
        REQUIRE (rLive.finite());

        engine::ProjectPlayer offline;
        offline.prepare (sr, 4096);
        offline.setProject (song);
        CHECK (offline.channelLatencySamples (1) == 0);
        offline.play();
        const auto rOff = render (offline, static_cast<int> (1.0 * sr / 4096) + 1, 4096);
        REQUIRE (rOff.finite());

        float worst = 0.0f;
        for (size_t i = 0; i < rLive.left.size(); ++i)
        {
            worst = std::max (worst, std::fabs (rOff.left[i] - rLive.left[i]));
            worst = std::max (worst, std::fabs (rOff.right[i] - rLive.right[i]));
        }
        INFO ("Mr Lovendor realtime vs offline export max diff=" << worst);
        CHECK (worst < 5.0e-3f);
    }

    folder.deleteRecursively();
}
