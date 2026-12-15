#include <ms/dsp/CompAnalysis.h>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace ms::dsp
{
    namespace
    {
        constexpr float clipThreshold = 0.992f;
        constexpr float tieMargin = 0.06f;

        double beatToSample (double beat, double groupFromBeat, double sampleRate, double bpm) noexcept
        {
            const double sec = (beat - groupFromBeat) * 60.0 / std::max (1.0, bpm);
            return sec * sampleRate;
        }

        double sampleToBeat (double sample, double groupFromBeat, double sampleRate, double bpm) noexcept
        {
            const double sec = sample / std::max (1.0, sampleRate);
            return groupFromBeat + sec * std::max (1.0, bpm) / 60.0;
        }

        float linearToDb (float x) noexcept
        {
            return 20.0f * std::log10 (std::max (1.0e-5f, x));
        }

        struct PitchStats
        {
            float voicedFraction = 0.0f;
            bool expressiveSlide = false;
            bool spokenOrRap = false;
            float instabilityCents = 0.0f;
        };

        /** Autocorrelation-based harmonicity & pitch-contour classifier.
            Explicitly protects:
            - spoken / rap lines (low harmonicity -> spokenOrRap = true, neutral pitch score),
            - expressive slides / portamento (high voicing + monotonic glide -> expressiveSlide = true, neutral pitch score). */
        PitchStats analyzePitchContour (const float* data, int n, double sampleRate)
        {
            PitchStats stats;
            if (data == nullptr || n < 1024 || sampleRate < 8000.0)
            {
                stats.spokenOrRap = true;
                return stats;
            }

            const int win = std::clamp (static_cast<int> (std::llround (sampleRate * 0.032)), 256, 2048);
            const int hop = std::max (128, win / 2);
            const int minLag = std::max (2, static_cast<int> (std::floor (sampleRate / 700.0)));
            const int maxLag = std::min (win - 2, static_cast<int> (std::ceil (sampleRate / 80.0)));
            if (maxLag <= minLag || n < win)
            {
                stats.spokenOrRap = true;
                return stats;
            }

            int activeFrames = 0;
            int voicedFrames = 0;
            std::vector<double> midiTrack;
            midiTrack.reserve (static_cast<size_t> (n / hop + 1));

            for (int start = 0; start + win <= n; start += hop)
            {
                double energy = 0.0;
                for (int i = 0; i < win; ++i)
                {
                    const double v = data[start + i];
                    energy += v * v;
                }
                const double rms = std::sqrt (energy / static_cast<double> (win));
                if (rms < 0.015)
                    continue;
                ++activeFrames;

                // Normalized autocorrelation: evaluate all lags, then pick the FIRST strong local peak
                // (>= 90% of global max and >= 0.72) with parabolic refinement to eliminate octave jumps!
                const int lagSpan = maxLag - minLag + 1;
                std::vector<double> rVals (static_cast<size_t> (lagSpan), 0.0);
                double globalBest = 0.0;
                for (int lag = minLag; lag <= maxLag; ++lag)
                {
                    double num = 0.0;
                    double e0 = 0.0;
                    double e1 = 0.0;
                    const int len = win - lag;
                    for (int i = 0; i < len; ++i)
                    {
                        const double a = data[start + i];
                        const double b = data[start + i + lag];
                        num += a * b;
                        e0 += a * a;
                        e1 += b * b;
                    }
                    const double denom = std::sqrt (std::max (1.0e-12, e0 * e1));
                    const double r = num / denom;
                    rVals[static_cast<size_t> (lag - minLag)] = r;
                    if (r > globalBest)
                        globalBest = r;
                }

                if (globalBest >= 0.72)
                {
                    const double peakFloor = std::max (0.72, globalBest * 0.90);
                    int bestIdx = -1;
                    for (int k = 1; k + 1 < lagSpan; ++k)
                    {
                        const double v = rVals[static_cast<size_t> (k)];
                        if (v >= peakFloor && v >= rVals[static_cast<size_t> (k - 1)] && v >= rVals[static_cast<size_t> (k + 1)])
                        {
                            bestIdx = k;
                            break;
                        }
                    }
                    if (bestIdx < 0)
                        bestIdx = static_cast<int> (std::max_element (rVals.begin(), rVals.end()) - rVals.begin());

                    double refinedLag = static_cast<double> (minLag + bestIdx);
                    if (bestIdx > 0 && bestIdx + 1 < lagSpan)
                    {
                        const double y0 = rVals[static_cast<size_t> (bestIdx - 1)];
                        const double y1 = rVals[static_cast<size_t> (bestIdx)];
                        const double y2 = rVals[static_cast<size_t> (bestIdx + 1)];
                        const double denom = 2.0 * (y0 - 2.0 * y1 + y2);
                        if (std::abs (denom) > 1.0e-9)
                            refinedLag += std::clamp ((y0 - y2) / denom, -0.5, 0.5);
                    }

                    ++voicedFrames;
                    const double hz = sampleRate / std::max (1.0, refinedLag);
                    const double midi = 69.0 + 12.0 * std::log2 (std::max (20.0, hz) / 440.0);
                    midiTrack.push_back (midi);
                }
            }

            if (activeFrames == 0)
            {
                stats.spokenOrRap = true;
                return stats;
            }

            stats.voicedFraction = static_cast<float> (voicedFrames) / static_cast<float> (activeFrames);
            if (stats.voicedFraction < 0.35f || midiTrack.size() < 4)
            {
                stats.spokenOrRap = true;
                return stats;
            }

            // Distinguish smooth expressive slide (monotonic pitch glide >= 1.2 semitones with low frame-to-frame jitter)
            // from genuinely unsteady off-pitch singing.
            const double netMoveSemitones = midiTrack.back() - midiTrack.front();
            int sameDirSteps = 0;
            int totalSteps = 0;
            double secondDiffSum = 0.0;
            int secondDiffCount = 0;
            for (size_t i = 1; i < midiTrack.size(); ++i)
            {
                const double d = midiTrack[i] - midiTrack[i - 1];
                if (std::abs (d) > 0.02)
                {
                    ++totalSteps;
                    if ((netMoveSemitones >= 0.0 && d > 0.0) || (netMoveSemitones < 0.0 && d < 0.0))
                        ++sameDirSteps;
                }
                if (i >= 2)
                {
                    const double dPrev = midiTrack[i - 1] - midiTrack[i - 2];
                    secondDiffSum += std::abs (d - dPrev);
                    ++secondDiffCount;
                }
            }

            const double smoothness = secondDiffCount > 0 ? (secondDiffSum / static_cast<double> (secondDiffCount)) : 0.0;
            const double monoRatio = totalSteps > 0 ? (static_cast<double> (sameDirSteps) / static_cast<double> (totalSteps)) : 0.0;
            if (std::abs (netMoveSemitones) >= 1.2 && monoRatio >= 0.70 && smoothness < 0.35)
            {
                stats.expressiveSlide = true;
                stats.instabilityCents = 0.0f;
                return stats;
            }

            // Compute median distance from nearest semitone + jitter in cents for steady sung tones.
            std::vector<double> deviations;
            deviations.reserve (midiTrack.size());
            for (const double m : midiTrack)
            {
                const double nearest = std::round (m);
                deviations.push_back (std::abs (m - nearest) * 100.0);
            }
            std::sort (deviations.begin(), deviations.end());
            const double medianCents = deviations[deviations.size() / 2];
            stats.instabilityCents = static_cast<float> (medianCents + smoothness * 50.0);
            return stats;
        }
    }

    std::vector<CompPhraseRange> detectCompPhrases (const std::vector<CompTakeSnapshot>& takes,
                                                    double groupFromBeat, double groupToBeat,
                                                    double sampleRate, double bpm)
    {
        std::vector<CompPhraseRange> out;
        if (groupToBeat <= groupFromBeat + 1.0e-3)
            return out;

        const double totalBeats = groupToBeat - groupFromBeat;
        const auto fallbackGrid = [&]
        {
            const double step = totalBeats >= 8.0 ? 4.0 : (totalBeats >= 4.0 ? 2.0 : totalBeats);
            int idx = 1;
            for (double b = groupFromBeat; b < groupToBeat - 1.0e-3; b += step)
            {
                const double end = std::min (groupToBeat, b + step);
                out.push_back ({ b, end, "Phrase " + std::to_string (idx++) });
            }
            return out;
        };

        if (takes.empty() || sampleRate <= 0.0 || bpm <= 0.0)
            return fallbackGrid();

        const auto totalSamples = static_cast<size_t> (std::max<std::int64_t> (
            1, static_cast<std::int64_t> (std::llround (beatToSample (groupToBeat, groupFromBeat, sampleRate, bpm)))));
        const size_t hop = static_cast<size_t> (std::max (64, static_cast<int> (std::llround (sampleRate * 0.020))));   // 20 ms
        const size_t numBins = (totalSamples + hop - 1) / hop;

        std::vector<float> combinedEnv (numBins, 0.0f);
        float globalPeak = 0.0f;

        for (const auto& t : takes)
        {
            if (t.excluded || t.mono.empty())
                continue;
            const size_t n = std::min (totalSamples, t.mono.size());
            for (size_t b = 0; b < numBins; ++b)
            {
                const size_t s0 = b * hop;
                if (s0 >= n)
                    break;
                const size_t s1 = std::min (n, s0 + hop);
                double sq = 0.0;
                for (size_t i = s0; i < s1; ++i)
                    sq += static_cast<double> (t.mono[i]) * static_cast<double> (t.mono[i]);
                const float rms = static_cast<float> (std::sqrt (sq / static_cast<double> (std::max<size_t> (1, s1 - s0))));
                combinedEnv[b] = std::max (combinedEnv[b], rms);
                globalPeak = std::max (globalPeak, combinedEnv[b]);
            }
        }

        if (globalPeak < 1.0e-4f)
            return fallbackGrid();

        // Find quiet valleys (>= 120 ms below -28 dB of global peak) as natural phrase split points.
        const float quietThresh = globalPeak * 0.04f;
        const size_t minQuietBins = 6;   // ~120 ms
        std::vector<double> cuts;
        cuts.push_back (groupFromBeat);

        size_t quietRun = 0;
        for (size_t b = 0; b < numBins; ++b)
        {
            if (combinedEnv[b] <= quietThresh)
            {
                ++quietRun;
            }
            else
            {
                if (quietRun >= minQuietBins && b > quietRun)
                {
                    const size_t midBin = b - quietRun / 2;
                    const double cutBeat = sampleToBeat (static_cast<double> (midBin * hop), groupFromBeat, sampleRate, bpm);
                    if (cutBeat - cuts.back() >= 1.0 && groupToBeat - cutBeat >= 1.0)
                        cuts.push_back (cutBeat);
                }
                quietRun = 0;
            }
        }
        cuts.push_back (groupToBeat);

        if (cuts.size() <= 2 && totalBeats >= 4.0)
            return fallbackGrid();

        int idx = 1;
        for (size_t i = 0; i + 1 < cuts.size(); ++i)
            out.push_back ({ cuts[i], cuts[i + 1], "Phrase " + std::to_string (idx++) });
        return out;
    }

    CompPhraseSuggestion analyzeCompPhrase (const CompPhraseRange& phrase,
                                            const std::vector<CompTakeSnapshot>& takes,
                                            std::uint64_t currentTakeId,
                                            bool locked,
                                            double groupFromBeat, double groupToBeat,
                                            double sampleRate, double bpm,
                                            float leftNeighborRms,
                                            float rightNeighborRms)
    {
        CompPhraseSuggestion out;
        out.phrase = phrase;
        out.currentTakeId = currentTakeId;
        out.suggestedTakeId = currentTakeId;
        out.locked = locked;

        if (takes.empty() || sampleRate <= 0.0 || bpm <= 0.0 || phrase.toBeat <= phrase.fromBeat)
        {
            out.reasons.push_back ("No analyzable audio in phrase");
            return out;
        }

        const auto s0 = static_cast<size_t> (std::max<std::int64_t> (
            0, static_cast<std::int64_t> (std::llround (beatToSample (phrase.fromBeat, groupFromBeat, sampleRate, bpm)))));
        const auto s1 = static_cast<size_t> (std::max<std::int64_t> (
            static_cast<std::int64_t> (s0 + 1),
            static_cast<std::int64_t> (std::llround (beatToSample (phrase.toBeat, groupFromBeat, sampleRate, bpm)))));
        const size_t phraseSamples = s1 - s0;

        // First pass: measure per-take audio stats & onsets across all non-excluded takes.
        std::vector<double> onsetsMs;
        std::vector<std::pair<size_t, size_t>> clipSpans;   // sample offsets inside phrase where clipping occurs

        for (const auto& t : takes)
        {
            if (t.excluded)
                continue;

            CompPhraseMetrics m;
            m.takeId = t.takeId;

            if (s0 >= t.mono.size())
            {
                out.candidates.push_back (m);
                continue;
            }
            const size_t availEnd = std::min (s1, t.mono.size());
            const size_t n = availEnd - s0;
            if (n < 64)
            {
                out.candidates.push_back (m);
                continue;
            }

            const float* ptr = t.mono.data() + s0;
            double sqSum = 0.0;
            float peak = 0.0f;
            int clippedSamples = 0;
            size_t firstClip = n, lastClip = 0;

            for (size_t i = 0; i < n; ++i)
            {
                const float a = std::fabs (ptr[i]);
                peak = std::max (peak, a);
                sqSum += static_cast<double> (ptr[i]) * static_cast<double> (ptr[i]);
                if (a >= clipThreshold)
                {
                    ++clippedSamples;
                    firstClip = std::min (firstClip, i);
                    lastClip = std::max (lastClip, i);
                }
            }

            m.peakLinear = peak;
            m.rmsLinear = static_cast<float> (std::sqrt (sqSum / static_cast<double> (n)));
            m.validAudio = m.rmsLinear > 1.0e-4f;
            m.clippedSamples = clippedSamples;
            m.clipped = (clippedSamples >= 3) || (peak >= 0.998f && clippedSamples >= 1);
            if (m.clipped && lastClip >= firstClip)
                clipSpans.emplace_back (firstClip, lastClip);

            // Estimate noise floor from 15th percentile of 20 ms window RMS values.
            const size_t win = static_cast<size_t> (std::max (64, static_cast<int> (std::llround (sampleRate * 0.020))));
            std::vector<float> winRms;
            for (size_t i = 0; i + win <= n; i += win)
            {
                double wsq = 0.0;
                for (size_t k = 0; k < win; ++k)
                    wsq += static_cast<double> (ptr[i + k]) * static_cast<double> (ptr[i + k]);
                winRms.push_back (static_cast<float> (std::sqrt (wsq / static_cast<double> (win))));
            }
            if (! winRms.empty())
            {
                std::sort (winRms.begin(), winRms.end());
                const float floorLin = winRms[winRms.size() * 15 / 100];
                const float activeLin = winRms[winRms.size() * 85 / 100];
                m.noiseFloorDb = linearToDb (floorLin);
                m.snrDb = linearToDb (activeLin) - m.noiseFloorDb;
            }

            // Detect phrase onset time (first sample exceeding 20% of phrase peak).
            if (m.validAudio)
            {
                const float onsetThresh = std::max (0.01f, peak * 0.20f);
                size_t onsetIdx = 0;
                while (onsetIdx < n && std::fabs (ptr[onsetIdx]) < onsetThresh)
                    ++onsetIdx;
                const double onsetMs = static_cast<double> (onsetIdx) * 1000.0 / sampleRate;
                m.onsetOffsetMs = onsetMs;
                onsetsMs.push_back (onsetMs);
            }

            // Join continuity at left/right boundaries against neighboring active comp RMS.
            const size_t edgeLen = std::min<size_t> (n, static_cast<size_t> (std::max (64, static_cast<int> (std::llround (sampleRate * 0.030)))));
            auto edgeRms = [&] (size_t start)
            {
                double esq = 0.0;
                for (size_t k = 0; k < edgeLen; ++k)
                    esq += static_cast<double> (ptr[start + k]) * static_cast<double> (ptr[start + k]);
                return static_cast<float> (std::sqrt (esq / static_cast<double> (edgeLen)));
            };
            float joinDiff = 0.0f;
            int joinSides = 0;
            if (leftNeighborRms > 0.0f)
            {
                joinDiff += std::fabs (linearToDb (edgeRms (0)) - linearToDb (leftNeighborRms));
                ++joinSides;
            }
            if (rightNeighborRms > 0.0f && n >= edgeLen)
            {
                joinDiff += std::fabs (linearToDb (edgeRms (n - edgeLen)) - linearToDb (rightNeighborRms));
                ++joinSides;
            }
            if (joinSides > 0)
                m.joinDiscontinuityDb = joinDiff / static_cast<float> (joinSides);

            // Pitch evidence ONLY when reliable and relevant (protects slides and spoken/rap lines).
            if (m.validAudio)
            {
                const auto pstats = analyzePitchContour (ptr, static_cast<int> (n), sampleRate);
                m.voicedFraction = pstats.voicedFraction;
                m.isExpressiveSlide = pstats.expressiveSlide;
                m.isSpokenOrRap = pstats.spokenOrRap;
                m.pitchInstabilityCents = pstats.instabilityCents;
            }

            out.candidates.push_back (m);
        }

        if (out.candidates.empty())
        {
            out.reasons.push_back ("All takes are excluded");
            return out;
        }

        // Compute median onset across valid candidates for timing-offset deviation.
        double medianOnsetMs = 0.0;
        if (! onsetsMs.empty())
        {
            std::sort (onsetsMs.begin(), onsetsMs.end());
            medianOnsetMs = onsetsMs[onsetsMs.size() / 2];
        }

        // Score every candidate cleanly.
        bool allInvalidOrClipped = true;
        for (auto& m : out.candidates)
        {
            if (! m.validAudio)
            {
                m.totalScore = -10.0f;
                continue;
            }
            if (! m.clipped)
                allInvalidOrClipped = false;

            const double timingDevMs = std::abs (m.onsetOffsetMs - medianOnsetMs);
            m.onsetOffsetMs = timingDevMs;

            float score = 1.0f;
            // 1. Clipping penalty (strongest signal)
            if (m.clipped)
                score -= 0.75f + std::min (0.25f, static_cast<float> (m.clippedSamples) / 500.0f);

            // 2. Background noise / SNR (normalized up to +0.25)
            score += std::clamp ((m.snrDb - 15.0f) / 40.0f, -0.25f, 0.25f);

            // 3. Timing deviation penalty (up to -0.20)
            score -= static_cast<float> (std::clamp (timingDevMs / 150.0, 0.0, 0.20));

            // 4. Join continuity penalty (up to -0.15)
            score -= std::clamp (m.joinDiscontinuityDb / 36.0f, 0.0f, 0.15f);

            // 5. Pitch stability ONLY when voiced, non-spoken/rap, and non-slide!
            if (! m.isSpokenOrRap && ! m.isExpressiveSlide && m.voicedFraction >= 0.40f)
                score -= std::clamp ((m.pitchInstabilityCents - 12.0f) / 180.0f, 0.0f, 0.18f);

            m.totalScore = score;
        }

        // Check whether every non-excluded take clips or is unusable -> recommend a Punch retake!
        if (allInvalidOrClipped)
        {
            out.needsRetake = true;
            if (! clipSpans.empty())
            {
                size_t minClip = phraseSamples, maxClip = 0;
                for (const auto& [a, b] : clipSpans)
                {
                    minClip = std::min (minClip, a);
                    maxClip = std::max (maxClip, b);
                }
                const size_t pad = static_cast<size_t> (std::llround (sampleRate * 0.12));
                const size_t pStart = minClip > pad ? (minClip - pad) : 0;
                const size_t pEnd = std::min (phraseSamples, maxClip + pad);
                out.suggestedPunchFromBeat = std::clamp (sampleToBeat (static_cast<double> (s0 + pStart), groupFromBeat, sampleRate, bpm),
                                                         phrase.fromBeat, phrase.toBeat);
                out.suggestedPunchToBeat = std::clamp (sampleToBeat (static_cast<double> (s0 + pEnd), groupFromBeat, sampleRate, bpm),
                                                       out.suggestedPunchFromBeat + 0.125, phrase.toBeat);
            }
            else
            {
                out.suggestedPunchFromBeat = phrase.fromBeat;
                out.suggestedPunchToBeat = phrase.toBeat;
            }
        }

        // If the phrase is locked, preserve the current choice unconditionally!
        if (locked)
        {
            out.suggestedTakeId = currentTakeId;
            out.reasons.push_back ("Locked phrase — preserved");
            if (out.needsRetake)
                out.reasons.push_back ("All takes clip here — unlock to punch");
            return out;
        }

        // Pick highest-scoring candidate (deterministic tie-break: prefer currentTakeId, then first).
        const CompPhraseMetrics* best = nullptr;
        const CompPhraseMetrics* current = nullptr;
        for (const auto& m : out.candidates)
        {
            if (m.takeId == currentTakeId)
                current = &m;
            if (best == nullptr || m.totalScore > best->totalScore + 1.0e-5f)
                best = &m;
        }

        if (best == nullptr || ! best->validAudio)
        {
            out.suggestedTakeId = currentTakeId;
            out.reasons.push_back ("No clean take available");
            if (out.needsRetake)
                out.reasons.push_back ("Punch recommended");
            return out;
        }

        // Tie handling: keep the current choice on a tie (when current is non-excluded and valid).
        if (current != nullptr && current->validAudio && best->takeId != current->takeId)
        {
            const bool clipAdvantage = (current->clipped && ! best->clipped);
            if (! clipAdvantage && (best->totalScore - current->totalScore) < tieMargin)
            {
                out.isTie = true;
                out.suggestedTakeId = current->takeId;
                out.reasons.push_back ("Tie — keeping current take");
                if (out.needsRetake)
                    out.reasons.push_back ("All takes clip here — punch recommended");
                return out;
            }
        }

        out.suggestedTakeId = best->takeId;

        // Build up to TWO concrete, human-readable reasons comparing best vs current (or vs peers).
        auto addReason = [&out] (const std::string& r)
        {
            if (out.reasons.size() < 2)
                out.reasons.push_back (r);
        };

        if (out.needsRetake)
        {
            addReason ("All takes clip here — punch recommended");
        }
        else if (current != nullptr && best->takeId != current->takeId)
        {
            if (current->clipped && ! best->clipped)
                addReason ("Avoids clipping");
            if (best->snrDb > current->snrDb + 3.0f)
                addReason ("Lower noise floor");
            if (best->onsetOffsetMs + 12.0 < current->onsetOffsetMs)
                addReason ("Tighter timing");
            if (best->joinDiscontinuityDb + 2.5f < current->joinDiscontinuityDb)
                addReason ("Smoother join");
            if (! best->isSpokenOrRap && ! best->isExpressiveSlide
                && ! current->isSpokenOrRap && ! current->isExpressiveSlide
                && best->pitchInstabilityCents + 10.0f < current->pitchInstabilityCents)
                addReason ("Steadier pitch");
            if (out.reasons.empty())
                addReason ("Cleaner overall delivery");
        }
        else
        {
            if (! best->clipped)
                addReason ("Clean level, no clipping");
            if (best->isExpressiveSlide)
                addReason ("Expressive slide preserved");
            else if (best->isSpokenOrRap)
                addReason ("Spoken/rap delivery preserved");
            else if (best->snrDb >= 25.0f)
                addReason ("Low background noise");
            else
                addReason ("Strongest current take");
        }

        (void) groupToBeat;
        return out;
    }
}
