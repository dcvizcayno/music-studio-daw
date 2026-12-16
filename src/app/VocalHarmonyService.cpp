#include "VocalHarmonyService.h"
#include "AudioEdit.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ms::app::vocalHarmonyService
{
    namespace
    {
        [[nodiscard]] float dbToLinear (float db) noexcept
        {
            return std::pow (10.0f, db * 0.05f);
        }

        [[nodiscard]] int allocateMixerChannel (model::Project& project, const std::string& name,
                                                float gainDb, float pan, bool muted)
        {
            if (static_cast<int> (project.mixer.size()) >= model::Project::maxMixerChannels)
                return 0;
            model::MixerChannel ch;
            ch.name = name;
            // Nominal unity is 1.0f; apply voice gainDb relative to 0.8f mixer default, clamped to 0..1.25
            ch.volume = std::clamp (0.8f * dbToLinear (gainDb), 0.0f, 1.25f);
            ch.pan = std::clamp (pan, -1.0f, 1.0f);
            ch.muted = muted;
            ch.role = "backingVocal";
            project.mixer.push_back (std::move (ch));
            return static_cast<int> (project.mixer.size()) - 1;
        }

        [[nodiscard]] juce::String sanitizeFileName (const std::string& s)
        {
            juce::String out;
            for (char ch : s)
            {
                if (std::isalnum (static_cast<unsigned char> (ch)) || ch == '_' || ch == '-')
                    out += ch;
                else if (ch == ' ')
                    out += '_';
            }
            return out.isEmpty() ? juce::String ("Voice") : out;
        }
    }

    core::Result analyzeLeadClip (const model::Clip& clip,
                                  dsp::VocalAnalysisResult& outAnalysis,
                                  const std::atomic<bool>* cancel)
    {
        if (clip.kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio vocal clip.");

        const juce::File srcFile (juce::String::fromUTF8 (clip.audioFile.c_str()));
        if (! srcFile.existsAsFile())
            return core::Result::failure ("Lead vocal audio file is missing.");

        juce::AudioBuffer<float> audio;
        double sr = 0.0;
        if (auto r = readAudioFile (srcFile, audio, sr); ! r.ok())
            return r;
        if (audio.getNumSamples() <= 0 || sr <= 8000.0)
            return core::Result::failure ("Lead vocal audio is empty.");

        std::vector<float> mono (static_cast<size_t> (audio.getNumSamples()));
        const auto* l = audio.getReadPointer (0);
        const auto* r = audio.getNumChannels() > 1 ? audio.getReadPointer (1) : nullptr;
        for (int i = 0; i < audio.getNumSamples(); ++i)
            mono[static_cast<size_t> (i)] = r != nullptr ? 0.5f * (l[i] + r[i]) : l[i];

        outAnalysis = dsp::analyzeVocalMono (mono.data(), audio.getNumSamples(), sr, 440.0, 0.0, 0.0, cancel);
        if (outAnalysis.cancelled)
            return core::Result::failure ("Vocal analysis cancelled.");
        return core::Result::success();
    }

    std::vector<model::vocalHarmony::LeadNoteInput> extractLeadNotes (
        const model::Clip& clip,
        const dsp::VocalAnalysisResult& analysis)
    {
        std::vector<model::vocalHarmony::LeadNoteInput> out;

        if (clip.pitchEdit && ! clip.pitchEdit->notes.empty())
        {
            out.reserve (clip.pitchEdit->notes.size() + clip.pitchEdit->protectedSpans.size());
            for (const auto& pn : clip.pitchEdit->notes)
            {
                model::vocalHarmony::LeadNoteInput ln;
                ln.id = static_cast<std::uint64_t> (pn.id);
                ln.startSec = pn.targetStartSec >= 0.0 ? pn.targetStartSec : pn.startSec;
                ln.endSec = pn.targetEndSec >= 0.0 ? pn.targetEndSec : pn.endSec;
                ln.midi = pn.origMidiCenter + pn.centerOffsetCents * 0.01f;
                ln.confidence = 1.0f;
                ln.rmsDb = pn.rmsDb;
                ln.isVoiced = true;
                out.push_back (ln);
            }
            for (const auto& [ps, pe] : clip.pitchEdit->protectedSpans)
            {
                model::vocalHarmony::LeadNoteInput unv;
                unv.startSec = ps;
                unv.endSec = pe;
                unv.isVoiced = false;
                out.push_back (unv);
            }
            return out;
        }

        out.reserve (analysis.notes.size() + analysis.protectedSpans.size());
        for (const auto& an : analysis.notes)
        {
            model::vocalHarmony::LeadNoteInput ln;
            ln.id = an.id;
            ln.startSec = an.startSec;
            ln.endSec = an.endSec;
            ln.midi = an.medianMidi;
            ln.confidence = an.meanConfidence;
            ln.rmsDb = an.rmsDb;
            ln.isVoiced = true;
            out.push_back (ln);
        }
        for (const auto& [ps, pe] : analysis.protectedSpans)
        {
            model::vocalHarmony::LeadNoteInput unv;
            unv.startSec = ps;
            unv.endSec = pe;
            unv.isVoiced = false;
            out.push_back (unv);
        }
        return out;
    }

    MidiGuideResult createHarmonyMidiGuides (model::Project& project,
                                             model::Id leadClipId,
                                             const model::vocalHarmony::HarmonyPlan& plan)
    {
        MidiGuideResult res;
        const auto* leadClip = project.findClip (leadClipId);
        if (leadClip == nullptr || leadClip->kind != model::ClipKind::audio)
        {
            res.status = core::Result::failure ("Lead vocal clip not found.");
            return res;
        }

        const double clipStartBeat = leadClip->startBeat;
        const double clipLenBeats = std::max (1.0, leadClip->lengthBeats);
        const int lengthSteps = std::clamp (static_cast<int> (std::ceil (clipLenBeats / model::beatsPerStep)),
                                            16, model::maxPatternSteps);

        const bool anySolo = std::any_of (plan.voices.begin(), plan.voices.end(),
                                          [] (const auto& vp) { return vp.spec.enabled && vp.spec.solo; });

        for (const auto& vp : plan.voices)
        {
            if (! vp.spec.enabled || vp.notes.empty())
                continue;

            const bool effMuted = vp.spec.isMuted() || (anySolo && ! vp.spec.solo);
            const std::string title = "Harmony Guide - " + vp.spec.name;
            const auto instId = project.addInstrument (title, model::InstrumentKind::synth);
            if (auto* inst = project.findInstrument (instId))
            {
                inst->preset = "keys";
                inst->volume = std::clamp (0.65f * dbToLinear (vp.spec.gainDb), 0.0f, 1.25f);
                inst->pan = std::clamp (vp.spec.pan, -1.0f, 1.0f);
                inst->muted = effMuted;
                inst->mixerChannel = allocateMixerChannel (project, title, vp.spec.gainDb, vp.spec.pan, effMuted);
            }

            const auto patId = project.addPattern (title);
            if (auto* pat = project.findPattern (patId))
            {
                pat->lengthSteps = lengthSteps;
                for (const auto& hn : vp.notes)
                {
                    const double relStart = std::max (0.0, hn.startBeat - clipStartBeat);
                    const double dur = std::max (0.0625, hn.endBeat - hn.startBeat);
                    if (relStart >= static_cast<double> (lengthSteps) * model::beatsPerStep)
                        continue;
                    model::Note note;
                    note.key = std::clamp (hn.targetMidi, 0, 127);
                    note.startBeat = relStart;
                    note.lengthBeats = dur;
                    note.velocity = hn.velocity;
                    (void) project.addNote (patId, instId, note);
                    ++res.totalNotesWritten;
                }
            }

            const auto trId = project.addTrack (title, model::TrackKind::midi);
            if (auto* tr = project.findTrack (trId))
            {
                tr->muted = effMuted;
                if (const auto* inst = project.findInstrument (instId))
                    tr->mixerChannel = inst->mixerChannel;
            }
            (void) project.addPatternClip (trId, patId, clipStartBeat);

            res.createdInstrumentIds.push_back (instId);
            res.createdPatternIds.push_back (patId);
            res.createdTrackIds.push_back (trId);
        }

        if (res.createdTrackIds.empty())
            res.status = core::Result::failure ("No enabled voices produced harmony notes for the selected range.");
        return res;
    }

    AudioRenderResult renderHarmonyAudioTracks (model::Project& project,
                                                model::Id leadClipId,
                                                const model::vocalHarmony::HarmonyPlan& plan,
                                                const dsp::VocalAnalysisResult& analysis,
                                                const juce::File& outputFolder,
                                                const std::atomic<bool>* cancel)
    {
        AudioRenderResult res;
        const auto* leadClipPtr = project.findClip (leadClipId);
        if (leadClipPtr == nullptr || leadClipPtr->kind != model::ClipKind::audio)
        {
            res.status = core::Result::failure ("Lead vocal clip not found.");
            return res;
        }
        // Snapshot immutable lead clip metadata BEFORE adding tracks/clips (which may reallocate project.tracks)
        const model::Clip leadClip = *leadClipPtr;

        const juce::File srcFile (juce::String::fromUTF8 (leadClip.audioFile.c_str()));
        if (! srcFile.existsAsFile())
        {
            res.status = core::Result::failure ("Lead vocal audio file is missing.");
            return res;
        }

        juce::AudioBuffer<float> srcAudio;
        double sr = 0.0;
        if (auto r = readAudioFile (srcFile, srcAudio, sr); ! r.ok())
        {
            res.status = r;
            return res;
        }
        const int numCh = srcAudio.getNumChannels();
        const int numSamples = srcAudio.getNumSamples();
        if (numCh <= 0 || numSamples <= 0 || sr <= 8000.0)
        {
            res.status = core::Result::failure ("Lead vocal audio is empty.");
            return res;
        }

        outputFolder.createDirectory();
        const auto* srcL = srcAudio.getReadPointer (0);
        const auto* srcR = numCh > 1 ? srcAudio.getReadPointer (1) : nullptr;
        const int edgeSamples = std::max (64, static_cast<int> (std::lround (0.015 * sr))); // 15 ms smooth gate

        const bool anySolo = std::any_of (plan.voices.begin(), plan.voices.end(),
                                          [] (const auto& vp) { return vp.spec.enabled && vp.spec.solo; });

        for (const auto& vp : plan.voices)
        {
            if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
            {
                res.status = core::Result::failure ("Harmony render cancelled.");
                return res;
            }
            if (! vp.spec.enabled || vp.notes.empty())
                continue;

            // Convert VoicePlan notes into VocalNoteEdits for the shared PitchTune PSOLA + formant renderer
            std::vector<dsp::VocalNoteEdit> edits;
            edits.reserve (vp.notes.size());
            for (const auto& hn : vp.notes)
            {
                dsp::VocalNoteEdit ed;
                ed.startSec = hn.startSec;
                ed.endSec = hn.endSec;
                ed.origMedianMidi = hn.sourceMidi;
                ed.centerOffsetCents = std::clamp (hn.shiftCents, -2400.0f, 2400.0f);
                ed.driftCorrection = 0.35f;
                ed.vibratoScale = 0.90f;
                ed.formantPreserve = true;
                ed.formantShiftSt = std::clamp (vp.spec.effectiveFormantShiftSt(), -6.0f, 6.0f);
                // Deterministic micro-timing shift within [0, duration]
                const double shiftedStart = std::max (0.0, hn.startSec + hn.timingOffsetSec);
                const double shiftedEnd = std::max (shiftedStart + 0.02, hn.endSec + hn.timingOffsetSec);
                ed.targetStartSec = shiftedStart;
                ed.targetEndSec = std::min (static_cast<double> (numSamples) / sr, shiftedEnd);
                edits.push_back (ed);
            }

            juce::AudioBuffer<float> dstAudio (numCh, numSamples);
            dstAudio.clear();
            auto* dstL = dstAudio.getWritePointer (0);
            auto* dstR = numCh > 1 ? dstAudio.getWritePointer (1) : nullptr;

            const bool renderedOk = dsp::renderVocalPitchEdits (
                srcL, srcR, numSamples, sr, analysis, edits, {}, dstL, dstR, cancel);
            if (! renderedOk)
            {
                res.status = core::Result::failure ("Harmony render cancelled.");
                return res;
            }

            // Gate backing vocal strictly to voiced harmony note spans (with 15 ms cosine fade) so
            // sibilants ('s'), breaths, silence, and out-of-range verses never stack on harmony tracks.
            std::vector<float> gate (static_cast<size_t> (numSamples), 0.0f);
            for (const auto& ed : edits)
            {
                const int s0 = std::clamp (static_cast<int> (std::lround (ed.targetStartSec * sr)), 0, numSamples);
                const int s1 = std::clamp (static_cast<int> (std::lround (ed.targetEndSec * sr)), s0, numSamples);
                const int span = s1 - s0;
                if (span <= 0)
                    continue;
                const int fade = std::min (edgeSamples, span / 2);
                for (int i = s0; i < s1; ++i)
                {
                    float w = 1.0f;
                    if (fade > 0 && i - s0 < fade)
                    {
                        const float u = static_cast<float> (i - s0) / static_cast<float> (fade);
                        w = 0.5f * (1.0f - std::cos (static_cast<float> (std::numbers::pi) * u));
                    }
                    else if (fade > 0 && s1 - 1 - i < fade)
                    {
                        const float u = static_cast<float> (s1 - 1 - i) / static_cast<float> (fade);
                        w = 0.5f * (1.0f - std::cos (static_cast<float> (std::numbers::pi) * u));
                    }
                    gate[static_cast<size_t> (i)] = std::max (gate[static_cast<size_t> (i)], w);
                }
            }
            for (int i = 0; i < numSamples; ++i)
            {
                const float g = gate[static_cast<size_t> (i)];
                dstL[i] *= g;
                if (dstR != nullptr)
                    dstR[i] *= g;
            }

            const auto wavName = "Harmony_" + sanitizeFileName (vp.spec.name) + "_v" + juce::String (vp.voiceIndex + 1);
            const auto targetWav = outputFolder.getNonexistentChildFile (wavName, ".wav", true);
            if (auto wr = writeFloatWav (targetWav, dstAudio, sr); ! wr.ok())
            {
                res.status = wr;
                return res;
            }

            const bool effMuted = vp.spec.isMuted() || (anySolo && ! vp.spec.solo);
            const std::string trackName = "Harmony - " + vp.spec.name;
            const int chIdx = allocateMixerChannel (project, trackName, vp.spec.gainDb, vp.spec.pan, effMuted);
            const auto trId = project.addTrack (trackName, model::TrackKind::audio);
            if (auto* tr = project.findTrack (trId))
            {
                tr->mixerChannel = chIdx;
                tr->muted = effMuted;
            }
            const auto clipId = project.addAudioClip (trId, targetWav.getFullPathName().toStdString(),
                                                      leadClip.startBeat, leadClip.lengthBeats);
            if (auto* newClip = project.findClip (clipId))
            {
                newClip->audioOffsetSeconds = leadClip.audioOffsetSeconds;
                newClip->noteProcessing ("Harmony - " + vp.spec.name);
            }

            res.createdTrackIds.push_back (trId);
            res.createdClipIds.push_back (clipId);
            res.createdMixerChannels.push_back (chIdx);
            res.renderedFiles.push_back (targetWav);
        }

        if (res.createdTrackIds.empty())
            res.status = core::Result::failure ("No enabled voices produced harmony audio for the selected range.");
        return res;
    }
}
