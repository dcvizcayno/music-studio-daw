#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <memory>
#include <vector>

/** Studio EQ (ADR-0080): low and high cut plus seven bands, the first a low shelf, the last a high
    shelf and five bells between. Its default band frequencies sit in the seven bands the Master tab
    and the Frequency view show, so each handle starts in the band of the same colour. */
namespace ms::dsp::studioEq
{
    inline constexpr int bandCount = 7;
    inline constexpr float minGainDb = -18.0f, maxGainDb = 18.0f;
    inline constexpr float minQ = 0.3f, maxQ = 10.0f;
    inline constexpr float cutOffLowHz = 20.0f;      ///< the low cut at this frequency is off
    inline constexpr float cutOffHighHz = 20000.0f;  ///< the high cut at this frequency is off

    /** Parameter indexes (stable: songs store parameters by id, these follow paramSpecs order). */
    inline constexpr int lowCutIndex = 0, highCutIndex = 1, steepIndex = 2, outputIndex = 3;
    [[nodiscard]] int freqIndex (int band) noexcept;   ///< band 0..6
    [[nodiscard]] int gainIndex (int band) noexcept;
    [[nodiscard]] int qIndex (int band) noexcept;      ///< -1 for the two shelves
    [[nodiscard]] bool isShelf (int band) noexcept;
    [[nodiscard]] float minFreq (int band) noexcept;
    [[nodiscard]] float maxFreq (int band) noexcept;

    [[nodiscard]] const std::vector<ParamSpec>& specs();

    /** Every setting, read from parameter values in paramSpecs order (missing values = defaults). */
    struct Settings
    {
        float lowCut = cutOffLowHz, highCut = cutOffHighHz;
        bool steep = false;                  ///< 24 dB per octave cuts instead of 12
        float outputDb = 0.0f;
        std::array<float, bandCount> freq {}, gain {}, q {};

        [[nodiscard]] static Settings fromValues (const std::vector<float>& values);
        [[nodiscard]] bool lowCutOn() const noexcept { return lowCut > cutOffLowHz + 0.5f; }
        [[nodiscard]] bool highCutOn() const noexcept { return highCut < cutOffHighHz - 50.0f; }
    };

    /** The level change the EQ makes at a frequency, in dB, from its filter coefficients. */
    [[nodiscard]] float responseDb (const Settings&, double frequencyHz, double sampleRate = 48000.0);

    [[nodiscard]] std::unique_ptr<Effect> create();
}
