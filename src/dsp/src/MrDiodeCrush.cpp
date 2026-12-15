#include <ms/dsp/MrDiodeCrush.h>

#include "Biquad.h"
#include "Glide.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace ms::dsp::mrDiodeCrush
{
    namespace
    {
        constexpr double kTwoPi  = 2.0 * std::numbers::pi;
        constexpr double kLn2    = 0.693147180559945309417232121458176568;
        constexpr double kAdaaEps = 1.0e-5;
        constexpr float  kKneeDb = 6.0f;
        constexpr double kButterworthQ = 0.70710678118654752440;

        constexpr std::array<float, 5> kRatioTable    { 1.5f, 2.0f, 3.0f, 4.0f, 6.0f };
        constexpr std::array<float, 4> kAttackMsTable { 0.1f, 1.0f, 10.0f, 30.0f };
        constexpr std::array<float, 4> kReleaseMsTable { 100.0f, 400.0f, 800.0f, 1500.0f };

        [[nodiscard]] inline float sanitize (float x) noexcept
        {
            return std::isfinite (x) ? x : 0.0f;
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

        /** Overflow-safe ln(cosh(u)) in double precision for all finite u. */
        [[nodiscard]] inline double safeLogCosh (double u) noexcept
        {
            const double au = std::fabs (u);
            return au + std::log1p (std::exp (-2.0 * au)) - kLn2;
        }

        /** One-pole 12 Hz DC blocker to remove subtle even-harmonic DC bias from the diode bridge. */
        struct DcBlocker
        {
            void prepare (double sr) noexcept
            {
                const double safeSr = (std::isfinite (sr) && sr > 0.0) ? sr : 48000.0;
                r = static_cast<float> (std::clamp (1.0 - (kTwoPi * 12.0 / std::max (8000.0, safeSr)), 0.90, 0.9998));
                reset();
            }

            void reset() noexcept
            {
                x1 = 0.0f;
                y1 = 0.0f;
            }

            [[nodiscard]] float run (float x) noexcept
            {
                const float in = std::isfinite (x) ? x : 0.0f;
                const float y  = in - x1 + r * y1;
                x1 = in;
                y1 = (std::isfinite (y) && std::fabs (y) > 1.0e-20f) ? y : 0.0f;
                return y1;
            }

            float r  = 0.9984f;
            float x1 = 0.0f;
            float y1 = 0.0f;
        };

        /** C1-smooth raised-cosine 5 ms crossfade ramp for clickless power bypass. */
        struct PowerRamp
        {
            void prepare (double sr, float timeMs = 5.0f) noexcept
            {
                const double safeSr = (std::isfinite (sr) && sr > 0.0) ? sr : 48000.0;
                const double samples = std::max (1.0, static_cast<double> (timeMs) * 0.001 * safeSr);
                step = static_cast<float> (1.0 / samples);
                reset();
            }

            void reset() noexcept
            {
                primed = false;
                phase  = 1.0f;
            }

            [[nodiscard]] float next (bool active) noexcept
            {
                const float target = active ? 1.0f : 0.0f;
                if (! primed)
                {
                    phase  = target;
                    primed = true;
                    return phase;
                }
                if (phase < target)
                    phase = std::min (target, phase + step);
                else if (phase > target)
                    phase = std::max (target, phase - step);

                if (phase <= 0.0f)
                    return 0.0f;
                if (phase >= 1.0f)
                    return 1.0f;
                return 0.5f - 0.5f * std::cos (std::numbers::pi_v<float> * phase);
            }

            float step   = 1.0f / 240.0f;
            float phase  = 1.0f;
            bool  primed = false;
        };

        class MrDiodeCrushEffect final : public Effect
        {
        public:
            MrDiodeCrushEffect() : Effect (EffectType::mrDiodeCrush) {}

            [[nodiscard]] int latencySamples() const noexcept override { return 0; }

            void prepare (double sr, int) override
            {
                sampleRate = (std::isfinite (sr) && sr > 0.0) ? sr : 48000.0;

                threshGlide.prepare (sampleRate, 5.0f);
                slopeGlide.prepare (sampleRate, 5.0f);
                makeupGlide.prepare (sampleRate, 5.0f);
                mixGlide.prepare (sampleRate, 5.0f);
                powerRamp.prepare (sampleRate, 5.0f);

                rmsCoef = timeCoef (4.0f, sampleRate);

                // Auto 1: fast ~100 ms transient + ~800 ms program-dependent recovery
                auto1FastRelCoef = timeCoef (100.0f, sampleRate);
                auto1SlowAtkCoef = timeCoef (110.0f, sampleRate);
                auto1SlowRelCoef = timeCoef (800.0f, sampleRate);

                // Auto 2: smooth ~200 ms transient + ~1500 ms bus/mastering recovery
                auto2FastRelCoef = timeCoef (200.0f, sampleRate);
                auto2SlowAtkCoef = timeCoef (180.0f, sampleRate);
                auto2SlowRelCoef = timeCoef (1500.0f, sampleRate);

                dcBlockL.prepare (sampleRate);
                dcBlockR.prepare (sampleRate);

                designedHpfHz = -1.0f;
                reset();
            }

            void reset() noexcept override
            {
                threshGlide.reset();
                slopeGlide.reset();
                makeupGlide.reset();
                mixGlide.reset();
                powerRamp.reset();

                scHpfL.clear();
                scHpfR.clear();
                designedHpfHz = -1.0f;

                adaaL.reset();
                adaaR.reset();
                dcBlockL.reset();
                dcBlockR.reset();

                rmsSq      = 0.0f;
                envDb      = 0.0f;
                autoFastDb = 0.0f;
                autoSlowDb = 0.0f;

                reduction.store (0.0f, std::memory_order_relaxed);
            }

            void process (float* left, float* right, int numSamples,
                          const float*, const float*, double) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0)
                    return;

                const int   ratioIdx = std::clamp (static_cast<int> (std::lround (param (ratioIndex))), 0, 4);
                const float targetThresh = std::clamp (param (thresholdIndex), -64.0f, 0.0f);
                const int   atkIdx   = std::clamp (static_cast<int> (std::lround (param (attackIndex))), 0, 3);
                const int   relIdx   = std::clamp (static_cast<int> (std::lround (param (releaseIndex))), 0, 5);
                const float scFilterHz = std::clamp (param (scFilterIndex), 10.0f, 200.0f);
                const float targetMakeupGain = dbToGain (std::clamp (param (makeupGainIndex), 0.0f, 25.0f));
                const float targetMix = std::clamp (param (mixIndex), 0.0f, 1.0f);
                const bool  powerOn   = param (powerIndex) >= 0.5f;

                const float ratio = kRatioTable[static_cast<size_t> (ratioIdx)];
                const float targetSlope = 1.0f - (1.0f / ratio);
                const float atkCoef = timeCoef (kAttackMsTable[static_cast<size_t> (atkIdx)], sampleRate);

                const bool  isAuto1 = (relIdx == 4);
                const bool  isAuto2 = (relIdx == 5);
                const bool  isAuto  = isAuto1 || isAuto2;
                const float fixedRelCoef = isAuto
                    ? auto1FastRelCoef
                    : timeCoef (kReleaseMsTable[static_cast<size_t> (relIdx)], sampleRate);
                const float autoFastRel = isAuto2 ? auto2FastRelCoef : auto1FastRelCoef;
                const float autoSlowAtk = isAuto2 ? auto2SlowAtkCoef : auto1SlowAtkCoef;
                const float autoSlowRel = isAuto2 ? auto2SlowRelCoef : auto1SlowRelCoef;

                const bool hpfOn = scFilterHz > 10.5f;
                if (hpfOn && std::fabs (scFilterHz - designedHpfHz) > 0.1f)
                {
                    const double clampedHz = std::clamp (static_cast<double> (scFilterHz), 10.0, sampleRate * 0.45);
                    scHpfL.highPass (sampleRate, clampedHz, kButterworthQ);
                    scHpfR.highPass (sampleRate, clampedHz, kButterworthQ);
                    designedHpfHz = scFilterHz;
                }
                else if (! hpfOn && designedHpfHz > 0.0f)
                {
                    scHpfL.clear();
                    scHpfR.clear();
                    designedHpfHz = -1.0f;
                }

                float deepestGrDb = 0.0f;

                for (int i = 0; i < numSamples; ++i)
                {
                    const float inL = sanitize (left[i]);
                    const float inR = sanitize (right[i]);

                    const float thresh = threshGlide.next (targetThresh);
                    const float slope  = slopeGlide.next (targetSlope);
                    const float makeup = makeupGlide.next (targetMakeupGain);
                    const float mix    = mixGlide.next (targetMix);
                    const float pwrMix = powerRamp.next (powerOn);

                    if (pwrMix <= 0.0f && ! powerOn)
                    {
                        // Settled true dry bypass: keep state cleanly decayed so power-on is clickless.
                        envDb      = 0.0f;
                        autoFastDb = 0.0f;
                        autoSlowDb = 0.0f;
                        rmsSq      = 0.0f;
                        adaaL.reset();
                        adaaR.reset();
                        dcBlockL.reset();
                        dcBlockR.reset();
                        left[i]  = inL;
                        right[i] = inR;
                        continue;
                    }

                    // Internal sidechain HPF (detector-only, 12 dB/oct Butterworth)
                    float kL = inL;
                    float kR = inR;
                    if (hpfOn)
                    {
                        kL = scHpfL.run (kL);
                        kR = scHpfR.run (kR);
                    }

                    // Stereo-linked full-wave peak/RMS hybrid detector
                    const float peak = std::max (std::fabs (kL), std::fabs (kR));
                    const float sq   = 0.5f * (kL * kL + kR * kR);
                    rmsSq += (sq - rmsSq) * rmsCoef;
                    if (rmsSq < 1.0e-18f)
                        rmsSq = 0.0f;
                    const float rms = std::sqrt (rmsSq);
                    const float detLevel = 0.65f * peak + 0.35f * rms;
                    const float levelDb  = gainToDb (detLevel);

                    // Soft-knee diode-bridge transfer curve
                    const float over = levelDb - thresh;
                    float targetGrDb = 0.0f;
                    if (over > 0.5f * kKneeDb)
                    {
                        targetGrDb = -slope * over;
                    }
                    else if (over > -0.5f * kKneeDb)
                    {
                        const float x = over + 0.5f * kKneeDb;
                        targetGrDb = -slope * (x * x) / (2.0f * kKneeDb);
                    }

                    // Envelope follower: fixed release or dual-stage Auto 1 / Auto 2
                    if (isAuto)
                    {
                        const float cFast = targetGrDb < autoFastDb ? atkCoef : autoFastRel;
                        autoFastDb += (targetGrDb - autoFastDb) * cFast;
                        const float cSlow = targetGrDb < autoSlowDb ? autoSlowAtk : autoSlowRel;
                        autoSlowDb += (targetGrDb - autoSlowDb) * cSlow;
                        envDb = std::min (autoFastDb, autoSlowDb);
                    }
                    else
                    {
                        const float c = targetGrDb < envDb ? atkCoef : fixedRelCoef;
                        envDb += (targetGrDb - envDb) * c;
                        autoFastDb = envDb;
                        autoSlowDb = envDb;
                    }

                    if (std::fabs (envDb) < 1.0e-5f)      envDb = 0.0f;
                    if (std::fabs (autoFastDb) < 1.0e-5f) autoFastDb = 0.0f;
                    if (std::fabs (autoSlowDb) < 1.0e-5f) autoSlowDb = 0.0f;

                    if (envDb < deepestGrDb)
                        deepestGrDb = envDb;

                    // Diode-bridge + input transformer embedded ADAA1 harmonic stage
                    // Harmonics scale organically with both signal level and gain reduction depth
                    const double grDepth = std::clamp (static_cast<double> (-envDb) / 20.0, 0.0, 1.0);
                    const double drive   = 0.30 + 1.20 * grDepth;
                    const double asym    = 0.03 + 0.15 * grDepth;
                    const double invDrive = 1.0 / drive;

                    const float grGain  = dbToGain (envDb);
                    const double shapedL = adaa1DiodeShape (drive * static_cast<double> (inL), adaaL, asym) * invDrive;
                    const double shapedR = adaa1DiodeShape (drive * static_cast<double> (inR), adaaR, asym) * invDrive;

                    const float wetL = dcBlockL.run (static_cast<float> (shapedL) * grGain) * makeup;
                    const float wetR = dcBlockR.run (static_cast<float> (shapedR) * grGain) * makeup;

                    const float effMix = mix * pwrMix;
                    if (effMix <= 1.0e-6f)
                    {
                        left[i]  = inL;
                        right[i] = inR;
                    }
                    else
                    {
                        const float outL = inL + (wetL - inL) * effMix;
                        const float outR = inR + (wetR - inR) * effMix;
                        left[i]  = sanitize (outL);
                        right[i] = sanitize (outR);
                    }
                }

                reduction.store (powerOn ? deepestGrDb : 0.0f, std::memory_order_relaxed);
            }

        private:
            double sampleRate = 48000.0;

            detail::Glide threshGlide;
            detail::Glide slopeGlide;
            detail::Glide makeupGlide;
            detail::Glide mixGlide;
            PowerRamp     powerRamp;

            detail::Biquad scHpfL;
            detail::Biquad scHpfR;
            float designedHpfHz = -1.0f;

            Adaa1State adaaL;
            Adaa1State adaaR;
            DcBlocker  dcBlockL;
            DcBlocker  dcBlockR;

            float rmsCoef          = 0.005f;
            float auto1FastRelCoef = 0.0002f;
            float auto1SlowAtkCoef = 0.0002f;
            float auto1SlowRelCoef = 0.00003f;
            float auto2FastRelCoef = 0.0001f;
            float auto2SlowAtkCoef = 0.0001f;
            float auto2SlowRelCoef = 0.000015f;

            float rmsSq      = 0.0f;
            float envDb      = 0.0f;
            float autoFastDb = 0.0f;
            float autoSlowDb = 0.0f;
        };
    }

    double naiveDiodeShape (double u, double asym) noexcept
    {
        if (! std::isfinite (u))
            return 0.0;
        const double clampedU = std::clamp (u, -64.0, 64.0);
        const double a = std::isfinite (asym) ? std::clamp (asym, -0.5, 0.5) : 0.0;
        const double t = std::tanh (clampedU);
        return t + a * t * t;
    }

    double adaa1DiodeShape (double u, Adaa1State& state, double asym) noexcept
    {
        if (! std::isfinite (u))
        {
            state.reset();
            return 0.0;
        }

        const double clampedU = std::clamp (u, -64.0, 64.0);
        const double a        = std::isfinite (asym) ? std::clamp (asym, -0.5, 0.5) : 0.0;
        const double f1Odd    = safeLogCosh (clampedU);
        const double f1Even   = clampedU - std::tanh (clampedU);

        if (! state.primed)
        {
            state.uPrev      = clampedU;
            state.f1OddPrev  = f1Odd;
            state.f1EvenPrev = f1Even;
            state.primed     = true;
            return naiveDiodeShape (clampedU, a);
        }

        const double du = clampedU - state.uPrev;
        double y = 0.0;
        if (std::fabs (du) <= kAdaaEps)
        {
            y = naiveDiodeShape (0.5 * (clampedU + state.uPrev), a);
        }
        else
        {
            const double invDu = 1.0 / du;
            const double yOdd  = (f1Odd - state.f1OddPrev) * invDu;
            const double yEven = (f1Even - state.f1EvenPrev) * invDu;
            y = yOdd + a * yEven;
        }

        state.uPrev      = clampedU;
        state.f1OddPrev  = f1Odd;
        state.f1EvenPrev = f1Even;
        return std::isfinite (y) ? y : 0.0;
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "ratio",       "Ratio",     "",   0.0f,   4.0f,   2.0f, false, false, "1.5:1|2:1|3:1|4:1|6:1" },
            ParamSpec { "threshold",   "Threshold", "dB", -64.0f, 0.0f, -12.0f, false, false, nullptr },
            ParamSpec { "attack",      "Attack",    "",   0.0f,   3.0f,   2.0f, false, false, "0.1 ms|1 ms|10 ms|30 ms" },
            ParamSpec { "release",     "Release",   "",   0.0f,   5.0f,   4.0f, false, false, "100 ms|400 ms|800 ms|1500 ms|Auto 1|Auto 2" },
            ParamSpec { "sc_filter",   "SC Filter", "Hz", 10.0f, 200.0f, 10.0f, true,  false, nullptr },
            ParamSpec { "makeup_gain", "Gain",      "dB", 0.0f,  25.0f,   0.0f, false, false, nullptr },
            ParamSpec { "mix",         "Mix",       "%",  0.0f,   1.0f,   1.0f, false, false, nullptr },
            ParamSpec { "power",       "Power",     "",   0.0f,   1.0f,   1.0f, false, true,  nullptr }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrDiodeCrushEffect>();
    }
}
