#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrAutoPitch.h>
#include <ms/dsp/PitchDetector.h>

#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

using Catch::Approx;
using namespace ms::dsp;

namespace
{
    void runBlocks (Effect& fx, std::vector<float>& l, std::vector<float>& r, int block = 256)
    {
        const int n = static_cast<int> (l.size());
        for (int pos = 0; pos < n; pos += block)
            fx.process (l.data() + pos, r.data() + pos, std::min (block, n - pos), nullptr, nullptr, 120.0);
    }
}

TEST_CASE ("Mr AutoPitch pulls +30 ct sharp A4 within 5 cents of A440 in A Major (Batch B1 acceptance)", "[dsp][mrAutoPitch]")
{
    auto fx = createEffect (EffectType::mrAutoPitch);
    REQUIRE (fx != nullptr);
    REQUIRE (fx->latencySamples() == mrAutoPitch::reportedLatencySamples);
    REQUIRE (toString (EffectType::mrAutoPitch) == std::string ("mrAutoPitch"));
    REQUIRE (displayName (EffectType::mrAutoPitch) == std::string ("Mr AutoPitch"));
    REQUIRE (effectTypeFromString ("mrAutoPitch") == EffectType::mrAutoPitch);

    const double sr = 48000.0;
    fx->prepare (sr, 256);
    fx->setParam (mrAutoPitch::keyIndex, 9.0f);        // A
    fx->setParam (mrAutoPitch::scaleIndex, 1.0f);      // Major
    fx->setParam (mrAutoPitch::retuneMsIndex, 5.0f);   // Fast retune
    fx->setParam (mrAutoPitch::strengthIndex, 1.0f);   // Full correction
    fx->setParam (mrAutoPitch::toleranceIndex, 0.0f);
    fx->setParam (mrAutoPitch::smoothIndex, 0.0f);
    fx->setParam (mrAutoPitch::voicingGateIndex, 0.45f);
    fx->setParam (mrAutoPitch::refHzIndex, 440.0f);
    fx->reset();

    // Feed A4 + 30 cents sharp = 440 * 2^(30/1200) = 447.6908 Hz at -12 dBFS
    const double sharpHz = 440.0 * std::pow (2.0, 30.0 / 1200.0);
    const int n = 48000;   // 1.0 s
    std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
    for (int i = 0; i < n; ++i)
        l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * sharpHz * i / sr));

    runBlocks (*fx, l, r);

    // Measure settled output pitch over the final 8192 samples with PitchDetector
    PitchDetector det;
    det.prepare (sr);
    const auto outPitch = det.analyze (l.data() + (n - 8192), 8192, 440.0);
    REQUIRE (outPitch.valid);
    REQUIRE (outPitch.midiNote == 69);   // A4
    INFO ("Corrected output Hz = " << outPitch.frequencyHz << ", cents = " << outPitch.cents);
    REQUIRE (std::abs (outPitch.cents) < 5.0);

    const auto tel = mrAutoPitch::readTelemetry (*fx);
    REQUIRE (tel.voiced);
    REQUIRE (tel.targetMidi == 69);
    REQUIRE (tel.appliedCents < -20.0f);
}

TEST_CASE ("Mr AutoPitch zero-strength latency-aligned dry, unvoiced noise pass, determinism and presets", "[dsp][mrAutoPitch]")
{
    const double sr = 48000.0;
    const int lat = mrAutoPitch::reportedLatencySamples;

    SECTION ("Strength = 0% is exact latency-aligned dry")
    {
        auto fx = createEffect (EffectType::mrAutoPitch);
        fx->prepare (sr, 256);
        fx->setParam (mrAutoPitch::strengthIndex, 0.0f);
        fx->reset();

        const int n = 8192;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            l[static_cast<size_t> (i)] = 0.4f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 310.0 * i / sr));
            r[static_cast<size_t> (i)] = 0.3f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 490.0 * i / sr));
        }
        const auto refL = l, refR = r;
        runBlocks (*fx, l, r);

        for (int i = lat + 16; i < n; ++i)
        {
            REQUIRE (l[static_cast<size_t> (i)] == refL[static_cast<size_t> (i - lat)]);
            REQUIRE (r[static_cast<size_t> (i)] == refR[static_cast<size_t> (i - lat)]);
        }
    }

    SECTION ("Deterministic offline/real-time parity and unvoiced noise stays unvoiced")
    {
        auto fx1 = createEffect (EffectType::mrAutoPitch);
        auto fx2 = createEffect (EffectType::mrAutoPitch);
        fx1->prepare (sr, 256);
        fx2->prepare (sr, 256);

        // White-noise sibilant burst should not trigger voiced correction
        std::vector<float> nl (12000), nr (12000);
        std::uint32_t rng = 0x12345678u;
        for (size_t i = 0; i < nl.size(); ++i)
        {
            rng = rng * 1664525u + 1013904223u;
            const float s = (static_cast<float> (rng >> 8) / 8388608.0f - 1.0f) * 0.25f;
            nl[i] = nr[i] = s;
        }
        auto nl2 = nl, nr2 = nr;
        runBlocks (*fx1, nl, nr);
        runBlocks (*fx2, nl2, nr2);

        REQUIRE_FALSE (mrAutoPitch::readTelemetry (*fx1).voiced);
        for (size_t i = 0; i < nl.size(); ++i)
            REQUIRE (nl[i] == nl2[i]);
    }

    SECTION ("NaN resilience across sample rates and presets")
    {
        for (double rate : { 44100.0, 48000.0, 96000.0 })
        {
            auto fx = createEffect (EffectType::mrAutoPitch);
            fx->prepare (rate, 256);
            std::vector<float> l { std::numeric_limits<float>::quiet_NaN(), 0.3f, std::numeric_limits<float>::infinity(), -0.3f };
            std::vector<float> r { -std::numeric_limits<float>::infinity(), -0.3f, std::numeric_limits<float>::quiet_NaN(), 0.3f };
            fx->process (l.data(), r.data(), 4, nullptr, nullptr, 120.0);
            for (int i = 0; i < 4; ++i)
            {
                REQUIRE (std::isfinite (l[static_cast<size_t> (i)]));
                REQUIRE (std::isfinite (r[static_cast<size_t> (i)]));
            }
        }
        const auto& presets = builtInPresets (EffectType::mrAutoPitch);
        REQUIRE (presets.size() >= 4);
        for (const auto& p : presets)
            REQUIRE (valuesFor (EffectType::mrAutoPitch, p).size() == paramSpecs (EffectType::mrAutoPitch).size());
    }
}
