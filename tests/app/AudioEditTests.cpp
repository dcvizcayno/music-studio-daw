#include "AudioEdit.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace ms;
using Catch::Matchers::WithinAbs;

namespace
{
    constexpr double rate = 1000.0;   // 1 sample per millisecond keeps the maths readable

    /** Mono ramp: sample i holds i / 1000. */
    juce::AudioBuffer<float> ramp (int samples, int channels = 1)
    {
        juce::AudioBuffer<float> b (channels, samples);
        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < samples; ++i)
                b.setSample (ch, i, static_cast<float> (i) / 1000.0f);
        return b;
    }

    app::AudioEditRequest range (app::AudioEdit op, double from, double to)
    {
        app::AudioEditRequest r;
        r.op = op;
        r.fromSeconds = from;
        r.toSeconds = to;
        return r;
    }

    struct TempFolder
    {
        juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("ms-audioedit-" + juce::Uuid().toString());
        TempFolder() { (void) dir.createDirectory(); }
        ~TempFolder() { (void) dir.deleteRecursively(); }
    };

    /** A clip that plays `file` from `offset` seconds for `seconds`, at 120 bpm. */
    model::Clip clipFor (const juce::File& file, double offset, double seconds)
    {
        model::Clip c;
        c.id = 7;
        c.kind = model::ClipKind::audio;
        c.audioFile = file.getFullPathName().toStdString();
        c.audioOffsetSeconds = offset;
        c.lengthBeats = seconds * 2.0;   // 120 bpm
        return c;
    }
}

TEST_CASE ("Delete and crop change the length, silence and reverse do not", "[audioedit]")
{
    const auto src = ramp (1000);

    const auto removed = app::applyAudioEdit (src, rate, range (app::AudioEdit::remove, 0.1, 0.3));
    REQUIRE (removed.getNumSamples() == 800);
    CHECK_THAT (removed.getSample (0, 99), WithinAbs (0.099, 1.0e-6));
    CHECK_THAT (removed.getSample (0, 100), WithinAbs (0.300, 1.0e-6));   // later audio moved up

    const auto cropped = app::applyAudioEdit (src, rate, range (app::AudioEdit::crop, 0.25, 0.5));
    REQUIRE (cropped.getNumSamples() == 250);
    CHECK_THAT (cropped.getSample (0, 0), WithinAbs (0.25, 1.0e-6));

    const auto silent = app::applyAudioEdit (src, rate, range (app::AudioEdit::silence, 0.1, 0.2));
    REQUIRE (silent.getNumSamples() == 1000);
    CHECK (silent.getSample (0, 150) == 0.0f);
    CHECK_THAT (silent.getSample (0, 200), WithinAbs (0.2, 1.0e-6));

    const auto reversed = app::applyAudioEdit (src, rate, range (app::AudioEdit::reverse, 0.0, 0.1));
    CHECK_THAT (reversed.getSample (0, 0), WithinAbs (0.099, 1.0e-6));
    CHECK_THAT (reversed.getSample (0, 99), WithinAbs (0.0, 1.0e-6));
    CHECK_THAT (reversed.getSample (0, 100), WithinAbs (0.1, 1.0e-6));   // outside the range: untouched

    // Ranges are clamped to the audio, and an empty range changes nothing.
    CHECK (app::applyAudioEdit (src, rate, range (app::AudioEdit::remove, 0.9, 5.0)).getNumSamples() == 900);
    CHECK (app::applyAudioEdit (src, rate, range (app::AudioEdit::remove, 0.4, 0.4)).getNumSamples() == 1000);
}

TEST_CASE ("Normalize, gain and polarity act on the range only", "[audioedit]")
{
    const auto src = ramp (1000);

    auto r = range (app::AudioEdit::normalize, 0.0, 0.5);
    r.normalizeDb = 0.0f;
    const auto normalized = app::applyAudioEdit (src, rate, r);
    CHECK_THAT (app::peakOf (normalized, 0, 500), WithinAbs (1.0, 1.0e-5));
    CHECK_THAT (normalized.getSample (0, 600), WithinAbs (0.6, 1.0e-6));

    r.normalizeDb = -6.0f;
    CHECK_THAT (app::peakOf (app::applyAudioEdit (src, rate, r), 0, 500), WithinAbs (juce::Decibels::decibelsToGain (-6.0f), 1.0e-5));

    auto g = range (app::AudioEdit::gain, 0.5, 1.0);
    g.gainDb = -6.0f;
    const auto quieter = app::applyAudioEdit (src, rate, g);
    CHECK_THAT (quieter.getSample (0, 800), WithinAbs (0.8 * juce::Decibels::decibelsToGain (-6.0), 1.0e-5));
    CHECK_THAT (quieter.getSample (0, 400), WithinAbs (0.4, 1.0e-6));

    const auto flipped = app::applyAudioEdit (src, rate, range (app::AudioEdit::invert, 0.0, 0.5));
    CHECK_THAT (flipped.getSample (0, 300), WithinAbs (-0.3, 1.0e-6));
    CHECK_THAT (flipped.getSample (0, 700), WithinAbs (0.7, 1.0e-6));
}

TEST_CASE ("Fades start or end in silence and follow their curve", "[audioedit]")
{
    juce::AudioBuffer<float> ones (2, 1000);
    for (int ch = 0; ch < 2; ++ch)
        juce::FloatVectorOperations::fill (ones.getWritePointer (ch), 1.0f, 1000);

    for (const auto curve : { app::FadeCurve::linear, app::FadeCurve::smooth, app::FadeCurve::fast, app::FadeCurve::slow })
    {
        auto in = range (app::AudioEdit::fadeIn, 0.0, 0.101);
        in.curve = curve;
        const auto faded = app::applyAudioEdit (ones, rate, in);
        CHECK (faded.getSample (0, 0) == 0.0f);
        CHECK_THAT (faded.getSample (1, 100), WithinAbs (1.0, 1.0e-6));
        CHECK_THAT (faded.getSample (0, 50), WithinAbs (app::fadeGain (curve, 0.5f), 1.0e-6));

        auto out = range (app::AudioEdit::fadeOut, 0.899, 1.0);
        out.curve = curve;
        const auto end = app::applyAudioEdit (ones, rate, out);
        CHECK (end.getSample (1, 999) == 0.0f);
        CHECK_THAT (end.getSample (0, 899), WithinAbs (1.0, 1.0e-6));
    }

    // Curves keep their promise: fast is above linear halfway, slow is below, smooth crosses at the middle.
    CHECK (app::fadeGain (app::FadeCurve::fast, 0.5f) > 0.5f);
    CHECK (app::fadeGain (app::FadeCurve::slow, 0.5f) < 0.5f);
    CHECK_THAT (app::fadeGain (app::FadeCurve::smooth, 0.5f), WithinAbs (0.5, 1.0e-6));
}

TEST_CASE ("Paste inserts, resamples and widens mono to stereo", "[audioedit]")
{
    const auto src = ramp (1000);   // mono

    app::AudioClipboard clip;
    clip.audio.setSize (2, 100);    // stereo, 100 samples at 500 Hz = 0.2 s
    for (int i = 0; i < 100; ++i)
    {
        clip.audio.setSample (0, i, -0.5f);
        clip.audio.setSample (1, i, 0.5f);
    }
    clip.sampleRate = 500.0;

    app::AudioEditRequest r;
    r.op = app::AudioEdit::paste;
    r.fromSeconds = r.toSeconds = 0.4;
    r.insertion = &clip;
    const auto pasted = app::applyAudioEdit (src, rate, r);

    REQUIRE (pasted.getNumChannels() == 2);
    REQUIRE (pasted.getNumSamples() == 1200);   // 200 samples once resampled to 1000 Hz
    CHECK_THAT (pasted.getSample (0, 399), WithinAbs (0.399, 1.0e-6));
    CHECK_THAT (pasted.getSample (1, 399), WithinAbs (0.399, 1.0e-6));   // mono source copied to both sides
    CHECK_THAT (pasted.getSample (0, 500), WithinAbs (-0.5, 1.0e-6));
    CHECK_THAT (pasted.getSample (1, 500), WithinAbs (0.5, 1.0e-6));
    CHECK_THAT (pasted.getSample (0, 600), WithinAbs (0.4, 1.0e-6));     // the rest follows the paste
}

TEST_CASE ("The clip window follows each edit", "[audioedit]")
{
    const app::ClipWindow w { 1.0, 4.0 };   // plays seconds 1 to 5 of its file

    auto removed = app::clipWindowAfter (w, range (app::AudioEdit::remove, 2.0, 3.0), 0.0);
    CHECK (removed.offsetSeconds == 1.0);
    CHECK (removed.lengthSeconds == 3.0);

    auto cropped = app::clipWindowAfter (w, range (app::AudioEdit::crop, 2.0, 3.5), 0.0);
    CHECK (cropped.offsetSeconds == 2.0);
    CHECK (cropped.lengthSeconds == 1.5);

    auto pasted = app::clipWindowAfter (w, range (app::AudioEdit::paste, 2.0, 2.0), 0.75);
    CHECK (pasted.lengthSeconds == 4.75);

    auto same = app::clipWindowAfter (w, range (app::AudioEdit::reverse, 2.0, 3.0), 0.0);
    CHECK (same.offsetSeconds == 1.0);
    CHECK (same.lengthSeconds == 4.0);
}

TEST_CASE ("Editing a clip writes a new file and leaves the source alone", "[audioedit]")
{
    TempFolder temp;
    const auto source = temp.dir.getChildFile ("Vocal.wav");
    REQUIRE (app::writeFloatWav (source, ramp (2000, 2), rate).ok());
    const auto sourceSize = source.getSize();

    // The clip plays seconds 0.5 to 1.5 of the file.
    auto clip = clipFor (source, 0.5, 1.0);
    clip.fadeInBeats = 0.5;
    clip.fadeOutBeats = 1.5;
    const auto editsFolder = temp.dir.getChildFile ("Edits");

    // A range that spills past the clip is clamped to it: 1.0 to 1.5 seconds go.
    juce::File written;
    REQUIRE (app::editAudioClip (clip, 120.0, range (app::AudioEdit::remove, 1.0, 9.0), editsFolder, &written).ok());
    CHECK (written.existsAsFile());
    CHECK (written.getParentDirectory() == editsFolder);
    CHECK (written.getFileName().startsWith ("Vocal edit"));
    CHECK (clip.audioFile == written.getFullPathName().toStdString());
    CHECK_THAT (clip.audioOffsetSeconds, WithinAbs (0.5, 1.0e-9));
    CHECK_THAT (clip.lengthBeats, WithinAbs (1.0, 1.0e-9));   // 0.5 s at 120 bpm
    CHECK (clip.fadeInBeats + clip.fadeOutBeats <= clip.lengthBeats + 1.0e-9);   // fades kept inside

    CHECK (source.getSize() == sourceSize);   // the source is untouched
    juce::AudioBuffer<float> back;
    double backRate = 0.0;
    REQUIRE (app::readAudioFile (written, back, backRate).ok());
    CHECK (backRate == rate);
    CHECK (back.getNumChannels() == 2);
    CHECK (back.getNumSamples() == 1500);
    CHECK_THAT (back.getSample (1, 1000), WithinAbs (1.5, 1.0e-6));

    // A second edit names its file after the source, not "edit edit".
    REQUIRE (app::editAudioClip (clip, 120.0, range (app::AudioEdit::reverse, 0.5, 0.75), editsFolder, &written).ok());
    CHECK (! written.getFileName().contains ("edit edit"));
}

TEST_CASE ("Clip edits refuse what makes no sense", "[audioedit]")
{
    TempFolder temp;
    const auto source = temp.dir.getChildFile ("Quiet.wav");
    juce::AudioBuffer<float> zeros (1, 1000);   // 1 s of silence
    zeros.clear();
    REQUIRE (app::writeFloatWav (source, zeros, rate).ok());
    auto clip = clipFor (source, 0.0, 1.0);
    const auto before = clip.audioFile;

    CHECK (! app::editAudioClip (clip, 120.0, range (app::AudioEdit::remove, 0.2, 0.2), temp.dir).ok());   // empty range
    CHECK (! app::editAudioClip (clip, 120.0, range (app::AudioEdit::remove, 3.0, 4.0), temp.dir).ok());   // outside the clip
    const auto silent = app::editAudioClip (clip, 120.0, range (app::AudioEdit::normalize, 0.0, 1.0), temp.dir);
    CHECK (! silent.ok());
    CHECK (juce::String (silent.message()).contains ("silent"));

    app::AudioEditRequest paste;
    paste.op = app::AudioEdit::paste;
    CHECK (! app::editAudioClip (clip, 120.0, paste, temp.dir).ok());   // nothing copied

    auto pattern = clip;
    pattern.kind = model::ClipKind::pattern;
    CHECK (! app::editAudioClip (pattern, 120.0, range (app::AudioEdit::reverse, 0.0, 1.0), temp.dir).ok());

    auto missing = clipFor (temp.dir.getChildFile ("gone.wav"), 0.0, 1.0);
    CHECK (! app::editAudioClip (missing, 120.0, range (app::AudioEdit::reverse, 0.0, 1.0), temp.dir).ok());

    CHECK (clip.audioFile == before);   // failures leave the clip as it was
}

TEST_CASE ("Copy then paste into a clip makes it longer", "[audioedit]")
{
    TempFolder temp;
    const auto source = temp.dir.getChildFile ("Guitar.wav");
    REQUIRE (app::writeFloatWav (source, ramp (2000), rate).ok());
    auto clip = clipFor (source, 0.0, 2.0);

    app::AudioClipboard board;
    REQUIRE (app::copyAudioRange (clip, 120.0, 0.25, 0.5, board).ok());
    CHECK (board.audio.getNumSamples() == 250);
    CHECK (board.sampleRate == rate);
    CHECK (! app::copyAudioRange (clip, 120.0, 3.0, 4.0, board).ok());   // outside the clip

    app::AudioEditRequest paste;
    paste.op = app::AudioEdit::paste;
    paste.fromSeconds = 1.0;
    paste.insertion = &board;
    REQUIRE (app::editAudioClip (clip, 120.0, paste, temp.dir).ok());
    CHECK_THAT (clip.lengthBeats, WithinAbs (4.5, 1.0e-9));   // 2.25 s at 120 bpm
}

// Increment 6I (ADR-0039): more processing, baking and tempo matching.
namespace
{
    juce::AudioBuffer<float> stereoTones (int samples, double sampleRate, double leftHz, double rightHz)
    {
        juce::AudioBuffer<float> b (2, samples);
        for (int i = 0; i < samples; ++i)
        {
            b.setSample (0, i, 0.5f * static_cast<float> (std::sin (juce::MathConstants<double>::twoPi * leftHz * i / sampleRate)));
            b.setSample (1, i, 0.5f * static_cast<float> (std::sin (juce::MathConstants<double>::twoPi * rightHz * i / sampleRate)));
        }
        return b;
    }

    /** Rising zero crossings per second over [from, to). */
    double frequencyOf (const juce::AudioBuffer<float>& b, int channel, int from, int to, double sampleRate)
    {
        int crossings = 0;
        for (int i = from + 1; i < to; ++i)
            if (b.getSample (channel, i - 1) < 0.0f && b.getSample (channel, i) >= 0.0f)
                ++crossings;
        return crossings * sampleRate / (to - from);
    }
}

TEST_CASE ("Insert silence adds silent frames at a point and keeps the rest in order", "[audioedit]")
{
    auto r = range (app::AudioEdit::insertSilence, 0.4, 0.4);
    r.insertSeconds = 0.25;
    const auto out = app::applyAudioEdit (ramp (1000), rate, r);
    REQUIRE (out.getNumSamples() == 1250);
    CHECK_THAT (out.getSample (0, 399), WithinAbs (0.399, 1.0e-6));
    CHECK (out.getSample (0, 400) == 0.0f);
    CHECK (out.getSample (0, 649) == 0.0f);
    CHECK_THAT (out.getSample (0, 650), WithinAbs (0.400, 1.0e-6));
    CHECK (app::keepsLength (app::AudioEdit::silence));
    CHECK_FALSE (app::keepsLength (app::AudioEdit::insertSilence));
    CHECK (app::isPointEdit (app::AudioEdit::crossfadeAt));

    const auto after = app::clipWindowAfter ({ 0.0, 1.0 }, r, 0.25);
    CHECK_THAT (after.lengthSeconds, WithinAbs (1.25, 1.0e-9));
}

TEST_CASE ("Swap channels, mix to mono and DC removal act on the range", "[audioedit]")
{
    const double sr = 8000.0;
    const auto tones = stereoTones (8000, sr, 440.0, 880.0);

    const auto swapped = app::applyAudioEdit (tones, sr, range (app::AudioEdit::swapChannels, 0.0, 1.0));
    CHECK_THAT (frequencyOf (swapped, 0, 0, 8000, sr), WithinAbs (880.0, 3.0));
    CHECK_THAT (frequencyOf (swapped, 1, 0, 8000, sr), WithinAbs (440.0, 3.0));

    const auto mono = app::applyAudioEdit (tones, sr, range (app::AudioEdit::mixToMono, 0.25, 0.5));
    for (const int i : { 2000, 2500, 3999 })
    {
        CHECK (mono.getSample (0, i) == mono.getSample (1, i));
        CHECK_THAT (mono.getSample (0, i), WithinAbs (0.5 * (tones.getSample (0, i) + tones.getSample (1, i)), 1.0e-6));
    }
    CHECK (mono.getSample (0, 1999) == tones.getSample (0, 1999));   // outside untouched
    CHECK (mono.getSample (1, 4000) == tones.getSample (1, 4000));

    auto biased = tones;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 2000; i < 6000; ++i)
            biased.setSample (ch, i, biased.getSample (ch, i) + 0.3f);
    const auto fixed = app::applyAudioEdit (biased, sr, range (app::AudioEdit::removeDc, 0.25, 0.75));
    double mean = 0.0;
    for (int i = 2000; i < 6000; ++i)
        mean += fixed.getSample (0, i);
    CHECK_THAT (mean / 4000.0, WithinAbs (0.0, 1.0e-4));
    CHECK (fixed.getSample (0, 100) == biased.getSample (0, 100));
}

TEST_CASE ("Crossfade at a point smooths a step without changing the length", "[audioedit]")
{
    juce::AudioBuffer<float> step (1, 1000);
    for (int i = 0; i < 1000; ++i)
        step.setSample (0, i, i < 500 ? -0.5f : 0.5f);
    auto r = range (app::AudioEdit::crossfadeAt, 0.5, 0.5);
    r.crossfadeSeconds = 0.04;   // 40 samples at this rate
    const auto out = app::applyAudioEdit (step, rate, r);
    REQUIRE (out.getNumSamples() == 1000);
    float biggestJump = 0.0f;
    for (int i = 1; i < 1000; ++i)
        biggestJump = std::max (biggestJump, std::abs (out.getSample (0, i) - out.getSample (0, i - 1)));
    CHECK (biggestJump < 0.1f);   // was 1.0
    CHECK (out.getSample (0, 470) == -0.5f);   // outside the 40 samples nothing moves
    CHECK (out.getSample (0, 530) == 0.5f);
}

TEST_CASE ("Time stretch keeps the pitch and moves the beats", "[audioedit][stretch]")
{
    const double sr = 22050.0;
    const auto tone = stereoTones (static_cast<int> (sr), sr, 440.0, 440.0);
    const auto longer = app::timeStretched (tone, sr, 1.25);
    REQUIRE (longer.getNumSamples() == static_cast<int> (std::llround (sr * 1.25)));
    CHECK_THAT (frequencyOf (longer, 0, 2000, longer.getNumSamples() - 2000, sr), WithinAbs (440.0, 6.0));

    // Clicks every 0.5 s (120 BPM) stretched to 100 BPM land every 0.6 s.
    juce::AudioBuffer<float> clicks (1, static_cast<int> (sr * 2.0));
    clicks.clear();
    for (int beat = 0; beat < 4; ++beat)
        for (int i = 0; i < 200; ++i)
            clicks.setSample (0, static_cast<int> (beat * 0.5 * sr) + i, 0.8f * std::exp (-i / 40.0f));
    const auto slower = app::timeStretched (clicks, sr, 120.0 / 100.0);
    std::vector<double> onsets;
    for (int i = 1; i < slower.getNumSamples(); ++i)
        if (std::abs (slower.getSample (0, i)) > 0.4f && (onsets.empty() || i / sr - onsets.back() > 0.2))
            onsets.push_back (i / sr);
    REQUIRE (onsets.size() == 4);
    for (size_t k = 1; k < onsets.size(); ++k)
        CHECK_THAT (onsets[k] - onsets[k - 1], WithinAbs (0.6, 0.03));

    CHECK (app::timeStretched (tone, sr, 1.0).getNumSamples() == tone.getNumSamples());
}

TEST_CASE ("Baking gain or fades writes them once and resets the clip", "[audioedit]")
{
    TempFolder temp;
    const auto source = temp.dir.getChildFile ("Loop.wav");
    juce::AudioBuffer<float> flat (1, 2000);
    for (int i = 0; i < 2000; ++i)
        flat.setSample (0, i, 0.1f);
    REQUIRE (app::writeFloatWav (source, flat, rate).ok());
    const auto edits = temp.dir.getChildFile ("Edits");

    auto clip = clipFor (source, 0.5, 1.0);   // plays 0.5 to 1.5 s
    clip.gain = 2.0f;
    float peak = 0.0f;
    REQUIRE (app::clipPeak (clip, 120.0, peak).ok());
    CHECK_THAT (peak, WithinAbs (0.1, 1.0e-6));   // before clip gain

    juce::File written;
    REQUIRE (app::bakeClip (clip, 120.0, app::BakeWhat::gain, edits, &written).ok());
    CHECK (clip.gain == 1.0f);
    juce::AudioBuffer<float> back;
    double r = 0.0;
    REQUIRE (app::readAudioFile (written, back, r).ok());
    CHECK_THAT (back.getSample (0, 1000), WithinAbs (0.2, 1.0e-6));
    CHECK_FALSE (app::bakeClip (clip, 120.0, app::BakeWhat::gain, edits).ok());   // nothing left to bake

    clip.fadeInBeats = 0.5;    // 0.25 s at 120 bpm
    clip.fadeOutBeats = 0.5;
    REQUIRE (app::bakeClip (clip, 120.0, app::BakeWhat::fades, edits, &written).ok());
    CHECK (clip.fadeInBeats == 0.0);
    CHECK (clip.fadeOutBeats == 0.0);
    REQUIRE (app::readAudioFile (written, back, r).ok());
    CHECK (back.getSample (0, 500) == 0.0f);                          // the fade in starts silent
    CHECK_THAT (back.getSample (0, 1000), WithinAbs (0.2, 1.0e-6));    // full level in the middle
    CHECK (back.getSample (0, 1499) < 0.01f);                          // the fade out ends near silence
    CHECK_THAT (back.getSample (0, 100), WithinAbs (0.2, 1.0e-6));     // before the window: untouched
    CHECK (source.getSize() > 0);
}

TEST_CASE ("Tempo matching stretches from the source and follows tempo changes", "[audioedit][stretch]")
{
    TempFolder temp;
    const double sr = 8000.0;
    const auto source = temp.dir.getChildFile ("Groove.wav");
    REQUIRE (app::writeFloatWav (source, stereoTones (static_cast<int> (sr * 2.0), sr, 220.0, 220.0), sr).ok());

    model::Clip clip;
    clip.kind = model::ClipKind::audio;
    clip.audioFile = source.getFullPathName().toStdString();
    clip.audioOffsetSeconds = 0.5;
    clip.lengthBeats = 2.0;
    model::enableTempoMatch (clip, 120.0);
    CHECK (clip.tempoSourceFile == clip.audioFile);

    REQUIRE (app::fitClipTempo (clip, 100.0, temp.dir).ok());
    CHECK (clip.audioFile != clip.tempoSourceFile);
    CHECK_THAT (clip.audioOffsetSeconds, WithinAbs (0.6, 1.0e-9));   // the same place in the music
    juce::AudioBuffer<float> fitted;
    double r = 0.0;
    REQUIRE (app::readAudioFile (juce::File (juce::String (clip.audioFile)), fitted, r).ok());
    CHECK (fitted.getNumSamples() == static_cast<int> (sr * 2.4));

    // Another tempo starts again from the source, not from the stretched copy.
    REQUIRE (app::fitClipTempo (clip, 150.0, temp.dir).ok());
    CHECK_THAT (clip.audioOffsetSeconds, WithinAbs (0.4, 1.0e-9));
    REQUIRE (app::readAudioFile (juce::File (juce::String (clip.audioFile)), fitted, r).ok());
    CHECK (fitted.getNumSamples() == static_cast<int> (sr * 1.6));

    // Back at the source tempo it plays the source itself; off restores it exactly.
    REQUIRE (app::fitClipTempo (clip, 120.0, temp.dir).ok());
    CHECK (clip.audioFile == clip.tempoSourceFile);
    REQUIRE (app::fitClipTempo (clip, 100.0, temp.dir).ok());
    model::disableTempoMatch (clip);
    CHECK (clip.audioFile == source.getFullPathName().toStdString());
    CHECK_THAT (clip.audioOffsetSeconds, WithinAbs (0.5, 1.0e-9));
    CHECK (clip.sourceBpm == 0.0);
}

TEST_CASE ("Clip edits reject channel tools on mono and a crossfade at the very edge", "[audioedit]")
{
    TempFolder temp;
    const auto source = temp.dir.getChildFile ("Mono.wav");
    REQUIRE (app::writeFloatWav (source, ramp (2000), rate).ok());
    auto clip = clipFor (source, 0.0, 2.0);
    CHECK_FALSE (app::editAudioClip (clip, 120.0, range (app::AudioEdit::swapChannels, 0.1, 0.5), temp.dir).ok());
    CHECK_FALSE (app::editAudioClip (clip, 120.0, range (app::AudioEdit::crossfadeAt, 0.0, 0.0), temp.dir).ok());
    auto r = range (app::AudioEdit::insertSilence, 1.0, 1.0);
    r.insertSeconds = 0.5;
    REQUIRE (app::editAudioClip (clip, 120.0, r, temp.dir).ok());
    CHECK_THAT (clip.lengthBeats, WithinAbs (5.0, 1.0e-9));   // 2.5 s at 120 bpm
}

TEST_CASE ("Audio edits name the step they add to the clip's processing list (ADR-0087)", "[audioedit]")
{
    app::AudioEditRequest r;
    r.op = app::AudioEdit::normalize;
    r.normalizeDb = -1.0f;
    r.fromSeconds = 2.0;
    r.toSeconds = 6.0;
    CHECK (app::processingLabel (r, 2.0, 4.0) == "Normalize -1 dB");
    CHECK (app::processingLabel (r, 0.0, 10.0) == "Normalize -1 dB (part)");

    r.op = app::AudioEdit::gain;
    r.gainDb = 6.0f;
    CHECK (app::processingLabel (r, 2.0, 4.0) == "Gain +6 dB");
    r.gainDb = -2.5f;
    CHECK (app::processingLabel (r, 2.0, 4.0) == "Gain -2.5 dB");

    r.op = app::AudioEdit::reverse;
    CHECK (app::processingLabel (r, 2.0, 4.0) == "Reverse");
    r.op = app::AudioEdit::insertSilence;   // a point edit is never "part"
    CHECK (app::processingLabel (r, 0.0, 30.0) == "Insert silence");
}

TEST_CASE ("A clip keeps its newest processing steps (ADR-0087)", "[audioedit]")
{
    ms::model::Clip c;
    for (int i = 0; i < 20; ++i)
        c.noteProcessing ("Step " + std::to_string (i));
    REQUIRE (c.processing.size() == ms::model::Clip::maxProcessing);
    CHECK (c.processing.front() == "Step 4");
    CHECK (c.processing.back() == "Step 19");
}

TEST_CASE ("F02 Spectral Repair copy-on-write preserves original file across repeated undo and redo", "[audioedit][spectralRepair]")
{
    TempFolder temp;
    constexpr double sr = 48000.0;
    constexpr int total = static_cast<int> (sr * 1.5);
    juce::AudioBuffer<float> orig (2, total);
    for (int i = 0; i < total; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        const float base = 0.25f * static_cast<float> (std::sin (juce::MathConstants<double>::twoPi * 240.0 * t));
        const float whistle = (t >= 0.5 && t <= 0.9)
                                  ? 0.35f * static_cast<float> (std::sin (juce::MathConstants<double>::twoPi * 3600.0 * t))
                                  : 0.0f;
        orig.setSample (0, i, base + whistle);
        orig.setSample (1, i, base + whistle);
    }

    const auto srcFile = temp.dir.getChildFile ("LeadTake.wav");
    REQUIRE (app::writeFloatWav (srcFile, orig, sr).ok());
    const auto editsDir = temp.dir.getChildFile ("Edits");

    model::Clip clip = clipFor (srcFile, 0.0, 1.5);
    const auto originalClip = clip;

    dsp::spectralRepair::Request req;
    req.operation = dsp::spectralRepair::Operation::attenuate;
    req.attenuationDb = 30.0f;
    req.selection.startSec = 0.48;
    req.selection.endSec = 0.92;
    req.selection.lowHz = 3200.0f;
    req.selection.highHz = 4000.0f;
    req.selection.sourceFile = clip.audioFile;

    dsp::spectralRepair::Report rep;
    juce::File written;
    REQUIRE (app::editAudioClipSpectral (clip, req, editsDir, &rep, &written).ok());
    REQUIRE (rep.ok);
    REQUIRE (written.existsAsFile());
    REQUIRE (clip.audioFile != originalClip.audioFile);
    REQUIRE (app::spectralOperationLabel (req) == "Spectral attenuate -30 dB");

    // Verify stale selection against old file is rejected after first edit
    REQUIRE_FALSE (app::editAudioClipSpectral (clip, req, editsDir).ok());

    // Repeated undo / redo restores exact original audio bit-for-bit
    const auto editedClip = clip;
    for (int cycle = 0; cycle < 3; ++cycle)
    {
        clip = originalClip; // Undo
        juce::AudioBuffer<float> back;
        double backSr = 0.0;
        REQUIRE (app::readAudioFile (juce::File (juce::String::fromUTF8 (clip.audioFile.c_str())), back, backSr).ok());
        REQUIRE (backSr == sr);
        REQUIRE (back.getNumChannels() == 2);
        REQUIRE (back.getNumSamples() == total);
        for (int i = 0; i < total; ++i)
        {
            REQUIRE (back.getSample (0, i) == orig.getSample (0, i));
            REQUIRE (back.getSample (1, i) == orig.getSample (1, i));
        }
        clip = editedClip; // Redo
        REQUIRE (juce::File (juce::String::fromUTF8 (clip.audioFile.c_str())).existsAsFile());
    }
}

TEST_CASE ("F04 Mr DeReverb editAudioClipDeReverb keeps original WAV untouched across Undo/Redo", "[audioedit][f04][dereverb]")
{
    TempFolder temp;
    constexpr double sr = 48000.0;
    constexpr int total = static_cast<int> (sr * 1.8);
    juce::AudioBuffer<float> orig (2, total);
    orig.clear();
    for (const double st : { 0.15, 0.90 })
    {
        const int s0 = static_cast<int> (st * sr);
        const int sylLen = static_cast<int> (0.14 * sr);
        const int tailLen = static_cast<int> (0.55 * sr);
        for (int i = 0; i < sylLen && s0 + i < total; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float v = static_cast<float> (0.4 * std::sin (juce::MathConstants<double>::twoPi * 300.0 * t));
            orig.setSample (0, s0 + i, v);
            orig.setSample (1, s0 + i, v);
        }
        for (int i = 0; i < tailLen && s0 + sylLen + i < total; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float v = static_cast<float> (0.2 * std::exp (-6.907755 * t / 0.65)
                                                * std::sin (juce::MathConstants<double>::twoPi * 600.0 * t));
            orig.setSample (0, s0 + sylLen + i, v);
            orig.setSample (1, s0 + sylLen + i, v);
        }
    }

    const auto srcFile = temp.dir.getChildFile ("RoomTake.wav");
    REQUIRE (app::writeFloatWav (srcFile, orig, sr).ok());
    const auto editsDir = temp.dir.getChildFile ("Edits");

    model::Clip clip = clipFor (srcFile, 0.0, 1.8);
    const auto originalClip = clip;

    dsp::deReverb::Request req;
    req.reduction = 0.60f;
    req.dryBlend = 0.15f;
    req.manualRt60Sec = 0.65f;

    dsp::deReverb::Report rep;
    juce::File written;
    REQUIRE (app::editAudioClipDeReverb (clip, req, editsDir, &rep, &written).ok());
    REQUIRE (rep.ok);
    REQUIRE (written.existsAsFile());
    REQUIRE (clip.audioFile != originalClip.audioFile);
    CHECK (app::deReverbOperationLabel (req) == "Mr DeReverb 60%");

    // Repeated undo / redo restores exact original audio bit-for-bit
    const auto editedClip = clip;
    for (int cycle = 0; cycle < 3; ++cycle)
    {
        clip = originalClip;
        juce::AudioBuffer<float> back;
        double backSr = 0.0;
        REQUIRE (app::readAudioFile (juce::File (juce::String::fromUTF8 (clip.audioFile.c_str())), back, backSr).ok());
        REQUIRE (back.getNumSamples() == total);
        for (int i = 0; i < total; ++i)
            REQUIRE (back.getSample (0, i) == orig.getSample (0, i));
        clip = editedClip;
        REQUIRE (juce::File (juce::String::fromUTF8 (clip.audioFile.c_str())).existsAsFile());
    }
}

TEST_CASE ("F05 Mouth Click and Plosive Repair - reviewed group commits and undoes in 1 step", "[audioedit][f05][mouth]")
{
    TempFolder temp;
    constexpr double sr = 48000.0;
    constexpr int total = static_cast<int> (sr * 1.6);
    juce::AudioBuffer<float> orig (1, total);
    orig.clear();

    // Insert 1 click at 0.35s + 1 plosive at 0.90s
    const int c0 = static_cast<int> (0.350 * sr);
    const int cLen = static_cast<int> (0.0016 * sr);
    for (int i = 0; i < cLen; ++i)
    {
        const double u = static_cast<double> (i) / static_cast<double> (cLen);
        const double t = static_cast<double> (i) / sr;
        orig.setSample (0, c0 + i, static_cast<float> (0.50 * std::sin (juce::MathConstants<double>::pi * u)
                                                       * std::sin (juce::MathConstants<double>::twoPi * 4200.0 * t)));
    }
    const int p0 = static_cast<int> (0.900 * sr);
    const int pLen = static_cast<int> (0.065 * sr);
    for (int i = 0; i < pLen; ++i)
    {
        const double u = static_cast<double> (i) / static_cast<double> (pLen);
        const double t = static_cast<double> (i) / sr;
        orig.setSample (0, p0 + i, static_cast<float> (0.45 * std::sin (juce::MathConstants<double>::pi * u)
                                                       * std::sin (juce::MathConstants<double>::twoPi * 64.0 * t)));
    }

    const auto srcFile = temp.dir.getChildFile ("MouthTake.wav");
    REQUIRE (app::writeFloatWav (srcFile, orig, sr).ok());
    const auto editsDir = temp.dir.getChildFile ("Edits");

    const std::vector<const float*> ptrs { orig.getReadPointer (0) };
    const auto events = dsp::mouthRepair::detect (ptrs, total, sr);
    REQUIRE (events.size() == 2);

    model::Clip clip = clipFor (srcFile, 0.0, 1.6);
    const auto originalClip = clip;

    dsp::mouthRepair::ApplyRequest req;
    req.events = events;
    dsp::mouthRepair::ApplyReport rep;
    juce::File written;
    REQUIRE (app::editAudioClipMouthRepair (clip, req, editsDir, &rep, &written).ok());
    REQUIRE (rep.ok);
    CHECK (rep.clicksRepaired == 1);
    CHECK (rep.plosivesRepaired == 1);
    CHECK (app::mouthRepairOperationLabel (rep) == "Mouth repair (1 click, 1 plosive)");
    REQUIRE (written.existsAsFile());
    REQUIRE (clip.audioFile != originalClip.audioFile);

    // 1-step Undo restores exact original clip file bit-for-bit
    clip = originalClip;
    juce::AudioBuffer<float> back;
    double backSr = 0.0;
    REQUIRE (app::readAudioFile (juce::File (juce::String::fromUTF8 (clip.audioFile.c_str())), back, backSr).ok());
    REQUIRE (back.getNumSamples() == total);
    for (int i = 0; i < total; ++i)
        REQUIRE (back.getSample (0, i) == orig.getSample (0, i));
}
