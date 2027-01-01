#include <ms/model/NoteShape.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

// The piano roll's Note controls (ADR-0230).

using namespace ms::model;
using Catch::Matchers::WithinAbs;

namespace
{
    Note note (Id id, double start, double length, int key = 60, float velocity = 0.5f)
    {
        Note n;
        n.id = id;
        n.startBeat = start;
        n.lengthBeats = length;
        n.key = key;
        n.velocity = velocity;
        return n;
    }
}

TEST_CASE ("A shape at its defaults changes nothing", "[model][notes][noteshape]")
{
    std::vector<Note> l { note (1, 0.07, 0.3), note (2, 0.9, 3.0, 62), note (3, 3.99, 0.01) };
    const auto before = l;
    CHECK (notes::shape (l, {}, {}) == 0);
    CHECK (l == before);
}

TEST_CASE ("Velocity moves together, keeps differences and stops at the limits", "[model][notes][noteshape]")
{
    std::vector<Note> l { note (1, 0, 1, 60, 0.3f), note (2, 1, 1, 60, 0.5f), note (3, 2, 1, 60, 0.9f) };
    notes::NoteShape s;
    s.velocityOffset = 0.2f;
    SECTION ("only the chosen notes")
    {
        CHECK (notes::shape (l, { 1, 2 }, s) == 2);
        CHECK_THAT (l[0].velocity, WithinAbs (0.5, 1e-6));
        CHECK_THAT (l[1].velocity, WithinAbs (0.7, 1e-6));
        CHECK (l[2].velocity == 0.9f);
    }
    SECTION ("limits")
    {
        notes::shape (l, {}, s);
        CHECK (l[2].velocity == 1.0f);
        s.velocityOffset = -1.0f;
        notes::shape (l, {}, s);
        CHECK (l[0].velocity == 0.01f);   // never silent
    }
    SECTION ("one value for all")
    {
        s = {};
        s.velocityAll = 0.6f;
        CHECK (notes::shape (l, {}, s) == 3);
        for (const auto& n : l)
            CHECK (n.velocity == 0.6f);
    }
    const auto r = notes::velocityRange (std::vector<Note> { note (1, 0, 1, 60, 0.2f), note (2, 0, 1, 60, 0.6f) }, {});
    CHECK (r.count == 2);
    CHECK (r.lowest == 0.2f);
    CHECK (r.highest == 0.6f);
    CHECK_THAT (r.average, WithinAbs (0.4, 1e-6));
    CHECK (notes::velocityRange ({}, {}).count == 0);
}

TEST_CASE ("Strength pulls starts towards the grid and swing moves its offbeats", "[model][notes][noteshape]")
{
    std::vector<Note> l { note (1, 0.04, 0.2), note (2, 0.29, 0.1), note (3, 0.46, 0.2), note (4, 0.78, 0.2) };
    notes::NoteShape s;
    SECTION ("half way keeps half the feel, lengths stay")
    {
        s.strength = 0.5;
        CHECK (notes::shape (l, {}, s) == 4);
        CHECK_THAT (l[0].startBeat, WithinAbs (0.02, 1e-9));
        CHECK_THAT (l[2].startBeat, WithinAbs (0.48, 1e-9));
        CHECK (l[0].lengthBeats == 0.2);
    }
    SECTION ("full strength with triplet swing")
    {
        s.strength = 1.0;
        s.swing = 2.0 / 3.0;
        notes::shape (l, {}, s);
        CHECK_THAT (l[0].startBeat, WithinAbs (0.0, 1e-9));
        CHECK_THAT (l[1].startBeat, WithinAbs (1.0 / 3.0, 1e-9));
        CHECK_THAT (l[2].startBeat, WithinAbs (0.5, 1e-9));
        CHECK_THAT (l[3].startBeat, WithinAbs (0.5 + 1.0 / 3.0, 1e-9));
        CHECK (l[3].startBeat + l[3].lengthBeats <= 1.0 + 1e-9);   // ended in its beat, still does
    }
    SECTION ("swing alone moves only offbeats")
    {
        s.swing = 0.6;
        CHECK (notes::shape (l, {}, s) == 2);
        CHECK (l[0].startBeat == 0.04);
        CHECK_THAT (l[1].startBeat, WithinAbs (0.34, 1e-9));
    }
    SECTION ("the hardest swing can be straightened again")
    {
        std::vector<Note> straight { note (1, 0.0, 0.25), note (2, 0.25, 0.25) };
        s.swing = 0.75;
        notes::shape (straight, {}, s);
        CHECK_THAT (straight[1].startBeat, WithinAbs (0.375, 1e-9));
        s.swing = 0.5;
        s.strength = 1.0;
        notes::shape (straight, {}, s);
        CHECK_THAT (straight[1].startBeat, WithinAbs (0.25, 1e-9));
    }
    SECTION ("notes stay inside the pattern")
    {
        std::vector<Note> last { note (1, 3.95, 0.05) };
        s.strength = 1.0;
        s.endBeat = 4.0;
        notes::shape (last, {}, s);
        CHECK (last[0].startBeat < 4.0);
    }
}

TEST_CASE ("Lengths: legato, a part of it, gaps and stopping at the next note", "[model][notes][noteshape]")
{
    std::vector<Note> l { note (1, 0.0, 0.25, 60), note (2, 0.0, 0.5, 64), note (3, 1.0, 1.5, 62), note (4, 2.0, 0.5, 65) };
    notes::NoteShape s;
    SECTION ("legato ends a chord together and leaves the last note")
    {
        s.untilNext = true;
        notes::shape (l, {}, s);
        CHECK (l[0].lengthBeats == 1.0);
        CHECK (l[1].lengthBeats == 1.0);
        CHECK (l[2].lengthBeats == 1.0);
        CHECK (l[3].lengthBeats == 0.5);
    }
    SECTION ("a part of the way, with a gap")
    {
        s.untilNext = true;
        s.length = 0.8;
        notes::shape (l, {}, s);
        CHECK_THAT (l[0].lengthBeats, WithinAbs (0.8, 1e-9));
        s.length = 1.0;
        s.gapBeats = 0.1;
        notes::shape (l, {}, s);
        CHECK_THAT (l[0].lengthBeats, WithinAbs (0.9, 1e-9));
    }
    SECTION ("own length")
    {
        s.length = 0.4;
        CHECK (notes::shape (l, { 4 }, s) == 1);
        CHECK_THAT (l[3].lengthBeats, WithinAbs (0.2, 1e-9));
    }
    SECTION ("stop at the next note only shortens")
    {
        s.stopAtNext = true;
        CHECK (notes::shape (l, {}, s) == 1);
        CHECK (l[2].lengthBeats == 1.0);
        CHECK (l[0].lengthBeats == 0.25);
    }
    SECTION ("one chosen note reaches the next of the others")
    {
        s.untilNext = true;
        CHECK (notes::shape (l, { 1 }, s) == 1);
        CHECK (l[0].lengthBeats == 1.0);
    }
    SECTION ("growing never runs over the same key or the pattern's end")
    {
        std::vector<Note> same { note (1, 0.0, 0.5), note (2, 0.75, 0.5) };
        s.length = 2.0;
        s.endBeat = 1.5;
        notes::shape (same, {}, s);
        CHECK (same[0].lengthBeats == 0.75);
        CHECK (same[1].lengthBeats == 0.75);
    }
    SECTION ("variation is repeatable, only shortens and never reaches zero")
    {
        s.variation = 1.0;
        s.seed = 7;
        auto again = l, other = l;
        const auto original = l;
        notes::shape (l, {}, s);
        notes::shape (again, {}, s);
        CHECK (l == again);
        s.seed = 8;
        notes::shape (other, {}, s);
        CHECK (l != other);
        for (size_t i = 0; i < l.size(); ++i)
        {
            CHECK (l[i].lengthBeats <= original[i].lengthBeats);
            CHECK (l[i].lengthBeats >= 1.0 / 64.0);
        }
    }
}

TEST_CASE ("Moving notes in time keeps their ends inside the pattern", "[model][noteshape]")
{
    notes::NoteShape s;
    s.gridBeats = 0.25;
    s.strength = 1.0;
    s.endBeat = 4.0;
    for (const double swing : { 0.5, 0.66, 0.75 })
        for (const double length : { 0.01, 0.05, 0.1, 0.4, 1.0 })
            for (double start = 2.9; start + length <= 4.0; start += 0.05)
            {
                INFO ("start " << start << " length " << length << " swing " << swing);
                std::vector<Note> l { note (1, start, length) };
                s.swing = swing;
                notes::shape (l, {}, s);
                CHECK (l[0].startBeat >= 0.0);
                CHECK (l[0].startBeat + l[0].lengthBeats <= 4.0 + 1e-9);
                CHECK (l[0].lengthBeats >= std::min (length, 1.0 / 64.0) - 1e-12);
                CHECK (l[0].lengthBeats <= length + 1e-9);
            }
    // A note that already rang past the end keeps its length.
    std::vector<Note> over { note (1, 3.55, 1.0) };
    s.swing = 0.5;
    notes::shape (over, {}, s);
    CHECK (over[0].lengthBeats == 1.0);
}

TEST_CASE ("A chord stays together at the pattern's end", "[model][noteshape]")
{
    notes::NoteShape s;
    s.endBeat = 4.0;
    for (const double grid : { 0.125, 0.25, 0.5, 1.0 })
        for (const double strength : { 0.5, 1.0 })
            for (const double swing : { 0.5, 0.75 })
                for (double start = 3.0; start < 3.95; start += 0.05)
                {
                    INFO ("grid " << grid << " strength " << strength << " swing " << swing << " start " << start);
                    s.gridBeats = grid;
                    s.strength = strength;
                    s.swing = swing;
                    std::vector<Note> l { note (1, start, 0.01), note (2, start, 0.05), note (3, start, 4.0 - start) };
                    notes::shape (l, {}, s);
                    CHECK (l[0].startBeat == l[1].startBeat);
                    CHECK (l[1].startBeat == l[2].startBeat);
                    for (const auto& n : l)
                        CHECK (n.startBeat + n.lengthBeats <= 4.0 + 1e-9);
                }
}
