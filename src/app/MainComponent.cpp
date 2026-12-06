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
                                                                 &monitorToggle, &latencyButton, &revealButton })
            addAndMakeVisible (c);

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
        setSize (760, 480);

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
                                                                 false, false,
                                                                 true,   // stereo pairs
                                                                 false);
        selector->setSize (520, 420);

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
