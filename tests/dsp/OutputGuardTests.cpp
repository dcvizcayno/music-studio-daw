// The always-on guard in front of the speakers (ADR-0122).
#include <ms/dsp/OutputGuard.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <random>
#include <vector>

using namespace ms::dsp;

namespace
{
    constexpr double sr = 48000.0;
    constexpr int block = 256;

    struct Stereo
    {
        std::vector<float> l = std::vector<float> (block), r = std::vector<float> (block);
        float* ch[2] { l.data(), r.data() };

        void sine (float amplitude, int& phase)
        {
            for (int i = 0; i < block; ++i, ++phase)
            {
                l[static_cast<size_t> (i)] = amplitude * static_cast<float> (std::sin (2.0 * std::numbers::pi * 440.0 * phase / sr));
                r[static_cast<size_t> (i)] = -l[static_cast<size_t> (i)];
            }
        }
        [[nodiscard]] float peak() const
        {
            float p = 0.0f;
            for (int i = 0; i < block; ++i)
                p = std::max ({ p, std::abs (l[static_cast<size_t> (i)]), std::abs (r[static_cast<size_t> (i)]) });
            return p;
        }
        [[nodiscard]] bool finite() const
        {
            return std::all_of (l.begin(), l.end(), [] (float x) { return std::isfinite (x); })
                && std::all_of (r.begin(), r.end(), [] (float x) { return std::isfinite (x); });
        }
    };

    struct Prepared : OutputGuard
    {
        Prepared() { prepare (sr); }
    };
}

TEST_CASE ("Output guard leaves every sample within 0 dBFS bit for bit unchanged", "[outputguard]")
{
    Prepared guard;
    std::mt19937 rng (7);
    std::uniform_real_distribution<float> dist (-1.0f, 1.0f);
    Stereo s;
    for (int b = 0; b < 200; ++b)
    {
        std::generate (s.l.begin(), s.l.end(), [&] { return dist (rng); });
        std::generate (s.r.begin(), s.r.end(), [&] { return dist (rng); });
        s.l[0] = 1.0f;
        s.r[1] = -1.0f;
        const auto l = s.l, r = s.r;
        guard.process (s.ch, 2, block);
        REQUIRE (std::memcmp (l.data(), s.l.data(), sizeof (float) * block) == 0);
        REQUIRE (std::memcmp (r.data(), s.r.data(), sizeof (float) * block) == 0);
    }
    CHECK (guard.trips() == 0);
    CHECK_FALSE (guard.isMuted());
}

TEST_CASE ("Output guard holds a hot mix at 0 dBFS without cutting it", "[outputguard]")
{
    Prepared guard;
    Stereo s;
    int phase = 0;
    for (int b = 0; b < 100; ++b)
    {
        s.sine (4.0f, phase);   // +12 dBFS: clipped, but a mix can get there
        guard.process (s.ch, 2, block);
        REQUIRE (s.peak() == 1.0f);
    }
    CHECK (guard.trips() == 0);
    CHECK_FALSE (guard.isMuted());
}

TEST_CASE ("Output guard silences NaN and infinity and fades back in after half a second", "[outputguard]")
{
    const float bad = GENERATE (std::numeric_limits<float>::quiet_NaN(),
                                std::numeric_limits<float>::infinity(),
                                -std::numeric_limits<float>::infinity(),
                                1000.0f);   // +60 dBFS: a runaway effect, like the audit's FET case
    Prepared guard;
    Stereo s;
    int phase = 0;

    s.sine (0.5f, phase);
    guard.process (s.ch, 2, block);
    CHECK (s.peak() > 0.49f);

    s.sine (0.5f, phase);
    s.l[10] = bad;
    guard.process (s.ch, 2, block);
    CHECK (s.finite());
    CHECK (s.peak() <= 1.0f);
    CHECK (guard.trips() == 1);
    CHECK (guard.isMuted());
    // Faded out within 2 ms (96 samples) and silent after.
    for (int i = 96; i < block; ++i)
        REQUIRE (s.l[static_cast<size_t> (i)] == 0.0f);

    // A second bad block while muted is the same trip; it restarts the hold.
    s.sine (0.5f, phase);
    s.r[0] = bad;
    guard.process (s.ch, 2, block);
    CHECK (guard.trips() == 1);
    CHECK (s.peak() == 0.0f);

    // Silent through the hold (0.5 s = 24000 samples, about 93 blocks)...
    const int holdBlocks = static_cast<int> (OutputGuard::holdSeconds * sr) / block;
    for (int b = 0; b < holdBlocks; ++b)
    {
        s.sine (0.5f, phase);
        guard.process (s.ch, 2, block);
        REQUIRE (s.peak() == 0.0f);
    }
    // ...then back to full level within the 50 ms fade.
    const int fadeBlocks = static_cast<int> (OutputGuard::fadeInSeconds * sr) / block + 3;
    for (int b = 0; b < fadeBlocks; ++b)
    {
        s.sine (0.5f, phase);
        guard.process (s.ch, 2, block);
    }
    s.sine (0.5f, phase);
    const auto clean = s.l;
    guard.process (s.ch, 2, block);
    CHECK (std::memcmp (clean.data(), s.l.data(), sizeof (float) * block) == 0);
    CHECK_FALSE (guard.isMuted());

    // A new problem later is a new trip.
    s.sine (0.5f, phase);
    s.l[0] = bad;
    guard.process (s.ch, 2, block);
    CHECK (guard.trips() == 2);
}

TEST_CASE ("Output guard handles odd channel layouts and empty calls", "[outputguard]")
{
    Prepared guard;
    guard.process (nullptr, 2, block);
    Stereo s;
    float* withGap[3] { s.l.data(), nullptr, s.r.data() };
    std::fill (s.l.begin(), s.l.end(), 0.25f);
    std::fill (s.r.begin(), s.r.end(), std::numeric_limits<float>::quiet_NaN());
    guard.process (withGap, 3, block);
    CHECK (guard.trips() == 1);
    CHECK (s.finite());
    guard.process (withGap, 3, 0);
    float* none[2] { nullptr, nullptr };
    guard.process (none, 2, block);   // keeps counting the hold down without crashing
    CHECK (guard.trips() == 1);
}

TEST_CASE ("The guard counts blocks that clipped, not blocks at full scale (ADR-0213)", "[dsp][outputguard]")
{
    Prepared guard;
    std::vector<float> l (block, 1.0f), r (block, -1.0f);
    float* ch[2] { l.data(), r.data() };
    guard.process (ch, 2, block);
    CHECK (guard.clippedBlocks() == 0);

    l[3] = 1.5f;
    r[9] = -1.5f;
    guard.process (ch, 2, block);
    CHECK (guard.clippedBlocks() == 1);
    CHECK (guard.trips() == 0);
    CHECK (l[3] == 1.0f);
    CHECK (r[9] == -1.0f);
}
