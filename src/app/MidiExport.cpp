#include "MidiExport.h"

#include <ms/model/Controls.h>
#include <ms/model/GeneralMidi.h>
#include <ms/model/Groove.h>

#include <algorithm>
#include <cmath>
#include <set>

namespace ms::app
{
    namespace
    {
        constexpr int ticksPerBeat = 480;
        constexpr double eps = 1.0e-9;

        double ticks (double beat) { return std::round (beat * ticksPerBeat); }

        juce::uint8 midiVelocity (float v, int lowest)
        {
            return static_cast<juce::uint8> (std::clamp (static_cast<int> (std::lround (v * 127.0f)), lowest, 127));
        }

        int defaultGmKeyForDrumVoice (model::InstrumentKind kind) noexcept
        {
            switch (kind)
            {
                case model::InstrumentKind::kick:    return 36;
                case model::InstrumentKind::snare:   return 38;
                case model::InstrumentKind::clap:    return 39;
                case model::InstrumentKind::hat:     return 42;
                case model::InstrumentKind::openHat: return 46;
                case model::InstrumentKind::tom:     return 45;
                default:                             return 60;
            }
        }

        bool hasUnsupportedMidiExpression (const model::Note& n) noexcept
        {
            return std::abs (n.pan - 0.5f) > 1.0e-4f
                || std::abs (n.finePitch - 0.5f) > 1.0e-4f
                || std::abs (n.modX - 0.5f) > 1.0e-4f
                || std::abs (n.modY - 0.5f) > 1.0e-4f
                || n.porta
                || ! n.articulation.empty()
                || (n.articulationAddOns.has_value() && ! n.articulationAddOns->empty());
        }

        juce::MidiMessageSequence buildConductorTrack (double bpm, int num, int den, double lengthBeats)
        {
            juce::MidiMessageSequence conductor;
            conductor.addEvent (juce::MidiMessage::tempoMetaEvent (static_cast<int> (std::lround (60000000.0 / std::max (1.0, bpm)))), 0.0);
            conductor.addEvent (juce::MidiMessage::timeSignatureMetaEvent (std::clamp (num, 1, 32),
                                                                           std::clamp (den, 1, 32)), 0.0);
            if (lengthBeats > eps)
                conductor.addEvent (juce::MidiMessage::endOfTrack(), ticks (lengthBeats));
            conductor.sort();
            return conductor;
        }

        /** Writes one instrument's pattern notes, optional steps and controller lanes into a MIDI track. */
        juce::MidiMessageSequence buildInstrumentTrack (const model::Project& song,
                                                        const model::Pattern& pattern,
                                                        const model::Instrument& inst,
                                                        int baseChannel0,
                                                        bool isDrumKit,
                                                        bool isBuiltInDrum,
                                                        int mappedDrumKey,
                                                        bool includeSteps)
        {
            juce::MidiMessageSequence part;
            part.addEvent (juce::MidiMessage::textMetaEvent (3, juce::String::fromUTF8 (inst.name.c_str())), 0.0);

            const double patLen = pattern.lengthBeats();
            auto channelOfNote = [&] (const model::Note& n) -> int
            {
                if (isDrumKit || isBuiltInDrum)
                    return 10;
                return (baseChannel0 + static_cast<int> (n.group)) % 16 + 1;
            };

            if (inst.kind == model::InstrumentKind::soundfont && ! isDrumKit)
                part.addEvent (juce::MidiMessage::programChange (baseChannel0 + 1, std::clamp (inst.program, 0, 127)), 0.0);
            else if (isDrumKit && inst.program > 0)
                part.addEvent (juce::MidiMessage::programChange (10, std::clamp (inst.program, 0, 127)), 0.0);

            if (const auto lanes = pattern.controls.find (inst.id); lanes != pattern.controls.end())
            {
                for (const auto& [lane, points] : lanes->second)
                {
                    for (const auto& p : points)
                    {
                        if (p.beat >= patLen - eps)
                            break;
                        std::uint8_t status = 0, d1 = 0, d2 = 0;
                        model::controlToMidi (lane, p.value, status, d1, d2);
                        const auto bytes = static_cast<juce::uint8> ((status & 0xf0) | ((isDrumKit || isBuiltInDrum) ? 9 : baseChannel0));
                        part.addEvent (status == 0xc0 ? juce::MidiMessage (bytes, d1) : juce::MidiMessage (bytes, d1, d2),
                                       ticks (std::max (0.0, p.beat)));
                    }
                }
            }

            if (const auto it = pattern.notes.find (inst.id); it != pattern.notes.end())
            {
                for (const auto& n : it->second)
                {
                    if (n.muted || n.slide || n.startBeat >= patLen - eps)
                        continue;
                    const double start = std::max (0.0, n.startBeat);
                    const double end = std::min (start + std::max (1.0 / 128.0, n.lengthBeats), patLen);
                    const int channel = channelOfNote (n);
                    const int key = isBuiltInDrum ? std::clamp (mappedDrumKey, 0, 127) : std::clamp (n.key, 0, 127);
                    part.addEvent (juce::MidiMessage::noteOn (channel, key, midiVelocity (n.velocity, 1)), ticks (start));
                    part.addEvent (juce::MidiMessage::noteOff (channel, key, midiVelocity (n.release, 0)), ticks (end));
                }
            }

            if (includeSteps)
            {
                if (const auto sit = pattern.steps.find (inst.id); sit != pattern.steps.end())
                {
                    const int channel = (isDrumKit || isBuiltInDrum) ? 10 : (baseChannel0 + 1);
                    const int key = isBuiltInDrum ? std::clamp (mappedDrumKey, 0, 127) : 60;
                    for (size_t s = 0; s < sit->second.size(); ++s)
                    {
                        const auto vel = sit->second[s];
                        if (vel == 0)
                            continue;
                        const double grid = static_cast<double> (s) * model::beatsPerStep;
                        if (grid >= patLen - eps)
                            break;
                        const double delay = model::groove::stepDelayBeats (static_cast<int> (s), song.swing, inst.swingMix);
                        const double on = grid + delay;
                        if (on >= patLen - eps)
                            continue;
                        const double off = std::min (grid + model::beatsPerStep, patLen);
                        if (off <= on + eps)
                            continue;
                        part.addEvent (juce::MidiMessage::noteOn (channel, key, static_cast<juce::uint8> (std::clamp<int> (vel, 1, 127))), ticks (on));
                        part.addEvent (juce::MidiMessage::noteOff (channel, key, (juce::uint8) 0), ticks (off));
                    }
                }
            }

            part.addEvent (juce::MidiMessage::endOfTrack(), ticks (patLen));
            part.sort();
            part.updateMatchedPairs();
            return part;
        }

        /** Atomic sibling-temp write + read-back verification so failed exports never corrupt existing files. */
        core::Result writeMidiFileSafely (const juce::MidiFile& file, const juce::File& target)
        {
            if (target == juce::File())
                return core::Result::failure ("No export destination was chosen.");
            const auto parent = target.getParentDirectory();
            if (! parent.exists() || ! parent.isDirectory())
                return core::Result::failure ("Export folder does not exist: " + parent.getFullPathName().toStdString());
            if (target.isDirectory())
                return core::Result::failure ("Export target is a directory: " + target.getFullPathName().toStdString());

            const auto tempFile = parent.getChildFile (".ms_export_" + juce::Uuid().toString() + ".tmp.mid");
            auto cleanup = [&tempFile]() { (void) tempFile.deleteFile(); };

            {
                juce::FileOutputStream out (tempFile);
                if (! out.openedOk())
                {
                    cleanup();
                    return core::Result::failure ("Could not write " + target.getFullPathName().toStdString()
                                                  + ": " + out.getStatus().getErrorMessage().toStdString());
                }
                out.setPosition (0);
                out.truncate();
                if (! file.writeTo (out, 1))
                {
                    cleanup();
                    return core::Result::failure ("Could not encode the MIDI file " + target.getFullPathName().toStdString());
                }
                out.flush();
                if (out.getStatus().failed())
                {
                    cleanup();
                    return core::Result::failure ("Could not flush " + target.getFullPathName().toStdString()
                                                  + ": " + out.getStatus().getErrorMessage().toStdString());
                }
            }

            // Independent read-back verification before replacing destination.
            {
                juce::FileInputStream verifyIn (tempFile);
                juce::MidiFile verifyMidi;
                int verifyType = -1;
                if (! verifyIn.openedOk() || ! verifyMidi.readFrom (verifyIn, true, &verifyType) || verifyMidi.getNumTracks() <= 0)
                {
                    cleanup();
                    return core::Result::failure ("Export verification failed: generated MIDI file could not be re-parsed.");
                }
            }

            if (! tempFile.moveFileTo (target))
            {
                cleanup();
                return core::Result::failure ("Could not replace destination file " + target.getFullPathName().toStdString()
                                              + " (existing file was left unchanged).");
            }
            return core::Result::success();
        }
    }

    juce::MidiFile pianoRollMidi (const model::Project& song, model::Id patternId, model::Id instrumentId)
    {
        juce::MidiFile file;
        file.setTicksPerQuarterNote (ticksPerBeat);

        const auto* pattern = song.findPattern (patternId);
        const auto* inst = song.findInstrument (instrumentId);

        int num = song.timeSigNumerator, den = song.timeSigDenominator;
        double patLen = 0.0;
        if (pattern != nullptr)
        {
            const auto meter = model::groove::meterOf (song, *pattern);
            num = meter.numerator;
            den = meter.denominator;
            patLen = pattern->lengthBeats();
        }
        file.addTrack (buildConductorTrack (song.bpm, num, den, patLen));

        if (pattern == nullptr || inst == nullptr)
        {
            juce::MidiMessageSequence empty;
            if (inst != nullptr)
                empty.addEvent (juce::MidiMessage::textMetaEvent (3, juce::String::fromUTF8 (inst->name.c_str())), 0.0);
            file.addTrack (empty);
            return file;
        }

        const bool kit = inst->kind == model::InstrumentKind::soundfont && inst->bank == model::gm::drumBank;
        const bool singleDrum = model::isDrum (inst->kind);
        const int baseChannel0 = (kit || singleDrum) ? 9 : (std::clamp (inst->midiChannel, 1, 16) - 1);
        file.addTrack (buildInstrumentTrack (song, *pattern, *inst, baseChannel0, kit, singleDrum,
                                             singleDrum ? defaultGmKeyForDrumVoice (inst->kind) : 60, false));
        return file;
    }

    core::Result exportPianoRollMidi (const model::Project& song, model::Id pattern, model::Id instrument, const juce::File& target)
    {
        const auto* pat = song.findPattern (pattern);
        const auto* inst = song.findInstrument (instrument);
        if (pat == nullptr || inst == nullptr)
            return core::Result::failure ("Select a valid pattern and instrument to export.");
        const auto file = pianoRollMidi (song, pattern, instrument);
        return writeMidiFileSafely (file, target);
    }

    PatternMidiExportPlan planPatternMidiExport (const model::Project& song, model::Id patternId,
                                                 const PatternMidiExportOptions& options)
    {
        PatternMidiExportPlan plan;
        const auto* pattern = song.findPattern (patternId);
        if (pattern == nullptr)
        {
            plan.blockers.push_back ("The selected pattern no longer exists.");
            return plan;
        }

        const auto meter = model::groove::meterOf (song, *pattern);
        plan.bpm = song.bpm;
        plan.timeSigNumerator = meter.numerator;
        plan.timeSigDenominator = meter.denominator;
        plan.lengthBeats = pattern->lengthBeats();
        plan.endTick = static_cast<int> (ticks (plan.lengthBeats));

        // Collect all instruments in song rack order that have musical data in this pattern.
        std::set<int> usedAutoPitchedChannels;
        int pitchedTrackCount = 0;

        for (const auto& inst : song.instruments)
        {
            int noteCount = 0, stepCount = 0, ctrlCount = 0;
            int mutedCount = 0, slideCount = 0, unsupExpr = 0;

            if (const auto nit = pattern->notes.find (inst.id); nit != pattern->notes.end())
            {
                for (const auto& n : nit->second)
                {
                    if (n.startBeat >= plan.lengthBeats - eps)
                        continue;
                    if (n.muted) { ++mutedCount; continue; }
                    if (n.slide) { ++slideCount; continue; }
                    ++noteCount;
                    if (hasUnsupportedMidiExpression (n))
                        ++unsupExpr;
                }
            }
            if (options.includeSteps)
            {
                if (const auto sit = pattern->steps.find (inst.id); sit != pattern->steps.end())
                    for (size_t s = 0; s < sit->second.size(); ++s)
                        if (sit->second[s] > 0 && static_cast<double> (s) * model::beatsPerStep < plan.lengthBeats - eps)
                            ++stepCount;
            }
            if (const auto cit = pattern->controls.find (inst.id); cit != pattern->controls.end())
                for (const auto& [lane, pts] : cit->second)
                    for (const auto& p : pts)
                        if (p.beat < plan.lengthBeats - eps)
                            ++ctrlCount;

            if (noteCount == 0 && stepCount == 0 && ctrlCount == 0)
            {
                plan.excludedMutedNotes += mutedCount;
                plan.excludedSlideNotes += slideCount;
                continue;
            }

            PatternMidiExportTrackInfo info;
            info.instrumentId = inst.id;
            info.name = inst.name;
            info.isDrumKit = (inst.kind == model::InstrumentKind::soundfont && inst.bank == model::gm::drumBank);
            info.isBuiltInDrumVoice = model::isDrum (inst.kind);
            info.noteCount = noteCount;
            info.stepCount = stepCount;
            info.controlCount = ctrlCount;

            if (info.isBuiltInDrumVoice)
            {
                const auto ov = options.builtInDrumKeyOverrides.find (inst.id);
                info.mappedDrumKey = ov != options.builtInDrumKeyOverrides.end()
                                         ? std::clamp (ov->second, 0, 127)
                                         : defaultGmKeyForDrumVoice (inst.kind);
                plan.warnings.push_back ("Built-in drum voice \"" + inst.name + "\" maps to GM drum key "
                                         + std::to_string (info.mappedDrumKey) + " on channel 10 (single-voice conversion).");
            }

            // Channel assignment: channel 10 reserved for drums; pitched instruments check explicit override or auto-allocate non-colliding.
            if (info.isDrumKit || info.isBuiltInDrumVoice)
            {
                info.baseChannel = 10;
            }
            else
            {
                ++pitchedTrackCount;
                if (const auto ov = options.channelOverrides.find (inst.id); ov != options.channelOverrides.end())
                {
                    info.baseChannel = std::clamp (ov->second, 1, 16);
                }
                else
                {
                    int ch = std::clamp (inst.midiChannel, 1, 16);
                    if (ch == 10 || usedAutoPitchedChannels.count (ch) != 0)
                    {
                        for (int cand = 1; cand <= 16; ++cand)
                        {
                            if (cand != 10 && usedAutoPitchedChannels.count (cand) == 0)
                            {
                                ch = cand;
                                break;
                            }
                        }
                    }
                    info.baseChannel = ch;
                }
                usedAutoPitchedChannels.insert (info.baseChannel);
            }

            // Compute actual channels used including note colour (n.group) offsets.
            std::set<int> chSet;
            if (info.isDrumKit || info.isBuiltInDrumVoice)
                chSet.insert (10);
            else
            {
                if (ctrlCount > 0 || stepCount > 0)
                    chSet.insert (info.baseChannel);
                if (const auto nit = pattern->notes.find (inst.id); nit != pattern->notes.end())
                    for (const auto& n : nit->second)
                        if (! n.muted && ! n.slide && n.startBeat < plan.lengthBeats - eps)
                            chSet.insert ((info.baseChannel - 1 + static_cast<int> (n.group)) % 16 + 1);
            }
            info.usedChannels.assign (chSet.begin(), chSet.end());

            plan.totalNotes += noteCount;
            plan.totalStepNotes += stepCount;
            plan.totalControlPoints += ctrlCount;
            plan.excludedMutedNotes += mutedCount;
            plan.excludedSlideNotes += slideCount;
            plan.unsupportedExpressionNotes += unsupExpr;
            plan.tracks.push_back (std::move (info));
        }

        if (plan.tracks.empty())
        {
            plan.blockers.push_back ("This pattern has no playable MIDI notes, steps, or controllers to export.");
            return plan;
        }

        // Detect channel collisions across tracks (after note-colour offsets) and channel shortage (> 15 pitched tracks).
        if (pitchedTrackCount > 15)
        {
            plan.hasChannelShortage = true;
            plan.warnings.push_back ("Pattern has " + std::to_string (pitchedTrackCount)
                                     + " pitched instruments; Standard MIDI has 15 non-drum channels so some tracks must share a channel.");
        }

        std::map<int, std::vector<size_t>> channelOwners;
        for (size_t i = 0; i < plan.tracks.size(); ++i)
        {
            const auto& t = plan.tracks[i];
            if (t.isDrumKit || t.isBuiltInDrumVoice)
                continue;
            for (const int ch : t.usedChannels)
                channelOwners[ch].push_back (i);
        }
        for (const auto& [ch, owners] : channelOwners)
        {
            if (owners.size() > 1)
            {
                plan.hasChannelCollision = true;
                for (const auto idx : owners)
                    plan.tracks[idx].hasChannelCollision = true;
                plan.warnings.push_back ("Channel " + std::to_string (ch)
                                         + " is shared by multiple pitched tracks (including note colour offsets); channel-wide CCs/programs may interact.");
            }
        }
        if (plan.excludedMutedNotes > 0)
            plan.warnings.push_back (std::to_string (plan.excludedMutedNotes) + " muted note(s) are excluded from export.");
        if (plan.excludedSlideNotes > 0)
            plan.warnings.push_back (std::to_string (plan.excludedSlideNotes) + " standalone slide note(s) are excluded from export.");
        if (plan.unsupportedExpressionNotes > 0)
            plan.warnings.push_back (std::to_string (plan.unsupportedExpressionNotes)
                                     + " note(s) carry per-note pan/fine-pitch/mod/porta/articulation data that Standard MIDI 1.0 cannot store losslessly.");

        plan.valid = plan.blockers.empty();
        return plan;
    }

    juce::MidiFile patternMidiFile (const model::Project& song, model::Id patternId,
                                    const PatternMidiExportOptions& options,
                                    PatternMidiExportPlan* outPlan)
    {
        auto plan = planPatternMidiExport (song, patternId, options);
        if (outPlan != nullptr)
            *outPlan = plan;

        juce::MidiFile file;
        file.setTicksPerQuarterNote (ticksPerBeat);
        file.addTrack (buildConductorTrack (plan.bpm, plan.timeSigNumerator, plan.timeSigDenominator, plan.lengthBeats));

        const auto* pattern = song.findPattern (patternId);
        if (pattern == nullptr)
            return file;

        for (const auto& trackInfo : plan.tracks)
        {
            const auto* inst = song.findInstrument (trackInfo.instrumentId);
            if (inst == nullptr)
                continue;
            file.addTrack (buildInstrumentTrack (song, *pattern, *inst,
                                                 std::clamp (trackInfo.baseChannel, 1, 16) - 1,
                                                 trackInfo.isDrumKit, trackInfo.isBuiltInDrumVoice,
                                                 trackInfo.mappedDrumKey, options.includeSteps));
        }
        return file;
    }

    core::Result exportPatternMidi (const model::Project& song, model::Id patternId, const juce::File& target,
                                    const PatternMidiExportOptions& options, PatternMidiExportPlan* outPlan)
    {
        PatternMidiExportPlan plan;
        const auto file = patternMidiFile (song, patternId, options, &plan);
        if (outPlan != nullptr)
            *outPlan = plan;
        if (! plan.valid)
            return core::Result::failure (plan.blockers.empty() ? "Pattern cannot be exported as MIDI." : plan.blockers.front());
        return writeMidiFileSafely (file, target);
    }

    VocalMidiBuildResult buildVocalMidiPattern (model::Project& song, model::Id clipId,
                                                const std::vector<model::PitchTuneNote>& notes,
                                                bool includePitchBend)
    {
        VocalMidiBuildResult res;
        model::Track* ownerTrack = nullptr;
        const auto* clip = song.findClip (clipId, &ownerTrack);
        if (clip == nullptr || clip->kind != model::ClipKind::audio || notes.empty())
            return res;

        const std::string baseName = ownerTrack != nullptr && ! ownerTrack->name.empty()
                                         ? (ownerTrack->name + " MIDI")
                                         : std::string ("Vocal MIDI");
        const double clipStartBeat = clip->startBeat;
        const double clipDurSec = std::max (0.05, song.secondsBetween (clipStartBeat, clip->endBeat()));
        const double fileOffsetSec = clip->audioOffsetSeconds;

        std::vector<model::Note> midiNotes;
        std::vector<model::ControlPoint> bendPoints;
        double maxEndBeat = 0.0;

        for (const auto& n : notes)
        {
            const double effStartSec = (n.targetStartSec >= 0.0 ? n.targetStartSec : n.startSec) - fileOffsetSec;
            const double effEndSec   = (n.targetEndSec >= 0.0 ? n.targetEndSec : n.endSec) - fileOffsetSec;
            if (effEndSec <= 0.0 || effStartSec >= clipDurSec)
                continue;
            const double sSec = std::clamp (effStartSec, 0.0, clipDurSec);
            const double eSec = std::clamp (effEndSec, sSec + 0.02, clipDurSec);
            if (eSec <= sSec + 0.015)
                continue;

            const double startBeatRel = std::max (0.0, song.beatsForSeconds (clipStartBeat, sSec));
            const double endBeatRel   = std::max (startBeatRel + 0.0625, song.beatsForSeconds (clipStartBeat, eSec));
            const float editedMidi    = n.origMidiCenter + n.centerOffsetCents / 100.0f;
            const int midiKey         = std::clamp (static_cast<int> (std::lround (editedMidi)), 0, 127);

            const float normRms = std::clamp ((n.rmsDb + 45.0f) / 39.0f, 0.0f, 1.0f);
            const float vel = 0.35f + 0.60f * normRms;

            model::Note mn;
            mn.id = song.newId();
            mn.startBeat = startBeatRel;
            mn.lengthBeats = endBeatRel - startBeatRel;
            mn.key = midiKey;
            mn.velocity = vel;
            midiNotes.push_back (mn);
            maxEndBeat = std::max (maxEndBeat, endBeatRel);

            if (includePitchBend)
            {
                auto midiToBendVal = [midiKey] (float m) noexcept -> float
                {
                    const float semis = std::clamp (m - static_cast<float> (midiKey), -2.0f, 2.0f);
                    return std::clamp (0.5f + 0.25f * semis, 0.0f, 1.0f);
                };
                if (! n.curveAnchors.empty())
                {
                    for (const auto& pt : n.curveAnchors)
                    {
                        const double relSec = std::clamp (pt.first - fileOffsetSec, sSec, eSec);
                        const double b = std::max (0.0, song.beatsForSeconds (clipStartBeat, relSec));
                        bendPoints.push_back ({ b, midiToBendVal (pt.second) });
                    }
                }
                else
                {
                    bendPoints.push_back ({ startBeatRel, midiToBendVal (editedMidi) });
                }
                bendPoints.push_back ({ endBeatRel, 0.5f });
            }
        }

        if (midiNotes.empty())
            return res;

        const auto instId = song.addInstrument (baseName, model::InstrumentKind::synth, "keys");
        const auto patId = song.addPattern (baseName);
        if (auto* pat = song.findPattern (patId))
        {
            const int neededSteps = static_cast<int> (std::ceil (maxEndBeat / model::beatsPerStep));
            pat->lengthSteps = std::clamp (std::max (16, ((neededSteps + 3) / 4) * 4), 16, model::maxPatternSteps);
            pat->notes[instId] = std::move (midiNotes);
            if (includePitchBend && ! bendPoints.empty())
            {
                std::sort (bendPoints.begin(), bendPoints.end(),
                           [] (const auto& a, const auto& b) { return a.beat < b.beat; });
                pat->controls[instId][model::pitchBendLane] = std::move (bendPoints);
            }
            const auto trackId = song.addTrack (baseName, model::TrackKind::midi);
            if (auto* tr = song.findTrack (trackId))
            {
                if (const auto* inst = song.findInstrument (instId))
                    tr->mixerChannel = inst->mixerChannel;
                (void) song.addPatternClip (trackId, patId, clipStartBeat);
            }
            res.patternId = patId;
            res.instrumentId = instId;
            res.trackId = trackId;
            res.noteCount = static_cast<int> (pat->notes[instId].size());
        }
        return res;
    }
}
