#include <ms/dsp/SingleCycleScope.h>
#include <ms/dsp/Spectrum.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace ms::dsp::scope
{
    namespace
    {
        constexpr double twoPi = 6.28318530717958647692;
        constexpr float silenceRms = 1.0e-4f;   // -80 dBFS

        int nextPow2 (int n) noexcept
        {
            int p = 1;
            while (p < n)
                p <<= 1;
            return p;
        }

        float sampleAtLinear (const float* data, int count, double idx) noexcept
        {
            if (count <= 0)
                return 0.0f;
            if (idx <= 0.0)
                return data[0];
            const double last = static_cast<double> (count - 1);
            if (idx >= last)
                return data[count - 1];
            const auto i0 = static_cast<int> (idx);
            const auto frac = static_cast<float> (idx - static_cast<double> (i0));
            return data[i0] + frac * (data[i0 + 1] - data[i0]);
        }

        /** Extracts `displaySamples` points across one period starting at `anchorStart`, optionally
            averaging `numCycles` consecutive periods ending at or before `count - 1`. */
        void extractCycle (const float* data, int count, double anchorStart, double periodSamples,
                           int numCycles, std::vector<float>& out, float& peakOut)
        {
            out.assign (static_cast<size_t> (displaySamples), 0.0f);
            peakOut = 0.0f;
            if (data == nullptr || count <= 1 || periodSamples < 2.0)
                return;

            const int cycles = std::max (1, numCycles);
            const double invCycles = 1.0 / static_cast<double> (cycles);
            for (int i = 0; i < displaySamples; ++i)
            {
                const double phase = static_cast<double> (i) / static_cast<double> (displaySamples) * periodSamples;
                double acc = 0.0;
                for (int c = 0; c < cycles; ++c)
                    acc += static_cast<double> (sampleAtLinear (data, count, anchorStart + static_cast<double> (c) * periodSamples + phase));
                const float v = static_cast<float> (acc * invCycles);
                out[static_cast<size_t> (i)] = v;
                peakOut = std::max (peakOut, std::fabs (v));
            }
        }

        void extractRawWindow (const float* data, int count, std::vector<float>& out, float& peakOut)
        {
            out.assign (static_cast<size_t> (displaySamples), 0.0f);
            peakOut = 0.0f;
            if (data == nullptr || count <= 0)
                return;
            const int span = std::min (count, 1024);
            const int start = count - span;
            for (int i = 0; i < displaySamples; ++i)
            {
                const double pos = static_cast<double> (start)
                                 + (static_cast<double> (i) / static_cast<double> (displaySamples - 1)) * static_cast<double> (std::max (1, span - 1));
                const float v = sampleAtLinear (data, count, pos);
                out[static_cast<size_t> (i)] = v;
                peakOut = std::max (peakOut, std::fabs (v));
            }
        }
    }

    Result analyze (const float* samples, int count, double sampleRate, const Options& opt)
    {
        Result res;
        res.cycle.assign (static_cast<size_t> (displaySamples), 0.0f);

        if (samples == nullptr || count < 64 || sampleRate <= 0.0)
        {
            res.state = LockState::silent;
            res.statusText = "Silent";
            return res;
        }

        // Analyse the most recent up to 8192 samples (enough for >= 4 cycles of 110 Hz at 96 kHz).
        const int tailLen = std::min (count, 8192);
        const float* tail = samples + (count - tailLen);
        const int tailOffset = count - tailLen;

        double sumSq = 0.0;
        double sum = 0.0;
        float peak = 0.0f;
        for (int i = 0; i < tailLen; ++i)
        {
            const float s = std::isfinite (tail[i]) ? tail[i] : 0.0f;
            sum += static_cast<double> (s);
            sumSq += static_cast<double> (s) * static_cast<double> (s);
            peak = std::max (peak, std::fabs (s));
        }
        const float rms = static_cast<float> (std::sqrt (sumSq / static_cast<double> (tailLen)));
        res.rms = rms;
        res.peak = peak;

        if (rms < silenceRms)
        {
            res.state = LockState::silent;
            res.statusText = "Silent";
            return res;
        }

        const double mean = sum / static_cast<double> (tailLen);
        const double minHz = std::clamp (opt.minHz, 20.0, 1000.0);
        const double maxHz = std::clamp (opt.maxHz, minHz + 10.0, sampleRate * 0.25);
        const int minLag = std::max (4, static_cast<int> (std::floor (sampleRate / maxHz)));
        const int maxLag = std::min (tailLen / 2 - 2, static_cast<int> (std::ceil (sampleRate / minHz)));

        if (maxLag <= minLag + 2)
        {
            res.state = LockState::unlocked;
            res.statusText = "Unlocked (window too short)";
            extractRawWindow (samples, count, res.cycle, res.peak);
            return res;
        }

        // Exact O(N log N) YIN CMNDF via FFT cross-correlation on the latest window of size W.
        const int W = std::min (tailLen - maxLag, std::max (maxLag, 2048));
        const int segStart = tailLen - (W + maxLag);
        const int segLen = W + maxLag;

        std::vector<double> x (static_cast<size_t> (segLen), 0.0);
        for (int i = 0; i < segLen; ++i)
        {
            const float s = std::isfinite (tail[segStart + i]) ? tail[segStart + i] : 0.0f;
            x[static_cast<size_t> (i)] = static_cast<double> (s) - mean;
        }

        // Prefix energy for fast E(tau) = sum_{j=0}^{W-1} x[j + tau]^2.
        std::vector<double> prefix (static_cast<size_t> (segLen + 1), 0.0);
        for (int i = 0; i < segLen; ++i)
            prefix[static_cast<size_t> (i + 1)] = prefix[static_cast<size_t> (i)] + x[static_cast<size_t> (i)] * x[static_cast<size_t> (i)];

        const int fftN = nextPow2 (segLen + W);
        std::vector<float> aBuf (static_cast<size_t> (fftN * 2), 0.0f);
        std::vector<float> bBuf (static_cast<size_t> (fftN * 2), 0.0f);
        for (int i = 0; i < W; ++i)
            aBuf[static_cast<size_t> (i * 2)] = static_cast<float> (x[static_cast<size_t> (i)]);
        for (int i = 0; i < segLen; ++i)
            bBuf[static_cast<size_t> (i * 2)] = static_cast<float> (x[static_cast<size_t> (i)]);

        dsp::spectrum::fft (aBuf, fftN);
        dsp::spectrum::fft (bBuf, fftN);

        // Cross-correlation r(tau) = sum_{j=0}^{W-1} a[j] * b[j + tau] = IFFT( conj(FFT(a)) * FFT(b) ).
        // Using forward FFT trick: IFFT(Z) = conj(FFT(conj(Z))) / N.
        std::vector<float> prod (static_cast<size_t> (fftN * 2), 0.0f);
        for (int k = 0; k < fftN; ++k)
        {
            const float ar = aBuf[static_cast<size_t> (k * 2)];
            const float ai = aBuf[static_cast<size_t> (k * 2 + 1)];
            const float br = bBuf[static_cast<size_t> (k * 2)];
            const float bi = bBuf[static_cast<size_t> (k * 2 + 1)];
            // conj(a) * b = (ar*br + ai*bi) + i*(ar*bi - ai*br); conjugate again for inverse via forward FFT
            prod[static_cast<size_t> (k * 2)]     = ar * br + ai * bi;
            prod[static_cast<size_t> (k * 2 + 1)] = -(ar * bi - ai * br);
        }
        dsp::spectrum::fft (prod, fftN);

        const double invN = 1.0 / static_cast<double> (fftN);
        const double e0 = prefix[static_cast<size_t> (W)];
        if (e0 <= 1.0e-12)
        {
            res.state = LockState::silent;
            res.statusText = "Silent";
            return res;
        }

        std::vector<double> diff (static_cast<size_t> (maxLag + 1), 0.0);
        std::vector<double> cmndf (static_cast<size_t> (maxLag + 1), 1.0);
        double runningSum = 0.0;
        for (int tau = 1; tau <= maxLag; ++tau)
        {
            const double eTau = prefix[static_cast<size_t> (tau + W)] - prefix[static_cast<size_t> (tau)];
            const double acf = static_cast<double> (prod[static_cast<size_t> (tau * 2)]) * invN;
            const double d = std::max (0.0, e0 + eTau - 2.0 * acf);
            diff[static_cast<size_t> (tau)] = d;
            runningSum += d;
            cmndf[static_cast<size_t> (tau)] = (runningSum > 1.0e-12) ? (d * static_cast<double> (tau) / runningSum) : 1.0;
        }

        // First local minimum below YIN threshold (prevents octave subharmonic lock), else global min.
        constexpr double yinThreshold = 0.15;
        int bestTau = -1;
        for (int tau = minLag; tau <= maxLag; ++tau)
        {
            if (cmndf[static_cast<size_t> (tau)] < yinThreshold)
            {
                while (tau + 1 <= maxLag && cmndf[static_cast<size_t> (tau + 1)] < cmndf[static_cast<size_t> (tau)])
                    ++tau;
                bestTau = tau;
                break;
            }
        }
        if (bestTau < 0)
        {
            double bestVal = 1.0e9;
            for (int tau = minLag; tau <= maxLag; ++tau)
            {
                if (cmndf[static_cast<size_t> (tau)] < bestVal)
                {
                    bestVal = cmndf[static_cast<size_t> (tau)];
                    bestTau = tau;
                }
            }
        }

        if (bestTau < minLag || bestTau > maxLag)
        {
            res.state = LockState::unlocked;
            res.statusText = "Unlocked (noise / polyphonic)";
            extractRawWindow (samples, count, res.cycle, res.peak);
            return res;
        }

        // Parabolic refinement for sub-sample period accuracy.
        double period = static_cast<double> (bestTau);
        if (bestTau > minLag && bestTau < maxLag)
        {
            const double s0 = cmndf[static_cast<size_t> (bestTau - 1)];
            const double s1 = cmndf[static_cast<size_t> (bestTau)];
            const double s2 = cmndf[static_cast<size_t> (bestTau + 1)];
            const double denom = 2.0 * (s0 - 2.0 * s1 + s2);
            if (std::fabs (denom) > 1.0e-12)
            {
                const double delta = std::clamp ((s0 - s2) / denom, -0.5, 0.5);
                period += delta;
            }
        }

        const double eBest = prefix[static_cast<size_t> (bestTau + W)] - prefix[static_cast<size_t> (bestTau)];
        const double acfBest = static_cast<double> (prod[static_cast<size_t> (bestTau * 2)]) * invN;
        const double normCorr = (e0 * eBest > 1.0e-12) ? (acfBest / std::sqrt (e0 * eBest)) : 0.0;
        const double bestCmndf = cmndf[static_cast<size_t> (bestTau)];

        // Verify consecutive cycle stability and fundamental spectral presence (rejects noise & polyphonic chords).
        double cycleDiffRatio = 1.0;
        double fundamentalRatio = 0.0;
        if (period >= 4.0 && static_cast<double> (tailLen) >= period * 2.0 + 4.0)
        {
            const double endPos = static_cast<double> (tailLen - 1);
            const double startB = endPos - period;
            const double startA = startB - period;
            double diffSq = 0.0;
            double refSq = 0.0;
            double re = 0.0, im = 0.0;
            constexpr int checkPts = 128;
            for (int i = 0; i < checkPts; ++i)
            {
                const double frac = static_cast<double> (i) / static_cast<double> (checkPts);
                const double a = static_cast<double> (sampleAtLinear (tail, tailLen, startA + frac * period)) - mean;
                const double b = static_cast<double> (sampleAtLinear (tail, tailLen, startB + frac * period)) - mean;
                diffSq += (b - a) * (b - a);
                refSq += b * b;
                const double ang = twoPi * frac;
                re += b * std::cos (ang);
                im += b * std::sin (ang);
            }
            if (refSq > 1.0e-12)
            {
                cycleDiffRatio = std::sqrt (diffSq / refSq);
                const double fundAmp = 2.0 * std::hypot (re, im) / static_cast<double> (checkPts);
                const double cycleRms = std::sqrt (refSq / static_cast<double> (checkPts));
                fundamentalRatio = (cycleRms > 1.0e-9) ? (fundAmp / (std::sqrt (2.0) * cycleRms)) : 0.0;
            }
        }

        const bool isLocked = (bestCmndf < 0.16) && (normCorr > 0.85) && (cycleDiffRatio < 0.25) && (fundamentalRatio >= 0.08);
        res.confidence = static_cast<float> (std::clamp (normCorr, 0.0, 1.0));

        if (! isLocked)
        {
            res.state = LockState::unlocked;
            res.statusText = "Unlocked (noise / polyphonic)";
            extractRawWindow (samples, count, res.cycle, res.peak);
            return res;
        }

        res.state = LockState::locked;
        res.periodSamples = period;
        res.frequencyHz = sampleRate / period;
        res.statusText = "Locked";

        // Determine how many consecutive complete cycles to average.
        const int wantCycles = opt.averageCycles ? std::clamp (opt.maxAverageCycles, 1, 8) : 1;
        const int maxFitCycles = std::max (1, static_cast<int> (std::floor ((static_cast<double> (tailLen - 2) - period) / period)));
        const int useCycles = std::min (wantCycles, maxFitCycles);
        res.averagedCycles = useCycles;

        // Fundamental-phase rising-zero-crossing anchor: rock-solid against harmonic distortion jitter.
        const double refEnd = static_cast<double> (tailLen - 2);
        const double refStart = refEnd - period;
        double re = 0.0, im = 0.0;
        constexpr int phasePts = 256;
        for (int i = 0; i < phasePts; ++i)
        {
            const double frac = static_cast<double> (i) / static_cast<double> (phasePts);
            const double v = static_cast<double> (sampleAtLinear (tail, tailLen, refStart + frac * period)) - mean;
            const double ang = twoPi * frac;
            re += v * std::cos (ang);
            im += v * std::sin (ang);
        }
        // Fundamental is A * cos(2*pi*frac - phi) = A * sin(2*pi*frac - phi + pi/2).
        // Rising zero-crossing occurs when 2*pi*frac = phi - pi/2 (mod 2*pi).
        const double phi = std::atan2 (im, re);
        double fracZero = (phi - twoPi * 0.25) / twoPi;
        fracZero -= std::floor (fracZero);

        double anchorTail = refStart - (1.0 - fracZero) * period;
        // Shift backward so `useCycles` complete cycles fit cleanly before `tailLen - 1`.
        while (anchorTail + static_cast<double> (useCycles) * period > static_cast<double> (tailLen - 1))
            anchorTail -= period;
        while (anchorTail < 0.0 && anchorTail + static_cast<double> (useCycles + 1) * period <= static_cast<double> (tailLen - 1))
            anchorTail += period;
        anchorTail = std::max (0.0, anchorTail);

        res.anchorStart = static_cast<double> (tailOffset) + anchorTail;
        extractCycle (samples, count, res.anchorStart, period, useCycles, res.cycle, res.peak);
        return res;
    }

    PairResult analyzePair (const float* preSamples, int preCount,
                            const float* postSamples, int postCount,
                            double sampleRate, const Options& opt)
    {
        PairResult pair;
        pair.after = analyze (postSamples, postCount, sampleRate, opt);

        if (preSamples == nullptr || preCount < 64)
            return pair;

        pair.hasBefore = true;
        if (pair.after.state == LockState::locked && preCount == postCount && pair.after.periodSamples >= 4.0)
        {
            pair.before = pair.after;
            pair.before.cycle.clear();
            extractCycle (preSamples, preCount, pair.after.anchorStart, pair.after.periodSamples,
                          std::max (1, pair.after.averagedCycles), pair.before.cycle, pair.before.peak);
            // Measure pre RMS honestly.
            double sumSq = 0.0;
            const int tailLen = std::min (preCount, 4096);
            const float* t = preSamples + (preCount - tailLen);
            for (int i = 0; i < tailLen; ++i)
                sumSq += static_cast<double> (t[i]) * static_cast<double> (t[i]);
            pair.before.rms = static_cast<float> (std::sqrt (sumSq / static_cast<double> (tailLen)));
            if (pair.before.rms < silenceRms)
            {
                pair.before.state = LockState::silent;
                pair.before.statusText = "Silent";
            }
        }
        else
        {
            pair.before = analyze (preSamples, preCount, sampleRate, opt);
        }
        return pair;
    }

    std::string formatPitchLabel (double frequencyHz)
    {
        if (! std::isfinite (frequencyHz) || frequencyHz <= 0.0)
            return "-- Hz";

        static constexpr std::array<const char*, 12> noteNames {
            "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
        };
        const double midiFloat = 69.0 + 12.0 * std::log2 (frequencyHz / 440.0);
        const int midi = std::clamp (static_cast<int> (std::lround (midiFloat)), 0, 127);
        const int note = midi % 12;
        const int octave = midi / 12 - 1;
        char buf[64] {};
        std::snprintf (buf, sizeof (buf), "%.1f Hz (%s%d)", frequencyHz, noteNames[static_cast<size_t> (note)], octave);
        return buf;
    }
}
