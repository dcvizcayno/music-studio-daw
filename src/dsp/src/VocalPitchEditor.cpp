#include <ms/dsp/VocalPitchEditor.h>

#include <ms/dsp/Interpolation.h>
#include <ms/dsp/PitchDetector.h>
#include <ms/dsp/Spectrum.h>

#include <algorithm>
#include <array>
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

        /** Smooths voiced pitch with a triangular window of +/- radius frames (~180 ms half-width)
            to place the first sinc^2 null at ~5.55 Hz so vibrato never leaks into slow drift. */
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
            const float s = u * u * (3.0f - 2.0f * u);
            return prev->second + (it->second - prev->second) * s;
        }

        void inverseFft (std::vector<float>& interleaved, int n)
        {
            for (int i = 0; i < n; ++i)
                interleaved[static_cast<size_t> (i * 2 + 1)] = -interleaved[static_cast<size_t> (i * 2 + 1)];
            spectrum::fft (interleaved, n);
            const float inv = 1.0f / static_cast<float> (n);
            for (int i = 0; i < n; ++i)
            {
                interleaved[static_cast<size_t> (i * 2)] *= inv;
                interleaved[static_cast<size_t> (i * 2 + 1)] = -interleaved[static_cast<size_t> (i * 2 + 1)] * inv;
            }
        }

        /** Computes real-cepstrum liftered smooth log-magnitude spectral envelope for bins 0..N/2. */
        void computeCepstralEnvelope (const float* frame, const std::vector<float>& hann, int n, int lifterOrder,
                                      std::vector<float>& scratchFft, std::vector<float>& envOut)
        {
            for (int i = 0; i < n; ++i)
            {
                scratchFft[static_cast<size_t> (i * 2)] = frame[i] * hann[static_cast<size_t> (i)];
                scratchFft[static_cast<size_t> (i * 2 + 1)] = 0.0f;
            }
            spectrum::fft (scratchFft, n);
            for (int b = 0; b < n; ++b)
            {
                const float re = scratchFft[static_cast<size_t> (b * 2)];
                const float im = scratchFft[static_cast<size_t> (b * 2 + 1)];
                const float mag = std::sqrt (re * re + im * im) + 1.0e-5f;
                scratchFft[static_cast<size_t> (b * 2)] = std::log (mag);
                scratchFft[static_cast<size_t> (b * 2 + 1)] = 0.0f;
            }
            inverseFft (scratchFft, n);

            // Smooth raised-cosine lifter keeps quefrencies <= lifterOrder (vocal tract formants)
            // and zeroes harmonic pitch peaks above lifterOrder.
            const int cut = std::clamp (lifterOrder, 10, n / 4);
            for (int q = 1; q < n / 2; ++q)
            {
                float w = 0.0f;
                if (q < cut)
                    w = static_cast<float> (0.5 + 0.5 * std::cos (std::numbers::pi * static_cast<double> (q) / static_cast<double> (cut)));
                scratchFft[static_cast<size_t> (q * 2)] *= w;
                scratchFft[static_cast<size_t> (q * 2 + 1)] = 0.0f;
                scratchFft[static_cast<size_t> ((n - q) * 2)] *= w;
                scratchFft[static_cast<size_t> ((n - q) * 2 + 1)] = 0.0f;
            }
            scratchFft[static_cast<size_t> (n)] = 0.0f; // Nyquist quefrency
            scratchFft[static_cast<size_t> (n + 1)] = 0.0f;
            spectrum::fft (scratchFft, n);

            const int half = n / 2;
            for (int b = 0; b <= half; ++b)
                envOut[static_cast<size_t> (b)] = scratchFft[static_cast<size_t> (b * 2)];
        }

        /** Stage C3 offline STFT cepstral formant warper over `[s0, s1]` in place on `dst`.
            Preserves exact harmonic phases & fundamental frequency while transferring vocal-tract
            spectral envelope `E_src(w / r_des)` onto `dst`. */
        void applyOfflineCepstralFormantWarp (const float* src, float* dst, int numSamples,
                                              int s0, int s1, double sr,
                                              const std::vector<double>& outToSrcSample,
                                              double desiredFormantRatio, double meanPeriodSamples)
        {
            constexpr int N = 1024;
            constexpr int hop = 256; // 75% overlap
            const int half = N / 2;
            const int pad = N;
            const int p0 = std::max (0, s0 - pad);
            const int p1 = std::min (numSamples, s1 + pad);
            const int len = p1 - p0;
            if (len < N)
                return;

            std::vector<float> hann (N);
            for (int i = 0; i < N; ++i)
                hann[static_cast<size_t> (i)] = static_cast<float> (0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * i / (N - 1)));

            std::vector<float> outAccum (static_cast<size_t> (len), 0.0f);
            std::vector<float> winAccum (static_cast<size_t> (len), 0.0f);
            std::vector<float> srcFrame (N), dstFrame (N);
            std::vector<float> fftBuf (N * 2), envSrc (half + 1), envDst (half + 1);

            const int lifter = std::clamp (static_cast<int> (std::lround (0.72 * meanPeriodSamples)), 12, 46);
            const double invDesRatio = 1.0 / std::clamp (desiredFormantRatio, 0.5, 2.0);
            const double shiftSt = 12.0 * std::log2 (std::clamp (desiredFormantRatio, 0.5, 2.0));

            for (int pos = 0; pos + N <= len; pos += hop)
            {
                const int outStart = p0 + pos;
                const int outCenter = outStart + half;
                const int srcCenter = std::clamp (static_cast<int> (std::lround (outToSrcSample[static_cast<size_t> (outCenter)])),
                                                  0, numSamples - 1);
                const int srcStart = srcCenter - half;

                for (int i = 0; i < N; ++i)
                {
                    const int si = std::clamp (srcStart + i, 0, numSamples - 1);
                    srcFrame[static_cast<size_t> (i)] = src[si];
                    dstFrame[static_cast<size_t> (i)] = dst[outStart + i];
                }

                computeCepstralEnvelope (srcFrame.data(), hann, N, lifter, fftBuf, envSrc);
                computeCepstralEnvelope (dstFrame.data(), hann, N, lifter, fftBuf, envDst);

                // Forward FFT of dstFrame
                for (int i = 0; i < N; ++i)
                {
                    fftBuf[static_cast<size_t> (i * 2)] = dstFrame[static_cast<size_t> (i)] * hann[static_cast<size_t> (i)];
                    fftBuf[static_cast<size_t> (i * 2 + 1)] = 0.0f;
                }
                spectrum::fft (fftBuf, N);

                for (int b = 1; b < half; ++b)
                {
                    const double srcBin = std::clamp (static_cast<double> (b) * invDesRatio, 1.0, static_cast<double> (half - 1));
                    const int b0 = static_cast<int> (srcBin);
                    const float frac = static_cast<float> (srcBin - static_cast<double> (b0));
                    const float targetEnv = envSrc[static_cast<size_t> (b0)] * (1.0f - frac)
                                            + envSrc[static_cast<size_t> (b0 + 1)] * frac;
                    // Add gentle vocal-tract brightness tilt proportional to manual shift for flat-spectrum clarity
                    const double hz = static_cast<double> (b) * sr / static_cast<double> (N);
                    const float normLogHz = static_cast<float> (std::clamp ((std::log2 (std::max (200.0, hz)) - std::log2 (1200.0)) / 2.5, -1.0, 1.0));
                    const float tiltLn = static_cast<float> (shiftSt) * normLogHz * 0.055f;
                    const float diffLn = std::clamp ((targetEnv - envDst[static_cast<size_t> (b)]) + tiltLn, -1.72f, 1.72f); // +/-15 dB
                    const float gain = std::exp (diffLn);

                    fftBuf[static_cast<size_t> (b * 2)] *= gain;
                    fftBuf[static_cast<size_t> (b * 2 + 1)] *= gain;
                    fftBuf[static_cast<size_t> ((N - b) * 2)] *= gain;
                    fftBuf[static_cast<size_t> ((N - b) * 2 + 1)] *= gain;
                }

                inverseFft (fftBuf, N);
                for (int i = 0; i < N; ++i)
                {
                    const float w = hann[static_cast<size_t> (i)];
                    outAccum[static_cast<size_t> (pos + i)] += fftBuf[static_cast<size_t> (i * 2)] * w;
                    winAccum[static_cast<size_t> (pos + i)] += w * w;
                }
            }

            // Blend smoothly over [s0, s1] with 10 ms raised-cosine edges.
            const int xfade = std::max (32, static_cast<int> (std::lround (0.010 * sr)));
            for (int n = s0; n < s1; ++n)
            {
                const int idx = n - p0;
                if (idx < 0 || idx >= len || winAccum[static_cast<size_t> (idx)] <= 1.0e-5f)
                    continue;
                const float warped = outAccum[static_cast<size_t> (idx)] / winAccum[static_cast<size_t> (idx)];
                float mix = 1.0f;
                if (n - s0 < xfade)
                {
                    const float u = static_cast<float> (n - s0) / static_cast<float> (xfade);
                    mix = static_cast<float> (0.5 - 0.5 * std::cos (std::numbers::pi * u));
                }
                else if (s1 - n < xfade)
                {
                    const float u = static_cast<float> (s1 - n) / static_cast<float> (xfade);
                    mix = static_cast<float> (0.5 - 0.5 * std::cos (std::numbers::pi * u));
                }
                dst[n] = dst[n] + (warped - dst[n]) * mix;
            }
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

    SuggestedVocalKey suggestVocalKey (const VocalAnalysisResult& analysis) noexcept
    {
        SuggestedVocalKey out;
        if (analysis.notes.empty())
            return out;

        // Krumhansl-Schmuckler tonal hierarchy weights (major & natural minor)
        static constexpr std::array<double, 12> kMajorProfile {
            6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88
        };
        static constexpr std::array<double, 12> kMinorProfile {
            6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17
        };

        std::array<double, 12> hist {};
        double totalWeight = 0.0;
        for (const auto& n : analysis.notes)
        {
            const double dur = std::max (0.0, n.endSec - n.startSec);
            if (dur < 0.04 || n.meanConfidence < 0.45f)
                continue;
            const double w = dur * static_cast<double> (n.meanConfidence);
            const int pc = ((static_cast<int> (std::lround (n.medianMidi)) % 12) + 12) % 12;
            hist[static_cast<size_t> (pc)] += w;
            totalWeight += w;
        }
        if (totalWeight < 0.15)
            return out;

        const double meanH = totalWeight / 12.0;
        double varH = 0.0;
        for (double v : hist) varH += (v - meanH) * (v - meanH);
        if (varH < 1.0e-12)
            return out;

        auto corr = [&] (int tonic, const std::array<double, 12>& prof) noexcept -> double
        {
            double meanP = 0.0;
            for (double v : prof) meanP += v;
            meanP /= 12.0;
            double cov = 0.0, varP = 0.0;
            for (int i = 0; i < 12; ++i)
            {
                const double hv = hist[static_cast<size_t> ((tonic + i) % 12)] - meanH;
                const double pv = prof[static_cast<size_t> (i)] - meanP;
                cov += hv * pv;
                varP += pv * pv;
            }
            return cov / std::sqrt (varH * std::max (1.0e-12, varP));
        };

        double bestR = -2.0;
        int bestTonic = 0;
        int bestMode = 0;
        for (int t = 0; t < 12; ++t)
        {
            const double rMaj = corr (t, kMajorProfile);
            if (rMaj > bestR) { bestR = rMaj; bestTonic = t; bestMode = 0; }
            const double rMin = corr (t, kMinorProfile);
            if (rMin > bestR) { bestR = rMin; bestTonic = t; bestMode = 1; }
        }

        out.valid = bestR > 0.20;
        out.tonic = bestTonic;
        out.modeIndex = bestMode;
        out.confidence = static_cast<float> (std::clamp ((bestR + 1.0) * 0.5, 0.0, 1.0));
        return out;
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

            const bool sibilant = (rmsDb > kSilenceRmsDb)
                                  && ((zcr > 0.16f && hfRatio > 0.34f)
                                      || (hfRatio > 0.55f && conf < 0.65f));
            const bool breath = ! sibilant && (rmsDb > -45.0f) && (! found || conf < 0.42f) && hfRatio <= 0.34f;
            f.isSibilant = sibilant;
            f.isBreath = breath;
            f.unvoicedConsonant = sibilant || breath;
            f.voiced = found && conf >= kVoicedConfidence && rmsDb > kSilenceRmsDb && ! f.unvoicedConsonant;
            if (f.voiced)
                f.midi = hzToMidi (hz, refA4Hz);

            out.frames.push_back (f);
        }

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
            double rmsSum = 0.0;
            int voicedCount = 0;
            midis.reserve (seg.end - seg.start);
            for (size_t i = seg.start; i < seg.end; ++i)
            {
                if (out.frames[i].voiced)
                {
                    midis.push_back (out.frames[i].midi);
                    confSum += static_cast<double> (out.frames[i].confidence);
                    rmsSum += static_cast<double> (out.frames[i].rmsDb);
                    ++voicedCount;
                }
            }
            if (voicedCount < minNoteFrames)
                continue;

            const float med = medianOf (midis);
            const auto localSlow = computeSlowPitchContour (out.frames, seg.start, seg.end, slowRadius);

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
            note.rmsDb = static_cast<float> (rmsSum / static_cast<double> (voicedCount));
            out.notes.push_back (note);
        }

        return out;
    }

    bool renderVocalPitchEdits (const float* srcL, const float* srcR, int numSamples, double sampleRate,
                                const VocalAnalysisResult& analysis,
                                const std::vector<VocalNoteEdit>& edits,
                                const std::vector<std::pair<double, double>>& extraProtectedSpans,
                                float* dstL, float* dstR,
                                const std::atomic<bool>* cancelFlag,
                                VocalRenderOptions options)
    {
        if (srcL == nullptr || dstL == nullptr || numSamples <= 0)
            return false;

        const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        const bool stereo = (srcR != nullptr && dstR != nullptr);

        // Start with a bit-identical copy of the immutable raw source audio.
        std::copy (srcL, srcL + numSamples, dstL);
        if (stereo)
            std::copy (srcR, srcR + numSamples, dstR);

        if (analysis.frames.empty())
            return true;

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

        // Stage C1: Build monotonic piecewise-linear output-time -> source-time warp map.
        // Protected consonant/breath spans stay at 1:1 rate; edited timing anchors warp only their note + adjacent gap.
        const double totalDurSec = static_cast<double> (numSamples) / sr;
        struct WarpAnchor { double outSec; double srcSec; };
        std::vector<WarpAnchor> warpAnchors;
        warpAnchors.push_back ({ 0.0, 0.0 });
        bool anyTimingEdit = false;

        // Sort edits chronologically for monotonic timing anchor validation.
        std::vector<VocalNoteEdit> sortedEdits = edits;
        std::sort (sortedEdits.begin(), sortedEdits.end(),
                   [] (const auto& a, const auto& b) { return a.startSec < b.startSec; });

        for (size_t idx = 0; idx < sortedEdits.size(); ++idx)
        {
            const auto& edit = sortedEdits[idx];
            if (edit.locked || edit.endSec <= edit.startSec)
                continue;
            const double tStart = edit.targetStartSec >= 0.0 ? edit.targetStartSec : edit.startSec;
            const double tEnd = edit.targetEndSec >= 0.0 ? edit.targetEndSec : edit.endSec;
            if (std::abs (tStart - edit.startSec) < 0.002 && std::abs (tEnd - edit.endSec) < 0.002)
                continue;
            if (tEnd <= tStart + 0.025)
                continue;

            const double prevOut = warpAnchors.back().outSec + 0.002;
            const double prevSrc = warpAnchors.back().srcSec + 0.002;
            const double clampedOutStart = std::clamp (tStart, prevOut, totalDurSec - 0.03);
            const double clampedOutEnd = std::clamp (tEnd, clampedOutStart + 0.025, totalDurSec - 0.002);
            const double clampedSrcStart = std::clamp (edit.startSec, prevSrc, totalDurSec - 0.03);
            const double clampedSrcEnd = std::clamp (edit.endSec, clampedSrcStart + 0.025, totalDurSec - 0.002);
            if (clampedOutEnd > clampedOutStart && clampedSrcEnd > clampedSrcStart)
            {
                // Anchor protected spans lying before this note at 1:1 when untouched
                warpAnchors.push_back ({ clampedOutStart, clampedSrcStart });
                warpAnchors.push_back ({ clampedOutEnd, clampedSrcEnd });
                anyTimingEdit = true;
            }
        }
        warpAnchors.push_back ({ totalDurSec, totalDurSec });

        auto mapOutSecToSrcSec = [&] (double outSec, double& slopeOut) noexcept -> double
        {
            if (! anyTimingEdit)
            {
                slopeOut = 1.0;
                return outSec;
            }
            if (outSec <= 0.0) { slopeOut = 1.0; return 0.0; }
            if (outSec >= totalDurSec) { slopeOut = 1.0; return totalDurSec; }
            auto it = std::upper_bound (warpAnchors.begin(), warpAnchors.end(), outSec,
                                        [] (double v, const WarpAnchor& a) { return v < a.outSec; });
            if (it == warpAnchors.begin()) { slopeOut = 1.0; return outSec; }
            const auto& b = (it == warpAnchors.end()) ? warpAnchors.back() : *it;
            const auto& a = *std::prev (it);
            const double dOut = std::max (1.0e-6, b.outSec - a.outSec);
            const double dSrc = b.srcSec - a.srcSec;
            slopeOut = std::clamp (dSrc / dOut, 0.35, 2.8);
            const double u = std::clamp ((outSec - a.outSec) / dOut, 0.0, 1.0);
            return a.srcSec + u * dSrc;
        };

        // Precompute source-frame pitch shift curve & collect per-note formant requests.
        struct FormantRegion
        {
            int outS0 = 0;
            int outS1 = 0;
            double desiredFormantRatio = 1.0;
            double meanPeriodSamples = 200.0;
        };
        std::vector<FormantRegion> formantRegions;

        for (const auto& edit : sortedEdits)
        {
            if (edit.locked || edit.endSec <= edit.startSec)
                continue;

            const bool hasCurve = ! edit.curveAnchors.empty();
            const bool hasAddedVib = edit.addedVibratoCents >= 0.2f;
            const bool hasParam = std::abs (edit.centerOffsetCents) >= 0.05f
                                  || std::abs (edit.driftCorrection) >= 0.001f
                                  || std::abs (edit.vibratoScale - 1.0f) >= 0.001f
                                  || hasAddedVib;
            const bool hasFormantShift = std::abs (edit.formantShiftSt) >= 0.05f;

            const float driftKeep = 1.0f - std::clamp (edit.driftCorrection, 0.0f, 1.0f);
            const float vibScale = std::clamp (edit.vibratoScale, 0.0f, 2.0f);
            const float targetCenter = edit.origMedianMidi + edit.centerOffsetCents / 100.0f;
            const float addVibDepth = std::clamp (edit.addedVibratoCents, 0.0f, 60.0f);
            const float addVibHz = std::clamp (edit.addedVibratoHz, 3.5f, 8.5f);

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

            const auto localSlow = computeSlowPitchContour (analysis.frames, fStart, fEnd, slowRadius);
            double sumShift = 0.0;
            double sumPeriod = 0.0;
            int voicedCnt = 0;

            if (hasCurve || hasParam)
            {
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

                        // Stage C3: optional synthetic vibrato (off by default, 80 ms onset fade-in)
                        if (hasAddedVib)
                        {
                            const double elapsed = f.timeSec - edit.startSec;
                            if (elapsed > 0.05)
                            {
                                const float ramp = static_cast<float> (std::clamp ((elapsed - 0.05) / 0.08, 0.0, 1.0));
                                const float synthVib = ramp * (addVibDepth / 100.0f)
                                                       * static_cast<float> (std::sin (2.0 * std::numbers::pi * addVibHz * elapsed));
                                desiredMidi += synthVib;
                            }
                        }
                    }

                    const float cents = std::clamp ((desiredMidi - f.midi) * 100.0f, -1200.0f, 1200.0f);
                    shiftCents[i] = std::abs (cents) >= 0.05f ? cents : 0.0f;
                    sumShift += static_cast<double> (shiftCents[i]);
                    sumPeriod += static_cast<double> (framePeriodSamples[i]);
                    ++voicedCnt;
                }
            }
            else if (hasFormantShift)
            {
                for (size_t i = fStart; i < fEnd; ++i)
                    if (analysis.frames[i].voiced)
                    {
                        sumPeriod += static_cast<double> (framePeriodSamples[i]);
                        ++voicedCnt;
                    }
            }

            // Schedule Stage C3 offline cepstral formant warp if formant shift is requested
            // OR formant preservation is enabled on a >= 50-cent shift.
            const double meanShiftCents = voicedCnt > 0 ? (sumShift / static_cast<double> (voicedCnt)) : 0.0;
            const bool needFormantWarp = hasFormantShift
                                         || (edit.formantPreserve && std::abs (meanShiftCents) >= 50.0);
            if (needFormantWarp && voicedCnt > 0)
            {
                const double outStartSec = edit.targetStartSec >= 0.0 ? edit.targetStartSec : edit.startSec;
                const double outEndSec = edit.targetEndSec >= 0.0 ? edit.targetEndSec : edit.endSec;
                const double pitchRatio = std::pow (2.0, meanShiftCents / 1200.0);
                const double manualFormantRatio = std::pow (2.0, static_cast<double> (std::clamp (edit.formantShiftSt, -6.0f, 6.0f)) / 12.0);
                const double desiredRatio = (edit.formantPreserve ? 1.0 : pitchRatio) * manualFormantRatio;
                FormantRegion fr;
                fr.outS0 = std::clamp (static_cast<int> (std::floor (outStartSec * sr)), 0, numSamples);
                fr.outS1 = std::clamp (static_cast<int> (std::ceil (outEndSec * sr)), fr.outS0, numSamples);
                fr.desiredFormantRatio = desiredRatio;
                fr.meanPeriodSamples = sumPeriod / static_cast<double> (voicedCnt);
                if (fr.outS1 > fr.outS0 + 128)
                    formantRegions.push_back (fr);
            }
        }

        // Helper to read source shift/period at a source time in seconds.
        const double originSec = analysis.frames.front().timeSec;
        auto sampleShiftAtSrcSec = [&] (double srcSec, float& periodOut) noexcept -> float
        {
            const double fPos = (srcSec - originSec) / hopSec;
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

        // Precompute output-sample -> source-sample lookup if timing or formant warping is active.
        std::vector<double> outToSrcSample;
        if (anyTimingEdit || ! formantRegions.empty())
        {
            outToSrcSample.resize (static_cast<size_t> (numSamples));
            for (int n = 0; n < numSamples; ++n)
            {
                double slope = 1.0;
                outToSrcSample[static_cast<size_t> (n)] = mapOutSecToSrcSec (static_cast<double> (n) / sr, slope) * sr;
            }
        }

        // Identify contiguous active PSOLA spans (any pitch shift OR timing warp).
        struct ActiveSpan { int startSample = 0; int endSample = 0; };
        std::vector<ActiveSpan> spans;
        const int hopSamples = std::max (1, static_cast<int> (std::lround (hopSec * sr)));
        const int xfadeSamples = std::max (32, static_cast<int> (std::lround (0.010 * sr)));

        if (anyTimingEdit)
        {
            // When timing edits exist, process spans where timing != identity OR shift != 0.
            bool inSpan = false;
            int spanS0 = 0, spanS1 = 0;
            for (int n = 0; n < numSamples; n += hopSamples)
            {
                const double outT = static_cast<double> (n) / sr;
                double slope = 1.0;
                const double srcT = mapOutSecToSrcSec (outT, slope);
                float dummyP = 200.0f;
                const float sh = sampleShiftAtSrcSec (srcT, dummyP);
                const bool active = std::abs (sh) >= 0.05f || std::abs (srcT - outT) >= 0.0005 || std::abs (slope - 1.0) >= 0.002;
                if (active)
                {
                    const int s1 = std::min (numSamples, n + hopSamples);
                    if (! inSpan) { inSpan = true; spanS0 = n; spanS1 = s1; }
                    else          { spanS1 = s1; }
                }
                else if (inSpan)
                {
                    spans.push_back ({ spanS0, spanS1 });
                    inSpan = false;
                }
            }
            if (inSpan)
                spans.push_back ({ spanS0, spanS1 });
        }
        else
        {
            bool inSpan = false;
            int spanS0 = 0, spanS1 = 0;
            for (size_t i = 0; i < nFrames; ++i)
            {
                if (std::abs (shiftCents[i]) >= 0.05f)
                {
                    const int s0 = std::clamp (static_cast<int> (std::floor (analysis.frames[i].timeSec * sr)), 0, numSamples);
                    const int s1 = std::clamp (s0 + hopSamples, s0, numSamples);
                    if (! inSpan) { inSpan = true; spanS0 = s0; spanS1 = s1; }
                    else if (s0 <= spanS1 + hopSamples) { spanS1 = std::max (spanS1, s1); }
                    else { spans.push_back ({ spanS0, spanS1 }); spanS0 = s0; spanS1 = s1; }
                }
            }
            if (inSpan)
                spans.push_back ({ spanS0, spanS1 });
        }

        // Unified zero-latency pitch + timing symmetric dual-grain PSOLA pass directly from srcL/srcR.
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

                const double outT = static_cast<double> (n) / sr;
                double vTime = 1.0;
                const double srcT = mapOutSecToSrcSec (outT, vTime);
                const double srcPos = srcT * sr;

                float instPeriod = static_cast<float> (sr / 220.0);
                const float cents = sampleShiftAtSrcSec (srcT, instPeriod);
                const double clampedPeriod = std::clamp (static_cast<double> (instPeriod),
                                                         sr / kMaxVocalHz, sr / kMinVocalHz);
                if (! periodInit) { smoothedPeriod = clampedPeriod; periodInit = true; }
                else              { smoothedPeriod += 0.002 * (clampedPeriod - smoothedPeriod); }

                const int kPeriods = std::max (2, static_cast<int> (std::lround ((0.012 * sr) / smoothedPeriod)));
                const double grainW = std::clamp (2.0 * static_cast<double> (kPeriods) * smoothedPeriod,
                                                  0.012 * sr, 0.044 * sr);

                const double ratio = std::pow (2.0, static_cast<double> (cents) / 1200.0);
                phaseA += (ratio - vTime) / grainW;
                phaseA -= std::floor (phaseA);
                double phaseB = phaseA + 0.5;
                if (phaseB >= 1.0)
                    phaseB -= 1.0;

                const double sA = std::sin (std::numbers::pi * phaseA);
                const double wA = sA * sA;
                const double wB = 1.0 - wA;

                const double posA = srcPos + (phaseA - 0.5) * grainW;
                const double posB = srcPos + (phaseB - 0.5) * grainW;

                const float wetL = static_cast<float> (wA * readSourceCubic (srcL, posA)
                                                       + wB * readSourceCubic (srcL, posB));
                const float wetR = stereo ? static_cast<float> (wA * readSourceCubic (srcR, posA)
                                                                + wB * readSourceCubic (srcR, posB))
                                          : 0.0f;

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

                dstL[n] = dstL[n] + (wetL - dstL[n]) * mix;
                if (stereo)
                    dstR[n] = dstR[n] + (wetR - dstR[n]) * mix;
            }
        }

        // Stage C3: Apply offline cepstral formant preservation / manual formant shift where requested.
        for (const auto& fr : formantRegions)
        {
            if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_relaxed))
                return false;
            applyOfflineCepstralFormantWarp (srcL, dstL, numSamples, fr.outS0, fr.outS1, sr,
                                             outToSrcSample, fr.desiredFormantRatio, fr.meanPeriodSamples);
            if (stereo)
                applyOfflineCepstralFormantWarp (srcR, dstR, numSamples, fr.outS0, fr.outS1, sr,
                                                 outToSrcSample, fr.desiredFormantRatio, fr.meanPeriodSamples);
        }

        // Stage C2: Per-note gain (-24..+12 dB) + independent Breath / Sibilance trims (-24..+6 dB).
        const bool anyNoteGain = std::any_of (sortedEdits.begin(), sortedEdits.end(),
                                              [] (const auto& e) { return ! e.locked && std::abs (e.gainDb) >= 0.02f; });
        const bool anySibTrim = std::abs (options.sibilanceTrimDb) >= 0.02f;
        const bool anyBreathTrim = std::abs (options.breathTrimDb) >= 0.02f;

        if (anyNoteGain || anySibTrim || anyBreathTrim)
        {
            const float sibGain = std::pow (10.0f, std::clamp (options.sibilanceTrimDb, -24.0f, 6.0f) / 20.0f);
            const float breathGain = std::pow (10.0f, std::clamp (options.breathTrimDb, -24.0f, 6.0f) / 20.0f);

            // Apply per-note smooth cosine-ramped gain
            if (anyNoteGain)
            {
                for (const auto& edit : sortedEdits)
                {
                    if (edit.locked || std::abs (edit.gainDb) < 0.02f)
                        continue;
                    const float lin = std::pow (10.0f, std::clamp (edit.gainDb, -24.0f, 12.0f) / 20.0f);
                    const double outStart = edit.targetStartSec >= 0.0 ? edit.targetStartSec : edit.startSec;
                    const double outEnd = edit.targetEndSec >= 0.0 ? edit.targetEndSec : edit.endSec;
                    const int s0 = std::clamp (static_cast<int> (std::floor (outStart * sr)), 0, numSamples);
                    const int s1 = std::clamp (static_cast<int> (std::ceil (outEnd * sr)), s0, numSamples);
                    const int ramp = std::min (xfadeSamples, std::max (1, (s1 - s0) / 3));
                    for (int n = s0; n < s1; ++n)
                    {
                        float env = 1.0f;
                        if (n - s0 < ramp)
                            env = static_cast<float> (0.5 - 0.5 * std::cos (std::numbers::pi * static_cast<float> (n - s0) / static_cast<float> (ramp)));
                        else if (s1 - n < ramp)
                            env = static_cast<float> (0.5 - 0.5 * std::cos (std::numbers::pi * static_cast<float> (s1 - n) / static_cast<float> (ramp)));
                        const float g = 1.0f + (lin - 1.0f) * env;
                        dstL[n] *= g;
                        if (stereo) dstR[n] *= g;
                    }
                }
            }

            // Apply independent sibilant & breath trims cleanly using smoothed per-sample gain follower
            if (anySibTrim || anyBreathTrim)
            {
                const float smoothCoef = static_cast<float> (1.0 - std::exp (-1.0 / (0.008 * sr)));
                float curG = 1.0f;
                for (int n = 0; n < numSamples; ++n)
                {
                    double slope = 1.0;
                    const double srcT = mapOutSecToSrcSec (static_cast<double> (n) / sr, slope);
                    const int fi = std::clamp (static_cast<int> (std::lround ((srcT - originSec) / hopSec)),
                                               0, static_cast<int> (nFrames) - 1);
                    const auto& f = analysis.frames[static_cast<size_t> (fi)];
                    float targetG = 1.0f;
                    if (anySibTrim && f.isSibilant)       targetG = sibGain;
                    else if (anyBreathTrim && f.isBreath) targetG = breathGain;
                    curG += (targetG - curG) * smoothCoef;
                    if (std::abs (curG - targetG) < 5.0e-4f)
                        curG = targetG;
                    if (curG != 1.0f)
                    {
                        dstL[n] *= curG;
                        if (stereo) dstR[n] *= curG;
                    }
                }
            }
        }

        return true;
    }
}
