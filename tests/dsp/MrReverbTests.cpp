#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrReverb.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <numbers>
#include <string>
#include <vector>

using Catch::Approx;
using namespace ms::dsp;

namespace
{
    double goertzelEnergy (const std::vector<float>& x, int start, int count, double freqHz, double sr)
    {
        double re = 0.0, im = 0.0;
        const double w = 2.0 * std::numbers::pi * freqHz / sr;
        for (int i = 0; i < count; ++i)
        {
            const double s = static_cast<double> (x[static_cast<size_t> (start + i)]);
            re += s * std::cos (w * static_cast<double> (i));
            im -= s * std::sin (w * static_cast<double> (i));
        }
        return std::hypot (re, im) / std::max (1.0, static_cast<double> (count));
    }

    int firstNonZeroSample (const std::vector<float>& x, float threshold = 1.0e-5f)
    {
        for (size_t i = 0; i < x.size(); ++i)
            if (std::abs (x[i]) > threshold)
                return static_cast<int> (i);
        return -1;
    }

    double rmsWindow (const std::vector<float>& x, int start, int count)
    {
        double sum = 0.0;
        const int end = std::min (static_cast<int> (x.size()), start + count);
        for (int i = start; i < end; ++i)
            sum += static_cast<double> (x[static_cast<size_t> (i)]) * static_cast<double> (x[static_cast<size_t> (i)]);
        return std::sqrt (sum / std::max (1, end - start));
    }
}

TEST_CASE ("Mr Reverb v5.1 parameter contract preserves original 6 indices and neutral defaults", "[dsp][mrReverb][reverb]")
{
    const auto& sp = paramSpecs (EffectType::reverb);
    REQUIRE (sp.size() == static_cast<size_t> (mrReverb::paramCount));
    REQUIRE (sp.size() == 39u);

    // Original 6 parameter contract
    CHECK (std::string (sp[0].id) == "size");
    CHECK (sp[0].defaultValue == Approx (0.6f));
    CHECK (std::string (sp[1].id) == "damping");
    CHECK (sp[1].defaultValue == Approx (0.5f));
    CHECK (std::string (sp[2].id) == "width");
    CHECK (sp[2].defaultValue == Approx (1.0f));
    CHECK (std::string (sp[3].id) == "predelay");
    CHECK (sp[3].defaultValue == Approx (10.0f));
    CHECK (std::string (sp[4].id) == "lowCut");
    CHECK (sp[4].defaultValue == Approx (150.0f));
    CHECK (sp[4].logarithmic);
    CHECK (std::string (sp[5].id) == "mix");
    CHECK (sp[5].defaultValue == Approx (0.25f));

    // Extension neutral defaults
    CHECK (std::string (sp[6].id) == "space");
    CHECK (sp[6].defaultValue == Approx (1.52f));
    CHECK (std::string (sp[7].id) == "follow");
    CHECK (sp[7].defaultValue == Approx (1.0f));
    CHECK (std::string (sp[8].id) == "rate");
    CHECK (sp[8].defaultValue == Approx (1.0f));
    CHECK (std::string (sp[16].id) == "sync");
    CHECK (sp[16].defaultValue == Approx (0.0f));
    CHECK (choiceCount (sp[16]) == 7);
    CHECK (std::string (sp[38].id) == "inputHP");
    CHECK (sp[38].defaultValue == Approx (20.0f));

    // Zero latency and untouched 40 factory presets
    auto fx = createEffect (EffectType::reverb);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 512);
    CHECK (fx->latencySamples() == 0);
    CHECK (builtInPresets (EffectType::reverb).size() == 40u);
    CHECK (fx->saveState() == "mrReverb:v1");
}

TEST_CASE ("Mr Reverb v5.1 timing: free pre-delay, tempo sync divisions, tempo ramps and feedback stability", "[dsp][mrReverb][reverb]")
{
    constexpr double sr = 48000.0;
    CHECK (mrReverb::effectivePreDelayMs (10.0f, 0, 120.0) == Approx (10.0));
    CHECK (mrReverb::effectivePreDelayMs (10.0f, 3, 120.0) == Approx (83.3333).margin (0.01));
    CHECK (mrReverb::effectivePreDelayMs (10.0f, 4, 120.0) == Approx (125.0).margin (0.01));
    CHECK (mrReverb::effectivePreDelayMs (10.0f, 6, 120.0) == Approx (500.0).margin (0.01));

    // Verify acoustic onset at 1/16 (125 ms at 120 BPM) vs 1/4 (500 ms at 120 BPM)
    auto measureOnsetMs = [&] (int syncIdx, float freeMs, double bpm) -> double
    {
        auto fx = createEffect (EffectType::reverb);
        fx->prepare (sr, 256);
        fx->setParam (mrReverb::mixIndex, 1.0f);
        fx->setParam (mrReverb::syncIndex, static_cast<float> (syncIdx));
        fx->setParam (mrReverb::predelayIndex, freeMs);
        fx->setParam (mrReverb::earlyIndex, 1.0f); // early taps start right after pre-delay + ~6 ms

        const int total = 48000;
        std::vector<float> l (static_cast<size_t> (total), 0.0f), r (static_cast<size_t> (total), 0.0f);
        l[0] = r[0] = 1.0f;
        for (int at = 0; at < total; at += 256)
            fx->process (l.data() + at, r.data() + at, std::min (256, total - at), nullptr, nullptr, bpm);
        const int idx = firstNonZeroSample (l, 1.0e-4f);
        return idx >= 0 ? (static_cast<double> (idx) * 1000.0 / sr) : -1.0;
    };

    const double onsetFree0 = measureOnsetMs (0, 0.0f, 120.0);
    const double onsetFree50 = measureOnsetMs (0, 50.0f, 120.0);
    const double onset16th = measureOnsetMs (4, 10.0f, 120.0);
    const double onsetQuarter = measureOnsetMs (6, 10.0f, 120.0);
    CHECK ((onsetFree50 - onsetFree0) == Approx (50.0).margin (2.0));
    CHECK ((onset16th - onsetFree0) == Approx (125.0).margin (3.0));
    CHECK ((onsetQuarter - onsetFree0) == Approx (500.0).margin (3.0));

    // Tempo ramp & max pre-delay feedback stability (0.70)
    auto fx = createEffect (EffectType::reverb);
    fx->prepare (sr, 256);
    fx->setParam (mrReverb::mixIndex, 1.0f);
    fx->setParam (mrReverb::syncIndex, 6.0f); // 1/4 note
    fx->setParam (mrReverb::feedbackIndex, 0.70f);
    fx->setParam (mrReverb::followIndex, 0.0f);
    fx->setParam (mrReverb::spaceIndex, 6.0f);

    std::vector<float> l (256, 0.0f), r (256, 0.0f);
    for (int blk = 0; blk < 200; ++blk)
    {
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
        if (blk == 0) l[0] = r[0] = 0.8f;
        const double bpm = 60.0 + static_cast<double> (blk) * 0.6;
        fx->process (l.data(), r.data(), 256, nullptr, nullptr, bpm);
        for (int i = 0; i < 256; ++i)
        {
            REQUIRE (std::isfinite (l[static_cast<size_t> (i)]));
            REQUIRE (std::isfinite (r[static_cast<size_t> (i)]));
            REQUIRE (std::abs (l[static_cast<size_t> (i)]) < 20.0f);
        }
    }
}

TEST_CASE ("Mr Reverb v5.1 frequency behavior: Decay EQ vs Post EQ, bell Q, and input/return filters", "[dsp][mrReverb][reverb]")
{
    constexpr double sr = 48000.0;
    constexpr int total = 48000; // 1.0 s

    auto renderImpulseWith = [&] (const std::function<void (Effect&)>& configure)
    {
        auto fx = createEffect (EffectType::reverb);
        fx->prepare (sr, 512);
        fx->setParam (mrReverb::mixIndex, 1.0f);
        fx->setParam (mrReverb::predelayIndex, 0.0f);
        fx->setParam (mrReverb::dampingIndex, 0.0f);
        fx->setParam (mrReverb::followIndex, 0.0f);
        fx->setParam (mrReverb::spaceIndex, 2.0f);
        configure (*fx);

        std::vector<float> l (static_cast<size_t> (total), 0.0f), r (static_cast<size_t> (total), 0.0f);
        l[0] = r[0] = 1.0f;
        for (int at = 0; at < total; at += 512)
            fx->process (l.data() + at, r.data() + at, std::min (512, total - at), nullptr, nullptr, 120.0);
        return l;
    };

    // 1. Decay EQ high time 25% vs 200% changes late tail energy at 8 kHz dramatically
    const auto decayHiShort = renderImpulseWith ([] (Effect& fx) { fx.setParam (mrReverb::decayHighIndex, 0.25f); });
    const auto decayHiLong  = renderImpulseWith ([] (Effect& fx) { fx.setParam (mrReverb::decayHighIndex, 2.0f); });
    const double lateShortHi = goertzelEnergy (decayHiShort, 24000, 16384, 8000.0, sr);
    const double lateLongHi  = goertzelEnergy (decayHiLong,  24000, 16384, 8000.0, sr);
    CHECK (lateLongHi > lateShortHi * 3.0);

    // 2. Post EQ high shelf cut (-12 dB) attenuates BOTH early onset and late tail immediately
    const auto postNeutral = renderImpulseWith ([] (Effect&) {});
    const auto postHiCut   = renderImpulseWith ([] (Effect& fx) { fx.setParam (mrReverb::postHighIndex, -12.0f); });
    const double earlyNeutralHi = goertzelEnergy (postNeutral, 2000, 8192, 10000.0, sr);
    const double earlyPostCutHi = goertzelEnergy (postHiCut,   2000, 8192, 10000.0, sr);
    CHECK (earlyPostCutHi < earlyNeutralHi * 0.45);

    // 3. Post EQ mid bell +12 dB at 1 kHz boosts 1 kHz and agrees with analytic response
    const auto postBell = renderImpulseWith ([] (Effect& fx)
    {
        fx.setParam (mrReverb::postMidHzIndex, 1000.0f);
        fx.setParam (mrReverb::postMidIndex, 12.0f);
        fx.setParam (mrReverb::postQIndex, 2.0f);
    });
    const double bellBase1k = goertzelEnergy (postNeutral, 4000, 16384, 1000.0, sr);
    const double bellBoost1k = goertzelEnergy (postBell,   4000, 16384, 1000.0, sr);
    CHECK (bellBoost1k > bellBase1k * 2.5);
    CHECK (mrReverb::postEqCombinedMagnitudeDb (1000.0, 150.0f, 0.0f, 1000.0f, 12.0f, 2.0f, 7600.0f, 0.0f, sr) == Approx (12.0).margin (0.05));

    // 4. Input LP at 1 kHz attenuates high frequencies on the wet return
    const auto inputLpCut = renderImpulseWith ([] (Effect& fx) { fx.setParam (mrReverb::inputLPIndex, 1000.0f); });
    const double lpHi = goertzelEnergy (inputLpCut, 2000, 8192, 8000.0, sr);
    CHECK (lpHi < earlyNeutralHi * 0.15);
}

TEST_CASE ("Mr Reverb v5.1 dynamics, stereo width, distance, dry identity, multi-rate and Wet solo safety", "[dsp][mrReverb][reverb]")
{
    constexpr double sr = 48000.0;

    // 1. Mix = 0, Distance = 0 is bit-identical dry identity
    {
        auto fx = createEffect (EffectType::reverb);
        fx->prepare (sr, 256);
        fx->setParam (mrReverb::mixIndex, 0.0f);
        fx->setParam (mrReverb::distanceIndex, 0.0f);
        std::vector<float> l (1024), r (1024);
        for (int i = 0; i < 1024; ++i)
        {
            l[static_cast<size_t> (i)] = 0.4f * std::sin (0.05f * static_cast<float> (i));
            r[static_cast<size_t> (i)] = 0.3f * std::cos (0.07f * static_cast<float> (i));
        }
        auto lDry = l, rDry = r;
        fx->process (l.data(), r.data(), 1024, nullptr, nullptr, 120.0);
        for (int i = 0; i < 1024; ++i)
        {
            CHECK (l[static_cast<size_t> (i)] == lDry[static_cast<size_t> (i)]);
            CHECK (r[static_cast<size_t> (i)] == rDry[static_cast<size_t> (i)]);
        }
    }

    // 2. Width = 0% folds late field to exact mono; Early width = 0% folds early field to exact mono
    {
        auto fx = createEffect (EffectType::reverb);
        fx->prepare (sr, 512);
        fx->setParam (mrReverb::mixIndex, 1.0f);
        fx->setParam (mrReverb::widthIndex, 0.0f);
        fx->setParam (mrReverb::earlyIndex, 0.5f);
        fx->setParam (mrReverb::earlyWidthIndex, 0.0f);
        std::vector<float> l (4096, 0.0f), r (4096, 0.0f);
        l[0] = 1.0f;
        fx->process (l.data(), r.data(), 4096, nullptr, nullptr, 120.0);
        float maxLrDiff = 0.0f;
        for (int i = 0; i < 4096; ++i)
            maxLrDiff = std::max (maxLrDiff, std::abs (l[static_cast<size_t> (i)] - r[static_cast<size_t> (i)]));
        CHECK (maxLrDiff < 1.0e-5f);
    }

    // 3. Self-ducking reduces wet return during active dry input and recovers faster at 50 ms than 900 ms
    {
        auto runDuck = [&] (float duckDepth, float recoverMs)
        {
            auto fx = createEffect (EffectType::reverb);
            fx->prepare (sr, 256);
            fx->setParam (mrReverb::mixIndex, 1.0f);
            fx->setParam (mrReverb::duckIndex, duckDepth);
            fx->setParam (mrReverb::recoverIndex, recoverMs);
            fx->setParam (mrReverb::followIndex, 0.0f);
            fx->setParam (mrReverb::spaceIndex, 3.0f);
            const int total = 24000;
            std::vector<float> l (static_cast<size_t> (total), 0.0f), r (static_cast<size_t> (total), 0.0f);
            for (int i = 0; i < 6000; ++i)
                l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.6f * std::sin (2.0f * static_cast<float> (std::numbers::pi) * 220.0f * static_cast<float> (i) / static_cast<float> (sr));
            float minGr = 0.0f;
            for (int at = 0; at < total; at += 256)
            {
                fx->process (l.data() + at, r.data() + at, std::min (256, total - at), nullptr, nullptr, 120.0);
                minGr = std::min (minGr, fx->gainReductionDb());
            }
            return std::make_pair (l, minGr);
        };

        const auto [noDuck, gr0] = runDuck (0.0f, 250.0f);
        const auto [fastDuck, grFast] = runDuck (0.85f, 50.0f);
        const auto [slowDuck, grSlow] = runDuck (0.85f, 900.0f);
        CHECK (gr0 == Approx (0.0f));
        CHECK (grFast < -6.0f);
        CHECK (grSlow < -6.0f);
        // After dry burst stops at sample 6000, fast recovery blooms higher in 8000..12000 than slow recovery
        CHECK (rmsWindow (fastDuck, 8000, 4000) > rmsWindow (slowDuck, 8000, 4000) * 1.15);
    }

    // 4. Wet solo is transient monitor-only: works when set, clears on reset, fresh export instance never has it
    {
        auto liveFx = createEffect (EffectType::reverb);
        auto exportFx = createEffect (EffectType::reverb);
        liveFx->prepare (sr, 256);
        exportFx->prepare (sr, 256);
        liveFx->setParam (mrReverb::mixIndex, 0.0f);
        exportFx->setParam (mrReverb::mixIndex, 0.0f);

        mrReverb::setWetSolo (*liveFx, true);
        CHECK (mrReverb::isWetSolo (*liveFx));
        CHECK_FALSE (mrReverb::isWetSolo (*exportFx));

        std::vector<float> l1 (4096, 0.0f), r1 (4096, 0.0f);
        l1[0] = r1[0] = 0.8f;
        auto l2 = l1, r2 = r1;
        for (int at = 0; at < 4096; at += 256)
        {
            liveFx->process (l1.data() + at, r1.data() + at, 256, nullptr, nullptr, 120.0);
            exportFx->process (l2.data() + at, r2.data() + at, 256, nullptr, nullptr, 120.0);
        }
        // Live wet solo produces wet tail even at 0% Mix; export produces pure dry
        CHECK (rmsWindow (l1, 1500, 2000) > 1.0e-3);
        CHECK (rmsWindow (l2, 1500, 2000) == Approx (0.0));

        liveFx->reset();
        CHECK_FALSE (mrReverb::isWetSolo (*liveFx));
    }

    // 5. Multi-rate (44.1, 48, 96 kHz) & irregular block sizes with extreme settings stay strictly finite
    for (double testSr : { 44100.0, 48000.0, 96000.0 })
    {
        auto fx = createEffect (EffectType::reverb);
        fx->prepare (testSr, 2048);
        fx->setParam (mrReverb::followIndex, 0.0f);
        fx->setParam (mrReverb::spaceIndex, 8.0f);
        fx->setParam (mrReverb::rateIndex, 1.5f);
        fx->setParam (mrReverb::modIndex, 1.0f);
        fx->setParam (mrReverb::characterIndex, 1.0f);
        fx->setParam (mrReverb::modHzIndex, 5.0f);
        fx->setParam (mrReverb::earlyIndex, 0.5f);
        fx->setParam (mrReverb::attackIndex, 120.0f);
        fx->setParam (mrReverb::decayLowIndex, 1.8f);
        fx->setParam (mrReverb::decayHighIndex, 0.35f);
        fx->setParam (mrReverb::postLowIndex, 6.0f);
        fx->setParam (mrReverb::postMidIndex, -6.0f);
        fx->setParam (mrReverb::postHighIndex, 6.0f);
        fx->setParam (mrReverb::inputHPIndex, 120.0f);
        fx->setParam (mrReverb::inputLPIndex, 14000.0f);
        fx->setParam (mrReverb::diffGainIndex, -18.0f);

        constexpr int blocks[] { 1, 13, 64, 256, 513, 2048 };
        for (int blk : blocks)
        {
            std::vector<float> l (static_cast<size_t> (blk), 0.0f), r (static_cast<size_t> (blk), 0.0f);
            l[0] = 0.5f;
            r[0] = -0.5f;
            fx->process (l.data(), r.data(), blk, nullptr, nullptr, 128.0);
            for (int i = 0; i < blk; ++i)
            {
                REQUIRE (std::isfinite (l[static_cast<size_t> (i)]));
                REQUIRE (std::isfinite (r[static_cast<size_t> (i)]));
            }
        }
        mrReverb::TelemetrySnapshot snap {};
        CHECK (mrReverb::readTelemetry (*fx, snap));
        CHECK (snap.sampleRate == Approx (testSr));
        CHECK (snap.hasAudio);
    }
}
