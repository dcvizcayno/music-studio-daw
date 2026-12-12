#pragma once

#include <ms/model/Guides.h>

#include <juce_core/juce_core.h>

#include <vector>

/** Reads guides (ADR-0077) from JSON: the ones built into the app (resources/guides). */
namespace ms::app::guides
{
    /** Reads one guide. Returns an empty string on success, otherwise what is wrong. */
    [[nodiscard]] juce::String parse (const juce::String& json, model::guides::Guide& out);
    /** Every built-in guide, in menu order. A guide that fails to parse is left out (tests
        make sure none does). */
    [[nodiscard]] const std::vector<model::guides::Guide>& builtIn();
    /** The built-in guide with that id, or nullptr. */
    [[nodiscard]] const model::guides::Guide* find (const std::string& id);
    /** Views a step's "Show me" can open, and actions its buttons can run. The window handles
        exactly these; tests check every built-in guide against them. */
    [[nodiscard]] bool isKnownView (const std::string& view);
    [[nodiscard]] bool isKnownAction (const std::string& action);
    /** For tests: every built-in guide file as (name, text). */
    [[nodiscard]] std::vector<std::pair<juce::String, juce::String>> builtInFiles();
}
