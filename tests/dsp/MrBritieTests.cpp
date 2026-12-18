#include <ms/dsp/MrBritie.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>
#include <string>
#include <thread>
#include <vector>

using Catch::Approx;
using namespace ms::dsp;

namespace
{
    constexpr double kTwoPi = 2.0 * std::numbers::pi;

    void runBlocks (Effect& fx, std::vector<float>& l, std::vector<float>& r,
                    const float* scL = nullptr, const float* scR = nullptr, int block = 256)
    {
        const int n = static_cast<int> (l.size());
        for (int pos = 0; pos < n; pos += block)
        {
            const int chunk = std::min (block, n - pos);
            fx.process (l.data() + pos, r.data() + pos, chunk,
                        scL != nullptr ? scL + pos : nullptr,
                        scR != nullptr ? scR + pos : nullptr, 120.0);
        }
    }

    std::vector<float> makeSine (double sr, size_t n, double freqHz, float amp, double phase = 0.0)
    {
        std::vector<float> v (n);
        for (size_t i = 0; i < n; ++i)
            v[i] = amp * static_cast<float> (std::sin (kTwoPi * freqHz * static_cast<double> (i) / sr + phase));
        return v;
    }

    float rmsOf (const std::vector<float>& v, size_t from, size_t to)
    {
        double sum = 0.0;
        const size_t count = to > from ? to - from : 0;
        for (size_t i = from; i < to; ++i)
            sum += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return count > 0 ? static_cast<float> (std::sqrt (sum / static_cast<double> (count))) : 0.0f;
    }

    float toneAmp (const std::vector<float>& buf, double sr, double freqHz, size_t start, size_t count)
    {
        const size_t n = std::min (count, buf.size() > start ? buf.size() - start : 0);
        if (n == 0)
            return 0.0f;
        double cosSum = 0.0, sinSum = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double ang = kTwoPi * freqHz * static_cast<double> (i) / sr;
            cosSum += static_cast<double> (buf[start + i]) * std::cos (ang);
            sinSum += static_cast<double> (buf[start + i]) * std::sin (ang);
        }
        return static_cast<float> (2.0 * std::hypot (cosSum, sinSum) / static_cast<double> (n));
    }

    float toneDb (const std::vector<float>& buf, double sr, double freqHz, size_t start, size_t count)
    {
        return 20.0f * std::log10 (std::max (toneAmp (buf, sr, freqHz, start, count), 1.0e-12f));
    }

    float measureThdRatio (const std::vector<float>& buf, double sr, double f0, size_t start, size_t count)
    {
        const float h1 = toneAmp (buf, sr, f0, start, count);
        const float h2 = toneAmp (buf, sr, f0 * 2.0, start, count);
        const float h3 = toneAmp (buf, sr, f0 * 3.0, start, count);
        const float h4 = toneAmp (buf, sr, f0 * 4.0, start, count);
        const float h5 = toneAmp (buf, sr, f0 * 5.0, start, count);
        const float harm = std::sqrt (h2 * h2 + h3 * h3 + h4 * h4 + h5 * h5);
        return harm / std::max (h1, 1.0e-9f);
    }

    float maxAbsDiffDelayed (const std::vector<float>& out, const std::vector<float>& ref, size_t delay, size_t startOffset = 0)
    {
        float m = 0.0f;
        const size_t begin = delay + startOffset;
        for (size_t i = begin; i < out.size() && (i - delay) < ref.size(); ++i)
            m = std::max (m, std::fabs (out[i] - ref[i - delay]));
        return m;
    }

    float maxSampleStep (const std::vector<float>& buf, size_t from, size_t to)
    {
        float m = 0.0f;
        for (size_t i = from + 1; i < to && i < buf.size(); ++i)
            m = std::max (m, std::fabs (buf[i] - buf[i - 1]));
        return m;
    }

    float meanOf (const std::vector<float>& buf, size_t start, size_t count)
    {
        const size_t n = std::min (count, buf.size() > start ? buf.size() - start : 0);
        if (n == 0)
            return 0.0f;
        double sum = 0.0;
        for (size_t i = 0; i < n; ++i)
            sum += static_cast<double> (buf[start + i]);
        return static_cast<float> (sum / static_cast<double> (n));
    }

    // Exact analytical RBJ cookbook biquad magnitude response at freqHz (dB)
    float rbjMagDb (double b0, double b1, double b2, double a0, double a1, double a2, double sr, double freqHz)
    {
        const double w = kTwoPi * freqHz / sr;
        const std::complex<double> z1 (std::cos (-w), std::sin (-w));
        const std::complex<double> z2 = z1 * z1;
        const auto num = (b0 + b1 * z1 + b2 * z2) / a0;
        const auto den = 1.0 + (a1 / a0) * z1 + (a2 / a0) * z2;
        return static_cast<float> (20.0 * std::log10 (std::max (std::abs (num / den), 1.0e-12)));
    }

    float rbjHpfDb (double sr, double fc, double freqHz)
    {
        const double w = kTwoPi * fc / sr, c = std::cos (w), alpha = std::sin (w) / (2.0 * 0.7071067811865476);
        return rbjMagDb ((1.0 + c) * 0.5, -(1.0 + c), (1.0 + c) * 0.5, 1.0 + alpha, -2.0 * c, 1.0 - alpha, sr, freqHz);
    }

    float rbjLpfDb (double sr, double fc, double freqHz)
    {
        const double w = kTwoPi * fc / sr, c = std::cos (w), alpha = std::sin (w) / (2.0 * 0.7071067811865476);
        return rbjMagDb ((1.0 - c) * 0.5, 1.0 - c, (1.0 - c) * 0.5, 1.0 + alpha, -2.0 * c, 1.0 - alpha, sr, freqHz);
    }

    float rbjLowShelfDb (double sr, double fc, double gainDb, double freqHz)
    {
        const double A = std::pow (10.0, gainDb / 40.0);
        const double w = kTwoPi * fc / sr, c = std::cos (w);
        const double alpha = std::sin (w) * 0.5 * std::sqrt (2.0);
        const double sa = 2.0 * std::sqrt (A) * alpha;
        return rbjMagDb (A * ((A + 1.0) - (A - 1.0) * c + sa),
                         2.0 * A * ((A - 1.0) - (A + 1.0) * c),
                         A * ((A + 1.0) - (A - 1.0) * c - sa),
                         (A + 1.0) + (A - 1.0) * c + sa,
                         -2.0 * ((A - 1.0) + (A + 1.0) * c),
                         (A + 1.0) + (A - 1.0) * c - sa, sr, freqHz);
    }

    float rbjHighShelfDb (double sr, double fc, double gainDb, double freqHz)
    {
        const double A = std::pow (10.0, gainDb / 40.0);
        const double w = kTwoPi * fc / sr, c = std::cos (w);
        const double alpha = std::sin (w) * 0.5 * std::sqrt (2.0);
        const double sa = 2.0 * std::sqrt (A) * alpha;
        return rbjMagDb (A * ((A + 1.0) + (A - 1.0) * c + sa),
                         -2.0 * A * ((A - 1.0) + (A + 1.0) * c),
                         A * ((A + 1.0) + (A - 1.0) * c - sa),
                         (A + 1.0) - (A - 1.0) * c + sa,
                         2.0 * ((A - 1.0) - (A + 1.0) * c),
                         (A + 1.0) - (A - 1.0) * c - sa, sr, freqHz);
    }

    float rbjPeakDb (double sr, double fc, double q, double gainDb, double freqHz)
    {
        const double A = std::pow (10.0, gainDb / 40.0);
        const double w = kTwoPi * fc / sr, c = std::cos (w), alpha = std::sin (w) / (2.0 * q);
        return rbjMagDb (1.0 + alpha * A, -2.0 * c, 1.0 - alpha * A,
                         1.0 + alpha / A, -2.0 * c, 1.0 - alpha / A, sr, freqHz);
    }

    int findImpulsePeakIndex (const std::vector<float>& buf)
    {
        int best = -1;
        float bestAbs = 0.0f;
        for (size_t i = 0; i < buf.size(); ++i)
        {
            const float a = std::fabs (buf[i]);
            if (a > bestAbs)
            {
                bestAbs = a;
                best = static_cast<int> (i);
            }
        }
        return best;
    }
}

// =================================================================================================
// A01: Registration, 34-param contract, aliases, telemetry & constant 48-sample latency
// =================================================================================================
TEST_CASE ("Mr Britie A01 registry, 34-param contract, aliases and constant 48-sample latency", "[dsp][britie][mrBritie]")
{
    CHECK (allEffectTypes.size() == 47);
    CHECK (std::string (toString (EffectType::mrBritie)) == "mrBritie");
    CHECK (std::string (displayName (EffectType::mrBritie)) == "Mr Britie");
    CHECK_FALSE (std::string (describe (EffectType::mrBritie)).empty());
    CHECK (effectTypeFromString ("mrBritie") == EffectType::mrBritie);
    CHECK (effectTypeFromString ("mr_britie") == EffectType::mrBritie);
    CHECK (effectTypeFromString ("native:mr_britie") == EffectType::mrBritie);
    CHECK (supportsSidechain (EffectType::mrBritie));

    const auto& specs = paramSpecs (EffectType::mrBritie);
    REQUIRE (specs.size() == static_cast<size_t> (mrBritie::paramCount));
    REQUIRE (specs.size() == 34);

    const std::array<const char*, 34> expectedIds {
        "via_preamp", "pre_amp_in", "pre_mic", "pre_gain", "pre_filters_in",
        "pre_hpf", "pre_lpf", "pre_phase", "pre_output", "pre_os",
        "ch_in", "ch_mic", "ch_gain", "ch_hpf", "ch_low_freq",
        "ch_low_gain", "ch_mid_freq", "ch_mid_gain", "ch_high_gain", "ch_trim", "ch_os",
        "dyn_in", "lim_thresh", "lim_recovery", "comp_thresh", "comp_recovery",
        "comp_ratio", "dyn_mix", "dyn_gain", "sc_low", "sc_mid", "sc_high", "dyn_ext", "dyn_os"
    };

    for (size_t i = 0; i < specs.size(); ++i)
    {
        CHECK (std::string (specs[i].id) == expectedIds[i]);
        CHECK (paramIndex (EffectType::mrBritie, expectedIds[i]) == static_cast<int> (i));
        CHECK (specs[i].min < specs[i].max);
        CHECK (specs[i].defaultValue >= specs[i].min);
        CHECK (specs[i].defaultValue <= specs[i].max);
    }

    // Verify Init / Clean defaults
    CHECK (specs[mrBritie::viaPreampIndex].defaultValue == Approx (0.0f));
    CHECK (specs[mrBritie::preAmpInIndex].defaultValue == Approx (1.0f));
    CHECK (specs[mrBritie::preFiltersInIndex].defaultValue == Approx (1.0f));
    CHECK (specs[mrBritie::preGainIndex].defaultValue == Approx (4.0f));
    CHECK (specs[mrBritie::preHpfIndex].defaultValue == Approx (0.0f));
    CHECK (specs[mrBritie::preLpfIndex].defaultValue == Approx (0.0f));
    CHECK (specs[mrBritie::chInIndex].defaultValue == Approx (0.0f));
    CHECK (specs[mrBritie::dynInIndex].defaultValue == Approx (0.0f));
    CHECK (specs[mrBritie::limThreshIndex].defaultValue == Approx (0.0f));
    CHECK (specs[mrBritie::limRecoveryIndex].defaultValue == Approx (1.0f));
    CHECK (specs[mrBritie::compThreshIndex].defaultValue == Approx (0.0f));
    CHECK (specs[mrBritie::compRecoveryIndex].defaultValue == Approx (1.0f));
    CHECK (specs[mrBritie::compRatioIndex].defaultValue == Approx (1.0f));
    CHECK (specs[mrBritie::dynMixIndex].defaultValue == Approx (1.0f));
    CHECK (specs[mrBritie::dynGainIndex].defaultValue == Approx (0.0f));

    // Verify choice counts and key labels verbatim
    CHECK (choiceCount (specs[mrBritie::preGainIndex]) == 13);
    CHECK (choiceName (specs[mrBritie::preGainIndex], 0.0f) == "-20 dB");
    CHECK (choiceName (specs[mrBritie::preGainIndex], 4.0f) == "0 dB");
    CHECK (choiceName (specs[mrBritie::preGainIndex], 12.0f) == "+40 dB");

    CHECK (choiceCount (specs[mrBritie::preHpfIndex]) == 5);
    CHECK (choiceName (specs[mrBritie::preHpfIndex], 0.0f) == "Off");
    CHECK (choiceName (specs[mrBritie::preHpfIndex], 4.0f) == "360 Hz");

    CHECK (choiceCount (specs[mrBritie::preLpfIndex]) == 5);
    CHECK (choiceName (specs[mrBritie::preLpfIndex], 1.0f) == "8 kHz");
    CHECK (choiceName (specs[mrBritie::preLpfIndex], 4.0f) == "2 kHz");

    CHECK (choiceCount (specs[mrBritie::chHpfIndex]) == 5);
    CHECK (choiceName (specs[mrBritie::chHpfIndex], 1.0f) == "50 Hz");
    CHECK (choiceName (specs[mrBritie::chHpfIndex], 4.0f) == "300 Hz");

    CHECK (choiceCount (specs[mrBritie::chLowFreqIndex]) == 5);
    CHECK (choiceName (specs[mrBritie::chLowFreqIndex], 1.0f) == "35 Hz");
    CHECK (choiceName (specs[mrBritie::chLowFreqIndex], 4.0f) == "220 Hz");

    CHECK (choiceCount (specs[mrBritie::chMidFreqIndex]) == 7);
    CHECK (choiceName (specs[mrBritie::chMidFreqIndex], 1.0f) == "360 Hz");
    CHECK (choiceName (specs[mrBritie::chMidFreqIndex], 6.0f) == "7.2 kHz");

    CHECK (choiceCount (specs[mrBritie::limThreshIndex]) == 23);
    CHECK (choiceName (specs[mrBritie::limThreshIndex], 0.0f) == "+15.0 dBr");
    CHECK (choiceName (specs[mrBritie::limThreshIndex], 22.0f) == "+4.0 dBr");

    CHECK (choiceCount (specs[mrBritie::limRecoveryIndex]) == 6);
    CHECK (choiceName (specs[mrBritie::limRecoveryIndex], 0.0f) == "50 ms");
    CHECK (choiceName (specs[mrBritie::limRecoveryIndex], 4.0f) == "Auto1");
    CHECK (choiceName (specs[mrBritie::limRecoveryIndex], 5.0f) == "Auto2");

    CHECK (choiceCount (specs[mrBritie::compThreshIndex]) == 16);
    CHECK (choiceName (specs[mrBritie::compThreshIndex], 0.0f) == "+10 dBr");
    CHECK (choiceName (specs[mrBritie::compThreshIndex], 4.0f) == "+2 dBr");
    CHECK (choiceName (specs[mrBritie::compThreshIndex], 15.0f) == "-20 dBr");

    CHECK (choiceCount (specs[mrBritie::compRecoveryIndex]) == 6);
    CHECK (choiceName (specs[mrBritie::compRecoveryIndex], 0.0f) == "100 ms");
    CHECK (choiceName (specs[mrBritie::compRecoveryIndex], 3.0f) == "1500 ms");
    CHECK (choiceName (specs[mrBritie::compRecoveryIndex], 5.0f) == "Auto2");

    CHECK (choiceCount (specs[mrBritie::compRatioIndex]) == 5);
    CHECK (choiceName (specs[mrBritie::compRatioIndex], 0.0f) == "1.5:1");
    CHECK (choiceName (specs[mrBritie::compRatioIndex], 4.0f) == "6:1");

    auto fx = createEffect (EffectType::mrBritie);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 256);
    CHECK (fx->latencySamples() == 48);

    // Non-MrBritie effect returns safe default telemetry
    auto other = createEffect (EffectType::mrGlue);
    REQUIRE (other != nullptr);
    const auto otherTel = mrBritie::readTelemetry (*other);
    CHECK (otherTel.compGrDb == 0.0f);
    CHECK (otherTel.limGrDb == 0.0f);
    CHECK (otherTel.totalWetGrDb == 0.0f);
    CHECK_FALSE (otherTel.overload);
    mrBritie::clearOverload (*other);
}

// =================================================================================================
// A02: Signal flow, bypass independence, and < -100 dBFS transparent nulls
// =================================================================================================
TEST_CASE ("Mr Britie A02 routing, bypass independence and transparent nulls below -100 dBFS", "[dsp][britie][mrBritie]")
{
    constexpr double sr = 48000.0;
    constexpr size_t n = 4096;
    const auto src = makeSine (sr, n, 750.0, 0.25f); // -12 dBFS

    SECTION ("Init / Clean nulls below -100 dBFS against 48-sample delayed reference")
    {
        auto fx = createEffect (EffectType::mrBritie);
        fx->prepare (sr, 256);
        auto l = src, r = src;
        runBlocks (*fx, l, r);
        const float err = maxAbsDiffDelayed (l, src, 48);
        CHECK (err < 1.0e-5f); // -100 dBFS = 1e-5
    }

    SECTION ("Direct (via_preamp=0) bypasses AMP, FILTERS, PHASE and OUTPUT")
    {
        auto fx = createEffect (EffectType::mrBritie);
        fx->prepare (sr, 256);
        fx->setParam (mrBritie::viaPreampIndex, 0.0f);
        fx->setParam (mrBritie::preAmpInIndex, 1.0f);
        fx->setParam (mrBritie::preMicIndex, 1.0f);
        fx->setParam (mrBritie::preGainIndex, 10.0f); // +30 dB
        fx->setParam (mrBritie::preFiltersInIndex, 1.0f);
        fx->setParam (mrBritie::preHpfIndex, 4.0f);   // 360 Hz
        fx->setParam (mrBritie::preLpfIndex, 4.0f);   // 2 kHz
        fx->setParam (mrBritie::prePhaseIndex, 1.0f);
        fx->setParam (mrBritie::preOutputIndex, 12.0f);
        fx->reset();

        auto l = src, r = src;
        runBlocks (*fx, l, r);
        CHECK (maxAbsDiffDelayed (l, src, 48) < 1.0e-5f);
    }

    SECTION ("Via Preamp neutral settings null below -100 dBFS")
    {
        auto fx = createEffect (EffectType::mrBritie);
        fx->prepare (sr, 256);
        fx->setParam (mrBritie::viaPreampIndex, 1.0f);
        fx->setParam (mrBritie::preAmpInIndex, 1.0f);
        fx->setParam (mrBritie::preMicIndex, 0.0f);
        fx->setParam (mrBritie::preGainIndex, 4.0f); // 0 dB
        fx->setParam (mrBritie::preFiltersInIndex, 1.0f);
        fx->setParam (mrBritie::preHpfIndex, 0.0f);
        fx->setParam (mrBritie::preLpfIndex, 0.0f);
        fx->setParam (mrBritie::prePhaseIndex, 0.0f);
        fx->setParam (mrBritie::preOutputIndex, 0.0f);
        fx->reset();

        auto l = src, r = src;
        runBlocks (*fx, l, r);
        CHECK (maxAbsDiffDelayed (l, src, 48) < 1.0e-5f);
    }

    SECTION ("Via Preamp PHASE and OUTPUT still work when both AMP IN and FILTERS IN are OFF")
    {
        auto fx = createEffect (EffectType::mrBritie);
        fx->prepare (sr, 256);
        fx->setParam (mrBritie::viaPreampIndex, 1.0f);
        fx->setParam (mrBritie::preAmpInIndex, 0.0f);
        fx->setParam (mrBritie::preGainIndex, 10.0f); // ignored because AMP IN is off
        fx->setParam (mrBritie::preFiltersInIndex, 0.0f);
        fx->setParam (mrBritie::preHpfIndex, 4.0f);   // ignored because FILTERS IN is off
        fx->setParam (mrBritie::prePhaseIndex, 1.0f);
        fx->setParam (mrBritie::preOutputIndex, 6.0206f); // ~2x
        fx->reset();

        auto l = src, r = src;
        runBlocks (*fx, l, r);
        float maxErr = 0.0f;
        for (size_t i = 48; i < n; ++i)
            maxErr = std::max (maxErr, std::fabs (l[i] - (-2.0f * src[i - 48])));
        CHECK (maxErr < 2.0e-3f);
    }

    SECTION ("Channel bypass skips amp, gain, EQ and trim; Dynamics bypass skips Comp, Lim, MIX and GAIN")
    {
        auto fx = createEffect (EffectType::mrBritie);
        fx->prepare (sr, 256);
        fx->setParam (mrBritie::chInIndex, 0.0f);
        fx->setParam (mrBritie::chMicIndex, 1.0f);
        fx->setParam (mrBritie::chGainIndex, 18.0f);
        fx->setParam (mrBritie::chLowFreqIndex, 3.0f);
        fx->setParam (mrBritie::chLowGainIndex, 12.0f);
        fx->setParam (mrBritie::chTrimIndex, -12.0f);
        fx->setParam (mrBritie::dynInIndex, 0.0f);
        fx->setParam (mrBritie::compThreshIndex, 15.0f);
        fx->setParam (mrBritie::limThreshIndex, 22.0f);
        fx->setParam (mrBritie::dynGainIndex, 18.0f);
        fx->reset();

        auto l = src, r = src;
        runBlocks (*fx, l, r);
        CHECK (maxAbsDiffDelayed (l, src, 48) < 1.0e-5f);
        const auto tel = mrBritie::readTelemetry (*fx);
        CHECK (tel.compGrDb == 0.0f);
        CHECK (tel.limGrDb == 0.0f);
        CHECK (tel.totalWetGrDb == 0.0f);
    }

    SECTION ("Dynamics MIX=0 + GAIN=0 nulls below -100 dBFS even under heavy GR, and GAIN is post-MIX")
    {
        auto fx = createEffect (EffectType::mrBritie);
        fx->prepare (sr, 256);
        fx->setParam (mrBritie::dynInIndex, 1.0f);
        fx->setParam (mrBritie::compThreshIndex, 15.0f); // -20 dBr = -38 dBFS
        fx->setParam (mrBritie::compRatioIndex, 4.0f);   // 6:1
        fx->setParam (mrBritie::limThreshIndex, 22.0f);  // +4 dBr = -14 dBFS
        fx->setParam (mrBritie::dynMixIndex, 0.0f);
        fx->setParam (mrBritie::dynGainIndex, 0.0f);
        fx->reset();

        auto l = src, r = src;
        runBlocks (*fx, l, r);
        CHECK (maxAbsDiffDelayed (l, src, 48) < 1.0e-5f);
        // Wet meters still report wet-path GR even at MIX=0%
        const auto tel0 = mrBritie::readTelemetry (*fx);
        CHECK (tel0.compGrDb < -10.0f);

        // Now set GAIN = +6 dB with MIX = 0%: output rises by +6 dB, wet GR unchanged!
        fx->setParam (mrBritie::dynGainIndex, 6.0206f);
        fx->reset();
        auto l2 = src, r2 = src;
        runBlocks (*fx, l2, r2);
        const auto tel6 = mrBritie::readTelemetry (*fx);
        CHECK (tel6.compGrDb == Approx (tel0.compGrDb).margin (0.05f));
        CHECK (tel6.limGrDb == Approx (tel0.limGrDb).margin (0.05f));
        float maxGainErr = 0.0f;
        for (size_t i = 48; i < n; ++i)
            maxGainErr = std::max (maxGainErr, std::fabs (l2[i] - (2.0f * src[i - 48])));
        CHECK (maxGainErr < 2.0e-3f);
    }
}

TEST_CASE ("Mr Britie A02 all 32 topology combinations align at exactly 48 samples and null when neutral", "[dsp][britie][mrBritie]")
{
    constexpr double sr = 48000.0;
    constexpr size_t n = 4096;
    const auto src = makeSine (sr, n, 750.0, 0.25f); // -12 dBFS, below every default threshold knee

    for (int mask = 0; mask < 32; ++mask)
    {
        const bool via      = (mask & 1) != 0;
        const bool ampIn    = (mask & 2) != 0;
        const bool filtIn   = (mask & 4) != 0;
        const bool chIn     = (mask & 8) != 0;
        const bool dynIn    = (mask & 16) != 0;

        auto setup = [&] (Effect& fx)
        {
            fx.setParam (mrBritie::viaPreampIndex, via ? 1.0f : 0.0f);
            fx.setParam (mrBritie::preAmpInIndex, ampIn ? 1.0f : 0.0f);
            fx.setParam (mrBritie::preFiltersInIndex, filtIn ? 1.0f : 0.0f);
            fx.setParam (mrBritie::chInIndex, chIn ? 1.0f : 0.0f);
            fx.setParam (mrBritie::dynInIndex, dynIn ? 1.0f : 0.0f);
            fx.reset();
        };

        INFO ("mask=" << mask << " via=" << via << " ampIn=" << ampIn << " filtIn=" << filtIn
              << " chIn=" << chIn << " dynIn=" << dynIn);

        // Exact 48-sample impulse alignment
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 256);
            setup (*fx);
            CHECK (fx->latencySamples() == 48);

            std::vector<float> l (256, 0.0f), r (256, 0.0f);
            l[0] = r[0] = 0.25f;
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
            CHECK (findImpulsePeakIndex (l) == 48);
            CHECK (findImpulsePeakIndex (r) == 48);
            for (size_t i = 0; i < l.size(); ++i)
            {
                REQUIRE (std::isfinite (l[i]));
                REQUIRE (std::isfinite (r[i]));
            }
        }

        // Neutral gains and filters (defaults) null below -100 dBFS against the 48-sample delayed reference
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 256);
            setup (*fx);
            auto l = src, r = src;
            runBlocks (*fx, l, r);
            for (size_t i = 0; i < n; ++i)
            {
                REQUIRE (std::isfinite (l[i]));
                REQUIRE (std::isfinite (r[i]));
            }
            CHECK (maxAbsDiffDelayed (l, src, 48) < 1.0e-5f);
            CHECK (maxAbsDiffDelayed (r, src, 48) < 1.0e-5f);
        }
    }
}

// =================================================================================================
// A03: Preamp gain steps, Line vs Mic saturation, and exact RBJ EQ curves
// =================================================================================================
TEST_CASE ("Mr Britie A03 preamp gain steps, Line vs Mic coloration and exact RBJ filter/EQ curves", "[dsp][britie][mrBritie]")
{
    constexpr double sr = 48000.0;

    SECTION ("All 13 preamp gain steps (-20..+40 dB in 5 dB steps) are accurate")
    {
        constexpr size_t n = 4096;
        // Small linear probe (-50 dBFS = 0.003162 peak) so even +40 dB stays below -10 dBFS
        const auto src = makeSine (sr, n, 1000.0, 0.00316228f);
        const float srcDb = toneDb (src, sr, 1000.0, 1024, 2400);

        for (int step = 0; step < 13; ++step)
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 256);
            fx->setParam (mrBritie::viaPreampIndex, 1.0f);
            fx->setParam (mrBritie::preAmpInIndex, 1.0f);
            fx->setParam (mrBritie::preMicIndex, 0.0f);
            fx->setParam (mrBritie::preGainIndex, static_cast<float> (step));
            fx->reset();

            auto l = src, r = src;
            runBlocks (*fx, l, r);
            const float outDb = toneDb (l, sr, 1000.0, 1024, 2400);
            const float expectedDb = -20.0f + 5.0f * static_cast<float> (step);
            INFO ("step=" << step << " expected=" << expectedDb << " measured=" << (outDb - srcDb));
            CHECK ((outDb - srcDb) == Approx (expectedDb).margin (0.15f));
        }
    }

    SECTION ("Line stays clean while Mic adds smooth asymmetric harmonics at equal nominal level")
    {
        constexpr size_t n = 16384;
        const auto src = makeSine (sr, n, 1000.0, 0.12589f); // -18 dBFS nominal

        auto measureMode = [&] (bool viaPre, bool micMode, float& fundDb, float& dc) -> float
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 256);
            if (viaPre)
            {
                fx->setParam (mrBritie::viaPreampIndex, 1.0f);
                fx->setParam (mrBritie::preAmpInIndex, 1.0f);
                fx->setParam (mrBritie::preMicIndex, micMode ? 1.0f : 0.0f);
            }
            else
            {
                fx->setParam (mrBritie::chInIndex, 1.0f);
                fx->setParam (mrBritie::chMicIndex, micMode ? 1.0f : 0.0f);
            }
            fx->reset();

            auto l = src, r = src;
            runBlocks (*fx, l, r);
            fundDb = toneDb (l, sr, 1000.0, 8192, 4800);
            dc = std::fabs (meanOf (l, 8192, 4800));
            return measureThdRatio (l, sr, 1000.0, 8192, 4800);
        };

        for (const bool viaPre : { true, false })
        {
            float lineFund = 0.0f, micFund = 0.0f, lineDc = 0.0f, micDc = 0.0f;
            const float lineThd = measureMode (viaPre, false, lineFund, lineDc);
            const float micThd  = measureMode (viaPre, true,  micFund,  micDc);
            INFO ("viaPre=" << viaPre << " lineThd=" << lineThd << " micThd=" << micThd
                  << " fundDiff=" << (micFund - lineFund) << " micDc=" << micDc);
            CHECK (lineThd < 1.0e-4f);
            CHECK (micThd > 0.004f); // > 0.4% warm harmonics in Mic mode
            CHECK (std::fabs (micFund - lineFund) < 0.25f);
            CHECK (micDc < 1.0e-4f); // < -80 dBFS DC
        }
    }

    SECTION ("Preamp HPF/LPF and Channel HPF/LOW/MID/HIGH match analytical RBJ within 0.5 dB")
    {
        auto measureToneGainDb = [] (Effect& fx, double testSr, double freqHz) -> float
        {
            constexpr size_t n = 12288;
            auto l = makeSine (testSr, n, freqHz, 0.1f);
            auto r = l;
            fx.reset();
            runBlocks (fx, l, r);
            return toneDb (l, testSr, freqHz, 4096, 4800) - (-20.0f);
        };

        // Preamp HPF (160 Hz) & LPF (4 kHz) across sample rates
        for (const double testSr : { 44100.0, 48000.0, 88200.0, 96000.0 })
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (testSr, 256);
            fx->setParam (mrBritie::viaPreampIndex, 1.0f);
            fx->setParam (mrBritie::preFiltersInIndex, 1.0f);
            fx->setParam (mrBritie::preHpfIndex, 3.0f); // 160 Hz
            fx->setParam (mrBritie::preLpfIndex, 3.0f); // 4 kHz

            for (const double f : { 80.0, 160.0, 1000.0, 4000.0, 8000.0 })
            {
                const float measured = measureToneGainDb (*fx, testSr, f);
                const float expected = rbjHpfDb (testSr, 160.0, f) + rbjLpfDb (testSr, 4000.0, f);
                INFO ("sr=" << testSr << " f=" << f << " meas=" << measured << " exp=" << expected);
                CHECK (measured == Approx (expected).margin (0.5f));
            }
        }

        // Verify Preamp LPF exact order: 1=8k, 2=6k, 3=4k, 4=2k (monotonically darker at 4 kHz)
        {
            float prevDb = 10.0f;
            for (int lpfIdx = 1; lpfIdx <= 4; ++lpfIdx)
            {
                auto fx = createEffect (EffectType::mrBritie);
                fx->prepare (sr, 256);
                fx->setParam (mrBritie::viaPreampIndex, 1.0f);
                fx->setParam (mrBritie::preFiltersInIndex, 1.0f);
                fx->setParam (mrBritie::preLpfIndex, static_cast<float> (lpfIdx));
                const float g4k = measureToneGainDb (*fx, sr, 4000.0);
                CHECK (g4k < prevDb - 0.5f);
                prevDb = g4k;
            }
        }

        // Channel EQ bands: HPF 80 Hz, LOW 110 Hz +6 dB, MID 1.6 kHz -6 dB (Q=0.8), HIGH 10 kHz +6 dB
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 256);
            fx->setParam (mrBritie::chInIndex, 1.0f);
            fx->setParam (mrBritie::chHpfIndex, 2.0f);     // 80 Hz
            fx->setParam (mrBritie::chLowFreqIndex, 3.0f); // 110 Hz
            fx->setParam (mrBritie::chLowGainIndex, 6.0f);
            fx->setParam (mrBritie::chMidFreqIndex, 3.0f); // 1.6 kHz
            fx->setParam (mrBritie::chMidGainIndex, -6.0f);
            fx->setParam (mrBritie::chHighGainIndex, 6.0f);

            for (const double f : { 40.0, 80.0, 110.0, 500.0, 1600.0, 5000.0, 10000.0 })
            {
                const float measured = measureToneGainDb (*fx, sr, f);
                const float expected = rbjHpfDb (sr, 80.0, f)
                                     + rbjLowShelfDb (sr, 110.0, 6.0, f)
                                     + rbjPeakDb (sr, 1600.0, 0.8, -6.0, f)
                                     + rbjHighShelfDb (sr, 10000.0, 6.0, f);
                INFO ("Channel EQ f=" << f << " meas=" << measured << " exp=" << expected);
                CHECK (measured == Approx (expected).margin (0.5f));
            }
        }

        // Channel LOW/MID Off truly bypasses filter while retaining gain parameter
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 256);
            fx->setParam (mrBritie::chInIndex, 1.0f);
            fx->setParam (mrBritie::chLowFreqIndex, 0.0f);
            fx->setParam (mrBritie::chLowGainIndex, 12.0f);
            fx->setParam (mrBritie::chMidFreqIndex, 0.0f);
            fx->setParam (mrBritie::chMidGainIndex, -12.0f);
            fx->reset();

            CHECK (fx->param (mrBritie::chLowGainIndex) == Approx (12.0f));
            CHECK (fx->param (mrBritie::chMidGainIndex) == Approx (-12.0f));

            const auto src = makeSine (sr, 4096, 110.0, 0.2f);
            auto l = src, r = src;
            runBlocks (*fx, l, r);
            CHECK (maxAbsDiffDelayed (l, src, 48) < 1.0e-5f);
        }
    }
}

// =================================================================================================
// A04: Dynamics calibration, ratios, manual recovery (1/e), Auto1/Auto2, dual GR meters & overload
// =================================================================================================
TEST_CASE ("Mr Britie A04 dynamics calibration, 1/R slopes, manual recovery, Auto1/Auto2 and meters", "[dsp][britie][mrBritie]")
{
    constexpr double sr = 48000.0;

    SECTION ("Calibration 0 dBr = -18 dBFS and CW direction increases GR on both Comp and Lim")
    {
        constexpr size_t n = 16384;
        // -10 dBFS peak sine (0.31623): above Comp -16 dBFS (+2 dBr, idx=4), below Comp -8 dBFS (+10 dBr, idx=0)
        const auto tone = makeSine (sr, n, 1000.0, 0.31623f);

        auto measureCompGr = [&] (int compIdx) -> float
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 256);
            fx->setParam (mrBritie::dynInIndex, 1.0f);
            fx->setParam (mrBritie::compThreshIndex, static_cast<float> (compIdx));
            fx->setParam (mrBritie::compRatioIndex, 3.0f); // 4:1
            fx->setParam (mrBritie::limThreshIndex, 0.0f); // +15 dBr = -3 dBFS (above tone)
            fx->reset();
            auto l = tone, r = tone;
            runBlocks (*fx, l, r);
            return mrBritie::readTelemetry (*fx).compGrDb;
        };

        const float grAtPlus10Dbr = measureCompGr (0);  // -8 dBFS thresh -> tone (-10) near knee bottom
        const float grAtPlus2Dbr  = measureCompGr (4);  // -16 dBFS thresh -> +6 dB over -> ~ -4.5 dB GR
        const float grAtMinus20Dbr = measureCompGr (15); // -38 dBFS thresh -> +28 dB over -> ~ -21 dB GR

        CHECK (grAtPlus10Dbr > -0.5f);
        CHECK (grAtPlus2Dbr == Approx (-4.5f).margin (0.5f));
        CHECK (grAtMinus20Dbr < grAtPlus2Dbr - 12.0f);

        // Limiter CW direction: idx 0 (+15 dBr = -3 dBFS) vs idx 22 (+4 dBr = -14 dBFS) on -6 dBFS tone (0.50119)
        const auto hotTone = makeSine (sr, n, 1000.0, 0.50119f);
        auto measureLimGr = [&] (int limIdx) -> float
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 256);
            fx->setParam (mrBritie::dynInIndex, 1.0f);
            fx->setParam (mrBritie::compThreshIndex, 0.0f);
            fx->setParam (mrBritie::compRatioIndex, 0.0f);
            fx->setParam (mrBritie::dynExtIndex, 1.0f); // silent ext key -> zero Comp GR so pure Limiter is measured
            fx->setParam (mrBritie::limThreshIndex, static_cast<float> (limIdx));
            fx->reset();
            std::vector<float> zeroSc (n, 0.0f);
            auto l = hotTone, r = hotTone;
            runBlocks (*fx, l, r, zeroSc.data(), zeroSc.data());
            const auto tel = mrBritie::readTelemetry (*fx);
            CHECK (tel.compGrDb == 0.0f);
            return tel.limGrDb;
        };

        const float limAtPlus15 = measureLimGr (0);  // -3 dBFS thresh -> tone at -6 -> 0 dB GR
        const float limAtPlus4  = measureLimGr (22); // -14 dBFS thresh -> +8 dB over -> ~ -7.6 dB GR
        CHECK (limAtPlus15 == Approx (0.0f).margin (0.05f));
        CHECK (limAtPlus4 == Approx (-7.6f).margin (0.5f));
    }

    SECTION ("Steady-state Compressor slope within 5% of 1/R across all 5 ratios (1.5, 2, 3, 4, 6:1)")
    {
        constexpr size_t n = 16384;
        const std::array<float, 5> ratios { 1.5f, 2.0f, 3.0f, 4.0f, 6.0f };

        for (int rIdx = 0; rIdx < 5; ++rIdx)
        {
            auto measureOutDb = [&] (float amp) -> float
            {
                auto fx = createEffect (EffectType::mrBritie);
                fx->prepare (sr, 256);
                fx->setParam (mrBritie::dynInIndex, 1.0f);
                fx->setParam (mrBritie::compThreshIndex, 13.0f); // -16 dBr = -34 dBFS (well below both tones)
                fx->setParam (mrBritie::compRatioIndex, static_cast<float> (rIdx));
                fx->setParam (mrBritie::compRecoveryIndex, 1.0f); // 400 ms
                fx->setParam (mrBritie::limThreshIndex, 0.0f);    // -3 dBFS (well above output)
                fx->reset();

                auto l = makeSine (sr, n, 1000.0, amp);
                auto r = l;
                runBlocks (*fx, l, r);
                return toneDb (l, sr, 1000.0, 8192, 4800);
            };

            // 12 dB input step: -20 dBFS (0.100) to -8 dBFS (0.39811)
            const float outLow  = measureOutDb (0.10000f);
            const float outHigh = measureOutDb (0.39811f);
            const float measuredSlope = (outHigh - outLow) / 12.0f;
            const float expectedSlope = 1.0f / ratios[static_cast<size_t> (rIdx)];

            INFO ("ratio=" << ratios[static_cast<size_t> (rIdx)]
                  << " expectedSlope=" << expectedSlope << " measuredSlope=" << measuredSlope);
            CHECK (measuredSlope == Approx (expectedSlope).epsilon (0.05f));
        }
    }

    SECTION ("Manual recovery time to 36.8% (1/e) of steady GR verified within 10% for all Comp and Lim settings")
    {
        auto measureRecoverySec = [&] (bool testLimiter, int recIdx) -> float
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 64);
            fx->setParam (mrBritie::dynInIndex, 1.0f);
            if (testLimiter)
            {
                fx->setParam (mrBritie::dynExtIndex, 1.0f); // silent ext key isolates Limiter
                fx->setParam (mrBritie::limThreshIndex, 22.0f); // -14 dBFS
                fx->setParam (mrBritie::limRecoveryIndex, static_cast<float> (recIdx));
            }
            else
            {
                fx->setParam (mrBritie::compThreshIndex, 12.0f); // -14 dBr = -32 dBFS
                fx->setParam (mrBritie::compRatioIndex, 3.0f);   // 4:1
                fx->setParam (mrBritie::compRecoveryIndex, static_cast<float> (recIdx));
                fx->setParam (mrBritie::limThreshIndex, 0.0f);   // -3 dBFS
            }
            fx->reset();

            // 150 ms steady hold at -6 dBFS (0.50119 peak)
            const size_t holdN = static_cast<size_t> (0.150 * sr);
            auto holdL = makeSine (sr, holdN, 1000.0, 0.50119f);
            auto holdR = holdL;
            std::vector<float> zeroSc (holdN, 0.0f);
            runBlocks (*fx, holdL, holdR, testLimiter ? zeroSc.data() : nullptr, testLimiter ? zeroSc.data() : nullptr, 64);

            const auto startTel = mrBritie::readTelemetry (*fx);
            const float startGr = testLimiter ? startTel.limGrDb : startTel.compGrDb;
            REQUIRE (startGr < -5.0f);
            const float targetGr = startGr * 0.36787944f; // 1/e remaining GR in dB

            // Step through silence in 1 ms (48-sample) chunks until GR crosses 36.8%
            constexpr int step = 48;
            std::vector<float> silL (step, 0.0f), silR (step, 0.0f), silSc (step, 0.0f);
            for (int ms = 1; ms <= 3000; ++ms)
            {
                std::fill (silL.begin(), silL.end(), 0.0f);
                std::fill (silR.begin(), silR.end(), 0.0f);
                fx->process (silL.data(), silR.data(), step,
                             testLimiter ? silSc.data() : nullptr,
                             testLimiter ? silSc.data() : nullptr, 120.0);
                const auto tel = mrBritie::readTelemetry (*fx);
                const float curGr = testLimiter ? tel.limGrDb : tel.compGrDb;
                if (curGr >= targetGr)
                    return static_cast<float> (ms) * 0.001f;
            }
            return 99.0f;
        };

        const std::array<float, 4> compExpected { 0.100f, 0.400f, 0.800f, 1.500f };
        for (int i = 0; i < 4; ++i)
        {
            const float meas = measureRecoverySec (false, i);
            INFO ("Comp manual idx=" << i << " exp=" << compExpected[static_cast<size_t> (i)] << " meas=" << meas);
            CHECK (meas == Approx (compExpected[static_cast<size_t> (i)]).epsilon (0.10f));
        }

        const std::array<float, 4> limExpected { 0.050f, 0.100f, 0.200f, 0.800f };
        for (int i = 0; i < 4; ++i)
        {
            const float meas = measureRecoverySec (true, i);
            INFO ("Lim manual idx=" << i << " exp=" << limExpected[static_cast<size_t> (i)] << " meas=" << meas);
            CHECK (meas == Approx (limExpected[static_cast<size_t> (i)]).epsilon (0.10f));
        }
    }

    SECTION ("Auto1 and Auto2 are clearly distinct on transient vs sustained signals on BOTH Comp and Lim")
    {
        auto measureAutoSec = [&] (bool testLimiter, int recIdx, float burstSec) -> float
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 64);
            fx->setParam (mrBritie::dynInIndex, 1.0f);
            if (testLimiter)
            {
                fx->setParam (mrBritie::dynExtIndex, 1.0f);
                fx->setParam (mrBritie::limThreshIndex, 22.0f);
                fx->setParam (mrBritie::limRecoveryIndex, static_cast<float> (recIdx));
            }
            else
            {
                fx->setParam (mrBritie::compThreshIndex, 12.0f);
                fx->setParam (mrBritie::compRatioIndex, 3.0f);
                fx->setParam (mrBritie::compRecoveryIndex, static_cast<float> (recIdx));
                fx->setParam (mrBritie::limThreshIndex, 0.0f);
            }
            fx->reset();

            const size_t burstN = static_cast<size_t> (burstSec * sr);
            auto l = makeSine (sr, burstN, 1000.0, 0.55f);
            auto r = l;
            std::vector<float> zeroSc (burstN, 0.0f);
            runBlocks (*fx, l, r, testLimiter ? zeroSc.data() : nullptr, testLimiter ? zeroSc.data() : nullptr, 64);

            const auto startTel = mrBritie::readTelemetry (*fx);
            const float startGr = testLimiter ? startTel.limGrDb : startTel.compGrDb;
            REQUIRE (startGr < -3.0f);
            const float targetGr = startGr * 0.36787944f;

            constexpr int step = 48; // 1 ms
            std::vector<float> silL (step, 0.0f), silR (step, 0.0f), silSc (step, 0.0f);
            for (int ms = 1; ms <= 5000; ++ms)
            {
                std::fill (silL.begin(), silL.end(), 0.0f);
                std::fill (silR.begin(), silR.end(), 0.0f);
                fx->process (silL.data(), silR.data(), step,
                             testLimiter ? silSc.data() : nullptr,
                             testLimiter ? silSc.data() : nullptr, 120.0);
                const auto tel = mrBritie::readTelemetry (*fx);
                const float curGr = testLimiter ? tel.limGrDb : tel.compGrDb;
                if (curGr >= targetGr)
                    return static_cast<float> (ms) * 0.001f;
            }
            return 99.0f;
        };

        for (const bool testLim : { false, true })
        {
            const float a1Trans = measureAutoSec (testLim, 4, 0.015f); // 15 ms transient
            const float a2Trans = measureAutoSec (testLim, 5, 0.015f);
            const float a1Sust  = measureAutoSec (testLim, 4, 1.000f); // 1.0 s sustained
            const float a2Sust  = measureAutoSec (testLim, 5, 1.000f);

            INFO ("testLim=" << testLim << " A1_trans=" << a1Trans << " A2_trans=" << a2Trans
                  << " A1_sust=" << a1Sust << " A2_sust=" << a2Sust);
            CHECK (a1Trans < 0.120f);
            CHECK (a2Trans > a1Trans * 2.0f);
            CHECK (a1Sust  > a1Trans * 5.0f);
            CHECK (a2Sust  > a1Sust  * 1.4f);
        }
    }

    SECTION ("Dual GR meters, Effect::reduction, input/output peak meters and overload latch")
    {
        auto fx = createEffect (EffectType::mrBritie);
        fx->prepare (sr, 256);
        fx->setParam (mrBritie::dynInIndex, 1.0f);
        fx->setParam (mrBritie::compThreshIndex, 8.0f);  // -6 dBr = -24 dBFS
        fx->setParam (mrBritie::compRatioIndex, 2.0f);   // 3:1
        fx->setParam (mrBritie::limThreshIndex, 22.0f);  // +4 dBr = -14 dBFS
        fx->setParam (mrBritie::dynGainIndex, 20.0f);    // push output over 0 dBFS to latch overload
        fx->reset();

        auto l = makeSine (sr, 4096, 1000.0, 0.5f); // -6 dBFS
        auto r = l;
        runBlocks (*fx, l, r);

        const auto tel = mrBritie::readTelemetry (*fx);
        CHECK (tel.compGrDb < -3.0f);
        CHECK (tel.limGrDb < -0.5f);
        CHECK (tel.totalWetGrDb <= tel.compGrDb);
        CHECK (tel.totalWetGrDb == Approx (fx->gainReductionDb()).margin (1.0e-4f));
        CHECK (tel.inputPeakDb == Approx (-6.02f).margin (0.3f));
        CHECK (tel.outputPeakDb > 0.0f);
        CHECK (tel.overload);

        mrBritie::clearOverload (*fx);
        CHECK_FALSE (mrBritie::readTelemetry (*fx).overload);
    }
}

// =================================================================================================
// A05: Sidechain EQ, External Key isolation, disconnected fallback & clean reconnect
// =================================================================================================
TEST_CASE ("Mr Britie A05 sidechain EQ, external key isolation, fallback and reconnect", "[dsp][britie][mrBritie]")
{
    constexpr double sr = 48000.0;
    constexpr size_t n = 12288;

    SECTION ("Silent program + hot external key produces exact silence (< -140 dBFS residual)")
    {
        for (const bool use4x : { false, true })
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 256);
            fx->setParam (mrBritie::dynInIndex, 1.0f);
            fx->setParam (mrBritie::dynExtIndex, 1.0f);
            fx->setParam (mrBritie::dynOsIndex, use4x ? 1.0f : 0.0f);
            fx->setParam (mrBritie::compThreshIndex, 12.0f);
            fx->setParam (mrBritie::compRatioIndex, 4.0f);
            fx->setParam (mrBritie::scLowIndex, 6.0f);
            fx->setParam (mrBritie::scMidIndex, 6.0f);
            fx->setParam (mrBritie::scHighIndex, 6.0f);
            fx->reset();

            std::vector<float> l (n, 0.0f), r (n, 0.0f);
            const auto hotKey = makeSine (sr, n, 1000.0, 0.8f);
            runBlocks (*fx, l, r, hotKey.data(), hotKey.data());

            float maxOut = 0.0f;
            for (size_t i = 0; i < n; ++i)
                maxOut = std::max (maxOut, std::max (std::fabs (l[i]), std::fabs (r[i])));
            CHECK (maxOut < 1.0e-7f); // < -140 dBFS
            const auto tel = mrBritie::readTelemetry (*fx);
            CHECK (tel.extRequested);
            CHECK (tel.extConnected);
            CHECK (tel.compGrDb < -15.0f);
        }
    }

    SECTION ("3-band SC EQ shifts Compressor GR without altering program spectrum or Limiter")
    {
        auto runScBand = [&] (double toneHz, int scParamIdx, float scDb, float& outToneDb) -> float
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 256);
            fx->setParam (mrBritie::dynInIndex, 1.0f);
            fx->setParam (mrBritie::compThreshIndex, 8.0f); // -24 dBFS
            fx->setParam (mrBritie::compRatioIndex, 3.0f);  // 4:1
            fx->setParam (scParamIdx, scDb);
            fx->reset();

            auto l = makeSine (sr, n, toneHz, 0.2f);
            auto r = l;
            runBlocks (*fx, l, r);
            outToneDb = toneDb (l, sr, toneHz, 4096, 4800);
            return mrBritie::readTelemetry (*fx).compGrDb;
        };

        float dummy = 0.0f;
        CHECK (runScBand (80.0,   mrBritie::scLowIndex,   6.0f, dummy) < runScBand (80.0,   mrBritie::scLowIndex,  -6.0f, dummy) - 4.0f);
        CHECK (runScBand (1600.0, mrBritie::scMidIndex,   6.0f, dummy) < runScBand (1600.0, mrBritie::scMidIndex,  -6.0f, dummy) - 4.0f);
        CHECK (runScBand (8000.0, mrBritie::scHighIndex,  6.0f, dummy) < runScBand (8000.0, mrBritie::scHighIndex, -6.0f, dummy) - 4.0f);

        // Below threshold: SC EQ +6 dB across all bands MUST NOT alter program audio at all!
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 256);
            fx->setParam (mrBritie::dynInIndex, 1.0f);
            fx->setParam (mrBritie::compThreshIndex, 0.0f); // -8 dBFS
            fx->setParam (mrBritie::scLowIndex, 6.0f);
            fx->setParam (mrBritie::scMidIndex, 6.0f);
            fx->setParam (mrBritie::scHighIndex, 6.0f);
            fx->reset();

            const auto quiet = makeSine (sr, 4096, 1600.0, 0.02f); // -34 dBFS, well below threshold
            auto l = quiet, r = quiet;
            runBlocks (*fx, l, r);
            CHECK (maxAbsDiffDelayed (l, quiet, 48) < 1.0e-5f);
        }
    }

    SECTION ("Disconnected EXT falls back to internal detection, valid silent key stays 0 dB GR, reconnect cleans stale key")
    {
        const auto prog = makeSine (sr, n, 1000.0, 0.45f); // -7 dBFS
        const std::vector<float> silentKey (n, 0.0f);
        const auto hotKey = makeSine (sr, n, 500.0, 0.7f);

        for (const bool use4x : { false, true })
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 256);
            fx->setParam (mrBritie::dynInIndex, 1.0f);
            fx->setParam (mrBritie::dynExtIndex, 1.0f);
            fx->setParam (mrBritie::dynOsIndex, use4x ? 1.0f : 0.0f);
            fx->setParam (mrBritie::compThreshIndex, 10.0f); // -28 dBFS
            fx->setParam (mrBritie::compRatioIndex, 3.0f);   // 4:1
            fx->setParam (mrBritie::compRecoveryIndex, 0.0f); // 100 ms so reconnect recovers cleanly within 256 ms
            fx->setParam (mrBritie::limThreshIndex, 22.0f);  // -14 dBFS (still active on hot program!)
            fx->reset();

            // 1. Valid silent external key -> Comp GR = 0 dB, Limiter STILL active on hot program!
            auto l1 = prog, r1 = prog;
            runBlocks (*fx, l1, r1, silentKey.data(), silentKey.data());
            const auto telSilentKey = mrBritie::readTelemetry (*fx);
            CHECK (telSilentKey.extRequested);
            CHECK (telSilentKey.extConnected);
            CHECK (telSilentKey.compGrDb == Approx (0.0f).margin (0.05f));
            CHECK (telSilentKey.limGrDb < -4.0f); // EXT never disables limiter!

            // 2. Disconnected (nullptr) -> falls back to internal detection (Comp GR engages!)
            auto l2 = prog, r2 = prog;
            runBlocks (*fx, l2, r2, nullptr, nullptr);
            const auto telDisc = mrBritie::readTelemetry (*fx);
            CHECK (telDisc.extRequested);
            CHECK_FALSE (telDisc.extConnected);
            CHECK (telDisc.compGrDb < -10.0f);

            // Asymmetric nullptr (scL != nullptr, scR == nullptr) -> also treated as disconnected safely
            auto lAsym = prog, rAsym = prog;
            runBlocks (*fx, lAsym, rAsym, hotKey.data(), nullptr);
            const auto telAsym = mrBritie::readTelemetry (*fx);
            CHECK (telAsym.extRequested);
            CHECK_FALSE (telAsym.extConnected);

            // 3. Reconnect valid silent key -> restores EXT cleanly (Comp GR releases back to ~0 dB)
            auto l3 = prog, r3 = prog;
            runBlocks (*fx, l3, r3, silentKey.data(), silentKey.data());
            const auto telReconn = mrBritie::readTelemetry (*fx);
            CHECK (telReconn.extRequested);
            CHECK (telReconn.extConnected);
            CHECK (telReconn.compGrDb > -2.5f);
        }
    }
}

// =================================================================================================
// A06: Constant 48-sample impulse alignment across all 8 OS combos, EXT alignment, click-free & alias reduction
// =================================================================================================
TEST_CASE ("Mr Britie A06 constant 48-sample alignment across all 8 OS combos, EXT key, click-free and alias suppression", "[dsp][britie][mrBritie]")
{
    constexpr double sr = 48000.0;

    SECTION ("Exact 48-sample impulse peak across all 8 OS combos, Direct/Via and MIX 0/50/100")
    {
        for (int osMask = 0; osMask < 8; ++osMask)
        {
            const bool preOs = (osMask & 1) != 0;
            const bool chOs  = (osMask & 2) != 0;
            const bool dynOs = (osMask & 4) != 0;

            for (const float mixVal : { 0.0f, 0.5f, 1.0f })
            {
                auto fx = createEffect (EffectType::mrBritie);
                fx->prepare (sr, 256);
                fx->setParam (mrBritie::viaPreampIndex, 1.0f);
                fx->setParam (mrBritie::preAmpInIndex, 1.0f);
                fx->setParam (mrBritie::preOsIndex, preOs ? 1.0f : 0.0f);
                fx->setParam (mrBritie::chInIndex, 1.0f);
                fx->setParam (mrBritie::chOsIndex, chOs ? 1.0f : 0.0f);
                fx->setParam (mrBritie::dynInIndex, 1.0f);
                fx->setParam (mrBritie::dynMixIndex, mixVal);
                fx->setParam (mrBritie::dynOsIndex, dynOs ? 1.0f : 0.0f);
                fx->reset();

                CHECK (fx->latencySamples() == 48);

                std::vector<float> l (256, 0.0f), r (256, 0.0f);
                l[0] = r[0] = 0.25f;
                fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);

                const int peakIdx = findImpulsePeakIndex (l);
                INFO ("osMask=" << osMask << " mix=" << mixVal << " peakIdx=" << peakIdx);
                CHECK (peakIdx == 48);

                const auto tel = mrBritie::readTelemetry (*fx);
                CHECK (tel.preOsActive == preOs);
                CHECK (tel.chOsActive  == chOs);
                CHECK (tel.dynOsActive == dynOs);
            }
        }
    }

    SECTION ("External sidechain key impulse aligns to exact 48-sample program boundary in 1x and 4x")
    {
        for (const bool dynOs : { false, true })
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 256);
            fx->setParam (mrBritie::dynInIndex, 1.0f);
            fx->setParam (mrBritie::dynExtIndex, 1.0f);
            fx->setParam (mrBritie::dynOsIndex, dynOs ? 1.0f : 0.0f);
            fx->setParam (mrBritie::compThreshIndex, 15.0f); // -38 dBFS
            fx->setParam (mrBritie::compRatioIndex, 4.0f);   // 6:1
            fx->setParam (mrBritie::limThreshIndex, 0.0f);
            fx->reset();

            // Constant DC program (0.2) + key step starting at sample 64 -> dip must begin at sample 64 + 48 = 112
            constexpr size_t n = 256;
            std::vector<float> l (n, 0.2f), r (n, 0.2f);
            std::vector<float> sc (n, 0.0f);
            for (size_t i = 64; i < n; ++i)
                sc[i] = 0.8f;

            fx->process (l.data(), r.data(), static_cast<int> (n), sc.data(), sc.data(), 120.0);

            int firstDuck = -1;
            for (size_t i = 64; i < n; ++i)
            {
                if (l[i] < 0.195f)
                {
                    firstDuck = static_cast<int> (i);
                    break;
                }
            }
            INFO ("dynOs=" << dynOs << " firstDuck=" << firstDuck << " expected~112");
            // Allow +/- 2 samples for 4x FIR pre-ringing + 8 ms attack onset
            CHECK (firstDuck >= 110);
            CHECK (firstDuck <= 116);
        }
    }

    SECTION ("4x oversampling suppresses 18 kHz fold-back aliasing of driven 10 kHz tone by > 25 dB")
    {
        auto measureAliasDb = [&] (bool testChannel, bool use4x) -> float
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, 256);
            if (testChannel)
            {
                fx->setParam (mrBritie::chInIndex, 1.0f);
                fx->setParam (mrBritie::chMicIndex, 1.0f);
                fx->setParam (mrBritie::chGainIndex, 20.0f);
                fx->setParam (mrBritie::chOsIndex, use4x ? 1.0f : 0.0f);
            }
            else
            {
                fx->setParam (mrBritie::viaPreampIndex, 1.0f);
                fx->setParam (mrBritie::preAmpInIndex, 1.0f);
                fx->setParam (mrBritie::preMicIndex, 1.0f);
                fx->setParam (mrBritie::preGainIndex, 9.0f); // +25 dB
                fx->setParam (mrBritie::preOsIndex, use4x ? 1.0f : 0.0f);
            }
            fx->reset();

            auto l = makeSine (sr, 12288, 10000.0, 0.4f);
            auto r = l;
            runBlocks (*fx, l, r);
            return toneDb (l, sr, 18000.0, 4096, 4800) - toneDb (l, sr, 10000.0, 4096, 4800);
        };

        for (const bool testCh : { false, true })
        {
            const float a1x = measureAliasDb (testCh, false);
            const float a4x = measureAliasDb (testCh, true);
            INFO ("testChannel=" << testCh << " 1x=" << a1x << " dB, 4x=" << a4x << " dB, delta=" << (a1x - a4x));
            CHECK ((a1x - a4x) > 25.0f);
        }
    }

    SECTION ("Live bypass, Via, OS and filter switches are click-free")
    {
        auto fx = createEffect (EffectType::mrBritie);
        fx->prepare (sr, 256);
        fx->setParam (mrBritie::viaPreampIndex, 1.0f);
        fx->setParam (mrBritie::chInIndex, 1.0f);
        fx->setParam (mrBritie::dynInIndex, 1.0f);
        fx->setParam (mrBritie::compThreshIndex, 8.0f);
        fx->reset();

        constexpr size_t seg = 2400;
        const auto src = makeSine (sr, seg * 5, 220.0, 0.35f);
        const float srcSlope = maxSampleStep (src, 0, seg);
        auto l = src, r = src;

        fx->process (l.data(), r.data(), static_cast<int> (seg), nullptr, nullptr, 120.0);
        fx->setParam (mrBritie::preOsIndex, 1.0f);
        fx->setParam (mrBritie::chOsIndex, 1.0f);
        fx->setParam (mrBritie::dynOsIndex, 1.0f);
        fx->process (l.data() + seg, r.data() + seg, static_cast<int> (seg), nullptr, nullptr, 120.0);
        fx->setParam (mrBritie::viaPreampIndex, 0.0f);
        fx->setParam (mrBritie::chHpfIndex, 3.0f);
        fx->process (l.data() + seg * 2, r.data() + seg * 2, static_cast<int> (seg), nullptr, nullptr, 120.0);
        fx->setParam (mrBritie::chInIndex, 0.0f);
        fx->setParam (mrBritie::dynInIndex, 0.0f);
        fx->process (l.data() + seg * 3, r.data() + seg * 3, static_cast<int> (seg), nullptr, nullptr, 120.0);
        fx->setParam (mrBritie::chInIndex, 1.0f);
        fx->setParam (mrBritie::dynInIndex, 1.0f);
        fx->process (l.data() + seg * 4, r.data() + seg * 4, static_cast<int> (seg), nullptr, nullptr, 120.0);

        for (size_t s = 1; s < 5; ++s)
        {
            const float jump = maxSampleStep (l, seg * s - 4, seg * s + 128);
            INFO ("switch=" << s << " jump=" << jump << " srcSlope=" << srcSlope);
            CHECK (jump <= srcSlope * 4.5f);
        }
    }
}

// =================================================================================================
// A07: Robustness, Security Controls (SC-01, SC-03, SC-05, SC-11), RT/Offline Parity & Threads
// =================================================================================================
TEST_CASE ("Mr Britie A07 robustness, SC-01/03/05/11 security controls, parity and thread safety", "[dsp][britie][mrBritie][threads]")
{
    SECTION ("SC-01: choiceName and setParam handle NaN, +-Inf and +-1e20f without UB")
    {
        const auto& specs = paramSpecs (EffectType::mrBritie);
        const std::array<float, 6> nasty {
            std::numeric_limits<float>::quiet_NaN(),
            std::numeric_limits<float>::infinity(),
            -std::numeric_limits<float>::infinity(),
            -1.0e20f,
            1.0e20f,
            -9999.0f
        };

        for (const auto& sp : specs)
        {
            if (choiceCount (sp) > 0)
            {
                for (const float v : nasty)
                {
                    const auto name = choiceName (sp, v);
                    CHECK_FALSE (name.empty());
                }
            }
        }

        auto fx = createEffect (EffectType::mrBritie);
        fx->prepare (48000.0, 256);
        for (int i = 0; i < mrBritie::paramCount; ++i)
            for (const float v : nasty)
                fx->setParam (i, v);

        std::vector<float> l (256, 0.2f), r (256, -0.2f);
        fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
        for (size_t i = 0; i < l.size(); ++i)
        {
            REQUIRE (std::isfinite (l[i]));
            REQUIRE (std::isfinite (r[i]));
        }
    }

    SECTION ("SC-03: +132 dB extreme cascaded gain + EQ boosts stay finite, bounded <= 16.0f and latch overload")
    {
        for (const bool use4x : { false, true })
        {
            for (const int mode : { 0, 1, 2 }) // 0: dyn bypass, 1: MIX=0%, 2: MIX=100%
            {
                auto fx = createEffect (EffectType::mrBritie);
                fx->prepare (48000.0, 256);
                fx->setParam (mrBritie::viaPreampIndex, 1.0f);
                fx->setParam (mrBritie::preAmpInIndex, 1.0f);
                fx->setParam (mrBritie::preMicIndex, 1.0f);
                fx->setParam (mrBritie::preGainIndex, 12.0f);    // +40 dB
                fx->setParam (mrBritie::preOutputIndex, 24.0f);  // +24 dB
                fx->setParam (mrBritie::preOsIndex, use4x ? 1.0f : 0.0f);
                fx->setParam (mrBritie::chInIndex, 1.0f);
                fx->setParam (mrBritie::chMicIndex, 1.0f);
                fx->setParam (mrBritie::chGainIndex, 24.0f);     // +24 dB
                fx->setParam (mrBritie::chLowFreqIndex, 3.0f);
                fx->setParam (mrBritie::chLowGainIndex, 15.0f);
                fx->setParam (mrBritie::chMidFreqIndex, 3.0f);
                fx->setParam (mrBritie::chMidGainIndex, 15.0f);
                fx->setParam (mrBritie::chHighGainIndex, 15.0f);
                fx->setParam (mrBritie::chTrimIndex, 24.0f);     // +24 dB
                fx->setParam (mrBritie::chOsIndex, use4x ? 1.0f : 0.0f);
                fx->setParam (mrBritie::dynInIndex, mode == 0 ? 0.0f : 1.0f);
                fx->setParam (mrBritie::dynMixIndex, mode == 1 ? 0.0f : 1.0f);
                fx->setParam (mrBritie::dynGainIndex, 20.0f);    // +20 dB
                fx->setParam (mrBritie::dynOsIndex, use4x ? 1.0f : 0.0f);
                fx->reset();

                auto l = makeSine (48000.0, 4096, 1000.0, 1.0f);
                auto r = l;
                runBlocks (*fx, l, r);

                float peak = 0.0f;
                for (size_t i = 0; i < l.size(); ++i)
                {
                    REQUIRE (std::isfinite (l[i]));
                    REQUIRE (std::isfinite (r[i]));
                    peak = std::max (peak, std::max (std::fabs (l[i]), std::fabs (r[i])));
                }
                CHECK (peak <= 16.0f);
                CHECK (mrBritie::readTelemetry (*fx).overload);
            }
        }
    }

    SECTION ("SC-05: Variable/oversized/zero/null blocks, bad sample rates, NaN/Inf/denormal audio inputs")
    {
        auto fx = createEffect (EffectType::mrBritie);
        for (const double badSr : { 0.0, -48000.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(), 1.0e9 })
        {
            fx->prepare (badSr, 64);
            std::vector<float> l (64, 0.25f), r (64, 0.25f);
            fx->process (l.data(), r.data(), 64, nullptr, nullptr, 120.0);
            for (float v : l) REQUIRE (std::isfinite (v));
        }

        // Prepare with maxBlockSize=64, then run 0, -5, null ptrs, 1, 17, 64, 127, 256, 512, 1024, 4096!
        fx->prepare (48000.0, 64);
        fx->setParam (mrBritie::viaPreampIndex, 1.0f);
        fx->setParam (mrBritie::chInIndex, 1.0f);
        fx->setParam (mrBritie::dynInIndex, 1.0f);
        fx->setParam (mrBritie::preOsIndex, 1.0f);
        fx->setParam (mrBritie::chOsIndex, 1.0f);
        fx->setParam (mrBritie::dynOsIndex, 1.0f);
        fx->reset();

        fx->process (nullptr, nullptr, 64, nullptr, nullptr, 120.0);
        float dummy = 0.0f;
        fx->process (&dummy, &dummy, 0, nullptr, nullptr, 120.0);
        fx->process (&dummy, &dummy, -8, nullptr, nullptr, 120.0);

        for (const int sz : { 1, 17, 64, 127, 256, 512, 1024, 4096 })
        {
            std::vector<float> l (static_cast<size_t> (sz), 0.1f);
            std::vector<float> r (static_cast<size_t> (sz), -0.1f);
            if (sz >= 4)
            {
                l[0] = std::numeric_limits<float>::quiet_NaN();
                l[1] = std::numeric_limits<float>::infinity();
                l[2] = -std::numeric_limits<float>::infinity();
                l[3] = 1.0e-38f; // denormal
            }
            fx->process (l.data(), r.data(), sz, nullptr, nullptr, 120.0);
            for (int i = 0; i < sz; ++i)
            {
                REQUIRE (std::isfinite (l[static_cast<size_t> (i)]));
                REQUIRE (std::isfinite (r[static_cast<size_t> (i)]));
            }
            const auto tel = mrBritie::readTelemetry (*fx);
            CHECK (std::isfinite (tel.compGrDb));
            CHECK (std::isfinite (tel.limGrDb));
            CHECK (std::isfinite (tel.totalWetGrDb));
            CHECK (std::isfinite (tel.inputPeakDb));
            CHECK (std::isfinite (tel.outputPeakDb));
        }
    }

    SECTION ("SC-11: Two-instance isolation and RT (64 smp) vs Offline (512 smp) parity < -90 dBFS")
    {
        auto a = createEffect (EffectType::mrBritie);
        auto b = createEffect (EffectType::mrBritie);
        a->prepare (48000.0, 256);
        b->prepare (48000.0, 256);
        for (Effect* e : { a.get(), b.get() })
        {
            e->setParam (mrBritie::viaPreampIndex, 1.0f);
            e->setParam (mrBritie::preMicIndex, 1.0f);
            e->setParam (mrBritie::chInIndex, 1.0f);
            e->setParam (mrBritie::dynInIndex, 1.0f);
            e->setParam (mrBritie::compThreshIndex, 10.0f);
            e->reset();
        }

        auto hotL = makeSine (48000.0, 2048, 1000.0, 0.7f);
        auto hotR = hotL;
        std::vector<float> silL (2048, 0.0f), silR (2048, 0.0f);
        runBlocks (*a, hotL, hotR, nullptr, nullptr, 64);
        runBlocks (*b, silL, silR, nullptr, nullptr, 64);

        float maxB = 0.0f;
        for (size_t i = 0; i < silL.size(); ++i)
            maxB = std::max (maxB, std::max (std::fabs (silL[i]), std::fabs (silR[i])));
        CHECK (maxB == 0.0f);

        // RT (64) vs Offline (512) parity
        a->reset();
        b->reset();
        const auto src = makeSine (48000.0, 4096, 650.0, 0.4f);
        auto l64 = src, r64 = src, l512 = src, r512 = src;
        runBlocks (*a, l64, r64, nullptr, nullptr, 64);
        runBlocks (*b, l512, r512, nullptr, nullptr, 512);

        float maxParityDiff = 0.0f;
        for (size_t i = 0; i < src.size(); ++i)
            maxParityDiff = std::max (maxParityDiff, std::fabs (l64[i] - l512[i]));
        CHECK (maxParityDiff < 3.16e-5f); // < -90 dBFS
    }

    SECTION ("Concurrent UI parameter & telemetry access while audio thread processes")
    {
        auto fx = createEffect (EffectType::mrBritie);
        fx->prepare (48000.0, 128);
        fx->setParam (mrBritie::viaPreampIndex, 1.0f);
        fx->setParam (mrBritie::chInIndex, 1.0f);
        fx->setParam (mrBritie::dynInIndex, 1.0f);
        fx->reset();

        std::atomic<bool> stop { false };
        std::thread ui ([&]
        {
            int iter = 0;
            while (! stop.load (std::memory_order_relaxed))
            {
                fx->setParam (mrBritie::compThreshIndex, static_cast<float> (iter % 16));
                fx->setParam (mrBritie::limThreshIndex, static_cast<float> (iter % 23));
                fx->setParam (mrBritie::chLowGainIndex, static_cast<float> ((iter % 13) - 6));
                fx->setParam (mrBritie::dynMixIndex, (iter % 10) * 0.1f);
                const auto tel = mrBritie::readTelemetry (*fx);
                (void) tel;
                if ((iter & 31) == 0)
                    mrBritie::clearOverload (*fx);
                ++iter;
            }
        });

        std::vector<float> l (128, 0.0f), r (128, 0.0f);
        for (int b = 0; b < 300; ++b)
        {
            for (size_t i = 0; i < 128; ++i)
                l[i] = r[i] = 0.35f * static_cast<float> (std::sin (kTwoPi * 440.0 * static_cast<double> (b * 128 + i) / 48000.0));
            fx->process (l.data(), r.data(), 128, nullptr, nullptr, 120.0);
            for (float v : l)
                REQUIRE (std::isfinite (v));
        }

        stop.store (true, std::memory_order_relaxed);
        ui.join();
    }
}

// =================================================================================================
// A10 Performance Benchmark Helper (hidden by default; invoke with "[.perf][britie-perf]")
// =================================================================================================
TEST_CASE ("Mr Britie A10 Release CPU benchmark (1/8/16 instances, 64/256 smp, Normal & Full 4x)", "[.perf][britie-perf]")
{
    constexpr double sr = 48000.0;

    auto runBench = [&] (int numInst, int blockSize, bool full4x)
    {
        const double deadlineUs = static_cast<double> (blockSize) * 1.0e6 / sr;
        const int warmupBlocks  = static_cast<int> (std::ceil (1.0 * sr / blockSize));  // >= 1.0 s
        const int measureBlocks = static_cast<int> (std::ceil (10.0 * sr / blockSize)); // >= 10.0 s

        std::vector<std::unique_ptr<Effect>> inst;
        inst.reserve (static_cast<size_t> (numInst));
        for (int i = 0; i < numInst; ++i)
        {
            auto fx = createEffect (EffectType::mrBritie);
            fx->prepare (sr, blockSize);
            fx->setParam (mrBritie::viaPreampIndex, 1.0f);
            fx->setParam (mrBritie::preAmpInIndex, 1.0f);
            fx->setParam (mrBritie::preMicIndex, 1.0f);
            fx->setParam (mrBritie::preGainIndex, 6.0f);
            fx->setParam (mrBritie::preFiltersInIndex, 1.0f);
            fx->setParam (mrBritie::preHpfIndex, 1.0f);
            fx->setParam (mrBritie::preLpfIndex, 1.0f);
            fx->setParam (mrBritie::preOsIndex, full4x ? 1.0f : 0.0f);
            fx->setParam (mrBritie::chInIndex, 1.0f);
            fx->setParam (mrBritie::chMicIndex, 1.0f);
            fx->setParam (mrBritie::chHpfIndex, 2.0f);
            fx->setParam (mrBritie::chLowFreqIndex, 3.0f);
            fx->setParam (mrBritie::chLowGainIndex, 3.0f);
            fx->setParam (mrBritie::chMidFreqIndex, 3.0f);
            fx->setParam (mrBritie::chMidGainIndex, -2.0f);
            fx->setParam (mrBritie::chHighGainIndex, 2.0f);
            fx->setParam (mrBritie::chOsIndex, full4x ? 1.0f : 0.0f);
            fx->setParam (mrBritie::dynInIndex, 1.0f);
            fx->setParam (mrBritie::compThreshIndex, 8.0f);
            fx->setParam (mrBritie::compRecoveryIndex, 4.0f); // Auto1
            fx->setParam (mrBritie::limThreshIndex, 16.0f);
            fx->setParam (mrBritie::limRecoveryIndex, 4.0f);  // Auto1
            fx->setParam (mrBritie::scLowIndex, -3.0f);
            fx->setParam (mrBritie::scMidIndex, 2.0f);
            fx->setParam (mrBritie::dynMixIndex, 0.85f);
            fx->setParam (mrBritie::dynGainIndex, 3.0f);
            fx->setParam (mrBritie::dynOsIndex, full4x ? 1.0f : 0.0f);
            fx->reset();
            inst.push_back (std::move (fx));
        }

        std::vector<float> baseL (static_cast<size_t> (blockSize));
        std::vector<float> baseR (static_cast<size_t> (blockSize));
        for (int i = 0; i < blockSize; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            baseL[static_cast<size_t> (i)] = 0.35f * static_cast<float> (std::sin (kTwoPi * 440.0 * t) + 0.4 * std::sin (kTwoPi * 1760.0 * t));
            baseR[static_cast<size_t> (i)] = 0.35f * static_cast<float> (std::cos (kTwoPi * 440.0 * t) + 0.4 * std::sin (kTwoPi * 1320.0 * t));
        }
        std::vector<float> l (static_cast<size_t> (blockSize)), r (static_cast<size_t> (blockSize));

        for (int b = 0; b < warmupBlocks; ++b)
        {
            for (auto& fx : inst)
            {
                l = baseL;
                r = baseR;
                fx->process (l.data(), r.data(), blockSize, nullptr, nullptr, 120.0);
            }
        }

        std::vector<double> timesUs;
        timesUs.reserve (static_cast<size_t> (measureBlocks));
        int missed = 0;
        for (int b = 0; b < measureBlocks; ++b)
        {
            const auto t0 = std::chrono::steady_clock::now();
            for (auto& fx : inst)
            {
                std::copy (baseL.begin(), baseL.end(), l.begin());
                std::copy (baseR.begin(), baseR.end(), r.begin());
                fx->process (l.data(), r.data(), blockSize, nullptr, nullptr, 120.0);
            }
            const auto t1 = std::chrono::steady_clock::now();
            const double us = std::chrono::duration<double, std::micro> (t1 - t0).count();
            timesUs.push_back (us);
            if (us > deadlineUs)
                ++missed;
        }

        std::sort (timesUs.begin(), timesUs.end());
        const auto pct = [&] (double p) -> double
        {
            const size_t idx = std::min (timesUs.size() - 1, static_cast<size_t> (std::floor (p * static_cast<double> (timesUs.size()))));
            return timesUs[idx];
        };

        const double p50 = pct (0.50), p95 = pct (0.95), p99 = pct (0.99), mx = timesUs.back();
        std::cout << std::fixed << std::setprecision (1)
                  << "BENCH buf=" << blockSize << " inst=" << numInst << " mode=" << (full4x ? "Full4x" : "Normal1x")
                  << " deadline=" << deadlineUs << "us"
                  << " p50=" << p50 << "us (" << (100.0 * p50 / deadlineUs) << "%)"
                  << " p95=" << p95 << "us (" << (100.0 * p95 / deadlineUs) << "%)"
                  << " p99=" << p99 << "us (" << (100.0 * p99 / deadlineUs) << "%)"
                  << " max=" << mx << "us missed=" << missed << "\n";

        // Supported tiers are gated on p99 staying inside 80% of the deadline; raw missed-deadline counts are
        // printed for the monitor (a single OS-scheduler preemption on a shared desktop host can add one miss).
        const bool supportedTier = ! full4x || (blockSize >= 256) || numInst <= 8;
        if (supportedTier)
            CHECK (p99 <= 0.8 * deadlineUs);
    };

    for (const int bs : { 64, 256 })
    {
        for (const bool f4 : { false, true })
        {
            for (const int nInst : { 1, 8, 16 })
                runBench (nInst, bs, f4);
        }
    }
}
