#pragma once

#include "ViewUtils.h"

#include <ms/dsp/Effects.h>

namespace ms::app
{
    /** Editor for one built-in effect: a knob per parameter, on/off, sidechain key and a
        gain-reduction meter for dynamics. Edits go through Studio, so they undo.
        Shown in a call-out next to the mixer slot that opened it. */
    class EffectEditor final : public juce::Component,
                               private Studio::Listener,
                               private juce::Timer
    {
    public:
        EffectEditor (Studio&, model::Id effectId);
        ~EffectEditor() override;

        /** Opens the editor for a built-in effect, or the plugin window for a plugin effect. */
        static void open (Studio&, model::Id effectId, juce::Component& anchor);

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        struct Cell;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        model::Effect* effect();
        int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        static juce::String formatValue (const dsp::ParamSpec&, double);

        Studio& studio;
        model::Id effectId;
        dsp::EffectType fxType;
        juce::OwnedArray<Cell> cells;
        ui::PillToggle onButton { "On", ui::colour::success };
        juce::ComboBox keyBox;
        float reductionDb = 0.0f;
        bool hasReduction = false;

        static constexpr int cellWidth = 76, cellHeight = 100, columns = 4, pad = 16, headerHeight = 58;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EffectEditor)
    };
}
