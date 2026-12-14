#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrSolidEq.h>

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

    float gainDbAt (Effect& fx, double sr, double freqHz, float inputAmp = 0.25f)
    {
        fx.reset();
        const int n = 8192;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = inputAmp * std::sin (static_cast<float> (kTwoPi * freqHz * i / sr));
        fx.process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
        return 20.0f * std::log10 (std::max (1.0e-9f, toneAmp (l, sr, freqHz) / inputAmp));
    }
}

TEST_CASE ("Mr Solid-EQ registers with dynamic 0/16-sample APDC (1x/4x Mr logo OS) and valid presets", "[dsp][mrSolidEq]")
{
    CHECK (effectTypeFromString ("mrSolidEq") == EffectType::mrSolidEq);
    CHECK (std::string (toString (EffectType::mrSolidEq)) == "mrSolidEq");
    CHECK (std::string (displayName (EffectType::mrSolidEq)) == "Mr Solid-EQ");

    auto fx = createEffect (EffectType::mrSolidEq);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 512);
    CHECK (fx->latencySamples() == 0);   // Default 1x OS = 0 smp

    fx->setParam (mrSolidEq::oversampleIndex, 1.0f);
    CHECK (fx->latencySamples() == 16);  // 4x OS = 16 smp APDC

    const auto& specs = paramSpecs (EffectType::mrSolidEq);
    REQUIRE (specs.size() == 18);
    for (const auto& s : specs)
    {
        CHECK (s.defaultValue >= s.min);
        CHECK (s.defaultValue <= s.max);
    }

    const auto& presets = builtInPresets (EffectType::mrSolidEq);
    CHECK (presets.size() >= 5);
    for (const auto& p : presets)
        for (const auto& [id, val] : p.params)
        {
            const int idx = paramIndex (EffectType::mrSolidEq, id);
            REQUIRE (idx >= 0);
            CHECK (val >= specs[static_cast<size_t> (idx)].min);
            CHECK (val <= specs[static_cast<size_t> (idx)].max);
        }
}

TEST_CASE ("Mr Solid-EQ flat neutral is bit-transparent, Brown vs Black differ measurably, and 4x OS removes drive aliasing", "[dsp][mrSolidEq]")
{
    const double sr = 48000.0;

    // 1. Flat 1x neutral is exact bit-transparent passthrough
    {
        auto fx = createEffect (EffectType::mrSolidEq);
        fx->prepare (sr, 512);
        const int n = 2048;
        std::vector<float> dry (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            dry[static_cast<size_t> (i)] = 0.4f * std::sin (static_cast<float> (kTwoPi * 1000.0 * i / sr));
        auto l = dry, r = dry;
        fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
        CHECK (l == dry);
        CHECK (r == dry);
    }

    // 2. Brown vs Black proportional-Q difference: at +10 dB on 1 kHz, Black is narrower (lower gain at 1.5 kHz)
    {
        auto fx = createEffect (EffectType::mrSolidEq);
        fx->prepare (sr, 512);
        fx->setParam (mrSolidEq::lmfFreqIndex, 1000.0f);
        fx->setParam (mrSolidEq::lmfGainIndex, 10.0f);
        fx->setParam (mrSolidEq::lmfQIndex, 1.0f);

        fx->setParam (mrSolidEq::modeIndex, 0.0f);   // Brown (broader)
        const float brownShoulder = gainDbAt (*fx, sr, 1500.0);

        fx->setParam (mrSolidEq::modeIndex, 1.0f);   // Black (tighter)
        const float blackShoulder = gainDbAt (*fx, sr, 1500.0);

        CHECK (brownShoulder > blackShoulder + 0.8f);
    }

    // 3. 18 dB/oct HPF at 200 Hz strongly cuts 50 Hz; HF Bell vs Shelf switches response
    {
        auto fx = createEffect (EffectType::mrSolidEq);
        fx->prepare (sr, 512);
        fx->setParam (mrSolidEq::hpfIndex, 200.0f);
        CHECK (gainDbAt (*fx, sr, 50.0) < -30.0f);

        fx->setParam (mrSolidEq::hpfIndex, 20.0f);
        fx->setParam (mrSolidEq::hfFreqIndex, 6000.0f);
        fx->setParam (mrSolidEq::hfGainIndex, 10.0f);
        fx->setParam (mrSolidEq::hfBellIndex, 0.0f);   // Shelf lifts 15 kHz
        const float shelf15k = gainDbAt (*fx, sr, 15000.0);
        fx->setParam (mrSolidEq::hfBellIndex, 1.0f);   // Bell rolls back down by 15 kHz
        const float bell15k = gainDbAt (*fx, sr, 15000.0);
        CHECK (shelf15k > bell15k + 3.0f);
    }

    // 4. 4x OS suppresses fold-back aliasing when Drive = +18 dB on 14 kHz tone
    {
        const int n = 8192;
        std::vector<float> tone14k (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            tone14k[static_cast<size_t> (i)] = 0.45f * std::sin (static_cast<float> (kTwoPi * 14000.0 * i / sr));

        auto measure6kAlias = [&] (bool os4)
        {
            auto fx = createEffect (EffectType::mrSolidEq);
            fx->prepare (sr, 512);
            fx->setParam (mrSolidEq::driveIndex, 18.0f);
            fx->setParam (mrSolidEq::oversampleIndex, os4 ? 1.0f : 0.0f);
            auto l = tone14k, r = tone14k;
            fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
            return toneAmp (l, sr, 6000.0);
        };

        CHECK (measure6kAlias (true) < measure6kAlias (false) * 0.1f);
    }

    // 5. NaN resilience across sample rates
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
    {
        auto fx = createEffect (EffectType::mrSolidEq);
        fx->prepare (rate, 512);
        fx->setParam (mrSolidEq::driveIndex, 12.0f);
        fx->setParam (mrSolidEq::oversampleIndex, 1.0f);
        std::vector<float> l (512, 0.25f), r (512, -0.25f);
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
