// Looper helpers (ADR-0037): performance windows, pad layers and free-loop tempo.
#include <ms/model/Looper.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace ms::model;
using Catch::Matchers::WithinAbs;

TEST_CASE ("Pad events become sounding windows per pad", "[looper]")
{
    // Pad 1 plays from bar 1, drops out for bar 4 and comes back; pad 2 enters at bar 2.
    std::vector<looper::PadEvent> events {
        { 0, true, 0.0, 0.0 },
        { 1, true, 4.0, 4.0 },
        { 0, false, 12.0, 0.0 },
        { 0, true, 16.0, 16.0 },
    };
    const auto w = looper::windows (events, {}, 24.0, { "a.wav", "b.wav" });
    REQUIRE (w.size() == 3);
    CHECK (w[0].pad == 0);
    CHECK (w[0].fromBeat == 0.0);
    CHECK (w[0].toBeat == 12.0);
    CHECK (w[0].file == "a.wav");
    CHECK (w[1].pad == 0);
    CHECK (w[1].fromBeat == 16.0);
    CHECK (w[1].toBeat == 24.0);   // still sounding when the transport stopped
    CHECK (w[2].pad == 1);
    CHECK (w[2].fromBeat == 4.0);
    CHECK (w[2].toBeat == 24.0);
    CHECK (w[2].file == "b.wav");
}

TEST_CASE ("A window splits where its pad's file changes", "[looper]")
{
    // Pad 1 is recorded from beat 4 (no file before), then overdubbed from beat 12.
    std::vector<looper::PadEvent> events { { 0, true, 4.0, 4.0 }, { 0, false, 20.0, 0.0 } };
    std::vector<looper::FileChange> changes { { 0, 4.0, "take.wav" }, { 0, 12.0, "layer.wav" } };
    const auto w = looper::windows (events, changes, 30.0, { "" });
    REQUIRE (w.size() == 2);
    CHECK (w[0].file == "take.wav");
    CHECK (w[0].fromBeat == 4.0);
    CHECK (w[0].toBeat == 12.0);
    CHECK (w[1].file == "layer.wav");
    CHECK (w[1].toBeat == 20.0);
    CHECK (w[1].anchorBeat == 4.0);   // the loop's phase carries on across the cut

    // A pad with no audio leaves nothing.
    CHECK (looper::windows ({ { 3, true, 0.0, 0.0 } }, {}, 8.0, {}).empty());
}

TEST_CASE ("A free first loop picks the fewest bars at 80 BPM or more", "[looper]")
{
    auto g = looper::inferTempo (4.0, 4);   // eight beats in four seconds
    CHECK (g.bars == 2);
    CHECK_THAT (g.bpm, WithinAbs (120.0, 1.0e-9));
    g = looper::inferTempo (2.5, 4);
    CHECK (g.bars == 1);
    CHECK_THAT (g.bpm, WithinAbs (96.0, 1.0e-9));
    g = looper::inferTempo (9.0, 3);        // 3/4: 4 bars = 12 beats -> 80 BPM (8 bars would be 160)
    CHECK (g.bars == 4);
    CHECK_THAT (g.bpm, WithinAbs (80.0, 1.0e-9));
    g = looper::inferTempo (1.0, 4);        // one fast bar stays one bar (240 BPM)
    CHECK (g.bars == 1);
    CHECK_THAT (g.bpm, WithinAbs (240.0, 1.0e-9));
}

TEST_CASE ("Pad layers undo and redo one overdub at a time", "[looper]")
{
    LooperPad pad;
    pad.audioFile = "base.wav";
    pad.lengthBeats = 4.0;
    looper::pushLayer (pad, "one.wav");
    looper::pushLayer (pad, "two.wav");
    CHECK (pad.audioFile == "two.wav");
    REQUIRE (looper::undoLayer (pad));
    CHECK (pad.audioFile == "one.wav");
    REQUIRE (looper::undoLayer (pad));
    CHECK (pad.audioFile == "base.wav");
    CHECK_FALSE (looper::undoLayer (pad));
    REQUIRE (looper::redoLayer (pad));
    CHECK (pad.audioFile == "one.wav");
    looper::pushLayer (pad, "three.wav");   // a new layer drops the redo list
    CHECK_FALSE (looper::redoLayer (pad));
    CHECK (pad.undoLayers.size() == 2);
}
