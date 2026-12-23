#pragma once

#include <ms/model/Project.h>
#include <ms/model/Roles.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

/** Signal chains and default buses (ADR-0093). A chain set says, per track role, which effects a
    new channel gets in order, its pan and mono switch, the bus it feeds and its sends. The four
    default buses (Vocals, Drums, Instruments audio, Instruments MIDI) are made the first time a
    channel needs one. The set is plain data read from signal_chains.json (the app's built-in copy,
    or the user's own copy in Music Studio/Signal chains); this file only applies it.

    Never destructive: a channel that already has an effect, a send, a bus or a direct output is
    left as it is, and so is its pan. */
namespace ms::model::chains
{
    /** One insert. `effect` is a built-in effect id ("studioEq"); `plugin` optionally names a
        preferred plugin, used instead when one by that name is installed. */
    struct Step
    {
        std::string effect;
        std::string label;                     ///< what it does here ("Clean-up EQ")
        std::string plugin;                    ///< preferred plugin name, empty = built-in only
        std::map<std::string, float> params;   ///< built-in parameter ids, already validated (or preserved for retired steps)
        bool bypassed = false;                 ///< loaded switched off (an optional step)
        std::string preset;                    ///< raw preset id preserved for retired legacy steps
        std::string pluginState;               ///< opaque state preserved for retired legacy steps
        std::map<std::string, std::string> unknownFieldsJson; ///< extra JSON fields preserved for lossless round-trip

        [[nodiscard]] bool isRetiredNative() const noexcept { return isRetiredNativeEffectType (effect); }
    };

    struct ChainSend
    {
        std::string bus;                       ///< an existing channel's name ("Reverb bus")
        float levelDb = -18.0f;
        bool preFader = false;
        std::string returnId;                  ///< or a ReturnSpec id: that return is made when first needed (ADR-0103)
        bool isThrow = false;                  ///< made at zero level, for automating on chosen words or hits
    };

    /** A return bus made from a built-in Space or Echo preset (ADR-0103): a bus channel named
        `name` holding `insert` at 100% wet. A delay return may send on into a reverb return. */
    struct ReturnSpec
    {
        std::string id;                        ///< the preset id ("vocalLeadPlate")
        std::string name;                      ///< channel name ("Lead vocal plate")
        Step insert;
        std::string feedsInto;                 ///< another ReturnSpec id, or empty
        float feedsIntoDb = -18.0f;
    };

    struct Chain
    {
        std::string role;                      ///< a roles::RoleInfo id ("kick")
        std::string bus;                       ///< a BusSpec id; "instruments" picks audio or MIDI
        float pan = 0.0f;                      ///< -1 .. 1, set only on a centred channel
        bool mono = false;
        float trimTargetDb = -18.0f;           ///< average level imported audio clips are set to
        std::vector<Step> inserts;
        std::vector<ChainSend> sends;
    };

    struct BusSpec
    {
        std::string id;                        ///< "vocals", "drums", "instrumentsAudio", "instrumentsMidi"
        std::string name;                      ///< channel name, e.g. "Drums bus"
        std::vector<Step> inserts;
    };

    struct ChainSet
    {
        std::vector<BusSpec> buses;
        std::vector<Chain> chains;
        std::vector<ReturnSpec> returns;

        [[nodiscard]] const Chain* chainFor (const std::string& roleId) const;
        /** The chain a track with this role gets: its own, else its broader role's (ADR-0215). */
        [[nodiscard]] const Chain* chainForRole (roles::Role) const;
        [[nodiscard]] const BusSpec* bus (const std::string& id) const;
        [[nodiscard]] const ReturnSpec* returnSpec (const std::string& id) const;
    };

    inline constexpr const char* instrumentsBus = "instruments";

    enum class Source { none, audio, midi };
    /** What feeds a channel: audio tracks (or recordings), or MIDI tracks, patterns and instruments. */
    [[nodiscard]] Source sourceOf (const Project&, int channel);

    /** True when a chain may be loaded: a channel (not the master or a bus) that something plays
        through, with no effects, no sends, the master as its output, no direct output, and
        default channel controls (not mono, EQ/polarity/separation/swap/delay at rest). A pan set
        by hand is still allowed and preserved by apply(). */
    [[nodiscard]] bool untouched (const Project&, int channel);

    /** The BusSpec id a channel goes to under `chain` ("instruments" resolved by its source). */
    [[nodiscard]] std::string busIdFor (const Project&, int channel, const Chain&);

    struct Options
    {
        bool loadChains = true;     ///< effects, pan, mono and sends
        bool routeToBuses = true;   ///< the default buses
    };

    struct Report
    {
        std::vector<int> chained;           ///< channels that got a chain
        std::vector<int> routed;            ///< channels now feeding a default bus
        std::vector<int> busesMade;         ///< new bus channels, return buses included
        std::vector<std::string> notices;   ///< plugin fallbacks, missing send targets, full mixer
        [[nodiscard]] bool changedSomething() const noexcept { return ! chained.empty() || ! routed.empty() || ! busesMade.empty(); }
    };

    /** Returns the plugin file for a preferred plugin name, or empty when none is installed. */
    using PluginFinder = std::function<std::string (const std::string& pluginName)>;

    /** Loads chains and bus routing on each listed channel that is untouched() and has a role
        with a chain. Channels with no role, or a role the set has no chain for, are skipped
        quietly. Does not call Project::changed(). */
    Report apply (Project&, const ChainSet&, const std::vector<int>& channels, Options = {}, const PluginFinder& = {});

    /** apply() on every channel of the song. */
    Report applyAll (Project&, const ChainSet&, Options = {}, const PluginFinder& = {});

    /** A channel's built-in effects as chain steps, in order, with their settings and on/off
        state (ADR-0099), to keep a chain made by hand. Plugin effects cannot go in a chain file
        as settings, so they are left out and counted in `pluginsLeftOut`. */
    [[nodiscard]] std::vector<Step> stepsFrom (const Project&, int channel, int* pluginsLeftOut = nullptr);

    /** The clip gain (linear) that brings an audio clip whose average (RMS) level is `rmsDb`
        dBFS to `targetDb`, limited to plus or minus 24 dB. 1 for silence. */
    [[nodiscard]] float trimGain (float rmsDb, float targetDb) noexcept;

    /** Gated active-RMS clip gain across the whole audio buffer (audit C5): measures 100 ms
        blocks across the full file, ignores silent blocks below -50 dBFS so late-entering or
        sparse stems are not slammed, caps gain so peaks stay at or below `peakCeilingDb`
        (default -3 dBFS), and clamps the final clip gain to [0, 4] (+12 dB max). Returns 1 for
        silent audio. */
    [[nodiscard]] float activeTrimGain (const float* const* channels, int numChannels, int numFrames,
                                        double sampleRate, float targetDb,
                                        float peakCeilingDb = -3.0f) noexcept;
}
