#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** The chord lane above the tracks (ADR-0070): the song's chords as blocks in their degree
        colours, with the Roman numeral and the chord name. Click to select, drag to move, drag
        the right edge to resize, double-click an empty place to add a chord, double-click a
        chord to open it in the Chords tab, right-click for split, duplicate and delete. With
        the lane focused, 1 to 7 add chords (Shift: sevenths, Alt: borrowed), Delete removes. */
    class ChordLane final : public juce::Component, private Studio::Listener
    {
    public:
        static constexpr int laneHeight = 52;

        /** `beatToX` and `xToBeat` map beats to x inside the timeline part (right of the header);
            `gridStep` is the arrangement's snap in beats (0 = off). */
        ChordLane (Studio&, std::function<double (double)> beatToX, std::function<double (double)> xToBeat,
                   std::function<double()> gridStep);
        ~ChordLane() override;

        void paint (juce::Graphics&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        /** Asks to show the Chords tab. */
        std::function<void()> onOpenChords;

    private:
        void projectChanged() override { repaint(); }
        void selectionChanged() override { repaint(); }
        void transportChanged() override { repaint(); }

        [[nodiscard]] juce::Rectangle<float> chordBounds (const model::ChordSymbol&) const;
        [[nodiscard]] const model::ChordSymbol* chordAtX (int x) const;
        [[nodiscard]] double snapped (double beat) const;
        void showMenu (const model::ChordSymbol*, double beat);
        void openKeyPanel (double beat);

        Studio& studio;
        std::function<double (double)> beatToX, xToBeat;
        std::function<double()> gridStep;

        enum class Drag { none, move, resize };
        Drag drag = Drag::none;
        model::Id dragId = model::invalidId;
        double dragStartBeat = 0.0, originalBeat = 0.0, originalLength = 0.0;
        double ghostBeat = 0.0, ghostLength = 0.0;
        bool dragMoved = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChordLane)
    };
}
