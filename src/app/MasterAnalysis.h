#pragma once

#include <ms/model/Mastering.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <functional>

namespace ms::app::mastering
{
    /** Offline measurements for the Master tab (ADR-0078). Everything renders through a private
        player, so playback is untouched; call from a background thread. */

    /** Measures stereo audio: loudness, peaks, loudness range, short-term loudness each second,
        low-end mono share, mono loss, the level of the last 50 ms and the seven band levels.
        The pre-master peak is left unmeasured. */
    [[nodiscard]] model::mastering::Measure measureAudio (const juce::AudioBuffer<float>&, double sampleRate);

    /** Renders the song through the master chain with a 2 s tail (as export does), and again
        without the master's effects for the headroom check. Returns an error, or an empty string.
        `progress` gets 0..1; `cancel` stops it. */
    [[nodiscard]] juce::String measureSong (const model::Project&, model::mastering::Measure& out,
                                            const std::atomic<bool>* cancel = nullptr,
                                            const std::function<void (float)>& progress = {});

    /** What a loudness match did (ADR-0212). */
    struct Match
    {
        float gainDb = 0.0f;       ///< the master gain that lands closest to the target
        float startGainDb = 0.0f, startLufs = -70.0f;
        int passes = 0;
        /** Loudness the limiter swallowed: how much more gain it took than loudness it gave. */
        float lostToLimiting = 0.0f;
    };

    /** Finds the master gain that brings the whole song to `targetLufs`: renders, corrects and
        renders again until it is within 0.1 LU (at most six passes), because a limiter gives back
        less loudness than the gain put in. `song` is a working copy and ends up matched; `out` is
        its full measure. Returns an error, or an empty string. */
    [[nodiscard]] juce::String matchSong (model::Project& song, float targetLufs, float ceilingDbtp,
                                          Match& match, model::mastering::Measure& out,
                                          const std::atomic<bool>* cancel = nullptr,
                                          const std::function<void (float)>& progress = {});

    /** Reads an audio file (up to 10 minutes) as stereo and measures it. `audio` gets the
        samples, for level-matched playback. Returns an error, or an empty string. */
    [[nodiscard]] juce::String measureFile (const juce::File&, model::mastering::Measure& out,
                                            juce::AudioBuffer<float>& audio, double& sampleRate);
}
