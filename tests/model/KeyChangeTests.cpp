#include <ms/model/Harmony.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>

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

    /** Two bars of four chords in C: I vi IV V. */
    Project song()
    {
        Project p;
        p.info[SongField::key] = "C";
        for (const auto d : { 0, 5, 3, 4, 0, 5, 3, 4 })
            (void) appendChord (p, diatonic (d), 4.0);
        return p;
    }
}

TEST_CASE ("Key changes: keyAt follows the last change at or before a beat", "[harmony][keys]")
{
    auto p = song();
    CHECK (keyAt (p, 0.0) == key ("C"));
    REQUIRE (setKeyFrom (p, 16.0, key ("D"), KeepMode::shape));
    REQUIRE (p.keyChanges.size() == 1);
    CHECK (p.keyChanges.front().key == "D");
    CHECK (keyAt (p, 15.9) == key ("C"));
    CHECK (keyAt (p, 16.0) == key ("D"));
    CHECK (keyAt (p, 100.0) == key ("D"));
    CHECK (keyRangeEnd (p, 0.0) == 16.0);
    CHECK (std::isinf (keyRangeEnd (p, 16.0)));
    REQUIRE (keyChangeAt (p, 16.0) != nullptr);
    CHECK (keyChangeAt (p, 12.0) == nullptr);

    // Keep the shape: the chords keep their degrees, so their names follow the key.
    CHECK (p.chords[4].degree == 0);
    CHECK (chordName (p.chords[4], keyAt (p, p.chords[4].beat)) == "D");
    CHECK (chordName (p.chords[0], keyAt (p, p.chords[0].beat)) == "C");

    // The same key again changes nothing; a change back to the key before removes the change.
    CHECK_FALSE (setKeyFrom (p, 16.0, key ("D"), KeepMode::shape));
    REQUIRE (setKeyFrom (p, 16.0, key ("C"), KeepMode::shape));
    CHECK (p.keyChanges.empty());
}

TEST_CASE ("Key changes: keep the sound writes the chords again with the same notes", "[harmony][keys]")
{
    auto p = song();
    std::vector<std::vector<int>> before;
    for (const auto& c : p.chords)
        before.push_back (pitchClasses (c, keyAt (p, c.beat)));

    REQUIRE (setKeyFrom (p, 16.0, key ("G"), KeepMode::sound));
    for (size_t i = 0; i < p.chords.size(); ++i)
        CHECK (pitchClasses (p.chords[i], keyAt (p, p.chords[i].beat)) == before[i]);
    // C in G major is IV, Am is ii, F is bVII, G is I.
    CHECK (numeral (p.chords[4], key ("G")).base == "IV");
    CHECK (numeral (p.chords[5], key ("G")).base == "ii");
    CHECK (numeral (p.chords[7], key ("G")).base == "I");

    // Removing the change with keep the sound puts the old numbers back.
    const auto id = p.keyChanges.front().id;
    REQUIRE (removeKeyChange (p, id, KeepMode::sound));
    CHECK (p.keyChanges.empty());
    for (size_t i = 0; i < p.chords.size(); ++i)
        CHECK (pitchClasses (p.chords[i], key ("C")) == before[i]);
    CHECK (p.chords[4].degree == 0);
    CHECK (p.chords[7].degree == 4);
}

TEST_CASE ("Key changes: at beat 0 the song key itself changes", "[harmony][keys]")
{
    auto p = song();
    REQUIRE (setKeyFrom (p, 0.0, key ("A minor"), KeepMode::sound));
    CHECK (p.info[SongField::key] == "Am");
    CHECK (p.keyChanges.empty());
    // C major's I vi IV V are A minor's III i VI VII.
    CHECK (numeral (p.chords[0], key ("Am")).base == "III");
    CHECK (numeral (p.chords[1], key ("Am")).base == "i");
    CHECK (chordName (p.chords[1], key ("Am")) == "Am");

    REQUIRE (setKeyFrom (p, 0.0, key ("E Dorian"), KeepMode::shape));
    CHECK (p.info[SongField::key] == "E Dorian");
    CHECK (chordName (p.chords[1], laneKey (p)) == "Em");   // i stays i, now on E
    CHECK (chordName (p.chords[0], laneKey (p)) == "G");    // III of E Dorian
}

TEST_CASE ("Key changes: respell keeps every chord's notes in every key and scale", "[harmony][keys]")
{
    const char* typed[] = { "C", "Dm7", "E7", "F#m7b5", "Bbmaj7", "Ab", "G7sus4", "Ebdim7", "C/E", "Dbadd9", "Gaug", "B7#9" };
    for (int mode = 0; mode < scale::modeCount; ++mode)
        for (int tonic = 0; tonic < 12; ++tonic)
        {
            const scale::SongKey from { 0, scale::Mode::major };
            const scale::SongKey to { tonic, static_cast<scale::Mode> (mode) };
            for (const auto* t : typed)
            {
                const auto c = parseChord (t, from);
                REQUIRE (c.has_value());
                const auto r = respell (*c, from, to);
                INFO (t << " into " << scale::songKeyName (to));
                CHECK (pitchClasses (r, to) == pitchClasses (*c, from));
                CHECK (rootOf (r, to) == rootOf (*c, from));
                CHECK (r.bass == c->bass);
            }
        }
}

TEST_CASE ("Key changes: parts follow the key where each chord sounds", "[harmony][keys]")
{
    auto p = song();
    REQUIRE (setKeyFrom (p, 16.0, key ("Eb"), KeepMode::shape));
    Id next = 1000;
    const auto notes = partNotes (p, PartStyle::bassRoots, [&next] { return next++; });
    REQUIRE (notes.size() == 8);
    CHECK (notes[0].key % 12 == 0);    // C
    CHECK (notes[4].key % 12 == 3);    // Eb after the change
    CHECK (notes[7].key % 12 == 10);   // Bb (V of Eb)
}

TEST_CASE ("Key changes: the limit, bad beats and pivots in counts", "[harmony][keys]")
{
    auto p = song();
    CHECK_FALSE (setKeyFrom (p, std::nan (""), key ("D"), KeepMode::shape));
    for (int i = 0; i < static_cast<int> (Project::maxKeyChanges); ++i)
        REQUIRE (setKeyFrom (p, 4.0 * (i + 1), key (i % 2 == 0 ? "D" : "C"), KeepMode::shape));
    CHECK (p.keyChanges.size() == Project::maxKeyChanges);
    CHECK_FALSE (setKeyFrom (p, 10000.0, key ("F"), KeepMode::shape));

    auto q = song();
    REQUIRE (setKeyFrom (q, 16.0, key ("D"), KeepMode::shape));
    PairCounts counts;
    countPairs (q, counts);
    // V (bar 4, in C) to I (bar 5, in D) crosses the change: not counted.
    int total = 0;
    for (const auto& [k, n] : counts) total += n;
    CHECK (total == 6);
}
