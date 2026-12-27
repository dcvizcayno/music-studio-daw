#pragma once

#include <optional>

#include "../Theme.h"
#include "Tooltip.h"

#include <functional>

namespace ms::ui
{
    /** Vector icons drawn in a 24 x 24 box (original artwork, no icon font). */
    namespace icons
    {
        juce::Path play();
        juce::Path stop();
        juce::Path record();
        juce::Path toStart();
        juce::Path loop();
        juce::Path metronome();
        juce::Path plus();
        juce::Path minus();
        juce::Path follow();
        juce::Path folder();
        juce::Path save();
        juce::Path exportAudio();
        juce::Path undo();
        juce::Path redo();
        juce::Path browser();
        juce::Path arrange();
        juce::Path steps();
        juce::Path piano();
        juce::Path mixer();
        juce::Path gear();
        juce::Path wave();
        juce::Path plug();
        juce::Path drum();
        juce::Path keys();
        juce::Path search();
        juce::Path star();      ///< a starred (favourite) item: fill it when starred, stroke it when not
        juce::Path magnet();
        juce::Path sparkle();   ///< the co-producer
        juce::Path send();
        juce::Path look();      ///< appearance / theme
        juce::Path split();     ///< the split (blade) tool
        juce::Path quantize();  ///< notes snapping to grid lines
        juce::Path punch();     ///< recording options: a dot between punch brackets
        juce::Path takes();     ///< stacked take lanes, one picked
        juce::Path pads();      ///< the looper: a grid of pads
        juce::Path score();     ///< sheet music: staff lines and a note
        juce::Path routing();   ///< routing: two sources cabled into one node
        juce::Path pointer();   ///< the smart (move, trim, fade) tool
        juce::Path range();     ///< the range (time selection) tool
        juce::Path pen();       ///< draw clips
        juce::Path eraser();    ///< erase clips
        juce::Path ripple();    ///< ripple editing: later clips follow
        juce::Path history();   ///< earlier chats: a clock face with a turning arrow
        juce::Path details();   ///< show tool details: angle brackets around a line
        juce::Path noteTools(); ///< piano roll tools: notes fanning out from one (chop, arpeggiate, strum ...)
        juce::Path chords();    ///< chords: three stacked note heads on one stem
        juce::Path noteColour();///< note colour (group): a note with a colour dot
        juce::Path lyrics();    ///< lyrics: lines of text with a speech tail

        // Guided workflow icons (ADR-0077): line icons on the 24 px grid, 1.6 px stroke.
        juce::Path guide();     ///< guides: a compass
        juce::Path listen();    ///< headphones
        juce::Path correct();   ///< an EQ curve with one node
        juce::Path control();   ///< a compressor's bending transfer curve
        juce::Path limit();     ///< a wave under a dashed ceiling
        juce::Path measure();   ///< loudness bars under a line
        juce::Path verify();    ///< a shield with a tick
        juce::Path exportFile();///< a page with a down arrow
        juce::Path mono();      ///< left and right folding into one line
        juce::Path reference(); ///< two short waves, A and B
        juce::Path stage();     ///< a half circle stage with a listener dot
        juce::Path eqCurve();   ///< a level line with a bump and a dip (Frequency view)
        juce::Path clash();     ///< two overlapping bumps
        juce::Path check();     ///< a tick
        juce::Path alert();     ///< an exclamation mark
        juce::Path sine();
        juce::Path triangle();
        juce::Path square();
        juce::Path saw();
        juce::Path pulse();
        juce::Path noise();
        juce::Path envelope();  ///< an ADSR outline
        juce::Path lfo();       ///< a slow wave with a turning arrow
        juce::Path filter();    ///< a low-pass slope
        juce::Path tempo();     ///< a metronome body
        juce::Path sections();  ///< three blocks in a row: song sections
        juce::Path fretboard(); ///< guitar neck: strings, frets and a dot inlay (ADR-0130)
        juce::Path starter();   ///< song starter / rhythm pulse: 4 rhythmic bars with an accent spark (ADR-0133)
    }

    /** Square or wide button with a vector icon and optional label. Toggleable. */
    class IconButton final : public juce::Button
    {
    public:
        /** onColour must be a colour token (colour::accent, colour::record...), so the button
            follows look changes; a temporary colour does not compile. */
        IconButton (const juce::String& name, juce::Path icon, const juce::Colour& onColour = colour::accent);
        IconButton (const juce::String&, juce::Path, juce::Colour&&) = delete;

        void setIcon (juce::Path newIcon) { icon = std::move (newIcon); repaint(); }
        void setLabel (const juce::String& newLabel) { label = newLabel; repaint(); }
        void setOnColour (const juce::Colour& token) { onColour = &token; repaint(); }
        void setFilledStyle (bool shouldFill) { filled = shouldFill; repaint(); }
        void setFlat (bool shouldBeFlat) { flat = shouldBeFlat; repaint(); }

        void paintButton (juce::Graphics&, bool highlighted, bool down) override;

    private:
        juce::Path icon;
        juce::String label;
        const juce::Colour* onColour;
        bool filled = true;
        bool flat = false;
    };

    /** The draggable bar between the arrangement and the dock (ADR-0087): a grip in the middle
        shows it can be dragged; double-click and the end of a drag are reported. */
    class SplitBar final : public juce::StretchableLayoutResizerBar, public juce::SettableTooltipClient
    {
    public:
        SplitBar (juce::StretchableLayoutManager* layout, int itemIndex)
            : juce::StretchableLayoutResizerBar (layout, itemIndex, false)
        {
            setTooltip ("Dock size: drag to resize the dock. Double-click: the dock fills the room, or goes back");
        }

        std::function<void()> onDoubleClick, onMoved;

        void paint (juce::Graphics&) override;
        void hasBeenMoved() override
        {
            juce::StretchableLayoutResizerBar::hasBeenMoved();
            moved = true;
        }
        void mouseUp (const juce::MouseEvent& e) override
        {
            juce::StretchableLayoutResizerBar::mouseUp (e);
            if (moved && onMoved)
                onMoved();
            moved = false;
        }
        void mouseDoubleClick (const juce::MouseEvent&) override { if (onDoubleClick) onDoubleClick(); }

    private:
        bool moved = false;
    };

    /** Small text toggle, for M / S / R buttons on tracks and strips. */
    class PillToggle final : public juce::Button
    {
    public:
        PillToggle (const juce::String& labelText, const juce::Colour& onColourToken);
        PillToggle (const juce::String&, juce::Colour&&) = delete;
        void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    private:
        const juce::Colour* onColour;
    };

    /** True on/off pill switch with moving thumb (left=off, right=on, UI framework v5 / ADR-0195).
        Distinct active fill + monochrome-legible thumb position/ring + Space/Enter + visible focus. */
    class PillSwitch final : public juce::Button
    {
    public:
        PillSwitch (const juce::String& onLabel,
                    const juce::String& offLabel = {},
                    const juce::Colour& onColourToken = colour::accent);
        PillSwitch (const juce::String&, const juce::String&, juce::Colour&&) = delete;

        void setLabels (const juce::String& onText, const juce::String& offText);
        /** When true, renders the v5 framed header switch card (label on left, 35x20 moving-thumb pill on right). */
        void setFramedRightThumb (bool framed) noexcept { framedRightThumb = framed; repaint(); }
        [[nodiscard]] bool isFramedRightThumb() const noexcept { return framedRightThumb; }
        void paintButton (juce::Graphics&, bool highlighted, bool down) override;
        bool keyPressed (const juce::KeyPress&) override;
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

    private:
        juce::String labelOn, labelOff;
        const juce::Colour* onColour;
        bool framedRightThumb = false;
    };

    /** Stereo peak meter with decay and peak hold. Call setLevels() from a UI timer. */
    class LevelMeter final : public juce::Component
    {
    public:
        explicit LevelMeter (bool showScale = false) : scale (showScale) {}
        void setLevels (float left, float right);
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override { holdL = holdR = 0.0f; clipped = false; repaint(); }

    private:
        static float toPosition (float gain) noexcept;
        void drawBar (juce::Graphics&, juce::Rectangle<float>, float level, float hold) const;
        float levelL = 0.0f, levelR = 0.0f, holdL = 0.0f, holdR = 0.0f;
        int holdTicksL = 0, holdTicksR = 0;
        bool clipped = false;
        bool scale = false;
    };

    /** Rotary knob with sensible defaults (drag up/down, Shift precision, arrow keys, double-click reset). */
    class Knob final : public juce::Slider
    {
    public:
        Knob (double min, double max, double defaultValue, const juce::Colour& fillToken = colour::accent);
        Knob (double, double, double, juce::Colour&&) = delete;
        void lookAndFeelChanged() override { setColour (juce::Slider::rotarySliderFillColourId, *fill); }
        bool keyPressed (const juce::KeyPress&) override;
        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (std::abs (w.deltaY) < 1.0e-5f && std::abs (w.deltaX) < 1.0e-5f)
                return;
            juce::Slider::mouseWheelMove (e, w);
        }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }
    private:
        const juce::Colour* fill;
    };

    /** A number you drag vertically or double-click to type (BPM, bars). */
    class DragNumber final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        DragNumber (double min, double max, double step, int decimals);

        void setValue (double v, bool notify = false);
        [[nodiscard]] double getValue() const noexcept { return value; }
        void setSuffix (const juce::String& s) { suffix = s; repaint(); }
        void setCaption (const juce::String& s) { caption = s; repaint(); }

        std::function<void (double)> onChange;
        std::function<void()> onGestureStart;
        std::function<void()> onRightClick;   ///< right-click (or Ctrl-click on a Mac): a menu of extras

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

        /** Click (without dragging) or double-click: type the value. Enter or leaving the box
            sets it, Esc cancels. */
        void showEditor();
        [[nodiscard]] bool isEditing() const noexcept { return editor != nullptr; }
        /** The number in typed text ("128", "128,5", "128 bpm"), or nothing when there is none. */
        [[nodiscard]] static std::optional<double> parse (const juce::String&);

    private:
        double min, max, step, value = 0.0, dragStartValue = 0.0;
        int decimals;
        juce::String suffix, caption;
        std::unique_ptr<juce::TextEditor> editor;
        bool gestureStarted = false, closing = false;
    };

    /** Segmented control used for view switching. */
    class Segmented final : public juce::Component, public juce::TooltipClient, public tooltip::Titled
    {
    public:
        struct Item { juce::String label; juce::Path icon; juce::String tooltip; };
        explicit Segmented (std::vector<Item> items);

        void setSelected (int index, bool notify = false);
        [[nodiscard]] int getSelected() const noexcept { return selected; }
        /** Icons only (each item's label moves into its tooltip); items without an icon keep their label. */
        void setCompact (bool c) { if (compact != c) { compact = c; repaint(); } }
        /** When true, fills the active segment SOLID with `colour::accent` and bold `colour::onAccent` text (v5 A|B & mode selectors). */
        void setAccentSelected (bool solidAccent) { if (accentSelected != solidAccent) { accentSelected = solidAccent; repaint(); } }
        [[nodiscard]] bool isAccentSelected() const noexcept { return accentSelected; }
        std::function<void (int)> onChange;

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
        bool keyPressed (const juce::KeyPress&) override;
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }
        juce::String getTooltip() override;
        /** The segment under the mouse, unless its label is only a symbol or a letter. */
        juce::String getTooltipTitle() override;

    private:
        int indexAt (juce::Point<int>) const;
        /** Segment i's area: equal widths, or widths that follow the labels when a text-only label would not fit. */
        [[nodiscard]] juce::Rectangle<float> cellArea (int i) const;
        std::vector<Item> items;
        int selected = 0, hover = -1;
        bool compact = false;
        bool accentSelected = false;
    };

    /** Fills an icon path into a box, keeping proportions. */
    void drawIcon (juce::Graphics&, const juce::Path& icon, juce::Rectangle<float> box, juce::Colour, bool filled = true);

    /** dB text for a linear gain (e.g. "-6.0", "-inf"). */
    [[nodiscard]] juce::String gainToDbText (float gain);
}
