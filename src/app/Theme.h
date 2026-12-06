#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

/** Design tokens v0 (dark theme only). Phase 0 keeps these minimal; the full token set
    (light/dark, semantic colours, type scale) is a later Phase 0 deliverable.
    All spacing is on an 8 pt grid. */
namespace ms::ui::tokens
{
    namespace space
    {
        inline constexpr int xs = 4;
        inline constexpr int sm = 8;
        inline constexpr int md = 16;
        inline constexpr int lg = 24;
        inline constexpr int xl = 32;
    }

    namespace size
    {
        inline constexpr int controlHeight = 32;
        inline constexpr int meterWidth = 12;
        inline constexpr float cornerRadius = 6.0f;
    }

    namespace colour
    {
        inline const juce::Colour background   { 0xff16181d };
        inline const juce::Colour surface      { 0xff20232a };
        inline const juce::Colour textPrimary  { 0xffe8eaed };
        inline const juce::Colour textMuted    { 0xff9aa0a6 };
        inline const juce::Colour accent       { 0xff4f8cff };
        inline const juce::Colour record       { 0xffe5484d };
        inline const juce::Colour meterSafe    { 0xff3ecf8e };
        inline const juce::Colour meterWarn    { 0xfff5a524 };
        inline const juce::Colour meterClip    { 0xffe5484d };
    }

    namespace type
    {
        inline constexpr float body = 14.0f;
        inline constexpr float label = 12.0f;
        inline constexpr float heading = 18.0f;
    }
}
