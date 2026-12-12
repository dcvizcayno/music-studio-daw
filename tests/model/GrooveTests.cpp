#include <ms/model/Groove.h>
#include <ms/model/History.h>
#include <ms/model/Files.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace ms::model;
using Catch::Approx;

TEST_CASE ("Main swing delays every second step, scaled by the channel's mix (ADR-0075)", "[groove]")
{
    CHECK (groove::stepDelayBeats (0, 1.0, 1.0) == 0.0);
    CHECK (groove::stepDelayBeats (2, 1.0, 1.0) == 0.0);
    CHECK (groove::stepDelayBeats (1, 0.0, 1.0) == 0.0);
    CHECK (groove::stepDelayBeats (1, 1.0, 1.0) == Approx (0.5 * beatsPerStep));    // half a step at 100%
    CHECK (groove::stepDelayBeats (3, 0.5, 1.0) == Approx (0.25 * beatsPerStep));
    CHECK (groove::stepDelayBeats (5, 1.0, 0.5) == Approx (0.25 * beatsPerStep));   // the channel takes half
    CHECK (groove::stepDelayBeats (7, 1.0, 0.0) == 0.0);
    CHECK (groove::stepDelayBeats (1, 3.0, 2.0) == Approx (0.5 * beatsPerStep));    // clamped to 0..1
    CHECK (groove::stepDelayBeats (-1, 1.0, 1.0) == 0.0);
}

TEST_CASE ("A pattern's meter sets its bars and beat groups, and its length rounds to whole bars", "[groove]")
{
    using groove::Meter;
    CHECK (groove::stepsPerBar ({ 4, 4 }) == 16);
    CHECK (groove::stepsPerBar ({ 3, 4 }) == 12);
    CHECK (groove::stepsPerBar ({ 6, 8 }) == 12);
    CHECK (groove::stepsPerBar ({ 7, 8 }) == 14);
    CHECK (groove::stepsPerGroup ({ 4, 4 }) == 4);
    CHECK (groove::stepsPerGroup ({ 6, 8 }) == 6);    // two dotted quarters
    CHECK (groove::stepsPerGroup ({ 12, 8 }) == 6);
    CHECK (groove::stepsPerGroup ({ 7, 8 }) == 2);    // eighths
    CHECK (groove::stepsPerGroup ({ 3, 8 }) == 2);
    CHECK (groove::beatsPerBar ({ 6, 8 }) == Approx (3.0));
    CHECK_FALSE (groove::isValid ({ 0, 4 }));
    CHECK_FALSE (groove::isValid ({ 4, 3 }));

    Project p;
    p.timeSigNumerator = 4;
    p.timeSigDenominator = 4;
    const auto id = p.addPattern ("Waltz");
    auto* pat = p.findPattern (id);
    pat->lengthSteps = 32;
    CHECK (groove::meterOf (p, *pat) == Meter { 4, 4 });   // follows the song
    CHECK_FALSE (groove::hasOwnMeter (*pat));

    int changes = 0;
    p.addListener ([&changes] { ++changes; });
    REQUIRE (groove::setPatternMeter (p, id, { 3, 4 }));
    pat = p.findPattern (id);
    CHECK (groove::meterOf (p, *pat) == Meter { 3, 4 });
    CHECK (pat->lengthSteps == 36);   // 32 steps round up to 3 bars of 12
    CHECK (changes == 1);
    CHECK_FALSE (groove::setPatternMeter (p, id, { 3, 4 }));   // no change
    CHECK_FALSE (groove::setPatternMeter (p, id, { 5, 3 }));   // not a meter

    p.timeSigNumerator = 6;
    p.timeSigDenominator = 8;
    REQUIRE (groove::setPatternMeter (p, id, { 0, 0 }));   // follow the song again
    CHECK (groove::meterOf (p, *p.findPattern (id)) == Meter { 6, 8 });
    CHECK (p.findPattern (id)->lengthSteps == 36);   // 3 bars of 12
}

TEST_CASE ("Tap tempo averages the taps, starts again after a pause and stays in range", "[groove]")
{
    groove::TapTempo t;
    CHECK_FALSE (t.tap (10.0).has_value());   // one tap is not a tempo
    CHECK (t.tap (10.5).value() == Approx (120.0));
    CHECK (t.tap (11.0).value() == Approx (120.0));
    CHECK (t.tap (11.52).value() == Approx (60.0 / (1.52 / 3.0)).margin (0.05));
    CHECK (t.count() == 4);

    CHECK_FALSE (t.tap (20.0).has_value());   // a pause over 2 s starts again
    CHECK (t.count() == 1);
    CHECK (t.tap (20.4).value() == Approx (150.0));

    for (int i = 0; i < 20; ++i)
        (void) t.tap (21.0 + i * 0.5);
    CHECK (t.count() == groove::TapTempo::maxTaps);

    groove::TapTempo fast;
    (void) fast.tap (0.0);
    CHECK (fast.tap (0.01).value() == Approx (999.0));   // clamped
    t.reset();
    CHECK (t.count() == 0);
}

TEST_CASE ("Undo steps get plain names from what changed (ADR-0075)", "[history]")
{
    Project before;
    const auto kick = before.addInstrument ("Kick", InstrumentKind::kick);
    const auto pat = before.addPattern ("Beat");
    const auto track = before.addTrack ("Drums", TrackKind::midi);
    before.clearListeners();

    CHECK (history::describe (before, before) == "No change");

    auto a = before;
    a.setTempo (128.0);
    CHECK (history::describe (before, a) == "Tempo 128 BPM");

    a = before;
    a.swing = 0.4;
    CHECK (history::describe (before, a) == "Swing 40%");

    a = before;
    a.toggleStep (pat, kick, 4);
    CHECK (history::describe (before, a) == "Steps in Beat");

    a = before;
    a.addNote (pat, kick, Note { invalidId, 0.0, 1.0, 60, 0.8f });
    CHECK (history::describe (before, a) == "Notes in Beat");

    a = before;
    a.addTrack ("Vocals");
    CHECK (history::describe (before, a) == "Add track Vocals");
    CHECK (history::describe (a, before) == "Delete track Vocals");

    a = before;
    a.addPatternClip (track, pat, 0.0);
    CHECK (history::describe (before, a) == "Add clip on Drums");

    a = before;
    a.addPattern ("Fill");
    CHECK (history::describe (before, a) == "Add pattern Fill");

    a = before;
    a.findInstrument (kick)->volume = 0.5f;
    CHECK (history::describe (before, a) == "Channel Kick");

    a = before;
    a.mixer[0].volume = 0.5f;
    CHECK (history::describe (before, a) == "Volume of master");

    a = before;
    (void) groove::setPatternMeter (a, pat, { 3, 4 });
    CHECK (history::describe (before, a) == "Length of Beat");   // 3/4 rounds 16 steps up to 2 bars of 12
}

TEST_CASE ("A song lists every media file it uses, and paths can be rewritten", "[files]")
{
    Project p;
    const auto t = p.addTrack ("Audio");
    p.addAudioClip (t, "/a/vocal.wav", 0.0, 4.0);
    p.addAudioClip (t, "/a/vocal.wav", 8.0, 4.0);   // the same file twice
    const auto s = p.addInstrument ("Chop", InstrumentKind::sampler);
    p.findInstrument (s)->sampler.file = "/b/chop.wav";
    p.looper.pads[0].audioFile = "/c/loop.wav";
    p.looper.pads[0].undoLayers = { "/c/loop-1.wav" };
    p.findTrack (t)->frozenStems.push_back ({ 1, "/d/stem.wav", 0.0 });
    Arrangement other;
    Track hidden;
    Clip c;
    c.kind = ClipKind::audio;
    c.audioFile = "/e/other.wav";
    hidden.clips.push_back (c);
    other.tracks.push_back (hidden);
    p.otherArrangements.push_back (other);
    p.instruments.front().pluginPath = "/plugins/never.vst3";

    const auto list = files::paths (p);
    CHECK (list == std::vector<std::string> { "/b/chop.wav", "/a/vocal.wav", "/d/stem.wav", "/e/other.wav", "/c/loop.wav", "/c/loop-1.wav" });

    files::forEachPath (p, [] (std::string& path) { path = "Samples" + path.substr (path.rfind ('/')); });
    CHECK (p.tracks.front().clips.front().audioFile == "Samples/vocal.wav");
    CHECK (p.otherArrangements.front().tracks.front().clips.front().audioFile == "Samples/other.wav");
    CHECK (p.instruments.front().pluginPath == "/plugins/never.vst3");
}
