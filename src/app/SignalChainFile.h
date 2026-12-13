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

    /** The built-in file's text and its parsed set (tests make sure it has no problems). */
    [[nodiscard]] juce::String builtInText();
    [[nodiscard]] const model::chains::ChainSet& builtIn();

    /** The user's copy in `folder` (Music Studio/Signal chains), when it exists. */
    [[nodiscard]] juce::File userFile (const juce::File& folder);
    /** Writes the built-in file to `folder` unless a copy is already there. Returns the file. */
    juce::File ensureUserFile (const juce::File& folder);

    /** The set as JSON in the file's own layout (ADR-0099), for saving edits made in the app.
        parse (toJson (set)) gives the same set back. */
    [[nodiscard]] juce::String toJson (const model::chains::ChainSet&);
    /** Writes the set as the user's copy in `folder`, replacing it. The result says why it failed. */
    [[nodiscard]] juce::Result saveUserFile (const juce::File& folder, const model::chains::ChainSet&);

    /** The set to use: the user's copy when it exists and parses, otherwise the built-in one.
        `problems` gets what was left out of the user's copy. */
    [[nodiscard]] model::chains::ChainSet load (const juce::File& folder, juce::StringArray& problems);
}
