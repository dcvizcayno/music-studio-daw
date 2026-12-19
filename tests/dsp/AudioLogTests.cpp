#include <ms/dsp/AudioLog.h>
#include <ms/dsp/InputHistoryLog.h>

#include <cmath>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <numeric>
#include <thread>
#include <vector>

using namespace ms::dsp;

namespace
{
    std::vector<float> ramp (int from, int count)
    {
        std::vector<float> v (static_cast<size_t> (count));
        std::iota (v.begin(), v.end(), static_cast<float> (from));
        return v;
    }
}

TEST_CASE ("AudioLog keeps the newest frames in order across the wrap", "[audiolog]")
{
    AudioLog log;
    std::vector<float> l, r;
    CHECK (log.copyLast (10, l, r) == 0);   // no memory yet: nothing logged
    const auto silent = ramp (0, 4);
    log.write (silent.data(), silent.data(), 4);
    CHECK (log.held() == 0);

    log.setCapacity (8);
    const auto a = ramp (0, 5);
    const auto b = ramp (100, 5);
    log.write (a.data(), b.data(), 5);
    CHECK (log.held() == 5);
    REQUIRE (log.copyLast (3, l, r) == 3);
    CHECK (l == std::vector<float> { 2, 3, 4 });
    CHECK (r == std::vector<float> { 102, 103, 104 });

    const auto c = ramp (5, 6);   // wraps: 11 frames written into 8
    log.write (c.data(), nullptr, 6);   // mono: right follows left
    CHECK (log.held() == 8);
    REQUIRE (log.copyLast (100, l, r) == 8);
    CHECK (l == ramp (3, 8));
    CHECK (r == std::vector<float> { 103, 104, 5, 6, 7, 8, 9, 10 });
}

TEST_CASE ("AudioLog keeps only the newest frames of a block longer than its memory", "[audiolog]")
{
    AudioLog log;
    log.setCapacity (4);
    const auto a = ramp (0, 10);
    log.write (a.data(), a.data(), 10);
    std::vector<float> l, r;
    REQUIRE (log.copyLast (4, l, r) == 4);
    CHECK (l == ramp (6, 4));
}

TEST_CASE ("AudioLog resizing keeps the newest audio and clear forgets it", "[audiolog]")
{
    AudioLog log;
    log.setCapacity (6);
    const auto a = ramp (0, 9);
    log.write (a.data(), a.data(), 9);   // holds 3..8

    log.setCapacity (4);   // keeps 5..8
    std::vector<float> l, r;
    REQUIRE (log.copyLast (10, l, r) == 4);
    CHECK (l == ramp (5, 4));

    log.setCapacity (10);   // keeps 5..8 and grows
    const auto b = ramp (9, 2);
    log.write (b.data(), b.data(), 2);
    REQUIRE (log.copyLast (10, l, r) == 6);
    CHECK (l == ramp (5, 6));

    log.clear();
    CHECK (log.held() == 0);
    CHECK (log.copyLast (10, l, r) == 0);
    log.setCapacity (0);
    CHECK (log.capacity() == 0);
    log.write (b.data(), b.data(), 2);
    CHECK (log.held() == 0);
}

TEST_CASE ("AudioLog survives its memory being turned off while the audio thread writes", "[audiolog][threads]")
{
    // Audit C2: write() checked the capacity before taking the lock, so setCapacity (0) in between
    // left it dividing by zero. Hammer both sides; a regression crashes (SIGFPE) or trips ASan/TSan.
    AudioLog log;
    log.setCapacity (64);
    std::atomic<bool> stop { false };
    std::thread audio ([&]
    {
        const auto block = ramp (0, 37);
        while (! stop.load())
            log.write (block.data(), block.data(), static_cast<int> (block.size()));
    });
    std::vector<float> l, r;
    for (int i = 0; i < 4000; ++i)
    {
        log.setCapacity (i % 2 == 0 ? 0 : 16 + i % 97);
        log.copyLast (50, l, r);
        CHECK (l.size() == r.size());
        CHECK (static_cast<std::int64_t> (l.size()) <= log.capacity());
    }
    stop.store (true);
    audio.join();
    CHECK (log.held() <= log.capacity());
}

TEST_CASE ("audibleSpan drops the quiet edges and keeps some padding", "[audiolog]")
{
    std::vector<float> l (100, 0.0f), r (100, 0.0f);
    CHECK (audibleSpan (l, r, 0.001f, 5).first == audibleSpan (l, r, 0.001f, 5).last);
    l[40] = 0.5f;
    r[60] = -0.5f;
    const auto s = audibleSpan (l, r, 0.001f, 5);
    CHECK (s.first == 35);
    CHECK (s.last == 66);
    const auto edge = audibleSpan (l, r, 0.001f, 50);
    CHECK (edge.first == 0);
    CHECK (edge.last == 100);
}

TEST_CASE ("P3-F01: InputHistoryLog defaults off, bounds memory, wraps cleanly, and flags gaps without stitching",
           "[p3-f01][inputhistory]")
{
    InputHistoryLog log;
    CHECK_FALSE (log.isEnabled());
    CHECK (log.memoryBytes() == 0);
    CHECK (log.heldFrames() == 0);

    // With history OFF, zero samples are retained.
    const auto tone = ramp (1, 128);
    log.writeBlock (tone.data(), nullptr, 128, 0.0, 0.01, 120.0, true, false, 1);
    CHECK (log.heldFrames() == 0);
    CHECK (log.snapshot().empty());

    // Bounded RAM formula check across 44.1, 48 and 96 kHz, mono & stereo.
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const int ch : { 1, 2 })
        {
            const auto payload = InputHistoryLog::payloadMemoryBytes (sr, ch, 60.0);
            CHECK (payload == static_cast<std::uint64_t> (std::llround (sr * 60.0)) * static_cast<std::uint64_t> (ch) * 4ULL);
            CHECK (InputHistoryLog::estimatedMemoryBytes (sr, ch, 60.0) >= payload);
        }

    // Wraparound + continuous playback across a tempo change -> unambiguous original placement.
    log.configure (true, 1000.0, 1, 0.5);   // 500 frames max retained
    REQUIRE (log.isEnabled());
    REQUIRE (log.capacityFrames() == 500);

    double beat = 4.0;
    for (int b = 0; b < 10; ++b)   // 10 * 100 = 1000 frames > 500 capacity -> wraps cleanly
    {
        const auto blk = ramp (b * 100, 100);
        const double bpm = (b >= 6) ? 140.0 : 120.0;
        const double db = 100.0 * bpm / (60.0 * 1000.0);
        log.writeBlock (blk.data(), nullptr, 100, beat, beat + db, bpm, true, false, 7);
        beat += db;
    }
    const auto snap = log.snapshot();
    REQUIRE (snap.totalFrames == 500);
    REQUIRE (snap.segments.size() == 1);
    CHECK_FALSE (snap.hasGaps());
    CHECK (snap.segments[0].left.front() == 500.0f);
    CHECK (snap.segments[0].left.back() == 999.0f);

    const auto ex = snap.extractRange (50, 450);
    REQUIRE (ex.valid);
    CHECK_FALSE (ex.crossesGap);
    CHECK (ex.unambiguousOriginalPlacement);
    CHECK (ex.hadTempoChange);
    CHECK (ex.numFrames == 400);
    CHECK (ex.left.front() == 550.0f);
    CHECK (ex.left.back() == 949.0f);

    // Explicit device drop/restart splits segments and refuses silent stitching across the gap.
    log.markDeviceDiscontinuity (InputGapReason::deviceRestarted);
    const auto afterDrop = ramp (2000, 200);
    log.writeBlock (afterDrop.data(), nullptr, 200, 10.0, 10.4, 120.0, true, false, 8);
    const auto gapped = log.snapshot();
    REQUIRE (gapped.hasGaps());
    REQUIRE (gapped.segments.size() == 2);
    CHECK (gapped.gaps[0].reason == InputGapReason::deviceRestarted);
    CHECK (gapped.totalFrames == 500);

    // Range crossing the gap must be rejected cleanly (never stitched).
    const auto across = gapped.extractRange (250, 350);
    CHECK_FALSE (across.valid);
    CHECK (across.crossesGap);

    // Range wholly inside the post-gap segment succeeds.
    const auto cleanPost = gapped.extractRange (300, 500);
    REQUIRE (cleanPost.valid);
    CHECK_FALSE (cleanPost.crossesGap);
    CHECK (cleanPost.left.front() == 2000.0f);

    // Stopped transport & loop wraps force playhead fallback (unambiguousOriginalPlacement == false).
    log.clear();
    const auto stoppedBlk = ramp (10, 100);
    log.writeBlock (stoppedBlk.data(), nullptr, 100, 8.0, 8.0, 120.0, false, false, 9);
    const auto stoppedSnap = log.snapshot();
    const auto stoppedEx = stoppedSnap.extractRange (0, 100);
    REQUIRE (stoppedEx.valid);
    CHECK_FALSE (stoppedEx.unambiguousOriginalPlacement);

    log.clear();
    log.writeBlock (stoppedBlk.data(), nullptr, 100, 7.8, 8.0, 120.0, true, false, 10);
    log.writeBlock (stoppedBlk.data(), nullptr, 100, 4.0, 4.2, 120.0, true, true, 10);
    const auto loopSnap = log.snapshot();
    const auto loopEx = loopSnap.extractRange (0, 200);
    REQUIRE (loopEx.valid);
    CHECK (loopEx.hadLoopWrap);
    CHECK_FALSE (loopEx.unambiguousOriginalPlacement);

    // Opt-out clears volatile history and frees memory.
    log.configure (false, 0.0, 1, 0.0);
    CHECK_FALSE (log.isEnabled());
    CHECK (log.memoryBytes() == 0);
    CHECK (log.snapshot().empty());
}

TEST_CASE ("P3-F01: InputHistoryLog handles concurrent audio writes and UI snapshots without races or skipped blocks",
           "[p3-f01][inputhistory][threads]")
{
    InputHistoryLog log;
    log.configure (true, 48000.0, 2, 4.0);   // 4 s staging ring (~192k samples = 750+ blocks of 256)
    std::atomic<bool> stop { false };
    std::atomic<int> blocksWritten { 0 };

    std::thread audio ([&]
    {
        std::vector<float> l (256, 0.25f), r (256, -0.25f);
        double beat = 0.0;
        for (int i = 0; i < 400 && ! stop.load (std::memory_order_relaxed); ++i)
        {
            log.writeBlock (l.data(), r.data(), 256, beat, beat + 0.01, 120.0, true, false, 1);
            beat += 0.01;
            blocksWritten.fetch_add (1, std::memory_order_relaxed);
            std::this_thread::yield();
        }
    });

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (5);
    for (int i = 0; i < 40 || blocksWritten.load (std::memory_order_relaxed) < 200; ++i)
    {
        const auto s = log.snapshot();
        CHECK (s.totalFrames <= log.capacityFrames());
        if (i >= 100)
            std::this_thread::sleep_for (std::chrono::microseconds (100));
        else
            std::this_thread::yield();
        if (std::chrono::steady_clock::now() >= deadline)
            break;
    }
    stop.store (true, std::memory_order_relaxed);
    audio.join();

    const auto finalSnap = log.snapshot();
    CHECK (blocksWritten.load (std::memory_order_relaxed) >= 200);
    CHECK (finalSnap.totalFrames == static_cast<std::int64_t> (blocksWritten.load()) * 256);
    CHECK (log.droppedBlocks() == 0);
    CHECK_FALSE (finalSnap.hasGaps());

    // Overflow test: writing past staging capacity without draining must flag a sequence gap.
    InputHistoryLog overflowLog;
    overflowLog.configure (true, 4096.0, 1, 1.0);   // 4096-sample staging ring
    std::vector<float> blk (1024, 0.5f);
    for (int i = 0; i < 8; ++i)
        overflowLog.writeBlock (blk.data(), nullptr, 1024, i * 0.25, (i + 1) * 0.25, 120.0, true, false, 1);
    CHECK (overflowLog.droppedBlocks() > 0);
    const auto ovSnap = overflowLog.snapshot();
    CHECK (ovSnap.totalFrames > 0);
    // Subsequent block after drain starts a new segment with a visible droppedBlocks gap!
    overflowLog.writeBlock (blk.data(), nullptr, 1024, 2.0, 2.25, 120.0, true, false, 1);
    const auto ovAfter = overflowLog.snapshot();
    CHECK (ovAfter.hasGaps());
    CHECK (ovAfter.gaps.front().reason == InputGapReason::droppedBlocks);
}
