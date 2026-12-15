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

    // ---- Clip edges and contents (ADR-0031) ---------------------------------------------

    /** Automatic crossfade lengths, in beats, for one track's clips (same order as `clips`).
        Where an audio clip starts inside another and runs past its end, the earlier one fades
        out and the later one fades in over the overlap. Only clips with `crossfade` set take
        part; pattern clips and clips that sit wholly inside another are left alone. */
    struct Crossfade
    {
        double inBeats = 0.0, outBeats = 0.0;
    };
    [[nodiscard]] std::vector<Crossfade> autoCrossfades (const std::vector<Clip>& clips);

    /** The longest an audio clip can be: up to the end of its file, unless it loops (then no
        limit). `sourceSeconds` <= 0 means the file length is unknown (no limit). */
    [[nodiscard]] double maxLengthBeats (const Project&, const Clip&, double sourceSeconds);

    /** Moves a clip's left edge to `newStart`, keeping its right edge and what plays under it:
        the audio or pattern offset follows. A non-looping audio clip cannot start before its
        file does. Returns the start actually used. */
    double trimStart (const Project&, Clip&, double newStart);

    /** Slip edit: slides the contents by `deltaBeats` (positive = later) while the clip's edges
        stay put. A non-looping audio clip stays within its file (`sourceSeconds`, if known);
        looping audio and pattern clips wrap. Returns the delta actually applied. */
    double slip (const Project&, Clip&, double deltaBeats, double sourceSeconds);

    // ---- Two-microphone Phase Align (P3-E03, ADR-0173) -----------------------------------

    /** Shifts every audio clip on `targetTrackId` by a fixed offset in seconds.
        Sign convention matches `dsp::analyzePhaseAlign`:
        - `advanceSeconds > 0` advances Target B earlier (clamping startBeat at 0 and advancing
          `audioOffsetSeconds` by any amount that would cross song start).
        - `advanceSeconds < 0` delays Target B later.
        Never mutates source files or other tracks. Returns how many audio clips were adjusted. */
    int shiftTrackAudioSeconds (Project&, Id targetTrackId, double advanceSeconds);

    /** Applies a fixed Phase Align correction to Target mic track `targetTrackId` while keeping
        Reference mic track `referenceTrackId` strictly fixed and preserving linked channels.
        Uses existing reversible clip-offset + `MixerChannel::invertPolarity` (leaves `delayMs`
        untouched to avoid duplicate compensation). Returns false if tracks are invalid or equal. */
    [[nodiscard]] bool applyPhaseAlignCorrection (Project&, Id referenceTrackId, Id targetTrackId,
                                                  double advanceSeconds, bool invertPolarity);
}
