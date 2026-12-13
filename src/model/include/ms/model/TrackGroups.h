#pragma once

#include "Project.h"

#include <string>
#include <vector>

/** Track groups (ADR-0090, FL's and REAPER's grouping, our own design): Ctrl+G puts the selected
    tracks in one group that can do four things, each optional: sum them to a new group bus,
    link their controls (volume with offsets kept, mute, solo, arm), link their edits (clips that
    overlap in time are selected, moved, cut and deleted together), and fold them under a folder
    header. Ctrl+Shift+G takes a group apart. */
namespace ms::model::groups
{
    struct Options
    {
        bool sum = true, linkControls = true, linkEdits = true, fold = true;
        std::string name;   ///< empty: "Group N"
    };

    [[nodiscard]] TrackGroup* find (Project&, Id group) noexcept;
    [[nodiscard]] const TrackGroup* find (const Project&, Id group) noexcept;

    /** The group of a track, or invalidId. */
    [[nodiscard]] Id groupOf (const Project&, Id track) noexcept;

    /** The shown arrangement's tracks in the group, in song order. */
    [[nodiscard]] std::vector<Id> members (const Project&, Id group);

    /** The mixer channels a track plays through: its own, or for a MIDI track the channels of
        the instruments its patterns play (0 = master is left out). */
    [[nodiscard]] std::vector<int> channelsOf (const Project&, const Track&);

    /** Groups the listed audio and MIDI tracks (buses and folders are left out; a track leaves
        the group it was in). Needs two tracks or more. Returns the group, or invalidId. */
    Id create (Project&, const std::vector<Id>& tracks, const Options&);

    /** Takes a group apart: its tracks leave it and its folder goes (the tracks stay where they
        are, one level up). With `removeBus` the group bus is deleted too, its inputs returning
        to where the bus played; otherwise the bus stays as a plain bus. False when unknown. */
    bool ungroup (Project&, Id group, bool removeBus);

    /** Drops groups left with fewer than two tracks in any arrangement (after a track is
        removed). Returns how many went. Their buses and folders stay. */
    int tidy (Project&);

    /** Other tracks whose controls follow `track` (its group links controls), in song order. */
    [[nodiscard]] std::vector<Id> linkedTracks (const Project&, Id track);

    /** Copies mute, solo and arm from `track` to the tracks linked to it. */
    void copyFlags (Project&, Id track);

    /** After `channel`'s fader moved from `oldGain` to `newGain`: the fader of every other
        channel of a linked group that `channel` belongs to moves by the same amount in dB
        (offsets kept, 0..1.25). Returns how many channels moved. */
    int moveLinkedVolume (Project&, int channel, float oldGain, float newGain);

    /** `track` and, when its group links edits, the group's other tracks (song order). */
    [[nodiscard]] std::vector<Id> linkedEditTracks (const Project&, Id track);

    /** `clips` plus, for clips on tracks of groups that link edits, every clip on another
        track of the group that overlaps one of them in time. Song order. */
    [[nodiscard]] std::vector<Id> withLinkedEdits (const Project&, const std::vector<Id>& clips);
}
