#pragma once

#include <cstddef>
#include <vector>

/** Tempo detection for imported audio (ADR-0089). Pure C++, no JUCE, not real-time: run it on a
    background thread. Our own method: an onset-strength envelope (positive change of band
    energy in short frames), its autocorrelation over the lags of 60 to 200 BPM, a mild
    preference for the 80 to 160 BPM range, and a check of half and double the winner. */
namespace ms::dsp::tempo
{
    struct Estimate
    {
        double bpm = 0.0;          ///< 0 when nothing periodic was found
        /** 0..1: how clearly the beat stands out (peak over the average of the autocorrelation).
            Below about 0.3 the guess should be shown as uncertain. */
        double confidence = 0.0;
        /** Other likely readings, best first (usually half and double): for "x2" and "/2". */
        std::vector<double> alternatives;
    };

    inline constexpr double minBpm = 60.0, maxBpm = 200.0;

    /** Detects the tempo of `frames` mono samples at `sampleRate`. Needs at least about four
        seconds of audio; shorter input gives bpm 0. Only the first `maxSeconds` are read. */
    [[nodiscard]] Estimate detect (const float* mono, std::size_t frames, double sampleRate, double maxSeconds = 60.0);

    /** The onset-strength envelope detect() uses, one value per hop (exposed for tests). */
    [[nodiscard]] std::vector<float> onsetEnvelope (const float* mono, std::size_t frames, double sampleRate, double& hopSeconds);

    /** Rounds a detected tempo for display and for the song: to a whole BPM when within 0.15 of
        one, else to a tenth. */
    [[nodiscard]] double tidy (double bpm) noexcept;

    /** True when an import should ask what to do with the clip's tempo: a tempo was found and
        neither it nor its half or double is within `tolerance` BPM of the song tempo (a clip
        at the song tempo, or at half or double of it, already lines up with the bars). */
    [[nodiscard]] bool differsFromSong (const Estimate&, double songBpm, double tolerance = 0.5) noexcept;
}
