#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <map>
#include <string>
#include <vector>

namespace ms::mvs::ui
{
    enum class FontWeight { regular, medium, semibold };

    struct LookPalette
    {
        juce::String id;
        juce::String name;
        juce::String mood;
        bool dark = true;
        bool editorialHeadings = false;
        bool glow = false;
        float radius = 8.0f;
        float radiusSmall = 5.0f;

        juce::Colour canvas;
        juce::Colour panel;
        juce::Colour raised;
        juce::Colour control;
        juce::Colour controlHover;
        juce::Colour controlDown;
        juce::Colour hairline;
        juce::Colour line;
        juce::Colour lineStrong;
        juce::Colour text;
        juce::Colour textDim;
        juce::Colour textFaint;
        juce::Colour accent;
        juce::Colour accentSoft;
        juce::Colour onAccent;
        juce::Colour record;
        juce::Colour success;
        juce::Colour warning;
        juce::Colour danger;
        juce::Colour solo;
        juce::Colour meterLow;
        juce::Colour meterMid;
        juce::Colour meterHigh;
        juce::Colour meterTrack;
    };

    /** Returns all 14 built-in Looks matching Mr Music Studio. */
    [[nodiscard]] const std::vector<LookPalette>& allLooks();
    [[nodiscard]] const LookPalette& currentLook();
    [[nodiscard]] int currentLookIndex() noexcept;
    void setCurrentLook (int index);
    bool setCurrentLookById (const juce::String& id);

    /** Applies custom palette overrides on top of the active Look. */
    void applyCustomPalette (const std::map<juce::String, juce::Colour>& overrides);
    void clearCustomPalette();

    [[nodiscard]] juce::Font font (float height, FontWeight weight = FontWeight::regular);
    [[nodiscard]] juce::Font monoFont (float height);
    [[nodiscard]] juce::Font displayFont (float height);

    class MvsLookAndFeel : public juce::LookAndFeel_V4
    {
    public:
        MvsLookAndFeel();
        void syncWithCurrentLook();

        void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                               float sliderPosProportional, float rotaryStartAngle,
                               float rotaryEndAngle, juce::Slider& slider) override;

        void drawButtonBackground (juce::Graphics& g, juce::Button& button,
                                   const juce::Colour& backgroundColour,
                                   bool shouldDrawButtonAsHighlighted,
                                   bool shouldDrawButtonAsDown) override;

        void drawButtonText (juce::Graphics& g, juce::TextButton& button,
                             bool shouldDrawButtonAsHighlighted,
                             bool shouldDrawButtonAsDown) override;

        void drawComboBox (juce::Graphics& g, int width, int height, bool isButtonDown,
                           int buttonX, int buttonY, int buttonW, int buttonH,
                           juce::ComboBox& box) override;

        juce::Font getComboBoxFont (juce::ComboBox&) override { return font (12.0f, FontWeight::medium); }
        juce::Font getTextButtonFont (juce::TextButton&, int) override { return font (12.0f, FontWeight::medium); }
    };
}
