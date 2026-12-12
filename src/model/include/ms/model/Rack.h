#pragma once

#include "Project.h"

#include <vector>

/** Instrument rack edits that work like FL Studio's Channel rack (ADR-0065): clone, move,
    sort and colour channels, route several to free mixer channels, fill and rotate steps.
    Each edit changes the song in place and calls changed() once when anything changed; the
    caller owns the undo step. */
namespace ms::model::rack
{
    /** A copy of the instrument (sound, level, pan, channel, sampler settings) right after it,
        named "<name> #2" (the next free number), with no steps or notes. invalidId when missing. */
    Id clone (Project&, Id instrumentId);

    /** Moves each listed instrument one place up (-1) or down (+1) in the rack, keeping their
        order; a block at the edge stays. Returns false when nothing moved. */
    bool move (Project&, const std::vector<Id>& instruments, int direction);

    enum class SortBy { name, colour, type };
    /** Sorts the rack: by name (case-insensitive), by colour (hue, red to violet), or by type
        (samplers, built-in drums, synths, General MIDI sounds, plugins). Stable. */
    void sort (Project&, SortBy);

    /** Gives each listed instrument a mixer channel nothing else plays through, named after it
        (FL's Ctrl+L): an unused channel first, then a new one while there is room. Returns how
        many instruments moved; the rest keep their channel. */
    int routeToFreeChannels (Project&, const std::vector<Id>& instruments);

    /** Turns on every `every`-th step (from the first) of the instrument's lane in the pattern
        and turns the others off (FL's "Fill each 2, 4, 8 steps"). */
    void fillEach (Project&, Id patternId, Id instrumentId, int every);

    /** Rotates the instrument's steps in the pattern by one step left (-1) or right (+1), the
        last step wrapping to the first. Its notes move the same way, by one step, wrapping. */
    void rotate (Project&, Id patternId, Id instrumentId, int direction);

    /** Puts a sample (UTF-8 path) on a sampler instrument, keeping its other settings. The name
        follows the file ("Kick 01" for ".../Kick 01.wav") while the instrument has no sample yet
        or is still named after its old one; a name the user typed stays. Returns false (and
        changes nothing) when the instrument is missing, is not a sampler, or already plays it. */
    bool setSample (Project&, Id instrumentId, const std::string& utf8Path);

    /** The file name of a path without folders and extension ("Kick 01" for "/a/Kick 01.wav"). */
    [[nodiscard]] std::string fileStem (const std::string& utf8Path);
}
