#include <ms/model/Guides.h>
#include <ms/model/Stage.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

using namespace ms::model;
using Catch::Matchers::WithinAbs;

namespace
{
    /** Master, then one channel per name, each with a track playing through it. */
    Project band (std::initializer_list<const char*> names)
    {
        Project p;
        p.mixer.resize (1);
        p.mixer[0].name = "Master";
        int c = 1;
        for (const auto* n : names)
        {
            MixerChannel m;
            m.name = n;
            m.volume = 1.0f;
            p.mixer.push_back (m);
            const auto t = p.addTrack (n, TrackKind::audio);
            p.findTrack (t)->mixerChannel = c++;
        }
        return p;
    }

    float db (float gain) { return 20.0f * std::log10 (gain); }
}

TEST_CASE ("Stage: a placement is pan, a level trim, a Room send and a high shelf", "[stage]")
{
    auto p = band ({ "Lead Vox", "Pad" });
    CHECK (stage::stageChannels (p) == std::vector<int> { 1, 2 });
    CHECK_FALSE (stage::isPlaced (p, 2));
    CHECK (stage::roomBus (p) == -1);

    REQUIRE (stage::place (p, 2, { -0.5f, 1.0f }));
    const auto room = stage::roomBus (p);
    REQUIRE (room == 3);
    CHECK (p.mixer[3].name == "Room bus");
    const auto& pad = p.mixer[2];
    CHECK (pad.pan == -0.5f);
    CHECK_THAT (db (pad.volume), WithinAbs (stage::levelPerDepthDb, 0.01));
    CHECK (pad.eq.highGain == stage::shelfPerDepthDb);
    REQUIRE (pad.sends.size() == 1);
    CHECK (pad.sends[0].target == room);
    CHECK_THAT (db (pad.sends[0].level), WithinAbs (stage::roomSendBackDb, 0.01));
    CHECK (stage::isPlaced (p, 2));
    CHECK (stage::stageChannels (p) == std::vector<int> { 1, 2 });   // the Room bus is not on the stage

    // Moving forward undoes the trim: depth changes are relative to where the channel was.
    REQUIRE (stage::place (p, 2, { -0.5f, 0.5f }));
    CHECK_THAT (db (p.mixer[2].volume), WithinAbs (stage::levelPerDepthDb * 0.5f, 0.01));
    CHECK (p.mixer[2].sends.size() == 1);
    CHECK_THAT (stage::placementOf (p, 2).depth, WithinAbs (0.5, 1e-6));

    // The front needs no room, and the master cannot be placed.
    REQUIRE (stage::place (p, 1, { 0.0f, 0.0f }));
    CHECK (p.mixer[1].sends.empty());
    CHECK_FALSE (stage::place (p, 0, { 0.0f, 0.0f }));
    CHECK_FALSE (stage::place (p, 99, { 0.0f, 0.0f }));
}

TEST_CASE ("Stage: suggestions by role, spread when roles repeat", "[stage]")
{
    auto p = band ({ "Kick", "Bass", "Lead vocal", "BGV 1", "BGV 2", "Pad", "Mystery" });
    CHECK (stage::suggestion (p, 7) == std::nullopt);
    const auto placed = stage::placeAll (p);
    CHECK (placed == 6);
    CHECK (stage::placementOf (p, 1).angle == 0.0f);
    CHECK (stage::placementOf (p, 2).angle == 0.0f);
    CHECK (stage::placementOf (p, 3).depth == 0.0f);
    // The two backing vocals sit on opposite sides.
    CHECK (stage::placementOf (p, 4).angle * stage::placementOf (p, 5).angle < 0.0f);
    CHECK (stage::placementOf (p, 6).depth > 0.5f);
    CHECK_FALSE (stage::isPlaced (p, 7));
    CHECK (stage::crowded (p).empty());   // centred kick and bass do not count as crowded

    REQUIRE (stage::place (p, 7, stage::placementOf (p, 4)));
    const auto crowd = stage::crowded (p);
    REQUIRE (crowd.size() == 1);
    CHECK (crowd[0].a == 4);
    CHECK (crowd[0].b == 7);
}

TEST_CASE ("Stage: a full band placed by role does not crowd itself", "[stage]")
{
    auto p = band ({ "Kick", "Snare", "Hi-hat", "Bass", "Lead vocal", "BGV 1", "BGV 2", "BGV 3", "Acoustic gtr",
                     "Electric gtr", "Piano", "Keys", "Pad", "Strings", "Brass", "Synth lead", "Pluck", "FX" });
    REQUIRE (stage::placeAll (p) == 18);
    CHECK (stage::crowded (p).empty());
}

TEST_CASE ("Stage guide checks: everything placed, a Room bus", "[stage]")
{
    auto p = band ({ "Kick", "Pad" });
    CHECK (guides::isKnownCheck ("stagePlaced"));
    CHECK (guides::isKnownCheck ("roomBus"));
    CHECK (guides::evaluate (p, "stagePlaced") == false);
    CHECK (guides::evaluate (p, "roomBus") == false);
    REQUIRE (stage::placeAll (p) == 2);
    CHECK (guides::evaluate (p, "stagePlaced") == true);
    CHECK (guides::evaluate (p, "roomBus") == true);
}
