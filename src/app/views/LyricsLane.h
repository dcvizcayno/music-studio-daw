#pragma once

#include "ViewUtils.h"

#include <ms/model/Lyrics.h>

namespace ms::app
{
    /** The lyrics lane above the tracks (ADR-0076): each line of lyrics as a block over its
        bars, with its syllable count. Double-click an empty place (or press Enter with nothing
        selected) to write a line there; Enter keeps going with the next line right after it,
        Esc stops. Double-click a line to edit it, drag to move, drag its right edge to resize,
        Delete removes it. The menu pastes whole lyrics (a line per bar), copies them out with
        section headings, and hides the lane. */
    class LyricsLane final : public juce::Component, private Studio::Listener, private juce::TextEditor::Listener
    {
    public:
        static constexpr int laneHeight = 36;

        LyricsLane (Studio&, std::function<double (double)> beatToX, std::function<double (double)> xToBeat,
                    std::function<double()> gridStep);
        ~LyricsLane() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        /** Starts writing a line at a beat (a new line one bar long, or the line already there). */
        void editAt (double beat);
        /** Pastes lyrics text from `beat`, one line per bar, as one undo step. */
        int pasteText (const juce::String&, double beat);
        [[nodiscard]] model::Id selectedLine() const noexcept { return selected; }

        /** Shows or hides the lane (saved with the song, not an undo step). */
        static void setShown (Studio&, bool);

    private:
        void projectChanged() override;
        void transportChanged() override { repaint(); }
        void textEditorReturnKeyPressed (juce::TextEditor&) override;
        void textEditorEscapeKeyPressed (juce::TextEditor&) override;
        void textEditorFocusLost (juce::TextEditor&) override;

        [[nodiscard]] juce::Rectangle<float> lineBounds (double beat, double length) const;
        [[nodiscard]] const model::LyricLine* lineAtX (int x) const;
        [[nodiscard]] double snapped (double beat) const;
        void commitEdit (bool continueWithNext);
        void cancelEdit();
        void placeEditor();
        void showMenu (const model::LyricLine*, double beat);

        Studio& studio;
        std::function<double (double)> beatToX, xToBeat;
        std::function<double()> gridStep;
        model::Id selected = model::invalidId;

        juce::TextEditor editor;
        model::Id editing = model::invalidId;   ///< the line being typed into
        bool editingNew = false;                ///< the line was made for this edit (an empty one is removed)
        bool committing = false;

        enum class Drag { none, move, resize };
        Drag drag = Drag::none;
        model::Id dragId = model::invalidId;
        double dragStartBeat = 0.0, originalBeat = 0.0, originalLength = 0.0;
        double ghostBeat = 0.0, ghostLength = 0.0;
        bool dragMoved = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LyricsLane)
    };
}
