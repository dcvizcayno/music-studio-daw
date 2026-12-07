#include <ms/model/Takes.h>

#include <algorithm>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace ms::model;
using Catch::Matchers::WithinAbs;

namespace
{
    Take audioTake (const std::string& file, double from, double to, double offset)
    {
        Take t;
        t.name = file;
        Clip c;
        c.kind = ClipKind::audio;
        c.audioFile = file;
        c.startBeat = from;
        c.lengthBeats = to - from;
        c.audioOffsetSeconds = offset;
        t.clips.push_back (c);
        return t;
    }

    std::vector<const Clip*> compClips (Project& song, Id track)
    {
        std::vector<const Clip*> out;
        for (const auto& c : song.findTrack (track)->clips)
            if (c.takeGroup != invalidId)
                out.push_back (&c);
        std::sort (out.begin(), out.end(), [] (auto* a, auto* b) { return a->startBeat < b->startBeat; });
        return out;
    }
}

TEST_CASE ("Takes form a group whose comp plays the newest take", "[model][takes]")
{
    Project song;
    song.bpm = 120.0;
    const auto track = song.addTrack ("Vocals");

    // Three loop passes over bars 2 to 3 (beats 4 to 12), one long file.
    std::vector<Take> takes { audioTake ("v.wav", 4, 12, 0.0), audioTake ("v.wav", 4, 12, 4.0), audioTake ("v.wav", 4, 12, 8.0) };
    const auto group = addTakes (song, track, 4.0, 12.0, takes);
    REQUIRE (group != invalidId);
    auto* g = findTakeGroup (song, track, group);
    REQUIRE (g->takes.size() == 3);
    REQUIRE (g->comp.size() == 1);
    CHECK (g->comp[0].takeId == g->takes[2].id);

    auto clips = compClips (song, track);
    REQUIRE (clips.size() == 1);
    CHECK_THAT (clips[0]->audioOffsetSeconds, WithinAbs (8.0, 1e-9));

    // Recording the same range again adds a take to the same group.
    CHECK (addTakes (song, track, 4.0, 12.0, { audioTake ("w.wav", 4, 12, 0.0) }) == group);
    CHECK (findTakeGroup (song, track, group)->takes.size() == 4);
    CHECK (song.findTrack (track)->takeGroups.size() == 1);
}

TEST_CASE ("Swipe comping picks a take for a range, with short fades at the joins", "[model][takes]")
{
    Project song;
    song.bpm = 120.0;
    const auto track = song.addTrack ("Vocals");
    const auto group = addTakes (song, track, 4.0, 12.0,
                                 { audioTake ("v.wav", 4, 12, 0.0), audioTake ("v.wav", 4, 12, 4.0) });
    const auto first = findTakeGroup (song, track, group)->takes[0].id;

    // Beats 6 to 8 from take 1, the rest stays on take 2.
    REQUIRE (setComp (song, track, group, 6.0, 8.0, first));
    const auto* g = findTakeGroup (song, track, group);
    REQUIRE (g->comp.size() == 3);

    auto clips = compClips (song, track);
    REQUIRE (clips.size() == 3);
    CHECK_THAT (clips[0]->endBeat(), WithinAbs (6.0, 1e-9));
    CHECK_THAT (clips[1]->startBeat, WithinAbs (6.0, 1e-9));
    CHECK_THAT (clips[1]->audioOffsetSeconds, WithinAbs (1.0, 1e-9));   // take 1, 2 beats in at 120 BPM
    CHECK_THAT (clips[2]->audioOffsetSeconds, WithinAbs (4.0 + 2.0, 1e-9));
    CHECK (clips[1]->fadeInBeats > 0.0);
    CHECK (clips[1]->fadeOutBeats > 0.0);
    CHECK (clips[0]->fadeInBeats == 0.0);    // the group's outer edges keep their own fades
    CHECK (clips[2]->fadeOutBeats == 0.0);

    // Swiping take 2 back over the same range merges everything into one segment again.
    REQUIRE (setComp (song, track, group, 5.0, 9.0, findTakeGroup (song, track, group)->takes[1].id));
    CHECK (findTakeGroup (song, track, group)->comp.size() == 1);
    CHECK (compClips (song, track).size() == 1);

    // Outside the group or an unknown take: refused.
    CHECK_FALSE (setComp (song, track, group, 20.0, 24.0, first));
    CHECK_FALSE (setComp (song, track, group, 6.0, 8.0, 999999));
}

TEST_CASE ("Pattern takes are cut by moving the pattern offset", "[model][takes]")
{
    Project song;
    const auto track = song.addTrack ("Keys");
    const auto pattern = song.addPattern ("Take 1");
    song.findPattern (pattern)->lengthSteps = 32;   // 8 beats
    Take t;
    Clip c;
    c.patternId = pattern;
    c.startBeat = 0.0;
    c.lengthBeats = 8.0;
    t.clips.push_back (c);
    const auto part = clipPart (song, c, 3.0, 5.0);
    REQUIRE (part.has_value());
    CHECK_THAT (part->startBeat, WithinAbs (3.0, 1e-9));
    CHECK_THAT (part->lengthBeats, WithinAbs (2.0, 1e-9));
    CHECK_THAT (part->patternOffsetBeats, WithinAbs (3.0, 1e-9));
    CHECK_FALSE (clipPart (song, c, 8.0, 12.0).has_value());
}

TEST_CASE ("Deleting and flattening takes", "[model][takes]")
{
    Project song;
    const auto track = song.addTrack ("Vocals");
    const auto group = addTakes (song, track, 0.0, 8.0, { audioTake ("a.wav", 0, 8, 0.0), audioTake ("b.wav", 0, 8, 0.0) });
    const auto newest = findTakeGroup (song, track, group)->takes[1].id;

    // Deleting the take that plays hands its part to the newest remaining take.
    REQUIRE (deleteTake (song, track, group, newest));
    auto clips = compClips (song, track);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0]->audioFile == "a.wav");

    // Flatten: the comp stays as ordinary clips, the takes go.
    REQUIRE (flattenTakes (song, track, group));
    CHECK (song.findTrack (track)->takeGroups.empty());
    REQUIRE (song.findTrack (track)->clips.size() == 1);
    CHECK (song.findTrack (track)->clips[0].takeGroup == invalidId);

    // Deleting the last take removes the group and what it played.
    const auto again = addTakes (song, track, 8.0, 16.0, { audioTake ("c.wav", 8, 16, 0.0) });
    REQUIRE (deleteTake (song, track, again, findTakeGroup (song, track, again)->takes[0].id));
    CHECK (song.findTrack (track)->takeGroups.empty());
    CHECK (song.findTrack (track)->clips.size() == 1);
}

TEST_CASE ("A short last pass does not replace the full pass before it", "[model][takes]")
{
    Project song;
    song.bpm = 120.0;
    const auto track = song.addTrack ("Vocals");
    // Passes "one" and "two" fill bars 2 to 3; "three" stops half way.
    std::vector<Take> takes { audioTake ("v.wav", 4, 12, 0.0), audioTake ("v.wav", 4, 12, 4.0), audioTake ("v.wav", 4, 8, 8.0) };
    const auto group = addTakes (song, track, 4.0, 12.0, takes, true);
    const auto* g = findTakeGroup (song, track, group);
    REQUIRE (g != nullptr);
    REQUIRE (g->takes.size() == 3);   // every pass stays available
    REQUIRE (g->comp.size() == 1);
    CHECK (g->comp[0].takeId == g->takes[1].id);   // pass two plays
    const auto clips = compClips (song, track);
    REQUIRE (clips.size() == 1);
    CHECK_THAT (clips[0]->audioOffsetSeconds, WithinAbs (4.0, 1e-9));

    // A single short pass still plays: there is nothing better.
    Project solo;
    const auto t2 = solo.addTrack ("Gtr");
    const auto g2 = addTakes (solo, t2, 4.0, 12.0, { audioTake ("g.wav", 4, 6, 0.0) }, true);
    CHECK (findTakeGroup (solo, t2, g2)->comp[0].takeId == findTakeGroup (solo, t2, g2)->takes[0].id);
}

TEST_CASE ("Unused takes can be listed and deleted", "[model][takes]")
{
    Project song;
    song.bpm = 120.0;
    const auto track = song.addTrack ("Vocals");
    const auto group = addTakes (song, track, 4.0, 12.0,
                                 { audioTake ("v.wav", 4, 12, 0.0), audioTake ("v.wav", 4, 12, 4.0), audioTake ("v.wav", 4, 12, 8.0) });
    auto* g = findTakeGroup (song, track, group);
    const auto first = g->takes[0].id, second = g->takes[1].id, third = g->takes[2].id;
    REQUIRE (setComp (song, track, group, 4.0, 8.0, first));   // take 1 then take 3
    g = findTakeGroup (song, track, group);
    const auto unused = unusedTakes (*g);
    REQUIRE (unused.size() == 1);
    CHECK (unused[0] == second);

    CHECK (deleteUnusedTakes (song, track, group) == 1);
    g = findTakeGroup (song, track, group);
    REQUIRE (g->takes.size() == 2);
    CHECK (g->findTake (second) == nullptr);
    REQUIRE (g->comp.size() == 2);   // the comp is untouched
    CHECK (g->comp[0].takeId == first);
    CHECK (g->comp[1].takeId == third);
    CHECK (compClips (song, track).size() == 2);
    CHECK (deleteUnusedTakes (song, track, group) == 0);
}
