#include "MainComponent.h"

#include "ProjectFile.h"

#include <juce_audio_utils/juce_audio_utils.h>

namespace ms::app
{
    using namespace ui;

    MainComponent::MainComponent()
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        addAndMakeVisible (transport);
        addAndMakeVisible (browser);
        addAndMakeVisible (arrangement);
        addAndMakeVisible (splitBar);
        addAndMakeVisible (dockHolder);

        dockHolder.addChildComponent (rack);
        dockHolder.addChildComponent (pianoRoll);
        dockHolder.addChildComponent (mixer);
        dockHolder.addAndMakeVisible (dockTabs);
        dockHolder.addAndMakeVisible (maximiseDock);
        dockHolder.onResize = [this]
        {
            // The switcher sits over the left part of the docked view's header row.
            auto r = dockHolder.getLocalBounds();
            for (auto* view : std::initializer_list<juce::Component*> { &rack, &pianoRoll, &mixer })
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
        transport.onOpen = [this] { openSong(); };
        transport.onSave = [this] { saveSong (false); };
        transport.onExport = [this] { exportSong(); };
        transport.onToggleBrowser = [this] { toggleBrowser(); };
        transport.onSettings = [this] { showSettings(); };
        transport.browserButton.setToggleState (true, juce::dontSendNotification);

        browser.onAddInstrument = [this] (const juce::String& spec)
        {
            rack.addInstrument (spec);
            showDock (Dock::rack);
        };
        browser.onAddAudio = [this] (const juce::File& file)
        {
            auto& song = studio.project();
            const auto asset = studio.player().loadAudio (file.getFullPathName().toStdString());
            if (asset == nullptr || song.findTrack (studio.selectedTrack()) == nullptr)
                return;
            studio.checkpoint();
            studio.selectClip (song.addAudioClip (studio.selectedTrack(), file.getFullPathName().toStdString(),
                                                  std::floor (studio.playhead()), asset->lengthSeconds() * song.bpm / 60.0));
        };

        rack.onOpenPianoRoll = [this] (model::Id instrument)
        {
            pianoRoll.showInstrument (instrument);
            showDock (Dock::pianoRoll);
        };
        arrangement.onOpenPattern = [this] (model::Id pattern)
        {
            studio.selectPattern (pattern);
            showDock (Dock::rack);
        };

        studio.addListener (this);
        showDock (Dock::rack);
        setSize (1480, 920);
        startTimerHz (4);
    }

    MainComponent::~MainComponent()
    {
        studio.removeListener (this);
        closeAllPluginEditors();
    }

    void MainComponent::showDock (Dock d)
    {
        currentDock = d;
        dockTabs.setSelected (static_cast<int> (d));
        rack.setVisible (d == Dock::rack);
        pianoRoll.setVisible (d == Dock::pianoRoll);
        mixer.setVisible (d == Dock::mixer);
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
        const juce::String hints ("Space play   R record   L loop   M click   F6 rack   F7 piano roll   F9 mixer   Ctrl+Z undo");
        const auto hintWidth = static_cast<int> (juce::GlyphArrangement::getStringWidth (font (type::caption), hints)) + 8;
        if (status.getWidth() > hintWidth + 200)
            g.drawText (hints, status.removeFromRight (hintWidth), juce::Justification::centredRight, true);

        g.setColour (colour::text);
        g.drawText (studio.lastMessage(), status, juce::Justification::centredLeft, true);
    }

    void MainComponent::resized()
    {
        auto r = getLocalBounds();
        transport.setBounds (r.removeFromTop (size::transportHeight));
        r.removeFromBottom (size::statusBarHeight);
        if (browserVisible)
            browser.setBounds (r.removeFromLeft (size::browserWidth));

        juce::Component* parts[] { &arrangement, &splitBar, &dockHolder };
        splitLayout.layOutComponents (parts, 3, r.getX(), r.getY(), r.getWidth(), r.getHeight(), true, true);
    }

    bool MainComponent::keyPressed (const juce::KeyPress& key)
    {
        const auto cmd = juce::ModifierKeys::commandModifier;
        const auto shift = juce::ModifierKeys::shiftModifier;

        if (key == juce::KeyPress::spaceKey)                       { studio.togglePlay(); return true; }
        if (key == juce::KeyPress::homeKey)                        { studio.setPlayhead (0.0); return true; }
        if (key == juce::KeyPress ('r'))                           { studio.toggleRecord(); return true; }
        if (key == juce::KeyPress ('l'))                           { studio.toggleLoop(); return true; }
        if (key == juce::KeyPress ('m'))                           { studio.toggleMetronome(); return true; }
        if (key == juce::KeyPress ('b'))                           { toggleBrowser(); return true; }
        if (key == juce::KeyPress (juce::KeyPress::F6Key))         { showDock (Dock::rack); return true; }
        if (key == juce::KeyPress (juce::KeyPress::F7Key))         { showDock (Dock::pianoRoll); return true; }
        if (key == juce::KeyPress (juce::KeyPress::F9Key))         { showDock (Dock::mixer); return true; }
        if (key == juce::KeyPress ('z', cmd, 0))                   { studio.undo(); return true; }
        if (key == juce::KeyPress ('z', cmd | shift, 0)
            || key == juce::KeyPress ('y', cmd, 0))                { studio.redo(); return true; }
        if (key == juce::KeyPress ('s', cmd, 0))                   { saveSong (false); return true; }
        if (key == juce::KeyPress ('s', cmd | shift, 0))           { saveSong (true); return true; }
        if (key == juce::KeyPress ('o', cmd, 0))                   { openSong(); return true; }
        if (key == juce::KeyPress ('e', cmd, 0))                   { exportSong(); return true; }
        if (key == juce::KeyPress ('n', cmd, 0))                   { newSong(); return true; }
        if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
            return arrangement.deleteSelection();
        return false;
    }

    void MainComponent::projectChanged()
    {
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
    void MainComponent::confirmDiscard (std::function<void (bool)> then)
    {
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
            juce::PopupMenu m;
            m.addItem (1, "Empty song");
            m.addItem (2, "Demo song");
            m.showMenuAsync (juce::PopupMenu::Options(), [this] (int r)
            {
                if (r > 0)
                {
                    closeAllPluginEditors();
                    studio.newSong (r == 2);
                }
            });
        });
    }

    void MainComponent::openSong()
    {
        confirmDiscard ([this] (bool ok)
        {
            if (! ok)
                return;
            chooser = std::make_unique<juce::FileChooser> ("Open a song", studio.userLibraryFolder(), juce::String ("*") + songFileExtension);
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

        const auto folder = studio.userLibraryFolder().getChildFile ("Songs");
        folder.createDirectory();
        chooser = std::make_unique<juce::FileChooser> ("Save song", folder.getChildFile (studio.songTitle() + songFileExtension),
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
        const auto folder = studio.userLibraryFolder().getChildFile ("Exports");
        folder.createDirectory();
        chooser = std::make_unique<juce::FileChooser> ("Export audio", folder.getChildFile (studio.songTitle() + ".wav"), "*.wav");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this] (const juce::FileChooser& fc)
                              {
                                  const auto file = fc.getResult();
                                  if (file == juce::File())
                                      return;
                                  const auto result = studio.exportWav (file.withFileExtension (".wav"));
                                  if (result.failed())
                                      juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Export failed",
                                                                              juce::String::fromUTF8 (result.message().c_str()));
                              });
    }

    void MainComponent::showSettings()
    {
        auto selector = std::make_unique<juce::AudioDeviceSelectorComponent> (studio.engine().deviceManager(), 0, 2, 0, 2,
                                                                              true, false, true, false);
        selector->setSize (560, 460);
        juce::DialogWindow::LaunchOptions options;
        options.content.setOwned (selector.release());
        options.dialogTitle = "Audio and MIDI settings";
        options.dialogBackgroundColour = colour::panel;
        options.useNativeTitleBar = true;
        options.resizable = false;
        options.launchAsync();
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

        showDock (Dock::mixer);
        render (13.0, 0.5);
        shoot ("03-mixer");

        if (offline)
            player.stop();
    }
}
