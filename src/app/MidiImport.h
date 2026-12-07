#pragma once

#include <ms/core/Result.h>
#include <ms/model/Project.h>

#include <juce_core/juce_core.h>

namespace ms::app
{
    struct MidiImportResult
    {
        int tracks = 0, notes = 0, skippedDrumNotes = 0;
        int controlPoints = 0;     ///< mod wheel, pedal, pitch bend ... values kept
        double fileBpm = 0.0;      ///< first tempo in the file, 0 if none
        bool tempoAdopted = false;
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
        kit with every percussion note kept. */
    [[nodiscard]] core::Result importMidiFile (const juce::File&, model::Project&, double atBeat, MidiImportResult&,
                                               bool generalMidi = false);

    /** The same, from bytes already in memory (tests, drag and drop). */
    [[nodiscard]] core::Result importMidiData (const void* data, size_t size, const std::string& fallbackName,
                                               model::Project&, double atBeat, MidiImportResult&, bool generalMidi = false);
}
