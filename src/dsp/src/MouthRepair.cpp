#include <ms/dsp/MouthRepair.h>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace ms::dsp::mouthRepair
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;

        struct Biquad
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
            double z1 = 0.0, z2 = 0.0;

            void reset() noexcept { z1 = z2 = 0.0; }

            static Biquad makeHighPass (double sr, double fc, double q = 0.7071067811865476) noexcept
            {
                Biquad bq;
                const double w0 = 2.0 * kPi * std::clamp (fc, 20.0, sr * 0.45) / sr;
                const double c = std::cos (w0);
                const double s = std::sin (w0);
                const double alpha = s / (2.0 * q);
                const double a0 = 1.0 + alpha;
                bq.b0 = (1.0 + c) * 0.5 / a0;
                bq.b1 = -(1.0 + c) / a0;
                bq.b2 = (1.0 + c) * 0.5 / a0;
                bq.a1 = (-2.0 * c) / a0;
                bq.a2 = (1.0 - alpha) / a0;
                return bq;
            }

            static Biquad makeLowPass (double sr, double fc, double q = 0.7071067811865476) noexcept
            {
                Biquad bq;
                const double w0 = 2.0 * kPi * std::clamp (fc, 20.0, sr * 0.45) / sr;
                const double c = std::cos (w0);
                const double s = std::sin (w0);
                const double alpha = s / (2.0 * q);
                const double a0 = 1.0 + alpha;
                bq.b0 = (1.0 - c) * 0.5 / a0;
                bq.b1 = (1.0 - c) / a0;
                bq.b2 = (1.0 - c) * 0.5 / a0;
                bq.a1 = (-2.0 * c) / a0;
                bq.a2 = (1.0 - alpha) / a0;
                return bq;
            }

            static Biquad makeBandPass (double sr, double fc, double q = 0.85) noexcept
            {
                Biquad bq;
                const double w0 = 2.0 * kPi * std::clamp (fc, 40.0, sr * 0.45) / sr;
                const double c = std::cos (w0);
                const double s = std::sin (w0);
                const double alpha = s / (2.0 * q);
                const double a0 = 1.0 + alpha;
                bq.b0 = alpha / a0;
                bq.b1 = 0.0;
                bq.b2 = -alpha / a0;
                bq.a1 = (-2.0 * c) / a0;
                bq.a2 = (1.0 - alpha) / a0;
                return bq;
            }

            float processSample (float x) noexcept
            {
                const double in = std::isfinite (x) ? static_cast<double> (x) : 0.0;
                const double out = b0 * in + z1;
                z1 = b1 * in - a1 * out + z2;
                z2 = b2 * in - a2 * out;
                return static_cast<float> (out);
            }
        };

        /** Zero-phase forward + backward biquad filter over a slice (in-place). */
        void filterZeroPhase (std::vector<float>& buf, const Biquad& proto)
        {
            if (buf.empty())
                return;
            Biquad fwd = proto;
            fwd.reset();
            for (float& s : buf)
                s = fwd.processSample (s);

            Biquad bwd = proto;
            bwd.reset();
            for (int i = static_cast<int> (buf.size()) - 1; i >= 0; --i)
                buf[static_cast<size_t> (i)] = bwd.processSample (buf[static_cast<size_t> (i)]);
        }

        [[nodiscard]] float sliceRms (const std::vector<float>& x, int a, int b) noexcept
        {
            const int n = static_cast<int> (x.size());
            a = std::clamp (a, 0, n);
            b = std::clamp (b, a, n);
            if (b <= a)
                return 0.0f;
            double sum = 0.0;
            for (int i = a; i < b; ++i)
                sum += static_cast<double> (x[static_cast<size_t> (i)]) * static_cast<double> (x[static_cast<size_t> (i)]);
            return static_cast<float> (std::sqrt (sum / static_cast<double> (b - a)));
        }

        /** Smooth cubic Hermite interpolation over [s0, s1) matching endpoint values and local slopes. */
        void interpolateImpulse (float* dst, const float* src, int numSamples, int s0, int s1) noexcept
        {
            s0 = std::clamp (s0, 0, numSamples);
            s1 = std::clamp (s1, s0, numSamples);
            const int len = s1 - s0;
            if (len <= 0)
                return;

            const int leftIdx  = std::max (0, s0 - 1);
            const int rightIdx = std::min (numSamples - 1, s1);
            const float y0 = std::isfinite (src[leftIdx])  ? src[leftIdx]  : 0.0f;
            const float y1 = std::isfinite (src[rightIdx]) ? src[rightIdx] : 0.0f;

            // Estimate gentle endpoint tangents from 3-sample clean context outside the impulse
            auto estimateSlope = [src, numSamples] (int idx, int dir) noexcept -> float
            {
                const int i1 = std::clamp (idx + dir, 0, numSamples - 1);
                const int i2 = std::clamp (idx + dir * 2, 0, numSamples - 1);
                const float v0 = std::isfinite (src[idx]) ? src[idx] : 0.0f;
                const float v1 = std::isfinite (src[i1])  ? src[i1]  : v0;
                const float v2 = std::isfinite (src[i2])  ? src[i2]  : v1;
                const float slope = (dir < 0) ? (v0 - 0.5f * (v1 + v2)) * 0.66f
                                              : (0.5f * (v1 + v2) - v0) * 0.66f;
                return std::clamp (slope, -0.15f, 0.15f);
            };

            const float m0 = estimateSlope (leftIdx, -1) * static_cast<float> (len + 1);
            const float m1 = estimateSlope (rightIdx, 1) * static_cast<float> (len + 1);

            for (int i = 0; i < len; ++i)
            {
                const float t = static_cast<float> (i + 1) / static_cast<float> (len + 1);
                const float t2 = t * t;
                const float t3 = t2 * t;
                const float h00 =  2.0f * t3 - 3.0f * t2 + 1.0f;
                const float h10 =         t3 - 2.0f * t2 + t;
                const float h01 = -2.0f * t3 + 3.0f * t2;
                const float h11 =         t3 -        t2;
                const float val = h00 * y0 + h10 * m0 + h01 * y1 + h11 * m1;
                dst[s0 + i] = std::isfinite (val) ? val : y0;
            }
        }
    }

    std::vector<Event> detect (const std::vector<const float*>& channels,
                               int numSamples,
                               double sampleRate,
                               const DetectOptions& opts,
                               const std::atomic<bool>* cancel)
    {
        std::vector<Event> events;
        if (channels.empty() || numSamples <= 0 || sampleRate <= 0.0)
            return events;
        if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
            return events;

        const int s0 = std::clamp (opts.fromSample, 0, numSamples);
        const int s1 = (opts.toSample <= 0) ? numSamples : std::clamp (opts.toSample, s0, numSamples);
        const int len = s1 - s0;
        if (len < 64)
            return events;

        // Build mono analysis sum across channels (keeps detection stereo-consistent)
        const int nCh = static_cast<int> (channels.size());
        const float invCh = 1.0f / static_cast<float> (nCh);
        std::vector<float> mono (static_cast<size_t> (len), 0.0f);
        for (int i = 0; i < len; ++i)
        {
            float sum = 0.0f;
            for (int ch = 0; ch < nCh; ++ch)
            {
                const float v = channels[static_cast<size_t> (ch)][s0 + i];
                if (std::isfinite (v))
                    sum += v;
            }
            mono[static_cast<size_t> (i)] = sum * invCh;
        }

        std::uint64_t nextId = 1;

        // 1. MOUTH CLICK DETECTOR (short isolated HF impulses <= 6.5 ms; rejects T sounds, breaths, pick attacks)
        if (opts.detectClicks)
        {
            std::vector<float> hp = mono;
            Biquad hpf = Biquad::makeHighPass (sampleRate, 2200.0, 0.70710678);
            for (float& x : hp)
                x = hpf.processSample (x);

            const int hop = std::max (8, static_cast<int> (std::lround (0.0005 * sampleRate))); // 0.5 ms
            const int win = std::max (hop * 2, static_cast<int> (std::lround (0.0012 * sampleRate)));
            const int numFrames = std::max (1, (len - win) / hop + 1);
            std::vector<float> framePeak (static_cast<size_t> (numFrames), 0.0f);

            for (int f = 0; f < numFrames; ++f)
            {
                if (cancel != nullptr && (f & 127) == 0 && cancel->load (std::memory_order_relaxed))
                    return {};
                const int a = f * hop;
                const int b = std::min (len, a + win);
                float pk = 0.0f;
                for (int i = a; i < b; ++i)
                    pk = std::max (pk, std::abs (hp[static_cast<size_t> (i)]));
                framePeak[static_cast<size_t> (f)] = pk;
            }

            const float sens = std::clamp (opts.clickSensitivity, 0.0f, 1.0f);
            const float crestThresh = 9.0f - sens * 5.0f; // default 0.55 -> 6.25x local median
            const float absThresh   = 0.055f - sens * 0.035f; // default 0.55 -> ~0.036

            const int bgRadius = std::max (12, static_cast<int> (std::lround (0.025 / 0.0005))); // 25 ms
            const int guard    = std::max (4, static_cast<int> (std::lround (0.0035 / 0.0005))); // 3.5 ms
            const int maxClickSamples = std::max (16, static_cast<int> (std::lround (0.0065 * sampleRate))); // 6.5 ms max
            const int mergeGapSamples = std::max (16, static_cast<int> (std::lround (0.008 * sampleRate)));

            std::vector<float> bgSamples;
            bgSamples.reserve (static_cast<size_t> (bgRadius * 2));

            for (int f = 1; f + 1 < numFrames; ++f)
            {
                if (cancel != nullptr && (f & 63) == 0 && cancel->load (std::memory_order_relaxed))
                    return {};

                const float cur = framePeak[static_cast<size_t> (f)];
                if (cur < absThresh || cur < framePeak[static_cast<size_t> (f - 1)] || cur < framePeak[static_cast<size_t> (f + 1)])
                    continue;

                bgSamples.clear();
                const int fLo = std::max (0, f - bgRadius);
                const int fHi = std::min (numFrames - 1, f + bgRadius);
                for (int j = fLo; j <= fHi; ++j)
                    if (std::abs (j - f) > guard)
                        bgSamples.push_back (framePeak[static_cast<size_t> (j)]);

                if (bgSamples.size() < 6)
                    continue;
                std::nth_element (bgSamples.begin(), bgSamples.begin() + bgSamples.size() / 2, bgSamples.end());
                const float bgMed = std::max (1.0e-4f, bgSamples[bgSamples.size() / 2]);
                const float crest = cur / bgMed;
                if (crest < crestThresh)
                    continue;

                // Measure exact active impulse width around peak (at 22% of peak)
                const int center = std::clamp (f * hop + win / 2, 0, len - 1);
                int exactPeak = center;
                float bestAbs = 0.0f;
                const int searchA = std::max (0, f * hop);
                const int searchB = std::min (len, f * hop + win);
                for (int i = searchA; i < searchB; ++i)
                {
                    const float av = std::abs (hp[static_cast<size_t> (i)]);
                    if (av > bestAbs) { bestAbs = av; exactPeak = i; }
                }

                // Expand left/right while local 0.5 ms envelope stays elevated above max(bgMed*2.5, 0.22*cur)
                const float edgeFloor = std::max (bgMed * 2.5f, cur * 0.22f);
                int fLeft = f, fRight = f;
                while (fLeft > 0 && framePeak[static_cast<size_t> (fLeft - 1)] > edgeFloor && (fRight - fLeft) < 30)
                    --fLeft;
                while (fRight + 1 < numFrames && framePeak[static_cast<size_t> (fRight + 1)] > edgeFloor && (fRight - fLeft) < 30)
                    ++fRight;

                const int burstSamples = (fRight - fLeft + 1) * hop;
                // CRITICAL: Reject sustained bursts (> 6.5 ms) -> protects 'T' consonants & breaths!
                if (burstSamples > maxClickSamples)
                {
                    f = fRight + 1;
                    continue;
                }

                // CRITICAL: Reject musical/guitar pick attacks where a loud sustained note immediately follows!
                const int preA  = std::max (0, exactPeak - static_cast<int> (0.040 * sampleRate));
                const int preB  = std::max (0, exactPeak - static_cast<int> (0.006 * sampleRate));
                const int postA = std::min (len, exactPeak + static_cast<int> (0.006 * sampleRate));
                const int postB = std::min (len, exactPeak + static_cast<int> (0.045 * sampleRate));
                const float preRms  = sliceRms (mono, preA, preB);
                const float postRms = sliceRms (mono, postA, postB);
                if (postRms > 0.065f && postRms > preRms * 2.4f + 0.025f)
                {
                    f = fRight + 2;
                    continue; // Guitar pick / percussive musical onset -> preserve!
                }

                // Tight repair span around the click (1..3 ms each side, clamped <= 6.5 ms)
                const int pad = std::max (4, static_cast<int> (std::lround (0.0010 * sampleRate)));
                int evStart = std::max (0, fLeft * hop - pad);
                int evEnd   = std::min (len, fRight * hop + win + pad);
                if (evEnd - evStart > maxClickSamples)
                {
                    evStart = std::max (0, exactPeak - maxClickSamples / 2);
                    evEnd   = std::min (len, evStart + maxClickSamples);
                }

                Event ev;
                ev.id = nextId++;
                ev.kind = EventKind::mouthClick;
                ev.startSample = s0 + evStart;
                ev.endSample = s0 + evEnd;
                ev.peakSample = s0 + exactPeak;
                ev.peakMetricDb = static_cast<float> (20.0 * std::log10 (std::max (1.0f, crest)));
                ev.confidence = std::clamp ((crest - crestThresh) / (crestThresh * 1.5f) + 0.55f, 0.0f, 1.0f);
                ev.accepted = true;

                if (! events.empty() && events.back().kind == EventKind::mouthClick
                    && ev.startSample <= events.back().endSample + mergeGapSamples)
                {
                    if (ev.confidence > events.back().confidence)
                        events.back() = ev;
                }
                else
                {
                    events.push_back (ev);
                }
                f = fRight + 2;
            }
        }

        // 2. PLOSIVE DETECTOR (localized sub-130 Hz P/B wind bursts 15..160 ms; rejects T, breaths, pick attacks, clean vowels)
        if (opts.detectPlosives)
        {
            std::vector<float> lf = mono;
            std::vector<float> mid = mono;
            Biquad lpf = Biquad::makeLowPass (sampleRate, 125.0, 0.70710678);
            Biquad bpf = Biquad::makeBandPass (sampleRate, 950.0, 0.65);
            for (int i = 0; i < len; ++i)
            {
                lf[static_cast<size_t> (i)]  = lpf.processSample (mono[static_cast<size_t> (i)]);
                mid[static_cast<size_t> (i)] = bpf.processSample (mono[static_cast<size_t> (i)]);
            }

            const int hop = std::max (32, static_cast<int> (std::lround (0.005 * sampleRate))); // 5 ms
            const int win = std::max (hop * 2, static_cast<int> (std::lround (0.015 * sampleRate))); // 15 ms
            const int numFrames = std::max (1, (len - win) / hop + 1);
            std::vector<float> lfRms (static_cast<size_t> (numFrames), 0.0f);
            std::vector<float> midRms (static_cast<size_t> (numFrames), 0.0f);

            for (int f = 0; f < numFrames; ++f)
            {
                if (cancel != nullptr && (f & 63) == 0 && cancel->load (std::memory_order_relaxed))
                    return {};
                const int a = f * hop;
                const int b = std::min (len, a + win);
                lfRms[static_cast<size_t> (f)]  = sliceRms (lf, a, b);
                midRms[static_cast<size_t> (f)] = sliceRms (mid, a, b);
            }

            const float sens = std::clamp (opts.plosiveSensitivity, 0.0f, 1.0f);
            const float lfAbsThresh    = 0.11f - sens * 0.06f;  // default 0.55 -> ~0.077
            const float lfMidRatioMin  = 1.90f - sens * 0.90f;  // default 0.55 -> ~1.40 (sub-125 Hz dominates mid)
            const float lfJumpMin      = 2.60f - sens * 0.80f;  // default 0.55 -> ~2.16x local preceding LF

            const int minPlosiveFrames = std::max (2, static_cast<int> (std::lround (0.015 / 0.005))); // 15 ms
            const int maxPlosiveFrames = std::max (12, static_cast<int> (std::lround (0.170 / 0.005))); // 170 ms

            int f = 2;
            while (f + 1 < numFrames)
            {
                if (cancel != nullptr && (f & 31) == 0 && cancel->load (std::memory_order_relaxed))
                    return {};

                const float l = lfRms[static_cast<size_t> (f)];
                const float m = midRms[static_cast<size_t> (f)];
                const float ratio = l / (m + 0.010f);

                if (l >= lfAbsThresh && ratio >= lfMidRatioMin)
                {
                    // Check preceding LF baseline (120..20 ms before) to reject steady sustained bass/vowels
                    int preLo = std::max (0, f - 24);
                    int preHi = std::max (preLo, f - 4);
                    float preLf = 0.005f;
                    if (preHi > preLo)
                    {
                        std::vector<float> preSlice (lfRms.begin() + preLo, lfRms.begin() + preHi);
                        std::nth_element (preSlice.begin(), preSlice.begin() + preSlice.size() / 2, preSlice.end());
                        preLf = std::max (0.005f, preSlice[preSlice.size() / 2]);
                    }

                    // Expand across the contiguous LF puff
                    int fStart = f;
                    int fEnd = f;
                    float peakLf = l;
                    float peakRatio = ratio;
                    int peakFrame = f;

                    while (fStart > 0 && lfRms[static_cast<size_t> (fStart - 1)] > l * 0.30f && (fEnd - fStart) < maxPlosiveFrames)
                        --fStart;
                    while (fEnd + 1 < numFrames && lfRms[static_cast<size_t> (fEnd + 1)] > peakLf * 0.25f && (fEnd - fStart) <= maxPlosiveFrames + 4)
                    {
                        ++fEnd;
                        const float lfCur = lfRms[static_cast<size_t> (fEnd)];
                        if (lfCur > peakLf)
                        {
                            peakLf = lfCur;
                            peakFrame = fEnd;
                            peakRatio = lfCur / (midRms[static_cast<size_t> (fEnd)] + 0.010f);
                        }
                    }

                    const int durFrames = fEnd - fStart + 1;
                    if (durFrames >= minPlosiveFrames && durFrames <= maxPlosiveFrames
                        && peakLf >= preLf * lfJumpMin
                        && peakRatio >= lfMidRatioMin)
                    {
                        const int margin = static_cast<int> (std::lround (0.008 * sampleRate));
                        const int evStart = std::max (0, fStart * hop - margin);
                        const int evEnd   = std::min (len, fEnd * hop + win + margin);

                        Event ev;
                        ev.id = nextId++;
                        ev.kind = EventKind::plosive;
                        ev.startSample = s0 + evStart;
                        ev.endSample   = s0 + evEnd;
                        ev.peakSample  = s0 + std::clamp (peakFrame * hop + win / 2, evStart, evEnd - 1);
                        ev.peakMetricDb = static_cast<float> (20.0 * std::log10 (std::max (1.0f, peakRatio)));
                        ev.confidence = std::clamp ((peakRatio - lfMidRatioMin) / 2.0f + 0.60f, 0.0f, 1.0f);
                        ev.accepted = true;
                        events.push_back (ev);
                    }
                    f = fEnd + 3;
                }
                else
                {
                    ++f;
                }
            }
        }

        std::sort (events.begin(), events.end(), [] (const Event& a, const Event& b)
        {
            if (a.startSample != b.startSample)
                return a.startSample < b.startSample;
            return static_cast<int> (a.kind) < static_cast<int> (b.kind);
        });
        return events;
    }

    ApplyReport apply (const std::vector<const float*>& inChannels,
                       const std::vector<float*>& outChannels,
                       int numSamples,
                       double sampleRate,
                       const ApplyRequest& req,
                       const std::atomic<bool>* cancel)
    {
        ApplyReport report;

        if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
        {
            report.cancelled = true;
            report.error = "Mouth repair cancelled.";
            return report;
        }
        if (inChannels.empty() || inChannels.size() != outChannels.size() || numSamples <= 0 || sampleRate <= 0.0)
        {
            report.error = "Invalid audio buffer or sample rate for mouth click & plosive repair.";
            return report;
        }

        const int nCh = static_cast<int> (inChannels.size());
        // Always start from exact dry copy in working buffers so untouched/rejected regions are bit-identical
        std::vector<std::vector<float>> work (static_cast<size_t> (nCh));
        for (int ch = 0; ch < nCh; ++ch)
        {
            const float* src = inChannels[static_cast<size_t> (ch)];
            work[static_cast<size_t> (ch)].assign (src, src + numSamples);
        }

        const float plosiveRed = std::clamp (req.plosiveReduction, 0.0f, 1.0f);
        const double plosiveHz = std::clamp (static_cast<double> (req.plosiveCutoffHz), 75.0, 220.0);
        const Biquad hpfProto  = Biquad::makeHighPass (sampleRate, plosiveHz, 0.70710678);
        const int filterPad    = static_cast<int> (std::lround (0.040 * sampleRate));
        const int fadeSamples  = std::max (16, static_cast<int> (std::lround (0.010 * sampleRate)));

        for (size_t idx = 0; idx < req.events.size(); ++idx)
        {
            if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
            {
                report.cancelled = true;
                report.error = "Mouth repair cancelled.";
                return report;
            }

            const auto& ev = req.events[idx];
            if (! ev.accepted)
            {
                ++report.eventsSkipped;
                continue;
            }

            const int a = std::clamp (ev.startSample, 0, numSamples);
            const int b = std::clamp (ev.endSample, a, numSamples);
            if (b <= a)
            {
                ++report.eventsSkipped;
                continue;
            }

            if (ev.kind == EventKind::mouthClick)
            {
                for (int ch = 0; ch < nCh; ++ch)
                {
                    auto& buf = work[static_cast<size_t> (ch)];
                    interpolateImpulse (buf.data(), buf.data(), numSamples, a, b);
                }
                ++report.clicksRepaired;
            }
            else if (ev.kind == EventKind::plosive && plosiveRed > 1.0e-5f)
            {
                const int padA = std::max (0, a - filterPad);
                const int padB = std::min (numSamples, b + filterPad);
                const int sliceLen = padB - padA;
                const int evLen = b - a;
                const int fade = std::min (fadeSamples, evLen / 2);

                std::vector<float> filtered (static_cast<size_t> (sliceLen), 0.0f);
                for (int ch = 0; ch < nCh; ++ch)
                {
                    auto& buf = work[static_cast<size_t> (ch)];
                    std::copy (buf.begin() + padA, buf.begin() + padB, filtered.begin());
                    filterZeroPhase (filtered, hpfProto);

                    for (int pos = a; pos < b; ++pos)
                    {
                        float w = 1.0f;
                        if (fade > 0 && (pos - a) < fade)
                        {
                            const double u = static_cast<double> (pos - a) / static_cast<double> (fade);
                            w = static_cast<float> (0.5 * (1.0 - std::cos (kPi * u)));
                        }
                        else if (fade > 0 && (b - 1 - pos) < fade)
                        {
                            const double u = static_cast<double> (b - 1 - pos) / static_cast<double> (fade);
                            w = static_cast<float> (0.5 * (1.0 - std::cos (kPi * u)));
                        }
                        const float dry = buf[static_cast<size_t> (pos)];
                        const float hp  = filtered[static_cast<size_t> (pos - padA)];
                        const float out = dry + (hp - dry) * (w * plosiveRed);
                        buf[static_cast<size_t> (pos)] = std::isfinite (out) ? out : dry;
                    }
                }
                ++report.plosivesRepaired;
            }
        }

        // Write final output (or exact removed delta = dry - processed)
        float peakDelta = 0.0f;
        for (int ch = 0; ch < nCh; ++ch)
        {
            const float* src = inChannels[static_cast<size_t> (ch)];
            float* dst = outChannels[static_cast<size_t> (ch)];
            const auto& processed = work[static_cast<size_t> (ch)];
            for (int i = 0; i < numSamples; ++i)
            {
                const float dry = src[i];
                const float wet = processed[static_cast<size_t> (i)];
                if (req.removedOnly)
                {
                    const float rem = dry - wet;
                    dst[i] = rem;
                    peakDelta = std::max (peakDelta, std::abs (rem));
                }
                else
                {
                    dst[i] = wet;
                    peakDelta = std::max (peakDelta, std::abs (wet - dry));
                }
            }
        }

        report.peakDelta = peakDelta;
        report.ok = true;
        return report;
    }
}
