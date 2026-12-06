#include <ms/engine/ProjectPlayer.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <vector>

using namespace ms;

namespace
{
    constexpr double sr = 48000.0;
    constexpr int block = 256;

    struct Render
    {
        std::vector<float> left, right;
        float peak() const
        {
            float p = 0.0f;
            for (size_t i = 0; i < left.size(); ++i)
                p = std::max ({ p, std::fabs (left[i]), std::fabs (right[i]) });
            return p;
        }
        bool finite() const
        {
            for (size_t i = 0; i < left.size(); ++i)
                if (! std::isfinite (left[i]) || ! std::isfinite (right[i]))
                    return false;
            return true;
        }
    };

    Render render (engine::ProjectPlayer& player, int numBlocks, int blockLength = block)
    {
        Render r;
        r.left.resize (static_cast<size_t> (numBlocks * blockLength));
        r.right.resize (r.left.size());
        const juce::MidiBuffer none;
        for (int b = 0; b < numBlocks; ++b)
        {
            float* outs[2] { r.left.data() + b * blockLength, r.right.data() + b * blockLength };
            player.process (outs, 2, blockLength, none);
        }
        return r;
    }
}

TEST_CASE ("ProjectPlayer is silent when stopped and plays the demo song", "[player]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto project = model::Project::createDemo();
    player.setProject (project);

    CHECK (render (player, 20).peak() == 0.0f);

    player.play();
    const auto r = render (player, static_cast<int> (sr * 2.0 / block));  // two seconds
    CHECK (r.finite());
    CHECK (r.peak() > 0.05f);
    CHECK (r.peak() < 4.0f);

    // Two seconds at 92 bpm is about 3.07 beats.
    CHECK_THAT (player.playheadBeat(), Catch::Matchers::WithinAbs (2.0 * 92.0 / 60.0, 0.02));

    // Drum channel meters registered signal.
    const auto kickChannel = project.instruments.front().mixerChannel;
    const auto meter = player.takeChannelPeak (kickChannel);
    CHECK (meter.left > 0.0f);
    CHECK (player.takeChannelPeak (0).left > 0.0f);
}

TEST_CASE ("ProjectPlayer wraps at the loop end", "[player]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto project = model::Project::createDemo();
    project.loopStartBeat = 0.0;
    project.loopEndBeat = 1.0;  // one beat loop
    player.setProject (project);
    player.play();

    // 1.5 beats of audio
    const auto samples = static_cast<int> (1.5 * 60.0 / 92.0 * sr);
    render (player, samples / block + 1);
    CHECK (player.playheadBeat() < 1.0);
    CHECK (player.playheadBeat() > 0.4);
}

TEST_CASE ("ProjectPlayer mutes, solos and stops cleanly", "[player]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto project = model::Project::createDemo();
    project.mixer[0].muted = true;
    player.setProject (project);
    player.play();
    CHECK (render (player, 200).peak() == 0.0f);

    project.mixer[0].muted = false;
    player.setProject (project);
    render (player, 4);  // gain ramps up
    CHECK (render (player, 200).peak() > 0.0f);

    // Soloing an empty channel silences the rest.
    for (auto& ch : project.mixer)
        ch.solo = false;
    project.mixer.back().solo = true;  // the Keys channel: silent in the first bars
    project.loopEnabled = false;
    player.setProject (project);
    player.setPlayheadBeat (0.0);
    render (player, 4);
    const auto soloRender = render (player, 100);
    CHECK (soloRender.finite());

    player.stop();
    render (player, static_cast<int> (sr / block));  // one second of release tails
    CHECK (render (player, 20).peak() < 1.0e-3f);
    player.collectGarbage();
}

TEST_CASE ("ProjectPlayer handles device blocks larger than prepared", "[player]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, 128);
    player.setProject (model::Project::createDemo());
    player.play();
    const auto r = render (player, 50, 1000);
    CHECK (r.finite());
    CHECK (r.peak() > 0.0f);
}

TEST_CASE ("Preview notes sound while stopped", "[player]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    const auto project = model::Project::createDemo();
    player.setProject (project);

    const auto keys = project.instruments.back().id;
    player.previewNote (keys, 60, 0.9f, true);
    CHECK (render (player, 40).peak() > 0.01f);
    player.previewNote (keys, 60, 0.0f, false);
}

TEST_CASE ("The metronome clicks on beats", "[player]")
{
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    model::Project empty;  // no content: anything audible is the click
    player.setProject (empty);
    player.setMetronome (true);
    player.play();
    CHECK (render (player, 20).peak() > 0.1f);
}
