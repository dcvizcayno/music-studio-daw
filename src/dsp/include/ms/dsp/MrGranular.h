#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <memory>
#include <vector>

/** F13 · Mr Granular (ADR-0164): bounded circular-ring live granular texture processor.
    Captures recent stereo input into a bounded 2.0-second ring buffer (max 192,000 frames),
    synthesizes overlapping Hann-windowed grains from a fixed 16-voice pool (zero audio-thread
    allocations/locks), supports Capture Hold with explicit versioned state persistence via
    Effect::saveState()/loadState(), deterministic saved random seed for bit-identical repeatable
    exports, and explicit missing-capture reporting when Hold is active with an empty buffer. */
namespace ms::dsp::granular
{
    inline constexpr int maxVoices = 16;
    inline constexpr int maxRingFramesCap = 192000;   // <= 2.0 s @ 96 kHz (~1.5 MB stereo float)
    inline constexpr int waveformBins = 64;

    enum ParamIndex : int
    {
        pHold = 0,
        pGrainMs,
        pDensity,
        pPitch,
        pPosition,
        pSpread,
        pMix,
        pSeed,
        numParams
    };

    struct Telemetry
    {
        bool holding = false;
        bool hasCapture = false;
        bool captureMissing = false;   ///< true when Hold is active but no audio has been captured or restored
        int activeVoices = 0;
        float capturedSeconds = 0.0f;
        float bufferSeconds = 2.0f;
        std::array<float, waveformBins> envelope {};
    };

    /** Lock-free UI telemetry snapshot for an active Mr Granular effect instance. */
    [[nodiscard]] Telemetry telemetry (const Effect&);

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}
