#pragma once

#include <ms/assistant/SongTools.h>

#include <optional>
#include <vector>

/** Mix goals, role buses and mix stages (ADR-0049). Internal to ms_assistant: SongTools lists
    these specs and forwards calls here. */
namespace ms::assistant::mixtools
{
    [[nodiscard]] const std::vector<ToolSpec>& specs();
    /** Runs `name` if it is one of these tools; std::nullopt otherwise. */
    [[nodiscard]] std::optional<ToolResult> run (model::Project&, const juce::String& name, const juce::var& input, StudioHost*);

    /** The role a track plays, from its name and what it plays: "Drums", "Bass", "Vocals",
        "Guitars", "Keys", "FX", or empty when unsure. */
    [[nodiscard]] juce::String roleOf (const model::Project&, const model::Track&);

    /** Puts the mix (channels, their effects, sends and routing; which channel each track,
        instrument and pad plays through; instrument levels) back to how it was in `before`.
        The notes, clips and everything else stay as they are now. */
    void restoreMix (model::Project&, const model::Project& before);
}
