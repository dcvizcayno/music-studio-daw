#include <ms/model/Grooves.h>
#include <ms/model/Groove.h>

#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <map>
#include <set>

using namespace ms::model;
using grooves::Variation;
using grooves::Voice;

namespace
{
    int stepsIn (const char* s)
    {
        int n = 0;
        for (const char* c = s; *c != 0; ++c)
            n += *c == ' ' ? 0 : 1;
        return n;
    }

    Id emptyPattern (Project& p)
    {
        return p.addPattern ("Groove");
    }
}

TEST_CASE ("Grooves: 28 in five families, every row well formed", "[grooves]")
{
    const auto& all = grooves::grooves();
    REQUIRE (all.size() == 28);
    CHECK (grooves::families() == std::vector<std::string> { "Pop & rock", "Swing & shuffle", "Latin", "Reggae", "Funk" });
    std::map<std::string, int> perFamily;
    std::set<std::string> ids;
    for (const auto& g : all)
    {
        INFO (g.id);
        ++perFamily[g.family];
        CHECK (ids.insert (g.id).second);
        CHECK (groove::isValid ({ g.numerator, g.denominator }));
        CHECK (g.bpmLow < g.bpmHigh);
        CHECK (std::strlen (g.description) > 10);
        const int len = grooves::lengthOf (g);
        CHECK (len > 0);
        CHECK (len % grooves::stepsPerBar (g) == 0);
        for (const auto* rows : { &g.a, &g.b, &g.fill })
            for (const auto& r : *rows)
            {
                const int n = stepsIn (r.steps);
                CHECK ((n == len || (n == 0 && rows != &g.a)));
                for (const char* c = r.steps; *c != 0; ++c)
                    CHECK (std::strchr ("Xxo. ", *c) != nullptr);
            }
        CHECK (! g.b.empty());
        CHECK (! g.fill.empty());
        // B and the fill really differ from A.
        const auto a = grooves::render (g, Variation::a);
        const auto b = grooves::render (g, Variation::b);
        const auto fill = grooves::render (g, Variation::fill);
        CHECK (a.rows != b.rows);
        CHECK (a.rows != fill.rows);
        CHECK (grooves::render (g, Variation::phrase).steps == len * 4);
    }
    CHECK (perFamily["Pop & rock"] == 6);
    CHECK (perFamily["Swing & shuffle"] == 5);
    CHECK (perFamily["Latin"] == 10);
    CHECK (perFamily["Reggae"] == 3);
    CHECK (perFamily["Funk"] == 4);
    CHECK (grooves::findGroove ("bossaNova") != nullptr);
    CHECK (grooves::findGroove ("nope") == nullptr);
}

TEST_CASE ("Grooves: putting one in a pattern adds what is missing and reuses it next time", "[grooves]")
{
    Project p;
    const auto pattern = emptyPattern (p);
    const auto kick = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto* money = grooves::findGroove ("money");
    REQUIRE (money != nullptr);

    const auto r = grooves::apply (p, pattern, *money, {});
    CHECK (r.instrumentsAdded == 2);   // snare and closed hat; the kick was there
    const auto* pat = p.findPattern (pattern);
    REQUIRE (pat != nullptr);
    CHECK (pat->lengthSteps == 16);
    CHECK (pat->steps.at (kick)[0] == 100);
    CHECK (pat->steps.at (kick)[8] == 100);
    CHECK (r.stepsWritten == 3 + 2 + 8);

    // Bossa nova: the cross-stick is a snare in the rim style, the ride an open hat in the ride style.
    const auto* bossa = grooves::findGroove ("bossaNova");
    grooves::Options o;
    o.variation = Variation::phrase;
    o.swung = true;
    const auto r2 = grooves::apply (p, pattern, *bossa, o);
    CHECK (r2.instrumentsAdded == 3);   // cross-stick, ride, pedal hat
    bool rim = false, ride = false;
    for (const auto& i : p.instruments)
    {
        rim = rim || (i.name == "Cross-stick" && i.kind == InstrumentKind::snare && i.preset == "rim");
        ride = ride || (i.name == "Ride" && i.kind == InstrumentKind::openHat && i.preset == "ride");
    }
    CHECK (rim);
    CHECK (ride);
    CHECK (p.findPattern (pattern)->lengthSteps == 64);
    CHECK (p.swing >= 0.5);
    for (const auto& [inst, lane] : p.findPattern (pattern)->steps)
        CHECK (lane.size() == 64);

    // The same groove again adds nothing.
    CHECK (grooves::apply (p, pattern, *bossa, o).instrumentsAdded == 0);
}

TEST_CASE ("Grooves: triplet grooves set the pattern's time signature; samples and humanise", "[grooves]")
{
    Project p;
    const auto pattern = emptyPattern (p);
    const auto* shuffle = grooves::findGroove ("texasShuffle");
    REQUIRE (grooves::isTriplet (*shuffle));
    grooves::Options o;
    o.swung = true;   // ignored: the triplets already swing
    o.sampleFor = [] (Voice v) { return v == Voice::ride ? std::string ("/samples/Ride 1.wav") : std::string(); };
    const auto r = grooves::apply (p, pattern, *shuffle, o);
    const auto* pat = p.findPattern (pattern);
    CHECK (pat->timeSigNumerator == 12);
    CHECK (pat->timeSigDenominator == 8);
    CHECK (pat->lengthSteps == 24);
    CHECK (p.swing == 0.0);
    REQUIRE (r.samplesUsed.size() == 1);
    bool sampler = false;
    for (const auto& i : p.instruments)
        sampler = sampler || (i.kind == InstrumentKind::sampler && i.sampler.file == "/samples/Ride 1.wav");
    CHECK (sampler);

    // Back to 4/4 with humanise: velocities vary, stay in range and repeat for the same seed.
    const auto* funk = grooves::findGroove ("fatback");
    grooves::Options h;
    h.humanise = 1.0;
    h.seed = 7;
    (void) grooves::apply (p, pattern, *funk, h);
    CHECK (p.findPattern (pattern)->timeSigNumerator == 0);
    const auto first = p.findPattern (pattern)->steps;
    std::set<int> values;
    for (const auto& [inst, lane] : first)
        for (auto v : lane)
            if (v > 0)
                values.insert (v);
    CHECK (values.size() > 4);
    (void) grooves::apply (p, pattern, *funk, h);
    CHECK (p.findPattern (pattern)->steps == first);
}

TEST_CASE ("Grooves: an audition copy plays only the groove, twice from the start", "[grooves]")
{
    Project song;
    const auto existing = song.addPattern ("Verse");
    const auto track = song.addTrack ("Drums", TrackKind::midi);
    (void) song.addPatternClip (track, existing, 8.0);
    const auto tracksBefore = song.tracks.size();

    auto copy = song;
    const auto* money = grooves::findGroove ("money");
    REQUIRE (money != nullptr);
    const auto beats = grooves::makeAudition (copy, *money, {}, 2);
    CHECK (beats == 8.0);   // one 4/4 bar, twice
    REQUIRE (copy.tracks.size() == tracksBefore + 1);
    for (const auto& c : copy.findTrack (track)->clips)
        CHECK (c.muted);
    const auto& added = copy.tracks.back();
    REQUIRE (added.clips.size() == 2);
    CHECK (added.clips[0].startBeat == 0.0);
    CHECK (added.clips[1].startBeat == 4.0);
    CHECK_FALSE (added.clips[0].muted);
    const auto* pattern = copy.findPattern (added.clips[0].patternId);
    REQUIRE (pattern != nullptr);
    CHECK_FALSE (pattern->steps.empty());
    // The real song is untouched.
    CHECK (song.tracks.size() == tracksBefore);
    CHECK_FALSE (song.findTrack (track)->clips.front().muted);
}
