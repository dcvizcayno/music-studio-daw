#include <ms/dsp/MrVocalStudioAnalysis.h>
#include <ms/dsp/MrFabPi.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <numeric>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace ms::dsp::mrVocalStudio
{
    namespace
    {
        constexpr double kPi = std::numbers::pi;
        constexpr double kTwoPi = 2.0 * kPi;

        [[nodiscard]] inline float dbToLin (float db) noexcept
        {
            return std::pow (10.0f, db * 0.05f);
        }

        [[nodiscard]] inline float linToDb (float lin) noexcept
        {
            return 20.0f * std::log10 (std::max (lin, 1.0e-6f));
        }

        [[nodiscard]] inline float lerp (float a, float b, float t) noexcept
        {
            return a + (b - a) * std::clamp (t, 0.0f, 1.0f);
        }

        [[nodiscard]] inline float logLerpHz (float a, float b, float t) noexcept
        {
            const float ca = std::max (20.0f, a);
            const float cb = std::max (20.0f, b);
            return ca * std::pow (cb / ca, std::clamp (t, 0.0f, 1.0f));
        }

        // Goertzel magnitude squared at a single target frequency
        [[nodiscard]] float goertzelPower (const float* x, int n, double freqHz, double sr) noexcept
        {
            if (n <= 0 || freqHz <= 0.0 || freqHz >= sr * 0.495)
                return 0.0f;
            const double w = kTwoPi * freqHz / sr;
            const double coeff = 2.0 * std::cos (w);
            double s0 = 0.0, s1 = 0.0, s2 = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const double win = 0.5 * (1.0 - std::cos (kTwoPi * static_cast<double> (i) / static_cast<double> (n)));
                s0 = static_cast<double> (x[i]) * win + coeff * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            const double power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
            const double norm = static_cast<double> (n) * static_cast<double> (n) * 0.25;
            return static_cast<float> (std::max (0.0, power / std::max (1.0, norm)));
        }

        // Mix stereo/mono input to a bounded mono vector (max 15 seconds analyzed for speed)
        [[nodiscard]] std::vector<float> makeMono (const float* l, const float* r, int n, double sr)
        {
            const int cap = std::min (n, static_cast<int> (std::ceil (std::max (8000.0, sr) * 15.0)));
            std::vector<float> mono (static_cast<size_t> (std::max (0, cap)), 0.0f);
            for (int i = 0; i < cap; ++i)
            {
                const float a = (l != nullptr && std::isfinite (l[i])) ? l[i] : 0.0f;
                const float b = (r != nullptr && std::isfinite (r[i])) ? r[i] : a;
                mono[static_cast<size_t> (i)] = 0.5f * (a + b);
            }
            return mono;
        }

        // Compute 128-point log-spaced spectrum (matching Mr. Fab-pi analyzer points 20 Hz .. 20 kHz)
        void computeLogSpectrum128 (const std::vector<float>& mono, double sr, std::array<float, 128>& outDb)
        {
            outDb.fill (-120.0f);
            const int total = static_cast<int> (mono.size());
            if (total < 256)
                return;

            const int frameLen = std::min (1024, total);
            const int maxFrames = 16;
            const int step = std::max (frameLen / 2, (total - frameLen) / std::max (1, maxFrames - 1));
            std::array<double, 128> accum {};
            int activeFrames = 0;

            for (int pos = 0; pos + frameLen <= total && activeFrames < maxFrames; pos += step)
            {
                double e = 0.0;
                for (int i = 0; i < frameLen; ++i)
                    e += static_cast<double> (mono[static_cast<size_t> (pos + i)]) * mono[static_cast<size_t> (pos + i)];
                if (e / static_cast<double> (frameLen) < 1.0e-7)
                    continue;
                ++activeFrames;
                for (int p = 0; p < 128; ++p)
                {
                    const double f = mrFabPi::pointFrequency (p, 128);
                    if (f < sr * 0.48)
                        accum[static_cast<size_t> (p)] += static_cast<double> (goertzelPower (mono.data() + pos, frameLen, f, sr));
                }
            }

            if (activeFrames <= 0)
                return;
            for (int p = 0; p < 128; ++p)
            {
                const double avg = accum[static_cast<size_t> (p)] / static_cast<double> (activeFrames);
                outDb[static_cast<size_t> (p)] = static_cast<float> (10.0 * std::log10 (std::max (avg, 1.0e-12)));
            }
        }

        struct FramePitch
        {
            bool voiced = false;
            float freqHz = 0.0f;
            float midi = -1.0f;
            float confidence = 0.0f;
        };

        [[nodiscard]] FramePitch detectFramePitch (const float* frame, int len, double sr) noexcept
        {
            FramePitch fp;
            if (len < 256)
                return fp;
            const int minLag = std::max (20, static_cast<int> (sr / 1100.0));
            const int maxLag = std::min (len / 2, static_cast<int> (sr / 70.0));
            if (maxLag <= minLag)
                return fp;

            double energy = 0.0;
            for (int i = 0; i < len; ++i)
                energy += static_cast<double> (frame[i]) * frame[i];
            if (energy / static_cast<double> (len) < 1.0e-6)
                return fp;

            float bestCorr = 0.0f;
            int bestLag = 0;
            for (int lag = minLag; lag <= maxLag; lag += 2)
            {
                double num = 0.0, dA = 0.0, dB = 0.0;
                for (int i = 0; i < len - lag; i += 2)
                {
                    const double a = frame[i];
                    const double b = frame[i + lag];
                    num += a * b;
                    dA += a * a;
                    dB += b * b;
                }
                const float c = static_cast<float> (num / std::sqrt (std::max (1.0e-14, dA * dB)));
                if (c > bestCorr)
                {
                    bestCorr = c;
                    bestLag = lag;
                }
            }
            if (bestLag > 0 && bestCorr > 0.55f)
            {
                // Refine +/- 1
                int refLag = bestLag;
                float refCorr = bestCorr;
                for (int lag = std::max (minLag, bestLag - 1); lag <= std::min (maxLag, bestLag + 1); ++lag)
                {
                    double num = 0.0, dA = 0.0, dB = 0.0;
                    for (int i = 0; i < len - lag; ++i)
                    {
                        const double a = frame[i];
                        const double b = frame[i + lag];
                        num += a * b;
                        dA += a * a;
                        dB += b * b;
                    }
                    const float c = static_cast<float> (num / std::sqrt (std::max (1.0e-14, dA * dB)));
                    if (c > refCorr)
                    {
                        refCorr = c;
                        refLag = lag;
                    }
                }
                fp.voiced = true;
                fp.confidence = std::clamp (refCorr, 0.0f, 1.0f);
                fp.freqHz = static_cast<float> (sr / static_cast<double> (refLag));
                fp.midi = 69.0f + 12.0f * std::log2 (std::max (20.0f, fp.freqHz) / 440.0f);
            }
            return fp;
        }

        // Audio measurements shared by Analyze and Reference Match
        struct AudioMetrics
        {
            bool valid = false;
            float activeRmsDb = -120.0f;
            float peakDb = -120.0f;
            float crestDb = 0.0f;
            float dynSpreadDb = 0.0f;
            float sibilanceRatioDb = -30.0f;
            float sibilancePeakHz = 6800.0f;
            float sibilanceConfidence = 0.0f;
            float airLevelDb = -30.0f;
            float reverbTailSec = 0.0f;
            float reverbConfidence = 0.0f;
            float echoDelayMs = 0.0f;
            float echoStrength = 0.0f;
            float echoConfidence = 0.0f;
            std::array<float, 128> normSpecDb {};
        };

        [[nodiscard]] AudioMetrics measureAudioMetrics (const float* l, const float* r, int n, double sr)
        {
            AudioMetrics m;
            m.normSpecDb.fill (-120.0f);
            if (n < 512 || sr < 8000.0)
                return m;

            const auto mono = makeMono (l, r, n, sr);
            const int total = static_cast<int> (mono.size());

            float peak = 0.0f;
            for (float s : mono)
                peak = std::max (peak, std::abs (s));
            m.peakDb = linToDb (peak);
            if (m.peakDb < -55.0f)
                return m;

            // Frame-level RMS envelope (20 ms frames)
            const int hop = std::max (128, static_cast<int> (std::lround (sr * 0.020)));
            std::vector<float> frameDb;
            std::vector<float> frameLin;
            std::vector<float> activeDb;
            double activeSumSq = 0.0;
            int activeCount = 0;

            for (int pos = 0; pos + hop <= total; pos += hop)
            {
                double sq = 0.0;
                for (int i = 0; i < hop; ++i)
                {
                    const double s = mono[static_cast<size_t> (pos + i)];
                    sq += s * s;
                }
                const float rms = static_cast<float> (std::sqrt (sq / static_cast<double> (hop)));
                const float db = linToDb (rms);
                frameLin.push_back (rms);
                frameDb.push_back (db);
                if (db > -50.0f)
                {
                    activeDb.push_back (db);
                    activeSumSq += sq;
                    activeCount += hop;
                }
            }

            if (activeDb.empty() || activeCount < hop)
                return m;

            m.valid = true;
            m.activeRmsDb = linToDb (static_cast<float> (std::sqrt (activeSumSq / static_cast<double> (activeCount))));
            m.crestDb = std::max (0.0f, m.peakDb - m.activeRmsDb);

            std::sort (activeDb.begin(), activeDb.end());
            const float p10 = activeDb[static_cast<size_t> (static_cast<double> (activeDb.size() - 1) * 0.10)];
            const float p90 = activeDb[static_cast<size_t> (static_cast<double> (activeDb.size() - 1) * 0.90)];
            m.dynSpreadDb = std::max (0.0f, p90 - p10);

            // 128-point log spectrum, normalized to mid-band (300..3000 Hz) mean
            computeLogSpectrum128 (mono, sr, m.normSpecDb);
            double midSum = 0.0;
            int midCnt = 0;
            double airSum = 0.0;
            int airCnt = 0;
            for (int p = 0; p < 128; ++p)
            {
                const double f = mrFabPi::pointFrequency (p, 128);
                if (f >= 300.0 && f <= 3000.0) { midSum += m.normSpecDb[static_cast<size_t> (p)]; ++midCnt; }
                if (f >= 8000.0 && f <= 16000.0) { airSum += m.normSpecDb[static_cast<size_t> (p)]; ++airCnt; }
            }
            const float midMean = midCnt > 0 ? static_cast<float> (midSum / static_cast<double> (midCnt)) : -30.0f;
            for (float& v : m.normSpecDb)
                v -= midMean;
            m.airLevelDb = airCnt > 0 ? (static_cast<float> (airSum / static_cast<double> (airCnt)) - midMean) : -20.0f;

            // Sibilance scan across 4.2..11 kHz
            static constexpr float sibFreqs[8] { 4500.0f, 5200.0f, 6000.0f, 6800.0f, 7600.0f, 8500.0f, 9500.0f, 10800.0f };
            std::array<double, 8> sibPeakAccum {};
            double maxSibRatio = 0.0;
            int sibEvents = 0;
            const int sibFrame = std::min (512, total);
            for (int pos = 0; pos + sibFrame <= total; pos += sibFrame)
            {
                const float midP = goertzelPower (mono.data() + pos, sibFrame, 500.0, sr)
                                 + goertzelPower (mono.data() + pos, sibFrame, 1000.0, sr)
                                 + goertzelPower (mono.data() + pos, sibFrame, 1800.0, sr);
                double hiSum = 0.0;
                for (int k = 0; k < 8; ++k)
                {
                    const float p = goertzelPower (mono.data() + pos, sibFrame, sibFreqs[k], sr);
                    hiSum += static_cast<double> (p);
                    if (p > midP * 0.25f)
                        sibPeakAccum[static_cast<size_t> (k)] += static_cast<double> (p);
                }
                const double ratio = hiSum / std::max (1.0e-7, static_cast<double> (midP));
                if (hiSum > 1.0e-5 && ratio > 0.35)
                {
                    ++sibEvents;
                    maxSibRatio = std::max (maxSibRatio, ratio);
                }
            }
            int bestSibBin = 3;
            double bestSibVal = 0.0;
            for (int k = 0; k < 8; ++k)
            {
                if (sibPeakAccum[static_cast<size_t> (k)] > bestSibVal)
                {
                    bestSibVal = sibPeakAccum[static_cast<size_t> (k)];
                    bestSibBin = k;
                }
            }
            m.sibilancePeakHz = sibFreqs[bestSibBin];
            m.sibilanceRatioDb = static_cast<float> (10.0 * std::log10 (std::max (maxSibRatio, 1.0e-4)));
            m.sibilanceConfidence = sibEvents >= 2 ? std::clamp (static_cast<float> (sibEvents) / 8.0f, 0.25f, 0.95f) : 0.0f;

            // Reverb tail decay estimation in quiet-after-loud gaps
            if (frameDb.size() >= 12)
            {
                float bestTail = 0.0f;
                int tailSegments = 0;
                for (size_t i = 2; i + 8 < frameDb.size(); ++i)
                {
                    if (frameDb[i] > m.activeRmsDb - 3.0f && frameDb[i + 1] < frameDb[i] - 1.5f)
                    {
                        // Measure monotonic drop over next 6 frames (120 ms)
                        const float drop = frameDb[i] - frameDb[i + 6];
                        if (drop > 2.0f && drop < 45.0f)
                        {
                            const float rt60 = std::clamp (60.0f * (0.120f / drop), 0.10f, 4.5f);
                            bestTail += rt60;
                            ++tailSegments;
                        }
                    }
                }
                if (tailSegments > 0)
                {
                    m.reverbTailSec = bestTail / static_cast<float> (tailSegments);
                    m.reverbConfidence = std::clamp (static_cast<float> (tailSegments) / 6.0f, 0.2f, 0.85f);
                }
            }

            // Discrete echo detection via envelope autocorrelation (80..650 ms -> lags 4..32 at 20 ms hop)
            if (frameLin.size() >= 40)
            {
                double mean = 0.0;
                for (float v : frameLin) mean += v;
                mean /= static_cast<double> (frameLin.size());
                double var = 0.0;
                for (float v : frameLin) var += (v - mean) * (v - mean);

                if (var > 1.0e-7)
                {
                    float bestAc = 0.0f;
                    int bestLag = 0;
                    const int maxLag = std::min (32, static_cast<int> (frameLin.size()) / 2);
                    for (int lag = 4; lag <= maxLag; ++lag)
                    {
                        double num = 0.0;
                        for (size_t i = 0; i + static_cast<size_t> (lag) < frameLin.size(); ++i)
                            num += (frameLin[i] - mean) * (frameLin[i + static_cast<size_t> (lag)] - mean);
                        const float ac = static_cast<float> (num / var);
                        if (ac > bestAc)
                        {
                            bestAc = ac;
                            bestLag = lag;
                        }
                    }
                    if (bestLag >= 4 && bestAc > 0.38f)
                    {
                        m.echoDelayMs = static_cast<float> (bestLag) * 20.0f;
                        m.echoStrength = std::clamp (bestAc, 0.0f, 1.0f);
                        m.echoConfidence = std::clamp ((bestAc - 0.30f) * 1.6f, 0.0f, 0.90f);
                    }
                }
            }

            return m;
        }
    } // anonymous namespace

    // ==============================================================================================
    // VS-01..VS-07, VS-10 : Smart Vocal Analyze
    // ==============================================================================================
    VocalTakeAnalysis analyzeVocalTake (const float* left, const float* right, int numSamples,
                                        double sampleRate, const AnalyzeOptions& options,
                                        const std::atomic<bool>* cancel)
    {
        VocalTakeAnalysis res;
        if (left == nullptr || numSamples <= 0 || sampleRate < 8000.0)
        {
            res.rejectionReason = "No audio available to analyze.";
            return res;
        }
        res.durationSec = static_cast<double> (numSamples) / sampleRate;
        if (res.durationSec < 0.15)
        {
            res.rejectionReason = "Selection is too short (need at least 0.15 s of vocal audio).";
            return res;
        }

        const auto mono = makeMono (left, right, numSamples, sampleRate);
        const int total = static_cast<int> (mono.size());

        // Check clipping & silence
        int clippedSamples = 0;
        float peak = 0.0f;
        for (float s : mono)
        {
            const float a = std::abs (s);
            peak = std::max (peak, a);
            if (a >= 0.998f)
                ++clippedSamples;
        }
        res.peakDb = linToDb (peak);
        if (res.peakDb < -55.0f)
        {
            res.rejectionReason = "Input is silent or below -55 dBFS; select a voiced vocal passage.";
            return res;
        }
        if (static_cast<double> (clippedSamples) / static_cast<double> (total) > 0.10)
        {
            res.rejectionReason = "Input is heavily clipped (>10% full-scale samples); lower source clip gain first.";
            return res;
        }

        if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
        {
            res.cancelled = true;
            return res;
        }

        const auto metrics = measureAudioMetrics (left, right, numSamples, sampleRate);
        if (! metrics.valid)
        {
            res.rejectionReason = "Insufficient active vocal energy to calibrate.";
            return res;
        }

        res.activeRmsDb = metrics.activeRmsDb;
        res.crestDb = metrics.crestDb;

        // VS-02 Auto gain staging: target active RMS, respect clip gain & peak headroom (-1.5 dBFS), bounded [-12, +12] dB
        const float rawTrim = options.targetActiveRmsDb - res.activeRmsDb;
        const float maxSafeTrim = -1.5f - res.peakDb;
        res.proposedInputTrimDb = std::clamp (std::min (rawTrim, maxSafeTrim), -12.0f, 12.0f);
        if (options.existingLeadChainPresent)
            res.duplicateChainWarning = true;

        // VS-03 Voiced pitch range, register (Low/Mid/High), noise floor, breaths & plosives
        const int frameLen = std::min (1024, total);
        const int hop = std::max (256, frameLen / 2);
        std::vector<float> voicedMidis;
        std::vector<float> quietDb;
        int totalFrames = 0;
        int voicedFrames = 0;
        std::vector<float> movingRingFreqs;

        for (int pos = 0; pos + frameLen <= total; pos += hop)
        {
            if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
            {
                res.cancelled = true;
                return res;
            }
            ++totalFrames;
            double sq = 0.0;
            for (int i = 0; i < frameLen; ++i)
                sq += static_cast<double> (mono[static_cast<size_t> (pos + i)]) * mono[static_cast<size_t> (pos + i)];
            const float fDb = linToDb (static_cast<float> (std::sqrt (sq / static_cast<double> (frameLen))));
            if (fDb < -42.0f)
                quietDb.push_back (fDb);

            const auto fp = detectFramePitch (mono.data() + pos, frameLen, sampleRate);
            if (fp.voiced)
            {
                ++voicedFrames;
                voicedMidis.push_back (fp.midi);

                // Check for moving upper-mid resonance peak (1800..7500 Hz)
                static constexpr float ringHz[10] { 1800.0f, 2200.0f, 2600.0f, 3100.0f, 3600.0f, 4200.0f, 4900.0f, 5600.0f, 6400.0f, 7400.0f };
                float maxP = 0.0f, sumP = 0.0f;
                int maxIdx = 0;
                for (int k = 0; k < 10; ++k)
                {
                    const float p = goertzelPower (mono.data() + pos, frameLen, ringHz[k], sampleRate);
                    sumP += p;
                    if (p > maxP) { maxP = p; maxIdx = k; }
                }
                const float avgP = sumP / 10.0f;
                if (maxP > 1.0e-5f && maxP > avgP * 4.5f)
                    movingRingFreqs.push_back (ringHz[maxIdx]);
            }
            else if (fDb > -48.0f && fDb < -18.0f)
            {
                // Breath vs plosive check
                const float loP = goertzelPower (mono.data() + pos, frameLen, 90.0, sampleRate)
                                + goertzelPower (mono.data() + pos, frameLen, 130.0, sampleRate);
                const float hiP = goertzelPower (mono.data() + pos, frameLen, 5000.0, sampleRate)
                                + goertzelPower (mono.data() + pos, frameLen, 7500.0, sampleRate);
                const float midP = goertzelPower (mono.data() + pos, frameLen, 700.0, sampleRate);
                if (hiP > midP * 1.4f && hiP > 1.0e-6f)
                    ++res.breathEventCount;
                else if (loP > midP * 4.0f && loP > 1.0e-5f)
                    ++res.plosiveEventCount;
            }
        }

        res.voicedRatio = totalFrames > 0 ? (static_cast<float> (voicedFrames) / static_cast<float> (totalFrames)) : 0.0f;
        if (! quietDb.empty())
        {
            std::sort (quietDb.begin(), quietDb.end());
            res.noiseFloorDb = quietDb[quietDb.size() / 2];
        }

        if (! voicedMidis.empty())
        {
            std::sort (voicedMidis.begin(), voicedMidis.end());
            res.voicedLowMidi    = voicedMidis[static_cast<size_t> (static_cast<double> (voicedMidis.size() - 1) * 0.10)];
            res.voicedMedianMidi = voicedMidis[voicedMidis.size() / 2];
            res.voicedHighMidi   = voicedMidis[static_cast<size_t> (static_cast<double> (voicedMidis.size() - 1) * 0.90)];
            if (res.voicedMedianMidi < 55.0f)       res.suggestedRegister = 1; // Low
            else if (res.voicedMedianMidi <= 67.0f) res.suggestedRegister = 2; // Mid
            else                                    res.suggestedRegister = 3; // High
            res.registerConfidence = std::clamp (res.voicedRatio * 1.25f, 0.2f, 0.98f);
        }

        // Spectral balance descriptors (proximity & brightness)
        double lowMidSum = 0.0, hiSum = 0.0;
        int lowMidCnt = 0, hiCnt = 0;
        for (int p = 0; p < 128; ++p)
        {
            const double f = mrFabPi::pointFrequency (p, 128);
            if (f >= 120.0 && f <= 300.0) { lowMidSum += metrics.normSpecDb[static_cast<size_t> (p)]; ++lowMidCnt; }
            if (f >= 4000.0 && f <= 12000.0) { hiSum += metrics.normSpecDb[static_cast<size_t> (p)]; ++hiCnt; }
        }
        res.proximityDb  = lowMidCnt > 0 ? static_cast<float> (lowMidSum / static_cast<double> (lowMidCnt)) : 0.0f;
        res.brightnessDb = hiCnt > 0 ? static_cast<float> (hiSum / static_cast<double> (hiCnt)) : 0.0f;

        // VS-06 Sibilance Calibration
        res.sibilanceFreqHz = metrics.sibilancePeakHz;
        res.sibilanceConfidence = metrics.sibilanceConfidence;
        res.sibilanceDetected = (metrics.sibilanceConfidence >= 0.25f && metrics.sibilanceRatioDb > -5.0f);
        if (res.sibilanceDetected)
        {
            res.proposedDeEsserThreshDb = std::clamp (-24.0f - std::max (0.0f, metrics.sibilanceRatioDb) * 0.6f, -38.0f, -18.0f);
            res.proposedDeEsserRangeDb  = std::clamp (-3.0f - std::max (0.0f, metrics.sibilanceRatioDb) * 0.25f, -7.0f, -2.0f);
            res.suggestedDeEsser = std::clamp (25.0f + std::max (0.0f, metrics.sibilanceRatioDb) * 3.0f, 15.0f, 65.0f);
        }

        // VS-07 Corrective Auto EQ: 0..5 narrow persistent excess cuts + at most 1 broad fill
        std::array<float, 128> smoothEnv {};
        for (int p = 0; p < 128; ++p)
        {
            float sum = 0.0f;
            int cnt = 0;
            for (int d = -8; d <= 8; ++d)
            {
                const int idx = std::clamp (p + d, 0, 127);
                sum += metrics.normSpecDb[static_cast<size_t> (idx)];
                ++cnt;
            }
            smoothEnv[static_cast<size_t> (p)] = sum / static_cast<float> (cnt);
        }

        struct CandidatePeak { int bin; float excessDb; float freqHz; };
        std::vector<CandidatePeak> peaks;
        for (int p = 18; p < 114; ++p)
        {
            const float f = static_cast<float> (mrFabPi::pointFrequency (p, 128));
            if (f < 140.0f || f > 9500.0f)
                continue;
            const float val = metrics.normSpecDb[static_cast<size_t> (p)];
            const float excess = val - smoothEnv[static_cast<size_t> (p)];
            // Local maximum exceeding smoothed envelope by > 5.5 dB
            if (excess > 5.5f
                && val >= metrics.normSpecDb[static_cast<size_t> (p - 1)]
                && val >= metrics.normSpecDb[static_cast<size_t> (p + 1)])
            {
                // Skip fundamental frequency of voiced melody so we don't notch the sung pitch
                if (res.voicedMedianMidi > 0.0f)
                {
                    const float f0 = 440.0f * std::pow (2.0f, (res.voicedMedianMidi - 69.0f) / 12.0f);
                    if (std::abs (std::log2 (f / std::max (40.0f, f0))) < 0.25f)
                        continue;
                }
                peaks.push_back ({ p, excess, f });
            }
        }
        std::sort (peaks.begin(), peaks.end(), [] (const auto& a, const auto& b) { return a.excessDb > b.excessDb; });

        int cutIndex = 0;
        for (const auto& pk : peaks)
        {
            if (cutIndex >= 5)
                break;
            // Merge / skip adjacent peaks within 0.35 octaves
            bool tooClose = false;
            for (const auto& existing : res.correctiveCuts)
                if (std::abs (std::log2 (pk.freqHz / existing.freqHz)) < 0.35f)
                    tooClose = true;
            if (tooClose)
                continue;

            ++cutIndex;
            CorrectiveBandProposal band;
            band.ownerId = "vs_auto_cut_" + std::to_string (cutIndex);
            band.freqHz = pk.freqHz;
            band.gainDb = -std::clamp ((pk.excessDb - 3.0f) * 0.45f, 1.5f, 5.5f);
            band.q = 4.2f;
            band.dynamicRangeDb = band.gainDb * 0.6f;
            band.isBroadFill = false;
            band.reason = pk.freqHz < 500.0f ? "Persistent low-mid boxiness"
                        : pk.freqHz < 2000.0f ? "Persistent nasal resonance"
                                              : "Persistent upper-mid edge";
            res.correctiveCuts.push_back (std::move (band));
        }

        // Optional at most 1 broad fill when upper-mid air/clarity is notably recessed
        if (res.brightnessDb < -18.0f && res.voicedRatio > 0.20f)
        {
            CorrectiveBandProposal fill;
            fill.ownerId = "vs_auto_fill_1";
            fill.freqHz = 4200.0f;
            fill.gainDb = std::clamp ((-14.0f - res.brightnessDb) * 0.25f, 1.0f, 2.5f);
            fill.q = 0.85f;
            fill.isBroadFill = true;
            fill.reason = "Broad vocal presence fill for recessed upper mids";
            res.broadFill = fill;
        }

        // Section 4.1 Moving resonance detection routed to Mr. Soother (unchecked by default!)
        if (movingRingFreqs.size() >= 3)
        {
            auto [minIt, maxIt] = std::minmax_element (movingRingFreqs.begin(), movingRingFreqs.end());
            const float spread = (*maxIt) / std::max (1.0f, *minIt);
            if (spread > 1.15f)
            {
                res.movingResonanceDetected = true;
                std::sort (movingRingFreqs.begin(), movingRingFreqs.end());
                res.movingResonanceFreqHz = movingRingFreqs[movingRingFreqs.size() / 2];
                res.movingResonanceConfidence = std::clamp (static_cast<float> (movingRingFreqs.size()) / 10.0f, 0.35f, 0.90f);
                res.proposeSootherEnabled = false; // MUST start unchecked by default!
                res.sootherCandidateDepth = 36.0f;
                res.sootherCandidateMaxCutDb = 3.5f;
            }
        }
        if (options.vocalsBusSootherActive)
            res.sootherConflictNotice = "Vocals bus already has an active Mr. Soother instance: keep existing, adjust child, or skip to avoid double cutting.";
        else if (options.vocalsBusSootherBypassed)
            res.sootherConflictNotice = "Vocals bus has an optional bypassed Mr. Soother hook (no audible effect while bypassed).";

        res.proposeVocalRider = (metrics.dynSpreadDb > 11.0f);
        res.proposeBreathControl = (res.breathEventCount >= 3);
        res.proposedBreathAttenDb = res.proposeBreathControl ? 6.0f : 0.0f;

        res.suggestedWarmth   = res.proximityDb < -8.0f ? 28.0f : 12.0f;
        res.suggestedPresence = res.brightnessDb < -12.0f ? 32.0f : 15.0f;
        res.suggestedAir      = metrics.airLevelDb < -18.0f ? 26.0f : 10.0f;
        res.suggestedComp     = std::clamp ((metrics.dynSpreadDb - 4.0f) * 3.5f, 15.0f, 55.0f);
        res.valid = true;
        return res;
    }

    RackState buildAnalysisBlendedState (const RackState& baseline,
                                         const std::array<float, paramCount>& baselineOuter,
                                         const VocalTakeAnalysis& analysis,
                                         float analyzerMix01,
                                         const AnalysisApplySelection& selection,
                                         std::array<float, paramCount>& outOuter)
    {
        const float mix = std::clamp (analyzerMix01, 0.0f, 1.0f);
        outOuter = baselineOuter;
        outOuter[analyzerMixIndex] = mix * 100.0f;
        if (! analysis.valid || mix <= 1.0e-5f)
            return baseline;

        RackState next = baseline;

        if (selection.applyTrim)
            outOuter[inputTrimDbIndex] = lerp (baselineOuter[inputTrimDbIndex], analysis.proposedInputTrimDb, mix);

        if (selection.applyMacros)
        {
            outOuter[macroWarmthIndex]   = lerp (baselineOuter[macroWarmthIndex],   analysis.suggestedWarmth,   mix);
            outOuter[macroPresenceIndex] = lerp (baselineOuter[macroPresenceIndex], analysis.suggestedPresence, mix);
            outOuter[macroAirIndex]      = lerp (baselineOuter[macroAirIndex],      analysis.suggestedAir,      mix);
            outOuter[macroCompIndex]     = lerp (baselineOuter[macroCompIndex],     analysis.suggestedComp,     mix);
            outOuter[macroDeEsserIndex]  = lerp (baselineOuter[macroDeEsserIndex],  analysis.suggestedDeEsser,  mix);
        }

        if (selection.applyBreath && analysis.proposeBreathControl)
            outOuter[breathAttenDbIndex] = lerp (baselineOuter[breathAttenDbIndex], analysis.proposedBreathAttenDb, mix);

        for (auto& c : next.children)
        {
            if (c.locked)
                continue;

            if (selection.applyAutoEq && c.effectType == "studioEq" && (! analysis.correctiveCuts.empty() || analysis.broadFill))
            {
                if (mix > 0.05f)
                    c.bypassed = false;
                // Write up to 5 corrective cuts into studioEq bands 2..6 (f2..f6, g2..g6, q2..q6)
                for (size_t i = 0; i < analysis.correctiveCuts.size() && i < 5; ++i)
                {
                    const int b = static_cast<int> (i) + 2;
                    const std::string fk = "f" + std::to_string (b);
                    const std::string gk = "g" + std::to_string (b);
                    const std::string qk = "q" + std::to_string (b);
                    const float baseF = c.params.count (fk) ? c.params[fk] : analysis.correctiveCuts[i].freqHz;
                    const float baseG = c.params.count (gk) ? c.params[gk] : 0.0f;
                    const float baseQ = c.params.count (qk) ? c.params[qk] : 1.0f;
                    c.params[fk] = logLerpHz (baseF, analysis.correctiveCuts[i].freqHz, mix);
                    c.params[gk] = lerp (baseG, analysis.correctiveCuts[i].gainDb, mix);
                    c.params[qk] = lerp (baseQ, analysis.correctiveCuts[i].q, mix);
                }
                if (analysis.broadFill)
                {
                    const float baseF = c.params.count ("f7") ? c.params["f7"] : analysis.broadFill->freqHz;
                    const float baseG = c.params.count ("g7") ? c.params["g7"] : 0.0f;
                    c.params["f7"] = logLerpHz (baseF, analysis.broadFill->freqHz, mix);
                    c.params["g7"] = lerp (baseG, analysis.broadFill->gainDb, mix);
                }
            }
            else if (selection.applyDeEsser && c.effectType == "deEsser" && analysis.sibilanceDetected)
            {
                if (mix > 0.05f)
                    c.bypassed = false;
                const float baseF = c.params.count ("freq") ? c.params["freq"] : 6500.0f;
                const float baseT = c.params.count ("threshold") ? c.params["threshold"] : -24.0f;
                const float baseR = c.params.count ("range") ? c.params["range"] : -4.0f;
                c.params["freq"]      = logLerpHz (baseF, analysis.sibilanceFreqHz, mix);
                c.params["threshold"] = lerp (baseT, analysis.proposedDeEsserThreshDb, mix);
                c.params["range"]     = lerp (baseR, analysis.proposedDeEsserRangeDb, mix);
            }
            else if (selection.applySoother && c.effectType == "mrSoother" && analysis.movingResonanceDetected)
            {
                if (mix > 0.05f)
                    c.bypassed = false;
                const float baseD = c.params.count ("depth") ? c.params["depth"] : 0.0f;
                c.params["depth"] = lerp (baseD, analysis.sootherCandidateDepth, mix);
                c.params["maxCutDb"] = lerp (c.params.count ("maxCutDb") ? c.params["maxCutDb"] : 4.0f,
                                             analysis.sootherCandidateMaxCutDb, mix);
            }
        }
        return next;
    }

    // ==============================================================================================
    // VS-13 : Smart Key Finder (Chroma Krumhansl-Schmuckler)
    // ==============================================================================================
    AudioKeyAnalysis detectAudioKey (const float* left, const float* right, int numSamples,
                                     double sampleRate, const std::atomic<bool>* cancel)
    {
        AudioKeyAnalysis res;
        if (left == nullptr || numSamples < 1024 || sampleRate < 8000.0)
        {
            res.silent = true;
            res.notice = "No audio available for key analysis.";
            return res;
        }

        const auto mono = makeMono (left, right, numSamples, sampleRate);
        const int total = static_cast<int> (mono.size());

        float peak = 0.0f;
        for (float s : mono)
            peak = std::max (peak, std::abs (s));
        if (linToDb (peak) < -52.0f)
        {
            res.silent = true;
            res.notice = "Input is silent; cannot detect musical key.";
            return res;
        }

        // Accumulate 12 pitch-class chroma energies with high-resolution windowing (separates semitones cleanly)
        std::array<double, 12> chroma {};
        const int frameLen = std::min (16384, total);
        const int maxFrames = 6;
        const int step = std::max (frameLen / 2, (total - frameLen) / std::max (1, maxFrames - 1));
        const int minMidi = (frameLen >= 8192) ? 36 : 48;

        int framesProcessed = 0;
        for (int pos = 0; pos + frameLen <= total && framesProcessed < maxFrames; pos += step)
        {
            if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
                return res;
            ++framesProcessed;
            for (int midi = minMidi; midi < 92; ++midi)
            {
                const double f = 440.0 * std::pow (2.0, static_cast<double> (midi - 69) / 12.0);
                if (f >= sampleRate * 0.45)
                    continue;
                const double octW = (midi >= 48 && midi <= 79) ? 1.0 : 0.45;
                chroma[static_cast<size_t> (midi % 12)] += octW * static_cast<double> (goertzelPower (mono.data() + pos, frameLen, f, sampleRate));
            }
        }

        double sum = 0.0, maxVal = 0.0, minVal = 1.0e30;
        for (double v : chroma)
        {
            sum += v;
            maxVal = std::max (maxVal, v);
            minVal = std::min (minVal, v);
        }
        if (sum <= 1.0e-10)
        {
            res.silent = true;
            res.notice = "No pitched harmonic energy found.";
            return res;
        }

        // Spectral flatness across chroma bins flags noise / unpitched percussion
        double logSum = 0.0;
        for (double v : chroma)
            logSum += std::log (std::max (v, 1.0e-12));
        const double geomMean = std::exp (logSum / 12.0);
        const double arithMean = sum / 12.0;
        const double flatness = geomMean / std::max (arithMean, 1.0e-12);
        if (flatness > 0.78)
        {
            res.percussiveOrNoise = true;
            res.ambiguous = true;
            res.notice = "Signal appears percussive or noisy with weak pitch content.";
            return res;
        }

        // Normalize chroma
        for (double& v : chroma)
            v /= sum;

        // Krumhansl-Schmuckler major & minor tonal hierarchy profiles
        static constexpr double ksMajor[12] { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
        static constexpr double ksMinor[12] { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };
        static constexpr const char* noteNames[12] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

        auto correlate = [&] (int tonic, const double (&profile)[12]) -> double
        {
            double meanX = 0.0, meanY = 0.0;
            for (int i = 0; i < 12; ++i)
            {
                meanX += chroma[static_cast<size_t> ((i + tonic) % 12)];
                meanY += profile[i];
            }
            meanX /= 12.0;
            meanY /= 12.0;
            double num = 0.0, dx = 0.0, dy = 0.0;
            for (int i = 0; i < 12; ++i)
            {
                const double x = chroma[static_cast<size_t> ((i + tonic) % 12)] - meanX;
                const double y = profile[i] - meanY;
                num += x * y;
                dx += x * x;
                dy += y * y;
            }
            return num / std::sqrt (std::max (1.0e-14, dx * dy));
        };

        struct Scored { int tonic; int scaleIdx; double corr; };
        std::vector<Scored> all;
        all.reserve (24);
        for (int t = 0; t < 12; ++t)
        {
            all.push_back ({ t, 1, correlate (t, ksMajor) });
            all.push_back ({ t, 2, correlate (t, ksMinor) });
        }
        std::sort (all.begin(), all.end(), [] (const auto& a, const auto& b) { return a.corr > b.corr; });

        const int bestTonic = all[0].tonic;
        const int bestScale = all[0].scaleIdx;
        const int relTonic = (bestScale == 1) ? ((bestTonic + 9) % 12) : ((bestTonic + 3) % 12);
        const int relScale = (bestScale == 1) ? 2 : 1;

        for (size_t i = 0; i < std::min<size_t> (4, all.size()); ++i)
        {
            KeyCandidate kc;
            kc.tonic = all[i].tonic;
            kc.scaleIndex = all[i].scaleIdx;
            kc.name = std::string (noteNames[kc.tonic]) + (kc.scaleIndex == 1 ? " Major" : " Minor");
            kc.confidence = static_cast<float> (std::clamp ((all[i].corr + 0.15) / 1.10, 0.0, 0.99));
            kc.isRelativeAlternative = (kc.tonic == relTonic && kc.scaleIndex == relScale);
            res.candidates.push_back (std::move (kc));
        }

        // Ensure relative major/minor alternative is always listed
        const bool hasRel = std::any_of (res.candidates.begin(), res.candidates.end(),
                                         [] (const auto& c) { return c.isRelativeAlternative; });
        if (! hasRel)
        {
            for (const auto& s : all)
                if (s.tonic == relTonic && s.scaleIdx == relScale)
                {
                    KeyCandidate kc;
                    kc.tonic = s.tonic;
                    kc.scaleIndex = s.scaleIdx;
                    kc.name = std::string (noteNames[kc.tonic]) + (kc.scaleIndex == 1 ? " Major" : " Minor");
                    kc.confidence = static_cast<float> (std::clamp ((s.corr + 0.15) / 1.10, 0.0, 0.99));
                    kc.isRelativeAlternative = true;
                    res.candidates.push_back (std::move (kc));
                    break;
                }
        }

        const double margin = all[0].corr - all[1].corr;
        res.valid = (all[0].corr > 0.35);
        res.ambiguous = (! res.valid || margin < 0.04);
        if (! res.valid)
            res.notice = "Low-confidence pitch distribution; confirm key manually.";
        else if (res.ambiguous)
            res.notice = "Close match with relative or neighboring key; verify before updating Song Info.";
        return res;
    }

    // ==============================================================================================
    // VS-08, VS-09 : Full-Chain Reference Match
    // ==============================================================================================
    const char* matchVerdictLabel (MatchVerdict v) noexcept
    {
        switch (v)
        {
            case MatchVerdict::matched:              return "Matched";
            case MatchVerdict::closer:               return "Closer";
            case MatchVerdict::further:              return "Further";
            case MatchVerdict::noChange:             return "No change";
            case MatchVerdict::insufficientEvidence: return "Insufficient evidence";
        }
        return "No change";
    }

    namespace
    {
        void renderDetachedRack (const RackState& state, const std::array<float, paramCount>& outer,
                                 const float* inL, const float* inR, int numSamples, double sr,
                                 std::vector<float>& outL, std::vector<float>& outR)
        {
            const int n = std::min (numSamples, static_cast<int> (std::ceil (sr * 6.0)));
            outL.assign (static_cast<size_t> (n), 0.0f);
            outR.assign (static_cast<size_t> (n), 0.0f);
            for (int i = 0; i < n; ++i)
            {
                outL[static_cast<size_t> (i)] = inL[i];
                outR[static_cast<size_t> (i)] = inR != nullptr ? inR[i] : inL[i];
            }

            auto fx = create();
            constexpr int block = 256;
            fx->prepare (sr, block);
            for (int i = 0; i < paramCount; ++i)
                fx->setParam (i, outer[static_cast<size_t> (i)]);
            (void) applyRackState (*fx, state);

            for (int pos = 0; pos < n; pos += block)
            {
                const int b = std::min (block, n - pos);
                fx->process (outL.data() + pos, outR.data() + pos, b, nullptr, nullptr, 120.0);
            }
        }

        [[nodiscard]] float spectralDistanceDb (const std::array<float, 128>& a, const std::array<float, 128>& b) noexcept
        {
            double sum = 0.0;
            int cnt = 0;
            for (int p = 14; p < 120; ++p)
            {
                sum += std::abs (static_cast<double> (a[static_cast<size_t> (p)] - b[static_cast<size_t> (p)]));
                ++cnt;
            }
            return cnt > 0 ? static_cast<float> (sum / static_cast<double> (cnt)) : 0.0f;
        }
    }

    ReferenceMatchReport computeReferenceMatch (
        const float* userL, const float* userR, int userSamples,
        const float* refL, const float* refR, int refSamples,
        double sampleRate,
        const RackState& baselineState,
        const std::array<float, paramCount>& baselineOuter,
        const ReferenceMatchOptions& options,
        const std::atomic<bool>* cancel)
    {
        ReferenceMatchReport rep;
        rep.restoreState = baselineState;
        rep.restoreOuter = baselineOuter;
        rep.proposedState = baselineState;
        rep.proposedOuter = baselineOuter;

        if (userL == nullptr || refL == nullptr || userSamples < 512 || refSamples < 512 || sampleRate < 8000.0)
        {
            rep.notice = "Need valid audio for both vocal take and reference.";
            return rep;
        }

        const float strength = std::clamp (options.matchStrength01, 0.0f, 1.0f);
        const auto refM = measureAudioMetrics (refL, refR, refSamples, sampleRate);
        if (! refM.valid)
        {
            rep.notice = "Reference audio is silent or too short.";
            return rep;
        }

        // Measure current baseline render through detached rack (includes any active Mr. Soother!)
        std::vector<float> baseL, baseR;
        renderDetachedRack (baselineState, baselineOuter, userL, userR, userSamples, sampleRate, baseL, baseR);
        const auto baseM = measureAudioMetrics (baseL.data(), baseR.data(), static_cast<int> (baseL.size()), sampleRate);
        if (! baseM.valid)
        {
            rep.notice = "User vocal take is silent or too short.";
            return rep;
        }

        if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
        {
            rep.cancelled = true;
            return rep;
        }

        rep.loudnessDiffLu = refM.activeRmsDb - baseM.activeRmsDb;
        const float toneDistBefore = spectralDistanceDb (baseM.normSpecDb, refM.normSpecDb);
        const float dynDistBefore  = std::abs (baseM.dynSpreadDb - refM.dynSpreadDb) + 0.5f * std::abs (baseM.crestDb - refM.crestDb);
        const float sibDistBefore  = std::abs (baseM.sibilanceRatioDb - refM.sibilanceRatioDb);
        const float revDistBefore  = std::abs (baseM.reverbTailSec - refM.reverbTailSec);
        const float echoDistBefore = std::abs (baseM.echoDelayMs - refM.echoDelayMs);

        // Identical source guard: require zero change when already matched
        if (toneDistBefore < 0.35f && dynDistBefore < 0.45f && sibDistBefore < 0.8f && std::abs (rep.loudnessDiffLu) < 0.5f)
        {
            rep.valid = true;
            rep.notice = "Take already closely matches reference; no changes proposed.";
            rep.howClose.push_back ({ "Tonal Balance", toneDistBefore, toneDistBefore, 0.95f, MatchVerdict::noChange, "Already matched" });
            rep.howClose.push_back ({ "Dynamics",      dynDistBefore,  dynDistBefore,  0.90f, MatchVerdict::noChange, "Already matched" });
            rep.howClose.push_back ({ "Sibilance",     sibDistBefore,  sibDistBefore,  0.80f, MatchVerdict::noChange, "Already matched" });
            rep.howClose.push_back ({ "Reverb Tail",   revDistBefore,  revDistBefore,  refM.reverbConfidence, MatchVerdict::noChange, "No tail change needed" });
            rep.howClose.push_back ({ "Echo Timing",   echoDistBefore, echoDistBefore, refM.echoConfidence,   MatchVerdict::noChange, "No echo change needed" });
            return rep;
        }

        // Build candidate proposal (holding mrSoother unchanged unless explicitly opted in!)
        RackState candState = baselineState;
        std::array<float, paramCount> candOuter = baselineOuter;
        candOuter[matchStrengthIndex] = strength * 100.0f;

        // 1. Tone: reuse Mr. Fab-pi EQ match band fitting!
        if (options.includeTone && toneDistBefore >= 0.8f)
        {
            const auto matchBands = mrFabPi::computeEqMatchBandsLog (baseM.normSpecDb.data(), refM.normSpecDb.data(), 128, 5);
            for (auto& c : candState.children)
            {
                if (c.effectType == "studioEq" && ! c.locked && ! matchBands.empty())
                {
                    c.bypassed = false;
                    for (size_t i = 0; i < matchBands.size() && i < 5; ++i)
                    {
                        const int b = static_cast<int> (i) + 2;
                        const std::string fk = "f" + std::to_string (b);
                        const std::string gk = "g" + std::to_string (b);
                        const std::string qk = "q" + std::to_string (b);
                        const float beforeG = c.params.count (gk) ? c.params[gk] : 0.0f;
                        const float targetG = std::clamp (static_cast<float> (matchBands[i].gainDb) * 0.75f, -7.0f, 7.0f);
                        const float nextG = lerp (beforeG, targetG, strength);
                        c.params[fk] = static_cast<float> (matchBands[i].freqHz);
                        c.params[gk] = nextG;
                        c.params[qk] = std::clamp (static_cast<float> (matchBands[i].q), 0.5f, 4.0f);

                        rep.whatChanges.push_back ({
                            "tone_b" + std::to_string (b), "Tone",
                            "EQ Band " + std::to_string (b) + " (" + std::to_string (static_cast<int> (matchBands[i].freqHz)) + " Hz)",
                            beforeG, nextG, "dB", true
                        });
                    }
                    break;
                }
            }
        }

        // 2. Dynamics: propose FET compression when reference is noticeably more controlled
        if (options.includeDynamics && (baseM.dynSpreadDb - refM.dynSpreadDb) > 1.2f)
        {
            for (auto& c : candState.children)
            {
                if (c.effectType == "fetCompressor" && ! c.locked)
                {
                    c.bypassed = false;
                    const float beforeIn = c.params.count ("input") ? c.params["input"] : 0.0f;
                    const float addDrive = std::clamp ((baseM.dynSpreadDb - refM.dynSpreadDb) * 1.4f, 2.0f, 12.0f);
                    const float nextIn = lerp (beforeIn, std::clamp (beforeIn + addDrive, -12.0f, 18.0f), strength);
                    c.params["input"] = nextIn;
                    rep.whatChanges.push_back ({ "dyn_fet_in", "Dynamics", "Mr FET Input", beforeIn, nextIn, "dB", true });
                    break;
                }
            }
        }

        // 3. Sibilance: propose de-esser when reference has noticeably less sibilance
        const bool hasSibEvidence = (baseM.sibilanceConfidence >= 0.25f || refM.sibilanceConfidence >= 0.25f);
        if (options.includeSibilance && hasSibEvidence && (baseM.sibilanceRatioDb - refM.sibilanceRatioDb) > 2.0f)
        {
            for (auto& c : candState.children)
            {
                if (c.effectType == "deEsser" && ! c.locked)
                {
                    c.bypassed = false;
                    const float beforeT = c.params.count ("threshold") ? c.params["threshold"] : -24.0f;
                    const float nextT = lerp (beforeT, std::clamp (beforeT - 6.0f, -38.0f, -12.0f), strength);
                    c.params["freq"] = baseM.sibilancePeakHz;
                    c.params["threshold"] = nextT;
                    rep.whatChanges.push_back ({ "sib_thresh", "Sibilance", "De-esser Threshold", beforeT, nextT, "dB", true });
                    break;
                }
            }
        }

        // 4. Reverb: propose Space reverb only when reference shows clear tail evidence
        const bool hasRevEvidence = (refM.reverbConfidence >= 0.35f && refM.reverbTailSec > 0.30f);
        if (options.includeReverb && hasRevEvidence && (refM.reverbTailSec - baseM.reverbTailSec) > 0.20f)
        {
            for (auto& c : candState.children)
            {
                if (c.effectType == "spaceReverb" && ! c.locked)
                {
                    c.bypassed = false;
                    const float beforeMix = c.params.count ("mix") ? c.params["mix"] : 0.0f;
                    const float nextMix = lerp (beforeMix, std::clamp (0.14f + refM.reverbTailSec * 0.08f, 0.08f, 0.32f), strength);
                    c.params["mix"] = nextMix;
                    c.params["decay"] = std::clamp (refM.reverbTailSec, 0.4f, 4.0f);
                    rep.whatChanges.push_back ({ "rev_mix", "Reverb", "Space Reverb Mix", beforeMix * 100.0f, nextMix * 100.0f, "%", true });
                    break;
                }
            }
        }

        // 5. Delay: propose Echo only when clear discrete autocorrelation peak exists
        const bool hasEchoEvidence = (refM.echoConfidence >= 0.40f && refM.echoDelayMs >= 80.0f);
        if (options.includeDelay && hasEchoEvidence)
        {
            for (auto& c : candState.children)
            {
                if (c.effectType == "echoDelay" && ! c.locked)
                {
                    c.bypassed = false;
                    const float beforeMix = c.params.count ("mix") ? c.params["mix"] : 0.0f;
                    const float nextMix = lerp (beforeMix, std::clamp (refM.echoStrength * 0.25f, 0.08f, 0.25f), strength);
                    c.params["mix"] = nextMix;
                    rep.whatChanges.push_back ({ "dly_mix", "Delay", "Echo Delay Mix", beforeMix * 100.0f, nextMix * 100.0f, "%", true });
                    break;
                }
            }
        }

        // Render temporary candidate through detached MrVocalStudio and RE-MEASURE!
        std::vector<float> candL, candR;
        renderDetachedRack (candState, candOuter, userL, userR, userSamples, sampleRate, candL, candR);
        const auto candM = measureAudioMetrics (candL.data(), candR.data(), static_cast<int> (candL.size()), sampleRate);

        const float toneDistAfter = spectralDistanceDb (candM.normSpecDb, refM.normSpecDb);
        const float dynDistAfter  = std::abs (candM.dynSpreadDb - refM.dynSpreadDb) + 0.5f * std::abs (candM.crestDb - refM.crestDb);
        const float sibDistAfter  = std::abs (candM.sibilanceRatioDb - refM.sibilanceRatioDb);
        const float revDistAfter  = std::abs (candM.reverbTailSec - refM.reverbTailSec);
        const float echoDistAfter = std::abs (candM.echoDelayMs - refM.echoDelayMs);

        auto classify = [] (float before, float after, float conf, float matchedThresh, bool hasEv) -> MatchVerdict
        {
            if (! hasEv || conf < 0.25f)
                return MatchVerdict::insufficientEvidence;
            if (after <= matchedThresh)
                return MatchVerdict::matched;
            if (after < before - 0.15f)
                return MatchVerdict::closer;
            if (after > before + 0.25f)
                return MatchVerdict::further;
            return MatchVerdict::noChange;
        };

        const auto toneV = classify (toneDistBefore, toneDistAfter, 0.90f, 1.2f, true);
        const auto dynV  = classify (dynDistBefore,  dynDistAfter,  0.85f, 1.0f, true);
        const auto sibV  = classify (sibDistBefore,  sibDistAfter,  std::max (baseM.sibilanceConfidence, refM.sibilanceConfidence), 1.5f, hasSibEvidence);
        const auto revV  = classify (revDistBefore,  revDistAfter,  refM.reverbConfidence, 0.25f, hasRevEvidence);
        const auto echoV = classify (echoDistBefore, echoDistAfter, refM.echoConfidence,   35.0f, hasEchoEvidence);

        // Exclude any worsening ("Further") section automatically from final proposed state!
        bool revertAny = false;
        if (toneV == MatchVerdict::further)
        {
            for (auto& item : rep.whatChanges) if (item.section == "Tone") item.included = false;
            revertAny = true;
        }
        if (dynV == MatchVerdict::further)
        {
            for (auto& item : rep.whatChanges) if (item.section == "Dynamics") item.included = false;
            revertAny = true;
        }
        if (revertAny)
        {
            // Keep baseline for excluded sections
            for (size_t i = 0; i < candState.children.size() && i < baselineState.children.size(); ++i)
            {
                if (toneV == MatchVerdict::further && candState.children[i].effectType == "studioEq")
                    candState.children[i] = baselineState.children[i];
                if (dynV == MatchVerdict::further && candState.children[i].effectType == "fetCompressor")
                    candState.children[i] = baselineState.children[i];
            }
        }

        rep.howClose.push_back ({ "Tonal Balance", toneDistBefore, toneDistAfter, 0.90f, toneV, "Avg spectral error (dB)" });
        rep.howClose.push_back ({ "Dynamics",      dynDistBefore,  dynDistAfter,  0.85f, dynV,  "Spread & crest delta (dB)" });
        rep.howClose.push_back ({ "Sibilance",     sibDistBefore,  sibDistAfter,  std::max (baseM.sibilanceConfidence, refM.sibilanceConfidence), sibV,
                                  hasSibEvidence ? "Sibilance ratio delta (dB)" : "Insufficient sibilance events" });
        rep.howClose.push_back ({ "Reverb Tail",   revDistBefore,  revDistAfter,  refM.reverbConfidence, revV,
                                  hasRevEvidence ? "Tail decay delta (s)" : "Dense passage - tail uncertain" });
        rep.howClose.push_back ({ "Echo Timing",   echoDistBefore, echoDistAfter, refM.echoConfidence, echoV,
                                  hasEchoEvidence ? "Repeat spacing delta (ms)" : "No clear discrete repeats" });

        rep.proposedState = std::move (candState);
        rep.proposedOuter = candOuter;
        rep.valid = true;
        rep.notice = options.allowSootherAdjust
                         ? "Candidate rendered and verified against reference."
                         : "Candidate rendered and verified against reference (Mr. Soother held unchanged by default).";
        return rep;
    }

    // ==============================================================================================
    // VS-15 : 12 Vocal Moments
    // ==============================================================================================
    const std::array<MomentInfo, momentCount>& allMoments() noexcept
    {
        static const std::array<MomentInfo, momentCount> list {{
            { MomentKind::lastWordEcho,    "lastWordEcho",    "Last Word Echo",    "Tempo-synced stereo feedback delay throw on the final word.",      0.0f,  1.6f, 15.0f },
            { MomentKind::emotionalBloom,  "emotionalBloom",  "Emotional Bloom",   "Lush stereo plate reverb swell blooming out of the phrase.",        0.0f,  2.2f, 25.0f },
            { MomentKind::whisperShadow,   "whisperShadow",   "Whisper Shadow",    "High-passed airy stereo shadow layer tucked behind the lyric.",     0.0f,  0.25f, 15.0f },
            { MomentKind::reverseEntrance, "reverseEntrance", "Reverse Entrance",  "Reversed reverb pre-roll swelling into the word onset.",            0.65f, 0.20f, 12.0f },
            { MomentKind::telephoneWord,   "telephoneWord",   "Telephone Word",    "Narrow 300 Hz - 3.2 kHz bandpass filter with warm mid grit.",       0.0f,  0.10f, 12.0f },
            { MomentKind::stutter,         "stutter",         "Stutter",           "Tempo-grid rhythmic syllable slices with smooth crossfades.",       0.0f,  0.15f,  8.0f },
            { MomentKind::octaveDrop,      "octaveDrop",      "Octave Drop",       "Deep -12 semitone sub-octave vocal layer beneath the phrase.",      0.0f,  0.15f, 15.0f },
            { MomentKind::octaveLift,      "octaveLift",      "Octave Lift",       "Bright +12 semitone upper-octave harmonic lift on the phrase.",     0.0f,  0.15f, 15.0f },
            { MomentKind::stereoThrow,     "stereoThrow",     "Stereo Throw",      "Wide ping-pong stereo delay throw bouncing left to right.",         0.0f,  1.8f, 15.0f },
            { MomentKind::tapeStop,        "tapeStop",        "Tape Stop",         "Smooth vinyl/tape deceleration pitch-drop to a stop.",              0.0f,  0.10f, 10.0f },
            { MomentKind::underwater,      "underwater",      "Underwater",        "Deep 650 Hz low-pass submersion with slow stereo modulation.",      0.0f,  0.30f, 20.0f },
            { MomentKind::choirBloom,      "choirBloom",      "Choir Bloom",       "Multi-voice detuned wide choir ensemble with sustained hall tail.", 0.0f,  2.0f, 25.0f }
        }};
        return list;
    }

    const MomentInfo& momentInfo (MomentKind k) noexcept
    {
        return allMoments()[static_cast<size_t> (std::clamp (static_cast<int> (k), 0, momentCount - 1))];
    }

    MomentRenderResult renderVocalMoment (const float* srcL, const float* srcR, int totalSamples,
                                          double sampleRate, double bpm, const MomentSpec& spec)
    {
        MomentRenderResult res;
        if (srcL == nullptr || totalSamples <= 0 || sampleRate < 8000.0)
            return res;

        const int s0 = std::clamp (spec.startSample, 0, totalSamples - 1);
        const int s1 = std::clamp (spec.endSample > s0 ? spec.endSample : totalSamples, s0 + 1, totalSamples);
        const int selLen = s1 - s0;
        const int preRoll = (spec.kind == MomentKind::reverseEntrance)
                                ? std::clamp (static_cast<int> (std::lround (std::max (0.0f, spec.preRollSec) * sampleRate)), 0, s0)
                                : 0;
        const int tailSamples = std::clamp (static_cast<int> (std::lround (std::max (0.0f, spec.tailSec) * sampleRate)),
                                            0, static_cast<int> (sampleRate * 6.0));
        const int outStart = s0 - preRoll;
        const int outEnd = s1 + tailSamples;
        const int outLen = outEnd - outStart;
        if (outLen <= 0)
            return res;

        res.actualStartSample = outStart;
        res.actualEndSample = outEnd;
        res.left.assign (static_cast<size_t> (outLen), 0.0f);
        res.right.assign (static_cast<size_t> (outLen), 0.0f);

        // Copy dry region into output
        for (int i = 0; i < outLen; ++i)
        {
            const int srcIdx = outStart + i;
            if (srcIdx >= 0 && srcIdx < totalSamples)
            {
                res.left[static_cast<size_t> (i)]  = srcL[srcIdx];
                res.right[static_cast<size_t> (i)] = (srcR != nullptr) ? srcR[srcIdx] : srcL[srcIdx];
            }
        }

        if (spec.bypassed)
        {
            res.ok = true;
            return res;
        }

        // Extract selected source snippet
        std::vector<float> dryL (static_cast<size_t> (selLen)), dryR (static_cast<size_t> (selLen));
        for (int i = 0; i < selLen; ++i)
        {
            dryL[static_cast<size_t> (i)] = srcL[s0 + i];
            dryR[static_cast<size_t> (i)] = (srcR != nullptr) ? srcR[s0 + i] : srcL[s0 + i];
        }

        std::vector<float> wetL (static_cast<size_t> (outLen), 0.0f);
        std::vector<float> wetR (static_cast<size_t> (outLen), 0.0f);
        const int selOff = preRoll; // Where selection begins inside wetL/wetR
        const float mix = std::clamp (spec.wetMix, 0.0f, 1.0f);
        const double safeBpm = std::clamp (bpm, 40.0, 240.0);
        const double quarterSec = 60.0 / safeBpm;
        const int fadeLen = std::clamp (static_cast<int> (std::lround (spec.fadeMs * 0.001 * sampleRate)), 16, std::max (16, selLen / 3));

        auto fadeEnv = [&] (int i, int len) noexcept -> float
        {
            if (i < fadeLen)
                return 0.5f * (1.0f - std::cos (static_cast<float> (kPi) * static_cast<float> (i) / static_cast<float> (fadeLen)));
            if (i > len - fadeLen)
                return 0.5f * (1.0f - std::cos (static_cast<float> (kPi) * static_cast<float> (len - i) / static_cast<float> (fadeLen)));
            return 1.0f;
        };

        switch (spec.kind)
        {
            case MomentKind::lastWordEcho:
            case MomentKind::stereoThrow:
            {
                const int dlyL = std::max (64, static_cast<int> (std::lround (quarterSec * sampleRate * (spec.kind == MomentKind::stereoThrow ? 0.5 : 1.0))));
                const int dlyR = std::max (64, static_cast<int> (std::lround (quarterSec * sampleRate * (spec.kind == MomentKind::stereoThrow ? 0.75 : 1.02))));
                const float fb = spec.kind == MomentKind::stereoThrow ? 0.52f : 0.46f;
                const float lpA = 1.0f - std::exp (static_cast<float> (-kTwoPi * 3600.0 / sampleRate));
                float lpL = 0.0f, lpR = 0.0f;
                for (int i = 0; i < outLen; ++i)
                {
                    const float inL = (i >= selOff && i < selOff + selLen) ? dryL[static_cast<size_t> (i - selOff)] : 0.0f;
                    const float inR = (i >= selOff && i < selOff + selLen) ? dryR[static_cast<size_t> (i - selOff)] : 0.0f;
                    const float tapL = (i >= dlyL) ? wetL[static_cast<size_t> (i - dlyL)] : 0.0f;
                    const float tapR = (i >= dlyR) ? wetR[static_cast<size_t> (i - dlyR)] : 0.0f;
                    lpL += lpA * (((spec.kind == MomentKind::stereoThrow) ? tapR : tapL) - lpL);
                    lpR += lpA * (((spec.kind == MomentKind::stereoThrow) ? tapL : tapR) - lpR);
                    wetL[static_cast<size_t> (i)] = inL * 0.5f + lpL * fb;
                    wetR[static_cast<size_t> (i)] = inR * 0.5f + lpR * fb;
                }
                for (int i = 0; i < outLen; ++i)
                {
                    res.left[static_cast<size_t> (i)]  += wetL[static_cast<size_t> (i)] * mix;
                    res.right[static_cast<size_t> (i)] += wetR[static_cast<size_t> (i)] * mix;
                }
                break;
            }
            case MomentKind::emotionalBloom:
            case MomentKind::choirBloom:
            {
                // Multi-tap stereo diffuse hall/plate reverb + optional choir detune layers
                static constexpr int tapsL[6] { 613, 1289, 2111, 3167, 4523, 6217 };
                static constexpr int tapsR[6] { 701, 1423, 2347, 3499, 4871, 6659 };
                const bool choir = (spec.kind == MomentKind::choirBloom);
                for (int i = 0; i < outLen; ++i)
                {
                    float sumL = 0.0f, sumR = 0.0f;
                    for (int t = 0; t < 6; ++t)
                    {
                        const int srcI = i - selOff - tapsL[t];
                        const float g = std::pow (0.76f, static_cast<float> (t + 1));
                        if (srcI >= 0 && srcI < selLen)
                            sumL += dryL[static_cast<size_t> (srcI)] * g;
                        const int srcR_i = i - selOff - tapsR[t];
                        if (srcR_i >= 0 && srcR_i < selLen)
                            sumR += dryR[static_cast<size_t> (srcR_i)] * g;
                    }
                    if (choir && i >= selOff && i < selOff + selLen)
                    {
                        const int j = i - selOff;
                        const float ph = static_cast<float> (j) / static_cast<float> (sampleRate);
                        const int d1 = std::clamp (j - static_cast<int> (180.0f + 45.0f * std::sin (2.0f * static_cast<float> (kPi) * 0.9f * ph)), 0, selLen - 1);
                        const int d2 = std::clamp (j - static_cast<int> (260.0f + 55.0f * std::cos (2.0f * static_cast<float> (kPi) * 1.1f * ph)), 0, selLen - 1);
                        sumL += dryL[static_cast<size_t> (d1)] * 0.45f;
                        sumR += dryR[static_cast<size_t> (d2)] * 0.45f;
                    }
                    // Recursive diffuse feedback tail
                    if (i >= 1871) sumL += wetR[static_cast<size_t> (i - 1871)] * 0.56f;
                    if (i >= 2143) sumR += wetL[static_cast<size_t> (i - 2143)] * 0.56f;
                    wetL[static_cast<size_t> (i)] = std::clamp (sumL, -2.0f, 2.0f);
                    wetR[static_cast<size_t> (i)] = std::clamp (sumR, -2.0f, 2.0f);
                }
                for (int i = 0; i < outLen; ++i)
                {
                    const float bloomEnv = (i < selOff + selLen) ? std::clamp (static_cast<float> (i - selOff) / static_cast<float> (std::max (1, selLen)), 0.15f, 1.0f) : 1.0f;
                    res.left[static_cast<size_t> (i)]  += wetL[static_cast<size_t> (i)] * mix * bloomEnv;
                    res.right[static_cast<size_t> (i)] += wetR[static_cast<size_t> (i)] * mix * bloomEnv;
                }
                break;
            }
            case MomentKind::whisperShadow:
            {
                // High-passed airy shadow offset slightly L/R
                const float hpA = 1.0f - std::exp (static_cast<float> (-kTwoPi * 2400.0 / sampleRate));
                float lpL = 0.0f, lpR = 0.0f;
                const int offL = static_cast<int> (sampleRate * 0.014);
                const int offR = static_cast<int> (sampleRate * 0.024);
                for (int i = 0; i < selLen; ++i)
                {
                    lpL += hpA * (dryL[static_cast<size_t> (i)] - lpL);
                    lpR += hpA * (dryR[static_cast<size_t> (i)] - lpR);
                    const float hiL = (dryL[static_cast<size_t> (i)] - lpL) * fadeEnv (i, selLen);
                    const float hiR = (dryR[static_cast<size_t> (i)] - lpR) * fadeEnv (i, selLen);
                    if (selOff + i + offL < outLen) res.left[static_cast<size_t> (selOff + i + offL)]  += hiL * mix * 0.85f;
                    if (selOff + i + offR < outLen) res.right[static_cast<size_t> (selOff + i + offR)] += hiR * mix * 0.85f;
                }
                break;
            }
            case MomentKind::reverseEntrance:
            {
                // Reverse onset slice, apply wet diffusion, reverse again so it swells into s0 (clamped at clip start!)
                const int onsetLen = std::min (selLen, std::max (256, static_cast<int> (sampleRate * 0.35)));
                const int revLen = std::max (preRoll, 1);
                if (preRoll > 32)
                {
                    std::vector<float> revSrc (static_cast<size_t> (revLen), 0.0f);
                    for (int i = 0; i < onsetLen && i < revLen; ++i)
                        revSrc[static_cast<size_t> (i)] = 0.5f * (dryL[static_cast<size_t> (onsetLen - 1 - i)] + dryR[static_cast<size_t> (onsetLen - 1 - i)]);
                    std::vector<float> revVerb (static_cast<size_t> (revLen), 0.0f);
                    for (int i = 0; i < revLen; ++i)
                    {
                        float acc = revSrc[static_cast<size_t> (i)] * 0.5f;
                        if (i >= 547)  acc += revVerb[static_cast<size_t> (i - 547)] * 0.42f;
                        if (i >= 1103) acc += revVerb[static_cast<size_t> (i - 1103)] * 0.38f;
                        revVerb[static_cast<size_t> (i)] = std::clamp (acc, -2.0f, 2.0f);
                    }
                    // Reverse back so tail swells smoothly up to selOff (the word onset!)
                    for (int i = 0; i < preRoll; ++i)
                    {
                        const float ramp = static_cast<float> (i) / static_cast<float> (preRoll);
                        const float s = revVerb[static_cast<size_t> (preRoll - 1 - i)] * ramp * mix;
                        res.left[static_cast<size_t> (i)]  += s * 0.9f;
                        res.right[static_cast<size_t> (i)] += s * 0.85f;
                    }
                }
                break;
            }
            case MomentKind::telephoneWord:
            {
                // 320 Hz HP + 3100 Hz LP + warm mid drive
                const float hpA = 1.0f - std::exp (static_cast<float> (-kTwoPi * 320.0 / sampleRate));
                const float lpA = 1.0f - std::exp (static_cast<float> (-kTwoPi * 3100.0 / sampleRate));
                float hpL = 0.0f, hpR = 0.0f, lpL = 0.0f, lpR = 0.0f;
                for (int i = 0; i < selLen; ++i)
                {
                    hpL += hpA * (dryL[static_cast<size_t> (i)] - hpL);
                    hpR += hpA * (dryR[static_cast<size_t> (i)] - hpR);
                    lpL += lpA * ((dryL[static_cast<size_t> (i)] - hpL) - lpL);
                    lpR += lpA * ((dryR[static_cast<size_t> (i)] - hpR) - lpR);
                    const float satL = std::tanh (lpL * 2.8f) * 0.75f;
                    const float satR = std::tanh (lpR * 2.8f) * 0.75f;
                    const float w = mix * fadeEnv (i, selLen);
                    res.left[static_cast<size_t> (selOff + i)]  = dryL[static_cast<size_t> (i)] * (1.0f - w) + satL * w;
                    res.right[static_cast<size_t> (selOff + i)] = dryR[static_cast<size_t> (i)] * (1.0f - w) + satR * w;
                }
                break;
            }
            case MomentKind::stutter:
            {
                static constexpr double divs[4] { 1.0, 0.5, 0.25, 0.125 };
                const int sliceLen = std::clamp (
                    static_cast<int> (std::lround (quarterSec * divs[std::clamp (spec.stutterDivision, 0, 3)] * sampleRate)),
                    64, std::max (64, selLen));
                const int xf = std::max (8, std::min (sliceLen / 6, static_cast<int> (sampleRate * 0.004)));
                for (int i = 0; i < selLen; ++i)
                {
                    const int p = i % sliceLen;
                    float env = 1.0f;
                    if (p < xf) env = 0.5f * (1.0f - std::cos (static_cast<float> (kPi) * static_cast<float> (p) / static_cast<float> (xf)));
                    else if (p > sliceLen - xf) env = 0.5f * (1.0f - std::cos (static_cast<float> (kPi) * static_cast<float> (sliceLen - p) / static_cast<float> (xf)));
                    const float w = mix * fadeEnv (i, selLen);
                    res.left[static_cast<size_t> (selOff + i)]  = dryL[static_cast<size_t> (i)] * (1.0f - w) + dryL[static_cast<size_t> (p)] * env * w;
                    res.right[static_cast<size_t> (selOff + i)] = dryR[static_cast<size_t> (i)] * (1.0f - w) + dryR[static_cast<size_t> (p)] * env * w;
                }
                break;
            }
            case MomentKind::octaveDrop:
            case MomentKind::octaveLift:
            {
                // Resampled OLA octave shifter (-12 st = 0.5x rate, +12 st = 2.0x rate)
                const float ratio = (spec.kind == MomentKind::octaveDrop) ? 0.5f : 2.0f;
                const int grain = std::max (256, static_cast<int> (sampleRate * 0.032));
                for (int i = 0; i < selLen; ++i)
                {
                    const int gIdx = i / grain;
                    const float frac = static_cast<float> (i % grain) / static_cast<float> (grain);
                    const float posA = static_cast<float> (gIdx * grain) + frac * static_cast<float> (grain) * ratio;
                    const int ia = std::clamp (static_cast<int> (posA), 0, selLen - 2);
                    const float fa = posA - static_cast<float> (ia);
                    const float sL = dryL[static_cast<size_t> (ia)] * (1.0f - fa) + dryL[static_cast<size_t> (ia + 1)] * fa;
                    const float sR = dryR[static_cast<size_t> (ia)] * (1.0f - fa) + dryR[static_cast<size_t> (ia + 1)] * fa;
                    const float win = 0.5f * (1.0f - std::cos (static_cast<float> (kTwoPi) * frac));
                    const float w = mix * fadeEnv (i, selLen) * (0.4f + 0.6f * win);
                    res.left[static_cast<size_t> (selOff + i)]  += sL * w * 0.65f;
                    res.right[static_cast<size_t> (selOff + i)] += sR * w * 0.65f;
                }
                break;
            }
            case MomentKind::tapeStop:
            {
                // Smooth quadratic deceleration to zero speed across selection
                double readPos = 0.0;
                for (int i = 0; i < selLen; ++i)
                {
                    const double u = static_cast<double> (i) / static_cast<double> (std::max (1, selLen - 1));
                    const double speed = std::max (0.0, (1.0 - u) * (1.0 - u));
                    const int idx = std::clamp (static_cast<int> (readPos), 0, selLen - 2);
                    const float frac = static_cast<float> (readPos - static_cast<double> (idx));
                    const float sL = dryL[static_cast<size_t> (idx)] * (1.0f - frac) + dryL[static_cast<size_t> (idx + 1)] * frac;
                    const float sR = dryR[static_cast<size_t> (idx)] * (1.0f - frac) + dryR[static_cast<size_t> (idx + 1)] * frac;
                    const float endFade = static_cast<float> (std::clamp ((1.0 - u) * 8.0, 0.0, 1.0));
                    const float w = mix * fadeEnv (i, selLen);
                    res.left[static_cast<size_t> (selOff + i)]  = dryL[static_cast<size_t> (i)] * (1.0f - w) + sL * endFade * w;
                    res.right[static_cast<size_t> (selOff + i)] = dryR[static_cast<size_t> (i)] * (1.0f - w) + sR * endFade * w;
                    readPos += speed;
                }
                break;
            }
            case MomentKind::underwater:
            {
                // 650 Hz 2-pole LP + slow stereo chorus wobble
                const float lpA = 1.0f - std::exp (static_cast<float> (-kTwoPi * 650.0 / sampleRate));
                float lp1L = 0.0f, lp2L = 0.0f, lp1R = 0.0f, lp2R = 0.0f;
                for (int i = 0; i < selLen; ++i)
                {
                    const double t = static_cast<double> (i) / sampleRate;
                    const int dL = std::clamp (i - static_cast<int> (120.0 + 70.0 * std::sin (kTwoPi * 0.65 * t)), 0, selLen - 1);
                    const int dR = std::clamp (i - static_cast<int> (120.0 + 70.0 * std::cos (kTwoPi * 0.65 * t)), 0, selLen - 1);
                    lp1L += lpA * (dryL[static_cast<size_t> (dL)] - lp1L);
                    lp2L += lpA * (lp1L - lp2L);
                    lp1R += lpA * (dryR[static_cast<size_t> (dR)] - lp1R);
                    lp2R += lpA * (lp1R - lp2R);
                    const float w = mix * fadeEnv (i, selLen);
                    res.left[static_cast<size_t> (selOff + i)]  = dryL[static_cast<size_t> (i)] * (1.0f - w) + lp2L * w;
                    res.right[static_cast<size_t> (selOff + i)] = dryR[static_cast<size_t> (i)] * (1.0f - w) + lp2R * w;
                }
                break;
            }
        }

        res.ok = true;
        return res;
    }

    // ==============================================================================================
    // VS-18 : Custom Assistant Flow
    // ==============================================================================================
    const char* flowStepName (FlowStepKind k) noexcept
    {
        switch (k)
        {
            case FlowStepKind::analyze:   return "Analyze";
            case FlowStepKind::trim:      return "Trim";
            case FlowStepKind::tune:      return "Tune";
            case FlowStepKind::cleanup:   return "Cleanup";
            case FlowStepKind::resonance: return "Resonance";
            case FlowStepKind::dynamics:  return "Dynamics";
            case FlowStepKind::color:     return "Color";
            case FlowStepKind::space:     return "Space";
            case FlowStepKind::review:    return "Review";
        }
        return "Analyze";
    }

    CustomFlow defaultCustomFlow()
    {
        CustomFlow f;
        f.name = "Standard Vocal Flow";
        f.steps = {
            { FlowStepKind::analyze,   true,  false, false },
            { FlowStepKind::trim,      true,  false, false },
            { FlowStepKind::tune,      false, false, true  },
            { FlowStepKind::cleanup,   true,  false, false },
            { FlowStepKind::resonance, false, false, true  },
            { FlowStepKind::dynamics,  true,  false, false },
            { FlowStepKind::color,     true,  false, false },
            { FlowStepKind::space,     true,  false, false },
            { FlowStepKind::review,    true,  false, true  }
        };
        return f;
    }

    bool validateCustomFlow (const CustomFlow& flow, std::string* errorOut)
    {
        if (flow.steps.empty() || flow.steps.size() > 16)
        {
            if (errorOut) *errorOut = "Custom flow must contain 1 to 16 steps.";
            return false;
        }
        std::set<int> seen;
        bool sawAnalyze = false;
        for (const auto& s : flow.steps)
        {
            const int k = static_cast<int> (s.kind);
            if (k < 0 || k > 8)
            {
                if (errorOut) *errorOut = "Unknown step kind in custom flow.";
                return false;
            }
            if (! seen.insert (k).second)
            {
                if (errorOut) *errorOut = "Duplicate step in custom flow.";
                return false;
            }
            if (s.kind == FlowStepKind::analyze)
                sawAnalyze = true;
            if (s.kind == FlowStepKind::review && ! sawAnalyze && s.enabled)
            {
                if (errorOut) *errorOut = "Review step must come after Analyze.";
                return false;
            }
        }
        return true;
    }

    std::string encodeCustomFlow (const CustomFlow& flow)
    {
        std::string out = "CF1;";
        for (size_t i = 0; i < flow.steps.size(); ++i)
        {
            if (i > 0) out += ",";
            const auto& s = flow.steps[i];
            out += std::to_string (static_cast<int> (s.kind));
            out += ":";
            out += s.enabled ? "1" : "0";
            out += s.locked ? "1" : "0";
            out += s.requireApproval ? "1" : "0";
        }
        return out;
    }

    bool decodeCustomFlow (std::string_view text, CustomFlow& out)
    {
        if (text.size() < 4 || text.substr (0, 4) != "CF1;")
            return false;
        CustomFlow parsed;
        parsed.steps.clear();
        const auto body = text.substr (4);
        size_t pos = 0;
        while (pos < body.size())
        {
            const size_t comma = body.find (',', pos);
            const auto item = (comma == std::string_view::npos) ? body.substr (pos) : body.substr (pos, comma - pos);
            const size_t colon = item.find (':');
            if (colon == std::string_view::npos || item.size() != colon + 4)
                return false;
            const int kindVal = std::atoi (std::string (item.substr (0, colon)).c_str());
            if (kindVal < 0 || kindVal > 8)
                return false;
            FlowStep st;
            st.kind = static_cast<FlowStepKind> (kindVal);
            st.enabled = (item[colon + 1] == '1');
            st.locked = (item[colon + 2] == '1');
            st.requireApproval = (item[colon + 3] == '1');
            parsed.steps.push_back (st);
            if (comma == std::string_view::npos) break;
            pos = comma + 1;
        }
        if (! validateCustomFlow (parsed))
            return false;
        out = std::move (parsed);
        return true;
    }

    CustomFlowExecutionResult executeCustomFlow (
        const CustomFlow& flow,
        const float* left, const float* right, int numSamples, double sampleRate,
        const RackState& baselineState, const std::array<float, paramCount>& baselineOuter,
        const AnalyzeOptions& analyzeOptions)
    {
        CustomFlowExecutionResult res;
        res.resultingState = baselineState;
        res.resultingOuter = baselineOuter;
        std::string err;
        if (! validateCustomFlow (flow, &err))
        {
            res.summary = err;
            return res;
        }

        AnalysisApplySelection sel;
        sel.applyTrim = false;
        sel.applyAutoEq = false;
        sel.applyDeEsser = false;
        sel.applyMacros = false;
        sel.applySoother = false;
        sel.applyBreath = false;

        bool ranAnalyze = false;
        for (const auto& step : flow.steps)
        {
            if (! step.enabled || step.locked)
                continue;
            res.executedSteps.push_back (step.kind);
            switch (step.kind)
            {
                case FlowStepKind::analyze:
                    res.analysis = analyzeVocalTake (left, right, numSamples, sampleRate, analyzeOptions);
                    ranAnalyze = true;
                    break;
                case FlowStepKind::trim:
                    sel.applyTrim = true;
                    break;
                case FlowStepKind::cleanup:
                    sel.applyAutoEq = true;
                    sel.applyDeEsser = true;
                    sel.applyBreath = true;
                    break;
                case FlowStepKind::resonance:
                    sel.applySoother = true;
                    break;
                case FlowStepKind::dynamics:
                case FlowStepKind::color:
                case FlowStepKind::space:
                    sel.applyMacros = true;
                    break;
                case FlowStepKind::tune:
                case FlowStepKind::review:
                    break;
            }
        }

        if (ranAnalyze && res.analysis.valid)
        {
            res.resultingState = buildAnalysisBlendedState (baselineState, baselineOuter, res.analysis,
                                                            1.0f, sel, res.resultingOuter);
            res.ok = true;
            res.summary = "Executed " + std::to_string (res.executedSteps.size()) + " flow steps offline.";
        }
        else
        {
            res.ok = ! ranAnalyze;
            res.summary = ranAnalyze ? res.analysis.rejectionReason : "Flow completed without audio analysis.";
        }
        return res;
    }

    // ==============================================================================================
    // VS-20 : Validated Portable Local Exchange & Singer Profiles
    // ==============================================================================================
    namespace
    {
        [[nodiscard]] std::string escapeJson (std::string_view s)
        {
            std::string out;
            out.reserve (s.size() + 8);
            for (unsigned char c : s)
            {
                if (c < 0x20 || c > 0x7E)
                    continue;
                if (c == '"' || c == '\\')
                {
                    out.push_back ('\\');
                    out.push_back (static_cast<char> (c));
                }
                else
                {
                    out.push_back (static_cast<char> (c));
                }
            }
            return out;
        }

        [[nodiscard]] bool hasHostilePayload (std::string_view text) noexcept
        {
            if (text.size() > static_cast<size_t> (maxStateBytes))
                return true;
            for (unsigned char c : text)
                if ((c < 0x20 && c != '\n' && c != '\r' && c != '\t') || c > 0x7E)
                    return true;

            std::string lower;
            lower.reserve (text.size());
            for (unsigned char c : text)
                lower.push_back (static_cast<char> (std::tolower (c)));

            static constexpr const char* blocked[] {
                "<script", "javascript:", "eval(", "function(", "powershell", "cmd.exe", "/bin/sh",
                "..", "http://", "https://", "file://", "c:\\", "d:\\", "e:\\", "\\\\"
            };
            for (const char* pat : blocked)
                if (lower.find (pat) != std::string::npos)
                    return true;
            return false;
        }

        [[nodiscard]] bool extractJsonString (std::string_view json, std::string_view key, std::string& out)
        {
            const std::string needle = "\"" + std::string (key) + "\"";
            const size_t kPos = json.find (needle);
            if (kPos == std::string_view::npos)
                return false;
            size_t p = json.find (':', kPos + needle.size());
            if (p == std::string_view::npos)
                return false;
            ++p;
            while (p < json.size() && std::isspace (static_cast<unsigned char> (json[p]))) ++p;
            if (p >= json.size() || json[p] != '"')
                return false;
            ++p;
            out.clear();
            while (p < json.size())
            {
                const char c = json[p++];
                if (c == '\\' && p < json.size())
                {
                    out.push_back (json[p++]);
                }
                else if (c == '"')
                {
                    return true;
                }
                else
                {
                    out.push_back (c);
                }
            }
            return false;
        }

        [[nodiscard]] bool extractJsonNumber (std::string_view json, std::string_view key, float& out)
        {
            const std::string needle = "\"" + std::string (key) + "\"";
            const size_t kPos = json.find (needle);
            if (kPos == std::string_view::npos)
                return false;
            size_t p = json.find (':', kPos + needle.size());
            if (p == std::string_view::npos)
                return false;
            ++p;
            while (p < json.size() && std::isspace (static_cast<unsigned char> (json[p]))) ++p;
            size_t e = p;
            while (e < json.size() && (std::isdigit (static_cast<unsigned char> (json[e])) || json[e] == '-' || json[e] == '+' || json[e] == '.' || json[e] == 'e' || json[e] == 'E'))
                ++e;
            if (e <= p)
                return false;
            std::string tmp (json.substr (p, e - p));
            char* end = nullptr;
            const float v = std::strtof (tmp.c_str(), &end);
            if (end != tmp.c_str() + tmp.size() || ! std::isfinite (v))
                return false;
            out = v;
            return true;
        }
    }

    std::string exportPortablePresetJson (const PortablePresetPackage& pkg)
    {
        std::ostringstream os;
        os << "{\n";
        os << "  \"format\": \"mr_vocal_studio_preset\",\n";
        os << "  \"schemaVersion\": " << pkg.schemaVersion << ",\n";
        os << "  \"id\": \"" << escapeJson (pkg.id) << "\",\n";
        os << "  \"name\": \"" << escapeJson (pkg.name) << "\",\n";
        os << "  \"role\": \"" << escapeJson (pkg.role) << "\",\n";
        os << "  \"collection\": \"" << escapeJson (pkg.collection) << "\",\n";
        os << "  \"author\": \"" << escapeJson (pkg.author) << "\",\n";
        os << "  \"description\": \"" << escapeJson (pkg.description) << "\",\n";
        const auto& sps = specs();
        os << "  \"params\": {";
        for (size_t i = 0; i < sps.size(); ++i)
        {
            if (i > 0) os << ", ";
            os << "\"" << sps[i].id << "\": " << pkg.outerParams[i];
        }
        os << "},\n";
        os << "  \"rackState\": \"" << escapeJson (pkg.rackStateBlob) << "\"\n";
        os << "}\n";
        return os.str();
    }

    bool importPortablePresetJson (std::string_view jsonText, PortablePresetPackage& out, std::string* errorOut)
    {
        if (jsonText.empty() || hasHostilePayload (jsonText))
        {
            if (errorOut) *errorOut = "Rejected unsafe, non-ASCII, or oversized preset package.";
            return false;
        }
        std::string fmt;
        if (! extractJsonString (jsonText, "format", fmt) || fmt != "mr_vocal_studio_preset")
        {
            if (errorOut) *errorOut = "Unrecognized preset package format.";
            return false;
        }
        float ver = 0.0f;
        if (! extractJsonNumber (jsonText, "schemaVersion", ver) || static_cast<int> (std::lround (ver)) != 1)
        {
            if (errorOut) *errorOut = "Unsupported preset package schema version.";
            return false;
        }

        PortablePresetPackage pkg;
        pkg.schemaVersion = 1;
        if (! extractJsonString (jsonText, "id", pkg.id) || pkg.id.empty() || pkg.id.size() > 64)
        {
            if (errorOut) *errorOut = "Missing or invalid preset ID.";
            return false;
        }
        if (! extractJsonString (jsonText, "name", pkg.name) || pkg.name.empty() || pkg.name.size() > 80)
        {
            if (errorOut) *errorOut = "Missing or invalid preset name.";
            return false;
        }
        (void) extractJsonString (jsonText, "role", pkg.role);
        (void) extractJsonString (jsonText, "collection", pkg.collection);
        (void) extractJsonString (jsonText, "author", pkg.author);
        (void) extractJsonString (jsonText, "description", pkg.description);

        const auto& sps = specs();
        for (size_t i = 0; i < sps.size(); ++i)
        {
            float v = sps[i].defaultValue;
            if (extractJsonNumber (jsonText, sps[i].id, v))
                v = std::clamp (v, sps[i].min, sps[i].max);
            pkg.outerParams[i] = v;
        }

        if (extractJsonString (jsonText, "rackState", pkg.rackStateBlob) && ! pkg.rackStateBlob.empty())
        {
            RackState testDecode;
            std::string decErr;
            if (! decodeState (pkg.rackStateBlob, testDecode, &decErr))
            {
                if (errorOut) *errorOut = "Invalid rackState in preset package: " + decErr;
                return false;
            }
            for (const auto& c : testDecode.children)
            {
                if (c.opaqueUnknown)
                {
                    if (errorOut) *errorOut = "Preset package references unknown module dependency: " + c.effectType;
                    return false;
                }
            }
        }

        out = std::move (pkg);
        return true;
    }

    std::string exportSingerProfileJson (const SingerProfile& profile)
    {
        std::ostringstream os;
        os << "{\n";
        os << "  \"format\": \"mr_vocal_studio_singer_profile\",\n";
        os << "  \"schemaVersion\": 1,\n";
        os << "  \"name\": \"" << escapeJson (profile.name) << "\",\n";
        os << "  \"preferredRegister\": " << std::clamp (profile.preferredRegister, 0, 3) << ",\n";
        os << "  \"targetActiveRmsDb\": " << std::clamp (profile.targetActiveRmsDb, -30.0f, -6.0f) << ",\n";
        os << "  \"protectTuning\": " << (profile.protectTuning ? 1 : 0) << ",\n";
        os << "  \"protectDynamics\": " << (profile.protectDynamics ? 1 : 0) << ",\n";
        os << "  \"protectTiming\": " << (profile.protectTiming ? 1 : 0) << ",\n";
        os << "  \"rackState\": \"" << escapeJson (profile.rackStateBlob) << "\"\n";
        os << "}\n";
        return os.str();
    }

    bool importSingerProfileJson (std::string_view jsonText, SingerProfile& out, std::string* errorOut)
    {
        if (jsonText.empty() || hasHostilePayload (jsonText))
        {
            if (errorOut) *errorOut = "Rejected unsafe or oversized singer profile.";
            return false;
        }
        std::string fmt;
        if (! extractJsonString (jsonText, "format", fmt) || fmt != "mr_vocal_studio_singer_profile")
        {
            if (errorOut) *errorOut = "Unrecognized singer profile format.";
            return false;
        }
        SingerProfile sp;
        if (! extractJsonString (jsonText, "name", sp.name) || sp.name.empty() || sp.name.size() > 64)
        {
            if (errorOut) *errorOut = "Missing singer profile name.";
            return false;
        }
        float v = 0.0f;
        if (extractJsonNumber (jsonText, "preferredRegister", v)) sp.preferredRegister = std::clamp (static_cast<int> (std::lround (v)), 0, 3);
        if (extractJsonNumber (jsonText, "targetActiveRmsDb", v)) sp.targetActiveRmsDb = std::clamp (v, -30.0f, -6.0f);
        if (extractJsonNumber (jsonText, "protectTuning", v))     sp.protectTuning = v > 0.5f;
        if (extractJsonNumber (jsonText, "protectDynamics", v))   sp.protectDynamics = v > 0.5f;
        if (extractJsonNumber (jsonText, "protectTiming", v))     sp.protectTiming = v > 0.5f;
        if (extractJsonString (jsonText, "rackState", sp.rackStateBlob) && ! sp.rackStateBlob.empty())
        {
            RackState testDecode;
            if (! decodeState (sp.rackStateBlob, testDecode, errorOut))
                return false;
        }
        out = std::move (sp);
        return true;
    }
}
