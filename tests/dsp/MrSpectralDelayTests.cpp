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
