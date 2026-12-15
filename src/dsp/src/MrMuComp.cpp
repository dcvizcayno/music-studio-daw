#include <ms/dsp/MrMuComp.h>

#include "Biquad.h"
#include "Glide.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace ms::dsp::mrMuComp
{
    namespace
    {
        constexpr double kAdaaEpsilon     = 1.0e-5;
        constexpr double kInputHeadroom   = 3.1622776601683795; // +10 dBFS input transformer headroom
        constexpr double kInvInputHeadroom = 1.0 / kInputHeadroom;
        constexpr double kTubeHeadroom    = 2.25;               // ~+7 dBFS Vari-Mu tube & output transformer headroom
        constexpr double kInvTubeHeadroom = 1.0 / kTubeHeadroom;
        constexpr double kDcBlockerHz     = 12.0;
        constexpr float  kMaxInputAbs     = 16.0f;
        constexpr float  kMinGrDb         = -30.0f;

        // 6-position stepped Time Constant table:
        // Pos 1..4: fixed attack/release
        // Pos 5: Dual-stage program-dependent (0.4 ms atk, 200 ms fast rel + 80 ms/2000 ms slow stage)
        // Pos 6: Mastering multi-stage program-dependent (0.2 ms atk, 300 ms fast rel + 60 ms/2000 ms mid + 250 ms/10000 ms slow)
        constexpr std::array<float, 6> kAttackMsTable  { 0.2f, 0.2f, 0.4f, 0.8f, 0.4f, 0.2f };
        constexpr std::array<float, 4> kFixedRelMsTbl  { 300.0f, 800.0f, 2000.0f, 5000.0f };

        [[nodiscard]] inline float sanitize (float x) noexcept
        {
            return std::isfinite (x) ? std::clamp (x, -kMaxInputAbs, kMaxInputAbs) : 0.0f;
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
            const double samples = std::max (1.0, static_cast<double> (timeMs) * 0.001 * sr);
            return static_cast<float> (1.0 - std::exp (-1.0 / samples));
        }

        /** Overflow-safe antiderivative of tanh(u):
            int tanh(u) du = ln(cosh(u)) = |u| + log1p(exp(-2|u|)) - ln(2). */
        [[nodiscard]] inline double antiderivOdd (double u) noexcept
        {
            const double au = std::abs (u);
            return au + std::log1p (std::exp (-2.0 * au)) - std::numbers::ln2;
        }

        /** Overflow-safe antiderivative of tanh(u)^2:
            int tanh(u)^2 du = u - tanh(u). */
        [[nodiscard]] inline double antiderivEven (double u) noexcept
        {
            return u - std::tanh (u);
        }

        /** Pure odd ADAA1 stage for input transformer: f(u) = tanh(u), exact small-signal unity. */
        struct AdaaOddStage
        {
            double prevU  = 0.0;
            double prevF1 = 0.0;

            void reset() noexcept
            {
                prevU  = 0.0;
                prevF1 = 0.0;
            }

            [[nodiscard]] double process (double u) noexcept
            {
                const double curF1 = antiderivOdd (u);
                const double diff  = u - prevU;
                double y = 0.0;
                if (std::abs (diff) <= kAdaaEpsilon)
                    y = std::tanh (0.5 * (u + prevU));
                else
                    y = (curF1 - prevF1) / diff;
                prevU  = u;
                prevF1 = curF1;
                return y;
            }
        };

        /** Split odd + even ADAA1 stage for Vari-Mu tube cell & output transformer.
            Separating odd/even antiderivatives guarantees smooth modulation of `asym`
            with zero division spikes when DC Bias is swept or automated. */
        struct AdaaTubeStage
        {
            double prevU      = 0.0;
            double prevF1Odd  = 0.0;
            double prevF1Even = 0.0;

            void reset() noexcept
            {
                prevU      = 0.0;
                prevF1Odd  = 0.0;
                prevF1Even = 0.0;
            }

            [[nodiscard]] double process (double u, double asym) noexcept
            {
                const double curF1Odd  = antiderivOdd (u);
                const double curF1Even = antiderivEven (u);
                const double diff      = u - prevU;
                double yOdd  = 0.0;
                double yEven = 0.0;
                if (std::abs (diff) <= kAdaaEpsilon)
                {
                    const double mid = 0.5 * (u + prevU);
                    const double t   = std::tanh (mid);
                    yOdd  = t;
                    yEven = t * t;
                }
                else
                {
                    const double invDiff = 1.0 / diff;
                    yOdd  = (curF1Odd - prevF1Odd) * invDiff;
                    yEven = (curF1Even - prevF1Even) * invDiff;
                }
                prevU      = u;
                prevF1Odd  = curF1Odd;
                prevF1Even = curF1Even;
                return yOdd + asym * yEven;
            }
        };

        /** 12 Hz 1-pole DC blocker in double precision with denormal flushing. */
        struct DcBlocker
        {
            double r     = 0.998;
            double prevX = 0.0;
            double prevY = 0.0;

            void prepare (double sr) noexcept
            {
                r = std::exp (-2.0 * std::numbers::pi * kDcBlockerHz / std::max (1000.0, sr));
                reset();
            }

            void reset() noexcept
            {
                prevX = 0.0;
                prevY = 0.0;
            }

            [[nodiscard]] double process (double x) noexcept
            {
                double y = x - prevX + r * prevY;
                if (! std::isfinite (y) || std::abs (y) < 1.0e-15)
                    y = 0.0;
                prevX = x;
                prevY = y;
                return y;
            }
        };

        class MrMuCompEffect final : public Effect
        {
        public:
            MrMuCompEffect() : Effect (EffectType::mrMuComp) {}

            [[nodiscard]] int latencySamples() const noexcept override { return 0; }

            void prepare (double sr, int) override
            {
                sampleRate = (std::isfinite (sr) && sr > 0.0) ? sr : 48000.0;

                inGainGlide.prepare (sampleRate, 5.0f);
                threshGlide.prepare (sampleRate, 5.0f);
                dcBiasGlide.prepare (sampleRate, 5.0f);
                outGainGlide.prepare (sampleRate, 5.0f);
                mixGlide.prepare (sampleRate, 5.0f);

                dcBlockL.prepare (sampleRate);
                dcBlockR.prepare (sampleRate);

                for (size_t i = 0; i < kAttackMsTable.size(); ++i)
                    atkCoefs[i] = timeCoef (kAttackMsTable[i], sampleRate);
                for (size_t i = 0; i < kFixedRelMsTbl.size(); ++i)
                    fixedRelCoefs[i] = timeCoef (kFixedRelMsTbl[i], sampleRate);

                // Pos 5: Dual-stage program-dependent (0.4 ms atk, 200 ms fast rel + 80 ms atk / 2000 ms slow rel)
                pos5FastRelCoef = timeCoef (200.0f, sampleRate);
                pos5SlowAtkCoef = timeCoef (80.0f, sampleRate);
                pos5SlowRelCoef = timeCoef (2000.0f, sampleRate);

                // Pos 6: Mastering multi-stage (0.2 ms atk, 300 ms fast rel + 60 ms/2000 ms mid + 250 ms/10000 ms slow)
                pos6FastRelCoef = timeCoef (300.0f, sampleRate);
                pos6MidAtkCoef  = timeCoef (60.0f, sampleRate);
                pos6MidRelCoef  = timeCoef (2000.0f, sampleRate);
                pos6SlowAtkCoef = timeCoef (250.0f, sampleRate);
                pos6SlowRelCoef = timeCoef (10000.0f, sampleRate);

                designedScHz = -1.0f;
                reset();
            }

            void reset() noexcept override
            {
                inGainGlide.reset();
                threshGlide.reset();
                dcBiasGlide.reset();
                outGainGlide.reset();
                mixGlide.reset();

                scHpfL.clear();
                scHpfR.clear();
                inXfmrL.reset();
                inXfmrR.reset();
                tubeL.reset();
                tubeR.reset();
                dcBlockL.reset();
                dcBlockR.reset();

                fbL = 0.0f;
                fbR = 0.0f;
                envDb = 0.0f;
                fastDb = 0.0f;
                midDb = 0.0f;
                slowDb = 0.0f;
                reduction.store (0.0f, std::memory_order_relaxed);
            }

            void process (float* left, float* right, int numSamples,
                          const float* sidechainL, const float* sidechainR, double) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0)
                    return;

                const float targetInGain  = dbToGain (std::clamp (param (inputGainIndex), -24.0f, 24.0f));
                const float targetThresh  = std::clamp (param (thresholdIndex), 0.0f, 10.0f);
                const int   tcPos         = std::clamp (static_cast<int> (std::lround (param (timeConstantIndex))), 0, 5);
                const float scFilterHz    = std::clamp (param (scFilterIndex), 20.0f, 1000.0f);
                const float targetDcBias  = std::clamp (param (dcBiasIndex), 0.0f, 10.0f);
                const float targetOutGain = dbToGain (std::clamp (param (outputGainIndex), -24.0f, 24.0f));
                const bool  extScEnabled  = param (extScIndex) >= 0.5f;
                const float targetMix     = std::clamp (param (mixIndex), 0.0f, 1.0f);

                const bool useExtSc = extScEnabled && sidechainL != nullptr && sidechainR != nullptr;
                const bool hpfOn    = scFilterHz > 20.5f;

                if (hpfOn && std::fabs (scFilterHz - designedScHz) > 0.25f)
                {
                    const double clampedHz = std::clamp (static_cast<double> (scFilterHz), 20.0, sampleRate * 0.45);
                    scHpfL.highPass (sampleRate, clampedHz, 0.7071067811865476);
                    scHpfR.highPass (sampleRate, clampedHz, 0.7071067811865476);
                    designedScHz = scFilterHz;
                }
                else if (! hpfOn && designedScHz > 0.0f)
                {
                    scHpfL.clear();
                    scHpfR.clear();
                    designedScHz = -1.0f;
                }

                const float atkCoef = atkCoefs[static_cast<size_t> (tcPos)];
                float deepestGrDb = 0.0f;

                for (int i = 0; i < numSamples; ++i)
                {
                    // 1. Input sanitization & dry tap (0-sample latency)
                    const float dryL = sanitize (left[i]);
                    const float dryR = sanitize (right[i]);

                    const float inGain  = inGainGlide.next (targetInGain);
                    const float thresh  = threshGlide.next (targetThresh);
                    const float dcBias  = dcBiasGlide.next (targetDcBias);
                    const float outGain = outGainGlide.next (targetOutGain);
                    const float mix     = mixGlide.next (targetMix);

                    // 2. Input Gain & Input Transformer ADAA1 stage (calibrated unity small-signal gain)
                    const double drvL = static_cast<double> (dryL) * static_cast<double> (inGain);
                    const double drvR = static_cast<double> (dryR) * static_cast<double> (inGain);
                    const double xL   = kInputHeadroom * inXfmrL.process (drvL * kInvInputHeadroom);
                    const double xR   = kInputHeadroom * inXfmrR.process (drvR * kInvInputHeadroom);

                    // 3. Feedback-style (or External Key) Stereo-Linked Vari-Mu Detector
                    float kL = useExtSc ? sanitize (sidechainL[i]) : fbL;
                    float kR = useExtSc ? sanitize (sidechainR[i]) : fbR;

                    if (hpfOn)
                    {
                        kL = scHpfL.run (kL);
                        kR = scHpfR.run (kR);
                    }

                    const float detPeak  = std::max (std::fabs (kL), std::fabs (kR));
                    const float levelDb  = gainToDb (detPeak);
                    const float threshValDb = thresholdDb (thresh);
                    const float over     = levelDb - threshValDb;

                    const float baseRatio = dcBiasRatio (dcBias);
                    const float knee      = dcBiasKneeDb (dcBias);

                    // Progressive Vari-Mu remote-cutoff curvature: ratio gently increases deeper into compression
                    const float progRatio = std::min (28.0f, baseRatio * (1.0f + 0.025f * std::max (0.0f, over)));
                    float desiredGrDb = 0.0f;

                    if (useExtSc)
                    {
                        // Feedforward gain computer for external key
                        const float slope = 1.0f - 1.0f / progRatio;
                        if (over > 0.5f * knee)
                            desiredGrDb = -slope * over;
                        else if (over > -0.5f * knee)
                        {
                            const float u = over + 0.5f * knee;
                            desiredGrDb = -slope * (u * u) / (2.0f * knee);
                        }
                    }
                    else
                    {
                        // Authentic feedback Vari-Mu gain computer with 1-step ZDF closed-loop normalization:
                        // Maps feedback knee width W_fb = 2*W / (1 + R) so total input knee equals `knee`
                        // and closed-loop steady-state ratio equals `progRatio` with unconditional stability.
                        const float kFb     = progRatio - 1.0f;
                        const float fbKnee  = (2.0f * knee) / (1.0f + progRatio);
                        const float halfFbK = 0.5f * fbKnee;

                        float targetGrFb = 0.0f;
                        float localSlope = 0.0f;
                        if (over > halfFbK)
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

                    desiredGrDb = std::clamp (desiredGrDb, kMinGrDb, 0.0f);

                    // 4. 6-Position Stepped Time Constant Envelope Ballistics
                    if (tcPos < 4)
                    {
                        const float relCoef = fixedRelCoefs[static_cast<size_t> (tcPos)];
                        const float c = desiredGrDb < envDb ? atkCoef : relCoef;
                        envDb += (desiredGrDb - envDb) * c;
                        fastDb = envDb;
                        midDb  = envDb;
                        slowDb = envDb;
                    }
                    else if (tcPos == 4)
                    {
                        // Pos 5: Dual-stage program-dependent (0.4 ms atk / 0.2 s fast + 2.0 s slow)
                        const float cFast = desiredGrDb < fastDb ? atkCoef : pos5FastRelCoef;
                        fastDb += (desiredGrDb - fastDb) * cFast;
                        const float cSlow = desiredGrDb < slowDb ? pos5SlowAtkCoef : pos5SlowRelCoef;
                        slowDb += (desiredGrDb - slowDb) * cSlow;
                        envDb = std::min (fastDb, slowDb);
                        midDb = slowDb;
                    }
                    else
                    {
                        // Pos 6: Mastering multi-stage (0.2 ms atk / 0.3 s fast + 2.0 s mid + 10.0 s slow)
                        const float cFast = desiredGrDb < fastDb ? atkCoef : pos6FastRelCoef;
                        fastDb += (desiredGrDb - fastDb) * cFast;
                        const float cMid = desiredGrDb < midDb ? pos6MidAtkCoef : pos6MidRelCoef;
                        midDb += (desiredGrDb - midDb) * cMid;
                        const float cSlow = desiredGrDb < slowDb ? pos6SlowAtkCoef : pos6SlowRelCoef;
                        slowDb += (desiredGrDb - slowDb) * cSlow;
                        envDb = std::min ({ fastDb, midDb, slowDb });
                    }

                    // Flush tiny envelope residuals to zero (zero denormals)
                    if (std::fabs (envDb)  < 1.0e-5f) envDb  = 0.0f;
                    if (std::fabs (fastDb) < 1.0e-5f) fastDb = 0.0f;
                    if (std::fabs (midDb)  < 1.0e-5f) midDb  = 0.0f;
                    if (std::fabs (slowDb) < 1.0e-5f) slowDb = 0.0f;

                    envDb = std::clamp (envDb, kMinGrDb, 0.0f);
                    if (envDb < deepestGrDb)
                        deepestGrDb = envDb;

                    // 5. Vari-Mu Tube Gain Cell & Output Transformer ADAA1 Stage + 12 Hz DC Blocker
                    const double grLin = static_cast<double> (dbToGain (envDb));
                    const double cellL = xL * grLin;
                    const double cellR = xR * grLin;

                    const double asym = 0.03 + 0.05 * static_cast<double> (dcBias * 0.1f);
                    const double wetTubeL = dcBlockL.process (kTubeHeadroom * tubeL.process (cellL * kInvTubeHeadroom, asym));
                    const double wetTubeR = dcBlockR.process (kTubeHeadroom * tubeR.process (cellR * kInvTubeHeadroom, asym));

                    const float postCellL = sanitize (static_cast<float> (wetTubeL));
                    const float postCellR = sanitize (static_cast<float> (wetTubeR));

                    // Feed post-tube cell output (before output_gain and mix) back into internal detector
                    fbL = postCellL;
                    fbR = postCellR;

                    // 6. Clean Output Gain & 0-Sample Phase-Aligned Parallel Mix
                    if (mix <= 1.0e-6f && targetMix <= 1.0e-6f)
                    {
                        left[i]  = dryL;
                        right[i] = dryR;
                    }
                    else
                    {
                        const float wetL = postCellL * outGain;
                        const float wetR = postCellR * outGain;
                        left[i]  = dryL + (wetL - dryL) * mix;
                        right[i] = dryR + (wetR - dryR) * mix;
                    }
                }

                reduction.store (deepestGrDb, std::memory_order_relaxed);
            }

        private:
            double sampleRate = 48000.0;

            detail::Glide inGainGlide, threshGlide, dcBiasGlide, outGainGlide, mixGlide;
            detail::Biquad scHpfL, scHpfR;
            float designedScHz = -1.0f;

            AdaaOddStage  inXfmrL, inXfmrR;
            AdaaTubeStage tubeL, tubeR;
            DcBlocker     dcBlockL, dcBlockR;

            std::array<float, 6> atkCoefs {};
            std::array<float, 4> fixedRelCoefs {};
            float pos5FastRelCoef = 0.001f;
            float pos5SlowAtkCoef = 0.001f;
            float pos5SlowRelCoef = 0.0001f;
            float pos6FastRelCoef = 0.001f;
            float pos6MidAtkCoef  = 0.001f;
            float pos6MidRelCoef  = 0.0001f;
            float pos6SlowAtkCoef = 0.0001f;
            float pos6SlowRelCoef = 0.00001f;

            float fbL    = 0.0f;
            float fbR    = 0.0f;
            float envDb  = 0.0f;
            float fastDb = 0.0f;
            float midDb  = 0.0f;
            float slowDb = 0.0f;
        };
    }

    float thresholdDb (float dial0to10) noexcept
    {
        return -4.0f * std::clamp (dial0to10, 0.0f, 10.0f);
    }

    float dcBiasRatio (float dcBias0to10) noexcept
    {
        const float t = std::clamp (dcBias0to10, 0.0f, 10.0f) * 0.1f;
        return 1.5f * std::pow (20.0f / 1.5f, t);
    }

    float dcBiasKneeDb (float dcBias0to10) noexcept
    {
        const float t = std::clamp (dcBias0to10, 0.0f, 10.0f) * 0.1f;
        return 18.0f - 16.0f * t;
    }

    float naiveTubeShape (float x, float asym) noexcept
    {
        if (! std::isfinite (x))
            return 0.0f;
        const double u = static_cast<double> (x);
        const double b = std::isfinite (asym) ? static_cast<double> (asym) : 0.0;
        const double t = std::tanh (u);
        return static_cast<float> (t + b * t * t);
    }

    float adaa1TubeShape (double x, double& prevX, double& prevF1, double asym) noexcept
    {
        if (! std::isfinite (x))
            x = 0.0;
        if (! std::isfinite (asym))
            asym = 0.0;

        const double curF1 = antiderivOdd (x) + asym * antiderivEven (x);
        const double diff  = x - prevX;
        double y = 0.0;
        if (std::abs (diff) <= kAdaaEpsilon)
        {
            const double mid = 0.5 * (x + prevX);
            const double t   = std::tanh (mid);
            y = t + asym * t * t;
        }
        else
        {
            y = (curF1 - prevF1) / diff;
        }

        prevX  = x;
        prevF1 = curF1;
        return static_cast<float> (y);
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "input_gain",    "Input",         "dB", -24.0f,   24.0f,  0.0f, false, false, nullptr },
            ParamSpec { "threshold",     "Threshold",     "",     0.0f,   10.0f,  0.0f, false, false, nullptr },
            ParamSpec { "time_constant", "Time Constant", "",     0.0f,    5.0f,  0.0f, false, false, "1|2|3|4|5|6" },
            ParamSpec { "sc_filter",     "SC Filter",     "Hz",  20.0f, 1000.0f, 20.0f, true,  false, nullptr },
            ParamSpec { "dc_bias",       "DC Bias",       "",     0.0f,   10.0f,  2.0f, false, false, nullptr },
            ParamSpec { "output_gain",   "Output",        "dB", -24.0f,   24.0f,  0.0f, false, false, nullptr },
            ParamSpec { "ext_sc",        "Ext SC",        "",     0.0f,    1.0f,  0.0f, false, true,  nullptr },
            ParamSpec { "mix",           "Mix",           "%",    0.0f,    1.0f,  1.0f, false, false, nullptr }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrMuCompEffect>();
    }
}
