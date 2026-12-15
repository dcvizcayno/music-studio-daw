#include <ms/model/Arrangements.h>
#include <ms/model/Recording.h>
#include <ms/model/Routing.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <set>

using namespace ms::model;
using Catch::Approx;

namespace
{
    MixerChannel channel (const char* name)
    {
        MixerChannel c;
        c.name = name;
        return c;
    }
}

TEST_CASE ("Arrangements: add, switch, clone, rename and remove keep each arrangement's clips", "[arrangements]")
{
    Project p;
    const auto pat = p.addPattern ("Beat");
    const auto track = p.addTrack ("Drums", TrackKind::midi);
    p.findTrack (track)->mixerChannel = 0;
    const auto clip = p.addPatternClip (track, pat, 4.0);
    p.addMarker (8.0, "Chorus");
    p.loopEndBeat = 32.0;

    REQUIRE (arrangements::count (p) == 1);
    CHECK (arrangements::names (p) == std::vector<std::string> { "Arrangement" });

    // "Add one": the same tracks, nothing on them.
    const auto added = arrangements::add (p, "Live", false);
    CHECK (added == 1);
    CHECK (p.arrangementName == "Live");
    REQUIRE (p.tracks.size() == 1);
    CHECK (p.tracks[0].name == "Drums");
    CHECK (p.tracks[0].id != track);   // a track of its own
    CHECK (p.tracks[0].clips.empty());
    CHECK (p.markers.empty());
    CHECK (p.loopEndBeat == Approx (32.0));

    // Back to the first: its clip and marker are there again.
    REQUIRE (arrangements::switchTo (p, 0));
    CHECK (p.arrangementName == "Arrangement");
    REQUIRE (p.findClip (clip) != nullptr);
    CHECK (p.markers.size() == 1);
    CHECK_FALSE (arrangements::switchTo (p, 0));   // already shown

    // Clone copies the clips with fresh ids and a unique name.
    const auto cloned = arrangements::add (p, {}, true);
    CHECK (cloned == 2);
    CHECK (p.arrangementName == "Arrangement 2");
    REQUIRE (p.tracks.size() == 1);
    REQUIRE (p.tracks[0].clips.size() == 1);
    CHECK (p.tracks[0].clips[0].id != clip);
    CHECK (p.tracks[0].clips[0].patternId == pat);
    CHECK (p.markers.size() == 1);
    CHECK (arrangements::names (p) == std::vector<std::string> { "Arrangement", "Live", "Arrangement 2" });

    CHECK (arrangements::rename (p, 1, "Radio edit"));
    CHECK_FALSE (arrangements::rename (p, 1, ""));
    CHECK (arrangements::names (p)[1] == "Radio edit");

    // Removing the shown one shows its neighbour; the last one stays.
    CHECK (arrangements::remove (p, 2));
    CHECK (p.arrangementName == "Radio edit");
    CHECK (arrangements::remove (p, 0));
    CHECK (arrangements::count (p) == 1);
    CHECK (p.arrangementIndex == 0);
    CHECK_FALSE (arrangements::remove (p, 0));
}

TEST_CASE ("Arrangements: mixer edits reach the tracks of stored arrangements", "[arrangements]")
{
    Project p;
    p.mixer.push_back (channel ("Keys"));
    p.mixer.push_back (channel ("Bass"));
    const auto bass = p.addTrack ("Bass", TrackKind::audio);
    p.findTrack (bass)->mixerChannel = 2;
    (void) arrangements::add (p, "B", false);   // the copy of the bass track plays through 2 too
    (void) arrangements::switchTo (p, 0);

    // Channel 1 is used by nothing: removing it renumbers 2 to 1 in both arrangements.
    REQUIRE (routing::removeChannel (p, 1));
    CHECK (p.findTrack (bass)->mixerChannel == 1);
    REQUIRE (p.otherArrangements.size() == 1);
    CHECK (p.otherArrangements[0].tracks[0].mixerChannel == 1);

    // A channel only a stored arrangement uses is still in use.
    p.findTrack (bass)->mixerChannel = 0;
    CHECK_FALSE (routing::isUnused (p, 1));
}

TEST_CASE ("Arrangements: removing a track keeps instruments another arrangement plays", "[arrangements]")
{
    Project p;
    const auto inst = p.addInstrument ("Piano", InstrumentKind::synth);
    const auto pat = p.addPattern ("Riff");
    p.addNote (pat, inst, Note {});
    const auto track = p.addTrack ("Piano", TrackKind::midi);
    (void) p.addPatternClip (track, pat, 0.0);
    (void) arrangements::add (p, {}, true);   // the clone places the riff as well
    const auto shownTrack = p.tracks[0].id;
    (void) routing::removeTrack (p, shownTrack);
    CHECK (p.findInstrument (inst) != nullptr);
}

TEST_CASE ("Clip groups select together, ungroup, and copies get their own group", "[arrangements]")
{
    Project p;
    const auto pat = p.addPattern ("A");
    const auto t = p.addTrack ("T", TrackKind::midi);
    const auto a = p.addPatternClip (t, pat, 0.0);
    const auto b = p.addPatternClip (t, pat, 4.0);
    const auto c = p.addPatternClip (t, pat, 8.0);

    CHECK (arrangements::group (p, { a }) == invalidId);   // one clip is no group
    const auto g = arrangements::group (p, { a, b });
    REQUIRE (g != invalidId);
    CHECK (arrangements::withGroups (p, { a }) == std::vector<Id> { a, b });
    CHECK (arrangements::withGroups (p, { c }) == std::vector<Id> { c });

    // Copies of a and b form a group of their own.
    auto& clips = p.findTrack (t)->clips;
    auto copyA = clips[0], copyB = clips[1];
    copyA.id = p.newId();
    copyB.id = p.newId();
    clips.push_back (copyA);
    clips.push_back (copyB);
    arrangements::regroupCopies (p, { copyA.id, copyB.id });
    CHECK (p.findClip (copyA.id)->group != g);
    CHECK (p.findClip (copyA.id)->group == p.findClip (copyB.id)->group);
    CHECK (arrangements::withGroups (p, { a }).size() == 2);

    CHECK (arrangements::ungroup (p, { b }) == 2);
    CHECK (p.findClip (a)->group == invalidId);
    CHECK (arrangements::withGroups (p, { a }) == std::vector<Id> { a });
}

TEST_CASE ("Lock to content locks to the clip a track holds most, or the first that lands", "[arrangements]")
{
    Project p;
    const auto a = p.addPattern ("A");
    const auto b = p.addPattern ("B");
    const auto t = p.addTrack ("T", TrackKind::midi);
    (void) p.addPatternClip (t, a, 0.0);
    (void) p.addPatternClip (t, b, 4.0);
    (void) p.addPatternClip (t, b, 8.0);

    REQUIRE (arrangements::setContentLock (p, t, true));
    const auto locked = arrangements::lockedContent (p, t);
    REQUIRE (locked.has_value());
    CHECK (locked->kind == ClipKind::pattern);
    CHECK (locked->patternId == b);

    // An empty locked track waits for its first clip.
    const auto empty = p.addTrack ("Vox", TrackKind::audio);
    REQUIRE (arrangements::setContentLock (p, empty, true));
    CHECK_FALSE (arrangements::lockedContent (p, empty).has_value());
    (void) p.addAudioClip (empty, "/songs/vox.wav", 0.0, 8.0);
    const auto vox = arrangements::lockedContent (p, empty);
    REQUIRE (vox.has_value());
    CHECK (vox->kind == ClipKind::audio);
    CHECK (vox->audioFile == "/songs/vox.wav");
    CHECK (vox->lengthBeats == Approx (8.0));

    REQUIRE (arrangements::setContentLock (p, t, false));
    CHECK_FALSE (arrangements::lockedContent (p, t).has_value());
    CHECK_FALSE (arrangements::setContentLock (p, p.addTrack ("F", TrackKind::folder), true));
}

TEST_CASE ("Split by channel makes one pattern per instrument on tracks under the clip", "[arrangements]")
{
    Project p;
    const auto kick = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto snare = p.addInstrument ("Snare", InstrumentKind::snare);
    const auto bass = p.addInstrument ("Bass", InstrumentKind::synth);
    const auto pat = p.addPattern ("Beat");
    p.toggleStep (pat, kick, 0);
    p.toggleStep (pat, snare, 4);
    p.addNote (pat, bass, Note { invalidId, 0.0, 1.0, 36, 0.8f });
    const auto t = p.addTrack ("Beat", TrackKind::midi);
    const auto other = p.addTrack ("Other", TrackKind::audio);
    (void) p.addPatternClip (t, pat, 0.0);
    (void) p.addPatternClip (t, pat, 4.0);

    const auto split = arrangements::splitByChannel (p, pat);
    REQUIRE (split.patterns.size() == 3);
    CHECK (split.tracks.size() == 2);
    CHECK (split.clips == 2);
    CHECK (p.findPattern (split.patterns[0])->name == "Beat - Kick");
    CHECK (p.findPattern (split.patterns[2])->notes.at (bass).size() == 1);
    CHECK (p.findPattern (split.patterns[1])->steps.count (kick) == 0);

    // Order: Beat, Snare, Bass, Other. Each holds its instrument's two clips.
    REQUIRE (p.tracks.size() == 4);
    CHECK (p.tracks[0].id == t);
    CHECK (p.tracks[1].name == "Snare");
    CHECK (p.tracks[2].name == "Bass");
    CHECK (p.tracks[3].id == other);
    for (int i = 0; i < 3; ++i)
    {
        REQUIRE (p.tracks[static_cast<size_t> (i)].clips.size() == 2);
        CHECK (p.tracks[static_cast<size_t> (i)].clips[0].patternId == split.patterns[static_cast<size_t> (i)]);
    }
    CHECK (arrangements::patternUses (p, pat) == 0);   // the original stays, unused

    // A one-instrument pattern has nothing to split.
    CHECK (arrangements::splitByChannel (p, split.patterns[0]).patterns.empty());
}

TEST_CASE ("The picker finds and removes unused patterns, counting every arrangement", "[arrangements]")
{
    Project p;
    p.patterns.clear();
    const auto first = p.addPattern ("Pattern 1");
    const auto used = p.addPattern ("Verse");
    const auto storedOnly = p.addPattern ("Bridge");
    const auto unused = p.addPattern ("Idea");
    const auto t = p.addTrack ("T", TrackKind::midi);
    (void) p.addPatternClip (t, used, 0.0);
    (void) arrangements::add (p, "B", false);
    (void) p.addPatternClip (p.tracks[0].id, storedOnly, 0.0);
    (void) arrangements::switchTo (p, 0);

    CHECK (arrangements::patternUses (p, used) == 1);
    CHECK (arrangements::patternUses (p, storedOnly) == 1);
    const auto removed = arrangements::removeUnusedPatterns (p);
    CHECK (removed == std::vector<std::string> { "Idea" });
    CHECK (p.findPattern (first) != nullptr);   // the first pattern always stays
    CHECK (p.findPattern (unused) == nullptr);
}

TEST_CASE ("Consolidate spans the selection and renders only those clips", "[arrangements]")
{
    Project p;
    const auto pat = p.addPattern ("A");
    const auto t = p.addTrack ("T", TrackKind::midi);
    const auto a = p.addPatternClip (t, pat, 2.0);
    const auto b = p.addPatternClip (t, pat, 10.0);
    const auto c = p.addPatternClip (t, pat, 20.0);
    p.findClip (b)->muted = true;
    p.findTrack (t)->muted = true;
    const auto s = arrangements::span (p, { a, b });
    CHECK (s.fromBeat == Approx (2.0));
    CHECK (s.toBeat == Approx (14.0));
    auto only = arrangements::onlyClips (p, { a, b });
    REQUIRE (only.tracks[0].clips.size() == 2);
    CHECK_FALSE (only.tracks[0].muted);
    CHECK_FALSE (only.tracks[0].clips[1].muted);
    CHECK (only.findClip (c) == nullptr);
}

TEST_CASE ("Input quantize moves recorded starts to the grid", "[recording]")
{
    std::vector<RecordedNote> notes { { 1.1, 0.5, 60, 0.8f }, { 0.26, 0.25, 62, 0.8f } };
    quantizeRecorded (notes, 0.25);
    CHECK (notes[0].startBeat == Approx (0.25));
    CHECK (notes[1].startBeat == Approx (1.0));
    CHECK (notes[1].lengthBeats == Approx (0.5));
    quantizeRecorded (notes, 0.0);   // off
    CHECK (notes[1].startBeat == Approx (1.0));
}

TEST_CASE ("Recording in Pattern mode overdubs into the pattern and wraps at its end", "[recording]")
{
    Project p;
    const auto inst = p.addInstrument ("Keys", InstrumentKind::synth);
    const auto pat = p.addPattern ("Loop");   // 16 steps = 4 beats
    p.addNote (pat, inst, Note { invalidId, 0.0, 1.0, 48, 0.8f });
    const auto n = recordIntoPattern (p, pat, inst, { { 1.0, 1.0, 60, 0.5f }, { 5.0, 8.0, 64, 0.5f } });
    CHECK (n == 2);
    const auto& notes = p.findPattern (pat)->notes.at (inst);
    REQUIRE (notes.size() == 3);
    CHECK (notes[1].key == 60);
    CHECK (notes[2].key == 64);                       // played on the second pass at beat 5: beat 1
    CHECK (notes[2].startBeat == Approx (1.0));
    CHECK (notes[2].lengthBeats == Approx (3.0));     // kept inside the pattern
}

TEST_CASE ("The score log turns the last minutes of playing into notes per instrument", "[recording]")
{
    const Id piano = 7, bass = 9;
    std::vector<ScoreEvent> log {
        { 10.0, piano, 0x90, 60, 100 },   // before the window
        { 10.5, piano, 0x80, 60, 0 },
        { 100.0, piano, 0x90, 64, 127 },
        { 100.5, piano, 0x80, 64, 0 },
        { 101.0, bass, 0x90, 36, 64 },    // still held at the end
    };
    const auto notes = scoreLogNotes (log, 60.0, 102.0, 120.0);
    REQUIRE (notes.size() == 2);
    REQUIRE (notes.at (piano).size() == 1);
    CHECK (notes.at (piano)[0].startBeat == Approx (0.0));
    CHECK (notes.at (piano)[0].lengthBeats == Approx (1.0));
    CHECK (notes.at (bass)[0].startBeat == Approx (2.0));
    CHECK (notes.at (bass)[0].lengthBeats == Approx (2.0));
    CHECK (scoreLogNotes (log, 200.0, 300.0, 120.0).empty());

    Project p;
    const auto a = p.addInstrument ("Piano", InstrumentKind::synth);
    const auto pat = p.addPattern ("Dump");
    std::map<Id, std::vector<RecordedNote>> dump { { a, { { 0.0, 1.0, 60, 0.8f }, { 6.0, 1.5, 62, 0.8f } } } };
    CHECK (dumpScoreLog (p, pat, dump) == 2);
    CHECK (p.findPattern (pat)->lengthSteps == 32);   // two bars hold a note that ends at beat 7.5
    CHECK (dumpScoreLog (p, pat, { { 12345, { { 0.0, 1.0, 60, 0.8f } } } }) == 0);   // no such instrument
}

TEST_CASE ("Arrangements: merge blends, inserts or replaces another arrangement's clips", "[arrangements][merge]")
{
    auto make = [] (Project& p, Id& drums, Id& pat)
    {
        pat = p.addPattern ("Beat");
        drums = p.addTrack ("Drums", TrackKind::midi);
        p.findTrack (drums)->mixerChannel = 0;
        p.addPatternClip (drums, pat, 0.0);   // 4 beats: bar 1
        p.addPatternClip (drums, pat, 8.0);   // bar 3
    };

    SECTION ("blend at the end lands on the bar after the last clip and keeps the source")
    {
        Project p;
        Id drums = invalidId, pat = invalidId;
        make (p, drums, pat);
        REQUIRE (arrangements::add (p, "Intro", true) == 1);   // a clone: Drums with the same two clips
        p.addMarker (2.0, "Hit");
        const auto introTracks = p.tracks;
        REQUIRE (arrangements::switchTo (p, 0));

        CHECK (arrangements::mergeLength (p, 1) == Approx (12.0));
        CHECK (arrangements::mergeLength (p, 0) == 0.0);   // the shown one cannot be a source

        const auto r = arrangements::merge (p, { 1, arrangements::MergeAt::end, arrangements::MergeMode::blend, 0.0 });
        REQUIRE (r.merged);
        CHECK (r.fromBeat == Approx (12.0));
        CHECK (r.toBeat == Approx (24.0));
        CHECK (r.clips == 2);
        CHECK (r.newTracks == 0);
        CHECK (r.markers == 1);
        REQUIRE (p.tracks.size() == 1);
        REQUIRE (p.tracks[0].clips.size() == 4);
        CHECK (p.tracks[0].clips[2].startBeat == Approx (12.0));
        CHECK (p.tracks[0].clips[3].startBeat == Approx (20.0));
        CHECK (p.tracks[0].clips[2].id != p.tracks[0].clips[0].id);
        REQUIRE (p.markers.size() == 1);
        CHECK (p.markers[0].beat == Approx (14.0));
        // The source arrangement is untouched.
        CHECK (p.otherArrangements[0].tracks == introTracks);
    }

    SECTION ("insert opens a gap at the playhead, splitting a clip across it")
    {
        Project p;
        Id drums = invalidId, pat = invalidId;
        make (p, drums, pat);
        p.addMarker (8.0, "Chorus");
        REQUIRE (arrangements::add (p, "Fill", false) == 1);
        const auto fillDrums = p.tracks[0].id;
        p.addPatternClip (fillDrums, pat, 0.0);
        const auto extra = p.addTrack ("Shaker", TrackKind::midi);
        p.addPatternClip (extra, pat, 0.0);
        REQUIRE (arrangements::switchTo (p, 0));

        const auto r = arrangements::merge (p, { 1, arrangements::MergeAt::playhead, arrangements::MergeMode::insert, 2.0 });
        REQUIRE (r.merged);
        CHECK (r.fromBeat == Approx (2.0));
        CHECK (r.toBeat == Approx (6.0));   // one bar
        CHECK (r.newTracks == 1);
        REQUIRE (p.tracks.size() == 2);
        CHECK (p.tracks[1].name == "Shaker");
        const auto& clips = p.tracks[0].clips;
        REQUIRE (clips.size() == 4);   // left half, merged, right half, bar 3
        CHECK (clips[0].startBeat == Approx (0.0));
        CHECK (clips[0].lengthBeats == Approx (2.0));
        CHECK (clips[1].startBeat == Approx (2.0));
        CHECK (clips[2].startBeat == Approx (6.0));
        CHECK (clips[2].patternOffsetBeats == Approx (2.0));
        CHECK (clips[3].startBeat == Approx (12.0));
        REQUIRE (p.markers.size() == 1);
        CHECK (p.markers[0].beat == Approx (12.0));
        REQUIRE (p.tracks[1].clips.size() == 1);
        CHECK (p.tracks[1].clips[0].startBeat == Approx (2.0));
    }

    SECTION ("replace clears the span first")
    {
        Project p;
        Id drums = invalidId, pat = invalidId;
        make (p, drums, pat);
        REQUIRE (arrangements::add (p, "Alt", false) == 1);
        const auto altDrums = p.tracks[0].id;
        p.addPatternClip (altDrums, pat, 4.0);   // bar 2 only: the merge covers two bars
        REQUIRE (arrangements::switchTo (p, 0));

        const auto r = arrangements::merge (p, { 1, arrangements::MergeAt::start, arrangements::MergeMode::replace, 0.0 });
        REQUIRE (r.merged);
        CHECK (r.toBeat == Approx (8.0));
        const auto& clips = p.tracks[0].clips;
        REQUIRE (clips.size() == 2);   // bar 1 cleared, the merged bar 2, bar 3 kept
        CHECK (clips[0].startBeat == Approx (4.0));
        CHECK (clips[1].startBeat == Approx (8.0));
    }

    SECTION ("an empty source merges nothing")
    {
        Project p;
        Id drums = invalidId, pat = invalidId;
        make (p, drums, pat);
        REQUIRE (arrangements::add (p, "Empty", false) == 1);
        REQUIRE (arrangements::switchTo (p, 0));
        const auto before = p.tracks;
        CHECK_FALSE (arrangements::merge (p, { 1, arrangements::MergeAt::end, arrangements::MergeMode::insert, 0.0 }).merged);
        CHECK (p.tracks == before);
        CHECK_FALSE (arrangements::merge (p, { 7, arrangements::MergeAt::end, arrangements::MergeMode::blend, 0.0 }).merged);
    }
}

TEST_CASE ("Song Map: songSections derives ordered sections from markers with clean empty fallback", "[bl-4][arrangements]")
{
    Project p;
    const auto pat = p.addPattern ("Beat");
    const auto drums = p.addTrack ("Drums", TrackKind::midi);
    p.addPatternClip (drums, pat, 0.0);

    // No markers -> clean empty fallback.
    CHECK (arrangements::songSections (p).empty());

    // Unsorted / duplicate beat markers still produce sorted, strictly positive sections.
    p.markers.push_back (Marker { p.newId(), 16.0, "Chorus" });
    p.markers.push_back (Marker { p.newId(), 0.0, "Intro" });
    p.markers.push_back (Marker { p.newId(), 8.0, "Verse" });
    p.markers.push_back (Marker { p.newId(), 8.0, "Duplicate" });
    p.addPatternClip (drums, pat, 20.0);   // ends at beat 24

    const auto sections = arrangements::songSections (p);
    REQUIRE (sections.size() == 3);
    CHECK (sections[0].index == 0);
    CHECK (sections[0].name == "Intro");
    CHECK (sections[0].startBeat == Approx (0.0));
    CHECK (sections[0].endBeat == Approx (8.0));

    CHECK (sections[1].index == 1);
    CHECK (sections[1].name == "Verse");
    CHECK (sections[1].startBeat == Approx (8.0));
    CHECK (sections[1].endBeat == Approx (16.0));

    CHECK (sections[2].index == 2);
    CHECK (sections[2].name == "Chorus");
    CHECK (sections[2].startBeat == Approx (16.0));
    CHECK (sections[2].endBeat == Approx (24.0));
    CHECK (sections[2].lengthBeats() == Approx (8.0));
}

TEST_CASE ("Song Map: duplicateSection copies clips, chords, lyrics, tempo, markers and automation cleanly", "[bl-4][arrangements]")
{
    Project p;
    p.bpm = 120.0;
    const auto pat = p.addPattern ("Groove");
    const auto midiTrack = p.addTrack ("Drums", TrackKind::midi);
    const auto audioTrack = p.addTrack ("Vocals", TrackKind::audio);

    // Section 0: Intro [0, 8), Section 1: Chorus [8, 16)
    p.addMarker (0.0, "Intro");
    p.addMarker (8.0, "Chorus");

    const auto introMidi = p.addPatternClip (midiTrack, pat, 0.0);     // [0, 4)
    const auto chorusMidi = p.addPatternClip (midiTrack, pat, 8.0);    // [8, 12)
    // Audio clip spans [4, 12), crossing the boundary at beat 8.
    const auto spanningAudio = p.addAudioClip (audioTrack, "vox.wav", 4.0, 8.0);
    (void) spanningAudio;

    ChordSymbol cIntro;
    cIntro.id = p.newId();
    cIntro.beat = 0.0;
    cIntro.lengthBeats = 4.0;
    cIntro.degree = 0;
    ChordSymbol cChorus;
    cChorus.id = p.newId();
    cChorus.beat = 8.0;
    cChorus.lengthBeats = 8.0;
    cChorus.degree = 4;
    p.chords = { cIntro, cChorus };

    p.lyrics = {
        LyricLine { p.newId(), 0.0, 4.0, "First line" },
        LyricLine { p.newId(), 8.0, 4.0, "Hook line" }
    };

    REQUIRE (p.setTempoPoint (4.0, 128.0));
    REQUIRE (p.setTempoPoint (12.0, 136.0));

    const auto laneId = p.addAutomationLane (AutomationTarget::volume, 0);
    REQUIRE (laneId != invalidId);
    auto* lane = p.findLane (laneId);
    REQUIRE (lane != nullptr);
    lane->setPoint (AutomationPoint { 2.0, 0.5f, 0.25f });
    lane->setPoint (AutomationPoint { 10.0, 0.9f, -0.25f });

    // Invalid calls leave project unchanged.
    const auto beforeInvalid = p;
    CHECK_FALSE (arrangements::duplicateSection (p, 8.0, 8.0, 16.0));
    CHECK_FALSE (arrangements::duplicateSection (p, -1.0, 8.0, 16.0));
    CHECK_FALSE (arrangements::duplicateSection (p, 0.0, 8.0, std::numeric_limits<double>::quiet_NaN()));
    CHECK (p.tracks == beforeInvalid.tracks);

    // Duplicate Intro [0, 8) immediately after Intro at beat 8.0.
    REQUIRE (arrangements::duplicateSection (p, 0.0, 8.0, 8.0));

    // Markers: Intro at 0, duplicated Intro at 8, shifted Chorus at 16.
    REQUIRE (p.markers.size() == 3);
    CHECK (p.markers[0].name == "Intro");
    CHECK (p.markers[0].beat == Approx (0.0));
    CHECK (p.markers[1].name == "Intro");
    CHECK (p.markers[1].beat == Approx (8.0));
    CHECK (p.markers[1].id != p.markers[0].id);
    CHECK (p.markers[2].name == "Chorus");
    CHECK (p.markers[2].beat == Approx (16.0));

    // MIDI clips: original at 0, duplicate at 8 (new unique ID), Chorus shifted to 16.
    const auto& mClips = p.findTrack (midiTrack)->clips;
    REQUIRE (mClips.size() == 3);
    CHECK (mClips[0].id == introMidi);
    CHECK (mClips[0].startBeat == Approx (0.0));
    CHECK (mClips[1].id != introMidi);
    CHECK (mClips[1].id != chorusMidi);
    CHECK (mClips[1].startBeat == Approx (8.0));
    CHECK (mClips[2].id == chorusMidi);
    CHECK (mClips[2].startBeat == Approx (16.0));

    // Audio clips: [4, 8) kept, duplicated slice [12, 16), right half of spanning clip shifted to [16, 20).
    const auto& aClips = p.findTrack (audioTrack)->clips;
    REQUIRE (aClips.size() == 3);
    CHECK (aClips[0].startBeat == Approx (4.0));
    CHECK (aClips[0].lengthBeats == Approx (4.0));
    CHECK (aClips[1].startBeat == Approx (12.0));
    CHECK (aClips[1].lengthBeats == Approx (4.0));
    CHECK (aClips[1].id != aClips[0].id);
    CHECK (aClips[2].startBeat == Approx (16.0));
    CHECK (aClips[2].lengthBeats == Approx (4.0));
    CHECK (aClips[2].audioOffsetSeconds > 0.0);

    // All clip IDs across all tracks are strictly unique.
    std::set<Id> allClipIds;
    for (const auto& t : p.tracks)
        for (const auto& c : t.clips)
            CHECK (allClipIds.insert (c.id).second);

    // Chords: Intro chord at 0, duplicate at 8 (unique ID), Chorus chord shifted to 16.
    REQUIRE (p.chords.size() == 3);
    CHECK (p.chords[0].beat == Approx (0.0));
    CHECK (p.chords[0].degree == 0);
    CHECK (p.chords[1].beat == Approx (8.0));
    CHECK (p.chords[1].degree == 0);
    CHECK (p.chords[1].id != p.chords[0].id);
    CHECK (p.chords[2].beat == Approx (16.0));
    CHECK (p.chords[2].degree == 4);

    // Lyrics: First line at 0, duplicate at 8 (unique ID), Hook line shifted to 16.
    REQUIRE (p.lyrics.size() == 3);
    CHECK (p.lyrics[0].beat == Approx (0.0));
    CHECK (p.lyrics[0].text == "First line");
    CHECK (p.lyrics[1].beat == Approx (8.0));
    CHECK (p.lyrics[1].text == "First line");
    CHECK (p.lyrics[1].id != p.lyrics[0].id);
    CHECK (p.lyrics[2].beat == Approx (16.0));
    CHECK (p.lyrics[2].text == "Hook line");

    // Tempo points: 120 at 0, 128 at 4, 120 at 8 (restored for duplicate Intro), 128 at 12, 136 at 20.
    CHECK (p.tempoAt (0.0) == Approx (120.0));
    CHECK (p.tempoAt (4.0) == Approx (128.0));
    CHECK (p.tempoAt (8.0) == Approx (120.0));
    CHECK (p.tempoAt (12.0) == Approx (128.0));
    CHECK (p.tempoAt (20.0) == Approx (136.0));

    // Automation points: 2.0 (0.5), 10.0 (0.5, curve 0.25), 18.0 (0.9, curve -0.25).
    const auto* updatedLane = p.findLane (laneId);
    REQUIRE (updatedLane != nullptr);
    REQUIRE (updatedLane->points.size() == 3);
    CHECK (updatedLane->points[0].beat == Approx (2.0));
    CHECK (updatedLane->points[0].value == Approx (0.5f));
    CHECK (updatedLane->points[1].beat == Approx (10.0));
    CHECK (updatedLane->points[1].value == Approx (0.5f));
    CHECK (updatedLane->points[1].curve == Approx (0.25f));
    CHECK (updatedLane->points[2].beat == Approx (18.0));
    CHECK (updatedLane->points[2].value == Approx (0.9f));
}

TEST_CASE ("Song Map: moveSection reorders unequal sections atomically with zero data loss and Undo invariance", "[bl-4][arrangements]")
{
    Project p;
    p.bpm = 110.0;
    const auto patA = p.addPattern ("IntroBeat");
    const auto patB = p.addPattern ("VerseBeat");
    const auto patC = p.addPattern ("ChorusBeat");
    const auto track = p.addTrack ("Drums", TrackKind::midi);

    // Unequal sections: Intro [0, 8), Verse [8, 20), Chorus [20, 28)
    p.addMarker (0.0, "Intro");
    p.addMarker (8.0, "Verse");
    p.addMarker (20.0, "Chorus");

    const auto clipIntro = p.addPatternClip (track, patA, 0.0);
    const auto clipVerse = p.addPatternClip (track, patB, 16.0);
    const auto clipChorus = p.addPatternClip (track, patC, 22.0);

    p.chords = {
        ChordSymbol { p.newId(), 0.0, 4.0, 0 },
        ChordSymbol { p.newId(), 8.0, 4.0, 3 },
        ChordSymbol { p.newId(), 20.0, 4.0, 4 }
    };
    p.lyrics = {
        LyricLine { p.newId(), 1.0, 2.0, "Intro line" },
        LyricLine { p.newId(), 9.0, 2.0, "Verse line" },
        LyricLine { p.newId(), 21.0, 2.0, "Chorus line" }
    };
    REQUIRE (p.setTempoPoint (8.0, 120.0));
    REQUIRE (p.setTempoPoint (20.0, 132.0));

    const auto laneId = p.addAutomationLane (AutomationTarget::pan, 0);
    auto* lane = p.findLane (laneId);
    lane->setPoint (AutomationPoint { 2.0, -0.5f, 0.0f });
    lane->setPoint (AutomationPoint { 12.0, 0.0f, 0.0f });
    lane->setPoint (AutomationPoint { 24.0, 0.75f, 0.0f });

    // Snapshot for single-step Undo invariance verification.
    auto undoSnapshot = p;
    undoSnapshot.clearListeners();

    // No-ops return false and leave song untouched.
    CHECK_FALSE (arrangements::moveSection (p, 8.0, 20.0, 8.0));
    CHECK_FALSE (arrangements::moveSection (p, 8.0, 20.0, 20.0));
    CHECK_FALSE (arrangements::moveSection (p, 8.0, 20.0, 14.0));
    CHECK (p.markers == undoSnapshot.markers);

    // Move Chorus [20, 28) to the start (destBeat = 0.0).
    // Expected order: Chorus [0, 8), Intro [8, 16), Verse [16, 28).
    REQUIRE (arrangements::moveSection (p, 20.0, 28.0, 0.0));

    const auto movedSections = arrangements::songSections (p);
    REQUIRE (movedSections.size() == 3);
    CHECK (movedSections[0].name == "Chorus");
    CHECK (movedSections[0].startBeat == Approx (0.0));
    CHECK (movedSections[0].endBeat == Approx (8.0));
    CHECK (movedSections[1].name == "Intro");
    CHECK (movedSections[1].startBeat == Approx (8.0));
    CHECK (movedSections[1].endBeat == Approx (16.0));
    CHECK (movedSections[2].name == "Verse");
    CHECK (movedSections[2].startBeat == Approx (16.0));
    CHECK (movedSections[2].endBeat == Approx (28.0));

    // Verify all 3 clips moved cleanly with zero loss.
    const auto& clips = p.findTrack (track)->clips;
    REQUIRE (clips.size() == 3);
    CHECK (clips[0].id == clipChorus);
    CHECK (clips[0].startBeat == Approx (2.0));
    CHECK (clips[1].id == clipIntro);
    CHECK (clips[1].startBeat == Approx (8.0));
    CHECK (clips[2].id == clipVerse);
    CHECK (clips[2].startBeat == Approx (24.0));

    // Verify chords, lyrics, tempo map, and automation moved cleanly.
    REQUIRE (p.chords.size() == 3);
    CHECK (p.chords[0].degree == 4);
    CHECK (p.chords[0].beat == Approx (0.0));
    CHECK (p.chords[1].degree == 0);
    CHECK (p.chords[1].beat == Approx (8.0));
    CHECK (p.chords[2].degree == 3);
    CHECK (p.chords[2].beat == Approx (16.0));

    REQUIRE (p.lyrics.size() == 3);
    CHECK (p.lyrics[0].text == "Chorus line");
    CHECK (p.lyrics[0].beat == Approx (1.0));
    CHECK (p.lyrics[1].text == "Intro line");
    CHECK (p.lyrics[1].beat == Approx (9.0));
    CHECK (p.lyrics[2].text == "Verse line");
    CHECK (p.lyrics[2].beat == Approx (17.0));

    CHECK (p.tempoAt (0.0) == Approx (132.0));
    CHECK (p.tempoAt (8.0) == Approx (110.0));
    CHECK (p.tempoAt (16.0) == Approx (120.0));

    const auto* movedLane = p.findLane (laneId);
    REQUIRE (movedLane->points.size() == 3);
    CHECK (movedLane->points[0].beat == Approx (4.0));
    CHECK (movedLane->points[0].value == Approx (0.75f));
    CHECK (movedLane->points[1].beat == Approx (10.0));
    CHECK (movedLane->points[1].value == Approx (-0.5f));
    CHECK (movedLane->points[2].beat == Approx (20.0));
    CHECK (movedLane->points[2].value == Approx (0.0f));

    // Move Chorus [0, 8) back to the end (destBeat = 28.0) -> exact original layout restored!
    REQUIRE (arrangements::moveSection (p, 0.0, 8.0, 28.0));
    CHECK (p.tracks == undoSnapshot.tracks);
    CHECK (p.chords == undoSnapshot.chords);
    CHECK (p.lyrics == undoSnapshot.lyrics);
    CHECK (p.markers == undoSnapshot.markers);
    CHECK (p.automation == undoSnapshot.automation);
    CHECK (p.bpm == Approx (undoSnapshot.bpm));
    CHECK (p.tempoPoints == undoSnapshot.tempoPoints);

    // Verify 1-step Undo snapshot restoration after mutation.
    REQUIRE (arrangements::duplicateSection (p, 0.0, 8.0, 28.0));
    CHECK (p.markers.size() == 4);
    p = undoSnapshot;
    CHECK (p.markers.size() == 3);
    CHECK (p.tracks == undoSnapshot.tracks);
}
