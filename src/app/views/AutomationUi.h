#pragma once

#include <ms/model/Project.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <optional>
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

        /** The segment shapes (ADR-0222) as items firstId.. in AutomationShape's order; `current` is ticked. */
        void addShapeItems (juce::PopupMenu&, model::AutomationShape current, int firstId, bool enabled = true);
        /** Reads typed text in the control's own units ("-6", "-6 dB", "30 L", "1200 Hz", "50%"). */
        [[nodiscard]] std::optional<float> parseValue (const model::Project&, const model::AutomationLane&, const juce::String&);

        /** The handle in the middle of a segment that bends it, or sets how many steps, pulses or
            waves it has. Nothing for a held or flat segment, which has nothing to bend. */
        [[nodiscard]] std::optional<juce::Point<float>> tensionHandle (const model::Project&, const model::AutomationLane&, size_t segment,
                                                                       juce::Point<float> from, juce::Point<float> to, juce::Rectangle<float> area);
        /** A segment's new `curve` after its handle moved `up` (1 = the height of the area). */
        [[nodiscard]] float draggedTension (const model::AutomationPoint& a, const model::AutomationPoint& b, float startCurve, float up);

        using AddLane = std::function<void (model::AutomationTarget, int channel, model::Id effectId, std::string param, std::string label, int sendTarget)>;
        /** A loaded plugin effect's automatable parameters: (id, name) in order. Empty when not loaded. */
        using PluginParams = std::function<std::vector<std::pair<std::string, std::string>> (model::Id effectId)>;
        /** Every control that can be automated, grouped by mixer channel. Controls that
            already have a lane are ticked and still selectable (they reveal that lane). */
        [[nodiscard]] juce::PopupMenu targetsMenu (const model::Project&, AddLane, PluginParams = {});
    }
}
