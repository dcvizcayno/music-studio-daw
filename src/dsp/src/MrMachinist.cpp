#include <ms/dsp/MrMachinist.h>

#include "Biquad.h"
#include "Glide.h"
#include "Oversampler4.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace ms::dsp::mrMachinist
{
    namespace
    {
        constexpr double kTwoPi = 6.28318530717958647692;
        constexpr int kControlBlock = 16;          ///< Nonlinear and filter coefficients refresh every 16 samples.
        constexpr int kWfGuardSamples = 4;         ///< Cubic interpolation guard added to the 1 ms wow/flutter centre.
        constexpr float kVuReferencePeak = 0.125892541f;                          ///< -18 dBFS peak sine = 0 VU
        constexpr float kVuReferenceAverage = kVuReferencePeak * 0.636619772f;    ///< its rectified average (2 / pi)

        [[nodiscard]] float sanitize (float x) noexcept
        {
            return std::isfinite (x) ? std::clamp (x, -64.0f, 64.0f) : 0.0f;
        }

        /** Flush the tiniest values to exact zero: denormal safety, and exact silence once tails have decayed. */
        [[nodiscard]] float flush (float x) noexcept
        {
            return std::fabs (x) < 1.0e-20f ? 0.0f : x;
        }

        [[nodiscard]] float dbToGain (float db) noexcept
        {
            return std::fabs (db) <= 1.0e-6f ? 1.0f : std::pow (10.0f, db * 0.05f);
        }

        [[nodiscard]] uint64_t splitmix (uint64_t& state) noexcept
        {
            uint64_t z = (state += 0x9e3779b97f4a7c15ull);
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
            return z ^ (z >> 31);
        }

        /** A biquad that cannot leave denormals behind. */
        struct Filt
        {
            detail::Biquad bq;

            float run (float x) noexcept
            {
                const float y = bq.run (x);
                if (std::fabs (bq.z1) < 1.0e-25 && std::fabs (bq.z2) < 1.0e-25)
                    bq.z1 = bq.z2 = 0.0;
                return flush (y);
            }

            void clear() noexcept { bq.clear(); }

            void copyCoefs (const detail::Biquad& t) noexcept
            {
                bq.b0 = t.b0; bq.b1 = t.b1; bq.b2 = t.b2; bq.a1 = t.a1; bq.a2 = t.a2;
            }
        };

        struct DcBlocker
        {
            void prepare (double sr) noexcept
            {
                r = static_cast<float> (std::clamp (1.0 - kTwoPi * 7.0 / std::max (8000.0, sr), 0.90, 0.99995));
                reset();
            }

            void reset() noexcept { x1 = y1 = 0.0f; }

            float run (float x) noexcept
            {
                const float y = flush (x - x1 + r * y1);
                x1 = x;
                y1 = y;
                return y;
            }

            float r = 0.9991f, x1 = 0.0f, y1 = 0.0f;
        };

        /** Power-of-two cubic fractional delay for the shared wow/flutter trajectory. */
        struct WfDelay
        {
            void allocate (int maxSamples)
            {
                uint32_t p = 64u;
                while (p < static_cast<uint32_t> (maxSamples + 16))
                    p <<= 1u;
                buf.assign (p, 0.0f);
                mask = p - 1u;
                writePos = 0u;
            }

            void clear() noexcept
            {
                std::fill (buf.begin(), buf.end(), 0.0f);
                writePos = 0u;
            }

            void push (float x) noexcept
            {
                buf[writePos] = x;
                writePos = (writePos + 1u) & mask;
            }

            /** Delay in samples relative to the sample just pushed (0 = the newest). */
            [[nodiscard]] float read (double delaySamples) const noexcept
            {
                const double d = std::clamp (delaySamples, 2.0, static_cast<double> (mask - 4u));
                const double readIdx = static_cast<double> (writePos) - 1.0 - d;
                const auto i1 = static_cast<int64_t> (std::floor (readIdx));
                const float frac = static_cast<float> (readIdx - static_cast<double> (i1));
                const auto at = [this] (int64_t idx) noexcept { return buf[static_cast<uint32_t> (idx) & mask]; };

                const float ym1 = at (i1 - 1);
                const float y0  = at (i1);
                const float y1  = at (i1 + 1);
                const float y2  = at (i1 + 2);
                if (frac == 0.0f)
                    return y0;   // exact integer delay at W/F zero

                const float c1 = 0.5f * (y1 - ym1);
                const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
                const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
                return ((c3 * frac + c2) * frac + c1) * frac + y0;
            }

            std::vector<float> buf;
            uint32_t mask = 0u;
            uint32_t writePos = 0u;
        };

        /** Spectrally shaped tape hiss: unit-variance white, high-passed, with a broad presence lift and a top roll-off.
            The filter's exact power gain is measured from its impulse response so the stream hits its RMS target. */
        struct HissChannel
        {
            detail::Biquad hp, pk, lp;
            uint64_t rng = 1u;

            void design (double sr) noexcept
            {
                hp.highPass (sr, 90.0, 0.7071);
                pk.peak (sr, 3500.0, 0.45, 4.0);
                lp.lowPass (sr, std::min (13000.0, sr * 0.42), 0.7071);
            }

            void clearState() noexcept { hp.clear(); pk.clear(); lp.clear(); }

            float next() noexcept
            {
                // Uniform [-1, 1) scaled to unit variance (variance 1/3).
                const float white = static_cast<float> (static_cast<int32_t> (splitmix (rng) >> 32)) * (1.0f / 2147483648.0f);
                return lp.run (pk.run (hp.run (white * 1.7320508f)));
            }

            /** Power gain of the shaping chain (sum of squared impulse response). */
            [[nodiscard]] double powerGain() const noexcept
            {
                detail::Biquad a = hp, b = pk, c = lp;
                a.clear(); b.clear(); c.clear();
                double energy = 0.0;
                for (int i = 0; i < 32768; ++i)
                {
                    const float y = c.run (b.run (a.run (i == 0 ? 1.0f : 0.0f)));
                    energy += static_cast<double> (y) * static_cast<double> (y);
                }
                return energy;
            }
        };

        std::atomic<uint64_t> instanceCounter { 0 };

        [[nodiscard]] uint64_t nextInstanceSeed() noexcept
        {
            uint64_t s = 0x4d41434849ull + instanceCounter.fetch_add (1, std::memory_order_relaxed) * 0x632be59bd9b4e019ull;
            return splitmix (s);
        }

        class MrMachinist final : public Effect
        {
        public:
            MrMachinist() : Effect (EffectType::mrMachinist), instanceSeed (nextInstanceSeed())
            {
                configure (48000.0);
                reset();
            }

            void prepare (double sr, int) override
            {
                configure (sr);
                reset();
            }

            void reset() noexcept override
            {
                for (auto& o : oversamplers) o.clear();
                for (auto& f : bump75) f.clear();
                for (auto& f : hf75) f.clear();
                for (auto& f : bump15) f.clear();
                for (auto& f : hf15) f.clear();
                for (auto& f : biasHi) f.clear();
                for (auto& f : biasLo) f.clear();
                for (auto& d : dcBlock) d.reset();
                for (auto& w : wfLines) w.clear();
                std::fill (invRing.begin(), invRing.end(), 1.0f);
                invPos = 0;
                lowState = { 0.0f, 0.0f };
                wowPhase = 0.0;
                flutterPhase = 0.0;
                wasPlaying = false;
                vuEnv = { 0.0f, 0.0f };

                inGlide.reset();
                driveGlide.reset();
                outGlide.reset();
                ipsGlide.reset();
                wfGlide.reset();
                biasGlide.reset();
                hissAmp = 0.0f;
                controlCount = 0;
                cachedBiasHiDb = cachedBiasLoDb = 1.0e9f;

                uint64_t s = instanceSeed;
                for (size_t c = 0; c < 2; ++c)
                {
                    hiss[c].clearState();
                    hiss[c].rng = splitmix (s) ^ (0x5441504500ull + c * 0x9e3779b9ull);
                }

                telVu.store (-20.0f, std::memory_order_relaxed);
                telPeak.store (-96.0f, std::memory_order_relaxed);
                telOverload.store (false, std::memory_order_relaxed);
                telActivity.store (0.0f, std::memory_order_relaxed);
                peakHold = 0.0f;
                activityHold = 0.0f;
            }

            void setTransportBeat (double, bool playing) noexcept override
            {
                // A fresh play start restarts the shared wow/flutter trajectory deterministically.
                if (playing && ! wasPlaying)
                {
                    wowPhase = 0.0;
                    flutterPhase = 0.0;
                }
                wasPlaying = playing;
            }

            int latencySamples() const noexcept override { return latency; }

            void process (float* left, float* right, int n, const float*, const float*, double) noexcept override
            {
                if (n <= 0 || left == nullptr || right == nullptr)
                    return;

                const auto finiteParam = [this] (int idx, float lo, float hi, float fallback) noexcept
                {
                    const float v = param (idx);
                    return std::isfinite (v) ? std::clamp (v, lo, hi) : fallback;
                };

                const float inGainT = dbToGain (finiteParam (inputDbIndex, -24.0f, 24.0f, 0.0f));
                const float driveT = finiteParam (driveIndex, 0.0f, 10.0f, 0.0f);
                const float outGainT = dbToGain (finiteParam (outputDbIndex, -24.0f, 24.0f, 0.0f));
                const float ipsT = finiteParam (ipsIndex, 0.0f, 1.0f, 1.0f) >= 0.5f ? 1.0f : 0.0f;
                const float wfT = finiteParam (wowFlutterIndex, 0.0f, 1.0f, 0.0f);
                const int noiseIdx = static_cast<int> (std::lround (finiteParam (noiseIndex, 0.0f, 81.0f, 0.0f)));
                const float hissT = noiseIdx <= 0 ? 0.0f : std::pow (10.0f, noiseTargetDbfs (noiseIdx) * 0.05f);
                const float biasT = finiteParam (biasIndex, -1.0f, 1.0f, 0.0f);

                const double wowInc = 0.6 / sampleRate;
                const double flutterInc = 5.5 / sampleRate;
                const double wowDepthSamples = 0.00070 * sampleRate;
                const double flutterDepthSamples = 0.00006 * sampleRate;
                const double maxExcursion = static_cast<double> (wfCenter) - 1.0;
                const double wfDelayCentre = static_cast<double> (wfCenter + kWfGuardSamples);

                float blockPeak = 0.0f;
                float blockActivity = 0.0f;
                float* io[2] = { left, right };

                for (int i = 0; i < n; ++i)
                {
                    const float xin[2] = { sanitize (left[i]), sanitize (right[i]) };

                    const float gIn = inGlide.next (inGainT);
                    const float drive = driveGlide.next (driveT);
                    const float outGain = outGlide.next (outGainT);
                    const float ips = ipsGlide.next (ipsT);
                    const float wfAmt = wfGlide.next (wfT);
                    const float bias = biasGlide.next (biasT);

                    if (controlCount == 0)
                        updateControl (drive, bias, ips);
                    if (++controlCount >= kControlBlock)
                        controlCount = 0;

                    // Reciprocal of the smoothed input gain, aligned to the audio's fixed latency.
                    const float invDelayed = invRing[static_cast<size_t> (invPos)];
                    invRing[static_cast<size_t> (invPos)] = 1.0f / gIn;
                    if (++invPos >= latency)
                        invPos = 0;

                    // One shared stereo wow/flutter trajectory (zero movement at exactly zero amount).
                    double delay = wfDelayCentre;
                    if (wfAmt > 0.0f)
                    {
                        const double depth = std::pow (static_cast<double> (wfAmt), 1.25);
                        const double mod = depth * (wowDepthSamples * std::sin (kTwoPi * wowPhase)
                                                    + flutterDepthSamples * std::sin (kTwoPi * flutterPhase));
                        delay += std::clamp (mod, -maxExcursion, maxExcursion);
                    }
                    wowPhase += wowInc;       if (wowPhase >= 1.0) wowPhase -= 1.0;
                    flutterPhase += flutterInc; if (flutterPhase >= 1.0) flutterPhase -= 1.0;

                    float wfOut[2] {};
                    for (size_t c = 0; c < 2; ++c)
                    {
                        const float xs = xin[c] * gIn;
                        blockActivity = std::max (blockActivity, std::fabs (xs) * tubeK);

                        // Tube + tape inside one 4x oversampling pass.
                        float up[4] {};
                        oversamplers[c].upsample (xs, up);
                        for (int k = 0; k < 4; ++k)
                        {
                            const float u = up[k];
                            // Asymmetric tube transfer, small-signal slope exactly 1.
                            const float tube = (std::tanh (tubeK * u + tubeA) - tubeTanhA) * tubeNorm * tubeInvK;

                            // Magnetic soft knee: highs saturate earlier than lows (self-erasure), slope 1 for both.
                            lowState[c] = flush (lowState[c] + tapeSplit * (tube - lowState[c]));
                            const float lo = lowState[c];
                            const float hi = tube - lo;
                            float ls = std::tanh (kLow * lo) * invKLow;
                            ls += evenAmt * ls * std::fabs (ls);
                            const float hs = std::tanh (kHigh * hi) * invKHigh;
                            up[k] = ls + hs;
                        }
                        float s = flush (oversamplers[c].downsample (up));
                        s = dcBlock[c].run (s);

                        // Replay response: two speed voicings crossfaded, then the bias tilt.
                        const float v75 = hf75[c].run (bump75[c].run (s));
                        const float v15 = hf15[c].run (bump15[c].run (s));
                        s = ips * v15 + (1.0f - ips) * v75;
                        s = biasHi[c].run (biasLo[c].run (s));

                        wfLines[c].push (s);
                        wfOut[c] = wfLines[c].read (delay);
                    }

                    // VU tap: after replay and wow/flutter, before the inverse trim and hiss.
                    // Each channel is rectified on its own, so opposite polarity cannot cancel.
                    vuEnv[0] = flush (vuEnv[0] + vuCoef * (std::fabs (wfOut[0]) - vuEnv[0]));
                    vuEnv[1] = flush (vuEnv[1] + vuCoef * (std::fabs (wfOut[1]) - vuEnv[1]));

                    // Calibrated hiss (independent of INPUT and DRIVE, follows OUTPUT).
                    if (hissT > 0.0f || hissAmp > 0.0f)
                    {
                        hissAmp += (hissT - hissAmp) * hissCoef;
                        if (hissT == 0.0f && hissAmp < 1.0e-9f)
                            hissAmp = 0.0f;
                        else if (hissT > 0.0f && std::fabs (hissT - hissAmp) < 1.0e-4f * hissT)
                            hissAmp = hissT;
                    }
                    const bool hissOn = hissAmp > 0.0f;

                    for (size_t c = 0; c < 2; ++c)
                    {
                        float y = wfOut[c] * invDelayed;
                        if (hissOn)
                            y += hiss[c].next() * hissNorm * hissAmp;
                        y = sanitize (y * outGain);
                        blockPeak = std::max (blockPeak, std::fabs (y));
                        io[c][i] = y;
                    }
                }

                publishTelemetry (n, blockPeak, blockActivity);
            }

            [[nodiscard]] Telemetry telemetry() const noexcept
            {
                Telemetry t;
                t.vuDb = telVu.load (std::memory_order_relaxed);
                t.outputPeakDb = telPeak.load (std::memory_order_relaxed);
                t.overload = telOverload.load (std::memory_order_relaxed);
                t.driveActivity = telActivity.load (std::memory_order_relaxed);
                return t;
            }

            void clearOverloadFlag() noexcept { telOverload.store (false, std::memory_order_relaxed); }

        private:
            void configure (double sr)
            {
                sampleRate = std::clamp (sr, 8000.0, 384000.0);
                wfCenter = std::max (4, static_cast<int> (std::lround (0.001 * sampleRate)));
                latency = detail::Oversampler4::latency + wfCenter + kWfGuardSamples;

                const int maxExcursion = static_cast<int> (std::ceil (0.00076 * sampleRate)) + 2;
                for (auto& w : wfLines)
                    w.allocate (wfCenter + kWfGuardSamples + maxExcursion + 8);
                invRing.assign (static_cast<size_t> (latency), 1.0f);
                invPos = 0;

                for (auto& d : dcBlock) d.prepare (sampleRate);

                inGlide.prepare (sampleRate, 10.0f);
                driveGlide.prepare (sampleRate, 15.0f);
                outGlide.prepare (sampleRate, 10.0f);
                ipsGlide.prepare (sampleRate, 3.0f);   // ~10 ms crossfade between the two speed voicings
                wfGlide.prepare (sampleRate, 40.0f);
                biasGlide.prepare (sampleRate, 20.0f);
                hissCoef = 1.0f - std::exp (-1.0f / std::max (1.0f, 0.0012f * static_cast<float> (sampleRate)));   // ~5 ms to 98%
                vuCoef = 1.0f - std::exp (-1.0f / std::max (1.0f, 0.065f * static_cast<float> (sampleRate)));      // ~300 ms to 99%
                tapeSplit = static_cast<float> (1.0 - std::exp (-kTwoPi * 3000.0 / (sampleRate * 4.0)));

                // Speed voicings (design starting points, not hardware measurements).
                detail::Biquad t;
                const double nyq = sampleRate * 0.42;
                t.peak (sampleRate, 55.0, 0.8, 2.4);                       setAll (bump75, t);
                t.highShelf (sampleRate, std::min (9000.0, nyq), -3.0);    setAll (hf75, t);
                t.peak (sampleRate, 85.0, 0.9, 0.7);                       setAll (bump15, t);
                t.highShelf (sampleRate, std::min (14000.0, nyq), -0.4);   setAll (hf15, t);

                // Hiss: per-rate shaping, normalised by its measured power gain.
                for (auto& h : hiss)
                    h.design (sampleRate);
                const double g = hiss[0].powerGain();
                hissNorm = g > 1.0e-12 ? static_cast<float> (1.0 / std::sqrt (g)) : 1.0f;
            }

            static void setAll (std::array<Filt, 2>& f, const detail::Biquad& t) noexcept
            {
                for (auto& x : f)
                    x.copyCoefs (t);
            }

            void updateControl (float drive, float bias, float ips) noexcept
            {
                const float posB = std::max (bias, 0.0f);
                const float negB = std::max (-bias, 0.0f);

                tubeK = 1.0f + 0.35f * drive;
                tubeInvK = 1.0f / tubeK;
                tubeA = 0.08f + 0.022f * drive;
                tubeTanhA = std::tanh (tubeA);
                tubeNorm = 1.0f / (1.0f - tubeTanhA * tubeTanhA);

                const float tapeDrive = 1.0f + 0.12f * drive;
                kLow = tapeDrive * (1.0f + 0.40f * posB - 0.10f * negB);
                const float hfBase = 2.3f + (1.5f - 2.3f) * ips;   // 7.5 IPS saturates highs earlier
                kHigh = tapeDrive * hfBase * (1.0f + 0.80f * negB) * (1.0f - 0.45f * posB);
                invKLow = 1.0f / kLow;
                invKHigh = 1.0f / kHigh;
                evenAmt = 0.03f + 0.06f * posB;

                // Bias tonal tilt: negative = brighter top, positive = softer top and denser lower mids.
                const float hiDb = -3.0f * bias;
                const float loDb = 1.5f * posB;
                if (std::fabs (hiDb - cachedBiasHiDb) > 0.004f)
                {
                    cachedBiasHiDb = hiDb;
                    detail::Biquad t;
                    if (std::fabs (hiDb) < 1.0e-3f) t.identity();
                    else t.highShelf (sampleRate, std::min (7000.0, sampleRate * 0.42), static_cast<double> (hiDb));
                    setAll (biasHi, t);
                }
                if (std::fabs (loDb - cachedBiasLoDb) > 0.004f)
                {
                    cachedBiasLoDb = loDb;
                    detail::Biquad t;
                    if (std::fabs (loDb) < 1.0e-3f) t.identity();
                    else t.lowShelf (sampleRate, 220.0, static_cast<double> (loDb));
                    setAll (biasLo, t);
                }
            }

            void publishTelemetry (int n, float blockPeak, float blockActivity) noexcept
            {
                const float env = std::max (vuEnv[0], vuEnv[1]);
                const float vu = 20.0f * std::log10 (std::max (env, 1.0e-6f) / kVuReferenceAverage);
                telVu.store (std::clamp (vu, -40.0f, 12.0f), std::memory_order_relaxed);

                const float decay = std::exp (-static_cast<float> (n) / (0.5f * static_cast<float> (sampleRate)));
                peakHold = std::max (blockPeak, peakHold * decay);
                telPeak.store (std::max (-96.0f, 20.0f * std::log10 (std::max (peakHold, 1.0e-5f))), std::memory_order_relaxed);
                if (blockPeak >= 1.0f)
                    telOverload.store (true, std::memory_order_relaxed);

                const float act = std::clamp ((blockActivity - 0.25f) / 1.5f, 0.0f, 1.0f);
                activityHold = std::max (act, activityHold * decay);
                telActivity.store (activityHold, std::memory_order_relaxed);
            }

            double sampleRate = 48000.0;
            int wfCenter = 48;
            int latency = 68;
            const uint64_t instanceSeed;

            std::array<detail::Oversampler4, 2> oversamplers {};
            std::array<Filt, 2> bump75 {}, hf75 {}, bump15 {}, hf15 {}, biasHi {}, biasLo {};
            std::array<DcBlocker, 2> dcBlock {};
            std::array<WfDelay, 2> wfLines {};
            std::array<HissChannel, 2> hiss {};
            std::array<float, 2> lowState { 0.0f, 0.0f };
            std::array<float, 2> vuEnv { 0.0f, 0.0f };

            std::vector<float> invRing;
            int invPos = 0;

            // Control-rate derived values.
            float tubeK = 1.0f, tubeInvK = 1.0f, tubeA = 0.08f, tubeTanhA = 0.0798f, tubeNorm = 1.0f;
            float kLow = 1.0f, kHigh = 2.3f, invKLow = 1.0f, invKHigh = 0.43f, evenAmt = 0.03f;
            float tapeSplit = 0.1f;
            float cachedBiasHiDb = 1.0e9f, cachedBiasLoDb = 1.0e9f;
            int controlCount = 0;

            double wowPhase = 0.0, flutterPhase = 0.0;
            bool wasPlaying = false;

            float hissAmp = 0.0f, hissCoef = 0.01f, hissNorm = 1.0f, vuCoef = 0.0003f;

            detail::Glide inGlide {}, driveGlide {}, outGlide {}, ipsGlide {}, wfGlide {}, biasGlide {};

            float peakHold = 0.0f, activityHold = 0.0f;
            std::atomic<float> telVu { -20.0f };
            std::atomic<float> telPeak { -96.0f };
            std::atomic<bool> telOverload { false };
            std::atomic<float> telActivity { 0.0f };
        };

        [[nodiscard]] const std::string& noiseChoices()
        {
            static const std::string list = []
            {
                std::string s = "Off";
                for (int k = 1; k <= 81; ++k)
                    s += "|" + std::to_string (k - 121) + " dBFS";
                return s;
            }();
            return list;
        }
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "inputDb",    "Input",        "dB", -24.0f, 24.0f, 0.0f },
            ParamSpec { "drive",      "Drive",        "",     0.0f, 10.0f, 0.0f },
            ParamSpec { "outputDb",   "Output",       "dB", -24.0f, 24.0f, 0.0f },
            ParamSpec { "ips",        "Tape speed",   "",     0.0f,  1.0f, 1.0f, false, false, "7.5 IPS|15 IPS" },
            ParamSpec { "wowFlutter", "Wow / flutter", "%",   0.0f,  1.0f, 0.0f },
            ParamSpec { "noise",      "Noise",        "",     0.0f, 81.0f, 0.0f, false, false, noiseChoices().c_str() },
            ParamSpec { "bias",       "Bias",         "%",   -1.0f,  1.0f, 0.0f }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrMachinist>();
    }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrMachinist)
            return {};
        return static_cast<const MrMachinist&> (fx).telemetry();
    }

    void clearOverload (Effect& fx) noexcept
    {
        if (fx.type() == EffectType::mrMachinist)
            static_cast<MrMachinist&> (fx).clearOverloadFlag();
    }
}
