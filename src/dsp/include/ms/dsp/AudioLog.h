#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

namespace ms::dsp
{
    /** The audio logger's memory (ADR-0084): a stereo ring buffer that always holds the last
        stretch of what played, so a take nobody recorded can still be kept. Pure C++, no JUCE.

        Threads: write() runs on the audio thread and never blocks or allocates (while the
        message thread holds the buffer it skips that block). setCapacity(), copyLast() and
        clear() run on the message thread. */
    class AudioLog
    {
    public:
        AudioLog() = default;
        AudioLog (const AudioLog&) = delete;
        AudioLog& operator= (const AudioLog&) = delete;

        /** Resizes to `frames` per channel (0 frees the memory and turns logging off). What was
            logged is kept, newest first, as far as it fits. Message thread. */
        void setCapacity (std::int64_t frames);
        [[nodiscard]] std::int64_t capacity() const noexcept { return cap.load (std::memory_order_acquire); }

        /** Appends a block (rightCh may equal leftCh). Audio thread, real-time safe. */
        void write (const float* leftCh, const float* rightCh, int numFrames) noexcept;

        /** Frames held now: up to the capacity. */
        [[nodiscard]] std::int64_t held() const noexcept;

        /** Copies the newest `frames` (or everything held, if less) in time order into the
            two vectors, which are resized. Returns the frames copied. Message thread. */
        std::int64_t copyLast (std::int64_t frames, std::vector<float>& leftOut, std::vector<float>& rightOut);

        /** Forgets everything logged (keeps the memory). Message thread. */
        void clear();

        /** Blocks write() skipped because the message thread held the buffer (for tests). */
        [[nodiscard]] std::uint64_t skippedBlocks() const noexcept { return skipped.load (std::memory_order_relaxed); }

    private:
        class Hold;
        std::atomic_flag busy;
        std::vector<float> left, right;
        std::atomic<std::int64_t> cap { 0 };
        std::int64_t writePos = 0;          // next frame to write (under busy)
        std::atomic<std::int64_t> total { 0 };   // frames written since the last clear, capped at cap
        std::atomic<std::uint64_t> skipped { 0 };
    };

    /** Where a logged take starts and ends once quiet edges are dropped: [first, last) in
        frames, empty (first == last) when nothing rises above `threshold` (linear). A little
        of the quiet before and after is kept (`padFrames`) so the attack and tail are whole. */
    struct AudibleSpan
    {
        std::int64_t first = 0, last = 0;
    };
    [[nodiscard]] AudibleSpan audibleSpan (const std::vector<float>& leftCh, const std::vector<float>& rightCh,
                                           float threshold, std::int64_t padFrames) noexcept;
}
