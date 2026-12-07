#pragma once

#include "Project.h"

#include <vector>

/** Arrangement editing on time ranges and clip sets (ADR-0030). Pure model code: the
    caller takes the undo checkpoint. Comp pieces (clips rebuilt from takes) are left alone:
    edit their takes instead. */
namespace ms::model::editing
{
    /** A time selection over some tracks: [fromBeat, toBeat). */
    struct Range
    {
        double fromBeat = 0.0, toBeat = 0.0;
        std::vector<Id> tracks;   ///< top to bottom

        [[nodiscard]] double length() const noexcept { return toBeat - fromBeat; }
        [[nodiscard]] bool valid() const noexcept { return toBeat - fromBeat > 1.0e-9 && ! tracks.empty(); }
    };

    /** What Copy took from a range: per track row (0 = the range's first track), clips
        trimmed to the range with start beats relative to the range start. */
    struct Clipboard
    {
        double lengthBeats = 0.0;
        std::vector<std::vector<Clip>> rows;

        [[nodiscard]] bool empty() const noexcept { return rows.empty() || lengthBeats <= 0.0; }
    };

    /** Trims a copy of `clip` to [from, to) (song beats), moving the audio or pattern offset
        and dropping fades that fall outside. False when nothing is left. */
    [[nodiscard]] bool trimTo (const Project&, Clip& clip, double fromBeat, double toBeat);

    /** Splits every clip on the range's tracks at both edges. Returns how many cuts were made. */
    int splitAtEdges (Project&, const Range&);
    [[nodiscard]] Clipboard copy (const Project&, const Range&);
    /** Removes everything inside the range on its tracks. With ripple, later clips on those
        tracks move earlier by the range length. Returns the number of clips removed or cut. */
    int erase (Project&, const Range&, bool ripple);
    /** Pastes rows onto `tracks` from `atBeat`, replacing what is there for the clipboard's
        length (rows beyond the track list are dropped). Returns the new clip ids. */
    std::vector<Id> paste (Project&, const Clipboard&, const std::vector<Id>& tracks, double atBeat, bool replace = true);
    /** Copies whole clips, keeping their spacing: rows start at the topmost track that holds
        one of them, times start at the earliest clip. */
    [[nodiscard]] Clipboard copyClips (const Project&, const std::vector<Id>& clips);

    /** Deletes clips. With ripple, each later clip on the same track moves earlier by the
        deleted clip's length (gaps from several deletions add up). */
    void removeClips (Project&, const std::vector<Id>& clips, bool ripple);
    /** Moves clips by `deltaBeats`; the whole set stops at beat 0. Returns the applied delta. */
    double nudge (Project&, const std::vector<Id>& clips, double deltaBeats);
    /** Copies the clips to just after the set's end (same tracks, same spacing). */
    std::vector<Id> duplicate (Project&, const std::vector<Id>& clips);
    /** Every clip (not comp pieces) starting at or after `beat`. */
    [[nodiscard]] std::vector<Id> clipsFrom (const Project&, double beat);
    [[nodiscard]] std::vector<Id> allClips (const Project&);
    /** The track ids in song order between two rows (inclusive, either order). */
    [[nodiscard]] std::vector<Id> tracksBetween (const Project&, int rowA, int rowB);
}
