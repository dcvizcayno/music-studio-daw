#pragma once

#include "../Theme.h"

namespace ms::ui
{
    /** Applies the design tokens to every stock JUCE control, so dialogs, menus and
        settings panels match the custom views. */
    class StudioLookAndFeel final : public juce::LookAndFeel_V4
    {
    public:
        StudioLookAndFeel();

        /** Re-reads the colour tokens after a look change. */
        void applyTokens();

        juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;

        void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool highlighted, bool down) override;
        juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
        void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool highlighted, bool down) override;

        void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
        void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float min, float max,
                               juce::Slider::SliderStyle, juce::Slider&) override;
        int getSliderThumbRadius (juce::Slider&) override { return 8; }
        juce::Label* createSliderTextBox (juce::Slider&) override;

        void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
        juce::Font getComboBoxFont (juce::ComboBox&) override { return font (type::body); }
        void positionComboBoxText (juce::ComboBox&, juce::Label&) override;

        void drawPopupMenuBackground (juce::Graphics&, int w, int h) override;
        void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>&, bool separator, bool active, bool highlighted,
                                bool ticked, bool hasSub, const juce::String& text, const juce::String& shortcut,
                                const juce::Drawable* icon, const juce::Colour* textColour) override;
        juce::Font getPopupMenuFont() override { return font (type::body); }
        void drawMenuBarBackground (juce::Graphics&, int w, int h, bool isMouseOverBar, juce::MenuBarComponent&) override;
        void drawMenuBarItem (juce::Graphics&, int w, int h, int itemIndex, const juce::String& text, bool isMouseOverItem,
                              bool isMenuOpen, bool isMouseOverBar, juce::MenuBarComponent&) override;
        juce::Font getMenuBarFont (juce::MenuBarComponent&, int, const juce::String&) override { return font (type::label); }
        int getMenuBarItemWidth (juce::MenuBarComponent& bar, int index, const juce::String& text) override
        {
            return static_cast<int> (juce::GlyphArrangement::getStringWidth (getMenuBarFont (bar, index, text), text)) + 20;
        }
        /** Room for the tick column, padding and submenu arrow that drawPopupMenuItem adds. */
        void getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardMenuItemHeight,
                                        int& idealWidth, int& idealHeight) override
        {
            juce::LookAndFeel_V4::getIdealPopupMenuItemSize (text, isSeparator, standardMenuItemHeight, idealWidth, idealHeight);
            if (! isSeparator)
                idealWidth += 36;
        }

        void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int w, int h, bool vertical,
                            int thumbStart, int thumbSize, bool over, bool down) override;
        int getDefaultScrollbarWidth() override { return 10; }

        void fillTextEditorBackground (juce::Graphics&, int w, int h, juce::TextEditor&) override;
        void drawTextEditorOutline (juce::Graphics&, int w, int h, juce::TextEditor&) override;

        juce::Rectangle<int> getTooltipBounds (const juce::String&, juce::Point<int>, juce::Rectangle<int>) override;
        void drawTooltip (juce::Graphics&, const juce::String&, int w, int h) override;

        void drawStretchableLayoutResizerBar (juce::Graphics&, int w, int h, bool vertical, bool over, bool dragging) override;
        juce::Font getLabelFont (juce::Label&) override { return font (type::body); }
        juce::Font getAlertWindowTitleFont() override { return font (type::title, Weight::semibold); }
        juce::Font getAlertWindowMessageFont() override { return font (type::body); }
        juce::Font getAlertWindowFont() override { return font (type::body); }

    private:
        float tooltipPointerX = 0.0f;   ///< where getTooltipBounds put the pointer, for drawTooltip
        bool tooltipBelow = false;
    };
}
