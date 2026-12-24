#include <ms/dsp/MrOss.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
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
        return 20.0f * std::log10 (std::max (toneAmp (buf, sr, freqHz, start, count), 1.0e-9f));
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

    float maxSampleStep (const std::vector<float>& buf, size_t from, size_t to)
    {
        float m = 0.0f;
        for (size_t i = from + 1; i < to && i < buf.size(); ++i)
            m = std::max (m, std::fabs (buf[i] - buf[i - 1]));
        return m;
    }
}

TEST_CASE ("Mr OSS registry, 14-param contract, aliases and latency reporting", "[dsp][oss][mrOss]")
{
    CHECK (allEffectTypes.size() == 49);
    CHECK (std::string (toString (EffectType::mrOss)) == "mrOss");
    CHECK (std::string (displayName (EffectType::mrOss)) == "Mr OSS");
    CHECK (std::string (describe (EffectType::mrOss)).find ("Variable-mu tube feedback limiting amplifier") != std::string::npos);
    CHECK (effectTypeFromString ("mrOss") == EffectType::mrOss);
    CHECK (effectTypeFromString ("mr_oss") == EffectType::mrOss);
    CHECK (effectTypeFromString ("native:mr_oss") == EffectType::mrOss);
    CHECK (supportsSidechain (EffectType::mrOss));

    const auto& specs = paramSpecs (EffectType::mrOss);
    REQUIRE (specs.size() == static_cast<size_t> (mrOss::paramCount));
    CHECK (std::string (specs[mrOss::inputDbIndex].id)      == "input_db");
    CHECK (std::string (specs[mrOss::outputDbIndex].id)     == "output_db");
    CHECK (std::string (specs[mrOss::ratioIndex].id)        == "ratio");
    CHECK (std::string (specs[mrOss::attackMsIndex].id)     == "attack_ms");
    CHECK (std::string (specs[mrOss::releaseMsIndex].id)    == "release_ms");
    CHECK (std::string (specs[mrOss::mixPctIndex].id)       == "mix_pct");
    CHECK (std::string (specs[mrOss::scHpfHzIndex].id)      == "sc_hpf_hz");
    CHECK (std::string (specs[mrOss::scMidFreqHzIndex].id)  == "sc_mid_freq_hz");
    CHECK (std::string (specs[mrOss::scMidGainDbIndex].id)  == "sc_mid_gain_db");
    CHECK (std::string (specs[mrOss::scHfDbIndex].id)       == "sc_hf_db");
    CHECK (std::string (specs[mrOss::extScIndex].id)        == "ext_sc");
    CHECK (std::string (specs[mrOss::interstageIndex].id)   == "interstage");
    CHECK (std::string (specs[mrOss::powerIndex].id)        == "power");
    CHECK (std::string (specs[mrOss::oversample4xIndex].id) == "oversample_4x");

    CHECK (specs[mrOss::inputDbIndex].min == Approx (0.0f));
    CHECK (specs[mrOss::inputDbIndex].max == Approx (60.0f));
    CHECK (specs[mrOss::inputDbIndex].defaultValue == Approx (18.0f));
    CHECK (specs[mrOss::outputDbIndex].min == Approx (-30.0f));
    CHECK (specs[mrOss::outputDbIndex].max == Approx (30.0f));
    CHECK (specs[mrOss::outputDbIndex].defaultValue == Approx (0.0f));
    CHECK (choiceCount (specs[mrOss::ratioIndex]) == 4);
    CHECK (choiceName (specs[mrOss::ratioIndex], 0.0f) == "2:1");
    CHECK (choiceName (specs[mrOss::ratioIndex], 1.0f) == "4:1");
    CHECK (choiceName (specs[mrOss::ratioIndex], 2.0f) == "8:1");
    CHECK (choiceName (specs[mrOss::ratioIndex], 3.0f) == "12:1");
    CHECK (specs[mrOss::attackMsIndex].logarithmic);
    CHECK (specs[mrOss::releaseMsIndex].logarithmic);
    CHECK (specs[mrOss::scHpfHzIndex].logarithmic);
    CHECK (specs[mrOss::scMidFreqHzIndex].logarithmic);
    CHECK (specs[mrOss::extScIndex].toggle);
    CHECK (specs[mrOss::interstageIndex].toggle);
    CHECK (specs[mrOss::powerIndex].toggle);
    CHECK (specs[mrOss::oversample4xIndex].toggle);

    for (const auto& s : specs)
    {
        CHECK (s.min < s.max);
        CHECK (s.defaultValue >= s.min);
        CHECK (s.defaultValue <= s.max);
    }

    auto fx = createEffect (EffectType::mrOss);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 256);
    CHECK (fx->latencySamples() == 0);
    fx->setParam (mrOss::oversample4xIndex, 1.0f);
    CHECK (fx->latencySamples() == 16);
    fx->setParam (mrOss::oversample4xIndex, 0.0f);
    CHECK (fx->latencySamples() == 0);

    // Non-MrOss effect returns safe default telemetry
    auto other = createEffect (EffectType::mrGlue);
    REQUIRE (other != nullptr);
    const auto otherTel = mrOss::readTelemetry (*other);
    CHECK (otherTel.gainReductionDb == 0.0f);
    CHECK (otherTel.hfReductionDb == 0.0f);
    CHECK_FALSE (otherTel.extScActive);
    CHECK (otherTel.interstageIn);
    CHECK_FALSE (otherTel.oversample4x);
}

TEST_CASE ("Mr OSS gain-compensated INPUT (0-60 dB) balances output across all 4 ratios while increasing GR and warmth", "[dsp][oss][mrOss]")
{
    constexpr double sr = 48000.0;
    constexpr size_t n = 16384;
    const auto src = makeSine (sr, n, 1000.0, 0.12589f);   // -18 dBFS peak nominal studio level
    const float srcRms = rmsOf (src, 8192, n);

    for (int ratioStep = 0; ratioStep < 4; ++ratioStep)
    {
        float minGainDb = 100.0f;
        float maxGainDb = -100.0f;
        float prevGr = 1.0f;
        float thdAt0 = 0.0f;
        float thdAt60 = 0.0f;

        for (const float inputDb : { 0.0f, 12.0f, 18.0f, 30.0f, 42.0f, 54.0f, 60.0f })
        {
            auto fx = createEffect (EffectType::mrOss);
            fx->prepare (sr, 256);
            fx->setParam (mrOss::ratioIndex, static_cast<float> (ratioStep));
            fx->setParam (mrOss::inputDbIndex, inputDb);
            fx->setParam (mrOss::interstageIndex, 0.0f);
            fx->reset();

            auto l = src, r = src;
            runBlocks (*fx, l, r);

            const float outRms = rmsOf (l, 8192, n);
            const float gainDb = 20.0f * std::log10 (std::max (outRms, 1.0e-9f) / srcRms);
            const auto tel = mrOss::readTelemetry (*fx);

            minGainDb = std::min (minGainDb, gainDb);
            maxGainDb = std::max (maxGainDb, gainDb);

            INFO ("ratioStep=" << ratioStep << " inputDb=" << inputDb
                  << " gainDb=" << gainDb << " grDb=" << tel.gainReductionDb);
            CHECK (std::fabs (gainDb) <= 1.2f);
            if (inputDb >= 18.0f)
                CHECK (tel.gainReductionDb <= prevGr + 0.05f);
            prevGr = tel.gainReductionDb;

            const float thd = measureThdRatio (l, sr, 1000.0, 8192, 4800);
            if (inputDb == 0.0f)  thdAt0  = thd;
            if (inputDb == 60.0f) thdAt60 = thd;
        }

        const float spreadDb = maxGainDb - minGainDb;
        INFO ("ratioStep=" << ratioStep << " total 0-60 dB spread=" << spreadDb
              << " dB, thdAt0=" << thdAt0 << ", thdAt60=" << thdAt60);
        CHECK (spreadDb <= 1.5f);
        CHECK (thdAt60 > thdAt0 * 3.0f);
    }
}

TEST_CASE ("Mr OSS stepped ratios (2:1, 4:1, 8:1, 12:1), attack/release ballistics and ratio tightening", "[dsp][oss][mrOss]")
{
    constexpr double sr = 48000.0;

    SECTION ("Steady-state compression ratio accuracy at 1x and 4x")
    {
        constexpr size_t n = 16384;
        const std::array<float, 4> expectedRatios { 2.0f, 4.0f, 8.0f, 12.0f };
        const std::array<float, 4> tolerances     { 0.25f, 0.45f, 0.9f, 1.4f };

        for (const bool use4x : { false, true })
        {
            for (int rIdx = 0; rIdx < 4; ++rIdx)
            {
                auto measureOutDb = [&] (float amp) -> float
                {
                    auto fx = createEffect (EffectType::mrOss);
                    fx->prepare (sr, 256);
                    fx->setParam (mrOss::oversample4xIndex, use4x ? 1.0f : 0.0f);
                    fx->setParam (mrOss::ratioIndex, static_cast<float> (rIdx));
                    fx->setParam (mrOss::inputDbIndex, 30.0f);   // +12 dB drive puts both tones well above knee
                    fx->setParam (mrOss::attackMsIndex, 0.4f);
                    fx->setParam (mrOss::releaseMsIndex, 200.0f);
                    fx->setParam (mrOss::interstageIndex, 0.0f);
                    fx->reset();

                    auto l = makeSine (sr, n, 1000.0, amp);
                    auto r = l;
                    runBlocks (*fx, l, r);
                    return toneDb (l, sr, 1000.0, 8192, 4800);
                };

                // 12 dB input step: -18 dBFS (0.12589) to -6 dBFS (0.50119)
                const float outLowDb  = measureOutDb (0.12589f);
                const float outHighDb = measureOutDb (0.50119f);
                const float deltaOut  = outHighDb - outLowDb;
                const float measuredRatio = 12.0f / std::max (deltaOut, 1.0e-4f);

                INFO ("4x=" << use4x << " ratioStep=" << rIdx
                      << " expected=" << expectedRatios[static_cast<size_t> (rIdx)]
                      << " measured=" << measuredRatio << " deltaOut=" << deltaOut);
                CHECK (measuredRatio == Approx (expectedRatios[static_cast<size_t> (rIdx)]).margin (tolerances[static_cast<size_t> (rIdx)]));
            }
        }
    }

    SECTION ("Attack speed ordering (0.1 ms faster than 2.0 ms; 12:1 tighter than 4:1)")
    {
        auto measureBurstGr = [&] (int ratioStep, float attackMs) -> float
        {
            auto fx = createEffect (EffectType::mrOss);
            fx->prepare (sr, 256);
            fx->setParam (mrOss::ratioIndex, static_cast<float> (ratioStep));
            fx->setParam (mrOss::inputDbIndex, 24.0f);
            fx->setParam (mrOss::attackMsIndex, attackMs);
            fx->setParam (mrOss::releaseMsIndex, 160.0f);
            fx->reset();

            // 0.5 ms burst (24 samples at 48 kHz)
            std::vector<float> l (24, 0.7f), r (24, 0.7f);
            fx->process (l.data(), r.data(), 24, nullptr, nullptr, 120.0);
            return mrOss::readTelemetry (*fx).gainReductionDb;
        };

        const float grFast = measureBurstGr (1, 0.1f);
        const float grSlow = measureBurstGr (1, 2.0f);
        const float gr4to1 = measureBurstGr (1, 1.0f);
        const float gr12to1 = measureBurstGr (3, 1.0f);

        INFO ("Burst GR: 0.1ms=" << grFast << " 2.0ms=" << grSlow
              << " 4:1@1ms=" << gr4to1 << " 12:1@1ms=" << gr12to1);
        CHECK (grFast < grSlow - 3.0f);
        CHECK (gr12to1 < gr4to1 - 1.5f);
    }

    SECTION ("Release speed ordering (27 ms recovers much faster than 572 ms)")
    {
        auto measureTailGr = [&] (float releaseMs) -> float
        {
            auto fx = createEffect (EffectType::mrOss);
            fx->prepare (sr, 256);
            fx->setParam (mrOss::ratioIndex, 2.0f);
            fx->setParam (mrOss::inputDbIndex, 30.0f);
            fx->setParam (mrOss::attackMsIndex, 0.2f);
            fx->setParam (mrOss::releaseMsIndex, releaseMs);
            fx->reset();

            // 100 ms burst followed by 100 ms silence
            std::vector<float> l (9600, 0.0f), r (9600, 0.0f);
            for (size_t i = 0; i < 4800; ++i)
                l[i] = r[i] = 0.7f;
            runBlocks (*fx, l, r);
            return mrOss::readTelemetry (*fx).gainReductionDb;
        };

        const float afterFastRel = measureTailGr (27.0f);
        const float afterSlowRel = measureTailGr (572.0f);
        INFO ("After 100 ms tail: 27ms=" << afterFastRel << " dB, 572ms=" << afterSlowRel << " dB");
        CHECK (afterFastRel > afterSlowRel + 6.0f);
    }
}

TEST_CASE ("Mr OSS 4-control detector: HPF, MID bell and HF dynamic high-shelf attenuation", "[dsp][oss][mrOss]")
{
    constexpr double sr = 48000.0;
    constexpr size_t n = 16384;

    SECTION ("Detector HPF (20-500 Hz) ignores sub-bass without filtering audio path")
    {
        const auto subBass = makeSine (sr, n, 45.0, 0.6f);

        auto runHpf = [&] (float hpfHz, float& outRms) -> float
        {
            auto fx = createEffect (EffectType::mrOss);
            fx->prepare (sr, 256);
            fx->setParam (mrOss::ratioIndex, 2.0f);   // 8:1
            fx->setParam (mrOss::inputDbIndex, 24.0f);
            fx->setParam (mrOss::attackMsIndex, 0.5f);
            fx->setParam (mrOss::scHpfHzIndex, hpfHz);
            fx->setParam (mrOss::interstageIndex, 0.0f);
            fx->reset();

            auto l = subBass, r = subBass;
            runBlocks (*fx, l, r);
            outRms = rmsOf (l, 8192, n);
            return mrOss::readTelemetry (*fx).gainReductionDb;
        };

        float rms20 = 0.0f, rms500 = 0.0f;
        const float gr20  = runHpf (20.0f, rms20);
        const float gr500 = runHpf (500.0f, rms500);
        INFO ("HPF 45 Hz tone: gr20=" << gr20 << " dB, gr500=" << gr500
              << " dB, rms20=" << rms20 << ", rms500=" << rms500);
        CHECK (gr20 < -10.0f);
        CHECK (gr500 > gr20 + 9.0f);
        CHECK (rms500 > rms20 * 2.0f);
    }

    SECTION ("Detector MID bell (MID F. + MID G.) selectively emphasizes or relaxes midrange GR")
    {
        auto runMid = [&] (double toneHz, float midGainDb) -> float
        {
            auto fx = createEffect (EffectType::mrOss);
            fx->prepare (sr, 256);
            fx->setParam (mrOss::ratioIndex, 2.0f);   // 8:1
            fx->setParam (mrOss::inputDbIndex, 24.0f);
            fx->setParam (mrOss::scMidFreqHzIndex, 2500.0f);
            fx->setParam (mrOss::scMidGainDbIndex, midGainDb);
            fx->reset();

            auto l = makeSine (sr, n, toneHz, 0.35f);
            auto r = l;
            runBlocks (*fx, l, r);
            return mrOss::readTelemetry (*fx).gainReductionDb;
        };

        const float grCut   = runMid (2500.0, -6.0f);
        const float grFlat  = runMid (2500.0,  0.0f);
        const float grBoost = runMid (2500.0,  6.0f);

        const float grLowCut   = runMid (200.0, -6.0f);
        const float grLowBoost = runMid (200.0,  6.0f);

        INFO ("MID 2500 Hz GR: -6dB=" << grCut << ", 0dB=" << grFlat << ", +6dB=" << grBoost
              << " | 200 Hz GR: -6dB=" << grLowCut << ", +6dB=" << grLowBoost);
        CHECK (grBoost < grFlat - 3.5f);
        CHECK (grFlat  < grCut  - 3.5f);
        CHECK (std::fabs (grLowBoost - grLowCut) < 1.0f);
    }

    SECTION ("HF / FLAT (0..-16 dB) attenuates 7 kHz while leaving 500 Hz flat")
    {
        auto runHf = [&] (double toneHz, float scHfDb, float& telHfGr) -> float
        {
            auto fx = createEffect (EffectType::mrOss);
            fx->prepare (sr, 256);
            fx->setParam (mrOss::ratioIndex, 1.0f);   // 4:1
            fx->setParam (mrOss::inputDbIndex, 24.0f);
            fx->setParam (mrOss::scHfDbIndex, scHfDb);
            fx->setParam (mrOss::interstageIndex, 0.0f);
            fx->reset();

            auto l = makeSine (sr, n, toneHz, 0.35f);
            auto r = l;
            runBlocks (*fx, l, r);
            telHfGr = mrOss::readTelemetry (*fx).hfReductionDb;
            return toneDb (l, sr, toneHz, 8192, 4800);
        };

        float hfTel500Flat = 0.0f, hfTel500Cut = 0.0f;
        float hfTel7kFlat  = 0.0f, hfTel7kCut  = 0.0f;

        const float out500Flat = runHf (500.0,   0.0f, hfTel500Flat);
        const float out500Cut  = runHf (500.0, -16.0f, hfTel500Cut);
        const float out7kFlat  = runHf (7000.0,  0.0f, hfTel7kFlat);
        const float out7kCut   = runHf (7000.0, -16.0f, hfTel7kCut);

        const float delta500 = out500Cut - out500Flat;
        const float delta7k  = out7kCut  - out7kFlat;

        INFO ("HF comp delta: 500 Hz=" << delta500 << " dB (tel=" << hfTel500Cut
              << "), 7 kHz=" << delta7k << " dB (tel=" << hfTel7kCut << ")");
        CHECK (hfTel500Flat == 0.0f);
        CHECK (hfTel7kFlat  == 0.0f);
        CHECK (hfTel500Cut == Approx (0.0f).margin (0.1f));
        CHECK (std::fabs (delta500) < 0.4f);
        CHECK (hfTel7kCut < -8.0f);
        CHECK (delta7k < -6.0f);
    }
}

TEST_CASE ("Mr OSS holds a steady gain on low bass notes with the detector filters on (ADR-0213)", "[dsp][oss][mrOss]")
{
    constexpr double sr = 48000.0;
    constexpr int block = 32;

    // Before ADR-0213 the detector HPF sat inside the gain loop, and the gain on a held
    // low note swung by up to 39 dB from cycle to cycle.
    const auto settledSwingDb = [] (float attackMs, float hpfHz, float inputDb, float oversample,
                                    float midGainDb, float hfDb, double freqHz, float amp)
    {
        auto fx = createEffect (EffectType::mrOss);
        fx->setParam (mrOss::inputDbIndex, inputDb);
        fx->setParam (mrOss::attackMsIndex, attackMs);
        fx->setParam (mrOss::releaseMsIndex, 145.0f);
        fx->setParam (mrOss::scHpfHzIndex, hpfHz);
        fx->setParam (mrOss::scMidFreqHzIndex, 500.0f);
        fx->setParam (mrOss::scMidGainDbIndex, midGainDb);
        fx->setParam (mrOss::scHfDbIndex, hfDb);
        fx->setParam (mrOss::oversample4xIndex, oversample);
        fx->prepare (sr, block);

        auto l = makeSine (sr, 48000, freqHz, amp);
        auto r = l;
        float lowest = 0.0f, highest = -100.0f;
        for (int pos = 0; pos + block <= static_cast<int> (l.size()); pos += block)
        {
            fx->process (l.data() + pos, r.data() + pos, block, nullptr, nullptr, 120.0);
            if (pos >= 28800)
            {
                const float gr = mrOss::readTelemetry (*fx).gainReductionDb;
                lowest  = std::min (lowest, gr);
                highest = std::max (highest, gr);
            }
        }
        return highest - lowest;
    };

    for (const float attackMs : { 0.1f, 0.9f })
        for (const float hpfHz : { 65.0f, 120.0f, 300.0f })
            for (const float oversample : { 0.0f, 1.0f })
                for (const double freqHz : { 36.7, 41.2, 55.0 })
                    for (const float amp : { 0.25f, 1.0f })
                    {
                        CAPTURE (attackMs, hpfHz, oversample, freqHz, amp);
                        CHECK (settledSwingDb (attackMs, hpfHz, 32.0f, oversample, 0.0f, 0.0f, freqHz, amp) < 1.0f);
                    }

    // All three detector filters at once, at the hardest drive.
    CHECK (settledSwingDb (0.1f, 120.0f, 44.0f, 0.0f, 6.0f, -16.0f, 41.2, 1.0f) < 1.0f);
}

TEST_CASE ("Mr OSS EXT-SC external sidechain active mode (1x/4x) and safe 0 dB GR disconnected fallback", "[dsp][oss][mrOss]")
{
    constexpr double sr = 48000.0;
    constexpr size_t n = 12288;

    const auto quietMain = makeSine (sr, n, 1000.0, 0.03f);   // ~-30.5 dBFS (below threshold)
    const auto loudKey   = makeSine (sr, n, 500.0, 0.8f);     // ~-1.9 dBFS (well above threshold)

    for (const bool use4x : { false, true })
    {
        auto fx = createEffect (EffectType::mrOss);
        fx->prepare (sr, 256);
        fx->setParam (mrOss::oversample4xIndex, use4x ? 1.0f : 0.0f);
        fx->setParam (mrOss::ratioIndex, 2.0f);   // 8:1
        fx->setParam (mrOss::inputDbIndex, 18.0f);
        fx->setParam (mrOss::attackMsIndex, 0.5f);
        fx->setParam (mrOss::interstageIndex, 0.0f);

        // 1. ext_sc = OFF: external key is ignored
        fx->setParam (mrOss::extScIndex, 0.0f);
        fx->reset();
        auto lOff = quietMain, rOff = quietMain;
        runBlocks (*fx, lOff, rOff, loudKey.data(), loudKey.data());
        const auto telOff = mrOss::readTelemetry (*fx);
        CHECK_FALSE (telOff.extScActive);
        CHECK (telOff.gainReductionDb == Approx (0.0f).margin (0.05f));

        // 2. ext_sc = ON with external key connected: main signal ducks deeply
        fx->setParam (mrOss::extScIndex, 1.0f);
        fx->reset();
        auto lOn = quietMain, rOn = quietMain;
        runBlocks (*fx, lOn, rOn, loudKey.data(), loudKey.data());
        const auto telOn = mrOss::readTelemetry (*fx);
        CHECK (telOn.extScActive);
        CHECK (telOn.oversample4x == use4x);
        CHECK (telOn.gainReductionDb < -10.0f);
        CHECK (rmsOf (lOn, 4096, n) < rmsOf (lOff, 4096, n) * 0.35f);

        // 3. ext_sc = ON with disconnected sidechain (nullptr) even at INPUT = 60 dB:
        //    MUST fail safely to exact 0.0 dB GR, unity output, zero crash, zero NaN!
        fx->setParam (mrOss::inputDbIndex, 60.0f);
        fx->setParam (mrOss::scHfDbIndex, -16.0f);
        fx->reset();
        const auto loudMain = makeSine (sr, n, 1000.0, 0.25f);
        const float loudMainRms = rmsOf (loudMain, 4096, n);
        auto lDisc = loudMain, rDisc = loudMain;
        runBlocks (*fx, lDisc, rDisc, nullptr, nullptr);
        const auto telDisc = mrOss::readTelemetry (*fx);
        const float discGainDb = 20.0f * std::log10 (std::max (rmsOf (lDisc, 4096, n), 1.0e-9f) / loudMainRms);

        INFO ("Disconnected EXT-SC 4x=" << use4x << " gr=" << telDisc.gainReductionDb
              << " hfGr=" << telDisc.hfReductionDb << " unityDelta=" << discGainDb << " dB");
        CHECK_FALSE (telDisc.extScActive);
        CHECK (telDisc.gainReductionDb == 0.0f);
        CHECK (telDisc.hfReductionDb == 0.0f);
        CHECK (fx->gainReductionDb() == 0.0f);
        CHECK (std::fabs (discGainDb) <= 0.15f);
        for (size_t i = 0; i < n; ++i)
        {
            REQUIRE (std::isfinite (lDisc[i]));
            REQUIRE (std::isfinite (rDisc[i]));
        }

        // Also check partial nullptr (sidechainL != nullptr, sidechainR == nullptr)
        fx->reset();
        auto lHalf = loudMain, rHalf = loudMain;
        runBlocks (*fx, lHalf, rHalf, loudKey.data(), nullptr);
        const auto telHalf = mrOss::readTelemetry (*fx);
        CHECK_FALSE (telHalf.extScActive);
        CHECK (telHalf.gainReductionDb == 0.0f);
    }

    SECTION ("Live EXT-SC OFF <-> ON toggling without reset is click-free with zero gain burst (disconnected and connected)")
    {
        constexpr size_t seg = 4800;   // 100 ms per segment
        const auto src = makeSine (sr, seg * 3, 200.0, 0.25f);
        const float inputSlope = maxSampleStep (src, 0, seg);
        const std::vector<float> silentSc (seg * 3, 0.0f);

        for (const bool withConnectedSilentSc : { false, true })
        {
            for (const int ratioStep : { 2, 3 })   // 8:1 and 12:1
            {
                auto fx = createEffect (EffectType::mrOss);
                fx->prepare (sr, 256);
                fx->setParam (mrOss::inputDbIndex, ratioStep == 3 ? 60.0f : 48.0f);
                fx->setParam (mrOss::ratioIndex, static_cast<float> (ratioStep));
                fx->setParam (mrOss::attackMsIndex, 2.0f);
                fx->setParam (mrOss::releaseMsIndex, 40.0f);
                fx->setParam (mrOss::scHfDbIndex, -16.0f);
                fx->setParam (mrOss::extScIndex, 0.0f);
                fx->reset();

                auto l = src, r = src;
                const float* scPtr = withConnectedSilentSc ? silentSc.data() : nullptr;

                // Segment 0: active internal compression at high INPUT drive
                for (size_t off = 0; off < seg; off += 256)
                {
                    const int chunk = static_cast<int> (std::min<size_t> (256, seg - off));
                    fx->process (l.data() + off, r.data() + off, chunk,
                                 scPtr != nullptr ? scPtr + off : nullptr,
                                 scPtr != nullptr ? scPtr + off : nullptr, 120.0);
                }
                CHECK (mrOss::readTelemetry (*fx).gainReductionDb < -20.0f);

                // Segment 1: toggle ext_sc ON live (NO reset!)
                fx->setParam (mrOss::extScIndex, 1.0f);
                for (size_t off = 0; off < seg; off += 256)
                {
                    const int chunk = static_cast<int> (std::min<size_t> (256, seg - off));
                    fx->process (l.data() + seg + off, r.data() + seg + off, chunk,
                                 scPtr != nullptr ? scPtr + seg + off : nullptr,
                                 scPtr != nullptr ? scPtr + seg + off : nullptr, 120.0);
                }
                const auto telMid = mrOss::readTelemetry (*fx);
                CHECK (telMid.extScActive == withConnectedSilentSc);
                if (! withConnectedSilentSc)
                {
                    CHECK (telMid.gainReductionDb == 0.0f);
                    CHECK (telMid.hfReductionDb == 0.0f);
                }

                // Segment 2: toggle ext_sc OFF live (NO reset!) -> must NOT produce a +38 dB gain burst
                fx->setParam (mrOss::extScIndex, 0.0f);
                for (size_t off = 0; off < seg; off += 256)
                {
                    const int chunk = static_cast<int> (std::min<size_t> (256, seg - off));
                    fx->process (l.data() + seg * 2 + off, r.data() + seg * 2 + off, chunk,
                                 scPtr != nullptr ? scPtr + seg * 2 + off : nullptr,
                                 scPtr != nullptr ? scPtr + seg * 2 + off : nullptr, 120.0);
                }

                float maxTransitionPeak = 0.0f;
                for (size_t i = 0; i < l.size(); ++i)
                {
                    REQUIRE (std::isfinite (l[i]));
                    if (i >= seg)
                        maxTransitionPeak = std::max (maxTransitionPeak, std::fabs (l[i]));
                }

                const float sw1Jump = maxSampleStep (l, seg - 4, seg + 128);
                const float sw2Jump = maxSampleStep (l, seg * 2 - 4, seg * 2 + 128);
                INFO ("connectedSilentSc=" << withConnectedSilentSc << " ratioStep=" << ratioStep
                      << " maxTransitionPeak=" << maxTransitionPeak << " sw1Jump=" << sw1Jump
                      << " sw2Jump=" << sw2Jump << " inputSlope=" << inputSlope);
                CHECK (maxTransitionPeak < 0.85f);
                CHECK (sw1Jump <= inputSlope * 2.5f);
                CHECK (sw2Jump <= inputSlope * 2.5f);
            }
        }
    }

    SECTION ("Continuous parameter sweeps (input_db, output_db, mix_pct, sc_hf_db) are zipper-free")
    {
        auto verifySweep = [&] (int paramIdx, float startVal, float endVal, double freqHz)
        {
            auto fx = createEffect (EffectType::mrOss);
            fx->prepare (sr, 64);
            fx->setParam (mrOss::inputDbIndex, 24.0f);
            fx->setParam (mrOss::ratioIndex, 1.0f);
            fx->setParam (paramIdx, startVal);
            fx->reset();

            constexpr size_t total = 9600;   // 200 ms
            constexpr size_t step  = 64;
            const auto src = makeSine (sr, total, freqHz, 0.25f);
            auto l = src, r = src;

            // Warm up 1280 samples before sweeping
            for (size_t pos = 0; pos < total; pos += step)
            {
                if (pos >= 1280)
                {
                    const float frac = static_cast<float> (pos - 1280) / static_cast<float> (total - 1280);
                    fx->setParam (paramIdx, startVal + (endVal - startVal) * frac);
                }
                const int chunk = static_cast<int> (std::min (step, total - pos));
                fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
            }

            const float baseSlope = maxSampleStep (src, 1280, total);
            const float sweepJump = maxSampleStep (l, 1280, total);
            // Output sweep reaches +12 dB (4x gain), so scale expected slope accordingly
            const float slopeLimit = (paramIdx == mrOss::outputDbIndex) ? (baseSlope * 5.0f) : (baseSlope * 3.0f);
            INFO ("paramIdx=" << paramIdx << " sweepJump=" << sweepJump << " slopeLimit=" << slopeLimit);
            CHECK (sweepJump <= slopeLimit);
            for (float v : l)
                REQUIRE (std::isfinite (v));
        };

        verifySweep (mrOss::inputDbIndex,  0.0f,  60.0f,  200.0);
        verifySweep (mrOss::outputDbIndex, -12.0f, 12.0f, 200.0);
        verifySweep (mrOss::mixPctIndex,   0.0f,   1.0f,  200.0);
        verifySweep (mrOss::scHfDbIndex,   0.0f, -16.0f, 7000.0);
    }
}

TEST_CASE ("Mr OSS switchable INTERSTAGE transformer adds iron harmonics, low-mid body and click-free crossfade", "[dsp][oss][mrOss]")
{
    constexpr double sr = 48000.0;
    constexpr size_t n = 16384;

    SECTION ("INTERSTAGE IN produces measurably higher THD than OUT even at light GR")
    {
        auto measureMode = [&] (float interstageVal, double freqHz, float& ampDb) -> float
        {
            auto fx = createEffect (EffectType::mrOss);
            fx->prepare (sr, 256);
            fx->setParam (mrOss::inputDbIndex, 18.0f);   // light/nominal drive
            fx->setParam (mrOss::ratioIndex, 0.0f);      // 2:1 gentle
            fx->setParam (mrOss::interstageIndex, interstageVal);
            fx->reset();

            auto l = makeSine (sr, n, freqHz, 0.16f);    // near threshold (light GR)
            auto r = l;
            runBlocks (*fx, l, r);
            CHECK (mrOss::readTelemetry (*fx).interstageIn == (interstageVal >= 0.5f));
            ampDb = toneDb (l, sr, freqHz, 8192, 4800);
            return measureThdRatio (l, sr, freqHz, 8192, 4800);
        };

        float ampOut1k = 0.0f, ampIn1k = 0.0f;
        const float thdOut = measureMode (0.0f, 1000.0, ampOut1k);
        const float thdIn  = measureMode (1.0f, 1000.0, ampIn1k);

        float ampOut95 = 0.0f, ampIn95 = 0.0f;
        (void) measureMode (0.0f, 95.0, ampOut95);
        (void) measureMode (1.0f, 95.0, ampIn95);

        const float thdOutPct = thdOut * 100.0f;
        const float thdInPct  = thdIn  * 100.0f;
        const float lowMidLiftDb = (ampIn95 - ampIn1k) - (ampOut95 - ampOut1k);

        INFO ("INTERSTAGE THD: OUT=" << thdOutPct << "%, IN=" << thdInPct
              << "%, 95 Hz relative lift=" << lowMidLiftDb << " dB");
        CHECK (thdIn > thdOut * 3.0f);
        CHECK (lowMidLiftDb > 0.2f);
    }

    SECTION ("Live INTERSTAGE OUT <-> IN toggling crossfades smoothly with zero clicks")
    {
        auto fx = createEffect (EffectType::mrOss);
        fx->prepare (sr, 256);
        fx->setParam (mrOss::inputDbIndex, 28.0f);
        fx->setParam (mrOss::interstageIndex, 1.0f);
        fx->reset();

        constexpr size_t seg = 2400;   // 50 ms
        const auto src = makeSine (sr, seg * 3, 120.0, 0.4f);
        auto l = src, r = src;

        fx->process (l.data(), r.data(), static_cast<int> (seg), nullptr, nullptr, 120.0);
        fx->setParam (mrOss::interstageIndex, 0.0f);
        fx->process (l.data() + seg, r.data() + seg, static_cast<int> (seg), nullptr, nullptr, 120.0);
        fx->setParam (mrOss::interstageIndex, 1.0f);
        fx->process (l.data() + seg * 2, r.data() + seg * 2, static_cast<int> (seg), nullptr, nullptr, 120.0);

        const float steadyStep = maxSampleStep (l, 1000, seg - 100);
        const float sw1Step    = maxSampleStep (l, seg - 4, seg + 64);
        const float sw2Step    = maxSampleStep (l, seg * 2 - 4, seg * 2 + 64);
        CHECK (sw1Step <= steadyStep * 2.2f);
        CHECK (sw2Step <= steadyStep * 2.2f);
    }
}

TEST_CASE ("Mr OSS 4x OS PDC alignment, MIX phase coherence, aliasing suppression and live switch", "[dsp][oss][mrOss]")
{
    constexpr double sr = 48000.0;

    SECTION ("Mix = 0% is exact dry identity at 1x (0 smp) and exact 16-sample delayed dry at 4x")
    {
        constexpr size_t n = 2048;
        const auto dry = makeSine (sr, n, 700.0, 0.45f);

        for (const bool use4x : { false, true })
        {
            auto fx = createEffect (EffectType::mrOss);
            fx->prepare (sr, 256);
            fx->setParam (mrOss::oversample4xIndex, use4x ? 1.0f : 0.0f);
            fx->setParam (mrOss::inputDbIndex, 48.0f);
            fx->setParam (mrOss::outputDbIndex, 12.0f);
            fx->setParam (mrOss::ratioIndex, 3.0f);
            fx->setParam (mrOss::mixPctIndex, 0.0f);
            fx->reset();

            const int lat = fx->latencySamples();
            CHECK (lat == (use4x ? 16 : 0));

            auto l = dry, r = dry;
            runBlocks (*fx, l, r);

            float maxDiff = 0.0f;
            for (size_t i = static_cast<size_t> (lat); i < n; ++i)
                maxDiff = std::max (maxDiff, std::fabs (l[i] - dry[i - static_cast<size_t> (lat)]));
            CHECK (maxDiff == 0.0f);
        }
    }

    SECTION ("Mix = 50% below threshold is phase-coherent (zero comb filtering) at both 1x and 4x")
    {
        constexpr size_t n = 8192;
        for (const double freq : { 1000.0, 5000.0 })
        {
            const auto dry = makeSine (sr, n, freq, 0.05f);   // -26 dBFS, below threshold -> unity wet
            const float dryRms = rmsOf (dry, 2048, n);

            for (const bool use4x : { false, true })
            {
                auto fx = createEffect (EffectType::mrOss);
                fx->prepare (sr, 256);
                fx->setParam (mrOss::oversample4xIndex, use4x ? 1.0f : 0.0f);
                fx->setParam (mrOss::inputDbIndex, 18.0f);
                fx->setParam (mrOss::outputDbIndex, 0.0f);
                fx->setParam (mrOss::interstageIndex, 0.0f);
                fx->setParam (mrOss::mixPctIndex, 0.5f);
                fx->reset();

                auto l = dry, r = dry;
                runBlocks (*fx, l, r);
                const float outRms = rmsOf (l, 2048, n);
                const float diffDb = 20.0f * std::log10 (std::max (outRms, 1.0e-9f) / dryRms);
                INFO ("freq=" << freq << " 4x=" << use4x << " mix50 diffDb=" << diffDb);
                CHECK (std::fabs (diffDb) <= 0.25f);
            }
        }
    }

    SECTION ("4x oversampling suppresses 18 kHz fold-back aliasing of a 10 kHz tone by > 30 dB vs 1x")
    {
        auto run10kAlias = [&] (bool use4x) -> float
        {
            auto fx = createEffect (EffectType::mrOss);
            fx->prepare (sr, 256);
            fx->setParam (mrOss::oversample4xIndex, use4x ? 1.0f : 0.0f);
            fx->setParam (mrOss::inputDbIndex, 42.0f);
            fx->setParam (mrOss::ratioIndex, 1.0f);
            fx->setParam (mrOss::interstageIndex, 1.0f);
            fx->reset();

            auto l = makeSine (sr, 12288, 10000.0, 0.45f);
            auto r = l;
            runBlocks (*fx, l, r);
            // 3rd harmonic of 10 kHz = 30 kHz -> folds back to 18 kHz at 48 kHz
            return toneDb (l, sr, 18000.0, 4096, 4800) - toneDb (l, sr, 10000.0, 4096, 4800);
        };

        const float alias1x = run10kAlias (false);
        const float alias4x = run10kAlias (true);
        const float suppressionDb = alias1x - alias4x;
        INFO ("18 kHz fold-back alias: 1x=" << alias1x << " dB, 4x=" << alias4x
              << " dB, suppression=" << suppressionDb << " dB");
        CHECK (suppressionDb > 30.0f);
    }

    SECTION ("Live 1x <-> 4x oversampling toggle is de-clicked and strictly finite")
    {
        auto fx = createEffect (EffectType::mrOss);
        fx->prepare (sr, 256);
        fx->setParam (mrOss::inputDbIndex, 24.0f);
        fx->reset();

        constexpr size_t seg = 4096;
        auto l = makeSine (sr, seg * 3, 200.0, 0.35f);
        auto r = l;

        fx->process (l.data(), r.data(), static_cast<int> (seg), nullptr, nullptr, 120.0);
        fx->setParam (mrOss::oversample4xIndex, 1.0f);
        fx->process (l.data() + seg, r.data() + seg, static_cast<int> (seg), nullptr, nullptr, 120.0);
        fx->setParam (mrOss::oversample4xIndex, 0.0f);
        fx->process (l.data() + seg * 2, r.data() + seg * 2, static_cast<int> (seg), nullptr, nullptr, 120.0);

        const float steadyJump = maxSampleStep (l, 1000, seg - 100);
        const float sw1Jump    = maxSampleStep (l, seg - 4, seg + 64);
        const float sw2Jump    = maxSampleStep (l, seg * 2 - 4, seg * 2 + 64);
        CHECK (sw1Jump < steadyJump * 3.0f);
        CHECK (sw2Jump < steadyJump * 3.0f);
        for (float v : l)
            CHECK (std::isfinite (v));
    }
}

TEST_CASE ("Mr OSS click-free POWER bypass, OUTPUT gain, DC offset < -90 dBFS and NaN/Inf/denormal stability", "[dsp][oss][mrOss]")
{
    constexpr double sr = 48000.0;

    SECTION ("POWER bypass crossfades smoothly, settles to bit-exact aligned dry and zeroes telemetry")
    {
        for (const bool use4x : { false, true })
        {
            auto fx = createEffect (EffectType::mrOss);
            fx->prepare (sr, 256);
            fx->setParam (mrOss::oversample4xIndex, use4x ? 1.0f : 0.0f);
            fx->setParam (mrOss::inputDbIndex, 36.0f);
            fx->setParam (mrOss::ratioIndex, 3.0f);
            fx->setParam (mrOss::scHfDbIndex, -12.0f);
            fx->setParam (mrOss::powerIndex, 1.0f);
            fx->reset();

            constexpr size_t seg = 4800;   // 100 ms
            const auto dry = makeSine (sr, seg * 4, 120.0, 0.5f);
            auto l = dry, r = dry;

            // Segment 0: active limiting
            fx->process (l.data(), r.data(), static_cast<int> (seg), nullptr, nullptr, 120.0);
            CHECK (mrOss::readTelemetry (*fx).gainReductionDb < -12.0f);

            // Segment 1: ramp POWER off smoothly
            fx->setParam (mrOss::powerIndex, 0.0f);
            fx->process (l.data() + seg, r.data() + seg, static_cast<int> (seg), nullptr, nullptr, 120.0);

            const float steadyDryStep = maxSampleStep (dry, 1000, 2000);
            const float bypassStep    = maxSampleStep (l, seg - 4, seg + 64);
            CHECK (bypassStep <= steadyDryStep * 2.2f);

            // Segment 2: fully bypassed -> bit-exact aligned dry and exact 0 dB telemetry
            fx->process (l.data() + seg * 2, r.data() + seg * 2, static_cast<int> (seg), nullptr, nullptr, 120.0);
            const int lat = fx->latencySamples();
            float maxDiff = 0.0f;
            for (size_t i = seg + 1024; i < seg * 3; ++i)
                maxDiff = std::max (maxDiff, std::fabs (l[i] - dry[i - static_cast<size_t> (lat)]));
            CHECK (maxDiff == 0.0f);

            const auto telByp = mrOss::readTelemetry (*fx);
            CHECK (telByp.gainReductionDb == 0.0f);
            CHECK (telByp.hfReductionDb == 0.0f);
            CHECK (fx->gainReductionDb() == 0.0f);

            // Segment 3: re-enable POWER smoothly
            fx->setParam (mrOss::powerIndex, 1.0f);
            fx->process (l.data() + seg * 3, r.data() + seg * 3, static_cast<int> (seg), nullptr, nullptr, 120.0);
            const float reEnableStep = maxSampleStep (l, seg * 3 - 4, seg * 3 + 64);
            CHECK (reEnableStep <= steadyDryStep * 2.2f);
            CHECK (mrOss::readTelemetry (*fx).gainReductionDb < -12.0f);
        }
    }

    SECTION ("OUTPUT gain scales accurately across -12 dB and +12 dB")
    {
        auto measureOutGain = [&] (float outDb) -> float
        {
            auto fx = createEffect (EffectType::mrOss);
            fx->prepare (sr, 256);
            fx->setParam (mrOss::inputDbIndex, 18.0f);
            fx->setParam (mrOss::outputDbIndex, outDb);
            fx->setParam (mrOss::interstageIndex, 0.0f);
            fx->reset();

            auto l = makeSine (sr, 12288, 1000.0, 0.04f);
            auto r = l;
            runBlocks (*fx, l, r);
            return toneDb (l, sr, 1000.0, 4096, 4800);
        };

        const float base = measureOutGain (0.0f);
        const float minus12 = measureOutGain (-12.0f);
        const float plus12  = measureOutGain (12.0f);
        CHECK (minus12 - base == Approx (-12.0f).margin (0.15f));
        CHECK (plus12  - base == Approx (12.0f).margin (0.15f));
    }

    SECTION ("Heavy asymmetric drive + INTERSTAGE IN keeps DC offset < -90 dBFS")
    {
        constexpr size_t n = 48000;   // 1.0 s
        auto fx = createEffect (EffectType::mrOss);
        fx->prepare (sr, 256);
        fx->setParam (mrOss::inputDbIndex, 54.0f);
        fx->setParam (mrOss::ratioIndex, 2.0f);
        fx->setParam (mrOss::interstageIndex, 1.0f);
        fx->reset();

        auto l = makeSine (sr, n, 400.0, 0.45f);
        auto r = l;
        runBlocks (*fx, l, r);

        // Exact integer number of 400 Hz cycles (120 samples/cycle; 19200 = 160 cycles)
        const float dc = std::fabs (meanOf (l, 24000, 19200));
        const float dcDbfs = 20.0f * std::log10 (std::max (dc, 1.0e-12f));
        INFO ("Steady-state DC offset=" << dcDbfs << " dBFS");
        CHECK (dcDbfs < -90.0f);
    }

    SECTION ("Silent input produces exact 0.0f output")
    {
        auto fx = createEffect (EffectType::mrOss);
        fx->prepare (sr, 256);
        fx->setParam (mrOss::inputDbIndex, 60.0f);
        fx->setParam (mrOss::interstageIndex, 1.0f);
        fx->setParam (mrOss::scHfDbIndex, -16.0f);
        fx->reset();

        std::vector<float> l (4096, 0.0f), r (4096, 0.0f);
        runBlocks (*fx, l, r);
        float maxAbs = 0.0f;
        for (size_t i = 0; i < l.size(); ++i)
            maxAbs = std::max (maxAbs, std::max (std::fabs (l[i]), std::fabs (r[i])));
        CHECK (maxAbs == 0.0f);
    }

    SECTION ("NaN, Inf and denormal inputs stay strictly finite across 44.1, 48 and 96 kHz at 1x and 4x")
    {
        for (const double testSr : { 44100.0, 48000.0, 96000.0 })
        {
            for (const bool use4x : { false, true })
            {
                auto fx = createEffect (EffectType::mrOss);
                fx->prepare (testSr, 256);
                fx->setParam (mrOss::oversample4xIndex, use4x ? 1.0f : 0.0f);
                fx->setParam (mrOss::inputDbIndex, 48.0f);
                fx->setParam (mrOss::ratioIndex, 3.0f);
                fx->setParam (mrOss::scHpfHzIndex, 200.0f);
                fx->setParam (mrOss::scMidFreqHzIndex, 3000.0f);
                fx->setParam (mrOss::scMidGainDbIndex, 6.0f);
                fx->setParam (mrOss::scHfDbIndex, -12.0f);
                fx->setParam (mrOss::extScIndex, 1.0f);
                fx->setParam (mrOss::interstageIndex, 1.0f);
                fx->reset();

                std::vector<float> l (1024, 0.25f), r (1024, -0.25f);
                std::vector<float> scL (1024, 0.35f), scR (1024, 0.35f);
                l[10]   = std::numeric_limits<float>::quiet_NaN();
                r[20]   = std::numeric_limits<float>::infinity();
                l[30]   = -std::numeric_limits<float>::infinity();
                r[40]   = 1.0e-35f;   // subnormal
                scL[15] = std::numeric_limits<float>::quiet_NaN();
                scR[25] = std::numeric_limits<float>::infinity();

                runBlocks (*fx, l, r, scL.data(), scR.data());
                for (size_t i = 0; i < l.size(); ++i)
                {
                    REQUIRE (std::isfinite (l[i]));
                    REQUIRE (std::isfinite (r[i]));
                    REQUIRE (std::fabs (l[i]) <= 16.0f);
                    REQUIRE (std::fabs (r[i]) <= 16.0f);
                }
            }
        }
    }
}

TEST_CASE ("Mr OSS lock-free concurrent parameter mutation and telemetry reads stay finite", "[dsp][oss][mrOss][threads]")
{
    auto fx = createEffect (EffectType::mrOss);
    fx->prepare (48000.0, 256);

    std::atomic<bool> stop { false };
    std::atomic<bool> badSample { false };
    std::atomic<bool> badTelemetry { false };

    std::thread audioThread ([&]
    {
        std::vector<float> l (256), r (256), scL (256), scR (256);
        double phase = 0.0;
        while (! stop.load (std::memory_order_relaxed))
        {
            for (size_t i = 0; i < 256; ++i)
            {
                l[i]   = 0.4f * static_cast<float> (std::sin (phase));
                r[i]   = 0.3f * static_cast<float> (std::cos (phase * 1.1));
                scL[i] = 0.5f * static_cast<float> (std::sin (phase * 0.5));
                scR[i] = scL[i];
                phase += kTwoPi * 440.0 / 48000.0;
                if (phase >= kTwoPi) phase -= kTwoPi;
            }
            fx->process (l.data(), r.data(), 256, scL.data(), scR.data(), 120.0);
            for (size_t i = 0; i < 256; ++i)
                if (! std::isfinite (l[i]) || ! std::isfinite (r[i])
                    || std::fabs (l[i]) > 16.0f || std::fabs (r[i]) > 16.0f)
                    badSample.store (true, std::memory_order_relaxed);
        }
    });

    const auto& specs = paramSpecs (EffectType::mrOss);
    for (int iter = 0; iter < 600; ++iter)
    {
        for (size_t p = 0; p < specs.size(); ++p)
        {
            const float frac = static_cast<float> ((iter * 17 + static_cast<int> (p) * 31) % 100) / 99.0f;
            const float val = specs[p].min + frac * (specs[p].max - specs[p].min);
            fx->setParam (static_cast<int> (p), val);
        }
        const auto tel = mrOss::readTelemetry (*fx);
        const int lat = fx->latencySamples();
        const float gr = fx->gainReductionDb();
        if (! std::isfinite (tel.gainReductionDb) || ! std::isfinite (tel.hfReductionDb)
            || ! std::isfinite (gr)
            || tel.gainReductionDb > 0.0f || tel.gainReductionDb < -40.0f
            || tel.hfReductionDb > 0.0f || tel.hfReductionDb < -16.0f
            || (lat != 0 && lat != 16))
            badTelemetry.store (true, std::memory_order_relaxed);
    }

    stop.store (true, std::memory_order_relaxed);
    audioThread.join();

    CHECK_FALSE (badSample.load());
    CHECK_FALSE (badTelemetry.load());
}
