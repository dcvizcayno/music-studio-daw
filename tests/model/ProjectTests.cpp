#include <ms/model/Project.h>
#include <algorithm>
#include <string>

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

namespace
{
    ms::model::Project mixerWith (int channels)
    {
        ms::model::Project p;
        for (int c = 1; c < channels; ++c)
            p.mixer.push_back ({ "Ch " + std::to_string (c), 0.8f, 0.0f, false, false, {}, {}, 0 });
        return p;
    }

    bool before (const std::vector<int>& order, int a, int b)
    {
        const auto ia = std::find (order.begin(), order.end(), a), ib = std::find (order.begin(), order.end(), b);
        return ia < ib;
    }
}

TEST_CASE ("mix graph orders channels after everything that feeds them", "[model][mixer]")
{
    auto p = mixerWith (6);
    p.mixer[1].output = 4;                       // 1 -> bus 4
    p.mixer[2].sends.push_back ({ 5, 0.5f });    // 2 -> aux 5
    p.mixer[4].output = 5;                       // bus 4 -> 5
    p.mixer[3].effects.push_back ({ 9, "compressor", {}, {}, false, 2 });   // 2 keys 3

    const auto g = p.mixGraph();
    REQUIRE (g.order.size() == 5);
    CHECK (before (g.order, 1, 4));
    CHECK (before (g.order, 4, 5));
    CHECK (before (g.order, 2, 5));
    CHECK (before (g.order, 2, 3));
    CHECK (g.hasEdge (2, 3));
}

TEST_CASE ("routing that would loop is refused and ignored", "[model][mixer]")
{
    auto p = mixerWith (4);
    p.mixer[1].output = 2;
    p.mixer[2].sends.push_back ({ 3, 0.5f });
    CHECK (p.canRoute (1, 3));
    CHECK_FALSE (p.canRoute (3, 1));
    CHECK_FALSE (p.canRoute (2, 1));
    CHECK_FALSE (p.canRoute (1, 1));
    CHECK_FALSE (p.canRoute (1, 0));   // the master is not a send target
    CHECK_FALSE (p.canRoute (0, 1));

    p.mixer[3].output = 1;             // a loop loaded from a hand-edited file
    const auto g = p.mixGraph();
    CHECK (g.order.size() == 3);
    CHECK_FALSE (g.hasEdge (3, 1));    // the edge that closes the loop is dropped
    CHECK (g.hasEdge (1, 2));
}

TEST_CASE ("solo keeps the soloed channel's whole path audible", "[model][mixer]")
{
    auto p = mixerWith (6);
    p.mixer[1].output = 4;                       // vocal -> vocal bus
    p.mixer[4].sends.push_back ({ 5, 0.3f });    // vocal bus -> reverb
    p.mixer[3].effects.push_back ({ 9, "compressor", {}, {}, false, 2 });  // 2 keys 3
    p.mixer[1].solo = true;
    auto g = p.mixGraph();
    CHECK (g.audible[1]);
    CHECK (g.audible[4]);
    CHECK (g.audible[5]);
    CHECK_FALSE (g.audible[2]);
    CHECK_FALSE (g.audible[3]);

    p.mixer[1].solo = false;
    p.mixer[3].solo = true;                      // soloing a keyed channel does not unmute its key
    g = p.mixGraph();
    CHECK (g.audible[3]);
    CHECK_FALSE (g.audible[2]);

    p.mixer[3].muted = true;                     // mute wins over solo
    CHECK_FALSE (p.mixGraph().audible[3]);
}

TEST_CASE ("effects get ids and chains have a limit", "[model][mixer]")
{
    auto p = mixerWith (2);
    for (int i = 0; i < ms::model::MixerChannel::maxEffects; ++i)
        CHECK (p.addEffect (1, "eq") != ms::model::invalidId);
    CHECK (p.addEffect (1, "eq") == ms::model::invalidId);
    CHECK (p.addEffect (7, "eq") == ms::model::invalidId);
    int channel = -1;
    const auto id = p.mixer[1].effects[3].id;
    REQUIRE (p.findEffect (id, &channel) != nullptr);
    CHECK (channel == 1);
}

TEST_CASE ("track solo and mute decide which tracks play", "[model][tracks]")
{
    ms::model::Project p;
    const auto a = p.addTrack ("A");
    const auto b = p.addTrack ("B");
    const auto c = p.addTrack ("C");
    CHECK_FALSE (p.anyTrackSoloed());
    for (const auto& t : p.tracks)
        CHECK (p.isTrackAudible (t));

    p.findTrack (b)->solo = true;
    CHECK (p.anyTrackSoloed());
    CHECK_FALSE (p.isTrackAudible (*p.findTrack (a)));
    CHECK (p.isTrackAudible (*p.findTrack (b)));
    CHECK_FALSE (p.isTrackAudible (*p.findTrack (c)));

    p.findTrack (c)->solo = true;                 // solos add up
    CHECK (p.isTrackAudible (*p.findTrack (c)));
    p.findTrack (c)->muted = true;                // mute wins over solo
    CHECK_FALSE (p.isTrackAudible (*p.findTrack (c)));
}

TEST_CASE ("tracks can be reordered", "[model][tracks]")
{
    ms::model::Project p;
    const auto a = p.addTrack ("A");
    const auto b = p.addTrack ("B");
    const auto c = p.addTrack ("C");
    const auto before = p.revision();

    CHECK (p.moveTrack (a, 2));
    CHECK (p.tracks[0].id == b);
    CHECK (p.tracks[1].id == c);
    CHECK (p.tracks[2].id == a);
    CHECK (p.revision() > before);
    CHECK (p.trackIndex (a) == 2);

    CHECK (p.moveTrack (a, -5));                  // clamped to the top
    CHECK (p.tracks[0].id == a);
    CHECK_FALSE (p.moveTrack (a, 0));             // no move
    CHECK_FALSE (p.moveTrack (999, 1));           // unknown track
    CHECK (p.trackIndex (999) == -1);
    CHECK (p.moveTrack (b, 99));                  // clamped to the bottom
    CHECK (p.tracks.back().id == b);
}
