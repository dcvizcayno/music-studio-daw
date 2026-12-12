#pragma once

#include "Project.h"

#include <limits>
#include <vector>

/** Clip launcher (ADR-0086): each track keeps up to eight slots, each holding a pattern or audio
    clip. Launching a slot writes copies of its clip into the arrangement, pass after pass, a little
    ahead of the playhead, so the engine, export and undo need nothing new: what you hear is the
    arrangement. Whatever the track held where the copies land is set aside and put back when the
    slot stops early or the performance is discarded. Pure model code: Studio keeps the Session,
    takes the undo step and decides when to write. */
namespace ms::model::launch
{
    inline constexpr int slotCount = 8;

    /** Beats per bar for the song's meter. */
    [[nodiscard]] double beatsPerBar (const Project&) noexcept;

    /** The first beat at or after `beat + minAheadBeats` that `sync` allows: the next bar, the
        next beat, or right away (`off`). `loop` counts as a bar here. */
    [[nodiscard]] double nextPoint (const Project&, double beat, LaunchQuantize sync, double minAheadBeats) noexcept;

    /** True when the clip can sit in a slot: a pattern clip whose pattern exists, or an audio
        clip with a file. Automation clips and comp pieces cannot. */
    [[nodiscard]] bool canHold (const Project&, const Clip&) noexcept;

    /** Puts a copy of `clip` into a slot of a track that holds clips: start 0, a fresh id, no
        group or take. False when the slot, track or clip is not valid. */
    bool setSlot (Project&, Id trackId, int slot, const Clip&);
    bool clearSlot (Project&, Id trackId, int slot);
    /** Puts each track's distinct clips (same source, offset and length count once), in song
        order, into its empty slots. Returns how many slots were filled. */
    int fillSlots (Project&);

    /** A slot that is playing (or waiting for its start). */
    struct Playing
    {
        Id track = invalidId;
        int slot = 0;
        double start = 0.0;              ///< song beat of the first pass
        double written = 0.0;            ///< copies reach up to here
        Id group = invalidId;            ///< clip group the copies share
        std::vector<Id> copies;
        std::vector<Clip> covered;       ///< the track's own clips that the copies replaced
    };

    /** Everything playing in one performance. Not saved. */
    struct Session
    {
        std::vector<Playing> playing;
        std::vector<Playing> stopped;    ///< slots stopped in this performance (for a discard)

        [[nodiscard]] bool empty() const noexcept { return playing.empty() && stopped.empty(); }
        [[nodiscard]] const Playing* on (Id track) const noexcept;
    };

    /** Starts a slot at song beat `at` (stopping whatever plays on that track there) and writes
        its first pass. False when the slot is empty or the track is gone. */
    bool start (Project&, Session&, Id trackId, int slot, double at);
    /** Stops the track's slot at `at`: copies after it go, and the track's own clips after it
        come back. False when nothing plays there. */
    bool stop (Project&, Session&, Id trackId, double at);
    /** Writes more passes so every playing slot reaches at least `untilBeat`. Returns the
        number of copies written. */
    int extend (Project&, Session&, double untilBeat);
    /** Ends the performance and keeps what it wrote. */
    void finish (Session&) noexcept;
    /** Ends the performance and takes everything it wrote back out. */
    void discard (Project&, Session&);
}
