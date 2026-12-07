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

    [[nodiscard]] juce::String projectToJson (const model::Project&);
    [[nodiscard]] core::Result projectFromJson (const juce::String& json, model::Project& out);

    [[nodiscard]] core::Result saveProject (const model::Project&, const juce::File&);
    [[nodiscard]] core::Result loadProject (const juce::File&, model::Project& out);
}
