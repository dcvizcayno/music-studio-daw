#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrDoubler.h>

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

TEST_CASE ("Mr Doubler registry, 0 latency, dry identity and bit-deterministic renders", "[dsp][mrDoubler]")
{
    auto fx = createEffect (EffectType::mrDoubler);
    REQUIRE (fx != nullptr);
    REQUIRE (fx->latencySamples() == 0);
    REQUIRE (toString (EffectType::mrDoubler) == std::string ("mrDoubler"));
    REQUIRE (displayName (EffectType::mrDoubler) == std::string ("Mr Doubler"));
    REQUIRE (effectTypeFromString ("mrDoubler") == EffectType::mrDoubler);
    REQUIRE_FALSE (supportsSidechain (EffectType::mrDoubler));

    fx->prepare (48000.0, 256);

    SECTION ("Blend = 0% is exact bit-transparent dry identity")
    {
        fx->setParam (mrDoubler::blendIndex, 0.0f);
        fx->setParam (mrDoubler::monoCheckIndex, 0.0f);
        fx->reset();

        std::vector<float> l (4096), r (4096);
        for (size_t i = 0; i < l.size(); ++i)
        {
            l[i] = 0.5f * std::sin (2.0f * std::numbers::pi_v<float> * 330.0f * static_cast<float> (i) / 48000.0f);
            r[i] = 0.4f * std::cos (2.0f * std::numbers::pi_v<float> * 550.0f * static_cast<float> (i) / 48000.0f);
        }
        const auto refL = l, refR = r;
        runBlocks (*fx, l, r);
        for (size_t i = 0; i < l.size(); ++i)
        {
            REQUIRE (l[i] == refL[i]);
            REQUIRE (r[i] == refR[i]);
        }
    }

    SECTION ("Deterministic slow drift yields bit-identical renders (SYS-03)")
    {
        auto fx1 = createEffect (EffectType::mrDoubler);
        auto fx2 = createEffect (EffectType::mrDoubler);
        fx1->prepare (48000.0, 256);
        fx2->prepare (48000.0, 256);
        fx1->setParam (mrDoubler::driftIndex, 0.75f);
        fx2->setParam (mrDoubler::driftIndex, 0.75f);
        fx1->setParam (mrDoubler::blendIndex, 0.5f);
        fx2->setParam (mrDoubler::blendIndex, 0.5f);

        std::vector<float> l1 (8192), r1 (8192);
        for (size_t i = 0; i < l1.size(); ++i)
            l1[i] = r1[i] = 0.5f * std::sin (2.0f * std::numbers::pi_v<float> * 440.0f * static_cast<float> (i) / 48000.0f);
        auto l2 = l1, r2 = r1;

        runBlocks (*fx1, l1, r1);
        runBlocks (*fx2, l2, r2);
        for (size_t i = 0; i < l1.size(); ++i)
        {
            REQUIRE (l1[i] == l2[i]);
            REQUIRE (r1[i] == r2[i]);
        }
    }
}

TEST_CASE ("Mr Doubler stereo spread, wet HPF, mono check, sample rates and presets", "[dsp][mrDoubler]")
{
    auto fx = createEffect (EffectType::mrDoubler);
    fx->prepare (48000.0, 256);

    SECTION ("Mono vocal source gains genuine stereo spread; Mono Check folds L == R")
    {
        fx->setParam (mrDoubler::blendIndex, 0.5f);
        fx->setParam (mrDoubler::widthIndex, 1.5f);
        fx->setParam (mrDoubler::monoCheckIndex, 0.0f);
        fx->reset();

        std::vector<float> l (12000), r (12000);
        for (size_t i = 0; i < l.size(); ++i)
            l[i] = r[i] = 0.5f * std::sin (2.0f * std::numbers::pi_v<float> * 520.0f * static_cast<float> (i) / 48000.0f);
        runBlocks (*fx, l, r);

        float sideEnergy = 0.0f;
        for (size_t i = 4000; i < l.size(); ++i)
            sideEnergy += std::fabs (l[i] - r[i]);
        REQUIRE (sideEnergy > 100.0f);   // substantial stereo difference generated

        fx->setParam (mrDoubler::monoCheckIndex, 1.0f);
        for (size_t i = 0; i < l.size(); ++i)
            l[i] = r[i] = 0.5f * std::sin (2.0f * std::numbers::pi_v<float> * 520.0f * static_cast<float> (i) / 48000.0f);
        runBlocks (*fx, l, r);
        float maxDiff = 0.0f;
        for (size_t i = 4000; i < l.size(); ++i)
            maxDiff = std::max (maxDiff, std::fabs (l[i] - r[i]));
        REQUIRE (maxDiff < 1.0e-4f);
    }

    SECTION ("Wet HPF attenuates sub-bass on 100% wet return")
    {
        auto measure60Hz = [] (float hpfHz) -> float
        {
            auto d = createEffect (EffectType::mrDoubler);
            d->prepare (48000.0, 256);
            d->setParam (mrDoubler::blendIndex, 1.0f);
            d->setParam (mrDoubler::wetHpfIndex, hpfHz);
            d->setParam (mrDoubler::detuneLIndex, 0.0f);
            d->setParam (mrDoubler::detuneRIndex, 0.0f);
            d->setParam (mrDoubler::driftIndex, 0.0f);
            d->reset();

            std::vector<float> l (16000), r (16000);
            for (size_t i = 0; i < l.size(); ++i)
                l[i] = r[i] = 0.5f * std::sin (2.0f * std::numbers::pi_v<float> * 60.0f * static_cast<float> (i) / 48000.0f);
            runBlocks (*d, l, r);
            return rmsOf (l, 8000, 16000);
        };

        const float rmsOff = measure60Hz (20.0f);
        const float rms500 = measure60Hz (500.0f);
        REQUIRE (rmsOff > 0.25f);
        REQUIRE (rms500 < rmsOff * 0.15f);
    }

    SECTION ("Sample rate matrix up to 192 kHz, NaN safety and presets")
    {
        for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
        {
            auto d = createEffect (EffectType::mrDoubler);
            d->prepare (sr, 256);
            d->setParam (mrDoubler::timeLIndex, 40.0f);
            d->setParam (mrDoubler::timeRIndex, 40.0f);
            d->setParam (mrDoubler::blendIndex, 0.5f);
            std::vector<float> l { std::numeric_limits<float>::quiet_NaN(), 0.4f, std::numeric_limits<float>::infinity(), -0.4f };
            std::vector<float> r { -std::numeric_limits<float>::infinity(), -0.4f, std::numeric_limits<float>::quiet_NaN(), 0.4f };
            d->process (l.data(), r.data(), 4, nullptr, nullptr, 120.0);
            for (int i = 0; i < 4; ++i)
            {
                REQUIRE (std::isfinite (l[static_cast<size_t> (i)]));
                REQUIRE (std::isfinite (r[static_cast<size_t> (i)]));
            }
        }

        const auto& presets = builtInPresets (EffectType::mrDoubler);
        REQUIRE (presets.size() >= 5);
        for (const auto& p : presets)
            REQUIRE (valuesFor (EffectType::mrDoubler, p).size() == paramSpecs (EffectType::mrDoubler).size());
    }
}
