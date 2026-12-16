#pragma once

#include "ViewUtils.h"

#include <ms/dsp/PluckedString.h>

#include <array>
#include <functional>

namespace ms::app
{
    /** F14 · Modeled Plucked Strings editor (ADR-0165): interactive physical-model string editor
        with draggable Bridge-to-Neck excitation position display, 5 voice presets, Damping,
        Velocity Response, Tuning (cents), Note Release, Acoustic Body Resonance, audition strum,
        and one-click Guitar Fretboard integration. */
    class PluckedStringEditor final : public juce::Component,
                                      private Studio::Listener
    {
    public:
        PluckedStringEditor (Studio&, model::Id instrumentId);
        ~PluckedStringEditor() override;

        static constexpr int defaultWidth = 600;
        static constexpr int defaultHeight = 355;

        std::function<void()> onOpenFretboard;

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

    private:
        void projectChanged() override;
        void refresh();
        [[nodiscard]] model::Instrument* target();
        [[nodiscard]] const model::Instrument* target() const;
        void editSettings (const std::function<void (model::PluckedSettings&)>&, bool checkpoint);
        void applyPreset (const char* presetId);

        Studio& studio;
        model::Id instrumentId;

        std::array<juce::TextButton, 5> presetBtns;
        juce::TextButton strumBtn { "Audition Chord" };
        juce::TextButton fretboardBtn { "Open Fretboard" };

        juce::Slider posSlider, dampSlider, velSlider, tuneSlider, relSlider, bodySlider;
        juce::Rectangle<float> stringRect;
        bool draggingPluck = false;
        bool dragCheckpointed = false;
        bool refreshing = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluckedStringEditor)
    };
}
