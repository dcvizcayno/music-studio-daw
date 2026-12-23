#pragma once

#include <ms/model/SignalChains.h>

#include <juce_core/juce_core.h>

/** Reads signal chains (ADR-0093) from JSON: the set built into the app
    (resources/chains/signal_chains.json) or the user's own copy. */
namespace ms::app::signalChains
{
    /** Reads a chain set. Entries with an unknown role, effect or parameter, or a value out of
        range, are left out and listed in the result, one line each, so a typo in a user's file
        never stops the rest from working. An unreadable file gives one line and an empty set. */
    [[nodiscard]] juce::StringArray parse (const juce::String& json, model::chains::ChainSet& out);

    /** The newest chain file version this build reads (ADR-0215). 2 adds stable ids, a parent per
        group, returns with several effects, variants and sidechain keys. A newer file is refused
        whole, and never written over. */
    inline constexpr int newestVersion = 2;

    /** The built-in file's text and its parsed set (tests make sure it has no problems). */
    [[nodiscard]] juce::String builtInText();
    [[nodiscard]] const model::chains::ChainSet& builtIn();

    /** The approved factory chains (resources/chains/factory_chains.json, ADR-0215). Nothing uses
        them until "New factory routing" is switched on. */
    [[nodiscard]] juce::String factoryText();
    [[nodiscard]] const model::chains::ChainSet& factory();
    /** Names and defaults of the built-in effects, for switchChain(). */
    [[nodiscard]] model::chains::EffectFacts effectFacts();

    /** The user's copy in `folder` (Music Studio/Signal chains), when it exists. */
    [[nodiscard]] juce::File userFile (const juce::File& folder);
    /** Writes the built-in file to `folder` unless a copy is already there. Returns the file. */
    juce::File ensureUserFile (const juce::File& folder);

    /** The set as JSON in the file's own layout (ADR-0099), for saving edits made in the app.
        parse (toJson (set)) gives the same set back. */
    [[nodiscard]] juce::String toJson (const model::chains::ChainSet&);
    /** Writes the set as the user's copy in `folder`, replacing it. The result says why it failed. */
    [[nodiscard]] juce::Result saveUserFile (const juce::File& folder, const model::chains::ChainSet&);

    /** Saves one edited chain in the user's copy in `folder` and leaves the rest of the file as it
        was. `from` is the set the chain was edited in: the groups and returns the chain needs, and
        the file does not have yet, come from there. With no copy yet, one is made from the built-in
        file first. The saved chain is the user's own, so it carries no factory id or variants. */
    [[nodiscard]] juce::Result saveUserChain (const juce::File& folder, const model::chains::Chain&, const model::chains::ChainSet& from);

    /** The set to use: the user's copy when it exists and parses, otherwise the built-in one.
        `problems` gets what was left out of the user's copy. */
    [[nodiscard]] model::chains::ChainSet load (const juce::File& folder, juce::StringArray& problems);

    /** True when the app once shipped exactly this chain or bus, so a copy of it in a personal file
        is not the user's work. Compares settings, not text. */
    [[nodiscard]] bool wasShipped (const model::chains::Chain&);
    [[nodiscard]] bool wasShipped (const model::chains::BusSpec&);

    /** The factory set with the user's own chains over it (ADR-0215). */
    struct Layered
    {
        model::chains::ChainSet set;
        std::vector<std::string> personalRoles;   ///< roles whose chain is the user's own
    };
    /** Puts every chain and bus of `personal` that the user really edited over `factory`. */
    [[nodiscard]] Layered layer (const model::chains::ChainSet& factory, const model::chains::ChainSet& personal);
    /** layer() with the factory set and the user's file, which is only read. load() stays in use
        until "New factory routing" is switched on. */
    [[nodiscard]] Layered loadLayered (const juce::File& folder, juce::StringArray& problems);
}
