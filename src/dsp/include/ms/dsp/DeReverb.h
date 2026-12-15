#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

/** F04 · Room Tail Reduction — Mr DeReverb (ADR-0155).
    Pure C++20 offline Audio Editor treatment for reflected room tails after syllables:
    - Estimates per-band room decay time (RT60) directly from post-syllable energy decay curves
      on the selected recording (never uses a stationary noise profile as a substitute).
    - Defaults to conservative processing and leaves already-dry or uncertain recordings unchanged.
    - Preserves direct attacks, soft consonants, and sustained/held vowels via post-syllable
      envelope gating + 2D spectral/temporal gain smoothing (preventing metallic/hollow artifacts).
    - Exposes reduction, dry blend, and exact mathematical removed-sound audition
      (processed + removed == dry to < 1e-5).
    - Uses reflection-padded 4x sqrt-Hann COLA STFT delta synthesis so stereo channels stay
      sample-aligned and clipped or start/end boundary selections reconstruct cleanly. */
namespace ms::dsp::deReverb
{
    inline constexpr int fftSize    = 2048;
    inline constexpr int hopSize    = 512;
    inline constexpr int numBins    = fftSize / 2 + 1;
    inline constexpr int numBands   = 12;

    struct DecayEstimate
    {
        float estimatedRt60Sec    = 0.0f;  ///< Median broadband room decay time (seconds)
        float confidence          = 0.0f;  ///< 0..1 certainty that measurable room decay is present
        int decaySegmentsFound    = 0;     ///< Number of post-syllable decay tails fitted
        bool isDryOrUncertain     = true;  ///< True when take is dry, stationary, or uncertain
        std::array<float, numBands> bandRt60Sec {}; ///< Per-band estimated RT60 (80 Hz..12 kHz)
        std::string summary;               ///< Plain-language readout for Audio Editor UI
    };

    struct Request
    {
        int fromSample       = 0;          ///< Inclusive start sample in clip audio (clamped)
        int toSample         = 0;          ///< Exclusive end sample (0 = entire buffer)
        float reduction      = 0.50f;      ///< 0..1 (conservative default 50%)
        float dryBlend       = 0.15f;      ///< 0..1 dry signal blended back (default 15%)
        bool removedOnly     = false;      ///< True = output exact removed room tail (dry - processed)
        bool forceOnUncertain = false;     ///< False by default: leaves dry/uncertain material unchanged
        float manualRt60Sec  = 0.0f;       ///< > 0 overrides estimated RT60 (0 = automatic from recording)
    };

    struct Report
    {
        bool ok              = false;
        bool cancelled       = false;
        std::string error;
        DecayEstimate estimate;
        float effectiveReduction = 0.0f;   ///< Actual reduction applied after conservative certainty scaling
        float avgTailAttenDb     = 0.0f;   ///< Average attenuation measured on decaying tail frames (dB)
        float peakDelta          = 0.0f;   ///< Peak absolute sample change |out - dry|
        int framesProcessed      = 0;
    };

    /** Estimates room decay time (RT60) and wetness certainty on `[fromSample, toSample)`.
        Safe for mono or stereo, clipped peaks, silence, and short buffers. */
    [[nodiscard]] DecayEstimate estimateDecay (const std::vector<const float*>& channels,
                                               int numSamples,
                                               double sampleRate,
                                               int fromSample = 0,
                                               int toSample = 0,
                                               const std::atomic<bool>* cancel = nullptr);

    /** Applies conservative, reversible room-tail reduction (or removed-sound audition)
        over `[req.fromSample, req.toSample)`, writing same-length stereo-aligned output.
        Samples outside `[fromSample, toSample)` remain bit-identical to input. */
    [[nodiscard]] Report process (const std::vector<const float*>& inChannels,
                                  const std::vector<float*>& outChannels,
                                  int numSamples,
                                  double sampleRate,
                                  const Request& req,
                                  const std::atomic<bool>* cancel = nullptr);
}
