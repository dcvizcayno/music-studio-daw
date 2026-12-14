#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr Doubler (Pre-P2 Batch A4, ADR-0139): zero-latency dual-voice vocal doubler.
    - Two independent voices (Voice L, Voice R) with micro-delay (5..40 ms), signed +/-35 ct
      Hann-windowed cubic-interpolated pitch detune, and deterministic decorrelated slow drift.
    - Wet-only 2nd-order Butterworth HPF (20..600 Hz), wet-only M/S stereo width (0..200%),
      exact dry identity at Blend = 0%, and click-free Mono Check audition fold. */
namespace ms::dsp::mrDoubler
{
    inline constexpr int timeLIndex     = 0;   ///< Voice L delay: 5.0 .. 40.0 ms (default 14.0 ms)
    inline constexpr int detuneLIndex   = 1;   ///< Voice L detune: -35.0 .. +35.0 ct (default -9.0 ct)
    inline constexpr int timeRIndex     = 2;   ///< Voice R delay: 5.0 .. 40.0 ms (default 22.0 ms)
    inline constexpr int detuneRIndex   = 3;   ///< Voice R detune: -35.0 .. +35.0 ct (default +11.0 ct)
    inline constexpr int driftIndex     = 4;   ///< Deterministic slow drift: 0.0 .. 1.0 (default 0.35)
    inline constexpr int wetHpfIndex    = 5;   ///< Wet HPF: 20.0 (Off) .. 600.0 Hz (default 180.0 Hz)
    inline constexpr int widthIndex     = 6;   ///< Wet stereo width: 0.0 .. 2.0 (default 1.5)
    inline constexpr int blendIndex     = 7;   ///< Dry/Wet blend: 0.0 .. 1.0 (default 0.35)
    inline constexpr int monoCheckIndex = 8;   ///< Mono audition fold: 0 / 1 (default 0)

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}
