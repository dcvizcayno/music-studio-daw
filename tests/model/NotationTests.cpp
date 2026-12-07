// Sheet music layout (ADR-0024): keys, spelling, staff positions, note values, ties,
// rests and accidentals.
#include <ms/model/Notation.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms::model;
using namespace ms::model::notation;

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

    std::vector<Note> scale (const std::vector<int>& keys)
    {
        std::vector<Note> out;
        for (size_t i = 0; i < keys.size(); ++i)
            out.push_back (note (static_cast<double> (i), 1.0, keys[i]));
        return out;
    }
}

TEST_CASE ("Keys are detected from the notes", "[notation]")
{
    CHECK (detectKey ({}) == Key { 0, false });
    CHECK (detectKey (scale ({ 60, 62, 64, 65, 67, 69, 71, 72, 67, 64, 60 })) == Key { 0, false });   // C major
    CHECK (detectKey (scale ({ 67, 69, 71, 72, 74, 76, 78, 79, 74, 71, 67 })) == Key { 1, false });   // G major
    CHECK (detectKey (scale ({ 65, 67, 69, 70, 72, 74, 76, 77, 72, 69, 65 })) == Key { -1, false });  // F major
    CHECK (detectKey (scale ({ 57, 59, 60, 62, 64, 65, 68, 69, 64, 60, 57 })) == Key { 0, true });    // A harmonic minor

    CHECK (keyName ({ 0, false }) == "C major");
    CHECK (keyName ({ -2, false }) == "B flat major");
    CHECK (keyName ({ 1, true }) == "E minor");
    CHECK (keyName ({ 6, true }) == "D sharp minor");
}

TEST_CASE ("Pitches are spelled for the key", "[notation]")
{
    auto p = spell (61, { 0, false });   // C major: sharps
    CHECK (p.letter == 0);
    CHECK (p.accidental == 1);
    CHECK (p.octave == 4);

    p = spell (61, { -3, false });       // E flat major: D flat
    CHECK (p.letter == 1);
    CHECK (p.accidental == -1);

    p = spell (77, { 6, false });        // F sharp major: E sharp, not F
    CHECK (p.letter == 2);
    CHECK (p.accidental == 1);
    CHECK (p.octave == 5);

    p = spell (60, { 7, false });        // C sharp major: B sharp in the octave below
    CHECK (p.letter == 6);
    CHECK (p.accidental == 1);
    CHECK (p.octave == 3);

    p = spell (61, { -1, true });        // D minor: the leading note is C sharp
    CHECK (p.letter == 0);
    CHECK (p.accidental == 1);

    CHECK (signatureAccidental ({ 2, false }, 3) == 1);    // D major: F sharp
    CHECK (signatureAccidental ({ 2, false }, 4) == 0);
    CHECK (signatureAccidental ({ -2, false }, 6) == -1);  // B flat major: B flat
    CHECK (signatureAccidental ({ -2, false }, 2) == -1);  // and E flat
    CHECK (signatureAccidental ({ -2, false }, 0) == 0);
}

TEST_CASE ("Staff positions put middle C on a ledger line between the staves", "[notation]")
{
    const Key c {};
    CHECK (staffPosition (spell (64, c), Staff::treble) == 0);   // E4: bottom line
    CHECK (staffPosition (spell (77, c), Staff::treble) == 8);   // F5: top line
    CHECK (staffPosition (spell (60, c), Staff::treble) == -2);  // C4: first ledger line below
    CHECK (staffPosition (spell (43, c), Staff::bass) == 0);     // G2: bottom line
    CHECK (staffPosition (spell (57, c), Staff::bass) == 8);     // A3: top line
    CHECK (staffPosition (spell (60, c), Staff::bass) == 10);    // C4: first ledger line above
}

TEST_CASE ("Notes become written values, split at beats and bars with ties", "[notation]")
{
    Options o;
    o.autoKey = false;

    SECTION ("Quarters, a half and a whole fill two bars")
    {
        const auto s = layout ({ note (0, 1, 72), note (1, 1, 74), note (2, 2, 76), note (4, 4, 77) }, 4, 4, 8.0, o);
        REQUIRE (s.bars == 2);
        const auto& t = s.staves[0];
        REQUIRE (t.size() == 4);
        CHECK (t[0].sixteenths == 4);
        CHECK (t[2].sixteenths == 8);
        CHECK (t[3].sixteenths == 16);
        CHECK (t[3].bar == 1);
        // The bass staff is one whole-bar rest per bar.
        REQUIRE (s.staves[1].size() == 2);
        CHECK (s.staves[1][0].rest);
        CHECK (s.staves[1][0].sixteenths == 16);
    }

    SECTION ("A note across the bar line is tied")
    {
        const auto s = layout ({ note (3, 2, 72) }, 4, 4, 8.0, o);
        const auto& t = s.staves[0];
        REQUIRE (t.size() >= 3);
        CHECK (t[0].rest);
        CHECK (t[0].sixteenths == 8);   // beats 1-2 rest as a half
        CHECK (t[1].rest);
        CHECK (t[1].sixteenths == 4);
        CHECK_FALSE (t[2].rest);
        CHECK (t[2].sixteenths == 4);
        CHECK (t[2].tiedToNext);
        CHECK (t[3].bar == 1);
        CHECK (t[3].sixteenths == 4);
        CHECK_FALSE (t[3].tiedToNext);
    }

    SECTION ("Dotted values when they start on a beat")
    {
        const auto s = layout ({ note (0, 1.5, 72), note (1.5, 0.5, 74), note (2, 2, 76) }, 4, 4, 4.0, o);
        const auto& t = s.staves[0];
        REQUIRE (t.size() == 3);
        CHECK (t[0].sixteenths == 6);
        CHECK (t[0].dotted());
        CHECK (t[0].baseValue() == 4);
        CHECK (t[1].sixteenths == 2);
    }

    SECTION ("Three-four bars")
    {
        const auto s = layout ({ note (0, 3, 72) }, 3, 4, 6.0, o);
        CHECK (s.sixteenthsPerBar == 12);
        CHECK (s.bars == 2);
        REQUIRE_FALSE (s.staves[0].empty());
        CHECK (s.staves[0][0].sixteenths == 12);   // a dotted half fills the bar
        CHECK (s.staves[0][1].rest);
        CHECK (s.staves[0][1].sixteenths == 12);   // a whole-bar rest
    }
}

TEST_CASE ("Chords, one voice per staff and the hand split", "[notation]")
{
    Options o;
    o.autoKey = false;
    // A C major chord in the right hand over a bass C; a later note cuts the chord short.
    const auto s = layout ({ note (0, 4, 60), note (0, 4, 64), note (0, 4, 67), note (0, 4, 48), note (2, 2, 72) }, 4, 4, 4.0, o);
    const auto& t = s.staves[0];
    REQUIRE (t.size() == 2);
    CHECK (t[0].pitches.size() == 3);
    CHECK (t[0].sixteenths == 8);
    CHECK (t[1].pitches.size() == 1);
    REQUIRE (s.staves[1].size() == 1);
    CHECK (s.staves[1][0].sixteenths == 16);

    // A hand list overrides the split point.
    o.rightHand = { true, true, true, true, true };
    const auto all = layout ({ note (0, 4, 60), note (0, 4, 64), note (0, 4, 67), note (0, 4, 48), note (2, 2, 72) }, 4, 4, 4.0, o);
    CHECK (all.staves[1][0].rest);
    CHECK (all.staves[0][0].pitches.size() == 4);
}

TEST_CASE ("Accidentals print once per bar and cancel with naturals", "[notation]")
{
    Options o;
    o.autoKey = false;
    o.key = { 0, false };
    const auto s = layout ({ note (0, 1, 66), note (1, 1, 66), note (2, 1, 65), note (4, 1, 66) }, 4, 4, 8.0, o);
    const auto& t = s.staves[0];
    REQUIRE (t.size() >= 5);
    CHECK (t[0].shownAccidental[0] == 1);              // F sharp
    CHECK (t[1].shownAccidental[0] == noAccidental);   // again in the bar: none
    CHECK (t[2].shownAccidental[0] == 0);              // F natural cancels it
    const auto next = std::find_if (t.begin(), t.end(), [] (const Event& e) { return e.bar == 1 && ! e.rest; });
    REQUIRE (next != t.end());
    CHECK (next->shownAccidental[0] == 1);             // a new bar: printed again

    // In D major the F sharp is in the signature.
    o.key = { 2, false };
    const auto d = layout ({ note (0, 1, 66) }, 4, 4, 4.0, o);
    CHECK (d.staves[0][0].shownAccidental[0] == noAccidental);
}

TEST_CASE ("The arrangement's notes for one instrument, at song positions", "[notation]")
{
    Project p;
    const auto inst = p.addInstrument ("Piano", InstrumentKind::synth);
    const auto pat = p.addPattern ("Riff");
    auto* pattern = p.findPattern (pat);
    REQUIRE (pattern != nullptr);
    pattern->lengthSteps = 16;   // one bar
    pattern->notes[inst] = { note (0, 1, 60), note (2, 1, 64) };
    const auto track = p.addTrack ("Keys");
    const auto clip = p.addPatternClip (track, pat, 4.0);
    REQUIRE (p.findClip (clip) != nullptr);
    p.findClip (clip)->lengthBeats = 6.0;   // one and a half repeats

    const auto notes = arrangedNotes (p, inst);
    REQUIRE (notes.size() == 3);
    CHECK (notes[0].startBeat == 4.0);
    CHECK (notes[1].startBeat == 6.0);
    CHECK (notes[2].startBeat == 8.0);
    CHECK (arrangedNotes (p, inst + 1000).empty());
}
