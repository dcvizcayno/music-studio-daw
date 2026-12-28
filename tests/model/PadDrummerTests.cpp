#include <ms/model/PadDrummer.h>
#include <ms/model/Project.h>
#include <ms/model/Routing.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <set>

using namespace ms;
namespace dr = ms::model::drummer;

TEST_CASE ("Mr Drummer: every starter kit is complete and its notes are unique", "[drummer]")
{
    REQUIRE (dr::kitPresets().size() >= 8);
    for (const auto& preset : dr::kitPresets())
    {
        INFO (preset.id);
        const auto kit = dr::makeKit (preset.id);
        CHECK (kit.preset == preset.id);
        REQUIRE (kit.pads.size() == static_cast<size_t> (dr::padCount));
        const auto notes = dr::notesOf (kit);
        CHECK (std::set<int> (notes.begin(), notes.end()).size() == notes.size());
        for (const auto& p : kit.pads)
        {
            INFO (p.name);
            CHECK (p.note >= 0);
            CHECK (p.note <= 127);
            CHECK (p.colour < dr::colourCount);
            for (const auto& l : p.layers)
            {
                INFO (l.sound);
                dr::FactorySound sound;
                CHECK (dr::parseFactorySound (l.sound, sound));
            }
            // Every velocity sounds: the layers leave no gap.
            if (! p.layers.empty())
                for (int v = 1; v <= 127; ++v)
                    if (dr::layersAt (p, v).empty())
                        FAIL_CHECK ("no layer at velocity " << v);
        }
        auto clean = kit;
        dr::sanitise (clean);
        CHECK (clean == kit);
    }
}

TEST_CASE ("Mr Drummer: the studio kit opens with the requested pads", "[drummer]")
{
    const auto kit = dr::makeKit ("studio");
    const std::vector<std::string> parts { "sideStick", "kick", "closedHat", "tambourine", "snare", "snare2", "openHat", "pedalHat" };
    for (size_t i = 0; i < parts.size(); ++i)
        CHECK (kit.pads[i].part == parts[i]);
    CHECK (kit.pads[0].note == 37);
    REQUIRE (kit.pads[0].layers.size() == 4);
    CHECK (kit.pads[0].layers[0].highVelocity == 83);
    CHECK (kit.pads[0].layers[1].lowVelocity == 84);
    CHECK (kit.pads[0].layers[2].lowVelocity == 106);
    CHECK (kit.pads[0].layers[3].lowVelocity == 122);
    // A closed hat stops an open one.
    CHECK (kit.pads[2].cut > 0);
    CHECK (kit.pads[6].cutBy == kit.pads[2].cut);
}

TEST_CASE ("Mr Drummer: pad note layouts match the controllers", "[drummer]")
{
    for (const auto& l : dr::noteLayouts())
    {
        INFO (l.id);
        const auto notes = dr::layoutNotes (l.id);
        CHECK (notes.size() == static_cast<size_t> (dr::padCount));
        CHECK (std::set<int> (notes.begin(), notes.end()).size() == notes.size());
    }
    const auto mpc = dr::layoutNotes ("mpc");
    CHECK (std::vector<int> (mpc.begin(), mpc.begin() + 8) == std::vector<int> { 37, 36, 42, 82, 40, 38, 46, 44 });
    const auto up = dr::layoutNotes ("chromatic");
    for (int i = 0; i < 16; ++i)
        CHECK (up[static_cast<size_t> (i)] == 36 + i);
    CHECK (dr::layoutNotes ("nothing").empty());
}

TEST_CASE ("Mr Drummer: learned notes leave every pad its own note", "[drummer]")
{
    const auto kit = dr::makeKit ("studio");
    const auto before = dr::notesOf (kit);
    // Eight pads sending notes that other pads already use.
    const std::vector<int> taps { before[9], before[8], before[20], 100, 101, before[0], before[1], 102 };
    const auto after = dr::learnNotes (kit, 0, taps);
    REQUIRE (after.size() == before.size());
    for (size_t i = 0; i < taps.size(); ++i)
        CHECK (after[i] == taps[i]);
    CHECK (std::set<int> (after.begin(), after.end()).size() == after.size());

    // One pad taking another's note is a swap.
    const auto swapped = dr::learnNotes (kit, 3, { before[7] });
    CHECK (swapped[3] == before[7]);
    CHECK (swapped[7] == before[3]);
}

TEST_CASE ("Mr Drummer: changing pad notes moves the written beat along", "[drummer]")
{
    model::Project song;
    const auto id = song.addInstrument ("Mr Drummer", model::InstrumentKind::drummer);
    const auto pattern = song.addPattern ("Beat");
    int steps = 0;
    const auto* beat = &dr::beats().front();
    const auto hits = dr::hitsOf (*beat, steps);
    REQUIRE (dr::writeHits (song, pattern, id, hits, steps) > 0);
    const auto padsHit = [&]
    {
        std::vector<int> out;
        for (const auto& n : song.findPattern (pattern)->notes[id])
            out.push_back (dr::padForNote (*song.findInstrument (id)->drummer, n.key));
        return out;
    };
    const auto before = padsHit();
    CHECK (std::find (before.begin(), before.end(), -1) == before.end());
    CHECK (dr::setPadNotes (song, id, dr::layoutNotes ("chromatic")) > 0);
    CHECK (padsHit() == before);
    CHECK (dr::setPadNotes (song, id, dr::layoutNotes ("mpc")) > 0);
    CHECK (padsHit() == before);
}

TEST_CASE ("Mr Drummer: every starter beat plays on every sounding kit", "[drummer]")
{
    for (const auto& preset : dr::kitPresets())
    {
        if (std::string (preset.id) == "empty")
            continue;
        for (const auto& beat : dr::beats())
        {
            INFO (preset.id << " / " << beat.id);
            for (const auto& row : beat.rows)
                CHECK (dr::padForPart (dr::makeKit (preset.id), row.part) >= 0);
            int steps = 0;
            const auto hits = dr::hitsOf (beat, steps);
            CHECK (steps % 16 == 0);
            CHECK_FALSE (hits.empty());
        }
    }
}

TEST_CASE ("Mr Drummer: velocity layers move together when locked", "[drummer]")
{
    dr::Pad pad;
    dr::addSamples (pad, { "a.wav", "b.wav", "c.wav" }, false);
    REQUIRE (pad.layers.size() == 3);
    dr::spreadEven (pad);
    CHECK (pad.layers.front().lowVelocity == 1);
    CHECK (pad.layers.back().highVelocity == 127);
    pad.lockLayers = true;
    dr::setLayerRange (pad, 1, 60, 70);
    CHECK (pad.layers[0].highVelocity == 59);
    CHECK (pad.layers[2].lowVelocity == 71);
    pad.lockLayers = false;
    dr::setLayerRange (pad, 1, 1, 127);
    CHECK (pad.layers[0].highVelocity == 59);
    CHECK (dr::layersAt (pad, 100).size() == 2);
}

TEST_CASE ("Mr Drummer: a damaged kit is repaired", "[drummer]")
{
    dr::Kit kit;
    kit.pads.resize (50);
    kit.pads[0].note = 900;
    kit.pads[0].volume = std::nanf ("");
    kit.pads[0].colour = -4;
    kit.pads[0].layers.resize (40);
    kit.pads[0].layers[0] = { "x.wav", {}, -3.0f, 9.0f, 99.0f, false, 120, 4 };
    dr::sanitise (kit);
    REQUIRE (kit.pads.size() == static_cast<size_t> (dr::padCount));
    const auto& p = kit.pads[0];
    CHECK (p.note <= 127);
    CHECK (std::isfinite (p.volume));
    CHECK (p.colour >= 0);
    CHECK (p.layers.size() <= static_cast<size_t> (dr::maxLayers));
    for (const auto& l : p.layers)
        CHECK (l.lowVelocity <= l.highVelocity);
}

TEST_CASE ("Mr Drummer: pads follow their mixer channel when one is removed", "[drummer][routing]")
{
    model::Project song;
    const auto id = song.addInstrument ("Mr Drummer", model::InstrumentKind::drummer);
    while (song.mixer.size() < 6)
        song.mixer.push_back ({});
    auto& pads = song.findInstrument (id)->drummer->pads;
    pads[0].output = 5;
    pads[1].output = 3;
    CHECK_FALSE (model::routing::removeChannel (song, 3));   // a pad plays through it
    const auto unused = song.findInstrument (id)->mixerChannel == 2 ? 4 : 2;
    REQUIRE (model::routing::removeChannel (song, unused));
    CHECK (song.findInstrument (id)->drummer->pads[0].output == 4);
    CHECK (song.findInstrument (id)->drummer->pads[1].output == (unused == 2 ? 2 : 3));
}

TEST_CASE ("Mr Drummer: beats follow drums that move to other pads", "[drummer]")
{
    model::Project song;
    const auto id = song.addInstrument ("Mr Drummer", model::InstrumentKind::drummer);
    const auto pattern = song.addPattern ("Beat");
    const auto kit = [&]() -> dr::Kit& { return *song.findInstrument (id)->drummer; };
    REQUIRE (dr::setPadNotes (song, id, dr::layoutNotes ("chromatic")) == 0);
    int steps = 0;
    const auto hits = dr::hitsOf (dr::beats().front(), steps);
    REQUIRE (dr::writeHits (song, pattern, id, hits, steps) > 0);
    const auto drumsHit = [&]
    {
        std::vector<std::string> out;
        for (const auto& n : song.findPattern (pattern)->notes[id])
            out.push_back (kit().pads[static_cast<size_t> (dr::padForNote (kit(), n.key))].part);
        return out;
    };
    const auto before = drumsHit();
    REQUIRE (std::find (before.begin(), before.end(), "kick") != before.end());
    const auto notes = dr::notesOf (kit());
    REQUIRE (kit().pads[0].part == "sideStick");
    REQUIRE (kit().pads[1].part == "kick");
    kit().pads[1].output = 3;

    // The drums trade places, the pads keep their notes, and the beat keeps its drums.
    CHECK (dr::swapPads (song, id, 0, 1) > 0);
    CHECK (kit().pads[0].part == "kick");
    CHECK (kit().pads[0].output == 3);
    CHECK (kit().pads[1].part == "sideStick");
    CHECK (dr::notesOf (kit()) == notes);
    CHECK (drumsHit() == before);

    // Another starter kit keeps the user's arrangement.
    dr::changeSounds (kit(), dr::makeKit ("hiphop"));
    CHECK (kit().pads[0].name == "Sub Kick");
    CHECK (kit().pads[1].name == "Rim");
    dr::changeSounds (kit(), dr::makeKit ("room"));
    CHECK (kit().pads[0].name == "Kick Drum");
    CHECK (kit().pads[0].output == 3);
    CHECK (kit().pads[2].name == dr::makeKit ("room").pads[2].name);
    CHECK (dr::notesOf (kit()) == notes);
    CHECK (drumsHit() == before);

    // A saved kit brings its own arrangement, and the beat follows.
    CHECK (dr::loadKit (song, id, dr::makeKit ("jazz")) > 0);
    CHECK (kit().pads[1].part == "kick");
    CHECK (kit().pads[1].output == 3);
    CHECK (dr::notesOf (kit()) == notes);
    CHECK (drumsHit() == before);

    CHECK (dr::swapPads (song, id, 4, 4) == 0);
    CHECK (dr::swapPads (song, id, -1, 4) == 0);
    CHECK (dr::swapPads (song, id, 4, dr::padCount) == 0);
}

TEST_CASE ("Mr Drummer: a starter kit loads as it is when no pad was moved", "[drummer]")
{
    for (const auto& from : dr::kitPresets())
        for (const auto& to : dr::kitPresets())
        {
            CAPTURE (from.id, to.id);
            auto kit = dr::makeKit (from.id);
            dr::changeSounds (kit, dr::makeKit (to.id));
            CHECK (kit == dr::makeKit (to.id));
        }
}
