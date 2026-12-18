#include <ms/dsp/MrReverb.h>

#include "Biquad.h"
#include "Glide.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <memory>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

namespace ms::dsp::mrReverb
{
    namespace
    {
        constexpr double pi = std::numbers::pi;
        constexpr double tau = 2.0 * std::numbers::pi;

        constexpr std::array<int, 8> kCombLengths { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
        constexpr std::array<int, 4> kAllpassLengths { 556, 441, 341, 225 };
        constexpr int kStereoSpread = 23;
        constexpr double kMeanCombSamples44k1 = (1116.0 + 1188.0 + 1277.0 + 1356.0 + 1422.0 + 1491.0 + 1557.0 + 1617.0) / 8.0 + 11.5;

        constexpr std::array<double, 8> kEarlySeedMs { 5.0, 11.0, 19.0, 29.0, 43.0, 62.0, 84.0, 111.0 };

        using detail::Biquad;
        using detail::Glide;

        inline double clampFreq (double freqHz, double sampleRate) noexcept
        {
            const double sr = std::max (8000.0, sampleRate);
            return std::clamp (freqHz, 5.0, sr * 0.45);
        }

        inline double biquadMagDb (const Biquad& bq, double freqHz, double sampleRate) noexcept
        {
            const double sr = std::max (8000.0, sampleRate);
            const double w = tau * std::clamp (freqHz, 1.0, sr * 0.499) / sr;
            const std::complex<double> z1 (std::cos (-w), std::sin (-w));
            const std::complex<double> z2 (std::cos (-2.0 * w), std::sin (-2.0 * w));
            const auto num = bq.b0 + bq.b1 * z1 + bq.b2 * z2;
            const auto den = 1.0 + bq.a1 * z1 + bq.a2 * z2;
            const double d = std::norm (den);
            const double m2 = d > 1.0e-18 ? (std::norm (num) / d) : 1.0;
            return 10.0 * std::log10 (std::max (1.0e-12, m2));
        }

        struct DelayLine
        {
            std::vector<float> data;
            int write = 0;

            void allocate (int samples)
            {
                data.assign (static_cast<size_t> (std::max (8, samples)), 0.0f);
                write = 0;
            }

            void clear() noexcept
            {
                std::fill (data.begin(), data.end(), 0.0f);
                write = 0;
            }

            void push (float x) noexcept
            {
                data[static_cast<size_t> (write)] = x;
                if (++write >= static_cast<int> (data.size()))
                    write = 0;
            }

            [[nodiscard]] float read (double delay) const noexcept
            {
                const int size = static_cast<int> (data.size());
                delay = std::clamp (delay, 1.0, static_cast<double> (size - 2));
                const int whole = static_cast<int> (delay);
                const float frac = static_cast<float> (delay - static_cast<double> (whole));
                int i0 = write - whole;
                if (i0 < 0) i0 += size;
                int i1 = i0 - 1;
                if (i1 < 0) i1 += size;
                const float a = data[static_cast<size_t> (i0)];
                const float b = data[static_cast<size_t> (i1)];
                return a + (b - a) * frac;
            }
        };

        struct Comb
        {
            std::vector<float> buffer;
            int cap = 0;
            int nomLen = 1;
            int writePos = 0;
            float store = 0.0f;
            float curDelay = 1.0f;
            float fbSmooth = 0.868f;
            bool smoothPrimed = false;

            void prepare (int nominalLength, int maxLength)
            {
                nomLen = std::max (4, nominalLength);
                cap = std::max (nomLen + 8, maxLength + 8);
                buffer.assign (static_cast<size_t> (cap), 0.0f);
                reset();
            }

            void reset() noexcept
            {
                std::fill (buffer.begin(), buffer.end(), 0.0f);
                writePos = 0;
                store = 0.0f;
                curDelay = static_cast<float> (nomLen);
                fbSmooth = 0.868f;
                smoothPrimed = false;
            }

            /** Bit-identical to legacy circular buffer of exact length `nomLen`. */
            float runLegacy (float in, float fb, float damp) noexcept
            {
                int readPos = writePos - nomLen;
                if (readPos < 0) readPos += cap;
                const float out = buffer[static_cast<size_t> (readPos)];
                store = out * (1.0f - damp) + store * damp;
                buffer[static_cast<size_t> (writePos)] = in + store * fb;
                if (++writePos >= cap) writePos = 0;
                curDelay = static_cast<float> (nomLen);
                fbSmooth = fb;
                smoothPrimed = true;
                return out;
            }

            float runExtended (float in, float targetFb, float damp,
                               float targetDelay, float delayCoef, float fbCoef) noexcept
            {
                if (! smoothPrimed)
                {
                    curDelay = targetDelay;
                    fbSmooth = targetFb;
                    smoothPrimed = true;
                }
                else
                {
                    curDelay += (targetDelay - curDelay) * delayCoef;
                    fbSmooth += (targetFb - fbSmooth) * fbCoef;
                }

                const float d = std::clamp (curDelay, 2.0f, static_cast<float> (cap - 3));
                const int whole = static_cast<int> (d);
                const float frac = d - static_cast<float> (whole);

                float out = 0.0f;
                if (frac <= 1.0e-5f)
                {
                    int r0 = writePos - whole;
                    if (r0 < 0) r0 += cap;
                    out = buffer[static_cast<size_t> (r0)];
                }
                else
                {
                    int r0 = writePos - whole;
                    if (r0 < 0) r0 += cap;
                    int r1 = r0 - 1;
                    if (r1 < 0) r1 += cap;
                    const float a = buffer[static_cast<size_t> (r0)];
                    const float b = buffer[static_cast<size_t> (r1)];
                    out = a + (b - a) * frac;
                }

                store = out * (1.0f - damp) + store * damp;
                if (std::abs (store) < 1.0e-24f)
                    store = 0.0f;
                const float nextCell = in + store * fbSmooth;
                buffer[static_cast<size_t> (writePos)] = std::isfinite (nextCell) ? nextCell : 0.0f;
                if (++writePos >= cap) writePos = 0;
                return out;
            }
        };

        struct Allpass
        {
            std::vector<float> buffer;
            int pos = 0;

            void prepare (int len)
            {
                buffer.assign (static_cast<size_t> (std::max (4, len)), 0.0f);
                pos = 0;
            }

            void reset() noexcept
            {
                std::fill (buffer.begin(), buffer.end(), 0.0f);
                pos = 0;
            }

            float run (float in) noexcept
            {
                auto& cell = buffer[static_cast<size_t> (pos)];
                const float delayed = cell;
                const float out = delayed - in;
                cell = in + delayed * 0.5f;
                if (++pos >= static_cast<int> (buffer.size())) pos = 0;
                return out;
            }
        };

        class MrReverbProcessor final : public Effect
        {
        public:
            MrReverbProcessor() : Effect (EffectType::reverb) {}

            void prepare (double sr, int) override
            {
                sampleRate = std::max (8000.0, sr);
                const double scale = sampleRate / 44100.0;
                for (int band = 0; band < 3; ++band)
                {
                    for (int side = 0; side < 2; ++side)
                    {
                        for (int i = 0; i < 8; ++i)
                        {
                            const int nom = static_cast<int> ((kCombLengths[static_cast<size_t> (i)] + side * kStereoSpread) * scale);
                            const int maxL = static_cast<int> (std::ceil (static_cast<double> (nom) * 1.28)) + 8;
                            combs[static_cast<size_t> (band)][static_cast<size_t> (side)][static_cast<size_t> (i)].prepare (nom, maxL);
                        }
                    }
                }
                for (int side = 0; side < 2; ++side)
                {
                    for (int i = 0; i < 4; ++i)
                    {
                        const int len = static_cast<int> ((kAllpassLengths[static_cast<size_t> (i)] + side * kStereoSpread) * scale);
                        allpasses[static_cast<size_t> (side)][static_cast<size_t> (i)].prepare (len);
                    }
                    attackDelay[static_cast<size_t> (side)].allocate (static_cast<int> (std::ceil (0.20 * sampleRate)) + 16);
                    modDelay[static_cast<size_t> (side)].allocate (static_cast<int> (std::ceil (0.04 * sampleRate)) + 16);
                }
                // Preallocate 4.2 s pre-delay storage (covers 1/4 note down to <15 BPM at up to 192 kHz)
                predelay.allocate (static_cast<int> (std::ceil (4.2 * sampleRate)) + 16);
                // Preallocate 320 ms early reflection delay buffer
                earlyDelay.allocate (static_cast<int> (std::ceil (0.32 * sampleRate)) + 16);

                mixGlide.prepare (sampleRate);
                widthGlide.prepare (sampleRate);
                earlyWidthGlide.prepare (sampleRate);
                earlyShareGlide.prepare (sampleRate);
                diffusionGlide.prepare (sampleRate);
                wetSoloGlide.prepare (sampleRate, 8.0f);

                delaySmoothCoef = static_cast<float> (1.0 - std::exp (-1.0 / std::max (1.0, 0.025 * sampleRate)));
                fbSmoothCoef    = static_cast<float> (1.0 - std::exp (-1.0 / std::max (1.0, 0.008 * sampleRate)));
                preXfadeStep    = static_cast<float> (1.0 / std::max (1.0, 0.015 * sampleRate));
                envAtkCoef      = static_cast<float> (1.0 - std::exp (-1.0 / std::max (1.0, 0.0017 * sampleRate)));

                telSampleRate.store (sampleRate, std::memory_order_relaxed);
                reset();
            }

            void reset() noexcept override
            {
                for (auto& band : combs)
                    for (auto& side : band)
                        for (auto& c : side)
                            c.reset();
                for (auto& side : allpasses)
                    for (auto& a : side)
                        a.reset();
                for (auto& d : attackDelay) d.clear();
                for (auto& d : modDelay) d.clear();
                predelay.clear();
                earlyDelay.clear();

                inputHp.clear();
                inputLp.clear();
                for (auto& h : lowCut) h.clear();
                for (auto& f : diffShelf) f.clear();
                for (auto& f : brightShelf) f.clear();
                for (auto& arr : postEq)
                    for (auto& f : arr)
                        f.clear();

                mixGlide.reset();
                widthGlide.reset();
                earlyWidthGlide.reset();
                earlyShareGlide.reset();
                diffusionGlide.reset();
                wetSoloGlide.reset();

                lastLowCut = -1.0f;
                lastInputHp = -1.0f;
                lastInputLp = -1.0f;
                lastDiffFreq = -1.0f;
                lastDiffGain = 999.0f;
                lastBrightGain = 999.0f;
                lastPostHz = { -1.0f, -1.0f, -1.0f };
                lastPostDb = { 999.0f, 999.0f, 999.0f };
                lastPostQ = -1.0f;

                splitLp1 = 0.0f;
                splitLp2 = 0.0f;
                duckEnv = 0.0f;
                modPhase = 0.0;
                preCurSamples = -1.0;
                prePrevSamples = 1.0;
                preXfade = 1.0f;
                wasExtended = false;

                reduction.store (0.0f, std::memory_order_relaxed);
                wetSoloFlag.store (false, std::memory_order_relaxed);
                telPeakOut.store (0.0f, std::memory_order_relaxed);
                telDuckDb.store (0.0f, std::memory_order_relaxed);
                telWriteCursor.store (0u, std::memory_order_relaxed);
                telHasAudio.store (false, std::memory_order_relaxed);
                telWetL.fill (0.0f);
                telWetR.fill (0.0f);
            }

            void setWetSoloEnabled (bool enabled) noexcept
            {
                wetSoloFlag.store (enabled, std::memory_order_relaxed);
            }

            [[nodiscard]] bool wetSoloEnabled() const noexcept
            {
                return wetSoloFlag.load (std::memory_order_relaxed);
            }

            void copyTelemetry (TelemetrySnapshot& out) const noexcept
            {
                const uint32_t cursor = telWriteCursor.load (std::memory_order_acquire);
                const uint32_t mask = static_cast<uint32_t> (telemetryRingSize - 1);
                for (uint32_t i = 0; i < static_cast<uint32_t> (telemetryRingSize); ++i)
                {
                    const uint32_t idx = (cursor + i) & mask;
                    out.wetL[i] = telWetL[idx];
                    out.wetR[i] = telWetR[idx];
                }
                out.outputPeakLinear = telPeakOut.load (std::memory_order_relaxed);
                out.duckDb = telDuckDb.load (std::memory_order_relaxed);
                out.sampleRate = telSampleRate.load (std::memory_order_relaxed);
                out.bpm = telBpm.load (std::memory_order_relaxed);
                out.hasAudio = telHasAudio.load (std::memory_order_relaxed);
                out.wetSoloActive = wetSoloFlag.load (std::memory_order_relaxed);
            }

            [[nodiscard]] std::string saveState() const override
            {
                return "mrReverb:v1";
            }

            void loadState (std::string_view) override
            {
                // Versioned marker accepted; all 39 parameters persist in model::Effect::params.
            }

            void process (float* l, float* r, int n,
                          const float*, const float*, double bpm) noexcept override
            {
                if (n <= 0 || l == nullptr || r == nullptr)
                    return;

                const double safeBpm = (std::isfinite (bpm) && bpm >= 20.0 && bpm <= 400.0) ? bpm : 120.0;
                telBpm.store (safeBpm, std::memory_order_relaxed);

                const float sizeVal      = std::clamp (param (sizeIndex), 0.0f, 1.0f);
                const float dampingVal   = std::clamp (param (dampingIndex), 0.0f, 1.0f);
                const float widthTarget  = std::clamp (param (widthIndex), 0.0f, 1.0f);
                const float preMsFree    = std::clamp (param (predelayIndex), 0.0f, 100.0f);
                const float lowCutHz     = std::clamp (param (lowCutIndex), 20.0f, 1000.0f);
                const float mixTarget    = std::clamp (param (mixIndex), 0.0f, 1.0f);

                const float spaceSec     = std::clamp (param (spaceIndex), 0.2f, 12.0f);
                const bool  followSize   = param (followIndex) >= 0.5f;
                const float rateVal      = std::clamp (param (rateIndex), 0.5f, 2.0f);
                const float brightDb     = std::clamp (param (brightIndex), -12.0f, 12.0f);
                const float charVal      = std::clamp (param (characterIndex), 0.0f, 1.0f);
                const float distVal      = std::clamp (param (distanceIndex), 0.0f, 1.0f);
                const float attackMs     = std::clamp (param (attackIndex), 0.0f, 180.0f);
                const float earlyTarget  = std::clamp (param (earlyIndex), 0.0f, 1.0f);
                const float diffTarget   = std::clamp (param (diffusionIndex), 0.0f, 1.0f);
                const float preFb        = std::clamp (param (feedbackIndex), 0.0f, 0.7f);
                const int   syncChoice   = std::clamp (static_cast<int> (std::lround (param (syncIndex))), 0, 6);
                const float duckVal      = std::clamp (param (duckIndex), 0.0f, 1.0f);
                const float recoverMs    = std::clamp (param (recoverIndex), 25.0f, 1200.0f);
                const float modVal       = std::clamp (param (modIndex), 0.0f, 1.0f);
                const float modHzVal     = std::clamp (param (modHzIndex), 0.1f, 5.0f);
                const float inputLpHz    = std::clamp (param (inputLPIndex), 1000.0f, 20000.0f);
                const float diffFreqHz   = std::clamp (param (diffFreqIndex), 250.0f, 16000.0f);
                const float diffGainDb   = std::clamp (param (diffGainIndex), -36.0f, 0.0f);
                const float earlyWTarget = std::clamp (param (earlyWidthIndex), 0.0f, 1.0f);
                const float decayLowHz   = std::clamp (param (decayLowHzIndex), 30.0f, 340.0f);
                const float decayLowM    = std::clamp (param (decayLowIndex), 0.25f, 2.0f);
                const float decayMidHz   = std::clamp (param (decayMidHzIndex), 360.0f, 3300.0f);
                const float decayMidM    = std::clamp (param (decayMidIndex), 0.25f, 2.0f);
                const float decayHighHz  = std::clamp (param (decayHighHzIndex), 3500.0f, 18000.0f);
                const float decayHighM   = std::clamp (param (decayHighIndex), 0.25f, 2.0f);
                const float postLowHz    = std::clamp (param (postLowHzIndex), 30.0f, 340.0f);
                const float postLowDb    = std::clamp (param (postLowIndex), -18.0f, 18.0f);
                const float postMidHz    = std::clamp (param (postMidHzIndex), 360.0f, 3300.0f);
                const float postMidDb    = std::clamp (param (postMidIndex), -18.0f, 18.0f);
                const float postHighHz   = std::clamp (param (postHighHzIndex), 3500.0f, 18000.0f);
                const float postHighDb   = std::clamp (param (postHighIndex), -18.0f, 18.0f);
                const float postQVal     = std::clamp (param (postQIndex), 0.25f, 6.0f);
                const float inputHpHz    = std::clamp (param (inputHPIndex), 20.0f, 1600.0f);

                const bool wetSolo = wetSoloFlag.load (std::memory_order_relaxed);

                const bool neutralExt =
                    followSize
                    && std::abs (rateVal - 1.0f) < 1.0e-5f
                    && std::abs (brightDb) < 1.0e-4f
                    && charVal < 1.0e-5f
                    && distVal < 1.0e-5f
                    && attackMs < 1.0e-4f
                    && earlyTarget < 1.0e-5f
                    && std::abs (diffTarget - 1.0f) < 1.0e-5f
                    && preFb < 1.0e-5f
                    && syncChoice == 0
                    && duckVal < 1.0e-5f
                    && modVal < 1.0e-5f
                    && inputLpHz >= 19999.0f
                    && std::abs (diffGainDb) < 1.0e-4f
                    && std::abs (decayLowM - 1.0f) < 1.0e-5f
                    && std::abs (decayMidM - 1.0f) < 1.0e-5f
                    && std::abs (decayHighM - 1.0f) < 1.0e-5f
                    && std::abs (postLowDb) < 1.0e-4f
                    && std::abs (postMidDb) < 1.0e-4f
                    && std::abs (postHighDb) < 1.0e-4f
                    && inputHpHz <= 20.05f
                    && ! wetSolo
                    && (! wetSoloGlide.primed || wetSoloGlide.value < 1.0e-5f);

                if (lowCutHz != lastLowCut)
                {
                    lastLowCut = lowCutHz;
                    for (auto& h : lowCut)
                        h.highPass (sampleRate, clampFreq (lastLowCut, sampleRate), 0.7071);
                }

                // ------------------------------------------------------------------ Exact legacy path
                if (neutralExt && ! wasExtended)
                {
                    const float feedback = 0.7f + 0.28f * sizeVal;
                    const float damp = 0.4f * dampingVal;
                    const double pre = static_cast<double> (std::max (1.0f, preMsFree * 0.001f * static_cast<float> (sampleRate)));
                    preCurSamples = pre;
                    prePrevSamples = pre;
                    preXfade = 1.0f;

                    float blockPeak = 0.0f;
                    uint32_t cursor = telWriteCursor.load (std::memory_order_relaxed);
                    const uint32_t mask = static_cast<uint32_t> (telemetryRingSize - 1);

                    for (int i = 0; i < n; ++i)
                    {
                        const float mix = mixGlide.next (mixTarget);
                        const float width = widthGlide.next (widthTarget);
                        const float wet1 = 3.0f * mix * (width / 2.0f + 0.5f);
                        const float wet2 = 3.0f * mix * ((1.0f - width) / 2.0f);
                        const float dry = 1.0f - mix;

                        predelay.push ((l[i] + r[i]) * 0.015f);
                        const float input = predelay.read (pre);
                        float outs[2] = { 0.0f, 0.0f };
                        for (int side = 0; side < 2; ++side)
                        {
                            float acc = 0.0f;
                            for (auto& c : combs[0][static_cast<size_t> (side)])
                                acc += c.runLegacy (input, feedback, damp);
                            for (auto& a : allpasses[static_cast<size_t> (side)])
                                acc = a.run (acc);
                            outs[side] = lowCut[static_cast<size_t> (side)].run (acc);
                        }
                        const float dl = l[i], dr = r[i];
                        l[i] = outs[0] * wet1 + outs[1] * wet2 + dl * dry;
                        r[i] = outs[1] * wet1 + outs[0] * wet2 + dr * dry;

                        // Telemetry only (read-only on wet return before Mix)
                        const float wScale1 = 3.0f * (width / 2.0f + 0.5f);
                        const float wScale2 = 3.0f * ((1.0f - width) / 2.0f);
                        telWetL[cursor] = outs[0] * wScale1 + outs[1] * wScale2;
                        telWetR[cursor] = outs[1] * wScale1 + outs[0] * wScale2;
                        cursor = (cursor + 1u) & mask;
                        blockPeak = std::max ({ blockPeak, std::abs (l[i]), std::abs (r[i]) });
                    }

                    telWriteCursor.store (cursor, std::memory_order_release);
                    telPeakOut.store (blockPeak, std::memory_order_relaxed);
                    telDuckDb.store (0.0f, std::memory_order_relaxed);
                    reduction.store (0.0f, std::memory_order_relaxed);
                    if (blockPeak > 1.0e-7f)
                        telHasAudio.store (true, std::memory_order_relaxed);
                    return;
                }

                // ------------------------------------------------------------------ Extended v5.1 path
                wasExtended = ! neutralExt;

                // Update filter coefficients only when changed
                const bool useInputHp = inputHpHz > 20.05f;
                if (useInputHp && std::abs (inputHpHz - lastInputHp) > 1.0e-3f)
                {
                    lastInputHp = inputHpHz;
                    inputHp.highPass (sampleRate, clampFreq (inputHpHz, sampleRate), 0.7071);
                }
                const bool useInputLp = inputLpHz < 19999.0f;
                if (useInputLp && std::abs (inputLpHz - lastInputLp) > 1.0e-2f)
                {
                    lastInputLp = inputLpHz;
                    inputLp.lowPass (sampleRate, clampFreq (inputLpHz, sampleRate), 0.7071);
                }
                const bool useDiffShelf = std::abs (diffGainDb) > 1.0e-3f;
                if (useDiffShelf && (std::abs (diffFreqHz - lastDiffFreq) > 1.0e-2f || std::abs (diffGainDb - lastDiffGain) > 1.0e-3f))
                {
                    lastDiffFreq = diffFreqHz;
                    lastDiffGain = diffGainDb;
                    const double fc = clampFreq (diffFreqHz, sampleRate);
                    for (auto& f : diffShelf)
                        f.highShelf (sampleRate, fc, diffGainDb);
                }
                const float combinedBrightDb = brightDb - distVal * 6.0f;
                const bool useBrightShelf = std::abs (combinedBrightDb) > 1.0e-3f;
                if (useBrightShelf && std::abs (combinedBrightDb - lastBrightGain) > 1.0e-3f)
                {
                    lastBrightGain = combinedBrightDb;
                    const double fc = clampFreq (4200.0, sampleRate);
                    for (auto& f : brightShelf)
                        f.highShelf (sampleRate, fc, combinedBrightDb);
                }

                const std::array<float, 3> postHz { postLowHz, postMidHz, postHighHz };
                const std::array<float, 3> postDb { postLowDb, postMidDb, postHighDb };
                std::array<bool, 3> usePost { false, false, false };
                for (int b = 0; b < 3; ++b)
                {
                    usePost[static_cast<size_t> (b)] = std::abs (postDb[static_cast<size_t> (b)]) > 1.0e-3f;
                    if (! usePost[static_cast<size_t> (b)])
                        continue;
                    const bool changed = std::abs (postHz[static_cast<size_t> (b)] - lastPostHz[static_cast<size_t> (b)]) > 1.0e-2f
                                      || std::abs (postDb[static_cast<size_t> (b)] - lastPostDb[static_cast<size_t> (b)]) > 1.0e-3f
                                      || (b == 1 && std::abs (postQVal - lastPostQ) > 1.0e-3f);
                    if (changed)
                    {
                        lastPostHz[static_cast<size_t> (b)] = postHz[static_cast<size_t> (b)];
                        lastPostDb[static_cast<size_t> (b)] = postDb[static_cast<size_t> (b)];
                        if (b == 1) lastPostQ = postQVal;
                        const double fc = clampFreq (postHz[static_cast<size_t> (b)], sampleRate);
                        for (int side = 0; side < 2; ++side)
                        {
                            auto& f = postEq[static_cast<size_t> (side)][static_cast<size_t> (b)];
                            if (b == 0)      f.lowShelf  (sampleRate, fc, postDb[0]);
                            else if (b == 1) f.peak      (sampleRate, fc, postQVal, postDb[1]);
                            else             f.highShelf (sampleRate, fc, postDb[2]);
                        }
                    }
                }

                // Effective pre-delay target in samples (crossfaded on step/mode/tempo changes)
                const double targetPreMs = effectivePreDelayMs (preMsFree, syncChoice, safeBpm);
                const double maxPreSamp = static_cast<double> (predelay.data.size() - 4);
                const double targetPreSamp = std::clamp (targetPreMs * 0.001 * sampleRate, 1.0, maxPreSamp);
                if (preCurSamples < 0.0)
                {
                    preCurSamples = targetPreSamp;
                    prePrevSamples = targetPreSamp;
                    preXfade = 1.0f;
                }
                else if (std::abs (targetPreSamp - preCurSamples) > 0.25)
                {
                    prePrevSamples = preCurSamples;
                    preCurSamples = targetPreSamp;
                    preXfade = 0.0f;
                }

                // Tank timing and per-band comb parameters
                const float damp = 0.4f * dampingVal;
                const bool splitBands = std::abs (decayLowM - 1.0f) > 1.0e-4f
                                     || std::abs (decayMidM - 1.0f) > 1.0e-4f
                                     || std::abs (decayHighM - 1.0f) > 1.0e-4f;
                const float splitA1 = splitBands
                    ? static_cast<float> (1.0 - std::exp (-tau * clampFreq (std::sqrt (static_cast<double> (decayLowHz) * decayMidHz), sampleRate) / sampleRate))
                    : 0.0f;
                const float splitA2 = splitBands
                    ? static_cast<float> (1.0 - std::exp (-tau * clampFreq (std::sqrt (static_cast<double> (decayMidHz) * decayHighHz), sampleRate) / sampleRate))
                    : 0.0f;

                const double baseSec = effectiveSpaceSeconds (sizeVal, spaceSec, followSize);
                const float origFb = 0.7f + 0.28f * sizeVal;
                const float sizeScale = followSize ? 1.0f : (0.64f + 0.60f * sizeVal);
                const std::array<float, 3> bandMults { decayLowM, decayMidM, decayHighM };

                std::array<std::array<std::array<float, 8>, 2>, 3> combTargetFb {};
                std::array<std::array<float, 8>, 2> combTargetDel {};
                for (int side = 0; side < 2; ++side)
                {
                    for (int i = 0; i < 8; ++i)
                    {
                        const float nom = static_cast<float> (combs[0][static_cast<size_t> (side)][static_cast<size_t> (i)].nomLen);
                        const float del = std::max (4.0f, nom * sizeScale);
                        combTargetDel[static_cast<size_t> (side)][static_cast<size_t> (i)] = del;
                        const double loopSec = static_cast<double> (del) / sampleRate;
                        const int activeBands = splitBands ? 3 : 1;
                        for (int b = 0; b < activeBands; ++b)
                        {
                            const float mult = splitBands ? bandMults[static_cast<size_t> (b)] : 1.0f;
                            const bool exactLegacyComb = followSize && std::abs (rateVal - 1.0f) < 1.0e-5f && std::abs (mult - 1.0f) < 1.0e-5f;
                            if (exactLegacyComb)
                            {
                                combTargetFb[static_cast<size_t> (b)][static_cast<size_t> (side)][static_cast<size_t> (i)] = origFb;
                            }
                            else
                            {
                                const double targetSec = std::clamp (baseSec * static_cast<double> (rateVal) * static_cast<double> (mult), 0.04, 60.0);
                                const double g = std::min (0.997, std::pow (10.0, -3.0 * loopSec / targetSec));
                                combTargetFb[static_cast<size_t> (b)][static_cast<size_t> (side)][static_cast<size_t> (i)] = static_cast<float> (g);
                            }
                        }
                    }
                }

                // Early reflections taps (precomputed once per block)
                std::array<std::array<double, 8>, 2> erDelaySamp {};
                std::array<std::array<float, 8>, 2> erGain {};
                const bool runEarly = earlyTarget > 1.0e-5f || (earlyShareGlide.primed && earlyShareGlide.value > 1.0e-5f);
                if (runEarly)
                {
                    for (int side = 0; side < 2; ++side)
                    {
                        const auto taps = earlyTaps (sizeVal, distVal, side);
                        for (int k = 0; k < 8; ++k)
                        {
                            erDelaySamp[static_cast<size_t> (side)][static_cast<size_t> (k)] = std::max (1.0, taps[static_cast<size_t> (k)].timeMs * 0.001 * sampleRate);
                            erGain[static_cast<size_t> (side)][static_cast<size_t> (k)] = taps[static_cast<size_t> (k)].gain * 1.65f;
                        }
                    }
                }

                const double attackSamples = std::clamp (static_cast<double> (attackMs) * 0.001 * sampleRate, 0.0, static_cast<double> (attackDelay[0].data.size() - 4));
                const bool useAttack = attackSamples >= 1.0;

                const double modDepthSec = static_cast<double> (modVal) * 0.006 + static_cast<double> (charVal) * 0.0025;
                const bool useMod = modDepthSec > 1.0e-6;
                const double modPhaseInc = tau * static_cast<double> (modHzVal) / sampleRate;

                const float envRelCoef = static_cast<float> (1.0 - std::exp (-1.0 / std::max (1.0, static_cast<double> (recoverMs) * 0.001 * sampleRate)));
                const float dryDistGain = 1.0f - distVal * 0.45f;

                float blockPeak = 0.0f;
                float lastDuckGain = 1.0f;
                uint32_t cursor = telWriteCursor.load (std::memory_order_relaxed);
                const uint32_t mask = static_cast<uint32_t> (telemetryRingSize - 1);

                for (int i = 0; i < n; ++i)
                {
                    const float dl = l[i];
                    const float dr = r[i];

                    // Stereo-linked self-ducking detector driven by incoming dry program
                    const float inMag = std::max (std::abs (dl), std::abs (dr));
                    duckEnv += (inMag - duckEnv) * (inMag > duckEnv ? envAtkCoef : envRelCoef);
                    if (duckEnv < 1.0e-18f) duckEnv = 0.0f;
                    const float duckGain = 1.0f - duckVal * std::min (1.0f, duckEnv * 5.0f);
                    lastDuckGain = duckGain;

                    // Wet input sum + optional input HP/LP
                    float feed = (dl + dr) * 0.015f;
                    if (useInputHp) feed = inputHp.run (feed);
                    if (useInputLp) feed = inputLp.run (feed);

                    // Pre-delay with smooth tap crossfade & bounded feedback (delay >= 1 sample -> no ZDF loop)
                    float delayed = predelay.read (preCurSamples);
                    if (preXfade < 1.0f)
                    {
                        const float prevDelayed = predelay.read (prePrevSamples);
                        delayed = prevDelayed + (delayed - prevDelayed) * preXfade;
                        preXfade = std::min (1.0f, preXfade + preXfadeStep);
                    }
                    const float prePush = feed + preFb * delayed;
                    predelay.push (std::isfinite (prePush) ? std::clamp (prePush, -8.0f, 8.0f) : 0.0f);

                    // Early reflection buffer feed
                    earlyDelay.push (delayed);

                    // 3-band Decay EQ split (exact unity sum: lo + mi + hi == delayed)
                    float bIn[3] { delayed, 0.0f, 0.0f };
                    if (splitBands)
                    {
                        splitLp1 += splitA1 * (delayed - splitLp1);
                        splitLp2 += splitA2 * (delayed - splitLp2);
                        bIn[0] = splitLp1;
                        bIn[1] = splitLp2 - splitLp1;
                        bIn[2] = delayed - splitLp2;
                    }

                    const float mix        = mixGlide.next (mixTarget);
                    const float width      = widthGlide.next (widthTarget);
                    const float earlyWidth = earlyWidthGlide.next (earlyWTarget);
                    const float earlyShare = earlyShareGlide.next (earlyTarget);
                    const float diffAmt    = diffusionGlide.next (diffTarget);
                    const float soloAmt    = wetSoloGlide.next (wetSolo ? 1.0f : 0.0f);

                    float earlyLR[2] { 0.0f, 0.0f };
                    float lateLR[2]  { 0.0f, 0.0f };

                    for (int side = 0; side < 2; ++side)
                    {
                        const size_t sIdx = static_cast<size_t> (side);
                        float tankOut = 0.0f;
                        const int activeBands = splitBands ? 3 : 1;
                        for (int b = 0; b < activeBands; ++b)
                        {
                            const size_t bIdx = static_cast<size_t> (b);
                            const float binVal = bIn[b];
                            for (int k = 0; k < 8; ++k)
                            {
                                const size_t kIdx = static_cast<size_t> (k);
                                tankOut += combs[bIdx][sIdx][kIdx].runExtended (
                                    binVal,
                                    combTargetFb[bIdx][sIdx][kIdx],
                                    damp,
                                    combTargetDel[sIdx][kIdx],
                                    delaySmoothCoef,
                                    fbSmoothCoef);
                            }
                        }

                        // Diffusion blend: raw comb output vs 4-allpass cascade
                        const float bare = tankOut;
                        float diffused = tankOut;
                        for (auto& a : allpasses[sIdx])
                            diffused = a.run (diffused);
                        float lateSig = diffAmt * diffused + (1.0f - diffAmt) * bare;

                        // Late diffusion high shelf
                        if (useDiffShelf)
                            lateSig = diffShelf[sIdx].run (lateSig);

                        // Attack onset spread (0..180 ms)
                        attackDelay[sIdx].push (lateSig);
                        if (useAttack)
                        {
                            const float halfTap = attackDelay[sIdx].read (std::max (1.0, attackSamples * 0.5));
                            const float fullTap = attackDelay[sIdx].read (std::max (1.0, attackSamples));
                            lateSig = 0.2f * lateSig + 0.5f * halfTap + 0.3f * fullTap;
                        }

                        // Bounded fractional modulation + Character chorus
                        modDelay[sIdx].push (lateSig);
                        if (useMod)
                        {
                            const double modSamp = std::max (1.0, modDepthSec * sampleRate * (1.08 + std::sin (modPhase + static_cast<double> (side) * 2.1)));
                            lateSig = modDelay[sIdx].read (modSamp);
                        }
                        lateLR[side] = lateSig;

                        // 8 staggered stereo early taps
                        if (runEarly)
                        {
                            float erAcc = 0.0f;
                            for (int k = 0; k < 8; ++k)
                                erAcc += earlyDelay.read (erDelaySamp[sIdx][static_cast<size_t> (k)]) * erGain[sIdx][static_cast<size_t> (k)];
                            earlyLR[side] = erAcc;
                        }
                    }

                    if (useMod)
                    {
                        modPhase += modPhaseInc;
                        if (modPhase >= tau)
                            modPhase -= tau;
                    }

                    // Stereo width matrices, early/late blend, self-ducking, and return filters
                    float wetLR[2] { 0.0f, 0.0f };
                    for (int side = 0; side < 2; ++side)
                    {
                        const int other = 1 - side;
                        const size_t sIdx = static_cast<size_t> (side);
                        const float eSide = earlyLR[side] * (0.5f + earlyWidth * 0.5f) + earlyLR[other] * (0.5f - earlyWidth * 0.5f);
                        const float lSide = lateLR[side]  * (0.5f + width * 0.5f)      + lateLR[other]  * (0.5f - width * 0.5f);
                        float w = 3.0f * (eSide * earlyShare + lSide * (1.0f - earlyShare)) * duckGain;
                        w = lowCut[sIdx].run (w);
                        if (useBrightShelf)
                            w = brightShelf[sIdx].run (w);
                        for (int b = 0; b < 3; ++b)
                            if (usePost[static_cast<size_t> (b)])
                                w = postEq[sIdx][static_cast<size_t> (b)].run (w);
                        wetLR[side] = std::isfinite (w) ? w : 0.0f;
                    }

                    // Final dry/wet blend + optional transient Wet solo (soft-guarded against unexpected blasts)
                    const float normL = dl * (1.0f - mix) * dryDistGain + wetLR[0] * mix;
                    const float normR = dr * (1.0f - mix) * dryDistGain + wetLR[1] * mix;

                    float outL = normL;
                    float outR = normR;
                    if (soloAmt > 1.0e-5f)
                    {
                        const float guardL = std::abs (wetLR[0]) > 1.5f ? (1.5f * std::tanh (wetLR[0] / 1.5f)) : wetLR[0];
                        const float guardR = std::abs (wetLR[1]) > 1.5f ? (1.5f * std::tanh (wetLR[1] / 1.5f)) : wetLR[1];
                        outL = normL * (1.0f - soloAmt) + guardL * soloAmt;
                        outR = normR * (1.0f - soloAmt) + guardR * soloAmt;
                    }

                    l[i] = std::isfinite (outL) ? outL : 0.0f;
                    r[i] = std::isfinite (outR) ? outR : 0.0f;

                    telWetL[cursor] = wetLR[0];
                    telWetR[cursor] = wetLR[1];
                    cursor = (cursor + 1u) & mask;
                    blockPeak = std::max ({ blockPeak, std::abs (l[i]), std::abs (r[i]) });
                }

                const float duckDbVal = duckVal > 1.0e-5f
                    ? static_cast<float> (20.0 * std::log10 (std::max (1.0e-4, static_cast<double> (lastDuckGain))))
                    : 0.0f;
                telWriteCursor.store (cursor, std::memory_order_release);
                telPeakOut.store (blockPeak, std::memory_order_relaxed);
                telDuckDb.store (duckDbVal, std::memory_order_relaxed);
                reduction.store (duckDbVal, std::memory_order_relaxed);
                if (blockPeak > 1.0e-7f)
                    telHasAudio.store (true, std::memory_order_relaxed);
            }

        private:
            double sampleRate = 48000.0;
            std::array<std::array<std::array<Comb, 8>, 2>, 3> combs {};
            std::array<std::array<Allpass, 4>, 2> allpasses {};
            DelayLine predelay {};
            DelayLine earlyDelay {};
            std::array<DelayLine, 2> attackDelay {};
            std::array<DelayLine, 2> modDelay {};

            Biquad inputHp {}, inputLp {};
            std::array<Biquad, 2> lowCut {};
            std::array<Biquad, 2> diffShelf {};
            std::array<Biquad, 2> brightShelf {};
            std::array<std::array<Biquad, 3>, 2> postEq {};

            Glide mixGlide {}, widthGlide {}, earlyWidthGlide {}, earlyShareGlide {}, diffusionGlide {}, wetSoloGlide {};

            float lastLowCut = -1.0f;
            float lastInputHp = -1.0f;
            float lastInputLp = -1.0f;
            float lastDiffFreq = -1.0f;
            float lastDiffGain = 999.0f;
            float lastBrightGain = 999.0f;
            std::array<float, 3> lastPostHz { -1.0f, -1.0f, -1.0f };
            std::array<float, 3> lastPostDb { 999.0f, 999.0f, 999.0f };
            float lastPostQ = -1.0f;

            float delaySmoothCoef = 0.001f;
            float fbSmoothCoef = 0.003f;
            float preXfadeStep = 0.002f;
            float envAtkCoef = 0.012f;

            float splitLp1 = 0.0f;
            float splitLp2 = 0.0f;
            float duckEnv = 0.0f;
            double modPhase = 0.0;
            double preCurSamples = -1.0;
            double prePrevSamples = 1.0;
            float preXfade = 1.0f;
            bool wasExtended = false;

            std::atomic<bool> wetSoloFlag { false };
            std::array<float, static_cast<size_t> (telemetryRingSize)> telWetL {};
            std::array<float, static_cast<size_t> (telemetryRingSize)> telWetR {};
            std::atomic<uint32_t> telWriteCursor { 0u };
            std::atomic<float> telPeakOut { 0.0f };
            std::atomic<float> telDuckDb { 0.0f };
            std::atomic<double> telSampleRate { 48000.0 };
            std::atomic<double> telBpm { 120.0 };
            std::atomic<bool> telHasAudio { false };
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        using P = ParamSpec;
        static const std::vector<ParamSpec> list {
            // Original 6 parameters (indices 0..5 -- preserved verbatim)
            P { "size",        "Size",         "%",  0.0f,     1.0f,     0.6f,     false, false, nullptr },
            P { "damping",     "Damping",      "%",  0.0f,     1.0f,     0.5f,     false, false, nullptr },
            P { "width",       "Width",        "%",  0.0f,     1.0f,     1.0f,     false, false, nullptr },
            P { "predelay",    "Pre-delay",    "ms", 0.0f,     100.0f,   10.0f,    false, false, nullptr },
            P { "lowCut",      "Low cut",      "Hz", 20.0f,    1000.0f,  150.0f,   true,  false, nullptr },
            P { "mix",         "Mix",          "%",  0.0f,     1.0f,     0.25f,    false, false, nullptr },

            // 33 v5.1 extension parameters (indices 6..38)
            P { "space",       "Space",        "s",  0.2f,     12.0f,    1.52f,    true,  false, nullptr },
            P { "follow",      "Follow size",  "",   0.0f,     1.0f,     1.0f,     false, false, "Manual|Follow size" },
            P { "rate",        "Decay rate",   "%",  0.5f,     2.0f,     1.0f,     true,  false, nullptr },
            P { "bright",      "Brightness",   "dB", -12.0f,   12.0f,    0.0f,     false, false, nullptr },
            P { "character",   "Character",    "%",  0.0f,     1.0f,     0.0f,     false, false, nullptr },
            P { "distance",    "Distance",     "%",  0.0f,     1.0f,     0.0f,     false, false, nullptr },
            P { "attack",      "Attack",       "ms", 0.0f,     180.0f,   0.0f,     false, false, nullptr },
            P { "early",       "Early / late", "%",  0.0f,     1.0f,     0.0f,     false, false, nullptr },
            P { "diffusion",   "Diffusion",    "%",  0.0f,     1.0f,     1.0f,     false, false, nullptr },
            P { "feedback",    "Feedback",     "%",  0.0f,     0.7f,     0.0f,     false, false, nullptr },
            P { "sync",        "Sync",         "",   0.0f,     6.0f,     0.0f,     false, false, "Free|1/64|1/32|1/16T|1/16|1/8|1/4" },
            P { "duck",        "Ducker",       "%",  0.0f,     1.0f,     0.0f,     false, false, nullptr },
            P { "recover",     "Recovery",     "ms", 25.0f,    1200.0f,  250.0f,   true,  false, nullptr },
            P { "mod",         "Mod depth",    "%",  0.0f,     1.0f,     0.0f,     false, false, nullptr },
            P { "modHz",       "Mod rate",     "Hz", 0.1f,     5.0f,     0.65f,    true,  false, nullptr },
            P { "inputLP",     "Input LP",     "Hz", 1000.0f,  20000.0f, 20000.0f, true,  false, nullptr },
            P { "diffFreq",    "Diff. freq",   "Hz", 250.0f,   16000.0f, 2800.0f,  true,  false, nullptr },
            P { "diffGain",    "Diff. gain",   "dB", -36.0f,   0.0f,     0.0f,     false, false, nullptr },
            P { "earlyWidth",  "Early width",  "%",  0.0f,     1.0f,     1.0f,     false, false, nullptr },
            P { "decayLowHz",  "Low freq",     "Hz", 30.0f,    340.0f,   150.0f,   true,  false, nullptr },
            P { "decayLow",    "Low time",     "%",  0.25f,    2.0f,     1.0f,     true,  false, nullptr },
            P { "decayMidHz",  "Mid freq",     "Hz", 360.0f,   3300.0f,  1250.0f,  true,  false, nullptr },
            P { "decayMid",    "Mid time",     "%",  0.25f,    2.0f,     1.0f,     true,  false, nullptr },
            P { "decayHighHz", "High freq",    "Hz", 3500.0f,  18000.0f, 7600.0f,  true,  false, nullptr },
            P { "decayHigh",   "High time",    "%",  0.25f,    2.0f,     1.0f,     true,  false, nullptr },
            P { "postLowHz",   "Low freq",     "Hz", 30.0f,    340.0f,   150.0f,   true,  false, nullptr },
            P { "postLow",     "Low gain",     "dB", -18.0f,   18.0f,    0.0f,     false, false, nullptr },
            P { "postMidHz",   "Mid freq",     "Hz", 360.0f,   3300.0f,  1250.0f,  true,  false, nullptr },
            P { "postMid",     "Mid gain",     "dB", -18.0f,   18.0f,    0.0f,     false, false, nullptr },
            P { "postHighHz",  "High freq",    "Hz", 3500.0f,  18000.0f, 7600.0f,  true,  false, nullptr },
            P { "postHigh",    "High gain",    "dB", -18.0f,   18.0f,    0.0f,     false, false, nullptr },
            P { "postQ",       "Bell Q",       "",   0.25f,    6.0f,     1.0f,     true,  false, nullptr },
            P { "inputHP",     "Input HP",     "Hz", 20.0f,    1600.0f,  20.0f,    true,  false, nullptr }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrReverbProcessor>();
    }

    bool readTelemetry (const Effect& fx, TelemetrySnapshot& out) noexcept
    {
        if (fx.type() != EffectType::reverb)
            return false;
        const auto* rev = dynamic_cast<const MrReverbProcessor*> (&fx);
        if (rev == nullptr)
            return false;
        rev->copyTelemetry (out);
        return true;
    }

    void setWetSolo (Effect& fx, bool enabled) noexcept
    {
        if (fx.type() != EffectType::reverb)
            return;
        if (auto* rev = dynamic_cast<MrReverbProcessor*> (&fx))
            rev->setWetSoloEnabled (enabled);
    }

    bool isWetSolo (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::reverb)
            return false;
        if (const auto* rev = dynamic_cast<const MrReverbProcessor*> (&fx))
            return rev->wetSoloEnabled();
        return false;
    }

    double syncDivisionBeats (int syncChoice) noexcept
    {
        static constexpr std::array<double, 7> kBeats { 0.0, 0.0625, 0.125, 1.0 / 6.0, 0.25, 0.5, 1.0 };
        const int idx = std::clamp (syncChoice, 0, 6);
        return kBeats[static_cast<size_t> (idx)];
    }

    double effectivePreDelayMs (float freePredelayMs, int syncChoice, double bpm) noexcept
    {
        const int idx = std::clamp (syncChoice, 0, 6);
        if (idx == 0)
            return std::clamp (static_cast<double> (freePredelayMs), 0.0, 100.0);
        const double safeBpm = (std::isfinite (bpm) && bpm >= 20.0 && bpm <= 400.0) ? bpm : 120.0;
        return (60000.0 / safeBpm) * syncDivisionBeats (idx);
    }

    double linkedDecaySeconds (float size) noexcept
    {
        const double s = std::clamp (static_cast<double> (size), 0.0, 1.0);
        const double fb = 0.7 + 0.28 * s;
        return -3.0 * (kMeanCombSamples44k1 / 44100.0) / std::log10 (fb);
    }

    double effectiveSpaceSeconds (float size, float manualSpaceSec, bool followSize) noexcept
    {
        if (followSize)
            return linkedDecaySeconds (size);
        return std::clamp (static_cast<double> (manualSpaceSec), 0.2, 12.0);
    }

    double effectiveTailSeconds (float size, float manualSpaceSec, bool followSize, float decayRate) noexcept
    {
        const double r = std::clamp (static_cast<double> (decayRate), 0.5, 2.0);
        return effectiveSpaceSeconds (size, manualSpaceSec, followSize) * r;
    }

    std::array<EarlyTap, 8> earlyTaps (float size, float distance, int side) noexcept
    {
        std::array<EarlyTap, 8> out {};
        const double s = std::clamp (static_cast<double> (size), 0.0, 1.0);
        const double d = std::clamp (static_cast<double> (distance), 0.0, 1.0);
        const int ch = side != 0 ? 1 : 0;
        for (int i = 0; i < 8; ++i)
        {
            const bool sameSide = (i % 2) == ch;
            const double tMs = kEarlySeedMs[static_cast<size_t> (i)] * (0.38 + s) * (1.0 + 0.24 * d) + (sameSide ? 1.0 : 4.0);
            const float g = static_cast<float> ((0.88 - static_cast<double> (i) * 0.084) * (sameSide ? 1.0 : 0.58));
            out[static_cast<size_t> (i)] = { tMs, g };
        }
        return out;
    }

    double postEqBandMagnitudeDb (int band, double freqHz,
                                  float bandFreqHz, float bandGainDb, float postQ,
                                  double sampleRate) noexcept
    {
        if (std::abs (bandGainDb) < 1.0e-4f)
            return 0.0;
        Biquad bq;
        const double fc = clampFreq (bandFreqHz, sampleRate);
        if (band == 0)
            bq.lowShelf (sampleRate, fc, bandGainDb);
        else if (band == 1)
            bq.peak (sampleRate, fc, std::clamp (static_cast<double> (postQ), 0.25, 6.0), bandGainDb);
        else
            bq.highShelf (sampleRate, fc, bandGainDb);
        return biquadMagDb (bq, freqHz, sampleRate);
    }

    double postEqCombinedMagnitudeDb (double freqHz,
                                      float lowHz, float lowDb,
                                      float midHz, float midDb, float midQ,
                                      float highHz, float highDb,
                                      double sampleRate) noexcept
    {
        return postEqBandMagnitudeDb (0, freqHz, lowHz, lowDb, 0.7071f, sampleRate)
             + postEqBandMagnitudeDb (1, freqHz, midHz, midDb, midQ, sampleRate)
             + postEqBandMagnitudeDb (2, freqHz, highHz, highDb, 0.7071f, sampleRate);
    }

    double diffusionShelfMagnitudeDb (double freqHz, float diffFreqHz, float diffGainDb, double sampleRate) noexcept
    {
        if (std::abs (diffGainDb) < 1.0e-4f)
            return 0.0;
        Biquad bq;
        bq.highShelf (sampleRate, clampFreq (diffFreqHz, sampleRate), diffGainDb);
        return biquadMagDb (bq, freqHz, sampleRate);
    }

    double decayEqMultiplierAt (double freqHz,
                                float lowHz, float lowMult,
                                float midHz, float midMult,
                                float highHz, float highMult) noexcept
    {
        const double f = std::clamp (freqHz, 20.0, 20000.0);
        const double fLo = std::max (20.0, static_cast<double> (lowHz));
        const double fMi = std::max (fLo + 1.0, static_cast<double> (midHz));
        const double fHi = std::max (fMi + 1.0, static_cast<double> (highHz));
        auto mapY = [] (double mult) -> double
        {
            const double m = std::clamp (mult, 0.25, 2.0);
            return (m >= 1.0 ? 80.0 : 40.0) * std::log2 (m);
        };
        auto invY = [] (double y) -> double
        {
            return std::pow (2.0, y / (y >= 0.0 ? 80.0 : 40.0));
        };
        double y = 0.0;
        if (f <= fMi)
        {
            double u = std::clamp (std::log (f / fLo) / std::log (fMi / fLo), 0.0, 1.0);
            u = u * u * (3.0 - 2.0 * u);
            y = mapY (lowMult) * (1.0 - u) + mapY (midMult) * u;
        }
        else
        {
            double u = std::clamp (std::log (f / fMi) / std::log (fHi / fMi), 0.0, 1.0);
            u = u * u * (3.0 - 2.0 * u);
            y = mapY (midMult) * (1.0 - u) + mapY (highMult) * u;
        }
        return std::clamp (invY (y), 0.25, 2.0);
    }

    ImpulseTrace computeImpulseTrace (const std::array<float, static_cast<size_t> (paramCount)>& values,
                                      double bpm,
                                      double sampleRate)
    {
        ImpulseTrace trace {};
        const double sr = std::clamp (sampleRate, 22050.0, 96000.0);
        const double preMs = effectivePreDelayMs (values[predelayIndex], static_cast<int> (std::lround (values[syncIndex])), bpm);
        const double tailSec = effectiveTailSeconds (values[sizeIndex], values[spaceIndex], values[followIndex] >= 0.5f, values[rateIndex]);
        const double cutMs = std::max (140.0, preMs + 128.0);
        const double endMs = std::max (cutMs + 100.0, preMs + tailSec * 1000.0);
        const double renderMs = std::min (preMs + std::min (4500.0, tailSec * 1000.0) + 180.0, 5200.0);
        const int totalSamples = std::clamp (static_cast<int> (std::ceil (renderMs * 0.001 * sr)), 2048, static_cast<int> (sr * 5.2));

        MrReverbProcessor probe;
        probe.prepare (sr, 512);
        for (int i = 0; i < paramCount; ++i)
            probe.setParam (i, values[static_cast<size_t> (i)]);
        // Probe wet path cleanly (full wet, no ducking distortion on unit impulse)
        probe.setParam (mixIndex, 1.0f);
        probe.setParam (duckIndex, 0.0f);

        std::vector<float> bufL (static_cast<size_t> (totalSamples), 0.0f);
        std::vector<float> bufR (static_cast<size_t> (totalSamples), 0.0f);
        bufL[0] = 1.0f;
        bufR[0] = 1.0f;

        for (int pos = 0; pos < totalSamples; pos += 512)
        {
            const int chunk = std::min (512, totalSamples - pos);
            probe.process (bufL.data() + pos, bufR.data() + pos, chunk, nullptr, nullptr, bpm);
        }

        auto fillBins = [&] (const std::vector<float>& ch, std::array<float, static_cast<size_t> (ImpulseTrace::binCount)>& dst)
        {
            dst.fill (0.0f);
            float maxVal = 1.0e-8f;
            for (int i = 0; i < totalSamples; ++i)
            {
                const double tMs = static_cast<double> (i) * 1000.0 / sr;
                const int bin = static_cast<int> (std::floor (tMs <= cutMs
                    ? (150.0 * tMs / cutMs)
                    : (150.0 + 175.0 * (tMs - cutMs) / std::max (1.0, endMs - cutMs))));
                if (bin >= ImpulseTrace::binCount)
                    break;
                if (bin >= 0)
                {
                    const float a = std::abs (ch[static_cast<size_t> (i)]);
                    if (a > dst[static_cast<size_t> (bin)])
                        dst[static_cast<size_t> (bin)] = a;
                    if (a > maxVal)
                        maxVal = a;
                }
            }
            for (float& v : dst)
                v = std::pow (v / maxVal, 0.56f);
        };

        fillBins (bufL, trace.left);
        fillBins (bufR, trace.right);
        return trace;
    }
}
