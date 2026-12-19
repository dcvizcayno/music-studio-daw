#include "MidiImport.h"

#include <ms/model/Controls.h>
#include <ms/model/GeneralMidi.h>
#include <ms/model/Groove.h>
#include <ms/model/Recording.h>
#include <ms/model/Routing.h>

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <sstream>

namespace ms::app
{
    namespace
    {
        constexpr size_t maxFileBytes = 8u * 1024 * 1024;
        constexpr int maxParts = 32;
        constexpr double eps = 1.0e-9;
        constexpr double minImportedNoteBeats = 1.0 / 128.0;
        constexpr double maxPatternBeats = static_cast<double> (model::maxPatternSteps) * model::beatsPerStep;

        std::uint64_t hashBytes (const void* data, size_t size) noexcept
        {
            std::uint64_t h = 14695981039346656037ull;
            const auto* bytes = static_cast<const std::uint8_t*> (data);
            for (size_t i = 0; i < size; ++i)
            {
                h ^= bytes[i];
                h *= 1099511628211ull;
            }
            return h == 0 ? 1ull : h;
        }

        std::optional<model::InstrumentKind> drumFor (int gmKey) noexcept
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

        const char* drumName (model::InstrumentKind k) noexcept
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

        bool isDrumInstrument (const model::Project& song, model::Id id) noexcept
        {
            const auto* inst = song.findInstrument (id);
            if (inst == nullptr)
                return false;
            return model::isDrum (inst->kind)
                || (inst->kind == model::InstrumentKind::soundfont && inst->bank == model::gm::drumBank);
        }

        bool isBankOrProgramLane (int lane) noexcept
        {
            return lane == model::programLane || lane == 0 || lane == 32;
        }

        bool isSpecDrumKit (const model::Project& song, const std::string& spec) noexcept
        {
            const juce::String s (spec);
            if (s.startsWith ("gm:"))
            {
                const auto fields = juce::StringArray::fromTokens (s.fromFirstOccurrenceOf ("gm:", false, false), ":", {});
                return ! fields.isEmpty() && fields[0].getIntValue() == model::gm::drumBank;
            }
            if (s.startsWith ("rack:"))
            {
                const auto id = static_cast<model::Id> (s.fromFirstOccurrenceOf ("rack:", false, false).getLargeIntValue());
                return isDrumInstrument (song, id);
            }
            return false;
        }

        void addExclusion (std::vector<model::ExclusionCount>& list, const std::string& reason, int count)
        {
            if (count <= 0)
                return;
            for (auto& e : list)
            {
                if (e.reason == reason)
                {
                    e.count += count;
                    return;
                }
            }
            list.push_back ({ reason, count });
        }

        void appendUnique (std::vector<std::string>& list, const std::string& msg)
        {
            if (std::find (list.begin(), list.end(), msg) == list.end())
                list.push_back (msg);
        }

        int stepsNeeded (double beats) noexcept
        {
            if (beats <= eps)
                return 1;
            const auto raw = static_cast<int> (std::ceil (beats / model::beatsPerStep - 1.0e-7));
            return std::clamp (std::max (1, raw), 1, model::maxPatternSteps);
        }

        /** Pairs note-on / note-off events within one (sourceTrack, channel) part without forcing
            recording's 1/16 beat floor and while preserving release velocity and diagnostics. */
        struct PartPairResult
        {
            std::vector<model::PlannedNote> notes;
            std::map<int, std::vector<model::ControlPoint>> controls;
            int unpairedNotes = 0;
            int ambiguousRepeatedNotes = 0;
            int droppedControls = 0;
        };

        struct RawEvent
        {
            double beat = 0.0;
            std::uint8_t status = 0;
            std::uint8_t d1 = 0;
            std::uint8_t d2 = 0;
        };

        PartPairResult extractPartEvents (const std::vector<RawEvent>& events, int sourceIndex)
        {
            PartPairResult out;
            struct OpenNote
            {
                double startBeat = 0.0;
                float velocity = 0.8f;
            };
            std::map<int, OpenNote> open;
            double lastBeat = 0.0;

            for (const auto& e : events)
            {
                lastBeat = std::max (lastBeat, e.beat);
                const auto type = e.status & 0xf0;
                if (type == 0x90 && e.d2 > 0)
                {
                    const int key = std::clamp (static_cast<int> (e.d1), 0, 127);
                    if (auto it = open.find (key); it != open.end())
                    {
                        // Repeated same-key onset while prior note is still open: close prior cleanly and record diagnostic.
                        ++out.ambiguousRepeatedNotes;
                        model::PlannedNote n;
                        n.startBeat = it->second.startBeat;
                        n.lengthBeats = std::max (minImportedNoteBeats, e.beat - it->second.startBeat);
                        n.key = key;
                        n.velocity = it->second.velocity;
                        n.release = 0.5f;
                        n.sourceIndex = sourceIndex;
                        out.notes.push_back (n);
                    }
                    open[key] = { e.beat, std::clamp (static_cast<float> (e.d2) / 127.0f, 0.01f, 1.0f) };
                }
                else if (type == 0x80 || (type == 0x90 && e.d2 == 0))
                {
                    const int key = std::clamp (static_cast<int> (e.d1), 0, 127);
                    if (auto it = open.find (key); it != open.end())
                    {
                        model::PlannedNote n;
                        n.startBeat = it->second.startBeat;
                        n.lengthBeats = std::max (minImportedNoteBeats, e.beat - it->second.startBeat);
                        n.key = key;
                        n.velocity = it->second.velocity;
                        // Standard Note Off (0x80) carries explicit release velocity; Note On vel 0 uses neutral default 0.5f.
                        n.release = (type == 0x80) ? std::clamp (static_cast<float> (e.d2) / 127.0f, 0.0f, 1.0f) : 0.5f;
                        n.sourceIndex = sourceIndex;
                        out.notes.push_back (n);
                        open.erase (it);
                    }
                }
                else if (type == 0xb0 || type == 0xe0 || type == 0xc0)
                {
                    int lane = 0;
                    float value = 0.0f;
                    if (model::midiToControl (e.status, e.d1, e.d2, lane, value))
                    {
                        auto& vec = out.controls[lane];
                        if (! vec.empty() && std::abs (vec.back().beat - e.beat) < 1.0e-7)
                            vec.back().value = value;
                        else
                            vec.push_back ({ e.beat, value });
                    }
                    else
                    {
                        ++out.droppedControls;
                    }
                }
            }

            // Close any unpaired notes at the last timestamp + 0.25 beat and report them honestly.
            for (const auto& [key, st] : open)
            {
                ++out.unpairedNotes;
                model::PlannedNote n;
                n.startBeat = st.startBeat;
                n.lengthBeats = std::max (minImportedNoteBeats, (lastBeat > st.startBeat ? lastBeat - st.startBeat : 0.25));
                n.key = key;
                n.velocity = st.velocity;
                n.release = 0.5f;
                n.sourceIndex = sourceIndex;
                out.notes.push_back (n);
            }

            std::stable_sort (out.notes.begin(), out.notes.end(),
                              [] (const model::PlannedNote& a, const model::PlannedNote& b) { return a.startBeat < b.startBeat; });
            return out;
        }

        core::Result readFileBytes (const juce::File& file, juce::MemoryBlock& bytes)
        {
            if (! file.existsAsFile())
                return core::Result::failure ("File not found: " + file.getFullPathName().toStdString());
            if (static_cast<size_t> (file.getSize()) > maxFileBytes)
                return core::Result::failure ("That MIDI file is too large (over 8 MB).");
            if (! file.loadFileAsData (bytes))
                return core::Result::failure ("Could not read " + file.getFullPathName().toStdString());
            return core::Result::success();
        }
    }

    struct ParsedMidiPayload
    {
        struct PartData
        {
            MidiPart info;
            std::vector<model::PlannedNote> notes;
            std::map<int, std::vector<model::ControlPoint>> controls;
            std::vector<model::MidiEventAt> legacyEvents;
        };

        MidiScan scan;
        std::vector<PartData> parts;
        std::vector<model::TempoPoint> tempoChanges;   // later tempos, in beats from file start
    };

    namespace
    {
        core::Result parseMidiPayload (const void* data, size_t size, const std::string& fallbackName, ParsedMidiPayload& out)
        {
            out = {};
            if (data == nullptr || size == 0)
                return core::Result::failure ("Not a usable MIDI file.");
            if (size > maxFileBytes)
                return core::Result::failure ("That MIDI file is too large (over 8 MB).");

            const auto* rawBytes = static_cast<const std::uint8_t*> (data);
            if (size < 14 || std::memcmp (rawBytes, "MThd", 4) != 0)
                return core::Result::failure ("Not a valid Standard MIDI File (header missing or truncated).");

            const std::uint32_t headerLen = (static_cast<std::uint32_t> (rawBytes[4]) << 24)
                                          | (static_cast<std::uint32_t> (rawBytes[5]) << 16)
                                          | (static_cast<std::uint32_t> (rawBytes[6]) << 8)
                                          | static_cast<std::uint32_t> (rawBytes[7]);
            if (headerLen < 6 || size < 8u + headerLen)
                return core::Result::failure ("The MIDI file header is truncated.");

            const int headerFormat = (static_cast<int> (rawBytes[8]) << 8) | static_cast<int> (rawBytes[9]);
            if (headerFormat == 2)
                return core::Result::failure ("Type 2 MIDI files (independent sequences) are not supported.");
            if (headerFormat != 0 && headerFormat != 1)
                return core::Result::failure ("Unsupported Standard MIDI File type (" + std::to_string (headerFormat) + ").");

            const int rawDivision = (static_cast<int> (rawBytes[12]) << 8) | static_cast<int> (rawBytes[13]);
            if ((rawDivision & 0x8000) != 0 || rawDivision <= 0)
                return core::Result::failure ("MIDI files timed in SMPTE frames are not supported.");

            juce::MemoryInputStream stream (data, size, false);
            juce::MidiFile midi;
            int fileType = headerFormat;
            if (! midi.readFrom (stream, true, &fileType))
                return core::Result::failure ("Not a valid Standard MIDI File (could not parse track data).");
            if (fileType == 2)
                return core::Result::failure ("Type 2 MIDI files (independent sequences) are not supported.");

            const auto ppq = static_cast<int> (midi.getTimeFormat());
            if (ppq <= 0)
                return core::Result::failure ("MIDI files timed in SMPTE frames are not supported.");

            const auto scanId = hashBytes (data, size);
            out.scan.scanId = scanId;
            out.scan.fileSizeBytes = size;
            out.scan.fileType = fileType;
            out.scan.ticksPerQuarter = ppq;
            out.scan.fallbackName = fallbackName;

            // Tempo & time signature meta events.
            {
                juce::MidiMessageSequence tempos;
                midi.findAllTempoEvents (tempos);
                if (tempos.getNumEvents() > 0)
                {
                    const auto spq = tempos.getEventPointer (0)->message.getTempoSecondsPerQuarterNote();
                    if (spq > 0.0)
                        out.scan.fileBpm = 60.0 / spq;
                }
                for (int i = 1; i < tempos.getNumEvents(); ++i)
                {
                    const auto* e = tempos.getEventPointer (i);
                    const auto spq = e->message.getTempoSecondsPerQuarterNote();
                    const auto beat = e->message.getTimeStamp() / static_cast<double> (ppq);
                    if (spq > 0.0 && beat > 0.0)
                        out.tempoChanges.push_back ({ beat, 60.0 / spq });
                }
                out.scan.tempoChangeCount = static_cast<int> (out.tempoChanges.size());

                juce::MidiMessageSequence timeSigs;
                midi.findAllTimeSigEvents (timeSigs);
                if (timeSigs.getNumEvents() > 0)
                {
                    int num = 4, den = 4;
                    timeSigs.getEventPointer (0)->message.getTimeSignatureInfo (num, den);
                    if (num >= 1 && num <= 32 && den >= 1 && den <= 32)
                    {
                        out.scan.fileTimeSigNum = num;
                        out.scan.fileTimeSigDen = den;
                        out.scan.hasFileTimeSig = true;
                    }
                }
            }

            // Collect raw events per (trackIndex, channel) without silently dropping parts above 32.
            struct TempPart
            {
                int sourceTrack = 0;
                int channel = 0;
                int program = -1;
                std::string name;
                std::vector<RawEvent> raw;
                std::vector<model::MidiEventAt> legacy;
                bool hasNotes = false;
            };
            std::vector<TempPart> tempParts;

            for (int t = 0; t < midi.getNumTracks(); ++t)
            {
                const auto* track = midi.getTrack (t);
                if (track == nullptr)
                    continue;
                std::string trackName;
                std::map<int, size_t> byChannel;
                for (int i = 0; i < track->getNumEvents(); ++i)
                {
                    const auto& m = track->getEventPointer (i)->message;
                    if (m.isTrackNameEvent() && trackName.empty())
                        trackName = m.getTextFromTextMetaEvent().trim().toStdString();
                    if (! m.isNoteOnOrOff() && ! m.isController() && ! m.isPitchWheel() && ! m.isProgramChange())
                        continue;
                    const int channel = std::clamp (m.getChannel() - 1, 0, 15);
                    auto it = byChannel.find (channel);
                    if (it == byChannel.end())
                    {
                        it = byChannel.emplace (channel, tempParts.size()).first;
                        TempPart tp;
                        tp.sourceTrack = t;
                        tp.channel = channel;
                        tempParts.push_back (std::move (tp));
                    }
                    auto& part = tempParts[it->second];
                    if (m.isProgramChange() && ! part.hasNotes)
                    {
                        part.program = m.getProgramChangeNumber();
                        continue;
                    }
                    const auto* raw = m.getRawData();
                    const double beat = std::max (0.0, m.getTimeStamp() / static_cast<double> (ppq));
                    const std::uint8_t d1 = m.getRawDataSize() > 1 ? raw[1] : std::uint8_t (0);
                    const std::uint8_t d2 = m.getRawDataSize() > 2 ? raw[2] : std::uint8_t (0);
                    part.raw.push_back ({ beat, raw[0], d1, d2 });
                    part.legacy.push_back ({ beat, raw[0], d1, d2 });
                    if (m.isNoteOn() && m.getVelocity() > 0)
                        part.hasNotes = true;
                }
                for (const auto& [ch, idx] : byChannel)
                    tempParts[idx].name = trackName;
            }

            // Keep only note-bearing parts.
            tempParts.erase (std::remove_if (tempParts.begin(), tempParts.end(),
                                             [] (const TempPart& p) { return ! p.hasNotes; }),
                             tempParts.end());
            if (tempParts.empty())
                return core::Result::failure ("The MIDI file has no notes.");
            if (static_cast<int> (tempParts.size()) > maxParts)
                return core::Result::failure ("This MIDI file has " + std::to_string (tempParts.size())
                                              + " note-bearing parts, which exceeds the 32-part limit.");

            int index = 0;
            for (auto& tp : tempParts)
            {
                const int partIdx = index++;
                ParsedMidiPayload::PartData pd;
                pd.info.key = { scanId, tp.sourceTrack, tp.channel };
                pd.info.sourceTrack = tp.sourceTrack;
                pd.info.channel = tp.channel;
                pd.info.program = tp.program;
                pd.info.name = tp.name;

                auto displayName = tp.name;
                if (displayName.empty())
                    displayName = pd.info.drums()
                                      ? std::string ("Drums")
                                      : fallbackName + (tempParts.size() > 1 ? " " + std::to_string (partIdx + 1) : "");
                if (displayName.size() > 60)
                    displayName.resize (60);
                pd.info.trackName = displayName;

                auto paired = extractPartEvents (tp.raw, partIdx);
                pd.info.notes = static_cast<int> (paired.notes.size());
                pd.info.unpairedNotes = paired.unpairedNotes;
                pd.info.ambiguousRepeatedNotes = paired.ambiguousRepeatedNotes;
                pd.info.droppedControls = paired.droppedControls;
                int ctrlCount = 0;
                for (const auto& [lane, pts] : paired.controls)
                    ctrlCount += static_cast<int> (pts.size());
                pd.info.controlPoints = ctrlCount;

                if (! paired.notes.empty())
                {
                    pd.info.firstBeat = paired.notes.front().startBeat;
                    pd.info.lastBeat = pd.info.firstBeat;
                    for (const auto& n : paired.notes)
                        pd.info.lastBeat = std::max (pd.info.lastBeat, n.startBeat + n.lengthBeats);
                }

                pd.notes = std::move (paired.notes);
                pd.controls = std::move (paired.controls);
                pd.legacyEvents = std::move (tp.legacy);

                out.scan.parts.push_back (pd.info);
                out.parts.push_back (std::move (pd));
            }

            return core::Result::success();
        }

        /** Shifts a single part's control map by `-offsetBeat`, carrying in the effective value at `offsetBeat`. */
        std::map<int, std::vector<model::ControlPoint>> shiftPartControls (
            const std::map<int, std::vector<model::ControlPoint>>& src, double offsetBeat)
        {
            std::map<int, std::vector<model::ControlPoint>> out;
            for (const auto& [lane, pts] : src)
            {
                if (pts.empty())
                    continue;
                std::vector<model::ControlPoint> shifted;
                if (offsetBeat > eps)
                {
                    // Carry effective controller/patch state at trimmed origin if any event occurred <= offsetBeat.
                    bool hasPrior = std::any_of (pts.begin(), pts.end(),
                                                 [offsetBeat] (const model::ControlPoint& p) { return p.beat <= offsetBeat + eps; });
                    if (hasPrior)
                    {
                        const float v = model::controlValueAt (pts, offsetBeat, model::controllerDefault (lane));
                        shifted.push_back ({ 0.0, v });
                    }
                }
                for (const auto& p : pts)
                {
                    if (p.beat < offsetBeat - eps)
                        continue;
                    const double b = std::max (0.0, p.beat - offsetBeat);
                    if (! shifted.empty() && std::abs (shifted.back().beat - b) < 1.0e-7)
                        shifted.back().value = p.value;
                    else
                        shifted.push_back ({ b, p.value });
                }
                if (! shifted.empty())
                    out[lane] = std::move (shifted);
            }
            return out;
        }

        std::string soundSpecForPart (const MidiImportPlanRequest& req, const MidiPart& part)
        {
            if (const auto it = req.partSounds.find (part.key); it != req.partSounds.end())
                return it->second;
            return {};
        }

        model::Id resolveOrCreateInstrument (model::Project& song, const MidiPart& part,
                                             const std::string& soundSpec, bool generalMidi,
                                             const std::vector<model::PlannedNote>& notes,
                                             std::vector<model::Id>& createdIds)
        {
            const juce::String sound (soundSpec);
            const auto& name = part.trackName;
            if (sound.startsWith ("rack:"))
            {
                const auto id = static_cast<model::Id> (sound.fromFirstOccurrenceOf ("rack:", false, false).getLargeIntValue());
                if (const auto* inst = song.findInstrument (id); inst != nullptr && ! model::isDrum (inst->kind))
                    return id;
            }
            else if (sound.startsWith ("synth:"))
            {
                const auto preset = sound.fromFirstOccurrenceOf ("synth:", false, false);
                const auto id = song.addInstrument (name, model::InstrumentKind::synth);
                if (auto* inst = song.findInstrument (id))
                    inst->preset = (preset == "bass" || preset == "lead" || preset == "pad") ? preset.toStdString() : "keys";
                createdIds.push_back (id);
                return id;
            }
            else if (sound.startsWith ("gm:"))
            {
                const auto fields = juce::StringArray::fromTokens (sound.fromFirstOccurrenceOf ("gm:", false, false), ":", {});
                const auto bank = ! fields.isEmpty() && fields[0].getIntValue() == model::gm::drumBank ? model::gm::drumBank : 0;
                const auto program = fields.size() > 1 ? juce::jlimit (0, 127, fields[1].getIntValue()) : 0;
                const auto id = song.addInstrument (part.name.empty() ? model::gm::soundName (bank, program) : name,
                                                    model::InstrumentKind::soundfont);
                if (auto* inst = song.findInstrument (id))
                {
                    inst->bank = bank;
                    inst->program = program;
                }
                createdIds.push_back (id);
                return id;
            }
            else if (sound.startsWith ("plugin:"))
            {
                const auto path = sound.fromFirstOccurrenceOf ("plugin:", false, false);
                if (path.isNotEmpty())
                {
                    const auto id = song.addInstrument (name, model::InstrumentKind::plugin, path.toStdString());
                    createdIds.push_back (id);
                    return id;
                }
            }

            if (generalMidi)
            {
                const auto bank = part.drums() ? model::gm::drumBank : 0;
                const auto program = std::max (0, part.program);
                const auto id = song.addInstrument (part.name.empty() ? model::gm::soundName (bank, program) : name,
                                                    model::InstrumentKind::soundfont);
                if (auto* inst = song.findInstrument (id))
                {
                    inst->bank = bank;
                    inst->program = program;
                }
                createdIds.push_back (id);
                return id;
            }

            // Built-in synth fallback (bass for low parts, keys otherwise)
            double sum = 0.0;
            for (const auto& n : notes)
                sum += n.key;
            const auto id = song.addInstrument (name, model::InstrumentKind::synth);
            if (auto* inst = song.findInstrument (id))
                inst->preset = (! notes.empty() && sum / static_cast<double> (notes.size()) < 48.0) ? "bass" : "keys";
            createdIds.push_back (id);
            return id;
        }

        std::string describePartSound (const model::Project& song, const MidiPart& part,
                                       const std::string& soundSpec, bool generalMidi)
        {
            const juce::String sound (soundSpec);
            if (sound.startsWith ("rack:"))
            {
                const auto id = static_cast<model::Id> (sound.fromFirstOccurrenceOf ("rack:", false, false).getLargeIntValue());
                if (const auto* inst = song.findInstrument (id))
                    return "Rack: " + inst->name;
            }
            if (sound.startsWith ("synth:"))
                return "Built-in synth (" + sound.fromFirstOccurrenceOf ("synth:", false, false).toStdString() + ")";
            if (sound.startsWith ("gm:"))
            {
                const auto fields = juce::StringArray::fromTokens (sound.fromFirstOccurrenceOf ("gm:", false, false), ":", {});
                const auto bank = ! fields.isEmpty() && fields[0].getIntValue() == model::gm::drumBank ? model::gm::drumBank : 0;
                const auto prog = fields.size() > 1 ? juce::jlimit (0, 127, fields[1].getIntValue()) : 0;
                return "GM: " + model::gm::soundName (bank, prog);
            }
            if (sound.startsWith ("plugin:"))
                return "Plugin";
            if (generalMidi)
            {
                const auto bank = part.drums() ? model::gm::drumBank : 0;
                return "GM: " + model::gm::soundName (bank, std::max (0, part.program));
            }
            return part.drums() ? "Built-in drum voices" : "Built-in synth (auto)";
        }

        void writeNotesToPattern (model::Project& song, model::Pattern& pat, model::Id instId,
                                  const std::vector<model::PlannedNote>& notes,
                                  double offsetIntoPattern, std::vector<model::Id>* addedNoteIds)
        {
            auto& dst = pat.notes[instId];
            dst.reserve (dst.size() + notes.size());
            for (const auto& pn : notes)
            {
                model::Note n;
                n.id = song.newId();
                n.startBeat = std::max (0.0, offsetIntoPattern + pn.startBeat);
                n.lengthBeats = std::max (minImportedNoteBeats, pn.lengthBeats);
                n.key = std::clamp (pn.key, 0, 127);
                n.velocity = std::clamp (pn.velocity, 0.01f, 1.0f);
                n.release = std::clamp (pn.release, 0.0f, 1.0f);
                n.pan = pn.pan;
                n.finePitch = pn.finePitch;
                n.modX = pn.modX;
                n.modY = pn.modY;
                n.group = pn.group;
                n.slide = pn.slide;
                n.porta = pn.porta;
                if (addedNoteIds != nullptr)
                    addedNoteIds->push_back (n.id);
                dst.push_back (std::move (n));
            }
        }
    }

    bool isMidiFileExtension (const juce::File& file) noexcept
    {
        const auto ext = file.getFileExtension().toLowerCase();
        return ext == ".mid" || ext == ".midi";
    }

    core::Result scanMidiData (const void* data, size_t size, const std::string& fallbackName, MidiScan& out)
    {
        out = {};
        ParsedMidiPayload payload;
        if (auto r = parseMidiPayload (data, size, fallbackName, payload); r.failed())
            return r;
        out = std::move (payload.scan);
        return core::Result::success();
    }

    core::Result scanMidiFile (const juce::File& file, MidiScan& out)
    {
        juce::MemoryBlock bytes;
        if (auto r = readFileBytes (file, bytes); r.failed())
            return r;
        return scanMidiData (bytes.getData(), bytes.getSize(), file.getFileNameWithoutExtension().toStdString(), out);
    }

    core::Result planMidiImportData (const void* data, size_t size, const std::string& fallbackName,
                                     const model::Project& song, const MidiImportPlanRequest& request,
                                     MidiImportPlan& outPlan)
    {
        outPlan = {};
        auto payload = std::make_shared<ParsedMidiPayload>();
        if (auto r = parseMidiPayload (data, size, fallbackName, *payload); r.failed())
            return r;

        outPlan.scan = payload->scan;
        outPlan.payload = payload;
        const double anchor = std::max (0.0, request.anchorBeat);

        // 1. Resolve selected parts by stable MidiPartKey.
        std::set<model::MidiPartKey> filterKeys (request.selectedParts.begin(), request.selectedParts.end());
        std::vector<size_t> selectedIndices;
        for (size_t i = 0; i < payload->parts.size(); ++i)
        {
            if (! request.usePartFilter || filterKeys.count (payload->parts[i].info.key) != 0)
                selectedIndices.push_back (i);
        }
        if (selectedIndices.empty())
        {
            outPlan.blockers.push_back ("No MIDI parts are selected.");
            return core::Result::success();
        }

        // Determine if target is a single pitched instrument.
        const bool isPianoRoll = (request.entry == MidiImportEntry::pianoRoll);
        const bool isOneInst = isPianoRoll || request.outputMode == model::MidiOutputMode::oneClipOneInstrument;
        bool oneInstIsPitched = true;
        if (isOneInst)
        {
            if (request.targetInstrumentId != model::invalidId)
            {
                if (song.findInstrument (request.targetInstrumentId) == nullptr)
                    outPlan.blockers.push_back ("The target instrument no longer exists.");
                else
                    oneInstIsPitched = ! isDrumInstrument (song, request.targetInstrumentId);
            }
            else if (! request.oneInstrumentSoundSpec.empty())
            {
                oneInstIsPitched = ! isSpecDrumKit (song, request.oneInstrumentSoundSpec);
            }
            else if (isPianoRoll)
            {
                outPlan.blockers.push_back ("Choose or create a destination instrument for the Piano Roll import.");
            }
        }

        // Piano Roll destination checks.
        if (isPianoRoll)
        {
            if (request.patternEditMode != model::PatternEditMode::newPattern)
            {
                const auto* pat = song.findPattern (request.targetPatternId);
                if (pat == nullptr)
                {
                    outPlan.blockers.push_back ("The target pattern no longer exists. Choose New pattern or select a pattern.");
                }
                else
                {
                    outPlan.patternReferenceCount = model::countPatternReferences (song, pat->id);
                    if (request.targetInstrumentId != model::invalidId)
                    {
                        if (const auto it = pat->notes.find (request.targetInstrumentId); it != pat->notes.end())
                            outPlan.existingNotesToReplace = static_cast<int> (it->second.size());
                        if (const auto it = pat->steps.find (request.targetInstrumentId); it != pat->steps.end())
                            for (const auto v : it->second)
                                if (v > 0)
                                    ++outPlan.existingStepsToReplace;
                        if (const auto it = pat->controls.find (request.targetInstrumentId); it != pat->controls.end())
                            for (const auto& [lane, pts] : it->second)
                                outPlan.existingControlsToReplace += static_cast<int> (pts.size());
                    }
                    if (request.patternEditMode == model::PatternEditMode::replaceInstrument
                        && ! request.confirmReplaceInstrument
                        && (outPlan.existingNotesToReplace > 0 || outPlan.existingStepsToReplace > 0 || outPlan.existingControlsToReplace > 0))
                    {
                        outPlan.blockers.push_back ("Confirm replacing existing instrument content ("
                                                    + std::to_string (outPlan.existingNotesToReplace) + " notes, "
                                                    + std::to_string (outPlan.existingStepsToReplace) + " steps, "
                                                    + std::to_string (outPlan.existingControlsToReplace) + " control points).");
                    }
                }
            }
        }

        // 2. Determine which selected parts are playable and compute the common musical time origin.
        double earliestNote = std::numeric_limits<double>::infinity();
        double latestEnd = 0.0;
        std::vector<size_t> activeIndices;
        std::set<model::InstrumentKind> builtInDrumKinds;

        for (const auto idx : selectedIndices)
        {
            const auto& part = payload->parts[idx];
            if (isOneInst && oneInstIsPitched && part.info.drums() && ! request.includeDrumsInPitched)
            {
                outPlan.excludedDrumNotes += part.info.notes;
                continue;
            }

            // Check built-in drum fallback skips when GM is off and no explicit non-auto sound override.
            const auto spec = soundSpecForPart (request, part.info);
            const bool usesBuiltInDrums = (! isOneInst && ! request.generalMidi && part.info.drums() && spec.empty());
            int playableInPart = 0;
            for (const auto& n : part.notes)
            {
                if (usesBuiltInDrums)
                {
                    const auto dk = drumFor (n.key);
                    if (! dk)
                    {
                        ++outPlan.skippedUnsupportedDrumNotes;
                        continue;
                    }
                    builtInDrumKinds.insert (*dk);
                }
                ++playableInPart;
                earliestNote = std::min (earliestNote, n.startBeat);
                latestEnd = std::max (latestEnd, n.startBeat + n.lengthBeats);
            }
            if (playableInPart > 0)
            {
                activeIndices.push_back (idx);
                outPlan.includedParts.push_back (part.info);
                outPlan.unpairedNotes += part.info.unpairedNotes;
                outPlan.ambiguousRepeatedNotes += part.info.ambiguousRepeatedNotes;
                outPlan.droppedControls += part.info.droppedControls;
                outPlan.resolvedPartSoundDescriptions.push_back (
                    describePartSound (song, part.info, spec, request.generalMidi));
            }
        }

        if (outPlan.excludedDrumNotes > 0)
            addExclusion (outPlan.exclusions, "Channel 10 drum notes excluded from pitched instrument", outPlan.excludedDrumNotes);
        if (outPlan.skippedUnsupportedDrumNotes > 0)
        {
            addExclusion (outPlan.exclusions, "Unsupported GM drum keys skipped by built-in drum voices", outPlan.skippedUnsupportedDrumNotes);
            appendUnique (outPlan.warnings, std::to_string (outPlan.skippedUnsupportedDrumNotes)
                                            + " drum note(s) have no built-in drum voice mapping and will be skipped (install a GM SoundFont to keep all percussion keys).");
        }
        outPlan.builtInDrumVoiceLanes = static_cast<int> (builtInDrumKinds.size());
        if (outPlan.builtInDrumVoiceLanes > 1)
            appendUnique (outPlan.warnings, "Built-in drum fallback expands percussion into "
                                            + std::to_string (outPlan.builtInDrumVoiceLanes) + " separate drum voice lanes.");

        if (activeIndices.empty() || ! std::isfinite (earliestNote))
        {
            outPlan.blockers.push_back ("No playable notes remain with the current selection and instrument settings.");
            return core::Result::success();
        }

        // Common time origin: 0 unless alignFirstNote is enabled, in which case earliest selected playable note across ALL included parts.
        outPlan.commonOffsetBeat = request.alignFirstNote ? std::max (0.0, earliestNote) : 0.0;
        const double localSpan = std::max (minImportedNoteBeats, latestEnd - outPlan.commonOffsetBeat);

        // Compute exact target start, end, and capacity.
        const double bar = std::max (0.25, song.beatsPerBar());
        outPlan.startBeat = anchor;
        outPlan.endBeat = anchor + localSpan;
        outPlan.lengthBeats = isPianoRoll ? (anchor + localSpan) : localSpan;

        // If blending into an existing pattern, consider existing pattern length too.
        double finalPatternLenBeats = outPlan.lengthBeats;
        if (isPianoRoll && request.patternEditMode != model::PatternEditMode::newPattern)
        {
            if (const auto* pat = song.findPattern (request.targetPatternId))
            {
                const double existingLen = pat->lengthBeats();
                if (request.patternEditMode == model::PatternEditMode::blend)
                    finalPatternLenBeats = std::max (existingLen, outPlan.endBeat);
                else
                    finalPatternLenBeats = std::max (existingLen, outPlan.endBeat);
                if (outPlan.endBeat > existingLen + eps && outPlan.patternReferenceCount > 1 && ! request.makeIndependentCopy)
                {
                    outPlan.recommendIndependentCopy = true;
                    appendUnique (outPlan.warnings, "Pattern is shared by " + std::to_string (outPlan.patternReferenceCount)
                                                    + " clip(s) across arrangements; extending it affects all occurrences unless Make independent copy is enabled.");
                }
            }
            if (request.targetClipId != model::invalidId)
            {
                const model::Clip* activeClip = nullptr;
                for (const auto& t : song.tracks)
                    for (const auto& c : t.clips)
                        if (c.id == request.targetClipId)
                            activeClip = &c;
                if (activeClip != nullptr)
                {
                    if (outPlan.endBeat > activeClip->lengthBeats + eps)
                    {
                        outPlan.extendsBeyondActiveClip = true;
                        appendUnique (outPlan.warnings, "Imported notes extend past the active clip's visible length.");
                    }
                }
            }
        }

        outPlan.requiredSteps = stepsNeeded (isPianoRoll ? finalPatternLenBeats : localSpan);
        const bool isSeparate = (! isPianoRoll && request.outputMode == model::MidiOutputMode::separateTracks);
        const bool autoSplitBars = (isSeparate && request.splitBars > 0);
        outPlan.exceedsPatternLimit = (! autoSplitBars) && ((isPianoRoll ? outPlan.endBeat : localSpan) > maxPatternBeats + eps);

        // 3. Analyze conflicts when multiple parts route to one destination instrument.
        std::vector<model::PlannedNote> mergedNotes;
        std::map<int, std::vector<model::PlannedControl>> mergedControls;
        int totalNotesCount = 0;
        int totalControlCount = 0;

        for (size_t k = 0; k < activeIndices.size(); ++k)
        {
            const auto& part = payload->parts[activeIndices[k]];
            const auto spec = soundSpecForPart (request, part.info);
            const bool usesBuiltInDrums = (! isOneInst && ! request.generalMidi && part.info.drums() && spec.empty());

            for (auto n : part.notes)
            {
                if (usesBuiltInDrums && ! drumFor (n.key))
                    continue;
                n.startBeat = std::max (0.0, n.startBeat - outPlan.commonOffsetBeat);
                n.sourceIndex = static_cast<int> (k);
                ++totalNotesCount;
                if (isOneInst)
                    mergedNotes.push_back (n);
            }

            if (! usesBuiltInDrums)
            {
                const auto shifted = shiftPartControls (part.controls, outPlan.commonOffsetBeat);
                for (const auto& [lane, pts] : shifted)
                {
                    if (isOneInst && request.stripProgramChangesInOneInstrument && isBankOrProgramLane (lane))
                        continue;
                    if (isOneInst)
                    {
                        for (const auto& pt : pts)
                            mergedControls[lane].push_back ({ lane, pt.beat, pt.value, static_cast<int> (k) });
                    }
                    else
                    {
                        totalControlCount += static_cast<int> (pts.size());
                    }
                }
            }
        }

        if (isOneInst)
        {
            model::analyzeTargetConflicts (request.targetInstrumentId, mergedNotes, mergedControls,
                                           outPlan.conflicts, outPlan.keyOverlaps);
            for (const auto& [lane, pts] : mergedControls)
            {
                const auto resolved = model::resolveControlLane (lane, pts, request.conflictPolicy, request.preferredConflictSource);
                totalControlCount += static_cast<int> (resolved.size());
            }
            if (request.stripProgramChangesInOneInstrument)
            {
                bool hadProgram = false;
                for (const auto idx : activeIndices)
                {
                    const auto& p = payload->parts[idx];
                    if (p.info.program >= 0 || p.controls.count (model::programLane) > 0
                        || p.controls.count (0) > 0 || p.controls.count (32) > 0)
                        hadProgram = true;
                }
                if (hadProgram)
                    appendUnique (outPlan.warnings, "Incoming program changes and bank-select CCs are stripped by default so the chosen destination sound stays selected.");
            }
            if (! outPlan.keyOverlaps.empty())
                appendUnique (outPlan.warnings, std::to_string (outPlan.keyOverlaps.size())
                                                + " same-key overlap(s) across parts mapped to the same instrument.");
            if (! outPlan.conflicts.empty())
                appendUnique (outPlan.warnings, std::to_string (outPlan.conflicts.size())
                                                + " controller/program conflict(s) across parts mapped to the same instrument.");
        }

        outPlan.totalNotes = totalNotesCount;
        outPlan.totalControlPoints = totalControlCount;

        if (outPlan.unpairedNotes > 0)
            appendUnique (outPlan.warnings, std::to_string (outPlan.unpairedNotes) + " unpaired note(s) were closed automatically.");
        if (outPlan.ambiguousRepeatedNotes > 0)
            appendUnique (outPlan.warnings, std::to_string (outPlan.ambiguousRepeatedNotes) + " repeated same-key note(s) overlapped in the source file.");

        // 4. Capacity overflow check.
        if (outPlan.exceedsPatternLimit)
        {
            if (request.overflowPolicy == model::OverflowPolicy::reject)
            {
                outPlan.blockers.push_back (isPianoRoll
                    ? "Imported span exceeds the 1,024-beat (4,096-step) pattern limit. Choose Split into sequential patterns (no Arrangement tracks added) or Cancel."
                    : "Imported span exceeds the 1,024-beat (4,096-step) single-pattern limit. Choose Split into sequential clips or Cancel.");
            }
            else
            {
                // Preview chunk count & retriggered notes using splitIntoPatternChunks on aggregate timeline.
                std::map<model::Id, model::PlannedLaneData> dummyLanes;
                for (size_t k = 0; k < activeIndices.size(); ++k)
                {
                    const auto& part = payload->parts[activeIndices[k]];
                    const auto dummyId = static_cast<model::Id> (k + 1);
                    auto& ld = dummyLanes[dummyId];
                    ld.instrumentId = dummyId;
                    for (auto n : part.notes)
                    {
                        n.startBeat = std::max (0.0, n.startBeat - outPlan.commonOffsetBeat);
                        ld.notes.push_back (n);
                    }
                    ld.controls = shiftPartControls (part.controls, outPlan.commonOffsetBeat);
                }
                const auto previewChunks = model::splitIntoPatternChunks (dummyLanes, anchor, localSpan, fallbackName);
                outPlan.chunkCount = static_cast<int> (previewChunks.size());
                for (const auto& ch : previewChunks)
                    outPlan.splitRetriggeredNotes += ch.retriggeredNotes;
                if (outPlan.splitRetriggeredNotes > 0)
                    appendUnique (outPlan.warnings, std::to_string (outPlan.splitRetriggeredNotes)
                                                    + " held note(s) cross a 1,024-beat split boundary and will retrigger.");
            }
        }
        else
        {
            outPlan.chunkCount = 1;
        }

        // 5. Tempo preview (Arrangement only).
        if (! isPianoRoll && payload->scan.fileBpm >= 20.0 && payload->scan.fileBpm <= 999.0)
        {
            const bool emptyArr = std::all_of (song.tracks.begin(), song.tracks.end(), [] (const auto& t) { return t.clips.empty(); });
            outPlan.tempoWillAdopt = (request.tempo == MidiImportOptions::Tempo::useFile)
                                  || (request.tempo == MidiImportOptions::Tempo::automatic && emptyArr);
            if (outPlan.tempoWillAdopt && ! song.tempoPoints.empty())
            {
                outPlan.willReplaceTempoPoints = true;
                appendUnique (outPlan.warnings, "Adopting file tempo will replace " + std::to_string (song.tempoPoints.size())
                                                + " existing tempo point(s). Later file tempo changes will be anchored at beat "
                                                + std::to_string (static_cast<int> (std::round (anchor))) + ".");
            }
        }

        // 6. Destination & object counts preview.
        if (isPianoRoll)
        {
            outPlan.trackCount = 0;
            outPlan.clipCount = 0;
            outPlan.patternCount = (request.patternEditMode == model::PatternEditMode::newPattern || request.makeIndependentCopy)
                                       ? std::max (1, outPlan.chunkCount)
                                       : (outPlan.exceedsPatternLimit ? std::max (1, outPlan.chunkCount) : 0);
            const auto* pat = song.findPattern (request.targetPatternId);
            const auto* inst = song.findInstrument (request.targetInstrumentId);
            std::ostringstream ds;
            if (request.patternEditMode == model::PatternEditMode::newPattern)
                ds << "New pattern (no Arrangement track)";
            else if (request.makeIndependentCopy)
                ds << "Independent copy of " << (pat ? pat->name : "pattern") << " (no new Arrangement track)";
            else
                ds << (request.patternEditMode == model::PatternEditMode::replaceInstrument ? "Replace in " : "Blend into ")
                   << (pat ? pat->name : "pattern");
            if (inst != nullptr)
                ds << " -> " << inst->name;
            outPlan.destinationSummary = ds.str();
        }
        else if (isSeparate)
        {
            const auto* targetTrack = song.findTrack (request.targetTrackId);
            const bool onTarget = (activeIndices.size() == 1 && model::isMidiClipTrackEligible (song, targetTrack));
            outPlan.usesTargetTrack = onTarget;
            outPlan.resolvedTargetTrackId = onTarget ? targetTrack->id : model::invalidId;
            outPlan.trackCount = onTarget ? 0 : static_cast<int> (activeIndices.size());
            outPlan.patternCount = static_cast<int> (activeIndices.size()) * std::max (1, outPlan.chunkCount);
            outPlan.clipCount = outPlan.patternCount;
            std::ostringstream ds;
            const int startBar = static_cast<int> (std::floor (anchor / bar + eps)) + 1;
            if (onTarget)
                ds << "Track \"" << targetTrack->name << "\" at bar " << startBar;
            else
                ds << activeIndices.size() << (activeIndices.size() == 1 ? " new MIDI track" : " new MIDI tracks") << " at bar " << startBar;
            outPlan.destinationSummary = ds.str();
        }
        else
        {
            // One clip (Keep instruments or One instrument)
            const auto* targetTrack = song.findTrack (request.targetTrackId);
            const bool onTarget = model::isMidiClipTrackEligible (song, targetTrack);
            outPlan.usesTargetTrack = onTarget;
            outPlan.resolvedTargetTrackId = onTarget ? targetTrack->id : model::invalidId;
            outPlan.trackCount = onTarget ? 0 : 1;
            outPlan.patternCount = std::max (1, outPlan.chunkCount);
            outPlan.clipCount = outPlan.patternCount;
            const int startBar = static_cast<int> (std::floor (anchor / bar + eps)) + 1;
            std::ostringstream ds;
            if (onTarget)
                ds << "One clip on \"" << targetTrack->name << "\" at bar " << startBar;
            else
                ds << "One clip on a new MIDI track at bar " << startBar;
            if (outPlan.chunkCount > 1)
                ds << " (" << outPlan.chunkCount << " sequential clips)";
            outPlan.destinationSummary = ds.str();
        }

        outPlan.valid = outPlan.blockers.empty();
        return core::Result::success();
    }

    core::Result planMidiImportFile (const juce::File& file, const model::Project& song,
                                     const MidiImportPlanRequest& request, MidiImportPlan& outPlan)
    {
        if (! isMidiFileExtension (file))
            return core::Result::failure ("Only .mid and .midi files can be imported as MIDI.");
        juce::MemoryBlock bytes;
        if (auto r = readFileBytes (file, bytes); r.failed())
            return r;
        return planMidiImportData (bytes.getData(), bytes.getSize(), file.getFileNameWithoutExtension().toStdString(),
                                   song, request, outPlan);
    }

    core::Result applyMidiImportPlan (model::Project& song, const MidiImportPlan& plan,
                                      const MidiImportPlanRequest& request, MidiImportResult& out)
    {
        out = {};
        if (! plan.valid || ! plan.payload)
            return core::Result::failure (plan.blockers.empty() ? "MIDI import plan is not valid." : plan.blockers.front());

        const auto& payload = *plan.payload;
        out.fileBpm = payload.scan.fileBpm;
        out.excludedDrumNotes = plan.excludedDrumNotes;
        out.unpairedNotes = plan.unpairedNotes;
        out.ambiguousRepeatedNotes = plan.ambiguousRepeatedNotes;
        out.droppedControls = plan.droppedControls;
        out.warnings = plan.warnings;

        const double anchor = std::max (0.0, request.anchorBeat);
        const bool isPianoRoll = (request.entry == MidiImportEntry::pianoRoll);
        const bool isSeparate = (! isPianoRoll && request.outputMode == model::MidiOutputMode::separateTracks);

        // Collect selected part indices matching the previewed includedParts.
        std::set<model::MidiPartKey> includedKeys;
        for (const auto& ip : plan.includedParts)
            includedKeys.insert (ip.key);
        std::vector<size_t> activeIndices;
        for (size_t i = 0; i < payload.parts.size(); ++i)
            if (includedKeys.count (payload.parts[i].info.key) != 0)
                activeIndices.push_back (i);
        if (activeIndices.empty())
            return core::Result::failure ("No playable MIDI parts remain.");

        // 1. Tempo adoption (Arrangement only — Piano Roll NEVER mutates song tempo or meter).
        if (! isPianoRoll && plan.tempoWillAdopt && payload.scan.fileBpm >= 20.0 && payload.scan.fileBpm <= 999.0)
        {
            song.bpm = std::round (payload.scan.fileBpm * 100.0) / 100.0;
            out.tempoAdopted = true;
            song.tempoPoints.clear();
            for (const auto& change : payload.tempoChanges)
                song.setTempoPoint (anchor + change.beat, std::round (change.bpm * 100.0) / 100.0);
        }

        // 2. Piano Roll path (NEVER creates Arrangement tracks or clips).
        if (isPianoRoll)
        {
            // Resolve destination instrument (existing or newly created inside transaction).
            model::Id dstInst = request.targetInstrumentId;
            if (dstInst == model::invalidId)
            {
                const auto& firstPart = payload.parts[activeIndices.front()];
                dstInst = resolveOrCreateInstrument (song, firstPart.info, request.oneInstrumentSoundSpec,
                                                     request.generalMidi, firstPart.notes, out.createdInstrumentIds);
            }
            if (song.findInstrument (dstInst) == nullptr)
                return core::Result::failure ("Target instrument does not exist.");

            // Combine all active parts into one lane shifted by commonOffsetBeat.
            model::PlannedLaneData laneData;
            laneData.instrumentId = dstInst;
            std::map<int, std::vector<model::PlannedControl>> rawControls;
            double maxLocalEnd = 0.0;

            for (size_t k = 0; k < activeIndices.size(); ++k)
            {
                const auto& part = payload.parts[activeIndices[k]];
                for (auto n : part.notes)
                {
                    n.startBeat = std::max (0.0, n.startBeat - plan.commonOffsetBeat);
                    n.sourceIndex = static_cast<int> (k);
                    maxLocalEnd = std::max (maxLocalEnd, n.startBeat + n.lengthBeats);
                    laneData.notes.push_back (n);
                }
                const auto shifted = shiftPartControls (part.controls, plan.commonOffsetBeat);
                for (const auto& [lane, pts] : shifted)
                {
                    if (request.stripProgramChangesInOneInstrument && isBankOrProgramLane (lane))
                        continue;
                    for (const auto& pt : pts)
                        rawControls[lane].push_back ({ lane, pt.beat, pt.value, static_cast<int> (k) });
                }
            }
            std::stable_sort (laneData.notes.begin(), laneData.notes.end(),
                              [] (const model::PlannedNote& a, const model::PlannedNote& b) { return a.startBeat < b.startBeat; });
            for (const auto& [lane, pts] : rawControls)
            {
                auto resolved = model::resolveControlLane (lane, pts, request.conflictPolicy, request.preferredConflictSource);
                if (! resolved.empty())
                    laneData.controls[lane] = std::move (resolved);
            }

            // If oversized (> 1024 beats) and splitSequential, create sequential patterns in pattern list WITHOUT tracks/clips.
            if (anchor + maxLocalEnd > maxPatternBeats + eps)
            {
                if (request.overflowPolicy != model::OverflowPolicy::splitSequential)
                    return core::Result::failure ("Imported span exceeds 1,024 beats (4,096 steps).");

                std::map<model::Id, model::PlannedLaneData> lanesMap;
                // Offset by anchor before splitting if anchor > 0 and we're not starting fresh
                auto anchoredLane = laneData;
                if (anchor > eps)
                {
                    for (auto& n : anchoredLane.notes) n.startBeat += anchor;
                    for (auto& [lane, pts] : anchoredLane.controls)
                        for (auto& pt : pts) pt.beat += anchor;
                }
                lanesMap[dstInst] = std::move (anchoredLane);
                const auto chunks = model::splitIntoPatternChunks (lanesMap, 0.0, anchor + maxLocalEnd,
                                                                   payload.scan.fallbackName.empty() ? "Imported MIDI" : payload.scan.fallbackName);
                for (const auto& ch : chunks)
                {
                    const auto patId = song.addPattern (ch.name);
                    if (auto* pat = song.findPattern (patId))
                    {
                        pat->lengthSteps = std::clamp (ch.lengthSteps, 1, model::maxPatternSteps);
                        if (const auto it = ch.lanes.find (dstInst); it != ch.lanes.end())
                        {
                            writeNotesToPattern (song, *pat, dstInst, it->second.notes, 0.0, &out.addedNoteIds);
                            out.notes += static_cast<int> (it->second.notes.size());
                            for (const auto& [lane, pts] : it->second.controls)
                            {
                                pat->controls[dstInst][lane] = pts;
                                out.controlPoints += static_cast<int> (pts.size());
                            }
                        }
                    }
                    out.createdPatternIds.push_back (patId);
                    ++out.patterns;
                }
                out.selectedPatternId = out.createdPatternIds.empty() ? model::invalidId : out.createdPatternIds.front();
                out.selectedInstrumentId = dstInst;
                out.importedStartBeat = anchor;
                out.importedEndBeat = anchor + maxLocalEnd;
                song.changed();
                out.summary = "Imported " + std::to_string (out.notes) + " notes into " + std::to_string (out.patterns) + " sequential patterns (no Arrangement tracks created).";
                return core::Result::success();
            }

            // Determine target pattern for Blend / Replace / New pattern / Make independent copy.
            model::Id dstPatId = request.targetPatternId;
            if (request.patternEditMode == model::PatternEditMode::newPattern)
            {
                dstPatId = song.addPattern (payload.scan.fallbackName.empty() ? "Imported MIDI" : payload.scan.fallbackName);
                out.createdPatternIds.push_back (dstPatId);
                ++out.patterns;
            }
            else if (request.makeIndependentCopy)
            {
                if (request.targetClipId != model::invalidId && song.findClip (request.targetClipId) != nullptr)
                {
                    dstPatId = model::clonePatternForClip (song, request.targetClipId);
                    out.createdPatternIds.push_back (dstPatId);
                    out.selectedClipId = request.targetClipId;
                    ++out.patterns;
                }
                else
                {
                    // No unambiguous active clip: create an independent copy in pattern list, leave placements untouched.
                    const auto* orig = song.findPattern (request.targetPatternId);
                    if (orig == nullptr)
                        return core::Result::failure ("Target pattern does not exist.");
                    model::Pattern copy = *orig;
                    copy.id = song.newId();
                    copy.name = orig->name + " (Copy)";
                    for (auto& [iid, nvec] : copy.notes)
                        for (auto& n : nvec)
                            n.id = song.newId();
                    dstPatId = copy.id;
                    song.patterns.push_back (std::move (copy));
                    out.createdPatternIds.push_back (dstPatId);
                    ++out.patterns;
                }
            }

            auto* pat = song.findPattern (dstPatId);
            if (pat == nullptr)
                return core::Result::failure ("Target pattern does not exist.");

            if (request.patternEditMode == model::PatternEditMode::replaceInstrument)
            {
                pat->notes.erase (dstInst);
                pat->steps.erase (dstInst);
                pat->controls.erase (dstInst);
            }

            const int needed = stepsNeeded (anchor + maxLocalEnd);
            if (request.patternEditMode == model::PatternEditMode::newPattern)
                pat->lengthSteps = std::clamp (needed, 1, model::maxPatternSteps);
            else if (needed > pat->lengthSteps)
            {
                pat->lengthSteps = std::clamp (needed, 1, model::maxPatternSteps);
                for (auto& [iid, st] : pat->steps)
                    st.resize (static_cast<size_t> (pat->lengthSteps), 0);
            }

            writeNotesToPattern (song, *pat, dstInst, laneData.notes, anchor, &out.addedNoteIds);
            out.notes = static_cast<int> (laneData.notes.size());

            // Write controls (Blend preserves destination data outside imported timestamps; Replace already cleared).
            for (const auto& [lane, pts] : laneData.controls)
            {
                auto& dstPts = pat->controls[dstInst][lane];
                for (const auto& pt : pts)
                {
                    const double at = anchor + pt.beat;
                    if (at >= pat->lengthBeats() - eps)
                        continue;
                    dstPts.push_back ({ at, pt.value });
                    ++out.controlPoints;
                }
                std::stable_sort (dstPts.begin(), dstPts.end(), [] (const auto& a, const auto& b) { return a.beat < b.beat; });
                if (lane != model::programLane)
                    model::simplifyControls (dstPts);
                if (dstPts.size() > model::maxControlPoints)
                    dstPts.resize (model::maxControlPoints);
            }

            out.selectedPatternId = dstPatId;
            out.selectedInstrumentId = dstInst;
            out.importedStartBeat = anchor;
            out.importedEndBeat = anchor + maxLocalEnd;
            song.changed();
            out.summary = "Imported " + std::to_string (out.notes) + " notes into pattern \"" + pat->name + "\"";
            if (out.excludedDrumNotes > 0)
                out.summary += " (" + std::to_string (out.excludedDrumNotes) + " drum notes excluded)";
            return core::Result::success();
        }

        // 3. Arrangement — Separate tracks mode (preserves legacy behavior + PartKey filtering + common origin).
        if (isSeparate)
        {
            const bool onTarget = plan.usesTargetTrack && model::isMidiClipTrackEligible (song, song.findTrack (request.targetTrackId));
            const int maxBars = request.splitBars > 0 ? request.splitBars : 0;

            for (size_t k = 0; k < activeIndices.size(); ++k)
            {
                const auto& part = payload.parts[activeIndices[k]];
                const auto spec = soundSpecForPart (request, part.info);
                const bool usesBuiltInDrums = (! request.generalMidi && part.info.drums() && spec.empty());

                std::map<model::Id, std::vector<model::RecordedNote>> byInstrument;
                if (usesBuiltInDrums)
                {
                    std::map<model::InstrumentKind, model::Id> kit;
                    for (const auto& inst : song.instruments)
                        if (model::isDrum (inst.kind) && kit.count (inst.kind) == 0)
                            kit[inst.kind] = inst.id;
                    for (const auto& pn : part.notes)
                    {
                        const auto kind = drumFor (pn.key);
                        if (! kind)
                        {
                            ++out.skippedDrumNotes;
                            continue;
                        }
                        if (kit.count (*kind) == 0)
                        {
                            const auto id = song.addInstrument (drumName (*kind), *kind);
                            kit[*kind] = id;
                            out.createdInstrumentIds.push_back (id);
                        }
                        model::RecordedNote rn;
                        rn.startBeat = anchor + std::max (0.0, pn.startBeat - plan.commonOffsetBeat);
                        rn.lengthBeats = pn.lengthBeats;
                        rn.key = 60;
                        rn.velocity = pn.velocity;
                        rn.pan = pn.pan;
                        rn.finePitch = pn.finePitch;
                        rn.modX = pn.modX;
                        rn.modY = pn.modY;
                        byInstrument[kit[*kind]].push_back (rn);
                    }
                }
                else
                {
                    const auto instId = resolveOrCreateInstrument (song, part.info, spec, request.generalMidi,
                                                                   part.notes, out.createdInstrumentIds);
                    auto& vec = byInstrument[instId];
                    vec.reserve (part.notes.size());
                    for (const auto& pn : part.notes)
                    {
                        model::RecordedNote rn;
                        rn.startBeat = anchor + std::max (0.0, pn.startBeat - plan.commonOffsetBeat);
                        rn.lengthBeats = pn.lengthBeats;
                        rn.key = pn.key;
                        rn.velocity = pn.velocity;
                        rn.pan = pn.pan;
                        rn.finePitch = pn.finePitch;
                        rn.modX = pn.modX;
                        rn.modY = pn.modY;
                        vec.push_back (rn);
                    }
                }
                if (byInstrument.empty())
                    continue;

                model::Id trackId = model::invalidId;
                if (onTarget)
                {
                    trackId = request.targetTrackId;
                    if (model::routing::hasDefaultName (*song.findTrack (trackId)))
                        (void) model::routing::renameTrack (song, trackId, part.info.trackName);
                }
                else
                {
                    trackId = song.addTrack (part.info.trackName);
                    out.createdTrackIds.push_back (trackId);
                }

                const auto take = model::addRecordedTake (song, trackId, byInstrument, anchor, anchor, part.info.trackName, maxBars);
                out.notes += take.notes;
                out.patterns += static_cast<int> (take.patterns.size());
                for (const auto pid : take.patterns) out.createdPatternIds.push_back (pid);
                for (const auto cid : take.clips) out.createdClipIds.push_back (cid);

                // Write shifted controls to created clip(s)
                if (! usesBuiltInDrums)
                {
                    const auto instId = byInstrument.begin()->first;
                    const auto shifted = shiftPartControls (part.controls, plan.commonOffsetBeat);
                    std::vector<model::RecordedControl> absoluteControls;
                    for (const auto& [lane, pts] : shifted)
                        for (const auto& pt : pts)
                            absoluteControls.push_back ({ anchor + pt.beat, lane, pt.value });
                    std::stable_sort (absoluteControls.begin(), absoluteControls.end(),
                                      [] (const model::RecordedControl& a, const model::RecordedControl& b) { return a.beat < b.beat; });
                    out.controlPoints += model::addRecordedControls (song, take, instId, absoluteControls);
                }
                if (out.selectedClipId == model::invalidId && ! take.clips.empty())
                {
                    out.selectedClipId = take.clips.front();
                    out.selectedPatternId = take.patterns.front();
                    out.selectedInstrumentId = byInstrument.begin()->first;
                }
                ++out.tracks;
            }
            song.changed();
            if (out.tracks == 0)
                return core::Result::failure ("The MIDI file has no notes this song can play.");
            out.importedStartBeat = anchor;
            out.importedEndBeat = plan.endBeat;
            out.summary = "Imported " + std::to_string (out.notes) + " notes across " + std::to_string (out.tracks) + " track(s)";
            return core::Result::success();
        }

        // 4. Arrangement — One clip (Keep instruments OR One instrument).
        std::map<model::Id, model::PlannedLaneData> localLanes;
        std::map<model::Id, std::map<int, std::vector<model::PlannedControl>>> rawControlsByTarget;
        model::Id singleTargetInst = model::invalidId;
        if (request.outputMode == model::MidiOutputMode::oneClipOneInstrument)
        {
            singleTargetInst = request.targetInstrumentId;
            if (singleTargetInst == model::invalidId)
            {
                const auto& firstPart = payload.parts[activeIndices.front()];
                singleTargetInst = resolveOrCreateInstrument (song, firstPart.info, request.oneInstrumentSoundSpec,
                                                              request.generalMidi, firstPart.notes, out.createdInstrumentIds);
            }
            if (song.findInstrument (singleTargetInst) == nullptr)
                return core::Result::failure ("Destination instrument does not exist.");
        }

        std::map<model::InstrumentKind, model::Id> builtInKit;
        for (const auto& inst : song.instruments)
            if (model::isDrum (inst.kind) && builtInKit.count (inst.kind) == 0)
                builtInKit[inst.kind] = inst.id;

        double maxLocalEnd = 0.0;
        model::Id primaryInst = model::invalidId;

        for (size_t k = 0; k < activeIndices.size(); ++k)
        {
            const auto& part = payload.parts[activeIndices[k]];
            const auto spec = soundSpecForPart (request, part.info);

            if (request.outputMode == model::MidiOutputMode::oneClipOneInstrument)
            {
                auto& ld = localLanes[singleTargetInst];
                ld.instrumentId = singleTargetInst;
                primaryInst = singleTargetInst;
                for (auto pn : part.notes)
                {
                    pn.startBeat = std::max (0.0, pn.startBeat - plan.commonOffsetBeat);
                    pn.sourceIndex = static_cast<int> (k);
                    maxLocalEnd = std::max (maxLocalEnd, pn.startBeat + pn.lengthBeats);
                    ld.notes.push_back (pn);
                }
                const auto shifted = shiftPartControls (part.controls, plan.commonOffsetBeat);
                for (const auto& [lane, pts] : shifted)
                {
                    if (request.stripProgramChangesInOneInstrument && isBankOrProgramLane (lane))
                        continue;
                    for (const auto& pt : pts)
                        rawControlsByTarget[singleTargetInst][lane].push_back ({ lane, pt.beat, pt.value, static_cast<int> (k) });
                }
            }
            else
            {
                // One clip · Keep instruments
                const bool usesBuiltInDrums = (! request.generalMidi && part.info.drums() && spec.empty());
                if (usesBuiltInDrums)
                {
                    for (auto pn : part.notes)
                    {
                        const auto kind = drumFor (pn.key);
                        if (! kind)
                        {
                            ++out.skippedDrumNotes;
                            continue;
                        }
                        if (builtInKit.count (*kind) == 0)
                        {
                            const auto id = song.addInstrument (drumName (*kind), *kind);
                            builtInKit[*kind] = id;
                            out.createdInstrumentIds.push_back (id);
                        }
                        const auto drumInst = builtInKit[*kind];
                        if (primaryInst == model::invalidId) primaryInst = drumInst;
                        auto& ld = localLanes[drumInst];
                        ld.instrumentId = drumInst;
                        pn.startBeat = std::max (0.0, pn.startBeat - plan.commonOffsetBeat);
                        pn.key = 60;
                        pn.sourceIndex = static_cast<int> (k);
                        maxLocalEnd = std::max (maxLocalEnd, pn.startBeat + pn.lengthBeats);
                        ld.notes.push_back (pn);
                    }
                }
                else
                {
                    const auto instId = resolveOrCreateInstrument (song, part.info, spec, request.generalMidi,
                                                                   part.notes, out.createdInstrumentIds);
                    if (primaryInst == model::invalidId) primaryInst = instId;
                    auto& ld = localLanes[instId];
                    ld.instrumentId = instId;
                    for (auto pn : part.notes)
                    {
                        pn.startBeat = std::max (0.0, pn.startBeat - plan.commonOffsetBeat);
                        pn.sourceIndex = static_cast<int> (k);
                        maxLocalEnd = std::max (maxLocalEnd, pn.startBeat + pn.lengthBeats);
                        ld.notes.push_back (pn);
                    }
                    const auto shifted = shiftPartControls (part.controls, plan.commonOffsetBeat);
                    for (const auto& [lane, pts] : shifted)
                        for (const auto& pt : pts)
                            rawControlsByTarget[instId][lane].push_back ({ lane, pt.beat, pt.value, static_cast<int> (k) });
                }
            }
        }

        // Resolve control lanes per destination instrument.
        for (auto& [instId, ld] : localLanes)
        {
            std::stable_sort (ld.notes.begin(), ld.notes.end(),
                              [] (const model::PlannedNote& a, const model::PlannedNote& b) { return a.startBeat < b.startBeat; });
            if (const auto cit = rawControlsByTarget.find (instId); cit != rawControlsByTarget.end())
            {
                for (const auto& [lane, pts] : cit->second)
                {
                    auto resolved = model::resolveControlLane (lane, pts, request.conflictPolicy, request.preferredConflictSource);
                    if (! resolved.empty())
                        ld.controls[lane] = std::move (resolved);
                }
            }
        }

        // Round single-clip length to whole bars if aligned, or exact span if fractional, preserving exact beats.
        const double clipSpan = std::max (minImportedNoteBeats, maxLocalEnd);
        const std::string baseName = payload.scan.fallbackName.empty() ? "Imported MIDI" : payload.scan.fallbackName;
        const auto chunks = model::splitIntoPatternChunks (localLanes, anchor, clipSpan, baseName);

        model::Id trackId = model::invalidId;
        if (plan.usesTargetTrack && model::isMidiClipTrackEligible (song, song.findTrack (request.targetTrackId)))
        {
            trackId = request.targetTrackId;
            if (model::routing::hasDefaultName (*song.findTrack (trackId)))
                (void) model::routing::renameTrack (song, trackId, baseName);
        }
        else
        {
            trackId = song.addTrack (baseName, model::TrackKind::midi);
            if (auto* tr = song.findTrack (trackId))
                if (const auto* inst = song.findInstrument (primaryInst))
                    tr->mixerChannel = inst->mixerChannel;
            out.createdTrackIds.push_back (trackId);
        }
        out.tracks = 1;

        for (const auto& ch : chunks)
        {
            const auto patId = song.addPattern (ch.name);
            if (auto* pat = song.findPattern (patId))
            {
                pat->lengthSteps = std::clamp (ch.lengthSteps, 1, model::maxPatternSteps);
                for (const auto& [instId, ld] : ch.lanes)
                {
                    writeNotesToPattern (song, *pat, instId, ld.notes, 0.0, &out.addedNoteIds);
                    out.notes += static_cast<int> (ld.notes.size());
                    for (const auto& [lane, pts] : ld.controls)
                    {
                        pat->controls[instId][lane] = pts;
                        out.controlPoints += static_cast<int> (pts.size());
                    }
                }
            }
            const auto clipId = song.addPatternClip (trackId, patId, ch.startBeat);
            if (auto* clip = song.findClip (clipId))
                clip->lengthBeats = std::max (minImportedNoteBeats, ch.lengthBeats);
            out.createdPatternIds.push_back (patId);
            out.createdClipIds.push_back (clipId);
            ++out.patterns;
        }

        out.selectedClipId = out.createdClipIds.empty() ? model::invalidId : out.createdClipIds.front();
        out.selectedPatternId = out.createdPatternIds.empty() ? model::invalidId : out.createdPatternIds.front();
        out.selectedInstrumentId = primaryInst;
        out.importedStartBeat = anchor;
        out.importedEndBeat = anchor + clipSpan;
        song.changed();
        out.summary = "Imported " + std::to_string (out.notes) + " notes into " + std::to_string (out.patterns) + " clip(s)";
        if (out.excludedDrumNotes > 0)
            out.summary += " (" + std::to_string (out.excludedDrumNotes) + " drum notes excluded)";
        return core::Result::success();
    }

    // Legacy overloads (100% preserved contract) -------------------------------------------------------
    core::Result importMidiFile (const juce::File& file, model::Project& song, double atBeat, MidiImportResult& out,
                                 const MidiImportOptions& options)
    {
        juce::MemoryBlock bytes;
        if (auto r = readFileBytes (file, bytes); r.failed())
            return r;
        return importMidiData (bytes.getData(), bytes.getSize(), file.getFileNameWithoutExtension().toStdString(),
                               song, atBeat, out, options);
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
        MidiScan scan;
        if (auto r = scanMidiData (data, size, fallbackName, scan); r.failed())
            return r;

        MidiImportPlanRequest req;
        req.entry = MidiImportEntry::arrangement;
        req.anchorBeat = std::max (0.0, atBeat);
        req.outputMode = model::MidiOutputMode::separateTracks;
        req.generalMidi = options.generalMidi;
        req.splitBars = options.splitBars;
        req.targetTrackId = options.targetTrack;
        req.tempo = options.tempo;
        req.overflowPolicy = model::OverflowPolicy::splitSequential;
        for (size_t i = 0; i < scan.parts.size() && i < options.sounds.size(); ++i)
            if (! options.sounds[i].empty())
                req.partSounds[scan.parts[i].key] = options.sounds[i];

        MidiImportPlan plan;
        if (auto r = planMidiImportData (data, size, fallbackName, song, req, plan); r.failed())
            return r;
        if (! plan.valid)
            return core::Result::failure (plan.blockers.empty() ? "The MIDI file has no notes this song can play." : plan.blockers.front());
        return applyMidiImportPlan (song, plan, req, out);
    }
}
