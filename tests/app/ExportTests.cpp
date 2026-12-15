#include "Export.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Loudness.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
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
            CHECK (meta[juce::WavAudioFormat::riffInfoComment].contains ("Key: Dm"));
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
