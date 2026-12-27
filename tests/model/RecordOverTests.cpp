#include <ms/model/RecordOver.h>

#include <algorithm>
#include <map>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace ms::model;
using Catch::Matchers::WithinAbs;

namespace
{
    Clip audio (const std::string& file, double from, double to, double offset = 0.0)
    {
        Clip c;
        c.kind = ClipKind::audio;
        c.audioFile = file;
        c.startBeat = from;
        c.lengthBeats = to - from;
        c.audioOffsetSeconds = offset;
        return c;
    }

    Take take (const std::string& name, std::vector<Clip> clips)
    {
        Take t;
        t.name = name;
        t.clips = std::move (clips);
        return t;
    }

    /** The files heard at a beat, sorted. */
    std::vector<std::string> heard (const Project& song, Id track, double beat)
    {
        std::vector<std::string> out;
        for (const auto& c : song.findTrack (track)->clips)
            if (! c.muted && beat >= c.startBeat && beat < c.endBeat())
                out.push_back (c.kind == ClipKind::audio ? c.audioFile : "notes");
        std::sort (out.begin(), out.end());
        return out;
    }
    using Files = std::vector<std::string>;

    void checkSound (const Project& song, Id trackId)
    {
        const auto& t = *song.findTrack (trackId);
        for (size_t a = 0; a < t.takeGroups.size(); ++a)
        {
            for (size_t b = a + 1; b < t.takeGroups.size(); ++b)
                CHECK ((t.takeGroups[a].toBeat <= t.takeGroups[b].fromBeat || t.takeGroups[b].toBeat <= t.takeGroups[a].fromBeat));
            const auto& comp = t.takeGroups[a].comp;
            for (size_t i = 0; i < comp.size(); ++i)
            {
                CHECK (t.takeGroups[a].findTake (comp[i].takeId) != nullptr);
                if (i > 0)
                    CHECK (comp[i].fromBeat >= comp[i - 1].toBeat - 1e-9);
            }
        }
        std::map<Id, int> ids;
        for (const auto& c : t.clips)
            CHECK (++ids[c.id] == 1);
    }

    struct Song
    {
        Project p;
        Id track;
        Song() { p.bpm = 120.0; track = p.addTrack ("Vocal"); }
        void put (const std::string& file, double from, double to) { p.addAudioClip (track, file, from, to - from); }
    };
}

TEST_CASE ("The record-over setting keeps its names", "[model][recordover]")
{
    for (const auto m : { RecordOver::layer, RecordOver::tape, RecordOver::lanes })
        CHECK (recordOverFromName (recordOverName (m)) == m);
    CHECK (recordOverFromName ("") == RecordOver::layer);
}

TEST_CASE ("Tape replaces only what the recording covers", "[model][recordover]")
{
    Song s;
    s.put ("old", 0, 16);
    REQUIRE (recordTape (s.p, s.track, 4, 8, { audio ("new", 4, 8, 0.25) }));
    CHECK (heard (s.p, s.track, 2) == Files { "old" });
    CHECK (heard (s.p, s.track, 6) == Files { "new" });
    CHECK (heard (s.p, s.track, 12) == Files { "old" });
    checkSound (s.p, s.track);

    const auto& clips = s.p.findTrack (s.track)->clips;
    REQUIRE (clips.size() == 3);
    for (const auto& c : clips)
    {
        if (c.audioFile == "new")
        {
            CHECK_THAT (c.audioOffsetSeconds, WithinAbs (0.25, 1e-9));
            CHECK (c.fadeInBeats > 0.0);
            CHECK (c.fadeOutBeats > 0.0);
        }
        else if (c.startBeat > 1.0)
            CHECK_THAT (c.audioOffsetSeconds, WithinAbs (4.0, 1e-9));   // still in step with the song: 8 beats at 120
    }
    CHECK (s.p.findTrack (s.track)->takeGroups.empty());
}

TEST_CASE ("Tape leaves the other kind, and neighbours, alone", "[model][recordover]")
{
    Song s;
    const auto pattern = s.p.addPattern ("Keys");
    s.p.addPatternClip (s.track, pattern, 0.0);
    s.put ("before", 0, 4);
    s.put ("after", 8, 12);
    REQUIRE (recordTape (s.p, s.track, 4, 8, { audio ("new", 4, 8) }));
    CHECK (heard (s.p, s.track, 1) == Files { "before", "notes" });
    CHECK (heard (s.p, s.track, 6) == Files { "new" });
    CHECK (heard (s.p, s.track, 9) == Files { "after" });
    for (const auto& c : s.p.findTrack (s.track)->clips)
        CHECK (c.fadeInBeats + c.fadeOutBeats == 0.0);   // nothing was cut, so nothing is faded
}

TEST_CASE ("Tape over takes plays the recording and keeps every take", "[model][recordover]")
{
    Song s;
    const auto g = addTakes (s.p, s.track, 4, 12, { take ("Take 1", { audio ("a", 4, 12) }), take ("Take 2", { audio ("b", 4, 12) }) });
    s.put ("tail", 12, 20);
    REQUIRE (recordTape (s.p, s.track, 2, 14, { audio ("new", 2, 14) }));
    for (const double beat : { 3.0, 5.0, 11.0, 13.0 })
        CHECK (heard (s.p, s.track, beat) == Files { "new" });
    CHECK (heard (s.p, s.track, 16) == Files { "tail" });
    CHECK (findTakeGroup (s.p, s.track, g)->takes.size() == 3);

    // What rebuilding does (loading a song, swiping) must not bring the old sound back.
    rebuildComp (s.p, s.track, g);
    CHECK (heard (s.p, s.track, 8) == Files { "new" });
    checkSound (s.p, s.track);

    // Part of a group: the rest of its comp keeps playing.
    REQUIRE (recordTape (s.p, s.track, 6, 8, { audio ("fix", 6, 8) }));
    CHECK (heard (s.p, s.track, 5) == Files { "new" });
    CHECK (heard (s.p, s.track, 7) == Files { "fix" });
    CHECK (heard (s.p, s.track, 9) == Files { "new" });
}

TEST_CASE ("Lanes keep the first recording and play the new one where it was recorded", "[model][recordover]")
{
    Song s;
    s.put ("first", 0, 16);
    const auto r = recordLanes (s.p, s.track, 4, 8, { take ("Take 2", { audio ("second", 4, 8) }) });
    REQUIRE (r.groupId != invalidId);
    const auto* g = findTakeGroup (s.p, s.track, r.groupId);
    CHECK_THAT (g->fromBeat, WithinAbs (0.0, 1e-9));
    CHECK_THAT (g->toBeat, WithinAbs (16.0, 1e-9));
    REQUIRE (g->takes.size() == 2);
    CHECK (g->takes[0].name == "Original");
    CHECK (heard (s.p, s.track, 2) == Files { "first" });
    CHECK (heard (s.p, s.track, 6) == Files { "second" });
    CHECK (heard (s.p, s.track, 12) == Files { "first" });
    checkSound (s.p, s.track);

    // The original can be brought back everywhere.
    REQUIRE (setCompWhereRecorded (s.p, s.track, r.groupId, 0, 16, g->takes[0].id));
    CHECK (heard (s.p, s.track, 6) == Files { "first" });
}

TEST_CASE ("Recordings of different lengths share one set of lanes", "[model][recordover]")
{
    Song s;
    s.put ("a", 0, 8);
    const auto one = recordLanes (s.p, s.track, 6, 12, { take ("b", { audio ("b", 6, 12) }) });
    s.put ("c", 14, 20);
    const auto two = recordLanes (s.p, s.track, 10, 16, { take ("d", { audio ("d", 10, 16) }) });
    CHECK (two.groupId == one.groupId);
    CHECK (s.p.findTrack (s.track)->takeGroups.size() == 1);
    CHECK (heard (s.p, s.track, 3) == Files { "a" });
    CHECK (heard (s.p, s.track, 8) == Files { "b" });
    CHECK (heard (s.p, s.track, 13) == Files { "d" });
    CHECK (heard (s.p, s.track, 18) == Files { "c" });
    checkSound (s.p, s.track);

    // Two separate groups met by one recording become one.
    Song t;
    addTakes (t.p, t.track, 0, 4, { take ("x", { audio ("x", 0, 4) }) });
    addTakes (t.p, t.track, 8, 12, { take ("y", { audio ("y", 8, 12) }) });
    const auto r = recordLanes (t.p, t.track, 2, 10, { take ("z", { audio ("z", 2, 10) }) });
    CHECK (t.p.findTrack (t.track)->takeGroups.size() == 1);
    CHECK (findTakeGroup (t.p, t.track, r.groupId)->takes.size() == 3);
    CHECK (heard (t.p, t.track, 1) == Files { "x" });
    CHECK (heard (t.p, t.track, 6) == Files { "z" });
    CHECK (heard (t.p, t.track, 11) == Files { "y" });
    checkSound (t.p, t.track);
}

TEST_CASE ("Lanes respect comp choices, locks and saved comps", "[model][recordover]")
{
    Song s;
    const auto g = addTakes (s.p, s.track, 0, 16, { take ("1", { audio ("a", 0, 16) }), take ("2", { audio ("b", 0, 16) }) });
    const auto first = findTakeGroup (s.p, s.track, g)->takes[0].id;
    REQUIRE (setComp (s.p, s.track, g, 0, 4, first));
    const auto saved = saveAlternateComp (s.p, s.track, g, "Mine");
    REQUIRE (toggleCompLock (s.p, s.track, g, 8, 10));

    // Longer than the group: 6 to 24.
    recordLanes (s.p, s.track, 6, 24, { take ("3", { audio ("c", 6, 24) }) });
    CHECK (heard (s.p, s.track, 2) == Files { "a" });
    CHECK (heard (s.p, s.track, 5) == Files { "b" });
    CHECK (heard (s.p, s.track, 7) == Files { "c" });
    CHECK (heard (s.p, s.track, 9) == Files { "b" });    // locked
    CHECK (heard (s.p, s.track, 20) == Files { "c" });
    checkSound (s.p, s.track);

    REQUIRE (activateAlternateComp (s.p, s.track, g, saved));
    CHECK (heard (s.p, s.track, 2) == Files { "a" });
    CHECK (heard (s.p, s.track, 12) == Files { "b" });
}

TEST_CASE ("Loop passes in lanes keep the original, and a short last pass does not play", "[model][recordover]")
{
    Song s;
    s.put ("old", 0, 16);
    const auto r = recordLanes (s.p, s.track, 4, 8,
                                { take ("1", { audio ("p1", 4, 8) }), take ("2", { audio ("p2", 4, 8) }), take ("3", { audio ("p3", 4, 6) }) }, true);
    const auto* g = findTakeGroup (s.p, s.track, r.groupId);
    CHECK (g->takes.size() == 4);
    CHECK (heard (s.p, s.track, 5) == Files { "p2" });
    CHECK (heard (s.p, s.track, 7) == Files { "p2" });

    // Picking the short lane changes only what it holds; deleting it falls back to a take with sound.
    const auto shortTake = g->takes[3].id;
    REQUIRE (setCompWhereRecorded (s.p, s.track, r.groupId, 0, 16, shortTake));
    CHECK (heard (s.p, s.track, 5) == Files { "p3" });
    CHECK (heard (s.p, s.track, 7) == Files { "p2" });
    CHECK (heard (s.p, s.track, 12) == Files { "old" });
    CHECK_FALSE (setCompWhereRecorded (s.p, s.track, r.groupId, 10, 12, shortTake));
    const auto original = findTakeGroup (s.p, s.track, r.groupId)->takes[0].id;
    REQUIRE (deleteTake (s.p, s.track, r.groupId, shortTake));
    CHECK (heard (s.p, s.track, 5) == Files { "p2" });
    CHECK (heard (s.p, s.track, 12) == Files { "old" });
    REQUIRE (findTakeGroup (s.p, s.track, r.groupId)->findTake (original) != nullptr);
}

TEST_CASE ("Clips layered over a comp still sound together after a lanes recording", "[model][recordover]")
{
    Song s;
    addTakes (s.p, s.track, 0, 8, { take ("1", { audio ("lead", 0, 8) }) });
    s.put ("double", 0, 8);
    CHECK (heard (s.p, s.track, 2) == Files { "double", "lead" });
    recordLanes (s.p, s.track, 4, 6, { take ("2", { audio ("new", 4, 6) }) });
    CHECK (heard (s.p, s.track, 2) == Files { "double", "lead" });
    CHECK (heard (s.p, s.track, 5) == Files { "new" });
    checkSound (s.p, s.track);
}

TEST_CASE ("Recording audio does not silence notes that share the takes", "[model][recordover]")
{
    for (const bool tape : { true, false })
    {
        Song s;
        const auto pattern = s.p.addPattern ("Take 1");
        s.p.findPattern (pattern)->lengthSteps = 32;
        Clip notes;
        notes.patternId = pattern;
        notes.lengthBeats = 8.0;
        addTakes (s.p, s.track, 0, 8, { take ("1", { audio ("a", 0, 8), notes }) });
        if (tape)
            recordTape (s.p, s.track, 2, 6, { audio ("n", 2, 6) });
        else
            recordLanes (s.p, s.track, 2, 6, { take ("2", { audio ("n", 2, 6) }) });
        CHECK (heard (s.p, s.track, 1) == Files { "a", "notes" });
        CHECK (heard (s.p, s.track, 4) == Files { "n", "notes" });
        CHECK (heard (s.p, s.track, 7) == Files { "a", "notes" });
    }
}

TEST_CASE ("Nothing to meet, nothing to do", "[model][recordover]")
{
    Song s;
    s.put ("a", 0, 4);
    CHECK_FALSE (recordsOver (s.p, s.track, 4, 8, { audio ("n", 4, 8) }));   // touching is not overlapping
    CHECK (recordsOver (s.p, s.track, 3, 8, { audio ("n", 3, 8) }));
    s.p.findTrack (s.track)->clips[0].muted = true;
    CHECK_FALSE (recordsOver (s.p, s.track, 3, 8, { audio ("n", 3, 8) }));
    CHECK_FALSE (recordTape (s.p, s.track, 4, 4, { audio ("n", 4, 8) }));
    CHECK (recordLanes (s.p, s.track, 4, 8, {}).groupId == invalidId);
}
