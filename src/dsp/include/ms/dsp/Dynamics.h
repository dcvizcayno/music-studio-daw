#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

/** Two character compressors (ADR-0101), our own designs after how two classic kinds of studio
    compressor are used: a fast FET-style peak catcher and a slow optical-style leveler. They are
    often used as a pair, the FET first. */
namespace ms::dsp::fet
{
    /** Parameter indexes, in paramSpecs order (stable: songs store parameters by id). */
    inline constexpr int inputIndex = 0, outputIndex = 1, attackIndex = 2, releaseIndex = 3, ratioIndex = 4,
                         allIndex = 5, keyCutIndex = 6, colourIndex = 7, mixIndex = 8, compressIndex = 9;

    /** The level, in dBFS after the input gain, where compression starts. Input drives into it. */
    inline constexpr float thresholdDb = -10.0f;

    /** The 1 to 7 dials run like the hardware they follow: 7 is the fastest. */
    [[nodiscard]] float attackMs (float dial) noexcept;    ///< 1 = 0.8 ms .. 7 = 0.02 ms
    [[nodiscard]] float releaseMs (float dial) noexcept;   ///< 1 = 1100 ms .. 7 = 50 ms

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}

namespace ms::dsp::opto
{
    inline constexpr int peakReductionIndex = 0, gainIndex = 1, limitIndex = 2, emphasisIndex = 3, keyCutIndex = 4,
                         colourIndex = 5, mixIndex = 6;

    /** Peak reduction 0..100 sets the threshold, gain 0..100 the make-up. */
    [[nodiscard]] float thresholdDb (float peakReduction) noexcept;   ///< 0 = 0 dBFS .. 100 = -50 dBFS
    [[nodiscard]] float makeupDb (float gain) noexcept;               ///< 40 = 0 dB, 0.5 dB a step

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}

/** Mr De-esser v5.1: preserves the 5 legacy parameter IDs in exact indices 0..4 and bit-identical
    legacy Highs/Whole/Listen DSP whenever appended v5.1 extensions are at their neutral defaults. */
namespace ms::dsp::deEsser
{
    // Legacy parameters (indices 0..4 - IMMUTABLE order, IDs, ranges and defaults)
    inline constexpr int freqIndex      = 0;
    inline constexpr int thresholdIndex = 1;
    inline constexpr int rangeIndex     = 2;
    inline constexpr int wideIndex      = 3;
    inline constexpr int listenIndex    = 4;

    // Appended v5.1 extension parameters (all default to neutral so old projects and 20 factory presets stay bit-identical)
    inline constexpr int focusIndex     = 5;
    inline constexpr int essIndex       = 6;
    inline constexpr int toneIndex      = 7;
    inline constexpr int liftIndex      = 8;
    inline constexpr int tameIndex      = 9;
    inline constexpr int profileIndex   = 10;
    inline constexpr int lowIndex       = 11;
    inline constexpr int midIndex       = 12;
    inline constexpr int highIndex      = 13;
    inline constexpr int repairIndex    = 14;
    inline constexpr int amountIndex    = 15;
    inline constexpr int skewIndex      = 16;
    inline constexpr int mixIndex       = 17;
    inline constexpr int strengthIndex  = 18;

    inline constexpr int numFocusBands  = 6;
    inline constexpr int firstBandIndex = 19;
    inline constexpr int paramsPerBand  = 5;
    inline constexpr int paramCount     = firstBandIndex + numFocusBands * paramsPerBand; // 49

    [[nodiscard]] constexpr int bandOnIndex (int band) noexcept    { return firstBandIndex + band * paramsPerBand + 0; }
    [[nodiscard]] constexpr int bandHzIndex (int band) noexcept    { return firstBandIndex + band * paramsPerBand + 1; }
    [[nodiscard]] constexpr int bandDepthIndex (int band) noexcept { return firstBandIndex + band * paramsPerBand + 2; }
    [[nodiscard]] constexpr int bandQIndex (int band) noexcept     { return firstBandIndex + band * paramsPerBand + 3; }
    [[nodiscard]] constexpr int bandShapeIndex (int band) noexcept { return firstBandIndex + band * paramsPerBand + 4; }

    inline constexpr int declickLookaheadSamples = 18;
    inline constexpr int spectrumBandCount = 281;
    inline constexpr int fftSize = 8192;

    enum class MonitorMode : int
    {
        none     = 0,
        delta    = 1,
        audition = 2
    };

    struct TelemetrySnapshot
    {
        bool hasAudio = false;
        double sampleRate = 48000.0;
        std::uint64_t processCounter = 0;
        float gainReductionDb = 0.0f;
        std::array<float, numFocusBands> bandReductionDb { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
        std::array<float, 3> toneEqDb { 0.0f, 0.0f, 0.0f };
        std::uint32_t repairCount = 0;
        int monitorMode = 0;
    };

    struct LearnResult
    {
        bool found = false;
        float detectorFreqHz = 6500.0f;
        float thresholdDb = -28.0f;
        int bandCount = 0;
        std::array<bool, numFocusBands> bandOn {};
        std::array<float, numFocusBands> bandFreqHz { 3800.0f, 6250.0f, 9600.0f, 2200.0f, 5100.0f, 13000.0f };
        std::array<float, numFocusBands> bandDepthDb { -3.4f, -5.0f, -3.7f, -3.0f, -3.0f, -3.0f };
        std::array<float, numFocusBands> bandQ { 4.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f };
        std::array<int, numFocusBands> bandShape { 0, 0, 0, 0, 0, 0 };
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();

    /** Lock-free telemetry snapshot from a live DeEsser instance (returns false for other effect types). */
    [[nodiscard]] bool readTelemetry (const Effect& fx, TelemetrySnapshot& out) noexcept;
    /** Copies up to maxSamples most recent raw stereo input samples from the lock-free ring buffer (off audio thread). */
    [[nodiscard]] int copyRecentStereoInput (const Effect& fx, float* dstL, float* dstR, int maxSamples, double& outSampleRate) noexcept;
    /** Non-persistent temporary monitoring mode (Delta or De-click Audition; never saved in presets or songs). */
    void setMonitorMode (const Effect& fx, MonitorMode mode) noexcept;
    [[nodiscard]] MonitorMode monitorMode (const Effect& fx) noexcept;
    /** Resets the measured de-click repair counter (e.g. on transport stop/seek or manual clear). */
    void resetRepairCount (const Effect& fx) noexcept;

    /** Off-audio-thread 8192-point Hann FFT spectrum across 281 log-spaced bands (20 Hz..20 kHz, floor -90 dBFS). */
    void computeSpectrum281 (const float* inL, const float* inR, int numSamples, double sampleRate,
                             std::array<float, spectrumBandCount>& outDb);

    /** Off-audio-thread signal-based Learn analyzer (scans up to 36 windows, rejects quiet/vowel-heavy windows). */
    [[nodiscard]] LearnResult runLearnAnalysis (const float* inL, const float* inR, int numSamples, double sampleRate);

    /** Exact response curve helpers (callable off audio thread for plotting & tests). */
    [[nodiscard]] double computeSibilanceResponseDb (double freqHz,
                                                     double sampleRate,
                                                     const std::array<float, paramCount>& paramValues,
                                                     float gainReductionDb,
                                                     const std::array<float, numFocusBands>& bandReductionDb,
                                                     bool active) noexcept;
    [[nodiscard]] double computeToneResponseDb (double freqHz,
                                                double sampleRate,
                                                bool toneOn,
                                                bool listenOn,
                                                const std::array<float, 3>& toneEqDb,
                                                bool active) noexcept;
    [[nodiscard]] std::array<float, 3> toneProfileTargets (int profileIndex) noexcept;
    [[nodiscard]] const char* toneProfileName (int profileIndex) noexcept;
}
