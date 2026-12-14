#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

/** Mr Denoise (Pre-P2 Batch B2, ADR-0141): stationary spectral noise reducer.
    - Fixed 1024-sample (21.3 ms @ 48 kHz) 4x-overlap sqrt-Hann STFT OLA reusing spectrum::fft().
    - Explicit per-instance Learn Noise Profile, versioned state serialization ("mrDenoise:v1:..."),
      capped reduction (0..24 dB), spectral/temporal smoothing, and safe Noise-Only audition. */
namespace ms::dsp::mrDenoise
{
    inline constexpr int fftSize = 1024;
    inline constexpr int hopSize = 256;
    inline constexpr int numBins = fftSize / 2 + 1;
    inline constexpr int displayBands = 32;
    inline constexpr int reportedLatencySamples = fftSize;

    inline constexpr int reductionDbIndex = 0;   ///< Capped max attenuation: 0..24 dB (default 12 dB)
    inline constexpr int sensitivityIndex = 1;   ///< Threshold offset: -12..+12 dB (default 0 dB)
    inline constexpr int smoothingIndex   = 2;   ///< Spectral + temporal smoothing: 0..1 (default 0.45)
    inline constexpr int outputDbIndex    = 3;   ///< Clean output trim: -12..+12 dB (default 0 dB)
    inline constexpr int learnIndex       = 4;   ///< Learn Noise capture toggle: 0 / 1
    inline constexpr int noiseOnlyIndex   = 5;   ///< Audition removed noise only: 0 / 1 (reset on reopen)

    struct Telemetry
    {
        bool learned = false;
        bool learning = false;
        int learnedFrames = 0;
        double sampleRate = 48000.0;
        float avgAttenuationDb = 0.0f;
        std::array<float, displayBands> liveSpectrumDb {};
        std::array<float, displayBands> profileSpectrumDb {};
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;

    /** Requests a lock-free reset of the learned noise profile on a running Mr Denoise instance. */
    void clearProfile (Effect&) noexcept;
}
