#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrCompressor.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <string_view>
#include <vector>

using Catch::Approx;
using namespace ms::dsp;

namespace
{
    constexpr double kPi = std::numbers::pi;

    float dbToAmp (float db) noexcept { return std::pow (10.0f, db / 20.0f); }
    float ampToDb (float a) noexcept  { return a > 1.0e-6f ? 20.0f * std::log10 (a) : -120.0f; }

    std::unique_ptr<Effect> makeCompressor (double sr = 48000.0, int block = 256)
    {
        auto fx = createEffect (EffectType::compressor);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, block);
        return fx;
    }

    /** Runs a constant-amplitude DC/rectified level (exact peak = amp) so the peak detector settles cleanly. */
    float settleSteadyDetectorGr (Effect& fx, float levelDb, double sr = 48000.0, int samples = 24000)
    {
        const float amp = dbToAmp (levelDb);
        std::vector<float> l (static_cast<size_t> (samples), amp);
        std::vector<float> r (static_cast<size_t> (samples), amp);
        for (int pos = 0; pos < samples; pos += 256)
        {
            const int chunk = std::min (256, samples - pos);
            fx.process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }
        return fx.gainReductionDb();
    }
}

TEST_CASE ("Mr Compressor v5.1 parameter contract preserves legacy 0..6 order and appends 5 neutral extensions",
           "[dsp][compressor][mrCompressor]")
{
    const auto& specs = paramSpecs (EffectType::compressor);
    REQUIRE (specs.size() == static_cast<size_t> (mrCompressor::paramCount));
    REQUIRE (std::string_view (toString (EffectType::compressor)) == "compressor");
    REQUIRE (supportsSidechain (EffectType::compressor));

    const std::array<const char*, 12> expectedIds {{
        "threshold", "ratio", "attack", "release", "knee", "makeup", "mix",
        "input", "sat", "hold", "limit", "shape"
    }};
    for (size_t i = 0; i < expectedIds.size(); ++i)
    {
        CHECK (std::string_view (specs[i].id) == expectedIds[i]);
        CHECK (paramIndex (EffectType::compressor, expectedIds[i]) == static_cast<int> (i));
    }

    // Legacy defaults preserved exactly
    CHECK (specs[0].defaultValue == Approx (-18.0f));
    CHECK (specs[1].defaultValue == Approx (4.0f));
    CHECK (specs[2].defaultValue == Approx (10.0f));
    CHECK (specs[3].defaultValue == Approx (120.0f));
    CHECK (specs[4].defaultValue == Approx (6.0f));
    CHECK (specs[5].defaultValue == Approx (0.0f));
    CHECK (specs[6].defaultValue == Approx (1.0f));

    // Appended extensions all default to 0 (neutral)
    for (size_t i = 7; i < 12; ++i)
        CHECK (specs[i].defaultValue == Approx (0.0f));

    CHECK (choiceCount (specs[mrCompressor::shapeIndex]) == 3);
    CHECK (choiceName (specs[mrCompressor::shapeIndex], 0.0f) == "Natural");
    CHECK (choiceName (specs[mrCompressor::shapeIndex], 1.0f) == "Fast tail");
    CHECK (choiceName (specs[mrCompressor::shapeIndex], 2.0f) == "Slow tail");
}

TEST_CASE ("Mr Compressor v5.1 static transfer cases match spec equations and live steady-state DSP",
           "[dsp][compressor][mrCompressor]")
{
    // 1. Threshold -24 dB, 4:1, hard knee (0 dB), steady -12 dBFS -> -9.0 dB GR
    CHECK (mrCompressor::staticGainChangeDb (-12.0f, -24.0f, 4.0f, 0.0f, false) == Approx (-9.0f).margin (1.0e-5f));
    {
        auto fx = makeCompressor();
        fx->setParam (mrCompressor::thresholdIndex, -24.0f);
        fx->setParam (mrCompressor::ratioIndex, 4.0f);
        fx->setParam (mrCompressor::attackIndex, 1.0f);
        fx->setParam (mrCompressor::releaseIndex, 50.0f);
        fx->setParam (mrCompressor::kneeIndex, 0.0f);
        fx->reset();
        const float gr = settleSteadyDetectorGr (*fx, -12.0f);
        CHECK (gr == Approx (-9.0f).margin (0.02f));
    }

    // 2. Threshold -24 dB, 4:1, 8 dB knee, detector at threshold (-24 dBFS) -> -0.75 dB GR
    CHECK (mrCompressor::staticGainChangeDb (-24.0f, -24.0f, 4.0f, 8.0f, false) == Approx (-0.75f).margin (1.0e-5f));
    {
        auto fx = makeCompressor();
        fx->setParam (mrCompressor::thresholdIndex, -24.0f);
        fx->setParam (mrCompressor::ratioIndex, 4.0f);
        fx->setParam (mrCompressor::attackIndex, 1.0f);
        fx->setParam (mrCompressor::releaseIndex, 50.0f);
        fx->setParam (mrCompressor::kneeIndex, 8.0f);
        fx->reset();
        const float gr = settleSteadyDetectorGr (*fx, -24.0f);
        CHECK (gr == Approx (-0.75f).margin (0.02f));
    }

    // 3. Threshold -24 dB, Limit mode, hard knee, steady -12 dBFS -> -12.0 dB GR
    CHECK (mrCompressor::staticGainChangeDb (-12.0f, -24.0f, 4.0f, 0.0f, true) == Approx (-12.0f).margin (1.0e-5f));
    {
        auto fx = makeCompressor();
        fx->setParam (mrCompressor::thresholdIndex, -24.0f);
        fx->setParam (mrCompressor::ratioIndex, 2.0f);
        fx->setParam (mrCompressor::attackIndex, 1.0f);
        fx->setParam (mrCompressor::releaseIndex, 50.0f);
        fx->setParam (mrCompressor::kneeIndex, 0.0f);
        fx->setParam (mrCompressor::limitIndex, 1.0f);
        fx->reset();
        const float gr = settleSteadyDetectorGr (*fx, -12.0f);
        CHECK (gr == Approx (-12.0f).margin (0.02f));
        CHECK (fx->latencySamples() == 0);
    }

    // 4. Unity ratio 1:1 produces exact 0.0 dB GR even well above threshold
    CHECK (mrCompressor::staticGainChangeDb (-6.0f, -30.0f, 1.0f, 6.0f, false) == Approx (0.0f).margin (1.0e-6f));
    {
        auto fx = makeCompressor();
        fx->setParam (mrCompressor::thresholdIndex, -30.0f);
        fx->setParam (mrCompressor::ratioIndex, 1.0f);
        fx->reset();
        CHECK (settleSteadyDetectorGr (*fx, -6.0f) == Approx (0.0f).margin (1.0e-5f));
    }
}

TEST_CASE ("Mr Compressor v5.1 meter telemetry is pre-makeup, pre-sat, pre-blend, and unclamped beyond -20 dB",
           "[dsp][compressor][mrCompressor]")
{
    auto measureAt = [] (float threshDb, float ratio, float levelDb, float makeupDb, float mix, float sat)
    {
        auto fx = makeCompressor();
        fx->setParam (mrCompressor::thresholdIndex, threshDb);
        fx->setParam (mrCompressor::ratioIndex, ratio);
        fx->setParam (mrCompressor::attackIndex, 0.5f);
        fx->setParam (mrCompressor::releaseIndex, 40.0f);
        fx->setParam (mrCompressor::kneeIndex, 0.0f);
        fx->setParam (mrCompressor::makeupIndex, makeupDb);
        fx->setParam (mrCompressor::mixIndex, mix);
        fx->setParam (mrCompressor::satIndex, sat);
        fx->reset();
        (void) settleSteadyDetectorGr (*fx, levelDb);
        return mrCompressor::readTelemetry (*fx);
    };

    // Sweep calibrated reference depths: 0, -1, -3, -6, -10, -20, -25 dB
    // With Limit mode (slope = -1) and detector at -5 dBFS: threshold = -5 - targetDepth
    for (const float depth : { 0.0f, 1.0f, 3.0f, 6.0f, 10.0f, 20.0f, 25.0f })
    {
        auto fx = makeCompressor();
        fx->setParam (mrCompressor::thresholdIndex, -5.0f - depth);
        fx->setParam (mrCompressor::attackIndex, 0.5f);
        fx->setParam (mrCompressor::releaseIndex, 40.0f);
        fx->setParam (mrCompressor::kneeIndex, 0.0f);
        fx->setParam (mrCompressor::limitIndex, 1.0f);
        fx->reset();
        const float gr = settleSteadyDetectorGr (*fx, -5.0f);
        const auto tel = mrCompressor::readTelemetry (*fx);
        INFO ("target=-" << depth << " dB measured=" << tel.grDb);
        CHECK (gr == Approx (-depth).margin (0.05f));
        CHECK (tel.grDb == Approx (-depth).margin (0.05f));
    }

    // Makeup, Mix=0, and Saturation must NOT change the detector GR meter reading
    const auto base = measureAt (-24.0f, 4.0f, -12.0f, 0.0f, 1.0f, 0.0f);
    const auto withMakeup = measureAt (-24.0f, 4.0f, -12.0f, 12.0f, 1.0f, 0.0f);
    const auto withMixZero = measureAt (-24.0f, 4.0f, -12.0f, 12.0f, 0.0f, 0.7f);
    CHECK (base.grDb == Approx (-9.0f).margin (0.02f));
    CHECK (withMakeup.grDb == Approx (base.grDb).margin (1.0e-5f));
    CHECK (withMixZero.grDb == Approx (base.grDb).margin (1.0e-5f));
    CHECK (withMakeup.outputPeakDb > base.outputPeakDb + 10.0f);
}

TEST_CASE ("Mr Compressor v5.1 Mix=0 passes dry audio unchanged and external sidechain stays independent of wet Gain",
           "[dsp][compressor][mrCompressor]")
{
    // 1. Mix = 0% is exact dry even with extreme wet Gain, Saturation, Makeup, and Limit
    {
        auto fx = makeCompressor();
        fx->setParam (mrCompressor::thresholdIndex, -40.0f);
        fx->setParam (mrCompressor::limitIndex, 1.0f);
        fx->setParam (mrCompressor::inputIndex, 18.0f);
        fx->setParam (mrCompressor::satIndex, 1.0f);
        fx->setParam (mrCompressor::makeupIndex, 18.0f);
        fx->setParam (mrCompressor::mixIndex, 0.0f);
        fx->reset();

        constexpr int N = 2048;
        std::vector<float> l (N), r (N);
        for (int i = 0; i < N; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            l[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (2.0 * kPi * 330.0 * t));
            r[static_cast<size_t> (i)] = 0.4f * static_cast<float> (std::cos (2.0 * kPi * 440.0 * t));
        }
        const auto dryL = l, dryR = r;
        for (int pos = 0; pos < N; pos += 256)
            fx->process (l.data() + pos, r.data() + pos, 256, nullptr, nullptr, 120.0);

        float maxDiff = 0.0f;
        for (int i = 0; i < N; ++i)
            maxDiff = std::max (maxDiff, std::max (std::fabs (l[static_cast<size_t> (i)] - dryL[static_cast<size_t> (i)]),
                                                   std::fabs (r[static_cast<size_t> (i)] - dryR[static_cast<size_t> (i)])));
        CHECK (maxDiff == 0.0f);
        // Telemetry still shows real internal compression!
        CHECK (fx->gainReductionDb() < -15.0f);
    }

    // 2. Silent connected external key yields 0 dB GR; missing pointer (nullptr) falls back to program
    {
        auto fx = makeCompressor();
        fx->setParam (mrCompressor::thresholdIndex, -30.0f);
        fx->setParam (mrCompressor::ratioIndex, 8.0f);
        fx->setParam (mrCompressor::attackIndex, 1.0f);
        fx->setParam (mrCompressor::kneeIndex, 0.0f);
        fx->reset();

        std::vector<float> progL (2048, 0.5f), progR (2048, 0.5f);
        std::vector<float> silentKey (2048, 0.0f);

        // Connected silent key -> 0 dB GR, audio untouched
        auto l1 = progL, r1 = progR;
        fx->process (l1.data(), r1.data(), 2048, silentKey.data(), silentKey.data(), 120.0);
        CHECK (fx->gainReductionDb() == Approx (0.0f).margin (1.0e-6f));
        CHECK (mrCompressor::readTelemetry (*fx).extKeyActive);
        CHECK (l1.back() == Approx (0.5f).margin (1.0e-5f));

        // Missing key (nullptr) -> falls back to program -> strong GR
        fx->reset();
        auto l2 = progL, r2 = progR;
        fx->process (l2.data(), r2.data(), 2048, nullptr, nullptr, 120.0);
        CHECK (fx->gainReductionDb() < -18.0f);
        CHECK_FALSE (mrCompressor::readTelemetry (*fx).extKeyActive);
    }

    // 3. Wet input Gain affects internal detection but leaves external key detection independent
    {
        auto runExt = [] (float inputGainDb)
        {
            auto fx = makeCompressor();
            fx->setParam (mrCompressor::thresholdIndex, -24.0f);
            fx->setParam (mrCompressor::ratioIndex, 4.0f);
            fx->setParam (mrCompressor::attackIndex, 0.5f);
            fx->setParam (mrCompressor::kneeIndex, 0.0f);
            fx->setParam (mrCompressor::inputIndex, inputGainDb);
            fx->reset();

            std::vector<float> prog (4800, 0.1f);
            std::vector<float> key (4800, dbToAmp (-12.0f));
            for (int pos = 0; pos < 4800; pos += 256)
            {
                const int n = std::min (256, 4800 - pos);
                fx->process (prog.data() + pos, prog.data() + pos, n, key.data() + pos, key.data() + pos, 120.0);
            }
            return fx->gainReductionDb();
        };

        const float gr0 = runExt (0.0f);
        const float grPlus12 = runExt (12.0f);
        const float grMinus12 = runExt (-12.0f);
        CHECK (gr0 == Approx (-9.0f).margin (0.03f));
        CHECK (grPlus12 == Approx (gr0).margin (1.0e-4f));
        CHECK (grMinus12 == Approx (gr0).margin (1.0e-4f));
    }
}

TEST_CASE ("Mr Compressor v5.1 Sustain hold, release curve shapes, saturation, transient overshoot and irregular blocks",
           "[dsp][compressor][mrCompressor]")
{
    // 1. Sustain hold keeps GR deeper during post-burst silence
    auto runBurst = [] (float holdMs, float shapeVal)
    {
        auto fx = makeCompressor();
        fx->setParam (mrCompressor::thresholdIndex, -24.0f);
        fx->setParam (mrCompressor::ratioIndex, 6.0f);
        fx->setParam (mrCompressor::attackIndex, 1.0f);
        fx->setParam (mrCompressor::releaseIndex, 80.0f);
        fx->setParam (mrCompressor::kneeIndex, 0.0f);
        fx->setParam (mrCompressor::holdIndex, holdMs);
        fx->setParam (mrCompressor::shapeIndex, shapeVal);
        fx->reset();

        // 50 ms loud burst followed by 60 ms silence (check GR after 60 ms silence)
        constexpr int burst = 2400;
        constexpr int tail  = 2880;
        std::vector<float> l (burst + tail, 0.0f), r (burst + tail, 0.0f);
        for (int i = 0; i < burst; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.5f;

        for (int pos = 0; pos < burst + tail; pos += 128)
        {
            const int n = std::min (128, burst + tail - pos);
            fx->process (l.data() + pos, r.data() + pos, n, nullptr, nullptr, 120.0);
        }
        return fx->gainReductionDb();
    };

    const float grNoHold   = runBurst (0.0f, 0.0f);
    const float grHold120  = runBurst (120.0f, 0.0f);
    const float grFastTail = runBurst (0.0f, 1.0f);
    const float grSlowTail = runBurst (0.0f, 2.0f);

    CHECK (grHold120 < grNoHold - 3.0f);    // Held deeper through the 60 ms gap
    CHECK (grFastTail > grNoHold + 0.5f);   // Fast tail (0.5x release) recovers faster (closer to 0)
    CHECK (grSlowTail < grNoHold - 0.5f);   // Slow tail (2.0x release) stays deeper longer

    // 2. Limit mode has finite attack (fast transient overshoots on sample 0) and survives rapid Comp/Limit switching
    {
        auto fx = makeCompressor();
        fx->setParam (mrCompressor::thresholdIndex, -24.0f);
        fx->setParam (mrCompressor::attackIndex, 20.0f);
        fx->setParam (mrCompressor::kneeIndex, 0.0f);
        fx->setParam (mrCompressor::limitIndex, 1.0f);
        fx->reset();

        std::vector<float> l (512, 0.8f), r (512, 0.8f);
        fx->process (l.data(), r.data(), 512, nullptr, nullptr, 120.0);
        CHECK (l[0] > dbToAmp (-24.0f) * 2.0f); // Finite attack -> transient overshoots before settling

        // Rapid Comp <-> Limit toggles remain completely finite with no NaN/Inf spikes
        for (int b = 0; b < 40; ++b)
        {
            fx->setParam (mrCompressor::limitIndex, (b % 2 == 0) ? 0.0f : 1.0f);
            std::fill (l.begin(), l.end(), 0.6f);
            std::fill (r.begin(), r.end(), 0.6f);
            fx->process (l.data(), r.data(), 512, nullptr, nullptr, 120.0);
            for (float v : l)
            {
                REQUIRE (std::isfinite (v));
                REQUIRE (std::fabs (v) <= 2.0f);
            }
        }
    }

    // 3. Soft saturation adds smooth harmonics and stays bounded at extreme +18 dB drive
    {
        auto fx = makeCompressor();
        fx->setParam (mrCompressor::thresholdIndex, 0.0f);
        fx->setParam (mrCompressor::inputIndex, 18.0f);
        fx->setParam (mrCompressor::satIndex, 1.0f);
        fx->reset();

        std::vector<float> l (4096), r (4096);
        for (int i = 0; i < 4096; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            l[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (2.0 * kPi * 1000.0 * t));
            r[static_cast<size_t> (i)] = l[static_cast<size_t> (i)];
        }
        fx->process (l.data(), r.data(), 4096, nullptr, nullptr, 120.0);
        float peak = 0.0f;
        for (float v : l)
        {
            REQUIRE (std::isfinite (v));
            peak = std::max (peak, std::fabs (v));
        }
        // tanh(2*x)/2 saturates asymptotically toward 0.5
        CHECK (peak <= 0.55f);
        CHECK (peak > 0.40f);
    }

    // 4. Multi-sample-rate & block-size-independent history downsampling (32, 128, 512, irregular)
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        auto runWithBlocks = [sr] (const std::vector<int>& pattern)
        {
            auto fx = makeCompressor (sr, 512);
            fx->setParam (mrCompressor::thresholdIndex, -20.0f);
            fx->setParam (mrCompressor::ratioIndex, 4.0f);
            fx->reset();

            const int total = static_cast<int> (std::lround (sr * 0.25)); // 250 ms -> 50 bins of 5 ms
            std::vector<float> l (static_cast<size_t> (total)), r (static_cast<size_t> (total));
            for (int i = 0; i < total; ++i)
            {
                const double t = static_cast<double> (i) / sr;
                const float env = (static_cast<int> (t * 20.0) % 2 == 0) ? 0.7f : 0.1f;
                l[static_cast<size_t> (i)] = env * static_cast<float> (std::sin (2.0 * kPi * 220.0 * t));
                r[static_cast<size_t> (i)] = env * static_cast<float> (std::cos (2.0 * kPi * 220.0 * t));
            }
            size_t pIdx = 0;
            for (int pos = 0; pos < total;)
            {
                const int n = std::min (pattern[pIdx % pattern.size()], total - pos);
                fx->process (l.data() + pos, r.data() + pos, n, nullptr, nullptr, 120.0);
                pos += n;
                ++pIdx;
            }
            std::array<mrCompressor::HistoryBin, mrCompressor::kHistoryWindowBins> bins {};
            const int count = mrCompressor::readHistory (*fx, bins.data(), mrCompressor::kHistoryWindowBins);
            return std::pair { l, count };
        };

        const auto [out32,  cnt32]  = runWithBlocks ({ 32 });
        const auto [out128, cnt128] = runWithBlocks ({ 128 });
        const auto [out512, cnt512] = runWithBlocks ({ 512 });
        const auto [outIrr, cntIrr] = runWithBlocks ({ 17, 63, 100, 333, 5 });

        CHECK (cnt32 == cnt128);
        CHECK (cnt128 == cnt512);
        CHECK (cnt512 == cntIrr);
        CHECK (cnt32 >= 48);
        CHECK (cnt32 <= 52);

        float maxBlockDiff = 0.0f;
        for (size_t i = 0; i < out32.size(); ++i)
            maxBlockDiff = std::max (maxBlockDiff, std::fabs (out32[i] - outIrr[i]));
        CHECK (maxBlockDiff < 1.0e-5f);
    }
}
