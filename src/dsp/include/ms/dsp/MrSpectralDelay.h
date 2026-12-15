#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** F12 · Mr Spectral Delay (ADR-0163): 3-region multiband spectral delay with Linkwitz-Riley 24 dB/oct
    complementary crossovers, independent per-region delay time (ms or tempo-synced beats), bounded
    feedback with internal saturation safety, per-region dB gain, smooth delay/parameter glide,
    configurable tail policy (Natural Decay / Clear on Stop), and zero extra APDC latency.
    Pure C++20, zero audio-thread allocations/locks. */
namespace ms::dsp::spectralDelay
{
    inline constexpr int numRegions = 3;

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
        numParams
    };

    /** Returns beat duration for a sync choice index (0..8: 1/16, 1/8T, 1/8, 1/8D, 1/4T, 1/4, 1/4D, 1/2, 1/1). */
    [[nodiscard]] double syncChoiceBeats (int index) noexcept;

    /** Converts a region's time/sync settings and song BPM into target delay in milliseconds (clamped to [1, 2000]). */
    [[nodiscard]] double regionDelayMs (bool syncMode, float freeMs, int syncIndex, double bpm) noexcept;

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}
