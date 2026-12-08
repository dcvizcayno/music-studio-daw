#pragma once

#include "ViewUtils.h"

#include <ms/dsp/Effects.h>

namespace ms::app
{
    /** "Add effect" with search (ADR-0042): type to filter the built-in effects by name or
        description, Up/Down and Enter to pick, or browse for a plugin file. Opens as a call-out. */
    class EffectPicker final : public juce::Component, private juce::KeyListener
    {
    public:
        struct Choice
        {
            std::optional<dsp::EffectType> builtIn;   ///< empty: browse for a plugin
        };

        explicit EffectPicker (std::function<void (Choice)> onPick);
        ~EffectPicker() override;

        static void open (juce::Component& anchor, juce::Rectangle<int> areaInAnchor, std::function<void (Choice)> onPick);

        /** Built-in effects whose name or description contains every word of `query`, in
            catalogue order (names that start with the query first). */
        [[nodiscard]] static std::vector<dsp::EffectType> matching (const juce::String& query);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

    private:
        bool keyPressed (const juce::KeyPress&, juce::Component*) override;
        void refilter();
        void pick (int row);
        [[nodiscard]] int rowAt (juce::Point<int>) const;
        [[nodiscard]] juce::Rectangle<int> rowBounds (int row) const;
        [[nodiscard]] int rowCount() const { return static_cast<int> (shown.size()) + 1; }   // + "Plugin..."

        std::function<void (Choice)> onPick;
        juce::TextEditor search;
        std::vector<dsp::EffectType> shown;
        int selected = 0, hover = -1;
        bool done = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EffectPicker)
    };
}
