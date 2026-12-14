#include <ms/dsp/MrAutoPitch.h>
#include <ms/dsp/PitchDetector.h>

#include "Glide.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <numbers>
#include <vector>

namespace ms::dsp::mrAutoPitch
{
    namespace
    {
        constexpr double twoPi = 2.0 * std::numbers::pi;
        constexpr int analysisHopSamples = 256;

        constexpr std::array<std::uint16_t, 5> baseScaleMasks {
            0b111111111111u,   // 0: Chromatic (all 12)
            0b101010110101u,   // 1: Major       (0,2,4,5,7,9,11)
            0b010110101101u,   // 2: Minor       (0,2,3,5,7,8,10)
            0b001010010101u,   // 3: Pent Major  (0,2,4,7,9)
            0b010010101001u    // 4: Pent Minor  (0,3,5,7,10)
        };

        struct RingBuf
        {
            std::vector<float> data;
            int mask = 0;
            int writePos = 0;

            void allocate (int minSize)
            {
                int sz = 256;
                while (sz < minSize)
                    sz <<= 1;
                data.assign (static_cast<size_t> (sz), 0.0f);
                mask = sz - 1;
                writePos = 0;
            }

            void clear() noexcept
            {
                std::fill (data.begin(), data.end(), 0.0f);
                writePos = 0;
            }

            inline void push (float x) noexcept
            {
                data[static_cast<size_t> (writePos)] = x;
                writePos = (writePos + 1) & mask;
            }

            [[nodiscard]] inline float readExact (int delaySamples) const noexcept
            {
                const int idx = (writePos - 1 - delaySamples) & mask;
                return data[static_cast<size_t> (idx)];
            }

            // 4-point Catmull-Rom cubic fractional read (`delaySamples >= 2.0`).
            [[nodiscard]] inline float readCubic (double delaySamples) const noexcept
            {
                const double maxD = static_cast<double> (mask - 3);
                const double d = std::clamp (delaySamples, 2.0, maxD);
                const int whole = static_cast<int> (d);
                const float f = static_cast<float> (d - static_cast<double> (whole));

                const int i1 = (writePos - 1 - whole) & mask;
                const int i0 = (i1 + 1) & mask;
                const int i2 = (i1 - 1) & mask;
                const int i3 = (i1 - 2) & mask;

                const float y0 = data[static_cast<size_t> (i0)];
                const float y1 = data[static_cast<size_t> (i1)];
                const float y2 = data[static_cast<size_t> (i2)];
                const float y3 = data[static_cast<size_t> (i3)];

                const float c0 = y1;
                const float c1 = 0.5f * (y2 - y0);
                const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
                const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
                return ((c3 * f + c2) * f + c1) * f + c0;
            }

            void copyNewest (float* dest, int count) const noexcept
            {
                int pos = (writePos - count) & mask;
                for (int i = 0; i < count; ++i)
                {
                    dest[i] = data[static_cast<size_t> (pos)];
                    pos = (pos + 1) & mask;
                }
            }
        };

        class MrAutoPitchEffect final : public Effect
        {
        public:
            MrAutoPitchEffect() : Effect (EffectType::mrAutoPitch) {}

            [[nodiscard]] int latencySamples() const noexcept override
            {
                return reportedLatencySamples;
            }

            void prepare (double sr, int) override
            {
                sampleRate = (std::isfinite (sr) && sr >= 22050.0) ? sr : 48000.0;
                // Vocal fundamental tracking down to 65 Hz (C2) -> compact 2048-smp window @ 48 kHz
                detector.prepare (sampleRate, 65.0);
                const int win = detector.windowSize();
                analysisFrame.assign (static_cast<size_t> (win), 0.0f);

                const int ringNeeded = std::max (win + 512, reportedLatencySamples * 4 + 512);
                bufL.allocate (ringNeeded);
                bufR.allocate (ringNeeded);
                bufMono.allocate (ringNeeded);
                wetMixGlide.prepare (sampleRate, 5.0f);
                reset();
            }

            void reset() noexcept override
            {
                bufL.clear();
                bufR.clear();
                bufMono.clear();
                std::fill (analysisFrame.begin(), analysisFrame.end(), 0.0f);
                wetMixGlide.reset();
                samplesSinceHop = 0;
                totalSamples = 0;
                pitchPhase = 0.0;
                grainWinSamples = 480.0;
                currentShiftCents = 0.0f;
                wantedShiftCents = 0.0f;
                lastTargetMidi = -1;
                transitionHoldSamples = 0;
                voicedState = false;
                lastConfidence = 0.0f;
                lastDetectedMidi = -1.0f;
                publishTelemetry();
            }

            void process (float* left, float* right, int numSamples,
                          const float*, const float*, double) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0)
                    return;
                if (analysisFrame.empty())
                    return;

                const int keyRoot = std::clamp (static_cast<int> (std::lround (param (keyIndex))), 0, 11);
                const int scaleCh = std::clamp (static_cast<int> (std::lround (param (scaleIndex))), 0, 5);
                std::uint16_t mask = 0;
                if (scaleCh == 5)
                {
                    for (int n = 0; n < 12; ++n)
                        if (param (noteBaseIndex + n) >= 0.5f)
                            mask |= static_cast<std::uint16_t> (1u << n);
                }
                else
                    mask = scaleMask (keyRoot, scaleCh);
                if (mask == 0)
                    mask = 0b111111111111u;   // safety fallback: chromatic if user turned all 12 off

                const float retuneMs    = std::clamp (param (retuneMsIndex), 0.0f, 250.0f);
                const float strength    = std::clamp (param (strengthIndex), 0.0f, 1.0f);
                const float tolerance   = std::clamp (param (toleranceIndex), 0.0f, 50.0f);
                const float smoothAmt   = std::clamp (param (smoothIndex), 0.0f, 1.0f);
                const float voicingGate = std::clamp (param (voicingGateIndex), 0.2f, 0.9f);
                const double refHz      = std::clamp (static_cast<double> (param (refHzIndex)), 430.0, 450.0);

                const int winLen = static_cast<int> (analysisFrame.size());
                constexpr double L = static_cast<double> (reportedLatencySamples);

                for (int i = 0; i < numSamples; ++i)
                {
                    const float inL = std::isfinite (left[i]) ? left[i] : 0.0f;
                    const float inR = std::isfinite (right[i]) ? right[i] : 0.0f;

                    bufL.push (inL);
                    bufR.push (inR);
                    bufMono.push (0.5f * (inL + inR));
                    ++totalSamples;
                    ++samplesSinceHop;

                    if (samplesSinceHop >= analysisHopSamples && totalSamples >= winLen)
                    {
                        samplesSinceHop = 0;
                        bufMono.copyNewest (analysisFrame.data(), winLen);
                        double freqHz = 0.0;
                        float conf = 0.0f;
                        float rmsDb = -120.0f;
                        const bool ok = detector.analyzeRaw (analysisFrame.data(), winLen, freqHz, conf, rmsDb);
                        lastConfidence = ok ? conf : 0.0f;

                        if (ok && conf >= voicingGate && freqHz >= 65.0 && freqHz <= 1400.0)
                        {
                            const double midiFloat = 69.0 + 12.0 * std::log2 (freqHz / refHz);
                            lastDetectedMidi = static_cast<float> (midiFloat);
                            voicedState = true;

                            // Find nearest allowed MIDI note with +/-8 ct hysteresis to prevent boundary chatter
                            int bestMidi = static_cast<int> (std::lround (midiFloat));
                            double bestCost = 1.0e9;
                            const int center = static_cast<int> (std::floor (midiFloat));
                            for (int m = center - 12; m <= center + 12; ++m)
                            {
                                const int pc = ((m % 12) + 12) % 12;
                                if ((mask & static_cast<std::uint16_t> (1u << pc)) == 0)
                                    continue;
                                double dist = std::fabs (static_cast<double> (m) - midiFloat);
                                if (m == lastTargetMidi)
                                    dist = std::max (0.0, dist - 0.08);   // 8-cent hysteresis
                                if (dist < bestCost)
                                {
                                    bestCost = dist;
                                    bestMidi = m;
                                }
                            }

                            if (lastTargetMidi >= 0 && bestMidi != lastTargetMidi)
                                transitionHoldSamples = static_cast<int> (0.060 * sampleRate);
                            lastTargetMidi = bestMidi;

                            const double errCents = (static_cast<double> (bestMidi) - midiFloat) * 100.0;
                            const double absErr = std::fabs (errCents);
                            double adjCents = 0.0;
                            if (absErr > static_cast<double> (tolerance))
                                adjCents = std::copysign (absErr - static_cast<double> (tolerance), errCents);
                            wantedShiftCents = static_cast<float> (std::clamp (adjCents * static_cast<double> (strength), -600.0, 600.0));

                            // Pitch-synchronous grain window = integer multiple of T0 inside [256, 720] (< L = 768)
                            const double t0 = sampleRate / freqHz;
                            const double k = std::max (1.0, std::floor (680.0 / std::max (20.0, t0)));
                            const double targetWin = std::clamp (k * t0, 240.0, 700.0);
                            grainWinSamples += (targetWin - grainWinSamples) * 0.25;
                        }
                        else
                        {
                            voicedState = false;
                            wantedShiftCents = 0.0f;
                        }
                    }

                    // Smooth correction shift with Retune Time + Transition Smooth
                    float effMs = std::max (1.5f, retuneMs);
                    if (transitionHoldSamples > 0)
                    {
                        --transitionHoldSamples;
                        effMs += smoothAmt * 45.0f;
                    }
                    const float shiftCoef = static_cast<float> (1.0 - std::exp (-1.0 / std::max (1.0, static_cast<double> (effMs) * 0.001 * sampleRate)));
                    currentShiftCents += (wantedShiftCents - currentShiftCents) * shiftCoef;
                    if (std::fabs (currentShiftCents) < 0.01f && std::fabs (wantedShiftCents) < 0.01f)
                        currentShiftCents = 0.0f;

                    const float dryL = bufL.readExact (reportedLatencySamples);
                    const float dryR = bufR.readExact (reportedLatencySamples);

                    const float targetWet = (strength <= 1.0e-4f || (! voicedState && std::fabs (currentShiftCents) < 0.1f)) ? 0.0f : 1.0f;
                    const float wetAmt = wetMixGlide.next (targetWet);

                    if (wetAmt <= 1.0e-6f)
                    {
                        // Exact bit-transparent latency-aligned dry passthrough
                        left[i]  = dryL;
                        right[i] = dryR;
                        continue;
                    }

                    const double ratio = std::pow (2.0, static_cast<double> (currentShiftCents) / 1200.0);
                    const double win = grainWinSamples;
                    pitchPhase += (1.0 - ratio) / win;
                    pitchPhase -= std::floor (pitchPhase);

                    const double pA = pitchPhase;
                    double pB = pitchPhase + 0.5;
                    if (pB >= 1.0) pB -= 1.0;

                    const float wA = static_cast<float> (0.5 - 0.5 * std::cos (twoPi * pA));
                    const float wB = 1.0f - wA;

                    // Centered around exact latency L: delay ranges [L - 0.5*win, L + 0.5*win]
                    const double dA = L - 0.5 * win + pA * win;
                    const double dB = L - 0.5 * win + pB * win;

                    const float shL = bufL.readCubic (dA) * wA + bufL.readCubic (dB) * wB;
                    const float shR = bufR.readCubic (dA) * wA + bufR.readCubic (dB) * wB;

                    left[i]  = dryL + (shL - dryL) * wetAmt;
                    right[i] = dryR + (shR - dryR) * wetAmt;
                }

                publishTelemetry();
            }

            [[nodiscard]] Telemetry telemetry() const noexcept
            {
                Telemetry t;
                t.voiced       = tVoiced.load (std::memory_order_relaxed);
                t.confidence   = tConf.load (std::memory_order_relaxed);
                t.detectedMidi = tDetMidi.load (std::memory_order_relaxed);
                t.targetMidi   = tTgtMidi.load (std::memory_order_relaxed);
                t.appliedCents = tApplied.load (std::memory_order_relaxed);
                return t;
            }

        private:
            void publishTelemetry() noexcept
            {
                tVoiced.store (voicedState, std::memory_order_relaxed);
                tConf.store (lastConfidence, std::memory_order_relaxed);
                tDetMidi.store (voicedState ? lastDetectedMidi : -1.0f, std::memory_order_relaxed);
                tTgtMidi.store (voicedState ? lastTargetMidi : -1, std::memory_order_relaxed);
                tApplied.store (currentShiftCents, std::memory_order_relaxed);
            }

            double sampleRate = 48000.0;
            PitchDetector detector;
            std::vector<float> analysisFrame;
            RingBuf bufL, bufR, bufMono;
            detail::Glide wetMixGlide;

            int samplesSinceHop = 0;
            int totalSamples = 0;
            double pitchPhase = 0.0;
            double grainWinSamples = 480.0;
            float currentShiftCents = 0.0f;
            float wantedShiftCents = 0.0f;
            int lastTargetMidi = -1;
            int transitionHoldSamples = 0;
            bool voicedState = false;
            float lastConfidence = 0.0f;
            float lastDetectedMidi = -1.0f;

            std::atomic<bool>  tVoiced  { false };
            std::atomic<float> tConf    { 0.0f };
            std::atomic<float> tDetMidi { -1.0f };
            std::atomic<int>   tTgtMidi { -1 };
            std::atomic<float> tApplied { 0.0f };
        };
    }

    std::uint16_t scaleMask (int keyRoot, int scaleChoice) noexcept
    {
        const int r = ((keyRoot % 12) + 12) % 12;
        const int s = std::clamp (scaleChoice, 0, 4);
        const std::uint16_t base = baseScaleMasks[static_cast<size_t> (s)];
        std::uint16_t rotated = 0;
        for (int i = 0; i < 12; ++i)
            if ((base & static_cast<std::uint16_t> (1u << i)) != 0)
                rotated |= static_cast<std::uint16_t> (1u << ((i + r) % 12));
        return rotated;
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "key",         "Key",         "",   0.0f,  11.0f,   0.0f, false, false, "C|C#|D|D#|E|F|F#|G|G#|A|A#|B" },
            ParamSpec { "scale",       "Scale",       "",   0.0f,   5.0f,   1.0f, false, false, "Chromatic|Major|Minor|Pent Major|Pent Minor|Custom" },
            ParamSpec { "note0",       "Note C",      "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "note1",       "Note C#",     "",   0.0f,   1.0f,   0.0f, false, true  },
            ParamSpec { "note2",       "Note D",      "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "note3",       "Note D#",     "",   0.0f,   1.0f,   0.0f, false, true  },
            ParamSpec { "note4",       "Note E",      "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "note5",       "Note F",      "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "note6",       "Note F#",     "",   0.0f,   1.0f,   0.0f, false, true  },
            ParamSpec { "note7",       "Note G",      "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "note8",       "Note G#",     "",   0.0f,   1.0f,   0.0f, false, true  },
            ParamSpec { "note9",       "Note A",      "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "note10",      "Note A#",     "",   0.0f,   1.0f,   0.0f, false, true  },
            ParamSpec { "note11",      "Note B",      "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "retuneMs",    "Retune",      "ms", 0.0f, 250.0f,  25.0f, false, false },
            ParamSpec { "strength",    "Strength",    "%",  0.0f,   1.0f,   0.85f, false, false },
            ParamSpec { "tolerance",   "Tolerance",   "ct", 0.0f,  50.0f,   8.0f, false, false },
            ParamSpec { "smooth",      "Smooth",      "%",  0.0f,   1.0f,   0.35f, false, false },
            ParamSpec { "voicingGate", "Voiced Gate", "%",  0.2f,   0.9f,   0.55f, false, false },
            ParamSpec { "refHz",       "A4 Ref",      "Hz", 430.0f, 450.0f, 440.0f, false, false }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrAutoPitchEffect>();
    }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        const auto* ap = dynamic_cast<const MrAutoPitchEffect*> (&fx);
        return ap != nullptr ? ap->telemetry() : Telemetry {};
    }
}
