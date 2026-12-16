#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr OSS (ADR-0188): Variable-mu tube feedback limiting amplifier with gain-compensated
    INPUT drive (0..60 dB), stepped ratios (2:1, 4:1, 8:1, 12:1), improved 4-control
    detector (HPF, Mid bell, HF dynamic shelf), external sidechain with safe 0 dB GR
    fallback when disconnected, switchable interstage transformer, PDC-aligned parallel
    MIX, optional 4x polyphase oversampling (0 / 16 samples), and click-free POWER bypass. */
namespace ms::dsp::mrOss
{
    inline constexpr float kNominalInputDb   = 18.0f;   ///< Nominal unity INPUT dial setting (dB)
    inline constexpr float kFixedThresholdDb = -18.0f;  ///< Fixed internal detector threshold (dBFS)

    inline constexpr int inputDbIndex      = 0;   ///< 0.0 .. 60.0 dB (default 18.0 dB, gain-compensated)
    inline constexpr int outputDbIndex     = 1;   ///< -30.0 .. +30.0 dB (default 0.0 dB)
    inline constexpr int ratioIndex        = 2;   ///< 0=2:1, 1=4:1, 2=8:1, 3=12:1 (default 1 = 4:1)
    inline constexpr int attackMsIndex     = 3;   ///< 0.1 .. 2.0 ms (log, default 0.6 ms)
    inline constexpr int releaseMsIndex    = 4;   ///< 27.0 .. 572.0 ms (log, default 160.0 ms)
    inline constexpr int mixPctIndex       = 5;   ///< 0.0 .. 1.0 (default 1.0)
    inline constexpr int scHpfHzIndex      = 6;   ///< 20.0 .. 500.0 Hz (log, default 20.0 Hz = flat)
    inline constexpr int scMidFreqHzIndex  = 7;   ///< 500.0 .. 10000.0 Hz (log, default 2500.0 Hz)
    inline constexpr int scMidGainDbIndex  = 8;   ///< -6.0 .. +6.0 dB (default 0.0 dB)
    inline constexpr int scHfDbIndex       = 9;   ///< -16.0 .. 0.0 dB (default 0.0 dB = FLAT)
    inline constexpr int extScIndex        = 10;  ///< External key toggle: 0 = internal, 1 = external (default 0)
    inline constexpr int interstageIndex   = 11;  ///< Interstage transformer: 0 = OUT, 1 = IN (default 1)
    inline constexpr int powerIndex        = 12;  ///< Click-free true bypass: 0 = bypassed, 1 = active (default 1)
    inline constexpr int oversample4xIndex = 13;  ///< 4x polyphase oversampling: 0 = 1x (0 smp), 1 = 4x (16 smp)

    inline constexpr int paramCount        = 14;

    struct Telemetry
    {
        float gainReductionDb = 0.0f;  ///< Active gain reduction in dB (<= 0.0f, clamped >= -40.0f; 0.0f when bypassed or disconnected ext_sc)
        float hfReductionDb   = 0.0f;  ///< Dynamic HF attenuation in dB (<= 0.0f, 0.0f when sc_hf_db == 0.0f)
        bool  extScActive     = false; ///< True when ext_sc >= 0.5f AND host sidechainL/R != nullptr
        bool  interstageIn    = true;  ///< True when interstage >= 0.5f
        bool  oversample4x    = false; ///< Current active 4x oversampling mode
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;
}
