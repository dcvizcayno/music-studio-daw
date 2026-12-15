#pragma once

#include "ViewUtils.h"

#include <set>

namespace ms::app
{
    /** A built-in sound the browser and the plugin picker offer (drum voices, synth presets and a
        few General MIDI favourites). `spec` is an instrumentpicker spec. */
    struct BuiltinSound
    {
        juce::String label, spec, detail;
        bool drum = false;
    };
    /** The sounds shown without a search: built-in drums and synths, nine General MIDI
        favourites and the standard drum kit. */
    [[nodiscard]] const std::vector<BuiltinSound>& builtinSounds();
    /** The built-in kick and snare styles other than standard ("kick:808" ...), ADR-0095. */
    [[nodiscard]] const std::vector<BuiltinSound>& builtinDrumStyles();
    /** The label of a built-in or General MIDI spec ("kick", "gm:0:4"), or empty. */
    [[nodiscard]] juce::String builtinLabel (const juce::String& spec);

    /** Loads a preset file (ADR-0066): an instrument preset into the selected instrument when it
        is the same plugin, otherwise into a new rack instrument; an effect preset into that
        plugin on the selected instrument's mixer channel, added when it is not there yet.
        Returns a line for the status bar. */
    juce::String loadPresetIntoSong (Studio&, const juce::File& presetFile);

    /** Left-hand library (ADR-0066), FL-style: tabs for everything, the current song, plugins and
        starred items; a search with wildcards and AND, OR, NOT (Ctrl+F); click an audio file to
        hear it (Alt-click for all of it); star and tag anything; Shift+Up/Down sends the next or
        previous sample to the selected instrument; plugin presets.

        Items are dragged into the rack, the arrangement or a mixer effect slot, or
        double-clicked (or Enter) to use them right away.

        Plugins come from the scanned catalog (ADR-0050): each is loaded once in a separate
        process, so a broken plugin cannot crash the app. */
    class BrowserPanel final : public juce::Component,
                               private Studio::Listener,
                               private juce::Timer
    {
    public:
        enum class Tab { all, song, samples, plugins, starred };

        explicit BrowserPanel (Studio&);
        ~BrowserPanel() override;

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void rescan();

        void setTab (Tab);
        [[nodiscard]] Tab tab() const noexcept { return currentTab; }
        /** Ctrl+F: puts the keyboard in the search box with its text selected. */
        void focusSearch();
        /** Types a search (screenshots and tests). */
        void setSearchText (const juce::String&);
        /** Triggers Find Similar Sounds for a local audio file (ADR-0158). */
        void findSimilarFor (const juce::File&);
        /** Selects a category filter in similar-sounds mode (std::nullopt = All categories). */
        void setSimilarCategoryFilter (std::optional<model::samples::Category>);

        /** Double-click actions, wired by the main window. */
        std::function<void (const juce::String& spec)> onAddInstrument;
        /** A plugin effect, added to the selected instrument's channel. */
        std::function<void (const juce::String& path)> onAddEffect;
        std::function<void (const juce::File&)> onAddAudio;
        std::function<void (const juce::File&)> onImportMidi;
        /** A rack instrument picked in the Song tab. */
        std::function<void (model::Id)> onShowInstrument;
        /** Opens Setup > Third-party plugins (Manage... shortcut in Plugins tab). */
        std::function<void()> onOpenPluginManager;
        /** Opens Setup > Third-party plugins directly on the Quarantine sub-tab. */
        std::function<void()> onOpenQuarantine;

    private:
        struct Item
        {
            enum class Type { header, builtin, pattern, plugin, preset, audio, midi, rackInstrument, folderAction, hint };
            Type type = Type::header;
            juce::String label, detail, payload, problem;
            juce::String key;                          // starred / tags key; empty = cannot be starred
            bool instrument = false, failed = false;   // plugins and presets
            juce::Path icon;
            juce::Colour colour;
            juce::String instrumentIcon;               // one of the owner's 48 icons (ADR-0097), drawn instead of `icon`
        };

        class List;

        void projectChanged() override;
        void pluginsChanged() override;
        void libraryChanged() override;
        void timerCallback() override;
        void rebuildItems();
        void syncCollectionBox();
        void syncSimilarBar();
        void scanPresets();
        [[nodiscard]] juce::StringArray fieldsOf (const Item&) const;
        void toggleStar (const Item&);
        void editTags (const Item&);
        void activate (const Item&);
        void showItemMenu (const Item&);

        Studio& studio;
        ui::Segmented tabs;
        juce::TextEditor search;
        juce::ComboBox collectionBox;
        juce::TextButton managePluginsBtn { "Manage..." };
        juce::Label similarTitle;
        juce::TextButton similarActionBtn { "Close" };
        juce::ComboBox similarCategoryBox;
        juce::Rectangle<int> similarBarBounds;
        std::unique_ptr<List> list;
        juce::Viewport viewport;
        Tab currentTab = Tab::all;
        std::vector<juce::File> audioFiles;
        std::vector<browser::Preset> presets;
        std::set<juce::String> collapsed;   // section names
        juce::String previewingPath;        // the audio file the last preview started
        bool wasPreviewing = false;
        int scanTicks = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BrowserPanel)
    };
}
