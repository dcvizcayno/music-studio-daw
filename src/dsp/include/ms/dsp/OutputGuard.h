#pragma once

#include <atomic>
#include <cstdint>

namespace ms::dsp
{
    /** The last thing between the app and the speakers (ADR-0122). Always on, no controls.

        At normal levels it does nothing: a sample within 0 dBFS leaves bit for bit unchanged.
        - A sample over 0 dBFS is held at 0 dBFS. A fixed-point converter would clip it there
          anyway; this makes the same true for float drivers and loopback devices.
        - A NaN or infinity is replaced by silence and trips the guard.
        - A sample more than 24 dB over full scale (no mix gets there, only a bug or a runaway
          effect does) trips the guard.
        Tripped, the guard fades the output to silence within 2 ms and keeps it silent until it
        has seen half a second of sane signal, then fades back in over 50 ms. Each trip is
        counted so the app can say what happened.

        Threads: process() runs on the audio thread, never allocates or blocks. prepare() runs
        while audio is stopped. trips() and isMuted() may be read from any thread. Pure C++. */
    class OutputGuard
    {
    public:
        static constexpr float ceiling = 1.0f;              ///< 0 dBFS
        static constexpr float runawayLevel = 15.848932f;   ///< +24 dBFS
        static constexpr double fadeOutSeconds = 0.002;
        static constexpr double holdSeconds = 0.5;
        static constexpr double fadeInSeconds = 0.05;

        void prepare (double sampleRate) noexcept;

        /** Guards `numChannels` buffers of `numSamples` in place. Null channels are skipped. */
        void process (float* const* channels, int numChannels, int numSamples) noexcept;

        /** Times the guard has tripped since it was made. Any thread. */
        [[nodiscard]] std::uint32_t trips() const noexcept { return tripCount.load (std::memory_order_relaxed); }
        /** Blocks in which at least one sample was over 0 dBFS and was held there (audible as crackle
            when it happens often). Any thread. */
        [[nodiscard]] std::uint32_t clippedBlocks() const noexcept { return clipCount.load (std::memory_order_relaxed); }
        /** True while the output is faded down or still held silent. Any thread. */
        [[nodiscard]] bool isMuted() const noexcept { return muted.load (std::memory_order_relaxed); }

    private:
        float fadeOutStep = 1.0f / 96.0f;
        float fadeInStep = 1.0f / 2400.0f;
        std::int64_t holdSamples = 24000;

        float gain = 1.0f;              // applied gain, ramps between 0 and 1
        std::int64_t holdLeft = 0;      // sane samples still needed before fading back in
        bool tripped = false;           // fading out or holding

        std::atomic<std::uint32_t> tripCount { 0 };
        std::atomic<std::uint32_t> clipCount { 0 };
        std::atomic<bool> muted { false };
    };
}
