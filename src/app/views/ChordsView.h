#pragma once

#include "ViewUtils.h"

#include <ms/model/Harmony.h>

namespace ms::app
{
    /** The Chords tab (ADR-0070): chord pads for the song key's seven degrees (triads or
        sevenths), a row borrowed from a parallel scale or mode, secondary dominants, a box to
        type any chord by name, and an inspector for the selected chord (quality, extensions,
        suspensions, added and altered notes, inversion, slash bass, secondary target and
        borrowed scale) with the notes it plays on a small keyboard. Clicking a pad adds that
        chord after the selected one on the chord lane and plays it; right-click replaces the
        selected chord. Make part writes a block-chord or bass part on any instrument; parts
        follow the lane until their notes are edited by hand. */
    class ChordsView final : public juce::Component, private Studio::Listener
    {
    public:
        explicit ChordsView (Studio&);
        ~ChordsView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

        /** A pad on screen: what it adds and where it is. */
        struct Pad
        {
            model::ChordSymbol chord;
            juce::Rectangle<float> bounds;
            int keyNumber = 0;   ///< 1..7 for the key's own chords, 0 for the others
        };
        [[nodiscard]] const std::vector<Pad>& pads() const noexcept { return padList; }

        /** Adds the chord typed in the box (Enter in the box). False when it is not a chord. */
        bool addTyped (const juce::String& text);

    private:
        void projectChanged() override { refresh(); }
        void selectionChanged() override { refresh(); }
        void refresh();
        void layoutPads();
        void paintInspector (juce::Graphics&, juce::Rectangle<int>);
        [[nodiscard]] const model::ChordSymbol* selected() const;
        [[nodiscard]] int padAt (juce::Point<float>) const;
        [[nodiscard]] int chipAt (juce::Point<float>) const;

        Studio& studio;
        std::vector<Pad> padList;
        int hoverPad = -1;
        bool sevenths = false;
        model::harmony::Borrow borrowFrom = model::harmony::Borrow::parallel;

        // Header
        ui::IconButton makePartButton { "Write a part from the chords on an instrument: block chords or a bass line", ui::icons::plus() };
        ui::IconButton updateButton { "Rewrite every part from the chords, also parts whose notes were edited by hand", ui::icons::redo() };
        ui::IconButton playButton { "Play the selected chord (Enter)", ui::icons::play() };
        juce::ComboBox lengthBox;
        juce::Label lengthLabel;

        // Palette
        ui::Segmented typeSwitch { { { "Triads", {}, "Three-note chords (1 to 7)" }, { "7ths", {}, "Seventh chords (Shift+1 to 7)" } } };
        std::unique_ptr<ui::Segmented> borrowSwitch;   // rebuilt when the key turns major or minor (names the parallel scale)
        juce::String borrowSwitchKey;
        juce::TextEditor typeBox;
        juce::Rectangle<int> paletteArea, inspectorArea;
        juce::Rectangle<float> keyRowLabel, borrowRowLabel, secondaryRowLabel, hintArea;

        // Inspector
        juce::ComboBox qualityBox, bassBox, targetBox, borrowBox;
        ui::Segmented sizeSwitch { { { "Triad", {}, "" }, { "7", {}, "" }, { "9", {}, "" }, { "11", {}, "" }, { "13", {}, "" } } };
        ui::Segmented inversionSwitch { { { "Auto", {}, "Smooth: the inversion that moves the fewest notes from the chord before" },
                                          { "Root", {}, "" }, { "1st", {}, "" }, { "2nd", {}, "" }, { "3rd", {}, "" } } };
        ui::IconButton deleteButton { "Delete the selected chord (Delete)", ui::icons::eraser() };
        struct Chip { std::uint16_t bit; const char* label; juce::Rectangle<float> bounds; };
        std::vector<Chip> chips;
        juce::Rectangle<int> keyboardArea, titleArea;
        std::array<juce::Rectangle<int>, 8> labelRows {};

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChordsView)
    };
}
