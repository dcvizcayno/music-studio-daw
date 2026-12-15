#include <ms/dsp/DeReverb.h>
#include <ms/dsp/Spectrum.h>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <numeric>
#include <sstream>

namespace ms::dsp::deReverb
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;

        [[nodiscard]] int reflectIndex (int idx, int n) noexcept
        {
            if (n <= 1)
                return 0;
            while (idx < 0 || idx >= n)
            {
                if (idx < 0)
                    idx = -idx;
                if (idx >= n)
                    idx = 2 * n - 2 - idx;
            }
            return idx;
        }

        [[nodiscard]] const std::array<float, fftSize>& sqrtHannWindow() noexcept
        {
            static const auto w = []
            {
                std::array<float, fftSize> arr {};
                for (int i = 0; i < fftSize; ++i)
                {
                    const double hann = 0.5 * (1.0 - std::cos (2.0 * kPi * static_cast<double> (i) / static_cast<double> (fftSize)));
                    arr[static_cast<size_t> (i)] = static_cast<float> (std::sqrt (std::max (0.0, hann)));
                }
                return arr;
            }();
            return w;
        }

        struct BandEdges
        {
            std::array<int, numBands + 1> bin {};
        };

        [[nodiscard]] BandEdges buildBandEdges (double sampleRate) noexcept
        {
            BandEdges e;
            const double sr = std::max (8000.0, sampleRate);
            const double fLo = 80.0;
            const double fHi = std::min (12000.0, sr * 0.45);
            const double ratio = std::pow (fHi / fLo, 1.0 / static_cast<double> (numBands));
            for (int b = 0; b <= numBands; ++b)
            {
                const double hz = fLo * std::pow (ratio, static_cast<double> (b));
                int k = static_cast<int> (std::lround (hz * static_cast<double> (fftSize) / sr));
                k = std::clamp (k, 1, numBins - 1);
                if (b > 0 && k <= e.bin[static_cast<size_t> (b - 1)])
                    k = std::min (numBins - 1, e.bin[static_cast<size_t> (b - 1)] + 1);
                e.bin[static_cast<size_t> (b)] = k;
            }
            return e;
        }

        [[nodiscard]] int bandForBin (int k, const BandEdges& edges) noexcept
        {
            for (int b = 0; b < numBands; ++b)
                if (k < edges.bin[static_cast<size_t> (b + 1)])
                    return b;
            return numBands - 1;
        }

        void fftForward (std::vector<float>& cpx)
        {
            spectrum::fft (cpx, fftSize);
        }

        void fftInverse (std::vector<float>& cpx)
        {
            for (int k = 0; k < fftSize; ++k)
                cpx[static_cast<size_t> (2 * k + 1)] = -cpx[static_cast<size_t> (2 * k + 1)];
            spectrum::fft (cpx, fftSize);
            const float invN = 1.0f / static_cast<float> (fftSize);
            for (int k = 0; k < fftSize; ++k)
            {
                cpx[static_cast<size_t> (2 * k)]     *= invN;
                cpx[static_cast<size_t> (2 * k + 1)] *= -invN;
            }
        }

        /** Computes per-frame power spectra (linked across channels) over [s0, s1) with reflection padding. */
        void computePowerSpectrogram (const std::vector<const float*>& channels,
                                      int numSamples,
                                      int s0, int s1,
                                      int& outNumFrames,
                                      std::vector<float>& outPower,
                                      const std::atomic<bool>* cancel)
        {
            const int selLen = std::max (0, s1 - s0);
            const int nCh = static_cast<int> (channels.size());
            const auto& win = sqrtHannWindow();

            // Cover full [s0, s1) with margin so boundary frames reconstruct cleanly.
            const int startFramePos = s0 - fftSize / 2;
            const int endFramePos   = s1 + fftSize / 2;
            outNumFrames = std::max (1, (endFramePos - startFramePos + hopSize - 1) / hopSize);
            outPower.assign (static_cast<size_t> (outNumFrames) * numBins, 0.0f);

            std::vector<float> cpx (static_cast<size_t> (fftSize * 2), 0.0f);
            const float invCh = nCh > 0 ? (1.0f / static_cast<float> (nCh)) : 1.0f;

            for (int f = 0; f < outNumFrames; ++f)
            {
                if (cancel != nullptr && (f & 15) == 0 && cancel->load (std::memory_order_relaxed))
                    return;

                const int base = startFramePos + f * hopSize;
                float* dst = outPower.data() + static_cast<size_t> (f) * numBins;

                for (int ch = 0; ch < nCh; ++ch)
                {
                    const float* src = channels[static_cast<size_t> (ch)];
                    for (int i = 0; i < fftSize; ++i)
                    {
                        const int idx = reflectIndex (base + i, numSamples);
                        float v = src[idx];
                        if (! std::isfinite (v))
                            v = 0.0f;
                        cpx[static_cast<size_t> (2 * i)]     = v * win[static_cast<size_t> (i)];
                        cpx[static_cast<size_t> (2 * i + 1)] = 0.0f;
                    }
                    fftForward (cpx);
                    for (int k = 0; k < numBins; ++k)
                    {
                        const float re = cpx[static_cast<size_t> (2 * k)];
                        const float im = cpx[static_cast<size_t> (2 * k + 1)];
                        dst[k] += (re * re + im * im) * invCh;
                    }
                }
            }
            (void) selLen;
        }

        /** Fits an exponential decay slope (dB/s) on post-offset tail energies.
            Returns true with rt60 & r2 when a clean monotonic room-like decay is observed. */
        bool fitDecaySegment (const std::vector<float>& bandDb,
                              float bandMedianDb,
                              int peakFrame,
                              int maxSearchFrames,
                              double hopSec,
                              float& outRt60,
                              float& outR2) noexcept
        {
            const int n = static_cast<int> (bandDb.size());
            const float peakDb = bandDb[static_cast<size_t> (peakFrame)];
            if (peakDb < -52.0f || peakDb < bandMedianDb + 7.5f)
                return false;

            // Skip ~25 ms early direct/reflection zone immediately after the peak
            const int startOff = std::max (2, static_cast<int> (std::lround (0.025 / hopSec)));
            const int fStart = peakFrame + startOff;
            if (fStart + 4 >= n)
                return false;

            // Stop when a new syllable attack rises > 3.5 dB above running min, or floor is hit (-38 dB below peak)
            int fEnd = fStart;
            float runningMin = bandDb[static_cast<size_t> (fStart)];
            const int limit = std::min (n - 1, peakFrame + maxSearchFrames);
            for (int f = fStart + 1; f <= limit; ++f)
            {
                const float db = bandDb[static_cast<size_t> (f)];
                if (db < peakDb - 42.0f || db < -82.0f)
                    break;
                if (db > runningMin + 4.0f)
                    break; // new syllable onset
                runningMin = std::min (runningMin, db);
                fEnd = f;
            }

            const int count = fEnd - fStart + 1;
            if (count < 5)
                return false;

            // Must actually drop meaningfully across the tail (rejects steady held vowels & stationary noise!)
            const float dropDb = bandDb[static_cast<size_t> (fStart)] - bandDb[static_cast<size_t> (fEnd)];
            if (dropDb < 7.0f)
                return false;

            // Also reject instantaneous dry step drops (where energy already fell > 32 dB in first 25 ms)
            const float earlyDrop = peakDb - bandDb[static_cast<size_t> (fStart)];
            if (earlyDrop > 30.0f)
                return false;

            // Ordinary least squares: db(t) = a + b * t
            double sumT = 0.0, sumY = 0.0, sumTT = 0.0, sumTY = 0.0;
            for (int i = 0; i < count; ++i)
            {
                const double t = static_cast<double> (i) * hopSec;
                const double y = static_cast<double> (bandDb[static_cast<size_t> (fStart + i)]);
                sumT += t;
                sumY += y;
                sumTT += t * t;
                sumTY += t * y;
            }
            const double dn = static_cast<double> (count);
            const double denom = dn * sumTT - sumT * sumT;
            if (denom <= 1.0e-12)
                return false;

            const double slope = (dn * sumTY - sumT * sumY) / denom; // dB per second (negative for decay)
            const double intercept = (sumY - slope * sumT) / dn;
            if (slope >= -14.0 || slope < -520.0)
                return false; // outside plausible room RT60 (0.115s .. 4.28s)

            double ssRes = 0.0, ssTot = 0.0;
            const double meanY = sumY / dn;
            for (int i = 0; i < count; ++i)
            {
                const double t = static_cast<double> (i) * hopSec;
                const double y = static_cast<double> (bandDb[static_cast<size_t> (fStart + i)]);
                const double pred = intercept + slope * t;
                ssRes += (y - pred) * (y - pred);
                ssTot += (y - meanY) * (y - meanY);
            }
            const double r2 = ssTot > 1.0e-9 ? std::clamp (1.0 - ssRes / ssTot, 0.0, 1.0) : 0.0;
            if (r2 < 0.65)
                return false;

            const float rt60 = static_cast<float> (-60.0 / slope);
            if (rt60 < 0.14f || rt60 > 3.5f)
                return false;

            outRt60 = rt60;
            outR2 = static_cast<float> (r2);
            return true;
        }

        [[nodiscard]] DecayEstimate estimateDecayFromPower (const std::vector<float>& power,
                                                            int numFrames,
                                                            double sampleRate)
        {
            DecayEstimate est;
            est.bandRt60Sec.fill (0.0f);

            if (numFrames < 10 || sampleRate <= 0.0)
            {
                est.summary = "Selection too short - dry / uncertain (left unchanged)";
                return est;
            }

            const double hopSec = static_cast<double> (hopSize) / sampleRate;
            const auto edges = buildBandEdges (sampleRate);
            const int maxSearchFrames = std::max (8, static_cast<int> (std::lround (0.90 / hopSec)));

            std::vector<float> allRt60;
            std::vector<float> allR2;

            std::vector<float> bandDb (static_cast<size_t> (numFrames), -120.0f);
            for (int b = 0; b < numBands; ++b)
            {
                const int k0 = edges.bin[static_cast<size_t> (b)];
                const int k1 = std::max (k0 + 1, edges.bin[static_cast<size_t> (b + 1)]);
                const float invBins = 1.0f / static_cast<float> (k1 - k0);

                for (int f = 0; f < numFrames; ++f)
                {
                    const float* row = power.data() + static_cast<size_t> (f) * numBins;
                    double sum = 0.0;
                    for (int k = k0; k < k1; ++k)
                        sum += static_cast<double> (row[k]);
                    const double avg = sum * static_cast<double> (invBins);
                    bandDb[static_cast<size_t> (f)] = static_cast<float> (10.0 * std::log10 (avg + 1.0e-12));
                }

                std::vector<float> sortedDb = bandDb;
                std::nth_element (sortedDb.begin(), sortedDb.begin() + sortedDb.size() / 2, sortedDb.end());
                const float bandMedianDb = sortedDb[sortedDb.size() / 2];

                // Find local syllable peaks followed by decay
                std::vector<float> bandRt60s;
                for (int f = 2; f + 6 < numFrames; ++f)
                {
                    const float cur = bandDb[static_cast<size_t> (f)];
                    if (cur < -48.0f)
                        continue;
                    if (cur >= bandDb[static_cast<size_t> (f - 1)]
                        && cur >= bandDb[static_cast<size_t> (f + 1)]
                        && cur > bandDb[static_cast<size_t> (f + 2)] + 0.4f)
                    {
                        float rt60 = 0.0f, r2 = 0.0f;
                        if (fitDecaySegment (bandDb, bandMedianDb, f, maxSearchFrames, hopSec, rt60, r2))
                        {
                            bandRt60s.push_back (rt60);
                            allRt60.push_back (rt60);
                            allR2.push_back (r2);
                            f += 4; // avoid double-counting the same offset
                        }
                    }
                }

                if (! bandRt60s.empty())
                {
                    std::sort (bandRt60s.begin(), bandRt60s.end());
                    est.bandRt60Sec[static_cast<size_t> (b)] = bandRt60s[bandRt60s.size() / 2];
                }
            }

            est.decaySegmentsFound = static_cast<int> (allRt60.size());
            if (allRt60.size() < 3)
            {
                est.estimatedRt60Sec = 0.0f;
                est.confidence = 0.0f;
                est.isDryOrUncertain = true;
                est.summary = "Dry / uncertain (no measurable room tail - left unchanged)";
                return est;
            }

            std::sort (allRt60.begin(), allRt60.end());
            est.estimatedRt60Sec = allRt60[allRt60.size() / 2];

            // Fill any unmeasured bands with conservative median RT60 (tapered gently at HF)
            for (int b = 0; b < numBands; ++b)
            {
                if (est.bandRt60Sec[static_cast<size_t> (b)] <= 0.0f)
                {
                    const float hfTaper = 1.0f - 0.18f * (static_cast<float> (b) / static_cast<float> (numBands - 1));
                    est.bandRt60Sec[static_cast<size_t> (b)] = std::max (0.14f, est.estimatedRt60Sec * hfTaper);
                }
            }

            const float avgR2 = std::accumulate (allR2.begin(), allR2.end(), 0.0f) / static_cast<float> (allR2.size());
            const float countScore = std::clamp (static_cast<float> (allRt60.size()) / 12.0f, 0.0f, 1.0f);
            const float rtScore = std::clamp ((est.estimatedRt60Sec - 0.16f) / 0.30f, 0.0f, 1.0f);
            est.confidence = std::clamp (avgR2 * (0.45f + 0.55f * countScore) * rtScore, 0.0f, 1.0f);
            est.isDryOrUncertain = (est.estimatedRt60Sec < 0.18f || est.confidence < 0.25f);

            std::ostringstream oss;
            oss << std::fixed << std::setprecision (2);
            if (est.isDryOrUncertain)
                oss << "Dry / uncertain (Est. RT60 " << est.estimatedRt60Sec << " s, conf "
                    << static_cast<int> (std::lround (est.confidence * 100.0f)) << "% - left unchanged)";
            else
                oss << "Room tail detected: Est. RT60 " << est.estimatedRt60Sec << " s (conf "
                    << static_cast<int> (std::lround (est.confidence * 100.0f)) << "%, "
                    << est.decaySegmentsFound << " decay fits)";
            est.summary = oss.str();
            return est;
        }
    }

    DecayEstimate estimateDecay (const std::vector<const float*>& channels,
                                 int numSamples,
                                 double sampleRate,
                                 int fromSample,
                                 int toSample,
                                 const std::atomic<bool>* cancel)
    {
        DecayEstimate empty;
        if (channels.empty() || numSamples <= 0 || sampleRate <= 0.0)
        {
            empty.summary = "No audio to analyze";
            return empty;
        }
        if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
        {
            empty.summary = "Cancelled";
            return empty;
        }

        const int s0 = std::clamp (fromSample, 0, numSamples);
        const int s1 = (toSample <= 0) ? numSamples : std::clamp (toSample, s0, numSamples);
        if (s1 - s0 < hopSize * 4)
        {
            empty.summary = "Selection too short - dry / uncertain";
            return empty;
        }

        int numFrames = 0;
        std::vector<float> power;
        computePowerSpectrogram (channels, numSamples, s0, s1, numFrames, power, cancel);
        if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
        {
            empty.summary = "Cancelled";
            return empty;
        }
        return estimateDecayFromPower (power, numFrames, sampleRate);
    }

    Report process (const std::vector<const float*>& inChannels,
                    const std::vector<float*>& outChannels,
                    int numSamples,
                    double sampleRate,
                    const Request& req,
                    const std::atomic<bool>* cancel)
    {
        Report report;

        if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
        {
            report.cancelled = true;
            report.error = "Room tail reduction cancelled.";
            return report;
        }

        if (inChannels.empty() || inChannels.size() != outChannels.size() || numSamples <= 0 || sampleRate <= 0.0)
        {
            report.error = "Invalid audio buffer or sample rate for Mr DeReverb.";
            return report;
        }

        const int nCh = static_cast<int> (inChannels.size());
        const int s0 = std::clamp (req.fromSample, 0, numSamples);
        const int s1 = (req.toSample <= 0) ? numSamples : std::clamp (req.toSample, s0, numSamples);
        if (s1 <= s0)
        {
            report.error = "Empty selection range for Mr DeReverb.";
            return report;
        }

        // Start with exact dry (or silence for removedOnly) so outside samples remain bit-identical.
        for (int ch = 0; ch < nCh; ++ch)
        {
            const float* src = inChannels[static_cast<size_t> (ch)];
            float* dst = outChannels[static_cast<size_t> (ch)];
            if (req.removedOnly)
                std::fill (dst, dst + numSamples, 0.0f);
            else if (dst != src)
                std::copy (src, src + numSamples, dst);
        }

        const float reduction = std::clamp (req.reduction, 0.0f, 1.0f);
        const float dryBlend  = std::clamp (req.dryBlend, 0.0f, 1.0f);

        int numFrames = 0;
        std::vector<float> power;
        computePowerSpectrogram (inChannels, numSamples, s0, s1, numFrames, power, cancel);
        if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
        {
            report.cancelled = true;
            report.error = "Room tail reduction cancelled.";
            return report;
        }

        report.estimate = estimateDecayFromPower (power, numFrames, sampleRate);
        report.framesProcessed = numFrames;

        // Apply manual RT60 override only if explicitly requested
        std::array<float, numBands> activeBandRt60 = report.estimate.bandRt60Sec;
        float certaintyScale = report.estimate.confidence;
        if (req.manualRt60Sec > 0.05f)
        {
            const float clampedRt = std::clamp (req.manualRt60Sec, 0.14f, 3.5f);
            activeBandRt60.fill (clampedRt);
            certaintyScale = 1.0f;
        }
        else if (report.estimate.isDryOrUncertain && ! req.forceOnUncertain)
        {
            certaintyScale = 0.0f; // Conservative default: leave dry/uncertain material untouched
        }
        else
        {
            // Smoothly ramp certainty from 0.25..0.75 into 0.35..1.0
            certaintyScale = std::clamp (0.35f + 0.65f * ((certaintyScale - 0.25f) / 0.50f), 0.0f, 1.0f);
            if (req.forceOnUncertain && certaintyScale < 0.7f)
            {
                certaintyScale = 0.85f;
                for (auto& rt : activeBandRt60)
                    if (rt < 0.18f) rt = 0.45f;
            }
        }

        const float effRed = reduction * (1.0f - dryBlend) * certaintyScale;
        report.effectiveReduction = effRed;

        if (effRed <= 1.0e-5f)
        {
            report.ok = true;
            return report;
        }

        const double hopSec = static_cast<double> (hopSize) / sampleRate;
        const auto edges = buildBandEdges (sampleRate);
        const int earlyDelayFrames = std::max (2, static_cast<int> (std::lround (0.028 / hopSec)));

        // Precompute broadband frame energy for post-syllable decay vs sustained vowel/consonant gating
        std::vector<float> frameEnergy (static_cast<size_t> (numFrames), 0.0f);
        for (int f = 0; f < numFrames; ++f)
        {
            const float* row = power.data() + static_cast<size_t> (f) * numBins;
            double e = 0.0;
            for (int k = 1; k < numBins; ++k)
                e += static_cast<double> (row[k]);
            frameEnergy[static_cast<size_t> (f)] = static_cast<float> (e);
        }

        // Per-bin decay factor alpha_k from estimated per-band RT60
        std::array<float, numBins> binAlpha {};
        for (int k = 0; k < numBins; ++k)
        {
            const int b = bandForBin (k, edges);
            const float rt60 = std::clamp (activeBandRt60[static_cast<size_t> (b)], 0.14f, 3.5f);
            // Power decays by 60 dB (factor 1e-6) over RT60 seconds -> exp(-2 * ln(1000) * hopSec / rt60)
            binAlpha[static_cast<size_t> (k)] = static_cast<float> (std::exp (-13.815510557964274 * hopSec / static_cast<double> (rt60)));
        }

        // Compute stereo-linked gain matrix G[f, k] with:
        //  1) Late-reverb PSD recursion driven by estimated RT60 (NOT stationary noise profile)
        //  2) Direct-sound, soft-consonant & held-vowel protection via post-syllable drop gate
        //  3) 2D frequency + temporal gain smoothing to eliminate metallic/hollow artifacts
        std::vector<float> gainMat (static_cast<size_t> (numFrames) * numBins, 1.0f);
        std::vector<float> latePsd (numBins, 0.0f);
        std::vector<float> prevGain (numBins, 1.0f);
        std::vector<float> rawGain (numBins, 1.0f);

        // Conservative gain floor: -18 dB at 100% reduction (musically transparent, never gated)
        const float minGainFloor = std::pow (10.0f, (-18.0f * effRed) / 20.0f);
        const float atkCoeff = static_cast<float> (std::exp (-hopSec / 0.014)); // fast attack when direct sound returns
        const float relCoeff = static_cast<float> (std::exp (-hopSec / 0.042)); // smooth release into tail

        float recentPeakEnergy = 0.0f;
        const float peakDecay = static_cast<float> (std::exp (-hopSec / std::clamp (report.estimate.estimatedRt60Sec > 0.15f ? report.estimate.estimatedRt60Sec * 0.75 : 0.45, 0.25, 1.2)));

        double tailGainSumDb = 0.0;
        int tailFrameCount = 0;

        for (int f = 0; f < numFrames; ++f)
        {
            if (cancel != nullptr && (f & 15) == 0 && cancel->load (std::memory_order_relaxed))
            {
                report.cancelled = true;
                report.error = "Room tail reduction cancelled.";
                return report;
            }

            const float curE = frameEnergy[static_cast<size_t> (f)];
            recentPeakEnergy = std::max (curE, recentPeakEnergy * peakDecay);

            // Detect whether this frame is in a post-syllable decay tail vs active direct sound / held vowel:
            // - Rising onset (curE > prevE * 1.15) -> direct/consonant attack (tailWeight -> 0)
            // - Steady held vowel (curE >= 0.62 * recentPeakEnergy) -> direct vowel (tailWeight -> 0)
            // - Decaying tail after syllable (curE < 0.55 * recentPeakEnergy) -> tailWeight ramps smoothly to 1
            const float prevE = (f > 0) ? frameEnergy[static_cast<size_t> (f - 1)] : curE;
            const float relLevel = recentPeakEnergy > 1.0e-12f ? (curE / recentPeakEnergy) : 1.0f;
            float tailWeight = 0.0f;
            if (curE <= prevE * 1.12f && relLevel < 0.65f)
                tailWeight = std::clamp ((0.65f - relLevel) / 0.45f, 0.0f, 1.0f);

            const float* curPow = power.data() + static_cast<size_t> (f) * numBins;
            const float* pastPow = (f >= earlyDelayFrames)
                                       ? (power.data() + static_cast<size_t> (f - earlyDelayFrames) * numBins)
                                       : nullptr;

            // Update late-reverb PSD estimate per bin
            for (int k = 0; k < numBins; ++k)
            {
                const float a = binAlpha[static_cast<size_t> (k)];
                float lp = a * latePsd[static_cast<size_t> (k)];
                if (pastPow != nullptr)
                {
                    // Exponential tail injected from direct energy earlyDelayFrames ago
                    const float injected = std::pow (a, static_cast<float> (earlyDelayFrames) * 0.5f) * pastPow[k];
                    lp = std::max (lp, injected);
                }
                latePsd[static_cast<size_t> (k)] = lp;

                // Wiener / spectral suppression gain scaled by post-syllable tailWeight & effRed
                const float pNow = curPow[k];
                const float revRatio = pNow > 1.0e-12f ? std::min (1.0f, lp / (pNow + 1.0e-12f)) : 0.0f;
                const float suppress = effRed * tailWeight * revRatio;
                const float g = std::max (minGainFloor, 1.0f - 0.96f * suppress);
                rawGain[static_cast<size_t> (k)] = std::clamp (g, minGainFloor, 1.0f);
            }

            // 5-bin triangular frequency smoothing to prevent metallic musical noise
            float* dstG = gainMat.data() + static_cast<size_t> (f) * numBins;
            double frameAvgGain = 0.0;
            for (int k = 0; k < numBins; ++k)
            {
                float num = 0.0f, wsum = 0.0f;
                for (int d = -2; d <= 2; ++d)
                {
                    const int kk = std::clamp (k + d, 0, numBins - 1);
                    const float wt = 3.0f - static_cast<float> (std::abs (d));
                    num += wt * rawGain[static_cast<size_t> (kk)];
                    wsum += wt;
                }
                const float freqSmooth = num / wsum;
                const float prev = prevGain[static_cast<size_t> (k)];
                const float coeff = (freqSmooth > prev) ? atkCoeff : relCoeff;
                const float gSmoothed = coeff * prev + (1.0f - coeff) * freqSmooth;
                prevGain[static_cast<size_t> (k)] = gSmoothed;
                dstG[k] = gSmoothed;
                frameAvgGain += static_cast<double> (gSmoothed);
            }

            if (tailWeight > 0.45f)
            {
                const double avgG = frameAvgGain / static_cast<double> (numBins);
                tailGainSumDb += -20.0 * std::log10 (std::max (1.0e-4, avgG));
                ++tailFrameCount;
            }
        }

        if (tailFrameCount > 0)
            report.avgTailAttenDb = static_cast<float> (tailGainSumDb / static_cast<double> (tailFrameCount));

        // Residual delta STFT OLA synthesis with exact COLA normalization (4x sqrt-Hann -> sum w^2 = 2.0)
        // Guarantees: processed + removed == dry (< 1e-5) and boundary selections stay click-free!
        const auto& win = sqrtHannWindow();
        const int startFramePos = s0 - fftSize / 2;
        const int fadeLen = std::min ({ 128, (s1 - s0) / 4, hopSize / 2 });

        std::vector<float> cpx (static_cast<size_t> (fftSize * 2), 0.0f);
        std::vector<double> deltaAccum (static_cast<size_t> (s1 - s0), 0.0);
        std::vector<double> winAccum   (static_cast<size_t> (s1 - s0), 0.0);

        // Precompute exact COLA weight denominator for every sample in [s0, s1)
        for (int f = 0; f < numFrames; ++f)
        {
            const int base = startFramePos + f * hopSize;
            for (int i = 0; i < fftSize; ++i)
            {
                const int pos = base + i;
                if (pos >= s0 && pos < s1)
                {
                    const double w = static_cast<double> (win[static_cast<size_t> (i)]);
                    winAccum[static_cast<size_t> (pos - s0)] += w * w;
                }
            }
        }

        float peakDelta = 0.0f;

        for (int ch = 0; ch < nCh; ++ch)
        {
            std::fill (deltaAccum.begin(), deltaAccum.end(), 0.0);
            const float* src = inChannels[static_cast<size_t> (ch)];
            float* dst = outChannels[static_cast<size_t> (ch)];

            for (int f = 0; f < numFrames; ++f)
            {
                if (cancel != nullptr && (f & 15) == 0 && cancel->load (std::memory_order_relaxed))
                {
                    report.cancelled = true;
                    report.error = "Room tail reduction cancelled.";
                    return report;
                }

                const int base = startFramePos + f * hopSize;
                for (int i = 0; i < fftSize; ++i)
                {
                    const int idx = reflectIndex (base + i, numSamples);
                    float v = src[idx];
                    if (! std::isfinite (v))
                        v = 0.0f;
                    cpx[static_cast<size_t> (2 * i)]     = v * win[static_cast<size_t> (i)];
                    cpx[static_cast<size_t> (2 * i + 1)] = 0.0f;
                }

                fftForward (cpx);

                const float* gRow = gainMat.data() + static_cast<size_t> (f) * numBins;
                // Residual delta multiplier:
                //   processed: out = dry + IFFT((g - 1) * X)
                //   removed:   out =       IFFT((1 - g) * X)
                // Notice: processed + removed == dry identically!
                for (int k = 0; k < numBins; ++k)
                {
                    const float mult = req.removedOnly ? (1.0f - gRow[k]) : (gRow[k] - 1.0f);
                    cpx[static_cast<size_t> (2 * k)]     *= mult;
                    cpx[static_cast<size_t> (2 * k + 1)] *= mult;
                    if (k > 0 && k < fftSize / 2)
                    {
                        const int mirror = fftSize - k;
                        cpx[static_cast<size_t> (2 * mirror)]     =  cpx[static_cast<size_t> (2 * k)];
                        cpx[static_cast<size_t> (2 * mirror + 1)] = -cpx[static_cast<size_t> (2 * k + 1)];
                    }
                }

                fftInverse (cpx);

                for (int i = 0; i < fftSize; ++i)
                {
                    const int pos = base + i;
                    if (pos >= s0 && pos < s1)
                        deltaAccum[static_cast<size_t> (pos - s0)] += static_cast<double> (cpx[static_cast<size_t> (2 * i)] * win[static_cast<size_t> (i)]);
                }
            }

            // Apply normalized delta over [s0, s1) with smooth selection-edge cosine crossfade
            // (Skip fade on true file boundaries 0 / numSamples so boundary selections have full effect!)
            const bool fadeStart = (s0 > 0 && fadeLen > 0);
            const bool fadeEnd   = (s1 < numSamples && fadeLen > 0);
            for (int pos = s0; pos < s1; ++pos)
            {
                const size_t rel = static_cast<size_t> (pos - s0);
                const double wDen = std::max (1.0e-9, winAccum[rel]);
                double delta = deltaAccum[rel] / wDen;

                if (fadeStart && (pos - s0) < fadeLen)
                {
                    const double u = static_cast<double> (pos - s0) / static_cast<double> (fadeLen);
                    delta *= 0.5 * (1.0 - std::cos (kPi * u));
                }
                if (fadeEnd && (s1 - 1 - pos) < fadeLen)
                {
                    const double u = static_cast<double> (s1 - 1 - pos) / static_cast<double> (fadeLen);
                    delta *= 0.5 * (1.0 - std::cos (kPi * u));
                }

                const float dryVal = std::isfinite (src[pos]) ? src[pos] : 0.0f;
                const float outVal = req.removedOnly
                                         ? static_cast<float> (delta)
                                         : static_cast<float> (static_cast<double> (dryVal) + delta);
                const float safeOut = std::isfinite (outVal) ? outVal : dryVal;
                dst[pos] = safeOut;
                peakDelta = std::max (peakDelta, std::abs (safeOut - (req.removedOnly ? 0.0f : dryVal)));
            }
        }

        report.peakDelta = peakDelta;
        report.ok = true;
        return report;
    }
}
