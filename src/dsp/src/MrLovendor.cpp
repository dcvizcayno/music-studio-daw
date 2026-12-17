#include <ms/dsp/MrLovendor.h>

#include "Biquad.h"
#include "Glide.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <numbers>

namespace ms::dsp::mrLovendor
{
    namespace
    {
        constexpr double kTwoPi              = 2.0 * std::numbers::pi;
        constexpr double kLn2                = 0.693147180559945309417232121458176568;
        constexpr double kButterworthQ       = 0.70710678118654752440;
        constexpr double kAdaaEps            = 1.0e-5;
        constexpr double kAdaaClamp          = 24.0;
        constexpr double kSmallUTaylorLimit  = 1.0e-2;
        constexpr float  kVuReferenceAverage = vuReferencePeak * 0.63661977236758134308f; // 2 / pi
        constexpr float  kDenormalFloat      = 1.0e-20f;
        constexpr double kDenormalDouble     = 1.0e-24;
        constexpr int    kMaxChunkSamples    = 512;

        // DI contour frequencies & max gains at 100% DI Level (scaled linearly from 0 dB at 0%)
        constexpr double kDiLowShelfHz       = 65.0;
        constexpr double kDiLowShelfMaxDb    = -1.0;
        constexpr double kDiMidBellHz        = 1200.0;
        constexpr double kDiMidBellQ         = 0.85;
        constexpr double kDiMidBellMaxDb     = 1.6;
        constexpr double kDiHighShelfHz      = 8000.0;
        constexpr double kDiHighShelfMaxDb   = 1.1;
        constexpr float  kDiCompMaxDb        = -0.35f;

        // ND bell & harmonic constants
        constexpr double kNdBellQ            = 0.85;
        constexpr double kNdBaseBumpDb       = 1.0;
        constexpr double kNdExtractQ         = 1.1;
        constexpr double kNdHarmLpfRatio     = 5.0;

        [[nodiscard]] inline float sanitize (float x) noexcept
        {
            if (! std::isfinite (x))
                return 0.0f;
            return std::fabs (x) < kDenormalFloat ? 0.0f : x;
        }

        [[nodiscard]] inline double sanitizeDouble (double x) noexcept
        {
            if (! std::isfinite (x))
                return 0.0;
            return std::fabs (x) < kDenormalDouble ? 0.0 : x;
        }

        [[nodiscard]] inline float dbToGain (float db) noexcept
        {
            return std::pow (10.0f, db * 0.05f);
        }

        [[nodiscard]] inline float gainToDb (float g) noexcept
        {
            return g > 1.0e-6f ? 20.0f * std::log10 (g) : -120.0f;
        }

        /** Evaluates ADAA1 for both odd delta (tanh(u) - u) and even (tanh^2(u)) simultaneously,
            keeping their antiderivatives separate so changing asymmetry never introduces derivative error.
            Computes exp(-2*|u|) once to obtain both tanh(u) and ln(cosh(u)) without overflow. */
        inline void evalAdaa1OddEven (double u, Adaa1DeltaState& state, double& yOdd, double& yEven) noexcept
        {
            if (! std::isfinite (u))
            {
                state.reset();
                yOdd  = 0.0;
                yEven = 0.0;
                return;
            }

            const double clampedU = std::clamp (u, -kAdaaClamp, kAdaaClamp);
            const double au       = std::fabs (clampedU);
            double th = 0.0, odd1 = 0.0, even1 = 0.0;
            if (au < kSmallUTaylorLimit)
            {
                const double u2 = clampedU * clampedU;
                th    = clampedU * (1.0 - u2 * (1.0 / 3.0 - u2 * (2.0 / 15.0)));
                odd1  = u2 * u2 * (-1.0 / 12.0 + u2 * (1.0 / 45.0 - u2 * (17.0 / 2520.0)));
                even1 = clampedU * u2 * (1.0 / 3.0 + u2 * (-2.0 / 15.0 + u2 * (17.0 / 315.0)));
            }
            else
            {
                const double e     = std::exp (-2.0 * au);
                const double absTh = (1.0 - e) / (1.0 + e);
                th    = clampedU >= 0.0 ? absTh : -absTh;
                odd1  = (au + std::log1p (e) - kLn2) - 0.5 * clampedU * clampedU;
                even1 = clampedU - th;
            }

            if (! state.primed)
            {
                state.uPrev      = clampedU;
                state.f1OddPrev  = odd1;
                state.f1EvenPrev = even1;
                state.primed     = true;
                yOdd             = th - clampedU;
                yEven            = th * th;
                return;
            }

            const double du = clampedU - state.uPrev;
            if (std::fabs (du) <= kAdaaEps)
            {
                const double um = 0.5 * (clampedU + state.uPrev);
                const double aum = std::fabs (um);
                double tm = 0.0;
                if (aum < kSmallUTaylorLimit)
                {
                    const double um2 = um * um;
                    tm = um * (1.0 - um2 * (1.0 / 3.0 - um2 * (2.0 / 15.0)));
                }
                else
                {
                    const double em = std::exp (-2.0 * aum);
                    const double absTm = (1.0 - em) / (1.0 + em);
                    tm = um >= 0.0 ? absTm : -absTm;
                }
                yOdd  = tm - um;
                yEven = tm * tm;
            }
            else
            {
                const double invDu = 1.0 / du;
                yOdd               = (odd1 - state.f1OddPrev) * invDu;
                yEven              = (even1 - state.f1EvenPrev) * invDu;
            }

            state.uPrev      = clampedU;
            state.f1OddPrev  = odd1;
            state.f1EvenPrev = even1;

            if (! std::isfinite (yOdd))  yOdd  = 0.0;
            if (! std::isfinite (yEven)) yEven = 0.0;
        }

        /** Fast memoryless odd/even evaluation from precomputed drive/asym/scale. */
        [[nodiscard]] inline double evalDeltaNaiveCoeffs (double x, double drive, double wOdd, double wEven, double scale) noexcept
        {
            const double clampedU = std::clamp (drive * x, -kAdaaClamp, kAdaaClamp);
            const double au = std::fabs (clampedU);
            double th = 0.0;
            if (au < kSmallUTaylorLimit)
            {
                const double u2 = clampedU * clampedU;
                th = clampedU * (1.0 - u2 * (1.0 / 3.0 - u2 * (2.0 / 15.0)));
            }
            else
            {
                const double e = std::exp (-2.0 * au);
                const double absTh = (1.0 - e) / (1.0 + e);
                th = clampedU >= 0.0 ? absTh : -absTh;
            }
            return sanitizeDouble (scale * (wOdd * (th - clampedU) + wEven * (th * th)));
        }

        /** Fast ADAA1 odd/even evaluation from precomputed drive/asym/scale. */
        [[nodiscard]] inline double evalDeltaAdaa1Coeffs (double x, double drive, double wOdd, double wEven, double scale, Adaa1DeltaState& state) noexcept
        {
            double yOdd = 0.0, yEven = 0.0;
            evalAdaa1OddEven (drive * x, state, yOdd, yEven);
            return sanitizeDouble (scale * (wOdd * yOdd + wEven * yEven));
        }

        /** Perceptual DI level taper: exact 0 at 0%, exact 1 at 100%, keeps subtle 12-25% settings useful. */
        [[nodiscard]] inline double diLevelCurve (double levelNorm) noexcept
        {
            const double t = std::isfinite (levelNorm) ? std::clamp (levelNorm, 0.0, 1.0) : 0.0;
            if (t <= 1.0e-6)
                return 0.0;
            return std::pow (t, 0.70);
        }

        /** DI nonlinear delta only (without the untouched linear term x), memoryless. */
        [[nodiscard]] inline double diDeltaNaive (double x, double levelNorm) noexcept
        {
            if (! std::isfinite (x))
                return 0.0;
            const double t = diLevelCurve (levelNorm);
            if (t <= 1.0e-6)
                return 0.0;
            const double drive    = 1.3 + 2.7 * t;
            const double asym     = 0.16 * t;
            const double clampedU = std::clamp (drive * x, -kAdaaClamp, kAdaaClamp);
            const double th       = std::tanh (clampedU);
            const double yOdd     = th - clampedU;
            const double yEven    = th * th;
            return sanitizeDouble ((t / drive) * (yOdd + asym * yEven));
        }

        /** DI nonlinear delta only (without the untouched linear term x), 1st-order ADAA. */
        [[nodiscard]] inline double diDeltaAdaa1 (double x, double levelNorm, Adaa1DeltaState& state) noexcept
        {
            if (! std::isfinite (x))
            {
                state.reset();
                return 0.0;
            }
            const double t = diLevelCurve (levelNorm);
            if (t <= 1.0e-6)
            {
                state.reset();
                return 0.0;
            }
            const double drive = 1.3 + 2.7 * t;
            const double asym  = 0.16 * t;
            double yOdd = 0.0, yEven = 0.0;
            evalAdaa1OddEven (drive * x, state, yOdd, yEven);
            return sanitizeDouble ((t / drive) * (yOdd + asym * yEven));
        }

        /** Denormal-safe biquad step. */
        [[nodiscard]] inline float runClean (detail::Biquad& b, float x) noexcept
        {
            const float y = b.run (x);
            if (std::fabs (b.z1) < kDenormalDouble) b.z1 = 0.0;
            if (std::fabs (b.z2) < kDenormalDouble) b.z2 = 0.0;
            return sanitize (y);
        }

        /** One-pole DC blocker for nonlinear harmonic / color contributions. */
        struct DcBlocker
        {
            void prepare (double sr, double cutoffHz) noexcept
            {
                const double safeSr = (std::isfinite (sr) && sr > 0.0) ? sr : 48000.0;
                r = static_cast<float> (std::clamp (1.0 - (kTwoPi * cutoffHz / std::max (8000.0, safeSr)), 0.90, 0.9998));
                reset();
            }

            void reset() noexcept
            {
                x1 = 0.0f;
                y1 = 0.0f;
            }

            [[nodiscard]] float run (float x) noexcept
            {
                const float in = sanitize (x);
                const float y  = in - x1 + r * y1;
                x1 = in;
                y1 = sanitize (y);
                return y1;
            }

            float r  = 0.9984f;
            float x1 = 0.0f;
            float y1 = 0.0f;
        };

        /** C1-smooth raised-cosine 10 ms enable ramp, primed to restored state on first sample. */
        struct PowerRamp
        {
            void prepare (double sr, float timeMs = 10.0f) noexcept
            {
                const double safeSr  = (std::isfinite (sr) && sr > 0.0) ? sr : 48000.0;
                const double samples = std::max (1.0, static_cast<double> (timeMs) * 0.001 * safeSr);
                step = static_cast<float> (1.0 / samples);
                reset();
            }

            void reset() noexcept
            {
                primed = false;
                phase  = 0.0f;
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

            float step   = 1.0f / 480.0f;
            float phase  = 0.0f;
            bool  primed = false;
        };

        class MrLovendorEffect final : public Effect
        {
        public:
            MrLovendorEffect() : Effect (EffectType::mrLovendor) {}

            [[nodiscard]] int latencySamples() const noexcept override { return 0; }

            void prepare (double sr, int) override
            {
                sampleRate = (std::isfinite (sr) && sr > 0.0) ? std::clamp (sr, 8000.0, 384000.0) : 48000.0;

                // 10 ms enable and Mix fades; 20 ms gain, level, frequency and boost ramps
                diPowerRamp.prepare (sampleRate, 10.0f);
                ndPowerRamp.prepare (sampleRate, 10.0f);
                diMixGlide.prepare (sampleRate, 10.0f);

                diLevelGlide.prepare (sampleRate, 20.0f);
                ndLogFreqGlide.prepare (sampleRate, 20.0f);
                ndBoostGlide.prepare (sampleRate, 20.0f);
                ndOutputGlide.prepare (sampleRate, 20.0f);
                masterGlide.prepare (sampleRate, 20.0f);

                for (size_t c = 0; c < 2; ++c)
                {
                    diDcBlock[c].prepare (sampleRate, 12.0);
                    ndDcBlock[c].prepare (sampleRate, 20.0);
                }

                // ~300 ms VU ballistics (matches MrMachinist: 65 ms tau -> 99% in ~300 ms)
                vuCoef    = 1.0f - std::exp (-1.0f / std::max (1.0f, 0.065f * static_cast<float> (sampleRate)));
                // Stereo peak decay ~15 dB/sec so UI 30 Hz polls never miss transients while steady tones hold accurately
                peakDecay = std::pow (10.0f, -15.0f / (20.0f * static_cast<float> (sampleRate)));

                reset();
            }

            void reset() noexcept override
            {
                diPowerRamp.reset();
                ndPowerRamp.reset();
                diMixGlide.reset();
                diLevelGlide.reset();
                ndLogFreqGlide.reset();
                ndBoostGlide.reset();
                ndOutputGlide.reset();
                masterGlide.reset();

                flushDiBranch();
                flushNdBranch();

                diIdle = true;
                ndIdle = true;

                cachedDiLevel   = -1.0f;
                cachedNdLogFreq = -1.0f;
                cachedNdBoost   = -1.0f;
                cachedDiCurve   = 0.0;
                cachedDiComp    = 1.0f;

                vuEnv     = { 0.0f, 0.0f };
                peakEnv   = { 0.0f, 0.0f };

                telVuDb.store (-40.0f, std::memory_order_relaxed);
                telPeakLeftDb.store (-120.0f, std::memory_order_relaxed);
                telPeakRightDb.store (-120.0f, std::memory_order_relaxed);
                telClipped.store (false, std::memory_order_relaxed);
                telHasSignal.store (false, std::memory_order_relaxed);
                reduction.store (0.0f, std::memory_order_relaxed);
            }

            void process (float* left, float* right, int numSamples,
                          const float*, const float*, double) noexcept override
            {
                if (left == nullptr || numSamples <= 0)
                    return;

                const bool stereoWrite = (right != nullptr && right != left);
                const bool hasRightIn  = (right != nullptr);

                const bool  diOn           = param (diPowerIndex) >= 0.5f;
                const float targetDiLevel  = std::clamp (param (diLevelIndex), 0.0f, 100.0f) * 0.01f;
                const float targetDiMix    = std::clamp (param (diMixIndex), 0.0f, 100.0f) * 0.01f;
                const bool  ndOn           = param (ndPowerIndex) >= 0.5f;
                const float targetNdFreq   = std::clamp (param (ndFrequencyIndex), 60.0f, 180.0f);
                const float targetNdLogF   = std::log (targetNdFreq);
                const float targetNdBoost  = std::clamp (param (ndBoostIndex), 0.0f, 10.0f);
                const float targetNdOut    = dbToGain (std::clamp (param (ndOutputIndex), -10.0f, 10.0f));
                const float targetMaster   = dbToGain (std::clamp (param (masterVolumeIndex), -24.0f, 12.0f));
                const bool  useAdaa        = adaaEnabled.load (std::memory_order_relaxed);

                float blockPeakL = 0.0f;
                float blockPeakR = 0.0f;
                bool  blockClip  = false;

                int offset = 0;
                while (offset < numSamples)
                {
                    const int chunk = std::min (kMaxChunkSamples, numSamples - offset);
                    for (int k = 0; k < chunk; ++k)
                    {
                        const int i = offset + k;
                        // Capture unmodified dry inputs before any in-place overwrite
                        const float xL = sanitize (left[i]);
                        const float xR = hasRightIn ? sanitize (right[i]) : xL;

                        const float p          = diPowerRamp.next (diOn);
                        const float q          = ndPowerRamp.next (ndOn);
                        const float m          = diMixGlide.next (targetDiMix);
                        const float diLvl      = diLevelGlide.next (targetDiLevel);
                        const float ndLogF     = ndLogFreqGlide.next (targetNdLogF);
                        const float ndBoostDb  = ndBoostGlide.next (targetNdBoost);
                        const float g          = ndOutputGlide.next (targetNdOut);
                        const float G          = masterGlide.next (targetMaster);

                        // ---------------- DI branch (independent, fed from unmodified x) ----------------
                        float dL = xL;
                        float dR = xR;
                        if (p <= 0.0f && ! diOn)
                        {
                            if (! diIdle)
                            {
                                flushDiBranch();
                                diIdle = true;
                            }
                        }
                        else
                        {
                            if (diIdle)
                            {
                                flushDiBranch();
                                diIdle = false;
                            }

                            if (std::fabs (diLvl - cachedDiLevel) > 1.0e-6f)
                            {
                                cachedDiCurve = diLevelCurve (static_cast<double> (diLvl));
                                cachedDiDrive = 1.3 + 2.7 * cachedDiCurve;
                                cachedDiAsym  = 0.16 * cachedDiCurve;
                                cachedDiScale = cachedDiCurve / cachedDiDrive;
                                cachedDiComp  = cachedDiCurve <= 1.0e-6 ? 1.0f : dbToGain (kDiCompMaxDb * static_cast<float> (cachedDiCurve));
                                updateDiFilters (cachedDiCurve);
                                cachedDiLevel = diLvl;
                            }

                            if (cachedDiCurve > 1.0e-6)
                            {
                                // Nonlinear ADAA color stage first (unboosted HF reduces foldback), then level-scaled contour EQ
                                const double deltaL = useAdaa
                                    ? evalDeltaAdaa1Coeffs (static_cast<double> (xL), cachedDiDrive, 1.0, cachedDiAsym, cachedDiScale, diAdaa[0])
                                    : evalDeltaNaiveCoeffs (static_cast<double> (xL), cachedDiDrive, 1.0, cachedDiAsym, cachedDiScale);
                                float sL = xL + diDcBlock[0].run (static_cast<float> (deltaL));
                                sL       = runClean (diLowShelf[0], sL);
                                sL       = runClean (diMidBell[0], sL);
                                sL       = runClean (diHighShelf[0], sL);
                                dL = sL * cachedDiComp;

                                if (stereoWrite)
                                {
                                    const double deltaR = useAdaa
                                        ? evalDeltaAdaa1Coeffs (static_cast<double> (xR), cachedDiDrive, 1.0, cachedDiAsym, cachedDiScale, diAdaa[1])
                                        : evalDeltaNaiveCoeffs (static_cast<double> (xR), cachedDiDrive, 1.0, cachedDiAsym, cachedDiScale);
                                    float sR = xR + diDcBlock[1].run (static_cast<float> (deltaR));
                                    sR       = runClean (diLowShelf[1], sR);
                                    sR       = runClean (diMidBell[1], sR);
                                    sR       = runClean (diHighShelf[1], sR);
                                    dR = sR * cachedDiComp;
                                }
                                else
                                {
                                    dR = dL;
                                }
                            }
                        }

                        // ---------------- ND branch (independent, fed from unmodified x) ----------------
                        float nL = xL;
                        float nR = xR;
                        if (q <= 0.0f && ! ndOn)
                        {
                            if (! ndIdle)
                            {
                                flushNdBranch();
                                ndIdle = true;
                            }
                        }
                        else
                        {
                            if (ndIdle)
                            {
                                flushNdBranch();
                                ndIdle = false;
                            }

                            if (std::fabs (ndLogF - cachedNdLogFreq) > 1.0e-6f || std::fabs (ndBoostDb - cachedNdBoost) > 1.0e-5f)
                            {
                                const float ndFreq = std::clamp (std::exp (ndLogF), 60.0f, 180.0f);
                                updateNdFilters (ndFreq, ndBoostDb);
                                cachedNdLogFreq = ndLogF;
                                cachedNdBoost   = ndBoostDb;
                                const double bNorm = static_cast<double> (ndBoostDb) * 0.1;
                                cachedNdDrive    = 2.0 + 4.0 * bNorm;
                                cachedNdInvDrive = 1.0 / cachedNdDrive;
                                cachedNdW2       = 0.18 + 0.52 * bNorm;
                                cachedNdW3       = 0.35 + 0.85 * bNorm;
                            }

                            // Left channel: broad bell + parallel focused band harmonics
                            const float bellL = runClean (ndBell[0], xL);
                            const float bandL = runClean (ndExtract[0], xL);
                            const double rawHarmL = useAdaa
                                ? evalDeltaAdaa1Coeffs (static_cast<double> (bandL), cachedNdDrive, cachedNdW3, cachedNdW2, cachedNdInvDrive, ndAdaa[0])
                                : evalDeltaNaiveCoeffs (static_cast<double> (bandL), cachedNdDrive, cachedNdW3, cachedNdW2, cachedNdInvDrive);
                            const float harmL = runClean (ndHarmLpf[0], ndDcBlock[0].run (static_cast<float> (rawHarmL)));
                            nL = bellL + harmL;

                            if (stereoWrite)
                            {
                                const float bellR = runClean (ndBell[1], xR);
                                const float bandR = runClean (ndExtract[1], xR);
                                const double rawHarmR = useAdaa
                                    ? evalDeltaAdaa1Coeffs (static_cast<double> (bandR), cachedNdDrive, cachedNdW3, cachedNdW2, cachedNdInvDrive, ndAdaa[1])
                                    : evalDeltaNaiveCoeffs (static_cast<double> (bandR), cachedNdDrive, cachedNdW3, cachedNdW2, cachedNdInvDrive);
                                const float harmR = runClean (ndHarmLpf[1], ndDcBlock[1].run (static_cast<float> (rawHarmR)));
                                nR = bellR + harmR;
                            }
                            else
                            {
                                nR = nL;
                            }
                        }

                        // -------- Unity-preserving parallel delta recombination + Master Volume --------
                        // Active output = G * [x + p * m * (D - x) + q * (g * N - x)]
                        const float outL = sanitize (G * (xL + p * m * (dL - xL) + q * (g * nL - xL)));
                        const float outR = stereoWrite
                            ? sanitize (G * (xR + p * m * (dR - xR) + q * (g * nR - xR)))
                            : outL;

                        left[i] = outL;
                        if (stereoWrite)
                            right[i] = outR;

                        // ---------------- Post-master metering & clip detection ----------------
                        const float absL = std::fabs (outL);
                        const float absR = std::fabs (outR);

                        vuEnv[0] = sanitize (vuEnv[0] + vuCoef * (absL - vuEnv[0]));
                        vuEnv[1] = sanitize (vuEnv[1] + vuCoef * (absR - vuEnv[1]));

                        peakEnv[0] = std::max (absL, sanitize (peakEnv[0] * peakDecay));
                        peakEnv[1] = std::max (absR, sanitize (peakEnv[1] * peakDecay));

                        if (absL > blockPeakL) blockPeakL = absL;
                        if (absR > blockPeakR) blockPeakR = absR;
                        if (absL >= clipThreshold || absR >= clipThreshold)
                            blockClip = true;
                    }
                    offset += chunk;
                }

                // Publish lock-free telemetry snapshot
                const float loudestVuEnv = std::max (vuEnv[0], vuEnv[1]);
                const float vuDb = std::clamp (20.0f * std::log10 (std::max (loudestVuEnv, 1.0e-6f) / kVuReferenceAverage), -40.0f, 12.0f);
                const float pkLDb = gainToDb (std::max (blockPeakL, peakEnv[0]));
                const float pkRDb = gainToDb (std::max (blockPeakR, peakEnv[1]));

                telVuDb.store (vuDb, std::memory_order_relaxed);
                telPeakLeftDb.store (pkLDb, std::memory_order_relaxed);
                telPeakRightDb.store (pkRDb, std::memory_order_relaxed);
                telHasSignal.store (std::max (pkLDb, pkRDb) > -90.0f, std::memory_order_relaxed);
                if (blockClip)
                    telClipped.store (true, std::memory_order_relaxed);
            }

            [[nodiscard]] Telemetry telemetry() const noexcept
            {
                Telemetry t;
                t.vuDb        = telVuDb.load (std::memory_order_relaxed);
                t.peakLeftDb  = telPeakLeftDb.load (std::memory_order_relaxed);
                t.peakRightDb = telPeakRightDb.load (std::memory_order_relaxed);
                t.clipped     = telClipped.load (std::memory_order_relaxed);
                t.hasSignal   = telHasSignal.load (std::memory_order_relaxed);
                return t;
            }

            void clearClip() noexcept
            {
                telClipped.store (false, std::memory_order_relaxed);
            }

            void setAdaaEnabled (bool enabled) noexcept
            {
                adaaEnabled.store (enabled, std::memory_order_relaxed);
            }

            [[nodiscard]] bool isAdaaEnabled() const noexcept
            {
                return adaaEnabled.load (std::memory_order_relaxed);
            }

        private:
            void flushDiBranch() noexcept
            {
                for (size_t c = 0; c < 2; ++c)
                {
                    diLowShelf[c].clear();
                    diMidBell[c].clear();
                    diHighShelf[c].clear();
                    diAdaa[c].reset();
                    diDcBlock[c].reset();
                }
            }

            void flushNdBranch() noexcept
            {
                for (size_t c = 0; c < 2; ++c)
                {
                    ndBell[c].clear();
                    ndExtract[c].clear();
                    ndHarmLpf[c].clear();
                    ndAdaa[c].reset();
                    ndDcBlock[c].reset();
                }
            }

            void updateDiFilters (double tCurve) noexcept
            {
                const double t = std::clamp (tCurve, 0.0, 1.0);
                const double nyqSafe = sampleRate * 0.45;
                if (t <= 1.0e-6)
                {
                    for (size_t c = 0; c < 2; ++c)
                    {
                        diLowShelf[c].identity();
                        diMidBell[c].identity();
                        diHighShelf[c].identity();
                    }
                    return;
                }
                const double loDb  = kDiLowShelfMaxDb * t;
                const double midDb = kDiMidBellMaxDb * t;
                const double hiDb  = kDiHighShelfMaxDb * t;
                for (size_t c = 0; c < 2; ++c)
                {
                    diLowShelf[c].lowShelf (sampleRate, std::min (kDiLowShelfHz, nyqSafe), loDb);
                    diMidBell[c].peak (sampleRate, std::min (kDiMidBellHz, nyqSafe), kDiMidBellQ, midDb);
                    diHighShelf[c].highShelf (sampleRate, std::min (kDiHighShelfHz, nyqSafe), hiDb);
                }
            }

            void updateNdFilters (float freqHz, float boostDb) noexcept
            {
                const double nyqSafe = sampleRate * 0.45;
                const double f       = std::clamp (static_cast<double> (freqHz), 60.0, std::min (180.0, nyqSafe));
                const double totalDb = kNdBaseBumpDb + std::clamp (static_cast<double> (boostDb), 0.0, 10.0);
                const double lpfHz   = std::clamp (f * kNdHarmLpfRatio, 200.0, sampleRate * 0.38);

                for (size_t c = 0; c < 2; ++c)
                {
                    ndBell[c].peak (sampleRate, f, kNdBellQ, totalDb);
                    ndExtract[c].bandPass (sampleRate, f, kNdExtractQ);
                    ndHarmLpf[c].lowPass (sampleRate, lpfHz, kButterworthQ);
                }
            }

            double sampleRate = 48000.0;

            PowerRamp     diPowerRamp;
            PowerRamp     ndPowerRamp;
            detail::Glide diMixGlide;
            detail::Glide diLevelGlide;
            detail::Glide ndLogFreqGlide;
            detail::Glide ndBoostGlide;
            detail::Glide ndOutputGlide;
            detail::Glide masterGlide;

            std::array<detail::Biquad, 2> diLowShelf {};
            std::array<detail::Biquad, 2> diMidBell {};
            std::array<detail::Biquad, 2> diHighShelf {};
            std::array<Adaa1DeltaState, 2> diAdaa {};
            std::array<DcBlocker, 2>       diDcBlock {};

            std::array<detail::Biquad, 2> ndBell {};
            std::array<detail::Biquad, 2> ndExtract {};
            std::array<detail::Biquad, 2> ndHarmLpf {};
            std::array<Adaa1DeltaState, 2> ndAdaa {};
            std::array<DcBlocker, 2>       ndDcBlock {};

            bool   diIdle          = true;
            bool   ndIdle          = true;
            float  cachedDiLevel   = -1.0f;
            float  cachedNdLogFreq = -1.0f;
            float  cachedNdBoost   = -1.0f;
            double cachedDiCurve   = 0.0;
            double cachedDiDrive   = 1.3;
            double cachedDiAsym    = 0.0;
            double cachedDiScale   = 0.0;
            float  cachedDiComp    = 1.0f;
            double cachedNdDrive   = 2.0;
            double cachedNdInvDrive = 0.5;
            double cachedNdW2      = 0.18;
            double cachedNdW3      = 0.35;

            std::array<float, 2> vuEnv   { 0.0f, 0.0f };
            std::array<float, 2> peakEnv { 0.0f, 0.0f };
            float vuCoef    = 0.0003f;
            float peakDecay = 0.9999f;

            std::atomic<float> telVuDb        { -40.0f };
            std::atomic<float> telPeakLeftDb  { -120.0f };
            std::atomic<float> telPeakRightDb { -120.0f };
            std::atomic<bool>  telClipped     { false };
            std::atomic<bool>  telHasSignal   { false };
            std::atomic<bool>  adaaEnabled    { true };
        };
    }

    double diShaperNaive (double x, double levelNorm) noexcept
    {
        if (! std::isfinite (x))
            return 0.0;
        return sanitizeDouble (x + diDeltaNaive (x, levelNorm));
    }

    double diShaperAdaa1 (double x, double levelNorm, Adaa1DeltaState& state) noexcept
    {
        if (! std::isfinite (x))
        {
            state.reset();
            return 0.0;
        }
        return sanitizeDouble (x + diDeltaAdaa1 (x, levelNorm, state));
    }

    double ndHarmonicNaive (double x, double boostNorm) noexcept
    {
        if (! std::isfinite (x))
            return 0.0;
        const double bNorm    = std::isfinite (boostNorm) ? std::clamp (boostNorm, 0.0, 1.0) : 0.0;
        const double drive    = 2.0 + 4.0 * bNorm;
        const double w2       = 0.18 + 0.52 * bNorm;
        const double w3       = 0.35 + 0.85 * bNorm;
        const double clampedU = std::clamp (drive * x, -kAdaaClamp, kAdaaClamp);
        const double th       = std::tanh (clampedU);
        const double yOdd     = th - clampedU;
        const double yEven    = th * th;
        return sanitizeDouble ((1.0 / drive) * (w3 * yOdd + w2 * yEven));
    }

    double ndHarmonicAdaa1 (double x, double boostNorm, Adaa1DeltaState& state) noexcept
    {
        if (! std::isfinite (x))
        {
            state.reset();
            return 0.0;
        }
        const double bNorm = std::isfinite (boostNorm) ? std::clamp (boostNorm, 0.0, 1.0) : 0.0;
        const double drive = 2.0 + 4.0 * bNorm;
        const double w2    = 0.18 + 0.52 * bNorm;
        const double w3    = 0.35 + 0.85 * bNorm;
        double yOdd = 0.0, yEven = 0.0;
        evalAdaa1OddEven (drive * x, state, yOdd, yEven);
        return sanitizeDouble ((1.0 / drive) * (w3 * yOdd + w2 * yEven));
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "diPower",      "DI Power",      "",   0.0f,   1.0f,   0.0f, false, true,  nullptr },
            ParamSpec { "diLevel",      "DI Level",      "%",  0.0f, 100.0f,   0.0f, false, false, nullptr },
            ParamSpec { "diMix",        "DI Mix",        "%",  0.0f, 100.0f,  50.0f, false, false, nullptr },
            ParamSpec { "ndPower",      "ND Power",      "",   0.0f,   1.0f,   1.0f, false, true,  nullptr },
            ParamSpec { "ndFrequency",  "ND Frequency",  "Hz", 60.0f, 180.0f, 100.0f, true, false, nullptr },
            ParamSpec { "ndBoost",      "ND Boost",      "dB", 0.0f,  10.0f,   0.0f, false, false, nullptr },
            ParamSpec { "ndOutput",     "ND Output",     "dB", -10.0f, 10.0f,  0.0f, false, false, nullptr },
            ParamSpec { "masterVolume", "Master Volume", "dB", -24.0f, 12.0f,  0.0f, false, false, nullptr }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrLovendorEffect>();
    }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrLovendor)
            return {};
        return static_cast<const MrLovendorEffect&> (fx).telemetry();
    }

    void resetClip (Effect& fx) noexcept
    {
        if (fx.type() == EffectType::mrLovendor)
            static_cast<MrLovendorEffect&> (fx).clearClip();
    }

    void setAdaaEnabledForTesting (Effect& fx, bool enabled) noexcept
    {
        if (fx.type() == EffectType::mrLovendor)
            static_cast<MrLovendorEffect&> (fx).setAdaaEnabled (enabled);
    }

    bool isAdaaEnabledForTesting (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrLovendor)
            return true;
        return static_cast<const MrLovendorEffect&> (fx).isAdaaEnabled();
    }
}
