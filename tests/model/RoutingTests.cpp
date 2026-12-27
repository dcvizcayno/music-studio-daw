// Routing edits shared by the mixer, routing view and co-producer (ADR-0043).
#include <ms/model/Routing.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms::model;

namespace
{
    Project song()
    {
        Project p;   // master only
        p.mixer.resize (1);
        for (int i = 1; i <= 3; ++i)
        {
            MixerChannel m;
            m.name = "Track " + std::to_string (i);
            p.mixer.push_back (m);
        }
        return p;
    }
}

TEST_CASE ("Nested buses route once and loops are refused", "[routing]")
{
    auto p = song();
    const auto a = routing::addBus (p, "Bus A");
    const auto b = routing::addBus (p, "Bus B");
    REQUIRE (a == 4);
    REQUIRE (b == 5);
    CHECK (routing::setOutput (p, 1, a));
    CHECK (routing::setOutput (p, 2, a));
    CHECK (routing::setOutput (p, a, b));
    CHECK_FALSE (routing::setOutput (p, b, a));           // B -> A would loop
    CHECK_FALSE (routing::addSend (p, b, a, 1.0f));        // so would a send
    CHECK_FALSE (routing::addSend (p, 1, 1, 1.0f));        // self-send
    CHECK_FALSE (routing::setOutput (p, 1, 1));
    CHECK (p.mixer[static_cast<size_t> (b)].output == 0);  // the refused edits changed nothing
    const auto g = p.mixGraph();
    CHECK (g.hasEdge (1, a));
    CHECK (g.hasEdge (a, b));
    CHECK_FALSE (g.hasEdge (b, a));
}

TEST_CASE ("Direct and none outputs leave the graph; setting an output ends them", "[routing]")
{
    auto p = song();
    const auto bus = routing::addBus (p);
    REQUIRE (routing::setOutput (p, 1, bus));
    REQUIRE (routing::setDirectOut (p, 1, 2));
    CHECK_FALSE (p.mixGraph().hasEdge (1, bus));
    CHECK (p.canRoute (bus, 1));   // nothing flows 1 -> bus now, so bus -> 1 is fine
    REQUIRE (routing::setDirectOut (p, 1, -1));
    CHECK (p.mixer[1].directOut == -1);
    REQUIRE (routing::setOutput (p, 1, 0));
    CHECK (p.mixer[1].directOut == 0);
    CHECK_FALSE (routing::setDirectOut (p, 0, 2));   // never the master
}

TEST_CASE ("Effects buses, groups and batch sends", "[routing]")
{
    auto p = song();
    const auto fx = routing::addEffectsBus (p, "reverb", "Reverb");
    REQUIRE (fx > 0);
    CHECK (p.mixer[static_cast<size_t> (fx)].name == "Reverb bus");
    REQUIRE (p.mixer[static_cast<size_t> (fx)].effects.size() == 1);
    CHECK (p.mixer[static_cast<size_t> (fx)].effects[0].type == "reverb");
    CHECK (p.mixer[static_cast<size_t> (fx)].effects[0].params.at ("mix") == 1.0f);

    CHECK (routing::sendAll (p, { 1, 2 }, fx, 0.5f) == 2);
    CHECK (p.mixer[1].output == 0);   // sends keep the dry output
    CHECK (p.mixer[3].sends.empty()); // the unselected track is untouched
    CHECK (routing::sendAll (p, { 1 }, fx, 0.5f) == 0);   // already sending there

    const auto group = routing::routeToNewGroup (p, { 1, 2 });
    REQUIRE (group > 0);
    CHECK (p.mixer[static_cast<size_t> (group)].name == "Group 1");
    CHECK (p.mixer[1].output == group);
    CHECK (p.mixer[2].output == group);
    CHECK (p.mixer[3].output == 0);
}

TEST_CASE ("Removing a bus re-points everything and renumbers", "[routing]")
{
    auto p = song();
    const auto a = routing::addBus (p, "A");   // 4
    const auto b = routing::addBus (p, "B");   // 5
    REQUIRE (routing::setOutput (p, 1, a));
    REQUIRE (routing::setOutput (p, 2, b));
    REQUIRE (routing::addSend (p, 3, a, 0.5f));
    REQUIRE (routing::addSend (p, 3, b, 0.5f));
    p.addAutomationLane (AutomationTarget::volume, a);
    p.addAutomationLane (AutomationTarget::volume, b);
    p.tracks.push_back ({});
    p.tracks.back().mixerChannel = 2;

    REQUIRE (routing::removeChannel (p, a));
    REQUIRE (p.mixer.size() == 5);
    CHECK (p.mixer[1].output == 0);           // was A: back to the master
    CHECK (p.mixer[2].output == 4);           // B moved down
    REQUIRE (p.mixer[3].sends.size() == 1);
    CHECK (p.mixer[3].sends[0].target == 4);
    REQUIRE (p.automation.size() == 1);
    CHECK (p.automation[0].channel == 4);
    CHECK (p.tracks.back().mixerChannel == 2);

    CHECK_FALSE (routing::removeChannel (p, 2));   // a track plays through it
    CHECK_FALSE (routing::removeChannel (p, 0));
}

TEST_CASE ("Graph columns put feeders left of their buses and the master last", "[routing]")
{
    auto p = song();
    const auto group = routing::addBus (p, "Group");
    const auto verb = routing::addBus (p, "Verb");
    REQUIRE (routing::setOutput (p, 1, group));
    REQUIRE (routing::setOutput (p, 2, group));
    REQUIRE (routing::addSend (p, group, verb, 0.5f));
    REQUIRE (routing::setDirectOut (p, 3, 2));
    const auto cols = routing::graphColumns (p);
    REQUIRE (cols.size() == p.mixer.size());
    CHECK (cols[1] == 0);              // sources start on the left
    CHECK (cols[2] == 0);
    CHECK (cols[3] == 0);              // a direct output is still a source
    CHECK (cols[static_cast<size_t> (group)] == 1);
    CHECK (cols[static_cast<size_t> (verb)] == 2);
    CHECK (cols[0] == 3);              // the master closes the chain 1 -> group -> verb
}

TEST_CASE ("Can-route checks, send re-plugging and sidechain keys", "[routing]")
{
    auto p = song();
    const auto a = routing::addBus (p, "A");
    const auto b = routing::addBus (p, "B");
    REQUIRE (routing::setOutput (p, a, b));
    CHECK (routing::canOutputTo (p, 1, a));
    CHECK (routing::canOutputTo (p, 1, 0));
    CHECK_FALSE (routing::canOutputTo (p, b, a));
    CHECK_FALSE (routing::canSendTo (p, 1, 0));
    CHECK (routing::canSendTo (p, 1, a));

    REQUIRE (routing::addSend (p, 1, a, 0.25f));
    REQUIRE (routing::addSend (p, 1, b, 0.5f));
    p.mixer[1].sends[0].muted = true;
    p.mixer[1].sends[0].inverted = true;
    CHECK_FALSE (routing::canSendTo (p, 1, a));         // already sent there
    CHECK_FALSE (routing::retargetSend (p, 1, 0, b));   // B already has a send from 1
    REQUIRE (routing::retargetSend (p, 1, 0, 2));
    const auto& moved = p.mixer[1].sends[0];
    CHECK (moved.target == 2);
    CHECK (moved.level == 0.25f);
    CHECK (moved.muted);
    CHECK (moved.inverted);
    CHECK (p.mixer[1].sends[1].target == b);            // order kept

    const auto fx = p.addEffect (2, "compressor");
    REQUIRE (fx != invalidId);
    CHECK (routing::setSidechain (p, 2, fx, 1));        // 1 already feeds 2: keying 2 from 1 makes no loop
    CHECK (p.mixer[2].effects.back().sidechain == 1);
    REQUIRE (routing::setOutput (p, 2, a));
    CHECK_FALSE (routing::setSidechain (p, 2, fx, a));  // 2 feeds A, so A cannot key 2
    CHECK (p.mixer[2].effects.back().sidechain == 1);   // unchanged
    CHECK (routing::setSidechain (p, 2, fx, -1));
    CHECK (p.mixer[2].effects.back().sidechain == -1);
}

// ADR-0056: the rack, mixer and routing follow the arrangement's tracks.
TEST_CASE ("An audio track gets its own channel, named after it and at unity", "[routing][tracks]")
{
    Project p;
    const auto before = p.mixer.size();
    const auto vocal = p.addTrack ("Lead Vocal");
    const auto ch = routing::giveTrackChannel (p, vocal);
    REQUIRE (ch == static_cast<int> (before));
    CHECK (p.findTrack (vocal)->mixerChannel == ch);
    CHECK (p.mixer[static_cast<size_t> (ch)].name == "Lead Vocal");
    CHECK (p.mixer[static_cast<size_t> (ch)].volume == 1.0f);
    CHECK (routing::giveTrackChannel (p, vocal) == -1);   // already has one

    const auto midi = p.addTrack ("Piano", TrackKind::midi);
    CHECK (routing::giveTrackChannel (p, midi) == -1);     // its instruments have the channels

    // Renaming carries over to a channel only that track uses.
    CHECK (routing::renameTrack (p, vocal, "Lead Vox"));
    CHECK (p.mixer[static_cast<size_t> (ch)].name == "Lead Vox");
}

TEST_CASE ("A full mixer leaves new tracks on the master", "[routing][tracks]")
{
    Project p;
    while (static_cast<int> (p.mixer.size()) < Project::maxMixerChannels)
        p.mixer.push_back ({});
    const auto t = p.addTrack ("Late");
    CHECK (routing::giveTrackChannel (p, t) == -1);
    CHECK (p.findTrack (t)->mixerChannel == 0);
}

TEST_CASE ("Giving every track a channel touches only audio tracks on the master", "[routing][tracks]")
{
    Project p;
    for (const auto* name : { "Lead Vocal", "Backing Vocal", "Drums", "Bass", "Guitar" })
        p.addTrack (name);
    const auto midi = p.addTrack ("Keys", TrackKind::midi);
    const auto before = p.mixer.size();
    CHECK (routing::giveEveryTrackAChannel (p) == 5);
    CHECK (p.mixer.size() == before + 5);
    CHECK (p.findTrack (midi)->mixerChannel == 0);
    CHECK (routing::giveEveryTrackAChannel (p) == 0);
}

TEST_CASE ("Removing a track takes the instruments and channels only it used", "[routing][tracks]")
{
    Project p;
    const auto kick = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto bass = p.addInstrument ("Bass", InstrumentKind::synth);
    const auto sketch = p.addInstrument ("Sketch", InstrumentKind::synth);
    const auto drums = p.addPattern ("Drums");
    const auto line = p.addPattern ("Line");
    const auto idea = p.addPattern ("Idea");   // on no track: rack work in progress
    p.toggleStep (drums, kick, 0);
    p.addNote (line, bass, { invalidId, 0.0, 1.0, 40, 0.8f });
    p.addNote (idea, sketch, { invalidId, 0.0, 1.0, 60, 0.8f });
    p.addNote (idea, bass, { invalidId, 1.0, 1.0, 43, 0.8f });

    const auto drumTrack = p.addTrack ("Drums", TrackKind::midi);
    const auto bassTrack = p.addTrack ("Bass", TrackKind::midi);
    const auto vocal = p.addTrack ("Vocal");
    p.addPatternClip (drumTrack, drums, 0.0);
    p.addPatternClip (bassTrack, line, 0.0);
    const auto vocalCh = routing::giveTrackChannel (p, vocal);
    p.addAutomationLane (AutomationTarget::volume, vocalCh);
    const auto kickCh = p.findInstrument (kick)->mixerChannel;
    p.addAutomationLane (AutomationTarget::pan, kickCh);
    const auto bassCh = p.findInstrument (bass)->mixerChannel;
    const auto comp = p.addEffect (bassCh, "compressor");
    REQUIRE (routing::setSidechain (p, bassCh, comp, kickCh));   // the kick ducks the bass
    const auto channels = p.mixer.size();

    // The drum track alone plays the kick: the kick and its channel go with it.
    auto r = routing::removeTrack (p, drumTrack);
    REQUIRE (r.removed);
    REQUIRE (r.instruments.size() == 1);
    CHECK (r.instruments[0] == "Kick");
    CHECK (r.channels == 1);
    CHECK (p.findInstrument (kick) == nullptr);
    CHECK (p.mixer.size() == channels - 1);
    for (const auto& m : p.mixer)
        CHECK (m.name != "Kick");
    // Channels above it moved down and everything that pointed at them followed.
    CHECK (p.mixer[static_cast<size_t> (p.findTrack (vocal)->mixerChannel)].name == "Vocal");
    CHECK (p.mixer[static_cast<size_t> (p.findInstrument (bass)->mixerChannel)].name == "Bass");
    for (const auto& lane : p.automation)
        CHECK (p.mixer[static_cast<size_t> (lane.channel)].name == "Vocal");
    // The compressor keyed by the gone kick listens to its own channel again.
    CHECK (p.findEffect (comp)->sidechain == -1);

    // The bass also has notes in a pattern no track places, so it stays in the rack.
    r = routing::removeTrack (p, bassTrack);
    CHECK (r.removed);
    CHECK (r.instruments.empty());
    CHECK (p.findInstrument (bass) != nullptr);
    CHECK (p.findInstrument (sketch) != nullptr);

    // An audio track's own channel goes with it, and its automation lane too.
    const auto before = p.mixer.size();
    r = routing::removeTrack (p, vocal);
    CHECK (r.channels == 1);
    CHECK (p.mixer.size() == before - 1);
    CHECK (p.automation.empty());
}

TEST_CASE ("A channel something routes into is kept when its track goes", "[routing][tracks]")
{
    Project p;
    const auto bus = routing::addBus (p, "Vox bus");
    const auto busTrack = p.addTrack ("Vox bus", TrackKind::bus);
    p.findTrack (busTrack)->mixerChannel = bus;
    const auto vocal = p.addTrack ("Vocal");
    const auto vocalCh = routing::giveTrackChannel (p, vocal);
    REQUIRE (routing::setOutput (p, vocalCh, bus));

    CHECK_FALSE (routing::isUnused (p, bus));
    const auto r = routing::removeTrack (p, busTrack);
    CHECK (r.removed);
    CHECK (r.channels == 0);
    CHECK (p.mixer[static_cast<size_t> (bus)].name == "Vox bus");
    CHECK (p.mixer[static_cast<size_t> (vocalCh)].output == bus);

    // Shared channels keep their name when one of their tracks is renamed.
    const auto second = p.addTrack ("Double");
    p.findTrack (second)->mixerChannel = vocalCh;
    routing::renameTrack (p, second, "Double take");
    CHECK (p.mixer[static_cast<size_t> (vocalCh)].name == "Vocal");
}

TEST_CASE ("Removing a rack instrument frees its channel when nothing else uses it", "[routing][tracks]")
{
    Project p;
    const auto a = p.addInstrument ("Keys", InstrumentKind::synth);
    const auto b = p.addInstrument ("Pad", InstrumentKind::synth);
    p.findInstrument (b)->mixerChannel = p.findInstrument (a)->mixerChannel;   // share Keys' channel
    const auto n = p.mixer.size();
    CHECK_FALSE (routing::removeInstrument (p, a));   // Pad still plays through it
    CHECK (p.mixer.size() == n);
    CHECK (routing::removeInstrument (p, b));
    CHECK (p.mixer.size() == n - 1);
}

TEST_CASE ("Imports fill the template's empty audio tracks first", "[routing][import]")
{
    // Found in QA: nine stems in a new song took channels 9 to 16 and the last fell onto the
    // master, while the template's four empty "Audio N" tracks kept their channels idle.
    Project p;
    p.mixer.resize (1);
    const auto a1 = p.addTrack ("Audio 1", TrackKind::audio);
    const auto a2 = p.addTrack ("Audio 2", TrackKind::audio);
    const auto bass = p.addTrack ("Bass", TrackKind::audio);
    p.findTrack (a1)->mixerChannel = 0;
    p.findTrack (a2)->mixerChannel = 0;
    p.findTrack (bass)->mixerChannel = 0;
    REQUIRE (routing::giveTrackChannel (p, a1) > 0);
    REQUIRE (routing::giveTrackChannel (p, a2) > 0);
    REQUIRE (routing::giveTrackChannel (p, bass) > 0);

    CHECK (routing::emptyTemplateTrack (p) == a1);
    REQUIRE (p.addAudioClip (a1, "lead.wav", 0.0, 8.0) != invalidId);
    CHECK (routing::emptyTemplateTrack (p) == a2);           // a1 is in use now
    p.mixer[static_cast<size_t> (p.findTrack (a2)->mixerChannel)].name = "Lead vox";
    CHECK (routing::emptyTemplateTrack (p) == invalidId);    // its channel was made the user's own; Bass is not a template name

    CHECK (routing::renameTrack (p, a1, "0 Lead Vocals"));
    CHECK (p.mixer[static_cast<size_t> (p.findTrack (a1)->mixerChannel)].name == "0 Lead Vocals");
}

TEST_CASE ("Dropped audio names a track that still has a default name", "[routing][names]")
{
    CHECK (routing::trackNameForFile ("7 Synth edit(2)") == "Synth edit");
    CHECK (routing::trackNameForFile ("02 - Lead_Vocal") == "Lead Vocal");
    CHECK (routing::trackNameForFile ("Bass (3)") == "Bass");
    CHECK (routing::trackNameForFile ("Guitar copy") == "Guitar");
    CHECK (routing::trackNameForFile ("808") == "808");             // a number alone is a name
    CHECK (routing::trackNameForFile ("2024 Mix") == "2024 Mix");   // a year is part of the name
    CHECK (routing::trackNameForFile ("Door Half-Open") == "Door Half-Open");
    CHECK (routing::trackNameForFile (std::string (80, 'a')).size() == 60);

    Project p;
    const auto audio8 = p.addTrack ("Audio 8");
    const auto named = p.addTrack ("Vocals");
    const auto midi = p.addTrack ("MIDI 3", TrackKind::midi);
    CHECK (routing::hasDefaultName (*p.findTrack (audio8)));
    CHECK (routing::hasDefaultName (*p.findTrack (midi)));
    CHECK_FALSE (routing::hasDefaultName (*p.findTrack (named)));
    Track odd;
    odd.name = "Audio 8b";
    CHECK_FALSE (routing::hasDefaultName (odd));

    CHECK (routing::nameTrackAfterFile (p, audio8, "7 Synth edit(2)"));
    CHECK (p.findTrack (audio8)->name == "Synth edit");
    CHECK_FALSE (routing::nameTrackAfterFile (p, audio8, "Other take"));   // now a real name: kept
    CHECK (p.findTrack (audio8)->name == "Synth edit");
    CHECK_FALSE (routing::nameTrackAfterFile (p, named, "Drums"));
    CHECK (p.findTrack (named)->name == "Vocals");
}

TEST_CASE ("A new project is empty: only the master", "[routing][newsong]")
{
    const Project p;
    CHECK (p.instruments.empty());
    CHECK (p.patterns.empty());
    CHECK (p.tracks.empty());
    REQUIRE (p.mixer.size() == 1);
    CHECK (p.mixer.front().name == "Master");
}

TEST_CASE ("An instrument track gets its own pattern, clip and colour", "[routing][tracks][instrument]")
{
    Project p;
    const auto piano = p.addInstrument ("Acoustic Grand Piano", InstrumentKind::soundfont);
    const auto channel = p.findInstrument (piano)->mixerChannel;
    REQUIRE (channel == 1);

    const auto trackId = routing::addInstrumentTrack (p, piano, 4.0);
    REQUIRE (trackId != invalidId);
    const auto* t = p.findTrack (trackId);
    CHECK (t->name == "Acoustic Grand Piano");
    CHECK (t->kind == TrackKind::midi);
    CHECK (t->colour == p.findInstrument (piano)->colour);
    REQUIRE (t->clips.size() == 1);
    const auto& clip = t->clips.front();
    CHECK (clip.kind == ClipKind::pattern);
    CHECK (clip.startBeat == 4.0);
    CHECK (clip.lengthBeats == p.beatsPerBar());
    const auto* pattern = p.findPattern (clip.patternId);
    REQUIRE (pattern != nullptr);
    CHECK (pattern->name == "Acoustic Grand Piano");
    CHECK (pattern->notes.count (piano) == 1);
    CHECK (routing::trackInstrument (p, trackId) == piano);
    CHECK (p.mixer.size() == 2);   // the instrument's channel only; MIDI tracks get none

    CHECK (routing::addInstrumentTrack (p, 9999) == invalidId);
}

TEST_CASE ("Deleting an untouched instrument track takes its instrument and channel", "[routing][tracks][instrument]")
{
    Project p;
    const auto keys = p.addInstrument ("Keys", InstrumentKind::synth);
    const auto trackId = routing::addInstrumentTrack (p, keys);
    const auto r = routing::removeTrack (p, trackId);
    CHECK (r.removed);
    REQUIRE (r.instruments.size() == 1);
    CHECK (r.instruments.front() == "Keys");
    CHECK (r.channels == 1);
    CHECK (p.instruments.empty());
    CHECK (p.mixer.size() == 1);
}

TEST_CASE ("An instrument shared with another track stays when one instrument track goes", "[routing][tracks][instrument]")
{
    Project p;
    const auto keys = p.addInstrument ("Keys", InstrumentKind::synth);
    const auto first = routing::addInstrumentTrack (p, keys);
    const auto patternId = p.findTrack (first)->clips.front().patternId;
    const auto second = p.addTrack ("MIDI 2", TrackKind::midi);
    (void) p.addPatternClip (second, patternId, 8.0);   // the same pattern on another track

    const auto r = routing::removeTrack (p, first);
    CHECK (r.removed);
    CHECK (r.instruments.empty());
    CHECK (p.findInstrument (keys) != nullptr);
    CHECK (p.mixer.size() == 2);
}

// FL-style mixer (ADR-0069) ---------------------------------------------------------------

TEST_CASE ("The mixer holds the master and 125 channels, and any channel can send to any other", "[routing][mixer]")
{
    CHECK (Project::maxMixerChannels == 126);
    CHECK (MixerChannel::maxSends == 124);
    auto p = song();
    while (routing::addBus (p) > 0) {}
    CHECK (static_cast<int> (p.mixer.size()) == Project::maxMixerChannels);
    int sent = 0;
    for (int target = 2; target < Project::maxMixerChannels; ++target)
        sent += routing::addSend (p, 1, target, 0.5f) ? 1 : 0;
    CHECK (sent == Project::maxMixerChannels - 2);
    CHECK_FALSE (routing::addSend (p, 2, 1, 0.5f));   // 1 already feeds 2: a loop
}

TEST_CASE ("Moving a channel takes everything that names it along", "[routing][mixer]")
{
    auto p = song();   // master + 1, 2, 3
    const auto bus = routing::addBus (p, "Bus");   // 4
    p.mixer[1].output = bus;
    p.mixer[2].sends.push_back ({ 1, 0.5f });
    p.mixer[3].sends.push_back ({ bus, 0.5f });
    const auto comp = p.addEffect (bus, "compressor");
    p.findEffect (comp)->sidechain = 1;
    Track t;
    t.id = p.newId();
    t.mixerChannel = 1;
    p.tracks.push_back (t);
    Instrument inst;
    inst.id = p.newId();
    inst.mixerChannel = 3;
    p.instruments.push_back (inst);
    p.looper.pads[0].mixerChannel = 2;
    const auto lane = p.addAutomationLane (AutomationTarget::volume, 1);
    REQUIRE (lane != invalidId);

    REQUIRE (routing::moveChannel (p, 1, 3));   // "Track 1" goes to the end: 2 and 3 move down
    CHECK (p.mixer[3].name == "Track 1");
    CHECK (p.mixer[1].name == "Track 2");
    CHECK (p.mixer[2].name == "Track 3");
    CHECK (p.mixer[3].output == bus);
    CHECK (p.mixer[1].sends.front().target == 3);    // Track 2 still sends to Track 1
    CHECK (p.mixer[2].sends.front().target == bus);
    CHECK (p.findEffect (comp)->sidechain == 3);
    CHECK (p.tracks.back().mixerChannel == 3);
    CHECK (p.instruments.back().mixerChannel == 2);
    CHECK (p.looper.pads[0].mixerChannel == 1);
    CHECK (p.findLane (lane)->channel == 3);

    CHECK_FALSE (routing::moveChannel (p, 0, 1));    // the master stays
    CHECK_FALSE (routing::moveChannel (p, 2, 2));
    CHECK_FALSE (routing::moveChannel (p, 1, 9));
    REQUIRE (routing::moveChannel (p, 3, 1));        // and back
    CHECK (p.mixer[1].name == "Track 1");
    CHECK (p.mixer[1].output == bus);
    CHECK (p.findEffect (comp)->sidechain == 1);
}

TEST_CASE ("Delay compensation lines every feed up with the slowest path", "[routing][mixer]")
{
    auto p = song();   // 1, 2, 3 to the master
    const auto bus = routing::addBus (p, "Bus");   // 4
    p.mixer[1].output = bus;
    p.mixer[2].output = bus;
    p.mixer[3].sends.push_back ({ bus, 0.5f });

    std::vector<int> latency (p.mixer.size(), 0);
    latency[1] = 100;   // a look-ahead effect on channel 1
    latency[static_cast<size_t> (bus)] = 30;
    const auto dc = routing::delayCompensation (p, p.mixGraph(), latency);

    CHECK (dc.arrival[static_cast<size_t> (bus)] == 100);
    CHECK (dc.outputDelay[1] == 0);      // the slow one waits for nobody
    CHECK (dc.outputDelay[2] == 100);    // the dry one waits for it
    REQUIRE (dc.sendDelay[3].size() == 1);
    CHECK (dc.sendDelay[3][0] == 100);   // so does a send into the bus
    CHECK (dc.arrival[0] == 130);        // the bus adds its own on the way to the master
    CHECK (dc.outputDelay[3] == 130);    // channel 3 straight to the master
    CHECK (dc.outputDelay[static_cast<size_t> (bus)] == 0);
    CHECK (dc.masterLatency == 130);

    p.mixer[3].directOut = 2;            // a device output is not compensated
    const auto direct = routing::delayCompensation (p, p.mixGraph(), latency);
    CHECK (direct.outputDelay[3] == 0);

    const auto none = routing::delayCompensation (p, p.mixGraph(), std::vector<int> (p.mixer.size(), 0));
    CHECK (none.totalDelay() == 0);
    CHECK (none.masterLatency == 0);
}

TEST_CASE ("A channel state brings its sound and leaves the routing", "[routing][mixer]")
{
    auto p = song();
    p.mixer[1].output = 3;
    p.mixer[1].sends.push_back ({ 2, 0.5f });
    p.mixer[1].muted = true;
    p.mixer[1].dock = MixerDock::left;
    const auto old = p.addEffect (1, "delay");
    const auto lane = p.addAutomationLane (AutomationTarget::effectParam, 1, old, "mix");
    REQUIRE (lane != invalidId);

    MixerChannel state;
    state.name = "Vocal chain";
    state.volume = 0.5f;
    state.eq.midGain = -3.0f;
    state.separation = 0.4f;
    state.effectsOn = false;
    state.delayMs = 12.0f;
    Effect e;
    e.type = "compressor";
    e.sidechain = 3;
    state.effects = { e, e };

    REQUIRE (routing::applyChannelState (p, 1, state));
    const auto& m = p.mixer[1];
    CHECK (m.name == "Vocal chain");
    CHECK (m.volume == 0.5f);
    CHECK (m.eq.midGain == -3.0f);
    CHECK (m.separation == 0.4f);
    CHECK_FALSE (m.effectsOn);
    CHECK (m.delayMs == 12.0f);
    REQUIRE (m.effects.size() == 2);
    CHECK (m.effects[0].id != m.effects[1].id);
    CHECK (m.effects[0].sidechain == -1);
    CHECK (p.findEffect (old) == nullptr);
    CHECK (p.findLane (lane) == nullptr);   // the lane drove an effect that went
    CHECK (m.output == 3);                  // routing, mute and dock stay
    CHECK (m.sends.size() == 1);
    CHECK (m.muted);
    CHECK (m.dock == MixerDock::left);
    CHECK_FALSE (routing::applyChannelState (p, 9, state));
}

TEST_CASE ("Channel EQ values are kept in range", "[routing][mixer]")
{
    ChannelEq eq;
    CHECK (eq.isDefault());
    CHECK_FALSE (eq.active());
    eq.lowFreq = 1.0f;
    eq.midGain = 40.0f;
    eq.midWidth = 0.0f;
    eq.highFreq = 1.0e9f;
    eq.clamp();
    CHECK (eq.lowFreq == ChannelEq::minFreq);
    CHECK (eq.midGain == ChannelEq::maxGainDb);
    CHECK (eq.midWidth == ChannelEq::minWidth);
    CHECK (eq.highFreq == ChannelEq::maxFreq);
    CHECK (eq.active());
    CHECK (mixerDockFromName (mixerDockName (MixerDock::right)) == MixerDock::right);
    CHECK (mixerDockFromName ("sideways") == MixerDock::middle);
}

TEST_CASE ("Alt-drag copies an effect to another slot with a new id (ADR-0088)", "[routing]")
{
    Project p;
    const auto ch = routing::addBus (p);
    REQUIRE (ch > 0);
    const auto eq = p.addEffect (ch, "eq");
    const auto comp = p.addEffect (ch, "compressor");
    p.findEffect (comp)->params["ratio"] = 5.0f;
    p.findEffect (comp)->bypassed = true;

    const auto copy = routing::copyEffect (p, ch, 1, 0);   // the compressor, copied before the EQ
    REQUIRE (copy != invalidId);
    const auto& fx = p.mixer[static_cast<size_t> (ch)].effects;
    REQUIRE (fx.size() == 3);
    CHECK (fx[0].id == copy);
    CHECK (fx[0].type == "compressor");
    CHECK (fx[0].params.at ("ratio") == 5.0f);
    CHECK (fx[0].bypassed);
    CHECK (fx[1].id == eq);
    CHECK (fx[2].id == comp);

    CHECK (routing::copyEffect (p, ch, 5, 0) == invalidId);    // no such slot
    CHECK (routing::copyEffect (p, ch, 0, 9) == invalidId);    // past the end
    CHECK (routing::copyEffect (p, 99, 0, 0) == invalidId);    // no such channel
    while (static_cast<int> (p.mixer[static_cast<size_t> (ch)].effects.size()) < MixerChannel::maxEffects)
        (void) p.addEffect (ch, "gate");
    CHECK (routing::copyEffect (p, ch, 0, 0) == invalidId);    // full
}

TEST_CASE ("A record track takes the recording whichever track is selected (ADR-0089)", "[routing][record]")
{
    Project p;
    p.tracks.clear();
    const auto vocal = p.addTrack ("Vocal", TrackKind::audio);
    const auto keys = p.addTrack ("Keys", TrackKind::midi);
    CHECK (routing::recordTarget (p, keys) == keys);          // nothing armed: the selected track
    p.findTrack (vocal)->armed = true;
    CHECK (routing::recordTarget (p, keys) == vocal);         // the armed track

    const auto rec = routing::addRecordTrack (p);
    const auto* t = p.findTrack (rec);
    REQUIRE (t != nullptr);
    CHECK (t->recordTrack);
    CHECK (t->armed);
    CHECK (t->monitor == InputMonitor::armed);
    CHECK (t->kind == TrackKind::audio);
    CHECK (t->name == "Record 1");
    CHECK (t->mixerChannel > 0);                              // a strip of its own
    CHECK (routing::recordTarget (p, keys) == rec);           // before the armed vocal

    p.findTrack (rec)->armed = false;
    CHECK (routing::recordTarget (p, vocal) == rec);          // even unarmed, a record track wins

    const auto rec2 = routing::addRecordTrack (p);
    CHECK (p.findTrack (rec2)->name == "Record 2");
    CHECK (routing::recordTarget (p, rec2) == rec2);          // the selected armed record track

    // Notes go to the instrument's own track (ADR-0219).
    const auto piano = p.addInstrument ("Piano", InstrumentKind::synth), loose = p.addInstrument ("Loose", InstrumentKind::synth);
    const auto pianoTrack = routing::addInstrumentTrack (p, piano, 0.0);
    CHECK (routing::noteTarget (p, pianoTrack, piano, rec) == pianoTrack);
    CHECK (routing::noteTarget (p, rec, piano, rec) == pianoTrack);     // whichever track is selected
    CHECK (routing::noteTarget (p, pianoTrack, loose, rec) == rec);     // no track plays it: with the audio
    const auto blank = p.addTrack ("Blank", TrackKind::midi);
    CHECK (routing::noteTarget (p, blank, loose, rec) == blank);        // a selected MIDI track that is still empty
}

TEST_CASE ("Duplicating an effect preserves its editor windowScale (ADR-0123)", "[routing][effects]")
{
    Project p;
    const auto id = p.addEffect (0, "mrToneEq");
    auto* orig = p.findEffect (id);
    REQUIRE (orig != nullptr);
    orig->windowScale = 1.5f;
    orig->params["input"] = 9.0f;

    const auto dupId = routing::copyEffect (p, 0, 0, 1);
    REQUIRE (dupId != invalidId);
    const auto* dup = p.findEffect (dupId);
    REQUIRE (dup != nullptr);
    CHECK (dup->id != id);
    CHECK (dup->type == "mrToneEq");
    CHECK (dup->windowScale == 1.5f);
    CHECK (dup->params.at ("input") == 9.0f);
}

TEST_CASE ("Sidechain delay compensation aligns faster and slower keys (ADR-0126)", "[routing][pdc]")
{
    SECTION ("Upstream insert latency on target delays the sidechain tap")
    {
        auto p = song();   // master 0, channels 1..3
        (void) p.addEffect (2, "studioEq");
        const auto comp = p.addEffect (2, "compressor");
        p.findEffect (comp)->sidechain = 1;

        std::vector<int> latency (p.mixer.size(), 0);
        latency[2] = 4352;
        std::vector<std::vector<int>> effectLatencies (p.mixer.size());
        effectLatencies[2] = { 4352, 0 };

        const auto dc = routing::delayCompensation (p, p.mixGraph(), latency, effectLatencies);
        CHECK (dc.arrival[1] == 0);
        CHECK (dc.arrival[2] == 0);
        REQUIRE (dc.sidechainDelay[2].size() == 2);
        CHECK (dc.sidechainDelay[2][0] == 0);
        CHECK (dc.sidechainDelay[2][1] == 4352);
        CHECK (dc.outputDelay[1] == 4352);
        CHECK (dc.outputDelay[2] == 0);
        CHECK (dc.masterLatency == 4352);
    }

    SECTION ("Slower key channel raises the target channel arrival")
    {
        auto p = song();
        (void) p.addEffect (1, "studioEq");
        const auto comp = p.addEffect (2, "compressor");
        p.findEffect (comp)->sidechain = 1;

        std::vector<int> latency (p.mixer.size(), 0);
        latency[1] = 4352;
        std::vector<std::vector<int>> effectLatencies (p.mixer.size());
        effectLatencies[1] = { 4352 };
        effectLatencies[2] = { 0 };

        const auto dc = routing::delayCompensation (p, p.mixGraph(), latency, effectLatencies);
        CHECK (dc.arrival[1] == 0);
        CHECK (dc.arrival[2] == 4352);
        REQUIRE (dc.sidechainDelay[2].size() == 1);
        CHECK (dc.sidechainDelay[2][0] == 0);
        CHECK (dc.outputDelay[1] == 0);
        CHECK (dc.outputDelay[2] == 0);
        CHECK (dc.masterLatency == 4352);
    }

    SECTION ("Master sidechain aligns against master arrival and upstream master inserts")
    {
        auto p = song();
        (void) p.addEffect (0, "studioEq");
        const auto comp = p.addEffect (0, "compressor");
        p.findEffect (comp)->sidechain = 1;

        std::vector<int> latency (p.mixer.size(), 0);
        latency[0] = 1000;
        latency[1] = 200;
        latency[2] = 400;
        std::vector<std::vector<int>> effectLatencies (p.mixer.size());
        effectLatencies[0] = { 1000, 0 };

        const auto dc = routing::delayCompensation (p, p.mixGraph(), latency, effectLatencies);
        CHECK (dc.arrival[0] == 400);
        REQUIRE (dc.sidechainDelay[0].size() == 2);
        CHECK (dc.sidechainDelay[0][1] == 1200);   // (400 + 1000) - 200
        CHECK (dc.masterLatency == 1400);
    }

    SECTION ("Bypassed sidechain slot adds no delay compensation")
    {
        auto p = song();
        (void) p.addEffect (1, "studioEq");
        const auto comp = p.addEffect (2, "compressor");
        p.findEffect (comp)->sidechain = 1;
        p.findEffect (comp)->bypassed = true;

        std::vector<int> latency (p.mixer.size(), 0);
        latency[1] = 4352;
        std::vector<std::vector<int>> effectLatencies (p.mixer.size());
        effectLatencies[1] = { 4352 };
        effectLatencies[2] = { 0 };

        const auto dc = routing::delayCompensation (p, p.mixGraph(), latency, effectLatencies);
        CHECK (dc.arrival[2] == 0);
        REQUIRE (dc.sidechainDelay[2].size() == 1);
        CHECK (dc.sidechainDelay[2][0] == 0);
        CHECK (dc.outputDelay[2] == 4352);
    }
}

TEST_CASE ("v5.1 RoutingReachability matches zero-copy canOutputTo/canSendTo and layout helpers work deterministically", "[routing][layout]")
{
    auto p = song();
    const auto busA = routing::addBus (p, "Drums Bus");
    const auto busB = routing::addBus (p, "Mix Bus");
    REQUIRE (routing::setOutput (p, 1, busA));
    REQUIRE (routing::setOutput (p, 2, busA));
    REQUIRE (routing::setOutput (p, busA, busB));
    REQUIRE (routing::addSend (p, 3, busA, 0.5f));

    const auto graph = p.mixGraph();
    RoutingReachability reach;
    reach.build (p, graph);

    for (int from = 1; from < static_cast<int> (p.mixer.size()); ++from)
        for (int to = 0; to < static_cast<int> (p.mixer.size()); ++to)
        {
            CHECK (reach.canOutputTo (from, to) == routing::canOutputTo (p, from, to));
            if (to > 0)
                CHECK (reach.canSendTo (p, from, to) == routing::canSendTo (p, from, to));
        }

    // Role family inference never mutates MixerChannel::role
    p.mixer[1].name = "Kick";
    p.mixer[2].name = "Lead Vocal";
    p.mixer[3].name = "Sub Bass";
    CHECK (p.mixer[1].role.empty());
    CHECK (roleFamilyFor (p, 1) == RoutingRoleFamily::drums);
    CHECK (roleFamilyFor (p, 2) == RoutingRoleFamily::vocals);
    CHECK (roleFamilyFor (p, 3) == RoutingRoleFamily::bass);
    CHECK (p.mixer[1].role.empty());

    // Width-aware Arrange is deterministic, spreads unlocked nodes, and respects locked cards
    ensureRoutingLayoutKeys (p);
    p.mixer[1].routingLayout.placed = true;
    p.mixer[1].routingLayout.x = -120.0f;
    p.mixer[1].routingLayout.y = -40.0f;
    p.mixer[1].routingLayout.locked = true;

    ArrangeOptions opts;
    opts.viewportWidth = 1600.0f;
    opts.viewportHeight = 680.0f;
    opts.respectLocks = true;
    opts.groupByRole = true;
    opts.devicePairs = { 2, 3 };

    const auto r1 = arrangeRoutingLayout (p, opts);
    CHECK (r1.preservedLocks >= 1);
    CHECK (p.mixer[1].routingLayout.x == -120.0f);
    CHECK (p.mixer[1].routingLayout.y == -40.0f);

    auto pBefore = p;
    const auto r2 = arrangeRoutingLayout (p, opts);
    CHECK (r2.arrangedNodes == r1.arrangedNodes);
    CHECK (routingLayoutsEqual (pBefore, p));

    // Layout-only diff & copy preserve audio state identically
    auto pMoved = p;
    pMoved.mixer[2].routingLayout.x += 55.0f;
    pMoved.mixer[2].routingLayout.placed = true;
    CHECK (differsOnlyInRoutingLayout (p, pMoved));
    CHECK_FALSE (routingLayoutsEqual (p, pMoved));
    copyRoutingLayoutOnly (pMoved, p, true);
    CHECK (p.mixer[2].routingLayout.x == pMoved.mixer[2].routingLayout.x);

    // Non-layout audio edit is detected as NOT layout-only
    auto pAudio = p;
    pAudio.mixer[2].volume = 0.25f;
    CHECK_FALSE (differsOnlyInRoutingLayout (p, pAudio));

    // Reset positions clears coordinates/pins/locks while keeping mixer roles & audio routes
    p.mixer[2].role = "leadVocal";
    resetRoutingPositions (p);
    CHECK_FALSE (p.mixer[1].routingLayout.placed);
    CHECK_FALSE (p.mixer[1].routingLayout.locked);
    CHECK (p.mixer[2].role == "leadVocal");
    CHECK (p.mixer[1].output == busA);
}

TEST_CASE ("Several channels move together and keep their gaps (ADR-0224)", "[routing]")
{
    auto p = song();
    p.mixer.resize (1);
    for (const auto* n : { "A", "B", "C", "D", "E" })
    {
        MixerChannel m;
        m.name = n;
        p.mixer.push_back (m);
    }
    const auto order = [&p] { std::string s; for (size_t i = 1; i < p.mixer.size(); ++i) s += p.mixer[i].name; return s; };
    p.mixer[1].output = 4;   // A into D
    REQUIRE (routing::moveChannels (p, { 4, 2 }, -1));
    CHECK (order() == "BADCE");
    CHECK (p.mixer[2].output == 3);
    CHECK_FALSE (routing::moveChannels (p, { 1, 3 }, -1));   // B is at the end: D waits too
    CHECK (order() == "BADCE");
    REQUIRE (routing::moveChannels (p, { 0, 1, 2 }, 1));     // the master never moves
    CHECK (order() == "DBACE");
    CHECK_FALSE (routing::moveChannels (p, { 4, 5 }, 1));
    CHECK_FALSE (routing::moveChannels (p, { 0 }, 1));
    CHECK_FALSE (routing::moveChannels (p, {}, 1));
}
