#pragma once

#include "MvsEditorComponent.h"
#include "MvsStandaloneEngine.h"

#include <juce_gui_extra/juce_gui_extra.h>

#include <memory>

namespace ms::mvs
{
    class MvsStandaloneContent : public juce::Component,
                                 private juce::Timer
    {
    public:
        static constexpr int transportBarHeight = 40;

        explicit MvsStandaloneContent (MvsStandaloneEngine& engine);
        ~MvsStandaloneContent() override;

        void paint (juce::Graphics& g) override;
        void resized() override;

        ui::MvsEditorComponent& editorComponent() noexcept { return editor; }

    private:
        void timerCallback() override;
        void openAudioSettingsDialog();
        void promptOpenSession();
        void promptSaveSession();
        void promptImportTake();
        void promptLoadBacking();
        void promptExportWav();

        MvsStandaloneEngine& engine;
        ui::MvsEditorComponent editor;

        juce::TextButton playBtn { "Play" };
        juce::TextButton stopBtn { "Stop" };
        juce::TextButton recBtn { "Rec" };
        juce::TextButton monBtn { "Mon" };
        juce::TextButton muteBtn { "Muted" };
        juce::TextButton toneBtn { "Tone" };
        juce::TextButton importTakeBtn { "Import Take" };
        juce::TextButton backingBtn { "Backing" };
        juce::TextButton audioBtn { "Audio/MIDI" };
        juce::TextButton openBtn { "Open" };
        juce::TextButton saveBtn { "Save" };
        juce::TextButton exportBtn { "Export WAV" };
        juce::Label statusLabel;

        std::unique_ptr<juce::FileChooser> fileChooser;
    };

    class MvsMainWindow : public juce::DocumentWindow
    {
    public:
        explicit MvsMainWindow (MvsStandaloneEngine& engine);
        void closeButtonPressed() override;

    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MvsMainWindow)
    };
}
