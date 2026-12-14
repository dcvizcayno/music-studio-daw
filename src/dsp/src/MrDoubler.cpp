#include <ms/dsp/MrDoubler.h>

#include "Biquad.h"
#include "Glide.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace ms::dsp::mrDoubler
{
    namespace
    {
        constexpr double twoPi = 2.0 * std::numbers::pi;
        constexpr double windowSeconds = 0.042;     // 42 ms Hann-windowed vocal pitch-shift splice
        constexpr double maxBufferSeconds = 0.140;  // 40 ms base + 42 ms window + drift + margin

        struct CubicDelayLine
        {
            std::vector<float> buf;
            int mask = 0;
            int writePos = 0;

            void allocate (int minSamples)
            {
                int sz = 64;
                while (sz < minSamples)
                    sz <<= 1;
                buf.assign (static_cast<size_t> (sz), 0.0f);
                mask = sz - 1;
                writePos = 0;
            }

            void clear() noexcept
            {
                std::fill (buf.begin(), buf.end(), 0.0f);
                writePos = 0;
            }

            inline void push (float x) noexcept
            {
                buf[static_cast<size_t> (writePos)] = x;
                writePos = (writePos + 1) & mask;
            }

            // Catmull-Rom 4-point cubic fractional read (`delaySamples >= 2.0`).
            [[nodiscard]] inline float readCubic (double delaySamples) const noexcept
            {
                const double maxD = static_cast<double> (mask - 3);
                const double d = std::clamp (delaySamples, 2.0, maxD);
                const int whole = static_cast<int> (d);
                const float f = static_cast<float> (d - static_cast<double> (whole));

                const int i1 = (writePos - whole) & mask;
                const int i0 = (i1 + 1) & mask;
                const int i2 = (i1 - 1) & mask;
                const int i3 = (i1 - 2) & mask;

                const float y0 = buf[static_cast<size_t> (i0)];
                const float y1 = buf[static_cast<size_t> (i1)];
                const float y2 = buf[static_cast<size_t> (i2)];
                const float y3 = buf[static_cast<size_t> (i3)];

                const float c0 = y1;
                const float c1 = 0.5f * (y2 - y0);
                const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
                const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
                return ((c3 * f + c2) * f + c1) * f + c0;
            }
        };

        struct DoublerVoice
        {
            CubicDelayLine delay;
            double pitchPhase = 0.0;
            double lfo1 = 0.0;
            double lfo2 = 0.0;
            double lfo1Rate = 0.23;
            double lfo2Rate = 0.41;
            double initLfo1 = 0.0;
            double initLfo2 = 0.0;
            detail::Glide timeGlide;

            void prepare (double sr, double r1, double r2, double p1, double p2)
            {
                lfo1Rate = r1;
                lfo2Rate = r2;
                initLfo1 = p1;
                initLfo2 = p2;
                delay.allocate (static_cast<int> (std::ceil (maxBufferSeconds * sr)) + 16);
                timeGlide.prepare (sr, 12.0f);
                reset();
            }

            void reset() noexcept
            {
                delay.clear();
                pitchPhase = 0.0;
                lfo1 = initLfo1;
                lfo2 = initLfo2;
                timeGlide.reset();
            }

            inline float tick (float in, double sr, float baseMs, float detuneCents, float driftAmt) noexcept
            {
                delay.push (in);

                // Deterministic multi-sine slow drift (bit-identical across offline renders)
                lfo1 += lfo1Rate / sr;
                if (lfo1 >= 1.0) lfo1 -= 1.0;
                lfo2 += lfo2Rate / sr;
                if (lfo2 >= 1.0) lfo2 -= 1.0;

                const double mod = 0.65 * std::sin (twoPi * lfo1) + 0.35 * std::sin (twoPi * lfo2);
                const float smoothMs = timeGlide.next (baseMs);
                const double baseSmp = std::max (2.0, (static_cast<double> (smoothMs) + mod * 2.2 * static_cast<double> (driftAmt)) * 0.001 * sr);

                const double effCents = static_cast<double> (detuneCents) + mod * 4.5 * static_cast<double> (driftAmt);
                const double ratio = std::pow (2.0, effCents / 1200.0);
                const double winSmp = std::max (64.0, windowSeconds * sr);

                // Advance Hann-windowed dual-tap pitch-shift phase
                pitchPhase += (1.0 - ratio) / winSmp;
                pitchPhase -= std::floor (pitchPhase);

                const double pA = pitchPhase;
                double pB = pitchPhase + 0.5;
                if (pB >= 1.0) pB -= 1.0;

                const float wA = static_cast<float> (0.5 - 0.5 * std::cos (twoPi * pA));
                const float wB = 1.0f - wA;

                const float sA = delay.readCubic (baseSmp + pA * winSmp);
                const float sB = delay.readCubic (baseSmp + pB * winSmp);
                return sA * wA + sB * wB;
            }
        };

        class MrDoublerEffect final : public Effect
        {
        public:
            MrDoublerEffect() : Effect (EffectType::mrDoubler) {}

            void prepare (double sr, int) override
            {
                sampleRate = (std::isfinite (sr) && sr > 0.0) ? sr : 48000.0;
                voiceL.prepare (sampleRate, 0.23, 0.41, 0.17, 0.63);
                voiceR.prepare (sampleRate, 0.29, 0.53, 0.41, 0.89);
                widthGlide.prepare (sampleRate, 8.0f);
                blendGlide.prepare (sampleRate, 8.0f);
                monoGlide.prepare (sampleRate, 5.0f);
                designedHpfHz = -1.0f;
                reset();
            }

            void reset() noexcept override
            {
                voiceL.reset();
                voiceR.reset();
                wetHpfL.clear();
                wetHpfR.clear();
                widthGlide.reset();
                blendGlide.reset();
                monoGlide.reset();
            }

            void process (float* left, float* right, int numSamples,
                          const float*, const float*, double) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0)
                    return;

                const float timeL = std::clamp (param (timeLIndex), 5.0f, 40.0f);
                const float detL  = std::clamp (param (detuneLIndex), -35.0f, 35.0f);
                const float timeR = std::clamp (param (timeRIndex), 5.0f, 40.0f);
                const float detR  = std::clamp (param (detuneRIndex), -35.0f, 35.0f);
                const float drift = std::clamp (param (driftIndex), 0.0f, 1.0f);
                const float hpfHz = std::clamp (param (wetHpfIndex), 20.0f, 600.0f);
                const float targetWidth = std::clamp (param (widthIndex), 0.0f, 2.0f);
                const float targetBlend = std::clamp (param (blendIndex), 0.0f, 1.0f);
                const float targetMono  = param (monoCheckIndex) >= 0.5f ? 1.0f : 0.0f;

                const bool hpfOn = hpfHz > 20.5f;
                if (hpfOn && std::fabs (hpfHz - designedHpfHz) > 0.5f)
                {
                    const double clampedHz = std::clamp (static_cast<double> (hpfHz), 20.0, sampleRate * 0.45);
                    wetHpfL.highPass (sampleRate, clampedHz, 0.7071067811865476);
                    wetHpfR.highPass (sampleRate, clampedHz, 0.7071067811865476);
                    designedHpfHz = hpfHz;
                }
                else if (! hpfOn && designedHpfHz > 0.0f)
                {
                    wetHpfL.clear();
                    wetHpfR.clear();
                    designedHpfHz = -1.0f;
                }

                for (int i = 0; i < numSamples; ++i)
                {
                    const float inL = std::isfinite (left[i]) ? left[i] : 0.0f;
                    const float inR = std::isfinite (right[i]) ? right[i] : 0.0f;

                    // Always feed delay lines so raising Blend mid-phrase never pulls stale audio
                    const float feedL = 0.7f * inL + 0.3f * inR;
                    const float feedR = 0.7f * inR + 0.3f * inL;
                    float wL = voiceL.tick (feedL, sampleRate, timeL, detL, drift);
                    float wR = voiceR.tick (feedR, sampleRate, timeR, detR, drift);

                    if (hpfOn)
                    {
                        wL = wetHpfL.run (wL);
                        wR = wetHpfR.run (wR);
                    }

                    const float width = widthGlide.next (targetWidth);
                    const float blend = blendGlide.next (targetBlend);
                    const float mono  = monoGlide.next (targetMono);

                    if (blend <= 1.0e-6f && mono <= 1.0e-6f)
                    {
                        left[i] = inL;
                        right[i] = inR;
                        continue;
                    }

                    // Wet-only M/S stereo width (dry vocal center stays rock-solid)
                    if (std::fabs (width - 1.0f) > 1.0e-6f)
                    {
                        const float mid  = 0.5f * (wL + wR);
                        const float side = 0.5f * (wL - wR) * width;
                        wL = mid + side;
                        wR = mid - side;
                    }

                    float outL = inL + (wL - inL) * blend;
                    float outR = inR + (wR - inR) * blend;

                    // Click-free mono audition check
                    if (mono > 1.0e-6f)
                    {
                        const float m = 0.5f * (outL + outR);
                        outL = outL + (m - outL) * mono;
                        outR = outR + (m - outR) * mono;
                    }

                    left[i] = outL;
                    right[i] = outR;
                }
            }

        private:
            double sampleRate = 48000.0;
            DoublerVoice voiceL, voiceR;
            detail::Biquad wetHpfL, wetHpfR;
            float designedHpfHz = -1.0f;
            detail::Glide widthGlide, blendGlide, monoGlide;
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "timeL",     "Time L",     "ms",   5.0f,  40.0f,  14.0f, false, false },
            ParamSpec { "detuneL",   "Detune L",   "ct", -35.0f,  35.0f,  -9.0f, false, false },
            ParamSpec { "timeR",     "Time R",     "ms",   5.0f,  40.0f,  22.0f, false, false },
            ParamSpec { "detuneR",   "Detune R",   "ct", -35.0f,  35.0f,  11.0f, false, false },
            ParamSpec { "drift",     "Drift",      "%",    0.0f,   1.0f,   0.35f, false, false },
            ParamSpec { "wetHpf",    "Wet HPF",    "Hz",  20.0f, 600.0f, 180.0f, true,  false },
            ParamSpec { "width",     "Width",      "%",    0.0f,   2.0f,   1.50f, false, false },
            ParamSpec { "blend",     "Blend",      "%",    0.0f,   1.0f,   0.35f, false, false },
            ParamSpec { "monoCheck", "Mono Check", "",     0.0f,   1.0f,   0.0f, false, true  }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrDoublerEffect>();
    }
}
