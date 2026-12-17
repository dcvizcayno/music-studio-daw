#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr Lovendor (ADR-0197): Native-rate parallel DI color and harmonic bass enhancer.
    Signal flow (unity-preserving parallel delta recombination, 0-sample latency, zero oversampling):
      - Unmodified original input x feeds both branches independently plus one dry reference:
          Active output = G * [x + p * m * (D - x) + q * (g * N - x)]
        where D is the level-compensated DI path, N is the ND bass bell + parallel harmonic path,
        m is DI Mix (0..1), g is ND Output linear gain, G is Master Volume linear gain, and
        p, q are click-free 10 ms enable ramps (0..1).
      - DI branch: level-scaled contour (70 Hz low shelf, 1.2 kHz mid presence, 8 kHz upper shelf),
        smooth bounded mildly asymmetric waveshaper with 1st-order ADAA on the nonlinear delta
        (preserving the untouched linear term), DC blocker on the color contribution, and
        deterministic stereo-linked level compensation.
      - ND branch: continuous log-frequency broad bell (60..180 Hz, Q ~ 0.85) with built-in +1.0 dB
        small-signal lift at Boost = 0 dB (+11.0 dB at Boost = 10 dB), plus parallel focused
        band-extracted 2nd and 3rd harmonic generator with 1st-order ADAA, DC/HF rejection, and
        clean post-ND Output trim (-10..+10 dB).
      - Post-master lock-free telemetry: loudest-channel Output VU (-18 dBFS peak sine = 0 VU,
        ~300 ms ballistics), separate L/R post-master sample peaks, and resettable clip latch.
    Pure C++20, zero JUCE dependencies, real-time safe after prepare(). */
namespace ms::dsp::mrLovendor
{
    inline constexpr int diPowerIndex      = 0;   ///< DI Power toggle: 0 = Off, 1 = On (default 0)
    inline constexpr int diLevelIndex      = 1;   ///< DI Level: 0 .. 100 % (default 0)
    inline constexpr int diMixIndex        = 2;   ///< DI Mix: 0 .. 100 % (default 50)
    inline constexpr int ndPowerIndex      = 3;   ///< ND Power toggle: 0 = Off, 1 = On (default 1)
    inline constexpr int ndFrequencyIndex  = 4;   ///< ND Frequency: 60 .. 180 Hz log (default 100)
    inline constexpr int ndBoostIndex      = 5;   ///< ND Boost: 0 .. 10 dB extra over +1.0 dB base lift (default 0)
    inline constexpr int ndOutputIndex     = 6;   ///< ND Output: -10 .. +10 dB clean branch trim (default 0)
    inline constexpr int masterVolumeIndex = 7;   ///< Master Volume: -24 .. +12 dB clean post-sum gain (default 0)

    inline constexpr int paramCount        = 8;

    inline constexpr float vuReferencePeak = 0.125892541f;   ///< -18 dBFS peak sine = 0 VU
    inline constexpr float clipThreshold   = 0.999f;         ///< >= ~0 dBFS latches clip

    /** Per-channel state for 1st-order ADAA applied strictly to the nonlinear delta (odd + even). */
    struct Adaa1DeltaState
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

    /** Lock-free post-master metering snapshot for the native editor and tests. */
    struct Telemetry
    {
        float vuDb        = -40.0f;    ///< Loudest-channel Output VU (-40..+12 VU; -18 dBFS peak sine = 0 VU)
        float peakLeftDb  = -120.0f;   ///< Post-master left sample peak (dBFS)
        float peakRightDb = -120.0f;   ///< Post-master right sample peak (dBFS)
        bool  clipped     = false;     ///< Latched true when post-master peak >= clipThreshold
        bool  hasSignal   = false;     ///< True when post-master output is above -90 dBFS
    };

    /** Standalone DI waveshaper nonlinear delta + linear term without ADAA (test oracle for A05). */
    [[nodiscard]] double diShaperNaive (double x, double levelNorm) noexcept;

    /** Standalone DI waveshaper with 1st-order ADAA on the nonlinear delta and untouched linear term. */
    [[nodiscard]] double diShaperAdaa1 (double x, double levelNorm, Adaa1DeltaState& state) noexcept;

    /** Standalone ND parallel harmonic generator (purely nonlinear 2nd + 3rd) without ADAA (test oracle for A05). */
    [[nodiscard]] double ndHarmonicNaive (double x, double boostNorm) noexcept;

    /** Standalone ND parallel harmonic generator with 1st-order ADAA on the odd + even nonlinearities. */
    [[nodiscard]] double ndHarmonicAdaa1 (double x, double boostNorm, Adaa1DeltaState& state) noexcept;

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;
    void resetClip (Effect&) noexcept;

    /** Test-only oracle switch (NOT a public user parameter) to compare shipping ADAA against an
        otherwise identical unprotected reference in Gate A05. Always defaults to true. */
    void setAdaaEnabledForTesting (Effect&, bool enabled) noexcept;
    [[nodiscard]] bool isAdaaEnabledForTesting (const Effect&) noexcept;
}
