#include <ms/model/MidiMerge.h>

#include <ms/model/Controls.h>
#include <ms/model/GeneralMidi.h>
#include <ms/model/Groove.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace ms::model;
using Catch::Matchers::WithinAbs;

namespace
{
    Note makeNote (double start, double len, int key, float vel = 0.8f)
    {
        Note n;
        n.startBeat = start;
        n.lengthBeats = len;
        n.key = key;
        n.velocity = vel;
        return n;
    }
}

TEST_CASE ("D01 MIDI Merge: trimmed offset repeats, gap and trailing rest match exact playback math", "[midi][merge][d01]")
{
    Project song;
    const auto inst = song.addInstrument ("Keys", InstrumentKind::synth);
    const auto pat1 = song.addPattern ("Loop4");
    song.findPattern (pat1)->lengthSteps = 16;   // 4 beats
    (void) song.addNote (pat1, inst, makeNote (0.0, 0.5, 60, 0.9f));
    (void) song.addNote (pat1, inst, makeNote (1.0, 0.5, 64, 0.9f));
    (void) song.addNote (pat1, inst, makeNote (3.0, 0.5, 67, 0.9f));

    const auto pat2 = song.addPattern ("Tail2");
    song.findPattern (pat2)->lengthSteps = 8;    // 2 beats
    (void) song.addNote (pat2, inst, makeNote (0.0, 0.5, 72, 0.85f));

    const auto tr1 = song.addTrack ("Track 1", TrackKind::midi);
    const auto tr2 = song.addTrack ("Track 2", TrackKind::midi);
    const auto c1 = song.addPatternClip (tr1, pat1, 8.0);
    song.findClip (c1)->patternOffsetBeats = 1.0;
    song.findClip (c1)->lengthBeats = 7.0;       // [8, 15) -> plays at 8, 10, 11, 12, 14; beat 15 excluded
    const auto c2 = song.addPatternClip (tr2, pat2, 18.0);
    song.findClip (c2)->lengthBeats = 2.0;       // [18, 20) -> plays at 18

    ClipMergeRequest req;
    req.clipIds = { c1, c2 };
    req.outputMode = MidiOutputMode::oneClipKeepInstruments;
    const auto plan = planClipMerge (song, req);
    REQUIRE (plan.valid);
    CHECK_THAT (plan.originBeat, WithinAbs (8.0, 1e-9));
    CHECK_THAT (plan.endBeat, WithinAbs (20.0, 1e-9));
    CHECK_THAT (plan.lengthBeats, WithinAbs (12.0, 1e-9));
    CHECK (plan.totalNotes == 6);

    const auto res = applyClipMerge (song, plan, req);
    REQUIRE (res.ok);
    REQUIRE (res.clipIds.size() == 1);
    REQUIRE (res.patternIds.size() == 1);

    const auto* mergedClip = song.findClip (res.clipIds.front());
    REQUIRE (mergedClip != nullptr);
    CHECK_THAT (mergedClip->startBeat, WithinAbs (8.0, 1e-9));
    CHECK_THAT (mergedClip->lengthBeats, WithinAbs (12.0, 1e-9));

    const auto* mergedPat = song.findPattern (res.patternIds.front());
    REQUIRE (mergedPat != nullptr);
    CHECK (mergedPat->lengthSteps == 48);
    const auto& notes = mergedPat->notes.at (inst);
    REQUIRE (notes.size() == 6);

    const std::vector<double> expected { 0.0, 2.0, 3.0, 4.0, 6.0, 10.0 };
    for (size_t i = 0; i < expected.size(); ++i)
        CHECK_THAT (notes[i].startBeat, WithinAbs (expected[i], 1e-9));

    // Only contributing clips muted; source patterns untouched.
    CHECK (song.findClip (c1)->muted);
    CHECK (song.findClip (c2)->muted);
    CHECK (song.findPattern (pat1)->notes.at (inst).size() == 3);
    CHECK (song.findPattern (pat2)->notes.at (inst).size() == 1);
}

TEST_CASE ("D02 MIDI Merge: trimmed sustain carry, clipped ends, swung steps, expression and untouched sibling clip", "[midi][merge][d02]")
{
    Project song;
    song.swing = 0.5f;   // non-zero global swing
    const auto keys = song.addInstrument ("Keys", InstrumentKind::synth);
    const auto hat = song.addInstrument ("Hat", InstrumentKind::hat);
    song.findInstrument (hat)->swingMix = 1.0f;

    const auto patA = song.addPattern ("KeysPat");
    song.findPattern (patA)->lengthSteps = 16;   // 4 beats
    // Sustain down at beat 0.5, released at beat 3.0; clip starts at offset 1.0 -> must carry CC64=1.0 at local 0!
    song.findPattern (patA)->controls[keys][64] = { { 0.5, 1.0f }, { 3.0, 0.0f } };
    // Pre-trim note at beat 0.5 (duration 2.0) must NOT fabricate an onset at trim boundary beat 1.0!
    (void) song.addNote (patA, keys, makeNote (0.5, 2.0, 60, 0.8f));
    // Note at beat 2.5 with duration 3.0 gets clipped at clip end (beat 3.5 local -> length 1.0) + keeps expression
    auto expr = makeNote (2.5, 3.0, 64, 0.75f);
    expr.release = 0.9f;
    expr.pan = 0.25f;
    expr.finePitch = 0.6f;
    expr.slide = true;
    expr.porta = true;
    expr.group = 3;
    expr.articulation = "staccato";
    (void) song.addNote (patA, keys, expr);
    // Muted note inside source pattern must be excluded & counted
    auto mutedNote = makeNote (1.5, 0.5, 67, 0.7f);
    mutedNote.muted = true;
    (void) song.addNote (patA, keys, mutedNote);

    const auto patB = song.addPattern ("StepPat");
    song.findPattern (patB)->lengthSteps = 8;    // 2 beats
    song.findPattern (patB)->steps[hat].assign (8, 0);
    song.findPattern (patB)->steps[hat][0] = 100;
    song.findPattern (patB)->steps[hat][1] = 110;   // odd step: receives swing delay once!

    const auto tr1 = song.addTrack ("KeysTrack", TrackKind::midi);
    const auto tr2 = song.addTrack ("HatTrack", TrackKind::midi);
    const auto c1 = song.addPatternClip (tr1, patA, 4.0);
    song.findClip (c1)->patternOffsetBeats = 1.0;
    song.findClip (c1)->lengthBeats = 2.5;   // covers local [1.0, 3.5) -> absolute [4.0, 6.5)
    // Unselected sibling occurrence of patA must remain completely untouched
    const auto sibling = song.addPatternClip (tr1, patA, 12.0);
    const auto c2 = song.addPatternClip (tr2, patB, 4.0);
    song.findClip (c2)->lengthBeats = 2.0;   // absolute [4.0, 6.0)

    ClipMergeRequest req;
    req.clipIds = { c1, c2 };
    req.outputMode = MidiOutputMode::oneClipKeepInstruments;
    const auto plan = planClipMerge (song, req);
    REQUIRE (plan.valid);
    CHECK (plan.excludedMutedNotes == 1);
    CHECK (plan.convertedStepCount == 2);

    const auto res = applyClipMerge (song, plan, req);
    REQUIRE (res.ok);
    const auto* mp = song.findPattern (res.patternIds.front());
    REQUIRE (mp != nullptr);

    // Keys: only the note at 2.5 (local 1.5 in merged clip, clipped to 1.0 beat) survives; pre-trim note at 0.5 omitted.
    REQUIRE (mp->notes.at (keys).size() == 1);
    const auto& outNote = mp->notes.at (keys)[0];
    CHECK_THAT (outNote.startBeat, WithinAbs (1.5, 1e-9));
    CHECK_THAT (outNote.lengthBeats, WithinAbs (1.0, 1e-9));
    CHECK_THAT (outNote.release, WithinAbs (0.9, 1e-5));
    CHECK_THAT (outNote.pan, WithinAbs (0.25, 1e-5));
    CHECK (outNote.slide);
    CHECK (outNote.porta);
    CHECK (outNote.group == 3);
    CHECK (outNote.articulation == "staccato");

    // Carried CC64 at local 0.0 == 1.0f, then released at local 2.0 == 0.0f
    const auto& cc64 = mp->controls.at (keys).at (64);
    REQUIRE (cc64.size() == 2);
    CHECK_THAT (cc64[0].beat, WithinAbs (0.0, 1e-9));
    CHECK_THAT (cc64[0].value, WithinAbs (1.0, 1e-5));
    CHECK_THAT (cc64[1].beat, WithinAbs (2.0, 1e-9));
    CHECK_THAT (cc64[1].value, WithinAbs (0.0, 1e-5));

    // Hat steps converted to notes with source swing applied ONCE (no rack steps remaining -> no double swing)
    CHECK (mp->steps.count (hat) == 0);
    REQUIRE (mp->notes.at (hat).size() == 2);
    const double expectedDelay = groove::stepDelayBeats (1, song.swing, 1.0f);
    CHECK_THAT (mp->notes.at (hat)[0].startBeat, WithinAbs (0.0, 1e-9));
    CHECK_THAT (mp->notes.at (hat)[1].startBeat, WithinAbs (0.25 + expectedDelay, 1e-9));

    // Sibling occurrence completely untouched
    CHECK_FALSE (song.findClip (sibling)->muted);
    CHECK (song.findClip (sibling)->patternId == patA);
}

TEST_CASE ("C03 MIDI Merge: source safety rejects invalid selections and preserves excluded-drum originals", "[midi][merge][c03]")
{
    Project song;
    const auto keys = song.addInstrument ("Keys", InstrumentKind::synth);
    const auto kit = song.addInstrument ("Drum Kit", InstrumentKind::soundfont);
    song.findInstrument (kit)->bank = gm::drumBank;

    const auto p1 = song.addPattern ("P1");
    (void) song.addNote (p1, keys, makeNote (0.0, 1.0, 60));
    const auto p2 = song.addPattern ("P2");
    (void) song.addNote (p2, kit, makeNote (0.0, 0.5, 36));

    const auto tr1 = song.addTrack ("MIDI 1", TrackKind::midi);
    const auto tr2 = song.addTrack ("Drums", TrackKind::midi);
    const auto trAudio = song.addTrack ("Audio 1", TrackKind::audio);
    const auto trFrozen = song.addTrack ("Frozen MIDI", TrackKind::midi);
    song.findTrack (trFrozen)->frozen = true;

    const auto c1 = song.addPatternClip (tr1, p1, 0.0);
    const auto c2 = song.addPatternClip (tr2, p2, 0.0);
    const auto cAudio = song.addAudioClip (trAudio, "vox.wav", 0.0, 4.0);
    const auto cFrozen = song.addPatternClip (trFrozen, p1, 0.0);

    // 1. Single clip rejected
    {
        ClipMergeRequest req;
        req.clipIds = { c1 };
        const auto plan = planClipMerge (song, req);
        CHECK_FALSE (plan.valid);
        CHECK_FALSE (plan.blockers.empty());
    }
    // 2. Mixed audio rejected
    {
        ClipMergeRequest req;
        req.clipIds = { c1, cAudio };
        const auto plan = planClipMerge (song, req);
        CHECK_FALSE (plan.valid);
    }
    // 3. Frozen track rejected
    {
        ClipMergeRequest req;
        req.clipIds = { c1, cFrozen };
        const auto plan = planClipMerge (song, req);
        CHECK_FALSE (plan.valid);
    }
    // 4. Partial clip group rejected
    {
        const auto c3 = song.addPatternClip (tr1, p1, 8.0);
        const auto gid = song.newId();
        song.findClip (c1)->group = gid;
        song.findClip (c3)->group = gid;
        ClipMergeRequest req;
        req.clipIds = { c1, c2 };   // c3 is grouped with c1 but missing
        const auto plan = planClipMerge (song, req);
        CHECK_FALSE (plan.valid);
        song.findClip (c1)->group = invalidId;
        song.findClip (c3)->group = invalidId;
    }
    // 5. Muted clip excluded leaving < 2 contributors -> blocked
    {
        song.findClip (c2)->muted = true;
        ClipMergeRequest req;
        req.clipIds = { c1, c2 };
        const auto plan = planClipMerge (song, req);
        CHECK_FALSE (plan.valid);
        CHECK (plan.excludedMutedClipIds.size() == 1);
        song.findClip (c2)->muted = false;
    }
    // 6. One-instrument pitched target with drums excluded leaves drum clip unmuted so playable material isn't silently silenced
    {
        ClipMergeRequest req;
        req.clipIds = { c1, c2 };
        req.outputMode = MidiOutputMode::oneClipOneInstrument;
        req.targetInstrumentId = keys;
        req.includeDrumsInPitched = false;
        req.sourcePolicy = SourceClipPolicy::muteContributors;
        const auto plan = planClipMerge (song, req);
        REQUIRE (plan.valid);
        CHECK (plan.excludedDrumNotes == 1);
        CHECK (plan.unmutedDueToExclusionsClipIds == std::vector<Id> { c2 });

        const auto res = applyClipMerge (song, plan, req);
        REQUIRE (res.ok);
        CHECK (song.findClip (c1)->muted);
        CHECK_FALSE (song.findClip (c2)->muted);
    }
}

TEST_CASE ("G01 MIDI Merge: exact 4096-step fit, overflow rejection and sequential split with boundary control carry", "[midi][merge][g01]")
{
    Project song;
    const auto inst = song.addInstrument ("Keys", InstrumentKind::synth);
    const auto pStart = song.addPattern ("Start");
    song.findPattern (pStart)->lengthSteps = 16;
    (void) song.addNote (pStart, inst, makeNote (0.0, 1.0, 60));
    song.findPattern (pStart)->controls[inst][64] = { { 0.0, 1.0f } };

    const auto pEnd = song.addPattern ("End");
    song.findPattern (pEnd)->lengthSteps = 4;   // 1 beat
    (void) song.addNote (pEnd, inst, makeNote (0.0, 1.0, 62));

    const auto tr = song.addTrack ("MIDI 1", TrackKind::midi);
    const auto cStart = song.addPatternClip (tr, pStart, 0.0);
    const auto cExact = song.addPatternClip (tr, pEnd, 1023.0);   // ends at 1024.0 -> exact fit!
    const auto cOver  = song.addPatternClip (tr, pEnd, 1024.0);   // ends at 1025.0 -> 1 beat over!

    // Exact 1024-beat fit succeeds as 1 clip
    {
        ClipMergeRequest req;
        req.clipIds = { cStart, cExact };
        const auto plan = planClipMerge (song, req);
        REQUIRE (plan.valid);
        CHECK_FALSE (plan.exceedsPatternLimit);
        CHECK (plan.chunkCount == 1);
        CHECK (plan.requiredSteps == maxPatternSteps);
    }

    // 1025 beats rejected by default
    {
        ClipMergeRequest req;
        req.clipIds = { cStart, cOver };
        req.overflowPolicy = OverflowPolicy::reject;
        const auto plan = planClipMerge (song, req);
        CHECK_FALSE (plan.valid);
        CHECK (plan.exceedsPatternLimit);
    }

    // Explicit splitSequential creates 2 sequential clips and carries sustain CC 64 across boundary
    {
        ClipMergeRequest req;
        req.clipIds = { cStart, cOver };
        req.overflowPolicy = OverflowPolicy::splitSequential;
        const auto plan = planClipMerge (song, req);
        REQUIRE (plan.valid);
        CHECK (plan.chunkCount == 2);
        const auto res = applyClipMerge (song, plan, req);
        REQUIRE (res.ok);
        REQUIRE (res.clipIds.size() == 2);
        const auto* clip2 = song.findClip (res.clipIds[1]);
        REQUIRE (clip2 != nullptr);
        CHECK_THAT (clip2->startBeat, WithinAbs (1024.0, 1e-9));
        const auto* pat2 = song.findPattern (res.patternIds[1]);
        REQUIRE (pat2 != nullptr);
        REQUIRE (pat2->notes.at (inst).size() == 1);
        CHECK (pat2->notes.at (inst)[0].key == 62);
        CHECK_THAT (pat2->notes.at (inst)[0].startBeat, WithinAbs (0.0, 1e-9));
        REQUIRE (pat2->controls.at (inst).at (64).size() == 1);
        CHECK_THAT (pat2->controls.at (inst).at (64)[0].value, WithinAbs (1.0, 1e-5));
    }
}

TEST_CASE ("Shared pattern reference counting across alternate arrangements and clonePatternForClip", "[midi][merge][shared]")
{
    Project song;
    const auto inst = song.addInstrument ("Keys", InstrumentKind::synth);
    const auto pat = song.addPattern ("Shared");
    (void) song.addNote (pat, inst, makeNote (0.0, 1.0, 60));

    const auto tr = song.addTrack ("MIDI 1", TrackKind::midi);
    const auto c1 = song.addPatternClip (tr, pat, 0.0);
    song.findClip (c1)->patternOffsetBeats = 0.5;
    const auto c2 = song.addPatternClip (tr, pat, 8.0);

    // Add a second arrangement referencing the same pattern
    Arrangement alt;
    alt.name = "Alt";
    Track altTrack;
    altTrack.id = song.newId();
    altTrack.name = "Alt MIDI";
    Clip altClip;
    altClip.id = song.newId();
    altClip.kind = ClipKind::pattern;
    altClip.patternId = pat;
    altClip.startBeat = 0.0;
    altClip.lengthBeats = 4.0;
    altTrack.clips.push_back (altClip);
    alt.tracks.push_back (altTrack);
    song.otherArrangements.push_back (alt);

    CHECK (countPatternReferences (song, pat) == 3);

    const auto clonedPat = clonePatternForClip (song, c1);
    REQUIRE (clonedPat != invalidId);
    CHECK (clonedPat != pat);
    CHECK (song.findClip (c1)->patternId == clonedPat);
    CHECK_THAT (song.findClip (c1)->patternOffsetBeats, WithinAbs (0.5, 1e-9));
    CHECK (song.findClip (c2)->patternId == pat);
    CHECK (countPatternReferences (song, pat) == 2);
    CHECK (countPatternReferences (song, clonedPat) == 1);
    CHECK (song.findPattern (clonedPat)->notes.at (inst)[0].id != song.findPattern (pat)->notes.at (inst)[0].id);
}
