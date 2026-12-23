#pragma once

#include <array>
#include <atomic>
#include <cstdint>

namespace ms::core
{
    /** Times every audio callback (ADR-0214), so a break in the sound can be blamed on the right side:

        - `missed`: the app took longer than the buffer lasts. The engine was too slow.
        - `late`: the driver or the system started a callback more than half a buffer late although
          the app had finished the one before in time. The app was not the cause.

        Load is a callback's processing time as a share of the time its buffer lasts.

        Threads: begin() and end() run on the audio thread and never allocate, lock or call the
        system. prepare() runs while audio is stopped. requestReset() and read() may be called from
        any thread; a read during a callback can be one callback out of step between its fields. */
    class CallbackStats
    {
    public:
        static constexpr int binPercent = 1;
        static constexpr int numBins = 201;          ///< 0..199 % in 1 % steps, the last holds 200 % and over
        static constexpr double lateShare = 0.5;     ///< of a buffer

        struct Reading
        {
            std::uint64_t callbacks = 0;
            double averageLoad = 0.0;       ///< 0..1+, over every callback since the reset
            double p99Load = 0.0;           ///< 99 of 100 callbacks were at or under this
            double maxLoad = 0.0;
            std::uint64_t missed = 0;       ///< callbacks that ran longer than their buffer
            std::uint64_t late = 0;         ///< callbacks the driver or system started late
            double worstDelayMs = 0.0;      ///< the longest of those delays
            std::array<std::uint64_t, numBins> histogram {};
        };

        void prepare (double sampleRate) noexcept;
        void begin (double nowMs) noexcept;
        void end (double nowMs, int numSamples) noexcept;

        void requestReset() noexcept { resetWanted.store (true, std::memory_order_release); }
        [[nodiscard]] Reading read() const noexcept;

    private:
        void clear() noexcept;

        double msPerSample = 0.0;        // audio thread (and prepare)
        double startedMs = 0.0;
        double previousStartMs = -1.0;   // negative: no callback to measure a gap from
        double previousBufferMs = 0.0;
        bool previousMissed = false;

        std::atomic<bool> resetWanted { false };
        std::atomic<std::uint64_t> callbacks { 0 }, missed { 0 }, late { 0 };
        std::atomic<double> loadSum { 0.0 }, maxLoad { 0.0 }, worstDelay { 0.0 };
        std::array<std::atomic<std::uint64_t>, numBins> bins {};
    };
}
