#include <ms/model/Controls.h>
#include <ms/model/Recording.h>
#include <cmath>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace ms::model;
using Catch::Matchers::WithinAbs;

TEST_CASE ("Controller values convert to and from MIDI", "[model][controls]")
{
    std::uint8_t s = 0, d1 = 0, d2 = 0;
    controlToMidi (pitchBendLane, 0.5f, s, d1, d2);
    CHECK (s == 0xe0);
    CHECK ((d2 << 7 | d1) == 8192);   // centre (rounded from 8191.5)
    controlToMidi (pitchBendLane, 1.0f, s, d1, d2);
    CHECK ((d2 << 7 | d1) == 16383);
    controlToMidi (64, 1.0f, s, d1, d2);
    CHECK (s == 0xb0);
    CHECK (d1 == 64);
    CHECK (d2 == 127);

    int lane = -1;
    float value = -1.0f;
    REQUIRE (midiToControl (0xb3, 1, 64, lane, value));   // any channel
    CHECK (lane == 1);
    CHECK_THAT (value, WithinAbs (64.0 / 127.0, 1e-6));
    REQUIRE (midiToControl (0xe0, 0, 64, lane, value));
    CHECK (lane == pitchBendLane);
    CHECK_THAT (value, WithinAbs (8192.0 / 16383.0, 1e-6));
    CHECK_FALSE (midiToControl (0xb0, 123, 0, lane, value));   // all notes off is not a controller
    CHECK_FALSE (midiToControl (0x90, 60, 100, lane, value));

    CHECK (controllerName (1) == "Mod wheel (CC 1)");
    CHECK (controllerName (pitchBendLane) == "Pitch bend");
    CHECK (controllerName (20) == "CC 20");
    CHECK (controllerDefault (pitchBendLane) == 0.5f);
    CHECK (controllerDefault (11) == 1.0f);
    CHECK (controllerDefault (1) == 0.0f);
    CHECK (isSwitchController (64));
    CHECK_FALSE (isSwitchController (1));
}

TEST_CASE ("Controller lanes hold values, draw lines and replace ranges", "[model][controls]")
{
    std::vector<ControlPoint> lane;
    CHECK (controlValueAt (lane, 1.0, 0.25f) == 0.25f);   // empty: the fallback

    replaceControlRange (lane, 0.0, 4.0, controlLine (0.0, 0.0f, 2.0, 1.0f, 0.5));
    REQUIRE (lane.size() == 5);   // 0, 0.5, 1, 1.5 and the end point at 2
    CHECK_THAT (lane[2].value, WithinAbs (0.5, 1e-6));
    CHECK_THAT (lane.back().beat, WithinAbs (2.0, 1e-9));
    CHECK (lane.back().value == 1.0f);
    CHECK (controlValueAt (lane, 1.2, 0.0f) == lane[2].value);   // held until the next point
    CHECK (controlValueAt (lane, 9.0, 0.0f) == 1.0f);

    // A line drawn right to left is the same line.
    const auto back = controlLine (2.0, 1.0f, 0.0, 0.0f, 0.5);
    CHECK (back.front().beat == 0.0);
    CHECK (back.back().value == 1.0f);

    // Replacing a range removes what was inside it and keeps the rest sorted.
    replaceControlRange (lane, 1.0, 1.75, { { 1.25, 0.9f } });
    REQUIRE (lane.size() == 4);
    CHECK (lane[2].beat == 1.25);
    CHECK (lane[2].value == 0.9f);
    CHECK (lane[3].beat == 2.0);

    // A point at an existing position replaces it, and repeats thin out.
    replaceControlRange (lane, 3.0, 3.0, { { 2.0, 0.9f } });
    CHECK (lane.size() == 4);
    CHECK (simplifyControls (lane) == 1);   // 2.0 now repeats 1.25's value
    CHECK (lane.size() == 3);

    // Values stay in 0..1, positions at or after 0.
    replaceControlRange (lane, 0.0, 10.0, { { -1.0, 3.0f } });
    REQUIRE (lane.size() == 1);
    CHECK (lane[0].beat == 0.0);
    CHECK (lane[0].value == 1.0f);
}

TEST_CASE ("Recorded controllers land in the take's patterns", "[model][controls][recording]")
{
    Project song;
    song.tracks.clear();
    song.patterns.clear();
    const auto track = song.addTrack ("Keys");
    const auto inst = song.addInstrument ("Keys", InstrumentKind::synth);

    // Notes in bar 2 (beats 4..8); the mod wheel moves before, during and after them.
    std::vector<MidiEventAt> events {
        { 2.0, 0xb0, 1, 100 },   // before the take: becomes its starting value
        { 4.0, 0x90, 60, 100 },
        { 5.0, 0xb0, 1, 20 },
        { 5.5, 0xe0, 0, 96 },    // pitch bend up
        { 6.0, 0x80, 60, 0 },
        { 6.0, 0xb0, 1, 20 },    // a repeat: thinned
        { 7.0, 0xb0, 123, 0 },   // all notes off: not a controller
        { 20.0, 0xb0, 1, 0 },    // after the take: dropped
    };
    const auto notes = pairNotes (events, 8.0);
    const auto take = addRecordedTake (song, track, inst, notes, 4.0, 8.0, "Take 1");
    REQUIRE (take.clips.size() == 1);
    const auto controls = controlsFrom (events);
    CHECK (controls.size() == 5);

    CHECK (addRecordedControls (song, take, inst, controls) == 3);
    const auto* pattern = song.findPattern (take.patterns.front());
    const auto& mod = pattern->controls.at (inst).at (1);
    REQUIRE (mod.size() == 2);
    CHECK (mod[0].beat == 0.0);   // the value in force when the clip starts
    CHECK_THAT (mod[0].value, WithinAbs (100.0 / 127.0, 1e-6));
    CHECK (mod[1].beat == 1.0);
    const auto& bend = pattern->controls.at (inst).at (pitchBendLane);
    REQUIRE (bend.size() == 1);
    CHECK (bend[0].beat == 1.5);
    CHECK (bend[0].value > 0.5f);
}

TEST_CASE ("Loop-recorded controllers split by pass", "[model][controls][recording]")
{
    std::vector<MidiEventAt> events {
        { 4.5, 0xb0, 64, 127, 0 },
        { 7.9, 0xb0, 64, 0, 0 },
        { 8.2, 0xb0, 1, 50, 0 },    // stamped past the range end: the next pass
        { 5.0, 0xe0, 0, 64, 1 },
    };
    const auto passes = controlsByPass (events, 4.0, 8.0);
    REQUIRE (passes.size() == 2);
    CHECK (passes.at (0).size() == 2);
    REQUIRE (passes.at (1).size() == 2);
    CHECK_THAT (passes.at (1)[0].beat, WithinAbs (4.2, 1e-9));
    CHECK (passes.at (1)[1].lane == pitchBendLane);
}

TEST_CASE ("Program changes are a controller lane", "[model][controls]")
{
    std::uint8_t status = 0, d1 = 0, d2 = 0;
    controlToMidi (programLane, 48.0f / 127.0f, status, d1, d2);
    CHECK (status == 0xc0);
    CHECK (d1 == 48);
    int lane = -1;
    float value = 0.0f;
    REQUIRE (midiToControl (0xc5, 73, 0, lane, value));
    CHECK (lane == programLane);
    CHECK (std::lround (value * 127.0f) == 73);
    CHECK (controllerName (programLane) == "Program change");

    Project p;
    const auto inst = p.addInstrument ("GM", InstrumentKind::soundfont);
    const auto pat = p.addPattern ("A");
    CHECK (controlLane (p, pat, inst, programLane) != nullptr);
    CHECK (controlLane (p, pat, inst, programLane + 1) == nullptr);
}
