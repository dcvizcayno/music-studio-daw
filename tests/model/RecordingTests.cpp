#include <ms/model/Recording.h>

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
