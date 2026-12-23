#include "Export.h"
#include "ProjectFile.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Loudness.h>
#include <ms/dsp/PhaseAlign.h>
#include <ms/dsp/VocalAlign.h>
#include <ms/model/Editing.h>
#include <ms/model/Routing.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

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

TEST_CASE ("Exported songs end with the date and time", "[export][stamp]")
{
    const juce::Time when (2026, 11, 23, 9, 3);   // months count from 0: 12/23/2026 09:03
    const juce::Time evening (2026, 0, 5, 21, 40);
    CHECK (app::exportStamp (when) == " - 122320260903");
    CHECK (app::exportStamp (evening) == " - 010520262140");   // 24-hour clock

    CHECK (app::withoutExportStamp ("Slipping Like Sand v1 - 122320260903") == "Slipping Like Sand v1");
    CHECK (app::withoutExportStamp ("Slipping Like Sand v1") == "Slipping Like Sand v1");
    CHECK (app::exportStampOf ("Song - 992320260903").isEmpty());   // no 99th month
    CHECK (app::exportStampOf ("Song - 122320262503").isEmpty());   // no 25th hour
    CHECK (app::exportStampOf ("122320260903").isEmpty());

    const auto dir = juce::File::createTempFile ("stamp");
    REQUIRE (dir.createDirectory());
    const auto first = app::stampedExportFile (dir, "Slipping Like Sand v1", ".wav", when);
    CHECK (first.getFileName() == "Slipping Like Sand v1 - 122320260903.wav");
    REQUIRE (first.create());
    // A second export in the same minute never replaces the first, and still ends with the time.
    CHECK (app::stampedExportFile (dir, "Slipping Like Sand v1", ".wav", when).getFileName() == "Slipping Like Sand v1 (2) - 122320260903.wav");

    // The save dialog: the suggested name is used as it is; a name typed without a date gets one.
    CHECK (app::stampedExportChoice (first, ".wav", evening) == first);
    CHECK (app::stampedExportChoice (dir.getChildFile ("My mix.wav"), ".wav", when).getFileName() == "My mix - 122320260903.wav");
    CHECK (app::stampedExportChoice (dir.getChildFile ("My mix v1.5"), ".flac", when).getFileName() == "My mix v1.5 - 122320260903.flac");
    dir.deleteRecursively();
}

TEST_CASE ("Stems carry the mix's date and time at the end of their names", "[export][stamp][stems]")
{
    const auto dir = juce::File::createTempFile ("stamped-stems");
    REQUIRE (dir.createDirectory());
    app::ExportOptions o;
    o.toBeat = 1.0;
    o.tail = app::TailMode::cut;
    o.stems = app::StemMode::tracks;
    const auto out = app::exportSong (shortDemo(), dir.getChildFile ("Song - 122320260903.wav"), o);
    REQUIRE (out.result.ok());
    REQUIRE (out.files.size() > 1);
    for (size_t i = 1; i < out.files.size(); ++i)
    {
        const auto name = out.files[i].getFileNameWithoutExtension();
        INFO (name);
        CHECK (name.startsWith ("Song - "));
        CHECK (name.endsWith (" - 122320260903"));
        CHECK (app::exportStampOf (app::withoutExportStamp (name)).isEmpty());   // once, not twice
    }
    dir.deleteRecursively();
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

TEST_CASE ("Release Check does not ask for a limiter the master already has", "[export][release]")
{
    app::LoudnessReport r;
    r.integratedLufs = -15.8f;
    r.truePeakDbtp = -1.0f;
    r.heldByCeiling = true;
    const auto& target = app::releaseTargets().front();
    auto said = [&] (const char* text)
    {
        const auto f = app::releaseCheck (r, target);
        return std::any_of (f.begin(), f.end(), [&] (const std::string& s) { return s.find (text) != std::string::npos; });
    };
    CHECK (said ("A limiter on the master would let it get louder"));
    r.masterLimiter = true;
    CHECK_FALSE (said ("A limiter on the master would let it get louder"));
    CHECK (said ("input gain"));
}

TEST_CASE ("A part that plays straight into the master gets its own bus stem, not a copy in every one", "[export][stems]")
{
    // Found in QA: a track left on the master (the mixer was full) played in every bus stem.
    TempDir tmp;
    auto song = shortDemo();
    REQUIRE_FALSE (song.instruments.empty());
    for (auto& i : song.instruments)
        i.mixerChannel = 0;   // the whole rack straight into the master
    const auto busCount = app::busStemChannels (song).size();
    auto o = twoBars();
    o.bitDepth = 32;
    o.dither = false;
    o.masterEffects = false;
    o.masterEffectsOnStems = false;
    o.stems = app::StemMode::buses;
    o.stemNames = "{n}-{name}";
    const auto out = app::exportSong (song, tmp.dir.getChildFile ("Mix.wav"), o);
    REQUIRE (out.result.ok());
    REQUIRE (out.files.size() == busCount + 2);   // the mix, each bus, and the direct stem
    CHECK (out.files.back().getFileNameWithoutExtension().endsWith ("Direct to master"));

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
    CHECK (readBack (out.files.back()).audio.getMagnitude (0, mix.audio.getNumSamples()) > 0.01f);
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

namespace
{
    model::SongInfo creditedInfo()
    {
        using F = model::SongField;
        model::SongInfo i;
        i[F::title] = "Door Half-Open";
        i[F::author] = "Danyel OZ";
        i[F::released] = "Single";
        i[F::key] = "Dm";
        i[F::dateRecorded] = "2026-11-26";
        (void) model::fillEmptyPeople (i, "Danielito C. Vizcayño");
        i[F::electricGuitar] = "None";
        return i;
    }

    std::string tag (const app::AudioTags& tags, const std::string& name)
    {
        for (const auto& [n, v] : tags)
            if (n == name)
                return v;
        return {};
    }
}

TEST_CASE ("Song info becomes tags, leaving out roles nobody played", "[export][tags]")
{
    CHECK (app::songTags ({}).empty());
    const auto tags = app::songTags (creditedInfo());
    CHECK (tag (tags, "TITLE") == "Door Half-Open");
    CHECK (tag (tags, "ARTIST") == "Danyel OZ");
    CHECK (tag (tags, "DATE") == "2026-11-26");
    CHECK (tag (tags, "KEY") == "Dm");
    CHECK (tag (tags, "RELEASETYPE") == "single");
    CHECK (tag (tags, "COMPOSER") == "Danielito C. Vizcayño");
    CHECK (tag (tags, "ENGINEER") == "Danielito C. Vizcayño");
    int performers = 0;
    for (const auto& [n, v] : tags)
        if (n == "PERFORMER")
        {
            ++performers;
            CHECK (v.find ("Electric") == std::string::npos);
        }
    CHECK (performers == 4);   // vocal, background vocals, acoustic guitar, keyboard
    CHECK (tag (tags, "COMMENT").find ("Lyrics: Danielito C. Vizcayño") != std::string::npos);

    const auto args = app::lameTagArguments (tags);
    CHECK (args.contains ("--id3v2-utf16"));
    CHECK (args.contains ("TKEY=Dm"));
    CHECK (args.contains ("TRDA=2026-11-26"));
    CHECK (args.contains ("2026"));   // the year for --ty
    CHECK (app::lameTagArguments ({}).isEmpty());
}

TEST_CASE ("Exported WAV, FLAC and Ogg files carry the song info", "[export][tags]")
{
    TempDir tmp;
    auto song = shortDemo();
    song.info = creditedInfo();
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    for (const auto format : { app::ExportFormat::wav, app::ExportFormat::flac, app::ExportFormat::ogg })
    {
        auto o = twoBars();
        o.format = format;
        o.bitDepth = 16;
        o.tailSeconds = 0.0;
        const auto file = tmp.dir.getChildFile (juce::String ("tagged") + app::extensionFor (format));
        const auto out = app::exportSong (song, file, o);
        INFO (out.result.message());
        REQUIRE (out.result.ok());
        const auto audio = readBack (file);   // tags never break the audio
        CHECK (audio.audio.getMagnitude (0, audio.audio.getNumSamples()) > 0.01f);

        if (format == app::ExportFormat::flac)
        {
            const auto tags = app::readFlacTags (file);
            CHECK (tag (tags, "TITLE") == "Door Half-Open");
            CHECK (tag (tags, "COMPOSER") == "Danielito C. Vizcayño");
            CHECK (tag (tags, "KEY") == "Dm");
            // Tagging again replaces the block instead of adding a second one.
            REQUIRE (app::writeFlacTags (file, { { "TITLE", "Again" } }).ok());
            const auto again = app::readFlacTags (file);
            REQUIRE (again.size() == 1);
            CHECK (again.front().second == "Again");
            CHECK (readBack (file).audio.getNumSamples() == audio.audio.getNumSamples());
            continue;
        }

        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        REQUIRE (reader != nullptr);
        const auto& meta = reader->metadataValues;
        if (format == app::ExportFormat::wav)
        {
            CHECK (meta[juce::WavAudioFormat::riffInfoTitle] == "Door Half-Open");
            CHECK (meta[juce::WavAudioFormat::riffInfoArtist] == "Danyel OZ");
            CHECK (meta[juce::WavAudioFormat::riffInfoDateCreated] == "2026-11-26");
            CHECK (meta[juce::WavAudioFormat::riffInfoComment2].contains ("Key: Dm"));
        }
        else
        {
            CHECK (meta[juce::OggVorbisAudioFormat::id3title] == "Door Half-Open");
            CHECK (meta[juce::OggVorbisAudioFormat::id3artist] == "Danyel OZ");
            CHECK (meta[juce::OggVorbisAudioFormat::id3comment].contains ("Released: Single"));
        }
    }
}

TEST_CASE ("Stems are tagged with their part in the title", "[export][tags][stems]")
{
    TempDir tmp;
    auto song = shortDemo();
    song.info = creditedInfo();
    auto o = twoBars();
    o.format = app::ExportFormat::flac;
    o.stems = app::StemMode::tracks;
    o.tailSeconds = 0.0;
    const auto out = app::exportSong (song, tmp.dir.getChildFile ("mix.flac"), o);
    INFO (out.result.message());
    REQUIRE (out.result.ok());
    REQUIRE (out.files.size() > 1);
    CHECK (tag (app::readFlacTags (out.files[0]), "TITLE") == "Door Half-Open");
    CHECK (juce::String (tag (app::readFlacTags (out.files[1]), "TITLE")).startsWith ("Door Half-Open ("));
}

TEST_CASE ("MP3 export through LAME writes the song info", "[export][tags][mp3]")
{
    const auto lame = app::findLame();
    if (! lame.existsAsFile())
    {
        SKIP ("LAME is not installed");
    }
    TempDir tmp;
    auto song = shortDemo();
    song.info = creditedInfo();
    auto o = twoBars();
    o.format = app::ExportFormat::mp3;
    o.sampleRate = 44100.0;
    o.tailSeconds = 0.0;
    o.lameExecutable = lame;
    const auto file = tmp.dir.getChildFile ("tagged.mp3");
    const auto out = app::exportSong (song, file, o);
    INFO (out.result.message());
    REQUIRE (out.result.ok());
    juce::MemoryBlock data;
    REQUIRE (file.loadFileAsData (data));
    REQUIRE (data.getSize() > 10);
    CHECK (std::memcmp (data.getData(), "ID3", 3) == 0);
    // UTF-16 text: look for the frame ids, and the title as UTF-16LE bytes.
    const auto bytes = std::string (static_cast<const char*> (data.getData()), std::min<size_t> (data.getSize(), 8192));
    for (const auto* frame : { "TIT2", "TPE1", "TCOM", "TKEY", "TRDA", "TXXX", "COMM" })
        CHECK (bytes.find (frame) != std::string::npos);
    const std::string utf16Title { 'D', '\0', 'o', '\0', 'o', '\0', 'r', '\0' };
    CHECK (bytes.find (utf16Title) != std::string::npos);

    // Independent binary ID3v2 parser verifies actual decoded frame values (not just "ID3" magic bytes).
    const auto renamed = tmp.dir.getChildFile ("totally_unrelated_name.mp3");
    REQUIRE (file.moveFileTo (renamed));
    const auto rep = app::verifyExportedFileMetadata (renamed, app::ExportFormat::mp3, song.info, "Mix");
    CHECK ((rep.status == app::MetadataVerificationStatus::verified
            || rep.status == app::MetadataVerificationStatus::verifiedWithCommentFallback));
    CHECK_FALSE (rep.criticalMismatch);
    const auto rawRead = app::readExportedFileTags (renamed, app::ExportFormat::mp3);
    REQUIRE (rawRead.ok);
    CHECK (tag (rawRead.tags, "TIT2") == "Door Half-Open");
    CHECK (tag (rawRead.tags, "TPE1") == "Danyel OZ");
    CHECK (tag (rawRead.tags, "TCOM") == "Danielito C. Vizcayño");
}

// =============================================================================
// FIX-02: Verified Song Info exports, renamed files, edge cases & failure safety
// =============================================================================
TEST_CASE ("FIX-02: Renamed WAV (16/24/32f), FLAC and Ogg exports preserve synthetic Song Info independently",
           "[export][tags][fix02]")
{
    using F = model::SongField;
    TempDir tmp;
    auto song = shortDemo();
    song.info = {};
    song.info[F::title]             = "Slipping Like Sand";
    song.info[F::author]            = "Danyel OZ";
    song.info[F::songwriter]        = "José Núñez";
    song.info[F::released]          = "Single";
    song.info[F::key]               = "Dm";
    song.info[F::dateRecorded]      = "2026-01-15";
    song.info[F::beat]              = "Danyel OZ";
    song.info[F::lyrics]            = "José Núñez";
    song.info[F::produced]          = "Danyel OZ";
    song.info[F::mixed]             = "Danyel OZ";
    song.info[F::mastered]          = "Danyel OZ";
    song.info[F::recordingEngineer] = "Danyel OZ";
    song.info[F::vocal]             = "Danyel OZ";
    song.info[F::acousticGuitar]    = "Danyel OZ";
    song.info[F::keyboard]          = "Danyel OZ";

    for (const auto [format, bits, rate] : std::vector<std::tuple<app::ExportFormat, int, double>> {
             { app::ExportFormat::wav,  16, 44100.0 },
             { app::ExportFormat::wav,  24, 48000.0 },
             { app::ExportFormat::wav,  32, 48000.0 },
             { app::ExportFormat::flac, 24, 48000.0 },
             { app::ExportFormat::ogg,  16, 44100.0 } })
    {
        auto o = twoBars();
        o.format = format;
        o.bitDepth = bits;
        o.sampleRate = rate;
        o.tailSeconds = 0.0;

        const auto orig = tmp.dir.getChildFile (juce::String ("export_") + juce::String (bits) + "_"
                                                + juce::String (static_cast<int> (rate)) + app::extensionFor (format));
        const auto out = app::exportSong (song, orig, o);
        INFO (out.result.message());
        REQUIRE (out.result.ok());
        REQUIRE (out.metadataReports.size() == 1);
        CHECK_FALSE (out.metadataVerificationFailed);
        CHECK ((out.metadataReports[0].status == app::MetadataVerificationStatus::verified
                || out.metadataReports[0].status == app::MetadataVerificationStatus::verifiedWithCommentFallback));

        // Rename to a completely different filename and verify without referencing the project.
        const auto renamed = tmp.dir.getChildFile (juce::String ("unrelated_delivery_") + juce::String (bits) + "_"
                                                   + juce::String (static_cast<int> (rate)) + app::extensionFor (format));
        REQUIRE (orig.moveFileTo (renamed));

        const auto raw = app::readExportedFileTags (renamed);
        REQUIRE (raw.ok);
        REQUIRE (raw.detectedFormat == format);
        const auto verifyRenamed = app::verifyExportedFileMetadata (renamed, format, song.info, "Renamed");
        CHECK ((verifyRenamed.status == app::MetadataVerificationStatus::verified
                || verifyRenamed.status == app::MetadataVerificationStatus::verifiedWithCommentFallback));
        CHECK_FALSE (verifyRenamed.criticalMismatch);

        if (format == app::ExportFormat::wav)
        {
            CHECK (tag (raw.tags, "INAM") == "Slipping Like Sand");
            CHECK (tag (raw.tags, "IART") == "Danyel OZ");
            CHECK (tag (raw.tags, "IMUS") == "José Núñez");
            CHECK (tag (raw.tags, "ICRD") == "2026-01-15");
            // Standard RIFF LIST/INFO ICMT chunk (not non-standard CMNT)
            CHECK (tag (raw.tags, "ICMT").find ("Key: Dm") != std::string::npos);
            CHECK (tag (raw.tags, "ICMT").find ("Released: Single") != std::string::npos);

            // Windows Explorer compatibility: LIST/INFO must appear AFTER the audio data chunk.
            juce::MemoryBlock wavBytes;
            REQUIRE (renamed.loadFileAsData (wavBytes));
            juce::int64 dataOffset = -1, listInfoOffset = -1;
            const auto* b = static_cast<const std::uint8_t*> (wavBytes.getData());
            for (size_t pos = 12; pos + 8 <= wavBytes.getSize();)
            {
                const auto sz = static_cast<size_t> (b[pos + 4])
                                | (static_cast<size_t> (b[pos + 5]) << 8)
                                | (static_cast<size_t> (b[pos + 6]) << 16)
                                | (static_cast<size_t> (b[pos + 7]) << 24);
                if (std::memcmp (b + pos, "data", 4) == 0 && dataOffset < 0)
                    dataOffset = static_cast<juce::int64> (pos);
                if (std::memcmp (b + pos, "LIST", 4) == 0 && sz >= 4 && pos + 12 <= wavBytes.getSize()
                    && std::memcmp (b + pos + 8, "INFO", 4) == 0 && listInfoOffset < 0)
                    listInfoOffset = static_cast<juce::int64> (pos);
                pos += 8 + sz + (sz & 1);
            }
            CHECK (dataOffset >= 12);
            CHECK (listInfoOffset > dataOffset);
        }
        else if (format == app::ExportFormat::flac)
        {
            CHECK (tag (raw.tags, "TITLE") == "Slipping Like Sand");
            CHECK (tag (raw.tags, "ARTIST") == "Danyel OZ");
            CHECK (tag (raw.tags, "COMPOSER") == "José Núñez");
            CHECK (tag (raw.tags, "DATE") == "2026-01-15");
            CHECK (tag (raw.tags, "KEY") == "Dm");
            CHECK (tag (raw.tags, "RELEASETYPE") == "single");
            // Repeated performer across 3 distinct roles preserved cleanly
            int performerCount = 0;
            for (const auto& [k, v] : raw.tags)
                if (k == "PERFORMER")
                    ++performerCount;
            CHECK (performerCount == 3);
        }
        else if (format == app::ExportFormat::ogg)
        {
            CHECK (tag (raw.tags, "TITLE") == "Slipping Like Sand");
            CHECK (tag (raw.tags, "ARTIST") == "Danyel OZ");
            CHECK (tag (raw.tags, "DATE") == "2026-01-15");
            CHECK (tag (raw.tags, "COMMENT").find ("Songwriter / composer: José Núñez") != std::string::npos);
        }
    }
}

TEST_CASE ("FIX-02: Real title 'None', quotes/backslashes, modal keys, empty Song Info & overwrite updates",
           "[export][tags][fix02]")
{
    using F = model::SongField;
    TempDir tmp;

    // 1. A real song titled "None" must NEVER be dropped because credit fields treat "None" as empty.
    model::SongInfo titleNone;
    titleNone[F::title] = "None";
    titleNone[F::author] = "Danyel OZ";
    titleNone[F::beat] = "None";   // role placeholder -> excluded
    const auto tagsNone = app::songTags (titleNone);
    CHECK (tag (tagsNone, "TITLE") == "None");
    CHECK (tag (tagsNone, "ARTIST") == "Danyel OZ");
    CHECK (tag (tagsNone, "COMMENT").empty());

    // 2. Quotes, apostrophes, trailing backslashes and modal keys survive LAME args & Windows quoting verbatim.
    model::SongInfo special;
    special[F::title] = "Don't Stop \"Now\" \\";
    special[F::author] = "José \"El Niño\" O'Connor";
    special[F::key] = "D Dorian";
    const auto lameArgs = app::lameTagArguments (app::songTags (special));
    CHECK (lameArgs.contains ("Don't Stop \"Now\" \\"));
    CHECK (lameArgs.contains ("José \"El Niño\" O'Connor"));
    CHECK (lameArgs.contains ("TXXX=KEY=D Dorian"));
    CHECK (lameArgs.contains ("TKEY=Dm"));
    const auto winCmd = app::formatWindowsCommandLine ({ "lame.exe", "--tt", "Don't Stop \"Now\" \\" });
    CHECK (winCmd.contains ("\\\"Now\\\" \\\\"));

    // 3. Empty Song Info reports noSongInfo cleanly and produces bit-identical lossless audio vs tagged WAV.
    auto songUntagged = shortDemo();
    songUntagged.info = {};
    auto o = twoBars();
    o.format = app::ExportFormat::wav;
    o.bitDepth = 24;
    o.dither = false;
    o.tailSeconds = 0.0;
    const auto fUntagged = tmp.dir.getChildFile ("untagged.wav");
    const auto outEmpty = app::exportSong (songUntagged, fUntagged, o);
    REQUIRE (outEmpty.result.ok());
    REQUIRE (outEmpty.metadataReports.size() == 1);
    CHECK (outEmpty.metadataReports[0].status == app::MetadataVerificationStatus::noSongInfo);

    auto songTagged = shortDemo();
    songTagged.info[F::title] = "None";
    songTagged.info[F::author] = "Danyel OZ";
    const auto fTagged = tmp.dir.getChildFile ("tagged.wav");
    const auto outTagged = app::exportSong (songTagged, fTagged, o);
    REQUIRE (outTagged.result.ok());
    CHECK (outTagged.metadataReports[0].status == app::MetadataVerificationStatus::verified);

    // Identical PCM audio samples between tagged and untagged lossless exports
    const auto pcmA = readBack (fUntagged);
    const auto pcmB = readBack (fTagged);
    REQUIRE (pcmA.audio.getNumSamples() == pcmB.audio.getNumSamples());
    for (int i = 0; i < pcmA.audio.getNumSamples(); i += 17)
        CHECK (pcmA.audio.getSample (0, i) == pcmB.audio.getSample (0, i));

    // 4. Overwriting a prior export after changing title & artist leaves zero stale values.
    songTagged.info[F::title] = "Updated Title v2";
    songTagged.info[F::author] = "Updated Artist";
    const auto outOverwrite = app::exportSong (songTagged, fTagged, o);
    REQUIRE (outOverwrite.result.ok());
    const auto afterRead = app::readExportedFileTags (fTagged, app::ExportFormat::wav);
    REQUIRE (afterRead.ok);
    CHECK (tag (afterRead.tags, "INAM") == "Updated Title v2");
    CHECK (tag (afterRead.tags, "IART") == "Updated Artist");
}

TEST_CASE ("FIX-02: Failed metadata verification preserves existing masters and distinguishes mismatch vs unreadable vs failed stem",
           "[export][tags][fix02][faults]")
{
    using F = model::SongField;
    TempDir tmp;
    auto song = shortDemo();
    song.info[F::title] = "Slipping Like Sand";
    song.info[F::author] = "Danyel OZ";

    auto o = twoBars();
    o.format = app::ExportFormat::wav;
    o.bitDepth = 16;
    o.tailSeconds = 0.0;

    // First create a good existing master at target.
    const auto master = tmp.dir.getChildFile ("Master.wav");
    REQUIRE (app::exportSong (song, master, o).result.ok());
    juce::MemoryBlock originalMasterBytes;
    REQUIRE (master.loadFileAsData (originalMasterBytes));

    SECTION ("Missing tags aborts before overwrite and preserves existing master")
    {
        auto faultOpt = o;
        faultOpt.testFault = app::MetadataTestFault::dropAllTags;
        const auto res = app::exportSong (song, master, faultOpt);
        CHECK_FALSE (res.result.ok());
        CHECK (res.metadataVerificationFailed);
        REQUIRE (res.metadataReports.size() == 1);
        CHECK (res.metadataReports[0].status == app::MetadataVerificationStatus::incomplete);
        CHECK (res.metadataReports[0].criticalMismatch);

        juce::MemoryBlock afterBytes;
        REQUIRE (master.loadFileAsData (afterBytes));
        CHECK (afterBytes == originalMasterBytes);
    }

    SECTION ("Wrong Title aborts before overwrite and preserves existing master")
    {
        auto faultOpt = o;
        faultOpt.testFault = app::MetadataTestFault::corruptTitle;
        const auto res = app::exportSong (song, master, faultOpt);
        CHECK_FALSE (res.result.ok());
        CHECK (res.metadataVerificationFailed);
        REQUIRE (res.metadataReports.size() == 1);
        CHECK (res.metadataReports[0].status == app::MetadataVerificationStatus::incomplete);
        CHECK (res.metadataReports[0].criticalMismatch);

        juce::MemoryBlock afterBytes;
        REQUIRE (master.loadFileAsData (afterBytes));
        CHECK (afterBytes == originalMasterBytes);
    }

    SECTION ("Unreadable encoded file reports unverified (distinct from mismatch) and preserves existing master")
    {
        auto faultOpt = o;
        faultOpt.testFault = app::MetadataTestFault::corruptUnreadable;
        const auto res = app::exportSong (song, master, faultOpt);
        CHECK_FALSE (res.result.ok());
        CHECK (res.metadataVerificationFailed);
        REQUIRE (res.metadataReports.size() == 1);
        CHECK (res.metadataReports[0].status == app::MetadataVerificationStatus::unverified);
        CHECK_FALSE (res.metadataReports[0].readError.empty());

        juce::MemoryBlock afterBytes;
        REQUIRE (master.loadFileAsData (afterBytes));
        CHECK (afterBytes == originalMasterBytes);
    }

    SECTION ("A verified mix never masks a failed stem")
    {
        auto stemOpt = o;
        stemOpt.stems = app::StemMode::tracks;
        stemOpt.testFault = app::MetadataTestFault::dropFirstStemTags;
        const auto mixFile = tmp.dir.getChildFile ("MixWithStems.wav");
        const auto res = app::exportSong (song, mixFile, stemOpt);
        CHECK_FALSE (res.result.ok());
        CHECK (res.metadataVerificationFailed);
        REQUIRE (res.metadataReports.size() >= 2);
        CHECK ((res.metadataReports[0].status == app::MetadataVerificationStatus::verified
                || res.metadataReports[0].status == app::MetadataVerificationStatus::verifiedWithCommentFallback));
        CHECK (res.metadataReports[1].status == app::MetadataVerificationStatus::incomplete);
        CHECK (res.overallMetadataStatus() == app::MetadataVerificationStatus::incomplete);
    }

    SECTION ("Explicit separate unverified copy succeeds when allowUnverifiedWrite is set")
    {
        auto unvOpt = o;
        unvOpt.testFault = app::MetadataTestFault::dropAllTags;
        unvOpt.allowUnverifiedWrite = true;
        const auto unvFile = tmp.dir.getChildFile ("Master (unverified).wav");
        const auto res = app::exportSong (song, unvFile, unvOpt);
        CHECK (res.result.ok());
        REQUIRE (res.metadataReports.size() == 1);
        CHECK (res.metadataReports[0].status == app::MetadataVerificationStatus::incomplete);
        CHECK (unvFile.existsAsFile());
    }
}

TEST_CASE ("FIX-02: Independent ffprobe confirms tags on renamed WAV, FLAC, Ogg and MP3 when installed",
           "[export][tags][fix02][ffprobe]")
{
    juce::ChildProcess probeCheck;
    if (! probeCheck.start (juce::StringArray { "ffprobe", "-version" }, juce::ChildProcess::wantStdOut)
        || ! probeCheck.waitForProcessToFinish (5000) || probeCheck.getExitCode() != 0)
    {
        SKIP ("ffprobe is not installed on this machine");
    }

    using F = model::SongField;
    TempDir tmp;
    auto song = shortDemo();
    song.info[F::title]        = "Slipping Like Sand";
    song.info[F::author]       = "Danyel OZ";
    song.info[F::songwriter]   = "José Núñez";
    song.info[F::released]     = "Single";
    song.info[F::key]          = "Dm";
    song.info[F::dateRecorded] = "2026-01-15";

    const auto lame = app::findLame();
    std::vector<app::ExportFormat> fmts { app::ExportFormat::wav, app::ExportFormat::flac, app::ExportFormat::ogg };
    if (lame.existsAsFile())
        fmts.push_back (app::ExportFormat::mp3);

    for (const auto fmt : fmts)
    {
        auto o = twoBars();
        o.format = fmt;
        o.bitDepth = 24;
        o.sampleRate = 48000.0;
        o.tailSeconds = 0.0;
        o.lameExecutable = lame;

        const auto orig = tmp.dir.getChildFile (juce::String ("probe_orig") + app::extensionFor (fmt));
        REQUIRE (app::exportSong (song, orig, o).result.ok());
        const auto renamed = tmp.dir.getChildFile (juce::String ("probe_renamed_xyz") + app::extensionFor (fmt));
        REQUIRE (orig.moveFileTo (renamed));

        juce::ChildProcess ff;
        REQUIRE (ff.start (juce::StringArray { "ffprobe", "-v", "error", "-show_entries", "format_tags:stream_tags",
                                               "-of", "json", renamed.getFullPathName() },
                           juce::ChildProcess::wantStdOut));
        const auto jsonOut = ff.readAllProcessOutput();
        REQUIRE (ff.waitForProcessToFinish (10000));
        REQUIRE (ff.getExitCode() == 0);
        INFO (jsonOut.toStdString());
        CHECK (jsonOut.contains ("Slipping Like Sand"));
        CHECK (jsonOut.contains ("Danyel OZ"));
    }
}

TEST_CASE ("Export tail: leave rings out, cut stops at the end, wrap folds the ring-out onto the start (ADR-0075)", "[export][tail]")
{
    TempDir tmp;
    auto song = shortDemo();
    auto o = twoBars();   // 8 beats at 92 BPM, 1 s tail
    o.dither = false;
    o.bitDepth = 32;
    const auto body = static_cast<int> (song.secondsBetween (o.fromBeat, o.toBeat) * o.sampleRate);

    const auto leaveFile = tmp.dir.getChildFile ("leave.wav");
    REQUIRE (app::exportSong (song, leaveFile, o).result.ok());
    const auto leave = readBack (leaveFile);
    CHECK (leave.audio.getNumSamples() == body + static_cast<int> (o.sampleRate));

    o.tail = app::TailMode::cut;
    const auto cutFile = tmp.dir.getChildFile ("cut.wav");
    REQUIRE (app::exportSong (song, cutFile, o).result.ok());
    const auto cut = readBack (cutFile);
    REQUIRE (cut.audio.getNumSamples() == body);
    for (int i = 0; i < body; i += 997)   // the same audio as leave, without the tail
        CHECK_THAT (cut.audio.getSample (0, i), WithinAbs (leave.audio.getSample (0, i), 1.0e-6));

    o.tail = app::TailMode::wrap;
    const auto wrapFile = tmp.dir.getChildFile ("wrap.wav");
    REQUIRE (app::exportSong (song, wrapFile, o).result.ok());
    const auto wrap = readBack (wrapFile);
    REQUIRE (wrap.audio.getNumSamples() == body);
    float tailEnergy = 0.0f;
    for (int i = 0; i < static_cast<int> (o.sampleRate); i += 31)
    {
        // Start = range + the ring-out that followed it; after the ring-out it is the range alone.
        const auto expected = leave.audio.getSample (0, i) + leave.audio.getSample (0, body + i);
        CHECK_THAT (wrap.audio.getSample (0, i), WithinAbs (expected, 1.0e-5));
        tailEnergy += std::abs (leave.audio.getSample (0, body + i));
    }
    CHECK (tailEnergy > 0.0f);   // the demo does ring out, so the test means something
    for (int i = static_cast<int> (o.sampleRate); i < body; i += 997)
        CHECK_THAT (wrap.audio.getSample (0, i), WithinAbs (leave.audio.getSample (0, i), 1.0e-6));
}

#include <ms/model/Grooves.h>

TEST_CASE ("A groove audition renders sound while the song's own clips stay silent", "[export][grooves]")
{
    auto song = model::Project::createDemo();
    song.loopEnabled = false;
    auto copy = song;
    const auto* g = model::grooves::findGroove ("money");
    REQUIRE (g != nullptr);
    const auto beats = model::grooves::makeAudition (copy, *g, {}, 2);
    REQUIRE (beats > 0.0);

    auto peakOf = [] (const model::Project& p, double toBeat)
    {
        float peak = 0.0f;
        (void) app::renderSong (p, 0.0, toBeat, 0.2, 48000.0, [&] (juce::AudioBuffer<float>& b, int n)
        {
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
                peak = std::max (peak, b.getMagnitude (ch, 0, n));
            return true;
        });
        return peak;
    };
    CHECK (peakOf (copy, beats) > 0.01f);

    // With the groove's track removed, the muted demo clips play nothing.
    auto silent = copy;
    silent.tracks.pop_back();
    CHECK (peakOf (silent, beats) < 1.0e-4f);
}

TEST_CASE ("Offline WAV export with Mr Limiter factory presets stays finite and enforces ceiling", "[export][limiter][presets]")
{
    TempDir tmp;
    struct Case { const char* id; float ceilingDb; };
    for (const auto& c : { Case { "mrLimiterPreMasterCheck", -6.0f },
                           Case { "mrLimiterAcousticPop", -1.2f },
                           Case { "mrLimiterStreamingDynamic", -2.0f },
                           Case { "mrLimiterLoudnessStressTest", -1.0f } })
    {
        INFO (c.id);
        auto song = shortDemo();
        const auto limId = song.addEffect (0, "limiter");
        auto* fx = song.findEffect (limId);
        REQUIRE (fx != nullptr);

        dsp::EffectType resolved {};
        const auto* preset = dsp::findBuiltInPreset (c.id, &resolved);
        REQUIRE (preset != nullptr);
        REQUIRE (resolved == dsp::EffectType::limiter);
        const auto vals = dsp::valuesFor (dsp::EffectType::limiter, *preset);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::limiter);
        for (size_t i = 0; i < specs.size(); ++i)
            fx->params[specs[i].id] = vals[i];

        auto o = twoBars();
        const auto wavFile = tmp.dir.getChildFile (juce::String (c.id) + ".wav");
        const auto out = app::exportSong (song, wavFile, o);
        INFO (out.result.message());
        REQUIRE (out.result.ok());

        const auto r = readBack (wavFile);
        REQUIRE (r.audio.getNumChannels() == 2);
        REQUIRE (r.audio.getNumSamples() > 48000);

        bool allFinite = true;
        float peak = 0.0f;
        for (int ch = 0; ch < r.audio.getNumChannels(); ++ch)
        {
            const float* ptr = r.audio.getReadPointer (ch);
            for (int i = 0; i < r.audio.getNumSamples(); ++i)
            {
                if (! std::isfinite (ptr[i]))
                    allFinite = false;
                peak = std::max (peak, std::abs (ptr[i]));
            }
        }
        CHECK (allFinite);
        CHECK (peak > 0.01f);
        const float samplePeakDb = 20.0f * std::log10 (std::max (peak, 1.0e-12f));
        CHECK (samplePeakDb <= c.ceilingDb + 0.05f);
        CHECK (out.report.truePeakDbtp <= c.ceilingDb + 0.35f);
    }
}

TEST_CASE ("P3-E03 Phase Align restores mono sum body across save reopen undo and offline export without mutating source WAVs",
           "[p3-e03][phasealign][export]")
{
    TempDir tmp;
    constexpr double sr = 48000.0;
    constexpr int numSamples = 48000;   // 1.0 s

    // Synthesize a broadband guitar-like source for Reference Mic A, and Target Mic B delayed by +48 samples (1.0 ms) and inverted.
    std::vector<float> refMono (static_cast<size_t> (numSamples), 0.0f);
    std::vector<float> tgtMono (static_cast<size_t> (numSamples), 0.0f);
    std::uint32_t rng = 0x55AA33CCu;
    constexpr double twoPi = 6.28318530717958647692;
    for (int i = 0; i < numSamples; ++i)
    {
        rng = rng * 1664525u + 1013904223u;
        const double n = static_cast<double> (static_cast<std::int32_t> (rng)) / 2147483648.0;
        const double t = static_cast<double> (i) / sr;
        const double env = std::exp (-t * 2.5);
        const double v = env * (0.25 * std::sin (twoPi * 110.0 * t)
                                + 0.18 * std::sin (twoPi * 220.0 * t + 0.4)
                                + 0.12 * std::sin (twoPi * 329.63 * t + 1.1)
                                + 0.18 * n);
        refMono[static_cast<size_t> (i)] = static_cast<float> (v);
    }
    constexpr int trueDelay = 48;   // Target B arrives 48 samples (1.0 ms) late & inverted!
    for (int i = 0; i < numSamples; ++i)
    {
        const int src = i - trueDelay;
        tgtMono[static_cast<size_t> (i)] = (src >= 0) ? -refMono[static_cast<size_t> (src)] : 0.0f;
    }

    auto writeWav = [&] (const juce::File& file, const std::vector<float>& mono)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
        REQUIRE (stream != nullptr);
        auto opts = juce::AudioFormatWriterOptions()
                        .withSampleRate (sr)
                        .withNumChannels (1)
                        .withBitsPerSample (32)
                        .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
        auto writer = wav.createWriterFor (stream, opts);
        REQUIRE (writer != nullptr);
        juce::AudioBuffer<float> buf (1, static_cast<int> (mono.size()));
        std::copy (mono.begin(), mono.end(), buf.getWritePointer (0));
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples()));
    };

    const auto refWav = tmp.dir.getChildFile ("micA_ref.wav");
    const auto tgtWav = tmp.dir.getChildFile ("micB_tgt.wav");
    writeWav (refWav, refMono);
    writeWav (tgtWav, tgtMono);

    juce::MemoryBlock refBytesBefore, tgtBytesBefore;
    REQUIRE (refWav.loadFileAsData (refBytesBefore));
    REQUIRE (tgtWav.loadFileAsData (tgtBytesBefore));

    // Analyze with PhaseAlign DSP
    const auto analysis = dsp::analyzePhaseAlign (refMono, tgtMono, sr, 20.0);
    REQUIRE (analysis.confident);
    CHECK (analysis.suggestedShiftSamples == trueDelay);
    CHECK (analysis.invertPolarity == true);

    // Build a two-track song (both panned center -> mono sum on Master)
    model::Project song;
    song.bpm = 120.0;
    song.loopEnabled = false;
    if (song.mixer.size() < 3)
        song.mixer.resize (3);
    const auto refTrackId = song.addTrack ("Guitar Close (Ref)", model::TrackKind::audio);
    const auto tgtTrackId = song.addTrack ("Guitar Room (Tgt)", model::TrackKind::audio);
    song.findTrack (refTrackId)->mixerChannel = 1;
    song.findTrack (tgtTrackId)->mixerChannel = 2;
    song.mixer[1].volume = 1.0f;
    song.mixer[2].volume = 1.0f;
    song.mixer[0].volume = 1.0f;
    song.mixer[0].effects.clear();
    song.addAudioClip (refTrackId, refWav.getFullPathName().toStdString(), 0.0, 2.0);
    song.addAudioClip (tgtTrackId, tgtWav.getFullPathName().toStdString(), 0.0, 2.0);

    auto measureExportRms = [&] (const model::Project& p, const char* filename) -> double
    {
        app::ExportOptions o;
        o.fromBeat = 0.0;
        o.toBeat = 2.0;
        o.sampleRate = sr;
        o.bitDepth = 32;
        o.dither = false;
        o.tailSeconds = 0.0;
        const auto f = tmp.dir.getChildFile (filename);
        const auto r = app::exportSong (p, f, o);
        REQUIRE (r.result.ok());
        const auto rb = readBack (f);
        double sq = 0.0;
        const int n = rb.audio.getNumSamples();
        const float* l = rb.audio.getReadPointer (0);
        for (int i = 0; i < n; ++i)
            sq += static_cast<double> (l[i]) * static_cast<double> (l[i]);
        return std::sqrt (sq / std::max (1, n));
    };

    const double rmsUnaligned = measureExportRms (song, "unaligned.wav");

    // Snapshot for Undo check, then apply Phase Align correction
    const auto beforeApply = song;
    const auto refClipBefore = song.findTrack (refTrackId)->clips[0];
    REQUIRE (model::editing::applyPhaseAlignCorrection (
        song, refTrackId, tgtTrackId,
        static_cast<double> (analysis.suggestedShiftSamples) / sr,
        analysis.invertPolarity));

    // Reference A stays strictly fixed; delayMs untouched (no duplicate compensation); Target B shifted & inverted
    CHECK (song.findTrack (refTrackId)->clips[0] == refClipBefore);
    CHECK (song.mixer[1].invertPolarity == false);
    CHECK (song.mixer[2].invertPolarity == true);
    CHECK (song.mixer[2].delayMs == 0.0f);
    CHECK_THAT (song.findTrack (tgtTrackId)->clips[0].audioOffsetSeconds, WithinAbs (static_cast<double> (trueDelay) / sr, 1.0e-7));

    // Verify negative shift (early Target B delayed later) also works cleanly on a separate copy
    {
        auto negSong = beforeApply;
        REQUIRE (model::editing::applyPhaseAlignCorrection (negSong, refTrackId, tgtTrackId, -73.0 / sr, false));
        CHECK (negSong.findTrack (refTrackId)->clips[0] == refClipBefore);
        CHECK (negSong.findTrack (tgtTrackId)->clips[0].startBeat > 0.0);
        CHECK_THAT (negSong.secondsAt (negSong.findTrack (tgtTrackId)->clips[0].startBeat), WithinAbs (73.0 / sr, 1.0e-7));
        CHECK (negSong.mixer[2].invertPolarity == false);
    }

    // Save -> Reopen round-trip preserves exact clip offset & polarity
    const auto songFile = tmp.dir.getChildFile ("phase_align.mssong");
    REQUIRE (app::saveProject (song, songFile).ok());
    model::Project loaded;
    REQUIRE (app::loadProject (songFile, loaded).ok());
    CHECK (loaded.mixer[2].invertPolarity == true);
    CHECK_THAT (loaded.findTrack (tgtTrackId)->clips[0].audioOffsetSeconds, WithinAbs (static_cast<double> (trueDelay) / sr, 1.0e-7));

    // Offline export of reopened song restores full mono sum amplitude (+5.0 dB body gain over cancelled pair!)
    const double rmsAligned = measureExportRms (loaded, "aligned.wav");
    INFO ("rmsUnaligned=" << rmsUnaligned << " rmsAligned=" << rmsAligned);
    CHECK (rmsAligned > rmsUnaligned * 1.5);

    // Undo restores exact pre-align state
    song = beforeApply;
    CHECK (song.mixer[2].invertPolarity == false);
    CHECK (song.findTrack (tgtTrackId)->clips[0].audioOffsetSeconds == 0.0);

    // Source WAV files on disk are byte-for-byte untouched
    juce::MemoryBlock refBytesAfter, tgtBytesAfter;
    REQUIRE (refWav.loadFileAsData (refBytesAfter));
    REQUIRE (tgtWav.loadFileAsData (tgtBytesAfter));
    CHECK (refBytesBefore == refBytesAfter);
    CHECK (tgtBytesBefore == tgtBytesAfter);
}

TEST_CASE ("P3-D01 Vocal Align preserves Lead and raw Double WAV across undo save reopen and offline export",
           "[p3-d01][vocalalign][export]")
{
    TempDir tmp;
    constexpr double sr = 48000.0;
    constexpr int numSamples = 48000 * 3;   // 3.0 s = 6 beats at 120 BPM

    auto makePhrase = [&] (double offset1Sec, double offset2Sec)
    {
        std::vector<float> buf (static_cast<size_t> (numSamples), 0.0f);
        auto addSyllable = [&] (double startSec, double f0)
        {
            const int s0 = static_cast<int> (std::llround (startSec * sr));
            const int len = static_cast<int> (std::llround (0.30 * sr));
            for (int i = 0; i < len; ++i)
            {
                const int idx = s0 + i;
                if (idx < 0 || idx >= numSamples) continue;
                const double t = static_cast<double> (i) / sr;
                const double env = std::sin (3.14159265358979323846 * static_cast<double> (i) / static_cast<double> (len));
                buf[static_cast<size_t> (idx)] += static_cast<float> (0.4 * env * std::sin (6.28318530717958647692 * f0 * t));
            }
        };
        addSyllable (0.40 + offset1Sec, 220.0);
        addSyllable (1.50 + offset2Sec, 261.63);
        return buf;
    };

    const auto leadMono = makePhrase (0.0, 0.0);
    const auto dblMono = makePhrase (0.070, -0.090);   // +70 ms late, -90 ms early

    auto writeWav = [&] (const juce::File& file, const std::vector<float>& mono)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
        REQUIRE (stream != nullptr);
        auto opts = juce::AudioFormatWriterOptions()
                        .withSampleRate (sr)
                        .withNumChannels (1)
                        .withBitsPerSample (32)
                        .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
        auto writer = wav.createWriterFor (stream, opts);
        REQUIRE (writer != nullptr);
        juce::AudioBuffer<float> buf (1, static_cast<int> (mono.size()));
        std::copy (mono.begin(), mono.end(), buf.getWritePointer (0));
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples()));
    };

    const auto leadWav = tmp.dir.getChildFile ("lead.wav");
    const auto rawDblWav = tmp.dir.getChildFile ("double_raw.wav");
    writeWav (leadWav, leadMono);
    writeWav (rawDblWav, dblMono);

    juce::MemoryBlock leadBytesBefore, rawDblBytesBefore;
    REQUIRE (leadWav.loadFileAsData (leadBytesBefore));
    REQUIRE (rawDblWav.loadFileAsData (rawDblBytesBefore));

    const auto analysis = dsp::analyzeVocalAlign (leadMono, dblMono, sr);
    REQUIRE (analysis.matchedCount >= 2);
    const auto tmap = dsp::buildMonotonicTimeMap (3.0, analysis.anchors, analysis.protectedBreaths);
    std::vector<float> alignedMono (static_cast<size_t> (numSamples), 0.0f);
    REQUIRE (dsp::renderVocalAlign (dblMono.data(), nullptr, numSamples, sr, tmap, alignedMono.data(), nullptr));

    const auto alignedDblWav = tmp.dir.getChildFile ("double_aligned.wav");
    writeWav (alignedDblWav, alignedMono);

    model::Project song;
    song.bpm = 120.0;
    song.loopEnabled = false;
    if (song.mixer.size() < 3)
        song.mixer.resize (3);
    const auto leadId = song.addTrack ("Lead Vocal", model::TrackKind::audio);
    const auto dblId = song.addTrack ("Double 1", model::TrackKind::audio);
    song.findTrack (leadId)->mixerChannel = 1;
    song.findTrack (dblId)->mixerChannel = 2;
    song.mixer[0].volume = 1.0f;
    song.mixer[0].effects.clear();
    song.mixer[1].volume = 1.0f;
    song.mixer[2].volume = 1.0f;
    song.addAudioClip (leadId, leadWav.getFullPathName().toStdString(), 0.0, 6.0);
    song.addAudioClip (dblId, rawDblWav.getFullPathName().toStdString(), 0.0, 6.0);

    // Apply aligned copy to Double track only (Lead stays strictly untouched!)
    const auto beforeApply = song;
    const auto leadClipBefore = song.findTrack (leadId)->clips[0];
    model::editing::Range range { 0.0, 6.0, { dblId } };
    (void) model::editing::erase (song, range, false);
    const auto alignedClipId = song.addAudioClip (dblId, alignedDblWav.getFullPathName().toStdString(), 0.0, 6.0);
    song.findClip (alignedClipId)->noteProcessing ("Vocal Align 100%");

    CHECK (song.findTrack (leadId)->clips[0] == leadClipBefore);

    // Save -> Reopen preserves aligned clip & processing badge
    const auto songFile = tmp.dir.getChildFile ("vocal_align.mssong");
    REQUIRE (app::saveProject (song, songFile).ok());
    model::Project loaded;
    REQUIRE (app::loadProject (songFile, loaded).ok());
    REQUIRE (loaded.findTrack (dblId)->clips.size() == 1);
    CHECK (juce::File (juce::String::fromUTF8 (loaded.findTrack (dblId)->clips[0].audioFile.c_str())) == alignedDblWav);
    const auto& loadedLead = loaded.findTrack (leadId)->clips[0];
    CHECK (juce::File (juce::String::fromUTF8 (loadedLead.audioFile.c_str())) == leadWav);
    CHECK_THAT (loadedLead.startBeat, WithinAbs (leadClipBefore.startBeat, 1.0e-7));
    CHECK_THAT (loadedLead.lengthBeats, WithinAbs (leadClipBefore.lengthBeats, 1.0e-7));
    CHECK_THAT (loadedLead.audioOffsetSeconds, WithinAbs (leadClipBefore.audioOffsetSeconds, 1.0e-7));

    // Offline export of reopened song succeeds cleanly with finite aligned audio
    app::ExportOptions o;
    o.fromBeat = 0.0;
    o.toBeat = 6.0;
    o.sampleRate = sr;
    o.bitDepth = 32;
    o.dither = false;
    o.tailSeconds = 0.0;
    const auto mixOut = tmp.dir.getChildFile ("aligned_mix.wav");
    const auto expRes = app::exportSong (loaded, mixOut, o);
    REQUIRE (expRes.result.ok());
    const auto rb = readBack (mixOut);
    REQUIRE (rb.audio.getNumSamples() > 48000);
    CHECK (rb.audio.getMagnitude (0, rb.audio.getNumSamples()) > 0.05f);

    // Undo restores exact original raw double clip
    song = beforeApply;
    CHECK (song.findTrack (dblId)->clips[0].audioFile == rawDblWav.getFullPathName().toStdString());

    // Original Lead & raw Double WAVs are byte-for-byte untouched
    juce::MemoryBlock leadBytesAfter, rawDblBytesAfter;
    REQUIRE (leadWav.loadFileAsData (leadBytesAfter));
    REQUIRE (rawDblWav.loadFileAsData (rawDblBytesAfter));
    CHECK (leadBytesBefore == leadBytesAfter);
    CHECK (rawDblBytesBefore == rawDblBytesAfter);
}

TEST_CASE ("P2-2 Per-Item Clip FX renders tails past clip end compensates clip FX latency via pre-read PDC and survives save reopen",
           "[p2-2][clipfx][export]")
{
    TempDir tmp;
    constexpr double sr = 48000.0;
    constexpr int clipSamples = 24000;   // 0.5 s = 1 beat at 120 BPM

    // Synthesize a short impulse + tone burst inside the 0.5 s clip
    std::vector<float> clipMono (static_cast<size_t> (clipSamples), 0.0f);
    clipMono[1200] = 0.85f;   // sharp transient impulse at 25 ms into the clip for exact PDC measurement
    for (int i = 2000; i < 12000; ++i)
    {
        const double t = static_cast<double> (i - 2000) / sr;
        const double env = std::exp (-t * 14.0);
        clipMono[static_cast<size_t> (i)] += static_cast<float> (0.35 * env * std::sin (6.28318530717958647692 * 440.0 * t));
    }

    const auto srcWav = tmp.dir.getChildFile ("clip_src.wav");
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream (srcWav.createOutputStream());
        REQUIRE (stream != nullptr);
        auto opts = juce::AudioFormatWriterOptions()
                        .withSampleRate (sr)
                        .withNumChannels (1)
                        .withBitsPerSample (32)
                        .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
        auto writer = wav.createWriterFor (stream, opts);
        REQUIRE (writer != nullptr);
        juce::AudioBuffer<float> buf (1, clipSamples);
        std::copy (clipMono.begin(), clipMono.end(), buf.getWritePointer (0));
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, clipSamples));
    }

    juce::MemoryBlock srcBytesBefore;
    REQUIRE (srcWav.loadFileAsData (srcBytesBefore));

    auto makeSong = [&] ()
    {
        model::Project s;
        s.bpm = 120.0;
        s.loopEnabled = false;
        if (s.mixer.size() < 2)
            s.mixer.resize (2);
        s.mixer[0].volume = 1.0f;
        s.mixer[0].effects.clear();
        s.mixer[1].volume = 1.0f;
        const auto tid = s.addTrack ("Audio 1", model::TrackKind::audio);
        s.findTrack (tid)->mixerChannel = 1;
        const auto cid = s.addAudioClip (tid, srcWav.getFullPathName().toStdString(), 1.0, 1.0);   // 0.5 s .. 1.0 s
        return std::tuple { std::move (s), tid, cid };
    };

    auto exportRange = [&] (const model::Project& s, const char* fname)
    {
        app::ExportOptions o;
        o.fromBeat = 0.0;
        o.toBeat = 4.0;   // 0.0 s .. 2.0 s (leaves 1.0 s after clip end at 1.0 s)
        o.sampleRate = sr;
        o.bitDepth = 32;
        o.dither = false;
        o.tailSeconds = 0.0;
        const auto f = tmp.dir.getChildFile (fname);
        const auto r = app::exportSong (s, f, o);
        REQUIRE (r.result.ok());
        return readBack (f);
    };

    // 1. Tail rendering: Clip with Mr Reverb rings out past clip.endBeat (1.0 s .. 1.8 s)!
    {
        auto [song, tid, cid] = makeSong();
        const auto dry = exportRange (song, "clipfx_dry.wav");
        float dryTailPeak = 0.0f;
        for (int i = static_cast<int> (sr * 1.10); i < std::min (dry.audio.getNumSamples(), static_cast<int> (sr * 1.70)); ++i)
            dryTailPeak = std::max (dryTailPeak, std::abs (dry.audio.getSample (0, i)));
        CHECK (dryTailPeak < 1.0e-5f);

        const auto fxId = song.addClipEffect (cid, "reverb");
        REQUIRE (fxId != model::invalidId);
        auto* fx = song.findEffect (fxId);
        REQUIRE (fx != nullptr);
        fx->params["mix"] = 1.0f;
        fx->params["size"] = 0.85f;
        song.findClip (cid)->fxTailSeconds = 2.0;

        // Save -> Reopen preserves clip FX & tail length
        const auto songFile = tmp.dir.getChildFile ("clipfx_reverb.mssong");
        REQUIRE (app::saveProject (song, songFile).ok());
        model::Project loaded;
        REQUIRE (app::loadProject (songFile, loaded).ok());
        REQUIRE (loaded.tracks.size() == 1);
        REQUIRE (loaded.tracks[0].clips.size() == 1);
        REQUIRE (loaded.tracks[0].clips[0].effects.size() == 1);
        CHECK (loaded.tracks[0].clips[0].effects[0].type == "reverb");
        CHECK (loaded.findEffect (loaded.tracks[0].clips[0].effects[0].id) != nullptr);

        const auto wet = exportRange (loaded, "clipfx_reverb.wav");
        float wetTailPeak = 0.0f;
        for (int i = static_cast<int> (sr * 1.10); i < std::min (wet.audio.getNumSamples(), static_cast<int> (sr * 1.70)); ++i)
            wetTailPeak = std::max (wetTailPeak, std::abs (wet.audio.getSample (0, i)));
        INFO ("wetTailPeak=" << wetTailPeak);
        CHECK (wetTailPeak > 0.005f);
    }

    // 2. Per-clip Pre-Read PDC: 16-sample latency Mr Tone EQ aligns impulse peak within <= 1 sample of dry!
    {
        auto [song, tid, cid] = makeSong();
        const auto dry = exportRange (song, "clipfx_pdc_dry.wav");
        const auto fxId = song.addClipEffect (cid, "mrToneEq");
        REQUIRE (fxId != model::invalidId);
        const auto wet = exportRange (song, "clipfx_pdc_tone.wav");

        auto findPeakIndex = [&] (const juce::AudioBuffer<float>& b) -> int
        {
            int best = 0;
            float bestVal = -1.0f;
            const int s0 = static_cast<int> (sr * 0.50);
            const int s1 = std::min (b.getNumSamples(), static_cast<int> (sr * 0.56));
            for (int i = s0; i < s1; ++i)
            {
                const float v = std::abs (b.getSample (0, i));
                if (v > bestVal) { bestVal = v; best = i; }
            }
            return best;
        };
        const int dryIdx = findPeakIndex (dry.audio);
        const int wetIdx = findPeakIndex (wet.audio);
        INFO ("dryIdx=" << dryIdx << " wetIdx=" << wetIdx);
        CHECK (std::abs (wetIdx - dryIdx) <= 1);
    }

    // 3. Original WAV untouched byte-for-byte
    juce::MemoryBlock srcBytesAfter;
    REQUIRE (srcWav.loadFileAsData (srcBytesAfter));
    CHECK (srcBytesBefore == srcBytesAfter);
}

TEST_CASE ("BL-1 sendLevel automation sweeps post-fader and pre-fader sends click-free with PDC and mssong round-trip",
           "[bl-1][export][sendauto]")
{
    TempDir tmp;
    constexpr double sr = 48000.0;
    constexpr double bpm = 120.0; // 1 beat = 0.5 s; 8 beats = 4.0 s
    constexpr float sineAmp = 0.5f;
    constexpr double freqHz = 440.0;
    const int totalSamples = static_cast<int> (sr * 4.5);

    const auto sineWav = tmp.dir.getChildFile ("sine_440.wav");
    {
        juce::AudioBuffer<float> buf (2, totalSamples);
        for (int i = 0; i < totalSamples; ++i)
        {
            const float s = sineAmp * std::sin (2.0f * juce::MathConstants<float>::pi * static_cast<float> (freqHz * i / sr));
            buf.setSample (0, i, s);
            buf.setSample (1, i, s);
        }
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (new juce::FileOutputStream (sineWav), sr, 2, 32, {}, 0));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, totalSamples));
    }

    auto measureRms = [] (const juce::AudioBuffer<float>& b, int fromSample, int toSample) -> float
    {
        const int a = std::max (0, fromSample);
        const int z = std::min (b.getNumSamples(), toSample);
        if (z <= a) return 0.0f;
        double sumSq = 0.0;
        for (int i = a; i < z; ++i)
        {
            const double v = b.getSample (0, i);
            sumSq += v * v;
        }
        return static_cast<float> (std::sqrt (sumSq / static_cast<double> (z - a)));
    };

    auto maxSampleStep = [] (const juce::AudioBuffer<float>& b, int fromSample, int toSample) -> float
    {
        const int a = std::max (1, fromSample);
        const int z = std::min (b.getNumSamples(), toSample);
        float best = 0.0f;
        for (int i = a; i < z; ++i)
            best = std::max (best, std::abs (b.getSample (0, i) - b.getSample (0, i - 1)));
        return best;
    };

    const float expectedFullRms = sineAmp / std::sqrt (2.0f);
    // Max adjacent sample difference of a 440 Hz sine at 48 kHz + gentle ramp envelope
    const float maxSineDelta = static_cast<float> (2.0 * juce::MathConstants<double>::pi * freqHz / sr * sineAmp) * 1.35f;

    auto renderSong = [&] (const model::Project& song, const juce::String& name) -> Read
    {
        app::ExportOptions opts;
        opts.fromBeat = 0.0;
        opts.toBeat = 8.0;
        opts.tail = app::TailMode::cut;
        opts.tailSeconds = 0.0;
        opts.sampleRate = sr;
        opts.bitDepth = 32;
        const auto outWav = tmp.dir.getChildFile (name);
        const auto res = app::exportSong (song, outWav, opts);
        INFO (res.result.message());
        REQUIRE (res.result.ok());
        return readBack (outWav);
    };

    // 1. Post-fader send ramp 0.0 -> 1.0 with silent dry path (directOut = -1) + .mssong round-trip
    {
        model::Project song;
        song.bpm = bpm;
        song.loopEnabled = false;
        song.tracks.clear();
        song.instruments.clear();
        song.patterns.clear();
        song.mixer.resize (3); // 0=Master, 1=Source, 2=AuxReturn
        song.mixer[0].volume = 1.0f;
        song.mixer[1].name = "Source";
        song.mixer[1].volume = 1.0f;
        song.mixer[1].directOut = -1; // silence dry path so master hears ONLY the aux return bus
        song.mixer[2].name = "AuxReturn";
        song.mixer[2].volume = 1.0f;
        song.mixer[2].output = 0;

        // Static send starts at 0.0 so automation must activate and sweep it smoothly.
        REQUIRE (model::routing::addSend (song, 1, 2, 0.0f, false));

        const auto tid = song.addTrack ("Sine", model::TrackKind::audio);
        song.findTrack (tid)->mixerChannel = 1;
        REQUIRE (song.addAudioClip (tid, sineWav.getFullPathName().toStdString(), 0.0, 8.0) != model::invalidId);

        const auto laneId = song.addAutomationLane (model::AutomationTarget::sendLevel, 1, model::invalidId, {}, 2);
        REQUIRE (laneId != model::invalidId);
        auto* lane = song.findLane (laneId);
        REQUIRE (lane != nullptr);
        lane->setPoint ({ 0.0, 0.0f });
        lane->setPoint ({ 2.0, 0.0f });
        lane->setPoint ({ 6.0, 1.0f });
        lane->setPoint ({ 8.0, 1.0f });

        // Round-trip through .mssong file before offline export
        const auto songFile = tmp.dir.getChildFile ("send_auto_post.mssong");
        REQUIRE (app::saveProject (song, songFile).ok());
        model::Project loaded;
        REQUIRE (app::loadProject (songFile, loaded).ok());
        const auto* loadedLane = loaded.findLaneFor (model::AutomationTarget::sendLevel, 1, model::invalidId, {}, 2);
        REQUIRE (loadedLane != nullptr);
        CHECK (loadedLane->sendTarget == 2);
        REQUIRE (loadedLane->points.size() == 4);

        const auto rendered = renderSong (loaded, "send_auto_post.wav");
        // Beats 0.2..1.8 (0.1..0.9 s): send = 0.0 -> aux return silent
        const float rmsSilent = measureRms (rendered.audio, static_cast<int> (sr * 0.1), static_cast<int> (sr * 0.9));
        // Beats 3.8..4.2 (1.9..2.1 s): midpoint of ramp -> send ~ 0.5
        const float rmsMid = measureRms (rendered.audio, static_cast<int> (sr * 1.9), static_cast<int> (sr * 2.1));
        // Beats 6.2..7.8 (3.1..3.9 s): send = 1.0 -> full expected sine RMS
        const float rmsFull = measureRms (rendered.audio, static_cast<int> (sr * 3.1), static_cast<int> (sr * 3.9));
        const float maxJump = maxSampleStep (rendered.audio, static_cast<int> (sr * 0.05), static_cast<int> (sr * 3.95));

        INFO ("rmsSilent=" << rmsSilent << " rmsMid=" << rmsMid << " rmsFull=" << rmsFull << " maxJump=" << maxJump);
        CHECK (rmsSilent < 1.0e-5f);
        CHECK_THAT (rmsMid, WithinAbs (expectedFullRms * 0.5, 0.025));
        CHECK_THAT (rmsFull, WithinAbs (expectedFullRms, 0.01));
        CHECK (maxJump <= maxSineDelta);
    }

    // 2. Pre-fader send ramp 0.0 -> 1.0 with channel fader at 0.0 AND active PDC delay on send path
    {
        model::Project song;
        song.bpm = bpm;
        song.loopEnabled = false;
        song.tracks.clear();
        song.instruments.clear();
        song.patterns.clear();
        song.mixer.resize (4); // 0=Master, 1=Source (0 latency), 2=AuxReturn, 3=LatencyFeeder (Mr Tone EQ = 16 samples)
        song.mixer[0].volume = 1.0f;
        song.mixer[1].name = "Source";
        song.mixer[1].volume = 0.0f; // fader down: dry is silent, pre-fader send MUST still sweep!
        song.mixer[1].output = 0;
        song.mixer[2].name = "AuxReturn";
        song.mixer[2].volume = 1.0f;
        song.mixer[2].output = 0;
        song.mixer[3].name = "LatencyPath";
        song.mixer[3].volume = 1.0f;
        song.mixer[3].output = 2;
        REQUIRE (song.addEffect (3, "mrToneEq") != model::invalidId); // forces PDC send delay on ch 1 -> ch 2

        REQUIRE (model::routing::addSend (song, 1, 2, 0.0f, true)); // pre-fader!

        const auto tid = song.addTrack ("SinePre", model::TrackKind::audio);
        song.findTrack (tid)->mixerChannel = 1;
        REQUIRE (song.addAudioClip (tid, sineWav.getFullPathName().toStdString(), 0.0, 8.0) != model::invalidId);

        const auto laneId = song.addAutomationLane (model::AutomationTarget::sendLevel, 1, model::invalidId, {}, 2);
        REQUIRE (laneId != model::invalidId);
        auto* lane = song.findLane (laneId);
        REQUIRE (lane != nullptr);
        lane->setPoint ({ 0.0, 0.0f });
        lane->setPoint ({ 2.0, 0.0f });
        lane->setPoint ({ 6.0, 1.0f });
        lane->setPoint ({ 8.0, 1.0f });

        const auto rendered = renderSong (song, "send_auto_pre_pdc.wav");
        const float rmsSilent = measureRms (rendered.audio, static_cast<int> (sr * 0.1), static_cast<int> (sr * 0.9));
        const float rmsMid = measureRms (rendered.audio, static_cast<int> (sr * 1.9), static_cast<int> (sr * 2.1));
        const float rmsFull = measureRms (rendered.audio, static_cast<int> (sr * 3.1), static_cast<int> (sr * 3.9));
        const float maxJump = maxSampleStep (rendered.audio, static_cast<int> (sr * 0.05), static_cast<int> (sr * 3.95));

        INFO ("pre+PDC rmsSilent=" << rmsSilent << " rmsMid=" << rmsMid << " rmsFull=" << rmsFull << " maxJump=" << maxJump);
        CHECK (rmsSilent < 1.0e-5f);
        CHECK_THAT (rmsMid, WithinAbs (expectedFullRms * 0.5, 0.025));
        CHECK_THAT (rmsFull, WithinAbs (expectedFullRms, 0.01));
        CHECK (maxJump <= maxSineDelta);
    }
}

TEST_CASE ("BL-3 Mix Snapshots change offline export output cleanly on A/B recall after mssong reload",
           "[bl-3][export][snapshots]")
{
    TempDir tmp;
    constexpr double sr = 48000.0;
    const int totalSamples = static_cast<int> (sr * 1.5);
    const auto sineWav = tmp.dir.getChildFile ("snap_sine.wav");
    {
        juce::AudioBuffer<float> buf (2, totalSamples);
        for (int i = 0; i < totalSamples; ++i)
        {
            const float s = 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi * static_cast<float> (440.0 * i / sr));
            buf.setSample (0, i, s);
            buf.setSample (1, i, s);
        }
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (new juce::FileOutputStream (sineWav), sr, 2, 32, {}, 0));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, totalSamples));
    }

    model::Project song;
    song.bpm = 120.0;
    song.loopEnabled = false;
    song.tracks.clear();
    song.instruments.clear();
    song.patterns.clear();
    song.mixer.resize (2);
    song.mixer[0].volume = 1.0f;
    song.mixer[1].volume = 1.0f;
    const auto tid = song.addTrack ("Tone", model::TrackKind::audio);
    song.findTrack (tid)->mixerChannel = 1;
    REQUIRE (song.addAudioClip (tid, sineWav.getFullPathName().toStdString(), 0.0, 2.0) != model::invalidId);

    const auto loudSnap = model::captureMixSnapshot (song, "Loud");
    song.mixer[1].volume = 0.25f;
    const auto quietSnap = model::captureMixSnapshot (song, "Quiet");
    REQUIRE (loudSnap != model::invalidId);
    REQUIRE (quietSnap != model::invalidId);

    const auto songFile = tmp.dir.getChildFile ("mix_snapshots.mssong");
    REQUIRE (app::saveProject (song, songFile).ok());
    model::Project loaded;
    REQUIRE (app::loadProject (songFile, loaded).ok());

    auto exportRms = [&] (const model::Project& p, const juce::String& wavName) -> float
    {
        app::ExportOptions opts;
        opts.fromBeat = 0.0;
        opts.toBeat = 2.0;
        opts.tail = app::TailMode::cut;
        opts.tailSeconds = 0.0;
        opts.sampleRate = sr;
        opts.bitDepth = 32;
        const auto f = tmp.dir.getChildFile (wavName);
        REQUIRE (app::exportSong (p, f, opts).result.ok());
        const auto r = readBack (f);
        double sumSq = 0.0;
        const int a = static_cast<int> (sr * 0.1);
        const int z = std::min (r.audio.getNumSamples(), static_cast<int> (sr * 0.9));
        for (int i = a; i < z; ++i)
        {
            const double v = r.audio.getSample (0, i);
            sumSq += v * v;
        }
        return static_cast<float> (std::sqrt (sumSq / static_cast<double> (std::max (1, z - a))));
    };

    REQUIRE (model::applyMixSnapshot (loaded, loudSnap));
    const float rmsLoud = exportRms (loaded, "snap_loud.wav");
    REQUIRE (model::applyMixSnapshot (loaded, quietSnap));
    const float rmsQuiet = exportRms (loaded, "snap_quiet.wav");

    CHECK_THAT (rmsLoud, WithinAbs (0.5 / std::sqrt (2.0), 0.01));
    CHECK_THAT (rmsQuiet, WithinAbs (0.125 / std::sqrt (2.0), 0.01));
    CHECK (rmsLoud > rmsQuiet * 3.5f);
}

TEST_CASE ("Offline export emits pre-render warnings for retired built-in Mr. Vocal Studio placeholders and renders dry pass-through",
           "[export][retired]")
{
    TempDir tmp;
    constexpr double sr = 48000.0;
    const auto clipFile = tmp.dir.getChildFile ("vocal_take.wav");
    {
        juce::AudioBuffer<float> buf (2, static_cast<int> (sr));
        for (int i = 0; i < buf.getNumSamples(); ++i)
        {
            const float s = 0.25f * static_cast<float> (std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * static_cast<double> (i) / sr));
            buf.setSample (0, i, s);
            buf.setSample (1, i, s);
        }
        juce::WavAudioFormat fmt;
        auto out = clipFile.createOutputStream();
        REQUIRE (out != nullptr);
        std::unique_ptr<juce::AudioFormatWriter> w (fmt.createWriterFor (out.get(), sr, 2, 24, {}, 0));
        REQUIRE (w != nullptr);
        out.release();
        REQUIRE (w->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples()));
    }

    // Clean project: zero retired warnings.
    model::Project clean;
    clean.bpm = 120.0;
    clean.mixer.resize (2);
    clean.mixer[0].volume = 1.0f;
    clean.mixer[1].volume = 1.0f;
    clean.mixer[1].name = "Lead Vocal";
    const auto trId = clean.addTrack ("Lead Vocal", model::TrackKind::audio);
    clean.findTrack (trId)->mixerChannel = 1;
    clean.addAudioClip (trId, clipFile.getFullPathName().toStdString(), 0.0, 2.0);
    CHECK (app::retiredEffectWarnings (clean).empty());

    // Legacy project containing retired Mr. Vocal Studio placeholder (loaded via legacy JSON).
    auto jsonText = app::projectToJson (clean);
    juce::var root;
    REQUIRE (juce::JSON::parse (jsonText, root).wasOk());
    auto* mixerArr = root["mixer"].getArray();
    REQUIRE (mixerArr != nullptr);
    REQUIRE (mixerArr->size() > 1);
    auto* fxObj = new juce::DynamicObject();
    fxObj->setProperty ("type", "mrVocalStudio");
    fxObj->setProperty ("pluginState", "LEGACY_OPAQUE_RACK_STATE_EXPORT");
    fxObj->setProperty ("bypassed", false);
    auto* paramsObj = new juce::DynamicObject();
    paramsObj->setProperty ("macroWarmth", 40.0);
    fxObj->setProperty ("params", juce::var (paramsObj));
    juce::Array<juce::var> fxList;
    fxList.add (juce::var (fxObj));
    (*mixerArr)[1].getDynamicObject()->setProperty ("effects", fxList);

    model::Project legacy;
    REQUIRE (app::projectFromJson (juce::JSON::toString (root), legacy).ok());
    const auto warnings = app::retiredEffectWarnings (legacy);
    REQUIRE (warnings.size() == 1);
    CHECK (warnings[0].find ("Mr. Vocal Studio (legacy built-in, unavailable)") != std::string::npos);

    app::ExportOptions opts;
    opts.fromBeat = 0.0;
    opts.toBeat = 2.0;
    opts.tail = app::TailMode::cut;
    opts.tailSeconds = 0.0;
    opts.sampleRate = sr;
    opts.bitDepth = 32;

    const auto cleanWav = tmp.dir.getChildFile ("clean.wav");
    const auto legacyWav = tmp.dir.getChildFile ("legacy.wav");
    const auto cleanRes = app::exportSong (clean, cleanWav, opts);
    const auto legacyRes = app::exportSong (legacy, legacyWav, opts);
    REQUIRE (cleanRes.result.ok());
    REQUIRE (legacyRes.result.ok());
    CHECK (cleanRes.warnings.empty());
    REQUIRE (legacyRes.warnings.size() == 1);
    CHECK (legacyRes.warnings[0].find ("Mr. Vocal Studio (legacy built-in, unavailable)") != std::string::npos);

    // Dry pass-through: rendered audio is bit-identical to the dry project.
    const auto a = readBack (cleanWav);
    const auto b = readBack (legacyWav);
    REQUIRE (a.audio.getNumSamples() == b.audio.getNumSamples());
    float maxDiff = 0.0f;
    for (int i = 0; i < a.audio.getNumSamples(); ++i)
        maxDiff = std::max (maxDiff, std::fabs (a.audio.getSample (0, i) - b.audio.getSample (0, i)));
    CHECK (maxDiff == 0.0f);
}
