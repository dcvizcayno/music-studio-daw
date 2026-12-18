#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrUtility.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <string>
#include <vector>

using Catch::Approx;
using namespace ms::dsp;

namespace
{
    void runInBlocks (Effect& fx, std::vector<float>& l, std::vector<float>& r, int blockSize = 256)
    {
        const int n = static_cast<int> (l.size());
        for (int pos = 0; pos < n; pos += blockSize)
        {
            const int chunk = std::min (blockSize, n - pos);
            fx.process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }
    }

    double rmsOf (const std::vector<float>& v, size_t from, size_t to)
    {
        to = std::min (to, v.size());
        if (to <= from)
            return 0.0;
        double acc = 0.0;
        for (size_t i = from; i < to; ++i)
            acc += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return std::sqrt (acc / static_cast<double> (to - from));
    }

    double sideRms (const std::vector<float>& l, const std::vector<float>& r, size_t from, size_t to)
    {
        to = std::min (to, std::min (l.size(), r.size()));
        if (to <= from)
            return 0.0;
        double acc = 0.0;
        for (size_t i = from; i < to; ++i)
        {
            const double s = 0.5 * (static_cast<double> (l[i]) - static_cast<double> (r[i]));
            acc += s * s;
        }
        return std::sqrt (acc / static_cast<double> (to - from));
    }
}

TEST_CASE ("Mr Utility neutral passthrough is bit-transparent with 0 latency", "[dsp][mrUtility]")
{
    auto fx = createEffect (EffectType::mrUtility);
    REQUIRE (fx != nullptr);
    REQUIRE (fx->latencySamples() == 0);
    REQUIRE (toString (EffectType::mrUtility) == std::string ("mrUtility"));
    REQUIRE (displayName (EffectType::mrUtility) == std::string ("Mr Utility"));
    REQUIRE (effectTypeFromString ("mrUtility") == EffectType::mrUtility);
    REQUIRE_FALSE (supportsSidechain (EffectType::mrUtility));

    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        fx->prepare (sr, 512);
        const int n = 4096;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            l[static_cast<size_t> (i)] = 0.5f * std::sin (2.0f * std::numbers::pi_v<float> * 440.0f * static_cast<float> (i) / static_cast<float> (sr));
            r[static_cast<size_t> (i)] = 0.35f * std::cos (2.0f * std::numbers::pi_v<float> * 660.0f * static_cast<float> (i) / static_cast<float> (sr));
        }
        const auto refL = l;
        const auto refR = r;
        runInBlocks (*fx, l, r);

        float maxDiff = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            maxDiff = std::max (maxDiff, std::fabs (l[static_cast<size_t> (i)] - refL[static_cast<size_t> (i)]));
            maxDiff = std::max (maxDiff, std::fabs (r[static_cast<size_t> (i)] - refR[static_cast<size_t> (i)]));
        }
        REQUIRE (maxDiff == 0.0f);
    }
}

TEST_CASE ("Mr Utility trim, width, mono, balance, polarity and swap", "[dsp][mrUtility]")
{
    auto fx = createEffect (EffectType::mrUtility);
    fx->prepare (48000.0, 256);

    SECTION ("Trim +6 dB and -12 dB")
    {
        fx->setParam (mrUtility::gainDbIndex, 6.0f);
        std::vector<float> l (4096, 0.25f), r (4096, -0.25f);
        runInBlocks (*fx, l, r);
        const float expected = 0.25f * std::pow (10.0f, 6.0f / 20.0f);
        REQUIRE (l.back() == Approx (expected).margin (1.0e-4f));
        REQUIRE (r.back() == Approx (-expected).margin (1.0e-4f));

        fx->setParam (mrUtility::gainDbIndex, -12.0f);
        std::fill (l.begin(), l.end(), 0.5f);
        std::fill (r.begin(), r.end(), 0.5f);
        runInBlocks (*fx, l, r);
        REQUIRE (l.back() == Approx (0.5f * std::pow (10.0f, -12.0f / 20.0f)).margin (1.0e-4f));
    }

    SECTION ("Stereo width 0% mono, 200% wide, and mono toggle override")
    {
        // Input L = 0.8, R = 0.2 -> Mid = 0.5, Side = 0.3
        fx->setParam (mrUtility::widthIndex, 0.0f);
        std::vector<float> l (4096, 0.8f), r (4096, 0.2f);
        runInBlocks (*fx, l, r);
        REQUIRE (l.back() == Approx (0.5f).margin (1.0e-4f));
        REQUIRE (r.back() == Approx (0.5f).margin (1.0e-4f));

        // 200% doubles side -> L = 0.5 + 0.6 = 1.1, R = 0.5 - 0.6 = -0.1 (mid stays 0.5)
        fx->setParam (mrUtility::widthIndex, 2.0f);
        std::fill (l.begin(), l.end(), 0.8f);
        std::fill (r.begin(), r.end(), 0.2f);
        runInBlocks (*fx, l, r);
        REQUIRE (l.back() == Approx (1.1f).margin (1.0e-4f));
        REQUIRE (r.back() == Approx (-0.1f).margin (1.0e-4f));
        REQUIRE (0.5f * (l.back() + r.back()) == Approx (0.5f).margin (1.0e-4f));

        // Mono toggle overrides width = 200%
        fx->setParam (mrUtility::monoIndex, 1.0f);
        std::fill (l.begin(), l.end(), 0.8f);
        std::fill (r.begin(), r.end(), 0.2f);
        runInBlocks (*fx, l, r);
        REQUIRE (l.back() == Approx (0.5f).margin (1.0e-4f));
        REQUIRE (r.back() == Approx (0.5f).margin (1.0e-4f));
    }

    SECTION ("Balance attenuates opposite channel without boosting unity")
    {
        fx->setParam (mrUtility::balanceIndex, -1.0f);
        std::vector<float> l (4096, 0.6f), r (4096, 0.6f);
        runInBlocks (*fx, l, r);
        REQUIRE (l.back() == Approx (0.6f).margin (1.0e-4f));
        REQUIRE (r.back() == Approx (0.0f).margin (1.0e-4f));

        fx->setParam (mrUtility::balanceIndex, 1.0f);
        std::fill (l.begin(), l.end(), 0.6f);
        std::fill (r.begin(), r.end(), 0.6f);
        runInBlocks (*fx, l, r);
        REQUIRE (l.back() == Approx (0.0f).margin (1.0e-4f));
        REQUIRE (r.back() == Approx (0.6f).margin (1.0e-4f));
    }

    SECTION ("Independent polarity invert is click-free and accurate")
    {
        std::vector<float> l (1024, 0.5f), r (1024, 0.5f);
        runInBlocks (*fx, l, r);   // prime glides at neutral

        fx->setParam (mrUtility::invertLIndex, 1.0f);
        std::fill (l.begin(), l.end(), 0.5f);
        std::fill (r.begin(), r.end(), 0.5f);
        fx->process (l.data(), r.data(), 1024, nullptr, nullptr, 120.0);

        // First sample must not jump instantaneously from +0.5 to -0.5
        float maxStep = 0.0f;
        for (size_t i = 1; i < l.size(); ++i)
            maxStep = std::max (maxStep, std::fabs (l[i] - l[i - 1]));
        REQUIRE (maxStep < 0.05f);

        // Settles to -0.5 on L and stays +0.5 on R
        std::vector<float> l2 (4096, 0.5f), r2 (4096, 0.5f);
        runInBlocks (*fx, l2, r2);
        REQUIRE (l2.back() == Approx (-0.5f).margin (1.0e-4f));
        REQUIRE (r2.back() == Approx (0.5f).margin (1.0e-4f));
    }

    SECTION ("Swap L/R swaps channels cleanly and applies after Invert L")
    {
        // Asymmetric pulse: L = +0.7, R = +0.2. Invert L -> L=-0.7, R=+0.2. Swap -> L=+0.2, R=-0.7.
        fx->setParam (mrUtility::invertLIndex, 1.0f);
        fx->setParam (mrUtility::swapLRIndex, 1.0f);
        std::vector<float> l (4096, 0.7f), r (4096, 0.2f);
        runInBlocks (*fx, l, r);
        REQUIRE (l.back() == Approx (0.2f).margin (1.0e-4f));
        REQUIRE (r.back() == Approx (-0.7f).margin (1.0e-4f));
    }

    SECTION ("Mono collapses side before Balance")
    {
        // L=0.8, R=0.2 -> Mono makes M=0.5 on both channels; hard left balance yields L=0.5, R=0.0
        fx->setParam (mrUtility::monoIndex, 1.0f);
        fx->setParam (mrUtility::balanceIndex, -1.0f);
        std::vector<float> l (4096, 0.8f), r (4096, 0.2f);
        runInBlocks (*fx, l, r);
        REQUIRE (l.back() == Approx (0.5f).margin (1.0e-4f));
        REQUIRE (r.back() == Approx (0.0f).margin (1.0e-4f));
    }
}

TEST_CASE ("Mr Utility phase correlation meter and NaN safety", "[dsp][mrUtility]")
{
    auto fx = createEffect (EffectType::mrUtility);
    fx->prepare (48000.0, 256);

    const int n = 48000;   // 1.0 s (>6x 150 ms EMA)
    std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
    for (int i = 0; i < n; ++i)
    {
        const float ph = 2.0f * std::numbers::pi_v<float> * 200.0f * static_cast<float> (i) / 48000.0f;
        l[static_cast<size_t> (i)] = 0.4f * std::sin (ph);
        r[static_cast<size_t> (i)] = 0.4f * std::sin (ph);
    }
    runInBlocks (*fx, l, r);
    REQUIRE (mrUtility::hasSignal (*fx));
    REQUIRE (mrUtility::correlation (*fx) == Approx (1.0f).margin (0.02f));

    // Invert R -> correlation drops to -1.0
    fx->setParam (mrUtility::invertRIndex, 1.0f);
    for (int i = 0; i < n; ++i)
    {
        const float ph = 2.0f * std::numbers::pi_v<float> * 200.0f * static_cast<float> (i) / 48000.0f;
        l[static_cast<size_t> (i)] = 0.4f * std::sin (ph);
        r[static_cast<size_t> (i)] = 0.4f * std::sin (ph);
    }
    runInBlocks (*fx, l, r);
    REQUIRE (mrUtility::hasSignal (*fx));
    REQUIRE (mrUtility::correlation (*fx) == Approx (-1.0f).margin (0.05f));

    // Reset + silence clears signal flag
    fx->reset();
    std::fill (l.begin(), l.end(), 0.0f);
    std::fill (r.begin(), r.end(), 0.0f);
    runInBlocks (*fx, l, r);
    REQUIRE_FALSE (mrUtility::hasSignal (*fx));
    REQUIRE (mrUtility::correlation (*fx) == Approx (0.0f));

    // NaN / Inf sanitization
    std::vector<float> badL { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 0.25f };
    std::vector<float> badR { -std::numeric_limits<float>::infinity(), 0.25f, std::numeric_limits<float>::quiet_NaN() };
    fx->process (badL.data(), badR.data(), 3, nullptr, nullptr, 120.0);
    for (int i = 0; i < 3; ++i)
    {
        REQUIRE (std::isfinite (badL[static_cast<size_t> (i)]));
        REQUIRE (std::isfinite (badR[static_cast<size_t> (i)]));
    }

    // Presets valid
    const auto& presets = builtInPresets (EffectType::mrUtility);
    REQUIRE (presets.size() == 6u);
    for (const auto& p : presets)
        REQUIRE (valuesFor (EffectType::mrUtility, p).size() == paramSpecs (EffectType::mrUtility).size());
}

TEST_CASE ("Mr Utility v5.1 22-parameter contract, Stereoize, 4-band side shaping and snapshots", "[dsp][mrUtility]")
{
    const auto& specs = paramSpecs (EffectType::mrUtility);
    REQUIRE (specs.size() == 22u);
    REQUIRE (specs[0].id  == std::string ("gainDb"));
    REQUIRE (specs[1].id  == std::string ("width"));
    REQUIRE (specs[2].id  == std::string ("balance"));
    REQUIRE (specs[3].id  == std::string ("invertL"));
    REQUIRE (specs[4].id  == std::string ("invertR"));
    REQUIRE (specs[5].id  == std::string ("mono"));
    REQUIRE (specs[6].id  == std::string ("swapLR"));
    REQUIRE (specs[7].id  == std::string ("stereoize"));
    REQUIRE (specs[8].id  == std::string ("amount"));
    REQUIRE (specs[9].id  == std::string ("delayMs"));
    REQUIRE (specs[10].id == std::string ("bandMode"));
    REQUIRE (specs[11].id == std::string ("band1Width"));
    REQUIRE (specs[12].id == std::string ("band2Width"));
    REQUIRE (specs[13].id == std::string ("band3Width"));
    REQUIRE (specs[14].id == std::string ("band4Width"));
    REQUIRE (specs[15].id == std::string ("band1On"));
    REQUIRE (specs[16].id == std::string ("band2On"));
    REQUIRE (specs[17].id == std::string ("band3On"));
    REQUIRE (specs[18].id == std::string ("band4On"));
    REQUIRE (specs[19].id == std::string ("split1"));
    REQUIRE (specs[20].id == std::string ("split2"));
    REQUIRE (specs[21].id == std::string ("split3"));

    SECTION ("Stereoize adds delayed HPF mid to side only, preserves center M, cancels in mono fold, and flushes cleanly")
    {
        constexpr double sr = 48000.0;
        auto fx = createEffect (EffectType::mrUtility);
        fx->prepare (sr, 256);
        REQUIRE (fx->latencySamples() == 0);

        const int n = 24000;
        std::vector<float> monoIn (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            monoIn[static_cast<size_t> (i)] = 0.4f * std::sin (2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float> (i) / static_cast<float> (sr));

        fx->setParam (mrUtility::stereoizeIndex, 1.0f);
        fx->setParam (mrUtility::amountIndex, 0.50f);
        fx->setParam (mrUtility::delayMsIndex, 14.0f);

        auto l = monoIn;
        auto r = monoIn;
        runInBlocks (*fx, l, r);

        // Side energy developed (> 0.05 RMS) while center M = (L + R) / 2 equals input bit-closely!
        CHECK (sideRms (l, r, 4000, 24000) > 0.08);
        float maxMidErr = 0.0f;
        for (size_t i = 4000; i < static_cast<size_t> (n); ++i)
            maxMidErr = std::max (maxMidErr, std::fabs (0.5f * (l[i] + r[i]) - monoIn[i]));
        CHECK (maxMidErr < 1.0e-5f);

        // Changing delay time mid-stream stays smooth (no huge spikes or NaNs)
        fx->setParam (mrUtility::delayMsIndex, 28.0f);
        auto l2 = monoIn, r2 = monoIn;
        runInBlocks (*fx, l2, r2);
        for (size_t i = 0; i < l2.size(); ++i)
        {
            REQUIRE (std::isfinite (l2[i]));
            REQUIRE (std::isfinite (r2[i]));
            REQUIRE (std::fabs (l2[i]) < 2.0f);
        }

        // Turning Stereoize off releases buffered audio cleanly: silence in -> silence out after glide settles
        fx->setParam (mrUtility::stereoizeIndex, 0.0f);
        std::vector<float> zL (4096, 0.0f), zR (4096, 0.0f);
        runInBlocks (*fx, zL, zR);
        // Re-enable on silence: must remain silent (no stale buffered burst!)
        fx->setParam (mrUtility::stereoizeIndex, 1.0f);
        std::vector<float> zL2 (2048, 0.0f), zR2 (2048, 0.0f);
        runInBlocks (*fx, zL2, zR2);
        CHECK (rmsOf (zL2, 0, zL2.size()) == 0.0);
        CHECK (rmsOf (zR2, 0, zR2.size()) == 0.0);

        // Mono fold at center balance cancels Stereoize completely and recovers original mid
        fx->reset();
        fx->setParam (mrUtility::stereoizeIndex, 1.0f);
        fx->setParam (mrUtility::amountIndex, 0.80f);
        fx->setParam (mrUtility::monoIndex, 1.0f);
        auto lm = monoIn, rm = monoIn;
        runInBlocks (*fx, lm, rm);
        float maxMonoErr = 0.0f;
        for (size_t i = 4000; i < static_cast<size_t> (n); ++i)
        {
            maxMonoErr = std::max (maxMonoErr, std::fabs (lm[i] - monoIn[i]));
            maxMonoErr = std::max (maxMonoErr, std::fabs (rm[i] - monoIn[i]));
        }
        CHECK (maxMonoErr < 1.0e-5f);
    }

    SECTION ("Four-band side shaping: side-only sweep ratios, bypass, disabled band, extreme splits, global width multiplier")
    {
        constexpr double sr = 48000.0;
        auto measureSideRatio = [&] (double freqHz, const std::array<float, 4>& w,
                                     const std::array<float, 4>& on, bool masterOn,
                                     float globalWidth, float s1 = 120.0f, float s2 = 650.0f, float s3 = 3600.0f) -> double
        {
            auto fx = createEffect (EffectType::mrUtility);
            fx->prepare (sr, 256);
            fx->setParam (mrUtility::widthIndex, globalWidth);
            fx->setParam (mrUtility::bandModeIndex, masterOn ? 1.0f : 0.0f);
            for (int b = 0; b < 4; ++b)
            {
                fx->setParam (mrUtility::band1WidthIndex + b, w[static_cast<size_t> (b)]);
                fx->setParam (mrUtility::band1OnIndex + b, on[static_cast<size_t> (b)]);
            }
            fx->setParam (mrUtility::split1Index, s1);
            fx->setParam (mrUtility::split2Index, s2);
            fx->setParam (mrUtility::split3Index, s3);

            const int n = 48000;
            std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
            for (int i = 0; i < n; ++i)
            {
                const float s = 0.5f * std::sin (2.0f * std::numbers::pi_v<float> * static_cast<float> (freqHz) * static_cast<float> (i) / static_cast<float> (sr));
                l[static_cast<size_t> (i)] = s;
                r[static_cast<size_t> (i)] = -s;
            }
            const double inSide = sideRms (l, r, 24000, 48000);
            runInBlocks (*fx, l, r);
            const double outSide = sideRms (l, r, 24000, 48000);
            return outSide / std::max (1.0e-12, inSide);
        };

        // Spec prototype reference: Wide above 120 Hz (0%, 78%, 125%, 155%) -> ~0.21 at 30 Hz, ~1.44 at 12 kHz
        const std::array<float, 4> wideW { 0.0f, 0.78f, 1.25f, 1.55f };
        const std::array<float, 4> allOn { 1.0f, 1.0f, 1.0f, 1.0f };
        const double ratio30 = measureSideRatio (30.0, wideW, allOn, true, 1.0f);
        const double ratio12k = measureSideRatio (12000.0, wideW, allOn, true, 1.0f);
        CHECK (ratio30 == Approx (0.21).margin (0.04));
        CHECK (ratio12k == Approx (1.44).margin (0.06));

        // Global width multiplier scales shaped side cleanly (0.5x)
        const double ratio12kHalf = measureSideRatio (12000.0, wideW, allOn, true, 0.5f);
        CHECK (ratio12kHalf == Approx (ratio12k * 0.5).margin (0.02));

        // Disabling Bass band returns Bass contribution to unity
        const double ratio30BassOff = measureSideRatio (30.0, wideW, { 0.0f, 1.0f, 1.0f, 1.0f }, true, 1.0f);
        CHECK (ratio30BassOff > 0.90);

        // Master bandMode off -> exact unity across all frequencies
        CHECK (measureSideRatio (30.0, wideW, allOn, false, 1.0f) == Approx (1.0).margin (1.0e-4));
        CHECK (measureSideRatio (12000.0, wideW, allOn, false, 1.0f) == Approx (1.0).margin (1.0e-4));

        // Extreme crossovers (60 / 400 / 2500 and 200 / 1200 / 7000) stay finite and well-behaved
        CHECK (std::isfinite (measureSideRatio (100.0, wideW, allOn, true, 1.0f, 60.0f, 400.0f, 2500.0f)));
        CHECK (std::isfinite (measureSideRatio (5000.0, wideW, allOn, true, 1.0f, 200.0f, 1200.0f, 7000.0f)));
    }

    SECTION ("Lock-free analyzer snapshot, sample peaks vs offline reference, irregular blocks and sample rates")
    {
        for (double sr : { 44100.0, 48000.0, 96000.0 })
        {
            auto fx = createEffect (EffectType::mrUtility);
            fx->prepare (sr, 512);

            const int n = 8192;
            std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
            for (int i = 0; i < n; ++i)
            {
                const double t = static_cast<double> (i) / sr;
                l[static_cast<size_t> (i)] = static_cast<float> (0.62 * std::sin (2.0 * std::numbers::pi * 330.0 * t));
                r[static_cast<size_t> (i)] = static_cast<float> (0.31 * std::cos (2.0 * std::numbers::pi * 440.0 * t));
            }

            // Irregular block sizes: 1, 13, 37, 64, 512
            const std::array<int, 5> blocks { 1, 13, 37, 64, 512 };
            int pos = 0;
            size_t bIdx = 0;
            while (pos < n)
            {
                const int chunk = std::min (blocks[bIdx % blocks.size()], n - pos);
                fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
                pos += chunk;
                ++bIdx;
            }

            mrUtility::AnalyzerSnapshot snap;
            REQUIRE (mrUtility::readAnalyzerSnapshot (*fx, snap));
            CHECK (snap.hasSignal);
            CHECK (snap.sampleRate == Approx (sr));
            CHECK (snap.validSamples == mrUtility::analyzerFftSize);
            CHECK (snap.sampleCounter == static_cast<std::uint64_t> (n));

            // Offline peak reference over the same metering window
            const int peakWin = static_cast<int> (std::clamp<std::int64_t> (std::llround (0.150 * sr), 256, 7200));
            const int pkStart = std::max (0, n - peakWin);
            float refPkL = 0.0f, refPkR = 0.0f;
            for (int i = pkStart; i < n; ++i)
            {
                refPkL = std::max (refPkL, std::fabs (l[static_cast<size_t> (i)]));
                refPkR = std::max (refPkR, std::fabs (r[static_cast<size_t> (i)]));
            }
            CHECK (snap.peakL == Approx (refPkL).margin (1.0e-6f));
            CHECK (snap.peakR == Approx (refPkR).margin (1.0e-6f));
            CHECK (mrUtility::peakLeft (*fx) == Approx (refPkL).margin (1.0e-6f));
            CHECK (mrUtility::peakRight (*fx) == Approx (refPkR).margin (1.0e-6f));
        }

        // Phase test: opposite polarity -> -1 correlation, Mono cancels, Invert L recovers +1
        auto fx = createEffect (EffectType::mrUtility);
        fx->prepare (48000.0, 256);
        const int n = 48000;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            const float x = 0.4f * std::sin (2.0f * std::numbers::pi_v<float> * 261.63f * static_cast<float> (i) / 48000.0f);
            l[static_cast<size_t> (i)] = x;
            r[static_cast<size_t> (i)] = -x;
        }
        auto l1 = l, r1 = r;
        runInBlocks (*fx, l1, r1);
        CHECK (mrUtility::correlation (*fx) == Approx (-1.0f).margin (0.02f));

        fx->reset();
        fx->setParam (mrUtility::monoIndex, 1.0f);
        auto l2 = l, r2 = r;
        runInBlocks (*fx, l2, r2);
        CHECK (rmsOf (l2, 2000, n) < 1.0e-6);

        fx->reset();
        fx->setParam (mrUtility::monoIndex, 0.0f);
        fx->setParam (mrUtility::invertLIndex, 1.0f);
        auto l3 = l, r3 = r;
        runInBlocks (*fx, l3, r3);
        CHECK (mrUtility::correlation (*fx) == Approx (1.0f).margin (0.02f));
    }
}
