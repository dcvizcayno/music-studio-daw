#include <ms/model/Project.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms::model;

TEST_CASE ("Instruments get their own mixer channel", "[model]")
{
    Project p;
    const auto a = p.addInstrument ("A", InstrumentKind::kick);
    const auto b = p.addInstrument ("B", InstrumentKind::synth);
    CHECK (p.findInstrument (a)->mixerChannel == 1);
    CHECK (p.findInstrument (b)->mixerChannel == 2);
    CHECK (p.mixer.size() == 3);
}

TEST_CASE ("Steps toggle and notifications fire", "[model]")
{
    Project p;
    int calls = 0;
    const auto handle = p.addListener ([&calls] { ++calls; });
    const auto inst = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto pat = p.addPattern ("P");
    p.toggleStep (pat, inst, 3);
    CHECK (p.findPattern (pat)->steps[inst][3] > 0);
    p.toggleStep (pat, inst, 3);
    CHECK (p.findPattern (pat)->steps[inst][3] == 0);
    CHECK (calls == 4);
    p.removeListener (handle);
    p.toggleStep (pat, inst, 4);
    CHECK (calls == 4);
}

TEST_CASE ("The demo song has content to play", "[model]")
{
    const auto p = Project::createDemo();
    CHECK (p.tracks.size() >= 3);
    CHECK (p.patterns.size() >= 3);
    CHECK (p.contentEndBeat() >= 32.0);
}
