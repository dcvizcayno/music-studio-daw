#include <ms/dsp/MrBoss.h>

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

namespace ms::dsp::mrBoss
{
    namespace
    {
        constexpr double kTwoPi = 2.0 * std::numbers::pi;
        constexpr int    kLmPoints = 13;   ///< level-match table resolution over DRIVE 0..1

        [[nodiscard]] inline float sanitize (float x) noexcept
        {
            if (! std::isfinite (x))
                return 0.0f;
            if (std::fabs (x) < 1.0e-20f)
                return 0.0f;
            return std::clamp (x, -16.0f, 16.0f);
        }

        [[nodiscard]] inline float dbToGain (float db) noexcept
        {
            return std::pow (10.0f, db * 0.05f);
        }

        /** Linear bounded-slope ramp for click-free binary crossfades. */
        struct LinearRamp
        {
            float value = 0.0f;
            float step  = 1.0f;
            bool  primed = false;

            void prepare (double sr, float ms = 10.0f) noexcept
            {
                step = 1.0f / std::max (1.0f, ms * 0.001f * static_cast<float> (std::max (8000.0, sr)));
                primed = false;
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
                    value += diff > 0.0f ? step : -step;
                return value;
            }
        };

        /** First-order ~15 Hz DC blocker in double precision. */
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
            double r = 0.998, x1 = 0.0, y1 = 0.0;
        };

        // -------------------------------------------------------------------------------------
        // The six voicings. The nonlinear core only ever sees the mid band [bandHpHz, bandLpHz];
        // the tone shaper (low shelf, presence peak, high shelf) fades in with DRIVE.
        struct Voicing
        {
            double bandHpHz, bandLpHz;
            float  gainScale;
            double lowShelfHz, lowShelfDb;
            double peakHz, peakQ, peakDb;
            double highShelfHz, highShelfDb;
        };

        constexpr std::array<Voicing, typeCount> kVoicings {{
            /* EDGY    */ {  900.0, 6500.0, 1.25f,  160.0, -4.0, 3000.0, 0.80, 4.0, 7000.0,  1.0 },
            /* CRUNCHY */ {  450.0, 3600.0, 1.35f,  120.0, -3.0, 1500.0, 0.70, 2.0, 6500.0, -3.0 },
            /* BREAKY  */ {  350.0, 5500.0, 1.00f,  100.0,  1.5, 4000.0, 0.90, 2.5, 8000.0,  0.5 },
            /* SILKY   */ {  600.0, 5200.0, 0.95f,  300.0,  1.0, 2000.0, 0.60, 1.5, 6500.0,  3.5 },
            /* BASSY   */ {  140.0, 1500.0, 1.00f,  120.0,  4.5,  500.0, 0.70, 2.5, 5000.0, -3.5 },
            /* DUSTY   */ {  250.0, 3200.0, 1.00f,  100.0, -3.0,  900.0, 0.70, 2.0, 4500.0, -6.0 }
        }};

        /** Everything that depends on DRIVE, computed once per base-rate sample. */
        struct DriveParams
        {
            float g       = 1.0f;   ///< pre-gain into the shaper (slope-1 shapers divide it back out)
            float amt     = 0.0f;   ///< 0..1 amount of the nonlinear residue added to the signal
            float toneAmt = 0.0f;   ///< 0..1 amount of the type's tone shaper
            float tp      = 0.5f;   ///< BREAKY positive breakup threshold
            float tn      = 0.7f;   ///< BREAKY negative breakup threshold
            float lm      = 1.0f;   ///< level-match gain (calibrated)
        };

        [[nodiscard]] inline DriveParams makeDrive (int type, float drive) noexcept
        {
            const float d = std::clamp (drive, 0.0f, 1.0f);
            DriveParams p;
            const auto& v = kVoicings[static_cast<size_t> (type)];
            p.amt     = std::min (1.0f, d * 6.0f);
            p.toneAmt = 1.0f - (1.0f - d) * (1.0f - d);
            if (type == typeBreaky)
            {
                p.g  = 1.0f + 1.2f * d;
                p.tp = 0.50f - 0.38f * d;
                p.tn = 0.72f - 0.40f * d;
            }
            else
            {
                p.g = v.gainScale * (1.0f + 7.0f * std::pow (d, 1.4f));
            }
            return p;
        }

        // Slope-1 shapers (f(0) = 0, f'(0) = 1) so the mid band stays at unity gain for small signals.
        [[nodiscard]] inline float hardKnee3 (float v) noexcept   { return v / std::cbrt (1.0f + std::fabs (v) * v * v); }
        [[nodiscard]] inline float hardKnee4 (float v) noexcept   { const float v2 = v * v; return v / std::sqrt (std::sqrt (1.0f + v2 * v2)); }
        [[nodiscard]] inline float kneeSide (float u, float t, float r) noexcept
        {
            return u <= t ? u : t + r * std::tanh ((u - t) / r);
        }

        struct ShaperConsts
        {
            float edgyB   = 0.30f, edgyOff = 0.0f, edgyNorm = 1.0f;
            float silkyB  = 0.20f, silkyOff = 0.0f, silkyNorm = 1.0f;
            float bassyB  = 0.08f, bassyOff = 0.0f, bassyNorm = 1.0f;
            float dustyB  = 0.10f, dustyOff = 0.0f, dustyNorm = 1.0f;

            ShaperConsts()
            {
                const float a3 = std::fabs (edgyB);
                edgyOff  = hardKnee3 (edgyB);
                edgyNorm = 1.0f / std::pow (1.0f + a3 * a3 * a3, -4.0f / 3.0f);
                silkyOff  = std::tanh (silkyB);
                silkyNorm = 1.0f / (1.0f - silkyOff * silkyOff);
                bassyOff  = std::tanh (bassyB);
                bassyNorm = 1.0f / (1.0f - bassyOff * bassyOff);
                constexpr float k = static_cast<float> (std::numbers::pi * 0.5);
                dustyOff  = std::atan (k * dustyB) / k;
                dustyNorm = 1.0f / (1.0f / (1.0f + k * dustyB * k * dustyB));
            }
        };

        [[nodiscard]] inline const ShaperConsts& shaperConsts() noexcept
        {
            static const ShaperConsts c;
            return c;
        }

        /** The saturated mid-band sample (before the clean band is subtracted). */
        [[nodiscard]] inline float shape (int type, float b, const DriveParams& p) noexcept
        {
            const auto& c = shaperConsts();
            const float u = b * p.g;
            float s = 0.0f;
            switch (type)
            {
                case typeEdgy:
                    // Asymmetric hard-knee clip: aggressive, odd + even upper-mid grit.
                    s = (hardKnee3 (u + c.edgyB) - c.edgyOff) * c.edgyNorm;
                    break;
                case typeCrunchy:
                    // Symmetric hard knee: dense odd harmonics.
                    s = hardKnee4 (u);
                    break;
                case typeBreaky:
                    // Touch-sensitive: linear below the (drive-dependent) thresholds, asymmetric breakup above.
                    s = u >= 0.0f ? kneeSide (u, p.tp, 0.35f) : -kneeSide (-u, p.tn, 0.50f);
                    break;
                case typeSilky:
                    // Soft biased tanh: even-harmonic tube-like gloss.
                    s = (std::tanh (u + c.silkyB) - c.silkyOff) * c.silkyNorm;
                    break;
                case typeBassy:
                    s = (std::tanh (u + c.bassyB) - c.bassyOff) * c.bassyNorm;
                    break;
                default:
                {
                    constexpr float k = static_cast<float> (std::numbers::pi * 0.5);
                    s = (std::atan (k * (u + c.dustyB)) / k - c.dustyOff) * c.dustyNorm;
                    break;
                }
            }
            return s / p.g;
        }

        /** One mono voicing chain: band split, shaper, tone shaper. */
        struct Chain
        {
            detail::Biquad hp, lp, lowSh, pk, hiSh;
            int type = typeSilky;

            void clear() noexcept { hp.clear(); lp.clear(); lowSh.clear(); pk.clear(); hiSh.clear(); }

            /** Seeds the filter states from another voicing so a crossfade starts from a settled chain instead of silence. */
            void copyStateFrom (const Chain& o) noexcept
            {
                hp.z1 = o.hp.z1; hp.z2 = o.hp.z2;
                lp.z1 = o.lp.z1; lp.z2 = o.lp.z2;
                lowSh.z1 = o.lowSh.z1; lowSh.z2 = o.lowSh.z2;
                pk.z1 = o.pk.z1; pk.z2 = o.pk.z2;
                hiSh.z1 = o.hiSh.z1; hiSh.z2 = o.hiSh.z2;
            }

            void configure (int t, double sr) noexcept
            {
                type = std::clamp (t, 0, typeCount - 1);
                const auto& v = kVoicings[static_cast<size_t> (type)];
                const double nyq = 0.45 * sr;
                hp.highPass (sr, std::min (v.bandHpHz, nyq), 0.7071067811865476);
                lp.lowPass (sr, std::min (v.bandLpHz, nyq), 0.7071067811865476);
                lowSh.lowShelf (sr, std::min (v.lowShelfHz, nyq), v.lowShelfDb);
                pk.peak (sr, std::min (v.peakHz, nyq), v.peakQ, v.peakDb);
                hiSh.highShelf (sr, std::min (v.highShelfHz, nyq), v.highShelfDb);
                clear();
            }

            float run (float x, const DriveParams& p) noexcept
            {
                const float b = lp.run (hp.run (x));
                const float s = shape (type, b, p);
                const float y = x + p.amt * (s - b);
                const float t = hiSh.run (pk.run (lowSh.run (y)));
                float o = (y + p.toneAmt * (t - y)) * p.lm;
                if (! std::isfinite (o))
                {
                    clear();
                    o = 0.0f;
                }
                return o;
            }
        };

        // -------------------------------------------------------------------------------------
        // Level-match calibration: for every voicing and DRIVE point, measure the RMS change of a
        // -12 dBFS three-tone fixture through the full chain and store the reciprocal. Computed once
        // (first prepare), never on the audio thread's hot path.
        using LmTable = std::array<std::array<float, kLmPoints>, typeCount>;

        [[nodiscard]] LmTable buildLevelTable()
        {
            constexpr double sr = 48000.0;
            constexpr int total = 14000, skip = 2000;
            std::vector<float> fixture (static_cast<size_t> (total));
            {
                double peak = 0.0;
                for (int n = 0; n < total; ++n)
                {
                    const double t = n / sr;
                    const double s = std::sin (kTwoPi * 220.0 * t) + 0.8 * std::sin (kTwoPi * 1100.0 * t + 0.7) + 0.6 * std::sin (kTwoPi * 3300.0 * t + 1.9);
                    fixture[static_cast<size_t> (n)] = static_cast<float> (s);
                    peak = std::max (peak, std::fabs (s));
                }
                const float scale = static_cast<float> (0.2512 / peak);   // -12 dBFS peak
                for (auto& v : fixture)
                    v *= scale;
            }

            auto rmsOf = [] (const std::vector<float>& v, int from)
            {
                double mean = 0.0;
                for (size_t i = static_cast<size_t> (from); i < v.size(); ++i)
                    mean += v[i];
                mean /= static_cast<double> (v.size() - static_cast<size_t> (from));
                double acc = 0.0;
                for (size_t i = static_cast<size_t> (from); i < v.size(); ++i)
                    acc += (v[i] - mean) * (v[i] - mean);
                return std::sqrt (acc / static_cast<double> (v.size() - static_cast<size_t> (from)));
            };

            LmTable table {};
            std::vector<float> out (fixture.size());
            const double rmsIn = rmsOf (fixture, skip);
            for (int t = 0; t < typeCount; ++t)
            {
                Chain chain;
                chain.configure (t, sr);
                for (int i = 0; i < kLmPoints; ++i)
                {
                    const float d = static_cast<float> (i) / static_cast<float> (kLmPoints - 1);
                    const auto dp = makeDrive (t, d);
                    chain.clear();
                    for (size_t n = 0; n < fixture.size(); ++n)
                        out[n] = chain.run (fixture[n], dp);
                    const double rmsOut = rmsOf (out, skip);
                    float lm = (i == 0 || rmsOut < 1.0e-9) ? 1.0f : static_cast<float> (rmsIn / rmsOut);
                    table[static_cast<size_t> (t)][static_cast<size_t> (i)] = std::clamp (lm, 0.35f, 2.8f);
                }
            }
            return table;
        }

        [[nodiscard]] const LmTable& levelTable()
        {
            static const LmTable t = buildLevelTable();
            return t;
        }

        [[nodiscard]] inline float levelMatch (int type, float drive) noexcept
        {
            const auto& row = levelTable()[static_cast<size_t> (type)];
            const float pos = std::clamp (drive, 0.0f, 1.0f) * static_cast<float> (kLmPoints - 1);
            const int i0 = std::min (static_cast<int> (pos), kLmPoints - 2);
            const float f = pos - static_cast<float> (i0);
            return row[static_cast<size_t> (i0)] * (1.0f - f) + row[static_cast<size_t> (i0 + 1)] * f;
        }

        // -------------------------------------------------------------------------------------
        struct Lane
        {
            std::array<Chain, 2> ch;
            int type = typeSilky;

            void configure (int t, double procRate) noexcept
            {
                type = std::clamp (t, 0, typeCount - 1);
                for (auto& c : ch)
                    c.configure (type, procRate);
            }
            void clear() noexcept { for (auto& c : ch) c.clear(); }
            void copyStateFrom (const Lane& o) noexcept { for (size_t i = 0; i < ch.size(); ++i) ch[i].copyStateFrom (o.ch[i]); }
        };

        class MrBoss final : public Effect
        {
        public:
            MrBoss() : Effect (EffectType::mrBoss) {}

            void prepare (double sr, int) override
            {
                sampleRate = (std::isfinite (sr) && sr > 0.0) ? std::max (8000.0, sr) : 48000.0;
                (void) levelTable();
                (void) shaperConsts();
                driveGlide.prepare (sampleRate, 18.0f);
                outGlide.prepare (sampleRate, 18.0f);
                mixGlide.prepare (sampleRate, 18.0f);
                powerRamp.prepare (sampleRate, 10.0f);
                fadeTotal = std::max (1, static_cast<int> (std::lround (0.008 * sampleRate)));
                osSwitchTotal = std::max (1, static_cast<int> (std::lround (0.010 * sampleRate)));
                reset();
            }

            void reset() noexcept override
            {
                lastOversample = param (oversample4xIndex) >= 0.5f;
                const double procRate = lastOversample ? sampleRate * 4.0 : sampleRate;
                for (auto& os : oversamplers) os.clear();
                for (auto& d : dcBlock) d.prepare (sampleRate);
                for (auto& d : dryDelay) d.fill (0.0f);
                dryDelayPos = 0;
                driveGlide.reset();
                outGlide.reset();
                mixGlide.reset();
                powerRamp.reset();

                const int t = currentType();
                cur = 0;
                fading = false;
                fadePos = 0;
                lanes[0].configure (t, procRate);
                lanes[1].configure (t, procRate);

                osSwitchLeft = 0;
                osSwitchHold = { 0.0f, 0.0f };
                lastOut = { 0.0f, 0.0f };

                telInRms.store (0.0f, std::memory_order_relaxed);
                telInPeak.store (0.0f, std::memory_order_relaxed);
                telOutRms.store (0.0f, std::memory_order_relaxed);
                telOutPeak.store (0.0f, std::memory_order_relaxed);
                telActivity.store (0.0f, std::memory_order_relaxed);
                telType.store (t, std::memory_order_relaxed);
                telOversample.store (lastOversample, std::memory_order_relaxed);
                telActive.store (param (activeIndex) >= 0.5f, std::memory_order_relaxed);
            }

            int latencySamples() const noexcept override
            {
                return param (oversample4xIndex) >= 0.5f ? detail::Oversampler4::latency : 0;
            }

            void process (float* left, float* right, int numSamples,
                          const float*, const float*, double) noexcept override
            {
                if (numSamples <= 0 || left == nullptr || right == nullptr)
                    return;

                const bool useOs = param (oversample4xIndex) >= 0.5f;
                if (useOs != lastOversample)
                {
                    lastOversample = useOs;
                    const double procRate = useOs ? sampleRate * 4.0 : sampleRate;
                    for (auto& os : oversamplers) os.clear();
                    for (auto& d : dryDelay) d.fill (0.0f);
                    dryDelayPos = 0;
                    const int curType = lanes[static_cast<size_t> (cur)].type;
                    lanes[static_cast<size_t> (cur)].configure (curType, procRate);
                    lanes[static_cast<size_t> (1 - cur)].configure (lanes[static_cast<size_t> (1 - cur)].type, procRate);
                    osSwitchLeft = osSwitchTotal;
                    osSwitchHold = lastOut;
                }

                // Voicing change: fade between two lanes over ~8 ms.
                const int targetType = currentType();
                {
                    const int other = 1 - cur;
                    const double procRate = useOs ? sampleRate * 4.0 : sampleRate;
                    if (! fading)
                    {
                        if (lanes[static_cast<size_t> (cur)].type != targetType)
                        {
                            lanes[static_cast<size_t> (other)].configure (targetType, procRate);
                            lanes[static_cast<size_t> (other)].copyStateFrom (lanes[static_cast<size_t> (cur)]);
                            fading = true;
                            fadePos = 0;
                        }
                    }
                    else if (lanes[static_cast<size_t> (other)].type != targetType)
                    {
                        lanes[static_cast<size_t> (other)].configure (targetType, procRate);
                        lanes[static_cast<size_t> (other)].copyStateFrom (lanes[static_cast<size_t> (cur)]);
                        fadePos = 0;
                    }
                }

                const float driveTarget = std::clamp (param (driveIndex), 0.0f, 1.0f);
                const float outDb       = std::clamp (param (outDbIndex), -15.0f, 15.0f);
                const float outTarget   = std::fabs (outDb) <= 1.0e-5f ? 1.0f : dbToGain (outDb);
                const float mixTarget   = std::clamp (param (mixIndex), 0.0f, 1.0f);
                const float powerTarget = param (activeIndex) >= 0.5f ? 1.0f : 0.0f;

                double sumInSq = 0.0, sumOutSq = 0.0, sumDeltaSq = 0.0, sumDrySq = 0.0;
                float peakIn = 0.0f, peakOut = 0.0f;

                for (int i = 0; i < numSamples; ++i)
                {
                    const float inL = sanitize (left[i]);
                    const float inR = sanitize (right[i]);

                    const float delayedL = dryDelay[0][static_cast<size_t> (dryDelayPos)];
                    const float delayedR = dryDelay[1][static_cast<size_t> (dryDelayPos)];
                    dryDelay[0][static_cast<size_t> (dryDelayPos)] = inL;
                    dryDelay[1][static_cast<size_t> (dryDelayPos)] = inR;
                    if (++dryDelayPos >= detail::Oversampler4::latency)
                        dryDelayPos = 0;
                    const float dryL = useOs ? delayedL : inL;
                    const float dryR = useOs ? delayedR : inR;

                    const float drive  = driveGlide.next (driveTarget);
                    const float outG   = outGlide.next (outTarget);
                    const float mix    = mixGlide.next (mixTarget);
                    const float power  = powerRamp.next (powerTarget);

                    auto& laneA = lanes[static_cast<size_t> (cur)];
                    auto& laneB = lanes[static_cast<size_t> (1 - cur)];
                    DriveParams dpA = makeDrive (laneA.type, drive);
                    dpA.lm = levelMatch (laneA.type, drive);
                    DriveParams dpB;
                    float w = 0.0f;
                    if (fading)
                    {
                        dpB = makeDrive (laneB.type, drive);
                        dpB.lm = levelMatch (laneB.type, drive);
                        const float t = static_cast<float> (fadePos) / static_cast<float> (fadeTotal);
                        w = 0.5f - 0.5f * std::cos (static_cast<float> (std::numbers::pi) * std::min (1.0f, t));
                    }

                    float wetL, wetR;
                    if (useOs)
                    {
                        float upL[4] {}, upR[4] {};
                        oversamplers[0].upsample (inL, upL);
                        oversamplers[1].upsample (inR, upR);
                        for (int k = 0; k < 4; ++k)
                        {
                            float aL = laneA.ch[0].run (upL[k], dpA);
                            float aR = laneA.ch[1].run (upR[k], dpA);
                            if (fading)
                            {
                                const float bL = laneB.ch[0].run (upL[k], dpB);
                                const float bR = laneB.ch[1].run (upR[k], dpB);
                                aL += w * (bL - aL);
                                aR += w * (bR - aR);
                            }
                            upL[k] = aL;
                            upR[k] = aR;
                        }
                        wetL = oversamplers[0].downsample (upL);
                        wetR = oversamplers[1].downsample (upR);
                    }
                    else
                    {
                        wetL = laneA.ch[0].run (inL, dpA);
                        wetR = laneA.ch[1].run (inR, dpA);
                        if (fading)
                        {
                            wetL += w * (laneB.ch[0].run (inL, dpB) - wetL);
                            wetR += w * (laneB.ch[1].run (inR, dpB) - wetR);
                        }
                    }

                    if (fading && ++fadePos >= fadeTotal)
                    {
                        cur = 1 - cur;
                        fading = false;
                        fadePos = 0;
                    }

                    // DC blocker on the processing residue only: whatever the shapers add is cleaned, while a clean
                    // (DRIVE 0) signal stays bit-aligned with the PDC-delayed dry path.
                    wetL = dryL + dcBlock[0].run (wetL - dryL);
                    wetR = dryR + dcBlock[1].run (wetR - dryR);

                    float outL = dryL, outR = dryR;
                    if (power > 1.0e-6f || powerTarget > 1.0e-6f)
                    {
                        const float mixedL = (dryL * (1.0f - mix) + wetL * mix) * outG;
                        const float mixedR = (dryR * (1.0f - mix) + wetR * mix) * outG;
                        outL = dryL * (1.0f - power) + mixedL * power;
                        outR = dryR * (1.0f - power) + mixedR * power;

                        const double dl = static_cast<double> (wetL - dryL), dr = static_cast<double> (wetR - dryR);
                        sumDeltaSq += (dl * dl + dr * dr) * static_cast<double> (power);
                    }
                    sumDrySq += static_cast<double> (dryL) * dryL + static_cast<double> (dryR) * dryR;

                    if (osSwitchLeft > 0)
                    {
                        const float t = 1.0f - static_cast<float> (osSwitchLeft) / static_cast<float> (osSwitchTotal);
                        outL = osSwitchHold[0] * (1.0f - t) + outL * t;
                        outR = osSwitchHold[1] * (1.0f - t) + outR * t;
                        --osSwitchLeft;
                    }

                    outL = sanitize (outL);
                    outR = sanitize (outR);
                    lastOut = { outL, outR };
                    left[i]  = outL;
                    right[i] = outR;

                    sumInSq  += static_cast<double> (inL) * inL + static_cast<double> (inR) * inR;
                    sumOutSq += static_cast<double> (outL) * outL + static_cast<double> (outR) * outR;
                    peakIn   = std::max ({ peakIn, std::fabs (inL), std::fabs (inR) });
                    peakOut  = std::max ({ peakOut, std::fabs (outL), std::fabs (outR) });
                }

                const double n2 = 2.0 * static_cast<double> (numSamples);
                telInRms.store (static_cast<float> (std::sqrt (sumInSq / n2)), std::memory_order_relaxed);
                telInPeak.store (peakIn, std::memory_order_relaxed);
                telOutRms.store (static_cast<float> (std::sqrt (sumOutSq / n2)), std::memory_order_relaxed);
                telOutPeak.store (peakOut, std::memory_order_relaxed);
                float activity = 0.0f;
                if (sumDrySq > 1.0e-12)
                    activity = std::clamp (static_cast<float> (std::sqrt (sumDeltaSq / sumDrySq)) * 1.8f, 0.0f, 1.0f);
                telActivity.store (activity, std::memory_order_relaxed);
                telType.store (lanes[static_cast<size_t> (fading ? 1 - cur : cur)].type, std::memory_order_relaxed);
                telOversample.store (useOs, std::memory_order_relaxed);
                telActive.store (powerTarget > 0.5f, std::memory_order_relaxed);
            }

            [[nodiscard]] Telemetry telemetry() const noexcept
            {
                Telemetry t;
                t.inputRms      = telInRms.load (std::memory_order_relaxed);
                t.inputPeak     = telInPeak.load (std::memory_order_relaxed);
                t.outputRms     = telOutRms.load (std::memory_order_relaxed);
                t.outputPeak    = telOutPeak.load (std::memory_order_relaxed);
                t.driveActivity = telActivity.load (std::memory_order_relaxed);
                t.type          = telType.load (std::memory_order_relaxed);
                t.oversample4x  = telOversample.load (std::memory_order_relaxed);
                t.active        = telActive.load (std::memory_order_relaxed);
                return t;
            }

        private:
            [[nodiscard]] int currentType() const noexcept
            {
                const float v = param (typeIndex);
                return std::clamp (std::isfinite (v) ? static_cast<int> (std::lround (v)) : 3, 0, typeCount - 1);
            }

            double sampleRate     = 48000.0;
            bool   lastOversample = true;

            std::array<Lane, 2> lanes {};
            int cur = 0;
            bool fading = false;
            int fadePos = 0, fadeTotal = 384;

            std::array<detail::Oversampler4, 2> oversamplers {};
            std::array<DcBlocker, 2> dcBlock {};
            std::array<std::array<float, detail::Oversampler4::latency>, 2> dryDelay {};
            int dryDelayPos = 0;

            detail::Glide driveGlide {}, outGlide {}, mixGlide {};
            LinearRamp powerRamp {};

            int osSwitchTotal = 480, osSwitchLeft = 0;
            std::array<float, 2> osSwitchHold { 0.0f, 0.0f };
            std::array<float, 2> lastOut { 0.0f, 0.0f };

            std::atomic<float> telInRms { 0.0f }, telInPeak { 0.0f }, telOutRms { 0.0f }, telOutPeak { 0.0f }, telActivity { 0.0f };
            std::atomic<int>   telType { 3 };
            std::atomic<bool>  telOversample { true }, telActive { true };
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "type",          "Type",  "",    0.0f,   5.0f,  3.0f,  false, false, "EDGY|CRUNCHY|BREAKY|SILKY|BASSY|DUSTY" },
            ParamSpec { "drive",         "Drive", "%",   0.0f,   1.0f,  0.30f, false, false, nullptr },
            ParamSpec { "mix",           "Mix",   "%",   0.0f,   1.0f,  1.0f,  false, false, nullptr },
            ParamSpec { "out_db",        "Out",   "dB", -15.0f, 15.0f,  0.0f,  false, false, nullptr },
            ParamSpec { "oversample_4x", "4x OS", "",    0.0f,   1.0f,  1.0f,  false, true,  "Off|On" },
            ParamSpec { "active",        "Active", "",   0.0f,   1.0f,  1.0f,  false, true,  "Bypass|Active" }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrBoss>();
    }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrBoss)
            return {};
        return static_cast<const MrBoss&> (fx).telemetry();
    }
}
