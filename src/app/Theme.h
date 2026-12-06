#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_gui_basics/juce_gui_basics.h>

/** Design tokens: the only place where colours, spacing, sizes and type live.
    Components never hardcode visual values; they ask for a token.

    Visual language (original, "studio graphite"):
    - Layered graphite surfaces, separated by 1 px hairlines instead of heavy borders.
    - One accent (violet) for focus, selection and the playhead; red only for record.
    - Content colours (tracks, patterns) come from the project palette and carry meaning.
    - 4 / 8 pt spacing grid, 6 px corner radius on controls, 4 px on clips.
    - Inter for UI text, JetBrains Mono for time and numbers (both SIL OFL 1.1). */
namespace ms::ui
{
    namespace colour
    {
        // Surfaces, darkest to lightest
        inline const juce::Colour canvas      { 0xff0c0e12 };  ///< behind everything, grid backgrounds
        inline const juce::Colour panel       { 0xff12151a };  ///< docked panels
        inline const juce::Colour raised      { 0xff181c22 };  ///< headers, toolbars
        inline const juce::Colour control     { 0xff20252d };  ///< buttons, fields
        inline const juce::Colour controlHover{ 0xff29303a };
        inline const juce::Colour controlDown { 0xff313946 };

        // Lines
        inline const juce::Colour hairline    { 0xff232830 };
        inline const juce::Colour line        { 0xff2d333d };
        inline const juce::Colour lineStrong  { 0xff3b4350 };

        // Text
        inline const juce::Colour text        { 0xffe8eaf0 };
        inline const juce::Colour textDim     { 0xffa0a8b6 };
        inline const juce::Colour textFaint   { 0xff667080 };

        // Semantic
        inline const juce::Colour accent      { 0xff8b7cff };
        inline const juce::Colour accentSoft  { 0x338b7cff };
        inline const juce::Colour playhead    { 0xffb7adff };
        inline const juce::Colour record      { 0xffff4d5e };
        inline const juce::Colour success     { 0xff3ddc97 };
        inline const juce::Colour warning     { 0xfff5b440 };
        inline const juce::Colour danger      { 0xffff5a5f };
        inline const juce::Colour mute        { 0xfff5b440 };
        inline const juce::Colour solo        { 0xff4fc3f7 };

        // Grids
        inline const juce::Colour gridBar     { 0xff2b313b };
        inline const juce::Colour gridBeat    { 0xff1d2128 };
        inline const juce::Colour gridStep    { 0xff161a20 };
        inline const juce::Colour blackKeyRow { 0xff0d1014 };
        inline const juce::Colour whiteKeyRow { 0xff171b22 };

        // Meters
        inline const juce::Colour meterLow    { 0xff3ddc97 };
        inline const juce::Colour meterMid    { 0xffe4d54a };
        inline const juce::Colour meterHigh   { 0xffff5a5f };
        inline const juce::Colour meterTrack  { 0xff0a0c0f };
    }

    namespace space
    {
        inline constexpr int xxs = 2;
        inline constexpr int xs = 4;
        inline constexpr int sm = 8;
        inline constexpr int md = 12;
        inline constexpr int lg = 16;
        inline constexpr int xl = 24;
        inline constexpr int xxl = 32;
    }

    namespace size
    {
        inline constexpr int transportHeight = 56;
        inline constexpr int panelHeaderHeight = 32;
        inline constexpr int statusBarHeight = 24;
        inline constexpr int browserWidth = 232;
        inline constexpr int trackHeaderWidth = 196;
        inline constexpr int trackHeight = 64;
        inline constexpr int rulerHeight = 28;
        inline constexpr int controlHeight = 28;
        inline constexpr int smallControl = 20;
        inline constexpr int stripWidth = 84;
        inline constexpr int rackRowHeight = 36;
        inline constexpr float radius = 6.0f;
        inline constexpr float radiusSmall = 4.0f;
    }

    namespace type
    {
        inline constexpr float caption = 11.0f;
        inline constexpr float label = 12.0f;
        inline constexpr float body = 13.0f;
        inline constexpr float title = 15.0f;
        inline constexpr float display = 22.0f;
    }

    enum class Weight { regular, medium, semibold };

    /** UI font (Inter). */
    [[nodiscard]] juce::Font font (float height, Weight = Weight::regular);
    /** Numbers and time (JetBrains Mono). */
    [[nodiscard]] juce::Font monoFont (float height);

    /** Shared drawing helpers so every surface is drawn the same way. */
    void drawPanelHeader (juce::Graphics&, juce::Rectangle<int> area, const juce::String& title);
    void drawSunkenField (juce::Graphics&, juce::Rectangle<float> area);
    [[nodiscard]] juce::Colour contentColour (std::uint32_t argb);
}
