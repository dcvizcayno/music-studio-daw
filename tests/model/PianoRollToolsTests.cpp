#include <ms/model/NoteTools.h>

#include <algorithm>
#include <cmath>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

// FL-style piano roll tools (ADR-0067).

using namespace ms::model;
using Catch::Matchers::WithinAbs;

namespace
{
    Note note (Id id, double start, double length, int key, float velocity = 0.8f)
    {
        Note n;
        n.id = id;
        n.startBeat = start;
        n.lengthBeats = length;
        n.key = key;
        n.velocity = velocity;
        return n;
    }

    struct Ids
    {
        Id next = 1000;
        notes::IdSource source() { return [this] { return next++; }; }
    };

    const Note* find (const std::vector<Note>& l, Id id)
    {
        const auto it = std::find_if (l.begin(), l.end(), [id] (const Note& n) { return n.id == id; });
        return it == l.end() ? nullptr : &*it;
    }

    std::vector<Note> sortedByStart (std::vector<Note> l)
    {
        std::sort (l.begin(), l.end(), [] (const Note& a, const Note& b) { return a.startBeat != b.startBeat ? a.startBeat < b.startBeat : a.key < b.key; });
        return l;
    }

    std::vector<Note> cMajorChord (double start = 0.0, double length = 2.0)
    {
        return { note (1, start, length, 60), note (2, start, length, 64), note (3, start, length, 67) };
    }
}

TEST_CASE ("Note properties read, write, clamp and print", "[model][notes][tools]")
{
    Note n;
    CHECK_FALSE (hasNoteExpression (n));
    notes::set (n, notes::Property::pan, 0.25f);
    CHECK (n.pan == 0.25f);
    CHECK (hasNoteExpression (n));
    notes::set (n, notes::Property::velocity, -1.0f);
    CHECK (n.velocity == 0.01f);   // never silent
    notes::set (n, notes::Property::finePitch, 2.0f);
    CHECK (n.finePitch == 1.0f);
    CHECK (notes::propertyText (notes::Property::pan, 0.25f) == "L 50%");
    CHECK (notes::propertyText (notes::Property::pan, 0.5f) == "centre");
    CHECK (notes::propertyText (notes::Property::finePitch, 1.0f) == "+100 ct");
    CHECK (notes::propertyText (notes::Property::velocity, 1.0f) == "127");
    CHECK (notes::propertyDefault (notes::Property::velocity) == 0.8f);
    n = {};
    n.group = 3;
    CHECK (hasNoteExpression (n));
}

TEST_CASE ("Chords group notes that start together", "[model][notes][tools]")
{
    auto l = cMajorChord();
    l.push_back (note (4, 2.0, 1.0, 62));
    l.push_back (note (5, 0.0005, 1.0, 72));   // within the tolerance: same chord
    const auto c = notes::chords (l, {});
    REQUIRE (c.size() == 2);
    CHECK (c[0].size() == 4);
    CHECK (l[c[0].front()].key == 60);   // lowest first
    CHECK (l[c[0].back()].key == 72);
    CHECK (c[1].size() == 1);
}

TEST_CASE ("Chop cuts evenly or by a rhythm, absolute or from each note", "[model][notes][tools]")
{
    Ids ids;
    SECTION ("even pieces")
    {
        std::vector<Note> l { note (1, 0.0, 1.0, 60), note (2, 4.0, 0.5, 62) };
        CHECK (notes::chop (l, { 1 }, { 0.25 }, true, ids.source()) == 3);
        const auto s = sortedByStart (l);
        REQUIRE (s.size() == 5);
        CHECK_THAT (s[0].lengthBeats, WithinAbs (0.25, 1e-9));
        CHECK_THAT (s[3].startBeat, WithinAbs (0.75, 1e-9));
        CHECK (find (l, 2)->lengthBeats == 0.5);   // not chosen
    }
    SECTION ("a rhythm from the note's own start")
    {
        std::vector<Note> l { note (1, 0.5, 2.0, 60, 0.5f) };
        l[0].pan = 0.2f;
        CHECK (notes::chop (l, {}, { 0.75, 0.25 }, false, ids.source()) == 3);
        const auto s = sortedByStart (l);
        REQUIRE (s.size() == 4);   // 0.75 + 0.25, repeated over the two beats
        CHECK_THAT (s[0].lengthBeats, WithinAbs (0.75, 1e-9));
        CHECK_THAT (s[1].startBeat, WithinAbs (1.25, 1e-9));
        CHECK_THAT (s[1].lengthBeats, WithinAbs (0.25, 1e-9));
        CHECK_THAT (s[2].startBeat, WithinAbs (1.5, 1e-9));
        CHECK_THAT (s[3].startBeat, WithinAbs (2.25, 1e-9));
        CHECK_THAT (s[3].lengthBeats, WithinAbs (0.25, 1e-9));
        CHECK (s[2].velocity == 0.5f);
        CHECK (s[2].pan == 0.2f);   // pieces keep the note's properties
    }
    SECTION ("absolute follows the grid from beat 0")
    {
        std::vector<Note> l { note (1, 0.5, 1.0, 60) };
        CHECK (notes::chop (l, {}, { 1.0 }, true, ids.source()) == 1);
        const auto s = sortedByStart (l);
        CHECK_THAT (s[0].lengthBeats, WithinAbs (0.5, 1e-9));
        CHECK_THAT (s[1].startBeat, WithinAbs (1.0, 1e-9));
    }
    SECTION ("nothing to cut")
    {
        std::vector<Note> l { note (1, 0.0, 0.25, 60) };
        CHECK (notes::chop (l, {}, { 0.25 }, true, ids.source()) == 0);
        CHECK (notes::chop (l, {}, {}, true, ids.source()) == 0);
    }
}

TEST_CASE ("Glue joins touching notes of one key and group", "[model][notes][tools]")
{
    std::vector<Note> l { note (1, 0.0, 0.5, 60), note (2, 0.5, 0.5, 60), note (3, 0.9, 0.5, 60), note (4, 2.0, 0.5, 60),
                          note (5, 0.5, 0.5, 62), note (6, 1.0, 1.0, 62) };
    l[5].group = 2;   // another colour: stays apart
    CHECK (notes::glue (l, {}) == 2);
    REQUIRE (find (l, 1) != nullptr);
    CHECK_THAT (find (l, 1)->lengthBeats, WithinAbs (1.4, 1e-9));
    CHECK (find (l, 2) == nullptr);
    CHECK (find (l, 3) == nullptr);
    CHECK (find (l, 4) != nullptr);   // a gap before it
    CHECK (find (l, 6) != nullptr);
}

TEST_CASE ("Flip mirrors pitch or time", "[model][notes][tools]")
{
    std::vector<Note> l { note (1, 0.0, 1.0, 60), note (2, 1.0, 1.0, 64), note (3, 2.0, 1.0, 72) };
    CHECK (notes::flip (l, {}, true) == 3);
    CHECK (find (l, 1)->key == 72);
    CHECK (find (l, 2)->key == 68);
    CHECK (find (l, 3)->key == 60);
    CHECK (notes::flip (l, {}, false) == 3);
    CHECK (find (l, 3)->startBeat == 0.0);
    std::vector<Note> one { note (1, 0.0, 1.0, 60) };
    CHECK (notes::flip (one, {}, true) == 0);
}

TEST_CASE ("Rotate wraps notes inside their bars", "[model][notes][tools]")
{
    std::vector<Note> l { note (1, 0.0, 0.25, 60), note (2, 3.75, 0.25, 62) };
    CHECK (notes::rotate (l, {}, 0.25, 1, 4.0) == 2);
    CHECK_THAT (find (l, 1)->startBeat, WithinAbs (0.25, 1e-9));
    CHECK_THAT (find (l, 2)->startBeat, WithinAbs (0.0, 1e-9));   // came round to the bar start
    CHECK (notes::rotate (l, {}, 0.25, -2, 4.0) == 2);
    CHECK_THAT (find (l, 1)->startBeat, WithinAbs (3.75, 1e-9));
    CHECK_THAT (find (l, 2)->startBeat, WithinAbs (3.5, 1e-9));
    CHECK (notes::rotate (l, {}, 0.25, 0, 4.0) == 0);
}

TEST_CASE ("Randomize writes scale notes on the grid and repeats with the same seed", "[model][notes][tools]")
{
    notes::RandomizeSettings s;
    s.tonic = 2;   // D major
    s.octave = 4;
    s.octaves = 2;
    s.population = 1.0;
    s.lengthBeats = 0.5;
    s.fromBeat = 0.0;
    s.toBeat = 4.0;
    s.seed = 7;
    Ids ids;
    std::vector<Note> l { note (1, 1.0, 1.0, 40), note (2, 8.0, 1.0, 40) };
    CHECK (notes::randomize (l, {}, s, ids.source()) == 8);
    CHECK (find (l, 1) == nullptr);   // replaced inside the range
    CHECK (find (l, 2) != nullptr);   // outside it
    const scale::SongKey dMajor { 2, scale::Mode::major };
    for (const auto& n : l)
        if (n.id != 2)
        {
            CHECK (scale::inKey (n.key, dMajor));
            CHECK (n.key >= 62);
            CHECK (n.key < 62 + 24);
            CHECK_THAT (std::fmod (n.startBeat, 0.5), WithinAbs (0.0, 1e-9));
        }
    Ids again;
    std::vector<Note> m { note (1, 1.0, 1.0, 40), note (2, 8.0, 1.0, 40) };
    notes::randomize (m, {}, s, again.source());
    REQUIRE (m.size() == l.size());
    for (size_t i = 0; i < l.size(); ++i)
        CHECK (l[i].key == m[i].key);

    SECTION ("stack, population and merge")
    {
        s.stack = 3;
        s.population = 0.0;
        std::vector<Note> none;
        CHECK (notes::randomize (none, {}, s, ids.source()) == 0);
        s.population = 1.0;
        std::vector<Note> stacked;
        CHECK (notes::randomize (stacked, {}, s, ids.source()) == 24);
        s.stack = 1;
        s.scale = notes::ScaleKind::chromatic;
        s.octaves = 1;
        s.tonic = 0;
        s.mergeSame = true;
        std::vector<Note> merged;
        const auto written = notes::randomize (merged, {}, s, ids.source());
        CHECK (written == static_cast<int> (merged.size()));
        CHECK (written <= 8);
    }
}

TEST_CASE ("Randomize levels nudges properties within bounds", "[model][notes][tools]")
{
    notes::RandomizeSettings s;
    s.generate = false;
    s.levels = true;
    s.amount[static_cast<int> (notes::Property::pan)] = 1.0f;
    s.bipolar = false;   // only rightwards
    std::vector<Note> l { note (1, 0.0, 1.0, 60), note (2, 1.0, 1.0, 62), note (3, 2.0, 1.0, 64) };
    Ids ids;
    CHECK (notes::randomize (l, { 1, 2 }, s, ids.source()) == 2);
    CHECK (find (l, 1)->pan >= 0.5f);
    CHECK (find (l, 1)->velocity == 0.8f);   // its wheel was at zero
    CHECK (find (l, 3)->pan == 0.5f);        // not chosen
}

TEST_CASE ("Arpeggiate turns chords into runs", "[model][notes][tools]")
{
    Ids ids;
    SECTION ("up over two octaves")
    {
        auto l = cMajorChord (0.0, 2.0);
        notes::ArpSettings s;
        s.stepBeats = 0.25;
        s.octaves = 2;
        s.gate = 1.0;
        CHECK (notes::arpeggiate (l, {}, s, ids.source()) == 8);
        const auto r = sortedByStart (l);
        const int expected[] { 60, 64, 67, 72, 76, 79, 60, 64 };
        for (size_t i = 0; i < 8; ++i)
            CHECK (r[i].key == expected[i]);
        CHECK_THAT (r[1].startBeat, WithinAbs (0.25, 1e-9));
    }
    SECTION ("up and down, gated")
    {
        auto l = cMajorChord (1.0, 1.5);
        notes::ArpSettings s;
        s.direction = notes::ArpSettings::Direction::upDown;
        s.stepBeats = 0.25;
        s.gate = 0.5;
        CHECK (notes::arpeggiate (l, {}, s, ids.source()) == 6);
        const auto r = sortedByStart (l);
        const int expected[] { 60, 64, 67, 64, 60, 64 };
        for (size_t i = 0; i < 6; ++i)
            CHECK (r[i].key == expected[i]);
        CHECK_THAT (r[0].lengthBeats, WithinAbs (0.125, 1e-9));
        CHECK_THAT (r[0].startBeat, WithinAbs (1.0, 1e-9));
    }
    SECTION ("single notes stay unless the range is wider than an octave")
    {
        std::vector<Note> l { note (1, 0.0, 1.0, 60) };
        notes::ArpSettings s;
        CHECK (notes::arpeggiate (l, {}, s, ids.source()) == 0);
        CHECK (l.size() == 1);
    }
    SECTION ("down, until the first note ends")
    {
        auto l = cMajorChord (0.0, 2.0);
        l[0].lengthBeats = 0.5;
        notes::ArpSettings s;
        s.direction = notes::ArpSettings::Direction::down;
        s.untilChordEnds = false;
        s.stepBeats = 0.25;
        CHECK (notes::arpeggiate (l, {}, s, ids.source()) == 2);
        const auto r = sortedByStart (l);
        CHECK (r[0].key == 67);
        CHECK (r[1].key == 64);
    }
}

TEST_CASE ("Strum spreads chord notes in time and velocity", "[model][notes][tools]")
{
    auto l = cMajorChord (0.0, 1.0);
    l.push_back (note (4, 4.0, 1.0, 50));   // a single note: never moved
    notes::StrumSettings s;
    s.timeBeats = 0.2;
    s.velocityStep = 0.5f;
    CHECK (notes::strum (l, {}, s) >= 2);
    CHECK_THAT (find (l, 1)->startBeat, WithinAbs (0.0, 1e-9));
    CHECK_THAT (find (l, 2)->startBeat, WithinAbs (0.1, 1e-9));
    CHECK_THAT (find (l, 3)->startBeat, WithinAbs (0.2, 1e-9));
    CHECK_THAT (find (l, 3)->lengthBeats, WithinAbs (1.0, 1e-9));   // length kept (end moves)
    CHECK_THAT (find (l, 3)->velocity, WithinAbs (0.4, 1e-6));
    CHECK (find (l, 4)->startBeat == 4.0);

    SECTION ("down strum, keep ends, alternate")
    {
        auto m = cMajorChord (0.0, 1.0);
        for (auto& n : cMajorChord (2.0, 1.0))
        {
            auto c = n;
            c.id += 10;
            m.push_back (c);
        }
        notes::StrumSettings d;
        d.timeBeats = -0.2;
        d.preserveEnd = true;
        d.alternate = true;
        notes::strum (m, {}, d);
        CHECK_THAT (find (m, 3)->startBeat, WithinAbs (0.0, 1e-9));   // top first
        CHECK_THAT (find (m, 1)->startBeat, WithinAbs (0.2, 1e-9));
        CHECK_THAT (find (m, 1)->lengthBeats, WithinAbs (0.8, 1e-9));
        CHECK_THAT (find (m, 11)->startBeat, WithinAbs (2.0, 1e-9));  // second chord strums up
        CHECK_THAT (find (m, 13)->startBeat, WithinAbs (2.2, 1e-9));
    }
}

TEST_CASE ("Flam adds a grace hit before or on the note", "[model][notes][tools]")
{
    Ids ids;
    std::vector<Note> l { note (1, 0.0, 1.0, 38, 1.0f), note (2, 1.0, 1.0, 38, 1.0f) };
    notes::FlamSettings s;
    s.timeBeats = 0.125;
    s.velocity = 0.5f;
    CHECK (notes::flam (l, {}, s, ids.source()) == 1);   // no room before beat 0
    const auto r = sortedByStart (l);
    CHECK_THAT (r[1].startBeat, WithinAbs (0.875, 1e-9));
    CHECK_THAT (r[1].velocity, WithinAbs (0.5, 1e-6));
    s.before = false;
    std::vector<Note> m { note (1, 0.0, 1.0, 38) };
    CHECK (notes::flam (m, {}, s, ids.source()) == 1);
    CHECK_THAT (find (m, 1)->startBeat, WithinAbs (0.125, 1e-9));
    CHECK_THAT (find (m, 1)->lengthBeats, WithinAbs (0.875, 1e-9));
}

TEST_CASE ("Limit folds notes into a range and a key", "[model][notes][tools]")
{
    std::vector<Note> l { note (1, 0, 1, 40), note (2, 1, 1, 90), note (3, 2, 1, 61), note (4, 3, 1, 64) };
    notes::LimitSettings s;
    s.low = 60;
    s.high = 72;
    CHECK (notes::limit (l, {}, s) == 2);
    CHECK (find (l, 1)->key == 64);
    CHECK (find (l, 2)->key == 66);
    CHECK (find (l, 3)->key == 61);
    s.key = scale::SongKey { 0, scale::Mode::major };
    s.snapDirection = 1;
    CHECK (notes::limit (l, {}, s) == 2);
    CHECK (find (l, 2)->key == 67);   // F# up to G
    CHECK (find (l, 3)->key == 62);   // C# up to D

    std::vector<Note> w { note (1, 0, 1, 79) };
    notes::LimitSettings wrap;
    wrap.low = 48;
    wrap.high = 84;
    wrap.wrap = true;
    CHECK (notes::limit (w, {}, wrap) == 1);
    CHECK (w[0].key == 55);   // the lowest G in range
}

TEST_CASE ("Scale levels multiplies, offsets, curves and inverts", "[model][notes][tools]")
{
    std::vector<Note> l { note (1, 0, 1, 60, 0.4f), note (2, 1, 1, 60, 0.8f) };
    notes::LevelSettings s;
    s.multiply = 1.25f;
    CHECK (notes::scaleLevels (l, {}, s) == 2);
    CHECK_THAT (find (l, 1)->velocity, WithinAbs (0.5, 1e-6));
    CHECK_THAT (find (l, 2)->velocity, WithinAbs (1.0, 1e-6));
    s = {};
    s.offset = -0.2f;
    notes::scaleLevels (l, { 1 }, s);
    CHECK_THAT (find (l, 1)->velocity, WithinAbs (0.3, 1e-6));
    s = {};
    s.property = notes::Property::pan;
    s.invert = true;
    l[0].pan = 0.2f;
    notes::scaleLevels (l, { 1 }, s);
    CHECK_THAT (find (l, 1)->pan, WithinAbs (0.8, 1e-6));
    s = {};
    s.tension = 1.0f;
    notes::scaleLevels (l, { 1 }, s);
    CHECK (find (l, 1)->velocity > 0.3f);
}

TEST_CASE ("LFO shapes values over a range", "[model][notes][tools]")
{
    notes::LfoSettings s;
    s.value = 0.5f;
    s.range = 1.0f;
    s.periodBeats = 1.0;
    s.fromBeat = 0.0;
    s.toBeat = 2.0;
    CHECK_THAT (notes::lfoValue (s, 0.0), WithinAbs (0.5, 1e-6));
    CHECK_THAT (notes::lfoValue (s, 0.25), WithinAbs (1.0, 1e-6));
    CHECK_THAT (notes::lfoValue (s, 0.75), WithinAbs (0.0, 1e-6));
    s.shape = notes::LfoSettings::Shape::square;
    CHECK (notes::lfoValue (s, 0.1) == 1.0f);
    CHECK (notes::lfoValue (s, 0.6) == 0.0f);
    s.shape = notes::LfoSettings::Shape::triangle;
    s.toEnd = true;
    s.endRange = 0.0f;
    CHECK_THAT (notes::lfoValue (s, 1.99), WithinAbs (0.5, 0.02));   // the swing shrinks to nothing
    const auto points = notes::lfoPoints (s, 0.25);
    CHECK (points.size() == 8);
    CHECK (points.back().beat == 1.75);

    std::vector<Note> l { note (1, 0.25, 0.25, 60), note (2, 3.0, 0.25, 60) };
    s = {};
    s.range = 1.0f;
    s.toBeat = 2.0;
    CHECK (notes::lfoNotes (l, {}, notes::Property::pan, s) == 1);
    CHECK_THAT (find (l, 1)->pan, WithinAbs (1.0, 1e-6));
    CHECK (find (l, 2)->pan == 0.5f);   // outside the range
}

TEST_CASE ("Chord stamp places shapes from the root or the top", "[model][notes][tools]")
{
    const auto& shapes = notes::chordShapes();
    REQUIRE (shapes.size() >= 20);
    CHECK (notes::stampKeys (shapes[0], 60, false) == std::vector<int> { 60, 64, 67 });
    CHECK (notes::stampKeys (shapes[0], 67, true) == std::vector<int> { 60, 64, 67 });
    const auto maj7 = std::find_if (shapes.begin(), shapes.end(), [] (const auto& c) { return std::string (c.name) == "Major 7"; });
    REQUIRE (maj7 != shapes.end());
    CHECK (notes::stampKeys (*maj7, 125, false).back() <= 127);
}

TEST_CASE ("Chord progressions follow the key with voice leading", "[model][notes][tools]")
{
    Ids ids;
    notes::ProgressionSettings s;
    s.degrees = { 0, 4, 5, 3 };
    s.chordBeats = 4.0;
    s.nearKey = 60;
    const scale::SongKey cMajor { 0, scale::Mode::major };
    const auto out = notes::progression (cMajor, s, ids.source());
    REQUIRE (out.size() == 12);
    for (const auto& n : out)
        CHECK (scale::inKey (n.key, cMajor));
    CHECK (out[0].key == 60);
    CHECK_THAT (out[3].startBeat, WithinAbs (4.0, 1e-9));
    // Voice leading keeps the chords close: no note jumps more than a fifth between chords.
    for (size_t c = 1; c < 4; ++c)
        for (size_t i = 0; i < 3; ++i)
            CHECK (std::abs (out[c * 3 + i].key - out[(c - 1) * 3 + i].key) <= 7);

    s.bass = true;
    s.notes = 4;
    const auto withBass = notes::progression (cMajor, s, ids.source());
    CHECK (withBass.size() == 20);
    CHECK (withBass[4].key % 12 == 0);   // the I chord's root, below
    CHECK (withBass[4].key < withBass[0].key);
    CHECK (notes::progressions().size() >= 10);
}

TEST_CASE ("Riffs stay in the key and repeat with a seed", "[model][notes][tools]")
{
    Ids a, b;
    notes::RiffSettings s;
    s.seed = 42;
    const scale::SongKey aMinor { 9, scale::Mode::minor };
    const auto one = notes::riff (aMinor, s, a.source());
    const auto two = notes::riff (aMinor, s, b.source());
    REQUIRE_FALSE (one.empty());
    REQUIRE (one.size() == two.size());
    for (size_t i = 0; i < one.size(); ++i)
    {
        CHECK (one[i].key == two[i].key);
        CHECK (scale::inKey (one[i].key, aMinor));
        CHECK (one[i].startBeat < 16.0);
    }
}
