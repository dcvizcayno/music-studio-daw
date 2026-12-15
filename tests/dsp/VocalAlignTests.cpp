#include <ms/dsp/VocalAlign.h>
#include <ms/dsp/PitchDetector.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

using namespace ms::dsp;
using Catch::Matchers::WithinAbs;

namespace
{
    /** Synthesizes a realistic vocal word: 25 ms consonant burst (>2.5 kHz) followed by a voiced harmonic vowel. */
    void addWord (std::vector<float>& buf, double sampleRate, double startSec, double durSec,
                  double f0Hz, std::uint32_t seed)
    {
        const int s0 = static_cast<int> (std::llround (startSec * sampleRate));
        const int len = static_cast<int> (std::llround (durSec * sampleRate));
        const int consLen = std::min (len / 3, static_cast<int> (std::llround (0.028 * sampleRate)));
        std::uint32_t rng = seed;
        float prevNoise = 0.0f;

        for (int i = 0; i < len; ++i)
        {
            const int idx = s0 + i;
            if (idx < 0 || idx >= static_cast<int> (buf.size()))
                continue;
            const double t = static_cast<double> (i) / sampleRate;
            double v = 0.0;

            if (i < consLen)
            {
                // High-frequency consonant burst (first-order difference emphasizes >2.5 kHz)
                rng = rng * 1664525u + 1013904223u;
                const float n = static_cast<float> (static_cast<std::int32_t> (rng)) / 2147483648.0f;
                const float hp = 0.5f * (n - prevNoise);
                prevNoise = n;
                const double env = std::sin (std::numbers::pi * static_cast<double> (i) / static_cast<double> (std::max (1, consLen)));
                v += 0.38 * env * static_cast<double> (hp);
            }
            if (i >= consLen / 2)
            {
                const double vt = static_cast<double> (i - consLen / 2) / sampleRate;
                const double vDur = std::max (0.02, static_cast<double> (len - consLen / 2) / sampleRate);
                const double fadeIn = std::min (1.0, vt / 0.015);
                const double fadeOut = std::min (1.0, std::max (0.0, (vDur - vt) / 0.025));
                const double env = fadeIn * fadeOut;
                v += env * (0.34 * std::sin (2.0 * std::numbers::pi * f0Hz * vt)
                            + 0.20 * std::sin (2.0 * std::numbers::pi * 2.0 * f0Hz * vt + 0.3)
                            + 0.11 * std::sin (2.0 * std::numbers::pi * 3.0 * f0Hz * vt + 0.8));
            }
            buf[static_cast<size_t> (idx)] += static_cast<float> (v);
        }
    }

    /** Synthesizes a soft natural unvoiced inhalation breath (-26 dBFS broadband air). */
    void addBreath (std::vector<float>& buf, double sampleRate, double startSec, double durSec, std::uint32_t seed)
    {
        const int s0 = static_cast<int> (std::llround (startSec * sampleRate));
        const int len = static_cast<int> (std::llround (durSec * sampleRate));
        std::uint32_t rng = seed;
        float prev = 0.0f;
        for (int i = 0; i < len; ++i)
        {
            const int idx = s0 + i;
            if (idx < 0 || idx >= static_cast<int> (buf.size()))
                continue;
            rng = rng * 1664525u + 1013904223u;
            const float n = static_cast<float> (static_cast<std::int32_t> (rng)) / 2147483648.0f;
            const float air = 0.55f * (n - 0.5f * prev);
            prev = n;
            const double env = std::sin (std::numbers::pi * static_cast<double> (i) / static_cast<double> (std::max (1, len)));
            buf[static_cast<size_t> (idx)] += static_cast<float> (0.055 * env * air);
        }
    }
}

TEST_CASE ("P3-D01 VocalAlign aligns 30 70 and 120 ms timing errors within 10 ms median residual while leaving omitted word unforced and preserving breaths and pitch",
           "[p3-d01][vocalalign][dsp]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        constexpr double durSec = 4.2;
        const size_t n = static_cast<size_t> (std::llround (sr * durSec));
        std::vector<float> lead (n, 0.0f);
        std::vector<float> dbl (n, 0.0f);

        // Lead phrase: 4 distinct words with natural breath before word 2.
        addWord (lead, sr, 0.35, 0.30, 220.0, 0x101u);
        addBreath (lead, sr, 0.90, 0.16, 0x555u);
        addWord (lead, sr, 1.30, 0.32, 246.94, 0x202u);
        addWord (lead, sr, 2.20, 0.28, 261.63, 0x303u);   // Word 3 -> OMITTED in Double!
        addWord (lead, sr, 3.15, 0.34, 293.66, 0x404u);

        // Double phrase: +30 ms late on Word 1, natural breath, +70 ms late on Word 2,
        // Word 3 omitted (missing), -120 ms early on Word 4.
        addWord (dbl, sr, 0.35 + 0.030, 0.30, 220.0, 0x101u);
        addBreath (dbl, sr, 0.94, 0.16, 0x666u);
        addWord (dbl, sr, 1.30 + 0.070, 0.32, 246.94, 0x202u);
        // Word 3 intentionally omitted!
        addWord (dbl, sr, 3.15 - 0.120, 0.34, 293.66, 0x404u);

        VocalAlignOptions opts;
        opts.maxShiftMs = 180.0;
        opts.strength = 1.0;
        opts.protectBreaths = true;

        const auto analysis = analyzeVocalAlign (lead, dbl, sr, opts);
        INFO ("sr=" << sr << " summary=" << analysis.summary);
        REQUIRE (analysis.matchedCount >= 3);
        REQUIRE (analysis.missingWordCount >= 1);
        CHECK (! analysis.protectedBreaths.empty());

        const auto tmap = buildMonotonicTimeMap (durSec, analysis.anchors, analysis.protectedBreaths, opts);
        REQUIRE (tmap.size() >= 4);

        // Verify strict monotonicity (anchors NEVER cross) and bounded slopes.
        for (size_t i = 1; i < tmap.size(); ++i)
        {
            CHECK (tmap[i].outputSec > tmap[i - 1].outputSec);
            CHECK (tmap[i].sourceSec > tmap[i - 1].sourceSec);
        }

        // Render pitch-preserving aligned Double.
        std::vector<float> aligned (n, 0.0f);
        REQUIRE (renderVocalAlign (dbl.data(), nullptr, static_cast<int> (n), sr, tmap, aligned.data(), nullptr));

        // Re-analyze Lead vs Aligned Double: median residual on confident matched words must be <= 10.0 ms!
        const auto after = analyzeVocalAlign (lead, aligned, sr, opts);
        INFO ("sr=" << sr << " medianResidualMs=" << after.medianAbsErrorMs << " afterSummary=" << after.summary);
        REQUIRE (after.matchedCount >= 3);
        CHECK (after.medianAbsErrorMs <= 10.0);
        // Omitted Word 3 must STILL be missing (not smeared/forced into existence!).
        CHECK (after.missingWordCount >= 1);

        // Verify pitch preservation on Word 1 (220 Hz A3) inside the aligned output.
        PitchDetector det;
        det.prepare (sr, 65.0);
        const int w1Start = static_cast<int> (std::llround (0.43 * sr));
        const int w1Len = std::max (det.windowSize(), static_cast<int> (std::llround (0.10 * sr)));
        double freqHz = 0.0;
        float conf = 0.0f, rmsDb = -120.0f;
        REQUIRE (det.analyzeRawBounded (aligned.data() + w1Start, w1Len, 70.0, 700.0, freqHz, conf, rmsDb));
        const double centsDiff = 1200.0 * std::log2 (freqHz / 220.0);
        CHECK (std::abs (centsDiff) <= 25.0);
    }
}

TEST_CASE ("P3-D01 VocalAlign prevents crossing manual anchors keeps strength 0 bit-exact and supports cancellation",
           "[p3-d01][vocalalign][dsp]")
{
    constexpr double sr = 48000.0;
    constexpr double durSec = 2.0;
    const size_t n = static_cast<size_t> (sr * durSec);

    // Deliberately adversarial crossing manual anchors:
    std::vector<VocalAlignAnchor> adversarial;
    adversarial.push_back ({ 0.50, 0.80, 300.0, 1.0, VocalAlignAnchorStatus::manual, true, "A" });
    adversarial.push_back ({ 0.60, 0.40, -200.0, 1.0, VocalAlignAnchorStatus::manual, true, "B" });
    adversarial.push_back ({ 0.602, 0.90, 298.0, 1.0, VocalAlignAnchorStatus::manual, true, "C" });
    adversarial.push_back ({ 1.20, 1.10, -100.0, 1.0, VocalAlignAnchorStatus::manual, true, "D" });

    VocalAlignOptions opts;
    opts.strength = 1.0;
    const auto tmap = buildMonotonicTimeMap (durSec, adversarial, {}, opts);
    REQUIRE (tmap.size() >= 2);
    for (size_t i = 1; i < tmap.size(); ++i)
    {
        CHECK (tmap[i].outputSec > tmap[i - 1].outputSec);
        CHECK (tmap[i].sourceSec > tmap[i - 1].sourceSec);
        const double slope = (tmap[i].sourceSec - tmap[i - 1].sourceSec) / (tmap[i].outputSec - tmap[i - 1].outputSec);
        CHECK (slope >= opts.minStretchRate - 1.0e-4);
        CHECK (slope <= opts.maxStretchRate + 1.0e-4);
    }

    // Strength = 0.0 -> bit-exact identity
    std::vector<float> src (n, 0.0f);
    addWord (src, sr, 0.4, 0.3, 220.0, 0x99u);
    opts.strength = 0.0;
    const auto idMap = buildMonotonicTimeMap (durSec, adversarial, {}, opts);
    std::vector<float> dst (n, 0.0f);
    REQUIRE (renderVocalAlign (src.data(), nullptr, static_cast<int> (n), sr, idMap, dst.data(), nullptr));
    CHECK (dst == src);

    // Cooperative cancellation returns false immediately
    std::atomic<bool> cancel { true };
    opts.strength = 1.0;
    const auto activeMap = buildMonotonicTimeMap (durSec, adversarial, {}, opts);
    CHECK_FALSE (renderVocalAlign (src.data(), nullptr, static_cast<int> (n), sr, activeMap, dst.data(), nullptr, &cancel));
}
