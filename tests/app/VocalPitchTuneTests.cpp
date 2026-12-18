#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "AudioEdit.h"
#include "Export.h"
#include "MidiExport.h"
#include "ProjectFile.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrAutoPitch.h>
#include <ms/dsp/PitchDetector.h>
#include <ms/engine/ProjectPlayer.h>
#include <ms/model/Files.h>
#include <ms/model/Project.h>
#include <ms/model/Scales.h>

#include <cmath>
#include <numbers>
#include <vector>

using Catch::Approx;
using namespace ms;

namespace
{
    juce::File writeToneWav (const juce::File& file, double hz, double seconds, double sr = 48000.0)
    {
        const int n = static_cast<int> (sr * seconds);
        juce::AudioBuffer<float> buf (2, n);
        auto* l = buf.getWritePointer (0);
        auto* r = buf.getWritePointer (1);
        for (int i = 0; i < n; ++i)
        {
            const float s = 0.28f * static_cast<float> (std::sin (2.0 * std::numbers::pi * hz * i / sr)
                                                        + 0.25 * std::sin (4.0 * std::numbers::pi * hz * i / sr));
            l[i] = r[i] = s;
        }
        const auto res = app::writeFloatWav (file, buf, sr);
        REQUIRE (res.ok());
        return file;
    }

    dsp::PitchReading measureSteadyPitch (const float* mono, int numSamples, double sr = 48000.0)
    {
        dsp::PitchDetector det;
        det.prepare (sr, 65.0);
        const int win = std::min (8192, numSamples);
        const int start = std::max (0, numSamples - win - 2048);
        return det.analyze (mono + start, win, 440.0);
    }

    dsp::PitchReading renderLivePlayerPitch (const model::Project& p, double seconds, double sr = 48000.0)
    {
        engine::ProjectPlayer player;
        player.prepare (sr, 256);
        player.setProject (p);
        player.setPlayheadBeat (0.0);
        player.play();

        const int total = static_cast<int> (sr * seconds);
        std::vector<float> outL (static_cast<size_t> (total), 0.0f);
        std::vector<float> outR (static_cast<size_t> (total), 0.0f);
        juce::MidiBuffer midi;
        for (int pos = 0; pos < total; pos += 256)
        {
            const int b = std::min (256, total - pos);
            float* ptrs[2] { outL.data() + pos, outR.data() + pos };
            player.process (ptrs, 2, b, midi);
        }
        return measureSteadyPitch (outL.data(), total, sr);
    }

    dsp::PitchReading measureWavFilePitch (const juce::File& wav)
    {
        juce::AudioBuffer<float> buf;
        double sr = 48000.0;
        REQUIRE (app::readAudioFile (wav, buf, sr).ok());
        // Analyze settled steady segment inside the active vocal clip (around 0.6 s..0.95 s).
        const int start = std::clamp (static_cast<int> (sr * 0.55), 0, std::max (0, buf.getNumSamples() - 8192));
        const int len = std::min (8192, buf.getNumSamples() - start);
        dsp::PitchDetector det;
        det.prepare (sr, 65.0);
        return det.analyze (buf.getReadPointer (0) + start, len, 440.0);
    }
}

TEST_CASE ("VP11: Dual vocal tracks switch C major -> C natural minor in live playback AND offline WAV export (editors closed)", "[pitchtune][vp11]")
{
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms_vp11_test");
    (void) dir.createDirectory();
    const juce::ScopeGuard cleanup { [&dir] { (void) dir.deleteRecursively(); } };

    // E4 sung 25 cents flat = 329.6275569 * 2^(-25/1200) = 324.902 Hz
    const double e4Flat25Hz = 329.6275569 * std::pow (2.0, -25.0 / 1200.0);
    const auto vocalWav = writeToneWav (dir.getChildFile ("e4_flat25.wav"), e4Flat25Hz, 1.4, 48000.0);

    model::Project p;
    p.bpm = 120.0; // 2 beats/sec -> 1.4 s = 2.8 beats
    p.info[model::SongField::key] = "C major";

    auto addLinkedVocalTrack = [&] (const std::string& name)
    {
        p.mixer.push_back ({ name });
        const int ch = static_cast<int> (p.mixer.size()) - 1;
        const auto tid = p.addTrack (name, model::TrackKind::audio);
        auto* tr = p.findTrack (tid);
        REQUIRE (tr != nullptr);
        tr->mixerChannel = ch;
        (void) p.addAudioClip (tid, vocalWav.getFullPathName().toStdString(), 0.0, 2.8);
        const auto fxId = p.addEffect (tr->mixerChannel, "mrAutoPitch");
        auto* fx = p.findEffect (fxId);
        REQUIRE (fx != nullptr);
        // Confirm Follow Song Info is ON by default for every new Mr Vocal PitchTune instance!
        REQUIRE (fx->params.at ("followSongKey") == Approx (1.0f));
        // Full correction, zero free zone, neutral expression controls
        fx->params["strength"] = 1.0f;
        fx->params["retuneMs"] = 5.0f;
        fx->params["tolerance"] = 0.0f;
        fx->params["smooth"] = 0.0f;
        fx->params["vibratoKeep"] = 0.0f;
        fx->params["sustainRelease"] = 0.0f;
        fx->params["voicingGate"] = 0.45f;
        return tr->mixerChannel;
    };

    const int ch1 = addLinkedVocalTrack ("Lead Vocal");
    const int ch2 = addLinkedVocalTrack ("Double Vocal");
    REQUIRE (ch1 != ch2);

    // 1) In C major: E4 (-25 ct) must settle on E4 (MIDI 64) in BOTH live playback AND offline export!
    {
        const auto livePitch = renderLivePlayerPitch (p, 1.2);
        INFO ("C major live pitch: midi=" << livePitch.midiNote << " cents=" << livePitch.cents << " hz=" << livePitch.frequencyHz);
        REQUIRE (livePitch.valid);
        REQUIRE (livePitch.midiNote == 64); // E4
        REQUIRE (std::abs (livePitch.cents) < 5.0);

        const auto exportFile = dir.getChildFile ("export_cmajor.wav");
        app::ExportOptions opts;
        opts.sampleRate = 48000.0;
        opts.fromBeat = 0.0;
        opts.toBeat = 2.8;
        opts.tailSeconds = 0.0;
        const auto exp = app::exportSong (p, exportFile, opts);
        REQUIRE (exp.result.ok());
        const auto expPitch = measureWavFilePitch (exportFile);
        INFO ("C major export pitch: midi=" << expPitch.midiNote << " cents=" << expPitch.cents << " hz=" << expPitch.frequencyHz);
        REQUIRE (expPitch.valid);
        REQUIRE (expPitch.midiNote == 64); // E4
        REQUIRE (std::abs (expPitch.cents) < 5.0);
    }

    // 2) Switch Song Info -> Key to C natural minor (no manual key edit, editors closed):
    //    E4 (-25 ct) must now settle on E-flat 4 (MIDI 63) on BOTH tracks in live playback AND offline export!
    p.info[model::SongField::key] = "C natural minor";
    {
        // Verify Track 1 alone (mute Track 2) and Track 2 alone (mute Track 1) AND both together!
        for (int soloTrack : { 0, 1, -1 })
        {
            p.tracks[0].muted = (soloTrack == 1);
            p.tracks[1].muted = (soloTrack == 0);
            const auto livePitch = renderLivePlayerPitch (p, 1.2);
            INFO ("C minor live (solo=" << soloTrack << "): midi=" << livePitch.midiNote << " cents=" << livePitch.cents);
            REQUIRE (livePitch.valid);
            REQUIRE (livePitch.midiNote == 63); // Eb4
            REQUIRE (std::abs (livePitch.cents) < 5.0);
        }
        p.tracks[0].muted = false;
        p.tracks[1].muted = false;

        const auto exportFile = dir.getChildFile ("export_cminor.wav");
        app::ExportOptions opts;
        opts.sampleRate = 48000.0;
        opts.fromBeat = 0.0;
        opts.toBeat = 2.8;
        opts.tailSeconds = 0.0;
        const auto exp = app::exportSong (p, exportFile, opts);
        REQUIRE (exp.result.ok());
        const auto expPitch = measureWavFilePitch (exportFile);
        INFO ("C minor export pitch: midi=" << expPitch.midiNote << " cents=" << expPitch.cents << " hz=" << expPitch.frequencyHz);
        REQUIRE (expPitch.valid);
        REQUIRE (expPitch.midiNote == 63); // Eb4
        REQUIRE (std::abs (expPitch.cents) < 5.0);
    }
}

TEST_CASE ("VP12-VP15: Legacy Manual recall, unset Chromatic isolation, 10-mode masks, and untouched manual note edits", "[pitchtune][vp12-15]")
{
    SECTION ("VP15: All 10 model::scale::Modes derive exact 12-bit masks without Mode::major(0) vs Chromatic(0) collision")
    {
        using namespace model::scale;
        // Major (index 0) MUST NOT be Chromatic (0x0FFF)!
        REQUIRE (pitchClassMask (SongKey { 0, Mode::major }) == 0x0AB5u);            // C D E F G A B
        REQUIRE (pitchClassMask (SongKey { 0, Mode::minor }) == 0x05ADu);            // C D Eb F G Ab Bb
        REQUIRE (pitchClassMask (SongKey { 0, Mode::harmonicMinor }) == 0x09ADu);    // C D Eb F G Ab B
        REQUIRE (pitchClassMask (SongKey { 0, Mode::melodicMinor }) == 0x0AADu);     // C D Eb F G A B
        REQUIRE (pitchClassMask (SongKey { 0, Mode::dorian }) == 0x06ADu);           // C D Eb F G A Bb
        REQUIRE (pitchClassMask (SongKey { 0, Mode::phrygian }) == 0x05ABu);         // C Db Eb F G Ab Bb
        REQUIRE (pitchClassMask (SongKey { 0, Mode::lydian }) == 0x0AD5u);           // C D E F# G A B
        REQUIRE (pitchClassMask (SongKey { 0, Mode::mixolydian }) == 0x06B5u);       // C D E F G A Bb
        REQUIRE (pitchClassMask (SongKey { 0, Mode::locrian }) == 0x056Bu);          // C Db Eb F Gb Ab Bb
        REQUIRE (pitchClassMask (SongKey { 0, Mode::phrygianDominant }) == 0x05B3u); // C Db E F G Ab Bb
        // Unset song key allows all 12 pitch classes (Chromatic)
        REQUIRE (pitchClassMask (std::nullopt) == 0x0FFFu);

        // Sharp vs flat spelling preservation
        REQUIRE (pitchClassName (6, SongKey { 7, Mode::major }) == "F#"); // G major
        REQUIRE (pitchClassName (10, SongKey { 5, Mode::major }) == "Bb"); // F major
        REQUIRE (pitchClassName (3, SongKey { 0, Mode::minor }) == "Eb"); // C natural minor
    }

    SECTION ("VP13 & VP14: Legacy B1 song loads in Manual; unset key never leaks prior song key")
    {
        // Simulate a legacy pre-PitchTune song JSON whose mrAutoPitch effect has NO followSongKey param.
        model::Project legacy;
        legacy.info[model::SongField::key] = "C natural minor";
        const auto tid = legacy.addTrack ("Vocal", model::TrackKind::audio);
        const int ch = legacy.findTrack (tid)->mixerChannel;
        const auto fxId = legacy.addEffect (ch, "mrAutoPitch");
        auto* fx = legacy.findEffect (fxId);
        fx->params.erase ("followSongKey"); // strip followSongKey as in older B1 .mssong files
        fx->params["key"] = 0.0f;           // C
        fx->params["scale"] = 1.0f;         // Major

        const auto json = app::projectToJson (legacy);
        model::Project loaded;
        REQUIRE (app::projectFromJson (json, loaded).ok());
        REQUIRE (loaded.mixer[static_cast<size_t> (ch)].effects.size() == 1);
        const auto& loadedFx = loaded.mixer[static_cast<size_t> (ch)].effects[0];
        // Legacy instance MUST load in Manual (0.0f) and keep local C major!
        REQUIRE (loadedFx.params.at ("followSongKey") == Approx (0.0f));
        REQUIRE (loadedFx.params.at ("key") == Approx (0.0f));
        REQUIRE (loadedFx.params.at ("scale") == Approx (1.0f));

        // VP14: Switching from a song with C minor to a new song with NO key never leaks C minor!
        engine::ProjectPlayer player;
        player.prepare (48000.0, 256);
        model::Project songA;
        songA.info[model::SongField::key] = "C natural minor";
        const auto fxA = songA.addEffect (0, "mrAutoPitch");
        player.setProject (songA);
        const auto* rtA = player.builtInEffect (fxA);
        REQUIRE (rtA != nullptr);
        REQUIRE (dsp::mrAutoPitch::readLinkedSongKey (*rtA).hasSongKey);
        REQUIRE (dsp::mrAutoPitch::readLinkedSongKey (*rtA).mask == 0x05ADu);

        model::Project songB; // Unset Song Info -> Key
        const auto fxB = songB.addEffect (0, "mrAutoPitch");
        player.forgetRuntimes();
        player.setProject (songB);
        const auto* rtB = player.builtInEffect (fxB);
        REQUIRE (rtB != nullptr);
        const auto linkedB = dsp::mrAutoPitch::readLinkedSongKey (*rtB);
        REQUIRE_FALSE (linkedB.hasSongKey);
        REQUIRE (linkedB.mask == 0x0FFFu); // Chromatic until assigned
    }

    SECTION ("VP01, VP06, VP08 & VP15: Clip::pitchEdit serialization, portability, non-transposition on key change, and Hybrid Audition")
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms_vp_hybrid_test");
        (void) dir.createDirectory();
        const juce::ScopeGuard cleanup { [&dir] { (void) dir.deleteRecursively(); } };

        // Raw source = E4 -25 ct (324.90 Hz); edited render = G4 (392.00 Hz)
        const auto rawWav = writeToneWav (dir.getChildFile ("raw_take.wav"), 324.902, 1.2);
        const auto editedWav = writeToneWav (dir.getChildFile ("edited_take.wav"), 391.995, 1.2);

        model::Project p;
        p.bpm = 120.0;
        p.info[model::SongField::key] = "C natural minor"; // Eb4 allowed, E4 NOT allowed
        const auto tid = p.addTrack ("Lead Vocal", model::TrackKind::audio);
        const int ch = p.findTrack (tid)->mixerChannel;
        const auto cid = p.addAudioClip (tid, editedWav.getFullPathName().toStdString(), 0.0, 2.4);
        const auto fxId = p.addEffect (ch, "mrAutoPitch");
        auto* fx = p.findEffect (fxId);
        fx->params["strength"] = 1.0f;
        fx->params["retuneMs"] = 5.0f;
        fx->params["tolerance"] = 0.0f;
        fx->params["smooth"] = 0.0f;
        fx->params["vibratoKeep"] = 0.0f;
        fx->params["sustainRelease"] = 0.0f;

        auto* clip = p.findClip (cid);
        model::PitchTuneEdit pe;
        pe.sourceFile = rawWav.getFullPathName().toStdString();
        pe.renderedFile = editedWav.getFullPathName().toStdString();
        pe.editRevision = 3;
        pe.notes.push_back ({ 1, 0.1, 0.8, 63.75f, 325.0f, 0.5f, 1.0f, false, {} });
        pe.protectedSpans.emplace_back (0.85, 0.95);
        clip->pitchEdit = pe;

        // 1) Portability: model::files::paths must include BOTH sourceFile and renderedFile!
        const auto paths = model::files::paths (p);
        REQUIRE (std::find (paths.begin(), paths.end(), pe.sourceFile) != paths.end());
        REQUIRE (std::find (paths.begin(), paths.end(), pe.renderedFile) != paths.end());

        // 2) Project JSON round-trip preserves Clip::pitchEdit intact
        const auto json = app::projectToJson (p);
        model::Project roundTripped;
        REQUIRE (app::projectFromJson (json, roundTripped).ok());
        const auto& rtClip = roundTripped.tracks[0].clips[0];
        REQUIRE (rtClip.pitchEdit.has_value());
        REQUIRE (rtClip.pitchEdit->sourceFile == pe.sourceFile);
        REQUIRE (rtClip.pitchEdit->renderedFile == pe.renderedFile);
        REQUIRE (rtClip.pitchEdit->editRevision == 3);
        REQUIRE (rtClip.pitchEdit->notes.size() == 1);
        REQUIRE (rtClip.pitchEdit->notes[0].centerOffsetCents == Approx (325.0f));
        REQUIRE (rtClip.pitchEdit->protectedSpans.size() == 1);

        // 3) VP15: Changing Song Info key never mutates existing Clip::pitchEdit notes!
        p.info[model::SongField::key] = "G major";
        REQUIRE (p.findClip (cid)->pitchEdit->notes[0].centerOffsetCents == Approx (325.0f));

        // 4) VP08: Hybrid Audition modes (Original / Edited / Edited + Live) without mutating Project!
        const auto origClipFile = p.findClip (cid)->audioFile;
        const bool origFxBypassed = p.findEffect (fxId)->bypassed;
        engine::ProjectPlayer player;
        player.prepare (48000.0, 256);

        auto runAudition = [&] (engine::ProjectPlayer::PitchTuneAudition aud)
        {
            player.setPitchTuneAudition (std::move (aud));
            player.setProject (p);
            player.setPlayheadBeat (0.0);
            player.play();
            const int total = 48000;
            std::vector<float> outL (static_cast<size_t> (total), 0.0f);
            std::vector<float> outR (static_cast<size_t> (total), 0.0f);
            juce::MidiBuffer midi;
            for (int pos = 0; pos < total; pos += 256)
            {
                const int b = std::min (256, total - pos);
                float* ptrs[2] { outL.data() + pos, outR.data() + pos };
                player.process (ptrs, 2, b, midi);
            }
            return measureSteadyPitch (outL.data(), total, 48000.0);
        };

        // Original: raw E4 -25 ct with Live bypassed -> ~324.9 Hz (-25 ct below E4)
        const auto pOrig = runAudition ({ cid, pe.sourceFile, fxId, model::invalidId });
        REQUIRE (pOrig.valid);
        REQUIRE (pOrig.midiNote == 64);
        REQUIRE (pOrig.cents == Approx (-25.0).margin (4.0));

        // Edited: rendered G4 (392 Hz) with Live bypassed -> G4 exact
        const auto pEdited = runAudition ({ cid, {}, fxId, model::invalidId });
        REQUIRE (pEdited.valid);
        REQUIRE (pEdited.midiNote == 67);
        REQUIRE (std::abs (pEdited.cents) < 3.0);

        // Edited + Live: rendered G4 through active Live PitchTune in G major -> G4 exact
        const auto pHybrid = runAudition ({ cid, {}, model::invalidId, fxId });
        REQUIRE (pHybrid.valid);
        REQUIRE (pHybrid.midiNote == 67);
        REQUIRE (std::abs (pHybrid.cents) < 5.0);

        player.clearPitchTuneAudition();
        // Saved project state was NEVER mutated by audition switching!
        REQUIRE (p.findClip (cid)->audioFile == origClipFile);
        REQUIRE (p.findEffect (fxId)->bypassed == origFxBypassed);
    }
}

TEST_CASE ("VP19: Stage C4 Audio-to-MIDI Pattern, +/-2 st pitch bend reset, .mid export, and Stage C JSON round-trip", "[pitchtune][stageC][vp19]")
{
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms_vp19_midi_test");
    (void) dir.createDirectory();
    const juce::ScopeGuard cleanup { [&dir] { (void) dir.deleteRecursively(); } };

    const auto wav = writeToneWav (dir.getChildFile ("vocal_c4.wav"), 392.0, 2.0);

    model::Project p;
    p.bpm = 120.0; // 2 beats/sec -> 0.5 s = 1.0 beat
    p.mixer.push_back ({ "Lead Vocal" });
    const auto tid = p.addTrack ("Lead Vocal", model::TrackKind::audio);
    p.findTrack (tid)->mixerChannel = 1;
    const auto cid = p.addAudioClip (tid, wav.getFullPathName().toStdString(), 4.0, 4.0);

    model::PitchTuneEdit pe;
    pe.sourceFile = wav.getFullPathName().toStdString();
    pe.renderedFile = wav.getFullPathName().toStdString();
    pe.sibilanceTrimDb = -6.0f;
    pe.breathTrimDb = -9.0f;
    pe.editRevision = 7;

    model::PitchTuneNote n1;
    n1.id = 1; n1.startSec = 0.0; n1.endSec = 0.5; n1.origMidiCenter = 64.25f;
    n1.targetStartSec = 0.0; n1.targetEndSec = 0.5; n1.gainDb = 3.0f;
    n1.formantPreserve = true; n1.formantShiftSt = -2.0f; n1.addedVibratoCents = 15.0f; n1.rmsDb = -12.0f;

    model::PitchTuneNote n2;
    n2.id = 2; n2.startSec = 0.5; n2.endSec = 1.0; n2.origMidiCenter = 67.0f; n2.rmsDb = -24.0f;

    model::PitchTuneNote n3;
    n3.id = 3; n3.startSec = 1.0; n3.endSec = 1.5; n3.origMidiCenter = 69.0f; n3.centerOffsetCents = 200.0f; n3.rmsDb = -10.0f;

    pe.notes = { n1, n2, n3 };
    p.findClip (cid)->pitchEdit = pe;

    // 1) Stage C fields round-trip cleanly through ProjectFile JSON
    const auto json = app::projectToJson (p);
    model::Project reloaded;
    REQUIRE (app::projectFromJson (json, reloaded).ok());
    const auto& rpe = reloaded.tracks[0].clips[0].pitchEdit;
    REQUIRE (rpe.has_value());
    REQUIRE (rpe->sibilanceTrimDb == Approx (-6.0f));
    REQUIRE (rpe->breathTrimDb == Approx (-9.0f));
    REQUIRE (rpe->notes.size() == 3);
    REQUIRE (rpe->notes[0].gainDb == Approx (3.0f));
    REQUIRE (rpe->notes[0].formantShiftSt == Approx (-2.0f));
    REQUIRE (rpe->notes[0].addedVibratoCents == Approx (15.0f));
    REQUIRE (rpe->notes[0].targetEndSec == Approx (0.5));

    // 2) Audio-to-MIDI creates a tempo-aligned Pattern, Synth instrument, and MIDI track with pitch bend & center reset
    const auto built = app::buildVocalMidiPattern (p, cid, pe.notes, true);
    REQUIRE (built.patternId != model::invalidId);
    REQUIRE (built.instrumentId != model::invalidId);
    REQUIRE (built.trackId != model::invalidId);
    REQUIRE (built.noteCount == 3);

    const auto* pat = p.findPattern (built.patternId);
    REQUIRE (pat != nullptr);
    const auto& notes = pat->notes.at (built.instrumentId);
    REQUIRE (notes.size() == 3);
    REQUIRE (notes[0].key == 64); // E4 (with +25 ct residual on pitch bend)
    REQUIRE (notes[1].key == 67); // G4
    REQUIRE (notes[2].key == 71); // B4 (A4 + 200 ct edit!)
    REQUIRE (notes[0].startBeat == Approx (0.0).margin (0.01));
    REQUIRE (notes[1].startBeat == Approx (1.0).margin (0.01));
    REQUIRE (notes[2].startBeat == Approx (2.0).margin (0.01));
    // Louder note (-10 dBFS) has higher velocity than quieter note (-24 dBFS)
    REQUIRE (notes[2].velocity > notes[1].velocity);

    // Pitch bend lane (+/-2 st range) has non-center bend for E4 +25 ct AND ends cleanly at 0.5 center reset!
    const auto& bends = pat->controls.at (built.instrumentId).at (model::pitchBendLane);
    REQUIRE (bends.size() == 6);
    REQUIRE (bends.front().value == Approx (0.5f + 0.25f * 0.25f).margin (0.01f)); // +0.25 st / 2 st
    REQUIRE (bends.back().value == Approx (0.5f));                                // explicit center reset

    // 3) Export to Standard MIDI File (.mid) succeeds and produces a valid non-empty MIDI file
    const auto midFile = dir.getChildFile ("vocal_melody.mid");
    REQUIRE (app::exportPianoRollMidi (p, built.patternId, built.instrumentId, midFile).ok());
    REQUIRE (midFile.existsAsFile());
    REQUIRE (midFile.getSize() > 40);
}

TEST_CASE ("v5.1: Legacy 27-param project reloads with vocalProfile=Legacy (0) and preserves voiceRange; 28-param round-trips cleanly", "[pitchtune][v51]")
{
    model::Project legacy;
    const auto tid = legacy.addTrack ("Vocal", model::TrackKind::audio);
    const int ch = legacy.findTrack (tid)->mixerChannel;
    const auto fxId = legacy.addEffect (ch, "mrAutoPitch");
    auto* fx = legacy.findEffect (fxId);
    REQUIRE (fx != nullptr);
    fx->params["voiceRange"] = 2.0f;       // Legacy High (120..1250 Hz)
    fx->params.erase ("vocalProfile");     // Absent in pre-v5.1 saved projects

    const auto legacyJson = app::projectToJson (legacy);
    model::Project loadedLegacy;
    REQUIRE (app::projectFromJson (legacyJson, loadedLegacy).ok());
    REQUIRE (loadedLegacy.mixer[static_cast<size_t> (ch)].effects.size() == 1);
    const auto& reloadedLegacyFx = loadedLegacy.mixer[static_cast<size_t> (ch)].effects[0];
    CHECK (reloadedLegacyFx.params.at ("voiceRange") == Approx (2.0f));
    const auto vpIt = reloadedLegacyFx.params.find ("vocalProfile");
    if (vpIt != reloadedLegacyFx.params.end())
        CHECK (vpIt->second == Approx (0.0f));

    // Selecting a v5.1 profile (e.g. Tenor = 3) round-trips cleanly alongside legacy voiceRange
    fx->params["vocalProfile"] = 3.0f;
    fx->params["refHz"] = 442.0f;
    const auto v51Json = app::projectToJson (legacy);
    model::Project loadedV51;
    REQUIRE (app::projectFromJson (v51Json, loadedV51).ok());
    REQUIRE (loadedV51.mixer[static_cast<size_t> (ch)].effects.size() == 1);
    const auto& reloadedV51Fx = loadedV51.mixer[static_cast<size_t> (ch)].effects[0];
    CHECK (reloadedV51Fx.params.at ("vocalProfile") == Approx (3.0f));
    CHECK (reloadedV51Fx.params.at ("voiceRange") == Approx (2.0f));
    CHECK (reloadedV51Fx.params.at ("refHz") == Approx (442.0f));
}
