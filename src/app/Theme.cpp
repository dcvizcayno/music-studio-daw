#include "Theme.h"

#include <BinaryData.h>

namespace ms::ui
{
    namespace
    {
        struct Typefaces
        {
            juce::Typeface::Ptr regular, medium, semibold, mono, display, music;

            Typefaces()
            {
                regular  = juce::Typeface::createSystemTypefaceFor (BinaryData::InterRegular_ttf, BinaryData::InterRegular_ttfSize);
                medium   = juce::Typeface::createSystemTypefaceFor (BinaryData::InterMedium_ttf, BinaryData::InterMedium_ttfSize);
                semibold = juce::Typeface::createSystemTypefaceFor (BinaryData::InterSemiBold_ttf, BinaryData::InterSemiBold_ttfSize);
                mono     = juce::Typeface::createSystemTypefaceFor (BinaryData::JetBrainsMonoMedium_ttf, BinaryData::JetBrainsMonoMedium_ttfSize);
                display  = juce::Typeface::createSystemTypefaceFor (BinaryData::InstrumentSerifRegular_ttf, BinaryData::InstrumentSerifRegular_ttfSize);
                music    = juce::Typeface::createSystemTypefaceFor (BinaryData::Bravura_otf, BinaryData::Bravura_otfSize);
            }
        };

        Typefaces& typefaces()
        {
            static Typefaces t;
            return t;
        }
    }

    juce::Font font (float height, Weight weight)
    {
        auto& t = typefaces();
        auto tf = weight == Weight::semibold ? t.semibold : weight == Weight::medium ? t.medium : t.regular;
        return juce::Font (juce::FontOptions (tf).withHeight (height));
    }

    juce::Font monoFont (float height)
    {
        return juce::Font (juce::FontOptions (typefaces().mono).withHeight (height));
    }

    juce::Font musicFont (float height)
    {
        return juce::Font (juce::FontOptions (typefaces().music).withHeight (height));
    }

    juce::Font displayFont (float height)
    {
        return juce::Font (juce::FontOptions (typefaces().display).withHeight (height));
    }

    void drawPanelHeader (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& title)
    {
        g.setColour (colour::raised);
        g.fillRect (area);
        g.setColour (colour::hairline);
        g.fillRect (area.removeFromBottom (1));
        if (currentLook().editorialHeadings)
        {
            g.setColour (colour::text);
            g.setFont (displayFont (type::title + 4.0f));
            const auto words = title.toLowerCase();
            g.drawText (words.substring (0, 1).toUpperCase() + words.substring (1), area.reduced (space::md, 0), juce::Justification::centredLeft);
            return;
        }
        g.setColour (colour::textDim);
        g.setFont (font (type::caption, Weight::semibold));
        g.drawText (title.toUpperCase(), area.reduced (space::md, 0), juce::Justification::centredLeft);
    }

    // ------------------------------------------------------------------------- looks
    namespace
    {
        using Map = std::map<juce::String, juce::Colour>;

        Look makeLook (juce::String id, juce::String name, juce::String mood, bool dark, bool editorial, float r, float rs, Map c, bool glow = false)
        {
            Look l;
            l.glow = glow;
            l.id = std::move (id);
            l.name = std::move (name);
            l.mood = std::move (mood);
            l.dark = dark;
            l.editorialHeadings = editorial;
            l.radius = r;
            l.radiusSmall = rs;
            l.colours = std::move (c);
            return l;
        }

        juce::Colour* tokenFor (const juce::String& name)
        {
            static const std::map<juce::String, juce::Colour*> tokens {
                { "canvas", &colour::canvas }, { "panel", &colour::panel }, { "raised", &colour::raised },
                { "control", &colour::control }, { "controlHover", &colour::controlHover }, { "controlDown", &colour::controlDown },
                { "hairline", &colour::hairline }, { "line", &colour::line }, { "lineStrong", &colour::lineStrong },
                { "text", &colour::text }, { "textDim", &colour::textDim }, { "textFaint", &colour::textFaint },
                { "accent", &colour::accent }, { "accentSoft", &colour::accentSoft }, { "onAccent", &colour::onAccent },
                { "playhead", &colour::playhead }, { "record", &colour::record }, { "success", &colour::success },
                { "warning", &colour::warning }, { "danger", &colour::danger }, { "mute", &colour::mute }, { "solo", &colour::solo },
                { "gridBar", &colour::gridBar }, { "gridBeat", &colour::gridBeat }, { "gridStep", &colour::gridStep },
                { "blackKeyRow", &colour::blackKeyRow }, { "whiteKeyRow", &colour::whiteKeyRow },
                { "meterLow", &colour::meterLow }, { "meterMid", &colour::meterMid }, { "meterHigh", &colour::meterHigh },
                { "meterTrack", &colour::meterTrack }, { "onContent", &colour::onContent },
                { "band1", &colour::band1 }, { "band2", &colour::band2 }, { "band3", &colour::band3 }, { "band4", &colour::band4 },
                { "band5", &colour::band5 }, { "band6", &colour::band6 }, { "band7", &colour::band7 } };
            const auto it = tokens.find (name);
            return it == tokens.end() ? nullptr : it->second;
        }

        size_t& currentIndex()
        {
            static size_t index = 0;
            return index;
        }
    }

    const std::vector<Look>& looks()
    {
        static const std::vector<Look> list {
            // The original dark studio look: layered graphite with a violet accent.
            makeLook ("studio-night", "Studio Night", "Layered graphite, one violet signal", true, false, 6.0f, 4.0f, {
                { "canvas", juce::Colour (0xff0c0e12) }, { "panel", juce::Colour (0xff12151a) }, { "raised", juce::Colour (0xff181c22) },
                { "control", juce::Colour (0xff20252d) }, { "controlHover", juce::Colour (0xff29303a) }, { "controlDown", juce::Colour (0xff313946) },
                { "hairline", juce::Colour (0xff232830) }, { "line", juce::Colour (0xff2d333d) }, { "lineStrong", juce::Colour (0xff3b4350) },
                { "text", juce::Colour (0xffe8eaf0) }, { "textDim", juce::Colour (0xffa0a8b6) }, { "textFaint", juce::Colour (0xff667080) },
                { "accent", juce::Colour (0xff8b7cff) }, { "accentSoft", juce::Colour (0x338b7cff) }, { "onAccent", juce::Colour (0xff0c0e12) },
                { "playhead", juce::Colour (0xffb7adff) }, { "record", juce::Colour (0xffff4d5e) }, { "success", juce::Colour (0xff3ddc97) },
                { "warning", juce::Colour (0xfff5b440) }, { "danger", juce::Colour (0xffff5a5f) }, { "mute", juce::Colour (0xfff5b440) },
                { "solo", juce::Colour (0xff4fc3f7) }, { "gridBar", juce::Colour (0xff2b313b) }, { "gridBeat", juce::Colour (0xff1d2128) },
                { "gridStep", juce::Colour (0xff161a20) }, { "blackKeyRow", juce::Colour (0xff0d1014) }, { "whiteKeyRow", juce::Colour (0xff171b22) },
                { "meterLow", juce::Colour (0xff3ddc97) }, { "meterMid", juce::Colour (0xffe4d54a) }, { "meterHigh", juce::Colour (0xffff5a5f) },
                { "meterTrack", juce::Colour (0xff0a0c0f) }, { "onContent", juce::Colour (0xff101216) },
                { "band1", juce::Colour (0xff7d6bff) }, { "band2", juce::Colour (0xffa98bff) }, { "band3", juce::Colour (0xff4f9dff) },
                { "band4", juce::Colour (0xff36cbe6) }, { "band5", juce::Colour (0xff4fd9a0) }, { "band6", juce::Colour (0xfff2c14e) },
                { "band7", juce::Colour (0xffff8a9e) } }),

            // Web-style light: warm paper surfaces, ink text, a single ember accent, editorial headings.
            makeLook ("paper-atelier", "Paper Atelier", "Warm paper, ink and a single ember", false, true, 10.0f, 6.0f, {
                { "canvas", juce::Colour (0xfff1ece3) }, { "panel", juce::Colour (0xfff8f5ef) }, { "raised", juce::Colour (0xfffffdf9) },
                { "control", juce::Colour (0xffede7dc) }, { "controlHover", juce::Colour (0xffe5ded1) }, { "controlDown", juce::Colour (0xffdbd3c4) },
                { "hairline", juce::Colour (0xffe3dccf) }, { "line", juce::Colour (0xffd6cebf) }, { "lineStrong", juce::Colour (0xffbfb5a3) },
                { "text", juce::Colour (0xff1e1a15) }, { "textDim", juce::Colour (0xff5e554a) }, { "textFaint", juce::Colour (0xff766c5c) },
                { "accent", juce::Colour (0xffc4471f) }, { "accentSoft", juce::Colour (0x29c4471f) }, { "onAccent", juce::Colour (0xffffffff) },
                { "playhead", juce::Colour (0xffc4471f) }, { "record", juce::Colour (0xffd62f3c) }, { "success", juce::Colour (0xff2e9e6a) },
                { "warning", juce::Colour (0xffb7790b) }, { "danger", juce::Colour (0xffcf3434) }, { "mute", juce::Colour (0xffb7790b) },
                { "solo", juce::Colour (0xff2d7fb0) }, { "gridBar", juce::Colour (0xffd4cbbb) }, { "gridBeat", juce::Colour (0xffe4ddd0) },
                { "gridStep", juce::Colour (0xffece6db) }, { "blackKeyRow", juce::Colour (0xffe8e1d5) }, { "whiteKeyRow", juce::Colour (0xfff6f2eb) },
                { "meterLow", juce::Colour (0xff2e9e6a) }, { "meterMid", juce::Colour (0xffd3a92a) }, { "meterHigh", juce::Colour (0xffd23c3c) },
                { "meterTrack", juce::Colour (0xffe2dacc) }, { "onContent", juce::Colour (0xff101216) },
                { "band1", juce::Colour (0xff5a49d6) }, { "band2", juce::Colour (0xff8565d6) }, { "band3", juce::Colour (0xff2f6fd0) },
                { "band4", juce::Colour (0xff13889e) }, { "band5", juce::Colour (0xff1f8a5f) }, { "band6", juce::Colour (0xffa8720c) },
                { "band7", juce::Colour (0xffc2405a) } }),

            // Web-style dark: deep moss with a lime signal, editorial headings.
            makeLook ("moss-signal", "Moss & Signal", "Deep moss with a lime signal", true, true, 10.0f, 6.0f, {
                { "canvas", juce::Colour (0xff0b1510) }, { "panel", juce::Colour (0xff0f1c15) }, { "raised", juce::Colour (0xff14241b) },
                { "control", juce::Colour (0xff1b2e23) }, { "controlHover", juce::Colour (0xff22392b) }, { "controlDown", juce::Colour (0xff2a4535) },
                { "hairline", juce::Colour (0xff1c2d23) }, { "line", juce::Colour (0xff26392e) }, { "lineStrong", juce::Colour (0xff34503f) },
                { "text", juce::Colour (0xffe9f2ea) }, { "textDim", juce::Colour (0xffa3b8a8) }, { "textFaint", juce::Colour (0xff7b9483) },
                { "accent", juce::Colour (0xffc5f03a) }, { "accentSoft", juce::Colour (0x2ec5f03a) }, { "onAccent", juce::Colour (0xff0b1510) },
                { "playhead", juce::Colour (0xffd8f77a) }, { "record", juce::Colour (0xffff5d5d) }, { "success", juce::Colour (0xff5fe39a) },
                { "warning", juce::Colour (0xfff2c14e) }, { "danger", juce::Colour (0xffff6464) }, { "mute", juce::Colour (0xfff2c14e) },
                { "solo", juce::Colour (0xff6fd3ff) }, { "gridBar", juce::Colour (0xff22362a) }, { "gridBeat", juce::Colour (0xff172820) },
                { "gridStep", juce::Colour (0xff12211a) }, { "blackKeyRow", juce::Colour (0xff0a140f) }, { "whiteKeyRow", juce::Colour (0xff132219) },
                { "meterLow", juce::Colour (0xff5fe39a) }, { "meterMid", juce::Colour (0xffe4d54a) }, { "meterHigh", juce::Colour (0xffff6464) },
                { "meterTrack", juce::Colour (0xff07100b) }, { "onContent", juce::Colour (0xff101216) },
                { "band1", juce::Colour (0xff7d6bff) }, { "band2", juce::Colour (0xffa98bff) }, { "band3", juce::Colour (0xff4f9dff) },
                { "band4", juce::Colour (0xff36cbe6) }, { "band5", juce::Colour (0xff4fd9a0) }, { "band6", juce::Colour (0xfff2c14e) },
                { "band7", juce::Colour (0xffff8a9e) } }),

            // Web-style light: white gallery walls, black type, one cobalt accent.
            makeLook ("gallery", "Gallery", "White walls, black type, one cobalt accent", false, true, 12.0f, 8.0f, {
                { "canvas", juce::Colour (0xfff3f3f1) }, { "panel", juce::Colour (0xffffffff) }, { "raised", juce::Colour (0xffffffff) },
                { "control", juce::Colour (0xfff0f0ed) }, { "controlHover", juce::Colour (0xffe7e7e3) }, { "controlDown", juce::Colour (0xffdcdcd7) },
                { "hairline", juce::Colour (0xffe6e6e2) }, { "line", juce::Colour (0xffd9d9d4) }, { "lineStrong", juce::Colour (0xffbdbdb7) },
                { "text", juce::Colour (0xff111111) }, { "textDim", juce::Colour (0xff55554f) }, { "textFaint", juce::Colour (0xff6e6e68) },
                { "accent", juce::Colour (0xff2b59ff) }, { "accentSoft", juce::Colour (0x262b59ff) }, { "onAccent", juce::Colour (0xffffffff) },
                { "playhead", juce::Colour (0xff2b59ff) }, { "record", juce::Colour (0xffe5383b) }, { "success", juce::Colour (0xff1f9d61) },
                { "warning", juce::Colour (0xffb5780a) }, { "danger", juce::Colour (0xffd93636) }, { "mute", juce::Colour (0xffb5780a) },
                { "solo", juce::Colour (0xff1e78c8) }, { "gridBar", juce::Colour (0xffd9d9d4) }, { "gridBeat", juce::Colour (0xffe9e9e5) },
                { "gridStep", juce::Colour (0xfff1f1ee) }, { "blackKeyRow", juce::Colour (0xffecece8) }, { "whiteKeyRow", juce::Colour (0xfffafaf8) },
                { "meterLow", juce::Colour (0xff1f9d61) }, { "meterMid", juce::Colour (0xffd3a92a) }, { "meterHigh", juce::Colour (0xffd93636) },
                { "meterTrack", juce::Colour (0xffe4e4e0) }, { "onContent", juce::Colour (0xff101216) },
                { "band1", juce::Colour (0xff5a49d6) }, { "band2", juce::Colour (0xff8565d6) }, { "band3", juce::Colour (0xff2f6fd0) },
                { "band4", juce::Colour (0xff13889e) }, { "band5", juce::Colour (0xff1f8a5f) }, { "band6", juce::Colour (0xffa8720c) },
                { "band7", juce::Colour (0xffc2405a) } }),

            // Neon dark (ADR-0077): deep ink surfaces, outlines that glow softly in their content
            // colour, and one cyan signal for what is live.
            makeLook ("afterglow", "Afterglow", "Deep ink, soft glowing outlines, one cyan signal", true, false, 12.0f, 8.0f, {
                { "canvas", juce::Colour (0xff060a14) }, { "panel", juce::Colour (0xff0a1020) }, { "raised", juce::Colour (0xff0f182c) },
                { "control", juce::Colour (0xff14203a) }, { "controlHover", juce::Colour (0xff1b2a4a) }, { "controlDown", juce::Colour (0xff22345a) },
                { "hairline", juce::Colour (0xff16223a) }, { "line", juce::Colour (0xff22324f) }, { "lineStrong", juce::Colour (0xff2f4468) },
                { "text", juce::Colour (0xffecf3ff) }, { "textDim", juce::Colour (0xffa9b8d4) }, { "textFaint", juce::Colour (0xff6f81a3) },
                { "accent", juce::Colour (0xff3ee0ff) }, { "accentSoft", juce::Colour (0x2e3ee0ff) }, { "onAccent", juce::Colour (0xff041018) },
                { "playhead", juce::Colour (0xff8bedff) }, { "record", juce::Colour (0xffff5470) }, { "success", juce::Colour (0xff4fe0a2) },
                { "warning", juce::Colour (0xffffd166) }, { "danger", juce::Colour (0xffff6f86) }, { "mute", juce::Colour (0xffffd166) },
                { "solo", juce::Colour (0xffa98bff) }, { "gridBar", juce::Colour (0xff1a2844) }, { "gridBeat", juce::Colour (0xff111b30) },
                { "gridStep", juce::Colour (0xff0d1526) }, { "blackKeyRow", juce::Colour (0xff070c18) }, { "whiteKeyRow", juce::Colour (0xff0f182c) },
                { "meterLow", juce::Colour (0xff4fe0a2) }, { "meterMid", juce::Colour (0xffffd166) }, { "meterHigh", juce::Colour (0xffff6f86) },
                { "meterTrack", juce::Colour (0xff040811) }, { "onContent", juce::Colour (0xff101216) },
                { "band1", juce::Colour (0xff7d6bff) }, { "band2", juce::Colour (0xffa98bff) }, { "band3", juce::Colour (0xff4f9dff) },
                { "band4", juce::Colour (0xff36cbe6) }, { "band5", juce::Colour (0xff4fd9a0) }, { "band6", juce::Colour (0xfff2c14e) },
                { "band7", juce::Colour (0xffff8a9e) } }, true),
        };
        return list;
    }

    const Look& currentLook() { return looks()[currentIndex()]; }

    void applyLook (const juce::String& id)
    {
        size_t index = 0;
        for (size_t i = 0; i < looks().size(); ++i)
            if (looks()[i].id == id)
                index = i;
        currentIndex() = index;

        const auto& base = looks().front();
        const auto& look = looks()[index];
        for (const auto& [name, value] : base.colours)
            if (auto* token = tokenFor (name))
                *token = look.colours.count (name) > 0 ? look.colours.at (name) : value;
        size::radius = look.radius;
        size::radiusSmall = look.radiusSmall;
    }

    void drawSunkenField (juce::Graphics& g, juce::Rectangle<float> area)
    {
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (area, size::radius);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (area.reduced (0.5f), size::radius, 1.0f);
    }

    void drawCard (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour outline, float radius)
    {
        if (currentLook().glow && ! area.isEmpty())
        {
            juce::Path p;
            p.addRoundedRectangle (area, radius);
            juce::DropShadow (outline.withMultipliedAlpha (0.35f), 14, {}).drawForPath (g, p);
        }
        g.setColour (colour::raised);
        g.fillRoundedRectangle (area, radius);
        g.setColour (currentLook().glow ? outline.withMultipliedAlpha (0.75f) : outline);
        g.drawRoundedRectangle (area.reduced (0.5f), radius, 1.0f);
    }

    const juce::Colour& bandColour (int band) noexcept
    {
        static const juce::Colour* const bands[] { &colour::band1, &colour::band2, &colour::band3, &colour::band4,
                                                   &colour::band5, &colour::band6, &colour::band7 };
        return *bands[juce::jlimit (0, 6, band)];
    }

    juce::Colour contentColour (std::uint32_t argb)
    {
        return juce::Colour (argb);
    }
}
