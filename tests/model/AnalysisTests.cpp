// Piano hand split and chord analysis (ADR-0025).
#include <ms/model/Analysis.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms::model;
using namespace ms::model::analysis;

namespace
{
    Note note (double start, double length, int key)
    {
        Note n;
        n.startBeat = start;
        n.lengthBeats = length;
        n.key = key;
        return n;
    }

    std::array<double, 12> pcs (std::initializer_list<int> keys)
    {
        std::array<double, 12> w {};
        for (const auto k : keys)
            w[static_cast<size_t> (k % 12)] += 1.0;
        return w;
    }
}

TEST_CASE ("Hands: a melody over a bass line", "[analysis][hands]")
{
    // Right hand melody around C5, left hand bass around C3: a fixed split would work too.
    std::vector<Note> notes;
    for (int i = 0; i < 8; ++i)
    {
        notes.push_back (note (i, 1, 72 + (i % 3) * 2));
        notes.push_back (note (i, 1, 48 - (i % 2) * 5));
    }
    const auto hands = splitHands (notes);
    REQUIRE (hands.size() == notes.size());
    for (size_t i = 0; i < notes.size(); ++i)
        CHECK (hands[i] == (notes[i].key >= 60));
}

TEST_CASE ("Hands: a right-hand line that dips below middle C stays in the right hand", "[analysis][hands]")
{
    // The melody walks down to A3 while the left hand holds a low fifth: a split at middle C
    // would give the A3 and B3 to the left hand, which is already busy two octaves down.
    std::vector<Note> notes { note (0, 4, 36), note (0, 4, 43) };
    const int melody[] { 64, 62, 60, 59, 57, 59, 60, 62 };
    for (int i = 0; i < 8; ++i)
        notes.push_back (note (i * 0.5, 0.5, melody[i]));
    const auto hands = splitHands (notes);
    CHECK_FALSE (hands[0]);
    CHECK_FALSE (hands[1]);
    for (size_t i = 2; i < notes.size(); ++i)
        CHECK (hands[i]);
}

TEST_CASE ("Hands: a left-hand part that climbs above middle C stays in the left hand", "[analysis][hands]")
{
    // An arpeggio in the left hand reaching E4 under a high right-hand chord.
    std::vector<Note> notes;
    const int arpeggio[] { 48, 55, 60, 64, 60, 55 };
    for (int i = 0; i < 6; ++i)
        notes.push_back (note (i * 0.5, 0.5, arpeggio[i]));
    for (const auto k : { 76, 79, 84 })
        notes.push_back (note (0, 3, k));
    const auto hands = splitHands (notes);
    for (size_t i = 0; i < 6; ++i)
        CHECK_FALSE (hands[i]);
    for (size_t i = 6; i < notes.size(); ++i)
        CHECK (hands[i]);
}

TEST_CASE ("Hands: no hand stretches beyond a major tenth or plays more than five notes", "[analysis][hands]")
{
    // A wide seven-note chord must be shared between the hands.
    std::vector<Note> notes;
    for (const auto k : { 36, 43, 48, 60, 64, 67, 72 })
        notes.push_back (note (0, 2, k));
    const auto hands = splitHands (notes);
    int left = 0, right = 0, leftHigh = 0, rightLow = 127;
    for (size_t i = 0; i < notes.size(); ++i)
    {
        if (hands[i]) { ++right; rightLow = std::min (rightLow, notes[i].key); }
        else          { ++left; leftHigh = std::max (leftHigh, notes[i].key); }
    }
    CHECK (left <= 5);
    CHECK (right <= 5);
    CHECK (leftHigh - 36 <= 16);
    CHECK (72 - rightLow <= 16);
    CHECK (leftHigh < rightLow);
    CHECK (splitHands ({}).empty());

    // An unplayable chord (five octaves) still gets a split, lowest notes to the left.
    std::vector<Note> wide;
    for (const auto k : { 24, 36, 48, 60, 72, 84 })
        wide.push_back (note (0, 1, k));
    const auto split = splitHands (wide);
    CHECK_FALSE (split.front());
    CHECK (split.back());
}

TEST_CASE ("Chords are recognised and named for the key", "[analysis][chords]")
{
    const notation::Key c {}, f { -1, false };
    CHECK (chordName (detectChord (pcs ({ 60, 64, 67 }), 0), c) == "C");
    CHECK (chordName (detectChord (pcs ({ 57, 60, 64 }), 9), c) == "Am");
    CHECK (chordName (detectChord (pcs ({ 55, 59, 62, 65 }), 7), c) == "G7");
    CHECK (chordName (detectChord (pcs ({ 60, 64, 67, 71 }), 0), c) == "Cmaj7");
    CHECK (chordName (detectChord (pcs ({ 62, 65, 69, 72 }), 2), c) == "Dm7");
    CHECK (chordName (detectChord (pcs ({ 59, 62, 65 }), 11), c) == "Bdim");
    CHECK (chordName (detectChord (pcs ({ 60, 65, 67 }), 0), c) == "Csus4");
    CHECK (chordName (detectChord (pcs ({ 58, 62, 65 }), 10), f) == "Bb");      // flats in F major
    CHECK (chordName (detectChord (pcs ({ 64, 67, 72 }), 4), c) == "C/E");     // first inversion
    // A passing note in the melody does not turn a triad into a sixth chord.
    std::array<double, 12> passing {};
    passing[7] = 4.25; passing[11] = 4.0; passing[2] = 4.5; passing[4] = 1.0; passing[0] = 0.5; passing[6] = 0.25;
    CHECK (chordName (detectChord (passing, 7), c) == "G");
    CHECK_FALSE (detectChord ({}, -1).valid());
    CHECK_FALSE (detectChord (pcs ({ 60 }), 0).valid());                       // one note is not a chord
}

TEST_CASE ("A progression is read bar by bar", "[analysis][chords]")
{
    std::vector<Note> notes;
    const int bars[][3] { { 60, 64, 67 }, { 57, 60, 64 }, { 53, 57, 60 }, { 55, 59, 62 } };   // C Am F G
    for (int b = 0; b < 4; ++b)
        for (const auto k : bars[b])
            notes.push_back (note (b * 4.0, 4.0, k));
    const auto chords = chordsOver (notes, 16.0, 4.0);
    REQUIRE (chords.size() == 4);
    CHECK (chordName (chords[0], {}) == "C");
    CHECK (chordName (chords[1], {}) == "Am");
    CHECK (chordName (chords[2], {}) == "F");
    CHECK (chordName (chords[3], {}) == "G");
    CHECK (noteName (61, {}) == "C#4");
    CHECK (noteName (61, { -3, false }) == "Db4");
}

TEST_CASE ("A piano part splits into two instruments", "[analysis][hands]")
{
    Project p;
    const auto piano = p.addInstrument ("Piano", InstrumentKind::soundfont);
    const auto pat = p.addPattern ("Verse");
    auto* pattern = p.findPattern (pat);
    pattern->notes[piano] = { note (0, 1, 72), note (0, 4, 48), note (1, 1, 74), note (2, 1, 76) };
    pattern->controls[piano][64] = { { 0.0, 1.0f } };

    const auto left = splitIntoHands (p, piano);
    REQUIRE (left != invalidId);
    const auto* lh = p.findInstrument (left);
    REQUIRE (lh != nullptr);
    CHECK (lh->name == "Piano left hand");
    CHECK (lh->kind == InstrumentKind::soundfont);
    CHECK (pattern->notes[piano].size() == 3);
    REQUIRE (pattern->notes[left].size() == 1);
    CHECK (pattern->notes[left][0].key == 48);
    CHECK (pattern->controls[left].count (64) == 1);

    // Nothing left to split: no change.
    const auto count = p.instruments.size();
    CHECK (splitIntoHands (p, piano) == invalidId);
    CHECK (p.instruments.size() == count);
    const auto kick = p.addInstrument ("Kick", InstrumentKind::kick);
    CHECK (splitIntoHands (p, kick) == invalidId);
}
