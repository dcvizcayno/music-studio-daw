#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <complex>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ms::dsp::mrEq
{
    inline constexpr int classicParamCount = 7;
    inline constexpr int bandCount = 6;
    inline constexpr int paramsPerBand = 10;
    inline constexpr int bandParamBase = 16;
    inline constexpr int paramCount = bandParamBase + bandCount * paramsPerBand; // 76

    // Indices 0..6: original Classic Mr EQ parameters (never rename or reorder)
    inline constexpr int pLowCut   = 0;
    inline constexpr int pLowGain  = 1;
    inline constexpr int pMidFreq  = 2;
    inline constexpr int pMidGain  = 3;
    inline constexpr int pMidQ     = 4;
    inline constexpr int pHighGain = 5;
    inline constexpr int pHighCut  = 6;

    // Indices 7..15: v5.1 Dynamic extension parameters
    inline constexpr int pView    = 7;   // 0 Classic | 1 6 Band
    inline constexpr int pMix     = 8;   // 0..100 %
    inline constexpr int pOutput  = 9;   // -18..+18 dB
    inline constexpr int pLc      = 10;  // 20..1000 Hz
    inline constexpr int pHc      = 11;  // 1000..20000 Hz
    inline constexpr int pLcOn    = 12;  // 0/1
    inline constexpr int pHcOn    = 13;  // 0/1
    inline constexpr int pLoSlope = 14;  // 0: 12, 1: 24, 2: 48 dB/oct
    inline constexpr int pHiSlope = 15;  // 0: 12, 1: 24, 2: 48 dB/oct

    // Per-band offsets for band n in 1..6 (base = 16 + 10 * (n - 1))
    inline constexpr int bFreq      = 0;
    inline constexpr int bGain      = 1;
    inline constexpr int bQ         = 2;
    inline constexpr int bType      = 3; // 0 Bell, 1 Low shelf, 2 High shelf, 3 Notch, 4 Band pass
    inline constexpr int bOn        = 4;
    inline constexpr int bDyn       = 5;
    inline constexpr int bRange     = 6; // -18..+18 dB
    inline constexpr int bThreshold = 7; // -84..0 dBFS
    inline constexpr int bAttack    = 8; // 1..200 ms
    inline constexpr int bRelease   = 9; // 10..2000 ms

    [[nodiscard]] constexpr int bandIndex (int bandOneBased, int offset) noexcept
    {
        return bandParamBase + (bandOneBased - 1) * paramsPerBand + offset;
    }

    enum class Shape : int
    {
        bell = 0,
        lowShelf = 1,
        highShelf = 2,
        notch = 3,
        bandPass = 4,
        lowCut = 5,
        highCut = 6
    };

    struct BiquadCoeffs
    {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0;
        double a1 = 0.0, a2 = 0.0;
    };

    struct Telemetry
    {
        float peakOutL = 0.0f;
        float peakOutR = 0.0f;
        std::array<float, bandCount> bandDeltaDb {};
        double sampleRate = 48000.0;
        bool hasAudio = false;
    };

    struct AuditionExample
    {
        std::string id;
        std::string name;
        std::string group;
        std::string description;
        std::map<std::string, float> params;
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();

    /** Lock-free telemetry snapshot (post-trim output peaks and per-band live dynamic offsets). */
    [[nodiscard]] Telemetry readTelemetry (const Effect& fx) noexcept;

    /** Drains up to `maxFrames` stereo Pre/Post audio frames from the effect's lock-free SPSC ring
        into caller-owned buffers on the UI thread (FFT runs off the audio thread). Returns frames read. */
    [[nodiscard]] int drainAudioRing (const Effect& fx,
                                      float* preL, float* preR,
                                      float* postL, float* postR,
                                      int maxFrames) noexcept;

    /** Ephemeral temporary Band Solo monitoring (never serialized, never automated, never in offline export). */
    void setSoloMonitor (Effect& fx, bool enabled, float freqHz, float q) noexcept;
    void clearSoloMonitor (Effect& fx) noexcept;
    [[nodiscard]] bool isSoloMonitorActive (const Effect& fx) noexcept;

    /** Exact biquad coefficient design shared by DSP processing and UI frequency-response curves. */
    [[nodiscard]] BiquadCoeffs makeBiquad (Shape shape, double sampleRate, double freqHz, double q, double gainDb) noexcept;

    /** Classic fixed-shelf biquad matching original Mr EQ Classic DSP (Q = 1/sqrt(2) shelves). */
    [[nodiscard]] BiquadCoeffs makeClassicShelf (bool highShelf, double sampleRate, double freqHz, double gainDb) noexcept;

    /** Multi-stage Butterworth cut coefficients (slopeIndex 0=12, 1=24, 2=48 dB/oct -> 1, 2, or 4 stages). */
    [[nodiscard]] int makeCutStages (bool isHighCut, int slopeIndex, double sampleRate, double freqHz,
                                     std::array<BiquadCoeffs, 4>& outStages) noexcept;

    /** Evaluates complex H(e^{jw}) of a cascade of biquads at `freqHz`. */
    [[nodiscard]] std::complex<double> evaluateCascade (const BiquadCoeffs* stages, int stageCount,
                                                        double freqHz, double sampleRate) noexcept;

    /** Single-band or single-cut magnitude in dB for UI curves. */
    [[nodiscard]] double computeSingleBandMagnitudeDb (Shape shape, double freqHz, double q, double gainDb,
                                                       int slopeStages, double evalHz, double sampleRate) noexcept;

    /** Composite response `20 log10 |(1 - w) + w H(f)|` (before Output trim) for Classic or 6 Band. */
    [[nodiscard]] double computeCompositeMagnitudeDb (const std::array<float, paramCount>& values,
                                                      const std::array<float, bandCount>& dynamicOffsetsDb,
                                                      double evalHz,
                                                      double sampleRate,
                                                      bool includeDynamic = true,
                                                      bool soloActive = false,
                                                      float soloFreqHz = 1000.0f,
                                                      float soloQ = 1.0f) noexcept;

    /** Returns true if `params` already carries any v5.1 extended key (index >= 7). */
    [[nodiscard]] bool hasExtendedParams (const std::map<std::string, float>& params) noexcept;

    /** Seeds the 6-band parameters from the 7 Classic parameters when extended data is absent.
        Preserves all 7 Classic parameters untouched. */
    void seedSixBandFromClassic (std::map<std::string, float>& params);

    /** Returns the 4 prototype 6-band audition examples (separate from the 40 Classic factory presets). */
    [[nodiscard]] const std::vector<AuditionExample>& auditionExamples();
}
