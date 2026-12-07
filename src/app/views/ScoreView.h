#pragma once

#include "ViewUtils.h"

#include <ms/model/Notation.h>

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
        };

        ScoreCanvas();

        void setScore (model::notation::Score, double startBeat);
        [[nodiscard]] const model::notation::Score& score() const noexcept { return current; }
        void setPlayhead (double songBeat);   ///< negative hides it
        struct ChordSymbol { int bar = 0; int position = 0; juce::String name; };
        /** Chord names drawn above the treble staff. */
        void setChords (std::vector<ChordSymbol>);
        [[nodiscard]] const std::vector<ChordSymbol>& chordSymbols() const noexcept { return chords; }
        void setPalette (Palette);
        /** Lays out for a width and returns the height the score needs. */
        int layoutFor (int width);

        void paint (juce::Graphics&) override;
        void resized() override { layoutFor (getWidth()); }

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
        [[nodiscard]] float glyphWidth (juce::juce_wchar) const;
        [[nodiscard]] float staffTop (const System&, model::notation::Staff) const noexcept;
        [[nodiscard]] float yFor (const System&, model::notation::Staff, int position) const noexcept;
        [[nodiscard]] float xFor (const System&, int bar, int position) const noexcept;
        [[nodiscard]] float headerWidth (bool first) const;

        model::notation::Score current;
        double scoreStartBeat = 0.0;
        double playhead = -1.0;
        Palette palette;
        juce::Font music;
        std::vector<System> systems;
        std::vector<ChordSymbol> chords;
    };

    /** The Score dock tab (F3): the selected instrument's notes as sheet music, from the
        selected pattern or across the whole song. The key is detected (or chosen), notes are
        split between the hands at a key, and the score can be saved as a PNG image. */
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

        [[nodiscard]] ScoreCanvas& canvas() noexcept { return scoreCanvas; }

    private:
        void projectChanged() override { refresh(); }
        void selectionChanged() override { refresh(); }
        void refresh();
        void timerCallback() override;
        void saveImage();

        Studio& studio;
        juce::ComboBox sourceBox, keyBox, splitBox, chordBox;
        juce::Label titleLabel;
        ui::IconButton saveButton { "Save the score as a PNG image (black on white, for printing)", ui::icons::save() };
        juce::Viewport viewport;
        ScoreCanvas scoreCanvas;
        juce::String emptyText;
        bool wholeSong = false;
        double startBeat = 0.0;
        std::unique_ptr<juce::FileChooser> chooser;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ScoreView)
    };
}
