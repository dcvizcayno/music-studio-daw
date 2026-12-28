#include "MainComponent.h"
#include "views/InstrumentBrand.h"
#include "views/ChainsView.h"
#include "views/GrooveView.h"
#include "views/EffectPresetView.h"
#include "views/LooksView.h"
#include <ms/model/Palette.h>
#include <ms/dsp/BuiltInPresets.h>
#include "views/FloatingStrip.h"
#include "views/TempoImportDialog.h"
#include "views/GroupDialog.h"
#include "views/AutomationClipEditor.h"
#include <ms/model/AutomationClips.h>
#include <ms/model/Editing.h>
#include "views/SynthEditor.h"
#include "views/MrInstrumentEditor.h"
#include "views/MrDrummerView.h"
#include "GuideLibrary.h"

#include <ms/model/Beats.h>
#include <ms/model/Frequency.h>
#include <ms/model/Stage.h>
#include "views/ExportDialog.h"
#include "views/ControlRoomDialog.h"
#include "views/PhaseAlignDialog.h"
#include "views/VocalAlignDialog.h"
#include "views/SongInfoDialog.h"
#include "views/MidiImportDialog.h"
#include "views/InstrumentPicker.h"
#include "views/ChordEditing.h"
#include "views/KeyPanel.h"
#include <ms/model/Groove.h>
#include "views/LyricsLane.h"
#include <ms/model/Lyrics.h>
#include <ms/model/Rack.h>
#include <ms/model/Routing.h>

#include <ms/model/Controls.h>
#include <ms/model/GeneralMidi.h>
#include <ms/model/Takes.h>
#include <ms/model/Harmony.h>
#include <ms/model/Arrangements.h>

#include "ProjectFile.h"
#include "AppLog.h"
#include "ui/LookAndFeel.h"
#include "views/EffectEditor.h"
#include "views/EffectPicker.h"
#include "views/FrequencyView.h"
#include "views/MrAutoPitchView.h"
#include "views/MrBritieView.h"
#include "views/MrMachinistView.h"
#include "views/MrBossView.h"
#include "views/MrLovendorView.h"
#include "views/MrAirView.h"
#include "views/MrClarAirView.h"
#include "views/MrFabPiView.h"
#include "views/MrSootherView.h"
#include "views/MrGranularView.h"
#include "views/MrSpectralDelayView.h"
#include "views/MrVocalRiderView.h"
#include "DawProjectExchange.h"
#include "views/MrAmpView.h"
#include "views/MrComperoView.h"
#include "views/MrDiodeCrushView.h"
#include "views/MrMuCompView.h"
#include "views/MrOssView.h"
#include "views/MrTapeView.h"
#include "views/MrTremoloView.h"
#include "views/PlayableInstrumentView.h"
#include "views/PluckedStringEditor.h"
#include "views/StudioEqView.h"
#include "views/VocalHarmonyView.h"
#include "views/VocalPitchEditorView.h"
#include <ms/model/ThemeCodec.h>

#include <juce_audio_utils/juce_audio_utils.h>

#include <span>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int menuBarHeight = 26;

        /** The five looks every older screenshot scene is rendered in; the Review 1 looks
            (ADR-0097) get their own scenes so the screenshot set does not double. */
        std::span<const Look> shotLooks()
        {
            return { looks().data(), std::min<size_t> (5, looks().size()) };
        }

        enum Command
        {
            cmdNew = 1, cmdOpen, cmdOpenSafe, cmdSave, cmdSaveAs, cmdImportAudio, cmdImportMidi, cmdExport, cmdClearRecent, cmdQuit, cmdSongInfo,
            cmdUndo = 20, cmdRedo, cmdDelete, cmdSplit, cmdAddMarker, cmdSplitHands, cmdMergeMidiClips, cmdPhaseAlign, cmdVocalAlign, cmdSettings,
            cmdCut, cmdCopy, cmdPaste, cmdDuplicate, cmdSelectAll, cmdSelectAfter, cmdRippleDelete, cmdRipple,
            cmdToolSmart = 300, cmdToolRange, cmdToolRazor, cmdToolPen, cmdToolEraser,
            cmdAddAudioTrack = 320, cmdAddMidiTrack, cmdAddBusTrack, cmdAddFolder, cmdRemoveTrack,
            cmdBrowser = 40, cmdAssistant, cmdRack, cmdPiano, cmdFretboard, cmdStarter, cmdMixer, cmdTakes, cmdAudio, cmdLooper, cmdScore, cmdBigDock, cmdRouting, cmdChords, cmdChordLane, cmdLyricsLane, cmdGuides, cmdMaster, cmdControlRoom,
            cmdPlay = 60, cmdStop, cmdRecord, cmdLoop, cmdMetronome, cmdStart, cmdPrevMarker, cmdNextMarker, cmdPanic, cmdEngine,
            cmdLoopIn, cmdLoopOut, cmdPunch, cmdRecordLayer, cmdRecordTape, cmdRecordLanes,
            cmdAbout = 80, cmdShortcuts, cmdLogs,
            cmdSetupAudio = 85, cmdSetupMidi, cmdSetupFiles, cmdSetupThirdPartyPlugins, cmdSetupLocalAi, cmdSetupAppearance,
            cmdImportVideo = 90, cmdVideoLane, cmdVideoPlayer, cmdRemoveVideo,
            cmdSaveNewVersion = 400, cmdKeysFl, cmdKeysClassic, cmdSongPatternMode, cmdNextEmptyPattern, cmdShowArrangement,
            cmdPluginPicker, cmdBrowserSearch, cmdCommandPalette, cmdSetupShortcuts,
            cmdSaveZipped = 420, cmdSaveTemplate, cmdTemplatesFolder,
            cmdExportDawProject = 425, cmdImportDawProject,
            cmdLooksWindow = 430,
            cmdHistoryBase = 1000, // + state index (ADR-0075)
            cmdRecentBase = 100,   // + index
            cmdLookBase = 10000    // + immutable lookMenuIds index (safe at 250+ Looks)
        };

        juce::String keyName (int key, juce::ModifierKeys mods = {})
        {
            return juce::KeyPress (key, mods, 0).getTextDescriptionWithIcons();
        }

        juce::PopupMenu::Item item (int id, const juce::String& text, const juce::String& shortcut = {}, bool enabled = true, bool ticked = false)
        {
            juce::PopupMenu::Item i (text);
            i.itemID = id;
            i.shortcutKeyDescription = shortcut;
            i.isEnabled = enabled;
            i.isTicked = ticked;
            return i;
        }
    }

    MainComponent::MainComponent()
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        addAndMakeVisible (transport);
       #if JUCE_MAC
        appleMenu.addItem (cmdAbout, "About Mr Music Studio");
        juce::MenuBarModel::setMacMainMenu (this, &appleMenu);
       #else
        menuBar = std::make_unique<juce::MenuBarComponent> (this);
        addAndMakeVisible (*menuBar);
       #endif
        addAndMakeVisible (browser);
        addAndMakeVisible (arrangement);
        addAndMakeVisible (splitBar);
        addAndMakeVisible (dockHolder);
        addChildComponent (assistant);
        addChildComponent (guides);
        guides.onClose = [this] { if (guidesVisible) toggleGuides(); };
        guides.onShowMe = [this] (const std::string& view) { showGuideView (view); };
        guides.onAction = [this] (const std::string& action) { runGuideAction (action); };
        addChildComponent (pluginPicker);   // over everything while open (F8)
        addChildComponent (commandPalette); // over everything while open (Ctrl+K, ADR-0182)
        commandPalette.onExecute = [this] (const keys::PaletteItem& item) { executePaletteItem (item); };

        dockHolder.addChildComponent (rack);
        dockHolder.addChildComponent (pianoRoll);
        dockHolder.addChildComponent (fretboard);
        dockHolder.addChildComponent (starterView);
        dockHolder.addChildComponent (mixer);
        dockHolder.addChildComponent (takes);
        dockHolder.addChildComponent (audioEditor);
        dockHolder.addChildComponent (looper);
        dockHolder.addChildComponent (chordsView);
        dockHolder.addChildComponent (score);
        dockHolder.addChildComponent (routing);
        routing.onShowInMixer = [this] (int ch) { showDock (Dock::mixer); mixer.selectChannel (ch); };
        routing.onToggleMaximize = [this] (bool on) { setRoutingMaximized (on, true); };
        FloatingStrip::onShowInMixer = [this] (int channel)
        {
            showDock (Dock::mixer);
            mixer.selectChannel (channel);
        };
        dockHolder.addChildComponent (masterView);
        masterView.onOpenStep = [this] (const std::string& step)
        {
            showGuide ("mastering");
            if (const auto* g = guides::find ("mastering"))
                for (size_t i = 0; i < g->steps.size(); ++i)
                    if (g->steps[i].id == step)
                        guides.expandStep (static_cast<int> (i));
        };
        masterView.onExport = [this] { runGuideAction ("openExport"); };
        masterView.onTranslateExpandedChanged = [this] (bool expanded)
        {
            const auto masterIdx = static_cast<size_t> (Dock::master);
            if (expanded)
            {
                if (! translateDockState.saved)
                {
                    translateDockState.saved = true;
                    translateDockState.masterDockShare = dockShare[masterIdx];
                    translateDockState.dockLarge = dockLarge;
                }
                const double currentShare = dockShare[masterIdx] > 0.0 ? dockShare[masterIdx] : (dockLarge ? 0.70 : 0.50);
                if (currentShare < 0.72)
                {
                    dockShare[masterIdx] = 0.78;
                    if (currentDock == Dock::master)
                        applyDockSplit();
                }
            }
            else if (translateDockState.saved)
            {
                dockShare[masterIdx] = translateDockState.masterDockShare;
                dockLarge = translateDockState.dockLarge;
                translateDockState.saved = false;
                if (currentDock == Dock::master)
                    applyDockSplit();
            }
        };
        studio.onOpenMrTranslate = [this] { openMrTranslate(); };
        dockHolder.addAndMakeVisible (dockTabs);
        dockHolder.addAndMakeVisible (maximiseDock);
        dockHolder.onResize = [this]
        {
            // The switcher sits over the left part of the docked view's header row.
            auto r = dockHolder.getLocalBounds();
            for (auto* view : std::initializer_list<juce::Component*> { &rack, &pianoRoll, &fretboard, &chordsView, &starterView, &mixer, &takes, &audioEditor, &looper, &score, &routing, &masterView })
                view->setBounds (r);
            auto tabs = r.removeFromTop (size::panelHeaderHeight + 4).reduced (space::sm, 4);
            const auto tabsWidth = dockTabsWidthFor (r.getWidth());
            dockTabs.setCompact (tabsWidth < dockTabsWidthFull);
            dockTabs.setBounds (tabs.removeFromLeft (tabsWidth - space::sm * 2));
            maximiseDock.setBounds (tabs.removeFromLeft (28).translated (space::xs, 0));
        };

        dockTabs.onChange = [this] (int index) { showDock (static_cast<Dock> (index)); };
        maximiseDock.setFlat (true);
        maximiseDock.setClickingTogglesState (true);
        maximiseDock.onClick = [this]
        {
            dockLarge = maximiseDock.getToggleState();
            dockShare[static_cast<size_t> (currentDock)] = 0.0;   // the button's size replaces a dragged one
            applyDockSplit();
            rememberDockSplit();
        };

        // The arrangement/dock split (ADR-0087): drag it, double-click to fill; each dock tab
        // keeps its own size.
        splitLayout.setItemLayout (0, 60, -1.0, -0.5);
        splitLayout.setItemLayout (1, 8, 8, 8);
        splitLayout.setItemLayout (2, 120, -1.0, -0.5);
        splitBar.onMoved = [this]
        {
            const auto room = arrangement.getHeight() + splitBar.getHeight() + dockHolder.getHeight();
            if (room > 0)
                dockShare[static_cast<size_t> (currentDock)] = juce::jlimit (0.05, 0.98, static_cast<double> (dockHolder.getHeight()) / room);
            rememberDockSplit();
        };
        splitBar.onDoubleClick = [this]
        {
            auto& share = dockShare[static_cast<size_t> (currentDock)];
            const auto now = share > 0.0 ? share : (dockLarge ? 0.7 : 0.5);
            if (now < 0.9)
            {
                shareBeforeFill = now;
                share = 0.98;   // the arrangement keeps its smallest height
            }
            else
                share = shareBeforeFill > 0.0 && shareBeforeFill < 0.9 ? shareBeforeFill : 0.0;
            applyDockSplit();
            rememberDockSplit();
        };

        transport.onNew = [this] { newSong(); };
        transport.onSongInfo = [this] { perform (cmdSongInfo); };
        transport.onSave = [this] { saveSong (false); };
        transport.onExport = [this] { exportSong(); };
        transport.onToggleBrowser = [this] { toggleBrowser(); };
        transport.onToggleAssistant = [this] { toggleAssistant(); };
        transport.onToggleGuides = [this] { toggleGuides(); };
        transport.onSettings = [this] { showSettings(); };
        transport.browserButton.setToggleState (true, juce::dontSendNotification);

        browser.onAddInstrument = [this] (const juce::String& spec)
        {
            rack.addInstrument (spec);
            showDock (Dock::rack);
        };
        browser.onAddEffect = [this] (const juce::String& path)
        {
            const auto* inst = studio.project().findInstrument (studio.selectedInstrument());
            const int ch = inst != nullptr ? inst->mixerChannel : 0;
            if (path.startsWith ("builtin:"))
            {
                const auto id = path.substring (8).toStdString();
                const auto type = dsp::effectTypeFromString (id);
                if (! type || ch < 0 || ch >= static_cast<int> (studio.project().mixer.size()))
                    return;
                if (static_cast<int> (studio.project().mixer[static_cast<size_t> (ch)].effects.size()) >= model::MixerChannel::maxEffects)
                {
                    studio.setMessage ("A channel holds up to " + juce::String (model::MixerChannel::maxEffects) + " effects.");
                    return;
                }
                studio.checkpoint();
                const auto fxId = studio.project().addEffect (ch, id);
                studio.changed();
                showDock (Dock::mixer);
                if (fxId != model::invalidId)
                    EffectEditor::open (studio, fxId, mixer);
                const auto where = ch == 0 ? juce::String ("Master")
                                           : "Ch " + juce::String (ch) + " (" + juce::String::fromUTF8 (studio.project().mixer[static_cast<size_t> (ch)].name.c_str()) + ")";
                studio.setMessage ("Added " + juce::String (dsp::displayName (*type)) + " to " + where);
                return;
            }
            const auto result = studio.addPluginEffect (ch, path);
            studio.setMessage (result.message);
            if (! result.rejectedInstrument)
                showDock (Dock::mixer);
        };
        browser.onAddAudio = [this] (const juce::File& file)
        {
            auto& song = studio.project();
            const auto asset = studio.player().loadAudio (file.getFullPathName().toStdString());
            if (asset == nullptr || song.findTrack (studio.selectedTrack()) == nullptr)
                return;
            studio.checkpoint();
            (void) model::routing::nameTrackAfterFile (song, studio.selectedTrack(), file.getFileNameWithoutExtension().toStdString());
            const auto clip = song.addAudioClip (studio.selectedTrack(), file.getFullPathName().toStdString(),
                                                 std::floor (studio.playhead()), song.beatsForSeconds (std::floor (studio.playhead()), asset->lengthSeconds()));
            studio.selectClip (clip);
            studio.audioImported (clip, asset);
        };

        browser.onShowInstrument = [this] (model::Id) { showDock (Dock::rack); };
        browser.onOpenPluginManager = [this] { showSetup (SetupWindow::Page::thirdPartyPlugins); };
        browser.onOpenQuarantine = [this] { showSetupThirdPartyTab (3); };
        studio.isPluginEditorOpen = [] (const juce::String& key) { return hasOpenPluginEditorForPath (key); };
        studio.onOpenVocalPitchEditor = [this] (model::Id cId, model::Id fxId)
        {
            if (fxId != model::invalidId && EffectEditor::openVocalPitchEditorInLiveWindow (fxId, cId))
                return;
            VocalPitchEditorView::open (studio, cId, fxId, this, [this] (model::Id liveId)
            {
                EffectEditor::open (studio, liveId, mixer);
            });
        };
        studio.onOpenVocalHarmonyBuilder = [this] (model::Id cId)
        {
            VocalHarmonyView::open (studio, cId, this);
        };
        pluginPicker.onAddInstrument = [this] (const juce::String& spec) { browser.onAddInstrument (spec); };
        pluginPicker.onAddEffect = [this] (const juce::String& path) { browser.onAddEffect (path); };

        browser.onImportMidi = [this] (const juce::File& file)
        {
            const auto bar = studio.project().beatsPerBar();
            MidiImportDialog::show (studio, file, std::floor (studio.playhead() / bar) * bar, model::invalidId,
                                    [this] { showDock (Dock::rack); });
        };
        arrangement.onImportMidi = [this] (const juce::File& file, double beat, model::Id track)
        {
            MidiImportDialog::show (studio, file, beat, track);
        };

        rack.onOpenPianoRoll = [this] (model::Id instrument)
        {
            pianoRoll.showInstrument (instrument);
            showDock (Dock::pianoRoll);
        };
        rack.onOpenPlayableInstrument = [this] (model::Id instrument)
        {
            openPlayableInstrument (instrument);
        };
        rack.onOpenPluckedEditor = [this] (model::Id instrument)
        {
            openPluckedStringEditor (instrument);
        };
        rack.onOpenMrInstrumentEditor = [this] (model::Id instrument)
        {
            openMrInstrumentEditor (instrument);
        };
        rack.onOpenDrummer = [this] (model::Id instrument) { drummerWindow::open (studio, instrument); };
        fretboard.onOpenPluckedEditor = [this] (model::Id instrument)
        {
            openPluckedStringEditor (instrument);
        };
        arrangement.onOpenTakes = [this] { showDock (Dock::takes); };
        arrangement.onOpenChords = [this] { showDock (Dock::chords); };
        arrangement.onOpenAudio = [this] { showDock (Dock::audio); audioEditor.grabKeyboardFocus(); };
        arrangement.onReplaceVideo = [this] { importVideo(); };
        arrangement.onToggleVideoPlayer = [this] { toggleVideoPlayer(); };
        arrangement.onOpenPattern = [this] (model::Id pattern)
        {
            studio.selectPattern (pattern);
            showDock (Dock::rack);
        };

        appSettings = std::make_unique<juce::PropertiesFile> (setup::appSettingsOptions());
        TempoImportDialog::setSettings (appSettings.get());
        studio.reloadSignalChains();
        studio.setFactoryRouting (appSettings->getBoolValue ("factoryRouting", Studio::factoryRoutingByDefault));   // ADR-0215
        studio.project().roleRules = studio.newSongRules();   // the song the app starts with is a new one
        mixer.onFactoryRoutingChanged = [this] (bool on) { appSettings->setValue ("factoryRouting", on); };
        studio.setAutoChains (appSettings->getBoolValue ("autoChains", true));
        mixer.onAutoChainsChanged = [this] (bool on) { appSettings->setValue ("autoChains", on); };
        // The sample library (ADR-0095) opens from its saved file at once; new and changed samples
        // are sorted in the background a few seconds after start, when the window is up.
        juce::Timer::callAfterDelay (4000, [safe = juce::Component::SafePointer<MainComponent> (this)]
        {
            if (safe != nullptr)
                safe->studio.scanSamples();
        });
        studio.onAudioImported = [this] (model::Id clip, std::shared_ptr<const engine::AudioAsset> asset)
        {
            TempoImportDialog::detectAndOffer (studio, clip, std::move (asset));
        };
        // Keep the audio and MIDI device choices (made here or in the driver's own panel), and
        // switch on MIDI inputs the first time they appear.
        deviceWatcher.onChange = [this] { saveDeviceState(); };
        studio.engine().deviceManager().addChangeListener (&deviceWatcher);
        enableNewMidiInputs();
        midiDevicesConnection = juce::MidiDeviceListConnection::make ([this] { enableNewMidiInputs(); });
        transport.onPickLook = [this] { showLooksWindow (transport.lookButton); };
        {
            // Recording options (ADR-0034). Older settings kept the count-in as "countInBars".
            auto countIn = model::countInFromName (appSettings->getValue ("countIn").toStdString());
            if (! appSettings->containsKey ("countIn"))
            {
                const auto bars = appSettings->getIntValue ("countInBars", 0);
                countIn = bars >= 4 ? model::CountIn::fourBars : bars >= 2 ? model::CountIn::twoBars
                        : bars == 1 ? model::CountIn::oneBar : model::CountIn::off;
            }
            studio.setCountIn (countIn);
            studio.setRecordOver (model::recordOverFromName (appSettings->getValue ("recordOver").toStdString()));
            studio.setPatternRunsOn (appSettings->getBoolValue ("patternRunsOn", true));
            studio.setPunchRolls (appSettings->getIntValue ("preRollBars", 1), appSettings->getIntValue ("postRollBars", 0));
            studio.setRecordOffsetMs (appSettings->getDoubleValue ("recordOffsetMs", 0.0));
            studio.setLoudnessTarget (static_cast<float> (appSettings->getDoubleValue ("loudnessTarget", -14.0)));
        }
        (void) keys::loadOverrides (setup::shortcutsOverridesFile());
        studio.setKeyLayout (keys::layoutFromId (appSettings->getValue ("keyLayout", "fl")));
        studio.onAppSettingChanged = [this]
        {
            appSettings->setValue ("keyLayout", juce::String (keys::layoutId (studio.keyLayout())));
            if (appSettings->containsKey ("midiInputsOff"))   // not before the keyboards were first looked at
                appSettings->setValue ("midiInputsOff", studio.unwantedMidiInputs().joinIntoString ("\n"));
            appSettings->setValue ("loudnessTarget", static_cast<double> (studio.loudnessTarget()));
            const auto logger = studio.audioLogger();
            appSettings->setValue (setup::key::audioLogOn, logger.on);
            appSettings->setValue (setup::key::audioLogMinutes, logger.minutes);
            appSettings->setValue (setup::key::audioLogBeforeEffects, logger.beforeEffects);
            const auto ih = studio.inputHistorySettings();
            appSettings->setValue (setup::key::inputHistorySeconds, ih.seconds);
            appSettings->setValue (setup::key::inputHistoryFirst, ih.firstInput);
            appSettings->setValue (setup::key::inputHistoryChannels, ih.numChannels);
            appSettings->saveIfNeeded();
        };
        transport.onRecordOptionsChanged = [this]
        {
            appSettings->setValue ("countIn", juce::String (model::countInName (studio.countIn())));
            appSettings->setValue ("patternRunsOn", studio.patternRunsOn());
            appSettings->setValue ("recordOver", juce::String (model::recordOverName (studio.recordOver())));
            appSettings->setValue ("preRollBars", studio.preRollBars());
            appSettings->setValue ("postRollBars", studio.postRollBars());
            appSettings->setValue ("recordOffsetMs", studio.recordOffsetMs());
            appSettings->saveIfNeeded();
        };
        {
            juce::StringArray shares;
            shares.addTokens (appSettings->getValue ("dockShares"), ",", {});
            for (int i = 0; i < shares.size() && i < dockCount; ++i)
            {
                const auto v = shares[i].getDoubleValue();
                dockShare[static_cast<size_t> (i)] = v >= 0.05 && v <= 0.98 ? v : 0.0;
            }
        }
        // Guitar neck size is a view preference (ADR-0201), never project data.
        fretboard.setNeckSize (model::fretboard::neckSizeFromId (appSettings->getValue ("guitarNeckSize", "medium").toStdString()));
        fretboard.onNeckSizeChanged = [this] (model::fretboard::NeckSize size)
        {
            appSettings->setValue ("guitarNeckSize", juce::String (model::fretboard::neckSizeId (size)));
            appSettings->saveIfNeeded();
        };
        themeManager = std::make_unique<ThemeManager> (setup::themesRootFolder(), appSettings.get());
        ThemeManager::setGlobalInstance (themeManager.get());
        themeManager->onBroadcastLookChange = [this] { broadcastLookChange(); };
        themeManager->initialize (false);
        themeManager->setWatchingEnabled (true);
        recentSongs.addLines (appSettings->getValue ("recentSongs"));
        recentSongs.removeEmptyStrings();
        transport.onOpen = [this] { showOpenMenu(); };

        studio.addListener (this);
        showDock (Dock::rack);
        setSize (1480, 920);
        startTimerHz (4);
    }

    MainComponent::~MainComponent()
    {
        studio.engine().deviceManager().removeChangeListener (&deviceWatcher);
        setupWindow.reset();
        if (themeManager != nullptr)
        {
            themeManager->revertPreview (false);
            themeManager->setWatchingEnabled (false);
            ThemeManager::setGlobalInstance (nullptr);
        }
       #if JUCE_MAC
        juce::MenuBarModel::setMacMainMenu (nullptr);
       #endif
        studio.removeListener (this);
        videoPlayer.reset();
        FloatingStrip::onShowInMixer = nullptr;
        studio.onAudioImported = nullptr;
        studio.onOpenVocalPitchEditor = nullptr;
        studio.onOpenVocalHarmonyBuilder = nullptr;
        TempoImportDialog::setSettings (nullptr);
        FloatingStrip::closeAll();
        VocalPitchEditorView::closeWindow();
        VocalHarmonyView::closeWindow();
        closeAllPluginEditors();
        EffectEditor::closeAll();
        drummerWindow::closeAll();
    }

    void MainComponent::openMrTranslate()
    {
        if (currentDock != Dock::master)
            showDock (Dock::master);
        if (auto* top = getTopLevelComponent())
            top->toFront (true);
        masterView.openMrTranslate();
    }

    void MainComponent::showDock (Dock d)
    {
        if (d != Dock::master && masterView.isMrTranslateOpen())
            masterView.closeMrTranslate();
        if (d != Dock::routing && routingMaxState.active)
            setRoutingMaximized (false, false);
        if (arrangementFull)
        {
            arrangementFull = false;   // asking for a dock view brings the dock back
            resized();
        }
        const bool newTab = currentDock != d;
        currentDock = d;
        if (newTab)
            applyDockSplit();   // each tab keeps its own size (ADR-0087)
        dockTabs.setSelected (static_cast<int> (d));
        rack.setVisible (d == Dock::rack);
        pianoRoll.setVisible (d == Dock::pianoRoll);
        fretboard.setVisible (d == Dock::fretboard);
        chordsView.setVisible (d == Dock::chords);
        starterView.setVisible (d == Dock::starter);
        mixer.setVisible (d == Dock::mixer);
        takes.setVisible (d == Dock::takes);
        audioEditor.setVisible (d == Dock::audio);
        looper.setVisible (d == Dock::looper);
        score.setVisible (d == Dock::score);
        routing.setVisible (d == Dock::routing);
        masterView.setVisible (d == Dock::master);
        dockTabs.toFront (false);
        maximiseDock.toFront (false);
        if (d == Dock::routing && studio.project().routingView.maximizedRequested && ! routingMaxState.active)
            setRoutingMaximized (true, false);
    }

    void MainComponent::setRoutingMaximized (bool maximize, bool persistPreference)
    {
        if (maximize)
        {
            if (currentDock != Dock::routing)
                showDock (Dock::routing);
            if (! routingMaxState.active)
            {
                routingMaxState.active = true;
                routingMaxState.arrangementHidden = arrangementHidden;
                routingMaxState.arrangementFull = arrangementFull;
                routingMaxState.browserVisible = browserVisible;
                routingMaxState.assistantVisible = assistantVisible;
                routingMaxState.guidesVisible = guidesVisible;
                routingMaxState.dockLarge = dockLarge;
                routingMaxState.routingDockShare = dockShare[static_cast<size_t> (Dock::routing)];
            }
            arrangementHidden = true;
            arrangementFull = false;
            browserVisible = false;
            browser.setVisible (false);
            transport.browserButton.setToggleState (false, juce::dontSendNotification);
            assistantVisible = false;
            assistant.setVisible (false);
            transport.assistantButton.setToggleState (false, juce::dontSendNotification);
            guidesVisible = false;
            guides.setVisible (false);
            transport.guidesButton.setToggleState (false, juce::dontSendNotification);
            routing.setMaximized (true);
            if (persistPreference)
            {
                auto rv = studio.project().routingView;
                rv.maximizedRequested = true;
                studio.updateRoutingViewState (rv);
            }
            resized();
            return;
        }

        if (routingMaxState.active)
        {
            arrangementHidden = routingMaxState.arrangementHidden;
            arrangementFull = routingMaxState.arrangementFull;
            browserVisible = routingMaxState.browserVisible;
            browser.setVisible (browserVisible);
            transport.browserButton.setToggleState (browserVisible, juce::dontSendNotification);
            assistantVisible = routingMaxState.assistantVisible;
            assistant.setVisible (assistantVisible);
            transport.assistantButton.setToggleState (assistantVisible, juce::dontSendNotification);
            guidesVisible = routingMaxState.guidesVisible;
            guides.setVisible (guidesVisible);
            transport.guidesButton.setToggleState (guidesVisible, juce::dontSendNotification);
            dockLarge = routingMaxState.dockLarge;
            maximiseDock.setToggleState (dockLarge, juce::dontSendNotification);
            dockShare[static_cast<size_t> (Dock::routing)] = routingMaxState.routingDockShare;
            routingMaxState.active = false;
        }
        routing.setMaximized (false);
        if (persistPreference)
        {
            auto rv = studio.project().routingView;
            rv.maximizedRequested = false;
            studio.updateRoutingViewState (rv);
        }
        applyDockSplit();
        resized();
    }

    void MainComponent::applyDockSplit()
    {
        const auto stored = dockShare[static_cast<size_t> (currentDock)];
        const auto share = stored > 0.0 ? stored : (dockLarge ? 0.7 : 0.5);
        splitLayout.setItemLayout (0, 60, -1.0, -(1.0 - share));
        splitLayout.setItemLayout (2, 120, -1.0, -share);
        resized();
    }

    void MainComponent::rememberDockSplit()
    {
        if (appSettings == nullptr)
            return;
        juce::StringArray parts;
        for (const auto share : dockShare)
            parts.add (juce::String (share, 3));
        appSettings->setValue ("dockShares", parts.joinIntoString (","));
        appSettings->saveIfNeeded();
    }

    void MainComponent::searchBrowser()
    {
        if (! browserVisible)
            toggleBrowser();
        browser.focusSearch();
    }

    void MainComponent::openCommandPalette()
    {
        if (commandPalette.isVisible())
        {
            commandPalette.close();
            return;
        }
        commandPalette.open (buildCommandPaletteItems());
    }

    std::vector<keys::PaletteItem> MainComponent::buildCommandPaletteItems() const
    {
        const auto layout = studio.keyLayout();
        std::vector<keys::PaletteItem> items;

        // 1. All registered keys::Action commands with live active shortcuts (including user overrides).
        for (auto& actionItem : keys::buildActionPaletteItems (layout))
        {
            if (actionItem.action == keys::Action::commandPalette)
                continue;
            items.push_back (std::move (actionItem));
        }

        // 2. Additional key studio actions across Transport, Views, File, Edit, Mixer, Control Room, Export, Setup, Plugins, Guides.
        auto addCmd = [&items] (const juce::String& id, const juce::String& category, const juce::String& title,
                                int commandId, const juce::String& keywords = {}, const juce::String& shortcut = {})
        {
            keys::PaletteItem p;
            p.id = id;
            p.category = category;
            p.title = title;
            p.keywords = keywords;
            p.shortcut = shortcut;
            p.commandId = commandId;
            items.push_back (std::move (p));
        };

        const auto cmd = juce::ModifierKeys::commandModifier;
        const auto shift = juce::ModifierKeys::shiftModifier;

        // Transport
        addCmd ("cmd:stop", "Transport", "Stop Transport", cmdStop, "halt playback");
        addCmd ("cmd:punch", "Transport", "Toggle Punch Recording", cmdPunch, "punch in out");
        addCmd ("cmd:recordLayer", "Transport", "Record Over Clips: Layer (Both Play)", cmdRecordLayer, "overdub overlap recording mode");
        addCmd ("cmd:recordTape", "Transport", "Record Over Clips: Tape (Replace)", cmdRecordTape, "overwrite destructive recording mode");
        addCmd ("cmd:recordLanes", "Transport", "Record Over Clips: Lanes (Keep Every Take)", cmdRecordLanes, "takes comp recording mode");
        addCmd ("cmd:engine", "Transport", "Toggle Audio Engine On / Off", cmdEngine, "device sound");

        // Control Room & Mixer
        addCmd ("cmd:controlRoom", "Control Room", "Control Room / Monitor Bus...", cmdControlRoom,
                "monitor dim mute mono speaker a b c room eq cue mixer");

        // Views
        addCmd ("cmd:fretboard", "Views", "Guitar Fretboard", cmdFretboard, "guitar bass ukulele scales");
        addCmd ("cmd:chords", "Views", "Chord Pads & Progression", cmdChords, "harmony");
        addCmd ("cmd:starter", "Views", "Song Starter & Rhythm Engine", cmdStarter, "generate drums bass melody");
        addCmd ("cmd:master", "Views", "Master View (Loudness & Release Check)", cmdMaster, "lufs reference mastering");
        addCmd ("cmd:chordLane", "Views", "Toggle Chord Lane", cmdChordLane, "arrangement harmony");
        addCmd ("cmd:lyricsLane", "Views", "Toggle Lyrics Lane", cmdLyricsLane, "arrangement vocals");
        addCmd ("cmd:bigDock", "Views", "Toggle Larger Dock", cmdBigDock, "layout resize");
        addCmd ("cmd:looksWindow", "Setup", "Setup: Appearance - Theme Manager, Looks & Icons...", cmdLooksWindow,
                "settings setup appearance looks theme theme manager icons dark light");
        addCmd ("cmd:videoLane", "Views", "Toggle Video Lane", cmdVideoLane, "film sync");
        addCmd ("cmd:videoPlayer", "Views", "Toggle Video Player Window", cmdVideoPlayer, "film sync");

        // File & Export
        addCmd ("cmd:songInfo", "File", "Song Info & Metadata...", cmdSongInfo, "key title artist tempo");
        addCmd ("cmd:openSafe", "File", "Open Song Without Third-Party Plugins (Safe Mode)...", cmdOpenSafe, "recovery crash");
        addCmd ("cmd:saveZipped", "File", "Save Zipped with Samples...", cmdSaveZipped, "archive package bundle");
        addCmd ("cmd:saveTemplate", "File", "Save as Song Template...", cmdSaveTemplate, "preset starter");
        addCmd ("cmd:templatesFolder", "File", "Show Templates Folder", cmdTemplatesFolder, "reveal directory");
        addCmd ("cmd:importVideo", "File", "Import or Replace Video...", cmdImportVideo, "ffmpeg movie");
        addCmd ("cmd:importDawProject", "File", "Import DAWproject (.dawproject)...", cmdImportDawProject, "exchange");
        addCmd ("cmd:exportDawProject", "Export", "Export DAWproject (.dawproject)...", cmdExportDawProject, "exchange");

        // Edit
        addCmd ("cmd:cut", "Edit", "Cut Selection", cmdCut, "clipboard", keys::formatKey (juce::KeyPress ('x', cmd, 0)));
        addCmd ("cmd:copy", "Edit", "Copy Selection", cmdCopy, "clipboard", keys::formatKey (juce::KeyPress ('c', cmd, 0)));
        addCmd ("cmd:paste", "Edit", "Paste at Playhead", cmdPaste, "clipboard", keys::formatKey (juce::KeyPress ('v', cmd, 0)));
        addCmd ("cmd:delete", "Edit", "Delete Selection", cmdDelete, "remove", keys::formatKey (juce::KeyPress (juce::KeyPress::deleteKey, {}, 0)));
        addCmd ("cmd:rippleDelete", "Edit", "Ripple Delete Selection", cmdRippleDelete, "remove shift",
                keys::formatKey (juce::KeyPress (juce::KeyPress::deleteKey, shift, 0)));
        addCmd ("cmd:split", "Edit", "Split at Playhead or Range Edges", cmdSplit, "slice cut", "S");
        addCmd ("cmd:ripple", "Edit", "Toggle Ripple Editing", cmdRipple, "arrangement");
        addCmd ("cmd:selectAfter", "Edit", "Select Clips After Playhead", cmdSelectAfter, "arrangement");
        addCmd ("cmd:addBusTrack", "Edit", "Add Bus Track", cmdAddBusTrack, "mixer routing aux");
        addCmd ("cmd:addFolder", "Edit", "Add Folder Track", cmdAddFolder, "group");
        addCmd ("cmd:removeTrack", "Edit", "Remove Selected Track", cmdRemoveTrack, "delete");
        addCmd ("cmd:splitHands", "Edit", "Split Piano into Left and Right Hands", cmdSplitHands, "midi");
        addCmd ("cmd:phaseAlign", "Edit", "Phase Align (Two Microphones)...", cmdPhaseAlign, "polarity delay alignment");
        addCmd ("cmd:vocalAlign", "Edit", "Vocal Align (Lead to Doubles)...", cmdVocalAlign, "timing doubles psola");

        // Setup & Plugins
        addCmd ("cmd:setupAudio", "Setup", "Setup: Audio Device & Buffer...", cmdSetupAudio, "asio wasapi sample rate");
        addCmd ("cmd:setupMidi", "Setup", "Setup: MIDI Inputs & Monitor...", cmdSetupMidi, "controller keyboard");
        addCmd ("cmd:setupFiles", "Setup", "Setup: Files & Sample Folders...", cmdSetupFiles, "paths library");
        addCmd ("cmd:setupPlugins", "Plugins", "Setup: Third-Party Plugins Manager...", cmdSetupThirdPartyPlugins, "vst3 clap scan");
        addCmd ("cmd:quarantine", "Plugins", "Plugins: Quarantine & Crash Recovery...", 0, "blocked crashed retest");
        addCmd ("cmd:setupAi", "Setup", "Setup: Co-Producer AI Connections & GPU...", cmdSetupLocalAi, "ollama claude gemini");
        addCmd ("cmd:setupShortcuts", "Setup", "Setup: Keyboard Shortcuts Editor...", cmdSetupShortcuts, "rebind keymap bindings");
        addCmd ("cmd:setupAppearance", "Setup", "Setup: Appearance (Theme Manager)...", cmdLooksWindow,
                "settings setup appearance looks theme theme manager icons");
        addCmd ("cmd:keysFl", "Setup", "Keyboard Layout: FL Studio Keys", cmdKeysFl, "keymap preset");
        addCmd ("cmd:keysClassic", "Setup", "Keyboard Layout: Music Studio Classic Keys", cmdKeysClassic, "keymap preset");

        // Guides
        addCmd ("cmd:guides", "Guides", "Toggle Guided Workflows Panel", cmdGuides, "help tutorials");
        for (const auto& g : guides::builtIn())
        {
            keys::PaletteItem p;
            p.id = "guide:" + juce::String (g.id);
            p.category = "Guides";
            p.title = "Guide: " + juce::String::fromUTF8 (g.title.c_str());
            p.keywords = juce::String::fromUTF8 (g.topic.c_str()) + " workflow tutorial";
            items.push_back (std::move (p));
        }

        // Help
        addCmd ("cmd:shortcutsRef", "Setup", "Keyboard Shortcuts Summary", cmdShortcuts, "help cheatsheet");
        addCmd ("cmd:logs", "Setup", "Show Log Files", cmdLogs, "diagnostics debug");
        addCmd ("cmd:about", "Setup", "About Mr Music Studio", cmdAbout, "version build info");

        return items;
    }

    void MainComponent::executePaletteItem (const keys::PaletteItem& chosen)
    {
        if (chosen.id == "cmd:quarantine")
        {
            showSetupThirdPartyTab (3);
            return;
        }
        if (chosen.id.startsWith ("guide:"))
        {
            showGuide (chosen.id.substring (6).toStdString());
            return;
        }
        if (chosen.commandId > 0)
        {
            perform (chosen.commandId);
            return;
        }
        if (! chosen.scope || ! chosen.action)
            return;

        const auto scope = *chosen.scope;
        const auto action = *chosen.action;

        if (scope == keys::Scope::global)
        {
            runAction (action);
            return;
        }
        if (scope == keys::Scope::pianoRoll)
        {
            showDock (Dock::pianoRoll);
            if (pianoRoll.runTool (action))
                return;
            switch (action)
            {
                case keys::Action::toolDraw:   pianoRoll.setTool (PianoRollView::Tool::draw); return;
                case keys::Action::toolPaint:  pianoRoll.setTool (PianoRollView::Tool::paint); return;
                case keys::Action::toolDelete: pianoRoll.setTool (PianoRollView::Tool::erase); return;
                case keys::Action::toolMute:   pianoRoll.setTool (PianoRollView::Tool::mute); return;
                case keys::Action::toolSlice:  pianoRoll.setTool (PianoRollView::Tool::slice); return;
                case keys::Action::toolSelect: pianoRoll.setTool (PianoRollView::Tool::select); return;
                case keys::Action::toolZoom:   pianoRoll.setTool (PianoRollView::Tool::zoom); return;
                default: break;
            }
            pianoRoll.grabKeyboardFocus();
            studio.setMessage ("Opened Piano Roll for: " + chosen.title);
            return;
        }
        if (scope == keys::Scope::arrangement)
        {
            if (arrangementHidden)
                setArrangementShown (1);
            switch (action)
            {
                case keys::Action::duplicate:      arrangement.duplicateSelection(); return;
                case keys::Action::selectAll:      arrangement.selectAllClips(); return;
                case keys::Action::mergeMidiClips: arrangement.mergeMidiSelection(); return;
                case keys::Action::toolDraw:
                case keys::Action::toolPaint:  arrangement.setTool (ArrangementView::Tool::pen); return;
                case keys::Action::toolDelete: arrangement.setTool (ArrangementView::Tool::eraser); return;
                case keys::Action::toolMute:   arrangement.setTool (ArrangementView::Tool::mute); return;
                case keys::Action::toolSlice:  arrangement.setTool (ArrangementView::Tool::razor); return;
                case keys::Action::toolSelect: arrangement.setTool (ArrangementView::Tool::range); return;
                case keys::Action::toolZoom:   arrangement.setTool (ArrangementView::Tool::zoom); return;
                default: break;
            }
            arrangement.grabKeyboardFocus();
            studio.setMessage ("Focused Arrangement for: " + chosen.title);
            return;
        }
        if (scope == keys::Scope::rack)
        {
            showDock (Dock::rack);
            rack.grabKeyboardFocus();
            studio.setMessage ("Opened Instrument Rack for: " + chosen.title);
            return;
        }
        if (scope == keys::Scope::mixer)
        {
            showDock (Dock::mixer);
            mixer.grabKeyboardFocus();
            studio.setMessage ("Opened Mixer for: " + chosen.title);
            return;
        }
        if (scope == keys::Scope::routing)
        {
            showDock (Dock::routing);
            switch (action)
            {
                case keys::Action::routingMaximize: setRoutingMaximized (! routing.isMaximized(), true); return;
                case keys::Action::routingArrange:  routing.arrangeLayout (false); return;
                case keys::Action::routingFitAll:   routing.fitAll(); return;
                case keys::Action::routingCreateVisualGroup: (void) routing.createVisualGroupFromSelection(); return;
                default: break;
            }
            routing.grabKeyboardFocus();
            studio.setMessage ("Opened Routing for: " + chosen.title);
            return;
        }
        if (scope == keys::Scope::browser)
        {
            if (! browserVisible)
                toggleBrowser();
            browser.grabKeyboardFocus();
            studio.setMessage ("Focused Browser for: " + chosen.title);
        }
    }

    void MainComponent::toggleBrowser()
    {
        browserVisible = ! browserVisible;
        browser.setVisible (browserVisible);
        transport.browserButton.setToggleState (browserVisible, juce::dontSendNotification);
        resized();
    }

    void MainComponent::toggleGuides()
    {
        guidesVisible = ! guidesVisible;
        if (guidesVisible && assistantVisible)
        {
            assistantVisible = false;   // one panel at a time on the right
            assistant.setVisible (false);
            transport.assistantButton.setToggleState (false, juce::dontSendNotification);
        }
        guides.setVisible (guidesVisible);
        transport.guidesButton.setToggleState (guidesVisible, juce::dontSendNotification);
        resized();
    }

    void MainComponent::showGuide (const std::string& id)
    {
        if (! guidesVisible)
            toggleGuides();
        guides.openGuide (id);
    }

    void MainComponent::showGuideView (const std::string& view)
    {
        static const std::pair<const char*, Dock> docks[] {
            { "rack", Dock::rack }, { "pianoRoll", Dock::pianoRoll }, { "fretboard", Dock::fretboard }, { "guitar", Dock::fretboard }, { "chords", Dock::chords }, { "starter", Dock::starter }, { "rhythm", Dock::starter }, { "mixer", Dock::mixer },
            { "takes", Dock::takes }, { "audio", Dock::audio }, { "looper", Dock::looper }, { "score", Dock::score }, { "routing", Dock::routing },
            { "master", Dock::master } };
        for (const auto& [name, dock] : docks)
            if (view == name)
            {
                if (arrangementHidden)
                    setArrangementShown (1);
                showDock (dock);
                if (dock == Dock::mixer)
                {
                    mixer.setStageMode (false);
                    mixer.selectChannel (0);
                }
                return;
            }
        if (view == "stage" || view == "frequency")
        {
            if (arrangementHidden)
                setArrangementShown (1);
            showDock (Dock::mixer);
            mixer.setMode (view == "stage" ? MixerView::Mode::stage : MixerView::Mode::frequency);
            return;
        }
        if (view == "arrangement" && arrangementHidden)
            setArrangementShown (1);
    }

    void MainComponent::runGuideAction (const std::string& action)
    {
        const auto colon = action.find (':');
        const auto name = action.substr (0, colon);
        const auto arg = colon == std::string::npos ? std::string {} : action.substr (colon + 1);

        if (name == "addMasterEffect" && dsp::effectTypeFromString (arg).has_value())
        {
            showGuideView ("mixer");
            auto& song = studio.project();
            if (song.mixer.empty())
                return;
            auto& fx = song.mixer.front().effects;
            const auto has = std::find_if (fx.begin(), fx.end(), [&] (const model::Effect& e) { return e.type == arg; });
            if (has != fx.end())
            {
                // Already there: a limiter still has to be the last slot.
                if (arg == "limiter" && std::next (has) != fx.end())
                {
                    studio.checkpoint();
                    std::rotate (has, std::next (has), fx.end());
                    has->bypassed = false;
                    song.changed();
                    studio.changed();
                    studio.setMessage ("Moved the master's limiter to the last slot");
                }
                else if (has->bypassed)
                {
                    studio.checkpoint();
                    has->bypassed = false;
                    studio.changed();
                    studio.setMessage ("Turned the master's " + juce::String (dsp::displayName (*dsp::effectTypeFromString (arg))) + " back on");
                }
                repaint();
                return;
            }
            studio.checkpoint();
            const auto id = song.addEffect (0, arg);
            if (id == model::invalidId)
            {
                studio.setMessage ("The master's effect slots are full");
                repaint();
                return;
            }
            // Keep a limiter last when something else goes in after it.
            if (arg != "limiter")
                if (const auto lim = std::find_if (fx.begin(), fx.end(), [] (const model::Effect& e) { return e.type == "limiter"; });
                    lim != fx.end() && std::next (lim) != fx.end())
                    std::rotate (lim, std::next (lim), fx.end());
            song.changed();
            studio.changed();
            studio.setMessage ("Added " + juce::String (dsp::displayName (*dsp::effectTypeFromString (arg))) + " to the master");
            repaint();
            return;
        }
        if (name == "openLoudness")
        {
            showGuideView ("mixer");
            juce::Component::SafePointer<MixerView> safe (&mixer);
            juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->openMasterLoudness(); });
            return;
        }
        if (name == "openExport")
        {
            exportSong();
            return;
        }
        if (name == "stagePlaceAll")
        {
            showGuideView ("stage");
            studio.checkpoint();
            const auto n = model::stage::placeAll (studio.project());
            studio.changed();
            studio.setMessage (n == 0 ? juce::String ("No channel has a role yet: set one with the mixer strip menu > Role")
                                      : "Placed " + juce::String (n) + (n == 1 ? " channel" : " channels") + " by role (Ctrl+Z undoes it)");
            return;
        }
        if (name == "findClashes")
        {
            showGuideView ("frequency");
            mixer.frequencyView().findClashes();
            return;
        }
        if (name.rfind ("beat", 0) == 0)
        {
            runBeatAction (juce::String (name), juce::String (arg));
            return;
        }
        if (name == "openSynth")
        {
            showGuideView ("rack");
            auto& song = studio.project();
            const auto* chosen = song.findInstrument (studio.selectedInstrument());
            if (chosen == nullptr || chosen->kind != model::InstrumentKind::synth)
            {
                chosen = nullptr;
                for (const auto& i : song.instruments)
                    if (i.kind == model::InstrumentKind::synth)
                    {
                        chosen = &i;
                        break;
                    }
            }
            model::Id id {};
            if (chosen != nullptr)
                id = chosen->id;
            else
            {
                studio.checkpoint();
                id = song.addInstrument ("Synth", model::InstrumentKind::synth);
                studio.changed();
                studio.setMessage (juce::String ("Added ") + instrumentBrand::poly + " to the rack (Ctrl+Z undoes it)");
            }
            studio.selectInstrument (id);
            juce::Component::SafePointer<MainComponent> safe (this);
            juce::MessageManager::callAsync ([safe, id]
            {
                if (safe != nullptr)
                    SynthEditor::open (safe->studio, id, safe->rack);
            });
            return;
        }
        if (name == "showDock")
            showGuideView (arg);
    }

    void MainComponent::runBeatAction (const juce::String& name, const juce::String& arg)
    {
        auto& song = studio.project();
        auto pattern = studio.selectedPattern();
        if (song.findPattern (pattern) == nullptr)
            pattern = song.patterns.empty() ? model::invalidId : song.patterns.front().id;

        if (pattern == model::invalidId && name == "beatBuildSong")
        {
            studio.setMessage ("Make a loop in the rack first");
            return;
        }
        studio.checkpoint();
        if (pattern == model::invalidId)
        {
            pattern = song.addPattern ("Beat");
            studio.selectPattern (pattern);
        }
        juce::String message;
        if (name == "beatStarterKit")
        {
            showGuideView ("rack");
            const auto n = model::beats::addStarterKit (song);
            message = n == 0 ? juce::String ("The rack already has a kick, snare, clap, hats and a bass")
                             : "Added " + juce::String (n) + (n == 1 ? " instrument" : " instruments") + " to the rack";
        }
        else if (name == "beatBackbeat")
        {
            showGuideView ("rack");
            (void) model::beats::addStarterKit (song);
            const auto n = model::beats::placeBackbeat (song, pattern);
            message = n == 0 ? juce::String ("The kick and snare rows already have steps; nothing was changed")
                             : juce::String ("Kick on 1, 3 and the and of 3; snare on 2 and 4");
        }
        else if (name == "beatFillEighths")
        {
            showGuideView ("rack");
            if (model::beats::find (song, model::beats::Part::hat) == model::invalidId)
                (void) model::beats::addStarterKit (song);
            const auto n = model::beats::fillEighths (song, pattern);
            message = n == 0 ? juce::String ("Every eighth of the hat row is already set") : "Set " + juce::String (n) + " hat steps";
        }
        else if (name == "beatFeel")
        {
            showGuideView ("rack");
            if (const auto* feel = model::beats::findFeel (arg.toStdString()))
            {
                const auto n = model::beats::applyFeel (song, pattern, *feel, false);
                message = juce::String (feel->name) + ": swing " + juce::String (juce::roundToInt (feel->swing * 100.0)) + "%, "
                          + juce::String (n) + " drum steps changed";
            }
        }
        else if (name == "beatBassFromKick")
        {
            const auto n = model::beats::bassFromKick (song, pattern);
            if (n == 0)
                message = "Put some kick steps in the pattern first";
            else
            {
                studio.selectInstrument (model::beats::find (song, model::beats::Part::bass));
                showGuideView ("pianoRoll");
                message = "Wrote " + juce::String (n) + " bass notes on the kick";
            }
        }
        else if (name == "beatBuildSong")
        {
            double start = 0.0;
            for (const auto& t : song.tracks)
                for (const auto& c : t.clips)
                    start = std::max (start, c.endBeat());
            if (start > 0.0)
                start = std::ceil (start / song.beatsPerBar() - 1e-9) * song.beatsPerBar();
            const auto built = model::beats::buildSong (song, pattern, start);
            if (built.tracks == 0)
                message = "The pattern is empty: make a loop first";
            else
            {
                showGuideView ("arrangement");
                const auto firstNew = song.tracks[song.tracks.size() - static_cast<size_t> (built.tracks)].id;
                arrangement.showRegion (firstNew, start, built.endBeat);
                message = "Laid the loop out on " + juce::String (built.tracks) + " tracks, "
                          + juce::String (juce::roundToInt ((built.endBeat - start) / song.beatsPerBar())) + " bars"
                          + (start > 0.0 ? " after what was already there" : "");
            }
        }
        studio.changed();
        if (message.isNotEmpty())
            studio.setMessage (message + " (Ctrl+Z undoes it)");
    }

    void MainComponent::toggleAssistant()
    {
        assistantVisible = ! assistantVisible;
        if (assistantVisible && guidesVisible)
        {
            guidesVisible = false;
            guides.setVisible (false);
            transport.guidesButton.setToggleState (false, juce::dontSendNotification);
        }
        assistant.setVisible (assistantVisible);
        transport.assistantButton.setToggleState (assistantVisible, juce::dontSendNotification);
        resized();
        if (assistantVisible)
            assistant.focusPrompt();
    }

    void MainComponent::quickPrompt()
    {
        if (! assistantVisible)
            toggleAssistant();
        else
            assistant.focusPrompt();
    }

    void MainComponent::broadcastLookChange()
    {
        if (auto* lnf = dynamic_cast<StudioLookAndFeel*> (&juce::LookAndFeel::getDefaultLookAndFeel()))
            lnf->applyTokens();

        auto& desktop = juce::Desktop::getInstance();
        auto* mainTop = getTopLevelComponent();
        for (int i = 0; i < desktop.getNumComponents(); ++i)
        {
            auto* comp = desktop.getComponent (i);
            if (comp == nullptr)
                continue;
            // UI-06: Third-party plugin windows update host frame ONLY (never forcing third-party editor paint).
            if (dynamic_cast<PluginWindow*> (comp) != nullptr)
                continue;
            if (auto* win = dynamic_cast<juce::DocumentWindow*> (comp))
                win->setBackgroundColour (comp == mainTop ? colour::canvas : colour::panel);
            comp->sendLookAndFeelChange();
            comp->repaint();
        }
        // Host frame ONLY for open third-party plugin editors (safe during close / rapid switches).
        refreshPluginWindowHostFrames();
        sendLookAndFeelChange();
        repaint();
        menuItemsChanged();
    }

    void MainComponent::setLook (const juce::String& id, bool remember)
    {
        if (themeManager != nullptr)
        {
            const auto res = themeManager->applyConfirmedLook (id.toStdString(), remember);
            if (res.ok)
                return;
        }
        applyLook (id);
        if (appSettings != nullptr && remember)
        {
            appSettings->setValue ("look", currentLook().id);
            appSettings->saveIfNeeded();
        }
        broadcastLookChange();
    }

    bool MainComponent::setCustomLookFrom (const juce::String& name, const juce::String& codes, bool remember)
    {
        const auto input = model::palette::parsePalette (codes.toStdString());
        if (! input)
            return false;
        const auto result = model::palette::derive (*input);
        if (! result.passes())
            return false;
        if (remember && themeManager != nullptr)
        {
            model::theme::ThemeDocument doc;
            doc.id = model::theme::generateUserThemeId();
            doc.revision = 1;
            doc.name = name.trim().isNotEmpty() ? name.trim().toStdString() : "My Look";
            doc.description = "Created with Make Your Own";
            doc.dark = result.dark;
            doc.colours = result.colours;
            return themeManager->saveUserTheme (doc, {}, true, ThemeManager::Origin::user).ok;
        }
        std::map<juce::String, juce::Colour> colours;
        for (const auto& [token, value] : result.colours)
            colours[juce::String (token)] = juce::Colour (value);
        setCustomLook (name, result.dark, colours);
        if (remember && appSettings != nullptr)
        {
            appSettings->setValue ("customLook", name.trim() + "\n" + codes.trim());
            appSettings->saveIfNeeded();
        }
        return true;
    }

    void MainComponent::showLooksWindow (juce::Component&)
    {
        // Standalone Looks popover retired (ADR-0195): route every entry point to Setup -> Appearance -> Theme Manager.
        showSetup (SetupWindow::Page::appearance);
    }

    void MainComponent::showLookMenu()
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Look");
        std::vector<std::string> ids;
        const auto activeId = themeManager != nullptr ? themeManager->snapshot().activeId : currentLook().id.toStdString();
        for (const auto& look : looks())
        {
            juce::Image swatch (juce::Image::ARGB, 36, 18, true);
            {
                juce::Graphics g (swatch);
                const auto get = [&look] (const char* key) { return look.colours.at (key); };
                g.setColour (get ("canvas"));
                g.fillRoundedRectangle (0.5f, 0.5f, 35.0f, 17.0f, 5.0f);
                g.setColour (get ("text"));
                g.fillEllipse (6.0f, 5.0f, 8.0f, 8.0f);
                g.setColour (get ("accent"));
                g.fillEllipse (17.0f, 5.0f, 8.0f, 8.0f);
                g.setColour (get ("line"));
                g.drawRoundedRectangle (0.5f, 0.5f, 35.0f, 17.0f, 5.0f, 1.0f);
            }
            auto image = std::make_unique<juce::DrawableImage>();
            image->setImage (swatch);

            ids.push_back (look.id.toStdString());
            juce::PopupMenu::Item item (look.name + (look.mood.isNotEmpty() ? ("   " + look.mood) : ""));
            item.itemID = static_cast<int> (ids.size());
            item.isTicked = (look.id.toStdString() == activeId);
            item.image = std::move (image);
            menu.addItem (std::move (item));
        }
        menu.addSeparator();
        const int managerItemId = static_cast<int> (ids.size()) + 1;
        menu.addItem (managerItemId, "Theme Manager...");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&transport.lookButton),
                            [safe = juce::Component::SafePointer<MainComponent> (this), ids = std::move (ids), managerItemId] (int result)
                            {
                                if (safe == nullptr || result <= 0)
                                    return;
                                if (result == managerItemId)
                                {
                                    safe->showSetup (SetupWindow::Page::appearance);
                                    return;
                                }
                                const auto idx = static_cast<size_t> (result - 1);
                                if (idx < ids.size())
                                    safe->setLook (juce::String::fromUTF8 (ids[idx].c_str()));
                            });
    }

    void MainComponent::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);

        // Status bar
        auto status = getLocalBounds().removeFromBottom (size::statusBarHeight);
        g.setColour (colour::raised);
        g.fillRect (status);
        g.setColour (colour::hairline);
        g.fillRect (status.removeFromTop (1));
        status = status.reduced (space::md, 0);

        const auto deviceOk = studio.engine().deviceStatus().isOpen;
        g.setColour (deviceOk ? colour::success : colour::warning);
        g.fillEllipse (status.removeFromLeft (8).withSizeKeepingCentre (7, 7).toFloat());
        status.removeFromLeft (space::sm);
        g.setFont (font (type::caption));
        g.setColour (colour::textDim);
        const auto deviceText = studio.statusText();
        const auto deviceWidth = static_cast<int> (juce::GlyphArrangement::getStringWidth (font (type::caption), deviceText)) + 20;
        g.drawText (deviceText, status.removeFromLeft (deviceWidth), juce::Justification::centredLeft, true);

        g.setColour (colour::textFaint);
        juce::String hints;
        if (studio.keyLayout() == keys::Layout::fl)
            hints << (studio.patternMode() ? "PATTERN mode" : "SONG mode") << "   L pattern/song   Space play   R record   F4 next empty pattern   F5 arrangement   "
                  << "F6 rack   F7 piano roll   F8 plugin picker   F9 mixer   Ctrl+T typing keyboard   Ctrl+Z undo";
        else
            hints = "Space play   R record   L loop   M click   F6 rack   F7 piano roll   F8 takes   F9 mixer   F5 audio   F4 looper   F3 score   F2 routing   Ctrl+Shift+Space co-producer   Ctrl+Z undo";
        const auto hintWidth = static_cast<int> (juce::GlyphArrangement::getStringWidth (font (type::caption), hints)) + 8;
        if (status.getWidth() > hintWidth + 200)
            g.drawText (hints, status.removeFromRight (hintWidth), juce::Justification::centredRight, true);

        g.setColour (colour::text);
        g.drawText (studio.lastMessage(), status, juce::Justification::centredLeft, true);
    }

    class MainComponent::SafeRecoveryBanner final : public juce::Component
    {
    public:
        SafeRecoveryBanner (std::function<void()> openQuarantine, std::function<void()> enablePlugins)
            : onQuarantine (std::move (openQuarantine)), onEnable (std::move (enablePlugins))
        {
            addAndMakeVisible (quarantineBtn);
            addAndMakeVisible (enableBtn);
            quarantineBtn.onClick = [this] { if (onQuarantine) onQuarantine(); };
            enableBtn.onClick = [this] { if (onEnable) onEnable(); };
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::warning.withAlpha (0.16f));
            g.setColour (colour::warning);
            g.fillRect (0, getHeight() - 1, getWidth(), 1);
            auto text = getLocalBounds().reduced (space::md, 0).withTrimmedRight (370);
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::medium));
            g.drawText ("Safe Recovery Mode: third-party plugins are bypassed (built-in Mr effects active; saved settings preserved).",
                        text, juce::Justification::centredLeft, true);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (space::md, 4);
            enableBtn.setBounds (r.removeFromRight (172));
            r.removeFromRight (space::sm);
            quarantineBtn.setBounds (r.removeFromRight (176));
        }

    private:
        std::function<void()> onQuarantine, onEnable;
        juce::TextButton quarantineBtn { "Open Quarantine Manager" };
        juce::TextButton enableBtn { "Enable third-party plugins" };
    };

    void MainComponent::resized()
    {
        auto r = getLocalBounds();
        if (menuBar != nullptr)
            menuBar->setBounds (r.removeFromTop (menuBarHeight));
        transport.setBounds (r.removeFromTop (size::transportHeight));
        if (safeRecoveryBanner != nullptr && safeRecoveryBanner->isVisible())
            safeRecoveryBanner->setBounds (r.removeFromTop (34));
        r.removeFromBottom (size::statusBarHeight);
        if (pluginPicker.isVisible())
            pluginPicker.setBounds (getLocalBounds());
        if (commandPalette.isVisible())
            commandPalette.setBounds (getLocalBounds());
        if (browserVisible)
            browser.setBounds (r.removeFromLeft (size::browserWidth));
        if (assistantVisible)
            assistant.setBounds (r.removeFromRight (juce::jmin (assistantWidth, r.getWidth() / 3)));
        else if (guidesVisible)
            guides.setBounds (r.removeFromRight (juce::jmin (assistantWidth, r.getWidth() / 3)));

        // F5 hides the arrangement (the dock fills the room); Enter gives it the full height (ADR-0064).
        arrangement.setVisible (! arrangementHidden);
        splitBar.setVisible (! arrangementHidden && ! arrangementFull);
        dockHolder.setVisible (! arrangementFull);
        if (arrangementHidden)
            dockHolder.setBounds (r);
        else if (arrangementFull)
            arrangement.setBounds (r);
        else
        {
            juce::Component* parts[] { &arrangement, &splitBar, &dockHolder };
            splitLayout.layOutComponents (parts, 3, r.getX(), r.getY(), r.getWidth(), r.getHeight(), true, true);
        }
    }

    bool MainComponent::keyPressed (const juce::KeyPress& key)
    {
        if (studio.typingKey (key))   // the typing keyboard plays in every view (ADR-0072)
            return true;
        const auto cmd = juce::ModifierKeys::commandModifier;
        if (key.getModifiers() == juce::ModifierKeys (cmd) && key.getKeyCode() >= '1' && key.getKeyCode() <= '9')
        {
            studio.goToMarker (key.getKeyCode() - '1');
            return true;
        }
        if (const auto action = studio.keyAction (keys::Scope::global, key))
        {
            runAction (*action);
            return true;
        }
        if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
            return arrangement.deleteSelection();
        return false;
    }

    void MainComponent::runAction (keys::Action action)
    {
        using A = keys::Action;
        switch (action)
        {
            case A::play:                studio.togglePlay(); break;
            case A::record:              studio.toggleRecord(); break;
            case A::songPatternMode:     studio.toggleSongPatternMode(); break;
            case A::loop:                studio.toggleLoop(); break;
            case A::metronome:           studio.toggleMetronome(); break;
            case A::goToStart:           studio.setPlayhead (0.0); break;
            case A::previousMarker:      studio.goToPreviousMarker(); break;
            case A::nextMarker:          studio.goToNextMarker(); break;
            case A::loopIn:              studio.setLoopInAtPlayhead(); break;
            case A::loopOut:             studio.setLoopOutAtPlayhead(); break;
            case A::panic:               perform (cmdPanic); break;
            case A::newSong:             newSong(); break;
            case A::open:                openSong(); break;
            case A::save:                saveSong (false); break;
            case A::saveAs:              saveSong (true); break;
            case A::saveNewVersion:      saveNewVersion(); break;
            case A::exportDialog:        exportSong(); break;
            case A::exportWav:           exportSong (1); break;
            case A::exportMp3:           exportSong (4); break;
            case A::importMidi:          importMidi(); break;
            case A::importAudio:         importAudio(); break;
            case A::undo:
            case A::undoStep:            studio.undo(); break;
            case A::redo:                studio.redo(); break;
            case A::setup:               perform (cmdSetupAudio); break;
            case A::quit:                perform (cmdQuit); break;
            case A::nextPattern:         studio.selectNeighbourPattern (1); break;
            case A::previousPattern:     studio.selectNeighbourPattern (-1); break;
            case A::nextEmptyPattern:    nextEmptyPattern(); break;
            case A::toggleArrangement:   setArrangementShown (arrangementHidden || arrangementFull ? 1 : 0); break;
            case A::maximiseArrangement: setArrangementShown (arrangementFull ? 1 : 2); break;
            case A::cycleDock:           showDock (static_cast<Dock> ((static_cast<int> (currentDock) + 1) % dockCount)); break;
            case A::pluginPicker:        pluginPicker.open(); break;
            case A::browserSearch:       searchBrowser(); break;
            case A::browser:             toggleBrowser(); break;
            case A::rack:                showDock (Dock::rack); break;
            case A::pianoRoll:           showDock (Dock::pianoRoll); break;
            case A::mixer:               showDock (Dock::mixer); break;
            case A::takes:               showDock (Dock::takes); break;
            case A::audioEditor:         showDock (Dock::audio); break;
            case A::looper:              showDock (Dock::looper); looper.grabKeyboardFocus(); break;
            case A::score:               showDock (Dock::score); break;
            case A::routing:             showDock (Dock::routing); break;
            case A::coProducer:          quickPrompt(); break;
            case A::commandPalette:      openCommandPalette(); break;
            case A::addMarker:           studio.addMarker (studio.playhead()); break;
            case A::addAudioTrack:       perform (cmdAddAudioTrack); break;
            case A::addMidiTrack:        perform (cmdAddMidiTrack); break;
            case A::typingKeyboard:      studio.setTypingKeyboard (! studio.typingKeyboard()); break;   // every view (ADR-0072)
            case A::stepEdit:
                showDock (Dock::pianoRoll);
                pianoRoll.toggleStepRecord();
                break;
            case A::pickerPanel:         arrangement.togglePicker(); break;
            default: break;   // view keys (tools, duplicate, quantize) are answered by the views
        }
    }

    juce::String MainComponent::keyText (keys::Action action) const
    {
        return keys::keyFor (studio.keyLayout(), keys::Scope::global, action);
    }

    void MainComponent::setArrangementShown (int how)
    {
        arrangementHidden = how == 0;
        arrangementFull = how == 2;
        studio.setMessage (arrangementHidden ? "Arrangement hidden (" + keyText (keys::Action::toggleArrangement) + " shows it)"
                           : arrangementFull ? juce::String ("Arrangement at full height")
                                             : juce::String());
        resized();
    }

    void MainComponent::nextEmptyPattern()
    {
        const auto count = studio.project().patterns.size();
        const auto id = studio.selectNextEmptyPattern();
        showDock (Dock::rack);
        const auto* pattern = studio.project().findPattern (id);
        if (pattern == nullptr)
            return;
        const bool added = studio.project().patterns.size() != count;

        // FL asks for the new pattern's name; Escape keeps the name it has.
        auto* box = new juce::AlertWindow ("Next empty pattern", "Name the pattern", juce::MessageBoxIconType::NoIcon, this);
        box->addTextEditor ("name", juce::String::fromUTF8 (pattern->name.c_str()));
        box->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        box->addButton ("Keep name", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        box->enterModalState (true, juce::ModalCallbackFunction::create ([this, box, id, added] (int result)
        {
            const auto name = box->getTextEditorContents ("name").trim();
            auto* p = studio.project().findPattern (id);
            if (result != 1 || p == nullptr || name.isEmpty() || name.toStdString() == p->name)
                return;
            if (! added)
                studio.checkpoint();   // a new pattern's name belongs to the step that added it
            p->name = name.toStdString();
            studio.changed();
        }), true);
    }

    juce::PopupMenu MainComponent::historyMenu()
    {
        // FL's undo history (ADR-0075): newest first; steps after the current one are undone.
        const auto h = studio.history();
        juce::PopupMenu list;
        for (int i = h.names.size() - 1; i >= 0; --i)
            list.addItem (item (cmdHistoryBase + i, h.names[i] + (i > h.current ? "  (undone)" : ""), {}, true, i == h.current));
        return list;
    }

    void MainComponent::saveZipped()
    {
        const auto folder = studio.file().existsAsFile() ? studio.file().getParentDirectory() : studio.folders().songs;
        folder.createDirectory();
        const auto name = studio.file().existsAsFile() ? studio.file().getFileNameWithoutExtension()
                                                        : juce::File::createLegalFileName (studio.songTitle());
        chooser = std::make_unique<juce::FileChooser> ("Save zipped with samples", folder.getChildFile (name + zippedProjectExtension),
                                                       juce::String ("*") + zippedProjectExtension);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this] (const juce::FileChooser& fc)
                              {
                                  const auto file = fc.getResult();
                                  if (file == juce::File())
                                      return;
                                  ZipReport report;
                                  if (const auto r = studio.saveZipped (file, report); r.failed())
                                  {
                                      juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Could not save the zip",
                                                                              juce::String::fromUTF8 (r.message().c_str()));
                                      return;
                                  }
                                  if (! report.missing.empty())
                                  {
                                      juce::String list;
                                      for (size_t i = 0; i < report.missing.size() && i < 8; ++i)
                                          list << "\n" << juce::String::fromUTF8 (report.missing[i].c_str());
                                      if (report.missing.size() > 8)
                                          list << "\n...and " << static_cast<int> (report.missing.size() - 8) << " more";
                                      juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Some files were not found",
                                          "The zip was saved, but these files the song uses could not be read, so they are not in it:" + list);
                                  }
                              });
    }

    namespace
    {
        /** Compact themed Compatibility Report view for DAWproject export/import (F10, ADR-0160). */
        class DawProjectReportView final : public juce::Component
        {
        public:
            DawProjectReportView (const dawproject::CompatibilityReport& rep,
                                  const juce::String& fileLabel,
                                  bool askReplace,
                                  std::function<void (bool confirmed)> onDone)
                : report (rep), fileTitle (fileLabel), confirmReplace (askReplace), callback (std::move (onDone))
            {
                setOpaque (true);
                body.setMultiLine (true);
                body.setReadOnly (true);
                body.setScrollbarsShown (true);
                body.setFont (ui::monoFont (11.5f));
                body.setText (report.toText(), false);
                addAndMakeVisible (body);

                if (confirmReplace)
                {
                    primaryBtn.setButtonText ("Replace current song");
                    primaryBtn.onClick = [this] { if (callback) callback (true); };
                    cancelBtn.setButtonText ("Cancel");
                    cancelBtn.onClick = [this] { if (callback) callback (false); };
                    addAndMakeVisible (primaryBtn);
                    addAndMakeVisible (cancelBtn);
                }
                else
                {
                    primaryBtn.setButtonText ("Close");
                    primaryBtn.onClick = [this] { if (callback) callback (true); };
                    addAndMakeVisible (primaryBtn);
                }
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (ui::colour::panel);
                auto top = getLocalBounds().removeFromTop (52);
                g.setColour (ui::colour::raised);
                g.fillRect (top);
                g.setColour (ui::colour::hairline);
                g.drawHorizontalLine (top.getBottom() - 1, 0.0f, static_cast<float> (getWidth()));

                g.setColour (ui::colour::text);
                g.setFont (ui::font (14.0f, ui::Weight::semibold));
                g.drawText (report.isImport ? "DAWproject Import - Compatibility Report"
                                            : "DAWproject Export - Compatibility Report",
                            top.reduced (14, 6).removeFromTop (20), juce::Justification::centredLeft, true);

                g.setColour (ui::colour::textDim);
                g.setFont (ui::font (11.0f));
                const juce::String sub = fileTitle + "  |  "
                    + juce::String (report.tracksMapped) + " tracks, "
                    + juce::String (report.audioClipsMapped) + " audio clips, "
                    + juce::String (report.midiClipsMapped) + " MIDI clips, "
                    + juce::String (static_cast<int> (report.unsupportedFields.size())) + " unsupported";
                g.drawText (sub, top.reduced (14, 6).removeFromBottom (18), juce::Justification::centredLeft, true);

                if (confirmReplace)
                {
                    auto footer = getLocalBounds().removeFromBottom (46);
                    g.setColour (ui::colour::textDim);
                    g.setFont (ui::font (11.0f));
                    g.drawText ("Replacing the current song preserves all original files on disk and can be undone.",
                                footer.reduced (14, 0).withTrimmedRight (260), juce::Justification::centredLeft, true);
                }
            }

            void resized() override
            {
                auto r = getLocalBounds();
                r.removeFromTop (52);
                auto footer = r.removeFromBottom (46).reduced (14, 10);
                if (confirmReplace)
                {
                    primaryBtn.setBounds (footer.removeFromRight (164));
                    footer.removeFromRight (8);
                    cancelBtn.setBounds (footer.removeFromRight (80));
                }
                else
                {
                    primaryBtn.setBounds (footer.removeFromRight (86));
                }
                body.setBounds (r.reduced (14, 10));
            }

        private:
            dawproject::CompatibilityReport report;
            juce::String fileTitle;
            bool confirmReplace = false;
            std::function<void (bool)> callback;
            juce::TextEditor body;
            juce::TextButton primaryBtn, cancelBtn;
        };
    }

    void MainComponent::exportDawProjectFile()
    {
        const auto folder = studio.file().existsAsFile() ? studio.file().getParentDirectory() : studio.folders().songs;
        folder.createDirectory();
        const auto name = studio.file().existsAsFile() ? studio.file().getFileNameWithoutExtension()
                                                       : juce::File::createLegalFileName (studio.songTitle());
        chooser = std::make_unique<juce::FileChooser> ("Export DAWproject (.dawproject)",
                                                       stampedExportFile (folder, withoutExportStamp (name), dawproject::fileExtension, juce::Time::getCurrentTime()),
                                                       juce::String ("*") + dawproject::fileExtension);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safe = juce::Component::SafePointer<MainComponent> (this)] (const juce::FileChooser& fc)
                              {
                                  if (safe == nullptr)
                                      return;
                                  const auto chosen = fc.getResult();
                                  if (chosen == juce::File())
                                      return;
                                  const auto file = stampedExportChoice (chosen, dawproject::fileExtension, juce::Time::getCurrentTime());

                                  auto runExport = [safe, file] (bool renderFallbacks)
                                  {
                                      if (safe == nullptr)
                                          return;
                                      dawproject::ExportOptions opts;
                                      opts.renderUnsupportedFallbacks = renderFallbacks;
                                      dawproject::CompatibilityReport report;
                                      const auto r = dawproject::exportDawProject (safe->studio.project(), file, report, opts);
                                      if (r.failed())
                                      {
                                          juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                                                  "DAWproject export failed",
                                                                                  juce::String::fromUTF8 (r.message().c_str()));
                                          return;
                                      }
                                      safe->studio.setMessage ("Exported DAWproject: " + file.getFileName());
                                      juce::DialogWindow::LaunchOptions d;
                                      d.dialogTitle = "DAWproject Export Report";
                                      d.dialogBackgroundColour = ui::colour::panel;
                                      d.useNativeTitleBar = true;
                                      d.resizable = true;
                                      auto* content = new DawProjectReportView (report, file.getFileName(), false,
                                                                                [] (bool)
                                                                                {
                                                                                    if (auto* top = juce::TopLevelWindow::getActiveTopLevelWindow())
                                                                                        if (auto* dw = dynamic_cast<juce::DialogWindow*> (top))
                                                                                            dw->exitModalState (0);
                                                                                });
                                      content->setSize (580, 380);
                                      d.content.setOwned (content);
                                      d.launchAsync();
                                  };

                                  if (dawproject::hasUnsupportedDevices (safe->studio.project()))
                                  {
                                      auto* box = new juce::AlertWindow (
                                          "Unsupported inserts or devices detected",
                                          "This song uses inserts or built-in devices that cannot transfer natively via DAWproject XML.\n"
                                          "Would you like to include muted 24-bit WAV fallback stems for those tracks?",
                                          juce::MessageBoxIconType::QuestionIcon, safe.getComponent());
                                      box->addButton ("Export with rendered fallbacks", 2);
                                      box->addButton ("Export editable XML/media only", 1);
                                      box->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                                      box->enterModalState (true, juce::ModalCallbackFunction::create (
                                                                      [runExport] (int choice)
                                                                      {
                                                                          if (choice == 1) runExport (false);
                                                                          else if (choice == 2) runExport (true);
                                                                      }),
                                                            true);
                                  }
                                  else
                                  {
                                      runExport (false);
                                  }
                              });
    }

    void MainComponent::importDawProjectFile()
    {
        const auto folder = studio.file().existsAsFile() ? studio.file().getParentDirectory() : studio.folders().songs;
        chooser = std::make_unique<juce::FileChooser> ("Import DAWproject (.dawproject)", folder,
                                                       juce::String ("*") + dawproject::fileExtension);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe = juce::Component::SafePointer<MainComponent> (this)] (const juce::FileChooser& fc)
                              {
                                  if (safe == nullptr)
                                      return;
                                  const auto file = fc.getResult();
                                  if (file == juce::File())
                                      return;

                                  const auto extractDir = file.getParentDirectory()
                                      .getChildFile (juce::File::createLegalFileName (file.getFileNameWithoutExtension()) + " (DAWproject Media)");
                                  auto imported = std::make_shared<model::Project>();
                                  dawproject::CompatibilityReport report;
                                  const auto r = dawproject::importDawProject (file, extractDir, *imported, report);
                                  if (r.failed())
                                  {
                                      juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                                              "DAWproject import failed",
                                                                              juce::String::fromUTF8 (r.message().c_str()));
                                      return;
                                  }

                                  juce::DialogWindow::LaunchOptions d;
                                  d.dialogTitle = "Import DAWproject - Review & Confirm";
                                  d.dialogBackgroundColour = ui::colour::panel;
                                  d.useNativeTitleBar = true;
                                  d.resizable = true;
                                  auto* content = new DawProjectReportView (
                                      report, file.getFileName(), true,
                                      [safe, imported, file, extractDir] (bool confirmed)
                                      {
                                          if (auto* top = juce::TopLevelWindow::getActiveTopLevelWindow())
                                              if (auto* dw = dynamic_cast<juce::DialogWindow*> (top))
                                                  dw->exitModalState (confirmed ? 1 : 0);
                                          if (safe == nullptr)
                                              return;
                                          if (confirmed)
                                          {
                                              safe->studio.checkpoint();
                                              safe->studio.project() = std::move (*imported);
                                              safe->studio.changed();
                                              safe->studio.setMessage ("Imported DAWproject: " + file.getFileName());
                                          }
                                          else
                                          {
                                              (void) extractDir.deleteRecursively();
                                              safe->studio.setMessage ("DAWproject import cancelled. Current song kept unchanged.");
                                          }
                                      });
                                  content->setSize (620, 420);
                                  d.content.setOwned (content);
                                  d.launchAsync();
                              });
    }

    void MainComponent::openPlayableInstrument (model::Id instrumentId)
    {
        juce::DialogWindow::LaunchOptions d;
        d.dialogTitle = juce::String (instrumentBrand::sampler) + " & Auto-Sampler";
        d.dialogBackgroundColour = ui::colour::panel;
        d.useNativeTitleBar = true;
        d.resizable = true;
        auto* view = new PlayableInstrumentView (studio, instrumentId);
        view->setSize (PlayableInstrumentView::defaultWidth, PlayableInstrumentView::defaultHeight);
        d.content.setOwned (view);
        d.launchAsync();
    }

    void MainComponent::openPluckedStringEditor (model::Id instrumentId)
    {
        juce::DialogWindow::LaunchOptions d;
        d.dialogTitle = instrumentBrand::pluck;
        d.dialogBackgroundColour = ui::colour::panel;
        d.useNativeTitleBar = true;
        d.resizable = false;
        auto* view = new PluckedStringEditor (studio, instrumentId);
        view->onOpenFretboard = [safe = juce::Component::SafePointer<MainComponent> (this)]
        {
            if (safe != nullptr)
                safe->showDock (Dock::fretboard);
        };
        view->setSize (PluckedStringEditor::defaultWidth, PluckedStringEditor::defaultHeight);
        d.content.setOwned (view);
        d.launchAsync();
    }

    void MainComponent::openMrInstrumentEditor (model::Id instrumentId)
    {
        const auto* inst = studio.project().findInstrument (instrumentId);
        const auto* def = (inst != nullptr && inst->mrInstrument)
                              ? model::instruments::findLeadByFamily (inst->mrInstrument->familyId) : nullptr;
        juce::DialogWindow::LaunchOptions d;
        d.dialogTitle = def != nullptr ? juce::String (def->displayName)
                                       : (inst != nullptr ? juce::String::fromUTF8 (inst->name.c_str()) : juce::String (instrumentBrand::collection));
        d.dialogBackgroundColour = ui::colour::panel;
        d.useNativeTitleBar = true;
        d.resizable = true;
        auto* view = new MrInstrumentEditor (studio, instrumentId);
        view->onOpenFretboard = [safe = juce::Component::SafePointer<MainComponent> (this)]
        {
            if (safe != nullptr)
                safe->showDock (Dock::fretboard);
        };
        view->setSize (MrInstrumentEditor::defaultWidth, MrInstrumentEditor::defaultHeight);
        d.content.setOwned (view);
        d.launchAsync();
    }

    void MainComponent::saveTemplate()
    {
        auto* box = new juce::AlertWindow ("Save as template",
                                           "New song will offer it under Start from. The song info is left out, so each new song fills its own.",
                                           juce::MessageBoxIconType::NoIcon, this);
        box->addTextEditor ("name", studio.songTitle());
        box->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        box->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        box->enterModalState (true, juce::ModalCallbackFunction::create ([this, box] (int result)
        {
            if (result != 1)
                return;
            const auto name = box->getTextEditorContents ("name").trim();
            const auto target = studio.templatesFolder().getChildFile (juce::File::createLegalFileName (name) + songFileExtension);
            auto save = [this, name]
            {
                if (const auto r = studio.saveAsTemplate (name); r.failed())
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Could not save the template",
                                                            juce::String::fromUTF8 (r.message().c_str()));
            };
            if (name.isNotEmpty() && target.existsAsFile())
            {
                auto options = juce::MessageBoxOptions::makeOptionsOkCancel (juce::MessageBoxIconType::QuestionIcon, "Replace the template?",
                                                                            "A template named \"" + name + "\" already exists.", "Replace", "Cancel", this);
                juce::AlertWindow::showAsync (options, [save] (int r) { if (r == 1) save(); });
                return;
            }
            save();
        }), true);
    }

    void MainComponent::saveNewVersion()
    {
        if (! studio.file().existsAsFile())
        {
            saveSong (true);   // nothing to number yet: the first save picks the name
            return;
        }
        const auto next = nextVersionFile (studio.file());
        if (const auto result = studio.saveTo (next); result.failed())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Could not save",
                                                    juce::String::fromUTF8 (result.message().c_str()));
        else
            studio.setMessage ("Saved as a new version: " + next.getFileName());
    }

    void MainComponent::projectChanged()
    {
        syncVideoPlayer();
        rememberRecent();
        menuItemsChanged();
        closePluginEditorsExcept (studio.player().plugins());
        repaint (getLocalBounds().removeFromBottom (size::statusBarHeight));
        if (auto* window = findParentComponentOfClass<juce::DocumentWindow>())
            window->setName (buildinfo::windowTitle (studio.songTitle(), studio.isDirty(), applog::currentBuildInfo()));
    }

    void MainComponent::transportChanged()
    {
        repaint (getLocalBounds().removeFromBottom (size::statusBarHeight));
    }

    void MainComponent::pluginsChanged()
    {
        const bool safe = studio.isSafeModeThirdParty();
        if (safe && safeRecoveryBanner == nullptr)
        {
            safeRecoveryBanner = std::make_unique<SafeRecoveryBanner> (
                [this] { showSetupThirdPartyTab (3); },
                [this] { studio.setSafeModeThirdParty (false); });
            addAndMakeVisible (*safeRecoveryBanner);
            resized();
        }
        else if (safeRecoveryBanner != nullptr && safeRecoveryBanner->isVisible() != safe)
        {
            safeRecoveryBanner->setVisible (safe);
            resized();
        }
    }

    void MainComponent::beforePluginsUnload()
    {
        closeAllPluginEditors();
    }

    void MainComponent::timerCallback()
    {
        repaint (getLocalBounds().removeFromBottom (size::statusBarHeight));
    }

    // Files --------------------------------------------------------------------------------
    void MainComponent::startSession()
    {
        studio.enableAutosave();
        const auto crashedLoad = studio.checkPendingCrashMarker();
        const bool scanAtStart = appSettings == nullptr || appSettings->getBoolValue (setup::key::scanPluginsOnStartup, true);
        if (scanAtStart)
            studio.scanPlugins();   // new and changed plugins only; the cache covers the rest

        if (crashedLoad)
        {
            auto msg = "Mr Music Studio closed unexpectedly while \"" + crashedLoad->name + "\" was in "
                     + crashedLoad->stage + (crashedLoad->song.isNotEmpty() ? " (" + crashedLoad->song + ")" : juce::String()) + ".\n\n"
                     + "That plugin has been quarantined so it will not crash your session again. "
                       "All saved song slots and settings remain preserved.";
            auto options = juce::MessageBoxOptions::makeOptionsOkCancel (
                juce::MessageBoxIconType::WarningIcon, "Plugin quarantined after crash", msg,
                "Open Quarantine Manager", "Continue", this);
            juce::AlertWindow::showAsync (options, [this] (int r)
            {
                if (r == 1)
                    showSetupThirdPartyTab (3);
                offerRecovery (true);
            });
            return;
        }
        offerRecovery (false);
    }

    void MainComponent::offerRecovery (bool crashFromPlugin)
    {
        const auto sessions = studio.recoverableSessions();
        if (sessions.empty())
            return;

        const auto& e = sessions.front();
        const auto name = e.original == juce::File() ? juce::String ("a new song") : "\"" + e.original.getFileNameWithoutExtension() + "\"";
        auto text = "Mr Music Studio closed unexpectedly while " + name + " had unsaved changes.\n\n"
                  + "The last autosave is from " + e.savedAt.formatted ("%d %b %Y, %H:%M") + ".";
        if (crashFromPlugin)
            text << "\n\nYou can recover in Safe Mode (without third-party plugins) while preserving all plugin slots and settings.";
        if (sessions.size() > 1)
            text << "\n\n" << static_cast<int> (sessions.size() - 1) << " older autosave(s) will be offered if you discard this one.";

        // Escape or closing the box means "Later": nothing is deleted without an explicit Discard.
        auto options = juce::MessageBoxOptions::makeOptionsYesNoCancel (
            juce::MessageBoxIconType::NoIcon, "Recover unsaved work?", text,
            crashFromPlugin ? "Recover (Safe Mode)" : "Recover",
            crashFromPlugin ? "Recover normally" : "Discard",
            "Later", this);
        juce::AlertWindow::showAsync (options, [this, e, crashFromPlugin] (int result)
        {
            if (result == 1 || (crashFromPlugin && result == 2))
            {
                const bool safeMode = crashFromPlugin && result == 1;
                closeAllPluginEditors();
                EffectEditor::closeAll();
                drummerWindow::closeAll();
                if (const auto r = studio.recover (e, safeMode); r.failed())
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Could not recover",
                                                            juce::String::fromUTF8 (r.message().c_str()));
                // Any older autosaves wait for the next start: one song per window.
            }
            else if (! crashFromPlugin && result == 2)
            {
                studio.discardRecovered (e);
                offerRecovery (false);
            }
        });
    }

    void MainComponent::confirmDiscard (std::function<void (bool)> then)
    {
        studio.syncPluginStates();   // a plugin tweak alone is an unsaved change too
        if (! studio.isDirty())
        {
            then (true);
            return;
        }
        auto options = juce::MessageBoxOptions::makeOptionsYesNoCancel (juce::MessageBoxIconType::QuestionIcon, "Save changes?",
                                                                         "\"" + studio.songTitle() + "\" has unsaved changes.",
                                                                         "Save", "Don't save", "Cancel", this);
        juce::AlertWindow::showAsync (options, [this, then] (int result)
        {
            if (result == 1)
                saveSong (false, then);
            else
                then (result == 2);
        });
    }

    void MainComponent::newSong()
    {
        confirmDiscard ([this] (bool ok)
        {
            if (! ok)
                return;
            // The song info form chooses empty or demo, and only clears the project when confirmed (ADR-0058).
            SongInfoDialog::show (studio, appSettings.get(), SongInfoDialog::Mode::newSong, [this] { closeAllPluginEditors(); EffectEditor::closeAll(); drummerWindow::closeAll(); });
        });
    }

    void MainComponent::openSong (bool safeWithoutThirdParty)
    {
        confirmDiscard ([this, safeWithoutThirdParty] (bool ok)
        {
            if (! ok)
                return;
            const auto songs = studio.folders().songs;
            chooser = std::make_unique<juce::FileChooser> (
                safeWithoutThirdParty ? "Open a song without third-party plugins" : "Open a song",
                songs.isDirectory() ? songs : studio.userLibraryFolder(),
                juce::String ("*") + songFileExtension + ";*" + zippedProjectExtension);
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [this, safeWithoutThirdParty] (const juce::FileChooser& fc)
                                  {
                                      const auto file = fc.getResult();
                                      if (file == juce::File())
                                          return;
                                      closeAllPluginEditors();
                                      EffectEditor::closeAll();
                                      drummerWindow::closeAll();
                                      if (const auto result = studio.openFrom (file, safeWithoutThirdParty); result.failed())
                                          juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Could not open the song",
                                                                                  juce::String::fromUTF8 (result.message().c_str()));
                                  });
        });
    }

    // Menu bar ---------------------------------------------------------------------------------
    juce::StringArray MainComponent::getMenuBarNames()
    {
        return { "File", "Edit", "View", "Transport", "Setup", "Help" };
    }

    juce::PopupMenu MainComponent::getMenuForIndex (int index, const juce::String&)
    {
        const auto cmd = juce::ModifierKeys::commandModifier;
        const auto shift = juce::ModifierKeys::shiftModifier;
        juce::PopupMenu m;
        if (index == 0)
        {
            m.addItem (item (cmdNew, "New song...", keyText (keys::Action::newSong)));
            m.addItem (item (cmdSongInfo, "Song info..."));
            m.addItem (item (cmdOpen, "Open...", keyText (keys::Action::open)));
            m.addItem (item (cmdOpenSafe, "Open without third-party plugins..."));
            juce::PopupMenu recent;
            for (int i = 0; i < recentSongs.size() && i < 10; ++i)
            {
                const juce::File f (recentSongs[i]);
                recent.addItem (item (cmdRecentBase + i, f.getFileNameWithoutExtension() + "   " + f.getParentDirectory().getFileName(), {},
                                      f.existsAsFile()));
            }
            if (recentSongs.isEmpty())
                recent.addItem (item (0, "No recent songs", {}, false));
            recent.addSeparator();
            recent.addItem (item (cmdClearRecent, "Clear recent songs", {}, ! recentSongs.isEmpty()));
            m.addSubMenu ("Open recent", recent);
            m.addSeparator();
            m.addItem (item (cmdSave, "Save", keyText (keys::Action::save)));
            m.addItem (item (cmdSaveAs, "Save as...", keyText (keys::Action::saveAs)));
            m.addItem (item (cmdSaveNewVersion, "Save new version", keyText (keys::Action::saveNewVersion)));
            m.addItem (item (cmdSaveZipped, "Save zipped with samples..."));
            m.addItem (item (cmdSaveTemplate, "Save as template..."));
            m.addItem (item (cmdTemplatesFolder, "Show templates folder"));
            m.addSeparator();
            m.addItem (item (cmdImportAudio, "Import audio...", keyText (keys::Action::importAudio)));
            m.addItem (item (cmdImportMidi, "Import MIDI...", keyText (keys::Action::importMidi)));
            m.addItem (item (cmdImportVideo, studio.project().video ? "Replace video..." : "Import video..."));
            m.addItem (item (cmdImportDawProject, "Import DAWproject (.dawproject)..."));
            m.addItem (item (cmdExport, "Export...", keyText (keys::Action::exportDialog)));
            m.addItem (item (cmdExportDawProject, "Export DAWproject (.dawproject)..."));
           #if ! JUCE_MAC
            m.addSeparator();
            m.addItem (item (cmdQuit, "Quit", keyText (keys::Action::quit)));
           #endif
        }
        else if (index == 1)
        {
            m.addItem (item (cmdUndo, "Undo", keyText (keys::Action::undo), studio.canUndo()));
            m.addItem (item (cmdRedo, "Redo", keyText (keys::Action::redo), studio.canRedo()));
            m.addSubMenu ("Undo history", historyMenu(), studio.canUndo() || studio.canRedo());
            m.addSeparator();
            m.addItem (item (cmdCut, "Cut", keyName ('x', cmd)));
            m.addItem (item (cmdCopy, "Copy", keyName ('c', cmd)));
            m.addItem (item (cmdPaste, "Paste at the playhead", keyName ('v', cmd)));
            m.addItem (item (cmdDuplicate, "Duplicate", keys::keyFor (studio.keyLayout(), keys::Scope::arrangement, keys::Action::duplicate)));
            m.addItem (item (cmdDelete, "Delete", keyName (juce::KeyPress::deleteKey)));
            m.addItem (item (cmdRippleDelete, "Ripple delete", keyName (juce::KeyPress::deleteKey, shift)));
            m.addSeparator();
            m.addItem (item (cmdSelectAll, "Select all clips", keyName ('a', cmd)));
            m.addItem (item (cmdSelectAfter, "Select clips after the playhead"));
            m.addItem (item (cmdSplit, "Split at the playhead (or the range edges)", "S"));
            m.addSeparator();
            {
                juce::PopupMenu tools;
                const char* names[] { "Smart", "Range", "Razor", "Pen", "Eraser" };
                for (int i = 0; i < 5; ++i)
                    tools.addItem (item (cmdToolSmart + i, names[i], juce::String (i + 1), true,
                                         static_cast<int> (arrangement.currentTool()) == i));
                m.addSubMenu ("Tool", tools);
            }
            m.addItem (item (cmdRipple, "Ripple editing", {}, true, arrangement.rippleEnabled()));
            m.addItem (item (cmdAddMarker, "Add marker at the playhead", keyText (keys::Action::addMarker)));
            m.addItem (item (cmdSplitHands, "Split piano into left and right hands", {}, studio.project().findInstrument (studio.selectedInstrument()) != nullptr));
            m.addItem (item (cmdMergeMidiClips, "Merge MIDI Clips...",
                             keys::keyFor (studio.keyLayout(), keys::Scope::arrangement, keys::Action::mergeMidiClips),
                             arrangement.selectedClips().size() >= 2));
            m.addItem (item (cmdPhaseAlign, "Phase Align (two mics)..."));
            m.addItem (item (cmdVocalAlign, "Vocal Align (lead to doubles)..."));
            m.addSeparator();
            m.addItem (item (cmdAddAudioTrack, "Add audio track", keyText (keys::Action::addAudioTrack)));
            m.addItem (item (cmdAddMidiTrack, "Add MIDI track", keyText (keys::Action::addMidiTrack)));
            m.addItem (item (cmdAddBusTrack, "Add bus"));
            m.addItem (item (cmdAddFolder, "Add folder"));
            m.addItem (item (cmdRemoveTrack, "Remove selected track", {}, studio.project().trackIndex (studio.selectedTrack()) >= 0));
        }
        else if (index == 2)
        {
            m.addItem (item (cmdCommandPalette, "Command Palette...", keyText (keys::Action::commandPalette)));
            m.addSeparator();
            m.addItem (item (cmdBrowser, "Browser", keyText (keys::Action::browser), true, browserVisible));
            m.addItem (item (cmdBrowserSearch, "Search the browser", keyText (keys::Action::browserSearch)));
            m.addItem (item (cmdPluginPicker, "Plugin picker", keyText (keys::Action::pluginPicker)));
            m.addItem (item (cmdAssistant, "Co-producer", keyText (keys::Action::coProducer), true, assistantVisible));
            m.addItem (item (cmdGuides, "Guides", {}, true, guidesVisible));
            m.addItem (item (cmdShowArrangement, "Arrangement", keyText (keys::Action::toggleArrangement), true, ! arrangementHidden));
            m.addSeparator();
            m.addItem (item (cmdRack, "Instrument rack", keyText (keys::Action::rack), true, currentDock == Dock::rack));
            m.addItem (item (cmdPiano, "Piano roll", keyText (keys::Action::pianoRoll), true, currentDock == Dock::pianoRoll));
            m.addItem (item (cmdFretboard, "Guitar fretboard", {}, true, currentDock == Dock::fretboard));
            m.addItem (item (cmdChords, "Chords", {}, true, currentDock == Dock::chords));
            m.addItem (item (cmdStarter, "Song starter & rhythm", {}, true, currentDock == Dock::starter));
            m.addItem (item (cmdChordLane, "Chord lane", {}, true, studio.project().chordLaneShown));
            m.addItem (item (cmdLyricsLane, "Lyrics lane", {}, true, studio.project().lyricsLaneShown));
            m.addItem (item (cmdScore, "Sheet music", keyText (keys::Action::score), true, currentDock == Dock::score));
            m.addItem (item (cmdLooper, "Looper", keyText (keys::Action::looper), true, currentDock == Dock::looper));
            m.addItem (item (cmdAudio, "Audio editor", keyText (keys::Action::audioEditor), true, currentDock == Dock::audio));
            m.addItem (item (cmdTakes, "Takes", keyText (keys::Action::takes), true, currentDock == Dock::takes));
            m.addItem (item (cmdMixer, "Mixer", keyText (keys::Action::mixer), true, currentDock == Dock::mixer));
            m.addItem (item (cmdRouting, "Routing", keyText (keys::Action::routing), true, currentDock == Dock::routing));
            m.addItem (item (cmdMaster, "Master", {}, true, currentDock == Dock::master));
            m.addItem (item (cmdControlRoom, "Control Room / Monitor Bus...", {}, true, studio.controlRoom().enabled));
            m.addItem (item (cmdBigDock, "Larger dock", {}, true, dockLarge));
            m.addSeparator();
            {
                const auto& video = studio.project().video;
                m.addItem (item (cmdVideoLane, "Video lane", {}, video.has_value(), video && video->laneShown));
                m.addItem (item (cmdVideoPlayer, "Video player", {}, video.has_value(), video && video->playerShown));
                m.addItem (item (cmdRemoveVideo, "Remove video", {}, video.has_value()));
            }
            m.addSeparator();
            juce::PopupMenu lookMenu;
            lookMenuIds.clear();
            const auto activeId = themeManager != nullptr ? themeManager->snapshot().activeId : currentLook().id.toStdString();
            for (const auto& l : looks())
            {
                const int cmdId = cmdLookBase + static_cast<int> (lookMenuIds.size());
                lookMenuIds.push_back (l.id.toStdString());
                lookMenu.addItem (item (cmdId, l.name, {}, true, l.id.toStdString() == activeId));
            }
            lookMenu.addSeparator();
            lookMenu.addItem (item (cmdLooksWindow, "Theme Manager..."));
            m.addSubMenu ("Look", lookMenu);
            juce::PopupMenu keyMenu;
            keyMenu.addItem (item (cmdKeysFl, keys::layoutName (keys::Layout::fl), {}, true, studio.keyLayout() == keys::Layout::fl));
            keyMenu.addItem (item (cmdKeysClassic, keys::layoutName (keys::Layout::classic), {}, true, studio.keyLayout() == keys::Layout::classic));
            m.addSubMenu ("Keyboard layout", keyMenu);
        }
        else if (index == 3)
        {
            m.addItem (item (cmdPlay, studio.isPlaying() ? "Pause" : "Play (resume)", keyText (keys::Action::play)));
            m.addItem (item (cmdSongPatternMode, "Pattern mode (play the selected pattern)", keyText (keys::Action::songPatternMode), true, studio.patternMode()));
            m.addItem (item (cmdStop, "Stop (again: back to start and silence notes)"));
            m.addItem (item (cmdRecord, "Record", keyText (keys::Action::record), true, studio.isRecording()));
            m.addItem (item (cmdStart, "Go to start", keyText (keys::Action::goToStart)));
            m.addItem (item (cmdPrevMarker, "Previous marker", keyText (keys::Action::previousMarker)));
            m.addItem (item (cmdNextMarker, "Next marker", keyText (keys::Action::nextMarker)));
            m.addSeparator();
            m.addItem (item (cmdLoop, "Loop", keyText (keys::Action::loop), true, studio.project().loopEnabled));
            m.addItem (item (cmdPunch, "Punch", {}, true, studio.punchEnabled()));
            {
                juce::PopupMenu over;
                over.addItem (item (cmdRecordLayer, "Layer: both play", {}, true, studio.recordOver() == model::RecordOver::layer));
                over.addItem (item (cmdRecordTape, "Tape: replace", {}, true, studio.recordOver() == model::RecordOver::tape));
                over.addItem (item (cmdRecordLanes, "Lanes: keep every take", {}, true, studio.recordOver() == model::RecordOver::lanes));
                m.addSubMenu ("Record over clips", over);
            }
            m.addItem (item (cmdLoopIn, "Set loop in at playhead", keyText (keys::Action::loopIn)));
            m.addItem (item (cmdLoopOut, "Set loop out at playhead", keyText (keys::Action::loopOut)));
            m.addItem (item (cmdMetronome, "Metronome", keyText (keys::Action::metronome), true, studio.player().metronome()));
            m.addItem (item (cmdNextEmptyPattern, "Next empty pattern", keyText (keys::Action::nextEmptyPattern)));
            m.addSeparator();
            m.addItem (item (cmdPanic, "MIDI panic", keyText (keys::Action::panic)));
            m.addItem (item (cmdEngine, "Audio engine on", {}, true, studio.engineRunning()));
        }
        else if (index == 4)
        {
            m.addItem (item (cmdSetupAudio, "Audio...", keyText (keys::Action::setup)));
            m.addItem (item (cmdSetupMidi, "MIDI..."));
            m.addItem (item (cmdSetupFiles, "Files..."));
            m.addItem (item (cmdSetupThirdPartyPlugins, "Third-party plugins..."));
            m.addItem (item (cmdSetupLocalAi, "Co-Producer..."));
            m.addItem (item (cmdSetupShortcuts, "Shortcuts..."));
            m.addItem (item (cmdSetupAppearance, "Appearance (Theme Manager)..."));
        }
        else if (index == 5)
        {
           #if ! JUCE_MAC
            m.addItem (item (cmdAbout, "About Mr Music Studio"));
           #endif
            m.addItem (item (cmdCommandPalette, "Command Palette...", keyText (keys::Action::commandPalette)));
            m.addItem (item (cmdShortcuts, "Keyboard shortcuts"));
            m.addItem (item (cmdSetupShortcuts, "Customize keyboard shortcuts..."));
            m.addItem (item (cmdLogs, "Show log files"));
        }
        return m;
    }

    void MainComponent::menuItemSelected (int itemId, int)
    {
        perform (itemId);
    }

    void MainComponent::perform (int c)
    {
        if (c >= cmdLookBase && c < cmdLookBase + static_cast<int> (lookMenuIds.size()))
        {
            const auto targetId = lookMenuIds[static_cast<size_t> (c - cmdLookBase)];
            if (themeManager != nullptr)
                themeManager->revertPreview (false);
            setLook (juce::String::fromUTF8 (targetId.c_str()));
            return;
        }
        if (c == cmdLooksWindow || c == cmdSetupAppearance)
        {
            showSetup (SetupWindow::Page::appearance);
            return;
        }
        if (c >= cmdHistoryBase)
        {
            if (studio.jumpToHistory (c - cmdHistoryBase))
                studio.setMessage ("Undo history: back at \"" + studio.history().names[c - cmdHistoryBase] + "\"");
            return;
        }
        if (c >= cmdRecentBase && c < cmdRecentBase + recentSongs.size())
        {
            const juce::File f (recentSongs[c - cmdRecentBase]);
            if (f.existsAsFile())
                openFile (f);
            else
                studio.setMessage ("That song is no longer at " + f.getFullPathName());
            return;
        }

        switch (c)
        {
            case cmdNew:          newSong(); break;
            case cmdSaveNewVersion: saveNewVersion(); break;
            case cmdSaveZipped:       saveZipped(); break;
            case cmdExportDawProject: exportDawProjectFile(); break;
            case cmdImportDawProject: importDawProjectFile(); break;
            case cmdSaveTemplate: saveTemplate(); break;
            case cmdTemplatesFolder:
                studio.templatesFolder().createDirectory();
                studio.templatesFolder().revealToUser();
                break;
            case cmdKeysFl:       studio.setKeyLayout (keys::Layout::fl); break;
            case cmdKeysClassic:  studio.setKeyLayout (keys::Layout::classic); break;
            case cmdSongPatternMode: studio.toggleSongPatternMode(); break;
            case cmdNextEmptyPattern: nextEmptyPattern(); break;
            case cmdShowArrangement: setArrangementShown (arrangementHidden ? 1 : 0); break;
            case cmdSongInfo:     SongInfoDialog::show (studio, appSettings.get(), SongInfoDialog::Mode::edit); break;
            case cmdOpen:         openSong (false); break;
            case cmdOpenSafe:     openSong (true); break;
            case cmdSave:         saveSong (false); break;
            case cmdSaveAs:       saveSong (true); break;
            case cmdImportAudio:  importAudio(); break;
            case cmdImportMidi:   importMidi(); break;
            case cmdImportVideo:  importVideo(); break;
            case cmdVideoLane:
                if (const auto& v = studio.project().video) studio.setVideoShown (! v->laneShown, v->playerShown);
                break;
            case cmdVideoPlayer:  toggleVideoPlayer(); break;
            case cmdRemoveVideo:  studio.removeVideo(); break;
            case cmdExport:       exportSong(); break;
            case cmdClearRecent:
                recentSongs.clear();
                if (appSettings != nullptr)
                {
                    appSettings->setValue ("recentSongs", juce::String());
                    appSettings->saveIfNeeded();
                }
                menuItemsChanged();
                break;
            case cmdQuit:         juce::JUCEApplication::getInstance()->systemRequestedQuit(); break;
            case cmdUndo:         studio.undo(); break;
            case cmdRedo:         studio.redo(); break;
            case cmdDelete:       arrangement.deleteSelection(); break;
            case cmdRippleDelete: arrangement.deleteSelection (true); break;
            case cmdCut:          arrangement.cutSelection(); break;
            case cmdCopy:         arrangement.copySelection(); break;
            case cmdPaste:        arrangement.pasteAtPlayhead(); break;
            case cmdDuplicate:    arrangement.duplicateSelection(); break;
            case cmdSelectAll:    arrangement.selectAllClips(); break;
            case cmdSelectAfter:  arrangement.selectClipsAfterPlayhead(); break;
            case cmdRipple:       arrangement.setRipple (! arrangement.rippleEnabled()); break;
            case cmdToolSmart: case cmdToolRange: case cmdToolRazor: case cmdToolPen: case cmdToolEraser:
                arrangement.setTool (static_cast<ArrangementView::Tool> (c - cmdToolSmart));
                break;
            case cmdAddAudioTrack: arrangement.addTrackOfKind (model::TrackKind::audio); break;
            case cmdAddMidiTrack:  arrangement.addTrackOfKind (model::TrackKind::midi); break;
            case cmdAddBusTrack:   arrangement.addTrackOfKind (model::TrackKind::bus); break;
            case cmdAddFolder:     arrangement.addTrackOfKind (model::TrackKind::folder); break;
            case cmdRemoveTrack:   arrangement.removeSelectedTrack(); break;
            case cmdSplit:        if (arrangement.hasRange()) arrangement.splitRangeEdges(); else arrangement.splitAtPlayhead(); break;
            case cmdAddMarker:    studio.addMarker (studio.playhead()); break;
            case cmdSplitHands:     studio.splitIntoHands (studio.selectedInstrument()); break;
            case cmdMergeMidiClips: arrangement.mergeMidiSelection(); break;
            case cmdPhaseAlign:     PhaseAlignDialog::open (studio, studio.selectedTrack()); break;
            case cmdVocalAlign:   VocalAlignDialog::open (studio, studio.selectedTrack()); break;
            case cmdSettings:     showSettings(); break;
            case cmdSetupAudio:   showSetup (SetupWindow::Page::audio); break;
            case cmdSetupMidi:    showSetup (SetupWindow::Page::midi); break;
            case cmdSetupFiles:   showSetup (SetupWindow::Page::files); break;
            case cmdSetupThirdPartyPlugins: showSetup (SetupWindow::Page::thirdPartyPlugins); break;
            case cmdSetupLocalAi: showSetup (SetupWindow::Page::localAi); break;
            case cmdSetupShortcuts: showSetup (SetupWindow::Page::shortcuts); break;
            case cmdCommandPalette: openCommandPalette(); break;
            case cmdBrowser:      toggleBrowser(); break;
            case cmdBrowserSearch: searchBrowser(); break;
            case cmdPluginPicker: pluginPicker.open(); break;
            case cmdAssistant:    toggleAssistant(); break;
            case cmdGuides:       toggleGuides(); break;
            case cmdRack:         showDock (Dock::rack); break;
            case cmdPiano:        showDock (Dock::pianoRoll); break;
            case cmdFretboard:    showDock (Dock::fretboard); fretboard.grabKeyboardFocus(); break;
            case cmdStarter:      showDock (Dock::starter); starterView.grabKeyboardFocus(); break;
            case cmdMixer:        showDock (Dock::mixer); break;
            case cmdTakes:        showDock (Dock::takes); break;
            case cmdAudio:        showDock (Dock::audio); break;
            case cmdLooper:       showDock (Dock::looper); break;
            case cmdScore:        showDock (Dock::score); break;
            case cmdRouting:      showDock (Dock::routing); break;
            case cmdMaster:       showDock (Dock::master); break;
            case cmdControlRoom:  ControlRoomDialog::open (studio); break;
            case cmdChords:       showDock (Dock::chords); chordsView.grabKeyboardFocus(); break;
            case cmdChordLane:    chords::setLaneShown (studio, ! studio.project().chordLaneShown); break;
            case cmdLyricsLane:   LyricsLane::setShown (studio, ! studio.project().lyricsLaneShown); break;
            case cmdBigDock:      if (maximiseDock.onClick) maximiseDock.onClick(); break;
            case cmdPlay:         studio.togglePlay(); break;
            case cmdStop:         studio.stop(); break;
            case cmdRecord:       studio.toggleRecord(); break;
            case cmdLoop:         studio.toggleLoop(); break;
            case cmdPunch:        studio.togglePunch(); break;
            case cmdRecordLayer:
            case cmdRecordTape:
            case cmdRecordLanes:
                studio.setRecordOver (c == cmdRecordTape ? model::RecordOver::tape
                                      : c == cmdRecordLanes ? model::RecordOver::lanes : model::RecordOver::layer);
                if (transport.onRecordOptionsChanged)
                    transport.onRecordOptionsChanged();
                break;
            case cmdLoopIn:       studio.setLoopInAtPlayhead(); break;
            case cmdLoopOut:      studio.setLoopOutAtPlayhead(); break;
            case cmdMetronome:    studio.toggleMetronome(); break;
            case cmdStart:        studio.setPlayhead (0.0); break;
            case cmdPrevMarker:   studio.goToPreviousMarker(); break;
            case cmdNextMarker:   studio.goToNextMarker(); break;
            case cmdPanic:        studio.panic(); studio.setMessage ("MIDI panic: all notes off"); break;
            case cmdEngine:       studio.setEngineRunning (! studio.engineRunning()); break;
            case cmdAbout:        showAbout(); break;
            case cmdShortcuts:    showShortcuts(); break;
            case cmdLogs:         applog::folder().createDirectory(); applog::currentLog().revealToUser(); break;
            default: break;
        }
    }

    void MainComponent::showAbout()
    {
        const auto info = applog::currentBuildInfo();
        const auto osDetails = juce::SystemStats::getOperatingSystemName();
        const auto copyText = buildinfo::copyableBuildInfo (info, osDetails);

        juce::String text;
        text << copyText << "\n\n"
             << "Copyright (C) 2026 Daniel Vizcayno.\n"
             << "Free software under the GNU Affero General Public License v3 (AGPL-3.0-only), with NO WARRANTY. "
             << "See LICENSE.txt and THIRD_PARTY_NOTICES.md in the Licences folder next to the app. "
             << "Source: github.com/dcvizcayno/music-studio-daw\n\n"
             << "Built with JUCE (AGPLv3). Uses the VST3 SDK (MIT), the CLAP headers and TinySoundFont (MIT), "
             << "GeneralUser GS (its own licence), and the Inter, JetBrains Mono, Instrument Serif and Bravura fonts "
             << "(SIL Open Font License 1.1).\n\n"
             << "Logs: " << applog::folder().getFullPathName();
        juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                          .withIconType (juce::MessageBoxIconType::NoIcon)
                                          .withTitle (buildinfo::aboutTitle (info))
                                          .withMessage (text)
                                          .withButton ("OK")
                                          .withButton ("Copy build info")
                                          .withAssociatedComponent (this),
                                      [safe = juce::Component::SafePointer<MainComponent> (this), copyText] (int result)
                                      {
                                          if (result == 2)
                                          {
                                              juce::SystemClipboard::copyTextToClipboard (copyText);
                                              if (auto* mc = safe.getComponent())
                                                  mc->studio.setMessage ("Build info copied to clipboard");
                                          }
                                      });
    }

    void MainComponent::showShortcuts()
    {
        const auto text = juce::String (keys::layoutName (studio.keyLayout())) + " (View > Keyboard layout switches)\n\n"
                          + keys::describe (studio.keyLayout());
        juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                          .withIconType (juce::MessageBoxIconType::NoIcon)
                                          .withTitle ("Keyboard shortcuts")
                                          .withMessage (text)
                                          .withButton ("OK")
                                          .withAssociatedComponent (this),
                                      nullptr);
    }

    void MainComponent::importAudio()
    {
        chooser = std::make_unique<juce::FileChooser> ("Import audio", studio.userLibraryFolder(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::canSelectMultipleItems,
                              [this] (const juce::FileChooser& fc)
                              {
                                  const auto bar = studio.project().beatsPerBar();
                                  const auto at = std::floor (studio.playhead() / bar) * bar;
                                  for (const auto& file : fc.getResults())
                                      if (const auto r = studio.importAudio (file, at); r.failed())
                                          juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import failed",
                                                                                  juce::String::fromUTF8 (r.message().c_str()));
                              });
    }

    void MainComponent::rememberRecent()
    {
        const auto file = studio.file();
        if (file == lastRecentFile || ! file.existsAsFile() || appSettings == nullptr)
            return;
        lastRecentFile = file;
        recentSongs.removeString (file.getFullPathName());
        recentSongs.insert (0, file.getFullPathName());
        while (recentSongs.size() > 10)
            recentSongs.remove (recentSongs.size() - 1);
        appSettings->setValue ("recentSongs", recentSongs.joinIntoString ("\n"));
        appSettings->saveIfNeeded();
    }

    void MainComponent::showOpenMenu()
    {
        juce::Array<juce::File> files;
        for (const auto& path : recentSongs)
            if (juce::File::isAbsolutePath (path) && juce::File (path).existsAsFile())
                files.add (juce::File (path));
        if (files.isEmpty())
        {
            openSong();
            return;
        }
        juce::PopupMenu menu;
        menu.addItem (1, "Open a song...  (Ctrl+O)");
        menu.addSectionHeader ("Recent songs");
        for (int i = 0; i < files.size(); ++i)
        {
            const auto& f = files.getReference (i);
            menu.addItem (100 + i, f.getFileNameWithoutExtension() + "   " + f.getParentDirectory().getFileName(), true, f == studio.file());
        }
        menu.addSeparator();
        menu.addItem (2, "Clear recent songs");
        juce::Component::SafePointer<MainComponent> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&transport), [safe, files] (int r)
        {
            if (safe == nullptr || r == 0)
                return;
            if (r == 1)
                safe->openSong();
            else if (r == 2)
            {
                safe->recentSongs.clear();
                safe->appSettings->setValue ("recentSongs", juce::String());
                safe->appSettings->saveIfNeeded();
            }
            else if (r >= 100 && r - 100 < files.size())
                safe->openFile (files[r - 100]);
        });
    }

    void MainComponent::openFile (const juce::File& file)
    {
        if (file == studio.file() && ! studio.isDirty())
            return;
        confirmDiscard ([this, file] (bool ok)
        {
            if (! ok)
                return;
            closeAllPluginEditors();
            EffectEditor::closeAll();
            drummerWindow::closeAll();
            if (const auto result = studio.openFrom (file); result.failed())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Could not open the song",
                                                        juce::String::fromUTF8 (result.message().c_str()));
        });
    }

    void MainComponent::saveSong (bool saveAs, std::function<void (bool)> then)
    {
        if (! saveAs && studio.file().existsAsFile())
        {
            const auto result = studio.saveTo (studio.file());
            if (result.failed())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Could not save",
                                                        juce::String::fromUTF8 (result.message().c_str()));
            if (then)
                then (result.ok());
            return;
        }

        const auto folder = studio.folders().songs;   // Setup > Files
        folder.createDirectory();
        chooser = std::make_unique<juce::FileChooser> ("Save song", folder.getChildFile (juce::File::createLegalFileName (studio.songTitle()) + songFileExtension),
                                                       juce::String ("*") + songFileExtension);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this, then] (const juce::FileChooser& fc)
                              {
                                  const auto file = fc.getResult();
                                  if (file == juce::File())
                                  {
                                      if (then) then (false);
                                      return;
                                  }
                                  const auto result = studio.saveTo (file);
                                  if (result.failed())
                                      juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Could not save",
                                                                              juce::String::fromUTF8 (result.message().c_str()));
                                  if (then)
                                      then (result.ok());
                              });
    }

    void MainComponent::exportSong (int formatId)
    {
        if (formatId > 0 && appSettings != nullptr)
            appSettings->setValue ("exportFormat", formatId);   // Ctrl+R WAV, Ctrl+Shift+R MP3 (FL keys)
        ExportDialog::show (studio, appSettings.get(), arrangement.timeSelection());
        if (formatId == 4 && ! findLame().existsAsFile())
            studio.setMessage ("MP3 needs LAME installed, so the export is set to WAV");
    }

    void MainComponent::importMidi()
    {
        chooser = std::make_unique<juce::FileChooser> ("Import a MIDI file", studio.userLibraryFolder(), "*.mid;*.midi");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
                              {
                                  const auto file = fc.getResult();
                                  if (file == juce::File())
                                      return;
                                  const auto bar = studio.project().beatsPerBar();
                                  MidiImportDialog::show (studio, file, std::floor (studio.playhead() / bar) * bar, model::invalidId);
                              });
    }

    void MainComponent::importVideo()
    {
        if (! video::findTools ({}, true).found())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon, "Video needs FFmpeg",
                                                    "Mr Music Studio shows video with FFmpeg, a free program it does not include.\n\n"
                                                        + video::installHint(), "OK", this);
            return;
        }
        chooser = std::make_unique<juce::FileChooser> ("Import a video", studio.userLibraryFolder(), video::importPatterns());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
                              {
                                  const auto file = fc.getResult();
                                  if (file == juce::File())
                                      return;
                                  if (const auto problem = studio.importVideo (file); problem.isNotEmpty())
                                      juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon, "Could not use this video",
                                                                              file.getFileName() + ": " + problem, "OK", this);
                                  else
                                      studio.setMessage ("Video attached: " + file.getFileName());
                              });
    }

    void MainComponent::toggleVideoPlayer()
    {
        if (const auto& v = studio.project().video)
            studio.setVideoShown (v->laneShown, ! v->playerShown);
    }

    void MainComponent::syncVideoPlayer()
    {
        const auto& v = studio.project().video;
        const bool wanted = v && v->playerShown;
        if (! wanted)
        {
            videoPlayer.reset();
            return;
        }
        if (videoPlayer == nullptr)
            videoPlayer = std::make_unique<VideoPlayerWindow> (studio, [this] { toggleVideoPlayer(); });
        else if (videoPlayerFile != juce::String::fromUTF8 (v->file.c_str()))
            videoPlayer->fitToVideo();   // another file may have another shape
        videoPlayerFile = juce::String::fromUTF8 (v->file.c_str());
    }

    void MainComponent::showSettings()
    {
        showSetup (SetupWindow::Page::audio);
    }

    void MainComponent::showSetup (SetupWindow::Page page)
    {
        if (setupWindow == nullptr)
        {
            SetupWindow::Hooks hooks;
            hooks.foldersChanged = [this] { browser.rescan(); studio.stopSampleScan(); studio.scanSamples(); };
            hooks.openCoProducerSettings = [this]
            {
                if (! assistantVisible)
                    toggleAssistant();
                assistant.showSettings();
            };
            hooks.shortcutsChanged = [this]
            {
                menuItemsChanged();
                transport.refreshShortcuts();
                repaint();
            };
            setupWindow = std::make_unique<SetupWindow> (studio, *appSettings, std::move (hooks));
        }
        setupWindow->showPage (page);
    }

    void MainComponent::showSetupThirdPartyTab (int subTabIndex)
    {
        showSetup (SetupWindow::Page::thirdPartyPlugins);
        if (setupWindow != nullptr)
            setupWindow->showThirdPartyTab (subTabIndex);
    }

    void MainComponent::saveDeviceState()
    {
        if (appSettings == nullptr)
            return;
        // Null while the device is the system default and nothing was chosen: nothing to keep.
        if (auto xml = studio.engine().deviceManager().createStateXml())
        {
            appSettings->setValue (setup::key::audioDevice, xml.get());
            appSettings->saveIfNeeded();
        }
    }

    void MainComponent::enableNewMidiInputs()
    {
        if (appSettings == nullptr)
            return;
        auto known = juce::StringArray::fromLines (appSettings->getValue ("knownMidiInputs"));
        known.removeEmptyStrings();
        bool changed = false;
        const bool migrated = ! appSettings->containsKey ("midiInputsOff");
        if (migrated)
        {
            // Settings from before ADR-0220 only kept what was open: a known input that is not
            // among them was switched off, and stays off.
            juce::StringArray on, off;
            if (const auto saved = appSettings->getXmlValue (setup::key::audioDevice))
                for (const auto* e : saved->getChildWithTagNameIterator ("MIDIINPUT"))
                    on.add (e->getStringAttribute ("identifier"));
            for (const auto& id : known)
                if (! on.contains (id) && ! studio.engine().deviceManager().isMidiInputDeviceEnabled (id))
                    off.add (id);
            appSettings->setValue ("midiInputsOff", off.joinIntoString ("\n"));
            changed = true;
        }
        for (const auto& info : juce::MidiInput::getAvailableDevices())
            if (! known.contains (info.identifier))
            {
                known.add (info.identifier);
                applog::write ("MIDI input found and switched on: " + info.name);
                changed = true;
            }
        if (changed)
        {
            appSettings->setValue ("knownMidiInputs", known.joinIntoString ("\n"));
            appSettings->saveIfNeeded();
        }
        auto off = juce::StringArray::fromLines (appSettings->getValue ("midiInputsOff"));
        off.removeEmptyStrings();
        studio.watchMidiInputs (off);
        if (migrated)
        {
            juce::StringArray names;
            for (const auto& info : juce::MidiInput::getAvailableDevices())
                if (off.contains (info.identifier))
                    names.add (info.name);
            if (! names.isEmpty())   // an older version may have lost them rather than the user
                studio.setMessage ("Switched off: " + names.joinIntoString (", ") + ". To play them, turn them on in Setup > MIDI");
        }
    }

    // Screenshots ----------------------------------------------------------------------------
    void MainComponent::saveScreenshots (const juce::File& folder)
    {
        folder.createDirectory();
        studio.setFactoryRouting (false);
        studio.project().roleRules = studio.newSongRules();
        studio.setAutoChains (false);   // scenes stay as built; the chains scene turns it on
        const auto samplesBefore = studio.sampleLibrary();
        studio.setSampleLibraryInMemory (samplesBefore);   // no background sort, nothing saved
        auto& player = studio.player();

        // Without an audio device (headless CI), render the song offline so meters show real levels.
        const bool offline = ! studio.engine().deviceStatus().isOpen;
        auto render = [&] (double startBeat, double seconds)
        {
            if (! offline)
                return;
            player.prepare (48000.0, 512);
            player.setProject (studio.project());
            player.setPlayheadBeat (startBeat);
            player.play();
            std::vector<float> l (512), r (512);
            float* outs[] { l.data(), r.data() };
            const juce::MidiBuffer none;
            for (int i = 0; i < static_cast<int> (seconds * 48000.0 / 512.0); ++i)
            {
                std::fill (l.begin(), l.end(), 0.0f);
                std::fill (r.begin(), r.end(), 0.0f);
                player.process (outs, 2, 512, none);
            }
        };

        auto shoot = [&] (const juce::String& name)
        {
            transport.tick();
            mixer.tick();
            rack.tick();
            masterView.liveLoudness().refresh();
            const auto image = createComponentSnapshot (getLocalBounds(), true, 1.0f);
            juce::PNGImageFormat png;
            juce::FileOutputStream out (folder.getChildFile (name + ".png"));
            if (out.openedOk())
            {
                out.setPosition (0);
                out.truncate();
                png.writeImageToStream (image, out);
            }
        };

        // Select the bass so the piano roll has notes, and a clip so selection styling shows.
        for (const auto& inst : studio.project().instruments)
            if (inst.preset == "bass")
                studio.selectInstrument (inst.id);

        render (12.0, 0.4);
        showDock (Dock::rack);
        shoot ("01-arrangement-and-rack");

        for (const auto& p : studio.project().patterns)
            if (p.name == "Bassline")
                studio.selectPattern (p.id);
        showDock (Dock::pianoRoll);
        render (12.0, 0.4);
        shoot ("02-piano-roll");

        // Song key (ADR-0060): the key that fits the bassline best, in the top bar and lit in the
        // piano roll, plus one note outside it to show its marker. In every look; undone after.
        if (auto* bassNotes = studio.project().findPattern (studio.selectedPattern()) != nullptr
                                  ? &studio.project().findPattern (studio.selectedPattern())->notes[studio.selectedInstrument()] : nullptr;
            bassNotes != nullptr && ! bassNotes->empty())
        {
            model::scale::SongKey best;
            int bestCount = -1;
            for (int i = 0; i < 24; ++i)
            {
                const model::scale::SongKey k { i % 12, i < 12 ? model::scale::Mode::major : model::scale::Mode::minor };
                int count = 0;
                for (const auto& note : *bassNotes)
                    count += model::scale::inKey (note.key, k) ? 1 : 0;
                if (count > bestCount)
                {
                    best = k;
                    bestCount = count;
                }
            }
            studio.checkpoint();
            studio.project().info[model::SongField::key] = model::scale::songKeyText (best);
            auto outside = bassNotes->front();
            outside.id = studio.project().newId();
            outside.startBeat += 0.5;
            outside.key = model::scale::inKey (outside.key + 1, best) ? outside.key - 1 : outside.key + 1;
            bassNotes->push_back (outside);
            studio.changed();
            const auto lookBefore = currentLook().id;
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                render (0.0, 0.1);
                shoot ("31-song-key-scale-" + look.id);
            }
            setLook (lookBefore, false);
            studio.undo();
        }

        // Piano roll tools (ADR-0068): tool panels open over the roll with their live preview, and the
        // note properties panel on a coloured slide note. Screenshots only; every change is undone.
        if (studio.project().findPattern (studio.selectedPattern()) != nullptr)
        {
            const auto before = studio.project();
            juce::String shotName;
            pianoRoll.panelHook = [&] (juce::Component& panel, juce::Rectangle<int> anchor)
            {
                {
                    juce::CallOutBox box (panel, anchor, this);   // drawn as it opens for real
                    render (0.0, 0.1);
                    shoot (shotName);
                }
                panel.setVisible (false);
            };
            const auto lookBefore = currentLook().id;
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                shotName = "43-piano-roll-progression-" + look.id;
                pianoRoll.openToolPanelForSnapshot (keys::Action::progressionTool);
            }
            setLook (lookBefore, false);
            shotName = "44-piano-roll-arpeggiator";
            pianoRoll.openToolPanelForSnapshot (keys::Action::arpeggiateTool);
            shotName = "45-piano-roll-lfo";
            pianoRoll.openToolPanelForSnapshot (keys::Action::lfoTool);

            // Colours, a slide and per-note pan on the bassline, then the note properties panel.
            if (auto* p = studio.project().findPattern (studio.selectedPattern()))
            {
                auto& list = p->notes[studio.selectedInstrument()];
                for (size_t i = 0; i < list.size(); ++i)
                {
                    list[i].group = static_cast<std::uint8_t> ((i / 4) % 4);
                    list[i].pan = static_cast<float> (0.5 + 0.4 * std::sin (static_cast<double> (i)));
                }
                if (list.size() > 2)
                {
                    auto slide = list[1];
                    slide.id = studio.project().newId();
                    slide.slide = true;
                    slide.key += 5;
                    slide.startBeat += slide.lengthBeats * 0.5;
                    slide.lengthBeats *= 0.5;
                    list.push_back (slide);
                }
                studio.changed();
                if (! list.empty())
                {
                    shotName = "46-piano-roll-note-properties";
                    pianoRoll.openNotePropertiesForSnapshot (list.front().id);
                }
            }
            pianoRoll.panelHook = nullptr;
            studio.checkpointFrom (before);
            studio.undo();
        }

        showDock (Dock::mixer);
        player.resetLoudness();
        render (13.0, 3.5);
        shoot ("03-mixer");

        // Ten effects on one channel in the maximised mixer: every slot shows (ADR-0063).
        {
            auto& song = studio.project();
            const auto savedEffects = song.mixer[1].effects;
            const char* types[] = { "eq", "compressor", "gate", "saturator", "chorus", "phaser", "delay", "reverb", "filter", "limiter" };
            for (const auto* type : types)
                (void) song.addEffect (1, type);
            maximiseDock.setToggleState (true, juce::dontSendNotification);
            maximiseDock.onClick();
            render (13.0, 0.5);
            shoot ("35-mixer-ten-effects");
            maximiseDock.setToggleState (false, juce::dontSendNotification);
            maximiseDock.onClick();
            song.mixer[1].effects = savedEffects;
            studio.changed();
        }

        // FL-style mixer (ADR-0069): two channels selected, the channel panel with an EQ curve and
        // stereo settings, a send from the selected channel shown in a bus's "from" cell, one
        // channel's effects switched off and one strip docked right. Every look; all undone.
        {
            const auto before = studio.project();
            auto& song = studio.project();
            if (song.mixer.size() >= 4)
            {
                const auto bus = model::routing::addEffectsBus (song, "reverb", "Reverb");
                auto& ch = song.mixer[2];
                ch.eq.lowGain = 3.0f;
                ch.eq.midFreq = 420.0f;
                ch.eq.midGain = -4.5f;
                ch.eq.midWidth = 1.4f;
                ch.eq.highGain = 2.5f;
                ch.separation = -0.3f;
                ch.delayMs = 4.0f;
                if (bus > 0)
                    (void) model::routing::addSend (song, 2, bus, juce::Decibels::decibelsToGain (-8.0f));
                song.mixer[3].effectsOn = false;
                song.mixer[1].dock = model::MixerDock::right;
                if (song.mixer[3].effects.empty())
                    (void) song.addEffect (3, "chorus");
                studio.changed();
                mixer.setPanelVisible (true);
                mixer.selectChannel (3);
                mixer.selectChannel (2, true);
                maximiseDock.setToggleState (true, juce::dontSendNotification);
                maximiseDock.onClick();
                const auto lookBefore = currentLook().id;
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    render (13.0, 0.5);
                    shoot ("47-mixer-fl-" + look.id);
                }
                setLook (lookBefore, false);
                maximiseDock.setToggleState (false, juce::dontSendNotification);
                maximiseDock.onClick();
                studio.checkpointFrom (before);
                studio.undo();
                mixer.selectChannel (1);
            }
        }

        showDock (Dock::routing);
        routing.setMatrixMode (false);
        routing.tick();
        shoot ("25-routing-graph");
        routing.setMatrixMode (true);
        shoot ("26-routing-matrix");
        routing.setMatrixMode (false);

        // The editor of the bass compressor (keyed by the kick), floating over the mixer.
        for (const auto& m : studio.project().mixer)
            for (const auto& fx : m.effects)
                if (fx.type == "compressor" && fx.sidechain > 0)
                {
                    EffectEditor editor (studio, fx.id);
                    addAndMakeVisible (editor);
                    editor.setTopLeftPosition (mixer.getScreenX() - getScreenX() + 220, mixer.getScreenY() - getScreenY() + 40);
                    render (13.0, 0.3);
                    editor.repaint();
                    shoot ("09-effect-editor");
                    removeChildComponent (&editor);
                    break;
                }

        // Mr Britie (ADR-0189): the real editor view as a child so the capture includes it. Looks at
        // 100%, the 75% full rack, the compact tabs at 55%, a Via/AMP-off/4x/EXT state, the bypassed
        // state and the Help page.
        {
            auto& song = studio.project();
            const auto savedEffects = song.mixer[1].effects;
            const auto britieId = song.addEffect (1, "mrBritie");
            auto setBritie = [&] (const char* id, float v)
            {
                if (auto* fx = studio.project().findEffect (britieId))
                    fx->params[id] = v;
            };
            auto shootBritie = [&] (const juce::String& name, float scale, int tab)
            {
                MrBritieView view (studio, britieId);
                view.setSize (juce::roundToInt (static_cast<float> (MrBritieView::baseWidth) * scale),
                              juce::roundToInt (static_cast<float> (MrBritieView::baseHeight) * scale));
                view.selectTab (tab);
                addAndMakeVisible (view);
                view.setTopLeftPosition (24, 24);
                view.toFront (false);
                shoot (name);
                removeChildComponent (&view);
            };

            const auto lookBeforeBritie = currentLook().id;
            setBritie ("ch_in", 1.0f);
            setBritie ("dyn_in", 1.0f);
            for (const char* lookId : { "studio-night", "paper-atelier", "gallery", "afterglow", "high-contrast" })
            {
                setLook (lookId, false);
                shootBritie (juce::String ("mr-britie-100-") + lookId, 1.0f, 0);
            }
            for (const char* lookId : { "studio-night", "paper-atelier" })
            {
                setLook (lookId, false);
                shootBritie (juce::String ("mr-britie-75-") + lookId, 0.75f, 0);
                const char* tabNames[3] = { "preamp", "channel", "dynamics" };
                for (int tab = 0; tab < 3; ++tab)
                    shootBritie (juce::String ("mr-britie-compact-") + tabNames[tab] + "-" + lookId, 0.55f, tab);
            }

            setLook ("studio-night", false);
            setBritie ("via_preamp", 1.0f);
            setBritie ("pre_amp_in", 0.0f);
            setBritie ("pre_filters_in", 1.0f);
            setBritie ("pre_os", 1.0f);
            setBritie ("ch_os", 1.0f);
            setBritie ("dyn_os", 1.0f);
            setBritie ("dyn_ext", 1.0f);
            shootBritie ("mr-britie-states-studio-night", 1.0f, 0);
            if (auto* fx = studio.project().findEffect (britieId))
                fx->bypassed = true;
            shootBritie ("mr-britie-bypassed-studio-night", 1.0f, 0);

            if (auto help = MrBritieView::createHelpContent (720, 640))
            {
                addAndMakeVisible (*help);
                help->setTopLeftPosition (24, 24);
                shoot ("mr-britie-help-studio-night");
                removeChildComponent (help.get());
            }

            setLook (lookBeforeBritie, false);
            song.mixer[1].effects = savedEffects;
            studio.changed();
        }

        // Mr Machinist (ADR-0190): the real editor view as a child so the capture includes it. Looks at 100%,
        // 75%, the compact arrangement at 50%, active / bypassed / hiss / overload states and the Help page.
        {
            auto& song = studio.project();
            const auto savedEffects = song.mixer[1].effects;
            const auto machinistId = song.addEffect (1, "mrMachinist");
            auto setMachinist = [&] (const char* id, float v)
            {
                if (auto* fx = studio.project().findEffect (machinistId))
                    fx->params[id] = v;
            };
            auto shootMachinist = [&] (const juce::String& name, float scale, float vuDb, bool overload)
            {
                MrMachinistView view (studio, machinistId);
                view.setSize (juce::roundToInt (static_cast<float> (MrMachinistView::baseWidth) * scale),
                              juce::roundToInt (static_cast<float> (MrMachinistView::baseHeight) * scale));
                view.setPreviewTelemetry (vuDb, overload, overload ? 0.9f : 0.4f);
                addAndMakeVisible (view);
                view.setTopLeftPosition (24, 24);
                view.toFront (false);
                shoot (name);
                removeChildComponent (&view);
            };

            const auto lookBeforeMachinist = currentLook().id;
            setMachinist ("inputDb", 3.0f);
            setMachinist ("drive", 2.6f);
            setMachinist ("outputDb", -0.5f);
            setMachinist ("wowFlutter", 0.12f);
            setMachinist ("bias", -0.05f);
            for (const char* lookId : { "studio-night", "paper-atelier", "gallery", "afterglow", "high-contrast" })
            {
                setLook (lookId, false);
                shootMachinist (juce::String ("mr-machinist-100-") + lookId, 1.0f, -2.5f, false);
            }
            for (const char* lookId : { "studio-night", "paper-atelier" })
            {
                setLook (lookId, false);
                shootMachinist (juce::String ("mr-machinist-75-") + lookId, 0.75f, -2.5f, false);
                shootMachinist (juce::String ("mr-machinist-50-compact-") + lookId, 0.5f, -2.5f, false);
            }

            setLook ("studio-night", false);
            setMachinist ("noise", 43.0f);
            setMachinist ("ips", 0.0f);
            shootMachinist ("mr-machinist-hiss-studio-night", 1.0f, -4.0f, false);
            shootMachinist ("mr-machinist-overload-studio-night", 1.0f, 2.2f, true);
            if (auto* fx = studio.project().findEffect (machinistId))
                fx->bypassed = true;
            shootMachinist ("mr-machinist-bypassed-studio-night", 1.0f, -20.0f, false);

            if (auto help = MrMachinistView::createHelpContent (720, 640))
            {
                addAndMakeVisible (*help);
                help->setTopLeftPosition (24, 24);
                shoot ("mr-machinist-help-studio-night");
                removeChildComponent (help.get());
            }

            setLook (lookBeforeMachinist, false);
            song.mixer[1].effects = savedEffects;
            studio.changed();
        }

        // Mr Boss (ADR-0191): the real editor view as a child so the capture includes it. Looks at 100%, the
        // compact header at 75% and 50%, bypassed / 1x OS / voicing states and the Help page.
        {
            auto& song = studio.project();
            const auto savedEffects = song.mixer[1].effects;
            const auto bossId = song.addEffect (1, "mrBoss");
            auto setBoss = [&] (const char* id, float v)
            {
                if (auto* fx = studio.project().findEffect (bossId))
                    fx->params[id] = v;
            };
            auto shootBoss = [&] (const juce::String& name, float scale)
            {
                MrBossView view (studio, bossId);
                view.setReducedMotion (true);
                view.setPreviewTelemetry (0.7f, 0.75f, 0.55f);
                view.setSize (juce::roundToInt (static_cast<float> (MrBossView::baseWidth) * scale),
                              juce::roundToInt (static_cast<float> (MrBossView::baseHeight) * scale));
                addAndMakeVisible (view);
                view.setTopLeftPosition (24, 24);
                view.toFront (false);
                shoot (name);
                removeChildComponent (&view);
            };

            const auto lookBeforeBoss = currentLook().id;
            setBoss ("type", 3.0f);
            setBoss ("drive", 0.52f);
            setBoss ("mix", 0.75f);
            setBoss ("out_db", -1.5f);
            for (const char* lookId : { "studio-night", "paper-atelier", "high-contrast", "sea-glass", "linen" })
            {
                setLook (lookId, false);
                shootBoss (juce::String ("mr-boss-100-") + lookId, 1.0f);
            }
            setLook ("studio-night", false);
            shootBoss ("mr-boss-75-studio-night", 0.75f);
            for (const char* lookId : { "studio-night", "paper-atelier" })
            {
                setLook (lookId, false);
                shootBoss (juce::String ("mr-boss-50-compact-") + lookId, 0.5f);
            }

            setLook ("studio-night", false);
            setBoss ("oversample_4x", 0.0f);
            shootBoss ("mr-boss-1x-os-studio-night", 1.0f);
            setBoss ("oversample_4x", 1.0f);
            const std::pair<const char*, float> voicings[] { { "edgy", 0.0f }, { "bassy", 4.0f }, { "dusty", 5.0f } };
            for (const auto& [voicingName, voicingIndex] : voicings)
            {
                setBoss ("type", voicingIndex);
                shootBoss (juce::String ("mr-boss-") + voicingName + "-studio-night", 1.0f);
            }
            setBoss ("active", 0.0f);
            shootBoss ("mr-boss-bypassed-studio-night", 1.0f);

            if (auto help = MrBossView::createHelpContent (720, 640))
            {
                addAndMakeVisible (*help);
                help->setTopLeftPosition (24, 24);
                shoot ("mr-boss-help-studio-night");
                removeChildComponent (help.get());
            }

            setLook (lookBeforeBoss, false);
            song.mixer[1].effects = savedEffects;
            studio.changed();
        }

        // Mr. Fab-pi (ADR-0192): the Mastering Canvas editor as a child so the capture includes it. Looks at 100%, 75%,
        // the compact header at 50%, the piano strip, spectral dynamics, bypassed, the Instance List and the Help page.
        {
            auto& song = studio.project();
            const auto savedEffects = song.mixer[1].effects;
            const auto fabId = song.addEffect (1, "mrFabPi");
            auto setFab = [&] (const juce::String& id, float v)
            {
                if (auto* fx = studio.project().findEffect (fabId))
                    fx->params[id.toStdString()] = v;
            };
            auto setFabBand = [&] (int band, int shape, float freq, float gain, float q, float slope, int place, float dynRange, bool spectral)
            {
                const juce::String pre = "b" + juce::String (band).paddedLeft ('0', 2) + "_";
                setFab (pre + "enabled", 1.0f);
                setFab (pre + "shape", static_cast<float> (shape));
                setFab (pre + "freq", freq);
                setFab (pre + "gain", gain);
                setFab (pre + "q", q);
                setFab (pre + "slope", slope);
                setFab (pre + "place", static_cast<float> (place));
                setFab (pre + "dynRange", dynRange);
                setFab (pre + "spectral", spectral ? 1.0f : 0.0f);
            };
            auto shootFab = [&] (const juce::String& name, float scale, int selected, bool instanceList)
            {
                MrFabPiView view (studio, fabId);
                view.setReducedMotion (true);
                view.setPreviewTelemetry (true);
                view.setSize (juce::roundToInt (static_cast<float> (MrFabPiView::baseWidth) * scale),
                              juce::roundToInt (static_cast<float> (MrFabPiView::baseHeight) * scale));
                view.selectBand (selected);
                view.setInstanceListVisible (instanceList);
                addAndMakeVisible (view);
                view.setTopLeftPosition (24, 24);
                view.toFront (false);
                shoot (name);
                removeChildComponent (&view);
            };

            const auto lookBeforeFab = currentLook().id;
            setFabBand (1, 2, 28.0f, 0.0f, 1.0f, 24.0f, 0, 0.0f, false);
            setFabBand (2, 0, 110.0f, 1.5f, 1.0f, 12.0f, 0, 0.0f, false);
            setFabBand (3, 0, 320.0f, -2.0f, 1.4f, 12.0f, 0, -3.0f, false);
            setFabBand (4, 0, 2800.0f, 2.4f, 1.2f, 12.0f, 0, 0.0f, false);
            setFabBand (5, 3, 11000.0f, 1.6f, 1.0f, 12.0f, 4, 0.0f, false);
            setFabBand (6, 0, 6800.0f, 0.0f, 2.5f, 12.0f, 0, -4.0f, true);
            for (const char* lookId : { "studio-night", "paper-atelier", "high-contrast", "linen", "sea-glass" })
            {
                setLook (lookId, false);
                shootFab (juce::String ("mr-fab-pi-100-") + lookId, 1.0f, 3, false);
            }
            setLook ("studio-night", false);
            shootFab ("mr-fab-pi-75-studio-night", 0.75f, 3, false);
            for (const char* lookId : { "studio-night", "paper-atelier" })
            {
                setLook (lookId, false);
                shootFab (juce::String ("mr-fab-pi-50-compact-") + lookId, 0.5f, 3, false);
            }
            setLook ("studio-night", false);
            setFab ("pianoVisible", 1.0f);
            shootFab ("mr-fab-pi-piano-studio-night", 1.0f, 1, false);
            setFab ("pianoVisible", 0.0f);
            setFab ("processingMode", 2.0f);
            setFab ("linearResolution", 2.0f);
            shootFab ("mr-fab-pi-spectral-studio-night", 1.0f, 5, false);
            shootFab ("mr-fab-pi-instance-list-studio-night", 1.0f, 3, true);
            setFab ("processingMode", 1.0f);
            setFab ("active", 0.0f);
            shootFab ("mr-fab-pi-bypassed-studio-night", 1.0f, 3, false);

            if (auto help = MrFabPiView::createHelpContent (720, 640))
            {
                addAndMakeVisible (*help);
                help->setTopLeftPosition (24, 24);
                shoot ("mr-fab-pi-help-studio-night");
                removeChildComponent (help.get());
            }

            setLook (lookBeforeFab, false);
            song.mixer[1].effects = savedEffects;
            studio.changed();
        }

        // Mr. Soother (ADR-0193): the Spectrum Desk as a child so the capture includes it. Five looks at 100%, 75% and the
        // compact 50% header, the Preset Studio drawer, the Mastering Monitor, eight overlapping bands, a missing external
        // key ("Choose a key"), bypassed and the Help guide.
        {
            auto& song = studio.project();
            const auto savedEffects = song.mixer[1].effects;
            const auto sooId = song.addEffect (1, "mrSoother");
            auto setSoo = [&] (const juce::String& id, float v)
            {
                if (auto* fx = studio.project().findEffect (sooId))
                    fx->params[id.toStdString()] = v;
            };
            auto setSooBand = [&] (int band, int shape, float freq, float sens, float q, float slope)
            {
                const juce::String pre = "b" + juce::String (band).paddedLeft ('0', 2) + "_";
                setSoo (pre + "enabled", 1.0f);
                setSoo (pre + "shape", static_cast<float> (shape));
                setSoo (pre + "freq", freq);
                setSoo (pre + "sens", sens);
                setSoo (pre + "q", q);
                setSoo (pre + "slope", slope);
            };
            auto shootSoo = [&] (const juce::String& name, float scale, int selected, bool drawer, bool monitor, bool tilt, int keyOverride)
            {
                MrSootherView view (studio, sooId);
                view.setReducedMotion (true);
                view.setPreviewTelemetry (true);
                if (keyOverride >= 0)
                    view.setPreviewKeyStatus (static_cast<dsp::mrSoother::KeyStatus> (keyOverride));
                view.setPresetStudioOpen (drawer);
                view.setMonitorView (monitor);
                view.setTiltDrawerOpen (tilt);
                view.setSize (juce::roundToInt (static_cast<float> (MrSootherView::baseWidth) * scale),
                              juce::roundToInt (static_cast<float> (MrSootherView::baseHeight) * scale));
                view.selectBand (selected);
                addAndMakeVisible (view);
                view.setTopLeftPosition (24, 24);
                view.toFront (false);
                shoot (name);
                removeChildComponent (&view);
            };

            const auto lookBeforeSoo = currentLook().id;
            setSooBand (1, 0, 4800.0f, 5.0f, 1.35f, 12.0f);
            setSooBand (2, 0, 7200.0f, 3.0f, 1.7f, 12.0f);
            setSooBand (3, 1, 220.0f, 2.0f, 1.0f, 18.0f);
            setSoo ("depth", 62.0f);
            for (const char* lookId : { "studio-night", "paper-atelier", "high-contrast", "sea-glass", "linen" })
            {
                setLook (lookId, false);
                shootSoo (juce::String ("mr-soother-100-") + lookId, 1.0f, 0, false, false, false, -1);
            }
            setLook ("studio-night", false);
            shootSoo ("mr-soother-75-studio-night", 0.75f, 0, false, false, false, -1);
            for (const char* lookId : { "studio-night", "paper-atelier" })
            {
                setLook (lookId, false);
                shootSoo (juce::String ("mr-soother-50-compact-") + lookId, 0.5f, 0, false, false, false, -1);
            }
            setLook ("studio-night", false);
            shootSoo ("mr-soother-drawer-studio-night", 1.0f, 0, true, false, false, -1);
            shootSoo ("mr-soother-monitor-studio-night", 1.0f, 0, false, true, false, -1);
            shootSoo ("mr-soother-tilt-studio-night", 1.0f, 0, false, false, true, -1);
            {
                const float f8[] { 900.0f, 1150.0f, 1400.0f, 1750.0f, 2150.0f, 2700.0f, 3400.0f, 4300.0f };
                const float s8[] { 4.0f, -3.0f, 6.0f, 2.0f, 8.0f, -5.0f, 3.0f, 7.0f };
                for (int b = 0; b < 8; ++b)
                    setSooBand (b + 1, b % 3 == 2 ? 5 : 0, f8[b], s8[b], 1.0f + 0.4f * static_cast<float> (b % 4), 12.0f);
                shootSoo ("mr-soother-8-bands-studio-night", 1.0f, 4, false, false, false, -1);
                setSooBand (1, 0, 4800.0f, 5.0f, 1.35f, 12.0f);
                setSooBand (2, 0, 7200.0f, 3.0f, 1.7f, 12.0f);
                for (int b = 3; b <= 8; ++b)
                    setSoo ("b" + juce::String (b).paddedLeft ('0', 2) + "_enabled", 0.0f);
            }
            setSoo ("keyMode", 1.0f);
            shootSoo ("mr-soother-missing-key-studio-night", 1.0f, 0, false, false, false, static_cast<int> (dsp::mrSoother::KeyStatus::missing));
            setSoo ("keyMode", 0.0f);
            if (auto* fx = studio.project().findEffect (sooId))
                fx->bypassed = true;
            shootSoo ("mr-soother-bypassed-studio-night", 1.0f, 0, false, false, false, -1);
            if (auto* fx = studio.project().findEffect (sooId))
                fx->bypassed = false;

            if (auto help = MrSootherView::createHelpContent (720, 640))
            {
                addAndMakeVisible (*help);
                help->setTopLeftPosition (24, 24);
                shoot ("mr-soother-help-studio-night");
                removeChildComponent (help.get());
            }

            setLook (lookBeforeSoo, false);
            song.mixer[1].effects = savedEffects;
            studio.changed();
        }

        // The co-producer: first its empty state, then a scripted demo. The edits in the demo
        // are real tool calls on the song; the reply text is illustrative, not live model output.
        showDock (Dock::rack);
        assistantVisible = false;
        toggleAssistant();
        shoot ("04-co-producer-setup");
        for (const auto local : { false, true })
        {
            juce::PNGImageFormat png;
            juce::FileOutputStream out (folder.getChildFile (local ? "27-co-producer-local-model.png" : "28-co-producer-claude.png"));
            if (out.openedOk())
            {
                out.setPosition (0);
                out.truncate();
                png.writeImageToStream (assistant.settingsSnapshot (local), out);
            }
        }

        assistant.setDemoReady (true);
        assistant.addDemoEntry (0, "Add a pad that holds Am - F - C - G under the beat, one chord per bar, and sit it at -9 dB");
        assistant.addDemoEntry (1, "I'll add a pad synth, write the four chords into a new 4-bar pattern and place it alongside the drums.");
        auto& song = studio.project();
        studio.checkpoint();
        auto r1 = assistant::SongTools::run (song, "add_instrument", juce::JSON::parse (R"({"name": "Warm Pad", "type": "synth", "preset": "pad"})"));
        assistant.addDemoEntry (r1.ok ? 2 : 4, r1.ok ? r1.summary : r1.error);
        const auto padId = static_cast<juce::int64> (r1.data["id"]);
        auto r2 = assistant::SongTools::run (song, "add_pattern", juce::JSON::parse (R"({"name": "Pad chords", "length_bars": 4})"));
        assistant.addDemoEntry (r2.ok ? 2 : 4, r2.ok ? r2.summary : r2.error);
        const auto patId = static_cast<juce::int64> (r2.data["id"]);
        juce::String notes;
        const char* chords[][3] = { { "A3", "C4", "E4" }, { "F3", "A3", "C4" }, { "C3", "E3", "G3" }, { "G3", "B3", "D4" } };
        for (int bar = 0; bar < 4; ++bar)
            for (auto* key : chords[bar])
                notes << (notes.isEmpty() ? "" : ",") << "{\"key\":\"" << key << "\",\"start_beat\":" << bar * 4 << ",\"length_beats\":3.9,\"velocity\":80}";
        auto r3 = assistant::SongTools::run (song, "add_notes", juce::JSON::parse ("{\"pattern_id\":" + juce::String (patId) + ",\"instrument_id\":"
                                                                                  + juce::String (padId) + ",\"notes\":[" + notes + "]}"));
        assistant.addDemoEntry (r3.ok ? 2 : 4, r3.ok ? r3.summary : r3.error);
        auto r4 = assistant::SongTools::run (song, "add_track", juce::JSON::parse (R"({"name": "Pads"})"));
        assistant.addDemoEntry (r4.ok ? 2 : 4, r4.ok ? r4.summary : r4.error);
        auto r5 = assistant::SongTools::run (song, "place_pattern", juce::JSON::parse ("{\"track_id\":" + r4.data["id"].toString() + ",\"pattern_id\":"
                                                                                     + juce::String (patId) + ",\"start_bar\":1,\"repeat\":2}"));
        assistant.addDemoEntry (r5.ok ? 2 : 4, r5.ok ? r5.summary : r5.error);
        if (const auto* pad = song.findInstrument (static_cast<model::Id> (padId)))
        {
            auto r6 = assistant::SongTools::run (song, "set_mixer_channel", juce::JSON::parse ("{\"channel\":" + juce::String (pad->mixerChannel) + ",\"volume_db\":-9}"));
            assistant.addDemoEntry (r6.ok ? 2 : 4, r6.ok ? r6.summary : r6.error);
        }
        assistant.addDemoEntry (1, "Done. The pad plays Am, F, C and G for bars 1 to 8 on a new Pads track, at -9 dB on its own mixer channel.");
        assistant.addDemoEntry (5, "6 changes. Ctrl+Z undoes this request in one step.");
        render (0.0, 0.4);
        shoot ("05-co-producer");
        // Every look, with the co-producer conversation still open (screenshots only; not remembered).
        const auto savedLook = currentLook().id;
        int n = 6;
        for (const auto& look : shotLooks())
        {
            if (look.id == looks().front().id)
                continue;
            setLook (look.id, false);
            // Numbers 06-08 were taken before Afterglow (ADR-0077) arrived; it keeps its own.
            const auto number = look.id == "afterglow" ? juce::String ("65") : juce::String (n++).paddedLeft ('0', 2);
            shoot (number + "-look-" + look.id);
        }
        setLook (savedLook, false);

        // The song info form (ADR-0058) in every look, filled in, and once with missing fields.
        {
            model::SongInfo info;
            info[model::SongField::title] = "Door Half-Open";
            info[model::SongField::author] = "Danyel OZ";
            info[model::SongField::released] = "Single";
            info[model::SongField::key] = "D";
            info[model::SongField::dateRecorded] = "2026-11-26";
            (void) model::fillEmptyPeople (info, "Danielito C. Vizcayno");
            auto snapshot = [&folder] (juce::Component& c, const juce::String& name)
            {
                juce::PNGImageFormat png;
                juce::FileOutputStream out (folder.getChildFile (name + ".png"));
                if (out.openedOk())
                {
                    out.setPosition (0);
                    out.truncate();
                    png.writeImageToStream (c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f), out);
                }
            };
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                SongInfoDialog form (studio, nullptr, SongInfoDialog::Mode::newSong);
                form.setInfo (info);
                snapshot (form, "29-song-info-" + look.id);
            }
            setLook (savedLook, false);
            SongInfoDialog form (studio, nullptr, SongInfoDialog::Mode::newSong);   // edit mode saves partial info
            auto partial = info;
            for (const auto f : { model::SongField::beat, model::SongField::mastered, model::SongField::key, model::SongField::vocal })
                partial[f].clear();
            form.setInfo (partial);
            (void) form.confirm();   // incomplete: marks the missing fields and changes nothing
            snapshot (form, "30-song-info-missing-fields");
        }

        // The MIDI import dialog (ADR-0061): a two-part file, each part's sound to choose, in every look.
        {
            juce::MidiMessageSequence choir, drums;
            choir.addEvent (juce::MidiMessage::textMetaEvent (3, "Synth Choir"), 0);
            choir.addEvent (juce::MidiMessage::programChange (1, 54), 0);
            for (int bar = 0; bar < 64; bar += 2)
            {
                choir.addEvent (juce::MidiMessage::noteOn (1, 57 + bar % 5, (juce::uint8) 100), bar * 4 * 480);
                choir.addEvent (juce::MidiMessage::noteOff (1, 57 + bar % 5), bar * 4 * 480 + 960);
                drums.addEvent (juce::MidiMessage::noteOn (10, 36, (juce::uint8) 110), bar * 4 * 480);
                drums.addEvent (juce::MidiMessage::noteOff (10, 36), bar * 4 * 480 + 120);
            }
            juce::MidiFile midi;
            midi.setTicksPerQuarterNote (480);
            midi.addTrack (choir);
            midi.addTrack (drums);
            const auto file = folder.getChildFile ("Synth Choir.mid");
            if (juce::FileOutputStream out (file); out.openedOk())
            {
                out.setPosition (0);
                out.truncate();
                (void) midi.writeTo (out, 1);
            }
            MidiScan scan;
            if (scanMidiFile (file, scan).ok())
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    MidiImportDialog dialog (studio, file, scan, 0.0, model::invalidId);
                    juce::PNGImageFormat png;
                    juce::FileOutputStream out (folder.getChildFile ("34-midi-import-" + look.id + ".png"));
                    if (out.openedOk())
                    {
                        out.setPosition (0);
                        out.truncate();
                        png.writeImageToStream (dialog.createComponentSnapshot (dialog.getLocalBounds(), true, 1.0f), out);
                    }
                }
            setLook (savedLook, false);
            (void) file.deleteFile();
        }

        studio.undo();
        assistant.setDemoReady (false);
        assistantVisible = true;
        toggleAssistant();

        // Takes: three passes of a lead line over bars 1 to 4, comped from all three.
        {
            auto& s = studio.project();
            const auto before = s;
            model::Id lead = model::invalidId;
            for (const auto& inst : s.instruments)
                if (inst.preset == "lead")
                    lead = inst.id;
            if (lead == model::invalidId)
            {
                lead = s.addInstrument ("Lead", model::InstrumentKind::synth);
                s.findInstrument (lead)->preset = "lead";
            }
            const auto trackId = s.addTrack ("Lead vocal line");
            std::vector<model::Take> passes;
            const int melody[] { 69, 72, 74, 72, 69, 67, 69, 72, 76, 74, 72, 69, 67, 64, 67, 69 };
            for (int pass = 0; pass < 3 && lead != model::invalidId; ++pass)
            {
                const auto name = "Take " + std::to_string (pass + 1);
                const auto patternId = s.addPattern (name);
                auto* pattern = s.findPattern (patternId);
                pattern->lengthSteps = 64;   // 4 bars
                auto& line = pattern->notes[lead];
                for (int i = 0; i < 16; ++i)
                {
                    model::Note note;
                    note.id = s.newId();
                    note.startBeat = std::max (0.0, i + 0.04 * ((i * (pass + 3)) % 5) - 0.08);   // each pass a little different
                    note.lengthBeats = (i + pass) % 3 == 0 ? 0.9 : 0.45;
                    note.key = melody[i] + (pass == 1 && i % 4 == 3 ? 2 : 0) - (pass == 2 && i % 5 == 1 ? 3 : 0);
                    note.velocity = 0.6f + 0.1f * static_cast<float> (pass);
                    line.push_back (note);
                }
                model::Take take;
                take.name = name;
                model::Clip c;
                c.patternId = patternId;
                c.startBeat = 0.0;
                c.lengthBeats = 16.0;
                take.clips.push_back (c);
                passes.push_back (std::move (take));
            }
            const auto group = model::addTakes (s, trackId, 0.0, 16.0, std::move (passes));
            if (auto* g = model::findTakeGroup (s, trackId, group); g != nullptr && g->takes.size() == 3)
            {
                const auto t1 = g->takes[0].id, t2 = g->takes[1].id;
                model::setComp (s, trackId, group, 0.0, 6.0, t1);
                model::setComp (s, trackId, group, 10.0, 13.0, t2);
            }
            studio.checkpointFrom (before);
            studio.selectTrack (trackId);
            showDock (Dock::takes);
            render (2.0, 0.3);
            shoot ("17-takes-comping");
            studio.undo();
        }

        // Controller lane: a mod wheel swell drawn under the bassline.
        for (const auto& p : studio.project().patterns)
            if (p.name == "Bassline")
            {
                studio.selectPattern (p.id);
                studio.checkpoint();
                auto* pattern = studio.project().findPattern (p.id);
                auto& lane = pattern->controls[studio.selectedInstrument()][1];
                const auto length = pattern->lengthBeats();
                lane = model::controlLine (0.0, 0.0f, length * 0.5, 0.85f, 0.25);
                const auto fall = model::controlLine (length * 0.5, 0.85f, length, 0.2f, 0.25);
                model::replaceControlRange (lane, length * 0.5, length + 1.0, fall);
                studio.changed();
                pianoRoll.showLane (1);
                showDock (Dock::pianoRoll);
                render (12.0, 0.4);
                shoot ("18-cc-lane");
                pianoRoll.showLane (-1);
                studio.undo();
                break;
            }

        // General MIDI: a drum kit with a groove in the piano roll (drum names on the rows).
        {
            auto& s = studio.project();
            const auto before = s;
            const auto kitId = s.addInstrument ("Standard kit", model::InstrumentKind::soundfont);
            s.findInstrument (kitId)->bank = model::gm::drumBank;
            const auto strings = s.addInstrument ("String Ensemble 1", model::InstrumentKind::soundfont);
            s.findInstrument (strings)->program = 48;
            const auto patternId = s.addPattern ("GM groove");
            auto* pattern = s.findPattern (patternId);
            auto& hits = pattern->notes[kitId];
            for (int i = 0; i < 16; ++i)
            {
                const auto beat = i * 0.25;
                hits.push_back ({ s.newId(), beat, 0.25, 42, i % 2 == 0 ? 0.8f : 0.55f });   // closed hat
                if (i % 8 == 0 || i == 10)
                    hits.push_back ({ s.newId(), beat, 0.25, 36, 0.95f });                    // kick
                if (i % 8 == 4)
                    hits.push_back ({ s.newId(), beat, 0.25, 38, 0.9f });                     // snare
            }
            hits.push_back ({ s.newId(), 0.0, 0.5, 49, 0.8f });                               // crash
            for (const int key : { 57, 60, 64 })
                pattern->notes[strings].push_back ({ s.newId(), 0.0, 4.0, key, 0.6f });
            s.changed();
            studio.checkpointFrom (before);
            studio.selectPattern (patternId);
            studio.selectInstrument (kitId);
            pianoRoll.showInstrument (kitId);
            showDock (Dock::pianoRoll);
            render (0.0, 0.2);
            shoot ("21-general-midi-drum-names");
            showDock (Dock::rack);
            shoot ("22-general-midi-rack");
            studio.undo();
        }

        // Audio editor: a short guitar-like phrase on its own track, a range selected.
        {
            const auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Music Studio screenshot phrase.wav");
            constexpr double rate = 48000.0;
            juce::AudioBuffer<float> phrase (2, static_cast<int> (rate * 4.0));
            phrase.clear();
            const double onsets[] { 0.0, 0.5, 0.75, 1.25, 2.0, 2.5, 3.0 };
            const double pitch[] { 196.0, 246.9, 293.7, 246.9, 220.0, 261.6, 329.6 };
            for (size_t k = 0; k < std::size (onsets); ++k)
            {
                const auto start = static_cast<int> (onsets[k] * rate);
                for (int i = start; i < phrase.getNumSamples(); ++i)
                {
                    const auto t = (i - start) / rate;
                    const auto v = static_cast<float> (0.55 * std::exp (-t * 3.2) * std::sin (juce::MathConstants<double>::twoPi * pitch[k] * t)
                                                       * (1.0 + 0.3 * std::sin (juce::MathConstants<double>::twoPi * pitch[k] * 2.0 * t)));
                    phrase.addSample (0, i, v);
                    phrase.addSample (1, i, v * 0.92f);
                }
            }
            if (writeFloatWav (wav, phrase, rate).ok())
            {
                auto& s = studio.project();
                const auto before = s;
                const auto trackId = s.addTrack ("Guitar");
                const auto clipId = s.addAudioClip (trackId, wav.getFullPathName().toStdString(), 0.0, 4.0 * s.bpm / 60.0);
                studio.checkpointFrom (before);
                studio.selectTrack (trackId);
                studio.selectClip (clipId);
                showDock (Dock::audio);
                audioEditor.setSelection (2.0, 2.9);
                render (0.0, 0.2);
                shoot ("20-audio-editor");
                studio.undo();

                // Sampler channel (ADR-0065): the phrase dropped on the rack, soloed, length dragged to 24 steps.
                const auto before2 = s;
                const auto samplerId = instrumentpicker::addFromSpec (studio, "sample:" + wav.getFullPathName());
                if (auto* sampler = s.findInstrument (samplerId))
                {
                    sampler->solo = true;
                    sampler->sampler.cutGroup = 1;
                    if (auto* pattern = s.findPattern (studio.selectedPattern()))
                    {
                        pattern->lengthSteps = 24;
                        for (auto& [inst, lane] : pattern->steps)
                            lane.resize (24, 0);
                        model::rack::fillEach (s, pattern->id, samplerId, 8);
                    }
                    s.changed();
                    studio.checkpointFrom (before2);
                    studio.selectInstrument (samplerId);
                    showDock (Dock::rack);
                    render (0.0, 0.2);
                    shoot ("38-sampler-rack");
                    studio.undo();
                }
                wav.deleteFile();
            }
        }

        // Browser (ADR-0066): a sample folder searched with the query language, a starred file,
        // tags, the Starred and Song tabs, and the F8 plugin picker, in every look. The starred
        // items are set in memory only, so the user's own browser.json is never touched.
        {
            const auto sampleDir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Music Studio screenshot samples");
            sampleDir.getChildFile ("Drums").createDirectory();
            constexpr double rate = 48000.0;
            const char* names[] { "Kick 808 long", "Kick punchy", "Kick loop 120", "Snare tight", "Clap wide", "Hat closed 01", "Hat closed 02" };
            for (const auto* name : names)
            {
                juce::AudioBuffer<float> hit (1, static_cast<int> (rate * 0.3));
                for (int i = 0; i < hit.getNumSamples(); ++i)
                    hit.setSample (0, i, static_cast<float> (0.6 * std::exp (-i / (rate * 0.05)) * std::sin (i * 0.02)));
                (void) writeFloatWav (sampleDir.getChildFile ("Drums").getChildFile (juce::String (name) + ".wav"), hit, rate);
            }
            const auto foldersBefore = studio.folders();
            auto withSamples = foldersBefore;
            withSamples.samples.add (sampleDir.getFullPathName());
            studio.setFolders (withSamples);
            browser.rescan();

            const auto libraryBefore = studio.browserLibrary();
            auto& lib = studio.browserLibrary();
            const auto kick = "audio:" + sampleDir.getChildFile ("Drums/Kick punchy.wav").getFullPathName();
            lib.setStarred (kick, true);
            lib.setTags (kick, { "punchy", "trap" });
            lib.setStarred ("builtin:synth:pad", true);
            lib.setStarred ("builtin:gm:0:0", true);

            const auto lookBefore = currentLook().id;
            showDock (Dock::rack);
            browser.setSearchText ("kick -loop OR snare");
            render (0.0, 0.1);
            shoot ("39-browser-search");
            browser.setSearchText ({});
            browser.setTab (BrowserPanel::Tab::starred);
            shoot ("40-browser-starred");
            browser.setTab (BrowserPanel::Tab::song);
            shoot ("41-browser-song");
            browser.setTab (BrowserPanel::Tab::all);

            pluginPicker.open();
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                pluginPicker.repaint();
                shoot ("42-plugin-picker-" + look.id);
            }
            setLook (lookBefore, false);
            pluginPicker.close();

            lib = libraryBefore;
            studio.setFolders (foldersBefore);
            browser.rescan();
            sampleDir.deleteRecursively();
        }

        // Looper: three loaded pads (two playing), one armed for recording.
        {
            const auto loopFolder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Music Studio screenshot loops");
            loopFolder.createDirectory();
            constexpr double rate = 48000.0;
            const auto barSeconds = studio.project().beatsPerBar() * 60.0 / studio.project().bpm;
            auto makeLoop = [&] (const juce::String& name, double hz, int hitsPerBar)
            {
                juce::AudioBuffer<float> loop (2, static_cast<int> (rate * barSeconds * 2.0));
                loop.clear();
                const auto hits = hitsPerBar * 2;
                for (int k = 0; k < hits; ++k)
                {
                    const auto start = static_cast<int> (k * loop.getNumSamples() / hits);
                    for (int i = start; i < loop.getNumSamples(); ++i)
                    {
                        const auto t = (i - start) / rate;
                        const auto v = static_cast<float> (0.4 * std::exp (-t * 9.0) * std::sin (juce::MathConstants<double>::twoPi * hz * t));
                        loop.addSample (0, i, v);
                        loop.addSample (1, i, v);
                    }
                }
                const auto file = loopFolder.getChildFile (name + ".wav");
                return writeFloatWav (file, loop, rate).ok() ? file : juce::File();
            };
            const auto before = studio.project();
            const auto bass = makeLoop ("Bass groove", 55.0, 4);
            const auto keys = makeLoop ("Keys stabs", 330.0, 2);
            const auto perc = makeLoop ("Shaker", 2400.0, 8);
            if (bass.existsAsFile() && keys.existsAsFile() && perc.existsAsFile())
            {
                (void) studio.looperLoadFile (0, bass);
                (void) studio.looperLoadFile (1, keys);
                (void) studio.looperLoadFile (2, perc);
                studio.looperSetChannel (1, std::min (2, static_cast<int> (studio.project().mixer.size()) - 1));
                showDock (Dock::looper);
                player.stop();
                player.looperLaunch (0);
                player.looperLaunch (1);
                (void) player.looperRecord (3, 8.0, 0);
                render (0.0, 1.3);
                shoot ("23-looper");
                player.looperCancelRecording();
                player.looperReleaseRecording();
                player.looperStopAll();
                render (1.3, 0.1);
                studio.checkpointFrom (before);
                studio.undo();   // back to the song as it was
            }
            loopFolder.deleteRecursively();
        }

        // Score: a four-bar piano part (melody with beams, ties and accidentals over left-hand chords).
        {
            auto& s = studio.project();
            const auto before = s;
            const auto piano = s.addInstrument ("Piano", model::InstrumentKind::synth);
            const auto patternId = s.addPattern ("Piano part");
            if (auto* pat = s.findPattern (patternId))
            {
                pat->lengthSteps = 64;
                auto& partNotes = pat->notes[piano];
                auto add = [&partNotes, &s] (double start, double length, int key)
                {
                    model::Note note;
                    note.id = s.newId();
                    note.startBeat = start;
                    note.lengthBeats = length;
                    note.key = key;
                    partNotes.push_back (note);
                };
                // Right hand
                const double melody[][3] { { 0, 1.5, 76 }, { 1.5, 0.5, 74 }, { 2, 0.5, 72 }, { 2.5, 0.5, 74 }, { 3, 1.5, 76 },
                                           { 4.5, 0.25, 79 }, { 4.75, 0.25, 78 }, { 5, 0.5, 76 }, { 5.5, 0.5, 74 }, { 6, 2, 72 },
                                           { 8, 0.5, 69 }, { 8.5, 0.5, 71 }, { 9, 0.5, 72 }, { 9.5, 0.5, 74 }, { 10, 1, 76 }, { 11, 1, 80 },
                                           { 12, 3, 81 }, { 15, 1, 79 } };
                for (const auto& m : melody)
                    add (m[0], m[1], static_cast<int> (m[2]));
                // Left hand
                const int leftHand[][3] { { 48, 55, 64 }, { 43, 50, 59 }, { 45, 52, 60 }, { 41, 48, 57 } };
                for (int b = 0; b < 4; ++b)
                    for (const auto k : leftHand[b])
                        add (b * 4.0, 4.0, k);
            }
            studio.checkpointFrom (before);
            studio.selectPattern (patternId);
            studio.selectInstrument (piano);
            showDock (Dock::score);
            shoot ("24-score");
            studio.undo();
        }

        // Chords (ADR-0070): a chord lane in C major with a borrowed and a secondary chord, a
        // part written from it, and the Chords tab with a chord selected, in every look.
        {
            namespace h = model::harmony;
            const auto before = studio.project();
            auto& cs = studio.project();
            cs.info[model::SongField::key] = "C";
            cs.chords.clear();
            cs.chordParts.clear();
            auto g = h::diatonic (4);
            g.bass = 11;
            auto f = h::diatonic (3, 4);
            model::ChordSymbol e;
            e.secondaryOf = 5;
            e.notes = 4;
            const model::ChordSymbol lane[] { h::diatonic (0), g, h::diatonic (5), f, h::diatonic (1, 4), e,
                                              h::borrowed (5, h::Borrow::parallel), h::borrowed (6, h::Borrow::parallel) };
            double at = 0.0;
            for (const auto& c : lane)
            {
                h::placeChord (cs, c, at, cs.beatsPerBar());
                at += cs.beatsPerBar();
            }
            model::Id keys = model::invalidId;
            for (const auto& inst : cs.instruments)
                if (inst.kind == model::InstrumentKind::synth && inst.name == "Keys")
                    keys = inst.id;
            if (keys != model::invalidId)
                h::writePart (cs, keys, h::PartStyle::block);
            cs.chordLaneShown = true;
            studio.checkpointFrom (before);
            studio.changed();
            studio.selectChord (cs.chords[3].id);
            showDock (Dock::chords);
            const auto chordsLook = currentLook().id;
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                shoot ("48-chords-" + look.id);
            }

            // Chord ideas (ADR-0073): Next in every look, the other pages in two. Counts and a saved
            // progression are put in memory only; the user's own files are never read or written.
            studio.keepProgressionsInMemory();
            studio.setYourChordMoves ({ { "IV>I", 9 }, { "IV>V", 14 }, { "IV>vi", 4 } }, 6);
            {
                model::harmony::Progression mine;
                mine.name = "vi IV I V";
                mine.feel = "From Door Half-Open";
                mine.tags = model::harmony::tagChorus;
                mine.chords = { model::harmony::diatonic (5), model::harmony::diatonic (3), model::harmony::diatonic (0), model::harmony::diatonic (4) };
                (void) studio.saveProgression (mine);
            }
            chordsView.showPage (ChordsView::Page::next);
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                shoot ("53-chords-next-" + look.id);
            }
            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                chordsView.showPage (ChordsView::Page::progressions);
                shoot (juce::String ("54-chords-progressions-") + id);
                chordsView.showPage (ChordsView::Page::voicings);
                shoot (juce::String ("55-chords-voicings-") + id);
                chordsView.showPage (ChordsView::Page::bass);
                shoot (juce::String ("56-chords-bass-") + id);
            }
            chordsView.showPage (ChordsView::Page::pads);

            // Keys and scales (ADR-0074): a key change at bar 5 that keeps the sound, a transpose,
            // the Key panel, and the piano roll's chord strip.
            {
                namespace h = model::harmony;
                const auto beforeKeys = studio.project();
                auto& ks = studio.project();
                (void) h::setKeyFrom (ks, 4.0 * ks.beatsPerBar(), *model::scale::parseSongKey ("D Dorian"), h::KeepMode::shape);
                ks.transpose = -2;
                (void) h::updateParts (ks);
                studio.checkpointFrom (beforeKeys);
                studio.changed();
                studio.selectChord (ks.chords[5].id);
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    shoot ("57-key-change-" + look.id);
                }
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    KeyPanel panel (studio, ks.chords[5].beat);
                    panel.choose (*model::scale::parseSongKey ("A Dorian"));
                    const auto image = panel.createComponentSnapshot (panel.getLocalBounds(), true, 1.0f);
                    juce::PNGImageFormat png;
                    juce::FileOutputStream out (folder.getChildFile ("58-key-panel-" + look.id + ".png"));
                    if (out.openedOk())
                    {
                        out.setPosition (0);
                        out.truncate();
                        png.writeImageToStream (image, out);
                    }
                }
                if (! ks.chordParts.empty())
                {
                    studio.selectInstrument (ks.chordParts.front().instrument);
                    studio.selectPattern (ks.chordParts.front().pattern);
                    showDock (Dock::pianoRoll);
                    for (const auto* id : { "studio-night", "paper-atelier" })
                    {
                        setLook (id, false);
                        shoot (juce::String ("59-pianoroll-chords-") + id);
                    }
                    showDock (Dock::chords);
                }

                // Lyrics lane (ADR-0076): a verse placed a line per bar under the chords.
                (void) model::lyrics::placeText (ks, "I left the door half open\nso the hallway light could stay\n"
                                                     "every step you never took\nstill echoes on the way", 0.0, 1);
                (void) model::lyrics::placeLine (ks, 4.0 * ks.beatsPerBar(), 2.0 * ks.beatsPerBar(), "and I'm still here");
                ks.lyricsLaneShown = true;
                studio.changed();
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    shoot ("64-lyrics-lane-" + look.id);
                }
                studio.undo();
            }

            setLook (chordsLook, false);
            studio.undo();
            studio.selectChord (model::invalidId);
        }

        // Arrangements, clip groups and the picker panel (ADR-0072), in every look.
        {
            auto before = studio.project();
            auto& song = studio.project();
            model::arrangements::rename (song, 0, "Album version");
            model::arrangements::add (song, "Radio edit", true);
            std::vector<model::Id> pair;
            for (const auto& track : song.tracks)
            {
                for (const auto& clip : track.clips)
                    if (pair.size() < 2)
                        pair.push_back (clip.id);
                if (pair.size() == 2)
                    break;
            }
            model::arrangements::group (song, pair);
            studio.checkpointFrom (before);
            studio.changed();
            showDock (Dock::rack);
            if (! arrangement.pickerVisible())
                arrangement.togglePicker();
            arrangement.setSelection (pair);
            const auto pickerLook = currentLook().id;
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                shoot ("49-picker-groups-" + look.id);
            }
            setLook (pickerLook, false);
            arrangement.setSelection ({});
            arrangement.togglePicker();
            studio.undo();
        }

        // FL plan step 7 (ADR-0075): main swing in the transport and a 3/4 pattern in the rack, in
        // every look; the tap tempo panel, the undo history list and the export tail choice.
        {
            auto png = [&folder] (juce::Component& c, const juce::String& name)
            {
                juce::PNGImageFormat format;
                juce::FileOutputStream out (folder.getChildFile (name + ".png"));
                if (out.openedOk())
                {
                    out.setPosition (0);
                    out.truncate();
                    format.writeImageToStream (c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f), out);
                }
            };
            auto before = studio.project();
            studio.project().swing = 0.3;
            (void) model::groove::setPatternMeter (studio.project(), studio.selectedPattern(), { 3, 4 });
            studio.checkpointFrom (before);
            studio.changed();
            showDock (Dock::rack);
            const auto stepLook = currentLook().id;
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                shoot ("60-swing-and-pattern-meter-" + look.id);
            }
            setLook (stepLook, false);

            if (auto tap = transport.tapTempoForSnapshot())
                png (*tap, "61-tap-tempo");

            historyMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&transport)
                                             .withTargetScreenArea (transport.getScreenBounds().removeFromLeft (360).removeFromBottom (4)),
                                         [] (int) {});
            for (int i = juce::Desktop::getInstance().getNumComponents(); --i >= 0;)
                if (auto* c = juce::Desktop::getInstance().getComponent (i); c != nullptr && c != getTopLevelComponent() && c->isShowing()
                                                                                 && (setupWindow == nullptr || c != setupWindow.get()))
                {
                    png (*c, "62-undo-history");
                    break;
                }
            juce::PopupMenu::dismissAllActiveMenus();

            {
                ExportDialog dialog (studio, nullptr);
                png (dialog, "63-export-tail");
            }
            studio.undo();
        }

        // Setup: every page in the first look, and the Audio page in every look.
        {
            auto shootSetup = [&] (SetupWindow::Page page, const juce::String& name)
            {
                showSetup (page);
                auto& content = setupWindow->content();
                content.setSize (900, 760);
                const auto image = content.createComponentSnapshot (content.getLocalBounds(), true, 1.0f);
                juce::PNGImageFormat png;
                juce::FileOutputStream out (folder.getChildFile (name + ".png"));
                if (out.openedOk())
                {
                    out.setPosition (0);
                    out.truncate();
                    png.writeImageToStream (image, out);
                }
            };
            shootSetup (SetupWindow::Page::audio, "29-setup-audio");
            shootSetup (SetupWindow::Page::midi, "30-setup-midi");
            shootSetup (SetupWindow::Page::files, "31-setup-files");
            shootSetup (SetupWindow::Page::thirdPartyPlugins, "31b-setup-third-party-plugins");
            // Compact 760x520 layout check & Quarantine tab entry point (ADR-0149 Addendum).
            {
                showSetup (SetupWindow::Page::thirdPartyPlugins);
                auto& content = setupWindow->content();
                content.setSize (760, 520);
                const auto compactImg = content.createComponentSnapshot (content.getLocalBounds(), true, 1.0f);
                juce::PNGImageFormat pngFmt;
                if (juce::FileOutputStream out (folder.getChildFile ("31c-setup-third-party-compact.png")); out.openedOk())
                {
                    out.setPosition (0);
                    out.truncate();
                    pngFmt.writeImageToStream (compactImg, out);
                }
                showSetupThirdPartyTab (3);
                content.setSize (900, 760);
                const auto qImg = content.createComponentSnapshot (content.getLocalBounds(), true, 1.0f);
                if (juce::FileOutputStream out (folder.getChildFile ("31d-setup-third-party-quarantine.png")); out.openedOk())
                {
                    out.setPosition (0);
                    out.truncate();
                    pngFmt.writeImageToStream (qImg, out);
                }
                // Synthetic confirmation dialog preview (never targets a real installed plugin).
                engine::PluginRemovalEligibility synth;
                synth.name = "Orbit Delay";
                synth.vendor = "Orbit Audio";
                synth.version = "2.1.0";
                synth.format = "VST3";
                synth.statusLabel = "Quarantined";
                synth.path = "D:\\Audio\\Plugins\\Orbit Delay.vst3";
                synth.failureOrQuarantineReason = "Crashed during isolated scan";
                synth.songSlots.push_back ({ "Mixer Channel 2, Slot 1", false, false });
                synth.songSlots.push_back ({ "Mixer Channel 5, Slot 2", false, false });
                synth.siblingFormatPaths.add ("CLAP: D:\\Audio\\Plugins\\Orbit Delay.clap");
                const auto body = engine::formatRemovalConfirmationText (engine::PluginRemovalAction::moveToTrash, synth,
                                                                         engine::PluginRemovalOsAdapter::platformDefault().trashDisplayName());
                juce::AlertWindow confirmPreview ("Move Orbit Delay to the " + engine::PluginRemovalOsAdapter::platformDefault().trashDisplayName() + "?",
                                                  body, juce::MessageBoxIconType::WarningIcon);
                confirmPreview.addButton ("Cancel", 0);
                confirmPreview.addButton ("Move to " + engine::PluginRemovalOsAdapter::platformDefault().trashDisplayName(), 1);
                confirmPreview.setLookAndFeel (&getLookAndFeel());
                const auto cImg = confirmPreview.createComponentSnapshot (confirmPreview.getLocalBounds(), true, 1.0f);
                if (juce::FileOutputStream out (folder.getChildFile ("31e-setup-third-party-remove-confirm.png")); out.openedOk())
                {
                    out.setPosition (0);
                    out.truncate();
                    pngFmt.writeImageToStream (cImg, out);
                }
                showSetupThirdPartyTab (0);
            }
            shootSetup (SetupWindow::Page::localAi, "32-setup-local-ai");
            const auto savedSetupLook = currentLook().id;
            for (const auto& look : shotLooks())
                if (look.id != looks().front().id)
                {
                    setLook (look.id, false);
                    shootSetup (SetupWindow::Page::audio, "33-setup-audio-" + look.id);
                }
            setLook (savedSetupLook, false);
            setupWindow->setVisible (false);
        }

        // New song, Empty (ADR-0062): only the master is left. Then the add-track menu, and an
        // instrument track made from it. Last, because it replaces the demo song.
        {
            studio.newSong (false, {});
            showDock (Dock::mixer);
            shoot ("34-new-song-empty-mixer");
            showDock (Dock::rack);
            shoot ("35-new-song-empty-rack");

            juce::PopupMenu menu;
            arrangement.fillAddTrackMenu (menu, 1);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&arrangement).withTargetScreenArea (
                                    arrangement.getScreenBounds().removeFromTop (40).removeFromRight (120)),
                                [] (int) {});
            for (int i = juce::Desktop::getInstance().getNumComponents(); --i >= 0;)
                if (auto* c = juce::Desktop::getInstance().getComponent (i); c != nullptr && c != getTopLevelComponent() && c->isShowing()
                                                                                 && (setupWindow == nullptr || c != setupWindow.get()))
                {
                    juce::PNGImageFormat png;
                    juce::FileOutputStream out (folder.getChildFile ("36-add-track-menu.png"));
                    if (out.openedOk())
                    {
                        out.setPosition (0);
                        out.truncate();
                        png.writeImageToStream (c->createComponentSnapshot (c->getLocalBounds(), true, 1.0f), out);
                    }
                    break;
                }
            juce::PopupMenu::dismissAllActiveMenus();

            (void) arrangement.addInstrumentTrack ("gm:0:0");
            showDock (Dock::rack);
            shoot ("37-instrument-track");
        }

        // Guides (ADR-0077): the list and the Mastering guide with its first step done, in every look.
        {
            const auto before = studio.project();
            const auto guideLook = currentLook().id;
            showDock (Dock::mixer);
            runGuideAction ("addMasterEffect:eq");
            showGuide ("");
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                shoot ("66-guides-" + look.id);
            }
            showGuide ("mastering");
            guides.expandStep (1);
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                shoot ("67-guide-mastering-" + look.id);
            }
            // The Master tab (ADR-0078): the song measured through an EQ and a limiter, beside a
            // made-up reference that is a little brighter and has more sub.
            runGuideAction ("addMasterEffect:limiter");
            guides.expandStep (3);
            // A made-up loop with bass, chords and hats, so the meters have something to read.
            const auto loopFile = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Music Studio screenshot master loop.wav");
            {
                constexpr double rate = 48000.0;
                juce::AudioBuffer<float> loop (2, static_cast<int> (rate * 8.0));
                juce::Random rng (11);
                const double chord[] { 220.0, 277.2, 329.6 };
                for (int i = 0; i < loop.getNumSamples(); ++i)
                {
                    const auto t = i / rate;
                    const auto beatPos = std::fmod (t, 0.5);
                    auto l = 0.35 * std::sin (juce::MathConstants<double>::twoPi * 55.0 * t) * std::exp (-beatPos * 4.0);
                    auto r = l;
                    for (size_t k = 0; k < std::size (chord); ++k)
                    {
                        const auto v = 0.08 * std::sin (juce::MathConstants<double>::twoPi * chord[k] * t);
                        l += v * (k == 0 ? 1.0 : 0.7);
                        r += v * (k == 2 ? 1.0 : 0.7);
                    }
                    const auto hat = std::fmod (t + 0.25, 0.5) < 0.03 ? 0.12 * (rng.nextFloat() * 2.0 - 1.0) : 0.0;
                    loop.setSample (0, i, static_cast<float> (l + hat * 0.8));
                    loop.setSample (1, i, static_cast<float> (r + hat));
                }
                if (writeFloatWav (loopFile, loop, rate).ok())
                {
                    auto& s = studio.project();
                    const auto t = s.addTrack ("Loop");
                    const auto beats = 8.0 * s.bpm / 60.0;
                    for (int k = 0; k < 3; ++k)
                        (void) s.addAudioClip (t, loopFile.getFullPathName().toStdString(), beats * k, beats);
                    studio.changed();
                }
            }
            showDock (Dock::master);
            masterView.measure();
            masterView.waitForMeasure();
            auto ref = masterView.masterMeasure();
            if (ref.valid)
            {
                ref.integratedLufs += 1.0f;
                for (size_t b = 0; b < ref.bandDb.size(); ++b)
                    ref.bandDb[b] = juce::jlimit (-36.0f, 0.0f, ref.bandDb[b] + (b == 0 ? 4.0f : b >= 5 ? 3.0f : -0.5f));
                masterView.setMeasures (masterView.masterMeasure(), ref, "Night Drive (mine)");
            }
            render (0.0, 8.0);   // live loudness (ADR-0211) reads what plays
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                shoot ("68-master-" + look.id);
            }
            setLook (guideLook, false);
            toggleGuides();
            shoot ("69-master-wide");   // the whole width, details under each check
            masterView.matchTarget();   // the same song brought to its target (ADR-0212)
            masterView.waitForMeasure();
            render (0.0, 8.0);
            shoot ("69-master-matched");
            studio.undo();

            // Stage (ADR-0079): a band placed by role, one part not placed yet, two parts crowding.
            {
                auto& s = studio.project();
                for (const auto* name : { "Kick", "Snare", "Bass", "Lead vocal", "BGV 1", "BGV 2", "Acoustic gtr", "Electric gtr", "Pad", "Keys", "Field rec" })   // "Field rec" has no role: left unplaced (hollow)
                {
                    model::MixerChannel m;
                    m.name = name;
                    s.mixer.push_back (m);
                    const auto t = s.addTrack (name, model::TrackKind::audio);
                    s.findTrack (t)->mixerChannel = static_cast<int> (s.mixer.size()) - 1;
                }
                auto channelNamed = [&s] (const char* name)
                {
                    for (int c = 1; c < static_cast<int> (s.mixer.size()); ++c)
                        if (s.mixer[static_cast<size_t> (c)].name == name)
                            return c;
                    return -1;
                };
                (void) model::stage::placeAll (s);
                const auto keys = channelNamed ("Keys");
                const auto piano = channelNamed ("Acoustic Grand Piano");
                if (keys > 0 && piano > 0)   // Keys pushed onto the piano's spot: a crowded pair
                    (void) model::stage::place (s, keys, model::stage::placementOf (s, piano));
                studio.changed();
                showGuideView ("stage");
                mixer.selectChannel (channelNamed ("Pad"));
                showGuide ("stage");
                guides.expandStep (2);
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    shoot ("70-stage-" + look.id);
                }
                setLook (guideLook, false);
                toggleGuides();
                mixer.setStageMode (false);

                // Frequency (ADR-0080): the lead vocal's spectrum, a Studio EQ with a low cut, a dip and a
                // presence lift, its role zones, and the clashes it has with the pad and an electric guitar.
                const auto vocal = channelNamed ("Lead vocal");
                if (vocal > 0)
                {
                    (void) model::frequency::setLowCut (s, vocal, 90.0f);
                    auto& eqParams = s.mixer[static_cast<size_t> (vocal)].effects.front().params;
                    eqParams["f3"] = 320.0f; eqParams["g3"] = -3.0f; eqParams["q3"] = 1.4f;
                    eqParams["f5"] = 3200.0f; eqParams["g5"] = 2.0f; eqParams["q5"] = 0.9f;
                    studio.changed();
                    showGuideView ("frequency");
                    mixer.selectChannel (vocal);
                    // A sung note: harmonics of 196 Hz with a little breath, louder around the 3 kHz presence range.
                    std::vector<float> voice (4096);
                    juce::Random noise (7);
                    for (size_t i = 0; i < voice.size(); ++i)
                    {
                        double v = 0.0;
                        for (int h = 1; h <= 60; ++h)
                        {
                            const auto f = 196.0 * h;
                            const auto formant = 1.0 + 2.5 * std::exp (-std::pow (std::log2 (f / 3000.0), 2.0) * 4.0) + 1.5 * std::exp (-std::pow (std::log2 (f / 600.0), 2.0) * 3.0);
                            v += formant / h * std::sin (juce::MathConstants<double>::twoPi * f * static_cast<double> (i) / 48000.0 + h);
                        }
                        voice[i] = static_cast<float> (0.08 * v + 0.004 * (noise.nextFloat() - 0.5f));
                    }
                    mixer.frequencyView().holdSpectrum (voice, 48000.0);
                    std::vector<model::frequency::Clash> found;
                    if (const auto pad = channelNamed ("Pad"); pad > 0)
                        found.push_back ({ vocal, pad, { 250.0, 500.0 }, 0.72f });
                    if (const auto gtr = channelNamed ("Electric gtr"); gtr > 0)
                        found.push_back ({ vocal, gtr, { 2000.0, 4000.0 }, 0.41f });
                    mixer.frequencyView().showClashes (vocal, found);
                    mixer.frequencyView().selectHandle (4);   // band 3, the dip
                    showGuide ("frequency");
                    guides.expandStep (4);
                    for (const auto& look : shotLooks())
                    {
                        setLook (look.id, false);
                        shoot ("71-frequency-" + look.id);
                    }
                    setLook (guideLook, false);
                    toggleGuides();
                    mixer.setStageMode (false);
                }
            }

            // Studio Synth (ADR-0081): the lead's sound in the editor, a wide detuned supersaw with
            // the LFO on the cutoff, next to the synth guide at its unison step.
            if (std::none_of (studio.project().instruments.begin(), studio.project().instruments.end(),
                              [] (const model::Instrument& i) { return i.kind == model::InstrumentKind::synth; }))
                (void) studio.project().addInstrument ("Lead", model::InstrumentKind::synth);
            for (auto& inst : studio.project().instruments)
                if (inst.kind == model::InstrumentKind::synth)
                {
                    inst.preset = "supersaw";
                    auto patch = model::synth::presetPatch ("supersaw");
                    patch.lfoTarget = static_cast<float> (model::synth::LfoTarget::cutoff);
                    patch.lfoDepth = 0.25f;
                    patch.lfoRate = 0.5f;
                    inst.synth = patch;
                    studio.changed();
                    studio.selectInstrument (inst.id);
                    showDock (Dock::rack);
                    showGuide ("synth");
                    guides.expandStep (5);
                    const auto guideLook = currentLook().id;
                    for (const auto& look : shotLooks())
                    {
                        setLook (look.id, false);
                        SynthEditor editor (studio, inst.id);
                        const auto area = rack.getBoundsInParent().withTrimmedRight (guides.isVisible() ? guides.getWidth() : 0);
                        {
                            juce::CallOutBox box (editor, area.withSizeKeepingCentre (40, 40).translated (0, -area.getHeight() / 2 + 60), this);
                            render (0.0, 0.1);
                            shoot ("72-synth-" + look.id);
                        }
                    }
                    setLook (guideLook, false);
                    toggleGuides();
                    break;
                }

            // Beat guide (ADR-0082): a new pattern built with the guide's buttons, the guide at its
            // feel step over the rack, then the loop laid out as a song in the arrangement.
            {
                const auto beat = studio.project().addPattern ("First beat");
                studio.selectPattern (beat);
                studio.project().setTempo (88.0);
                studio.project().info[model::SongField::key] = "A minor";
                for (const auto* action : { "beatStarterKit", "beatBackbeat", "beatFillEighths", "beatFeel:laidBack" })
                    runGuideAction (action);
                showDock (Dock::rack);
                showGuide ("beat");
                guides.expandStep (3);
                const auto guideLook = currentLook().id;
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    shoot ("73-beat-" + look.id);
                }
                setLook (guideLook, false);
                runGuideAction ("beatBassFromKick");
                showDock (Dock::rack);
                runGuideAction ("beatBuildSong");
                guides.expandStep (6);
                shoot ("74-beat-song");
                toggleGuides();
            }
            studio.project() = before;
            loopFile.deleteFile();
            studio.changed();
        }

        // Automation clips (ADR-0085): a volume swell placed twice on the Automation track, the
        // second clip shortened from the left, and the curve editor open on the first, in every look.
        {
            auto before = studio.project();
            auto& song = studio.project();
            const auto keys = std::find_if (song.tracks.begin(), song.tracks.end(), [] (const model::Track& t) { return t.name == "Keys"; });
            const auto channel = keys != song.tracks.end() ? std::max (1, keys->mixerChannel) : 1;
            model::AutomationLane control;
            control.target = model::AutomationTarget::volume;
            control.channel = channel;
            const auto bar = song.beatsPerBar();
            const auto curve = model::autoclips::create (song, control, "Keys swell", 4.0 * bar,
                                                         { { 0.0, 0.2f, 0.0f }, { 2.0 * bar, 0.95f, 0.6f }, { 3.0 * bar, 0.8f, 0.0f }, { 4.0 * bar, 0.3f, -0.5f } });
            const auto track = model::autoclips::trackNamed (song, "Automation");
            const auto first = model::autoclips::place (song, track, curve, 0.0);
            const auto second = model::autoclips::place (song, track, curve, 4.0 * bar);
            if (auto* c = song.findClip (second))
                (void) model::editing::trimTo (song, *c, 5.0 * bar, 8.0 * bar);
            studio.checkpointFrom (before);
            studio.changed();
            showDock (Dock::rack);
            arrangement.setSelection ({ first });
            const auto clipsLook = currentLook().id;
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                AutomationClipEditor editor (studio, curve, first);
                const auto area = arrangement.getBoundsInParent();
                {
                    juce::CallOutBox box (editor, area.withSizeKeepingCentre (40, 40).translated (-area.getWidth() / 5, -area.getHeight() / 2 + 140), this);
                    shoot ("75-automation-clips-" + look.id);
                }
            }
            setLook (clipsLook, false);
            arrangement.setSelection ({});
            studio.undo();
        }

        // Clip launcher (ADR-0086): the demo's clips filled into slots and scene 1 launched, in every look.
        {
            auto before = studio.project();
            {
                // The demo song's tracks, so the grid has something in every row.
                const auto demo = model::Project::createDemo();
                auto& song = studio.project();
                song.instruments = demo.instruments;
                song.patterns = demo.patterns;
                song.tracks = demo.tracks;
                song.mixer = demo.mixer;
                song.automation.clear();
                song.automationClips.clear();
                song.keepPerformance = false;
                studio.changed();
            }
            (void) studio.fillLaunchSlots();
            player.setPlayheadBeat (0.0);
            showDock (Dock::looper);
            looper.showClips (true);
            studio.launchScene (0);
            const auto launcherLook = currentLook().id;
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                shoot ("76-clip-launcher-" + look.id);
            }
            setLook (launcherLook, false);
            player.stop();
            studio.finishPerformance();
            looper.showClips (false);
            studio.project() = before;
            studio.changed();
        }

        // Review 1 everyday fixes (ADR-0087): tracks at different heights, an audio clip with its
        // processing chips, Routing in the tracks' colours under it, in every look (77); the
        // mixer strip that stays on top, in every look (78).
        {
            auto before = studio.project();
            auto& song = studio.project();
            {
                const auto demo = model::Project::createDemo();   // a full song, as in 76
                song.instruments = demo.instruments;
                song.patterns = demo.patterns;
                song.tracks = demo.tracks;
                song.mixer = demo.mixer;
                song.automation.clear();
                song.automationClips.clear();
            }
            const auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Music Studio screenshot chips.wav");
            constexpr double rate = 48000.0;
            juce::AudioBuffer<float> audio (2, static_cast<int> (rate * 4.0));
            for (int i = 0; i < audio.getNumSamples(); ++i)
            {
                const auto t = i / rate;
                const auto v = static_cast<float> (0.5 * std::exp (-std::fmod (t, 0.5) * 6.0) * std::sin (juce::MathConstants<double>::twoPi * 220.0 * t));
                audio.setSample (0, i, v);
                audio.setSample (1, i, v * 0.9f);
            }
            if (writeFloatWav (wav, audio, rate).ok())
            {
                const auto trackId = song.addTrack ("Vocal take");
                const auto clipId = song.addAudioClip (trackId, wav.getFullPathName().toStdString(), 0.0, 4.0 * song.bpm / 60.0);
                if (auto* c = song.findClip (clipId))
                {
                    c->noteProcessing ("Normalize -1 dB");
                    c->noteProcessing ("Gain +6 dB");
                    c->noteProcessing ("Fade in");
                }
                if (auto* t = song.findTrack (trackId))
                    t->height = model::trackHeightLarge;
                if (! song.tracks.empty())
                    song.tracks.front().height = model::trackHeightSmall;
                if (song.mixer.size() > 3)
                {
                    (void) song.addEffect (2, "eq");
                    (void) song.addEffect (2, "compressor");
                    (void) song.addEffect (2, "saturator");
                    const auto bus = model::routing::addEffectsBus (song, "reverb", "Reverb");
                    if (bus > 0)
                        (void) model::routing::addSend (song, 2, bus, juce::Decibels::decibelsToGain (-9.0f));
                }
                studio.checkpointFrom (before);
                studio.changed();
                studio.selectTrack (trackId);
                arrangement.showRegion (song.tracks.front().id, 0.0, 8.0 * song.beatsPerBar());
                showDock (Dock::routing);
                const auto fixesLook = currentLook().id;
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    render (0.0, 0.2);
                    shoot ("77-everyday-fixes-" + look.id);
                }
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    const auto channel = song.mixer.size() > 3 ? 2 : 1;
                    FloatingStrip strip (studio, channel);
                    strip.setSize (FloatingStrip::width, strip.preferredHeight());
                    strip.tick();
                    const auto image = strip.createComponentSnapshot (strip.getLocalBounds(), true, 1.0f);
                    juce::PNGImageFormat png;
                    juce::FileOutputStream out (folder.getChildFile ("78-strip-on-top-" + look.id + ".png"));
                    if (out.openedOk())
                    {
                        out.setPosition (0);
                        out.truncate();
                        png.writeImageToStream (image, out);
                    }
                }
                setLook (fixesLook, false);
                studio.project() = before;
                studio.changed();
                wav.deleteFile();
            }
        }

        // Effect windows (ADR-0088): two built-in editors open together over the mixer, as
        // their windows sit side by side, in every look.
        {
            auto before = studio.project();
            auto& song = studio.project();
            {
                const auto demo = model::Project::createDemo();   // a full mixer behind the editors
                song.instruments = demo.instruments;
                song.patterns = demo.patterns;
                song.tracks = demo.tracks;
                song.mixer = demo.mixer;
            }
            if (song.mixer.size() > 2)
            {
                const auto comp = song.addEffect (2, "compressor");
                const auto eq = song.addEffect (2, "studioEq");
                studio.changed();
                showDock (Dock::mixer);
                const auto windowsLook = currentLook().id;
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    EffectEditor first (studio, comp), second (studio, eq);
                    for (auto* ed : { &first, &second })
                        addAndMakeVisible (ed);
                    const auto origin = mixer.getScreenPosition() - getScreenPosition();
                    first.setTopLeftPosition (origin.x + 180, origin.y - 260);
                    second.setTopLeftPosition (first.getRight() + 16, origin.y - 300);
                    render (0.0, 0.2);
                    shoot ("79-effect-windows-" + look.id);
                    removeChildComponent (&first);
                    removeChildComponent (&second);
                }
                setLook (windowsLook, false);
            }
            studio.project() = before;
            studio.changed();
        }

        // Tempo on import (ADR-0089): a drum loop at 92 BPM dropped into a 120 BPM song, its tempo
        // detected for real and the dialog asking what to do, over the arrangement with a record
        // track, in every look.
        {
            auto before = studio.project();
            auto& song = studio.project();
            {
                const auto demo = model::Project::createDemo();
                song.instruments = demo.instruments;
                song.patterns = demo.patterns;
                song.tracks = demo.tracks;
                song.mixer = demo.mixer;
                song.automation.clear();
                song.automationClips.clear();
            }
            const auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Drum loop.wav");
            constexpr double rate = 44100.0, loopBpm = 92.0;
            juce::AudioBuffer<float> audio (2, static_cast<int> (rate * 8.0));
            audio.clear();
            juce::Random noise (7);
            const auto beat = 60.0 / loopBpm;
            for (int i = 0; i < audio.getNumSamples(); ++i)
            {
                const auto t = i / rate;
                const auto inBeat = std::fmod (t, beat);
                const auto index = static_cast<int> (t / beat);
                auto v = (index % 2 == 0 ? 0.8 : 0.0) * std::exp (-inBeat * 18.0) * std::sin (juce::MathConstants<double>::twoPi * 55.0 * inBeat)
                       + (index % 2 == 1 ? 0.5 : 0.0) * std::exp (-inBeat * 25.0) * (noise.nextFloat() * 2.0 - 1.0)
                       + 0.15 * std::exp (-std::fmod (t, beat / 2.0) * 60.0) * (noise.nextFloat() * 2.0 - 1.0);
                audio.setSample (0, i, static_cast<float> (v));
                audio.setSample (1, i, static_cast<float> (v * 0.95));
            }
            if (writeFloatWav (wav, audio, rate).ok())
            {
                song.setTempo (120.0);
                const auto loopTrack = song.addTrack ("Drum loop");
                (void) model::routing::giveTrackChannel (song, loopTrack);
                const auto clipId = song.addAudioClip (loopTrack, wav.getFullPathName().toStdString(), 0.0, song.beatsForSeconds (0.0, 8.0));
                for (auto& t : song.tracks)
                    t.armed = false;
                (void) model::routing::addRecordTrack (song);
                studio.changed();
                studio.selectTrack (loopTrack);
                showDock (Dock::mixer);
                arrangement.showRegion (loopTrack, 0.0, 16.0);

                std::vector<float> mono (static_cast<size_t> (audio.getNumSamples()));
                for (int i = 0; i < audio.getNumSamples(); ++i)
                    mono[static_cast<size_t> (i)] = 0.5f * (audio.getSample (0, i) + audio.getSample (1, i));
                const auto estimate = dsp::tempo::detect (mono.data(), mono.size(), rate);
                const auto tempoLook = currentLook().id;
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    TempoImportDialog dialog (studio, clipId, estimate);
                    addAndMakeVisible (dialog);
                    dialog.setCentrePosition (getLocalBounds().getCentre().translated (0, -80));
                    render (0.0, 0.2);
                    shoot ("80-tempo-import-" + look.id);
                    removeChildComponent (&dialog);
                }
                setLook (tempoLook, false);
            }
            studio.project() = before;
            studio.changed();
            wav.deleteFile();
        }

        // Track groups (ADR-0090): three drum mics grouped as "Drums" (bus, links, folder), and
        // the Ctrl+G dialog for two vocal tracks, in every look.
        {
            auto before = studio.project();
            auto& song = studio.project();
            {
                const auto demo = model::Project::createDemo();
                song.instruments = demo.instruments;
                song.patterns = demo.patterns;
                song.tracks = demo.tracks;
                song.mixer = demo.mixer;
                song.automation.clear();
                song.automationClips.clear();
                song.trackGroups.clear();
            }
            const auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Music Studio screenshot mics.wav");
            constexpr double rate = 44100.0;
            juce::AudioBuffer<float> audio (1, static_cast<int> (rate * 8.0));
            for (int i = 0; i < audio.getNumSamples(); ++i)
            {
                const auto t = i / rate;
                audio.setSample (0, i, static_cast<float> (0.7 * std::exp (-std::fmod (t, 0.5) * 14.0) * std::sin (juce::MathConstants<double>::twoPi * 70.0 * t)));
            }
            if (writeFloatWav (wav, audio, rate).ok())
            {
                std::vector<model::Id> mics, vocals;
                for (const auto* name : { "Kick in", "Snare top", "Overheads", "Lead vocal", "Double" })
                {
                    const auto id = song.addTrack (name);
                    (void) model::routing::giveTrackChannel (song, id);
                    (void) song.addAudioClip (id, wav.getFullPathName().toStdString(), 4.0, song.beatsForSeconds (4.0, 8.0));
                    (std::string (name) == "Lead vocal" || std::string (name) == "Double" ? vocals : mics).push_back (id);
                }
                model::groups::Options o;
                o.name = "Drums";
                (void) model::groups::create (song, mics, o);
                studio.changed();
                studio.selectTrack (mics.front());
                showDock (Dock::mixer);
                arrangement.showRegion (song.trackGroups.empty() ? mics.front() : song.trackGroups.front().folder, 0.0, 24.0);
                const auto groupsLook = currentLook().id;
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    GroupDialog dialog (studio, vocals);
                    addAndMakeVisible (dialog);
                    dialog.setTopRightPosition (getWidth() - 40, 150);
                    render (0.0, 0.2);
                    shoot ("81-track-groups-" + look.id);
                    removeChildComponent (&dialog);
                }
                setLook (groupsLook, false);
            }
            studio.project() = before;
            studio.changed();
            wav.deleteFile();
        }

        // Automation lanes under their tracks (ADR-0091): a vocal's volume lane in Trim, its pan
        // lane Off, and a master lane below the tracks, in every look.
        {
            auto before = studio.project();
            auto& song = studio.project();
            {
                const auto demo = model::Project::createDemo();
                song.instruments = demo.instruments;
                song.patterns = demo.patterns;
                song.tracks = demo.tracks;
                song.mixer = demo.mixer;
                song.automation.clear();
                song.automationClips.clear();
                song.trackGroups.clear();
            }
            const auto vocal = song.addTrack ("Lead vocal");
            const auto channel = model::routing::giveTrackChannel (song, vocal);
            if (channel > 0)
            {
                model::AutomationLane volume;
                volume.id = song.newId();
                volume.target = model::AutomationTarget::volume;
                volume.channel = channel;
                volume.mode = model::AutomationMode::trim;
                volume.trim = -2.5f;
                for (const auto& [beat, value] : std::vector<std::pair<double, float>> { { 0.0, 0.7f }, { 8.0, 0.7f }, { 10.0, 0.9f }, { 16.0, 0.9f }, { 18.0, 0.6f }, { 32.0, 0.6f } })
                    volume.setPoint ({ beat, value, 0.0f });
                song.automation.push_back (volume);
                auto pan = volume;
                pan.id = song.newId();
                pan.target = model::AutomationTarget::pan;
                pan.mode = model::AutomationMode::off;
                pan.trim = 0.0f;
                pan.points.clear();
                for (const auto& [beat, value] : std::vector<std::pair<double, float>> { { 0.0, 0.0f }, { 12.0, -0.4f }, { 20.0, 0.4f }, { 32.0, 0.0f } })
                    pan.setPoint ({ beat, value, 0.0f });
                song.automation.push_back (pan);
                auto master = volume;
                master.id = song.newId();
                master.channel = 0;
                master.mode = model::AutomationMode::read;
                master.trim = 0.0f;
                master.points.clear();
                for (const auto& [beat, value] : std::vector<std::pair<double, float>> { { 0.0, 1.0f }, { 24.0, 1.0f }, { 32.0, 0.5f } })
                    master.setPoint ({ beat, value, 0.0f });
                song.automation.push_back (master);
                // Shorter rows and a full-height arrangement so the lanes show in the window.
                for (auto& t : song.tracks)
                    if (t.id != vocal)
                        t.height = model::trackHeightSmall;
                studio.changed();
                studio.selectTrack (vocal);
                setArrangementShown (2);
                arrangement.showRegion (song.tracks.front().id, 0.0, 32.0);
                const auto lanesLook = currentLook().id;
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    render (0.0, 0.2);
                    shoot ("82-lanes-under-tracks-" + look.id);
                }
                setLook (lanesLook, false);
                setArrangementShown (1);
            }
            studio.project() = before;
            studio.changed();
        }

        // New effects (ADR-0092): the de-esser, transient shaper and soft clipper editors over the
        // mixer, then the Frequency view with a Studio EQ dynamic band dipping 3 kHz when it gets loud.
        {
            auto before = studio.project();
            auto& song = studio.project();
            {
                const auto demo = model::Project::createDemo();
                song.instruments = demo.instruments;
                song.patterns = demo.patterns;
                song.tracks = demo.tracks;
                song.mixer = demo.mixer;
            }
            if (song.mixer.size() > 2)
            {
                const auto deEss = song.addEffect (1, "deEsser");
                const auto shaper = song.addEffect (2, "transientShaper");
                const auto clipper = song.addEffect (0, "softClipper");
                if (auto* e = song.findEffect (shaper)) { e->params["attack"] = 0.45f; e->params["sustain"] = -0.2f; }
                if (auto* e = song.findEffect (clipper)) { e->params["drive"] = 4.0f; e->params["ceiling"] = -0.5f; }
                studio.changed();
                showDock (Dock::mixer);
                const auto fxLook = currentLook().id;
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    EffectEditor first (studio, deEss), second (studio, shaper), third (studio, clipper);
                    for (auto* ed : { &first, &second, &third })
                        addAndMakeVisible (ed);
                    const auto origin = mixer.getScreenPosition() - getScreenPosition();
                    first.setTopLeftPosition (origin.x + 120, origin.y - 220);
                    second.setTopLeftPosition (first.getRight() + 16, origin.y - 220);
                    third.setTopLeftPosition (second.getRight() + 16, origin.y - 220);
                    render (0.0, 0.2);
                    shoot ("83-new-effects-" + look.id);
                    for (auto* ed : { &first, &second, &third })
                        removeChildComponent (ed);
                }

                const auto eqId = song.addEffect (1, "studioEq");
                if (auto* e = song.findEffect (eqId))
                {
                    e->params["lowCut"] = 80.0f;
                    e->params["f3"] = 300.0f; e->params["g3"] = -2.5f;
                    e->params["dynFreq"] = 3200.0f; e->params["dynQ"] = 2.5f;
                    e->params["dynThreshold"] = -30.0f; e->params["dynRange"] = -6.0f;
                }
                studio.changed();
                showGuideView ("frequency");
                mixer.selectChannel (1);
                std::vector<float> tone (4096);
                for (size_t i = 0; i < tone.size(); ++i)
                {
                    double v = 0.0;
                    for (int h = 1; h <= 50; ++h)
                        v += (1.0 + 2.0 * std::exp (-std::pow (std::log2 (220.0 * h / 3200.0), 2.0) * 5.0)) / h
                             * std::sin (juce::MathConstants<double>::twoPi * 220.0 * h * static_cast<double> (i) / 48000.0 + h);
                    tone[i] = static_cast<float> (0.08 * v);
                }
                mixer.frequencyView().holdSpectrum (tone, 48000.0);
                mixer.frequencyView().selectHandle (2 + dsp::studioEq::bandCount);   // the dynamic band
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    shoot ("84-dynamic-eq-band-" + look.id);
                }
                mixer.setStageMode (false);
                setLook (fxLook, false);
            }
            studio.project() = before;
            studio.changed();
        }

        // Signal chains (ADR-0093): the demo song plus a lead vocal and an acoustic guitar, set up
        // with chains and default buses, then the Chains view on the guitar and the mixer strips.
        {
            auto before = studio.project();
            auto& song = studio.project();
            {
                const auto demo = model::Project::createDemo();
                song.instruments = demo.instruments;
                song.patterns = demo.patterns;
                song.tracks = demo.tracks;
                song.mixer = demo.mixer;
            }
            const auto vox = song.addTrack ("Lead vox");
            (void) model::routing::giveTrackChannel (song, vox);
            const auto gtr = song.addTrack ("acg_strum_88");
            const auto gtrChannel = model::routing::giveTrackChannel (song, gtr);
            (void) model::routing::addEffectsBus (song, "reverb", "Reverb");
            studio.changed();
            studio.setUpSignalChains();
            showDock (Dock::mixer);
            mixer.selectChannel (gtrChannel);
            mixer.setMode (MixerView::Mode::chains);
            mixer.chainsView().showRole ("acousticGuitar");
            const auto chainsLook = currentLook().id;
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                shoot ("85-signal-chains-" + look.id);
            }
            mixer.setMode (MixerView::Mode::strips);
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                render (0.0, 0.2);
                shoot ("86-chains-in-mixer-" + look.id);
            }
            setLook (chainsLook, false);

            // Factory routing (ADR-0215): every state of the panel that changes a channel's chain.
            {
                studio.setFactoryRouting (true);   // here only; the setting is not saved
                auto fresh = model::Project();
                fresh.roleRules = model::RoleRules::catalog;
                const auto part = [&fresh] (const char* name, const char* role)
                {
                    const auto c = model::routing::giveTrackChannel (fresh, fresh.addTrack (name));
                    fresh.mixer[static_cast<size_t> (c)].role = role;
                    return c;
                };
                const auto kick = part ("Kick", "kick");
                const auto bass = part ("Bass guitar", "bass");
                const auto lead = part ("Lead vocal", "leadVocal");
                const auto nylon = part ("Nylon guitar", "classicalNylon");
                const auto drums = part ("Snare", "snare");
                const auto plain = part ("Trumpets", "trumpets");
                studio.project() = fresh;
                studio.changed();
                const auto at = [this] (int c, const char* chain) { return studio.switchChain (c, { chain, {}, {} }, true); };
                (void) at (kick, "factory.kick");
                (void) at (bass, "factory.bass");
                (void) at (lead, "factory.leadVocal");
                (void) at (nylon, "factory.classicalNylon");
                (void) at (drums, "factory.snare");
                mixer.setMode (MixerView::Mode::chains);
                auto& panel = mixer.chainsView().switchPanel();
                const auto state = [&] (int channel, const juce::String& name, const std::function<void()>& set, bool everyLook = false)
                {
                    mixer.chainsView().closeSwitchPanel();
                    mixer.selectChannel (channel);
                    mixer.chainsView().openSwitchPanel();
                    set();
                    if (! everyLook)
                    {
                        shoot ("158-factory-" + name);
                        return;
                    }
                    for (const auto& look : ui::looks())
                    {
                        setLook (look.id, false);
                        shoot ("158-factory-" + name + "-" + look.id);
                    }
                    setLook (chainsLook, false);
                };
                state (plain, "01-new-channel", [] {});
                state (nylon, "02-same-as-now", [] {});
                state (nylon, "03-version", [&] { panel.choose ("factory.classicalNylon", "nylonRhythm"); }, true);
                state (plain, "04-routing-only", [&] { panel.setPart (ChainSwitchPanel::routingOnly); });
                state (bass, "05-needs-key", [&] { panel.choose ("factory.bass", "gentleKickDuck"); });
                state (bass, "06-key-chosen", [&] { panel.choose ("factory.bass", "gentleKickDuck"); panel.chooseKey ("kick", kick); });
                state (lead, "07-pitchtune-no-key", [&] { panel.choose ("factory.leadVocal", "earlyPitchCorrection"); });
                studio.setSongKey (model::scale::SongKey {});
                state (lead, "08-pitchtune-ready", [&] { panel.choose ("factory.leadVocal", "earlyPitchCorrection"); });
                studio.project().mixer[static_cast<size_t> (nylon)].effects[0].params["lowCut"] = 200.0f;
                state (nylon, "09-replaces-edits", [&] { panel.choose ("factory.classicalNylon", "nylonRhythm"); }, true);
                state (model::chains::factoryChannel (studio.project(), "return.parallelDrumCrush"), "10-shared-return",
                       [&] { panel.choose ({}, "hardParallelDrumBlend"); });
                mixer.chainsView().closeSwitchPanel();
                mixer.selectChannel (nylon);
                shoot ("158-factory-11-chains-view");
                studio.project() = before;   // a song made before factory routing
                studio.project().roleRules = model::RoleRules::original;
                studio.changed();
                shoot ("158-factory-12-earlier-song");
                studio.setFactoryRouting (false);
            }
            studio.project() = before;
            studio.changed();
        }

        // Stage templates (ADR-0094): a "Wide band" layout applied to the demo song by role, with
        // the Stage templates button in the side column.
        {
            auto before = studio.project();
            auto& song = studio.project();
            {
                const auto demo = model::Project::createDemo();
                song.instruments = demo.instruments;
                song.patterns = demo.patterns;
                song.tracks = demo.tracks;
                song.mixer = demo.mixer;
            }
            auto wide = model::stage::defaultTemplate();
            wide.name = "Wide band";
            for (auto& place : wide.places)
                place.place.angle = juce::jlimit (-1.0f, 1.0f, place.place.angle * 1.4f);
            const auto placed = model::stage::applyTemplate (song, wide);
            studio.changed();
            studio.setMessage ("Placed " + juce::String (placed) + " channels from the Wide band template (Ctrl+Z undoes it)");
            showDock (Dock::mixer);
            mixer.setMode (MixerView::Mode::stage);
            mixer.selectChannel (1);
            const auto stageLook = currentLook().id;
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                shoot ("87-stage-templates-" + look.id);
            }
            mixer.setMode (MixerView::Mode::strips);
            setLook (stageLook, false);
            studio.project() = before;
            studio.changed();
        }

        // Sample library (ADR-0095): a sample folder sorted by names and sound, with style tags,
        // root keys and the built-in kick and snare styles, in every look.
        {
            const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Music Studio screenshot sample library");
            dir.deleteRecursively();
            constexpr double rate = 48000.0;
            juce::Random rng (7);
            auto make = [&] (const juce::String& path, double seconds, auto&& fn)
            {
                juce::AudioBuffer<float> b (1, static_cast<int> (rate * seconds));
                double phase = 0.0;
                for (int i = 0; i < b.getNumSamples(); ++i)
                    b.setSample (0, i, static_cast<float> (fn (i / rate, phase)));
                (void) writeFloatWav (dir.getChildFile (path), b, rate);
            };
            auto kick = [&] (double base, double decay, double click)
            {
                return [&rng, base, decay, click] (double t, double& phase)
                {
                    phase += juce::MathConstants<double>::twoPi * (base + 110.0 * std::exp (-t * 40.0)) / rate;
                    return 0.9 * std::sin (phase) * std::exp (-t * decay) + click * (rng.nextDouble() * 2.0 - 1.0) * std::exp (-t * 500.0);
                };
            };
            auto noise = [&] (double decay, double tone, double toneLevel)
            {
                return [&rng, decay, tone, toneLevel] (double t, double& phase)
                {
                    phase += juce::MathConstants<double>::twoPi * tone / rate;
                    return (0.6 * (rng.nextDouble() * 2.0 - 1.0) + toneLevel * std::sin (phase)) * std::exp (-t * decay);
                };
            };
            make ("Kicks/808 Boom.wav", 1.6, kick (49.0, 1.8, 0.02));
            make ("Kicks/Kick Punch.wav", 0.6, kick (55.0, 8.0, 0.4));
            make ("Kicks/Tight Kick 2.wav", 0.3, kick (62.0, 25.0, 0.3));
            make ("One shots/hit 07.wav", 0.7, kick (52.0, 7.0, 0.1));
            make ("Snares/Snare Fat.wav", 0.8, noise (8.0, 170.0, 0.4));
            make ("Snares/Rimshot.wav", 0.2, noise (40.0, 420.0, 0.6));
            make ("Snares/Brush Snare.wav", 0.6, noise (6.0, 0.0, 0.0));
            make ("Hats/HH Closed.wav", 0.2, noise (40.0, 0.0, 0.0));
            make ("Hats/OpenHat.wav", 0.9, noise (6.0, 0.0, 0.0));
            make ("Claps/Clap Wide.wav", 0.4, noise (16.0, 0.0, 0.0));
            make ("Percussion/Shaker 1.wav", 0.3, noise (20.0, 0.0, 0.0));
            make ("Percussion/Cowbell.wav", 0.4, noise (12.0, 560.0, 0.8));
            make ("Cymbals/Crash 18in.wav", 2.0, noise (2.0, 0.0, 0.0));
            make ("Loops/Funk break 96bpm.wav", 2.5, [&] (double t, double& phase)
            {
                const double beat = std::fmod (t, 0.625);
                phase += juce::MathConstants<double>::twoPi * (52.0 + 110.0 * std::exp (-beat * 40.0)) / rate;
                return 0.9 * std::sin (phase) * std::exp (-beat * 9.0);
            });

            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            sampleLibrary::Library lib;
            for (const auto& entry : juce::RangedDirectoryIterator (dir, true, sampleLibrary::wildcard()))
                lib.put (sampleLibrary::refresh (formats, entry.getFile(), nullptr));
            studio.setSampleLibraryInMemory (lib);

            showDock (Dock::rack);
            browser.setTab (BrowserPanel::Tab::samples);
            render (0.0, 0.1);
            const auto lookBefore = currentLook().id;
            for (const auto& look : shotLooks())
            {
                setLook (look.id, false);
                shoot ("88-sample-library-" + look.id);
            }
            setLook (lookBefore, false);
            browser.setTab (BrowserPanel::Tab::all);

            // Groove library (ADR-0096): bossa nova picked, then put in the pattern with these samples.
            {
                const auto songBefore = studio.project();
                GrooveView grooves (studio);
                grooves.show ("bossaNova", model::grooves::Variation::a);
                addAndMakeVisible (grooves);
                grooves.setCentrePosition (getLocalBounds().getCentre());
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    shoot ("89-groove-library-" + look.id);
                }
                setLook (lookBefore, false);
                grooves.show ("fatback", model::grooves::Variation::phrase);
                (void) grooves.putInPattern();
                removeChildComponent (&grooves);
                showDock (Dock::rack);
                render (0.0, 0.1);
                shoot ("90-groove-in-rack");
                studio.project() = songBefore;
                studio.changed();
            }

            studio.setSampleLibraryInMemory (samplesBefore);
            dir.deleteRecursively();
        }

        // Review 1 looks and icons (ADR-0097): the Looks window in Studio Night and the five new
        // looks, a look made from two colours, and the instrument icons on tracks and strips.
        {
            const auto lookBefore = currentLook().id;
            const auto songBefore = studio.project();
            {
                LooksView view;
                view.setDraft ("Late studio", "#1a1420 #ffb86b");
                addAndMakeVisible (view);
                view.setCentrePosition (getLocalBounds().getCentre());
                for (size_t i = 0; i < looks().size(); ++i)
                    if (i == 0 || i >= 5)
                    {
                        setLook (looks()[i].id, false);
                        view.lookAndFeelChanged();
                        shoot ("91-looks-" + looks()[i].id);
                    }
                removeChildComponent (&view);
            }

            // Parts named the way people name them, each on its own channel, so the icons have
            // something to match.
            auto& song = studio.project();
            const char* names[] { "Lead vox", "BGV", "Kick", "Snare", "Hats", "Bass", "Rhodes", "Acoustic gtr", "Strings", "Pad", "Sax" };
            for (const auto* name : names)
            {
                model::MixerChannel channel;
                channel.name = name;
                song.mixer.push_back (channel);
                model::Track track;
                track.id = song.newId();
                track.name = name;
                track.kind = model::TrackKind::audio;
                track.mixerChannel = static_cast<int> (song.mixer.size()) - 1;
                song.tracks.push_back (track);
            }
            studio.changed();
            showDock (Dock::mixer);
            render (0.0, 0.1);
            for (const auto* id : { "studio-night", "linen", "high-contrast" })
            {
                setLook (id, false);
                shoot (juce::String ("92-icons-tracks-mixer-") + id);
            }
            showDock (Dock::routing);
            setLook ("sea-glass", false);
            render (0.0, 0.1);
            shoot ("93-icons-routing-sea-glass");

            if (setCustomLookFrom ("Late studio", "#1a1420 #ffb86b", false))
            {
                setLook (customLookId, false);
                showDock (Dock::mixer);
                render (0.0, 0.1);
                shoot ("94-custom-look");
                clearCustomLook();
            }
            studio.project() = songBefore;
            studio.changed();
            setLook (lookBefore, false);
        }

        // Studio EQ presets (ADR-0098): the browser on channel 1's Studio EQ with Lead Vocal in use
        // and the pointer resting on Sheen's card.
        if (studio.project().mixer.size() > 1)
        {
            const auto lookBefore = currentLook().id;
            const auto songBefore = studio.project();
            const auto slot = model::frequency::ensureStudioEq (studio.project(), 1);
            if (slot >= 0)
            {
                studio.changed();
                const auto fxId = studio.project().mixer[1].effects[static_cast<size_t> (slot)].id;
                EffectPresetView view (studio, fxId);
                for (int i = 0; i < view.shownCount(); ++i)
                    if (view.shownName (i) == "Lead Vocal")
                        (void) view.apply (i);
                for (int i = 0; i < view.shownCount(); ++i)
                    if (view.shownName (i) == "Sheen")
                    {
                        view.scrollToShow (i);
                        view.setHovered (i);
                    }
                addAndMakeVisible (view);
                view.setCentrePosition (getLocalBounds().getCentre());
                for (const auto& look : shotLooks())
                {
                    setLook (look.id, false);
                    view.lookAndFeelChanged();
                    shoot ("95-eq-presets-" + look.id);
                }
                removeChildComponent (&view);
            }
            studio.project() = songBefore;
            studio.changed();
            setLook (lookBefore, false);
        }

        // FET compressor and Opto leveler (ADR-0101): the lead vocal pair loaded from the built-in
        // presets, FET first, over the mixer.
        {
            auto before = studio.project();
            auto& song = studio.project();
            {
                const auto demo = model::Project::createDemo();
                song.instruments = demo.instruments;
                song.patterns = demo.patterns;
                song.tracks = demo.tracks;
                song.mixer = demo.mixer;
            }
            if (song.mixer.size() > 1)
            {
                int vocalChannel = 1;
                for (const auto& track : song.tracks)
                    if (track.kind == model::TrackKind::audio && track.mixerChannel > 0)
                        vocalChannel = track.mixerChannel;
                auto addPreset = [&song, vocalChannel] (const char* presetId)
                {
                    dsp::EffectType type {};
                    const auto* preset = dsp::findBuiltInPreset (presetId, &type);
                    const auto id = song.addEffect (vocalChannel, dsp::toString (type));
                    if (auto* e = song.findEffect (id); e != nullptr && preset != nullptr)
                    {
                        const auto values = dsp::valuesFor (type, *preset);
                        const auto& specs = dsp::paramSpecs (type);
                        for (size_t i = 0; i < specs.size(); ++i)
                            e->params[specs[i].id] = values[i];
                    }
                    return id;
                };
                const auto fetId = addPreset ("vocalLeadCatch");
                const auto optoId = addPreset ("vocalLeadLevel");
                studio.changed();
                showDock (Dock::mixer);
                const auto lookBefore = currentLook().id;
                for (const auto* id : { "studio-night", "paper-atelier" })
                {
                    setLook (id, false);
                    EffectEditor first (studio, fetId), second (studio, optoId);
                    for (auto* ed : { &first, &second })
                        addAndMakeVisible (ed);
                    const auto origin = mixer.getScreenPosition() - getScreenPosition();
                    first.setTopLeftPosition (origin.x + 120, origin.y - 220);
                    second.setTopLeftPosition (first.getRight() + 16, origin.y - 220);
                    render (0.0, 0.2);
                    shoot (juce::String ("97-fet-and-opto-") + id);
                    for (auto* ed : { &first, &second })
                        removeChildComponent (ed);
                }
                // The same presets in the browser (ADR-0098's view), the FET's vocal group shown.
                for (const auto* id : { "studio-night", "paper-atelier" })
                {
                    setLook (id, false);
                    EffectPresetView view (studio, fetId);
                    addAndMakeVisible (view);
                    view.setCentrePosition (getLocalBounds().getCentre());
                    for (int i = 0; i < view.shownCount(); ++i)
                        if (view.shownName (i) == "Rap vocal bite")
                            view.setHovered (i);
                    shoot (juce::String ("97-fet-presets-") + id);
                    removeChildComponent (&view);
                }

                // Space reverb and Echo delay (ADR-0102): the lead vocal plate and eighth-note groove.
                const auto spaceId = addPreset ("vocalLeadPlate");
                const auto echoId = addPreset ("vocalEighthGroove");
                studio.changed();
                for (const auto* id : { "studio-night", "paper-atelier" })
                {
                    setLook (id, false);
                    EffectEditor first (studio, spaceId), second (studio, echoId);
                    for (auto* ed : { &first, &second })
                        addAndMakeVisible (ed);
                    const auto origin = mixer.getScreenPosition() - getScreenPosition();
                    first.setTopLeftPosition (origin.x + 60, origin.y - 260);
                    second.setTopLeftPosition (first.getRight() + 16, origin.y - 260);
                    render (0.0, 0.2);
                    shoot (juce::String ("98-space-and-echo-") + id);
                    for (auto* ed : { &first, &second })
                        removeChildComponent (ed);
                }
                setLook (lookBefore, false);
            }
            studio.project() = before;
            studio.changed();
        }

        // Articulation maps (ADR-0106): a string part with techniques along the tops of its notes
        // and colours as dots. The map goes on the pattern's instrument for the picture only.
        {
            const auto before = studio.project();
            const auto lookBefore = currentLook().id;
            auto& song = studio.project();
            {
                const auto demo = model::Project::createDemo();
                song.instruments = demo.instruments;
                song.patterns = demo.patterns;
                song.tracks = demo.tracks;
                song.mixer = demo.mixer;
            }
            model::Pattern* chords = nullptr;
            for (auto& p : song.patterns)
                if (p.name == "Chords")
                    chords = &p;
            if (chords != nullptr && ! chords->notes.empty())
            {
                namespace art = model::articulation;
                auto& [instId, list] = *chords->notes.begin();
                if (auto* inst = song.findInstrument (instId); inst != nullptr && ! list.empty())
                {
                    art::Map map;
                    map.name = "Strings section";
                    map.groups = { { "technique", true }, { "color", false } };
                    auto add = [&map] (const char* id, const char* label, const char* group, const char* hex, const char* trigger)
                    {
                        art::Articulation a;
                        a.id = id; a.label = label; a.group = group; a.colour = hex; a.remoteTrigger = trigger;
                        map.articulations.push_back (a);
                    };
                    add ("strings.legato", "Legato", "technique", "#5EB1F6", "D0");
                    add ("strings.sustain", "Sustain", "technique", "#7BD88F", "C0");
                    add ("strings.staccato", "Staccato", "technique", "#F2B45A", "E0");
                    add ("strings.pizzicato", "Pizzicato", "technique", "#F27C8C", "F0");
                    add ("strings.con_sordino", "Con sordino", "color", "#A689F7", "C#1");
                    add ("strings.tremolo", "Tremolo", "color", "#E8E27A", "D#1");
                    inst->articulationMap = map;
                    const char* techniques[] { "strings.legato", "strings.staccato", "", "strings.pizzicato", "strings.sustain" };
                    std::sort (list.begin(), list.end(), [] (const model::Note& a, const model::Note& b) { return a.startBeat < b.startBeat; });
                    std::vector<double> starts;   // one technique per chord
                    for (const auto& n : list)
                        if (starts.empty() || n.startBeat > starts.back() + 1.0e-6)
                            starts.push_back (n.startBeat);
                    for (size_t i = 0; i < list.size(); ++i)
                    {
                        const auto chord = static_cast<size_t> (std::lower_bound (starts.begin(), starts.end(), list[i].startBeat - 1.0e-6) - starts.begin());
                        list[i].articulation = techniques[chord % std::size (techniques)];
                        if (i % 5 == 0)
                            list[i].articulationAddOns = std::vector<std::string> { "strings.con_sordino" };
                        if (i % 7 == 3)
                            list[i].articulationAddOns = std::vector<std::string> { "strings.con_sordino", "strings.tremolo" };
                    }
                    studio.changed();
                    studio.selectPattern (chords->id);
                    pianoRoll.showInstrument (instId);
                    showDock (Dock::pianoRoll);
                    for (const auto* id : { "studio-night", "paper-atelier" })
                    {
                        setLook (id, false);
                        render (0.0, 0.2);
                        shoot (juce::String ("99-articulations-") + id);
                    }
                }
            }
            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // The Studio EQ window (ADR-0107) on the demo song's chords.
        {
            const auto before = studio.project();
            const auto lookBefore = currentLook().id;
            auto& song = studio.project();
            {
                const auto demo = model::Project::createDemo();
                song.instruments = demo.instruments;
                song.patterns = demo.patterns;
                song.tracks = demo.tracks;
                song.mixer = demo.mixer;
            }
            model::Pattern* chords = nullptr;
            for (auto& p : song.patterns)
                if (p.name == "Chords")
                    chords = &p;

            // The Studio EQ window (ADR-0107): free bands on the chords, Watch mode holding what the
            // channel played, its hot spots labelled, and the cursor reading out a frequency.
            if (chords != nullptr && ! chords->notes.empty())
                if (const auto* inst = song.findInstrument (chords->notes.begin()->first); inst != nullptr && inst->mixerChannel > 0)
                {
                    namespace eq = dsp::studioEq;
                    const auto eqId = song.addEffect (inst->mixerChannel, dsp::toString (dsp::EffectType::studioEq));
                    if (auto* e = song.findEffect (eqId); e != nullptr)
                    {
                        const auto& specs = eq::specs();
                        auto set = [&specs, e] (int index, float v) { e->params[specs[static_cast<size_t> (index)].id] = v; };
                        struct Band { int shape; float hz, db, q; int slope, place; };
                        const Band bands[] { { 4, 40.0f, 0.0f, 0.7f, 1, 0 },     // low cut, 24 dB per octave
                                             { 1, 280.0f, -1.5f, 2.5f, 0, 0 },   // a bell under the boxy part
                                             { 1, 2400.0f, 1.5f, 1.2f, 0, 1 },   // presence on the middle only
                                             { 3, 9000.0f, 2.5f, 0.7f, 0, 2 } }; // air on the sides
                        for (int b = 0; b < static_cast<int> (std::size (bands)); ++b)
                        {
                            const auto& band = bands[b];
                            set (eq::freeShapeIndex (b), static_cast<float> (band.shape));
                            set (eq::freeFreqIndex (b), band.hz);
                            set (eq::freeGainIndex (b), band.db);
                            set (eq::freeQIndex (b), band.q);
                            set (eq::freeSlopeIndex (b), static_cast<float> (band.slope));
                            set (eq::freePlaceIndex (b), static_cast<float> (band.place));
                        }
                        studio.changed();
                        std::vector<float> input (8192, 0.0f);
                        render (0.0, 3.0);
                        if (const auto* fx = player.builtInEffect (eqId); fx != nullptr)
                            input.resize (static_cast<size_t> (std::max (0, eq::readInput (*fx, input.data(), static_cast<int> (input.size())))));
                        for (const auto* id : { "studio-night", "paper-atelier", "afterglow" })
                        {
                            setLook (id, false);
                            StudioEqView view (studio, eqId);
                            view.setSize (StudioEqView::defaultWidth, StudioEqView::defaultHeight);
                            addAndMakeVisible (view);
                            view.setCentrePosition (getLocalBounds().getCentre());
                            view.setWatching (true);
                            if (! input.empty())
                                view.holdSpectrum (input, 48000.0);
                            view.selectBand (1);
                            view.setHover ({ static_cast<float> (view.getWidth()) * 0.66f, static_cast<float> (view.getHeight()) * 0.42f });
                            shoot (juce::String ("100-studio-eq-") + id);
                            removeChildComponent (&view);
                        }

                        // Hits and tails, and Linear phase (ADR-0108): a fifth band lifts the low thump
                        // on hits only, and the stereo bands run in linear phase.
                        set (eq::freeShapeIndex (4), static_cast<float> (eq::Shape::bell));
                        set (eq::freeFreqIndex (4), 70.0f);
                        set (eq::freeGainIndex (4), 4.0f);
                        set (eq::freeQIndex (4), 1.4f);
                        set (eq::freeTimingIndex (4), static_cast<float> (eq::Timing::hits));
                        set (eq::linearPhaseIndex, 1.0f);
                        studio.changed();
                        for (const auto* id : { "studio-night", "paper-atelier" })
                        {
                            setLook (id, false);
                            StudioEqView view (studio, eqId);
                            view.setSize (StudioEqView::defaultWidth, StudioEqView::defaultHeight);
                            addAndMakeVisible (view);
                            view.setCentrePosition (getLocalBounds().getCentre());
                            view.selectBand (4);
                            shoot (juce::String ("101-hits-and-linear-phase-") + id);
                            removeChildComponent (&view);
                        }
                        // The preset browser on the new groups.
                        for (const auto* id : { "studio-night", "paper-atelier" })
                        {
                            setLook (id, false);
                            EffectPresetView presets (studio, eqId);
                            for (int i = 0; i < presets.shownCount(); ++i)
                                if (presets.shownName (i) == "Tight Bass")
                                {
                                    presets.scrollToShow (i);
                                    presets.setHovered (i);
                                }
                            addAndMakeVisible (presets);
                            presets.setCentrePosition (getLocalBounds().getCentre());
                            shoot (juce::String ("101-eq-presets-") + id);
                            removeChildComponent (&presets);
                        }
                    }
                }
            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // Guitar fretboard view (ADR-0130): Standard tuning with C major scale overlay & open C voicing.
        {
            const auto lookBefore = currentLook().id;
            showDock (Dock::fretboard);
            fretboard.setTuningById ("standard");
            fretboard.setCapo (0);
            fretboard.setShowScale (true);
            fretboard.setManualChord (0, model::harmony::Quality::major);
            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                shoot (juce::String ("102-guitar-fretboard-") + id);
            }
            setLook (lookBefore, false);
        }

        // Interactive Starter & Rhythm Engine dock view (ADR-0133): 4-bar Neo-Soul R&B starter with Keys.
        {
            const auto lookBefore = currentLook().id;
            showDock (Dock::starter);
            starterView.configureForPreview (model::rhythm::Style::rnb, { 0, model::scale::Mode::major },
                                             4, model::starter::CompInstrument::keys, 3, true);
            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                shoot (juce::String ("103-rhythm-starter-") + id);
            }
            setLook (lookBefore, false);
        }

        // Mr Vocal PitchTune (ADR-0150): Live Mode (assigned Song Info key, unset key, Manual override) + Note Editor.
        {
            const auto lookBefore = currentLook().id;
            const auto before = studio.project();
            setLook ("studio-night", false);

            // Create a brief synthetic vocal phrase WAV in temp for Note Editor preview.
            const auto tmpWav = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                    .getChildFile ("ms_pitchtune_shot_vocal.wav");
            {
                constexpr double sr = 48000.0;
                constexpr int totalSamples = static_cast<int> (sr * 2.2);
                juce::AudioBuffer<float> buf (1, totalSamples);
                auto* w = buf.getWritePointer (0);
                double phase = 0.0;
                const std::array<std::pair<double, double>, 4> notes {{
                    { 0.05, 329.63 * std::pow (2.0, -25.0 / 1200.0) }, // E4 -25 ct
                    { 0.60, 392.00 },                                   // G4
                    { 1.15, 440.00 * std::pow (2.0, 18.0 / 1200.0) },   // A4 +18 ct
                    { 1.65, 392.00 }                                    // G4
                }};
                for (int i = 0; i < totalSamples; ++i)
                {
                    const double t = static_cast<double> (i) / sr;
                    double hz = 0.0;
                    double env = 0.0;
                    for (size_t k = 0; k < notes.size(); ++k)
                    {
                        const double t0 = notes[k].first;
                        const double t1 = (k + 1 < notes.size() ? notes[k + 1].first - 0.06 : 2.12);
                        if (t >= t0 && t < t1)
                        {
                            hz = notes[k].second * std::pow (2.0, 22.0 * std::sin (2.0 * 3.1415926535 * 5.2 * (t - t0)) / 1200.0);
                            const double a = std::min (1.0, (t - t0) / 0.02);
                            const double r = std::min (1.0, (t1 - t) / 0.03);
                            env = 0.45 * a * r;
                            break;
                        }
                    }
                    if (hz > 0.0)
                        phase += 2.0 * 3.1415926535 * hz / sr;
                    w[i] = static_cast<float> (env * (std::sin (phase) + 0.35 * std::sin (2.0 * phase) + 0.15 * std::sin (3.0 * phase)));
                }
                (void) writeFloatWav (tmpWav, buf, sr);
            }

            const auto vocalTrackId = studio.project().addTrack ("Lead Vocal", model::TrackKind::audio);
            int vocalCh = 1;
            if (auto* vt = studio.project().findTrack (vocalTrackId))
                vocalCh = vt->mixerChannel;
            const auto clipId = studio.project().addAudioClip (vocalTrackId, tmpWav.getFullPathName().toStdString(), 0.0, 4.4);
            const auto ptId = studio.project().addEffect (vocalCh, "mrAutoPitch");
            studio.project().info[model::SongField::key] = "G major";
            studio.changed();

            if (ptId != model::invalidId)
            {
                // 1) Live Mode following Song Info (G major)
                {
                    MrAutoPitchView liveView (studio, ptId);
                    liveView.setSize (MrAutoPitchView::baseWidth, MrAutoPitchView::baseHeight);
                    addAndMakeVisible (liveView);
                    liveView.setCentrePosition (getLocalBounds().getCentre());
                    shoot ("104-pitchtune-live-assigned");
                    removeChildComponent (&liveView);
                }
                // 2) Live Mode with no song key ("No song key · Chromatic")
                {
                    studio.project().info[model::SongField::key].clear();
                    studio.changed();
                    MrAutoPitchView liveView (studio, ptId);
                    liveView.setSize (MrAutoPitchView::baseWidth, MrAutoPitchView::baseHeight);
                    addAndMakeVisible (liveView);
                    liveView.setCentrePosition (getLocalBounds().getCentre());
                    shoot ("105-pitchtune-live-unset");
                    removeChildComponent (&liveView);
                }
                // 3) Live Mode in Manual override (D minor)
                {
                    studio.project().info[model::SongField::key] = "G major";
                    if (auto* fx = studio.project().findEffect (ptId))
                    {
                        fx->params["followSongKey"] = 0.0f;
                        fx->params["key"] = 2.0f;    // D
                        fx->params["scale"] = 2.0f;  // Minor
                    }
                    studio.changed();
                    MrAutoPitchView liveView (studio, ptId);
                    liveView.setSize (MrAutoPitchView::baseWidth, MrAutoPitchView::baseHeight);
                    addAndMakeVisible (liveView);
                    liveView.setCentrePosition (getLocalBounds().getCentre());
                    shoot ("106-pitchtune-live-manual");
                    removeChildComponent (&liveView);
                }
                // 4) Expandable Note Editor synced back to Song Info (G major)
                {
                    if (auto* fx = studio.project().findEffect (ptId))
                        fx->params["followSongKey"] = 1.0f;
                    studio.changed();
                    VocalPitchEditorView editor (studio, clipId, ptId);
                    editor.setSize (VocalPitchEditorView::defaultWidth, VocalPitchEditorView::defaultHeight);
                    editor.analyzeSynchronouslyForPreview();
                    addAndMakeVisible (editor);
                    editor.setCentrePosition (getLocalBounds().getCentre());
                    shoot ("107-pitchtune-note-editor");
                    removeChildComponent (&editor);
                }
            }

            tmpWav.deleteFile();
            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // Factory preset banks (ADR-0151): preset browser on Mr Limiter (7 tabs) & Mr Reverb (6 tabs).
        if (studio.project().mixer.size() > 1)
        {
            const auto lookBefore = currentLook().id;
            const auto before = studio.project();
            setLook ("studio-night", false);

            const auto limId = studio.project().addEffect (0, dsp::toString (dsp::EffectType::limiter));
            const auto revId = studio.project().addEffect (1, dsp::toString (dsp::EffectType::reverb));
            studio.changed();

            {
                EffectPresetView view (studio, limId);
                for (int i = 0; i < view.shownCount(); ++i)
                    if (view.shownName (i) == "Default Clean")
                        (void) view.apply (i);
                for (int i = 0; i < view.shownCount(); ++i)
                    if (view.shownName (i) == "Streaming Safe")
                    {
                        view.scrollToShow (i);
                        view.setHovered (i);
                    }
                addAndMakeVisible (view);
                view.setCentrePosition (getLocalBounds().getCentre());
                shoot ("108-factory-presets-limiter");
                removeChildComponent (&view);
            }

            {
                EffectPresetView view (studio, revId);
                for (int i = 0; i < view.shownCount(); ++i)
                    if (view.shownName (i) == "Lead Plate")
                        (void) view.apply (i);
                for (int i = 0; i < view.shownCount(); ++i)
                    if (view.shownName (i) == "Lush Hall")
                    {
                        view.scrollToShow (i);
                        view.setHovered (i);
                    }
                addAndMakeVisible (view);
                view.setCentrePosition (getLocalBounds().getCentre());
                shoot ("109-factory-presets-reverb");
                removeChildComponent (&view);
            }

            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // F01 · Mr Vocal Rider (ADR-0152): analyzed quiet-verse -> loud-chorus vocal against backing bus.
        {
            const auto lookBefore = currentLook().id;
            const auto before = studio.project();
            const auto tmpVoc = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms_f01_shot_vocal.wav");
            const auto tmpMus = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms_f01_shot_music.wav");
            {
                constexpr double sr = 48000.0;
                constexpr int total = static_cast<int> (sr * 4.0);
                juce::AudioBuffer<float> vBuf (2, total), mBuf (2, total);
                for (int i = 0; i < total; ++i)
                {
                    const double t = static_cast<double> (i) / sr;
                    // Phrase 1 (quiet verse: 0.2..1.4 s, -22 dB), Gap (1.4..2.0 s), Phrase 2 (loud chorus: 2.0..3.6 s, -10 dB)
                    float vAmp = 0.0f;
                    if (t >= 0.2 && t < 1.4) vAmp = 0.08f;
                    else if (t >= 2.0 && t < 3.6) vAmp = 0.32f;
                    const float vs = vAmp * static_cast<float> (std::sin (2.0 * 3.1415926535 * 330.0 * t)
                                                                + 0.35 * std::sin (2.0 * 3.1415926535 * 660.0 * t));
                    const float mAmp = (t >= 2.0) ? 0.20f : 0.14f;
                    const float ms = mAmp * static_cast<float> (std::sin (2.0 * 3.1415926535 * 110.0 * t)
                                                                + 0.4 * std::sin (2.0 * 3.1415926535 * 220.0 * t));
                    vBuf.setSample (0, i, vs); vBuf.setSample (1, i, vs);
                    mBuf.setSample (0, i, ms); mBuf.setSample (1, i, ms);
                }
                auto writeWav = [] (const juce::File& f, const juce::AudioBuffer<float>& b)
                {
                    f.deleteFile();
                    juce::WavAudioFormat wav;
                    if (auto out = f.createOutputStream())
                        if (auto writer = std::unique_ptr<juce::AudioFormatWriter> (wav.createWriterFor (out.release(), 48000.0, 2, 24, {}, 0)))
                            writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
                };
                writeWav (tmpVoc, vBuf);
                writeWav (tmpMus, mBuf);
            }

            studio.project() = model::Project();
            studio.project().bpm = 120.0;
            while (studio.project().mixer.size() < 3)
            {
                model::MixerChannel mc;
                mc.name = "Ch " + std::to_string (studio.project().mixer.size());
                studio.project().mixer.push_back (mc);
            }
            studio.project().mixer[1].name = "Lead Vocal";
            studio.project().mixer[2].name = "Instrumental";
            const auto vTr = studio.project().addTrack ("Lead Vocal", model::TrackKind::audio);
            const auto mTr = studio.project().addTrack ("Instrumental", model::TrackKind::audio);
            if (auto* t = studio.project().findTrack (vTr)) t->mixerChannel = 1;
            if (auto* t = studio.project().findTrack (mTr)) t->mixerChannel = 2;
            (void) studio.project().addAudioClip (vTr, tmpVoc.getFullPathName().toStdString(), 0.0, 8.0);
            (void) studio.project().addAudioClip (mTr, tmpMus.getFullPathName().toStdString(), 0.0, 8.0);
            const auto riderId = studio.project().addEffect (1, "mrVocalRider");
            studio.changed();

            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                MrVocalRiderView view (studio, riderId);
                view.setSize (MrVocalRiderView::baseWidth, MrVocalRiderView::baseHeight);
                view.analyzeSynchronouslyForPreview();
                addAndMakeVisible (view);
                view.setCentrePosition (getLocalBounds().getCentre());
                shoot (juce::String ("110-vocal-rider-") + id);
                removeChildComponent (&view);
            }

            tmpVoc.deleteFile();
            tmpMus.deleteFile();
            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // F02 · Spectral Repair (ADR-0153): zoomable spectrogram with injected 3.5 kHz whistle selected.
        {
            const auto lookBefore = currentLook().id;
            const auto before = studio.project();
            const auto tmpWav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms_f02_shot_whistle.wav");
            {
                constexpr double sr = 48000.0;
                constexpr int total = static_cast<int> (sr * 2.4);
                juce::AudioBuffer<float> buf (2, total);
                for (int i = 0; i < total; ++i)
                {
                    const double t = static_cast<double> (i) / sr;
                    const float base = 0.25f * static_cast<float> (std::sin (2.0 * 3.1415926535 * 220.0 * t)
                                                                   + 0.45 * std::sin (2.0 * 3.1415926535 * 440.0 * t)
                                                                   + 0.25 * std::sin (2.0 * 3.1415926535 * 880.0 * t));
                    const float whistle = (t >= 0.8 && t <= 1.4)
                                              ? 0.40f * static_cast<float> (std::sin (2.0 * 3.1415926535 * 3500.0 * t))
                                              : 0.0f;
                    buf.setSample (0, i, base + whistle);
                    buf.setSample (1, i, base + whistle);
                }
                tmpWav.deleteFile();
                juce::WavAudioFormat wav;
                if (auto out = tmpWav.createOutputStream())
                    if (auto writer = std::unique_ptr<juce::AudioFormatWriter> (wav.createWriterFor (out.release(), sr, 2, 24, {}, 0)))
                        writer->writeFromAudioSampleBuffer (buf, 0, total);
            }

            studio.project() = model::Project();
            studio.project().bpm = 120.0;
            const auto tr = studio.project().addTrack ("Lead Vocal", model::TrackKind::audio);
            const auto clipId = studio.project().addAudioClip (tr, tmpWav.getFullPathName().toStdString(), 0.0, 4.8);
            studio.selectClip (clipId);
            studio.changed();
            showDock (Dock::audio);
            audioEditor.openSpectralRepairForPreview (0.76, 1.44, 2900.0f, 4200.0f);
            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                shoot (juce::String ("111-spectral-repair-") + id);
            }

            tmpWav.deleteFile();
            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // F03 · Harmony Builder (ADR-0154): C major with C -> Am chord lane and E4 held vocal generating G4 -> A4.
        {
            const auto lookBefore = currentLook().id;
            const auto before = studio.project();
            const auto tmpWav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms_f03_shot_lead.wav");
            {
                constexpr double sr = 48000.0;
                constexpr int total = static_cast<int> (sr * 2.0); // 4 beats at 120 BPM
                juce::AudioBuffer<float> buf (1, total);
                const double f0 = 329.6275569128699; // E4 (MIDI 64)
                for (int i = 0; i < total; ++i)
                {
                    const double t = static_cast<double> (i) / sr;
                    const double env = (t < 0.04 ? t / 0.04 : (t > 1.94 ? (2.0 - t) / 0.06 : 1.0));
                    const double s = 0.42 * std::sin (2.0 * 3.1415926535 * f0 * t)
                                   + 0.22 * std::sin (2.0 * 3.1415926535 * 2.0 * f0 * t)
                                   + 0.10 * std::sin (2.0 * 3.1415926535 * 3.0 * f0 * t);
                    buf.setSample (0, i, static_cast<float> (env * s));
                }
                tmpWav.deleteFile();
                juce::WavAudioFormat wav;
                if (auto out = tmpWav.createOutputStream())
                    if (auto writer = std::unique_ptr<juce::AudioFormatWriter> (wav.createWriterFor (out.release(), sr, 1, 24, {}, 0)))
                        writer->writeFromAudioSampleBuffer (buf, 0, total);
            }

            studio.project() = model::Project();
            studio.project().bpm = 120.0;
            studio.project().info[model::SongField::key] = "C";
            {
                model::ChordSymbol cMaj;
                cMaj.id = studio.project().newId();
                cMaj.beat = 0.0;
                cMaj.lengthBeats = 2.0;
                cMaj.degree = 0; // C
                studio.project().chords.push_back (cMaj);

                model::ChordSymbol aMin;
                aMin.id = studio.project().newId();
                aMin.beat = 2.0;
                aMin.lengthBeats = 2.0;
                aMin.degree = 5; // Am
                studio.project().chords.push_back (aMin);
            }
            const auto tr = studio.project().addTrack ("Lead Vocal", model::TrackKind::audio);
            const auto clipId = studio.project().addAudioClip (tr, tmpWav.getFullPathName().toStdString(), 0.0, 4.0);
            studio.selectClip (clipId);
            studio.changed();

            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                VocalHarmonyView view (studio, clipId);
                view.setSize (VocalHarmonyView::defaultWidth, VocalHarmonyView::defaultHeight);
                view.analyzeSynchronouslyForPreview();
                addAndMakeVisible (view);
                view.setCentrePosition (getLocalBounds().getCentre());
                shoot (juce::String ("112-harmony-builder-") + id);
                removeChildComponent (&view);
            }

            tmpWav.deleteFile();
            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // F04 · Room Tail Reduction — Mr DeReverb (ADR-0155): syllable phrase with simulated room tail.
        {
            const auto lookBefore = currentLook().id;
            const auto before = studio.project();
            const auto tmpWav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms_f04_shot_room.wav");
            {
                constexpr double sr = 48000.0;
                constexpr int total = static_cast<int> (sr * 2.4);
                juce::AudioBuffer<float> buf (2, total);
                buf.clear();
                // 3 short vocal syllables at 0.2s, 0.9s, 1.6s + exponential room decay tail (RT60 ~ 0.65 s)
                std::uint32_t rng = 0xF041234u;
                auto nextNoise = [&rng]() -> float
                {
                    rng = rng * 1664525u + 1013904223u;
                    return (static_cast<float> ((rng >> 8) & 0xFFFFu) / 32768.0f) - 1.0f;
                };
                for (const double start : { 0.15, 0.85, 1.55 })
                {
                    const int s0 = static_cast<int> (start * sr);
                    const int sylLen = static_cast<int> (0.14 * sr);
                    const int tailLen = static_cast<int> (0.55 * sr);
                    for (int i = 0; i < sylLen && s0 + i < total; ++i)
                    {
                        const double t = static_cast<double> (i) / sr;
                        const double env = std::sin (3.1415926535 * static_cast<double> (i) / static_cast<double> (sylLen));
                        const float v = static_cast<float> (env * (0.45 * std::sin (2.0 * 3.1415926535 * 260.0 * t)
                                                                 + 0.25 * std::sin (2.0 * 3.1415926535 * 520.0 * t)
                                                                 + 0.12 * std::sin (2.0 * 3.1415926535 * 1040.0 * t)));
                        buf.addSample (0, s0 + i, v);
                        buf.addSample (1, s0 + i, v);
                    }
                    for (int i = 0; i < tailLen && s0 + sylLen + i < total; ++i)
                    {
                        const double t = static_cast<double> (i) / sr;
                        const double decay = 0.22 * std::exp (-6.9077552789 * t / 0.65);
                        const float v = static_cast<float> (decay * (0.65 * std::sin (2.0 * 3.1415926535 * 520.0 * t) + 0.35 * nextNoise()));
                        buf.addSample (0, s0 + sylLen + i, v);
                        buf.addSample (1, s0 + sylLen + i, v * 0.96f);
                    }
                }
                tmpWav.deleteFile();
                juce::WavAudioFormat wav;
                if (auto out = tmpWav.createOutputStream())
                    if (auto writer = std::unique_ptr<juce::AudioFormatWriter> (wav.createWriterFor (out.release(), sr, 2, 24, {}, 0)))
                        writer->writeFromAudioSampleBuffer (buf, 0, total);
            }

            studio.project() = model::Project();
            studio.project().bpm = 120.0;
            const auto tr = studio.project().addTrack ("Lead Vocal", model::TrackKind::audio);
            const auto clipId = studio.project().addAudioClip (tr, tmpWav.getFullPathName().toStdString(), 0.0, 4.8);
            studio.selectClip (clipId);
            studio.changed();
            showDock (Dock::audio);
            audioEditor.openDeReverbForPreview();
            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                shoot (juce::String ("113-dereverb-") + id);
            }

            tmpWav.deleteFile();
            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // F05 · Mouth Click & Plosive Repair (ADR-0156): vocal with marked clicks (cyan) & P/B plosives (amber).
        {
            const auto lookBefore = currentLook().id;
            const auto before = studio.project();
            const auto tmpWav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms_f05_shot_mouth.wav");
            {
                constexpr double sr = 48000.0;
                constexpr int total = static_cast<int> (sr * 2.2);
                juce::AudioBuffer<float> buf (1, total);
                buf.clear();
                const double twoPi = 6.283185307179586;
                // Gentle voiced vowel segments with 2 mouth clicks and 2 P/B plosives
                for (int i = 0; i < total; ++i)
                {
                    const double t = static_cast<double> (i) / sr;
                    float v = 0.0f;
                    if ((t >= 0.15 && t <= 0.90) || (t >= 1.15 && t <= 1.95))
                        v += static_cast<float> (0.14 * std::sin (twoPi * 230.0 * t) + 0.07 * std::sin (twoPi * 460.0 * t));
                    // Mouth click 1 at 0.35 s (1.5 ms HF impulse)
                    if (t >= 0.350 && t < 0.3518)
                    {
                        const double u = (t - 0.350) / 0.0018;
                        v += static_cast<float> (0.55 * std::sin (3.1415926535 * u) * std::sin (twoPi * 4200.0 * (t - 0.350)));
                    }
                    // Plosive 1 ('P' wind burst) at 0.72..0.78 s (65 Hz sub-bass puff)
                    if (t >= 0.72 && t < 0.78)
                    {
                        const double u = (t - 0.72) / 0.06;
                        v += static_cast<float> (0.48 * std::sin (3.1415926535 * u) * std::sin (twoPi * 65.0 * (t - 0.72)));
                    }
                    // Mouth click 2 at 1.32 s
                    if (t >= 1.320 && t < 1.3216)
                    {
                        const double u = (t - 1.320) / 0.0016;
                        v += static_cast<float> (0.50 * std::sin (3.1415926535 * u) * std::sin (twoPi * 3800.0 * (t - 1.320)));
                    }
                    // Plosive 2 ('B' wind burst) at 1.65..1.72 s (72 Hz sub-bass puff)
                    if (t >= 1.65 && t < 1.72)
                    {
                        const double u = (t - 1.65) / 0.07;
                        v += static_cast<float> (0.44 * std::sin (3.1415926535 * u) * std::sin (twoPi * 72.0 * (t - 1.65)));
                    }
                    buf.setSample (0, i, std::clamp (v, -0.98f, 0.98f));
                }
                tmpWav.deleteFile();
                juce::WavAudioFormat wav;
                if (auto out = tmpWav.createOutputStream())
                    if (auto writer = std::unique_ptr<juce::AudioFormatWriter> (wav.createWriterFor (out.release(), sr, 1, 24, {}, 0)))
                        writer->writeFromAudioSampleBuffer (buf, 0, total);
            }

            studio.project() = model::Project();
            studio.project().bpm = 120.0;
            const auto tr = studio.project().addTrack ("Lead Vocal", model::TrackKind::audio);
            const auto clipId = studio.project().addAudioClip (tr, tmpWav.getFullPathName().toStdString(), 0.0, 4.4);
            studio.selectClip (clipId);
            studio.changed();
            showDock (Dock::audio);
            audioEditor.openMouthRepairForPreview();
            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                shoot (juce::String ("114-mouth-repair-") + id);
            }

            tmpWav.deleteFile();
            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // F06 · Adaptive Resonance Control (ADR-0157): Studio EQ with active resonance mode & live dynamic notch curve.
        {
            const auto lookBefore = currentLook().id;
            const auto before = studio.project();
            studio.project() = model::Project();
            studio.project().bpm = 120.0;
            const auto trId = studio.project().addTrack ("Lead Vocal", model::TrackKind::audio);
            const auto* tr = studio.project().findTrack (trId);
            const int ch = tr != nullptr ? tr->mixerChannel : 0;
            const auto eqId = studio.project().addEffect (ch, "studioEq", "Mr Studio EQ");
            if (auto* fx = studio.project().findEffect (eqId))
            {
                fx->params["b1Shape"] = 1.0f; // Bell
                fx->params["b1Freq"]  = 250.0f;
                fx->params["b1Gain"]  = -2.5f;
                fx->params["b1Q"]     = 1.4f;
                fx->params["resEnabled"]   = 1.0f;
                fx->params["resLowHz"]     = 500.0f;
                fx->params["resHighHz"]    = 10000.0f;
                fx->params["resSens"]      = 70.0f;
                fx->params["resMaxCut"]    = 9.0f;
                fx->params["resAttack"]    = 25.0f;
                fx->params["resRelease"]   = 140.0f;
                fx->params["resTransient"] = 70.0f;
            }
            studio.changed();

            // Simulate narrow sweeping resonance peaks around 2.8 kHz and 5.4 kHz for preview curve
            std::vector<float> curve (static_cast<size_t> (dsp::studioEq::resCurvePoints), 0.0f);
            for (int i = 0; i < dsp::studioEq::resCurvePoints; ++i)
            {
                const double frac = static_cast<double> (i) / static_cast<double> (dsp::studioEq::resCurvePoints - 1);
                const double hz = 20.0 * std::pow (1000.0, frac);
                const double d1 = std::log2 (hz / 2800.0);
                const double d2 = std::log2 (hz / 5400.0);
                curve[static_cast<size_t> (i)] = static_cast<float> (-8.2 * std::exp (-d1 * d1 / 0.015)
                                                                     -5.4 * std::exp (-d2 * d2 / 0.012));
            }

            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                StudioEqView view (studio, eqId);
                view.setSize (StudioEqView::defaultWidth, StudioEqView::defaultHeight);
                view.setPreviewResonanceCurve (curve);
                addAndMakeVisible (view);
                view.setCentrePosition (getLocalBounds().getCentre());
                shoot (juce::String ("115-adaptive-resonance-") + id);
                removeChildComponent (&view);
            }

            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // F08 · Find Similar Sounds (ADR-0158): Sample Browser ranked similarity results with % badges and category filter.
        {
            const auto lookBefore = currentLook().id;
            const auto tabBefore = browser.tab();
            const auto browserOpenBefore = browserVisible;
            const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-f08-shot-samples");
            (void) tempDir.deleteRecursively();
            (void) tempDir.createDirectory();
            auto touchWav = [&tempDir] (const juce::String& name)
            {
                const auto f = tempDir.getChildFile (name);
                (void) f.replaceWithText ("RIFF");
                return f;
            };
            const auto target = touchWav ("Snare_Tight_Dry_01.wav");
            const auto m1 = touchWav ("Snare_Punch_Quiet.wav");
            const auto m2 = touchWav ("Snare_Acoustic_Crack.wav");
            const auto m3 = touchWav ("Clap_Tight_Layer.wav");
            const auto m4 = touchWav ("Rimshot_Studio_03.wav");
            const auto m5 = touchWav ("Kick_Punch_909.wav");

            std::vector<model::samples::SimilarMatch> matches {
                { m1.getFullPathName().toStdString(), model::samples::Category::snare, 0.99, 0.45, { "tight" }, -1 },
                { m2.getFullPathName().toStdString(), model::samples::Category::snare, 0.92, 0.48, { "tight" }, -1 },
                { m3.getFullPathName().toStdString(), model::samples::Category::clap, 0.81, 0.36, {}, -1 },
                { m4.getFullPathName().toStdString(), model::samples::Category::snare, 0.76, 0.22, { "rim" }, -1 },
                { m5.getFullPathName().toStdString(), model::samples::Category::kick, 0.41, 0.52, { "909" }, 36 }
            };

            if (! browserVisible)
            {
                browserVisible = true;
                browser.setVisible (true);
                resized();
            }
            browser.setTab (BrowserPanel::Tab::samples);
            studio.setSimilarResultsInMemory (target, std::move (matches));

            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                shoot (juce::String ("116-find-similar-sounds-") + id);
            }

            studio.clearSimilarSearch();
            browser.setTab (tabBefore);
            if (browserVisible != browserOpenBefore)
            {
                browserVisible = browserOpenBefore;
                browser.setVisible (browserVisible);
                resized();
            }
            (void) tempDir.deleteRecursively();
            setLook (lookBefore, false);
        }

        // F07 · Cabinet IR A/B (ADR-0159): Mr Amp in User IR A/B mode with two loaded WAV IR slots, alignment shift & A/B blend.
        {
            const auto lookBefore = currentLook().id;
            const auto before = studio.project();
            const auto irDir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-f07-shot-irs");
            (void) irDir.deleteRecursively();
            (void) irDir.createDirectory();
            auto writeShotIr = [&irDir] (const juce::String& name, int impulseAt)
            {
                const auto f = irDir.getChildFile (name);
                juce::AudioBuffer<float> buf (1, 256);
                buf.clear();
                buf.setSample (0, impulseAt, 1.0f);
                juce::WavAudioFormat wav;
                if (std::unique_ptr<juce::OutputStream> out = f.createOutputStream())
                    if (auto w = wav.createWriterFor (out, juce::AudioFormatWriterOptions {}.withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (24)))
                        w->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
                return f;
            };
            const auto irA = writeShotIr ("4x12_V30_SM57_CapEdge.wav", 6);
            const auto irB = writeShotIr ("4x12_Greenback_R121.wav", 24);

            studio.project() = model::Project();
            studio.project().bpm = 120.0;
            const auto trId = studio.project().addTrack ("Rhythm Guitar", model::TrackKind::audio);
            const auto* tr = studio.project().findTrack (trId);
            const int ch = tr != nullptr ? tr->mixerChannel : 0;
            const auto ampId = studio.project().addEffect (ch, "mrAmp");
            if (auto* fx = studio.project().findEffect (ampId))
            {
                fx->params["mode"]       = 1.0f;
                fx->params["drive"]      = 0.58f;
                fx->params["cabMode"]    = 1.0f;
                fx->params["irBlend"]    = 0.35f;
                fx->params["irAlign"]    = 1.0f;
                fx->params["irTrimDb"]   = 1.5f;
                fx->params["oversample"] = 1.0f;
                fx->irPathA = irA.getFullPathName().toStdString();
                fx->irPathB = irB.getFullPathName().toStdString();
            }
            studio.changed();

            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                MrAmpView view (studio, ampId);
                view.setSize (MrAmpView::baseWidth, MrAmpView::baseHeight);
                addAndMakeVisible (view);
                view.setCentrePosition (getLocalBounds().getCentre());
                shoot (juce::String ("117-cabinet-ir-ab-") + id);
                removeChildComponent (&view);
            }

            (void) irDir.deleteRecursively();
            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // F10 · DAWproject Exchange (ADR-0160): Import/Export Compatibility Report & explicit replacement confirmation.
        {
            const auto lookBefore = currentLook().id;
            dawproject::CompatibilityReport sampleReport;
            sampleReport.isImport = true;
            sampleReport.tracksMapped = 3;
            sampleReport.audioClipsMapped = 2;
            sampleReport.midiClipsMapped = 2;
            sampleReport.midiNotesMapped = 24;
            sampleReport.tempoChangesMapped = 2;
            sampleReport.mappedSummary = {
                "Tracks: 3 (Lead Vocal, Rhodes Keys, Bass)",
                "Audio clips (positions, offsets, fades, gain): 2",
                "MIDI clips & notes: 2 clips, 24 notes",
                "Tempo & time signature (120 BPM, 2 tempo changes)",
                "Mixer channel levels, pan, mute and solo"
            };
            sampleReport.unsupportedFields = {
                "Track 'Lead Vocal': unsupported device not loaded (Built-in: Mr Studio EQ)",
                "Track 'Rhodes Keys': unsupported device not loaded (Plugin: VintageKeys.vst3)"
            };

            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                DawProjectReportView view (sampleReport, "Door_Half_Open_Exchange.dawproject", true, {});
                view.setSize (620, 410);
                addAndMakeVisible (view);
                view.setCentrePosition (getLocalBounds().getCentre());
                shoot (juce::String ("118-dawproject-exchange-") + id);
                removeChildComponent (&view);
            }
            setLook (lookBefore, false);
        }

        // F09 · Create a Playable Instrument (ADR-0161): Key & Velocity mapping editor with soft/hard layers, RR, release & auto-sampler.
        {
            const auto lookBefore = currentLook().id;
            const auto before = studio.project();
            studio.project() = model::Project();
            const auto instId = studio.project().addInstrument ("Felt Piano (Multi-Zone)", model::InstrumentKind::sampler);
            if (auto* inst = studio.project().findInstrument (instId))
            {
                inst->sampler.oneShot = false;
                inst->sampler.zones = {
                    { "felt_C2_soft_rr1.wav",  36, 24, 47,  1,  64, 1, false, 0.0f, 0.0f },
                    { "felt_C2_soft_rr2.wav",  36, 24, 47,  1,  64, 1, false, 0.0f, 0.0f },
                    { "felt_C2_hard.wav",      36, 24, 47, 65, 127, 0, false, 0.0f, 0.0f },
                    { "felt_C4_soft_rr1.wav",  60, 48, 71,  1,  64, 1, false, 0.0f, 0.0f },
                    { "felt_C4_hard.wav",      60, 48, 71, 65, 127, 0, false, 0.0f, 0.0f },
                    { "felt_C6_soft.wav",      84, 72, 96,  1,  64, 0, false, 0.0f, 0.0f },
                    { "felt_C6_hard.wav",      84, 72, 96, 65, 127, 0, false, 0.0f, 0.0f },
                    { "felt_key_release.wav",  60, 24, 96,  1, 127, 0, true,  -3.0f, 0.0f }
                };
            }
            (void) studio.project().addInstrument ("Studio Synth Keys", model::InstrumentKind::synth);
            studio.changed();

            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                PlayableInstrumentView view (studio, instId);
                view.setSize (PlayableInstrumentView::defaultWidth, PlayableInstrumentView::defaultHeight);
                addAndMakeVisible (view);
                view.setCentrePosition (getLocalBounds().getCentre());
                shoot (juce::String ("119-playable-instrument-") + id);
                removeChildComponent (&view);
            }

            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // F11 · Single-Cycle Scope (ADR-0162): FrequencyView with pitch-locked single-cycle scope, 4x averaging & Before/After overlay.
        {
            const auto lookBefore = currentLook().id;
            const auto before = studio.project();
            studio.project() = model::Project();
            model::MixerChannel bassCh;
            bassCh.name = "Driven Bass";
            bassCh.role = "bass";
            studio.project().mixer.push_back (bassCh);
            const int chIdx = static_cast<int> (studio.project().mixer.size()) - 1;
            (void) model::frequency::ensureStudioEq (studio.project(), chIdx);
            studio.changed();

            constexpr double sr = 48000.0;
            constexpr int n = 8192;
            std::vector<float> preMono (static_cast<size_t> (n));
            std::vector<float> postMono (static_cast<size_t> (n));
            for (int i = 0; i < n; ++i)
            {
                const double ph = juce::MathConstants<double>::twoPi * 110.0 * static_cast<double> (i) / sr;
                const double clean = 0.68 * std::sin (ph) + 0.14 * std::sin (2.0 * ph);
                preMono[static_cast<size_t> (i)] = static_cast<float> (clean);
                postMono[static_cast<size_t> (i)] = static_cast<float> (std::tanh (3.1 * clean) * 0.82);
            }

            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                FrequencyView view (studio);
                view.currentChannel = [chIdx] { return chIdx; };
                view.setSize (920, 560);
                view.setScopeVisible (true);
                view.setScopeAveraging (true);
                view.setScopeCompareBeforeAfter (true);
                view.holdSpectrum (postMono, sr);
                view.holdScope (preMono, postMono, sr);
                addAndMakeVisible (view);
                view.setCentrePosition (getLocalBounds().getCentre());
                shoot (juce::String ("120-single-cycle-scope-") + id);
                removeChildComponent (&view);
            }

            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // F12 · Spectral Delay (ADR-0163): 3-region multiband spectral delay UI with draggable crossovers & echo ladder.
        {
            const auto lookBefore = currentLook().id;
            const auto before = studio.project();
            studio.project() = model::Project();
            model::MixerChannel ch;
            ch.name = "Synth Pad";
            studio.project().mixer.push_back (ch);
            const auto fxId = studio.project().addEffect (1, "mrSpectralDelay");
            if (auto* fx = studio.project().findEffect (fxId))
            {
                fx->params["lowMidHz"] = 250.0f;
                fx->params["midHighHz"] = 2500.0f;
                fx->params["lowMs"] = 340.0f;
                fx->params["lowFb"] = 38.0f;
                fx->params["midMs"] = 190.0f;
                fx->params["midFb"] = 48.0f;
                fx->params["highMs"] = 85.0f;
                fx->params["highFb"] = 58.0f;
                fx->params["highGain"] = 2.0f;
                fx->params["mix"] = 52.0f;
            }
            studio.changed();

            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                MrSpectralDelayView view (studio, fxId);
                view.setSize (MrSpectralDelayView::defaultWidth, MrSpectralDelayView::defaultHeight);
                addAndMakeVisible (view);
                view.setCentrePosition (getLocalBounds().getCentre());
                shoot (juce::String ("121-spectral-delay-") + id);
                removeChildComponent (&view);
            }

            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // F13 · Live Granular Texture (ADR-0164): Frozen vowel capture cloud with position/spread window & saved seed.
        {
            const auto lookBefore = currentLook().id;
            const auto before = studio.project();
            studio.project() = model::Project();
            model::MixerChannel ch;
            ch.name = "Vocal Texture";
            studio.project().mixer.push_back (ch);
            const auto fxId = studio.project().addEffect (1, "mrGranular");
            if (auto* fx = studio.project().findEffect (fxId))
            {
                fx->params["hold"] = 1.0f;
                fx->params["grainMs"] = 125.0f;
                fx->params["density"] = 16.0f;
                fx->params["pitch"] = 12.0f;
                fx->params["position"] = 38.0f;
                fx->params["spread"] = 62.0f;
                fx->params["mix"] = 56.0f;
                fx->params["seed"] = 2026.0f;
            }
            studio.changed();

            dsp::granular::Telemetry previewTel;
            previewTel.holding = true;
            previewTel.hasCapture = true;
            previewTel.captureMissing = false;
            previewTel.activeVoices = 10;
            previewTel.capturedSeconds = 2.0f;
            previewTel.bufferSeconds = 2.0f;
            for (int i = 0; i < dsp::granular::waveformBins; ++i)
            {
                const double t = static_cast<double> (i) / static_cast<double> (dsp::granular::waveformBins - 1);
                const double env = 0.25 + 0.65 * std::abs (std::sin (t * 3.14159265 * 2.5)) * (0.65 + 0.35 * std::cos (t * 17.0));
                previewTel.envelope[static_cast<size_t> (i)] = static_cast<float> (std::clamp (env, 0.12, 0.94));
            }

            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                MrGranularView view (studio, fxId);
                view.setSize (MrGranularView::defaultWidth, MrGranularView::defaultHeight);
                view.setPreviewTelemetry (previewTel);
                addAndMakeVisible (view);
                view.setCentrePosition (getLocalBounds().getCentre());
                shoot (juce::String ("122-live-granular-") + id);
                removeChildComponent (&view);
            }

            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // F14 · Modeled Plucked Strings (ADR-0165): Fretboard dock + interactive physical-model string editor.
        {
            const auto lookBefore = currentLook().id;
            const auto before = studio.project();
            studio.project() = model::Project();
            const auto plId = studio.project().addInstrument ("Acoustic Steel", model::InstrumentKind::plucked);
            if (auto* inst = studio.project().findInstrument (plId))
            {
                const auto p = dsp::plucked::presetParams ("steel");
                inst->preset = "steel";
                inst->plucked = { p.excitationPosition, p.damping, p.velocityResponse, p.tuningCents, p.release, p.bodyResonance };
            }
            studio.selectInstrument (plId);
            studio.changed();
            showDock (Dock::fretboard);
            fretboard.setManualChord (4, model::harmony::Quality::major);   // E major open guitar chord

            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                PluckedStringEditor view (studio, plId);
                view.setSize (PluckedStringEditor::defaultWidth, PluckedStringEditor::defaultHeight);
                addAndMakeVisible (view);
                view.setTopLeftPosition ((getWidth() - view.getWidth()) / 2, 72);
                shoot (juce::String ("123-plucked-strings-") + id);
                removeChildComponent (&view);
            }

            setLook (lookBefore, false);
            studio.project() = before;
            studio.changed();
        }

        // Add Effect Picker fix (ADR-0167): host-bounded scrollable picker with 10 eligible plugins & pinned footer.
        {
            const auto lookBefore = currentLook().id;
            const auto sizeBefore = getLocalBounds();
            showDock (Dock::mixer);
            setSize (1280, 720);

            engine::PluginCatalog demoCatalog;
            for (int i = 1; i <= 10; ++i)
            {
                engine::PluginEntry e;
                const auto num = juce::String (i).paddedLeft ('0', 2);
                e.path = "C:/TestPlugins/ThirdParty_FX_" + num + ".vst3";
                e.name = "ThirdParty FX " + num;
                e.vendor = "AuditDSP";
                e.format = "VST3";
                e.stableId = "audit.fx." + num;
                e.isInstrument = false;
                e.outcome = engine::ProbeOutcome::ok;
                e.presentOnDisk = true;
                demoCatalog.put (e);
            }
            engine::PluginPolicy demoPolicy;

            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                EffectPicker picker ([] (EffectPicker::Choice) {}, &demoCatalog, &demoPolicy);
                const juce::Rectangle<int> anchorInHost (480, 640, 88, 20);
                const auto layout = EffectPicker::computePopupLayout (getLocalBounds(), anchorInHost, picker.resultCount());
                picker.setSize (layout.contentWidth, layout.contentHeight);
                juce::CallOutBox box (picker, layout.effectiveAnchorInHost, this);
                picker.attachHost (this, nullptr, anchorInHost);
                // Scroll down to prove the last built-in effect, 7th-10th plugins, and pinned Plugin file... are all reachable.
                picker.scrollToRow (picker.resultCount() - 1);
                picker.resultsList().selectRow (picker.resultCount() - 1);
                shoot (juce::String ("124-add-effect-picker-") + id);
            }

            // Shared Co-Producer AI Connections dialog (ADR-0168) in Studio Night & Paper Atelier (zero secrets).
            for (const auto* id : { "studio-night", "paper-atelier" })
            {
                setLook (id, false);
                juce::PNGImageFormat png;
                juce::FileOutputStream out (folder.getChildFile (juce::String ("125-ai-connections-") + id + ".png"));
                if (out.openedOk())
                {
                    out.setPosition (0);
                    out.truncate();
                    png.writeImageToStream (assistant.settingsSnapshot (juce::String (id) == "studio-night"), out);
                }
            }

            setSize (sizeBefore.getWidth(), sizeBefore.getHeight());
            setLook (lookBefore, false);
        }

        // Phase 1 UI Framework v5 & External JSON Theme Manager (ADR-0195):
        // Setup -> Appearance -> Theme Manager, Pilot 4, migrated vintage views, and 5 instrument families.
        {
            const auto lookBefore = currentLook().id;
            const auto songBefore = studio.project();
            const auto saveImage = [&folder] (const juce::String& name, const juce::Image& img)
            {
                juce::PNGImageFormat png;
                juce::FileOutputStream out (folder.getChildFile (name + ".png"));
                if (out.openedOk())
                {
                    out.setPosition (0);
                    out.truncate();
                    png.writeImageToStream (img, out);
                }
            };

            // Build Midnight Mint in-memory from High Contrast (verbatim brief Section 5 colours)
            model::theme::ThemeDocument midnightMint;
            for (const auto& f : factoryThemeDocuments())
                if (f.id == "high-contrast")
                    midnightMint = f;
            midnightMint.id = "user.4ec5e2da-9321-4f4f-8279-376dbfb7635d";
            midnightMint.name = "Midnight Mint";
            midnightMint.description = "High Contrast with a mint signal and cool playhead";
            midnightMint.colours["accent"] = 0xff62e2c3u;
            midnightMint.colours["accentSoft"] = 0x3362e2c3u;
            midnightMint.colours["playhead"] = 0xffb7f6e6u;

            // 1. Setup -> Appearance -> Theme Manager in High Contrast, Porcelain, 3 Soft Looks, and Midnight Mint
            {
                SetupWindow setupWin (studio, *appSettings, {});
                setupWin.showPage (SetupWindow::Page::appearance);
                setupWin.setVisible (false);
                setupWin.content().setSize (1100, 760);

                for (const auto* id : { "high-contrast", "porcelain", "paper-atelier-soft", "gallery-soft", "linen-soft" })
                {
                    setLook (id, false);
                    setupWin.content().sendLookAndFeelChange();
                    saveImage (juce::String ("130-v5-theme-manager-") + id,
                               setupWin.content().createComponentSnapshot (setupWin.content().getLocalBounds()));
                }
                // Capture Midnight Mint using an isolated temporary ThemeManager so Midnight Mint is
                // genuinely card #15 ("15 of 15 Looks") and marked "in use" without touching %APPDATA%.
                {
                    const auto tempRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                              .getChildFile ("ms-shot-midnight-mint-" + juce::String (juce::Random::getSystemRandom().nextInt (999999)));
                    tempRoot.createDirectory();
                    ThemeManager shotMgr (tempRoot, nullptr);
                    shotMgr.onBroadcastLookChange = [this] { broadcastLookChange(); };
                    shotMgr.initialize (false);
                    (void) shotMgr.saveUserTheme (midnightMint, {}, true, ThemeManager::Origin::user);
                    auto* prevGlobal = ThemeManager::globalInstance();
                    ThemeManager::setGlobalInstance (&shotMgr);

                    SetupWindow mintWin (studio, *appSettings, {});
                    mintWin.showPage (SetupWindow::Page::appearance);
                    mintWin.setVisible (false);
                    mintWin.content().setSize (1100, 760);
                    mintWin.content().sendLookAndFeelChange();
                    saveImage ("130-v5-theme-manager-midnight-mint",
                               mintWin.content().createComponentSnapshot (mintWin.content().getLocalBounds()));

                    ThemeManager::setGlobalInstance (prevGlobal);
                    tempRoot.deleteRecursively();
                    if (themeManager != nullptr)
                        themeManager->rescan();
                }
            }

            // 2. Pilot 4 (Mr Tape, Mr OSS, Mr De-esser via EffectEditor, Mr Studio EQ) & migrated vintage views
            studio.project() = model::Project();
            model::MixerChannel ch;
            ch.name = "Lead Vox";
            studio.project().mixer.push_back (ch);
            const auto tapeId = studio.project().addEffect (1, "mrTape");
            const auto ossId = studio.project().addEffect (1, "mrOss");
            const auto deEsserId = studio.project().addEffect (1, "deEsser");
            const auto eqId = studio.project().addEffect (1, "studioEq");
            const auto comperoId = studio.project().addEffect (1, "mrCompero");
            const auto diodeId = studio.project().addEffect (1, "mrDiodeCrush");
            const auto muId = studio.project().addEffect (1, "mrMuComp");
            studio.changed();

            auto capturePlugin = [&] (const juce::String& prefix, juce::Component& view, int w, int h, bool includeMidnightMint)
            {
                view.setSize (w, h);
                addAndMakeVisible (view);
                view.setCentrePosition (getLocalBounds().getCentre());
                for (const auto* id : { "high-contrast", "porcelain" })
                {
                    setLook (id, false);
                    view.sendLookAndFeelChange();
                    saveImage (prefix + "-" + id, view.createComponentSnapshot (view.getLocalBounds()));
                }
                if (includeMidnightMint)
                {
                    applyThemeDocument (midnightMint);
                    broadcastLookChange();
                    view.sendLookAndFeelChange();
                    saveImage (prefix + "-midnight-mint", view.createComponentSnapshot (view.getLocalBounds()));
                }
                removeChildComponent (&view);
            };

            { MrTapeView v (studio, tapeId); capturePlugin ("131-v5-pilot-mr-tape", v, MrTapeView::baseWidth, MrTapeView::baseHeight, true); }
            { MrOssView v (studio, ossId); capturePlugin ("132-v5-pilot-mr-oss", v, MrOssView::baseWidth, MrOssView::baseHeight, false); }
            { EffectEditor v (studio, deEsserId); capturePlugin ("133-v5-pilot-de-esser", v, v.getWidth(), v.getHeight(), true); }
            { StudioEqView v (studio, eqId); capturePlugin ("134-v5-pilot-studio-eq", v, StudioEqView::defaultWidth, StudioEqView::defaultHeight, false); }
            { MrComperoView v (studio, comperoId); capturePlugin ("135-v5-migrated-mr-compero", v, MrComperoView::baseWidth, MrComperoView::baseHeight, false); }
            { MrDiodeCrushView v (studio, diodeId); capturePlugin ("136-v5-migrated-mr-diode-crush", v, MrDiodeCrushView::baseWidth, MrDiodeCrushView::baseHeight, false); }
            { MrMuCompView v (studio, muId); capturePlugin ("137-v5-migrated-mr-mu-comp", v, MrMuCompView::baseWidth, MrMuCompView::baseHeight, false); }

            // 3. All 5 Instrument Families (Studio Synth, Plucked Strings, Drums, General MIDI, Sampler)
            studio.project() = model::Project();
            const auto synthId = studio.project().addInstrument ("Lead Synth", model::InstrumentKind::synth);
            const auto pluckedId = studio.project().addInstrument ("Steel Guitar", model::InstrumentKind::plucked);
            (void) studio.project().addInstrument ("Kick", model::InstrumentKind::kick);
            (void) studio.project().addInstrument ("Acoustic Piano (GM)", model::InstrumentKind::soundfont);
            (void) studio.project().addInstrument ("Vocal Chop Sampler", model::InstrumentKind::sampler);
            studio.selectInstrument (synthId);
            studio.changed();
            showDock (Dock::rack);

            for (const auto* id : { "high-contrast", "porcelain" })
            {
                setLook (id, false);
                shoot (juce::String ("138-v5-instruments-5-families-rack-") + id);
            }
            { SynthEditor v (studio, synthId); capturePlugin ("139-v5-instrument-synth", v, 860, 520, false); }
            { PluckedStringEditor v (studio, pluckedId); capturePlugin ("140-v5-instrument-plucked", v, PluckedStringEditor::defaultWidth, PluckedStringEditor::defaultHeight, false); }

            // 4. ADR-0196 Theme Manager Gap Closure & Full v5 Plugin Compliance Proof (141..151)
            {
                setLook ("high-contrast", false);
                const auto tempGapRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                             .getChildFile ("ms-shot-tm-gaps-" + juce::String (juce::Random::getSystemRandom().nextInt (999999)));
                tempGapRoot.createDirectory();
                ThemeManager gapMgr (tempGapRoot, nullptr);
                gapMgr.initialize (false);

                auto findFactoryDoc = [] (const std::string& fid)
                {
                    for (const auto& f : factoryThemeDocuments())
                        if (f.id == fid)
                            return f;
                    return factoryThemeDocuments().front();
                };

                // Seed one existing user Look so the pack triggers a real Conflict row alongside New + Invalid
                auto conflictDoc = findFactoryDoc ("high-contrast");
                conflictDoc.id = model::theme::generateUserThemeId();
                conflictDoc.name = "Mint Conflict";
                conflictDoc.creator = "Studio User";
                conflictDoc.colours["accent"] = midnightMint.colours["accent"];
                conflictDoc.colours["accentSoft"] = midnightMint.colours["accentSoft"];
                (void) gapMgr.saveUserTheme (conflictDoc, {}, false, ThemeManager::Origin::user);

                auto newDoc = findFactoryDoc ("afterglow");
                newDoc.id = model::theme::generateUserThemeId();
                newDoc.name = "Amber Slate";
                newDoc.creator = "Theme Author";

                auto conflictUpdated = conflictDoc;
                const auto studioDoc = findFactoryDoc ("studio-dark");
                conflictUpdated.colours["accent"] = studioDoc.colours.at ("accent");
                conflictUpdated.colours["accentSoft"] = studioDoc.colours.at ("accentSoft");

                auto brokenDoc = findFactoryDoc ("high-contrast");
                brokenDoc.id = "bad id!";
                brokenDoc.name = "Broken Entry";
                brokenDoc.colours.erase ("canvas");

                model::theme::ThemePackDocument pack;
                pack.name = "Community Pack Sample";
                pack.creator = "QA Pack";
                pack.themes = { newDoc, conflictUpdated, brokenDoc };
                const auto packFile = tempGapRoot.getChildFile ("community-sample.mrthemes.json");
                packFile.replaceWithText (juce::String::fromUTF8 (model::theme::serializeThemePackJson (pack).c_str()));

                // 141: Interactive Import Review Dialog (failed-pack safeguard active + New + Conflict + Invalid)
                {
                    auto plan = gapMgr.analyzeImportFile (packFile);
                    ImportReviewDialog dlg (std::move (plan));
                    dlg.setSize (ImportReviewDialog::defaultWidth, ImportReviewDialog::defaultHeight);
                    addAndMakeVisible (dlg);
                    dlg.setCentrePosition (getLocalBounds().getCentre());
                    dlg.sendLookAndFeelChange();
                    saveImage ("141-v5-import-review-dialog", dlg.createComponentSnapshot (dlg.getLocalBounds()));
                    removeChildComponent (&dlg);
                }

                // 142: Inline Dirty-Draft External-Edit Conflict Bar (Compare / Reload / Save Local As New / Keep Local)
                {
                    auto activeDoc = findFactoryDoc ("high-contrast");
                    activeDoc.id = model::theme::generateUserThemeId();
                    activeDoc.name = "Studio Dawn";
                    activeDoc.creator = "Studio User";
                    (void) gapMgr.saveUserTheme (activeDoc, {}, true, ThemeManager::Origin::user);
                    const auto savedEntry = gapMgr.findEntry (activeDoc.id);

                    LooksView lv (&gapMgr, nullptr);
                    lv.beginEditingLook (activeDoc.id);
                    lv.setDraft ("Studio Dawn (Unsaved Local)", "#12151C #1B202A #272E3C #EDF1F7 #FF6B2C");

                    // Externally modify the active Look on disk while draft is dirty
                    if (savedEntry.has_value() && savedEntry->file.existsAsFile())
                    {
                        auto diskDoc = activeDoc;
                        diskDoc.name = "Studio Dawn (External Disk)";
                        diskDoc.colours["accent"] = midnightMint.colours["accent"];
                        diskDoc.colours["accentSoft"] = midnightMint.colours["accentSoft"];
                        savedEntry->file.replaceWithText (juce::String::fromUTF8 (model::theme::serializeThemeJson (diskDoc).c_str()));
                        gapMgr.pollWatchedDirectory (true);
                    }

                    const int totalH = lv.layout (1040);
                    lv.setSize (1040, std::max (720, totalH));
                    addAndMakeVisible (lv);
                    lv.sendLookAndFeelChange();
                    saveImage ("142-v5-external-conflict-bar", lv.createComponentSnapshot ({ 0, 0, 1040, 720 }));
                    removeChildComponent (&lv);
                }

                tempGapRoot.deleteRecursively();

                // 143..151: Full All Plugins UI Framework v5 visual proof (EffectEditor, MrAmp, MrTremolo, MrTape)
                studio.project() = model::Project();
                model::MixerChannel v5Ch;
                v5Ch.name = "Guitar Bus";
                studio.project().mixer.push_back (v5Ch);

                const auto eqFxId = studio.project().addEffect (1, "eq");
                if (auto* fx = studio.project().findEffect (eqFxId))
                {
                    fx->params["lowCut"] = 75.0f;
                    fx->params["lowGain"] = 3.5f;
                    fx->params["midFreq"] = 1250.0f;
                    fx->params["midGain"] = 4.2f;
                    fx->params["midQ"] = 1.6f;
                    fx->params["highGain"] = -1.8f;
                    fx->params["highCut"] = 14500.0f;
                }
                const auto compFxId = studio.project().addEffect (1, "compressor");
                if (auto* fx = studio.project().findEffect (compFxId))
                {
                    fx->params["threshold"] = -18.0f;
                    fx->params["ratio"] = 4.0f;
                    fx->params["makeup"] = 3.0f;
                }
                const auto fetFxId = studio.project().addEffect (1, "fetCompressor");
                if (auto* fx = studio.project().findEffect (fetFxId))
                {
                    fx->params["input"] = 26.0f;
                    fx->params["output"] = 18.0f;
                    fx->params["ratio"] = 2.0f;
                }
                const auto ampFxId = studio.project().addEffect (1, "mrAmp");
                const auto tremFxId = studio.project().addEffect (1, "mrTremolo");
                const auto tapeV5Id = studio.project().addEffect (1, "mrTape");
                studio.changed();

                auto snapSingle = [&] (const juce::String& name, const char* lookId, juce::Component& view, int w, int h)
                {
                    setLook (lookId, false);
                    view.setSize (w, h);
                    addAndMakeVisible (view);
                    view.setCentrePosition (getLocalBounds().getCentre());
                    view.sendLookAndFeelChange();
                    saveImage (name, view.createComponentSnapshot (view.getLocalBounds()));
                    removeChildComponent (&view);
                };

                {
                    EffectEditor v (studio, eqFxId);
                    snapSingle ("143-v5-mr-eq-high-contrast", "high-contrast", v, PluginChrome::standardWidth, PluginChrome::standardHeight);
                    snapSingle ("144-v5-mr-eq-porcelain", "porcelain", v, PluginChrome::standardWidth, PluginChrome::standardHeight);
                    v.setControlsDrawerOpen (true);
                    snapSingle ("145-v5-mr-eq-controls-drawer", "high-contrast", v, PluginChrome::standardWidth, PluginChrome::standardHeight);
                }
                {
                    EffectEditor v (studio, compFxId);
                    snapSingle ("146-v5-mr-compressor-high-contrast", "high-contrast", v, PluginChrome::standardWidth, PluginChrome::standardHeight);
                }
                {
                    EffectEditor v (studio, fetFxId);
                    snapSingle ("147-v5-mr-fet-high-contrast", "high-contrast", v, PluginChrome::standardWidth, PluginChrome::standardHeight);
                }
                {
                    MrAmpView v (studio, ampFxId);
                    snapSingle ("148-v5-mr-amp-high-contrast", "high-contrast", v, MrAmpView::baseWidth, MrAmpView::baseHeight);
                    snapSingle ("149-v5-mr-amp-porcelain", "porcelain", v, MrAmpView::baseWidth, MrAmpView::baseHeight);
                }
                {
                    MrTremoloView v (studio, tremFxId);
                    snapSingle ("150-v5-mr-tremolo-high-contrast", "high-contrast", v, MrTremoloView::baseWidth, MrTremoloView::baseHeight);
                }
                {
                    MrTapeView v (studio, tapeV5Id);
                    snapSingle ("151-v5-mr-tape-high-contrast-v5", "high-contrast", v, MrTapeView::baseWidth, MrTapeView::baseHeight);
                }

                // 152..157: Mr Lovendor (ADR-0197) native v5 editor scenes across Looks, states, and scales
                const auto lovFxId = studio.project().addEffect (1, "mrLovendor");
                if (auto* fx = studio.project().findEffect (lovFxId))
                {
                    // Exact B01 (Electric / Pick Definition) preset state for clean preset display
                    fx->params["diPower"]      = 1.0f;
                    fx->params["diLevel"]      = 46.0f;
                    fx->params["diMix"]        = 48.0f;
                    fx->params["ndPower"]      = 1.0f;
                    fx->params["ndFrequency"]  = 95.0f;
                    fx->params["ndBoost"]      = 1.2f;
                    fx->params["ndOutput"]     = -0.4f;
                    fx->params["masterVolume"] = -0.6f;
                }
                studio.changed();

                {
                    MrLovendorView v (studio, lovFxId);
                    v.setPreviewTelemetry (-2.4f, -7.2f, -6.8f, false);
                    snapSingle ("152-v5-mr-lovendor-high-contrast", "high-contrast", v, MrLovendorView::baseWidth, MrLovendorView::baseHeight);
                    snapSingle ("153-v5-mr-lovendor-porcelain", "porcelain", v, MrLovendorView::baseWidth, MrLovendorView::baseHeight);
                }

                // 154: ND bypassed (white label on dark backing) + DI active
                if (auto* fx = studio.project().findEffect (lovFxId))
                {
                    fx->params["diPower"] = 1.0f;
                    fx->params["ndPower"] = 0.0f;
                }
                studio.changed();
                {
                    MrLovendorView vByp (studio, lovFxId);
                    vByp.setPreviewTelemetry (-4.1f, -9.4f, -9.1f, false);
                    snapSingle ("154-v5-mr-lovendor-nd-bypassed", "porcelain", vByp, MrLovendorView::baseWidth, MrLovendorView::baseHeight);
                }

                // Restore both active for custom dark Look & scale captures
                if (auto* fx = studio.project().findEffect (lovFxId))
                {
                    fx->params["diPower"] = 1.0f;
                    fx->params["ndPower"] = 1.0f;
                }
                studio.changed();
                {
                    MrLovendorView v (studio, lovFxId);
                    v.setPreviewTelemetry (-1.6f, -5.8f, -6.1f, false);

                    // 155: Custom dark Look ("Midnight Mint", reusing the in-memory ThemeDocument above)
                    {
                        applyThemeDocument (midnightMint);
                        broadcastLookChange();
                        v.setSize (MrLovendorView::baseWidth, MrLovendorView::baseHeight);
                        addAndMakeVisible (v);
                        v.setCentrePosition (getLocalBounds().getCentre());
                        v.sendLookAndFeelChange();
                        saveImage ("155-v5-mr-lovendor-midnight-mint", v.createComponentSnapshot (v.getLocalBounds()));
                        removeChildComponent (&v);
                    }

                    // 156: 50% compact scale
                    snapSingle ("156-v5-mr-lovendor-scale-50", "studio-night", v,
                                juce::roundToInt (static_cast<float> (MrLovendorView::baseWidth) * 0.5f),
                                juce::roundToInt (static_cast<float> (MrLovendorView::baseHeight) * 0.5f));

                    // 157: 150% scaled size
                    snapSingle ("157-v5-mr-lovendor-scale-150", "studio-night", v,
                                juce::roundToInt (static_cast<float> (MrLovendorView::baseWidth) * 1.5f),
                                juce::roundToInt (static_cast<float> (MrLovendorView::baseHeight) * 1.5f));
                }

                // Mr Air (ADR-0216): Looks, states and sizes
                {
                    const auto airId = studio.project().addEffect (1, "mrAir");
                    if (auto* fx = studio.project().findEffect (airId))
                        fx->params = { { "presence", 42.0f }, { "air", 24.0f }, { "smooth", 55.0f }, { "trim", -0.6f } };
                    studio.changed();
                    MrAirView v (studio, airId);
                    dsp::mrAir::Telemetry t;
                    t.rmsDb = -20.5f;
                    t.peakLeftDb = t.peakRightDb = -9.1f;
                    t.presenceHeld = 0.24f;
                    t.airHeld = 0.35f;
                    t.hasSignal = true;
                    v.setPreviewTelemetry (t);
                    for (const char* look : { "studio-night", "porcelain", "high-contrast" })
                        snapSingle ("mr-air-" + juce::String (look), look, v, MrAirView::baseWidth, MrAirView::baseHeight);
                    for (const int percent : { 50, 75, 150, 200 })
                        snapSingle ("mr-air-scale-" + juce::String (percent), "studio-night", v, MrAirView::baseWidth * percent / 100, MrAirView::baseHeight * percent / 100);
                    t.clipped = true;
                    v.setPreviewTelemetry (t);
                    v.hearButton().setToggleState (true, juce::dontSendNotification);
                    v.linkButton().setToggleState (true, juce::dontSendNotification);
                    snapSingle ("mr-air-states", "studio-night", v, MrAirView::baseWidth, MrAirView::baseHeight);
                    studio.project().findEffect (airId)->bypassed = true;
                    studio.changed();
                    MrAirView off (studio, airId);
                    snapSingle ("mr-air-bypassed", "studio-night", off, MrAirView::baseWidth, MrAirView::baseHeight);
                }
                // Mr ClarAir (ADR-0217): Looks, states and sizes
                {
                    const auto clarId = studio.project().addEffect (1, "mrClarAir");
                    if (auto* fx = studio.project().findEffect (clarId))
                        fx->params = { { "contourCut1", 1.0f }, { "contourDb1", 2.2f }, { "shineDb1", 3.6f }, { "outputDb", 0.2f } };
                    studio.changed();
                    MrClarAirView v (studio, clarId);
                    dsp::mrClarAir::Telemetry t;
                    t.inputPeakDb = { -9.4f, -10.1f };
                    t.outputPeakDb = { -8.8f, -9.6f };
                    t.vuDb = -19.3f;
                    v.setPreviewTelemetry (t);
                    for (const char* look : { "studio-night", "porcelain", "high-contrast" })
                        snapSingle ("mr-clarair-" + juce::String (look), look, v, MrClarAirView::baseWidth, MrClarAirView::baseHeight);
                    for (const int percent : { 50, 75, 150, 200 })
                        snapSingle ("mr-clarair-scale-" + juce::String (percent), "studio-night", v, MrClarAirView::baseWidth * percent / 100, MrClarAirView::baseHeight * percent / 100);
                    v.setMode (2);
                    v.selectLane (1);
                    v.setShineShape (3);
                    v.commitText (MrClarAirView::contourDial, "12");
                    v.commitText (MrClarAirView::shineDial, "9");
                    t.inputClipped = t.outputClipped = true;
                    v.setPreviewTelemetry (t);
                    // This demo song has no listeners, so a new window shows the edits.
                    MrClarAirView side (studio, clarId);
                    side.selectLane (1);
                    side.setPreviewTelemetry (t);
                    snapSingle ("mr-clarair-mid-side", "studio-night", side, MrClarAirView::baseWidth, MrClarAirView::baseHeight);
                    snapSingle ("mr-clarair-mid-side-50", "studio-night", side, MrClarAirView::baseWidth / 2, MrClarAirView::baseHeight / 2);
                    side.setGraphShown (false);
                    snapSingle ("mr-clarair-no-graph", "studio-night", side, MrClarAirView::baseWidth, MrClarAirView::baseHeight);
                    studio.project().findEffect (clarId)->bypassed = true;
                    studio.changed();
                    MrClarAirView off (studio, clarId);
                    snapSingle ("mr-clarair-bypassed", "studio-night", off, MrClarAirView::baseWidth, MrClarAirView::baseHeight);
                }
            }

            // 160-163: Mr Drummer's window (ADR-0226)
            {
                const auto drummerId = studio.project().addInstrument ("Mr Drummer", model::InstrumentKind::drummer);
                studio.changed();
                MrDrummerView view (studio, drummerId);
                for (const auto& pair : std::array<std::pair<const char*, const char*>, 3> {{
                        { "160-mr-drummer-studio-night", "studio-night" },
                        { "161-mr-drummer-porcelain", "porcelain" },
                        { "162-mr-drummer-afterglow", "afterglow" } }})
                {
                    setLook (pair.second, false);
                    addAndMakeVisible (view);
                    view.sendLookAndFeelChange();
                    saveImage (pair.first, view.createComponentSnapshot (view.getLocalBounds()));
                    removeChildComponent (&view);
                }
                setLook ("studio-night", false);
                view.setSize (MrDrummerView::minWidth, MrDrummerView::minHeight);
                view.setBank (1);
                addAndMakeVisible (view);
                view.sendLookAndFeelChange();
                saveImage ("163-mr-drummer-small-bank-b", view.createComponentSnapshot (view.getLocalBounds()));
                removeChildComponent (&view);
            }

            // 158-159: Native Mr Instruments Collection editor (ADR-0207, P03 Mr Pocket)
            {
                const auto mrId = studio.project().addInstrument ("Mr Pocket", model::InstrumentKind::mrInstrument);
                if (auto* inst = studio.project().findInstrument (mrId))
                {
                    inst->preset = "mr.pocket";
                    inst->mrInstrument = model::instruments::defaultStateForFamily ("mr.pocket");
                }
                studio.changed();
                auto editor = std::make_unique<MrInstrumentEditor> (studio, mrId);
                for (const auto& pair : std::array<std::pair<const char*, const char*>, 2> {{
                        { "158-v5-mr-instruments-editor-studio-night", "studio-night" },
                        { "159-v5-mr-instruments-editor-porcelain", "porcelain" } }})
                {
                    setLook (pair.second, false);
                    editor->setSize (MrInstrumentEditor::defaultWidth, MrInstrumentEditor::defaultHeight);
                    addAndMakeVisible (*editor);
                    editor->setCentrePosition (getLocalBounds().getCentre());
                    editor->sendLookAndFeelChange();
                    saveImage (pair.first, editor->createComponentSnapshot (editor->getLocalBounds()));
                    removeChildComponent (editor.get());
                }
            }

            studio.project() = songBefore;
            studio.changed();
            setLook (lookBefore, false);
        }

        if (offline)
            player.stop();
    }
}
