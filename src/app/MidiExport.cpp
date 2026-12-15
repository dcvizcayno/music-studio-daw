#include "MidiExport.h"

#include <ms/model/Controls.h>
#include <ms/model/GeneralMidi.h>

#include <algorithm>
#include <cmath>

namespace ms::app
{
    namespace
    {
        constexpr int ticksPerBeat = 480;

        double ticks (double beat) { return std::round (beat * ticksPerBeat); }

        juce::uint8 midiVelocity (float v, int lowest)
        {
            return static_cast<juce::uint8> (std::clamp (static_cast<int> (std::lround (v * 127.0f)), lowest, 127));
        }
    }

    juce::MidiFile pianoRollMidi (const model::Project& song, model::Id patternId, model::Id instrumentId)
    {
        juce::MidiFile file;
        file.setTicksPerQuarterNote (ticksPerBeat);

        juce::MidiMessageSequence conductor;
        conductor.addEvent (juce::MidiMessage::tempoMetaEvent (static_cast<int> (std::lround (60000000.0 / std::max (1.0, song.bpm)))), 0.0);
        conductor.addEvent (juce::MidiMessage::timeSignatureMetaEvent (std::clamp (song.timeSigNumerator, 1, 32),
                                                                       std::clamp (song.timeSigDenominator, 1, 32)), 0.0);
        file.addTrack (conductor);

        const auto* pattern = song.findPattern (patternId);
        const auto* inst = song.findInstrument (instrumentId);
        juce::MidiMessageSequence part;
        if (inst != nullptr)
            part.addEvent (juce::MidiMessage::textMetaEvent (3, juce::String::fromUTF8 (inst->name.c_str())), 0.0);
        if (pattern == nullptr || inst == nullptr)
        {
            file.addTrack (part);
            return file;
        }

        const bool kit = inst->kind == model::InstrumentKind::soundfont && inst->bank == model::gm::drumBank;
        const auto baseChannel = kit ? 9 : std::clamp (inst->midiChannel, 1, 16) - 1;   // 0-based
        auto channelOf = [&] (const model::Note& n) { return kit ? 10 : (baseChannel + n.group) % 16 + 1; };

        if (inst->kind == model::InstrumentKind::soundfont && ! kit)
            part.addEvent (juce::MidiMessage::programChange (baseChannel + 1, std::clamp (inst->program, 0, 127)), 0.0);

        if (const auto lanes = pattern->controls.find (instrumentId); lanes != pattern->controls.end())
            for (const auto& [lane, points] : lanes->second)
                for (const auto& p : points)
                {
                    if (p.beat >= pattern->lengthBeats())
                        break;
                    std::uint8_t status = 0, d1 = 0, d2 = 0;
                    model::controlToMidi (lane, p.value, status, d1, d2);
                    const auto bytes = static_cast<juce::uint8> ((status & 0xf0) | baseChannel);
                    part.addEvent (status == 0xc0 ? juce::MidiMessage (bytes, d1) : juce::MidiMessage (bytes, d1, d2), ticks (p.beat));
                }

        if (const auto it = pattern->notes.find (instrumentId); it != pattern->notes.end())
            for (const auto& n : it->second)
            {
                if (n.muted || n.slide || n.startBeat >= pattern->lengthBeats())
                    continue;
                const auto end = std::min (n.startBeat + std::max (1.0 / 128.0, n.lengthBeats), pattern->lengthBeats());
                const auto channel = channelOf (n);
                part.addEvent (juce::MidiMessage::noteOn (channel, n.key, midiVelocity (n.velocity, 1)), ticks (n.startBeat));
                part.addEvent (juce::MidiMessage::noteOff (channel, n.key, midiVelocity (n.release, 0)), ticks (end));
            }
        part.addEvent (juce::MidiMessage::endOfTrack(), ticks (pattern->lengthBeats()));
        part.sort();
        part.updateMatchedPairs();
        file.addTrack (part);
        return file;
    }

    core::Result exportPianoRollMidi (const model::Project& song, model::Id pattern, model::Id instrument, const juce::File& target)
    {
        const auto file = pianoRollMidi (song, pattern, instrument);
        juce::FileOutputStream out (target);
        if (! out.openedOk())
            return core::Result::failure ("Could not write " + target.getFullPathName().toStdString() + ": " + out.getStatus().getErrorMessage().toStdString());
        out.setPosition (0);
        out.truncate();
        if (! file.writeTo (out, 1))
            return core::Result::failure ("Could not write the MIDI file " + target.getFullPathName().toStdString());
        out.flush();
        return core::Result::success();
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

            // Map analyzed RMS (-45..-6 dBFS) to musical MIDI velocity (0.35..0.95).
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
                // Documented +/-2 semitones pitch-bend range (0.5 = center).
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
                // Explicit center reset at note end so pitch bend never hangs on the next note.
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
