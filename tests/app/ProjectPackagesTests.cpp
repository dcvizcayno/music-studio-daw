#include <ProjectFile.h>
#include <ProjectPackages.h>
#include <ms/model/Files.h>
#include <ms/model/Groove.h>

#include <catch2/catch_test_macros.hpp>

#include <limits>

using namespace ms;

namespace
{
    struct TempDir
    {
        juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-packages-" + juce::Uuid().toString());
        TempDir() { (void) dir.createDirectory(); }
        ~TempDir() { dir.deleteRecursively(); }
    };

    juce::String u (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
}

TEST_CASE ("Swing, channel swing mix and a pattern's own meter are saved (ADR-0075)", "[songfile][groove]")
{
    auto song = model::Project::createDemo();
    song.swing = 0.35;
    song.instruments[1].swingMix = 0.5f;
    REQUIRE (model::groove::setPatternMeter (song, song.patterns[0].id, { 7, 8 }));

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (song), loaded).ok());
    CHECK (std::abs (loaded.swing - 0.35) < 1.0e-9);
    CHECK (loaded.instruments[1].swingMix == 0.5f);
    CHECK (loaded.instruments[0].swingMix == 1.0f);
    CHECK (loaded.patterns[0].timeSigNumerator == 7);
    CHECK (loaded.patterns[0].timeSigDenominator == 8);
    CHECK (loaded.patterns[0].lengthSteps == 28);
    CHECK_FALSE (model::groove::hasOwnMeter (loaded.patterns[1]));

    // Songs without the keys load straight and full-mix.
    const auto plain = app::projectToJson (model::Project::createDemo());
    CHECK_FALSE (plain.contains ("\"swing\""));
    CHECK_FALSE (plain.contains ("swingMix"));
}

TEST_CASE ("The Basic template has drums, bass and keys and nothing on its tracks", "[templates]")
{
    const auto p = app::basicTemplate();
    CHECK (p.instruments.size() == 6);
    CHECK (p.mixer.size() == 7);   // master + one channel each
    CHECK (p.patterns.size() == 1);
    CHECK (p.tracks.size() == 4);
    for (const auto& t : p.tracks)
        CHECK (t.clips.empty());
    CHECK (p.bpm == 120.0);
    CHECK (p.info.empty());
}

TEST_CASE ("Templates are listed by name from their folder", "[templates]")
{
    TempDir tmp;
    REQUIRE (app::saveProject (app::basicTemplate(), tmp.dir.getChildFile ("Trap 10.mssong")).ok());
    REQUIRE (app::saveProject (app::basicTemplate(), tmp.dir.getChildFile ("Trap 9.mssong")).ok());
    REQUIRE (tmp.dir.getChildFile ("notes.txt").replaceWithText ("not a template"));
    const auto list = app::listTemplates (tmp.dir);
    REQUIRE (list.size() == 2);
    CHECK (list[0].getFileName() == "Trap 9.mssong");   // natural order
    CHECK (app::listTemplates (tmp.dir.getChildFile ("missing")).isEmpty());
}

TEST_CASE ("A zipped project carries its media and opens on another machine (ADR-0075)", "[zip]")
{
    TempDir tmp;
    const auto media = tmp.dir.getChildFile ("media");
    REQUIRE (media.createDirectory().wasOk());
    const auto other = tmp.dir.getChildFile ("other");
    REQUIRE (other.createDirectory().wasOk());
    REQUIRE (media.getChildFile ("kick.wav").replaceWithText ("RIFF kick"));
    REQUIRE (other.getChildFile ("kick.wav").replaceWithText ("RIFF another kick"));   // same name, other file
    REQUIRE (media.getChildFile ("vocal take.wav").replaceWithText ("RIFF vocal"));

    auto song = model::Project::createDemo();
    const auto vocals = song.addTrack ("Vox");
    song.addAudioClip (vocals, media.getChildFile ("vocal take.wav").getFullPathName().toStdString(), 0.0, 4.0);
    song.addAudioClip (vocals, media.getChildFile ("vocal take.wav").getFullPathName().toStdString(), 8.0, 4.0);
    const auto s1 = song.addInstrument ("Kick A", model::InstrumentKind::sampler);
    song.findInstrument (s1)->sampler.file = media.getChildFile ("kick.wav").getFullPathName().toStdString();
    const auto s2 = song.addInstrument ("Kick B", model::InstrumentKind::sampler);
    song.findInstrument (s2)->sampler.file = other.getChildFile ("kick.wav").getFullPathName().toStdString();
    song.looper.pads[0].audioFile = tmp.dir.getChildFile ("gone.wav").getFullPathName().toStdString();   // missing
    song.looper.pads[0].lengthBeats = 8.0;

    const auto zip = tmp.dir.getChildFile ("My Song.zip");
    app::ZipReport report;
    REQUIRE (app::saveZippedProject (song, {}, zip, &report).ok());
    CHECK (report.mediaFiles == 3);
    REQUIRE (report.missing.size() == 1);
    CHECK (u (report.missing.front()).endsWith ("gone.wav"));

    {
        juce::ZipFile z (zip);
        juce::StringArray names;
        for (int i = 0; i < z.getNumEntries(); ++i)
            names.add (z.getEntry (i)->filename);
        names.sort (false);
        CHECK (names.joinIntoString ("|") == "My Song.mssong|Samples/kick.wav|Samples/kick_2.wav|Samples/vocal take.wav");
    }

    // Moved to another machine: the original media is gone.
    media.deleteRecursively();
    other.deleteRecursively();
    const auto folder = app::unzipFolderFor (zip);
    CHECK (folder.getFileName() == "My Song");
    juce::File opened;
    REQUIRE (app::unzipProject (zip, folder, opened).ok());
    CHECK (opened == folder.getChildFile ("My Song.mssong"));
    // ADR-0128: unpacked .mssong keeps relative Samples/ paths on disk instead of hardcoding the unpack directory.
    const auto unpackedJson = opened.loadFileAsString();
    CHECK (unpackedJson.contains ("\"Samples/kick.wav\""));
    CHECK (unpackedJson.contains ("\"Samples/vocal take.wav\""));
    CHECK_FALSE (unpackedJson.contains (folder.getFullPathName()));

    model::Project loaded;
    REQUIRE (app::loadProject (opened, loaded).ok());
    const auto* a = loaded.findInstrument (s1);
    const auto* b = loaded.findInstrument (s2);
    REQUIRE (a != nullptr);
    REQUIRE (b != nullptr);
    CHECK (juce::File (u (a->sampler.file)).loadFileAsString() == "RIFF kick");
    CHECK (juce::File (u (b->sampler.file)).loadFileAsString() == "RIFF another kick");
    const auto* vox = loaded.findTrack (vocals);
    REQUIRE (vox != nullptr);
    REQUIRE (vox->clips.size() == 2);
    CHECK (vox->clips[0].audioFile == vox->clips[1].audioFile);
    CHECK (juce::File (u (vox->clips[0].audioFile)).isAChildOf (folder));
    CHECK (juce::File (u (vox->clips[0].audioFile)).loadFileAsString() == "RIFF vocal");
    CHECK (u (loaded.looper.pads[0].audioFile).endsWith ("gone.wav"));   // left as it was

    // Moving the unpacked folder afterwards still loads every bundled sample cleanly.
    const auto movedFolder = tmp.dir.getChildFile ("My Song Relocated");
    REQUIRE (folder.moveFileTo (movedFolder));
    model::Project movedLoaded;
    REQUIRE (app::loadProject (movedFolder.getChildFile ("My Song.mssong"), movedLoaded).ok());
    CHECK (juce::File (u (movedLoaded.findInstrument (s1)->sampler.file)).loadFileAsString() == "RIFF kick");
    REQUIRE (movedFolder.moveFileTo (folder));

    // A second unpack goes into a new folder; an existing non-empty folder is refused.
    CHECK (app::unzipFolderFor (zip).getFileName() == "My Song (2)");
    juce::File again;
    CHECK (app::unzipProject (zip, folder, again).failed());
}

TEST_CASE ("A zip that would unpack outside its folder or has no song is refused", "[zip]")
{
    TempDir tmp;
    auto write = [&tmp] (const juce::String& zipName, const juce::String& entry)
    {
        juce::ZipFile::Builder builder;
        builder.addEntry (new juce::MemoryInputStream ("x", 1, true), 0, entry, juce::Time::getCurrentTime());
        const auto zip = tmp.dir.getChildFile (zipName);
        juce::FileOutputStream out (zip);
        REQUIRE (builder.writeToStream (out, nullptr));
        return zip;
    };
    juce::File song;
    const auto escape = write ("escape.zip", "../evil.mssong");
    CHECK (app::unzipProject (escape, tmp.dir.getChildFile ("a"), song).failed());
    CHECK_FALSE (tmp.dir.getParentDirectory().getChildFile ("evil.mssong").exists());
    const auto noSong = write ("nosong.zip", "Samples/a.wav");
    CHECK (app::unzipProject (noSong, tmp.dir.getChildFile ("b"), song).failed());
    CHECK (app::unzipProject (tmp.dir.getChildFile ("missing.zip"), tmp.dir.getChildFile ("c"), song).failed());
}

TEST_CASE ("A zip that unpacks far larger than allowed, or holds too many files, is refused before writing", "[zip][security]")
{
    // Audit M10: no limit on entries or unpacked size, so a small "zip bomb" could fill the disk.
    TempDir tmp;
    juce::MemoryBlock zeros (4 * 1024 * 1024, true);   // 4 MB that compresses to almost nothing
    juce::ZipFile::Builder builder;
    builder.addEntry (new juce::MemoryInputStream ("{}", 2, true), 9, "Song.mssong", juce::Time::getCurrentTime());
    builder.addEntry (new juce::MemoryInputStream (zeros, true), 9, "Samples/zeros.wav", juce::Time::getCurrentTime());
    const auto zip = tmp.dir.getChildFile ("bomb.zip");
    {
        juce::FileOutputStream out (zip);
        REQUIRE (builder.writeToStream (out, nullptr));
    }
    REQUIRE (zip.getSize() < 64 * 1024);

    juce::File song;
    app::UnzipLimits small;
    small.maxBytes = 1024 * 1024;
    const auto tooBig = app::unzipProject (zip, tmp.dir.getChildFile ("big"), song, small);
    CHECK (tooBig.failed());
    CHECK_FALSE (tmp.dir.getChildFile ("big").exists());

    app::UnzipLimits few;
    few.maxEntries = 1;
    CHECK (app::unzipProject (zip, tmp.dir.getChildFile ("many"), song, few).failed());
    CHECK_FALSE (tmp.dir.getChildFile ("many").exists());

    app::UnzipLimits noRoom;
    noRoom.headroomBytes = std::numeric_limits<juce::int64>::max() / 2;   // more than any disk has free
    CHECK (app::unzipProject (zip, tmp.dir.getChildFile ("full"), song, noRoom).failed());
    CHECK_FALSE (tmp.dir.getChildFile ("full").exists());
}

TEST_CASE ("F07 Mr Amp User Cabinet IR WAV files package into zipped projects and relink cleanly", "[zip][mrAmp][f07]")
{
    TempDir tmp;
    const auto irDir = tmp.dir.getChildFile ("irs");
    REQUIRE (irDir.createDirectory());
    const auto irA = irDir.getChildFile ("4x12_SM57.wav");
    const auto irB = irDir.getChildFile ("4x12_R121.wav");
    REQUIRE (irA.replaceWithText ("RIFF IR A"));
    REQUIRE (irB.replaceWithText ("RIFF IR B"));

    model::Project song;
    song.mixer.emplace_back();
    song.mixer.back().name = "Lead Guitar";
    const int ch = static_cast<int> (song.mixer.size()) - 1;
    const auto ampId = song.addEffect (ch, "mrAmp");
    auto* amp = song.findEffect (ampId);
    REQUIRE (amp != nullptr);
    amp->params["cabMode"] = 1.0f;
    amp->params["irBlend"] = 0.35f;
    amp->params["irAlign"] = 1.0f;
    amp->params["irTrimDb"] = -2.5f;
    amp->irPathA = irA.getFullPathName().toStdString();
    amp->irPathB = irB.getFullPathName().toStdString();

    const auto zip = tmp.dir.getChildFile ("GuitarSession.mszip");
    app::ZipReport report;
    REQUIRE (app::saveZippedProject (song, {}, zip, &report).ok());
    CHECK (report.mediaFiles == 2);
    CHECK (report.missing.empty());

    // Delete original IR folder to simulate moving to another machine.
    REQUIRE (irDir.deleteRecursively());
    const auto unpackDir = app::unzipFolderFor (zip);
    juce::File opened;
    REQUIRE (app::unzipProject (zip, unpackDir, opened).ok());

    const auto json = opened.loadFileAsString();
    CHECK (json.contains ("\"Samples/4x12_SM57.wav\""));
    CHECK (json.contains ("\"Samples/4x12_R121.wav\""));

    model::Project loaded;
    REQUIRE (app::loadProject (opened, loaded).ok());
    REQUIRE (static_cast<int> (loaded.mixer.size()) > ch);
    const auto* loadedAmp = loaded.mixer[static_cast<size_t> (ch)].effects.empty() ? nullptr : &loaded.mixer[static_cast<size_t> (ch)].effects[0];
    REQUIRE (loadedAmp != nullptr);
    CHECK (loadedAmp->params.at ("cabMode") == 1.0f);
    CHECK (loadedAmp->params.at ("irBlend") == 0.35f);
    CHECK (juce::File (u (loadedAmp->irPathA)).loadFileAsString() == "RIFF IR A");
    CHECK (juce::File (u (loadedAmp->irPathB)).loadFileAsString() == "RIFF IR B");
}
