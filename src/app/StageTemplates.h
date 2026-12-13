#pragma once

#include <ms/model/Stage.h>

#include <juce_core/juce_core.h>

/** Stage templates on disk (ADR-0094): one .msstage JSON file per template in
    Music Studio/Stage templates. "Default" is built in and never a file. */
namespace ms::app::stageTemplates
{
    inline constexpr const char* extension = ".msstage";

    [[nodiscard]] juce::String toJson (const model::stage::Template&);
    /** Reads a template; places with an unknown role or out-of-range numbers are left out.
        False when the text is not a template at all. */
    [[nodiscard]] bool fromJson (const juce::String&, model::stage::Template& out);

    /** The template files in the folder, by name. */
    [[nodiscard]] juce::Array<juce::File> list (const juce::File& folder);
    [[nodiscard]] juce::File fileFor (const juce::File& folder, const juce::String& name);
    /** Writes the template (replacing one of the same name). The result says why it failed. */
    [[nodiscard]] juce::Result save (const juce::File& folder, const model::stage::Template&);
    [[nodiscard]] bool load (const juce::File& file, model::stage::Template& out);
    /** A copy under a free name ("Live 2"). Returns the new file or a missing one on failure. */
    juce::File duplicate (const juce::File& folder, const juce::File& file);
    /** "Name", or "Name 2", "Name 3"... when taken (Default is always taken). */
    [[nodiscard]] juce::String freeName (const juce::File& folder, const juce::String& wanted);
}
