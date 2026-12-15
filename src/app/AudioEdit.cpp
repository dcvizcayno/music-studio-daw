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

        bool isRangeEdit (AudioEdit op) noexcept { return ! isPointEdit (op); }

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

    bool keepsLength (AudioEdit op) noexcept
    {
        switch (op)
        {
            case AudioEdit::remove:
            case AudioEdit::crop:
            case AudioEdit::paste:
            case AudioEdit::insertSilence:
                return false;
            default:
                return true;
        }
    }

    bool isPointEdit (AudioEdit op) noexcept
    {
        return op == AudioEdit::paste || op == AudioEdit::insertSilence || op == AudioEdit::crossfadeAt;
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
            case AudioEdit::insertSilence: return "Insert silence";
            case AudioEdit::swapChannels:  return "Swap channels";
            case AudioEdit::mixToMono:     return "Mix to mono";
            case AudioEdit::removeDc:      return "Remove DC offset";
            case AudioEdit::crossfadeAt:   return "Crossfade";
        }
        return "Edit";
    }

    std::string processingLabel (const AudioEditRequest& r, double clipFromSeconds, double clipSeconds)
    {
        auto dbText = [] (float db)
        {
            const auto rounded = std::round (db * 10.0f) / 10.0f;
            auto text = juce::String (rounded, std::abs (rounded - std::round (rounded)) < 0.05f ? 0 : 1);
            return (rounded > 0.0f ? "+" : "") + text + " dB";
        };
        juce::String label = editName (r.op);
        if (r.op == AudioEdit::normalize)
            label << " " << dbText (r.normalizeDb);
        else if (r.op == AudioEdit::gain)
            label << " " << dbText (r.gainDb);
        const auto from = std::min (r.fromSeconds, r.toSeconds), to = std::max (r.fromSeconds, r.toSeconds);
        const bool whole = isPointEdit (r.op) || (from <= clipFromSeconds + 1.0e-3 && to >= clipFromSeconds + clipSeconds - 1.0e-3);
        if (! whole)
            label << " (part)";
        return label.toStdString();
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

        const auto insertAt = [&] (const juce::AudioBuffer<float>& insert)
        {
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
        };

        if (r.op == AudioEdit::paste)
        {
            if (r.insertion == nullptr || r.insertion->audio.getNumSamples() == 0)
                return source;
            return insertAt (resampled (r.insertion->audio, r.insertion->sampleRate, sampleRate));
        }
        if (r.op == AudioEdit::insertSilence)
        {
            const auto frames = static_cast<int> (std::llround (juce::jlimit (0.0, 600.0, r.insertSeconds) * sampleRate));
            if (frames <= 0)
                return source;
            juce::AudioBuffer<float> silence (std::max (1, source.getNumChannels()), frames);
            silence.clear();
            return insertAt (silence);
        }
        if (r.op == AudioEdit::crossfadeAt)
        {
            // Blend the audio before the point (continued past it as its mirror image) into the
            // audio after it (continued backwards the same way): both meet without a step.
            const auto p = from;
            const auto half = std::min ({ static_cast<int> (std::llround (juce::jlimit (0.0005, 1.0, r.crossfadeSeconds) * sampleRate * 0.5)),
                                          p, length - p });
            if (half < 1)
                return source;
            auto out = source;
            for (int ch = 0; ch < source.getNumChannels(); ++ch)
            {
                const auto* x = source.getReadPointer (ch);
                auto* d = out.getWritePointer (ch);
                for (int i = p - half; i < p + half; ++i)
                {
                    const auto mirror = x[2 * p - 1 - i];
                    const auto before = i < p ? x[i] : mirror;
                    const auto after = i < p ? mirror : x[i];
                    const auto g = fadeGain (FadeCurve::smooth, (static_cast<float> (i - (p - half)) + 0.5f) / static_cast<float> (2 * half));
                    d[i] = before * (1.0f - g) + after * g;
                }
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
            case AudioEdit::swapChannels:
                if (out.getNumChannels() == 2)
                {
                    out.copyFrom (0, from, source, 1, from, count);
                    out.copyFrom (1, from, source, 0, from, count);
                }
                break;
            case AudioEdit::mixToMono:
                if (out.getNumChannels() == 2)
                {
                    auto* l = out.getWritePointer (0, from);
                    auto* rr = out.getWritePointer (1, from);
                    for (int i = 0; i < count; ++i)
                        l[i] = rr[i] = 0.5f * (l[i] + rr[i]);
                }
                break;
            case AudioEdit::removeDc:
                for (int ch = 0; ch < out.getNumChannels(); ++ch)
                {
                    auto* d = out.getWritePointer (ch, from);
                    double sum = 0.0;
                    for (int i = 0; i < count; ++i)
                        sum += d[i];
                    const auto mean = static_cast<float> (sum / count);
                    for (int i = 0; i < count; ++i)
                        d[i] -= mean;
                }
                break;
            case AudioEdit::remove:
            case AudioEdit::crop:
            case AudioEdit::paste:
            case AudioEdit::insertSilence:
            case AudioEdit::crossfadeAt:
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
            case AudioEdit::insertSilence:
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
        if (isPointEdit (r.op))
        {
            r.fromSeconds = r.toSeconds = juce::jlimit (window.offsetSeconds, windowEnd, r.fromSeconds);
            if (r.op == AudioEdit::paste && (r.insertion == nullptr || r.insertion->audio.getNumSamples() == 0))
                return core::Result::failure ("Copy some audio first.");
            if (r.op == AudioEdit::insertSilence && r.insertSeconds <= 0.0)
                return core::Result::failure ("Choose how much silence to insert.");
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

        if ((r.op == AudioEdit::swapChannels || r.op == AudioEdit::mixToMono) && audio.getNumChannels() < 2)
            return core::Result::failure ("This recording is mono, so it has no channels to swap or mix.");
        if (r.op == AudioEdit::crossfadeAt && (r.fromSeconds * rate < 1.0 || r.fromSeconds * rate >= audio.getNumSamples() - 1))
            return core::Result::failure ("Put the cursor on the join to smooth, inside the recording.");

        const auto edited = applyAudioEdit (audio, rate, r);
        const auto target = folder.getNonexistentChildFile (editBaseName (source), ".wav", true);
        if (auto result = writeFloatWav (target, edited, rate); ! result.ok())
            return result;

        double inserted = 0.0;
        if (r.op == AudioEdit::paste || r.op == AudioEdit::insertSilence)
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

    juce::AudioBuffer<float> timeStretched (const juce::AudioBuffer<float>& in, double sampleRate, double factor)
    {
        const auto inLength = in.getNumSamples();
        const auto channels = in.getNumChannels();
        if (factor <= 0.0 || std::abs (factor - 1.0) < 1.0e-4 || inLength < 64 || channels == 0)
            return in;
        factor = juce::jlimit (0.25, 4.0, factor);
        const auto outLength = std::max (1, static_cast<int> (std::llround (inLength * factor)));

        // About 40 ms windows, half-overlapped on the output; each input window may move by up
        // to a quarter window to line up with the one before it.
        const auto frame = juce::jlimit (256, 8192, juce::nextPowerOfTwo (static_cast<int> (std::max (8000.0, sampleRate) * 0.04)));
        const auto hopOut = frame / 2;
        const auto hopIn = hopOut / factor;
        const auto tolerance = frame / 4;

        std::vector<float> mono (static_cast<size_t> (inLength), 0.0f);
        for (int ch = 0; ch < channels; ++ch)
        {
            const auto* x = in.getReadPointer (ch);
            for (int i = 0; i < inLength; ++i)
                mono[static_cast<size_t> (i)] += x[i] / static_cast<float> (channels);
        }
        std::vector<float> window (static_cast<size_t> (frame));
        for (int i = 0; i < frame; ++i)
            window[static_cast<size_t> (i)] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * static_cast<float> (i) / static_cast<float> (frame));

        const auto similarity = [&] (int a, int b, int stride)
        {
            double sum = 0.0;
            for (int i = 0; i < hopOut; i += stride)
                sum += static_cast<double> (mono[static_cast<size_t> (a + i)]) * mono[static_cast<size_t> (b + i)];
            return sum;
        };

        juce::AudioBuffer<float> out (channels, outLength + frame);
        out.clear();
        std::vector<float> weight (static_cast<size_t> (outLength + frame), 0.0f);
        int previous = 0;
        for (int k = 0; static_cast<juce::int64> (k) * hopOut < outLength; ++k)
        {
            const auto outPos = k * hopOut;
            auto pos = juce::jlimit (0, inLength - 1, static_cast<int> (std::llround (k * hopIn)));
            const auto natural = previous + hopOut;   // where the last window would carry on
            if (k > 0 && natural + hopOut <= inLength)
            {
                const auto lo = std::max (0, pos - tolerance);
                const auto hi = std::min (inLength - hopOut, pos + tolerance);
                if (hi >= lo)
                {
                    // Coarse search, then refine around the best match.
                    auto best = juce::jlimit (lo, hi, pos);
                    auto bestScore = -std::numeric_limits<double>::infinity();
                    for (int c = lo; c <= hi; c += 4)
                        if (const auto score = similarity (natural, c, 8); score > bestScore)
                        {
                            bestScore = score;
                            best = c;
                        }
                    const auto centre = best;
                    bestScore = -std::numeric_limits<double>::infinity();
                    for (int c = std::max (lo, centre - 4); c <= std::min (hi, centre + 4); ++c)
                        if (const auto score = similarity (natural, c, 1); score > bestScore)
                        {
                            bestScore = score;
                            best = c;
                        }
                    pos = best;
                }
            }

            const auto span = std::min (frame, inLength - pos);
            for (int ch = 0; ch < channels; ++ch)
            {
                const auto* x = in.getReadPointer (ch, pos);
                auto* d = out.getWritePointer (ch, outPos);
                for (int i = 0; i < span; ++i)
                    d[i] += x[i] * window[static_cast<size_t> (i)];
            }
            for (int i = 0; i < span; ++i)
                weight[static_cast<size_t> (outPos + i)] += window[static_cast<size_t> (i)];
            previous = pos;
        }

        juce::AudioBuffer<float> result (channels, outLength);
        for (int ch = 0; ch < channels; ++ch)
        {
            const auto* d = out.getReadPointer (ch);
            auto* r = result.getWritePointer (ch);
            for (int i = 0; i < outLength; ++i)
            {
                const auto w = weight[static_cast<size_t> (i)];
                r[i] = w > 1.0e-4f ? d[i] / w : 0.0f;
            }
        }
        return result;
    }

    core::Result clipPeak (const model::Clip& clip, double bpm, float& peak)
    {
        peak = 0.0f;
        if (clip.kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio clip.");
        juce::AudioBuffer<float> audio;
        double rate = 0.0;
        if (auto r = readAudioFile (fileOf (clip), audio, rate); ! r.ok())
            return r;
        const auto w = windowOf (clip, bpm);
        const auto from = static_cast<int> (std::llround (w.offsetSeconds * rate));
        const auto to = static_cast<int> (std::llround ((w.offsetSeconds + w.lengthSeconds) * rate));
        peak = clip.loop && to > audio.getNumSamples() ? peakOf (audio, 0, audio.getNumSamples()) : peakOf (audio, from, to);
        return core::Result::success();
    }

    core::Result bakeClip (model::Clip& clip, double bpm, BakeWhat what, const juce::File& folder, juce::File* written)
    {
        if (clip.kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio clip.");
        if (what == BakeWhat::gain && std::abs (clip.gain - 1.0f) < 1.0e-6f)
            return core::Result::failure ("The clip gain is already 0 dB, so there is nothing to bake.");
        if (what == BakeWhat::fades && clip.fadeInBeats <= 0.0 && clip.fadeOutBeats <= 0.0)
            return core::Result::failure ("The clip has no fades to bake.");

        const auto source = fileOf (clip);
        juce::AudioBuffer<float> audio;
        double rate = 0.0;
        if (auto r = readAudioFile (source, audio, rate); ! r.ok())
            return r;

        const auto w = windowOf (clip, bpm);
        const auto from = static_cast<int> (std::llround (w.offsetSeconds * rate));
        const auto to = static_cast<int> (std::llround ((w.offsetSeconds + w.lengthSeconds) * rate));
        if (what == BakeWhat::gain)
        {
            audio.applyGain (clip.gain);   // the whole file, so a loop or a longer trim sounds the same
        }
        else
        {
            if (clip.loop && to > audio.getNumSamples())
                return core::Result::failure ("This clip loops its file. Turn Loop off (or bounce the track) before baking its fades.");
            const auto secondsPerBeat = 60.0 / std::max (1.0, bpm);
            const auto fadeIn = static_cast<int> (std::llround (clip.fadeInBeats * secondsPerBeat * rate));
            const auto fadeOut = static_cast<int> (std::llround (clip.fadeOutBeats * secondsPerBeat * rate));
            for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            {
                auto* d = audio.getWritePointer (ch);
                for (int i = 0; i < fadeIn; ++i)
                    if (const auto at = from + i; at >= 0 && at < audio.getNumSamples())
                        d[at] *= model::fadeCurve (clip.fadeInShape, static_cast<double> (i) / fadeIn);
                for (int i = 0; i < fadeOut; ++i)
                    if (const auto at = to - 1 - i; at >= 0 && at < audio.getNumSamples())
                        d[at] *= model::fadeCurve (clip.fadeOutShape, static_cast<double> (i) / fadeOut);
            }
        }

        const auto target = folder.getNonexistentChildFile (editBaseName (source), ".wav", true);
        if (auto r = writeFloatWav (target, audio, rate); ! r.ok())
            return r;
        clip.audioFile = target.getFullPathName().toStdString();
        if (what == BakeWhat::gain)
            clip.gain = 1.0f;
        else
            clip.fadeInBeats = clip.fadeOutBeats = 0.0;
        if (written != nullptr)
            *written = target;
        return core::Result::success();
    }

    core::Result fitClipTempo (model::Clip& clip, double bpm, const juce::File& folder)
    {
        if (clip.kind != model::ClipKind::audio || clip.sourceBpm <= 0.0 || clip.tempoSourceFile.empty() || bpm <= 0.0)
            return core::Result::success();
        if (clip.fittedBpm > 0.0 && std::abs (clip.fittedBpm - bpm) < 1.0e-3)
            return core::Result::success();

        const juce::File source (juce::String::fromUTF8 (clip.tempoSourceFile.c_str()));
        const auto factor = clip.sourceBpm / bpm;   // new length over the source's
        auto target = source;
        if (std::abs (factor - 1.0) > 1.0e-4)
        {
            const auto key = juce::String::toHexString (source.getFullPathName().hashCode64()).paddedLeft ('0', 16).substring (0, 8);
            // One folder per source and tempo pair; the file keeps the recording's name, which
            // is what the arrangement shows on the clip.
            target = folder.getChildFile ("Tempo")
                           .getChildFile (key + " " + juce::String (clip.sourceBpm, 2) + " to " + juce::String (bpm, 2))
                           .getChildFile (source.getFileNameWithoutExtension() + ".wav");
            if (! target.existsAsFile())
            {
                juce::AudioBuffer<float> audio;
                double rate = 0.0;
                if (auto r = readAudioFile (source, audio, rate); ! r.ok())
                    return r;
                if (auto r = writeFloatWav (target, timeStretched (audio, rate, factor), rate); ! r.ok())
                    return r;
            }
        }

        const auto sourceOffset = clip.fittedBpm > 0.0 ? clip.audioOffsetSeconds * clip.fittedBpm / clip.sourceBpm
                                                       : clip.audioOffsetSeconds;
        clip.audioOffsetSeconds = sourceOffset * factor;
        clip.audioFile = target.getFullPathName().toStdString();
        clip.fittedBpm = bpm;
        return core::Result::success();
    }

    // F02 · Spectral Repair (ADR-0153) ------------------------------------------------
    core::Result applySpectralRepair (const juce::AudioBuffer<float>& source, double sampleRate,
                                      const dsp::spectralRepair::Request& request,
                                      juce::AudioBuffer<float>& output,
                                      dsp::spectralRepair::Report* reportOut,
                                      const std::atomic<bool>* cancel)
    {
        const int ch = source.getNumChannels();
        const int n = source.getNumSamples();
        if (ch <= 0 || n <= 0)
            return core::Result::failure ("Audio buffer is empty.");

        output.setSize (ch, n, false, true, true);
        std::vector<const float*> inPtrs (static_cast<size_t> (ch));
        std::vector<float*> outPtrs (static_cast<size_t> (ch));
        for (int c = 0; c < ch; ++c)
        {
            inPtrs[static_cast<size_t> (c)] = source.getReadPointer (c);
            outPtrs[static_cast<size_t> (c)] = output.getWritePointer (c);
        }

        const auto rep = dsp::spectralRepair::process (inPtrs.data(), outPtrs.data(), ch, n, sampleRate, request, cancel);
        if (reportOut != nullptr)
            *reportOut = rep;
        if (! rep.ok)
            return core::Result::failure (rep.error.empty() ? "Spectral repair failed." : rep.error);
        return core::Result::success();
    }

    std::string spectralOperationLabel (const dsp::spectralRepair::Request& request)
    {
        switch (request.operation)
        {
            case dsp::spectralRepair::Operation::attenuate:
                return "Spectral attenuate -" + std::to_string (static_cast<int> (std::lround (request.attenuationDb))) + " dB";
            case dsp::spectralRepair::Operation::isolate:
                return "Spectral isolate";
            case dsp::spectralRepair::Operation::removedSound:
                return "Spectral removed sound";
            case dsp::spectralRepair::Operation::repairInterpolate:
                return "Spectral repair";
        }
        return "Spectral repair";
    }

    core::Result editAudioClipSpectral (model::Clip& clip, const dsp::spectralRepair::Request& request,
                                        const juce::File& folder,
                                        dsp::spectralRepair::Report* reportOut,
                                        juce::File* written)
    {
        if (clip.kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio clip.");
        const juce::File source (juce::String::fromUTF8 (clip.audioFile.c_str()));
        if (! source.existsAsFile())
            return core::Result::failure ("Source audio file is missing.");

        auto checkedReq = request;
        checkedReq.expectedSourceFile = clip.audioFile;

        juce::AudioBuffer<float> audio;
        double rate = 0.0;
        if (auto r = readAudioFile (source, audio, rate); ! r.ok())
            return r;

        juce::AudioBuffer<float> processed;
        if (auto r = applySpectralRepair (audio, rate, checkedReq, processed, reportOut); ! r.ok())
            return r;

        const auto target = folder.getNonexistentChildFile (editBaseName (source) + "_spectral", ".wav", true);
        if (auto r = writeFloatWav (target, processed, rate); ! r.ok())
            return r;

        clip.audioFile = target.getFullPathName().toStdString();
        if (written != nullptr)
            *written = target;
        return core::Result::success();
    }

    // F04 · Room Tail Reduction — Mr DeReverb (ADR-0155) ------------------------------
    core::Result applyDeReverb (const juce::AudioBuffer<float>& source, double sampleRate,
                                const dsp::deReverb::Request& request,
                                juce::AudioBuffer<float>& output,
                                dsp::deReverb::Report* reportOut,
                                const std::atomic<bool>* cancel)
    {
        const int ch = source.getNumChannels();
        const int n = source.getNumSamples();
        if (ch <= 0 || n <= 0)
            return core::Result::failure ("Audio buffer is empty.");

        output.setSize (ch, n, false, true, true);
        std::vector<const float*> inPtrs (static_cast<size_t> (ch));
        std::vector<float*> outPtrs (static_cast<size_t> (ch));
        for (int c = 0; c < ch; ++c)
        {
            inPtrs[static_cast<size_t> (c)] = source.getReadPointer (c);
            outPtrs[static_cast<size_t> (c)] = output.getWritePointer (c);
        }

        const auto rep = dsp::deReverb::process (inPtrs, outPtrs, n, sampleRate, request, cancel);
        if (reportOut != nullptr)
            *reportOut = rep;
        if (! rep.ok)
            return core::Result::failure (rep.error.empty() ? "Mr DeReverb failed." : rep.error);
        return core::Result::success();
    }

    std::string deReverbOperationLabel (const dsp::deReverb::Request& request)
    {
        if (request.removedOnly)
            return "Mr DeReverb removed tail";
        const int pct = static_cast<int> (std::lround (std::clamp (request.reduction, 0.0f, 1.0f) * 100.0f));
        return "Mr DeReverb " + std::to_string (pct) + "%";
    }

    core::Result editAudioClipDeReverb (model::Clip& clip, const dsp::deReverb::Request& request,
                                        const juce::File& folder,
                                        dsp::deReverb::Report* reportOut,
                                        juce::File* written)
    {
        if (clip.kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio clip.");
        const juce::File source (juce::String::fromUTF8 (clip.audioFile.c_str()));
        if (! source.existsAsFile())
            return core::Result::failure ("Source audio file is missing.");

        juce::AudioBuffer<float> audio;
        double rate = 0.0;
        if (auto r = readAudioFile (source, audio, rate); ! r.ok())
            return r;

        juce::AudioBuffer<float> processed;
        if (auto r = applyDeReverb (audio, rate, request, processed, reportOut); ! r.ok())
            return r;

        const auto target = folder.getNonexistentChildFile (editBaseName (source) + "_dereverb", ".wav", true);
        if (auto r = writeFloatWav (target, processed, rate); ! r.ok())
            return r;

        clip.audioFile = target.getFullPathName().toStdString();
        if (written != nullptr)
            *written = target;
        return core::Result::success();
    }

    // F05 · Mouth Click and Plosive Repair (ADR-0156) ---------------------------------
    core::Result applyMouthRepair (const juce::AudioBuffer<float>& source, double sampleRate,
                                   const dsp::mouthRepair::ApplyRequest& request,
                                   juce::AudioBuffer<float>& output,
                                   dsp::mouthRepair::ApplyReport* reportOut,
                                   const std::atomic<bool>* cancel)
    {
        const int ch = source.getNumChannels();
        const int n = source.getNumSamples();
        if (ch <= 0 || n <= 0)
            return core::Result::failure ("Audio buffer is empty.");

        output.setSize (ch, n, false, true, true);
        std::vector<const float*> inPtrs (static_cast<size_t> (ch));
        std::vector<float*> outPtrs (static_cast<size_t> (ch));
        for (int c = 0; c < ch; ++c)
        {
            inPtrs[static_cast<size_t> (c)] = source.getReadPointer (c);
            outPtrs[static_cast<size_t> (c)] = output.getWritePointer (c);
        }

        const auto rep = dsp::mouthRepair::apply (inPtrs, outPtrs, n, sampleRate, request, cancel);
        if (reportOut != nullptr)
            *reportOut = rep;
        if (! rep.ok)
            return core::Result::failure (rep.error.empty() ? "Mouth repair failed." : rep.error);
        return core::Result::success();
    }

    std::string mouthRepairOperationLabel (const dsp::mouthRepair::ApplyReport& report)
    {
        const int c = report.clicksRepaired;
        const int p = report.plosivesRepaired;
        if (c > 0 && p > 0)
            return "Mouth repair (" + std::to_string (c) + (c == 1 ? " click, " : " clicks, ")
                   + std::to_string (p) + (p == 1 ? " plosive)" : " plosives)");
        if (c > 0)
            return "Mouth click repair (" + std::to_string (c) + ")";
        if (p > 0)
            return "Plosive repair (" + std::to_string (p) + ")";
        return "Mouth repair";
    }

    core::Result editAudioClipMouthRepair (model::Clip& clip, const dsp::mouthRepair::ApplyRequest& request,
                                           const juce::File& folder,
                                           dsp::mouthRepair::ApplyReport* reportOut,
                                           juce::File* written)
    {
        if (clip.kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio clip.");
        const juce::File source (juce::String::fromUTF8 (clip.audioFile.c_str()));
        if (! source.existsAsFile())
            return core::Result::failure ("Source audio file is missing.");

        int acceptedCount = 0;
        for (const auto& ev : request.events)
            if (ev.accepted)
                ++acceptedCount;
        if (acceptedCount == 0)
            return core::Result::failure ("No accepted click or plosive events to repair.");

        juce::AudioBuffer<float> audio;
        double rate = 0.0;
        if (auto r = readAudioFile (source, audio, rate); ! r.ok())
            return r;

        juce::AudioBuffer<float> processed;
        if (auto r = applyMouthRepair (audio, rate, request, processed, reportOut); ! r.ok())
            return r;

        const auto target = folder.getNonexistentChildFile (editBaseName (source) + "_mouthrepair", ".wav", true);
        if (auto r = writeFloatWav (target, processed, rate); ! r.ok())
            return r;

        clip.audioFile = target.getFullPathName().toStdString();
        if (written != nullptr)
            *written = target;
        return core::Result::success();
    }
}
