#include "MidiImport.h"

#include <ms/model/Recording.h>
#include <ms/model/Controls.h>
#include <ms/model/GeneralMidi.h>
#include <ms/model/Routing.h>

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


    namespace
    {
        /** A part with its raw events, in beats from the file start. */
        struct ParsedPart
        {
            MidiPart info;
            std::vector<model::MidiEventAt> events;
            bool hasNotes = false;
        };

        struct Parsed
        {
            std::vector<ParsedPart> parts;
            double fileBpm = 0.0;
            std::vector<model::TempoPoint> tempoChanges;   // later tempos, in beats from the file start
        };

        core::Result readFile (const juce::File& file, juce::MemoryBlock& bytes)
        {
            if (! file.existsAsFile())
                return core::Result::failure ("File not found: " + file.getFullPathName().toStdString());
            if (static_cast<size_t> (file.getSize()) > maxFileBytes)
                return core::Result::failure ("That MIDI file is too large (over 8 MB).");
            if (! file.loadFileAsData (bytes))
                return core::Result::failure ("Could not read " + file.getFullPathName().toStdString());
            return core::Result::success();
        }

        core::Result parse (const void* data, size_t size, const std::string& fallbackName, Parsed& out)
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
                        out.tempoChanges.push_back ({ beat, 60.0 / spq });
                }
            }

            // Collect note events per (track, channel), in beats (quarter notes).
            auto& parts = out.parts;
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
                        ParsedPart p;
                        p.info.channel = channel;
                        parts.push_back (std::move (p));
                    }
                    auto& part = parts[it->second];
                    if (m.isProgramChange() && ! part.hasNotes)
                    {
                        part.info.program = m.getProgramChangeNumber();   // the instrument's own sound
                        continue;
                    }
                    // Later program changes become the pattern's program lane (ADR-0036).
                    const auto* raw = m.getRawData();
                    part.events.push_back ({ m.getTimeStamp() / ppq, raw[0], raw[1], m.getRawDataSize() > 2 ? raw[2] : std::uint8_t (0) });
                    part.hasNotes = part.hasNotes || m.isNoteOn();
                }
                for (const auto& [channel, index] : byChannel)
                    parts[index].info.name = trackName;
            }
            parts.erase (std::remove_if (parts.begin(), parts.end(), [] (const ParsedPart& p) { return ! p.hasNotes; }), parts.end());
            if (parts.empty())
                return core::Result::failure ("The MIDI file has no notes.");

            int index = 0;
            for (auto& part : parts)
            {
                ++index;
                auto name = part.info.name;
                if (name.empty())
                    name = part.info.drums() ? std::string ("Drums")
                                             : fallbackName + (parts.size() > 1 ? " " + std::to_string (index) : "");
                if (name.size() > 60)
                    name.resize (60);
                part.info.trackName = name;
                const auto last = std::max_element (part.events.begin(), part.events.end(),
                                                    [] (const auto& a, const auto& b) { return a.beat < b.beat; })->beat;
                const auto notes = model::pairNotes (part.events, last);
                part.info.notes = static_cast<int> (notes.size());
                if (! notes.empty())
                {
                    part.info.firstBeat = notes.front().startBeat;
                    for (const auto& n : notes)
                        part.info.lastBeat = std::max (part.info.lastBeat, n.startBeat + n.lengthBeats);
                }
            }
            return core::Result::success();
        }

        /** A clip-holding track with no audio clips: where a single MIDI part may go. */
        bool takesMidi (const model::Track* t)
        {
            return t != nullptr && t->holdsClips()
                && std::none_of (t->clips.begin(), t->clips.end(), [] (const model::Clip& c) { return c.kind == model::ClipKind::audio; });
        }
    }

    core::Result scanMidiData (const void* data, size_t size, const std::string& fallbackName, MidiScan& out)
    {
        out = {};
        Parsed parsed;
        if (auto r = parse (data, size, fallbackName, parsed); r.failed())
            return r;
        out.fileBpm = parsed.fileBpm;
        for (const auto& p : parsed.parts)
            out.parts.push_back (p.info);
        return core::Result::success();
    }

    core::Result scanMidiFile (const juce::File& file, MidiScan& out)
    {
        juce::MemoryBlock bytes;
        if (auto r = readFile (file, bytes); r.failed())
            return r;
        return scanMidiData (bytes.getData(), bytes.getSize(), file.getFileNameWithoutExtension().toStdString(), out);
    }

    core::Result importMidiFile (const juce::File& file, model::Project& song, double atBeat, MidiImportResult& out,
                                 const MidiImportOptions& options)
    {
        juce::MemoryBlock bytes;
        if (auto r = readFile (file, bytes); r.failed())
            return r;
        return importMidiData (bytes.getData(), bytes.getSize(), file.getFileNameWithoutExtension().toStdString(), song, atBeat, out,
                               options);
    }

    core::Result importMidiFile (const juce::File& file, model::Project& song, double atBeat, MidiImportResult& out, bool generalMidi)
    {
        MidiImportOptions options;
        options.generalMidi = generalMidi;
        return importMidiFile (file, song, atBeat, out, options);
    }

    core::Result importMidiData (const void* data, size_t size, const std::string& fallbackName,
                                 model::Project& song, double atBeat, MidiImportResult& out, bool generalMidi)
    {
        MidiImportOptions options;
        options.generalMidi = generalMidi;
        return importMidiData (data, size, fallbackName, song, atBeat, out, options);
    }

    core::Result importMidiData (const void* data, size_t size, const std::string& fallbackName,
                                 model::Project& song, double atBeat, MidiImportResult& out, const MidiImportOptions& options)
    {
        out = {};
        Parsed parsed;
        if (auto r = parse (data, size, fallbackName, parsed); r.failed())
            return r;
        out.fileBpm = parsed.fileBpm;
        atBeat = std::max (0.0, atBeat);
        auto& parts = parsed.parts;
        for (auto& part : parts)
            for (auto& e : part.events)
                e.beat += atBeat;

        if (out.fileBpm >= 20.0 && out.fileBpm <= 999.0)
        {
            const bool empty = std::all_of (song.tracks.begin(), song.tracks.end(), [] (const auto& t) { return t.clips.empty(); });
            const bool adopt = options.tempo == MidiImportOptions::Tempo::useFile
                            || (options.tempo == MidiImportOptions::Tempo::automatic && empty);
            if (adopt)
            {
                song.bpm = std::round (out.fileBpm * 100.0) / 100.0;
                out.tempoAdopted = true;
                song.tempoPoints.clear();
                for (const auto& change : parsed.tempoChanges)
                    song.setTempoPoint (atBeat + change.beat, std::round (change.bpm * 100.0) / 100.0);
            }
        }

        const bool onTarget = parts.size() == 1 && takesMidi (song.findTrack (options.targetTrack));
        const auto maxBars = options.splitBars > 0 ? options.splitBars : 0;

        for (size_t index = 0; index < parts.size(); ++index)
        {
            auto& part = parts[index];
            const auto& name = part.info.trackName;
            const auto drums = part.info.drums();
            const auto last = std::max_element (part.events.begin(), part.events.end(),
                                                [] (const auto& a, const auto& b) { return a.beat < b.beat; })->beat;
            const auto notes = model::pairNotes (part.events, last);
            if (notes.empty())
                continue;

            const auto controls = model::controlsFrom (part.events);
            std::map<model::Id, std::vector<model::RecordedNote>> byInstrument;
            const auto sound = index < options.sounds.size() ? juce::String (options.sounds[index]) : juce::String();
            bool singleVoices = false;   // notes spread over built-in drum voices

            if (sound.startsWith ("rack:"))
            {
                const auto id = static_cast<model::Id> (sound.fromFirstOccurrenceOf ("rack:", false, false).getLargeIntValue());
                if (const auto* inst = song.findInstrument (id); inst != nullptr && ! model::isDrum (inst->kind))
                    byInstrument[id] = notes;
            }
            else if (sound.startsWith ("synth:"))
            {
                const auto preset = sound.fromFirstOccurrenceOf ("synth:", false, false);
                const auto instrument = song.addInstrument (name, model::InstrumentKind::synth);
                song.findInstrument (instrument)->preset = preset == "bass" || preset == "lead" || preset == "pad" ? preset.toStdString() : "keys";
                byInstrument[instrument] = notes;
            }
            else if (sound.startsWith ("gm:"))
            {
                const auto fields = juce::StringArray::fromTokens (sound.fromFirstOccurrenceOf ("gm:", false, false), ":", {});
                const auto bank = fields[0].getIntValue() == model::gm::drumBank ? model::gm::drumBank : 0;
                const auto program = juce::jlimit (0, 127, fields[1].getIntValue());
                const auto instrument = song.addInstrument (part.info.name.empty() ? model::gm::soundName (bank, program) : name,
                                                            model::InstrumentKind::soundfont);
                auto* inst = song.findInstrument (instrument);
                inst->bank = bank;
                inst->program = program;
                byInstrument[instrument] = notes;
            }
            else if (sound.startsWith ("plugin:"))
            {
                const auto path = sound.fromFirstOccurrenceOf ("plugin:", false, false);
                if (path.isNotEmpty())
                    byInstrument[song.addInstrument (name, model::InstrumentKind::plugin, path.toStdString())] = notes;
            }

            if (! byInstrument.empty())
            {
                // chosen above
            }
            else if (options.generalMidi)   // every part on a General MIDI sound, drums on a kit
            {
                const auto bank = drums ? model::gm::drumBank : 0;
                const auto program = std::max (0, part.info.program);
                const auto instrument = song.addInstrument (part.info.name.empty() ? model::gm::soundName (bank, program) : name,
                                                            model::InstrumentKind::soundfont);
                auto* inst = song.findInstrument (instrument);
                inst->bank = bank;
                inst->program = program;
                byInstrument[instrument] = notes;
            }
            else if (drums)   // General MIDI drums on the built-in voices
            {
                singleVoices = true;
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

            model::Id trackId = model::invalidId;
            if (onTarget)
            {
                trackId = options.targetTrack;
                if (model::routing::hasDefaultName (*song.findTrack (trackId)))
                    (void) model::routing::renameTrack (song, trackId, name);
            }
            else
                trackId = song.addTrack (name);
            const auto take = model::addRecordedTake (song, trackId, byInstrument, atBeat, atBeat, name, maxBars);
            out.notes += take.notes;
            out.patterns += static_cast<int> (take.patterns.size());
            if (! singleVoices)   // single drum voices have no use for controllers
                out.controlPoints += model::addRecordedControls (song, take, byInstrument.begin()->first, controls);
            ++out.tracks;
        }
        song.changed();
        if (out.tracks == 0)
            return core::Result::failure ("The MIDI file has no notes this song can play.");
        return core::Result::success();
    }
}
