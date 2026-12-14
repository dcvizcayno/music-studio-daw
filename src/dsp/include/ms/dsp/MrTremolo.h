#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr Tremolo (Pre-P2 Batch C2+C3, ADR-0143): zero-latency unified Tremolo & AutoPan modulator.
    - Shares one beat-locked multi-shape LFO (Sine, Triangle, Soft Square, Saw) with free Hz (0.1..20 Hz)
      or host-BPM sync (1/32 .. 4 bars) and exact timeline beat alignment across transport seeks.
    - Tremolo mode: stereo amplitude modulation with adjustable stereo phase (0..180 deg).
    - AutoPan mode: constant-power (-3 dB equal-power) stereo panning with zero center level drop.
    - Edge smoothing (Smooth 0..100%) prevents clicks on Square/Saw edges; Depth = 0% at Output = 0 dB
      is bit-transparent dry identity. */
namespace ms::dsp::mrTremolo
{
    inline constexpr int modeIndex     = 0;   ///< 0 = Tremolo, 1 = AutoPan (default 0)
    inline constexpr int syncIndex     = 1;   ///< 0 = Free Hz, 1 = Tempo sync (default 1)
    inline constexpr int rateIndex     = 2;   ///< Free LFO rate: 0.1 .. 20.0 Hz (default 2.0 Hz)
    inline constexpr int syncRateIndex = 3;   ///< Synced period choice: 0..10 (1/32 .. 4 bars, default 4 = 1/8)
    inline constexpr int depthIndex    = 4;   ///< Modulation depth: 0.0 .. 1.0 (default 0.70)
    inline constexpr int shapeIndex    = 5;   ///< Waveform: 0=Sine, 1=Triangle, 2=Soft Square, 3=Saw (default 0)
    inline constexpr int phaseIndex    = 6;   ///< Stereo / LFO phase offset: 0 .. 180 deg (default 0 deg)
    inline constexpr int smoothIndex   = 7;   ///< Edge smoothing: 0.0 .. 1.0 (default 0.20)
    inline constexpr int outputIndex   = 8;   ///< Output trim: -12.0 .. +12.0 dB (default 0.0 dB)

    struct Telemetry
    {
        float phase  = 0.0f;   ///< Current LFO phase in [0, 1)
        float gainL  = 1.0f;   ///< Current L gain multiplier
        float gainR  = 1.0f;   ///< Current R gain multiplier
        float rateHz = 2.0f;   ///< Effective LFO rate in Hz
        int   mode   = 0;      ///< 0 = Tremolo, 1 = AutoPan
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;
    [[nodiscard]] double syncChoiceBeats (int choiceIndex) noexcept;
}
