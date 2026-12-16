#include "MvsMainWindow.h"

#include <filesystem>

namespace ms::mvs
{
    MvsStandaloneContent::MvsStandaloneContent (MvsStandaloneEngine& eng)
        : engine (eng),
          editor (eng)
    {
        addAndMakeVisible (editor);

        playBtn.onClick = [this] { engine.standalonePlayToggle(); };
        stopBtn.onClick = [this] { engine.standaloneStop(); };
        recBtn.onClick  = [this] { engine.standaloneRecordToggle(); };
        monBtn.onClick  = [this] { engine.standaloneMonitorToggle(); };
        muteBtn.onClick = [this] { engine.setOutputMuted (! engine.isOutputMuted()); };
        toneBtn.onClick = [this] { engine.setTestToneEnabled (! engine.isTestToneEnabled()); };

        importTakeBtn.onClick = [this] { promptImportTake(); };
        backingBtn.onClick    = [this] { promptLoadBacking(); };
        audioBtn.onClick      = [this] { openAudioSettingsDialog(); };
        openBtn.onClick       = [this] { promptOpenSession(); };
        saveBtn.onClick       = [this] { promptSaveSession(); };
        exportBtn.onClick     = [this] { promptExportWav(); };

        engine.onRequestOpenAudioSettings = [this] { openAudioSettingsDialog(); };
        engine.onRequestOpenSession       = [this] { promptOpenSession(); };
        engine.onRequestSaveSession       = [this] { promptSaveSession(); };
        engine.onRequestExportAudio       = [this] { promptExportWav(); };

        for (auto* b : { &playBtn, &stopBtn, &recBtn, &monBtn, &muteBtn, &toneBtn,
                         &importTakeBtn, &backingBtn, &audioBtn, &openBtn, &saveBtn, &exportBtn })
            addAndMakeVisible (*b);

        statusLabel.setJustificationType (juce::Justification::centredRight);
        statusLabel.setFont (ui::monoFont (11.0f));
        addAndMakeVisible (statusLabel);

        editor.onRequestResize = [this] (int newW, int newH)
        {
            if (auto* top = getTopLevelComponent())
                top->setSize (newW, newH + transportBarHeight + 30);
        };

        startTimerHz (15);
    }

    MvsStandaloneContent::~MvsStandaloneContent()
    {
        stopTimer();
    }

    void MvsStandaloneContent::paint (juce::Graphics& g)
    {
        const auto& l = ui::currentLook();
        g.fillAll (l.canvas);
        g.setColour (l.raised);
        g.fillRect (0, 0, getWidth(), transportBarHeight);
        g.setColour (l.hairline);
        g.fillRect (0, transportBarHeight - 1, getWidth(), 1);
    }

    void MvsStandaloneContent::resized()
    {
        const int w = getWidth();
        const int h = getHeight();
        int x = 8;
        const int y = 7;
        const int bh = 26;

        auto place = [&] (juce::Button& b, int bw)
        {
            b.setBounds (x, y, bw, bh);
            x += bw + 4;
        };

        place (playBtn, 48);
        place (stopBtn, 46);
        place (recBtn, 44);
        place (monBtn, 46);
        place (muteBtn, 56);
        place (toneBtn, 46);
        x += 6;
        place (importTakeBtn, 86);
        place (backingBtn, 64);
        place (audioBtn, 78);
        place (openBtn, 48);
        place (saveBtn, 48);
        place (exportBtn, 82);

        statusLabel.setBounds (x + 4, y, std::max (80, w - x - 12), bh);
        editor.setBounds (0, transportBarHeight, w, std::max (200, h - transportBarHeight));
    }

    void MvsStandaloneContent::timerCallback()
    {
        const auto st = engine.standaloneStatus();
        playBtn.setToggleState (st.playing, juce::dontSendNotification);
        recBtn.setToggleState (st.recording, juce::dontSendNotification);
        monBtn.setToggleState (st.monitorEnabled, juce::dontSendNotification);
        muteBtn.setToggleState (! st.outputMuted, juce::dontSendNotification);
        muteBtn.setButtonText (st.outputMuted ? "Muted" : "Out On");
        toneBtn.setToggleState (engine.isTestToneEnabled(), juce::dontSendNotification);

        juce::String txt;
        if (st.feedbackRiskWarning)
            txt << "[Use Headphones] ";
        if (st.recording)
            txt << "REC ";
        txt << juce::String (st.positionSec, 1) << "s";
        if (st.takeCount > 0)
            txt << " | Take " << (st.activeTakeIndex + 1) << "/" << st.takeCount;
        statusLabel.setText (txt, juce::dontSendNotification);
    }

    void MvsStandaloneContent::openAudioSettingsDialog()
    {
        auto* selector = new juce::AudioDeviceSelectorComponent (
            engine.audioDeviceManager(), 0, 2, 0, 2, true, false, true, false);
        selector->setSize (520, 420);

        juce::DialogWindow::LaunchOptions opt;
        opt.content.setOwned (selector);
        opt.dialogTitle = "Audio & MIDI Settings";
        opt.dialogBackgroundColour = ui::currentLook().panel;
        opt.escapeKeyTriggersCloseButton = true;
        opt.useNativeTitleBar = true;
        opt.resizable = true;
        opt.launchAsync();
    }

    void MvsStandaloneContent::promptOpenSession()
    {
        fileChooser = std::make_unique<juce::FileChooser> ("Open Mr. Vocal Studio Session", juce::File {}, "*.mvsession");
        fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [this] (const juce::FileChooser& fc)
            {
                const auto f = fc.getResult();
                if (! f.existsAsFile()) return;
                std::vector<MissingMediaEntry> missing;
                std::string err;
                if (engine.loadSession (std::filesystem::path (f.getFullPathName().toStdString()), &missing, &err))
                    editor.refreshFromHost();
            });
    }

    void MvsStandaloneContent::promptSaveSession()
    {
        fileChooser = std::make_unique<juce::FileChooser> ("Save Mr. Vocal Studio Session", juce::File {}, "*.mvsession");
        fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
            [this] (const juce::FileChooser& fc)
            {
                auto f = fc.getResult();
                if (f == juce::File {}) return;
                if (! f.hasFileExtension (".mvsession"))
                    f = f.withFileExtension (".mvsession");
                std::string err;
                engine.saveSession (std::filesystem::path (f.getFullPathName().toStdString()), &err);
            });
    }

    void MvsStandaloneContent::promptImportTake()
    {
        fileChooser = std::make_unique<juce::FileChooser> ("Import Vocal Take (WAV/AIFF)", juce::File {}, "*.wav;*.aif;*.aiff");
        fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [this] (const juce::FileChooser& fc)
            {
                const auto f = fc.getResult();
                if (! f.existsAsFile()) return;
                engine.importTakeFile (std::filesystem::path (f.getFullPathName().toStdString()));
            });
    }

    void MvsStandaloneContent::promptLoadBacking()
    {
        fileChooser = std::make_unique<juce::FileChooser> ("Load Backing Track (WAV/AIFF)", juce::File {}, "*.wav;*.aif;*.aiff");
        fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [this] (const juce::FileChooser& fc)
            {
                const auto f = fc.getResult();
                if (! f.existsAsFile()) return;
                engine.loadBackingTrack (std::filesystem::path (f.getFullPathName().toStdString()));
            });
    }

    void MvsStandaloneContent::promptExportWav()
    {
        fileChooser = std::make_unique<juce::FileChooser> ("Export WAV (24-bit PCM)", juce::File {}, "*.wav");
        fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
            [this] (const juce::FileChooser& fc)
            {
                auto f = fc.getResult();
                if (f == juce::File {}) return;
                if (! f.hasFileExtension (".wav"))
                    f = f.withFileExtension (".wav");
                ExportOptions opts {};
                opts.outputPath = std::filesystem::path (f.getFullPathName().toStdString());
                opts.sourceMode = ExportSourceMode::processedVocal;
                opts.bitDepth = ExportBitDepth::pcm24;
                engine.exportAudioOffline (opts);
            });
    }

    // ==============================================================================
    // MvsMainWindow
    // ==============================================================================
    MvsMainWindow::MvsMainWindow (MvsStandaloneEngine& engine)
        : DocumentWindow (juce::String (productName) + " " + productVersionString(),
                          ui::currentLook().canvas,
                          DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar (true);
        auto* content = new MvsStandaloneContent (engine);
        content->setSize (ui::MvsEditorComponent::baseWidth,
                          ui::MvsEditorComponent::baseHeight + MvsStandaloneContent::transportBarHeight);
        setContentOwned (content, true);
        setResizable (true, false);
        setResizeLimits (static_cast<int> (ui::MvsEditorComponent::baseWidth * ui::MvsEditorComponent::minScale),
                         static_cast<int> (ui::MvsEditorComponent::baseHeight * ui::MvsEditorComponent::minScale) + MvsStandaloneContent::transportBarHeight,
                         static_cast<int> (ui::MvsEditorComponent::baseWidth * ui::MvsEditorComponent::maxScale),
                         static_cast<int> (ui::MvsEditorComponent::baseHeight * ui::MvsEditorComponent::maxScale) + MvsStandaloneContent::transportBarHeight);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }

    void MvsMainWindow::closeButtonPressed()
    {
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }
}
