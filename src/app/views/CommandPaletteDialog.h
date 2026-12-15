#pragma once

#include "ViewUtils.h"
#include "../KeyMap.h"

#include <functional>
#include <memory>
#include <vector>

namespace ms::app
{
    /** Searchable Command Palette (Ctrl+K / Cmd+K, ADR-0182).
        Overlay dialog over MainComponent providing instant fuzzy/substring search across
        all registered keys::Action commands and key studio actions, displaying each command's
        category, title, and live active shortcut badge. Up/Down selects, Enter runs and closes,
        Escape or an outside click cancels. */
    class CommandPaletteDialog final : public juce::Component
    {
    public:
        CommandPaletteDialog();
        ~CommandPaletteDialog() override;

        /** Opens the palette over its parent with the provided live command catalog. */
        void open (std::vector<keys::PaletteItem> items);
        void close();

        std::function<void (const keys::PaletteItem&)> onExecute;

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        class ResultList;

        struct SearchKeyHandler final : juce::KeyListener
        {
            explicit SearchKeyHandler (CommandPaletteDialog& o) : owner (o) {}
            bool keyPressed (const juce::KeyPress&, juce::Component*) override;
            CommandPaletteDialog& owner;
        };

        void updateFilter();
        void executeSelected();
        void executeIndex (int matchRow);
        [[nodiscard]] juce::Rectangle<int> cardBounds() const;

        std::vector<keys::PaletteItem> allItems;
        std::vector<keys::PaletteMatch> matches;

        juce::TextEditor search;
        std::unique_ptr<ResultList> list;
        juce::Viewport viewport;
        SearchKeyHandler keyHandler { *this };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CommandPaletteDialog)
    };
}
