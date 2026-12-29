#include "DawProjectExchange.h"
#include "Export.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <cmath>
#include <vector>

using namespace ms;
using Catch::Approx;

namespace
{
    struct TempDir
    {
        juce::File dir;
        TempDir()
            : dir (juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getChildFile ("ms-f10-dawproj-" + juce::Uuid().toString()))
        {
            (void) dir.createDirectory();
        }
        ~TempDir() { (void) dir.deleteRecursively(); }
    };

    juce::File writeToneWav (const juce::File& file, double seconds, double freqHz, double sr = 48000.0)
    {
        (void) file.getParentDirectory().createDirectory();
        (void) file.deleteFile();
        const int frames = static_cast<int> (std::lround (seconds * sr));
        juce::AudioBuffer<float> buf (2, frames);
        for (int i = 0; i < frames; ++i)
        {
            const float v = static_cast<float> (0.3 * std::sin (6.283185307179586 * freqHz * i / sr));
            buf.setSample (0, i, v);
            buf.setSample (1, i, v);
        }
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> out = file.createOutputStream();
        REQUIRE (out != nullptr);
        auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions {}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, frames));
        return file;
    }

    model::Project buildExchangeFixture (const juce::File& audioWav)
    {
        model::Project p;
        p.bpm = 120.0;
        p.timeSigNumerator = 4;
        p.timeSigDenominator = 4;
        p.info[model::SongField::title] = "Exchange Fixture";
        p.info[model::SongField::author] = "QA Suite";
        p.tempoPoints = { { 4.0, 96.0 }, { 8.0, 128.0 } };

        // Channel 1: Audio track with fades, gain, pan, volume, and an unsupported insert.
        p.mixer.emplace_back();
        p.mixer[1].name = "Lead Audio";
        p.mixer[1].volume = 0.75f;
        p.mixer[1].pan = -0.5f;
        const auto fxId = p.addEffect (1, "studioEq");
        REQUIRE (fxId != model::invalidId);
        const auto audioTrackId = p.addTrack ("Lead Audio", model::TrackKind::audio);
        auto* audioTr = p.findTrack (audioTrackId);
        REQUIRE (audioTr != nullptr);
        audioTr->mixerChannel = 1;
        const auto audioClipId = p.addAudioClip (audioTrackId, audioWav.getFullPathName().toStdString(), 1.0, 4.0);
        for (auto& c : audioTr->clips)
            if (c.id == audioClipId)
            {
                c.fadeInBeats = 0.5;
                c.fadeOutBeats = 0.75;
                c.gain = 0.85f;
            }

        // Channel 2 & 3: Two distinct MIDI parts (Keys & Bass) with levels & pan.
        p.mixer.emplace_back();
        p.mixer[2].name = "Keys";
        p.mixer[2].volume = 0.9f;
        p.mixer[2].pan = 0.4f;
        const auto keysInst = p.addInstrument ("Keys", model::InstrumentKind::synth);
        p.findInstrument (keysInst)->mixerChannel = 2;
        const auto keysTrack = p.addTrack ("Keys", model::TrackKind::midi);
        p.findTrack (keysTrack)->mixerChannel = 2;
        const auto pat1 = p.addPattern ("Keys Part");
        p.findPattern (pat1)->lengthSteps = 16;
        p.findPattern (pat1)->notes[keysInst] = {
            { p.newId(), 0.0, 1.0, 60, 0.8f },
            { p.newId(), 1.0, 1.0, 64, 0.7f },
            { p.newId(), 2.0, 2.0, 67, 0.9f }
        };
        (void) p.addPatternClip (keysTrack, pat1, 0.0);

        p.mixer.emplace_back();
        p.mixer[3].name = "Bass";
        p.mixer[3].volume = 0.82f;
        p.mixer[3].pan = -0.2f;
        const auto bassInst = p.addInstrument ("Bass", model::InstrumentKind::synth);
        p.findInstrument (bassInst)->mixerChannel = 3;
        const auto bassTrack = p.addTrack ("Bass", model::TrackKind::midi);
        p.findTrack (bassTrack)->mixerChannel = 3;
        const auto pat2 = p.addPattern ("Bass Part");
        p.findPattern (pat2)->lengthSteps = 16;
        p.findPattern (pat2)->notes[bassInst] = {
            { p.newId(), 0.0, 2.0, 36, 0.85f },
            { p.newId(), 2.0, 2.0, 43, 0.75f }
        };
        (void) p.addPatternClip (bassTrack, pat2, 4.0);

        return p;
    }
}

TEST_CASE ("F10 DAWproject round-trips tempo map, two MIDI parts, fades, media, levels, pan and unsupported inserts", "[dawproject][f10]")
{
    TempDir tmp;
    const auto wavFile = writeToneWav (tmp.dir.getChildFile ("lead.wav"), 2.0, 440.0);
    const auto wavSizeBefore = wavFile.getSize();
    const auto original = buildExchangeFixture (wavFile);

    CHECK (app::dawproject::hasUnsupportedDevices (original));

    const auto archive = tmp.dir.getChildFile ("session.dawproject");
    app::dawproject::CompatibilityReport exportRep;
    app::dawproject::ExportOptions exportOpts;
    exportOpts.renderUnsupportedFallbacks = true;
    REQUIRE (app::dawproject::exportDawProject (original, archive, exportRep, exportOpts).ok());
    REQUIRE (archive.existsAsFile());

    // Original media file untouched.
    CHECK (wavFile.getSize() == wavSizeBefore);

    // Export report lists mapped counts, fallback stem, and unsupported Mr Studio EQ explicitly.
    CHECK (exportRep.tracksMapped == 3);
    CHECK (exportRep.audioClipsMapped == 1);
    CHECK (exportRep.midiClipsMapped == 2);
    CHECK (exportRep.midiNotesMapped == 5);
    CHECK (exportRep.tempoChangesMapped == 2);
    CHECK (exportRep.fallbackStemsRendered == 1);
    CHECK (! exportRep.unsupportedFields.empty());
    CHECK (exportRep.toText().contains ("Mr Studio EQ"));

    // Verify standard DAWproject v1.0 ZIP entries (metadata.xml, project.xml, audio/...).
    {
        juce::ZipFile z (archive);
        CHECK (z.getIndexOfFileName ("metadata.xml") >= 0);
        CHECK (z.getIndexOfFileName ("project.xml") >= 0);
        CHECK (z.getIndexOfFileName ("audio/lead.wav") >= 0);
        bool hasFallbackAudio = false;
        for (int i = 0; i < z.getNumEntries(); ++i)
            if (z.getEntry (i)->filename.containsIgnoreCase ("fallback.wav"))
                hasFallbackAudio = true;
        CHECK (hasFallbackAudio);
    }

    // Import into a fresh project (media unpacked into fresh folder).
    model::Project imported;
    app::dawproject::CompatibilityReport importRep;
    const auto mediaDir = tmp.dir.getChildFile ("imported_media");
    REQUIRE (app::dawproject::importDawProject (archive, mediaDir, imported, importRep).ok());

    // Tempo & time signature round-trip accurately.
    CHECK (imported.bpm == Approx (120.0));
    REQUIRE (imported.tempoPoints.size() == 2);
    CHECK (imported.tempoPoints[0].beat == Approx (4.0));
    CHECK (imported.tempoPoints[0].bpm == Approx (96.0));
    CHECK (imported.tempoPoints[1].beat == Approx (8.0));
    CHECK (imported.tempoPoints[1].bpm == Approx (128.0));

    // Tracks (3 primary + 1 rendered fallback) & channel levels / pan round-trip accurately.
    CHECK (importRep.tracksMapped == 4);
    CHECK (importRep.midiClipsMapped == 2);
    CHECK (importRep.midiNotesMapped == 5);
    CHECK (importRep.audioClipsMapped == 2);   // original audio clip + rendered fallback clip
    CHECK (importRep.toText().contains ("Mr Studio EQ"));   // unsupported insert listed explicitly on import

    const model::Track* leadTr = nullptr;
    const model::Track* keysTr = nullptr;
    const model::Track* bassTr = nullptr;
    for (const auto& t : imported.tracks)
    {
        if (t.name == "Lead Audio") leadTr = &t;
        if (t.name == "Keys") keysTr = &t;
        if (t.name == "Bass") bassTr = &t;
    }
    REQUIRE (leadTr != nullptr);
    REQUIRE (keysTr != nullptr);
    REQUIRE (bassTr != nullptr);

    // Verify channel levels & pan.
    CHECK (imported.mixer[static_cast<size_t> (leadTr->mixerChannel)].volume == Approx (0.75f).margin (0.01f));
    CHECK (imported.mixer[static_cast<size_t> (leadTr->mixerChannel)].pan == Approx (-0.5f).margin (0.01f));
    CHECK (imported.mixer[static_cast<size_t> (keysTr->mixerChannel)].volume == Approx (0.9f).margin (0.01f));
    CHECK (imported.mixer[static_cast<size_t> (keysTr->mixerChannel)].pan == Approx (0.4f).margin (0.01f));
    CHECK (imported.mixer[static_cast<size_t> (bassTr->mixerChannel)].volume == Approx (0.82f).margin (0.01f));
    CHECK (imported.mixer[static_cast<size_t> (bassTr->mixerChannel)].pan == Approx (-0.2f).margin (0.01f));

    // Verify audio clip timing, fades, gain and extracted WAV readability.
    REQUIRE (leadTr->clips.size() == 1);
    const auto& ac = leadTr->clips[0];
    CHECK (ac.startBeat == Approx (1.0));
    CHECK (ac.lengthBeats == Approx (4.0));
    CHECK (ac.fadeInBeats == Approx (0.5));
    CHECK (ac.fadeOutBeats == Approx (0.75));
    CHECK (ac.gain == Approx (0.85f).margin (0.01f));
    CHECK (juce::File (juce::String::fromUTF8 (ac.audioFile.c_str())).existsAsFile());

    // Verify both MIDI parts' start beats and notes.
    REQUIRE (keysTr->clips.size() == 1);
    CHECK (keysTr->clips[0].startBeat == Approx (0.0));
    const auto* impKeysPat = imported.findPattern (keysTr->clips[0].patternId);
    REQUIRE (impKeysPat != nullptr);
    int totalKeysNotes = 0;
    for (const auto& [id, notes] : impKeysPat->notes)
        totalKeysNotes += static_cast<int> (notes.size());
    CHECK (totalKeysNotes == 3);

    REQUIRE (bassTr->clips.size() == 1);
    CHECK (bassTr->clips[0].startBeat == Approx (4.0));
    const auto* impBassPat = imported.findPattern (bassTr->clips[0].patternId);
    REQUIRE (impBassPat != nullptr);
    int totalBassNotes = 0;
    for (const auto& [id, notes] : impBassPat->notes)
        totalBassNotes += static_cast<int> (notes.size());
    CHECK (totalBassNotes == 2);
}

TEST_CASE ("F10 DAWproject rejects path traversal, malformed XML, oversized archives, never extracts scripts, reports missing media and cancels cleanly", "[dawproject][security][f10]")
{
    TempDir tmp;

    auto makeZip = [&tmp] (const juce::String& name, const std::vector<std::pair<juce::String, juce::String>>& entries)
    {
        juce::ZipFile::Builder b;
        for (const auto& [path, text] : entries)
            b.addEntry (new juce::MemoryInputStream (text.toRawUTF8(), text.getNumBytesAsUTF8(), true),
                        0, path, juce::Time::getCurrentTime());
        const auto f = tmp.dir.getChildFile (name);
        juce::FileOutputStream out (f);
        REQUIRE (b.writeToStream (out, nullptr));
        return f;
    };

    // 1. Path traversal rejected before writing anything.
    {
        const auto evil = makeZip ("traversal.dawproject", {
            { "project.xml", "<Project version=\"1.0\"/>" },
            { "../escape.wav", "RIFF" }
        });
        model::Project p;
        app::dawproject::CompatibilityReport rep;
        CHECK (app::dawproject::importDawProject (evil, tmp.dir.getChildFile ("out1"), p, rep).failed());
        CHECK_FALSE (tmp.dir.getParentDirectory().getChildFile ("escape.wav").exists());
    }

    // 2. Malformed XML rejected.
    {
        const auto badXml = makeZip ("malformed.dawproject", {
            { "project.xml", "<Project><Unclosed" }
        });
        model::Project p;
        app::dawproject::CompatibilityReport rep;
        CHECK (app::dawproject::importDawProject (badXml, tmp.dir.getChildFile ("out2"), p, rep).failed());
    }

    // 3. Size & entry limits enforced.
    {
        const auto big = makeZip ("limits.dawproject", {
            { "project.xml", "<Project version=\"1.0\"/>" },
            { "audio/a.wav", juce::String::repeatedString ("A", 4096) }
        });
        model::Project p;
        app::dawproject::CompatibilityReport rep;
        app::dawproject::ImportOptions opts;
        opts.limits.maxUncompressedBytes = 512;
        CHECK (app::dawproject::importDawProject (big, tmp.dir.getChildFile ("out3"), p, rep, opts).failed());

        opts.limits.maxUncompressedBytes = 1024 * 1024;
        opts.limits.maxEntries = 1;
        CHECK (app::dawproject::importDawProject (big, tmp.dir.getChildFile ("out3b"), p, rep, opts).failed());
    }

    // 4. Executable/script entry is NEVER extracted or executed, AND missing media is explicitly reported.
    {
        const juce::String xml =
            "<Project version=\"1.0\">"
            "  <Transport><Tempo id=\"tempo\" value=\"110\" unit=\"bpm\"/></Transport>"
            "  <Structure><Track id=\"t1\" name=\"Vox\" contentType=\"audio\"><Channel id=\"c1\" role=\"regular\"/></Track></Structure>"
            "  <Arrangement id=\"arr\"><Lanes timeUnit=\"beats\"><Lanes track=\"t1\" timeUnit=\"beats\">"
            "    <Clips><Clip name=\"Miss\" time=\"0\" duration=\"4\"><Audio channels=\"2\" sampleRate=\"48000\" duration=\"2\">"
            "      <File path=\"audio/missing.wav\" external=\"false\"/></Audio></Clip></Clips>"
            "  </Lanes></Lanes></Arrangement>"
            "</Project>";
        const auto archive = makeZip ("script_and_missing.dawproject", {
            { "project.xml", xml },
            { "scripts/payload.bat", "@echo pwned" }
        });
        model::Project p;
        app::dawproject::CompatibilityReport rep;
        const auto outDir = tmp.dir.getChildFile ("out4");
        REQUIRE (app::dawproject::importDawProject (archive, outDir, p, rep).ok());
        CHECK_FALSE (outDir.getChildFile ("scripts/payload.bat").exists());
        CHECK (rep.missingMedia.size() == 1);
        CHECK (rep.missingMedia[0] == "audio/missing.wav");
        CHECK (rep.toText().contains ("never executed"));
        CHECK (rep.toText().contains ("payload.bat"));
    }

    // 5. Cooperative cancellation leaves no partial export archive and cleans up import.
    {
        std::atomic<bool> cancelFlag { true };
        const auto dest = tmp.dir.getChildFile ("cancelled.dawproject");
        app::dawproject::ExportOptions eOpts;
        eOpts.cancel = &cancelFlag;
        app::dawproject::CompatibilityReport eRep;
        model::Project p;
        CHECK (app::dawproject::exportDawProject (p, dest, eRep, eOpts).failed());
        CHECK (eRep.cancelled);
        CHECK_FALSE (dest.exists());

        const auto valid = makeZip ("valid.dawproject", { { "project.xml", "<Project version=\"1.0\"/>" } });
        app::dawproject::ImportOptions iOpts;
        iOpts.cancel = &cancelFlag;
        app::dawproject::CompatibilityReport iRep;
        CHECK (app::dawproject::importDawProject (valid, tmp.dir.getChildFile ("out5"), p, iRep, iOpts).failed());
        CHECK (iRep.cancelled);
    }
}

namespace
{
    /** Four audio tracks, each with effects: two share a name, one sits in a muted folder, one feeds a reverb send. */
    model::Project buildFallbackSong (const TempDir& tmp, double seconds)
    {
        model::Project p;
        p.bpm = 120.0;
        while (p.mixer.size() < 6)
            p.mixer.emplace_back();
        const auto folder = p.addTrack ("Vocals", model::TrackKind::folder);
        for (int i = 1; i <= 4; ++i)
        {
            const auto wav = writeToneWav (tmp.dir.getChildFile ("t" + juce::String (i) + ".wav"), seconds, 110.0 * i);
            const auto id = p.addTrack (i <= 2 ? "Double" : "Track " + std::to_string (i), model::TrackKind::audio);
            p.findTrack (id)->mixerChannel = i;
            REQUIRE (p.addEffect (i, "compressor") != model::invalidId);
            REQUIRE (p.addEffect (i, "studioEq") != model::invalidId);
            (void) p.addAudioClip (id, wav.getFullPathName().toStdString(), 0.0, seconds * 2.0);
            if (i == 3)
                p.findTrack (id)->folder = folder;
        }
        p.mixer[5].name = "Reverb";
        REQUIRE (p.addEffect (5, "reverb") != model::invalidId);
        p.mixer[4].sends.push_back ({ 5, 0.5f });
        return p;
    }

    juce::AudioBuffer<float> readWav (std::unique_ptr<juce::InputStream> in)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (in.release(), true));
        REQUIRE (r != nullptr);
        juce::AudioBuffer<float> b (2, static_cast<int> (r->lengthInSamples));
        r->read (&b, 0, b.getNumSamples(), 0, true, true);
        return b;
    }
}

TEST_CASE ("DAWproject fallback stems sound like the song's own track stems, one per track", "[dawproject][fallback]")
{
    TempDir tmp;
    const auto song = buildFallbackSong (tmp, 2.0);

    app::ExportOptions stems;
    stems.stems = app::StemMode::tracks;
    stems.masterEffectsOnStems = true;
    stems.tailSeconds = 1.0;
    stems.dither = false;
    stems.stemNames = "{n}";
    REQUIRE (app::exportSong (song, tmp.dir.getChildFile ("mix.wav"), stems).result.ok());

    auto exported = song;
    exported.tracks[0].muted = true;   // a muted folder must not silence the track inside it
    app::dawproject::ExportOptions options;
    options.renderUnsupportedFallbacks = true;
    app::dawproject::CompatibilityReport report;
    const auto archive = tmp.dir.getChildFile ("song.dawproject");
    REQUIRE (app::dawproject::exportDawProject (exported, archive, report, options).ok());
    CHECK (report.fallbackStemsRendered == 4);
    CHECK (report.warnings.empty());

    juce::ZipFile zip (archive);
    const char* names[] { "audio/Double_fallback.wav", "audio/Double_fallback_2.wav", "audio/Track 3_fallback.wav", "audio/Track 4_fallback.wav" };
    for (int i = 0; i < 4; ++i)
    {
        INFO (names[i]);
        const int index = zip.getIndexOfFileName (names[i]);
        REQUIRE (index >= 0);
        const auto got = readWav (std::unique_ptr<juce::InputStream> (zip.createStreamForEntry (index)));
        const auto want = readWav (tmp.dir.getChildFile ("0" + juce::String (i + 1) + ".wav").createInputStream());
        CHECK (want.getMagnitude (0, want.getNumSamples()) > 0.05f);
        REQUIRE (std::abs (got.getNumSamples() - want.getNumSamples()) <= 1);
        float worst = 0.0f;
        for (int s = 0; s < std::min (got.getNumSamples(), want.getNumSamples()); ++s)
            worst = std::max (worst, std::abs (got.getSample (0, s) - want.getSample (0, s)));
        CHECK (worst < 1.0e-4f);
    }
}

TEST_CASE ("DAWproject export reports progress in order and can be cancelled in every step without leaving files", "[dawproject][progress]")
{
    TempDir tmp;
    const auto song = buildFallbackSong (tmp, 4.0);
    const auto archive = tmp.dir.getChildFile ("out").getChildFile ("song.dawproject");

    std::vector<std::pair<float, juce::String>> seen;
    app::dawproject::ExportOptions options;
    options.renderUnsupportedFallbacks = true;
    options.progress = [&] (float p, const juce::String& stage) { seen.emplace_back (p, stage); };
    app::dawproject::CompatibilityReport report;
    REQUIRE (app::dawproject::exportDawProject (song, archive, report, options).ok());
    REQUIRE (seen.size() > 20);
    for (size_t i = 1; i < seen.size(); ++i)
        REQUIRE (seen[i].first >= seen[i - 1].first);
    CHECK (seen.back().first == Approx (1.0f));
    REQUIRE (archive.deleteFile());

    for (const auto* step : { "Rendering Double (2 of 4)", "Packing t1.wav" })
    {
        INFO (step);
        std::atomic<bool> cancel { false };
        options.cancel = &cancel;
        options.progress = [&] (float, const juce::String& stage) { if (stage == step) cancel = true; };
        CHECK (app::dawproject::exportDawProject (song, archive, report, options).failed());
        CHECK (cancel.load());
        CHECK (report.cancelled);
        CHECK (archive.getParentDirectory().getNumberOfChildFiles (juce::File::findFiles) == 0);
    }
}

TEST_CASE ("DAWproject export stops with an error when an audio file ends early, instead of waiting forever", "[dawproject][progress]")
{
    TempDir tmp;
    const auto song = buildFallbackSong (tmp, 4.0);
    const auto archive = tmp.dir.getChildFile ("song.dawproject");
    app::dawproject::ExportOptions options;
    options.progress = [&] (float, const juce::String& stage)
    {
        if (stage != "Packing t1.wav")
            return;
        juce::FileOutputStream shorter (tmp.dir.getChildFile ("t2.wav"));   // as when a sync app swaps the file
        (void) shorter.setPosition (1000);
        (void) shorter.truncate();
    };
    app::dawproject::CompatibilityReport report;
    const auto r = app::dawproject::exportDawProject (song, archive, report, options);
    CHECK (r.failed());
    CHECK_FALSE (report.cancelled);
    CHECK_FALSE (archive.exists());
}
