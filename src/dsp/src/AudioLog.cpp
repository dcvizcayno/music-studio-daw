#include <ms/dsp/AudioLog.h>

#include <algorithm>
#include <cmath>

namespace ms::dsp
{
    /** Holds the buffer for the message thread (spins: the audio thread only ever try-locks). */
    class AudioLog::Hold
    {
    public:
        explicit Hold (std::atomic_flag& f) noexcept : flag (f)
        {
            while (flag.test_and_set (std::memory_order_acquire))
            {
            }
        }
        ~Hold() { flag.clear (std::memory_order_release); }
        Hold (const Hold&) = delete;
        Hold& operator= (const Hold&) = delete;

    private:
        std::atomic_flag& flag;
    };

    void AudioLog::setCapacity (std::int64_t frames)
    {
        frames = std::max<std::int64_t> (0, frames);
        if (frames == capacity())
            return;

        // Allocate first (no lock held), then copy the newest frames across and swap under the lock.
        std::vector<float> newLeft (static_cast<size_t> (frames)), newRight (static_cast<size_t> (frames));
        Hold hold (busy);
        const auto oldCap = cap.load (std::memory_order_relaxed);
        const auto keep = std::min (total.load (std::memory_order_relaxed), frames);
        for (std::int64_t i = 0; i < keep; ++i)
        {
            const auto from = ((writePos - keep + i) % oldCap + oldCap) % oldCap;
            newLeft[static_cast<size_t> (i)] = left[static_cast<size_t> (from)];
            newRight[static_cast<size_t> (i)] = right[static_cast<size_t> (from)];
        }
        left.swap (newLeft);
        right.swap (newRight);
        writePos = frames > 0 ? keep % frames : 0;
        total.store (keep, std::memory_order_relaxed);
        cap.store (frames, std::memory_order_release);
    }

    void AudioLog::write (const float* leftCh, const float* rightCh, int numFrames) noexcept
    {
        if (numFrames <= 0 || leftCh == nullptr || cap.load (std::memory_order_relaxed) <= 0)
            return;
        if (busy.test_and_set (std::memory_order_acquire))
        {
            skipped.fetch_add (1, std::memory_order_relaxed);
            return;
        }
        const auto c = cap.load (std::memory_order_relaxed);
        if (rightCh == nullptr)
            rightCh = leftCh;
        // Only the newest `c` frames of a very long block matter.
        auto n = static_cast<std::int64_t> (numFrames);
        auto skip = std::max<std::int64_t> (0, n - c);
        for (std::int64_t i = skip; i < n;)
        {
            const auto run = std::min (n - i, c - writePos);
            std::copy (leftCh + i, leftCh + i + run, left.begin() + writePos);
            std::copy (rightCh + i, rightCh + i + run, right.begin() + writePos);
            writePos = (writePos + run) % c;
            i += run;
        }
        total.store (std::min (c, total.load (std::memory_order_relaxed) + (n - skip)), std::memory_order_relaxed);
        busy.clear (std::memory_order_release);
    }

    std::int64_t AudioLog::held() const noexcept
    {
        return std::min (total.load (std::memory_order_relaxed), cap.load (std::memory_order_relaxed));
    }

    std::int64_t AudioLog::copyLast (std::int64_t frames, std::vector<float>& leftOut, std::vector<float>& rightOut)
    {
        Hold hold (busy);
        const auto c = cap.load (std::memory_order_relaxed);
        const auto n = std::clamp<std::int64_t> (frames, 0, std::min (total.load (std::memory_order_relaxed), c));
        leftOut.resize (static_cast<size_t> (n));
        rightOut.resize (static_cast<size_t> (n));
        if (n == 0)
            return 0;
        const auto start = ((writePos - n) % c + c) % c;
        const auto firstRun = std::min (n, c - start);
        std::copy (left.begin() + start, left.begin() + start + firstRun, leftOut.begin());
        std::copy (right.begin() + start, right.begin() + start + firstRun, rightOut.begin());
        std::copy (left.begin(), left.begin() + (n - firstRun), leftOut.begin() + firstRun);
        std::copy (right.begin(), right.begin() + (n - firstRun), rightOut.begin() + firstRun);
        return n;
    }

    void AudioLog::clear()
    {
        Hold hold (busy);
        writePos = 0;
        total.store (0, std::memory_order_relaxed);
    }

    AudibleSpan audibleSpan (const std::vector<float>& leftCh, const std::vector<float>& rightCh, float threshold,
                             std::int64_t padFrames) noexcept
    {
        const auto n = static_cast<std::int64_t> (std::min (leftCh.size(), rightCh.size()));
        auto loud = [&] (std::int64_t i)
        {
            return std::fabs (leftCh[static_cast<size_t> (i)]) > threshold || std::fabs (rightCh[static_cast<size_t> (i)]) > threshold;
        };
        std::int64_t first = 0;
        while (first < n && ! loud (first))
            ++first;
        if (first == n)
            return {};
        std::int64_t last = n;
        while (last > first && ! loud (last - 1))
            --last;
        return { std::max<std::int64_t> (0, first - padFrames), std::min (n, last + padFrames) };
    }
}
