#include <ms/model/Rack.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms::model;

namespace
{
    std::vector<std::string> names (const Project& p)
    {
        std::vector<std::string> out;
        for (const auto& i : p.instruments)
            out.push_back (i.name);
        return out;
    }

    Project emptyRack()
    {
        Project p;
        p.instruments.clear();
        p.patterns.clear();
        return p;
    }
}

TEST_CASE ("Clone puts a copy right after the original, with a free name and no notes", "[rack]")
{
    auto p = emptyRack();
    const auto kick = p.addInstrument ("Kick", InstrumentKind::kick);
    p.addInstrument ("Snare", InstrumentKind::snare);
    const auto pat = p.addPattern ("A");
    p.toggleStep (pat, kick, 0);
    p.findInstrument (kick)->volume = 0.5f;

    const auto a = rack::clone (p, kick);
    const auto b = rack::clone (p, kick);
    REQUIRE (a != invalidId);
    CHECK (names (p) == std::vector<std::string> { "Kick", "Kick #3", "Kick #2", "Snare" });
    CHECK (p.findInstrument (a)->volume == 0.5f);
    CHECK (p.findInstrument (b)->kind == InstrumentKind::kick);
    CHECK (p.findPattern (pat)->steps.count (a) == 0);
    CHECK (rack::clone (p, 99999) == invalidId);
}

TEST_CASE ("Move shifts the chosen block one place and stops at the edges", "[rack]")
{
    auto p = emptyRack();
    const auto a = p.addInstrument ("A", InstrumentKind::kick);
    const auto b = p.addInstrument ("B", InstrumentKind::kick);
    const auto c = p.addInstrument ("C", InstrumentKind::kick);
    p.addInstrument ("D", InstrumentKind::kick);

    CHECK (rack::move (p, { b, c }, 1));
    CHECK (names (p) == std::vector<std::string> { "A", "D", "B", "C" });
    CHECK_FALSE (rack::move (p, { b, c }, 1));   // already at the bottom
    CHECK (rack::move (p, { a }, 1));
    CHECK (names (p) == std::vector<std::string> { "D", "A", "B", "C" });
    CHECK_FALSE (rack::move (p, { p.instruments.front().id }, -1));
}

TEST_CASE ("Sort orders the rack by name, colour or type", "[rack]")
{
    auto p = emptyRack();
    const auto plug = p.addInstrument ("zeta pad", InstrumentKind::synth);
    const auto samp = p.addInstrument ("Vox", InstrumentKind::sampler);
    const auto drum = p.addInstrument ("Alpha", InstrumentKind::kick);
    p.findInstrument (plug)->colour = 0xff0000ffu;   // blue
    p.findInstrument (samp)->colour = 0xffff0000u;   // red
    p.findInstrument (drum)->colour = 0xff00ff00u;   // green

    rack::sort (p, rack::SortBy::name);
    CHECK (names (p) == std::vector<std::string> { "Alpha", "Vox", "zeta pad" });
    rack::sort (p, rack::SortBy::colour);
    CHECK (names (p) == std::vector<std::string> { "Vox", "Alpha", "zeta pad" });
    rack::sort (p, rack::SortBy::type);
    CHECK (names (p) == std::vector<std::string> { "Vox", "Alpha", "zeta pad" });
}

TEST_CASE ("Ctrl+L gives each chosen instrument its own free mixer channel", "[rack]")
{
    auto p = emptyRack();
    p.mixer.resize (1);
    const auto a = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto b = p.addInstrument ("Snare", InstrumentKind::snare);
    p.findInstrument (a)->mixerChannel = 0;
    p.findInstrument (b)->mixerChannel = 0;

    CHECK (rack::routeToFreeChannels (p, { a, b }) == 2);
    const auto ca = p.findInstrument (a)->mixerChannel;
    const auto cb = p.findInstrument (b)->mixerChannel;
    CHECK (ca > 0);
    CHECK (cb > 0);
    CHECK (ca != cb);
    CHECK (p.mixer[static_cast<size_t> (ca)].name == "Kick");
    CHECK (p.mixer[static_cast<size_t> (cb)].name == "Snare");

    // Already alone on its channel: it keeps it.
    CHECK (rack::routeToFreeChannels (p, { a }) == 0);
    CHECK (p.findInstrument (a)->mixerChannel == ca);
}

TEST_CASE ("Fill each and rotate work on steps and notes", "[rack]")
{
    auto p = emptyRack();
    const auto inst = p.addInstrument ("Hat", InstrumentKind::hat);
    const auto pat = p.addPattern ("A");
    p.findPattern (pat)->lengthSteps = 8;

    rack::fillEach (p, pat, inst, 4);
    CHECK (p.findPattern (pat)->steps[inst] == std::vector<std::uint8_t> { 100, 0, 0, 0, 100, 0, 0, 0 });

    rack::rotate (p, pat, inst, 1);
    CHECK (p.findPattern (pat)->steps[inst] == std::vector<std::uint8_t> { 0, 100, 0, 0, 0, 100, 0, 0 });
    rack::rotate (p, pat, inst, -1);
    rack::rotate (p, pat, inst, -1);
    CHECK (p.findPattern (pat)->steps[inst] == std::vector<std::uint8_t> { 0, 0, 0, 100, 0, 0, 0, 100 });

    const auto synth = p.addInstrument ("Keys", InstrumentKind::synth);
    Note n;
    n.startBeat = 0.0;
    p.addNote (pat, synth, n);
    rack::rotate (p, pat, synth, -1);   // wraps to the last step
    CHECK (p.findPattern (pat)->notes[synth].front().startBeat == p.findPattern (pat)->lengthBeats() - beatsPerStep);
}

TEST_CASE ("A sample put on a sampler names it until the user renames it", "[rack]")
{
    auto p = emptyRack();
    const auto s = p.addInstrument ("Sampler", InstrumentKind::sampler);
    const auto synth = p.addInstrument ("Keys", InstrumentKind::synth);

    CHECK (rack::fileStem ("/kits/Kick 01.wav") == "Kick 01");
    CHECK (rack::fileStem ("C:\\kits\\snare.final.aif") == "snare.final");
    CHECK (rack::fileStem ("noext") == "noext");
    CHECK (rack::fileStem (".hidden") == ".hidden");

    CHECK (rack::setSample (p, s, "/kits/Kick 01.wav"));
    CHECK (p.findInstrument (s)->sampler.file == "/kits/Kick 01.wav");
    CHECK (p.findInstrument (s)->name == "Kick 01");
    CHECK (rack::setSample (p, s, "/kits/Kick 02.wav"));
    CHECK (p.findInstrument (s)->name == "Kick 02");   // still named after its sample: follows

    p.findInstrument (s)->name = "My kick";
    CHECK (rack::setSample (p, s, "/kits/Kick 03.wav"));
    CHECK (p.findInstrument (s)->name == "My kick");   // typed name stays
    CHECK (p.findInstrument (s)->sampler.file == "/kits/Kick 03.wav");

    CHECK_FALSE (rack::setSample (p, s, "/kits/Kick 03.wav"));   // already plays it
    CHECK_FALSE (rack::setSample (p, synth, "/kits/Kick 03.wav"));
    CHECK_FALSE (rack::setSample (p, 9999, "/kits/Kick 03.wav"));
    CHECK_FALSE (rack::setSample (p, s, ""));
}
