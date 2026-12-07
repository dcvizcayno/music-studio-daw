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
