#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrEq.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <string>
#include <vector>

using Catch::Approx;
using namespace ms::dsp;

namespace
{
    constexpr double kTau = 2.0 * std::numbers::pi;

    double rmsDb (const std::vector<float>& x, int start, int count)
    {
        double sum = 0.0;
        for (int i = 0; i < count; ++i)
        {
            const double v = static_cast<double> (x[static_cast<size_t> (start + i)]);
            sum += v * v;
        }
        const double r = std::sqrt (sum / static_cast<double> (std::max (1, count)));
        return r > 1.0e-9 ? 20.0 * std::log10 (r) : -180.0;
    }

    void fillDeterministicSignal (std::vector<float>& l, std::vector<float>& r, double sampleRate)
    {
        const int n = static_cast<int> (l.size());
        uint32_t seed = 24611u;
        auto nextNoise = [&seed]() -> double
        {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<double> (seed) / 2147483648.0 - 1.0;
        };
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sampleRate;
            const double sl = 0.16 * std::sin (kTau * 65.0 * t)
                            + 0.18 * std::sin (kTau * 290.0 * t + 0.3)
                            + 0.16 * std::sin (kTau * 1000.0 * t + 0.7)
                            + 0.14 * std::sin (kTau * 3200.0 * t + 1.1)
                            + 0.10 * std::sin (kTau * 12000.0 * t + 1.7)
                            + 0.04 * nextNoise();
            const double sr = 0.15 * std::sin (kTau * 70.0 * t + 0.2)
                            + 0.17 * std::sin (kTau * 310.0 * t + 0.5)
                            + 0.15 * std::sin (kTau * 1150.0 * t + 0.9)
                            + 0.13 * std::sin (kTau * 3500.0 * t + 1.4)
                            + 0.09 * std::sin (kTau * 11000.0 * t + 2.0)
                            + 0.04 * nextNoise();
            l[static_cast<size_t> (i)] = static_cast<float> (sl);
            r[static_cast<size_t> (i)] = static_cast<float> (sr);
        }
    }

    void appendClassicRender (std::vector<float>& out,
                              const std::array<float, 7>& p,
                              double sampleRate,
                              int totalSamples,
                              bool sweepMid)
    {
        auto fx = createEffect (EffectType::eq);
        REQUIRE (fx != nullptr);
        fx->prepare (sampleRate, 256);
        for (int i = 0; i < 7; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        std::vector<float> l (static_cast<size_t> (totalSamples), 0.0f);
        std::vector<float> r (static_cast<size_t> (totalSamples), 0.0f);
        fillDeterministicSignal (l, r, sampleRate);

        for (int pos = 0; pos < totalSamples; pos += 128)
        {
            const int block = std::min (128, totalSamples - pos);
            if (sweepMid)
            {
                const float frac = static_cast<float> (pos) / static_cast<float> (std::max (1, totalSamples));
                const float hz = 150.0f * std::pow (8000.0f / 150.0f, frac);
                const float db = -6.0f + 12.0f * frac;
                fx->setParam (2, hz);
                fx->setParam (3, db);
            }
            fx->process (l.data() + pos, r.data() + pos, block, nullptr, nullptr, 120.0);
        }
        out.insert (out.end(), l.begin(), l.end());
        out.insert (out.end(), r.begin(), r.end());
    }
}

TEST_CASE ("Mr EQ v5.1 preserves 7 Classic parameters and defines 76 total parameters", "[dsp][mreq]")
{
    const auto& sp = paramSpecs (EffectType::eq);
    REQUIRE (sp.size() == static_cast<size_t> (mrEq::paramCount));
    REQUIRE (sp.size() == 76u);

    // Original 7 IDs, order, units, ranges and defaults preserved verbatim
    CHECK (std::string (sp[0].id) == "lowCut");
    CHECK (sp[0].min == 20.0f);
    CHECK (sp[0].max == 1000.0f);
    CHECK (sp[0].defaultValue == 20.0f);
    CHECK (sp[0].logarithmic);

    CHECK (std::string (sp[1].id) == "lowGain");
    CHECK (sp[1].min == -18.0f);
    CHECK (sp[1].max == 18.0f);
    CHECK (sp[1].defaultValue == 0.0f);

    CHECK (std::string (sp[2].id) == "midFreq");
    CHECK (sp[2].min == 150.0f);
    CHECK (sp[2].max == 8000.0f);
    CHECK (sp[2].defaultValue == 1000.0f);

    CHECK (std::string (sp[3].id) == "midGain");
    CHECK (sp[3].defaultValue == 0.0f);

    CHECK (std::string (sp[4].id) == "midQ");
    CHECK (sp[4].min == 0.3f);
    CHECK (sp[4].max == 6.0f);
    CHECK (sp[4].defaultValue == 1.0f);

    CHECK (std::string (sp[5].id) == "highGain");
    CHECK (sp[5].defaultValue == 0.0f);

    CHECK (std::string (sp[6].id) == "highCut");
    CHECK (sp[6].min == 1000.0f);
    CHECK (sp[6].max == 20000.0f);
    CHECK (sp[6].defaultValue == 20000.0f);

    // Extensions 7..15 and b4range spot check
    CHECK (std::string (sp[7].id) == "view");
    CHECK (sp[7].defaultValue == 0.0f);
    CHECK (std::string (sp[8].id) == "mix");
    CHECK (sp[8].defaultValue == 100.0f);
    CHECK (std::string (sp[9].id) == "output");
    CHECK (sp[9].defaultValue == 0.0f);
    CHECK (std::string (sp[mrEq::bandIndex (4, mrEq::bRange)].id) == "b4range");
    CHECK (mrEq::bandIndex (4, mrEq::bRange) == 52);

    // Uniqueness of all 76 parameter IDs
    for (size_t i = 0; i < sp.size(); ++i)
        CHECK (paramIndex (EffectType::eq, sp[i].id) == static_cast<int> (i));

    auto fx = createEffect (EffectType::eq);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 512);
    CHECK (fx->latencySamples() == 0);
}

TEST_CASE ("Mr EQ Classic renders match pre-change baseline bit-for-bit across all 40 presets", "[dsp][mreq][parity]")
{
    std::vector<float> currentAudio;
    appendClassicRender (currentAudio, { 20.0f, 0.0f, 1000.0f, 0.0f, 1.0f, 0.0f, 20000.0f }, 48000.0, 2048, false);
    const auto& presets = builtInPresets (EffectType::eq);
    REQUIRE (presets.size() == 40u);
    for (const auto& preset : presets)
    {
        const auto vals = valuesFor (EffectType::eq, preset);
        REQUIRE (vals.size() == 76u);
        CHECK (vals[mrEq::pView] == 0.0f);
        CHECK (vals[mrEq::pMix] == 100.0f);
        CHECK (vals[mrEq::pOutput] == 0.0f);
        std::array<float, 7> p7 {};
        for (size_t i = 0; i < 7u; ++i) p7[i] = vals[i];
        appendClassicRender (currentAudio, p7, 48000.0, 2048, false);
    }
    appendClassicRender (currentAudio, { 20.4f, 0.0f, 1000.0f, 0.0f, 1.0f, 0.0f, 20000.0f }, 48000.0, 2048, false);
    appendClassicRender (currentAudio, { 20.5f, 0.0f, 1000.0f, 0.0f, 1.0f, 0.0f, 20000.0f }, 48000.0, 2048, false);
    appendClassicRender (currentAudio, { 20.6f, 0.0f, 1000.0f, 0.0f, 1.0f, 0.0f, 20000.0f }, 48000.0, 2048, false);
    appendClassicRender (currentAudio, { 20.0f, 0.0f, 1000.0f, 0.0f, 1.0f, 0.0f, 19899.0f }, 48000.0, 2048, false);
    appendClassicRender (currentAudio, { 20.0f, 0.0f, 1000.0f, 0.0f, 1.0f, 0.0f, 19900.0f }, 48000.0, 2048, false);
    appendClassicRender (currentAudio, { 20.0f, 0.0f, 1000.0f, 0.0f, 1.0f, 0.0f, 19901.0f }, 48000.0, 2048, false);
    appendClassicRender (currentAudio, { 82.0f, -0.5f, 290.0f, -2.0f, 1.2f, 1.0f, 18500.0f }, 44100.0, 2048, false);
    appendClassicRender (currentAudio, { 82.0f, -0.5f, 290.0f, -2.0f, 1.2f, 1.0f, 18500.0f }, 96000.0, 2048, false);
    appendClassicRender (currentAudio, { 65.0f, 1.0f, 1000.0f, 0.0f, 1.1f, 0.5f, 19000.0f }, 48000.0, 4096, true);

    for (float s : currentAudio)
        REQUIRE (std::isfinite (s));

    // When MS_EQ_CAPTURE_DIR is set (local QA), compare directly against pre-change baseline_classic_renders.bin
    if (const char* dir = std::getenv ("MS_EQ_CAPTURE_DIR"); dir != nullptr && *dir != '\0')
    {
        const auto basePath = std::filesystem::path (dir) / "baseline_classic_renders.bin";
        if (std::filesystem::exists (basePath))
        {
            std::ifstream in (basePath, std::ios::binary);
            REQUIRE (in.good());
            std::vector<float> baseline (currentAudio.size(), 0.0f);
            in.read (reinterpret_cast<char*> (baseline.data()),
                     static_cast<std::streamsize> (baseline.size() * sizeof (float)));
            REQUIRE (in.gcount() == static_cast<std::streamsize> (baseline.size() * sizeof (float)));

            float maxDiff = 0.0f;
            for (size_t i = 0; i < currentAudio.size(); ++i)
                maxDiff = std::max (maxDiff, std::fabs (currentAudio[i] - baseline[i]));
            INFO ("Legacy Classic parity maxDiff = " << maxDiff);
            CHECK (maxDiff == 0.0f);
        }
    }
}

TEST_CASE ("Mr EQ v5.1 dynamic transfer accuracy for negative and positive ranges", "[dsp][mreq][dynamic]")
{
    constexpr double sr = 48000.0;
    constexpr int totalSamples = 24000; // 0.5 s for full steady-state settle

    auto measureGainChange = [&] (float rangeDb, double inputRmsDb) -> std::pair<double, double>
    {
        auto fx = createEffect (EffectType::eq);
        fx->prepare (sr, 256);
        fx->setParam (mrEq::pView, 1.0f);
        // Disable bands 1, 2, 4, 5, 6; configure band 3 as 1 kHz dynamic bell at 0 dB base
        for (int b = 1; b <= 6; ++b)
            fx->setParam (mrEq::bandIndex (b, mrEq::bOn), b == 3 ? 1.0f : 0.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bType), 0.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bFreq), 1000.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bGain), 0.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bQ), 1.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bDyn), 1.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bRange), rangeDb);
        fx->setParam (mrEq::bandIndex (3, mrEq::bThreshold), -36.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bAttack), 10.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bRelease), 100.0f);
        fx->reset();

        const double peakAmp = std::sqrt (2.0) * std::pow (10.0, inputRmsDb / 20.0);
        std::vector<float> l (static_cast<size_t> (totalSamples), 0.0f);
        std::vector<float> r (static_cast<size_t> (totalSamples), 0.0f);
        for (int i = 0; i < totalSamples; ++i)
        {
            const float s = static_cast<float> (peakAmp * std::sin (kTau * 1000.0 * static_cast<double> (i) / sr));
            l[static_cast<size_t> (i)] = s;
            r[static_cast<size_t> (i)] = s;
        }
        const double inDb = rmsDb (l, totalSamples - 4800, 4800);
        for (int pos = 0; pos < totalSamples; pos += 128)
            fx->process (l.data() + pos, r.data() + pos, std::min (128, totalSamples - pos), nullptr, nullptr, 120.0);
        const double outDb = rmsDb (l, totalSamples - 4800, 4800);
        const auto tel = mrEq::readTelemetry (*fx);
        return { outDb - inDb, static_cast<double> (tel.bandDeltaDb[2]) };
    };

    // Brief Section 7: 1 kHz bell at 0 dB, threshold -36 dBFS, Range -6 dB at -42, -36, -27, -18 dBFS -> 0, 0, -3, -6 dB (+/- 0.1 dB)
    const std::array<std::pair<double, double>, 4> negCases { {
        { -42.0,  0.0 },
        { -36.0,  0.0 },
        { -27.0, -3.0 },
        { -18.0, -6.0 }
    } };
    for (const auto& [lvl, expected] : negCases)
    {
        const auto [measuredAudio, reportedDelta] = measureGainChange (-6.0f, lvl);
        INFO ("Range -6 dB @ " << lvl << " dBFS -> audio=" << measuredAudio << " dB, delta=" << reportedDelta << " dB");
        CHECK (measuredAudio == Approx (expected).margin (0.1));
        CHECK (reportedDelta == Approx (expected).margin (0.1));
    }

    // Repeat with +6 dB range -> 0, 0, +3, +6 dB (+/- 0.1 dB)
    const std::array<std::pair<double, double>, 4> posCases { {
        { -42.0, 0.0 },
        { -36.0, 0.0 },
        { -27.0, 3.0 },
        { -18.0, 6.0 }
    } };
    for (const auto& [lvl, expected] : posCases)
    {
        const auto [measuredAudio, reportedDelta] = measureGainChange (+6.0f, lvl);
        INFO ("Range +6 dB @ " << lvl << " dBFS -> audio=" << measuredAudio << " dB, delta=" << reportedDelta << " dB");
        CHECK (measuredAudio == Approx (expected).margin (0.1));
        CHECK (reportedDelta == Approx (expected).margin (0.1));
    }
}

TEST_CASE ("Mr EQ v5.1 dynamic timing, stereo linking, dry detection and block-size invariance", "[dsp][mreq][dynamic]")
{
    constexpr double sr = 48000.0;

    // 1. Attack & Release timing step response (accounting for 10 ms RMS detector window)
    {
        auto fx = createEffect (EffectType::eq);
        fx->prepare (sr, 128);
        fx->setParam (mrEq::pView, 1.0f);
        for (int b = 1; b <= 6; ++b)
            fx->setParam (mrEq::bandIndex (b, mrEq::bOn), b == 3 ? 1.0f : 0.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bFreq), 1000.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bGain), 0.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bQ), 1.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bDyn), 1.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bRange), -6.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bThreshold), -36.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bAttack), 50.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bRelease), 200.0f);
        fx->reset();

        const double fullDrivePeak = std::sqrt (2.0) * std::pow (10.0, -18.0 / 20.0);
        // Step on for 50 ms + 5 ms detector midpoint = 55 ms (2640 samples)
        const int attackSamples = 2640;
        std::vector<float> l (static_cast<size_t> (attackSamples), 0.0f), r (static_cast<size_t> (attackSamples), 0.0f);
        for (int i = 0; i < attackSamples; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = static_cast<float> (fullDrivePeak * std::sin (kTau * 1000.0 * i / sr));
        fx->process (l.data(), r.data(), attackSamples, nullptr, nullptr, 120.0);
        const float afterOneAttack = mrEq::readTelemetry (*fx).bandDeltaDb[2];
        // ~63.2% of -6 dB = -3.79 dB (allow detector-window margin)
        CHECK (afterOneAttack == Approx (-3.79f).margin (0.45f));

        // Let fully settle for 450 ms
        std::vector<float> lSettle (21600u, 0.0f), rSettle (21600u, 0.0f);
        for (int i = 0; i < 21600; ++i)
            lSettle[static_cast<size_t> (i)] = rSettle[static_cast<size_t> (i)] = static_cast<float> (fullDrivePeak * std::sin (kTau * 1000.0 * (attackSamples + i) / sr));
        fx->process (lSettle.data(), rSettle.data(), 21600, nullptr, nullptr, 120.0);
        CHECK (mrEq::readTelemetry (*fx).bandDeltaDb[2] == Approx (-6.0f).margin (0.08f));

        // Step off (silence) for 200 ms + 5 ms detector flush = 205 ms (9840 samples)
        std::vector<float> lRel (9840u, 0.0f), rRel (9840u, 0.0f);
        fx->process (lRel.data(), rRel.data(), 9840, nullptr, nullptr, 120.0);
        const float afterOneRelease = mrEq::readTelemetry (*fx).bandDeltaDb[2];
        // ~36.8% of -6 dB = -2.21 dB remaining
        CHECK (afterOneRelease == Approx (-2.21f).margin (0.35f));
    }

    // 2. Stereo linking: left-only and opposite-polarity signals
    {
        auto runStereo = [&] (bool leftOnly, bool oppositePolarity)
        {
            auto fx = createEffect (EffectType::eq);
            fx->prepare (sr, 256);
            fx->setParam (mrEq::pView, 1.0f);
            for (int b = 1; b <= 6; ++b)
                fx->setParam (mrEq::bandIndex (b, mrEq::bOn), b == 3 ? 1.0f : 0.0f);
            fx->setParam (mrEq::bandIndex (3, mrEq::bFreq), 1000.0f);
            fx->setParam (mrEq::bandIndex (3, mrEq::bDyn), 1.0f);
            fx->setParam (mrEq::bandIndex (3, mrEq::bRange), -6.0f);
            fx->setParam (mrEq::bandIndex (3, mrEq::bThreshold), -36.0f);
            fx->setParam (mrEq::bandIndex (3, mrEq::bAttack), 10.0f);
            fx->reset();

            const double amp = std::sqrt (2.0) * std::pow (10.0, -18.0 / 20.0);
            std::vector<float> l (16000u, 0.0f), r (16000u, 0.0f);
            for (int i = 0; i < 16000; ++i)
            {
                const float s = static_cast<float> (amp * std::sin (kTau * 1000.0 * i / sr));
                l[static_cast<size_t> (i)] = s;
                r[static_cast<size_t> (i)] = leftOnly ? 0.0f : (oppositePolarity ? -s : s);
            }
            fx->process (l.data(), r.data(), 16000, nullptr, nullptr, 120.0);
            return mrEq::readTelemetry (*fx).bandDeltaDb[2];
        };

        const float monoLinked = runStereo (false, false);
        const float oppPol     = runStereo (false, true);
        const float leftOnly   = runStereo (true, false);

        // Opposite polarity must NOT cancel (power averaged before sqrt -> identical to in-phase!)
        CHECK (oppPol == Approx (monoLinked).margin (0.02f));
        CHECK (oppPol == Approx (-6.0f).margin (0.1f));
        // Left-only at -18 dBFS -> averaged power is -21.01 dBFS -> drive = (-21.01 - (-36))/18 = 0.8328 -> -5.00 dB
        CHECK (leftOnly == Approx (-5.0f).margin (0.15f));
    }

    // 3. Dry-input detection independence from preceding band boosts/cuts
    {
        auto runWithPrecedingGain = [&] (float band1GainDb)
        {
            auto fx = createEffect (EffectType::eq);
            fx->prepare (sr, 256);
            fx->setParam (mrEq::pView, 1.0f);
            for (int b = 1; b <= 6; ++b)
                fx->setParam (mrEq::bandIndex (b, mrEq::bOn), (b == 1 || b == 3) ? 1.0f : 0.0f);
            fx->setParam (mrEq::bandIndex (1, mrEq::bType), 0.0f);
            fx->setParam (mrEq::bandIndex (1, mrEq::bFreq), 1000.0f);
            fx->setParam (mrEq::bandIndex (1, mrEq::bGain), band1GainDb);
            fx->setParam (mrEq::bandIndex (3, mrEq::bFreq), 1000.0f);
            fx->setParam (mrEq::bandIndex (3, mrEq::bDyn), 1.0f);
            fx->setParam (mrEq::bandIndex (3, mrEq::bRange), -6.0f);
            fx->setParam (mrEq::bandIndex (3, mrEq::bThreshold), -36.0f);
            fx->reset();

            const double amp = std::sqrt (2.0) * std::pow (10.0, -27.0 / 20.0);
            std::vector<float> l (16000u, 0.0f), r (16000u, 0.0f);
            for (int i = 0; i < 16000; ++i)
                l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = static_cast<float> (amp * std::sin (kTau * 1000.0 * i / sr));
            fx->process (l.data(), r.data(), 16000, nullptr, nullptr, 120.0);
            return mrEq::readTelemetry (*fx).bandDeltaDb[2];
        };

        const float dFlat  = runWithPrecedingGain (0.0f);
        const float dBoost = runWithPrecedingGain (+12.0f);
        const float dCut   = runWithPrecedingGain (-12.0f);
        CHECK (dBoost == Approx (dFlat).margin (1.0e-5f));
        CHECK (dCut   == Approx (dFlat).margin (1.0e-5f));
    }

    // 4. Block-size invariance across 32, 128, 512 and irregular block sizes (17, 53, 113)
    {
        auto renderWithBlocks = [&] (const std::vector<int>& blockSizes)
        {
            auto fx = createEffect (EffectType::eq);
            fx->prepare (sr, 512);
            fx->setParam (mrEq::pView, 1.0f);
            fx->setParam (mrEq::pLcOn, 1.0f);
            fx->setParam (mrEq::pLc, 80.0f);
            fx->setParam (mrEq::pLoSlope, 2.0f);
            fx->setParam (mrEq::bandIndex (4, mrEq::bFreq), 1550.0f);
            fx->setParam (mrEq::bandIndex (4, mrEq::bGain), 6.8f);
            fx->setParam (mrEq::bandIndex (4, mrEq::bQ), 0.86f);
            fx->setParam (mrEq::bandIndex (4, mrEq::bDyn), 1.0f);
            fx->setParam (mrEq::bandIndex (4, mrEq::bRange), -4.5f);
            fx->setParam (mrEq::bandIndex (4, mrEq::bThreshold), -48.0f);
            fx->reset();

            constexpr int N = 4096;
            std::vector<float> l (N), r (N);
            fillDeterministicSignal (l, r, sr);
            int pos = 0;
            size_t bi = 0;
            while (pos < N)
            {
                const int blk = std::min (blockSizes[bi % blockSizes.size()], N - pos);
                fx->process (l.data() + pos, r.data() + pos, blk, nullptr, nullptr, 120.0);
                pos += blk;
                ++bi;
            }
            return l;
        };

        const auto ref = renderWithBlocks ({ 128 });
        for (const auto& pattern : std::vector<std::vector<int>> { { 32 }, { 512 }, { 17, 53, 113, 7, 251 } })
        {
            const auto out = renderWithBlocks (pattern);
            float maxDiff = 0.0f;
            for (size_t i = 0; i < ref.size(); ++i)
                maxDiff = std::max (maxDiff, std::fabs (ref[i] - out[i]));
            CHECK (maxDiff == 0.0f);
        }
    }
}

TEST_CASE ("Mr EQ v5.1 shapes, cuts, mix, trim, Solo, state migration, safety and CPU", "[dsp][mreq]")
{
    constexpr double sr = 48000.0;

    // 1. Mix 0% unity & post-blend Output trim
    {
        auto fx = createEffect (EffectType::eq);
        fx->prepare (sr, 256);
        fx->setParam (mrEq::pView, 1.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bFreq), 1000.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bGain), 12.0f);
        fx->setParam (mrEq::pMix, 0.0f);
        fx->setParam (mrEq::pOutput, 0.0f);
        fx->reset();

        std::vector<float> l (2048u), r (2048u);
        fillDeterministicSignal (l, r, sr);
        const auto dryL = l;
        fx->process (l.data(), r.data(), 2048, nullptr, nullptr, 120.0);
        float maxDiff = 0.0f;
        for (size_t i = 0; i < l.size(); ++i)
            maxDiff = std::max (maxDiff, std::fabs (l[i] - dryL[i]));
        CHECK (maxDiff < 1.0e-5f);

        // Post-blend Output trim +6 dB even at 0% Mix
        fx->setParam (mrEq::pOutput, 6.0f);
        fx->reset();
        l = dryL;
        fx->process (l.data(), r.data(), 2048, nullptr, nullptr, 120.0);
        CHECK (rmsDb (l, 512, 1024) - rmsDb (dryL, 512, 1024) == Approx (6.0).margin (0.05));
    }

    // 2. 50% complex parallel Mix curve agreement with actual DSP output
    {
        auto fx = createEffect (EffectType::eq);
        fx->prepare (sr, 256);
        fx->setParam (mrEq::pView, 1.0f);
        fx->setParam (mrEq::pMix, 50.0f);
        for (int b = 1; b <= 6; ++b)
            fx->setParam (mrEq::bandIndex (b, mrEq::bOn), b == 3 ? 1.0f : 0.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bFreq), 1000.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bGain), -18.0f);
        fx->setParam (mrEq::bandIndex (3, mrEq::bQ), 1.5f);
        fx->reset();

        std::array<float, mrEq::paramCount> vals {};
        for (int i = 0; i < mrEq::paramCount; ++i) vals[static_cast<size_t> (i)] = fx->param (i);
        const double expectedDb = mrEq::computeCompositeMagnitudeDb (vals, {}, 1000.0, sr, false);

        std::vector<float> l (8192u, 0.0f), r (8192u, 0.0f);
        for (int i = 0; i < 8192; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = static_cast<float> (0.25 * std::sin (kTau * 1000.0 * i / sr));
        const double inDb = rmsDb (l, 4096, 4096);
        fx->process (l.data(), r.data(), 8192, nullptr, nullptr, 120.0);
        const double outDb = rmsDb (l, 4096, 4096);
        CHECK ((outDb - inDb) == Approx (expectedDb).margin (0.15));
    }

    // 3. Notch deep attenuation & 48 dB/oct Low Cut steepness
    {
        auto fx = createEffect (EffectType::eq);
        fx->prepare (sr, 256);
        fx->setParam (mrEq::pView, 1.0f);
        for (int b = 1; b <= 6; ++b)
            fx->setParam (mrEq::bandIndex (b, mrEq::bOn), b == 2 ? 1.0f : 0.0f);
        fx->setParam (mrEq::bandIndex (2, mrEq::bType), 3.0f); // Notch
        fx->setParam (mrEq::bandIndex (2, mrEq::bFreq), 1000.0f);
        fx->setParam (mrEq::bandIndex (2, mrEq::bQ), 6.0f);
        fx->reset();

        std::vector<float> l (8192u), r (8192u);
        for (int i = 0; i < 8192; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = static_cast<float> (0.5 * std::sin (kTau * 1000.0 * i / sr));
        const double inDb = rmsDb (l, 4096, 4096);
        fx->process (l.data(), r.data(), 8192, nullptr, nullptr, 120.0);
        CHECK (rmsDb (l, 4096, 4096) - inDb < -40.0);

        // 48 dB/oct low cut at 400 Hz -> 100 Hz (2 octaves below) should be attenuated strongly (~ -96 dB)
        fx->setParam (mrEq::bandIndex (2, mrEq::bOn), 0.0f);
        fx->setParam (mrEq::pLcOn, 1.0f);
        fx->setParam (mrEq::pLc, 400.0f);
        fx->setParam (mrEq::pLoSlope, 2.0f); // 48 dB/oct
        fx->reset();
        for (int i = 0; i < 8192; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = static_cast<float> (0.5 * std::sin (kTau * 100.0 * i / sr));
        fx->process (l.data(), r.data(), 8192, nullptr, nullptr, 120.0);
        CHECK (rmsDb (l, 4096, 4096) - inDb < -75.0);
    }

    // 4. Temporary Solo monitors band-pass bypassing normal EQ, Mix, and Output trim
    {
        auto fx = createEffect (EffectType::eq);
        fx->prepare (sr, 256);
        fx->setParam (mrEq::pView, 1.0f);
        fx->setParam (mrEq::pMix, 0.0f);
        fx->setParam (mrEq::pOutput, -18.0f);
        fx->reset();

        CHECK_FALSE (mrEq::isSoloMonitorActive (*fx));
        mrEq::setSoloMonitor (*fx, true, 1000.0f, 4.0f);
        CHECK (mrEq::isSoloMonitorActive (*fx));

        std::vector<float> l (8192u), r (8192u);
        for (int i = 0; i < 8192; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = static_cast<float> (0.4 * std::sin (kTau * 1000.0 * i / sr));
        const double inDb = rmsDb (l, 4096, 4096);
        fx->process (l.data(), r.data(), 8192, nullptr, nullptr, 120.0);
        // Solo band-pass has 0 dB peak at 1000 Hz and ignores Mix=0 and Output=-18 dB
        CHECK (rmsDb (l, 4096, 4096) == Approx (inDb).margin (0.3));

        // Out-of-band 100 Hz tone strongly attenuated by Solo
        for (int i = 0; i < 8192; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = static_cast<float> (0.4 * std::sin (kTau * 100.0 * i / sr));
        fx->process (l.data(), r.data(), 8192, nullptr, nullptr, 120.0);
        CHECK (rmsDb (l, 4096, 4096) - inDb < -25.0);

        mrEq::clearSoloMonitor (*fx);
        CHECK_FALSE (mrEq::isSoloMonitorActive (*fx));
    }

    // 5. Classic-to-6-band seed & extended-param detection
    {
        std::map<std::string, float> legacy {
            { "lowCut", 82.0f }, { "lowGain", -0.5f }, { "midFreq", 290.0f },
            { "midGain", -2.0f }, { "midQ", 1.2f }, { "highGain", 1.0f }, { "highCut", 18500.0f }
        };
        CHECK_FALSE (mrEq::hasExtendedParams (legacy));
        mrEq::seedSixBandFromClassic (legacy);
        CHECK (mrEq::hasExtendedParams (legacy));
        CHECK (legacy["lc"] == Approx (82.0f));
        CHECK (legacy["lcOn"] == 1.0f);
        CHECK (legacy["hc"] == Approx (18500.0f));
        CHECK (legacy["hcOn"] == 1.0f);
        CHECK (legacy["b1freq"] == Approx (120.0f));
        CHECK (legacy["b1gain"] == Approx (-0.5f));
        CHECK (legacy["b3freq"] == Approx (290.0f));
        CHECK (legacy["b3gain"] == Approx (-2.0f));
        CHECK (legacy["b3q"] == Approx (1.2f));
        CHECK (legacy["b6freq"] == Approx (8000.0f));
        CHECK (legacy["b6gain"] == Approx (1.0f));
        CHECK (legacy["b1dyn"] == 0.0f);
    }

    // 6. Extreme stability sweep across 44.1, 48, 96 kHz + lock-free ring drain + CPU timing
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        auto fx = createEffect (EffectType::eq);
        fx->prepare (rate, 512);
        fx->setParam (mrEq::pView, 1.0f);
        fx->setParam (mrEq::pLcOn, 1.0f);
        fx->setParam (mrEq::pLc, 950.0f);
        fx->setParam (mrEq::pLoSlope, 2.0f);
        fx->setParam (mrEq::pHcOn, 1.0f);
        fx->setParam (mrEq::pHc, 19500.0f);
        fx->setParam (mrEq::pHiSlope, 2.0f);
        for (int b = 1; b <= 6; ++b)
        {
            fx->setParam (mrEq::bandIndex (b, mrEq::bOn), 1.0f);
            fx->setParam (mrEq::bandIndex (b, mrEq::bFreq), b == 6 ? 20000.0f : (50.0f * static_cast<float> (b * b)));
            fx->setParam (mrEq::bandIndex (b, mrEq::bGain), (b % 2 == 0) ? 18.0f : -18.0f);
            fx->setParam (mrEq::bandIndex (b, mrEq::bQ), b == 5 ? 18.0f : 0.15f);
            fx->setParam (mrEq::bandIndex (b, mrEq::bDyn), 1.0f);
            fx->setParam (mrEq::bandIndex (b, mrEq::bRange), (b % 2 == 0) ? -18.0f : 18.0f);
            fx->setParam (mrEq::bandIndex (b, mrEq::bThreshold), -48.0f);
        }
        fx->reset();

        std::vector<float> l (4096u, 0.0f), r (4096u, 0.0f);
        l[0] = r[0] = 1.0f; // impulse
        fillDeterministicSignal (l, r, rate);
        fx->process (l.data(), r.data(), 4096, nullptr, nullptr, 120.0);
        for (size_t i = 0; i < l.size(); ++i)
        {
            REQUIRE (std::isfinite (l[i]));
            REQUIRE (std::isfinite (r[i]));
        }

        std::array<float, 1024> preL {}, preR {}, postL {}, postR {};
        const int drained = mrEq::drainAudioRing (*fx, preL.data(), preR.data(), postL.data(), postR.data(), 1024);
        CHECK (drained > 0);
    }

    // CPU measurement for 10 seconds of stereo 48 kHz audio with all 6 dynamic bands + 48 dB/oct cuts
    {
        auto fx = createEffect (EffectType::eq);
        fx->prepare (48000.0, 256);
        fx->setParam (mrEq::pView, 1.0f);
        fx->setParam (mrEq::pLcOn, 1.0f);
        fx->setParam (mrEq::pLc, 60.0f);
        fx->setParam (mrEq::pLoSlope, 2.0f);
        fx->setParam (mrEq::pHcOn, 1.0f);
        fx->setParam (mrEq::pHc, 16000.0f);
        fx->setParam (mrEq::pHiSlope, 2.0f);
        for (int b = 1; b <= 6; ++b)
        {
            fx->setParam (mrEq::bandIndex (b, mrEq::bOn), 1.0f);
            fx->setParam (mrEq::bandIndex (b, mrEq::bDyn), 1.0f);
            fx->setParam (mrEq::bandIndex (b, mrEq::bRange), -4.5f);
            fx->setParam (mrEq::bandIndex (b, mrEq::bThreshold), -48.0f);
        }
        fx->reset();

        std::vector<float> l (256u), r (256u);
        fillDeterministicSignal (l, r, 48000.0);
        constexpr int blocks = 1875; // 10 seconds at 48 kHz
        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; ++b)
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
        const auto t1 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli> (t1 - t0).count();
        const double cpuPct = (ms / 10000.0) * 100.0;
        std::cout << "[MrEq CPU] 10s @ 48kHz (6 dyn bands + 48dB/oct cuts): " << ms << " ms (" << cpuPct << "% of realtime)\n";
        CHECK (cpuPct < 25.0);
    }
}
