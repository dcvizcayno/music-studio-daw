#pragma once

#include "ViewUtils.h"

#include <set>

namespace ms::app
{
    /** Note editor for one instrument in the selected pattern, with a lane below for note
        velocity or a MIDI controller (mod wheel, pitch bend, sustain, any CC), and ghost notes
        from the pattern's other instruments.

        Mouse: click to add, drag to move, drag the right edge to resize, right-click
        (or right-drag) to delete, Ctrl-drag to select an area, Shift-click to add to the
        selection. Keys: Delete, Ctrl+A, Ctrl+D (duplicate), Up/Down (semitone),
        Shift+Up/Down (octave). */
    class PianoRollView final : public juce::Component,
                                private Studio::Listener,
                                private juce::ScrollBar::Listener,
                                private juce::Timer
    {
    public:
        explicit PianoRollView (Studio&);
        ~PianoRollView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { patternLabel.setColour (juce::Label::textColourId, ui::colour::textDim); }
        void showInstrument (model::Id);
        /** Shows velocity (-1) or a controller lane (CC number, or model::pitchBendLane) under the notes. */
        void showLane (int laneNumber);

    private:
        class Keyboard;
        class Grid;
        class VelocityLane;

        void projectChanged() override;
        void selectionChanged() override;
        void scrollBarMoved (juce::ScrollBar*, double) override;
        void timerCallback() override;
        void updateScrollBars();
        void refreshHeader();
        void centreOnNotes();
        void zoomBy (double factor, double anchorBeat);
        /** Quantizes the selected notes (or all) to the snap grid (a 16th when snap is off). */
        void quantize (float strength, bool lengths);
        void showQuantizeMenu();
        void refreshLaneBox();

        [[nodiscard]] model::Pattern* pattern() const;
        [[nodiscard]] std::vector<model::Note>* notes() const;  ///< of the selected instrument, or nullptr
        [[nodiscard]] double beatToX (double beat) const noexcept { return (beat - viewStart) * pxPerBeat; }
        [[nodiscard]] double xToBeat (double x) const noexcept { return viewStart + x / pxPerBeat; }
        [[nodiscard]] int keyToY (int key) const noexcept { return (127 - key) * rowHeight - scrollY; }
        [[nodiscard]] int yToKey (int y) const noexcept { return juce::jlimit (0, 127, 127 - (y + scrollY) / rowHeight); }

        Studio& studio;
        Snap snap = Snap::sixteenth;
        double pxPerBeat = 96.0;
        double viewStart = 0.0;
        int scrollY = 0;
        int rowHeight = 14;
        double lastLength = 0.5;
        std::set<model::Id> selection;
        model::Id shownInstrument = model::invalidId;
        model::Id shownPattern = model::invalidId;

        int lane = -1;   ///< bottom lane: -1 velocity, else a controller
        juce::ComboBox snapBox, instrumentBox, laneBox;
        ui::IconButton quantizeButton { "Quantize", ui::icons::quantize() };
        juce::Label patternLabel;
        std::unique_ptr<Keyboard> keyboard;
        std::unique_ptr<Grid> grid;
        std::unique_ptr<VelocityLane> velocity;
        juce::ScrollBar hScroll { false }, vScroll { true };
        double lastPlayheadX = -1.0;
        bool updatingHeader = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PianoRollView)
    };
}
