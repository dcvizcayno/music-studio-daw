#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr MUComp (ADR-0185): Zero-latency Vari-Mu tube dynamics compressor with embedded 1st-order ADAA.
    - Strictly 0-sample latency (no oversampling or filterbank anywhere).
    - Input transformer and Vari-Mu tube gain cell stages use overflow-safe double-precision 1st-order ADAA
      with ill-conditioning midpoint fallback and a 12 Hz 1-pole DC blocker per channel.
    - Continuous DC Bias morphs compression ratio (1.5:1 .. 20:1) and knee (18 dB .. 2 dB).
    - 6-position stepped Time Constant (4 fixed release positions + dual-stage Auto Pos 5 + multi-stage Mastering Pos 6).
    - 12 dB/oct Butterworth detector-only Sidechain HPF (20 Hz Off/Bypass .. 1000 Hz) and External Sidechain key toggle.
    - Zero-latency phase-aligned parallel Mix and lock-free gain reduction metering. */
namespace ms::dsp::mrMuComp
{
    inline constexpr int inputGainIndex    = 0;  ///< Input Drive: -24.0 .. +24.0 dB (default 0.0 dB)
    inline constexpr int thresholdIndex    = 1;  ///< Threshold dial: 0.0 .. 10.0 (default 0.0 -> 0 dB, 10.0 -> -40 dB)
    inline constexpr int timeConstantIndex = 2;  ///< Choice 6: "1|2|3|4|5|6" (default 0 -> Pos 1)
    inline constexpr int scFilterIndex     = 3;  ///< Sidechain HPF: 20.0 (Off/Bypass) .. 1000.0 Hz log (default 20.0 Hz)
    inline constexpr int dcBiasIndex       = 4;  ///< DC Bias: 0.0 .. 10.0 (default 2.0, morphs ratio 1.5..20:1 & knee 18..2 dB)
    inline constexpr int outputGainIndex   = 5;  ///< Output Gain: -24.0 .. +24.0 dB (default 0.0 dB)
    inline constexpr int extScIndex        = 6;  ///< External Sidechain toggle: 0=Off, 1=On (default 0)
    inline constexpr int mixIndex          = 7;  ///< Parallel Mix: 0.0 .. 1.0 (default 1.0)

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();

    /** Classic Vari-Mu clockwise-more-GR threshold mapping: 0 -> 0 dB (no GR), 10 -> -40 dB. */
    [[nodiscard]] float thresholdDb (float dial0to10) noexcept;

    /** Continuous exponential ratio morph from DC Bias: 0 -> 1.5:1, 10 -> 20.0:1. */
    [[nodiscard]] float dcBiasRatio (float dcBias0to10) noexcept;

    /** Continuous soft-to-hard knee morph from DC Bias: 0 -> 18 dB, 10 -> 2 dB. */
    [[nodiscard]] float dcBiasKneeDb (float dcBias0to10) noexcept;

    /** Memoryless tube waveshaper f(u) = tanh(u) + asym * tanh(u)^2 (exposed for ADAA aliasing comparison tests). */
    [[nodiscard]] float naiveTubeShape (float x, float asym) noexcept;

    /** Embedded 1st-order ADAA tube waveshaper in double precision with overflow-safe F1(u)
        and ill-conditioning midpoint fallback when |x - prevX| <= 1e-5. */
    [[nodiscard]] float adaa1TubeShape (double x, double& prevX, double& prevF1, double asym) noexcept;
}
