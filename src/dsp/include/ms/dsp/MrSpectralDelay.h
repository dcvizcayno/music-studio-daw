#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

/** F12 - Mr Spectral Delay (ADR-0163, v5.1): 3-region multiband spectral delay with Linkwitz-Riley
    24 dB/oct complementary crossovers, independent per-region delay time (ms or tempo-synced beats),
    bounded feedback with internal saturation safety, per-region dB gain, smooth delay/parameter
    glide, configurable tail policy (Natural Decay / Clear on Stop), post-mix overall output trim
    (strictly outside feedback loops), lock-free read-only stereo analysis tap, and zero extra APDC
    latency. Pure C++20, zero audio-thread allocations/locks. */
namespace ms::dsp::spectralDelay
{
    inline constexpr int numRegions = 3;
    inline constexpr int analysisFftSize = 4096;

    enum ParamIndex : int
    {
        pLowMidHz = 0,
        pMidHighHz,
        pSync,
        pLowMs,
        pLowSync,
        pLowFb,
        pLowGain,
        pMidMs,
        pMidSync,
        pMidFb,
        pMidGain,
        pHighMs,
        pHighSync,
        pHighFb,
        pHighGain,
        pGlideMs,
        pMix,
        pTailPolicy,
        pOutputGainDb,
        numParams
    };

    /** Preallocated snapshot filled by readAnalysisSnapshot() on the UI thread (zero audio-thread locks/FFT). */
    struct AnalysisSnapshot
    {
        std::uint64_t writePosition = 0;
        std::uint64_t generation = 0;
        double sampleRate = 48000.0;
        float peakL = 0.0f;
        float peakR = 0.0f;
        std::array<float, numRegions> bandEnergy {};
        int validFrames = 0;
        std::array<float, analysisFftSize> preL {};
        std::array<float, analysisFftSize> preR {};
        std::array<float, analysisFftSize> postL {};
        std::array<float, analysisFftSize> postR {};
    };

    /** Returns beat duration for a sync choice index (0..8: 1/16, 1/8T, 1/8, 1/8D, 1/4T, 1/4, 1/4D, 1/2, 1/1). */
    [[nodiscard]] double syncChoiceBeats (int index) noexcept;

    /** Converts a region's time/sync settings and song BPM into target delay in milliseconds (clamped to [1, 2000]). */
    [[nodiscard]] double regionDelayMs (bool syncMode, float freeMs, int syncIndex, double bpm) noexcept;

    /** Exact 4th-order Linkwitz-Riley normalized band magnitude weights { Low, Mid, High } at `freqHz`
        for the given crossover frequencies and sample rate. Weights sum identically to 1.0. */
    [[nodiscard]] std::array<double, numRegions> crossoverWeights (double freqHz,
                                                                   double lowMidHz,
                                                                   double midHighHz,
                                                                   double sampleRate = 48000.0) noexcept;

    /** Refcounted read-only analysis subscription (audio thread skips tap writes when count == 0). */
    void addAnalysisSubscriber (const Effect&) noexcept;
    void removeAnalysisSubscriber (const Effect&) noexcept;
    [[nodiscard]] bool isAnalysisActive (const Effect&) noexcept;

    /** Lock-free read of the latest stereo pre/post analysis window, output peak magnitudes, and
        per-band wet return peak energy. Returns false if `effect` is not MrSpectralDelay, no new
        frames arrived since `lastWritePos`, or an overflow/reset occurred during the copy. */
    [[nodiscard]] bool readAnalysisSnapshot (const Effect& effect,
                                             AnalysisSnapshot& out,
                                             std::uint64_t lastWritePos = 0,
                                             bool consumePeaks = true) noexcept;

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}
