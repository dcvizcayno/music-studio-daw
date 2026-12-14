#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr Glue (Pre-P2 Batch A2, ADR-0137): zero-latency stereo-linked VCA bus compressor.
    - Stepped ratios (2:1, 4:1, 10:1), stepped attack (0.1..30 ms), stepped release (0.1..1.2 s + dual-stage Auto).
    - Detector-only 2nd-order Butterworth Sidechain HPF (Off / 20..250 Hz) with zero audio-path coloration.
    - External sidechain key support, calibrated makeup gain, aligned 0-sample parallel Mix, and live GR metering. */
namespace ms::dsp::mrGlue
{
    inline constexpr int thresholdIndex = 0;   ///< Threshold: -40.0 .. 0.0 dB (default -12.0 dB)
    inline constexpr int ratioIndex     = 1;   ///< Choice: 0=2:1, 1=4:1, 2=10:1 (default 1)
    inline constexpr int attackIndex    = 2;   ///< Choice: 0=0.1ms, 1=0.3ms, 2=1ms, 3=3ms, 4=10ms, 5=30ms (default 4)
    inline constexpr int releaseIndex   = 3;   ///< Choice: 0=0.1s, 1=0.3s, 2=0.6s, 3=1.2s, 4=Auto (default 4)
    inline constexpr int scHpfIndex     = 4;   ///< Sidechain HPF: 20.0 (Off) .. 250.0 Hz (default 60.0 Hz)
    inline constexpr int makeupIndex    = 5;   ///< Makeup gain: 0.0 .. +20.0 dB (default 0.0 dB)
    inline constexpr int mixIndex       = 6;   ///< Parallel mix: 0.0 .. 1.0 (default 1.0)

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}
