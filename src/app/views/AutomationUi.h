#pragma once

#include <ms/model/Project.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace ms::app
{
    /** How an automation lane is drawn and read: its value range on screen (0 = bottom of
        the lane, 1 = top), its name and its value text. Volume is drawn on a dB scale,
        frequencies and times on a log scale, like their knobs. */
    namespace automation
    {
        [[nodiscard]] float toNorm (const model::Project&, const model::AutomationLane&, float value);
        [[nodiscard]] float fromNorm (const model::Project&, const model::AutomationLane&, float norm);
        /** The control's own value now (fader, pan or knob): where a new lane starts. */
        [[nodiscard]] float currentControlValue (const model::Project&, const model::AutomationLane&);
        [[nodiscard]] juce::String valueText (const model::Project&, const model::AutomationLane&, float value);
        /** "Bass  Volume", "Keys  EQ high gain". */
        [[nodiscard]] juce::String name (const model::Project&, const model::AutomationLane&);
        /** False when the lane's effect or parameter is gone. */
        [[nodiscard]] bool isPlayable (const model::Project&, const model::AutomationLane&);

        /** True for a lane on a hosted plugin's parameter (values normalized 0..1). */
        [[nodiscard]] bool isPluginLane (const model::AutomationLane&);

        using AddLane = std::function<void (model::AutomationTarget, int channel, model::Id effectId, std::string param, std::string label, int sendTarget)>;
        /** A loaded plugin effect's automatable parameters: (id, name) in order. Empty when not loaded. */
        using PluginParams = std::function<std::vector<std::pair<std::string, std::string>> (model::Id effectId)>;
        /** Every control that can be automated, grouped by mixer channel. Controls that
            already have a lane are ticked and still selectable (they reveal that lane). */
        [[nodiscard]] juce::PopupMenu targetsMenu (const model::Project&, AddLane, PluginParams = {});
    }
}
