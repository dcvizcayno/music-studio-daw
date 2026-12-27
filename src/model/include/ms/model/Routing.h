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

    /** A copy of effect `from` on `channel` (settings, plugin state, bypass), with a new id,
        inserted at slot `to` (0..size; the copy lands before what is there). ADR-0088: Alt-drag in
        the mixer. invalidId when the channel or slot is out of range or the channel is full. */
    Id copyEffect (Project&, int channel, int from, int to);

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

    /** Moves a channel strip to `newIndex` (1..last; FL's Alt+Left/Right and drag), shifting the
        channels between. Everything that names a channel follows: outputs, sends, sidechain
        keys, tracks, instruments, looper pads, frozen stems and automation lanes. The master
        never moves. False when nothing moves. */
    bool moveChannel (Project&, int channel, int newIndex);

    /** Moves several channels one place left (-1) or right (1) together, keeping their order and
        the gaps between them (ADR-0224). The master is skipped. When the outermost one is
        already at that end nothing moves, so the group never closes up. False when nothing moves. */
    [[nodiscard]] bool canMoveChannels (const Project&, const std::vector<int>& channels, int direction);
    bool moveChannels (Project&, std::vector<int> channels, int direction);

    /** Puts a saved channel state (ADR-0069) into `channel`: its name (when it has one), fader, pan,
        mono, effects (with fresh ids and no sidechain keys), EQ and the other channel controls.
        The channel keeps its routing, mute, solo and dock. Lanes that drove the old effects go. */
    bool applyChannelState (Project&, int channel, MixerChannel state);

    /** Plugin delay compensation (ADR-0069, ADR-0126). Given each channel's own latency in samples
        (its running effects and plugin instruments), every feed into a channel — outputs, sends,
        and sidechain keys — is delayed so all of them arrive sample-aligned: the feeds that went
        through less latency wait for the slowest. Device outputs and "nowhere" are not compensated. */
    struct DelayCompensation
    {
        std::vector<int> arrival;                      ///< per channel: latency already on its input
        std::vector<int> outputDelay;                  ///< per channel: samples added on the way to its output
        std::vector<std::vector<int>> sendDelay;       ///< per channel, per send (as in MixerChannel::sends)
        std::vector<std::vector<int>> sidechainDelay;  ///< per channel, per effect slot (as in MixerChannel::effects): samples added to its sidechain key
        int masterLatency = 0;                         ///< sources to the master's output, in samples

        [[nodiscard]] int totalDelay() const noexcept;   ///< sum of every delay line (0 = nothing to do)
    };

    /** `latency` is indexed by channel (missing entries count as 0). When `effectLatencies` is
        provided (indexed by channel, then effect slot as in MixerChannel::effects), sidechain keys
        are aligned to the exact cumulative latency at the insert slot they key. */
    [[nodiscard]] DelayCompensation delayCompensation (const Project&, const MixGraph&, const std::vector<int>& latency,
                                                       const std::vector<std::vector<int>>& effectLatencies = {});

    // Tracks and their channels (ADR-0056) ---------------------------------------------

    /** True when nothing plays through `channel` (tracks, instruments, looper pads) and no
        other channel outputs or sends into it. Never the master. */
    [[nodiscard]] bool isUnused (const Project&, int channel);

    /** Removes `channel` when isUnused(). Returns true when it went. */
    bool removeChannelIfUnused (Project&, int channel);

    /** Gives an audio track that plays to the master its own mixer channel, named after it, at
        unity so the track sounds the same. Returns the channel, or -1 when the track is not an
        audio track, already has a channel, or the mixer is full. */
    int giveTrackChannel (Project&, Id trackId);

    /** The first audio track still as the new-song template made it: named "Audio N", no clips
        or takes, and on a channel of its own that still carries its name. invalidId when none. */
    [[nodiscard]] Id emptyTemplateTrack (const Project&);

    /** Adds a record track (ADR-0089): an audio track named "Record N", armed, hearing its input
        while armed, on a mixer channel of its own when there is room. Returns its id. */
    Id addRecordTrack (Project&);

    /** The track a recording goes to (ADR-0089): the selected track when it is an armed record
        track, else the first armed record track, else the first record track, else the first
        armed track, else the selected track. invalidId when there is none. */
    [[nodiscard]] Id recordTarget (const Project&, Id selectedTrack);

    /** The track that notes played on `instrument` are recorded onto (ADR-0219): the selected MIDI
        track when it plays that instrument (or nothing yet), else the first MIDI track that plays
        it, else `audioTarget`, where the audio goes. */
    [[nodiscard]] Id noteTarget (const Project&, Id selectedTrack, Id instrument, Id audioTarget);

    /** giveTrackChannel() for every audio track that plays to the master. Returns how many got one. */
    int giveEveryTrackAChannel (Project&);

    /** Renames a track. Its channel takes the name too when the track is the only thing that
        plays through it (an instrument's or a shared channel keeps its own name). */
    bool renameTrack (Project&, Id trackId, const std::string& name);

    /** True when a track still has the name the app gave it: empty, "Track", or "Audio N",
        "MIDI N" or "Track N" (ADR-0061). */
    [[nodiscard]] bool hasDefaultName (const Track&);

    /** A track name from an audio file's name (without its extension): underscores become
        spaces, a leading track number of up to 3 digits ("07 ", "7 - ", "07_") and a trailing copy
        number ("(2)", " copy") go, and it is capped at 60 bytes without splitting a UTF-8
        character. The file's own name when nothing is left. */
    [[nodiscard]] std::string trackNameForFile (const std::string& fileStem);

    /** After an audio clip lands on a track: a track with a default name takes the file's
        name (trackNameForFile), and so does its channel when only it plays there. A name the
        user chose is kept. Returns true when the track was renamed. */
    bool nameTrackAfterFile (Project&, Id trackId, const std::string& fileStem);

    /** What removeTrack() took with the track. */
    struct TrackRemoval
    {
        bool removed = false;
        std::vector<std::string> instruments;   ///< rack instruments that only this track played
        int channels = 0;                      ///< mixer channels left with nothing to do
    };

    /** Removes a track and what only it used, so the rack, mixer and routing follow the
        arrangement: the instruments its pattern clips play when no other track's clips play
        them (with their notes in every pattern), then each of their channels and the track's own
        channel once isUnused(). A bus track's bus goes only when nothing routes into it. */
    TrackRemoval removeTrack (Project&, Id trackId);

    /** An instrument track (ADR-0062): a MIDI track named after a rack instrument, holding a
        one-bar pattern of its own (named after the instrument and bound to it) at `atBeat`.
        The track takes the instrument's colour. Deleting the track later takes the instrument
        and its channel with it when nothing else plays them. Returns the track, or invalidId
        when the instrument does not exist. */
    Id addInstrumentTrack (Project&, Id instrumentId, double atBeat = 0.0);

    /** The instrument an instrument track was made for: the only instrument bound to the
        patterns its clips place. invalidId when there is none or more than one. */
    [[nodiscard]] Id trackInstrument (const Project&, Id trackId);

    /** Removes a rack instrument and then its channel when isUnused(). Returns true when the
        channel went too. */
    bool removeInstrument (Project&, Id instrumentId);
}
