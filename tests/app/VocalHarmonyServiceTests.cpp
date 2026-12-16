#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "VocalHarmonyService.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <cmath>

using namespace ms::model;
using namespace ms::model::vocalHarmony;
using namespace ms::app;

namespace
{
    void writeVocalLeadFixture (const juce::File& file, double sr, double totalSeconds)
    {
        const int total = static_cast<int> (std::llround (sr * totalSeconds));
        juce::AudioBuffer<float> buf (1, total);
        buf.clear();

        // Verse (0.0..1.0s): voiced C4 (261.63 Hz)
        // Chorus (1.0..2.0s): voiced E4 (329.63 Hz) held across C -> Am boundary at 1.5s
        // Trailing sibilant/silence (2.0..2.4s): very quiet noise
        const double twoPi = 6.283185307179586;
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            double sample = 0.0;
            if (t >= 0.05 && t <= 0.95)
            {
                const double f0 = 261.6255653005986; // C4
                sample = 0.35 * std::sin (twoPi * f0 * t)
                       + 0.18 * std::sin (twoPi * 2.0 * f0 * t)
                       + 0.08 * std::sin (twoPi * 3.0 * f0 * t);
            }
            else if (t >= 1.05 && t <= 1.95)
            {
                const double f0 = 329.6275569128699; // E4
                sample = 0.38 * std::sin (twoPi * f0 * t)
                       + 0.20 * std::sin (twoPi * 2.0 * f0 * t)
                       + 0.09 * std::sin (twoPi * 3.0 * f0 * t);
            }
            buf.setSample (0, i, static_cast<float> (sample));
        }

        file.deleteFile();
        juce::WavAudioFormat wav;
        auto out = file.createOutputStream();
        REQUIRE (out != nullptr);
        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (out.release(), sr, 1, 24, {}, 0));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buf, 0, total));
    }

    float rmsInWindow (const juce::File& file, double startSec, double endSec)
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (file));
        REQUIRE (r != nullptr);
        const int s0 = std::clamp (static_cast<int> (std::floor (startSec * r->sampleRate)), 0, static_cast<int> (r->lengthInSamples));
        const int s1 = std::clamp (static_cast<int> (std::ceil (endSec * r->sampleRate)), s0, static_cast<int> (r->lengthInSamples));
        if (s1 <= s0)
            return 0.0f;
        juce::AudioBuffer<float> buf (static_cast<int> (r->numChannels), s1 - s0);
        r->read (&buf, 0, s1 - s0, s0, true, true);
        double sumSq = 0.0;
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
            for (int i = 0; i < buf.getNumSamples(); ++i)
                sumSq += static_cast<double> (buf.getSample (ch, i)) * static_cast<double> (buf.getSample (ch, i));
        return static_cast<float> (std::sqrt (sumSq / static_cast<double> (buf.getNumChannels() * buf.getNumSamples())));
    }
}

TEST_CASE ("F03 Harmony Service - end-to-end MIDI guides, 4 audio tracks, chorus-only range, lead untouched, repeatable", "[f03][harmony][export]")
{
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms_f03_service_test");
    dir.createDirectory();
    const auto leadFile = dir.getChildFile ("lead_vocal.wav");
    writeVocalLeadFixture (leadFile, 48000.0, 2.4);

    Project project;
    project.bpm = 120.0; // 2 beats per second -> 2.4s = 4.8 beats
    project.info[SongField::key] = "C";
    {
        ChordSymbol cMaj;
        cMaj.id = project.newId();
        cMaj.beat = 0.0;
        cMaj.lengthBeats = 3.0; // 0.0..1.5s
        cMaj.degree = 0; // C
        project.chords.push_back (cMaj);

        ChordSymbol aMin;
        aMin.id = project.newId();
        aMin.beat = 3.0;
        aMin.lengthBeats = 3.0; // 1.5..3.0s
        aMin.degree = 5; // Am
        project.chords.push_back (aMin);
    }

    const auto leadTrackId = project.addTrack ("Lead Vocal", TrackKind::audio);
    const auto leadClipId = project.addAudioClip (leadTrackId, leadFile.getFullPathName().toStdString(), 0.0, 4.8);
    const auto* leadClipBefore = project.findClip (leadClipId);
    REQUIRE (leadClipBefore != nullptr);
    const auto originalAudioFile = leadClipBefore->audioFile;

    // 1. Analyze raw vocal (works even when Mr Vocal PitchTune is absent)
    ms::dsp::VocalAnalysisResult analysis;
    const auto ar = vocalHarmonyService::analyzeLeadClip (*leadClipBefore, analysis);
    REQUIRE (ar.ok());
    const auto leadNotes = vocalHarmonyService::extractLeadNotes (*leadClipBefore, analysis);
    REQUIRE_FALSE (leadNotes.empty());

    // 2. Build 4-voice chorus-only plan (beats 2.0..4.0 = 1.0..2.0s), with Voice 2 muted
    BuilderConfig cfg;
    cfg.followSongKey = true;
    cfg.rangeStartBeat = 2.0;
    cfg.rangeEndBeat = 4.0; // Chorus-only: verse (0.0..1.0s) must stay silent on harmony tracks!
    cfg.voices = defaultVoices();
    for (auto& v : cfg.voices)
        v.enabled = true;
    cfg.voices[1].muted = true;

    const auto plan = buildHarmonyPlan (project, leadClipBefore->startBeat, leadClipBefore->audioOffsetSeconds, leadNotes, cfg);
    REQUIRE (plan.voices.size() == 4);
    REQUIRE_FALSE (plan.voices[0].notes.empty());

    // Verify E4 over C -> Am produced G4 (67) then A4 (69) on Voice 1
    bool sawG4 = false;
    bool sawA4 = false;
    for (const auto& hn : plan.voices[0].notes)
    {
        if (hn.targetMidi == 67) sawG4 = true;
        if (hn.targetMidi == 69) sawA4 = true;
    }
    CHECK (sawG4);
    CHECK (sawA4);

    // 3. Step 1: Create editable MIDI guides
    const auto midiRes = vocalHarmonyService::createHarmonyMidiGuides (project, leadClipId, plan);
    REQUIRE (midiRes.status.ok());
    CHECK (midiRes.createdTrackIds.size() == 4);
    CHECK (midiRes.createdPatternIds.size() == 4);
    CHECK (midiRes.totalNotesWritten >= 4);

    // Verify mixer channel for Voice 2 guide is independently muted
    const auto* guideTrack2 = project.findTrack (midiRes.createdTrackIds[1]);
    REQUIRE (guideTrack2 != nullptr);
    CHECK (project.mixer[static_cast<size_t> (guideTrack2->mixerChannel)].muted == true);

    // 4. Step 2: Render 4 separate backing vocal audio tracks
    const auto outDir1 = dir.getChildFile ("render1");
    const auto outDir2 = dir.getChildFile ("render2");
    outDir1.createDirectory();
    outDir2.createDirectory();

    const auto audioRes1 = vocalHarmonyService::renderHarmonyAudioTracks (project, leadClipId, plan, analysis, outDir1);
    REQUIRE (audioRes1.status.ok());
    REQUIRE (audioRes1.createdTrackIds.size() == 4);
    REQUIRE (audioRes1.createdClipIds.size() == 4);
    REQUIRE (audioRes1.renderedFiles.size() == 4);

    // Original lead clip must be 100% untouched
    const auto* leadClipAfter = project.findClip (leadClipId);
    REQUIRE (leadClipAfter != nullptr);
    CHECK (leadClipAfter->audioFile == originalAudioFile);
    CHECK_FALSE (leadClipAfter->pitchEdit.has_value());

    // Independently muted Voice 2 mixer channel must be muted while Voice 1 is unmuted
    CHECK_FALSE (project.mixer[static_cast<size_t> (audioRes1.createdMixerChannels[0])].muted);
    CHECK (project.mixer[static_cast<size_t> (audioRes1.createdMixerChannels[1])].muted);

    // Chorus-only gating: verse (0.15..0.85s) must be silent, chorus (1.20..1.80s) must have strong audio!
    const float verseRms  = rmsInWindow (audioRes1.renderedFiles[0], 0.15, 0.85);
    const float chorusRms = rmsInWindow (audioRes1.renderedFiles[0], 1.20, 1.80);
    CHECK (verseRms < 1.0e-5f);
    CHECK (chorusRms > 0.05f);

    // 5. Repeatability check: second render with identical plan/seed matches bit-for-bit
    Project projCopy = project;
    const auto audioRes2 = vocalHarmonyService::renderHarmonyAudioTracks (projCopy, leadClipId, plan, analysis, outDir2);
    REQUIRE (audioRes2.status.ok());
    REQUIRE (audioRes2.renderedFiles.size() == 4);

    juce::MemoryBlock bytes1, bytes2;
    REQUIRE (audioRes1.renderedFiles[0].loadFileAsData (bytes1));
    REQUIRE (audioRes2.renderedFiles[0].loadFileAsData (bytes2));
    CHECK (bytes1 == bytes2);

    dir.deleteRecursively();
}

TEST_CASE ("VS-14 Eight-voice Harmony Service - 8 MIDI guides, 8 rendered audio tracks, solo/mute/pan/formant/timing, deterministic", "[f03][harmony][export][vocalstudio]")
{
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms_vs14_8voice_service_test");
    dir.deleteRecursively();
    dir.createDirectory();
    const auto leadFile = dir.getChildFile ("lead_vocal_8v.wav");
    writeVocalLeadFixture (leadFile, 48000.0, 2.4);

    Project project;
    project.bpm = 120.0;
    project.info[SongField::key] = "C";
    {
        ChordSymbol cMaj;
        cMaj.id = project.newId();
        cMaj.beat = 0.0;
        cMaj.lengthBeats = 3.0;
        cMaj.degree = 0; // C
        project.chords.push_back (cMaj);

        ChordSymbol aMin;
        aMin.id = project.newId();
        aMin.beat = 3.0;
        aMin.lengthBeats = 3.0;
        aMin.degree = 5; // Am
        project.chords.push_back (aMin);
    }

    const auto leadTrackId = project.addTrack ("Lead Vocal", TrackKind::audio);
    const auto leadClipId = project.addAudioClip (leadTrackId, leadFile.getFullPathName().toStdString(), 0.0, 4.8);
    const auto* leadClipBefore = project.findClip (leadClipId);
    REQUIRE (leadClipBefore != nullptr);
    const auto originalAudioFile = leadClipBefore->audioFile;

    ms::dsp::VocalAnalysisResult analysis;
    REQUIRE (vocalHarmonyService::analyzeLeadClip (*leadClipBefore, analysis).ok());
    const auto leadNotes = vocalHarmonyService::extractLeadNotes (*leadClipBefore, analysis);
    REQUIRE_FALSE (leadNotes.empty());

    BuilderConfig cfg;
    cfg.followSongKey = true;
    cfg.voices = defaultEightVoices();
    REQUIRE (cfg.voices.size() == 8);
    for (auto& v : cfg.voices)
        v.enabled = true;
    // Exercise mute, solo, pan, formantSemitones, timingOffsetMs across voices 5..8
    cfg.voices[4].mute = true;
    cfg.voices[5].solo = true;   // Solo isolates voice 6 (index 5) and voice 8 (index 7)
    cfg.voices[7].solo = true;
    cfg.voices[5].pan = -0.65f;
    cfg.voices[6].formantSemitones = 2.0f;
    cfg.voices[7].timingOffsetMs = 15.0f;
    cfg.voices[7].pan = 0.85f;

    const auto plan = buildHarmonyPlan (project, leadClipBefore->startBeat, leadClipBefore->audioOffsetSeconds, leadNotes, cfg);
    REQUIRE (plan.voices.size() == 8);

    // 1. Create 8 MIDI guides
    const auto midiRes = vocalHarmonyService::createHarmonyMidiGuides (project, leadClipId, plan);
    REQUIRE (midiRes.status.ok());
    REQUIRE (midiRes.createdTrackIds.size() == 8);
    REQUIRE (midiRes.createdPatternIds.size() == 8);
    CHECK (midiRes.totalNotesWritten >= 8);

    // Solo logic: only soloed voices (5 and 7) stay unmuted; others (0..4, 6) are effectively muted.
    for (size_t i = 0; i < 8; ++i)
    {
        const auto* tr = project.findTrack (midiRes.createdTrackIds[i]);
        REQUIRE (tr != nullptr);
        const bool expectedMuted = (i != 5 && i != 7);
        CHECK (project.mixer[static_cast<size_t> (tr->mixerChannel)].muted == expectedMuted);
    }

    // 2. Render all 8 backing audio tracks
    const auto outDir1 = dir.getChildFile ("render8_a");
    const auto outDir2 = dir.getChildFile ("render8_b");
    outDir1.createDirectory();
    outDir2.createDirectory();

    const auto audioRes1 = vocalHarmonyService::renderHarmonyAudioTracks (project, leadClipId, plan, analysis, outDir1);
    REQUIRE (audioRes1.status.ok());
    REQUIRE (audioRes1.createdTrackIds.size() == 8);
    REQUIRE (audioRes1.createdClipIds.size() == 8);
    REQUIRE (audioRes1.createdMixerChannels.size() == 8);
    REQUIRE (audioRes1.renderedFiles.size() == 8);

    for (size_t i = 0; i < 8; ++i)
    {
        INFO ("rendered voice " << i);
        REQUIRE (audioRes1.renderedFiles[i].existsAsFile());
        CHECK (rmsInWindow (audioRes1.renderedFiles[i], 1.15, 1.85) > 0.02f);
        const auto& ch = project.mixer[static_cast<size_t> (audioRes1.createdMixerChannels[i])];
        const bool expectedMuted = (i != 5 && i != 7);
        CHECK (ch.muted == expectedMuted);
    }
    CHECK (project.mixer[static_cast<size_t> (audioRes1.createdMixerChannels[5])].pan == Catch::Approx (-0.65f));
    CHECK (project.mixer[static_cast<size_t> (audioRes1.createdMixerChannels[7])].pan == Catch::Approx (0.85f));

    // Lead clip remains 100% untouched
    const auto* leadClipAfter = project.findClip (leadClipId);
    REQUIRE (leadClipAfter != nullptr);
    CHECK (leadClipAfter->audioFile == originalAudioFile);

    // Repeatability check on voice 8 (index 7, with explicit timingOffsetMs)
    Project projCopy = project;
    const auto audioRes2 = vocalHarmonyService::renderHarmonyAudioTracks (projCopy, leadClipId, plan, analysis, outDir2);
    REQUIRE (audioRes2.status.ok());
    REQUIRE (audioRes2.renderedFiles.size() == 8);
    juce::MemoryBlock b1, b2;
    REQUIRE (audioRes1.renderedFiles[7].loadFileAsData (b1));
    REQUIRE (audioRes2.renderedFiles[7].loadFileAsData (b2));
    CHECK (b1 == b2);

    dir.deleteRecursively();
}
