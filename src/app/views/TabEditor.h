#pragma once

#include "ViewUtils.h"

#include <ms/model/Tablature.h>

#include <functional>
#include <optional>
#include <vector>

namespace ms::app
{
    /** Editable guitar tablature under the Guitar neck (ADR-0205). It shows the target
        instrument's notes in the selected pattern as tab, derived by model::tab::layout; the
        pattern's MIDI notes stay the only note list, so the Piano Roll and Score follow every
        edit. Fret digits write on the cursor string at the grid step; Up/Down move the cursor
        string (or re-string the selected note, keeping its pitch); Left/Right move by a step;
        Delete removes the selected note. Technique buttons toggle on the selected note. Every
        edit is one undo step. Showing tab never edits the song. */
    class TabEditor final : public juce::Component
    {
    public:
        struct Context
        {
            const model::fretboard::Tuning* tuning = nullptr;
            int capo = 0;
            model::Id instrument = model::invalidId;
            double stepBeats = 0.25;
        };

        TabEditor (Studio&, std::function<Context()> context);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

        /** Height for a string count: toolbar, the strings and the status line. */
        [[nodiscard]] static int preferredHeight (int strings) noexcept;

        // Test and evidence hooks.
        [[nodiscard]] std::vector<model::tab::Cell> cells() const;
        void setCursor (int string, double beat);
        [[nodiscard]] int cursorString() const noexcept { return cursorStr; }
        [[nodiscard]] double cursorBeat() const noexcept { return cursorAt; }
        [[nodiscard]] model::Id selectedNote() const noexcept { return selected; }
        void selectNote (model::Id id) { selected = id; repaint(); }
        /** Types one fret digit (0-9) as the keyboard would; `newEntry` starts a new number. */
        void typeDigit (int digit, bool newEntry = true);
        void toggleTechnique (const juce::String& which);   ///< "H","P","Bend","Release","Slide up","Slide down","P.M.","Vibrato","Ghost","Dead"
        [[nodiscard]] bool isTechniqueButtonOn (const juce::String& which) const;
        [[nodiscard]] juce::String techniqueButtonLabel (const juce::String& which) const;
        [[nodiscard]] juce::String statusText() const { return status; }

        std::function<void()> onPrint;

        /** Rows of the plain-text tab for the current context (also used by printing). */
        [[nodiscard]] std::string asciiTab() const;
        /** Paints the tab of `cells` into `area` for print (dark on white, no UI chrome). */
        static void paintPrintTab (juce::Graphics&, juce::Rectangle<float> area, const model::fretboard::Tuning&,
                                   const std::vector<model::tab::Cell>&, double fromBeat, double toBeat, double beatsPerBar);

    private:
        Studio& studio;
        std::function<Context()> context;
        int cursorStr = 0;
        double cursorAt = 0.0;
        model::Id selected = model::invalidId;
        int pendingFret = -1;
        juce::uint32 lastDigitMs = 0;
        juce::String status;

        std::vector<std::unique_ptr<juce::TextButton>> techniqueButtons;
        juce::TextButton printButton { "Print..." };

        [[nodiscard]] juce::Rectangle<int> staffArea() const;
        [[nodiscard]] float pxPerBeat() const;
        [[nodiscard]] float stringY (int string, int strings) const;
        [[nodiscard]] model::Note* findNote (model::Id);
        [[nodiscard]] std::vector<model::Note>* notesList();
        void writeFret (int fret);
        void moveString (int delta);
        void deleteSelected();
        void refreshButtons();
        void storeContext (model::Instrument&);
    };

    /** Print layers (ADR-0205): at least one must be on. Notation is listed but disabled in
        this build (the Guitar staff is not drawn yet), so tab and lyrics are what print. */
    struct GuitarPrintOptions
    {
        bool notation = false;
        bool tablature = true;
        bool lyrics = false;
        [[nodiscard]] bool any() const noexcept { return notation || tablature || lyrics; }
    };

    /** A4 page images at 150 dpi for the chosen layers: title and credit line, then the tab in
        systems of four bars with bar numbers repeated on each system, then the lyrics sheet
        (headings bold, blank lines kept) wrapped onto further pages. Dark on white. Empty when
        nothing is chosen. */
    [[nodiscard]] std::vector<juce::Image> renderGuitarPrint (const model::Project&, const model::Pattern*, model::Id instrument,
                                                              const model::fretboard::Tuning&, int capo, const GuitarPrintOptions&);

    /** Writes the pages to `file` through a temporary file, so a failed write never damages an
        existing file. */
    [[nodiscard]] core::Result writeGuitarPrintPdf (const juce::File&, const std::vector<juce::Image>& pages);
}
