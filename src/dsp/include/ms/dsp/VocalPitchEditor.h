#pragma once

#include <atomic>
#include <cstdint>
#include <utility>
#include <vector>

/** Pure C++20 offline monophonic vocal pitch analysis and non-destructive pitch/timing/formant/gain
    renderer for Mr Vocal PitchTune Note Editor mode (ADR-0150, Stages B & C).
    - No JUCE dependencies; safe to run on any worker thread with cooperative cancellation.
    - Decomposes each analyzed note into: median center + slow drift + vibrato (4..8.5 Hz).
    - Re-renders directly from the immutable raw source audio (zero generational resampling).
    - Untouched notes and untouched protected unvoiced consonant / breath spans remain bit-identical. */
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
        bool isSibilant = false;        ///< high-frequency sibilant frame ('s', 'sh', 't') for Stage C2 trim
        bool isBreath = false;          ///< lower-frequency unvoiced breath frame for Stage C2 trim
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
        float rmsDb = -18.0f;          ///< mean RMS level in dBFS (used by Stage C4 Audio-to-MIDI velocity)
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
        bool locked = false;             ///< protected note: never pitch-shifted or time-stretched
        /** Optional user-drawn absolute pitch curve anchors: (timeSec, targetMidi).
            When non-empty, replaces parametric center/drift/vibrato inside the note with a
            20 ms cosine edge blend so parametric and curve edits never double-add. */
        std::vector<std::pair<double, float>> curveAnchors;

        // Stage C fields (all default to 100% neutral so Stage B edits remain unchanged):
        double targetStartSec = -1.0;    ///< C1: rendered note onset in seconds (< 0 => startSec)
        double targetEndSec = -1.0;      ///< C1: rendered note release in seconds (< 0 => endSec)
        float gainDb = 0.0f;             ///< C2: per-note level trim (-24..+12 dB)
        bool formantPreserve = true;     ///< C3: preserve vocal-tract spectral envelope on pitch shifts
        float formantShiftSt = 0.0f;     ///< C3: manual formant shift (-6..+6 semitones)
        float addedVibratoCents = 0.0f;  ///< C3: optional synthetic vibrato depth (0..60 ct, off by default)
        float addedVibratoHz = 5.5f;     ///< C3: optional synthetic vibrato rate (3.5..8.5 Hz)
    };

    /** Global non-destructive render trims for Stage C2 breath & sibilance balancing. */
    struct VocalRenderOptions
    {
        float sibilanceTrimDb = 0.0f;    ///< -24..+6 dB trim on detected sibilant frames (0 = untouched)
        float breathTrimDb = 0.0f;       ///< -24..+6 dB trim on detected breath frames (0 = untouched)
    };

    /** Non-destructive key suggestion from confident analyzed vocal notes (Stage C5).
        Never modifies Song Info automatically or breaks an active Follow Song Info link. */
    struct SuggestedVocalKey
    {
        bool valid = false;
        int tonic = 0;                   ///< 0 (C) .. 11 (B)
        int modeIndex = 0;               ///< matches model::scale::Mode (0 = major, 1 = minor)
        float confidence = 0.0f;         ///< 0..1 normalized correlation confidence
    };

    /** Runs cancellable monophonic vocal pitch analysis over `mono[0..numSamples)`.
        Optional `regionStartSec` / `regionEndSec` restrict analysis to a sub-range (0, 0 = full file). */
    [[nodiscard]] VocalAnalysisResult analyzeVocalMono (const float* mono, int numSamples, double sampleRate,
                                                        double refA4Hz = 440.0,
                                                        double regionStartSec = 0.0,
                                                        double regionEndSec = 0.0,
                                                        const std::atomic<bool>* cancelFlag = nullptr);

    /** Non-destructively renders `edits` (pitch, timing, formant, per-note gain, breath/sibilance trims)
        directly from immutable source channels (`srcL`, optional `srcR`) into `dstL` (and optional `dstR`).
        Returns false if cancelled before completion. Untouched spans remain bit-identical. */
    [[nodiscard]] bool renderVocalPitchEdits (const float* srcL, const float* srcR, int numSamples, double sampleRate,
                                              const VocalAnalysisResult& analysis,
                                              const std::vector<VocalNoteEdit>& edits,
                                              const std::vector<std::pair<double, double>>& extraProtectedSpans,
                                              float* dstL, float* dstR,
                                              const std::atomic<bool>* cancelFlag = nullptr,
                                              VocalRenderOptions options = {});

    /** Quantizes `midi` to the nearest pitch allowed by 12-bit `pitchClassMask` (bit 0 = C .. bit 11 = B),
        returning the signed correction offset in cents. */
    [[nodiscard]] float nearestScaleOffsetCents (float midi, std::uint16_t pitchClassMask) noexcept;

    /** Estimates the most likely major or natural-minor key from confident analyzed vocal notes (Stage C5). */
    [[nodiscard]] SuggestedVocalKey suggestVocalKey (const VocalAnalysisResult& analysis) noexcept;
}
