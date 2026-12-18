#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

/** MrTone EQ (ADR-0123): a transformer-balanced active Baxandall tone shaper.
    Signal order: Input transformer -> gain-compensated IN drive -> active 1st-order Baxandall
    low shelf (50-400 Hz, +/-16 dB) and high shelf (3-10 kHz, +/-16 dB) -> output transformer
    (overloaded by IN drive and EQ boosts) -> inverse IN compensation -> clean OUT trim.
    Runs 4x oversampled (16 samples latency, automatically compensated by the mixer). */
namespace ms::dsp::mrToneEq
{
    /** Parameter indexes, in paramSpecs order (stable: songs store parameters by id). */
    inline constexpr int lowGainIndex = 0, lowFreqIndex = 1, highFreqIndex = 2, highGainIndex = 3,
                         inputIndex = 4, outputIndex = 5;

    /** Read-only analysis tap constants (FFT and UI visualization run strictly off the audio thread). */
    inline constexpr int analysisFftSize = 8192;
    inline constexpr int analysisLatencySamples = 16;

    /** Preallocated snapshot filled by readAnalysisSnapshot() on the UI thread. */
    struct AnalysisSnapshot
    {
        std::uint64_t writePosition = 0;
        std::uint64_t generation = 0;
        double sampleRate = 48000.0;
        float peakL = 0.0f;
        float peakR = 0.0f;
        int validFrames = 0;
        std::array<float, analysisFftSize> preL {};
        std::array<float, analysisFftSize> preR {};
        std::array<float, analysisFftSize> postL {};
        std::array<float, analysisFftSize> postR {};
    };

    /** Analytic magnitude in dB of the combined 1st-order Baxandall low and high shelves at `hz`. */
    [[nodiscard]] double shelfMagnitudeDb (double hz, double lowFreqHz, double lowGainDb,
                                           double highFreqHz, double highGainDb) noexcept;

    /** Refcounted read-only analysis subscription (audio thread skips tap writes when count == 0). */
    void addAnalysisSubscriber (const Effect&) noexcept;
    void removeAnalysisSubscriber (const Effect&) noexcept;
    [[nodiscard]] bool isAnalysisActive (const Effect&) noexcept;

    /** Lock-free read of the latest latency-aligned Pre/Post stereo analysis window and peak magnitudes.
        Returns false if `effect` is not MrToneEq, no new frames arrived since `lastWritePos`, or an
        overflow occurred during the copy (drops analysis work safely without locking). */
    [[nodiscard]] bool readAnalysisSnapshot (const Effect& effect,
                                             AnalysisSnapshot& out,
                                             std::uint64_t lastWritePos = 0,
                                             bool consumePeaks = true) noexcept;

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}
