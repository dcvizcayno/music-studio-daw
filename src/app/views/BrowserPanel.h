#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** Left-hand library: built-in instruments, the song's patterns, plugin files found
        in the standard plugin folders, and audio files in the user's library folders.
        Items are dragged into the rack, the arrangement or a mixer insert slot, or
        double-clicked to use them right away.

        Plugin folders are only listed (file names), never loaded, so a broken plugin
        cannot crash the browser. */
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
        std::function<void (const juce::File&)> onAddAudio;
        std::function<void (const juce::File&)> onImportMidi;

    private:
        struct Item
        {
            enum class Type { header, builtin, pattern, plugin, audio, midi, folderAction };
            Type type = Type::header;
            juce::String label, detail, payload;
            juce::Path icon;
            juce::Colour colour;
            int section = 0;
        };

        class List;

        void projectChanged() override;
        void rebuildItems();

        Studio& studio;
        juce::TextEditor search;
        std::unique_ptr<List> list;
        juce::Viewport viewport;
        std::vector<Item> allItems;
        std::vector<juce::File> pluginFiles, audioFiles;
        std::array<bool, 4> collapsed { false, false, false, false };
        juce::StringArray extraFolders;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BrowserPanel)
    };
}
