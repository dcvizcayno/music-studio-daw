#pragma once

#include <ms/model/Project.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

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
        /** False when the lane's effect is gone or is a plugin. */
        [[nodiscard]] bool isPlayable (const model::Project&, const model::AutomationLane&);

        using AddLane = std::function<void (model::AutomationTarget, int channel, model::Id effectId, std::string param)>;
        /** Every control that can be automated, grouped by mixer channel. Controls that
            already have a lane are ticked and still selectable (they reveal that lane). */
        [[nodiscard]] juce::PopupMenu targetsMenu (const model::Project&, AddLane);
    }
}
