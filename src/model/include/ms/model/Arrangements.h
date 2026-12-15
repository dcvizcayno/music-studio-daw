#pragma once

#include "Project.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

/** FL Studio playlist workflows (ADR-0072): several arrangements per song, clip groups, a track
    locked to its content, splitting a pattern by channel and finding unused patterns. Pure model
    code: the caller takes the undo checkpoint. */
namespace ms::model::arrangements
{
    // ---- Several arrangements per song ---------------------------------------------------

    /** How many arrangements the song has (at least one). */
    [[nodiscard]] int count (const Project&) noexcept;

    /** Every arrangement's name in list order (the shown one at Project::arrangementIndex). */
    [[nodiscard]] std::vector<std::string> names (const Project&);

    /** `base`, or `base 2`, `base 3`... so no two arrangements share a name. */
    [[nodiscard]] std::string uniqueName (const Project&, const std::string& base);

    /** Shows another arrangement: the shown one is stored in the list and the other takes its
        place in tracks, markers and the loop range. False when `index` is out of range or
        already shown. Calls changed(). */
    bool switchTo (Project&, int index);

    /** Adds an arrangement at the end of the list and shows it. `clone` copies the shown one
        (tracks, clips, markers, loop; every clip, track and marker gets a fresh id). Otherwise the
        new one has the same tracks (names, colours, mixer channels, folders) with no clips,
        markers or takes, as FL's "Add one" gives an empty playlist. An empty name becomes
        "Arrangement N". Returns the new index, or -1 when the song has maxArrangements.
        Calls changed(). */
    int add (Project&, std::string name, bool clone);

    /** Renames an arrangement (an empty name is refused). Calls changed() when it renames. */
    bool rename (Project&, int index, std::string name);

    /** Removes an arrangement; the last one cannot go. Removing the shown one shows its
        neighbour (the next, or the previous at the end). Calls changed(). */
    bool remove (Project&, int index);

    // ---- Merging (ADR-0083) ------------------------------------------------------------------

    /** Where the other arrangement's clips land in the shown one. */
    enum class MergeAt { start, playhead, end };

    /** What happens to the shown arrangement's own clips. `insert` opens a gap the length of the
        merged material (later clips move right), `blend` lays the clips on top of what is there,
        `replace` clears that span first. */
    enum class MergeMode { insert, blend, replace };

    struct MergeOptions
    {
        int source = -1;               ///< index in names(); never the shown arrangement
        MergeAt at = MergeAt::end;
        MergeMode mode = MergeMode::blend;
        double playheadBeat = 0.0;     ///< used with MergeAt::playhead
    };

    /** What merge() did. */
    struct MergeResult
    {
        bool merged = false;
        double fromBeat = 0.0, toBeat = 0.0;   ///< the span the merged clips cover in the shown arrangement
        int clips = 0;                         ///< clips added
        int newTracks = 0;                     ///< tracks added because no track of the same name was free
        int markers = 0;                       ///< markers copied
    };

    /** The length a merge copies: the source's last clip end, rounded up to a whole bar (0 when
        it holds no clips). */
    [[nodiscard]] double mergeLength (const Project&, int source);

    /** Copies another arrangement's clips and markers into the shown one; the source stays as it
        was. Each source track lands on the first shown track with the same name and kind of
        content (audio or MIDI, folders and buses only on their own kind) that no other source
        track took; tracks with no match are added at the end with the source track's name,
        colour, mixer channel and folder. Comp pieces arrive as plain clips (the takes stay
        behind); clip groups stay together as new groups; markers keep their names. Merging at
        the end starts on the bar after the shown arrangement's last clip. Calls changed() when
        anything merged. */
    MergeResult merge (Project&, const MergeOptions&);

    /** Calls `fn` for every track of every arrangement, shown or not. Mixer edits that renumber
        channels use it so stored arrangements keep pointing at the right channel. */
    void forEachTrack (Project&, const std::function<void (Track&)>& fn);
    void forEachTrack (const Project&, const std::function<void (const Track&)>& fn);

    // ---- Clip groups (FL: Shift+G groups, Alt+G ungroups) -----------------------------------

    /** Puts the clips in one new group (at least two clips). Comp pieces are left out. Returns
        the group, or invalidId when fewer than two clips could join. */
    Id group (Project&, const std::vector<Id>& clips);

    /** Takes every clip that shares a group with any of `clips` out of it. Returns how many
        clips left a group. */
    int ungroup (Project&, const std::vector<Id>& clips);

    /** `clips` plus every clip in the same group as one of them, and the clips linked to them
        by a track group that links edits (ADR-0090), in song order. */
    [[nodiscard]] std::vector<Id> withGroups (const Project&, const std::vector<Id>& clips);

    /** After copies were made (duplicate, paste): clips in `copies` that came from one group
        get a new group of their own, so the copy does not join the original's group. */
    void regroupCopies (Project&, const std::vector<Id>& copies);

    // ---- Lock to content (FL track menu) -------------------------------------------------

    /** Locks a track to the clip it holds most (pattern or audio file; the first one on a
        tie), or turns the lock off. Locking an empty track waits: the first clip that lands
        there becomes the content (see lockedContent). False when the track holds no clips
        (bus or folder) or does not exist. */
    bool setContentLock (Project&, Id trackId, bool on);

    /** What a click on empty space of a locked track places: a clip with only kind,
        patternId or audioFile (and length) filled in. Nothing when the track is not locked, or
        is locked with nothing to lock to yet. Fills in the lock from the track's clips when it
        was waiting (non-const for that). */
    [[nodiscard]] std::optional<Clip> lockedContent (Project&, Id trackId);

    // ---- Split by channel (FL pattern menu) ----------------------------------------------

    /** What splitByChannel made. */
    struct Split
    {
        std::vector<Id> patterns;   ///< one per instrument, in rack order
        std::vector<Id> tracks;     ///< tracks added under the ones that placed the pattern
        int clips = 0;              ///< clips replaced
    };

    /** Splits a pattern that plays several instruments into one pattern per instrument
        (named "<pattern> - <instrument>", same length, the instrument's steps, notes and
        controllers). Every clip of the pattern in the shown arrangement is replaced: the first
        instrument's clip stays on the clip's track, the others go on new tracks right under it
        (one per instrument, shared by every clip on that track). The original pattern stays in
        the list. Does nothing (empty result) for a pattern with fewer than two instruments.
        Calls changed() when it splits. */
    Split splitByChannel (Project&, Id patternId);

    // ---- The picker panel ----------------------------------------------------------------

    /** How many clips place the pattern, in every arrangement and take. */
    [[nodiscard]] int patternUses (const Project&, Id patternId);

    /** Removes every pattern no arrangement or take places, keeping at least one pattern (the
        first) and `keep`. Returns the names of the removed patterns. Calls changed() if any. */
    std::vector<std::string> removeUnusedPatterns (Project&, Id keep = invalidId);

    /** The audio files the shown arrangement's clips play, each once, in the order first used. */
    [[nodiscard]] std::vector<std::string> audioFiles (const Project&);

    // ---- Consolidate (FL: Ctrl+Alt+C) ----------------------------------------------------

    /** The span a consolidated clip covers: from the earliest selected clip's start to the
        latest end. Empty (to <= from) without clips. */
    struct Span
    {
        double fromBeat = 0.0, toBeat = 0.0;
    };
    [[nodiscard]] Span span (const Project&, const std::vector<Id>& clips);

    /** A copy of the song that plays only `clips` (every other clip in the shown arrangement
        removed, the looper emptied), for rendering a consolidation offline. */
    [[nodiscard]] Project onlyClips (const Project&, const std::vector<Id>& clips);

    // ---- Interactive Song Map (BL-4, ADR-0184) -------------------------------------------

    /** One named section of the song, derived from sorted markers (each spanning to the next
        marker or the end of the song). */
    struct SongSection
    {
        int index = 0;
        std::string name;
        double startBeat = 0.0;
        double endBeat = 0.0;

        [[nodiscard]] double lengthBeats() const noexcept { return endBeat - startBeat; }
        [[nodiscard]] bool operator== (const SongSection&) const = default;
    };

    /** Returns the song's sections in timeline order from sorted markers (empty when the song
        has no markers). Each marker spans to the next strictly later marker, or to the song
        end (at least one bar past the last marker). */
    [[nodiscard]] std::vector<SongSection> songSections (const Project&);

    /** Atomically duplicates all musical content inside [fromBeat, toBeat) — every track's
        clips (trimmed cleanly at section edges with fresh unique ids), chords, lyrics, tempo
        points, key changes, markers and automation points — and inserts it at `insertAtBeat`,
        shifting downstream content right by (toBeat - fromBeat) so nothing collides.
        Calls changed() and returns true on success. */
    bool duplicateSection (Project&, double fromBeat, double toBeat, double insertAtBeat);

    /** Atomically relocates all musical content inside [fromBeat, toBeat) to `destBeat` (a
        boundary in the pre-move timeline), closing the source gap and shifting intervening
        content so sections never collide. Returns false if the range is invalid or `destBeat`
        lies within [fromBeat, toBeat]. Calls changed() on success. */
    bool moveSection (Project&, double fromBeat, double toBeat, double destBeat);
}
