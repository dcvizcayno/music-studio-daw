#pragma once

#include <ms/model/Project.h>

#include <optional>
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

    /** Swipe comping: [from, to) (clamped to the group) plays `takeId`. Neighbouring
        segments of the same take merge. Calls changed(). */
    bool setComp (Project&, Id trackId, Id groupId, double from, double to, Id takeId);

    /** Removes a take. Its comp segments go to the newest remaining take; removing the
        last take removes the group and its clips. Calls changed(). */
    bool deleteTake (Project&, Id trackId, Id groupId, Id takeId);

    /** Takes of the group that the comp never plays. */
    [[nodiscard]] std::vector<Id> unusedTakes (const TakeGroup&);
    /** Deletes every take the comp does not play; returns how many went. Calls changed() if any. */
    int deleteUnusedTakes (Project&, Id trackId, Id groupId);

    /** Keeps the comp as ordinary clips and forgets the takes. Calls changed(). */
    bool flattenTakes (Project&, Id trackId, Id groupId);

    /** Replaces the group's comp clips on the track with fresh pieces of the takes. */
    void rebuildComp (Project&, Id trackId, Id groupId);
}
