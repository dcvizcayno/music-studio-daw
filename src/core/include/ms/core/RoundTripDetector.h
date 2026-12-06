#pragma once

#include "Time.h"

#include <atomic>

namespace ms::core
{
    /** Measures real round-trip latency (output -> cable or speaker/mic -> input).

        Usage: call arm() from any thread. On the next audio block the detector writes a
        single full-scale impulse into the output and then watches the input for the first
        sample whose magnitude exceeds the threshold. The elapsed sample count is the
        measured round trip, including driver, converter and any hardware delay.

        processBlock() is real-time safe: no allocation, no locks, no system calls.
        Results are published through atomics and can be read from any thread.

        Requires a loopback path: a cable from an output to an input, or speakers and
        a microphone in a quiet room (less reliable). */
    class RoundTripDetector
    {
    public:
        enum class State : int
        {
            idle,
            armed,      ///< Waiting for the next block to emit the impulse.
            listening,  ///< Impulse sent, watching the input.
            measured,   ///< Result available via lastMeasurementSamples().
            timedOut    ///< No impulse detected within the timeout.
        };

        /** @param detectionThreshold  linear amplitude, e.g. 0.1 (about -20 dBFS).
            @param timeoutSeconds      give up after this long without detection. */
        void arm (double sampleRate, float detectionThreshold = 0.1f, double timeoutSeconds = 1.0) noexcept;

        void cancel() noexcept;

        /** Call once per audio block from the audio thread.
            @param input   mono input (e.g. the first input channel); may be nullptr.
            @param output  mono buffer the impulse is ADDED to; may be nullptr. */
        void processBlock (const float* input, float* output, int numSamples) noexcept;

        [[nodiscard]] State state() const noexcept { return currentState.load (std::memory_order_acquire); }

        /** Valid when state() == State::measured; otherwise -1. */
        [[nodiscard]] SamplePosition lastMeasurementSamples() const noexcept { return lastResult.load (std::memory_order_acquire); }

    private:
        std::atomic<State> currentState { State::idle };
        std::atomic<SamplePosition> lastResult { -1 };

        // Written by arm() before the release-store of State::armed, read by the audio
        // thread after its acquire-load, so plain members are safe here.
        float threshold = 0.1f;
        SamplePosition timeoutSamples = 0;

        // Audio-thread only.
        SamplePosition samplesSinceImpulse = 0;
    };
}
