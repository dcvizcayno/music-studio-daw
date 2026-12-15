#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <ms/dsp/DeReverb.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace ms::dsp::deReverb;

namespace
{
    constexpr double kTwoPi = 6.28318530717958647692;

    float rmsDb (const std::vector<float>& x, int s0, int s1)
    {
        s0 = std::clamp (s0, 0, static_cast<int> (x.size()));
        s1 = std::clamp (s1, s0, static_cast<int> (x.size()));
        if (s1 <= s0)
            return -120.0f;
        double sumSq = 0.0;
        for (int i = s0; i < s1; ++i)
            sumSq += static_cast<double> (x[static_cast<size_t> (i)]) * static_cast<double> (x[static_cast<size_t> (i)]);
        const double rms = std::sqrt (sumSq / static_cast<double> (s1 - s0));
        return static_cast<float> (20.0 * std::log10 (rms + 1.0e-12));
    }

    /** Synthesizes a known dry 3-syllable vocal phrase + optional soft consonant + optional known room tail. */
    void makePhraseFixture (double sr,
                            float rt60Sec,
                            std::vector<float>& outDryL,
                            std::vector<float>& outWetL,
                            std::vector<float>& outWetR)
    {
        const int n = static_cast<int> (std::llround (sr * 3.0));
        outDryL.assign (static_cast<size_t> (n), 0.0f);

        // Three distinct voiced syllables at 0.15..0.30s, 1.05..1.20s, 1.95..2.10s
        const double starts[] { 0.15, 1.05, 1.95 };
        for (double st : starts)
        {
            const int s0 = static_cast<int> (st * sr);
            const int len = static_cast<int> (0.14 * sr);
            for (int i = 0; i < len && s0 + i < n; ++i)
            {
                const double t = static_cast<double> (i) / sr;
                const double env = std::sin (3.1415926535 * static_cast<double> (i) / static_cast<double> (len));
                const double v = env * (0.45 * std::sin (kTwoPi * 240.0 * t)
                                      + 0.28 * std::sin (kTwoPi * 480.0 * t)
                                      + 0.16 * std::sin (kTwoPi * 960.0 * t)
                                      + 0.09 * std::sin (kTwoPi * 1920.0 * t));
                outDryL[static_cast<size_t> (s0 + i)] = static_cast<float> (v);
            }
        }

        outWetL = outDryL;
        outWetR = outDryL;
        if (rt60Sec <= 0.01f)
            return;

        // Add deterministic exponentially decaying diffuse room tail after each syllable (RT60 = rt60Sec)
        std::uint32_t rng = 0xD38E7E8Bu;
        auto nextNoise = [&rng]() -> float
        {
            rng = rng * 1664525u + 1013904223u;
            return (static_cast<float> ((rng >> 8) & 0xFFFFu) / 32768.0f) - 1.0f;
        };

        // Build a short 0.65 s room IR starting at 28 ms (late reflections) with known RT60
        const int irStart = static_cast<int> (0.028 * sr);
        const int irLen = static_cast<int> (0.65 * sr);
        std::vector<float> irL (static_cast<size_t> (irLen), 0.0f);
        std::vector<float> irR (static_cast<size_t> (irLen), 0.0f);
        for (int i = irStart; i < irLen; ++i)
        {
            const double t = static_cast<double> (i - irStart) / sr;
            const double env = 0.012 * std::exp (-6.9077552789 * t / static_cast<double> (rt60Sec));
            // Gentle dense reflections + modal coloration
            const double nL = nextNoise();
            const double nR = nextNoise();
            irL[static_cast<size_t> (i)] = static_cast<float> (env * (0.55 * nL + 0.45 * std::sin (kTwoPi * 480.0 * t)));
            irR[static_cast<size_t> (i)] = static_cast<float> (env * (0.55 * nR + 0.45 * std::sin (kTwoPi * 480.0 * t)));
        }

        // Sparse-tap convolution (every 8th tap scaled cleanly) for fast deterministic room tail
        for (int s = 0; s < n; ++s)
        {
            const float x = outDryL[static_cast<size_t> (s)];
            if (std::abs (x) < 1.0e-5f)
                continue;
            for (int k = irStart; k < irLen && s + k < n; k += 16)
            {
                outWetL[static_cast<size_t> (s + k)] += x * irL[static_cast<size_t> (k)] * 2.5f;
                outWetR[static_cast<size_t> (s + k)] += x * irR[static_cast<size_t> (k)] * 2.5f;
            }
        }
    }
}

TEST_CASE ("F04 Mr DeReverb - estimates room decay, reduces late tail, preserves direct sound, exact removed complement", "[f04][dereverb][dsp]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        std::vector<float> dryL, wetL, wetR;
        makePhraseFixture (sr, 0.70f, dryL, wetL, wetR);
        const int n = static_cast<int> (wetL.size());

        std::vector<float> procL (static_cast<size_t> (n), 0.0f);
        std::vector<float> procR (static_cast<size_t> (n), 0.0f);
        std::vector<float> remL  (static_cast<size_t> (n), 0.0f);
        std::vector<float> remR  (static_cast<size_t> (n), 0.0f);

        Request req;
        req.reduction = 0.80f;
        req.dryBlend  = 0.0f;
        req.removedOnly = false;

        const auto rep = process ({ wetL.data(), wetR.data() }, { procL.data(), procR.data() }, n, sr, req);
        REQUIRE (rep.ok);
        CHECK_FALSE (rep.estimate.isDryOrUncertain);
        CHECK (rep.estimate.estimatedRt60Sec >= 0.25f);
        CHECK (rep.estimate.estimatedRt60Sec <= 1.80f);
        CHECK (rep.effectiveReduction > 0.35f);

        // Measure direct syllable energy vs late room tail energy (0.40..0.85 s after syllable 1)
        const int dir0 = static_cast<int> (0.16 * sr);
        const int dir1 = static_cast<int> (0.28 * sr);
        const int tail0 = static_cast<int> (0.42 * sr);
        const int tail1 = static_cast<int> (0.85 * sr);

        const float directBefore = rmsDb (wetL, dir0, dir1);
        const float directAfter  = rmsDb (procL, dir0, dir1);
        const float tailBefore   = rmsDb (wetL, tail0, tail1);
        const float tailAfter    = rmsDb (procL, tail0, tail1);

        const float directChangeDb = std::abs (directAfter - directBefore);
        const float tailReductionDb = tailBefore - tailAfter;

        // Direct syllable stays intact (< 1.5 dB change), while late room tail drops significantly (> 5.5 dB)
        CHECK (directChangeDb < 1.5f);
        CHECK (tailReductionDb > 5.5f);

        // Removed-sound audition must equal dry - processed (< 1e-5)
        Request remReq = req;
        remReq.removedOnly = true;
        const auto remRep = process ({ wetL.data(), wetR.data() }, { remL.data(), remR.data() }, n, sr, remReq);
        REQUIRE (remRep.ok);

        float maxSumErr = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float errL = std::abs ((procL[static_cast<size_t> (i)] + remL[static_cast<size_t> (i)]) - wetL[static_cast<size_t> (i)]);
            const float errR = std::abs ((procR[static_cast<size_t> (i)] + remR[static_cast<size_t> (i)]) - wetR[static_cast<size_t> (i)]);
            maxSumErr = std::max ({ maxSumErr, errL, errR });
        }
        CHECK (maxSumErr < 1.0e-5f);

        // Dry blend = 1.0 leaves audio bit-identical
        Request dryReq = req;
        dryReq.dryBlend = 1.0f;
        std::vector<float> dryOutL (static_cast<size_t> (n), 0.0f), dryOutR (static_cast<size_t> (n), 0.0f);
        const auto dryRep = process ({ wetL.data(), wetR.data() }, { dryOutL.data(), dryOutR.data() }, n, sr, dryReq);
        REQUIRE (dryRep.ok);
        CHECK (dryRep.peakDelta == 0.0f);
        CHECK (dryOutL == wetL);
    }
}

TEST_CASE ("F04 Mr DeReverb - dry takes, stationary noise, held vowels and soft consonants stay intact", "[f04][dereverb][dsp]")
{
    constexpr double sr = 48000.0;
    const int n = static_cast<int> (sr * 2.5);

    // 1. Already dry take -> flagged dry/uncertain and left completely unchanged at default settings
    {
        std::vector<float> dryL, wetL, wetR;
        makePhraseFixture (sr, 0.0f, dryL, wetL, wetR);
        std::vector<float> outL (dryL.size(), 0.0f);
        Request req; // conservative default (forceOnUncertain = false)
        const auto rep = process ({ dryL.data() }, { outL.data() }, static_cast<int> (dryL.size()), sr, req);
        REQUIRE (rep.ok);
        CHECK (rep.estimate.isDryOrUncertain);
        CHECK (rep.effectiveReduction == 0.0f);
        CHECK (outL == dryL);
    }

    // 2. Stationary broadband noise -> NOT mistaken for a room tail (left unchanged!)
    {
        std::vector<float> noise (static_cast<size_t> (n), 0.0f);
        std::uint32_t rng = 0x1234567u;
        for (int i = 0; i < n; ++i)
        {
            rng = rng * 1664525u + 1013904223u;
            noise[static_cast<size_t> (i)] = 0.08f * ((static_cast<float> ((rng >> 8) & 0xFFFFu) / 32768.0f) - 1.0f);
        }
        std::vector<float> out (static_cast<size_t> (n), 0.0f);
        Request req;
        const auto rep = process ({ noise.data() }, { out.data() }, n, sr, req);
        REQUIRE (rep.ok);
        CHECK (rep.estimate.isDryOrUncertain);
        CHECK (rep.effectiveReduction == 0.0f);
        CHECK (out == noise);
    }

    // 3. Held vowel (1.4 s sustained harmonic) + soft consonant ('s' burst) even when manual RT60 is forced
    {
        std::vector<float> vocal (static_cast<size_t> (n), 0.0f);
        std::uint32_t rng = 0x987654u;
        // Soft consonant 0.20..0.30 s
        for (int i = static_cast<int> (0.20 * sr); i < static_cast<int> (0.30 * sr); ++i)
        {
            rng = rng * 1664525u + 1013904223u;
            const float wn = (static_cast<float> ((rng >> 8) & 0xFFFFu) / 32768.0f) - 1.0f;
            vocal[static_cast<size_t> (i)] = 0.10f * wn;
        }
        // Held vowel 0.35..1.75 s
        for (int i = static_cast<int> (0.35 * sr); i < static_cast<int> (1.75 * sr); ++i)
        {
            const double t = static_cast<double> (i) / sr;
            vocal[static_cast<size_t> (i)] = static_cast<float> (0.35 * std::sin (kTwoPi * 220.0 * t)
                                                               + 0.18 * std::sin (kTwoPi * 440.0 * t));
        }

        std::vector<float> out (static_cast<size_t> (n), 0.0f);
        Request req;
        req.reduction = 0.65f;
        req.dryBlend = 0.15f;
        req.manualRt60Sec = 0.70f;
        const auto rep = process ({ vocal.data() }, { out.data() }, n, sr, req);
        REQUIRE (rep.ok);

        const float vowelBefore = rmsDb (vocal, static_cast<int> (0.50 * sr), static_cast<int> (1.60 * sr));
        const float vowelAfter  = rmsDb (out,   static_cast<int> (0.50 * sr), static_cast<int> (1.60 * sr));
        const float consBefore  = rmsDb (vocal, static_cast<int> (0.21 * sr), static_cast<int> (0.29 * sr));
        const float consAfter   = rmsDb (out,   static_cast<int> (0.21 * sr), static_cast<int> (0.29 * sr));
        CHECK (std::abs (vowelAfter - vowelBefore) < 0.8f);
        CHECK (std::abs (consAfter - consBefore) < 1.5f);
    }
}

TEST_CASE ("F04 Mr DeReverb - clipped boundaries, start/end selections, outside invariance and cancellation", "[f04][dereverb][dsp]")
{
    constexpr double sr = 48000.0;
    std::vector<float> dryL, wetL, wetR;
    makePhraseFixture (sr, 0.70f, dryL, wetL, wetR);
    const int n = static_cast<int> (wetL.size());

    // Hard-clip peaks near start and end boundaries
    for (int i = 0; i < 600; ++i)
        wetL[static_cast<size_t> (i)] = (i % 2 == 0) ? 1.0f : -1.0f;
    for (int i = n - 600; i < n; ++i)
        wetL[static_cast<size_t> (i)] = 1.0f;

    // 1. Sub-range selection: samples outside [fromSample, toSample) remain bit-identical
    {
        std::vector<float> out (static_cast<size_t> (n), 0.0f);
        Request req;
        req.fromSample = static_cast<int> (0.30 * sr);
        req.toSample   = static_cast<int> (1.60 * sr);
        req.manualRt60Sec = 0.70f;
        req.reduction = 0.70f;
        const auto rep = process ({ wetL.data() }, { out.data() }, n, sr, req);
        REQUIRE (rep.ok);
        for (int i = 0; i < req.fromSample; ++i)
            REQUIRE (out[static_cast<size_t> (i)] == wetL[static_cast<size_t> (i)]);
        for (int i = req.toSample; i < n; ++i)
            REQUIRE (out[static_cast<size_t> (i)] == wetL[static_cast<size_t> (i)]);
        for (float v : out)
            REQUIRE (std::isfinite (v));
    }

    // 2. Full buffer with clipped start/end boundaries -> finite output, no NaN/Inf
    {
        std::vector<float> out (static_cast<size_t> (n), 0.0f);
        Request req;
        req.fromSample = 0;
        req.toSample = n;
        req.manualRt60Sec = 0.70f;
        const auto rep = process ({ wetL.data() }, { out.data() }, n, sr, req);
        REQUIRE (rep.ok);
        for (float v : out)
            REQUIRE (std::isfinite (v));
    }

    // 3. Cooperative cancellation
    {
        std::atomic<bool> cancel { true };
        std::vector<float> out (static_cast<size_t> (n), 0.0f);
        Request req;
        const auto rep = process ({ wetL.data() }, { out.data() }, n, sr, req, &cancel);
        CHECK_FALSE (rep.ok);
        CHECK (rep.cancelled);
    }
}
