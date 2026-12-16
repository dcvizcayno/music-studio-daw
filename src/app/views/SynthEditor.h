#pragma once

#include "ViewUtils.h"

#include <ms/model/Synth.h>

namespace ms::app
{
    /** Studio Synth editor (ADR-0081): every setting of a built-in synth instrument, grouped in
        signal order (oscillators, mix, unison, filter and its envelope, volume envelope, LFO,
        output), with a preset menu. The first edit copies the preset into the instrument, so the
        song keeps the sound even if presets change; Reset goes back to the preset as it ships.
        Every knob drag is one undo step. */
    class SynthEditor final : public juce::Component,
                              private Studio::Listener
    {
    public:
        SynthEditor (Studio&, model::Id instrument);
        ~SynthEditor() override;

        /** Opens the editor in a call-out next to `anchor`. */
        static void open (Studio&, model::Id instrument, juce::Component& anchor);

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }

    private:
        struct Cell;
        struct Section
        {
            juce::String name;
            std::vector<const model::synth::Param*> knobs, choices;
            juce::Rectangle<int> bounds;
        };

        void projectChanged() override { refresh(); }
        void refresh();
        [[nodiscard]] const model::Instrument* instrument() const;
        [[nodiscard]] model::synth::Patch patch() const;
        void edit (const model::synth::Param&, float value, bool checkpoint);
        void choosePreset (int index);
        void layoutSections();
        void paintEnvelope (juce::Graphics&, juce::Rectangle<float>, float a, float d, float s, float r, bool exponential) const;

        Studio& studio;
        model::Id instrumentId;
        std::vector<Section> sections;
        juce::OwnedArray<Cell> cells;
        juce::OwnedArray<ui::Segmented> choiceControls;
        std::vector<const model::synth::Param*> choiceParams;
        juce::ComboBox presetBox;
        juce::TextButton resetButton { "Reset" };

        static constexpr int cellWidth = 60, cellHeight = 74, pad = 16, headerHeight = 50, gap = 8;
        static constexpr int sectionTitle = 20, choiceRow = 30;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SynthEditor)
    };
}
