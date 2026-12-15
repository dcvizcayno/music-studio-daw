#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

/** F02 · Spectral Repair (ADR-0153):
    Pure C++20 offline STFT spectrogram & spectral repair processor for the Audio Editor.
    - Zoomable log-frequency spectrogram grid computation (time & frequency bounds, cancellable)
    - Rectangular and freehand polygon time-frequency selections with time/frequency feathering
    - Four distinct operations: Attenuate, Isolate, Removed-Sound Monitoring, and Repair by Interpolation
    - Zero inter-channel delay (both stereo channels share the exact same STFT grid & mask)
    - Symmetric reflection-padded 4x-overlap sqrt-Hann COLA OLA + residual synthesis so selections
      touching the first or last sample reconstruct cleanly and untouched regions stay bit-exact
    - Explicit validation rejecting empty, out-of-range, or stale selections. */
namespace ms::dsp::spectralRepair
{
    inline constexpr int fftSize = 2048;
    inline constexpr int hopSize = 512;
    inline constexpr int numBins = fftSize / 2 + 1;

    enum class SelectionShape
    {
        rectangle,
        freehand
    };

    enum class Operation
    {
        attenuate,          ///< Reduce energy inside selection by attenuationDb
        isolate,            ///< Keep selection, suppress outside by attenuationDb
        removedSound,       ///< Monitor only what attenuate/repair removes (dry - processed)
        repairInterpolate   ///< Distinct operation: 2D time-frequency interpolation from clean neighbors
    };

    struct Selection
    {
        SelectionShape shape = SelectionShape::rectangle;
        double startSec      = 0.0;
        double endSec        = 0.0;
        float lowHz          = 20.0f;
        float highHz         = 20000.0f;
        /** For SelectionShape::freehand: closed polygon vertices as (timeSec, hz). */
        std::vector<std::pair<double, float>> polygon;
        float featherTimeMs  = 12.0f;    ///< 0..100 ms cosine feathering at time edges
        float featherOctaves = 0.15f;    ///< 0..1.0 oct cosine feathering at frequency edges
        /** Source identity token checked against the clip before applying to reject stale selections. */
        std::string sourceFile;
        std::uint64_t sourceRevision = 0;

        [[nodiscard]] bool isValid (double durationSec, double sampleRate) const noexcept;
    };

    struct Request
    {
        Operation operation       = Operation::attenuate;
        /** Used when operation == removedSound: monitors what `monitorTarget` removes (attenuate or repairInterpolate). */
        Operation monitorTarget   = Operation::attenuate;
        float attenuationDb       = 24.0f;  ///< 0..60 dB (for attenuate, isolate, or removedSound of attenuate)
        Selection selection;
        std::string expectedSourceFile;     ///< If non-empty and differs from selection.sourceFile -> rejected as stale
        std::uint64_t expectedRevision = 0; ///< If non-zero and differs from selection.sourceRevision -> rejected as stale
    };

    struct Report
    {
        bool ok                    = false;
        bool cancelled             = false;
        std::string error;
        int channelsProcessed      = 0;
        int samplesProcessed       = 0;
        float selectedAttenuationDb = 0.0f; ///< Measured RMS reduction (dB) inside selected region (positive = quieter)
        float outsideMaxDeltaDb    = -120.0f; ///< Peak sample change (dBFS) well outside the feathered region
        float boundaryStepDb       = 0.0f;  ///< Max RMS discontinuity (dB) across selection time boundaries
        int maskedBinsCount        = 0;
    };

    /** Processes multi-channel audio (1 or 2 channels, identical length `numSamples`) into `outChannels`.
        `outChannels` may point to separate buffers of length `numSamples` (not aliasing `inChannels`).
        Rejects empty, invalid, or stale selections cleanly with ok=false and an explanatory error. */
    [[nodiscard]] Report process (const float* const* inChannels, float* const* outChannels,
                                  int numChannels, int numSamples, double sampleRate,
                                  const Request& request,
                                  const std::atomic<bool>* cancelFlag = nullptr);

    /** Computes a downsampled log-frequency spectrogram grid (values in dBFS, [-96..0]) for display.
        Row 0 = highHz (top), row (height-1) = lowHz (bottom); column 0 = viewStartSec, column (width-1) = viewEndSec. */
    struct SpectrogramGrid
    {
        int width = 0;
        int height = 0;
        double startSec = 0.0;
        double endSec = 0.0;
        float minHz = 40.0f;
        float maxHz = 20000.0f;
        std::vector<float> db; ///< size = width * height, row-major [y * width + x]
    };

    [[nodiscard]] SpectrogramGrid computeSpectrogram (const float* monoOrLeft, const float* right,
                                                    int numSamples, double sampleRate,
                                                    double viewStartSec, double viewEndSec,
                                                    float minHz, float maxHz,
                                                    int width, int height,
                                                    const std::atomic<bool>* cancelFlag = nullptr);

    /** Logarithmic frequency <-> normalized vertical coordinate [0 = top (maxHz), 1 = bottom (minHz)]. */
    [[nodiscard]] float hzToNormY (float hz, float minHz, float maxHz) noexcept;
    [[nodiscard]] float normYToHz (float normY, float minHz, float maxHz) noexcept;
}
