// Increment 2 (ADR-0202): Album tag, Album artist, starting BPM and Unicode titles in every export format.
// Expected strings are written out literally here, never built with the production helpers.
#include "Export.h"
#include "ProjectFile.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

using namespace ms;

namespace
{
    using F = model::SongField;

    struct TempDir
    {
        juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-tags-" + juce::Uuid().toString());
        TempDir() { dir.createDirectory(); }
        ~TempDir() { dir.deleteRecursively(); }
    };

    model::Project song (const std::string& release, const std::string& title, const std::string& album, const std::string& stage)
    {
        auto s = model::Project::createDemo();
        s.loopEnabled = false;
        s.info[F::title] = title;
        s.info[F::author] = "Test Author";
        s.info[F::released] = release;
        s.info[F::albumTitle] = album;
        s.info[F::stageName] = stage;
        return s;
    }

    app::ExportOptions shortWindow (app::ExportFormat f)
    {
        app::ExportOptions o;
        o.fromBeat = 8.0;
        o.toBeat = 12.0;
        o.tailSeconds = 0.0;
        o.format = f;
        o.bitDepth = 16;
        return o;
    }

    std::string first (const app::AudioTags& tags, const std::string& name)
    {
        for (const auto& [n, v] : tags)
            if (n == name)
                return v;
        return {};
    }

    int count (const app::AudioTags& tags, const std::string& name)
    {
        int n = 0;
        for (const auto& t : tags)
            n += t.first == name ? 1 : 0;
        return n;
    }

    juce::int64 audioSamples (const juce::File& f)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));
        REQUIRE (reader != nullptr);
        return reader->lengthInSamples;
    }

    std::uint32_t le32 (const std::uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<std::uint32_t> (p[3]) << 24); }

    /** Bitwise Ogg CRC, written independently of the exporter's table version. */
    std::uint32_t oggCrcBitwise (std::vector<std::uint8_t> page)
    {
        page[22] = page[23] = page[24] = page[25] = 0;
        std::uint32_t crc = 0;
        for (auto b : page)
        {
            crc ^= static_cast<std::uint32_t> (b) << 24;
            for (int k = 0; k < 8; ++k)
                crc = (crc & 0x80000000u) ? (crc << 1) ^ 0x04c11db7u : (crc << 1);
        }
        return crc;
    }

    /** Every Ogg page: checksum, consecutive sequence numbers, one serial. */
    void checkOggPages (const juce::File& f)
    {
        juce::MemoryBlock mb;
        REQUIRE (f.loadFileAsData (mb));
        const auto* d = static_cast<const std::uint8_t*> (mb.getData());
        size_t pos = 0;
        std::uint32_t expectSeq = 0, serial = 0;
        int pages = 0;
        while (pos < mb.getSize())
        {
            REQUIRE (pos + 27 <= mb.getSize());
            REQUIRE (std::memcmp (d + pos, "OggS", 4) == 0);
            const size_t segs = d[pos + 26];
            size_t body = 0;
            for (size_t i = 0; i < segs; ++i)
                body += d[pos + 27 + i];
            const size_t len = 27 + segs + body;
            REQUIRE (pos + len <= mb.getSize());
            std::vector<std::uint8_t> page (d + pos, d + pos + len);
            CHECK (le32 (page.data() + 22) == oggCrcBitwise (page));
            CHECK (le32 (page.data() + 18) == expectSeq);
            if (pages == 0)
                serial = le32 (page.data() + 14);
            CHECK (le32 (page.data() + 14) == serial);
            ++expectSeq;
            ++pages;
            pos += len;
        }
        CHECK (pages >= 3);
    }
}

TEST_CASE ("S04/E01: stage name as artist, exact album title, publisher, URL, track/disc & Album ID across WAV, AIFF, FLAC and Ogg", "[export][tags][songinfo]")
{
    struct Row { const char* release; const char* album; const char* expected; };
    const Row rows[] = {
        { "Single", "", "Quiet Harbor - Single" },
        { "Single", "Single Collection", "Single Collection" },
        { "Album", "Night Roads", "Night Roads" },
        { "EP", "Small Hours", "Small Hours" },
    };
    TempDir tmp;
    int rowIdx = 0;
    for (const auto& row : rows)
    {
        ++rowIdx;
        for (const auto format : { app::ExportFormat::wav, app::ExportFormat::aiff, app::ExportFormat::flac, app::ExportFormat::ogg })
        {
            auto s = song (row.release, "Quiet Harbor", row.album, "Danyel OZ");
            s.info[F::author] = "Danielito C. Vizcayno";
            s.info[F::songwriter] = "Danielito C. Vizcayno";
            s.info[F::lyrics] = "Test Writer";
            s.info[F::produced] = "Test Producer";
            s.info[F::genre] = "Indie Pop";
            s.info[F::url] = "https://www.danyeloz.info/home";
            s.info[F::trackNumber] = "1/12";
            s.info[F::discNumber] = "1/1";
            s.bpm = 92.5;   // rounds half away from zero
            const auto file = tmp.dir.getChildFile (juce::String (row.release) + "_" + juce::String (rowIdx) + app::extensionFor (format));
            auto o = shortWindow (format);
            const auto out = app::exportSong (s, file, o);
            INFO (row.release << " " << file.getFileName() << " " << out.result.message());
            REQUIRE (out.result.ok());
            if (const auto keep = juce::SystemStats::getEnvironmentVariable ("MS_TAG_EVIDENCE_DIR", {}); keep.isNotEmpty())
                file.copyFileTo (juce::File (keep).getChildFile ("credits-" + file.getFileName()));
            CHECK (audioSamples (file) > 0);

            const auto read = app::readExportedFileTags (file, format);
            REQUIRE (read.ok);
            if (format == app::ExportFormat::wav)
            {
                CHECK (first (read.tags, "IGNR") == "Indie Pop");
                CHECK (first (read.tags, "INAM") == "Quiet Harbor");
                CHECK (first (read.tags, "IART") == "Danyel OZ");                 // Stage name shown in players, not legal name
                CHECK (first (read.tags, "IPRD") == row.expected);                // Exact Album Title
                CHECK (first (read.tags, "IPUB") == "Danielito C. Vizcayno");
                CHECK (first (read.tags, "IURL") == "https://www.danyeloz.info/home");
                CHECK (first (read.tags, "ITRK") == "1/12");
                CHECK (first (read.tags, "ICMT").find ("Album artist: Danyel OZ") != std::string::npos);
                CHECK (first (read.tags, "ICMT").find ("Publisher: Danielito C. Vizcayno") != std::string::npos);
                CHECK (first (read.tags, "ICMT").find ("URL: https://www.danyeloz.info/home") != std::string::npos);
                CHECK (first (read.tags, "ICMT").find ("Album ID: 1/12 1/1") != std::string::npos);
                CHECK (first (read.tags, "ID3:TIT2") == "Quiet Harbor");
                CHECK (first (read.tags, "ID3:TPE1") == "Danyel OZ");
                CHECK (first (read.tags, "ID3:TPE2") == "Danyel OZ");
                CHECK (first (read.tags, "ID3:TALB") == row.expected);
                CHECK (first (read.tags, "ID3:TCOM") == "Danielito C. Vizcayno");
                CHECK (first (read.tags, "ID3:TPUB") == "Danielito C. Vizcayno");
                CHECK (first (read.tags, "ID3:TEXT") == "Test Writer");
                CHECK (first (read.tags, "ID3:TXXX:PRODUCER") == "Test Producer");
                CHECK (first (read.tags, "ID3:TCON") == "Indie Pop");
                CHECK (first (read.tags, "ID3:WOAR") == "https://www.danyeloz.info/home");
                CHECK (first (read.tags, "ID3:WXXX") == "https://www.danyeloz.info/home");
                CHECK (first (read.tags, "ID3:TRCK") == "1/12");
                CHECK (first (read.tags, "ID3:TPOS") == "1/1");
                CHECK (first (read.tags, "ID3:TXXX:ALBUMID") == "1/12 1/1");
                CHECK (first (read.tags, "ID3:TBPM") == "93");
            }
            else if (format == app::ExportFormat::aiff)
            {
                CHECK (first (read.tags, "TIT2") == "Quiet Harbor");
                CHECK (first (read.tags, "TPE1") == "Danyel OZ");
                CHECK (first (read.tags, "TPE2") == "Danyel OZ");
                CHECK (first (read.tags, "TALB") == row.expected);
                CHECK (first (read.tags, "TCOM") == "Danielito C. Vizcayno");
                CHECK (first (read.tags, "TPUB") == "Danielito C. Vizcayno");
                CHECK (first (read.tags, "TCON") == "Indie Pop");
                CHECK (first (read.tags, "WOAR") == "https://www.danyeloz.info/home");
                CHECK (first (read.tags, "WXXX") == "https://www.danyeloz.info/home");
                CHECK (first (read.tags, "TRCK") == "1/12");
                CHECK (first (read.tags, "TPOS") == "1/1");
                CHECK (first (read.tags, "TXXX:ALBUMID") == "1/12 1/1");
                CHECK (first (read.tags, "TBPM") == "93");
            }
            else
            {
                CHECK (first (read.tags, "GENRE") == "Indie Pop");
                CHECK (first (read.tags, "URL") == "https://www.danyeloz.info/home");
                CHECK (first (read.tags, "WEBSITE") == "https://www.danyeloz.info/home");
                CHECK (first (read.tags, "PUBLISHER") == "Danielito C. Vizcayno");
                CHECK (first (read.tags, "COMPOSER") == "Danielito C. Vizcayno");
                CHECK (first (read.tags, "TITLE") == "Quiet Harbor");
                CHECK (first (read.tags, "ARTIST") == "Danyel OZ");
                CHECK (first (read.tags, "ALBUM") == row.expected);
                CHECK (count (read.tags, "ALBUM") == 1);
                CHECK (first (read.tags, "ALBUMARTIST") == "Danyel OZ");
                CHECK (first (read.tags, "TRACKNUMBER") == "1");
                CHECK (first (read.tags, "TRACKTOTAL") == "12");
                CHECK (first (read.tags, "DISCNUMBER") == "1");
                CHECK (first (read.tags, "DISCTOTAL") == "1");
                CHECK (first (read.tags, "ALBUMID") == "1/12 1/1");
                CHECK (first (read.tags, "BPM") == "93");
            }
            if (format == app::ExportFormat::ogg)
                checkOggPages (file);
            if (const auto keep = juce::SystemStats::getEnvironmentVariable ("MS_TAG_EVIDENCE_DIR", {}); keep.isNotEmpty())
                file.copyFileTo (juce::File (keep).getChildFile ("album-" + file.getFileName()));

            const auto check = app::verifyExportedFileMetadata (file, format, s.info, "Mix", app::exportTagContext (s));
            INFO (check.summaryText());
            CHECK_FALSE (check.criticalMismatch);
            CHECK (check.missingOrMismatched.empty());
        }
    }
}

TEST_CASE ("S03: a blank Stage name writes no Album artist and Author stays the artist", "[export][tags][songinfo]")
{
    auto s = song ("Single", "Quiet Harbor", "", "");
    const auto tags = app::songTags (s.info, app::exportTagContext (s));
    CHECK (first (tags, "ARTIST") == "Test Author");
    CHECK (count (tags, "ALBUMARTIST") == 0);
    CHECK (first (tags, "ALBUM") == "Quiet Harbor - Single");
    CHECK (tags.back().first == "ENCODER");

    // An Album without its title writes no album tag rather than a half-made one.
    auto a = song ("Album", "Quiet Harbor", "", "");
    CHECK (count (app::songTags (a.info, app::exportTagContext (a)), "ALBUM") == 0);

    // No Song Info at all keeps the untagged policy, BPM included.
    model::Project empty = model::Project::createDemo();
    empty.info = {};
    CHECK (app::songTags (empty.info, app::exportTagContext (empty)).empty());
}

TEST_CASE ("S02: BPM tag text is the starting tempo rounded half away from zero", "[export][tags][songinfo]")
{
    CHECK (app::bpmTagText (90.4) == "90");
    CHECK (app::bpmTagText (90.5) == "91");
    CHECK (app::bpmTagText (120.0) == "120");
    auto s = song ("Single", "Quiet Harbor", "", "");
    s.bpm = 100.0;
    s.tempoPoints.push_back ({ 16.0, 140.0 });   // a later change never becomes the BPM tag
    const auto ctx = app::exportTagContext (s);
    REQUIRE (ctx.startBpm.has_value());
    CHECK (app::bpmTagText (*ctx.startBpm) == "100");
}

TEST_CASE ("S05: Unicode titles survive WAV ID3, FLAC and Ogg byte for byte", "[export][tags][songinfo][unicode]")
{
    // U+2019 apostrophe, Japanese, an emoji outside the BMP (UTF-16 surrogate pair) and Cyrillic.
    const std::string title = "How\xe2\x80\x99" "d I Let You Go \xe6\x9c\x88\xe3\x81\xae\xe5\x85\x89 \xf0\x9f\x8e\xb8 \xd0\x9f\xd0\xb5\xd1\x81\xd0\xbd\xd1\x8f";
    const std::string album = "\xc3\x89t\xc3\xa9 \xe2\x80\x94 Caf\xc3\xa9";
    TempDir tmp;
    for (const auto format : { app::ExportFormat::wav, app::ExportFormat::aiff, app::ExportFormat::flac, app::ExportFormat::ogg })
    {
        auto s = song ("Album", title, album, "\xe3\x82\xb9\xe3\x83\x86\xe3\x83\xbc\xe3\x82\xb8");
        const auto file = tmp.dir.getChildFile (juce::String ("u") + app::extensionFor (format));
        const auto out = app::exportSong (s, file, shortWindow (format));
        INFO (out.result.message());
        REQUIRE (out.result.ok());
        const auto read = app::readExportedFileTags (file, format);
        REQUIRE (read.ok);
        const auto titleKey = format == app::ExportFormat::wav ? "ID3:TIT2" : format == app::ExportFormat::aiff ? "TIT2" : "TITLE";
        const auto albumKey = format == app::ExportFormat::wav ? "ID3:TALB" : format == app::ExportFormat::aiff ? "TALB" : "ALBUM";
        if (format == app::ExportFormat::wav)
            CHECK (first (read.tags, "INAM") == title);
        CHECK (first (read.tags, titleKey) == title);
        CHECK (first (read.tags, albumKey) == album);
        if (const auto keep = juce::SystemStats::getEnvironmentVariable ("MS_TAG_EVIDENCE_DIR", {}); keep.isNotEmpty())
            file.copyFileTo (juce::File (keep).getChildFile ("unicode-" + file.getFileName()));
    }
}

TEST_CASE ("E02: the WAV ID3 chunk is replaced, not added twice, and RIFF sizes stay valid", "[export][tags][songinfo]")
{
    TempDir tmp;
    auto s = song ("Single", "Quiet Harbor", "", "Stage Test");
    const auto file = tmp.dir.getChildFile ("twice.wav");
    REQUIRE (app::exportSong (s, file, shortWindow (app::ExportFormat::wav)).result.ok());
    const auto samples = audioSamples (file);
    REQUIRE (app::writeWavId3Chunk (file, { { "TITLE", "Second Title" } }).ok());

    juce::MemoryBlock mb;
    REQUIRE (file.loadFileAsData (mb));
    const auto* d = static_cast<const std::uint8_t*> (mb.getData());
    CHECK (le32 (d + 4) == mb.getSize() - 8);
    int id3Chunks = 0;
    for (size_t pos = 12; pos + 8 <= mb.getSize();)
    {
        const auto size = le32 (d + pos + 4);
        id3Chunks += std::memcmp (d + pos, "id3 ", 4) == 0 ? 1 : 0;
        pos += 8 + size + (size & 1);
    }
    CHECK (id3Chunks == 1);
    CHECK (audioSamples (file) == samples);
    const auto read = app::readExportedFileTags (file, app::ExportFormat::wav);
    CHECK (first (read.tags, "ID3:TIT2") == "Second Title");
    CHECK (first (read.tags, "INAM") == "Quiet Harbor");   // INFO untouched
}

TEST_CASE ("E03: MP3 tags: LAME arguments for stage artist, album, publisher, track/disc, Album ID and WOAR/WXXX/USLT", "[export][tags][songinfo][mp3]")
{
    auto s = song ("EP", "Quiet Harbor", "Small Hours", "Danyel OZ");
    s.info[F::author] = "Danielito C. Vizcayno";
    s.info[F::songwriter] = "Danielito C. Vizcayno";
    s.info[F::genre] = "Dream Pop";
    s.info[F::url] = "https://www.danyeloz.info/home";
    s.info[F::trackNumber] = "1/12";
    s.info[F::discNumber] = "1/1";
    s.bpm = 128.0;
    auto ctx = app::exportTagContext (s);
    ctx.lyrics = "Line one\r\n\r\nLine \xe2\x80\x99three";
    const auto args = app::lameTagArguments (app::songTags (s.info, ctx));
    CHECK (args.contains ("--ta"));
    CHECK (args.contains ("Danyel OZ"));
    CHECK (args.contains ("--tl"));
    CHECK (args.contains ("Small Hours"));
    CHECK (args.contains ("TPE2=Danyel OZ"));
    CHECK (args.contains ("TPUB=Danielito C. Vizcayno"));
    CHECK (args.contains ("--tn"));
    CHECK (args.contains ("1/12"));
    CHECK (args.contains ("TPOS=1/1"));
    CHECK (args.contains ("TXXX=ALBUMID=1/12 1/1"));
    CHECK (args.contains ("TBPM=128"));
    CHECK_FALSE (args.contains ("Line one"));   // lyrics never go on the command line

    // LAME is not installed on every machine: check the ID3 step on a synthetic MP3.
    TempDir tmp;
    const auto file = tmp.dir.getChildFile ("synthetic.mp3");
    const std::uint8_t tit2[] = { 'I', 'D', '3', 3, 0, 0, 0, 0, 0, 16,
                                  'T', 'I', 'T', '2', 0, 0, 0, 6, 0, 0, 0, 'Q', 'u', 'i', 'e', 't' };
    const std::uint8_t audio[] = { 0xff, 0xfb, 0x90, 0x64, 1, 2, 3, 4, 5, 6, 7, 8 };
    juce::MemoryOutputStream bytes;
    bytes.write (tit2, sizeof (tit2));
    bytes.write (audio, sizeof (audio));
    REQUIRE (file.replaceWithData (bytes.getData(), bytes.getDataSize()));

    REQUIRE (app::appendMp3Id3Frames (file, app::songTags (s.info, ctx)).ok());
    const auto read = app::readExportedFileTags (file, app::ExportFormat::mp3);
    REQUIRE (read.ok);
    CHECK (first (read.tags, "TCON") == "Dream Pop");
    CHECK (first (read.tags, "WOAR") == "https://www.danyeloz.info/home");
    CHECK (first (read.tags, "WXXX") == "https://www.danyeloz.info/home");
    CHECK (first (read.tags, "TIT2") == "Quiet");
    CHECK (first (read.tags, "USLT") == "Line one\n\nLine \xe2\x80\x99three");
    juce::MemoryBlock mb;
    REQUIRE (file.loadFileAsData (mb));
    REQUIRE (mb.getSize() > sizeof (audio));
    CHECK (std::memcmp (static_cast<const std::uint8_t*> (mb.getData()) + mb.getSize() - sizeof (audio), audio, sizeof (audio)) == 0);
}

TEST_CASE ("L06/E04: the saved lyrics sheet round-trips and becomes FLAC LYRICS and MP3 USLT, never a comment", "[export][tags][songinfo][lyrics]")
{
    TempDir tmp;
    auto s = song ("Single", "Quiet Harbor", "", "");
    const std::string sheet = "[Verse]\nHow\xe2\x80\x99" "d I let you go\n\n[Chorus]\n\xe6\x9c\x88\xe3\x81\xae\xe5\x85\x89 \xf0\x9f\x8e\xb8\n";
    s.lyricsSheet.text = sheet;
    s.lyricsSheet.locked = true;

    // Save and reopen: text, blank lines and lock survive.
    const auto songFile = tmp.dir.getChildFile ("lyrics.mmsong");
    REQUIRE (app::saveProject (s, songFile).ok());
    model::Project back;
    REQUIRE (app::loadProject (songFile, back).ok());
    CHECK (back.lyricsSheet.text == sheet);
    CHECK (back.lyricsSheet.locked);

    // An old song without the key loads with no sheet.
    model::Project plain = model::Project::createDemo();
    const auto plainFile = tmp.dir.getChildFile ("plain.mmsong");
    REQUIRE (app::saveProject (plain, plainFile).ok());
    model::Project plainBack;
    REQUIRE (app::loadProject (plainFile, plainBack).ok());
    CHECK (plainBack.lyricsSheet.empty());

    const auto file = tmp.dir.getChildFile ("lyrics.flac");
    const auto out = app::exportSong (s, file, shortWindow (app::ExportFormat::flac));
    INFO (out.result.message());
    REQUIRE (out.result.ok());
    const auto read = app::readExportedFileTags (file, app::ExportFormat::flac);
    CHECK (first (read.tags, "LYRICS") == sheet);
    CHECK (first (read.tags, "LYRICIST").find ("How") == std::string::npos);
    CHECK (first (read.tags, "COMMENT").find ("How") == std::string::npos);
    const auto check = app::verifyExportedFileMetadata (file, app::ExportFormat::flac, s.info, "Mix", app::exportTagContext (s));
    CHECK (std::find (check.missingOrMismatched.begin(), check.missingOrMismatched.end(), "Lyrics sheet") == check.missingOrMismatched.end());

    // Ogg has no lyric requirement: no LYRICS comment there.
    const auto ogg = tmp.dir.getChildFile ("lyrics.ogg");
    REQUIRE (app::exportSong (s, ogg, shortWindow (app::ExportFormat::ogg)).result.ok());
    CHECK (count (app::readExportedFileTags (ogg, app::ExportFormat::ogg).tags, "LYRICS") == 0);
    // WAV: no lyrics in INFO or the ID3 chunk.
    const auto wav = tmp.dir.getChildFile ("lyrics.wav");
    REQUIRE (app::exportSong (s, wav, shortWindow (app::ExportFormat::wav)).result.ok());
    for (const auto& [k, v] : app::readExportedFileTags (wav, app::ExportFormat::wav).tags)
        CHECK (v.find ("let you go") == std::string::npos);
}

TEST_CASE ("R07: pattern membership and role round-trip; old songs stay legacy", "[projectfile][rack][R07]")
{
    TempDir tmp;
    model::Project s;
    const auto kick = s.addInstrument ("Kick", model::InstrumentKind::kick);
    const auto keys = s.addInstrument ("Keys", model::InstrumentKind::synth);
    const auto legacy = s.addPattern ("Legacy");
    const auto empty = s.addPattern ("Empty");
    const auto drums = s.addPattern ("Drums");
    s.findPattern (empty)->members = std::vector<model::Id> {};
    s.findPattern (drums)->members = std::vector<model::Id> { kick };
    s.findPattern (drums)->role = "drums";
    const auto file = tmp.dir.getChildFile ("rack.mmsong");
    REQUIRE (app::saveProject (s, file).ok());
    model::Project back;
    REQUIRE (app::loadProject (file, back).ok());
    CHECK_FALSE (back.findPattern (legacy)->members.has_value());   // never widened or migrated
    REQUIRE (back.findPattern (empty)->members.has_value());
    CHECK (back.findPattern (empty)->members->empty());
    CHECK (back.findPattern (drums)->members == std::vector<model::Id> { kick });
    CHECK (back.findPattern (drums)->role == "drums");
    CHECK (back.findInstrument (keys) != nullptr);
}

TEST_CASE ("Genre, URL, Track & Disc numbers survive saving and reopening a song", "[songinfo][rackfix]")
{
    TempDir tmp;
    auto s = song ("Album", "Quiet Harbor", "Night Roads", "Danyel OZ");
    s.info[F::genre] = "Country Pop";
    s.info[F::url] = "https://www.danyeloz.info/home";
    s.info[F::trackNumber] = "1/12";
    s.info[F::discNumber] = "1/1";
    const auto file = tmp.dir.getChildFile ("test.mssong");
    REQUIRE (app::saveProject (s, file).ok());
    model::Project copy;
    REQUIRE (app::loadProject (file, copy).ok());
    CHECK (copy.info[F::genre] == s.info[F::genre]);
    CHECK (copy.info[F::url] == s.info[F::url]);
    CHECK (copy.info[F::trackNumber] == "1/12");
    CHECK (copy.info[F::discNumber] == "1/1");
    CHECK (copy.info[F::albumTitle] == "Night Roads");
}
