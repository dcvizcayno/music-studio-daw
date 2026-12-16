#include "MvsTheme.h"

#include <MvsBinaryData.h>

#include <algorithm>
#include <cmath>

namespace ms::mvs::ui
{
    namespace
    {
        struct Typefaces
        {
            juce::Typeface::Ptr regular;
            juce::Typeface::Ptr medium;
            juce::Typeface::Ptr semibold;
            juce::Typeface::Ptr mono;
            juce::Typeface::Ptr display;

            Typefaces()
            {
                regular  = juce::Typeface::createSystemTypefaceFor (MvsBinaryData::InterRegular_ttf, MvsBinaryData::InterRegular_ttfSize);
                medium   = juce::Typeface::createSystemTypefaceFor (MvsBinaryData::InterMedium_ttf, MvsBinaryData::InterMedium_ttfSize);
                semibold = juce::Typeface::createSystemTypefaceFor (MvsBinaryData::InterSemiBold_ttf, MvsBinaryData::InterSemiBold_ttfSize);
                mono     = juce::Typeface::createSystemTypefaceFor (MvsBinaryData::JetBrainsMonoMedium_ttf, MvsBinaryData::JetBrainsMonoMedium_ttfSize);
                display  = juce::Typeface::createSystemTypefaceFor (MvsBinaryData::InstrumentSerifRegular_ttf, MvsBinaryData::InstrumentSerifRegular_ttfSize);
            }
        };

        Typefaces& typefaces()
        {
            static Typefaces t;
            return t;
        }

        LookPalette makeLook (const char* id, const char* name, const char* mood,
                              bool dark, bool editorial, bool glow, float r, float rs,
                              uint32_t canvas, uint32_t panel, uint32_t raised,
                              uint32_t control, uint32_t hover, uint32_t down,
                              uint32_t hairline, uint32_t line, uint32_t lineStrong,
                              uint32_t text, uint32_t textDim, uint32_t textFaint,
                              uint32_t accent, uint32_t accentSoft, uint32_t onAccent,
                              uint32_t record, uint32_t success, uint32_t warning, uint32_t danger,
                              uint32_t solo, uint32_t meterLow, uint32_t meterMid, uint32_t meterHigh, uint32_t meterTrack)
        {
            LookPalette p;
            p.id = id;
            p.name = name;
            p.mood = mood;
            p.dark = dark;
            p.editorialHeadings = editorial;
            p.glow = glow;
            p.radius = r;
            p.radiusSmall = rs;
            p.canvas = juce::Colour (canvas);
            p.panel = juce::Colour (panel);
            p.raised = juce::Colour (raised);
            p.control = juce::Colour (control);
            p.controlHover = juce::Colour (hover);
            p.controlDown = juce::Colour (down);
            p.hairline = juce::Colour (hairline);
            p.line = juce::Colour (line);
            p.lineStrong = juce::Colour (lineStrong);
            p.text = juce::Colour (text);
            p.textDim = juce::Colour (textDim);
            p.textFaint = juce::Colour (textFaint);
            p.accent = juce::Colour (accent);
            p.accentSoft = juce::Colour (accentSoft);
            p.onAccent = juce::Colour (onAccent);
            p.record = juce::Colour (record);
            p.success = juce::Colour (success);
            p.warning = juce::Colour (warning);
            p.danger = juce::Colour (danger);
            p.solo = juce::Colour (solo);
            p.meterLow = juce::Colour (meterLow);
            p.meterMid = juce::Colour (meterMid);
            p.meterHigh = juce::Colour (meterHigh);
            p.meterTrack = juce::Colour (meterTrack);
            return p;
        }

        const std::vector<LookPalette>& builtInLooks()
        {
            static const std::vector<LookPalette> list {
                makeLook ("studio-night", "Studio Night", "Layered graphite, one violet signal",
                          true, false, false, 6.0f, 4.0f,
                          0xff0c0e12, 0xff12151a, 0xff181c22, 0xff20252d, 0xff29303a, 0xff313946,
                          0xff232830, 0xff2d333d, 0xff3b4350, 0xffe8eaf0, 0xffa0a8b6, 0xff667080,
                          0xff8b7cff, 0x338b7cff, 0xff0c0e12, 0xffff4d5e, 0xff3ddc97, 0xfff5b440, 0xffff5a5f,
                          0xff4fc3f7, 0xff3ddc97, 0xffe4d54a, 0xffff5a5f, 0xff0a0c0f),

                makeLook ("paper-atelier", "Paper Atelier", "Warm paper, ink and a single ember",
                          false, true, false, 10.0f, 6.0f,
                          0xfff1ece3, 0xfff8f5ef, 0xfffffdf9, 0xffede7dc, 0xffe5ded1, 0xffdbd3c4,
                          0xffe3dccf, 0xffd6cebf, 0xffbfb5a3, 0xff1e1a15, 0xff5e554a, 0xff766c5c,
                          0xffc4471f, 0x29c4471f, 0xffffffff, 0xffd62f3c, 0xff2e9e6a, 0xffb7790b, 0xffcf3434,
                          0xff2d7fb0, 0xff2e9e6a, 0xffd3a92a, 0xffd23c3c, 0xffe2dacc),

                makeLook ("moss-signal", "Moss & Signal", "Deep moss with a lime signal",
                          true, true, false, 10.0f, 6.0f,
                          0xff0b1510, 0xff0f1c15, 0xff14241b, 0xff1b2e23, 0xff22392b, 0xff2a4535,
                          0xff1c2d23, 0xff26392e, 0xff34503f, 0xffe9f2ea, 0xffa3b8a8, 0xff7b9483,
                          0xffc5f03a, 0x2ec5f03a, 0xff0b1510, 0xffff5d5d, 0xff5fe39a, 0xfff2c14e, 0xffff6464,
                          0xff6fd3ff, 0xff5fe39a, 0xffe4d54a, 0xffff6464, 0xff07100b),

                makeLook ("gallery", "Gallery", "White walls, black type, one cobalt accent",
                          false, true, false, 12.0f, 8.0f,
                          0xfff3f3f1, 0xffffffff, 0xffffffff, 0xfff0f0ed, 0xffe7e7e3, 0xffdcdcd7,
                          0xffe6e6e2, 0xffd9d9d4, 0xffbdbdb7, 0xff111111, 0xff55554f, 0xff6e6e68,
                          0xff2b59ff, 0x262b59ff, 0xffffffff, 0xffe5383b, 0xff1f9d61, 0xffb5780a, 0xffd93636,
                          0xff1e78c8, 0xff1f9d61, 0xffd3a92a, 0xffd93636, 0xffe4e4e0),

                makeLook ("afterglow", "Afterglow", "Deep ink, soft glowing outlines, one cyan signal",
                          true, false, true, 12.0f, 8.0f,
                          0xff060a14, 0xff0a1020, 0xff0f182c, 0xff14203a, 0xff1b2a4a, 0xff22345a,
                          0xff16223a, 0xff22324f, 0xff2f4468, 0xffecf3ff, 0xffa9b8d4, 0xff6f81a3,
                          0xff3ee0ff, 0x2e3ee0ff, 0xff041018, 0xffff5470, 0xff4fe0a2, 0xffffd166, 0xffff6f86,
                          0xffa98bff, 0xff4fe0a2, 0xffffd166, 0xffff6f86, 0xff040811),

                makeLook ("dusk-rose", "Dusk Rose", "Plum dusk with a rose signal",
                          true, false, false, 8.0f, 5.0f,
                          0xff16101a, 0xff1e1622, 0xff261e2a, 0xff2e2631, 0xff38313b, 0xff433c46,
                          0xff2e2631, 0xff39323d, 0xff4b454e, 0xfff3e9f0, 0xffa89fa8, 0xff7e757f,
                          0xffff8fb1, 0x33ff8fb1, 0xff000000, 0xffff4d5e, 0xff3ddc97, 0xfff5b440, 0xffff5a5f,
                          0xff4fc3f7, 0xff3ddc97, 0xffe4d54a, 0xffff5a5f, 0xff0f0b12),

                makeLook ("sea-glass", "Sea Glass", "Deep teal water, one sea-glass green",
                          true, false, false, 8.0f, 5.0f,
                          0xff0b1517, 0xff11201f, 0xff192827, 0xff22302f, 0xff2d3a39, 0xff384544,
                          0xff22302f, 0xff2e3b3a, 0xff414d4c, 0xffe4f2ef, 0xff9aa9a6, 0xff707e7d,
                          0xff5fe3c0, 0x335fe3c0, 0xff000000, 0xffff4d5e, 0xff3ddc97, 0xfff5b440, 0xffff5a5f,
                          0xff4fc3f7, 0xff3ddc97, 0xffe4d54a, 0xffff5a5f, 0xff080f10),

                makeLook ("ember", "Ember", "Charcoal and a warm ember orange",
                          true, false, false, 8.0f, 5.0f,
                          0xff140d0a, 0xff1d1410, 0xff251c18, 0xff2d2421, 0xff382f2c, 0xff423a37,
                          0xff2d2421, 0xff38302d, 0xff4a4340, 0xfff6ebe2, 0xffaaa099, 0xff7f756e,
                          0xffff9a4d, 0x33ff9a4d, 0xff000000, 0xffff4d5e, 0xff3ddc97, 0xfff5b440, 0xffff5a5f,
                          0xff4fc3f7, 0xff3ddc97, 0xffe4d54a, 0xffff5a5f, 0xff0e0907),

                makeLook ("linen", "Linen", "Natural linen with a forest green signal",
                          false, false, false, 8.0f, 5.0f,
                          0xfff4f1ea, 0xfffbf9f4, 0xfffdfdfb, 0xffeeede8, 0xffe4e4df, 0xffdbdad5,
                          0xffe7e5e0, 0xffdad9d4, 0xffbfbdb9, 0xff1b1d1a, 0xff696a66, 0xff8f8f8b,
                          0xff2f6f4f, 0x292f6f4f, 0xffffffff, 0xffd62f3c, 0xff2e9e6a, 0xffb7790b, 0xffcf3434,
                          0xff2d7fb0, 0xff2e9e6a, 0xffd3a92a, 0xffd23c3c, 0xffe2e0dc),

                makeLook ("high-contrast", "High Contrast", "Black, white and one yellow signal",
                          true, false, false, 8.0f, 5.0f,
                          0xff000000, 0xff0a0a0a, 0xff131313, 0xff1b1b1b, 0xff2a2a2a, 0xff383838,
                          0xff3a3a3a, 0xff555555, 0xff8a8a8a, 0xffffffff, 0xffd6d6d6, 0xffa8a8a8,
                          0xffffd400, 0x33ffd400, 0xff000000, 0xffff4d5e, 0xff3ddc97, 0xfff5b440, 0xffff5a5f,
                          0xff4fc3f7, 0xff3ddc97, 0xffe4d54a, 0xffff5a5f, 0xff000000),

                makeLook ("porcelain", "Porcelain", "Warm porcelain surface with deep teal signal",
                          false, false, false, 8.0f, 5.0f,
                          0xfff6f5ef, 0xfffffef9, 0xffffffff, 0xffefeee8, 0xffe5e4dd, 0xffdad9d1,
                          0xffe6e5de, 0xffd6d5cd, 0xffb2b3ac, 0xff17292c, 0xff4a5e61, 0xff64777a,
                          0xff086e68, 0x29086e68, 0xffffffff, 0xffcf313d, 0xff1f8a5f, 0xffa86d08, 0xffc93232,
                          0xff1c71a6, 0xff1f8a5f, 0xffc59a1d, 0xffc93232, 0xffe2e1da),

                makeLook ("paper-atelier-soft", "Paper Atelier Soft", "Softened warm paper, ink and ember",
                          false, true, false, 10.0f, 6.0f,
                          0xffc9bda9, 0xffdbcfbd, 0xffe3d8c7, 0xffe5d9c7, 0xffd2c5b1, 0xffc4b6a1,
                          0xffc6b9a4, 0xffb4a691, 0xff968872, 0xff1e1a15, 0xff494138, 0xff61574b,
                          0xffa83814, 0x29a83814, 0xffffffff, 0xffb8232f, 0xff1f754d, 0xff8a5905, 0xffb32828,
                          0xff1d628c, 0xff1f754d, 0xff9b750a, 0xffb32828, 0xffbfb29d),

                makeLook ("gallery-soft", "Gallery Soft", "Soft slate gallery with cobalt signal",
                          false, true, false, 12.0f, 8.0f,
                          0xffb2c0ce, 0xffcbd5de, 0xffd4dde6, 0xffd6e0e7, 0xffc2ced8, 0xffb4c1cc,
                          0xffb6c3cf, 0xffa3b2c0, 0xff8292a1, 0xff111111, 0xff3c434a, 0xff525a63,
                          0xff224ae0, 0x26224ae0, 0xffffffff, 0xffbd2428, 0xff167346, 0xff8a5804, 0xffb52626,
                          0xff155da1, 0xff167346, 0xff947009, 0xffb52626, 0xffb1beca),

                makeLook ("linen-soft", "Linen Soft", "Softened sage linen with forest green",
                          false, false, false, 8.0f, 5.0f,
                          0xffb8c3b4, 0xffd0d8c9, 0xffd9e0d2, 0xffdce3d4, 0xffc7d0c0, 0xffbac4b3,
                          0xffbac4b3, 0xffa8b3a1, 0xff889481, 0xff1b1d1a, 0xff424740, 0xff596056,
                          0xff22593e, 0x2922593e, 0xffffffff, 0xffb82430, 0xff1b734a, 0xff8a5905, 0xffb32828,
                          0xff1c608a, 0xff1b734a, 0xff967109, 0xffb32828, 0xffb6c1af),
            };
            return list;
        }

        int gLookIndex = 0;
        LookPalette gActiveLook = builtInLooks()[0];
        std::map<juce::String, juce::Colour> gCustomOverrides;

        void rebuildActiveLook()
        {
            gActiveLook = builtInLooks()[static_cast<size_t> (gLookIndex)];
            auto apply = [] (const juce::String& k, juce::Colour& dst)
            {
                if (auto it = gCustomOverrides.find (k); it != gCustomOverrides.end())
                    dst = it->second;
            };
            apply ("canvas", gActiveLook.canvas);
            apply ("panel", gActiveLook.panel);
            apply ("raised", gActiveLook.raised);
            apply ("control", gActiveLook.control);
            apply ("text", gActiveLook.text);
            apply ("textDim", gActiveLook.textDim);
            apply ("accent", gActiveLook.accent);
            apply ("onAccent", gActiveLook.onAccent);
        }
    }

    const std::vector<LookPalette>& allLooks() { return builtInLooks(); }
    const LookPalette& currentLook() { return gActiveLook; }
    int currentLookIndex() noexcept { return gLookIndex; }

    void setCurrentLook (int index)
    {
        const int count = static_cast<int> (builtInLooks().size());
        gLookIndex = std::clamp (index, 0, count - 1);
        rebuildActiveLook();
    }

    bool setCurrentLookById (const juce::String& id)
    {
        const auto& looks = builtInLooks();
        for (int i = 0; i < static_cast<int> (looks.size()); ++i)
        {
            if (looks[static_cast<size_t> (i)].id == id)
            {
                setCurrentLook (i);
                return true;
            }
        }
        return false;
    }

    void applyCustomPalette (const std::map<juce::String, juce::Colour>& overrides)
    {
        gCustomOverrides = overrides;
        rebuildActiveLook();
    }

    void clearCustomPalette()
    {
        gCustomOverrides.clear();
        rebuildActiveLook();
    }

    juce::Font font (float height, FontWeight weight)
    {
        auto& t = typefaces();
        auto tf = (weight == FontWeight::semibold) ? t.semibold
                : (weight == FontWeight::medium)   ? t.medium
                                                   : t.regular;
        return juce::Font (juce::FontOptions (tf).withHeight (height));
    }

    juce::Font monoFont (float height)
    {
        return juce::Font (juce::FontOptions (typefaces().mono).withHeight (height));
    }

    juce::Font displayFont (float height)
    {
        return juce::Font (juce::FontOptions (typefaces().display).withHeight (height));
    }

    MvsLookAndFeel::MvsLookAndFeel()
    {
        syncWithCurrentLook();
    }

    void MvsLookAndFeel::syncWithCurrentLook()
    {
        const auto& l = currentLook();
        setColour (juce::ResizableWindow::backgroundColourId, l.canvas);
        setColour (juce::Label::textColourId, l.text);
        setColour (juce::TextButton::buttonColourId, l.control);
        setColour (juce::TextButton::buttonOnColourId, l.accent);
        setColour (juce::TextButton::textColourOffId, l.text);
        setColour (juce::TextButton::textColourOnId, l.onAccent);
        setColour (juce::ToggleButton::textColourId, l.text);
        setColour (juce::ToggleButton::tickColourId, l.accent);
        setColour (juce::ComboBox::backgroundColourId, l.control);
        setColour (juce::ComboBox::textColourId, l.text);
        setColour (juce::ComboBox::outlineColourId, l.line);
        setColour (juce::ComboBox::arrowColourId, l.textDim);
        setColour (juce::PopupMenu::backgroundColourId, l.raised);
        setColour (juce::PopupMenu::textColourId, l.text);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, l.accent);
        setColour (juce::PopupMenu::highlightedTextColourId, l.onAccent);
        setColour (juce::TextEditor::backgroundColourId, l.control);
        setColour (juce::TextEditor::textColourId, l.text);
        setColour (juce::TextEditor::outlineColourId, l.line);
        setColour (juce::TextEditor::focusedOutlineColourId, l.accent);
        setColour (juce::ListBox::backgroundColourId, l.panel);
        setColour (juce::ListBox::outlineColourId, l.hairline);
        setColour (juce::ScrollBar::thumbColourId, l.lineStrong);
        setColour (juce::Slider::thumbColourId, l.accent);
        setColour (juce::Slider::trackColourId, l.accent);
        setColour (juce::Slider::backgroundColourId, l.control);
    }

    void MvsLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                                           float sliderPosProportional, float rotaryStartAngle,
                                           float rotaryEndAngle, juce::Slider& slider)
    {
        const auto& l = currentLook();
        const float radius = static_cast<float> (juce::jmin (width, height)) * 0.42f;
        const float cx = static_cast<float> (x) + static_cast<float> (width) * 0.5f;
        const float cy = static_cast<float> (y) + static_cast<float> (height) * 0.5f;
        const float angle = rotaryStartAngle + sliderPosProportional * (rotaryEndAngle - rotaryStartAngle);

        // Track arc
        juce::Path track;
        track.addCentredArc (cx, cy, radius, radius, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
        g.setColour (l.line);
        g.strokePath (track, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Active arc
        juce::Path active;
        active.addCentredArc (cx, cy, radius, radius, 0.0f, rotaryStartAngle, angle, true);
        g.setColour (slider.isEnabled() ? l.accent : l.textFaint);
        g.strokePath (active, juce::PathStrokeType (3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Dial body
        const float bodyR = radius * 0.72f;
        g.setColour (l.raised);
        g.fillEllipse (cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f);
        g.setColour (l.lineStrong);
        g.drawEllipse (cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f, 1.0f);

        // Pointer
        const float px = cx + std::sin (angle) * (bodyR * 0.72f);
        const float py = cy - std::cos (angle) * (bodyR * 0.72f);
        g.setColour (l.text);
        g.drawLine (cx, cy, px, py, 2.0f);
    }

    void MvsLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button,
                                               const juce::Colour&,
                                               bool shouldDrawButtonAsHighlighted,
                                               bool shouldDrawButtonAsDown)
    {
        const auto& l = currentLook();
        const auto bounds = button.getLocalBounds().toFloat().reduced (0.5f);
        const bool toggled = button.getToggleState();

        juce::Colour bg = toggled ? l.accent : l.control;
        if (shouldDrawButtonAsDown)
            bg = toggled ? l.accent.darker (0.15f) : l.controlDown;
        else if (shouldDrawButtonAsHighlighted)
            bg = toggled ? l.accent.brighter (0.08f) : l.controlHover;

        g.setColour (bg);
        g.fillRoundedRectangle (bounds, l.radiusSmall);

        g.setColour (toggled ? l.accent : l.line);
        g.drawRoundedRectangle (bounds, l.radiusSmall, 1.0f);
    }

    void MvsLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button,
                                         bool, bool)
    {
        const auto& l = currentLook();
        g.setFont (font (12.0f, FontWeight::medium));
        g.setColour (button.getToggleState() ? l.onAccent : (button.isEnabled() ? l.text : l.textFaint));
        g.drawFittedText (button.getButtonText(), button.getLocalBounds().reduced (6, 2),
                          juce::Justification::centred, 1);
    }

    void MvsLookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool isButtonDown,
                                       int, int, int, int, juce::ComboBox&)
    {
        const auto& l = currentLook();
        const auto bounds = juce::Rectangle<float> (0.5f, 0.5f, static_cast<float> (width) - 1.0f, static_cast<float> (height) - 1.0f);
        g.setColour (isButtonDown ? l.controlDown : l.control);
        g.fillRoundedRectangle (bounds, l.radiusSmall);
        g.setColour (l.line);
        g.drawRoundedRectangle (bounds, l.radiusSmall, 1.0f);

        juce::Path arrow;
        const float ax = static_cast<float> (width) - 14.0f;
        const float ay = static_cast<float> (height) * 0.5f - 2.0f;
        arrow.addTriangle (ax, ay, ax + 7.0f, ay, ax + 3.5f, ay + 5.0f);
        g.setColour (l.textDim);
        g.fillPath (arrow);
    }
}
