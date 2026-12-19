#pragma once

#include "ViewUtils.h"

#include <ms/model/Notation.h>

#include <map>
#include <set>

namespace ms::app
{
    /** Draws a laid-out score (model::notation::Score) on grand staves, wrapping bars into
        systems across the width. Glyphs come from the Bravura music font (SMuFL). */
    class ScoreCanvas final : public juce::Component
    {
    public:
        struct Palette
        {
            juce::Colour background, ink, staff, faint, playhead;
            juce::Colour selected = juce::Colours::transparentBlack;   ///< selected noteheads (transparent: ink)
        };

        ScoreCanvas();

        void setScore (model::notation::Score, double startBeat);
        [[nodiscard]] const model::notation::Score& score() const noexcept { return current; }
        void setPlayhead (double songBeat);   ///< negative hides it
        struct ChordSymbol { int bar = 0; int position = 0; juce::String name; };
        /** Chord names drawn above the treble staff. */
        void setChords (std::vector<ChordSymbol>);
        [[nodiscard]] const std::vector<ChordSymbol>& chordSymbols() const noexcept { return chords; }
        /** Syllables under the treble staff (ADR-0206), by the index of the note they belong to. */
        struct LyricMark { juce::String text; bool hyphen = false; bool extend = false; bool stale = false; };
        void setLyrics (std::map<int, LyricMark>);
        [[nodiscard]] const std::map<int, LyricMark>& lyricMarks() const noexcept { return lyrics; }
        void setPalette (Palette);
        /** Lays out for a width (in pixels, zoom included) and returns the height the score needs. */
        int layoutFor (int width);

        /** Notes shown selected: indices of the notes the score was laid out from. */
        void setSelection (std::set<int>);
        /** 0.5 .. 3: the size of everything on the score. */
        void setZoom (float);
        [[nodiscard]] float zoom() const noexcept { return scale; }
        /** The note under a point (component pixels), as the index of its source note, or -1. */
        [[nodiscard]] int sourceAt (juce::Point<float>) const;
        /** y (unzoomed) of the gaps between systems, for page breaks. */
        [[nodiscard]] std::vector<int> systemBreaks() const;

        /** Click on a note (its source index), or on paper (-1). */
        std::function<void (int source, const juce::ModifierKeys&)> onNoteClick;
        /** Ctrl/Cmd + wheel: zoom in (> 0) or out. */
        std::function<void (float delta)> onZoomWheel;

        void paint (juce::Graphics&) override;
        void resized() override { layoutFor (getWidth()); }
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

        /** Staff space in pixels (the gap between two staff lines). */
        static constexpr float space = 8.0f;

    private:
        struct System
        {
            int firstBar = 0, bars = 0;
            float top = 0.0f;            ///< y of the treble staff's top line
            float barsLeft = 0.0f;       ///< x where the first bar starts
            float barWidth = 0.0f;
        };

        void drawSystem (juce::Graphics&, const System&, bool first) const;
        void drawStaffEvents (juce::Graphics&, const System&, model::notation::Staff) const;
        void glyph (juce::Graphics&, juce::juce_wchar, float x, float y) const;
        void glyphCentred (juce::Graphics&, juce::juce_wchar, float cx, float cy) const;
        void drawArticulations (juce::Graphics&, const System&, model::notation::Staff, const model::notation::Event&,
                                float x, float headWidth, bool stemUp) const;
        [[nodiscard]] float glyphWidth (juce::juce_wchar) const;
        [[nodiscard]] float staffTop (const System&, model::notation::Staff) const noexcept;
        [[nodiscard]] float yFor (const System&, model::notation::Staff, int position) const noexcept;
        [[nodiscard]] float xFor (const System&, int bar, int position) const noexcept;
        [[nodiscard]] float headerWidth (bool first, int fifths) const;

        model::notation::Score current;
        double scoreStartBeat = 0.0;
        double playhead = -1.0;
        Palette palette;
        juce::Font music;
        std::vector<System> systems;
        std::vector<ChordSymbol> chords;
        std::map<int, LyricMark> lyrics;
        std::set<int> selection;
        float scale = 1.0f;
        bool panning = false;
        juce::Point<int> panStartView, panStartMouse;
    };

    /** The Score dock tab (F3): the selected instrument's notes as sheet music, from the
        selected pattern or across the whole song. The key is detected (or chosen), notes are
        split between the hands at a key. Click notes to select them, then write them sharp,
        flat or natural, add or clear articulations, or delete them (Delete): edits change the
        piano-roll notes. Zoom with Ctrl+wheel or the buttons, drag the paper to pan. Export
        as PDF (and print it from the system viewer) or as a PNG image. ADR-0038. */
    class ScoreView final : public juce::Component,
                            private Studio::Listener,
                            private juce::Timer
    {
    public:
        explicit ScoreView (Studio&);
        ~ScoreView() override;

        void paint (juce::Graphics&) override;
        void resized() override;

        /** Renders the current score on white paper (for printing), `width` pixels wide at 2x. */
        [[nodiscard]] juce::Image renderForPrint (int width) const;
        /** Writes the score as an A4 PDF, systems kept whole across page breaks. */
        core::Result exportPdf (const juce::File&) const;
        bool keyPressed (const juce::KeyPress&) override;
        [[nodiscard]] const std::set<int>& selectedNotes() const noexcept { return selected; }

        [[nodiscard]] ScoreCanvas& canvas() noexcept { return scoreCanvas; }

    private:
        void projectChanged() override { refresh(); }
        void selectionChanged() override { refresh(); }
        void refresh();
        void timerCallback() override;
        void saveImage();
        void savePdf();
        void printScore();
        void showExportMenu();
        void showMarksMenu();
        void noteClicked (int source, const juce::ModifierKeys&);
        /** Runs `edit` on each selected note (once per pattern note), as one undo step. */
        void editSelected (const std::function<bool (model::Note&)>& edit, const juce::String& done);
        void deleteSelected();
        void setZoom (float);

        Studio& studio;
        juce::ComboBox sourceBox, keyBox, splitBox, chordBox;
        static constexpr int songKeyId = 100;   ///< keyBox: follow the song key and its key changes (ADR-0074)
        juce::Label titleLabel;
        ui::IconButton saveButton { "Export the score: PDF, print, or a PNG image (black on white)", ui::icons::exportAudio() };
        juce::TextButton sharpButton { "Sharp" }, flatButton { "Flat" }, naturalButton { "Natural" },
                         marksButton { "Marks" }, clearMarksButton { "Clear marks" }, deleteButton { "Delete" },
                         zoomOutButton { "-" }, zoomInButton { "+" };
        juce::ToggleButton flatsToggle { "Prefer flats" };
        juce::Label zoomLabel;
        std::vector<model::Note> shownNotes;                    // what the score was laid out from
        std::vector<model::notation::NoteOrigin> origins;      // where each came from
        model::Id shownInstrument = model::invalidId;
        model::notation::Key shownKey {};
        std::set<int> selected;
        juce::String selectionContext;
        juce::Viewport viewport;
        ScoreCanvas scoreCanvas;
        juce::String emptyText;
        bool wholeSong = false;
        double startBeat = 0.0;
        std::unique_ptr<juce::FileChooser> chooser;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ScoreView)
    };
}
