#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <ms/dsp/SingleCycleScope.h>

#include <cmath>
#include <cstdint>
#include <vector>

using namespace ms::dsp::scope;

namespace
{
    constexpr double twoPi = 6.28318530717958647692;

    std::vector<float> makeSine (double hz, double sr, int count, float amp = 0.7f, double phaseOffset = 0.0)
    {
        std::vector<float> out (static_cast<size_t> (count));
        for (int i = 0; i < count; ++i)
            out[static_cast<size_t> (i)] = amp * static_cast<float> (std::sin (twoPi * hz * static_cast<double> (i) / sr + phaseOffset));
        return out;
    }

    std::vector<float> makeDrivenBass (double hz, double sr, int count, double phaseOffset = 0.0)
    {
        std::vector<float> out (static_cast<size_t> (count));
        for (int i = 0; i < count; ++i)
        {
            const double ph = twoPi * hz * static_cast<double> (i) / sr + phaseOffset;
            const double clean = 0.7 * std::sin (ph) + 0.25 * std::sin (2.0 * ph + 0.4) + 0.12 * std::sin (3.0 * ph);
            out[static_cast<size_t> (i)] = static_cast<float> (std::tanh (3.2 * clean) * 0.85);
        }
        return out;
    }

    std::vector<float> makeWhiteNoise (int count, std::uint32_t seed = 0x12345678u)
    {
        std::vector<float> out (static_cast<size_t> (count));
        std::uint32_t s = seed;
        for (int i = 0; i < count; ++i)
        {
            s = s * 1664525u + 1013904223u;
            const float u = static_cast<float> ((s >> 8) & 0x00ffffffu) / static_cast<float> (0x00800000u) - 1.0f;
            out[static_cast<size_t> (i)] = u * 0.5f;
        }
        return out;
    }

    float maxDiff (const std::vector<float>& a, const std::vector<float>& b)
    {
        if (a.size() != b.size())
            return 100.0f;
        float m = 0.0f;
        for (size_t i = 0; i < a.size(); ++i)
            m = std::max (m, std::fabs (a[i] - b[i]));
        return m;
    }
}

TEST_CASE ("F11 Single-Cycle Scope: locks on 110 Hz, 440 Hz and driven bass across rates with phase stability", "[dsp][scope][f11]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const int n = static_cast<int> (sr * 0.15);   // 150 ms (>16 cycles of 110 Hz)

        // 110 Hz sine (A2)
        const auto s110a = makeSine (110.0, sr, n, 0.8f, 0.0);
        const auto s110b = makeSine (110.0, sr, n, 0.8f, 1.37);   // arbitrary phase shift simulates sliding frame
        const auto r110a = analyze (s110a.data(), n, sr);
        const auto r110b = analyze (s110b.data(), n, sr);
        REQUIRE (r110a.state == LockState::locked);
        REQUIRE (r110b.state == LockState::locked);
        CHECK (r110a.frequencyHz == Catch::Approx (110.0).margin (0.8));
        CHECK (r110b.frequencyHz == Catch::Approx (110.0).margin (0.8));
        // Phase-locked cycle must remain rock-solid across sliding frames.
        CHECK (maxDiff (r110a.cycle, r110b.cycle) < 0.05f);

        // 440 Hz sine (A4)
        const auto s440a = makeSine (440.0, sr, n, 0.7f, 0.2);
        const auto s440b = makeSine (440.0, sr, n, 0.7f, 2.5);
        const auto r440a = analyze (s440a.data(), n, sr);
        const auto r440b = analyze (s440b.data(), n, sr);
        REQUIRE (r440a.state == LockState::locked);
        REQUIRE (r440b.state == LockState::locked);
        CHECK (r440a.frequencyHz == Catch::Approx (440.0).margin (2.0));
        CHECK (maxDiff (r440a.cycle, r440b.cycle) < 0.05f);

        // Driven bass note (82.41 Hz E2 saturated with rich harmonics)
        const auto bassA = makeDrivenBass (82.41, sr, n, 0.0);
        const auto bassB = makeDrivenBass (82.41, sr, n, 1.9);
        const auto rBassA = analyze (bassA.data(), n, sr);
        const auto rBassB = analyze (bassB.data(), n, sr);
        REQUIRE (rBassA.state == LockState::locked);
        REQUIRE (rBassB.state == LockState::locked);
        CHECK (rBassA.frequencyHz == Catch::Approx (82.41).margin (1.0));
        CHECK (maxDiff (rBassA.cycle, rBassB.cycle) < 0.06f);
    }
}

TEST_CASE ("F11 Single-Cycle Scope: silence, noise and polyphonic unlock behavior, averaging and before/after pair", "[dsp][scope][f11]")
{
    constexpr double sr = 48000.0;
    constexpr int n = 8192;

    // 1. Silence -> LockState::silent
    {
        std::vector<float> zero (static_cast<size_t> (n), 0.0f);
        const auto r = analyze (zero.data(), n, sr);
        CHECK (r.state == LockState::silent);
        CHECK (r.statusText == "Silent");
    }

    // 2. White noise -> LockState::unlocked
    {
        const auto noise = makeWhiteNoise (n);
        const auto r = analyze (noise.data(), n, sr);
        CHECK (r.state == LockState::unlocked);
        CHECK (r.cycle.size() == static_cast<size_t> (displaySamples));
    }

    // 3. Polyphonic chord (C4 + E4 + G4) -> LockState::unlocked
    {
        std::vector<float> chord (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            chord[static_cast<size_t> (i)] = 0.28f * static_cast<float> (
                std::sin (twoPi * 261.6256 * t)
                + std::sin (twoPi * 329.6276 * t)
                + std::sin (twoPi * 391.9954 * t));
        }
        const auto r = analyze (chord.data(), n, sr);
        CHECK (r.state == LockState::unlocked);
    }

    // 4. Optional cycle averaging reduces additive noise error vs single cycle
    {
        const auto clean = makeSine (220.0, sr, n, 0.8f);
        const auto noise = makeWhiteNoise (n, 0x99887766u);
        std::vector<float> noisy (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            noisy[static_cast<size_t> (i)] = clean[static_cast<size_t> (i)] + 0.14f * noise[static_cast<size_t> (i)];

        const auto ref = analyze (clean.data(), n, sr);
        REQUIRE (ref.state == LockState::locked);

        Options optSingle;
        optSingle.averageCycles = false;
        const auto single = analyze (noisy.data(), n, sr, optSingle);

        Options optAvg;
        optAvg.averageCycles = true;
        optAvg.maxAverageCycles = 6;
        const auto avg = analyze (noisy.data(), n, sr, optAvg);

        REQUIRE (single.state == LockState::locked);
        REQUIRE (avg.state == LockState::locked);
        CHECK (avg.averagedCycles >= 4);

        auto rmsErr = [] (const std::vector<float>& a, const std::vector<float>& b)
        {
            double s = 0.0;
            for (size_t i = 0; i < a.size(); ++i)
                s += static_cast<double> (a[i] - b[i]) * static_cast<double> (a[i] - b[i]);
            return std::sqrt (s / static_cast<double> (a.size()));
        };
        CHECK (rmsErr (avg.cycle, ref.cycle) < rmsErr (single.cycle, ref.cycle));
    }

    // 5. Before/After paired analysis keeps pre-FX clean sine aligned to post-FX driven wave
    {
        const auto pre = makeSine (110.0, sr, n, 0.75f, 0.4);
        std::vector<float> post (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            post[static_cast<size_t> (i)] = static_cast<float> (std::tanh (3.5 * pre[static_cast<size_t> (i)]) * 0.75);

        Options opt;
        opt.averageCycles = true;
        const auto pair = analyzePair (pre.data(), n, post.data(), n, sr, opt);
        REQUIRE (pair.hasBefore);
        REQUIRE (pair.after.state == LockState::locked);
        REQUIRE (pair.before.state == LockState::locked);
        CHECK (pair.after.frequencyHz == Catch::Approx (110.0).margin (0.8));
        // Both traces cross zero rising together at sample 0 and diverge near the driven peaks.
        CHECK (std::fabs (pair.before.cycle[0]) < 0.08f);
        CHECK (std::fabs (pair.after.cycle[0]) < 0.08f);
        CHECK (maxDiff (pair.before.cycle, pair.after.cycle) > 0.08f);
        CHECK (formatPitchLabel (110.0) == "110.0 Hz (A2)");
        CHECK (formatPitchLabel (440.0) == "440.0 Hz (A4)");
    }
}
