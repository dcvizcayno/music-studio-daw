#include <ms/dsp/PolyTimeStretch.h>
#include <ms/dsp/Spectrum.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace ms::dsp::polyStretch
{
    namespace
    {
        constexpr double twoPi = 2.0 * std::numbers::pi;

        [[nodiscard]] inline double wrapPhase (double p) noexcept
        {
            p = std::fmod (p + std::numbers::pi, twoPi);
            if (p < 0.0)
                p += twoPi;
            return p - std::numbers::pi;
        }

        [[nodiscard]] int chooseFftSize (double sampleRate, int numSamples) noexcept
        {
            int n = 2048;
            if (sampleRate <= 12000.0)
                n = 512;
            else if (sampleRate <= 28000.0)
                n = 1024;
            else if (sampleRate <= 56000.0)
                n = 2048;
            else
                n = 4096;

            while (n > 256 && n > numSamples)
                n >>= 1;
            return std::max (256, n);
        }

        void inverseFft (std::vector<float>& interleaved, int n)
        {
            for (int i = 0; i < n; ++i)
                interleaved[static_cast<size_t> (2 * i + 1)] = -interleaved[static_cast<size_t> (2 * i + 1)];
            spectrum::fft (interleaved, n);
            const float invN = 1.0f / static_cast<float> (n);
            for (int i = 0; i < n; ++i)
            {
                interleaved[static_cast<size_t> (2 * i)] *= invN;
                interleaved[static_cast<size_t> (2 * i + 1)] = -interleaved[static_cast<size_t> (2 * i + 1)] * invN;
            }
        }
    }

    std::vector<std::vector<float>> stretch (
        const std::vector<const float*>& channels,
        int numSamples,
        const Options& options,
        const std::atomic<bool>* cancel)
    {
        const int numCh = static_cast<int> (channels.size());
        if (numCh <= 0 || numSamples <= 0)
            return {};

        const double sr = std::max (4000.0, options.sampleRate);
        const double factor = std::clamp (options.factor, 0.25, 4.0);
        const int outLen = std::max (1, static_cast<int> (std::llround (static_cast<double> (numSamples) * factor)));

        // Exact identity bypass when factor is unity (or buffer is too tiny for STFT).
        if (std::abs (factor - 1.0) < 1.0e-4 || numSamples < 64)
        {
            std::vector<std::vector<float>> out (static_cast<size_t> (numCh));
            for (int c = 0; c < numCh; ++c)
            {
                out[static_cast<size_t> (c)].assign (static_cast<size_t> (outLen), 0.0f);
                if (channels[static_cast<size_t> (c)] != nullptr)
                {
                    const int copyN = std::min (numSamples, outLen);
                    std::copy_n (channels[static_cast<size_t> (c)], copyN, out[static_cast<size_t> (c)].data());
                }
            }
            return out;
        }

        const int n = chooseFftSize (sr, numSamples);
        const int halfN = n / 2;
        const int bins = halfN + 1;
        const int hopOut = n / 4;
        const double hopIn = static_cast<double> (hopOut) / factor;

        std::vector<float> window (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            window[static_cast<size_t> (i)] = static_cast<float> (0.5 * (1.0 - std::cos (twoPi * i / n)));

        // Expected phase advance per analysis hop for each bin.
        std::vector<double> omega (static_cast<size_t> (bins));
        for (int k = 0; k < bins; ++k)
            omega[static_cast<size_t> (k)] = twoPi * static_cast<double> (k) / static_cast<double> (n);

        // Pad output by halfN on both sides so frame 0 is centered at output sample 0.
        const int paddedOut = outLen + n;
        std::vector<std::vector<float>> accum (static_cast<size_t> (numCh),
                                               std::vector<float> (static_cast<size_t> (paddedOut), 0.0f));
        std::vector<float> weight (static_cast<size_t> (paddedOut), 0.0f);

        std::vector<std::vector<float>> mag (static_cast<size_t> (numCh), std::vector<float> (static_cast<size_t> (bins), 0.0f));
        std::vector<std::vector<double>> phase (static_cast<size_t> (numCh), std::vector<double> (static_cast<size_t> (bins), 0.0));
        std::vector<std::vector<double>> prevPhase (static_cast<size_t> (numCh), std::vector<double> (static_cast<size_t> (bins), 0.0));
        std::vector<std::vector<double>> synthPhase (static_cast<size_t> (numCh), std::vector<double> (static_cast<size_t> (bins), 0.0));
        std::vector<std::vector<double>> prevSynthPhase (static_cast<size_t> (numCh), std::vector<double> (static_cast<size_t> (bins), 0.0));

        std::vector<float> sumMag (static_cast<size_t> (bins), 0.0f);
        std::vector<float> prevSumMag (static_cast<size_t> (bins), 0.0f);
        std::vector<int> peaks;
        peaks.reserve (static_cast<size_t> (bins / 2));
        std::vector<float> fftBuf (static_cast<size_t> (2 * n), 0.0f);

        const int numFrames = (outLen + hopOut - 1) / hopOut + 2;
        double prevFrameEnergy = 0.0;
        int lastTransientFrame = -10;

        for (int f = 0; f < numFrames; ++f)
        {
            if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
                return {};

            const int outCenter = f * hopOut;
            if (outCenter - halfN >= outLen)
                break;

            const double inCenterD = static_cast<double> (f) * hopIn;
            const int inCenter = static_cast<int> (std::llround (inCenterD));

            double frameEnergy = 0.0;
            for (int c = 0; c < numCh; ++c)
            {
                std::fill (fftBuf.begin(), fftBuf.end(), 0.0f);
                const float* src = channels[static_cast<size_t> (c)];
                if (src != nullptr)
                {
                    for (int i = 0; i < n; ++i)
                    {
                        const int srcIdx = inCenter - halfN + i;
                        const float sample = (srcIdx >= 0 && srcIdx < numSamples) ? src[srcIdx] : 0.0f;
                        const float wSample = sample * window[static_cast<size_t> (i)];
                        // Zero-phase fftshift so impulse centered in frame has zero linear phase slope.
                        const int shifted = (i + halfN) & (n - 1);
                        fftBuf[static_cast<size_t> (2 * shifted)] = wSample;
                        frameEnergy += static_cast<double> (wSample) * wSample;
                    }
                }

                spectrum::fft (fftBuf, n);
                auto& chMag = mag[static_cast<size_t> (c)];
                auto& chPhase = phase[static_cast<size_t> (c)];
                for (int k = 0; k < bins; ++k)
                {
                    const float re = fftBuf[static_cast<size_t> (2 * k)];
                    const float im = fftBuf[static_cast<size_t> (2 * k + 1)];
                    chMag[static_cast<size_t> (k)] = std::hypot (re, im);
                    chPhase[static_cast<size_t> (k)] = std::atan2 (static_cast<double> (im), static_cast<double> (re));
                }
            }

            // Combined magnitude across channels for peak finding and transient detection.
            double fluxNum = 0.0;
            double magTotal = 0.0;
            for (int k = 0; k < bins; ++k)
            {
                float sq = 0.0f;
                for (int c = 0; c < numCh; ++c)
                {
                    const float m = mag[static_cast<size_t> (c)][static_cast<size_t> (k)];
                    sq += m * m;
                }
                const float mSum = std::sqrt (sq);
                sumMag[static_cast<size_t> (k)] = mSum;
                if (k >= 2)
                {
                    const float diff = mSum - prevSumMag[static_cast<size_t> (k)];
                    if (diff > 0.0f)
                        fluxNum += static_cast<double> (diff);
                    magTotal += static_cast<double> (mSum);
                }
            }

            const double normFlux = magTotal > 1.0e-5 ? fluxNum / magTotal : 0.0;
            const bool energySpike = (frameEnergy > 1.0e-5) && (prevFrameEnergy < 1.0e-7 || frameEnergy > prevFrameEnergy * 4.5);
            const bool isTransient = options.preserveTransients && f > 0 && (f - lastTransientFrame) >= 3
                                     && (normFlux > 0.45 || energySpike);

            if (f == 0 || isTransient)
            {
                if (isTransient)
                    lastTransientFrame = f;
                for (int c = 0; c < numCh; ++c)
                    synthPhase[static_cast<size_t> (c)] = phase[static_cast<size_t> (c)];
            }
            else
            {
                // Identity Phase Locking (Laroche & Dolson): locate local spectral peaks.
                peaks.clear();
                for (int k = 1; k < halfN; ++k)
                {
                    const float m = sumMag[static_cast<size_t> (k)];
                    if (m > 1.0e-7f && m >= sumMag[static_cast<size_t> (k - 1)] && m >= sumMag[static_cast<size_t> (k + 1)])
                        peaks.push_back (k);
                }

                if (peaks.empty())
                {
                    for (int c = 0; c < numCh; ++c)
                        for (int k = 0; k < bins; ++k)
                        {
                            const double expected = omega[static_cast<size_t> (k)] * hopIn;
                            const double dev = wrapPhase (phase[static_cast<size_t> (c)][static_cast<size_t> (k)]
                                                          - prevPhase[static_cast<size_t> (c)][static_cast<size_t> (k)] - expected);
                            const double adv = (expected + dev) * factor;
                            synthPhase[static_cast<size_t> (c)][static_cast<size_t> (k)] =
                                wrapPhase (prevSynthPhase[static_cast<size_t> (c)][static_cast<size_t> (k)] + adv);
                        }
                }
                else
                {
                    // Advance each peak bin, preserving inter-channel phase difference when stereoPhaseLock is enabled.
                    for (const int p : peaks)
                    {
                        const auto pk = static_cast<size_t> (p);
                        const double expected = omega[pk] * hopIn;
                        if (options.stereoPhaseLock && numCh > 1)
                        {
                            int dom = 0;
                            float bestMag = mag[0][pk];
                            for (int c = 1; c < numCh; ++c)
                                if (mag[static_cast<size_t> (c)][pk] > bestMag)
                                {
                                    bestMag = mag[static_cast<size_t> (c)][pk];
                                    dom = c;
                                }
                            const auto dc = static_cast<size_t> (dom);
                            const double dev = wrapPhase (phase[dc][pk] - prevPhase[dc][pk] - expected);
                            const double adv = (expected + dev) * factor;
                            const double domSynth = wrapPhase (prevSynthPhase[dc][pk] + adv);
                            synthPhase[dc][pk] = domSynth;
                            for (int c = 0; c < numCh; ++c)
                            {
                                if (c == dom) continue;
                                const auto cc = static_cast<size_t> (c);
                                synthPhase[cc][pk] = wrapPhase (domSynth + (phase[cc][pk] - phase[dc][pk]));
                            }
                        }
                        else
                        {
                            for (int c = 0; c < numCh; ++c)
                            {
                                const auto cc = static_cast<size_t> (c);
                                const double dev = wrapPhase (phase[cc][pk] - prevPhase[cc][pk] - expected);
                                const double adv = (expected + dev) * factor;
                                synthPhase[cc][pk] = wrapPhase (prevSynthPhase[cc][pk] + adv);
                            }
                        }
                    }

                    // Lock each non-peak bin to its nearest peak's phase rotation.
                    size_t peakIdx = 0;
                    for (int k = 0; k < bins; ++k)
                    {
                        while (peakIdx + 1 < peaks.size()
                               && std::abs (peaks[peakIdx + 1] - k) < std::abs (peaks[peakIdx] - k))
                            ++peakIdx;
                        const auto pk = static_cast<size_t> (peaks[peakIdx]);
                        const auto kk = static_cast<size_t> (k);
                        if (kk == pk)
                            continue;
                        for (int c = 0; c < numCh; ++c)
                        {
                            const auto cc = static_cast<size_t> (c);
                            const double rot = synthPhase[cc][pk] - phase[cc][pk];
                            synthPhase[cc][kk] = wrapPhase (phase[cc][kk] + rot);
                        }
                    }
                }
            }

            // Synthesize time-domain frame and overlap-add.
            const int outStart = outCenter;   // shifted by +halfN inside paddedOut so index (outCenter - halfN) maps to outCenter
            for (int c = 0; c < numCh; ++c)
            {
                const auto cc = static_cast<size_t> (c);
                const auto& chMag = mag[cc];
                const auto& chSynth = synthPhase[cc];

                fftBuf[0] = chMag[0] * static_cast<float> (std::cos (phase[cc][0]));
                fftBuf[1] = 0.0f;
                fftBuf[static_cast<size_t> (2 * halfN)] = chMag[static_cast<size_t> (halfN)]
                                                          * static_cast<float> (std::cos (phase[cc][static_cast<size_t> (halfN)]));
                fftBuf[static_cast<size_t> (2 * halfN + 1)] = 0.0f;

                for (int k = 1; k < halfN; ++k)
                {
                    const auto kk = static_cast<size_t> (k);
                    const float re = chMag[kk] * static_cast<float> (std::cos (chSynth[kk]));
                    const float im = chMag[kk] * static_cast<float> (std::sin (chSynth[kk]));
                    fftBuf[static_cast<size_t> (2 * k)] = re;
                    fftBuf[static_cast<size_t> (2 * k + 1)] = im;
                    const int mirror = n - k;
                    fftBuf[static_cast<size_t> (2 * mirror)] = re;
                    fftBuf[static_cast<size_t> (2 * mirror + 1)] = -im;
                }

                inverseFft (fftBuf, n);

                auto& dst = accum[cc];
                for (int i = 0; i < n; ++i)
                {
                    const int dstIdx = outStart + i;
                    if (dstIdx >= 0 && dstIdx < paddedOut)
                    {
                        const int shifted = (i + halfN) & (n - 1);
                        dst[static_cast<size_t> (dstIdx)] += fftBuf[static_cast<size_t> (2 * shifted)] * window[static_cast<size_t> (i)];
                    }
                }
            }

            for (int i = 0; i < n; ++i)
            {
                const int dstIdx = outStart + i;
                if (dstIdx >= 0 && dstIdx < paddedOut)
                {
                    const float w = window[static_cast<size_t> (i)];
                    weight[static_cast<size_t> (dstIdx)] += w * w;
                }
            }

            prevPhase = phase;
            prevSynthPhase = synthPhase;
            prevSumMag = sumMag;
            prevFrameEnergy = frameEnergy;
        }

        std::vector<std::vector<float>> result (static_cast<size_t> (numCh),
                                                std::vector<float> (static_cast<size_t> (outLen), 0.0f));
        for (int c = 0; c < numCh; ++c)
        {
            const auto cc = static_cast<size_t> (c);
            for (int i = 0; i < outLen; ++i)
            {
                const auto pIdx = static_cast<size_t> (i + halfN);
                const float w = weight[pIdx];
                result[cc][static_cast<size_t> (i)] = w > 1.0e-6f ? accum[cc][pIdx] / w : 0.0f;
            }
        }
        return result;
    }
}
