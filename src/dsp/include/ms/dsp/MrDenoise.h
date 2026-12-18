#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

/** Mr Denoise (ADR-0141, v5.1): stationary spectral noise reducer.
    - Fixed 1024-sample (21.3 ms @ 48 kHz) 4x-overlap sqrt-Hann STFT OLA reusing spectrum::fft().
    - Explicit per-instance Learn Noise Profile (Manual / Auto quiet-section / Freeze), versioned
      state serialization ("mrDenoise:v1:..." + optional ";v2:..." extension), capped reduction
      (0..24 dB), spectral/temporal smoothing, independent 9-point threshold & reduction bias
      curves, De-hiss, High cut, Warmth, Colour, Air, Input trim, Stereo/Mid/Side routing, and
      exact-reconstruction Noise-Only audition.
    - Preserves original parameter indices 0..5, latency (1024 samples), factory presets, and
      bit-identical legacy output whenever new v5.1 stages are at their neutral defaults. */
namespace ms::dsp::mrDenoise
{
    inline constexpr int fftSize = 1024;
    inline constexpr int hopSize = 256;
    inline constexpr int numBins = fftSize / 2 + 1;
    inline constexpr int displayBands = 32;
    inline constexpr int numBiasBands = 9;
    inline constexpr int reportedLatencySamples = fftSize;

    // Original 6 parameter indices (IMMUTABLE for project/automation backward compatibility)
    inline constexpr int reductionDbIndex = 0;   ///< Capped max attenuation: 0..24 dB (default 12 dB)
    inline constexpr int sensitivityIndex = 1;   ///< Threshold offset: -12..+12 dB (default 0 dB)
    inline constexpr int smoothingIndex   = 2;   ///< Spectral + temporal smoothing: 0..1 (default 0.45)
    inline constexpr int outputDbIndex    = 3;   ///< Clean output trim: -12..+12 dB (default 0 dB)
    inline constexpr int learnIndex       = 4;   ///< Learn Noise capture toggle: 0 / 1
    inline constexpr int noiseOnlyIndex   = 5;   ///< Audition removed noise only: 0 / 1 (reset on reopen)

    // v5.1 appended parameter indices (ALL default to neutral for bit-identical legacy parity)
    inline constexpr int inputTrimDbIndex = 6;   ///< Input trim: -12..+12 dB (default 0 dB)
    inline constexpr int deHissDbIndex    = 7;   ///< De-hiss amount: 0..18 dB (default 6 dB, inactive while hissOn=0)
    inline constexpr int hissCutoffIndex  = 8;   ///< De-hiss cutoff: 3000..16000 Hz log (default 9000 Hz)
    inline constexpr int highCutHzIndex   = 9;   ///< High cut: 5000..22000 Hz log (default 22000 Hz = Off)
    inline constexpr int warmthIndex      = 10;  ///< Warmth: 0..100 % (default 0 %)
    inline constexpr int colourIndex      = 11;  ///< Colour: -100..+100 % (default 0 %)
    inline constexpr int airDbIndex       = 12;  ///< Air: -6..+6 dB (default 0 dB)
    inline constexpr int routeIndex       = 13;  ///< Processing route: 0=Stereo, 1=Mid, 2=Side (default 0)
    inline constexpr int hissOnIndex      = 14;  ///< De-hisser enable toggle: 0 / 1 (default 0 = Off)
    inline constexpr int coreEnableIndex  = 15;  ///< Spectral denoiser stage enable: 0 / 1 (default 1 = On)
    inline constexpr int threshBias0Index = 16;  ///< 9-point threshold bias curve: indices 16..24 (-12..+12 dB, default 0)
    inline constexpr int redBias0Index    = 25;  ///< 9-point reduction bias curve: indices 25..33 (-12..+12 dB, default 0)
    inline constexpr int numParams        = 34;

    inline constexpr std::array<float, numBiasBands> biasAnchorsHz {
        50.0f, 100.0f, 250.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f
    };

    enum class DetectionMode : int
    {
        manual = 0,
        autoDetect = 1,
        freeze = 2
    };

    struct Telemetry
    {
        // Legacy telemetry fields (preserved for backward compatibility)
        bool learned = false;
        bool learning = false;
        int learnedFrames = 0;
        double sampleRate = 48000.0;
        float avgAttenuationDb = 0.0f;
        std::array<float, displayBands> liveSpectrumDb {};
        std::array<float, displayBands> profileSpectrumDb {};

        // v5.1 measured real-time telemetry (wait-free snapshot from audio thread)
        DetectionMode detectionMode = DetectionMode::manual;
        bool autoWaiting = false;
        bool autoCandidateReady = false;
        bool profileFromAuto = false;
        double profileDurationSec = 0.0;
        double learningElapsedSec = 0.0;
        float inPeakDbL = -120.0f;
        float inPeakDbR = -120.0f;
        float outPeakDbL = -120.0f;
        float outPeakDbR = -120.0f;
        std::uint64_t frameCounter = 0;
        std::array<float, numBins> inputMag {};
        std::array<float, numBins> outputMag {};
        std::array<float, numBins> thresholdMag {};
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;

    /** Requests a lock-free reset of the learned noise profile on a running Mr Denoise instance. */
    void clearProfile (const Effect&) noexcept;

    /** Requests a lock-free cancellation of an in-progress Learn Noise capture, preserving prior profile. */
    void cancelLearn (const Effect&) noexcept;

    /** Sets the per-instance profile detection mode (Manual / Auto / Freeze) lock-free. */
    void setDetectionMode (const Effect&, DetectionMode) noexcept;
    [[nodiscard]] DetectionMode detectionMode (const Effect&) noexcept;

    /** Explicitly accepts or dismisses a quiet-gap candidate found by Auto when a good profile exists. */
    void acceptAutoCandidate (const Effect&) noexcept;
    void dismissAutoCandidate (const Effect&) noexcept;

    /** Pure log-frequency interpolation across the 9 bias anchors with endpoint clamping. */
    [[nodiscard]] float evaluateBiasCurveDb (const std::array<float, numBiasBands>& pointsDb, float freqHz) noexcept;
}
