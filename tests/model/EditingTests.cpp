#include <ms/model/Editing.h>

#include <algorithm>
#include <cmath>

#include <catch2/catch_test_macros.hpp>

using namespace ms::model;

namespace
{
    /** Three tracks, each with one audio clip over bars 1-4 (beats 0-16) and a short clip at bar 6. */
    Project fixture()
    {
        Project p;
        p.bpm = 120.0;
        for (int i = 0; i < 3; ++i)
        {
            const auto t = p.addTrack ("T" + std::to_string (i + 1));
            const auto long_ = p.addAudioClip (t, "/a" + std::to_string (i) + ".wav", 0.0, 16.0);
            p.findClip (long_)->fadeInBeats = 1.0;
            p.findClip (long_)->fadeOutBeats = 1.0;
            (void) p.addAudioClip (t, "/b" + std::to_string (i) + ".wav", 20.0, 2.0);
        }
        return p;
    }

    std::vector<Clip> sorted (const Track& t)
    {
        auto c = t.clips;
        std::sort (c.begin(), c.end(), [] (const Clip& a, const Clip& b) { return a.startBeat < b.startBeat; });
        return c;
    }
}

TEST_CASE ("A range splits clips at both edges on its tracks only", "[model][editing]")
{
    auto p = fixture();
    editing::Range r { 4.0, 12.0, { p.tracks[0].id, p.tracks[1].id } };   // bars 2-4
    CHECK (editing::splitAtEdges (p, r) == 4);
    for (int i = 0; i < 2; ++i)
    {
        const auto c = sorted (p.tracks[static_cast<size_t> (i)]);
        REQUIRE (c.size() == 4);
        CHECK (c[0].endBeat() == 4.0);
        CHECK (c[1].startBeat == 4.0);
        CHECK (c[1].endBeat() == 12.0);
        CHECK (c[1].audioOffsetSeconds == 2.0);   // 4 beats at 120 BPM
        CHECK (c[1].fadeInBeats == 0.0);
        CHECK (c[0].fadeInBeats == 1.0);          // outer fades stay
    }
    CHECK (p.tracks[2].clips.size() == 2);        // the control track is untouched
}

TEST_CASE ("Deleting a range leaves a gap, or ripples later clips earlier", "[model][editing]")
{
    auto p = fixture();
    editing::Range r { 4.0, 12.0, { p.tracks[0].id, p.tracks[1].id } };

    auto gap = p;
    editing::erase (gap, r, false);
    auto c = sorted (gap.tracks[0]);
    REQUIRE (c.size() == 3);
    CHECK (c[0].endBeat() == 4.0);
    CHECK (c[1].startBeat == 12.0);
    CHECK (c[1].audioOffsetSeconds == 6.0);
    CHECK (c[2].startBeat == 20.0);

    editing::erase (p, r, true);
    c = sorted (p.tracks[0]);
    REQUIRE (c.size() == 3);
    CHECK (c[1].startBeat == 4.0);               // moved two bars earlier
    CHECK (c[2].startBeat == 12.0);
    CHECK (sorted (p.tracks[2])[1].startBeat == 20.0);   // control track keeps its place
    CHECK (c[0].id != c[1].id);
}

TEST_CASE ("A copied range pastes over the destination for its length", "[model][editing]")
{
    auto p = fixture();
    editing::Range r { 4.0, 12.0, { p.tracks[0].id, p.tracks[1].id } };
    const auto board = editing::copy (p, r);
    REQUIRE (board.rows.size() == 2);
    REQUIRE (board.rows[0].size() == 1);
    CHECK (board.rows[0][0].startBeat == 0.0);
    CHECK (board.rows[0][0].lengthBeats == 8.0);
    CHECK (board.rows[0][0].audioOffsetSeconds == 2.0);

    const auto added = editing::paste (p, board, r.tracks, 16.0);   // bar 5: over the clip at 20-22
    CHECK (added.size() == 2);
    const auto c = sorted (p.tracks[0]);
    REQUIRE (c.size() == 2);
    CHECK (c[1].startBeat == 16.0);
    CHECK (c[1].lengthBeats == 8.0);
    CHECK (c[1].audioFile == "/a0.wav");          // the short clip at 20 was replaced
    CHECK (p.tracks[2].clips.size() == 2);
}

TEST_CASE ("Ripple delete of clips, nudge, duplicate and selection helpers", "[model][editing]")
{
    auto p = fixture();
    const auto first = sorted (p.tracks[0])[0].id;
    editing::removeClips (p, { first }, true);
    REQUIRE (p.tracks[0].clips.size() == 1);
    CHECK (p.tracks[0].clips[0].startBeat == 4.0);    // 20 - 16
    CHECK (sorted (p.tracks[1])[1].startBeat == 20.0);

    const auto later = editing::clipsFrom (p, 18.0);
    CHECK (later.size() == 2);                        // tracks 2 and 3 short clips

    CHECK (editing::nudge (p, later, 1.0) == 1.0);
    CHECK (sorted (p.tracks[1])[1].startBeat == 21.0);
    CHECK (editing::nudge (p, later, -0.25) == -0.25);
    CHECK (std::abs (sorted (p.tracks[1])[1].startBeat - 20.75) < 1.0e-9);
    CHECK (editing::nudge (p, { p.tracks[0].clips[0].id }, -100.0) == -4.0);   // stops at zero

    const auto copies = editing::duplicate (p, later);
    REQUIRE (copies.size() == 2);
    CHECK (sorted (p.tracks[1]).back().startBeat == 22.75);

    CHECK (editing::tracksBetween (p, 2, 0).size() == 3);
    CHECK (editing::allClips (p).size() == 7);
}
