#include <ms/dsp/MrToneEq.h>

#include "Glide.h"
#include "Oversampler4.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>

namespace ms::dsp::mrToneEq
{
    namespace
    {
        using detail::Glide;
        using detail::Oversampler4;

        constexpr double pi = std::numbers::pi;

        float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }

        /** First-order active Baxandall shelf (6 dB/oct, zero overshoot, exact boost/cut symmetry,
            transposed direct form II in double precision). Running at 4x oversampling removes
            Nyquist cramping up past 20 kHz. */
        struct FirstOrderShelf
        {
            double b0 = 1.0, b1 = 0.0, a1 = 0.0;
            double z1 = 0.0;

            void clear() noexcept { z1 = 0.0; }

            void setLowShelf (double sr, double freqHz, double gainDb) noexcept
            {
                const double f = std::clamp (freqHz, 10.0, sr * 0.45);
                const double a = std::pow (10.0, gainDb / 40.0);
                const double k = std::tan (pi * f / sr);
                const double ka = k * a;
                const double kDivA = k / a;
                const double a0 = 1.0 + kDivA;
                b0 = (1.0 + ka) / a0;
                b1 = (ka - 1.0) / a0;
                a1 = (kDivA - 1.0) / a0;
            }

            void setHighShelf (double sr, double freqHz, double gainDb) noexcept
            {
                const double f = std::clamp (freqHz, 10.0, sr * 0.45);
                const double a = std::pow (10.0, gainDb / 40.0);
                const double a2 = a * a;
                const double k = std::tan (pi * f / sr);
                const double ka = k * a;
                const double a0 = 1.0 + ka;
                b0 = (a2 + ka) / a0;
                b1 = (ka - a2) / a0;
                a1 = (ka - 1.0) / a0;
            }

            float run (float in) noexcept
            {
                const double x = std::isfinite (in) ? static_cast<double> (in) : 0.0;
                const double y = b0 * x + z1;
                if (! std::isfinite (y))
                {
                    z1 = 0.0;
                    return 0.0f;
                }
                z1 = b1 * x - a1 * y;
                return static_cast<float> (y);
            }
        };

        /** One-pole filter helper (double state for low-frequency stability at 4x sample rate). */
        struct OnePole
        {
            double state = 0.0;
            double prevIn = 0.0;

            void clear() noexcept { state = prevIn = 0.0; }

            float lowPass (float x, double alpha) noexcept
            {
                state += (static_cast<double> (x) - state) * alpha;
                return static_cast<float> (state);
            }

            float highPass (float x, double r) noexcept
            {
                const double xd = static_cast<double> (x);
                const double y = xd - prevIn + r * state;
                prevIn = xd;
                state = y;
                return static_cast<float> (y);
            }
        };

        /** Subtle input transformer before IN gain: gentle ultrasonic winding rolloff (~64 kHz),
            very light iron coloration, and 10 Hz subsonic/DC core rolloff. */
        struct InputTransformer
        {
            OnePole subHpf, windLpf;

            void clear() noexcept { subHpf.clear(); windLpf.clear(); }

            float run (float x, double subR, double windAlpha) noexcept
            {
                const float s = windLpf.lowPass (x, windAlpha);
                // Very subtle iron nonlinearity at nominal levels, strictly bounded for safety.
                constexpr float ceil = 6.0f;
                const float soft = ceil * std::tanh (s / ceil);
                const float shaped = soft + 0.008f * (soft * soft) / ceil;
                return subHpf.highPass (shaped, subR);
            }
        };

        /** Output transformer after the active Baxandall EQ: overloaded by IN drive and large EQ
            boosts. Combines odd-harmonic core saturation, speaker-safe even-harmonic asymmetry,
            and LF-weighted magnetic flux thickening (zero linear frequency shift at low levels). */
        struct OutputTransformer
        {
            OnePole lfFlux, dcBlock;

            void clear() noexcept { lfFlux.clear(); dcBlock.clear(); }

            float run (float x, double lfAlpha, double dcR) noexcept
            {
                constexpr float ceil = 1.6f;
                const float core = ceil * std::tanh (x / ceil);
                // Even-harmonic asymmetry on the already-bounded core signal (speaker-safe).
                const float even = 0.065f * (core * core) / ceil;
                // LF magnetic flux saturation delta: vanishes for small signals, thickens driven lows.
                const float lf = lfFlux.lowPass (core, lfAlpha);
                constexpr float lfKnee = 0.55f * ceil;
                const float lfDelta = 0.22f * (lfKnee * std::tanh (lf / lfKnee) - lf);
                return dcBlock.highPass (core + even + lfDelta, dcR);
            }
        };

        using P = ParamSpec;
        const std::vector<ParamSpec> parameterSpecs {
            P { "lowGain",  "Low gain",  "dB", -16.0f, 16.0f, 0.0f },
            P { "lowFreq",  "Low freq",  "Hz", 50.0f, 400.0f, 100.0f, true },
            P { "highFreq", "High freq", "Hz", 3000.0f, 10000.0f, 6000.0f, true },
            P { "highGain", "High gain", "dB", -16.0f, 16.0f, 0.0f },
            P { "input",    "Input",     "dB", -18.0f, 18.0f, 0.0f },
            P { "output",   "Output",    "dB", -18.0f, 18.0f, 0.0f } };

        /** Lock-free preallocated SPSC ring buffer and peak accumulator for read-only UI analysis.
            Allocated once in the MrToneEq constructor; zero allocations or locks in process(). */
        struct AnalysisTap
        {
            static constexpr std::size_t capacity = 16384;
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

            void reset (double sr) noexcept
            {
                generation.fetch_add (1, std::memory_order_acq_rel);
                sampleRate.store (sr, std::memory_order_relaxed);
                writePos.store (0, std::memory_order_release);
                peakHoldL.store (0.0f, std::memory_order_relaxed);
                peakHoldR.store (0.0f, std::memory_order_relaxed);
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

        class MrToneEq final : public Effect
        {
        public:
            MrToneEq() : Effect (EffectType::mrToneEq), tap (std::make_unique<AnalysisTap>()) {}

            [[nodiscard]] const AnalysisTap& analysisTap() const noexcept { return *tap; }

            void prepare (double sr, int) override
            {
                sampleRate = sr > 0.0 ? sr : 48000.0;
                const double sr4 = sampleRate * static_cast<double> (Oversampler4::factor);
                subR = std::exp (-2.0 * pi * 10.0 / sr4);
                dcR = std::exp (-2.0 * pi * 5.0 / sr4);
                windAlpha = 1.0 - std::exp (-2.0 * pi * std::min (64000.0, sr4 * 0.4) / sr4);
                lfAlpha = 1.0 - std::exp (-2.0 * pi * 150.0 / sr4);

                for (auto& g : shelfGlides)
                    g.prepare (sampleRate, 12.0f);
                inGainGlide.prepare (sr4, 10.0f);
                outGainGlide.prepare (sampleRate, 10.0f);
                reset();
            }

            void reset() noexcept override
            {
                for (auto& o : over) o.clear();
                for (auto& t : inTx) t.clear();
                for (auto& t : outTx) t.clear();
                for (auto& s : lowShelf) s.clear();
                for (auto& s : highShelf) s.clear();
                for (auto& g : shelfGlides) g.reset();
                inGainGlide.reset();
                outGainGlide.reset();
                cachedLowGain = cachedLowFreq = cachedHighFreq = cachedHighGain = -1.0e9f;
                if (tap != nullptr)
                    tap->reset (sampleRate);
            }

            int latencySamples() const noexcept override { return Oversampler4::latency; }

            void process (float* l, float* r, int n, const float*, const float*, double) noexcept override
            {
                const float lowGainTarget = param (lowGainIndex);
                const float lowFreqTarget = param (lowFreqIndex);
                const float highFreqTarget = param (highFreqIndex);
                const float highGainTarget = param (highGainIndex);
                const float inGainTarget = dbToGain (param (inputIndex));
                const float outGainTarget = dbToGain (param (outputIndex));

                const double sr4 = sampleRate * static_cast<double> (Oversampler4::factor);
                const bool tapOn = (tap != nullptr) && (tap->subscribers.load (std::memory_order_relaxed) > 0);
                std::uint64_t wp = tapOn ? tap->writePos.load (std::memory_order_relaxed) : 0;
                float blockPeakL = 0.0f;
                float blockPeakR = 0.0f;

                // Process in small sub-blocks (16 samples) so smoothed shelf sweeps are zipper-free
                // without recomputing tan/pow per sample at 4x rate.
                constexpr int subBlock = 16;
                for (int offset = 0; offset < n; offset += subBlock)
                {
                    const int count = std::min (subBlock, n - offset);
                    float lowGain = lowGainTarget, lowFreq = lowFreqTarget;
                    float highFreq = highFreqTarget, highGain = highGainTarget;
                    for (int k = 0; k < count; ++k)
                    {
                        lowGain = shelfGlides[0].next (lowGainTarget);
                        lowFreq = shelfGlides[1].next (lowFreqTarget);
                        highFreq = shelfGlides[2].next (highFreqTarget);
                        highGain = shelfGlides[3].next (highGainTarget);
                    }

                    if (lowGain != cachedLowGain || lowFreq != cachedLowFreq)
                    {
                        cachedLowGain = lowGain;
                        cachedLowFreq = lowFreq;
                        for (auto& s : lowShelf)
                            s.setLowShelf (sr4, lowFreq, lowGain);
                    }
                    if (highGain != cachedHighGain || highFreq != cachedHighFreq)
                    {
                        cachedHighGain = highGain;
                        cachedHighFreq = highFreq;
                        for (auto& s : highShelf)
                            s.setHighShelf (sr4, highFreq, highGain);
                    }

                    float* io[2] = { l + offset, r + offset };
                    const auto startInGlide = inGainGlide;
                    const auto startOutGlide = outGainGlide;
                    Glide endInGlide = startInGlide;
                    Glide endOutGlide = startOutGlide;

                    for (int c = 0; c < 2; ++c)
                    {
                        auto& os = over[static_cast<size_t> (c)];
                        auto& itx = inTx[static_cast<size_t> (c)];
                        auto& otx = outTx[static_cast<size_t> (c)];
                        auto& ls = lowShelf[static_cast<size_t> (c)];
                        auto& hs = highShelf[static_cast<size_t> (c)];
                        auto curIn = startInGlide;
                        auto curOut = startOutGlide;
                        float* x = io[c];

                        for (int i = 0; i < count; ++i)
                        {
                            const float inSample = std::isfinite (x[i]) ? x[i] : 0.0f;
                            float fast[Oversampler4::factor];
                            os.upsample (inSample, fast);
                            for (float& v : fast)
                            {
                                const float inG = curIn.next (inGainTarget);
                                const float invInG = 1.0f / std::max (inG, 1.0e-4f);
                                float s = itx.run (v, subR, windAlpha);
                                s *= inG;
                                s = ls.run (s);
                                s = hs.run (s);
                                s = otx.run (s, lfAlpha, dcR);
                                v = s * invInG;
                            }
                            const float outG = curOut.next (outGainTarget);
                            const float y = os.downsample (fast) * outG;
                            const float outSample = std::isfinite (y) ? y : 0.0f;
                            x[i] = outSample;

                            if (tapOn)
                            {
                                const std::size_t idx = static_cast<std::size_t> (wp + static_cast<std::uint64_t> (i)) & AnalysisTap::mask;
                                if (c == 0)
                                {
                                    tap->preL[idx] = inSample;
                                    tap->postL[idx] = outSample;
                                    blockPeakL = std::max (blockPeakL, std::fabs (outSample));
                                }
                                else
                                {
                                    tap->preR[idx] = inSample;
                                    tap->postR[idx] = outSample;
                                    blockPeakR = std::max (blockPeakR, std::fabs (outSample));
                                }
                            }
                        }
                        if (c == 1)
                        {
                            endInGlide = curIn;
                            endOutGlide = curOut;
                        }
                    }
                    inGainGlide = endInGlide;
                    outGainGlide = endOutGlide;
                    if (tapOn)
                        wp += static_cast<std::uint64_t> (count);
                }

                if (tapOn && n > 0)
                {
                    tap->writePos.store (wp, std::memory_order_release);
                    AnalysisTap::atomicMax (tap->peakHoldL, blockPeakL);
                    AnalysisTap::atomicMax (tap->peakHoldR, blockPeakR);
                }
            }

        private:
            double sampleRate = 48000.0;
            double subR = 0.9995, dcR = 0.9998, windAlpha = 0.8, lfAlpha = 0.005;

            std::array<Oversampler4, 2> over {};
            std::array<InputTransformer, 2> inTx {};
            std::array<OutputTransformer, 2> outTx {};
            std::array<FirstOrderShelf, 2> lowShelf {};
            std::array<FirstOrderShelf, 2> highShelf {};

            std::array<Glide, 4> shelfGlides {};   // lowGain, lowFreq, highFreq, highGain
            Glide inGainGlide, outGainGlide;
            float cachedLowGain = -1.0e9f, cachedLowFreq = -1.0e9f;
            float cachedHighFreq = -1.0e9f, cachedHighGain = -1.0e9f;

            std::unique_ptr<AnalysisTap> tap;
        };
    }

    double shelfMagnitudeDb (double hz, double lowFreqHz, double lowGainDb,
                             double highFreqHz, double highGainDb) noexcept
    {
        if (hz <= 0.0)
            return lowGainDb;
        const double w = 2.0 * pi * hz;
        const double wl = 2.0 * pi * std::max (1.0, lowFreqHz);
        const double al = std::pow (10.0, lowGainDb / 40.0);
        const double lowMag2 = (w * w + (wl * al) * (wl * al)) / (w * w + (wl / al) * (wl / al));

        const double wh = 2.0 * pi * std::max (1.0, highFreqHz);
        const double ah = std::pow (10.0, highGainDb / 40.0);
        const double ah2 = ah * ah;
        const double highMag2 = ((ah2 * w) * (ah2 * w) + (wh * ah) * (wh * ah)) / (w * w + (wh * ah) * (wh * ah));

        return 10.0 * std::log10 (std::max (lowMag2 * highMag2, 1.0e-18));
    }

    void addAnalysisSubscriber (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrToneEq)
            return;
        const auto& tone = static_cast<const MrToneEq&> (fx);
        tone.analysisTap().subscribers.fetch_add (1, std::memory_order_relaxed);
    }

    void removeAnalysisSubscriber (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrToneEq)
            return;
        const auto& tone = static_cast<const MrToneEq&> (fx);
        int cur = tone.analysisTap().subscribers.load (std::memory_order_relaxed);
        while (cur > 0 && ! tone.analysisTap().subscribers.compare_exchange_weak (cur, cur - 1, std::memory_order_relaxed))
        {
        }
    }

    bool isAnalysisActive (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrToneEq)
            return false;
        const auto& tone = static_cast<const MrToneEq&> (fx);
        return tone.analysisTap().subscribers.load (std::memory_order_relaxed) > 0;
    }

    bool readAnalysisSnapshot (const Effect& fx, AnalysisSnapshot& out,
                               std::uint64_t lastWritePos, bool consumePeaks) noexcept
    {
        if (fx.type() != EffectType::mrToneEq)
            return false;
        const auto& tap = static_cast<const MrToneEq&> (fx).analysisTap();

        const std::uint64_t gen1 = tap.generation.load (std::memory_order_acquire);
        if ((gen1 & 1u) != 0u)
            return false; // reset in progress

        const std::uint64_t wp1 = tap.writePos.load (std::memory_order_acquire);
        if (wp1 == 0u || wp1 == lastWritePos)
            return false;

        constexpr std::uint64_t fftN = static_cast<std::uint64_t> (analysisFftSize);
        constexpr std::uint64_t lat = static_cast<std::uint64_t> (analysisLatencySamples);
        const std::uint64_t availPost = std::min (wp1, fftN);
        const std::uint64_t availAligned = wp1 > lat ? std::min (wp1 - lat, fftN) : 0u;
        const std::uint64_t totalWindow = availAligned + lat;

        const std::size_t pad = static_cast<std::size_t> (fftN - availAligned);
        if (pad > 0u)
        {
            std::fill_n (out.preL.begin(), pad, 0.0f);
            std::fill_n (out.preR.begin(), pad, 0.0f);
            std::fill_n (out.postL.begin(), pad, 0.0f);
            std::fill_n (out.postR.begin(), pad, 0.0f);
        }

        const std::uint64_t preStart = wp1 - totalWindow;
        const std::uint64_t postStart = wp1 - availAligned;
        for (std::uint64_t i = 0; i < availAligned; ++i)
        {
            const std::size_t dst = pad + static_cast<std::size_t> (i);
            const std::size_t preIdx = static_cast<std::size_t> (preStart + i) & AnalysisTap::mask;
            const std::size_t postIdx = static_cast<std::size_t> (postStart + i) & AnalysisTap::mask;
            out.preL[dst] = tap.preL[preIdx];
            out.preR[dst] = tap.preR[preIdx];
            out.postL[dst] = tap.postL[postIdx];
            out.postR[dst] = tap.postR[postIdx];
        }

        const std::uint64_t wp2 = tap.writePos.load (std::memory_order_acquire);
        const std::uint64_t gen2 = tap.generation.load (std::memory_order_acquire);
        if (gen2 != gen1 || (wp2 - wp1) > (AnalysisTap::capacity - totalWindow))
            return false; // overflow or concurrent reset -> drop frame cleanly

        const float pkL = consumePeaks ? tap.peakHoldL.exchange (0.0f, std::memory_order_relaxed)
                                       : tap.peakHoldL.load (std::memory_order_relaxed);
        const float pkR = consumePeaks ? tap.peakHoldR.exchange (0.0f, std::memory_order_relaxed)
                                       : tap.peakHoldR.load (std::memory_order_relaxed);

        out.writePosition = wp1;
        out.generation = gen1;
        out.sampleRate = tap.sampleRate.load (std::memory_order_relaxed);
        out.peakL = pkL;
        out.peakR = pkR;
        out.validFrames = static_cast<int> (availPost);
        return true;
    }

    const std::vector<ParamSpec>& specs() { return parameterSpecs; }
    std::unique_ptr<Effect> create() { return std::make_unique<MrToneEq>(); }
}
