#include <ms/core/CallbackStats.h>

#include <algorithm>
#include <cmath>

namespace ms::core
{
    namespace
    {
        constexpr auto relaxed = std::memory_order_relaxed;

        // Only the audio thread writes, so a plain load and store is enough (no read-modify-write).
        template <typename T>
        void add (std::atomic<T>& value, T amount) noexcept { value.store (value.load (relaxed) + amount, relaxed); }

        void raise (std::atomic<double>& value, double candidate) noexcept
        {
            if (candidate > value.load (relaxed))
                value.store (candidate, relaxed);
        }
    }

    void CallbackStats::clear() noexcept
    {
        callbacks.store (0, relaxed);
        missed.store (0, relaxed);
        late.store (0, relaxed);
        loadSum.store (0.0, relaxed);
        maxLoad.store (0.0, relaxed);
        worstDelay.store (0.0, relaxed);
        for (auto& b : bins)
            b.store (0, relaxed);
    }

    void CallbackStats::prepare (double sampleRate) noexcept
    {
        msPerSample = sampleRate > 0.0 ? 1000.0 / sampleRate : 0.0;
        previousStartMs = -1.0;   // the pause while the device was closed is not a late callback
        previousMissed = false;
        resetWanted.store (false, relaxed);
        clear();
    }

    void CallbackStats::begin (double nowMs) noexcept
    {
        if (resetWanted.exchange (false, std::memory_order_acquire))
            clear();

        startedMs = nowMs;
        if (previousStartMs >= 0.0 && previousBufferMs > 0.0 && ! previousMissed)
        {
            const auto delay = (nowMs - previousStartMs) - previousBufferMs;
            if (delay > previousBufferMs * lateShare)
            {
                add<std::uint64_t> (late, 1);
                raise (worstDelay, delay);
            }
        }
        previousStartMs = nowMs;
    }

    void CallbackStats::end (double nowMs, int numSamples) noexcept
    {
        const auto bufferMs = numSamples * msPerSample;
        previousBufferMs = bufferMs;
        previousMissed = false;
        if (bufferMs <= 0.0)
            return;

        const auto load = std::max (0.0, nowMs - startedMs) / bufferMs;
        previousMissed = load > 1.0;
        if (previousMissed)
            add<std::uint64_t> (missed, 1);
        add (loadSum, load);
        raise (maxLoad, load);
        const auto bin = static_cast<int> (std::min (load * 100.0 / binPercent, static_cast<double> (numBins - 1)));
        add<std::uint64_t> (bins[static_cast<std::size_t> (bin)], 1);
        add<std::uint64_t> (callbacks, 1);
    }

    CallbackStats::Reading CallbackStats::read() const noexcept
    {
        Reading r;
        r.callbacks = callbacks.load (relaxed);
        r.missed = missed.load (relaxed);
        r.late = late.load (relaxed);
        r.maxLoad = maxLoad.load (relaxed);
        r.worstDelayMs = worstDelay.load (relaxed);
        std::uint64_t total = 0;
        for (std::size_t i = 0; i < bins.size(); ++i)
            total += r.histogram[i] = bins[i].load (relaxed);
        if (r.callbacks > 0)
            r.averageLoad = loadSum.load (relaxed) / static_cast<double> (r.callbacks);
        if (total > 0)
        {
            const auto wanted = total - total / 100;   // at least 99 % of the callbacks
            std::uint64_t seen = 0;
            for (std::size_t i = 0; i < bins.size(); ++i)
                if ((seen += r.histogram[i]) >= wanted)
                {
                    // The bin's upper edge, but never above the real maximum.
                    r.p99Load = i + 1 == bins.size() ? r.maxLoad
                                                     : std::min (r.maxLoad, static_cast<double> ((i + 1) * binPercent) / 100.0);
                    break;
                }
        }
        return r;
    }
}
