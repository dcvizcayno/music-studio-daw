#include <ms/dsp/AudioLog.h>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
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
