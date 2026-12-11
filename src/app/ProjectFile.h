#pragma once

#include <ms/core/Result.h>
#include <ms/model/Project.h>

#include <juce_core/juce_core.h>

namespace ms::app
{
    /** Song files (.mssong): human-readable JSON with a format version, so later
        versions can migrate old files. Audio stays in separate WAV files referenced
        by absolute path (relative paths and project bundles come later, ADR-0007). */
    inline constexpr int songFormatVersion = 3;  // 2: built-in effects, sends, channel outputs. 3: automation
    inline constexpr const char* songFileExtension = ".mssong";

    /** Song-level data that lives in the file but outside the model and its undo history,
        such as the co-producer's chats (ADR-0046). Each key is written at the root of the
        file; keys the model already uses are ignored. */
    inline constexpr const char* extraKeys[] = { "assistantChats" };

    [[nodiscard]] juce::String projectToJson (const model::Project&, const juce::var& extras = {});
    /** extras, when given, receives an object holding the extraKeys found in the file. */
    [[nodiscard]] core::Result projectFromJson (const juce::String& json, model::Project& out, juce::var* extras = nullptr);

    [[nodiscard]] core::Result saveProject (const model::Project&, const juce::File&, const juce::var& extras = {});
    [[nodiscard]] core::Result loadProject (const juce::File&, model::Project& out, juce::var* extras = nullptr);

    /** "Save new version" (FL's Ctrl+N, ADR-0064): the song's next numbered file in the same
        folder that does not exist yet. "Song.mssong" gives "Song_2.mssong", "Song_2" gives
        "Song_3", skipping numbers already taken. */
    [[nodiscard]] juce::File nextVersionFile (const juce::File& song);
}
