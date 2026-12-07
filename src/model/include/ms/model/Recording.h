#pragma once

#include <ms/model/Project.h>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ms::model
{
    /** A raw MIDI channel message at a song position (from live recording or a file). */
    struct MidiEventAt
    {
        double beat = 0.0;
        std::uint8_t status = 0, data1 = 0, data2 = 0;
    };

    /** A note with absolute song beats. */
    struct RecordedNote
    {
        double startBeat = 0.0;
        double lengthBeats = 0.25;
        int key = 60;
        float velocity = 0.8f;
    };

    /** Pairs note-ons with their note-offs (a note-on with velocity 0 is a note-off), in
        arrival order. A note still held at `endBeat` ends there. When a loop wrapped
        during recording (its off comes before its on), the note ends at `loopEnd`.
        Notes shorter than a 64th are lengthened to one. */
    [[nodiscard]] std::vector<RecordedNote> pairNotes (const std::vector<MidiEventAt>& events, double endBeat,
                                                       double loopEnd = 0.0);

    struct TakeResult
    {
        std::vector<Id> patterns, clips;
        int notes = 0;
    };

    /** Puts recorded notes for one instrument onto a track: whole bars from the bar that
        holds `fromBeat` to the end of the last note (or `toBeat`), as patterns of at most
        16 bars each, named `name`, `name 2`, ... Does nothing without notes. Calls changed(). */
    TakeResult addRecordedTake (Project&, Id trackId, Id instrumentId, const std::vector<RecordedNote>&,
                                double fromBeat, double toBeat, const std::string& name);

    /** The same for several instruments sharing one set of patterns (a drum part). */
    TakeResult addRecordedTake (Project&, Id trackId, const std::map<Id, std::vector<RecordedNote>>& notesByInstrument,
                                double fromBeat, double toBeat, const std::string& name);

    /** Moves notes toward the nearest multiple of `gridBeats` by `strength` (0..1), keeping
        their length. With `lengths`, note ends snap too (never shorter than one grid step). Only the notes
        in `only` when it is not empty. Returns how many notes moved. Calls changed() if any. */
    int quantizeNotes (Project&, Id patternId, Id instrumentId, double gridBeats, float strength,
                       const std::vector<Id>& only = {}, bool lengths = false);

    /** Punch recording: keeps the notes that start inside [from, to) and cuts any that
        run past `to` there. */
    [[nodiscard]] std::vector<RecordedNote> notesInRange (const std::vector<RecordedNote>&, double from, double to);

    /** Punch recording over audio: on one track, cuts the audio clips that cross `from` or
        `to` there and removes the audio inside [from, to), so a new take replaces it.
        Pattern clips are left alone. Returns how many clips were removed or shortened.
        Calls changed() if anything changed. */
    int clearAudioRange (Project&, Id trackId, double from, double to);
}
