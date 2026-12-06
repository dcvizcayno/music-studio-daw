#include "ms/core/RoundTripDetector.h"

#include <cmath>

namespace ms::core
{
    void RoundTripDetector::arm (double sampleRate, float detectionThreshold, double timeoutSeconds) noexcept
    {
        threshold = detectionThreshold;
        timeoutSamples = secondsToSamples (timeoutSeconds, sampleRate);
        lastResult.store (-1, std::memory_order_relaxed);
        currentState.store (State::armed, std::memory_order_release);
    }

    void RoundTripDetector::cancel() noexcept
    {
        currentState.store (State::idle, std::memory_order_release);
    }

    void RoundTripDetector::processBlock (const float* input, float* output, int numSamples) noexcept
    {
        auto state = currentState.load (std::memory_order_acquire);

        if (state == State::armed)
        {
            if (output != nullptr && numSamples > 0)
                output[0] += 1.0f;

            samplesSinceImpulse = 0;
            state = State::listening;
            currentState.store (state, std::memory_order_release);
        }

        if (state != State::listening)
            return;

        if (input != nullptr)
        {
            for (int i = 0; i < numSamples; ++i)
            {
                if (std::fabs (input[i]) >= threshold)
                {
                    lastResult.store (samplesSinceImpulse + i, std::memory_order_release);
                    currentState.store (State::measured, std::memory_order_release);
                    return;
                }
            }
        }

        samplesSinceImpulse += numSamples;

        if (samplesSinceImpulse > timeoutSamples)
            currentState.store (State::timedOut, std::memory_order_release);
    }
}
