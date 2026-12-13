#include <ms/model/Patterns.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms::model;

TEST_CASE ("A pattern is empty until a step, note or controller is in it", "[patterns]")
{
    Project p;
    const auto inst = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto pat = p.addPattern ("A");
    CHECK (patterns::isEmpty (*p.findPattern (pat)));
    p.findPattern (pat)->steps[inst] = std::vector<std::uint8_t> (16, 0);
    CHECK (patterns::isEmpty (*p.findPattern (pat)));   // a lane of off steps is still empty
    p.toggleStep (pat, inst, 2);
    CHECK_FALSE (patterns::isEmpty (*p.findPattern (pat)));

    const auto b = p.addPattern ("B");
    p.findPattern (b)->controls[inst][1] = { { 0.0, 0.5f } };
    CHECK_FALSE (patterns::isEmpty (*p.findPattern (b)));
}

TEST_CASE ("Numpad + and - step through the pattern list and stop at the ends", "[patterns]")
{
    Project p;
    p.patterns.clear();
    const auto a = p.addPattern ("A");
    const auto b = p.addPattern ("B");
    CHECK (patterns::neighbour (p, a, 1) == b);
    CHECK (patterns::neighbour (p, b, -1) == a);
    CHECK (patterns::neighbour (p, b, 1) == invalidId);
    CHECK (patterns::neighbour (p, a, -1) == invalidId);
}

TEST_CASE ("F4 finds the next empty pattern, or adds one", "[patterns]")
{
    Project p;
    p.patterns.clear();
    const auto inst = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto a = p.addPattern ("Pattern 1");
    p.toggleStep (a, inst, 0);
    const auto b = p.addPattern ("Pattern 2");   // empty

    CHECK (patterns::nextEmpty (p, a) == b);
    // From the last pattern there is none after it: a new one, with a free name.
    const auto c = patterns::nextEmpty (p, b);
    REQUIRE (p.patterns.size() == 3);
    CHECK (c == p.patterns.back().id);
    CHECK (p.patterns.back().name == "Pattern 3");

    p.patterns.back().name = "Pattern 4";
    p.toggleStep (c, inst, 0);
    const auto d = patterns::nextEmpty (p, c);
    CHECK (p.findPattern (d)->name == "Pattern 5");   // "Pattern 4" is taken
}

TEST_CASE ("Pattern mode plays only the selected pattern, looped from the start", "[patterns]")
{
    auto song = Project::createDemo();
    REQUIRE (song.patterns.size() >= 2);
    song.addMarker (4.0, "Verse");
    song.setTempoPoint (8.0, 140.0);
    const auto chosen = song.patterns[1].id;
    const auto length = song.patterns[1].lengthBeats();

    const auto only = patterns::playOnly (song, chosen);
    REQUIRE (only.tracks.size() == 1);
    REQUIRE (only.tracks[0].clips.size() == 1);
    CHECK (only.tracks[0].clips[0].patternId == chosen);
    CHECK (only.tracks[0].clips[0].startBeat == 0.0);
    CHECK (only.tracks[0].clips[0].lengthBeats == length);
    CHECK (only.loopEnabled);
    CHECK (only.loopStartBeat == 0.0);
    CHECK (only.loopEndBeat == length);
    CHECK (only.automation.empty());
    CHECK (only.tempoPoints.empty());
    // Instruments and mixer stay as they are, so the pattern sounds as in the song.
    CHECK (only.instruments.size() == song.instruments.size());
    CHECK (only.mixer.size() == song.mixer.size());
    // The song itself is untouched.
    CHECK (song.tracks.size() > 1);

    CHECK (patterns::playOnly (song, invalidId).tracks.empty());
}

TEST_CASE ("A rack click finds the track that plays the pattern (ADR-0087)", "[patterns]")
{
    Project p;
    p.tracks.clear();
    const auto pat = p.addPattern ("Verse drums");
    const auto other = p.addPattern ("Unused");
    const auto a = p.addTrack ("Keys", TrackKind::midi);
    const auto b = p.addTrack ("Drums", TrackKind::midi);
    const auto c = p.addTrack ("Drums 2", TrackKind::midi);
    p.addPatternClip (b, pat, 0.0);
    p.addPatternClip (c, pat, 16.0);

    CHECK (patterns::trackPlaying (p, pat) == b);             // first in song order
    CHECK (patterns::trackPlaying (p, pat, c) == c);          // the selected track when it plays it
    CHECK (patterns::trackPlaying (p, pat, a) == b);          // a track that doesn't play it is skipped
    CHECK (patterns::trackPlaying (p, other) == invalidId);   // nothing plays it
    CHECK (patterns::trackPlaying (p, invalidId) == invalidId);
}

TEST_CASE ("The piano roll opens on an instrument that has notes in the pattern (ADR-0087)", "[patterns]")
{
    Project p;
    const auto kick = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto bass = p.addInstrument ("Bass", InstrumentKind::synth);
    const auto lead = p.addInstrument ("Lead", InstrumentKind::synth);
    const auto pat = p.addPattern ("A");
    p.toggleStep (pat, kick, 0);
    CHECK (patterns::instrumentWithNotes (p, pat) == invalidId);   // steps only
    p.findPattern (pat)->notes[lead].push_back ({});
    p.findPattern (pat)->notes[bass].push_back ({});
    CHECK (patterns::instrumentWithNotes (p, pat) == bass);         // rack order
    CHECK (patterns::instrumentWithNotes (p, pat, lead) == lead);   // the selected one first
    CHECK (patterns::instrumentWithNotes (p, pat, kick) == bass);   // kick has no notes
}
