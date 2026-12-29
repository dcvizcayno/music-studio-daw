#pragma once

#include "Studio.h"
#include "ThemeManager.h"

#include <array>
#include <string>
#include <vector>

#include "views/ArrangementView.h"
#include "views/AssistantPanel.h"
#include "views/AudioEditorView.h"
#include "views/BrowserPanel.h"
#include "views/CommandPaletteDialog.h"
#include "views/DawProjectExportDialog.h"
#include "views/PluginPicker.h"
#include "views/MasterView.h"
#include "views/MixerView.h"
#include "views/PatternView.h"
#include "views/PianoRollView.h"
#include "views/FretboardView.h"
#include "views/RhythmStarterView.h"
#include "views/LooperView.h"
#include "views/ChordsView.h"
#include "views/GuidePanel.h"
#include "views/RoutingView.h"
#include "views/SetupWindow.h"
#include "views/ScoreView.h"
#include "views/TakesView.h"
#include "views/TransportBar.h"
#include "views/VideoViews.h"

namespace ms::app
{
    /** The studio window: transport on top, browser on the left, the arrangement above a
        dock that shows the instrument rack, piano roll or mixer, and a status bar. */
    class MainComponent final : public juce::Component,
                                public juce::DragAndDropContainer,
                                public juce::MenuBarModel,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        enum class Dock { rack = 0, pianoRoll = 1, fretboard = 2, chords = 3, starter = 4, mixer = 5, takes = 6, audio = 7, looper = 8, score = 9, routing = 10, master = 11 };
        static constexpr int dockCount = 12;

        MainComponent();
        ~MainComponent() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;

        void showDock (Dock);
        /** Single common entry point for Mr Translate (Master > Verify and Control Room shortcut). */
        void openMrTranslate();
        void toggleBrowser();
        void searchBrowser();   ///< Ctrl+F: shows the browser and puts the keyboard in its search
        void openCommandPalette(); ///< Ctrl+K / Cmd+K: searchable Command Palette (ADR-0182)
        void toggleAssistant();
        /** Shows or hides the guides panel (ADR-0077); it shares the right side with the co-producer. */
        void toggleGuides();
        /** Opens the guides panel on one guide (by id), or on the list. */
        void showGuide (const std::string& id);
        /** Opens the co-producer if needed and puts the cursor in its prompt box. */
        void quickPrompt();
        /** Switches the whole app to another look, live, and remembers it. */
        void setLook (const juce::String& id, bool remember = true);
        /** Single-source live theme refresh across MainComponent, SetupWindow, all detached
            built-in windows, and host frame ONLY on third-party plugin windows (UI-06). */
        void broadcastLookChange();
        void showLookMenu();
        /** Opens Setup -> Appearance -> Theme Manager (retires legacy standalone Looks popover). */
        void showLooksWindow (juce::Component& anchor);
        /** Works out the user's look from its name and codes; false when they do not parse or pass. */
        bool setCustomLookFrom (const juce::String& name, const juce::String& codes, bool remember);
        [[nodiscard]] ThemeManager& themes() noexcept { return *themeManager; }
        [[nodiscard]] Studio& getStudio() noexcept { return studio; }

        /** Headless screenshots of every dock view (used for docs and reviews). */
        void saveScreenshots (const juce::File& folder);

        /** Interactive start: turns on autosave and offers back work left by a crash. */
        void startSession();
        /** Opens a song (asking about unsaved changes first), as File > Open does. */
        void openSongFile (const juce::File& f) { openFile (f); }

        /** Asks to save unsaved changes. Calls back with true when it is fine to continue. */
        void confirmDiscard (std::function<void (bool)> then);

        // The menu bar (in the window on Windows and Linux, the system menu bar on macOS).
        juce::StringArray getMenuBarNames() override;
        juce::PopupMenu getMenuForIndex (int index, const juce::String& name) override;
        void menuItemSelected (int itemId, int topLevelMenuIndex) override;
        /** Runs one menu command (tests and the co-producer use the same ids). */
        void perform (int commandId);

    private:
        void projectChanged() override;
        void transportChanged() override;
        void pluginsChanged() override;
        void beforePluginsUnload() override;
        void timerCallback() override;

        void newSong();
        void openSong (bool safeWithoutThirdParty = false);
        void offerRecovery (bool crashFromPlugin = false);
        void saveSong (bool saveAs, std::function<void (bool)> then = {});
        void showSettings();
    public:
        /** Opens the export window; formatId 1 (WAV) or 4 (MP3) preselects the format. */
        void exportSong (int formatId = 0);
        void importMidi();
        void importVideo();
    private:
        /** Opens or closes the video player window to match the song (ADR-0051). */
        void syncVideoPlayer();
        void toggleVideoPlayer();
        std::unique_ptr<VideoPlayerWindow> videoPlayer;
        juce::String videoPlayerFile;

        /** Runs what a key does in the window (ADR-0064). */
        void runAction (keys::Action);
        /** Builds the live command list for the Command Palette (ADR-0182). */
        [[nodiscard]] std::vector<keys::PaletteItem> buildCommandPaletteItems() const;
        /** Dispatches a chosen Command Palette entry (global action, view action, menu command, or guide). */
        void executePaletteItem (const keys::PaletteItem&);
        /** The current layout's key for a window action, for menus. */
        [[nodiscard]] juce::String keyText (keys::Action) const;
        /** 0 hides the arrangement, 1 shows it over the dock, 2 gives it the full height. */
        void setArrangementShown (int how);
        void nextEmptyPattern();
        void saveNewVersion();
        void saveZipped();
        void exportDawProjectFile();
        void showDawProjectExportOutcome (const DawProjectExportDialog::Outcome&);
        void importDawProjectFile();
        void openPlayableInstrument (model::Id instrumentId);
        void openPluckedStringEditor (model::Id instrumentId);
        void openMrInstrumentEditor (model::Id instrumentId);
        [[nodiscard]] juce::PopupMenu historyMenu();
        void saveTemplate();
        bool arrangementHidden = false, arrangementFull = false;

        Studio studio;
        TransportBar transport { studio };
        BrowserPanel browser { studio };
        PluginPicker pluginPicker { studio };
        CommandPaletteDialog commandPalette;
        ArrangementView arrangement { studio };
        PatternView rack { studio };
        PianoRollView pianoRoll { studio };
        FretboardView fretboard { studio };
        RhythmStarterView starterView { studio };
        MixerView mixer { studio };
        TakesView takes { studio };
        AudioEditorView audioEditor { studio };
        LooperView looper { studio };
        ChordsView chordsView { studio };
        ScoreView score { studio };
        RoutingView routing { studio };
        MasterView masterView { studio };
        AssistantPanel assistant { studio };
        GuidePanel guides { studio };
        /** Runs a guide step's action ("addMasterEffect:limiter", "openExport" ...). */
        void runGuideAction (const std::string& action);
        /** Runs a beat guide button (ADR-0082) on the selected pattern, as one undo step. */
        void runBeatAction (const juce::String& name, const juce::String& arg);
        /** Opens the view a guide step points at ("mixer", "rack" ...). */
        void showGuideView (const std::string& view);

        ui::Segmented dockTabs { { { "Rack", ui::icons::steps(), "Instrument rack: step sequencer and instruments (F6)" },
                                   { "Piano", ui::icons::piano(), "Notes of the selected instrument (F7)" },
                                   { "Guitar", ui::icons::fretboard(), "Guitar, bass and ukulele fretboard: scales, voicings, strumming and step-write" },
                                   { "Chords", ui::icons::chords(), "Chord pads and the selected chord on the chord lane" },
                                   { "Starter", ui::icons::starter(), "Song starter and rhythm engine: generate chords, drums, bass, comping and melody" },
                                   { "Mixer", ui::icons::mixer(), "Channel strips and effects (F9)" },
                                   { "Takes", ui::icons::takes(), "Comp the selected track's takes (F8)" },
                                   { "Audio", ui::icons::wave(), "Edit the selected audio clip's sound (F5)" },
                                   { "Looper", ui::icons::pads(), "Record and launch loops in time with the song (F4)" },
                                   { "Score", ui::icons::score(), "The selected instrument as sheet music (F3)" },
                                   { "Routing", ui::icons::routing(), "Where every channel goes: graph and matrix (F2)" },
                                   { "Master", ui::icons::limit(), "Finish the song: loudness, reference, checks and versions" } } };
        ui::IconButton maximiseDock { "Give the dock more room", ui::icons::arrange() };

        struct DockHolder final : juce::Component
        {
            std::function<void()> onResize;
            void resized() override { if (onResize) onResize(); }
            void paint (juce::Graphics& g) override { g.fillAll (ui::colour::panel); }
        };
        DockHolder dockHolder;
        Dock currentDock = Dock::rack;

        juce::StretchableLayoutManager splitLayout;
        ui::SplitBar splitBar { &splitLayout, 1 };
        /** Each dock tab's share of the room under the transport (ADR-0087); 0 = the default
            (half, or 70 % with the larger dock). Saved in the app settings. */
        std::array<double, dockCount> dockShare {};
        double shareBeforeFill = 0.0;
        void applyDockSplit();
        void rememberDockSplit();
        struct RoutingMaximizeState
        {
            bool active = false;
            bool arrangementHidden = false;
            bool arrangementFull = false;
            bool browserVisible = true;
            bool assistantVisible = false;
            bool guidesVisible = false;
            bool dockLarge = false;
            double routingDockShare = 0.0;
        };
        RoutingMaximizeState routingMaxState;
        void setRoutingMaximized (bool maximize, bool persistPreference = true);
        struct TranslateDockState
        {
            bool saved = false;
            double masterDockShare = 0.0;
            bool dockLarge = false;
        };
        TranslateDockState translateDockState;
        bool browserVisible = true;
        bool assistantVisible = false;
        bool guidesVisible = false;
        static constexpr int assistantWidth = 360;
        bool dockLarge = false;
        ui::tooltip::Window tooltips { this };
        std::unique_ptr<juce::FileChooser> chooser;
        std::unique_ptr<juce::PropertiesFile> appSettings;
        std::unique_ptr<ThemeManager> themeManager;
        std::vector<std::string> lookMenuIds;   ///< immutable IDs mapped to View -> Look menu items (no index collisions)

        // Setup window (ADR-0057) and keeping its device choices.
        std::unique_ptr<SetupWindow> setupWindow;
        void showSetup (SetupWindow::Page);
        void showSetupThirdPartyTab (int subTabIndex);
        class SafeRecoveryBanner;
        std::unique_ptr<SafeRecoveryBanner> safeRecoveryBanner;
        void saveDeviceState();
        void enableNewMidiInputs();
        struct DeviceWatcher final : juce::ChangeListener
        {
            std::function<void()> onChange;
            void changeListenerCallback (juce::ChangeBroadcaster*) override { if (onChange) onChange(); }
        };
        DeviceWatcher deviceWatcher;
        juce::MidiDeviceListConnection midiDevicesConnection;
        juce::StringArray recentSongs;   ///< full paths, newest first, at most 10
        juce::File lastRecentFile;
        void rememberRecent();
        void showOpenMenu();
        void openFile (const juce::File&);
        void importAudio();
        void showAbout();
        void showShortcuts();
        std::unique_ptr<juce::MenuBarComponent> menuBar;
        juce::PopupMenu appleMenu;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
    };
}
