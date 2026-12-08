#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** Left-hand library: built-in instruments, the song's patterns, plugin files found
        in the standard plugin folders, and audio files in the user's library folders.
        Items are dragged into the rack, the arrangement or a mixer insert slot, or
        double-clicked to use them right away.

        Plugins come from the scanned catalog (ADR-0050): each is loaded once in a separate
        process, so a broken plugin cannot crash the app. */
    class BrowserPanel final : public juce::Component,
                               private Studio::Listener
    {
    public:
        explicit BrowserPanel (Studio&);
        ~BrowserPanel() override;

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void rescan();

        /** Double-click actions, wired by the main window. */
        std::function<void (const juce::String& spec)> onAddInstrument;
        /** A plugin effect, added to the selected instrument's channel. */
        std::function<void (const juce::String& path)> onAddEffect;
        std::function<void (const juce::File&)> onAddAudio;
        std::function<void (const juce::File&)> onImportMidi;

    private:
        struct Item
        {
            enum class Type { header, builtin, pattern, plugin, audio, midi, folderAction };
            Type type = Type::header;
            juce::String label, detail, payload, problem;
            bool instrument = false, failed = false;   // plugins
            juce::Path icon;
            juce::Colour colour;
            int section = 0;
        };

        class List;

        void projectChanged() override;
        void pluginsChanged() override;
        void rebuildItems();

        Studio& studio;
        juce::TextEditor search;
        std::unique_ptr<List> list;
        juce::Viewport viewport;
        std::vector<Item> allItems;
        std::vector<juce::File> audioFiles;
        std::array<bool, 4> collapsed { false, false, false, false };
        juce::StringArray extraFolders;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BrowserPanel)
    };
}
