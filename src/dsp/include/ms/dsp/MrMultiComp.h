#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr MultiComp (Pre-P2 Batch A3, ADR-0138): zero-latency 3-band Linkwitz-Riley 4th-order (LR4)
    phase-matched multiband compressor.
    - Exact 2-crossover LR4 + 2nd-order all-pass low-band phase alignment yields +/-0.05 dB flat
      summed magnitude across 30 Hz - 16 kHz when bands are neutral.
    - Independent stereo-linked dynamics, click-free Solo & Bypass (On), and live per-band GR metering. */
namespace ms::dsp::mrMultiComp
{
    inline constexpr int numBands = 3;

    inline constexpr int xoverLowIndex  = 0;   ///< Low/Mid crossover: 40..1000 Hz (default 120 Hz)
    inline constexpr int xoverHighIndex = 1;   ///< Mid/High crossover: 800..12000 Hz (default 2500 Hz)

    inline constexpr int bandStride = 7;
    [[nodiscard]] constexpr int bandThreshIndex  (int b) noexcept { return 2 + b * bandStride + 0; }
    [[nodiscard]] constexpr int bandRatioIndex   (int b) noexcept { return 2 + b * bandStride + 1; }
    [[nodiscard]] constexpr int bandAttackIndex  (int b) noexcept { return 2 + b * bandStride + 2; }
    [[nodiscard]] constexpr int bandReleaseIndex (int b) noexcept { return 2 + b * bandStride + 3; }
    [[nodiscard]] constexpr int bandMakeupIndex  (int b) noexcept { return 2 + b * bandStride + 4; }
    [[nodiscard]] constexpr int bandSoloIndex    (int b) noexcept { return 2 + b * bandStride + 5; }
    [[nodiscard]] constexpr int bandOnIndex      (int b) noexcept { return 2 + b * bandStride + 6; }

    inline constexpr int outputIndex = 2 + numBands * bandStride + 0;   ///< Output trim: -12..+12 dB (default 0 dB)
    inline constexpr int mixIndex    = 2 + numBands * bandStride + 1;   ///< Parallel mix: 0..100% (default 100%)

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();

    /** Latest gain reduction in dB (0 or negative) for band 0 (Low), 1 (Mid), or 2 (High). */
    [[nodiscard]] float bandGainReductionDb (const Effect&, int band) noexcept;
}
