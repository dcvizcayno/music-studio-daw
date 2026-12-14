#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrToneShaper.h>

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

TEST_CASE ("Mr Tone Shaper registers at 0-sample latency with valid specs and presets", "[dsp][mrToneShaper]")
{
    CHECK (effectTypeFromString ("mrToneShaper") == EffectType::mrToneShaper);
    CHECK (std::string (toString (EffectType::mrToneShaper)) == "mrToneShaper");
    CHECK (std::string (displayName (EffectType::mrToneShaper)) == "Mr Tone Shaper");

    auto fx = createEffect (EffectType::mrToneShaper);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 512);
    CHECK (fx->latencySamples() == 0);

    const auto& specs = paramSpecs (EffectType::mrToneShaper);
    REQUIRE (specs.size() == 3);
    for (const auto& s : specs)
    {
        CHECK (s.defaultValue >= s.min);
        CHECK (s.defaultValue <= s.max);
    }

    const auto& presets = builtInPresets (EffectType::mrToneShaper);
    CHECK (presets.size() >= 5);
    for (const auto& p : presets)
        for (const auto& [id, val] : p.params)
        {
            const int idx = paramIndex (EffectType::mrToneShaper, id);
            REQUIRE (idx >= 0);
            CHECK (val >= specs[static_cast<size_t> (idx)].min);
            CHECK (val <= specs[static_cast<size_t> (idx)].max);
        }
}

TEST_CASE ("Mr Tone Shaper is bit-transparent unity at neutral and strictly linear (zero THD) when active", "[dsp][mrToneShaper]")
{
    const double sr = 48000.0;
    const int n = 8192;
    std::vector<float> dry (static_cast<size_t> (n));
    for (int i = 0; i < n; ++i)
        dry[static_cast<size_t> (i)] = 0.5f * std::sin (static_cast<float> (kTwoPi * 1000.0 * i / sr));

    // Neutral exact unity
    {
        auto fx = createEffect (EffectType::mrToneShaper);
        fx->prepare (sr, 512);
        auto l = dry, r = dry;
        fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);

        float maxDiff = 0.0f;
        for (int i = 0; i < n; ++i)
            maxDiff = std::max (maxDiff, std::max (std::fabs (l[static_cast<size_t> (i)] - dry[static_cast<size_t> (i)]),
                                                   std::fabs (r[static_cast<size_t> (i)] - dry[static_cast<size_t> (i)])));
        CHECK (maxDiff == 0.0f);
    }

    // Strictly linear when boosted hard: 2nd and 3rd harmonics stay below -110 dB relative to fundamental
    {
        auto fx = createEffect (EffectType::mrToneShaper);
        fx->prepare (sr, 512);
        fx->setParam (mrToneShaper::toneIndex, 8.0f);
        fx->setParam (mrToneShaper::bodyIndex, 6.0f);
        fx->setParam (mrToneShaper::outputIndex, 0.0f);
        auto l = dry, r = dry;
        fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);

        const float h1 = toneAmp (l, sr, 1000.0);
        const float h2 = toneAmp (l, sr, 2000.0);
        const float h3 = toneAmp (l, sr, 3000.0);
        CHECK (h1 > 0.35f);
        CHECK (h2 / h1 < 1.0e-5f);
        CHECK (h3 / h1 < 1.0e-5f);
    }

    // Tone boosts 8 kHz cleanly; Body boosts 180 Hz cleanly
    {
        std::vector<float> hi (static_cast<size_t> (n)), lo (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            hi[static_cast<size_t> (i)] = 0.25f * std::sin (static_cast<float> (kTwoPi * 8000.0 * i / sr));
            lo[static_cast<size_t> (i)] = 0.25f * std::sin (static_cast<float> (kTwoPi * 180.0 * i / sr));
        }
        auto fx = createEffect (EffectType::mrToneShaper);
        fx->prepare (sr, 512);
        fx->setParam (mrToneShaper::toneIndex, 6.0f);
        fx->setParam (mrToneShaper::bodyIndex, 0.0f);
        auto lHi = hi, rHi = hi;
        fx->process (lHi.data(), rHi.data(), n, nullptr, nullptr, 120.0);
        CHECK (toneAmp (lHi, sr, 8000.0) > 0.45f);   // > +5 dB boost

        fx->reset();
        fx->setParam (mrToneShaper::toneIndex, 0.0f);
        fx->setParam (mrToneShaper::bodyIndex, 6.0f);
        auto lLo = lo, rLo = lo;
        fx->process (lLo.data(), rLo.data(), n, nullptr, nullptr, 120.0);
        CHECK (toneAmp (lLo, sr, 180.0) > 0.40f);    // > +4 dB boost
    }

    // NaN resilience across sample rates
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
    {
        auto fx = createEffect (EffectType::mrToneShaper);
        fx->prepare (rate, 512);
        fx->setParam (mrToneShaper::toneIndex, 4.0f);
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
