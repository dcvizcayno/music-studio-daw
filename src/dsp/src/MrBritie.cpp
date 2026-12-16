#include <ms/dsp/MrBritie.h>

#include "Biquad.h"
#include "Glide.h"
#include "Oversampler4.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

namespace ms::dsp::mrBritie
{
    namespace
    {
        constexpr double kTwoPi              = 2.0 * std::numbers::pi;
        constexpr double kButterworthQ       = 0.7071067811865476;
        constexpr double kMidBellQ           = 0.8;
        constexpr double kHighShelfHz        = 10000.0;
        constexpr double kScLowHz            = 120.0;
        constexpr double kScMidHz            = 1600.0;
        constexpr double kScHighHz           = 6000.0;
        constexpr float  kMinGrDb            = -60.0f;
        constexpr float  kSafetyClamp        = 16.0f;  // +24 dBFS emergency output guard
        constexpr float  kDenormalThreshold  = 1.0e-20f;
        constexpr double kDenormalThresholdD = 1.0e-20;

        constexpr float  kCompAttackMs       = 8.0f;
        constexpr float  kCompKneeDb         = 4.0f;
        constexpr float  kLimAttackMs        = 2.0f;
        constexpr float  kLimKneeDb          = 1.0f;
        constexpr float  kLimSlope           = 1.0f - (1.0f / 20.0f); // 20:1 limiting slope

        // Preamp & Channel Line/Mic shaping constants
        constexpr float  kLineKnee           = 0.85f;  // Unity-linear below -1.4 dBFS for transparent Line path
        constexpr float  kLineRoom           = 3.15f;  // Smooth soft ceiling at ~4.0f (+12 dBFS)
        constexpr float  kMicCeiling         = 1.60f;  // Warm harmonic saturation headroom in Mic mode
        constexpr float  kMicInvCeiling      = 1.0f / kMicCeiling;
        constexpr float  kMicAsymAmt         = 0.14f;  // Asymmetric 2nd harmonic warmth at nominal level

        constexpr std::array<float, 13> kPreGainStepsDb {
            -20.0f, -15.0f, -10.0f, -5.0f, 0.0f, 5.0f, 10.0f, 15.0f, 20.0f, 25.0f, 30.0f, 35.0f, 40.0f
        };
        constexpr std::array<double, 5> kPreHpfHz  { 0.0, 45.0, 70.0, 160.0, 360.0 };
        constexpr std::array<double, 5> kPreLpfHz  { 0.0, 8000.0, 6000.0, 4000.0, 2000.0 };
        constexpr std::array<double, 5> kChHpfHz   { 0.0, 50.0, 80.0, 160.0, 300.0 };
        constexpr std::array<double, 5> kChLowHz   { 0.0, 35.0, 60.0, 110.0, 220.0 };
        constexpr std::array<double, 7> kChMidHz   { 0.0, 360.0, 700.0, 1600.0, 3200.0, 4800.0, 7200.0 };
        constexpr std::array<float,  5> kCompRatios { 1.5f, 2.0f, 3.0f, 4.0f, 6.0f };
        constexpr std::array<float,  4> kLimManualRelSec  { 0.050f, 0.100f, 0.200f, 0.800f };
        constexpr std::array<float,  4> kCompManualRelSec { 0.100f, 0.400f, 0.800f, 1.500f };

        [[nodiscard]] inline float safeParam (float raw, float lo, float hi, float fallback) noexcept
        {
            return std::isfinite (raw) ? std::clamp (raw, lo, hi) : fallback;
        }

        [[nodiscard]] inline int safeChoice (float raw, int maxIdx, int fallback) noexcept
        {
            const float v = std::isfinite (raw)
                ? std::clamp (raw, 0.0f, static_cast<float> (maxIdx))
                : static_cast<float> (fallback);
            return std::clamp (static_cast<int> (std::lround (v)), 0, maxIdx);
        }

        [[nodiscard]] inline float sanitizeInput (float x) noexcept
        {
            if (! std::isfinite (x) || std::fabs (x) < kDenormalThreshold)
                return 0.0f;
            return std::clamp (x, -kSafetyClamp, kSafetyClamp);
        }

        [[nodiscard]] inline float sanitizeOutput (float x) noexcept
        {
            if (! std::isfinite (x) || std::fabs (x) < kDenormalThreshold)
                return 0.0f;
            return std::clamp (x, -kSafetyClamp, kSafetyClamp);
        }

        [[nodiscard]] inline float flushDenormal (float x) noexcept
        {
            return (std::fabs (x) >= kDenormalThreshold) ? x : 0.0f;
        }

        /** Branchless [7/6] Pade tanh approximation (< 1.5e-5 max error on [-5, 5], exact 0 and slope 1 at 0). */
        [[nodiscard]] inline float fastTanh (float x) noexcept
        {
            const float xc  = std::clamp (x, -5.0f, 5.0f);
            const float x2  = xc * xc;
            const float num = xc * (135135.0f + x2 * (17325.0f + x2 * (378.0f + x2)));
            const float den = 135135.0f + x2 * (62370.0f + x2 * (3150.0f + x2 * 28.0f));
            return num / den;
        }

        /** Fast IEEE-754 log10-based dB conversion (< 0.001 dB error, exact 0 dB at 1.0). */
        [[nodiscard]] inline float fastGainToDb (float g) noexcept
        {
            if (g <= 1.0e-7f)
                return -140.0f;
            const uint32_t bits = std::bit_cast<uint32_t> (g);
            const int exp = static_cast<int> ((bits >> 23) & 0xFFu) - 127;
            const float m = std::bit_cast<float> ((bits & 0x007FFFFFu) | 0x3F800000u);
            const float u = (m - 1.0f) / (m + 1.0f);
            const float u2 = u * u;
            const float lnM = 2.0f * u * (1.0f + u2 * (0.33333333f + u2 * (0.2f + u2 * 0.14285714f)));
            return static_cast<float> (exp) * 6.020599913f + lnM * 8.685889638f;
        }

        /** Fast branchless IEEE-754 10^(db/20) conversion (< 0.002 dB error, exact 1.0 at 0 dB, zero libm calls). */
        [[nodiscard]] inline float fastDbToGain (float db) noexcept
        {
            if (std::fabs (db) <= 1.0e-6f)
                return 1.0f;
            const float p = std::clamp (db * 0.16609640474436815f, -120.0f, 40.0f);
            const int ip = static_cast<int> (p + 128.0f) - 128; // exact floor for p >= -120
            const float f = p - static_cast<float> (ip);
            const float t = f * 0.69314718056f;
            const float poly = 1.0f + t * (1.0f + t * (0.5f + t * (0.16666667f + t * (0.04166667f + t * 0.00833333f))));
            const float pow2i = std::bit_cast<float> (static_cast<uint32_t> ((ip + 127) << 23));
            return pow2i * poly;
        }

        [[nodiscard]] inline float timeCoefSec (double tauSec, double sr) noexcept
        {
            const double samples = std::max (1.0, tauSec * std::max (8000.0, sr));
            return static_cast<float> (1.0 - std::exp (-1.0 / samples));
        }

        inline void updateGlideRate (detail::Glide& g, double sr, float timeMs) noexcept
        {
            const float samples = std::max (1.0f, timeMs * 0.001f * static_cast<float> (std::max (8000.0, sr)));
            g.coef = 1.0f - std::exp (-1.0f / samples);
        }

        /** Stereo transposed DF-II RBJ biquad in double precision with zero per-sample branches.
            Coefficients come directly from detail::Biquad; state finiteness & denormals are
            verified and flushed once per block (inputs are sanitized at process() entry). */
        struct StereoBiquad
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
            double z1L = 0.0, z2L = 0.0;
            double z1R = 0.0, z2R = 0.0;

            void copyCoefs (const detail::Biquad& src) noexcept
            {
                b0 = src.b0; b1 = src.b1; b2 = src.b2; a1 = src.a1; a2 = src.a2;
            }

            void highPass (double sr, double f, double q) noexcept
            {
                detail::Biquad b; b.highPass (sr, f, q); copyCoefs (b);
            }
            void lowPass (double sr, double f, double q) noexcept
            {
                detail::Biquad b; b.lowPass (sr, f, q); copyCoefs (b);
            }
            void lowShelf (double sr, double f, double db) noexcept
            {
                detail::Biquad b; b.lowShelf (sr, f, db); copyCoefs (b);
            }
            void highShelf (double sr, double f, double db) noexcept
            {
                detail::Biquad b; b.highShelf (sr, f, db); copyCoefs (b);
            }
            void peak (double sr, double f, double q, double db) noexcept
            {
                detail::Biquad b; b.peak (sr, f, q, db); copyCoefs (b);
            }

            void clear() noexcept
            {
                z1L = z2L = z1R = z2R = 0.0;
            }

            void flush() noexcept
            {
                if (! std::isfinite (z1L) || std::abs (z1L) < kDenormalThresholdD) z1L = 0.0;
                if (! std::isfinite (z2L) || std::abs (z2L) < kDenormalThresholdD) z2L = 0.0;
                if (! std::isfinite (z1R) || std::abs (z1R) < kDenormalThresholdD) z1R = 0.0;
                if (! std::isfinite (z2R) || std::abs (z2R) < kDenormalThresholdD) z2R = 0.0;
            }

            inline void run (float& l, float& r) noexcept
            {
                const double xL = static_cast<double> (l);
                const double yL = b0 * xL + z1L;
                z1L = b1 * xL - a1 * yL + z2L;
                z2L = b2 * xL - a2 * yL;
                l = static_cast<float> (yL);

                const double xR = static_cast<double> (r);
                const double yR = b0 * xR + z1R;
                z1R = b1 * xR - a1 * yR + z2R;
                z2R = b2 * xR - a2 * yR;
                r = static_cast<float> (yR);
            }
        };

        /** Stereo 4x linear-phase oversampler using the exact 65-tap Blackman-sinc kernel from
            detail::Oversampler4::kernel(). De-interleaves polyphase upsample taps and folds the
            symmetric 65-tap downsample FIR (33 MACs instead of 65), processing L and R in lockstep
            with zero modulo divisions for exact 16-sample latency at < 40% CPU of two scalar units. */
        struct FastOversampler4Stereo
        {
            static constexpr int factor    = detail::Oversampler4::factor;    // 4
            static constexpr int taps      = detail::Oversampler4::taps;      // 65
            static constexpr int halfTaps  = (taps - 1) / 2;                  // 32
            static constexpr int phaseTaps = detail::Oversampler4::phaseTaps; // 17
            static constexpr int latency   = detail::Oversampler4::latency;   // 16

            // Precomputed per-instance read-only kernel views populated in prepare() (SC-06, SC-11)
            std::array<float, 9>  p0Half {};   // p=0 symmetric folded taps * 4 (8 pairs + center)
            std::array<float, 16> p1Taps {};   // p=1 contiguous taps * 4 (p=3 is exact reverse!)
            std::array<float, 8>  p2Half {};   // p=2 symmetric folded taps * 4 (8 pairs)
            std::array<float, 33> downHalf {}; // downsample symmetric taps (32 pairs + center)

            std::array<float, phaseTaps * 2> upL {};
            std::array<float, phaseTaps * 2> upR {};
            int upPos = 0;

            std::array<float, taps * 2> downL {};
            std::array<float, taps * 2> downR {};
            int downPos = 0;

            void initKernel() noexcept
            {
                const auto& h = detail::Oversampler4::kernel();
                const float fScale = static_cast<float> (factor);
                for (int i = 0; i < 8; ++i)
                    p0Half[static_cast<size_t> (i)] = h[static_cast<size_t> (4 * i)] * fScale;
                p0Half[8] = h[32] * fScale;

                for (int i = 0; i < 16; ++i)
                    p1Taps[static_cast<size_t> (i)] = h[static_cast<size_t> (4 * i + 1)] * fScale;

                for (int i = 0; i < 8; ++i)
                    p2Half[static_cast<size_t> (i)] = h[static_cast<size_t> (4 * i + 2)] * fScale;

                for (int i = 0; i <= halfTaps; ++i)
                    downHalf[static_cast<size_t> (i)] = h[static_cast<size_t> (i)];
            }

            void clear() noexcept
            {
                upL.fill (0.0f);
                upR.fill (0.0f);
                upPos = 0;
                downL.fill (0.0f);
                downR.fill (0.0f);
                downPos = 0;
            }

            inline void upsample (float xL, float xR, float* outL, float* outR) noexcept
            {
                if (--upPos < 0)
                    upPos = phaseTaps - 1;
                upL[static_cast<size_t> (upPos)] = upL[static_cast<size_t> (upPos + phaseTaps)] = xL;
                upR[static_cast<size_t> (upPos)] = upR[static_cast<size_t> (upPos + phaseTaps)] = xR;

                const float* rL = upL.data() + upPos;
                const float* rR = upR.data() + upPos;

                // Phase 0 (17 symmetric taps -> 9 MACs)
                float a0L = p0Half[8] * rL[8];
                float a0R = p0Half[8] * rR[8];
                for (int i = 0; i < 8; ++i)
                {
                    const float c = p0Half[static_cast<size_t> (i)];
                    a0L += c * (rL[i] + rL[16 - i]);
                    a0R += c * (rR[i] + rR[16 - i]);
                }
                outL[0] = a0L;
                outR[0] = a0R;

                // Phase 2 (16 symmetric taps -> 8 MACs)
                float a2L = 0.0f;
                float a2R = 0.0f;
                for (int i = 0; i < 8; ++i)
                {
                    const float c = p2Half[static_cast<size_t> (i)];
                    a2L += c * (rL[i] + rL[15 - i]);
                    a2R += c * (rR[i] + rR[15 - i]);
                }
                outL[2] = a2L;
                outR[2] = a2R;

                // Phase 1 and Phase 3 (mirror symmetric: h[4*i+3] == h[4*(15-i)+1])
                float a1L = 0.0f, a1R = 0.0f;
                float a3L = 0.0f, a3R = 0.0f;
                for (int i = 0; i < 16; ++i)
                {
                    const float c = p1Taps[static_cast<size_t> (i)];
                    a1L += c * rL[i];
                    a1R += c * rR[i];
                    a3L += c * rL[15 - i];
                    a3R += c * rR[15 - i];
                }
                outL[1] = a1L;
                outR[1] = a1R;
                outL[3] = a3L;
                outR[3] = a3R;
            }

            inline void downsample (const float* inL, const float* inR, float& outL, float& outR) noexcept
            {
                // p = 0: push in[0] and compute folded 65-tap symmetric FIR (33 MACs per channel)
                if (--downPos < 0)
                    downPos = taps - 1;
                downL[static_cast<size_t> (downPos)] = downL[static_cast<size_t> (downPos + taps)] = inL[0];
                downR[static_cast<size_t> (downPos)] = downR[static_cast<size_t> (downPos + taps)] = inR[0];

                const float* rL = downL.data() + downPos;
                const float* rR = downR.data() + downPos;

                float accL = downHalf[halfTaps] * rL[halfTaps];
                float accR = downHalf[halfTaps] * rR[halfTaps];
                for (int j = 0; j < halfTaps; ++j)
                {
                    const float c = downHalf[static_cast<size_t> (j)];
                    accL += c * (rL[j] + rL[taps - 1 - j]);
                    accR += c * (rR[j] + rR[taps - 1 - j]);
                }
                outL = accL;
                outR = accR;

                // p = 1, 2, 3: push remaining 3 samples into ring buffer
                for (int p = 1; p < factor; ++p)
                {
                    if (--downPos < 0)
                        downPos = taps - 1;
                    downL[static_cast<size_t> (downPos)] = downL[static_cast<size_t> (downPos + taps)] = inL[p];
                    downR[static_cast<size_t> (downPos)] = downR[static_cast<size_t> (downPos + taps)] = inR[p];
                }
            }
        };

        /** Fixed-length unity delay line with zero heap allocation and exact N-sample delay. */
        template <int N>
        struct FixedDelay
        {
            std::array<float, static_cast<size_t> (N)> buf {};
            int pos = 0;

            void clear() noexcept
            {
                buf.fill (0.0f);
                pos = 0;
            }

            [[nodiscard]] inline float process (float x) noexcept
            {
                const float y = buf[static_cast<size_t> (pos)];
                buf[static_cast<size_t> (pos)] = x;
                if (++pos >= N)
                    pos = 0;
                return y;
            }
        };

        /** Linear bounded-slope ramp for click-free binary crossfades. */
        struct LinearRamp
        {
            float value  = 0.0f;
            float step   = 1.0f;
            bool  primed = false;

            void prepare (double sr, float timeMs = 10.0f) noexcept
            {
                setRate (sr, timeMs);
                primed = false;
            }

            void setRate (double sr, float timeMs = 10.0f) noexcept
            {
                const float srF = static_cast<float> (std::max (8000.0, sr));
                step = 1.0f / std::max (1.0f, timeMs * 0.001f * srF);
            }

            void reset() noexcept { primed = false; }

            inline float next (float target) noexcept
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

        /** Click-free 10 ms hold-to-live crossfader for live selector/OS topology switches. */
        struct SwitchFader
        {
            int totalSamples = 480;
            int samplesLeft  = 0;
            std::array<float, 2> hold { 0.0f, 0.0f };
            std::array<float, 2> last { 0.0f, 0.0f };

            void prepare (double sr, float timeMs = 10.0f) noexcept
            {
                totalSamples = std::max (1, static_cast<int> (std::lround (static_cast<double> (timeMs) * 0.001 * std::max (8000.0, sr))));
                reset();
            }

            void reset() noexcept
            {
                samplesLeft = 0;
                hold = { 0.0f, 0.0f };
                last = { 0.0f, 0.0f };
            }

            void trigger() noexcept
            {
                samplesLeft = totalSamples;
                hold = last;
            }

            inline void apply (float& l, float& r) noexcept
            {
                if (samplesLeft > 0)
                {
                    const float t = 1.0f - (static_cast<float> (samplesLeft) / static_cast<float> (totalSamples));
                    l = hold[0] + (l - hold[0]) * t;
                    r = hold[1] + (r - hold[1]) * t;
                    --samplesLeft;
                }
                last[0] = l;
                last[1] = r;
            }
        };

        /** Preamp/Channel saturation stage (Line: high-headroom linear below -1.4 dBFS;
            Mic: warm asymmetric 2nd+3rd harmonic coloration at equal nominal level). */
        struct AmpShaper
        {
            std::array<float, 2> micDc { 0.0f, 0.0f };
            float dcCoef = 0.002f;

            void setRate (double sr) noexcept
            {
                dcCoef = static_cast<float> (std::clamp (kTwoPi * 12.0 / std::max (8000.0, sr), 1.0e-6, 0.05));
            }

            void reset() noexcept { micDc = { 0.0f, 0.0f }; }

            [[nodiscard]] inline float runLine (float x) const noexcept
            {
                const float a = std::fabs (x);
                if (a <= kLineKnee)
                    return x;
                const float shaped = kLineKnee + kLineRoom * fastTanh ((a - kLineKnee) / kLineRoom);
                return (x >= 0.0f) ? shaped : -shaped;
            }

            [[nodiscard]] inline float runMic (float x, size_t ch) noexcept
            {
                const float s = kMicCeiling * fastTanh (x * kMicInvCeiling);
                const float asym = kMicAsymAmt * (s * s) / (1.0f + 0.5f * std::fabs (s));
                micDc[ch] = flushDenormal (micDc[ch] + dcCoef * (asym - micDc[ch]));
                return s + (asym - micDc[ch]);
            }

            [[nodiscard]] inline float run (float x, bool micMode, size_t ch) noexcept
            {
                return micMode ? runMic (x, ch) : runLine (x);
            }
        };

        /** Fast O(1) short-hold peak tracker (~0.55 ms hold, ~0.35 ms decay) so steady periodic
            signals lock cleanly to true peak without adding significant delay to manual recovery. */
        struct ShortPeakHolder
        {
            float heldPeak    = 0.0f;
            int   holdSamples = 26;
            int   holdLeft    = 0;
            float fallKeep    = 0.94f;

            void setRate (double sr) noexcept
            {
                const double safeSr = std::max (8000.0, sr);
                holdSamples = std::max (1, static_cast<int> (std::lround (0.00055 * safeSr)));
                fallKeep = static_cast<float> (std::exp (-1.0 / std::max (1.0, 0.00035 * safeSr)));
            }

            void reset() noexcept
            {
                heldPeak = 0.0f;
                holdLeft = 0;
            }

            [[nodiscard]] inline float process (float peak) noexcept
            {
                if (peak >= heldPeak)
                {
                    heldPeak = peak;
                    holdLeft = holdSamples;
                }
                else if (holdLeft > 0)
                {
                    --holdLeft;
                }
                else
                {
                    heldPeak = flushDenormal (peak + fallKeep * (heldPeak - peak));
                }
                return heldPeak;
            }
        };

        /** Dynamics core (3-band SC EQ -> Compressor -> Limiter) running at dynProcRate (1x or 4x). */
        struct DynamicsCore
        {
            struct BlockParams
            {
                float compThreshDbfs     = -8.0f;
                float compKneeBottomLin  = 0.316f;
                float compSlope          = 0.5f;   // 1 - 1/R
                int   compRecIdx         = 1;      // 0..3 manual, 4=Auto1, 5=Auto2
                float limThreshDbfs      = -3.0f;
                float limKneeBottomLin   = 0.668f;
                int   limRecIdx          = 1;      // 0..3 manual, 4=Auto1, 5=Auto2
                float scLowDb            = 0.0f;
                float scMidDb            = 0.0f;
                float scHighDb           = 0.0f;
                bool  useExtKey          = false;
            };

            struct SampleGr
            {
                float compGrDb = 0.0f;
                float limGrDb  = 0.0f;
            };

            double procRate    = 48000.0;
            float  invProcRate = 1.0f / 48000.0f;

            // 3-band Compressor Sidechain EQ (detector only)
            StereoBiquad scLowBq {};
            StereoBiquad scMidBq {};
            StereoBiquad scHighBq {};
            bool  scLowActive  = false;
            bool  scMidActive  = false;
            bool  scHighActive = false;
            float designedScLowDb  = 0.0f;
            float designedScMidDb  = 0.0f;
            float designedScHighDb = 0.0f;

            // Peak holders and GR envelopes (separate per stage)
            ShortPeakHolder compPeak {};
            ShortPeakHolder limPeak {};
            float compGrDb     = 0.0f;
            float limGrDb      = 0.0f;
            float compActivity = 0.0f;
            float limActivity  = 0.0f;

            // Rate-derived ballistics coefficients
            float compAtkCoef  = 0.002f;
            float limAtkCoef   = 0.010f;
            float actRiseCoef  = 0.0001f;
            float actFallCoef  = 0.00001f;
            std::array<float, 4> compManualRelCoefs {};
            std::array<float, 4> limManualRelCoefs {};

            void prepare (double sr) noexcept
            {
                setProcRate (sr);
                reset();
            }

            void setProcRate (double sr) noexcept
            {
                procRate    = std::clamp (sr, 8000.0, 1536000.0);
                invProcRate = static_cast<float> (1.0 / procRate);

                compPeak.setRate (procRate);
                limPeak.setRate (procRate);

                compAtkCoef = timeCoefSec (static_cast<double> (kCompAttackMs) * 0.001, procRate);
                limAtkCoef  = timeCoefSec (static_cast<double> (kLimAttackMs) * 0.001, procRate);
                actRiseCoef = timeCoefSec (0.250, procRate);
                actFallCoef = timeCoefSec (2.000, procRate);

                for (size_t i = 0; i < 4; ++i)
                {
                    compManualRelCoefs[i] = timeCoefSec (static_cast<double> (kCompManualRelSec[i]), procRate);
                    limManualRelCoefs[i]  = timeCoefSec (static_cast<double> (kLimManualRelSec[i]), procRate);
                }

                clearScFilters();
                scLowActive = scMidActive = scHighActive = false;
                designedScLowDb = designedScMidDb = designedScHighDb = -999.0f;
            }

            void reset() noexcept
            {
                clearScFilters();
                scLowActive = scMidActive = scHighActive = false;
                designedScLowDb = designedScMidDb = designedScHighDb = -999.0f;

                compPeak.reset();
                limPeak.reset();
                compGrDb     = 0.0f;
                limGrDb      = 0.0f;
                compActivity = 0.0f;
                limActivity  = 0.0f;
            }

            void clearScFilters() noexcept
            {
                scLowBq.clear();
                scMidBq.clear();
                scHighBq.clear();
            }

            void flushStates() noexcept
            {
                scLowBq.flush();
                scMidBq.flush();
                scHighBq.flush();
            }

            void prepareBlock (const BlockParams& bp) noexcept
            {
                const double nyqSafe = procRate * 0.45;

                // SC Low Shelf (120 Hz, S=1)
                const bool wantLow = std::fabs (bp.scLowDb) >= 1.0e-4f;
                if (wantLow && (! scLowActive || std::fabs (bp.scLowDb - designedScLowDb) > 1.0e-4f))
                {
                    scLowBq.lowShelf (procRate, std::clamp (kScLowHz, 20.0, nyqSafe), static_cast<double> (bp.scLowDb));
                    designedScLowDb = bp.scLowDb;
                    scLowActive = true;
                }
                else if (! wantLow && scLowActive)
                {
                    scLowBq.clear();
                    designedScLowDb = 0.0f;
                    scLowActive = false;
                }

                // SC Mid Bell (1.6 kHz, Q=0.8)
                const bool wantMid = std::fabs (bp.scMidDb) >= 1.0e-4f;
                if (wantMid && (! scMidActive || std::fabs (bp.scMidDb - designedScMidDb) > 1.0e-4f))
                {
                    scMidBq.peak (procRate, std::clamp (kScMidHz, 20.0, nyqSafe), kMidBellQ, static_cast<double> (bp.scMidDb));
                    designedScMidDb = bp.scMidDb;
                    scMidActive = true;
                }
                else if (! wantMid && scMidActive)
                {
                    scMidBq.clear();
                    designedScMidDb = 0.0f;
                    scMidActive = false;
                }

                // SC High Shelf (6 kHz, S=1)
                const bool wantHigh = std::fabs (bp.scHighDb) >= 1.0e-4f;
                if (wantHigh && (! scHighActive || std::fabs (bp.scHighDb - designedScHighDb) > 1.0e-4f))
                {
                    scHighBq.highShelf (procRate, std::clamp (kScHighHz, 20.0, nyqSafe), static_cast<double> (bp.scHighDb));
                    designedScHighDb = bp.scHighDb;
                    scHighActive = true;
                }
                else if (! wantHigh && scHighActive)
                {
                    scHighBq.clear();
                    designedScHighDb = 0.0f;
                    scHighActive = false;
                }
            }

            [[nodiscard]] inline float autoRelCoef (int recIdx, float activity) const noexcept
            {
                // Auto1 (4): ~40 ms transient -> ~1.5 s sustained
                // Auto2 (5): ~150 ms transient -> ~3.0 s sustained
                const float tauFast = (recIdx == 4) ? 0.040f : 0.150f;
                const float tauSlow = (recIdx == 4) ? 1.500f : 3.000f;
                const float a2 = activity * activity;
                const float tauEff = tauFast + (tauSlow - tauFast) * a2;
                const float x = invProcRate / tauEff;
                return x * (1.0f - 0.5f * x);
            }

            inline SampleGr processSample (float& progL, float& progR,
                                           float extKeyL, float extKeyR,
                                           const BlockParams& bp) noexcept
            {
                // -------------------------------- 1. Compressor detector (internal or external key + 3-band SC EQ)
                float detL = bp.useExtKey ? extKeyL : progL;
                float detR = bp.useExtKey ? extKeyR : progR;

                if (scLowActive)  scLowBq.run (detL, detR);
                if (scMidActive)  scMidBq.run (detL, detR);
                if (scHighActive) scHighBq.run (detL, detR);

                const float compRawPeak = std::max (std::fabs (detL), std::fabs (detR));
                const float compDetPeak = compPeak.process (compRawPeak);

                float compTargetGr = 0.0f;
                if (compDetPeak > bp.compKneeBottomLin)
                {
                    const float compOver = fastGainToDb (compDetPeak) - bp.compThreshDbfs;
                    constexpr float compHalfKnee = 0.5f * kCompKneeDb;
                    if (compOver >= compHalfKnee)
                    {
                        compTargetGr = -bp.compSlope * compOver;
                    }
                    else if (compOver > -compHalfKnee)
                    {
                        const float u = compOver + compHalfKnee;
                        compTargetGr = -bp.compSlope * (u * u) * (1.0f / (2.0f * kCompKneeDb));
                    }
                    compTargetGr = std::max (compTargetGr, kMinGrDb);
                }

                // Update continuous smoothed activity for Compressor Auto1/Auto2
                if (bp.compRecIdx >= 4)
                {
                    const float compInst = std::min (-compGrDb * (1.0f / 3.0f), 1.0f);
                    const float compActCoef = (compInst > compActivity) ? actRiseCoef : actFallCoef;
                    compActivity = flushDenormal (compActivity + compActCoef * (compInst - compActivity));
                }

                const float compRelCoef = (bp.compRecIdx < 4)
                    ? compManualRelCoefs[static_cast<size_t> (bp.compRecIdx)]
                    : autoRelCoef (bp.compRecIdx, compActivity);

                const float compCoef = (compTargetGr < compGrDb) ? compAtkCoef : compRelCoef;
                compGrDb = flushDenormal (compGrDb + compCoef * (compTargetGr - compGrDb));
                if (compGrDb > -1.0e-5f)
                    compGrDb = 0.0f;
                else if (compGrDb < kMinGrDb)
                    compGrDb = kMinGrDb;

                const float compGain = (compGrDb < -1.0e-5f) ? fastDbToGain (compGrDb) : 1.0f;
                const float postCompL = progL * compGain;
                const float postCompR = progR * compGain;

                // -------------------------------- 2. Post-compressor Limiter (always keyed from post-comp program)
                const float limRawPeak = std::max (std::fabs (postCompL), std::fabs (postCompR));
                const float limDetPeak = limPeak.process (limRawPeak);

                float limTargetGr = 0.0f;
                if (limDetPeak > bp.limKneeBottomLin)
                {
                    const float limOver = fastGainToDb (limDetPeak) - bp.limThreshDbfs;
                    constexpr float limHalfKnee = 0.5f * kLimKneeDb;
                    if (limOver >= limHalfKnee)
                    {
                        limTargetGr = -kLimSlope * limOver;
                    }
                    else if (limOver > -limHalfKnee)
                    {
                        const float u = limOver + limHalfKnee;
                        limTargetGr = -kLimSlope * (u * u) * (1.0f / (2.0f * kLimKneeDb));
                    }
                    limTargetGr = std::max (limTargetGr, kMinGrDb);
                }

                if (bp.limRecIdx >= 4)
                {
                    const float limInst = std::min (-limGrDb * (1.0f / 3.0f), 1.0f);
                    const float limActCoef = (limInst > limActivity) ? actRiseCoef : actFallCoef;
                    limActivity = flushDenormal (limActivity + limActCoef * (limInst - limActivity));
                }

                const float limRelCoef = (bp.limRecIdx < 4)
                    ? limManualRelCoefs[static_cast<size_t> (bp.limRecIdx)]
                    : autoRelCoef (bp.limRecIdx, limActivity);

                const float limCoef = (limTargetGr < limGrDb) ? limAtkCoef : limRelCoef;
                limGrDb = flushDenormal (limGrDb + limCoef * (limTargetGr - limGrDb));
                if (limGrDb > -1.0e-5f)
                    limGrDb = 0.0f;
                else if (limGrDb < kMinGrDb)
                    limGrDb = kMinGrDb;

                const float limGain = (limGrDb < -1.0e-5f) ? fastDbToGain (limGrDb) : 1.0f;
                progL = postCompL * limGain;
                progR = postCompR * limGain;

                return { compGrDb, limGrDb };
            }
        };

        /** Channel EQ & Preamp core (Amp -> HPF -> LOW -> MID -> HIGH -> TRIM) running at chProcRate (1x or 4x). */
        struct ChannelCore
        {
            struct BlockParams
            {
                bool  micMode    = false;
                float gainTarget = 1.0f;
                int   hpfIdx     = 0;
                int   lowFreqIdx = 0;
                float lowGainDb  = 0.0f;
                int   midFreqIdx = 0;
                float midGainDb  = 0.0f;
                float highGainDb = 0.0f;
                float trimTarget = 1.0f;
            };

            double procRate = 48000.0;
            AmpShaper amp {};
            detail::Glide gainGlide {};
            detail::Glide trimGlide {};

            StereoBiquad hpfBq {};
            StereoBiquad lowBq {};
            StereoBiquad midBq {};
            StereoBiquad highBq {};

            bool  hpfActive  = false;
            bool  lowActive  = false;
            bool  midActive  = false;
            bool  highActive = false;

            int   designedHpfIdx     = -1;
            int   designedLowIdx     = -1;
            float designedLowGainDb  = -999.0f;
            int   designedMidIdx     = -1;
            float designedMidGainDb  = -999.0f;
            float designedHighGainDb = -999.0f;

            void prepare (double sr) noexcept
            {
                procRate = std::clamp (sr, 8000.0, 1536000.0);
                amp.setRate (procRate);
                gainGlide.prepare (procRate, 10.0f);
                trimGlide.prepare (procRate, 10.0f);
                reset();
            }

            void setProcRate (double sr) noexcept
            {
                procRate = std::clamp (sr, 8000.0, 1536000.0);
                amp.setRate (procRate);
                amp.reset();
                updateGlideRate (gainGlide, procRate, 10.0f);
                updateGlideRate (trimGlide, procRate, 10.0f);
                clearFilters();
            }

            void clearFilters() noexcept
            {
                hpfBq.clear();
                lowBq.clear();
                midBq.clear();
                highBq.clear();
                hpfActive = lowActive = midActive = highActive = false;
                designedHpfIdx = designedLowIdx = designedMidIdx = -1;
                designedLowGainDb = designedMidGainDb = designedHighGainDb = -999.0f;
            }

            void reset() noexcept
            {
                amp.reset();
                gainGlide.reset();
                trimGlide.reset();
                clearFilters();
            }

            void flushStates() noexcept
            {
                hpfBq.flush();
                lowBq.flush();
                midBq.flush();
                highBq.flush();
            }

            bool prepareBlock (const BlockParams& bp) noexcept
            {
                bool selectorChanged = false;
                const double nyqSafe = procRate * 0.45;

                // HPF (12 dB/oct Butterworth)
                if (bp.hpfIdx != designedHpfIdx)
                {
                    if (designedHpfIdx >= 0)
                        selectorChanged = true;
                    designedHpfIdx = bp.hpfIdx;
                    if (bp.hpfIdx > 0)
                    {
                        const double f = std::clamp (kChHpfHz[static_cast<size_t> (bp.hpfIdx)], 20.0, nyqSafe);
                        hpfBq.highPass (procRate, f, kButterworthQ);
                        hpfActive = true;
                    }
                    else
                    {
                        hpfBq.clear();
                        hpfActive = false;
                    }
                }

                // LOW Shelf (S=1, Off removes filter while retaining gain param)
                const bool wantLow = (bp.lowFreqIdx > 0) && (std::fabs (bp.lowGainDb) >= 1.0e-4f);
                if (bp.lowFreqIdx != designedLowIdx)
                {
                    if (designedLowIdx >= 0)
                        selectorChanged = true;
                    designedLowIdx = bp.lowFreqIdx;
                    designedLowGainDb = -999.0f;
                }
                if (wantLow && (! lowActive || std::fabs (bp.lowGainDb - designedLowGainDb) > 1.0e-4f))
                {
                    const double f = std::clamp (kChLowHz[static_cast<size_t> (bp.lowFreqIdx)], 20.0, nyqSafe);
                    lowBq.lowShelf (procRate, f, static_cast<double> (bp.lowGainDb));
                    designedLowGainDb = bp.lowGainDb;
                    lowActive = true;
                }
                else if (! wantLow && lowActive)
                {
                    lowBq.clear();
                    designedLowGainDb = 0.0f;
                    lowActive = false;
                }

                // MID Bell (Q=0.8, Off removes filter while retaining gain param)
                const bool wantMid = (bp.midFreqIdx > 0) && (std::fabs (bp.midGainDb) >= 1.0e-4f);
                if (bp.midFreqIdx != designedMidIdx)
                {
                    if (designedMidIdx >= 0)
                        selectorChanged = true;
                    designedMidIdx = bp.midFreqIdx;
                    designedMidGainDb = -999.0f;
                }
                if (wantMid && (! midActive || std::fabs (bp.midGainDb - designedMidGainDb) > 1.0e-4f))
                {
                    const double f = std::clamp (kChMidHz[static_cast<size_t> (bp.midFreqIdx)], 20.0, nyqSafe);
                    midBq.peak (procRate, f, kMidBellQ, static_cast<double> (bp.midGainDb));
                    designedMidGainDb = bp.midGainDb;
                    midActive = true;
                }
                else if (! wantMid && midActive)
                {
                    midBq.clear();
                    designedMidGainDb = 0.0f;
                    midActive = false;
                }

                // HIGH Shelf (fixed 10 kHz, S=1)
                const bool wantHigh = std::fabs (bp.highGainDb) >= 1.0e-4f;
                if (wantHigh && (! highActive || std::fabs (bp.highGainDb - designedHighGainDb) > 1.0e-4f))
                {
                    highBq.highShelf (procRate, std::clamp (kHighShelfHz, 20.0, nyqSafe), static_cast<double> (bp.highGainDb));
                    designedHighGainDb = bp.highGainDb;
                    highActive = true;
                }
                else if (! wantHigh && highActive)
                {
                    highBq.clear();
                    designedHighGainDb = 0.0f;
                    highActive = false;
                }

                return selectorChanged;
            }

            inline void processSample (float& l, float& r, const BlockParams& bp) noexcept
            {
                const float g    = gainGlide.next (bp.gainTarget);
                const float trim = trimGlide.next (bp.trimTarget);

                l = amp.run (l * g, bp.micMode, 0);
                r = amp.run (r * g, bp.micMode, 1);

                if (hpfActive)  hpfBq.run (l, r);
                if (lowActive)  lowBq.run (l, r);
                if (midActive)  midBq.run (l, r);
                if (highActive) highBq.run (l, r);

                l *= trim;
                r *= trim;
            }
        };

        class MrBritie final : public Effect
        {
        public:
            MrBritie() : Effect (EffectType::mrBritie) {}

            void prepare (double sr, int /*maximumBlockSize*/) override
            {
                sampleRate = (std::isfinite (sr) && sr > 0.0) ? std::clamp (sr, 8000.0, 384000.0) : 48000.0;

                // SC-06: Pre-warm static Oversampler4 kernel and populate per-instance tables on non-audio thread
                (void) detail::Oversampler4::kernel();
                preOs.initKernel();
                chOs.initKernel();
                dynOs.initKernel();
                scOs.initKernel();

                // Slot 1: Preamp smoothers & ramps
                preGainGlide.prepare (sampleRate, 10.0f);
                preOutGlide.prepare (sampleRate, 10.0f);
                viaPreampRamp.prepare (sampleRate, 10.0f);
                preAmpInRamp.prepare (sampleRate, 10.0f);
                preFiltersInRamp.prepare (sampleRate, 10.0f);
                prePhaseRamp.prepare (sampleRate, 6.0f);
                preFader.prepare (sampleRate, 10.0f);

                // Slot 2: Channel smoothers & ramps
                chInRamp.prepare (sampleRate, 10.0f);
                chFader.prepare (sampleRate, 10.0f);

                // Slot 3: Dynamics smoothers & ramps
                dynMixGlide.prepare (sampleRate, 10.0f);
                dynGainGlide.prepare (sampleRate, 10.0f);
                dynInRamp.prepare (sampleRate, 10.0f);
                dynFader.prepare (sampleRate, 10.0f);

                reset();
            }

            void reset() noexcept override
            {
                firstBlock = true;
                lastPreOs  = safeParam (param (preOsIndex), 0.0f, 1.0f, 0.0f) >= 0.5f;
                lastChOs   = safeParam (param (chOsIndex),  0.0f, 1.0f, 0.0f) >= 0.5f;
                lastDynOs  = safeParam (param (dynOsIndex), 0.0f, 1.0f, 0.0f) >= 0.5f;
                lastPreMic = safeParam (param (preMicIndex), 0.0f, 1.0f, 0.0f) >= 0.5f;
                lastChMic  = safeParam (param (chMicIndex),  0.0f, 1.0f, 0.0f) >= 0.5f;

                lastPreAmpActive = (safeParam (param (viaPreampIndex), 0.0f, 1.0f, 0.0f) >= 0.5f)
                                && (safeParam (param (preAmpInIndex), 0.0f, 1.0f, 1.0f) >= 0.5f);
                lastChActive     = safeParam (param (chInIndex), 0.0f, 1.0f, 0.0f) >= 0.5f;
                lastDynActive    = safeParam (param (dynInIndex), 0.0f, 1.0f, 0.0f) >= 0.5f;
                lastExtConnected = false;
                lastExtActive    = false;

                // Clear oversamplers & delay lines
                preOs.clear();
                chOs.clear();
                dynOs.clear();
                scOs.clear();

                for (auto& d : preBypassDelay) d.clear();
                for (auto& d : chBypassDelay)  d.clear();
                for (auto& d : dynDryDelay)    d.clear();
                for (auto& d : dynWetDelay)    d.clear();
                for (auto& d : extKeyDelay)    d.clear();

                // Slot 1 state
                preAmp.setRate (lastPreOs ? sampleRate * 4.0 : sampleRate);
                preAmp.reset();
                preGainGlide.prepare (lastPreOs ? sampleRate * 4.0 : sampleRate, 10.0f);
                preOutGlide.reset();
                viaPreampRamp.reset();
                preAmpInRamp.reset();
                preFiltersInRamp.reset();
                prePhaseRamp.reset();
                preFader.reset();

                preHpfBq.clear();
                preLpfBq.clear();
                preHpfActive = false;
                preLpfActive = false;
                designedPreHpfIdx = -1;
                designedPreLpfIdx = -1;

                // Slot 2 state
                chCore.prepare (lastChOs ? sampleRate * 4.0 : sampleRate);
                chInRamp.reset();
                chFader.reset();

                // Slot 3 state
                dynCore.prepare (lastDynOs ? sampleRate * 4.0 : sampleRate);
                dynMixGlide.reset();
                dynGainGlide.reset();
                dynInRamp.reset();
                dynFader.reset();

                // Telemetry reset
                telCompGrDb.store (0.0f, std::memory_order_relaxed);
                telLimGrDb.store (0.0f, std::memory_order_relaxed);
                telTotalWetGrDb.store (0.0f, std::memory_order_relaxed);
                telInputPeakDb.store (-96.0f, std::memory_order_relaxed);
                telOutputPeakDb.store (-96.0f, std::memory_order_relaxed);
                telOverload.store (false, std::memory_order_relaxed);
                telPreOsActive.store (lastPreOs, std::memory_order_relaxed);
                telChOsActive.store (lastChOs, std::memory_order_relaxed);
                telDynOsActive.store (lastDynOs, std::memory_order_relaxed);
                telExtRequested.store (safeParam (param (dynExtIndex), 0.0f, 1.0f, 0.0f) >= 0.5f, std::memory_order_relaxed);
                telExtConnected.store (false, std::memory_order_relaxed);
                reduction.store (0.0f, std::memory_order_relaxed);
            }

            [[nodiscard]] int latencySamples() const noexcept override
            {
                return kLatencySamples;
            }

            void process (float* left, float* right, int numSamples,
                          const float* sidechainL, const float* sidechainR, double /*bpm*/) noexcept override
            {
                if (numSamples <= 0 || left == nullptr || right == nullptr)
                    return;

                // ---------------------------------------------------------------- Read & validate all 34 parameters (SC-01)
                const bool  viaPreamp      = safeParam (param (viaPreampIndex),    0.0f, 1.0f, 0.0f) >= 0.5f;
                const bool  preAmpIn       = safeParam (param (preAmpInIndex),     0.0f, 1.0f, 1.0f) >= 0.5f;
                const bool  preMic         = safeParam (param (preMicIndex),       0.0f, 1.0f, 0.0f) >= 0.5f;
                const int   preGainIdx     = safeChoice (param (preGainIndex),     12, 4);
                const bool  preFiltersIn   = safeParam (param (preFiltersInIndex), 0.0f, 1.0f, 1.0f) >= 0.5f;
                const int   preHpfIdx      = safeChoice (param (preHpfIndex),      4, 0);
                const int   preLpfIdx      = safeChoice (param (preLpfIndex),      4, 0);
                const bool  prePhase       = safeParam (param (prePhaseIndex),     0.0f, 1.0f, 0.0f) >= 0.5f;
                const float preOutDb       = safeParam (param (preOutputIndex),    -24.0f, 24.0f, 0.0f);
                const bool  usePreOs       = safeParam (param (preOsIndex),        0.0f, 1.0f, 0.0f) >= 0.5f;

                const bool  chIn           = safeParam (param (chInIndex),         0.0f, 1.0f, 0.0f) >= 0.5f;
                const bool  chMic          = safeParam (param (chMicIndex),        0.0f, 1.0f, 0.0f) >= 0.5f;
                const float chGainDb       = safeParam (param (chGainIndex),       -24.0f, 24.0f, 0.0f);
                const int   chHpfIdx       = safeChoice (param (chHpfIndex),       4, 0);
                const int   chLowFreqIdx   = safeChoice (param (chLowFreqIndex),   4, 0);
                const float chLowGainDb    = safeParam (param (chLowGainIndex),    -15.0f, 15.0f, 0.0f);
                const int   chMidFreqIdx   = safeChoice (param (chMidFreqIndex),   6, 0);
                const float chMidGainDb    = safeParam (param (chMidGainIndex),    -15.0f, 15.0f, 0.0f);
                const float chHighGainDb   = safeParam (param (chHighGainIndex),   -15.0f, 15.0f, 0.0f);
                const float chTrimDb       = safeParam (param (chTrimIndex),       -24.0f, 24.0f, 0.0f);
                const bool  useChOs        = safeParam (param (chOsIndex),         0.0f, 1.0f, 0.0f) >= 0.5f;

                const bool  dynIn          = safeParam (param (dynInIndex),        0.0f, 1.0f, 0.0f) >= 0.5f;
                const int   limThreshIdx   = safeChoice (param (limThreshIndex),   22, 0);
                const int   limRecIdx      = safeChoice (param (limRecoveryIndex), 5, 1);
                const int   compThreshIdx  = safeChoice (param (compThreshIndex),  15, 0);
                const int   compRecIdx     = safeChoice (param (compRecoveryIndex), 5, 1);
                const int   compRatioIdx   = safeChoice (param (compRatioIndex),   4, 1);
                const float dynMixTarget   = safeParam (param (dynMixIndex),       0.0f, 1.0f, 1.0f);
                const float dynGainDb      = safeParam (param (dynGainIndex),      0.0f, 20.0f, 0.0f);
                const float scLowDb        = safeParam (param (scLowIndex),        -6.0f, 6.0f, 0.0f);
                const float scMidDb        = safeParam (param (scMidIndex),        -6.0f, 6.0f, 0.0f);
                const float scHighDb       = safeParam (param (scHighIndex),       -6.0f, 6.0f, 0.0f);
                const bool  extRequested   = safeParam (param (dynExtIndex),       0.0f, 1.0f, 0.0f) >= 0.5f;
                const bool  useDynOs       = safeParam (param (dynOsIndex),        0.0f, 1.0f, 0.0f) >= 0.5f;

                const bool allowFade = ! firstBlock;

                // ---------------------------------------------------------------- Slot 1 (Preamp) block setup
                const bool preAmpWantRun = viaPreamp && preAmpIn;
                if (usePreOs != lastPreOs)
                {
                    lastPreOs = usePreOs;
                    const double preRate = usePreOs ? sampleRate * 4.0 : sampleRate;
                    preOs.clear();
                    preAmp.setRate (preRate);
                    preAmp.reset();
                    updateGlideRate (preGainGlide, preRate, 10.0f);
                    if (allowFade && preAmpWantRun)
                        preFader.trigger();
                }
                if (preAmpWantRun && ! lastPreAmpActive)
                {
                    preOs.clear();
                    preAmp.reset();
                }
                lastPreAmpActive = preAmpWantRun;

                if (preMic != lastPreMic)
                {
                    lastPreMic = preMic;
                    if (allowFade && preAmpWantRun)
                        preFader.trigger();
                }

                // Preamp HPF / LPF design (base rate, 12 dB/oct Butterworth)
                bool preFilterSwitched = false;
                const double baseNyqSafe = sampleRate * 0.45;
                if (preHpfIdx != designedPreHpfIdx)
                {
                    if (designedPreHpfIdx >= 0)
                        preFilterSwitched = true;
                    designedPreHpfIdx = preHpfIdx;
                    if (preHpfIdx > 0)
                    {
                        preHpfBq.highPass (sampleRate, std::clamp (kPreHpfHz[static_cast<size_t> (preHpfIdx)], 20.0, baseNyqSafe), kButterworthQ);
                        preHpfActive = true;
                    }
                    else
                    {
                        preHpfBq.clear();
                        preHpfActive = false;
                    }
                }
                if (preLpfIdx != designedPreLpfIdx)
                {
                    if (designedPreLpfIdx >= 0)
                        preFilterSwitched = true;
                    designedPreLpfIdx = preLpfIdx;
                    if (preLpfIdx > 0)
                    {
                        preLpfBq.lowPass (sampleRate, std::clamp (kPreLpfHz[static_cast<size_t> (preLpfIdx)], 20.0, baseNyqSafe), kButterworthQ);
                        preLpfActive = true;
                    }
                    else
                    {
                        preLpfBq.clear();
                        preLpfActive = false;
                    }
                }
                if (allowFade && preFilterSwitched && viaPreamp && preFiltersIn)
                    preFader.trigger();

                const float preGainTarget  = fastDbToGain (kPreGainStepsDb[static_cast<size_t> (preGainIdx)]);
                const float preOutTarget   = fastDbToGain (preOutDb);
                const float viaTarget      = viaPreamp ? 1.0f : 0.0f;
                const float preAmpTarget   = preAmpIn ? 1.0f : 0.0f;
                const float preFiltTarget  = preFiltersIn ? 1.0f : 0.0f;
                const float prePhaseTarget = prePhase ? -1.0f : 1.0f;

                // ---------------------------------------------------------------- Slot 2 (Channel) block setup
                if (useChOs != lastChOs)
                {
                    lastChOs = useChOs;
                    chOs.clear();
                    chCore.setProcRate (useChOs ? sampleRate * 4.0 : sampleRate);
                    if (allowFade && chIn)
                        chFader.trigger();
                }
                if (chIn && ! lastChActive)
                {
                    chOs.clear();
                    chCore.amp.reset();
                }
                lastChActive = chIn;

                if (chMic != lastChMic)
                {
                    lastChMic = chMic;
                    if (allowFade && chIn)
                        chFader.trigger();
                }

                ChannelCore::BlockParams chBp;
                chBp.micMode    = chMic;
                chBp.gainTarget = fastDbToGain (chGainDb);
                chBp.hpfIdx     = chHpfIdx;
                chBp.lowFreqIdx = chLowFreqIdx;
                chBp.lowGainDb  = chLowGainDb;
                chBp.midFreqIdx = chMidFreqIdx;
                chBp.midGainDb  = chMidGainDb;
                chBp.highGainDb = chHighGainDb;
                chBp.trimTarget = fastDbToGain (chTrimDb);
                if (chCore.prepareBlock (chBp) && allowFade && chIn)
                    chFader.trigger();

                const float chInTarget = chIn ? 1.0f : 0.0f;

                // ---------------------------------------------------------------- Slot 3 (Dynamics) block setup
                const bool extConnected = (sidechainL != nullptr) && (sidechainR != nullptr);
                const bool extActive    = extRequested && extConnected;

                // SC-04: Clear external delay & SC oversamplers cleanly on reconnection so zero stale key samples exist
                if (extConnected && ! lastExtConnected)
                {
                    for (auto& d : extKeyDelay) d.clear();
                    scOs.clear();
                }
                lastExtConnected = extConnected;

                if (extActive != lastExtActive)
                {
                    if (extActive)
                        scOs.clear();
                    dynCore.clearScFilters();
                    if (allowFade && dynIn)
                        dynFader.trigger();
                    lastExtActive = extActive;
                }

                if (useDynOs != lastDynOs)
                {
                    lastDynOs = useDynOs;
                    dynOs.clear();
                    scOs.clear();
                    dynCore.setProcRate (useDynOs ? sampleRate * 4.0 : sampleRate);
                    if (allowFade && dynIn)
                        dynFader.trigger();
                }

                if (dynIn && ! lastDynActive)
                {
                    dynOs.clear();
                    scOs.clear();
                    for (auto& d : dynWetDelay) d.clear();
                    dynCore.reset();
                }
                lastDynActive = dynIn;

                const float compThreshDbr = 10.0f - 2.0f * static_cast<float> (compThreshIdx);
                const float limThreshDbr  = 15.0f - 0.5f * static_cast<float> (limThreshIdx);
                const float compRatio     = kCompRatios[static_cast<size_t> (compRatioIdx)];

                DynamicsCore::BlockParams dynBp;
                dynBp.compThreshDbfs    = compThreshDbr + kRefZeroDbrDbfs; // 0 dBr = -18.0 dBFS
                dynBp.compKneeBottomLin = fastDbToGain (dynBp.compThreshDbfs - 0.5f * kCompKneeDb);
                dynBp.compSlope         = 1.0f - (1.0f / compRatio);
                dynBp.compRecIdx        = compRecIdx;
                dynBp.limThreshDbfs     = limThreshDbr + kRefZeroDbrDbfs;  // 0 dBr = -18.0 dBFS
                dynBp.limKneeBottomLin  = fastDbToGain (dynBp.limThreshDbfs - 0.5f * kLimKneeDb);
                dynBp.limRecIdx         = limRecIdx;
                dynBp.scLowDb           = scLowDb;
                dynBp.scMidDb           = scMidDb;
                dynBp.scHighDb          = scHighDb;
                dynBp.useExtKey         = extActive;
                dynCore.prepareBlock (dynBp);

                const float dynGainTarget = fastDbToGain (dynGainDb);
                const float dynInTarget   = dynIn ? 1.0f : 0.0f;

                // ---------------------------------------------------------------- Sample loop
                float blockInPeak     = 0.0f;
                float blockOutPeak    = 0.0f;
                float deepestCompGr   = 0.0f;
                float deepestLimGr    = 0.0f;
                float deepestTotalGr  = 0.0f;
                bool  blockOverloaded = false;

                for (int i = 0; i < numSamples; ++i)
                {
                    const float inL = sanitizeInput (left[i]);
                    const float inR = sanitizeInput (right[i]);
                    blockInPeak = std::max (blockInPeak, std::max (std::fabs (inL), std::fabs (inR)));

                    // External sidechain key: always advance 32-sample alignment delay while connected
                    float extKey32L = 0.0f;
                    float extKey32R = 0.0f;
                    if (extConnected)
                    {
                        extKey32L = extKeyDelay[0].process (sanitizeInput (sidechainL[i]));
                        extKey32R = extKeyDelay[1].process (sanitizeInput (sidechainR[i]));
                    }

                    // ============================================================ SLOT 1: Preamp (+16 samples)
                    const float preDry16L = preBypassDelay[0].process (inL);
                    const float preDry16R = preBypassDelay[1].process (inR);

                    const float viaW     = viaPreampRamp.next (viaTarget);
                    const float preAmpW  = preAmpInRamp.next (preAmpTarget);
                    const float preFiltW = preFiltersInRamp.next (preFiltTarget);
                    const float prePhSgn = prePhaseRamp.next (prePhaseTarget);
                    const float preOutG  = preOutGlide.next (preOutTarget);

                    float slot1L = preDry16L;
                    float slot1R = preDry16R;

                    if (viaW > 1.0e-6f || viaPreamp)
                    {
                        float ampL = preDry16L;
                        float ampR = preDry16R;

                        if (preAmpW > 1.0e-6f || preAmpIn)
                        {
                            float shapedL = preDry16L;
                            float shapedR = preDry16R;

                            if (usePreOs)
                            {
                                float upL[4] {}, upR[4] {};
                                preOs.upsample (inL, inR, upL, upR);
                                for (int k = 0; k < 4; ++k)
                                {
                                    const float pg = preGainGlide.next (preGainTarget);
                                    upL[k] = preAmp.run (upL[k] * pg, preMic, 0);
                                    upR[k] = preAmp.run (upR[k] * pg, preMic, 1);
                                }
                                preOs.downsample (upL, upR, shapedL, shapedR);
                            }
                            else
                            {
                                const float pg = preGainGlide.next (preGainTarget);
                                shapedL = preAmp.run (preDry16L * pg, preMic, 0);
                                shapedR = preAmp.run (preDry16R * pg, preMic, 1);
                            }

                            ampL = preDry16L + (shapedL - preDry16L) * preAmpW;
                            ampR = preDry16R + (shapedR - preDry16R) * preAmpW;
                        }

                        float filtL = ampL;
                        float filtR = ampR;
                        if ((preFiltW > 1.0e-6f || preFiltersIn) && (preHpfActive || preLpfActive))
                        {
                            float fL = ampL;
                            float fR = ampR;
                            if (preHpfActive) preHpfBq.run (fL, fR);
                            if (preLpfActive) preLpfBq.run (fL, fR);
                            filtL = ampL + (fL - ampL) * preFiltW;
                            filtR = ampR + (fR - ampR) * preFiltW;
                        }

                        const float viaGain = prePhSgn * preOutG;
                        const float viaOutL = filtL * viaGain;
                        const float viaOutR = filtR * viaGain;

                        slot1L = preDry16L + (viaOutL - preDry16L) * viaW;
                        slot1R = preDry16R + (viaOutR - preDry16R) * viaW;
                    }
                    preFader.apply (slot1L, slot1R);

                    // ============================================================ SLOT 2: Channel (+32 samples)
                    const float chDry16L = chBypassDelay[0].process (slot1L);
                    const float chDry16R = chBypassDelay[1].process (slot1R);

                    const float chW = chInRamp.next (chInTarget);
                    float slot2L = chDry16L;
                    float slot2R = chDry16R;

                    if (chW > 1.0e-6f || chIn)
                    {
                        float wetChL = chDry16L;
                        float wetChR = chDry16R;

                        if (useChOs)
                        {
                            float upL[4] {}, upR[4] {};
                            chOs.upsample (slot1L, slot1R, upL, upR);
                            for (int k = 0; k < 4; ++k)
                                chCore.processSample (upL[k], upR[k], chBp);
                            chOs.downsample (upL, upR, wetChL, wetChR);
                        }
                        else
                        {
                            chCore.processSample (wetChL, wetChR, chBp);
                        }

                        slot2L = chDry16L + (wetChL - chDry16L) * chW;
                        slot2R = chDry16R + (wetChR - chDry16R) * chW;
                    }
                    chFader.apply (slot2L, slot2R);

                    // ============================================================ SLOT 3: Dynamics (+48 samples)
                    const float dry48L = dynDryDelay[0].process (slot2L);
                    const float dry48R = dynDryDelay[1].process (slot2R);

                    const float dynW    = dynInRamp.next (dynInTarget);
                    const float mix     = dynMixGlide.next (dynMixTarget);
                    const float dynGain = dynGainGlide.next (dynGainTarget);

                    float outL = dry48L;
                    float outR = dry48R;

                    if (dynW > 1.0e-6f || dynIn)
                    {
                        float wet48L = dry48L;
                        float wet48R = dry48R;
                        float sampleCompGr  = 0.0f;
                        float sampleLimGr   = 0.0f;
                        float sampleTotalGr = 0.0f;

                        if (useDynOs)
                        {
                            float upL[4] {}, upR[4] {};
                            dynOs.upsample (slot2L, slot2R, upL, upR);

                            float scUpL[4] {}, scUpR[4] {};
                            if (extActive)
                                scOs.upsample (extKey32L, extKey32R, scUpL, scUpR);

                            for (int k = 0; k < 4; ++k)
                            {
                                const auto gr = dynCore.processSample (upL[k], upR[k], scUpL[k], scUpR[k], dynBp);
                                sampleCompGr  = std::min (sampleCompGr, gr.compGrDb);
                                sampleLimGr   = std::min (sampleLimGr, gr.limGrDb);
                                sampleTotalGr = std::min (sampleTotalGr, std::max (gr.compGrDb + gr.limGrDb, kMinGrDb));
                            }

                            dynOs.downsample (upL, upR, wet48L, wet48R);
                        }
                        else
                        {
                            float pL = slot2L;
                            float pR = slot2R;
                            const auto gr = dynCore.processSample (pL, pR, extKey32L, extKey32R, dynBp);
                            sampleCompGr  = gr.compGrDb;
                            sampleLimGr   = gr.limGrDb;
                            sampleTotalGr = std::max (gr.compGrDb + gr.limGrDb, kMinGrDb);

                            wet48L = dynWetDelay[0].process (pL);
                            wet48R = dynWetDelay[1].process (pR);
                        }

                        const float mixedL = (1.0f - mix) * dry48L + mix * wet48L;
                        const float mixedR = (1.0f - mix) * dry48R + mix * wet48R;
                        const float procL  = mixedL * dynGain;
                        const float procR  = mixedR * dynGain;

                        outL = dry48L + (procL - dry48L) * dynW;
                        outR = dry48R + (procR - dry48R) * dynW;

                        deepestCompGr  = std::min (deepestCompGr,  std::clamp (sampleCompGr  * dynW, kMinGrDb, 0.0f));
                        deepestLimGr   = std::min (deepestLimGr,   std::clamp (sampleLimGr   * dynW, kMinGrDb, 0.0f));
                        deepestTotalGr = std::min (deepestTotalGr, std::clamp (sampleTotalGr * dynW, kMinGrDb, 0.0f));
                    }
                    dynFader.apply (outL, outR);

                    // ============================================================ Output Guard & Metering (SC-03)
                    outL = sanitizeOutput (outL);
                    outR = sanitizeOutput (outR);

                    const float absOut = std::max (std::fabs (outL), std::fabs (outR));
                    blockOutPeak = std::max (blockOutPeak, absOut);
                    if (absOut >= 1.0f)
                        blockOverloaded = true;

                    left[i]  = outL;
                    right[i] = outR;
                }

                firstBlock = false;

                // Flush filter denormal & finiteness states once per block (SC-03)
                preHpfBq.flush();
                preLpfBq.flush();
                chCore.flushStates();
                dynCore.flushStates();

                // Publish sanitized bounded lock-free telemetry (SC-11)
                const float inDb  = std::clamp (fastGainToDb (blockInPeak),  -96.0f, 24.0f);
                const float outDb = std::clamp (fastGainToDb (blockOutPeak), -96.0f, 24.0f);

                telCompGrDb.store (std::isfinite (deepestCompGr) ? std::clamp (deepestCompGr, kMinGrDb, 0.0f) : 0.0f,
                                   std::memory_order_relaxed);
                telLimGrDb.store (std::isfinite (deepestLimGr) ? std::clamp (deepestLimGr, kMinGrDb, 0.0f) : 0.0f,
                                  std::memory_order_relaxed);
                const float safeTotalGr = std::isfinite (deepestTotalGr) ? std::clamp (deepestTotalGr, kMinGrDb, 0.0f) : 0.0f;
                telTotalWetGrDb.store (safeTotalGr, std::memory_order_relaxed);
                reduction.store (safeTotalGr, std::memory_order_relaxed);

                telInputPeakDb.store (std::isfinite (inDb) ? inDb : -96.0f, std::memory_order_relaxed);
                telOutputPeakDb.store (std::isfinite (outDb) ? outDb : -96.0f, std::memory_order_relaxed);
                if (blockOverloaded)
                    telOverload.store (true, std::memory_order_relaxed);

                telPreOsActive.store (usePreOs, std::memory_order_relaxed);
                telChOsActive.store (useChOs, std::memory_order_relaxed);
                telDynOsActive.store (useDynOs, std::memory_order_relaxed);
                telExtRequested.store (extRequested, std::memory_order_relaxed);
                telExtConnected.store (extConnected, std::memory_order_relaxed);
            }

            [[nodiscard]] Telemetry telemetry() const noexcept
            {
                const auto clampFinite = [] (float v, float lo, float hi, float def) noexcept
                {
                    return std::isfinite (v) ? std::clamp (v, lo, hi) : def;
                };
                return {
                    clampFinite (telCompGrDb.load (std::memory_order_relaxed),     kMinGrDb, 0.0f,   0.0f),
                    clampFinite (telLimGrDb.load (std::memory_order_relaxed),      kMinGrDb, 0.0f,   0.0f),
                    clampFinite (telTotalWetGrDb.load (std::memory_order_relaxed), kMinGrDb, 0.0f,   0.0f),
                    clampFinite (telInputPeakDb.load (std::memory_order_relaxed),  -96.0f,   24.0f, -96.0f),
                    clampFinite (telOutputPeakDb.load (std::memory_order_relaxed), -96.0f,   24.0f, -96.0f),
                    telOverload.load (std::memory_order_relaxed),
                    telPreOsActive.load (std::memory_order_relaxed),
                    telChOsActive.load (std::memory_order_relaxed),
                    telDynOsActive.load (std::memory_order_relaxed),
                    telExtRequested.load (std::memory_order_relaxed),
                    telExtConnected.load (std::memory_order_relaxed)
                };
            }

            void clearOverloadLatch() noexcept
            {
                telOverload.store (false, std::memory_order_relaxed);
            }

        private:
            double sampleRate = 48000.0;

            bool firstBlock       = true;
            bool lastPreOs        = false;
            bool lastChOs         = false;
            bool lastDynOs        = false;
            bool lastPreMic       = false;
            bool lastChMic        = false;
            bool lastPreAmpActive = false;
            bool lastChActive     = false;
            bool lastDynActive    = false;
            bool lastExtConnected = false;
            bool lastExtActive    = false;

            // Stereo 4x oversamplers (each exact 16-sample latency)
            FastOversampler4Stereo preOs {};
            FastOversampler4Stereo chOs {};
            FastOversampler4Stereo dynOs {};
            FastOversampler4Stereo scOs {};

            // Alignment delay lines (exact 16 + 16 + 16 = 48 samples)
            std::array<FixedDelay<16>, 2> preBypassDelay {};
            std::array<FixedDelay<16>, 2> chBypassDelay {};
            std::array<FixedDelay<16>, 2> dynDryDelay {};
            std::array<FixedDelay<16>, 2> dynWetDelay {};
            std::array<FixedDelay<32>, 2> extKeyDelay {};

            // Slot 1: Preamp state
            AmpShaper preAmp {};
            detail::Glide preGainGlide {};
            detail::Glide preOutGlide {};
            LinearRamp viaPreampRamp {};
            LinearRamp preAmpInRamp {};
            LinearRamp preFiltersInRamp {};
            LinearRamp prePhaseRamp {};
            SwitchFader preFader {};
            StereoBiquad preHpfBq {};
            StereoBiquad preLpfBq {};
            bool preHpfActive = false;
            bool preLpfActive = false;
            int  designedPreHpfIdx = -1;
            int  designedPreLpfIdx = -1;

            // Slot 2: Channel state
            ChannelCore chCore {};
            LinearRamp  chInRamp {};
            SwitchFader chFader {};

            // Slot 3: Dynamics state
            DynamicsCore  dynCore {};
            detail::Glide dynMixGlide {};
            detail::Glide dynGainGlide {};
            LinearRamp    dynInRamp {};
            SwitchFader   dynFader {};

            // Lock-free telemetry atomics
            std::atomic<float> telCompGrDb     { 0.0f };
            std::atomic<float> telLimGrDb      { 0.0f };
            std::atomic<float> telTotalWetGrDb { 0.0f };
            std::atomic<float> telInputPeakDb  { -96.0f };
            std::atomic<float> telOutputPeakDb { -96.0f };
            std::atomic<bool>  telOverload     { false };
            std::atomic<bool>  telPreOsActive  { false };
            std::atomic<bool>  telChOsActive   { false };
            std::atomic<bool>  telDynOsActive  { false };
            std::atomic<bool>  telExtRequested { false };
            std::atomic<bool>  telExtConnected { false };
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            // Preamp Front End (0..9)
            ParamSpec { "via_preamp",     "Via Preamp",          "",    0.0f,  1.0f, 0.0f, false, true,  nullptr },
            ParamSpec { "pre_amp_in",     "Preamp Amp In",       "",    0.0f,  1.0f, 1.0f, false, true,  nullptr },
            ParamSpec { "pre_mic",        "Preamp Mic",          "",    0.0f,  1.0f, 0.0f, false, true,  nullptr },
            ParamSpec { "pre_gain",       "Preamp Gain",         "dB",  0.0f, 12.0f, 4.0f, false, false,
                        "-20 dB|-15 dB|-10 dB|-5 dB|0 dB|+5 dB|+10 dB|+15 dB|+20 dB|+25 dB|+30 dB|+35 dB|+40 dB" },
            ParamSpec { "pre_filters_in", "Preamp Filters In",   "",    0.0f,  1.0f, 1.0f, false, true,  nullptr },
            ParamSpec { "pre_hpf",        "Preamp HPF",          "Hz",  0.0f,  4.0f, 0.0f, false, false,
                        "Off|45 Hz|70 Hz|160 Hz|360 Hz" },
            ParamSpec { "pre_lpf",        "Preamp LPF",          "Hz",  0.0f,  4.0f, 0.0f, false, false,
                        "Off|8 kHz|6 kHz|4 kHz|2 kHz" },
            ParamSpec { "pre_phase",      "Preamp Phase",        "",    0.0f,  1.0f, 0.0f, false, true,  nullptr },
            ParamSpec { "pre_output",     "Preamp Output",       "dB", -24.0f, 24.0f, 0.0f, false, false, nullptr },
            ParamSpec { "pre_os",         "Preamp Oversample",   "",    0.0f,  1.0f, 0.0f, false, true,  nullptr },

            // Channel EQ & Preamp (10..20)
            ParamSpec { "ch_in",          "Channel In",          "",    0.0f,  1.0f, 0.0f, false, true,  nullptr },
            ParamSpec { "ch_mic",         "Channel Mic",         "",    0.0f,  1.0f, 0.0f, false, true,  nullptr },
            ParamSpec { "ch_gain",        "Channel Gain",        "dB", -24.0f, 24.0f, 0.0f, false, false, nullptr },
            ParamSpec { "ch_hpf",         "Channel HPF",         "Hz",  0.0f,  4.0f, 0.0f, false, false,
                        "Off|50 Hz|80 Hz|160 Hz|300 Hz" },
            ParamSpec { "ch_low_freq",    "Channel Low Freq",    "Hz",  0.0f,  4.0f, 0.0f, false, false,
                        "Off|35 Hz|60 Hz|110 Hz|220 Hz" },
            ParamSpec { "ch_low_gain",    "Channel Low Gain",    "dB", -15.0f, 15.0f, 0.0f, false, false, nullptr },
            ParamSpec { "ch_mid_freq",    "Channel Mid Freq",    "Hz",  0.0f,  6.0f, 0.0f, false, false,
                        "Off|360 Hz|700 Hz|1.6 kHz|3.2 kHz|4.8 kHz|7.2 kHz" },
            ParamSpec { "ch_mid_gain",    "Channel Mid Gain",    "dB", -15.0f, 15.0f, 0.0f, false, false, nullptr },
            ParamSpec { "ch_high_gain",   "Channel High Gain",   "dB", -15.0f, 15.0f, 0.0f, false, false, nullptr },
            ParamSpec { "ch_trim",        "Channel Trim",        "dB", -24.0f, 24.0f, 0.0f, false, false, nullptr },
            ParamSpec { "ch_os",          "Channel Oversample",  "",    0.0f,  1.0f, 0.0f, false, true,  nullptr },

            // Dynamics & Sidechain (21..33)
            ParamSpec { "dyn_in",         "Dynamics In",         "",    0.0f,  1.0f, 0.0f, false, true,  nullptr },
            ParamSpec { "lim_thresh",     "Limit Threshold",     "dBr", 0.0f, 22.0f, 0.0f, false, false,
                        "+15.0 dBr|+14.5 dBr|+14.0 dBr|+13.5 dBr|+13.0 dBr|+12.5 dBr|+12.0 dBr|+11.5 dBr|+11.0 dBr|+10.5 dBr|+10.0 dBr|+9.5 dBr|+9.0 dBr|+8.5 dBr|+8.0 dBr|+7.5 dBr|+7.0 dBr|+6.5 dBr|+6.0 dBr|+5.5 dBr|+5.0 dBr|+4.5 dBr|+4.0 dBr" },
            ParamSpec { "lim_recovery",   "Limit Recovery",      "",    0.0f,  5.0f, 1.0f, false, false,
                        "50 ms|100 ms|200 ms|800 ms|Auto1|Auto2" },
            ParamSpec { "comp_thresh",    "Comp Threshold",      "dBr", 0.0f, 15.0f, 0.0f, false, false,
                        "+10 dBr|+8 dBr|+6 dBr|+4 dBr|+2 dBr|0 dBr|-2 dBr|-4 dBr|-6 dBr|-8 dBr|-10 dBr|-12 dBr|-14 dBr|-16 dBr|-18 dBr|-20 dBr" },
            ParamSpec { "comp_recovery",  "Comp Recovery",       "",    0.0f,  5.0f, 1.0f, false, false,
                        "100 ms|400 ms|800 ms|1500 ms|Auto1|Auto2" },
            ParamSpec { "comp_ratio",     "Comp Ratio",          "",    0.0f,  4.0f, 1.0f, false, false,
                        "1.5:1|2:1|3:1|4:1|6:1" },
            ParamSpec { "dyn_mix",        "Dynamics Mix",        "%",   0.0f,  1.0f, 1.0f, false, false, nullptr },
            ParamSpec { "dyn_gain",       "Dynamics Gain",       "dB",  0.0f, 20.0f, 0.0f, false, false, nullptr },
            ParamSpec { "sc_low",         "Sidechain Low",       "dB", -6.0f,  6.0f, 0.0f, false, false, nullptr },
            ParamSpec { "sc_mid",         "Sidechain Mid",       "dB", -6.0f,  6.0f, 0.0f, false, false, nullptr },
            ParamSpec { "sc_high",        "Sidechain High",      "dB", -6.0f,  6.0f, 0.0f, false, false, nullptr },
            ParamSpec { "dyn_ext",        "External Key",        "",    0.0f,  1.0f, 0.0f, false, true,  nullptr },
            ParamSpec { "dyn_os",         "Dynamics Oversample", "",    0.0f,  1.0f, 0.0f, false, true,  nullptr }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrBritie>();
    }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrBritie)
            return {};
        return static_cast<const MrBritie&> (fx).telemetry();
    }

    void clearOverload (Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrBritie)
            return;
        static_cast<MrBritie&> (fx).clearOverloadLatch();
    }
}
