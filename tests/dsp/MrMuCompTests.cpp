#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrMuComp.h>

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

    float rmsOf (const std::vector<float>& v, size_t from, size_t to)
    {
        double sum = 0.0;
        const size_t count = to > from ? to - from : 0;
        for (size_t i = from; i < to; ++i)
            sum += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return count > 0 ? static_cast<float> (std::sqrt (sum / static_cast<double> (count))) : 0.0f;
    }

    double dftMagAt (const std::vector<float>& x, double sr, double freqHz, size_t start, size_t count)
    {
        double re = 0.0, im = 0.0;
        for (size_t i = 0; i < count; ++i)
        {
            // Hann window for clean spectral separation
            const double w = 0.5 * (1.0 - std::cos (2.0 * std::numbers::pi * static_cast<double> (i) / static_cast<double> (count)));
            const double ph = 2.0 * std::numbers::pi * freqHz * static_cast<double> (i) / sr;
            const double s = static_cast<double> (x[start + i]) * w;
            re += s * std::cos (ph);
            im -= s * std::sin (ph);
        }
        return (4.0 / static_cast<double> (count)) * std::hypot (re, im);
    }

    double foldFrequency (double f, double sr)
    {
        double r = std::fmod (f, sr);
        if (r < 0.0) r += sr;
        if (r > 0.5 * sr) r = sr - r;
        return r;
    }
}

TEST_CASE ("Mr MUComp registry, exact defaults, zero latency, dry identity and helper math", "[dsp][mucomp]")
{
    auto fx = createEffect (EffectType::mrMuComp);
    REQUIRE (fx != nullptr);
    REQUIRE (fx->latencySamples() == 0);
    REQUIRE (supportsSidechain (EffectType::mrMuComp));
    REQUIRE (std::string (toString (EffectType::mrMuComp)) == "mrMuComp");
    REQUIRE (std::string (displayName (EffectType::mrMuComp)) == "Mr MUComp");
    REQUIRE (effectTypeFromString ("mrMuComp") == EffectType::mrMuComp);

    const auto& specs = paramSpecs (EffectType::mrMuComp);
    REQUIRE (specs.size() == 8);
    CHECK (std::string (specs[mrMuComp::inputGainIndex].id) == "input_gain");
    CHECK (specs[mrMuComp::inputGainIndex].defaultValue == Approx (0.0f));
    CHECK (std::string (specs[mrMuComp::thresholdIndex].id) == "threshold");
    CHECK (specs[mrMuComp::thresholdIndex].defaultValue == Approx (0.0f));
    CHECK (std::string (specs[mrMuComp::timeConstantIndex].id) == "time_constant");
    CHECK (specs[mrMuComp::timeConstantIndex].defaultValue == Approx (0.0f));
    CHECK (choiceCount (specs[mrMuComp::timeConstantIndex]) == 6);
    CHECK (std::string (specs[mrMuComp::scFilterIndex].id) == "sc_filter");
    CHECK (specs[mrMuComp::scFilterIndex].defaultValue == Approx (20.0f));
    CHECK (specs[mrMuComp::scFilterIndex].logarithmic);
    CHECK (std::string (specs[mrMuComp::dcBiasIndex].id) == "dc_bias");
    CHECK (specs[mrMuComp::dcBiasIndex].defaultValue == Approx (2.0f));
    CHECK (std::string (specs[mrMuComp::outputGainIndex].id) == "output_gain");
    CHECK (specs[mrMuComp::outputGainIndex].defaultValue == Approx (0.0f));
    CHECK (std::string (specs[mrMuComp::extScIndex].id) == "ext_sc");
    CHECK (specs[mrMuComp::extScIndex].defaultValue == Approx (0.0f));
    CHECK (specs[mrMuComp::extScIndex].toggle);
    CHECK (std::string (specs[mrMuComp::mixIndex].id) == "mix");
    CHECK (specs[mrMuComp::mixIndex].defaultValue == Approx (1.0f));

    // Helper math checks
    CHECK (mrMuComp::thresholdDb (0.0f) == Approx (0.0f));
    CHECK (mrMuComp::thresholdDb (5.0f) == Approx (-20.0f));
    CHECK (mrMuComp::thresholdDb (10.0f) == Approx (-40.0f));
    CHECK (mrMuComp::dcBiasRatio (0.0f) == Approx (1.5f));
    CHECK (mrMuComp::dcBiasRatio (10.0f) == Approx (20.0f));
    CHECK (mrMuComp::dcBiasKneeDb (0.0f) == Approx (18.0f));
    CHECK (mrMuComp::dcBiasKneeDb (10.0f) == Approx (2.0f));

    // Zero latency stays 0 after prepare across sample rates
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        fx->prepare (sr, 256);
        CHECK (fx->latencySamples() == 0);
    }

    SECTION ("Mix = 0% is bit-exact dry passthrough")
    {
        fx->prepare (48000.0, 256);
        fx->setParam (mrMuComp::inputGainIndex, 12.0f);
        fx->setParam (mrMuComp::thresholdIndex, 8.0f);
        fx->setParam (mrMuComp::dcBiasIndex, 9.0f);
        fx->setParam (mrMuComp::outputGainIndex, 6.0f);
        fx->setParam (mrMuComp::mixIndex, 0.0f);
        fx->reset();

        std::vector<float> l (2048), r (2048);
        for (size_t i = 0; i < l.size(); ++i)
        {
            l[i] = 0.7f * std::sin (2.0f * std::numbers::pi_v<float> * 440.0f * static_cast<float> (i) / 48000.0f);
            r[i] = 0.4f * std::cos (2.0f * std::numbers::pi_v<float> * 330.0f * static_cast<float> (i) / 48000.0f);
        }
        const auto refL = l, refR = r;
        runBlocks (*fx, l, r);
        for (size_t i = 0; i < l.size(); ++i)
        {
            REQUIRE (l[i] == refL[i]);
            REQUIRE (r[i] == refR[i]);
        }
    }
}

TEST_CASE ("Mr MUComp embedded 1st-order ADAA suppresses fold-back aliasing vs naive waveshaper", "[dsp][mucomp][adaa]")
{
    constexpr double sr = 48000.0;
    constexpr size_t total = 8192;
    constexpr size_t start = 1024;
    constexpr size_t win   = 4096;
    constexpr double asym  = 0.06;
    constexpr double drive = 4.0;

    for (double f0 : { 11000.0, 14000.0 })
    {
        std::vector<float> naiveBuf (total, 0.0f);
        std::vector<float> adaaBuf (total, 0.0f);

        double prevX = 0.0, prevF1 = 0.0;
        for (size_t i = 0; i < total; ++i)
        {
            const double x = drive * std::sin (2.0 * std::numbers::pi * f0 * static_cast<double> (i) / sr);
            naiveBuf[i] = mrMuComp::naiveTubeShape (static_cast<float> (x), static_cast<float> (asym));
            adaaBuf[i]  = mrMuComp::adaa1TubeShape (x, prevX, prevF1, asym);
        }

        // Measure folded alias energy at aliased harmonics (k = 2..7 where k*f0 > sr/2)
        double naiveAliasEnergy = 0.0;
        double adaaAliasEnergy  = 0.0;
        for (int k = 2; k <= 7; ++k)
        {
            const double hf = static_cast<double> (k) * f0;
            if (hf <= 0.5 * sr)
                continue;
            const double aliasedHz = foldFrequency (hf, sr);
            if (std::abs (aliasedHz - f0) < 200.0 || aliasedHz < 200.0)
                continue;
            const double mNaive = dftMagAt (naiveBuf, sr, aliasedHz, start, win);
            const double mAdaa  = dftMagAt (adaaBuf,  sr, aliasedHz, start, win);
            naiveAliasEnergy += mNaive * mNaive;
            adaaAliasEnergy  += mAdaa * mAdaa;
        }

        REQUIRE (naiveAliasEnergy > 1.0e-6);
        REQUIRE (adaaAliasEnergy > 0.0);
        const double suppressionDb = 10.0 * std::log10 (naiveAliasEnergy / adaaAliasEnergy);
        INFO ("f0 = " << f0 << " Hz -> ADAA1 alias suppression = " << suppressionDb << " dB");
        REQUIRE (suppressionDb >= 6.0);
    }

    // Ill-conditioning fallback (x == prevX) and extreme input overflow safety
    {
        double prevX = 0.5, prevF1 = 0.0;
        (void) mrMuComp::adaa1TubeShape (0.5, prevX, prevF1, 0.05);
        const float samePt = mrMuComp::adaa1TubeShape (0.5, prevX, prevF1, 0.05);
        REQUIRE (std::isfinite (samePt));
        CHECK (samePt == Approx (mrMuComp::naiveTubeShape (0.5f, 0.05f)).margin (1.0e-5f));

        const float hugePos = mrMuComp::adaa1TubeShape (1000.0, prevX, prevF1, 0.05);
        const float hugeNeg = mrMuComp::adaa1TubeShape (-1000.0, prevX, prevF1, 0.05);
        REQUIRE (std::isfinite (hugePos));
        REQUIRE (std::isfinite (hugeNeg));
    }
}

TEST_CASE ("Mr MUComp Vari-Mu signal flow, DC Bias morph, 6 time constants and output gain", "[dsp][mucomp]")
{
    constexpr double sr = 48000.0;

    SECTION ("Input drive and threshold monotonically control GR; output gain scales cleanly without changing GR")
    {
        auto measure = [&] (float inDb, float threshDial, float dcBias, float outDb, float& outRms) -> float
        {
            auto fx = createEffect (EffectType::mrMuComp);
            fx->prepare (sr, 256);
            fx->setParam (mrMuComp::inputGainIndex, inDb);
            fx->setParam (mrMuComp::thresholdIndex, threshDial);
            fx->setParam (mrMuComp::timeConstantIndex, 0.0f);
            fx->setParam (mrMuComp::scFilterIndex, 20.0f);
            fx->setParam (mrMuComp::dcBiasIndex, dcBias);
            fx->setParam (mrMuComp::outputGainIndex, outDb);
            fx->setParam (mrMuComp::mixIndex, 1.0f);
            fx->reset();

            std::vector<float> l (12000), r (12000);
            for (size_t i = 0; i < l.size(); ++i)
                l[i] = r[i] = 0.25f * std::sin (2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float> (i) / static_cast<float> (sr));
            runBlocks (*fx, l, r);
            outRms = rmsOf (l, 6000, 12000);
            return fx->gainReductionDb();
        };

        float rms0 = 0.0f, rms4 = 0.0f, rms8 = 0.0f;
        const float grT0 = measure (0.0f, 0.0f, 5.0f, 0.0f, rms0);
        const float grT4 = measure (0.0f, 4.0f, 5.0f, 0.0f, rms4);
        const float grT8 = measure (0.0f, 8.0f, 5.0f, 0.0f, rms8);
        CHECK (grT0 > -1.0f);
        CHECK (grT4 < grT0 - 1.0f);
        CHECK (grT8 < grT4 - 3.0f);

        // Input drive increases GR
        float rmsDrv = 0.0f;
        const float grDrv = measure (12.0f, 4.0f, 5.0f, 0.0f, rmsDrv);
        CHECK (grDrv < grT4 - 3.0f);

        // DC Bias (0 -> 5 -> 10) increases effective ratio / GR
        float rmsB0 = 0.0f, rmsB5 = 0.0f, rmsB10 = 0.0f;
        const float grB0  = measure (0.0f, 7.0f, 0.0f, 0.0f, rmsB0);
        const float grB5  = measure (0.0f, 7.0f, 5.0f, 0.0f, rmsB5);
        const float grB10 = measure (0.0f, 7.0f, 10.0f, 0.0f, rmsB10);
        CHECK (grB0 < -2.0f);
        CHECK (grB5 < grB0 - 2.0f);
        CHECK (grB10 < grB5 - 1.5f);

        // Output gain cleanly scales post-stage without affecting GR
        float rmsOut0 = 0.0f, rmsOutPlus6 = 0.0f;
        const float grOut0 = measure (0.0f, 6.0f, 5.0f, 0.0f, rmsOut0);
        const float grOut6 = measure (0.0f, 6.0f, 5.0f, 6.0f, rmsOutPlus6);
        CHECK (grOut6 == Approx (grOut0).margin (0.05f));
        const float outDeltaDb = 20.0f * std::log10 (rmsOutPlus6 / std::max (1.0e-6f, rmsOut0));
        CHECK (outDeltaDb == Approx (6.0f).margin (0.1f));
    }

    SECTION ("All 6 Time Constant positions produce distinct release curves including Pos 5 and Pos 6 program dependence")
    {
        auto runReleaseTest = [&] (int tcPos, int burstSamples, int tailSamples) -> float
        {
            auto fx = createEffect (EffectType::mrMuComp);
            fx->prepare (sr, 256);
            fx->setParam (mrMuComp::inputGainIndex, 0.0f);
            fx->setParam (mrMuComp::thresholdIndex, 8.0f);  // -32 dB
            fx->setParam (mrMuComp::timeConstantIndex, static_cast<float> (tcPos));
            fx->setParam (mrMuComp::scFilterIndex, 20.0f);
            fx->setParam (mrMuComp::dcBiasIndex, 8.0f);
            fx->setParam (mrMuComp::outputGainIndex, 0.0f);
            fx->setParam (mrMuComp::mixIndex, 1.0f);
            fx->reset();

            std::vector<float> l (static_cast<size_t> (burstSamples + tailSamples), 0.0f);
            std::vector<float> r (static_cast<size_t> (burstSamples + tailSamples), 0.0f);
            for (int i = 0; i < burstSamples; ++i)
                l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.7f;
            runBlocks (*fx, l, r);
            return fx->gainReductionDb();
        };

        // Fixed positions Pos 1..4: monotonically slower release (more negative remaining GR after 400 ms silence)
        const int burstSustained = static_cast<int> (0.5 * sr);
        const int tail400ms      = static_cast<int> (0.4 * sr);
        const float rPos1 = runReleaseTest (0, burstSustained, tail400ms);
        const float rPos2 = runReleaseTest (1, burstSustained, tail400ms);
        const float rPos3 = runReleaseTest (2, burstSustained, tail400ms);
        const float rPos4 = runReleaseTest (3, burstSustained, tail400ms);

        CHECK (rPos1 > rPos2 + 1.0f);
        CHECK (rPos2 > rPos3 + 1.0f);
        CHECK (rPos3 > rPos4 + 0.5f);

        // Pos 5 (dual-stage Auto): faster recovery after short 15 ms transient than after 500 ms sustained hold
        const float p5Short = runReleaseTest (4, static_cast<int> (0.015 * sr), static_cast<int> (0.25 * sr));
        const float p5Long  = runReleaseTest (4, static_cast<int> (0.500 * sr), static_cast<int> (0.25 * sr));
        CHECK (p5Short > p5Long + 2.0f);

        // Pos 6 (mastering multi-stage): program-dependent AND holds longer than Pos 5 after a 1.5 s sustained burst
        const float p6Short = runReleaseTest (5, static_cast<int> (0.015 * sr), static_cast<int> (0.50 * sr));
        const float p6Long  = runReleaseTest (5, static_cast<int> (1.500 * sr), static_cast<int> (0.50 * sr));
        const float p5VeryLong = runReleaseTest (4, static_cast<int> (1.500 * sr), static_cast<int> (0.50 * sr));
        CHECK (p6Short > p6Long + 2.0f);
        CHECK (p6Long < p5VeryLong - 1.0f);
    }

    SECTION ("Stereo link preserves L/R balance and 12 Hz DC blocker removes asymmetric DC offset")
    {
        auto fx = createEffect (EffectType::mrMuComp);
        fx->prepare (sr, 256);
        fx->setParam (mrMuComp::inputGainIndex, 0.0f);
        fx->setParam (mrMuComp::thresholdIndex, 6.0f);
        fx->setParam (mrMuComp::timeConstantIndex, 0.0f);
        fx->setParam (mrMuComp::dcBiasIndex, 5.0f);
        fx->reset();

        std::vector<float> l (16384), r (16384);
        for (size_t i = 0; i < l.size(); ++i)
        {
            const float s = std::sin (2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float> (i) / static_cast<float> (sr));
            l[i] = 0.6f * s;
            r[i] = 0.15f * s; // 4:1 ratio
        }
        runBlocks (*fx, l, r);
        REQUIRE (fx->gainReductionDb() < -4.0f);
        const float rmsL = rmsOf (l, 8192, 16384);
        const float rmsR = rmsOf (r, 8192, 16384);
        CHECK (rmsL / std::max (1.0e-6f, rmsR) == Approx (4.0f).margin (0.08f));

        // Hot asymmetric drive DC check
        fx->setParam (mrMuComp::inputGainIndex, 18.0f);
        fx->setParam (mrMuComp::thresholdIndex, 0.0f);
        fx->setParam (mrMuComp::dcBiasIndex, 10.0f);
        fx->reset();
        std::vector<float> dl (48000), dr (48000);
        for (size_t i = 0; i < dl.size(); ++i)
            dl[i] = dr[i] = 0.5f * std::sin (2.0f * std::numbers::pi_v<float> * 500.0f * static_cast<float> (i) / static_cast<float> (sr));
        runBlocks (*fx, dl, dr);
        double meanL = 0.0;
        for (size_t i = 24000; i < 48000; ++i)
            meanL += static_cast<double> (dl[i]);
        meanL /= 24000.0;
        CHECK (std::abs (meanL) < 1.0e-3);
    }
}

TEST_CASE ("Mr MUComp sidechain HPF, external key routing and disconnected fallback", "[dsp][mucomp]")
{
    constexpr double sr = 48000.0;

    SECTION ("SC Filter 20 Hz (Off) vs 250 Hz vs 1000 Hz progressively reduces GR on 60 Hz tone without filtering audio")
    {
        auto measure60HzGr = [&] (float scHz) -> float
        {
            auto fx = createEffect (EffectType::mrMuComp);
            fx->prepare (sr, 256);
            fx->setParam (mrMuComp::thresholdIndex, 9.0f);  // -36 dB so 250 Hz (-25 dB at 60 Hz) still triggers moderate GR while 1000 Hz (-49 dB) clears completely
            fx->setParam (mrMuComp::timeConstantIndex, 0.0f);
            fx->setParam (mrMuComp::scFilterIndex, scHz);
            fx->setParam (mrMuComp::dcBiasIndex, 8.0f);
            fx->reset();

            std::vector<float> l (16384), r (16384);
            for (size_t i = 0; i < l.size(); ++i)
                l[i] = r[i] = 0.8f * std::sin (2.0f * std::numbers::pi_v<float> * 60.0f * static_cast<float> (i) / static_cast<float> (sr));
            runBlocks (*fx, l, r);
            return fx->gainReductionDb();
        };

        const float grOff  = measure60HzGr (20.0f);
        const float gr250  = measure60HzGr (250.0f);
        const float gr1000 = measure60HzGr (1000.0f);
        CHECK (grOff < -15.0f);
        CHECK (gr250 > grOff + 5.0f);
        CHECK (gr1000 > gr250 + 3.0f);
        CHECK (gr1000 > -0.5f); // 1000 Hz 12 dB/oct HPF attenuates 60 Hz by ~49 dB -> virtually zero GR

        // Audio path itself must NOT be high-pass filtered when sc_filter = 1000 Hz
        auto fx = createEffect (EffectType::mrMuComp);
        fx->prepare (sr, 256);
        fx->setParam (mrMuComp::thresholdIndex, 0.0f);
        fx->setParam (mrMuComp::scFilterIndex, 1000.0f);
        fx->reset();
        std::vector<float> l (16384), r (16384);
        for (size_t i = 0; i < l.size(); ++i)
            l[i] = r[i] = 0.2f * std::sin (2.0f * std::numbers::pi_v<float> * 60.0f * static_cast<float> (i) / static_cast<float> (sr));
        const float inRms = rmsOf (l, 8192, 16384);
        runBlocks (*fx, l, r);
        const float outRms = rmsOf (l, 8192, 16384);
        const float diffDb = 20.0f * std::log10 (outRms / std::max (1.0e-6f, inRms));
        CHECK (std::fabs (diffDb) < 0.5f);
    }

    SECTION ("ext_sc = 1 routes external key, ext_sc = 0 ignores it, and nullptr sidechain falls back to internal")
    {
        auto fx = createEffect (EffectType::mrMuComp);
        fx->prepare (sr, 256);
        fx->setParam (mrMuComp::thresholdIndex, 6.0f);  // -24 dB
        fx->setParam (mrMuComp::timeConstantIndex, 0.0f);
        fx->setParam (mrMuComp::dcBiasIndex, 8.0f);
        fx->setParam (mrMuComp::scFilterIndex, 20.0f);

        // 1. ext_sc = 1 with loud key ducks quiet main
        fx->setParam (mrMuComp::extScIndex, 1.0f);
        fx->reset();
        std::vector<float> l (12000), r (12000), scL (12000), scR (12000);
        for (size_t i = 0; i < l.size(); ++i)
        {
            const float s = std::sin (2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float> (i) / static_cast<float> (sr));
            l[i] = r[i] = 0.04f * s;     // -28 dBFS main (below threshold)
            scL[i] = scR[i] = 0.8f * s;  // -2 dBFS key (well above threshold)
        }
        runBlocks (*fx, l, r, scL.data(), scR.data());
        CHECK (fx->gainReductionDb() < -10.0f);
        CHECK (rmsOf (l, 6000, 12000) < 0.012f);

        // 2. ext_sc = 0 ignores loud key -> quiet main stays uncompressed
        fx->setParam (mrMuComp::extScIndex, 0.0f);
        fx->reset();
        for (size_t i = 0; i < l.size(); ++i)
        {
            const float s = std::sin (2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float> (i) / static_cast<float> (sr));
            l[i] = r[i] = 0.04f * s;
        }
        runBlocks (*fx, l, r, scL.data(), scR.data());
        CHECK (fx->gainReductionDb() > -1.0f);

        // 3. ext_sc = 1 with nullptr sidechain falls back cleanly to internal feedback signal
        fx->setParam (mrMuComp::extScIndex, 1.0f);
        fx->reset();
        for (size_t i = 0; i < l.size(); ++i)
            l[i] = r[i] = 0.7f * std::sin (2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float> (i) / static_cast<float> (sr));
        runBlocks (*fx, l, r, nullptr, nullptr);
        CHECK (fx->gainReductionDb() < -8.0f);
    }
}

TEST_CASE ("Mr MUComp stability across 44.1/48/96 kHz, extreme inputs, all 9 factory presets and click-free preset switching", "[dsp][mucomp]")
{
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        auto fx = createEffect (EffectType::mrMuComp);
        fx->prepare (sr, 256);
        fx->setParam (mrMuComp::inputGainIndex, 24.0f);
        fx->setParam (mrMuComp::thresholdIndex, 10.0f);
        fx->setParam (mrMuComp::dcBiasIndex, 10.0f);
        fx->setParam (mrMuComp::scFilterIndex, 1000.0f);

        std::vector<float> l { std::numeric_limits<float>::quiet_NaN(), 100.0f, std::numeric_limits<float>::infinity(), -100.0f, 0.0f, 0.0f, 0.0f, 0.0f };
        std::vector<float> r { -std::numeric_limits<float>::infinity(), -100.0f, std::numeric_limits<float>::quiet_NaN(), 100.0f, 0.0f, 0.0f, 0.0f, 0.0f };
        fx->process (l.data(), r.data(), static_cast<int> (l.size()), nullptr, nullptr, 120.0);

        for (size_t i = 0; i < l.size(); ++i)
        {
            REQUIRE (std::isfinite (l[i]));
            REQUIRE (std::isfinite (r[i]));
            REQUIRE (std::fabs (l[i]) < 64.0f);
            REQUIRE (std::fabs (r[i]) < 64.0f);
        }
        CHECK (std::isfinite (fx->gainReductionDb()));
    }

    const auto& presets = builtInPresets (EffectType::mrMuComp);
    const auto& specs = paramSpecs (EffectType::mrMuComp);
    REQUIRE (presets.size() == 9);

    const std::vector<std::string> expectedIds {
        "mrMuCompInitClean", "mrMuCompVocalGlue", "mrMuCompDrumBusSmash", "mrMuCompParallelCrunch",
        "mrMuCompBassLeveler", "mrMuCompMasterBusPolish", "mrMuCompWarmTubeSaturation", "mrMuCompSidechainPump",
        "mrMuCompDrumBusGlue"
    };
    for (size_t idx = 0; idx < expectedIds.size(); ++idx)
        CHECK (presets[idx].id == expectedIds[idx]);

    for (const auto& p : presets)
    {
        REQUIRE (p.description.find ("\xe2\x80\x94") == std::string::npos);
        const auto vals = valuesFor (EffectType::mrMuComp, p);
        REQUIRE (vals.size() == specs.size());
        auto fx = createEffect (EffectType::mrMuComp);
        fx->prepare (48000.0, 256);
        for (size_t i = 0; i < vals.size(); ++i)
            fx->setParam (static_cast<int> (i), vals[i]);
        std::vector<float> l (1024, 0.3f), r (1024, 0.3f);
        runBlocks (*fx, l, r);
        for (float s : l)
            REQUIRE (std::isfinite (s));
    }

    // Smooth click-free preset switching across all 9 presets mid-stream (~5 ms Glide)
    {
        auto fx = createEffect (EffectType::mrMuComp);
        fx->prepare (48000.0, 256);
        const int block = 256;
        float prevOutL = 0.0f;
        float maxSwitchStep = 0.0f;
        size_t sampleIdx = 0;

        for (size_t pIdx = 0; pIdx < presets.size(); ++pIdx)
        {
            const auto vals = valuesFor (EffectType::mrMuComp, presets[pIdx]);
            for (size_t i = 0; i < vals.size(); ++i)
                fx->setParam (static_cast<int> (i), vals[i]);

            for (int b = 0; b < 4; ++b)
            {
                std::vector<float> l (static_cast<size_t> (block)), r (static_cast<size_t> (block));
                for (int i = 0; i < block; ++i)
                {
                    const float s = 0.25f * std::sin (2.0f * std::numbers::pi_v<float> * 440.0f * static_cast<float> (sampleIdx++) / 48000.0f);
                    l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = s;
                }
                fx->process (l.data(), r.data(), block, nullptr, nullptr, 120.0);
                for (int i = 0; i < block; ++i)
                {
                    REQUIRE (std::isfinite (l[static_cast<size_t> (i)]));
                    REQUIRE (std::isfinite (r[static_cast<size_t> (i)]));
                    if (pIdx > 0 || b > 0 || i > 0)
                        maxSwitchStep = std::max (maxSwitchStep, std::fabs (l[static_cast<size_t> (i)] - prevOutL));
                    prevOutL = l[static_cast<size_t> (i)];
                }
            }
        }
        INFO ("Max sample-to-sample step across all 9 preset switches = " << maxSwitchStep);
        CHECK (maxSwitchStep < 0.12f);
    }
}

TEST_CASE ("Mr MUComp lock-free parameter updates and GR meter reads are thread-safe", "[dsp][mucomp][threads]")
{
    auto fx = createEffect (EffectType::mrMuComp);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 128);

    std::atomic<bool> stop { false };
    std::atomic<bool> uiOk { true };

    std::thread uiThread ([&]
    {
        std::uint32_t step = 0;
        while (! stop.load (std::memory_order_relaxed))
        {
            const float f = static_cast<float> (step % 100) / 99.0f;
            fx->setParam (mrMuComp::inputGainIndex, -12.0f + 24.0f * f);
            fx->setParam (mrMuComp::thresholdIndex, 10.0f * f);
            fx->setParam (mrMuComp::timeConstantIndex, static_cast<float> (step % 6));
            fx->setParam (mrMuComp::scFilterIndex, 20.0f + 980.0f * f);
            fx->setParam (mrMuComp::dcBiasIndex, 10.0f * f);
            fx->setParam (mrMuComp::outputGainIndex, -6.0f + 12.0f * f);
            fx->setParam (mrMuComp::extScIndex, (step & 1u) != 0u ? 1.0f : 0.0f);
            fx->setParam (mrMuComp::mixIndex, f);

            const float gr = fx->gainReductionDb();
            if (! std::isfinite (gr) || gr > 0.001f || gr < -31.0f)
                uiOk.store (false, std::memory_order_relaxed);
            ++step;
        }
    });

    std::vector<float> l (128), r (128), scL (128), scR (128);
    bool audioOk = true;
    for (int block = 0; block < 400; ++block)
    {
        for (int i = 0; i < 128; ++i)
        {
            const float ph = static_cast<float> (block * 128 + i) * 0.05f;
            l[static_cast<size_t> (i)] = 0.5f * std::sin (ph);
            r[static_cast<size_t> (i)] = 0.4f * std::cos (ph * 1.1f);
            scL[static_cast<size_t> (i)] = scR[static_cast<size_t> (i)] = 0.6f * std::sin (ph * 0.5f);
        }
        fx->process (l.data(), r.data(), 128, scL.data(), scR.data(), 120.0);
        for (int i = 0; i < 128; ++i)
        {
            if (! std::isfinite (l[static_cast<size_t> (i)]) || ! std::isfinite (r[static_cast<size_t> (i)]))
                audioOk = false;
        }
    }

    stop.store (true, std::memory_order_relaxed);
    uiThread.join();

    REQUIRE (audioOk);
    REQUIRE (uiOk.load (std::memory_order_relaxed));
}
