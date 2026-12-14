#include <ms/model/Fretboard.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>

using namespace ms::model;
namespace fb = ms::model::fretboard;

TEST_CASE ("Built-in tunings, capo transposition, and note/degree spelling (ADR-0130)", "[fretboard]")
{
    const auto& all = fb::builtInTunings();
    REQUIRE (all.size() == 10);

    const auto& std6 = fb::tuningById ("standard");
    CHECK (std6.stringCount() == 6);
    CHECK (fb::midiAt (std6, 0, 0) == 40);   // E2
    CHECK (fb::midiAt (std6, 5, 0) == 64);   // E4
    CHECK (fb::midiAt (std6, 0, 12) == 52);  // E3
    CHECK (fb::midiAt (std6, 0, 0, 2) == 42); // Capo 2 -> F#2
    CHECK (fb::midiAt (std6, -1, 0) == -1);
    CHECK (fb::midiAt (std6, 6, 0) == -1);

    const auto& dropD = fb::tuningById ("drop-d");
    CHECK (fb::midiAt (dropD, 0, 0) == 38);  // D2
    CHECK (fb::midiAt (dropD, 1, 0) == 45);  // A2

    const auto& uke = fb::tuningById ("ukulele");
    CHECK (uke.stringCount() == 4);
    CHECK (fb::midiAt (uke, 0, 0) == 67);    // Re-entrant G4

    const auto& bass5 = fb::tuningById ("bass-5");
    CHECK (bass5.isBass);
    CHECK (bass5.stringCount() == 5);
    CHECK (fb::midiAt (bass5, 0, 0) == 23);  // B0

    // Unknown id falls back cleanly to Standard 6-string.
    CHECK (fb::tuningById ("unknown-tuning").id == "standard");

    // Spelling respects flat vs sharp song keys.
    const scale::SongKey fMajor { 5, scale::Mode::major };
    const scale::SongKey dMajor { 2, scale::Mode::major };
    CHECK (fb::noteName (40) == "E2");
    CHECK (fb::noteName (58, fMajor) == "Bb3");
    CHECK (fb::noteName (66, dMajor) == "F#4");
    CHECK (fb::degreeLabel (62, dMajor) == "R");
    CHECK (fb::degreeLabel (66, dMajor) == "3");
    CHECK (fb::degreeLabel (69, dMajor) == "5");
    CHECK (fb::degreeLabel (63, dMajor).empty());   // D# not in D major
}

TEST_CASE ("Fretboard position lookup and simultaneous note string assignment (ADR-0130)", "[fretboard]")
{
    const auto& std6 = fb::tuningById ("standard");

    // E4 (MIDI 64) appears on open string 5, fret 5 string 4, fret 9 string 3, fret 14 string 2, fret 19 string 1, fret 24 string 0.
    const auto positions = fb::findPositions (std6, 64, 0, 24);
    CHECK (positions.size() == 6);

    const auto nearOpen = fb::bestPosition (std6, 64, 0, 2);
    REQUIRE (nearOpen.has_value());
    CHECK (nearOpen->string == 5);
    CHECK (nearOpen->fret == 0);

    const auto nearNine = fb::bestPosition (std6, 64, 0, 9);
    REQUIRE (nearNine.has_value());
    CHECK (nearNine->string == 3);
    CHECK (nearNine->fret == 9);

    // Assigning a C major triad (C3, E3, G3, C4, E4) places all 5 notes on 5 distinct strings.
    const auto assigned = fb::assignPositions (std6, { 48, 52, 55, 60, 64 }, 0, 2);
    REQUIRE (assigned.size() == 5);
    std::set<int> usedStrings;
    for (const auto& p : assigned)
    {
        CHECK (fb::midiAt (std6, p.string, p.fret) == p.midi);
        usedStrings.insert (p.string);
    }
    CHECK (usedStrings.size() == 5);
}

TEST_CASE ("Playable chord voicing generator produces ergonomic open and barre shapes (ADR-0130)", "[fretboard][harmony]")
{
    const auto& std6 = fb::tuningById ("standard");

    // C major triad (C=0, E=4, G=7) in Standard tuning
    const auto cMajor = fb::chordVoicings (std6, { 0, 4, 7 }, 0, 0, 0, 15, 6);
    REQUIRE (cMajor.size() >= 3);
    CHECK (cMajor.front().baseFret == 0);   // Open position ranked first

    // Every generated voicing must obey <= 4-fret span, contain C/E/G, and put C in the bass.
    for (const auto& v : cMajor)
    {
        REQUIRE (static_cast<int> (v.frets.size()) == 6);
        int minF = 100, maxF = 0;
        for (int f : v.frets)
            if (f > 0)
            {
                minF = std::min (minF, f);
                maxF = std::max (maxF, f);
            }
        if (maxF > 0)
            CHECK (maxF - minF <= 3);

        const auto notes = v.midiNotes (std6);
        REQUIRE (notes.size() >= 3);
        CHECK ((notes.front() % 12) == 0);   // Root C in bass
        std::set<int> pcs;
        for (int k : notes)
            pcs.insert (k % 12);
        CHECK (pcs == std::set<int> { 0, 4, 7 });
    }

    // Capo 2 + D major (D=2, F#=6, A=9) should find an open C-shape (capo 2 -> D major)
    const auto dCapo2 = fb::chordVoicings (std6, { 2, 6, 9 }, 2, 2, 2, 15, 4);
    REQUIRE_FALSE (dCapo2.empty());
    CHECK (dCapo2.front().baseFret == 0);
    for (int k : dCapo2.front().midiNotes (std6, 2))
        CHECK (((k % 12) == 2 || (k % 12) == 6 || (k % 12) == 9));

    // Ukulele C major (0003) works on 4-string re-entrant tuning
    const auto& uke = fb::tuningById ("ukulele");
    const auto ukeC = fb::chordVoicings (uke, { 0, 4, 7 }, 0, 0, 0, 12, 4);
    REQUIRE_FALSE (ukeC.empty());
    CHECK (ukeC.front().baseFret == 0);

    // Convenience overload with ChordSymbol (V7 in C major = G7)
    ChordSymbol g7;
    g7.degree = 4;
    g7.notes = 4;
    const scale::SongKey cKey { 0, scale::Mode::major };
    const auto g7Voicings = fb::chordVoicings (std6, g7, cKey);
    REQUIRE_FALSE (g7Voicings.empty());
    std::set<int> g7Pcs;
    for (int k : g7Voicings.front().midiNotes (std6))
        g7Pcs.insert (k % 12);
    CHECK (g7Pcs.count (7) == 1);    // G
    CHECK (g7Pcs.count (11) == 1);   // B
    CHECK (g7Pcs.count (5) == 1);    // F
}

TEST_CASE ("Guitar strum generator staggers notes in downstroke and upstroke order (ADR-0130)", "[fretboard]")
{
    const auto& std6 = fb::tuningById ("standard");
    fb::Voicing openC;
    openC.frets = { -1, 3, 2, 0, 1, 0 };   // x32010 -> C3(48), E3(52), G3(55), C4(60), E4(64)
    openC.label = "Open";

    const auto down = fb::strumNotes (std6, openC, 4.0, 2.0, 25.0, 120.0, true, 0.8f);
    REQUIRE (down.size() == 5);
    CHECK (down.front().key == 48);
    CHECK (down.back().key == 64);
    CHECK (down.front().startBeat == Catch::Approx (4.0));
    // At 120 BPM, 25 ms = 0.05 beats per string.
    CHECK (down[1].startBeat == Catch::Approx (4.05));
    CHECK (down[4].startBeat == Catch::Approx (4.20));
    CHECK (down[4].startBeat + down[4].lengthBeats == Catch::Approx (6.0));

    const auto up = fb::strumNotes (std6, openC, 4.0, 2.0, 25.0, 120.0, false, 0.8f);
    REQUIRE (up.size() == 5);
    CHECK (up.front().key == 64);
    CHECK (up.back().key == 48);
    CHECK (up[1].startBeat > up[0].startBeat);

    const auto block = fb::strumNotes (std6, openC, 0.0, 1.0, 0.0, 120.0, true, 0.8f);
    REQUIRE (block.size() == 5);
    for (const auto& n : block)
    {
        CHECK (n.startBeat == Catch::Approx (0.0));
        CHECK (n.lengthBeats == Catch::Approx (1.0));
    }
}
