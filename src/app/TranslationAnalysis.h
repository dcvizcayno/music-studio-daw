#pragma once

#include <ms/dsp/TranslateMonitor.h>
#include <ms/dsp/TranslateProfiles.h>

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace ms::app
{
    /** Bounded background FFT worker for Mr Translate Response & Compare graphs (ADR-0200).
        Uses a single reusable Hann-windowed stereo power spectrum buffer (4096 pts), drops
        stale snapshots under load, and stops cleanly whenever Mr Translate is hidden or closed. */
    class TranslationAnalysis final : private juce::Thread
    {
    public:
        static constexpr int fftSize = 4096;
        static constexpr int displayPoints = 160;

        struct Curves
        {
            std::array<float, displayPoints> monitoredDb {};
            std::array<float, displayPoints> mixDb {};
            std::array<float, displayPoints> refDb {};
            bool hasMonitored = false;
            bool hasMix = false;
            bool hasRef = false;
            std::uint64_t revision = 0;
        };

        TranslationAnalysis();
        ~TranslationAnalysis() override;

        /** Starts or stops the background worker. Stopping clears pending work immediately. */
        void setRunning (bool shouldRun);
        [[nodiscard]] bool isRunning() const noexcept { return runningFlag.load (std::memory_order_acquire); }

        /** Clears displayed curves (e.g., on source change, seek discontinuity, or close). */
        void clearHistory();

        /** Submits the latest tap snapshot (overwrites any unprocessed pending job so work never queues). */
        void submit (dsp::TranslateMonitor::AnalysisTap&& tap,
                     const dsp::TranslateProfile& profile,
                     bool active,
                     bool compareTab);

        /** Message thread: reads the latest published display curves without blocking audio. */
        [[nodiscard]] Curves latestCurves() const;

        /** Frequency in Hz of display point index `i` in [0, displayPoints - 1] (log 20..20000 Hz). */
        [[nodiscard]] static double pointFrequencyHz (int i) noexcept;

    private:
        struct PendingJob
        {
            dsp::TranslateMonitor::AnalysisTap tap;
            dsp::TranslateProfile profile {};
            bool active = false;
            bool compareTab = false;
            bool valid = false;
        };

        void run() override;
        void computeStereoPowerBins (const std::vector<float>& left, const std::vector<float>& right,
                                     std::vector<float>& outBinDb);
        void mapToLogDisplay (const std::vector<float>& binDb, double sampleRate,
                              std::array<float, displayPoints>& outDb) const noexcept;

        // Reusable worker buffers (allocated once in constructor)
        std::vector<float> hannWindow;
        std::vector<float> fftBufL;
        std::vector<float> fftBufR;
        std::vector<float> binDbMon;
        std::vector<float> binDbMix;
        std::vector<float> binDbRef;
        Curves smoothed {};

        mutable std::mutex jobMutex;
        PendingJob pending;
        std::atomic<bool> clearRequested { false };
        std::atomic<bool> runningFlag { false };
        juce::WaitableEvent wakeEvent;

        mutable std::mutex resultMutex;
        Curves published {};
    };
}
