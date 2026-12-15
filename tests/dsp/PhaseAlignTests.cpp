#include <ms/dsp/PhaseAlign.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace ms::dsp;
using Catch::Matchers::WithinAbs;

namespace
{
    /** Broadband acoustic-guitar-like impulse + plucked transient + harmonic body fixture. */
    std::vector<float> makeBroadbandGuitar (double sampleRate, double seconds, std::uint32_t seed = 0x13579BDFu)
    {
        const size_t n = static_cast<size_t> (std::llround (sampleRate * seconds));
        std::vector<float> out (n, 0.0f);
        std::uint32_t rng = seed;
        auto nextFloat = [&rng]() -> float
        {
            rng = rng * 1664525u + 1013904223u;
            return static_cast<float> (static_cast<std::int32_t> (rng)) / 2147483648.0f;
        };

        // Plucked transients with shaped broadband noise + rich non-uniform chord partials.
        constexpr double twoPi = 6.28318530717958647692;
        const double freqs[] { 110.0, 164.81, 220.0, 277.18, 329.63, 493.88, 740.0, 1174.66 };
        const double onsetTimes[] { 0.05, 0.42, 0.88 };
        for (size_t i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sampleRate;
            double v = 0.0;
            for (const double onset : onsetTimes)
            {
                if (t < onset)
                    continue;
                const double dt = t - onset;
                const double bodyEnv = std::exp (-dt * 4.5);
                const double pickEnv = std::exp (-dt * 70.0);
                for (size_t f = 0; f < 8; ++f)
                    v += (0.12 / (1.0 + 0.35 * static_cast<double> (f))) * bodyEnv
                         * std::sin (twoPi * freqs[f] * dt + static_cast<double> (f) * 0.7);
                v += 0.45 * pickEnv * static_cast<double> (nextFloat());
            }
            // Subtle continuous pick/room texture to break any periodic symmetry.
            v += 0.06 * static_cast<double> (nextFloat());
            out[i] = static_cast<float> (std::clamp (v * 0.7, -0.95, 0.95));
        }
        return out;
    }

    /** Produces Target B by delaying `ref` by `delaySamples` (>0 = B arrives late; <0 = B arrives early)
        and optionally inverting polarity, plus realistic room-mic coloring (mild high-shelf/attenuation). */
    std::vector<float> makeSecondMic (const std::vector<float>& ref, int delaySamples, bool invertPolarity)
    {
        std::vector<float> tgt (ref.size(), 0.0f);
        const float sign = invertPolarity ? -0.82f : 0.82f;
        for (size_t i = 0; i < ref.size(); ++i)
        {
            const int srcIdx = static_cast<int> (i) - delaySamples;
            if (srcIdx >= 0 && srcIdx < static_cast<int> (ref.size()))
                tgt[i] = ref[static_cast<size_t> (srcIdx)] * sign;
        }
        return tgt;
    }
}

TEST_CASE ("P3-E03 PhaseAlign recovers positive negative and zero offsets with normal and inverted polarity across sample rates",
           "[p3-e03][phasealign][dsp]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const auto ref = makeBroadbandGuitar (sr, 1.2, 0x2468ACE1u);
        const int offsets[] { 48, -73, 0, 192, -135 };
        for (const int delaySamples : offsets)
        {
            for (const bool invert : { false, true })
            {
                const auto tgt = makeSecondMic (ref, delaySamples, invert);
                const auto res = analyzePhaseAlign (ref, tgt, sr, 20.0);

                INFO ("sr=" << sr << " delaySamples=" << delaySamples << " invert=" << invert
                      << " gotShift=" << res.suggestedShiftSamples << " status=" << phaseAlignStatusText (res.status));
                REQUIRE (res.status == PhaseAlignStatus::confident);
                REQUIRE (res.confident);
                // Recover broadband offset within <= 1 sample!
                CHECK (std::abs (res.suggestedShiftSamples - delaySamples) <= 1);
                CHECK (res.invertPolarity == invert);
                CHECK (res.confidence > 0.65);
                CHECK (res.correlationAfter > 0.90);

                // Sign convention check at 48 kHz +48 samples late -> +1.00 ms
                if (sr == 48000.0 && delaySamples == 48)
                    CHECK_THAT (res.suggestedShiftMs, WithinAbs (1.0, 0.03));
            }
        }
    }
}

TEST_CASE ("P3-E03 PhaseAlign rejects silence unrelated sources and ambiguous periodic peaks with no automatic change",
           "[p3-e03][phasealign][dsp]")
{
    constexpr double sr = 48000.0;
    const size_t n = static_cast<size_t> (sr * 1.0);

    SECTION ("Silence produces PhaseAlignStatus::silent and zero automatic shift")
    {
        const auto ref = makeBroadbandGuitar (sr, 1.0);
        const std::vector<float> silent (n, 0.0f);
        const auto res = analyzePhaseAlign (ref, silent, sr);
        CHECK (res.status == PhaseAlignStatus::silent);
        CHECK_FALSE (res.confident);
        CHECK (res.suggestedShiftSamples == 0);
        CHECK_FALSE (res.invertPolarity);
    }

    SECTION ("Unrelated sources produce PhaseAlignStatus::unrelated and zero automatic shift")
    {
        std::vector<float> a (n, 0.0f), b (n, 0.0f);
        std::uint32_t s1 = 0x11111111u, s2 = 0x99999999u;
        for (size_t i = 0; i < n; ++i)
        {
            s1 = s1 * 1664525u + 1013904223u;
            s2 = s2 * 1664525u + 1013904223u;
            a[i] = static_cast<float> (static_cast<std::int32_t> (s1)) / 4294967296.0f;
            b[i] = static_cast<float> (static_cast<std::int32_t> (s2)) / 4294967296.0f;
        }
        const auto res = analyzePhaseAlign (a, b, sr);
        CHECK (res.status == PhaseAlignStatus::unrelated);
        CHECK_FALSE (res.confident);
        CHECK (res.suggestedShiftSamples == 0);
        CHECK_FALSE (res.invertPolarity);
    }

    SECTION ("Pure periodic tone produces PhaseAlignStatus::ambiguousPeaks and zero automatic shift")
    {
        std::vector<float> a (n, 0.0f), b (n, 0.0f);
        constexpr double twoPi = 6.28318530717958647692;
        for (size_t i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            a[i] = 0.5f * static_cast<float> (std::sin (twoPi * 440.0 * t));
            b[i] = 0.5f * static_cast<float> (std::sin (twoPi * 440.0 * t - 0.8));
        }
        const auto res = analyzePhaseAlign (a, b, sr);
        CHECK (res.status == PhaseAlignStatus::ambiguousPeaks);
        CHECK_FALSE (res.confident);
        CHECK (res.suggestedShiftSamples == 0);
        CHECK_FALSE (res.invertPolarity);
    }
}

TEST_CASE ("P3-E03 shared findPositiveCorrelationLag matches MrAmp IR alignment convention",
           "[p3-e03][phasealign][mramp][dsp]")
{
    std::vector<float> a (2048, 0.0f);
    std::vector<float> b (2048, 0.0f);
    a[400] = 1.0f;
    a[401] = 0.5f;
    b[437] = 0.9f;
    b[438] = 0.45f;
    CHECK (findPositiveCorrelationLag (a, a, b, b, 512) == 37);

    // Inverted polarity produces no positive correlation -> returns 0 (preserving MrAmp positive-only contract).
    std::vector<float> bInv (2048, 0.0f);
    bInv[437] = -0.9f;
    bInv[438] = -0.45f;
    CHECK (findPositiveCorrelationLag (a, a, bInv, bInv, 512) == 0);
}
