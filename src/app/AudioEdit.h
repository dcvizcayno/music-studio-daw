#pragma once

#include <ms/core/Result.h>
#include <ms/model/Project.h>

#include <juce_audio_formats/juce_audio_formats.h>

namespace ms::app
{
    /** Edits the audio clip editor makes. Every edit writes a new file: the source file
        is never changed, so undo (which restores the clip's old file) always works and
        other clips that play the same file keep their sound. */
    enum class AudioEdit
    {
        remove,     ///< delete the range; later audio moves up
        silence,    ///< replace the range with silence (length unchanged)
        crop,       ///< keep only the range
        fadeIn,     ///< fade the range up from silence
        fadeOut,    ///< fade the range down to silence
        normalize,  ///< raise or lower the range so its peak hits a level
        reverse,    ///< play the range backwards
        gain,       ///< change the range's level by some dB
        invert,     ///< flip the polarity of the range
        paste       ///< insert audio at a point
    };

    enum class FadeCurve { linear, smooth, fast, slow };

    /** Audio copied from the editor (its own sample rate, 1 or 2 channels). */
    struct AudioClipboard
    {
        juce::AudioBuffer<float> audio;
        double sampleRate = 0.0;
    };

    struct AudioEditRequest
    {
        AudioEdit op = AudioEdit::normalize;
        /** Range in seconds of the source file. For paste, fromSeconds is the insert point. */
        double fromSeconds = 0.0, toSeconds = 0.0;
        float gainDb = 0.0f;           ///< gain
        float normalizeDb = -1.0f;     ///< normalize: peak level to reach, dBFS
        FadeCurve curve = FadeCurve::smooth;
        const AudioClipboard* insertion = nullptr;   ///< paste
    };

    /** Gain of a fade at position t (0 to 1) going up from silence. Fade outs use 1 - t. */
    [[nodiscard]] float fadeGain (FadeCurve, float t) noexcept;

    /** Peak (absolute) over [from, to) samples of every channel. */
    [[nodiscard]] float peakOf (const juce::AudioBuffer<float>&, int from, int to) noexcept;

    /** Linear-interpolated sample rate change (used when pasting between files). */
    [[nodiscard]] juce::AudioBuffer<float> resampled (const juce::AudioBuffer<float>&, double fromRate, double toRate);

    /** Samples [from, to) of a buffer. */
    [[nodiscard]] juce::AudioBuffer<float> extractRange (const juce::AudioBuffer<float>&, int from, int to);

    /** The edit applied to audio in memory. The range is clamped to the audio. A paste's
        audio is resampled to `sampleRate`, and the result has the larger channel count. */
    [[nodiscard]] juce::AudioBuffer<float> applyAudioEdit (const juce::AudioBuffer<float>& source, double sampleRate,
                                                           const AudioEditRequest&);

    /** The part of its file a clip plays, in seconds. */
    struct ClipWindow
    {
        double offsetSeconds = 0.0, lengthSeconds = 0.0;
    };

    /** Where the clip's window sits in the edited file. The range is expected inside the
        window (editAudioClip clamps it). `insertedSeconds` is the length of a paste. */
    [[nodiscard]] ClipWindow clipWindowAfter (ClipWindow before, const AudioEditRequest&, double insertedSeconds) noexcept;

    [[nodiscard]] core::Result readAudioFile (const juce::File&, juce::AudioBuffer<float>& audio, double& sampleRate);
    /** 32-bit float WAV, written to a temporary file and moved into place. */
    [[nodiscard]] core::Result writeFloatWav (const juce::File&, const juce::AudioBuffer<float>&, double sampleRate);

    /** Applies an edit to an audio clip: reads its file, writes the result as a new WAV in
        `folder` and points the clip at it (file, offset and length; fades are kept inside
        the new length). The range is clamped to the part of the file the clip plays.
        `written` receives the new file. */
    [[nodiscard]] core::Result editAudioClip (model::Clip&, double bpm, AudioEditRequest, const juce::File& folder,
                                              juce::File* written = nullptr);

    /** Copies [from, to) seconds of the clip's file (clamped to what the clip plays). */
    [[nodiscard]] core::Result copyAudioRange (const model::Clip&, double bpm, double fromSeconds, double toSeconds,
                                               AudioClipboard& into);

    /** "Delete", "Fade in" and so on, for undo and status messages. */
    [[nodiscard]] const char* editName (AudioEdit) noexcept;
}
