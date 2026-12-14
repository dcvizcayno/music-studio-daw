#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrDenoise.h>

#include <cmath>
#include <cstdint>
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

    float rmsOf (const std::vector<float>& v, size_t from, size_t to)
    {
        double sum = 0.0;
        for (size_t i = from; i < to; ++i)
            sum += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return static_cast<float> (std::sqrt (sum / static_cast<double> (to - from)));
    }

    void fillNoise (std::vector<float>& l, std::vector<float>& r, float amp, std::uint32_t seed = 0x51a7c0deu)
    {
        std::uint32_t rng = seed;
        for (size_t i = 0; i < l.size(); ++i)
        {
            rng = rng * 1664525u + 1013904223u;
            const float nL = (static_cast<float> (rng >> 8) / 8388608.0f - 1.0f) * amp;
            rng = rng * 1664525u + 1013904223u;
            const float nR = (static_cast<float> (rng >> 8) / 8388608.0f - 1.0f) * amp;
            l[i] = nL;
            r[i] = nR;
        }
    }
}

TEST_CASE ("Mr Denoise COLA unity reconstruction at exact 1024-sample APDC latency", "[dsp][mrDenoise]")
{
    auto fx = createEffect (EffectType::mrDenoise);
    REQUIRE (fx != nullptr);
    REQUIRE (fx->latencySamples() == mrDenoise::reportedLatencySamples);
    REQUIRE (toString (EffectType::mrDenoise) == std::string ("mrDenoise"));
    REQUIRE (displayName (EffectType::mrDenoise) == std::string ("Mr Denoise"));
    REQUIRE (effectTypeFromString ("mrDenoise") == EffectType::mrDenoise);

    fx->prepare (48000.0, 256);
    fx->setParam (mrDenoise::reductionDbIndex, 0.0f);

    const int n = 8192;
    const int lat = mrDenoise::reportedLatencySamples;
    std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
    for (int i = 0; i < n; ++i)
    {
        l[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 440.0 * i / 48000.0));
        r[static_cast<size_t> (i)] = 0.35f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 880.0 * i / 48000.0));
    }
    const auto refL = l, refR = r;
    runBlocks (*fx, l, r);

    float maxDiff = 0.0f;
    for (int i = lat + 512; i < n; ++i)
    {
        maxDiff = std::max (maxDiff, std::fabs (l[static_cast<size_t> (i)] - refL[static_cast<size_t> (i - lat)]));
        maxDiff = std::max (maxDiff, std::fabs (r[static_cast<size_t> (i)] - refR[static_cast<size_t> (i - lat)]));
    }
    REQUIRE (maxDiff < 1.0e-5f);   // < -100 dBFS COLA unity
}

TEST_CASE ("Mr Denoise learns stationary noise, suppresses gaps while keeping vocal intact, and serializes per-instance state", "[dsp][mrDenoise]")
{
    auto fx = createEffect (EffectType::mrDenoise);
    fx->prepare (48000.0, 256);

    // 1. Explicit Learn on stationary broadband noise (-28 dBFS)
    fx->setParam (mrDenoise::learnIndex, 1.0f);
    std::vector<float> learnL (24000), learnR (24000);
    fillNoise (learnL, learnR, 0.06f, 101u);
    runBlocks (*fx, learnL, learnR);
    fx->setParam (mrDenoise::learnIndex, 0.0f);

    const auto telAfterLearn = mrDenoise::readTelemetry (*fx);
    REQUIRE (telAfterLearn.learned);
    REQUIRE (telAfterLearn.learnedFrames > 20);

    // 2. Test suppression on noise-only gap
    fx->setParam (mrDenoise::reductionDbIndex, 18.0f);
    fx->setParam (mrDenoise::sensitivityIndex, 2.0f);
    fx->setParam (mrDenoise::smoothingIndex, 0.45f);
    std::vector<float> gapL (16384), gapR (16384);
    fillNoise (gapL, gapR, 0.06f, 202u);
    const float rawGapRms = rmsOf (gapL, 4096, 16384);
    runBlocks (*fx, gapL, gapR);
    const float cleanGapRms = rmsOf (gapL, 4096, 16384);
    const double gapDropDb = 20.0 * std::log10 (std::max (cleanGapRms, 1.0e-9f) / std::max (rawGapRms, 1.0e-9f));
    INFO ("Noise gap drop = " << gapDropDb << " dB");
    REQUIRE (gapDropDb < -8.0);

    // 3. Test vocal tone mixed with the same noise -> vocal level stays intact!
    std::vector<float> voxL (16384), voxR (16384);
    fillNoise (voxL, voxR, 0.06f, 303u);
    for (size_t i = 0; i < voxL.size(); ++i)
    {
        const float tone = 0.45f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 520.0 * static_cast<double> (i) / 48000.0));
        voxL[i] += tone;
        voxR[i] += tone;
    }
    const float rawVoxRms = rmsOf (voxL, 4096, 16384);
    runBlocks (*fx, voxL, voxR);
    const float cleanVoxRms = rmsOf (voxL, 4096, 16384);
    const double voxDeltaDb = 20.0 * std::log10 (std::max (cleanVoxRms, 1.0e-9f) / std::max (rawVoxRms, 1.0e-9f));
    INFO ("Vocal+noise delta = " << voxDeltaDb << " dB");
    REQUIRE (std::abs (voxDeltaDb) < 1.5);

    // 4. Versioned per-instance saveState() / loadState() recall on a fresh independent instance
    const std::string saved = fx->saveState();
    REQUIRE (saved.rfind ("mrDenoise:v1:", 0) == 0);

    auto fxCopy = createEffect (EffectType::mrDenoise);
    fxCopy->prepare (48000.0, 256);
    fxCopy->loadState (saved);
    fxCopy->setParam (mrDenoise::reductionDbIndex, 18.0f);
    fxCopy->setParam (mrDenoise::sensitivityIndex, 2.0f);
    fxCopy->setParam (mrDenoise::smoothingIndex, 0.45f);

    std::vector<float> gap2L (16384), gap2R (16384);
    fillNoise (gap2L, gap2R, 0.06f, 202u);
    runBlocks (*fxCopy, gap2L, gap2R);
    const float copyGapRms = rmsOf (gap2L, 4096, 16384);
    const double copyDropDb = 20.0 * std::log10 (std::max (copyGapRms, 1.0e-9f) / std::max (rawGapRms, 1.0e-9f));
    REQUIRE (copyDropDb < -8.0);

    // 5. Noise-Only audition isolates noise cleanly
    fxCopy->setParam (mrDenoise::noiseOnlyIndex, 1.0f);
    std::vector<float> audL (16384), audR (16384);
    fillNoise (audL, audR, 0.06f, 404u);
    runBlocks (*fxCopy, audL, audR);
    REQUIRE (rmsOf (audL, 4096, 16384) > rawGapRms * 0.5f);

    // 6. Clear profile isolates instances & clears state
    mrDenoise::clearProfile (*fx);
    std::vector<float> silL (512, 0.0f), silR (512, 0.0f);
    runBlocks (*fx, silL, silR);
    REQUIRE_FALSE (mrDenoise::readTelemetry (*fx).learned);
    REQUIRE (mrDenoise::readTelemetry (*fxCopy).learned);   // independent instance unaffected!

    // 7. Presets & NaN resilience
    std::vector<float> badL { std::numeric_limits<float>::quiet_NaN(), 0.2f, std::numeric_limits<float>::infinity(), -0.2f };
    std::vector<float> badR { -std::numeric_limits<float>::infinity(), -0.2f, std::numeric_limits<float>::quiet_NaN(), 0.2f };
    fxCopy->process (badL.data(), badR.data(), 4, nullptr, nullptr, 120.0);
    for (int i = 0; i < 4; ++i)
    {
        REQUIRE (std::isfinite (badL[static_cast<size_t> (i)]));
        REQUIRE (std::isfinite (badR[static_cast<size_t> (i)]));
    }
    const auto& presets = builtInPresets (EffectType::mrDenoise);
    REQUIRE (presets.size() >= 4);
    for (const auto& p : presets)
        REQUIRE (valuesFor (EffectType::mrDenoise, p).size() == paramSpecs (EffectType::mrDenoise).size());
}
