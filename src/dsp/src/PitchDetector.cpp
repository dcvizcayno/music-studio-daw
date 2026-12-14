#include <ms/dsp/PitchDetector.h>
#include <ms/dsp/Spectrum.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ms::dsp
{
    namespace
    {
        constexpr const char* pitchClassNames[12] {
            "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
        };

        int nextPow2 (int n) noexcept
        {
            int p = 1;
            while (p < n)
                p <<= 1;
            return p;
        }
    }

    PitchReading describePitch (double frequencyHz, double refA4Hz, float confidence, float rmsDb)
    {
        PitchReading out;
        out.rmsDb = rmsDb;
        out.confidence = std::clamp (confidence, 0.0f, 1.0f);
        if (! std::isfinite (frequencyHz) || frequencyHz < 20.0 || frequencyHz > 5000.0)
            return out;

        const double ref = std::clamp (std::isfinite (refA4Hz) ? refA4Hz : 440.0, 400.0, 480.0);
        const double midiFloat = 69.0 + 12.0 * std::log2 (frequencyHz / ref);
        const int midi = static_cast<int> (std::lround (midiFloat));
        if (midi < 0 || midi > 127)
            return out;

        out.valid = true;
        out.frequencyHz = frequencyHz;
        out.midiNote = midi;
        out.octave = (midi / 12) - 1;
        out.cents = std::clamp ((midiFloat - static_cast<double> (midi)) * 100.0, -50.0, 50.0);
        out.noteName = pitchClassNames[((midi % 12) + 12) % 12];
        return out;
    }

    void PitchDetector::prepare (double sr, double minFreqHz)
    {
        sampleRate = (std::isfinite (sr) && sr >= 22050.0) ? sr : 48000.0;
        const double clampedMinHz = std::clamp (std::isfinite (minFreqHz) ? minFreqHz : 26.5, 20.0, 200.0);

        const int neededLag = static_cast<int> (std::ceil (sampleRate / clampedMinHz));
        halfWindow = nextPow2 (std::max (512, neededLag));
        frameSize = halfWindow * 2;
        fftSize = nextPow2 (frameSize + halfWindow);

        minLag = std::max (8, static_cast<int> (std::floor (sampleRate / 2200.0)));
        maxLag = std::min (halfWindow - 2, neededLag);

        fftA.assign (static_cast<size_t> (fftSize) * 2, 0.0f);
        fftB.assign (static_cast<size_t> (fftSize) * 2, 0.0f);
        prefixSq.assign (static_cast<size_t> (frameSize) + 1, 0.0);
        diff.assign (static_cast<size_t> (maxLag) + 2, 0.0);
        cmndf.assign (static_cast<size_t> (maxLag) + 2, 1.0);
    }

    bool PitchDetector::analyzeRaw (const float* samples, int numSamples,
                                    double& frequencyHzOut, float& confidenceOut, float& rmsDbOut) noexcept
    {
        return analyzeRawBounded (samples, numSamples, 0.0, 0.0, frequencyHzOut, confidenceOut, rmsDbOut);
    }

    bool PitchDetector::analyzeRawBounded (const float* samples, int numSamples,
                                           double minHz, double maxHz,
                                           double& frequencyHzOut, float& confidenceOut, float& rmsDbOut) noexcept
    {
        frequencyHzOut = 0.0;
        confidenceOut = 0.0f;
        rmsDbOut = -120.0f;
        if (samples == nullptr || numSamples < std::max (512, maxLag * 2) || fftA.empty())
            return false;

        // Use the newest `useN` samples (up to frameSize)
        const int useN = std::min (numSamples, frameSize);
        const float* x = samples + (numSamples - useN);
        const int w = std::min (halfWindow, useN / 2);
        const int searchMinLag = (maxHz > 0.0)
                                     ? std::max (minLag, static_cast<int> (std::floor (sampleRate / maxHz)))
                                     : minLag;
        const int boundMaxLag = (minHz > 0.0)
                                    ? std::min (maxLag, static_cast<int> (std::ceil (sampleRate / minHz)))
                                    : maxLag;
        const int effectiveMaxLag = std::min (boundMaxLag, useN - w - 1);
        if (effectiveMaxLag <= searchMinLag + 2)
            return false;

        // Compute DC mean and RMS energy gate (-54 dBFS threshold clears stale notes cleanly)
        double mean = 0.0;
        for (int i = 0; i < useN; ++i)
            mean += std::isfinite (x[i]) ? static_cast<double> (x[i]) : 0.0;
        mean /= static_cast<double> (useN);

        prefixSq[0] = 0.0;
        double sumSq = 0.0;
        for (int i = 0; i < useN; ++i)
        {
            const double v = (std::isfinite (x[i]) ? static_cast<double> (x[i]) : 0.0) - mean;
            sumSq += v * v;
            prefixSq[static_cast<size_t> (i + 1)] = sumSq;
        }
        const double rms = std::sqrt (sumSq / static_cast<double> (useN));
        rmsDbOut = rms > 1.0e-6 ? static_cast<float> (20.0 * std::log10 (rms)) : -120.0f;
        if (rmsDbOut < -54.0f)
            return false;

        // Exact FFT-accelerated cross-correlation R(tau) = sum_{j=0}^{w-1} x_0[j] * x_full[j + tau]
        // Using correlation theorem: corr(a, b)[tau] = IFFT( conj(FFT(a)) * FFT(b) )[tau]
        std::fill (fftA.begin(), fftA.end(), 0.0f);
        std::fill (fftB.begin(), fftB.end(), 0.0f);
        for (int i = 0; i < w; ++i)
        {
            const float v = static_cast<float> ((std::isfinite (x[i]) ? static_cast<double> (x[i]) : 0.0) - mean);
            fftA[static_cast<size_t> (i) * 2] = v;
        }
        for (int i = 0; i < useN; ++i)
        {
            const float v = static_cast<float> ((std::isfinite (x[i]) ? static_cast<double> (x[i]) : 0.0) - mean);
            fftB[static_cast<size_t> (i) * 2] = v;
        }

        spectrum::fft (fftA, fftSize);
        spectrum::fft (fftB, fftSize);

        // Compute conj(FFT(A)) * FFT(B) and conjugate result so forward FFT acts as inverse FFT / N
        for (int k = 0; k < fftSize; ++k)
        {
            const size_t iRe = static_cast<size_t> (k) * 2;
            const size_t iIm = iRe + 1;
            const float ar = fftA[iRe], ai = fftA[iIm];
            const float br = fftB[iRe], bi = fftB[iIm];
            // conj(A) * B = (ar*br + ai*bi) + i*(ar*bi - ai*br)
            // conjugate again for forward-FFT-as-IFFT: negate imaginary part
            fftA[iRe] = ar * br + ai * bi;
            fftA[iIm] = -(ar * bi - ai * br);
        }
        spectrum::fft (fftA, fftSize);

        const double invN = 1.0 / static_cast<double> (fftSize);
        const double energy0 = prefixSq[static_cast<size_t> (w)];

        diff[0] = 0.0;
        cmndf[0] = 1.0;
        double runningSum = 0.0;

        for (int tau = 1; tau <= effectiveMaxLag; ++tau)
        {
            const double energyTau = prefixSq[static_cast<size_t> (tau + w)] - prefixSq[static_cast<size_t> (tau)];
            const double corr = static_cast<double> (fftA[static_cast<size_t> (tau) * 2]) * invN;
            const double d = std::max (0.0, energy0 + energyTau - 2.0 * corr);
            diff[static_cast<size_t> (tau)] = d;
            runningSum += d;
            cmndf[static_cast<size_t> (tau)] = runningSum > 1.0e-12 ? (d * static_cast<double> (tau) / runningSum) : 1.0;
        }

        // YIN threshold search: first local minimum below threshold 0.15, else global minimum below 0.30
        constexpr double primaryThreshold = 0.15;
        constexpr double fallbackThreshold = 0.30;
        int bestTau = -1;

        for (int tau = searchMinLag; tau <= effectiveMaxLag; ++tau)
        {
            if (cmndf[static_cast<size_t> (tau)] < primaryThreshold)
            {
                while (tau + 1 <= effectiveMaxLag
                       && cmndf[static_cast<size_t> (tau + 1)] < cmndf[static_cast<size_t> (tau)])
                    ++tau;
                bestTau = tau;
                break;
            }
        }

        if (bestTau < 0)
        {
            double bestVal = fallbackThreshold;
            for (int tau = searchMinLag; tau <= effectiveMaxLag; ++tau)
            {
                if (cmndf[static_cast<size_t> (tau)] < bestVal)
                {
                    bestVal = cmndf[static_cast<size_t> (tau)];
                    bestTau = tau;
                }
            }
        }

        if (bestTau <= searchMinLag || bestTau >= effectiveMaxLag)
            return false;

        // Parabolic interpolation around bestTau on cmndf for sub-sample precision
        const double y0 = cmndf[static_cast<size_t> (bestTau - 1)];
        const double y1 = cmndf[static_cast<size_t> (bestTau)];
        const double y2 = cmndf[static_cast<size_t> (bestTau + 1)];
        const double denom = 2.0 * (2.0 * y1 - y2 - y0);
        double refinedTau = static_cast<double> (bestTau);
        if (std::abs (denom) > 1.0e-12)
        {
            const double delta = std::clamp ((y2 - y0) / denom, -0.5, 0.5);
            refinedTau += delta;
        }
        if (refinedTau <= 1.0)
            return false;

        frequencyHzOut = sampleRate / refinedTau;
        confidenceOut = std::clamp (static_cast<float> (1.0 - y1), 0.0f, 1.0f);
        return true;
    }

    PitchReading PitchDetector::analyze (const float* samples, int numSamples, double refA4Hz) noexcept
    {
        double freqHz = 0.0;
        float conf = 0.0f;
        float rmsDb = -120.0f;
        if (! analyzeRaw (samples, numSamples, freqHz, conf, rmsDb))
        {
            PitchReading empty;
            empty.rmsDb = rmsDb;
            return empty;
        }
        return describePitch (freqHz, refA4Hz, conf, rmsDb);
    }
}
