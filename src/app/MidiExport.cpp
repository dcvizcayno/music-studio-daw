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
}
