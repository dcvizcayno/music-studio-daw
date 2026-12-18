#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrDenoise.h>

#include <algorithm>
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

    void learnStationaryNoise (Effect& fx, double sr = 48000.0, float amp = 0.06f, std::uint32_t seed = 101u)
    {
        fx.setParam (mrDenoise::learnIndex, 1.0f);
        const int n = static_cast<int> (sr * 0.6);
        std::vector<float> lnL (static_cast<size_t> (n)), lnR (static_cast<size_t> (n));
        fillNoise (lnL, lnR, amp, seed);
        runBlocks (fx, lnL, lnR);
        fx.setParam (mrDenoise::learnIndex, 0.0f);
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
    REQUIRE (maxDiff < 1.0e-5f);
}

TEST_CASE ("Mr Denoise learns stationary noise, suppresses gaps while keeping vocal intact, and serializes per-instance state", "[dsp][mrDenoise]")
{
    auto fx = createEffect (EffectType::mrDenoise);
    fx->prepare (48000.0, 256);

    // Fresh insert always starts empty
    REQUIRE_FALSE (mrDenoise::readTelemetry (*fx).learned);

    // 1. Explicit Learn on stationary broadband noise (-28 dBFS)
    fx->setParam (mrDenoise::learnIndex, 1.0f);
    std::vector<float> learnL (24000), learnR (24000);
    fillNoise (learnL, learnR, 0.06f, 101u);
    runBlocks (*fx, learnL, learnR);
    fx->setParam (mrDenoise::learnIndex, 0.0f);

    const auto telAfterLearn = mrDenoise::readTelemetry (*fx);
    REQUIRE (telAfterLearn.learned);
    REQUIRE (telAfterLearn.learnedFrames > 20);
    REQUIRE (telAfterLearn.profileDurationSec > 0.3);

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

    // 3. Test vocal tone mixed with the same noise -> vocal level stays intact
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
    REQUIRE (mrDenoise::readTelemetry (*fxCopy).learned);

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

TEST_CASE ("Mr Denoise v5.1 exact Noise-only reconstruction across Stereo, Mid, and Side routing", "[dsp][mrDenoise][v51]")
{
    constexpr int n = 12288;
    constexpr int lat = mrDenoise::reportedLatencySamples;
    std::vector<float> srcL (n), srcR (n);
    fillNoise (srcL, srcR, 0.05f, 777u);
    for (int i = 0; i < n; ++i)
    {
        const double t = static_cast<double> (i) / 48000.0;
        srcL[static_cast<size_t> (i)] += 0.35f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 330.0 * t));
        srcR[static_cast<size_t> (i)] += 0.25f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 880.0 * t));
    }

    for (int route : { 0, 1, 2 })
    {
        INFO ("Route mode = " << route);
        auto fxClean = createEffect (EffectType::mrDenoise);
        auto fxNoise = createEffect (EffectType::mrDenoise);
        fxClean->prepare (48000.0, 256);
        fxNoise->prepare (48000.0, 256);
        learnStationaryNoise (*fxClean);
        learnStationaryNoise (*fxNoise);

        auto configure = [route] (Effect& fx, bool noiseOnly)
        {
            fx.setParam (mrDenoise::reductionDbIndex, 16.0f);
            fx.setParam (mrDenoise::sensitivityIndex, 1.5f);
            fx.setParam (mrDenoise::smoothingIndex, 0.50f);
            fx.setParam (mrDenoise::outputDbIndex, 0.0f);
            fx.setParam (mrDenoise::routeIndex, static_cast<float> (route));
            fx.setParam (mrDenoise::hissOnIndex, 1.0f);
            fx.setParam (mrDenoise::deHissDbIndex, 6.0f);
            fx.setParam (mrDenoise::threshBias0Index + 6, 3.0f);
            fx.setParam (mrDenoise::redBias0Index + 7, 4.0f);
            fx.setParam (mrDenoise::noiseOnlyIndex, noiseOnly ? 1.0f : 0.0f);
        };
        configure (*fxClean, false);
        configure (*fxNoise, true);

        // Flush state-load sync with reset() on fresh identical state
        fxClean->reset();
        fxNoise->reset();

        auto cL = srcL, cR = srcR;
        auto nL = srcL, nR = srcR;
        runBlocks (*fxClean, cL, cR);
        runBlocks (*fxNoise, nL, nR);

        // At unity trim & outputDb=0, cleaned + noiseOnly reconstructs delayed input within numerical tolerance
        float maxErr = 0.0f;
        for (int i = lat + 1024; i < n; ++i)
        {
            const float sumL = cL[static_cast<size_t> (i)] + nL[static_cast<size_t> (i)];
            const float sumR = cR[static_cast<size_t> (i)] + nR[static_cast<size_t> (i)];
            maxErr = std::max (maxErr, std::abs (sumL - srcL[static_cast<size_t> (i - lat)]));
            maxErr = std::max (maxErr, std::abs (sumR - srcR[static_cast<size_t> (i - lat)]));
        }
        CHECK (maxErr < 2.0e-4f);

        // Verify Mid/Side leaves unselected component untouched and latency aligned
        if (route == 1) // Mid processed -> Side untouched
        {
            float maxSideErr = 0.0f;
            for (int i = lat + 1024; i < n; ++i)
            {
                const float outSide = 0.5f * (cL[static_cast<size_t> (i)] - cR[static_cast<size_t> (i)]);
                const float refSide = 0.5f * (srcL[static_cast<size_t> (i - lat)] - srcR[static_cast<size_t> (i - lat)]);
                maxSideErr = std::max (maxSideErr, std::abs (outSide - refSide));
            }
            CHECK (maxSideErr < 2.0e-5f);
        }
        else if (route == 2) // Side processed -> Mid untouched
        {
            float maxMidErr = 0.0f;
            for (int i = lat + 1024; i < n; ++i)
            {
                const float outMid = 0.5f * (cL[static_cast<size_t> (i)] + cR[static_cast<size_t> (i)]);
                const float refMid = 0.5f * (srcL[static_cast<size_t> (i - lat)] + srcR[static_cast<size_t> (i - lat)]);
                maxMidErr = std::max (maxMidErr, std::abs (outMid - refMid));
            }
            CHECK (maxMidErr < 2.0e-5f);
        }
    }
}

TEST_CASE ("Mr Denoise v5.1 9-point bias curves, tonal stages, Denoiser switch, Learn cancel, Auto estimator, and block/SR matrix", "[dsp][mrDenoise][v51]")
{
    // 1. Pure log interpolation & endpoint clamping for 9-point bias curve
    std::array<float, mrDenoise::numBiasBands> pts { -6.0f, -3.0f, 0.0f, 0.0f, 3.0f, 6.0f, 6.0f, 9.0f, 12.0f };
    CHECK (mrDenoise::evaluateBiasCurveDb (pts, 20.0f) == Approx (-6.0f));
    CHECK (mrDenoise::evaluateBiasCurveDb (pts, 50.0f) == Approx (-6.0f));
    CHECK (mrDenoise::evaluateBiasCurveDb (pts, 1000.0f) == Approx (3.0f));
    CHECK (mrDenoise::evaluateBiasCurveDb (pts, 20000.0f) == Approx (12.0f));
    // Geometric midpoint between 1000 and 2000 Hz (~1414.2 Hz) -> halfway between 3 and 6 = 4.5 dB
    CHECK (mrDenoise::evaluateBiasCurveDb (pts, std::sqrt (1000.0f * 2000.0f)) == Approx (4.5f).margin (1.0e-3f));

    // 2. Denoiser stage enable=0 passes audio without spectral reduction while preserving reductionDb value
    {
        auto fx = createEffect (EffectType::mrDenoise);
        fx->prepare (48000.0, 256);
        learnStationaryNoise (*fx);
        fx->setParam (mrDenoise::reductionDbIndex, 20.0f);
        fx->setParam (mrDenoise::coreEnableIndex, 0.0f);

        std::vector<float> l (8192), r (8192);
        fillNoise (l, r, 0.06f, 555u);
        const auto refL = l;
        runBlocks (*fx, l, r);
        float maxDiff = 0.0f;
        for (int i = mrDenoise::reportedLatencySamples + 512; i < 8192; ++i)
            maxDiff = std::max (maxDiff, std::abs (l[static_cast<size_t> (i)] - refL[static_cast<size_t> (i - mrDenoise::reportedLatencySamples)]));
        CHECK (maxDiff < 2.0e-5f);
        CHECK (fx->param (mrDenoise::reductionDbIndex) == Approx (20.0f));
    }

    // 3. De-hiss & High cut attenuate high-frequency content when active
    {
        auto fxOff = createEffect (EffectType::mrDenoise);
        auto fxOn  = createEffect (EffectType::mrDenoise);
        fxOff->prepare (48000.0, 256);
        fxOn->prepare (48000.0, 256);
        fxOn->setParam (mrDenoise::hissOnIndex, 1.0f);
        fxOn->setParam (mrDenoise::deHissDbIndex, 12.0f);
        fxOn->setParam (mrDenoise::hissCutoffIndex, 6000.0f);
        fxOn->setParam (mrDenoise::highCutHzIndex, 9000.0f);

        std::vector<float> l1 (8192), r1 (8192);
        for (int i = 0; i < 8192; ++i)
        {
            const float s = 0.3f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 12000.0 * i / 48000.0));
            l1[static_cast<size_t> (i)] = s;
            r1[static_cast<size_t> (i)] = s;
        }
        auto l2 = l1, r2 = r1;
        runBlocks (*fxOff, l1, r1);
        runBlocks (*fxOn,  l2, r2);
        CHECK (rmsOf (l2, 2048, 8192) < rmsOf (l1, 2048, 8192) * 0.2f);
    }

    // 4. Learn cancel & silence learn preserve prior valid profile intact
    {
        auto fx = createEffect (EffectType::mrDenoise);
        fx->prepare (48000.0, 256);
        learnStationaryNoise (*fx);
        // Process one normal block so learn=0 edge commits cleanly (matching real DAW playback)
        std::vector<float> settleL (1024, 0.0f), settleR (1024, 0.0f);
        runBlocks (*fx, settleL, settleR);
        const auto savedBefore = fx->saveState();
        REQUIRE (mrDenoise::readTelemetry (*fx).learned);

        // Start learning on different loud signal, then cancel
        fx->setParam (mrDenoise::learnIndex, 1.0f);
        std::vector<float> loudL (4096, 0.5f), loudR (4096, 0.5f);
        runBlocks (*fx, loudL, loudR);
        mrDenoise::cancelLearn (*fx);
        fx->setParam (mrDenoise::learnIndex, 0.0f);
        // Flush loudL out of the 1024-sample STFT ring
        std::vector<float> flushL (2048, 0.0f), flushR (2048, 0.0f);
        runBlocks (*fx, flushL, flushR);
        CHECK (mrDenoise::readTelemetry (*fx).learned);
        CHECK (fx->saveState() == savedBefore);

        // Start learning on pure silence and stop -> prior profile remains intact
        fx->setParam (mrDenoise::learnIndex, 1.0f);
        std::vector<float> silL (4096, 0.0f), silR (4096, 0.0f);
        runBlocks (*fx, silL, silR);
        fx->setParam (mrDenoise::learnIndex, 0.0f);
        runBlocks (*fx, flushL, flushR);
        CHECK (mrDenoise::readTelemetry (*fx).learned);
        CHECK (fx->saveState() == savedBefore);
    }

    // 5. Auto quiet-section estimator: adopts on empty insert, requires explicit accept when replacing Manual profile
    {
        auto fx = createEffect (EffectType::mrDenoise);
        fx->prepare (48000.0, 256);
        mrDenoise::setDetectionMode (*fx, mrDenoise::DetectionMode::autoDetect);
        std::vector<float> quietL (36000), quietR (36000);
        fillNoise (quietL, quietR, 0.03f, 888u);
        runBlocks (*fx, quietL, quietR);
        const auto t1 = mrDenoise::readTelemetry (*fx);
        CHECK (t1.learned);
        CHECK (t1.profileFromAuto);

        // Now learn a Manual profile and switch to Auto -> quieter gap sets autoCandidateReady instead of overwriting
        mrDenoise::setDetectionMode (*fx, mrDenoise::DetectionMode::manual);
        learnStationaryNoise (*fx, 48000.0, 0.08f, 999u);
        const auto manualState = fx->saveState();
        mrDenoise::setDetectionMode (*fx, mrDenoise::DetectionMode::autoDetect);
        std::vector<float> quiet2L (36000), quiet2R (36000);
        fillNoise (quiet2L, quiet2R, 0.02f, 1001u);
        runBlocks (*fx, quiet2L, quiet2R);
        const auto t2 = mrDenoise::readTelemetry (*fx);
        CHECK (t2.autoCandidateReady);
        CHECK_FALSE (t2.profileFromAuto); // Existing manual profile not silently overwritten!

        mrDenoise::acceptAutoCandidate (*fx);
        std::vector<float> flL (512, 0.0f), flR (512, 0.0f);
        runBlocks (*fx, flL, flR);
        CHECK (mrDenoise::readTelemetry (*fx).profileFromAuto);
        CHECK_FALSE (mrDenoise::readTelemetry (*fx).autoCandidateReady);
        CHECK (fx->saveState() != manualState);
    }

    // 6. Legacy v1 state migration + v2 mode extension round-trip + malformed state safety
    {
        auto fx = createEffect (EffectType::mrDenoise);
        fx->prepare (48000.0, 256);
        learnStationaryNoise (*fx);
        const auto v1Str = fx->saveState();
        REQUIRE (v1Str.rfind ("mrDenoise:v1:", 0) == 0);
        REQUIRE (v1Str.find (";v2:") == std::string::npos);

        mrDenoise::setDetectionMode (*fx, mrDenoise::DetectionMode::freeze);
        const auto v2Str = fx->saveState();
        REQUIRE (v2Str.rfind ("mrDenoise:v1:", 0) == 0);
        REQUIRE (v2Str.find (";v2:m=2") != std::string::npos);

        auto fx2 = createEffect (EffectType::mrDenoise);
        fx2->prepare (48000.0, 256);
        fx2->loadState (v2Str);
        CHECK (mrDenoise::detectionMode (*fx2) == mrDenoise::DetectionMode::freeze);
        CHECK (mrDenoise::readTelemetry (*fx2).learned);

        // Malformed state must not crash or corrupt valid state
        fx2->loadState ("garbage:broken:state");
        CHECK (mrDenoise::readTelemetry (*fx2).learned);
    }

    // 7. Block-length (1, 64, 127, 256, 512, 1024) & sample-rate (44.1, 48, 96 kHz) stability
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        for (int blk : { 1, 64, 127, 256, 512, 1024 })
        {
            auto fx = createEffect (EffectType::mrDenoise);
            fx->prepare (sr, blk);
            fx->setParam (mrDenoise::reductionDbIndex, 14.0f);
            fx->setParam (mrDenoise::hissOnIndex, 1.0f);
            fx->setParam (mrDenoise::warmthIndex, 25.0f);
            fx->setParam (mrDenoise::airDbIndex, 1.5f);
            std::vector<float> l (2048), r (2048);
            fillNoise (l, r, 0.04f, static_cast<std::uint32_t> (blk * 17));
            runBlocks (*fx, l, r, blk);
            for (float v : l) REQUIRE (std::isfinite (v));
            for (float v : r) REQUIRE (std::isfinite (v));
            REQUIRE (fx->latencySamples() == mrDenoise::reportedLatencySamples);
        }
    }
}
