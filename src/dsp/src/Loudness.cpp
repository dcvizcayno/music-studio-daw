#include <ms/dsp/Loudness.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ms::dsp
{
    namespace
    {
        float energyToLufs (double meanSquare) noexcept
        {
            return meanSquare > 1.0e-12 ? static_cast<float> (-0.691 + 10.0 * std::log10 (meanSquare)) : LoudnessReading::silence;
        }
    }

    void LoudnessMeter::prepare (double newSampleRate)
    {
        sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
        stepLength = std::max (1, static_cast<int> (std::lround (sampleRate * 0.1)));

        // K-weighting: the BS.1770 pre-filter (high shelf, about +4 dB above 1.5 kHz) and RLB
        // high-pass, re-derived for any sample rate from their analog prototypes.
        const auto pi = std::numbers::pi;
        {
            const double f0 = 1681.974450955533, gainDb = 3.999843853973347, q = 0.7071752369554196;
            const auto k = std::tan (pi * f0 / sampleRate);
            const auto vh = std::pow (10.0, gainDb / 20.0), vb = std::pow (vh, 0.4996667741545416);
            const auto a0 = 1.0 + k / q + k * k;
            for (auto& b : shelf)
            {
                b.b0 = (vh + vb * k / q + k * k) / a0;
                b.b1 = 2.0 * (k * k - vh) / a0;
                b.b2 = (vh - vb * k / q + k * k) / a0;
                b.a1 = 2.0 * (k * k - 1.0) / a0;
                b.a2 = (1.0 - k / q + k * k) / a0;
            }
        }
        {
            const double f0 = 38.13547087602444, q = 0.5003270373238773;
            const auto k = std::tan (pi * f0 / sampleRate);
            const auto a0 = 1.0 + k / q + k * k;
            for (auto& b : highPass)
            {
                b.b0 = 1.0; b.b1 = -2.0; b.b2 = 1.0;
                b.a1 = 2.0 * (k * k - 1.0) / a0;
                b.a2 = (1.0 - k / q + k * k) / a0;
            }
        }

        // True peak: 4x polyphase interpolator, Blackman-windowed sinc, 12 taps per phase.
        // Above 96 kHz the signal is already oversampled enough; one phase is used.
        const int phases = sampleRate >= 176400.0 ? 1 : sampleRate >= 88200.0 ? 2 : 4;
        tpPhases.assign (static_cast<size_t> (phases), {});
        const int length = tpTaps * phases;
        for (int p = 0; p < phases; ++p)
        {
            double sum = 0.0;
            for (int j = 0; j < tpTaps; ++j)
            {
                const int m = p + j * phases;
                const auto t = (m - (length - 1) / 2.0) / phases;
                const auto sinc = std::abs (t) < 1.0e-9 ? 1.0 : std::sin (pi * t) / (pi * t);
                const auto w = 0.42 - 0.5 * std::cos (2 * pi * (m + 0.5) / length) + 0.08 * std::cos (4 * pi * (m + 0.5) / length);
                tpPhases[static_cast<size_t> (p)][static_cast<size_t> (j)] = static_cast<float> (sinc * w);
                sum += sinc * w;
            }
            for (auto& c : tpPhases[static_cast<size_t> (p)])
                c = static_cast<float> (c / (sum != 0.0 ? sum : 1.0));
        }

        resetState();
    }

    void LoudnessMeter::resetState() noexcept
    {
        for (auto& b : shelf) b.z1 = b.z2 = 0.0;
        for (auto& b : highPass) b.z1 = b.z2 = 0.0;
        stepFill = 0;
        stepEnergy = 0.0;
        steps.fill (0.0);
        stepIndex = stepsSeen = 0;
        binCount.fill (0);
        binEnergy.fill (0.0);
        rangeCount.fill (0);
        rangeEnergy.fill (0.0);
        rangeOut.store (0.0f);
        for (auto& h : tpHistory) h.fill (0.0f);
        tpPos = 0;
        maxTruePeak = 0.0f;
        momentaryOut.store (LoudnessReading::silence);
        shortTermOut.store (LoudnessReading::silence);
        integratedOut.store (LoudnessReading::silence);
        maxMomentaryOut.store (LoudnessReading::silence);
        maxShortTermOut.store (LoudnessReading::silence);
        truePeakOut.store (-120.0f);
    }

    float LoudnessMeter::truePeakOf (float sample, int channel) noexcept
    {
        auto& h = tpHistory[static_cast<size_t> (channel)];
        h[static_cast<size_t> (tpPos)] = sample;
        float peak = std::fabs (sample);
        for (const auto& phase : tpPhases)
        {
            float acc = 0.0f;
            int idx = tpPos;
            for (int j = 0; j < tpTaps; ++j)
            {
                acc += h[static_cast<size_t> (idx)] * phase[static_cast<size_t> (j)];
                if (--idx < 0) idx = tpTaps - 1;
            }
            peak = std::max (peak, std::fabs (acc));
        }
        return peak;
    }

    void LoudnessMeter::process (const float* left, const float* right, int numSamples) noexcept
    {
        if (resetRequested.exchange (false))
            resetState();
        if (left == nullptr || right == nullptr || tpPhases.empty())
            return;

        for (int i = 0; i < numSamples; ++i)
        {
            const auto kl = highPass[0].run (shelf[0].run (left[i]));
            const auto kr = highPass[1].run (shelf[1].run (right[i]));
            stepEnergy += kl * kl + kr * kr;

            maxTruePeak = std::max ({ maxTruePeak, truePeakOf (left[i], 0), truePeakOf (right[i], 1) });
            if (++tpPos >= tpTaps) tpPos = 0;

            if (++stepFill >= stepLength)
                finishStep();
        }
        truePeakOut.store (maxTruePeak > 0.0f ? 20.0f * std::log10 (maxTruePeak) : -120.0f, std::memory_order_relaxed);
    }

    void LoudnessMeter::finishStep() noexcept
    {
        steps[static_cast<size_t> (stepIndex)] = stepEnergy / stepLength;
        stepIndex = (stepIndex + 1) % stepsPerShortTerm;
        stepsSeen = std::min (stepsSeen + 1, 1 << 30);
        stepFill = 0;
        stepEnergy = 0.0;

        auto meanOfLast = [this] (int count)
        {
            count = std::min (count, std::min (stepsSeen, stepsPerShortTerm));
            double sum = 0.0;
            for (int k = 1; k <= count; ++k)
                sum += steps[static_cast<size_t> ((stepIndex - k + stepsPerShortTerm) % stepsPerShortTerm)];
            return count > 0 ? sum / count : 0.0;
        };

        const auto block = meanOfLast (stepsPerMomentary);
        const auto shortTermEnergy = meanOfLast (stepsPerShortTerm);
        momentaryOut.store (energyToLufs (block), std::memory_order_relaxed);
        shortTermOut.store (energyToLufs (shortTermEnergy), std::memory_order_relaxed);

        // Only full windows count: a part-filled one at the start could hold a level the song never keeps.
        const auto keepHighest = [] (std::atomic<float>& highest, float lufs)
        {
            if (lufs > highest.load (std::memory_order_relaxed))
                highest.store (lufs, std::memory_order_relaxed);
        };
        if (stepsSeen >= stepsPerMomentary)
            keepHighest (maxMomentaryOut, energyToLufs (block));
        if (stepsSeen >= stepsPerShortTerm)
        {
            keepHighest (maxShortTermOut, energyToLufs (shortTermEnergy));
            updateRange (shortTermEnergy);
        }

        if (stepsSeen < stepsPerMomentary)
            return;

        // Integrated: every 400 ms block (75% overlap) above the absolute gate enters the histogram.
        const auto blockLufs = energyToLufs (block);
        if (blockLufs >= -70.0f)
        {
            const auto bin = std::clamp (static_cast<int> ((blockLufs + 70.0f) * 10.0f), 0, histogramBins - 1);
            ++binCount[static_cast<size_t> (bin)];
            binEnergy[static_cast<size_t> (bin)] += block;
        }

        double total = 0.0;
        std::uint64_t count = 0;
        for (int b = 0; b < histogramBins; ++b)
        {
            total += binEnergy[static_cast<size_t> (b)];
            count += binCount[static_cast<size_t> (b)];
        }
        if (count == 0)
            return;

        const auto relativeGate = energyToLufs (total / static_cast<double> (count)) - 10.0f;
        double gated = 0.0;
        std::uint64_t gatedCount = 0;
        for (int b = 0; b < histogramBins; ++b)
            if (-70.0f + (static_cast<float> (b) + 0.5f) * 0.1f >= relativeGate)
            {
                gated += binEnergy[static_cast<size_t> (b)];
                gatedCount += binCount[static_cast<size_t> (b)];
            }
        if (gatedCount > 0)
            integratedOut.store (energyToLufs (gated / static_cast<double> (gatedCount)), std::memory_order_relaxed);
    }

    void LoudnessMeter::updateRange (double shortTermEnergy) noexcept
    {
        // EBU Tech 3342: every short-term value above -70 LUFS; then keep those within 20 LU of
        // their energy mean; the range is the 95th minus the 10th percentile of what is left.
        const auto lufs = energyToLufs (shortTermEnergy);
        if (lufs < -70.0f)
            return;
        const auto bin = std::clamp (static_cast<int> ((lufs + 70.0f) * 10.0f), 0, histogramBins - 1);
        ++rangeCount[static_cast<size_t> (bin)];
        rangeEnergy[static_cast<size_t> (bin)] += shortTermEnergy;

        double total = 0.0;
        std::uint64_t count = 0;
        for (int b = 0; b < histogramBins; ++b)
        {
            total += rangeEnergy[static_cast<size_t> (b)];
            count += rangeCount[static_cast<size_t> (b)];
        }
        const auto gate = energyToLufs (total / static_cast<double> (count)) - 20.0f;
        const auto firstBin = std::clamp (static_cast<int> (std::ceil ((gate + 70.0f) * 10.0f - 0.5f)), 0, histogramBins - 1);

        std::uint64_t kept = 0;
        for (int b = firstBin; b < histogramBins; ++b)
            kept += rangeCount[static_cast<size_t> (b)];
        if (kept < 2)
        {
            rangeOut.store (0.0f, std::memory_order_relaxed);
            return;
        }

        auto percentileBin = [&] (double fraction)
        {
            const auto target = static_cast<std::uint64_t> (std::ceil (fraction * static_cast<double> (kept)));
            std::uint64_t seen = 0;
            for (int b = firstBin; b < histogramBins; ++b)
            {
                seen += rangeCount[static_cast<size_t> (b)];
                if (seen >= std::max<std::uint64_t> (target, 1))
                    return b;
            }
            return histogramBins - 1;
        };
        const auto low = percentileBin (0.10), high = percentileBin (0.95);
        rangeOut.store (static_cast<float> (high - low) * 0.1f, std::memory_order_relaxed);
    }

    LoudnessReading LoudnessMeter::reading() const noexcept
    {
        LoudnessReading r { momentaryOut.load (std::memory_order_relaxed), shortTermOut.load (std::memory_order_relaxed),
                            integratedOut.load (std::memory_order_relaxed), truePeakOut.load (std::memory_order_relaxed) };
        r.range = rangeOut.load (std::memory_order_relaxed);
        r.maxMomentary = maxMomentaryOut.load (std::memory_order_relaxed);
        r.maxShortTerm = maxShortTermOut.load (std::memory_order_relaxed);
        return r;
    }
}
