#include "TranslationAnalysis.h"

#include <ms/dsp/Spectrum.h>

#include <algorithm>
#include <cmath>

namespace ms::app
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;
        constexpr float kFloorDb = -96.0f;
    }

    TranslationAnalysis::TranslationAnalysis()
        : juce::Thread ("MrTranslateAnalysis")
    {
        hannWindow.resize (static_cast<std::size_t> (fftSize));
        for (int i = 0; i < fftSize; ++i)
            hannWindow[static_cast<std::size_t> (i)] = 0.5f * (1.0f - std::cos (static_cast<float> (2.0 * kPi * i / (fftSize - 1))));

        fftBufL.assign (static_cast<std::size_t> (fftSize * 2), 0.0f);
        fftBufR.assign (static_cast<std::size_t> (fftSize * 2), 0.0f);
        binDbMon.assign (static_cast<std::size_t> (fftSize / 2 + 1), kFloorDb);
        binDbMix.assign (static_cast<std::size_t> (fftSize / 2 + 1), kFloorDb);
        binDbRef.assign (static_cast<std::size_t> (fftSize / 2 + 1), kFloorDb);

        smoothed.monitoredDb.fill (kFloorDb);
        smoothed.mixDb.fill (kFloorDb);
        smoothed.refDb.fill (kFloorDb);
        published = smoothed;
    }

    TranslationAnalysis::~TranslationAnalysis()
    {
        setRunning (false);
    }

    double TranslationAnalysis::pointFrequencyHz (int i) noexcept
    {
        const double t = static_cast<double> (std::clamp (i, 0, displayPoints - 1))
                         / static_cast<double> (displayPoints - 1);
        return 20.0 * std::pow (1000.0, t); // 20 Hz .. 20 kHz
    }

    void TranslationAnalysis::setRunning (bool shouldRun)
    {
        if (shouldRun)
        {
            if (! runningFlag.exchange (true, std::memory_order_acq_rel))
                startThread (juce::Thread::Priority::low);
        }
        else
        {
            runningFlag.store (false, std::memory_order_release);
            {
                const std::scoped_lock lock (jobMutex);
                pending.valid = false;
            }
            signalThreadShouldExit();
            wakeEvent.signal();
            stopThread (1500);
        }
    }

    void TranslationAnalysis::clearHistory()
    {
        clearRequested.store (true, std::memory_order_release);
        {
            const std::scoped_lock lock (resultMutex);
            published.monitoredDb.fill (kFloorDb);
            published.mixDb.fill (kFloorDb);
            published.refDb.fill (kFloorDb);
            published.hasMonitored = false;
            published.hasMix = false;
            published.hasRef = false;
            ++published.revision;
        }
        wakeEvent.signal();
    }

    void TranslationAnalysis::submit (dsp::TranslateMonitor::AnalysisTap&& tap,
                                      const dsp::TranslateProfile& profile,
                                      bool active,
                                      bool compareTab)
    {
        if (! runningFlag.load (std::memory_order_acquire))
            return;
        {
            const std::scoped_lock lock (jobMutex);
            pending.tap = std::move (tap);
            pending.profile = profile;
            pending.active = active;
            pending.compareTab = compareTab;
            pending.valid = true;
        }
        wakeEvent.signal();
    }

    TranslationAnalysis::Curves TranslationAnalysis::latestCurves() const
    {
        const std::scoped_lock lock (resultMutex);
        return published;
    }

    void TranslationAnalysis::computeStereoPowerBins (const std::vector<float>& left,
                                                      const std::vector<float>& right,
                                                      std::vector<float>& outBinDb)
    {
        std::fill (fftBufL.begin(), fftBufL.end(), 0.0f);
        std::fill (fftBufR.begin(), fftBufR.end(), 0.0f);

        const int avail = static_cast<int> (std::min (left.size(), right.size()));
        const int take = std::min (avail, fftSize);
        const int srcStart = avail - take;
        const int dstStart = fftSize - take;

        for (int i = 0; i < take; ++i)
        {
            const float w = hannWindow[static_cast<std::size_t> (dstStart + i)];
            fftBufL[static_cast<std::size_t> ((dstStart + i) * 2)] = left[static_cast<std::size_t> (srcStart + i)] * w;
            fftBufR[static_cast<std::size_t> ((dstStart + i) * 2)] = right[static_cast<std::size_t> (srcStart + i)] * w;
        }

        dsp::spectrum::fft (fftBufL, fftSize);
        dsp::spectrum::fft (fftBufR, fftSize);

        // Coherent gain of Hann window is 0.5; single-sided scale = 4 / N for peak sine -> 0 dBFS.
        const double invScale = 4.0 / static_cast<double> (fftSize);
        const double invScaleSq = invScale * invScale;
        const int bins = fftSize / 2 + 1;

        for (int k = 0; k < bins; ++k)
        {
            const double reL = fftBufL[static_cast<std::size_t> (k * 2)];
            const double imL = fftBufL[static_cast<std::size_t> (k * 2 + 1)];
            const double reR = fftBufR[static_cast<std::size_t> (k * 2)];
            const double imR = fftBufR[static_cast<std::size_t> (k * 2 + 1)];
            const double pwr = 0.5 * ((reL * reL + imL * imL) + (reR * reR + imR * imR)) * invScaleSq;
            outBinDb[static_cast<std::size_t> (k)] = pwr > 1.0e-10
                                                         ? static_cast<float> (std::max<double> (kFloorDb, 10.0 * std::log10 (pwr)))
                                                         : kFloorDb;
        }
    }

    void TranslationAnalysis::mapToLogDisplay (const std::vector<float>& binDb, double sampleRate,
                                               std::array<float, displayPoints>& outDb) const noexcept
    {
        const double sr = (sampleRate >= 8000.0) ? sampleRate : 48000.0;
        const int maxBin = static_cast<int> (binDb.size()) - 1;
        const double binHz = sr / static_cast<double> (fftSize);
        constexpr double halfBandFactor = 1.0594630943592953; // 1/12 octave half-width (~1/6 oct band)

        for (int i = 0; i < displayPoints; ++i)
        {
            const double f = pointFrequencyHz (i);
            const int lo = std::clamp (static_cast<int> (std::floor ((f / halfBandFactor) / binHz)), 1, maxBin);
            const int hi = std::clamp (static_cast<int> (std::ceil ((f * halfBandFactor) / binHz)), lo, maxBin);
            float peak = kFloorDb;
            for (int b = lo; b <= hi; ++b)
                peak = std::max (peak, binDb[static_cast<std::size_t> (b)]);
            outDb[static_cast<std::size_t> (i)] = peak;
        }
    }

    void TranslationAnalysis::run()
    {
        while (! threadShouldExit())
        {
            wakeEvent.wait (100);
            if (threadShouldExit())
                break;

            if (clearRequested.exchange (false, std::memory_order_acq_rel))
            {
                smoothed.monitoredDb.fill (kFloorDb);
                smoothed.mixDb.fill (kFloorDb);
                smoothed.refDb.fill (kFloorDb);
                smoothed.hasMonitored = false;
                smoothed.hasMix = false;
                smoothed.hasRef = false;
            }

            PendingJob job;
            {
                const std::scoped_lock lock (jobMutex);
                if (! pending.valid)
                    continue;
                job = std::move (pending);
                pending.valid = false;
            }

            if (job.tap.monitoredL.empty())
                continue;

            const double sr = job.tap.sampleRate;
            std::array<float, displayPoints> rawMon {};
            std::array<float, displayPoints> rawMix {};
            std::array<float, displayPoints> rawRef {};
            rawMon.fill (kFloorDb);
            rawMix.fill (kFloorDb);
            rawRef.fill (kFloorDb);

            computeStereoPowerBins (job.tap.monitoredL, job.tap.monitoredR, binDbMon);
            mapToLogDisplay (binDbMon, sr, rawMon);

            bool hasMixData = false;
            bool hasRefData = false;
            if (job.compareTab)
            {
                computeStereoPowerBins (job.tap.mixL, job.tap.mixR, binDbMix);
                mapToLogDisplay (binDbMix, sr, rawMix);
                hasMixData = true;

                if (job.tap.hasReference && ! job.tap.refL.empty())
                {
                    computeStereoPowerBins (job.tap.refL, job.tap.refR, binDbRef);
                    mapToLogDisplay (binDbRef, sr, rawRef);
                    hasRefData = true;
                }

                // Analyze both Mix and Reference under the exact same active profile curve (Spec §7).
                if (job.active)
                {
                    const auto chain = dsp::computeTranslateFilterChain (job.profile, sr);
                    for (int i = 0; i < displayPoints; ++i)
                    {
                        const float respDb = static_cast<float> (dsp::evaluateTranslateResponseDb (chain, pointFrequencyHz (i), sr));
                        rawMix[static_cast<std::size_t> (i)] = std::max (kFloorDb, rawMix[static_cast<std::size_t> (i)] + respDb);
                        if (hasRefData)
                            rawRef[static_cast<std::size_t> (i)] = std::max (kFloorDb, rawRef[static_cast<std::size_t> (i)] + respDb);
                    }
                }
            }

            constexpr float smooth = 0.38f;
            for (int i = 0; i < displayPoints; ++i)
            {
                const auto idx = static_cast<std::size_t> (i);
                smoothed.monitoredDb[idx] = smoothed.hasMonitored
                                                ? (smoothed.monitoredDb[idx] + smooth * (rawMon[idx] - smoothed.monitoredDb[idx]))
                                                : rawMon[idx];
                if (hasMixData)
                {
                    smoothed.mixDb[idx] = smoothed.hasMix
                                              ? (smoothed.mixDb[idx] + smooth * (rawMix[idx] - smoothed.mixDb[idx]))
                                              : rawMix[idx];
                }
                if (hasRefData)
                {
                    smoothed.refDb[idx] = smoothed.hasRef
                                              ? (smoothed.refDb[idx] + smooth * (rawRef[idx] - smoothed.refDb[idx]))
                                              : rawRef[idx];
                }
            }
            smoothed.hasMonitored = true;
            if (hasMixData)
                smoothed.hasMix = true;
            smoothed.hasRef = hasRefData;
            ++smoothed.revision;

            {
                const std::scoped_lock lock (resultMutex);
                published = smoothed;
            }
        }
    }
}
