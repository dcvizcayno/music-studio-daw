#include <ms/model/Harmony.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <set>

using namespace ms::model;
using namespace ms::model::harmony;

namespace
{
    scale::SongKey key (const char* text)
    {
        const auto k = scale::parseSongKey (text);
        REQUIRE (k.has_value());
        return *k;
    }

    std::string nameOf (const char* typed, const char* inKey = "C")
    {
        const auto c = parseChord (typed, key (inKey));
        REQUIRE (c.has_value());
        return chordName (*c, key (inKey));
    }

    std::string numeralOf (const char* typed, const char* inKey = "C")
    {
        const auto c = parseChord (typed, key (inKey));
        REQUIRE (c.has_value());
        return numeral (*c, key (inKey)).text();
    }

    std::set<int> pcs (const ChordSymbol& c, scale::SongKey k)
    {
        const auto v = pitchClasses (c, k);
        return { v.begin(), v.end() };
    }
}

TEST_CASE ("The seven chords of a major key are stacked thirds of its scale", "[harmony]")
{
    const auto c = key ("C");
    const char* names[] { "C", "Dm", "Em", "F", "G", "Am", "Bdim" };
    const char* numerals[] { "I", "ii", "iii", "IV", "V", "vi", "vii\xC2\xB0" };
    for (int d = 0; d < 7; ++d)
    {
        CHECK (chordName (diatonic (d), c) == names[d]);
        CHECK (numeral (diatonic (d), c).text() == numerals[d]);
        CHECK (harmony::inKey (diatonic (d), c));
    }
    const char* sevenths[] { "Cmaj7", "Dm7", "Em7", "Fmaj7", "G7", "Am7", "Bm7b5" };
    for (int d = 0; d < 7; ++d)
        CHECK (chordName (diatonic (d, 4), c) == sevenths[d]);
    CHECK (numeral (diatonic (4, 4), c).text() == "V7");
    CHECK (numeral (diatonic (0, 4), c).text() == "Imaj7");
    CHECK (numeral (diatonic (6, 4), c).text() == "vii\xC3\xB8" "7");
}

TEST_CASE ("Minor keys and flat keys spell their chords on the right letters", "[harmony]")
{
    const auto am = key ("Am");
    CHECK (chordName (diatonic (0), am) == "Am");
    CHECK (chordName (diatonic (2), am) == "C");
    CHECK (numeral (diatonic (2), am).text() == "III");
    CHECK (numeral (diatonic (1), am).text() == "ii\xC2\xB0");

    const auto eb = key ("Eb");
    CHECK (chordName (diatonic (3), eb) == "Ab");
    CHECK (chordName (diatonic (6, 4), eb) == "Dm7b5");
    const auto fs = key ("F#");
    CHECK (chordName (diatonic (6), fs) == "E#dim");
    CHECK (chordName (diatonic (3), fs) == "B");
}

TEST_CASE ("Borrowed chords come from the parallel scale and modes", "[harmony]")
{
    const auto c = key ("C");
    CHECK (chordName (borrowed (3, Borrow::parallel), c) == "Fm");
    CHECK (numeral (borrowed (3, Borrow::parallel), c).text() == "iv");
    CHECK (chordName (borrowed (5, Borrow::parallel), c) == "Ab");
    CHECK (numeral (borrowed (5, Borrow::parallel), c).text() == "bVI");
    CHECK (chordName (borrowed (6, Borrow::parallel), c) == "Bb");
    CHECK (numeral (borrowed (6, Borrow::parallel), c).text() == "bVII");
    CHECK (numeral (borrowed (2, Borrow::parallel), c).text() == "bIII");
    CHECK (chordName (borrowed (1, Borrow::phrygian), c) == "Db");
    CHECK (chordName (borrowed (3, Borrow::lydian), c) == "F#dim");
    CHECK_FALSE (harmony::inKey (borrowed (5, Borrow::parallel), c));
    CHECK (borrowName (c, Borrow::parallel) == "C minor");
    CHECK (borrowName (key ("Am"), Borrow::parallel) == "A major");
    // In a minor key the parallel scale is major: the raised IV and V.
    CHECK (chordName (borrowed (4, Borrow::parallel), key ("Am")) == "E");
    CHECK (numeral (borrowed (4, Borrow::parallel), key ("Am")).text() == "V");
}

TEST_CASE ("Secondary dominants point at a degree", "[harmony]")
{
    const auto c = key ("C");
    ChordSymbol v;
    v.secondaryOf = 5;
    CHECK (chordName (v, c) == "E");
    CHECK (numeral (v, c).text() == "V/vi");
    v.notes = 4;
    CHECK (chordName (v, c) == "E7");
    CHECK (numeral (v, c).text() == "V7/vi");
    v.secondaryOf = 4;
    CHECK (chordName (v, c) == "D7");
    CHECK (numeral (v, c).text() == "V7/V");
    CHECK (chordColour (v) == degreeColour (4));
}

TEST_CASE ("Extensions, suspensions, added and altered notes", "[harmony]")
{
    const auto c = key ("C");
    auto ch = diatonic (4, 5);
    CHECK (chordName (ch, c) == "G9");
    ch.notes = 7;
    CHECK (chordName (ch, c) == "G13");
    CHECK (chordName (diatonic (1, 5), c) == "Dm9");
    CHECK (chordName (diatonic (0, 5), c) == "Cmaj9");

    auto s = diatonic (4, 4);
    s.shape = sus4;
    CHECK (chordName (s, c) == "G7sus4");
    CHECK (numeral (s, c).text() == "V7 sus4");
    s = diatonic (0);
    s.shape = sus2;
    CHECK (chordName (s, c) == "Csus2");
    CHECK (pcs (s, c) == std::set<int> { 0, 2, 7 });
    s.shape = add9;
    CHECK (chordName (s, c) == "Cadd9");
    CHECK (pcs (s, c) == std::set<int> { 0, 2, 4, 7 });
    s.shape = add6;
    CHECK (chordName (s, c) == "C6");
    s.shape = add6 | add9;
    CHECK (chordName (s, c) == "C6/9");
    s.shape = no3;
    CHECK (chordName (s, c) == "C5");
    auto alt = diatonic (4, 4);
    alt.shape = flat9;
    CHECK (chordName (alt, c) == "G7b9");
    CHECK (pcs (alt, c).count (8) == 1);
    alt.shape = sharp5;
    CHECK (chordName (alt, c) == "G7#5");
}

TEST_CASE ("Inversions and slash basses voice the chord and show figures", "[harmony]")
{
    const auto c = key ("C");
    auto ch = diatonic (0);
    CHECK (voice (ch, c, 60) == std::vector<int> { 60, 64, 67 });
    ch.inversion = 1;
    CHECK (voice (ch, c, 60) == std::vector<int> { 64, 67, 72 });
    CHECK (numeral (ch, c).text() == "I6");
    ch.inversion = 2;
    CHECK (voice (ch, c, 60) == std::vector<int> { 67, 72, 76 });
    CHECK (numeral (ch, c).text() == "I64");

    auto g = diatonic (4);
    g.bass = 11;   // G/B
    CHECK (chordName (g, c) == "G/B");
    CHECK (numeral (g, c).text() == "V6");
    const auto keys = voice (g, c, 60);
    REQUIRE (keys.size() == 4);
    CHECK (keys.front() % 12 == 11);
    CHECK (keys.front() < keys[1]);

    auto f7 = diatonic (3, 4);
    f7.inversion = 1;
    CHECK (numeral (f7, c).text() == "IV65");
    auto am = diatonic (5);
    am.bass = 0;   // Am/C: the C is a chord tone, spelled on its letter
    CHECK (chordName (am, c) == "Am/C");
    auto bbOverC = borrowed (6, Borrow::parallel);
    bbOverC.bass = 0;
    CHECK (chordName (bbOverC, c) == "Bb/C");
}

TEST_CASE ("Automatic voicing moves the voices as little as possible", "[harmony]")
{
    const auto c = key ("C");
    const auto first = voice (diatonic (0), c, 60);
    const auto f = voice (diatonic (3), c, 60, &first);   // C E G -> C F A keeps the C
    REQUIRE (f.size() == 3);
    CHECK (std::find (f.begin(), f.end(), 60) != f.end());
    int moved = 0;
    for (size_t i = 0; i < 3; ++i)
        moved += std::abs (f[i] - first[i]);
    CHECK (moved <= 3);
    const auto g = voice (diatonic (4), c, 60, &first);   // C E G -> B D G keeps the G
    CHECK (std::find (g.begin(), g.end(), 67) != g.end());
}

TEST_CASE ("Typed chord names are read and placed in the key", "[harmony]")
{
    CHECK (nameOf ("Cm7/G", "Cm") == "Cm7/G");
    CHECK (numeralOf ("Am") == "vi");
    CHECK (numeralOf ("Bb") == "bVII");
    CHECK (numeralOf ("Fm") == "iv");
    CHECK (numeralOf ("E7") == "V7/vi");
    CHECK (numeralOf ("D7") == "V7/V");
    CHECK (numeralOf ("D") == "V/V");
    CHECK (numeralOf ("G7") == "V7");
    CHECK (numeralOf ("Db") == "bII");
    CHECK (numeralOf ("F#m7b5") == "#iv\xC3\xB8" "7");
    CHECK (nameOf ("F#\xC3\xB8") == "F#m7b5");
    CHECK (nameOf ("B\xE2\x99\xAD" "maj7") == "Bbmaj7");
    CHECK (nameOf ("Ebadd9") == "Ebadd9");
    CHECK (nameOf ("G7sus4") == "G7sus4");
    CHECK (nameOf ("Gsus") == "Gsus4");
    CHECK (nameOf ("C+") == "Caug");
    CHECK (nameOf ("Bdim7") == "Bdim7");
    CHECK (nameOf ("Co") == "Cdim");
    CHECK (nameOf ("C5") == "C5");
    CHECK (nameOf ("Dm9") == "Dm9");
    CHECK (nameOf ("G13") == "G13");
    CHECK (nameOf ("C6") == "C6");
    CHECK (nameOf ("Am6") == "Am6");
    CHECK (nameOf ("C7#9") == "C7#9");
    CHECK (nameOf ("CM7") == "Cmaj7");
    CHECK (nameOf ("Cmaj") == "C");
    CHECK (nameOf ("C/E") == "C/E");
    CHECK (nameOf ("F/G") == "F/G");
    CHECK_FALSE (parseChord ("", key ("C")).has_value());
    CHECK_FALSE (parseChord ("H7", key ("C")).has_value());
    CHECK_FALSE (parseChord ("Cxyz", key ("C")).has_value());
    CHECK_FALSE (parseChord ("C/Q", key ("C")).has_value());
}

TEST_CASE ("Every typed chord in every key keeps its notes", "[harmony]")
{
    const char* roots[] { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    const char* kinds[] { "", "m", "7", "maj7", "m7", "m7b5", "dim", "dim7", "aug", "sus4", "sus2", "add9", "9", "m9", "6", "7b9" };
    const char* keys[] { "C", "G", "Eb", "F#", "Am", "Ebm", "Bb" };
    for (const auto* k : keys)
        for (const auto* r : roots)
            for (const auto* q : kinds)
            {
                const auto text = std::string (r) + q;
                const auto parsed = parseChord (text, key (k));
                INFO (text << " in " << k);
                REQUIRE (parsed.has_value());
                const auto inC = parseChord (text, key ("C"));
                REQUIRE (inC.has_value());
                CHECK (pcs (*parsed, key (k)) == pcs (*inC, key ("C")));
                CHECK (rootOf (*parsed, key (k)) == rootOf (*inC, key ("C")));
            }
}

TEST_CASE ("Degree colours are seven different colours", "[harmony]")
{
    std::set<std::uint32_t> seen;
    for (int d = 0; d < 7; ++d)
        seen.insert (degreeColour (d));
    CHECK (seen.size() == 7);
    CHECK (degreeColour (7) == degreeColour (0));
    CHECK (degreeColour (-1) == degreeColour (6));
}

TEST_CASE ("Placing chords on the lane trims and splits what they land on", "[harmony]")
{
    Project p;
    const auto a = placeChord (p, diatonic (0), 0.0, 8.0);
    REQUIRE (a != invalidId);
    const auto b = placeChord (p, diatonic (3), 2.0, 2.0);   // inside a: a splits around it
    REQUIRE (p.chords.size() == 3);
    CHECK (p.chords[0].beat == 0.0);
    CHECK (p.chords[0].lengthBeats == 2.0);
    CHECK (p.chords[1].id == b);
    CHECK (p.chords[2].beat == 4.0);
    CHECK (p.chords[2].lengthBeats == 4.0);
    CHECK (p.chords[2].degree == 0);
    CHECK (p.chords[2].id != a);

    CHECK (appendChord (p, diatonic (4), 4.0) != invalidId);
    CHECK (p.chords.back().beat == 8.0);
    CHECK (laneEnd (p) == 12.0);
    CHECK (chordAt (p, 3.0)->id == b);
    CHECK (chordAt (p, 13.0) == nullptr);
    CHECK (chordBefore (p, 8.0)->beat == 4.0);

    // Moving a chord over another replaces it.
    CHECK (setChordTime (p, b, 8.0, 4.0));
    CHECK (chordAt (p, 9.0)->id == b);
    CHECK (chordAt (p, 3.0) == nullptr);

    const auto right = splitChord (p, b, 10.0);
    REQUIRE (right != invalidId);
    CHECK (findChord (p, b)->lengthBeats == 2.0);
    CHECK (findChord (p, right)->beat == 10.0);
    CHECK (splitChord (p, b, 8.0) == invalidId);
    CHECK (removeChord (p, right));
    CHECK_FALSE (removeChord (p, right));
    CHECK (placeChord (p, diatonic (0), std::nan (""), 1.0) == invalidId);
}

TEST_CASE ("Parts are written from the chord lane and follow it until edited by hand", "[harmony]")
{
    Project p;
    p.info[SongField::key] = "C";
    const auto keys = p.addInstrument ("Keys", InstrumentKind::synth);
    placeChord (p, diatonic (0), 0.0, 4.0);
    placeChord (p, diatonic (4), 4.0, 4.0);
    placeChord (p, diatonic (5), 8.0, 4.0);
    placeChord (p, diatonic (3), 12.0, 4.0);

    const auto pattern = writePart (p, keys, PartStyle::block);
    REQUIRE (pattern != invalidId);
    const auto* pat = p.findPattern (pattern);
    REQUIRE (pat != nullptr);
    CHECK (pat->lengthBeats() == 16.0);
    CHECK (pat->notes.at (keys).size() == 12);
    REQUIRE (p.chordParts.size() == 1);
    // One track holds the part's clip from bar 1, as long as the pattern.
    int clips = 0;
    for (const auto& t : p.tracks)
        for (const auto& c : t.clips)
            if (c.patternId == pattern)
            {
                ++clips;
                CHECK (c.startBeat == 0.0);
                CHECK (c.lengthBeats == 16.0);
            }
    CHECK (clips == 1);

    // Writing again reuses the pattern; changing a chord rewrites the part.
    CHECK (writePart (p, keys, PartStyle::block) == pattern);
    p.chords[1] = [&] { auto c = diatonic (1); c.id = p.chords[1].id; c.beat = 4.0; c.lengthBeats = 4.0; return c; }();
    auto result = updateParts (p);
    CHECK (result.rewritten == 1);
    std::set<int> second;
    for (const auto& n : p.findPattern (pattern)->notes.at (keys))
        if (n.startBeat == 4.0) second.insert (n.key % 12);
    CHECK (second == std::set<int> { 2, 5, 9 });

    // Growing the lane grows the pattern and its clip.
    placeChord (p, diatonic (4), 16.0, 4.0);
    updateParts (p);
    CHECK (p.findPattern (pattern)->lengthBeats() == 20.0);

    // A hand edit stops the automatic rewrite until forced.
    p.findPattern (pattern)->notes[keys].front().key += 1;
    result = updateParts (p);
    CHECK (result.rewritten == 0);
    REQUIRE (result.editedByHand.size() == 1);
    CHECK (updateParts (p, true).rewritten == 1);

    // A bass part plays roots (or slash basses) low.
    const auto bass = p.addInstrument ("Bass", InstrumentKind::synth);
    p.chords[0].bass = 4;   // C/E
    const auto bassPattern = writePart (p, bass, PartStyle::bassRoots);
    const auto& bassNotes = p.findPattern (bassPattern)->notes.at (bass);
    REQUIRE (bassNotes.size() == p.chords.size());
    CHECK (bassNotes[0].key % 12 == 4);
    for (const auto& n : bassNotes)
        CHECK (n.key < 48);

    // A removed instrument's part is forgotten.
    p.removeInstrument (bass);
    updateParts (p);
    CHECK (p.chordParts.size() == 1);
    CHECK (writePart (p, keys, PartStyle::block) != invalidId);
    Project empty;
    const auto lone = empty.addInstrument ("Keys", InstrumentKind::synth);
    CHECK (writePart (empty, lone, PartStyle::block) == invalidId);
}

TEST_CASE ("Signatures ignore note order", "[harmony]")
{
    std::vector<Note> a (2), b;
    a[0].key = 60;
    a[1].key = 64;
    b = { a[1], a[0] };
    CHECK (notesSignature (a) == notesSignature (b));
    b[0].key = 65;
    CHECK (notesSignature (a) != notesSignature (b));
}
