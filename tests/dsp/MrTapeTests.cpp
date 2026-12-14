#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrTape.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <vector>

using namespace ms::dsp;

namespace
{
    constexpr double kTwoPi = 6.28318530717958647692;

    float toneAmp (const std::vector<float>& buf, double sr, double freqHz, size_t start = 1024, size_t count = 6912)
    {
        const size_t n = std::min (count, buf.size() > start ? buf.size() - start : 0);
        double cosSum = 0.0, sinSum = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double ang = kTwoPi * freqHz * static_cast<double> (i) / sr;
            cosSum += static_cast<double> (buf[start + i]) * std::cos (ang);
            sinSum += static_cast<double> (buf[start + i]) * std::sin (ang);
        }
        return static_cast<float> (2.0 * std::hypot (cosSum, sinSum) / static_cast<double> (n));
    }
}

TEST_CASE ("Mr Tape registers at 16-sample 4x OS APDC with noise OFF by default and valid presets", "[dsp][mrTape]")
{
    CHECK (effectTypeFromString ("mrTape") == EffectType::mrTape);
    CHECK (std::string (toString (EffectType::mrTape)) == "mrTape");
    CHECK (std::string (displayName (EffectType::mrTape)) == "Mr Tape");

    auto fx = createEffect (EffectType::mrTape);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 512);
    CHECK (fx->latencySamples() == 16);

    const auto& specs = paramSpecs (EffectType::mrTape);
    REQUIRE (specs.size() == 8);
    CHECK (specs[mrTape::noiseOnIndex].defaultValue == 0.0f);   // Tape hiss OFF by default
    for (const auto& s : specs)
    {
        CHECK (s.defaultValue >= s.min);
        CHECK (s.defaultValue <= s.max);
    }

    const auto& presets = builtInPresets (EffectType::mrTape);
    CHECK (presets.size() >= 5);
    for (const auto& p : presets)
        for (const auto& [id, val] : p.params)
        {
            const int idx = paramIndex (EffectType::mrTape, id);
            REQUIRE (idx >= 0);
            CHECK (val >= specs[static_cast<size_t> (idx)].min);
            CHECK (val <= specs[static_cast<size_t> (idx)].max);
        }
}

TEST_CASE ("Mr Tape keeps silent tracks exact zero by default, aligns Mix=0% to 16 samples, and is deterministic (SYS-03)", "[dsp][mrTape]")
{
    const double sr = 48000.0;

    // 1. Silent track remains exact 0.0f when Noise = OFF (default)
    {
        auto fx = createEffect (EffectType::mrTape);
        fx->prepare (sr, 512);
        fx->setParam (mrTape::driveIndex, 18.0f);
        std::vector<float> l (4096, 0.0f), r (4096, 0.0f);
        fx->process (l.data(), r.data(), 4096, nullptr, nullptr, 120.0);
        float maxAbs = 0.0f;
        for (size_t i = 0; i < l.size(); ++i)
            maxAbs = std::max (maxAbs, std::max (std::fabs (l[i]), std::fabs (r[i])));
        CHECK (maxAbs == 0.0f);
    }

    // 2. Mix = 0% is exact 16-sample latency-aligned dry identity
    {
        auto fx = createEffect (EffectType::mrTape);
        fx->prepare (sr, 512);
        fx->setParam (mrTape::mixIndex, 0.0f);
        fx->setParam (mrTape::outputIndex, 0.0f);
        fx->reset();

        const int n = 2048;
        std::vector<float> dry (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            dry[static_cast<size_t> (i)] = 0.45f * std::sin (static_cast<float> (kTwoPi * 700.0 * i / sr));
        auto l = dry, r = dry;
        fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);

        float maxDiff = 0.0f;
        for (int i = 16; i < n; ++i)
            maxDiff = std::max (maxDiff, std::fabs (l[static_cast<size_t> (i)] - dry[static_cast<size_t> (i - 16)]));
        CHECK (maxDiff == 0.0f);
    }

    // 3. Bit-identical determinism across reset even with Wow/Flutter + Noise ON (SYS-03)
    {
        auto fx = createEffect (EffectType::mrTape);
        fx->prepare (sr, 512);
        fx->setParam (mrTape::driveIndex, 12.0f);
        fx->setParam (mrTape::wowFlutterIndex, 0.45f);
        fx->setParam (mrTape::noiseOnIndex, 1.0f);

        const int n = 4096;
        std::vector<float> src (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            src[static_cast<size_t> (i)] = 0.35f * std::sin (static_cast<float> (kTwoPi * 440.0 * i / sr));

        fx->reset();
        auto aL = src, aR = src;
        fx->process (aL.data(), aR.data(), n, nullptr, nullptr, 120.0);

        fx->reset();
        auto bL = src, bR = src;
        fx->process (bL.data(), bR.data(), n, nullptr, nullptr, 120.0);

        CHECK (aL == bL);
        CHECK (aR == bR);
    }

    // 4. Saturation harmonics + speed curve HF roll-off (7.5 IPS darker than 30 IPS) + NaN resilience
    {
        const int n = 8192;
        std::vector<float> tone1k (static_cast<size_t> (n)), tone12k (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            tone1k[static_cast<size_t> (i)]  = 0.35f * std::sin (static_cast<float> (kTwoPi * 1000.0 * i / sr));
            tone12k[static_cast<size_t> (i)] = 0.25f * std::sin (static_cast<float> (kTwoPi * 12000.0 * i / sr));
        }

        auto fx = createEffect (EffectType::mrTape);
        fx->prepare (sr, 512);
        fx->setParam (mrTape::driveIndex, 18.0f);
        auto l = tone1k, r = tone1k;
        fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
        const float h1 = toneAmp (l, sr, 1000.0);
        const float h2 = toneAmp (l, sr, 2000.0);
        const float h3 = toneAmp (l, sr, 3000.0);
        CHECK (h1 > 0.1f);
        CHECK ((h2 + h3) / h1 > 0.05f);   // Rich tape harmonic saturation

        // Speed 7.5 IPS rolls off 12 kHz more than 30 IPS when HF Roll is wide open
        fx->setParam (mrTape::driveIndex, 0.0f);
        fx->setParam (mrTape::hfRollIndex, 20000.0f);
        fx->setParam (mrTape::speedIndex, 0.0f);   // 7.5 IPS
        fx->reset();
        auto l75 = tone12k, r75 = tone12k;
        fx->process (l75.data(), r75.data(), n, nullptr, nullptr, 120.0);

        fx->setParam (mrTape::speedIndex, 2.0f);   // 30 IPS
        fx->reset();
        auto l30 = tone12k, r30 = tone12k;
        fx->process (l30.data(), r30.data(), n, nullptr, nullptr, 120.0);
        CHECK (toneAmp (l30, sr, 12000.0) > toneAmp (l75, sr, 12000.0) * 1.15f);
    }

    for (const double rate : { 44100.0, 48000.0, 96000.0 })
    {
        auto fx = createEffect (EffectType::mrTape);
        fx->prepare (rate, 512);
        fx->setParam (mrTape::driveIndex, 16.0f);
        fx->setParam (mrTape::wowFlutterIndex, 0.3f);
        std::vector<float> l (512, 0.2f), r (512, -0.2f);
        l[10] = std::numeric_limits<float>::quiet_NaN();
        r[20] = std::numeric_limits<float>::infinity();
        fx->process (l.data(), r.data(), 512, nullptr, nullptr, 120.0);
        for (int i = 0; i < 512; ++i)
        {
            CHECK (std::isfinite (l[static_cast<size_t> (i)]));
            CHECK (std::isfinite (r[static_cast<size_t> (i)]));
        }
    }
}
