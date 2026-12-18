#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <memory>
#include <vector>

/** Mr Reverb v5.1 (dsp::EffectType::reverb, serialized type "reverb"):
    - Preserves original 6 parameters (indices 0..5) and bit-identical legacy Schroeder-Moorer
      output (8 damped combs + 4 allpasses per side, 23-sample stereo spread at 44.1 kHz,
      wet low cut, width & mix glides, 0-sample latency) when all 33 extension parameters (6..38)
      are at their neutral defaults.
    - Adds linked/manual Space decay time, global Decay rate, 3-band Decay EQ (frequency-dependent
      decay times), 3-band Post EQ (return tonal shaping), 8 staggered stereo early reflections
      with Early/late balance and Early width, Attack onset spread, Diffusion blend and high shelf,
      tempo-synced pre-delay (Free .. 1/4) with feedback, stereo-linked self-ducking with recovery,
      late modulation & Character chorus, Distance direct/treble softening, Brightness shelf, and
      wet input HP/LP filters.
    - Lock-free preallocated wet ring buffer + peak/ducking telemetry; Wet solo is transient
      monitoring only (never serialized, never in presets/automation, never printed to exports). */
namespace ms::dsp::mrReverb
{
    inline constexpr int paramCount = 39;

    // Original 6 parameters (indices 0..5 -- NEVER reorder or rename)
    inline constexpr int sizeIndex        = 0;
    inline constexpr int dampingIndex     = 1;
    inline constexpr int widthIndex       = 2;
    inline constexpr int predelayIndex    = 3;
    inline constexpr int lowCutIndex      = 4;
    inline constexpr int mixIndex         = 5;

    // 33 v5.1 extension parameters (indices 6..38, neutral defaults preserve exact legacy output)
    inline constexpr int spaceIndex       = 6;
    inline constexpr int followIndex      = 7;
    inline constexpr int rateIndex        = 8;
    inline constexpr int brightIndex      = 9;
    inline constexpr int characterIndex   = 10;
    inline constexpr int distanceIndex    = 11;
    inline constexpr int attackIndex      = 12;
    inline constexpr int earlyIndex       = 13;
    inline constexpr int diffusionIndex   = 14;
    inline constexpr int feedbackIndex    = 15;
    inline constexpr int syncIndex        = 16;
    inline constexpr int duckIndex        = 17;
    inline constexpr int recoverIndex     = 18;
    inline constexpr int modIndex         = 19;
    inline constexpr int modHzIndex       = 20;
    inline constexpr int inputLPIndex     = 21;
    inline constexpr int diffFreqIndex    = 22;
    inline constexpr int diffGainIndex    = 23;
    inline constexpr int earlyWidthIndex  = 24;
    inline constexpr int decayLowHzIndex  = 25;
    inline constexpr int decayLowIndex    = 26;
    inline constexpr int decayMidHzIndex  = 27;
    inline constexpr int decayMidIndex    = 28;
    inline constexpr int decayHighHzIndex = 29;
    inline constexpr int decayHighIndex   = 30;
    inline constexpr int postLowHzIndex   = 31;
    inline constexpr int postLowIndex     = 32;
    inline constexpr int postMidHzIndex   = 33;
    inline constexpr int postMidIndex     = 34;
    inline constexpr int postHighHzIndex  = 35;
    inline constexpr int postHighIndex    = 36;
    inline constexpr int postQIndex       = 37;
    inline constexpr int inputHPIndex     = 38;

    inline constexpr int telemetryRingSize = 4096;

    struct EarlyTap
    {
        double timeMs = 0.0;
        float gain = 0.0f;
    };

    struct TelemetrySnapshot
    {
        std::array<float, static_cast<size_t> (telemetryRingSize)> wetL {};
        std::array<float, static_cast<size_t> (telemetryRingSize)> wetR {};
        float outputPeakLinear = 0.0f;
        float duckDb = 0.0f;
        double sampleRate = 48000.0;
        double bpm = 120.0;
        bool hasAudio = false;
        bool wetSoloActive = false;
    };

    struct ImpulseTrace
    {
        static constexpr int binCount = 326;
        std::array<float, static_cast<size_t> (binCount)> left {};
        std::array<float, static_cast<size_t> (binCount)> right {};
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();

    /** Lock-free read of the latest wet stereo ring buffer and meter snapshot (message/UI thread). */
    [[nodiscard]] bool readTelemetry (const Effect& fx, TelemetrySnapshot& out) noexcept;

    /** Transient monitor-only Wet solo flag. Never serialized or exported. */
    void setWetSolo (Effect& fx, bool enabled) noexcept;
    [[nodiscard]] bool isWetSolo (const Effect& fx) noexcept;

    /** Shared deterministic DSP/model math (used by both processor and UI). */
    [[nodiscard]] double syncDivisionBeats (int syncChoice) noexcept;
    [[nodiscard]] double effectivePreDelayMs (float freePredelayMs, int syncChoice, double bpm) noexcept;
    [[nodiscard]] double linkedDecaySeconds (float size) noexcept;
    [[nodiscard]] double effectiveSpaceSeconds (float size, float manualSpaceSec, bool followSize) noexcept;
    [[nodiscard]] double effectiveTailSeconds (float size, float manualSpaceSec, bool followSize, float decayRate) noexcept;
    [[nodiscard]] std::array<EarlyTap, 8> earlyTaps (float size, float distance, int side) noexcept;

    /** Exact RBJ biquad magnitude responses matching audio filters (clamped cleanly below Nyquist). */
    [[nodiscard]] double postEqBandMagnitudeDb (int band, double freqHz,
                                                float bandFreqHz, float bandGainDb, float postQ,
                                                double sampleRate) noexcept;
    [[nodiscard]] double postEqCombinedMagnitudeDb (double freqHz,
                                                    float lowHz, float lowDb,
                                                    float midHz, float midDb, float midQ,
                                                    float highHz, float highDb,
                                                    double sampleRate) noexcept;
    [[nodiscard]] double diffusionShelfMagnitudeDb (double freqHz, float diffFreqHz, float diffGainDb,
                                                    double sampleRate) noexcept;
    [[nodiscard]] double decayEqMultiplierAt (double freqHz,
                                              float lowHz, float lowMult,
                                              float midHz, float midMult,
                                              float highHz, float highMult) noexcept;

    /** Private off-callback impulse probe for the Reflections view (never touches live song audio). */
    [[nodiscard]] ImpulseTrace computeImpulseTrace (const std::array<float, static_cast<size_t> (paramCount)>& values,
                                                    double bpm,
                                                    double sampleRate = 48000.0);
}
