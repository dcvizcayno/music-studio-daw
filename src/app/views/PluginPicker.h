#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** FL's plugin picker (F8), ADR-0066: a grid of tiles over the window, starred first, then
        instruments (built-in sounds and plugin instruments) and plugin effects. Type to filter
        (the browser's search language), click or Enter to add, right-click to star, Escape or a
        click outside to close. */
    class PluginPicker final : public juce::Component,
                               private Studio::Listener
    {
    public:
        explicit PluginPicker (Studio&);
        ~PluginPicker() override;

        /** Shows the picker over its parent, with the keyboard in its search box. */
        void open();
        void close();

        /** An instrument spec ("kick", "gm:0:4", "plugin:<path>") to add to the rack. */
        std::function<void (const juce::String& spec)> onAddInstrument;
        /** A plugin effect, for the selected instrument's mixer channel. */
        std::function<void (const juce::String& path)> onAddEffect;

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct Tile
        {
            juce::String label, detail, spec, key;
            bool effect = false;
            juce::Path icon;
            juce::Colour colour;
        };
        struct Section
        {
            juce::String name;
            std::vector<Tile> tiles;
        };
        class Grid;
        struct Arrows final : juce::KeyListener
        {
            explicit Arrows (PluginPicker& o) : owner (o) {}
            bool keyPressed (const juce::KeyPress&, juce::Component*) override;
            PluginPicker& owner;
        };

        void libraryChanged() override { rebuild(); }
        void pluginsChanged() override { rebuild(); }
        void rebuild();
        void pick (const Tile&);
        [[nodiscard]] juce::Rectangle<int> cardBounds() const;

        Studio& studio;
        juce::TextEditor search;
        std::unique_ptr<Grid> grid;
        juce::Viewport viewport;
        std::vector<Section> sections;
        juce::String emptyHint;
        Arrows arrows { *this };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginPicker)
    };
}
