#include <ms/model/Recording.h>
#include <ms/model/Takes.h>

#include <algorithm>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace ms::model;
using Catch::Matchers::WithinAbs;

TEST_CASE ("Recorded MIDI pairs into notes", "[model][recording]")
{
    const std::vector<MidiEventAt> events {
        { 0.0, 0x90, 60, 100 }, { 1.0, 0x80, 60, 0 },     // plain on/off
        { 1.0, 0x90, 64, 64 },  { 1.5, 0x90, 64, 0 },     // note-on with velocity 0 ends it
        { 2.0, 0x91, 60, 80 },                             // other channel, still held at the end
        { 2.0, 0x90, 67, 90 },  { 2.5, 0x90, 67, 90 }, { 3.0, 0x80, 67, 0 },   // a repeated note-on
        { 3.5, 0xb0, 64, 127 },                            // controller: ignored here
        { 3.6, 0x80, 70, 0 },                              // off without on: ignored
    };
    const auto notes = pairNotes (events, 4.0);
    REQUIRE (notes.size() == 5);
    CHECK (notes[0].key == 60);
    CHECK_THAT (notes[0].lengthBeats, WithinAbs (1.0, 1e-9));
    CHECK_THAT (notes[0].velocity, WithinAbs (100.0 / 127.0, 1e-6));
    CHECK (notes[1].key == 64);
    CHECK_THAT (notes[1].lengthBeats, WithinAbs (0.5, 1e-9));
    // The held note on channel 2 ends at the end of the recording.
    const auto held = std::find_if (notes.begin(), notes.end(), [] (const auto& n) { return n.key == 60 && n.startBeat == 2.0; });
    REQUIRE (held != notes.end());
    CHECK_THAT (held->lengthBeats, WithinAbs (2.0, 1e-9));
    // Repeated note-on splits into two notes.
    const auto g = std::count_if (notes.begin(), notes.end(), [] (const auto& n) { return n.key == 67; });
    CHECK (g == 2);

    // A loop wrapped while the key was down: the note ends at the loop end.
    const auto wrapped = pairNotes ({ { 7.5, 0x90, 50, 100 }, { 0.25, 0x80, 50, 0 } }, 8.0, 8.0);
    REQUIRE (wrapped.size() == 1);
    CHECK_THAT (wrapped[0].lengthBeats, WithinAbs (0.5, 1e-9));
}

TEST_CASE ("A recorded take becomes whole-bar patterns on the track", "[model][recording]")
{
    Project p;
    const auto inst = p.addInstrument ("Keys", InstrumentKind::synth);
    const auto track = p.addTrack ("Keys");

    // Recording started in bar 2 (beat 5), notes until beat 10.5.
    const std::vector<RecordedNote> notes { { 5.2, 1.0, 60, 0.8f }, { 9.0, 1.5, 64, 0.7f } };
    const auto take = addRecordedTake (p, track, inst, notes, 5.0, 10.5, "Take 1");
    REQUIRE (take.clips.size() == 1);
    CHECK (take.notes == 2);
    const auto* clip = p.findClip (take.clips[0]);
    CHECK_THAT (clip->startBeat, WithinAbs (4.0, 1e-9));         // bar 2
    const auto* pattern = p.findPattern (take.patterns[0]);
    CHECK (pattern->name == "Take 1");
    CHECK (pattern->lengthSteps == 32);                          // bars 2 and 3
    REQUIRE (pattern->notes.at (inst).size() == 2);
    CHECK_THAT (pattern->notes.at (inst)[0].startBeat, WithinAbs (1.2, 1e-9));

    // Longer than 16 bars: several patterns, silent stretches skipped.
    const std::vector<RecordedNote> longTake { { 0.0, 1.0, 60, 0.8f }, { 70.0, 1.0, 62, 0.8f }, { 140.0, 1.0, 64, 0.8f } };
    const auto big = addRecordedTake (p, track, inst, longTake, 0.0, 141.0, "Long");
    CHECK (big.patterns.size() == 3);
    CHECK (p.findPattern (big.patterns[1])->name == "Long 2");
    CHECK (p.findPattern (big.patterns[0])->lengthSteps == 16 * 16);

    // maxBars 0 (MIDI import, ADR-0061): one pattern as long as the take.
    const auto whole = addRecordedTake (p, track, inst, longTake, 0.0, 141.0, "Whole", 0);
    REQUIRE (whole.patterns.size() == 1);
    CHECK (p.findPattern (whole.patterns[0])->name == "Whole");
    CHECK (p.findPattern (whole.patterns[0])->lengthSteps == 36 * 16);   // bars 1 to 36
    CHECK (whole.notes == 3);

    // Past the longest pattern, it continues in a second one.
    const std::vector<RecordedNote> huge { { 0.0, 1.0, 60, 0.8f }, { 4.0 * 300.0, 1.0, 62, 0.8f } };
    const auto twoParts = addRecordedTake (p, track, inst, huge, 0.0, 0.0, "Huge", 0);
    REQUIRE (twoParts.patterns.size() == 2);
    CHECK (p.findPattern (twoParts.patterns[0])->lengthSteps == maxPatternSteps);

    // Nothing to add.
    CHECK (addRecordedTake (p, track, inst, {}, 0.0, 4.0, "Empty").clips.empty());
    CHECK (addRecordedTake (p, track, 9999, notes, 0.0, 4.0, "No instrument").clips.empty());
}

TEST_CASE ("Quantize moves notes onto the grid", "[model][recording]")
{
    Project p;
    const auto inst = p.addInstrument ("Keys", InstrumentKind::synth);
    const auto pat = p.addPattern ("A");
    const auto a = p.addNote (pat, inst, { invalidId, 0.1, 0.5, 60, 0.8f });
    const auto b = p.addNote (pat, inst, { invalidId, 1.4, 0.3, 62, 0.8f });
    auto& notes = p.findPattern (pat)->notes[inst];

    CHECK (quantizeNotes (p, pat, inst, 0.25, 0.5f) == 2);
    CHECK_THAT (notes[0].startBeat, WithinAbs (0.05, 1e-9));
    CHECK_THAT (notes[0].lengthBeats, WithinAbs (0.5, 1e-9));    // length kept
    CHECK_THAT (notes[1].startBeat, WithinAbs (1.45, 1e-9));

    CHECK (quantizeNotes (p, pat, inst, 0.25, 1.0f, { b }) == 1);   // only the selection
    CHECK_THAT (notes[0].startBeat, WithinAbs (0.05, 1e-9));
    CHECK_THAT (notes[1].startBeat, WithinAbs (1.5, 1e-9));

    CHECK (quantizeNotes (p, pat, inst, 0.25, 1.0f, { a }, true) == 1);   // starts and ends
    CHECK_THAT (notes[0].startBeat, WithinAbs (0.0, 1e-9));
    CHECK_THAT (notes[0].lengthBeats, WithinAbs (0.5, 1e-9));
    CHECK (quantizeNotes (p, pat, inst, 0.25, 1.0f) == 0);           // already on the grid
}

TEST_CASE ("Punch keeps only notes inside the range", "[model][recording]")
{
    const std::vector<RecordedNote> notes {
        { 15.0, 0.5, 60, 0.8f },   // before the punch-in: dropped
        { 16.0, 1.0, 62, 0.8f },   // inside
        { 31.5, 2.0, 64, 0.8f },   // runs past the punch-out: cut there
        { 32.0, 1.0, 65, 0.8f },   // at the punch-out: dropped
    };
    const auto kept = notesInRange (notes, 16.0, 32.0);
    REQUIRE (kept.size() == 2);
    CHECK (kept[0].key == 62);
    CHECK (kept[1].key == 64);
    CHECK_THAT (kept[1].lengthBeats, WithinAbs (0.5, 1e-9));
    CHECK (notesInRange (notes, 8.0, 8.0).empty());
}

TEST_CASE ("Punching over audio replaces the audio inside the range", "[model][recording]")
{
    Project song;
    song.bpm = 120.0;
    const auto track = song.addTrack ("Vocals");
    const auto take = song.addAudioClip (track, "/tmp/take1.wav", 0.0, 32.0);   // bars 1 to 8
    const auto other = song.addAudioClip (track, "/tmp/later.wav", 40.0, 4.0);  // untouched, after the range

    CHECK (clearAudioRange (song, track, 16.0, 24.0) > 0);

    const auto* t = song.findTrack (track);
    std::vector<const Clip*> audio;
    for (const auto& c : t->clips)
        audio.push_back (&c);
    std::sort (audio.begin(), audio.end(), [] (auto* a, auto* b) { return a->startBeat < b->startBeat; });
    REQUIRE (audio.size() == 3);
    CHECK (audio[0]->id == take);
    CHECK_THAT (audio[0]->endBeat(), WithinAbs (16.0, 1e-9));
    CHECK_THAT (audio[1]->startBeat, WithinAbs (24.0, 1e-9));
    CHECK_THAT (audio[1]->endBeat(), WithinAbs (32.0, 1e-9));
    CHECK_THAT (audio[1]->audioOffsetSeconds, WithinAbs (12.0, 1e-9));   // 24 beats at 120 BPM
    CHECK (audio[2]->id == other);

    // Nothing in the range: nothing changes.
    CHECK (clearAudioRange (song, track, 16.0, 24.0) == 0);
    // A clip wholly inside goes away.
    CHECK (clearAudioRange (song, track, 39.0, 48.0) == 1);
    CHECK (song.findClip (other) == nullptr);
}

TEST_CASE ("A loop recording is cut into one slice per pass", "[model][recording][takes]")
{
    // Loop bars 2 to 3 (beats 4 to 12) at 120 BPM; recording starts at beat 0 (a bar of
    // pre-roll) and runs 2.5 passes of the loop after it.
    const auto slices = slicePasses (0.0, 4.0 + 8.0 * 2.5, 4.0, 12.0, true, 120.0);
    REQUIRE (slices.size() == 3);
    CHECK (slices[0].pass == 0);
    CHECK_THAT (slices[0].fromBeat, WithinAbs (4.0, 1e-9));
    CHECK_THAT (slices[0].toBeat, WithinAbs (12.0, 1e-9));
    CHECK_THAT (slices[0].fileSeconds, WithinAbs (2.0, 1e-9));    // 4 beats of pre-roll
    CHECK_THAT (slices[1].fromBeat, WithinAbs (4.0, 1e-9));
    CHECK_THAT (slices[1].fileSeconds, WithinAbs (6.0, 1e-9));    // 12 beats in
    CHECK_THAT (slices[2].toBeat, WithinAbs (8.0, 1e-9));         // the half pass at the end
    CHECK_THAT (slices[2].fileSeconds, WithinAbs (10.0, 1e-9));

    // A stop just after the wrap leaves no sliver of a take.
    CHECK (slicePasses (4.0, 8.25, 4.0, 12.0, true, 120.0).size() == 1);
    // Without looping there is one pass, cut to the range (punch).
    const auto punch = slicePasses (0.0, 20.0, 4.0, 12.0, false, 120.0);
    REQUIRE (punch.size() == 1);
    CHECK_THAT (punch[0].toBeat, WithinAbs (12.0, 1e-9));
}

TEST_CASE ("Loop-recorded MIDI splits into one take per pass", "[model][recording][takes]")
{
    std::vector<MidiEventAt> events {
        { 4.0, 0x90, 60, 100, 0 }, { 5.0, 0x80, 60, 0, 0 },        // pass 0
        { 11.5, 0x90, 62, 100, 0 }, { 12.25, 0x80, 62, 0, 1 },     // held over the wrap: ends at the loop end
        { 12.1, 0x90, 64, 100, 0 }, { 12.6, 0x80, 64, 0, 0 },      // stamped past the end in the wrapping block: pass 1
        { 6.0, 0x90, 65, 100, 1 }, { 6.5, 0x80, 65, 0, 1 },        // pass 1
        { 3.9, 0x90, 67, 100, 2 }, { 4.4, 0x80, 67, 0, 2 },        // pass 2, moved before the start by latency: pass 1 end
    };
    const auto byPass = notesByPass (events, 4.0, 12.0, 7.0, 2);
    REQUIRE (byPass.count (0) == 1);
    REQUIRE (byPass.at (0).size() == 2);
    CHECK_THAT (byPass.at (0)[1].lengthBeats, WithinAbs (0.5, 1e-9));   // 62 cut at the loop end
    REQUIRE (byPass.count (1) == 1);
    const auto& second = byPass.at (1);
    REQUIRE (second.size() == 3);
    CHECK (second[0].key == 64);
    CHECK_THAT (second[0].startBeat, WithinAbs (4.1, 1e-9));
    CHECK (second[1].key == 65);
    CHECK (second[2].key == 67);
    CHECK_THAT (second[2].startBeat, WithinAbs (11.9, 1e-9));
}

TEST_CASE ("Count-in choices convert to beats and names", "[model][recording]")
{
    CHECK (countInBeats (CountIn::off, 4.0) == 0.0);
    CHECK (countInBeats (CountIn::oneBeat, 4.0) == 1.0);
    CHECK (countInBeats (CountIn::twoBeats, 3.0) == 2.0);
    CHECK (countInBeats (CountIn::oneBar, 3.0) == 3.0);
    CHECK (countInBeats (CountIn::twoBars, 4.0) == 8.0);
    CHECK (countInBeats (CountIn::fourBars, 4.0) == 16.0);
    for (const auto c : { CountIn::off, CountIn::oneBeat, CountIn::twoBeats, CountIn::oneBar, CountIn::twoBars, CountIn::fourBars })
        CHECK (countInFromName (countInName (c)) == c);
    CHECK (countInFromName ("nonsense") == CountIn::off);
}

TEST_CASE ("Recorded audio is placed by latency and offset", "[model][recording]")
{
    Project song;
    song.bpm = 120.0;   // 0.5 s per beat
    auto p = placeRecordedAudio (song, 4.0, 0.02);   // 20 ms late: skip the start of the file
    CHECK (p.startBeat == 4.0);
    CHECK_THAT (p.fileOffsetSeconds, WithinAbs (0.02, 1e-12));
    p = placeRecordedAudio (song, 4.0, -0.25);   // early: the clip starts later
    CHECK_THAT (p.startBeat, WithinAbs (4.5, 1e-9));
    CHECK (p.fileOffsetSeconds == 0.0);

    // A 20 ms offset change moves a recording by 20 ms in time.
    const auto a = placeRecordedAudio (song, 4.0, 0.0);
    const auto b = placeRecordedAudio (song, 4.0, 0.02);
    const auto onsetA = song.secondsAt (a.startBeat) - a.fileOffsetSeconds;
    const auto onsetB = song.secondsAt (b.startBeat) - b.fileOffsetSeconds;
    CHECK_THAT (onsetA - onsetB, WithinAbs (0.02, 1e-9));
}

TEST_CASE ("MIDI 2.0 note detail goes to the matching recorded notes", "[recording][midi2]")
{
    std::vector<ms::model::RecordedNote> notes { { 0.0, 1.0, 60, 0.5f }, { 2.0, 1.0, 60, 0.5f }, { 1.0, 1.0, 64, 0.5f }, { 3.0, 1.0, 67, 0.5f } };
    ms::model::NoteDetail first { 60, 0.25f }, second { 60, 0.75f }, other { 64, -1.0f };
    second.finePitch = 0.9f;
    other.modX = 0.1f;
    ms::model::applyNoteDetails (notes, { first, other, second });
    CHECK (notes[0].velocity == 0.25f);
    CHECK (notes[1].velocity == 0.75f);
    CHECK (notes[1].finePitch == 0.9f);
    CHECK (notes[2].velocity == 0.5f);   // no velocity sent: kept
    CHECK (notes[2].modX == 0.1f);
    CHECK (notes[3].velocity == 0.5f);   // no detail for this key
}

TEST_CASE ("P3-F01/P3-F02: addTakePreservingComp appends a new take without overwriting the active comp",
           "[model][recording][takes][p3-f01][p3-f02]")
{
    Project song;
    const auto track = song.addTrack ("Lead Vocal", TrackKind::audio);

    auto makeAudioClip = [] (double start, double len, const char* file)
    {
        Clip c;
        c.kind = ClipKind::audio;
        c.startBeat = start;
        c.lengthBeats = len;
        c.audioFile = file;
        return c;
    };

    Take t1;
    t1.name = "Take 1";
    t1.clips.push_back (makeAudioClip (0.0, 8.0, "/tmp/v1.wav"));
    Take t2;
    t2.name = "Take 2";
    t2.clips.push_back (makeAudioClip (0.0, 8.0, "/tmp/v2.wav"));

    const auto groupId = addTakes (song, track, 0.0, 8.0, { t1, t2 });
    REQUIRE (groupId != invalidId);
    auto* grp = findTakeGroup (song, track, groupId);
    REQUIRE (grp != nullptr);
    const auto t1Id = grp->takes[0].id;
    const auto t2Id = grp->takes[1].id;
    REQUIRE (setComp (song, track, groupId, 0.0, 4.0, t1Id));
    REQUIRE (setComp (song, track, groupId, 4.0, 8.0, t2Id));

    // Append a recovered / punched Take 3 over [2, 6): existing comp [0,4)=t1, [4,8)=t2 MUST stay intact.
    Take t3;
    t3.name = "Recovered 3";
    t3.clips.push_back (makeAudioClip (2.0, 4.0, "/tmp/v3.wav"));
    const auto added = addTakePreservingComp (song, track, 2.0, 6.0, std::move (t3));
    REQUIRE (added.groupId == groupId);
    REQUIRE (added.takeId != invalidId);

    grp = findTakeGroup (song, track, groupId);
    REQUIRE (grp != nullptr);
    REQUIRE (grp->takes.size() == 3);
    REQUIRE (grp->comp.size() == 2);
    CHECK (grp->comp[0].takeId == t1Id);
    CHECK_THAT (grp->comp[0].fromBeat, WithinAbs (0.0, 1e-9));
    CHECK_THAT (grp->comp[0].toBeat, WithinAbs (4.0, 1e-9));
    CHECK (grp->comp[1].takeId == t2Id);
    CHECK_THAT (grp->comp[1].fromBeat, WithinAbs (4.0, 1e-9));
    CHECK_THAT (grp->comp[1].toBeat, WithinAbs (8.0, 1e-9));
}

TEST_CASE ("P3-D02 + P3-F02: Combined release workflow — locks, exclusions, alternate comps, start/mid/end punch validation & Keep/Retry/Cancel",
           "[model][recording][takes][p3-d02][p3-f02]")
{
    Project song;
    song.bpm = 120.0;
    const auto track = song.addTrack ("Lead Vocal", TrackKind::audio);
    auto makeClip = [] (double start, double len, const char* file)
    {
        Clip c;
        c.kind = ClipKind::audio;
        c.startBeat = start;
        c.lengthBeats = len;
        c.audioFile = file;
        return c;
    };

    // Three verse takes over bars 1..4 ([0, 16))
    Take t1 { invalidId, "Take 1", { makeClip (0.0, 16.0, "/tmp/verse1.wav") } };
    Take t2 { invalidId, "Take 2", { makeClip (0.0, 16.0, "/tmp/verse2.wav") } };
    Take t3 { invalidId, "Take 3", { makeClip (0.0, 16.0, "/tmp/verse3.wav") } };
    const auto groupId = addTakes (song, track, 0.0, 16.0, { t1, t2, t3 });
    REQUIRE (groupId != invalidId);

    auto* grp = findTakeGroup (song, track, groupId);
    REQUIRE (grp != nullptr);
    const auto id1 = grp->takes[0].id;
    const auto id2 = grp->takes[1].id;
    const auto id3 = grp->takes[2].id;

    // 1. Keep best opening line ([0, 4) = Take 1) and LOCK it.
    REQUIRE (applyCompChoice (song, track, groupId, 0.0, 4.0, id1, true, "Initial comp"));
    REQUIRE (toggleCompLock (song, track, groupId, 0.0, 4.0));
    CHECK (isRangeLocked (*findTakeGroup (song, track, groupId), 0.0, 4.0));

    // Locked opening line MUST refuse Comp Assistant overwrite AND block Punch overlap.
    CHECK_FALSE (applyCompChoice (song, track, groupId, 0.0, 4.0, id2, true));
    const auto lockedPunch = validatePunchRange (song, *findTakeGroup (song, track, groupId), 0.0, 2.0, 2);
    CHECK_FALSE (lockedPunch.valid);
    CHECK (lockedPunch.overlapsLocked);
    CHECK_THAT (lockedPunch.preRollStartBeat, WithinAbs (0.0, 1e-9));   // clamped at project start!

    // 2. Select strongest second line ([4, 8) = Take 2) via Comp Assistant (alternate comp saved!).
    REQUIRE (applyCompChoice (song, track, groupId, 4.0, 8.0, id2, true, "Before Comp Assistant"));
    CHECK (activeCompTakeAt (*findTakeGroup (song, track, groupId), 0.0, 4.0) == id1);
    CHECK (activeCompTakeAt (*findTakeGroup (song, track, groupId), 4.0, 8.0) == id2);
    CHECK (activeCompTakeAt (*findTakeGroup (song, track, groupId), 8.0, 16.0) == id3);

    // 3. Punch validation at start (unlocked), middle, and end + empty range rejection.
    CHECK_FALSE (validatePunchRange (song, *findTakeGroup (song, track, groupId), 8.0, 8.0, 1).valid);
    const auto midPunch = validatePunchRange (song, *findTakeGroup (song, track, groupId), 10.0, 12.0, 1);
    CHECK (midPunch.valid);
    CHECK_THAT (midPunch.preRollStartBeat, WithinAbs (6.0, 1e-9));
    const auto endPunch = validatePunchRange (song, *findTakeGroup (song, track, groupId), 14.0, 16.0, 2);
    CHECK (endPunch.valid);

    // 4. Punch one word in line 3 ([10, 12)): record Punch 4 via addTakePreservingComp -> old comp MUST stay untouched!
    Take punch4 { invalidId, "Punch 4", { makeClip (10.0, 2.0, "/tmp/punch4.wav") } };
    const auto addedPunch = addTakePreservingComp (song, track, 10.0, 12.0, std::move (punch4));
    REQUIRE (addedPunch.takeId != invalidId);
    CHECK (activeCompTakeAt (*findTakeGroup (song, track, groupId), 10.0, 12.0) == id3);   // old comp untouched before Keep!

    // 5. Explicitly KEEP Punch 4 -> updates only [10, 12), preserving locked [0, 4), [4, 8), and neighbors [8, 10) / [12, 16)!
    REQUIRE (applyCompChoice (song, track, groupId, 10.0, 12.0, addedPunch.takeId, true, "Before punch"));
    grp = findTakeGroup (song, track, groupId);
    CHECK (activeCompTakeAt (*grp, 0.0, 4.0) == id1);
    CHECK (activeCompTakeAt (*grp, 4.0, 8.0) == id2);
    CHECK (activeCompTakeAt (*grp, 8.0, 10.0) == id3);
    CHECK (activeCompTakeAt (*grp, 10.0, 12.0) == addedPunch.takeId);
    CHECK (activeCompTakeAt (*grp, 12.0, 16.0) == id3);
    REQUIRE (grp->alternateComps.size() >= 2);

    // 6. Compare old vs new comp by activating saved "Before punch" alternate and switching back.
    const auto beforePunchIt = std::find_if (grp->alternateComps.begin(), grp->alternateComps.end(),
                                             [] (const CompVersion& v) { return v.name == "Before punch"; });
    REQUIRE (beforePunchIt != grp->alternateComps.end());
    REQUIRE (activateAlternateComp (song, track, groupId, beforePunchIt->id));
    CHECK (activeCompTakeAt (*findTakeGroup (song, track, groupId), 10.0, 12.0) == id3);
}
