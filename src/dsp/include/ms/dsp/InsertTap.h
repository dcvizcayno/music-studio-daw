#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

namespace ms::dsp
{
    /** The latest sound going into and coming out of one built-in effect, for its editor's displays
        (ADR-0208).

        Opt-in: nothing is recorded until an editor reads. Each read renews a lease of a few seconds
        of sound; when the editor closes, the lease runs out and the audio thread stops copying. So
        there is nothing to unsubscribe and no pointer to an editor in the engine.

        Threading: begin() and end() on the audio thread (no locks, no allocation). Everything else on
        the message thread; the first read allocates the memory, which lives as long as the effect. */
    class InsertTap
    {
    public:
        static constexpr int capacity = 32768;             ///< samples kept per lane, about 0.7 s at 48 kHz
        static constexpr int maxRead = capacity - 8192;    ///< the most one read returns, clear of the writer
        static constexpr int leaseSamples = 192000;        ///< 4 s at 48 kHz without a read ends recording

        ~InsertTap() { delete rings.load (std::memory_order_relaxed); }
        InsertTap() = default;
        InsertTap (const InsertTap&) = delete;
        InsertTap& operator= (const InsertTap&) = delete;

        /** Audio thread, before the effect processes the block in place. */
        void begin (const float* l, const float* r, int n) noexcept
        {
            open = nullptr;
            const auto left = lease.load (std::memory_order_relaxed);
            if (left <= 0 || n <= 0 || n > maxBlock)
            {
                recording = false;
                return;
            }
            auto* target = rings.load (std::memory_order_acquire);
            if (target == nullptr)
                return;
            lease.fetch_sub (n, std::memory_order_relaxed);
            if (! recording)
            {
                // What the rings hold is from before the pause: never show it as the sound of now.
                validFrom.store (written.load (std::memory_order_relaxed), std::memory_order_relaxed);
                recording = true;
            }
            open = target;
            write (0, l, r, n);
        }

        /** Audio thread, after processing the same block. */
        void end (const float* l, const float* r, int n) noexcept
        {
            if (open == nullptr)
                return;
            write (2, l, r, n);
            written.store (written.load (std::memory_order_relaxed) + n, std::memory_order_release);
            open = nullptr;
        }

        /** Copies the samples from position `from` up to now, at most `count` of them and at most
            maxRead (the newest win), and returns how many. `from` moves to the end of what was read,
            so passing it back reads only new sound. Null destinations are skipped. */
        int read (std::int64_t& from, int count, float* inL, float* inR, float* outL, float* outR)
        {
            renew();
            const auto* source = rings.load (std::memory_order_relaxed);
            const auto now = written.load (std::memory_order_acquire);
            const auto wanted = static_cast<std::int64_t> (std::clamp (count, 0, maxRead));
            const auto first = std::max ({ from, now - wanted, validFrom.load (std::memory_order_relaxed) });
            const auto got = static_cast<int> (std::max<std::int64_t> (0, now - first));
            const std::array<float*, 4> dest { inL, inR, outL, outR };
            for (size_t lane = 0; lane < dest.size(); ++lane)
                if (dest[lane] != nullptr)
                    for (int i = 0; i < got; ++i)
                        dest[lane][i] = source->lanes[lane][index (first + i)].load (std::memory_order_relaxed);
            from = now;
            return got;
        }

        /** The latest `count` samples, right-aligned; the front is silent when there are fewer. */
        int readLatest (int count, float* inL, float* inR, float* outL, float* outR)
        {
            std::int64_t from = 0;
            const auto got = read (from, count, inL, inR, outL, outR);
            for (auto* d : { inL, inR, outL, outR })
                if (d != nullptr && got < count)
                {
                    std::copy_backward (d, d + got, d + count);
                    std::fill (d, d + (count - got), 0.0f);
                }
            return got;
        }

        /** Samples recorded so far. It stands still while no sound passes the effect. */
        [[nodiscard]] std::int64_t position() const noexcept { return written.load (std::memory_order_acquire); }

        /** Whether the audio thread is being asked to record. */
        [[nodiscard]] bool isLeased() const noexcept { return lease.load (std::memory_order_relaxed) > 0; }

    private:
        static constexpr int maxBlock = 8192;

        struct Rings { std::array<std::array<std::atomic<float>, capacity>, 4> lanes {}; };

        static size_t index (std::int64_t at) noexcept { return static_cast<size_t> (at % capacity); }

        void renew()
        {
            if (rings.load (std::memory_order_relaxed) == nullptr)
                rings.store (std::make_unique<Rings>().release(), std::memory_order_release);
            lease.store (leaseSamples, std::memory_order_relaxed);
        }

        void write (size_t lane, const float* l, const float* r, int n) noexcept
        {
            const auto at = written.load (std::memory_order_relaxed);
            for (int i = 0; i < n; ++i)
            {
                open->lanes[lane][index (at + i)].store (l[i], std::memory_order_relaxed);
                open->lanes[lane + 1][index (at + i)].store (r[i], std::memory_order_relaxed);
            }
        }

        std::atomic<Rings*> rings { nullptr };
        std::atomic<std::int64_t> written { 0 }, validFrom { 0 };
        std::atomic<int> lease { 0 };
        Rings* open = nullptr;       // audio thread only: the block being recorded
        bool recording = false;      // audio thread only
    };
}
