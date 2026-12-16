#include "MvsProductInfo.h"

#include <ms/dsp/MrVocalStudioAnalysis.h>

#include <cstdio>

namespace ms::mvs
{
    namespace
    {
        std::array<PluginParamDescriptor, totalPluginParamCount> buildManifest()
        {
            std::array<PluginParamDescriptor, totalPluginParamCount> table {};

            // 0..29: Frozen outer parameters from ms_dsp
            const auto& dspSpecs = ms::dsp::mrVocalStudio::specs();
            for (int i = 0; i < outerParamCount && i < static_cast<int> (dspSpecs.size()); ++i)
            {
                const auto& s = dspSpecs[static_cast<size_t> (i)];
                auto& d = table[static_cast<size_t> (i)];
                d.index        = i;
                d.kind         = ParamKind::outer;
                d.id           = s.id ? s.id : "";
                d.name         = s.name ? s.name : "";
                d.unit         = s.unit ? s.unit : "";
                d.minValue     = s.min;
                d.maxValue     = s.max;
                d.defaultValue = s.defaultValue;
                d.logarithmic  = s.logarithmic;
                d.toggle       = s.toggle;
                d.choices      = s.choices ? s.choices : "";
            }

            // 30: Global Bypass
            {
                auto& d = table[globalBypassParamIndex];
                d.index        = globalBypassParamIndex;
                d.kind         = ParamKind::globalBypass;
                d.id           = "mvs_bypass";
                d.name         = "Bypass";
                d.unit         = "";
                d.minValue     = 0.0f;
                d.maxValue     = 1.0f;
                d.defaultValue = 0.0f;
                d.toggle       = true;
            }

            // 31: Moment Trigger (0 = Off, 1..12 = 12 Vocal Moments)
            {
                auto& d = table[momentTriggerParamIndex];
                d.index        = momentTriggerParamIndex;
                d.kind         = ParamKind::momentTrigger;
                d.id           = "mvs_moment_trigger";
                d.name         = "Moment Trigger";
                d.unit         = "";
                d.minValue     = 0.0f;
                d.maxValue     = static_cast<float> (ms::dsp::mrVocalStudio::momentCount);
                d.defaultValue = 0.0f;
                std::string choices = "Off";
                for (const auto& m : ms::dsp::mrVocalStudio::allMoments())
                {
                    choices.push_back ('|');
                    choices.append (m.name);
                }
                d.choices = std::move (choices);
            }

            // 32..47: 16 Assignable Automation Slots
            for (int slot = 0; slot < assignSlotCount; ++slot)
            {
                auto& d = table[static_cast<size_t> (assignSlotBaseIndex + slot)];
                char idBuf[24];
                char nameBuf[32];
                std::snprintf (idBuf, sizeof (idBuf), "mvs_assign_%02d", slot + 1);
                std::snprintf (nameBuf, sizeof (nameBuf), "Host Assign %02d", slot + 1);
                d.index        = assignSlotBaseIndex + slot;
                d.kind         = ParamKind::assignableSlot;
                d.id           = idBuf;
                d.name         = nameBuf;
                d.unit         = "";
                d.minValue     = 0.0f;
                d.maxValue     = 1.0f;
                d.defaultValue = 0.0f;
            }

            return table;
        }
    }

    const std::array<PluginParamDescriptor, totalPluginParamCount>& frozenParamManifest()
    {
        static const auto manifest = buildManifest();
        return manifest;
    }

    int findFrozenParamIndex (std::string_view id) noexcept
    {
        const auto& manifest = frozenParamManifest();
        for (const auto& d : manifest)
            if (d.id == id)
                return d.index;
        return -1;
    }
}
