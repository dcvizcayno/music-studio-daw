#pragma once

#include <ms/dsp/Effects.h>

#include <limits>
#include <memory>
#include <vector>

/** Mr Machinist (ADR-0190): vintage tube-driven tape machine.
    Audio path: input trim -> tube stage -> record shaping and biased tape saturation (one 4x oversampling pass)
    -> replay response -> stereo-linked wow/flutter -> VU tap -> latency-aligned inverse input trim -> calibrated
    hiss -> clean output trim.
    - INPUT is compensated: the reciprocal of the smoothed input gain, delayed by exactly latencySamples(), is
      applied after the colouring, so a quiet linear signal keeps its level and a hot one changes texture.
    - DRIVE moves the tube operating point and tape saturation; the small-signal slope stays 1.
    - Latency is a fixed integer (oversampler 16 + 1 ms wow/flutter centre + 4 interpolation guard samples),
      recomputed in prepare() per sample rate and never changed per sample.
    - NOISE is Off (index 0, exact silence once the ramp has finished) or -120 .. -40 dBFS RMS in 1 dB steps
      (index 1 .. 81), measured at the hiss tap with OUTPUT at 0 dB; INPUT and DRIVE never change it.
    - The VU tap sits after replay and wow/flutter and before the inverse trim and hiss.
    Pure C++20, no JUCE, no allocation or locks in process(). */
namespace ms::dsp::mrMachinist
{
    inline constexpr int inputDbIndex     = 0;   ///< Input trim: -24 .. +24 dB (default 0)
    inline constexpr int driveIndex       = 1;   ///< Drive: 0.0 .. 10.0 (default 0)
    inline constexpr int outputDbIndex    = 2;   ///< Output trim: -24 .. +24 dB (default 0)
    inline constexpr int ipsIndex         = 3;   ///< 0 = 7.5 IPS, 1 = 15 IPS (default 1)
    inline constexpr int wowFlutterIndex  = 4;   ///< Linked wow/flutter amount 0 .. 1 (default 0)
    inline constexpr int noiseIndex       = 5;   ///< 0 = Off, 1 .. 81 = -120 .. -40 dBFS RMS (default 0)
    inline constexpr int biasIndex        = 6;   ///< Bias -1 .. +1 (-100% .. +100%, default 0)

    inline constexpr int noiseStepCount   = 82;  ///< Off + 81 levels

    /** Hiss target in dBFS RMS for a noise index (0 = Off -> -infinity, 1 -> -120, 81 -> -40). */
    [[nodiscard]] inline float noiseTargetDbfs (int index) noexcept
    {
        if (index <= 0)
            return -std::numeric_limits<float>::infinity();
        return -121.0f + static_cast<float> (index > 81 ? 81 : index);
    }

    struct Telemetry
    {
        float vuDb = -20.0f;          ///< VU reading, 0 VU = a 1 kHz sine at -18 dBFS peak at the meter tap
        float outputPeakDb = -96.0f;  ///< Final output peak (held, slowly falling), dBFS
        bool overload = false;        ///< Latched: the final output reached 0 dBFS; cleared by clearOverload()
        float driveActivity = 0.0f;   ///< 0 .. 1 how hard the tube and tape stages are being driven
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;
    void clearOverload (Effect&) noexcept;
}
