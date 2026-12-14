#pragma once

#include <atomic>
#include <cstdint>
#include <utility>
#include <vector>

/** Pure C++20 offline monophonic vocal pitch analysis and non-destructive pitch-edit renderer
    for Mr Vocal PitchTune Note Editor mode (ADR-0150, Stage B).
    - No JUCE dependencies; safe to run on any worker thread with cooperative cancellation.
    - Decomposes each analyzed note into: median center + slow drift + vibrato (4..8.5 Hz).
    - Re-renders directly from the immutable raw source audio (zero generational resampling).
    - Untouched notes and protected unvoiced consonant / breath spans remain bit-identical. */
namespace ms::dsp
{
    struct VocalPitchFrame
    {
        double timeSec = 0.0;
        float midi = -1.0f;            ///< continuous MIDI pitch (e.g. 69.0 = A4), -1 when unvoiced
        float confidence = 0.0f;       ///< 0..1 YIN periodicity confidence
        float rmsDb = -120.0f;         ///< local 20 ms frame RMS in dBFS
        bool voiced = false;
        bool unvoicedConsonant = false; ///< sibilant / plosive / breath frame protected from pitch shifting
    };

    struct VocalAnalyzedNote
    {
        std::uint64_t id = 0;          ///< deterministic 1-based id within an analysis pass
        double startSec = 0.0;
        double endSec = 0.0;
        float medianMidi = 60.0f;      ///< median continuous MIDI pitch of voiced frames
        float startDriftCents = 0.0f;  ///< slow pitch deviation near note onset (cents vs median)
        float endDriftCents = 0.0f;    ///< slow pitch deviation near note release (cents vs median)
        float vibratoDepthCents = 0.0f;///< estimated peak vibrato excursion (cents)
        float vibratoRateHz = 0.0f;    ///< estimated vibrato rate (Hz, 0 if none)
        float meanConfidence = 0.0f;
    };

    struct VocalAnalysisResult
    {
        double sampleRate = 48000.0;
        double durationSec = 0.0;
        double regionStartSec = 0.0;
        double regionEndSec = 0.0;
        double hopSec = 0.005;
        std::vector<VocalPitchFrame> frames;
        std::vector<VocalAnalyzedNote> notes;
        std::vector<std::pair<double, double>> protectedSpans;
        bool cancelled = false;
    };

    struct VocalNoteEdit
    {
        double startSec = 0.0;
        double endSec = 0.0;
        float origMedianMidi = 60.0f;
        float centerOffsetCents = 0.0f;  ///< signed pitch-center shift in cents (-1200..+1200)
        float driftCorrection = 0.0f;    ///< 0 = keep original slow drift, 1 = flatten slow drift
        float vibratoScale = 1.0f;       ///< 0 = flatten vibrato, 1 = keep original, 2 = deepen 2x
        bool locked = false;             ///< protected note: never pitch-shifted
        /** Optional user-drawn absolute pitch curve anchors: (timeSec, targetMidi).
            When non-empty, replaces parametric center/drift/vibrato inside the note with a
            20 ms cosine edge blend so parametric and curve edits never double-add. */
        std::vector<std::pair<double, float>> curveAnchors;
    };

    /** Runs cancellable monophonic vocal pitch analysis over `mono[0..numSamples)`.
        Optional `regionStartSec` / `regionEndSec` restrict analysis to a sub-range (0, 0 = full file). */
    [[nodiscard]] VocalAnalysisResult analyzeVocalMono (const float* mono, int numSamples, double sampleRate,
                                                        double refA4Hz = 440.0,
                                                        double regionStartSec = 0.0,
                                                        double regionEndSec = 0.0,
                                                        const std::atomic<bool>* cancelFlag = nullptr);

    /** Non-destructively renders `edits` directly from immutable source channels (`srcL`, optional `srcR`)
        into `dstL` (and optional `dstR`). Returns false if cancelled before completion.
        Untouched spans and `protectedSpans` (from `extraProtectedSpans` or `analysis.protectedSpans`)
        are copied bit-identically with 10 ms equal-power boundary crossfades. */
    [[nodiscard]] bool renderVocalPitchEdits (const float* srcL, const float* srcR, int numSamples, double sampleRate,
                                              const VocalAnalysisResult& analysis,
                                              const std::vector<VocalNoteEdit>& edits,
                                              const std::vector<std::pair<double, double>>& extraProtectedSpans,
                                              float* dstL, float* dstR,
                                              const std::atomic<bool>* cancelFlag = nullptr);

    /** Quantizes `midi` to the nearest pitch allowed by 12-bit `pitchClassMask` (bit 0 = C .. bit 11 = B),
        returning the signed correction offset in cents. */
    [[nodiscard]] float nearestScaleOffsetCents (float midi, std::uint16_t pitchClassMask) noexcept;
}
