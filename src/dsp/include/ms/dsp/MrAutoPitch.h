#pragma once

#include <ms/dsp/Effects.h>

#include <cstdint>
#include <memory>
#include <vector>

/** Mr AutoPitch (Pre-P2 Batch B1, ADR-0140): real-time deterministic monophonic vocal pitch correction.
    - Reuses ms::dsp::PitchDetector (allocation-free YIN/FFT) on the deterministic audio path so
      real-time playback and faster-than-real-time offline renders match identically.
    - Fixed 768-sample (~16 ms @ 48 kHz) APDC latency with period-synchronous dual-tap cubic PSOLA.
    - Strength = 0% yields exact latency-aligned dry passthrough. */
namespace ms::dsp::mrAutoPitch
{
    inline constexpr int reportedLatencySamples = 768;

    inline constexpr int keyIndex         = 0;   ///< Choice: C..B (0..11, default 0 = C)
    inline constexpr int scaleIndex       = 1;   ///< Choice: Chromatic|Major|Minor|Pent Major|Pent Minor|Custom (default 1 = Major)
    inline constexpr int noteBaseIndex    = 2;   ///< note0..note11 (12 toggles, indices 2..13)
    inline constexpr int retuneMsIndex    = 14;  ///< Retune time: 0..250 ms (default 25 ms)
    inline constexpr int strengthIndex    = 15;  ///< Correction strength: 0..1 (default 0.85)
    inline constexpr int toleranceIndex   = 16;  ///< Vibrato deadband: 0..50 ct (default 8 ct)
    inline constexpr int smoothIndex      = 17;  ///< Note-transition smoothing: 0..1 (default 0.35)
    inline constexpr int voicingGateIndex = 18;  ///< Voiced confidence threshold: 0.2..0.9 (default 0.55)
    inline constexpr int refHzIndex       = 19;  ///< Local A4 reference: 430..450 Hz (default 440 Hz)

    /** 12-bit allowed pitch-class bitmask (bit 0 = C .. bit 11 = B) for a preset scale (0..4). */
    [[nodiscard]] std::uint16_t scaleMask (int keyRoot, int scaleChoice) noexcept;

    struct Telemetry
    {
        bool voiced = false;
        float confidence = 0.0f;
        float detectedMidi = -1.0f;   ///< continuous MIDI note (e.g. 69.30 for A4 +30 ct)
        int targetMidi = -1;          ///< quantized target MIDI note
        float appliedCents = 0.0f;    ///< active shift applied in cents
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;
}
