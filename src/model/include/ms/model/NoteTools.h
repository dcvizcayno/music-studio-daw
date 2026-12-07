#pragma once

#include <ms/model/Project.h>

#include <cstdint>
#include <set>
#include <vector>

namespace ms::model
{
    /** Piano roll transforms (ADR-0035). Each works on the notes of `list` whose id is in
        `ids` (all notes when `ids` is empty), leaves the others alone and returns how many
        notes it changed. They do not call changed(): the caller takes the undo step. */
    namespace notes
    {
        /** Moves notes by semitones. Refuses (returns -1, nothing moved) when any would
            leave 0..127, so a chord keeps its shape. */
        int transpose (std::vector<Note>& list, const std::set<Id>& ids, int semitones);

        /** Mirrors the notes in time inside the span they cover: the last note comes first.
            Lengths are kept. */
        int reverse (std::vector<Note>& list, const std::set<Id>& ids);

        /** Each note lasts until the next later start among the chosen notes; notes of a
            chord end together. The last notes keep their length. */
        int legato (std::vector<Note>& list, const std::set<Id>& ids);

        /** Swing on a grid (0.5 = eighths): notes starting on an offbeat of the grid move to
            `amount` of the way through their pair (0.5 straight, 0.6667 triplet feel,
            0.75 hard). Downbeats and the order of notes stay. amount is clamped to 0.5..0.75. */
        int swing (std::vector<Note>& list, const std::set<Id>& ids, double gridBeats, double amount);

        /** Random nudges within the bounds: start by up to +-timingBeats (never before 0),
            velocity by up to +-velocityAmount (kept in 0.01..1). Same seed, same result. */
        int humanize (std::vector<Note>& list, const std::set<Id>& ids, double timingBeats, float velocityAmount, std::uint32_t seed);
    }
}
