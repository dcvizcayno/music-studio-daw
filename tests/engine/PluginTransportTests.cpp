// Host transport for plugins (audit H2): tempo, position, time signature and play state reach
// CLAP plugins through clap_process_t::transport and VST3/AU/LV2 plugins through AudioPlayHead.
#include "../../src/engine-juce/src/plugins/PluginTransport.h"

#include <ms/engine/ProjectPlayer.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <vector>

using namespace ms;
using Catch::Approx;

namespace
{
    constexpr double sr = 48000.0;
    constexpr int block = 256;

    /** What the transport probe saw in its last block (see ClapTransportProbe.cpp). */
    struct Seen
    {
        std::uint32_t flags = 0;
        double tempo = 0.0, beats = 0.0, barStart = 0.0, seconds = 0.0;
        std::int32_t bar = 0;
        std::uint16_t num = 0, denom = 0;
        bool given() const { return flags != 0xffffffffu; }
        bool playing() const { return (flags & CLAP_TRANSPORT_IS_PLAYING) != 0; }
    };

    Seen readProbe (engine::HostedPlugin& probe)
    {
        std::vector<std::uint8_t> bytes;
        REQUIRE (probe.saveState (bytes));
        REQUIRE (bytes.size() == 48);
        REQUIRE (std::memcmp (bytes.data(), "MSTP", 4) == 0);
        Seen s;
        const auto* r = bytes.data() + 4;
        auto get = [&r] (void* v, std::size_t n) { std::memcpy (v, r, n); r += n; };
        get (&s.flags, 4);
        get (&s.tempo, 8);
        get (&s.beats, 8);
        get (&s.barStart, 8);
        get (&s.bar, 4);
        get (&s.num, 2);
        get (&s.denom, 2);
        get (&s.seconds, 8);
        return s;
    }

    void render (engine::ProjectPlayer& player, int numBlocks)
    {
        std::vector<float> l (block), r (block);
        float* outs[2] { l.data(), r.data() };
        const juce::MidiBuffer none;
        for (int b = 0; b < numBlocks; ++b)
            player.process (outs, 2, block, none);
    }
}

TEST_CASE ("Host transport converts to CLAP and JUCE play heads", "[plugins][transport]")
{
    engine::HostTransport t;
    t.playing = true;
    t.looping = true;
    t.bpm = 92.5;
    t.beat = 13.25;
    t.seconds = 8.6;
    t.samples = 412800;
    t.timeSigNumerator = 6;
    t.timeSigDenominator = 8;
    t.barStartBeat = 12.0;
    t.barNumber = 4;
    t.loopStartBeat = 8.0;
    t.loopEndBeat = 16.0;

    const auto c = engine::transport::toClap (t);
    CHECK (c.header.type == CLAP_EVENT_TRANSPORT);
    CHECK (c.header.size == sizeof (clap_event_transport_t));
    CHECK ((c.flags & CLAP_TRANSPORT_IS_PLAYING) != 0);
    CHECK ((c.flags & CLAP_TRANSPORT_IS_LOOP_ACTIVE) != 0);
    CHECK ((c.flags & CLAP_TRANSPORT_IS_RECORDING) == 0);
    CHECK ((c.flags & CLAP_TRANSPORT_HAS_TEMPO) != 0);
    CHECK (c.tempo == 92.5);
    CHECK (c.song_pos_beats == static_cast<clap_beattime> (13.25 * CLAP_BEATTIME_FACTOR));
    CHECK (c.bar_start == 12 * CLAP_BEATTIME_FACTOR);
    CHECK (c.bar_number == 4);
    CHECK (c.tsig_num == 6);
    CHECK (c.tsig_denom == 8);
    CHECK (c.loop_end_beats == 16 * CLAP_BEATTIME_FACTOR);

    const auto j = engine::transport::toJuce (t);
    CHECK (*j.getBpm() == 92.5);
    CHECK (*j.getPpqPosition() == 13.25);
    CHECK (*j.getPpqPositionOfLastBarStart() == 12.0);
    CHECK (*j.getTimeInSamples() == 412800);
    CHECK (j.getTimeSignature()->numerator == 6);
    CHECK (j.getTimeSignature()->denominator == 8);
    CHECK (j.getIsPlaying());
    CHECK (j.getIsLooping());
    CHECK (j.getLoopPoints()->ppqEnd == 16.0);

    t.playing = false;
    t.beat = -2.0;
    CHECK ((engine::transport::toClap (t).flags & CLAP_TRANSPORT_IS_PLAYING) == 0);
    t.playing = true;
    CHECK ((engine::transport::toClap (t).flags & CLAP_TRANSPORT_IS_WITHIN_PRE_ROLL) != 0);
}

TEST_CASE ("Plugin effects hear the song's tempo, position and play state", "[player][plugins][transport]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto project = model::Project::createDemo();
    project.automation.clear();
    project.tempoPoints.clear();
    project.bpm = 120.0;
    project.timeSigNumerator = 3;
    project.timeSigDenominator = 4;
    project.loopEnabled = false;
    const auto fx = project.addEffect (1, "plugin", MS_TEST_CLAP_TRANSPORT_PROBE);
    REQUIRE (fx != model::invalidId);
    player.setProject (project);
    auto* probe = player.effectPlugin (fx);
    REQUIRE (probe != nullptr);

    SECTION ("stopped")
    {
        render (player, 2);
        const auto seen = readProbe (*probe);
        REQUIRE (seen.given());
        CHECK_FALSE (seen.playing());
        CHECK (seen.tempo == Approx (120.0));
        CHECK (seen.num == 3);
        CHECK (seen.denom == 4);
    }
    SECTION ("playing from bar 3")
    {
        // 120 BPM in 3/4: bar 3 (number 2) starts on beat 6, three seconds in.
        player.setPlayheadBeat (6.0);
        player.play();
        render (player, 1);
        auto seen = readProbe (*probe);
        CHECK (seen.playing());
        CHECK (seen.beats == Approx (6.0));
        CHECK (seen.seconds == Approx (3.0));
        CHECK (seen.bar == 2);
        CHECK (seen.barStart == Approx (6.0));

        // One second later the position has moved two beats; the bar is the next one.
        render (player, static_cast<int> (sr / block));
        seen = readProbe (*probe);
        CHECK (seen.beats == Approx (8.0).margin (block * 2.0 / sr));
        CHECK (seen.bar == 2);
        render (player, static_cast<int> (sr / block));   // about beat 10
        seen = readProbe (*probe);
        CHECK (seen.bar == 3);
        CHECK (seen.barStart == Approx (9.0));
    }
}
