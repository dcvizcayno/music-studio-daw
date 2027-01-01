#pragma once

#include <ms/model/Project.h>

#include <cstdint>
#include <optional>
#include <set>
#include <vector>

namespace ms::model::notes
{
    /** Everything the piano roll's Note controls can do to a set of notes, in one value (ADR-0230).
        The panel keeps the notes as they were and applies the whole shape to them again on every
        move of a slider, so a control can always go back, and the controls never pile up. The
        defaults change nothing. Order: velocity, then time, then length. */
    struct NoteShape
    {
        // Velocity
        std::optional<float> velocityAll;      ///< every note gets this velocity first
        float velocityOffset = 0.0f;           ///< then added to each note, so their differences stay (kept in 0.01..1)

        // Time
        double gridBeats = 0.25;
        double strength = 0.0;                 ///< 0..1 of the way to the nearest grid line
        double swing = 0.5;                    ///< 0.5 straight .. 0.75: moves the grid's offbeats later, at any strength

        // Length
        bool untilNext = false;                ///< measured up to the next note (legato); false: the note's own length
        double length = 1.0;                   ///< 0.1..2 of that length
        double gapBeats = 0.0;                 ///< over 0: each note ends at least this long before the next one starts
        bool stopAtNext = false;               ///< a note never sounds past the next one's start
        double variation = 0.0;                ///< 0..1: shortens each note by a random part of up to this much
        std::uint32_t seed = 1;                ///< of the variation: same seed, same lengths

        /** The pattern's end: notes do not move past it, nor grow past it. 0 = no limit. */
        double endBeat = 0.0;

        [[nodiscard]] bool operator== (const NoteShape&) const = default;
    };

    /** Applies a shape to the notes of `list` whose id is in `ids` (all of them when `ids` is empty)
        and returns how many changed. "The next note" is the next later start among the chosen
        notes; when they all start together, among all the notes. Notes of a chord keep together.
        The order of the list and the ids stay. */
    int shape (std::vector<Note>& list, const std::set<Id>& ids, const NoteShape&);

    /** Velocity of the chosen notes, 0..1. count is 0 when there are none. */
    struct VelocityRange
    {
        float lowest = 0.0f, average = 0.0f, highest = 0.0f;
        int count = 0;
    };
    [[nodiscard]] VelocityRange velocityRange (const std::vector<Note>& list, const std::set<Id>& ids) noexcept;
}
