#include <ms/dsp/MrCompero.h>

#include "Biquad.h"
#include "Glide.h"
#include "Oversampler4.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ms::dsp::mrCompero
{
    namespace
    {
        constexpr double kTwoPi = 6.28318530717958647692;
        constexpr float  kMaxGrDb = -40.0f;

        [[nodiscard]] inline float sanitize (float x) noexcept
        {
            if (! std::isfinite (x))
                return 0.0f;
            if (std::fabs (x) < 1.0e-20f)
                return 0.0f;
            return std::clamp (x, -16.0f, 16.0f);
        }

        [[nodiscard]] inline float flushDenormal (float x) noexcept
        {
            return (std::isfinite (x) && std::fabs (x) >= 1.0e-20f) ? x : 0.0f;
        }

        [[nodiscard]] inline float dbToGain (float db) noexcept
        {
            return std::pow (10.0f, db * 0.05f);
        }

        [[nodiscard]] inline float gainToDb (float g) noexcept
        {
            return g > 1.0e-6f ? 20.0f * std::log10 (g) : -120.0f;
        }

        [[nodiscard]] inline float timeCoef (float timeMs, double sr) noexcept
        {
            const double samples = std::max (1.0, static_cast<double> (timeMs) * 0.001 * std::max (8000.0, sr));
            return static_cast<float> (1.0 - std::exp (-1.0 / samples));
        }

        inline void updateGlideRate (detail::Glide& g, double sr, float timeMs) noexcept
        {
            const float samples = std::max (1.0f, timeMs * 0.001f * static_cast<float> (std::max (8000.0, sr)));
            g.coef = 1.0f - std::exp (-1.0f / samples);
        }

        /** Linear bounded-slope ramp for click-free binary crossfades (exact 10 ms settlement). */
        struct LinearRamp
        {
            float value = 0.0f;
            float step  = 1.0f;
            bool  primed = false;

            void prepare (double sr, float timeMs = 10.0f) noexcept
            {
                const float samples = std::max (1.0f, timeMs * 0.001f * static_cast<float> (std::max (8000.0, sr)));
                step = 1.0f / samples;
                primed = false;
            }

            void setRate (double sr, float timeMs = 10.0f) noexcept
            {
                const float samples = std::max (1.0f, timeMs * 0.001f * static_cast<float> (std::max (8000.0, sr)));
                step = 1.0f / samples;
            }

            void reset() noexcept { primed = false; }

            float next (float target) noexcept
            {
                if (! primed)
                {
                    value = target;
                    primed = true;
                    return value;
                }
                const float diff = target - value;
                if (std::fabs (diff) <= step)
                    value = target;
                else
                    value += (diff > 0.0f ? step : -step);
                return value;
            }
        };

        /** First-order ~15 Hz DC blocker for clean wet path (zero residual DC offset). */
        struct DcBlocker
        {
            void prepare (double sr) noexcept
            {
                r = static_cast<float> (std::clamp (1.0 - (kTwoPi * 15.0 / std::max (8000.0, sr)), 0.90, 0.9998));
                reset();
            }

            void reset() noexcept { x1 = 0.0f; y1 = 0.0f; }

            float run (float x) noexcept
            {
                const float y = x - x1 + r * y1;
                x1 = x;
                y1 = flushDenormal (y);
                return y1;
            }

            float r = 0.998f, x1 = 0.0f, y1 = 0.0f;
        };

        /** Soft-knee gain computer. Ratio <= 1.01 returns exact 0.0 dB GR (1:1 color mode). */
        [[nodiscard]] inline float computeGainReductionDb (float levelDb, float threshDbfs, float ratio, float kneeDb) noexcept
        {
            if (ratio <= 1.01f)
                return 0.0f;

            const float slope = 1.0f - (1.0f / ratio);
            const float over = levelDb - threshDbfs;
            const float halfKnee = 0.5f * kneeDb;

            float grDb = 0.0f;
            if (over <= -halfKnee)
                grDb = 0.0f;
            else if (over >= halfKnee)
                grDb = -slope * over;
            else
            {
                const float x = over + halfKnee;
                grDb = -slope * (x * x) / (2.0f * kneeDb);
            }
            return std::clamp (grDb, kMaxGrDb, 0.0f);
        }

        /** One dynamics stage containing three zero-relative-latency parallel circuits (VCA, FET, OPTO),
            a detector-only 12 dB/oct Butterworth HPF, 10 ms 1/N blend crossfading, and stage Make-Up. */
        struct CompressorStage
        {
            struct BlockParams
            {
                float threshDbfs = kCalibRefDb;
                float ratio      = 4.0f;
                float attackMs   = 10.0f;
                float releaseSec = 0.25f;
                float hpfHz      = 20.0f;
                float makeupLin  = 1.0f;
                float vcaTarget  = 1.0f;
                float fetTarget  = 0.0f;
                float optoTarget = 0.0f;
                float bypTarget  = 0.0f;
                bool  extKey     = false;
            };

            double procRate = 48000.0;
            float  designedHpfHz = -1.0f;
            bool   hpfActive = false;

            std::array<detail::Biquad, 2> scHpf {};

            // Parameter smoothers at procRate
            detail::Glide threshGlide {};
            detail::Glide makeupGlide {};
            LinearRamp    wVcaRamp {};
            LinearRamp    wFetRamp {};
            LinearRamp    wOptoRamp {};
            LinearRamp    wBypRamp {};

            // Detector & envelope coefficients (updated per block or rate change)
            float vcaRmsCoef     = 0.01f;
            float optoRmsCoef    = 0.002f;
            float optoMemAtkCoef = 0.0002f;
            float optoMemRelCoef = 0.00002f;
            float asymDcCoef     = 0.0002f;

            // VCA state
            float vcaRmsSq = 0.0f;
            float vcaGrDb  = 0.0f;

            // FET state (with stereo feedback tap and zero-phase DC-removed even-harmonic asymmetry)
            float fetGrDb = 0.0f;
            std::array<float, 2> fetPrevOut { 0.0f, 0.0f };
            std::array<float, 2> fetAsymDc  { 0.0f, 0.0f };

            // OPTO state (smooth optical RMS + dual-stage memory release + warm tube/iron asymmetry)
            float optoRmsSq  = 0.0f;
            float optoGrDb   = 0.0f;
            float optoFastDb = 0.0f;
            float optoSlowDb = 0.0f;
            float optoMem    = 0.0f;
            std::array<float, 2> optoAsymDc { 0.0f, 0.0f };

            // Cached per-block ballistics
            float vcaAtkCoef      = 0.01f;
            float vcaRelCoef      = 0.001f;
            float fetAtkCoef      = 0.03f;
            float fetRelCoef      = 0.002f;
            float optoAtkCoef     = 0.005f;
            float optoFastRelCoef = 0.002f;
            float optoSlowRelCoef = 0.0004f;

            void prepare (double sr) noexcept
            {
                procRate = std::max (8000.0, sr);
                threshGlide.prepare (procRate, 5.0f);
                makeupGlide.prepare (procRate, 5.0f);
                wVcaRamp.prepare (procRate, 10.0f);
                wFetRamp.prepare (procRate, 10.0f);
                wOptoRamp.prepare (procRate, 10.0f);
                wBypRamp.prepare (procRate, 10.0f);
                updateRateConstants();
                reset();
            }

            /** Reconfigure sample rate on live 1x <-> 4x switch without jumping active blend weights. */
            void setProcRate (double sr) noexcept
            {
                procRate = std::max (8000.0, sr);
                updateGlideRate (threshGlide, procRate, 5.0f);
                updateGlideRate (makeupGlide, procRate, 5.0f);
                wVcaRamp.setRate (procRate, 10.0f);
                wFetRamp.setRate (procRate, 10.0f);
                wOptoRamp.setRate (procRate, 10.0f);
                wBypRamp.setRate (procRate, 10.0f);
                for (auto& b : scHpf) b.clear();
                designedHpfHz = -1.0f;
                updateRateConstants();
            }

            void updateRateConstants() noexcept
            {
                vcaRmsCoef     = timeCoef (4.0f, procRate);
                optoRmsCoef    = timeCoef (6.0f, procRate);
                optoMemAtkCoef = timeCoef (250.0f, procRate);
                optoMemRelCoef = timeCoef (1200.0f, procRate);
                asymDcCoef     = static_cast<float> (std::clamp (kTwoPi * 15.0 / procRate, 1.0e-6, 0.05));
            }

            void reset() noexcept
            {
                for (auto& b : scHpf) b.clear();
                designedHpfHz = -1.0f;
                hpfActive = false;
                threshGlide.reset();
                makeupGlide.reset();
                wVcaRamp.reset();
                wFetRamp.reset();
                wOptoRamp.reset();
                wBypRamp.reset();

                vcaRmsSq = 0.0f;
                vcaGrDb  = 0.0f;

                fetGrDb = 0.0f;
                fetPrevOut = { 0.0f, 0.0f };
                fetAsymDc  = { 0.0f, 0.0f };

                optoRmsSq  = 0.0f;
                optoGrDb   = 0.0f;
                optoFastDb = 0.0f;
                optoSlowDb = 0.0f;
                optoMem    = 0.0f;
                optoAsymDc = { 0.0f, 0.0f };
            }

            void prepareBlock (const BlockParams& p) noexcept
            {
                const bool wantHpf = p.hpfHz > 20.5f;
                if (wantHpf && (! hpfActive || std::fabs (p.hpfHz - designedHpfHz) > 0.25f))
                {
                    const double clampedHz = std::clamp (static_cast<double> (p.hpfHz), 20.0, procRate * 0.45);
                    for (auto& b : scHpf)
                        b.highPass (procRate, clampedHz, 0.7071067811865476);
                    designedHpfHz = p.hpfHz;
                    hpfActive = true;
                }
                else if (! wantHpf && hpfActive)
                {
                    for (auto& b : scHpf) b.clear();
                    designedHpfHz = -1.0f;
                    hpfActive = false;
                }

                const float relMs = p.releaseSec * 1000.0f;
                vcaAtkCoef      = timeCoef (std::max (0.1f, p.attackMs), procRate);
                vcaRelCoef      = timeCoef (std::max (20.0f, relMs), procRate);

                fetAtkCoef      = timeCoef (std::max (0.035f, p.attackMs * 0.35f), procRate);
                fetRelCoef      = timeCoef (std::max (15.0f, relMs * 0.75f), procRate);

                optoAtkCoef     = timeCoef (std::max (4.0f, p.attackMs * 2.2f), procRate);
                optoFastRelCoef = timeCoef (std::max (25.0f, relMs * 0.45f), procRate);
                optoSlowRelCoef = timeCoef (std::max (120.0f, relMs * 2.4f), procRate);
            }

            /** Ultra-clean odd-symmetric VCA saturation (~0.15% THD at 0 dBFS, exact small-signal unity). */
            [[nodiscard]] static inline float shapeVca (float x) noexcept
            {
                constexpr float k = 0.14f;
                return std::tanh (k * x) / k;
            }

            /** Asymmetric JFET + class-A transformer saturation (active even at 1:1 ratio, zero-phase DC removal). */
            [[nodiscard]] inline float shapeFet (float x, size_t ch) noexcept
            {
                constexpr float k = 0.36f;
                const float soft = std::tanh (k * x) / k;
                const float asym = 0.065f * (soft * soft) / (1.0f + 0.5f * std::fabs (soft));
                fetAsymDc[ch] = flushDenormal (fetAsymDc[ch] + asymDcCoef * (asym - fetAsymDc[ch]));
                return soft + (asym - fetAsymDc[ch]);
            }

            /** Warm tube/iron even-harmonic optical stage (active even at 1:1 ratio, zero-phase DC removal). */
            [[nodiscard]] inline float shapeOpto (float x, size_t ch) noexcept
            {
                constexpr float k = 0.28f;
                const float soft = std::tanh (k * x) / k;
                const float asym = 0.085f * (soft * soft) / (1.0f + 0.45f * std::fabs (soft));
                optoAsymDc[ch] = flushDenormal (optoAsymDc[ch] + asymDcCoef * (asym - optoAsymDc[ch]));
                return soft + (asym - optoAsymDc[ch]);
            }

            /** Process one stereo sample at procRate. Updates (inOutL, inOutR) in place and returns stage GR dB (<= 0). */
            float processSample (float& inOutL, float& inOutR, float scInL, float scInR, const BlockParams& p) noexcept
            {
                const float xL = inOutL;
                const float xR = inOutR;

                // 1. Detector-only 12 dB/oct Butterworth HPF
                float kL = scInL;
                float kR = scInR;
                if (hpfActive)
                {
                    kL = scHpf[0].run (kL);
                    kR = scHpf[1].run (kR);
                }

                const float scPeak = std::max (std::fabs (kL), std::fabs (kR));
                const float scSq   = 0.5f * (kL * kL + kR * kR);

                const float threshDbfs = threshGlide.next (p.threshDbfs);
                const float makeupLin  = makeupGlide.next (p.makeupLin);

                const float wVca  = wVcaRamp.next (p.vcaTarget);
                const float wFet  = wFetRamp.next (p.fetTarget);
                const float wOpto = wOptoRamp.next (p.optoTarget);
                const float wByp  = wBypRamp.next (p.bypTarget);

                // 2. Parallel Circuit A — VCA (feed-forward peak/RMS hybrid, 3 dB soft knee)
                vcaRmsSq = flushDenormal (vcaRmsSq + vcaRmsCoef * (scSq - vcaRmsSq));
                const float vcaDet   = 0.65f * scPeak + 0.35f * std::sqrt (std::max (0.0f, vcaRmsSq));
                const float vcaTgtGr = computeGainReductionDb (gainToDb (vcaDet), threshDbfs, p.ratio, 3.0f);
                const float vcaCoef  = (vcaTgtGr < vcaGrDb) ? vcaAtkCoef : vcaRelCoef;
                vcaGrDb = flushDenormal (vcaGrDb + vcaCoef * (vcaTgtGr - vcaGrDb));
                const float vcaGain  = dbToGain (vcaGrDb);
                const float yVcaL    = shapeVca (xL * vcaGain);
                const float yVcaR    = shapeVca (xR * vcaGain);

                // 3. Parallel Circuit B — FET (ultra-fast 0.35x attack, 1.5 dB tight knee, 25% FB blend in internal mode)
                const float fbPeak  = std::max (std::fabs (fetPrevOut[0]), std::fabs (fetPrevOut[1]));
                const float fetDet  = p.extKey ? scPeak : (0.75f * scPeak + 0.25f * fbPeak);
                const float fetTgtGr = computeGainReductionDb (gainToDb (fetDet), threshDbfs, p.ratio, 1.5f);
                const float fetCoef  = (fetTgtGr < fetGrDb) ? fetAtkCoef : fetRelCoef;
                fetGrDb = flushDenormal (fetGrDb + fetCoef * (fetTgtGr - fetGrDb));
                const float fetGain = dbToGain (fetGrDb);
                const float yFetL   = shapeFet (xL * fetGain, 0);
                const float yFetR   = shapeFet (xR * fetGain, 1);
                fetPrevOut[0] = flushDenormal (yFetL);
                fetPrevOut[1] = flushDenormal (yFetR);

                // 4. Parallel Circuit C — OPTO (optical RMS, 8 dB wide knee, dual-stage memory release)
                optoRmsSq = flushDenormal (optoRmsSq + optoRmsCoef * (scSq - optoRmsSq));
                const float optoDet   = std::sqrt (std::max (0.0f, optoRmsSq));
                const float optoTgtGr = computeGainReductionDb (gainToDb (optoDet), threshDbfs, p.ratio, 8.0f);
                if (optoTgtGr < optoGrDb)
                {
                    optoGrDb   = flushDenormal (optoGrDb + optoAtkCoef * (optoTgtGr - optoGrDb));
                    optoFastDb = optoGrDb;
                    optoSlowDb = optoGrDb;
                }
                else
                {
                    optoFastDb = flushDenormal (optoFastDb + optoFastRelCoef * (optoTgtGr - optoFastDb));
                    optoSlowDb = flushDenormal (optoSlowDb + optoSlowRelCoef * (optoTgtGr - optoSlowDb));
                    const float tailW = 0.10f + 0.65f * optoMem;
                    optoGrDb = flushDenormal ((1.0f - tailW) * optoFastDb + tailW * optoSlowDb);
                }
                const float memTarget = std::clamp (-optoGrDb / 12.0f, 0.0f, 1.0f);
                const float memCoef   = (memTarget > optoMem) ? optoMemAtkCoef : optoMemRelCoef;
                optoMem = flushDenormal (optoMem + memCoef * (memTarget - optoMem));
                const float optoGain = dbToGain (optoGrDb);
                const float yOptoL   = shapeOpto (xL * optoGain, 0);
                const float yOptoR   = shapeOpto (xR * optoGain, 1);

                // 5. Phase-aligned 1/N blend & smooth stage bypass when 0 circuits are active
                const float sumW = std::max (wVca + wFet + wOpto + wByp, 1.0e-6f);
                const float invW = 1.0f / sumW;

                const float activeFrac = 1.0f - (wByp * invW);
                const float effMakeup  = 1.0f + (makeupLin - 1.0f) * activeFrac;

                inOutL = (wVca * yVcaL + wFet * yFetL + wOpto * yOptoL + wByp * xL) * invW * effMakeup;
                inOutR = (wVca * yVcaR + wFet * yFetR + wOpto * yOptoR + wByp * xR) * invW * effMakeup;

                const float stageGrDb = (wVca * vcaGrDb + wFet * fetGrDb + wOpto * optoGrDb) * invW;
                return std::clamp (stageGrDb, kMaxGrDb, 0.0f);
            }
        };

        class MrCompero final : public Effect
        {
        public:
            MrCompero() : Effect (EffectType::mrCompero) {}

            void prepare (double sr, int) override
            {
                sampleRate = (std::isfinite (sr) && sr > 0.0) ? std::max (8000.0, sr) : 48000.0;
                inputDbGlide.prepare (sampleRate, 5.0f);
                mixGlide.prepare (sampleRate, 5.0f);
                powerRamp.prepare (sampleRate, 10.0f);
                for (auto& d : dcBlock) d.prepare (sampleRate);

                lastOversample = param (oversample4xIndex) >= 0.5f;
                const double procRate = lastOversample ? sampleRate * 4.0 : sampleRate;
                stage1.prepare (procRate);
                stage2.prepare (procRate);
                reset();
            }

            void reset() noexcept override
            {
                lastOversample = param (oversample4xIndex) >= 0.5f;
                const double procRate = lastOversample ? sampleRate * 4.0 : sampleRate;

                for (auto& os : oversamplers) os.clear();
                for (auto& os : scOversamplers) os.clear();
                for (auto& d : dcBlock) d.prepare (sampleRate);
                for (auto& d : dryDelay) d.fill (0.0f);
                invGainDelay.fill (1.0f);
                dryDelayPos = 0;

                inputDbGlide.reset();
                mixGlide.reset();
                powerRamp.reset();

                stage1.prepare (procRate);
                stage2.prepare (procRate);

                osSwitchTotalSamples = std::max (1, static_cast<int> (std::lround (0.010 * sampleRate)));
                osSwitchSamplesLeft  = 0;
                osSwitchHold = { 0.0f, 0.0f };
                lastOut = { 0.0f, 0.0f };

                telStage1GrDb.store (0.0f, std::memory_order_relaxed);
                telStage2GrDb.store (0.0f, std::memory_order_relaxed);
                telTotalGrDb.store (0.0f, std::memory_order_relaxed);
                telExtScActive.store (false, std::memory_order_relaxed);
                telOversample4x.store (lastOversample, std::memory_order_relaxed);
                reduction.store (0.0f, std::memory_order_relaxed);
            }

            int latencySamples() const noexcept override
            {
                return param (oversample4xIndex) >= 0.5f ? detail::Oversampler4::latency : 0;
            }

            void process (float* left, float* right, int numSamples,
                          const float* sidechainL, const float* sidechainR, double) noexcept override
            {
                if (numSamples <= 0 || left == nullptr || right == nullptr)
                    return;

                const bool useOs = param (oversample4xIndex) >= 0.5f;
                if (useOs != lastOversample)
                {
                    lastOversample = useOs;
                    const double procRate = useOs ? sampleRate * 4.0 : sampleRate;
                    for (auto& os : oversamplers) os.clear();
                    for (auto& os : scOversamplers) os.clear();
                    for (auto& d : dryDelay) d.fill (0.0f);
                    invGainDelay.fill (1.0f);
                    dryDelayPos = 0;
                    stage1.setProcRate (procRate);
                    stage2.setProcRate (procRate);
                    osSwitchTotalSamples = std::max (1, static_cast<int> (std::lround (0.010 * sampleRate)));
                    osSwitchSamplesLeft  = osSwitchTotalSamples;
                    osSwitchHold = lastOut;
                }

                const bool extScActive = (param (s2ExtIndex) >= 0.5f)
                                         && (sidechainL != nullptr)
                                         && (sidechainR != nullptr);

                const auto makeStageParams = [this] (int baseIdx, bool extKey) noexcept -> CompressorStage::BlockParams
                {
                    CompressorStage::BlockParams p;
                    p.threshDbfs = std::clamp (param (baseIdx + 0), -20.0f, 10.0f) + kCalibRefDb;
                    p.ratio      = std::clamp (param (baseIdx + 1), 1.0f, 20.0f);
                    p.attackMs   = std::clamp (param (baseIdx + 2), 0.1f, 50.0f);
                    p.releaseSec = std::clamp (param (baseIdx + 3), 0.05f, 2.0f);
                    p.hpfHz      = std::clamp (param (baseIdx + 4), 20.0f, 750.0f);
                    const float makeupDb = std::clamp (param (baseIdx + 5), -15.0f, 15.0f);
                    p.makeupLin  = std::fabs (makeupDb) <= 1.0e-5f ? 1.0f : dbToGain (makeupDb);
                    p.vcaTarget  = param (baseIdx + 6) >= 0.5f ? 1.0f : 0.0f;
                    p.fetTarget  = param (baseIdx + 7) >= 0.5f ? 1.0f : 0.0f;
                    p.optoTarget = param (baseIdx + 8) >= 0.5f ? 1.0f : 0.0f;
                    const int activeN = (p.vcaTarget > 0.5f ? 1 : 0)
                                      + (p.fetTarget > 0.5f ? 1 : 0)
                                      + (p.optoTarget > 0.5f ? 1 : 0);
                    p.bypTarget  = (activeN == 0) ? 1.0f : 0.0f;
                    p.extKey     = extKey;
                    return p;
                };

                const auto s1Params = makeStageParams (s1ThresholdIndex, false);
                const auto s2Params = makeStageParams (s2ThresholdIndex, extScActive);
                stage1.prepareBlock (s1Params);
                stage2.prepareBlock (s2Params);

                const float inputDbTarget = std::clamp (param (inputGainIndex), -15.0f, 15.0f);
                const float mixTarget     = std::clamp (param (mixIndex), 0.0f, 1.0f);
                const float powerTarget   = param (powerIndex) >= 0.5f ? 1.0f : 0.0f;

                float deepestS1Gr    = 0.0f;
                float deepestS2Gr    = 0.0f;
                float deepestTotalGr = 0.0f;

                for (int i = 0; i < numSamples; ++i)
                {
                    const float inL = sanitize (left[i]);
                    const float inR = sanitize (right[i]);

                    // 1. Latency-aligned dry delay tap (16 samples at 4x, 0 at 1x)
                    const float delayedDryL = dryDelay[0][static_cast<size_t> (dryDelayPos)];
                    const float delayedDryR = dryDelay[1][static_cast<size_t> (dryDelayPos)];
                    dryDelay[0][static_cast<size_t> (dryDelayPos)] = inL;
                    dryDelay[1][static_cast<size_t> (dryDelayPos)] = inR;

                    const float alignedDryL = useOs ? delayedDryL : inL;
                    const float alignedDryR = useOs ? delayedDryR : inR;

                    // 2. Global gain-compensated INPUT drive (+X dB pre, -X dB post)
                    const float inputDb      = inputDbGlide.next (inputDbTarget);
                    const float inputGainLin = std::fabs (inputDb) <= 1.0e-5f ? 1.0f : dbToGain (inputDb);
                    const float curInvGain   = 1.0f / std::max (inputGainLin, 1.0e-4f);

                    const float delayedInvGain = invGainDelay[static_cast<size_t> (dryDelayPos)];
                    invGainDelay[static_cast<size_t> (dryDelayPos)] = curInvGain;
                    const float postInvGain = useOs ? delayedInvGain : curInvGain;

                    if (++dryDelayPos >= detail::Oversampler4::latency)
                        dryDelayPos = 0;

                    const float mix   = mixGlide.next (mixTarget);
                    const float power = powerRamp.next (powerTarget);

                    const float scRawL = extScActive ? sanitize (sidechainL[i]) : 0.0f;
                    const float scRawR = extScActive ? sanitize (sidechainR[i]) : 0.0f;

                    float wetL = inL * inputGainLin;
                    float wetR = inR * inputGainLin;

                    float sampleS1Gr = 0.0f;
                    float sampleS2Gr = 0.0f;

                    // 3 & 4. Serial Stage 1 -> Stage 2 (at 4x oversampled rate or 1x base rate)
                    if (useOs)
                    {
                        float upL[4] {}, upR[4] {};
                        oversamplers[0].upsample (wetL, upL);
                        oversamplers[1].upsample (wetR, upR);

                        float scUpL[4] {}, scUpR[4] {};
                        if (extScActive)
                        {
                            scOversamplers[0].upsample (scRawL, scUpL);
                            scOversamplers[1].upsample (scRawR, scUpR);
                        }

                        for (int k = 0; k < 4; ++k)
                        {
                            float xL = upL[k];
                            float xR = upR[k];

                            // Stage 1: strictly internal sidechain
                            const float g1 = stage1.processSample (xL, xR, xL, xR, s1Params);

                            // Stage 2: external sidechain when active, else Stage 2 internal input
                            const float s2KeyL = extScActive ? scUpL[k] : xL;
                            const float s2KeyR = extScActive ? scUpR[k] : xR;
                            const float g2 = stage2.processSample (xL, xR, s2KeyL, s2KeyR, s2Params);

                            upL[k] = xL;
                            upR[k] = xR;
                            sampleS1Gr = std::min (sampleS1Gr, g1);
                            sampleS2Gr = std::min (sampleS2Gr, g2);
                        }

                        wetL = oversamplers[0].downsample (upL);
                        wetR = oversamplers[1].downsample (upR);
                    }
                    else
                    {
                        // Stage 1: strictly internal sidechain
                        sampleS1Gr = stage1.processSample (wetL, wetR, wetL, wetR, s1Params);

                        // Stage 2: external sidechain when active, else Stage 2 internal input
                        const float s2KeyL = extScActive ? scRawL : wetL;
                        const float s2KeyR = extScActive ? scRawR : wetR;
                        sampleS2Gr = stage2.processSample (wetL, wetR, s2KeyL, s2KeyR, s2Params);
                    }

                    // 5. DC Blocker (~15 Hz at base sample rate)
                    wetL = dcBlock[0].run (wetL);
                    wetR = dcBlock[1].run (wetR);

                    // 6. Auto Gain Compensation (-X dB inverse of INPUT)
                    wetL *= postInvGain;
                    wetR *= postInvGain;

                    // 7 & 8. PDC-aligned Global MIX & Click-Free POWER Bypass
                    float outL = alignedDryL;
                    float outR = alignedDryR;

                    if (power <= 1.0e-6f && powerTarget <= 1.0e-6f)
                    {
                        outL = alignedDryL;
                        outR = alignedDryR;
                    }
                    else
                    {
                        float mixedL = alignedDryL;
                        float mixedR = alignedDryR;
                        if (mix > 1.0e-6f || mixTarget > 1.0e-6f)
                        {
                            mixedL = alignedDryL * (1.0f - mix) + wetL * mix;
                            mixedR = alignedDryR * (1.0f - mix) + wetR * mix;
                        }
                        outL = alignedDryL * (1.0f - power) + mixedL * power;
                        outR = alignedDryR * (1.0f - power) + mixedR * power;

                        // Publish GR telemetry scaled by active power
                        const float effS1  = sampleS1Gr * power;
                        const float effS2  = sampleS2Gr * power;
                        const float effTot = std::clamp (effS1 + effS2, kMaxGrDb, 0.0f);
                        deepestS1Gr    = std::min (deepestS1Gr, effS1);
                        deepestS2Gr    = std::min (deepestS2Gr, effS2);
                        deepestTotalGr = std::min (deepestTotalGr, effTot);
                    }

                    // Smooth 10 ms de-click crossfade when toggling 1x <-> 4x oversampling live
                    if (osSwitchSamplesLeft > 0)
                    {
                        const float t = 1.0f - (static_cast<float> (osSwitchSamplesLeft)
                                                / static_cast<float> (osSwitchTotalSamples));
                        outL = osSwitchHold[0] * (1.0f - t) + outL * t;
                        outR = osSwitchHold[1] * (1.0f - t) + outR * t;
                        --osSwitchSamplesLeft;
                    }

                    outL = sanitize (outL);
                    outR = sanitize (outR);
                    lastOut[0] = outL;
                    lastOut[1] = outR;

                    left[i]  = outL;
                    right[i] = outR;
                }

                telStage1GrDb.store (deepestS1Gr, std::memory_order_relaxed);
                telStage2GrDb.store (deepestS2Gr, std::memory_order_relaxed);
                telTotalGrDb.store (deepestTotalGr, std::memory_order_relaxed);
                telExtScActive.store (extScActive, std::memory_order_relaxed);
                telOversample4x.store (useOs, std::memory_order_relaxed);
                reduction.store (deepestTotalGr, std::memory_order_relaxed);
            }

            [[nodiscard]] Telemetry telemetry() const noexcept
            {
                return {
                    telStage1GrDb.load (std::memory_order_relaxed),
                    telStage2GrDb.load (std::memory_order_relaxed),
                    telTotalGrDb.load (std::memory_order_relaxed),
                    telExtScActive.load (std::memory_order_relaxed),
                    telOversample4x.load (std::memory_order_relaxed)
                };
            }

        private:
            double sampleRate = 48000.0;
            bool   lastOversample = false;

            CompressorStage stage1 {};
            CompressorStage stage2 {};

            std::array<detail::Oversampler4, 2> oversamplers {};
            std::array<detail::Oversampler4, 2> scOversamplers {};
            std::array<DcBlocker, 2> dcBlock {};

            std::array<std::array<float, detail::Oversampler4::latency>, 2> dryDelay {};
            std::array<float, detail::Oversampler4::latency> invGainDelay {};
            int dryDelayPos = 0;

            detail::Glide inputDbGlide {};
            detail::Glide mixGlide {};
            LinearRamp    powerRamp {};

            int osSwitchTotalSamples = 480;
            int osSwitchSamplesLeft  = 0;
            std::array<float, 2> osSwitchHold { 0.0f, 0.0f };
            std::array<float, 2> lastOut { 0.0f, 0.0f };

            std::atomic<float> telStage1GrDb   { 0.0f };
            std::atomic<float> telStage2GrDb   { 0.0f };
            std::atomic<float> telTotalGrDb    { 0.0f };
            std::atomic<bool>  telExtScActive  { false };
            std::atomic<bool>  telOversample4x { false };
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "s1_threshold",  "S1 Threshold",    "dB", -20.0f,  10.0f,  0.0f, false, false },
            ParamSpec { "s1_ratio",      "S1 Ratio",        ":1",   1.0f,  20.0f,  4.0f, true,  false },
            ParamSpec { "s1_attack",     "S1 Attack",       "ms",   0.1f,  50.0f, 10.0f, true,  false },
            ParamSpec { "s1_release",    "S1 Release",      "s",    0.05f,  2.0f,  0.25f, true, false },
            ParamSpec { "s1_hpf",        "S1 SC HPF",       "Hz",  20.0f, 750.0f, 20.0f, true,  false },
            ParamSpec { "s1_makeup",     "S1 Make-Up",      "dB", -15.0f,  15.0f,  0.0f, false, false },
            ParamSpec { "s1_vca",        "S1 VCA",          "",     0.0f,   1.0f,  1.0f, false, true  },
            ParamSpec { "s1_fet",        "S1 FET",          "",     0.0f,   1.0f,  0.0f, false, true  },
            ParamSpec { "s1_opto",       "S1 OPTO",         "",     0.0f,   1.0f,  0.0f, false, true  },

            ParamSpec { "s2_threshold",  "S2 Threshold",    "dB", -20.0f,  10.0f,  0.0f, false, false },
            ParamSpec { "s2_ratio",      "S2 Ratio",        ":1",   1.0f,  20.0f,  2.0f, true,  false },
            ParamSpec { "s2_attack",     "S2 Attack",       "ms",   0.1f,  50.0f, 20.0f, true,  false },
            ParamSpec { "s2_release",    "S2 Release",      "s",    0.05f,  2.0f,  0.40f, true,  false },
            ParamSpec { "s2_hpf",        "S2 SC HPF",       "Hz",  20.0f, 750.0f, 20.0f, true,  false },
            ParamSpec { "s2_makeup",     "S2 Make-Up",      "dB", -15.0f,  15.0f,  0.0f, false, false },
            ParamSpec { "s2_vca",        "S2 VCA",          "",     0.0f,   1.0f,  0.0f, false, true  },
            ParamSpec { "s2_fet",        "S2 FET",          "",     0.0f,   1.0f,  0.0f, false, true  },
            ParamSpec { "s2_opto",       "S2 OPTO",         "",     0.0f,   1.0f,  1.0f, false, true  },
            ParamSpec { "s2_ext",        "S2 Ext SC",       "",     0.0f,   1.0f,  0.0f, false, true  },

            ParamSpec { "input_gain",    "Input",           "dB", -15.0f,  15.0f,  0.0f, false, false },
            ParamSpec { "mix",           "Mix",             "%",    0.0f,   1.0f,  1.0f, false, false },
            ParamSpec { "oversample_4x", "4x Oversampling", "",     0.0f,   1.0f,  0.0f, false, true  },
            ParamSpec { "power",         "Power",           "",     0.0f,   1.0f,  1.0f, false, true  }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrCompero>();
    }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrCompero)
            return {};
        return static_cast<const MrCompero&> (fx).telemetry();
    }
}
