#include <ms/dsp/VocalPitchEditor.h>

#include <ms/dsp/Interpolation.h>
#include <ms/dsp/PitchDetector.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace ms::dsp
{
    namespace
    {
        constexpr double kMinVocalHz = 65.0;
        constexpr double kMaxVocalHz = 1400.0;
        constexpr float kSilenceRmsDb = -48.0f;
        constexpr float kVoicedConfidence = 0.48f;

        [[nodiscard]] float hzToMidi (double hz, double refA4Hz) noexcept
        {
            if (hz <= 1.0 || refA4Hz <= 1.0)
                return -1.0f;
            return static_cast<float> (69.0 + 12.0 * std::log2 (hz / refA4Hz));
        }

        [[nodiscard]] double midiToHz (double midi, double refA4Hz) noexcept
        {
            return refA4Hz * std::pow (2.0, (midi - 69.0) / 12.0);
        }

        [[nodiscard]] float medianOf (std::vector<float> values)
        {
            if (values.empty())
                return 0.0f;
            const auto mid = values.size() / 2;
            std::nth_element (values.begin(), values.begin() + static_cast<std::ptrdiff_t> (mid), values.end());
            const float hi = values[mid];
            if ((values.size() & 1u) != 0u)
                return hi;
            const float lo = *std::max_element (values.begin(), values.begin() + static_cast<std::ptrdiff_t> (mid));
            return 0.5f * (lo + hi);
        }

        /** Computes local RMS (dBFS), zero-crossing rate, and high-frequency (> ~3 kHz) energy ratio. */
        void measureLocalFeatures (const float* mono, int numSamples, int center, int halfWin, double sampleRate,
                                   float& rmsDbOut, float& zcrOut, float& hfRatioOut) noexcept
        {
            const int s0 = std::max (0, center - halfWin);
            const int s1 = std::min (numSamples, center + halfWin);
            const int n = s1 - s0;
            if (n <= 1)
            {
                rmsDbOut = -120.0f;
                zcrOut = 0.0f;
                hfRatioOut = 0.0f;
                return;
            }

            // 1-pole high-pass around 3 kHz to spot sibilants and breaths cleanly.
            const double rc = 1.0 / (2.0 * std::numbers::pi * 3000.0);
            const double dt = 1.0 / std::max (8000.0, sampleRate);
            const float alpha = static_cast<float> (rc / (rc + dt));

            double sumSq = 0.0;
            double hfSumSq = 0.0;
            int crossings = 0;
            float prev = mono[s0];
            float hp = 0.0f;
            for (int i = s0; i < s1; ++i)
            {
                const float x = mono[i];
                sumSq += static_cast<double> (x) * static_cast<double> (x);
                if (i > s0)
                {
                    if ((x >= 0.0f && prev < 0.0f) || (x < 0.0f && prev >= 0.0f))
                        ++crossings;
                    hp = alpha * (hp + x - prev);
                    hfSumSq += static_cast<double> (hp) * static_cast<double> (hp);
                }
                prev = x;
            }

            const double rms = std::sqrt (sumSq / static_cast<double> (n));
            rmsDbOut = rms > 1.0e-7 ? static_cast<float> (20.0 * std::log10 (rms)) : -120.0f;
            zcrOut = static_cast<float> (crossings) / static_cast<float> (n - 1);
            hfRatioOut = sumSq > 1.0e-12 ? static_cast<float> (hfSumSq / sumSq) : 0.0f;
        }

        /** Smooths voiced pitch with a triangular window of +/- radius frames (~120 ms total) to isolate
            slow pitch drift from 4..8.5 Hz vibrato oscillations. */
        std::vector<float> computeSlowPitchContour (const std::vector<VocalPitchFrame>& frames,
                                                    size_t beginIdx, size_t endIdx, int radiusFrames)
        {
            const size_t count = endIdx > beginIdx ? (endIdx - beginIdx) : 0;
            std::vector<float> slow (count, -1.0f);
            for (size_t i = 0; i < count; ++i)
            {
                const size_t g = beginIdx + i;
                if (! frames[g].voiced || frames[g].midi < 0.0f)
                    continue;
                double num = 0.0;
                double den = 0.0;
                const int lo = std::max (0, static_cast<int> (i) - radiusFrames);
                const int hi = std::min (static_cast<int> (count) - 1, static_cast<int> (i) + radiusFrames);
                for (int j = lo; j <= hi; ++j)
                {
                    const auto& f = frames[beginIdx + static_cast<size_t> (j)];
                    if (! f.voiced || f.midi < 0.0f)
                        continue;
                    // Guard against pulling across sudden large jumps
                    if (std::abs (f.midi - frames[g].midi) > 1.5f)
                        continue;
                    const double w = 1.0 - (static_cast<double> (std::abs (j - static_cast<int> (i)))
                                            / static_cast<double> (radiusFrames + 1));
                    num += w * static_cast<double> (f.midi);
                    den += w;
                }
                slow[i] = den > 0.0 ? static_cast<float> (num / den) : frames[g].midi;
            }
            return slow;
        }

        [[nodiscard]] bool inAnySpan (double t, const std::vector<std::pair<double, double>>& spans) noexcept
        {
            for (const auto& s : spans)
                if (t >= s.first && t <= s.second)
                    return true;
            return false;
        }

        [[nodiscard]] float evaluateCurve (const std::vector<std::pair<double, float>>& anchors, double t) noexcept
        {
            if (anchors.empty())
                return 0.0f;
            if (anchors.size() == 1 || t <= anchors.front().first)
                return anchors.front().second;
            if (t >= anchors.back().first)
                return anchors.back().second;

            auto it = std::lower_bound (anchors.begin(), anchors.end(), t,
                                        [] (const auto& a, double v) { return a.first < v; });
            if (it == anchors.begin())
                return it->second;
            const auto prev = std::prev (it);
            const double span = it->first - prev->first;
            if (span <= 1.0e-9)
                return it->second;
            const float u = static_cast<float> ((t - prev->first) / span);
            // Smoothstep easing between user anchors for natural vocal transitions
            const float s = u * u * (3.0f - 2.0f * u);
            return prev->second + (it->second - prev->second) * s;
        }
    }

    float nearestScaleOffsetCents (float midi, std::uint16_t pitchClassMask) noexcept
    {
        if (midi < 0.0f)
            return 0.0f;
        const std::uint16_t mask = (pitchClassMask & 0x0FFFu) != 0u ? (pitchClassMask & 0x0FFFu) : 0x0FFFu;
        const int base = static_cast<int> (std::floor (midi));
        float bestDist = 1.0e6f;
        float bestTarget = midi;
        for (int m = base - 12; m <= base + 13; ++m)
        {
            if (m < 0 || m > 127)
                continue;
            const int pc = ((m % 12) + 12) % 12;
            if ((mask & static_cast<std::uint16_t> (1u << pc)) == 0u)
                continue;
            const float dist = std::abs (static_cast<float> (m) - midi);
            if (dist < bestDist)
            {
                bestDist = dist;
                bestTarget = static_cast<float> (m);
            }
        }
        return (bestTarget - midi) * 100.0f;
    }

    VocalAnalysisResult analyzeVocalMono (const float* mono, int numSamples, double sampleRate,
                                          double refA4Hz,
                                          double regionStartSec,
                                          double regionEndSec,
                                          const std::atomic<bool>* cancelFlag)
    {
        VocalAnalysisResult out;
        out.sampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
        out.durationSec = (mono != nullptr && numSamples > 0) ? static_cast<double> (numSamples) / out.sampleRate : 0.0;
        out.regionStartSec = std::clamp (regionStartSec, 0.0, out.durationSec);
        out.regionEndSec = (regionEndSec > out.regionStartSec && regionEndSec <= out.durationSec)
                               ? regionEndSec
                               : out.durationSec;

        if (mono == nullptr || numSamples <= 0 || out.regionEndSec <= out.regionStartSec)
            return out;

        const int hopSamples = std::max (64, static_cast<int> (std::lround (out.sampleRate * 0.005)));
        out.hopSec = static_cast<double> (hopSamples) / out.sampleRate;

        PitchDetector detector;
        detector.prepare (out.sampleRate, kMinVocalHz);
        const int winSize = detector.windowSize();
        const int halfWin = winSize / 2;
        const int featureHalfWin = std::max (64, static_cast<int> (std::lround (out.sampleRate * 0.010)));

        const int startSample = std::clamp (static_cast<int> (std::floor (out.regionStartSec * out.sampleRate)), 0, numSamples);
        const int endSample = std::clamp (static_cast<int> (std::ceil (out.regionEndSec * out.sampleRate)), startSample, numSamples);

        std::vector<float> windowBuf (static_cast<size_t> (winSize), 0.0f);
        const int estFrames = std::max (1, (endSample - startSample) / hopSamples + 1);
        out.frames.reserve (static_cast<size_t> (estFrames));

        int frameCounter = 0;
        for (int center = startSample; center < endSample; center += hopSamples)
        {
            if (cancelFlag != nullptr && (frameCounter & 15) == 0 && cancelFlag->load (std::memory_order_relaxed))
            {
                out.cancelled = true;
                return out;
            }
            ++frameCounter;

            // Zero-padded centered window around `center` so detected events align symmetrically in time.
            const int winStart = center - halfWin;
            for (int i = 0; i < winSize; ++i)
            {
                const int idx = winStart + i;
                windowBuf[static_cast<size_t> (i)] = (idx >= 0 && idx < numSamples) ? mono[idx] : 0.0f;
            }

            float rmsDb = -120.0f;
            float zcr = 0.0f;
            float hfRatio = 0.0f;
            measureLocalFeatures (mono, numSamples, center, featureHalfWin, out.sampleRate, rmsDb, zcr, hfRatio);

            double hz = 0.0;
            float conf = 0.0f;
            float detRms = -120.0f;
            const bool found = detector.analyzeRawBounded (windowBuf.data(), winSize, kMinVocalHz, kMaxVocalHz,
                                                           hz, conf, detRms);

            VocalPitchFrame f;
            f.timeSec = static_cast<double> (center) / out.sampleRate;
            f.rmsDb = rmsDb;
            f.confidence = found ? conf : 0.0f;

            const bool likelySibilantOrBreath = (rmsDb > kSilenceRmsDb)
                                                && ((zcr > 0.16f && hfRatio > 0.34f)
                                                    || (hfRatio > 0.55f && conf < 0.65f)
                                                    || (! found && rmsDb > -42.0f && hfRatio > 0.25f));
            f.unvoicedConsonant = likelySibilantOrBreath;
            f.voiced = found && conf >= kVoicedConfidence && rmsDb > kSilenceRmsDb && ! likelySibilantOrBreath;
            if (f.voiced)
                f.midi = hzToMidi (hz, refA4Hz);

            out.frames.push_back (f);
        }

        // Remove isolated 1-frame voiced spikes and bridge 1-frame dropouts inside steady notes.
        const size_t nFrames = out.frames.size();
        for (size_t i = 1; i + 1 < nFrames; ++i)
        {
            if (out.frames[i].voiced && ! out.frames[i - 1].voiced && ! out.frames[i + 1].voiced)
            {
                out.frames[i].voiced = false;
                out.frames[i].midi = -1.0f;
            }
            else if (! out.frames[i].voiced && ! out.frames[i].unvoicedConsonant
                     && out.frames[i - 1].voiced && out.frames[i + 1].voiced
                     && std::abs (out.frames[i - 1].midi - out.frames[i + 1].midi) < 1.2f)
            {
                out.frames[i].voiced = true;
                out.frames[i].midi = 0.5f * (out.frames[i - 1].midi + out.frames[i + 1].midi);
                out.frames[i].confidence = 0.5f * (out.frames[i - 1].confidence + out.frames[i + 1].confidence);
            }
        }

        // Suppress isolated single-frame octave glitches against neighbors.
        for (size_t i = 1; i + 1 < nFrames; ++i)
        {
            if (! out.frames[i].voiced || ! out.frames[i - 1].voiced || ! out.frames[i + 1].voiced)
                continue;
            const float avg = 0.5f * (out.frames[i - 1].midi + out.frames[i + 1].midi);
            if (std::abs (out.frames[i - 1].midi - out.frames[i + 1].midi) < 1.5f
                && std::abs (out.frames[i].midi - avg) > 9.0f)
            {
                out.frames[i].midi = avg;
            }
        }

        // Collect protected unvoiced consonant / breath spans (coalesce gaps <= 15 ms).
        const double padSec = 0.005;
        bool inProt = false;
        double protStart = 0.0;
        double protEnd = 0.0;
        for (size_t i = 0; i < nFrames; ++i)
        {
            if (out.frames[i].unvoicedConsonant)
            {
                if (! inProt)
                {
                    inProt = true;
                    protStart = std::max (out.regionStartSec, out.frames[i].timeSec - padSec);
                }
                protEnd = std::min (out.regionEndSec, out.frames[i].timeSec + out.hopSec + padSec);
            }
            else if (inProt && (out.frames[i].timeSec - protEnd) > 0.015)
            {
                out.protectedSpans.emplace_back (protStart, protEnd);
                inProt = false;
            }
        }
        if (inProt)
            out.protectedSpans.emplace_back (protStart, protEnd);

        // Vibrato-safe note segmentation.
        // Smooth raw pitch over +/- 180 ms (first sinc^2 null at 5.55 Hz) so 4..8.5 Hz vibrato
        // averages completely out of the slow contour instead of leaking into slow drift.
        const int slowRadius = std::max (8, static_cast<int> (std::lround (0.180 / out.hopSec)));
        const auto slowAll = computeSlowPitchContour (out.frames, 0, nFrames, slowRadius);

        struct RawSeg { size_t start = 0; size_t end = 0; };
        std::vector<RawSeg> segments;

        const int maxUnvoicedBridgeFrames = std::max (2, static_cast<int> (std::lround (0.030 / out.hopSec)));
        const int shiftConfirmFrames = std::max (4, static_cast<int> (std::lround (0.040 / out.hopSec)));
        const int minNoteFrames = std::max (5, static_cast<int> (std::lround (0.045 / out.hopSec)));

        bool inNote = false;
        size_t segStart = 0;
        size_t lastVoiced = 0;
        float runningCenter = 0.0f;
        int unvoicedGap = 0;
        int shiftedRun = 0;
        size_t shiftedStart = 0;
        float segPeakRms = -120.0f;
        float segTroughRms = 0.0f;
        bool sawDip = false;

        auto closeSegment = [&] (size_t endInclusive)
        {
            if (! inNote)
                return;
            const size_t endExclusive = std::min (nFrames, endInclusive + 1);
            if (endExclusive > segStart && static_cast<int> (endExclusive - segStart) >= minNoteFrames)
                segments.push_back ({ segStart, endExclusive });
            inNote = false;
            unvoicedGap = 0;
            shiftedRun = 0;
            sawDip = false;
        };

        for (size_t i = 0; i < nFrames; ++i)
        {
            const auto& f = out.frames[i];
            if (! f.voiced)
            {
                if (inNote)
                {
                    ++unvoicedGap;
                    if (f.unvoicedConsonant || unvoicedGap > maxUnvoicedBridgeFrames)
                        closeSegment (lastVoiced);
                }
                continue;
            }

            const float slowMidi = slowAll[i] >= 0.0f ? slowAll[i] : f.midi;
            if (! inNote)
            {
                inNote = true;
                segStart = i;
                lastVoiced = i;
                runningCenter = slowMidi;
                unvoicedGap = 0;
                shiftedRun = 0;
                segPeakRms = f.rmsDb;
                segTroughRms = f.rmsDb;
                sawDip = false;
                continue;
            }

            unvoicedGap = 0;
            const float diffSemis = std::abs (slowMidi - runningCenter);
            if (diffSemis >= 0.85f)
            {
                if (shiftedRun == 0)
                    shiftedStart = i;
                ++shiftedRun;
                if (shiftedRun >= shiftConfirmFrames)
                {
                    // Split cleanly right before the pitch transition began.
                    const size_t splitEnd = shiftedStart > segStart ? (shiftedStart - 1) : lastVoiced;
                    closeSegment (splitEnd);
                    inNote = true;
                    segStart = shiftedStart;
                    lastVoiced = i;
                    runningCenter = slowMidi;
                    segPeakRms = f.rmsDb;
                    segTroughRms = f.rmsDb;
                    sawDip = false;
                    shiftedRun = 0;
                    continue;
                }
            }
            else
            {
                shiftedRun = 0;
                runningCenter = 0.90f * runningCenter + 0.10f * slowMidi;
            }

            // Detect re-articulated same-pitch syllables via clear RMS dip + onset rise.
            segPeakRms = std::max (segPeakRms, f.rmsDb);
            if (f.rmsDb < segPeakRms - 12.0f)
            {
                sawDip = true;
                segTroughRms = std::min (segTroughRms, f.rmsDb);
            }
            else if (sawDip && f.rmsDb > segTroughRms + 8.0f && (i - segStart) >= static_cast<size_t> (minNoteFrames))
            {
                closeSegment (lastVoiced);
                inNote = true;
                segStart = i;
                lastVoiced = i;
                runningCenter = slowMidi;
                segPeakRms = f.rmsDb;
                segTroughRms = f.rmsDb;
                sawDip = false;
                continue;
            }

            lastVoiced = i;
        }
        closeSegment (lastVoiced);

        // Populate analyzed note descriptors with center, drift, and vibrato metrics.
        std::uint64_t nextNoteId = 1;
        out.notes.reserve (segments.size());
        for (const auto& seg : segments)
        {
            if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_relaxed))
            {
                out.cancelled = true;
                return out;
            }

            std::vector<float> midis;
            double confSum = 0.0;
            int voicedCount = 0;
            midis.reserve (seg.end - seg.start);
            for (size_t i = seg.start; i < seg.end; ++i)
            {
                if (out.frames[i].voiced)
                {
                    midis.push_back (out.frames[i].midi);
                    confSum += static_cast<double> (out.frames[i].confidence);
                    ++voicedCount;
                }
            }
            if (voicedCount < minNoteFrames)
                continue;

            const float med = medianOf (midis);
            const auto localSlow = computeSlowPitchContour (out.frames, seg.start, seg.end, slowRadius);

            // Start & end slow drift (median of first/last thirds of slow contour vs note median)
            std::vector<float> firstThird, lastThird;
            const size_t len = seg.end - seg.start;
            const size_t third = std::max<size_t> (1, len / 3);
            for (size_t i = 0; i < len; ++i)
            {
                if (localSlow[i] < 0.0f)
                    continue;
                if (i < third)
                    firstThird.push_back ((localSlow[i] - med) * 100.0f);
                if (i + third >= len)
                    lastThird.push_back ((localSlow[i] - med) * 100.0f);
            }

            // Vibrato estimation from residual (rawMidi - localSlow) across voiced frames.
            std::vector<float> resCents;
            resCents.reserve (len);
            for (size_t i = 0; i < len; ++i)
            {
                const auto& f = out.frames[seg.start + i];
                if (f.voiced && localSlow[i] >= 0.0f)
                    resCents.push_back ((f.midi - localSlow[i]) * 100.0f);
            }

            float vibDepth = 0.0f;
            float vibRate = 0.0f;
            if (resCents.size() >= 20)
            {
                // Light 3-point smoothing (15 ms) removes frame jitter while preserving 4..8.5 Hz vibrato.
                std::vector<float> sm (resCents.size(), 0.0f);
                for (size_t i = 0; i < resCents.size(); ++i)
                {
                    const float a = resCents[i > 0 ? i - 1 : 0];
                    const float b = resCents[i];
                    const float c = resCents[i + 1 < resCents.size() ? i + 1 : resCents.size() - 1];
                    sm[i] = 0.25f * a + 0.50f * b + 0.25f * c;
                }
                double sumSq = 0.0;
                int zeroCrossings = 0;
                int signState = 0;
                for (size_t i = 0; i < sm.size(); ++i)
                {
                    sumSq += static_cast<double> (sm[i]) * static_cast<double> (sm[i]);
                    if (sm[i] > 2.5f)
                    {
                        if (signState < 0) ++zeroCrossings;
                        signState = 1;
                    }
                    else if (sm[i] < -2.5f)
                    {
                        if (signState > 0) ++zeroCrossings;
                        signState = -1;
                    }
                }
                const float rmsCents = static_cast<float> (std::sqrt (sumSq / static_cast<double> (sm.size())));
                const double spanSec = static_cast<double> (sm.size()) * out.hopSec;
                const float estHz = spanSec > 0.05 ? static_cast<float> (0.5 * static_cast<double> (zeroCrossings) / spanSec) : 0.0f;
                if (estHz >= 3.0f && estHz <= 10.5f && rmsCents >= 5.0f)
                {
                    vibDepth = rmsCents * 1.41421356f;
                    vibRate = estHz;
                }
            }

            VocalAnalyzedNote note;
            note.id = nextNoteId++;
            note.startSec = out.frames[seg.start].timeSec;
            note.endSec = std::min (out.regionEndSec, out.frames[seg.end - 1].timeSec + out.hopSec);
            note.medianMidi = med;
            note.startDriftCents = firstThird.empty() ? 0.0f : medianOf (firstThird);
            note.endDriftCents = lastThird.empty() ? 0.0f : medianOf (lastThird);
            note.vibratoDepthCents = vibDepth;
            note.vibratoRateHz = vibRate;
            note.meanConfidence = static_cast<float> (confSum / static_cast<double> (voicedCount));
            out.notes.push_back (note);
        }

        return out;
    }

    bool renderVocalPitchEdits (const float* srcL, const float* srcR, int numSamples, double sampleRate,
                                const VocalAnalysisResult& analysis,
                                const std::vector<VocalNoteEdit>& edits,
                                const std::vector<std::pair<double, double>>& extraProtectedSpans,
                                float* dstL, float* dstR,
                                const std::atomic<bool>* cancelFlag)
    {
        if (srcL == nullptr || dstL == nullptr || numSamples <= 0)
            return false;

        const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;

        // Start with a bit-identical copy of the immutable raw source audio.
        std::copy (srcL, srcL + numSamples, dstL);
        if (srcR != nullptr && dstR != nullptr)
            std::copy (srcR, srcR + numSamples, dstR);

        if (analysis.frames.empty() || edits.empty())
            return true;

        // Combine analyzer-detected and user-marked protected spans.
        std::vector<std::pair<double, double>> protectedSpans = analysis.protectedSpans;
        protectedSpans.insert (protectedSpans.end(), extraProtectedSpans.begin(), extraProtectedSpans.end());

        const size_t nFrames = analysis.frames.size();
        const double hopSec = analysis.hopSec > 0.0 ? analysis.hopSec : 0.005;
        const int slowRadius = std::max (8, static_cast<int> (std::lround (0.180 / hopSec)));
        const auto slowAll = computeSlowPitchContour (analysis.frames, 0, nFrames, slowRadius);

        std::vector<float> shiftCents (nFrames, 0.0f);
        std::vector<float> framePeriodSamples (nFrames, static_cast<float> (sr / 220.0));

        for (size_t i = 0; i < nFrames; ++i)
        {
            if (analysis.frames[i].voiced && analysis.frames[i].midi > 0.0f)
            {
                const double hz = std::clamp (midiToHz (analysis.frames[i].midi, 440.0), kMinVocalHz, kMaxVocalHz);
                framePeriodSamples[i] = static_cast<float> (sr / hz);
            }
        }

        // Compute desired per-frame shift from non-locked edits.
        for (const auto& edit : edits)
        {
            if (edit.locked || edit.endSec <= edit.startSec)
                continue;

            const bool hasCurve = ! edit.curveAnchors.empty();
            const bool hasParam = std::abs (edit.centerOffsetCents) >= 0.05f
                                  || std::abs (edit.driftCorrection) >= 0.001f
                                  || std::abs (edit.vibratoScale - 1.0f) >= 0.001f;
            if (! hasCurve && ! hasParam)
                continue;

            const float driftKeep = 1.0f - std::clamp (edit.driftCorrection, 0.0f, 1.0f);
            const float vibScale = std::clamp (edit.vibratoScale, 0.0f, 2.0f);
            const float targetCenter = edit.origMedianMidi + edit.centerOffsetCents / 100.0f;

            // Find frame index range inside this note edit.
            size_t fStart = nFrames;
            size_t fEnd = 0;
            for (size_t i = 0; i < nFrames; ++i)
            {
                const double t = analysis.frames[i].timeSec;
                if (t >= edit.startSec - 0.5 * hopSec && t <= edit.endSec + 0.5 * hopSec)
                {
                    fStart = std::min (fStart, i);
                    fEnd = i + 1;
                }
            }
            if (fStart >= fEnd)
                continue;

            // Local slow contour strictly inside the note so neighboring notes never bias drift/vibrato.
            const auto localSlow = computeSlowPitchContour (analysis.frames, fStart, fEnd, slowRadius);

            for (size_t i = fStart; i < fEnd; ++i)
            {
                const auto& f = analysis.frames[i];
                if (! f.voiced || f.midi < 0.0f || f.unvoicedConsonant)
                    continue;
                if (inAnySpan (f.timeSec, protectedSpans))
                    continue;

                float desiredMidi = f.midi;
                if (hasCurve)
                {
                    // Curve anchors replace parametric center/drift/vibrato (zero double-addition)
                    // with a 20 ms raised-cosine blend at the note edges.
                    const float curveMidi = evaluateCurve (edit.curveAnchors, f.timeSec);
                    const double edgeDist = std::min (f.timeSec - edit.startSec, edit.endSec - f.timeSec);
                    const float edgeBlend = edgeDist >= 0.020
                                                ? 1.0f
                                                : static_cast<float> (0.5 - 0.5 * std::cos (std::numbers::pi * std::clamp (edgeDist / 0.020, 0.0, 1.0)));
                    desiredMidi = f.midi + (curveMidi - f.midi) * edgeBlend;
                }
                else
                {
                    const float slow = localSlow[i - fStart] >= 0.0f
                                           ? localSlow[i - fStart]
                                           : (slowAll[i] >= 0.0f ? slowAll[i] : f.midi);
                    const float slowDrift = slow - edit.origMedianMidi;
                    const float vibrato = f.midi - slow;
                    desiredMidi = targetCenter + slowDrift * driftKeep + vibrato * vibScale;
                }

                const float cents = std::clamp ((desiredMidi - f.midi) * 100.0f, -1200.0f, 1200.0f);
                shiftCents[i] = std::abs (cents) >= 0.05f ? cents : 0.0f;
            }
        }

        // Collect contiguous active sample spans where |shiftCents| > 0.
        struct ActiveSpan { int startSample = 0; int endSample = 0; };
        std::vector<ActiveSpan> spans;
        const int hopSamples = std::max (1, static_cast<int> (std::lround (hopSec * sr)));
        const int xfadeSamples = std::max (32, static_cast<int> (std::lround (0.010 * sr))); // 10 ms boundary crossfade

        bool inSpan = false;
        int spanS0 = 0;
        int spanS1 = 0;
        for (size_t i = 0; i < nFrames; ++i)
        {
            if (std::abs (shiftCents[i]) >= 0.05f)
            {
                const int s0 = std::clamp (static_cast<int> (std::floor (analysis.frames[i].timeSec * sr)), 0, numSamples);
                const int s1 = std::clamp (s0 + hopSamples, s0, numSamples);
                if (! inSpan)
                {
                    inSpan = true;
                    spanS0 = s0;
                    spanS1 = s1;
                }
                else if (s0 <= spanS1 + hopSamples)
                {
                    spanS1 = std::max (spanS1, s1);
                }
                else
                {
                    spans.push_back ({ spanS0, spanS1 });
                    spanS0 = s0;
                    spanS1 = s1;
                }
            }
        }
        if (inSpan)
            spans.push_back ({ spanS0, spanS1 });

        if (spans.empty())
            return true;

        const double originSec = analysis.frames.front().timeSec;
        auto sampleShiftAt = [&] (int sampleIdx, float& periodOut) noexcept -> float
        {
            const double t = static_cast<double> (sampleIdx) / sr;
            const double fPos = (t - originSec) / hopSec;
            if (fPos <= 0.0)
            {
                periodOut = framePeriodSamples.front();
                return shiftCents.front();
            }
            const size_t i0 = static_cast<size_t> (std::floor (fPos));
            if (i0 + 1 >= nFrames)
            {
                periodOut = framePeriodSamples.back();
                return shiftCents.back();
            }
            const float frac = static_cast<float> (fPos - static_cast<double> (i0));
            periodOut = framePeriodSamples[i0] + (framePeriodSamples[i0 + 1] - framePeriodSamples[i0]) * frac;
            return shiftCents[i0] + (shiftCents[i0 + 1] - shiftCents[i0]) * frac;
        };

        auto readSourceCubic = [numSamples] (const float* buf, double pos) noexcept -> float
        {
            if (pos <= 0.0) return buf[0];
            if (pos >= static_cast<double> (numSamples - 1)) return buf[numSamples - 1];
            return readAt (buf, numSamples, pos, false, Resampling::cubic, 1.0);
        };

        // Process each active span using zero-latency symmetric pitch-synchronous dual-grain PSOLA.
        // Grain window W = 2 * K * T0 ensures grain A and grain B (separated by 0.5*W = K*T0) stay
        // phase-locked on the fundamental and every harmonic, with zero time offset.
        const bool stereo = (srcR != nullptr && dstR != nullptr);
        for (const auto& sp : spans)
        {
            if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_relaxed))
                return false;

            const int p0 = std::max (0, sp.startSample - xfadeSamples);
            const int p1 = std::min (numSamples, sp.endSample + xfadeSamples);
            double phaseA = 0.0;
            double smoothedPeriod = sr / 220.0;
            bool periodInit = false;

            for (int n = p0; n < p1; ++n)
            {
                if (cancelFlag != nullptr && ((n - p0) & 4095) == 0 && cancelFlag->load (std::memory_order_relaxed))
                    return false;

                float instPeriod = static_cast<float> (sr / 220.0);
                const float cents = sampleShiftAt (n, instPeriod);
                const double clampedPeriod = std::clamp (static_cast<double> (instPeriod),
                                                         sr / kMaxVocalHz, sr / kMinVocalHz);
                if (! periodInit)
                {
                    smoothedPeriod = clampedPeriod;
                    periodInit = true;
                }
                else
                {
                    smoothedPeriod += 0.002 * (clampedPeriod - smoothedPeriod);
                }

                // Choose K periods per half-grain (~12 ms half-grain -> ~24 ms full grain, exact harmonic lock).
                const int kPeriods = std::max (2, static_cast<int> (std::lround ((0.012 * sr) / smoothedPeriod)));
                const double grainW = std::clamp (2.0 * static_cast<double> (kPeriods) * smoothedPeriod,
                                                  0.012 * sr, 0.044 * sr);

                const double ratio = std::pow (2.0, static_cast<double> (cents) / 1200.0);
                phaseA += (ratio - 1.0) / grainW;
                phaseA -= std::floor (phaseA);
                double phaseB = phaseA + 0.5;
                if (phaseB >= 1.0)
                    phaseB -= 1.0;

                const double sA = std::sin (std::numbers::pi * phaseA);
                const double wA = sA * sA;
                const double wB = 1.0 - wA; // cos^2(pi * phaseA) == sin^2(pi * phaseB)

                const double posA = static_cast<double> (n) + (phaseA - 0.5) * grainW;
                const double posB = static_cast<double> (n) + (phaseB - 0.5) * grainW;

                const float wetL = static_cast<float> (wA * readSourceCubic (srcL, posA)
                                                       + wB * readSourceCubic (srcL, posB));
                const float wetR = stereo ? static_cast<float> (wA * readSourceCubic (srcR, posA)
                                                                + wB * readSourceCubic (srcR, posB))
                                          : 0.0f;

                // Equal-power / raised-cosine 10 ms crossfade at span boundaries.
                float mix = 1.0f;
                if (n < sp.startSample)
                {
                    const float u = static_cast<float> (n - p0) / static_cast<float> (std::max (1, sp.startSample - p0));
                    mix = static_cast<float> (0.5 - 0.5 * std::cos (std::numbers::pi * std::clamp (u, 0.0f, 1.0f)));
                }
                else if (n >= sp.endSample)
                {
                    const float u = static_cast<float> (p1 - n) / static_cast<float> (std::max (1, p1 - sp.endSample));
                    mix = static_cast<float> (0.5 - 0.5 * std::cos (std::numbers::pi * std::clamp (u, 0.0f, 1.0f)));
                }

                dstL[n] = srcL[n] + (wetL - srcL[n]) * mix;
                if (stereo)
                    dstR[n] = srcR[n] + (wetR - srcR[n]) * mix;
            }
        }

        return true;
    }
}
