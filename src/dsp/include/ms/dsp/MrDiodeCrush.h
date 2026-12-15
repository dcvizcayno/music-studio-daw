#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr Di-ODECrush (ADR-0186): Classic diode-bridge bus and channel dynamics compressor with embedded ADAA.
    - Zero oversampling, strictly 0-sample latency (latencySamples() == 0).
    - Embedded 1st-order ADAA diode-bridge & transformer waveshaper (odd + even harmonics scaling with level & GR)
      with ill-conditioning fallback (|u_n - u_{n-1}| <= 1e-5) and 12 Hz 1-pole DC blocker.
    - Internal 12 dB/oct Butterworth Sidechain HPF (10 Hz Off..200 Hz) feeding stereo-linked peak/RMS hybrid detector.
    - Stepped ratio (1.5:1..6:1), attack (0.1..30 ms), release (100..1500 ms + dual-stage Auto 1 / Auto 2),
      continuous threshold (-64..0 dB), clean linear makeup gain (0..25 dB), phase-coherent Mix, and clickless Power bypass. */
namespace ms::dsp::mrDiodeCrush
{
    inline constexpr int ratioIndex      = 0;   ///< Choice: 0=1.5:1, 1=2:1, 2=3:1, 3=4:1, 4=6:1 (default 2 = 3:1)
    inline constexpr int thresholdIndex  = 1;   ///< Threshold: -64.0 .. 0.0 dB (default -12.0 dB)
    inline constexpr int attackIndex     = 2;   ///< Choice: 0=0.1 ms, 1=1 ms, 2=10 ms, 3=30 ms (default 2 = 10 ms)
    inline constexpr int releaseIndex    = 3;   ///< Choice: 0=100 ms, 1=400 ms, 2=800 ms, 3=1500 ms, 4=Auto 1, 5=Auto 2 (default 4)
    inline constexpr int scFilterIndex   = 4;   ///< Sidechain HPF: 10.0 (Off) .. 200.0 Hz log (default 10.0 Hz)
    inline constexpr int makeupGainIndex = 5;   ///< Clean makeup gain: 0.0 .. +25.0 dB (default 0.0 dB)
    inline constexpr int mixIndex        = 6;   ///< Parallel mix: 0.0 .. 1.0 (default 1.0)
    inline constexpr int powerIndex      = 7;   ///< Power toggle: 0=Off/Bypass, 1=On/Active (default 1.0)

    /** Per-channel state for the overflow-safe 1st-order ADAA diode-bridge waveshaper. */
    struct Adaa1State
    {
        double uPrev      = 0.0;
        double f1OddPrev  = 0.0;
        double f1EvenPrev = 0.0;
        bool   primed     = false;

        void reset() noexcept
        {
            uPrev      = 0.0;
            f1OddPrev  = 0.0;
            f1EvenPrev = 0.0;
            primed     = false;
        }
    };

    /** Memoryless diode-bridge nonlinearity: tanh(u) + asym * tanh^2(u) (odd + even harmonics). */
    [[nodiscard]] double naiveDiodeShape (double u, double asym = 0.12) noexcept;

    /** 1st-order Antiderivative Anti-Aliased (ADAA1) diode-bridge nonlinearity with overflow-safe
        F1(u) = ln(cosh(u)) + asym * (u - tanh(u)) and ill-conditioning fallback (|du| <= 1e-5). */
    [[nodiscard]] double adaa1DiodeShape (double u, Adaa1State& state, double asym = 0.12) noexcept;

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}
