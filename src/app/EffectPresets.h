#pragma once

#include <ms/dsp/Effects.h>

#include <juce_core/juce_core.h>

#include <map>
#include <optional>
#include <string>

/** User presets for built-in effects (ADR-0098): one .mseffect JSON file per preset in
    "<library>/Presets/<effect display name>/". Built-in presets live in code and are never files.

    { "format": "mseffect", "version": 1, "effect": "studioEq", "name": "My vocal",
      "description": "...", "params": { "lowCut": 90, "g7": 1.5, ... } }

    Only parameters the effect knows are kept, clamped to their range; missing ones take defaults. */
namespace ms::app::effectPresets
{
    inline constexpr const char* extension = ".mseffect";

    struct UserPreset
    {
        dsp::EffectType type = dsp::EffectType::studioEq;
        juce::String name, description;
        std::map<std::string, float> params;
        juce::File file;   ///< where it was read from (empty for one not saved yet)
    };

    [[nodiscard]] juce::File folderFor (const juce::File& libraryFolder, dsp::EffectType);
    /** Legacy pre-rename folder name (prior to Mr Music Studio rebrand), or empty when unchanged. */
    [[nodiscard]] juce::File legacyFolderFor (const juce::File& libraryFolder, dsp::EffectType);
    [[nodiscard]] juce::String toJson (const UserPreset&);
    /** Nothing when the text is not a preset for a known effect. */
    [[nodiscard]] std::optional<UserPreset> fromJson (const juce::String&);
    /** The readable presets in the folder, by name. */
    [[nodiscard]] std::vector<UserPreset> list (const juce::File& folder);
    /** Lists presets from the current folder plus any legacy pre-rename folder (current folder wins on name collision). */
    [[nodiscard]] std::vector<UserPreset> listFor (const juce::File& libraryFolder, dsp::EffectType);
    [[nodiscard]] juce::File fileFor (const juce::File& folder, const juce::String& name);
    /** Writes the preset, replacing one of the same name. The result says why it failed. */
    [[nodiscard]] juce::Result save (const juce::File& folder, const UserPreset&);
    /** Every parameter value in paramSpecs order: the preset's values over the defaults. */
    [[nodiscard]] std::vector<float> valuesFor (const UserPreset&);
}
