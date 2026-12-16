#include "MvsAnalysisWorker.h"

#include <algorithm>
#include <cmath>

namespace ms::mvs
{
    PreRackCaptureRing::PreRackCaptureRing (int capacitySamples)
        : capacity (std::max (4096, capacitySamples)),
          bufL (static_cast<size_t> (capacity), 0.0f),
          bufR (static_cast<size_t> (capacity), 0.0f)
    {
    }

    void PreRackCaptureRing::reset() noexcept
    {
        writePos.store (0, std::memory_order_release);
    }

    void PreRackCaptureRing::push (const float* left, const float* right, int numSamples, double sampleRate) noexcept
    {
        if (left == nullptr || numSamples <= 0 || capacity <= 0)
            return;

        if (sampleRate >= 8000.0 && sampleRate <= 384000.0)
            lastSampleRate.store (sampleRate, std::memory_order_relaxed);

        uint64_t wp = writePos.load (std::memory_order_relaxed);
        const uint64_t cap = static_cast<uint64_t> (capacity);
        for (int i = 0; i < numSamples; ++i)
        {
            const size_t idx = static_cast<size_t> (wp % cap);
            const float l = std::isfinite (left[i]) ? left[i] : 0.0f;
            const float r = (right != nullptr && std::isfinite (right[i])) ? right[i] : l;
            bufL[idx] = l;
            bufR[idx] = r;
            ++wp;
        }
        writePos.store (wp, std::memory_order_release);
    }

    int PreRackCaptureRing::availableSamples() const noexcept
    {
        const uint64_t wp = writePos.load (std::memory_order_acquire);
        return static_cast<int> (std::min<uint64_t> (wp, static_cast<uint64_t> (capacity)));
    }

    double PreRackCaptureRing::snapshot (std::vector<float>& outLeft, std::vector<float>& outRight, int maxSamples) const
    {
        const uint64_t wp = writePos.load (std::memory_order_acquire);
        const uint64_t avail = std::min<uint64_t> (wp, static_cast<uint64_t> (capacity));
        const int count = static_cast<int> (std::min<uint64_t> (avail, static_cast<uint64_t> (std::max (0, maxSamples))));

        outLeft.resize (static_cast<size_t> (count));
        outRight.resize (static_cast<size_t> (count));
        if (count <= 0)
            return lastSampleRate.load (std::memory_order_relaxed);

        const uint64_t start = wp - static_cast<uint64_t> (count);
        const uint64_t cap = static_cast<uint64_t> (capacity);
        for (int i = 0; i < count; ++i)
        {
            const size_t idx = static_cast<size_t> ((start + static_cast<uint64_t> (i)) % cap);
            outLeft[static_cast<size_t> (i)]  = bufL[idx];
            outRight[static_cast<size_t> (i)] = bufR[idx];
        }
        return lastSampleRate.load (std::memory_order_relaxed);
    }

    // ==============================================================================
    // MvsAnalysisWorker
    // ==============================================================================
    MvsAnalysisWorker::MvsAnalysisWorker()
    {
        workerThread = std::thread ([this] { runLoop(); });
    }

    MvsAnalysisWorker::~MvsAnalysisWorker()
    {
        cancelFlag.store (true, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock (mutex);
            stopping = true;
            pendingJob = nullptr;
        }
        cv.notify_all();
        if (workerThread.joinable())
            workerThread.join();
    }

    void MvsAnalysisWorker::cancelCurrent() noexcept
    {
        epoch.fetch_add (1, std::memory_order_acq_rel);
        cancelFlag.store (true, std::memory_order_release);
    }

    uint64_t MvsAnalysisWorker::requestAnalyze (std::vector<float> left,
                                                std::vector<float> right,
                                                double sampleRate,
                                                ms::dsp::mrVocalStudio::AnalyzeOptions options,
                                                std::function<void (uint64_t, ms::dsp::mrVocalStudio::VocalTakeAnalysis)> callback)
    {
        const uint64_t jobEpoch = epoch.fetch_add (1, std::memory_order_acq_rel) + 1;
        cancelFlag.store (true, std::memory_order_release);

        {
            std::lock_guard<std::mutex> lock (mutex);
            pendingJob = [this, jobEpoch,
                          l = std::move (left),
                          r = std::move (right),
                          sampleRate, options,
                          cb = std::move (callback)] () mutable
            {
                cancelFlag.store (false, std::memory_order_release);
                const int n = static_cast<int> (std::min (l.size(), r.size()));
                auto result = ms::dsp::mrVocalStudio::analyzeVocalTake (
                    n > 0 ? l.data() : nullptr,
                    n > 0 ? r.data() : nullptr,
                    n, sampleRate, options, &cancelFlag);
                if (cb && epoch.load (std::memory_order_acquire) == jobEpoch)
                    cb (jobEpoch, std::move (result));
            };
        }
        cv.notify_one();
        return jobEpoch;
    }

    uint64_t MvsAnalysisWorker::requestKeyFinder (std::vector<float> left,
                                                  std::vector<float> right,
                                                  double sampleRate,
                                                  std::function<void (uint64_t, ms::dsp::mrVocalStudio::AudioKeyAnalysis)> callback)
    {
        const uint64_t jobEpoch = epoch.fetch_add (1, std::memory_order_acq_rel) + 1;
        cancelFlag.store (true, std::memory_order_release);

        {
            std::lock_guard<std::mutex> lock (mutex);
            pendingJob = [this, jobEpoch,
                          l = std::move (left),
                          r = std::move (right),
                          sampleRate,
                          cb = std::move (callback)] () mutable
            {
                cancelFlag.store (false, std::memory_order_release);
                const int n = static_cast<int> (std::min (l.size(), r.size()));
                auto result = ms::dsp::mrVocalStudio::detectAudioKey (
                    n > 0 ? l.data() : nullptr,
                    n > 0 ? r.data() : nullptr,
                    n, sampleRate, &cancelFlag);
                if (cb && epoch.load (std::memory_order_acquire) == jobEpoch)
                    cb (jobEpoch, std::move (result));
            };
        }
        cv.notify_one();
        return jobEpoch;
    }

    uint64_t MvsAnalysisWorker::requestReferenceMatch (
        std::vector<float> userL,
        std::vector<float> userR,
        std::vector<float> refL,
        std::vector<float> refR,
        double sampleRate,
        ms::dsp::mrVocalStudio::RackState baselineState,
        std::array<float, ms::dsp::mrVocalStudio::paramCount> baselineOuter,
        ms::dsp::mrVocalStudio::ReferenceMatchOptions options,
        std::function<void (uint64_t, ms::dsp::mrVocalStudio::ReferenceMatchReport)> callback)
    {
        const uint64_t jobEpoch = epoch.fetch_add (1, std::memory_order_acq_rel) + 1;
        cancelFlag.store (true, std::memory_order_release);

        {
            std::lock_guard<std::mutex> lock (mutex);
            pendingJob = [this, jobEpoch,
                          ul = std::move (userL), ur = std::move (userR),
                          rl = std::move (refL), rr = std::move (refR),
                          sampleRate,
                          state = std::move (baselineState),
                          outer = baselineOuter,
                          options,
                          cb = std::move (callback)] () mutable
            {
                cancelFlag.store (false, std::memory_order_release);
                const int un = static_cast<int> (std::min (ul.size(), ur.size()));
                const int rn = static_cast<int> (std::min (rl.size(), rr.size()));
                auto result = ms::dsp::mrVocalStudio::computeReferenceMatch (
                    un > 0 ? ul.data() : nullptr,
                    un > 0 ? ur.data() : nullptr,
                    un,
                    rn > 0 ? rl.data() : nullptr,
                    rn > 0 ? rr.data() : nullptr,
                    rn,
                    sampleRate,
                    state,
                    outer,
                    options,
                    &cancelFlag);
                if (cb && epoch.load (std::memory_order_acquire) == jobEpoch)
                    cb (jobEpoch, std::move (result));
            };
        }
        cv.notify_one();
        return jobEpoch;
    }

    void MvsAnalysisWorker::runLoop()
    {
        while (true)
        {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lock (mutex);
                cv.wait (lock, [this] { return stopping || pendingJob != nullptr; });
                if (stopping)
                    return;
                job = std::move (pendingJob);
                pendingJob = nullptr;
            }
            busy.store (true, std::memory_order_release);
            if (job)
                job();
            busy.store (false, std::memory_order_release);
        }
    }
}
