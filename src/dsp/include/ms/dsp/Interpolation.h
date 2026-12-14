#pragma once

#include <cstdint>

namespace ms::dsp
{
    /** How audio clips are read between their samples, which matters when a file's sample rate
        differs from the device's (a 44.1 kHz file on a 48 kHz device) or a clip starts between
        two samples. Set in Setup > Audio; saved per user. */
    enum class Resampling : std::uint8_t
    {
        linear = 0,   ///< 2 points: lightest on the CPU, softens the top octave a little
        cubic = 1,    ///< 4-point Hermite: the default, clean for most material
        sinc = 2      ///< 16-point windowed sinc: closest to the original, most CPU
    };

    [[nodiscard]] const char* resamplingName (Resampling) noexcept;
    [[nodiscard]] Resampling resamplingFromIndex (int index) noexcept;

    /** Builds the sinc table. Call once before audio runs (ProjectPlayer::prepare does), so
        the first sinc read on the audio thread does not compute it. Safe to call again. */
    void prepareResampling() noexcept;

    /** The value of `src` (length `frames`) at fractional position `pos`. Positions beyond the
        ends read silence, or wrap around when `wrap` is set (a looping clip). `rateRatio` is
        sourceRate / targetRate (> 1 when downsampling): whole-sample reads at unity or upsampling
        bypass filtering bit-transparently, while steep downsampling scales the sinc cutoff to
        prevent fold-back aliasing. Real-time safe after prepareResampling(). */
    [[nodiscard]] float readAt (const float* src, int frames, double pos, bool wrap, Resampling,
                                double rateRatio = 1.0) noexcept;
}
