#include <ms/dsp/MrSpectralDelay.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace ms::dsp::spectralDelay
{
    namespace
    {
        constexpr double pi = 3.14159265358979323846;
        constexpr double maxDelaySeconds = 2.05;
        constexpr float maxFeedbackLinear = 0.90f;   // strictly bounded below unity for guaranteed decay
        constexpr char syncChoices[] = "1/16|1/8T|1/8|1/8D|1/4T|1/4|1/4D|1/2|1/1";
        constexpr char tailChoices[] = "Natural Decay|Clear on Stop";

        struct Biquad
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
            double z1 = 0.0, z2 = 0.0;

            void reset() noexcept { z1 = z2 = 0.0; }

            void setLowpass (double fc, double sr, double q = 0.7071067811865476) noexcept
            {
                const double w0 = 2.0 * pi * std::clamp (fc, 20.0, sr * 0.45) / sr;
                const double c = std::cos (w0);
                const double s = std::sin (w0);
                const double alpha = s / (2.0 * q);
                const double a0 = 1.0 + alpha;
                b0 = ((1.0 - c) * 0.5) / a0;
                b1 = (1.0 - c) / a0;
                b2 = ((1.0 - c) * 0.5) / a0;
                a1 = (-2.0 * c) / a0;
                a2 = (1.0 - alpha) / a0;
            }

            void setHighpass (double fc, double sr, double q = 0.7071067811865476) noexcept
            {
                const double w0 = 2.0 * pi * std::clamp (fc, 20.0, sr * 0.45) / sr;
                const double c = std::cos (w0);
                const double s = std::sin (w0);
                const double alpha = s / (2.0 * q);
                const double a0 = 1.0 + alpha;
                b0 = ((1.0 + c) * 0.5) / a0;
                b1 = (-(1.0 + c)) / a0;
                b2 = ((1.0 + c) * 0.5) / a0;
                a1 = (-2.0 * c) / a0;
                a2 = (1.0 - alpha) / a0;
            }

            // 2nd-order Linkwitz-Riley phase-matching allpass (matches cascaded Butterworth LP+HP phase).
            void setAllpass (double fc, double sr) noexcept
            {
                const double w0 = 2.0 * pi * std::clamp (fc, 20.0, sr * 0.45) / sr;
                const double c = std::cos (w0);
                const double s = std::sin (w0);
                const double alpha = s / (2.0 * 0.7071067811865476);
                const double a0 = 1.0 + alpha;
                b0 = (1.0 - alpha) / a0;
                b1 = (-2.0 * c) / a0;
                b2 = (1.0 + alpha) / a0;
                a1 = b1;
                a2 = b0;
            }

            inline float process (float x) noexcept
            {
                const double in = static_cast<double> (x);
                const double out = b0 * in + z1;
                z1 = b1 * in - a1 * out + z2;
                z2 = b2 * in - a2 * out;
                return static_cast<float> (out);
            }
        };

        /** Complementary Linkwitz-Riley 4th-order (24 dB/oct) 3-band splitter per mono channel:
            Low + Mid + High sums with flat 0 dB magnitude across the full audio spectrum and 0 extra latency. */
        struct LR4Splitter3
        {
            Biquad lp1a, lp1b, hp1a, hp1b;
            Biquad lp2a, lp2b, hp2a, hp2b;
            Biquad apLow;

            void reset() noexcept
            {
                lp1a.reset(); lp1b.reset(); hp1a.reset(); hp1b.reset();
                lp2a.reset(); lp2b.reset(); hp2a.reset(); hp2b.reset();
                apLow.reset();
            }

            void setCrossovers (double f1, double f2, double sr) noexcept
            {
                lp1a.setLowpass (f1, sr);  lp1b.setLowpass (f1, sr);
                hp1a.setHighpass (f1, sr); hp1b.setHighpass (f1, sr);
                lp2a.setLowpass (f2, sr);  lp2b.setLowpass (f2, sr);
                hp2a.setHighpass (f2, sr); hp2b.setHighpass (f2, sr);
                apLow.setAllpass (f2, sr);
            }

            inline void split (float x, float& low, float& mid, float& high) noexcept
            {
                const float loRaw = lp1b.process (lp1a.process (x));
                const float hiRaw = hp1b.process (hp1a.process (x));
                low  = apLow.process (loRaw);
                mid  = lp2b.process (lp2a.process (hiRaw));
                high = hp2b.process (hp2a.process (hiRaw));
            }
        };

        struct BandDelayLine
        {
            std::vector<float> bufL;
            std::vector<float> bufR;
            int mask = 0;
            int writePos = 0;
            double currentDelaySamples = 4800.0;
            float currentFb = 0.35f;
            float currentGain = 1.0f;
            bool primed = false;

            void prepare (double sr)
            {
                const int need = static_cast<int> (std::ceil (sr * maxDelaySeconds)) + 16;
                int cap = 1;
                while (cap < need)
                    cap <<= 1;
                bufL.assign (static_cast<size_t> (cap), 0.0f);
                bufR.assign (static_cast<size_t> (cap), 0.0f);
                mask = cap - 1;
                reset();
            }

            void clearBuffers() noexcept
            {
                std::fill (bufL.begin(), bufL.end(), 0.0f);
                std::fill (bufR.begin(), bufR.end(), 0.0f);
                writePos = 0;
            }

            void reset() noexcept
            {
                clearBuffers();
                primed = false;
            }

            inline void readCubic (double delaySmp, float& outL, float& outR) const noexcept
            {
                const double maxD = static_cast<double> (mask - 4);
                const double d = std::clamp (delaySmp, 1.0, maxD);
                const double readPos = static_cast<double> (writePos) - d;
                const int i1 = static_cast<int> (std::floor (readPos));
                const float frac = static_cast<float> (readPos - static_cast<double> (i1));
                const int idx0 = (i1 - 1) & mask;
                const int idx1 = i1 & mask;
                const int idx2 = (i1 + 1) & mask;
                const int idx3 = (i1 + 2) & mask;

                auto interp = [frac] (float y0, float y1, float y2, float y3) noexcept -> float
                {
                    const float c0 = y1;
                    const float c1 = 0.5f * (y2 - y0);
                    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
                    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
                    return ((c3 * frac + c2) * frac + c1) * frac + c0;
                };

                outL = interp (bufL[static_cast<size_t> (idx0)], bufL[static_cast<size_t> (idx1)],
                               bufL[static_cast<size_t> (idx2)], bufL[static_cast<size_t> (idx3)]);
                outR = interp (bufR[static_cast<size_t> (idx0)], bufR[static_cast<size_t> (idx1)],
                               bufR[static_cast<size_t> (idx2)], bufR[static_cast<size_t> (idx3)]);
            }

            inline void processSample (float inL, float inR,
                                       double targetDelaySmp, float targetFb, float targetGain,
                                       double delayAlpha, float paramAlpha, float tailGate,
                                       float& wetL, float& wetR) noexcept
            {
                if (! primed)
                {
                    currentDelaySamples = targetDelaySmp;
                    currentFb = targetFb;
                    currentGain = targetGain;
                    primed = true;
                }
                else
                {
                    currentDelaySamples += (targetDelaySmp - currentDelaySamples) * delayAlpha;
                    currentFb += (targetFb - currentFb) * paramAlpha;
                    currentGain += (targetGain - currentGain) * paramAlpha;
                }

                float dL = 0.0f, dR = 0.0f;
                readCubic (currentDelaySamples, dL, dR);
                dL *= tailGate;
                dR *= tailGate;

                // Soft safety saturation inside feedback loop keeps extreme input/feedback bounded and finite.
                const float fbL = std::tanh (inL + dL * currentFb);
                const float fbR = std::tanh (inR + dR * currentFb);
                bufL[static_cast<size_t> (writePos)] = std::isfinite (fbL) ? fbL : 0.0f;
                bufR[static_cast<size_t> (writePos)] = std::isfinite (fbR) ? fbR : 0.0f;
                writePos = (writePos + 1) & mask;

                wetL = dL * currentGain;
                wetR = dR * currentGain;
            }
        };

        /** Preallocated lock-free SPSC ring buffer and peak accumulator for off-audio-thread UI analysis. */
        struct AnalysisTap
        {
            static constexpr std::size_t capacity = 8192;
            static constexpr std::size_t mask = capacity - 1;

            std::array<float, capacity> preL {};
            std::array<float, capacity> preR {};
            std::array<float, capacity> postL {};
            std::array<float, capacity> postR {};

            mutable std::atomic<int> subscribers { 0 };
            std::atomic<std::uint64_t> writePos { 0 };
            std::atomic<std::uint64_t> generation { 0 };
            std::atomic<double> sampleRate { 48000.0 };
            mutable std::atomic<float> peakHoldL { 0.0f };
            mutable std::atomic<float> peakHoldR { 0.0f };
            mutable std::array<std::atomic<float>, numRegions> bandEnergyHold {};

            void reset (double sr) noexcept
            {
                generation.fetch_add (1, std::memory_order_acq_rel);
                sampleRate.store (sr, std::memory_order_relaxed);
                writePos.store (0, std::memory_order_release);
                peakHoldL.store (0.0f, std::memory_order_relaxed);
                peakHoldR.store (0.0f, std::memory_order_relaxed);
                for (auto& e : bandEnergyHold)
                    e.store (0.0f, std::memory_order_relaxed);
                preL.fill (0.0f);
                preR.fill (0.0f);
                postL.fill (0.0f);
                postR.fill (0.0f);
                generation.fetch_add (1, std::memory_order_release);
            }

            static void atomicMax (std::atomic<float>& target, float candidate) noexcept
            {
                float cur = target.load (std::memory_order_relaxed);
                while (candidate > cur
                       && ! target.compare_exchange_weak (cur, candidate, std::memory_order_relaxed))
                {
                }
            }
        };

        [[nodiscard]] float outputDbToLinear (float db) noexcept
        {
            const float clamped = std::clamp (db, -18.0f, 18.0f);
            if (clamped == 0.0f)
                return 1.0f;
            return std::pow (10.0f, clamped / 20.0f);
        }

        class MrSpectralDelayEffect final : public Effect
        {
        public:
            MrSpectralDelayEffect()
                : Effect (EffectType::mrSpectralDelay),
                  tap (std::make_unique<AnalysisTap>())
            {
            }

            [[nodiscard]] const AnalysisTap& analysisTap() const noexcept { return *tap; }

            void prepare (double sr, int /*maximumBlockSize*/) override
            {
                sampleRate = sr > 0.0 ? sr : 48000.0;
                for (auto& b : bands)
                    b.prepare (sampleRate);
                lastLowMidHz = -1.0;
                lastMidHighHz = -1.0;
                reset();
            }

            void reset() noexcept override
            {
                splitL.reset();
                splitR.reset();
                for (auto& b : bands)
                    b.reset();
                mixSmoothed = std::clamp (param (pMix) * 0.01f, 0.0f, 1.0f);
                mixPrimed = false;
                outputSmoothed = outputDbToLinear (param (pOutputGainDb));
                outputPrimed = false;
                tailGate = 1.0f;
                tailClearing = false;
                haveLastTransport = false;
                lastPlaying = false;
                lastBeat = 0.0;
                if (tap != nullptr)
                    tap->reset (sampleRate);
            }

            void setTransportBeat (double beat, bool playing) noexcept override
            {
                const bool clearOnStop = param (pTailPolicy) >= 0.5f;
                if (clearOnStop && haveLastTransport)
                {
                    const bool stopped = lastPlaying && ! playing;
                    const bool jumped = playing && std::fabs (beat - lastBeat) > 0.25;
                    if (stopped || jumped)
                        tailClearing = true;
                }
                if (playing && ! lastPlaying)
                    tailClearing = false;
                lastBeat = beat;
                lastPlaying = playing;
                haveLastTransport = true;
            }

            void process (float* left, float* right, int numSamples,
                          const float* /*sidechainL*/, const float* /*sidechainR*/, double bpm) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0)
                    return;

                const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
                const double fLowMid = std::clamp (static_cast<double> (param (pLowMidHz)), 60.0, 1200.0);
                const double fMidHigh = std::clamp (static_cast<double> (param (pMidHighHz)), std::max (fLowMid + 120.0, 1000.0), 12000.0);
                if (std::fabs (fLowMid - lastLowMidHz) > 0.1 || std::fabs (fMidHigh - lastMidHighHz) > 0.1)
                {
                    splitL.setCrossovers (fLowMid, fMidHigh, sr);
                    splitR.setCrossovers (fLowMid, fMidHigh, sr);
                    lastLowMidHz = fLowMid;
                    lastMidHighHz = fMidHigh;
                }

                const bool syncMode = param (pSync) >= 0.5f;
                const double safeBpm = (std::isfinite (bpm) && bpm >= 20.0 && bpm <= 300.0) ? bpm : 120.0;
                const double glideSec = std::clamp (static_cast<double> (param (pGlideMs)), 5.0, 250.0) * 0.001;
                const double delayAlpha = 1.0 - std::exp (-1.0 / (glideSec * sr));
                const float paramAlpha = static_cast<float> (1.0 - std::exp (-1.0 / (0.015 * sr)));
                const float clearStep = 1.0f / std::max (1.0f, static_cast<float> (0.010 * sr));

                const std::array<double, numRegions> targetDelaySmp {
                    regionDelayMs (syncMode, param (pLowMs),  static_cast<int> (std::lround (param (pLowSync))),  safeBpm) * 0.001 * sr,
                    regionDelayMs (syncMode, param (pMidMs),  static_cast<int> (std::lround (param (pMidSync))),  safeBpm) * 0.001 * sr,
                    regionDelayMs (syncMode, param (pHighMs), static_cast<int> (std::lround (param (pHighSync))), safeBpm) * 0.001 * sr
                };
                const std::array<float, numRegions> targetFb {
                    std::clamp (param (pLowFb)  * 0.01f, 0.0f, maxFeedbackLinear),
                    std::clamp (param (pMidFb)  * 0.01f, 0.0f, maxFeedbackLinear),
                    std::clamp (param (pHighFb) * 0.01f, 0.0f, maxFeedbackLinear)
                };
                auto dbToGain = [] (float db) noexcept -> float
                {
                    return db <= -23.9f ? 0.0f : std::pow (10.0f, std::clamp (db, -24.0f, 12.0f) / 20.0f);
                };
                const std::array<float, numRegions> targetGain {
                    dbToGain (param (pLowGain)),
                    dbToGain (param (pMidGain)),
                    dbToGain (param (pHighGain))
                };
                const float targetMix = std::clamp (param (pMix) * 0.01f, 0.0f, 1.0f);
                if (! mixPrimed)
                {
                    mixSmoothed = targetMix;
                    mixPrimed = true;
                }
                const float outputTarget = outputDbToLinear (param (pOutputGainDb));
                if (! outputPrimed)
                {
                    outputSmoothed = outputTarget;
                    outputPrimed = true;
                }

                const bool tapOn = (tap != nullptr) && (tap->subscribers.load (std::memory_order_relaxed) > 0);
                std::uint64_t wp = tapOn ? tap->writePos.load (std::memory_order_relaxed) : 0;
                float blockPeakL = 0.0f;
                float blockPeakR = 0.0f;
                std::array<float, numRegions> blockBandPeak {};

                for (int i = 0; i < numSamples; ++i)
                {
                    if (tailClearing)
                    {
                        tailGate = std::max (0.0f, tailGate - clearStep);
                        if (tailGate <= 0.0f)
                        {
                            for (auto& b : bands)
                                b.clearBuffers();
                            tailClearing = false;
                        }
                    }
                    else if (tailGate < 1.0f)
                    {
                        tailGate = std::min (1.0f, tailGate + clearStep);
                    }

                    mixSmoothed += (targetMix - mixSmoothed) * paramAlpha;
                    outputSmoothed += (outputTarget - outputSmoothed) * paramAlpha;

                    const float dryL = std::isfinite (left[i]) ? left[i] : 0.0f;
                    const float dryR = std::isfinite (right[i]) ? right[i] : 0.0f;

                    float lBandL = 0.0f, mBandL = 0.0f, hBandL = 0.0f;
                    float lBandR = 0.0f, mBandR = 0.0f, hBandR = 0.0f;
                    splitL.split (dryL, lBandL, mBandL, hBandL);
                    splitR.split (dryR, lBandR, mBandR, hBandR);

                    float w0L = 0.0f, w0R = 0.0f;
                    float w1L = 0.0f, w1R = 0.0f;
                    float w2L = 0.0f, w2R = 0.0f;
                    bands[0].processSample (lBandL, lBandR, targetDelaySmp[0], targetFb[0], targetGain[0], delayAlpha, paramAlpha, tailGate, w0L, w0R);
                    bands[1].processSample (mBandL, mBandR, targetDelaySmp[1], targetFb[1], targetGain[1], delayAlpha, paramAlpha, tailGate, w1L, w1R);
                    bands[2].processSample (hBandL, hBandR, targetDelaySmp[2], targetFb[2], targetGain[2], delayAlpha, paramAlpha, tailGate, w2L, w2R);

                    const float wetL = w0L + w1L + w2L;
                    const float wetR = w0R + w1R + w2R;
                    const float outL = (dryL * (1.0f - mixSmoothed) + wetL * mixSmoothed) * outputSmoothed;
                    const float outR = (dryR * (1.0f - mixSmoothed) + wetR * mixSmoothed) * outputSmoothed;
                    left[i] = outL;
                    right[i] = outR;

                    if (tapOn)
                    {
                        const std::size_t idx = static_cast<std::size_t> (wp + static_cast<std::uint64_t> (i)) & AnalysisTap::mask;
                        tap->preL[idx] = dryL;
                        tap->preR[idx] = dryR;
                        tap->postL[idx] = outL;
                        tap->postR[idx] = outR;
                        blockPeakL = std::max (blockPeakL, std::fabs (outL));
                        blockPeakR = std::max (blockPeakR, std::fabs (outR));
                        blockBandPeak[0] = std::max (blockBandPeak[0], std::max (std::fabs (w0L), std::fabs (w0R)));
                        blockBandPeak[1] = std::max (blockBandPeak[1], std::max (std::fabs (w1L), std::fabs (w1R)));
                        blockBandPeak[2] = std::max (blockBandPeak[2], std::max (std::fabs (w2L), std::fabs (w2R)));
                    }
                }

                if (tapOn)
                {
                    tap->writePos.store (wp + static_cast<std::uint64_t> (numSamples), std::memory_order_release);
                    AnalysisTap::atomicMax (tap->peakHoldL, blockPeakL);
                    AnalysisTap::atomicMax (tap->peakHoldR, blockPeakR);
                    for (size_t k = 0; k < numRegions; ++k)
                        AnalysisTap::atomicMax (tap->bandEnergyHold[k], blockBandPeak[k]);
                }
            }

            [[nodiscard]] int latencySamples() const noexcept override { return 0; }

        private:
            double sampleRate = 48000.0;
            double lastLowMidHz = -1.0;
            double lastMidHighHz = -1.0;
            LR4Splitter3 splitL, splitR;
            std::array<BandDelayLine, numRegions> bands;
            float mixSmoothed = 0.5f;
            bool mixPrimed = false;
            float outputSmoothed = 1.0f;
            bool outputPrimed = false;
            float tailGate = 1.0f;
            bool tailClearing = false;
            bool haveLastTransport = false;
            bool lastPlaying = false;
            double lastBeat = 0.0;
            std::unique_ptr<AnalysisTap> tap;
        };
    }

    double syncChoiceBeats (int index) noexcept
    {
        static constexpr std::array<double, 9> beats {
            0.25,          // 1/16
            1.0 / 3.0,     // 1/8T
            0.5,           // 1/8
            0.75,          // 1/8D
            2.0 / 3.0,     // 1/4T
            1.0,           // 1/4
            1.5,           // 1/4D
            2.0,           // 1/2
            4.0            // 1/1
        };
        return beats[static_cast<size_t> (std::clamp (index, 0, static_cast<int> (beats.size()) - 1))];
    }

    double regionDelayMs (bool syncMode, float freeMs, int syncIndex, double bpm) noexcept
    {
        if (! syncMode)
            return std::clamp (static_cast<double> (freeMs), 1.0, 2000.0);
        const double safeBpm = (std::isfinite (bpm) && bpm >= 20.0 && bpm <= 300.0) ? bpm : 120.0;
        const double msPerBeat = 60000.0 / safeBpm;
        return std::clamp (syncChoiceBeats (syncIndex) * msPerBeat, 1.0, 2000.0);
    }

    std::array<double, numRegions> crossoverWeights (double freqHz,
                                                     double lowMidHz,
                                                     double midHighHz,
                                                     double sampleRate) noexcept
    {
        const double sr = (std::isfinite (sampleRate) && sampleRate > 1000.0) ? sampleRate : 48000.0;
        const double f1 = std::clamp (lowMidHz, 60.0, 1200.0);
        const double f2 = std::clamp (midHighHz, std::max (f1 + 120.0, 1000.0), 12000.0);
        const double f = std::clamp (freqHz, 0.0, sr * 0.499);

        auto lr4LowpassMag = [sr] (double hz, double fc) noexcept -> double
        {
            const double fcClamped = std::clamp (fc, 20.0, sr * 0.45);
            const double denom = std::tan (pi * fcClamped / sr);
            if (denom <= 1.0e-12)
                return 0.0;
            const double r = std::tan (pi * hz / sr) / denom;
            const double r2 = r * r;
            return 1.0 / (1.0 + r2 * r2);
        };

        const double l1 = lr4LowpassMag (f, f1);
        const double l2 = lr4LowpassMag (f, f2);
        return { l1, (1.0 - l1) * l2, (1.0 - l1) * (1.0 - l2) };
    }

    void addAnalysisSubscriber (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrSpectralDelay)
            return;
        const auto& sd = static_cast<const MrSpectralDelayEffect&> (fx);
        sd.analysisTap().subscribers.fetch_add (1, std::memory_order_relaxed);
    }

    void removeAnalysisSubscriber (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrSpectralDelay)
            return;
        const auto& sd = static_cast<const MrSpectralDelayEffect&> (fx);
        int cur = sd.analysisTap().subscribers.load (std::memory_order_relaxed);
        while (cur > 0 && ! sd.analysisTap().subscribers.compare_exchange_weak (cur, cur - 1, std::memory_order_relaxed))
        {
        }
    }

    bool isAnalysisActive (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrSpectralDelay)
            return false;
        const auto& sd = static_cast<const MrSpectralDelayEffect&> (fx);
        return sd.analysisTap().subscribers.load (std::memory_order_relaxed) > 0;
    }

    bool readAnalysisSnapshot (const Effect& fx,
                               AnalysisSnapshot& out,
                               std::uint64_t lastWritePos,
                               bool consumePeaks) noexcept
    {
        if (fx.type() != EffectType::mrSpectralDelay)
            return false;
        const auto& tap = static_cast<const MrSpectralDelayEffect&> (fx).analysisTap();

        const std::uint64_t gen1 = tap.generation.load (std::memory_order_acquire);
        if ((gen1 & 1u) != 0u)
            return false;

        const std::uint64_t wp1 = tap.writePos.load (std::memory_order_acquire);
        if (wp1 == 0u || wp1 == lastWritePos)
            return false;

        constexpr std::uint64_t fftN = static_cast<std::uint64_t> (analysisFftSize);
        const std::uint64_t avail = std::min (wp1, fftN);
        const std::size_t pad = static_cast<std::size_t> (fftN - avail);
        if (pad > 0u)
        {
            std::fill_n (out.preL.begin(), pad, 0.0f);
            std::fill_n (out.preR.begin(), pad, 0.0f);
            std::fill_n (out.postL.begin(), pad, 0.0f);
            std::fill_n (out.postR.begin(), pad, 0.0f);
        }

        const std::uint64_t startPos = wp1 - avail;
        for (std::uint64_t i = 0; i < avail; ++i)
        {
            const std::size_t dst = pad + static_cast<std::size_t> (i);
            const std::size_t src = static_cast<std::size_t> (startPos + i) & AnalysisTap::mask;
            out.preL[dst] = tap.preL[src];
            out.preR[dst] = tap.preR[src];
            out.postL[dst] = tap.postL[src];
            out.postR[dst] = tap.postR[src];
        }

        const std::uint64_t wp2 = tap.writePos.load (std::memory_order_acquire);
        const std::uint64_t gen2 = tap.generation.load (std::memory_order_acquire);
        if (gen2 != gen1 || (wp2 - wp1) > (AnalysisTap::capacity - avail))
            return false;

        const float pkL = consumePeaks ? tap.peakHoldL.exchange (0.0f, std::memory_order_relaxed)
                                       : tap.peakHoldL.load (std::memory_order_relaxed);
        const float pkR = consumePeaks ? tap.peakHoldR.exchange (0.0f, std::memory_order_relaxed)
                                       : tap.peakHoldR.load (std::memory_order_relaxed);
        for (size_t k = 0; k < numRegions; ++k)
        {
            out.bandEnergy[k] = consumePeaks ? tap.bandEnergyHold[k].exchange (0.0f, std::memory_order_relaxed)
                                             : tap.bandEnergyHold[k].load (std::memory_order_relaxed);
        }

        out.writePosition = wp1;
        out.generation = gen1;
        out.sampleRate = tap.sampleRate.load (std::memory_order_relaxed);
        out.peakL = pkL;
        out.peakR = pkR;
        out.validFrames = static_cast<int> (avail);
        return true;
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> s {
            { "lowMidHz",     "Low / Mid",     "Hz",   60.0f,  1200.0f,  250.0f, true,  false, nullptr },
            { "midHighHz",    "Mid / High",    "Hz", 1000.0f, 12000.0f, 2500.0f, true,  false, nullptr },
            { "sync",         "Tempo Sync",    "",      0.0f,     1.0f,    0.0f, false, true,  nullptr },
            { "lowMs",        "Low Time",      "ms",    1.0f,  2000.0f,  320.0f, true,  false, nullptr },
            { "lowSync",      "Low Sync",      "",      0.0f,     8.0f,    5.0f, false, false, syncChoices },
            { "lowFb",        "Low Feedback",  "%",     0.0f,    90.0f,   32.0f, false, false, nullptr },
            { "lowGain",      "Low Gain",      "dB",  -24.0f,    12.0f,    0.0f, false, false, nullptr },
            { "midMs",        "Mid Time",      "ms",    1.0f,  2000.0f,  180.0f, true,  false, nullptr },
            { "midSync",      "Mid Sync",      "",      0.0f,     8.0f,    3.0f, false, false, syncChoices },
            { "midFb",        "Mid Feedback",  "%",     0.0f,    90.0f,   40.0f, false, false, nullptr },
            { "midGain",      "Mid Gain",      "dB",  -24.0f,    12.0f,    0.0f, false, false, nullptr },
            { "highMs",       "High Time",     "ms",    1.0f,  2000.0f,   90.0f, true,  false, nullptr },
            { "highSync",     "High Sync",     "",      0.0f,     8.0f,    2.0f, false, false, syncChoices },
            { "highFb",       "High Feedback", "%",     0.0f,    90.0f,   48.0f, false, false, nullptr },
            { "highGain",     "High Gain",     "dB",  -24.0f,    12.0f,    0.0f, false, false, nullptr },
            { "glideMs",      "Glide",         "ms",    5.0f,   250.0f,   35.0f, true,  false, nullptr },
            { "mix",          "Mix",           "%",     0.0f,   100.0f,   50.0f, false, false, nullptr },
            { "tailPolicy",   "Tail Policy",   "",      0.0f,     1.0f,    0.0f, false, false, tailChoices },
            { "outputGainDb", "Overall Gain",  "dB",  -18.0f,    18.0f,    0.0f, false, false, nullptr }
        };
        return s;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrSpectralDelayEffect>();
    }
}
