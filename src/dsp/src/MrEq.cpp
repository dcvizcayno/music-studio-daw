#include <ms/dsp/MrEq.h>

#include "Biquad.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <vector>

namespace ms::dsp::mrEq
{
    namespace
    {
        constexpr double kPi = std::numbers::pi;
        constexpr double kInvSqrt2 = 0.70710678118654752440;
        constexpr int kControlHop = 16;          // internal block-size-independent dynamic update hop
        constexpr int kMaxRmsWindow = 2048;      // >= 10 ms even at 192 kHz (1920 samples)
        constexpr int kDryScratchSize = 512;     // fixed chunk size -> zero heap allocations in process()
        constexpr uint32_t kAudioRingCap = 8192u; // power-of-2 lock-free SPSC telemetry ring
        constexpr uint32_t kAudioRingMask = kAudioRingCap - 1u;

        struct BiquadState
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
            double z1 = 0.0, z2 = 0.0;

            void setCoeffs (const BiquadCoeffs& c) noexcept
            {
                b0 = c.b0; b1 = c.b1; b2 = c.b2; a1 = c.a1; a2 = c.a2;
            }

            void clear() noexcept { z1 = z2 = 0.0; }

            [[nodiscard]] double run (double x) noexcept
            {
                if (! std::isfinite (x))
                    x = 0.0;
                const double y = b0 * x + z1;
                if (! std::isfinite (y))
                {
                    z1 = z2 = 0.0;
                    return 0.0;
                }
                z1 = b1 * x - a1 * y + z2;
                z2 = b2 * x - a2 * y;
                return y;
            }
        };

        [[nodiscard]] double linearToDb (double x) noexcept
        {
            return x > 1.0e-6 ? 20.0 * std::log10 (x) : -120.0;
        }

        [[nodiscard]] double dbToLinear (double db) noexcept
        {
            return std::pow (10.0, db / 20.0);
        }

        [[nodiscard]] int slopeStageCount (int slopeIndex) noexcept
        {
            if (slopeIndex <= 0) return 1;
            if (slopeIndex == 1) return 2;
            return 4;
        }

        [[nodiscard]] double smoothCoeff (double timeMs, double sampleRate) noexcept
        {
            const double samples = std::max (1.0, timeMs * 0.001 * std::max (8000.0, sampleRate));
            return 1.0 - std::exp (-1.0 / samples);
        }

        struct SpscAudioRing
        {
            std::array<float, kAudioRingCap> preL {};
            std::array<float, kAudioRingCap> preR {};
            std::array<float, kAudioRingCap> postL {};
            std::array<float, kAudioRingCap> postR {};
            std::atomic<uint32_t> writeIdx { 0u };
            mutable std::atomic<uint32_t> readIdx { 0u };

            void reset() noexcept
            {
                readIdx.store (0u, std::memory_order_relaxed);
                writeIdx.store (0u, std::memory_order_release);
            }

            void push (const float* inL, const float* inR, const float* outL, const float* outR, int n) noexcept
            {
                if (n <= 0)
                    return;
                uint32_t w = writeIdx.load (std::memory_order_relaxed);
                const uint32_t r = readIdx.load (std::memory_order_acquire);
                const uint32_t used = w - r;
                if (used >= kAudioRingCap)
                    return;
                const uint32_t avail = kAudioRingCap - used;
                const uint32_t toWrite = std::min<uint32_t> (static_cast<uint32_t> (n), avail);
                // If chunk exceeds available space, push the most recent samples
                const int start = n - static_cast<int> (toWrite);
                for (uint32_t i = 0u; i < toWrite; ++i)
                {
                    const uint32_t slot = (w + i) & kAudioRingMask;
                    const int src = start + static_cast<int> (i);
                    preL[slot]  = inL[src];
                    preR[slot]  = inR[src];
                    postL[slot] = outL[src];
                    postR[slot] = outR[src];
                }
                writeIdx.store (w + toWrite, std::memory_order_release);
            }

            int pop (float* outPreL, float* outPreR, float* outPostL, float* outPostR, int maxFrames) const noexcept
            {
                if (maxFrames <= 0)
                    return 0;
                const uint32_t w = writeIdx.load (std::memory_order_acquire);
                uint32_t r = readIdx.load (std::memory_order_relaxed);
                const uint32_t avail = w - r;
                if (avail == 0u)
                    return 0;
                const uint32_t toRead = std::min<uint32_t> (static_cast<uint32_t> (maxFrames), avail);
                for (uint32_t i = 0u; i < toRead; ++i)
                {
                    const uint32_t slot = (r + i) & kAudioRingMask;
                    if (outPreL  != nullptr) outPreL[i]  = preL[slot];
                    if (outPreR  != nullptr) outPreR[i]  = preR[slot];
                    if (outPostL != nullptr) outPostL[i] = postL[slot];
                    if (outPostR != nullptr) outPostR[i] = postR[slot];
                }
                readIdx.store (r + toRead, std::memory_order_release);
                return static_cast<int> (toRead);
            }
        };

        struct DynamicBandState
        {
            std::array<BiquadState, 2> audioFilter {};
            std::array<BiquadState, 2> detectorFilter {};
            std::array<double, kMaxRmsWindow> powerRing {};
            int rmsWindowLen = 480;
            int ringPos = 0;
            int recomputeCounter = 0;
            double powerSum = 0.0;
            double deltaDb = 0.0;
            int hopCounter = 0;

            // Smoothed parameter tracking (zipper-free live sweeps)
            bool initialized = false;
            bool wasActive = false;
            bool wasDynamic = false;
            int lastType = -1;
            double smoothFreq = 1000.0;
            double smoothGain = 0.0;
            double smoothQ = 1.0;
            double lastCoeffFreq = -1.0;
            double lastCoeffGain = -1.0e9;
            double lastCoeffQ = -1.0;
            double lastDetFreq = -1.0;
            double lastDetQ = -1.0;

            void prepare (double sr) noexcept
            {
                rmsWindowLen = std::clamp (static_cast<int> (std::llround (0.010 * std::max (8000.0, sr))), 1, kMaxRmsWindow);
                reset();
            }

            void reset() noexcept
            {
                for (auto& f : audioFilter) f.clear();
                for (auto& d : detectorFilter) d.clear();
                powerRing.fill (0.0);
                ringPos = 0;
                recomputeCounter = 0;
                powerSum = 0.0;
                deltaDb = 0.0;
                hopCounter = 0;
                initialized = false;
                wasActive = false;
                wasDynamic = false;
                lastType = -1;
                lastCoeffFreq = -1.0;
                lastCoeffGain = -1.0e9;
                lastCoeffQ = -1.0;
                lastDetFreq = -1.0;
                lastDetQ = -1.0;
            }

            void clearAudioState() noexcept
            {
                for (auto& f : audioFilter) f.clear();
                lastCoeffFreq = -1.0;
            }

            void clearDetectorState() noexcept
            {
                for (auto& d : detectorFilter) d.clear();
                powerRing.fill (0.0);
                ringPos = 0;
                recomputeCounter = 0;
                powerSum = 0.0;
                deltaDb = 0.0;
                hopCounter = 0;
                lastDetFreq = -1.0;
            }
        };

        struct CutFilterState
        {
            std::array<std::array<BiquadState, 4>, 2> stages {};
            bool initialized = false;
            bool wasActive = false;
            int lastSlope = -1;
            double smoothFreq = 20.0;
            double lastCoeffFreq = -1.0;

            void reset() noexcept
            {
                for (auto& ch : stages)
                    for (auto& st : ch)
                        st.clear();
                initialized = false;
                wasActive = false;
                lastSlope = -1;
                lastCoeffFreq = -1.0;
            }

            void clearState() noexcept
            {
                for (auto& ch : stages)
                    for (auto& st : ch)
                        st.clear();
                lastCoeffFreq = -1.0;
            }
        };

        // ------------------------------------------------------------------------ MrEqProcessor
        class MrEqProcessor final : public Effect
        {
        public:
            MrEqProcessor() : Effect (EffectType::eq) {}

            void prepare (double sr, int) override
            {
                sampleRate = std::max (8000.0, sr);
                activeSampleRateAtomic.store (sampleRate, std::memory_order_relaxed);
                for (auto& b : dynBands)
                    b.prepare (sampleRate);
                reset();
            }

            void reset() noexcept override
            {
                classicCached.fill (-1.0e9f);
                classicUseHp = false;
                classicUseLp = false;
                for (auto& ch : classicBands)
                    for (auto& b : ch)
                        b.clear();

                lowCutState.reset();
                highCutState.reset();
                for (auto& b : dynBands)
                    b.reset();

                for (auto& s : soloFilters) s.clear();
                soloLastFreq = -1.0;
                soloLastQ = -1.0;
                soloWasActive = false;

                mixSmoothInit = false;
                lastEngineView = -1;
                audioRing.reset();
                peakOutLAtomic.store (0.0f, std::memory_order_relaxed);
                peakOutRAtomic.store (0.0f, std::memory_order_relaxed);
                for (auto& d : bandDeltaAtomic)
                    d.store (0.0f, std::memory_order_relaxed);
                hasAudioAtomic.store (false, std::memory_order_relaxed);
                reduction.store (0.0f, std::memory_order_relaxed);
            }

            void process (float* l, float* r, int n, const float*, const float*, double) noexcept override
            {
                if (n <= 0 || l == nullptr || r == nullptr)
                    return;

                const bool soloOn = soloEnabledAtomic.load (std::memory_order_acquire);
                const float soloHz = soloFreqAtomic.load (std::memory_order_relaxed);
                const float soloQ = soloQAtomic.load (std::memory_order_relaxed);

                const int viewMode = param (pView) >= 0.5f ? 1 : 0;
                const double targetMix = std::clamp (static_cast<double> (param (pMix)) * 0.01, 0.0, 1.0);
                const double targetOutDb = std::clamp (static_cast<double> (param (pOutput)), -18.0, 18.0);
                const double targetTrim = dbToLinear (targetOutDb);

                if (! mixSmoothInit)
                {
                    smoothMix = targetMix;
                    smoothTrim = targetTrim;
                    mixSmoothInit = true;
                }

                // Clear stale filter histories cleanly on engine switch
                if (lastEngineView != viewMode)
                {
                    if (viewMode == 0)
                    {
                        for (auto& ch : classicBands)
                            for (auto& b : ch)
                                b.clear();
                        classicCached.fill (-1.0e9f);
                    }
                    else
                    {
                        lowCutState.clearState();
                        highCutState.clearState();
                        for (auto& b : dynBands)
                        {
                            b.clearAudioState();
                            b.clearDetectorState();
                        }
                    }
                    lastEngineView = viewMode;
                }

                // Process in fixed preallocated chunks so process() never allocates regardless of host block size
                float blockPeakL = 0.0f;
                float blockPeakR = 0.0f;

                int offset = 0;
                while (offset < n)
                {
                    const int chunk = std::min (kDryScratchSize, n - offset);
                    float* cl = l + offset;
                    float* cr = r + offset;

                    // Capture dry stereo input before processing (used for dry-input dynamic detection, Mix, and Pre FFT)
                    std::memcpy (dryL.data(), cl, static_cast<size_t> (chunk) * sizeof (float));
                    std::memcpy (dryR.data(), cr, static_cast<size_t> (chunk) * sizeof (float));

                    if (soloOn)
                    {
                        processSoloChunk (cl, cr, chunk, soloHz, soloQ);
                        for (auto& d : bandDeltaAtomic)
                            d.store (0.0f, std::memory_order_relaxed);
                        reduction.store (0.0f, std::memory_order_relaxed);
                    }
                    else
                    {
                        soloWasActive = false;
                        if (viewMode == 0)
                        {
                            processClassicChunk (cl, cr, chunk, targetMix, targetOutDb, targetTrim);
                            for (auto& d : bandDeltaAtomic)
                                d.store (0.0f, std::memory_order_relaxed);
                            reduction.store (0.0f, std::memory_order_relaxed);
                        }
                        else
                        {
                            processSixBandChunk (cl, cr, chunk, targetMix, targetTrim);
                        }
                    }

                    // Sanitize output and measure post-trim stereo peaks
                    for (int i = 0; i < chunk; ++i)
                    {
                        if (! std::isfinite (cl[i])) cl[i] = 0.0f;
                        if (! std::isfinite (cr[i])) cr[i] = 0.0f;
                        blockPeakL = std::max (blockPeakL, std::fabs (cl[i]));
                        blockPeakR = std::max (blockPeakR, std::fabs (cr[i]));
                    }

                    // Publish bounded lock-free Pre/Post audio snapshot for UI FFT
                    audioRing.push (dryL.data(), dryR.data(), cl, cr, chunk);
                    offset += chunk;
                }

                // Atomic peak latch (UI reads & decays cleanly)
                auto latchMax = [] (std::atomic<float>& dst, float v) noexcept
                {
                    float prev = dst.load (std::memory_order_relaxed);
                    while (v > prev && ! dst.compare_exchange_weak (prev, v, std::memory_order_relaxed))
                    {
                    }
                };
                latchMax (peakOutLAtomic, blockPeakL);
                latchMax (peakOutRAtomic, blockPeakR);
                hasAudioAtomic.store (true, std::memory_order_release);
            }

            // Telemetry & ephemeral Solo accessors
            [[nodiscard]] Telemetry readTelemetry() const noexcept
            {
                Telemetry t;
                t.peakOutL = peakOutLAtomic.exchange (0.0f, std::memory_order_relaxed);
                t.peakOutR = peakOutRAtomic.exchange (0.0f, std::memory_order_relaxed);
                for (size_t i = 0; i < bandCount; ++i)
                    t.bandDeltaDb[i] = bandDeltaAtomic[i].load (std::memory_order_relaxed);
                t.sampleRate = activeSampleRateAtomic.load (std::memory_order_relaxed);
                t.hasAudio = hasAudioAtomic.load (std::memory_order_acquire);
                return t;
            }

            [[nodiscard]] int drainAudioRing (float* preL, float* preR, float* postL, float* postR, int maxFrames) const noexcept
            {
                return audioRing.pop (preL, preR, postL, postR, maxFrames);
            }

            void setSoloMonitor (bool enabled, float freqHz, float q) noexcept
            {
                soloFreqAtomic.store (std::clamp (freqHz, 20.0f, 20000.0f), std::memory_order_relaxed);
                soloQAtomic.store (std::clamp (q, 0.5f, 12.0f), std::memory_order_relaxed);
                soloEnabledAtomic.store (enabled, std::memory_order_release);
            }

            [[nodiscard]] bool isSoloMonitorActive() const noexcept
            {
                return soloEnabledAtomic.load (std::memory_order_acquire);
            }

        private:
            void updateClassicCoefficients() noexcept
            {
                std::array<float, 7> now {};
                for (size_t i = 0; i < now.size(); ++i)
                    now[i] = param (static_cast<int> (i));
                if (now == classicCached)
                    return;
                classicCached = now;
                const auto nyquistSafe = sampleRate * 0.45;
                classicUseHp = now[0] > 20.5f;
                classicUseLp = now[6] < 19900.0f && now[6] < nyquistSafe;
                for (auto& f : classicBands)
                {
                    if (classicUseHp) f[0].highPass (sampleRate, now[0], 0.7071);
                    f[1].lowShelf (sampleRate, 120.0, now[1]);
                    f[2].peak (sampleRate, std::min<double> (now[2], nyquistSafe), now[4], now[3]);
                    f[3].highShelf (sampleRate, std::min (8000.0, nyquistSafe), now[5]);
                    if (classicUseLp) f[4].lowPass (sampleRate, now[6], 0.7071);
                }
            }

            void processClassicChunk (float* l, float* r, int n,
                                      double targetMix, double targetOutDb, double targetTrim) noexcept
            {
                updateClassicCoefficients();

                // Bit-identical legacy fast path when Mix=100% and Output=0 dB (neutral masters)
                const bool neutralMaster = (targetMix >= 0.999999 && std::abs (targetOutDb) < 1.0e-6
                                            && std::abs (smoothMix - 1.0) < 1.0e-9
                                            && std::abs (smoothTrim - 1.0) < 1.0e-9);
                if (neutralMaster)
                {
                    smoothMix = 1.0;
                    smoothTrim = 1.0;
                    float* io[2] = { l, r };
                    for (int c = 0; c < 2; ++c)
                    {
                        auto& f = classicBands[static_cast<size_t> (c)];
                        auto* x = io[c];
                        for (int i = 0; i < n; ++i)
                        {
                            float s = x[i];
                            if (classicUseHp) s = f[0].run (s);
                            s = f[1].run (s);
                            s = f[2].run (s);
                            s = f[3].run (s);
                            if (classicUseLp) s = f[4].run (s);
                            x[i] = s;
                        }
                    }
                    return;
                }

                const double glide = smoothCoeff (5.0, sampleRate);
                auto& fL = classicBands[0];
                auto& fR = classicBands[1];
                for (int i = 0; i < n; ++i)
                {
                    float sl = l[i];
                    if (classicUseHp) sl = fL[0].run (sl);
                    sl = fL[1].run (sl);
                    sl = fL[2].run (sl);
                    sl = fL[3].run (sl);
                    if (classicUseLp) sl = fL[4].run (sl);

                    float sr = r[i];
                    if (classicUseHp) sr = fR[0].run (sr);
                    sr = fR[1].run (sr);
                    sr = fR[2].run (sr);
                    sr = fR[3].run (sr);
                    if (classicUseLp) sr = fR[4].run (sr);

                    smoothMix  += glide * (targetMix  - smoothMix);
                    smoothTrim += glide * (targetTrim - smoothTrim);
                    const double w = smoothMix;
                    const double trim = smoothTrim;
                    l[i] = static_cast<float> (((1.0 - w) * static_cast<double> (dryL[static_cast<size_t> (i)]) + w * static_cast<double> (sl)) * trim);
                    r[i] = static_cast<float> (((1.0 - w) * static_cast<double> (dryR[static_cast<size_t> (i)]) + w * static_cast<double> (sr)) * trim);
                }
            }

            void processSoloChunk (float* l, float* r, int n, float soloHz, float soloQ) noexcept
            {
                const double clampedHz = std::clamp (static_cast<double> (soloHz), 20.0, sampleRate * 0.45);
                const double clampedQ  = std::clamp (static_cast<double> (soloQ), 0.5, 12.0);
                if (! soloWasActive)
                {
                    for (auto& s : soloFilters) s.clear();
                    soloWasActive = true;
                    soloLastFreq = -1.0;
                }
                if (std::abs (clampedHz - soloLastFreq) > 1.0e-3 || std::abs (clampedQ - soloLastQ) > 1.0e-4)
                {
                    const auto c = makeBiquad (Shape::bandPass, sampleRate, clampedHz, clampedQ, 0.0);
                    soloFilters[0].setCoeffs (c);
                    soloFilters[1].setCoeffs (c);
                    soloLastFreq = clampedHz;
                    soloLastQ = clampedQ;
                }
                for (int i = 0; i < n; ++i)
                {
                    l[i] = static_cast<float> (soloFilters[0].run (static_cast<double> (l[i])));
                    r[i] = static_cast<float> (soloFilters[1].run (static_cast<double> (r[i])));
                }
            }

            void processCut (CutFilterState& st, bool isHighCut, bool enabled, double targetFreq, int slopeIndex,
                             float* l, float* r, int n) noexcept
            {
                if (! enabled)
                {
                    if (st.wasActive)
                    {
                        st.clearState();
                        st.wasActive = false;
                    }
                    return;
                }

                const int numStages = slopeStageCount (slopeIndex);
                if (! st.wasActive || st.lastSlope != slopeIndex)
                {
                    st.clearState();
                    st.wasActive = true;
                    st.lastSlope = slopeIndex;
                    st.smoothFreq = targetFreq;
                    st.initialized = true;
                }
                if (! st.initialized)
                {
                    st.smoothFreq = targetFreq;
                    st.initialized = true;
                }

                const double glide = smoothCoeff (8.0, sampleRate);
                int idx = 0;
                while (idx < n)
                {
                    const int step = std::min (kControlHop, n - idx);
                    const double hopAlpha = 1.0 - std::pow (1.0 - glide, static_cast<double> (step));
                    st.smoothFreq += hopAlpha * (targetFreq - st.smoothFreq);

                    if (std::abs (st.smoothFreq - st.lastCoeffFreq) > 1.0e-3)
                    {
                        std::array<BiquadCoeffs, 4> coeffs {};
                        const int builtStages = makeCutStages (isHighCut, slopeIndex, sampleRate, st.smoothFreq, coeffs);
                        for (int j = 0; j < builtStages; ++j)
                        {
                            st.stages[0][static_cast<size_t> (j)].setCoeffs (coeffs[static_cast<size_t> (j)]);
                            st.stages[1][static_cast<size_t> (j)].setCoeffs (coeffs[static_cast<size_t> (j)]);
                        }
                        st.lastCoeffFreq = st.smoothFreq;
                    }

                    for (int i = idx; i < idx + step; ++i)
                    {
                        double sl = static_cast<double> (l[i]);
                        double sr = static_cast<double> (r[i]);
                        for (int j = 0; j < numStages; ++j)
                        {
                            sl = st.stages[0][static_cast<size_t> (j)].run (sl);
                            sr = st.stages[1][static_cast<size_t> (j)].run (sr);
                        }
                        l[i] = static_cast<float> (sl);
                        r[i] = static_cast<float> (sr);
                    }
                    idx += step;
                }
            }

            void processSixBandChunk (float* l, float* r, int n, double targetMix, double targetTrim) noexcept
            {
                // 1. Independent Low Cut
                const bool lcOn = param (pLcOn) >= 0.5f;
                const double lcFreq = std::clamp (static_cast<double> (param (pLc)), 20.0, 1000.0);
                const int loSlope = std::clamp (static_cast<int> (std::lround (param (pLoSlope))), 0, 2);
                processCut (lowCutState, false, lcOn, lcFreq, loSlope, l, r, n);

                // 2. Bands 1..6 in slot order (with dry-input stereo-linked dynamic detection)
                const double paramGlide = smoothCoeff (8.0, sampleRate);
                double maxAbsDelta = 0.0;
                double signedMaxDelta = 0.0;

                for (int b = 0; b < bandCount; ++b)
                {
                    const int base = bandParamBase + b * paramsPerBand;
                    auto& st = dynBands[static_cast<size_t> (b)];

                    const bool bandOn = param (base + bOn) >= 0.5f;
                    if (! bandOn)
                    {
                        if (st.wasActive)
                        {
                            st.clearAudioState();
                            st.clearDetectorState();
                            st.wasActive = false;
                            st.wasDynamic = false;
                        }
                        bandDeltaAtomic[static_cast<size_t> (b)].store (0.0f, std::memory_order_relaxed);
                        continue;
                    }

                    const int typeIdx = std::clamp (static_cast<int> (std::lround (param (base + bType))), 0, 4);
                    const Shape shape = static_cast<Shape> (typeIdx);
                    const double targetFreq = std::clamp (static_cast<double> (param (base + bFreq)), 20.0, 20000.0);
                    const double targetGain = (typeIdx < 3) ? std::clamp (static_cast<double> (param (base + bGain)), -18.0, 18.0) : 0.0;
                    const double targetQ = std::clamp (static_cast<double> (param (base + bQ)), 0.15, 18.0);
                    const bool dynOn = (typeIdx < 3) && (param (base + bDyn) >= 0.5f);
                    const double rangeDb = std::clamp (static_cast<double> (param (base + bRange)), -18.0, 18.0);
                    const double thresholdDb = std::clamp (static_cast<double> (param (base + bThreshold)), -84.0, 0.0);
                    const double attackMs = std::clamp (static_cast<double> (param (base + bAttack)), 1.0, 200.0);
                    const double releaseMs = std::clamp (static_cast<double> (param (base + bRelease)), 10.0, 2000.0);

                    if (! st.wasActive || st.lastType != typeIdx)
                    {
                        st.clearAudioState();
                        st.wasActive = true;
                        st.lastType = typeIdx;
                        st.smoothFreq = targetFreq;
                        st.smoothGain = targetGain;
                        st.smoothQ = targetQ;
                        st.initialized = true;
                    }
                    if (! st.initialized)
                    {
                        st.smoothFreq = targetFreq;
                        st.smoothGain = targetGain;
                        st.smoothQ = targetQ;
                        st.initialized = true;
                    }

                    if (! dynOn)
                    {
                        if (st.wasDynamic)
                        {
                            st.clearDetectorState();
                            st.wasDynamic = false;
                        }
                        st.deltaDb = 0.0;
                    }
                    else if (! st.wasDynamic)
                    {
                        st.clearDetectorState();
                        st.wasDynamic = true;
                    }

                    for (int i = 0; i < n; ++i)
                    {
                        // Smooth base parameters per sample (fast exponential glide)
                        st.smoothFreq += paramGlide * (targetFreq - st.smoothFreq);
                        st.smoothGain += paramGlide * (targetGain - st.smoothGain);
                        st.smoothQ    += paramGlide * (targetQ    - st.smoothQ);

                        // Update detector coefficients & run dry-input stereo-linked detector
                        if (dynOn)
                        {
                            if (st.hopCounter == 0)
                            {
                                if (std::abs (st.smoothFreq - st.lastDetFreq) > 1.0e-3 || std::abs (st.smoothQ - st.lastDetQ) > 1.0e-4)
                                {
                                    const auto dc = makeBiquad (Shape::bandPass, sampleRate, st.smoothFreq, st.smoothQ, 0.0);
                                    st.detectorFilter[0].setCoeffs (dc);
                                    st.detectorFilter[1].setCoeffs (dc);
                                    st.lastDetFreq = st.smoothFreq;
                                    st.lastDetQ = st.smoothQ;
                                }
                            }

                            const double dl = st.detectorFilter[0].run (static_cast<double> (dryL[static_cast<size_t> (i)]));
                            const double dr = st.detectorFilter[1].run (static_cast<double> (dryR[static_cast<size_t> (i)]));
                            const double p = 0.5 * (dl * dl + dr * dr);

                            // Causal fixed-length 10 ms moving-average power window (exact periodic drift reset)
                            const double oldP = st.powerRing[static_cast<size_t> (st.ringPos)];
                            st.powerRing[static_cast<size_t> (st.ringPos)] = p;
                            st.powerSum = std::max (0.0, st.powerSum + p - oldP);
                            if (++st.ringPos >= st.rmsWindowLen)
                                st.ringPos = 0;
                            if (++st.recomputeCounter >= st.rmsWindowLen)
                            {
                                double acc = 0.0;
                                for (int w = 0; w < st.rmsWindowLen; ++w)
                                    acc += st.powerRing[static_cast<size_t> (w)];
                                st.powerSum = acc;
                                st.recomputeCounter = 0;
                            }
                        }

                        // Fixed internal control hop (16 samples) -- completely independent of host block size!
                        bool updateCoeffsNow = (st.hopCounter == 0);
                        if (++st.hopCounter >= kControlHop)
                        {
                            st.hopCounter = 0;
                            if (dynOn)
                            {
                                const double avgPower = st.powerSum / static_cast<double> (std::max (1, st.rmsWindowLen));
                                const double levelDb = linearToDb (std::sqrt (std::max (0.0, avgPower)));
                                const double drive = std::clamp ((levelDb - thresholdDb) / 18.0, 0.0, 1.0);
                                const double targetDelta = rangeDb * drive;
                                const double tauMs = (std::abs (targetDelta) > std::abs (st.deltaDb)) ? attackMs : releaseMs;
                                const double alpha = 1.0 - std::exp (-1000.0 * static_cast<double> (kControlHop) / (sampleRate * tauMs));
                                st.deltaDb += alpha * (targetDelta - st.deltaDb);
                            }
                            updateCoeffsNow = true;
                        }

                        if (updateCoeffsNow)
                        {
                            const double effGain = (typeIdx < 3) ? (st.smoothGain + st.deltaDb) : 0.0;
                            if (std::abs (st.smoothFreq - st.lastCoeffFreq) > 1.0e-3
                                || std::abs (st.smoothQ - st.lastCoeffQ) > 1.0e-4
                                || std::abs (effGain - st.lastCoeffGain) > 1.0e-4)
                            {
                                const auto c = makeBiquad (shape, sampleRate, st.smoothFreq, st.smoothQ, effGain);
                                st.audioFilter[0].setCoeffs (c);
                                st.audioFilter[1].setCoeffs (c);
                                st.lastCoeffFreq = st.smoothFreq;
                                st.lastCoeffQ = st.smoothQ;
                                st.lastCoeffGain = effGain;
                            }
                        }

                        l[i] = static_cast<float> (st.audioFilter[0].run (static_cast<double> (l[i])));
                        r[i] = static_cast<float> (st.audioFilter[1].run (static_cast<double> (r[i])));
                    }

                    bandDeltaAtomic[static_cast<size_t> (b)].store (static_cast<float> (st.deltaDb), std::memory_order_relaxed);
                    if (std::abs (st.deltaDb) > maxAbsDelta)
                    {
                        maxAbsDelta = std::abs (st.deltaDb);
                        signedMaxDelta = st.deltaDb;
                    }
                }

                reduction.store (static_cast<float> (signedMaxDelta), std::memory_order_relaxed);

                // 3. Independent High Cut
                const bool hcOn = param (pHcOn) >= 0.5f;
                const double hcFreq = std::clamp (static_cast<double> (param (pHc)), 1000.0, 20000.0);
                const int hiSlope = std::clamp (static_cast<int> (std::lround (param (pHiSlope))), 0, 2);
                processCut (highCutState, true, hcOn, hcFreq, hiSlope, l, r, n);

                // 4. Linear Mix + Post-blend Output trim
                const double glide = smoothCoeff (5.0, sampleRate);
                for (int i = 0; i < n; ++i)
                {
                    smoothMix  += glide * (targetMix  - smoothMix);
                    smoothTrim += glide * (targetTrim - smoothTrim);
                    const double w = smoothMix;
                    const double trim = smoothTrim;
                    l[i] = static_cast<float> (((1.0 - w) * static_cast<double> (dryL[static_cast<size_t> (i)]) + w * static_cast<double> (l[i])) * trim);
                    r[i] = static_cast<float> (((1.0 - w) * static_cast<double> (dryR[static_cast<size_t> (i)]) + w * static_cast<double> (r[i])) * trim);
                }
            }

            double sampleRate = 48000.0;

            // Classic engine state (exact original layout)
            std::array<std::array<detail::Biquad, 5>, 2> classicBands {};
            std::array<float, 7> classicCached {};
            bool classicUseHp = false;
            bool classicUseLp = false;

            // 6 Band engine state
            CutFilterState lowCutState {};
            CutFilterState highCutState {};
            std::array<DynamicBandState, bandCount> dynBands {};

            // Ephemeral Solo monitor state
            std::array<BiquadState, 2> soloFilters {};
            double soloLastFreq = -1.0;
            double soloLastQ = -1.0;
            bool soloWasActive = false;
            std::atomic<bool> soloEnabledAtomic { false };
            std::atomic<float> soloFreqAtomic { 1000.0f };
            std::atomic<float> soloQAtomic { 1.0f };

            // Shared master smoothing & dry scratch
            bool mixSmoothInit = false;
            double smoothMix = 1.0;
            double smoothTrim = 1.0;
            int lastEngineView = -1;
            std::array<float, kDryScratchSize> dryL {};
            std::array<float, kDryScratchSize> dryR {};

            // Lock-free telemetry
            SpscAudioRing audioRing {};
            mutable std::atomic<float> peakOutLAtomic { 0.0f };
            mutable std::atomic<float> peakOutRAtomic { 0.0f };
            std::array<std::atomic<float>, bandCount> bandDeltaAtomic {};
            std::atomic<double> activeSampleRateAtomic { 48000.0 };
            std::atomic<bool> hasAudioAtomic { false };
        };
    }

    // ------------------------------------------------------------------------ Parameter specs (76)
    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list = []
        {
            using P = ParamSpec;
            std::vector<P> out;
            out.reserve (static_cast<size_t> (paramCount));

            // 0..6: Preserved original Classic Mr EQ parameters
            out.push_back (P { "lowCut",   "Low cut",   "Hz", 20.0f, 1000.0f, 20.0f, true });
            out.push_back (P { "lowGain",  "Low",       "dB", -18.0f, 18.0f, 0.0f });
            out.push_back (P { "midFreq",  "Mid freq",  "Hz", 150.0f, 8000.0f, 1000.0f, true });
            out.push_back (P { "midGain",  "Mid",       "dB", -18.0f, 18.0f, 0.0f });
            out.push_back (P { "midQ",     "Mid width", "",   0.3f, 6.0f, 1.0f, true });
            out.push_back (P { "highGain", "High",      "dB", -18.0f, 18.0f, 0.0f });
            out.push_back (P { "highCut",  "High cut",  "Hz", 1000.0f, 20000.0f, 20000.0f, true });

            // 7..15: Shared engine / masters / independent 6-band cuts
            out.push_back (P { "view",    "Engine",         "",   0.0f, 1.0f, 0.0f, false, false, "Classic|6 Band" });
            out.push_back (P { "mix",     "Mix",            "%",  0.0f, 100.0f, 100.0f });
            out.push_back (P { "output",  "Output",         "dB", -18.0f, 18.0f, 0.0f });
            out.push_back (P { "lc",      "6B Low cut",     "Hz", 20.0f, 1000.0f, 20.0f, true });
            out.push_back (P { "hc",      "6B High cut",    "Hz", 1000.0f, 20000.0f, 20000.0f, true });
            out.push_back (P { "lcOn",    "6B Low cut on",  "",   0.0f, 1.0f, 0.0f, false, true });
            out.push_back (P { "hcOn",    "6B High cut on", "",   0.0f, 1.0f, 0.0f, false, true });
            out.push_back (P { "loSlope", "Low cut slope",  "",   0.0f, 2.0f, 0.0f, false, false, "12 dB/oct|24 dB/oct|48 dB/oct" });
            out.push_back (P { "hiSlope", "High cut slope", "",   0.0f, 2.0f, 0.0f, false, false, "12 dB/oct|24 dB/oct|48 dB/oct" });

            // 16..75: Six dynamic bands (10 fields each)
            // Static string storage ensures stable const char* pointers for ParamSpec::id/name.
            static constexpr const char* kIds[bandCount][paramsPerBand] = {
                { "b1freq", "b1gain", "b1q", "b1type", "b1on", "b1dyn", "b1range", "b1threshold", "b1attack", "b1release" },
                { "b2freq", "b2gain", "b2q", "b2type", "b2on", "b2dyn", "b2range", "b2threshold", "b2attack", "b2release" },
                { "b3freq", "b3gain", "b3q", "b3type", "b3on", "b3dyn", "b3range", "b3threshold", "b3attack", "b3release" },
                { "b4freq", "b4gain", "b4q", "b4type", "b4on", "b4dyn", "b4range", "b4threshold", "b4attack", "b4release" },
                { "b5freq", "b5gain", "b5q", "b5type", "b5on", "b5dyn", "b5range", "b5threshold", "b5attack", "b5release" },
                { "b6freq", "b6gain", "b6q", "b6type", "b6on", "b6dyn", "b6range", "b6threshold", "b6attack", "b6release" }
            };
            static constexpr const char* kNames[bandCount][paramsPerBand] = {
                { "Band 1 Frequency", "Band 1 Gain", "Band 1 Q", "Band 1 Shape", "Band 1 On", "Band 1 Dynamic", "Band 1 Range", "Band 1 Threshold", "Band 1 Attack", "Band 1 Release" },
                { "Band 2 Frequency", "Band 2 Gain", "Band 2 Q", "Band 2 Shape", "Band 2 On", "Band 2 Dynamic", "Band 2 Range", "Band 2 Threshold", "Band 2 Attack", "Band 2 Release" },
                { "Band 3 Frequency", "Band 3 Gain", "Band 3 Q", "Band 3 Shape", "Band 3 On", "Band 3 Dynamic", "Band 3 Range", "Band 3 Threshold", "Band 3 Attack", "Band 3 Release" },
                { "Band 4 Frequency", "Band 4 Gain", "Band 4 Q", "Band 4 Shape", "Band 4 On", "Band 4 Dynamic", "Band 4 Range", "Band 4 Threshold", "Band 4 Attack", "Band 4 Release" },
                { "Band 5 Frequency", "Band 5 Gain", "Band 5 Q", "Band 5 Shape", "Band 5 On", "Band 5 Dynamic", "Band 5 Range", "Band 5 Threshold", "Band 5 Attack", "Band 5 Release" },
                { "Band 6 Frequency", "Band 6 Gain", "Band 6 Q", "Band 6 Shape", "Band 6 On", "Band 6 Dynamic", "Band 6 Range", "Band 6 Threshold", "Band 6 Attack", "Band 6 Release" }
            };
            static constexpr float kCentres[bandCount] = { 100.0f, 250.0f, 1000.0f, 2450.0f, 5000.0f, 8000.0f };
            static constexpr float kShapes[bandCount]  = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 2.0f };
            static constexpr const char* kShapeChoices = "Bell|Low shelf|High shelf|Notch|Band pass";

            for (int b = 0; b < bandCount; ++b)
            {
                out.push_back (P { kIds[b][0], kNames[b][0], "Hz", 20.0f, 20000.0f, kCentres[b], true });
                out.push_back (P { kIds[b][1], kNames[b][1], "dB", -18.0f, 18.0f, 0.0f });
                out.push_back (P { kIds[b][2], kNames[b][2], "",   0.15f, 18.0f, 1.0f, true });
                out.push_back (P { kIds[b][3], kNames[b][3], "",   0.0f, 4.0f, kShapes[b], false, false, kShapeChoices });
                out.push_back (P { kIds[b][4], kNames[b][4], "",   0.0f, 1.0f, 1.0f, false, true });
                out.push_back (P { kIds[b][5], kNames[b][5], "",   0.0f, 1.0f, 0.0f, false, true });
                out.push_back (P { kIds[b][6], kNames[b][6], "dB", -18.0f, 18.0f, -3.0f });
                out.push_back (P { kIds[b][7], kNames[b][7], "dB", -84.0f, 0.0f, -36.0f });
                out.push_back (P { kIds[b][8], kNames[b][8], "ms", 1.0f, 200.0f, 18.0f, true });
                out.push_back (P { kIds[b][9], kNames[b][9], "ms", 10.0f, 2000.0f, 190.0f, true });
            }
            return out;
        }();
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrEqProcessor>();
    }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::eq)
            return {};
        return static_cast<const MrEqProcessor&> (fx).readTelemetry();
    }

    int drainAudioRing (const Effect& fx, float* preL, float* preR, float* postL, float* postR, int maxFrames) noexcept
    {
        if (fx.type() != EffectType::eq)
            return 0;
        return static_cast<const MrEqProcessor&> (fx).drainAudioRing (preL, preR, postL, postR, maxFrames);
    }

    void setSoloMonitor (Effect& fx, bool enabled, float freqHz, float q) noexcept
    {
        if (fx.type() != EffectType::eq)
            return;
        static_cast<MrEqProcessor&> (fx).setSoloMonitor (enabled, freqHz, q);
    }

    void clearSoloMonitor (Effect& fx) noexcept
    {
        if (fx.type() != EffectType::eq)
            return;
        static_cast<MrEqProcessor&> (fx).setSoloMonitor (false, 1000.0f, 1.0f);
    }

    bool isSoloMonitorActive (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::eq)
            return false;
        return static_cast<const MrEqProcessor&> (fx).isSoloMonitorActive();
    }

    // ------------------------------------------------------------------------ Analytical biquad math
    BiquadCoeffs makeBiquad (Shape shape, double sampleRate, double freqHz, double q, double gainDb) noexcept
    {
        const double sr = std::max (8000.0, sampleRate);
        const double f  = std::clamp (freqHz, 10.0, sr * 0.47);
        const double qv = std::clamp (q, 0.1, 24.0);
        const double w  = 2.0 * kPi * f / sr;
        const double s  = std::sin (w);
        const double c  = std::cos (w);
        const double a  = s / (2.0 * qv);
        const double A  = std::pow (10.0, std::clamp (gainDb, -36.0, 36.0) / 40.0);
        const double m  = A + 1.0;
        const double n  = A - 1.0;
        const double h  = 2.0 * std::sqrt (A) * a;

        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a0 = 1.0, a1 = 0.0, a2 = 0.0;
        switch (shape)
        {
            case Shape::bell:
                b0 = 1.0 + a * A; b1 = -2.0 * c; b2 = 1.0 - a * A;
                a0 = 1.0 + a / A; a1 = -2.0 * c; a2 = 1.0 - a / A;
                break;
            case Shape::lowShelf:
                b0 = A * (m - n * c + h);
                b1 = 2.0 * A * (n - m * c);
                b2 = A * (m - n * c - h);
                a0 = m + n * c + h;
                a1 = -2.0 * (n + m * c);
                a2 = m + n * c - h;
                break;
            case Shape::highShelf:
                b0 = A * (m + n * c + h);
                b1 = -2.0 * A * (n + m * c);
                b2 = A * (m + n * c - h);
                a0 = m - n * c + h;
                a1 = 2.0 * (n - m * c);
                a2 = m - n * c - h;
                break;
            case Shape::notch:
                b0 = 1.0; b1 = -2.0 * c; b2 = 1.0;
                a0 = 1.0 + a; a1 = -2.0 * c; a2 = 1.0 - a;
                break;
            case Shape::bandPass:
                b0 = a; b1 = 0.0; b2 = -a;
                a0 = 1.0 + a; a1 = -2.0 * c; a2 = 1.0 - a;
                break;
            case Shape::lowCut:
                b0 = (1.0 + c) * 0.5; b1 = -(1.0 + c); b2 = (1.0 + c) * 0.5;
                a0 = 1.0 + a; a1 = -2.0 * c; a2 = 1.0 - a;
                break;
            case Shape::highCut:
                b0 = (1.0 - c) * 0.5; b1 = (1.0 - c); b2 = (1.0 - c) * 0.5;
                a0 = 1.0 + a; a1 = -2.0 * c; a2 = 1.0 - a;
                break;
        }
        if (std::abs (a0) < 1.0e-18 || ! std::isfinite (a0))
            return {};
        return { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
    }

    BiquadCoeffs makeClassicShelf (bool highShelf, double sampleRate, double freqHz, double gainDb) noexcept
    {
        return makeBiquad (highShelf ? Shape::highShelf : Shape::lowShelf, sampleRate, freqHz, kInvSqrt2, gainDb);
    }

    int makeCutStages (bool isHighCut, int slopeIndex, double sampleRate, double freqHz,
                       std::array<BiquadCoeffs, 4>& outStages) noexcept
    {
        const int numStages = slopeStageCount (slopeIndex);
        const Shape sh = isHighCut ? Shape::highCut : Shape::lowCut;
        for (int j = 0; j < numStages; ++j)
        {
            const double qj = numStages > 1
                ? 1.0 / (2.0 * std::cos ((2.0 * static_cast<double> (j) + 1.0) * kPi / (4.0 * static_cast<double> (numStages))))
                : kInvSqrt2;
            outStages[static_cast<size_t> (j)] = makeBiquad (sh, sampleRate, freqHz, qj, 0.0);
        }
        return numStages;
    }

    std::complex<double> evaluateCascade (const BiquadCoeffs* stages, int stageCount,
                                          double freqHz, double sampleRate) noexcept
    {
        const double sr = std::max (8000.0, sampleRate);
        const double w = -2.0 * kPi * freqHz / sr;
        const double x = std::cos (w);
        const double y = std::sin (w);
        const double x2 = 2.0 * x * x - 1.0;
        const double y2 = 2.0 * x * y;

        double u = 1.0, v = 0.0;
        for (int i = 0; i < stageCount; ++i)
        {
            const auto& c = stages[i];
            const double nr = c.b0 + c.b1 * x + c.b2 * x2;
            const double ni = c.b1 * y + c.b2 * y2;
            const double dr = 1.0 + c.a1 * x + c.a2 * x2;
            const double di = c.a1 * y + c.a2 * y2;
            const double d  = std::max (dr * dr + di * di, 1.0e-26);
            const double re = (nr * dr + ni * di) / d;
            const double im = (ni * dr - nr * di) / d;
            const double nu = u * re - v * im;
            v = u * im + v * re;
            u = nu;
        }
        return { u, v };
    }

    double computeSingleBandMagnitudeDb (Shape shape, double freqHz, double q, double gainDb,
                                         int slopeStages, double evalHz, double sampleRate) noexcept
    {
        if (shape == Shape::lowCut || shape == Shape::highCut)
        {
            const int slopeIdx = slopeStages >= 4 ? 2 : (slopeStages >= 2 ? 1 : 0);
            std::array<BiquadCoeffs, 4> stages {};
            const int count = makeCutStages (shape == Shape::highCut, slopeIdx, sampleRate, freqHz, stages);
            const auto z = evaluateCascade (stages.data(), count, evalHz, sampleRate);
            return linearToDb (std::abs (z));
        }
        const auto c = makeBiquad (shape, sampleRate, freqHz, q, (shape == Shape::notch || shape == Shape::bandPass) ? 0.0 : gainDb);
        const auto z = evaluateCascade (&c, 1, evalHz, sampleRate);
        return linearToDb (std::abs (z));
    }

    double computeCompositeMagnitudeDb (const std::array<float, paramCount>& values,
                                        const std::array<float, bandCount>& dynamicOffsetsDb,
                                        double evalHz,
                                        double sampleRate,
                                        bool includeDynamic,
                                        bool soloActive,
                                        float soloFreqHz,
                                        float soloQ) noexcept
    {
        const double sr = std::max (8000.0, sampleRate);
        if (soloActive)
        {
            const auto c = makeBiquad (Shape::bandPass, sr,
                                       std::clamp (static_cast<double> (soloFreqHz), 20.0, sr * 0.45),
                                       std::clamp (static_cast<double> (soloQ), 0.5, 12.0), 0.0);
            const auto z = evaluateCascade (&c, 1, evalHz, sr);
            return linearToDb (std::abs (z));
        }

        std::array<BiquadCoeffs, 16> stages {};
        int count = 0;
        const bool isSixBand = values[static_cast<size_t> (pView)] >= 0.5f;

        if (! isSixBand)
        {
            const double nyquistSafe = sr * 0.45;
            const double lc = values[pLowCut];
            const double hc = values[pHighCut];
            if (lc > 20.5)
                stages[static_cast<size_t> (count++)] = makeBiquad (Shape::lowCut, sr, lc, 0.7071, 0.0);
            stages[static_cast<size_t> (count++)] = makeClassicShelf (false, sr, 120.0, values[pLowGain]);
            stages[static_cast<size_t> (count++)] = makeBiquad (Shape::bell, sr, std::min<double> (values[pMidFreq], nyquistSafe), values[pMidQ], values[pMidGain]);
            stages[static_cast<size_t> (count++)] = makeClassicShelf (true, sr, std::min (8000.0, nyquistSafe), values[pHighGain]);
            if (hc < 19900.0 && hc < nyquistSafe)
                stages[static_cast<size_t> (count++)] = makeBiquad (Shape::highCut, sr, hc, 0.7071, 0.0);
        }
        else
        {
            if (values[pLcOn] >= 0.5f)
            {
                std::array<BiquadCoeffs, 4> cut {};
                const int n = makeCutStages (false, static_cast<int> (std::lround (values[pLoSlope])), sr, values[pLc], cut);
                for (int j = 0; j < n; ++j)
                    stages[static_cast<size_t> (count++)] = cut[static_cast<size_t> (j)];
            }
            for (int b = 0; b < bandCount; ++b)
            {
                const int base = bandParamBase + b * paramsPerBand;
                if (values[static_cast<size_t> (base + bOn)] < 0.5f)
                    continue;
                const int typeIdx = std::clamp (static_cast<int> (std::lround (values[static_cast<size_t> (base + bType)])), 0, 4);
                const bool dynOn = includeDynamic && typeIdx < 3 && (values[static_cast<size_t> (base + bDyn)] >= 0.5f);
                const double gain = (typeIdx < 3)
                    ? static_cast<double> (values[static_cast<size_t> (base + bGain)]) + (dynOn ? static_cast<double> (dynamicOffsetsDb[static_cast<size_t> (b)]) : 0.0)
                    : 0.0;
                stages[static_cast<size_t> (count++)] = makeBiquad (static_cast<Shape> (typeIdx), sr,
                                                                    values[static_cast<size_t> (base + bFreq)],
                                                                    values[static_cast<size_t> (base + bQ)],
                                                                    gain);
            }
            if (values[pHcOn] >= 0.5f)
            {
                std::array<BiquadCoeffs, 4> cut {};
                const int n = makeCutStages (true, static_cast<int> (std::lround (values[pHiSlope])), sr, values[pHc], cut);
                for (int j = 0; j < n; ++j)
                    stages[static_cast<size_t> (count++)] = cut[static_cast<size_t> (j)];
            }
        }

        const auto h = evaluateCascade (stages.data(), count, evalHz, sr);
        const double w = std::clamp (static_cast<double> (values[pMix]) * 0.01, 0.0, 1.0);
        const double re = (1.0 - w) + w * h.real();
        const double im = w * h.imag();
        return linearToDb (std::hypot (re, im));
    }

    // ------------------------------------------------------------------------ State migration / seed
    bool hasExtendedParams (const std::map<std::string, float>& params) noexcept
    {
        const auto& sp = specs();
        for (size_t i = static_cast<size_t> (classicParamCount); i < sp.size(); ++i)
            if (params.find (sp[i].id) != params.end())
                return true;
        return false;
    }

    void seedSixBandFromClassic (std::map<std::string, float>& params)
    {
        const auto& sp = specs();
        auto readOrDefault = [&] (int idx) -> float
        {
            const auto it = params.find (sp[static_cast<size_t> (idx)].id);
            return it != params.end() ? it->second : sp[static_cast<size_t> (idx)].defaultValue;
        };

        const float lowCut   = readOrDefault (pLowCut);
        const float lowGain  = readOrDefault (pLowGain);
        const float midFreq  = readOrDefault (pMidFreq);
        const float midGain  = readOrDefault (pMidGain);
        const float midQ     = readOrDefault (pMidQ);
        const float highGain = readOrDefault (pHighGain);
        const float highCut  = readOrDefault (pHighCut);

        // Initialize all extended keys to defaults first
        for (size_t i = static_cast<size_t> (classicParamCount); i < sp.size(); ++i)
            params[sp[i].id] = sp[i].defaultValue;

        params["lc"]      = lowCut;
        params["hc"]      = highCut;
        params["lcOn"]    = (lowCut > 20.5f) ? 1.0f : 0.0f;
        params["hcOn"]    = (highCut < 19900.0f) ? 1.0f : 0.0f;
        params["loSlope"] = 0.0f;
        params["hiSlope"] = 0.0f;

        params["b1freq"] = 120.0f;
        params["b1gain"] = lowGain;
        params["b1type"] = 1.0f; // Low shelf

        params["b3freq"] = midFreq;
        params["b3gain"] = midGain;
        params["b3q"]    = midQ;
        params["b3type"] = 0.0f; // Bell

        params["b6freq"] = 8000.0f;
        params["b6gain"] = highGain;
        params["b6type"] = 2.0f; // High shelf
    }

    // ------------------------------------------------------------------------ Prototype audition examples
    const std::vector<AuditionExample>& auditionExamples()
    {
        static const std::vector<AuditionExample> examples = []
        {
            const auto& sp = specs();
            struct BandInit { float freq, gain, q; int type; float dynRange; float thr; };
            auto build = [&] (const char* id, const char* name, const char* desc,
                              float loCut, float hiCut, const std::array<BandInit, 6>& bs) -> AuditionExample
            {
                AuditionExample ex;
                ex.id = id;
                ex.name = name;
                ex.group = "6 Band Examples";
                ex.description = desc;
                for (const auto& s : sp)
                    ex.params[s.id] = s.defaultValue;
                ex.params["view"] = 1.0f;
                ex.params["lc"]   = loCut;
                ex.params["hc"]   = hiCut;
                ex.params["lcOn"] = loCut > 20.5f ? 1.0f : 0.0f;
                ex.params["hcOn"] = hiCut < 19900.0f ? 1.0f : 0.0f;
                for (int b = 0; b < 6; ++b)
                {
                    const int base = bandParamBase + b * paramsPerBand;
                    const auto& bi = bs[static_cast<size_t> (b)];
                    ex.params[sp[static_cast<size_t> (base + bFreq)].id]      = bi.freq;
                    ex.params[sp[static_cast<size_t> (base + bGain)].id]      = bi.gain;
                    ex.params[sp[static_cast<size_t> (base + bQ)].id]         = bi.q;
                    ex.params[sp[static_cast<size_t> (base + bType)].id]      = static_cast<float> (bi.type);
                    ex.params[sp[static_cast<size_t> (base + bOn)].id]        = 1.0f;
                    ex.params[sp[static_cast<size_t> (base + bDyn)].id]       = std::abs (bi.dynRange) > 0.01f ? 1.0f : 0.0f;
                    ex.params[sp[static_cast<size_t> (base + bRange)].id]     = std::abs (bi.dynRange) > 0.01f ? bi.dynRange : -3.0f;
                    ex.params[sp[static_cast<size_t> (base + bThreshold)].id] = bi.thr;
                }
                return ex;
            };

            return std::vector<AuditionExample> {
                build ("mrEqExampleVocalDetail", "Vocal Detail",
                       "Dynamic presence lift at 1.55 kHz (-4.5 dB range), clean low cut, dip at 205 Hz, gentle top air.",
                       43.0f, 20000.0f, { {
                           { 75.0f,    -3.0f, 0.80f, 1,  0.0f, -38.0f },
                           { 205.0f,   -4.4f, 3.40f, 0,  0.0f, -38.0f },
                           { 485.0f,    2.1f, 1.20f, 0,  0.0f, -38.0f },
                           { 1550.0f,   6.8f, 0.86f, 0, -4.5f, -48.0f },
                           { 4400.0f,  -2.6f, 2.40f, 0,  0.0f, -38.0f },
                           { 10500.0f,  4.0f, 0.82f, 2,  0.0f, -38.0f }
                       } }),
                build ("mrEqExampleResonanceControl", "Resonance Control",
                       "Notch at 245 Hz, dynamic upper-mid control at 3.5 kHz (-8.0 dB range), gentle cuts.",
                       56.0f, 17200.0f, { {
                           { 95.0f,    0.0f, 1.00f, 0,  0.0f, -38.0f },
                           { 245.0f,   0.0f, 9.00f, 3,  0.0f, -38.0f },
                           { 580.0f,  -4.0f, 3.50f, 0,  0.0f, -38.0f },
                           { 1760.0f,  2.0f, 1.20f, 0,  0.0f, -38.0f },
                           { 3500.0f,  0.0f, 2.00f, 0, -8.0f, -49.0f },
                           { 9400.0f,  3.0f, 0.90f, 2,  0.0f, -38.0f }
                       } }),
                build ("mrEqExampleAirAndBody", "Air & Body",
                       "Warm low shelf with dynamic high-shelf air control at 9.7 kHz (-3.0 dB range).",
                       70.0f, 20000.0f, { {
                           { 120.0f,   2.1f, 0.90f, 1,  0.0f, -38.0f },
                           { 310.0f,  -2.8f, 1.50f, 0,  0.0f, -38.0f },
                           { 800.0f,   1.0f, 1.00f, 0,  0.0f, -38.0f },
                           { 2300.0f, -1.0f, 2.00f, 0,  0.0f, -38.0f },
                           { 5300.0f,  1.0f, 1.50f, 0,  0.0f, -38.0f },
                           { 9700.0f,  6.0f, 0.95f, 2, -3.0f, -52.0f }
                       } }),
                build ("mrEqExampleVioletArc", "Violet Arc",
                       "Dual dynamic bands at 1.28 kHz and 6.35 kHz with broad midrange shaping.",
                       64.0f, 20000.0f, { {
                           { 48.0f,   -1.0f, 0.70f, 1,  0.0f, -38.0f },
                           { 140.0f,  -2.3f, 1.40f, 0,  0.0f, -38.0f },
                           { 530.0f,   0.7f, 1.50f, 0,  0.0f, -38.0f },
                           { 1280.0f,  7.8f, 0.64f, 0, -4.8f, -48.0f },
                           { 6350.0f, -5.0f, 1.00f, 0, -4.5f, -52.0f },
                           { 11400.0f, 1.6f, 0.80f, 2,  0.0f, -38.0f }
                       } })
            };
        }();
        return examples;
    }
}
