#include <ms/model/NoteTools.h>

#include <algorithm>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace ms::model;
using Catch::Matchers::WithinAbs;

namespace
{
    /** An asymmetric four-note phrase with gaps (ids 1-4) and a control note (id 9). */
    std::vector<Note> phrase()
    {
        return { { 1, 0.0, 0.5, 60, 0.8f }, { 2, 1.0, 0.25, 64, 0.6f }, { 3, 1.5, 1.0, 67, 0.7f },
                 { 4, 3.0, 0.5, 72, 0.9f }, { 9, 6.0, 1.0, 48, 0.5f } };
    }
    const std::set<Id> four { 1, 2, 3, 4 };
    const Note& byId (const std::vector<Note>& l, Id id) { return *std::find_if (l.begin(), l.end(), [id] (const Note& n) { return n.id == id; }); }
}

TEST_CASE ("Transpose keeps lengths and refuses to leave the MIDI range", "[model][notes]")
{
    auto l = phrase();
    CHECK (notes::transpose (l, four, 1) == 4);
    CHECK (byId (l, 1).key == 61);
    CHECK (byId (l, 3).lengthBeats == 1.0);
    CHECK (byId (l, 9).key == 48);   // not chosen
    CHECK (notes::transpose (l, four, 12) == 4);
    CHECK (byId (l, 4).key == 85);
    CHECK (notes::transpose (l, four, 50) == -1);   // 85 + 50 > 127: nothing moves
    CHECK (byId (l, 4).key == 85);
    CHECK (byId (l, 1).key == 73);
    CHECK (notes::transpose (l, four, -73) == 4);
    CHECK (byId (l, 1).key == 0);
    CHECK (notes::transpose (l, four, -1) == -1);
}

TEST_CASE ("Reverse mirrors timing inside the span", "[model][notes]")
{
    auto l = phrase();
    CHECK (notes::reverse (l, four) == 4);
    // Span 0 .. 3.5: a note ending at e now starts at 3.5 - e.
    CHECK_THAT (byId (l, 4).startBeat, WithinAbs (0.0, 1e-12));
    CHECK_THAT (byId (l, 3).startBeat, WithinAbs (1.0, 1e-12));
    CHECK_THAT (byId (l, 2).startBeat, WithinAbs (2.25, 1e-12));
    CHECK_THAT (byId (l, 1).startBeat, WithinAbs (3.0, 1e-12));
    CHECK (byId (l, 3).lengthBeats == 1.0);
    CHECK (byId (l, 9).startBeat == 6.0);
    notes::reverse (l, four);   // twice gives the original
    CHECK_THAT (byId (l, 2).startBeat, WithinAbs (1.0, 1e-12));
}

TEST_CASE ("Legato extends notes to the next start", "[model][notes]")
{
    auto l = phrase();
    l.push_back ({ 5, 1.0, 0.25, 67, 0.6f });   // a chord with note 2
    std::set<Id> chosen { 1, 2, 3, 4, 5 };
    CHECK (notes::legato (l, chosen) == 4);
    CHECK_THAT (byId (l, 1).lengthBeats, WithinAbs (1.0, 1e-12));
    CHECK_THAT (byId (l, 2).lengthBeats, WithinAbs (0.5, 1e-12));
    CHECK_THAT (byId (l, 5).lengthBeats, WithinAbs (0.5, 1e-12));   // the chord ends together
    CHECK_THAT (byId (l, 3).lengthBeats, WithinAbs (1.5, 1e-12));
    CHECK (byId (l, 4).lengthBeats == 0.5);   // last: unchanged
    CHECK (byId (l, 9).lengthBeats == 1.0);
}

TEST_CASE ("Swing moves offbeats and keeps downbeats and order", "[model][notes]")
{
    std::vector<Note> eighths;
    for (int i = 0; i < 8; ++i)
        eighths.push_back ({ static_cast<Id> (i + 1), i * 0.5, 0.5, 60, 0.8f });
    CHECK (notes::swing (eighths, {}, 0.5, 0.5) == 0);   // neutral
    CHECK (notes::swing (eighths, {}, 0.5, 2.0 / 3.0) == 4);
    for (int i = 0; i < 8; ++i)
    {
        const auto& n = eighths[static_cast<size_t> (i)];
        if (i % 2 == 0)
            CHECK (n.startBeat == i * 0.5);
        else
            CHECK_THAT (n.startBeat, WithinAbs ((i - 1) * 0.5 + 2.0 / 3.0, 1e-9));
        if (i > 0)
            CHECK (n.startBeat > eighths[static_cast<size_t> (i - 1)].startBeat);
        CHECK (n.startBeat + n.lengthBeats <= (i / 2 + 1) * 1.0 + 1e-9);   // still ends inside its pair
    }
}

TEST_CASE ("Humanize stays inside its bounds and leaves other notes alone", "[model][notes]")
{
    auto l = phrase();
    const auto original = l;
    CHECK (notes::humanize (l, four, 0.05, 0.1f, 42) == 4);
    bool anyMoved = false;
    for (size_t i = 0; i < l.size(); ++i)
    {
        if (l[i].id == 9)
        {
            CHECK (l[i].startBeat == original[i].startBeat);
            CHECK (l[i].velocity == original[i].velocity);
            continue;
        }
        CHECK (std::abs (l[i].startBeat - original[i].startBeat) <= 0.05 + 1e-12);
        CHECK (std::abs (l[i].velocity - original[i].velocity) <= 0.1f + 1e-6f);
        CHECK (l[i].lengthBeats == original[i].lengthBeats);
        anyMoved = anyMoved || l[i].startBeat != original[i].startBeat;
    }
    CHECK (anyMoved);
    CHECK (l[0].startBeat >= 0.0);
    auto again = original;
    notes::humanize (again, four, 0.05, 0.1f, 42);
    CHECK (again[1].startBeat == l[1].startBeat);   // same seed, same result
}
