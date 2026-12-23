#pragma once

#include <ms/model/Project.h>
#include <ms/model/Roles.h>

#include <functional>
#include <map>
#include <optional>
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
        /** A role id whose channel should key this effect ("kick" for a duck). The user picks the
            channel, so the effect loads switched off until then (ADR-0215). */
        std::string keyRole;

        [[nodiscard]] bool isRetiredNative() const noexcept { return isRetiredNativeEffectType (effect); }
    };

    struct ChainSend
    {
        std::string bus;                       ///< an existing channel's name ("Reverb bus")
        float levelDb = -18.0f;
        bool preFader = false;
        std::string returnId;                  ///< or a ReturnSpec id: that return is made when first needed (ADR-0103)
        bool isThrow = false;                  ///< made at zero level, for automating on chosen words or hits
        std::map<std::string, std::string> unknownFieldsJson;
    };

    /** One change a variant makes. Changes run in order, and slots (from 1) mean the chain as the
        changes before it left it. */
    struct VariantChange
    {
        enum class Kind { editSlot, replaceSlot, insertSlot, moveSlot, replaceChain, setSend, silenceSends, setPan, setMono };
        Kind kind = Kind::editSlot;
        int slot = 0;
        int to = 0;                            ///< moveSlot
        std::optional<bool> on;                ///< editSlot: switch it on or off
        std::map<std::string, float> params;   ///< editSlot
        std::vector<Step> steps;               ///< one for replaceSlot and insertSlot, all of them for replaceChain
        std::string returnId;                  ///< setSend
        float levelDb = -18.0f;
        bool silent = false;                   ///< setSend: keep the send at zero level
        float pan = 0.0f;
        bool mono = false;
    };

    /** Another version of a chain (ADR-0215), as a list of changes to it. `choices` are for a
        variant the user has to narrow down (baritone, tenor or alto); one is applied after `changes`. */
    struct Variant
    {
        std::string id, name;
        std::string notes;                     ///< shown to the user, never applied
        std::vector<VariantChange> changes;
        std::vector<Variant> choices;          ///< one level only
        std::map<std::string, std::string> unknownFieldsJson;
    };

    /** A return bus: a bus channel named `name` holding `inserts` in order, at 100% wet. Every
        built-in Space and Echo preset is one (ADR-0103); a chain file can define more (ADR-0215).
        A delay return may send on into a reverb return. */
    struct ReturnSpec
    {
        std::string id;                        ///< the preset id ("vocalLeadPlate")
        std::string name;                      ///< channel name ("Lead vocal plate")
        std::vector<Step> inserts;
        std::string feedsInto;                 ///< another ReturnSpec id, or empty
        float feedsIntoDb = -18.0f;
        std::string parent;                    ///< the BusSpec id it feeds; empty = the master
        bool fromFile = false;                 ///< defined in the chain file, not by a built-in preset
        std::vector<Variant> variants;         ///< these may only change the inserts
        std::map<std::string, std::string> unknownFieldsJson;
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
        std::string id;                        ///< stable id saved in songs; empty in a version 1 file
        std::string name;                      ///< "Kick punch"
        std::vector<Variant> variants;
        std::map<std::string, std::string> unknownFieldsJson;
    };

    /** Makes one change. False, with the reason in `why` and the chain as it was, when it cannot. */
    [[nodiscard]] bool applyChange (Chain&, const VariantChange&, std::string& why);
    /** The chain with a variant, and one of its choices when `choiceId` is given; none when either
        does not exist or a change does not fit. */
    [[nodiscard]] std::optional<Chain> withVariant (const Chain&, const std::string& variantId, const std::string& choiceId = {});
    /** The same for a return. A return is shared, so this changes every channel that sends to it. */
    [[nodiscard]] std::optional<ReturnSpec> withVariant (const ReturnSpec&, const std::string& variantId, const std::string& choiceId = {});

    struct BusSpec
    {
        std::string id;                        ///< "vocals", "drums", "instrumentsAudio", "instrumentsMidi"
        std::string name;                      ///< channel name, e.g. "Drums bus"
        std::vector<Step> inserts;
        std::string parent;                    ///< the BusSpec id it feeds; empty = the master (ADR-0215)
        std::map<std::string, std::string> unknownFieldsJson;
    };

    struct ChainSet
    {
        std::vector<BusSpec> buses;
        std::vector<Chain> chains;
        std::vector<ReturnSpec> returns;
        int revision = 0;                      ///< which factory data this is; 0 = not said (ADR-0215)
        std::map<std::string, std::string> unknownFieldsJson;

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
        /** applyFactory() only: the channel the user picked for each role that keys an effect. */
        std::map<std::string, int> keys;
    };

    /** Channel numbers are the song's after the change: a switch can remove a return nothing uses
        any more, and the channels after it then move down. */
    struct Report
    {
        std::vector<int> chained;           ///< channels that got a chain
        std::vector<int> routed;            ///< channels now feeding a default bus
        std::vector<int> busesMade;         ///< new bus channels, return buses included
        std::vector<std::string> notices;   ///< plugin fallbacks, missing send targets, full mixer
        bool refused = false;               ///< applyFactory() changed nothing; the notice says why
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

    // Factory routing (ADR-0215) ---------------------------------------------------------

    /** The channel the app made for a factory group or return, or -1. Found by its stable id
        ("bus.drums", "return.snarePlate"), never by its name. */
    [[nodiscard]] int factoryChannel (const Project&, const std::string& factoryId);

    /** True when a factory chain may be loaded here: something plays through the channel, nothing
        feeds it, and it has no effects, no channel controls set and no factory chain yet. A pan, an
        output or sends the user set do not rule it out; applyFactory() leaves those alone. */
    [[nodiscard]] bool takesFactoryChain (const Project&, int channel);

    /** Loads the chain of each listed channel's role, with the groups it feeds on the way to the
        master and the returns it sends to, making only the ones that are missing. Everything is
        built on a copy first: when any part cannot be done (a full mixer, a loop), the song stays
        exactly as it was and the report says why. Does not call Project::changed(). */
    Report applyFactory (Project&, const ChainSet&, const std::vector<int>& channels, Options = {}, const PluginFinder& = {});

    /** Which chain, and which version of it. No variant = the chain itself. */
    struct ChainPick
    {
        std::string chainId, variantId;
        std::string choiceId;                  ///< for a variant that has choices
    };

    /** What the model cannot know about an effect by itself. Any of them may be empty. */
    struct EffectFacts
    {
        std::function<std::string (const std::string& effect)> name;
        std::function<std::optional<float> (const std::string& effect, const std::string& param)> defaultValue;
    };

    struct SwitchReport : Report
    {
        bool needsYes = false;                 ///< nothing changed yet: the user has to agree to the lists below
        std::vector<std::string> edits;        ///< the user's own changes that would be replaced
        std::vector<std::string> automation;   ///< automation that would be lost
        std::vector<std::string> alsoChanges;  ///< a shared return: the channels that send to it
        std::vector<std::string> keys;         ///< roles still to be chosen as a key
        std::string notes;                     ///< the variant's advice; never carried out
    };

    /** Puts another chain, or another version of the same one, on a channel that may have effects
        already. The new version is built from a fresh copy of the chain, so changes never pile up.
        Effects that are in both keep their id, and so their automation. Pan, mono and a send are
        touched only where the two versions differ. When something of the user's would go, nothing
        changes until this is called again with `yes`. All or nothing, like applyFactory().
        With `loadChains` off, only the group the channel feeds is set, and the channel's effects,
        pan and sends stay as they are. With `routeToBuses` off, its output stays. */
    SwitchReport switchChain (Project&, const ChainSet&, int channel, const ChainPick&, bool yes = false,
                              Options = {}, const PluginFinder& = {}, const EffectFacts& = {});
    /** The same for a return the app made. It is shared, so it always asks first and names the
        channels it changes. An empty variant goes back to the return itself. */
    SwitchReport switchReturn (Project&, const ChainSet&, const std::string& returnId, const std::string& variantId,
                               bool yes = false, const PluginFinder& = {}, const EffectFacts& = {});

    /** The roles that key an effect in these channels' chains, so the user can be asked first. */
    [[nodiscard]] std::vector<std::string> keysNeeded (const Project&, const ChainSet&, const std::vector<int>& channels);
    /** The channels with that role. The app never picks one by itself. */
    [[nodiscard]] std::vector<int> keyCandidates (const Project&, const std::string& roleId);

    /** An effect that is off because the channel that keyed it is gone or was never chosen. */
    struct MissingKey
    {
        int channel = 0;
        Id effect = invalidId;
        std::string role;
    };
    [[nodiscard]] std::vector<MissingKey> missingKeys (const Project&);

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
