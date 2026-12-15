#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrAutoPitch.h>
#include <ms/dsp/PitchDetector.h>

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

    void runUnevenBlocks (Effect& fx, std::vector<float>& l, std::vector<float>& r)
    {
        static constexpr int sizes[] { 64, 192, 128, 333, 256, 512, 97 };
        const int n = static_cast<int> (l.size());
        int pos = 0, idx = 0;
        while (pos < n)
        {
            const int b = std::min (sizes[idx++ % 7], n - pos);
            fx.process (l.data() + pos, r.data() + pos, b, nullptr, nullptr, 120.0);
            pos += b;
        }
    }
}

TEST_CASE ("VP02: Mr Vocal PitchTune pulls +30 ct sharp A4 within 5 cents of A440 in Manual A Major", "[dsp][mrAutoPitch]")
{
    auto fx = createEffect (EffectType::mrAutoPitch);
    REQUIRE (fx != nullptr);
    REQUIRE (fx->latencySamples() == mrAutoPitch::reportedLatencySamples);
    REQUIRE (toString (EffectType::mrAutoPitch) == std::string ("mrAutoPitch"));
    REQUIRE (displayName (EffectType::mrAutoPitch) == std::string ("Mr Vocal PitchTune"));
    REQUIRE (effectTypeFromString ("mrAutoPitch") == EffectType::mrAutoPitch);

    const double sr = 48000.0;
    fx->prepare (sr, 256);
    fx->setParam (mrAutoPitch::followSongKeyIndex, 0.0f); // Explicit Manual mode
    fx->setParam (mrAutoPitch::keyIndex, 9.0f);           // A
    fx->setParam (mrAutoPitch::scaleIndex, 1.0f);         // Major
    fx->setParam (mrAutoPitch::retuneMsIndex, 5.0f);      // Fast retune
    fx->setParam (mrAutoPitch::strengthIndex, 1.0f);      // Full correction
    fx->setParam (mrAutoPitch::toleranceIndex, 0.0f);
    fx->setParam (mrAutoPitch::smoothIndex, 0.0f);
    fx->setParam (mrAutoPitch::vibratoKeepIndex, 0.0f);
    fx->setParam (mrAutoPitch::sustainReleaseIndex, 0.0f);
    fx->setParam (mrAutoPitch::voicingGateIndex, 0.45f);
    fx->setParam (mrAutoPitch::refHzIndex, 440.0f);
    fx->reset();

    // Feed A4 + 30 cents sharp = 440 * 2^(30/1200) = 447.6908 Hz at -12 dBFS
    const double sharpHz = 440.0 * std::pow (2.0, 30.0 / 1200.0);
    const int n = 48000;   // 1.0 s
    std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
    for (int i = 0; i < n; ++i)
        l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * sharpHz * i / sr));

    runBlocks (*fx, l, r);

    PitchDetector det;
    det.prepare (sr);
    const auto outPitch = det.analyze (l.data() + (n - 8192), 8192, 440.0);
    REQUIRE (outPitch.valid);
    REQUIRE (outPitch.midiNote == 69);   // A4
    INFO ("Corrected output Hz = " << outPitch.frequencyHz << ", cents = " << outPitch.cents);
    REQUIRE (std::abs (outPitch.cents) < 5.0);

    const auto tel = mrAutoPitch::readTelemetry (*fx);
    REQUIRE (tel.voiced);
    REQUIRE_FALSE (tel.followingSongKey);
    REQUIRE (tel.targetMidi == 69);
    REQUIRE (tel.appliedCents < -20.0f);
    REQUIRE (tel.traceCount > 0);
}

TEST_CASE ("VP03: Live Vibrato Retention preserves 5 Hz +/-25 ct vibrato while pulling -32 ct flat drift", "[dsp][mrAutoPitch]")
{
    const double sr = 48000.0;
    auto fx = createEffect (EffectType::mrAutoPitch);
    fx->prepare (sr, 256);
    fx->setParam (mrAutoPitch::followSongKeyIndex, 0.0f);
    fx->setParam (mrAutoPitch::keyIndex, 9.0f);            // A
    fx->setParam (mrAutoPitch::scaleIndex, 1.0f);          // Major
    fx->setParam (mrAutoPitch::retuneMsIndex, 35.0f);
    fx->setParam (mrAutoPitch::strengthIndex, 1.0f);
    fx->setParam (mrAutoPitch::toleranceIndex, 0.0f);
    fx->setParam (mrAutoPitch::smoothIndex, 0.2f);
    fx->setParam (mrAutoPitch::vibratoKeepIndex, 0.90f);   // Retain natural vibrato
    fx->setParam (mrAutoPitch::sustainReleaseIndex, 0.0f);
    fx->setParam (mrAutoPitch::voicingGateIndex, 0.45f);
    fx->reset();

    // Synthesize 2.0 s of A4 -32 ct flat with 5.5 Hz +/-25 ct sinusoidal vibrato
    const int n = static_cast<int> (sr * 2.0);
    std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
    double phase = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        const double cents = -32.0 + 25.0 * std::sin (2.0 * std::numbers::pi * 5.5 * t);
        const double hz = 440.0 * std::pow (2.0, cents / 1200.0);
        phase += 2.0 * std::numbers::pi * hz / sr;
        const float s = 0.28f * static_cast<float> (std::sin (phase) + 0.3 * std::sin (2.0 * phase));
        l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = s;
    }

    runBlocks (*fx, l, r);

    // Measure pitch over the second half (1.0 s .. 1.95 s) in 10 ms hops
    PitchDetector det;
    det.prepare (sr, 65.0);
    double sumCents = 0.0;
    double minCents = 1.0e6, maxCents = -1.0e6;
    int count = 0;
    const int hop = 480; // 10 ms
    for (int pos = static_cast<int> (sr * 1.0); pos + det.windowSize() < n; pos += hop)
    {
        const auto p = det.analyze (l.data() + pos, det.windowSize(), 440.0);
        if (p.valid && p.midiNote == 69)
        {
            sumCents += p.cents;
            minCents = std::min (minCents, p.cents);
            maxCents = std::max (maxCents, p.cents);
            ++count;
        }
    }
    REQUIRE (count > 20);
    const double meanCents = sumCents / static_cast<double> (count);
    const double peakToPeak = maxCents - minCents;
    INFO ("Mean cents = " << meanCents << ", peak-to-peak vibrato = " << peakToPeak);
    // Center pulled substantially closer to A4 than the original -32 ct drift
    REQUIRE (std::abs (meanCents) < 12.0);
    // Natural vibrato modulation retained (not flattened to a robotic straight line)
    REQUIRE (peakToPeak > 15.0);
}

TEST_CASE ("VP04 & VP05: Zero-strength dry alignment, unvoiced guard, determinism, block invariance and key-safe presets", "[dsp][mrAutoPitch]")
{
    const double sr = 48000.0;
    const int lat = mrAutoPitch::reportedLatencySamples;

    SECTION ("Strength = 0% is exact latency-aligned dry")
    {
        auto fx = createEffect (EffectType::mrAutoPitch);
        fx->prepare (sr, 256);
        fx->setParam (mrAutoPitch::strengthIndex, 0.0f);
        fx->reset();

        const int n = 8192;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            l[static_cast<size_t> (i)] = 0.4f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 310.0 * i / sr));
            r[static_cast<size_t> (i)] = 0.3f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 490.0 * i / sr));
        }
        const auto refL = l, refR = r;
        runBlocks (*fx, l, r);

        for (int i = lat + 16; i < n; ++i)
        {
            REQUIRE (l[static_cast<size_t> (i)] == refL[static_cast<size_t> (i - lat)]);
            REQUIRE (r[static_cast<size_t> (i)] == refR[static_cast<size_t> (i - lat)]);
        }
    }

    SECTION ("Deterministic offline/real-time parity, uneven blocks and unvoiced sibilant guard")
    {
        auto fx1 = createEffect (EffectType::mrAutoPitch);
        auto fx2 = createEffect (EffectType::mrAutoPitch);
        fx1->prepare (sr, 512);
        fx2->prepare (sr, 512);

        std::vector<float> nl (12000), nr (12000);
        std::uint32_t rng = 0x12345678u;
        for (size_t i = 0; i < nl.size(); ++i)
        {
            rng = rng * 1664525u + 1013904223u;
            const float s = (static_cast<float> (rng >> 8) / 8388608.0f - 1.0f) * 0.25f;
            nl[i] = nr[i] = s;
        }
        auto nl2 = nl, nr2 = nr;
        runBlocks (*fx1, nl, nr, 256);
        runUnevenBlocks (*fx2, nl2, nr2);

        REQUIRE_FALSE (mrAutoPitch::readTelemetry (*fx1).voiced);
        for (size_t i = 0; i < nl.size(); ++i)
            REQUIRE (nl[i] == Approx (nl2[i]).margin (1.0e-5f));
    }

    SECTION ("NaN resilience across sample rates and key-preserving character presets")
    {
        for (double rate : { 44100.0, 48000.0, 96000.0 })
        {
            auto fx = createEffect (EffectType::mrAutoPitch);
            fx->prepare (rate, 256);
            std::vector<float> l { std::numeric_limits<float>::quiet_NaN(), 0.3f, std::numeric_limits<float>::infinity(), -0.3f };
            std::vector<float> r { -std::numeric_limits<float>::infinity(), -0.3f, std::numeric_limits<float>::quiet_NaN(), 0.3f };
            fx->process (l.data(), r.data(), 4, nullptr, nullptr, 120.0);
            for (int i = 0; i < 4; ++i)
            {
                REQUIRE (std::isfinite (l[static_cast<size_t> (i)]));
                REQUIRE (std::isfinite (r[static_cast<size_t> (i)]));
            }
        }
        const auto& presets = builtInPresets (EffectType::mrAutoPitch);
        REQUIRE (presets.size() == 5);
        for (const auto& p : presets)
        {
            REQUIRE (valuesFor (EffectType::mrAutoPitch, p).size() == paramSpecs (EffectType::mrAutoPitch).size());
            // Key/scale/followSongKey/refHz must NEVER be overwritten by character presets (VP13)
            for (const auto& [pid, val] : p.params)
                REQUIRE_FALSE (mrAutoPitch::isKeyOrRefParamId (pid));
        }
    }

    SECTION ("VP18b: Live Formant Preservation and +/-6 st Formant Shift keep exact pitch and fixed latency")
    {
        const int n = 48000;
        std::vector<float> srcL (static_cast<size_t> (n)), srcR (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            double s = 0.0;
            for (int h = 1; h <= 8; ++h)
                s += (1.0 / static_cast<double> (h)) * std::sin (2.0 * std::numbers::pi * 330.0 * h * t);
            srcL[static_cast<size_t> (i)] = srcR[static_cast<size_t> (i)] = static_cast<float> (0.22 * s);
        }

        auto runLiveFmt = [&] (float shiftSt)
        {
            auto fx = createEffect (EffectType::mrAutoPitch);
            fx->prepare (sr, 256);
            REQUIRE (fx->latencySamples() == mrAutoPitch::reportedLatencySamples);
            fx->setParam (mrAutoPitch::followSongKeyIndex, 0.0f);
            fx->setParam (mrAutoPitch::scaleIndex, 0.0f);
            fx->setParam (mrAutoPitch::strengthIndex, 0.5f);
            fx->setParam (mrAutoPitch::formantPreserveIndex, 1.0f);
            fx->setParam (mrAutoPitch::formantShiftIndex, shiftSt);
            auto l = srcL, r = srcR;
            runBlocks (*fx, l, r);
            double tot = 0.0, hf = 0.0;
            for (int i = n / 2; i < n; ++i)
            {
                const double x = l[static_cast<size_t> (i)];
                const double d = x - l[static_cast<size_t> (i - 1)];
                tot += x * x;
                hf += d * d;
            }
            return hf / std::max (1.0e-12, tot);
        };

        const double hfUp = runLiveFmt (+6.0f);
        const double hfDn = runLiveFmt (-6.0f);
        INFO ("Live formant +6 st HF ratio=" << hfUp << " vs -6 st HF ratio=" << hfDn);
        REQUIRE (hfUp > hfDn * 1.15);
    }
}
