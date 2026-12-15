#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr Compero (ADR-0187): Dual-stage serial compressor with zero-relative-latency parallel
    VCA, FET and OPTO circuits per stage, 1/N blend normalization, Stage 2 external sidechain,
    per-stage 12 dB/oct sidechain HPF, gain-compensated INPUT drive, 1:1 color mode,
    optional 4x polyphase oversampling (0 / 16 samples APDC) with phase-coherent Mix,
    and click-free Power bypass. */
namespace ms::dsp::mrCompero
{
    inline constexpr float kCalibRefDb = -18.0f;   ///< 0 dB dial reference = -18 dBFS nominal studio level

    inline constexpr int s1ThresholdIndex  = 0;    ///< -20.0 .. +10.0 dB (default 0.0 dB)
    inline constexpr int s1RatioIndex      = 1;    ///< 1.0 .. 20.0 :1 (log, default 4.0; 1:1 = color mode)
    inline constexpr int s1AttackIndex     = 2;    ///< 0.1 .. 50.0 ms (log, default 10.0 ms)
    inline constexpr int s1ReleaseIndex    = 3;    ///< 0.05 .. 2.0 s (log, default 0.25 s)
    inline constexpr int s1HpfIndex        = 4;    ///< 20.0 .. 750.0 Hz (log, default 20.0 Hz = off)
    inline constexpr int s1MakeupIndex     = 5;    ///< -15.0 .. +15.0 dB (default 0.0 dB)
    inline constexpr int s1VcaIndex        = 6;    ///< Stage 1 VCA circuit enable (toggle, default 1)
    inline constexpr int s1FetIndex        = 7;    ///< Stage 1 FET circuit enable (toggle, default 0)
    inline constexpr int s1OptoIndex       = 8;    ///< Stage 1 OPTO circuit enable (toggle, default 0)

    inline constexpr int s2ThresholdIndex  = 9;    ///< -20.0 .. +10.0 dB (default 0.0 dB)
    inline constexpr int s2RatioIndex      = 10;   ///< 1.0 .. 20.0 :1 (log, default 2.0; 1:1 = color mode)
    inline constexpr int s2AttackIndex     = 11;   ///< 0.1 .. 50.0 ms (log, default 20.0 ms)
    inline constexpr int s2ReleaseIndex    = 12;   ///< 0.05 .. 2.0 s (log, default 0.40 s)
    inline constexpr int s2HpfIndex        = 13;   ///< 20.0 .. 750.0 Hz (log, default 20.0 Hz = off)
    inline constexpr int s2MakeupIndex     = 14;   ///< -15.0 .. +15.0 dB (default 0.0 dB)
    inline constexpr int s2VcaIndex        = 15;   ///< Stage 2 VCA circuit enable (toggle, default 0)
    inline constexpr int s2FetIndex        = 16;   ///< Stage 2 FET circuit enable (toggle, default 0)
    inline constexpr int s2OptoIndex       = 17;   ///< Stage 2 OPTO circuit enable (toggle, default 1)
    inline constexpr int s2ExtIndex        = 18;   ///< Stage 2 external sidechain enable (toggle, default 0)

    inline constexpr int inputGainIndex    = 19;   ///< Gain-compensated drive: -15.0 .. +15.0 dB (default 0.0 dB)
    inline constexpr int mixIndex          = 20;   ///< PDC-aligned Dry/Wet mix: 0.0 .. 1.0 (default 1.0)
    inline constexpr int oversample4xIndex = 21;   ///< 4x polyphase oversampling: 0 = 1x (0 smp), 1 = 4x (16 smp)
    inline constexpr int powerIndex        = 22;   ///< Click-free bypass: 0 = bypassed, 1 = active (default 1)

    inline constexpr int paramCount        = 23;

    struct Telemetry
    {
        float stage1GrDb   = 0.0f;  ///< Stage 1 gain reduction in dB (<= 0.0f, 0 when stage bypassed)
        float stage2GrDb   = 0.0f;  ///< Stage 2 gain reduction in dB (<= 0.0f, 0 when stage bypassed)
        float totalGrDb    = 0.0f;  ///< Combined serial GR in dB (<= 0.0f, clamped >= -40.0f)
        bool  extScActive  = false; ///< True when s2_ext >= 0.5f AND host sidechainL/R != nullptr
        bool  oversample4x = false; ///< Current active 4x oversampling mode
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;
}
