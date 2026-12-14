#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** MrTone EQ (ADR-0123): a transformer-balanced active Baxandall tone shaper.
    Signal order: Input transformer -> gain-compensated IN drive -> active 1st-order Baxandall
    low shelf (50–400 Hz, ±16 dB) and high shelf (3–10 kHz, ±16 dB) -> output transformer
    (overloaded by IN drive and EQ boosts) -> inverse IN compensation -> clean OUT trim.
    Runs 4x oversampled (16 samples latency, automatically compensated by the mixer). */
namespace ms::dsp::mrToneEq
{
    /** Parameter indexes, in paramSpecs order (stable: songs store parameters by id). */
    inline constexpr int lowGainIndex = 0, lowFreqIndex = 1, highFreqIndex = 2, highGainIndex = 3,
                         inputIndex = 4, outputIndex = 5;

    /** Analytic magnitude in dB of the combined 1st-order Baxandall low and high shelves at `hz`. */
    [[nodiscard]] double shelfMagnitudeDb (double hz, double lowFreqHz, double lowGainDb,
                                           double highFreqHz, double highGainDb) noexcept;

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}
