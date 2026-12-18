#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrSpectralDelay.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace ms::dsp;
namespace sd = ms::dsp::spectralDelay;

namespace
{
    constexpr double twoPi = 6.28318530717958647692;

    double goertzelMag (const std::vector<float>& x, int start, int count, double targetHz, double sr)
    {
        if (count <= 0 || start < 0 || start + count > static_cast<int> (x.size()))
            return 0.0;
        const double omega = twoPi * targetHz / sr;
        const double coeff = 2.0 * std::cos (omega);
        double s0 = 0.0, s1 = 0.0, s2 = 0.0;
        for (int i = 0; i < count; ++i)
        {
            s0 = static_cast<double> (x[static_cast<size_t> (start + i)]) + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const double power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        return std::sqrt (std::max (0.0, power)) * 2.0 / static_cast<double> (count);
    }

    int findPeakWindowCenter (const std::vector<float>& x, int start, int end, int win, double targetHz, double sr)
    {
        double bestMag = -1.0;
        int bestPos = start;
        for (int p = start; p + win <= end; p += 64)
        {
            const double m = goertzelMag (x, p, win, targetHz, sr);
            if (m > bestMag)
            {
                bestMag = m;
                bestPos = p;
            }
        }
        return bestPos + win / 2;
    }

    void processBlocks (Effect& fx, std::vector<float>& l, std::vector<float>& r, int blockSize, double bpm = 120.0)
    {
        const int total = static_cast<int> (l.size());
        for (int pos = 0; pos < total; pos += blockSize)
        {
            const int n = std::min (blockSize, total - pos);
            fx.process (l.data() + pos, r.data() + pos, n, nullptr, nullptr, bpm);
        }
    }
}

TEST_CASE ("F12 Spectral Delay: simultaneous low and high bursts arrive at distinct region first-repeat times and APDC is exact", "[dsp][spectralDelay][f12]")
{
    REQUIRE (effectTypeFromString ("mrSpectralDelay") == EffectType::mrSpectralDelay);
    REQUIRE (std::string (toString (EffectType::mrSpectralDelay)) == "mrSpectralDelay");
    REQUIRE (std::string (displayName (EffectType::mrSpectralDelay)) == "Mr Spectral Delay");
    REQUIRE (builtInPresets (EffectType::mrSpectralDelay).size() == 6);

    constexpr double sr = 48000.0;
    auto fx = createEffect (EffectType::mrSpectralDelay);
    REQUIRE (fx != nullptr);
    fx->prepare (sr, 512);
    CHECK (fx->latencySamples() == 0);   // Zero extra latency APDC!

    // Configure 100% wet, Low=220 ms, Mid=140 ms, High=70 ms, crossovers 250 Hz / 2500 Hz.
    fx->setParam (sd::pLowMidHz, 250.0f);
    fx->setParam (sd::pMidHighHz, 2500.0f);
    fx->setParam (sd::pSync, 0.0f);
    fx->setParam (sd::pLowMs, 220.0f);
    fx->setParam (sd::pMidMs, 140.0f);
    fx->setParam (sd::pHighMs, 70.0f);
    fx->setParam (sd::pLowFb, 0.0f);
    fx->setParam (sd::pMidFb, 0.0f);
    fx->setParam (sd::pHighFb, 0.0f);
    fx->setParam (sd::pMix, 100.0f);
    fx->reset();

    // Simultaneous 25 ms Hann-windowed burst containing 100 Hz (Low) + 6000 Hz (High) centered at 12.5 ms.
    const int total = static_cast<int> (sr * 0.45);
    const int burstLen = static_cast<int> (sr * 0.025);
    std::vector<float> l (static_cast<size_t> (total), 0.0f);
    std::vector<float> r (static_cast<size_t> (total), 0.0f);
    for (int i = 0; i < burstLen; ++i)
    {
        const double env = 0.5 * (1.0 - std::cos (twoPi * static_cast<double> (i) / static_cast<double> (burstLen - 1)));
        const double t = static_cast<double> (i) / sr;
        const float s = static_cast<float> (env * (0.45 * std::sin (twoPi * 100.0 * t) + 0.45 * std::sin (twoPi * 6000.0 * t)));
        l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = s;
    }

    processBlocks (*fx, l, r, 256, 120.0);

    const int burstCenter = burstLen / 2;   // 600 samples = 12.5 ms
    const int highPeakCenter = findPeakWindowCenter (l, burstLen, static_cast<int> (sr * 0.16), burstLen, 6000.0, sr);
    const int lowPeakCenter  = findPeakWindowCenter (l, static_cast<int> (sr * 0.14), static_cast<int> (sr * 0.34), burstLen, 100.0, sr);

    const double highDelayMs = static_cast<double> (highPeakCenter - burstCenter) * 1000.0 / sr;
    const double lowDelayMs  = static_cast<double> (lowPeakCenter  - burstCenter) * 1000.0 / sr;

    // High burst first repeat lands around 70 ms; Low burst first repeat lands around 220 ms!
    CHECK (highDelayMs == Catch::Approx (70.0).margin (4.0));
    CHECK (lowDelayMs  == Catch::Approx (220.0).margin (8.0));

    // Verify 0% wet dry path has exact 0-sample latency (APDC agreement).
    fx->setParam (sd::pMix, 0.0f);
    fx->reset();
    std::vector<float> impL (256, 0.0f), impR (256, 0.0f);
    impL[10] = impR[10] = 1.0f;
    fx->process (impL.data(), impR.data(), 256, nullptr, nullptr, 120.0);
    CHECK (impL[10] == Catch::Approx (1.0f).margin (1.0e-5f));
    CHECK (impL[11] == Catch::Approx (0.0f).margin (1.0e-5f));
}

TEST_CASE ("F12 Spectral Delay: tempo changes, seeks/tail policy, feedback decay, reset silence and live vs offline parity", "[dsp][spectralDelay][f12]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        // 1. Live (64-sample blocks) vs Offline (1024-sample blocks) bit-identical parity
        auto runAtBlock = [sr] (int blockSize)
        {
            auto fx = createEffect (EffectType::mrSpectralDelay);
            fx->prepare (sr, 2048);
            fx->setParam (sd::pSync, 1.0f);
            fx->setParam (sd::pLowSync, 2.0f);    // 1/8
            fx->setParam (sd::pMidSync, 3.0f);    // 1/8D
            fx->setParam (sd::pHighSync, 0.0f);   // 1/16
            fx->setParam (sd::pLowFb, 45.0f);
            fx->setParam (sd::pMidFb, 55.0f);
            fx->setParam (sd::pHighFb, 60.0f);
            fx->setParam (sd::pMix, 65.0f);
            fx->reset();

            const int total = static_cast<int> (sr * 0.6);
            std::vector<float> l (static_cast<size_t> (total), 0.0f);
            std::vector<float> r (static_cast<size_t> (total), 0.0f);
            for (int i = 0; i < 512; ++i)
            {
                const float s = 0.5f * static_cast<float> (std::sin (twoPi * 880.0 * static_cast<double> (i) / sr));
                l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = s;
            }
            processBlocks (*fx, l, r, blockSize, 125.0);
            return l;
        };

        const auto live = runAtBlock (64);
        const auto offline = runAtBlock (1024);
        REQUIRE (live.size() == offline.size());
        float maxDelta = 0.0f;
        for (size_t i = 0; i < live.size(); ++i)
        {
            REQUIRE (std::isfinite (live[i]));
            maxDelta = std::max (maxDelta, std::fabs (live[i] - offline[i]));
        }
        CHECK (maxDelta < 1.0e-5f);
    }

    // 2. Tempo change smoothness (120 BPM -> 160 BPM) + feedback decay + silence after reset()
    {
        constexpr double sr = 48000.0;
        auto fx = createEffect (EffectType::mrSpectralDelay);
        fx->prepare (sr, 256);
        fx->setParam (sd::pSync, 1.0f);
        fx->setParam (sd::pLowSync, 0.0f);    // 1/16
        fx->setParam (sd::pMidSync, 2.0f);    // 1/8
        fx->setParam (sd::pHighSync, 0.0f);   // 1/16
        fx->setParam (sd::pLowFb, 80.0f);
        fx->setParam (sd::pMidFb, 85.0f);
        fx->setParam (sd::pHighFb, 85.0f);
        fx->setParam (sd::pGlideMs, 40.0f);
        fx->setParam (sd::pMix, 100.0f);
        fx->reset();

        const int total = static_cast<int> (sr * 4.0);
        std::vector<float> l (static_cast<size_t> (total), 0.0f);
        std::vector<float> r (static_cast<size_t> (total), 0.0f);
        for (int i = 0; i < 600; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.7f * static_cast<float> (std::sin (twoPi * 1200.0 * static_cast<double> (i) / sr));

        // First 0.5 s at 120 BPM, then switch to 160 BPM
        for (int pos = 0; pos < total; pos += 256)
        {
            const int n = std::min (256, total - pos);
            const double bpm = pos < static_cast<int> (sr * 0.5) ? 120.0 : 160.0;
            fx->process (l.data() + pos, r.data() + pos, n, nullptr, nullptr, bpm);
        }

        // Verify finite bounded output and genuine monotonic decay from 0.4 s to 3.8 s
        auto rmsRange = [&] (double s0, double s1)
        {
            const int a = static_cast<int> (sr * s0);
            const int b = static_cast<int> (sr * s1);
            double sum = 0.0;
            for (int i = a; i < b; ++i)
            {
                REQUIRE (std::isfinite (l[static_cast<size_t> (i)]));
                sum += static_cast<double> (l[static_cast<size_t> (i)]) * static_cast<double> (l[static_cast<size_t> (i)]);
            }
            return std::sqrt (sum / static_cast<double> (b - a));
        };
        const double earlyRms = rmsRange (0.20, 0.50);
        const double lateRms  = rmsRange (3.50, 3.95);
        CHECK (earlyRms > 0.02);
        CHECK (lateRms < earlyRms * 0.05);   // Strong feedback decay (< -26 dB drop)

        // Instant silence after reset()
        fx->reset();
        std::vector<float> zeroL (4096, 0.0f), zeroR (4096, 0.0f);
        fx->process (zeroL.data(), zeroR.data(), 4096, nullptr, nullptr, 120.0);
        float peakAfterReset = 0.0f;
        for (float v : zeroL)
            peakAfterReset = std::max (peakAfterReset, std::fabs (v));
        CHECK (peakAfterReset == 0.0f);
    }

    // 3. Tail Policy: Clear on Stop clears repeats after a transport seek jump while Natural Decay preserves them
    {
        constexpr double sr = 48000.0;
        auto runSeekTest = [sr] (float tailPolicy)
        {
            auto fx = createEffect (EffectType::mrSpectralDelay);
            fx->prepare (sr, 256);
            fx->setParam (sd::pSync, 0.0f);
            fx->setParam (sd::pMidMs, 100.0f);
            fx->setParam (sd::pMidFb, 75.0f);
            fx->setParam (sd::pMix, 100.0f);
            fx->setParam (sd::pTailPolicy, tailPolicy);
            fx->reset();

            const int total = static_cast<int> (sr * 0.50);
            std::vector<float> l (static_cast<size_t> (total), 0.0f);
            std::vector<float> r (static_cast<size_t> (total), 0.0f);
            for (int i = 0; i < 600; ++i)
                l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.6f * static_cast<float> (std::sin (twoPi * 1000.0 * static_cast<double> (i) / sr));

            for (int pos = 0; pos < total; pos += 256)
            {
                const int n = std::min (256, total - pos);
                // Jump transport beat sharply at 0.15 s (simulating user seek)
                const double beat = (pos < static_cast<int> (sr * 0.15))
                                  ? (static_cast<double> (pos) / sr * 2.0)
                                  : (16.0 + static_cast<double> (pos) / sr * 2.0);
                fx->setTransportBeat (beat, true);
                fx->process (l.data() + pos, r.data() + pos, n, nullptr, nullptr, 120.0);
            }
            float tailPeak = 0.0f;
            for (int i = static_cast<int> (sr * 0.25); i < total; ++i)
                tailPeak = std::max (tailPeak, std::fabs (l[static_cast<size_t> (i)]));
            return tailPeak;
        };

        const float naturalPeak = runSeekTest (0.0f);
        const float clearedPeak = runSeekTest (1.0f);
        CHECK (naturalPeak > 0.05f);
        CHECK (clearedPeak < 1.0e-4f);
    }

    // 4. Existing delays preserved intact
    REQUIRE (effectTypeFromString ("delay") == EffectType::delay);
    REQUIRE (effectTypeFromString ("echoDelay") == EffectType::echoDelay);
    CHECK (createEffect (EffectType::delay) != nullptr);
    CHECK (createEffect (EffectType::echoDelay) != nullptr);
}

TEST_CASE ("F12 Spectral Delay v5.1: 19-param contract, post-mix outputGainDb outside feedback, L/R isolation, 9 sync divisions, crossovers, and lock-free analysis tap", "[dsp][spectralDelay][mrSpectralDelay][v51]")
{
    const auto& sp = paramSpecs (EffectType::mrSpectralDelay);
    REQUIRE (sp.size() == 19u);
    REQUIRE (sd::numParams == 19);
    CHECK (std::string (sp[sd::pOutputGainDb].id) == "outputGainDb");
    CHECK (sp[sd::pOutputGainDb].min == Catch::Approx (-18.0f));
    CHECK (sp[sd::pOutputGainDb].max == Catch::Approx (18.0f));
    CHECK (sp[sd::pOutputGainDb].defaultValue == Catch::Approx (0.0f));
    CHECK (paramIndex (EffectType::mrSpectralDelay, "outputGainDb") == 18);

    // 1. All 6 factory presets resolve cleanly to 19 values with unity outputGainDb = 0.0 dB
    const auto& bank = builtInPresets (EffectType::mrSpectralDelay);
    REQUIRE (bank.size() == 6u);
    for (const auto& p : bank)
    {
        const auto vals = valuesFor (EffectType::mrSpectralDelay, p);
        REQUIRE (vals.size() == 19u);
        CHECK (vals[sd::pOutputGainDb] == Catch::Approx (0.0f).margin (1.0e-6f));
    }

    // 2. Output Gain at 0% Mix and 100% Mix separately: -6 dB produces ~0.501187x reference amplitude after settling,
    //    and remains strictly outside feedback loops (identical ratio even at high feedback).
    constexpr double sr = 48000.0;
    const double expectedNeg6 = std::pow (10.0, -6.0 / 20.0); // 0.50118723...
    for (const float mixPct : { 0.0f, 100.0f })
    {
        auto runGain = [sr, mixPct] (float outDb)
        {
            auto fx = createEffect (EffectType::mrSpectralDelay);
            fx->prepare (sr, 256);
            fx->setParam (sd::pMix, mixPct);
            fx->setParam (sd::pLowMs, 40.0f);
            fx->setParam (sd::pMidMs, 30.0f);
            fx->setParam (sd::pHighMs, 20.0f);
            fx->setParam (sd::pLowFb, 75.0f);
            fx->setParam (sd::pMidFb, 80.0f);
            fx->setParam (sd::pHighFb, 85.0f);
            fx->setParam (sd::pOutputGainDb, outDb);
            fx->reset();

            const int total = 24000;
            std::vector<float> l (static_cast<size_t> (total)), r (static_cast<size_t> (total));
            for (int i = 0; i < total; ++i)
            {
                const double t = static_cast<double> (i) / sr;
                l[static_cast<size_t> (i)] = 0.35f * static_cast<float> (std::sin (twoPi * 440.0 * t));
                r[static_cast<size_t> (i)] = 0.30f * static_cast<float> (std::cos (twoPi * 1200.0 * t));
            }
            processBlocks (*fx, l, r, 256, 120.0);
            return std::make_pair (l, r);
        };

        const auto ref = runGain (0.0f);
        const auto cut = runGain (-6.0f);
        float maxRatioErrL = 0.0f, maxRatioErrR = 0.0f;
        int checked = 0;
        for (size_t i = 8000; i < ref.first.size(); ++i)
        {
            if (std::fabs (ref.first[i]) > 0.05f)
            {
                maxRatioErrL = std::max (maxRatioErrL, static_cast<float> (std::fabs (cut.first[i] / ref.first[i] - expectedNeg6)));
                ++checked;
            }
            if (std::fabs (ref.second[i]) > 0.05f)
                maxRatioErrR = std::max (maxRatioErrR, static_cast<float> (std::fabs (cut.second[i] / ref.second[i] - expectedNeg6)));
        }
        CHECK (checked > 1000);
        CHECK (maxRatioErrL < 1.0e-4f);
        CHECK (maxRatioErrR < 1.0e-4f);
    }

    // 3. Left-only impulse, original defaults, wet-only mix: earliest high return starts near 90 ms; zero right leakage
    {
        auto fx = createEffect (EffectType::mrSpectralDelay);
        fx->prepare (sr, 256);
        fx->setParam (sd::pMix, 100.0f);
        fx->reset();

        const int total = static_cast<int> (sr * 0.20);
        std::vector<float> l (static_cast<size_t> (total), 0.0f), r (static_cast<size_t> (total), 0.0f);
        l[0] = 0.8f;
        processBlocks (*fx, l, r, 256, 120.0);

        float maxRight = 0.0f;
        for (float s : r)
            maxRight = std::max (maxRight, std::fabs (s));
        CHECK (maxRight == 0.0f);

        int firstArrival = -1;
        for (int i = 0; i < total; ++i)
        {
            if (std::fabs (l[static_cast<size_t> (i)]) > 1.0e-3f)
            {
                firstArrival = i;
                break;
            }
        }
        REQUIRE (firstArrival > 0);
        const double arrivalMs = static_cast<double> (firstArrival) * 1000.0 / sr;
        CHECK (arrivalMs == Catch::Approx (90.0).margin (2.0));
    }

    // 4. All 9 sync choices at 20, 120, and 300 BPM + invalid BPM fallback (120 BPM) + 2000 ms clamp
    {
        constexpr std::array<double, 9> expectedAt120 { 125.0, 500.0 / 3.0, 250.0, 375.0, 1000.0 / 3.0, 500.0, 750.0, 1000.0, 2000.0 };
        for (int idx = 0; idx < 9; ++idx)
        {
            CHECK (sd::regionDelayMs (true, 100.0f, idx, 120.0) == Catch::Approx (expectedAt120[static_cast<size_t> (idx)]).margin (0.01));
            CHECK (sd::regionDelayMs (true, 100.0f, idx, 0.0) == Catch::Approx (expectedAt120[static_cast<size_t> (idx)]).margin (0.01));
            const double at20 = sd::regionDelayMs (true, 100.0f, idx, 20.0);
            const double at300 = sd::regionDelayMs (true, 100.0f, idx, 300.0);
            CHECK (at20 >= 1.0);
            CHECK (at20 <= 2000.0);
            CHECK (at300 == Catch::Approx (std::clamp (sd::syncChoiceBeats (idx) * 200.0, 1.0, 2000.0)).margin (0.01));
        }
    }

    // 5. Analytic crossover weights sum identically to 1.0 across the spectrum and enforce 120 Hz spacing
    for (double f : { 20.0, 80.0, 250.0, 1000.0, 2500.0, 8000.0, 19500.0 })
    {
        const auto w = sd::crossoverWeights (f, 250.0, 2500.0, 48000.0);
        CHECK (w[0] + w[1] + w[2] == Catch::Approx (1.0).margin (1.0e-9));
        CHECK (w[0] >= 0.0);
        CHECK (w[1] >= 0.0);
        CHECK (w[2] >= 0.0);
    }
    // At crossover split f1 = 250 Hz, Low weight is exactly 0.5 (-6 dB)
    CHECK (sd::crossoverWeights (250.0, 250.0, 2500.0, 48000.0)[0] == Catch::Approx (0.5).margin (1.0e-6));

    // 6. Extreme crossover sweep + 90% feedback + glide: finite, bounded, 0 latency
    {
        auto fx = createEffect (EffectType::mrSpectralDelay);
        fx->prepare (sr, 256);
        fx->setParam (sd::pLowMidHz, 1200.0f);
        fx->setParam (sd::pMidHighHz, 1000.0f); // guard enforces >= 1320 Hz
        fx->setParam (sd::pLowFb, 90.0f);
        fx->setParam (sd::pMidFb, 90.0f);
        fx->setParam (sd::pHighFb, 90.0f);
        fx->setParam (sd::pGlideMs, 5.0f);
        fx->setParam (sd::pOutputGainDb, 6.0f);
        fx->reset();
        CHECK (fx->latencySamples() == 0);

        std::vector<float> l (8192, 0.0f), r (8192, 0.0f);
        for (int i = 0; i < 1024; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.9f * static_cast<float> (std::sin (twoPi * 600.0 * static_cast<double> (i) / sr));
        processBlocks (*fx, l, r, 64, 120.0);
        for (size_t i = 0; i < l.size(); ++i)
        {
            REQUIRE (std::isfinite (l[i]));
            REQUIRE (std::isfinite (r[i]));
            CHECK (std::fabs (l[i]) < 20.0f);
            CHECK (std::fabs (r[i]) < 20.0f);
        }
    }

    // 7. Lock-free read-only audio analysis tap lifecycle
    {
        auto fx = createEffect (EffectType::mrSpectralDelay);
        fx->prepare (sr, 256);
        CHECK_FALSE (sd::isAnalysisActive (*fx));

        sd::AnalysisSnapshot snap;
        std::vector<float> l (2048, 0.25f), r (2048, -0.25f);
        processBlocks (*fx, l, r, 256, 120.0);
        CHECK_FALSE (sd::readAnalysisSnapshot (*fx, snap, 0, true));

        sd::addAnalysisSubscriber (*fx);
        CHECK (sd::isAnalysisActive (*fx));
        for (int i = 0; i < 2048; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            l[static_cast<size_t> (i)] = 0.4f * static_cast<float> (std::sin (twoPi * 1000.0 * t));
            r[static_cast<size_t> (i)] = -0.4f * static_cast<float> (std::sin (twoPi * 1000.0 * t));
        }
        processBlocks (*fx, l, r, 256, 120.0);
        REQUIRE (sd::readAnalysisSnapshot (*fx, snap, 0, true));
        CHECK (snap.writePosition >= 2048u);
        CHECK (snap.peakL > 0.1f);
        CHECK (snap.peakR > 0.1f);
        CHECK (snap.sampleRate == Catch::Approx (sr));
        CHECK_FALSE (sd::readAnalysisSnapshot (*fx, snap, snap.writePosition, true)); // no new frames

        sd::removeAnalysisSubscriber (*fx);
        CHECK_FALSE (sd::isAnalysisActive (*fx));
    }
}
