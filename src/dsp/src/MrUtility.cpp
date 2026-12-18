#include <ms/dsp/MrUtility.h>

#include "Glide.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <vector>

namespace ms::dsp::mrUtility
{
    namespace
    {
        constexpr float silenceEnergyFloor = 1.0e-6f;   // -60 dBFS RMS^2
        constexpr float stereoizeHpHz = 180.0f;
        constexpr float stereoizeScale = 0.75f;
        constexpr float maxDelayMs = 30.0f;
        constexpr size_t analyzerRingSize = 16384u;     // power of two, > 340 ms at 48 kHz
        constexpr size_t analyzerRingMask = analyzerRingSize - 1u;

        [[nodiscard]] inline float dbToGain (float db) noexcept
        {
            return std::pow (10.0f, db * 0.05f);
        }

        [[nodiscard]] inline float onePoleAlpha (float freqHz, double sampleRate) noexcept
        {
            const double sr = std::max (1.0, sampleRate);
            const double f = std::clamp (static_cast<double> (freqHz), 5.0, sr * 0.45);
            return static_cast<float> (1.0 - std::exp (-2.0 * std::numbers::pi * f / sr));
        }

        class MrUtilityEffect final : public Effect
        {
        public:
            MrUtilityEffect() : Effect (EffectType::mrUtility)
            {
                delayBuf.assign (2048u, 0.0f);
            }

            void prepare (double sr, int) override
            {
                const double validSr = (std::isfinite (sr) && sr > 0.0) ? sr : 48000.0;
                sampleRate = validSr;
                sampleRateAtomic.store (validSr, std::memory_order_relaxed);

                constexpr float smoothMs = 5.0f;
                trimGlide.prepare (validSr, smoothMs);
                sideGlide.prepare (validSr, smoothMs);
                balLGlide.prepare (validSr, smoothMs);
                balRGlide.prepare (validSr, smoothMs);
                polLGlide.prepare (validSr, smoothMs);
                polRGlide.prepare (validSr, smoothMs);
                swapGlide.prepare (validSr, smoothMs);

                stereoMixGlide.prepare (validSr, smoothMs);
                for (int b = 0; b < 4; ++b)
                    bandWGlide[static_cast<size_t> (b)].prepare (validSr, smoothMs);
                for (int k = 0; k < 3; ++k)
                    splitAlphaGlide[static_cast<size_t> (k)].prepare (validSr, smoothMs);

                stereoHpAlpha = onePoleAlpha (stereoizeHpHz, validSr);

                // Preallocate circular delay line for up to 30 ms + interpolation & fade margin
                const size_t minDelayLen = static_cast<size_t> (std::ceil (validSr * (maxDelayMs + 5.0) * 0.001)) + 32u;
                size_t cap = 64u;
                while (cap < minDelayLen)
                    cap <<= 1u;
                delayBuf.assign (cap, 0.0f);
                delayMask = cap - 1u;
                delayFadeLength = std::max (1, static_cast<int> (std::llround (0.010 * validSr)));

                // ~150 ms exponential window for steady phase correlation metering
                const double corrSamples = std::max (1.0, 0.150 * validSr);
                corrAlpha = static_cast<float> (1.0 - std::exp (-1.0 / corrSamples));
                reset();
            }

            void reset() noexcept override
            {
                trimGlide.reset();
                sideGlide.reset();
                balLGlide.reset();
                balRGlide.reset();
                polLGlide.reset();
                polRGlide.reset();
                swapGlide.reset();

                stereoMixGlide.reset();
                for (auto& g : bandWGlide)
                    g.reset();
                for (auto& g : splitAlphaGlide)
                    g.reset();

                clearDelayState();
                clearBandFilterState();

                emaLR = 0.0f;
                emaLL = 0.0f;
                emaRR = 0.0f;
                corrAtomic.store (0.0f, std::memory_order_relaxed);
                signalAtomic.store (false, std::memory_order_relaxed);

                std::fill (ringL.begin(), ringL.end(), 0.0f);
                std::fill (ringR.begin(), ringR.end(), 0.0f);
                ringWritePos = 0u;
                writePosAtomic.store (0u, std::memory_order_release);
            }

            void process (float* left, float* right, int numSamples,
                          const float*, const float*, double) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0)
                    return;

                // --- Original 7 parameter targets (ADR-0136) ---
                const float targetTrim = dbToGain (param (gainDbIndex));
                const bool monoOn = param (monoIndex) >= 0.5f;
                const float targetSide = monoOn ? 0.0f : std::clamp (param (widthIndex), 0.0f, 2.0f);
                const float bal = std::clamp (param (balanceIndex), -1.0f, 1.0f);
                const float targetBalL = bal > 0.0f ? (1.0f - bal) : 1.0f;
                const float targetBalR = bal < 0.0f ? (1.0f + bal) : 1.0f;
                const float targetPolL = param (invertLIndex) >= 0.5f ? -1.0f : 1.0f;
                const float targetPolR = param (invertRIndex) >= 0.5f ? -1.0f : 1.0f;
                const float targetSwap = param (swapLRIndex) >= 0.5f ? 1.0f : 0.0f;

                // --- Extension parameter targets (v5.1) ---
                const bool stereoOn = param (stereoizeIndex) >= 0.5f;
                const float targetStereoMix = stereoOn ? std::clamp (param (amountIndex), 0.0f, 1.0f) : 0.0f;
                const float targetDelayMs = std::clamp (param (delayMsIndex), 1.0f, maxDelayMs);
                const float targetDelaySamples = std::clamp (
                    static_cast<float> (targetDelayMs * 0.001 * sampleRate),
                    1.0f,
                    static_cast<float> (delayBuf.size() > 4u ? delayBuf.size() - 4u : 1u));

                const bool bandMasterOn = param (bandModeIndex) >= 0.5f;
                std::array<float, 4> targetW { 1.0f, 1.0f, 1.0f, 1.0f };
                for (int b = 0; b < 4; ++b)
                {
                    const bool bOn = bandMasterOn && (param (band1OnIndex + b) >= 0.5f);
                    targetW[static_cast<size_t> (b)] = bOn ? std::clamp (param (band1WidthIndex + b), 0.0f, 2.0f) : 1.0f;
                }

                // Split frequencies are ordered by disjoint spec ranges; clamp defensively to keep stability.
                const float s1Hz = std::clamp (param (split1Index), 60.0f, 200.0f);
                const float s2Hz = std::clamp (param (split2Index), 400.0f, 1200.0f);
                const float s3Hz = std::clamp (param (split3Index), 2500.0f, 7000.0f);
                const std::array<float, 3> targetSplitAlpha {
                    onePoleAlpha (s1Hz, sampleRate),
                    onePoleAlpha (s2Hz, sampleRate),
                    onePoleAlpha (s3Hz, sampleRate)
                };

                // Check whether the extension stages are settled neutral.
                const bool stereoSettledOff = (targetStereoMix <= 1.0e-6f)
                    && (! stereoMixGlide.primed || std::fabs (stereoMixGlide.value) <= 1.0e-6f);

                bool bandsSettledUnity = true;
                for (size_t b = 0; b < 4u; ++b)
                {
                    if (std::fabs (targetW[b] - 1.0f) > 1.0e-6f
                        || (bandWGlide[b].primed && std::fabs (bandWGlide[b].value - 1.0f) > 1.0e-6f))
                    {
                        bandsSettledUnity = false;
                        break;
                    }
                }

                const bool extensionSettledNeutral = stereoSettledOff && bandsSettledUnity;

                // Prime glides immediately on the first block after prepare/reset.
                const bool neutralTargets = (std::fabs (targetTrim - 1.0f) <= 1.0e-6f)
                                         && (std::fabs (targetSide - 1.0f) <= 1.0e-6f)
                                         && (std::fabs (targetBalL - 1.0f) <= 1.0e-6f)
                                         && (std::fabs (targetBalR - 1.0f) <= 1.0e-6f)
                                         && (targetPolL > 0.5f)
                                         && (targetPolR > 0.5f)
                                         && (targetSwap < 0.5f);

                const bool settledLegacyNeutral = neutralTargets
                    && (! trimGlide.primed || std::fabs (trimGlide.value - 1.0f) <= 1.0e-6f)
                    && (! sideGlide.primed || std::fabs (sideGlide.value - 1.0f) <= 1.0e-6f)
                    && (! balLGlide.primed || std::fabs (balLGlide.value - 1.0f) <= 1.0e-6f)
                    && (! balRGlide.primed || std::fabs (balRGlide.value - 1.0f) <= 1.0e-6f)
                    && (! polLGlide.primed || std::fabs (polLGlide.value - 1.0f) <= 1.0e-6f)
                    && (! polRGlide.primed || std::fabs (polRGlide.value - 1.0f) <= 1.0e-6f)
                    && (! swapGlide.primed || std::fabs (swapGlide.value) <= 1.0e-6f);

                if (extensionSettledNeutral)
                {
                    // Release buffered Stereoize audio and split filter state once settled neutral.
                    if (! delayBufferClean)
                        clearDelayState();
                    if (! bandFiltersClean)
                        clearBandFilterState();

                    // Keep extension glides primed to exact neutral so future changes ramp cleanly.
                    (void) stereoMixGlide.next (0.0f);
                    for (auto& g : bandWGlide)
                        (void) g.next (1.0f);
                    for (size_t k = 0; k < 3u; ++k)
                        (void) splitAlphaGlide[k].next (targetSplitAlpha[k]);
                    activeDelaySamples = targetDelaySamples;
                    delayFadePos = delayFadeLength;

                    if (settledLegacyNeutral)
                    {
                        // Ensure glides are primed to exact neutral so a future change ramps cleanly.
                        (void) trimGlide.next (1.0f);
                        (void) sideGlide.next (1.0f);
                        (void) balLGlide.next (1.0f);
                        (void) balRGlide.next (1.0f);
                        (void) polLGlide.next (1.0f);
                        (void) polRGlide.next (1.0f);
                        (void) swapGlide.next (0.0f);

                        for (int i = 0; i < numSamples; ++i)
                        {
                            float l = left[i];
                            float r = right[i];
                            if (! std::isfinite (l)) { l = 0.0f; left[i] = 0.0f; }
                            if (! std::isfinite (r)) { r = 0.0f; right[i] = 0.0f; }
                            pushSampleTelemetry (l, r);
                        }
                        publishTelemetry();
                        return;   // exact bit-transparent passthrough for all finite audio
                    }

                    // Exact legacy processing path for non-neutral legacy settings (bit-identical to pre-v5.1).
                    for (int i = 0; i < numSamples; ++i)
                    {
                        float l = std::isfinite (left[i]) ? left[i] : 0.0f;
                        float r = std::isfinite (right[i]) ? right[i] : 0.0f;

                        const float trim = trimGlide.next (targetTrim);
                        const float sideG = sideGlide.next (targetSide);
                        const float balL = balLGlide.next (targetBalL);
                        const float balR = balRGlide.next (targetBalR);
                        const float polL = polLGlide.next (targetPolL);
                        const float polR = polRGlide.next (targetPolR);
                        const float sw = swapGlide.next (targetSwap);

                        // 1. Calibrated trim + independent L/R polarity
                        l *= trim * polL;
                        r *= trim * polR;

                        // 2. Click-free L/R channel swap
                        if (sw > 0.0f)
                        {
                            const float nl = l + (r - l) * sw;
                            const float nr = r + (l - r) * sw;
                            l = nl;
                            r = nr;
                        }

                        // 3. Stereo width / mono collapse via Mid/Side (identical math to applyStereoTools)
                        if (std::fabs (sideG - 1.0f) > 1.0e-6f)
                        {
                            const float mid = 0.5f * (l + r);
                            const float side = 0.5f * (l - r) * sideG;
                            l = mid + side;
                            r = mid - side;
                        }

                        // 4. Stereo balance (attenuate opposite side, unity at center)
                        l *= balL;
                        r *= balR;

                        left[i] = l;
                        right[i] = r;
                        pushSampleTelemetry (l, r);
                    }
                    publishTelemetry();
                    return;
                }

                // --- Extended v5.1 processing path (Stereoize and/or 4-band side shaping active) ---
                if (stereoSettledOff)
                {
                    if (! delayBufferClean)
                        clearDelayState();
                    activeDelaySamples = targetDelaySamples;
                    delayFadePos = delayFadeLength;
                }
                else
                {
                    if (! delayPrimed)
                    {
                        activeDelaySamples = targetDelaySamples;
                        prevDelaySamples = targetDelaySamples;
                        delayFadePos = delayFadeLength;
                        delayPrimed = true;
                    }
                    else if (delayFadePos >= delayFadeLength
                             && std::fabs (targetDelaySamples - activeDelaySamples) > 0.25f)
                    {
                        prevDelaySamples = activeDelaySamples;
                        activeDelaySamples = targetDelaySamples;
                        delayFadePos = 0;
                    }
                }

                if (bandsSettledUnity && ! bandFiltersClean)
                    clearBandFilterState();

                const bool runStereoize = ! stereoSettledOff;
                const bool runBands = ! bandsSettledUnity;

                for (int i = 0; i < numSamples; ++i)
                {
                    float l = std::isfinite (left[i]) ? left[i] : 0.0f;
                    float r = std::isfinite (right[i]) ? right[i] : 0.0f;

                    const float trim = trimGlide.next (targetTrim);
                    const float sideG = sideGlide.next (targetSide);
                    const float balL = balLGlide.next (targetBalL);
                    const float balR = balRGlide.next (targetBalR);
                    const float polL = polLGlide.next (targetPolL);
                    const float polR = polRGlide.next (targetPolR);
                    const float sw = swapGlide.next (targetSwap);
                    const float stMix = stereoMixGlide.next (targetStereoMix);

                    // 1. Calibrated trim + independent L/R polarity
                    l *= trim * polL;
                    r *= trim * polR;

                    // 2. Click-free L/R channel swap
                    if (sw > 0.0f)
                    {
                        const float nl = l + (r - l) * sw;
                        const float nr = r + (l - r) * sw;
                        l = nl;
                        r = nr;
                    }

                    // 3. Encode Mid/Side (center M remains undelayed)
                    const float mid = 0.5f * (l + r);
                    float side = 0.5f * (l - r);

                    // 4. Stereoize: add delayed high-passed Mid to Side only
                    if (runStereoize)
                    {
                        delayBufferClean = false;
                        hpState += stereoHpAlpha * (mid - hpState);
                        if (std::fabs (hpState) < 1.0e-20f)
                            hpState = 0.0f;
                        const float hpMid = mid - hpState;

                        float delayed = readDelayFrac (activeDelaySamples);
                        if (delayFadePos < delayFadeLength)
                        {
                            const float oldDelayed = readDelayFrac (prevDelaySamples);
                            const float fade = static_cast<float> (delayFadePos) / static_cast<float> (delayFadeLength);
                            delayed = oldDelayed + (delayed - oldDelayed) * fade;
                            ++delayFadePos;
                        }

                        delayBuf[delayWriteIdx] = hpMid;
                        delayWriteIdx = (delayWriteIdx + 1u) & delayMask;

                        side += stereoizeScale * stMix * delayed;
                    }

                    // 5. Four-band complementary side shaping
                    if (runBands)
                    {
                        bandFiltersClean = false;
                        const float a1 = splitAlphaGlide[0].next (targetSplitAlpha[0]);
                        const float a2 = splitAlphaGlide[1].next (targetSplitAlpha[1]);
                        const float a3 = splitAlphaGlide[2].next (targetSplitAlpha[2]);

                        const float w0 = bandWGlide[0].next (targetW[0]);
                        const float w1 = bandWGlide[1].next (targetW[1]);
                        const float w2 = bandWGlide[2].next (targetW[2]);
                        const float w3 = bandWGlide[3].next (targetW[3]);

                        lp1 += a1 * (side - lp1);
                        lp2 += a2 * (side - lp2);
                        lp3 += a3 * (side - lp3);
                        if (std::fabs (lp1) < 1.0e-20f) lp1 = 0.0f;
                        if (std::fabs (lp2) < 1.0e-20f) lp2 = 0.0f;
                        if (std::fabs (lp3) < 1.0e-20f) lp3 = 0.0f;

                        const float bass    = lp1;
                        const float lowMid  = lp2 - lp1;
                        const float highMid = lp3 - lp2;
                        const float air     = side - lp3;
                        side = w0 * bass + w1 * lowMid + w2 * highMid + w3 * air;
                    }
                    else
                    {
                        for (size_t b = 0; b < 4u; ++b)
                            (void) bandWGlide[b].next (1.0f);
                        for (size_t k = 0; k < 3u; ++k)
                            (void) splitAlphaGlide[k].next (targetSplitAlpha[k]);
                    }

                    // 6. Global Width / Mono collapse before Balance
                    const float sideOut = sideG * side;
                    l = (mid + sideOut) * balL;
                    r = (mid - sideOut) * balR;

                    left[i] = l;
                    right[i] = r;
                    pushSampleTelemetry (l, r);
                }
                publishTelemetry();
            }

            [[nodiscard]] float currentCorrelation() const noexcept
            {
                return corrAtomic.load (std::memory_order_relaxed);
            }

            [[nodiscard]] bool currentHasSignal() const noexcept
            {
                return signalAtomic.load (std::memory_order_relaxed);
            }

            [[nodiscard]] float currentPeak (bool rightChannel) const noexcept
            {
                const double sr = sampleRateAtomic.load (std::memory_order_relaxed);
                const std::uint64_t wp = writePosAtomic.load (std::memory_order_acquire);
                if (wp == 0u)
                    return 0.0f;
                const std::uint64_t peakWin = std::clamp<std::uint64_t> (
                    static_cast<std::uint64_t> (std::llround (0.150 * std::max (8000.0, sr))),
                    256u, 7200u);
                const std::uint64_t count = std::min (wp, peakWin);
                const std::uint64_t start = wp - count;
                const auto& src = rightChannel ? ringR : ringL;
                float pk = 0.0f;
                for (std::uint64_t i = 0; i < count; ++i)
                {
                    const float v = std::fabs (src[static_cast<size_t> ((start + i) & analyzerRingMask)]);
                    if (v > pk)
                        pk = v;
                }
                return pk;
            }

            [[nodiscard]] bool copyAnalyzerSnapshot (AnalyzerSnapshot& out) const noexcept
            {
                const double sr = sampleRateAtomic.load (std::memory_order_relaxed);
                for (int attempt = 0; attempt < 2; ++attempt)
                {
                    const std::uint64_t wp1 = writePosAtomic.load (std::memory_order_acquire);
                    out.sampleRate = sr;
                    out.correlation = corrAtomic.load (std::memory_order_relaxed);
                    out.hasSignal = signalAtomic.load (std::memory_order_relaxed);
                    out.sampleCounter = wp1;

                    if (wp1 == 0u)
                    {
                        out.left.fill (0.0f);
                        out.right.fill (0.0f);
                        out.peakL = 0.0f;
                        out.peakR = 0.0f;
                        out.validSamples = 0;
                        return true;
                    }

                    const std::uint64_t n = std::min<std::uint64_t> (wp1, static_cast<std::uint64_t> (analyzerFftSize));
                    const size_t pad = static_cast<size_t> (analyzerFftSize) - static_cast<size_t> (n);
                    if (pad > 0u)
                    {
                        std::fill_n (out.left.begin(), pad, 0.0f);
                        std::fill_n (out.right.begin(), pad, 0.0f);
                    }
                    const std::uint64_t start = wp1 - n;
                    for (std::uint64_t i = 0; i < n; ++i)
                    {
                        const size_t idx = static_cast<size_t> ((start + i) & analyzerRingMask);
                        out.left[pad + static_cast<size_t> (i)] = ringL[idx];
                        out.right[pad + static_cast<size_t> (i)] = ringR[idx];
                    }

                    // Exact post-balance sample peaks over the recent ~150 ms window (capped at 7200 samples).
                    const std::uint64_t peakWin = std::clamp<std::uint64_t> (
                        static_cast<std::uint64_t> (std::llround (0.150 * std::max (8000.0, sr))),
                        256u, 7200u);
                    const std::uint64_t pkCount = std::min (wp1, peakWin);
                    const std::uint64_t pkStart = wp1 - pkCount;
                    float pkL = 0.0f;
                    float pkR = 0.0f;
                    for (std::uint64_t i = 0; i < pkCount; ++i)
                    {
                        const size_t idx = static_cast<size_t> ((pkStart + i) & analyzerRingMask);
                        const float al = std::fabs (ringL[idx]);
                        const float ar = std::fabs (ringR[idx]);
                        if (al > pkL) pkL = al;
                        if (ar > pkR) pkR = ar;
                    }

                    const std::uint64_t wp2 = writePosAtomic.load (std::memory_order_acquire);
                    if (wp2 >= wp1 && (wp2 - wp1) < (analyzerRingSize - 7200u))
                    {
                        out.peakL = pkL;
                        out.peakR = pkR;
                        out.validSamples = static_cast<int> (n);
                        return true;
                    }
                }
                return false;
            }

        private:
            inline void clearDelayState() noexcept
            {
                std::fill (delayBuf.begin(), delayBuf.end(), 0.0f);
                delayWriteIdx = 0u;
                hpState = 0.0f;
                delayPrimed = false;
                delayBufferClean = true;
            }

            inline void clearBandFilterState() noexcept
            {
                lp1 = 0.0f;
                lp2 = 0.0f;
                lp3 = 0.0f;
                bandFiltersClean = true;
            }

            [[nodiscard]] inline float readDelayFrac (float delaySamples) const noexcept
            {
                const int d0 = static_cast<int> (delaySamples);
                const float frac = delaySamples - static_cast<float> (d0);
                const size_t idx0 = (delayWriteIdx - static_cast<size_t> (d0)) & delayMask;
                const size_t idx1 = (idx0 - 1u) & delayMask;
                const float s0 = delayBuf[idx0];
                const float s1 = delayBuf[idx1];
                return s0 + (s1 - s0) * frac;
            }

            inline void pushSampleTelemetry (float l, float r) noexcept
            {
                emaLR += corrAlpha * (l * r - emaLR);
                emaLL += corrAlpha * (l * l - emaLL);
                emaRR += corrAlpha * (r * r - emaRR);
                // Flush subnormal tails
                if (std::fabs (emaLR) < 1.0e-20f) emaLR = 0.0f;
                if (std::fabs (emaLL) < 1.0e-20f) emaLL = 0.0f;
                if (std::fabs (emaRR) < 1.0e-20f) emaRR = 0.0f;

                const size_t idx = static_cast<size_t> (ringWritePos & analyzerRingMask);
                ringL[idx] = l;
                ringR[idx] = r;
                ++ringWritePos;
            }

            inline void publishTelemetry() noexcept
            {
                writePosAtomic.store (ringWritePos, std::memory_order_release);

                const float totalEnergy = 0.5f * (emaLL + emaRR);
                const bool active = totalEnergy >= silenceEnergyFloor;
                signalAtomic.store (active, std::memory_order_relaxed);
                if (! active)
                {
                    corrAtomic.store (0.0f, std::memory_order_relaxed);
                    return;
                }
                const float denom = std::sqrt (emaLL * emaRR);
                const float c = denom > 1.0e-12f ? std::clamp (emaLR / denom, -1.0f, 1.0f) : 0.0f;
                corrAtomic.store (c, std::memory_order_relaxed);
            }

            double sampleRate = 48000.0;
            detail::Glide trimGlide, sideGlide, balLGlide, balRGlide, polLGlide, polRGlide, swapGlide;
            detail::Glide stereoMixGlide;
            std::array<detail::Glide, 4> bandWGlide {};
            std::array<detail::Glide, 3> splitAlphaGlide {};

            // Stereoize state (preallocated in prepare)
            std::vector<float> delayBuf;
            size_t delayMask = 2047u;
            size_t delayWriteIdx = 0u;
            float stereoHpAlpha = 0.023f;
            float hpState = 0.0f;
            float activeDelaySamples = 576.0f;
            float prevDelaySamples = 576.0f;
            int delayFadeLength = 480;
            int delayFadePos = 480;
            bool delayPrimed = false;
            bool delayBufferClean = true;

            // 4-band side filter states
            float lp1 = 0.0f;
            float lp2 = 0.0f;
            float lp3 = 0.0f;
            bool bandFiltersClean = true;

            // Correlation & lock-free analyzer ring
            float corrAlpha = 1.0f / 7200.0f;
            float emaLR = 0.0f;
            float emaLL = 0.0f;
            float emaRR = 0.0f;
            std::atomic<float> corrAtomic { 0.0f };
            std::atomic<bool> signalAtomic { false };
            std::atomic<double> sampleRateAtomic { 48000.0 };

            std::array<float, analyzerRingSize> ringL {};
            std::array<float, analyzerRingSize> ringR {};
            std::uint64_t ringWritePos = 0u;
            std::atomic<std::uint64_t> writePosAtomic { 0u };
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            // Original 7 parameters (ADR-0136) - exact order and IDs preserved
            ParamSpec { "gainDb",     "Trim",             "dB",   -36.0f,   36.0f,    0.0f, false, false },
            ParamSpec { "width",      "Width",            "%",      0.0f,    2.0f,    1.0f, false, false },
            ParamSpec { "balance",    "Balance",          "%",     -1.0f,    1.0f,    0.0f, false, false },
            ParamSpec { "invertL",    "Invert L",         "",       0.0f,    1.0f,    0.0f, false, true  },
            ParamSpec { "invertR",    "Invert R",         "",       0.0f,    1.0f,    0.0f, false, true  },
            ParamSpec { "mono",       "Mono",             "",       0.0f,    1.0f,    0.0f, false, true  },
            ParamSpec { "swapLR",     "Swap L/R",         "",       0.0f,    1.0f,    0.0f, false, true  },

            // v5.1 appended extensions (indices 7..21)
            ParamSpec { "stereoize",  "Stereoize",        "",       0.0f,    1.0f,    0.0f, false, true  },
            ParamSpec { "amount",     "Amount",           "%",      0.0f,    1.0f,    0.30f, false, false },
            ParamSpec { "delayMs",    "Delay",            "ms",     1.0f,   30.0f,   12.0f, false, false },
            ParamSpec { "bandMode",   "Band width",       "",       0.0f,    1.0f,    1.0f, false, true  },
            ParamSpec { "band1Width", "Bass width",       "%",      0.0f,    2.0f,    1.0f, false, false },
            ParamSpec { "band2Width", "Low mid width",    "%",      0.0f,    2.0f,    1.0f, false, false },
            ParamSpec { "band3Width", "High mid width",   "%",      0.0f,    2.0f,    1.0f, false, false },
            ParamSpec { "band4Width", "Air width",        "%",      0.0f,    2.0f,    1.0f, false, false },
            ParamSpec { "band1On",    "Bass enabled",     "",       0.0f,    1.0f,    1.0f, false, true  },
            ParamSpec { "band2On",    "Low mid enabled",  "",       0.0f,    1.0f,    1.0f, false, true  },
            ParamSpec { "band3On",    "High mid enabled", "",       0.0f,    1.0f,    1.0f, false, true  },
            ParamSpec { "band4On",    "Air enabled",      "",       0.0f,    1.0f,    1.0f, false, true  },
            ParamSpec { "split1",     "Low split",        "Hz",    60.0f,  200.0f,  120.0f, true,  false },
            ParamSpec { "split2",     "Mid split",        "Hz",   400.0f, 1200.0f,  650.0f, true,  false },
            ParamSpec { "split3",     "High split",       "Hz",  2500.0f, 7000.0f, 3600.0f, true,  false }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrUtilityEffect>();
    }

    float correlation (const Effect& fx) noexcept
    {
        const auto* u = dynamic_cast<const MrUtilityEffect*> (&fx);
        return u != nullptr ? u->currentCorrelation() : 0.0f;
    }

    bool hasSignal (const Effect& fx) noexcept
    {
        const auto* u = dynamic_cast<const MrUtilityEffect*> (&fx);
        return u != nullptr ? u->currentHasSignal() : false;
    }

    float peakLeft (const Effect& fx) noexcept
    {
        const auto* u = dynamic_cast<const MrUtilityEffect*> (&fx);
        return u != nullptr ? u->currentPeak (false) : 0.0f;
    }

    float peakRight (const Effect& fx) noexcept
    {
        const auto* u = dynamic_cast<const MrUtilityEffect*> (&fx);
        return u != nullptr ? u->currentPeak (true) : 0.0f;
    }

    bool readAnalyzerSnapshot (const Effect& fx, AnalyzerSnapshot& out) noexcept
    {
        const auto* u = dynamic_cast<const MrUtilityEffect*> (&fx);
        return u != nullptr ? u->copyAnalyzerSnapshot (out) : false;
    }
}
