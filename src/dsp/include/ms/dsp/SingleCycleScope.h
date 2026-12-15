#pragma once

#include <string>
#include <vector>

/** Pitch-locked single-cycle oscilloscope analysis (ADR-0162).
    Runs strictly off the audio thread (UI thread or offline tests) on a read-only copy of
    mono audio samples; never modifies audio output and never allocates on the audio thread. */
namespace ms::dsp::scope
{
    inline constexpr int displaySamples = 256;

    enum class LockState
    {
        silent,
        locked,
        unlocked
    };

    struct Options
    {
        bool averageCycles = false;     ///< average up to maxAverageCycles consecutive periods
        int maxAverageCycles = 4;       ///< clamped to [1, 8]
        double minHz = 27.5;            ///< lowest trackable fundamental (A0)
        double maxHz = 2000.0;          ///< highest trackable fundamental
    };

    struct Result
    {
        LockState state = LockState::silent;
        double frequencyHz = 0.0;
        double periodSamples = 0.0;
        double anchorStart = 0.0;       ///< sample index in the input buffer where cycle 0 starts
        int averagedCycles = 0;
        float confidence = 0.0f;        ///< 0..1 periodicity confidence
        float peak = 0.0f;
        float rms = 0.0f;
        std::string statusText;         ///< e.g. "Locked", "Silent", "Unlocked (noise / polyphonic)"
        std::vector<float> cycle;       ///< displaySamples points: pitch-locked cycle (or raw window when unlocked)
    };

    struct PairResult
    {
        Result after;                   ///< primary post-FX analysis
        Result before;                  ///< pre-FX comparison trace aligned to the same cycle phase when locked
        bool hasBefore = false;
    };

    /** Analyses a mono audio block (oldest first) and extracts a phase-stable single cycle. */
    [[nodiscard]] Result analyze (const float* samples, int count, double sampleRate, const Options& opt = {});

    /** Analyses a pre-FX and post-FX pair of mono audio blocks of the same channel, aligning
        the Before trace to the locked cycle period and phase anchor for direct comparison. */
    [[nodiscard]] PairResult analyzePair (const float* preSamples, int preCount,
                                          const float* postSamples, int postCount,
                                          double sampleRate, const Options& opt = {});

    /** Formats a pitch frequency into a readable note label such as "110.0 Hz (A2)". */
    [[nodiscard]] std::string formatPitchLabel (double frequencyHz);
}
