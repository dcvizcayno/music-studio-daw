#include <ms/dsp/MrFlanger.h>

#include "Glide.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ms::dsp::mrFlanger
{
    namespace
    {
        constexpr double twoPi = 6.28318530717958647692;
        constexpr double minDelayMs = 0.15;
        constexpr double maxDelayMs = 24.0;

        constexpr std::array<double, 10> kSyncBeats {
            0.25,       // 1/16
            1.0 / 3.0,  // 1/8T
            0.5,        // 1/8
            0.75,       // 1/8.
            1.0,        // 1/4
            2.0,        // 1/2
            4.0,        // 1 bar
            8.0,        // 2 bars
            16.0,       // 4 bars
            32.0        // 8 bars
        };

        [[nodiscard]] float sanitize (float x) noexcept
        {
            return std::isfinite (x) ? std::clamp (x, -16.0f, 16.0f) : 0.0f;
        }

        [[nodiscard]] uint32_t nextPowerOfTwo (uint32_t v) noexcept
        {
            uint32_t p = 1;
            while (p < v && p < (1u << 20))
                p <<= 1u;
            return p;
        }

        /** Power-of-two ring buffer with 4-point Catmull-Rom cubic fractional reads. */
        struct CubicDelayLine
        {
            void allocate (int minSamples)
            {
                const auto size = nextPowerOfTwo (static_cast<uint32_t> (std::max (64, minSamples + 8)));
                buf.assign (size, 0.0f);
                mask = size - 1u;
                writePos = 0u;
            }

            void clear() noexcept
            {
                std::fill (buf.begin(), buf.end(), 0.0f);
                writePos = 0u;
            }

            void push (float sample) noexcept
            {
                buf[writePos] = sample;
                writePos = (writePos + 1u) & mask;
            }

            /** Read sample `delaySamples` before the most recently pushed sample (>= 1.0). */
            [[nodiscard]] float read (double delaySamples) const noexcept
            {
                if (buf.empty())
                    return 0.0f;
                const double maxD = static_cast<double> (mask - 4u);
                const double d = std::clamp (delaySamples, 1.0, maxD);
                const double readIdx = static_cast<double> (writePos) - 1.0 - d;
                const auto i1 = static_cast<int64_t> (std::floor (readIdx));
                const float frac = static_cast<float> (readIdx - static_cast<double> (i1));

                const auto at = [this] (int64_t idx) noexcept -> float
                {
                    return buf[static_cast<uint32_t> (idx) & mask];
                };

                const float ym1 = at (i1 - 1);
                const float y0  = at (i1);
                const float y1  = at (i1 + 1);
                const float y2  = at (i1 + 2);

                // Catmull-Rom cubic interpolation
                const float c0 = y0;
                const float c1 = 0.5f * (y1 - ym1);
                const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
                const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
                return ((c3 * frac + c2) * frac + c1) * frac + c0;
            }

            std::vector<float> buf;
            uint32_t mask = 0u;
            uint32_t writePos = 0u;
        };

        /** One-pole 15 Hz DC blocker for the feedback loop. */
        struct DcBlocker
        {
            void prepare (double sr) noexcept
            {
                const double fc = 15.0;
                r = static_cast<float> (std::clamp (1.0 - (twoPi * fc / std::max (8000.0, sr)), 0.90, 0.9995));
                reset();
            }

            void reset() noexcept { x1 = 0.0f; y1 = 0.0f; }

            float run (float x) noexcept
            {
                const float y = x - x1 + r * y1;
                x1 = x;
                y1 = std::isfinite (y) ? y : 0.0f;
                return y1;
            }

            float r = 0.998f;
            float x1 = 0.0f;
            float y1 = 0.0f;
        };

        class MrFlanger final : public Effect
        {
        public:
            MrFlanger() : Effect (EffectType::mrFlanger) {}

            void prepare (double sr, int) override
            {
                sampleRate = std::max (8000.0, sr);
                const int maxDelaySamples = static_cast<int> (std::ceil ((maxDelayMs + 4.0) * 0.001 * sampleRate)) + 16;
                for (auto& d : lines)
                    d.allocate (maxDelaySamples);
                for (auto& dc : fbDc)
                    dc.prepare (sampleRate);

                depthGlide.prepare (sampleRate, 5.0f);
                delayGlide.prepare (sampleRate, 8.0f);
                fbGlide.prepare (sampleRate, 5.0f);
                phaseGlide.prepare (sampleRate, 5.0f);
                mixGlide.prepare (sampleRate, 5.0f);
                reset();
            }

            void reset() noexcept override
            {
                for (auto& d : lines)
                    d.clear();
                for (auto& dc : fbDc)
                    dc.reset();
                fbState = { 0.0f, 0.0f };
                lfoPhase = 0.0;
                depthGlide.reset();
                delayGlide.reset();
                fbGlide.reset();
                phaseGlide.reset();
                mixGlide.reset();
                telPhaseL.store (0.0f, std::memory_order_relaxed);
                telPhaseR.store (0.25f, std::memory_order_relaxed);
                telDelayL.store (param (delayIndex), std::memory_order_relaxed);
                telDelayR.store (param (delayIndex), std::memory_order_relaxed);
                telRateHz.store (param (rateIndex), std::memory_order_relaxed);
            }

            void process (float* left, float* right, int n, const float*, const float*, double bpm) noexcept override
            {
                if (n <= 0 || left == nullptr || right == nullptr)
                    return;

                const bool syncOn = param (syncIndex) >= 0.5f;
                const double safeBpm = std::clamp (std::isfinite (bpm) && bpm > 0.0 ? bpm : 120.0, 20.0, 300.0);
                double rateHz = static_cast<double> (std::clamp (param (rateIndex), 0.02f, 8.0f));
                if (syncOn)
                {
                    const int choice = std::clamp (static_cast<int> (std::lround (param (syncRateIndex))), 0, static_cast<int> (kSyncBeats.size()) - 1);
                    const double periodSec = (60.0 / safeBpm) * kSyncBeats[static_cast<size_t> (choice)];
                    rateHz = std::clamp (1.0 / std::max (0.01, periodSec), 0.01, 20.0);
                }

                const float depthTarget = std::clamp (param (depthIndex), 0.0f, 1.0f);
                const float delayTarget = std::clamp (param (delayIndex), 0.3f, 12.0f);
                const float fbTarget    = std::clamp (param (feedbackIndex), -0.95f, 0.95f);
                const float phaseTarget = std::clamp (param (phaseIndex), 0.0f, 180.0f) / 360.0f;
                const float mixTarget   = std::clamp (param (mixIndex), 0.0f, 1.0f);

                const double phaseInc = rateHz / sampleRate;
                const double msToSamples = sampleRate * 0.001;

                double lastDelayMsL = delayTarget;
                double lastDelayMsR = delayTarget;
                double lastPhaseR = lfoPhase + phaseTarget;

                for (int i = 0; i < n; ++i)
                {
                    const float inL = sanitize (left[i]);
                    const float inR = sanitize (right[i]);

                    const float depth = depthGlide.next (depthTarget);
                    const float baseMs = delayGlide.next (delayTarget);
                    const float fb = fbGlide.next (fbTarget);
                    const float phaseOff = phaseGlide.next (phaseTarget);
                    const float mix = mixGlide.next (mixTarget);

                    const double pL = lfoPhase;
                    double pR = lfoPhase + static_cast<double> (phaseOff);
                    if (pR >= 1.0)
                        pR -= 1.0;

                    // Sine modulation centered on baseMs, clamped cleanly to [0.15 ms, 20.0 ms]
                    const double sweepSpanMs = std::min (static_cast<double> (baseMs) - minDelayMs, 8.0);
                    const double lfoL = std::sin (twoPi * pL);
                    const double lfoR = std::sin (twoPi * pR);

                    const double dMsL = std::clamp (static_cast<double> (baseMs) + lfoL * static_cast<double> (depth) * sweepSpanMs,
                                                    minDelayMs, maxDelayMs - 2.0);
                    const double dMsR = std::clamp (static_cast<double> (baseMs) + lfoR * static_cast<double> (depth) * sweepSpanMs,
                                                    minDelayMs, maxDelayMs - 2.0);

                    const float delL = lines[0].read (dMsL * msToSamples);
                    const float delR = lines[1].read (dMsR * msToSamples);

                    // Bounded soft-saturated bipolar feedback with 15 Hz DC blocker
                    const float feedL = 2.0f * std::tanh (0.5f * fbDc[0].run (inL + fb * delL));
                    const float feedR = 2.0f * std::tanh (0.5f * fbDc[1].run (inR + fb * delR));

                    lines[0].push (sanitize (feedL));
                    lines[1].push (sanitize (feedR));

                    // Advance deterministic LFO phase
                    lfoPhase += phaseInc;
                    if (lfoPhase >= 1.0)
                        lfoPhase -= std::floor (lfoPhase);

                    // Exact dry identity when Mix = 0% (and glide settled)
                    if (mix <= 1.0e-6f && mixTarget <= 1.0e-6f)
                    {
                        left[i] = inL;
                        right[i] = inR;
                    }
                    else
                    {
                        const float dryGain = 1.0f - 0.5f * mix;
                        const float wetGain = 0.5f * mix;
                        // At mix = 1.0, output is 100% wet (for parallel/return use); at mix = 0.5, 50/50 comb sum.
                        const float outL = mix >= 0.9999f ? delL : (inL * (1.0f - mix) + (inL + delL) * (0.5f * mix) * 2.0f * 0.5f);
                        const float outR = mix >= 0.9999f ? delR : (inR * (1.0f - mix) + (inR + delR) * (0.5f * mix) * 2.0f * 0.5f);
                        (void) dryGain;
                        (void) wetGain;
                        left[i] = sanitize (outL);
                        right[i] = sanitize (outR);
                    }

                    lastDelayMsL = dMsL;
                    lastDelayMsR = dMsR;
                    lastPhaseR = pR;
                }

                telPhaseL.store (static_cast<float> (lfoPhase), std::memory_order_relaxed);
                telPhaseR.store (static_cast<float> (lastPhaseR), std::memory_order_relaxed);
                telDelayL.store (static_cast<float> (lastDelayMsL), std::memory_order_relaxed);
                telDelayR.store (static_cast<float> (lastDelayMsR), std::memory_order_relaxed);
                telRateHz.store (static_cast<float> (rateHz), std::memory_order_relaxed);
            }

            [[nodiscard]] Telemetry telemetry() const noexcept
            {
                Telemetry t;
                t.phaseL   = telPhaseL.load (std::memory_order_relaxed);
                t.phaseR   = telPhaseR.load (std::memory_order_relaxed);
                t.delayMsL = telDelayL.load (std::memory_order_relaxed);
                t.delayMsR = telDelayR.load (std::memory_order_relaxed);
                t.rateHz   = telRateHz.load (std::memory_order_relaxed);
                return t;
            }

        private:
            double sampleRate = 48000.0;
            double lfoPhase = 0.0;
            std::array<CubicDelayLine, 2> lines {};
            std::array<DcBlocker, 2> fbDc {};
            std::array<float, 2> fbState { 0.0f, 0.0f };

            detail::Glide depthGlide {};
            detail::Glide delayGlide {};
            detail::Glide fbGlide {};
            detail::Glide phaseGlide {};
            detail::Glide mixGlide {};

            std::atomic<float> telPhaseL { 0.0f };
            std::atomic<float> telPhaseR { 0.25f };
            std::atomic<float> telDelayL { 2.4f };
            std::atomic<float> telDelayR { 2.4f };
            std::atomic<float> telRateHz { 0.35f };
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "rate",     "Rate",         "Hz",  0.02f,  8.0f,   0.35f, true  },
            ParamSpec { "sync",     "Tempo sync",   "",    0.0f,   1.0f,   0.0f,  false, true },
            ParamSpec { "syncRate", "Sync rate",    "",    0.0f,   9.0f,   6.0f,  false, false,
                        "1/16|1/8T|1/8|1/8.|1/4|1/2|1 bar|2 bars|4 bars|8 bars" },
            ParamSpec { "depth",    "Depth",        "%",   0.0f,   1.0f,   0.65f },
            ParamSpec { "delayMs",  "Delay",        "ms",  0.3f,   12.0f,  2.4f,  true  },
            ParamSpec { "feedback", "Feedback",     "%",  -0.95f,  0.95f,  0.45f },
            ParamSpec { "phaseDeg", "Stereo phase", "deg", 0.0f,   180.0f, 90.0f },
            ParamSpec { "mix",      "Mix",          "%",   0.0f,   1.0f,   0.50f }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrFlanger>();
    }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrFlanger)
            return {};
        return static_cast<const MrFlanger&> (fx).telemetry();
    }

    double syncChoiceBeats (int choiceIndex) noexcept
    {
        return kSyncBeats[static_cast<size_t> (std::clamp (choiceIndex, 0, static_cast<int> (kSyncBeats.size()) - 1))];
    }
}
