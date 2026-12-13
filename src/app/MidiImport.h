#pragma once

#include <ms/core/Result.h>
#include <ms/model/Project.h>

#include <juce_core/juce_core.h>

#include <string>
#include <vector>

namespace ms::app
{
    struct MidiImportResult
    {
        int tracks = 0, notes = 0, skippedDrumNotes = 0;
        int controlPoints = 0;     ///< mod wheel, pedal, pitch bend ... values kept
        int patterns = 0;          ///< patterns made (one per part unless splitBars is set)
        double fileBpm = 0.0;      ///< first tempo in the file, 0 if none
        bool tempoAdopted = false;
    };

    /** One part of a MIDI file as the import will make it: a MIDI track and channel with notes. */
    struct MidiPart
    {
        std::string name;          ///< the track's name in the file (may be empty)
        std::string trackName;     ///< the name the new track gets
        int channel = 0;           ///< 0..15; 9 is General MIDI percussion
        int notes = 0;
        int program = -1;          ///< the program in force at the first note (-1: none given)
        double firstBeat = 0.0, lastBeat = 0.0;   ///< from the file start, in beats
        [[nodiscard]] bool drums() const noexcept { return channel == 9; }
    };

    /** The parts of a MIDI file, in the order the import makes them, and its first tempo. */
    struct MidiScan
    {
        std::vector<MidiPart> parts;
        double fileBpm = 0.0;
    };

    /** How a MIDI file is imported (ADR-0061). */
    struct MidiImportOptions
    {
        bool generalMidi = false;  ///< the General MIDI sounds are installed (see importMidiFile)
        /** 0: one pattern per part, as long as the part (up to model::maxPatternSteps, then
            more). Above 0: patterns of at most this many bars, silent stretches left out. */
        int splitBars = 0;
        /** The sound each part plays, by part index; a missing or empty entry is automatic.
            "synth:keys" (bass, lead, pad): a new built-in synth. "gm:<bank>:<program>": a new
            General MIDI sound or kit. "plugin:<path>": a new plugin instrument. "rack:<id>": an
            instrument already in the song (not a single drum voice). */
        std::vector<std::string> sounds;
        /** With exactly one part, its clips go on this track (one that holds clips and no
            audio clips) instead of a new one. A track with a default name takes the part's. */
        model::Id targetTrack = model::invalidId;
        /** The song tempo (ADR-0089). automatic: the file's tempo (and tempo changes) is taken only
            when the arrangement is empty. useFile: always taken. keepSong: never; the notes keep
            their beats and play at the song's tempo. */
        enum class Tempo { automatic, useFile, keepSong };
        Tempo tempo = Tempo::automatic;
    };

    /** Imports a Standard MIDI File (type 0 or 1) at `atBeat`. Each MIDI track and channel
        with notes becomes a new arrangement track playing a new built-in synth (bass sound
        for low parts, keys otherwise), with its controllers (CC and pitch bend). Channel 10 becomes a drum track: General MIDI kick,
        snare, clap, hats and toms map to the built-in drum voices (reusing the song's own
        when it has them); other percussion is skipped and counted. Positions are in beats,
        so the song's tempo is kept, unless the arrangement is empty: then the file's tempo
        is adopted (its first tempo as the song's bpm, later changes as tempo points). Calls changed().

        With `generalMidi` (the General MIDI sounds are installed), every part plays the
        General MIDI sound its program change asks for instead, and channel 10 plays a drum
        kit with every percussion note kept. `options.sounds` overrides the sound per part. */
    [[nodiscard]] core::Result importMidiFile (const juce::File&, model::Project&, double atBeat, MidiImportResult&,
                                               const MidiImportOptions&);
    [[nodiscard]] core::Result importMidiFile (const juce::File&, model::Project&, double atBeat, MidiImportResult&,
                                               bool generalMidi = false);

    /** The same, from bytes already in memory (tests, drag and drop). */
    [[nodiscard]] core::Result importMidiData (const void* data, size_t size, const std::string& fallbackName,
                                               model::Project&, double atBeat, MidiImportResult&, const MidiImportOptions&);
    [[nodiscard]] core::Result importMidiData (const void* data, size_t size, const std::string& fallbackName,
                                               model::Project&, double atBeat, MidiImportResult&, bool generalMidi = false);

    /** Reads a MIDI file's parts without importing it (for choosing their sounds first). */
    [[nodiscard]] core::Result scanMidiFile (const juce::File&, MidiScan&);
    [[nodiscard]] core::Result scanMidiData (const void* data, size_t size, const std::string& fallbackName, MidiScan&);
}
