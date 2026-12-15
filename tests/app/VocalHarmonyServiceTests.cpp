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
