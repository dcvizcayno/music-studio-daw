#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrGlue.h>

#include <cmath>
#include <limits>
#include <numbers>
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
        const size_t count = to - from;
        for (size_t i = from; i < to; ++i)
            sum += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return count > 0 ? static_cast<float> (std::sqrt (sum / static_cast<double> (count))) : 0.0f;
    }
}

TEST_CASE ("Mr Glue registry, zero latency, dry mix identity and stereo linking", "[dsp][mrGlue]")
{
    auto fx = createEffect (EffectType::mrGlue);
    REQUIRE (fx != nullptr);
    REQUIRE (fx->latencySamples() == 0);
    REQUIRE (supportsSidechain (EffectType::mrGlue));
    REQUIRE (toString (EffectType::mrGlue) == std::string ("mrGlue"));
    REQUIRE (displayName (EffectType::mrGlue) == std::string ("Mr Glue"));
    REQUIRE (effectTypeFromString ("mrGlue") == EffectType::mrGlue);

    fx->prepare (48000.0, 256);

    SECTION ("Mix = 0% is exact dry passthrough")
    {
        fx->setParam (mrGlue::thresholdIndex, -30.0f);
        fx->setParam (mrGlue::ratioIndex, 2.0f);   // 10:1
        fx->setParam (mrGlue::makeupIndex, 12.0f);
        fx->setParam (mrGlue::mixIndex, 0.0f);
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

    SECTION ("Stereo link preserves L/R ratio under asymmetric signal")
    {
        fx->setParam (mrGlue::thresholdIndex, -24.0f);
        fx->setParam (mrGlue::ratioIndex, 1.0f);     // 4:1
        fx->setParam (mrGlue::attackIndex, 0.0f);    // 0.1 ms
        fx->setParam (mrGlue::releaseIndex, 0.0f);   // 0.1 s
        fx->setParam (mrGlue::scHpfIndex, 20.0f);    // Off
        fx->setParam (mrGlue::makeupIndex, 0.0f);
        fx->setParam (mrGlue::mixIndex, 1.0f);
        fx->reset();

        std::vector<float> l (8192), r (8192);
        for (size_t i = 0; i < l.size(); ++i)
        {
            const float s = std::sin (2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float> (i) / 48000.0f);
            l[i] = 0.8f * s;   // loud
            r[i] = 0.2f * s;   // 12 dB quieter, exact 4:1 amplitude ratio
        }
        runBlocks (*fx, l, r);
        REQUIRE (fx->gainReductionDb() < -6.0f);
        const float rmsL = rmsOf (l, 4096, 8192);
        const float rmsR = rmsOf (r, 4096, 8192);
        REQUIRE (rmsL / rmsR == Approx (4.0f).margin (0.01f));   // zero stereo image shift
    }
}

TEST_CASE ("Mr Glue stepped ratios, sidechain HPF, external key and dual-stage Auto release", "[dsp][mrGlue]")
{
    auto measureSteadyGr = [] (float ratioIdx, float scHpfHz, float freqHz) -> float
    {
        auto fx = createEffect (EffectType::mrGlue);
        fx->prepare (48000.0, 256);
        fx->setParam (mrGlue::thresholdIndex, -20.0f);
        fx->setParam (mrGlue::ratioIndex, ratioIdx);
        fx->setParam (mrGlue::attackIndex, 0.0f);    // 0.1 ms
        fx->setParam (mrGlue::releaseIndex, 0.0f);   // 0.1 s
        fx->setParam (mrGlue::scHpfIndex, scHpfHz);
        fx->reset();

        std::vector<float> l (12000), r (12000);
        for (size_t i = 0; i < l.size(); ++i)
            l[i] = r[i] = 0.6f * std::sin (2.0f * std::numbers::pi_v<float> * freqHz * static_cast<float> (i) / 48000.0f);
        runBlocks (*fx, l, r);
        return fx->gainReductionDb();
    };

    SECTION ("Stepped ratios 2:1 < 4:1 < 10:1")
    {
        const float gr2  = measureSteadyGr (0.0f, 20.0f, 1000.0f);
        const float gr4  = measureSteadyGr (1.0f, 20.0f, 1000.0f);
        const float gr10 = measureSteadyGr (2.0f, 20.0f, 1000.0f);
        REQUIRE (gr2 < -3.0f);
        REQUIRE (gr4 < gr2 - 2.0f);
        REQUIRE (gr10 < gr4 - 2.0f);
    }

    SECTION ("Sidechain HPF ignores sub-bass without coloring audio")
    {
        const float grOff = measureSteadyGr (1.0f, 20.0f, 45.0f);
        const float gr250 = measureSteadyGr (1.0f, 250.0f, 45.0f);
        REQUIRE (grOff < -6.0f);
        REQUIRE (gr250 > grOff + 5.0f);   // far less compression on 45 Hz with 250 Hz SC HPF
    }

    SECTION ("Dual-stage Auto release recovers faster after short burst than sustained hold")
    {
        auto runAuto = [] (int burstSamples) -> float
        {
            auto fx = createEffect (EffectType::mrGlue);
            fx->prepare (48000.0, 256);
            fx->setParam (mrGlue::thresholdIndex, -24.0f);
            fx->setParam (mrGlue::ratioIndex, 2.0f);     // 10:1
            fx->setParam (mrGlue::attackIndex, 0.0f);    // 0.1 ms
            fx->setParam (mrGlue::releaseIndex, 4.0f);   // Auto
            fx->setParam (mrGlue::scHpfIndex, 20.0f);
            fx->reset();

            const int tailSamples = 9600;   // 200 ms silence after burst
            std::vector<float> l (static_cast<size_t> (burstSamples + tailSamples), 0.0f);
            std::vector<float> r (static_cast<size_t> (burstSamples + tailSamples), 0.0f);
            for (int i = 0; i < burstSamples; ++i)
                l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.8f;
            runBlocks (*fx, l, r);
            return fx->gainReductionDb();
        };

        const float afterShort = runAuto (960);     // 20 ms transient burst
        const float afterLong  = runAuto (24000);   // 500 ms sustained hold
        REQUIRE (afterShort > afterLong + 2.0f);    // short burst recovered closer to 0 dB than sustained hold
    }

    SECTION ("External sidechain key drives compression on quiet main input")
    {
        auto fx = createEffect (EffectType::mrGlue);
        fx->prepare (48000.0, 256);
        fx->setParam (mrGlue::thresholdIndex, -20.0f);
        fx->setParam (mrGlue::ratioIndex, 2.0f);
        fx->setParam (mrGlue::attackIndex, 0.0f);
        fx->setParam (mrGlue::scHpfIndex, 20.0f);
        fx->reset();

        std::vector<float> l (8192, 0.05f), r (8192, 0.05f);   // -26 dBFS main (below threshold)
        std::vector<float> scL (8192, 0.8f), scR (8192, 0.8f); // -2 dBFS key (well above threshold)
        runBlocks (*fx, l, r, scL.data(), scR.data());
        REQUIRE (fx->gainReductionDb() < -10.0f);
        REQUIRE (l.back() < 0.02f);
    }

    SECTION ("NaN safety, sample rate matrix and presets")
    {
        for (double sr : { 44100.0, 48000.0, 96000.0 })
        {
            auto fx = createEffect (EffectType::mrGlue);
            fx->prepare (sr, 256);
            std::vector<float> l { std::numeric_limits<float>::quiet_NaN(), 0.5f, std::numeric_limits<float>::infinity(), -0.5f };
            std::vector<float> r { -std::numeric_limits<float>::infinity(), -0.5f, std::numeric_limits<float>::quiet_NaN(), 0.5f };
            fx->process (l.data(), r.data(), 4, nullptr, nullptr, 120.0);
            for (int i = 0; i < 4; ++i)
            {
                REQUIRE (std::isfinite (l[static_cast<size_t> (i)]));
                REQUIRE (std::isfinite (r[static_cast<size_t> (i)]));
            }
        }
        const auto& presets = builtInPresets (EffectType::mrGlue);
        REQUIRE (presets.size() >= 5);
        for (const auto& p : presets)
            REQUIRE (valuesFor (EffectType::mrGlue, p).size() == paramSpecs (EffectType::mrGlue).size());
    }
}
