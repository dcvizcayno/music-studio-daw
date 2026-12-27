#pragma once

#include <ms/model/Project.h>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ms::model
{
    /** Recording options (ADR-0034). */
    enum class CountIn { off, oneBeat, twoBeats, oneBar, twoBars, fourBars };
    /** Clicks before recording from a stop, in beats (bars follow the time signature). */
    [[nodiscard]] double countInBeats (CountIn, double beatsPerBar) noexcept;
    [[nodiscard]] const char* countInName (CountIn) noexcept;   ///< "off", "1 beat", "2 beats", "1 bar", "2 bars", "4 bars"
    [[nodiscard]] CountIn countInFromName (const std::string&) noexcept;   ///< unknown names: off

    /** Where recorded audio goes: the clip start and how far into the file it begins. A
        positive latency (driver round trip plus the user's recording offset) skips the start
        of the file; a negative one moves the clip later instead. */
    struct AudioPlacement
    {
        double startBeat = 0.0;
        double fileOffsetSeconds = 0.0;
    };
    [[nodiscard]] AudioPlacement placeRecordedAudio (const Project&, double startBeat, double latencySeconds);

    /** A raw MIDI channel message at a song position (from live recording or a file). */
    struct MidiEventAt
    {
        double beat = 0.0;
        std::uint8_t status = 0, data1 = 0, data2 = 0;
        std::uint32_t pass = 0;   ///< loop pass it was played in (0 = first)
    };

    /** A note with absolute song beats. */
    struct RecordedNote
    {
        double startBeat = 0.0;
        double lengthBeats = 0.25;
        int key = 60;
        float velocity = 0.8f;
        // Per-note detail from a MIDI 2.0 keyboard (ADR-0104); the defaults are "none", as on Note.
        float pan = 0.5f, finePitch = 0.5f, modX = 0.5f, modY = 0.5f;
    };

    /** What a MIDI 2.0 keyboard said about one finished note (ADR-0104), in the order its notes
        ended. Values use Note's scales; a field the keyboard never sent stays at its default. */
    struct NoteDetail
    {
        int key = 60;
        float velocity = -1.0f;   ///< 16-bit note-on velocity as 0..1; below 0 = not sent
        float pan = 0.5f, finePitch = 0.5f, modX = 0.5f, modY = 0.5f;
    };

    /** Gives recorded notes their MIDI 2.0 detail: the n-th note of a key (by start) takes the n-th
        detail of that key. Extra notes or details on either side are left as they are. */
    void applyNoteDetails (std::vector<RecordedNote>&, const std::vector<NoteDetail>&);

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
        `maxBars` bars each (16 when recording), named `name`, `name 2`, ... A stretch of
        `maxBars` with no note gets no pattern. `maxBars` 0 makes one pattern as long as the
        take, split only where it passes maxPatternSteps (ADR-0061). Does nothing without
        notes. Calls changed(). */
    TakeResult addRecordedTake (Project&, Id trackId, Id instrumentId, const std::vector<RecordedNote>&,
                                double fromBeat, double toBeat, const std::string& name, int maxBars = 16);

    /** The same for several instruments sharing one set of patterns (a drum part). */
    TakeResult addRecordedTake (Project&, Id trackId, const std::map<Id, std::vector<RecordedNote>>& notesByInstrument,
                                double fromBeat, double toBeat, const std::string& name, int maxBars = 16);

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

    /** One loop pass of a continuous audio recording, placed in the song. */
    struct PassSlice
    {
        int pass = 0;
        double fromBeat = 0.0, toBeat = 0.0;   ///< where it plays in the song
        double fileSeconds = 0.0;              ///< where it starts in the file (after the latency skip)
    };

    /** Cuts a recording that starts at song beat `fileStartBeat` and lasts `fileBeats`
        (beats of transport time) into the passes over [rangeFrom, rangeTo). Looping, every
        time the transport reached rangeTo it jumped back to rangeFrom; otherwise there is
        one pass. Passes shorter than `minBeats` (an early stop) are left out. */
    [[nodiscard]] std::vector<PassSlice> slicePasses (double fileStartBeat, double fileBeats, double rangeFrom, double rangeTo,
                                                      bool looping, double bpm, double minBeats = 1.0);

    /** Splits loop-recorded MIDI into one set of notes per pass, inside [rangeFrom, rangeTo).
        Events carry their pass; an event stamped past the range end belongs to the next
        pass, and one moved before the range start by latency to the previous. `lastPass`
        ends at `endBeat`, earlier passes at the range end. */
    [[nodiscard]] std::map<int, std::vector<RecordedNote>> notesByPass (std::vector<MidiEventAt> events, double rangeFrom,
                                                                        double rangeTo, double endBeat, int lastPass);

    /** A recorded controller value (CC or pitch bend) at a song position. */
    struct RecordedControl
    {
        double beat = 0.0;
        int lane = 0;        ///< CC number, pitchBendLane or programLane
        float value = 0.0f;
    };

    /** The CC and pitch bend messages among `events`, in order (mode messages such as
        all-notes-off are left out). */
    [[nodiscard]] std::vector<RecordedControl> controlsFrom (const std::vector<MidiEventAt>& events);

    /** Splits loop-recorded controller events into passes inside [rangeFrom, rangeTo), the
        same way notesByPass() does. */
    [[nodiscard]] std::map<int, std::vector<RecordedControl>> controlsByPass (std::vector<MidiEventAt> events, double rangeFrom,
                                                                              double rangeTo);

    /** Writes recorded controller values for one instrument into the patterns of a take made
        by addRecordedTake(), each into the clip whose span holds it. A pattern also gets the
        value in force at its start, so a lane never starts from a stale value. Values outside
        every clip are dropped, and repeats are thinned. Returns how many points were written.
        Calls changed() if any. */
    int addRecordedControls (Project&, const TakeResult&, Id instrumentId, const std::vector<RecordedControl>&);

    // ---- FL-style recording (ADR-0072) ----------------------------------------------------

    /** Input quantize: moves each note's start to the nearest multiple of `gridBeats` (song
        beats), keeping its length. 0 or less leaves the notes as played. */
    void quantizeRecorded (std::vector<RecordedNote>&, double gridBeats) noexcept;

    /** Recording in Pattern mode: notes played over the looping pattern go into it. Positions
        are pattern beats (a loop pass that ran past the end wraps back), each note is kept
        inside the pattern, and notes join what is already there (overdub). Returns how many
        notes were added. Calls changed() if any. */
    int recordIntoPattern (Project&, Id patternId, Id instrumentId, std::vector<RecordedNote> notes);

    /** Takes away the track's pattern clips that hold nothing at all and lie under a recording
        (from..to), such as the empty clip a new instrument track starts with, and their patterns
        when nothing else plays them (ADR-0219). Returns how many clips went. */
    int clearEmptyClips (Project&, Id trackId, double from, double to);

    /** One live MIDI message kept by the always-on score log, in seconds of app time. */
    struct ScoreEvent
    {
        double seconds = 0.0;
        Id instrument = invalidId;   ///< the instrument it played (the selected one at the time)
        std::uint8_t status = 0, data1 = 0, data2 = 0;
    };

    /** The score log keeps this much (FL keeps 30 minutes, and offers the last 2 to 30). */
    inline constexpr double scoreLogSeconds = 30.0 * 60.0;

    /** What the log played in [fromSeconds, toSeconds], per instrument, as notes in beats at
        `bpm` from the first note-on in that window (beat 0). Notes still held end at toSeconds.
        Empty when no note started in the window. */
    [[nodiscard]] std::map<Id, std::vector<RecordedNote>> scoreLogNotes (const std::vector<ScoreEvent>&, double fromSeconds,
                                                                         double toSeconds, double bpm);

    /** FL's "Dump score log to selected pattern": adds the notes to the pattern from its start,
        each instrument its own, and lengthens the pattern to the whole bars they need (up to
        maxPatternSteps; notes past that are dropped). Returns how many notes were added. Calls
        changed() if any. */
    int dumpScoreLog (Project&, Id patternId, const std::map<Id, std::vector<RecordedNote>>& notes);
}
