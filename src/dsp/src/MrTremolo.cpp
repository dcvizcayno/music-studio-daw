#include <ms/dsp/MrTremolo.h>

#include "Glide.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace ms::dsp::mrTremolo
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;
        constexpr double kTwoPi = 6.28318530717958647692;
        constexpr double kSqrt2 = 1.41421356237309504880;

        constexpr std::array<double, 11> kSyncBeats {
            0.125,      // 1/32
            1.0 / 6.0,  // 1/16T
            0.25,       // 1/16
            1.0 / 3.0,  // 1/8T
            0.5,        // 1/8
            0.75,       // 1/8.
            1.0,        // 1/4
            2.0,        // 1/2
            4.0,        // 1 bar
            8.0,        // 2 bars
            16.0        // 4 bars
        };

        [[nodiscard]] float sanitize (float x) noexcept
        {
            return std::isfinite (x) ? std::clamp (x, -16.0f, 16.0f) : 0.0f;
        }

        [[nodiscard]] float dbToGain (float db) noexcept
        {
            return std::pow (10.0f, db / 20.0f);
        }

        [[nodiscard]] double wrap01 (double p) noexcept
        {
            p -= std::floor (p);
            return p < 0.0 ? p + 1.0 : p;
        }

        /** Bipolar LFO waveform in [-1, +1] for phase in [0, 1). */
        [[nodiscard]] double evalWave (int shape, double phase) noexcept
        {
            const double p = wrap01 (phase);
            switch (shape)
            {
                case 1: // Triangle (starts at 0, peaks +1 at 0.25, -1 at 0.75)
                {
                    if (p < 0.25) return 4.0 * p;
                    if (p < 0.75) return 2.0 - 4.0 * p;
                    return 4.0 * p - 4.0;
                }
                case 2: // Soft Square (hyperbolic tangent rounded square, zero hard discontinuities)
                {
                    return std::tanh (4.5 * std::sin (kTwoPi * p)) / std::tanh (4.5);
                }
                case 3: // Saw (ramp down +1 to -1 with soft edge wrap)
                {
                    const double raw = 1.0 - 2.0 * p;
                    if (p < 0.02)
                        return -1.0 + 2.0 * (p / 0.02);
                    return raw;
                }
                case 0: // Sine
                default:
                    return std::sin (kTwoPi * p);
            }
        }

        class MrTremolo final : public Effect
        {
        public:
            MrTremolo() : Effect (EffectType::mrTremolo) {}

            void prepare (double sr, int) override
            {
                sampleRate = std::max (8000.0, sr);
                depthGlide.prepare (sampleRate, 5.0f);
                phaseGlide.prepare (sampleRate, 5.0f);
                outputGlide.prepare (sampleRate, 5.0f);
                reset();
            }

            void reset() noexcept override
            {
                lfoPhase = 0.0;
                hasTransportBeat = false;
                transportBeat = 0.0;
                transportPlaying = false;
                smoothGainL = 1.0f;
                smoothGainR = 1.0f;
                smoothPrimed = false;
                depthGlide.reset();
                phaseGlide.reset();
                outputGlide.reset();
                telPhase.store (0.0f, std::memory_order_relaxed);
                telGainL.store (1.0f, std::memory_order_relaxed);
                telGainR.store (1.0f, std::memory_order_relaxed);
                telRateHz.store (param (rateIndex), std::memory_order_relaxed);
                telMode.store (static_cast<int> (std::lround (param (modeIndex))), std::memory_order_relaxed);
            }

            void setTransportBeat (double beat, bool playing) noexcept override
            {
                if (std::isfinite (beat))
                {
                    transportBeat = beat;
                    transportPlaying = playing;
                    hasTransportBeat = true;
                }
            }

            void process (float* left, float* right, int n, const float*, const float*, double bpm) noexcept override
            {
                if (n <= 0 || left == nullptr || right == nullptr)
                    return;

                const int mode = std::clamp (static_cast<int> (std::lround (param (modeIndex))), 0, 1);
                const bool syncOn = param (syncIndex) >= 0.5f;
                const int shape = std::clamp (static_cast<int> (std::lround (param (shapeIndex))), 0, 3);
                const double safeBpm = std::clamp (std::isfinite (bpm) && bpm > 0.0 ? bpm : 120.0, 20.0, 300.0);

                double periodBeats = 0.5;
                double rateHz = static_cast<double> (std::clamp (param (rateIndex), 0.1f, 20.0f));
                if (syncOn)
                {
                    const int choice = std::clamp (static_cast<int> (std::lround (param (syncRateIndex))),
                                                   0, static_cast<int> (kSyncBeats.size()) - 1);
                    periodBeats = kSyncBeats[static_cast<size_t> (choice)];
                    const double periodSec = (60.0 / safeBpm) * periodBeats;
                    rateHz = std::clamp (1.0 / std::max (0.005, periodSec), 0.01, 40.0);

                    // Lock LFO phase exactly to the song beat grid when synced and playing (including after seeks)
                    if (hasTransportBeat && transportPlaying)
                        lfoPhase = wrap01 (transportBeat / periodBeats);
                }

                const float depthTarget = std::clamp (param (depthIndex), 0.0f, 1.0f);
                const float phaseTarget = std::clamp (param (phaseIndex), 0.0f, 180.0f) / 360.0f;
                const float smoothAmt   = std::clamp (param (smoothIndex), 0.0f, 1.0f);
                const float outDb       = std::clamp (param (outputIndex), -12.0f, 12.0f);
                const float outTarget   = std::fabs (outDb) <= 1.0e-5f ? 1.0f : dbToGain (outDb);

                // Smooth time scales from 0.8 ms (crisp) to 22 ms (velvet) so square/saw edges never click
                const double smoothMs = 0.8 + static_cast<double> (smoothAmt) * 21.2;
                const float smoothCoef = static_cast<float> (1.0 - std::exp (-1.0 / std::max (1.0, smoothMs * 0.001 * sampleRate)));

                const double phaseInc = rateHz / sampleRate;
                float lastGL = 1.0f;
                float lastGR = 1.0f;

                for (int i = 0; i < n; ++i)
                {
                    const float inL = sanitize (left[i]);
                    const float inR = sanitize (right[i]);

                    const float depth = depthGlide.next (depthTarget);
                    const float phaseOff = phaseGlide.next (phaseTarget);
                    const float outGain = outputGlide.next (outTarget);

                    float targetGL = 1.0f;
                    float targetGR = 1.0f;

                    if (depth > 1.0e-6f)
                    {
                        if (mode == 0)
                        {
                            // Tremolo: unipolar attenuation [1 - depth, 1] per channel with stereo phase offset
                            const double wL = evalWave (shape, lfoPhase);
                            const double wR = evalWave (shape, lfoPhase + static_cast<double> (phaseOff));
                            const double attenL = 0.5 * (1.0 - wL);   // 0 at wave peak, 1 at wave trough
                            const double attenR = 0.5 * (1.0 - wR);
                            targetGL = static_cast<float> (1.0 - static_cast<double> (depth) * attenL);
                            targetGR = static_cast<float> (1.0 - static_cast<double> (depth) * attenR);
                        }
                        else
                        {
                            // AutoPan: constant-power (-3 dB equal-power) opposite-phase stereo panning.
                            // Normalized to unity at center (gL = gR = 1.0 when pan = 0) and exact constant
                            // stereo power 0.5 * (gL^2 + gR^2) == 1.0 everywhere across [-1, +1].
                            const double w = evalWave (shape, lfoPhase + static_cast<double> (phaseOff));
                            const double pan = std::clamp (w * static_cast<double> (depth), -1.0, 1.0);
                            const double theta = (pan + 1.0) * (kPi * 0.25);   // 0 (hard L) .. pi/4 (center) .. pi/2 (hard R)
                            targetGL = static_cast<float> (std::cos (theta) * kSqrt2);
                            targetGR = static_cast<float> (std::sin (theta) * kSqrt2);
                        }
                    }

                    if (! smoothPrimed)
                    {
                        smoothGainL = targetGL;
                        smoothGainR = targetGR;
                        smoothPrimed = true;
                    }
                    else
                    {
                        smoothGainL += (targetGL - smoothGainL) * smoothCoef;
                        smoothGainR += (targetGR - smoothGainR) * smoothCoef;
                    }

                    // Bit-transparent exact dry identity when Depth = 0% and Output = 0 dB
                    if (depth <= 1.0e-6f && depthTarget <= 1.0e-6f && std::fabs (outGain - 1.0f) <= 1.0e-6f && std::fabs (outTarget - 1.0f) <= 1.0e-6f
                        && std::fabs (smoothGainL - 1.0f) <= 1.0e-6f && std::fabs (smoothGainR - 1.0f) <= 1.0e-6f)
                    {
                        left[i] = inL;
                        right[i] = inR;
                        lastGL = 1.0f;
                        lastGR = 1.0f;
                    }
                    else
                    {
                        lastGL = smoothGainL * outGain;
                        lastGR = smoothGainR * outGain;
                        left[i]  = sanitize (inL * lastGL);
                        right[i] = sanitize (inR * lastGR);
                    }

                    lfoPhase = wrap01 (lfoPhase + phaseInc);
                }

                telPhase.store (static_cast<float> (lfoPhase), std::memory_order_relaxed);
                telGainL.store (lastGL, std::memory_order_relaxed);
                telGainR.store (lastGR, std::memory_order_relaxed);
                telRateHz.store (static_cast<float> (rateHz), std::memory_order_relaxed);
                telMode.store (mode, std::memory_order_relaxed);
            }

            [[nodiscard]] Telemetry telemetry() const noexcept
            {
                Telemetry t;
                t.phase  = telPhase.load (std::memory_order_relaxed);
                t.gainL  = telGainL.load (std::memory_order_relaxed);
                t.gainR  = telGainR.load (std::memory_order_relaxed);
                t.rateHz = telRateHz.load (std::memory_order_relaxed);
                t.mode   = telMode.load (std::memory_order_relaxed);
                return t;
            }

        private:
            double sampleRate = 48000.0;
            double lfoPhase = 0.0;
            double transportBeat = 0.0;
            bool hasTransportBeat = false;
            bool transportPlaying = false;

            float smoothGainL = 1.0f;
            float smoothGainR = 1.0f;
            bool smoothPrimed = false;

            detail::Glide depthGlide {};
            detail::Glide phaseGlide {};
            detail::Glide outputGlide {};

            std::atomic<float> telPhase { 0.0f };
            std::atomic<float> telGainL { 1.0f };
            std::atomic<float> telGainR { 1.0f };
            std::atomic<float> telRateHz { 2.0f };
            std::atomic<int>   telMode { 0 };
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "mode",     "Mode",         "",    0.0f,  1.0f,  0.0f, false, false, "Tremolo|AutoPan" },
            ParamSpec { "sync",     "Tempo sync",   "",    0.0f,  1.0f,  1.0f, false, true },
            ParamSpec { "rate",     "Rate",         "Hz",  0.1f, 20.0f,  2.0f, true },
            ParamSpec { "syncRate", "Sync rate",    "",    0.0f, 10.0f,  4.0f, false, false,
                        "1/32|1/16T|1/16|1/8T|1/8|1/8.|1/4|1/2|1 bar|2 bars|4 bars" },
            ParamSpec { "depth",    "Depth",        "%",   0.0f,  1.0f,  0.70f },
            ParamSpec { "shape",    "Waveform",     "",    0.0f,  3.0f,  0.0f, false, false, "Sine|Triangle|Soft Square|Saw" },
            ParamSpec { "phaseDeg", "Stereo phase", "deg", 0.0f, 180.0f, 0.0f },
            ParamSpec { "smooth",   "Smooth",       "%",   0.0f,  1.0f,  0.20f },
            ParamSpec { "outputDb", "Output",       "dB", -12.0f, 12.0f, 0.0f }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrTremolo>();
    }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrTremolo)
            return {};
        return static_cast<const MrTremolo&> (fx).telemetry();
    }

    double syncChoiceBeats (int choiceIndex) noexcept
    {
        return kSyncBeats[static_cast<size_t> (std::clamp (choiceIndex, 0, static_cast<int> (kSyncBeats.size()) - 1))];
    }
}
