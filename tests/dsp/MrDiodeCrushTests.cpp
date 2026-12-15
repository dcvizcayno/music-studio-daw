#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrDiodeCrush.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <string>
#include <thread>
#include <vector>

using Catch::Approx;
using namespace ms::dsp;

namespace
{
    void runBlocks (Effect& fx, std::vector<float>& l, std::vector<float>& r, int block = 256)
    {
        const int n = static_cast<int> (l.size());
        for (int pos = 0; pos < n; pos += block)
        {
            const int chunk = std::min (block, n - pos);
            fx.process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }
    }

    float rmsOf (const std::vector<float>& v, size_t from, size_t to)
    {
        double sum = 0.0;
        const size_t count = to > from ? (to - from) : 0;
        for (size_t i = from; i < to; ++i)
            sum += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return count > 0 ? static_cast<float> (std::sqrt (sum / static_cast<double> (count))) : 0.0f;
    }

    float peakOf (const std::vector<float>& v, size_t from, size_t to)
    {
        float p = 0.0f;
        for (size_t i = from; i < to; ++i)
            p = std::max (p, std::fabs (v[i]));
        return p;
    }

    float maxDeltaOf (const std::vector<float>& v, size_t from, size_t to)
    {
        float m = 0.0f;
        for (size_t i = from + 1; i < to; ++i)
            m = std::max (m, std::fabs (v[i] - v[i - 1]));
        return m;
    }

    /** Exact single-bin Goertzel / DFT magnitude squared (Hann-windowed) at frequency freqHz. */
    double tonePowerDb (const std::vector<double>& x, double sr, double freqHz)
    {
        const size_t n = x.size();
        const double w = 2.0 * std::numbers::pi * freqHz / sr;
        double re = 0.0;
        double im = 0.0;
        double winSum = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double win = 0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * static_cast<double> (i) / static_cast<double> (n));
            const double s = x[i] * win;
            re += s * std::cos (w * static_cast<double> (i));
            im -= s * std::sin (w * static_cast<double> (i));
            winSum += win;
        }
        const double mag = 2.0 * std::sqrt (re * re + im * im) / std::max (1.0, winSum);
        return 20.0 * std::log10 (std::max (1.0e-12, mag));
    }

    double foldFreq (double f, double sr)
    {
        const double nyq = 0.5 * sr;
        double wrapped = std::fmod (f, sr);
        if (wrapped < 0.0)
            wrapped += sr;
        return wrapped > nyq ? (sr - wrapped) : wrapped;
    }
}

TEST_CASE ("Mr Di-ODECrush registry, zero latency, specs, and 8 factory presets", "[dsp][diodecrush]")
{
    auto fx = createEffect (EffectType::mrDiodeCrush);
    REQUIRE (fx != nullptr);
    REQUIRE (fx->latencySamples() == 0);
    REQUIRE_FALSE (supportsSidechain (EffectType::mrDiodeCrush));
    REQUIRE (std::string (toString (EffectType::mrDiodeCrush)) == "mrDiodeCrush");
    REQUIRE (std::string (displayName (EffectType::mrDiodeCrush)) == "Mr Di-ODECrush");
    REQUIRE (effectTypeFromString ("mrDiodeCrush") == EffectType::mrDiodeCrush);

    const auto& s = paramSpecs (EffectType::mrDiodeCrush);
    REQUIRE (s.size() == 8);
    REQUIRE (std::string (s[mrDiodeCrush::ratioIndex].id) == "ratio");
    REQUIRE (choiceCount (s[mrDiodeCrush::ratioIndex]) == 5);
    REQUIRE (s[mrDiodeCrush::ratioIndex].defaultValue == Approx (2.0f));
    REQUIRE (choiceName (s[mrDiodeCrush::ratioIndex], 2.0f) == "3:1");

    REQUIRE (std::string (s[mrDiodeCrush::thresholdIndex].id) == "threshold");
    REQUIRE (s[mrDiodeCrush::thresholdIndex].min == Approx (-64.0f));
    REQUIRE (s[mrDiodeCrush::thresholdIndex].max == Approx (0.0f));
    REQUIRE (s[mrDiodeCrush::thresholdIndex].defaultValue == Approx (-12.0f));

    REQUIRE (std::string (s[mrDiodeCrush::attackIndex].id) == "attack");
    REQUIRE (choiceCount (s[mrDiodeCrush::attackIndex]) == 4);
    REQUIRE (s[mrDiodeCrush::attackIndex].defaultValue == Approx (2.0f));
    REQUIRE (choiceName (s[mrDiodeCrush::attackIndex], 2.0f) == "10 ms");

    REQUIRE (std::string (s[mrDiodeCrush::releaseIndex].id) == "release");
    REQUIRE (choiceCount (s[mrDiodeCrush::releaseIndex]) == 6);
    REQUIRE (s[mrDiodeCrush::releaseIndex].defaultValue == Approx (4.0f));
    REQUIRE (choiceName (s[mrDiodeCrush::releaseIndex], 4.0f) == "Auto 1");
    REQUIRE (choiceName (s[mrDiodeCrush::releaseIndex], 5.0f) == "Auto 2");

    REQUIRE (std::string (s[mrDiodeCrush::scFilterIndex].id) == "sc_filter");
    REQUIRE (s[mrDiodeCrush::scFilterIndex].min == Approx (10.0f));
    REQUIRE (s[mrDiodeCrush::scFilterIndex].max == Approx (200.0f));
    REQUIRE (s[mrDiodeCrush::scFilterIndex].logarithmic);

    REQUIRE (std::string (s[mrDiodeCrush::makeupGainIndex].id) == "makeup_gain");
    REQUIRE (s[mrDiodeCrush::makeupGainIndex].min == Approx (0.0f));
    REQUIRE (s[mrDiodeCrush::makeupGainIndex].max == Approx (25.0f));

    REQUIRE (std::string (s[mrDiodeCrush::mixIndex].id) == "mix");
    REQUIRE (s[mrDiodeCrush::mixIndex].defaultValue == Approx (1.0f));

    REQUIRE (std::string (s[mrDiodeCrush::powerIndex].id) == "power");
    REQUIRE (s[mrDiodeCrush::powerIndex].toggle);
    REQUIRE (s[mrDiodeCrush::powerIndex].defaultValue == Approx (1.0f));

    const auto& presets = builtInPresets (EffectType::mrDiodeCrush);
    REQUIRE (presets.size() == 8);
    REQUIRE (presets[0].name == "Init / Clean");
    REQUIRE (presets[1].name == "Drum Bus Punch");
    REQUIRE (presets[2].name == "Parallel Smash");
    REQUIRE (presets[3].name == "Room Mic Explode");
    REQUIRE (presets[4].name == "Bass Crush");
    REQUIRE (presets[5].name == "Vocal Grit");
    REQUIRE (presets[6].name == "Guitar Bite");
    REQUIRE (presets[7].name == "Mix Bus Glue");

    for (const auto& p : presets)
    {
        REQUIRE (p.description.find ("\xe2\x80\x94") == std::string::npos); // zero em-dashes
        const auto vals = valuesFor (EffectType::mrDiodeCrush, p);
        REQUIRE (vals.size() == 8);
    }
}

TEST_CASE ("Mr Di-ODECrush embedded ADAA1 suppresses aliasing by at least 6 dB and handles edge cases", "[dsp][diodecrush]")
{
    constexpr double sr = 48000.0;
    constexpr size_t n  = 8192;
    constexpr double f0 = 6841.0; // non-divisor of 48 kHz so folded aliases land on distinct bins
    constexpr double drive = 2.8;
    constexpr double asym  = 0.16;

    std::vector<double> naiveOut (n);
    std::vector<double> adaaOut (n);
    mrDiodeCrush::Adaa1State st;

    for (size_t i = 0; i < n; ++i)
    {
        const double u = drive * std::sin (2.0 * std::numbers::pi * f0 * static_cast<double> (i) / sr);
        naiveOut[i] = mrDiodeCrush::naiveDiodeShape (u, asym);
        adaaOut[i]  = mrDiodeCrush::adaa1DiodeShape (u, st, asym);
        REQUIRE (std::isfinite (adaaOut[i]));
    }

    // Sum linear power across aliased harmonics k = 4..11 (all exceed Nyquist = 24 kHz)
    double naiveAliasLin = 0.0;
    double adaaAliasLin  = 0.0;
    for (int k = 4; k <= 11; ++k)
    {
        const double af = foldFreq (static_cast<double> (k) * f0, sr);
        const double pNaiveDb = tonePowerDb (naiveOut, sr, af);
        const double pAdaaDb  = tonePowerDb (adaaOut, sr, af);
        naiveAliasLin += std::pow (10.0, pNaiveDb * 0.1);
        adaaAliasLin  += std::pow (10.0, pAdaaDb * 0.1);
    }

    const double suppressionDb = 10.0 * std::log10 (naiveAliasLin / std::max (1.0e-18, adaaAliasLin));
    INFO ("ADAA1 alias suppression vs naive diode shaper: " << suppressionDb << " dB");
    REQUIRE (suppressionDb >= 6.0);

    // Ill-conditioning fallback (|du| <= 1e-5) and extreme overflow/NaN/Inf safety
    mrDiodeCrush::Adaa1State edge;
    const double a0 = mrDiodeCrush::adaa1DiodeShape (0.5, edge, 0.15);
    const double a1 = mrDiodeCrush::adaa1DiodeShape (0.5 + 1.0e-9, edge, 0.15);
    REQUIRE (std::isfinite (a0));
    REQUIRE (std::isfinite (a1));
    REQUIRE (a1 == Approx (mrDiodeCrush::naiveDiodeShape (0.5, 0.15)).margin (1.0e-5));

    const double bigPos = mrDiodeCrush::adaa1DiodeShape (1.0e6, edge, 0.15);
    const double bigNeg = mrDiodeCrush::adaa1DiodeShape (-1.0e6, edge, 0.15);
    const double nanVal = mrDiodeCrush::adaa1DiodeShape (std::numeric_limits<double>::quiet_NaN(), edge, 0.15);
    const double infVal = mrDiodeCrush::adaa1DiodeShape (std::numeric_limits<double>::infinity(), edge, 0.15);
    REQUIRE (std::isfinite (bigPos));
    REQUIRE (std::isfinite (bigNeg));
    REQUIRE (nanVal == 0.0);
    REQUIRE (infVal == 0.0);
}

TEST_CASE ("Mr Di-ODECrush diode-bridge harmonics scale with GR and stay DC-free", "[dsp][diodecrush]")
{
    auto measureHarmonics = [] (float threshDb, double& h2RelDb, double& h3RelDb, double& dcAbs)
    {
        constexpr double sr = 48000.0;
        constexpr size_t total = 24000;
        auto fx = createEffect (EffectType::mrDiodeCrush);
        fx->prepare (sr, 256);
        fx->setParam (mrDiodeCrush::ratioIndex, 4.0f); // 6:1
        fx->setParam (mrDiodeCrush::thresholdIndex, threshDb);
        fx->setParam (mrDiodeCrush::attackIndex, 0.0f); // 0.1 ms
        fx->setParam (mrDiodeCrush::releaseIndex, 2.0f); // 800 ms
        fx->setParam (mrDiodeCrush::scFilterIndex, 10.0f);
        fx->setParam (mrDiodeCrush::makeupGainIndex, 0.0f);
        fx->setParam (mrDiodeCrush::mixIndex, 1.0f);
        fx->setParam (mrDiodeCrush::powerIndex, 1.0f);
        fx->reset();

        std::vector<float> l (total), r (total);
        for (size_t i = 0; i < total; ++i)
            l[i] = r[i] = 0.6f * std::sin (2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float> (i) / static_cast<float> (sr));
        runBlocks (*fx, l, r);

        std::vector<double> tail (8192);
        double mean = 0.0;
        for (size_t i = 0; i < tail.size(); ++i)
        {
            tail[i] = static_cast<double> (l[total - tail.size() + i]);
            mean += tail[i];
        }
        dcAbs = std::fabs (mean / static_cast<double> (tail.size()));

        const double f1 = tonePowerDb (tail, sr, 1000.0);
        const double f2 = tonePowerDb (tail, sr, 2000.0);
        const double f3 = tonePowerDb (tail, sr, 3000.0);
        h2RelDb = f2 - f1;
        h3RelDb = f3 - f1;
    };

    double cleanH2 = 0.0, cleanH3 = 0.0, cleanDc = 0.0;
    double crushH2 = 0.0, crushH3 = 0.0, crushDc = 0.0;
    measureHarmonics (0.0f, cleanH2, cleanH3, cleanDc);
    measureHarmonics (-36.0f, crushH2, crushH3, crushDc);

    // Deeper compression produces richer odd (3rd) and even (2nd) diode-bridge harmonics
    REQUIRE (crushH2 > cleanH2 + 6.0);
    REQUIRE (crushH3 > cleanH3 + 6.0);
    // 12 Hz DC blocker keeps steady-state DC offset tiny even under heavy asymmetric crush
    REQUIRE (cleanDc < 1.0e-3);
    REQUIRE (crushDc < 1.0e-3);
}

TEST_CASE ("Mr Di-ODECrush stepped ratios, attacks, fixed releases, and Auto 1 / Auto 2 recovery", "[dsp][diodecrush]")
{
    SECTION ("All 5 stepped ratios produce strictly deeper gain reduction")
    {
        std::vector<float> grs;
        for (int rIdx = 0; rIdx < 5; ++rIdx)
        {
            auto fx = createEffect (EffectType::mrDiodeCrush);
            fx->prepare (48000.0, 256);
            fx->setParam (mrDiodeCrush::ratioIndex, static_cast<float> (rIdx));
            fx->setParam (mrDiodeCrush::thresholdIndex, -24.0f);
            fx->setParam (mrDiodeCrush::attackIndex, 0.0f);
            fx->setParam (mrDiodeCrush::releaseIndex, 0.0f);
            fx->reset();

            std::vector<float> l (12000), r (12000);
            for (size_t i = 0; i < l.size(); ++i)
                l[i] = r[i] = 0.7f * std::sin (2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float> (i) / 48000.0f);
            runBlocks (*fx, l, r);
            grs.push_back (fx->gainReductionDb());
        }

        REQUIRE (grs[0] < -3.0f);
        for (size_t i = 1; i < grs.size(); ++i)
            REQUIRE (grs[i] < grs[i - 1] - 0.5f);
    }

    SECTION ("All 4 stepped attack times produce strictly monotonic transient clamping")
    {
        std::vector<float> onsetRms;
        for (int aIdx = 0; aIdx < 4; ++aIdx)
        {
            auto fx = createEffect (EffectType::mrDiodeCrush);
            fx->prepare (48000.0, 256);
            fx->setParam (mrDiodeCrush::ratioIndex, 4.0f); // 6:1
            fx->setParam (mrDiodeCrush::thresholdIndex, -30.0f);
            fx->setParam (mrDiodeCrush::attackIndex, static_cast<float> (aIdx));
            fx->setParam (mrDiodeCrush::releaseIndex, 1.0f);
            fx->reset();

            // 10 ms silence followed by 15 ms loud burst
            std::vector<float> l (1200, 0.0f), r (1200, 0.0f);
            for (size_t i = 480; i < 1200; ++i)
                l[i] = r[i] = 0.8f * std::sin (2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float> (i) / 48000.0f);
            runBlocks (*fx, l, r, 64);
            // Measure RMS over the first 6 ms of the burst (samples 480..768)
            onsetRms.push_back (rmsOf (l, 480, 768));
        }

        for (size_t i = 1; i < onsetRms.size(); ++i)
            REQUIRE (onsetRms[i] > onsetRms[i - 1] * 1.04f);
    }

    SECTION ("All 4 fixed release times recover monotonically slower from 100 ms to 1500 ms")
    {
        auto grAfterRecovery = [] (int relIdx, size_t burstSamples, size_t silentSamples) -> float
        {
            auto fx = createEffect (EffectType::mrDiodeCrush);
            fx->prepare (48000.0, 256);
            fx->setParam (mrDiodeCrush::ratioIndex, 4.0f);
            fx->setParam (mrDiodeCrush::thresholdIndex, -32.0f);
            fx->setParam (mrDiodeCrush::attackIndex, 0.0f); // 0.1 ms
            fx->setParam (mrDiodeCrush::releaseIndex, static_cast<float> (relIdx));
            fx->reset();

            std::vector<float> l (burstSamples + silentSamples, 0.0f);
            std::vector<float> r (burstSamples + silentSamples, 0.0f);
            for (size_t i = 0; i < burstSamples; ++i)
                l[i] = r[i] = 0.85f * std::sin (2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float> (i) / 48000.0f);
            runBlocks (*fx, l, r, 128);
            return fx->gainReductionDb();
        };

        std::vector<float> remainingGr;
        for (int relIdx = 0; relIdx < 4; ++relIdx)
            remainingGr.push_back (grAfterRecovery (relIdx, 14400, 14400)); // 300 ms burst, 300 ms silence

        // Slower release retains deeper (more negative) GR after 300 ms silence
        for (size_t i = 1; i < remainingGr.size(); ++i)
            REQUIRE (remainingGr[i] < remainingGr[i - 1] - 0.5f);

        // Auto 1: short 15 ms burst recovers faster than long 500 ms sustained hold
        const float auto1Short = grAfterRecovery (4, 720, 12000);   // 15 ms burst -> 250 ms silence
        const float auto1Long  = grAfterRecovery (4, 24000, 12000); // 500 ms hold -> 250 ms silence
        REQUIRE (auto1Short > auto1Long + 2.0f);

        // Auto 2: bus/mastering dual-stage is slower/smoother than Auto 1 on both short and long material
        const float auto2Short = grAfterRecovery (5, 720, 12000);
        const float auto2Long  = grAfterRecovery (5, 24000, 12000);
        REQUIRE (auto2Short > auto2Long + 2.0f);
        REQUIRE (auto2Short < auto1Short - 0.5f);
        REQUIRE (auto2Long  < auto1Long - 1.0f);
    }
}

TEST_CASE ("Mr Di-ODECrush internal SC HPF, clean linear makeup gain, and phase-coherent mix", "[dsp][diodecrush]")
{
    SECTION ("SC HPF 10 Hz Off vs 200 Hz filters sub-bass from detector without affecting 1 kHz")
    {
        auto measureGr = [] (float scHz, float toneHz) -> float
        {
            auto fx = createEffect (EffectType::mrDiodeCrush);
            fx->prepare (48000.0, 256);
            fx->setParam (mrDiodeCrush::ratioIndex, 3.0f); // 4:1
            fx->setParam (mrDiodeCrush::thresholdIndex, -24.0f);
            fx->setParam (mrDiodeCrush::attackIndex, 0.0f);
            fx->setParam (mrDiodeCrush::releaseIndex, 0.0f);
            fx->setParam (mrDiodeCrush::scFilterIndex, scHz);
            fx->reset();

            std::vector<float> l (16384), r (16384);
            for (size_t i = 0; i < l.size(); ++i)
                l[i] = r[i] = 0.7f * std::sin (2.0f * std::numbers::pi_v<float> * toneHz * static_cast<float> (i) / 48000.0f);
            runBlocks (*fx, l, r);
            return fx->gainReductionDb();
        };

        const float subOff = measureGr (10.0f, 45.0f);
        const float sub200 = measureGr (200.0f, 45.0f);
        const float midOff = measureGr (10.0f, 1000.0f);
        const float mid200 = measureGr (200.0f, 1000.0f);

        REQUIRE (subOff < -8.0f);
        REQUIRE (sub200 > subOff + 6.0f); // 45 Hz strongly attenuated by 200 Hz 12 dB/oct HPF
        REQUIRE (mid200 == Approx (midOff).margin (0.35f));
    }

    SECTION ("Clean linear makeup gain scales output accurately from 0 dB to +25 dB")
    {
        auto runWithMakeup = [] (float makeupDb) -> float
        {
            auto fx = createEffect (EffectType::mrDiodeCrush);
            fx->prepare (48000.0, 256);
            fx->setParam (mrDiodeCrush::thresholdIndex, 0.0f); // no compression
            fx->setParam (mrDiodeCrush::makeupGainIndex, makeupDb);
            fx->setParam (mrDiodeCrush::mixIndex, 1.0f);
            fx->reset();

            std::vector<float> l (8192), r (8192);
            for (size_t i = 0; i < l.size(); ++i)
                l[i] = r[i] = 0.03f * std::sin (2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float> (i) / 48000.0f);
            runBlocks (*fx, l, r);
            return rmsOf (l, 4096, 8192);
        };

        const float rms0  = runWithMakeup (0.0f);
        const float rms12 = runWithMakeup (12.0f);
        const float rms25 = runWithMakeup (25.0f);

        REQUIRE (20.0f * std::log10 (rms12 / rms0) == Approx (12.0f).margin (0.05f));
        REQUIRE (20.0f * std::log10 (rms25 / rms0) == Approx (25.0f).margin (0.05f));
    }

    SECTION ("Phase-coherent parallel mix: 0% bit-exact dry, 50% coherent blend, 100% wet")
    {
        auto runMix = [] (float mixVal, std::vector<float>& outL, std::vector<float>& outR)
        {
            auto fx = createEffect (EffectType::mrDiodeCrush);
            fx->prepare (48000.0, 256);
            fx->setParam (mrDiodeCrush::ratioIndex, 4.0f);
            fx->setParam (mrDiodeCrush::thresholdIndex, -28.0f);
            fx->setParam (mrDiodeCrush::attackIndex, 0.0f);
            fx->setParam (mrDiodeCrush::releaseIndex, 0.0f);
            fx->setParam (mrDiodeCrush::makeupGainIndex, 0.0f);
            fx->setParam (mrDiodeCrush::mixIndex, mixVal);
            fx->reset();

            outL.resize (8192);
            outR.resize (8192);
            for (size_t i = 0; i < outL.size(); ++i)
            {
                outL[i] = 0.65f * std::sin (2.0f * std::numbers::pi_v<float> * 440.0f * static_cast<float> (i) / 48000.0f);
                outR[i] = 0.45f * std::cos (2.0f * std::numbers::pi_v<float> * 330.0f * static_cast<float> (i) / 48000.0f);
            }
            runBlocks (*fx, outL, outR);
        };

        std::vector<float> dryRefL (8192), dryRefR (8192);
        for (size_t i = 0; i < dryRefL.size(); ++i)
        {
            dryRefL[i] = 0.65f * std::sin (2.0f * std::numbers::pi_v<float> * 440.0f * static_cast<float> (i) / 48000.0f);
            dryRefR[i] = 0.45f * std::cos (2.0f * std::numbers::pi_v<float> * 330.0f * static_cast<float> (i) / 48000.0f);
        }

        std::vector<float> l0, r0, l50, r50, l100, r100;
        runMix (0.0f, l0, r0);
        runMix (0.5f, l50, r50);
        runMix (1.0f, l100, r100);

        for (size_t i = 0; i < l0.size(); ++i)
        {
            REQUIRE (l0[i] == dryRefL[i]);
            REQUIRE (r0[i] == dryRefR[i]);
        }

        const float rmsDry = rmsOf (dryRefL, 4096, 8192);
        const float rms50  = rmsOf (l50, 4096, 8192);
        const float rms100 = rmsOf (l100, 4096, 8192);
        REQUIRE (rms100 < rmsDry * 0.5f);
        REQUIRE (rms50 > rms100 * 1.2f);
        REQUIRE (rms50 < rmsDry * 0.9f);

        // Phase coherence check at 50% mix: normalized cross-correlation with dry > 0.99
        double num = 0.0, dA = 0.0, dB = 0.0;
        for (size_t i = 4096; i < 8192; ++i)
        {
            num += static_cast<double> (dryRefL[i]) * static_cast<double> (l50[i]);
            dA  += static_cast<double> (dryRefL[i]) * static_cast<double> (dryRefL[i]);
            dB  += static_cast<double> (l50[i]) * static_cast<double> (l50[i]);
        }
        const double corr = num / std::sqrt (dA * dB);
        REQUIRE (corr > 0.99);
    }
}

TEST_CASE ("Mr Di-ODECrush clickless power bypass, VU reset, preset ramp, and multi-rate stability", "[dsp][diodecrush]")
{
    SECTION ("Power toggle Off/On crossfades smoothly without clicks and resets GR to 0 dB")
    {
        auto fx = createEffect (EffectType::mrDiodeCrush);
        fx->prepare (48000.0, 256);
        fx->setParam (mrDiodeCrush::ratioIndex, 4.0f);
        fx->setParam (mrDiodeCrush::thresholdIndex, -34.0f);
        fx->setParam (mrDiodeCrush::attackIndex, 0.0f);
        fx->setParam (mrDiodeCrush::releaseIndex, 0.0f);
        fx->setParam (mrDiodeCrush::makeupGainIndex, 10.0f);
        fx->setParam (mrDiodeCrush::mixIndex, 1.0f);
        fx->setParam (mrDiodeCrush::powerIndex, 1.0f);
        fx->reset();

        constexpr size_t seg = 4096;
        std::vector<float> dryL (seg * 3), dryR (seg * 3);
        for (size_t i = 0; i < dryL.size(); ++i)
            dryL[i] = dryR[i] = 0.5f * std::sin (2.0f * std::numbers::pi_v<float> * 220.0f * static_cast<float> (i) / 48000.0f);

        std::vector<float> outL = dryL, outR = dryR;

        // Segment 0: active compression
        for (size_t pos = 0; pos < seg; pos += 256)
            fx->process (outL.data() + pos, outR.data() + pos, 256, nullptr, nullptr, 120.0);
        REQUIRE (fx->gainReductionDb() < -10.0f);

        // Segment 1: switch power Off -> clickless 5 ms crossfade, VU resets to 0.0 dB, settled tail is bit-exact dry
        fx->setParam (mrDiodeCrush::powerIndex, 0.0f);
        for (size_t pos = seg; pos < seg * 2; pos += 256)
            fx->process (outL.data() + pos, outR.data() + pos, 256, nullptr, nullptr, 120.0);
        REQUIRE (fx->gainReductionDb() == 0.0f);
        for (size_t i = seg + 1024; i < seg * 2; ++i)
        {
            REQUIRE (outL[i] == dryL[i]);
            REQUIRE (outR[i] == dryR[i]);
        }

        // Segment 2: switch power back On -> clickless ramp back into compression
        fx->setParam (mrDiodeCrush::powerIndex, 1.0f);
        for (size_t pos = seg * 2; pos < seg * 3; pos += 256)
            fx->process (outL.data() + pos, outR.data() + pos, 256, nullptr, nullptr, 120.0);
        REQUIRE (fx->gainReductionDb() < -10.0f);

        // Max sample-to-sample jump across both power transitions stays small (no hard step click)
        const float jumpOff = maxDeltaOf (outL, seg - 16, seg + 512);
        const float jumpOn  = maxDeltaOf (outL, seg * 2 - 16, seg * 2 + 512);
        REQUIRE (jumpOff < 0.08f);
        REQUIRE (jumpOn < 0.08f);
    }

    SECTION ("Cycling all 8 factory presets mid-audio stays finite and click-free")
    {
        auto fx = createEffect (EffectType::mrDiodeCrush);
        fx->prepare (48000.0, 256);
        const auto& presets = builtInPresets (EffectType::mrDiodeCrush);

        std::vector<float> l (presets.size() * 2048), r (presets.size() * 2048);
        for (size_t i = 0; i < l.size(); ++i)
            l[i] = r[i] = 0.45f * std::sin (2.0f * std::numbers::pi_v<float> * 300.0f * static_cast<float> (i) / 48000.0f);

        for (size_t p = 0; p < presets.size(); ++p)
        {
            const auto vals = valuesFor (EffectType::mrDiodeCrush, presets[p]);
            for (size_t k = 0; k < vals.size(); ++k)
                fx->setParam (static_cast<int> (k), vals[k]);

            const size_t base = p * 2048;
            for (size_t off = 0; off < 2048; off += 256)
                fx->process (l.data() + base + off, r.data() + base + off, 256, nullptr, nullptr, 120.0);
        }

        for (size_t i = 0; i < l.size(); ++i)
        {
            REQUIRE (std::isfinite (l[i]));
            REQUIRE (std::isfinite (r[i]));
        }
        // Check transitions between consecutive presets have no huge step discontinuities
        for (size_t p = 1; p < presets.size(); ++p)
        {
            const size_t edge = p * 2048;
            REQUIRE (maxDeltaOf (l, edge - 4, edge + 16) < 0.25f);
        }
    }

    SECTION ("44.1 kHz, 48 kHz, and 96 kHz stability and NaN/Inf resilience")
    {
        for (double sr : { 44100.0, 48000.0, 96000.0 })
        {
            auto fx = createEffect (EffectType::mrDiodeCrush);
            fx->prepare (sr, 256);
            fx->setParam (mrDiodeCrush::ratioIndex, 3.0f);
            fx->setParam (mrDiodeCrush::thresholdIndex, -20.0f);
            fx->setParam (mrDiodeCrush::scFilterIndex, 100.0f);
            fx->setParam (mrDiodeCrush::makeupGainIndex, 4.0f);
            fx->reset();

            std::vector<float> l (8192), r (8192);
            for (size_t i = 0; i < l.size(); ++i)
                l[i] = r[i] = 0.6f * std::sin (2.0f * std::numbers::pi_v<float> * 440.0f * static_cast<float> (i) / static_cast<float> (sr));
            l[100] = std::numeric_limits<float>::quiet_NaN();
            r[101] = std::numeric_limits<float>::infinity();
            runBlocks (*fx, l, r);

            REQUIRE (fx->latencySamples() == 0);
            REQUIRE (fx->gainReductionDb() < -3.0f);
            for (size_t i = 0; i < l.size(); ++i)
            {
                REQUIRE (std::isfinite (l[i]));
                REQUIRE (std::isfinite (r[i]));
            }
            REQUIRE (peakOf (l, 4096, 8192) < 4.0f);
        }
    }
}

TEST_CASE ("Mr Di-ODECrush concurrent parameter writes and GR reads are lock-free and race-free", "[dsp][diodecrush][threads]")
{
    auto fx = createEffect (EffectType::mrDiodeCrush);
    fx->prepare (48000.0, 128);

    std::atomic<bool> stop { false };

    std::thread writer ([&]
    {
        uint32_t step = 0;
        while (! stop.load (std::memory_order_relaxed))
        {
            fx->setParam (mrDiodeCrush::ratioIndex, static_cast<float> (step % 5));
            fx->setParam (mrDiodeCrush::thresholdIndex, -64.0f + static_cast<float> (step % 65));
            fx->setParam (mrDiodeCrush::attackIndex, static_cast<float> (step % 4));
            fx->setParam (mrDiodeCrush::releaseIndex, static_cast<float> (step % 6));
            fx->setParam (mrDiodeCrush::scFilterIndex, 10.0f + static_cast<float> ((step * 7) % 190));
            fx->setParam (mrDiodeCrush::makeupGainIndex, static_cast<float> (step % 26));
            fx->setParam (mrDiodeCrush::mixIndex, static_cast<float> (step % 11) * 0.1f);
            fx->setParam (mrDiodeCrush::powerIndex, (step % 17 == 0) ? 0.0f : 1.0f);
            ++step;
        }
    });

    std::thread meterReader ([&]
    {
        float last = 0.0f;
        while (! stop.load (std::memory_order_relaxed))
        {
            last = fx->gainReductionDb();
            if (! std::isfinite (last))
                break;
        }
        REQUIRE (std::isfinite (last));
    });

    std::vector<float> l (128), r (128);
    for (int blk = 0; blk < 400; ++blk)
    {
        for (int i = 0; i < 128; ++i)
        {
            const float s = 0.65f * std::sin (2.0f * std::numbers::pi_v<float> * 440.0f * static_cast<float> (blk * 128 + i) / 48000.0f);
            l[static_cast<size_t> (i)] = s;
            r[static_cast<size_t> (i)] = s;
        }
        fx->process (l.data(), r.data(), 128, nullptr, nullptr, 120.0);
        for (float s : l)
            REQUIRE (std::isfinite (s));
        for (float s : r)
            REQUIRE (std::isfinite (s));
    }

    stop.store (true, std::memory_order_relaxed);
    writer.join();
    meterReader.join();
}
