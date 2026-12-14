#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr Utility (Pre-P2 R1+R2, ADR-0136): zero-latency gain-staging, stereo width, balance,
    independent L/R polarity, mono fold, channel swap, and live phase correlation insert.
    - 0-sample latency; bit-transparent passthrough at neutral defaults.
    - Audio thread performs zero allocations and zero locks; correlation telemetry is published
      via relaxed atomics for lock-free UI polling. */
namespace ms::dsp::mrUtility
{
    inline constexpr int gainDbIndex  = 0;   ///< Trim: -36.0 .. +36.0 dB (default 0.0 dB)
    inline constexpr int widthIndex   = 1;   ///< Stereo width: 0.0 (mono) .. 2.0 (200% wide), default 1.0 (100%)
    inline constexpr int balanceIndex = 2;   ///< Stereo balance: -1.0 (L) .. +1.0 (R), default 0.0 (Center)
    inline constexpr int invertLIndex = 3;   ///< Invert left polarity: 0 / 1
    inline constexpr int invertRIndex = 4;   ///< Invert right polarity: 0 / 1
    inline constexpr int monoIndex    = 5;   ///< Mono collapse: 0 / 1
    inline constexpr int swapLRIndex  = 6;   ///< Swap L/R channels: 0 / 1

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();

    /** Post-processed stereo phase correlation in [-1.0, +1.0] (0.0 when silent or not a Mr Utility). */
    [[nodiscard]] float correlation (const Effect&) noexcept;

    /** True when post-processed RMS exceeds the -60 dBFS silence floor. */
    [[nodiscard]] bool hasSignal (const Effect&) noexcept;
}
