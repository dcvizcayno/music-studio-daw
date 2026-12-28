#pragma once

#include <ms/core/Result.h>
#include <ms/model/PadDrummer.h>

#include <juce_core/juce_core.h>

#include <optional>

/** Mr Drummer kits as JSON (ADR-0226): inside a song, and as a kit file (.msdrumkit) of the user's
    own. A kit file next to its samples keeps working when the folder moves: sample paths in or
    under the kit's folder are stored relative to it. */
namespace ms::app::drummerFile
{
    inline constexpr const char* extension = ".msdrumkit";

    [[nodiscard]] juce::var toVar (const model::drummer::Kit&);
    /** Never fails: anything missing or out of range gets its default. */
    [[nodiscard]] model::drummer::Kit fromVar (const juce::var&);

    [[nodiscard]] core::Result save (const model::drummer::Kit&, const juce::File&);
    [[nodiscard]] std::optional<model::drummer::Kit> load (const juce::File&, juce::String& error);
}
