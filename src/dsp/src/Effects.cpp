#include <ms/dsp/Effects.h>
#include <ms/dsp/MrEq.h>
#include <ms/dsp/Dynamics.h>
#include <ms/dsp/MrAmp.h>
#include <ms/dsp/MrAutoPitch.h>
#include <ms/dsp/MrCompero.h>
#include <ms/dsp/MrCompressor.h>
#include <ms/dsp/MrBritie.h>
#include <ms/dsp/MrMachinist.h>
#include <ms/dsp/MrBoss.h>
#include <ms/dsp/MrLovendor.h>
#include <ms/dsp/MrAir.h>
#include <ms/dsp/MrClarAir.h>
#include <ms/dsp/MrFabPi.h>
#include <ms/dsp/MrSoother.h>
#include <ms/dsp/MrOss.h>
#include <ms/dsp/MrDenoise.h>
#include <ms/dsp/MrDoubler.h>
#include <ms/dsp/MrFlanger.h>
#include <ms/dsp/MrGlue.h>
#include <ms/dsp/MrMuComp.h>
#include <ms/dsp/MrDiodeCrush.h>
#include <ms/dsp/MrMultiComp.h>
#include <ms/dsp/MrPoorManTec.h>
#include <ms/dsp/MrSolidEq.h>
#include <ms/dsp/MrTape.h>
#include <ms/dsp/MrSpectralDelay.h>
#include <ms/dsp/MrGranular.h>
#include <ms/dsp/VocalRider.h>
#include <ms/dsp/MrReverb.h>
#include <ms/dsp/MrToneEq.h>
#include <ms/dsp/MrToneShaper.h>
#include <ms/dsp/MrTremolo.h>
#include <ms/dsp/MrTuner.h>
#include <ms/dsp/MrUtility.h>
#include <ms/dsp/StudioEq.h>
#include <ms/dsp/Space.h>

#include "Biquad.h"
#include "Glide.h"
#include "Oversampler4.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ms::dsp
{
    namespace
    {
        constexpr double pi = std::numbers::pi;

        float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }
        float gainToDb (float g) noexcept { return g > 1.0e-6f ? 20.0f * std::log10 (g) : -120.0f; }

        /** One-pole coefficient that settles ~63% in timeMs. */
        float timeCoef (float timeMs, double sampleRate) noexcept
        {
            const auto samples = std::max (1.0, static_cast<double> (timeMs) * 0.001 * sampleRate);
            return static_cast<float> (1.0 - std::exp (-1.0 / samples));
        }

        using detail::Biquad;
        using detail::Glide;
        using detail::Oversampler4;

        /** Ring buffer delay line with linear-interpolated fractional reads. */
        struct DelayLine
        {
            std::vector<float> data;
            int write = 0;

            void allocate (int samples) { data.assign (static_cast<size_t> (std::max (4, samples)), 0.0f); write = 0; }
            void clear() noexcept { std::fill (data.begin(), data.end(), 0.0f); write = 0; }
            void push (float x) noexcept
            {
                data[static_cast<size_t> (write)] = x;
                if (++write >= static_cast<int> (data.size())) write = 0;
            }
            /** The input `delay - 1` samples old: read (1) is the most recent push (delay >= 1). */
            [[nodiscard]] float read (double delay) const noexcept
            {
                const auto size = static_cast<int> (data.size());
                delay = std::clamp (delay, 1.0, static_cast<double> (size - 2));
                const auto whole = static_cast<int> (delay);
                const auto frac = static_cast<float> (delay - whole);
                auto i0 = write - whole;     if (i0 < 0) i0 += size;
                auto i1 = i0 - 1;            if (i1 < 0) i1 += size;
                const auto a = data[static_cast<size_t> (i0)], b = data[static_cast<size_t> (i1)];
                return a + (b - a) * frac;
            }
        };

        // ---------------------------------------------------------------------------------- specs
        using P = ParamSpec;
        const std::vector<ParamSpec> compressorSpecs {
            P { "threshold", "Threshold",      "dB", -60.0f,    0.0f, -18.0f },
            P { "ratio",     "Ratio",          ":1",   1.0f,   20.0f,   4.0f, true },
            P { "attack",    "Attack",         "ms",   0.1f,  100.0f,  10.0f, true },
            P { "release",   "Release",        "ms",  10.0f, 1000.0f, 120.0f, true },
            P { "knee",      "Knee",           "dB",   0.0f,   12.0f,   6.0f },
            P { "makeup",    "Makeup",         "dB",   0.0f,   24.0f,   0.0f },
            P { "mix",       "Mix",            "%",    0.0f,    1.0f,   1.0f },
            P { "input",     "Gain",           "dB", -18.0f,   18.0f,   0.0f },
            P { "sat",       "Saturation",     "%",    0.0f,    1.0f,   0.0f },
            P { "hold",      "Sustain",        "ms",   0.0f,  500.0f,   0.0f },
            P { "limit",     "Mode",           "",     0.0f,    1.0f,   0.0f, false, true, "Comp|Limit" },
            P { "shape",     "Envelope curve", "",     0.0f,    2.0f,   0.0f, false, false, "Natural|Fast tail|Slow tail" } };
        const std::vector<ParamSpec> gateSpecs {
            P { "threshold", "Threshold", "dB", -80.0f, 0.0f, -50.0f },
            P { "attack",    "Attack",    "ms", 0.1f, 50.0f, 1.0f, true },
            P { "hold",      "Hold",      "ms", 0.0f, 500.0f, 50.0f },
            P { "release",   "Release",   "ms", 5.0f, 1000.0f, 100.0f, true },
            P { "range",     "Range",     "dB", -80.0f, 0.0f, -60.0f } };
        const std::vector<ParamSpec> limiterSpecs {
            P { "ceiling", "Ceiling", "dB", -12.0f, 0.0f, -1.0f },
            P { "gain",    "Input",   "dB", 0.0f, 24.0f, 0.0f },
            P { "release", "Release", "ms", 1.0f, 500.0f, 60.0f, true } };
        const std::vector<ParamSpec> delaySpecs {
            P { "time",     "Time",      "beats", 0.0625f, 2.0f, 0.75f, true },
            P { "feedback", "Feedback",  "%",  0.0f, 0.95f, 0.35f },
            P { "tone",     "Tone",      "Hz", 500.0f, 20000.0f, 6000.0f, true },
            P { "pingPong", "Ping-pong", "",   0.0f, 1.0f, 0.0f, false, true },
            P { "mix",      "Mix",       "%",  0.0f, 1.0f, 0.25f },
            P { "sync",     "Sync",      "",   0.0f, 1.0f, 1.0f, false, true },   // off: Free time in ms
            P { "freeTime", "Free time", "ms", 1.0f, 3000.0f, 250.0f, true } };
        const std::vector<ParamSpec> filterSpecs {
            P { "cutoff",    "Cutoff",    "Hz", 20.0f, 20000.0f, 20000.0f, true },
            P { "resonance", "Resonance", "",   0.5f, 10.0f, 0.7071f, true },
            P { "steep",     "24 dB",     "",   0.0f, 1.0f, 0.0f, false, true },
            P { "mix",       "Mix",       "%",  0.0f, 1.0f, 1.0f } };
        const std::vector<ParamSpec> phaserSpecs {
            P { "rate",     "Rate",     "Hz", 0.02f, 8.0f, 0.4f, true },
            P { "depth",    "Depth",    "%",  0.0f, 1.0f, 0.7f },
            P { "centre",   "Centre",   "Hz", 100.0f, 4000.0f, 700.0f, true },
            P { "feedback", "Feedback", "%",  0.0f, 0.95f, 0.5f },
            P { "mix",      "Mix",      "%",  0.0f, 1.0f, 0.5f } };
        const std::vector<ParamSpec> pitchShiftSpecs {
            P { "semitones", "Semitones", "st", -24.0f, 24.0f, 0.0f },
            P { "fine",      "Fine",      "ct", -100.0f, 100.0f, 0.0f },
            P { "window",    "Window",    "ms", 20.0f, 120.0f, 60.0f },
            P { "mix",       "Mix",       "%",  0.0f, 1.0f, 1.0f } };
        const std::vector<ParamSpec> chorusSpecs {
            P { "rate",  "Rate",  "Hz", 0.05f, 5.0f, 0.8f, true },
            P { "depth", "Depth", "ms", 0.0f, 10.0f, 3.0f },
            P { "delay", "Delay", "ms", 2.0f, 30.0f, 10.0f },
            P { "mix",   "Mix",   "%",  0.0f, 1.0f, 0.5f } };
        const std::vector<ParamSpec> saturatorSpecs {
            P { "drive",  "Drive",  "dB", 0.0f, 36.0f, 6.0f },
            P { "tone",   "Tone",   "Hz", 1000.0f, 20000.0f, 12000.0f, true },
            P { "output", "Output", "dB", -24.0f, 6.0f, -3.0f },
            P { "mix",    "Mix",    "%",  0.0f, 1.0f, 1.0f },
            // Four times oversampled (ADR-0127): suppresses harmonic fold-back aliasing when driven,
            // 16 samples of delay that the mixer compensates. Songs from before it get it on too.
            P { "oversample", "4x oversampling", "", 0.0f, 1.0f, 1.0f, false, true } };

        // Mr De-esser v5.1 specs and implementation live in Dynamics.cpp (ms::dsp::deEsser).
        const std::vector<ParamSpec> transientSpecs {
            P { "attack",  "Attack",  "%",  -1.0f, 1.0f, 0.0f },     // -100% softer .. +100% punchier
            P { "sustain", "Sustain", "%",  -1.0f, 1.0f, 0.0f },
            P { "output",  "Output",  "dB", -12.0f, 12.0f, 0.0f },
            P { "mix",     "Mix",     "%",  0.0f, 1.0f, 1.0f } };
        const std::vector<ParamSpec> softClipperSpecs {
            P { "drive",    "Drive",    "dB", 0.0f, 24.0f, 0.0f },
            P { "ceiling",  "Ceiling",  "dB", -12.0f, 0.0f, -0.3f },
            P { "softness", "Softness", "%",  0.0f, 1.0f, 0.5f },
            P { "output",   "Output",   "dB", -12.0f, 6.0f, 0.0f },
            P { "mix",      "Mix",      "%",  0.0f, 1.0f, 1.0f },
            // Four times oversampled (ADR-0099): fewer harsh fold-back tones when driven hard,
            // 16 samples of delay that the mixer compensates. Songs from before it get it on too.
            P { "oversample", "4x oversampling", "", 0.0f, 1.0f, 1.0f, false, true } };

        // ---------------------------------------------------------------------------------- compressor
        class Compressor final : public Effect
        {
        public:
            Compressor() : Effect (EffectType::compressor) {}
            void prepare (double sr, int) override
            {
                sampleRate = sr > 1000.0 ? sr : 48000.0;
                binSamples = std::max (1, static_cast<int> (std::lround (sampleRate * (static_cast<double> (mrCompressor::kHistoryBinMs) * 0.001))));
                mixGlide.prepare (sampleRate);
                reset();
            }

            void reset() noexcept override
            {
                envelope = 0.0f;
                makeupGain = -1.0f;
                inputGain = -1.0f;
                satAmount = -1.0f;
                limitBlend = -1.0f;
                holdCounter = 0;
                mixGlide.reset();

                binSampleCount = 0;
                binInPeak = 0.0f;
                binOutPeak = 0.0f;
                binMinGrDb = 0.0f;
                binDetPeak = 0.0f;

                reduction.store (0.0f, std::memory_order_relaxed);
                liveInPeakDb.store (-120.0f, std::memory_order_relaxed);
                liveOutPeakDb.store (-120.0f, std::memory_order_relaxed);
                liveDetectorDb.store (-120.0f, std::memory_order_relaxed);
                liveExtKeyActive.store (false, std::memory_order_relaxed);
                writeSeq.store (0u, std::memory_order_release);
            }

            void process (float* l, float* r, int n, const float* scL, const float* scR, double) noexcept override
            {
                if (n <= 0 || l == nullptr || r == nullptr)
                    return;

                const auto threshold = param (mrCompressor::thresholdIndex);
                const auto ratio = std::max (1.0f, param (mrCompressor::ratioIndex));
                const auto attack = timeCoef (param (mrCompressor::attackIndex), sampleRate);
                const int shapeIdx = std::clamp (static_cast<int> (std::lround (param (mrCompressor::shapeIndex))), 0, 2);
                const float releaseMult = (shapeIdx == 1) ? 0.5f : ((shapeIdx == 2) ? 2.0f : 1.0f);
                const auto release = timeCoef (param (mrCompressor::releaseIndex) * releaseMult, sampleRate);
                const auto knee = std::max (0.0f, param (mrCompressor::kneeIndex));
                const auto targetMakeup = dbToGain (param (mrCompressor::makeupIndex));
                const auto targetMix = std::clamp (param (mrCompressor::mixIndex), 0.0f, 1.0f);
                const auto targetInput = dbToGain (std::clamp (param (mrCompressor::inputIndex), -18.0f, 18.0f));
                const auto targetSat = std::clamp (param (mrCompressor::satIndex), 0.0f, 1.0f);
                const int holdSamples = std::max (0, static_cast<int> (std::lround (
                    static_cast<double> (std::clamp (param (mrCompressor::holdIndex), 0.0f, 500.0f)) * 0.001 * sampleRate)));
                const float targetLimit = param (mrCompressor::limitIndex) >= 0.5f ? 1.0f : 0.0f;

                if (makeupGain < 0.0f) makeupGain = targetMakeup;
                if (inputGain < 0.0f)  inputGain = targetInput;
                if (satAmount < 0.0f)  satAmount = targetSat;
                if (limitBlend < 0.0f) limitBlend = targetLimit;

                const bool hasExtL = (scL != nullptr);
                const bool hasExtR = (scR != nullptr);
                const auto keyL = hasExtL ? scL : l;
                const auto keyR = hasExtR ? scR : r;
                const auto makeupGlide = timeCoef (20.0f, sampleRate);
                const auto limitGlide = timeCoef (5.0f, sampleRate);

                // Fast exact check: when all 5 extensions are neutral & already settled, stay bit-identical to legacy path
                const bool extensionsSettledNeutral = (targetInput == 1.0f && inputGain == 1.0f
                                                       && targetSat == 0.0f && satAmount == 0.0f
                                                       && holdSamples == 0 && holdCounter == 0
                                                       && targetLimit == 0.0f && limitBlend == 0.0f
                                                       && shapeIdx == 0);

                float deepest = 0.0f;
                float blockInPeak = 0.0f;
                float blockOutPeak = 0.0f;
                float blockDetPeak = 0.0f;

                for (int i = 0; i < n; ++i)
                {
                    const float inL = l[i];
                    const float inR = r[i];
                    const float inAbs = std::max (std::fabs (inL), std::fabs (inR));

                    float change = 0.0f; // dB, <= 0
                    float outL = inL;
                    float outR = inR;

                    if (extensionsSettledNeutral)
                    {
                        // Exact legacy peak detector + soft-knee gain computer + 20 ms makeup glide + mix glide
                        const auto x = std::max (std::fabs (keyL[i]), std::fabs (keyR[i]));
                        envelope += (x - envelope) * (x > envelope ? attack : release);
                        const auto over = gainToDb (envelope) - threshold;
                        if (knee > 0.0f && std::fabs (over) <= knee / 2.0f)
                        {
                            const auto k = over + knee / 2.0f;
                            change = (1.0f / ratio - 1.0f) * k * k / (2.0f * knee);
                        }
                        else if (over > 0.0f)
                            change = (1.0f / ratio - 1.0f) * over;

                        makeupGain += (targetMakeup - makeupGain) * makeupGlide;
                        const auto mix = mixGlide.next (targetMix);
                        const auto g = dbToGain (change) * makeupGain;
                        const auto wet = g * mix + (1.0f - mix);
                        outL = inL * wet;
                        outR = inR * wet;
                    }
                    else
                    {
                        inputGain += (targetInput - inputGain) * makeupGlide;
                        if (std::fabs (targetInput - inputGain) < 1.0e-7f)
                            inputGain = targetInput;
                        satAmount += (targetSat - satAmount) * makeupGlide;
                        if (std::fabs (targetSat - satAmount) < 1.0e-7f)
                            satAmount = targetSat;
                        limitBlend += (targetLimit - limitBlend) * limitGlide;
                        if (std::fabs (targetLimit - limitBlend) < 1.0e-6f)
                            limitBlend = targetLimit;

                        // Wet input gain applies to internal detection; external key stays independent of input trim
                        const float detL = hasExtL ? keyL[i] : (inL * inputGain);
                        const float detR = hasExtR ? keyR[i] : (inR * inputGain);
                        const float x = std::max (std::fabs (detL), std::fabs (detR));

                        if (x > envelope)
                        {
                            envelope += (x - envelope) * attack;
                            holdCounter = holdSamples;
                        }
                        else if (holdCounter > 0)
                        {
                            --holdCounter;
                        }
                        else
                        {
                            envelope += (x - envelope) * release;
                        }

                        const float over = gainToDb (envelope) - threshold;
                        const float slope = ((1.0f - limitBlend) / ratio) - 1.0f;
                        if (knee > 0.0f && std::fabs (over) <= knee / 2.0f)
                        {
                            const float k = over + knee / 2.0f;
                            change = slope * k * k / (2.0f * knee);
                        }
                        else if (over > 0.0f)
                            change = slope * over;

                        makeupGain += (targetMakeup - makeupGain) * makeupGlide;
                        const float mix = mixGlide.next (targetMix);
                        const float g = dbToGain (change) * makeupGain * inputGain;
                        float wetL = inL * g;
                        float wetR = inR * g;
                        if (satAmount > 0.0f)
                        {
                            wetL += satAmount * (0.5f * std::tanh (2.0f * wetL) - wetL);
                            wetR += satAmount * (0.5f * std::tanh (2.0f * wetR) - wetR);
                        }
                        outL = inL + mix * (wetL - inL);
                        outR = inR + mix * (wetR - inR);
                    }

                    l[i] = outL;
                    r[i] = outR;

                    const float outAbs = std::max (std::fabs (outL), std::fabs (outR));
                    deepest = std::min (deepest, change);
                    blockInPeak = std::max (blockInPeak, inAbs);
                    blockOutPeak = std::max (blockOutPeak, outAbs);
                    blockDetPeak = std::max (blockDetPeak, envelope);

                    binInPeak = std::max (binInPeak, inAbs);
                    binOutPeak = std::max (binOutPeak, outAbs);
                    binMinGrDb = std::min (binMinGrDb, change);
                    binDetPeak = std::max (binDetPeak, envelope);
                    if (++binSampleCount >= binSamples)
                    {
                        const std::uint64_t seq = writeSeq.load (std::memory_order_relaxed);
                        auto& slot = historyRing[static_cast<size_t> (seq & static_cast<std::uint64_t> (mrCompressor::kHistoryRingCapacity - 1))];
                        slot.inputPeakDb.store (gainToDb (binInPeak), std::memory_order_relaxed);
                        slot.outputPeakDb.store (gainToDb (binOutPeak), std::memory_order_relaxed);
                        slot.grDb.store (binMinGrDb, std::memory_order_relaxed);
                        slot.detectorDb.store (gainToDb (binDetPeak), std::memory_order_relaxed);
                        writeSeq.store (seq + 1u, std::memory_order_release);

                        binSampleCount = 0;
                        binInPeak = 0.0f;
                        binOutPeak = 0.0f;
                        binMinGrDb = 0.0f;
                        binDetPeak = 0.0f;
                    }
                }

                reduction.store (deepest, std::memory_order_relaxed);
                liveInPeakDb.store (gainToDb (blockInPeak), std::memory_order_relaxed);
                liveOutPeakDb.store (gainToDb (blockOutPeak), std::memory_order_relaxed);
                liveDetectorDb.store (gainToDb (blockDetPeak), std::memory_order_relaxed);
                liveExtKeyActive.store (hasExtL || hasExtR, std::memory_order_relaxed);
            }

            [[nodiscard]] mrCompressor::Telemetry snapshotTelemetry() const noexcept
            {
                mrCompressor::Telemetry t {};
                t.grDb         = reduction.load (std::memory_order_relaxed);
                t.inputPeakDb  = liveInPeakDb.load (std::memory_order_relaxed);
                t.outputPeakDb = liveOutPeakDb.load (std::memory_order_relaxed);
                t.detectorDb   = liveDetectorDb.load (std::memory_order_relaxed);
                t.extKeyActive = liveExtKeyActive.load (std::memory_order_relaxed);
                t.writeSeq     = writeSeq.load (std::memory_order_acquire);
                return t;
            }

            [[nodiscard]] int copyHistory (mrCompressor::HistoryBin* dest, int maxBins) const noexcept
            {
                if (dest == nullptr || maxBins <= 0)
                    return 0;
                const std::uint64_t seq = writeSeq.load (std::memory_order_acquire);
                const std::uint64_t available = std::min<std::uint64_t> (
                    seq, static_cast<std::uint64_t> (mrCompressor::kHistoryRingCapacity));
                const int count = static_cast<int> (std::min<std::uint64_t> (
                    available, static_cast<std::uint64_t> (maxBins)));
                const std::uint64_t first = seq - static_cast<std::uint64_t> (count);
                constexpr std::uint64_t mask = static_cast<std::uint64_t> (mrCompressor::kHistoryRingCapacity - 1);
                for (int i = 0; i < count; ++i)
                {
                    const auto& slot = historyRing[static_cast<size_t> ((first + static_cast<std::uint64_t> (i)) & mask)];
                    dest[i].inputPeakDb  = slot.inputPeakDb.load (std::memory_order_relaxed);
                    dest[i].outputPeakDb = slot.outputPeakDb.load (std::memory_order_relaxed);
                    dest[i].grDb         = slot.grDb.load (std::memory_order_relaxed);
                    dest[i].detectorDb   = slot.detectorDb.load (std::memory_order_relaxed);
                }
                return count;
            }

        private:
            struct AtomicBin
            {
                std::atomic<float> inputPeakDb  { -120.0f };
                std::atomic<float> outputPeakDb { -120.0f };
                std::atomic<float> grDb         { 0.0f };
                std::atomic<float> detectorDb   { -120.0f };
            };

            double sampleRate = 48000.0;
            int binSamples = 240;
            float envelope = 0.0f;
            float makeupGain = -1.0f;
            float inputGain = -1.0f;
            float satAmount = -1.0f;
            float limitBlend = -1.0f;
            int holdCounter = 0;
            Glide mixGlide {};

            int binSampleCount = 0;
            float binInPeak = 0.0f;
            float binOutPeak = 0.0f;
            float binMinGrDb = 0.0f;
            float binDetPeak = 0.0f;

            std::atomic<float> liveInPeakDb { -120.0f };
            std::atomic<float> liveOutPeakDb { -120.0f };
            std::atomic<float> liveDetectorDb { -120.0f };
            std::atomic<bool>  liveExtKeyActive { false };
            std::atomic<std::uint64_t> writeSeq { 0u };
            std::array<AtomicBin, mrCompressor::kHistoryRingCapacity> historyRing {};
        };

        // ---------------------------------------------------------------------------------- gate
        class Gate final : public Effect
        {
        public:
            Gate() : Effect (EffectType::gate) {}
            void prepare (double sr, int) override { sampleRate = sr; reset(); }
            void reset() noexcept override { gain = 0.0f; envelope = 0.0f; holdLeft = 0; }

            void process (float* l, float* r, int n, const float* scL, const float* scR, double) noexcept override
            {
                const auto threshold = dbToGain (param (0));
                const auto attack = timeCoef (param (1), sampleRate), release = timeCoef (param (3), sampleRate);
                const auto holdSamples = static_cast<int> (param (2) * 0.001 * sampleRate);
                const auto floor = dbToGain (param (4));
                const auto keyL = scL != nullptr ? scL : l, keyR = scR != nullptr ? scR : r;
                const auto envRelease = timeCoef (5.0f, sampleRate);
                float lowest = 1.0f;

                for (int i = 0; i < n; ++i)
                {
                    const auto x = std::max (std::fabs (keyL[i]), std::fabs (keyR[i]));
                    envelope = x > envelope ? x : envelope + (x - envelope) * envRelease;
                    if (envelope >= threshold) holdLeft = holdSamples;
                    const bool open = envelope >= threshold || holdLeft > 0;
                    if (holdLeft > 0) --holdLeft;
                    const auto target = open ? 1.0f : floor;
                    gain += (target - gain) * (target > gain ? attack : release);
                    l[i] *= gain;
                    r[i] *= gain;
                    lowest = std::min (lowest, gain);
                }
                reduction.store (gainToDb (lowest), std::memory_order_relaxed);
            }

        private:
            double sampleRate = 48000.0;
            float gain = 0.0f, envelope = 0.0f;
            int holdLeft = 0;
        };

        // ---------------------------------------------------------------------------------- limiter
        /** Look-ahead true-peak limiter (ADR-0059). Each sample's level is its true peak: the
            largest of the sample and the signal between it and the previous sample, rebuilt at 4x
            with windowed-sinc interpolation (as a BS.1770 true-peak meter does). The gain applied
            to each delayed sample is the minimum gain required by every sample in the look-ahead
            window, so neither samples nor the peaks between them pass the ceiling. */
        /** The smallest of the last `window` values, in amortised constant time: a ring of values
            that only ever increase from front to back, each with the step it arrived at. A new value
            drops every larger one from the back; the front leaves once it is older than the window.
            Storage is set in allocate(), never on the audio thread. */
        class SlidingMinimum
        {
        public:
            void allocate (int windowLength)
            {
                window = std::max (1, windowLength);
                values.assign (static_cast<size_t> (window), 0.0f);
                steps.assign (static_cast<size_t> (window), 0);
                clear();
            }

            void clear() noexcept { head = count = 0; step = 0; }

            /** Adds a value and returns the minimum of the window that ends with it. */
            float push (float v) noexcept
            {
                while (count > 0 && values[at (count - 1)] >= v)
                    --count;
                if (count > 0 && steps[at (0)] <= step - window)
                {
                    head = (head + 1) % window;
                    --count;
                }
                values[at (count)] = v;
                steps[at (count)] = step;
                ++count;
                ++step;
                return values[at (0)];
            }

        private:
            [[nodiscard]] size_t at (int i) const noexcept { return static_cast<size_t> ((head + i) % window); }

            int window = 1, head = 0, count = 0;
            long long step = 0;
            std::vector<float> values;
            std::vector<long long> steps;
        };

        class Limiter final : public Effect
        {
        public:
            Limiter() : Effect (EffectType::limiter)
            {
                // Three in-between phases (1/4, 1/2, 3/4) of a Hann-windowed sinc, taps -half+1..half,
                // each normalised to unity gain at DC.
                for (int p = 0; p < phases; ++p)
                {
                    const double frac = (p + 1) / 4.0;
                    double sum = 0.0;
                    for (int k = 0; k < taps; ++k)
                    {
                        const double x = (k - (half - 1)) - frac;   // distance from the interpolated point
                        const double sinc = std::abs (x) < 1.0e-9 ? 1.0 : std::sin (pi * x) / (pi * x);
                        const double w = 0.5 + 0.5 * std::cos (pi * x / half);
                        coef[static_cast<size_t> (p)][static_cast<size_t> (k)] = static_cast<float> (sinc * w);
                        sum += sinc * w;
                    }
                    for (auto& c : coef[static_cast<size_t> (p)])
                        c = static_cast<float> (c / sum);
                }
            }

            void prepare (double sr, int) override
            {
                sampleRate = sr;
                lookahead = std::max (1, static_cast<int> (std::lround (0.0015 * sr)));
                for (auto& d : delay) d.allocate (lookahead + half + 4);
                minimum.allocate (lookahead + 1);
                attackBox.assign (static_cast<size_t> (lookahead), 1.0f);
                ceilingGlide.prepare (sr);
                inGainGlide.prepare (sr);
                reset();
            }

            void reset() noexcept override
            {
                for (auto& d : delay) d.clear();
                for (auto& h : history) h.fill (0.0f);
                minimum.clear();
                std::fill (attackBox.begin(), attackBox.end(), 1.0f);
                boxPos = 0;
                boxSum = static_cast<double> (attackBox.size());
                ceilingGlide.reset();
                inGainGlide.reset();
                hpos = 0;
                gain = 1.0f;
            }

            /** The look-ahead plus how far ahead the interpolator reads. */
            int latencySamples() const noexcept override { return lookahead + reach; }

            void process (float* l, float* r, int n, const float*, const float*, double) noexcept override
            {
                const auto ceilingTarget = dbToGain (std::min (0.0f, param (0)));
                const auto inGainTarget = dbToGain (param (1));
                const auto release = timeCoef (param (2), sampleRate);
                const auto boxLen = static_cast<int> (attackBox.size());
                const auto invBox = boxLen > 0 ? 1.0 / static_cast<double> (boxLen) : 1.0;
                float lowest = 1.0f;

                for (int i = 0; i < n; ++i)
                {
                    const auto ceiling = ceilingGlide.next (ceilingTarget);
                    const auto inGain = inGainGlide.next (inGainTarget);
                    const auto inL = l[i] * inGain, inR = r[i] * inGain;
                    history[0][static_cast<size_t> (hpos)] = inL;
                    history[1][static_cast<size_t> (hpos)] = inR;
                    if (++hpos >= taps) hpos = 0;   // hpos is now the oldest of the last `taps` inputs

                    // The sample `reach` inputs back (tap `half`), and the peaks between it and the one
                    // before (between taps `half - 1` and `half`).
                    float peak = 0.0f;
                    for (int c = 0; c < 2; ++c)
                    {
                        const auto& h = history[static_cast<size_t> (c)];
                        peak = std::max (peak, std::fabs (h[static_cast<size_t> ((hpos + half) % taps)]));
                        for (int p = 0; p < phases; ++p)
                        {
                            const auto& k = coef[static_cast<size_t> (p)];
                            float v = 0.0f;
                            for (int t = 0; t < taps; ++t)
                                v += k[static_cast<size_t> (t)] * h[static_cast<size_t> ((hpos + t) % taps)];
                            peak = std::max (peak, std::fabs (v));
                        }
                    }
                    // The lowest gain any sample in the look-ahead window needs (audit M4: a running
                    // minimum, not a scan of the whole window every sample).
                    const auto need = minimum.push (peak > ceiling ? ceiling / peak : 1.0f);

                    gain = need < gain ? need : gain + (need - gain) * release;
                    gain = std::min (gain, need);

                    // Moving average of length `lookahead` over the hold curve (ADR-0127): ramps gain
                    // smoothly over 1.5 ms ahead of each transient, reaching <= `need` on the exact
                    // sample the transient exits the delay line (zero overshoot, zero 1-sample step).
                    float applied = gain;
                    if (boxLen > 0)
                    {
                        const auto idx = static_cast<size_t> (boxPos);
                        boxSum += static_cast<double> (gain) - static_cast<double> (attackBox[idx]);
                        attackBox[idx] = gain;
                        if (++boxPos >= boxLen)
                        {
                            boxPos = 0;
                            double exact = 0.0;
                            for (const auto v : attackBox) exact += static_cast<double> (v);
                            boxSum = exact;   // eliminate cumulative rounding drift once per window
                        }
                        applied = static_cast<float> (std::clamp (boxSum * invBox, 0.0, 1.0));
                    }

                    delay[0].push (inL);
                    delay[1].push (inR);
                    // read (d) is d - 1 samples old, so this delays by exactly latencySamples().
                    l[i] = delay[0].read (lookahead + reach + 1) * applied;
                    r[i] = delay[1].read (lookahead + reach + 1) * applied;
                    lowest = std::min (lowest, applied);
                }
                reduction.store (gainToDb (lowest), std::memory_order_relaxed);
            }

        private:
            static constexpr int taps = 32, half = taps / 2, reach = half - 1, phases = 3;
            static constexpr double pi = 3.14159265358979323846;
            std::array<std::array<float, taps>, phases> coef {};
            std::array<std::array<float, taps>, 2> history {};
            double sampleRate = 48000.0;
            int lookahead = 72, hpos = 0;
            float gain = 1.0f;
            std::array<DelayLine, 2> delay;
            SlidingMinimum minimum;
            std::vector<float> attackBox;
            int boxPos = 0;
            double boxSum = 0.0;
            Glide ceilingGlide {}, inGainGlide {};
        };

        // ---------------------------------------------------------------------------------- delay
        class Delay final : public Effect
        {
        public:
            Delay() : Effect (EffectType::delay) {}

            void prepare (double sr, int) override
            {
                sampleRate = sr;
                for (auto& d : lines) d.allocate (static_cast<int> (6.5 * sr));   // 2 beats at 20 bpm, or 3 s free
                mixGlide.prepare (sr);
                fbGlide.prepare (sr);
                reset();
            }

            void reset() noexcept override
            {
                for (auto& d : lines) d.clear();
                for (auto& t : tone) t.clear();
                mixGlide.reset();
                fbGlide.reset();
                smoothedDelay = -1.0;
                lastTone = -1.0f;
            }

            void process (float* l, float* r, int n, const float*, const float*, double bpm) noexcept override
            {
                bpm = std::clamp (bpm, 20.0, 999.0);
                const auto seconds = param (5) >= 0.5f ? static_cast<double> (param (0)) * 60.0 / bpm
                                                        : static_cast<double> (param (6)) * 0.001;
                const auto target = std::clamp (seconds * sampleRate, 1.0, static_cast<double> (lines[0].data.size() - 4));
                if (smoothedDelay < 0.0) smoothedDelay = target;
                const auto feedbackTarget = std::clamp (param (1), 0.0f, 0.95f);
                if (param (2) != lastTone)
                {
                    lastTone = param (2);
                    for (auto& t : tone) t.lowPass (sampleRate, std::min<double> (lastTone, sampleRate * 0.45), 0.7071);
                }
                const bool pingPong = param (3) >= 0.5f;
                const auto mixTarget = std::clamp (param (4), 0.0f, 1.0f);
                const auto glide = 1.0 - std::exp (-1.0 / (0.05 * sampleRate));

                for (int i = 0; i < n; ++i)
                {
                    smoothedDelay += (target - smoothedDelay) * glide;
                    const auto feedback = fbGlide.next (feedbackTarget);
                    const auto mix = mixGlide.next (mixTarget);
                    const auto echoL = tone[0].run (lines[0].read (smoothedDelay));
                    const auto echoR = tone[1].run (lines[1].read (smoothedDelay));
                    const auto inL = l[i], inR = r[i];
                    if (pingPong)
                    {
                        lines[0].push ((inL + inR) * 0.5f + echoR * feedback);
                        lines[1].push (echoL * feedback);
                    }
                    else
                    {
                        lines[0].push (inL + echoL * feedback);
                        lines[1].push (inR + echoR * feedback);
                    }
                    l[i] = inL * (1.0f - mix) + echoL * mix;
                    r[i] = inR * (1.0f - mix) + echoR * mix;
                }
            }

        private:
            double sampleRate = 48000.0, smoothedDelay = -1.0;
            std::array<DelayLine, 2> lines;
            std::array<Biquad, 2> tone {};
            float lastTone = -1.0f;
            Glide mixGlide {}, fbGlide {};
        };

        // ---------------------------------------------------------------------------------- chorus
        class Chorus final : public Effect
        {
        public:
            Chorus() : Effect (EffectType::chorus) {}
            void prepare (double sr, int) override
            {
                sampleRate = sr;
                for (auto& d : lines) d.allocate (static_cast<int> (0.05 * sr) + 8);
                mixGlide.prepare (sr);
                reset();
            }
            void reset() noexcept override { for (auto& d : lines) d.clear(); mixGlide.reset(); phase = 0.0; }

            void process (float* l, float* r, int n, const float*, const float*, double) noexcept override
            {
                const auto step = 2.0 * pi * std::clamp (param (0), 0.01f, 10.0f) / sampleRate;
                const auto depth = std::clamp (param (1), 0.0f, 10.0f) * 0.001 * sampleRate;
                const auto base = std::clamp (param (2), 1.0f, 30.0f) * 0.001 * sampleRate;
                const auto mixTarget = std::clamp (param (3), 0.0f, 1.0f);
                for (int i = 0; i < n; ++i)
                {
                    const auto mix = mixGlide.next (mixTarget);
                    lines[0].push (l[i]);
                    lines[1].push (r[i]);
                    const auto wl = lines[0].read (base + depth * 0.5 * (1.0 + std::sin (phase)));
                    const auto wr = lines[1].read (base + depth * 0.5 * (1.0 + std::sin (phase + pi / 2)));
                    l[i] = l[i] * (1.0f - mix * 0.5f) + wl * mix;
                    r[i] = r[i] * (1.0f - mix * 0.5f) + wr * mix;
                    phase += step;
                    if (phase > 2.0 * pi) phase -= 2.0 * pi;
                }
                sweep.store (static_cast<float> (phase / (2.0 * pi)), std::memory_order_relaxed);
            }

        private:
            double sampleRate = 48000.0, phase = 0.0;
            std::array<DelayLine, 2> lines;
            Glide mixGlide {};
        };

        // ---------------------------------------------------------------------------------- saturator
        class Saturator final : public Effect
        {
        public:
            Saturator() : Effect (EffectType::saturator) {}
            void prepare (double sr, int) override
            {
                sampleRate = sr;
                for (auto& g : glides) g.prepare (sr);
                reset();
            }
            void reset() noexcept override
            {
                for (auto& t : tone) t.clear();
                lastTone = -1.0f;
                for (auto& g : glides) g.reset();
                for (auto& o : over) o.clear();
                for (auto& d : dry) d.fill (0.0f);
                dryPos = 0;
            }

            int latencySamples() const noexcept override { return oversampling() ? Oversampler4::latency : 0; }

            void process (float* l, float* r, int n, const float*, const float*, double) noexcept override
            {
                const auto drive = dbToGain (param (0));
                if (param (1) != lastTone)
                {
                    lastTone = param (1);
                    for (auto& t : tone) t.lowPass (sampleRate, std::min<double> (lastTone, sampleRate * 0.45), 0.7071);
                }
                const auto out = dbToGain (param (2));
                const auto mix = std::clamp (param (3), 0.0f, 1.0f);
                const auto os = oversampling();
                if (os != wasOversampling)
                {
                    for (auto& o : over) o.clear();
                    for (auto& d : dry) d.fill (0.0f);
                    dryPos = 0;
                    wasOversampling = os;
                }
                float* io[2] = { l, r };
                auto moving = glides;   // both sides glide the same way from the same start
                for (int c = 0; c < 2; ++c)
                {
                    auto& o = over[static_cast<size_t> (c)];
                    auto& dryBuf = dry[static_cast<size_t> (c)];
                    auto pos = dryPos;
                    moving = glides;
                    for (int i = 0; i < n; ++i)
                    {
                        const auto x = io[c][i];
                        const auto d = moving[0].next (drive), outGain = moving[1].next (out), m = moving[2].next (mix);
                        float shaped = 0.0f, original = x;
                        if (os)
                        {
                            float fast[Oversampler4::factor];
                            o.upsample (x, fast);
                            for (auto& v : fast)
                                v = std::tanh (v * d);
                            shaped = o.downsample (fast);
                            original = dryBuf[static_cast<size_t> (pos)];
                            dryBuf[static_cast<size_t> (pos)] = x;
                            pos = (pos + 1) % Oversampler4::latency;
                        }
                        else
                        {
                            shaped = std::tanh (x * d);
                        }
                        const auto wet = tone[static_cast<size_t> (c)].run (shaped) * outGain;
                        io[c][i] = original * (1.0f - m) + wet * m;
                    }
                    if (c == 1)
                        dryPos = pos;
                }
                glides = moving;
            }

        private:
            [[nodiscard]] bool oversampling() const noexcept { return param (4) >= 0.5f; }
            double sampleRate = 48000.0;
            std::array<Biquad, 2> tone {};
            float lastTone = -1.0f;
            bool wasOversampling = false;
            std::array<Glide, 3> glides {};   // drive, output, mix
            std::array<Oversampler4, 2> over {};
            std::array<std::array<float, Oversampler4::latency>, 2> dry {};
            int dryPos = 0;
        };

        // ---------------------------------------------------------------------------------- filter
        /** Resonant low-pass: one biquad (12 dB/oct) or two in series (24 dB/oct). The cutoff
            glides over about 5 ms so automation and knob moves do not click. */
        class Filter final : public Effect
        {
        public:
            Filter() : Effect (EffectType::filter) {}
            void prepare (double sr, int) override { sampleRate = sr; mixGlide.prepare (sr); reset(); }
            void reset() noexcept override
            {
                for (auto& stage : stages) for (auto& b : stage) b.clear();
                mixGlide.reset();
                smoothedCutoff = -1.0;
            }

            void process (float* l, float* r, int n, const float*, const float*, double) noexcept override
            {
                const auto nyquistSafe = sampleRate * 0.45;
                const auto target = std::clamp (static_cast<double> (param (0)), 20.0, nyquistSafe);
                if (smoothedCutoff < 0.0) smoothedCutoff = target;
                const auto q = std::clamp (static_cast<double> (param (1)), 0.5, 10.0);
                const bool steep = param (2) >= 0.5f;
                const auto mixTarget = std::clamp (param (3), 0.0f, 1.0f);
                const auto glide = 1.0 - std::exp (-32.0 / (0.005 * sampleRate));

                // Coefficients update every 32 samples while the cutoff glides.
                for (int start = 0; start < n; start += 32)
                {
                    const auto count = std::min (32, n - start);
                    smoothedCutoff += (target - smoothedCutoff) * glide;
                    if (std::abs (smoothedCutoff - lastCutoff) > 1.0e-3 || q != lastQ)
                    {
                        lastCutoff = smoothedCutoff;
                        lastQ = q;
                        for (auto& stage : stages)
                            for (auto& b : stage)
                                b.lowPass (sampleRate, smoothedCutoff, steep ? std::sqrt (q) : q);
                    }
                    float* io[2] = { l + start, r + start };
                    auto movingMix = mixGlide;
                    for (size_t c = 0; c < 2; ++c)
                    {
                        movingMix = mixGlide;
                        for (int i = 0; i < count; ++i)
                        {
                            const auto mix = movingMix.next (mixTarget);
                            const auto x = io[c][i];
                            auto y = stages[0][c].run (x);
                            if (steep)
                                y = stages[1][c].run (y);
                            io[c][i] = x * (1.0f - mix) + y * mix;
                        }
                    }
                    mixGlide = movingMix;
                }
            }

        private:
            double sampleRate = 48000.0, smoothedCutoff = -1.0, lastCutoff = -1.0, lastQ = -1.0;
            std::array<std::array<Biquad, 2>, 2> stages {};   // [stage][channel]
            Glide mixGlide {};
        };

        // ---------------------------------------------------------------------------------- phaser
        /** Six first-order all-pass stages swept by a sine LFO (the right channel 90 degrees
            later), with feedback around the chain. Mixing with the dry signal makes the notches. */
        class Phaser final : public Effect
        {
        public:
            Phaser() : Effect (EffectType::phaser) {}
            void prepare (double sr, int) override { sampleRate = sr; mixGlide.prepare (sr); fbGlide.prepare (sr); reset(); }
            void reset() noexcept override
            {
                for (auto& ch : state) ch.fill (0.0f);
                last.fill (0.0f);
                mixGlide.reset();
                fbGlide.reset();
                phase = 0.0;
            }

            void process (float* l, float* r, int n, const float*, const float*, double) noexcept override
            {
                const auto step = 2.0 * pi * std::clamp (param (0), 0.01f, 10.0f) / sampleRate;
                const auto depth = std::clamp (param (1), 0.0f, 1.0f);
                const auto centre = std::clamp (static_cast<double> (param (2)), 50.0, sampleRate * 0.2);
                const auto feedbackTarget = std::clamp (param (3), 0.0f, 0.95f);
                const auto mixTarget = std::clamp (param (4), 0.0f, 1.0f);
                float* io[2] = { l, r };
                for (int i = 0; i < n; ++i)
                {
                    const auto feedback = fbGlide.next (feedbackTarget);
                    const auto mix = mixGlide.next (mixTarget);
                    for (size_t c = 0; c < 2; ++c)
                    {
                        // Sweep +-2 octaves around the centre at full depth.
                        const auto lfo = std::sin (phase + (c == 1 ? pi / 2 : 0.0));
                        const auto f = std::min (centre * std::pow (2.0, 2.0 * depth * lfo), sampleRate * 0.45);
                        const auto t = std::tan (pi * f / sampleRate);
                        const auto a = static_cast<float> ((t - 1.0) / (t + 1.0));
                        const auto x = io[c][i];
                        auto y = x + last[c] * feedback;
                        for (auto& z : state[c])
                        {
                            // First-order all-pass: y[n] = a*x[n] + x[n-1] - a*y[n-1], one state word.
                            const auto out = a * y + z;
                            z = y - a * out;
                            y = out;
                        }
                        last[c] = y;
                        io[c][i] = x * (1.0f - mix * 0.5f) + y * mix * 0.5f;
                    }
                    phase += step;
                    if (phase > 2.0 * pi) phase -= 2.0 * pi;
                }
                sweep.store (static_cast<float> (phase / (2.0 * pi)), std::memory_order_relaxed);
            }

        private:
            double sampleRate = 48000.0, phase = 0.0;
            std::array<std::array<float, 6>, 2> state {};
            std::array<float, 2> last {};
            Glide mixGlide {}, fbGlide {};
        };

        // ---------------------------------------------------------------------------------- pitch shift
        /** Delay-line pitch shifter: two read heads sweep through a short window at the speed
            the pitch ratio needs, crossfaded with a sine-squared window so each head is silent
            while it jumps back. Formants move with the pitch; transients smear a little. */
        class PitchShift final : public Effect
        {
        public:
            PitchShift() : Effect (EffectType::pitchShift) {}
            void prepare (double sr, int) override
            {
                sampleRate = sr;
                for (auto& d : lines) d.allocate (static_cast<int> (0.25 * sr) + 8);
                mixGlide.prepare (sr);
                reset();
            }
            void reset() noexcept override { for (auto& d : lines) d.clear(); mixGlide.reset(); sweep = 0.0; }

            void process (float* l, float* r, int n, const float*, const float*, double) noexcept override
            {
                const auto semitones = std::round (std::clamp (param (0), -24.0f, 24.0f)) + std::clamp (param (1), -100.0f, 100.0f) / 100.0f;
                const auto ratio = std::pow (2.0, semitones / 12.0);
                const auto window = std::clamp (static_cast<double> (param (2)), 20.0, 120.0) * 0.001 * sampleRate;
                const auto mixTarget = std::clamp (param (3), 0.0f, 1.0f);
                // The read heads move at `ratio` while writing moves at 1: the delay changes by
                // (1 - ratio) samples per sample. `sweep` is the first head's position in the window.
                const auto rate = (1.0 - ratio) / window;
                for (int i = 0; i < n; ++i)
                {
                    const auto mix = mixGlide.next (mixTarget);
                    lines[0].push (l[i]);
                    lines[1].push (r[i]);
                    sweep += rate;
                    sweep -= std::floor (sweep);
                    const auto second = sweep + 0.5 - std::floor (sweep + 0.5);
                    const auto d1 = 2.0 + sweep * window, d2 = 2.0 + second * window;
                    const auto g1 = static_cast<float> (std::pow (std::sin (pi * sweep), 2.0));
                    const auto g2 = static_cast<float> (std::pow (std::sin (pi * second), 2.0));
                    const auto wl = lines[0].read (d1) * g1 + lines[0].read (d2) * g2;
                    const auto wr = lines[1].read (d1) * g1 + lines[1].read (d2) * g2;
                    l[i] = l[i] * (1.0f - mix) + wl * mix;
                    r[i] = r[i] * (1.0f - mix) + wr * mix;
                }
            }

        private:
            double sampleRate = 48000.0, sweep = 0.0;
            std::array<DelayLine, 2> lines;
            Glide mixGlide {};
        };

        // Mr De-esser implementation moved to Dynamics.cpp (ms::dsp::deEsser::create()).

        // ---------------------------------------------------------------------------------- transient shaper
        /** Level-independent attack and sustain control. Two followers on the louder channel: a fast
            one and one with a slow attack. Their gap in dB is large at a hit's start (the attack)
            and a follower with a slow release against the fast one is large in the tail (the
            sustain). Each gap, scaled by its percentage, becomes gain, so quiet and loud hits are
            shaped alike. No threshold to set. */
        class TransientShaper final : public Effect
        {
        public:
            TransientShaper() : Effect (EffectType::transientShaper) {}
            void prepare (double sr, int) override { sampleRate = sr; outGlide.prepare (sr); mixGlide.prepare (sr); reset(); }
            void reset() noexcept override { fast = slowAttack = slowRelease = 0.0f; gainDb = 0.0f; outGlide.reset(); mixGlide.reset(); }

            void process (float* l, float* r, int n, const float*, const float*, double) noexcept override
            {
                const auto attackAmount = std::clamp (param (0), -1.0f, 1.0f);
                const auto sustainAmount = std::clamp (param (1), -1.0f, 1.0f);
                const auto outputTarget = dbToGain (param (2));
                const auto mixTarget = std::clamp (param (3), 0.0f, 1.0f);
                const auto quick = timeCoef (0.3f, sampleRate), mid = timeCoef (60.0f, sampleRate);
                const auto slowRise = timeCoef (25.0f, sampleRate), longFall = timeCoef (400.0f, sampleRate);
                const auto smooth = timeCoef (0.5f, sampleRate);
                for (int i = 0; i < n; ++i)
                {
                    const auto x = std::max (std::fabs (l[i]), std::fabs (r[i]));
                    fast += (x - fast) * (x > fast ? quick : mid);
                    slowAttack += (x - slowAttack) * (x > slowAttack ? slowRise : mid);
                    slowRelease += (x - slowRelease) * (x > slowRelease ? quick : longFall);
                    float target = 0.0f;
                    if (fast > 1.0e-5f)
                    {
                        const auto attackGap = std::max (0.0f, gainToDb (fast) - gainToDb (std::max (slowAttack, 1.0e-6f)));
                        const auto sustainGap = std::max (0.0f, gainToDb (slowRelease) - gainToDb (fast));
                        target = std::clamp (attackAmount * attackGap * 1.5f + sustainAmount * std::min (sustainGap, 24.0f), -18.0f, 18.0f);
                    }
                    gainDb += (target - gainDb) * smooth;
                    const auto output = outGlide.next (outputTarget);
                    const auto mix = mixGlide.next (mixTarget);
                    const auto g = dbToGain (gainDb) * output;
                    l[i] = l[i] * (1.0f - mix) + l[i] * g * mix;
                    r[i] = r[i] * (1.0f - mix) + r[i] * g * mix;
                }
            }

        private:
            double sampleRate = 48000.0;
            float fast = 0.0f, slowAttack = 0.0f, slowRelease = 0.0f, gainDb = 0.0f;
            Glide outGlide {}, mixGlide {};
        };

        // ---------------------------------------------------------------------------------- soft clipper
        /** Rounds peaks off before they reach the ceiling: straight below the knee, then a tanh
            curve that approaches the ceiling and never passes it. Softness moves the knee from the
            ceiling (0: a hard clip) down to the middle (1). Four times oversampling (Oversampler4,
            ADR-0099) suppresses fold-back aliasing when driven hard. */
        class SoftClipper final : public Effect
        {
        public:
            SoftClipper() : Effect (EffectType::softClipper) {}
            void prepare (double sr, int) override
            {
                for (auto& g : glides) g.prepare (sr);
                reset();
            }
            void reset() noexcept override
            {
                reduction.store (0.0f, std::memory_order_relaxed);
                for (auto& g : glides) g.reset();
                for (auto& o : over) o.clear();
                for (auto& d : dry) d.fill (0.0f);
                dryPos = 0;
            }

            int latencySamples() const noexcept override { return oversampling() ? Oversampler4::latency : 0; }

            /** The curve on a level already divided by the ceiling: |result| < 1 always. */
            static float shape (float u, float knee) noexcept
            {
                const auto a = std::fabs (u);
                if (a <= knee)
                    return u;
                const auto room = 1.0f - knee;
                const auto y = room <= 1.0e-4f ? 1.0f : knee + room * std::tanh ((a - knee) / room);
                return std::copysign (std::min (y, 1.0f), u);
            }

            void process (float* l, float* r, int n, const float*, const float*, double) noexcept override
            {
                const auto driveTarget = dbToGain (param (0));
                const auto ceilingTarget = dbToGain (std::clamp (param (1), -12.0f, 0.0f));
                const auto knee = 1.0f - 0.5f * std::clamp (param (2), 0.0f, 1.0f);
                const auto outputTarget = dbToGain (param (3));
                const auto mixTarget = std::clamp (param (4), 0.0f, 1.0f);
                const auto os = oversampling();
                if (os != wasOversampling)
                {
                    // Switched since the last block: start the filters and the dry delay clean, so
                    // no audio from before the switch comes out of them (audit L3).
                    for (auto& o : over) o.clear();
                    for (auto& d : dry) d.fill (0.0f);
                    dryPos = 0;
                    wasOversampling = os;
                }
                float deepest = 0.0f;
                float* io[2] = { l, r };
                auto moving = glides;   // both sides glide the same way from the same start
                auto clip = [&] (float driven, float ceil)
                {
                    const auto wet = shape (driven / ceil, knee) * ceil;
                    if (std::fabs (driven) > 1.0e-6f)
                        deepest = std::min (deepest, gainToDb (std::fabs (wet) / std::fabs (driven)));
                    return wet;
                };
                for (int c = 0; c < 2; ++c)
                {
                    auto& o = over[static_cast<size_t> (c)];
                    auto& d = dry[static_cast<size_t> (c)];
                    auto pos = dryPos;
                    moving = glides;
                    for (int i = 0; i < n; ++i)
                    {
                        const auto x = io[c][i];
                        const auto drive = moving[0].next (driveTarget), output = moving[1].next (outputTarget);
                        const auto mix = moving[2].next (mixTarget), ceiling = moving[3].next (ceilingTarget);
                        float wet = 0.0f, original = x;
                        if (os)
                        {
                            float fast[Oversampler4::factor];
                            o.upsample (x * drive, fast);
                            for (auto& v : fast)
                                v = clip (v, ceiling);
                            // The filter can ring a hair past the ceiling; a plain clip keeps the promise.
                            wet = std::clamp (o.downsample (fast), -ceiling, ceiling);
                            // The dry signal waits as long as the filters take.
                            original = d[static_cast<size_t> (pos)];
                            d[static_cast<size_t> (pos)] = x;
                            pos = (pos + 1) % Oversampler4::latency;
                        }
                        else
                            wet = clip (x * drive, ceiling);
                        io[c][i] = (original * (1.0f - mix) + wet * mix) * output;
                    }
                    if (c == 1)
                        dryPos = pos;
                }
                glides = moving;
                reduction.store (deepest, std::memory_order_relaxed);
            }

        private:
            [[nodiscard]] bool oversampling() const noexcept { return param (5) >= 0.5f; }
            bool wasOversampling = false;   // audio thread
            std::array<Glide, 4> glides {};  // drive, output, mix, ceiling; audio thread

            std::array<Oversampler4, 2> over {};
            std::array<std::array<float, Oversampler4::latency>, 2> dry {};
            int dryPos = 0;
        };
    }

    // -------------------------------------------------------------------------------------- public
    const char* toString (EffectType t) noexcept
    {
        switch (t)
        {
            case EffectType::eq:         return "eq";
            case EffectType::compressor: return "compressor";
            case EffectType::gate:       return "gate";
            case EffectType::limiter:    return "limiter";
            case EffectType::reverb:     return "reverb";
            case EffectType::delay:      return "delay";
            case EffectType::chorus:     return "chorus";
            case EffectType::saturator:  return "saturator";
            case EffectType::filter:     return "filter";
            case EffectType::phaser:     return "phaser";
            case EffectType::pitchShift: return "pitchShift";
            case EffectType::studioEq:   return "studioEq";
            case EffectType::deEsser:    return "deEsser";
            case EffectType::transientShaper: return "transientShaper";
            case EffectType::softClipper: return "softClipper";
            case EffectType::fetCompressor: return "fetCompressor";
            case EffectType::optoLeveler: return "optoLeveler";
            case EffectType::spaceReverb: return "spaceReverb";
            case EffectType::echoDelay: return "echoDelay";
            case EffectType::mrToneEq:   return "mrToneEq";
            case EffectType::mrTuner:    return "mrTuner";
            case EffectType::mrUtility:  return "mrUtility";
            case EffectType::mrGlue:     return "mrGlue";
            case EffectType::mrMuComp:   return "mrMuComp";
            case EffectType::mrDiodeCrush: return "mrDiodeCrush";
            case EffectType::mrCompero:  return "mrCompero";
            case EffectType::mrOss:      return "mrOss";
            case EffectType::mrMultiComp: return "mrMultiComp";
            case EffectType::mrDoubler:  return "mrDoubler";
            case EffectType::mrAutoPitch: return "mrAutoPitch";
            case EffectType::mrDenoise:  return "mrDenoise";
            case EffectType::mrFlanger:  return "mrFlanger";
            case EffectType::mrTremolo:  return "mrTremolo";
            case EffectType::mrAmp:      return "mrAmp";
            case EffectType::mrToneShaper: return "mrToneShaper";
            case EffectType::mrPoorManTec: return "mrPoorManTec";
            case EffectType::mrSolidEq:    return "mrSolidEq";
            case EffectType::mrTape:       return "mrTape";
            case EffectType::mrVocalRider: return "mrVocalRider";
            case EffectType::mrSpectralDelay: return "mrSpectralDelay";
            case EffectType::mrGranular: return "mrGranular";
            case EffectType::mrBritie:   return "mrBritie";
            case EffectType::mrMachinist: return "mrMachinist";
            case EffectType::mrBoss:      return "mrBoss";
            case EffectType::mrFabPi:     return "mrFabPi";
            case EffectType::mrSoother:   return "mrSoother";
            case EffectType::mrLovendor:  return "mrLovendor";
            case EffectType::mrAir:       return "mrAir";
            case EffectType::mrClarAir:   return "mrClarAir";
        }
        return "eq";
    }

    const char* displayName (EffectType t) noexcept
    {
        switch (t)
        {
            case EffectType::eq:         return "Mr EQ";
            case EffectType::compressor: return "Mr Compressor";
            case EffectType::gate:       return "Mr Gate";
            case EffectType::limiter:    return "Mr Limiter";
            case EffectType::reverb:     return "Mr Reverb";
            case EffectType::delay:      return "Mr Delay";
            case EffectType::chorus:     return "Mr Chorus";
            case EffectType::saturator:  return "Mr Saturator";
            case EffectType::filter:     return "Mr Low-pass filter";
            case EffectType::phaser:     return "Mr Phaser";
            case EffectType::pitchShift: return "Mr Pitch shifter";
            case EffectType::studioEq:   return "Mr Studio EQ";
            case EffectType::deEsser:    return "Mr De-esser";
            case EffectType::transientShaper: return "Mr Transient shaper";
            case EffectType::softClipper: return "Mr Soft clipper";
            case EffectType::fetCompressor: return "Mr FET";
            case EffectType::optoLeveler: return "Mr Opto";
            case EffectType::spaceReverb: return "Mr Space reverb";
            case EffectType::echoDelay: return "Mr Echo delay";
            case EffectType::mrToneEq:   return "Mr Tone EQ";
            case EffectType::mrTuner:    return "Mr Tuner";
            case EffectType::mrUtility:  return "Mr Utility";
            case EffectType::mrGlue:     return "Mr Glue";
            case EffectType::mrMuComp:   return "Mr MUComp";
            case EffectType::mrDiodeCrush: return "Mr Di-ODECrush";
            case EffectType::mrCompero:  return "Mr Compero";
            case EffectType::mrOss:      return "Mr OSS";
            case EffectType::mrMultiComp: return "Mr MultiComp";
            case EffectType::mrDoubler:  return "Mr Doubler";
            case EffectType::mrAutoPitch: return "Mr Vocal PitchTune";
            case EffectType::mrDenoise:  return "Mr Denoise";
            case EffectType::mrFlanger:  return "Mr Flanger";
            case EffectType::mrTremolo:  return "Mr Tremolo";
            case EffectType::mrAmp:      return "Mr Amp";
            case EffectType::mrToneShaper: return "Mr Tone Shaper";
            case EffectType::mrPoorManTec: return "Mr PoorMan Tec";
            case EffectType::mrSolidEq:    return "Mr Solid-EQ";
            case EffectType::mrTape:       return "Mr Tape";
            case EffectType::mrVocalRider: return "Mr Vocal Rider";
            case EffectType::mrSpectralDelay: return "Mr Spectral Delay";
            case EffectType::mrGranular: return "Mr Granular";
            case EffectType::mrBritie:   return "Mr Britie";
            case EffectType::mrMachinist: return "Mr Machinist";
            case EffectType::mrBoss:      return "Mr Boss";
            case EffectType::mrFabPi:     return "Mr. Fab-pi";
            case EffectType::mrSoother:   return "Mr. Soother";
            case EffectType::mrLovendor:  return "Mr Lovendor";
            case EffectType::mrAir:       return "Mr Air";
            case EffectType::mrClarAir:   return "Mr ClarAir";
        }
        return "Mr EQ";
    }

    const char* describe (EffectType t) noexcept
    {
        switch (t)
        {
            case EffectType::eq:         return "Low and high cut, low shelf, one bell, high shelf.";
            case EffectType::compressor: return "Evens out level. Can be keyed from another channel (sidechain).";
            case EffectType::gate:       return "Silences the signal below a threshold. Can be keyed from another channel.";
            case EffectType::limiter:    return "Look-ahead true-peak limiter: neither samples nor the peaks between them pass the ceiling. Adds about 1.8 ms of delay.";
            case EffectType::reverb:     return "Stereo room and hall reverb with pre-delay.";
            case EffectType::delay:      return "Echo, synced to the tempo or free in milliseconds, optional ping-pong.";
            case EffectType::chorus:     return "Two modulated voices for width and movement.";
            case EffectType::saturator:  return "Warm tape-style drive with a tone filter.";
            case EffectType::filter:     return "Resonant low-pass filter, 12 or 24 dB per octave, for sweeps and darkening.";
            case EffectType::phaser:     return "Sweeping notches from six all-pass stages, with feedback for resonance.";
            case EffectType::pitchShift: return "Shifts pitch by semitones and cents, keeping the timing.";
            case EffectType::studioEq:   return "Low and high cut, low and high shelf, five bells and a dynamic band that moves only when a range gets loud.";
            case EffectType::deEsser:    return "Turns down harsh s and t sounds above a frequency when they pass the threshold.";
            case EffectType::transientShaper: return "Makes the start of each hit punchier or softer and its tail longer or shorter, at any level.";
            case EffectType::softClipper: return "Rounds off peaks below a ceiling for loudness without a limiter's pumping.";
            case EffectType::fetCompressor: return "Fast peak catcher with bite: drive the input into it, attack and release 1 to 7 (7 fastest), ratios up to All.";
            case EffectType::optoLeveler: return "Slow, smooth leveler for whole phrases: peak reduction and gain, a release that follows the music.";
            case EffectType::spaceReverb: return "Reverb for a return bus: room, chamber, plate, hall, spring or ambience, with return filters and ducking.";
            case EffectType::echoDelay: return "Delay for a return bus: mono, stereo, ping-pong or doubler, in digital, analog, tape or lo-fi character, with ducking.";
            case EffectType::mrToneEq:   return "Transformer-balanced active Baxandall EQ: broad musical low and high shelves with gain-compensated output transformer drive.";
            case EffectType::mrTuner:    return "Monophonic instrument tuner: real-time note, octave, center-zero cents meter, A4 reference (430-450 Hz) and click-free mute.";
            case EffectType::mrUtility:  return "Zero-latency utility: calibrated trim, stereo width, balance, independent L/R polarity invert, mono collapse, L/R swap and phase correlation.";
            case EffectType::mrGlue:     return "Stereo-linked VCA bus compressor: stepped 2/4/10 ratios, dual-stage Auto release, sidechain HPF, makeup and parallel mix.";
            case EffectType::mrMuComp:   return "Zero-latency Vari-Mu tube dynamics compressor (ADAA): input drive, continuous DC Bias ratio/knee morph, 6-step time constant, sidechain HPF, external key and parallel mix.";
            case EffectType::mrDiodeCrush: return "Zero-latency diode-bridge compressor (no oversampling): embedded ADAA analog grit, stepped ratio/attack/recovery, 10-200 Hz SC filter, clean makeup and parallel mix.";
            case EffectType::mrCompero:  return "Dual-stage serial compressor with blendable VCA, FET and OPTO circuits per stage, Stage 2 external sidechain, gain-compensated drive and 4x oversampling.";
            case EffectType::mrOss:      return "Variable-mu tube feedback limiting amplifier: gain-compensated input drive, 4-control detector (HPF, Mid bell, HF comp), switchable interstage transformer, external key, parallel mix and 4x oversampling.";
            case EffectType::mrMultiComp: return "3-band Linkwitz-Riley (LR4) phase-matched multiband compressor with per-band solo, bypass and live gain-reduction meters.";
            case EffectType::mrDoubler:  return "Dual-voice vocal doubler with independent L/R micro-delay, signed cents detune, slow drift, wet HPF, stereo width and mono check.";
            case EffectType::mrAutoPitch: return "Real-time monophonic vocal pitch correction and note editing with automatic Song Info key sync, vibrato retention, slide protection and sustain release.";
            case EffectType::mrDenoise:  return "Stationary spectral noise reducer (1024-pt STFT OLA) with explicit Learn Noise profile, capped reduction, smoothing and safe Noise-Only audition.";
            case EffectType::mrFlanger:  return "Zero-latency stereo comb flanger with free Hz or tempo-synced LFO, cubic fractional delay, bounded bipolar feedback and stereo phase.";
            case EffectType::mrTremolo:  return "Zero-latency beat-locked Tremolo and constant-power (-3 dB) AutoPan modulator with 4 click-free waveforms and stereo phase.";
            case EffectType::mrAmp:      return "4x oversampled guitar amp and original built-in cabinet simulator (Clean, Edge, Driven) with 3-band tone stack, Presence and Cab Bypass.";
            case EffectType::mrToneShaper: return "Zero-latency linear passive tone shaper (Tone, Body, Output, I/O) with nominal 20 dB passive loss cleanly recovered to exact unity.";
            case EffectType::mrPoorManTec: return "Zero-latency Passive Program Equalizer (no oversampling): simultaneous LF boost/atten shelves, shared HF selector, TP Drive line amp and clean Output.";
            case EffectType::mrSolidEq:    return "4-band console channel EQ (Brown/Black proportional-Q curves, 18 dB/oct HPF, 12 dB/oct LPF, LF/HF Bell switches, compensated Drive, Mr 1x/4x OS).";
            case EffectType::mrTape:       return "4x oversampled magnetic tape machine (7.5/15/30 IPS, head bump, HF roll-off, hysteresis saturation, deterministic wow/flutter, silent-by-default hiss).";
            case EffectType::mrVocalRider: return "Offline phrase-aware vocal gain rider and zero-latency real-time sidechain rider with pause hold, breath guard and automation commit.";
            case EffectType::mrSpectralDelay: return "Zero-latency 3-region multiband spectral delay with independent Low, Mid and High delay times (ms or tempo sync), bounded feedback, region gain, smooth glide and tail policy.";
            case EffectType::mrGranular: return "Bounded-memory live granular texture cloud with Capture Hold, persisted held buffer, deterministic random seed, pitch, grain size, density, position and stereo spread.";
            case EffectType::mrBritie:   return "Classic British channel strip and dynamics: switchable front-end preamp and filters, 3-band console EQ, stereo-linked compressor and limiter with 3-band sidechain EQ, external key, parallel mix and per-stage 4x oversampling.";
            case EffectType::mrMachinist: return "Vintage tube-driven tape machine with level-matched input, 7.5/15 IPS, linked wow/flutter, calibrated hiss, and bias";
            case EffectType::mrBoss:      return "Mid-frequency targeted saturator and harmonic sweetener with 6 tonal voicings";
            case EffectType::mrFabPi:     return "24-band mastering and mixing equalizer with dynamic EQ, spectral dynamics, linear phase, and analyzer";
            case EffectType::mrSoother:   return "Adaptive resonance control: finds ringing and harsh frequencies and cuts them only while they stick out. Eight sensitivity bands, Soft and Hard behaviour, M/S, external key, Delta and zero-latency tracking.";
            case EffectType::mrLovendor:  return "Add DI color and low-end harmonics in parallel, then trim the result.";
            case EffectType::mrAir:       return "Add presence and air with two dials that ease off when the sound is already bright.";
            case EffectType::mrClarAir:   return "Shape the top end with two parallel shelves, in stereo, left and right, or Mid-Side.";
        }
        return "";
    }

    std::optional<EffectType> effectTypeFromString (std::string_view s) noexcept
    {
        for (const auto t : allEffectTypes)
            if (s == toString (t))
                return t;
        if (s == "mr_compero" || s == "native:mr_compero")
            return EffectType::mrCompero;
        if (s == "mr_oss" || s == "native:mr_oss")
            return EffectType::mrOss;
        if (s == "mr_britie" || s == "native:mr_britie")
            return EffectType::mrBritie;
        if (s == "mr_machinist" || s == "native:mr_machinist")
            return EffectType::mrMachinist;
        if (s == "mr_boss" || s == "native:mr_boss")
            return EffectType::mrBoss;
        if (s == "mrFabPi" || s == "mr_fab_pi" || s == "native:mr_fab_pi")
            return EffectType::mrFabPi;
        if (s == "mrSoother" || s == "mr_soother" || s == "native:mr_soother")
            return EffectType::mrSoother;
        if (s == "mr_lovendor" || s == "native:mr_lovendor")
            return EffectType::mrLovendor;
        if (s == "mr_air" || s == "native:mr_air")
            return EffectType::mrAir;
        if (s == "mr_clar_air" || s == "native:mr_clar_air")
            return EffectType::mrClarAir;
        return std::nullopt;
    }

    bool isRetiredNativeEffectId (std::string_view s) noexcept
    {
        return s == "mrVocalStudio" || s == "mr_vocal_studio" || s == "native:mr_vocal_studio";
    }

    const char* retiredNativeEffectLabel (std::string_view s) noexcept
    {
        return isRetiredNativeEffectId (s) ? "Mr. Vocal Studio (legacy built-in, unavailable)" : nullptr;
    }

    bool supportsSidechain (EffectType t) noexcept
    {
        return t == EffectType::compressor || t == EffectType::gate || t == EffectType::fetCompressor || t == EffectType::optoLeveler
            || t == EffectType::mrGlue || t == EffectType::mrMuComp || t == EffectType::mrCompero || t == EffectType::mrOss || t == EffectType::mrBritie || t == EffectType::mrVocalRider || t == EffectType::spaceReverb || t == EffectType::echoDelay || t == EffectType::mrFabPi || t == EffectType::mrSoother;
    }

    const std::vector<ParamSpec>& paramSpecs (EffectType t)
    {
        switch (t)
        {
            case EffectType::eq:         return mrEq::specs();
            case EffectType::compressor: return compressorSpecs;
            case EffectType::gate:       return gateSpecs;
            case EffectType::limiter:    return limiterSpecs;
            case EffectType::reverb:     return mrReverb::specs();
            case EffectType::delay:      return delaySpecs;
            case EffectType::chorus:     return chorusSpecs;
            case EffectType::saturator:  return saturatorSpecs;
            case EffectType::filter:     return filterSpecs;
            case EffectType::phaser:     return phaserSpecs;
            case EffectType::pitchShift: return pitchShiftSpecs;
            case EffectType::studioEq:   return studioEq::specs();
            case EffectType::deEsser:    return deEsser::specs();
            case EffectType::transientShaper: return transientSpecs;
            case EffectType::softClipper: return softClipperSpecs;
            case EffectType::fetCompressor: return fet::specs();
            case EffectType::optoLeveler: return opto::specs();
            case EffectType::spaceReverb: return space::specs();
            case EffectType::echoDelay: return echo::specs();
            case EffectType::mrToneEq:   return mrToneEq::specs();
            case EffectType::mrTuner:    return mrTuner::specs();
            case EffectType::mrUtility:  return mrUtility::specs();
            case EffectType::mrGlue:     return mrGlue::specs();
            case EffectType::mrMuComp:   return mrMuComp::specs();
            case EffectType::mrDiodeCrush: return mrDiodeCrush::specs();
            case EffectType::mrCompero:  return mrCompero::specs();
            case EffectType::mrOss:      return mrOss::specs();
            case EffectType::mrMultiComp: return mrMultiComp::specs();
            case EffectType::mrDoubler:  return mrDoubler::specs();
            case EffectType::mrAutoPitch: return mrAutoPitch::specs();
            case EffectType::mrDenoise:  return mrDenoise::specs();
            case EffectType::mrFlanger:  return mrFlanger::specs();
            case EffectType::mrTremolo:  return mrTremolo::specs();
            case EffectType::mrAmp:      return mrAmp::specs();
            case EffectType::mrToneShaper: return mrToneShaper::specs();
            case EffectType::mrPoorManTec: return mrPoorManTec::specs();
            case EffectType::mrSolidEq:    return mrSolidEq::specs();
            case EffectType::mrTape:       return mrTape::specs();
            case EffectType::mrVocalRider: return vocalRider::specs();
            case EffectType::mrSpectralDelay: return spectralDelay::specs();
            case EffectType::mrGranular: return granular::specs();
            case EffectType::mrBritie:   return mrBritie::specs();
            case EffectType::mrMachinist: return mrMachinist::specs();
            case EffectType::mrBoss:      return mrBoss::specs();
            case EffectType::mrFabPi:     return mrFabPi::specs();
            case EffectType::mrSoother:   return mrSoother::specs();
            case EffectType::mrLovendor:  return mrLovendor::specs();
            case EffectType::mrAir:       return mrAir::specs();
            case EffectType::mrClarAir:   return mrClarAir::specs();
        }
        return mrEq::specs();
    }

    int paramIndex (EffectType t, std::string_view id) noexcept
    {
        const auto& specs = paramSpecs (t);
        for (size_t i = 0; i < specs.size(); ++i)
            if (id == specs[i].id)
                return static_cast<int> (i);
        return -1;
    }

    int choiceCount (const ParamSpec& spec) noexcept
    {
        if (spec.choices == nullptr || *spec.choices == '\0')
            return 0;
        return 1 + static_cast<int> (std::count (spec.choices, spec.choices + std::char_traits<char>::length (spec.choices), '|'));
    }

    std::string choiceName (const ParamSpec& spec, float index)
    {
        const auto count = choiceCount (spec);
        if (count == 0)
            return {};
        const float safeIndex = std::isfinite (index)
            ? std::clamp (index, 0.0f, static_cast<float> (count - 1))
            : 0.0f;
        auto wanted = std::clamp (static_cast<int> (std::lround (safeIndex)), 0, count - 1);
        std::string_view all (spec.choices);
        while (wanted-- > 0)
            all.remove_prefix (all.find ('|') + 1);
        return std::string (all.substr (0, all.find ('|')));
    }

    Effect::Effect (EffectType t) : effectType (t)
    {
        const auto& specs = paramSpecs (t);
        for (size_t i = 0; i < params.size(); ++i)
            params[i].store (i < specs.size() ? specs[i].defaultValue : 0.0f);
    }

    void Effect::setParam (int index, float value) noexcept
    {
        const auto& specs = paramSpecs (effectType);
        if (index < 0 || index >= static_cast<int> (specs.size()) || ! std::isfinite (value))
            return;
        const auto& s = specs[static_cast<size_t> (index)];
        params[static_cast<size_t> (index)].store (std::clamp (value, s.min, s.max), std::memory_order_relaxed);
    }

    float Effect::param (int index) const noexcept
    {
        return index >= 0 && index < maxParams ? params[static_cast<size_t> (index)].load (std::memory_order_relaxed) : 0.0f;
    }

    std::unique_ptr<Effect> createEffect (EffectType t)
    {
        switch (t)
        {
            case EffectType::eq:         return mrEq::create();
            case EffectType::compressor: return std::make_unique<Compressor>();
            case EffectType::gate:       return std::make_unique<Gate>();
            case EffectType::limiter:    return std::make_unique<Limiter>();
            case EffectType::reverb:     return mrReverb::create();
            case EffectType::delay:      return std::make_unique<Delay>();
            case EffectType::chorus:     return std::make_unique<Chorus>();
            case EffectType::saturator:  return std::make_unique<Saturator>();
            case EffectType::filter:     return std::make_unique<Filter>();
            case EffectType::phaser:     return std::make_unique<Phaser>();
            case EffectType::pitchShift: return std::make_unique<PitchShift>();
            case EffectType::studioEq:   return studioEq::create();
            case EffectType::deEsser:    return deEsser::create();
            case EffectType::transientShaper: return std::make_unique<TransientShaper>();
            case EffectType::softClipper: return std::make_unique<SoftClipper>();
            case EffectType::fetCompressor: return fet::create();
            case EffectType::optoLeveler: return opto::create();
            case EffectType::spaceReverb: return space::create();
            case EffectType::echoDelay: return echo::create();
            case EffectType::mrToneEq:   return mrToneEq::create();
            case EffectType::mrTuner:    return mrTuner::create();
            case EffectType::mrUtility:  return mrUtility::create();
            case EffectType::mrGlue:     return mrGlue::create();
            case EffectType::mrMuComp:   return mrMuComp::create();
            case EffectType::mrDiodeCrush: return mrDiodeCrush::create();
            case EffectType::mrCompero:  return mrCompero::create();
            case EffectType::mrOss:      return mrOss::create();
            case EffectType::mrMultiComp: return mrMultiComp::create();
            case EffectType::mrDoubler:  return mrDoubler::create();
            case EffectType::mrAutoPitch: return mrAutoPitch::create();
            case EffectType::mrDenoise:  return mrDenoise::create();
            case EffectType::mrFlanger:  return mrFlanger::create();
            case EffectType::mrTremolo:  return mrTremolo::create();
            case EffectType::mrAmp:      return mrAmp::create();
            case EffectType::mrToneShaper: return mrToneShaper::create();
            case EffectType::mrPoorManTec: return mrPoorManTec::create();
            case EffectType::mrSolidEq:    return mrSolidEq::create();
            case EffectType::mrTape:       return mrTape::create();
            case EffectType::mrVocalRider: return vocalRider::create();
            case EffectType::mrSpectralDelay: return spectralDelay::create();
            case EffectType::mrGranular: return granular::create();
            case EffectType::mrBritie:   return mrBritie::create();
            case EffectType::mrMachinist: return mrMachinist::create();
            case EffectType::mrBoss:      return mrBoss::create();
            case EffectType::mrFabPi:     return mrFabPi::create();
            case EffectType::mrSoother:   return mrSoother::create();
            case EffectType::mrLovendor:  return mrLovendor::create();
            case EffectType::mrAir:       return mrAir::create();
            case EffectType::mrClarAir:   return mrClarAir::create();
        }
        return nullptr;
    }

    namespace mrCompressor
    {
        Telemetry readTelemetry (const Effect& fx) noexcept
        {
            if (fx.type() != EffectType::compressor)
                return {};
            return static_cast<const Compressor&> (fx).snapshotTelemetry();
        }

        int readHistory (const Effect& fx, HistoryBin* dest, int maxBins) noexcept
        {
            if (fx.type() != EffectType::compressor)
                return 0;
            return static_cast<const Compressor&> (fx).copyHistory (dest, maxBins);
        }
    }
}
