#include <ms/dsp/MrCompero.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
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

TEST_CASE ("Mr Compero registry, 23-param contract, aliases and latency reporting", "[dsp][compero][mrCompero]")
{
    CHECK (allEffectTypes.size() == 45);
    CHECK (std::string (toString (EffectType::mrCompero)) == "mrCompero");
    CHECK (std::string (displayName (EffectType::mrCompero)) == "Mr Compero");
    CHECK (effectTypeFromString ("mrCompero") == EffectType::mrCompero);
    CHECK (effectTypeFromString ("mr_compero") == EffectType::mrCompero);
    CHECK (effectTypeFromString ("native:mr_compero") == EffectType::mrCompero);
    CHECK (supportsSidechain (EffectType::mrCompero));

    const auto& specs = paramSpecs (EffectType::mrCompero);
    REQUIRE (specs.size() == static_cast<size_t> (mrCompero::paramCount));
    CHECK (std::string (specs[mrCompero::s1ThresholdIndex].id) == "s1_threshold");
    CHECK (std::string (specs[mrCompero::s1RatioIndex].id) == "s1_ratio");
    CHECK (std::string (specs[mrCompero::s1AttackIndex].id) == "s1_attack");
    CHECK (std::string (specs[mrCompero::s1ReleaseIndex].id) == "s1_release");
    CHECK (std::string (specs[mrCompero::s1HpfIndex].id) == "s1_hpf");
    CHECK (std::string (specs[mrCompero::s1MakeupIndex].id) == "s1_makeup");
    CHECK (std::string (specs[mrCompero::s1VcaIndex].id) == "s1_vca");
    CHECK (std::string (specs[mrCompero::s1FetIndex].id) == "s1_fet");
    CHECK (std::string (specs[mrCompero::s1OptoIndex].id) == "s1_opto");
    CHECK (std::string (specs[mrCompero::s2ThresholdIndex].id) == "s2_threshold");
    CHECK (std::string (specs[mrCompero::s2RatioIndex].id) == "s2_ratio");
    CHECK (std::string (specs[mrCompero::s2AttackIndex].id) == "s2_attack");
    CHECK (std::string (specs[mrCompero::s2ReleaseIndex].id) == "s2_release");
    CHECK (std::string (specs[mrCompero::s2HpfIndex].id) == "s2_hpf");
    CHECK (std::string (specs[mrCompero::s2MakeupIndex].id) == "s2_makeup");
    CHECK (std::string (specs[mrCompero::s2VcaIndex].id) == "s2_vca");
    CHECK (std::string (specs[mrCompero::s2FetIndex].id) == "s2_fet");
    CHECK (std::string (specs[mrCompero::s2OptoIndex].id) == "s2_opto");
    CHECK (std::string (specs[mrCompero::s2ExtIndex].id) == "s2_ext");
    CHECK (std::string (specs[mrCompero::inputGainIndex].id) == "input_gain");
    CHECK (std::string (specs[mrCompero::mixIndex].id) == "mix");
    CHECK (std::string (specs[mrCompero::oversample4xIndex].id) == "oversample_4x");
    CHECK (std::string (specs[mrCompero::powerIndex].id) == "power");

    for (const auto& s : specs)
    {
        CHECK (s.min < s.max);
        CHECK (s.defaultValue >= s.min);
        CHECK (s.defaultValue <= s.max);
    }

    auto fx = createEffect (EffectType::mrCompero);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 256);
    CHECK (fx->latencySamples() == 0);
    fx->setParam (mrCompero::oversample4xIndex, 1.0f);
    CHECK (fx->latencySamples() == 16);
    fx->setParam (mrCompero::oversample4xIndex, 0.0f);
    CHECK (fx->latencySamples() == 0);

    // Non-MrCompero effect returns default zero telemetry safely
    auto other = createEffect (EffectType::mrGlue);
    REQUIRE (other != nullptr);
    const auto otherTel = mrCompero::readTelemetry (*other);
    CHECK (otherTel.stage1GrDb == 0.0f);
    CHECK (otherTel.stage2GrDb == 0.0f);
    CHECK (otherTel.totalGrDb == 0.0f);
    CHECK_FALSE (otherTel.extScActive);
    CHECK_FALSE (otherTel.oversample4x);
}

TEST_CASE ("Mr Compero 1:1 ratio color mode maintains 1/N unity gain within +-0.2 dB and zero GR", "[dsp][compero][mrCompero]")
{
    constexpr double sr = 48000.0;
    constexpr size_t n = 12288;
    const auto src = makeSine (sr, n, 1000.0, 0.25f);   // -12 dBFS
    const float srcRms = rmsOf (src, 4096, n);

    float h2Vca = 0.0f, h2Fet = 0.0f, h2Opto = 0.0f;

    // Test all 8 combinations of VCA / FET / OPTO on Stage 1 (0, 1, 2, or 3 active)
    for (int mask = 0; mask < 8; ++mask)
    {
        auto fx = createEffect (EffectType::mrCompero);
        fx->prepare (sr, 256);
        fx->setParam (mrCompero::s1ThresholdIndex, -20.0f);   // well below input level
        fx->setParam (mrCompero::s1RatioIndex, 1.0f);         // 1:1 color mode -> zero GR
        fx->setParam (mrCompero::s1VcaIndex,  (mask & 1) ? 1.0f : 0.0f);
        fx->setParam (mrCompero::s1FetIndex,  (mask & 2) ? 1.0f : 0.0f);
        fx->setParam (mrCompero::s1OptoIndex, (mask & 4) ? 1.0f : 0.0f);

        // Stage 2 also at 1:1 with matching mask
        fx->setParam (mrCompero::s2ThresholdIndex, -20.0f);
        fx->setParam (mrCompero::s2RatioIndex, 1.0f);
        fx->setParam (mrCompero::s2VcaIndex,  (mask & 1) ? 1.0f : 0.0f);
        fx->setParam (mrCompero::s2FetIndex,  (mask & 2) ? 1.0f : 0.0f);
        fx->setParam (mrCompero::s2OptoIndex, (mask & 4) ? 1.0f : 0.0f);
        fx->reset();

        auto l = src, r = src;
        runBlocks (*fx, l, r);

        const float outRms = rmsOf (l, 4096, n);
        const float gainDb = 20.0f * std::log10 (std::max (outRms, 1.0e-9f) / srcRms);
        INFO ("Circuit mask=" << mask << " gainDb=" << gainDb);
        CHECK (std::fabs (gainDb) <= 0.2f);

        const auto tel = mrCompero::readTelemetry (*fx);
        CHECK (tel.stage1GrDb == 0.0f);
        CHECK (tel.stage2GrDb == 0.0f);
        CHECK (tel.totalGrDb == 0.0f);
        CHECK (fx->gainReductionDb() == 0.0f);

        if (mask == 1) h2Vca  = toneAmp (l, sr, 2000.0, 4096, 4800);
        if (mask == 2) h2Fet  = toneAmp (l, sr, 2000.0, 4096, 4800);
        if (mask == 4) h2Opto = toneAmp (l, sr, 2000.0, 4096, 4800);
    }

    // Circuit harmonic color is active even at 1:1 (FET & OPTO generate warm even harmonics; VCA is ultra-clean)
    CHECK (h2Vca < 1.0e-4f);
    CHECK (h2Fet > 1.0e-3f);
    CHECK (h2Opto > 1.0e-3f);
}

TEST_CASE ("Mr Compero three circuits exhibit distinct attack, release memory and harmonic signatures", "[dsp][compero][mrCompero]")
{
    constexpr double sr = 48000.0;

    SECTION ("Attack speed ordering: FET grabs faster than VCA, which grabs faster than OPTO")
    {
        auto measureTransientGr = [&] (int vca, int fet, int opto) -> float
        {
            auto fx = createEffect (EffectType::mrCompero);
            fx->prepare (sr, 256);
            fx->setParam (mrCompero::s1ThresholdIndex, -10.0f);   // -28 dBFS
            fx->setParam (mrCompero::s1RatioIndex, 8.0f);
            fx->setParam (mrCompero::s1AttackIndex, 10.0f);
            fx->setParam (mrCompero::s1ReleaseIndex, 0.25f);
            fx->setParam (mrCompero::s1VcaIndex, static_cast<float> (vca));
            fx->setParam (mrCompero::s1FetIndex, static_cast<float> (fet));
            fx->setParam (mrCompero::s1OptoIndex, static_cast<float> (opto));
            // Bypass stage 2
            fx->setParam (mrCompero::s2VcaIndex, 0.0f);
            fx->setParam (mrCompero::s2FetIndex, 0.0f);
            fx->setParam (mrCompero::s2OptoIndex, 0.0f);
            fx->reset();

            // 2.5 ms sudden burst (120 samples at 48 kHz)
            std::vector<float> l (120, 0.8f), r (120, 0.8f);
            fx->process (l.data(), r.data(), 120, nullptr, nullptr, 120.0);
            return mrCompero::readTelemetry (*fx).stage1GrDb;
        };

        const float grFet  = measureTransientGr (0, 1, 0);
        const float grVca  = measureTransientGr (1, 0, 0);
        const float grOpto = measureTransientGr (0, 0, 1);
        INFO ("2.5 ms burst GR: FET=" << grFet << " VCA=" << grVca << " OPTO=" << grOpto);
        CHECK (grFet < grVca - 1.5f);
        CHECK (grVca < grOpto - 1.5f);
    }

    SECTION ("OPTO dual-stage memory release recovers faster after short burst than sustained hold")
    {
        auto runOptoBurst = [&] (int burstSamples) -> float
        {
            auto fx = createEffect (EffectType::mrCompero);
            fx->prepare (sr, 256);
            fx->setParam (mrCompero::s1ThresholdIndex, -14.0f);
            fx->setParam (mrCompero::s1RatioIndex, 8.0f);
            fx->setParam (mrCompero::s1AttackIndex, 1.0f);
            fx->setParam (mrCompero::s1ReleaseIndex, 0.30f);
            fx->setParam (mrCompero::s1VcaIndex, 0.0f);
            fx->setParam (mrCompero::s1FetIndex, 0.0f);
            fx->setParam (mrCompero::s1OptoIndex, 1.0f);
            fx->setParam (mrCompero::s2VcaIndex, 0.0f);
            fx->setParam (mrCompero::s2FetIndex, 0.0f);
            fx->setParam (mrCompero::s2OptoIndex, 0.0f);
            fx->reset();

            const int tailSamples = 9600;   // 200 ms silence after burst
            std::vector<float> l (static_cast<size_t> (burstSamples + tailSamples), 0.0f);
            std::vector<float> r (static_cast<size_t> (burstSamples + tailSamples), 0.0f);
            for (int i = 0; i < burstSamples; ++i)
                l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.8f;
            runBlocks (*fx, l, r);
            return mrCompero::readTelemetry (*fx).stage1GrDb;
        };

        const float afterShort = runOptoBurst (1440);    // 30 ms burst
        const float afterLong  = runOptoBurst (24000);   // 500 ms sustained hold
        INFO ("OPTO after 200 ms tail: short=" << afterShort << " dB, long=" << afterLong << " dB");
        CHECK (afterShort > afterLong + 1.5f);
    }
}

TEST_CASE ("Mr Compero global gain-compensated INPUT drive preserves unity at 1:1 while adding warmth", "[dsp][compero][mrCompero]")
{
    constexpr double sr = 48000.0;
    constexpr size_t n = 12288;
    const auto src = makeSine (sr, n, 1000.0, 0.125f);   // -18 dBFS nominal studio level
    const float srcRms = rmsOf (src, 4096, n);

    float thdLow = 0.0f, thdHigh = 0.0f;

    for (const float driveDb : { -15.0f, -6.0f, 0.0f, 6.0f, 12.0f, 15.0f })
    {
        auto fx = createEffect (EffectType::mrCompero);
        fx->prepare (sr, 256);
        fx->setParam (mrCompero::s1RatioIndex, 1.0f);
        fx->setParam (mrCompero::s2RatioIndex, 1.0f);
        fx->setParam (mrCompero::inputGainIndex, driveDb);
        fx->reset();

        auto l = src, r = src;
        runBlocks (*fx, l, r);

        const float outRms = rmsOf (l, 4096, n);
        const float gainDb = 20.0f * std::log10 (std::max (outRms, 1.0e-9f) / srcRms);
        INFO ("input_gain=" << driveDb << " dB -> net gainDb=" << gainDb);
        CHECK (std::fabs (gainDb) <= 0.2f);

        const float h1 = toneAmp (l, sr, 1000.0, 4096, 4800);
        const float h2 = toneAmp (l, sr, 2000.0, 4096, 4800);
        const float h3 = toneAmp (l, sr, 3000.0, 4096, 4800);
        const float thd = (h2 + h3) / std::max (h1, 1.0e-9f);
        if (driveDb == -15.0f) thdLow  = thd;
        if (driveDb == 15.0f)  thdHigh = thd;
    }

    CHECK (thdHigh > thdLow * 5.0f);

    // At 4:1 ratio, positive INPUT drive triggers deeper compression than negative INPUT drive
    auto measureGr = [&] (float driveDb) -> float
    {
        auto fx = createEffect (EffectType::mrCompero);
        fx->prepare (sr, 256);
        fx->setParam (mrCompero::s1ThresholdIndex, 0.0f);
        fx->setParam (mrCompero::s1RatioIndex, 4.0f);
        fx->setParam (mrCompero::s1AttackIndex, 1.0f);
        fx->setParam (mrCompero::inputGainIndex, driveDb);
        fx->reset();
        auto l = src, r = src;
        runBlocks (*fx, l, r);
        return mrCompero::readTelemetry (*fx).stage1GrDb;
    };
    CHECK (measureGr (12.0f) < measureGr (-12.0f) - 4.0f);
}

TEST_CASE ("Mr Compero Stage 1 internal isolation, Stage 2 EXT sidechain and graceful fallback", "[dsp][compero][mrCompero]")
{
    constexpr double sr = 48000.0;
    constexpr size_t n = 12288;

    const auto quietMain = makeSine (sr, n, 1000.0, 0.03f);   // ~-30.5 dBFS (well below -18 dBFS thresh)
    const auto loudKey   = makeSine (sr, n, 500.0, 0.8f);     // ~-1.9 dBFS (well above -18 dBFS thresh)

    for (const bool use4x : { false, true })
    {
        auto fx = createEffect (EffectType::mrCompero);
        fx->prepare (sr, 256);
        fx->setParam (mrCompero::oversample4xIndex, use4x ? 1.0f : 0.0f);
        fx->setParam (mrCompero::s1ThresholdIndex, 0.0f);   // -18 dBFS
        fx->setParam (mrCompero::s1RatioIndex, 8.0f);
        fx->setParam (mrCompero::s1AttackIndex, 1.0f);
        fx->setParam (mrCompero::s2ThresholdIndex, 0.0f);   // -18 dBFS
        fx->setParam (mrCompero::s2RatioIndex, 8.0f);
        fx->setParam (mrCompero::s2AttackIndex, 1.0f);
        fx->setParam (mrCompero::s2VcaIndex, 1.0f);
        fx->setParam (mrCompero::s2OptoIndex, 0.0f);

        // 1. s2_ext = OFF: external key is ignored by BOTH Stage 1 and Stage 2
        fx->setParam (mrCompero::s2ExtIndex, 0.0f);
        fx->reset();
        auto lOff = quietMain, rOff = quietMain;
        runBlocks (*fx, lOff, rOff, loudKey.data(), loudKey.data());
        const auto telOff = mrCompero::readTelemetry (*fx);
        CHECK_FALSE (telOff.extScActive);
        CHECK (telOff.stage1GrDb == Approx (0.0f).margin (0.05f));
        CHECK (telOff.stage2GrDb == Approx (0.0f).margin (0.05f));

        // 2. s2_ext = ON with external key connected: Stage 1 STILL internal (0 GR), Stage 2 ducks deeply
        fx->setParam (mrCompero::s2ExtIndex, 1.0f);
        fx->reset();
        auto lOn = quietMain, rOn = quietMain;
        runBlocks (*fx, lOn, rOn, loudKey.data(), loudKey.data());
        const auto telOn = mrCompero::readTelemetry (*fx);
        CHECK (telOn.extScActive);
        CHECK (telOn.oversample4x == use4x);
        CHECK (telOn.stage1GrDb == Approx (0.0f).margin (0.05f));
        CHECK (telOn.stage2GrDb < -8.0f);
        CHECK (rmsOf (lOn, 4096, n) < rmsOf (lOff, 4096, n) * 0.45f);

        // 3. s2_ext = ON but sidechain disconnected (nullptr): gracefully falls back to Stage 2 internal signal
        fx->reset();
        auto lLoud = loudKey, rLoud = loudKey;
        fx->setParam (mrCompero::s1VcaIndex, 0.0f);   // bypass stage 1 so loud signal reaches stage 2 directly
        fx->reset();
        runBlocks (*fx, lLoud, rLoud, nullptr, nullptr);
        const auto telFallback = mrCompero::readTelemetry (*fx);
        CHECK_FALSE (telFallback.extScActive);
        CHECK (telFallback.stage1GrDb == 0.0f);
        CHECK (telFallback.stage2GrDb < -8.0f);
    }
}

TEST_CASE ("Mr Compero per-stage sidechain HPF (20-750 Hz) ignores sub-bass without filtering audio", "[dsp][compero][mrCompero]")
{
    constexpr double sr = 48000.0;
    constexpr size_t n = 16384;
    const auto subBass = makeSine (sr, n, 45.0, 0.55f);   // 45 Hz sub-bass well above threshold

    auto measureHpf = [&] (bool testStage2, float hpfHz, float& outRms) -> float
    {
        auto fx = createEffect (EffectType::mrCompero);
        fx->prepare (sr, 256);
        fx->setParam (mrCompero::s1ThresholdIndex, -6.0f);
        fx->setParam (mrCompero::s1RatioIndex, 8.0f);
        fx->setParam (mrCompero::s1AttackIndex, 1.0f);
        fx->setParam (mrCompero::s1HpfIndex, testStage2 ? 20.0f : hpfHz);
        fx->setParam (mrCompero::s1VcaIndex, testStage2 ? 0.0f : 1.0f);

        fx->setParam (mrCompero::s2ThresholdIndex, -6.0f);
        fx->setParam (mrCompero::s2RatioIndex, 8.0f);
        fx->setParam (mrCompero::s2AttackIndex, 1.0f);
        fx->setParam (mrCompero::s2HpfIndex, testStage2 ? hpfHz : 20.0f);
        fx->setParam (mrCompero::s2VcaIndex, testStage2 ? 1.0f : 0.0f);
        fx->setParam (mrCompero::s2OptoIndex, 0.0f);
        fx->reset();

        auto l = subBass, r = subBass;
        runBlocks (*fx, l, r);
        outRms = rmsOf (l, 8192, n);
        const auto tel = mrCompero::readTelemetry (*fx);
        return testStage2 ? tel.stage2GrDb : tel.stage1GrDb;
    };

    for (const bool stage2 : { false, true })
    {
        float rmsOff = 0.0f, rmsHigh = 0.0f;
        const float grOff  = measureHpf (stage2, 20.0f, rmsOff);
        const float grHigh = measureHpf (stage2, 500.0f, rmsHigh);
        INFO ("stage2=" << stage2 << " grOff=" << grOff << " grHigh=" << grHigh);
        CHECK (grOff < -8.0f);
        CHECK (grHigh > grOff + 7.0f);
        // Because HPF is detector-only, audio sub-bass level is HIGHER (uncompressed & unfiltered) when HPF = 500 Hz
        CHECK (rmsHigh > rmsOff * 2.0f);
    }
}

TEST_CASE ("Mr Compero 4x OS PDC alignment, MIX phase coherence, aliasing suppression and live switch", "[dsp][compero][mrCompero]")
{
    constexpr double sr = 48000.0;

    SECTION ("Mix = 0% is exact dry identity at 1x (0 smp) and exact 16-sample delayed dry at 4x")
    {
        constexpr size_t n = 2048;
        const auto dry = makeSine (sr, n, 700.0, 0.45f);

        for (const bool use4x : { false, true })
        {
            auto fx = createEffect (EffectType::mrCompero);
            fx->prepare (sr, 256);
            fx->setParam (mrCompero::oversample4xIndex, use4x ? 1.0f : 0.0f);
            fx->setParam (mrCompero::s1ThresholdIndex, -20.0f);
            fx->setParam (mrCompero::s1RatioIndex, 20.0f);
            fx->setParam (mrCompero::s1MakeupIndex, 12.0f);
            fx->setParam (mrCompero::mixIndex, 0.0f);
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

    SECTION ("Mix = 50% at 1:1 is phase-coherent (zero comb filtering) at both 1x and 4x")
    {
        constexpr size_t n = 8192;
        for (const double freq : { 1000.0, 5000.0 })
        {
            const auto dry = makeSine (sr, n, freq, 0.25f);
            const float dryRms = rmsOf (dry, 2048, n);

            for (const bool use4x : { false, true })
            {
                auto fx = createEffect (EffectType::mrCompero);
                fx->prepare (sr, 256);
                fx->setParam (mrCompero::oversample4xIndex, use4x ? 1.0f : 0.0f);
                fx->setParam (mrCompero::s1RatioIndex, 1.0f);
                fx->setParam (mrCompero::s2RatioIndex, 1.0f);
                fx->setParam (mrCompero::mixIndex, 0.5f);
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

    SECTION ("4x oversampling crushes high-frequency harmonic fold-back aliasing vs 1x")
    {
        auto run10kAlias = [&] (bool use4x) -> float
        {
            auto fx = createEffect (EffectType::mrCompero);
            fx->prepare (sr, 256);
            fx->setParam (mrCompero::oversample4xIndex, use4x ? 1.0f : 0.0f);
            fx->setParam (mrCompero::s1RatioIndex, 1.0f);
            fx->setParam (mrCompero::s2RatioIndex, 1.0f);
            fx->setParam (mrCompero::s1VcaIndex, 0.0f);
            fx->setParam (mrCompero::s1FetIndex, 1.0f);
            fx->setParam (mrCompero::s2OptoIndex, 1.0f);
            fx->setParam (mrCompero::inputGainIndex, 15.0f);
            fx->reset();

            auto l = makeSine (sr, 12288, 10000.0, 0.45f);
            auto r = l;
            runBlocks (*fx, l, r);
            // 3rd harmonic of 10 kHz = 30 kHz -> folds back to 18 kHz at 48 kHz
            return toneDb (l, sr, 18000.0, 4096, 4800) - toneDb (l, sr, 10000.0, 4096, 4800);
        };

        const float alias1x = run10kAlias (false);
        const float alias4x = run10kAlias (true);
        INFO ("18 kHz fold-back alias: 1x=" << alias1x << " dB, 4x=" << alias4x << " dB");
        CHECK (alias4x < alias1x - 30.0f);
    }

    SECTION ("Live 1x <-> 4x oversampling switch is de-clicked and finite")
    {
        auto fx = createEffect (EffectType::mrCompero);
        fx->prepare (sr, 256);
        fx->setParam (mrCompero::s1RatioIndex, 1.0f);
        fx->setParam (mrCompero::s2RatioIndex, 1.0f);
        fx->reset();

        constexpr size_t seg = 4096;
        auto l = makeSine (sr, seg * 3, 200.0, 0.4f);
        auto r = l;

        fx->process (l.data(), r.data(), static_cast<int> (seg), nullptr, nullptr, 120.0);
        fx->setParam (mrCompero::oversample4xIndex, 1.0f);
        fx->process (l.data() + seg, r.data() + seg, static_cast<int> (seg), nullptr, nullptr, 120.0);
        fx->setParam (mrCompero::oversample4xIndex, 0.0f);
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

TEST_CASE ("Mr Compero click-free circuit blend crossfades and click-free POWER bypass", "[dsp][compero][mrCompero]")
{
    constexpr double sr = 48000.0;

    SECTION ("Live 0/1/2/3 circuit toggling crossfades smoothly with zero clicks")
    {
        auto fx = createEffect (EffectType::mrCompero);
        fx->prepare (sr, 256);
        fx->setParam (mrCompero::s1ThresholdIndex, -10.0f);
        fx->setParam (mrCompero::s1RatioIndex, 6.0f);
        fx->setParam (mrCompero::s1VcaIndex, 1.0f);
        fx->setParam (mrCompero::s1FetIndex, 0.0f);
        fx->setParam (mrCompero::s1OptoIndex, 0.0f);
        fx->setParam (mrCompero::s2VcaIndex, 0.0f);
        fx->setParam (mrCompero::s2FetIndex, 0.0f);
        fx->setParam (mrCompero::s2OptoIndex, 0.0f);
        fx->reset();

        constexpr size_t seg = 2400;   // 50 ms per segment
        const auto src = makeSine (sr, seg * 5, 100.0, 0.5f);
        auto l = src, r = src;

        auto runSeg = [&] (size_t idx) {
            for (size_t off = 0; off < seg; off += 256)
            {
                const int chunk = static_cast<int> (std::min<size_t> (256, seg - off));
                fx->process (l.data() + idx * seg + off, r.data() + idx * seg + off, chunk, nullptr, nullptr, 120.0);
            }
        };

        runSeg (0);                                        // 1 active: VCA
        fx->setParam (mrCompero::s1FetIndex, 1.0f);
        runSeg (1);                                        // 2 active: VCA+FET
        fx->setParam (mrCompero::s1OptoIndex, 1.0f);
        runSeg (2);                                        // 3 active: VCA+FET+OPTO
        fx->setParam (mrCompero::s1VcaIndex, 0.0f);
        fx->setParam (mrCompero::s1FetIndex, 0.0f);
        fx->setParam (mrCompero::s1OptoIndex, 0.0f);
        runSeg (3);                                        // 0 active: smooth stage bypass
        CHECK (mrCompero::readTelemetry (*fx).stage1GrDb == 0.0f);
        fx->setParam (mrCompero::s1OptoIndex, 1.0f);
        runSeg (4);                                        // 1 active: OPTO

        const float inputSlope = maxSampleStep (src, 0, seg);
        for (size_t s = 1; s < 5; ++s)
        {
            const float transitionJump = maxSampleStep (l, s * seg - 4, s * seg + 128);
            INFO ("Circuit switch #" << s << " transitionJump=" << transitionJump << " inputSlope=" << inputSlope);
            CHECK (transitionJump <= inputSlope * 2.0f);
        }
    }

    SECTION ("POWER bypass crossfades smoothly, settles to bit-exact aligned dry and zeroes GR telemetry")
    {
        for (const bool use4x : { false, true })
        {
            auto fx = createEffect (EffectType::mrCompero);
            fx->prepare (sr, 256);
            fx->setParam (mrCompero::oversample4xIndex, use4x ? 1.0f : 0.0f);
            fx->setParam (mrCompero::s1ThresholdIndex, -16.0f);
            fx->setParam (mrCompero::s1RatioIndex, 12.0f);
            fx->setParam (mrCompero::s1AttackIndex, 0.5f);
            fx->setParam (mrCompero::s2ThresholdIndex, -16.0f);
            fx->setParam (mrCompero::s2RatioIndex, 8.0f);
            fx->setParam (mrCompero::powerIndex, 1.0f);
            fx->reset();

            constexpr size_t seg = 4800;   // 100 ms
            const auto dry = makeSine (sr, seg * 4, 120.0, 0.6f);
            auto l = dry, r = dry;

            // Segment 0: active compression
            fx->process (l.data(), r.data(), static_cast<int> (seg), nullptr, nullptr, 120.0);
            CHECK (mrCompero::readTelemetry (*fx).totalGrDb < -6.0f);

            // Segment 1: ramp POWER off smoothly
            fx->setParam (mrCompero::powerIndex, 0.0f);
            fx->process (l.data() + seg, r.data() + seg, static_cast<int> (seg), nullptr, nullptr, 120.0);

            const float steadyDryStep = maxSampleStep (dry, 1000, 2000);
            const float bypassStep    = maxSampleStep (l, seg - 4, seg + 64);
            CHECK (bypassStep <= steadyDryStep * 2.2f);

            // Segment 2: fully settled bypassed block -> bit-exact aligned dry and exact 0 dB GR telemetry
            fx->process (l.data() + seg * 2, r.data() + seg * 2, static_cast<int> (seg), nullptr, nullptr, 120.0);
            const int lat = fx->latencySamples();
            float maxDiff = 0.0f;
            for (size_t i = seg + 1024; i < seg * 3; ++i)
                maxDiff = std::max (maxDiff, std::fabs (l[i] - dry[i - static_cast<size_t> (lat)]));
            CHECK (maxDiff == 0.0f);

            const auto telByp = mrCompero::readTelemetry (*fx);
            CHECK (telByp.stage1GrDb == 0.0f);
            CHECK (telByp.stage2GrDb == 0.0f);
            CHECK (telByp.totalGrDb == 0.0f);
            CHECK (fx->gainReductionDb() == 0.0f);

            // Segment 3: re-enable POWER smoothly (continuous time stream!)
            fx->setParam (mrCompero::powerIndex, 1.0f);
            fx->process (l.data() + seg * 3, r.data() + seg * 3, static_cast<int> (seg), nullptr, nullptr, 120.0);
            const float reEnableStep = maxSampleStep (l, seg * 3 - 4, seg * 3 + 64);
            CHECK (reEnableStep <= steadyDryStep * 2.2f);
            CHECK (mrCompero::readTelemetry (*fx).totalGrDb < -6.0f);
        }
    }
}

TEST_CASE ("Mr Compero DC offset < -90 dBFS, silent identity and NaN/Inf/denormal stability across 44.1/48/96 kHz", "[dsp][compero][mrCompero]")
{
    SECTION ("Heavy asymmetric FET+OPTO drive keeps DC offset < -90 dBFS")
    {
        constexpr double sr = 48000.0;
        constexpr size_t n = 48000;   // 1.0 s
        auto fx = createEffect (EffectType::mrCompero);
        fx->prepare (sr, 256);
        fx->setParam (mrCompero::s1VcaIndex, 0.0f);
        fx->setParam (mrCompero::s1FetIndex, 1.0f);
        fx->setParam (mrCompero::s1OptoIndex, 1.0f);
        fx->setParam (mrCompero::s2FetIndex, 1.0f);
        fx->setParam (mrCompero::s2OptoIndex, 1.0f);
        fx->setParam (mrCompero::inputGainIndex, 15.0f);
        fx->reset();

        auto l = makeSine (sr, n, 400.0, 0.45f);
        auto r = l;
        runBlocks (*fx, l, r);

        // Measure over exact integer number of 400 Hz cycles (400 Hz -> 120 samples/cycle; 19200 = 160 cycles)
        const float dc = std::fabs (meanOf (l, 24000, 19200));
        const float dcDbfs = 20.0f * std::log10 (std::max (dc, 1.0e-12f));
        INFO ("Steady-state DC offset=" << dcDbfs << " dBFS");
        CHECK (dcDbfs < -90.0f);
    }

    SECTION ("Silent input produces exact 0.0f output")
    {
        auto fx = createEffect (EffectType::mrCompero);
        fx->prepare (48000.0, 256);
        fx->setParam (mrCompero::inputGainIndex, 15.0f);
        fx->setParam (mrCompero::s1FetIndex, 1.0f);
        fx->setParam (mrCompero::s2OptoIndex, 1.0f);
        fx->reset();

        std::vector<float> l (4096, 0.0f), r (4096, 0.0f);
        runBlocks (*fx, l, r);
        float maxAbs = 0.0f;
        for (size_t i = 0; i < l.size(); ++i)
            maxAbs = std::max (maxAbs, std::max (std::fabs (l[i]), std::fabs (r[i])));
        CHECK (maxAbs == 0.0f);
    }

    SECTION ("NaN, Inf and subnormal inputs remain strictly finite across 44.1, 48 and 96 kHz at 1x and 4x")
    {
        for (const double sr : { 44100.0, 48000.0, 96000.0 })
        {
            for (const bool use4x : { false, true })
            {
                auto fx = createEffect (EffectType::mrCompero);
                fx->prepare (sr, 256);
                fx->setParam (mrCompero::oversample4xIndex, use4x ? 1.0f : 0.0f);
                fx->setParam (mrCompero::s1VcaIndex, 1.0f);
                fx->setParam (mrCompero::s1FetIndex, 1.0f);
                fx->setParam (mrCompero::s1OptoIndex, 1.0f);
                fx->setParam (mrCompero::s1HpfIndex, 250.0f);
                fx->setParam (mrCompero::s2VcaIndex, 1.0f);
                fx->setParam (mrCompero::s2FetIndex, 1.0f);
                fx->setParam (mrCompero::s2OptoIndex, 1.0f);
                fx->setParam (mrCompero::s2HpfIndex, 500.0f);
                fx->setParam (mrCompero::s2ExtIndex, 1.0f);
                fx->setParam (mrCompero::inputGainIndex, 12.0f);
                fx->reset();

                std::vector<float> l (1024, 0.2f), r (1024, -0.2f);
                std::vector<float> scL (1024, 0.3f), scR (1024, 0.3f);
                l[10]   = std::numeric_limits<float>::quiet_NaN();
                r[20]   = std::numeric_limits<float>::infinity();
                l[30]   = -std::numeric_limits<float>::infinity();
                r[40]   = 1.0e-35f;   // denormal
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

TEST_CASE ("Mr Compero lock-free concurrent parameter mutation and telemetry reads stay finite", "[dsp][compero][mrCompero][threads]")
{
    auto fx = createEffect (EffectType::mrCompero);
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

    const auto& specs = paramSpecs (EffectType::mrCompero);
    for (int iter = 0; iter < 600; ++iter)
    {
        for (size_t p = 0; p < specs.size(); ++p)
        {
            const float frac = static_cast<float> ((iter * 17 + static_cast<int> (p) * 31) % 100) / 99.0f;
            const float val = specs[p].min + frac * (specs[p].max - specs[p].min);
            fx->setParam (static_cast<int> (p), val);
        }
        const auto tel = mrCompero::readTelemetry (*fx);
        const int lat = fx->latencySamples();
        const float gr = fx->gainReductionDb();
        if (! std::isfinite (tel.stage1GrDb) || ! std::isfinite (tel.stage2GrDb)
            || ! std::isfinite (tel.totalGrDb) || ! std::isfinite (gr)
            || tel.stage1GrDb > 0.0f || tel.stage2GrDb > 0.0f || tel.totalGrDb > 0.0f
            || (lat != 0 && lat != 16))
            badTelemetry.store (true, std::memory_order_relaxed);
    }

    stop.store (true, std::memory_order_relaxed);
    audioThread.join();

    CHECK_FALSE (badSample.load());
    CHECK_FALSE (badTelemetry.load());
}
