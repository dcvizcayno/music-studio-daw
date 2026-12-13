#pragma once

#include <ms/dsp/Effects.h>
#include <ms/model/Project.h>

#include <optional>

/** Ties the model's automation trim to the built-in effects' parameter lists (ADR-0099): the
    model knows lanes, the effects know ranges, and this header knows both. */
namespace ms::engine
{
    /** The range of the built-in effect parameter a lane automates, or nothing for any other lane. */
    [[nodiscard]] inline std::optional<model::ParamRange> builtInRange (const model::Project& p, const model::AutomationLane& l)
    {
        if (l.target != model::AutomationTarget::effectParam || l.param.empty() || l.param.rfind ("plugin:", 0) == 0)
            return std::nullopt;
        if (l.channel < 0 || l.channel >= static_cast<int> (p.mixer.size()))
            return std::nullopt;
        for (const auto& e : p.mixer[static_cast<size_t> (l.channel)].effects)
            if (e.id == l.effectId)
            {
                const auto type = dsp::effectTypeFromString (e.type);
                if (! type)
                    return std::nullopt;
                const auto index = dsp::paramIndex (*type, l.param);
                if (index < 0)
                    return std::nullopt;
                const auto& spec = dsp::paramSpecs (*type)[static_cast<size_t> (index)];
                if (spec.toggle)
                    return std::nullopt;   // a switch has nothing to move by
                return model::ParamRange { spec.min, spec.max, spec.logarithmic && spec.min > 0.0f };
            }
        return std::nullopt;
    }
}
