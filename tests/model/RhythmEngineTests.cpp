#include <ms/model/RhythmEngine.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace ms::model;
namespace rh = ms::model::rhythm;

namespace
{
    std::string bitsToStr (const std::vector<bool>& b)
    {
        std::string s;
        for (bool v : b)
            s.push_back (v ? 'x' : '.');
        return s;
    }
}

TEST_CASE ("Bjorklund Euclidean rhythm generator matches classic musical patterns (ADR-0131)", "[rhythm]")
{
    // Classic tresillo E(3,8) = x..x..x.
    CHECK (bitsToStr (rh::euclidean (8, 3, 0)) == "x..x..x.");
    // Classic cinquillo E(5,8) = x.xx.xx.
    CHECK (bitsToStr (rh::euclidean (8, 5, 0)) == "x.xx.xx.");
    // Four-on-the-floor E(4,16) = x...x...x...x...
    CHECK (bitsToStr (rh::euclidean (16, 4, 0)) == "x...x...x...x...");
    // Rotation right by 2 shifts E(4,16) onto off-beat eighth notes
    CHECK (bitsToStr (rh::euclidean (16, 4, 2)) == "..x...x...x...x.");
    // Edge cases
    CHECK (bitsToStr (rh::euclidean (8, 0, 0)) == "........");
    CHECK (bitsToStr (rh::euclidean (4, 4, 0)) == "xxxx");
    CHECK (rh::euclidean (0, 3, 0).empty());
}

TEST_CASE ("Parametric rhythm generator covers all 8 styles deterministically with density and turnaround fills (ADR-0131)", "[rhythm]")
{
    REQUIRE (rh::allStyles().size() == static_cast<size_t> (rh::styleCount));
    CHECK (rh::styleById ("house") == rh::Style::house);
    CHECK (rh::styleById ("unknown") == rh::Style::popRock);

    for (const auto& info : rh::allStyles())
    {
        rh::Spec spec;
        spec.style = info.style;
        spec.bars = 2;
        spec.density = 0.6;
        spec.syncopation = 0.5;
        spec.complexity = 0.6;
        spec.turnaroundFill = true;
        spec.seed = 42;

        const auto p1 = rh::generate (spec);
        const auto p2 = rh::generate (spec);
        CHECK (p1.steps == 32);
        CHECK (p1.bars == 2);
        CHECK (p1.totalHits() >= 12);
        // Bit-exact determinism for same spec + seed
        CHECK (p1.grid.rows == p2.grid.rows);
    }

    // House always locks four-on-the-floor kick on steps 0, 4, 8, 12 of bar 1
    {
        rh::Spec s;
        s.style = rh::Style::house;
        s.bars = 2;
        s.turnaroundFill = false;
        const auto p = rh::generate (s);
        const auto* kick = p.stepsFor (grooves::Voice::kick);
        REQUIRE (kick != nullptr);
        CHECK ((*kick)[0] > 0);
        CHECK ((*kick)[4] > 0);
        CHECK ((*kick)[8] > 0);
        CHECK ((*kick)[12] > 0);
    }

    // Higher density produces strictly more hits than sparse density on Pop/Rock
    {
        rh::Spec sparse;
        sparse.style = rh::Style::popRock;
        sparse.bars = 2;
        sparse.density = 0.2;
        sparse.complexity = 0.2;
        sparse.turnaroundFill = false;

        rh::Spec busy = sparse;
        busy.density = 0.9;
        busy.complexity = 0.8;

        CHECK (rh::generate (busy).totalHits() > rh::generate (sparse).totalHits());
    }

    // Turnaround fill adds toms/snare activity in the final bar compared to turnaroundFill = false
    {
        rh::Spec noFill;
        noFill.style = rh::Style::popRock;
        noFill.bars = 4;
        noFill.complexity = 0.7;
        noFill.turnaroundFill = false;

        rh::Spec withFill = noFill;
        withFill.turnaroundFill = true;

        const auto a = rh::generate (noFill);
        const auto b = rh::generate (withFill);
        CHECK (a.hitCount (grooves::Voice::highTom) == 0);
        CHECK (b.hitCount (grooves::Voice::highTom) + b.hitCount (grooves::Voice::lowTom) > 0);
    }
}

TEST_CASE ("Bass and comping rhythm slot extractors produce sorted, pocket-locked grids (ADR-0131)", "[rhythm]")
{
    rh::Spec spec;
    spec.style = rh::Style::funk;
    spec.bars = 2;
    spec.density = 0.7;
    spec.syncopation = 0.7;
    const auto pat = rh::generate (spec);
    const double totalBeats = static_cast<double> (pat.steps) * beatsPerStep;

    const auto bass = rh::extractBassSlots (pat);
    REQUIRE_FALSE (bass.empty());
    CHECK (bass.front().startBeat == Catch::Approx (0.0));
    for (size_t i = 0; i < bass.size(); ++i)
    {
        CHECK (bass[i].startBeat >= 0.0);
        CHECK (bass[i].startBeat + bass[i].lengthBeats <= totalBeats + 1.0e-6);
        CHECK (bass[i].velocity >= 0.4f);
        if (i > 0)
            CHECK (bass[i].startBeat > bass[i - 1].startBeat);
    }

    const auto comp = rh::extractCompSlots (pat);
    REQUIRE (comp.size() >= 6);
    for (size_t i = 0; i < comp.size(); ++i)
    {
        CHECK (comp[i].startBeat >= 0.0);
        CHECK (comp[i].startBeat + comp[i].lengthBeats <= totalBeats + 1.0e-6);
        if (i > 0)
            CHECK (comp[i].startBeat > comp[i - 1].startBeat);
    }
}

TEST_CASE ("RhythmEngine applyToProject respects locked voices and makeAuditionCopy isolates preview (ADR-0131)", "[rhythm]")
{
    Project song;
    const auto patId = song.addPattern ("Main beat");
    const auto kickId = song.addInstrument ("Kick", InstrumentKind::kick);
    auto* pat = song.findPattern (patId);
    REQUIRE (pat != nullptr);
    pat->lengthSteps = 32;
    pat->steps[kickId].assign (32, 0);
    pat->steps[kickId][1] = 111;   // distinctive user-locked kick pattern on step 1 only

    rh::Spec spec;
    spec.style = rh::Style::house;
    spec.bars = 2;
    spec.swing = 0.25;
    const auto generated = rh::generate (spec);

    rh::ApplyOptions opts;
    opts.applySwing = true;
    opts.applyBpm = true;
    opts.lockedVoices.insert (grooves::Voice::kick);

    const auto res = rh::applyToProject (song, patId, generated, opts);
    CHECK (res.voicesSkippedLocked == 1);
    CHECK (res.stepsWritten > 0);
    CHECK (res.instrumentsAdded >= 2);
    CHECK (song.swing == Catch::Approx (0.25));
    CHECK (song.bpm == Catch::Approx (124.0));

    // Locked kick row stayed untouched verbatim!
    const auto& kickLane = song.findPattern (patId)->steps.at (kickId);
    CHECK (kickLane[0] == 0);
    CHECK (kickLane[1] == 111);

    // Re-applying does not duplicate instruments.
    const auto res2 = rh::applyToProject (song, patId, generated, opts);
    CHECK (res2.instrumentsAdded == 0);

    // Audition copy isolates preview from existing clips and returns exact beat length.
    auto copy = song;
    const auto t = copy.addTrack ("Old", TrackKind::midi);
    copy.addPatternClip (t, patId, 0.0);
    const double beats = rh::makeAuditionCopy (copy, generated, {}, 2);
    CHECK (beats == Catch::Approx (16.0));   // 2 bars (8 beats) x 2 repeats
    CHECK (copy.findTrack (t)->clips.front().muted);
}
