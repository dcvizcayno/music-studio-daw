#pragma once

#include <ms/core/Result.h>
#include <ms/dsp/DeReverb.h>
#include <ms/dsp/MouthRepair.h>
#include <ms/dsp/SpectralRepair.h>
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
        paste,          ///< insert audio at a point
        insertSilence,  ///< insert `insertSeconds` of silence at a point
        swapChannels,   ///< exchange left and right in the range (stereo only)
        mixToMono,      ///< both sides become their average in the range
        removeDc,       ///< subtract each channel's average (DC offset) over the range
        crossfadeAt     ///< smooth an abrupt join at a point over `crossfadeSeconds`
    };

    /** True for edits that keep the file's length (they can change every clip that plays the file). */
    [[nodiscard]] bool keepsLength (AudioEdit) noexcept;
    /** True for edits made at a point (fromSeconds) rather than over a range. */
    [[nodiscard]] bool isPointEdit (AudioEdit) noexcept;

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
        double insertSeconds = 0.5;    ///< insertSilence
        double crossfadeSeconds = 0.01;   ///< crossfadeAt: total length, centred on the point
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

    /** Phase-locked polyphonic time stretch with transient preservation and stereo phase
        coherence (P2-4, ADR-0178). `factor` is the new length over the old (1.25 = 25 percent
        longer, slower). Supports cooperative cancellation (`cancel != nullptr`). */
    [[nodiscard]] juce::AudioBuffer<float> timeStretched (const juce::AudioBuffer<float>&, double sampleRate, double factor,
                                                          const std::atomic<bool>* cancel = nullptr);

    /** Writes the clip's gain or its fades into a new file and resets them on the clip, so
        nothing is applied twice. The file keeps its length and timing. */
    enum class BakeWhat { gain, fades };
    [[nodiscard]] core::Result bakeClip (model::Clip&, double bpm, BakeWhat, const juce::File& folder,
                                         juce::File* written = nullptr);

    /** Loudest sample (absolute) of the part of its file the clip plays, before clip gain. */
    [[nodiscard]] core::Result clipPeak (const model::Clip&, double bpm, float& peak);

    /** Returns the cached target WAV path that fitClipTempo() uses for `clip` at `bpm`
        (returns the source file directly when `sourceBpm` already matches `bpm`). */
    [[nodiscard]] juce::File tempoStretchTargetFile (const model::Clip&, double bpm, const juce::File& folder);

    /** Tempo matching: when `clip.sourceBpm` is set, makes the clip play `tempoSourceFile`
        stretched from sourceBpm to `bpm` (a cached file in `folder`), keeping its place in the
        music. Does nothing when it already fits. */
    [[nodiscard]] core::Result fitClipTempo (model::Clip&, double bpm, const juce::File& folder,
                                             const std::atomic<bool>* cancel = nullptr);

    /** "Delete", "Fade in" and so on, for undo and status messages. */
    [[nodiscard]] const char* editName (AudioEdit) noexcept;
    /** The step an edit adds to the clip's processing list (ADR-0087): "Normalize -1 dB",
        "Gain +6 dB", "Reverse"; " (part)" when it covered only part of a `clipSeconds` clip. */
    [[nodiscard]] std::string processingLabel (const AudioEditRequest&, double clipFromSeconds, double clipSeconds);

    /** F02 · Spectral Repair (ADR-0153): applies attenuate, isolate, removed-sound monitor, or
        interpolation repair to an in-memory buffer while keeping stereo channels sample-aligned. */
    [[nodiscard]] core::Result applySpectralRepair (const juce::AudioBuffer<float>& source, double sampleRate,
                                                    const dsp::spectralRepair::Request& request,
                                                    juce::AudioBuffer<float>& output,
                                                    dsp::spectralRepair::Report* reportOut = nullptr,
                                                    const std::atomic<bool>* cancel = nullptr);

    /** Writes a non-destructive copy-on-write 32-bit float WAV for a spectral repair edit and points
        `clip` at it (preserving original recording, length, offset, and fades). */
    [[nodiscard]] core::Result editAudioClipSpectral (model::Clip& clip, const dsp::spectralRepair::Request& request,
                                                      const juce::File& folder,
                                                      dsp::spectralRepair::Report* reportOut = nullptr,
                                                      juce::File* written = nullptr);

    /** Human-readable processing chip label for a spectral repair operation (e.g. "Spectral attenuate -24 dB"). */
    [[nodiscard]] std::string spectralOperationLabel (const dsp::spectralRepair::Request& request);

    /** F04 · Room Tail Reduction — Mr DeReverb (ADR-0155): applies reversible room-tail
        reduction (or exact removed-sound audition) to an in-memory buffer with stereo alignment. */
    [[nodiscard]] core::Result applyDeReverb (const juce::AudioBuffer<float>& source, double sampleRate,
                                              const dsp::deReverb::Request& request,
                                              juce::AudioBuffer<float>& output,
                                              dsp::deReverb::Report* reportOut = nullptr,
                                              const std::atomic<bool>* cancel = nullptr);

    /** Writes a copy-on-write 32-bit float WAV for a Mr DeReverb treatment and points `clip` at it
        (preserving the original recording, clip offset, length, and fades). */
    [[nodiscard]] core::Result editAudioClipDeReverb (model::Clip& clip, const dsp::deReverb::Request& request,
                                                      const juce::File& folder,
                                                      dsp::deReverb::Report* reportOut = nullptr,
                                                      juce::File* written = nullptr);

    /** Human-readable processing chip label for Mr DeReverb (e.g. "Mr DeReverb 50%"). */
    [[nodiscard]] std::string deReverbOperationLabel (const dsp::deReverb::Request& request);

    /** F05 · Mouth Click and Plosive Repair (ADR-0156): repairs accepted click/plosive events
        on an in-memory buffer, leaving rejected events and untouched samples bit-identical. */
    [[nodiscard]] core::Result applyMouthRepair (const juce::AudioBuffer<float>& source, double sampleRate,
                                                 const dsp::mouthRepair::ApplyRequest& request,
                                                 juce::AudioBuffer<float>& output,
                                                 dsp::mouthRepair::ApplyReport* reportOut = nullptr,
                                                 const std::atomic<bool>* cancel = nullptr);

    /** Writes a copy-on-write 32-bit float WAV for a reviewed group of click/plosive repairs
        in one atomic operation (enabling single-step Undo across the entire accepted group). */
    [[nodiscard]] core::Result editAudioClipMouthRepair (model::Clip& clip, const dsp::mouthRepair::ApplyRequest& request,
                                                         const juce::File& folder,
                                                         dsp::mouthRepair::ApplyReport* reportOut = nullptr,
                                                         juce::File* written = nullptr);

    /** Human-readable processing chip label (e.g. "Mouth repair (2 clicks, 1 plosive)"). */
    [[nodiscard]] std::string mouthRepairOperationLabel (const dsp::mouthRepair::ApplyReport& report);
}
