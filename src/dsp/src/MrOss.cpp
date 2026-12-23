#include <ms/dsp/MrOss.h>

#include "Biquad.h"
#include "Glide.h"
#include "Oversampler4.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <vector>

namespace ms::dsp::mrOss
{
    namespace
    {
        constexpr double kTwoPi             = 2.0 * std::numbers::pi;
        constexpr float  kInternalMinGrDb   = -60.0f;
        constexpr float  kTelemetryMinGrDb  = -40.0f;
        constexpr double kHfShelfHz         = 4500.0;
        constexpr double kHfDetectorHpfHz   = 4000.0;
        constexpr double kInterstageLowHz   = 95.0;
        constexpr double kInterstageHighHz  = 14000.0;

        constexpr std::array<float, 4> kSteppedRatios { 2.0f, 4.0f, 8.0f, 12.0f };
        constexpr std::array<float, 4> kRatioAtkScale { 1.0f, 1.0f, 0.88f, 0.78f };
        constexpr std::array<float, 4> kRatioKneeDb   { 8.0f, 6.0f, 4.0f, 3.0f };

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

        /** Linear bounded-slope ramp for click-free binary crossfades (supports asymmetric up/down times). */
        struct LinearRamp
        {
            float value    = 0.0f;
            float stepUp   = 1.0f;
            float stepDown = 1.0f;
            bool  primed   = false;

            void prepare (double sr, float upMs = 10.0f, float downMs = -1.0f) noexcept
            {
                setRate (sr, upMs, downMs);
                primed = false;
            }

            void setRate (double sr, float upMs = 10.0f, float downMs = -1.0f) noexcept
            {
                const float srF = static_cast<float> (std::max (8000.0, sr));
                const float actualDownMs = downMs > 0.0f ? downMs : upMs;
                stepUp   = 1.0f / std::max (1.0f, upMs * 0.001f * srF);
                stepDown = 1.0f / std::max (1.0f, actualDownMs * 0.001f * srF);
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
                const float step = (diff >= 0.0f) ? stepUp : stepDown;
                if (std::fabs (diff) <= step)
                    value = target;
                else
                    value += (diff > 0.0f ? step : -step);
                return value;
            }
        };

        /** First-order ~15 Hz DC blocker in double precision for clean wet path (DC offset < -90 dBFS). */
        struct DcBlocker
        {
            void prepare (double sr) noexcept
            {
                r = std::clamp (std::exp (-kTwoPi * 15.0 / std::max (8000.0, sr)), 0.90, 0.9999);
                reset();
            }

            void reset() noexcept { x1 = 0.0; y1 = 0.0; }

            float run (float in) noexcept
            {
                const double x = std::isfinite (in) ? static_cast<double> (in) : 0.0;
                double y = x - x1 + r * y1;
                if (! std::isfinite (y) || std::abs (y) < 1.0e-20)
                    y = 0.0;
                x1 = x;
                y1 = y;
                return static_cast<float> (y);
            }

            double r = 0.998;
            double x1 = 0.0;
            double y1 = 0.0;
        };

        /** Two-stage TPT bilinear dynamic high-shelf (~4.5 kHz).
            Unconditionally stable under per-sample gain modulation and bit-exact identity at gain = 1.0. */
        struct DynamicHighShelf
        {
            float g = 0.25f;
            float s1 = 0.0f;
            float s2 = 0.0f;

            void prepare (double sr, double cutoffHz) noexcept
            {
                const double clamped = std::clamp (cutoffHz, 200.0, std::max (8000.0, sr) * 0.42);
                const double wd = std::tan (std::numbers::pi * clamped / std::max (8000.0, sr));
                g = static_cast<float> (wd / (1.0 + wd));
                reset();
            }

            void setRate (double sr, double cutoffHz) noexcept
            {
                const double clamped = std::clamp (cutoffHz, 200.0, std::max (8000.0, sr) * 0.42);
                const double wd = std::tan (std::numbers::pi * clamped / std::max (8000.0, sr));
                g = static_cast<float> (wd / (1.0 + wd));
                reset();
            }

            void reset() noexcept { s1 = 0.0f; s2 = 0.0f; }

            float run (float x, float halfStageGain) noexcept
            {
                const float v1  = (x - s1) * g;
                const float lp1 = v1 + s1;
                s1 = flushDenormal (lp1 + v1);
                const float y1  = lp1 + halfStageGain * (x - lp1);

                const float v2  = (y1 - s2) * g;
                const float lp2 = v2 + s2;
                s2 = flushDenormal (lp2 + v2);
                return lp2 + halfStageGain * (y1 - lp2);
            }
        };

        /** Variable-mu tube feedback limiting core + 4-control detector + dynamic HF shelf
            + switchable interstage transformer. Runs at procRate (1x or 4x). */
        struct OssCore
        {
            struct BlockParams
            {
                float inputDb           = kNominalInputDb;
                float ratio             = 4.0f;
                float kneeDb            = 6.0f;
                float attackMs          = 0.6f;
                float releaseMs         = 160.0f;
                float scHpfHz           = 20.0f;
                float scMidFreqHz       = 2500.0f;
                float scMidGainDb       = 0.0f;
                float scHfDb            = 0.0f;
                float interstageTarget  = 1.0f;
                bool  extScActive       = false;
                bool  extScDisconnected = false;
            };

            double procRate = 48000.0;

            // Detector filter state
            std::array<detail::Biquad, 2> scHpf {};
            std::array<detail::Biquad, 2> scMid {};
            std::array<detail::Biquad, 2> scHfEmphasis {};
            std::array<detail::Biquad, 2> hfDetHpf {};
            float designedHpfHz     = -1.0f;
            bool  hpfActive         = false;
            float designedMidFreqHz = -1.0f;
            float designedMidGainDb = 0.0f;
            bool  midActive         = false;
            float designedHfEmpDb   = 0.0f;
            bool  hfEmpActive       = false;

            // Dynamic HF attenuation shelf on stereo audio path
            std::array<DynamicHighShelf, 2> dynHfShelf {};

            // Interstage transformer filters and hysteresis state
            std::array<detail::Biquad, 2> xfmrLowShelf {};
            std::array<detail::Biquad, 2> xfmrHighShelf {};
            std::array<float, 2> xfmrFlux   { 0.0f, 0.0f };
            std::array<float, 2> xfmrAsymDc { 0.0f, 0.0f };

            // Variable-mu tube asymmetry DC tracker and feedback tap
            std::array<float, 2> tubeAsymDc { 0.0f, 0.0f };
            std::array<float, 2> fbTap      { 0.0f, 0.0f };   ///< previous driven sample, before the GR cell
            float                fbGain     = 1.0f;           ///< gain the GR cell gave that sample

            // Parameter smoothers at procRate
            detail::Glide inputDbGlide {};
            detail::Glide ratioGlide {};
            detail::Glide kneeGlide {};
            detail::Glide hfDepthGlide {};
            LinearRamp    interstageRamp {};
            LinearRamp    disconnRamp {};
            LinearRamp    extCompRamp {};

            // Envelope state
            float envDb   = 0.0f;
            float hfEnvDb = 0.0f;

            // Rate-dependent coefficients
            float atkCoef      = 0.05f;
            float relCoef      = 0.001f;
            float hfAtkCoef    = 0.02f;
            float hfRelCoef    = 0.0005f;
            float asymDcCoef   = 0.0005f;
            float xfmrFluxCoef = 0.1f;

            void prepare (double sr) noexcept
            {
                procRate = std::max (8000.0, sr);
                inputDbGlide.prepare (procRate, 18.0f);
                ratioGlide.prepare (procRate, 10.0f);
                kneeGlide.prepare (procRate, 10.0f);
                hfDepthGlide.prepare (procRate, 15.0f);
                interstageRamp.prepare (procRate, 10.0f);
                disconnRamp.prepare (procRate, 10.0f, 4.0f);
                extCompRamp.prepare (procRate, 10.0f, 30.0f);
                updateRateFilters();
                reset();
            }

            /** Reconfigure sample rate on live 1x <-> 4x switch without resetting smoothed control targets. */
            void setProcRate (double sr) noexcept
            {
                procRate = std::max (8000.0, sr);
                updateGlideRate (inputDbGlide, procRate, 18.0f);
                updateGlideRate (ratioGlide, procRate, 10.0f);
                updateGlideRate (kneeGlide, procRate, 10.0f);
                updateGlideRate (hfDepthGlide, procRate, 15.0f);
                interstageRamp.setRate (procRate, 10.0f);
                disconnRamp.setRate (procRate, 10.0f, 4.0f);
                extCompRamp.setRate (procRate, 10.0f, 30.0f);

                for (auto& b : scHpf) b.clear();
                for (auto& b : scMid) b.clear();
                for (auto& b : scHfEmphasis) b.clear();
                designedHpfHz     = -1.0f;
                designedMidFreqHz = -1.0f;
                designedMidGainDb = 0.0f;
                designedHfEmpDb   = 0.0f;
                hpfActive         = false;
                midActive         = false;
                hfEmpActive       = false;

                fbTap      = { 0.0f, 0.0f };
                fbGain     = 1.0f;
                xfmrFlux   = { 0.0f, 0.0f };
                xfmrAsymDc = { 0.0f, 0.0f };
                tubeAsymDc = { 0.0f, 0.0f };

                updateRateFilters();
            }

            void updateRateFilters() noexcept
            {
                hfAtkCoef    = timeCoef (1.0f, procRate);
                hfRelCoef    = timeCoef (45.0f, procRate);
                asymDcCoef   = static_cast<float> (std::clamp (kTwoPi * 15.0 / procRate, 1.0e-6, 0.05));
                xfmrFluxCoef = static_cast<float> (std::clamp (1.0 - std::exp (-kTwoPi * 2200.0 / procRate), 1.0e-4, 0.99));

                const double detHz = std::clamp (kHfDetectorHpfHz, 500.0, procRate * 0.42);
                for (auto& b : hfDetHpf)
                {
                    b.clear();
                    b.highPass (procRate, detHz, 0.7071067811865476);
                }

                for (auto& s : dynHfShelf)
                    s.setRate (procRate, kHfShelfHz);

                const double highShelfHz = std::clamp (kInterstageHighHz, 2000.0, procRate * 0.42);
                for (auto& b : xfmrLowShelf)
                {
                    b.clear();
                    b.lowShelf (procRate, kInterstageLowHz, 0.6);
                }
                for (auto& b : xfmrHighShelf)
                {
                    b.clear();
                    b.highShelf (procRate, highShelfHz, -0.45);
                }
            }

            void reset() noexcept
            {
                for (auto& b : scHpf) b.clear();
                for (auto& b : scMid) b.clear();
                for (auto& b : scHfEmphasis) b.clear();
                for (auto& b : hfDetHpf) b.clear();
                for (auto& s : dynHfShelf) s.reset();
                for (auto& b : xfmrLowShelf) b.clear();
                for (auto& b : xfmrHighShelf) b.clear();

                designedHpfHz     = -1.0f;
                hpfActive         = false;
                designedMidFreqHz = -1.0f;
                designedMidGainDb = 0.0f;
                midActive         = false;
                designedHfEmpDb   = 0.0f;
                hfEmpActive       = false;

                inputDbGlide.reset();
                ratioGlide.reset();
                kneeGlide.reset();
                hfDepthGlide.reset();
                interstageRamp.reset();
                disconnRamp.reset();
                extCompRamp.reset();

                xfmrFlux   = { 0.0f, 0.0f };
                xfmrAsymDc = { 0.0f, 0.0f };
                tubeAsymDc = { 0.0f, 0.0f };
                fbTap      = { 0.0f, 0.0f };
                fbGain     = 1.0f;

                envDb   = 0.0f;
                hfEnvDb = 0.0f;
            }

            void prepareBlock (const BlockParams& p) noexcept
            {
                // 1. Detector HPF (12 dB/oct Butterworth; bypassed at 20 Hz)
                const bool wantHpf = p.scHpfHz > 20.5f;
                if (wantHpf && (! hpfActive || std::fabs (p.scHpfHz - designedHpfHz) > 0.25f))
                {
                    const double clampedHz = std::clamp (static_cast<double> (p.scHpfHz), 20.0, procRate * 0.45);
                    for (auto& b : scHpf)
                        b.highPass (procRate, clampedHz, 0.7071067811865476);
                    designedHpfHz = p.scHpfHz;
                    hpfActive = true;
                }
                else if (! wantHpf && hpfActive)
                {
                    for (auto& b : scHpf) b.clear();
                    designedHpfHz = -1.0f;
                    hpfActive = false;
                }

                // 2. Detector Mid Bell (Q = 1.0, -6..+6 dB)
                const bool wantMid = std::fabs (p.scMidGainDb) > 0.05f;
                if (wantMid && (! midActive
                                || std::fabs (p.scMidFreqHz - designedMidFreqHz) > 1.0f
                                || std::fabs (p.scMidGainDb - designedMidGainDb) > 0.05f))
                {
                    const double clampedHz = std::clamp (static_cast<double> (p.scMidFreqHz), 200.0, procRate * 0.44);
                    for (auto& b : scMid)
                        b.peak (procRate, clampedHz, 1.0, static_cast<double> (p.scMidGainDb));
                    designedMidFreqHz = p.scMidFreqHz;
                    designedMidGainDb = p.scMidGainDb;
                    midActive = true;
                }
                else if (! wantMid && midActive)
                {
                    for (auto& b : scMid) b.clear();
                    designedMidFreqHz = -1.0f;
                    designedMidGainDb = 0.0f;
                    midActive = false;
                }

                // 3. Detector HF emphasis high-shelf (~4.5 kHz) when sc_hf_db < 0 dB
                const float hfEmpDb = std::clamp (-p.scHfDb * 0.5f, 0.0f, 8.0f);
                const bool wantHfEmp = hfEmpDb > 0.025f;
                if (wantHfEmp && (! hfEmpActive || std::fabs (hfEmpDb - designedHfEmpDb) > 0.05f))
                {
                    const double clampedHz = std::clamp (kHfShelfHz, 1000.0, procRate * 0.42);
                    for (auto& b : scHfEmphasis)
                        b.highShelf (procRate, clampedHz, static_cast<double> (hfEmpDb));
                    designedHfEmpDb = hfEmpDb;
                    hfEmpActive = true;
                }
                else if (! wantHfEmp && hfEmpActive)
                {
                    for (auto& b : scHfEmphasis) b.clear();
                    designedHfEmpDb = 0.0f;
                    hfEmpActive = false;
                }

                // 4. Ballistics coefficients
                atkCoef = timeCoef (std::max (0.05f, p.attackMs), procRate);
                relCoef = timeCoef (std::max (10.0f, p.releaseMs), procRate);
            }

            /** Subtle variable-mu tube harmonic warmth that thickens smoothly with GR depth. */
            [[nodiscard]] inline float shapeTube (float x, float driveAmt, float asymAmt, size_t ch) noexcept
            {
                const float soft = (driveAmt > 1.0e-4f) ? (std::tanh (driveAmt * x) / driveAmt) : x;
                const float asym = asymAmt * (soft * soft) / (1.0f + 0.5f * std::fabs (soft));
                tubeAsymDc[ch] = flushDenormal (tubeAsymDc[ch] + asymDcCoef * (asym - tubeAsymDc[ch]));
                return soft + (asym - tubeAsymDc[ch]);
            }

            /** Asymmetric iron-core interstage transformer: hysteresis, 2nd/3rd harmonics, low-mid body + HF sheen. */
            [[nodiscard]] inline float runInterstage (float x, size_t ch) noexcept
            {
                float s = xfmrLowShelf[ch].run (x);
                s = xfmrHighShelf[ch].run (s);

                xfmrFlux[ch] = flushDenormal (xfmrFlux[ch] + xfmrFluxCoef * (s - xfmrFlux[ch]));
                const float sat  = std::tanh (0.82f * s) / 0.82f;
                const float hyst = 0.05f * std::tanh (1.6f * xfmrFlux[ch]) * (s - xfmrFlux[ch]);
                const float asym = 0.135f * (sat * sat) / (1.0f + 0.4f * std::fabs (sat));
                xfmrAsymDc[ch] = flushDenormal (xfmrAsymDc[ch] + asymDcCoef * (asym - xfmrAsymDc[ch]));
                return sat + hyst + (asym - xfmrAsymDc[ch]);
            }

            struct SampleTelemetry
            {
                float grDb   = 0.0f;
                float hfGrDb = 0.0f;
            };

            SampleTelemetry processSample (float& inOutL, float& inOutR,
                                           float scInL, float scInR,
                                           const BlockParams& p) noexcept
            {
                const float inputDb = inputDbGlide.next (p.inputDb);
                const float ratio   = std::clamp (ratioGlide.next (p.ratio), 2.0f, 12.0f);
                const float kneeDb  = std::clamp (kneeGlide.next (p.kneeDb), 2.0f, 10.0f);
                const float hfDepth = std::clamp (hfDepthGlide.next (-p.scHfDb), 0.0f, 16.0f);
                const float wXfmr    = interstageRamp.next (p.interstageTarget);
                const float wDiscon  = disconnRamp.next (p.extScDisconnected ? 1.0f : 0.0f);
                const float wExtComp = extCompRamp.next ((p.extScActive || p.extScDisconnected) ? 1.0f : 0.0f);

                const float driveDb   = inputDb - kNominalInputDb;
                const float driveGain = std::fabs (driveDb) <= 1.0e-5f ? 1.0f : dbToGain (driveDb);

                // 1. Pre-GR driven audio
                const float drvL = inOutL * driveGain;
                const float drvR = inOutR * driveGain;

                // 2. Sidechain source selection (Internal feedback vs External key vs Safe disconnected).
                // The internal feedback gain is applied after the detector filters (step 3), never
                // before them: a filter inside the gain loop delays the loop, and on low notes the
                // gain then swings by many dB from cycle to cycle (ADR-0213).
                float keyGain = 1.0f;
                float kL = 0.0f;
                float kR = 0.0f;
                float hfKeyL = 0.0f;
                float hfKeyR = 0.0f;

                if (p.extScDisconnected)
                {
                    kL = 0.0f;
                    kR = 0.0f;
                    hfKeyL = 0.0f;
                    hfKeyR = 0.0f;
                }
                else if (p.extScActive)
                {
                    kL = scInL * driveGain;
                    kR = scInR * driveGain;
                    hfKeyL = kL;
                    hfKeyR = kR;
                }
                else
                {
                    // Internal 1-sample-stabilized feedback tap
                    kL = fbTap[0];
                    kR = fbTap[1];
                    keyGain = fbGain;
                    // Pre-GR driven signal for independent HF band excess detection
                    hfKeyL = drvL;
                    hfKeyR = drvR;
                }

                // 3. Improved 4-control detector filter chain: HPF -> MID Bell -> HF Emphasis
                if (hpfActive)
                {
                    kL = scHpf[0].run (kL);
                    kR = scHpf[1].run (kR);
                }
                if (midActive)
                {
                    kL = scMid[0].run (kL);
                    kR = scMid[1].run (kR);
                }
                if (hfEmpActive)
                {
                    kL = scHfEmphasis[0].run (kL);
                    kR = scHfEmphasis[1].run (kR);
                }

                // 4. Gain computer: ZDF closed-loop feedback (internal) or feedforward (external)
                float desiredGrDb = 0.0f;
                if (! p.extScDisconnected)
                {
                    const float detPeak = std::max (std::fabs (kL), std::fabs (kR)) * keyGain;
                    const float levelDb = gainToDb (detPeak);
                    const float over    = levelDb - kFixedThresholdDb;

                    if (p.extScActive)
                    {
                        const float slope    = 1.0f - (1.0f / ratio);
                        const float halfKnee = 0.5f * kneeDb;
                        if (over >= halfKnee)
                            desiredGrDb = -slope * over;
                        else if (over > -halfKnee)
                        {
                            const float u = over + halfKnee;
                            desiredGrDb = -slope * (u * u) / (2.0f * kneeDb);
                        }
                    }
                    else
                    {
                        // 1-step ZDF closed-loop feedback normalization: exact steady-state ratio R,
                        // unconditional stability at both 1x and 4x sample rates.
                        const float kFb     = ratio - 1.0f;
                        const float fbKnee  = (2.0f * kneeDb) / (1.0f + ratio);
                        const float halfFbK = 0.5f * fbKnee;

                        float targetGrFb = 0.0f;
                        float localSlope = 0.0f;
                        if (over >= halfFbK)
                        {
                            targetGrFb = -kFb * over;
                            localSlope = kFb;
                        }
                        else if (over > -halfFbK)
                        {
                            const float u = over + halfFbK;
                            targetGrFb = -kFb * (u * u) / (2.0f * fbKnee);
                            localSlope = kFb * (u / fbKnee);
                        }

                        const float localLoopGain = 1.0f + localSlope;
                        desiredGrDb = envDb + (targetGrFb - envDb) / localLoopGain;
                    }
                }

                desiredGrDb = std::clamp (desiredGrDb, kInternalMinGrDb, 0.0f);

                // 5. Attack / Release ballistics
                const float coef = (desiredGrDb < envDb) ? atkCoef : relCoef;
                envDb = flushDenormal (envDb + coef * (desiredGrDb - envDb));
                if (std::fabs (envDb) < 1.0e-5f)
                    envDb = 0.0f;
                envDb = std::clamp (envDb, kInternalMinGrDb, 0.0f);

                // Safe 0 dB GR gate when EXT-SC is ON and disconnected
                const float activeGrDb = envDb * (1.0f - wDiscon);
                const float grLin = (activeGrDb < -1.0e-5f) ? dbToGain (activeGrDb) : 1.0f;

                // 6. Variable-mu GR cell + feedback tap
                const float cellL = drvL * grLin;
                const float cellR = drvR * grLin;
                fbTap[0] = flushDenormal (drvL);
                fbTap[1] = flushDenormal (drvR);
                fbGain   = grLin;

                // 7. Inverse INPUT gain compensation (unified 10 ms ramp for internal <-> external/disconnected transitions)
                const float internalCompDb = (driveDb > 0.0f) ? -(driveDb / ratio) : -driveDb;
                const float fullCompDb     = -driveDb;
                const float compDb         = internalCompDb + (fullCompDb - internalCompDb) * wExtComp;
                const float compGain       = std::fabs (compDb) <= 1.0e-5f ? 1.0f : dbToGain (compDb);

                float sigL = cellL * compGain;
                float sigR = cellR * compGain;

                // 8. Variable-mu tube harmonic warmth (thickens organically with GR and drive)
                const float grDepth   = std::max (0.0f, -activeGrDb);
                const float posDrive  = std::max (0.0f, driveDb) * (1.0f - wDiscon);
                const float tubeDrive = std::clamp (0.16f + 0.022f * grDepth + 0.008f * posDrive, 0.16f, 1.05f);
                const float tubeAsym  = std::clamp (0.022f + 0.0032f * grDepth + 0.0012f * posDrive, 0.022f, 0.15f);
                sigL = shapeTube (sigL, tubeDrive, tubeAsym, 0);
                sigR = shapeTube (sigR, tubeDrive, tubeAsym, 1);

                // 9. Dynamic HF high-shelf attenuation (~4.5 kHz, 0..-16 dB) when sc_hf_db < 0 dB
                const float hfBandL = hfDetHpf[0].run (hfKeyL);
                const float hfBandR = hfDetHpf[1].run (hfKeyR);
                float activeHfGrDb = 0.0f;

                if (hfDepth > 0.01f)
                {
                    float tgtHfGr = 0.0f;
                    if (! p.extScDisconnected)
                    {
                        const float hfPeak  = std::max (std::fabs (hfBandL), std::fabs (hfBandR));
                        const float hfOver  = gainToDb (hfPeak) - kFixedThresholdDb;
                        float effOver = 0.0f;
                        if (hfOver >= 3.0f)
                            effOver = hfOver;
                        else if (hfOver > -3.0f)
                        {
                            const float u = hfOver + 3.0f;
                            effOver = (u * u) / 12.0f;
                        }
                        tgtHfGr = -std::clamp (effOver * 0.85f, 0.0f, hfDepth);
                    }
                    const float hfCoef = (tgtHfGr < hfEnvDb) ? hfAtkCoef : hfRelCoef;
                    hfEnvDb = flushDenormal (hfEnvDb + hfCoef * (tgtHfGr - hfEnvDb));
                    if (std::fabs (hfEnvDb) < 1.0e-5f)
                        hfEnvDb = 0.0f;
                    hfEnvDb = std::clamp (hfEnvDb, -hfDepth, 0.0f);
                    activeHfGrDb = hfEnvDb * (1.0f - wDiscon);
                }
                else
                {
                    hfEnvDb = flushDenormal (hfEnvDb + hfRelCoef * (0.0f - hfEnvDb));
                    if (std::fabs (hfEnvDb) < 1.0e-4f)
                        hfEnvDb = 0.0f;
                    activeHfGrDb = hfEnvDb * (1.0f - wDiscon);
                }

                const float hfHalfGain = (activeHfGrDb < -1.0e-4f) ? dbToGain (0.5f * activeHfGrDb) : 1.0f;
                sigL = dynHfShelf[0].run (sigL, hfHalfGain);
                sigR = dynHfShelf[1].run (sigR, hfHalfGain);

                // 10. Switchable Interstage Transformer (OUT / IN, click-free 10 ms crossfade)
                const float xfmrL = runInterstage (sigL, 0);
                const float xfmrR = runInterstage (sigR, 1);
                inOutL = sigL + (xfmrL - sigL) * wXfmr;
                inOutR = sigR + (xfmrR - sigR) * wXfmr;

                return { activeGrDb, activeHfGrDb };
            }
        };

        class MrOss final : public Effect
        {
        public:
            MrOss() : Effect (EffectType::mrOss) {}

            void prepare (double sr, int) override
            {
                sampleRate = (std::isfinite (sr) && sr > 0.0) ? std::max (8000.0, sr) : 48000.0;
                outGainGlide.prepare (sampleRate, 18.0f);
                mixGlide.prepare (sampleRate, 18.0f);
                powerRamp.prepare (sampleRate, 10.0f);
                for (auto& d : dcBlock) d.prepare (sampleRate);

                lastOversample = param (oversample4xIndex) >= 0.5f;
                const double procRate = lastOversample ? sampleRate * 4.0 : sampleRate;
                core.prepare (procRate);
                reset();
            }

            void reset() noexcept override
            {
                lastOversample = param (oversample4xIndex) >= 0.5f;
                const double procRate = lastOversample ? sampleRate * 4.0 : sampleRate;

                for (auto& os : oversamplers) os.clear();
                for (auto& os : scOversamplers) os.clear();
                lastExtScActive = false;
                for (auto& d : dcBlock) d.prepare (sampleRate);
                for (auto& d : dryDelay) d.fill (0.0f);
                dryDelayPos = 0;

                outGainGlide.reset();
                mixGlide.reset();
                powerRamp.reset();
                core.prepare (procRate);

                osSwitchTotalSamples = std::max (1, static_cast<int> (std::lround (0.010 * sampleRate)));
                osSwitchSamplesLeft  = 0;
                osSwitchHold = { 0.0f, 0.0f };
                lastOut = { 0.0f, 0.0f };

                telGrDb.store (0.0f, std::memory_order_relaxed);
                telHfGrDb.store (0.0f, std::memory_order_relaxed);
                telExtScActive.store (false, std::memory_order_relaxed);
                telInterstageIn.store (param (interstageIndex) >= 0.5f, std::memory_order_relaxed);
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
                    dryDelayPos = 0;
                    core.setProcRate (procRate);
                    osSwitchTotalSamples = std::max (1, static_cast<int> (std::lround (0.010 * sampleRate)));
                    osSwitchSamplesLeft  = osSwitchTotalSamples;
                    osSwitchHold = lastOut;
                }

                const bool extScRequested    = param (extScIndex) >= 0.5f;
                const bool hasExternalBus    = (sidechainL != nullptr) && (sidechainR != nullptr);
                const bool extScActive       = extScRequested && hasExternalBus;
                const bool extScDisconnected = extScRequested && ! hasExternalBus;

                if (extScActive && ! lastExtScActive)
                    for (auto& os : scOversamplers) os.clear();
                lastExtScActive = extScActive;

                const int ratioStep = std::clamp (static_cast<int> (std::lround (param (ratioIndex))), 0, 3);
                const float rawAtkMs = std::clamp (param (attackMsIndex), 0.1f, 2.0f);

                OssCore::BlockParams bp;
                bp.inputDb           = std::clamp (param (inputDbIndex), 0.0f, 60.0f);
                bp.ratio             = kSteppedRatios[static_cast<size_t> (ratioStep)];
                bp.kneeDb            = kRatioKneeDb[static_cast<size_t> (ratioStep)];
                bp.attackMs          = rawAtkMs * kRatioAtkScale[static_cast<size_t> (ratioStep)];
                bp.releaseMs         = std::clamp (param (releaseMsIndex), 27.0f, 572.0f);
                bp.scHpfHz           = std::clamp (param (scHpfHzIndex), 20.0f, 500.0f);
                bp.scMidFreqHz       = std::clamp (param (scMidFreqHzIndex), 500.0f, 10000.0f);
                bp.scMidGainDb       = std::clamp (param (scMidGainDbIndex), -6.0f, 6.0f);
                bp.scHfDb            = std::clamp (param (scHfDbIndex), -16.0f, 0.0f);
                bp.interstageTarget  = param (interstageIndex) >= 0.5f ? 1.0f : 0.0f;
                bp.extScActive       = extScActive;
                bp.extScDisconnected = extScDisconnected;
                core.prepareBlock (bp);

                const float outDb         = std::clamp (param (outputDbIndex), -30.0f, 30.0f);
                const float outGainTarget = std::fabs (outDb) <= 1.0e-5f ? 1.0f : dbToGain (outDb);
                const float mixTarget     = std::clamp (param (mixPctIndex), 0.0f, 1.0f);
                const float powerTarget   = param (powerIndex) >= 0.5f ? 1.0f : 0.0f;

                float deepestGr   = 0.0f;
                float deepestHfGr = 0.0f;

                for (int i = 0; i < numSamples; ++i)
                {
                    const float inL = sanitize (left[i]);
                    const float inR = sanitize (right[i]);

                    // 1. Latency-aligned dry delay tap (16 samples at 4x, 0 at 1x)
                    const float delayedDryL = dryDelay[0][static_cast<size_t> (dryDelayPos)];
                    const float delayedDryR = dryDelay[1][static_cast<size_t> (dryDelayPos)];
                    dryDelay[0][static_cast<size_t> (dryDelayPos)] = inL;
                    dryDelay[1][static_cast<size_t> (dryDelayPos)] = inR;
                    if (++dryDelayPos >= detail::Oversampler4::latency)
                        dryDelayPos = 0;

                    const float alignedDryL = useOs ? delayedDryL : inL;
                    const float alignedDryR = useOs ? delayedDryR : inR;

                    const float outGain = outGainGlide.next (outGainTarget);
                    const float mix     = mixGlide.next (mixTarget);
                    const float power   = powerRamp.next (powerTarget);

                    const float scRawL = extScActive ? sanitize (sidechainL[i]) : 0.0f;
                    const float scRawR = extScActive ? sanitize (sidechainR[i]) : 0.0f;

                    float wetL = inL;
                    float wetR = inR;
                    float sampleGr   = 0.0f;
                    float sampleHfGr = 0.0f;

                    // 2. Variable-mu core + detector + dynamic HF + interstage transformer (4x or 1x)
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
                            const auto st = core.processSample (xL, xR, scUpL[k], scUpR[k], bp);
                            upL[k] = xL;
                            upR[k] = xR;
                            sampleGr   = std::min (sampleGr, st.grDb);
                            sampleHfGr = std::min (sampleHfGr, st.hfGrDb);
                        }

                        wetL = oversamplers[0].downsample (upL);
                        wetR = oversamplers[1].downsample (upR);
                    }
                    else
                    {
                        const auto st = core.processSample (wetL, wetR, scRawL, scRawR, bp);
                        sampleGr   = st.grDb;
                        sampleHfGr = st.hfGrDb;
                    }

                    // 3. First-order ~15 Hz DC blocker on wet path + OUTPUT stage
                    wetL = dcBlock[0].run (wetL) * outGain;
                    wetR = dcBlock[1].run (wetR) * outGain;

                    // 4. PDC-aligned parallel MIX and click-free POWER true bypass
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

                        const float effGr   = std::clamp (sampleGr * power, kTelemetryMinGrDb, 0.0f);
                        const float effHfGr = std::clamp (sampleHfGr * power, -16.0f, 0.0f);
                        deepestGr   = std::min (deepestGr, effGr);
                        deepestHfGr = std::min (deepestHfGr, effHfGr);
                    }

                    // 5. Smooth 10 ms de-click crossfade when toggling 1x <-> 4x live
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

                telGrDb.store (deepestGr, std::memory_order_relaxed);
                telHfGrDb.store (deepestHfGr, std::memory_order_relaxed);
                telExtScActive.store (extScActive, std::memory_order_relaxed);
                telInterstageIn.store (bp.interstageTarget >= 0.5f, std::memory_order_relaxed);
                telOversample4x.store (useOs, std::memory_order_relaxed);
                reduction.store (deepestGr, std::memory_order_relaxed);
            }

            [[nodiscard]] Telemetry telemetry() const noexcept
            {
                return {
                    telGrDb.load (std::memory_order_relaxed),
                    telHfGrDb.load (std::memory_order_relaxed),
                    telExtScActive.load (std::memory_order_relaxed),
                    telInterstageIn.load (std::memory_order_relaxed),
                    telOversample4x.load (std::memory_order_relaxed)
                };
            }

        private:
            double sampleRate      = 48000.0;
            bool   lastOversample  = false;
            bool   lastExtScActive = false;

            OssCore core {};

            std::array<detail::Oversampler4, 2> oversamplers {};
            std::array<detail::Oversampler4, 2> scOversamplers {};
            std::array<DcBlocker, 2> dcBlock {};

            std::array<std::array<float, detail::Oversampler4::latency>, 2> dryDelay {};
            int dryDelayPos = 0;

            detail::Glide outGainGlide {};
            detail::Glide mixGlide {};
            LinearRamp    powerRamp {};

            int osSwitchTotalSamples = 480;
            int osSwitchSamplesLeft  = 0;
            std::array<float, 2> osSwitchHold { 0.0f, 0.0f };
            std::array<float, 2> lastOut { 0.0f, 0.0f };

            std::atomic<float> telGrDb         { 0.0f };
            std::atomic<float> telHfGrDb       { 0.0f };
            std::atomic<bool>  telExtScActive  { false };
            std::atomic<bool>  telInterstageIn { true };
            std::atomic<bool>  telOversample4x { false };
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "input_db",       "Input",           "dB",   0.0f,    60.0f,   18.0f, false, false, nullptr },
            ParamSpec { "output_db",      "Output",          "dB", -30.0f,    30.0f,    0.0f, false, false, nullptr },
            ParamSpec { "ratio",          "Ratio",           "",     0.0f,     3.0f,    1.0f, false, false, "2:1|4:1|8:1|12:1" },
            ParamSpec { "attack_ms",      "Attack",          "ms",   0.1f,     2.0f,    0.6f, true,  false, nullptr },
            ParamSpec { "release_ms",     "Release",         "ms",  27.0f,   572.0f,  160.0f, true,  false, nullptr },
            ParamSpec { "mix_pct",        "Mix",             "%",    0.0f,     1.0f,    1.0f, false, false, nullptr },
            ParamSpec { "sc_hpf_hz",      "SC HPF",          "Hz",  20.0f,   500.0f,   20.0f, true,  false, nullptr },
            ParamSpec { "sc_mid_freq_hz", "SC Mid Freq",     "Hz", 500.0f, 10000.0f, 2500.0f, true,  false, nullptr },
            ParamSpec { "sc_mid_gain_db", "SC Mid Gain",     "dB",  -6.0f,     6.0f,    0.0f, false, false, nullptr },
            ParamSpec { "sc_hf_db",       "SC HF",           "dB", -16.0f,     0.0f,    0.0f, false, false, nullptr },
            ParamSpec { "ext_sc",         "Ext SC",          "",     0.0f,     1.0f,    0.0f, false, true,  nullptr },
            ParamSpec { "interstage",     "Interstage",      "",     0.0f,     1.0f,    1.0f, false, true,  nullptr },
            ParamSpec { "power",          "Power",           "",     0.0f,     1.0f,    1.0f, false, true,  nullptr },
            ParamSpec { "oversample_4x",  "4x Oversampling", "",     0.0f,     1.0f,    0.0f, false, true,  nullptr }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrOss>();
    }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrOss)
            return {};
        return static_cast<const MrOss&> (fx).telemetry();
    }
}
