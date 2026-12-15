#include <ms/model/Project.h>
#include <ms/model/Routing.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

#include <catch2/catch_test_macros.hpp>

using namespace ms::model;

TEST_CASE ("Instruments get their own mixer channel", "[model]")
{
    Project p;
    const auto a = p.addInstrument ("A", InstrumentKind::kick);
    const auto b = p.addInstrument ("B", InstrumentKind::synth);
    CHECK (p.findInstrument (a)->mixerChannel == 1);
    CHECK (p.findInstrument (b)->mixerChannel == 2);
    CHECK (p.mixer.size() == 3);
}

TEST_CASE ("Steps toggle and notifications fire", "[model]")
{
    Project p;
    int calls = 0;
    const auto handle = p.addListener ([&calls] { ++calls; });
    const auto inst = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto pat = p.addPattern ("P");
    p.toggleStep (pat, inst, 3);
    CHECK (p.findPattern (pat)->steps[inst][3] > 0);
    p.toggleStep (pat, inst, 3);
    CHECK (p.findPattern (pat)->steps[inst][3] == 0);
    CHECK (calls == 4);
    p.removeListener (handle);
    p.toggleStep (pat, inst, 4);
    CHECK (calls == 4);
}

TEST_CASE ("The demo song has content to play", "[model]")
{
    const auto p = Project::createDemo();
    CHECK (p.tracks.size() >= 3);
    CHECK (p.patterns.size() >= 3);
    CHECK (p.contentEndBeat() >= 32.0);
}

namespace
{
    ms::model::Project mixerWith (int channels)
    {
        ms::model::Project p;
        for (int c = 1; c < channels; ++c)
            p.mixer.push_back ({ "Ch " + std::to_string (c), 0.8f, 0.0f, false, false, {}, {}, 0 });
        return p;
    }

    bool before (const std::vector<int>& order, int a, int b)
    {
        const auto ia = std::find (order.begin(), order.end(), a), ib = std::find (order.begin(), order.end(), b);
        return ia < ib;
    }
}

TEST_CASE ("mix graph orders channels after everything that feeds them", "[model][mixer]")
{
    auto p = mixerWith (6);
    p.mixer[1].output = 4;                       // 1 -> bus 4
    p.mixer[2].sends.push_back ({ 5, 0.5f });    // 2 -> aux 5
    p.mixer[4].output = 5;                       // bus 4 -> 5
    p.mixer[3].effects.push_back ({ 9, "compressor", {}, {}, false, 2 });   // 2 keys 3

    const auto g = p.mixGraph();
    REQUIRE (g.order.size() == 5);
    CHECK (before (g.order, 1, 4));
    CHECK (before (g.order, 4, 5));
    CHECK (before (g.order, 2, 5));
    CHECK (before (g.order, 2, 3));
    CHECK (g.hasEdge (2, 3));
}

TEST_CASE ("routing that would loop is refused and ignored", "[model][mixer]")
{
    auto p = mixerWith (4);
    p.mixer[1].output = 2;
    p.mixer[2].sends.push_back ({ 3, 0.5f });
    CHECK (p.canRoute (1, 3));
    CHECK_FALSE (p.canRoute (3, 1));
    CHECK_FALSE (p.canRoute (2, 1));
    CHECK_FALSE (p.canRoute (1, 1));
    CHECK_FALSE (p.canRoute (1, 0));   // the master is not a send target
    CHECK_FALSE (p.canRoute (0, 1));

    p.mixer[3].output = 1;             // a loop loaded from a hand-edited file
    const auto g = p.mixGraph();
    CHECK (g.order.size() == 3);
    CHECK_FALSE (g.hasEdge (3, 1));    // the edge that closes the loop is dropped
    CHECK (g.hasEdge (1, 2));
}

TEST_CASE ("solo keeps the soloed channel's whole path audible", "[model][mixer]")
{
    auto p = mixerWith (6);
    p.mixer[1].output = 4;                       // vocal -> vocal bus
    p.mixer[4].sends.push_back ({ 5, 0.3f });    // vocal bus -> reverb
    p.mixer[3].effects.push_back ({ 9, "compressor", {}, {}, false, 2 });  // 2 keys 3
    p.mixer[1].solo = true;
    auto g = p.mixGraph();
    CHECK (g.audible[1]);
    CHECK (g.audible[4]);
    CHECK (g.audible[5]);
    CHECK_FALSE (g.audible[2]);
    CHECK_FALSE (g.audible[3]);

    p.mixer[1].solo = false;
    p.mixer[3].solo = true;                      // soloing a keyed channel does not unmute its key
    g = p.mixGraph();
    CHECK (g.audible[3]);
    CHECK_FALSE (g.audible[2]);

    p.mixer[3].muted = true;                     // mute wins over solo
    CHECK_FALSE (p.mixGraph().audible[3]);
}

TEST_CASE ("effects get ids and chains have a limit", "[model][mixer]")
{
    auto p = mixerWith (2);
    for (int i = 0; i < ms::model::MixerChannel::maxEffects; ++i)
        CHECK (p.addEffect (1, "eq") != ms::model::invalidId);
    CHECK (p.addEffect (1, "eq") == ms::model::invalidId);
    CHECK (p.addEffect (7, "eq") == ms::model::invalidId);
    int channel = -1;
    const auto id = p.mixer[1].effects[3].id;
    REQUIRE (p.findEffect (id, &channel) != nullptr);
    CHECK (channel == 1);
}

TEST_CASE ("track solo and mute decide which tracks play", "[model][tracks]")
{
    ms::model::Project p;
    const auto a = p.addTrack ("A");
    const auto b = p.addTrack ("B");
    const auto c = p.addTrack ("C");
    CHECK_FALSE (p.anyTrackSoloed());
    for (const auto& t : p.tracks)
        CHECK (p.isTrackAudible (t));

    p.findTrack (b)->solo = true;
    CHECK (p.anyTrackSoloed());
    CHECK_FALSE (p.isTrackAudible (*p.findTrack (a)));
    CHECK (p.isTrackAudible (*p.findTrack (b)));
    CHECK_FALSE (p.isTrackAudible (*p.findTrack (c)));

    p.findTrack (c)->solo = true;                 // solos add up
    CHECK (p.isTrackAudible (*p.findTrack (c)));
    p.findTrack (c)->muted = true;                // mute wins over solo
    CHECK_FALSE (p.isTrackAudible (*p.findTrack (c)));
}

TEST_CASE ("tracks can be reordered", "[model][tracks]")
{
    ms::model::Project p;
    const auto a = p.addTrack ("A");
    const auto b = p.addTrack ("B");
    const auto c = p.addTrack ("C");
    const auto before = p.revision();

    CHECK (p.moveTrack (a, 2));
    CHECK (p.tracks[0].id == b);
    CHECK (p.tracks[1].id == c);
    CHECK (p.tracks[2].id == a);
    CHECK (p.revision() > before);
    CHECK (p.trackIndex (a) == 2);

    CHECK (p.moveTrack (a, -5));                  // clamped to the top
    CHECK (p.tracks[0].id == a);
    CHECK_FALSE (p.moveTrack (a, 0));             // no move
    CHECK_FALSE (p.moveTrack (999, 1));           // unknown track
    CHECK (p.trackIndex (999) == -1);
    CHECK (p.moveTrack (b, 99));                  // clamped to the bottom
    CHECK (p.tracks.back().id == b);
}

TEST_CASE ("automation lanes interpolate and keep their points sorted", "[model][automation]")
{
    ms::model::AutomationLane lane;
    lane.setPoint ({ 8.0, 0.0f });
    lane.setPoint ({ 0.0, 1.0f });
    lane.setPoint ({ 4.0, 0.5f });
    REQUIRE (lane.points.size() == 3);
    CHECK (lane.points[0].beat == 0.0);
    CHECK (lane.points[2].beat == 8.0);

    CHECK (lane.valueAt (-1.0) == 1.0f);   // flat before the first point
    CHECK (lane.valueAt (2.0) == 0.75f);
    CHECK (lane.valueAt (6.0) == 0.25f);
    CHECK (lane.valueAt (100.0) == 0.0f);  // flat after the last

    CHECK (lane.setPoint ({ 4.0, 0.9f }) == 1);  // same beat replaces
    CHECK (lane.points.size() == 3);
    CHECK (lane.valueAt (4.0) == 0.9f);
}

TEST_CASE ("automation lanes target real controls, once each, and follow their effect", "[model][automation]")
{
    auto p = mixerWith (3);
    const auto fx = p.addEffect (2, "eq");
    const auto vol = p.addAutomationLane (ms::model::AutomationTarget::volume, 1);
    REQUIRE (vol != ms::model::invalidId);
    CHECK (p.addAutomationLane (ms::model::AutomationTarget::volume, 1) == vol);   // one lane per control
    CHECK (p.addAutomationLane (ms::model::AutomationTarget::volume, 9) == ms::model::invalidId);
    CHECK (p.addAutomationLane (ms::model::AutomationTarget::effectParam, 1, fx, "highCut") == ms::model::invalidId);  // wrong channel
    const auto cut = p.addAutomationLane (ms::model::AutomationTarget::effectParam, 2, fx, "highCut");
    REQUIRE (cut != ms::model::invalidId);
    CHECK (p.findLaneFor (ms::model::AutomationTarget::effectParam, 2, fx, "highCut")->id == cut);
    CHECK (p.automation.size() == 2);

    p.mixer[2].effects.clear();   // the effect goes, its lane goes with it
    p.pruneAutomation();
    REQUIRE (p.automation.size() == 1);
    CHECK (p.automation.front().id == vol);

    p.removeAutomationLane (vol);
    CHECK (p.automation.empty());
}

TEST_CASE ("splitting a pattern clip keeps its place in the pattern", "[model][clips]")
{
    auto p = ms::model::Project::createDemo();
    auto& track = p.tracks.front();
    const auto clip = track.clips.front();   // a 1-bar pattern clip
    const auto pattern = p.findPattern (clip.patternId);
    REQUIRE (pattern != nullptr);

    // Stretch it to 2 bars, then cut it 1.5 bars in.
    p.findClip (clip.id)->lengthBeats = 8.0;
    const auto right = p.splitClip (clip.id, clip.startBeat + 6.0);
    REQUIRE (right != ms::model::invalidId);
    const auto* left = p.findClip (clip.id);
    const auto* r = p.findClip (right);
    CHECK (left->lengthBeats == 6.0);
    CHECK (r->startBeat == clip.startBeat + 6.0);
    CHECK (r->lengthBeats == 2.0);
    CHECK (r->patternOffsetBeats == std::fmod (6.0, pattern->lengthBeats()));

    CHECK (p.splitClip (clip.id, clip.startBeat) == ms::model::invalidId);        // at the edge
    CHECK (p.splitClip (clip.id, clip.startBeat + 50.0) == ms::model::invalidId); // outside
}

TEST_CASE ("splitting an audio clip moves the audio offset and keeps outer fades", "[model][clips]")
{
    ms::model::Project p;
    p.bpm = 120.0;   // 0.5 s per beat
    const auto t = p.addTrack ("Audio");
    const auto c = p.addAudioClip (t, "/audio/take.wav", 4.0, 8.0);
    auto* clip = p.findClip (c);
    clip->audioOffsetSeconds = 1.0;
    clip->fadeInBeats = 1.0;
    clip->fadeOutBeats = 2.0;
    clip->gain = 0.5f;

    const auto right = p.splitClip (c, 7.0);
    REQUIRE (right != ms::model::invalidId);
    const auto* l = p.findClip (c);
    const auto* r = p.findClip (right);
    CHECK (l->fadeInBeats == 1.0);
    CHECK (l->fadeOutBeats == 0.0);
    CHECK (r->fadeInBeats == 0.0);
    CHECK (r->fadeOutBeats == 2.0);
    CHECK (r->audioOffsetSeconds == 2.5);   // 1 s + 3 beats at 0.5 s
    CHECK (r->gain == 0.5f);

    CHECK (p.splitTrackAt (t, 9.0) == 1);   // the right part crosses beat 9
    CHECK (p.findTrack (t)->clips.size() == 3);
}

TEST_CASE ("fades stay inside their clip", "[model][clips]")
{
    ms::model::Clip c;
    c.lengthBeats = 4.0;
    c.fadeInBeats = 3.0;
    c.fadeOutBeats = 3.0;
    c.clampFades();
    CHECK (c.fadeInBeats == 3.0);
    CHECK (c.fadeOutBeats == 1.0);
    c.fadeInBeats = -1.0;
    c.clampFades();
    CHECK (c.fadeInBeats == 0.0);
}

TEST_CASE ("Markers stay sorted and can be found before and after a beat", "[model][markers]")
{
    Project p;
    const auto chorus = p.addMarker (32.0, "Chorus");
    const auto verse = p.addMarker (8.0, "Verse");
    const auto intro = p.addMarker (-4.0, "Intro");   // clamped to the start
    REQUIRE (p.markers.size() == 3);
    CHECK (p.markers[0].id == intro);
    CHECK (p.markers[0].beat == 0.0);
    CHECK (p.markers[1].id == verse);
    CHECK (p.markers[2].id == chorus);

    REQUIRE (p.nextMarker (8.0) != nullptr);
    CHECK (p.nextMarker (8.0)->id == chorus);
    CHECK (p.nextMarker (32.0) == nullptr);
    REQUIRE (p.previousMarker (8.0) != nullptr);
    CHECK (p.previousMarker (8.0)->id == intro);
    CHECK (p.previousMarker (0.0) == nullptr);

    p.moveMarker (verse, 40.0);
    CHECK (p.markers.back().id == verse);
    p.removeMarker (chorus);
    CHECK (p.findMarker (chorus) == nullptr);
    CHECK (p.markers.size() == 2);

    for (size_t i = p.markers.size(); i < Project::maxMarkers; ++i)
        p.addMarker (static_cast<double> (i), {});
    CHECK (p.addMarker (1.0, "one too many") == invalidId);
}

TEST_CASE ("Track kinds follow their clips", "[model][tracks]")
{
    Project p;
    const auto pattern = p.addPattern ("P");
    const auto a = p.addTrack ("A");
    CHECK (p.findTrack (a)->kind == TrackKind::audio);
    p.addPatternClip (a, pattern, 0.0);
    CHECK (p.findTrack (a)->kind == TrackKind::midi);      // an empty audio track took a pattern
    const auto b = p.addTrack ("B", TrackKind::midi);
    p.addAudioClip (b, "/x.wav", 0.0, 4.0);
    CHECK (p.findTrack (b)->kind == TrackKind::audio);
    p.addPatternClip (b, pattern, 8.0);                    // mixed: stays as it is
    CHECK (p.findTrack (b)->kind == TrackKind::audio);
    CHECK (trackKindFromName (trackKindName (TrackKind::folder), TrackKind::audio) == TrackKind::folder);
    CHECK (trackKindFromName ("nonsense", TrackKind::midi) == TrackKind::midi);
}

TEST_CASE ("Folders group tracks: order, mute, solo, collapse and removal", "[model][tracks][folders]")
{
    Project p;
    const auto one = p.addTrack ("One");
    const auto folder = p.addTrack ("Folder", TrackKind::folder);
    const auto two = p.addTrack ("Two");
    const auto three = p.addTrack ("Three");

    // Joining a folder moves the track to the end of the folder's block.
    REQUIRE (p.setTrackFolder (one, folder));
    REQUIRE (p.setTrackFolder (three, folder));
    CHECK (p.trackIndex (folder) == 0);
    CHECK (p.trackIndex (one) == 1);
    CHECK (p.trackIndex (three) == 2);
    CHECK (p.trackIndex (two) == 3);
    CHECK (p.blockEnd (p.trackIndex (folder)) == 3);
    CHECK (p.trackDepth (*p.findTrack (one)) == 1);
    CHECK_FALSE (p.setTrackFolder (folder, folder));      // not into itself
    CHECK_FALSE (p.setTrackFolder (two, one));            // not into a plain track

    // Folder mute reaches its tracks, not the others.
    p.findTrack (folder)->muted = true;
    CHECK_FALSE (p.isTrackAudible (*p.findTrack (one)));
    CHECK (p.isTrackAudible (*p.findTrack (two)));
    p.findTrack (folder)->muted = false;

    // Folder solo: its tracks play, the rest stop. A soloed child alone also works.
    p.findTrack (folder)->solo = true;
    CHECK (p.isTrackAudible (*p.findTrack (one)));
    CHECK (p.isTrackAudible (*p.findTrack (three)));
    CHECK_FALSE (p.isTrackAudible (*p.findTrack (two)));
    p.findTrack (folder)->solo = false;
    p.findTrack (three)->solo = true;
    CHECK_FALSE (p.isTrackAudible (*p.findTrack (one)));
    CHECK (p.isTrackAudible (*p.findTrack (three)));
    p.findTrack (three)->solo = false;

    // Collapse hides members only.
    p.findTrack (folder)->collapsed = true;
    CHECK_FALSE (p.isTrackShown (*p.findTrack (one)));
    CHECK (p.isTrackShown (*p.findTrack (folder)));
    CHECK (p.isTrackShown (*p.findTrack (two)));

    // Moving the folder carries its block.
    REQUIRE (p.moveTrackBlock (folder, 1));                 // after "Two"
    CHECK (p.trackIndex (two) == 0);
    CHECK (p.trackIndex (folder) == 1);
    CHECK (p.trackIndex (one) == 2);
    CHECK (p.trackIndex (three) == 3);

    // Back to root level: lands just after the folder's block.
    REQUIRE (p.setTrackFolder (one, invalidId));
    CHECK (p.findTrack (one)->folder == invalidId);
    CHECK (p.trackIndex (one) == 3);

    // Removing the folder keeps its tracks (and their clips) at the folder's level.
    p.addAudioClip (three, "/x.wav", 0.0, 4.0);
    REQUIRE (p.removeTrack (folder));
    REQUIRE (p.findTrack (three) != nullptr);
    CHECK (p.findTrack (three)->folder == invalidId);
    CHECK (p.findTrack (three)->clips.size() == 1);
    CHECK (p.tracks.size() == 3);
}

TEST_CASE ("The tempo map converts between beats and seconds", "[model][tempo]")
{
    Project p;
    p.bpm = 120.0;
    CHECK (p.tempoAt (10.0) == 120.0);
    CHECK (p.secondsAt (8.0) == 4.0);

    REQUIRE (p.setTempoPoint (8.0, 60.0));
    CHECK (p.tempoAt (7.99) == 120.0);
    CHECK (p.tempoAt (8.0) == 60.0);
    CHECK (std::abs (p.secondsAt (8.0) - 4.0) < 1.0e-9);
    CHECK (std::abs (p.secondsAt (10.0) - 6.0) < 1.0e-9);   // two beats at 60 BPM
    CHECK (std::abs (p.beatAt (6.0) - 10.0) < 1.0e-9);
    CHECK (std::abs (p.beatAt (3.0) - 6.0) < 1.0e-9);
    CHECK (std::abs (p.secondsAt (-2.0) + 1.0) < 1.0e-9);   // before the start: the song's bpm
    CHECK (std::abs (p.secondsBetween (6.0, 10.0) - 3.0) < 1.0e-9);
    CHECK (std::abs (p.beatsForSeconds (6.0, 3.0) - 4.0) < 1.0e-9);

    // Points stay sorted, replace one at the same beat, and reject beat 0 and below.
    REQUIRE (p.setTempoPoint (4.0, 240.0));
    REQUIRE (p.setTempoPoint (8.0, 90.0));
    REQUIRE (p.tempoPoints.size() == 2);
    CHECK (p.tempoPoints[0].beat == 4.0);
    CHECK (p.tempoPoints[1].bpm == 90.0);
    CHECK_FALSE (p.setTempoPoint (0.0, 100.0));
    CHECK_FALSE (p.setTempoPoint (-1.0, 100.0));
    REQUIRE (p.setTempoPoint (12.0, 5000.0));
    CHECK (p.tempoAt (12.0) == 999.0);
    p.removeTempoPoint (0);
    CHECK (p.tempoAt (5.0) == 120.0);
    CHECK (p.tempoPoints.size() == 2);

    // Round trip: beatAt undoes secondsAt everywhere.
    for (double beat = 0.0; beat < 20.0; beat += 0.75)
        CHECK (std::abs (p.beatAt (p.secondsAt (beat)) - beat) < 1.0e-9);
}

TEST_CASE ("Changing the tempo keeps audio clips the same length in seconds", "[model][tempo]")
{
    // Found in QA: stems imported at 120 BPM, then the song set to 106, ran 19 s past their end.
    Project p;
    p.bpm = 120.0;
    const auto track = p.addTrack ("Vocals");
    const auto clipId = p.addAudioClip (track, "vocals.wav", 4.0, 293.04);   // 146.52 s at 120 BPM
    auto* clip = p.findClip (clipId);
    REQUIRE (clip != nullptr);
    clip->fadeInBeats = 2.0;    // 1 s
    clip->fadeOutBeats = 4.0;   // 2 s
    const auto start = p.secondsAt (clip->startBeat);

    for (const double bpm : { 106.0, 140.0, 61.5 })
    {
        p.setTempo (bpm);
        CHECK (p.bpm == bpm);
        CHECK (clip->startBeat == 4.0);
        CHECK (std::abs (p.secondsBetween (clip->startBeat, clip->endBeat()) - 146.52) < 1.0e-6);
        CHECK (std::abs (p.secondsAt (clip->startBeat) - start * 120.0 / bpm) < 1.0e-9);
        CHECK (std::abs (p.secondsBetween (clip->startBeat, clip->startBeat + clip->fadeInBeats) - 1.0) < 1.0e-6);
        CHECK (std::abs (p.secondsBetween (clip->endBeat() - clip->fadeOutBeats, clip->endBeat()) - 2.0) < 1.0e-6);
        CHECK (std::abs (p.secondsAt (p.contentEndBeat()) - p.secondsAt (clip->endBeat())) < 1.0e-6);
    }

    // With a tempo change inside the clip the seconds still hold.
    // Tempo points added, changed or removed as an edit keep the seconds too ...
    REQUIRE (p.setTempoPoint (64.0, 90.0, true));
    CHECK (std::abs (p.secondsBetween (clip->startBeat, clip->endBeat()) - 146.52) < 1.0e-6);
    p.setTempo (128.0);
    CHECK (std::abs (p.secondsBetween (clip->startBeat, clip->endBeat()) - 146.52) < 1.0e-6);
    REQUIRE (p.setTempoPoint (64.0, 150.0, true));
    CHECK (std::abs (p.secondsBetween (clip->startBeat, clip->endBeat()) - 146.52) < 1.0e-6);
    p.removeTempoPoint (0, true);
    CHECK (p.tempoPoints.empty());
    CHECK (std::abs (p.secondsBetween (clip->startBeat, clip->endBeat()) - 146.52) < 1.0e-6);
    // ... but loading a song (no keepAudioTime) takes the saved beats as they are.
    const auto beats = clip->lengthBeats;
    REQUIRE (p.setTempoPoint (64.0, 90.0));
    CHECK (clip->lengthBeats == beats);
    p.removeTempoPoint (0);

    // A tempo-matched clip follows the song tempo in beats instead.
    const auto matchedId = p.addAudioClip (track, "loop.wav", 0.0, 8.0);
    auto* matched = p.findClip (matchedId);
    REQUIRE (matched != nullptr);
    enableTempoMatch (*matched, 100.0);
    p.setTempo (90.0);
    CHECK (matched->lengthBeats == 8.0);

    p.setTempo (5000.0);
    CHECK (p.bpm == 999.0);
}

TEST_CASE ("Track inputs read and print as devices label them", "[model][tracks][inputs]")
{
    using ms::model::TrackInput;
    CHECK (TrackInput {}.name() == "In 1+2");
    CHECK (TrackInput { 2, 1 }.name() == "In 3");
    CHECK (TrackInput { 0, 0 }.name() == "No input");

    TrackInput in;
    CHECK ((TrackInput::parse ("3+4", in) && in == TrackInput { 2, 2 }));
    CHECK ((TrackInput::parse ("In 5", in) && in == TrackInput { 4, 1 }));
    CHECK ((TrackInput::parse ("2", in) && in == TrackInput { 1, 1 }));
    CHECK ((TrackInput::parse ("none", in) && in.none()));
    CHECK_FALSE (TrackInput::parse ("2+4", in));    // not a pair
    CHECK_FALSE (TrackInput::parse ("0", in));
    CHECK_FALSE (TrackInput::parse ("65", in));
    CHECK_FALSE (TrackInput::parse ("guitar", in));
}

TEST_CASE ("BL-3 Mix Snapshots capture, recall, A/B switch, handle channel edits, and restore in 1 undo step", "[bl-3][snapshots]")
{
    Project p;
    p.tracks.clear();
    p.mixer.resize (4); // 0=Master, 1=Lead, 2=AuxVerb, 3=ExtraUnused
    p.mixer[0].volume = 0.95f;
    p.mixer[1].name = "Lead";
    p.mixer[1].volume = 0.85f;
    p.mixer[1].pan = -0.35f;
    p.mixer[1].muted = false;
    p.mixer[1].solo = true;
    p.mixer[1].mono = true;
    p.mixer[1].effectsOn = true;
    p.mixer[1].eq.lowGain = 2.5f;
    p.mixer[1].eq.midGain = -1.5f;
    p.mixer[1].eq.highGain = 3.0f;
    p.mixer[1].invertPolarity = true;
    p.mixer[1].separation = -0.4f;
    p.mixer[1].swapSides = true;
    p.mixer[1].delayMs = 4.5f;
    p.mixer[2].name = "AuxVerb";
    p.mixer[2].volume = 0.7f;
    REQUIRE (routing::addSend (p, 1, 2, 0.6f, true));
    p.mixer[1].sends[0].inverted = true;

    const auto fx1 = p.addEffect (1, "eq");
    const auto fx2 = p.addEffect (1, "compressor");
    REQUIRE (fx1 != invalidId);
    REQUIRE (fx2 != invalidId);
    p.findEffect (fx1)->bypassed = false;
    p.findEffect (fx2)->bypassed = true;

    // Capture Snapshot A ("Warm Lead")
    const auto snapA = captureMixSnapshot (p, "Warm Lead");
    REQUIRE (snapA != invalidId);
    REQUIRE (p.mixSnapshots.size() == 1);
    CHECK (p.findMixSnapshot (snapA)->name == "Warm Lead");

    // Mutate mixer extensively + add a brand-new channel & extra effect slot
    p.mixer[0].volume = 0.5f;
    p.mixer[1].volume = 0.25f;
    p.mixer[1].pan = 0.8f;
    p.mixer[1].muted = true;
    p.mixer[1].solo = false;
    p.mixer[1].mono = false;
    p.mixer[1].effectsOn = false;
    p.mixer[1].eq.lowGain = -6.0f;
    p.mixer[1].eq.midGain = 4.0f;
    p.mixer[1].eq.highGain = -3.0f;
    p.mixer[1].invertPolarity = false;
    p.mixer[1].separation = 0.75f;
    p.mixer[1].swapSides = false;
    p.mixer[1].delayMs = 0.0f;
    p.mixer[1].sends[0].level = 0.1f;
    p.mixer[1].sends[0].preFader = false;
    p.mixer[1].sends[0].muted = true;
    p.mixer[1].sends[0].inverted = false;
    p.findEffect (fx1)->bypassed = true;
    p.findEffect (fx2)->bypassed = false;
    const auto fx3 = p.addEffect (1, "reverb");
    REQUIRE (fx3 != invalidId);
    p.findEffect (fx3)->bypassed = true;

    const auto newBus = routing::addBus (p, "New Bus");
    REQUIRE (newBus == 4);
    p.mixer[static_cast<size_t> (newBus)].volume = 0.63f;

    // Capture Snapshot B ("Dry Rough")
    const auto snapB = captureMixSnapshot (p, "Dry Rough");
    REQUIRE (snapB != invalidId);

    // Save pre-recall copy (simulating single Studio::checkpoint() for 1-step Undo)
    const auto beforeRecall = p;

    // Recall Snapshot A -> all original settings restored, extra channel & extra FX slot preserved safely
    REQUIRE (applyMixSnapshot (p, snapA));
    CHECK (std::abs (p.mixer[0].volume - 0.95f) < 1.0e-5f);
    CHECK (std::abs (p.mixer[1].volume - 0.85f) < 1.0e-5f);
    CHECK (std::abs (p.mixer[1].pan - (-0.35f)) < 1.0e-5f);
    CHECK_FALSE (p.mixer[1].muted);
    CHECK (p.mixer[1].solo);
    CHECK (p.mixer[1].mono);
    CHECK (p.mixer[1].effectsOn);
    CHECK (std::abs (p.mixer[1].eq.lowGain - 2.5f) < 1.0e-5f);
    CHECK (std::abs (p.mixer[1].eq.midGain - (-1.5f)) < 1.0e-5f);
    CHECK (std::abs (p.mixer[1].eq.highGain - 3.0f) < 1.0e-5f);
    CHECK (p.mixer[1].invertPolarity);
    CHECK (std::abs (p.mixer[1].separation - (-0.4f)) < 1.0e-5f);
    CHECK (p.mixer[1].swapSides);
    CHECK (std::abs (p.mixer[1].delayMs - 4.5f) < 1.0e-5f);
    CHECK (std::abs (p.mixer[1].sends[0].level - 0.6f) < 1.0e-5f);
    CHECK (p.mixer[1].sends[0].preFader);
    CHECK_FALSE (p.mixer[1].sends[0].muted);
    CHECK (p.mixer[1].sends[0].inverted);
    CHECK_FALSE (p.mixer[1].effects[0].bypassed);
    CHECK (p.mixer[1].effects[1].bypassed);
    CHECK (p.mixer[1].effects[2].bypassed); // added after snapA: safely untouched
    CHECK (std::abs (p.mixer[static_cast<size_t> (newBus)].volume - 0.63f) < 1.0e-5f); // extra channel untouched

    // 1-step Undo restores exact pre-recall state
    p = beforeRecall;
    CHECK (std::abs (p.mixer[1].volume - 0.25f) < 1.0e-5f);
    CHECK (p.mixer[1].muted);

    // Instant A/B recall between A and B
    REQUIRE (applyMixSnapshot (p, snapA));
    CHECK (std::abs (p.mixer[1].volume - 0.85f) < 1.0e-5f);
    REQUIRE (applyMixSnapshot (p, snapB));
    CHECK (std::abs (p.mixer[1].volume - 0.25f) < 1.0e-5f);
    CHECK (p.mixer[1].muted);
    CHECK (p.mixer[1].effects[0].bypassed);
    CHECK_FALSE (p.mixer[1].effects[1].bypassed);

    // Channel move & remove remap snapshot channel/send indices cleanly
    REQUIRE (routing::moveChannel (p, 2, 3)); // AuxVerb 2 -> 3, ExtraUnused 3 -> 2
    REQUIRE (routing::removeChannel (p, 2));  // remove ExtraUnused; AuxVerb 3 -> 2
    REQUIRE (applyMixSnapshot (p, snapA));
    CHECK (std::abs (p.mixer[1].sends[0].level - 0.6f) < 1.0e-5f);
    CHECK (p.mixer[1].sends[0].target == 2);

    // Missing id returns false; empty name auto-numbers; maxMixSnapshots limit enforced
    CHECK_FALSE (applyMixSnapshot (p, 9999999));
    const auto autoNamed = captureMixSnapshot (p, "");
    REQUIRE (autoNamed != invalidId);
    CHECK_FALSE (p.findMixSnapshot (autoNamed)->name.empty());
    while (p.mixSnapshots.size() < Project::maxMixSnapshots)
        REQUIRE (captureMixSnapshot (p, "S") != invalidId);
    CHECK (captureMixSnapshot (p, "Overflow") == invalidId);
}
