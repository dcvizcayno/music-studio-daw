#include <ms/dsp/PhaseAlign.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ms::dsp
{
    namespace
    {
        double normalizedCorrAtLag (const float* a, const float* b, int n, int lag) noexcept
        {
            const int startN = std::max (0, -lag);
            const int endN = std::min (n, n - lag);
            const int overlap = endN - startN;
            if (overlap < 64)
                return 0.0;

            double sumAB = 0.0;
            double sumA2 = 0.0;
            double sumB2 = 0.0;
            for (int i = startN; i < endN; ++i)
            {
                const double av = static_cast<double> (a[i]);
                const double bv = static_cast<double> (b[i + lag]);
                sumAB += av * bv;
                sumA2 += av * av;
                sumB2 += bv * bv;
            }
            const double denom = std::sqrt (sumA2 * sumB2);
            if (denom <= 1.0e-12)
                return 0.0;
            return std::clamp (sumAB / denom, -1.0, 1.0);
        }

        double rmsOf (const std::vector<float>& v, size_t n) noexcept
        {
            if (n == 0)
                return 0.0;
            double sq = 0.0;
            for (size_t i = 0; i < n; ++i)
            {
                const double s = static_cast<double> (v[i]);
                sq += s * s;
            }
            return std::sqrt (sq / static_cast<double> (n));
        }

        std::vector<float> removeDc (const std::vector<float>& v, size_t n)
        {
            std::vector<float> out (n, 0.0f);
            double mean = 0.0;
            for (size_t i = 0; i < n; ++i)
                mean += static_cast<double> (v[i]);
            mean /= static_cast<double> (std::max<size_t> (1, n));
            for (size_t i = 0; i < n; ++i)
                out[i] = static_cast<float> (static_cast<double> (v[i]) - mean);
            return out;
        }
    }

    int findPositiveCorrelationLag (const std::vector<float>& aL, const std::vector<float>& aR,
                                    const std::vector<float>& bL, const std::vector<float>& bR,
                                    int maxLagLimit) noexcept
    {
        const size_t lenA = std::max (aL.size(), aR.size());
        const size_t lenB = std::max (bL.size(), bR.size());
        if (lenA == 0 || lenB == 0 || maxLagLimit <= 0)
            return 0;

        auto monoAt = [] (const std::vector<float>& l, const std::vector<float>& r, size_t i) -> double
        {
            const double lv = i < l.size() ? static_cast<double> (l[i]) : 0.0;
            const double rv = i < r.size() ? static_cast<double> (r[i]) : lv;
            return 0.5 * (lv + rv);
        };

        const int maxLag = std::min<int> (maxLagLimit, static_cast<int> (std::max (lenA, lenB)) - 1);
        if (maxLag <= 0)
            return 0;

        int bestLag = 0;
        double bestCorr = -1.0e30;
        for (int lag = -maxLag; lag <= maxLag; ++lag)
        {
            double corr = 0.0;
            const int startN = std::max (0, -lag);
            const int endN = std::min (static_cast<int> (lenA), static_cast<int> (lenB) - lag);
            for (int n = startN; n < endN; ++n)
                corr += monoAt (aL, aR, static_cast<size_t> (n))
                      * monoAt (bL, bR, static_cast<size_t> (n + lag));
            if (corr > bestCorr + 1.0e-12
                || (std::abs (corr - bestCorr) <= 1.0e-12 && std::abs (lag) < std::abs (bestLag)))
            {
                bestCorr = corr;
                bestLag = lag;
            }
        }
        return bestCorr > 1.0e-9 ? bestLag : 0;
    }

    const char* phaseAlignStatusText (PhaseAlignStatus s) noexcept
    {
        switch (s)
        {
            case PhaseAlignStatus::confident:      return "Confident alignment match";
            case PhaseAlignStatus::silent:         return "Silence detected - no automatic change";
            case PhaseAlignStatus::unrelated:      return "Low correlation (unrelated sources) - no automatic change";
            case PhaseAlignStatus::ambiguousPeaks: return "Ambiguous repeated peaks - no automatic change";
        }
        return "Uncertain";
    }

    PhaseAlignResult analyzePhaseAlign (const std::vector<float>& referenceMono,
                                        const std::vector<float>& targetMono,
                                        double sampleRate,
                                        double maxLagMs)
    {
        PhaseAlignResult out;
        const size_t nRaw = std::min (referenceMono.size(), targetMono.size());
        if (nRaw < 256 || sampleRate < 8000.0)
        {
            out.status = PhaseAlignStatus::silent;
            out.explanation = "Representative window is too short or empty.";
            return out;
        }

        // Cap analysis slice to 2.0 seconds of active audio so UI responsiveness stays instant.
        const size_t maxWindowSamples = static_cast<size_t> (std::llround (sampleRate * 2.0));
        const size_t n = std::min (nRaw, maxWindowSamples);

        auto ref = removeDc (referenceMono, n);
        auto tgt = removeDc (targetMono, n);

        const double refRms = rmsOf (ref, n);
        const double tgtRms = rmsOf (tgt, n);
        if (refRms < 1.0e-4 || tgtRms < 1.0e-4)
        {
            out.status = PhaseAlignStatus::silent;
            out.explanation = "Reference or target track is silent in this window.";
            return out;
        }

        const int maxLag = std::clamp (static_cast<int> (std::llround (std::max (1.0, maxLagMs) * 0.001 * sampleRate)),
                                       16, std::max (16, static_cast<int> (n / 3)));

        out.correlationBefore = normalizedCorrAtLag (ref.data(), tgt.data(), static_cast<int> (n), 0);

        // Two-stage coarse-to-fine signed-lag normalized cross-correlation:
        // When window * lags is small, evaluate every lag directly; otherwise decimate 4x to find
        // all candidate peaks and refine at exact 1-sample resolution around each peak.
        std::vector<double> fullCorr;
        int bestLag = 0;
        double bestSigned = out.correlationBefore;
        double bestAbs = std::abs (bestSigned);

        const int minPeakSep = std::max (8, static_cast<int> (std::llround (sampleRate * 0.0008)));
        double secondPeakAbs = 0.0;

        const bool useDirect = (static_cast<std::uint64_t> (n) * static_cast<std::uint64_t> (2 * maxLag + 1)) <= 12000000ULL;
        if (useDirect)
        {
            fullCorr.resize (static_cast<size_t> (2 * maxLag + 1), 0.0);
            for (int lag = -maxLag; lag <= maxLag; ++lag)
            {
                const double r = normalizedCorrAtLag (ref.data(), tgt.data(), static_cast<int> (n), lag);
                fullCorr[static_cast<size_t> (lag + maxLag)] = r;
                const double ar = std::abs (r);
                if (ar > bestAbs + 1.0e-9 || (std::abs (ar - bestAbs) <= 1.0e-9 && std::abs (lag) < std::abs (bestLag)))
                {
                    bestAbs = ar;
                    bestSigned = r;
                    bestLag = lag;
                }
            }
            for (int lag = -maxLag; lag <= maxLag; ++lag)
            {
                if (std::abs (lag - bestLag) <= minPeakSep)
                    continue;
                secondPeakAbs = std::max (secondPeakAbs, std::abs (fullCorr[static_cast<size_t> (lag + maxLag)]));
            }
        }
        else
        {
            // Stage 1: 4x boxcar decimation across full window to find top distinct candidate peaks.
            constexpr int decim = 4;
            const int cn = static_cast<int> (n / decim);
            std::vector<float> cRef (static_cast<size_t> (cn), 0.0f);
            std::vector<float> cTgt (static_cast<size_t> (cn), 0.0f);
            for (int i = 0; i < cn; ++i)
            {
                float srSum = 0.0f, stSum = 0.0f;
                for (int k = 0; k < decim; ++k)
                {
                    srSum += ref[static_cast<size_t> (i * decim + k)];
                    stSum += tgt[static_cast<size_t> (i * decim + k)];
                }
                cRef[static_cast<size_t> (i)] = srSum * 0.25f;
                cTgt[static_cast<size_t> (i)] = stSum * 0.25f;
            }
            const int cMaxLag = std::max (4, maxLag / decim);
            std::vector<std::pair<double, int>> coarsePeaks;
            coarsePeaks.reserve (static_cast<size_t> (2 * cMaxLag + 1));
            for (int clag = -cMaxLag; clag <= cMaxLag; ++clag)
            {
                const double r = normalizedCorrAtLag (cRef.data(), cTgt.data(), cn, clag);
                coarsePeaks.emplace_back (std::abs (r), clag * decim);
            }
            std::sort (coarsePeaks.begin(), coarsePeaks.end(),
                       [] (const auto& a, const auto& b) { return a.first > b.first; });

            // Select up to 12 well-separated coarse peaks plus lag 0 for exact full-rate evaluation.
            std::vector<int> centers;
            centers.push_back (0);
            for (const auto& [val, lagApprox] : coarsePeaks)
            {
                if (centers.size() >= 13)
                    break;
                const bool nearExisting = std::any_of (centers.begin(), centers.end(),
                                                       [lagApprox] (int c) { return std::abs (c - lagApprox) < 16; });
                if (! nearExisting)
                    centers.push_back (lagApprox);
                (void) val;
            }

            std::vector<std::pair<int, double>> refined;
            for (const int center : centers)
            {
                const int lo = std::max (-maxLag, center - 12);
                const int hi = std::min (maxLag, center + 12);
                for (int lag = lo; lag <= hi; ++lag)
                {
                    const double r = normalizedCorrAtLag (ref.data(), tgt.data(), static_cast<int> (n), lag);
                    refined.emplace_back (lag, r);
                    const double ar = std::abs (r);
                    if (ar > bestAbs + 1.0e-9 || (std::abs (ar - bestAbs) <= 1.0e-9 && std::abs (lag) < std::abs (bestLag)))
                    {
                        bestAbs = ar;
                        bestSigned = r;
                        bestLag = lag;
                    }
                }
            }
            for (const auto& [lag, r] : refined)
            {
                if (std::abs (lag - bestLag) <= minPeakSep)
                    continue;
                secondPeakAbs = std::max (secondPeakAbs, std::abs (r));
            }
        }

        out.secondPeakAbs = secondPeakAbs;

        // Threshold 1: Unrelated / low-correlation sources.
        if (bestAbs < 0.35)
        {
            out.status = PhaseAlignStatus::unrelated;
            out.confident = false;
            out.confidence = std::clamp (bestAbs, 0.0, 0.34);
            out.correlationAfter = out.correlationBefore;
            out.explanation = "Sources appear unrelated (peak correlation " + std::to_string (static_cast<int> (std::llround (bestAbs * 100.0)))
                              + "%) - no automatic shift suggested.";
            return out;
        }

        // Threshold 2: Ambiguous repeated peaks (e.g. pure periodic tone / comb-filtered ambiguity).
        const double prominence = (bestAbs - secondPeakAbs) / std::max (1.0e-6, bestAbs);
        if (secondPeakAbs >= bestAbs * 0.92)
        {
            out.status = PhaseAlignStatus::ambiguousPeaks;
            out.confident = false;
            out.confidence = std::clamp (prominence * 2.0, 0.0, 0.40);
            out.correlationAfter = out.correlationBefore;
            out.explanation = "Multiple competing correlation peaks detected - listen in Mono A/B and adjust manually if needed.";
            return out;
        }

        // Confident single-peak match!
        out.status = PhaseAlignStatus::confident;
        out.confident = true;
        out.suggestedShiftSamples = bestLag;
        out.suggestedShiftMs = static_cast<double> (bestLag) * 1000.0 / sampleRate;
        out.invertPolarity = (bestSigned < 0.0);
        out.correlationAfter = bestAbs;
        out.confidence = std::clamp (bestAbs * 0.65 + std::min (1.0, prominence * 2.5) * 0.35, 0.0, 1.0);

        if (bestLag > 0)
            out.explanation = "Target B arrives late - advance B by " + std::to_string (bestLag) + " samples";
        else if (bestLag < 0)
            out.explanation = "Target B arrives early - delay B by " + std::to_string (-bestLag) + " samples";
        else
            out.explanation = "Timing already aligned (0 samples)";
        if (out.invertPolarity)
            out.explanation += " and invert B polarity (180 deg).";
        else
            out.explanation += ".";
        return out;
    }
}
