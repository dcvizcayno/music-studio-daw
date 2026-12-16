#pragma once

#include <ms/dsp/MrVocalStudio.h>
#include <ms/dsp/MrVocalStudioAnalysis.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace ms::mvs
{
    /** Lock-free bounded pre-rack stereo capture ring buffer.
        Audio thread calls push() with zero allocation and zero locks.
        Non-audio thread calls snapshot() to copy the most recent captured audio. */
    class PreRackCaptureRing
    {
    public:
        explicit PreRackCaptureRing (int capacitySamples = 48000 * 10);

        void reset() noexcept;

        /** Audio-thread safe: zero allocation, zero locks, noexcept. */
        void push (const float* left, const float* right, int numSamples, double sampleRate) noexcept;

        /** Non-audio thread: copies up to maxSamples of the most recent audio. Returns sample rate. */
        double snapshot (std::vector<float>& outLeft, std::vector<float>& outRight, int maxSamples) const;

        [[nodiscard]] int availableSamples() const noexcept;

    private:
        int capacity = 0;
        std::vector<float> bufL;
        std::vector<float> bufR;
        std::atomic<uint64_t> writePos { 0 };
        std::atomic<double> lastSampleRate { 48000.0 };
    };

    /** Bounded single-thread background worker with cancellation token and epoch counter
        for local Smart Vocal Analyze, Smart Key Finder, and Full-Chain Reference Match. */
    class MvsAnalysisWorker
    {
    public:
        MvsAnalysisWorker();
        ~MvsAnalysisWorker();

        MvsAnalysisWorker (const MvsAnalysisWorker&) = delete;
        MvsAnalysisWorker& operator= (const MvsAnalysisWorker&) = delete;

        uint64_t requestAnalyze (std::vector<float> left,
                                 std::vector<float> right,
                                 double sampleRate,
                                 ms::dsp::mrVocalStudio::AnalyzeOptions options,
                                 std::function<void (uint64_t, ms::dsp::mrVocalStudio::VocalTakeAnalysis)> callback);

        uint64_t requestKeyFinder (std::vector<float> left,
                                   std::vector<float> right,
                                   double sampleRate,
                                   std::function<void (uint64_t, ms::dsp::mrVocalStudio::AudioKeyAnalysis)> callback);

        uint64_t requestReferenceMatch (std::vector<float> userL,
                                        std::vector<float> userR,
                                        std::vector<float> refL,
                                        std::vector<float> refR,
                                        double sampleRate,
                                        ms::dsp::mrVocalStudio::RackState baselineState,
                                        std::array<float, ms::dsp::mrVocalStudio::paramCount> baselineOuter,
                                        ms::dsp::mrVocalStudio::ReferenceMatchOptions options,
                                        std::function<void (uint64_t, ms::dsp::mrVocalStudio::ReferenceMatchReport)> callback);

        void cancelCurrent() noexcept;
        [[nodiscard]] bool isBusy() const noexcept { return busy.load (std::memory_order_acquire); }
        [[nodiscard]] uint64_t currentEpoch() const noexcept { return epoch.load (std::memory_order_acquire); }

    private:
        void runLoop();

        std::mutex mutex;
        std::condition_variable cv;
        bool stopping = false;
        std::function<void()> pendingJob;

        std::atomic<bool> cancelFlag { false };
        std::atomic<bool> busy { false };
        std::atomic<uint64_t> epoch { 0 };
        std::thread workerThread;
    };
}
