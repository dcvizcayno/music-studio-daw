#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrMultiComp.h>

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

    float rmsOf (const std::vector<float>& v, size_t from, size_t to)
    {
        double sum = 0.0;
        for (size_t i = from; i < to; ++i)
            sum += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return static_cast<float> (std::sqrt (sum / static_cast<double> (to - from)));
    }
}

TEST_CASE ("Mr MultiComp LR4 phase-matched crossover is flat within +/-0.05 dB from 30 Hz to 16 kHz", "[dsp][mrMultiComp]")
{
    auto fx = createEffect (EffectType::mrMultiComp);
    REQUIRE (fx != nullptr);
    REQUIRE (fx->latencySamples() == 0);
    REQUIRE (toString (EffectType::mrMultiComp) == std::string ("mrMultiComp"));
    REQUIRE (displayName (EffectType::mrMultiComp) == std::string ("Mr MultiComp"));
    REQUIRE (effectTypeFromString ("mrMultiComp") == EffectType::mrMultiComp);

    fx->prepare (48000.0, 256);
    for (int b = 0; b < mrMultiComp::numBands; ++b)
    {
        fx->setParam (mrMultiComp::bandRatioIndex (b), 1.0f);
        fx->setParam (mrMultiComp::bandMakeupIndex (b), 0.0f);
    }
    fx->setParam (mrMultiComp::outputIndex, 0.0f);
    fx->setParam (mrMultiComp::mixIndex, 1.0f);

    for (double freq : { 30.0, 60.0, 120.0, 300.0, 1000.0, 2500.0, 6000.0, 12000.0, 16000.0 })
    {
        fx->reset();
        const int n = 24000;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * freq * i / 48000.0));
        const float inRms = rmsOf (l, 12000, 24000);
        runBlocks (*fx, l, r);
        const float outRms = rmsOf (l, 12000, 24000);
        const double diffDb = 20.0 * std::log10 (std::max (outRms, 1.0e-9f) / std::max (inRms, 1.0e-9f));
        INFO ("freq = " << freq << " Hz, diffDb = " << diffDb);
        REQUIRE (std::abs (diffDb) < 0.05);
    }
}

TEST_CASE ("Mr MultiComp band isolation, solo, bypass, dry identity and presets", "[dsp][mrMultiComp]")
{
    auto fx = createEffect (EffectType::mrMultiComp);
    fx->prepare (48000.0, 256);

    SECTION ("Mix = 0% is exact dry identity")
    {
        fx->setParam (mrMultiComp::bandThreshIndex (0), -40.0f);
        fx->setParam (mrMultiComp::bandRatioIndex (0), 10.0f);
        fx->setParam (mrMultiComp::mixIndex, 0.0f);
        fx->reset();

        std::vector<float> l (2048), r (2048);
        for (size_t i = 0; i < l.size(); ++i)
            l[i] = r[i] = 0.6f * std::sin (2.0f * std::numbers::pi_v<float> * 80.0f * static_cast<float> (i) / 48000.0f);
        const auto refL = l;
        runBlocks (*fx, l, r);
        for (size_t i = 0; i < l.size(); ++i)
            REQUIRE (l[i] == refL[i]);
    }

    SECTION ("Compressing Low Band leaves High Band untouched")
    {
        fx->setParam (mrMultiComp::xoverLowIndex, 150.0f);
        fx->setParam (mrMultiComp::xoverHighIndex, 2500.0f);
        fx->setParam (mrMultiComp::bandThreshIndex (0), -30.0f);
        fx->setParam (mrMultiComp::bandRatioIndex (0), 10.0f);
        fx->setParam (mrMultiComp::bandAttackIndex (0), 1.0f);
        fx->setParam (mrMultiComp::bandRatioIndex (1), 1.0f);
        fx->setParam (mrMultiComp::bandRatioIndex (2), 1.0f);
        fx->reset();

        // Test 60 Hz (inside Low Band) -> compressed heavily
        std::vector<float> lowL (16000), lowR (16000);
        for (size_t i = 0; i < lowL.size(); ++i)
            lowL[i] = lowR[i] = 0.5f * std::sin (2.0f * std::numbers::pi_v<float> * 60.0f * static_cast<float> (i) / 48000.0f);
        runBlocks (*fx, lowL, lowR);
        REQUIRE (mrMultiComp::bandGainReductionDb (*fx, 0) < -10.0f);
        REQUIRE (mrMultiComp::bandGainReductionDb (*fx, 2) > -0.1f);

        // Test 8000 Hz (inside High Band) -> untouched
        fx->reset();
        std::vector<float> hiL (16000), hiR (16000);
        for (size_t i = 0; i < hiL.size(); ++i)
            hiL[i] = hiR[i] = 0.5f * std::sin (2.0f * std::numbers::pi_v<float> * 8000.0f * static_cast<float> (i) / 48000.0f);
        const float hiInRms = rmsOf (hiL, 8000, 16000);
        runBlocks (*fx, hiL, hiR);
        const float hiOutRms = rmsOf (hiL, 8000, 16000);
        REQUIRE (hiOutRms == Approx (hiInRms).margin (0.01f));
    }

    SECTION ("Soloing High Band mutes Low frequency content")
    {
        fx->setParam (mrMultiComp::bandSoloIndex (2), 1.0f);
        fx->setParam (mrMultiComp::bandRatioIndex (0), 1.0f);
        fx->setParam (mrMultiComp::bandRatioIndex (1), 1.0f);
        fx->setParam (mrMultiComp::bandRatioIndex (2), 1.0f);
        fx->reset();

        std::vector<float> l (16000), r (16000);
        for (size_t i = 0; i < l.size(); ++i)
            l[i] = r[i] = 0.5f * std::sin (2.0f * std::numbers::pi_v<float> * 50.0f * static_cast<float> (i) / 48000.0f);
        runBlocks (*fx, l, r);
        REQUIRE (rmsOf (l, 8000, 16000) < 0.002f);
    }

    SECTION ("NaN resilience, crossover overlap guard and presets")
    {
        fx->setParam (mrMultiComp::xoverLowIndex, 1000.0f);
        fx->setParam (mrMultiComp::xoverHighIndex, 800.0f);   // overlapping -> clamped safely
        std::vector<float> l { std::numeric_limits<float>::quiet_NaN(), 0.4f, std::numeric_limits<float>::infinity(), -0.4f };
        std::vector<float> r { -std::numeric_limits<float>::infinity(), -0.4f, std::numeric_limits<float>::quiet_NaN(), 0.4f };
        fx->process (l.data(), r.data(), 4, nullptr, nullptr, 120.0);
        for (int i = 0; i < 4; ++i)
        {
            REQUIRE (std::isfinite (l[static_cast<size_t> (i)]));
            REQUIRE (std::isfinite (r[static_cast<size_t> (i)]));
        }

        const auto& presets = builtInPresets (EffectType::mrMultiComp);
        REQUIRE (presets.size() >= 5);
        for (const auto& p : presets)
            REQUIRE (valuesFor (EffectType::mrMultiComp, p).size() == paramSpecs (EffectType::mrMultiComp).size());
    }
}
