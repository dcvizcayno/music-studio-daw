#include <ms/dsp/VocalAlign.h>
#include <ms/dsp/PitchDetector.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <numeric>
#include <vector>

namespace ms::dsp
{
    namespace
    {
        constexpr double kFrameHopSec = 0.005;   // 5 ms feature hop (200 Hz)
        constexpr double kWindowSec = 0.020;     // 20 ms analysis window
        constexpr double kMinVocalHz = 70.0;
        constexpr double kMaxVocalHz = 700.0;

        struct FeatureFrame
        {
            double timeSec = 0.0;
            float rms = 0.0f;
            float rmsDb = -96.0f;
            float bodyRms = 0.0f;     // low/mid vocal body energy
            float hfRms = 0.0f;       // >2.5 kHz consonant/sibilance energy
            float onsetFlux = 0.0f;   // positive envelope + consonant jump
            float zcr = 0.0f;         // zero-crossing rate (0..1)
            bool voiced = false;
        };

        struct SpeechSegment
        {
            int startFrame = 0;
            int endFrame = 0;   // exclusive
            float peakDb = -96.0f;
            float meanZcr = 0.0f;
            float voicedFraction = 0.0f;
            bool isBreath = false;
        };

        std::vector<FeatureFrame> extractFeatures (const std::vector<float>& mono, double sampleRate)
        {
            std::vector<FeatureFrame> frames;
            if (mono.empty() || sampleRate < 8000.0)
                return frames;

            const int n = static_cast<int> (mono.size());
            const int hop = std::max (1, static_cast<int> (std::llround (kFrameHopSec * sampleRate)));
            const int win = std::max (hop, static_cast<int> (std::llround (kWindowSec * sampleRate)));

            // Simple 1-pole LP (~1.8 kHz) to separate vocal body from consonant/sibilance (>2.5 kHz) energy.
            const float lpAlpha = static_cast<float> (1.0 - std::exp (-2.0 * std::numbers::pi * 1800.0 / sampleRate));
            std::vector<float> body (mono.size(), 0.0f);
            std::vector<float> hf (mono.size(), 0.0f);
            float lpState = 0.0f;
            for (int i = 0; i < n; ++i)
            {
                const float x = mono[static_cast<size_t> (i)];
                lpState += lpAlpha * (x - lpState);
                body[static_cast<size_t> (i)] = lpState;
                hf[static_cast<size_t> (i)] = x - lpState;
            }

            const int numFrames = std::max (1, (n + hop - 1) / hop);
            frames.reserve (static_cast<size_t> (numFrames));

            float prevBody = 0.0f;
            float prevHf = 0.0f;
            const int minLag = std::max (2, static_cast<int> (sampleRate / kMaxVocalHz));
            const int maxLag = std::min (win / 2, static_cast<int> (sampleRate / kMinVocalHz));

            for (int f = 0; f < numFrames; ++f)
            {
                const int s0 = f * hop;
                const int s1 = std::min (n, s0 + win);
                const int len = std::max (1, s1 - s0);

                double sqTotal = 0.0, sqBody = 0.0, sqHf = 0.0;
                int crossings = 0;
                for (int i = s0; i < s1; ++i)
                {
                    const float x = mono[static_cast<size_t> (i)];
                    const float b = body[static_cast<size_t> (i)];
                    const float h = hf[static_cast<size_t> (i)];
                    sqTotal += static_cast<double> (x) * static_cast<double> (x);
                    sqBody += static_cast<double> (b) * static_cast<double> (b);
                    sqHf += static_cast<double> (h) * static_cast<double> (h);
                    if (i > s0 && ((x >= 0.0f) != (mono[static_cast<size_t> (i - 1)] >= 0.0f)))
                        ++crossings;
                }

                FeatureFrame ff;
                ff.timeSec = static_cast<double> (s0) / sampleRate;
                ff.rms = static_cast<float> (std::sqrt (sqTotal / static_cast<double> (len)));
                ff.rmsDb = static_cast<float> (20.0 * std::log10 (std::max (1.0e-5, static_cast<double> (ff.rms))));
                ff.bodyRms = static_cast<float> (std::sqrt (sqBody / static_cast<double> (len)));
                ff.hfRms = static_cast<float> (std::sqrt (sqHf / static_cast<double> (len)));
                ff.zcr = static_cast<float> (crossings) / static_cast<float> (std::max (1, len - 1));

                // Combined positive flux across body + boosted consonant band.
                const float dBody = std::max (0.0f, ff.bodyRms - prevBody);
                const float dHf = std::max (0.0f, ff.hfRms - prevHf);
                ff.onsetFlux = dBody + 2.2f * dHf;
                prevBody = ff.bodyRms;
                prevHf = ff.hfRms;

                // Quick normalized autocorrelation periodicity check for voiced vs unvoiced/breath.
                if (ff.rmsDb > -42.0f && maxLag > minLag + 4 && len > maxLag + 8)
                {
                    double bestCorr = 0.0;
                    const int step = std::max (1, (maxLag - minLag) / 48);
                    for (int lag = minLag; lag <= maxLag; lag += step)
                    {
                        double num = 0.0, e1 = 0.0, e2 = 0.0;
                        const int cmpLen = len - lag;
                        for (int k = 0; k < cmpLen; k += 2)
                        {
                            const double a = body[static_cast<size_t> (s0 + k)];
                            const double b = body[static_cast<size_t> (s0 + k + lag)];
                            num += a * b;
                            e1 += a * a;
                            e2 += b * b;
                        }
                        const double d = std::sqrt (e1 * e2);
                        if (d > 1.0e-10)
                            bestCorr = std::max (bestCorr, num / d);
                    }
                    ff.voiced = (bestCorr >= 0.52);
                }

                frames.push_back (ff);
            }
            return frames;
        }

        std::vector<SpeechSegment> detectSegments (const std::vector<FeatureFrame>& frames, bool allowSoftBreaths)
        {
            std::vector<SpeechSegment> segs;
            if (frames.empty())
                return segs;

            float peakDb = -96.0f;
            for (const auto& f : frames)
                peakDb = std::max (peakDb, f.rmsDb);
            if (peakDb < -48.0f)
                return segs;

            const float activeThreshDb = allowSoftBreaths ? std::max (-46.0f, peakDb - 36.0f)
                                                          : std::max (-38.0f, peakDb - 28.0f);
            const int minGapFrames = 7;   // 35 ms silence splits distinct words/phrases
            const int minLenFrames = 6;   // 30 ms minimum event

            bool inSeg = false;
            int s0 = 0;
            int quietCount = 0;

            auto commit = [&] (int a, int b)
            {
                if (b - a < minLenFrames)
                    return;
                SpeechSegment seg;
                seg.startFrame = a;
                seg.endFrame = b;
                int voicedCount = 0;
                double zcrSum = 0.0;
                for (int i = a; i < b; ++i)
                {
                    seg.peakDb = std::max (seg.peakDb, frames[static_cast<size_t> (i)].rmsDb);
                    zcrSum += frames[static_cast<size_t> (i)].zcr;
                    if (frames[static_cast<size_t> (i)].voiced)
                        ++voicedCount;
                }
                const int cnt = std::max (1, b - a);
                seg.meanZcr = static_cast<float> (zcrSum / static_cast<double> (cnt));
                seg.voicedFraction = static_cast<float> (voicedCount) / static_cast<float> (cnt);
                // Breath signature: unvoiced, soft relative to vocal peak, moderate-to-high broadband air ZCR,
                // duration typically 50 ms .. 450 ms.
                const double durSec = static_cast<double> (cnt) * kFrameHopSec;
                seg.isBreath = (seg.voicedFraction < 0.18f)
                               && (seg.peakDb < peakDb - 10.0f)
                               && (seg.peakDb > -46.0f)
                               && (seg.meanZcr >= 0.07f)
                               && (durSec >= 0.045 && durSec <= 0.55);
                segs.push_back (seg);
            };

            for (int i = 0; i < static_cast<int> (frames.size()); ++i)
            {
                const bool active = frames[static_cast<size_t> (i)].rmsDb >= activeThreshDb;
                if (active)
                {
                    if (! inSeg)
                    {
                        inSeg = true;
                        s0 = i;
                    }
                    quietCount = 0;
                }
                else if (inSeg)
                {
                    ++quietCount;
                    if (quietCount >= minGapFrames)
                    {
                        commit (s0, i - quietCount + 1);
                        inSeg = false;
                        quietCount = 0;
                    }
                }
            }
            if (inSeg)
                commit (s0, static_cast<int> (frames.size()) - quietCount);
            return segs;
        }

        double featureCorrelation (const std::vector<FeatureFrame>& a,
                                   const std::vector<FeatureFrame>& b,
                                   int aStart, int aEnd, int lagFrames) noexcept
        {
            const int nA = static_cast<int> (a.size());
            const int nB = static_cast<int> (b.size());
            const int pad = 4;   // 20 ms context around word boundaries catches onset & consonant attack
            const int f0 = std::max (0, aStart - pad);
            const int f1 = std::min (nA, aEnd + pad);

            double sumAB = 0.0, sumA2 = 0.0, sumB2 = 0.0;
            int validCount = 0;
            for (int i = f0; i < f1; ++i)
            {
                const int j = i + lagFrames;
                if (j < 0 || j >= nB)
                    continue;
                ++validCount;
                const auto& fa = a[static_cast<size_t> (i)];
                const auto& fb = b[static_cast<size_t> (j)];
                // 3-channel feature vector per frame: body envelope, consonant HF energy, onset flux
                const double va[3] { fa.bodyRms, 2.0 * fa.hfRms, 2.5 * fa.onsetFlux };
                const double vb[3] { fb.bodyRms, 2.0 * fb.hfRms, 2.5 * fb.onsetFlux };
                for (int c = 0; c < 3; ++c)
                {
                    sumAB += va[c] * vb[c];
                    sumA2 += va[c] * va[c];
                    sumB2 += vb[c] * vb[c];
                }
            }
            if (validCount < 6)
                return 0.0;
            const double denom = std::sqrt (sumA2 * sumB2);
            if (denom <= 1.0e-12)
                return 0.0;
            return std::clamp (sumAB / denom, 0.0, 1.0);
        }

        float segmentPeakDb (const std::vector<FeatureFrame>& frames, int startF, int endF) noexcept
        {
            float p = -96.0f;
            const int n = static_cast<int> (frames.size());
            for (int i = std::max (0, startF); i < std::min (n, endF); ++i)
                p = std::max (p, frames[static_cast<size_t> (i)].rmsDb);
            return p;
        }

        double readCubic (const float* src, int numSamples, double pos) noexcept
        {
            if (src == nullptr || numSamples <= 0)
                return 0.0;
            if (pos <= 0.0)
                return static_cast<double> (src[0]);
            if (pos >= static_cast<double> (numSamples - 1))
                return static_cast<double> (src[numSamples - 1]);
            const int i1 = static_cast<int> (std::floor (pos));
            const double t = pos - static_cast<double> (i1);
            const int i0 = std::max (0, i1 - 1);
            const int i2 = std::min (numSamples - 1, i1 + 1);
            const int i3 = std::min (numSamples - 1, i1 + 2);
            const double y0 = src[i0];
            const double y1 = src[i1];
            const double y2 = src[i2];
            const double y3 = src[i3];
            const double a0 = -0.5 * y0 + 1.5 * y1 - 1.5 * y2 + 0.5 * y3;
            const double a1 = y0 - 2.5 * y1 + 2.0 * y2 - 0.5 * y3;
            const double a2 = -0.5 * y0 + 0.5 * y2;
            const double a3 = y1;
            return ((a0 * t + a1) * t + a2) * t + a3;
        }
    }

    const char* vocalAlignStatusText (VocalAlignAnchorStatus s) noexcept
    {
        switch (s)
        {
            case VocalAlignAnchorStatus::matched:     return "Matched";
            case VocalAlignAnchorStatus::missingWord: return "Missing word (unforced)";
            case VocalAlignAnchorStatus::uncertain:   return "Uncertain (unforced)";
            case VocalAlignAnchorStatus::manual:      return "Manual anchor";
        }
        return "Uncertain";
    }

    VocalAlignAnalysis analyzeVocalAlign (const std::vector<float>& leadMono,
                                          const std::vector<float>& doubleMono,
                                          double sampleRate,
                                          const VocalAlignOptions& options)
    {
        VocalAlignAnalysis out;
        out.sampleRate = sampleRate;
        const size_t n = std::min (leadMono.size(), doubleMono.size());
        if (n < 512 || sampleRate < 8000.0)
        {
            out.summary = "Selection is too short or empty to analyze.";
            return out;
        }
        out.durationSec = static_cast<double> (n) / sampleRate;

        const std::vector<float> leadSlice (leadMono.begin(), leadMono.begin() + static_cast<std::ptrdiff_t> (n));
        const std::vector<float> dblSlice (doubleMono.begin(), doubleMono.begin() + static_cast<std::ptrdiff_t> (n));

        const auto leadFrames = extractFeatures (leadSlice, sampleRate);
        const auto dblFrames = extractFeatures (dblSlice, sampleRate);

        const auto leadSegs = detectSegments (leadFrames, false);
        const auto dblSegsAll = detectSegments (dblFrames, true);

        // Identify protected breath spans in the Double recording.
        if (options.protectBreaths)
        {
            for (const auto& s : dblSegsAll)
            {
                if (! s.isBreath)
                    continue;
                ProtectedBreathSpan br;
                br.startSec = static_cast<double> (s.startFrame) * kFrameHopSec;
                br.endSec = static_cast<double> (s.endFrame) * kFrameHopSec;
                out.protectedBreaths.push_back (br);
            }
        }

        const int maxLagFrames = std::max (2, static_cast<int> (std::llround (std::clamp (options.maxShiftMs, 10.0, 400.0) * 0.001 / kFrameHopSec)));
        std::vector<double> absErrorsMs;
        double lastMatchedDoubleSec = -1.0;

        int wordIdx = 0;
        for (const auto& seg : leadSegs)
        {
            if (seg.isBreath)
                continue;
            ++wordIdx;

            const double leadStartSec = static_cast<double> (seg.startFrame) * kFrameHopSec;
            const double leadEndSec = static_cast<double> (seg.endFrame) * kFrameHopSec;

            // Search bounded neighborhood in Double for the best matching onset/word feature contour.
            int bestLag = 0;
            double bestCorr = 0.0;
            double secondBestCorr = 0.0;
            std::vector<double> corrCurve (static_cast<size_t> (2 * maxLagFrames + 1), 0.0);

            for (int lag = -maxLagFrames; lag <= maxLagFrames; ++lag)
            {
                // Enforce monotonic ordering relative to already-matched earlier phrases.
                const double candDoubleStart = leadStartSec + static_cast<double> (lag) * kFrameHopSec;
                if (lastMatchedDoubleSec >= 0.0 && candDoubleStart <= lastMatchedDoubleSec + 0.015)
                    continue;

                const double r = featureCorrelation (leadFrames, dblFrames, seg.startFrame, seg.endFrame, lag);
                corrCurve[static_cast<size_t> (lag + maxLagFrames)] = r;
                if (r > bestCorr + 1.0e-9
                    || (std::abs (r - bestCorr) <= 1.0e-9 && std::abs (lag) < std::abs (bestLag)))
                {
                    bestCorr = r;
                    bestLag = lag;
                }
            }
            for (int lag = -maxLagFrames; lag <= maxLagFrames; ++lag)
            {
                if (std::abs (lag - bestLag) <= 4)
                    continue;
                secondBestCorr = std::max (secondBestCorr, corrCurve[static_cast<size_t> (lag + maxLagFrames)]);
            }

            // Check whether Double actually contains an audible word at the candidate region.
            const float dblPeak = segmentPeakDb (dblFrames, seg.startFrame + bestLag, seg.endFrame + bestLag);
            const bool doubleSilentHere = (dblPeak < -42.0f) || (dblPeak < seg.peakDb - 18.0f);

            VocalAlignAnchor anchor;
            anchor.leadTimeSec = leadStartSec;
            anchor.label = "Phrase " + std::to_string (wordIdx);

            if (doubleSilentHere)
            {
                anchor.doubleTimeSec = leadStartSec;
                anchor.timingErrorMs = 0.0;
                anchor.confidence = 0.0;
                anchor.status = VocalAlignAnchorStatus::missingWord;
                ++out.missingWordCount;
                out.anchors.push_back (std::move (anchor));
                continue;
            }

            // Require clear feature match to avoid forcing unrelated/uncertain syllables.
            if (bestCorr < 0.58)
            {
                anchor.doubleTimeSec = leadStartSec;
                anchor.timingErrorMs = 0.0;
                anchor.confidence = std::clamp (bestCorr, 0.0, 0.57);
                anchor.status = VocalAlignAnchorStatus::uncertain;
                ++out.uncertainCount;
                out.anchors.push_back (std::move (anchor));
                continue;
            }

            // Parabolic sub-frame lag refinement for ~1-2 ms timing precision!
            double refinedLag = static_cast<double> (bestLag);
            const int idx = bestLag + maxLagFrames;
            if (idx > 0 && idx + 1 < static_cast<int> (corrCurve.size()))
            {
                const double yL = corrCurve[static_cast<size_t> (idx - 1)];
                const double yC = corrCurve[static_cast<size_t> (idx)];
                const double yR = corrCurve[static_cast<size_t> (idx + 1)];
                const double denom = (yL - 2.0 * yC + yR);
                if (std::abs (denom) > 1.0e-9)
                {
                    const double frac = std::clamp (0.5 * (yL - yR) / denom, -0.5, 0.5);
                    refinedLag += frac;
                }
            }

            const double deltaSec = refinedLag * kFrameHopSec;
            const double matchedStartDbl = std::clamp (leadStartSec + deltaSec, 0.0, out.durationSec);
            anchor.doubleTimeSec = matchedStartDbl;
            anchor.timingErrorMs = (matchedStartDbl - leadStartSec) * 1000.0;
            anchor.confidence = std::clamp (bestCorr, 0.0, 1.0);
            anchor.status = VocalAlignAnchorStatus::matched;
            ++out.matchedCount;
            absErrorsMs.push_back (std::abs (anchor.timingErrorMs));
            lastMatchedDoubleSec = matchedStartDbl;
            out.anchors.push_back (anchor);

            // Emit a closing anchor at the phrase end as well (keeping word internal duration natural!)
            if (leadEndSec - leadStartSec >= 0.06)
            {
                VocalAlignAnchor endAnchor;
                endAnchor.leadTimeSec = leadEndSec;
                endAnchor.doubleTimeSec = std::clamp (leadEndSec + deltaSec, matchedStartDbl + 0.02, out.durationSec);
                endAnchor.timingErrorMs = (endAnchor.doubleTimeSec - leadEndSec) * 1000.0;
                endAnchor.confidence = anchor.confidence;
                endAnchor.status = VocalAlignAnchorStatus::matched;
                endAnchor.label = "Phrase " + std::to_string (wordIdx) + " end";
                lastMatchedDoubleSec = endAnchor.doubleTimeSec;
                out.anchors.push_back (std::move (endAnchor));
            }
        }

        if (! absErrorsMs.empty())
        {
            std::sort (absErrorsMs.begin(), absErrorsMs.end());
            out.medianAbsErrorMs = absErrorsMs[absErrorsMs.size() / 2];
        }

        out.summary = "Matched " + std::to_string (out.matchedCount) + " phrase(s)";
        if (out.missingWordCount > 0)
            out.summary += ", " + std::to_string (out.missingWordCount) + " missing word(s) left unforced";
        if (out.uncertainCount > 0)
            out.summary += ", " + std::to_string (out.uncertainCount) + " uncertain left unforced";
        if (! out.protectedBreaths.empty())
            out.summary += ", " + std::to_string (out.protectedBreaths.size()) + " breath(s) protected";
        out.summary += ".";
        return out;
    }

    std::vector<VocalTimeMapPoint> buildMonotonicTimeMap (
        double durationSec,
        const std::vector<VocalAlignAnchor>& anchors,
        const std::vector<ProtectedBreathSpan>& protectedBreaths,
        const VocalAlignOptions& options)
    {
        std::vector<VocalTimeMapPoint> pts;
        if (durationSec <= 1.0e-4)
            return pts;

        const double strength = std::clamp (options.strength, 0.0, 1.0);
        if (strength <= 1.0e-6)
        {
            pts.push_back ({ 0.0, 0.0 });
            pts.push_back ({ durationSec, durationSec });
            return pts;
        }

        const double minRate = std::clamp (options.minStretchRate, 0.4, 0.95);
        const double maxRate = std::clamp (options.maxStretchRate, 1.05, 2.5);
        const double maxShiftSec = std::clamp (options.maxShiftMs, 10.0, 400.0) * 0.001;

        // Collect only confident matched anchors and explicit manual anchors (never force missing/uncertain).
        std::vector<VocalTimeMapPoint> raw;
        raw.push_back ({ 0.0, 0.0 });
        for (const auto& a : anchors)
        {
            if (a.status != VocalAlignAnchorStatus::matched && a.status != VocalAlignAnchorStatus::manual)
                continue;
            const double clampedShift = std::clamp (a.doubleTimeSec - a.leadTimeSec, -maxShiftSec, maxShiftSec);
            const double outT = std::clamp (a.doubleTimeSec - clampedShift * strength, 0.0, durationSec);
            const double srcT = std::clamp (a.doubleTimeSec, 0.0, durationSec);
            raw.push_back ({ outT, srcT });
        }
        raw.push_back ({ durationSec, durationSec });

        // Sort by outputSec and resolve any crossing or near-duplicate knots so anchors NEVER cross.
        std::sort (raw.begin(), raw.end(), [] (const VocalTimeMapPoint& x, const VocalTimeMapPoint& y)
        {
            if (std::abs (x.outputSec - y.outputSec) > 1.0e-6)
                return x.outputSec < y.outputSec;
            return x.sourceSec < y.sourceSec;
        });

        constexpr double minKnotGap = 0.008;   // 8 ms minimum spacing between knots
        std::vector<VocalTimeMapPoint> clean;
        clean.reserve (raw.size());
        clean.push_back ({ 0.0, 0.0 });

        for (size_t i = 1; i + 1 < raw.size(); ++i)
        {
            const auto& cand = raw[i];
            const auto& prev = clean.back();
            if (cand.outputSec <= prev.outputSec + minKnotGap)
                continue;
            if (cand.outputSec >= durationSec - minKnotGap)
                continue;

            // Enforce strict monotonicity and bounded stretch rate relative to previous knot AND endpoint.
            const double dtOut = cand.outputSec - prev.outputSec;
            const double loSrc = prev.sourceSec + dtOut * minRate;
            const double hiSrc = prev.sourceSec + dtOut * maxRate;
            const double remOut = durationSec - cand.outputSec;
            const double maxAllowSrc = durationSec - remOut * minRate;
            const double minAllowSrc = durationSec - remOut * maxRate;

            const double boundLo = std::max ({ loSrc, minAllowSrc, prev.sourceSec + 0.002 });
            const double boundHi = std::min ({ hiSrc, maxAllowSrc, durationSec - 0.002 });
            if (boundLo > boundHi)
                continue;

            const double clampedSrc = std::clamp (cand.sourceSec, boundLo, boundHi);
            clean.push_back ({ cand.outputSec, clampedSrc });
        }
        clean.push_back ({ durationSec, durationSec });

        // Protect detected breaths so their internal duration stays 1:1 (natural air sound, zero smearing).
        if (options.protectBreaths && ! protectedBreaths.empty())
        {
            std::vector<VocalTimeMapPoint> withBreaths = clean;
            for (const auto& br : protectedBreaths)
            {
                const double bLen = br.endSec - br.startSec;
                if (bLen < 0.02 || br.startSec < 0.01 || br.endSec > durationSec - 0.01)
                    continue;
                // Find the current shift at the midpoint of the breath and lock both edges to that exact shift (1:1 slope).
                double dummySlope = 1.0;
                const double midSrc = 0.5 * (br.startSec + br.endSec);
                // Invert clean map approximately by binary search to find output time for midSrc.
                double lo = 0.0, hi = durationSec;
                for (int it = 0; it < 20; ++it)
                {
                    const double m = 0.5 * (lo + hi);
                    if (evaluateTimeMap (clean, m, dummySlope) < midSrc) lo = m;
                    else hi = m;
                }
                const double midOut = 0.5 * (lo + hi);
                const double outStart = std::clamp (midOut - 0.5 * bLen, 0.005, durationSec - bLen - 0.005);
                const double outEnd = outStart + bLen;

                // Remove any interior knots that fall inside the breath span, then insert 1:1 breath boundary knots.
                withBreaths.erase (std::remove_if (withBreaths.begin(), withBreaths.end(),
                                                   [&] (const VocalTimeMapPoint& p)
                                                   {
                                                       return p.outputSec > 0.0 && p.outputSec < durationSec
                                                              && ((p.sourceSec >= br.startSec - 0.005 && p.sourceSec <= br.endSec + 0.005)
                                                                  || (p.outputSec >= outStart - 0.005 && p.outputSec <= outEnd + 0.005));
                                                   }),
                                   withBreaths.end());
                withBreaths.push_back ({ outStart, br.startSec });
                withBreaths.push_back ({ outEnd, br.endSec });
            }
            // Re-sort and re-verify strict monotonicity after inserting breath brackets.
            std::sort (withBreaths.begin(), withBreaths.end(), [] (const auto& a, const auto& b)
            {
                return a.outputSec < b.outputSec;
            });
            std::vector<VocalTimeMapPoint> verified;
            verified.reserve (withBreaths.size());
            verified.push_back ({ 0.0, 0.0 });
            for (size_t i = 1; i + 1 < withBreaths.size(); ++i)
            {
                const auto& c = withBreaths[i];
                const auto& prev = verified.back();
                if (c.outputSec > prev.outputSec + 0.002 && c.sourceSec > prev.sourceSec + 0.002
                    && c.outputSec < durationSec - 0.002 && c.sourceSec < durationSec - 0.002)
                {
                    const double slope = (c.sourceSec - prev.sourceSec) / (c.outputSec - prev.outputSec);
                    if (slope >= minRate * 0.9 && slope <= maxRate * 1.1)
                        verified.push_back (c);
                }
            }
            verified.push_back ({ durationSec, durationSec });
            return verified;
        }

        return clean;
    }

    double evaluateTimeMap (const std::vector<VocalTimeMapPoint>& timeMap,
                            double outputSec,
                            double& localSlopeOut) noexcept
    {
        localSlopeOut = 1.0;
        if (timeMap.size() < 2)
            return outputSec;
        if (outputSec <= timeMap.front().outputSec)
            return timeMap.front().sourceSec;
        if (outputSec >= timeMap.back().outputSec)
            return timeMap.back().sourceSec;

        auto it = std::upper_bound (timeMap.begin(), timeMap.end(), outputSec,
                                    [] (double t, const VocalTimeMapPoint& p) { return t < p.outputSec; });
        const size_t hi = static_cast<size_t> (std::distance (timeMap.begin(), it));
        const size_t lo = hi > 0 ? hi - 1 : 0;
        const auto& a = timeMap[lo];
        const auto& b = timeMap[hi];
        const double span = std::max (1.0e-9, b.outputSec - a.outputSec);
        localSlopeOut = (b.sourceSec - a.sourceSec) / span;
        const double frac = (outputSec - a.outputSec) / span;
        return a.sourceSec + frac * (b.sourceSec - a.sourceSec);
    }

    bool renderVocalAlign (const float* srcL, const float* srcR,
                           int numSamples, double sampleRate,
                           const std::vector<VocalTimeMapPoint>& timeMap,
                           float* dstL, float* dstR,
                           const std::atomic<bool>* cancelFlag)
    {
        if (srcL == nullptr || dstL == nullptr || numSamples <= 0 || sampleRate < 8000.0)
            return false;

        const bool stereo = (srcR != nullptr && dstR != nullptr);

        // Fast exact identity copy when timeMap is trivial (e.g. Strength == 0%).
        bool isIdentity = (timeMap.size() < 2);
        if (! isIdentity)
        {
            isIdentity = true;
            for (const auto& p : timeMap)
                if (std::abs (p.outputSec - p.sourceSec) > 1.0e-5)
                {
                    isIdentity = false;
                    break;
                }
        }
        if (isIdentity)
        {
            std::copy (srcL, srcL + numSamples, dstL);
            if (stereo)
                std::copy (srcR, srcR + numSamples, dstR);
            return true;
        }

        // Pre-track vocal pitch period on mono mix every 10 ms so PSOLA grains stay period-synchronous
        // and preserve original vocal pitch with zero chipmunk/formant distortion.
        const int pitchHop = std::max (64, static_cast<int> (std::llround (0.010 * sampleRate)));
        const int pitchWin = std::max (256, static_cast<int> (std::llround (0.032 * sampleRate)));
        const int numPitchFrames = std::max (1, (numSamples + pitchHop - 1) / pitchHop);
        std::vector<double> periods (static_cast<size_t> (numPitchFrames), sampleRate / 200.0);
        std::vector<float> monoWin (static_cast<size_t> (pitchWin), 0.0f);

        PitchDetector detector;
        detector.prepare (sampleRate, kMinVocalHz);
        const int reqWin = std::max (pitchWin, detector.windowSize());
        monoWin.assign (static_cast<size_t> (reqWin), 0.0f);
        double lastPeriod = sampleRate / 200.0;
        for (int f = 0; f < numPitchFrames; ++f)
        {
            if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_relaxed))
                return false;
            const int s0 = f * pitchHop;
            for (int k = 0; k < reqWin; ++k)
            {
                const int idx = std::min (numSamples - 1, s0 + k);
                monoWin[static_cast<size_t> (k)] = stereo ? 0.5f * (srcL[idx] + srcR[idx]) : srcL[idx];
            }
            double freqHz = 0.0;
            float conf = 0.0f, rmsDb = -120.0f;
            if (detector.analyzeRawBounded (monoWin.data(), reqWin, kMinVocalHz, kMaxVocalHz, freqHz, conf, rmsDb)
                && freqHz >= kMinVocalHz && freqHz <= kMaxVocalHz)
                lastPeriod = sampleRate / freqHz;
            periods[static_cast<size_t> (f)] = lastPeriod;
        }

        // Zero-latency symmetric dual-grain PSOLA time-warping pass with fixed pitch ratio = 1.0.
        // Where local slope is 1.0 (e.g. translated rigid words or protected breaths), phaseA advance
        // is 0.0 so audio copies cleanly at exact 1:1 speed without grain modulation!
        double phaseA = 0.0;
        double smoothedPeriod = periods.front();

        for (int n = 0; n < numSamples; ++n)
        {
            if (cancelFlag != nullptr && (n & 4095) == 0 && cancelFlag->load (std::memory_order_relaxed))
                return false;

            const double outT = static_cast<double> (n) / sampleRate;
            double vTime = 1.0;
            const double srcT = evaluateTimeMap (timeMap, outT, vTime);
            const double srcPos = srcT * sampleRate;

            const int pIdx = std::clamp (static_cast<int> (srcPos / static_cast<double> (pitchHop)),
                                         0, numPitchFrames - 1);
            const double targetPeriod = std::clamp (periods[static_cast<size_t> (pIdx)],
                                                    sampleRate / kMaxVocalHz, sampleRate / kMinVocalHz);
            smoothedPeriod += 0.0025 * (targetPeriod - smoothedPeriod);

            const int kPeriods = std::max (2, static_cast<int> (std::llround ((0.014 * sampleRate) / smoothedPeriod)));
            const double grainW = std::clamp (2.0 * static_cast<double> (kPeriods) * smoothedPeriod,
                                              0.014 * sampleRate, 0.044 * sampleRate);

            // Pitch ratio = 1.0 (pitch preserved!). Only stretch when vTime != 1.0.
            phaseA += (1.0 - vTime) / grainW;
            phaseA -= std::floor (phaseA);
            double phaseB = phaseA + 0.5;
            if (phaseB >= 1.0)
                phaseB -= 1.0;

            const double sA = std::sin (std::numbers::pi * phaseA);
            const double wA = sA * sA;
            const double wB = 1.0 - wA;

            const double posA = srcPos + (phaseA - 0.5) * grainW;
            const double posB = srcPos + (phaseB - 0.5) * grainW;

            dstL[n] = static_cast<float> (wA * readCubic (srcL, numSamples, posA)
                                          + wB * readCubic (srcL, numSamples, posB));
            if (stereo)
                dstR[n] = static_cast<float> (wA * readCubic (srcR, numSamples, posA)
                                              + wB * readCubic (srcR, numSamples, posB));
        }
        return true;
    }
}
