#include "MainComponent.h"
#include "views/ExportDialog.h"
#include "views/SongInfoDialog.h"
#include "views/MidiImportDialog.h"
#include <ms/model/Routing.h>

#include <ms/model/Controls.h>
#include <ms/model/GeneralMidi.h>
#include <ms/model/Takes.h>

#include "ProjectFile.h"
#include "AppLog.h"
#include "ui/LookAndFeel.h"
#include "views/EffectEditor.h"

#include <juce_audio_utils/juce_audio_utils.h>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int menuBarHeight = 26;

        enum Command
        {
            cmdNew = 1, cmdOpen, cmdSave, cmdSaveAs, cmdImportAudio, cmdImportMidi, cmdExport, cmdClearRecent, cmdQuit, cmdSongInfo,
            cmdUndo = 20, cmdRedo, cmdDelete, cmdSplit, cmdAddMarker, cmdSplitHands, cmdSettings,
            cmdCut, cmdCopy, cmdPaste, cmdDuplicate, cmdSelectAll, cmdSelectAfter, cmdRippleDelete, cmdRipple,
            cmdToolSmart = 300, cmdToolRange, cmdToolRazor, cmdToolPen, cmdToolEraser,
            cmdAddAudioTrack = 320, cmdAddMidiTrack, cmdAddBusTrack, cmdAddFolder, cmdRemoveTrack,
            cmdBrowser = 40, cmdAssistant, cmdRack, cmdPiano, cmdMixer, cmdTakes, cmdAudio, cmdLooper, cmdScore, cmdBigDock, cmdRouting,
            cmdPlay = 60, cmdStop, cmdRecord, cmdLoop, cmdMetronome, cmdStart, cmdPrevMarker, cmdNextMarker, cmdPanic, cmdEngine,
            cmdLoopIn, cmdLoopOut, cmdPunch,
            cmdAbout = 80, cmdShortcuts, cmdLogs,
            cmdSetupAudio = 85, cmdSetupMidi, cmdSetupFiles, cmdSetupLocalAi,
            cmdImportVideo = 90, cmdVideoLane, cmdVideoPlayer, cmdRemoveVideo,
            cmdRecentBase = 100,   // + index
            cmdLookBase = 200      // + index
        };

        juce::String keys (int key, juce::ModifierKeys mods = {})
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
        appleMenu.addItem (cmdAbout, "About Music Studio");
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

        dockHolder.addChildComponent (rack);
        dockHolder.addChildComponent (pianoRoll);
        dockHolder.addChildComponent (mixer);
        dockHolder.addChildComponent (takes);
        dockHolder.addChildComponent (audioEditor);
        dockHolder.addChildComponent (looper);
        dockHolder.addChildComponent (score);
        dockHolder.addChildComponent (routing);
        routing.onShowInMixer = [this] (int) { showDock (Dock::mixer); };
        dockHolder.addAndMakeVisible (dockTabs);
        dockHolder.addAndMakeVisible (maximiseDock);
        dockHolder.onResize = [this]
        {
            // The switcher sits over the left part of the docked view's header row.
            auto r = dockHolder.getLocalBounds();
            for (auto* view : std::initializer_list<juce::Component*> { &rack, &pianoRoll, &mixer, &takes, &audioEditor, &looper, &score, &routing })
                view->setBounds (r);
            auto tabs = r.removeFromTop (size::panelHeaderHeight + 4).reduced (space::sm, 4);
            dockTabs.setBounds (tabs.removeFromLeft (dockTabsWidth - space::sm * 2));
            maximiseDock.setBounds (tabs.removeFromLeft (28).translated (space::xs, 0));
        };

        dockTabs.onChange = [this] (int index) { showDock (static_cast<Dock> (index)); };
        maximiseDock.setFlat (true);
        maximiseDock.setClickingTogglesState (true);
        maximiseDock.onClick = [this]
        {
            dockLarge = maximiseDock.getToggleState();
            splitLayout.setItemLayout (0, 120, -1.0, dockLarge ? -0.3 : -0.5);
            splitLayout.setItemLayout (2, 220, -1.0, dockLarge ? -0.7 : -0.5);
            resized();
        };

        splitLayout.setItemLayout (0, 120, -1.0, -0.5);
        splitLayout.setItemLayout (1, 6, 6, 6);
        splitLayout.setItemLayout (2, 220, -1.0, -0.5);

        transport.onNew = [this] { newSong(); };
        transport.onSongInfo = [this] { perform (cmdSongInfo); };
        transport.onSave = [this] { saveSong (false); };
        transport.onExport = [this] { exportSong(); };
        transport.onToggleBrowser = [this] { toggleBrowser(); };
        transport.onToggleAssistant = [this] { toggleAssistant(); };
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
            const auto result = studio.addPluginEffect (inst != nullptr ? inst->mixerChannel : 0, path);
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
            studio.selectClip (song.addAudioClip (studio.selectedTrack(), file.getFullPathName().toStdString(),
                                                  std::floor (studio.playhead()), song.beatsForSeconds (std::floor (studio.playhead()), asset->lengthSeconds())));
        };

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
        arrangement.onOpenTakes = [this] { showDock (Dock::takes); };
        arrangement.onOpenAudio = [this] { showDock (Dock::audio); audioEditor.grabKeyboardFocus(); };
        arrangement.onReplaceVideo = [this] { importVideo(); };
        arrangement.onToggleVideoPlayer = [this] { toggleVideoPlayer(); };
        arrangement.onOpenPattern = [this] (model::Id pattern)
        {
            studio.selectPattern (pattern);
            showDock (Dock::rack);
        };

        appSettings = std::make_unique<juce::PropertiesFile> (setup::appSettingsOptions());
        // Keep the audio and MIDI device choices (made here or in the driver's own panel), and
        // switch on MIDI inputs the first time they appear.
        deviceWatcher.onChange = [this] { saveDeviceState(); };
        studio.engine().deviceManager().addChangeListener (&deviceWatcher);
        enableNewMidiInputs();
        midiDevicesConnection = juce::MidiDeviceListConnection::make ([this] { enableNewMidiInputs(); });
        transport.onPickLook = [this] { showLookMenu(); };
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
            studio.setPunchRolls (appSettings->getIntValue ("preRollBars", 1), appSettings->getIntValue ("postRollBars", 0));
            studio.setRecordOffsetMs (appSettings->getDoubleValue ("recordOffsetMs", 0.0));
            studio.setLoudnessTarget (static_cast<float> (appSettings->getDoubleValue ("loudnessTarget", -14.0)));
        }
        studio.onAppSettingChanged = [this]
        {
            appSettings->setValue ("loudnessTarget", static_cast<double> (studio.loudnessTarget()));
            appSettings->saveIfNeeded();
        };
        transport.onRecordOptionsChanged = [this]
        {
            appSettings->setValue ("countIn", juce::String (model::countInName (studio.countIn())));
            appSettings->setValue ("preRollBars", studio.preRollBars());
            appSettings->setValue ("postRollBars", studio.postRollBars());
            appSettings->setValue ("recordOffsetMs", studio.recordOffsetMs());
            appSettings->saveIfNeeded();
        };
        setLook (appSettings->getValue ("look", looks().front().id));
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
       #if JUCE_MAC
        juce::MenuBarModel::setMacMainMenu (nullptr);
       #endif
        studio.removeListener (this);
        videoPlayer.reset();
        closeAllPluginEditors();
    }

    void MainComponent::showDock (Dock d)
    {
        currentDock = d;
        dockTabs.setSelected (static_cast<int> (d));
        rack.setVisible (d == Dock::rack);
        pianoRoll.setVisible (d == Dock::pianoRoll);
        mixer.setVisible (d == Dock::mixer);
        takes.setVisible (d == Dock::takes);
        audioEditor.setVisible (d == Dock::audio);
        looper.setVisible (d == Dock::looper);
        score.setVisible (d == Dock::score);
        routing.setVisible (d == Dock::routing);
        dockTabs.toFront (false);
        maximiseDock.toFront (false);
    }

    void MainComponent::toggleBrowser()
    {
        browserVisible = ! browserVisible;
        browser.setVisible (browserVisible);
        transport.browserButton.setToggleState (browserVisible, juce::dontSendNotification);
        resized();
    }

    void MainComponent::toggleAssistant()
    {
        assistantVisible = ! assistantVisible;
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

    void MainComponent::setLook (const juce::String& id, bool remember)
    {
        applyLook (id);
        if (auto* lnf = dynamic_cast<StudioLookAndFeel*> (&juce::LookAndFeel::getDefaultLookAndFeel()))
            lnf->applyTokens();
        if (appSettings != nullptr && remember)
        {
            appSettings->setValue ("look", currentLook().id);
            appSettings->saveIfNeeded();
        }
        if (auto* window = dynamic_cast<juce::DocumentWindow*> (getTopLevelComponent()))
            window->setBackgroundColour (colour::canvas);
        sendLookAndFeelChange();
        repaint();
    }

    void MainComponent::showLookMenu()
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Look");
        for (size_t i = 0; i < looks().size(); ++i)
        {
            const auto& look = looks()[i];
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

            juce::PopupMenu::Item item (look.name + "   " + look.mood);
            item.itemID = static_cast<int> (i) + 1;
            item.isTicked = look.id == currentLook().id;
            item.image = std::move (image);
            menu.addItem (std::move (item));
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&transport.lookButton),
                            [safe = juce::Component::SafePointer<MainComponent> (this)] (int result)
                            {
                                if (result > 0 && safe != nullptr)
                                    safe->setLook (looks()[static_cast<size_t> (result - 1)].id);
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
        const juce::String hints ("Space play   R record   L loop   M click   F6 rack   F7 piano roll   F8 takes   F9 mixer   F5 audio   F4 looper   F3 score   F2 routing   Ctrl+Shift+Space co-producer   Ctrl+Z undo");
        const auto hintWidth = static_cast<int> (juce::GlyphArrangement::getStringWidth (font (type::caption), hints)) + 8;
        if (status.getWidth() > hintWidth + 200)
            g.drawText (hints, status.removeFromRight (hintWidth), juce::Justification::centredRight, true);

        g.setColour (colour::text);
        g.drawText (studio.lastMessage(), status, juce::Justification::centredLeft, true);
    }

    void MainComponent::resized()
    {
        auto r = getLocalBounds();
        if (menuBar != nullptr)
            menuBar->setBounds (r.removeFromTop (menuBarHeight));
        transport.setBounds (r.removeFromTop (size::transportHeight));
        r.removeFromBottom (size::statusBarHeight);
        if (browserVisible)
            browser.setBounds (r.removeFromLeft (size::browserWidth));
        if (assistantVisible)
            assistant.setBounds (r.removeFromRight (juce::jmin (assistantWidth, r.getWidth() / 3)));

        juce::Component* parts[] { &arrangement, &splitBar, &dockHolder };
        splitLayout.layOutComponents (parts, 3, r.getX(), r.getY(), r.getWidth(), r.getHeight(), true, true);
    }

    bool MainComponent::keyPressed (const juce::KeyPress& key)
    {
        const auto cmd = juce::ModifierKeys::commandModifier;
        const auto shift = juce::ModifierKeys::shiftModifier;

        if (key == juce::KeyPress (juce::KeyPress::spaceKey, cmd | shift, 0)) { quickPrompt(); return true; }
        if (key == juce::KeyPress::spaceKey)                       { studio.togglePlay(); return true; }
        if (key == juce::KeyPress::homeKey)                        { studio.setPlayhead (0.0); return true; }
        if (key == juce::KeyPress ('m', cmd, 0))                   { studio.addMarker (studio.playhead()); return true; }
        if (key == juce::KeyPress (']'))                           { studio.goToNextMarker(); return true; }
        if (key == juce::KeyPress ('['))                           { studio.goToPreviousMarker(); return true; }
        if (key == juce::KeyPress ('.', cmd, 0)
            || key == juce::KeyPress ('p', cmd | shift, 0))        { studio.panic(); return true; }
        if (key == juce::KeyPress ('q', cmd, 0))                   { perform (cmdQuit); return true; }
        if (key == juce::KeyPress (',', cmd, 0))                   { perform (cmdSetupAudio); return true; }
        if (key == juce::KeyPress ('t', cmd, 0))                   { perform (cmdAddAudioTrack); return true; }
        if (key == juce::KeyPress ('t', cmd | shift, 0))           { perform (cmdAddMidiTrack); return true; }
        if (key.getModifiers() == juce::ModifierKeys (cmd) && key.getKeyCode() >= '1' && key.getKeyCode() <= '9')
        {
            studio.goToMarker (key.getKeyCode() - '1');
            return true;
        }
        if (key == juce::KeyPress ('r'))                           { studio.toggleRecord(); return true; }
        if (key == juce::KeyPress ('l'))                           { studio.toggleLoop(); return true; }
        if (key == juce::KeyPress ('i'))                           { studio.setLoopInAtPlayhead(); return true; }
        if (key == juce::KeyPress ('o'))                           { studio.setLoopOutAtPlayhead(); return true; }
        if (key == juce::KeyPress ('m'))                           { studio.toggleMetronome(); return true; }
        if (key == juce::KeyPress ('b'))                           { toggleBrowser(); return true; }
        if (key == juce::KeyPress (juce::KeyPress::F6Key))         { showDock (Dock::rack); return true; }
        if (key == juce::KeyPress (juce::KeyPress::F7Key))         { showDock (Dock::pianoRoll); return true; }
        if (key == juce::KeyPress (juce::KeyPress::F8Key))         { showDock (Dock::takes); return true; }
        if (key == juce::KeyPress (juce::KeyPress::F5Key))         { showDock (Dock::audio); return true; }
        if (key == juce::KeyPress (juce::KeyPress::F3Key))         { showDock (Dock::score); return true; }
        if (key == juce::KeyPress (juce::KeyPress::F2Key))         { showDock (Dock::routing); return true; }
        if (key == juce::KeyPress (juce::KeyPress::F4Key))         { showDock (Dock::looper); looper.grabKeyboardFocus(); return true; }
        if (key == juce::KeyPress (juce::KeyPress::F9Key))         { showDock (Dock::mixer); return true; }
        if (key == juce::KeyPress ('z', cmd, 0))                   { studio.undo(); return true; }
        if (key == juce::KeyPress ('z', cmd | shift, 0)
            || key == juce::KeyPress ('y', cmd, 0))                { studio.redo(); return true; }
        if (key == juce::KeyPress ('s', cmd, 0))                   { saveSong (false); return true; }
        if (key == juce::KeyPress ('s', cmd | shift, 0))           { saveSong (true); return true; }
        if (key == juce::KeyPress ('o', cmd, 0))                   { openSong(); return true; }
        if (key == juce::KeyPress ('e', cmd, 0))                   { exportSong(); return true; }
        if (key == juce::KeyPress ('i', cmd, 0))                   { importMidi(); return true; }
        if (key == juce::KeyPress ('i', cmd | shift, 0))           { importAudio(); return true; }
        if (key == juce::KeyPress ('n', cmd, 0))                   { newSong(); return true; }
        if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
            return arrangement.deleteSelection();
        return false;
    }

    void MainComponent::projectChanged()
    {
        syncVideoPlayer();
        rememberRecent();
        menuItemsChanged();
        closePluginEditorsExcept (studio.player().plugins());
        repaint (getLocalBounds().removeFromBottom (size::statusBarHeight));
        if (auto* window = findParentComponentOfClass<juce::DocumentWindow>())
            window->setName (studio.songTitle() + (studio.isDirty() ? " *" : "") + "  -  Music Studio");
    }

    void MainComponent::transportChanged()
    {
        repaint (getLocalBounds().removeFromBottom (size::statusBarHeight));
    }

    void MainComponent::timerCallback()
    {
        repaint (getLocalBounds().removeFromBottom (size::statusBarHeight));
    }

    // Files --------------------------------------------------------------------------------
    void MainComponent::startSession()
    {
        studio.enableAutosave();
        studio.scanPlugins();   // new and changed plugins only; the cache covers the rest
        offerRecovery();
    }

    void MainComponent::offerRecovery()
    {
        const auto sessions = studio.recoverableSessions();
        if (sessions.empty())
            return;

        const auto& e = sessions.front();
        const auto name = e.original == juce::File() ? juce::String ("a new song") : "\"" + e.original.getFileNameWithoutExtension() + "\"";
        auto text = "Music Studio closed unexpectedly while " + name + " had unsaved changes.\n\n"
                  + "The last autosave is from " + e.savedAt.formatted ("%d %b %Y, %H:%M") + ".";
        if (sessions.size() > 1)
            text << "\n\n" << static_cast<int> (sessions.size() - 1) << " older autosave(s) will be offered if you discard this one.";

        // Escape or closing the box means "Later": nothing is deleted without an explicit Discard.
        auto options = juce::MessageBoxOptions::makeOptionsYesNoCancel (juce::MessageBoxIconType::NoIcon, "Recover unsaved work?", text,
                                                                        "Recover", "Discard", "Later", this);
        juce::AlertWindow::showAsync (options, [this, e] (int result)
        {
            if (result == 1)
            {
                closeAllPluginEditors();
                if (const auto r = studio.recover (e); r.failed())
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Could not recover",
                                                            juce::String::fromUTF8 (r.message().c_str()));
                // Any older autosaves wait for the next start: one song per window.
            }
            else if (result == 2)
            {
                studio.discardRecovered (e);
                offerRecovery();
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
            SongInfoDialog::show (studio, appSettings.get(), SongInfoDialog::Mode::newSong, [this] { closeAllPluginEditors(); });
        });
    }

    void MainComponent::openSong()
    {
        confirmDiscard ([this] (bool ok)
        {
            if (! ok)
                return;
            const auto songs = studio.folders().songs;
            chooser = std::make_unique<juce::FileChooser> ("Open a song", songs.isDirectory() ? songs : studio.userLibraryFolder(),
                                                           juce::String ("*") + songFileExtension);
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [this] (const juce::FileChooser& fc)
                                  {
                                      const auto file = fc.getResult();
                                      if (file == juce::File())
                                          return;
                                      closeAllPluginEditors();
                                      if (const auto result = studio.openFrom (file); result.failed())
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
            m.addItem (item (cmdNew, "New song...", keys ('n', cmd)));
            m.addItem (item (cmdSongInfo, "Song info..."));
            m.addItem (item (cmdOpen, "Open...", keys ('o', cmd)));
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
            m.addItem (item (cmdSave, "Save", keys ('s', cmd)));
            m.addItem (item (cmdSaveAs, "Save as...", keys ('s', cmd | shift)));
            m.addSeparator();
            m.addItem (item (cmdImportAudio, "Import audio...", keys ('i', cmd | shift)));
            m.addItem (item (cmdImportMidi, "Import MIDI...", keys ('i', cmd)));
            m.addItem (item (cmdImportVideo, studio.project().video ? "Replace video..." : "Import video..."));
            m.addItem (item (cmdExport, "Export...", keys ('e', cmd)));
           #if ! JUCE_MAC
            m.addSeparator();
            m.addItem (item (cmdQuit, "Quit", keys ('q', cmd)));
           #endif
        }
        else if (index == 1)
        {
            m.addItem (item (cmdUndo, "Undo", keys ('z', cmd), studio.canUndo()));
            m.addItem (item (cmdRedo, "Redo", keys ('z', cmd | shift), studio.canRedo()));
            m.addSeparator();
            m.addItem (item (cmdCut, "Cut", keys ('x', cmd)));
            m.addItem (item (cmdCopy, "Copy", keys ('c', cmd)));
            m.addItem (item (cmdPaste, "Paste at the playhead", keys ('v', cmd)));
            m.addItem (item (cmdDuplicate, "Duplicate", keys ('d', cmd)));
            m.addItem (item (cmdDelete, "Delete", keys (juce::KeyPress::deleteKey)));
            m.addItem (item (cmdRippleDelete, "Ripple delete", keys (juce::KeyPress::deleteKey, shift)));
            m.addSeparator();
            m.addItem (item (cmdSelectAll, "Select all clips", keys ('a', cmd)));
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
            m.addItem (item (cmdAddMarker, "Add marker at the playhead", keys ('m', cmd)));
            m.addItem (item (cmdSplitHands, "Split piano into left and right hands", {}, studio.project().findInstrument (studio.selectedInstrument()) != nullptr));
            m.addSeparator();
            m.addItem (item (cmdAddAudioTrack, "Add audio track", keys ('t', cmd)));
            m.addItem (item (cmdAddMidiTrack, "Add MIDI track", keys ('t', cmd | shift)));
            m.addItem (item (cmdAddBusTrack, "Add bus"));
            m.addItem (item (cmdAddFolder, "Add folder"));
            m.addItem (item (cmdRemoveTrack, "Remove selected track", {}, studio.project().trackIndex (studio.selectedTrack()) >= 0));
        }
        else if (index == 2)
        {
            m.addItem (item (cmdBrowser, "Browser", "B", true, browserVisible));
            m.addItem (item (cmdAssistant, "Co-producer", keys (juce::KeyPress::spaceKey, cmd | shift), true, assistantVisible));
            m.addSeparator();
            m.addItem (item (cmdRack, "Instrument rack", keys (juce::KeyPress::F6Key), true, currentDock == Dock::rack));
            m.addItem (item (cmdPiano, "Piano roll", keys (juce::KeyPress::F7Key), true, currentDock == Dock::pianoRoll));
            m.addItem (item (cmdScore, "Sheet music", keys (juce::KeyPress::F3Key), true, currentDock == Dock::score));
            m.addItem (item (cmdLooper, "Looper", keys (juce::KeyPress::F4Key), true, currentDock == Dock::looper));
            m.addItem (item (cmdAudio, "Audio editor", keys (juce::KeyPress::F5Key), true, currentDock == Dock::audio));
            m.addItem (item (cmdTakes, "Takes", keys (juce::KeyPress::F8Key), true, currentDock == Dock::takes));
            m.addItem (item (cmdMixer, "Mixer", keys (juce::KeyPress::F9Key), true, currentDock == Dock::mixer));
            m.addItem (item (cmdRouting, "Routing", keys (juce::KeyPress::F2Key), true, currentDock == Dock::routing));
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
            const auto current = appSettings != nullptr ? appSettings->getValue ("look", looks().front().id) : juce::String();
            for (size_t i = 0; i < looks().size(); ++i)
                lookMenu.addItem (item (cmdLookBase + static_cast<int> (i), looks()[i].name, {}, true, looks()[i].id == current));
            m.addSubMenu ("Look", lookMenu);
        }
        else if (index == 3)
        {
            m.addItem (item (cmdPlay, studio.isPlaying() ? "Pause" : "Play (resume)", "Space"));
            m.addItem (item (cmdStop, "Stop (again: back to start and silence notes)"));
            m.addItem (item (cmdRecord, "Record", "R", true, studio.isRecording()));
            m.addItem (item (cmdStart, "Go to start", keys (juce::KeyPress::homeKey)));
            m.addItem (item (cmdPrevMarker, "Previous marker", "["));
            m.addItem (item (cmdNextMarker, "Next marker", "]"));
            m.addSeparator();
            m.addItem (item (cmdLoop, "Loop", "L", true, studio.project().loopEnabled));
            m.addItem (item (cmdPunch, "Punch", {}, true, studio.punchEnabled()));
            m.addItem (item (cmdLoopIn, "Set loop in at playhead", "I"));
            m.addItem (item (cmdLoopOut, "Set loop out at playhead", "O"));
            m.addItem (item (cmdMetronome, "Metronome", "M", true, studio.player().metronome()));
            m.addSeparator();
            m.addItem (item (cmdPanic, "MIDI panic", keys ('p', cmd | shift)));
            m.addItem (item (cmdEngine, "Audio engine on", {}, true, studio.engineRunning()));
        }
        else if (index == 4)
        {
            m.addItem (item (cmdSetupAudio, "Audio...", keys (',', cmd)));
            m.addItem (item (cmdSetupMidi, "MIDI..."));
            m.addItem (item (cmdSetupFiles, "Files..."));
            m.addItem (item (cmdSetupLocalAi, "Local AI..."));
        }
        else if (index == 5)
        {
           #if ! JUCE_MAC
            m.addItem (item (cmdAbout, "About Music Studio"));
           #endif
            m.addItem (item (cmdShortcuts, "Keyboard shortcuts"));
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
        if (c >= cmdLookBase && c < cmdLookBase + static_cast<int> (looks().size()))
        {
            setLook (looks()[static_cast<size_t> (c - cmdLookBase)].id);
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
            case cmdSongInfo:     SongInfoDialog::show (studio, appSettings.get(), SongInfoDialog::Mode::edit); break;
            case cmdOpen:         openSong(); break;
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
            case cmdSplitHands:   studio.splitIntoHands (studio.selectedInstrument()); break;
            case cmdSettings:     showSettings(); break;
            case cmdSetupAudio:   showSetup (SetupWindow::Page::audio); break;
            case cmdSetupMidi:    showSetup (SetupWindow::Page::midi); break;
            case cmdSetupFiles:   showSetup (SetupWindow::Page::files); break;
            case cmdSetupLocalAi: showSetup (SetupWindow::Page::localAi); break;
            case cmdBrowser:      toggleBrowser(); break;
            case cmdAssistant:    toggleAssistant(); break;
            case cmdRack:         showDock (Dock::rack); break;
            case cmdPiano:        showDock (Dock::pianoRoll); break;
            case cmdMixer:        showDock (Dock::mixer); break;
            case cmdTakes:        showDock (Dock::takes); break;
            case cmdAudio:        showDock (Dock::audio); break;
            case cmdLooper:       showDock (Dock::looper); break;
            case cmdScore:        showDock (Dock::score); break;
            case cmdRouting:      showDock (Dock::routing); break;
            case cmdBigDock:      if (maximiseDock.onClick) maximiseDock.onClick(); break;
            case cmdPlay:         studio.togglePlay(); break;
            case cmdStop:         studio.stop(); break;
            case cmdRecord:       studio.toggleRecord(); break;
            case cmdLoop:         studio.toggleLoop(); break;
            case cmdPunch:        studio.togglePunch(); break;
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
        juce::String text;
        text << "Version " << applog::describeBuild (juce::JUCEApplication::getInstance()->getApplicationVersion(), ms::app::buildId()) << "\n"
             << juce::SystemStats::getOperatingSystemName() << "\n\n"
             << "Copyright (C) 2026 Daniel Vizcayno.\n"
             << "Free software under the GNU Affero General Public License v3 (AGPL-3.0-only), with NO WARRANTY. "
             << "See LICENSE.txt and THIRD_PARTY_NOTICES.md in the Licences folder next to the app. "
             << "Source: github.com/dcvizcayno/music-studio-daw\n\n"
             << "Built with JUCE (AGPLv3). Uses the VST3 SDK (GPLv3), the CLAP headers and TinySoundFont (MIT), "
             << "GeneralUser GS (its own licence), and the Inter, JetBrains Mono, Instrument Serif and Bravura fonts "
             << "(SIL Open Font License 1.1).\n\n"
             << "Logs: " << applog::folder().getFullPathName();
        juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                          .withIconType (juce::MessageBoxIconType::NoIcon)
                                          .withTitle ("Music Studio")
                                          .withMessage (text)
                                          .withButton ("OK")
                                          .withAssociatedComponent (this),
                                      nullptr);
    }

    void MainComponent::showShortcuts()
    {
        const juce::String text =
            "Transport\n"
            "  Space  play or pause      R  record      L  loop      M  metronome\n"
            "  I and O  set loop in and out at the playhead\n"
            "  Home  go to start      [ and ]  previous and next marker\n"
            "  Ctrl+Shift+P or Ctrl+.  MIDI panic\n\n"
            "Song\n"
            "  Ctrl+N  new      Ctrl+O  open      Ctrl+S  save      Ctrl+Shift+S  save as\n"
            "  Ctrl+I  import MIDI      Ctrl+Shift+I  import audio      Ctrl+E  export\n"
            "  Ctrl+Z  undo      Ctrl+Shift+Z or Ctrl+Y  redo      Ctrl+Q  quit      Ctrl+,  setup\n\n"
            "Arrangement\n"
            "  1-5  smart, range, razor, pen, eraser      S  split      Delete  delete selection\n"
            "  Ctrl-drag  copy clip      Alt-drag  slip contents      Ctrl-drag right edge  loop audio\n"
            "  Drag clip gain up or down, double-click it to reset\n"
            "  Ctrl+T  add audio track      Ctrl+Shift+T  add MIDI track\n"
            "  Ctrl+M  add marker      Ctrl+1..9  go to marker 1..9\n\n"
            "Piano roll\n"
            "  Up and Down  move notes (a scale step with scale snap)      Shift+Up and Down  an octave\n"
            "  Alt with add, drag or arrows  any note, ignoring scale snap\n\n"
            "Views\n"
            "  B  browser      F3  score      F4  looper      F5  audio editor      F6  rack\n"
            "  F7  piano roll      F8  takes      F9  mixer      Ctrl+Shift+Space  co-producer\n\n"
            "On macOS, Ctrl is the Command key and Alt is the Option key.";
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

    void MainComponent::exportSong()
    {
        ExportDialog::show (studio, appSettings.get(), arrangement.timeSelection());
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
                                                    "Music Studio shows video with FFmpeg, a free program it does not include.\n\n"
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
            hooks.foldersChanged = [this] { browser.rescan(); };
            hooks.openCoProducerSettings = [this]
            {
                if (! assistantVisible)
                    toggleAssistant();
                assistant.showSettings();
            };
            setupWindow = std::make_unique<SetupWindow> (studio, *appSettings, std::move (hooks));
        }
        setupWindow->showPage (page);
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
        for (const auto& info : juce::MidiInput::getAvailableDevices())
            if (! known.contains (info.identifier))
            {
                known.add (info.identifier);
                studio.engine().deviceManager().setMidiInputDeviceEnabled (info.identifier, true);
                applog::write ("MIDI input found and switched on: " + info.name);
                changed = true;
            }
        if (changed)
        {
            appSettings->setValue ("knownMidiInputs", known.joinIntoString ("\n"));
            appSettings->saveIfNeeded();
        }
    }

    // Screenshots ----------------------------------------------------------------------------
    void MainComponent::saveScreenshots (const juce::File& folder)
    {
        folder.createDirectory();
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
            for (const auto& look : looks())
            {
                setLook (look.id, false);
                render (0.0, 0.1);
                shoot ("31-song-key-scale-" + look.id);
            }
            setLook (lookBefore, false);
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
        for (const auto& look : looks())
        {
            if (look.id == looks().front().id)
                continue;
            setLook (look.id, false);
            shoot (juce::String (n++).paddedLeft ('0', 2) + "-look-" + look.id);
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
            for (const auto& look : looks())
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
                for (const auto& look : looks())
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
                wav.deleteFile();
            }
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
            shootSetup (SetupWindow::Page::localAi, "32-setup-local-ai");
            const auto savedSetupLook = currentLook().id;
            for (const auto& look : looks())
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

        if (offline)
            player.stop();
    }
}
