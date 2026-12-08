#pragma once

#include <ms/model/Project.h>

#include <string>
#include <vector>

namespace ms::model::routing
{
    /** Mixer routing edits shared by the mixer, the routing view and the co-producer
        (ADR-0043). Each returns false or -1 and leaves the song unchanged when the edit would
        make a loop, address a missing channel or pass a limit. None calls Project::changed(). */

    /** A new empty bus ("Bus N" unless named) at unity. Returns its channel or -1 when full. */
    int addBus (Project&, std::string name = {});

    /** A bus that holds one built-in effect fully wet (its "mix" at 100%), named like
        "Reverb bus". Returns its channel or -1. */
    int addEffectsBus (Project&, const std::string& effectType, const std::string& displayName);

    /** Sends the channel to the master (0) or a bus, ending any direct or "nowhere" output. */
    bool setOutput (Project&, int channel, int target);

    /** -1 = nowhere, 0 = follow the output, 1.. = audio device output pair. */
    bool setDirectOut (Project&, int channel, int pair);

    /** A post-fader send (or pre-fader) at `level`. Refused for the master, a loop, a channel
        already sent to, or a full channel. */
    bool addSend (Project&, int channel, int target, float level, bool preFader = false);

    /** Moves every listed channel's output to one new bus ("Group N"). Returns the bus or -1. */
    int routeToNewGroup (Project&, const std::vector<int>& channels);

    /** Adds a send to `target` on every listed channel that can take one. Returns how many. */
    int sendAll (Project&, const std::vector<int>& channels, int target, float level);

    /** Channels that play through `channel`: tracks, instruments and looper pads. */
    [[nodiscard]] int usersOf (const Project&, int channel);

    /** True when `channel` may output to `target` (0 = master) without a loop. */
    [[nodiscard]] bool canOutputTo (const Project&, int channel, int target);

    /** True when `channel` may add a send to `target`: not the master, not itself, not a
        channel it already sends to, a free send slot and no loop. */
    [[nodiscard]] bool canSendTo (const Project&, int channel, int target);

    /** Moves an existing send to another target, keeping its level and switches (ADR-0044). */
    bool retargetSend (Project&, int channel, int sendIndex, int target);

    /** Keys an effect on `channel` from `key` (-1 = itself). Refused when it would make a loop. */
    bool setSidechain (Project&, int channel, Id effectId, int key);

    /** Column of each mixer channel in the routing graph, left to right (ADR-0044): channels
        nothing feeds start in column 0, every other one sits right of everything that feeds
        it, and the master is in the last column. Index = channel. */
    [[nodiscard]] std::vector<int> graphColumns (const Project&);

    /** Deletes a channel nobody plays through (a bus). Everything that pointed at it falls back
        to the master or is removed; higher channel numbers move down by one. */
    bool removeChannel (Project&, int channel);
}
