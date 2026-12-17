#include "MrOssView.h"

#include "EffectEditor.h"
#include "EffectPresetView.h"
#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <map>
#include <string>
#include <string_view>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr float kPi = juce::MathConstants<float>::pi;
        constexpr float kDegToRad = kPi / 180.0f;
        constexpr float kStartDeg = -139.0f;
        constexpr float kEndDeg   =  139.0f;
        constexpr float kStartRad = kStartDeg * kDegToRad;
        constexpr float kEndRad   = kEndDeg * kDegToRad;

        [[nodiscard]] juce::String utf8Minus()  { return juce::String::fromUTF8 ("\xE2\x88\x92"); }
        [[nodiscard]] juce::String utf8Times()  { return juce::String::fromUTF8 ("\xC3\x97"); }
        [[nodiscard]] juce::String utf8MidDot() { return juce::String::fromUTF8 ("\xC2\xB7"); }
        [[nodiscard]] juce::String utf8Arrow()  { return juce::String::fromUTF8 ("\xE2\x86\x92"); }
        [[nodiscard]] juce::String utf8Ellip()  { return juce::String::fromUTF8 ("\xE2\x80\xA6"); }

        [[nodiscard]] bool isHighContrastLook() noexcept
        {
            return currentLook().id == "high-contrast";
        }

        [[nodiscard]] juce::Colour fieldSurface() noexcept
        {
            return colour::canvas.interpolatedWith (colour::meterTrack, 0.45f);
        }

        [[nodiscard]] juce::Colour sectionHairline() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.19f);
        }

        [[nodiscard]] juce::Colour strokeLine() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.27f);
        }

        [[nodiscard]] juce::Colour readableAccent (juce::Colour c) noexcept
        {
            return c.interpolatedWith (colour::text, currentLook().dark ? 0.16f : 0.42f);
        }

        [[nodiscard]] juce::Colour dialBodyColour() noexcept
        {
            return colour::control.interpolatedWith (colour::text, currentLook().dark ? 0.035f : -0.02f);
        }

        [[nodiscard]] juce::Colour dialShadeColour() noexcept
        {
            return colour::canvas.darker (currentLook().dark ? 0.65f : 0.22f);
        }

        [[nodiscard]] juce::Rectangle<float> scaledRectF (float ox, float oy, float s, float x, float y, float w, float h) noexcept
        {
            return { ox + x * s, oy + y * s, w * s, h * s };
        }

        [[nodiscard]] juce::Rectangle<int> scaledRect (float ox, float oy, float s, float x, float y, float w, float h) noexcept
        {
            return scaledRectF (ox, oy, s, x, y, w, h).toNearestInt();
        }

        [[nodiscard]] juce::Rectangle<int> centredBox (float ox, float oy, float s, float cx, float cy, float w, float h) noexcept
        {
            return scaledRect (ox, oy, s, cx - w * 0.5f, cy - h * 0.5f, w, h);
        }

        [[nodiscard]] float readParamValue (const model::Effect& e, const char* id, float def) noexcept
        {
            if (const auto it = e.params.find (id); it != e.params.end())
                return it->second;
            return def;
        }

        [[nodiscard]] const dsp::ParamSpec* findSpecById (const char* paramId) noexcept
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrOss);
            for (const auto& sp : specs)
                if (std::string_view (sp.id) == paramId)
                    return &sp;
            return nullptr;
        }

        [[nodiscard]] bool paramsMatchValues (const model::Effect& e, const std::vector<float>& vals) noexcept
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrOss);
            if (vals.size() < specs.size())
                return false;
            for (size_t i = 0; i < specs.size(); ++i)
            {
                if (std::string_view (specs[i].id) == "power")
                    continue;
                const float cur = readParamValue (e, specs[i].id, specs[i].defaultValue);
                const float tol = std::max (0.015f, (specs[i].max - specs[i].min) * 0.002f);
                if (std::fabs (cur - vals[i]) > tol)
                    return false;
            }
            return true;
        }

        [[nodiscard]] juce::String truncatePresetName (const juce::String& name, int maxChars)
        {
            if (name.length() <= maxChars)
                return name;
            auto cut = name.substring (0, std::max (4, maxChars - 1));
            const int lastSpace = cut.lastIndexOfChar (' ');
            if (lastSpace >= 6)
                cut = cut.substring (0, lastSpace);
            while (cut.endsWithChar (' ') || cut.endsWithChar ('-') || cut.endsWithChar ('&') || cut.endsWithChar ('/'))
                cut = cut.dropLastCharacters (1);
            return cut.trimEnd() + utf8Ellip();
        }

        [[nodiscard]] bool parseNumericInput (const char* paramId, const juce::String& raw, double& outVal)
        {
            const std::string_view id (paramId);
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            if (s.isEmpty())
                return false;

            if (id == "sc_hpf_hz" && s == "off")
            {
                outVal = 20.0;
                return true;
            }
            if (id == "sc_hf_db" && s == "flat")
            {
                outVal = 0.0;
                return true;
            }
            if (id == "mix_pct")
            {
                if (s == "dry") { outVal = 0.0; return true; }
                if (s == "wet") { outVal = 1.0; return true; }
            }
            if (id == "ratio")
            {
                s = s.replace (":1", "").trim();
                if (s == "2")  { outVal = 0.0; return true; }
                if (s == "4")  { outVal = 1.0; return true; }
                if (s == "8")  { outVal = 2.0; return true; }
                if (s == "12") { outVal = 3.0; return true; }
                return false;
            }

            // Strip optional "(30)" dial parenthetical if user edited the displayed string directly
            if (const int paren = s.indexOfChar ('('); paren > 0)
                s = s.substring (0, paren).trim();

            const bool isKhz = s.endsWith ("khz");
            const bool isPct = s.endsWith ("%");
            s = s.replace ("khz", "")
                 .replace ("hz", "")
                 .replace ("db", "")
                 .replace ("ms", "")
                 .replace ("%", "")
                 .replace ("+", "")
                 .trim();
            if (s.isEmpty())
                return false;

            char* endPtr = nullptr;
            const std::string utf = s.toStdString();
            double val = std::strtod (utf.c_str(), &endPtr);
            if (endPtr == utf.c_str() || ! std::isfinite (val))
                return false;
            while (*endPtr == ' ' || *endPtr == '\t')
                ++endPtr;
            if (*endPtr != '\0')
                return false;

            if (isKhz && id == "sc_mid_freq_hz")
                val *= 1000.0;
            if (id == "mix_pct")
            {
                if (isPct || val > 1.0001)
                    val *= 0.01;
            }

            if (const auto* sp = findSpecById (paramId))
                val = juce::jlimit (static_cast<double> (sp->min), static_cast<double> (sp->max), val);
            outVal = val;
            return true;
        }

        void drawEllipticalArc (juce::Graphics& g,
                                juce::Point<float> pivot,
                                float rx,
                                float ry,
                                float startDeg,
                                float endDeg,
                                juce::Colour col,
                                float strokeW,
                                int segments = 48)
        {
            juce::Path p;
            for (int i = 0; i <= segments; ++i)
            {
                const float frac = static_cast<float> (i) / static_cast<float> (segments);
                const float a = (startDeg + frac * (endDeg - startDeg)) * kDegToRad;
                const float px = pivot.x + rx * std::sin (a);
                const float py = pivot.y - ry * std::cos (a);
                if (i == 0)
                    p.startNewSubPath (px, py);
                else
                    p.lineTo (px, py);
            }
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawHeartbeatGlyph (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float x = box.getX(), y = box.getY(), w = box.getWidth(), h = box.getHeight();
            juce::Path p;
            p.startNewSubPath (x + w * 0.08f, y + h * 0.50f);
            p.lineTo (x + w * 0.28f, y + h * 0.50f);
            p.lineTo (x + w * 0.36f, y + h * 0.22f);
            p.lineTo (x + w * 0.52f, y + h * 0.78f);
            p.lineTo (x + w * 0.62f, y + h * 0.38f);
            p.lineTo (x + w * 0.70f, y + h * 0.50f);
            p.lineTo (x + w * 0.92f, y + h * 0.50f);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawWaveSineGlyph (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float x = box.getX(), y = box.getY(), w = box.getWidth(), h = box.getHeight();
            juce::Path p;
            p.startNewSubPath (x + w * 0.08f, y + h * 0.50f);
            p.cubicTo (x + w * 0.24f, y + h * 0.14f, x + w * 0.40f, y + h * 0.14f, x + w * 0.50f, y + h * 0.50f);
            p.cubicTo (x + w * 0.60f, y + h * 0.86f, x + w * 0.76f, y + h * 0.86f, x + w * 0.92f, y + h * 0.50f);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawListDetailsGlyph (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float x = box.getX(), y = box.getY(), w = box.getWidth(), h = box.getHeight();
            g.setColour (col);
            g.drawRoundedRectangle (x + w * 0.10f, y + h * 0.16f, w * 0.26f, h * 0.26f, 1.2f, strokeW * 0.9f);
            g.drawRoundedRectangle (x + w * 0.10f, y + h * 0.58f, w * 0.26f, h * 0.26f, 1.2f, strokeW * 0.9f);
            g.drawLine (x + w * 0.48f, y + h * 0.22f, x + w * 0.92f, y + h * 0.22f, strokeW);
            g.drawLine (x + w * 0.48f, y + h * 0.36f, x + w * 0.78f, y + h * 0.36f, strokeW);
            g.drawLine (x + w * 0.48f, y + h * 0.64f, x + w * 0.92f, y + h * 0.64f, strokeW);
            g.drawLine (x + w * 0.48f, y + h * 0.78f, x + w * 0.78f, y + h * 0.78f, strokeW);
        }

        void drawSaveGlyph (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float x = box.getX(), y = box.getY(), w = box.getWidth(), h = box.getHeight();
            juce::Path p;
            p.startNewSubPath (x + w * 0.16f, y + h * 0.14f);
            p.lineTo (x + w * 0.70f, y + h * 0.14f);
            p.lineTo (x + w * 0.86f, y + h * 0.30f);
            p.lineTo (x + w * 0.86f, y + h * 0.86f);
            p.lineTo (x + w * 0.16f, y + h * 0.86f);
            p.closeSubPath();
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.drawRect (juce::Rectangle<float> (x + w * 0.30f, y + h * 0.14f, w * 0.34f, h * 0.24f), strokeW * 0.9f);
            g.drawRect (juce::Rectangle<float> (x + w * 0.28f, y + h * 0.56f, w * 0.44f, h * 0.30f), strokeW * 0.9f);
        }

        void drawInfoCircleGlyph (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const auto r = box.reduced (box.getWidth() * 0.10f);
            g.setColour (col);
            g.drawEllipse (r, strokeW);
            const float cx = r.getCentreX();
            g.fillEllipse (cx - strokeW * 0.65f, r.getY() + r.getHeight() * 0.24f, strokeW * 1.3f, strokeW * 1.3f);
            g.drawLine (cx, r.getY() + r.getHeight() * 0.44f, cx, r.getY() + r.getHeight() * 0.74f, strokeW);
        }

        void drawChevronDownGlyph (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float x = box.getX(), y = box.getY(), w = box.getWidth(), h = box.getHeight();
            juce::Path p;
            p.startNewSubPath (x + w * 0.22f, y + h * 0.36f);
            p.lineTo (x + w * 0.50f, y + h * 0.66f);
            p.lineTo (x + w * 0.78f, y + h * 0.36f);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }

    float MrOssView::vuNormForGrDb (float grDb) noexcept
    {
        const float clamped = std::clamp (grDb, -20.0f, 0.0f);
        struct Knot { float db; float norm; };
        constexpr std::array<Knot, 8> knots {{
            { -20.0f, 0.00f },
            { -10.0f, 0.25f },
            {  -7.0f, 0.39f },
            {  -5.0f, 0.52f },
            {  -3.0f, 0.67f },
            {  -2.0f, 0.78f },
            {  -1.0f, 0.89f },
            {   0.0f, 1.00f }
        }};
        for (size_t i = 1; i < knots.size(); ++i)
        {
            if (clamped <= knots[i].db)
            {
                const float span = knots[i].db - knots[i - 1].db;
                const float t = span > 1.0e-5f ? (clamped - knots[i - 1].db) / span : 0.0f;
                return knots[i - 1].norm + t * (knots[i].norm - knots[i - 1].norm);
            }
        }
        return 1.0f;
    }

    // =========================================================================================
    // Bottom-Right Aspect-Locked Corner Resize Grip (50%-200%, Double-Click = 100%)
    // =========================================================================================
    struct MrOssView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrOssView& o) : owner (o)
        {
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
            setTooltip ("Drag to resize Mr OSS (50%-200%). Double-click to reset to 100%. Right-click for size menu.");
            setTitle ("Resize Mr OSS window");
        }

        void paint (juce::Graphics& g) override
        {
            const auto box = getLocalBounds().toFloat().reduced (3.0f);
            const auto col = (hovered || dragging) ? colour::accent : colour::textDim.withAlpha (0.85f);
            tabler::draw (g, tabler::Icon::resizeCorner, box, col, 1.75f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }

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
            if (! dragging)
                return;
            const auto delta = e.getScreenPosition() - startScreen;
            const float sx = (static_cast<float> (baseWidth)  * startScale + static_cast<float> (delta.x)) / static_cast<float> (baseWidth);
            const float sy = (static_cast<float> (baseHeight) * startScale + static_cast<float> (delta.y)) / static_cast<float> (baseHeight);
            const float next = clampScale (std::abs (delta.x) >= std::abs (delta.y) ? sx : sy);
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
            dragging = false;
            owner.draggingScale = false;
            if (owner.onScaleRequested)
                owner.onScaleRequested (defaultScale);
            owner.showToast ("Window Size Reset to 100%");
        }

        MrOssView& owner;
        bool hovered = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================================
    // Clickable Header Identity (Gauge icon + Mr OSS + subtitle -> toggles 1x/4x oversampling)
    // =========================================================================================
    struct MrOssView::IdentityButton final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit IdentityButton (MrOssView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Mr OSS - toggle 1x or 4x oversampling");
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto b = getLocalBounds().toFloat();
            const auto ac = colour::accent;

            if (hovered || pressed || hasKeyboardFocus (false))
            {
                g.setColour (colour::raised.withAlpha (pressed ? 0.85f : 0.45f));
                g.fillRoundedRectangle (b, 8.0f * s);
                if (hasKeyboardFocus (false))
                {
                    g.setColour (ac);
                    g.drawRoundedRectangle (b.reduced (0.8f), 8.0f * s, std::max (1.2f, 1.5f * s));
                }
            }

            const auto iconTile = juce::Rectangle<float> (2.0f * s, (b.getHeight() - 32.0f * s) * 0.5f, 32.0f * s, 32.0f * s);
            g.setColour (colour::panel.interpolatedWith (ac, 0.11f));
            g.fillRoundedRectangle (iconTile, 8.0f * s);
            g.setColour (colour::panel.interpolatedWith (ac, 0.34f));
            g.drawRoundedRectangle (iconTile, 8.0f * s, std::max (0.9f, 1.0f * s));
            tabler::draw (g, tabler::Icon::gauge, iconTile.reduced (5.5f * s), ac, std::max (1.3f, 1.8f * s));

            const float textX = iconTile.getRight() + 9.0f * s;
            const float textW = std::max (12.0f, b.getRight() - textX - 2.0f * s);

            g.setColour (colour::text);
            g.setFont (font (std::max (9.5f, 15.8f * s), Weight::semibold));
            g.drawFittedText ("Mr OSS",
                              juce::Rectangle<float> (textX, 2.0f * s, textW, 19.0f * s).toNearestInt(),
                              juce::Justification::centredLeft, 1, 0.82f);

            g.setColour (colour::textDim);
            g.setFont (font (std::max (6.8f, 10.2f * s), Weight::regular));
            g.drawFittedText ("Variable-mu limiting amplifier",
                              juce::Rectangle<float> (textX, 20.0f * s, textW, 14.0f * s).toNearestInt(),
                              juce::Justification::centredLeft, 1, 0.78f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; pressed = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost   (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            grabKeyboardFocus();
            pressed = true;
            repaint();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            const bool fire = pressed && getLocalBounds().contains (e.getPosition());
            pressed = false;
            repaint();
            if (fire && onClick)
                onClick();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (onClick)
                    onClick();
                return true;
            }
            return false;
        }

        MrOssView& owner;
        std::function<void()> onClick;
        bool hovered = false;
        bool pressed = false;
    };

    // =========================================================================================
    // Compact Header Icon / Directional Copy Button
    // =========================================================================================
    struct MrOssView::IconPillButton final : public juce::Component, public juce::SettableTooltipClient
    {
        enum class Kind { prevPreset, nextPreset, restore, copyAb };

        IconPillButton (MrOssView& o, Kind k, juce::String accessTitle)
            : owner (o), kind (k)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (accessTitle);
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto b = getLocalBounds().toFloat();
            const float rad = 7.0f * s;

            if (kind == Kind::restore || kind == Kind::copyAb)
            {
                g.setColour (pressed ? colour::controlDown : (hovered ? colour::controlHover : colour::raised));
                g.fillRoundedRectangle (b, rad);
                g.setColour (hasKeyboardFocus (false) ? colour::accent : strokeLine());
                g.drawRoundedRectangle (b.reduced (0.5f), rad, hasKeyboardFocus (false) ? std::max (1.3f, 1.5f * s) : std::max (0.85f, 1.0f * s));
            }
            else if (hovered || pressed || hasKeyboardFocus (false))
            {
                g.setColour (pressed ? colour::controlDown : colour::controlHover);
                g.fillRoundedRectangle (b.reduced (1.5f * s), 5.0f * s);
                if (hasKeyboardFocus (false))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (b.reduced (1.5f * s), 5.0f * s, std::max (1.2f, 1.4f * s));
                }
            }

            const auto ink = colour::text;
            if (kind == Kind::prevPreset)
            {
                tabler::draw (g, tabler::Icon::chevronLeft, b.withSizeKeepingCentre (15.0f * s, 15.0f * s), ink, std::max (1.25f, 1.7f * s));
            }
            else if (kind == Kind::nextPreset)
            {
                tabler::draw (g, tabler::Icon::chevronRight, b.withSizeKeepingCentre (15.0f * s, 15.0f * s), ink, std::max (1.25f, 1.7f * s));
            }
            else if (kind == Kind::restore)
            {
                tabler::draw (g, tabler::Icon::restore, b.withSizeKeepingCentre (16.0f * s, 16.0f * s), ink, std::max (1.25f, 1.7f * s));
            }
            else
            {
                const juce::String src = owner.activeAbSlot == 0 ? "A" : "B";
                const juce::String dst = owner.activeAbSlot == 0 ? "B" : "A";
                const juce::String lbl = src + " " + utf8Arrow() + " " + dst;
                g.setColour (ink);
                g.setFont (font (std::max (8.5f, 11.8f * s), Weight::semibold));
                g.drawFittedText (lbl, b.toNearestInt(), juce::Justification::centred, 1, 0.85f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; pressed = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost   (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent&) override
        {
            grabKeyboardFocus();
            pressed = true;
            repaint();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            const bool fire = pressed && getLocalBounds().contains (e.getPosition());
            pressed = false;
            repaint();
            if (fire && onClick)
                onClick();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (onClick)
                    onClick();
                return true;
            }
            return false;
        }

        MrOssView& owner;
        Kind kind;
        std::function<void()> onClick;
        bool hovered = false;
        bool pressed = false;
    };

    // =========================================================================================
    // Categorized Searchable Preset Selector Button (Center of Header Preset Pill)
    // =========================================================================================
    struct MrOssView::PresetSelectorButton final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit PresetSelectorButton (MrOssView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Presets");
        }

        void setDisplay (const juce::String& name, bool isDirty)
        {
            fullName = name.isNotEmpty() ? name : juce::String ("Custom");
            dirty = isDirty;
            setTitle ("Preset: " + fullName + (dirty ? " (modified)" : ""));
            setTooltip (fullName + (dirty ? " * (modified) - click to browse presets" : " - click to browse presets"));
            repaint();
        }

        [[nodiscard]] juce::String displayText() const
        {
            return fullName + (dirty ? juce::String (" *") : juce::String());
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto b = getLocalBounds().toFloat();

            if (hovered || pressed || hasKeyboardFocus (false))
            {
                g.setColour (pressed ? colour::controlDown : colour::controlHover);
                g.fillRoundedRectangle (b.reduced (1.5f * s), 5.0f * s);
                if (hasKeyboardFocus (false))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (b.reduced (1.5f * s), 5.0f * s, std::max (1.2f, 1.4f * s));
                }
            }

            const auto searchBox = juce::Rectangle<float> (b.getX() + 8.0f * s, b.getCentreY() - 6.5f * s, 13.0f * s, 13.0f * s);
            tabler::draw (g, tabler::Icon::search, searchBox, colour::textDim, std::max (1.1f, 1.55f * s));

            const auto chevBox = juce::Rectangle<float> (b.getRight() - 20.0f * s, b.getCentreY() - 6.0f * s, 12.0f * s, 12.0f * s);
            drawChevronDownGlyph (g, chevBox, colour::textDim, std::max (1.1f, 1.45f * s));

            const float textL = searchBox.getRight() + 6.0f * s;
            const float textR = chevBox.getX() - 4.0f * s;
            const juce::String shown = truncatePresetName (fullName, 22) + (dirty ? juce::String (" *") : juce::String());

            g.setColour (colour::text);
            g.setFont (font (std::max (8.2f, 11.4f * s), Weight::semibold));
            g.drawFittedText (shown,
                              juce::Rectangle<float> (textL, b.getY(), std::max (10.0f, textR - textL), b.getHeight()).toNearestInt(),
                              juce::Justification::centredLeft, 1, 0.85f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; pressed = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost   (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent&) override
        {
            grabKeyboardFocus();
            pressed = true;
            repaint();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            const bool fire = pressed && getLocalBounds().contains (e.getPosition());
            pressed = false;
            repaint();
            if (fire && onClick)
                onClick();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (onClick)
                    onClick();
                return true;
            }
            return false;
        }

        MrOssView& owner;
        std::function<void()> onClick;
        juce::String fullName { "00 - Init (Default)" };
        bool dirty = false;
        bool hovered = false;
        bool pressed = false;
    };

    // =========================================================================================
    // Header A | B Segmented Comparison Control
    // =========================================================================================
    struct MrOssView::AbSegmentedControl final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit AbSegmentedControl (MrOssView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("A / B comparison bank");
            setTooltip ("Switch between A and B comparison states (Undo-safe; Left/Right arrows toggle)");
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto b = getLocalBounds().toFloat();
            const float rad = 7.0f * s;

            g.setColour (fieldSurface());
            g.fillRoundedRectangle (b, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : strokeLine());
            g.drawRoundedRectangle (b.reduced (0.5f), rad, hasKeyboardFocus (false) ? std::max (1.3f, 1.5f * s) : std::max (0.85f, 1.0f * s));

            const float pad = 3.0f * s;
            const float halfW = (b.getWidth() - pad * 2.0f) * 0.5f;
            const auto pill = juce::Rectangle<float> (b.getX() + pad + static_cast<float> (owner.activeAbSlot) * halfW,
                                                      b.getY() + pad, halfW, b.getHeight() - pad * 2.0f);
            g.setColour (colour::accent);
            g.fillRoundedRectangle (pill, 5.0f * s);

            g.setFont (font (std::max (8.5f, 12.0f * s), Weight::semibold));
            for (int i = 0; i < 2; ++i)
            {
                const auto cell = juce::Rectangle<float> (b.getX() + pad + static_cast<float> (i) * halfW,
                                                          b.getY(), halfW, b.getHeight());
                g.setColour (owner.activeAbSlot == i ? colour::onAccent : colour::textDim);
                g.drawText (i == 0 ? "A" : "B", cell.toNearestInt(), juce::Justification::centred, false);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost   (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            const int slot = e.x < getWidth() / 2 ? 0 : 1;
            if (onSelect)
                onSelect (slot);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey)  { if (onSelect) onSelect (0); return true; }
            if (k == juce::KeyPress::rightKey) { if (onSelect) onSelect (1); return true; }
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                if (onSelect)
                    onSelect (1 - owner.activeAbSlot);
                return true;
            }
            return false;
        }

        MrOssView& owner;
        std::function<void (int)> onSelect;
    };

    // =========================================================================================
    // v5.1 Pill Switch Control (Header Active, Detector EXT-SC, Signal Power & Interstage)
    // =========================================================================================
    struct MrOssView::SwitchPillControl final : public juce::Component, public juce::SettableTooltipClient
    {
        SwitchPillControl (MrOssView& o, bool useDetectorAccent, juce::String accessTitle)
            : owner (o), detectorRole (useDetectorAccent)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (accessTitle);
        }

        void setState (bool v)
        {
            if (state != v)
            {
                state = v;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto b = getLocalBounds().toFloat().reduced (1.0f * s);
            const float rad = b.getHeight() * 0.5f;
            const auto ac = detectorRole ? owner.detectorAccentColour()
                                         : (owner.bypassed ? colour::textDim : colour::accent);

            g.setColour (state ? ac : fieldSurface());
            g.fillRoundedRectangle (b, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::text : (state ? ac : strokeLine()));
            g.drawRoundedRectangle (b, rad, hasKeyboardFocus (false) ? std::max (1.4f, 1.6f * s) : std::max (0.9f, 1.15f * s));

            const float thumbR = b.getHeight() * 0.34f;
            const float thumbCx = state ? (b.getRight() - rad) : (b.getX() + rad);
            const auto thumbCol = state ? colour::onAccent : colour::textDim;
            g.setColour (thumbCol);
            g.fillEllipse (thumbCx - thumbR, b.getCentreY() - thumbR, thumbR * 2.0f, thumbR * 2.0f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost   (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            grabKeyboardFocus();
            if (onToggle)
                onToggle();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                if (onToggle)
                    onToggle();
                return true;
            }
            return false;
        }

        MrOssView& owner;
        bool detectorRole = false;
        bool state = false;
        bool hovered = false;
        std::function<void()> onToggle;
    };

    // =========================================================================================
    // Signal Panel 1x / 4x Oversampling Segmented Control
    // =========================================================================================
    struct MrOssView::OversampleSegmentedControl final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit OversampleSegmentedControl (MrOssView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Oversampling 1x or 4x");
            setTooltip ("Select 1x (0 samples latency) or 4x polyphase oversampling (16 samples APDC)");
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto b = getLocalBounds().toFloat();
            const float rad = 7.0f * s;

            g.setColour (fieldSurface());
            g.fillRoundedRectangle (b, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : strokeLine());
            g.drawRoundedRectangle (b.reduced (0.5f), rad, hasKeyboardFocus (false) ? std::max (1.3f, 1.5f * s) : std::max (0.9f, 1.0f * s));

            const float pad = 3.0f * s;
            const float halfW = (b.getWidth() - pad * 2.0f) * 0.5f;
            const int activeIdx = owner.oversample4x ? 1 : 0;
            const auto pill = juce::Rectangle<float> (b.getX() + pad + static_cast<float> (activeIdx) * halfW,
                                                      b.getY() + pad, halfW, b.getHeight() - pad * 2.0f);
            g.setColour (owner.mainAccentColour());
            g.fillRoundedRectangle (pill, 5.0f * s);

            g.setFont (font (std::max (8.5f, 12.0f * s), Weight::semibold));
            const juce::String labels[2] { "1" + utf8Times(), "4" + utf8Times() };
            for (int i = 0; i < 2; ++i)
            {
                const auto cell = juce::Rectangle<float> (b.getX() + pad + static_cast<float> (i) * halfW,
                                                          b.getY(), halfW, b.getHeight());
                g.setColour (activeIdx == i ? colour::onAccent : colour::textDim);
                g.drawText (labels[i], cell.toNearestInt(), juce::Justification::centred, false);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost   (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            const bool want4x = (e.x >= getWidth() / 2);
            if (onSelect)
                onSelect (want4x);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey)  { if (onSelect) onSelect (false); return true; }
            if (k == juce::KeyPress::rightKey) { if (onSelect) onSelect (true); return true; }
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                if (onSelect)
                    onSelect (! owner.oversample4x);
                return true;
            }
            return false;
        }

        MrOssView& owner;
        std::function<void (bool)> onSelect;
    };

    // =========================================================================================
    // Footer Action / Zoom Button (Controls - 14, Init, Save, Delete, Help, 100%)
    // =========================================================================================
    struct MrOssView::FooterTextButton final : public juce::Component, public juce::SettableTooltipClient
    {
        enum class Style { controlsPill, plainText, saveWithIcon, helpWithIcon, zoomMenu };

        FooterTextButton (MrOssView& o, Style st, juce::String lbl)
            : owner (o), style (st), label (std::move (lbl))
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (label);
        }

        void setLabel (const juce::String& l)
        {
            label = l;
            setTitle (l);
            repaint();
        }

        void setHighlighted (bool h)
        {
            if (highlighted != h)
            {
                highlighted = h;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto b = getLocalBounds().toFloat();
            const bool en = isEnabled();

            if (style == Style::controlsPill)
            {
                const float rad = 6.0f * s;
                g.setColour (highlighted ? colour::accent : (pressed ? colour::controlDown : (hovered ? colour::controlHover : colour::raised)));
                g.fillRoundedRectangle (b, rad);
                g.setColour (hasKeyboardFocus (false) ? colour::accent : (highlighted ? colour::accent : strokeLine()));
                g.drawRoundedRectangle (b.reduced (0.5f), rad, hasKeyboardFocus (false) ? std::max (1.3f, 1.5f * s) : std::max (0.85f, 1.0f * s));

                const auto ink = highlighted ? colour::onAccent : colour::text;
                const auto icInk = highlighted ? colour::onAccent : colour::textDim;
                const auto icBox = juce::Rectangle<float> (b.getX() + 7.0f * s, b.getCentreY() - 6.5f * s, 13.0f * s, 13.0f * s);
                drawListDetailsGlyph (g, icBox, icInk, std::max (1.1f, 1.4f * s));
                g.setColour (ink);
                g.setFont (font (std::max (8.0f, 11.0f * s), Weight::semibold));
                g.drawFittedText (label,
                                  juce::Rectangle<float> (icBox.getRight() + 5.0f * s, b.getY(),
                                                          std::max (10.0f, b.getRight() - icBox.getRight() - 8.0f * s), b.getHeight()).toNearestInt(),
                                  juce::Justification::centredLeft, 1, 0.85f);
                return;
            }

            if (en && (hovered || pressed || hasKeyboardFocus (false)))
            {
                g.setColour (pressed ? colour::controlDown : colour::raised);
                g.fillRoundedRectangle (b.reduced (1.0f * s), 5.0f * s);
                if (hasKeyboardFocus (false))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (b.reduced (1.0f * s), 5.0f * s, std::max (1.2f, 1.4f * s));
                }
            }

            const auto textCol = ! en ? colour::panel.interpolatedWith (colour::text, 0.48f)
                                      : (style == Style::helpWithIcon ? colour::textDim : colour::text);
            g.setFont (font (std::max (8.0f, 11.4f * s), Weight::semibold));

            if (style == Style::saveWithIcon)
            {
                const auto icBox = juce::Rectangle<float> (b.getX() + 4.0f * s, b.getCentreY() - 6.5f * s, 12.5f * s, 12.5f * s);
                drawSaveGlyph (g, icBox, colour::textDim, std::max (1.05f, 1.35f * s));
                g.setColour (textCol);
                g.drawFittedText (label,
                                  juce::Rectangle<float> (icBox.getRight() + 4.0f * s, b.getY(),
                                                          std::max (10.0f, b.getRight() - icBox.getRight() - 4.0f * s), b.getHeight()).toNearestInt(),
                                  juce::Justification::centredLeft, 1, 0.85f);
            }
            else if (style == Style::helpWithIcon)
            {
                const auto icBox = juce::Rectangle<float> (b.getX() + 4.0f * s, b.getCentreY() - 6.5f * s, 13.0f * s, 13.0f * s);
                drawInfoCircleGlyph (g, icBox, colour::textDim, std::max (1.1f, 1.4f * s));
                g.setColour (textCol);
                g.drawFittedText (label,
                                  juce::Rectangle<float> (icBox.getRight() + 4.0f * s, b.getY(),
                                                          std::max (10.0f, b.getRight() - icBox.getRight() - 4.0f * s), b.getHeight()).toNearestInt(),
                                  juce::Justification::centredLeft, 1, 0.85f);
            }
            else if (style == Style::zoomMenu)
            {
                const auto icBox = juce::Rectangle<float> (b.getX() + 4.0f * s, b.getCentreY() - 6.5f * s, 13.0f * s, 13.0f * s);
                tabler::draw (g, tabler::Icon::zoomIn, icBox, colour::textDim, std::max (1.1f, 1.5f * s));
                const auto chevBox = juce::Rectangle<float> (b.getRight() - 14.0f * s, b.getCentreY() - 5.5f * s, 11.0f * s, 11.0f * s);
                drawChevronDownGlyph (g, chevBox, colour::textDim, std::max (1.05f, 1.4f * s));
                g.setColour (textCol);
                g.drawFittedText (label,
                                  juce::Rectangle<float> (icBox.getRight() + 4.0f * s, b.getY(),
                                                          std::max (10.0f, chevBox.getX() - icBox.getRight() - 6.0f * s), b.getHeight()).toNearestInt(),
                                  juce::Justification::centred, 1, 0.85f);
            }
            else
            {
                g.setColour (textCol);
                g.drawFittedText (label, b.toNearestInt(), juce::Justification::centred, 1, 0.85f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; pressed = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost   (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent&) override
        {
            if (! isEnabled())
                return;
            grabKeyboardFocus();
            pressed = true;
            repaint();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            const bool fire = isEnabled() && pressed && getLocalBounds().contains (e.getPosition());
            pressed = false;
            repaint();
            if (fire && onClick)
                onClick();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (isEnabled() && (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey))
            {
                if (onClick)
                    onClick();
                return true;
            }
            return false;
        }

        MrOssView& owner;
        Style style;
        juce::String label;
        bool highlighted = false;
        bool hovered = false;
        bool pressed = false;
        std::function<void()> onClick;
    };

    // =========================================================================================
    // v5.1 Vector Rotary Dial (with bipolar / HF-reverse zero arc, detents, fine drag, keyboard)
    // =========================================================================================
    struct MrOssView::RotaryDialControl final : public juce::Component, public juce::SettableTooltipClient
    {
        enum class ArcMode { fromMin, bipolarZero, fromMax };

        RotaryDialControl (MrOssView& o,
                           juce::String displayLabel,
                           float logicalArcRadius,
                           bool detectorAccent,
                           ArcMode mode,
                           double minV,
                           double maxV,
                           double defV,
                           bool isLog,
                           int discreteSteps = 0)
            : owner (o),
              label (std::move (displayLabel)),
              baseArcR (logicalArcRadius),
              detectorRole (detectorAccent),
              arcMode (mode),
              minVal (minV),
              maxVal (maxV),
              defaultVal (defV),
              logarithmic (isLog),
              stepCount (discreteSteps),
              value (defV)
        {
            setWantsKeyboardFocus (true);
            setTitle (label);
        }

        void setCenterDetent (bool enable, double target, double zone) noexcept
        {
            hasDetent = enable;
            detentValue = target;
            detentZone = zone;
        }

        void setValue (double v, bool notify)
        {
            const double clamped = snapAndClamp (v);
            if (std::fabs (clamped - value) < 1.0e-7)
                return;
            value = clamped;
            repaint();
            if (notify && onValueChange)
                onValueChange (value);
        }

        [[nodiscard]] double getValue() const noexcept { return value; }
        [[nodiscard]] bool isDragging() const noexcept { return dragging; }

        [[nodiscard]] double valueToNorm (double v) const noexcept
        {
            const double c = juce::jlimit (minVal, maxVal, v);
            if (stepCount > 1)
                return std::round (c) / static_cast<double> (stepCount - 1);
            if (logarithmic && minVal > 0.0 && maxVal > minVal)
                return std::log (c / minVal) / std::log (maxVal / minVal);
            return (c - minVal) / std::max (1.0e-9, maxVal - minVal);
        }

        [[nodiscard]] double normToValue (double norm) const noexcept
        {
            const double n = juce::jlimit (0.0, 1.0, norm);
            if (stepCount > 1)
                return std::round (n * static_cast<double> (stepCount - 1));
            if (logarithmic && minVal > 0.0 && maxVal > minVal)
                return minVal * std::pow (maxVal / minVal, n);
            return minVal + n * (maxVal - minVal);
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto b = getLocalBounds().toFloat();
            const auto c = b.getCentre();
            const float r = baseArcR * s;
            const float z = 0.78f * s;

            const auto ac = detectorRole ? owner.detectorAccentColour() : owner.mainAccentColour();
            const auto dialBase = dialBodyColour();
            const auto shade = dialShadeColour();
            const auto ringBg = colour::panel.interpolatedWith (colour::text, 0.23f);

            const float norm = static_cast<float> (valueToNorm (value));
            const float angle = kStartRad + norm * (kEndRad - kStartRad);
            float zeroRad = kStartRad;
            if (arcMode == ArcMode::bipolarZero)
                zeroRad = kStartRad + static_cast<float> (valueToNorm (0.0)) * (kEndRad - kStartRad);
            else if (arcMode == ArcMode::fromMax)
                zeroRad = kEndRad;

            // Track arc (278 deg)
            const float trackStroke = std::max (1.6f, 3.4f * z);
            const float valStroke   = std::max (1.8f, 4.0f * z);
            {
                juce::Path track;
                track.addCentredArc (c.x, c.y, r, r, 0.0f, kStartRad, kEndRad, true);
                g.setColour (ringBg);
                g.strokePath (track, juce::PathStrokeType (trackStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            if (std::fabs (angle - zeroRad) > 0.015f)
            {
                juce::Path valArc;
                const float a0 = std::min (zeroRad, angle);
                const float a1 = std::max (zeroRad, angle);
                valArc.addCentredArc (c.x, c.y, r, r, 0.0f, a0, a1, true);
                g.setColour (ac);
                g.strokePath (valArc, juce::PathStrokeType (valStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Bipolar / Flat zero reference tick
            if (arcMode != ArcMode::fromMin)
            {
                const auto p1 = c.getPointOnCircumference (r + 3.2f * z, zeroRad);
                const auto p2 = c.getPointOnCircumference (r + 9.2f * z, zeroRad);
                g.setColour (ac);
                g.drawLine ({ p1, p2 }, std::max (1.2f, 2.0f * z));
            }

            // Cast shadow + alloy metallic bevel + radial dome + fine concentric grooves
            {
                const float shR = r * 0.94f;
                const auto shC = c.translated (0.0f, 2.4f * s);
                juce::ColourGradient shGrad (shade.withAlpha (currentLook().dark ? 0.78f : 0.25f), shC.x, shC.y,
                                             shade.withAlpha (0.0f), shC.x + shR, shC.y, true);
                g.setGradientFill (shGrad);
                g.fillEllipse (shC.x - shR, shC.y - shR, shR * 2.0f, shR * 2.0f);
            }
            {
                const float outerR = r * 0.90f;
                g.setColour (shade);
                g.fillEllipse (c.x - outerR, c.y - outerR, outerR * 2.0f, outerR * 2.0f);

                const float alloyR = r * 0.865f;
                juce::ColourGradient alloyGrad (dialBase.interpolatedWith (colour::text, 0.40f), c.x, c.y - alloyR,
                                                dialBase.interpolatedWith (colour::text, 0.22f), c.x, c.y + alloyR, false);
                alloyGrad.addColour (0.38, dialBase.interpolatedWith (colour::text, 0.12f));
                alloyGrad.addColour (0.72, dialBase.interpolatedWith (shade, 0.55f));
                g.setGradientFill (alloyGrad);
                g.fillEllipse (c.x - alloyR, c.y - alloyR, alloyR * 2.0f, alloyR * 2.0f);

                const float midR = r * 0.82f;
                g.setColour (dialBase);
                g.fillEllipse (c.x - midR, c.y - midR, midR * 2.0f, midR * 2.0f);

                const float faceR = r * 0.77f;
                juce::ColourGradient faceGrad (dialBase.brighter (currentLook().dark ? 0.16f : 0.34f),
                                               c.x - faceR * 0.10f, c.y - faceR * 0.42f,
                                               dialBase.interpolatedWith (shade, currentLook().dark ? 0.45f : 0.18f),
                                               c.x + faceR * 0.65f, c.y + faceR * 0.72f, true);
                faceGrad.addColour (0.50, dialBase);
                g.setGradientFill (faceGrad);
                g.fillEllipse (c.x - faceR, c.y - faceR, faceR * 2.0f, faceR * 2.0f);
                g.setColour (shade.withAlpha (0.85f));
                g.drawEllipse (c.x - faceR, c.y - faceR, faceR * 2.0f, faceR * 2.0f, std::max (0.6f, 0.8f * s));

                const float rimR = r * 0.73f;
                g.setColour (dialBase.interpolatedWith (colour::text, 0.14f));
                g.drawEllipse (c.x - rimR, c.y - rimR, rimR * 2.0f, rimR * 2.0f, std::max (0.5f, 0.8f * s));

                if (r >= 17.0f)
                {
                    g.setColour (dialBase.interpolatedWith (colour::text, 0.14f).withAlpha (0.28f));
                    for (int j = 0; j < 6; ++j)
                    {
                        const float rr = r * (0.24f + static_cast<float> (j) * 0.068f);
                        g.drawEllipse (c.x - rr, c.y - rr, rr * 2.0f, rr * 2.0f, std::max (0.35f, 0.40f * s));
                    }
                }
            }

            // Crisp pointer + arc endpoint dot
            {
                const auto p0 = c.getPointOnCircumference (r * 0.24f, angle);
                const auto p1 = c.getPointOnCircumference (r * 0.68f, angle);
                g.setColour (shade.withAlpha (0.90f));
                g.drawLine ({ p0, p1 }, std::max (1.6f, 3.6f * z));
                g.setColour (owner.bypassed ? colour::textDim : colour::text);
                g.drawLine ({ p0, p1 }, std::max (1.2f, 2.5f * z));

                const auto dotPt = c.getPointOnCircumference (r, angle);
                const float dotR = std::max (1.8f, 2.95f * z);
                g.setColour (ac);
                g.fillEllipse (dotPt.x - dotR, dotPt.y - dotR, dotR * 2.0f, dotR * 2.0f);
                g.setColour (fieldSurface());
                g.drawEllipse (dotPt.x - dotR, dotPt.y - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.65f, 0.95f * z));
            }

            if (hasKeyboardFocus (false) || hovered)
            {
                const float ringR = r + 4.5f * s;
                g.setColour (hasKeyboardFocus (false) ? ac : ac.withAlpha (0.38f));
                g.drawEllipse (c.x - ringR, c.y - ringR, ringR * 2.0f, ringR * 2.0f,
                               hasKeyboardFocus (false) ? std::max (1.3f, 1.6f * s) : std::max (0.8f, 1.0f * s));
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost   (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            grabKeyboardFocus();
            dragging = true;
            dragStartValue = value;
            dragStartNorm = valueToNorm (value);
            dragStartPos = e.position;
            fineActive = e.mods.isShiftDown();
            if (onDragStart)
                onDragStart();
            notifyOverlay (true);
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float dx = std::fabs (e.position.x - dragStartPos.x);
            const float dy = dragStartPos.y - e.position.y;
            fineActive = e.mods.isShiftDown() || (dx > 42.0f);
            const double sensitivity = (stepCount > 1) ? 110.0 : (fineActive ? 540.0 : 175.0);
            const double nextNorm = juce::jlimit (0.0, 1.0, dragStartNorm + static_cast<double> (dy) / sensitivity);
            double nextVal = normToValue (nextNorm);
            if (hasDetent && ! fineActive && std::fabs (nextVal - detentValue) <= detentZone)
                nextVal = detentValue;
            setValue (nextVal, true);
            notifyOverlay (true);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (! dragging)
                return;
            dragging = false;
            fineActive = false;
            notifyOverlay (false);
            if (onDragEnd)
                onDragEnd();
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (onDragStart) onDragStart();
            setValue (defaultVal, true);
            if (onDragEnd) onDragEnd();
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::fabs (wheel.deltaY) < 1.0e-4f)
                return;
            const double dir = wheel.deltaY > 0.0f ? 1.0 : -1.0;
            const double stepNorm = (stepCount > 1) ? (1.0 / static_cast<double> (stepCount - 1))
                                                    : (e.mods.isShiftDown() ? 0.005 : 0.025);
            if (onDragStart) onDragStart();
            setValue (normToValue (valueToNorm (value) + dir * stepNorm), true);
            if (onDragEnd) onDragEnd();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (dragging && k == juce::KeyPress::escapeKey)
            {
                dragging = false;
                fineActive = false;
                setValue (dragStartValue, true);
                notifyOverlay (false);
                if (onDragEnd) onDragEnd();
                return true;
            }
            const bool fine = k.getModifiers().isShiftDown();
            const double stepNorm = (stepCount > 1) ? (1.0 / static_cast<double> (stepCount - 1))
                                                    : (fine ? 0.005 : 0.025);
            double nextNorm = valueToNorm (value);
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
                nextNorm += stepNorm;
            else if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
                nextNorm -= stepNorm;
            else if (k == juce::KeyPress::pageUpKey)
                nextNorm += stepNorm * 4.0;
            else if (k == juce::KeyPress::pageDownKey)
                nextNorm -= stepNorm * 4.0;
            else if (k == juce::KeyPress::homeKey)
                nextNorm = 0.0;
            else if (k == juce::KeyPress::endKey)
                nextNorm = 1.0;
            else if (k == juce::KeyPress::backspaceKey || k == juce::KeyPress::deleteKey)
            {
                if (onDragStart) onDragStart();
                setValue (defaultVal, true);
                if (onDragEnd) onDragEnd();
                return true;
            }
            else if (k == juce::KeyPress::returnKey && onActivateNumericEdit)
            {
                onActivateNumericEdit();
                return true;
            }
            else
            {
                return false;
            }

            if (onDragStart) onDragStart();
            setValue (normToValue (nextNorm), true);
            if (onDragEnd) onDragEnd();
            return true;
        }

        std::function<void()> onDragStart;
        std::function<void()> onDragEnd;
        std::function<void (double)> onValueChange;
        std::function<void()> onActivateNumericEdit;
        std::function<void (bool, const juce::String&, double, juce::Point<float>, bool)> onDragOverlay;

    private:
        [[nodiscard]] double snapAndClamp (double v) const noexcept
        {
            const double c = juce::jlimit (minVal, maxVal, std::isfinite (v) ? v : defaultVal);
            return stepCount > 1 ? std::round (c) : c;
        }

        void notifyOverlay (bool show)
        {
            if (onDragOverlay)
                onDragOverlay (show, label, value, getBounds().getCentre().toFloat(), fineActive);
        }

        MrOssView& owner;
        juce::String label;
        float baseArcR = 25.0f;
        bool detectorRole = false;
        ArcMode arcMode = ArcMode::fromMin;
        double minVal = 0.0;
        double maxVal = 1.0;
        double defaultVal = 0.0;
        bool logarithmic = false;
        int stepCount = 0;
        double value = 0.0;
        bool hasDetent = false;
        double detentValue = 0.0;
        double detentZone = 0.0;
        bool hovered = false;
        bool dragging = false;
        bool fineActive = false;
        double dragStartValue = 0.0;
        double dragStartNorm = 0.0;
        juce::Point<float> dragStartPos;
    };

    // =========================================================================================
    // Editable Readout Pill Button (Numeric direct entry or Ratio stepped choice dropdown)
    // =========================================================================================
    struct MrOssView::ValuePillButton final : public juce::Component, public juce::SettableTooltipClient
    {
        ValuePillButton (MrOssView& o, bool detectorAccent, bool dropdownChevron, juce::String accessTitle)
            : owner (o), detectorRole (detectorAccent), hasChevron (dropdownChevron)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (accessTitle);
            setTooltip (dropdownChevron ? "Click to choose Ratio (2:1, 4:1, 8:1, 12:1)"
                                        : "Click or press Enter to type an exact value");
        }

        void setText (const juce::String& t)
        {
            if (text != t)
            {
                text = t;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto b = getLocalBounds().toFloat();
            const float rad = 5.0f * s;
            const auto ac = detectorRole ? owner.detectorAccentColour() : owner.mainAccentColour();

            g.setColour (hovered ? colour::raised : fieldSurface());
            g.fillRoundedRectangle (b, rad);
            g.setColour (hasKeyboardFocus (false) ? ac : (hovered ? strokeLine() : sectionHairline()));
            g.drawRoundedRectangle (b.reduced (0.5f), rad, hasKeyboardFocus (false) ? std::max (1.25f, 1.4f * s) : std::max (0.85f, 1.0f * s));

            const auto ink = owner.bypassed ? colour::textDim : readableAccent (ac);
            g.setColour (ink);
            g.setFont (monoFont (std::max (7.5f, 11.0f * s)));
            const float rightInset = hasChevron ? (14.0f * s) : (4.0f * s);
            const auto textBox = juce::Rectangle<float> (b.getX() + 4.0f * s, b.getY(),
                                                         std::max (8.0f, b.getWidth() - 4.0f * s - rightInset), b.getHeight());
            g.drawFittedText (text, textBox.toNearestInt(), juce::Justification::centred, 1, 0.80f);

            if (hasChevron)
            {
                const auto chBox = juce::Rectangle<float> (b.getRight() - 14.0f * s, b.getCentreY() - 5.0f * s, 10.0f * s, 10.0f * s);
                drawChevronDownGlyph (g, chBox, colour::textDim, std::max (1.0f, 1.35f * s));
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost   (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent&) override
        {
            grabKeyboardFocus();
            if (onClick)
                onClick();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (onClick)
                    onClick();
                return true;
            }
            return false;
        }

        MrOssView& owner;
        bool detectorRole = false;
        bool hasChevron = false;
        bool hovered = false;
        juce::String text;
        std::function<void()> onClick;
    };

    // =========================================================================================
    // Inline All-14 Controls Drawer (Real parameter rows bound to model, Undo, & automation)
    // =========================================================================================
    struct MrOssView::ControlsDrawer final : public juce::Component
    {
        struct ParamRow final : public juce::Component
        {
            ParamRow (MrOssView& o, const dsp::ParamSpec& s)
                : owner (o), spec (s), toggle ("On", "Off", colour::accent)
            {
                if (dsp::choiceCount (spec) > 0)
                {
                    for (int i = 0; i < dsp::choiceCount (spec); ++i)
                        choice.addItem (juce::String::fromUTF8 (dsp::choiceName (spec, static_cast<float> (i)).c_str()), i + 1);
                    choice.setTitle (spec.name);
                    choice.onChange = [this]
                    {
                        const float next = static_cast<float> (choice.getSelectedId() - 1);
                        if (next >= 0.0f)
                        {
                            owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, spec.id, true);
                            owner.edit ([this, next] (model::Effect& e) { e.params[spec.id] = next; }, true);
                            owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, spec.id, false);
                        }
                    };
                    addAndMakeVisible (choice);
                }
                else if (spec.toggle)
                {
                    toggle.setTitle (spec.name);
                    toggle.setClickingTogglesState (false);
                    toggle.onClick = [this]
                    {
                        if (std::string_view (spec.id) == "power")
                            owner.togglePower();
                        else if (std::string_view (spec.id) == "oversample_4x")
                            owner.toggleOversampling();
                        else
                            owner.toggleBoolParam (spec.id, spec.defaultValue);
                    };
                    addAndMakeVisible (toggle);
                }
                else
                {
                    slider.setSliderStyle (juce::Slider::LinearHorizontal);
                    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                    slider.setRange (spec.min, spec.max, 0.0);
                    if (spec.logarithmic && spec.min > 0.0f)
                        slider.setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (spec.min) * spec.max));
                    slider.setDoubleClickReturnValue (true, spec.defaultValue);
                    slider.setTitle (spec.name);
                    slider.onDragStart = [this]
                    {
                        owner.studio.checkpoint();
                        owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, spec.id, true);
                    };
                    slider.onDragEnd = [this]
                    {
                        owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, spec.id, false);
                    };
                    slider.onValueChange = [this]
                    {
                        const float v = static_cast<float> (slider.getValue());
                        owner.edit ([this, v] (model::Effect& e) { e.params[spec.id] = v; }, false);
                        repaint();
                    };
                    addAndMakeVisible (slider);
                }
            }

            void syncFromEffect (const model::Effect& e)
            {
                if (std::string_view (spec.id) == "power")
                {
                    const bool on = ! (e.bypassed || readParamValue (e, "power", 1.0f) < 0.5f);
                    toggle.setToggleState (on, juce::dontSendNotification);
                    lastValue = on ? 1.0f : 0.0f;
                }
                else
                {
                    const float v = readParamValue (e, spec.id, spec.defaultValue);
                    lastValue = v;
                    if (dsp::choiceCount (spec) > 0)
                        choice.setSelectedId (juce::roundToInt (v) + 1, juce::dontSendNotification);
                    else if (spec.toggle)
                        toggle.setToggleState (v >= 0.5f, juce::dontSendNotification);
                    else if (! slider.isMouseButtonDown())
                        slider.setValue (static_cast<double> (v), juce::dontSendNotification);
                }
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                const auto b = getLocalBounds();
                const float s = owner.currentScale();
                g.setColour (sectionHairline().withAlpha (0.55f));
                g.drawHorizontalLine (b.getBottom() - 1, static_cast<float> (b.getX()), static_cast<float> (b.getRight()));

                const int nameW = std::max (80, juce::roundToInt (136.0f * s));
                const int valW  = std::max (66, juce::roundToInt (96.0f * s));
                g.setColour (colour::text);
                g.setFont (font (std::max (8.5f, 11.4f * s), Weight::semibold));
                g.drawFittedText (spec.name, b.withWidth (nameW).reduced (4, 0), juce::Justification::centredLeft, 1, 0.85f);

                g.setColour (colour::textDim);
                g.setFont (monoFont (std::max (8.0f, 10.6f * s)));
                const juce::String txt = spec.toggle
                    ? (std::string_view (spec.id) == "oversample_4x" ? (lastValue >= 0.5f ? ("4" + utf8Times()) : ("1" + utf8Times()))
                       : std::string_view (spec.id) == "interstage"  ? (lastValue >= 0.5f ? "In" : "Out")
                       : std::string_view (spec.id) == "ext_sc"      ? (lastValue >= 0.5f ? "External" : "Internal")
                                                                     : (lastValue >= 0.5f ? "On" : "Bypass"))
                    : owner.formatParamValue (spec.id, static_cast<double> (lastValue), false);
                g.drawFittedText (txt, b.withLeft (b.getRight() - valW).reduced (4, 0), juce::Justification::centredRight, 1, 0.85f);
            }

            void resized() override
            {
                const float s = owner.currentScale();
                auto r = getLocalBounds();
                const int nameW = std::max (80, juce::roundToInt (136.0f * s));
                const int valW  = std::max (66, juce::roundToInt (96.0f * s));
                r.removeFromLeft (nameW);
                r.removeFromRight (valW);
                r = r.reduced (4, 3);
                if (dsp::choiceCount (spec) > 0)
                    choice.setBounds (r.withSizeKeepingCentre (std::min (r.getWidth(), juce::roundToInt (110.0f * s)), std::max (18, r.getHeight())));
                else if (spec.toggle)
                    toggle.setBounds (r.withSizeKeepingCentre (std::min (r.getWidth(), juce::roundToInt (74.0f * s)), std::max (18, r.getHeight())));
                else
                    slider.setBounds (r);
            }

            MrOssView& owner;
            dsp::ParamSpec spec;
            juce::Slider slider;
            PillSwitch toggle;
            juce::ComboBox choice;
            float lastValue = 0.0f;
        };

        struct RowContainer final : public juce::Component
        {
            juce::OwnedArray<ParamRow> rows;
            void resized() override
            {
                const int rowH = std::max (24, getHeight() / std::max (1, rows.size()));
                for (int i = 0; i < rows.size(); ++i)
                    rows[i]->setBounds (0, i * rowH, getWidth(), rowH);
            }
        };

        explicit ControlsDrawer (MrOssView& o)
            : owner (o), container (std::make_unique<RowContainer>())
        {
            setOpaque (true);
            setWantsKeyboardFocus (true);
            setTitle ("All Mr OSS controls");
            closeBtn.setTooltip ("Close all-controls drawer (Esc)");
            closeBtn.onClick = [this] { owner.setControlsDrawerOpen (false); };
            addAndMakeVisible (closeBtn);

            for (const auto& sp : dsp::paramSpecs (dsp::EffectType::mrOss))
            {
                auto* row = container->rows.add (new ParamRow (owner, sp));
                container->addAndMakeVisible (row);
            }
            viewport.setViewedComponent (container.get(), false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
        }

        [[nodiscard]] int paramCount() const noexcept { return container->rows.size(); }

        void syncFromEffect (const model::Effect& e)
        {
            for (auto* row : container->rows)
                row->syncFromEffect (e);
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto b = getLocalBounds().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (b, 10.0f * s);
            g.setColour (colour::accent.withAlpha (0.75f));
            g.drawRoundedRectangle (b.reduced (0.8f), 10.0f * s, std::max (1.1f, 1.35f * s));

            const int headH = std::max (22, juce::roundToInt (30.0f * s));
            g.setColour (colour::text);
            g.setFont (font (std::max (9.0f, 12.4f * s), Weight::semibold));
            g.drawText ("All Controls " + utf8MidDot() + " 14",
                        juce::Rectangle<int> (juce::roundToInt (12.0f * s), 0, getWidth() - juce::roundToInt (90.0f * s), headH),
                        juce::Justification::centredLeft, false);
            g.setColour (sectionHairline());
            g.drawHorizontalLine (headH, b.getX() + 6.0f * s, b.getRight() - 6.0f * s);
        }

        void resized() override
        {
            const float s = owner.currentScale();
            const int headH = std::max (22, juce::roundToInt (30.0f * s));
            const int btnW  = std::max (46, juce::roundToInt (58.0f * s));
            const int btnH  = std::max (18, juce::roundToInt (22.0f * s));
            closeBtn.setBounds (getWidth() - btnW - juce::roundToInt (8.0f * s), (headH - btnH) / 2, btnW, btnH);

            const auto area = getLocalBounds().withTrimmedTop (headH + 4).reduced (juce::roundToInt (8.0f * s), juce::roundToInt (4.0f * s));
            viewport.setBounds (area);
            const int rowH = std::max (24, juce::roundToInt (28.0f * s));
            container->setSize (std::max (120, area.getWidth() - viewport.getScrollBarThickness() - 2),
                                rowH * std::max (1, container->rows.size()));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.setControlsDrawerOpen (false);
                return true;
            }
            return false;
        }

        MrOssView& owner;
        juce::TextButton closeBtn { "Close" };
        juce::Viewport viewport;
        std::unique_ptr<RowContainer> container;
    };

    // =========================================================================================
    // Scoped ComboBox LookAndFeel for Detector Sidechain Key Picker (50%-200% font & waveform icon)
    // =========================================================================================
    struct MrOssView::KeyBoxLnf final : public juce::LookAndFeel_V4
    {
        explicit KeyBoxLnf (MrOssView& o) : owner (o) {}

        void drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box) override
        {
            const float s = owner.currentScale();
            const auto b = juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (w), static_cast<float> (h));
            const float rad = 7.0f * s;
            const bool missingKey = owner.extScOn && ! owner.hasValidSidechainKey();

            g.setColour (colour::raised);
            g.fillRoundedRectangle (b, rad);
            g.setColour (box.hasKeyboardFocus (false) ? colour::accent : (missingKey ? colour::warning : strokeLine()));
            g.drawRoundedRectangle (b.reduced (0.5f), rad, std::max (0.9f, (missingKey ? 1.25f : 1.0f) * s));

            const auto icBox = juce::Rectangle<float> (6.0f * s, (b.getHeight() - 13.0f * s) * 0.5f, 13.0f * s, 13.0f * s);
            tabler::draw (g, tabler::Icon::waveform, icBox, colour::textDim, std::max (1.0f, 1.45f * s));

            const auto chevBox = juce::Rectangle<float> (b.getRight() - 18.0f * s, (b.getHeight() - 11.0f * s) * 0.5f, 11.0f * s, 11.0f * s);
            drawChevronDownGlyph (g, chevBox, colour::textDim, std::max (1.0f, 1.4f * s));
        }

        void positionComboBoxText (juce::ComboBox& box, juce::Label& label) override
        {
            const float s = owner.currentScale();
            const int left = juce::roundToInt (22.0f * s);
            const int right = juce::roundToInt (20.0f * s);
            label.setBounds (left, 0, std::max (12, box.getWidth() - left - right), box.getHeight());
            label.setFont (font (std::max (7.2f, 11.0f * s), Weight::semibold));
            label.setColour (juce::Label::textColourId, colour::text);
        }

        juce::Font getComboBoxFont (juce::ComboBox&) override
        {
            return font (std::max (7.2f, 11.0f * owner.currentScale()), Weight::semibold);
        }

        MrOssView& owner;
    };

    // =========================================================================================
    // Persistent Default Scale Helpers
    // =========================================================================================
    float MrOssView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrOssDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrOssView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrOssDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrOssView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrOssDefaultScale);
        props.saveIfNeeded();
    }

    // =========================================================================================
    // Constructor & Destructor
    // =========================================================================================
    MrOssView::MrOssView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        helpGuideAvailable = (guides::find ("mr-oss") != nullptr);

        // --- Header Controls ---
        identityBtn = std::make_unique<IdentityButton> (*this);
        identityBtn->onClick = [this] { toggleOversampling(); };
        addAndMakeVisible (*identityBtn);

        prevPresetBtn = std::make_unique<IconPillButton> (*this, IconPillButton::Kind::prevPreset, "Previous preset");
        prevPresetBtn->setTooltip ("Load previous Mr OSS preset");
        prevPresetBtn->onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (*prevPresetBtn);

        presetMenuBtn = std::make_unique<PresetSelectorButton> (*this);
        presetMenuBtn->onClick = [this] { showCategorizedPresetMenu(); };
        addAndMakeVisible (*presetMenuBtn);

        nextPresetBtn = std::make_unique<IconPillButton> (*this, IconPillButton::Kind::nextPreset, "Next preset");
        nextPresetBtn->setTooltip ("Load next Mr OSS preset");
        nextPresetBtn->onClick = [this] { stepPreset (1); };
        addAndMakeVisible (*nextPresetBtn);

        restorePresetBtn = std::make_unique<IconPillButton> (*this, IconPillButton::Kind::restore, "Restore preset");
        restorePresetBtn->setTooltip ("Restore the loaded preset in the active A/B bank (preserves host bypass)");
        restorePresetBtn->onClick = [this] { restoreLoadedPresetInActiveBank(); };
        addAndMakeVisible (*restorePresetBtn);

        abSegment = std::make_unique<AbSegmentedControl> (*this);
        abSegment->onSelect = [this] (int slot) { switchAbSlot (slot); };
        addAndMakeVisible (*abSegment);

        copyAbBtn = std::make_unique<IconPillButton> (*this, IconPillButton::Kind::copyAb, "Copy comparison state");
        copyAbBtn->setTooltip ("Copy active A/B state into the alternate slot");
        copyAbBtn->onClick = [this] { copyAbSlot(); };
        addAndMakeVisible (*copyAbBtn);

        headerActiveSwitch = std::make_unique<SwitchPillControl> (*this, false, "Active / Bypass");
        headerActiveSwitch->setTooltip ("Active / Bypass (synced bidirectionally with Signal Power and host bypass)");
        headerActiveSwitch->onToggle = [this] { togglePower(); };
        addAndMakeVisible (*headerActiveSwitch);

        // --- Amplifier Panel Dials & Editable Readout Pills ---
        inputKnob = std::make_unique<RotaryDialControl> (*this, "Input", 35.0f, false, RotaryDialControl::ArcMode::fromMin, 0.0, 60.0, 18.0, false);
        inputKnob->setTooltip ("Input: gain-compensated tube drive (0 to 60 dB, 0-100 dial). Shift: fine, Double-click: reset");
        inputPill = std::make_unique<ValuePillButton> (*this, false, false, "Input value");
        wireDial (*inputKnob, *inputPill, "input_db");

        ratioKnob = std::make_unique<RotaryDialControl> (*this, "Ratio", 26.0f, false, RotaryDialControl::ArcMode::fromMin, 0.0, 3.0, 1.0, false, 4);
        ratioKnob->setTooltip ("Ratio: 4-step variable-mu feedback ratio (2:1, 4:1, 8:1, 12:1)");
        ratioPill = std::make_unique<ValuePillButton> (*this, false, true, "Ratio choice");
        wireDial (*ratioKnob, *ratioPill, "ratio");

        attackKnob = std::make_unique<RotaryDialControl> (*this, "Attack", 25.0f, false, RotaryDialControl::ArcMode::fromMin, 0.1, 2.0, 0.6, true);
        attackKnob->setTooltip ("Attack: Fast (0.1 ms) to Slow (2.0 ms). Shift: fine, Double-click: reset");
        attackPill = std::make_unique<ValuePillButton> (*this, false, false, "Attack value");
        wireDial (*attackKnob, *attackPill, "attack_ms");

        releaseKnob = std::make_unique<RotaryDialControl> (*this, "Release", 25.0f, false, RotaryDialControl::ArcMode::fromMin, 27.0, 572.0, 160.0, true);
        releaseKnob->setTooltip ("Release: Fast (27 ms) to Slow (572 ms). Shift: fine, Double-click: reset");
        releasePill = std::make_unique<ValuePillButton> (*this, false, false, "Release value");
        wireDial (*releaseKnob, *releasePill, "release_ms");

        outputKnob = std::make_unique<RotaryDialControl> (*this, "Output", 35.0f, false, RotaryDialControl::ArcMode::bipolarZero, -30.0, 30.0, 0.0, false);
        outputKnob->setCenterDetent (true, 0.0, 0.6);
        outputKnob->setTooltip ("Output: clean output level (-30 to +30 dB, 50 = 0 dB). Shift: fine, Double-click: reset");
        outputPill = std::make_unique<ValuePillButton> (*this, false, false, "Output value");
        wireDial (*outputKnob, *outputPill, "output_db");

        // --- Detector Panel Controls ---
        extScSwitch = std::make_unique<SwitchPillControl> (*this, true, "External sidechain");
        extScSwitch->setTooltip ("EXT-SC: key detector from external sidechain source (holds 0 dB GR safely when no bus is routed)");
        extScSwitch->onToggle = [this] { toggleBoolParam ("ext_sc", 0.0f); };
        addAndMakeVisible (*extScSwitch);

        keyBoxLnf = std::make_unique<KeyBoxLnf> (*this);
        keyBox.setLookAndFeel (keyBoxLnf.get());
        keyBox.setColour (juce::ComboBox::textColourId, colour::text);
        keyBox.setColour (juce::ComboBox::backgroundColourId, colour::raised);
        keyBox.setTitle ("Sidechain source");
        keyBox.setTooltip ("Host sidechain key source (used when EXT-SC is enabled; cyclic routes are blocked)");
        keyBox.onChange = [this]
        {
            const int key = keyBox.getSelectedId() - 1;
            edit ([key] (model::Effect& e) { e.sidechain = key > 0 ? key : -1; }, true);
        };
        addAndMakeVisible (keyBox);

        hpfKnob = std::make_unique<RotaryDialControl> (*this, "HPF", 22.0f, true, RotaryDialControl::ArcMode::fromMin, 20.0, 500.0, 20.0, true);
        hpfKnob->setTooltip ("Detector HPF: 12 dB/oct sidechain high-pass (20 Hz = Off to 500 Hz)");
        hpfPill = std::make_unique<ValuePillButton> (*this, true, false, "HPF value");
        wireDial (*hpfKnob, *hpfPill, "sc_hpf_hz");

        midFreqKnob = std::make_unique<RotaryDialControl> (*this, "Mid Freq", 22.0f, true, RotaryDialControl::ArcMode::fromMin, 500.0, 10000.0, 2500.0, true);
        midFreqKnob->setTooltip ("Detector Mid Freq: sidechain bell center frequency (500 Hz to 10 kHz)");
        midFreqPill = std::make_unique<ValuePillButton> (*this, true, false, "Mid Freq value");
        wireDial (*midFreqKnob, *midFreqPill, "sc_mid_freq_hz");

        midGainKnob = std::make_unique<RotaryDialControl> (*this, "Mid Gain", 22.0f, true, RotaryDialControl::ArcMode::bipolarZero, -6.0, 6.0, 0.0, false);
        midGainKnob->setCenterDetent (true, 0.0, 0.22);
        midGainKnob->setTooltip ("Detector Mid Gain: sidechain bell gain (-6 to +6 dB, center detent at 0 dB)");
        midGainPill = std::make_unique<ValuePillButton> (*this, true, false, "Mid Gain value");
        wireDial (*midGainKnob, *midGainPill, "sc_mid_gain_db");

        hfKnob = std::make_unique<RotaryDialControl> (*this, "HF / Flat", 22.0f, true, RotaryDialControl::ArcMode::fromMax, -16.0, 0.0, 0.0, false);
        hfKnob->setTooltip ("Detector HF / Flat: dynamic high-frequency attenuation (-16 dB HF CCW to 0 dB Flat CW)");
        hfPill = std::make_unique<ValuePillButton> (*this, true, false, "HF / Flat value");
        wireDial (*hfKnob, *hfPill, "sc_hf_db");

        // --- Signal Panel Controls ---
        powerSwitch = std::make_unique<SwitchPillControl> (*this, false, "Power");
        powerSwitch->setTooltip ("Power: click-free hardware bypass (synced bidirectionally with header Active and host bypass)");
        powerSwitch->onToggle = [this] { togglePower(); };
        addAndMakeVisible (*powerSwitch);

        interstageSwitch = std::make_unique<SwitchPillControl> (*this, false, "Interstage transformer");
        interstageSwitch->setTooltip ("Interstage: switchable iron-core interstage transformer (Out = clean, In = transformer warmth)");
        interstageSwitch->onToggle = [this] { toggleBoolParam ("interstage", 1.0f); };
        addAndMakeVisible (*interstageSwitch);

        osSegment = std::make_unique<OversampleSegmentedControl> (*this);
        osSegment->onSelect = [this] (bool want4x) { setOversampling (want4x); };
        addAndMakeVisible (*osSegment);

        mixKnob = std::make_unique<RotaryDialControl> (*this, "Mix", 28.0f, false, RotaryDialControl::ArcMode::fromMin, 0.0, 1.0, 1.0, false);
        mixKnob->setTooltip ("Mix: phase-coherent parallel Dry/Wet blend (0% Dry to 100% Wet, aligned at 1x and 4x)");
        mixPill = std::make_unique<ValuePillButton> (*this, false, false, "Mix value");
        wireDial (*mixKnob, *mixPill, "mix_pct");

        // --- Footer Controls ---
        controlsBtn = std::make_unique<FooterTextButton> (*this, FooterTextButton::Style::controlsPill, "Controls " + utf8MidDot() + " 14");
        controlsBtn->setTooltip ("Open or close all 14 Mr OSS controls in a scrollable list");
        controlsBtn->onClick = [this] { setControlsDrawerOpen (! controlsDrawerOpen); };
        addAndMakeVisible (*controlsBtn);

        initBtn = std::make_unique<FooterTextButton> (*this, FooterTextButton::Style::plainText, "Init");
        initBtn->setTooltip ("Initialize all Mr OSS controls to factory defaults and enable processing");
        initBtn->onClick = [this] { resetToInit(); };
        addAndMakeVisible (*initBtn);

        saveBtn = std::make_unique<FooterTextButton> (*this, FooterTextButton::Style::saveWithIcon, "Save");
        saveBtn->setTooltip ("Save current Mr OSS settings as a reusable user preset (.mseffect)");
        saveBtn->onClick = [this] { askToSaveUserPreset(); };
        addAndMakeVisible (*saveBtn);

        deleteBtn = std::make_unique<FooterTextButton> (*this, FooterTextButton::Style::plainText, "Delete");
        deleteBtn->setTooltip ("Delete selected user preset (factory presets are read-only)");
        deleteBtn->onClick = [this] { askToDeleteUserPreset(); };
        addAndMakeVisible (*deleteBtn);

        helpBtn = std::make_unique<FooterTextButton> (*this, FooterTextButton::Style::helpWithIcon, "Help");
        helpBtn->setTooltip ("Open Mr OSS guide");
        helpBtn->onClick = [this] { openHelpGuideIfAvailable(); };
        addChildComponent (*helpBtn);
        helpBtn->setVisible (helpGuideAvailable);

        sizeMenuBtn = std::make_unique<FooterTextButton> (*this, FooterTextButton::Style::zoomMenu, "100%");
        sizeMenuBtn->setTooltip ("Choose Mr OSS window size (50%-200%) or save current size as default");
        sizeMenuBtn->onClick = [this] { showScaleMenu (sizeMenuBtn->getScreenBounds().getBottomLeft()); };
        addAndMakeVisible (*sizeMenuBtn);

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        // Inline 14-parameter drawer (hidden until toggled)
        controlsDrawer = std::make_unique<ControlsDrawer> (*this);
        addChildComponent (*controlsDrawer);

        reloadPresets();
        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrOssView::~MrOssView()
    {
        keyBox.setLookAndFeel (nullptr);
        dismissInlineEditor (false);
        stopTimer();
        studio.removeListener (this);
    }

    // =========================================================================================
    // Public Verification & Control Hooks
    // =========================================================================================
    void MrOssView::setControlsDrawerOpen (bool open)
    {
        if (controlsDrawerOpen == open)
            return;
        dismissInlineEditor (false);
        controlsDrawerOpen = open;
        if (controlsDrawer != nullptr)
        {
            controlsDrawer->setVisible (open);
            if (open)
            {
                if (const auto* e = effect())
                    controlsDrawer->syncFromEffect (*e);
                controlsDrawer->toFront (true);
            }
        }
        if (controlsBtn != nullptr)
            controlsBtn->setHighlighted (open);
        resized();
        repaint();
    }

    bool MrOssView::isControlsDrawerOpen() const noexcept { return controlsDrawerOpen; }

    int MrOssView::controlsDrawerParamCount() const noexcept
    {
        return controlsDrawer != nullptr ? controlsDrawer->paramCount() : 0;
    }

    void MrOssView::selectBank (int bankIndex) { switchAbSlot (bankIndex); }
    void MrOssView::copyActiveBankToOther()    { copyAbSlot(); }
    void MrOssView::restoreActiveBankToPreset() { restoreLoadedPresetInActiveBank(); }

    bool MrOssView::applyFactoryPresetByName (const juce::String& name)
    {
        for (size_t i = 0; i < presets.size(); ++i)
        {
            if (presets[i].isFactory && presets[i].name == name)
            {
                applyPreset (static_cast<int> (i));
                return true;
            }
        }
        return false;
    }

    juce::String MrOssView::currentPresetDisplayText() const
    {
        return presetMenuBtn != nullptr ? presetMenuBtn->displayText() : juce::String();
    }

    bool MrOssView::isDeleteUserPresetEnabled() const noexcept
    {
        return deleteBtn != nullptr && deleteBtn->isEnabled();
    }

    bool MrOssView::commitNumericValueText (const char* paramId, const juce::String& text)
    {
        double parsed = 0.0;
        if (! parseNumericInput (paramId, text, parsed))
            return false;
        const float fval = static_cast<float> (parsed);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        edit ([paramId, fval] (model::Effect& e) { e.params[paramId] = fval; }, true);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        return true;
    }

    void MrOssView::triggerPowerToggle()      { togglePower(); }
    void MrOssView::triggerInterstageToggle() { toggleBoolParam ("interstage", 1.0f); }
    void MrOssView::triggerExtScToggle()      { toggleBoolParam ("ext_sc", 0.0f); }
    void MrOssView::triggerOversampleToggle() { toggleOversampling(); }
    void MrOssView::triggerInit()             { resetToInit(); }

    juce::String MrOssView::meterReadoutText() const
    {
        if (bypassed)
            return "Bypassed";
        juce::String grTxt;
        if (std::fabs (meterGrDb) < 0.05f)
            grTxt = "0.0 dB GR";
        else
            grTxt = utf8Minus() + juce::String (std::fabs (meterGrDb), 1) + " dB GR";

        if (meterHfDb < -0.15f)
            grTxt += " / HF " + utf8Minus() + juce::String (std::fabs (meterHfDb), 1) + " dB";
        return grTxt;
    }

    juce::String MrOssView::detectorStatusText() const
    {
        if (! extScOn)
            return "Internal detector";
        if (hasValidSidechainKey())
        {
            return sidechainChannel > 0
                ? ("External " + utf8MidDot() + " Ch " + juce::String (sidechainChannel))
                : juce::String ("External key");
        }
        return "No key " + utf8MidDot() + " 0 dB GR";
    }

    void MrOssView::applyObservedTelemetry (const dsp::mrOss::Telemetry& t, bool snapBallistics)
    {
        telemetry = t;
        const float targetGr = bypassed ? 0.0f : std::clamp (t.gainReductionDb, -20.0f, 0.0f);
        const float targetHf = bypassed ? 0.0f : std::clamp (t.hfReductionDb, -16.0f, 0.0f);
        if (snapBallistics)
        {
            meterGrDb = targetGr;
            meterHfDb = targetHf;
        }
        else
        {
            const float cGr = targetGr < meterGrDb ? 0.58f : 0.19f;
            const float cHf = targetHf < meterHfDb ? 0.58f : 0.19f;
            meterGrDb += (targetGr - meterGrDb) * cGr;
            meterHfDb += (targetHf - meterHfDb) * cHf;
        }
        repaint();
    }

    // =========================================================================================
    // Model & Parameter Wiring
    // =========================================================================================
    model::Effect* MrOssView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    const model::Effect* MrOssView::effect() const
    {
        return studio.project().findEffect (effectId);
    }

    int MrOssView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    juce::String MrOssView::channelContextLabel() const
    {
        const int ch = channel();
        if (ch < 0)
            return "Insert";
        if (ch == 0)
            return "Master";
        const auto& mixer = studio.project().mixer;
        if (ch < static_cast<int> (mixer.size()))
        {
            const auto name = juce::String::fromUTF8 (mixer[static_cast<size_t> (ch)].name.c_str()).trim();
            if (name.isNotEmpty())
                return "Ch " + juce::String (ch) + " / " + name;
        }
        return "Ch " + juce::String (ch);
    }

    bool MrOssView::hasValidSidechainKey() const noexcept
    {
        return (sidechainChannel > 0 && sidechainRouteValid) || telemetry.extScActive;
    }

    juce::Colour MrOssView::mainAccentColour() const noexcept
    {
        return bypassed ? colour::textDim : colour::accent;
    }

    juce::Colour MrOssView::detectorAccentColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return isHighContrastLook() ? colour::accent : colour::band4;
    }

    void MrOssView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrOssView::wireDial (RotaryDialControl& knob, ValuePillButton& pill, const char* paramId)
    {
        knob.onDragStart = [this, paramId]
        {
            dismissInlineEditor (true);
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        knob.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        knob.onValueChange = [this, paramId] (double val)
        {
            const float fval = static_cast<float> (val);
            edit ([paramId, fval] (model::Effect& e) { e.params[paramId] = fval; }, false);
            repaint();
        };
        knob.onDragOverlay = [this, paramId] (bool show, const juce::String& lbl, double val,
                                              juce::Point<float> anchor, bool fine)
        {
            showingDragTip = show;
            dragFineMode = fine;
            if (show)
            {
                activeDragLabel = lbl;
                activeDragValue = formatParamValue (paramId, val, true);
                activeDragAnchor = anchor;
            }
            repaint();
        };

        if (std::string_view (paramId) == "ratio")
        {
            knob.onActivateNumericEdit = [this] { showRatioPopupMenu(); };
            pill.onClick = [this] { showRatioPopupMenu(); };
        }
        else
        {
            knob.onActivateNumericEdit = [this, paramId, &pill] { showInlineEditor (paramId, pill); };
            pill.onClick = [this, paramId, &pill] { showInlineEditor (paramId, pill); };
        }

        addAndMakeVisible (knob);
        addAndMakeVisible (pill);
    }

    void MrOssView::showRatioPopupMenu()
    {
        dismissInlineEditor (false);
        const auto* cur = effect();
        const int curIdx = cur != nullptr ? std::clamp (juce::roundToInt (readParamValue (*cur, "ratio", 1.0f)), 0, 3) : 1;
        juce::PopupMenu menu;
        constexpr std::array<const char*, 4> labels { "2:1", "4:1", "8:1", "12:1" };
        for (int i = 0; i < 4; ++i)
            menu.addItem (i + 1, labels[static_cast<size_t> (i)], true, i == curIdx);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (ratioPill->getScreenBounds()),
                            [safe = juce::Component::SafePointer<MrOssView> (this)] (int res)
                            {
                                if (safe == nullptr || res < 1 || res > 4)
                                    return;
                                const float next = static_cast<float> (res - 1);
                                safe->studio.automationGesture (model::AutomationTarget::effectParam, safe->channel(), safe->effectId, "ratio", true);
                                safe->edit ([next] (model::Effect& e) { e.params["ratio"] = next; }, true);
                                safe->studio.automationGesture (model::AutomationTarget::effectParam, safe->channel(), safe->effectId, "ratio", false);
                            });
    }

    void MrOssView::showInlineEditor (const char* paramId, ValuePillButton& anchor)
    {
        dismissInlineEditor (false);
        const auto* cur = effect();
        const auto* sp = findSpecById (paramId);
        if (cur == nullptr || sp == nullptr)
            return;

        inlineParamId = paramId;
        inlineEditor = std::make_unique<juce::TextEditor>();
        const float s = currentScale();
        inlineEditor->setFont (monoFont (std::max (8.0f, 11.0f * s)));
        inlineEditor->setJustification (juce::Justification::centred);
        inlineEditor->setSelectAllWhenFocused (true);
        inlineEditor->setEscapeAndReturnKeysConsumed (true);

        const float val = readParamValue (*cur, paramId, sp->defaultValue);
        if (std::string_view (paramId) == "mix_pct")
            inlineEditor->setText (juce::String (juce::roundToInt (val * 100.0f)), false);
        else if (std::string_view (paramId) == "attack_ms")
            inlineEditor->setText (juce::String (val, 2), false);
        else if (std::string_view (paramId) == "release_ms" || std::string_view (paramId) == "sc_hpf_hz"
                 || std::string_view (paramId) == "sc_mid_freq_hz")
            inlineEditor->setText (juce::String (juce::roundToInt (val)), false);
        else
            inlineEditor->setText (juce::String (val, 1), false);

        inlineEditor->onReturnKey = [this] { dismissInlineEditor (true); };
        inlineEditor->onEscapeKey = [this] { dismissInlineEditor (false); };
        inlineEditor->onFocusLost = [this] { dismissInlineEditor (true); };

        inlineEditor->setBounds (anchor.getBounds());
        addAndMakeVisible (*inlineEditor);
        inlineEditor->grabKeyboardFocus();
    }

    void MrOssView::dismissInlineEditor (bool commit)
    {
        if (inlineEditor == nullptr)
            return;
        const auto txt = inlineEditor->getText();
        const char* pid = inlineParamId;
        inlineParamId = nullptr;
        inlineEditor->onFocusLost = nullptr;
        inlineEditor->onReturnKey = nullptr;
        inlineEditor->onEscapeKey = nullptr;
        removeChildComponent (inlineEditor.get());
        inlineEditor.reset();

        if (commit && pid != nullptr)
            (void) commitNumericValueText (pid, txt);
        repaint();
    }

    void MrOssView::togglePower()
    {
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        const bool currentlyBypassed = cur->bypassed || (readParamValue (*cur, "power", 1.0f) < 0.5f);
        const bool nextBypassed = ! currentlyBypassed;
        edit ([nextBypassed] (model::Effect& e)
        {
            e.bypassed = nextBypassed;
            e.params["power"] = 1.0f;
        }, true);
    }

    void MrOssView::toggleBoolParam (const char* paramId, float defaultVal)
    {
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        const float next = readParamValue (*cur, paramId, defaultVal) >= 0.5f ? 0.0f : 1.0f;
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        edit ([paramId, next] (model::Effect& e) { e.params[paramId] = next; }, true);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
    }

    void MrOssView::setOversampling (bool enable4x)
    {
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        const bool cur4x = readParamValue (*cur, "oversample_4x", 0.0f) >= 0.5f;
        if (cur4x == enable4x)
            return;
        const float nextVal = enable4x ? 1.0f : 0.0f;
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "oversample_4x", true);
        edit ([nextVal] (model::Effect& e) { e.params["oversample_4x"] = nextVal; }, true);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "oversample_4x", false);
        showToast (enable4x ? ("4" + utf8Times() + " Oversampling Enabled " + utf8MidDot() + " 16 smp")
                            : ("1" + utf8Times() + " Oversampling " + utf8MidDot() + " 0 smp"));
    }

    void MrOssView::toggleOversampling()
    {
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        setOversampling (readParamValue (*cur, "oversample_4x", 0.0f) < 0.5f);
    }

    void MrOssView::showToast (const juce::String& message)
    {
        toastText = message;
        toastTicksRemaining = 54; // ~1.8 s at 30 Hz
        repaint();
    }

    // =========================================================================================
    // Categorized Preset Browser & User Presets (.mseffect)
    // =========================================================================================
    void MrOssView::reloadPresets()
    {
        presets.clear();
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrOss))
        {
            PresetEntry entry;
            entry.name = juce::String::fromUTF8 (p.name.c_str());
            entry.group = juce::String::fromUTF8 (p.group.c_str());
            entry.isFactory = true;
            entry.values = dsp::valuesFor (dsp::EffectType::mrOss, p);
            presets.push_back (std::move (entry));
        }

        const auto userList = effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrOss);
        for (const auto& u : userList)
        {
            if (u.type != dsp::EffectType::mrOss)
                continue;
            PresetEntry entry;
            entry.name = u.name;
            entry.group = "User";
            entry.isFactory = false;
            entry.values = effectPresets::valuesFor (u);
            entry.file = u.file;
            presets.push_back (std::move (entry));
        }
    }

    void MrOssView::syncPresetSelection (const model::Effect& e)
    {
        int matched = -1;
        for (size_t i = 0; i < presets.size(); ++i)
        {
            if (paramsMatchValues (e, presets[i].values))
            {
                matched = static_cast<int> (i);
                break;
            }
        }

        if (matched >= 0)
        {
            activePresetIndex = matched;
            lastLoadedPresetIndex = matched;
            abPresetIndex[static_cast<size_t> (activeAbSlot)] = matched;
            presetDirty = false;
            presetMenuBtn->setDisplay (presets[static_cast<size_t> (matched)].name, false);
        }
        else if (activePresetIndex >= 0 && activePresetIndex < static_cast<int> (presets.size()))
        {
            presetDirty = true;
            presetMenuBtn->setDisplay (presets[static_cast<size_t> (activePresetIndex)].name, true);
        }
        else
        {
            presetDirty = false;
            presetMenuBtn->setDisplay ("Custom", false);
        }

        const bool canDelete = activePresetIndex >= 0
                            && activePresetIndex < static_cast<int> (presets.size())
                            && ! presets[static_cast<size_t> (activePresetIndex)].isFactory
                            && presets[static_cast<size_t> (activePresetIndex)].file.existsAsFile();
        deleteBtn->setEnabled (canDelete);
        deleteBtn->repaint();
    }

    void MrOssView::showCategorizedPresetMenu()
    {
        dismissInlineEditor (false);
        reloadPresets();
        if (const auto* e = effect())
            syncPresetSelection (*e);

        juce::PopupMenu menu;
        menu.addSectionHeader ("Mr OSS Factory Presets");

        std::vector<juce::String> categoryOrder;
        std::map<juce::String, std::vector<int>> factoryByCategory;
        std::vector<int> userIndices;

        for (size_t i = 0; i < presets.size(); ++i)
        {
            const auto& entry = presets[i];
            if (entry.isFactory)
            {
                const juce::String cat = entry.group.isNotEmpty() ? entry.group : "General";
                if (factoryByCategory.find (cat) == factoryByCategory.end())
                    categoryOrder.push_back (cat);
                factoryByCategory[cat].push_back (static_cast<int> (i));
            }
            else
            {
                userIndices.push_back (static_cast<int> (i));
            }
        }

        for (const auto& cat : categoryOrder)
        {
            juce::PopupMenu sub;
            for (const int idx : factoryByCategory[cat])
            {
                const bool ticked = (idx == activePresetIndex && ! presetDirty);
                sub.addItem (idx + 1, presets[static_cast<size_t> (idx)].name, true, ticked);
            }
            menu.addSubMenu (cat, sub);
        }

        menu.addSeparator();
        {
            juce::PopupMenu userSub;
            if (userIndices.empty())
            {
                userSub.addItem (-1, "(No User Presets Saved)", false, false);
            }
            else
            {
                for (const int idx : userIndices)
                {
                    const bool ticked = (idx == activePresetIndex && ! presetDirty);
                    userSub.addItem (idx + 1, presets[static_cast<size_t> (idx)].name, true, ticked);
                }
            }
            menu.addSubMenu ("User Presets", userSub);
        }

        menu.addSeparator();
        constexpr int kOpenBrowserId = 100001;
        menu.addItem (kOpenBrowserId, "Open Full Preset Browser...");

        const auto target = presetMenuBtn->getScreenBounds();
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (target),
                            [safe = juce::Component::SafePointer<MrOssView> (this)] (int result)
                            {
                                if (safe == nullptr || result <= 0)
                                    return;
                                if (result == kOpenBrowserId)
                                {
                                    EffectPresetView::open (safe->studio, safe->effectId, *safe->presetMenuBtn);
                                    return;
                                }
                                safe->applyPreset (result - 1);
                            });
    }

    void MrOssView::applyPreset (int index)
    {
        if (index < 0 || index >= static_cast<int> (presets.size()))
            return;
        const auto& chosen = presets[static_cast<size_t> (index)];
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrOss);
        activePresetIndex = index;
        lastLoadedPresetIndex = index;
        abPresetIndex[static_cast<size_t> (activeAbSlot)] = index;
        presetDirty = false;
        toastTicksRemaining = 0;
        toastText.clear();
        edit ([&] (model::Effect& e)
        {
            for (size_t i = 0; i < specs.size() && i < chosen.values.size(); ++i)
            {
                if (std::string_view (specs[i].id) == "power")
                    continue;
                e.params[specs[i].id] = chosen.values[i];
            }
        }, true);
        studio.setMessage ("Loaded Mr OSS preset: " + chosen.name);
    }

    void MrOssView::stepPreset (int delta)
    {
        if (presets.empty())
            return;
        const int count = static_cast<int> (presets.size());
        const int next = activePresetIndex < 0 ? (delta > 0 ? 0 : count - 1)
                                               : ((activePresetIndex + delta) % count + count) % count;
        applyPreset (next);
    }

    void MrOssView::restoreLoadedPresetInActiveBank()
    {
        const int idx = abPresetIndex[static_cast<size_t> (activeAbSlot)];
        if (idx >= 0 && idx < static_cast<int> (presets.size()))
        {
            applyPreset (idx);
            showToast ("Restored " + truncatePresetName (presets[static_cast<size_t> (idx)].name, 26));
        }
        else if (! presets.empty())
        {
            applyPreset (0);
            showToast ("Restored 00 - Init (Default)");
        }
    }

    void MrOssView::resetToInit()
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrOss);
        activePresetIndex = 0;
        lastLoadedPresetIndex = 0;
        abPresetIndex[static_cast<size_t> (activeAbSlot)] = 0;
        presetDirty = false;
        toastTicksRemaining = 0;
        toastText.clear();
        edit ([&specs] (model::Effect& e)
        {
            e.bypassed = false;
            for (const auto& sp : specs)
                e.params[sp.id] = sp.defaultValue;
        }, true);
        studio.setMessage ("Mr OSS initialized to default settings.");
    }

    void MrOssView::askToSaveUserPreset()
    {
        auto* w = new juce::AlertWindow ("Save Mr OSS Preset",
                                         "Save current Mr OSS settings as a reusable user preset.",
                                         juce::MessageBoxIconType::NoIcon);
        juce::String defaultName = "My Mr OSS Preset";
        if (activePresetIndex >= 0 && activePresetIndex < static_cast<int> (presets.size())
            && ! presets[static_cast<size_t> (activePresetIndex)].isFactory)
        {
            defaultName = presets[static_cast<size_t> (activePresetIndex)].name;
        }
        w->addTextEditor ("name", defaultName);
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        centreWindowOnActiveMonitor (*w, this);
        w->enterModalState (true, juce::ModalCallbackFunction::create (
            [safe = juce::Component::SafePointer<MrOssView> (this), w] (int result)
            {
                if (safe == nullptr || result != 1)
                    return;
                const auto* cur = safe->effect();
                if (cur == nullptr)
                    return;
                const auto name = w->getTextEditorContents ("name").trim();
                if (name.isEmpty())
                    return;

                effectPresets::UserPreset p;
                p.type = dsp::EffectType::mrOss;
                p.name = name;
                for (const auto& sp : dsp::paramSpecs (dsp::EffectType::mrOss))
                    p.params[sp.id] = (std::string_view (sp.id) == "power") ? 1.0f : readParamValue (*cur, sp.id, sp.defaultValue);

                const auto folder = effectPresets::folderFor (safe->studio.userLibraryFolder(), dsp::EffectType::mrOss);
                const auto res = effectPresets::save (folder, p);
                safe->reloadPresets();
                if (const auto* after = safe->effect())
                    safe->syncPresetSelection (*after);
                safe->studio.setMessage (res.failed() ? res.getErrorMessage() : (juce::String ("Saved Mr OSS preset: ") + name));
                safe->repaint();
            }), true);
    }

    void MrOssView::askToDeleteUserPreset()
    {
        if (activePresetIndex < 0 || activePresetIndex >= static_cast<int> (presets.size()))
            return;
        const auto entry = presets[static_cast<size_t> (activePresetIndex)];
        if (entry.isFactory || ! entry.file.existsAsFile())
            return;

        juce::AlertWindow::showOkCancelBox (
            juce::MessageBoxIconType::QuestionIcon,
            "Delete User Preset",
            juce::String ("Delete \"") + entry.name + "\"? Factory presets are never affected.",
            "Delete", "Cancel", this,
            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrOssView> (this), entry] (int ok)
            {
                if (ok != 1 || safe == nullptr)
                    return;
                const bool gone = entry.file.moveToTrash() || entry.file.deleteFile();
                safe->activePresetIndex = -1;
                safe->reloadPresets();
                if (const auto* cur = safe->effect())
                    safe->syncPresetSelection (*cur);
                safe->studio.setMessage (juce::String (gone ? "Deleted user preset: " : "Could not delete preset: ") + entry.name);
                safe->repaint();
            }));
    }

    // =========================================================================================
    // Undo-Safe A/B Compare & Copy
    // =========================================================================================
    void MrOssView::captureActiveSlot (const model::Effect& e)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrOss);
        auto& dst = abSlots[static_cast<size_t> (activeAbSlot)];
        dst.clear();
        for (const auto& sp : specs)
            dst[sp.id] = readParamValue (e, sp.id, sp.defaultValue);
        abBypassed[static_cast<size_t> (activeAbSlot)] = e.bypassed;

        if (! abInitialized)
        {
            abSlots[1] = abSlots[0];
            abBypassed[1] = abBypassed[0];
            abPresetIndex[1] = abPresetIndex[0];
            abInitialized = true;
        }
    }

    void MrOssView::switchAbSlot (int targetSlot)
    {
        targetSlot = std::clamp (targetSlot, 0, 1);
        const auto* cur = effect();
        if (cur == nullptr || targetSlot == activeAbSlot)
            return;

        dismissInlineEditor (true);
        captureActiveSlot (*cur);
        activeAbSlot = targetSlot;
        activePresetIndex = abPresetIndex[static_cast<size_t> (activeAbSlot)];
        const auto snapshot = abSlots[static_cast<size_t> (activeAbSlot)];
        const bool targetByp = abBypassed[static_cast<size_t> (activeAbSlot)];
        edit ([&snapshot, targetByp] (model::Effect& e)
        {
            e.bypassed = targetByp;
            for (const auto& [k, v] : snapshot)
                e.params[k] = v;
            e.params["power"] = 1.0f;
        }, true);
    }

    void MrOssView::copyAbSlot()
    {
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        captureActiveSlot (*cur);
        const int dstSlot = 1 - activeAbSlot;
        abSlots[static_cast<size_t> (dstSlot)] = abSlots[static_cast<size_t> (activeAbSlot)];
        abBypassed[static_cast<size_t> (dstSlot)] = abBypassed[static_cast<size_t> (activeAbSlot)];
        abPresetIndex[static_cast<size_t> (dstSlot)] = abPresetIndex[static_cast<size_t> (activeAbSlot)];
        const juce::String msg = activeAbSlot == 0 ? "Copied A to B" : "Copied B to A";
        studio.setMessage ("Mr OSS: " + msg + ".");
        showToast (msg);
    }

    // =========================================================================================
    // Refresh & 30 Hz Telemetry Timer
    // =========================================================================================
    void MrOssView::projectChanged() { refresh(); }

    void MrOssView::libraryChanged()
    {
        reloadPresets();
        if (const auto* e = effect())
            syncPresetSelection (*e);
        repaint();
    }

    void MrOssView::lookAndFeelChanged()
    {
        keyBox.setColour (juce::ComboBox::textColourId, colour::text);
        keyBox.setColour (juce::ComboBox::backgroundColourId, colour::raised);
        keyBox.sendLookAndFeelChange();
        keyBox.resized();
        repaint();
    }

    void MrOssView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
        {
            juce::MessageManager::callAsync ([id = effectId] { EffectEditor::close (id); });
            return;
        }

        captureActiveSlot (*e);

        const float powerParam = readParamValue (*e, "power", 1.0f);
        bypassed = e->bypassed || (powerParam < 0.5f);
        headerActiveSwitch->setState (! bypassed);
        powerSwitch->setState (! bypassed);

        abSegment->repaint();
        copyAbBtn->repaint();

        auto setIdle = [this, e] (RotaryDialControl& k, ValuePillButton& p, const char* id, float def)
        {
            const float val = readParamValue (*e, id, def);
            if (! k.isDragging())
                k.setValue (static_cast<double> (val), false);
            p.setText (formatParamValue (id, static_cast<double> (k.getValue()), false));
        };

        setIdle (*inputKnob,   *inputPill,   "input_db",       18.0f);
        setIdle (*outputKnob,  *outputPill,  "output_db",       0.0f);
        setIdle (*ratioKnob,   *ratioPill,   "ratio",           1.0f);
        setIdle (*attackKnob,  *attackPill,  "attack_ms",       0.6f);
        setIdle (*releaseKnob, *releasePill, "release_ms",    160.0f);
        setIdle (*mixKnob,     *mixPill,     "mix_pct",         1.0f);
        setIdle (*hpfKnob,     *hpfPill,     "sc_hpf_hz",      20.0f);
        setIdle (*midFreqKnob, *midFreqPill, "sc_mid_freq_hz", 2500.0f);
        setIdle (*midGainKnob, *midGainPill, "sc_mid_gain_db",  0.0f);
        setIdle (*hfKnob,      *hfPill,      "sc_hf_db",        0.0f);

        interstageIn = readParamValue (*e, "interstage", 1.0f) >= 0.5f;
        extScOn      = readParamValue (*e, "ext_sc",     0.0f) >= 0.5f;
        oversample4x = readParamValue (*e, "oversample_4x", 0.0f) >= 0.5f;

        interstageSwitch->setState (interstageIn);
        extScSwitch->setState (extScOn);
        osSegment->repaint();
        identityBtn->setTooltip (oversample4x
            ? "Mr OSS (4x Oversampling, 16 samples APDC) - click to switch to 1x"
            : "Mr OSS (1x, 0 samples latency) - click to enable 4x polyphase oversampling");

        // External sidechain source dropdown with routing cycle validation (canRoute)
        sidechainChannel = e->sidechain;
        sidechainRouteValid = false;
        sidechainName.clear();
        const int selfCh = channel();
        keyBox.clear (juce::dontSendNotification);
        keyBox.addItem ("Internal", 1);
        const auto& mixer = studio.project().mixer;
        for (int c = 1; c < static_cast<int> (mixer.size()); ++c)
        {
            if (c == selfCh)
                continue;
            auto test = studio.project();
            if (auto* t = test.findEffect (effectId))
                t->sidechain = -1;
            const bool routable = (selfCh > 0 && test.canRoute (c, selfCh));
            const auto chName = juce::String::fromUTF8 (mixer[static_cast<size_t> (c)].name.c_str()).trim();
            const auto label = juce::String ("Ch ") + juce::String (c)
                             + (chName.isNotEmpty() ? (" " + utf8MidDot() + " " + chName) : juce::String());
            keyBox.addItem (label, c + 1);
            keyBox.setItemEnabled (c + 1, routable);
            if (c == sidechainChannel)
            {
                sidechainName = label;
                sidechainRouteValid = routable;
            }
        }
        keyBox.setSelectedId ((sidechainChannel > 0 && sidechainRouteValid) ? (sidechainChannel + 1) : 1,
                              juce::dontSendNotification);

        syncPresetSelection (*e);
        if (controlsDrawer != nullptr && controlsDrawerOpen)
            controlsDrawer->syncFromEffect (*e);
        repaint();
    }

    void MrOssView::timerCallback()
    {
        bool needsRepaint = false;

        if (toastTicksRemaining > 0)
        {
            --toastTicksRemaining;
            needsRepaint = true;
        }

        if (const int ch = channel(); ch >= 0)
        {
            auto followDial = [this, ch, &needsRepaint] (RotaryDialControl& k, ValuePillButton& p, const char* id)
            {
                if (k.isDragging())
                    return;
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, id))
                {
                    if (std::fabs (k.getValue() - static_cast<double> (*v)) > 1.0e-4)
                    {
                        k.setValue (static_cast<double> (*v), false);
                        p.setText (formatParamValue (id, static_cast<double> (*v), false));
                        needsRepaint = true;
                    }
                }
            };

            followDial (*inputKnob,   *inputPill,   "input_db");
            followDial (*outputKnob,  *outputPill,  "output_db");
            followDial (*ratioKnob,   *ratioPill,   "ratio");
            followDial (*attackKnob,  *attackPill,  "attack_ms");
            followDial (*releaseKnob, *releasePill, "release_ms");
            followDial (*mixKnob,     *mixPill,     "mix_pct");
            followDial (*hpfKnob,     *hpfPill,     "sc_hpf_hz");
            followDial (*midFreqKnob, *midFreqPill, "sc_mid_freq_hz");
            followDial (*midGainKnob, *midGainPill, "sc_mid_gain_db");
            followDial (*hfKnob,      *hfPill,      "sc_hf_db");

            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "interstage"))
            {
                const bool on = (*v >= 0.5f);
                if (on != interstageIn)
                {
                    interstageIn = on;
                    interstageSwitch->setState (on);
                    needsRepaint = true;
                }
            }

            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "ext_sc"))
            {
                const bool on = (*v >= 0.5f);
                if (on != extScOn)
                {
                    extScOn = on;
                    extScSwitch->setState (on);
                    needsRepaint = true;
                }
            }

            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "oversample_4x"))
            {
                const bool on = (*v >= 0.5f);
                if (on != oversample4x)
                {
                    oversample4x = on;
                    osSegment->repaint();
                    needsRepaint = true;
                }
            }

            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "power"))
            {
                const auto* e = effect();
                const bool effByp = (e != nullptr && e->bypassed) || (*v < 0.5f);
                if (effByp != bypassed)
                {
                    bypassed = effByp;
                    headerActiveSwitch->setState (! bypassed);
                    powerSwitch->setState (! bypassed);
                    needsRepaint = true;
                }
            }
        }

        // Poll 30 Hz lock-free telemetry from live DSP instance
        float targetGr = 0.0f;
        float targetHf = 0.0f;
        if (! bypassed)
        {
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                const auto nextTel = dsp::mrOss::readTelemetry (*fx);
                if (nextTel.extScActive != telemetry.extScActive
                    || nextTel.interstageIn != telemetry.interstageIn
                    || nextTel.oversample4x != telemetry.oversample4x)
                {
                    needsRepaint = true;
                }
                telemetry = nextTel;
                targetGr = std::clamp (telemetry.gainReductionDb, -20.0f, 0.0f);
                targetHf = std::clamp (telemetry.hfReductionDb, -16.0f, 0.0f);
            }
        }
        else
        {
            telemetry.gainReductionDb = 0.0f;
            telemetry.hfReductionDb = 0.0f;
            telemetry.extScActive = false;
        }

        auto smoothVu = [] (float cur, float target) noexcept -> float
        {
            const float coeff = target < cur ? 0.58f : 0.19f;
            float next = cur + (target - cur) * coeff;
            if (std::fabs (next) < 0.02f && target == 0.0f)
                next = 0.0f;
            return next;
        };

        const float nextGr = smoothVu (meterGrDb, targetGr);
        const float nextHf = smoothVu (meterHfDb, targetHf);
        if (std::fabs (nextGr - meterGrDb) > 0.008f || std::fabs (nextHf - meterHfDb) > 0.02f)
        {
            meterGrDb = nextGr;
            meterHfDb = nextHf;
            needsRepaint = true;
        }

        if (needsRepaint)
            repaint();
    }

    // =========================================================================================
    // Scale Context Menu, Help & Keyboard
    // =========================================================================================
    void MrOssView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        const int curPct = juce::roundToInt (cur * 100.0f);
        const int defPct = juce::roundToInt (loadDefaultScale() * 100.0f);

        menu.addSectionHeader (juce::String ("Mr OSS Size (") + juce::String (curPct) + "%)");
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set Current Size as Default");
        menu.addItem (1002, "Reset Default Size to 100%", defPct != 100);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrOssView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                {
                                    MrOssView::saveDefaultScale (safe->currentScale());
                                    safe->showToast (juce::String ("Default Size Saved (")
                                                     + juce::String (juce::roundToInt (safe->currentScale() * 100.0f)) + "%)");
                                }
                                else if (result == 1002)
                                {
                                    MrOssView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrOssView::defaultScale);
                                    safe->showToast ("Default Size Reset to 100%");
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                {
                                    safe->onScaleRequested (static_cast<float> (result) * 0.01f);
                                }
                            });
    }

    void MrOssView::openHelpGuideIfAvailable()
    {
        if (guides::find ("mr-oss") == nullptr)
            return;
        studio.setMessage ("Mr OSS guide opened.");
    }

    void MrOssView::mouseDown (const juce::MouseEvent& e)
    {
        dismissInlineEditor (true);
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    bool MrOssView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey)
        {
            if (inlineEditor != nullptr)
            {
                dismissInlineEditor (false);
                return true;
            }
            if (controlsDrawerOpen)
            {
                setControlsDrawerOpen (false);
                return true;
            }
        }
        return false;
    }

    // =========================================================================================
    // Value Formatting (Preserving Signed Physical Values & 0-100 Input/Output Markings)
    // =========================================================================================
    juce::String MrOssView::formatParamValue (const char* paramId, double val, bool verbose) const
    {
        const std::string_view id (paramId);
        if (id == "input_db")
        {
            const int dial = std::clamp (juce::roundToInt (val / 60.0 * 100.0), 0, 100);
            if (verbose)
                return juce::String (val, 1) + " dB (Dial " + juce::String (dial) + ")";
            return juce::String (val, 1) + " dB (" + juce::String (dial) + ")";
        }
        if (id == "output_db")
        {
            const int dial = std::clamp (juce::roundToInt ((val + 30.0) / 60.0 * 100.0), 0, 100);
            juce::String dbStr;
            if (std::fabs (val) < 0.05)
                dbStr = "0.0 dB";
            else if (val > 0.0)
                dbStr = "+" + juce::String (val, 1) + " dB";
            else
                dbStr = utf8Minus() + juce::String (std::fabs (val), 1) + " dB";
            if (verbose)
                return dbStr + " (Dial " + juce::String (dial) + ")";
            return dbStr + " (" + juce::String (dial) + ")";
        }
        if (id == "ratio")
        {
            constexpr std::array<const char*, 4> labels { "2:1", "4:1", "8:1", "12:1" };
            const int idx = std::clamp (juce::roundToInt (val), 0, 3);
            return labels[static_cast<size_t> (idx)];
        }
        if (id == "attack_ms")
            return juce::String (val, 2) + " ms";
        if (id == "release_ms")
            return juce::String (juce::roundToInt (val)) + " ms";
        if (id == "mix_pct")
        {
            const int pct = std::clamp (juce::roundToInt (val * 100.0), 0, 100);
            return juce::String (pct) + "%";
        }
        if (id == "sc_hpf_hz")
            return val <= 20.5 ? juce::String ("Off") : (juce::String (juce::roundToInt (val)) + " Hz");
        if (id == "sc_mid_freq_hz")
            return val >= 1000.0 ? (juce::String (val / 1000.0, val >= 9950.0 ? 1 : 2) + " kHz")
                                 : (juce::String (juce::roundToInt (val)) + " Hz");
        if (id == "sc_mid_gain_db")
        {
            if (std::fabs (val) < 0.05)
                return "0.0 dB";
            return val > 0.0 ? ("+" + juce::String (val, 1) + " dB")
                             : (utf8Minus() + juce::String (std::fabs (val), 1) + " dB");
        }
        if (id == "sc_hf_db")
            return val >= -0.05 ? juce::String ("Flat")
                                : (utf8Minus() + juce::String (std::fabs (val), 1) + " dB");
        return juce::String (val, 2);
    }

    // =========================================================================================
    // Layout (Exact 840 x 430 Native Client Geometry from SVG Frame 01)
    // =========================================================================================
    void MrOssView::resized()
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        // Header (y: 0..52)
        identityBtn->setBounds        (scaledRect (ox, oy, s,  11.0f,  8.0f, 192.0f, 36.0f));
        prevPresetBtn->setBounds      (scaledRect (ox, oy, s, 209.0f, 10.0f,  32.0f, 32.0f));
        presetMenuBtn->setBounds      (scaledRect (ox, oy, s, 241.0f, 10.0f, 212.0f, 32.0f));
        nextPresetBtn->setBounds      (scaledRect (ox, oy, s, 453.0f, 10.0f,  32.0f, 32.0f));
        restorePresetBtn->setBounds   (scaledRect (ox, oy, s, 491.0f, 10.0f,  33.0f, 32.0f));
        abSegment->setBounds          (scaledRect (ox, oy, s, 545.0f, 10.0f,  70.0f, 32.0f));
        copyAbBtn->setBounds          (scaledRect (ox, oy, s, 621.0f, 10.0f,  64.0f, 32.0f));
        headerActiveSwitch->setBounds (scaledRect (ox, oy, s, 782.0f, 15.0f,  44.0f, 23.0f));

        // Amplifier Panel (x=12, y=62, w=816, h=162)
        inputKnob->setBounds   (centredBox (ox, oy, s,  86.0f, 142.0f, 82.0f, 82.0f));
        ratioKnob->setBounds   (centredBox (ox, oy, s, 198.0f, 142.0f, 64.0f, 64.0f));
        attackKnob->setBounds  (centredBox (ox, oy, s, 529.0f, 142.0f, 62.0f, 62.0f));
        releaseKnob->setBounds (centredBox (ox, oy, s, 629.0f, 142.0f, 62.0f, 62.0f));
        outputKnob->setBounds  (centredBox (ox, oy, s, 751.0f, 142.0f, 82.0f, 82.0f));

        inputPill->setBounds   (centredBox (ox, oy, s,  86.0f, 205.0f, 111.0f, 21.0f));
        ratioPill->setBounds   (centredBox (ox, oy, s, 198.0f, 205.0f,  75.0f, 21.0f));
        attackPill->setBounds  (centredBox (ox, oy, s, 529.0f, 205.0f,  80.0f, 21.0f));
        releasePill->setBounds (centredBox (ox, oy, s, 629.0f, 205.0f,  80.0f, 21.0f));
        outputPill->setBounds  (centredBox (ox, oy, s, 751.0f, 205.0f, 112.0f, 21.0f));

        // Detector Panel (x=12, y=234, w=503, h=148)
        extScSwitch->setBounds (scaledRect (ox, oy, s, 168.0f, 244.0f,  36.0f, 20.0f));
        keyBox.setBounds       (scaledRect (ox, oy, s, 349.0f, 241.0f, 155.0f, 27.0f));
        keyBox.getProperties().set ("msScale", static_cast<double> (s));

        hpfKnob->setBounds     (centredBox (ox, oy, s,  78.0f, 321.0f, 56.0f, 56.0f));
        midFreqKnob->setBounds (centredBox (ox, oy, s, 201.0f, 321.0f, 56.0f, 56.0f));
        midGainKnob->setBounds (centredBox (ox, oy, s, 325.0f, 321.0f, 56.0f, 56.0f));
        hfKnob->setBounds      (centredBox (ox, oy, s, 449.0f, 321.0f, 56.0f, 56.0f));

        hpfPill->setBounds     (centredBox (ox, oy, s,  78.0f, 365.0f, 87.0f, 21.0f));
        midFreqPill->setBounds (centredBox (ox, oy, s, 201.0f, 365.0f, 87.0f, 21.0f));
        midGainPill->setBounds (centredBox (ox, oy, s, 325.0f, 365.0f, 87.0f, 21.0f));
        hfPill->setBounds      (centredBox (ox, oy, s, 449.0f, 365.0f, 87.0f, 21.0f));

        // Signal Panel (x=525, y=234, w=303, h=148)
        powerSwitch->setBounds      (scaledRect (ox, oy, s, 661.0f, 244.0f,  36.0f, 20.0f));
        interstageSwitch->setBounds (scaledRect (ox, oy, s, 661.0f, 280.0f,  36.0f, 20.0f));
        osSegment->setBounds        (scaledRect (ox, oy, s, 537.0f, 338.0f, 159.0f, 33.0f));
        mixKnob->setBounds          (centredBox (ox, oy, s, 766.0f, 305.0f,  68.0f, 68.0f));
        mixPill->setBounds          (centredBox (ox, oy, s, 766.0f, 365.0f,  80.0f, 21.0f));

        // Footer (y: 390..430)
        controlsBtn->setBounds (scaledRect (ox, oy, s,  13.0f, 396.0f, 102.0f, 28.0f));
        initBtn->setBounds     (scaledRect (ox, oy, s, 127.0f, 396.0f,  36.0f, 28.0f));
        saveBtn->setBounds     (scaledRect (ox, oy, s, 166.0f, 396.0f,  56.0f, 28.0f));
        deleteBtn->setBounds   (scaledRect (ox, oy, s, 224.0f, 396.0f,  50.0f, 28.0f));
        if (helpGuideAvailable)
            helpBtn->setBounds (scaledRect (ox, oy, s, 288.0f, 396.0f,  58.0f, 28.0f));

        sizeMenuBtn->setLabel (juce::String (juce::roundToInt (s * 100.0f)) + "%");
        sizeMenuBtn->setBounds (scaledRect (ox, oy, s, 698.0f, 396.0f,  84.0f, 28.0f));

        const int grip = std::max (16, juce::roundToInt (22.0f * s));
        resizeHandle->setBounds (getWidth() - grip - juce::roundToInt (4.0f * s),
                                 getHeight() - grip - juce::roundToInt (6.0f * s), grip, grip);

        if (controlsDrawer != nullptr)
            controlsDrawer->setBounds (scaledRect (ox, oy, s, 12.0f, 62.0f, 440.0f, 320.0f));
    }

    // =========================================================================================
    // Pure Vector v5.1 Painting
    // =========================================================================================
    void MrOssView::paintHeader (juce::Graphics& g, float ox, float oy, float s) const
    {
        const auto bar = scaledRectF (ox, oy, s, 0.0f, 0.0f, static_cast<float> (baseWidth), 52.0f);
        g.setColour (colour::panel);
        g.fillRect (bar);

        g.setColour (sectionHairline());
        g.drawHorizontalLine (juce::roundToInt (bar.getBottom()), bar.getX(), bar.getRight());

        // Unified preset container shell (x=209, y=10, w=276, h=32)
        const auto presetShell = scaledRectF (ox, oy, s, 209.0f, 10.0f, 276.0f, 32.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (presetShell, 7.0f * s);
        g.setColour (strokeLine());
        g.drawRoundedRectangle (presetShell.reduced (0.5f), 7.0f * s, std::max (0.85f, 1.0f * s));

        // Preset internal dividers
        g.setColour (sectionHairline());
        g.drawVerticalLine (juce::roundToInt (ox + 241.0f * s), oy + 15.0f * s, oy + 37.0f * s);
        g.drawVerticalLine (juce::roundToInt (ox + 453.0f * s), oy + 15.0f * s, oy + 37.0f * s);

        // Header section hairlines
        g.drawVerticalLine (juce::roundToInt (ox + 534.0f * s), oy + 13.0f * s, oy + 39.0f * s);
        g.drawVerticalLine (juce::roundToInt (ox + 698.0f * s), oy + 13.0f * s, oy + 39.0f * s);

        // Active / Bypassed label right-aligned beside header switch
        g.setColour (bypassed ? colour::textDim : colour::text);
        g.setFont (font (std::max (8.5f, 12.2f * s), Weight::semibold));
        g.drawFittedText (bypassed ? "Bypassed" : "Active",
                          scaledRect (ox, oy, s, 704.0f, 10.0f, 70.0f, 32.0f),
                          juce::Justification::centredRight, 1, 0.85f);
    }

    void MrOssView::paintPanels (juce::Graphics& g, float ox, float oy, float s) const
    {
        const float rad = 10.0f * s;
        const float sw = std::max (0.85f, 1.0f * s);

        auto drawCard = [&] (float x, float y, float w, float h)
        {
            const auto r = scaledRectF (ox, oy, s, x, y, w, h);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, rad);
            g.setColour (sectionHairline());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, sw);
        };

        // 1. Amplifier panel
        drawCard (12.0f,  62.0f, 816.0f, 162.0f);
        // 2. Detector panel
        drawCard (12.0f, 234.0f, 503.0f, 148.0f);
        // 3. Signal panel
        drawCard (525.0f, 234.0f, 303.0f, 148.0f);
    }

    void MrOssView::paintAnalogVuMeter (juce::Graphics& g, juce::Rectangle<float> bezel, float s) const
    {
        const bool hc = isHighContrastLook();
        const bool lit = ! bypassed && ! hc;
        const float corner = 8.0f * s;

        // Outer meter housing
        g.setColour (fieldSurface());
        g.fillRoundedRectangle (bezel, corner);
        g.setColour (strokeLine());
        g.drawRoundedRectangle (bezel.reduced (0.5f), corner, std::max (0.9f, 1.15f * s));

        // Inner dial glass window
        const auto glass = juce::Rectangle<float> (bezel.getX() + 4.7f * s, bezel.getY() + 4.7f * s,
                                                   bezel.getWidth() - 9.4f * s, bezel.getHeight() - 35.5f * s);
        const float glassCorner = 5.0f * s;

        juce::Path winPath;
        winPath.addRoundedRectangle (glass, glassCorner);

        // Token-derived colors (ZERO hardcoded hex literals)
        const juce::Colour paperCenter = colour::pianoWhite.brighter (0.28f).interpolatedWith (colour::meterMid, 0.16f);
        const juce::Colour paperMid    = colour::pianoWhite.brighter (0.14f).interpolatedWith (colour::meterMid, 0.30f);
        const juce::Colour paperEdge   = colour::pianoWhite.interpolatedWith (colour::warning, 0.34f);
        const juce::Colour paperInk    = colour::pianoBlack.interpolatedWith (colour::warning.darker (0.78f), 0.18f);
        const juce::Colour paperHot    = colour::danger.darker (0.24f);

        const juce::Colour inkDark = lit ? paperInk : (bypassed ? colour::textDim : colour::text);
        const juce::Colour inkHot  = lit ? paperHot : (hc && ! bypassed ? colour::accent : colour::textDim);

        {
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (winPath);

            if (lit)
            {
                juce::ColourGradient paperGrad (paperCenter, glass.getCentreX(), glass.getY() + glass.getHeight() * 0.25f,
                                                paperEdge,   glass.getX(), glass.getBottom(), true);
                paperGrad.addColour (0.55, paperMid);
                g.setGradientFill (paperGrad);
                g.fillRect (glass);
            }
            else
            {
                g.setColour (bypassed ? colour::raised : fieldSurface());
                g.fillRect (glass);
            }

            // Elliptical analog moving-coil arc geometry matching SVG Frame 01/02/03/04
            const auto pivot = juce::Point<float> (glass.getCentreX(), glass.getBottom());
            const float ry = glass.getHeight() * 0.772f;
            const float rx = ry * 1.57f;

            constexpr float kAngMinDeg   = -34.38f;
            constexpr float kAngZeroDeg  =  20.63f;
            constexpr float kAngPlus3Deg =  34.38f;

            auto dbToDeg = [] (float db) noexcept -> float
            {
                return kAngMinDeg + vuNormForGrDb (db) * (kAngZeroDeg - kAngMinDeg);
            };
            auto gaugePt = [&] (float rScale, float deg) noexcept -> juce::Point<float>
            {
                const float rad = deg * kDegToRad;
                return { pivot.x + rx * rScale * std::sin (rad), pivot.y - ry * rScale * std::cos (rad) };
            };

            // Main -20..0 black/white arc, 0..+3 crimson/accent arc, and fine lower sub-arc
            drawEllipticalArc (g, pivot, rx, ry, kAngMinDeg, kAngZeroDeg, inkDark, std::max (1.0f, 1.35f * s), 48);
            drawEllipticalArc (g, pivot, rx, ry, kAngZeroDeg, kAngPlus3Deg, inkHot, std::max (1.6f, 2.5f * s), 16);
            drawEllipticalArc (g, pivot, rx * 0.952f, ry * 0.952f, kAngMinDeg, kAngPlus3Deg,
                               inkDark.withAlpha (0.45f), std::max (0.55f, 0.70f * s), 48);

            // Ticks & numerals (-20..+3)
            g.setFont (font (std::max (6.2f, 8.8f * s), Weight::semibold));
            for (int n = -20; n <= 3; ++n)
            {
                if (n < -10 && (n % 2 != 0))
                    continue;
                const bool major = (n == -20 || n == -10 || n == -7 || n == -5 || n == -3
                                    || n == -2 || n == -1 || n == 0 || n == 3);
                const float deg = n > 0 ? (kAngZeroDeg + static_cast<float> (n) * (kAngPlus3Deg - kAngZeroDeg) / 3.0f)
                                        : dbToDeg (static_cast<float> (n));
                const auto col = n > 0 ? inkHot : inkDark;
                const auto p1 = gaugePt (0.976f, deg);
                const auto p2 = gaugePt (major ? 1.048f : 1.016f, deg);
                g.setColour (col);
                g.drawLine ({ p1, p2 }, std::max (0.75f, (major ? 1.2f : 0.85f) * s));

                if (major && s >= 0.60f)
                {
                    const auto lp = gaugePt (1.135f, deg);
                    const juce::String txt = (n == 3) ? "+3" : juce::String (n);
                    g.drawFittedText (txt,
                                      juce::Rectangle<float> (24.0f * s, 11.0f * s).withCentre (lp).toNearestInt(),
                                      juce::Justification::centred, 1, 0.85f);
                }
            }

            // Center "MR OSS" & "GAIN REDUCTION"
            g.setColour (inkHot);
            g.setFont (font (std::max (8.5f, 12.8f * s), Weight::semibold));
            g.drawText ("MR OSS",
                        juce::Rectangle<float> (glass.getX(), glass.getY() + glass.getHeight() * 0.45f,
                                                glass.getWidth(), 16.0f * s).toNearestInt(),
                        juce::Justification::centred, false);

            g.setColour (inkDark.withAlpha (0.90f));
            g.setFont (font (std::max (6.2f, 8.6f * s), Weight::semibold));
            g.drawText ("GAIN REDUCTION",
                        juce::Rectangle<float> (glass.getX(), glass.getY() + glass.getHeight() * 0.62f,
                                                glass.getWidth(), 13.0f * s).toNearestInt(),
                        juce::Justification::centred, false);

            // Moving needle + subtle shadow
            const float needleDeg = dbToDeg (bypassed ? 0.0f : meterGrDb);
            const auto nBase = gaugePt (0.06f, needleDeg);
            const auto nTip  = gaugePt (1.024f, needleDeg);
            g.setColour (colour::canvas.withAlpha (0.22f));
            g.drawLine (nBase.x + 1.2f * s, nBase.y + 1.0f * s, nTip.x + 1.2f * s, nTip.y + 1.0f * s, std::max (1.2f, 1.7f * s));
            g.setColour (inkDark);
            g.drawLine ({ nBase, nTip }, std::max (1.05f, 1.4f * s));

            // Semi-circular pivot cap
            const float hubW = 31.0f * s;
            const float hubH = 22.0f * s;
            g.setColour (inkDark);
            g.fillEllipse (pivot.x - hubW * 0.5f, pivot.y - hubH * 0.52f, hubW, hubH);
        }

        // Glass inner rim
        g.setColour (dialShadeColour());
        g.drawRoundedRectangle (glass, glassCorner, std::max (0.85f, 1.0f * s));

        // Live numeric GR (+ separate HF attenuation only when active) inside bottom of meter bezel
        const auto readoutRect = juce::Rectangle<float> (bezel.getX() + 4.0f * s, glass.getBottom() + 2.0f * s,
                                                         bezel.getWidth() - 8.0f * s, bezel.getBottom() - glass.getBottom() - 3.0f * s);
        g.setColour (bypassed ? colour::textDim : readableAccent (colour::accent));
        g.setFont (monoFont (std::max (7.5f, 10.9f * s)));
        g.drawFittedText (meterReadoutText(), readoutRect.toNearestInt(), juce::Justification::centred, 1, 0.78f);
    }

    void MrOssView::paintDialScalesAndLabels (juce::Graphics& g, float ox, float oy, float s) const
    {
        const float z = 0.78f * s;
        const auto majorCol = colour::textDim;
        const auto minorCol = colour::panel.interpolatedWith (colour::text, 0.34f);

        auto drawTicks = [&] (float cx, float cy, float arcR, int count, bool draw0To100)
        {
            const juce::Point<float> ctr { ox + cx * s, oy + cy * s };
            const float r = arcR * s;
            g.setFont (monoFont (std::max (6.2f, 9.4f * s)));
            for (int k = 0; k <= count; ++k)
            {
                const float frac = static_cast<float> (k) / static_cast<float> (count);
                const float ang = kStartRad + frac * (kEndRad - kStartRad);
                const bool major = (k % 4 == 0);
                const float rIn  = r + 4.0f * z;
                const float rOut = r + (major ? 9.0f : 6.0f) * z;
                g.setColour (major ? majorCol : minorCol);
                g.drawLine ({ ctr.getPointOnCircumference (rIn, ang), ctr.getPointOnCircumference (rOut, ang) },
                            std::max (0.65f, (major ? 1.25f : 0.90f) * s));

                if (draw0To100 && major && s >= 0.62f)
                {
                    const int dialNum = (k * 100) / count;
                    const auto np = ctr.getPointOnCircumference (r + 19.5f * z, ang);
                    g.setColour (colour::textDim);
                    g.drawFittedText (juce::String (dialNum),
                                      juce::Rectangle<float> (22.0f * s, 11.0f * s).withCentre (np).toNearestInt(),
                                      juce::Justification::centred, 1, 0.85f);
                }
            }
        };

        // Amplifier knob titles (y=72..87)
        g.setColour (colour::text);
        g.setFont (font (std::max (8.2f, 11.7f * s), Weight::semibold));
        g.drawFittedText ("Input",   scaledRect (ox, oy, s,  40.0f, 71.0f, 92.0f, 16.0f), juce::Justification::centred, 1);
        g.drawFittedText ("Ratio",   scaledRect (ox, oy, s, 162.0f, 71.0f, 72.0f, 16.0f), juce::Justification::centred, 1);
        g.drawFittedText ("Attack",  scaledRect (ox, oy, s, 490.0f, 71.0f, 78.0f, 16.0f), juce::Justification::centred, 1);
        g.drawFittedText ("Release", scaledRect (ox, oy, s, 590.0f, 71.0f, 78.0f, 16.0f), juce::Justification::centred, 1);
        g.drawFittedText ("Output",  scaledRect (ox, oy, s, 705.0f, 71.0f, 92.0f, 16.0f), juce::Justification::centred, 1);

        // Input & Output 0-100 scales
        drawTicks ( 86.0f, 142.0f, 35.0f, 40, true);
        drawTicks (751.0f, 142.0f, 35.0f, 40, true);

        // Ratio 4 stepped detent dots & numerals (2, 4, 8, 12)
        {
            const juce::Point<float> ctr { ox + 198.0f * s, oy + 142.0f * s };
            const float r = 26.0f * s;
            const int activeStep = std::clamp (juce::roundToInt (ratioKnob->getValue()), 0, 3);
            const auto ac = mainAccentColour();
            constexpr std::array<const char*, 4> nums { "2", "4", "8", "12" };
            g.setFont (font (std::max (7.2f, 10.4f * s), Weight::semibold));
            for (int k = 0; k < 4; ++k)
            {
                const float frac = static_cast<float> (k) / 3.0f;
                const float ang = kStartRad + frac * (kEndRad - kStartRad);
                const bool active = (k == activeStep);
                const auto dp = ctr.getPointOnCircumference (r + 6.0f * z, ang);
                const float dr = std::max (1.4f, 2.1f * z);
                g.setColour (active ? ac : colour::textDim);
                g.fillEllipse (dp.x - dr, dp.y - dr, dr * 2.0f, dr * 2.0f);

                const auto lp = ctr.getPointOnCircumference (r + 18.5f * z, ang);
                g.setColour (active ? readableAccent (ac) : colour::textDim);
                g.drawFittedText (nums[static_cast<size_t> (k)],
                                  juce::Rectangle<float> (20.0f * s, 12.0f * s).withCentre (lp).toNearestInt(),
                                  juce::Justification::centred, 1);
            }
        }

        // Attack & Release ticks + Fast / Slow endpoints
        drawTicks (529.0f, 142.0f, 25.0f, 32, false);
        drawTicks (629.0f, 142.0f, 25.0f, 32, false);
        if (s >= 0.62f)
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::max (6.8f, 10.2f * s), Weight::regular));
            g.drawFittedText ("Fast", scaledRect (ox, oy, s, 488.0f, 175.0f, 36.0f, 14.0f), juce::Justification::centred, 1);
            g.drawFittedText ("Slow", scaledRect (ox, oy, s, 534.0f, 175.0f, 36.0f, 14.0f), juce::Justification::centred, 1);
            g.drawFittedText ("Fast", scaledRect (ox, oy, s, 588.0f, 175.0f, 36.0f, 14.0f), juce::Justification::centred, 1);
            g.drawFittedText ("Slow", scaledRect (ox, oy, s, 634.0f, 175.0f, 36.0f, 14.0f), juce::Justification::centred, 1);
        }

        // Detector dial titles & ticks
        g.setColour (colour::text);
        g.setFont (font (std::max (8.0f, 11.6f * s), Weight::semibold));
        g.drawFittedText ("HPF",       scaledRect (ox, oy, s,  34.0f, 273.0f, 88.0f, 16.0f), juce::Justification::centred, 1);
        g.drawFittedText ("Mid Freq",  scaledRect (ox, oy, s, 157.0f, 273.0f, 88.0f, 16.0f), juce::Justification::centred, 1);
        g.drawFittedText ("Mid Gain",  scaledRect (ox, oy, s, 281.0f, 273.0f, 88.0f, 16.0f), juce::Justification::centred, 1);
        g.drawFittedText ("HF / Flat", scaledRect (ox, oy, s, 405.0f, 273.0f, 88.0f, 16.0f), juce::Justification::centred, 1);

        drawTicks ( 78.0f, 321.0f, 22.0f, 32, false);
        drawTicks (201.0f, 321.0f, 22.0f, 32, false);
        drawTicks (325.0f, 321.0f, 22.0f, 32, false);
        drawTicks (449.0f, 321.0f, 22.0f, 32, false);

        // Mix title, ticks & Dry / Wet labels
        g.setColour (colour::text);
        g.setFont (font (std::max (8.2f, 11.7f * s), Weight::semibold));
        g.drawFittedText ("Mix", scaledRect (ox, oy, s, 728.0f, 248.0f, 76.0f, 16.0f), juce::Justification::centred, 1);
        drawTicks (766.0f, 305.0f, 28.0f, 32, false);
        if (s >= 0.62f)
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::max (6.8f, 10.4f * s), Weight::regular));
            g.drawFittedText ("Dry", scaledRect (ox, oy, s, 722.0f, 337.0f, 36.0f, 14.0f), juce::Justification::centred, 1);
            g.drawFittedText ("Wet", scaledRect (ox, oy, s, 774.0f, 337.0f, 36.0f, 14.0f), juce::Justification::centred, 1);
        }
    }

    void MrOssView::paintDetectorAndSignalLabels (juce::Graphics& g, float ox, float oy, float s) const
    {
        const auto detCol = detectorAccentColour();
        const bool missingKey = extScOn && ! hasValidSidechainKey();

        // Detector badge + title
        const auto detBadge = scaledRectF (ox, oy, s, 20.0f, 242.0f, 24.0f, 24.0f);
        g.setColour (colour::panel.interpolatedWith (detCol, 0.10f));
        g.fillRoundedRectangle (detBadge, 7.0f * s);
        g.setColour (colour::panel.interpolatedWith (detCol, 0.34f));
        g.drawRoundedRectangle (detBadge, 7.0f * s, std::max (0.85f, 1.0f * s));
        drawHeartbeatGlyph (g, detBadge.reduced (4.0f * s), readableAccent (detCol), std::max (1.15f, 1.5f * s));

        g.setColour (colour::text);
        g.setFont (font (std::max (8.5f, 12.8f * s), Weight::semibold));
        g.drawFittedText ("Detector", scaledRect (ox, oy, s, 50.0f, 242.0f, 66.0f, 24.0f), juce::Justification::centredLeft, 1);

        g.setFont (font (std::max (7.5f, 10.8f * s), Weight::semibold));
        g.drawFittedText ("EXT-SC", scaledRect (ox, oy, s, 120.0f, 242.0f, 46.0f, 24.0f), juce::Justification::centredLeft, 1);

        // Live sidechain key status dot & label
        const float dotR = std::max (2.2f, 3.0f * s);
        const auto dotCol = ! extScOn ? colour::textDim
                                      : (hasValidSidechainKey() ? colour::success : colour::warning);
        g.setColour (dotCol);
        g.fillEllipse (ox + 217.0f * s - dotR, oy + 254.0f * s - dotR, dotR * 2.0f, dotR * 2.0f);

        g.setColour (missingKey ? readableAccent (colour::warning) : colour::textDim);
        g.setFont (font (std::max (7.2f, 10.6f * s), Weight::semibold));
        g.drawFittedText (detectorStatusText(), scaledRect (ox, oy, s, 224.0f, 242.0f, 122.0f, 24.0f),
                          juce::Justification::centredLeft, 1, 0.78f);

        // Warning highlight border around keyBox when EXT-SC is active with no routed source
        if (missingKey)
        {
            const auto kb = keyBox.getBounds().toFloat().expanded (0.5f);
            g.setColour (colour::warning);
            g.drawRoundedRectangle (kb, 6.0f * s, std::max (1.1f, 1.35f * s));
        }

        // Signal panel vertical divider & horizontal row hairlines
        g.setColour (sectionHairline());
        g.drawVerticalLine (juce::roundToInt (ox + 709.0f * s), oy + 247.0f * s, oy + 369.0f * s);
        g.drawHorizontalLine (juce::roundToInt (oy + 272.0f * s), ox + 537.0f * s, ox + 696.0f * s);
        g.drawHorizontalLine (juce::roundToInt (oy + 308.0f * s), ox + 537.0f * s, ox + 696.0f * s);

        // Power row
        const auto ac = mainAccentColour();
        tabler::draw (g, tabler::Icon::power, scaledRectF (ox, oy, s, 538.0f, 246.0f, 15.0f, 15.0f),
                      ! bypassed ? readableAccent (ac) : colour::textDim, std::max (1.15f, 1.55f * s));
        g.setColour (colour::text);
        g.setFont (font (std::max (8.0f, 11.4f * s), Weight::semibold));
        g.drawFittedText ("Power", scaledRect (ox, oy, s, 560.0f, 242.0f, 66.0f, 24.0f), juce::Justification::centredLeft, 1);
        g.setColour (colour::textDim);
        g.drawFittedText (bypassed ? "Off" : "On", scaledRect (ox, oy, s, 620.0f, 242.0f, 34.0f, 24.0f), juce::Justification::centredRight, 1);

        // Interstage row
        drawWaveSineGlyph (g, scaledRectF (ox, oy, s, 538.0f, 282.0f, 15.0f, 15.0f),
                           (interstageIn && ! bypassed) ? readableAccent (ac) : colour::textDim, std::max (1.15f, 1.55f * s));
        g.setColour (colour::text);
        g.drawFittedText ("Interstage", scaledRect (ox, oy, s, 560.0f, 278.0f, 70.0f, 24.0f), juce::Justification::centredLeft, 1);
        g.setColour (colour::textDim);
        g.drawFittedText (interstageIn ? "In" : "Out", scaledRect (ox, oy, s, 624.0f, 278.0f, 30.0f, 24.0f), juce::Justification::centredRight, 1);

        // Oversampling label + exact latency readout
        g.setColour (colour::text);
        g.setFont (font (std::max (8.0f, 11.4f * s), Weight::semibold));
        g.drawFittedText ("Oversampling", scaledRect (ox, oy, s, 538.0f, 314.0f, 96.0f, 18.0f), juce::Justification::centredLeft, 1);
        g.setColour (colour::textDim);
        g.setFont (monoFont (std::max (7.5f, 10.4f * s)));
        g.drawFittedText (oversample4x ? "16 smp" : "0 smp",
                          scaledRect (ox, oy, s, 636.0f, 314.0f, 60.0f, 18.0f), juce::Justification::centredRight, 1);
    }

    void MrOssView::paintFooter (juce::Graphics& g, float ox, float oy, float s) const
    {
        g.setColour (sectionHairline());
        g.drawHorizontalLine (juce::roundToInt (oy + 390.0f * s), ox, ox + static_cast<float> (baseWidth) * s);

        // Vertical separators
        g.drawVerticalLine (juce::roundToInt (ox + 121.0f * s), oy + 399.0f * s, oy + 421.0f * s);
        g.drawVerticalLine (juce::roundToInt (ox + 280.0f * s), oy + 399.0f * s, oy + 421.0f * s);
        g.drawVerticalLine (juce::roundToInt (ox + 688.0f * s), oy + 399.0f * s, oy + 421.0f * s);

        // Real track context (shifted neatly if optional Help button is absent)
        const float ctxX = helpGuideAvailable ? 356.0f : 292.0f;
        tabler::draw (g, tabler::Icon::waveform, scaledRectF (ox, oy, s, ctxX, 403.0f, 14.0f, 14.0f),
                      colour::accent, std::max (1.15f, 1.55f * s));
        g.setColour (colour::textDim);
        g.setFont (font (std::max (8.0f, 11.0f * s), Weight::medium));
        g.drawFittedText (channelContextLabel(),
                          scaledRect (ox, oy, s, ctxX + 19.0f, 396.0f, 220.0f, 28.0f),
                          juce::Justification::centredLeft, 1, 0.85f);

        // Category label
        g.drawFittedText ("Dynamics", scaledRect (ox, oy, s, 600.0f, 396.0f, 76.0f, 28.0f),
                          juce::Justification::centredRight, 1);
    }

    void MrOssView::paintOverlays (juce::Graphics& g, float ox, float oy, float s) const
    {
        // Live floating drag readout tooltip
        if (showingDragTip && activeDragValue.isNotEmpty())
        {
            const juce::String text = activeDragLabel + "  " + activeDragValue
                                    + (dragFineMode ? juce::String (" [FINE]") : juce::String());
            const auto f = monoFont (std::max (8.5f, 10.2f * s));
            const float w = std::max (114.0f * s, juce::GlyphArrangement::getStringWidth (f, text) + 20.0f * s);
            const float h = 23.0f * s;
            const float tx = juce::jlimit (8.0f, static_cast<float> (getWidth()) - w - 8.0f, activeDragAnchor.x - w * 0.5f);
            const float ty = juce::jlimit (56.0f * s, static_cast<float> (getHeight()) - h - 8.0f, activeDragAnchor.y - 52.0f * s);
            const juce::Rectangle<float> tip (tx, ty, w, h);

            g.setColour (colour::panel.withAlpha (0.96f));
            g.fillRoundedRectangle (tip, 5.0f * s);
            g.setColour (dragFineMode ? colour::warning : colour::accent);
            g.drawRoundedRectangle (tip, 5.0f * s, std::max (1.0f, 1.2f * s));
            g.setColour (colour::text);
            g.setFont (f);
            g.drawText (text, tip.toNearestInt(), juce::Justification::centred, false);
        }

        // Non-blocking oversampling / scale toast (~1.8 s with fade-out)
        if (toastTicksRemaining > 0 && toastText.isNotEmpty())
        {
            const float fade = std::clamp (static_cast<float> (toastTicksRemaining) / 10.0f, 0.0f, 1.0f);
            const auto f = font (std::max (9.0f, 11.2f * s), Weight::semibold);
            const float w = std::max (188.0f * s, juce::GlyphArrangement::getStringWidth (f, toastText) + 28.0f * s);
            const float h = 28.0f * s;
            const auto box = juce::Rectangle<float> (w, h).withCentre ({ ox + 420.0f * s, oy + 229.0f * s });

            g.setColour (colour::panel.withAlpha (0.95f * fade));
            g.fillRoundedRectangle (box, 6.0f * s);
            g.setColour (colour::accent.withAlpha (0.85f * fade));
            g.drawRoundedRectangle (box, 6.0f * s, std::max (1.0f, 1.25f * s));
            g.setColour (colour::text.withAlpha (fade));
            g.setFont (f);
            g.drawText (toastText, box.toNearestInt(), juce::Justification::centred, false);
        }

        // Live scale badge while dragging bottom-right corner handle
        if (draggingScale)
        {
            const auto badge = scaledRectF (ox, oy, s, static_cast<float> (baseWidth) - 86.0f,
                                            static_cast<float> (baseHeight) - 34.0f, 56.0f, 22.0f);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (badge, 5.0f * s);
            g.setColour (colour::accent);
            g.drawRoundedRectangle (badge, 5.0f * s, 1.2f);
            g.setColour (colour::text);
            g.setFont (monoFont (std::max (8.5f, 10.0f * s)));
            g.drawText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                        badge.toNearestInt(), juce::Justification::centred, false);
        }
    }

    void MrOssView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);

        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        paintHeader (g, ox, oy, s);
        paintPanels (g, ox, oy, s);
        paintAnalogVuMeter (g, scaledRectF (ox, oy, s, 262.0f, 72.0f, 207.0f, 145.0f), s);
        paintDialScalesAndLabels (g, ox, oy, s);
        paintDetectorAndSignalLabels (g, ox, oy, s);
        paintFooter (g, ox, oy, s);
    }

    void MrOssView::paintOverChildren (juce::Graphics& g)
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;
        paintOverlays (g, ox, oy, s);
    }
}
