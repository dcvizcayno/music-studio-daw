#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr Tape (Pre-P2 Batch D4, ADR-0148): 4x oversampled magnetic tape machine (16-sample APDC).
    - Selectable 7.5 / 15 / 30 IPS tape speed curves shifting head-bump frequency (55 / 85 / 120 Hz),
      sub-head rolloff, and high-frequency self-erasure damping.
    - 4x oversampled asymmetric tape hysteresis-style saturation (Oversampler4, 16-sample APDC)
      with exact 16-sample dry-aligned parallel Mix (zero comb filtering, bit-exact dry at Mix = 0%).
    - Optional deterministic multi-sine Wow & Flutter (0% = off, SYS-03 bit-deterministic).
    - Optional deterministic tape hiss strictly OFF by default (silent stems remain exact 0.0f). */
namespace ms::dsp::mrTape
{
    inline constexpr int speedIndex      = 0;   ///< 0 = 7.5 IPS, 1 = 15 IPS (default), 2 = 30 IPS
    inline constexpr int driveIndex      = 1;   ///< Tape drive: 0.0 .. 24.0 dB (default 4.0 dB)
    inline constexpr int bumpIndex       = 2;   ///< Head bump: 0.0 .. 6.0 dB (default 1.5 dB)
    inline constexpr int hfRollIndex     = 3;   ///< HF roll-off: 6000 .. 20000 Hz (default 15000 Hz)
    inline constexpr int wowFlutterIndex = 4;   ///< Deterministic Wow & Flutter: 0.0 .. 1.0 (default 0.0)
    inline constexpr int noiseOnIndex    = 5;   ///< Tape hiss toggle: 0 = OFF (default, silent), 1 = ON (-68 dBFS)
    inline constexpr int mixIndex        = 6;   ///< Latency-aligned Dry/Wet mix: 0.0 .. 1.0 (default 1.0)
    inline constexpr int outputIndex     = 7;   ///< Output trim: -18.0 .. +12.0 dB (default 0.0 dB)

    struct Telemetry
    {
        float reelAngle = 0.0f;    ///< Animated reel rotation angle in radians
        float saturation = 0.0f;   ///< Instantaneous tape saturation amount [0, 1]
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;
}
