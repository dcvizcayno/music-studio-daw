#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr Britie (ADR-0189): Classic British channel strip and dynamics processor with three
    independently bypassable and 4x-oversampleable stages at a constant 48-sample latency:
    1. Preamp Front End (Direct or Via Preamp: AMP Line/Mic + 13 gain steps, 12 dB/oct
       Butterworth HPF/LPF, polarity invert, clean output trim).
    2. Channel EQ & Preamp (Line/Mic input stage, 12 dB/oct HPF, broad low shelf, mid bell,
       fixed 10 kHz high shelf, clean post-EQ trim).
    3. Dynamics (stereo-linked peak Compressor with 3-band sidechain EQ and external key ->
       post-compressor Limiter -> time-aligned complementary linear MIX -> clean final GAIN),
       with independent manual and program-dependent Auto1/Auto2 recovery per stage. */
namespace ms::dsp::mrBritie
{
    inline constexpr int   kLatencySamples  = 48;     ///< Constant 3 x 16-sample latency across all modes
    inline constexpr float kRefZeroDbrDbfs  = -18.0f; ///< Calibration reference: 0 dBr = -18.0 dBFS peak

    // ---------------------------------------------------------------- Preamp Front End (0..9)
    inline constexpr int viaPreampIndex    = 0;  ///< Toggle: 0 = Direct, 1 = Via Preamp
    inline constexpr int preAmpInIndex     = 1;  ///< Toggle: Preamp AMP stage enable (default 1)
    inline constexpr int preMicIndex       = 2;  ///< Toggle: 0 = Line, 1 = Mic
    inline constexpr int preGainIndex      = 3;  ///< Choice 0..12: -20..+40 dB in 5 dB steps (default 4 = 0 dB)
    inline constexpr int preFiltersInIndex = 4;  ///< Toggle: Preamp FILTERS enable (default 1)
    inline constexpr int preHpfIndex       = 5;  ///< Choice 0..4: Off|45 Hz|70 Hz|160 Hz|360 Hz
    inline constexpr int preLpfIndex       = 6;  ///< Choice 0..4: Off|8 kHz|6 kHz|4 kHz|2 kHz
    inline constexpr int prePhaseIndex     = 7;  ///< Toggle: 0 = Normal, 1 = Polarity invert
    inline constexpr int preOutputIndex    = 8;  ///< -24.0..+24.0 dB clean preamp output trim
    inline constexpr int preOsIndex        = 9;  ///< Toggle: 0 = 1x Normal, 1 = 4x OS

    // ---------------------------------------------------------------- Channel EQ & Preamp (10..20)
    inline constexpr int chInIndex         = 10; ///< Toggle: Channel active (default 0 in Init/Clean)
    inline constexpr int chMicIndex        = 11; ///< Toggle: 0 = Line, 1 = Mic
    inline constexpr int chGainIndex       = 12; ///< -24.0..+24.0 dB channel input gain
    inline constexpr int chHpfIndex        = 13; ///< Choice 0..4: Off|50 Hz|80 Hz|160 Hz|300 Hz
    inline constexpr int chLowFreqIndex    = 14; ///< Choice 0..4: Off|35 Hz|60 Hz|110 Hz|220 Hz
    inline constexpr int chLowGainIndex    = 15; ///< -15.0..+15.0 dB broad low shelf (S=1)
    inline constexpr int chMidFreqIndex    = 16; ///< Choice 0..6: Off|360 Hz|700 Hz|1.6 kHz|3.2 kHz|4.8 kHz|7.2 kHz
    inline constexpr int chMidGainIndex    = 17; ///< -15.0..+15.0 dB mid bell (Q=0.8)
    inline constexpr int chHighGainIndex   = 18; ///< -15.0..+15.0 dB fixed 10 kHz high shelf (S=1)
    inline constexpr int chTrimIndex       = 19; ///< -24.0..+24.0 dB clean post-EQ trim
    inline constexpr int chOsIndex         = 20; ///< Toggle: 0 = 1x Normal, 1 = 4x OS

    // ---------------------------------------------------------------- Dynamics & Sidechain (21..33)
    inline constexpr int dynInIndex        = 21; ///< Toggle: Dynamics active (default 0 in Init/Clean)
    inline constexpr int limThreshIndex    = 22; ///< Choice 0..22: +15.0..+4.0 dBr (0.5 dB steps)
    inline constexpr int limRecoveryIndex  = 23; ///< Choice 0..5: 50 ms|100 ms|200 ms|800 ms|Auto1|Auto2
    inline constexpr int compThreshIndex   = 24; ///< Choice 0..15: +10..-20 dBr (2 dB steps)
    inline constexpr int compRecoveryIndex = 25; ///< Choice 0..5: 100 ms|400 ms|800 ms|1500 ms|Auto1|Auto2
    inline constexpr int compRatioIndex    = 26; ///< Choice 0..4: 1.5:1|2:1|3:1|4:1|6:1
    inline constexpr int dynMixIndex       = 27; ///< 0.0..1.0 complementary linear dry/wet blend
    inline constexpr int dynGainIndex      = 28; ///< 0.0..+20.0 dB clean post-MIX final makeup gain
    inline constexpr int scLowIndex        = 29; ///< -6.0..+6.0 dB 120 Hz SC low shelf (compressor detector only)
    inline constexpr int scMidIndex        = 30; ///< -6.0..+6.0 dB 1.6 kHz SC mid bell Q=0.8 (compressor detector only)
    inline constexpr int scHighIndex       = 31; ///< -6.0..+6.0 dB 6 kHz SC high shelf (compressor detector only)
    inline constexpr int dynExtIndex       = 32; ///< Toggle: 0 = Internal, 1 = External key (reverts to internal if disconnected)
    inline constexpr int dynOsIndex        = 33; ///< Toggle: 0 = 1x Normal, 1 = 4x OS

    inline constexpr int paramCount        = 34;

    struct Telemetry
    {
        float compGrDb     = 0.0f;   ///< <= 0.0f (wet compressor GR)
        float limGrDb      = 0.0f;   ///< <= 0.0f (wet limiter GR)
        float totalWetGrDb = 0.0f;   ///< <= 0.0f (total wet GR before makeup; also published to Effect::reduction)
        float inputPeakDb  = -96.0f; ///< peak dBFS at insert input
        float outputPeakDb = -96.0f; ///< peak dBFS at insert output
        bool  overload     = false;  ///< latched when |out| >= 1.0f; cleared on click/reset/bypass
        bool  preOsActive  = false;  ///< processor pre_os >= 0.5f
        bool  chOsActive   = false;  ///< processor ch_os >= 0.5f
        bool  dynOsActive  = false;  ///< processor dyn_os >= 0.5f
        bool  extRequested = false;  ///< processor dyn_ext >= 0.5f
        bool  extConnected = false;  ///< sidechainL != nullptr && sidechainR != nullptr
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;
    void clearOverload (Effect&) noexcept;
}
