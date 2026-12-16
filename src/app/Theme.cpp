#include "Theme.h"

#include <ms/model/Palette.h>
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

        Look& activeLookStorage()
        {
            static Look active;
            return active;
        }

        bool& activeLookCustom()
        {
            static bool flag = false;
            return flag;
        }

        size_t& currentIndex()
        {
            static size_t index = 0;
            return index;
        }
    }

    namespace
    {
        const std::vector<Look>& builtInLooksImmutable()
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

                // Review 1 looks (ADR-0097): plum dusk surfaces and one rose signal.
                makeLook ("dusk-rose", "Dusk Rose", "Plum dusk with a rose signal", true, false, 8.0f, 5.0f, {
                    { "canvas", juce::Colour (0xff16101a) }, { "panel", juce::Colour (0xff1e1622) }, { "raised", juce::Colour (0xff261e2a) },
                    { "control", juce::Colour (0xff2e2631) }, { "controlHover", juce::Colour (0xff38313b) }, { "controlDown", juce::Colour (0xff433c46) },
                    { "hairline", juce::Colour (0xff2e2631) }, { "line", juce::Colour (0xff39323d) }, { "lineStrong", juce::Colour (0xff4b454e) },
                    { "text", juce::Colour (0xfff3e9f0) }, { "textDim", juce::Colour (0xffa89fa8) }, { "textFaint", juce::Colour (0xff7e757f) },
                    { "accent", juce::Colour (0xffff8fb1) }, { "accentSoft", juce::Colour (0x33ff8fb1) }, { "onAccent", juce::Colour (0xff000000) },
                    { "playhead", juce::Colour (0xffffb1c8) }, { "record", juce::Colour (0xffff4d5e) }, { "success", juce::Colour (0xff3ddc97) },
                    { "warning", juce::Colour (0xfff5b440) }, { "danger", juce::Colour (0xffff5a5f) }, { "mute", juce::Colour (0xfff5b440) },
                    { "solo", juce::Colour (0xff4fc3f7) }, { "gridBar", juce::Colour (0xff352d38) }, { "gridBeat", juce::Colour (0xff29222d) },
                    { "gridStep", juce::Colour (0xff241c28) }, { "blackKeyRow", juce::Colour (0xff130e16) }, { "whiteKeyRow", juce::Colour (0xff261e2a) },
                    { "meterLow", juce::Colour (0xff3ddc97) }, { "meterMid", juce::Colour (0xffe4d54a) }, { "meterHigh", juce::Colour (0xffff5a5f) },
                    { "meterTrack", juce::Colour (0xff0f0b12) }, { "onContent", juce::Colour (0xff101216) }, { "band1", juce::Colour (0xff7d6bff) },
                    { "band2", juce::Colour (0xffa98bff) }, { "band3", juce::Colour (0xff4f9dff) }, { "band4", juce::Colour (0xff36cbe6) },
                    { "band5", juce::Colour (0xff4fd9a0) }, { "band6", juce::Colour (0xfff2c14e) }, { "band7", juce::Colour (0xffff8a9e) } }),
                makeLook ("sea-glass", "Sea Glass", "Deep teal water, one sea-glass green", true, false, 8.0f, 5.0f, {
                    { "canvas", juce::Colour (0xff0b1517) }, { "panel", juce::Colour (0xff11201f) }, { "raised", juce::Colour (0xff192827) },
                    { "control", juce::Colour (0xff22302f) }, { "controlHover", juce::Colour (0xff2d3a39) }, { "controlDown", juce::Colour (0xff384544) },
                    { "hairline", juce::Colour (0xff22302f) }, { "line", juce::Colour (0xff2e3b3a) }, { "lineStrong", juce::Colour (0xff414d4c) },
                    { "text", juce::Colour (0xffe4f2ef) }, { "textDim", juce::Colour (0xff9aa9a6) }, { "textFaint", juce::Colour (0xff707e7d) },
                    { "accent", juce::Colour (0xff5fe3c0) }, { "accentSoft", juce::Colour (0x335fe3c0) }, { "onAccent", juce::Colour (0xff000000) },
                    { "playhead", juce::Colour (0xff8febd3) }, { "record", juce::Colour (0xffff4d5e) }, { "success", juce::Colour (0xff3ddc97) },
                    { "warning", juce::Colour (0xfff5b440) }, { "danger", juce::Colour (0xffff5a5f) }, { "mute", juce::Colour (0xfff5b440) },
                    { "solo", juce::Colour (0xff4fc3f7) }, { "gridBar", juce::Colour (0xff293635) }, { "gridBeat", juce::Colour (0xff1d2b2a) },
                    { "gridStep", juce::Colour (0xff172625) }, { "blackKeyRow", juce::Colour (0xff091214) }, { "whiteKeyRow", juce::Colour (0xff192827) },
                    { "meterLow", juce::Colour (0xff3ddc97) }, { "meterMid", juce::Colour (0xffe4d54a) }, { "meterHigh", juce::Colour (0xffff5a5f) },
                    { "meterTrack", juce::Colour (0xff080f10) }, { "onContent", juce::Colour (0xff101216) }, { "band1", juce::Colour (0xff7d6bff) },
                    { "band2", juce::Colour (0xffa98bff) }, { "band3", juce::Colour (0xff4f9dff) }, { "band4", juce::Colour (0xff36cbe6) },
                    { "band5", juce::Colour (0xff4fd9a0) }, { "band6", juce::Colour (0xfff2c14e) }, { "band7", juce::Colour (0xffff8a9e) } }),
                makeLook ("ember", "Ember", "Charcoal and a warm ember orange", true, false, 8.0f, 5.0f, {
                    { "canvas", juce::Colour (0xff140d0a) }, { "panel", juce::Colour (0xff1d1410) }, { "raised", juce::Colour (0xff251c18) },
                    { "control", juce::Colour (0xff2d2421) }, { "controlHover", juce::Colour (0xff382f2c) }, { "controlDown", juce::Colour (0xff423a37) },
                    { "hairline", juce::Colour (0xff2d2421) }, { "line", juce::Colour (0xff38302d) }, { "lineStrong", juce::Colour (0xff4a4340) },
                    { "text", juce::Colour (0xfff6ebe2) }, { "textDim", juce::Colour (0xffaaa099) }, { "textFaint", juce::Colour (0xff7f756e) },
                    { "accent", juce::Colour (0xffff9a4d) }, { "accentSoft", juce::Colour (0x33ff9a4d) }, { "onAccent", juce::Colour (0xff000000) },
                    { "playhead", juce::Colour (0xffffb882) }, { "record", juce::Colour (0xffff4d5e) }, { "success", juce::Colour (0xff3ddc97) },
                    { "warning", juce::Colour (0xfff5b440) }, { "danger", juce::Colour (0xffff5a5f) }, { "mute", juce::Colour (0xfff5b440) },
                    { "solo", juce::Colour (0xff4fc3f7) }, { "gridBar", juce::Colour (0xff342c28) }, { "gridBeat", juce::Colour (0xff28201c) },
                    { "gridStep", juce::Colour (0xff231a16) }, { "blackKeyRow", juce::Colour (0xff110b09) }, { "whiteKeyRow", juce::Colour (0xff251c18) },
                    { "meterLow", juce::Colour (0xff3ddc97) }, { "meterMid", juce::Colour (0xffe4d54a) }, { "meterHigh", juce::Colour (0xffff5a5f) },
                    { "meterTrack", juce::Colour (0xff0e0907) }, { "onContent", juce::Colour (0xff101216) }, { "band1", juce::Colour (0xff7d6bff) },
                    { "band2", juce::Colour (0xffa98bff) }, { "band3", juce::Colour (0xff4f9dff) }, { "band4", juce::Colour (0xff36cbe6) },
                    { "band5", juce::Colour (0xff4fd9a0) }, { "band6", juce::Colour (0xfff2c14e) }, { "band7", juce::Colour (0xffff8a9e) } }),
                makeLook ("linen", "Linen", "Natural linen with a forest green signal", false, false, 8.0f, 5.0f, {
                    { "canvas", juce::Colour (0xfff4f1ea) }, { "panel", juce::Colour (0xfffbf9f4) }, { "raised", juce::Colour (0xfffdfdfb) },
                    { "control", juce::Colour (0xffeeede8) }, { "controlHover", juce::Colour (0xffe4e4df) }, { "controlDown", juce::Colour (0xffdbdad5) },
                    { "hairline", juce::Colour (0xffe7e5e0) }, { "line", juce::Colour (0xffdad9d4) }, { "lineStrong", juce::Colour (0xffbfbdb9) },
                    { "text", juce::Colour (0xff1b1d1a) }, { "textDim", juce::Colour (0xff696a66) }, { "textFaint", juce::Colour (0xff8f8f8b) },
                    { "accent", juce::Colour (0xff2f6f4f) }, { "accentSoft", juce::Colour (0x292f6f4f) }, { "onAccent", juce::Colour (0xffffffff) },
                    { "playhead", juce::Colour (0xff2f6f4f) }, { "record", juce::Colour (0xffd62f3c) }, { "success", juce::Colour (0xff2e9e6a) },
                    { "warning", juce::Colour (0xffb7790b) }, { "danger", juce::Colour (0xffcf3434) }, { "mute", juce::Colour (0xffb7790b) },
                    { "solo", juce::Colour (0xff2d7fb0) }, { "gridBar", juce::Colour (0xffd8d6d2) }, { "gridBeat", juce::Colour (0xffe9e8e3) },
                    { "gridStep", juce::Colour (0xfff2f0eb) }, { "blackKeyRow", juce::Colour (0xffeeede8) }, { "whiteKeyRow", juce::Colour (0xfffdfbf8) },
                    { "meterLow", juce::Colour (0xff2e9e6a) }, { "meterMid", juce::Colour (0xffd3a92a) }, { "meterHigh", juce::Colour (0xffd23c3c) },
                    { "meterTrack", juce::Colour (0xffe2e0dc) }, { "onContent", juce::Colour (0xff101216) }, { "band1", juce::Colour (0xff5a49d6) },
                    { "band2", juce::Colour (0xff8565d6) }, { "band3", juce::Colour (0xff2f6fd0) }, { "band4", juce::Colour (0xff13889e) },
                    { "band5", juce::Colour (0xff1f8a5f) }, { "band6", juce::Colour (0xffa8720c) }, { "band7", juce::Colour (0xffc2405a) } }),
                makeLook ("high-contrast", "High Contrast", "Black, white and one yellow signal", true, false, 8.0f, 5.0f, {
                    { "canvas", juce::Colour (0xff000000) }, { "panel", juce::Colour (0xff0a0a0a) }, { "raised", juce::Colour (0xff131313) },
                    { "control", juce::Colour (0xff1b1b1b) }, { "controlHover", juce::Colour (0xff2a2a2a) }, { "controlDown", juce::Colour (0xff383838) },
                    { "hairline", juce::Colour (0xff3a3a3a) }, { "line", juce::Colour (0xff555555) }, { "lineStrong", juce::Colour (0xff8a8a8a) },
                    { "text", juce::Colour (0xffffffff) }, { "textDim", juce::Colour (0xffd6d6d6) }, { "textFaint", juce::Colour (0xffa8a8a8) },
                    { "accent", juce::Colour (0xffffd400) }, { "accentSoft", juce::Colour (0x33ffd400) }, { "onAccent", juce::Colour (0xff000000) },
                    { "playhead", juce::Colour (0xffffe14d) }, { "record", juce::Colour (0xffff4d5e) }, { "success", juce::Colour (0xff3ddc97) },
                    { "warning", juce::Colour (0xfff5b440) }, { "danger", juce::Colour (0xffff5a5f) }, { "mute", juce::Colour (0xfff5b440) },
                    { "solo", juce::Colour (0xff4fc3f7) }, { "gridBar", juce::Colour (0xff3a3a3a) }, { "gridBeat", juce::Colour (0xff262626) },
                    { "gridStep", juce::Colour (0xff181818) }, { "blackKeyRow", juce::Colour (0xff000000) }, { "whiteKeyRow", juce::Colour (0xff131313) },
                    { "meterLow", juce::Colour (0xff3ddc97) }, { "meterMid", juce::Colour (0xffe4d54a) }, { "meterHigh", juce::Colour (0xffff5a5f) },
                    { "meterTrack", juce::Colour (0xff000000) }, { "onContent", juce::Colour (0xff101216) }, { "band1", juce::Colour (0xff7d6bff) },
                    { "band2", juce::Colour (0xffa98bff) }, { "band3", juce::Colour (0xff4f9dff) }, { "band4", juce::Colour (0xff36cbe6) },
                    { "band5", juce::Colour (0xff4fd9a0) }, { "band6", juce::Colour (0xfff2c14e) }, { "band7", juce::Colour (0xffff8a9e) } }),

                // v4 Looks (ADR-0194): Porcelain + three softened light variants.
                makeLook ("porcelain", "Porcelain", "Warm porcelain surface with deep teal signal", false, false, 8.0f, 5.0f, {
                    { "canvas", juce::Colour (0xfff6f5ef) }, { "panel", juce::Colour (0xfffffef9) }, { "raised", juce::Colour (0xffffffff) },
                    { "control", juce::Colour (0xffefeee8) }, { "controlHover", juce::Colour (0xffe5e4dd) }, { "controlDown", juce::Colour (0xffdad9d1) },
                    { "hairline", juce::Colour (0xffe6e5de) }, { "line", juce::Colour (0xffd6d5cd) }, { "lineStrong", juce::Colour (0xffb2b3ac) },
                    { "text", juce::Colour (0xff17292c) }, { "textDim", juce::Colour (0xff4a5e61) }, { "textFaint", juce::Colour (0xff64777a) },
                    { "accent", juce::Colour (0xff086e68) }, { "accentSoft", juce::Colour (0x29086e68) }, { "onAccent", juce::Colour (0xffffffff) },
                    { "playhead", juce::Colour (0xff086e68) }, { "record", juce::Colour (0xffcf313d) }, { "success", juce::Colour (0xff1f8a5f) },
                    { "warning", juce::Colour (0xffa86d08) }, { "danger", juce::Colour (0xffc93232) }, { "mute", juce::Colour (0xffa86d08) },
                    { "solo", juce::Colour (0xff1c71a6) }, { "gridBar", juce::Colour (0xffd6d5cd) }, { "gridBeat", juce::Colour (0xffe8e7e0) },
                    { "gridStep", juce::Colour (0xfff2f1eb) }, { "blackKeyRow", juce::Colour (0xffecebe4) }, { "whiteKeyRow", juce::Colour (0xfffdfcf7) },
                    { "meterLow", juce::Colour (0xff1f8a5f) }, { "meterMid", juce::Colour (0xffc59a1d) }, { "meterHigh", juce::Colour (0xffc93232) },
                    { "meterTrack", juce::Colour (0xffe2e1da) }, { "onContent", juce::Colour (0xff101216) },
                    { "band1", juce::Colour (0xff5242c9) }, { "band2", juce::Colour (0xff7859c9) }, { "band3", juce::Colour (0xff2665c4) },
                    { "band4", juce::Colour (0xff0e7e94) }, { "band5", juce::Colour (0xff197f57) }, { "band6", juce::Colour (0xff9b6809) },
                    { "band7", juce::Colour (0xffb83952) } }),
                makeLook ("paper-atelier-soft", "Paper Atelier Soft", "Softened warm paper, ink and ember", false, true, 10.0f, 6.0f, {
                    { "canvas", juce::Colour (0xffc9bda9) }, { "panel", juce::Colour (0xffdbcfbd) }, { "raised", juce::Colour (0xffe3d8c7) },
                    { "control", juce::Colour (0xffe5d9c7) }, { "controlHover", juce::Colour (0xffd2c5b1) }, { "controlDown", juce::Colour (0xffc4b6a1) },
                    { "hairline", juce::Colour (0xffc6b9a4) }, { "line", juce::Colour (0xffb4a691) }, { "lineStrong", juce::Colour (0xff968872) },
                    { "text", juce::Colour (0xff1e1a15) }, { "textDim", juce::Colour (0xff494138) }, { "textFaint", juce::Colour (0xff61574b) },
                    { "accent", juce::Colour (0xffa83814) }, { "accentSoft", juce::Colour (0x29a83814) }, { "onAccent", juce::Colour (0xffffffff) },
                    { "playhead", juce::Colour (0xffa83814) }, { "record", juce::Colour (0xffb8232f) }, { "success", juce::Colour (0xff1f754d) },
                    { "warning", juce::Colour (0xff8a5905) }, { "danger", juce::Colour (0xffb32828) }, { "mute", juce::Colour (0xff8a5905) },
                    { "solo", juce::Colour (0xff1d628c) }, { "gridBar", juce::Colour (0xffb9ac97) }, { "gridBeat", juce::Colour (0xffcabda9) },
                    { "gridStep", juce::Colour (0xffd4c8b5) }, { "blackKeyRow", juce::Colour (0xffc5b8a3) }, { "whiteKeyRow", juce::Colour (0xffd8ccb9) },
                    { "meterLow", juce::Colour (0xff1f754d) }, { "meterMid", juce::Colour (0xff9b750a) }, { "meterHigh", juce::Colour (0xffb32828) },
                    { "meterTrack", juce::Colour (0xffbfb29d) }, { "onContent", juce::Colour (0xff101216) },
                    { "band1", juce::Colour (0xff4635b0) }, { "band2", juce::Colour (0xff6746b0) }, { "band3", juce::Colour (0xff1f55ad) },
                    { "band4", juce::Colour (0xff0b6678) }, { "band5", juce::Colour (0xff146946) }, { "band6", juce::Colour (0xff7d5105) },
                    { "band7", juce::Colour (0xff9e2b42) } }),
                makeLook ("gallery-soft", "Gallery Soft", "Soft slate gallery with cobalt signal", false, true, 12.0f, 8.0f, {
                    { "canvas", juce::Colour (0xffb2c0ce) }, { "panel", juce::Colour (0xffcbd5de) }, { "raised", juce::Colour (0xffd4dde6) },
                    { "control", juce::Colour (0xffd6e0e7) }, { "controlHover", juce::Colour (0xffc2ced8) }, { "controlDown", juce::Colour (0xffb4c1cc) },
                    { "hairline", juce::Colour (0xffb6c3cf) }, { "line", juce::Colour (0xffa3b2c0) }, { "lineStrong", juce::Colour (0xff8292a1) },
                    { "text", juce::Colour (0xff111111) }, { "textDim", juce::Colour (0xff3c434a) }, { "textFaint", juce::Colour (0xff525a63) },
                    { "accent", juce::Colour (0xff224ae0) }, { "accentSoft", juce::Colour (0x26224ae0) }, { "onAccent", juce::Colour (0xffffffff) },
                    { "playhead", juce::Colour (0xff224ae0) }, { "record", juce::Colour (0xffbd2428) }, { "success", juce::Colour (0xff167346) },
                    { "warning", juce::Colour (0xff8a5804) }, { "danger", juce::Colour (0xffb52626) }, { "mute", juce::Colour (0xff8a5804) },
                    { "solo", juce::Colour (0xff155da1) }, { "gridBar", juce::Colour (0xffa8b6c4) }, { "gridBeat", juce::Colour (0xffbbc7d3) },
                    { "gridStep", juce::Colour (0xffc5d0da) }, { "blackKeyRow", juce::Colour (0xffb7c4d0) }, { "whiteKeyRow", juce::Colour (0xffced7e0) },
                    { "meterLow", juce::Colour (0xff167346) }, { "meterMid", juce::Colour (0xff947009) }, { "meterHigh", juce::Colour (0xffb52626) },
                    { "meterTrack", juce::Colour (0xffb1beca) }, { "onContent", juce::Colour (0xff101216) },
                    { "band1", juce::Colour (0xff4534b0) }, { "band2", juce::Colour (0xff6645b0) }, { "band3", juce::Colour (0xff1d53ab) },
                    { "band4", juce::Colour (0xff0a6578) }, { "band5", juce::Colour (0xff126845) }, { "band6", juce::Colour (0xff7c5105) },
                    { "band7", juce::Colour (0xff9d2a42) } }),
                makeLook ("linen-soft", "Linen Soft", "Softened sage linen with forest green", false, false, 8.0f, 5.0f, {
                    { "canvas", juce::Colour (0xffb8c3b4) }, { "panel", juce::Colour (0xffd0d8c9) }, { "raised", juce::Colour (0xffd9e0d2) },
                    { "control", juce::Colour (0xffdce3d4) }, { "controlHover", juce::Colour (0xffc7d0c0) }, { "controlDown", juce::Colour (0xffbac4b3) },
                    { "hairline", juce::Colour (0xffbac4b3) }, { "line", juce::Colour (0xffa8b3a1) }, { "lineStrong", juce::Colour (0xff889481) },
                    { "text", juce::Colour (0xff1b1d1a) }, { "textDim", juce::Colour (0xff424740) }, { "textFaint", juce::Colour (0xff596056) },
                    { "accent", juce::Colour (0xff22593e) }, { "accentSoft", juce::Colour (0x2922593e) }, { "onAccent", juce::Colour (0xffffffff) },
                    { "playhead", juce::Colour (0xff22593e) }, { "record", juce::Colour (0xffb82430) }, { "success", juce::Colour (0xff1b734a) },
                    { "warning", juce::Colour (0xff8a5905) }, { "danger", juce::Colour (0xffb32828) }, { "mute", juce::Colour (0xff8a5905) },
                    { "solo", juce::Colour (0xff1c608a) }, { "gridBar", juce::Colour (0xffaeb9a7) }, { "gridBeat", juce::Colour (0xffc1cbb9) },
                    { "gridStep", juce::Colour (0xffcbd4c4) }, { "blackKeyRow", juce::Colour (0xffbdc7b6) }, { "whiteKeyRow", juce::Colour (0xffd3dbc9) },
                    { "meterLow", juce::Colour (0xff1b734a) }, { "meterMid", juce::Colour (0xff967109) }, { "meterHigh", juce::Colour (0xffb32828) },
                    { "meterTrack", juce::Colour (0xffb6c1af) }, { "onContent", juce::Colour (0xff101216) },
                    { "band1", juce::Colour (0xff4635b0) }, { "band2", juce::Colour (0xff6746b0) }, { "band3", juce::Colour (0xff1e54ac) },
                    { "band4", juce::Colour (0xff0a6678) }, { "band5", juce::Colour (0xff136946) }, { "band6", juce::Colour (0xff7d5205) },
                    { "band7", juce::Colour (0xff9e2b42) } }),
            };
            return list;
        }

        std::vector<Look>& lookList()
        {
            static std::vector<Look> list = builtInLooksImmutable();
            return list;
        }
    }

    const std::vector<Look>& looks() { return lookList(); }
    const std::vector<Look>& factoryLooks() { return builtInLooksImmutable(); }

    size_t builtInLookCount()
    {
        return builtInLooksImmutable().size();
    }

    model::theme::ThemeDocument lookToThemeDocument (const Look& look)
    {
        model::theme::ThemeDocument doc;
        doc.format = model::theme::kThemeFormat;
        doc.schemaVersion = model::theme::kSchemaVersion;
        doc.id = look.id.toStdString();
        doc.revision = 1;
        doc.name = look.name.toStdString();
        doc.description = look.mood.toStdString();
        doc.dark = look.dark;
        doc.editorialHeadings = look.editorialHeadings;
        doc.glow = look.glow;
        doc.radius = static_cast<double> (look.radius);
        doc.radiusSmall = static_cast<double> (look.radiusSmall);
        const auto& base = builtInLooksImmutable().front();
        for (const char* token : model::theme::canonicalTokenNames())
        {
            const juce::String key (token);
            const auto it = look.colours.find (key);
            const auto col = it != look.colours.end() ? it->second : base.colours.at (key);
            doc.colours[token] = col.getARGB();
        }
        return doc;
    }

    Look themeDocumentToLook (const model::theme::ThemeDocument& doc)
    {
        Look l;
        l.id = juce::String::fromUTF8 (doc.id.c_str());
        l.name = juce::String::fromUTF8 (doc.name.c_str());
        l.mood = juce::String::fromUTF8 (doc.description.c_str());
        l.dark = doc.dark;
        l.editorialHeadings = doc.editorialHeadings;
        l.glow = doc.glow;
        l.radius = static_cast<float> (doc.radius);
        l.radiusSmall = static_cast<float> (doc.radiusSmall);
        const auto& base = builtInLooksImmutable().front();
        for (const char* token : model::theme::canonicalTokenNames())
        {
            const auto it = doc.colours.find (token);
            l.colours[juce::String (token)] = it != doc.colours.end() ? juce::Colour (it->second)
                                                                      : base.colours.at (juce::String (token));
        }
        return l;
    }

    std::vector<model::theme::ThemeDocument> factoryThemeDocuments()
    {
        std::vector<model::theme::ThemeDocument> out;
        const auto& src = builtInLooksImmutable();
        out.reserve (src.size());
        for (const auto& l : src)
            out.push_back (lookToThemeDocument (l));
        return out;
    }

    void syncCatalogLooks (const std::vector<Look>& userAndImportedLooks)
    {
        const auto prevId = currentLook().id;
        auto& list = lookList();
        list = builtInLooksImmutable();
        for (const auto& l : userAndImportedLooks)
        {
            if (model::theme::isReservedFactoryId (l.id.toStdString()))
                continue;
            list.push_back (l);
        }
        if (! activeLookCustom())
        {
            size_t nextIndex = 0;
            for (size_t i = 0; i < list.size(); ++i)
                if (list[i].id == prevId)
                    nextIndex = i;
            currentIndex() = nextIndex;
        }
    }

    void setCustomLook (const juce::String& name, bool dark, const std::map<juce::String, juce::Colour>& colours)
    {
        auto look = makeLook (customLookId, name.trim().isEmpty() ? juce::String ("My look") : name.trim(), "Your own colours, contrast-checked",
                              dark, false, 8.0f, 5.0f, colours);
        auto& list = lookList();
        bool replaced = false;
        for (auto& existing : list)
        {
            if (existing.id == customLookId)
            {
                existing = look;
                replaced = true;
                break;
            }
        }
        if (! replaced)
            list.push_back (std::move (look));
        if (currentLook().id == customLookId)
            applyLook (customLookId);
    }

    void clearCustomLook()
    {
        auto& list = lookList();
        const bool wasCurrent = currentLook().id == customLookId;
        list.erase (std::remove_if (list.begin(), list.end(),
                                    [] (const Look& l) { return l.id == customLookId; }),
                    list.end());
        if (wasCurrent || currentIndex() >= list.size())
            applyLook (list.front().id);
    }

    const Look& currentLook()
    {
        if (activeLookCustom())
            return activeLookStorage();
        const auto& list = looks();
        return list[std::min (currentIndex(), list.size() - 1)];
    }

    void applyThemeDocument (const model::theme::ThemeDocument& doc)
    {
        auto l = themeDocumentToLook (doc);
        const auto& base = builtInLooksImmutable().front();
        for (const auto& [name, value] : base.colours)
            if (auto* token = tokenFor (name))
                *token = l.colours.count (name) > 0 ? l.colours.at (name) : value;
        size::radius = l.radius;
        size::radiusSmall = l.radiusSmall;
        activeLookStorage() = std::move (l);
        activeLookCustom() = true;
        for (size_t i = 0; i < looks().size(); ++i)
            if (looks()[i].id == activeLookStorage().id)
                currentIndex() = i;
    }

    void applyLook (const juce::String& id)
    {
        activeLookCustom() = false;
        size_t index = 0;
        for (size_t i = 0; i < looks().size(); ++i)
            if (looks()[i].id == id)
                index = i;
        currentIndex() = index;

        const auto& base = builtInLooksImmutable().front();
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

    juce::Colour textOnColour (juce::Colour background) noexcept
    {
        const auto blended = background.getAlpha() < 255 ? colour::canvas.overlaidWith (background) : background;
        return juce::Colour (model::palette::textOn (blended.getARGB()));
    }
}
