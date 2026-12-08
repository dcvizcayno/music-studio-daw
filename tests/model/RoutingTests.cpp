// Routing edits shared by the mixer, routing view and co-producer (ADR-0043).
#include <ms/model/Routing.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms::model;

namespace
{
    Project song()
    {
        Project p;   // master only
        p.mixer.resize (1);
        for (int i = 1; i <= 3; ++i)
        {
            MixerChannel m;
            m.name = "Track " + std::to_string (i);
            p.mixer.push_back (m);
        }
        return p;
    }
}

TEST_CASE ("Nested buses route once and loops are refused", "[routing]")
{
    auto p = song();
    const auto a = routing::addBus (p, "Bus A");
    const auto b = routing::addBus (p, "Bus B");
    REQUIRE (a == 4);
    REQUIRE (b == 5);
    CHECK (routing::setOutput (p, 1, a));
    CHECK (routing::setOutput (p, 2, a));
    CHECK (routing::setOutput (p, a, b));
    CHECK_FALSE (routing::setOutput (p, b, a));           // B -> A would loop
    CHECK_FALSE (routing::addSend (p, b, a, 1.0f));        // so would a send
    CHECK_FALSE (routing::addSend (p, 1, 1, 1.0f));        // self-send
    CHECK_FALSE (routing::setOutput (p, 1, 1));
    CHECK (p.mixer[static_cast<size_t> (b)].output == 0);  // the refused edits changed nothing
    const auto g = p.mixGraph();
    CHECK (g.hasEdge (1, a));
    CHECK (g.hasEdge (a, b));
    CHECK_FALSE (g.hasEdge (b, a));
}

TEST_CASE ("Direct and none outputs leave the graph; setting an output ends them", "[routing]")
{
    auto p = song();
    const auto bus = routing::addBus (p);
    REQUIRE (routing::setOutput (p, 1, bus));
    REQUIRE (routing::setDirectOut (p, 1, 2));
    CHECK_FALSE (p.mixGraph().hasEdge (1, bus));
    CHECK (p.canRoute (bus, 1));   // nothing flows 1 -> bus now, so bus -> 1 is fine
    REQUIRE (routing::setDirectOut (p, 1, -1));
    CHECK (p.mixer[1].directOut == -1);
    REQUIRE (routing::setOutput (p, 1, 0));
    CHECK (p.mixer[1].directOut == 0);
    CHECK_FALSE (routing::setDirectOut (p, 0, 2));   // never the master
}

TEST_CASE ("Effects buses, groups and batch sends", "[routing]")
{
    auto p = song();
    const auto fx = routing::addEffectsBus (p, "reverb", "Reverb");
    REQUIRE (fx > 0);
    CHECK (p.mixer[static_cast<size_t> (fx)].name == "Reverb bus");
    REQUIRE (p.mixer[static_cast<size_t> (fx)].effects.size() == 1);
    CHECK (p.mixer[static_cast<size_t> (fx)].effects[0].type == "reverb");
    CHECK (p.mixer[static_cast<size_t> (fx)].effects[0].params.at ("mix") == 1.0f);

    CHECK (routing::sendAll (p, { 1, 2 }, fx, 0.5f) == 2);
    CHECK (p.mixer[1].output == 0);   // sends keep the dry output
    CHECK (p.mixer[3].sends.empty()); // the unselected track is untouched
    CHECK (routing::sendAll (p, { 1 }, fx, 0.5f) == 0);   // already sending there

    const auto group = routing::routeToNewGroup (p, { 1, 2 });
    REQUIRE (group > 0);
    CHECK (p.mixer[static_cast<size_t> (group)].name == "Group 1");
    CHECK (p.mixer[1].output == group);
    CHECK (p.mixer[2].output == group);
    CHECK (p.mixer[3].output == 0);
}

TEST_CASE ("Removing a bus re-points everything and renumbers", "[routing]")
{
    auto p = song();
    const auto a = routing::addBus (p, "A");   // 4
    const auto b = routing::addBus (p, "B");   // 5
    REQUIRE (routing::setOutput (p, 1, a));
    REQUIRE (routing::setOutput (p, 2, b));
    REQUIRE (routing::addSend (p, 3, a, 0.5f));
    REQUIRE (routing::addSend (p, 3, b, 0.5f));
    p.addAutomationLane (AutomationTarget::volume, a);
    p.addAutomationLane (AutomationTarget::volume, b);
    p.tracks.push_back ({});
    p.tracks.back().mixerChannel = 2;

    REQUIRE (routing::removeChannel (p, a));
    REQUIRE (p.mixer.size() == 5);
    CHECK (p.mixer[1].output == 0);           // was A: back to the master
    CHECK (p.mixer[2].output == 4);           // B moved down
    REQUIRE (p.mixer[3].sends.size() == 1);
    CHECK (p.mixer[3].sends[0].target == 4);
    REQUIRE (p.automation.size() == 1);
    CHECK (p.automation[0].channel == 4);
    CHECK (p.tracks.back().mixerChannel == 2);

    CHECK_FALSE (routing::removeChannel (p, 2));   // a track plays through it
    CHECK_FALSE (routing::removeChannel (p, 0));
}
