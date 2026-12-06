#pragma once

#include "Theme.h"

#include <ms/engine/JuceAudioEngine.h>

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>

namespace ms::app
{
    /** Vertical peak meter with ballistic decay, drawn in dBFS (-60 to 0). */
    class LevelMeter final : public juce::Component
    {
    public:
        void pushPeak (float linearPeak);
        void paint (juce::Graphics&) override;

    private:
        float displayed = 0.0f;
        float clipHoldFrames = 0.0f;
    };

    /** Floating window that owns a plugin editor. Closing it destroys the editor. */
    class PluginEditorWindow final : public juce::DocumentWindow
    {
    public:
        PluginEditorWindow (const juce::String& title, std::unique_ptr<juce::Component> editor, std::function<void()> onClose);
        void closeButtonPressed() override;
    private:
        std::function<void()> onCloseCallback;
    };

    /** Phase 0 spike window: device setup, file playback, recording and latency readout.
        Deliberately a test bench, not the product UI. */
    class MainComponent final : public juce::Component,
                                private juce::Timer,
                                private juce::MidiKeyboardState::Listener
    {
    public:
        MainComponent();
        ~MainComponent() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        void timerCallback() override;

        void showAudioSettings();
        void chooseFileToPlay();
        void togglePlayback();
        void toggleRecording();
        void measureLatency();
        void showStatus (const juce::String& message, bool isError = false);
        void refreshDeviceInfo();
        void chooseInstrument();
        void openInstrumentEditor();
        void closeInstrumentEditor();
        void removeInstrument();
        void refreshInstrumentInfo();

        void handleNoteOn (juce::MidiKeyboardState*, int channel, int note, float velocity) override;
        void handleNoteOff (juce::MidiKeyboardState*, int channel, int note, float velocity) override;

        static juce::File recordingsFolder();

        engine::JuceAudioEngine engine;

        juce::TextButton settingsButton { "Audio settings" };
        juce::TextButton openButton { "Open audio file" };
        juce::TextButton playButton { "Play" };
        juce::TextButton recordButton { "Record" };
        juce::ToggleButton monitorToggle { "Monitor input" };
        juce::TextButton latencyButton { "Measure round trip" };
        juce::TextButton revealButton { "Show recordings" };
        juce::TextButton loadPluginButton { "Load instrument" };
        juce::TextButton editorButton { "Open editor" };
        juce::TextButton removePluginButton { "Remove" };
        juce::Label pluginLabel;

        juce::MidiKeyboardState keyboardState;
        juce::MidiKeyboardComponent keyboard { keyboardState, juce::MidiKeyboardComponent::horizontalKeyboard };
        std::unique_ptr<PluginEditorWindow> editorWindow;

        juce::Slider positionSlider { juce::Slider::LinearBar, juce::Slider::NoTextBox };
        juce::Label fileLabel, deviceLabel, formatLabel, latencyLabel, roundTripLabel, cpuLabel, statusLabel;

        LevelMeter inMeterL, inMeterR, outMeterL, outMeterR;

        juce::TooltipWindow tooltips { this, 600 };
        std::unique_ptr<juce::FileChooser> fileChooser;
        juce::File lastRecording;
        bool userIsDraggingPosition = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
    };
}
