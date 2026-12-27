#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** Top bar: song title (click for the song info), file actions, undo/redo, transport,
        position, tempo, time signature, song key (ADR-0060), CPU and output meter. */
    class TransportBar final : public juce::Component,
                               public juce::TooltipClient,
                               private Studio::Listener,
                               private juce::Timer
    {
    public:
        explicit TransportBar (Studio&);
        ~TransportBar() override;

        void paint (juce::Graphics&) override;
        void resized() override;

        /** Runs one UI refresh immediately (headless screenshots). */
        void tick() { timerCallback(); }
        /** Rebuilds transport button tooltips to reflect active key layout and custom overrides (ADR-0182). */
        void refreshShortcuts() { refresh(); }
        /** Screenshots only: a tap tempo panel after three taps at 120 BPM (ADR-0075). */
        std::unique_ptr<juce::Component> tapTempoForSnapshot();

        std::function<void()> onSongInfo;   ///< opens the song info form (title click, key menu)
        std::function<void()> onNew, onOpen, onSave, onExport, onToggleBrowser, onToggleAssistant, onToggleGuides, onSettings, onPickLook;
        std::function<void()> onRecordOptionsChanged;   ///< so the app can remember the choices
        ui::IconButton browserButton { "Show or hide the browser (B)", ui::icons::browser() };
        ui::IconButton lookButton { "Look: switch between studio and web-style themes", ui::icons::look() };
        ui::IconButton guidesButton { "Guides: step-by-step mixing, mastering, sound design and beatmaking", ui::icons::guide() };
        ui::IconButton assistantButton { "Co-producer: edit the song by describing it (Ctrl+Shift+Space)", ui::icons::sparkle() };

    private:
        void projectChanged() override;
        void transportChanged() override;
        void selectionChanged() override {}
        void timerCallback() override;
        void refresh();

        Studio& studio;
        ui::IconButton newButton { "New song (Ctrl+N)", ui::icons::plus() },
                       openButton { "Open: open a song or a recent one (Ctrl+O opens the file picker)", ui::icons::folder() },
                       saveButton { "Save song (Ctrl+S)", ui::icons::save() },
                       exportButton { "Export audio (WAV, Ctrl+E)", ui::icons::exportAudio() },
                       undoButton { "Undo (Ctrl+Z)", ui::icons::undo() },
                       redoButton { "Redo (Ctrl+Shift+Z)", ui::icons::redo() },
                       startButton { "Go to start (Home)", ui::icons::toStart() },
                       stopButton { "Stop. Press again to return to the start and silence stuck notes (MIDI panic, Ctrl+.)", ui::icons::stop() },
                       playButton { "Play / stop (Space)", ui::icons::play(), ui::colour::success },
                       recordButton { "Record onto the armed track (R)", ui::icons::record(), ui::colour::record },
                       loopButton { "Loop (L)", ui::icons::loop() },
                       metronomeButton { "Metronome (M)", ui::icons::metronome() },
                       modeButton { "Pattern or Song mode", ui::icons::arrange() },
                       recordOptionsButton { "Recording options: count-in, punch, pre-roll and post-roll, offset", ui::icons::punch(), ui::colour::record },
                       settingsButton { "Setup: audio, MIDI, files (Ctrl+,)", ui::icons::gear() };
        ui::DragNumber tempo { 20.0, 999.0, 0.1, 1 };
        ui::DragNumber transpose { -12.0, 12.0, 1.0, 0 };   ///< playback transpose of pitched instruments (ADR-0074)
        ui::DragNumber swing { 0.0, 100.0, 1.0, 0 };   ///< main swing in percent (ADR-0075)
        ui::LevelMeter outputMeter;
        juce::Rectangle<int> positionArea, signatureArea, keyArea, cpuArea, titleArea, songNameArea, inputHistoryArea;
        juce::String positionText, timeText;
        double cpu = 0.0;
        std::int64_t audioBytes = 0;   ///< decoded audio the song holds in memory (audit M1)
        bool memoryHigh = false;       ///< over half the computer's RAM: the meter says so
        std::uint32_t guardTrips = 0;  ///< output guard trips seen so far (ADR-0122)
        juce::Time lastGuardTrip;      ///< when the latest one was seen
        bool guardShown = false;       ///< "Guard" mark on the meter, for a while after a trip

        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        juce::String getTooltip() override;
        void showKeyMenu();
        void showTempoMenu();
        void showTapTempo();
        int hovered = 0;   ///< 1 song name, 2 key, 3 meter (for the hover outline)
        void showRecordOptions();
        void openRetrospectiveRecord();
        /** Asks where, then saves everything the audio logger holds as a WAV file. */
        void saveAudioLogAs();
        std::unique_ptr<juce::FileChooser> logChooser;
        void askRecordOffset();

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TransportBar)
    };
}
