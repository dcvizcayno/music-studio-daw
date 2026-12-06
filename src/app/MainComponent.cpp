#include "MainComponent.h"

#include <ms/core/Paths.h>

namespace ms::app
{
    namespace tk = ms::ui::tokens;

    //==============================================================================
    void LevelMeter::pushPeak (float linearPeak)
    {
        constexpr float decayPerFrame = 0.85f;  // about 20 dB/s at 30 fps when combined with dB mapping
        displayed = std::max (linearPeak, displayed * decayPerFrame);

        if (linearPeak >= 1.0f)
            clipHoldFrames = 60.0f;  // hold the clip indicator for about 2 s
        else if (clipHoldFrames > 0.0f)
            clipHoldFrames -= 1.0f;

        repaint();
    }

    void LevelMeter::paint (juce::Graphics& g)
    {
        auto bounds = getLocalBounds().toFloat();
        g.setColour (tk::colour::surface);
        g.fillRoundedRectangle (bounds, 2.0f);

        const auto db = juce::Decibels::gainToDecibels (displayed, -60.0f);
        const auto proportion = juce::jmap (db, -60.0f, 0.0f, 0.0f, 1.0f);
        auto bar = bounds.removeFromBottom (bounds.getHeight() * juce::jlimit (0.0f, 1.0f, proportion));

        g.setColour (db > -1.0f ? tk::colour::meterClip
                   : db > -12.0f ? tk::colour::meterWarn
                                 : tk::colour::meterSafe);
        g.fillRect (bar);

        if (clipHoldFrames > 0.0f)
        {
            g.setColour (tk::colour::meterClip);
            g.fillRect (getLocalBounds().removeFromTop (4));
        }
    }

    //==============================================================================
    PluginEditorWindow::PluginEditorWindow (const juce::String& title, std::unique_ptr<juce::Component> editor, std::function<void()> onClose)
        : DocumentWindow (title, tk::colour::background, DocumentWindow::closeButton | DocumentWindow::minimiseButton),
          onCloseCallback (std::move (onClose))
    {
        // Native title bar: CLAP editors are parented to this window's native handle and
        // expect the client area to start at the content origin.
        setUsingNativeTitleBar (true);
        setContentOwned (editor.release(), true);
        setResizable (false, false);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }

    void PluginEditorWindow::closeButtonPressed()
    {
        if (onCloseCallback)
            onCloseCallback();  // owner deletes this window
    }

    //==============================================================================
    MainComponent::MainComponent()
    {
        auto styleLabel = [this] (juce::Label& label, float fontSize, juce::Colour colour)
        {
            label.setFont (juce::FontOptions (fontSize));
            label.setColour (juce::Label::textColourId, colour);
            label.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (label);
        };

        for (auto* label : { &deviceLabel, &formatLabel, &latencyLabel, &roundTripLabel, &cpuLabel })
            styleLabel (*label, tk::type::body, tk::colour::textPrimary);

        styleLabel (fileLabel, tk::type::body, tk::colour::textMuted);
        styleLabel (pluginLabel, tk::type::body, tk::colour::textMuted);
        pluginLabel.setText ("No instrument loaded", juce::dontSendNotification);
        styleLabel (statusLabel, tk::type::label, tk::colour::textMuted);
        fileLabel.setText ("No file loaded", juce::dontSendNotification);
        roundTripLabel.setText ("Measured round trip: not measured", juce::dontSendNotification);

        settingsButton.setTooltip ("Choose the audio driver, device, sample rate and buffer size.");
        openButton.setTooltip ("Load an audio file (WAV, AIFF, FLAC, Ogg) for playback.");
        playButton.setTooltip ("Play or stop the loaded file (Space).");
        recordButton.setTooltip ("Record inputs 1-2 to a new 24-bit WAV file (R). Existing files are never overwritten.");
        monitorToggle.setTooltip ("Hear your input through the outputs. Use headphones to avoid feedback.");
        latencyButton.setTooltip ("Connect output 1 to input 1 with a cable, then press to measure true round-trip latency.");
        revealButton.setTooltip ("Open the folder where recordings are saved.");
        loadPluginButton.setTooltip ("Load a VST3, CLAP, AudioUnit (macOS) or LV2 instrument. Play it with the keyboard below or a MIDI controller.");
        editorButton.setTooltip ("Show the instrument's own window.");
        removePluginButton.setTooltip ("Unload the current instrument.");

        loadPluginButton.onClick   = [this] { chooseInstrument(); };
        editorButton.onClick       = [this] { openInstrumentEditor(); };
        removePluginButton.onClick = [this] { removeInstrument(); };

        settingsButton.onClick = [this] { showAudioSettings(); };
        openButton.onClick     = [this] { chooseFileToPlay(); };
        playButton.onClick     = [this] { togglePlayback(); };
        recordButton.onClick   = [this] { toggleRecording(); };
        latencyButton.onClick  = [this] { measureLatency(); };
        revealButton.onClick   = [this]
        {
            auto folder = lastRecording.existsAsFile() ? lastRecording : recordingsFolder();
            if (folder.exists())
                folder.revealToUser();
            else
                showStatus ("No recordings yet.");
        };
        monitorToggle.onClick  = [this] { engine.setInputMonitoring (monitorToggle.getToggleState()); };

        for (auto* c : std::initializer_list<juce::Component*> { &settingsButton, &openButton, &playButton, &recordButton,
                                                                 &monitorToggle, &latencyButton, &revealButton,
                                                                 &loadPluginButton, &editorButton, &removePluginButton })
            addAndMakeVisible (c);

        keyboardState.addListener (this);
        keyboard.setWantsKeyboardFocus (false);  // keep Space and R as transport shortcuts
        keyboard.setAvailableRange (24, 108);
        keyboard.setLowestVisibleKey (48);
        addAndMakeVisible (keyboard);
        refreshInstrumentInfo();

        monitorToggle.setColour (juce::ToggleButton::textColourId, tk::colour::textPrimary);
        recordButton.setColour (juce::TextButton::buttonOnColourId, tk::colour::record);
        playButton.setColour (juce::TextButton::buttonOnColourId, tk::colour::accent);

        positionSlider.setRange (0.0, 1.0);
        positionSlider.setColour (juce::Slider::trackColourId, tk::colour::accent);
        positionSlider.setColour (juce::Slider::backgroundColourId, tk::colour::surface);
        positionSlider.onDragStart = [this] { userIsDraggingPosition = true; };
        positionSlider.onDragEnd   = [this]
        {
            userIsDraggingPosition = false;
            engine.setPositionSeconds (positionSlider.getValue());
        };
        addAndMakeVisible (positionSlider);

        for (auto* meter : { &inMeterL, &inMeterR, &outMeterL, &outMeterR })
            addAndMakeVisible (meter);

        setWantsKeyboardFocus (true);
        setSize (800, 600);

        // Ask for microphone access where the OS requires it, then open default devices.
        juce::RuntimePermissions::request (juce::RuntimePermissions::recordAudio, [this] (bool granted)
        {
            const auto result = engine.openDefaultDevice (granted ? 2 : 0, 2);

            if (result.failed())
                showStatus ("Could not open an audio device: " + juce::String (result.message()), true);
            else if (! granted)
                showStatus ("Microphone access was denied. Playback works; recording is disabled.", true);
            else
                showStatus ("Ready. Space plays, R records.");

            refreshDeviceInfo();
        });

        startTimerHz (30);
    }

    MainComponent::~MainComponent()
    {
        stopTimer();
        keyboardState.removeListener (this);
        closeInstrumentEditor();
        engine.unloadInstrument();
        engine.stopRecording();
    }

    void MainComponent::paint (juce::Graphics& g)
    {
        g.fillAll (tk::colour::background);

        g.setColour (tk::colour::textMuted);
        g.setFont (juce::FontOptions (tk::type::label));

        auto meterArea = getLocalBounds().reduced (tk::space::lg).removeFromRight (4 * tk::size::meterWidth + 3 * tk::space::sm + tk::space::md);
        auto labels = meterArea.removeFromBottom (tk::space::md);
        g.drawText ("IN", labels.removeFromLeft (labels.getWidth() / 2), juce::Justification::centred);
        g.drawText ("OUT", labels, juce::Justification::centred);
    }

    void MainComponent::resized()
    {
        auto area = getLocalBounds().reduced (tk::space::lg);

        // Meters on the right.
        auto meters = area.removeFromRight (4 * tk::size::meterWidth + 3 * tk::space::sm + tk::space::md);
        meters.removeFromBottom (tk::space::md + tk::space::xs);
        area.removeFromRight (tk::space::lg);

        const auto placeMeter = [&meters] (LevelMeter& m, int gapAfter)
        {
            m.setBounds (meters.removeFromLeft (tk::size::meterWidth));
            meters.removeFromLeft (gapAfter);
        };
        placeMeter (inMeterL, tk::space::sm);
        placeMeter (inMeterR, tk::space::md + tk::space::sm);
        placeMeter (outMeterL, tk::space::sm);
        placeMeter (outMeterR, 0);

        // Toolbar rows.
        auto row = [&area]
        {
            auto r = area.removeFromTop (tk::size::controlHeight);
            area.removeFromTop (tk::space::sm);
            return r;
        };

        auto row1 = row();
        for (auto* b : std::initializer_list<juce::Component*> { &settingsButton, &openButton, &revealButton })
        {
            b->setBounds (row1.removeFromLeft (148));
            row1.removeFromLeft (tk::space::sm);
        }

        auto row2 = row();
        for (auto* b : std::initializer_list<juce::Component*> { &playButton, &recordButton, &latencyButton })
        {
            b->setBounds (row2.removeFromLeft (148));
            row2.removeFromLeft (tk::space::sm);
        }
        monitorToggle.setBounds (row2.removeFromLeft (148));

        auto row3 = row();
        for (auto* b : std::initializer_list<juce::Component*> { &loadPluginButton, &editorButton, &removePluginButton })
        {
            b->setBounds (row3.removeFromLeft (b == &removePluginButton ? 96 : 148));
            row3.removeFromLeft (tk::space::sm);
        }
        pluginLabel.setBounds (row3);

        keyboard.setBounds (area.removeFromBottom (80));
        area.removeFromBottom (tk::space::sm);

        area.removeFromTop (tk::space::sm);
        fileLabel.setBounds (row());
        positionSlider.setBounds (area.removeFromTop (tk::space::sm + tk::space::xs));
        area.removeFromTop (tk::space::md);

        for (auto* label : { &deviceLabel, &formatLabel, &latencyLabel, &roundTripLabel, &cpuLabel })
            label->setBounds (area.removeFromTop (tk::size::controlHeight - tk::space::xs));

        statusLabel.setBounds (area.removeFromBottom (tk::size::controlHeight));
    }

    bool MainComponent::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::spaceKey) { togglePlayback(); return true; }
        if (key.getTextCharacter() == 'r' || key.getTextCharacter() == 'R') { toggleRecording(); return true; }
        return false;
    }

    void MainComponent::timerCallback()
    {
        const auto in = engine.inputPeak();
        const auto out = engine.outputPeak();
        inMeterL.pushPeak (in.left);
        inMeterR.pushPeak (in.right);
        outMeterL.pushPeak (out.left);
        outMeterR.pushPeak (out.right);

        const auto playing = engine.isPlaying();
        playButton.setToggleState (playing, juce::dontSendNotification);
        playButton.setButtonText (playing ? "Stop" : "Play");

        const auto recording = engine.isRecording();
        recordButton.setToggleState (recording, juce::dontSendNotification);
        recordButton.setButtonText (recording ? "Stop recording" : "Record");

        if (const auto length = engine.lengthSeconds(); length > 0.0 && ! userIsDraggingPosition)
        {
            positionSlider.setRange (0.0, length, 0.0);
            positionSlider.setValue (engine.positionSeconds(), juce::dontSendNotification);
        }

        switch (engine.roundTripState())
        {
            case engine::RoundTripState::listening:
                roundTripLabel.setText ("Measured round trip: listening...", juce::dontSendNotification);
                break;
            case engine::RoundTripState::measured:
                roundTripLabel.setText ("Measured round trip: " + juce::String (engine.lastRoundTripMilliseconds(), 2) + " ms",
                                        juce::dontSendNotification);
                break;
            case engine::RoundTripState::timedOut:
                roundTripLabel.setText ("Measured round trip: no signal detected. Check the loopback cable from output 1 to input 1.",
                                        juce::dontSendNotification);
                break;
            case engine::RoundTripState::idle:
            case engine::RoundTripState::armed:
                break;
        }

        cpuLabel.setText ("Audio CPU: " + juce::String (engine.cpuLoad() * 100.0, 1) + " %", juce::dontSendNotification);
    }

    void MainComponent::refreshDeviceInfo()
    {
        const auto s = engine.deviceStatus();

        if (! s.isOpen)
        {
            deviceLabel.setText ("Device: none open", juce::dontSendNotification);
            formatLabel.setText ({}, juce::dontSendNotification);
            latencyLabel.setText ({}, juce::dontSendNotification);
            return;
        }

        const auto toMs = [&s] (int samples) { return juce::String (samples * 1000.0 / s.sampleRate, 2) + " ms"; };

        deviceLabel.setText ("Device: " + juce::String (s.deviceName) + "  (" + juce::String (s.typeName) + ")",
                             juce::dontSendNotification);
        formatLabel.setText (juce::String (s.sampleRate / 1000.0, 1) + " kHz, buffer " + juce::String (s.bufferSizeSamples)
                                 + " samples (" + toMs (s.bufferSizeSamples) + "), "
                                 + juce::String (s.activeInputChannels) + " in / " + juce::String (s.activeOutputChannels) + " out",
                             juce::dontSendNotification);
        latencyLabel.setText ("Driver-reported latency: in " + toMs (s.reportedInputLatencySamples)
                                  + ", out " + toMs (s.reportedOutputLatencySamples),
                              juce::dontSendNotification);
    }

    void MainComponent::showAudioSettings()
    {
        auto* selector = new juce::AudioDeviceSelectorComponent (engine.deviceManager(),
                                                                 0, 2,   // inputs
                                                                 1, 2,   // outputs
                                                                 true,   // MIDI inputs
                                                                 false,  // MIDI output
                                                                 true,   // stereo pairs
                                                                 false);
        selector->setSize (520, 520);

        juce::DialogWindow::LaunchOptions options;
        options.content.setOwned (selector);
        options.dialogTitle = "Audio settings";
        options.dialogBackgroundColour = tk::colour::background;
        options.useNativeTitleBar = true;
        options.resizable = false;

        if (auto* window = options.launchAsync())
        {
            // Refresh the readout when the dialog closes.
            juce::Component::SafePointer<MainComponent> safeThis (this);
            window->enterModalState (true, juce::ModalCallbackFunction::create ([safeThis] (int)
            {
                if (safeThis != nullptr)
                    safeThis->refreshDeviceInfo();
            }), false);
        }
    }

    void MainComponent::chooseFileToPlay()
    {
        fileChooser = std::make_unique<juce::FileChooser> ("Open an audio file",
                                                           juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                           "*.wav;*.aif;*.aiff;*.flac;*.ogg");

        fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [this] (const juce::FileChooser& chooser)
        {
            const auto file = chooser.getResult();
            if (file == juce::File())
                return;

            const auto result = engine.loadPlaybackFile (core::pathFromUtf8 (file.getFullPathName().toStdString()));

            if (result.failed())
            {
                showStatus (result.message(), true);
                return;
            }

            fileLabel.setText (file.getFileName() + "  (" + juce::String (engine.lengthSeconds(), 1) + " s)",
                               juce::dontSendNotification);
            showStatus ("Loaded " + file.getFileName());
        });
    }

    void MainComponent::togglePlayback()
    {
        if (engine.isPlaying())
        {
            engine.stop();
            return;
        }

        if (engine.lengthSeconds() <= 0.0)
        {
            showStatus ("Open an audio file first.");
            return;
        }

        if (engine.positionSeconds() >= engine.lengthSeconds() - 0.01)
            engine.setPositionSeconds (0.0);

        engine.play();
    }

    void MainComponent::toggleRecording()
    {
        if (engine.isRecording())
        {
            engine.stopRecording();
            showStatus ("Saved " + lastRecording.getFullPathName());
            return;
        }

        const auto name = "take-" + juce::Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S") + ".wav";
        const auto file = recordingsFolder().getChildFile (name);
        const auto result = engine.startRecording (core::pathFromUtf8 (file.getFullPathName().toStdString()));

        if (result.failed())
        {
            showStatus (result.message(), true);
            return;
        }

        lastRecording = file;
        showStatus ("Recording to " + file.getFullPathName());
    }

    void MainComponent::measureLatency()
    {
        if (! engine.deviceStatus().isOpen)
        {
            showStatus ("Open an audio device first.", true);
            return;
        }

        engine.startRoundTripMeasurement();
        showStatus ("Measuring. A short click plays on output 1. Turn monitors down if not using a cable.");
    }

    void MainComponent::handleNoteOn (juce::MidiKeyboardState*, int channel, int note, float velocity)
    {
        engine.sendNote (channel, note, velocity, true);
    }

    void MainComponent::handleNoteOff (juce::MidiKeyboardState*, int channel, int note, float velocity)
    {
        engine.sendNote (channel, note, velocity, false);
    }

    void MainComponent::chooseInstrument()
    {
       #if JUCE_WINDOWS
        const auto start = juce::File ("C:\\Program Files\\Common Files");
        const int browserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
       #elif JUCE_MAC
        const auto start = juce::File ("/Library/Audio/Plug-Ins");
        const int browserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
       #else
        const auto start = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
        // VST3 and LV2 plugins are folders on Linux, so allow choosing folders too.
        const int browserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                        | juce::FileBrowserComponent::canSelectDirectories;
       #endif

        fileChooser = std::make_unique<juce::FileChooser> ("Load an instrument plugin", start, "*.vst3;*.clap;*.component;*.lv2");

        fileChooser->launchAsync (browserFlags, [this] (const juce::FileChooser& chooser)
        {
            const auto file = chooser.getResult();
            if (file == juce::File())
                return;

            // The editor belongs to the old plugin and must go before it is replaced.
            closeInstrumentEditor();
            keyboardState.allNotesOff (0);
            showStatus ("Loading " + file.getFileName() + "...");

            const auto result = engine.loadInstrument (core::pathFromUtf8 (file.getFullPathName().toStdString()));

            if (result.failed())
                showStatus (result.message(), true);
            else
                showStatus ("Loaded " + file.getFileName() + ". Click the keyboard or play a MIDI controller.");

            refreshInstrumentInfo();
        });
    }

    void MainComponent::openInstrumentEditor()
    {
        if (editorWindow != nullptr)
        {
            editorWindow->toFront (true);
            return;
        }

        auto editor = engine.createInstrumentEditor();
        if (editor == nullptr)
        {
            showStatus ("This instrument has no editor window that can be shown here.");
            return;
        }

        const auto info = engine.instrumentInfo();
        juce::Component::SafePointer<MainComponent> safeThis (this);
        editorWindow = std::make_unique<PluginEditorWindow> (info ? juce::String (info->name) : juce::String ("Instrument"),
                                                             std::move (editor),
                                                             [safeThis]
                                                             {
                                                                 if (safeThis != nullptr)
                                                                     juce::MessageManager::callAsync ([safeThis]
                                                                     {
                                                                         if (safeThis != nullptr)
                                                                             safeThis->closeInstrumentEditor();
                                                                     });
                                                             });
    }

    void MainComponent::closeInstrumentEditor()
    {
        editorWindow.reset();
    }

    void MainComponent::removeInstrument()
    {
        closeInstrumentEditor();
        keyboardState.allNotesOff (0);
        engine.unloadInstrument();
        refreshInstrumentInfo();
        showStatus ("Instrument removed.");
    }

    void MainComponent::refreshInstrumentInfo()
    {
        const auto info = engine.instrumentInfo();
        editorButton.setEnabled (info.has_value() && info->hasEditor);
        removePluginButton.setEnabled (info.has_value());

        if (! info)
        {
            pluginLabel.setText ("No instrument loaded", juce::dontSendNotification);
            return;
        }

        auto text = juce::String (info->name) + "  (" + juce::String (info->format);
        if (! info->vendor.empty())
            text << ", " << juce::String (info->vendor);
        text << ")";
        if (! info->isInstrument)
            text << "  - not an instrument, it receives no audio input in this build";
        pluginLabel.setText (text, juce::dontSendNotification);
    }

    void MainComponent::showStatus (const juce::String& message, bool isError)
    {
        statusLabel.setColour (juce::Label::textColourId, isError ? tk::colour::record : tk::colour::textMuted);
        statusLabel.setText (message, juce::dontSendNotification);
    }

    juce::File MainComponent::recordingsFolder()
    {
        return juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                   .getChildFile ("Music Studio")
                   .getChildFile ("Recordings");
    }
}
