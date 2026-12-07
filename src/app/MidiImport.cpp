#include "MidiImport.h"

#include <ms/model/Recording.h>
#include <ms/model/Controls.h>
#include <ms/model/GeneralMidi.h>

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <map>

namespace ms::app
{
    namespace
    {
        constexpr size_t maxFileBytes = 8u * 1024 * 1024;
        constexpr int maxParts = 32;

        std::optional<model::InstrumentKind> drumFor (int gmKey)
        {
            switch (gmKey)
            {
                case 35: case 36:                                   return model::InstrumentKind::kick;
                case 37: case 38: case 40:                          return model::InstrumentKind::snare;
                case 39:                                            return model::InstrumentKind::clap;
                case 42: case 44:                                   return model::InstrumentKind::hat;
                case 46:                                            return model::InstrumentKind::openHat;
                case 41: case 43: case 45: case 47: case 48: case 50: return model::InstrumentKind::tom;
                default:                                            return std::nullopt;
            }
        }

        const char* drumName (model::InstrumentKind k)
        {
            switch (k)
            {
                case model::InstrumentKind::kick:    return "Kick";
                case model::InstrumentKind::snare:   return "Snare";
                case model::InstrumentKind::clap:    return "Clap";
                case model::InstrumentKind::hat:     return "Closed hat";
                case model::InstrumentKind::openHat: return "Open hat";
                case model::InstrumentKind::tom:     return "Tom";
                default:                             return "Drum";
            }
        }
    }

    core::Result importMidiFile (const juce::File& file, model::Project& song, double atBeat, MidiImportResult& out,
                                 bool generalMidi)
    {
        if (! file.existsAsFile())
            return core::Result::failure ("File not found: " + file.getFullPathName().toStdString());
        if (static_cast<size_t> (file.getSize()) > maxFileBytes)
            return core::Result::failure ("That MIDI file is too large (over 8 MB).");
        juce::MemoryBlock bytes;
        if (! file.loadFileAsData (bytes))
            return core::Result::failure ("Could not read " + file.getFullPathName().toStdString());
        return importMidiData (bytes.getData(), bytes.getSize(), file.getFileNameWithoutExtension().toStdString(), song, atBeat, out,
                               generalMidi);
    }

    core::Result importMidiData (const void* data, size_t size, const std::string& fallbackName,
                                 model::Project& song, double atBeat, MidiImportResult& out, bool generalMidi)
    {
        out = {};
        if (data == nullptr || size == 0 || size > maxFileBytes)
            return core::Result::failure ("Not a usable MIDI file.");

        juce::MemoryInputStream stream (data, size, false);
        juce::MidiFile midi;
        int fileType = 0;
        if (! midi.readFrom (stream, true, &fileType))
            return core::Result::failure ("Not a Standard MIDI File.");
        const auto ppq = static_cast<int> (midi.getTimeFormat());
        if (ppq <= 0)
            return core::Result::failure ("MIDI files timed in SMPTE frames are not supported yet.");

        // Tempo: the first tempo event anywhere in the file.
        std::vector<model::TempoPoint> fileTempoChanges;
        {
            juce::MidiMessageSequence tempos;
            midi.findAllTempoEvents (tempos);
            if (tempos.getNumEvents() > 0)
            {
                const auto spq = tempos.getEventPointer (0)->message.getTempoSecondsPerQuarterNote();
                if (spq > 0.0)
                    out.fileBpm = 60.0 / spq;
            }
            // Later changes (ADR-0033), in beats from the file start; used when the song adopts the file's tempo.
            for (int i = 1; i < tempos.getNumEvents(); ++i)
            {
                const auto* e = tempos.getEventPointer (i);
                const auto spq = e->message.getTempoSecondsPerQuarterNote();
                const auto beat = e->message.getTimeStamp() / ppq;
                if (spq > 0.0 && beat > 0.0)
                    fileTempoChanges.push_back ({ beat, 60.0 / spq });
            }
        }

        // Collect note events per (track, channel), in beats (quarter notes).
        struct Part
        {
            std::string name;
            int channel = 0;
            std::vector<model::MidiEventAt> events;
            bool hasNotes = false;
            int program = -1;   // the program in force at the first note (-1: none given)
        };
        std::vector<Part> parts;
        atBeat = std::max (0.0, atBeat);
        for (int t = 0; t < midi.getNumTracks(); ++t)
        {
            const auto* track = midi.getTrack (t);
            std::string trackName;
            std::map<int, size_t> byChannel;
            for (int i = 0; i < track->getNumEvents(); ++i)
            {
                const auto& m = track->getEventPointer (i)->message;
                if (m.isTrackNameEvent() && trackName.empty())
                    trackName = m.getTextFromTextMetaEvent().trim().toStdString();
                if (! m.isNoteOnOrOff() && ! m.isController() && ! m.isPitchWheel() && ! m.isProgramChange())
                    continue;
                const auto channel = m.getChannel() - 1;
                auto it = byChannel.find (channel);
                if (it == byChannel.end())
                {
                    if (static_cast<int> (parts.size()) >= maxParts)
                        continue;
                    it = byChannel.emplace (channel, parts.size()).first;
                    parts.push_back ({ {}, channel, {}, false });
                }
                auto& part = parts[it->second];
                if (m.isProgramChange() && ! part.hasNotes)
                {
                    part.program = m.getProgramChangeNumber();   // the instrument's own sound
                    continue;
                }
                // Later program changes become the pattern's program lane (ADR-0036).
                const auto* raw = m.getRawData();
                part.events.push_back ({ atBeat + m.getTimeStamp() / ppq, raw[0], raw[1], m.getRawDataSize() > 2 ? raw[2] : std::uint8_t (0) });
                part.hasNotes = part.hasNotes || m.isNoteOn();
            }
            for (const auto& [channel, index] : byChannel)
                parts[index].name = trackName;
        }
        parts.erase (std::remove_if (parts.begin(), parts.end(), [] (const Part& p) { return ! p.hasNotes; }), parts.end());
        if (parts.empty())
            return core::Result::failure ("The MIDI file has no notes.");

        if (out.fileBpm >= 20.0 && out.fileBpm <= 999.0)
        {
            const bool empty = std::all_of (song.tracks.begin(), song.tracks.end(), [] (const auto& t) { return t.clips.empty(); });
            if (empty)
            {
                song.bpm = std::round (out.fileBpm * 100.0) / 100.0;
                out.tempoAdopted = true;
                song.tempoPoints.clear();
                for (const auto& change : fileTempoChanges)
                    song.setTempoPoint (atBeat + change.beat, std::round (change.bpm * 100.0) / 100.0);
            }
        }

        int index = 0;
        for (auto& part : parts)
        {
            ++index;
            auto name = part.name;
            if (name.empty())
                name = part.channel == 9 ? std::string ("Drums")
                                         : fallbackName + (parts.size() > 1 ? " " + std::to_string (index) : "");
            if (name.size() > 60)
                name.resize (60);
            const auto last = std::max_element (part.events.begin(), part.events.end(),
                                                [] (const auto& a, const auto& b) { return a.beat < b.beat; })->beat;
            const auto notes = model::pairNotes (part.events, last);
            if (notes.empty())
                continue;

            const auto controls = model::controlsFrom (part.events);
            std::map<model::Id, std::vector<model::RecordedNote>> byInstrument;
            if (generalMidi)   // every part on a General MIDI sound, drums on a kit
            {
                const bool drums = part.channel == 9;
                const auto bank = drums ? model::gm::drumBank : 0;
                const auto program = std::max (0, part.program);
                const auto instrument = song.addInstrument (part.name.empty() ? model::gm::soundName (bank, program) : name,
                                                            model::InstrumentKind::soundfont);
                auto* inst = song.findInstrument (instrument);
                inst->bank = bank;
                inst->program = program;
                byInstrument[instrument] = notes;
            }
            else if (part.channel == 9)   // General MIDI drums on the built-in voices
            {
                std::map<model::InstrumentKind, model::Id> kit;
                for (const auto& inst : song.instruments)
                    if (model::isDrum (inst.kind) && kit.count (inst.kind) == 0)
                        kit[inst.kind] = inst.id;
                for (auto n : notes)
                {
                    const auto kind = drumFor (n.key);
                    if (! kind)
                    {
                        ++out.skippedDrumNotes;
                        continue;
                    }
                    if (kit.count (*kind) == 0)
                        kit[*kind] = song.addInstrument (drumName (*kind), *kind);
                    n.key = 60;   // drum voices play one sound
                    byInstrument[kit[*kind]].push_back (n);
                }
            }
            else
            {
                double sum = 0.0;
                for (const auto& n : notes)
                    sum += n.key;
                const auto instrument = song.addInstrument (name, model::InstrumentKind::synth);
                song.findInstrument (instrument)->preset = sum / static_cast<double> (notes.size()) < 48.0 ? "bass" : "keys";
                byInstrument[instrument] = notes;
            }
            if (byInstrument.empty())
                continue;

            const auto trackId = song.addTrack (name);
            const auto take = model::addRecordedTake (song, trackId, byInstrument, atBeat, atBeat, name);
            out.notes += take.notes;
            if (part.channel != 9 || generalMidi)   // single drum voices have no use for controllers
                out.controlPoints += model::addRecordedControls (song, take, byInstrument.begin()->first, controls);
            ++out.tracks;
        }
        song.changed();
        if (out.tracks == 0)
            return core::Result::failure ("The MIDI file has no notes this song can play.");
        return core::Result::success();
    }
}
