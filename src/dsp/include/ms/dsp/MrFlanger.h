#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr Flanger (Pre-P2 Batch C1, ADR-0142): zero-latency modulated comb flanger.
    - Short 4-point Catmull-Rom cubic fractional stereo delay line (0.3 .. 12.0 ms base delay).
    - Free Hz (0.02 .. 8.0 Hz) or host-BPM synced LFO (1/16 .. 8 bars) with stereo phase offset (0..180 deg).
    - Bounded bipolar feedback (-95% .. +95%) with 15 Hz DC blocker and soft saturation for hollow negative
      and classic positive jet combs without runaway or DC drift.
    - Exact dry passthrough at Mix = 0%, deterministic reset (SYS-03), and lock-free LFO telemetry. */
namespace ms::dsp::mrFlanger
{
    inline constexpr int rateIndex     = 0;   ///< Free LFO rate: 0.02 .. 8.0 Hz (default 0.35 Hz)
    inline constexpr int syncIndex     = 1;   ///< Tempo sync: 0 = Free Hz, 1 = Sync to BPM (default 0)
    inline constexpr int syncRateIndex = 2;   ///< Synced period choice: 0..9 (1/16 .. 8 bars, default 6 = 1 bar)
    inline constexpr int depthIndex    = 3;   ///< Modulation depth: 0.0 .. 1.0 (default 0.65)
    inline constexpr int delayIndex    = 4;   ///< Base delay: 0.3 .. 12.0 ms (default 2.4 ms)
    inline constexpr int feedbackIndex = 5;   ///< Bipolar feedback: -0.95 .. +0.95 (default +0.45)
    inline constexpr int phaseIndex    = 6;   ///< Stereo LFO phase offset (R vs L): 0 .. 180 deg (default 90 deg)
    inline constexpr int mixIndex      = 7;   ///< Dry/Wet mix: 0.0 .. 1.0 (default 0.50)

    struct Telemetry
    {
        float phaseL   = 0.0f;   ///< L LFO phase in [0, 1)
        float phaseR   = 0.25f;  ///< R LFO phase in [0, 1)
        float delayMsL = 2.4f;   ///< Current L delay in ms
        float delayMsR = 2.4f;   ///< Current R delay in ms
        float rateHz   = 0.35f;  ///< Effective LFO frequency in Hz
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;
    [[nodiscard]] double syncChoiceBeats (int choiceIndex) noexcept;
}
