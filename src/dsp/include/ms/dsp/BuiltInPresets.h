#pragma once

#include <ms/dsp/Effects.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

/** Built-in starting points for the FET compressor and Opto leveler (ADR-0101). The Studio EQ keeps its
    own list in StudioEqPresets.h. A preset names only the parameters it changes; the rest keep defaults. */
namespace ms::dsp
{
    struct BuiltInPreset
    {
        std::string id, name, group, description;
        std::string pairWith;   ///< id of the preset that follows this one in a pair, or empty
        std::vector<std::pair<std::string, float>> params;
    };

    /** Empty for an effect with no built-in presets. */
    [[nodiscard]] const std::vector<BuiltInPreset>& builtInPresets (EffectType);

    /** Looks across every effect; nullptr if the id is unknown. */
    [[nodiscard]] const BuiltInPreset* findBuiltInPreset (std::string_view id, EffectType* typeOut = nullptr);

    /** Every parameter in paramSpecs order: defaults, then the preset's values clamped to range. */
    [[nodiscard]] std::vector<float> valuesFor (EffectType, const BuiltInPreset&);
}
