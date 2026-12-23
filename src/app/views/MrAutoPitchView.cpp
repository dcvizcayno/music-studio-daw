#include "MrAutoPitchView.h"

#include "VocalPitchEditorView.h"
#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../Theme.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <numbers>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr float kHeaderScale = 960.0f / 860.0f;

        struct LiveKnobSpec
        {
            const char* label;
            const char* paramId;
            const char* unit;
            double lo;
            double hi;
            double step;
            double def;
            int decimals;
            bool percentScaled;   ///< true when DSP param is 0..1 but UI shows 0..100%
            bool bipolar;
            bool secondaryAccent; ///< alternating teal/accent rhythm matching v5.1 spec
        };

        constexpr std::array<LiveKnobSpec, 9> kLiveKnobSpecs {{
            { "Retune",        "retuneMs",       "ms",   0.0, 400.0, 1.0,  65.0, 0, false, false, false },
            { "Amount",        "strength",       "%",    0.0, 100.0, 1.0,  70.0, 0, true,  false, true  },
            { "Free Zone",     "tolerance",      "ct",   0.0,  50.0, 1.0,  10.0, 0, false, false, false },
            { "Sustain",       "sustainRelease", "%",    0.0, 100.0, 1.0,  45.0, 0, true,  false, false },
            { "Slide Protect", "smooth",         "%",    0.0, 100.0, 1.0,  55.0, 0, true,  false, true  },
            { "Vibrato",       "vibratoKeep",    "%",    0.0, 100.0, 1.0,  85.0, 0, true,  false, false },
            { "Gate",          "voicingGate",    "%",   20.0,  90.0, 1.0,  55.0, 0, true,  false, false },
            { "Formant",       "formantShift",   "st",  -6.0,   6.0, 0.1,   0.0, 1, false, true,  true  },
            { "Out Trim",      "outputDb",       "dB", -12.0,  12.0, 0.1,   0.0, 1, false, true,  false }
        }};

        constexpr std::array<const char*, 12> kSharpAscii {
            "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
        };

        constexpr std::array<const char*, 7> kScaleLabels {
            "Chromatic", "Major", "Minor", "Pent Major", "Pent Minor", "Custom", "Harmonic Minor"
        };

        constexpr std::array<const char*, 7> kVocalProfileLabels {
            "Bass", "Baritone", "Tenor", "Alto", "Mezzo Soprano", "Soprano", "Generic"
        };

        constexpr std::array<float, 7> kVocalProfileWidths {
            61.0f, 81.0f, 66.0f, 59.0f, 123.0f, 80.0f, 75.0f
        };

        constexpr std::array<const char*, 4> kLegacyRangeLabels {
            "Auto", "Low", "Mid", "High"
        };

        [[nodiscard]] juce::String utf8Minus()    { return juce::String::fromUTF8 ("\xE2\x88\x92"); }
        [[nodiscard]] juce::String utf8Sharp()    { return juce::String::fromUTF8 ("\xE2\x99\xAF"); }
        [[nodiscard]] juce::String utf8Middot()   { return juce::String::fromUTF8 ("\xC2\xB7"); }
        [[nodiscard]] juce::String utf8EnDash()   { return juce::String::fromUTF8 ("\xE2\x80\x93"); }
        [[nodiscard]] juce::String utf8RightArr() { return juce::String::fromUTF8 ("\xE2\x86\x92"); }
        [[nodiscard]] juce::String utf8Check()    { return juce::String::fromUTF8 ("\xE2\x9C\x93"); }
        [[nodiscard]] juce::String utf8Ellip()    { return juce::String::fromUTF8 ("\xE2\x80\xA6"); }

        // Token-derived palette roles (zero hardcoded hex or colour constants)
        [[nodiscard]] juce::Colour cChassis() noexcept { return colour::panel; }
        [[nodiscard]] juce::Colour cCard() noexcept    { return colour::raised; }
        [[nodiscard]] juce::Colour cPlot() noexcept    { return colour::canvas; }
        [[nodiscard]] juce::Colour cControl() noexcept { return colour::control; }
        [[nodiscard]] juce::Colour cHair() noexcept    { return colour::raised.interpolatedWith (colour::text, 0.19f); }
        [[nodiscard]] juce::Colour cStroke() noexcept  { return colour::raised.interpolatedWith (colour::text, 0.27f); }

        [[nodiscard]] juce::Colour cAqua() noexcept
        {
            const auto& lk = currentLook();
            return lk.dark ? colour::success.interpolatedWith (colour::band4, 0.24f)
                           : colour::success.darker (0.24f);
        }

        [[nodiscard]] juce::Colour cSky() noexcept
        {
            const auto& lk = currentLook();
            return lk.dark ? colour::solo.interpolatedWith (colour::band3, 0.22f).brighter (0.14f)
                           : colour::band3.darker (0.30f);
        }

        [[nodiscard]] juce::Colour bestInkOn (juce::Colour bg) noexcept
        {
            const auto& lk = currentLook();
            const bool lightBg = bg.getPerceivedBrightness() > 0.52f;
            if (lightBg)
                return lk.dark ? colour::canvas : colour::text;
            return lk.dark ? colour::text : colour::onAccent;
        }

        // Meter dark dial surface (stays crisp dark instrument glass across all 14 looks, using pianoBlack + solo)
        [[nodiscard]] juce::Colour meterBgCenter() noexcept { return colour::pianoBlack.interpolatedWith (colour::solo, 0.08f); }
        [[nodiscard]] juce::Colour meterBgEdge() noexcept   { return colour::pianoBlack.darker (0.35f); }
        [[nodiscard]] juce::Colour meterRingCol() noexcept  { return colour::pianoBlack.interpolatedWith (colour::pianoWhite, 0.14f); }
        [[nodiscard]] juce::Colour meterMajorTick() noexcept{ return colour::pianoWhite.withAlpha (0.58f); }
        [[nodiscard]] juce::Colour meterMinorTick() noexcept{ return colour::pianoWhite.withAlpha (0.26f); }
        [[nodiscard]] juce::Colour meterTextHi() noexcept   { return colour::pianoWhite.brighter (0.45f); }
        [[nodiscard]] juce::Colour meterTextDim() noexcept  { return colour::pianoWhite.withAlpha (0.76f); }
        [[nodiscard]] juce::Colour meterBlue() noexcept     { return colour::solo.brighter (0.22f); }

        [[nodiscard]] juce::Point<float> polarPoint (float cx, float cy, float r, double angleDeg) noexcept
        {
            const double rad = angleDeg * (std::numbers::pi / 180.0);
            return { cx + r * static_cast<float> (std::sin (rad)),
                     cy - r * static_cast<float> (std::cos (rad)) };
        }

        [[nodiscard]] bool isBlackPc (int pc) noexcept
        {
            const int m = ((pc % 12) + 12) % 12;
            return m == 1 || m == 3 || m == 6 || m == 8 || m == 10;
        }

        [[nodiscard]] bool parseNumber (const juce::String& raw, double lo, double hi, double step, double& outVal)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            s = s.replace ("hz", "").replace ("ms", "").replace ("ct", "").replace ("db", "")
                 .replace ("st", "").replace ("%", "").replace ("a4", "").replace ("=", "").replace ("+", "").trim();
            if (s.isEmpty())
                return false;
            char* endPtr = nullptr;
            const std::string utf = s.toStdString();
            const double v = std::strtod (utf.c_str(), &endPtr);
            if (endPtr == utf.c_str() || ! std::isfinite (v))
                return false;
            while (*endPtr == ' ' || *endPtr == '\t')
                ++endPtr;
            if (*endPtr != '\0')
                return false;
            if (v < lo - 1.0e-6 || v > hi + 1.0e-6)
                return false;
            const double clamped = std::clamp (v, lo, hi);
            outVal = std::round (clamped / step) * step;
            return true;
        }

        void drawChevronIcon (juce::Graphics& g, juce::Rectangle<float> box, int dir, juce::Colour col, float strokeW)
        {
            // dir: -1 left, 0 down, +1 right
            const float cx = box.getCentreX();
            const float cy = box.getCentreY();
            const float rx = box.getWidth() * 0.22f;
            const float ry = box.getHeight() * 0.22f;
            juce::Path p;
            if (dir < 0)
            {
                p.startNewSubPath (cx + rx * 0.7f, cy - ry);
                p.lineTo (cx - rx * 0.7f, cy);
                p.lineTo (cx + rx * 0.7f, cy + ry);
            }
            else if (dir > 0)
            {
                p.startNewSubPath (cx - rx * 0.7f, cy - ry);
                p.lineTo (cx + rx * 0.7f, cy);
                p.lineTo (cx - rx * 0.7f, cy + ry);
            }
            else
            {
                p.startNewSubPath (cx - rx, cy - ry * 0.6f);
                p.lineTo (cx, cy + ry * 0.6f);
                p.lineTo (cx + rx, cy - ry * 0.6f);
            }
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (std::max (1.1f, strokeW),
                                                   juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
        }

        void drawUndoRedoArrow (juce::Graphics& g, juce::Rectangle<float> box, bool isRedo, juce::Colour col, float strokeW)
        {
            const float cx = box.getCentreX();
            const float cy = box.getCentreY();
            const float sc = std::min (box.getWidth(), box.getHeight()) / 20.0f;
            const float sx = isRedo ? -sc : sc;
            auto pt = [cx, cy, sx, sc] (float x, float y) { return juce::Point<float> (cx + x * sx, cy + y * sc); };
            juce::Path p;
            p.startNewSubPath (pt (-6.5f, -2.0f));
            p.lineTo (pt (-1.0f, -7.5f));
            p.startNewSubPath (pt (-6.5f, -2.0f));
            p.lineTo (pt (-1.0f, 3.5f));
            p.startNewSubPath (pt (-6.5f, -2.0f));
            p.lineTo (pt (2.0f, -2.0f));
            p.quadraticTo (pt (8.5f, -2.0f), pt (8.5f, 5.5f));
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (std::max (1.1f, strokeW),
                                                   juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
        }

        void drawSaveFloppy (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float s = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float ox = box.getX() + (box.getWidth() - 24.0f * s) * 0.5f;
            const float oy = box.getY() + (box.getHeight() - 24.0f * s) * 0.5f;
            auto pt = [ox, oy, s] (float x, float y) { return juce::Point<float> (ox + x * s, oy + y * s); };
            juce::Path p;
            p.startNewSubPath (pt (5.0f, 3.0f));
            p.lineTo (pt (17.0f, 3.0f));
            p.lineTo (pt (21.0f, 7.0f));
            p.lineTo (pt (21.0f, 19.0f));
            p.lineTo (pt (19.0f, 21.0f));
            p.lineTo (pt (5.0f, 21.0f));
            p.lineTo (pt (3.0f, 19.0f));
            p.lineTo (pt (3.0f, 5.0f));
            p.closeSubPath();
            p.startNewSubPath (pt (8.0f, 3.0f));
            p.lineTo (pt (8.0f, 9.0f));
            p.lineTo (pt (16.0f, 9.0f));
            p.lineTo (pt (16.0f, 3.0f));
            p.startNewSubPath (pt (7.0f, 21.0f));
            p.lineTo (pt (7.0f, 13.0f));
            p.lineTo (pt (17.0f, 13.0f));
            p.lineTo (pt (17.0f, 21.0f));
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (std::max (1.0f, strokeW * s),
                                                   juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
        }

        void drawInfoIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float s = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float ox = box.getX() + (box.getWidth() - 24.0f * s) * 0.5f;
            const float oy = box.getY() + (box.getHeight() - 24.0f * s) * 0.5f;
            const float st = std::max (1.0f, strokeW * s);
            g.setColour (col);
            g.drawEllipse (ox + 3.0f * s, oy + 3.0f * s, 18.0f * s, 18.0f * s, st);
            g.fillEllipse (ox + 11.1f * s, oy + 7.5f * s, 1.8f * s, 1.8f * s);
            g.drawLine (ox + 12.0f * s, oy + 12.0f * s, ox + 12.0f * s, oy + 16.5f * s, st);
        }

        void drawListDetailsIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float s = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float ox = box.getX() + (box.getWidth() - 24.0f * s) * 0.5f;
            const float oy = box.getY() + (box.getHeight() - 24.0f * s) * 0.5f;
            const float st = std::max (1.0f, strokeW * s);
            g.setColour (col);
            g.drawRoundedRectangle (ox + 3.0f * s, oy + 4.0f * s, 6.0f * s, 6.0f * s, 1.0f * s, st);
            g.drawRoundedRectangle (ox + 3.0f * s, oy + 14.0f * s, 6.0f * s, 6.0f * s, 1.0f * s, st);
            g.drawLine (ox + 13.0f * s, oy + 5.0f * s, ox + 21.0f * s, oy + 5.0f * s, st);
            g.drawLine (ox + 13.0f * s, oy + 9.0f * s, ox + 18.0f * s, oy + 9.0f * s, st);
            g.drawLine (ox + 13.0f * s, oy + 15.0f * s, ox + 21.0f * s, oy + 15.0f * s, st);
            g.drawLine (ox + 13.0f * s, oy + 19.0f * s, ox + 18.0f * s, oy + 19.0f * s, st);
        }

        [[nodiscard]] float measureWrappedHeight (const juce::String& text, const juce::Font& f, float width)
        {
            juce::AttributedString as;
            as.setWordWrap (juce::AttributedString::byWord);
            as.setLineSpacing (2.0f);
            as.append (text, f, colour::text);
            juce::TextLayout tl;
            tl.createLayout (as, std::max (40.0f, width));
            return tl.getHeight();
        }

        void drawWrappedText (juce::Graphics& g, const juce::String& text, const juce::Font& f,
                              juce::Colour col, juce::Rectangle<float> area)
        {
            juce::AttributedString as;
            as.setWordWrap (juce::AttributedString::byWord);
            as.setLineSpacing (2.0f);
            as.append (text, f, col);
            juce::TextLayout tl;
            tl.createLayout (as, std::max (40.0f, area.getWidth()));
            tl.draw (g, area);
        }
    }

    // =========================================================================
    // Pure Math & 37-Key Keyboard Geometry (C2..C5, MIDI 36..72)
    // =========================================================================
    double MrAutoPitchView::targetFrequencyHz (int midiNote, double refA4Hz) noexcept
    {
        const double ref = std::clamp (std::isfinite (refA4Hz) ? refA4Hz : 440.0, 430.0, 450.0);
        return ref * std::pow (2.0, (static_cast<double> (midiNote) - 69.0) / 12.0);
    }

    double MrAutoPitchView::residualCents (double measuredHz, int targetMidi, double refA4Hz) noexcept
    {
        if (! std::isfinite (measuredHz) || measuredHz <= 0.0 || targetMidi < 0 || targetMidi > 127)
            return 0.0;
        const double tgt = targetFrequencyHz (targetMidi, refA4Hz);
        if (tgt <= 0.0)
            return 0.0;
        return 1200.0 * std::log2 (measuredHz / tgt);
    }

    const std::array<MrAutoPitchView::KeyRect, MrAutoPitchView::keyboardKeyCount>& MrAutoPitchView::keyboardLayout() noexcept
    {
        static const std::array<KeyRect, keyboardKeyCount> keys = []
        {
            std::array<KeyRect, keyboardKeyCount> arr {};
            constexpr float whiteW = 908.0f / 22.0f;
            constexpr float blackW = 24.0f;
            constexpr float yTop = 382.0f;
            int whites = 0;
            for (int i = 0; i < keyboardKeyCount; ++i)
            {
                const int midi = keyboardMinMidi + i;
                const bool black = isBlackPc (midi % 12);
                const float xBase = 26.0f + static_cast<float> (whites) * whiteW;
                arr[static_cast<size_t> (i)] = {
                    midi,
                    black,
                    black ? juce::Rectangle<float> (xBase - blackW * 0.5f, yTop, blackW, 58.0f)
                          : juce::Rectangle<float> (xBase, yTop, whiteW, 96.0f)
                };
                if (! black)
                    ++whites;
            }
            return arr;
        }();
        return keys;
    }

    int MrAutoPitchView::hitTestKeyboardLogical (juce::Point<float> logicalPt) noexcept
    {
        const auto& keys = keyboardLayout();
        // Hit-test black keys FIRST so exposed lower white zones stay accurate
        for (const auto& k : keys)
            if (k.black && k.logicalBounds.contains (logicalPt))
                return k.midi;
        for (const auto& k : keys)
            if (! k.black && k.logicalBounds.contains (logicalPt))
                return k.midi;
        return -1;
    }

    // =========================================================================
    // Default Scale Persistence
    // =========================================================================
    float MrAutoPitchView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrAutoPitchDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrAutoPitchView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrAutoPitchDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrAutoPitchView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrAutoPitchDefaultScale);
        props.saveIfNeeded();
    }

    // =========================================================================
    // Interactive Child Components (transparent hit/focus/accessibility)
    // =========================================================================
    struct MrAutoPitchView::ActionButton final : public juce::Component, public juce::SettableTooltipClient
    {
        ActionButton (const juce::String& titleText, const juce::String& tipText)
        {
            setWantsKeyboardFocus (true);
            setTitle (titleText);
            setDescription (tipText);
            setTooltip (tipText);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void setActionEnabled (bool en)
        {
            if (enabledFlag != en)
            {
                enabledFlag = en;
                setWantsKeyboardFocus (en);
                setMouseCursor (en ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            if (! enabledFlag)
                return;
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (std::min (r.getWidth(), r.getHeight()) * 0.22f, 3.0f, 8.0f);
            if (hovered)
            {
                g.setColour (colour::text.withAlpha (0.08f));
                g.fillRoundedRectangle (r, rad);
                g.setColour (colour::accent.withAlpha (0.65f));
                g.drawRoundedRectangle (r, rad, 1.0f);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r, rad, 1.8f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! enabledFlag || e.mods.isPopupMenu())
                return;
            grabKeyboardFocus();
            if (onClickWithMods) onClickWithMods (e.mods);
            else if (onClick)    onClick();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (! enabledFlag)
                return false;
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (onClickWithMods) onClickWithMods (k.getModifiers());
                else if (onClick)    onClick();
                return true;
            }
            return false;
        }

        std::function<void()> onClick;
        std::function<void (juce::ModifierKeys)> onClickWithMods;
        bool hovered = false;
        bool enabledFlag = true;
    };

    struct MrAutoPitchView::HeaderSwitch final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit HeaderSwitch (MrAutoPitchView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Plug-in processing Active / Bypass");
            setDescription ("Toggle host processing bypass.");
            setTooltip ("Active / Bypass (Space or Enter toggles)");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            if (hovered)
            {
                g.setColour (colour::text.withAlpha (0.06f));
                g.fillRoundedRectangle (r, 8.0f);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r, 8.0f, 1.8f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu()) return;
            grabKeyboardFocus();
            owner.setBypassed (! owner.isBypassed());
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.setBypassed (! owner.isBypassed());
                return true;
            }
            return false;
        }

        MrAutoPitchView& owner;
        bool hovered = false;
    };

    struct MrAutoPitchView::BankToggle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit BankToggle (MrAutoPitchView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("A/B comparison bank selector");
            setDescription ("Compare Bank A and Bank B vocal tuning settings.");
            setTooltip ("Select Bank A or Bank B (Left/Right arrows switch)");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paint (juce::Graphics& g) override
        {
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 7.0f, 1.8f);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu()) return;
            grabKeyboardFocus();
            owner.selectBank (e.x < getWidth() / 2 ? 0 : 1);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey)  { owner.selectBank (0); return true; }
            if (k == juce::KeyPress::rightKey) { owner.selectBank (1); return true; }
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                owner.selectBank (1 - owner.activeBankIndex());
                return true;
            }
            return false;
        }

        MrAutoPitchView& owner;
    };

    struct MrAutoPitchView::RefReadout final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit RefReadout (MrAutoPitchView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("A4 Reference Frequency");
            setDescription ("430.00 to 450.00 Hz A4 reference. Click or press Enter to type exact value, Up/Down arrows step 0.10 Hz (Shift 0.01 Hz), double-click resets to 440.00 Hz.");
            setTooltip ("A4 Reference (430.00 - 450.00 Hz). Click to type, double-click resets to 440.00 Hz.");
            setMouseCursor (juce::MouseCursor::IBeamCursor);
        }

        void activateEditor()
        {
            if (inlineEditor == nullptr)
            {
                inlineEditor = std::make_unique<juce::TextEditor>();
                inlineEditor->setMultiLine (false);
                inlineEditor->setReturnKeyStartsNewLine (false);
                inlineEditor->setJustification (juce::Justification::centred);
                inlineEditor->setBorder (juce::BorderSize<int> (0));
                inlineEditor->onReturnKey = [this]
                {
                    const auto txt = inlineEditor->getText();
                    dismissEditor();
                    (void) owner.commitRefHzText (txt);
                };
                inlineEditor->onEscapeKey = [this] { dismissEditor(); };
                inlineEditor->onFocusLost = [this]
                {
                    if (inlineEditor != nullptr && inlineEditor->isVisible())
                    {
                        const auto txt = inlineEditor->getText();
                        dismissEditor();
                        (void) owner.commitRefHzText (txt);
                    }
                };
                addChildComponent (*inlineEditor);
            }
            const float s = owner.currentScale();
            inlineEditor->setFont (monoFont (std::clamp (13.5f * s, 9.0f, 22.0f)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, cPlot());
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setBounds (getLocalBounds().reduced (2, 2));
            inlineEditor->setText (juce::String (owner.currentRefHz(), 2), false);
            inlineEditor->setVisible (true);
            inlineEditor->grabKeyboardFocus();
            inlineEditor->selectAll();
            repaint();
        }

        void dismissEditor()
        {
            if (inlineEditor != nullptr)
                inlineEditor->setVisible (false);
            repaint();
        }

        [[nodiscard]] bool isEditing() const noexcept { return inlineEditor != nullptr && inlineEditor->isVisible(); }

        void resized() override
        {
            if (inlineEditor != nullptr)
                inlineEditor->setBounds (getLocalBounds().reduced (2, 2));
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (6.0f * owner.currentScale(), 3.0f, 9.0f);
            if (hovered && ! isEditing())
            {
                g.setColour (colour::accent.withAlpha (0.60f));
                g.drawRoundedRectangle (r, rad, 1.2f);
            }
            if (hasKeyboardFocus (true))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r, rad, 1.8f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu()) return;
            grabKeyboardFocus();
            if (e.getNumberOfClicks() >= 2)
                owner.commitRefHzText ("440.00");
            else
                activateEditor();
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::abs (wheel.deltaY) < 1.0e-4f) return;
            const double dir = wheel.deltaY > 0.0f ? 1.0 : -1.0;
            owner.stepRefHz (dir * (e.mods.isShiftDown() ? 0.01 : 0.10));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey) { activateEditor(); return true; }
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                owner.stepRefHz (k.getModifiers().isShiftDown() ? 0.01 : 0.10);
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.stepRefHz (k.getModifiers().isShiftDown() ? -0.01 : -0.10);
                return true;
            }
            return false;
        }

        MrAutoPitchView& owner;
        bool hovered = false;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // =========================================================================
    // LiveRotaryKnob: machined v5.1 rotary dial + clickable value pill
    // =========================================================================
    struct MrAutoPitchView::LiveRotaryKnob final : public juce::Component, public juce::SettableTooltipClient
    {
        LiveRotaryKnob (MrAutoPitchView& o, int idx)
            : owner (o), knobIdx (idx), spec (kLiveKnobSpecs[static_cast<size_t> (idx)])
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            updateAccessibility();
        }

        void setDisplayValue (double v, bool bypassedState)
        {
            const bool changed = std::abs (currentVal - v) > 1.0e-4 || dimBypassed != bypassedState;
            currentVal = std::clamp (v, spec.lo, spec.hi);
            dimBypassed = bypassedState;
            if (changed)
            {
                updateAccessibility();
                repaint();
            }
        }

        void updateAccessibility()
        {
            const auto valStr = owner.formatLiveKnobValue (knobIdx, currentVal);
            setTitle (spec.label);
            setDescription (juce::String (spec.label) + ": " + valStr + ". Drag vertically, Shift for precision, wheel/arrows to step, click readout to type, double-click to reset.");
            setTooltip (juce::String (spec.label) + ": " + valStr + " - drag vertically, click value to type, double-click to reset");
        }

        [[nodiscard]] juce::Rectangle<float> valueBoxRect() const noexcept
        {
            const float s = owner.currentScale();
            const float cx = getWidth() * 0.5f;
            const float bw = std::min (static_cast<float> (getWidth()) - 6.0f * s, 78.0f * s);
            const float bh = 23.0f * s;
            return { cx - bw * 0.5f, static_cast<float> (getHeight()) - bh - 4.0f * s, bw, bh };
        }

        void openInlineEditor()
        {
            if (inlineEditor == nullptr)
            {
                inlineEditor = std::make_unique<juce::TextEditor>();
                inlineEditor->setMultiLine (false);
                inlineEditor->setReturnKeyStartsNewLine (false);
                inlineEditor->setJustification (juce::Justification::centred);
                inlineEditor->setBorder (juce::BorderSize<int> (0));
                inlineEditor->onReturnKey = [this]
                {
                    const auto txt = inlineEditor->getText();
                    dismissEditor();
                    (void) owner.commitLiveKnobText (knobIdx, txt);
                };
                inlineEditor->onEscapeKey = [this] { dismissEditor(); };
                inlineEditor->onFocusLost = [this]
                {
                    if (inlineEditor != nullptr && inlineEditor->isVisible())
                    {
                        const auto txt = inlineEditor->getText();
                        dismissEditor();
                        (void) owner.commitLiveKnobText (knobIdx, txt);
                    }
                };
                addChildComponent (*inlineEditor);
            }
            const float s = owner.currentScale();
            inlineEditor->setFont (monoFont (std::clamp (12.0f * s, 8.0f, 18.0f)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, cPlot());
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setBounds (valueBoxRect().toNearestInt().reduced (1));
            inlineEditor->setText (juce::String (currentVal, spec.decimals), false);
            inlineEditor->setVisible (true);
            inlineEditor->grabKeyboardFocus();
            inlineEditor->selectAll();
            repaint();
        }

        void dismissEditor()
        {
            if (inlineEditor != nullptr)
                inlineEditor->setVisible (false);
            repaint();
        }

        [[nodiscard]] bool isEditingText() const noexcept { return inlineEditor != nullptr && inlineEditor->isVisible(); }

        void resized() override
        {
            if (inlineEditor != nullptr)
                inlineEditor->setBounds (valueBoxRect().toNearestInt().reduced (1));
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const float cx = getWidth() * 0.5f;
            const float knobCy = 57.0f * s;
            const float rFace = 22.0f * s;
            const float rArc = 27.0f * s;
            const float rTickIn = 31.0f * s;
            const float rTickOut = 33.2f * s;
            const float alpha = dimBypassed ? 0.55f : 1.0f;

            const juce::Colour accentCol = dimBypassed ? colour::textDim
                                         : (spec.secondaryAccent ? cAqua() : colour::accent);

            g.setColour (colour::text.withMultipliedAlpha (alpha));
            g.setFont (font (std::clamp (12.2f * s, 8.0f, 18.0f), Weight::semibold));
            g.drawFittedText (spec.label,
                              juce::Rectangle<int> (0, juce::roundToInt (4.0f * s), getWidth(), juce::roundToInt (18.0f * s)),
                              juce::Justification::centred, 1, 0.72f);

            g.setColour (cStroke().withMultipliedAlpha (alpha));
            for (int t = 0; t <= 12; ++t)
            {
                const double ang = -135.0 + 22.5 * static_cast<double> (t);
                const auto p0 = polarPoint (cx, knobCy, rTickIn, ang);
                const auto p1 = polarPoint (cx, knobCy, rTickOut, ang);
                g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.9f, 1.25f * s));
            }

            g.setColour (colour::canvas.withAlpha (0.55f * alpha));
            g.fillEllipse (cx - rFace * 1.08f, knobCy - rFace * 0.90f, rFace * 2.16f, rFace * 2.16f);

            constexpr float degToRad = static_cast<float> (std::numbers::pi / 180.0);
            juce::Path track;
            track.addCentredArc (cx, knobCy, rArc, rArc, 0.0f, -135.0f * degToRad, 135.0f * degToRad, true);
            g.setColour (cPlot().withMultipliedAlpha (alpha));
            g.strokePath (track, juce::PathStrokeType (std::max (2.0f, 5.2f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (colour::lineStrong.withMultipliedAlpha (alpha));
            g.strokePath (track, juce::PathStrokeType (std::max (1.5f, 3.2f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            const double valAngleDeg = spec.bipolar
                                           ? (currentVal < 0.0 ? 135.0 * (currentVal / std::max (1.0e-6, -spec.lo))
                                                               : 135.0 * (currentVal / std::max (1.0e-6, spec.hi)))
                                           : (-135.0 + 270.0 * (currentVal - spec.lo) / std::max (1.0e-6, spec.hi - spec.lo));
            const double startDeg = spec.bipolar ? 0.0 : -135.0;
            if (std::abs (valAngleDeg - startDeg) > 0.5)
            {
                juce::Path activeArc;
                activeArc.addCentredArc (cx, knobCy, rArc, rArc, 0.0f,
                                         static_cast<float> (std::min (startDeg, valAngleDeg)) * degToRad,
                                         static_cast<float> (std::max (startDeg, valAngleDeg)) * degToRad, true);
                g.setColour (accentCol.withMultipliedAlpha (alpha));
                g.strokePath (activeArc, juce::PathStrokeType (std::max (1.6f, 3.4f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            {
                juce::ColourGradient bevel (colour::controlHover.brighter (0.28f), cx, knobCy - rFace,
                                            colour::canvas.darker (0.25f), cx, knobCy + rFace, false);
                g.setGradientFill (bevel);
                g.fillEllipse (cx - rFace, knobCy - rFace, rFace * 2.0f, rFace * 2.0f);
                g.setColour (colour::canvas.withAlpha (0.85f));
                g.drawEllipse (cx - rFace, knobCy - rFace, rFace * 2.0f, rFace * 2.0f, 1.0f);

                const float rInner = rFace - std::max (1.5f, 2.0f * s);
                juce::ColourGradient face (colour::controlHover.brighter (0.14f), cx - rInner * 0.2f, knobCy - rInner * 0.4f,
                                           colour::control.darker (0.25f), cx, knobCy + rInner, true);
                g.setGradientFill (face);
                g.fillEllipse (cx - rInner, knobCy - rInner, rInner * 2.0f, rInner * 2.0f);
            }

            const auto pIn = polarPoint (cx, knobCy, 10.5f * s, valAngleDeg);
            const auto pOut = polarPoint (cx, knobCy, 18.0f * s, valAngleDeg);
            g.setColour (colour::text.withMultipliedAlpha (alpha));
            g.drawLine (pIn.x, pIn.y, pOut.x, pOut.y, std::max (1.5f, 2.4f * s));

            const auto bead = polarPoint (cx, knobCy, rArc, valAngleDeg);
            const float beadR = std::max (2.0f, 3.0f * s);
            g.setColour (accentCol.withMultipliedAlpha (alpha));
            g.fillEllipse (bead.x - beadR, bead.y - beadR, beadR * 2.0f, beadR * 2.0f);
            g.setColour (cPlot());
            g.drawEllipse (bead.x - beadR, bead.y - beadR, beadR * 2.0f, beadR * 2.0f, 0.9f);

            const auto vb = valueBoxRect();
            g.setColour (cPlot().withMultipliedAlpha (alpha));
            g.fillRoundedRectangle (vb, std::clamp (5.0f * s, 3.0f, 7.0f));
            g.setColour ((hovered ? colour::accent : cHair()).withMultipliedAlpha (alpha));
            g.drawRoundedRectangle (vb, std::clamp (5.0f * s, 3.0f, 7.0f), 1.0f);

            if (! isEditingText())
            {
                g.setColour (accentCol.withMultipliedAlpha (alpha));
                g.setFont (monoFont (std::clamp (12.0f * s, 8.0f, 17.0f)));
                g.drawFittedText (owner.formatLiveKnobValue (knobIdx, currentVal),
                                  vb.toNearestInt().reduced (3, 0), juce::Justification::centred, 1, 0.72f);
            }

            if (hasKeyboardFocus (true))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 6.0f, 1.5f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void applyUiValue (double uiVal, bool checkpoint)
        {
            const double clamped = std::clamp (std::round (uiVal / spec.step) * spec.step, spec.lo, spec.hi);
            const float dspVal = static_cast<float> (spec.percentScaled ? (clamped * 0.01) : clamped);
            owner.edit ([id = spec.paramId, dspVal] (model::Effect& e) { e.params[id] = dspVal; }, checkpoint);
            owner.syncBankFromEffect();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu()) return;
            grabKeyboardFocus();
            if (valueBoxRect().contains (e.position))
            {
                openInlineEditor();
                return;
            }
            dragging = true;
            dragStarted = false;
            dragStartY = e.position.y;
            dragStartVal = currentVal;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging) return;
            const float s = std::max (0.35f, owner.currentScale());
            const float dy = (dragStartY - e.position.y) / s;
            if (! dragStarted && std::abs (dy) < 2.0f) return;
            if (! dragStarted)
            {
                owner.studio.checkpoint();
                owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, spec.paramId, true);
                dragStarted = true;
            }
            const double rate = e.mods.isShiftDown() ? (spec.step * 0.25) : ((spec.hi - spec.lo) / 170.0);
            applyUiValue (dragStartVal + static_cast<double> (dy) * rate, false);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging)
            {
                dragging = false;
                if (dragStarted)
                {
                    dragStarted = false;
                    owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, spec.paramId, false);
                }
            }
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (valueBoxRect().contains (e.position)) return;
            applyUiValue (spec.def, true);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::abs (wheel.deltaY) < 1.0e-4f) return;
            const double dir = wheel.deltaY > 0.0f ? 1.0 : -1.0;
            const double mult = e.mods.isShiftDown() ? 1.0 : (spec.hi - spec.lo > 100.0 ? 5.0 : 1.0);
            applyUiValue (currentVal + dir * spec.step * mult, true);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey) { openInlineEditor(); return true; }
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey
                || k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                const double dir = (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey) ? 1.0 : -1.0;
                const double mult = k.getModifiers().isShiftDown() ? 1.0 : (spec.hi - spec.lo > 100.0 ? 5.0 : 1.0);
                applyUiValue (currentVal + dir * spec.step * mult, true);
                return true;
            }
            return false;
        }

        MrAutoPitchView& owner;
        int knobIdx = 0;
        LiveKnobSpec spec;
        double currentVal = 0.0;
        bool dimBypassed = false;
        bool hovered = false;
        bool dragging = false;
        bool dragStarted = false;
        float dragStartY = 0.0f;
        double dragStartVal = 0.0;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // =========================================================================
    // ResizeHandle (50%..200%, double-click resets to 100%)
    // =========================================================================
    struct MrAutoPitchView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrAutoPitchView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Resize plug-in window");
            setTooltip ("Drag to resize (50% - 200%). Double-click or press Enter to reset to 100%.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (3.0f);
            const auto col = (hovering || dragging || hasKeyboardFocus (false)) ? colour::accent : colour::textDim;
            tabler::draw (g, tabler::Icon::resizeCorner, r, col, 1.7f);
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 4.0f, 1.5f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            dragging = true;
            startScale = owner.currentScale();
            startScreen = e.getScreenPosition();
            owner.draggingScale = true;
            owner.liveDragScale = startScale;
            owner.repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging) return;
            const auto delta = e.getScreenPosition() - startScreen;
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrAutoPitchView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrAutoPitchView::baseHeight);
            const float next = MrAutoPitchView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
            owner.liveDragScale = next;
            if (owner.onScaleRequested)
                owner.onScaleRequested (next);
            owner.repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            dragging = false;
            owner.draggingScale = false;
            owner.repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (owner.onScaleRequested)
                owner.onScaleRequested (MrAutoPitchView::defaultScale);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey)
            {
                if (owner.onScaleRequested) owner.onScaleRequested (MrAutoPitchView::defaultScale);
                return true;
            }
            return false;
        }

        MrAutoPitchView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================
    // Owner-Contained Overlays (Choice / Presets / Looks / Clips, Controls, Help, Save, Confirm)
    // =========================================================================
    struct MrAutoPitchView::ChoiceOverlay final : public juce::Component
    {
        struct Item { juce::String label; juce::String sub; bool selected = false; std::function<void()> onPick; };

        explicit ChoiceOverlay (MrAutoPitchView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setInterceptsMouseClicks (true, true);
            searchBox.setMultiLine (false);
            searchBox.setTextToShowWhenEmpty ("Search...", colour::textFaint);
            searchBox.onTextChange = [this] { rebuildFilter(); };
            searchBox.onEscapeKey = [this] { dismiss(); };
            addChildComponent (searchBox);
        }

        void open (const juce::String& hdrTitle, std::vector<Item> all, bool enableSearch)
        {
            titleText = hdrTitle;
            allItems = std::move (all);
            searchable = enableSearch;
            scrollOffset = 0;
            hoverRow = -1;
            searchBox.setText ({}, false);
            searchBox.setVisible (searchable);
            rebuildFilter();
            setVisible (true);
            toFront (true);
            resized();
            if (searchable) searchBox.grabKeyboardFocus();
            else            grabKeyboardFocus();
        }

        void dismiss()
        {
            setVisible (false);
            owner.repaint();
        }

        void rebuildFilter()
        {
            filtered.clear();
            const auto q = searchBox.getText().trim().toLowerCase();
            for (const auto& it : allItems)
                if (q.isEmpty() || it.label.toLowerCase().contains (q) || it.sub.toLowerCase().contains (q))
                    filtered.push_back (it);
            scrollOffset = 0;
            repaint();
        }

        [[nodiscard]] juce::Rectangle<int> cardBounds() const
        {
            const int w = std::min (getWidth() - 36, 460);
            const int maxRows = std::min (10, std::max (3, static_cast<int> (filtered.size())));
            const int h = std::min (getHeight() - 36, (searchable ? 92 : 54) + maxRows * 36 + 14);
            return getLocalBounds().withSizeKeepingCentre (w, h);
        }

        void resized() override
        {
            const auto card = cardBounds();
            if (searchable)
                searchBox.setBounds (card.getX() + 14, card.getY() + 46, card.getWidth() - 28, 30);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::canvas.withAlpha (0.58f));
            const auto card = cardBounds();
            g.setColour (cCard());
            g.fillRoundedRectangle (card.toFloat(), 10.0f);
            g.setColour (cStroke());
            g.drawRoundedRectangle (card.toFloat(), 10.0f, 1.2f);

            auto hdr = card.withHeight (40).reduced (14, 0);
            g.setColour (colour::text);
            g.setFont (font (15.0f, Weight::semibold));
            g.drawFittedText (titleText, hdr.withTrimmedRight (28), juce::Justification::centredLeft, 1);
            g.setColour (colour::textDim);
            g.drawText ("X", hdr.removeFromRight (24), juce::Justification::centred);
            g.setColour (cHair());
            g.drawHorizontalLine (card.getY() + 40, static_cast<float> (card.getX() + 12), static_cast<float> (card.getRight() - 12));

            const int listTop = card.getY() + (searchable ? 86 : 48);
            const juce::Rectangle<int> listArea (card.getX() + 12, listTop, card.getWidth() - 24, card.getBottom() - listTop - 10);
            g.saveState();
            g.reduceClipRegion (listArea);
            if (filtered.empty())
            {
                g.setColour (colour::textDim);
                g.setFont (font (12.5f));
                g.drawText ("No matching items.", listArea, juce::Justification::centred);
            }
            else
            {
                int y = listArea.getY() - scrollOffset;
                for (int i = 0; i < static_cast<int> (filtered.size()); ++i)
                {
                    const auto& it = filtered[static_cast<size_t> (i)];
                    const juce::Rectangle<int> row (listArea.getX(), y, listArea.getWidth(), 32);
                    if (row.getBottom() >= listArea.getY() && row.getY() <= listArea.getBottom())
                    {
                        const bool hl = (i == hoverRow);
                        g.setColour (it.selected ? colour::accent.withAlpha (0.20f)
                                                 : (hl ? cControl().brighter (0.08f) : cControl()));
                        g.fillRoundedRectangle (row.toFloat(), 6.0f);
                        g.setColour (it.selected || hl ? colour::accent : cHair());
                        g.drawRoundedRectangle (row.toFloat(), 6.0f, 1.0f);

                        g.setColour (colour::text);
                        g.setFont (font (12.5f, it.selected ? Weight::semibold : Weight::medium));
                        const juce::String prefix = it.selected ? (utf8Check() + "  ") : juce::String();
                        g.drawFittedText (prefix + it.label,
                                          row.reduced (10, 0).withTrimmedRight (it.sub.isNotEmpty() ? 140 : 0),
                                          juce::Justification::centredLeft, 1, 0.8f);
                        if (it.sub.isNotEmpty())
                        {
                            g.setColour (colour::textDim);
                            g.setFont (font (11.0f));
                            g.drawFittedText (it.sub, row.reduced (10, 0).removeFromRight (136), juce::Justification::centredRight, 1, 0.75f);
                        }
                    }
                    y += 36;
                }
            }
            g.restoreState();
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto card = cardBounds();
            const int listTop = card.getY() + (searchable ? 86 : 48);
            const int idx = (card.contains (e.getPosition()) && e.y >= listTop)
                                ? ((e.y - listTop + scrollOffset) / 36) : -1;
            const int next = (idx >= 0 && idx < static_cast<int> (filtered.size())) ? idx : -1;
            if (next != hoverRow) { hoverRow = next; repaint(); }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto card = cardBounds();
            if (! card.contains (e.getPosition()) || (e.y < card.getY() + 40 && e.x > card.getRight() - 38))
            {
                dismiss();
                return;
            }
            const int listTop = card.getY() + (searchable ? 86 : 48);
            const int idx = e.y >= listTop ? ((e.y - listTop + scrollOffset) / 36) : -1;
            if (idx >= 0 && idx < static_cast<int> (filtered.size()))
            {
                auto fn = filtered[static_cast<size_t> (idx)].onPick;
                dismiss();
                if (fn)
                    fn();
            }
        }

        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
        {
            const auto card = cardBounds();
            const int listH = card.getHeight() - (searchable ? 96 : 58);
            const int contentH = static_cast<int> (filtered.size()) * 36;
            const int maxScroll = std::max (0, contentH - listH);
            scrollOffset = std::clamp (scrollOffset - juce::roundToInt (wheel.deltaY * 72.0f), 0, maxScroll);
            repaint();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey) { dismiss(); return true; }
            return false;
        }

        MrAutoPitchView& owner;
        juce::String titleText;
        std::vector<Item> allItems;
        std::vector<Item> filtered;
        juce::TextEditor searchBox;
        bool searchable = false;
        int scrollOffset = 0;
        int hoverRow = -1;
    };

    // =========================================================================
    // ControlsDrawer: scrollable list of all 28 Live params (including Legacy voiceRange)
    // or all 8 Note Editor controls when embedded Note Editor is active
    // =========================================================================
    struct MrAutoPitchView::ControlsDrawer final : public juce::Component
    {
        explicit ControlsDrawer (MrAutoPitchView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setInterceptsMouseClicks (true, true);
        }

        [[nodiscard]] juce::Rectangle<int> cardBounds() const
        {
            return getLocalBounds().withSizeKeepingCentre (std::min (getWidth() - 36, 480),
                                                           std::min (getHeight() - 48, 460));
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::canvas.withAlpha (0.58f));
            const auto card = cardBounds();
            g.setColour (cCard());
            g.fillRoundedRectangle (card.toFloat(), 10.0f);
            g.setColour (cStroke());
            g.drawRoundedRectangle (card.toFloat(), 10.0f, 1.2f);

            const bool noteMode = owner.isNoteEditorOpen() && owner.embeddedNoteEditor() != nullptr;
            auto hdr = card.withHeight (40).reduced (14, 0);
            g.setColour (colour::text);
            g.setFont (font (15.0f, Weight::semibold));
            g.drawFittedText (noteMode ? "Note Editor Controls (8)" : "All Live Parameters (28)",
                              hdr.withTrimmedRight (28), juce::Justification::centredLeft, 1);
            g.setColour (colour::textDim);
            g.drawText ("X", hdr.removeFromRight (24), juce::Justification::centred);
            g.setColour (cHair());
            g.drawHorizontalLine (card.getY() + 40, static_cast<float> (card.getX() + 12), static_cast<float> (card.getRight() - 12));

            const juce::Rectangle<int> listArea (card.getX() + 12, card.getY() + 46, card.getWidth() - 24, card.getHeight() - 56);
            g.saveState();
            g.reduceClipRegion (listArea);

            int y = listArea.getY() - scrollOffset;
            if (noteMode)
            {
                auto* ed = owner.embeddedNoteEditor();
                for (int i = 0; i < 8; ++i)
                {
                    const juce::Rectangle<int> row (listArea.getX(), y, listArea.getWidth(), 28);
                    g.setColour (i % 2 == 0 ? cControl() : cCard());
                    g.fillRoundedRectangle (row.toFloat(), 4.0f);
                    g.setColour (colour::text);
                    g.setFont (font (12.0f, Weight::medium));
                    g.drawText (juce::String (VocalPitchEditorView::knobLabel (i)) + " (" + VocalPitchEditorView::knobScopeLabel (i) + ")",
                                row.reduced (8, 0).withTrimmedRight (90), juce::Justification::centredLeft);
                    g.setColour (colour::accent);
                    g.setFont (monoFont (12.0f));
                    g.drawText (ed->formatKnobValue (i, ed->knobValueByIndex (i)), row.reduced (8, 0).removeFromRight (88), juce::Justification::centredRight);
                    y += 30;
                }
            }
            else
            {
                const auto& specs = dsp::mrAutoPitch::specs();
                for (size_t i = 0; i < specs.size(); ++i)
                {
                    const auto& sp = specs[i];
                    const juce::Rectangle<int> row (listArea.getX(), y, listArea.getWidth(), 26);
                    if (row.getBottom() >= listArea.getY() && row.getY() <= listArea.getBottom())
                    {
                        g.setColour (i % 2 == 0 ? cControl() : cCard());
                        g.fillRoundedRectangle (row.toFloat(), 4.0f);
                        g.setColour (colour::text);
                        g.setFont (font (11.5f, Weight::medium));
                        juce::String name = juce::String (static_cast<int> (i)) + ". " + juce::String (sp.name);
                        if (i == dsp::mrAutoPitch::voiceRangeIndex)
                            name += " (click to cycle Legacy)";
                        else if (i == dsp::mrAutoPitch::vocalProfileIndex)
                            name += " (click to cycle / Legacy)";
                        g.drawFittedText (name, row.reduced (8, 0).withTrimmedRight (120), juce::Justification::centredLeft, 1, 0.8f);

                        const float val = owner.readParam (sp.id, sp.defaultValue);
                        juce::String valTxt;
                        if (dsp::choiceCount (sp) > 0)
                            valTxt = juce::String::fromUTF8 (dsp::choiceName (sp, val).c_str());
                        else if (sp.toggle)
                            valTxt = val >= 0.5f ? "On" : "Off";
                        else if (std::string (sp.unit) == "%")
                            valTxt = juce::String (juce::roundToInt (val * 100.0f)) + "%";
                        else if (std::string (sp.id) == "refHz")
                            valTxt = juce::String (val, 2) + " Hz";
                        else
                            valTxt = juce::String (val, 1) + (sp.unit[0] != '\0' ? juce::String (" ") + sp.unit : juce::String());

                        g.setColour (colour::accent);
                        g.setFont (monoFont (11.5f));
                        g.drawFittedText (valTxt, row.reduced (8, 0).removeFromRight (116), juce::Justification::centredRight, 1, 0.8f);
                    }
                    y += 28;
                }
            }
            g.restoreState();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto card = cardBounds();
            if (! card.contains (e.getPosition()) || (e.y < card.getY() + 40 && e.x > card.getRight() - 38))
            {
                owner.setControlsDrawerOpen (false);
                return;
            }
            if (! owner.isNoteEditorOpen())
            {
                const int idx = (e.y - (card.getY() + 46) + scrollOffset) / 28;
                if (idx == dsp::mrAutoPitch::voiceRangeIndex)
                {
                    owner.setLegacyVoiceRange ((owner.currentVoiceRange + 1) % 4);
                    repaint();
                }
                else if (idx == dsp::mrAutoPitch::vocalProfileIndex)
                {
                    owner.setVocalProfile ((owner.currentVocalProfile + 1) % 8);
                    repaint();
                }
            }
        }

        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
        {
            const auto card = cardBounds();
            const int count = owner.isNoteEditorOpen() ? 8 : static_cast<int> (dsp::mrAutoPitch::specs().size());
            const int maxScroll = std::max (0, count * 28 - (card.getHeight() - 56));
            scrollOffset = std::clamp (scrollOffset - juce::roundToInt (wheel.deltaY * 72.0f), 0, maxScroll);
            repaint();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey) { owner.setControlsDrawerOpen (false); return true; }
            return false;
        }

        MrAutoPitchView& owner;
        int scrollOffset = 0;
    };

    // =========================================================================
    // HelpOverlay: owner-contained non-modal guide viewer (mr-vocal-pitchtune.json)
    // =========================================================================
    struct MrAutoPitchView::HelpOverlay final : public juce::Component
    {
        explicit HelpOverlay (MrAutoPitchView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setInterceptsMouseClicks (true, true);
            guide = guides::find ("mr-vocal-pitchtune");
        }

        [[nodiscard]] juce::Rectangle<int> cardBounds() const
        {
            return getLocalBounds().withSizeKeepingCentre (std::min (getWidth() - 36, 560),
                                                           std::min (getHeight() - 48, 480));
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::canvas.withAlpha (0.60f));
            const auto card = cardBounds();
            g.setColour (cCard());
            g.fillRoundedRectangle (card.toFloat(), 10.0f);
            g.setColour (cStroke());
            g.drawRoundedRectangle (card.toFloat(), 10.0f, 1.2f);

            auto hdr = card.withHeight (42).reduced (16, 0);
            g.setColour (colour::text);
            g.setFont (font (15.5f, Weight::semibold));
            g.drawFittedText (guide != nullptr ? juce::String::fromUTF8 (guide->title.c_str())
                                               : juce::String ("Mr Vocal PitchTune v5.1 Guide"),
                              hdr.withTrimmedRight (28), juce::Justification::centredLeft, 1);
            g.setColour (colour::textDim);
            g.drawText ("X", hdr.removeFromRight (24), juce::Justification::centred);
            g.setColour (cHair());
            g.drawHorizontalLine (card.getY() + 42, static_cast<float> (card.getX() + 12), static_cast<float> (card.getRight() - 12));

            const juce::Rectangle<int> body (card.getX() + 16, card.getY() + 50, card.getWidth() - 32, card.getHeight() - 62);
            g.saveState();
            g.reduceClipRegion (body);
            float y = static_cast<float> (body.getY() - scrollOffset);
            const float w = static_cast<float> (body.getWidth());

            if (guide != nullptr)
            {
                const auto sumF = font (12.5f);
                const float sh = measureWrappedHeight (juce::String::fromUTF8 (guide->summary.c_str()), sumF, w);
                drawWrappedText (g, juce::String::fromUTF8 (guide->summary.c_str()), sumF, colour::textDim, { static_cast<float> (body.getX()), y, w, sh + 4.0f });
                y += sh + 14.0f;

                for (const auto& step : guide->steps)
                {
                    const auto tStr = juce::String::fromUTF8 (step.title.c_str());
                    const auto bStr = juce::String::fromUTF8 (step.body.c_str());
                    const auto tf = font (13.0f, Weight::semibold);
                    const auto bf = font (12.0f);
                    g.setColour (colour::accent);
                    g.setFont (tf);
                    g.drawText (tStr, juce::Rectangle<float> (static_cast<float> (body.getX()), y, w, 18.0f), juce::Justification::centredLeft, true);
                    y += 20.0f;
                    const float bh = measureWrappedHeight (bStr, bf, w);
                    drawWrappedText (g, bStr, bf, colour::text, { static_cast<float> (body.getX()), y, w, bh + 4.0f });
                    y += bh + 12.0f;
                }
                totalContentHeight = static_cast<int> (y - static_cast<float> (body.getY() - scrollOffset));
            }
            g.restoreState();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto card = cardBounds();
            if (! card.contains (e.getPosition()) || (e.y < card.getY() + 42 && e.x > card.getRight() - 40))
                owner.setHelpOverlayOpen (false);
        }

        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
        {
            const auto card = cardBounds();
            const int maxScroll = std::max (0, totalContentHeight - (card.getHeight() - 62));
            scrollOffset = std::clamp (scrollOffset - juce::roundToInt (wheel.deltaY * 72.0f), 0, maxScroll);
            repaint();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey) { owner.setHelpOverlayOpen (false); return true; }
            return false;
        }

        MrAutoPitchView& owner;
        const model::guides::Guide* guide = nullptr;
        int scrollOffset = 0;
        mutable int totalContentHeight = 600;
    };

    // =========================================================================
    // SavePresetOverlay & ConfirmOverlay (owner-contained non-modal prompts)
    // =========================================================================
    struct MrAutoPitchView::SavePresetOverlay final : public juce::Component
    {
        explicit SavePresetOverlay (MrAutoPitchView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setInterceptsMouseClicks (true, true);
            nameBox.setMultiLine (false);
            nameBox.setTextToShowWhenEmpty ("My Vocal Preset", colour::textFaint);
            nameBox.onReturnKey = [this] { commitSave(); };
            nameBox.onEscapeKey = [this] { owner.setSaveOverlayOpen (false); };
            addAndMakeVisible (nameBox);
        }

        void open()
        {
            errorText.clear();
            nameBox.setText ({}, false);
            setVisible (true);
            toFront (true);
            resized();
            nameBox.grabKeyboardFocus();
        }

        void commitSave()
        {
            const auto trimmed = nameBox.getText().trim();
            if (trimmed.isEmpty())
            {
                errorText = "Enter a preset name.";
                repaint();
                return;
            }
            const auto* fx = owner.effect();
            if (fx == nullptr)
                return;
            effectPresets::UserPreset up;
            up.type = dsp::EffectType::mrAutoPitch;
            up.name = trimmed;
            up.params = fx->params;
            const auto folder = effectPresets::folderFor (owner.studio.userLibraryFolder(), dsp::EffectType::mrAutoPitch);
            const auto res = effectPresets::save (folder, up);
            if (res.failed())
            {
                errorText = res.getErrorMessage();
                repaint();
                return;
            }
            owner.reloadUserPresets();
            auto& b = owner.banks[static_cast<size_t> (owner.activeBank)];
            b.presetName = trimmed;
            b.isUserPreset = true;
            b.presetBaseline = fx->params;
            b.presetIndex = 5;
            for (size_t i = 0; i < owner.userPresets.size(); ++i)
                if (owner.userPresets[i].name.equalsIgnoreCase (trimmed))
                    b.presetIndex = 5 + static_cast<int> (i);
            owner.setSaveOverlayOpen (false);
            owner.repaint();
        }

        [[nodiscard]] juce::Rectangle<int> cardBounds() const
        {
            return getLocalBounds().withSizeKeepingCentre (std::min (getWidth() - 40, 380), 170);
        }

        void resized() override
        {
            const auto card = cardBounds();
            nameBox.setBounds (card.getX() + 16, card.getY() + 56, card.getWidth() - 32, 32);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::canvas.withAlpha (0.58f));
            const auto card = cardBounds();
            g.setColour (cCard());
            g.fillRoundedRectangle (card.toFloat(), 10.0f);
            g.setColour (cStroke());
            g.drawRoundedRectangle (card.toFloat(), 10.0f, 1.2f);
            g.setColour (colour::text);
            g.setFont (font (14.5f, Weight::semibold));
            g.drawText ("Save User Preset", card.withHeight (42).reduced (16, 0), juce::Justification::centredLeft);

            if (errorText.isNotEmpty())
            {
                g.setColour (colour::danger);
                g.setFont (font (11.5f));
                g.drawText (errorText, card.getX() + 16, card.getY() + 92, card.getWidth() - 32, 18, juce::Justification::centredLeft);
            }

            const juce::Rectangle<int> saveBtnR (card.getRight() - 108, card.getBottom() - 42, 92, 28);
            const juce::Rectangle<int> cancelBtnR (saveBtnR.getX() - 88, saveBtnR.getY(), 80, 28);
            g.setColour (cControl());
            g.fillRoundedRectangle (cancelBtnR.toFloat(), 6.0f);
            g.setColour (cHair());
            g.drawRoundedRectangle (cancelBtnR.toFloat(), 6.0f, 1.0f);
            g.setColour (colour::text);
            g.setFont (font (12.0f, Weight::semibold));
            g.drawText ("Cancel", cancelBtnR, juce::Justification::centred);

            g.setColour (colour::accent);
            g.fillRoundedRectangle (saveBtnR.toFloat(), 6.0f);
            g.setColour (bestInkOn (colour::accent));
            g.drawText ("Save", saveBtnR, juce::Justification::centred);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto card = cardBounds();
            const juce::Rectangle<int> saveBtnR (card.getRight() - 108, card.getBottom() - 42, 92, 28);
            const juce::Rectangle<int> cancelBtnR (saveBtnR.getX() - 88, saveBtnR.getY(), 80, 28);
            if (! card.contains (e.getPosition()) || cancelBtnR.contains (e.getPosition()))
                owner.setSaveOverlayOpen (false);
            else if (saveBtnR.contains (e.getPosition()))
                commitSave();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey) { owner.setSaveOverlayOpen (false); return true; }
            return false;
        }

        MrAutoPitchView& owner;
        juce::TextEditor nameBox;
        juce::String errorText;
    };

    struct MrAutoPitchView::ConfirmOverlay final : public juce::Component
    {
        explicit ConfirmOverlay (MrAutoPitchView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setInterceptsMouseClicks (true, true);
        }

        void open (const juce::String& t, const juce::String& msg, const juce::String& okLbl, std::function<void()> onOk)
        {
            title = t;
            body = msg;
            confirmLabel = okLbl;
            onConfirm = std::move (onOk);
            setVisible (true);
            toFront (true);
            grabKeyboardFocus();
            repaint();
        }

        [[nodiscard]] juce::Rectangle<int> cardBounds() const
        {
            return getLocalBounds().withSizeKeepingCentre (std::min (getWidth() - 40, 440), 184);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::canvas.withAlpha (0.60f));
            const auto card = cardBounds();
            g.setColour (cCard());
            g.fillRoundedRectangle (card.toFloat(), 10.0f);
            g.setColour (cStroke());
            g.drawRoundedRectangle (card.toFloat(), 10.0f, 1.2f);
            g.setColour (colour::text);
            g.setFont (font (15.0f, Weight::semibold));
            g.drawText (title, card.withHeight (42).reduced (16, 0), juce::Justification::centredLeft);

            drawWrappedText (g, body, font (12.5f), colour::textDim,
                             juce::Rectangle<float> (static_cast<float> (card.getX() + 16), static_cast<float> (card.getY() + 48),
                                                     static_cast<float> (card.getWidth() - 32), 84.0f));

            const juce::Rectangle<int> okBtnR (card.getRight() - 184, card.getBottom() - 42, 168, 28);
            const juce::Rectangle<int> cancelBtnR (okBtnR.getX() - 88, okBtnR.getY(), 80, 28);
            g.setColour (cControl());
            g.fillRoundedRectangle (cancelBtnR.toFloat(), 6.0f);
            g.setColour (cHair());
            g.drawRoundedRectangle (cancelBtnR.toFloat(), 6.0f, 1.0f);
            g.setColour (colour::text);
            g.setFont (font (12.0f, Weight::semibold));
            g.drawText ("Cancel", cancelBtnR, juce::Justification::centred);

            g.setColour (colour::accent);
            g.fillRoundedRectangle (okBtnR.toFloat(), 6.0f);
            g.setColour (bestInkOn (colour::accent));
            g.drawText (confirmLabel, okBtnR, juce::Justification::centred);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto card = cardBounds();
            const juce::Rectangle<int> okBtnR (card.getRight() - 184, card.getBottom() - 42, 168, 28);
            const juce::Rectangle<int> cancelBtnR (okBtnR.getX() - 88, okBtnR.getY(), 80, 28);
            if (! card.contains (e.getPosition()) || cancelBtnR.contains (e.getPosition()))
            {
                setVisible (false);
                owner.repaint();
                return;
            }
            if (okBtnR.contains (e.getPosition()))
            {
                auto fn = std::move (onConfirm);
                setVisible (false);
                if (fn)
                    fn();
                owner.repaint();
            }
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey) { setVisible (false); owner.repaint(); return true; }
            return false;
        }

        MrAutoPitchView& owner;
        juce::String title, body, confirmLabel;
        std::function<void()> onConfirm;
    };

    // =========================================================================
    // Construction & Destruction
    // =========================================================================
    MrAutoPitchView::MrAutoPitchView (Studio& s, model::Id id)
        : studio (s), effectId (id), songGenAtOpen (s.songGeneration())
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        reloadUserPresets();

        // Initialize Bank A from current effect params and Bank B from Tight Pop character preset
        {
            const auto& presets = dsp::builtInPresets (dsp::EffectType::mrAutoPitch);
            const auto& specs = dsp::mrAutoPitch::specs();
            std::map<std::string, float> defaults;
            for (const auto& sp : specs)
                defaults[sp.id] = sp.defaultValue;
            if (const auto* e = effect())
                for (const auto& [k, v] : e->params)
                    defaults[k] = v;

            banks[0].presetName = presets.empty() ? "Natural Lead" : juce::String::fromUTF8 (presets[0].name.c_str());
            banks[0].presetIndex = 0;
            banks[0].params = defaults;
            banks[0].presetBaseline = defaults;
            if (! presets.empty())
                for (const auto& [k, v] : presets[0].params)
                    banks[0].presetBaseline[k] = v;

            banks[1].params = defaults;
            const int bIdx = presets.size() > 2 ? 2 : 0;
            banks[1].presetIndex = bIdx;
            banks[1].presetName = presets.empty() ? "Tight Pop" : juce::String::fromUTF8 (presets[static_cast<size_t> (bIdx)].name.c_str());
            if (! presets.empty())
                for (const auto& [k, v] : presets[static_cast<size_t> (bIdx)].params)
                    banks[1].params[k] = v;
            banks[1].presetBaseline = banks[1].params;
        }

        // Header interactive controls
        logoBtn = std::make_unique<ActionButton> ("Mr Vocal PitchTune Look", "Choose Look theme");
        logoBtn->onClick = [this] { setLookOverlayOpen (true); };
        addAndMakeVisible (*logoBtn);

        prevPresetBtn = std::make_unique<ActionButton> ("Previous preset", "Recall previous vocal tuning preset");
        prevPresetBtn->onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (*prevPresetBtn);

        presetBtn = std::make_unique<ActionButton> ("Preset selector", "Browse and search tuning presets");
        presetBtn->onClick = [this] { setPresetOverlayOpen (true); };
        addAndMakeVisible (*presetBtn);

        nextPresetBtn = std::make_unique<ActionButton> ("Next preset", "Recall next vocal tuning preset");
        nextPresetBtn->onClick = [this] { stepPreset (+1); };
        addAndMakeVisible (*nextPresetBtn);

        restorePresetBtn = std::make_unique<ActionButton> ("Restore preset", "Restore active bank to current preset");
        restorePresetBtn->onClick = [this] { restoreActiveBankToPreset(); };
        addAndMakeVisible (*restorePresetBtn);

        bankToggle = std::make_unique<BankToggle> (*this);
        addAndMakeVisible (*bankToggle);

        copyBankBtn = std::make_unique<ActionButton> ("Copy A/B bank", "Copy active bank to the inactive bank");
        copyBankBtn->onClick = [this] { copyActiveBankToOther(); };
        addAndMakeVisible (*copyBankBtn);

        activeSwitch = std::make_unique<HeaderSwitch> (*this);
        addAndMakeVisible (*activeSwitch);

        // Live setup controls
        liveModeBtn = std::make_unique<ActionButton> ("Live mode", "Real-time Live vocal pitch correction (active)");
        liveModeBtn->onClick = [this] { closeEmbeddedNoteEditor (false); };
        addAndMakeVisible (*liveModeBtn);

        noteEditorBtn = std::make_unique<ActionButton> ("Note Editor", "Open foreground Note Editor for a vocal clip on this channel");
        noteEditorBtn->onClick = [this] { openNoteEditorFromLive(); };
        addAndMakeVisible (*noteEditorBtn);

        followBtn = std::make_unique<ActionButton> ("Follow Song Info", "Follow Song Info key automatically, or switch to manual override");
        followBtn->onClick = [this] { setFollowSongInfo (! followSongKey); };
        addAndMakeVisible (*followBtn);

        keyBtn = std::make_unique<ActionButton> ("Manual Key", "Choose manual key root (switches Follow Song Info off)");
        keyBtn->onClick = [this] { openKeyChoiceOverlay(); };
        addAndMakeVisible (*keyBtn);

        scaleBtn = std::make_unique<ActionButton> ("Scale", "Choose scale mode (switches Follow Song Info off)");
        scaleBtn->onClick = [this] { openScaleChoiceOverlay(); };
        addAndMakeVisible (*scaleBtn);

        formantBtn = std::make_unique<ActionButton> ("Preserve Formants", "Toggle real-time vocal-tract formant preservation");
        formantBtn->onClick = [this] { setFormantPreserve (! formantPreserveOn); };
        addAndMakeVisible (*formantBtn);

        for (int i = 0; i < 7; ++i)
        {
            double lo = 62.0, hi = 1600.0;
            dsp::mrAutoPitch::vocalRangeBoundsHz (0, i + 1, lo, hi);
            vocalRangeBtns[static_cast<size_t> (i)] = std::make_unique<ActionButton> (
                kVocalProfileLabels[static_cast<size_t> (i)],
                juce::String (kVocalProfileLabels[static_cast<size_t> (i)]) + " vocal search range ("
                + juce::String (juce::roundToInt (lo)) + " - " + juce::String (juce::roundToInt (hi)) + " Hz)");
            vocalRangeBtns[static_cast<size_t> (i)]->onClick = [this, i] { setVocalProfile (i + 1); };
            addAndMakeVisible (*vocalRangeBtns[static_cast<size_t> (i)]);
        }

        refMinusBtn = std::make_unique<ActionButton> ("Lower A4 Reference", "Lower A4 by 0.10 Hz (Shift: 0.01 Hz)");
        refMinusBtn->onClickWithMods = [this] (juce::ModifierKeys m) { stepRefHz (m.isShiftDown() ? -0.01 : -0.10); };
        addAndMakeVisible (*refMinusBtn);

        refReadout = std::make_unique<RefReadout> (*this);
        addAndMakeVisible (*refReadout);

        refPlusBtn = std::make_unique<ActionButton> ("Raise A4 Reference", "Raise A4 by 0.10 Hz (Shift: 0.01 Hz)");
        refPlusBtn->onClickWithMods = [this] (juce::ModifierKeys m) { stepRefHz (m.isShiftDown() ? 0.01 : 0.10); };
        addAndMakeVisible (*refPlusBtn);

        holdBtn = std::make_unique<ActionButton> ("Hold Pitch Meter", "Freeze circular pitch meter display (does not affect audio)");
        holdBtn->onClick = [this] { setHoldEnabled (! holdActive); };
        addAndMakeVisible (*holdBtn);

        for (int i = 0; i < 9; ++i)
        {
            liveKnobs[static_cast<size_t> (i)] = std::make_unique<LiveRotaryKnob> (*this, i);
            addAndMakeVisible (*liveKnobs[static_cast<size_t> (i)]);
        }

        // Footer interactive controls
        controlsBtn = std::make_unique<ActionButton> ("Controls Drawer", "Show all parameters including Legacy detector range");
        controlsBtn->onClick = [this] { setControlsDrawerOpen (! isControlsDrawerOpen()); };
        addAndMakeVisible (*controlsBtn);

        initBtn = std::make_unique<ActionButton> ("Init", "Initialize current bank to defaults");
        initBtn->onClick = [this] { initCurrentBank(); };
        addAndMakeVisible (*initBtn);

        saveBtn = std::make_unique<ActionButton> ("Save Preset", "Save current settings as a user preset");
        saveBtn->onClick = [this] { setSaveOverlayOpen (true); };
        addAndMakeVisible (*saveBtn);

        deleteBtn = std::make_unique<ActionButton> ("Delete User Preset", "Delete the currently selected user preset");
        deleteBtn->onClick = [this] { deleteActiveUserPreset(); };
        addAndMakeVisible (*deleteBtn);

        helpBtn = std::make_unique<ActionButton> ("Help", "Open Mr Vocal PitchTune v5.1 user guide");
        helpBtn->onClick = [this] { setHelpOverlayOpen (! isHelpOverlayOpen()); };
        addAndMakeVisible (*helpBtn);

        lookBtn = std::make_unique<ActionButton> ("Look Switcher", "Switch between all 14 factory Looks and custom JSON Looks");
        lookBtn->onClick = [this] { setLookOverlayOpen (true); };
        addAndMakeVisible (*lookBtn);

        undoBtn = std::make_unique<ActionButton> ("Undo", "Undo last change (Ctrl+Z)");
        undoBtn->onClick = [this]
        {
            if (isNoteEditorOpen() && embeddedEditor != nullptr)
                (void) embeddedEditor->undoDraft();
            else
                studio.undo();
        };
        addAndMakeVisible (*undoBtn);

        redoBtn = std::make_unique<ActionButton> ("Redo", "Redo change (Ctrl+Shift+Z)");
        redoBtn->onClick = [this]
        {
            if (isNoteEditorOpen() && embeddedEditor != nullptr)
                (void) embeddedEditor->redoDraft();
            else
                studio.redo();
        };
        addAndMakeVisible (*redoBtn);

        zoomBtn = std::make_unique<ActionButton> ("Zoom", "Choose UI scale (50% - 200%)");
        zoomBtn->onClick = [this]
        {
            const auto pos = zoomBtn->getScreenBounds().getTopLeft();
            showScaleMenu (pos);
        };
        addAndMakeVisible (*zoomBtn);

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        // Owner-contained overlays (always stacked above embedded editor & live controls)
        choiceOverlay = std::make_unique<ChoiceOverlay> (*this);
        controlsDrawer = std::make_unique<ControlsDrawer> (*this);
        helpOverlay = std::make_unique<HelpOverlay> (*this);
        saveOverlay = std::make_unique<SavePresetOverlay> (*this);
        confirmOverlay = std::make_unique<ConfirmOverlay> (*this);
        addChildComponent (*choiceOverlay);
        addChildComponent (*controlsDrawer);
        addChildComponent (*helpOverlay);
        addChildComponent (*saveOverlay);
        addChildComponent (*confirmOverlay);

        studio.addListener (this);
        setSize (baseWidth, baseHeight);
        refresh();
        startTimerHz (30);
    }

    MrAutoPitchView::~MrAutoPitchView()
    {
        stopTimer();
        embeddedEditor.reset();
        studio.removeListener (this);
    }

    // =========================================================================
    // Coordinate Helpers & Model Access
    // =========================================================================
    juce::Rectangle<float> MrAutoPitchView::logicalToLocal (float lx, float ly, float lw, float lh) const noexcept
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;
        return { ox + lx * s, oy + ly * s, lw * s, lh * s };
    }

    juce::Point<float> MrAutoPitchView::localToLogical (juce::Point<float> p) const noexcept
    {
        const float s = std::max (0.25f, currentScale());
        const float ox = (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;
        return { (p.x - ox) / s, (p.y - oy) / s };
    }

    model::Effect* MrAutoPitchView::effect() const
    {
        return studio.project().findEffect (effectId);
    }

    int MrAutoPitchView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    float MrAutoPitchView::readParam (const char* id, float fallback) const noexcept
    {
        if (const auto* e = effect())
            if (const auto it = e->params.find (id); it != e->params.end())
                return it->second;
        return fallback;
    }

    void MrAutoPitchView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    void MrAutoPitchView::syncBankFromEffect()
    {
        if (const auto* e = effect())
            banks[static_cast<size_t> (activeBank)].params = e->params;
    }

    void MrAutoPitchView::reloadUserPresets()
    {
        userPresets.clear();
        const auto& specs = dsp::mrAutoPitch::specs();
        for (const auto& up : effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrAutoPitch))
        {
            UserPresetEntry entry;
            entry.name = up.name;
            entry.file = up.file;
            const auto vals = effectPresets::valuesFor (up);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = vals[i];
            userPresets.push_back (std::move (entry));
        }
    }

    bool MrAutoPitchView::activeBankChangedFromPreset() const
    {
        const auto* e = effect();
        if (e == nullptr)
            return false;
        const auto& b = banks[static_cast<size_t> (activeBank)];
        for (const auto& [k, baseVal] : b.presetBaseline)
        {
            if (! b.isUserPreset && ! dsp::mrAutoPitch::isCharacterPresetParamId (k))
                continue;
            const float cur = readParam (k.c_str(), baseVal);
            if (std::abs (cur - baseVal) > 1.0e-3f)
                return true;
        }
        return false;
    }

    juce::String MrAutoPitchView::spellPitchClass (int pc, bool unicodeSharp) const
    {
        const int p = ((pc % 12) + 12) % 12;
        juce::String s;
        if (followSongKey && linkedSongKey)
            s = juce::String::fromUTF8 (model::scale::pitchClassName (p, *linkedSongKey).c_str());
        else if (! followSongKey)
        {
            const auto mode = (currentScaleIdx == 2 || currentScaleIdx == 4 || currentScaleIdx == 6)
                                  ? model::scale::Mode::minor : model::scale::Mode::major;
            s = juce::String::fromUTF8 (model::scale::pitchClassName (p, { currentKey, mode }).c_str());
        }
        else
            s = kSharpAscii[static_cast<size_t> (p)];
        if (unicodeSharp)
            s = s.replace ("#", utf8Sharp());
        return s;
    }

    juce::String MrAutoPitchView::spellMidiNote (int midi, bool unicodeSharp) const
    {
        if (midi < 0 || midi > 127)
            return "--";
        return spellPitchClass (midi % 12, unicodeSharp) + juce::String (static_cast<int> (std::floor (static_cast<double> (midi) / 12.0)) - 1);
    }

    // =========================================================================
    // Foreground Embedded Note Editor Layer (Requirement 1)
    // =========================================================================
    void MrAutoPitchView::setLiveBodyInteractive (bool interactive)
    {
        auto apply = [interactive] (juce::Component* c)
        {
            if (c == nullptr) return;
            c->setVisible (interactive);
            c->setInterceptsMouseClicks (interactive, interactive);
            c->setWantsKeyboardFocus (interactive);
        };
        apply (liveModeBtn.get());
        apply (noteEditorBtn.get());
        apply (followBtn.get());
        apply (keyBtn.get());
        apply (scaleBtn.get());
        apply (formantBtn.get());
        for (auto& b : vocalRangeBtns) apply (b.get());
        apply (refMinusBtn.get());
        apply (refReadout.get());
        apply (refPlusBtn.get());
        apply (holdBtn.get());
        for (auto& k : liveKnobs) apply (k.get());
    }

    bool MrAutoPitchView::openEmbeddedNoteEditor (model::Id clipId)
    {
        if (effect() == nullptr)
            return false;
        const auto* clip = studio.project().findClip (clipId);
        if (clip == nullptr || clip->kind != model::ClipKind::audio)
            return false;

        // If comp piece, prompt inside owner without native AlertWindow
        if (clip->takeGroup != model::invalidId)
        {
            openCompDetachConfirmOverlay (clipId);
            return true;
        }

        // Reactivate existing editor if it is already created for this exact clip (preserves zoom/selection/draft)
        if (embeddedEditor != nullptr && embeddedEditor->targetClipId() == clipId)
        {
            if (! editorVisible)
            {
                if (currentScale() < 0.78f && onScaleRequested)
                {
                    preEditorScale = currentScale();
                    adjustedScaleForEditor = true;
                    onScaleRequested (std::max (0.85f, preEditorScale));
                }
                editorVisible = true;
                setLiveBodyInteractive (false);
                embeddedEditor->setVisible (true);
            }
            embeddedEditor->toFront (true);
            embeddedEditor->reactivateForSameClip();
            resized();
            repaint();
            return true;
        }

        // Switching to a new clip: replace embedded editor cleanly
        embeddedEditor.reset();
        embeddedEditor = std::make_unique<VocalPitchEditorView> (studio, clipId, effectId, true);
        embeddedEditor->onRequestReturnToLive = [this] (bool restoreFocus)
        {
            closeEmbeddedNoteEditor (restoreFocus);
        };
        embeddedEditor->onEditorStateChanged = [this]
        {
            refresh();
            repaint();
        };
        addAndMakeVisible (*embeddedEditor);

        if (currentScale() < 0.78f && onScaleRequested)
        {
            preEditorScale = currentScale();
            adjustedScaleForEditor = true;
            onScaleRequested (std::max (0.85f, preEditorScale));
        }

        editorVisible = true;
        setLiveBodyInteractive (false);
        embeddedEditor->setBounds (logicalToLocal (0.0f, 58.0f, 960.0f, 581.0f).toNearestInt());
        embeddedEditor->toFront (true);
        // Ensure overlays stay above embedded editor if opened later
        if (choiceOverlay != nullptr)  choiceOverlay->toFront (false);
        if (controlsDrawer != nullptr) controlsDrawer->toFront (false);
        if (helpOverlay != nullptr)    helpOverlay->toFront (false);
        if (saveOverlay != nullptr)    saveOverlay->toFront (false);
        if (confirmOverlay != nullptr) confirmOverlay->toFront (false);

        embeddedEditor->focusPitchSheet();
        refresh();
        repaint();
        return true;
    }

    void MrAutoPitchView::closeEmbeddedNoteEditor (bool restoreFocusToButton)
    {
        if (! editorVisible)
            return;
        editorVisible = false;
        if (embeddedEditor != nullptr)
        {
            embeddedEditor->suspendAudition();
            embeddedEditor->setVisible (false);
        }
        setLiveBodyInteractive (true);
        if (adjustedScaleForEditor)
        {
            adjustedScaleForEditor = false;
            if (onScaleRequested)
                onScaleRequested (preEditorScale);
        }
        if (restoreFocusToButton && noteEditorBtn != nullptr && noteEditorBtn->isShowing())
            noteEditorBtn->grabKeyboardFocus();
        refresh();
        repaint();
    }

    bool MrAutoPitchView::isNoteEditorOpen() const noexcept
    {
        return editorVisible && embeddedEditor != nullptr && embeddedEditor->isVisible();
    }

    VocalPitchEditorView* MrAutoPitchView::embeddedNoteEditor() const noexcept
    {
        return embeddedEditor.get();
    }

    void MrAutoPitchView::openNoteEditorFromLive()
    {
        if (effect() == nullptr)
            return;
        const int ch = channel();
        const auto& song = studio.project();
        std::vector<std::pair<model::Id, juce::String>> choices;
        for (const auto& track : song.tracks)
        {
            if (track.kind != model::TrackKind::audio || track.mixerChannel != ch)
                continue;
            for (const auto& c : track.clips)
            {
                if (c.kind != model::ClipKind::audio || c.audioFile.empty())
                    continue;
                const auto fileName = juce::File (juce::String::fromUTF8 (c.audioFile.c_str())).getFileNameWithoutExtension();
                const auto rangeStr = juce::String (c.startBeat, 1) + "-" + juce::String (c.endBeat(), 1) + " b";
                choices.emplace_back (c.id, juce::String::fromUTF8 (track.name.c_str()) + " " + utf8Middot() + " " + fileName + " (" + rangeStr + ")");
            }
        }
        if (choices.empty())
        {
            studio.setMessage ("No audio clip is routed to this channel yet. Record or drop a vocal clip on this track to open Note Editor.");
            return;
        }
        if (choices.size() == 1)
        {
            (void) openEmbeddedNoteEditor (choices.front().first);
            return;
        }
        openClipChooserOverlay (choices);
    }

    void MrAutoPitchView::openClipChooserOverlay (const std::vector<std::pair<model::Id, juce::String>>& choices)
    {
        std::vector<ChoiceOverlay::Item> items;
        juce::Component::SafePointer<MrAutoPitchView> safe (this);
        const auto fxIdCopy = effectId;
        for (const auto& [cid, lbl] : choices)
        {
            items.push_back ({ lbl, "Audio clip", false, [safe, cid, fxIdCopy]
            {
                if (safe == nullptr || safe->studio.project().findEffect (fxIdCopy) == nullptr)
                    return;
                (void) safe->openEmbeddedNoteEditor (cid);
            } });
        }
        choiceOverlay->open ("Select Vocal Clip for Note Editor", std::move (items), false);
    }

    void MrAutoPitchView::openCompDetachConfirmOverlay (model::Id compClipId)
    {
        juce::Component::SafePointer<MrAutoPitchView> safe (this);
        const auto fxIdCopy = effectId;
        confirmOverlay->open (
            "Comped Vocal Clip",
            "This clip belongs to a take comp. Create an independent reversible copy on a new track so Mr Vocal PitchTune can edit it safely without altering your takes?",
            "Create Independent Copy",
            [safe, compClipId, fxIdCopy]
            {
                if (safe == nullptr || safe->studio.project().findEffect (fxIdCopy) == nullptr)
                    return;
                const auto detachedId = safe->studio.detachCompClipForPitchTune (compClipId);
                if (detachedId != model::invalidId)
                    (void) safe->openEmbeddedNoteEditor (detachedId);
            });
    }

    // =========================================================================
    // Live Tuning Actions, Presets, A/B Banks, & Overlays
    // =========================================================================
    void MrAutoPitchView::selectBank (int bankIndex)
    {
        const int next = std::clamp (bankIndex, 0, 1);
        if (next == activeBank)
            return;
        syncBankFromEffect();
        activeBank = next;
        const auto snap = banks[static_cast<size_t> (activeBank)].params;
        edit ([snap] (model::Effect& e) { e.params = snap; }, true);
        refresh();
    }

    void MrAutoPitchView::copyActiveBankToOther()
    {
        syncBankFromEffect();
        const int other = 1 - activeBank;
        banks[static_cast<size_t> (other)] = banks[static_cast<size_t> (activeBank)];
        repaint();
    }

    void MrAutoPitchView::restoreActiveBankToPreset()
    {
        const auto& b = banks[static_cast<size_t> (activeBank)];
        if (b.isUserPreset)
        {
            const auto baseline = b.presetBaseline;
            edit ([baseline] (model::Effect& e) { e.params = baseline; }, true);
        }
        else
        {
            recallFactoryPreset (b.presetIndex);
        }
        syncBankFromEffect();
        refresh();
    }

    void MrAutoPitchView::initCurrentBank()
    {
        const auto& specs = dsp::mrAutoPitch::specs();
        std::map<std::string, float> defs;
        for (const auto& sp : specs)
            defs[sp.id] = sp.defaultValue;
        edit ([defs] (model::Effect& e) { e.params = defs; }, true);
        auto& b = banks[static_cast<size_t> (activeBank)];
        b.presetName = "Natural Lead";
        b.presetIndex = 0;
        b.isUserPreset = false;
        b.params = defs;
        b.presetBaseline = defs;
        refresh();
    }

    void MrAutoPitchView::recallFactoryPreset (int factoryIndex)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrAutoPitch);
        if (presets.empty())
            return;
        const int idx = ((factoryIndex % static_cast<int> (presets.size())) + static_cast<int> (presets.size()))
                        % static_cast<int> (presets.size());
        const auto& p = presets[static_cast<size_t> (idx)];
        // Character presets apply ONLY the 7 character fields (never resetting refHz, range, formant, trim, key, mask, or song link)
        edit ([&p] (model::Effect& e)
        {
            for (const auto& [k, v] : p.params)
                if (dsp::mrAutoPitch::isCharacterPresetParamId (k))
                    e.params[k] = v;
        }, true);
        auto& b = banks[static_cast<size_t> (activeBank)];
        b.presetName = juce::String::fromUTF8 (p.name.c_str());
        b.presetIndex = idx;
        b.isUserPreset = false;
        syncBankFromEffect();
        b.presetBaseline = b.params;
        for (const auto& [k, v] : p.params)
            b.presetBaseline[k] = v;
        refresh();
    }

    void MrAutoPitchView::stepPreset (int delta)
    {
        reloadUserPresets();
        const int factoryCount = static_cast<int> (dsp::builtInPresets (dsp::EffectType::mrAutoPitch).size());
        const int total = factoryCount + static_cast<int> (userPresets.size());
        if (total <= 0)
            return;
        const int cur = banks[static_cast<size_t> (activeBank)].presetIndex;
        const int next = ((cur + delta) % total + total) % total;
        if (next < factoryCount)
        {
            recallFactoryPreset (next);
        }
        else
        {
            const auto& up = userPresets[static_cast<size_t> (next - factoryCount)];
            edit ([params = up.params] (model::Effect& e) { e.params = params; }, true);
            auto& b = banks[static_cast<size_t> (activeBank)];
            b.presetName = up.name;
            b.presetIndex = next;
            b.isUserPreset = true;
            syncBankFromEffect();
            b.presetBaseline = up.params;
            refresh();
        }
    }

    juce::String MrAutoPitchView::currentPresetLabel() const
    {
        const auto& b = banks[static_cast<size_t> (activeBank)];
        return b.presetName + (activeBankChangedFromPreset() ? " *" : "");
    }

    void MrAutoPitchView::setBypassed (bool bypass)
    {
        edit ([bypass] (model::Effect& e) { e.bypassed = bypass; }, true);
        refresh();
    }

    void MrAutoPitchView::setFollowSongInfo (bool follow)
    {
        const auto songK = studio.songKey();
        edit ([follow, songK] (model::Effect& e)
        {
            if (follow)
            {
                e.params["followSongKey"] = 1.0f;
            }
            else
            {
                if (songK.has_value())
                {
                    e.params["key"] = static_cast<float> (songK->tonic);
                    const int mappedScale = songK->mode == model::scale::Mode::minor ? 2
                                          : songK->mode == model::scale::Mode::harmonicMinor ? 6 : 1;
                    e.params["scale"] = static_cast<float> (mappedScale);
                    const auto m = model::scale::pitchClassMask (songK);
                    for (int n = 0; n < 12; ++n)
                        e.params["note" + std::to_string (n)] = ((m & (1u << n)) != 0) ? 1.0f : 0.0f;
                }
                e.params["followSongKey"] = 0.0f;
            }
        }, true);
        syncBankFromEffect();
    }

    void MrAutoPitchView::setManualKey (int keyIndex0To11)
    {
        const int k = std::clamp (keyIndex0To11, 0, 11);
        edit ([k] (model::Effect& e)
        {
            e.params["followSongKey"] = 0.0f;
            e.params["key"] = static_cast<float> (k);
            int sc = e.params.count ("scale") ? static_cast<int> (std::lround (e.params["scale"])) : 1;
            if (sc == 5)
            {
                sc = 1;
                e.params["scale"] = 1.0f;
            }
            const auto m = dsp::mrAutoPitch::scaleMask (k, sc);
            for (int n = 0; n < 12; ++n)
                e.params["note" + std::to_string (n)] = ((m & (1u << n)) != 0) ? 1.0f : 0.0f;
        }, true);
        syncBankFromEffect();
    }

    void MrAutoPitchView::setManualScale (int scaleIndex0To6)
    {
        const int sc = std::clamp (scaleIndex0To6, 0, 6);
        const auto prevMask = activeMask;
        edit ([sc, prevMask] (model::Effect& e)
        {
            e.params["followSongKey"] = 0.0f;
            e.params["scale"] = static_cast<float> (sc);
            if (sc == 5)
            {
                for (int n = 0; n < 12; ++n)
                    e.params["note" + std::to_string (n)] = ((prevMask & (1u << n)) != 0) ? 1.0f : 0.0f;
            }
            else
            {
                const int k = e.params.count ("key") ? static_cast<int> (std::lround (e.params["key"])) : 0;
                const auto m = dsp::mrAutoPitch::scaleMask (k, sc);
                for (int n = 0; n < 12; ++n)
                    e.params["note" + std::to_string (n)] = ((m & (1u << n)) != 0) ? 1.0f : 0.0f;
            }
        }, true);
        syncBankFromEffect();
    }

    void MrAutoPitchView::setFormantPreserve (bool preserve)
    {
        edit ([preserve] (model::Effect& e) { e.params["formantPreserve"] = preserve ? 1.0f : 0.0f; }, true);
        syncBankFromEffect();
    }

    void MrAutoPitchView::setVocalProfile (int profileIndex0To7)
    {
        const int prof = std::clamp (profileIndex0To7, 0, 7);
        edit ([prof] (model::Effect& e) { e.params["vocalProfile"] = static_cast<float> (prof); }, true);
        syncBankFromEffect();
    }

    void MrAutoPitchView::setLegacyVoiceRange (int legacyIndex0To3)
    {
        const int vr = std::clamp (legacyIndex0To3, 0, 3);
        edit ([vr] (model::Effect& e)
        {
            e.params["voiceRange"] = static_cast<float> (vr);
            e.params["vocalProfile"] = 0.0f; // return cleanly to Legacy detector path
        }, true);
        syncBankFromEffect();
    }

    void MrAutoPitchView::stepRefHz (double deltaHz)
    {
        const double next = std::clamp (std::round ((currentRefHz() + deltaHz) * 100.0) / 100.0, 430.0, 450.0);
        edit ([next] (model::Effect& e) { e.params["refHz"] = static_cast<float> (next); }, true);
        syncBankFromEffect();
    }

    bool MrAutoPitchView::commitRefHzText (const juce::String& text)
    {
        double parsed = 440.0;
        if (! parseNumber (text, 430.0, 450.0, 0.01, parsed))
            return false;
        edit ([parsed] (model::Effect& e) { e.params["refHz"] = static_cast<float> (parsed); }, true);
        syncBankFromEffect();
        return true;
    }

    double MrAutoPitchView::currentRefHz() const noexcept
    {
        return std::clamp (static_cast<double> (readParam ("refHz", 440.0f)), 430.0, 450.0);
    }

    void MrAutoPitchView::togglePianoKeyMidi (int midiNote)
    {
        const int pc = ((midiNote % 12) + 12) % 12;
        const std::uint16_t prevMask = activeMask;
        const bool wasOn = (prevMask & static_cast<std::uint16_t> (1u << pc)) != 0;
        // Count enabled pitch classes; always keep at least one enabled!
        int enabledCount = 0;
        for (int n = 0; n < 12; ++n)
            if ((prevMask & static_cast<std::uint16_t> (1u << n)) != 0)
                ++enabledCount;
        if (wasOn && enabledCount <= 1)
        {
            studio.setMessage ("Keep at least one target note enabled.");
            return;
        }
        // Single undo checkpoint: copy effective 12-bit scale to Custom, disable Follow Song Info, toggle pitch class
        // NEVER modifies Song Info!
        edit ([pc, prevMask] (model::Effect& e)
        {
            e.params["followSongKey"] = 0.0f;
            e.params["scale"] = 5.0f;
            for (int n = 0; n < 12; ++n)
            {
                bool on = (prevMask & static_cast<std::uint16_t> (1u << n)) != 0;
                if (n == pc)
                    on = ! on;
                e.params["note" + std::to_string (n)] = on ? 1.0f : 0.0f;
            }
        }, true);
        syncBankFromEffect();
    }

    void MrAutoPitchView::setHoldEnabled (bool hold)
    {
        if (hold == holdActive)
            return;
        if (hold)
        {
            heldReading = currentMeterReading();
            holdActive = true;
        }
        else
        {
            holdActive = false;
            heldReading = {};
        }
        repaint();
    }

    double MrAutoPitchView::liveKnobValue (int knobIndex0To8) const noexcept
    {
        if (knobIndex0To8 < 0 || knobIndex0To8 >= 9)
            return 0.0;
        const auto& sp = kLiveKnobSpecs[static_cast<size_t> (knobIndex0To8)];
        const float defDsp = static_cast<float> (sp.percentScaled ? (sp.def * 0.01) : sp.def);
        const float raw = readParam (sp.paramId, defDsp);
        return sp.percentScaled ? (static_cast<double> (raw) * 100.0) : static_cast<double> (raw);
    }

    juce::String MrAutoPitchView::formatLiveKnobValue (int knobIndex0To8, double value) const
    {
        if (knobIndex0To8 < 0 || knobIndex0To8 >= 9)
            return "--";
        const auto& sp = kLiveKnobSpecs[static_cast<size_t> (knobIndex0To8)];
        const double v = std::abs (value) < 0.04 ? 0.0 : value;
        const juce::String sign = (sp.bipolar && v > 0.0) ? "+" : "";
        const juce::String num = juce::String (v, sp.decimals);
        if (std::string (sp.unit) == "%")
            return sign + num + "%";
        return sign + num + " " + sp.unit;
    }

    bool MrAutoPitchView::commitLiveKnobText (int knobIndex0To8, const juce::String& text)
    {
        if (knobIndex0To8 < 0 || knobIndex0To8 >= 9)
            return false;
        const auto& sp = kLiveKnobSpecs[static_cast<size_t> (knobIndex0To8)];
        double parsed = sp.def;
        if (! parseNumber (text, sp.lo, sp.hi, sp.step, parsed))
            return false;
        const float dspVal = static_cast<float> (sp.percentScaled ? (parsed * 0.01) : parsed);
        edit ([id = sp.paramId, dspVal] (model::Effect& e) { e.params[id] = dspVal; }, true);
        syncBankFromEffect();
        return true;
    }

    void MrAutoPitchView::openKeyChoiceOverlay()
    {
        std::vector<ChoiceOverlay::Item> items;
        const int effKey = (followSongKey && linkedSongKey) ? linkedSongKey->tonic : currentKey;
        for (int i = 0; i < 12; ++i)
            items.push_back ({ spellPitchClass (i, true), "", i == effKey, [this, i] { setManualKey (i); } });
        choiceOverlay->open ("Key", std::move (items), false);
    }

    void MrAutoPitchView::openScaleChoiceOverlay()
    {
        std::vector<ChoiceOverlay::Item> items;
        for (int i = 0; i < 7; ++i)
            items.push_back ({ kScaleLabels[static_cast<size_t> (i)], "", ! followSongKey && i == currentScaleIdx, [this, i] { setManualScale (i); } });
        choiceOverlay->open ("Scale", std::move (items), false);
    }

    void MrAutoPitchView::setControlsDrawerOpen (bool open)
    {
        if (open) dismissAllOverlays();
        controlsDrawer->setVisible (open);
        if (open) { controlsDrawer->toFront (true); controlsDrawer->grabKeyboardFocus(); }
        repaint();
    }

    bool MrAutoPitchView::isControlsDrawerOpen() const noexcept { return controlsDrawer != nullptr && controlsDrawer->isVisible(); }

    void MrAutoPitchView::setHelpOverlayOpen (bool open)
    {
        if (open) dismissAllOverlays();
        helpOverlay->setVisible (open);
        if (open) { helpOverlay->toFront (true); helpOverlay->grabKeyboardFocus(); }
        repaint();
    }

    bool MrAutoPitchView::isHelpOverlayOpen() const noexcept { return helpOverlay != nullptr && helpOverlay->isVisible(); }

    void MrAutoPitchView::setLookOverlayOpen (bool open)
    {
        if (! open) { choiceOverlay->dismiss(); return; }
        dismissAllOverlays();
        std::vector<ChoiceOverlay::Item> items;
        const auto curId = currentLook().id;
        for (const auto& lk : looks())
        {
            const auto idCopy = lk.id;
            items.push_back ({ lk.name, lk.dark ? "Dark" : "Light", idCopy == curId, [this, idCopy]
            {
                applyLook (idCopy);
                if (auto* top = getTopLevelComponent())
                    top->sendLookAndFeelChange();
                repaint();
            } });
        }
        choiceOverlay->open ("Look", std::move (items), false);
    }

    bool MrAutoPitchView::isLookOverlayOpen() const noexcept
    {
        return choiceOverlay != nullptr && choiceOverlay->isVisible() && choiceOverlay->titleText == "Look";
    }

    void MrAutoPitchView::setPresetOverlayOpen (bool open)
    {
        if (! open) { choiceOverlay->dismiss(); return; }
        dismissAllOverlays();
        reloadUserPresets();
        std::vector<ChoiceOverlay::Item> items;
        const auto& factory = dsp::builtInPresets (dsp::EffectType::mrAutoPitch);
        const int curIdx = banks[static_cast<size_t> (activeBank)].presetIndex;
        for (int i = 0; i < static_cast<int> (factory.size()); ++i)
        {
            const auto& p = factory[static_cast<size_t> (i)];
            items.push_back ({ juce::String::fromUTF8 (p.name.c_str()), "Factory", i == curIdx,
                               [this, i] { recallFactoryPreset (i); } });
        }
        for (int i = 0; i < static_cast<int> (userPresets.size()); ++i)
        {
            const int idx = static_cast<int> (factory.size()) + i;
            const auto up = userPresets[static_cast<size_t> (i)];
            items.push_back ({ up.name, "User", idx == curIdx, [this, idx, up]
            {
                edit ([params = up.params] (model::Effect& e) { e.params = params; }, true);
                auto& b = banks[static_cast<size_t> (activeBank)];
                b.presetName = up.name;
                b.presetIndex = idx;
                b.isUserPreset = true;
                syncBankFromEffect();
                b.presetBaseline = up.params;
                refresh();
            } });
        }
        choiceOverlay->open ("Tuning Presets", std::move (items), true);
    }

    bool MrAutoPitchView::isPresetOverlayOpen() const noexcept
    {
        return choiceOverlay != nullptr && choiceOverlay->isVisible() && choiceOverlay->titleText == "Tuning Presets";
    }

    void MrAutoPitchView::setSaveOverlayOpen (bool open)
    {
        if (open) { dismissAllOverlays(); saveOverlay->open(); }
        else      { saveOverlay->setVisible (false); repaint(); }
    }

    bool MrAutoPitchView::isSaveOverlayOpen() const noexcept { return saveOverlay != nullptr && saveOverlay->isVisible(); }

    void MrAutoPitchView::deleteActiveUserPreset()
    {
        const auto& b = banks[static_cast<size_t> (activeBank)];
        if (! b.isUserPreset)
            return;
        reloadUserPresets();
        for (const auto& up : userPresets)
        {
            if (up.name.equalsIgnoreCase (b.presetName) && up.file != juce::File())
            {
                (void) up.file.deleteFile();
                break;
            }
        }
        reloadUserPresets();
        recallFactoryPreset (0);
    }

    void MrAutoPitchView::dismissAllOverlays()
    {
        if (choiceOverlay != nullptr)  choiceOverlay->setVisible (false);
        if (controlsDrawer != nullptr) controlsDrawer->setVisible (false);
        if (helpOverlay != nullptr)    helpOverlay->setVisible (false);
        if (saveOverlay != nullptr)    saveOverlay->setVisible (false);
        if (confirmOverlay != nullptr) confirmOverlay->setVisible (false);
    }

    bool MrAutoPitchView::hasAnyOverlayOpen() const noexcept
    {
        return (choiceOverlay != nullptr && choiceOverlay->isVisible())
            || (controlsDrawer != nullptr && controlsDrawer->isVisible())
            || (helpOverlay != nullptr && helpOverlay->isVisible())
            || (saveOverlay != nullptr && saveOverlay->isVisible())
            || (confirmOverlay != nullptr && confirmOverlay->isVisible());
    }

    void MrAutoPitchView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set current size as default for Mr Vocal PitchTune");
        menu.addItem (1002, "Reset Mr Vocal PitchTune default size (100%)");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrAutoPitchView> (this)] (int result)
        {
            if (safe == nullptr || result == 0)
                return;
            if (result == 1001)
                MrAutoPitchView::saveDefaultScale (safe->currentScale());
            else if (result == 1002)
            {
                MrAutoPitchView::resetDefaultScale();
                if (safe->onScaleRequested)
                    safe->onScaleRequested (MrAutoPitchView::defaultScale);
            }
            else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                safe->onScaleRequested (static_cast<float> (result) / 100.0f);
        });
    }

    // =========================================================================
    // Telemetry & Meter Reading (Consistent Tap, Unclamped Number, Clamped Arc)
    // =========================================================================
    void MrAutoPitchView::setPreviewTelemetry (std::optional<dsp::mrAutoPitch::Telemetry> preview)
    {
        previewTelemetry = std::move (preview);
        if (previewTelemetry.has_value())
            tel = *previewTelemetry;
        repaint();
    }

    MrAutoPitchView::MeterReading MrAutoPitchView::currentMeterReading() const
    {
        if (holdActive && heldReading.valid)
            return heldReading;

        MeterReading out;
        const auto& src = previewTelemetry.has_value() ? *previewTelemetry : tel;
        if (bypassed || ! src.voiced || src.targetMidi < 0)
            return out;

        const double ref = (src.refHz >= 430.0f && src.refHz <= 450.0f) ? static_cast<double> (src.refHz) : refHzValue;
        const double measuredHz = src.detectedHz > 1.0f
                                      ? static_cast<double> (src.detectedHz)
                                      : (src.detectedMidi >= 0.0f
                                             ? ref * std::pow (2.0, (static_cast<double> (src.detectedMidi) - 69.0) / 12.0)
                                             : 0.0);
        if (measuredHz <= 1.0)
            return out;

        out.valid = true;
        out.targetMidi = src.targetMidi;
        out.inputMidi = src.detectedMidi >= 0.0f ? static_cast<int> (std::lround (src.detectedMidi)) : src.targetMidi;
        out.measuredHz = measuredHz;
        out.targetHz = targetFrequencyHz (src.targetMidi, ref);
        out.signedCents = residualCents (measuredHz, src.targetMidi, ref);
        out.clampedCents = std::clamp (out.signedCents, -100.0, 100.0);
        out.targetLabel = spellMidiNote (out.targetMidi, true);
        out.inputLabel = spellMidiNote (out.inputMidi, true);
        if (out.targetMidi < keyboardMinMidi)      out.outOfRangeDir = -1;
        else if (out.targetMidi > keyboardMaxMidi) out.outOfRangeDir = +1;
        else                                       out.outOfRangeDir = 0;
        return out;
    }

    // =========================================================================
    // Listener & Timer Refresh
    // =========================================================================
    void MrAutoPitchView::projectChanged()
    {
        // Close safely on project unload or effect removal; never reopen a deleted effect!
        if (studio.songGeneration() != songGenAtOpen || effect() == nullptr)
        {
            closeEmbeddedNoteEditor (false);
            embeddedEditor.reset();
            dismissAllOverlays();
            return;
        }
        refresh();
    }

    void MrAutoPitchView::lookAndFeelChanged()
    {
        if (embeddedEditor != nullptr)
            embeddedEditor->lookAndFeelChanged();
        repaint();
    }

    void MrAutoPitchView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        bypassed = e->bypassed;
        followSongKey = readParam ("followSongKey", 1.0f) >= 0.5f;
        linkedSongKey = studio.songKey();
        currentKey = std::clamp (static_cast<int> (std::lround (readParam ("key", 0.0f))), 0, 11);
        currentScaleIdx = std::clamp (static_cast<int> (std::lround (readParam ("scale", 1.0f))), 0, 6);
        currentVoiceRange = std::clamp (static_cast<int> (std::lround (readParam ("voiceRange", 0.0f))), 0, 3);
        currentVocalProfile = std::clamp (static_cast<int> (std::lround (readParam ("vocalProfile", 0.0f))), 0, 7);
        formantPreserveOn = readParam ("formantPreserve", 1.0f) >= 0.5f;
        refHzValue = currentRefHz();

        if (followSongKey)
            activeMask = model::scale::pitchClassMask (linkedSongKey);
        else if (currentScaleIdx == 5)
        {
            std::uint16_t m = 0;
            for (int n = 0; n < 12; ++n)
                if (readParam (("note" + std::to_string (n)).c_str(), 1.0f) >= 0.5f)
                    m |= static_cast<std::uint16_t> (1u << n);
            activeMask = m == 0 ? 0x0FFFu : m;
        }
        else
            activeMask = dsp::mrAutoPitch::scaleMask (currentKey, currentScaleIdx);

        for (int i = 0; i < 9; ++i)
            liveKnobs[static_cast<size_t> (i)]->setDisplayValue (liveKnobValue (i), bypassed);

        deleteBtn->setActionEnabled (banks[static_cast<size_t> (activeBank)].isUserPreset);
        if (isNoteEditorOpen() && embeddedEditor != nullptr)
        {
            undoBtn->setActionEnabled (embeddedEditor->canUndoDraft());
            redoBtn->setActionEnabled (embeddedEditor->canRedoDraft());
        }
        else
        {
            undoBtn->setActionEnabled (studio.canUndo());
            redoBtn->setActionEnabled (studio.canRedo());
        }
        repaint();
    }

    void MrAutoPitchView::timerCallback()
    {
        if (previewTelemetry.has_value())
            return;
        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            const auto next = bypassed ? dsp::mrAutoPitch::Telemetry {} : dsp::mrAutoPitch::readTelemetry (*fx);
            if (next.sequence != tel.sequence
                || next.voiced != tel.voiced
                || next.targetMidi != tel.targetMidi
                || std::abs (next.detectedHz - tel.detectedHz) > 0.05f)
            {
                tel = next;
                if (! isNoteEditorOpen())
                    repaint();
            }
        }
        else if (tel.voiced)
        {
            tel = {};
            if (! isNoteEditorOpen())
                repaint();
        }
    }

    // =========================================================================
    // Painting
    // =========================================================================
    void MrAutoPitchView::paintHeader (juce::Graphics& g, float s) const
    {
        const auto hdr = logicalToLocal (0.0f, 0.0f, 960.0f, 58.0f);
        g.setColour (cCard());
        g.fillRect (hdr);
        g.setColour (cHair());
        g.drawHorizontalLine (juce::roundToInt (hdr.getBottom()), hdr.getX(), hdr.getRight());

        auto hRect = [this] (float x, float y, float w, float h)
        {
            return logicalToLocal (x * kHeaderScale, y * kHeaderScale, w * kHeaderScale, h * kHeaderScale);
        };

        // Waveform identity badge
        const auto badge = hRect (13.0f, 10.0f, 33.0f, 33.0f);
        g.setColour (cCard().interpolatedWith (colour::accent, 0.12f));
        g.fillRoundedRectangle (badge, 8.0f * s);
        g.setColour (cCard().interpolatedWith (colour::accent, 0.34f));
        g.drawRoundedRectangle (badge, 8.0f * s, 1.0f);
        tabler::draw (g, tabler::Icon::waveform, badge.reduced (5.5f * s), colour::accent, 1.8f);

        // Title & subtitle
        const bool compact = currentScale() < 0.70f;
        g.setColour (colour::text);
        g.setFont (font (std::clamp ((compact ? 20.0f : 18.2f) * s, 10.0f, 30.0f), Weight::semibold));
        g.drawFittedText ("Mr Vocal PitchTune",
                          hRect (55.0f, compact ? 13.0f : 9.0f, 158.0f, 22.0f).toNearestInt(),
                          juce::Justification::centredLeft, 1, 0.72f);
        if (! compact)
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.0f * s, 7.5f, 18.0f)));
            g.drawFittedText ("Live vocal pitch correction",
                              hRect (55.0f, 29.0f, 158.0f, 16.0f).toNearestInt(),
                              juce::Justification::centredLeft, 1, 0.72f);
        }

        // Preset selector bar
        const auto pBar = hRect (216.0f, 10.0f, 283.0f, 33.0f);
        g.setColour (cControl());
        g.fillRoundedRectangle (pBar, 7.0f * s);
        g.setColour (cStroke());
        g.drawRoundedRectangle (pBar, 7.0f * s, 1.0f);

        drawChevronIcon (g, hRect (223.0f, 17.0f, 18.0f, 18.0f), -1, colour::text, 1.7f * s);
        drawChevronIcon (g, hRect (473.0f, 17.0f, 18.0f, 18.0f), +1, colour::text, 1.7f * s);
        g.setColour (cHair());
        g.drawVerticalLine (juce::roundToInt (hRect (250.0f, 15.0f, 1.0f, 23.0f).getX()),
                            hRect (250.0f, 15.0f, 1.0f, 23.0f).getY(), hRect (250.0f, 15.0f, 1.0f, 23.0f).getBottom());
        g.drawVerticalLine (juce::roundToInt (hRect (465.0f, 15.0f, 1.0f, 23.0f).getX()),
                            hRect (465.0f, 15.0f, 1.0f, 23.0f).getY(), hRect (465.0f, 15.0f, 1.0f, 23.0f).getBottom());
        tabler::draw (g, tabler::Icon::search, hRect (256.0f, 19.0f, 15.0f, 15.0f), colour::textDim, 1.7f);
        drawChevronIcon (g, hRect (443.0f, 19.0f, 15.0f, 15.0f), 0, colour::textDim, 1.6f * s);

        g.setColour (colour::text);
        g.setFont (font (std::clamp (13.4f * s, 8.5f, 22.0f), Weight::semibold));
        g.drawFittedText (currentPresetLabel(), hRect (276.0f, 14.0f, 162.0f, 25.0f).toNearestInt(),
                          juce::Justification::centredLeft, 1, 0.72f);

        // Restore button
        const auto rst = hRect (506.0f, 10.0f, 34.0f, 33.0f);
        g.setColour (cControl());
        g.fillRoundedRectangle (rst, 7.0f * s);
        g.setColour (cStroke());
        g.drawRoundedRectangle (rst, 7.0f * s, 1.0f);
        tabler::draw (g, tabler::Icon::restore, rst.reduced (8.0f * s), colour::text, 1.7f);

        g.setColour (cHair());
        const auto sep1 = hRect (550.0f, 13.0f, 1.0f, 27.0f);
        g.drawVerticalLine (juce::roundToInt (sep1.getX()), sep1.getY(), sep1.getBottom());

        // A | B Bank Selector
        const auto ab = hRect (561.0f, 10.0f, 72.0f, 33.0f);
        g.setColour (cPlot());
        g.fillRoundedRectangle (ab, 7.0f * s);
        g.setColour (cStroke());
        g.drawRoundedRectangle (ab, 7.0f * s, 1.0f);
        const auto activePill = hRect (564.0f + 33.0f * static_cast<float> (activeBank), 13.0f, 33.0f, 27.0f);
        g.setColour (colour::accent);
        g.fillRoundedRectangle (activePill, 5.0f * s);
        g.setFont (font (std::clamp (14.0f * s, 8.5f, 22.0f), Weight::semibold));
        for (int b = 0; b < 2; ++b)
        {
            g.setColour (b == activeBank ? bestInkOn (colour::accent) : colour::textDim);
            g.drawText (b == 0 ? "A" : "B", hRect (564.0f + 33.0f * static_cast<float> (b), 13.0f, 33.0f, 27.0f).toNearestInt(),
                        juce::Justification::centred);
        }

        // Copy A -> B / B -> A
        const auto cp = hRect (640.0f, 10.0f, 65.0f, 33.0f);
        g.setColour (cControl());
        g.fillRoundedRectangle (cp, 7.0f * s);
        g.setColour (cStroke());
        g.drawRoundedRectangle (cp, 7.0f * s, 1.0f);
        g.setColour (colour::text);
        g.setFont (font (std::clamp (13.5f * s, 8.5f, 22.0f), Weight::semibold));
        const juce::String copyStr = (activeBank == 0 ? juce::String ("A ") : juce::String ("B "))
                                     + utf8RightArr()
                                     + (activeBank == 0 ? juce::String (" B") : juce::String (" A"));
        g.drawFittedText (copyStr, cp.toNearestInt(), juce::Justification::centred, 1);

        g.setColour (cHair());
        const auto sep2 = hRect (716.0f, 13.0f, 1.0f, 27.0f);
        g.drawVerticalLine (juce::roundToInt (sep2.getX()), sep2.getY(), sep2.getBottom());

        // Active / Bypassed switch
        g.setColour (colour::text);
        g.setFont (font (std::clamp (13.5f * s, 8.5f, 22.0f), Weight::semibold));
        g.drawFittedText (bypassed ? "Bypassed" : "Active",
                          hRect (724.0f, 13.0f, 68.0f, 27.0f).toNearestInt(),
                          juce::Justification::centredRight, 1, 0.75f);
        const auto swTrack = hRect (800.0f, 16.0f, 44.0f, 21.0f);
        g.setColour (bypassed ? cControl() : colour::accent);
        g.fillRoundedRectangle (swTrack, swTrack.getHeight() * 0.5f);
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (swTrack, swTrack.getHeight() * 0.5f, 1.0f);
        const float thumbR = 7.2f * kHeaderScale * s;
        const float thumbCx = bypassed ? (swTrack.getX() + 11.0f * kHeaderScale * s)
                                       : (swTrack.getRight() - 11.0f * kHeaderScale * s);
        g.setColour (bypassed ? colour::textDim : bestInkOn (colour::accent));
        g.fillEllipse (thumbCx - thumbR, swTrack.getCentreY() - thumbR, thumbR * 2.0f, thumbR * 2.0f);
    }

    void MrAutoPitchView::paintLiveBody (juce::Graphics& g, float s) const
    {
        const float dim = bypassed ? 0.55f : 1.0f;
        const juce::Colour activeAccent = bypassed ? colour::textDim : colour::accent;

        // Live setup card (12, 70, 604 x 269)
        const auto setupCard = logicalToLocal (12.0f, 70.0f, 604.0f, 269.0f);
        g.setColour (cCard());
        g.fillRoundedRectangle (setupCard, 10.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (setupCard, 10.0f * s, 1.0f);

        auto drawPill = [&] (float x, float y, float w, float h, const juce::String& lbl, bool on, juce::Colour onCol, float fs)
        {
            const auto r = logicalToLocal (x, y, w, h);
            g.setColour ((on ? onCol : cControl()).withMultipliedAlpha (dim));
            g.fillRoundedRectangle (r, 6.0f * s);
            g.setColour ((on ? onCol : cHair()).withMultipliedAlpha (dim));
            g.drawRoundedRectangle (r, 6.0f * s, 1.0f);
            g.setColour ((on ? bestInkOn (onCol) : colour::text).withMultipliedAlpha (dim));
            g.setFont (font (std::clamp (fs * s, 7.5f, 20.0f), Weight::semibold));
            g.drawFittedText (lbl, r.toNearestInt().reduced (4, 0), juce::Justification::centred, 1, 0.72f);
        };

        auto drawTag = [&] (float x, float y, const juce::String& lbl)
        {
            g.setColour (colour::textDim.withMultipliedAlpha (dim));
            g.setFont (font (std::clamp (10.5f * s, 7.0f, 16.0f), Weight::semibold));
            g.drawText (lbl, logicalToLocal (x, y - 12.0f, 160.0f, 16.0f).toNearestInt(), juce::Justification::centredLeft, false);
        };

        // Top switcher row
        drawPill (26.0f, 83.0f, 76.0f, 32.0f, "Live", true, colour::accent, 12.0f);
        drawPill (108.0f, 83.0f, 131.0f, 32.0f, "Note Editor", false, colour::accent, 12.0f);
        drawChevronIcon (g, logicalToLocal (216.0f, 92.0f, 14.0f, 14.0f), +1, colour::textDim, 1.6f * s);

        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (11.5f * s, 7.5f, 17.0f), Weight::medium));
        g.drawFittedText ("YIN / PSOLA  " + utf8Middot() + "  768 smp",
                          logicalToLocal (390.0f, 89.0f, 208.0f, 20.0f).toNearestInt(),
                          juce::Justification::centredRight, 1, 0.75f);

        const auto div1 = logicalToLocal (27.0f, 128.0f, 574.0f, 1.0f);
        g.setColour (cHair());
        g.drawHorizontalLine (juce::roundToInt (div1.getY()), div1.getX(), div1.getRight());

        // Tuning source / Key / Scale / Formant
        drawTag (27.0f, 150.0f, "TUNING SOURCE");
        drawTag (251.0f, 150.0f, "KEY");
        drawTag (352.0f, 150.0f, "SCALE");
        drawTag (513.0f, 150.0f, "FORMANT");

        drawPill (26.0f, 161.0f, 209.0f, 34.0f,
                  followSongKey ? ("Follow Song Info  " + utf8Check()) : "Follow Song Info",
                  followSongKey, colour::accent, 13.0f);

        // Key & Scale selector boxes
        const int effKey = (followSongKey && linkedSongKey) ? linkedSongKey->tonic : currentKey;
        const juce::String effKeyStr = spellPitchClass (effKey, true);
        juce::String effScaleStr;
        if (followSongKey)
            effScaleStr = linkedSongKey ? juce::String::fromUTF8 (model::scale::modeName (linkedSongKey->mode).c_str())
                                        : juce::String ("Chromatic");
        else
            effScaleStr = kScaleLabels[static_cast<size_t> (std::clamp (currentScaleIdx, 0, 6))];

        auto drawDropdown = [&] (float x, float w, const juce::String& txt)
        {
            const auto r = logicalToLocal (x, 161.0f, w, 34.0f);
            g.setColour (cPlot().withMultipliedAlpha (dim));
            g.fillRoundedRectangle (r, 6.0f * s);
            g.setColour (cHair().withMultipliedAlpha (dim));
            g.drawRoundedRectangle (r, 6.0f * s, 1.0f);
            g.setColour (activeAccent.withMultipliedAlpha (dim));
            g.setFont (font (std::clamp (13.0f * s, 8.0f, 19.0f), Weight::semibold));
            g.drawFittedText (txt, r.toNearestInt().withTrimmedLeft (juce::roundToInt (10.0f * s)).withTrimmedRight (juce::roundToInt (24.0f * s)),
                              juce::Justification::centredLeft, 1, 0.72f);
            drawChevronIcon (g, logicalToLocal (x + w - 22.0f, 171.0f, 14.0f, 14.0f), 0, colour::textDim, 1.6f * s);
        };
        drawDropdown (250.0f, 88.0f, effKeyStr);
        drawDropdown (351.0f, 143.0f, effScaleStr);
        drawPill (511.0f, 161.0f, 90.0f, 34.0f, formantPreserveOn ? "On" : "Off", formantPreserveOn, colour::success, 13.0f);

        // Why it is off, and what to do first (ADR-0215). Words only: this never turns it on.
        if (bypassed)
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.5f * s, 7.5f, 17.0f), Weight::medium));
            g.drawFittedText (Studio::pitchTuneHint (linkedSongKey.has_value()), logicalToLocal (27.0f, 196.0f, 300.0f, 15.0f).toNearestInt(),
                              juce::Justification::centredLeft, 1, 0.8f);
        }

        // Vocal Range row (7 profiles + live Hz readout)
        drawTag (27.0f, 221.0f, "VOCAL RANGE");
        double loHz = 62.0, hiHz = 1600.0;
        dsp::mrAutoPitch::vocalRangeBoundsHz (currentVoiceRange, currentVocalProfile, loHz, hiHz);
        juce::String rangeTxt = juce::String (juce::roundToInt (loHz)) + " " + utf8EnDash() + " " + juce::String (juce::roundToInt (hiHz)) + " Hz";
        if (currentVocalProfile == 0 && currentVoiceRange > 0)
            rangeTxt = "Legacy " + juce::String (kLegacyRangeLabels[static_cast<size_t> (currentVoiceRange)]) + " " + utf8Middot() + " " + rangeTxt;
        g.setColour (colour::textDim.withMultipliedAlpha (dim));
        g.setFont (font (std::clamp (11.5f * s, 7.5f, 17.0f), Weight::semibold));
        g.drawFittedText (rangeTxt, logicalToLocal (340.0f, 209.0f, 260.0f, 16.0f).toNearestInt(), juce::Justification::centredRight, 1);

        // Highlight active profile (Legacy Auto maps visually to Generic per spec; Legacy Low/Mid/High disclosed in readout & Controls)
        const int highlightedProfile = currentVocalProfile > 0 ? currentVocalProfile : (currentVoiceRange == 0 ? 7 : 0);
        float xp = 26.0f;
        for (int i = 0; i < 7; ++i)
        {
            const float w = kVocalProfileWidths[static_cast<size_t> (i)];
            drawPill (xp, 232.0f, w, 33.0f, kVocalProfileLabels[static_cast<size_t> (i)],
                      highlightedProfile == (i + 1), colour::accent, 11.8f);
            xp += w + 5.0f;
        }

        // A4 Reference stepper + Song Info status box
        drawTag (27.0f, 305.0f, "A4 REFERENCE");
        drawPill (139.0f, 283.0f, 34.0f, 34.0f, utf8Minus(), false, colour::accent, 17.0f);
        {
            const auto rr = logicalToLocal (178.0f, 283.0f, 119.0f, 34.0f);
            g.setColour (cPlot().withMultipliedAlpha (dim));
            g.fillRoundedRectangle (rr, 6.0f * s);
            g.setColour (cHair().withMultipliedAlpha (dim));
            g.drawRoundedRectangle (rr, 6.0f * s, 1.0f);
            if (! refReadout->isEditing())
            {
                g.setColour (activeAccent.withMultipliedAlpha (dim));
                g.setFont (monoFont (std::clamp (14.0f * s, 8.5f, 21.0f)));
                g.drawFittedText (juce::String (refHzValue, 2) + " Hz", rr.toNearestInt().reduced (4, 0), juce::Justification::centred, 1);
            }
        }
        drawPill (302.0f, 283.0f, 34.0f, 34.0f, "+", false, colour::accent, 17.0f);

        {
            const auto sb = logicalToLocal (383.0f, 283.0f, 218.0f, 34.0f);
            g.setColour (cControl().withMultipliedAlpha (dim));
            g.fillRoundedRectangle (sb, 6.0f * s);
            g.setColour (cHair().withMultipliedAlpha (dim));
            g.drawRoundedRectangle (sb, 6.0f * s, 1.0f);
            g.setColour (colour::textDim.withMultipliedAlpha (dim));
            g.setFont (font (std::clamp (12.0f * s, 7.5f, 17.0f), Weight::semibold));
            g.drawFittedText ("Song Info", sb.toNearestInt().withTrimmedLeft (juce::roundToInt (10.0f * s)).withWidth (juce::roundToInt (78.0f * s)),
                              juce::Justification::centredLeft, 1);
            const juce::String skText = linkedSongKey
                                            ? juce::String::fromUTF8 (model::scale::songKeyName (*linkedSongKey).c_str())
                                            : juce::String ("Unset (Chromatic)");
            g.setColour (colour::text.withMultipliedAlpha (dim));
            g.setFont (font (std::clamp (12.2f * s, 7.5f, 18.0f), Weight::semibold));
            g.drawFittedText (skText, sb.toNearestInt().withTrimmedLeft (juce::roundToInt (86.0f * s)).withTrimmedRight (juce::roundToInt (12.0f * s)),
                              juce::Justification::centredRight, 1, 0.72f);
        }

        // Circular Meter panel + Keyboard panel + 9-Knob deck card
        paintCircularMeter (g, s);
        paintKeyboard (g, s);

        const auto knobDeck = logicalToLocal (12.0f, 499.0f, 936.0f, 130.0f);
        g.setColour (cCard());
        g.fillRoundedRectangle (knobDeck, 10.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (knobDeck, 10.0f * s, 1.0f);
    }

    void MrAutoPitchView::paintCircularMeter (juce::Graphics& g, float s) const
    {
        // Outer card (626, 70, 322 x 269) + inset dark glass (636, 80, 302 x 249)
        const auto card = logicalToLocal (626.0f, 70.0f, 322.0f, 269.0f);
        g.setColour (cCard());
        g.fillRoundedRectangle (card, 10.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (card, 10.0f * s, 1.0f);

        const auto inset = logicalToLocal (636.0f, 80.0f, 302.0f, 249.0f);
        {
            juce::ColourGradient mg (meterBgCenter(), inset.getCentreX(), inset.getY() + inset.getHeight() * 0.25f,
                                     meterBgEdge(), inset.getCentreX(), inset.getBottom(), true);
            g.setGradientFill (mg);
            g.fillRoundedRectangle (inset, 8.0f * s);
            g.setColour (cHair());
            g.drawRoundedRectangle (inset, 8.0f * s, 1.0f);
        }

        const auto centerPt = logicalToLocal (787.0f, 207.0f, 0.0f, 0.0f).getTopLeft();
        const float cx = centerPt.x;
        const float cy = centerPt.y;
        const float rOuter = 101.0f * s;
        const float rInner = 71.0f * s;

        g.setColour (meterRingCol());
        g.drawEllipse (cx - rOuter, cy - rOuter, rOuter * 2.0f, rOuter * 2.0f, 1.0f);
        g.setColour (meterBgEdge());
        g.fillEllipse (cx - rInner, cy - rInner, rInner * 2.0f, rInner * 2.0f);
        g.setColour (meterRingCol().brighter (0.12f));
        g.drawEllipse (cx - rInner, cy - rInner, rInner * 2.0f, rInner * 2.0f, std::max (1.0f, 1.3f * s));

        const auto reading = currentMeterReading();
        const double ct = reading.valid ? reading.clampedCents : 0.0;

        // 101 radial ticks over 280 deg (-140..+140, 2 ct per tick, 0 straight up)
        for (int j = -50; j <= 50; ++j)
        {
            const double ang = 2.8 * static_cast<double> (j);
            const bool major = (j % 5 == 0);
            const bool lit = reading.valid && std::abs (ct) > 0.5 && (static_cast<double> (j) * ct >= 0.0)
                             && (std::abs (static_cast<double> (j) * 2.0) <= std::abs (ct));
            const float r0 = 74.0f * s;
            const float r1 = (major ? 98.0f : 94.0f) * s;
            const auto p0 = polarPoint (cx, cy, r0, ang);
            const auto p1 = polarPoint (cx, cy, r1, ang);

            const juce::Colour col = (j == 0) ? meterTextHi()
                                   : lit      ? meterBlue()
                                   : major    ? meterMajorTick()
                                              : meterMinorTick();
            const float w = (lit || j == 0) ? std::max (1.5f, 2.5f * s)
                          : major           ? std::max (1.1f, 1.65f * s)
                                            : std::max (0.8f, 1.15f * s);
            g.setColour (col);
            g.drawLine (p0.x, p0.y, p1.x, p1.y, w);
        }

        // Labels at every 25 cents (-100, -75, -50, -25, 0, +25, +50, +75, +100)
        g.setFont (font (std::clamp (10.8f * s, 7.0f, 16.0f), Weight::semibold));
        for (int cVal = -100; cVal <= 100; cVal += 25)
        {
            const auto pt = polarPoint (cx, cy, 114.0f * s, static_cast<double> (cVal) * 1.4);
            const juce::String lbl = cVal > 0 ? ("+" + juce::String (cVal)) : juce::String (cVal);
            g.setColour (cVal == 0 ? meterTextHi() : meterTextDim());
            g.drawText (lbl, juce::Rectangle<float> (pt.x - 18.0f * s, pt.y - 8.0f * s, 36.0f * s, 16.0f * s).toNearestInt(),
                        juce::Justification::centred, false);
        }

        // Indicator dot + center note / signed cents / Hz
        if (reading.valid)
        {
            const auto dot = polarPoint (cx, cy, rOuter, reading.clampedCents * 1.4);
            const float dr = std::max (2.0f, 3.1f * s);
            g.setColour (meterBlue());
            g.fillEllipse (dot.x - dr, dot.y - dr, dr * 2.0f, dr * 2.0f);

            g.setFont (font (std::clamp (37.0f * s, 16.0f, 58.0f), Weight::semibold));
            g.drawFittedText (reading.targetLabel,
                              juce::Rectangle<float> (cx - 60.0f * s, cy - 48.0f * s, 120.0f * s, 44.0f * s).toNearestInt(),
                              juce::Justification::centred, 1, 0.72f);

            const int roundedCt = static_cast<int> (std::lround (reading.signedCents));
            const juce::String ctTxt = (roundedCt > 0 ? "+" : "") + juce::String (roundedCt) + " ct";
            g.setColour (meterTextHi());
            g.setFont (font (std::clamp (15.5f * s, 9.0f, 24.0f), Weight::semibold));
            g.drawFittedText (ctTxt,
                              juce::Rectangle<float> (cx - 56.0f * s, cy - 4.0f * s, 112.0f * s, 22.0f * s).toNearestInt(),
                              juce::Justification::centred, 1);

            g.setColour (meterTextDim());
            g.setFont (monoFont (std::clamp (11.8f * s, 7.5f, 18.0f)));
            g.drawFittedText (juce::String (reading.measuredHz, 1) + " Hz",
                              juce::Rectangle<float> (cx - 56.0f * s, cy + 18.0f * s, 112.0f * s, 18.0f * s).toNearestInt(),
                              juce::Justification::centred, 1);
        }
        else
        {
            g.setColour (meterTextDim());
            g.setFont (font (std::clamp (14.5f * s, 9.0f, 22.0f), Weight::medium));
            g.drawText (bypassed ? "Bypassed" : "Listening",
                        juce::Rectangle<float> (cx - 60.0f * s, cy - 12.0f * s, 120.0f * s, 24.0f * s).toNearestInt(),
                        juce::Justification::centred);
        }

        // Hold pill button (748, 284, 78 x 28) with crisp vector snowflake glyph
        const auto hr = logicalToLocal (748.0f, 284.0f, 78.0f, 28.0f);
        g.setColour (holdActive ? meterBlue() : meterBgCenter().brighter (0.06f));
        g.fillRoundedRectangle (hr, hr.getHeight() * 0.5f);
        g.setColour (holdActive ? meterBlue() : meterRingCol().brighter (0.18f));
        g.drawRoundedRectangle (hr, hr.getHeight() * 0.5f, 1.0f);
        const juce::Colour holdFg = holdActive ? colour::pianoBlack : meterTextHi();
        g.setColour (holdFg);
        {
            const float sx = hr.getX() + 18.0f * s;
            const float sy = hr.getCentreY();
            const float sr = 4.6f * s;
            const float sw = std::max (1.0f, 1.25f * s);
            for (int k = 0; k < 3; ++k)
            {
                const float rad = static_cast<float> (k) * (static_cast<float> (std::numbers::pi) / 3.0f);
                const float dx = std::cos (rad) * sr;
                const float dy = std::sin (rad) * sr;
                g.drawLine (sx - dx, sy - dy, sx + dx, sy + dy, sw);
            }
        }
        g.setFont (font (std::clamp (11.8f * s, 7.5f, 17.0f), Weight::semibold));
        g.drawFittedText (holdActive ? "Held" : "Hold",
                          hr.withTrimmedLeft (25.0f * s).withTrimmedRight (8.0f * s).toNearestInt(),
                          juce::Justification::centredLeft, 1);
    }

    void MrAutoPitchView::paintKeyboard (juce::Graphics& g, float s) const
    {
        const float dim = bypassed ? 0.55f : 1.0f;
        const auto card = logicalToLocal (12.0f, 350.0f, 936.0f, 139.0f);
        g.setColour (cCard());
        g.fillRoundedRectangle (card, 10.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (card, 10.0f * s, 1.0f);

        // Header strip
        g.setColour (colour::textDim.withMultipliedAlpha (dim));
        g.setFont (font (std::clamp (10.6f * s, 7.0f, 16.0f), Weight::semibold));
        g.drawText ("TARGET NOTES", logicalToLocal (26.0f, 359.0f, 120.0f, 18.0f).toNearestInt(), juce::Justification::centredLeft);

        g.setFont (font (std::clamp (11.4f * s, 7.5f, 17.0f), Weight::medium));
        g.drawText ("37 keys  /  C2 " + utf8EnDash() + " C5",
                    logicalToLocal (154.0f, 359.0f, 160.0f, 18.0f).toNearestInt(), juce::Justification::centredLeft);

        // Legend dots
        const float dotR = 4.0f * s;
        const auto d1 = logicalToLocal (607.0f, 369.0f, 0.0f, 0.0f).getTopLeft();
        g.setColour ((bypassed ? colour::textDim : colour::accent).withMultipliedAlpha (dim));
        g.fillEllipse (d1.x - dotR, d1.y - dotR, dotR * 2.0f, dotR * 2.0f);
        g.setColour (colour::textDim);
        g.drawText ("In scale", logicalToLocal (617.0f, 359.0f, 70.0f, 18.0f).toNearestInt(), juce::Justification::centredLeft);

        const auto d2 = logicalToLocal (703.0f, 369.0f, 0.0f, 0.0f).getTopLeft();
        g.setColour (cSky().withMultipliedAlpha (dim));
        g.fillEllipse (d2.x - dotR, d2.y - dotR, dotR * 2.0f, dotR * 2.0f);
        g.setColour (colour::textDim);
        g.drawText ("Target", logicalToLocal (713.0f, 359.0f, 64.0f, 18.0f).toNearestInt(), juce::Justification::centredLeft);

        const auto reading = currentMeterReading();
        juce::String rightStr = "No signal";
        if (reading.valid)
        {
            rightStr = reading.inputLabel + "  " + utf8RightArr() + "  " + reading.targetLabel;
            if (reading.outOfRangeDir < 0)      rightStr = "< C2  " + rightStr;
            else if (reading.outOfRangeDir > 0) rightStr = rightStr + "  > C5";
        }
        g.setColour (cSky().withMultipliedAlpha (dim));
        g.setFont (font (std::clamp (12.8f * s, 8.0f, 18.0f), Weight::semibold));
        g.drawFittedText (rightStr, logicalToLocal (776.0f, 358.0f, 158.0f, 20.0f).toNearestInt(), juce::Justification::centredRight, 1, 0.72f);

        // Draw white keys first, then black keys on top
        const auto& keys = keyboardLayout();
        const int targetMidi = reading.valid ? reading.targetMidi : -1;

        for (bool passBlack : { false, true })
        {
            for (const auto& k : keys)
            {
                if (k.black != passBlack)
                    continue;
                const auto r = logicalToLocal (k.logicalBounds.getX() + 0.6f, k.logicalBounds.getY(),
                                               k.logicalBounds.getWidth() - 1.2f, k.logicalBounds.getHeight());
                const int pc = k.midi % 12;
                const bool on = (activeMask & static_cast<std::uint16_t> (1u << pc)) != 0;
                const bool lit = (! bypassed && k.midi == targetMidi);

                // Key outer casing
                g.setColour ((k.black ? colour::pianoBlack.darker (0.4f) : colour::pianoWhite.darker (0.30f)).withMultipliedAlpha (dim));
                g.fillRoundedRectangle (r, 3.0f * s);
                g.setColour (colour::pianoBlack.withAlpha (0.75f * dim));
                g.drawRoundedRectangle (r, 3.0f * s, 0.8f);

                // Key face
                const auto face = r.reduced (0.8f * s, 1.0f * s).withTrimmedBottom (3.5f * s);
                if (lit)
                {
                    g.setColour (cSky().brighter (0.15f).withMultipliedAlpha (dim));
                    g.fillRoundedRectangle (face, 2.0f * s);
                }
                else if (k.black)
                {
                    juce::ColourGradient eg (colour::pianoBlack.brighter (0.05f), face.getX(), face.getY(),
                                             colour::pianoBlack.darker (0.2f), face.getX(), face.getBottom(), false);
                    eg.multiplyOpacity (dim);
                    g.setGradientFill (eg);
                    g.fillRoundedRectangle (face, 2.0f * s);
                }
                else
                {
                    juce::ColourGradient ig (colour::pianoWhite.brighter (0.10f), face.getX(), face.getY(),
                                             colour::pianoWhite.brighter (0.38f), face.getX(), face.getBottom(), false);
                    ig.multiplyOpacity (dim);
                    g.setGradientFill (ig);
                    g.fillRoundedRectangle (face, 2.0f * s);
                }

                // Scale / target indicator bar
                if (on || lit)
                {
                    const float barW = (k.black ? 14.0f : 22.0f) * s;
                    const float barH = std::max (2.0f, 3.8f * s);
                    const juce::Rectangle<float> bar (r.getCentreX() - barW * 0.5f, r.getBottom() - 13.0f * s, barW, barH);
                    const juce::Colour barCol = lit ? cSky().darker (0.28f)
                                                    : (k.black ? colour::accent : colour::accent.darker (0.22f));
                    g.setColour (barCol.withMultipliedAlpha (dim));
                    g.fillRoundedRectangle (bar, barH * 0.5f);
                }

                // Key label (C2, C3, C4, C5 show octave)
                const juce::String lbl = spellPitchClass (pc, true) + (pc == 0 ? juce::String ((k.midi / 12) - 1) : juce::String());
                const juce::Colour textCol = lit ? colour::pianoBlack
                                           : on  ? (k.black ? colour::pianoWhite.brighter (0.45f) : colour::pianoBlack)
                                                 : (k.black ? colour::pianoWhite.withAlpha (0.62f) : colour::pianoBlack.withAlpha (0.46f));
                g.setColour (textCol.withMultipliedAlpha (dim));
                g.setFont (font (std::clamp ((k.black ? 9.6f : 11.2f) * s, 6.5f, 16.0f), Weight::semibold));
                g.drawFittedText (lbl,
                                  juce::Rectangle<float> (r.getX(), r.getBottom() - 29.0f * s, r.getWidth(), 14.0f * s).toNearestInt(),
                                  juce::Justification::centred, 1, 0.72f);
            }
        }

        // Edge indicator arrows if active target is outside C2..C5
        if (reading.valid && reading.outOfRangeDir != 0)
        {
            const auto ind = reading.outOfRangeDir < 0
                                 ? logicalToLocal (28.0f, 386.0f, 32.0f, 20.0f)
                                 : logicalToLocal (898.0f, 386.0f, 32.0f, 20.0f);
            g.setColour (cSky());
            g.fillRoundedRectangle (ind, 4.0f * s);
            g.setColour (bestInkOn (cSky()));
            g.setFont (font (std::clamp (10.0f * s, 7.0f, 14.0f), Weight::semibold));
            g.drawFittedText (reading.targetLabel, ind.toNearestInt(), juce::Justification::centred, 1);
        }
    }

    void MrAutoPitchView::paintFooter (juce::Graphics& g, float s) const
    {
        const auto line = logicalToLocal (12.0f, 639.0f, 936.0f, 1.0f);
        g.setColour (cHair());
        g.drawHorizontalLine (juce::roundToInt (line.getY()), line.getX(), line.getRight());

        const bool inEditor = isNoteEditorOpen();

        // Controls - 28 / Controls - 8 button
        const auto ctrlR = logicalToLocal (12.0f, 648.0f, 118.0f, 25.0f);
        g.setColour (isControlsDrawerOpen() ? colour::accentSoft : cControl());
        g.fillRoundedRectangle (ctrlR, 6.0f * s);
        g.setColour (isControlsDrawerOpen() ? colour::accent : cStroke());
        g.drawRoundedRectangle (ctrlR, 6.0f * s, 1.0f);
        drawListDetailsIcon (g, logicalToLocal (19.0f, 653.0f, 14.0f, 14.0f), colour::textDim, 1.8f);
        g.setColour (colour::text);
        g.setFont (font (std::clamp (11.8f * s, 7.5f, 17.0f), Weight::semibold));
        g.drawFittedText (inEditor ? ("Controls " + utf8Middot() + " 8") : ("Controls " + utf8Middot() + " 28"),
                          logicalToLocal (38.0f, 648.0f, 88.0f, 25.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);

        // Init / Save / Delete
        g.setColour (colour::text);
        g.drawFittedText ("Init", logicalToLocal (138.0f, 648.0f, 38.0f, 25.0f).toNearestInt(), juce::Justification::centredLeft, 1);
        drawSaveFloppy (g, logicalToLocal (186.0f, 653.0f, 14.0f, 14.0f), colour::textDim, 1.7f);
        g.setColour (colour::text);
        g.drawFittedText ("Save", logicalToLocal (205.0f, 648.0f, 40.0f, 25.0f).toNearestInt(), juce::Justification::centredLeft, 1);

        const bool canDel = banks[static_cast<size_t> (activeBank)].isUserPreset;
        g.setColour (canDel ? colour::text : colour::textFaint);
        g.drawFittedText ("Delete", logicalToLocal (252.0f, 648.0f, 52.0f, 25.0f).toNearestInt(), juce::Justification::centredLeft, 1);

        const auto fsep = logicalToLocal (309.0f, 651.0f, 1.0f, 20.0f);
        g.setColour (cHair());
        g.drawVerticalLine (juce::roundToInt (fsep.getX()), fsep.getY(), fsep.getBottom());

        // Help
        drawInfoIcon (g, logicalToLocal (318.0f, 653.0f, 15.0f, 15.0f), isHelpOverlayOpen() ? colour::accent : colour::textDim, 1.8f);
        g.setColour (isHelpOverlayOpen() ? colour::accent : colour::textDim);
        g.drawFittedText ("Help", logicalToLocal (338.0f, 648.0f, 44.0f, 25.0f).toNearestInt(), juce::Justification::centredLeft, 1);

        // Look switcher
        tabler::draw (g, tabler::Icon::palette, logicalToLocal (397.0f, 652.0f, 17.0f, 17.0f), colour::textDim, 1.7f);
        g.setColour (colour::textDim);
        g.drawFittedText (currentLook().name, logicalToLocal (420.0f, 648.0f, 144.0f, 25.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);

        // Undo / Redo arrows
        const bool canU = undoBtn->enabledFlag;
        const bool canR = redoBtn->enabledFlag;
        drawUndoRedoArrow (g, logicalToLocal (581.0f, 650.0f, 20.0f, 20.0f), false, canU ? colour::text : colour::textFaint, 1.7f * s);
        drawUndoRedoArrow (g, logicalToLocal (618.0f, 650.0f, 20.0f, 20.0f), true,  canR ? colour::text : colour::textFaint, 1.7f * s);

        // Status pill
        const auto spR = logicalToLocal (656.0f, 647.0f, 144.0f, 28.0f);
        g.setColour (cPlot());
        g.fillRoundedRectangle (spR, 5.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (spR, 5.0f * s, 1.0f);
        g.setColour (bypassed ? colour::textDim : cAqua());
        g.setFont (font (std::clamp (11.8f * s, 7.5f, 17.0f), Weight::semibold));
        const juce::String statusTxt = bypassed ? "Bypassed"
                                     : inEditor ? "Note Editor"
                                                : ("Live " + utf8Middot() + " 768 smp");
        g.drawFittedText (statusTxt, spR.toNearestInt(), juce::Justification::centred, 1);

        // Zoom selector
        tabler::draw (g, tabler::Icon::zoomIn, logicalToLocal (815.0f, 652.0f, 17.0f, 17.0f), colour::textDim, 1.7f);
        const int pct = juce::roundToInt ((draggingScale ? liveDragScale : currentScale()) * 100.0f);
        g.setColour (colour::text);
        g.setFont (font (std::clamp (12.2f * s, 8.0f, 18.0f), Weight::semibold));
        g.drawFittedText (juce::String (pct) + "%", logicalToLocal (838.0f, 648.0f, 48.0f, 25.0f).toNearestInt(), juce::Justification::centredLeft, 1);
        drawChevronIcon (g, logicalToLocal (886.0f, 654.0f, 14.0f, 14.0f), 0, colour::textDim, 1.6f * s);
    }

    void MrAutoPitchView::paint (juce::Graphics& g)
    {
        g.fillAll (cChassis());
        const float s = currentScale();

        paintHeader (g, s);
        if (! isNoteEditorOpen())
            paintLiveBody (g, s);
        paintFooter (g, s);
    }

    // =========================================================================
    // Layout & Input Events
    // =========================================================================
    void MrAutoPitchView::resized()
    {
        auto hPlace = [this] (juce::Component& c, float x, float y, float w, float h)
        {
            c.setBounds (logicalToLocal (x * kHeaderScale, y * kHeaderScale, w * kHeaderScale, h * kHeaderScale).toNearestInt());
        };
        auto place = [this] (juce::Component& c, float x, float y, float w, float h)
        {
            c.setBounds (logicalToLocal (x, y, w, h).toNearestInt());
        };

        // Header
        hPlace (*logoBtn,          10.0f, 10.0f, 200.0f, 34.0f);
        hPlace (*prevPresetBtn,   216.0f, 10.0f,  34.0f, 33.0f);
        hPlace (*presetBtn,       250.0f, 10.0f, 215.0f, 33.0f);
        hPlace (*nextPresetBtn,   465.0f, 10.0f,  34.0f, 33.0f);
        hPlace (*restorePresetBtn,506.0f, 10.0f,  34.0f, 33.0f);
        hPlace (*bankToggle,      561.0f, 10.0f,  72.0f, 33.0f);
        hPlace (*copyBankBtn,     640.0f, 10.0f,  65.0f, 33.0f);
        hPlace (*activeSwitch,    720.0f, 10.0f, 126.0f, 33.0f);

        // Live setup
        place (*liveModeBtn,    26.0f,  83.0f,  76.0f, 32.0f);
        place (*noteEditorBtn, 108.0f,  83.0f, 131.0f, 32.0f);
        place (*followBtn,      26.0f, 161.0f, 209.0f, 34.0f);
        place (*keyBtn,        250.0f, 161.0f,  88.0f, 34.0f);
        place (*scaleBtn,      351.0f, 161.0f, 143.0f, 34.0f);
        place (*formantBtn,    511.0f, 161.0f,  90.0f, 34.0f);

        float xp = 26.0f;
        for (int i = 0; i < 7; ++i)
        {
            const float w = kVocalProfileWidths[static_cast<size_t> (i)];
            place (*vocalRangeBtns[static_cast<size_t> (i)], xp, 232.0f, w, 33.0f);
            xp += w + 5.0f;
        }

        place (*refMinusBtn, 139.0f, 283.0f,  34.0f, 34.0f);
        place (*refReadout,  178.0f, 283.0f, 119.0f, 34.0f);
        place (*refPlusBtn,  302.0f, 283.0f,  34.0f, 34.0f);
        place (*holdBtn,     748.0f, 284.0f,  78.0f, 28.0f);

        // 9 Live knobs
        for (int i = 0; i < 9; ++i)
        {
            const float cx = 24.0f + (static_cast<float> (i) + 0.5f) * (912.0f / 9.0f);
            place (*liveKnobs[static_cast<size_t> (i)], cx - 48.0f, 503.0f, 96.0f, 122.0f);
        }

        // Footer
        place (*controlsBtn,  12.0f, 646.0f, 118.0f, 29.0f);
        place (*initBtn,     134.0f, 646.0f,  44.0f, 29.0f);
        place (*saveBtn,     182.0f, 646.0f,  64.0f, 29.0f);
        place (*deleteBtn,   248.0f, 646.0f,  58.0f, 29.0f);
        place (*helpBtn,     314.0f, 646.0f,  72.0f, 29.0f);
        place (*lookBtn,     392.0f, 646.0f, 172.0f, 29.0f);
        place (*undoBtn,     572.0f, 646.0f,  38.0f, 29.0f);
        place (*redoBtn,     610.0f, 646.0f,  38.0f, 29.0f);
        place (*zoomBtn,     810.0f, 646.0f,  96.0f, 29.0f);
        place (*resizeHandle,914.0f, 646.0f,  34.0f, 29.0f);

        // Embedded Note Editor fills exact middle body (y = 58 .. 639)
        if (embeddedEditor != nullptr)
            embeddedEditor->setBounds (logicalToLocal (0.0f, 58.0f, 960.0f, 581.0f).toNearestInt());

        // Overlays cover full view cleanly
        const auto all = getLocalBounds();
        if (choiceOverlay != nullptr)  choiceOverlay->setBounds (all);
        if (controlsDrawer != nullptr) controlsDrawer->setBounds (all);
        if (helpOverlay != nullptr)    helpOverlay->setBounds (all);
        if (saveOverlay != nullptr)    saveOverlay->setBounds (all);
        if (confirmOverlay != nullptr) confirmOverlay->setBounds (all);
    }

    void MrAutoPitchView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
        {
            showScaleMenu (e.getScreenPosition());
            return;
        }
        if (isNoteEditorOpen())
            return;
        const auto lp = localToLogical (e.position);
        const int midi = hitTestKeyboardLogical (lp);
        if (midi >= keyboardMinMidi && midi <= keyboardMaxMidi)
            togglePianoKeyMidi (midi);
    }

    bool MrAutoPitchView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey)
        {
            if (hasAnyOverlayOpen())
            {
                dismissAllOverlays();
                repaint();
                return true;
            }
            if (isNoteEditorOpen() && embeddedEditor != nullptr)
                return embeddedEditor->handleEscapeKey();
            return false;
        }
        if (k.getModifiers().isCommandDown() && (k.getKeyCode() == 'Z' || k.getKeyCode() == 'z'))
        {
            if (isNoteEditorOpen() && embeddedEditor != nullptr)
            {
                if (k.getModifiers().isShiftDown()) (void) embeddedEditor->redoDraft();
                else                                (void) embeddedEditor->undoDraft();
                return true;
            }
            if (k.getModifiers().isShiftDown()) studio.redo();
            else                                studio.undo();
            return true;
        }
        return false;
    }
}
