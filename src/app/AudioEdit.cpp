#include "AudioEdit.h"

#include <ms/core/Paths.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace ms::app
{
    namespace
    {
        constexpr double minRangeSeconds = 1.0e-4;

        bool isRangeEdit (AudioEdit op) noexcept { return op != AudioEdit::paste; }

        juce::File fileOf (const model::Clip& clip)
        {
            return juce::File (juce::String::fromUTF8 (clip.audioFile.c_str()));
        }

        /** Base name for an edited copy: "Vocal edit", not "Vocal edit edit (3)". */
        juce::String editBaseName (const juce::File& source)
        {
            auto name = source.getFileNameWithoutExtension();
            const auto at = name.lastIndexOf (" edit");
            if (at > 0)
                name = name.substring (0, at);
            return name + " edit";
        }

        ClipWindow windowOf (const model::Clip& clip, double bpm) noexcept
        {
            return { std::max (0.0, clip.audioOffsetSeconds), clip.lengthBeats * 60.0 / std::max (1.0, bpm) };
        }

        /** The same audio with `channels` channels (mono is copied to both sides; stereo is averaged to mono). */
        juce::AudioBuffer<float> withChannels (const juce::AudioBuffer<float>& in, int channels)
        {
            if (in.getNumChannels() == channels)
                return in;
            juce::AudioBuffer<float> out (channels, in.getNumSamples());
            out.clear();
            if (channels > in.getNumChannels())
            {
                for (int ch = 0; ch < channels; ++ch)
                    out.copyFrom (ch, 0, in, std::min (ch, in.getNumChannels() - 1), 0, in.getNumSamples());
            }
            else
            {
                const auto share = 1.0f / static_cast<float> (in.getNumChannels());
                for (int ch = 0; ch < in.getNumChannels(); ++ch)
                    out.addFrom (0, 0, in, ch, 0, in.getNumSamples(), share);
            }
            return out;
        }
    }

    const char* editName (AudioEdit op) noexcept
    {
        switch (op)
        {
            case AudioEdit::remove:    return "Delete";
            case AudioEdit::silence:   return "Silence";
            case AudioEdit::crop:      return "Crop";
            case AudioEdit::fadeIn:    return "Fade in";
            case AudioEdit::fadeOut:   return "Fade out";
            case AudioEdit::normalize: return "Normalize";
            case AudioEdit::reverse:   return "Reverse";
            case AudioEdit::gain:      return "Gain";
            case AudioEdit::invert:    return "Invert polarity";
            case AudioEdit::paste:     return "Paste";
        }
        return "Edit";
    }

    float fadeGain (FadeCurve curve, float t) noexcept
    {
        t = juce::jlimit (0.0f, 1.0f, t);
        switch (curve)
        {
            case FadeCurve::linear: return t;
            case FadeCurve::smooth: return 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * t);
            case FadeCurve::fast:   return 1.0f - (1.0f - t) * (1.0f - t);
            case FadeCurve::slow:   return t * t;
        }
        return t;
    }

    float peakOf (const juce::AudioBuffer<float>& audio, int from, int to) noexcept
    {
        from = juce::jlimit (0, audio.getNumSamples(), from);
        to = juce::jlimit (from, audio.getNumSamples(), to);
        float peak = 0.0f;
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            if (to > from)
                peak = std::max (peak, audio.getMagnitude (ch, from, to - from));
        return peak;
    }

    juce::AudioBuffer<float> resampled (const juce::AudioBuffer<float>& in, double fromRate, double toRate)
    {
        if (fromRate <= 0.0 || toRate <= 0.0 || std::abs (fromRate - toRate) < 1.0e-6 || in.getNumSamples() == 0)
            return in;
        const auto ratio = fromRate / toRate;
        const auto outLength = std::max (1, static_cast<int> (std::llround (in.getNumSamples() / ratio)));
        juce::AudioBuffer<float> out (in.getNumChannels(), outLength);
        const auto last = in.getNumSamples() - 1;
        for (int ch = 0; ch < in.getNumChannels(); ++ch)
        {
            const auto* src = in.getReadPointer (ch);
            auto* dst = out.getWritePointer (ch);
            for (int i = 0; i < outLength; ++i)
            {
                const auto pos = i * ratio;
                const auto i0 = std::min (last, static_cast<int> (pos));
                const auto i1 = std::min (last, i0 + 1);
                const auto frac = static_cast<float> (pos - i0);
                dst[i] = src[i0] + (src[i1] - src[i0]) * frac;
            }
        }
        return out;
    }

    juce::AudioBuffer<float> extractRange (const juce::AudioBuffer<float>& in, int from, int to)
    {
        from = juce::jlimit (0, in.getNumSamples(), from);
        to = juce::jlimit (from, in.getNumSamples(), to);
        juce::AudioBuffer<float> out (std::max (1, in.getNumChannels()), to - from);
        out.clear();
        for (int ch = 0; ch < in.getNumChannels(); ++ch)
            if (to > from)
                out.copyFrom (ch, 0, in, ch, from, to - from);
        return out;
    }

    juce::AudioBuffer<float> applyAudioEdit (const juce::AudioBuffer<float>& source, double sampleRate,
                                             const AudioEditRequest& r)
    {
        const auto length = source.getNumSamples();
        const auto toSample = [&] (double seconds)
        {
            return juce::jlimit (0, length, static_cast<int> (std::llround (seconds * sampleRate)));
        };
        const auto from = toSample (std::min (r.fromSeconds, r.toSeconds));
        const auto to = toSample (std::max (r.fromSeconds, r.toSeconds));
        const auto count = to - from;

        if (r.op == AudioEdit::paste)
        {
            if (r.insertion == nullptr || r.insertion->audio.getNumSamples() == 0)
                return source;
            const auto insert = resampled (r.insertion->audio, r.insertion->sampleRate, sampleRate);
            const auto channels = std::max (source.getNumChannels(), insert.getNumChannels());
            const auto a = withChannels (source, channels);
            const auto b = withChannels (insert, channels);
            juce::AudioBuffer<float> out (channels, length + b.getNumSamples());
            for (int ch = 0; ch < channels; ++ch)
            {
                if (from > 0)
                    out.copyFrom (ch, 0, a, ch, 0, from);
                out.copyFrom (ch, from, b, ch, 0, b.getNumSamples());
                if (length > from)
                    out.copyFrom (ch, from + b.getNumSamples(), a, ch, from, length - from);
            }
            return out;
        }

        if (count <= 0)
            return source;

        switch (r.op)
        {
            case AudioEdit::remove:
            {
                juce::AudioBuffer<float> out (source.getNumChannels(), std::max (0, length - count));
                for (int ch = 0; ch < source.getNumChannels(); ++ch)
                {
                    if (from > 0)
                        out.copyFrom (ch, 0, source, ch, 0, from);
                    if (length > to)
                        out.copyFrom (ch, from, source, ch, to, length - to);
                }
                return out;
            }
            case AudioEdit::crop:
                return extractRange (source, from, to);
            default:
                break;
        }

        auto out = source;
        switch (r.op)
        {
            case AudioEdit::silence:
                out.clear (from, count);
                break;
            case AudioEdit::fadeIn:
            case AudioEdit::fadeOut:
                for (int ch = 0; ch < out.getNumChannels(); ++ch)
                {
                    auto* d = out.getWritePointer (ch, from);
                    for (int i = 0; i < count; ++i)
                    {
                        const auto t = count > 1 ? static_cast<float> (i) / static_cast<float> (count - 1) : 1.0f;
                        d[i] *= fadeGain (r.curve, r.op == AudioEdit::fadeIn ? t : 1.0f - t);
                    }
                }
                break;
            case AudioEdit::normalize:
            {
                const auto peak = peakOf (source, from, to);
                if (peak > 0.0f)
                    out.applyGain (from, count, juce::Decibels::decibelsToGain (r.normalizeDb) / peak);
                break;
            }
            case AudioEdit::gain:
                out.applyGain (from, count, juce::Decibels::decibelsToGain (r.gainDb, -200.0f));
                break;
            case AudioEdit::invert:
                out.applyGain (from, count, -1.0f);
                break;
            case AudioEdit::reverse:
                for (int ch = 0; ch < out.getNumChannels(); ++ch)
                    std::reverse (out.getWritePointer (ch, from), out.getWritePointer (ch, from) + count);
                break;
            case AudioEdit::remove:
            case AudioEdit::crop:
            case AudioEdit::paste:
                break;
        }
        return out;
    }

    ClipWindow clipWindowAfter (ClipWindow w, const AudioEditRequest& r, double insertedSeconds) noexcept
    {
        const auto from = std::min (r.fromSeconds, r.toSeconds);
        const auto to = std::max (r.fromSeconds, r.toSeconds);
        switch (r.op)
        {
            case AudioEdit::remove:
                w.lengthSeconds = std::max (0.0, w.lengthSeconds - (to - from));
                break;
            case AudioEdit::crop:
                w.offsetSeconds = from;
                w.lengthSeconds = to - from;
                break;
            case AudioEdit::paste:
                w.lengthSeconds += std::max (0.0, insertedSeconds);
                break;
            default:
                break;
        }
        return w;
    }

    core::Result readAudioFile (const juce::File& file, juce::AudioBuffer<float>& audio, double& sampleRate)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr)
            return core::Result::failure ("Cannot read " + file.getFileName().toStdString());
        if (reader->lengthInSamples > std::numeric_limits<int>::max() / 2)
            return core::Result::failure (file.getFileName().toStdString() + " is too long to edit here.");
        const auto channels = static_cast<int> (std::clamp (reader->numChannels, 1u, 2u));
        audio.setSize (channels, static_cast<int> (reader->lengthInSamples));
        reader->read (&audio, 0, static_cast<int> (reader->lengthInSamples), 0, true, channels > 1);
        sampleRate = reader->sampleRate;
        return core::Result::success();
    }

    core::Result writeFloatWav (const juce::File& target, const juce::AudioBuffer<float>& audio, double sampleRate)
    {
        if (! target.getParentDirectory().createDirectory())
            return core::Result::failure ("Cannot create " + target.getParentDirectory().getFullPathName().toStdString());

        juce::TemporaryFile temp (target);
        {
            std::unique_ptr<juce::OutputStream> stream (temp.getFile().createOutputStream());
            if (stream == nullptr)
                return core::Result::failure ("Cannot write " + target.getFullPathName().toStdString());
            juce::WavAudioFormat wav;
            const auto options = juce::AudioFormatWriterOptions{}.withSampleRate (sampleRate)
                                                                 .withNumChannels (audio.getNumChannels())
                                                                 .withBitsPerSample (32)
                                                                 .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
            auto writer = wav.createWriterFor (stream, options);
            if (writer == nullptr)
                return core::Result::failure ("Could not create a WAV writer.");
            if (! writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()))
                return core::Result::failure ("Writing failed (is the disk full?).");
        }
        if (! temp.overwriteTargetFileWithTemporary())
            return core::Result::failure ("Cannot write " + target.getFullPathName().toStdString());
        return core::Result::success();
    }

    core::Result copyAudioRange (const model::Clip& clip, double bpm, double fromSeconds, double toSeconds,
                                 AudioClipboard& into)
    {
        if (clip.kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio clip.");
        const auto w = windowOf (clip, bpm);
        const auto from = std::max (w.offsetSeconds, std::min (fromSeconds, toSeconds));
        const auto to = std::min (w.offsetSeconds + w.lengthSeconds, std::max (fromSeconds, toSeconds));
        if (to - from < minRangeSeconds)
            return core::Result::failure ("Select part of the clip first.");

        juce::AudioBuffer<float> audio;
        double rate = 0.0;
        if (auto r = readAudioFile (fileOf (clip), audio, rate); ! r.ok())
            return r;
        into.audio = extractRange (audio, static_cast<int> (std::llround (from * rate)), static_cast<int> (std::llround (to * rate)));
        into.sampleRate = rate;
        if (into.audio.getNumSamples() == 0)
            return core::Result::failure ("The selection is past the end of the recording.");
        return core::Result::success();
    }

    core::Result editAudioClip (model::Clip& clip, double bpm, AudioEditRequest r, const juce::File& folder, juce::File* written)
    {
        if (clip.kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio clip.");

        // Keep the range inside what the clip plays.
        const auto window = windowOf (clip, bpm);
        const auto windowEnd = window.offsetSeconds + window.lengthSeconds;
        if (r.op == AudioEdit::paste)
        {
            r.fromSeconds = r.toSeconds = juce::jlimit (window.offsetSeconds, windowEnd, r.fromSeconds);
            if (r.insertion == nullptr || r.insertion->audio.getNumSamples() == 0)
                return core::Result::failure ("Copy some audio first.");
        }
        else
        {
            const auto from = std::max (window.offsetSeconds, std::min (r.fromSeconds, r.toSeconds));
            const auto to = std::min (windowEnd, std::max (r.fromSeconds, r.toSeconds));
            if (to - from < minRangeSeconds)
                return core::Result::failure ("Select part of the clip first.");
            r.fromSeconds = from;
            r.toSeconds = to;
        }

        const auto source = fileOf (clip);
        juce::AudioBuffer<float> audio;
        double rate = 0.0;
        if (auto result = readAudioFile (source, audio, rate); ! result.ok())
            return result;

        if (isRangeEdit (r.op) && r.fromSeconds * rate >= audio.getNumSamples())
            return core::Result::failure ("The selection is past the end of the recording.");
        if (r.op == AudioEdit::normalize
            && peakOf (audio, static_cast<int> (std::llround (r.fromSeconds * rate)), static_cast<int> (std::llround (r.toSeconds * rate))) <= 0.0f)
            return core::Result::failure ("The selection is silent, so there is nothing to normalize.");

        const auto edited = applyAudioEdit (audio, rate, r);
        const auto target = folder.getNonexistentChildFile (editBaseName (source), ".wav", true);
        if (auto result = writeFloatWav (target, edited, rate); ! result.ok())
            return result;

        double inserted = 0.0;
        if (r.op == AudioEdit::paste)
            inserted = (edited.getNumSamples() - audio.getNumSamples()) / rate;
        const auto after = clipWindowAfter (window, r, inserted);

        clip.audioFile = target.getFullPathName().toStdString();
        clip.audioOffsetSeconds = after.offsetSeconds;
        clip.lengthBeats = std::max (1.0e-3, after.lengthSeconds * std::max (1.0, bpm) / 60.0);
        clip.clampFades();
        if (written != nullptr)
            *written = target;
        return core::Result::success();
    }
}
