#pragma once

#include <vector>

/** A frequency spectrum for display (ADR-0080): a Hann-windowed FFT of the latest samples, turned
    into levels on a logarithmic frequency axis. Runs on the UI thread, never on the audio thread. */
namespace ms::dsp::spectrum
{
    inline constexpr int fftSize = 4096;

    /** In-place radix-2 FFT of interleaved complex values (re, im); n must be a power of two. */
    void fft (std::vector<float>& interleaved, int n);

    /** Level in dBFS (a full-scale sine reads 0 dB) of each bin 0..fftSize/2, from the last fftSize
        samples of `mono` (zero-padded at the front when there are fewer). */
    [[nodiscard]] std::vector<float> binLevels (const std::vector<float>& mono);

    /** `points` levels at frequencies spread evenly on a log axis from lowHz to highHz, each the
        strongest bin within a sixth of an octave of its point (so narrow peaks never vanish). */
    [[nodiscard]] std::vector<float> logLevels (const std::vector<float>& binDb, double sampleRate,
                                                int points, double lowHz = 20.0, double highHz = 20000.0);

    /** The frequency of point i of `points` on the same axis. */
    [[nodiscard]] double pointFrequency (int i, int points, double lowHz = 20.0, double highHz = 20000.0) noexcept;
}
