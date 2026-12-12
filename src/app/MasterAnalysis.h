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

    /** Reads an audio file (up to 10 minutes) as stereo and measures it. `audio` gets the
        samples, for level-matched playback. Returns an error, or an empty string. */
    [[nodiscard]] juce::String measureFile (const juce::File&, model::mastering::Measure& out,
                                            juce::AudioBuffer<float>& audio, double& sampleRate);
}
