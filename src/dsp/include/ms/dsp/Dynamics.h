#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Two character compressors (ADR-0101), our own designs after how two classic kinds of studio
    compressor are used: a fast FET-style peak catcher and a slow optical-style leveler. They are
    often used as a pair, the FET first. */
namespace ms::dsp::fet
{
    /** Parameter indexes, in paramSpecs order (stable: songs store parameters by id). */
    inline constexpr int inputIndex = 0, outputIndex = 1, attackIndex = 2, releaseIndex = 3, ratioIndex = 4,
                         allIndex = 5, keyCutIndex = 6, colourIndex = 7, mixIndex = 8, compressIndex = 9;

    /** The level, in dBFS after the input gain, where compression starts. Input drives into it. */
    inline constexpr float thresholdDb = -10.0f;

    /** The 1 to 7 dials run like the hardware they follow: 7 is the fastest. */
    [[nodiscard]] float attackMs (float dial) noexcept;    ///< 1 = 0.8 ms .. 7 = 0.02 ms
    [[nodiscard]] float releaseMs (float dial) noexcept;   ///< 1 = 1100 ms .. 7 = 50 ms

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}

namespace ms::dsp::opto
{
    inline constexpr int peakReductionIndex = 0, gainIndex = 1, limitIndex = 2, emphasisIndex = 3, keyCutIndex = 4,
                         colourIndex = 5, mixIndex = 6;

    /** Peak reduction 0..100 sets the threshold, gain 0..100 the make-up. */
    [[nodiscard]] float thresholdDb (float peakReduction) noexcept;   ///< 0 = 0 dBFS .. 100 = -50 dBFS
    [[nodiscard]] float makeupDb (float gain) noexcept;               ///< 40 = 0 dB, 0.5 dB a step

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}
