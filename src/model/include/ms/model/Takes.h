#pragma once

#include <ms/model/Project.h>

#include <optional>
#include <utility>
#include <vector>

namespace ms::model
{
    /** Takes and comping.

        A take group holds the passes recorded over one range of a track. The comp says
        which take plays where; the track's clips with `takeGroup` set are built from it
        (rebuildComp) and replaced whenever the comp changes, so edit the comp, not those
        clips. Audio pieces get short fades where takes meet, so swaps never click. */

    /** The part of a clip inside [from, to), with offsets moved so it sounds the same, or
        nothing when they do not overlap. Fades on cut edges are dropped. */
    [[nodiscard]] std::optional<Clip> clipPart (const Project&, const Clip&, double from, double to);

    [[nodiscard]] TakeGroup* findTakeGroup (Project&, Id trackId, Id groupId);
    /** The group on a track whose range matches [from, to), or nullptr. */
    [[nodiscard]] TakeGroup* takeGroupAt (Project&, Id trackId, double from, double to);

    /** Adds takes over [from, to). A group with the same range on the track gets them
        appended; otherwise a new group is made. The comp becomes the newest take over the
        whole range, unless `lastIsPartial` (recording stopped part way through the last
        pass) and another take exists: then the take before it plays, so a short pass never
        replaces a full one (ADR-0034). Takes without clips are skipped. Returns the group id
        (invalidId if nothing was added). Calls changed(). */
    Id addTakes (Project&, Id trackId, double from, double to, std::vector<Take> takes, bool lastIsPartial = false);

    /** Appends `take` over [from, to) to an overlapping TakeGroup on `trackId` WITHOUT replacing
        its existing `comp` (preserving manual comp choices and locks), or creates a new TakeGroup
        with `take` active when no group overlaps [from, to). Used by Retrospective Record (P3-F01)
        and Punch Assistant (P3-F02). Returns { groupId, takeId } ({ invalidId, invalidId } on failure). */
    struct AddedTakeResult
    {
        Id groupId = invalidId;
        Id takeId = invalidId;
    };
    AddedTakeResult addTakePreservingComp (Project&, Id trackId, double from, double to, Take take);

    /** Swipe comping: [from, to) (clamped to the group) plays `takeId`. Neighbouring
        segments of the same take merge. Calls changed(). */
    bool setComp (Project&, Id trackId, Id groupId, double from, double to, Id takeId);

    /** Where a take has something to play in [from, to): the stretches its audio clips cover,
        in order. A take without audio covers everything, since silence between notes is part
        of the performance (ADR-0218). */
    [[nodiscard]] std::vector<std::pair<double, double>> recordedSpans (const Take&, double from, double to);
    /** setComp over the stretches of [from, to) the take covers, so picking a lane that is
        shorter than the group leaves the rest of the comp playing. False when it covers none. */
    bool setCompWhereRecorded (Project&, Id trackId, Id groupId, double from, double to, Id takeId);

    /** Removes a take. Its comp segments go to the newest remaining take that covers them (the
        newest take when none does); removing the last take removes the group and its clips.
        Calls changed(). */
    bool deleteTake (Project&, Id trackId, Id groupId, Id takeId);

    /** Takes of the group that the comp never plays. */
    [[nodiscard]] std::vector<Id> unusedTakes (const TakeGroup&);
    /** Deletes every take the comp does not play; returns how many went. Calls changed() if any. */
    int deleteUnusedTakes (Project&, Id trackId, Id groupId);

    /** Keeps the comp as ordinary clips and forgets the takes. Calls changed(). */
    bool flattenTakes (Project&, Id trackId, Id groupId);

    /** Replaces the group's comp clips on the track with fresh pieces of the takes. */
    void rebuildComp (Project&, Id trackId, Id groupId);

    // ---- Shared Comp Assistant (P3-D02) & Punch Assistant (P3-F02) model helpers ----

    /** True when [from, to) overlaps any locked range on `group`. */
    [[nodiscard]] bool isRangeLocked (const TakeGroup& group, double from, double to) noexcept;
    /** Toggles a lock over [from, to) (if already locked across that span, unlocks overlapping locks;
        otherwise adds and merges a lock). Preserves active comp and source takes. Calls changed(). */
    bool toggleCompLock (Project&, Id trackId, Id groupId, double from, double to);

    /** True when `takeId` is excluded from Comp Assistant recommendations. */
    [[nodiscard]] bool isTakeExcluded (const TakeGroup& group, Id takeId) noexcept;
    /** Marks or clears exclusion for `takeId`. Calls changed(). */
    bool setTakeExcluded (Project&, Id trackId, Id groupId, Id takeId, bool excluded);

    /** Returns the take currently playing at the midpoint of [from, to) in `group.comp`, or invalidId. */
    [[nodiscard]] Id activeCompTakeAt (const TakeGroup& group, double from, double to) noexcept;

    /** Saves a named snapshot of the current active comp into `group.alternateComps` (updates an
        existing version with the same name so repeated runs stay tidy). Returns the version id. */
    Id saveAlternateComp (Project&, Id trackId, Id groupId, std::string name);
    /** Swaps `versionId` into `group.comp`, saving the previous active comp as an alternate if not
        already stored, and rebuilds click-free comp clips. Calls changed(). */
    bool activateAlternateComp (Project&, Id trackId, Id groupId, Id versionId);

    /** Applies a Comp Assistant or Punch Assistant choice over [from, to): refuses to alter locked
        ranges, optionally saves the prior comp into `alternateComps` ("Before assistant" / "Before punch"),
        and updates `comp` with click-free crossfades via `setComp`. */
    bool applyCompChoice (Project&, Id trackId, Id groupId, double from, double to, Id takeId,
                          bool saveAlternate = true, std::string alternateName = "Previous comp");

    /** Validation result for a Punch Assistant range (P3-F02). */
    struct PunchRangeCheck
    {
        bool valid = false;
        bool overlapsLocked = false;
        double clampedFromBeat = 0.0;
        double clampedToBeat = 0.0;
        double preRollStartBeat = 0.0;
        std::string reason;
    };
    /** Validates [from, to) against the project start (clamping pre-roll at 0.0), empty/invalid
        spans, and `group.lockedRanges`. Never starts recording. */
    [[nodiscard]] PunchRangeCheck validatePunchRange (const Project&, const TakeGroup&,
                                                      double from, double to, int preRollBars) noexcept;
}
