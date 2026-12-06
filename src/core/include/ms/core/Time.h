#pragma once

#include <cmath>
#include <cstdint>

namespace ms::core
{
    /** Sample positions are always 64-bit so that long sessions at high sample rates
        cannot overflow (2^63 samples at 384 kHz is millions of years). */
    using SamplePosition = std::int64_t;

    [[nodiscard]] constexpr double samplesToSeconds (SamplePosition samples, double sampleRate) noexcept
    {
        return sampleRate > 0.0 ? static_cast<double> (samples) / sampleRate : 0.0;
    }

    [[nodiscard]] constexpr double samplesToMilliseconds (SamplePosition samples, double sampleRate) noexcept
    {
        return samplesToSeconds (samples, sampleRate) * 1000.0;
    }

    /** Rounds to the nearest sample. */
    [[nodiscard]] inline SamplePosition secondsToSamples (double seconds, double sampleRate) noexcept
    {
        return static_cast<SamplePosition> (std::llround (seconds * sampleRate));
    }

    /** Length of one beat (quarter note) in seconds at a constant tempo. */
    [[nodiscard]] constexpr double secondsPerBeat (double beatsPerMinute) noexcept
    {
        return beatsPerMinute > 0.0 ? 60.0 / beatsPerMinute : 0.0;
    }

    [[nodiscard]] constexpr double beatsToSeconds (double beats, double beatsPerMinute) noexcept
    {
        return beats * secondsPerBeat (beatsPerMinute);
    }

    [[nodiscard]] constexpr double secondsToBeats (double seconds, double beatsPerMinute) noexcept
    {
        return beatsPerMinute > 0.0 ? seconds * beatsPerMinute / 60.0 : 0.0;
    }
}
