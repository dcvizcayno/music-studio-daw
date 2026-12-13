// Regression tests for the real-time safety findings of the 13 Dec 2026 audit (C1, H3, H4).
// They are most useful under the sanitizer CI job: AddressSanitizer reports the use-after-free
// cases and ThreadSanitizer the data races, where a plain build may pass by luck.
#include <ms/engine/ProjectPlayer.h>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

using namespace ms;

namespace
{
    constexpr double sr = 48000.0;
    constexpr int block = 256;

    void processBlocks (engine::ProjectPlayer& player, int numBlocks, const float* input = nullptr)
    {
        std::vector<float> l (block), r (block);
        float* outs[2] { l.data(), r.data() };
        const float* ins[1] { input };
        const juce::MidiBuffer none;
        for (int b = 0; b < numBlocks; ++b)
            player.process (outs, 2, block, none, input != nullptr ? ins : nullptr, input != nullptr ? 1 : 0);
    }

    /** Runs process() on its own thread, like an audio device, until destroyed. */
    struct AudioThread
    {
        explicit AudioThread (engine::ProjectPlayer& p) : player (p), thread ([this] { run(); }) {}
        ~AudioThread()
        {
            stop.store (true);
            thread.join();
        }
        void run()
        {
            std::vector<float> in (block, 0.1f);
            while (! stop.load())
            {
                processBlocks (player, 1, in.data());
                blocks.fetch_add (1);
            }
        }
        void waitBlocks (int count) const
        {
            const auto target = blocks.load() + count;
            while (blocks.load() < target)
                std::this_thread::yield();
        }
        engine::ProjectPlayer& player;
        std::atomic<bool> stop { false };
        std::atomic<int> blocks { 0 };
        std::thread thread;
    };

    std::shared_ptr<engine::AudioAsset> noiseAsset()
    {
        auto asset = std::make_shared<engine::AudioAsset>();
        asset->sampleRate = sr;
        asset->buffer.setSize (2, 4096);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 4096; ++i)
                asset->buffer.setSample (ch, i, ((i * 7919) % 200 - 100) * 0.001f);
        return asset;
    }
}

TEST_CASE ("A song swapped while the device is stopped is never read after restart", "[player][rtsafety]")
{
    // Audit C1: the audio thread kept a raw pointer to the last snapshot and read it on the next
    // block; a song set while the device was released freed that snapshot at once.
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto song = model::Project::createDemo();
    player.setProject (song);
    player.play();
    processBlocks (player, 4);

    player.release();
    song.bpm += 1.0;
    player.setProject (song);   // the old snapshot is freed here: the device is not running
    song.bpm += 1.0;
    player.setProject (song);
    player.prepare (sr, block);
    processBlocks (player, 4);   // ASan: heap-use-after-free before the fix

    // The same through blocks without outputs, which did not refresh the pointer.
    for (int i = 0; i < 4; ++i)
    {
        player.process (nullptr, 0, block, juce::MidiBuffer {});
        player.collectGarbage();
    }
    song.bpm += 1.0;
    player.setProject (song);
    player.collectGarbage();
    processBlocks (player, 4);
    CHECK (player.isPlaying());
}

TEST_CASE ("Browser previews can be swapped while the audio thread plays them", "[player][rtsafety][threads]")
{
    // Audit H3: a preview was retired before its replacement was published.
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    player.setProject (model::Project::createDemo());
    const auto asset = noiseAsset();
    {
        AudioThread audio (player);
        for (int i = 0; i < 300; ++i)
        {
            player.previewAudio (asset, 0.05, 0.5f);
            if (i % 7 == 0)
                player.stopPreviewAudio();
            player.collectGarbage();
            if (i % 50 == 0)
                audio.waitBlocks (1);
        }
        player.stopPreviewAudio();
        audio.waitBlocks (3);
    }
    player.collectGarbage();
    CHECK_FALSE (player.isPreviewingAudio());
}

TEST_CASE ("Loop recording progress can be read while the audio thread records", "[looper][rtsafety][threads]")
{
    // Audit H4: the audio thread set an open recording's start and length while the message
    // thread read them for the progress ring, without synchronisation.
    engine::ProjectPlayer player;
    player.prepare (sr, block);
    auto song = model::Project::createDemo();
    song.bpm = 240.0;   // short bars, so recordings close quickly
    player.setProject (song);
    player.play();

    AudioThread audio (player);
    for (int round = 0; round < 3; ++round)
    {
        engine::ProjectPlayer::LoopRecordStart start;
        start.atOnce = true;
        REQUIRE (player.looperRecord (round % 4, 0.0, 0, start));
        float progress = 0.0f;
        for (int i = 0; i < 2000; ++i)
        {
            progress = std::max (progress, player.looperRecordProgress());
            (void) player.looperRecordIsOpen();
            (void) player.looperRecordStartBeat();
            if (i == 500)
                player.looperCloseRecording();
            if (i % 100 == 0)
                audio.waitBlocks (1);
        }
        CHECK (progress >= 0.0f);
        CHECK (progress <= 1.0f);
        player.looperCancelRecording();
        audio.waitBlocks (2);
        player.looperReleaseRecording();
        player.collectGarbage();
    }
}
