#include "Export.h"

#include <ms/dsp/Loudness.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace ms;
using Catch::Matchers::WithinAbs;

namespace
{
    /** The demo, two bars of it, so each export takes a moment. */
    model::Project shortDemo()
    {
        auto song = model::Project::createDemo();
        song.loopEnabled = false;
        return song;
    }

    app::ExportOptions twoBars()
    {
        app::ExportOptions o;
        o.fromBeat = 8.0;
        o.toBeat = 16.0;
        o.tailSeconds = 1.0;
        return o;
    }

    struct Read
    {
        juce::AudioBuffer<float> audio;
        double sampleRate = 0.0;
        int bits = 0;
    };

    Read readBack (const juce::File& f)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));
        REQUIRE (reader != nullptr);
        Read r;
        r.sampleRate = reader->sampleRate;
        r.bits = static_cast<int> (reader->bitsPerSample);
        r.audio.setSize (static_cast<int> (reader->numChannels), static_cast<int> (reader->lengthInSamples));
        reader->read (&r.audio, 0, static_cast<int> (reader->lengthInSamples), 0, true, true);
        return r;
    }

    dsp::LoudnessReading measure (const Read& r)
    {
        dsp::LoudnessMeter meter;
        meter.prepare (r.sampleRate);
        meter.process (r.audio.getReadPointer (0), r.audio.getReadPointer (1), r.audio.getNumSamples());
        return meter.reading();
    }

    struct TempDir
    {
        juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-export-" + juce::Uuid().toString());
        TempDir() { dir.createDirectory(); }
        ~TempDir() { dir.deleteRecursively(); }
    };
}

TEST_CASE ("Export writes a WAV of the range with its tail and a loudness report", "[export]")
{
    TempDir tmp;
    const auto song = shortDemo();
    auto o = twoBars();
    const auto file = tmp.dir.getChildFile ("mix.wav");
    const auto out = app::exportSong (song, file, o);
    INFO (out.result.message());
    REQUIRE (out.result.ok());
    REQUIRE (out.files.size() == 1);

    const auto r = readBack (file);
    CHECK (r.bits == 24);
    CHECK (r.sampleRate == 48000.0);
    CHECK (r.audio.getNumChannels() == 2);
    const auto expected = (8.0 * 60.0 / song.bpm + 1.0) * 48000.0;
    CHECK (std::abs (r.audio.getNumSamples() - expected) < 2.0);
    CHECK (out.report.integratedLufs > -40.0f);
    CHECK (out.report.truePeakDbtp > -40.0f);
    CHECK_THAT (out.report.seconds, WithinAbs (expected / 48000.0, 1e-3));
    // The report matches what was written (within dither and true-peak estimate tolerance).
    CHECK_THAT (measure (r).integrated, WithinAbs (out.report.integratedLufs, 0.1));
}

TEST_CASE ("Export writes FLAC and Ogg Vorbis files that read back", "[export]")
{
    TempDir tmp;
    const auto song = shortDemo();
    for (const auto format : { app::ExportFormat::flac, app::ExportFormat::ogg })
    {
        auto o = twoBars();
        o.format = format;
        o.bitDepth = 16;
        o.sampleRate = 44100.0;
        const auto file = tmp.dir.getChildFile (juce::String ("mix") + app::extensionFor (format));
        const auto out = app::exportSong (song, file, o);
        INFO (out.result.message());
        REQUIRE (out.result.ok());
        const auto r = readBack (file);
        CHECK (r.sampleRate == 44100.0);
        CHECK (r.audio.getNumSamples() > 44100 * 4);
        CHECK (r.audio.getMagnitude (0, r.audio.getNumSamples()) > 0.01f);
    }
}

TEST_CASE ("Loudness and peak normalizing reach their targets", "[export][normalize]")
{
    TempDir tmp;
    const auto song = shortDemo();

    auto o = twoBars();
    o.normalize = app::Normalize::loudness;
    o.targetLufs = -20.0f;   // quiet enough that the peak ceiling never holds it back
    o.ceilingDbtp = -1.0f;
    const auto loud = app::exportSong (song, tmp.dir.getChildFile ("loud.wav"), o);
    REQUIRE (loud.result.ok());
    CHECK_FALSE (loud.report.heldByCeiling);
    CHECK_THAT (loud.report.integratedLufs, WithinAbs (-20.0, 0.3));
    CHECK_THAT (measure (readBack (tmp.dir.getChildFile ("loud.wav"))).integrated, WithinAbs (-20.0, 0.3));

    o.normalize = app::Normalize::peak;
    const auto peak = app::exportSong (song, tmp.dir.getChildFile ("peak.wav"), o);
    REQUIRE (peak.result.ok());
    CHECK_THAT (peak.report.truePeakDbtp, WithinAbs (-1.0, 0.2));
    CHECK (peak.report.clippedSamples == 0);

    // A target the peaks cannot reach without a limiter stops at the ceiling and says so.
    o.normalize = app::Normalize::loudness;
    o.targetLufs = 0.0f;
    const auto held = app::exportSong (song, tmp.dir.getChildFile ("held.wav"), o);
    REQUIRE (held.result.ok());
    CHECK (held.report.heldByCeiling);
    CHECK (held.report.truePeakDbtp <= -0.8f);
}

TEST_CASE ("Stems are one file per track, named after it", "[export][stems]")
{
    TempDir tmp;
    const auto song = shortDemo();
    auto o = twoBars();
    o.stems = app::StemMode::tracks;
    const auto out = app::exportSong (song, tmp.dir.getChildFile ("Song.wav"), o);
    REQUIRE (out.result.ok());
    size_t withClips = 0;
    for (const auto& t : song.tracks)
        if (! t.clips.empty() && ! t.muted)
            ++withClips;
    REQUIRE (out.files.size() == withClips + 1);
    CHECK (out.files[1].getFileName() == "Song - " + juce::String (song.tracks.front().name) + ".wav");
    for (const auto& f : out.files)
        CHECK (f.existsAsFile());
}

TEST_CASE ("Export is repeatable, can be cancelled, and refuses MP3 without LAME", "[export]")
{
    TempDir tmp;
    const auto song = shortDemo();
    auto o = twoBars();
    o.bitDepth = 16;
    const auto a = tmp.dir.getChildFile ("a.wav"), b = tmp.dir.getChildFile ("b.wav");
    REQUIRE (app::exportSong (song, a, o).result.ok());
    REQUIRE (app::exportSong (song, b, o).result.ok());
    juce::MemoryBlock ma, mb;
    a.loadFileAsData (ma);
    b.loadFileAsData (mb);
    CHECK (ma == mb);   // dither has a fixed seed

    const auto c = tmp.dir.getChildFile ("cancelled.wav");
    const auto cancelled = app::exportSong (song, c, o, [] (float p) { return p < 0.3f; });
    CHECK (cancelled.result.failed());
    CHECK_FALSE (c.exists());   // nothing half-written

    o.format = app::ExportFormat::mp3;
    o.lameExecutable = tmp.dir.getChildFile ("no-such-lame");
    const auto mp3 = app::exportSong (song, tmp.dir.getChildFile ("x.mp3"), o);
    CHECK (mp3.result.failed());
    CHECK (mp3.result.message().find ("LAME") != std::string::npos);
}

TEST_CASE ("The Release Check explains what to fix", "[export][release]")
{
    const auto& streaming = app::releaseTargets().front();
    CHECK (streaming.lufs == -14.0f);

    app::LoudnessReport clean;
    clean.integratedLufs = -14.2f;
    clean.truePeakDbtp = -1.3f;
    auto f = app::releaseCheck (clean, streaming);
    REQUIRE (f.size() == 1);
    CHECK (f[0].rfind ("Ready", 0) == 0);

    app::LoudnessReport hot;
    hot.integratedLufs = -7.5f;
    hot.truePeakDbtp = 0.4f;
    hot.clippedSamples = 120;
    f = app::releaseCheck (hot, streaming);
    REQUIRE (f.size() == 3);
    CHECK (f[0].find ("Clipping") != std::string::npos);
    CHECK (f[1].find ("True peak") != std::string::npos);
    CHECK (f[2].find ("louder") != std::string::npos);

    app::LoudnessReport silent;
    CHECK (app::releaseCheck (silent, streaming).front().find ("silent") != std::string::npos);
}

TEST_CASE ("Short-term maximum counts only full 3 second windows", "[export]")
{
    TempDir tmp;
    const auto out = app::exportSong (shortDemo(), tmp.dir.getChildFile ("m.wav"), twoBars());
    REQUIRE (out.result.ok());
    // A steady loop: the loudest 3 s window is within a few LU of the whole.
    CHECK (out.report.maxShortTermLufs >= out.report.integratedLufs - 0.5f);
    CHECK (out.report.maxShortTermLufs - out.report.integratedLufs < 4.0f);
}

// ---------------------------------------------------------------------------------------
// Sheet music PDF (ADR-0038): a hand-built PDF of page images, and page breaks.
#include "PdfWriter.h"

TEST_CASE ("Page images become a valid PDF with one page each", "[pdf]")
{
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-pdf-" + juce::Uuid().toString());
    dir.createDirectory();
    const auto file = dir.getChildFile ("score.pdf");

    std::vector<juce::Image> pages;
    for (int i = 0; i < 2; ++i)
    {
        juce::Image page (juce::Image::RGB, 120, 170, true);
        juce::Graphics g (page);
        g.fillAll (juce::Colours::white);
        g.setColour (juce::Colours::black);
        g.fillRect (10 + i * 50, 10, 20, 20);   // a black square, moved on page 2
        pages.push_back (page);
    }
    REQUIRE (app::writeImagesAsPdf (file, pages).ok());
    juce::MemoryBlock data;
    REQUIRE (file.loadFileAsData (data));
    // Read as raw bytes: the image streams are binary.
    const std::string text (static_cast<const char*> (data.getData()), data.getSize());
    CHECK (text.rfind ("%PDF-1.4", 0) == 0);
    CHECK (text.find ("/Count 2") != std::string::npos);
    CHECK (text.size() > 6);
    CHECK (text.substr (text.size() - 6) == "%%EOF\n");

    // Every xref entry points at its object.
    const auto marker = text.rfind ("startxref\n");
    REQUIRE (marker != std::string::npos);
    const auto xrefAt = std::stoll (text.substr (marker + 10));
    REQUIRE (xrefAt > 0);
    juce::StringArray lines;
    lines.addLines (juce::String (text.substr (static_cast<size_t> (xrefAt))));
    REQUIRE (lines.size() > 3);
    const auto objects = lines[1].fromFirstOccurrenceOf (" ", false, false).getIntValue();
    CHECK (objects == 1 + 2 + 2 * 3);   // free entry, catalog, page tree, three objects per page
    for (int i = 1; i < objects; ++i)
    {
        const auto offset = static_cast<size_t> (lines[2 + i].substring (0, 10).getLargeIntValue());
        CHECK (text.substr (offset, 12).rfind (std::to_string (i) + " 0 obj", 0) == 0);
    }
    CHECK_FALSE (dir.getChildFile ("score.pdf.part").exists());

    CHECK_FALSE (app::writeImagesAsPdf (file, {}).ok());
    dir.deleteRecursively();
}

TEST_CASE ("A tall score splits into pages at system breaks", "[pdf]")
{
    juce::Image tall (juce::Image::RGB, 50, 1000, true);
    const auto pages = app::paginate (tall, 400, { 150, 300, 450, 600, 750, 900 });
    // Breaks that fit: 0-300, 300-600, then 600-1000 fits whole.
    REQUIRE (pages.size() == 3);
    for (const auto& p : pages)
        CHECK (p.getHeight() == 400);
    // No break inside a page: cut at the page height.
    CHECK (app::paginate (tall, 400, {}).size() == 3);
}

TEST_CASE ("Stem names fill their tokens and never make a path", "[export][stems]")
{
    CHECK (app::stemFileName ("{project}-{n}-{name}", "Song", 3, "Kick", "track", 92.4) == "Song-03-Kick");
    CHECK (app::stemFileName ("{name} ({kind}, {bpm})", "Song", 1, "Reverb bus", "bus", 120.0) == "Reverb bus (bus 120)");   // commas are not legal everywhere
    CHECK (app::stemFileName ("../{name}", "Song", 1, "a/b", "track", 120.0).containsChar ('/') == false);
    CHECK (app::stemFileName ("", "Song", 2, "Pad", "track", 120.0) == "Song - Pad");
    CHECK (app::stemFileName ("{date}", "Song", 1, "x", "track", 120.0).length() == 10);
    CHECK (app::stemFileName ("///", "Song", 7, "x", "track", 120.0).isNotEmpty());
}

TEST_CASE ("Bus stems add up to the mix", "[export][stems]")
{
    TempDir tmp;
    const auto song = shortDemo();
    REQUIRE (app::busStemChannels (song).size() >= 2);
    auto o = twoBars();
    o.bitDepth = 32;
    o.dither = false;
    o.masterEffects = false;
    o.masterEffectsOnStems = false;
    o.stems = app::StemMode::buses;
    o.stemNames = "{project}-{n}-{name}";
    const auto out = app::exportSong (song, tmp.dir.getChildFile ("Mix.wav"), o);
    REQUIRE (out.result.ok());
    REQUIRE (out.files.size() == app::busStemChannels (song).size() + 1);
    CHECK (out.files[1].getFileName().startsWith ("Mix-01-"));

    const auto mix = readBack (out.files[0]);
    juce::AudioBuffer<float> sum (mix.audio.getNumChannels(), mix.audio.getNumSamples());
    sum.clear();
    for (size_t i = 1; i < out.files.size(); ++i)
    {
        const auto stem = readBack (out.files[i]);
        REQUIRE (stem.audio.getNumSamples() == mix.audio.getNumSamples());
        for (int c = 0; c < sum.getNumChannels(); ++c)
            sum.addFrom (c, 0, stem.audio, c, 0, sum.getNumSamples());
    }
    float worst = 0.0f, peak = 0.0f;
    for (int c = 0; c < sum.getNumChannels(); ++c)
        for (int i = 0; i < sum.getNumSamples(); ++i)
        {
            worst = std::max (worst, std::abs (sum.getSample (c, i) - mix.audio.getSample (c, i)));
            peak = std::max (peak, std::abs (mix.audio.getSample (c, i)));
        }
    CHECK (peak > 0.01f);
    CHECK (worst < 1.0e-3f);
}

TEST_CASE ("Master effects can be left off the mix, and 88.2 kHz is written as asked", "[export]")
{
    TempDir tmp;
    auto song = shortDemo();
    REQUIRE (song.addEffect (0, "filter") != model::invalidId);
    song.mixer[0].effects.back().params["cutoff"] = 200.0f;   // a master effect you cannot miss
    auto o = twoBars();
    o.bitDepth = 32;
    o.dither = false;
    o.sampleRate = 88200.0;
    const auto on = app::exportSong (song, tmp.dir.getChildFile ("on.wav"), o);
    o.masterEffects = false;
    const auto off = app::exportSong (song, tmp.dir.getChildFile ("off.wav"), o);
    REQUIRE (on.result.ok());
    REQUIRE (off.result.ok());
    const auto a = readBack (on.files[0]), b = readBack (off.files[0]);
    CHECK (a.sampleRate == 88200.0);
    CHECK (a.audio.getNumSamples() == b.audio.getNumSamples());
    CHECK (on.report.integratedLufs < off.report.integratedLufs - 1.0f);   // the low-pass took energy out
    CHECK (off.report.loudnessRange >= 0.0f);
}
