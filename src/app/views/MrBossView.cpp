#include "MrBossView.h"

#include "EffectEditor.h"
#include "EffectPresetView.h"
#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"

#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ms::app
{
    using namespace ui;
    namespace mb = dsp::mrBoss;

    namespace
    {
        constexpr float kPi = juce::MathConstants<float>::pi;
        constexpr float kArcHalf = 136.0f * kPi / 180.0f;
        constexpr int compactHeaderPx = 30;

        // Non-ASCII glyphs are built at run time so every narrow literal in this file stays pure ASCII.
        [[nodiscard]] juce::String dotChar()   { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00b7)); }
        [[nodiscard]] juce::String timesChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00d7)); }
        [[nodiscard]] juce::String arrowChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x2192)); }
        [[nodiscard]] juce::String minusChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x2212)); }

        constexpr std::array<const char*, 6> kTypeNames { "EDGY", "CRUNCHY", "BREAKY", "SILKY", "BASSY", "DUSTY" };
        constexpr std::array<const char*, 6> kTypeTagA  { "Upper-Mid Bite", "Punchy Mid Grit", "Dynamic Breakup", "Smooth Mid Polish", "Warm Low-Mid Weight", "Vintage Lo-Fi Mid Focus" };
        constexpr std::array<const char*, 6> kTypeTagB  { "Bright Presence", "Tight Lows", "Harmonic Push", "Airy Top", "Sub Density", "Soft Roll-Off" };

        struct TypeShape { float midF, low, mid, high, asym; };
        constexpr std::array<TypeShape, 6> kShapes {{
            { 0.66f, -0.25f, 0.85f,  0.55f, 0.35f },
            { 0.56f, -0.10f, 0.95f,  0.10f, 0.55f },
            { 0.50f,  0.15f, 0.80f, -0.10f, 0.70f },
            { 0.60f,  0.00f, 0.55f,  0.75f, 0.15f },
            { 0.36f,  0.85f, 0.60f, -0.20f, 0.25f },
            { 0.44f, -0.35f, 0.75f, -0.75f, 0.45f }
        }};

        [[nodiscard]] int clampType (float v) noexcept
        {
            return juce::jlimit (0, 5, std::isfinite (v) ? juce::roundToInt (v) : 3);
        }

        // ---------------------------------------------------------------------------------------------
        // Contrast-safe colours. Every drawn colour is a token; the accent only falls back to `text`.
        [[nodiscard]] double relLum (juce::Colour c) noexcept
        {
            auto lin = [] (float v) { return v <= 0.04045f ? v / 12.92f : std::pow ((v + 0.055f) / 1.055f, 2.4f); };
            return 0.2126 * lin (c.getFloatRed()) + 0.7152 * lin (c.getFloatGreen()) + 0.0722 * lin (c.getFloatBlue());
        }
        [[nodiscard]] double contrastOf (juce::Colour a, juce::Colour b) noexcept
        {
            const double la = relLum (a) + 0.05, lb = relLum (b) + 0.05;
            return std::max (la, lb) / std::min (la, lb);
        }
        [[nodiscard]] juce::Colour accentOn (juce::Colour bg, double minRatio) noexcept
        {
            return contrastOf (colour::accent, bg) >= minRatio ? colour::accent : colour::text;
        }
        [[nodiscard]] juce::Colour hiFill (bool on) noexcept            { return on ? colour::accent : colour::textDim; }
        [[nodiscard]] juce::Colour hiStroke (bool on, juce::Colour bg) noexcept { return on ? accentOn (bg, 3.0) : colour::textDim; }
        [[nodiscard]] juce::Colour hiText (bool on, juce::Colour bg) noexcept   { return on ? accentOn (bg, 4.5) : colour::textDim; }

        // ---------------------------------------------------------------------------------------------
        [[nodiscard]] const dsp::ParamSpec* specAt (int i)
        {
            const auto& sp = mb::specs();
            return (i >= 0 && static_cast<size_t> (i) < sp.size()) ? &sp[static_cast<size_t> (i)] : nullptr;
        }

        [[nodiscard]] float sanitize (int i, float v)
        {
            const auto* sp = specAt (i);
            if (sp == nullptr)
                return 0.0f;
            if (! std::isfinite (v))
                v = sp->defaultValue;
            v = juce::jlimit (sp->min, sp->max, v);
            if (i == mb::typeIndex || i == mb::oversample4xIndex || i == mb::activeIndex)
                v = std::round (v);
            return v;
        }

        [[nodiscard]] std::map<std::string, float> captureParams (const model::Effect& e)
        {
            std::map<std::string, float> out;
            int i = 0;
            for (const auto& sp : mb::specs())
            {
                const auto it = e.params.find (sp.id);
                out[sp.id] = sanitize (i, it != e.params.end() ? it->second : sp.defaultValue);
                ++i;
            }
            return out;
        }

        /** Sound parameters only: the Active (I/O) state never belongs to a preset or an A/B bank. */
        [[nodiscard]] bool isSoundParam (int i) noexcept { return i != mb::activeIndex; }

        [[nodiscard]] std::map<std::string, float> defaultParamMap()
        {
            std::map<std::string, float> out;
            for (const auto& sp : mb::specs())
                out[sp.id] = sp.defaultValue;
            return out;
        }

        [[nodiscard]] bool soundEqual (const std::map<std::string, float>& a, const std::map<std::string, float>& b)
        {
            int i = 0;
            for (const auto& sp : mb::specs())
            {
                if (isSoundParam (i))
                {
                    const auto ia = a.find (sp.id);
                    const auto ib = b.find (sp.id);
                    const float va = ia != a.end() ? ia->second : sp.defaultValue;
                    const float vb = ib != b.end() ? ib->second : sp.defaultValue;
                    if (std::fabs (va - vb) > 1.0e-3f * std::max (1.0f, std::fabs (vb)))
                        return false;
                }
                ++i;
            }
            return true;
        }

        [[nodiscard]] juce::String formatValue (int idx, float v)
        {
            switch (idx)
            {
                case mb::typeIndex:        return juce::String (kTypeNames[static_cast<size_t> (clampType (v))]);
                case mb::driveIndex:
                case mb::mixIndex:         return juce::String (juce::roundToInt (v * 100.0f)) + "%";
                case mb::outDbIndex:
                {
                    float r = std::round (v * 10.0f) / 10.0f;
                    if (r == 0.0f)
                        r = 0.0f;
                    return juce::String (r > 0.0f ? "+" : "") + juce::String (r, 1).replace ("-", minusChar()) + " dB";
                }
                case mb::oversample4xIndex: return v >= 0.5f ? "On" : "Off";
                case mb::activeIndex:       return v >= 0.5f ? "Active" : "Bypass";
                default: break;
            }
            return {};
        }

        [[nodiscard]] juce::Point<float> onCircle (float cx, float cy, float r, float angleRad) noexcept
        {
            return { cx + r * std::sin (angleRad), cy - r * std::cos (angleRad) };
        }

        struct Scaled
        {
            virtual ~Scaled() = default;
            float ui = 1.0f;   ///< device pixels per design unit
        };

        /** Draws text inside `r` (design units, under a scale transform of `ui`). The font starts at `px`, shrinks
            to fit the width down to `minDevicePx` device pixels, and only then falls back to an ellipsis, so labels
            never overlap a neighbour or spill out of their control at any size. */
        void drawFit (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r, juce::Justification just,
                      float px, Weight weight, float ui, float minDevicePx = 8.5f, bool mono = false, float tracking = 0.0f)
        {
            if (text.isEmpty() || r.getWidth() < 4.0f)
                return;
            const float floorPx = minDevicePx / std::max (0.05f, ui);
            float h = std::max (px, floorPx);
            auto make = [&] (float height)
            {
                auto f = mono ? monoFont (height) : font (height, weight);
                return tracking != 0.0f ? f.withExtraKerningFactor (tracking) : f;
            };
            auto widthOf = [&] (const juce::Font& f) { return juce::GlyphArrangement::getStringWidth (f, text); };
            auto f = make (h);
            while (widthOf (f) > r.getWidth() && h > floorPx * 0.999f)
            {
                h = std::max (floorPx, h * 0.94f);
                f = make (h);
                if (h <= floorPx)
                    break;
            }
            g.setFont (f);
            g.drawText (text, r, just, widthOf (f) > r.getWidth());
        }

        [[nodiscard]] juce::String typeTag (int t)
        {
            return juce::String (kTypeNames[static_cast<size_t> (t)]) + " " + dotChar() + " " + kTypeTagA[static_cast<size_t> (t)]
                   + " " + dotChar() + " " + kTypeTagB[static_cast<size_t> (t)];
        }
    }

    // =========================================================================================
    /** Standard 272-degree vector dial: vertical drag (Shift = fine), arrows, Home / End, Enter or double-click reset. */
    struct MrBossView::Dial final : public juce::Component, public juce::SettableTooltipClient, public Scaled
    {
        static constexpr float cellW = 100.0f, cellH = 136.0f;

        Dial (MrBossView& o, int paramIndex, const juce::String& labelText) : owner (o), index (paramIndex), label (labelText)
        {
            if (const auto* sp = specAt (index))
            {
                lo = sp->min;
                hi = sp->max;
                def = sp->defaultValue;
            }
            stepped = index == mb::typeIndex;
            bipolar = lo < 0.0f && hi > 0.0f;
            step = stepped ? 1.0f : (index == mb::outDbIndex ? 0.1f : 0.01f);
            arrowStep = stepped ? 1.0f : (index == mb::outDbIndex ? 0.5f : 0.01f);
            fineStep = stepped ? 1.0f : (index == mb::outDbIndex ? 0.1f : 0.01f);
            value = def;
            setWantsKeyboardFocus (true);
            setTitle (label);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            updateTip();
        }

        [[nodiscard]] bool isDragging() const noexcept { return dragging; }

        void setValue (float v, bool notify)
        {
            v = quantise (juce::jlimit (lo, hi, std::isfinite (v) ? v : def));
            if (std::fabs (v - value) < 1.0e-6f && ! notify)
                return;
            const bool changed = std::fabs (v - value) >= 1.0e-6f;
            value = v;
            updateTip();
            repaint();
            if (notify && changed)
                owner.setParam (index, v, false);
        }

        void paint (juce::Graphics& g) override
        {
            g.addTransform (juce::AffineTransform::scale (ui));
            const bool on = ! owner.bypassed;
            const auto bg = colour::raised;
            const float cx = cellW * 0.5f, cy = 64.0f, r = 32.0f;
            const float norm = hi > lo ? juce::jlimit (0.0f, 1.0f, (value - lo) / (hi - lo)) : 0.0f;
            const float ang = -kArcHalf + 2.0f * kArcHalf * norm;
            const float zero = bipolar ? -kArcHalf + 2.0f * kArcHalf * ((0.0f - lo) / (hi - lo)) : -kArcHalf;

            g.setColour (colour::text);
            drawFit (g, label, { 0.0f, 3.0f, cellW, 20.0f }, juce::Justification::centred, 15.0f, Weight::semibold, ui, 8.5f);

            juce::Path track;
            track.addCentredArc (cx, cy, r + 5.0f, r + 5.0f, 0.0f, -kArcHalf, kArcHalf, true);
            g.setColour (colour::lineStrong);
            g.strokePath (track, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            if (std::fabs (ang - zero) > 0.002f)
            {
                juce::Path arc;
                arc.addCentredArc (cx, cy, r + 5.0f, r + 5.0f, 0.0f, std::min (ang, zero), std::max (ang, zero), true);
                g.setColour (hiStroke (on, bg));
                g.strokePath (arc, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            if (stepped)
            {
                const int sel = clampType (value);
                for (int j = 0; j < 6; ++j)
                {
                    const auto p = onCircle (cx, cy, r + 13.0f, -kArcHalf + 2.0f * kArcHalf * static_cast<float> (j) / 5.0f);
                    const float dr = j == sel ? 3.2f : 1.8f;
                    g.setColour (j == sel ? hiStroke (on, bg) : colour::textDim);
                    g.fillEllipse (p.x - dr, p.y - dr, dr * 2.0f, dr * 2.0f);
                }
            }

            g.setColour (colour::canvas);
            g.fillEllipse (cx - (r - 2.0f), cy + 2.0f - (r - 2.0f), (r - 2.0f) * 2.0f, (r - 2.0f) * 2.0f);
            const juce::Rectangle<float> rim (cx - (r - 3.0f), cy - (r - 3.0f), (r - 3.0f) * 2.0f, (r - 3.0f) * 2.0f);
            g.setGradientFill (juce::ColourGradient (colour::controlDown, 0.0f, rim.getY(), colour::canvas, 0.0f, rim.getBottom(), false));
            g.fillEllipse (rim);
            g.setColour (colour::controlDown);
            g.drawEllipse (rim, 1.0f);
            const juce::Rectangle<float> cap (cx - (r - 7.0f), cy - (r - 7.0f), (r - 7.0f) * 2.0f, (r - 7.0f) * 2.0f);
            g.setGradientFill (juce::ColourGradient (colour::controlHover, 0.0f, cap.getY(), colour::control, 0.0f, cap.getBottom(), false));
            g.fillEllipse (cap);
            g.setColour (colour::line);
            g.drawEllipse (cap, 1.0f);
            const auto p0 = onCircle (cx, cy, r * 0.42f, ang);
            const auto p1 = onCircle (cx, cy, r - 8.0f, ang);
            g.setColour (colour::text);
            g.drawLine (p0.x, p0.y, p1.x, p1.y, 3.0f);
            g.setColour (colour::text);
            g.fillEllipse (p1.x - 1.5f, p1.y - 1.5f, 3.0f, 3.0f);

            g.setColour (hiText (on, bg));
            drawFit (g, formatValue (index, value), { 0.0f, 108.0f, cellW, 22.0f }, juce::Justification::centred, 15.0f, Weight::semibold, ui, 8.5f, true);

            if (hasKeyboardFocus (true))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (juce::Rectangle<float> (1.5f, 1.5f, cellW - 3.0f, cellH - 3.0f), 10.0f, 2.0f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            grabKeyboardFocus();
            dragging = true;
            gestureOpen = false;
            lastY = e.position.y;
            dragNorm = hi > lo ? (value - lo) / (hi - lo) : 0.0f;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float perFull = (e.mods.isShiftDown() ? 1250.0f : 155.0f) * ui;   // pixels for the whole range
            dragNorm = juce::jlimit (0.0f, 1.0f, dragNorm + (lastY - e.position.y) / perFull);
            lastY = e.position.y;
            const float v = quantise (lo + dragNorm * (hi - lo));
            if (std::fabs (v - value) < 1.0e-6f)
                return;
            if (! gestureOpen)
            {
                gestureOpen = true;
                owner.beginGesture (index, true);
            }
            setValue (v, true);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (gestureOpen)
                owner.beginGesture (index, false);
            gestureOpen = false;
            dragging = false;
        }

        void mouseDoubleClick (const juce::MouseEvent&) override { commit (def); }

        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
        {
            if (w.deltaY != 0.0f)
                commit (value + (w.deltaY > 0.0f ? 1.0f : -1.0f) * (stepped ? 1.0f : arrowStep));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const float st = k.getModifiers().isShiftDown() ? fineStep : arrowStep;
            const int code = k.getKeyCode();
            if (code == juce::KeyPress::upKey || code == juce::KeyPress::rightKey)
                return commit (value + st);
            if (code == juce::KeyPress::downKey || code == juce::KeyPress::leftKey)
                return commit (value - st);
            if (code == juce::KeyPress::pageUpKey)
                return commit (value + (stepped ? 1.0f : (index == mb::outDbIndex ? 1.0f : 0.1f)));
            if (code == juce::KeyPress::pageDownKey)
                return commit (value - (stepped ? 1.0f : (index == mb::outDbIndex ? 1.0f : 0.1f)));
            if (code == juce::KeyPress::homeKey)
                return commit (lo);
            if (code == juce::KeyPress::endKey)
                return commit (hi);
            if (code == juce::KeyPress::returnKey || code == juce::KeyPress::backspaceKey || code == juce::KeyPress::deleteKey)
                return commit (def);
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrBossView& owner;
        int index;
        juce::String label;

    private:
        [[nodiscard]] float quantise (float v) const noexcept
        {
            if (step > 0.0f)
                v = lo + std::round ((v - lo) / step) * step;
            v = juce::jlimit (lo, hi, v);
            return std::fabs (v) < 1.0e-6f ? 0.0f : v;
        }

        bool commit (float v)
        {
            v = quantise (juce::jlimit (lo, hi, v));
            if (std::fabs (v - value) < 1.0e-6f)
                return true;
            owner.beginGesture (index, true);
            setValue (v, true);
            owner.beginGesture (index, false);
            return true;
        }

        void updateTip()
        {
            const auto* sp = specAt (index);
            const juce::String full = sp != nullptr ? juce::String::fromUTF8 (sp->name) : label;
            setTooltip (full + ": " + formatValue (index, value) + ". Drag vertically, Shift for fine, arrow keys, Home and End; double-click or Enter resets.");
            setDescription (formatValue (index, value));
        }

        float lo = 0.0f, hi = 1.0f, def = 0.0f, value = 0.0f, step = 0.01f, arrowStep = 0.01f, fineStep = 0.01f, dragNorm = 0.0f, lastY = 0.0f;
        bool stepped = false, bipolar = false, dragging = false, gestureOpen = false;
    };

    // =========================================================================================
    /** Button drawn from tokens: navigation chevrons, preset field, compare, power, chips, pills and toggles. */
    struct MrBossView::Btn final : public juce::Button, public Scaled
    {
        enum class Kind { prev, next, field, compare, power, chip, pill, toggle };

        Btn (MrBossView& o, Kind k, const juce::String& text, const juce::String& tip, float rad = 7.0f)
            : juce::Button (text), owner (o), kind (k), radius (rad)
        {
            setClickingTogglesState (false);
            setWantsKeyboardFocus (true);
            setTitle (tip);
            setTooltip (tip);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void setOn (bool on) { if (getToggleState() != on) { setToggleState (on, juce::dontSendNotification); repaint(); } }
        void setLabel (const juce::String& t) { if (getButtonText() != t) { setButtonText (t); repaint(); } }
        float minPx = 8.0f;

        void paintButton (juce::Graphics& g, bool hovering, bool down) override
        {
            g.addTransform (juce::AffineTransform::scale (ui));
            const float w = static_cast<float> (getWidth()) / ui, h = static_cast<float> (getHeight()) / ui;
            const juce::Rectangle<float> b (0.0f, 0.0f, w, h);
            const bool active = getToggleState();
            const bool byp = owner.bypassed;

            juce::Colour fill = down ? colour::controlDown : (hovering ? colour::controlHover : colour::control);
            juce::Colour stroke = colour::line;
            juce::Colour ink = colour::text;

            if (kind == Kind::power)
            {
                const bool on = ! byp;
                fill = on ? colour::accent : fill;
                stroke = on ? colour::accent : colour::lineStrong;
                ink = on ? textOnColour (colour::accent) : colour::text;
            }
            else if (kind == Kind::pill && active)
            {
                fill = hiFill (! byp);
                stroke = fill;
                ink = textOnColour (fill);
            }
            else if (active)
            {
                stroke = hiStroke (! byp, fill);
                ink = hiText (! byp, fill);
            }

            const auto body = b.reduced (1.0f);
            g.setColour (fill);
            g.fillRoundedRectangle (body, radius);
            g.setColour (stroke);
            g.drawRoundedRectangle (body, radius, 1.0f);
            if (hasKeyboardFocus (true) || (hovering && kind != Kind::power))
            {
                g.setColour (hasKeyboardFocus (true) ? colour::accent : colour::lineStrong);
                g.drawRoundedRectangle (body.reduced (1.0f), std::max (1.0f, radius - 1.0f), hasKeyboardFocus (true) ? 2.0f : 1.0f);
            }

            g.setColour (ink);
            switch (kind)
            {
                case Kind::prev:
                case Kind::next:
                {
                    const float dir = kind == Kind::prev ? -1.0f : 1.0f;
                    juce::Path p;
                    const float cx = w * 0.5f, cy = h * 0.5f;
                    p.startNewSubPath (cx - dir * 3.0f, cy - 6.0f);
                    p.lineTo (cx + dir * 3.0f, cy);
                    p.lineTo (cx - dir * 3.0f, cy + 6.0f);
                    g.strokePath (p, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    break;
                }
                case Kind::field:
                {
                    drawFit (g, getButtonText(), { 13.0f, 0.0f, w - 40.0f, h }, juce::Justification::centredLeft, 14.0f, Weight::medium, ui, 8.5f);
                    juce::Path c;
                    c.startNewSubPath (w - 22.0f, h * 0.5f - 2.0f);
                    c.lineTo (w - 17.0f, h * 0.5f + 3.0f);
                    c.lineTo (w - 12.0f, h * 0.5f - 2.0f);
                    g.setColour (colour::textDim);
                    g.strokePath (c, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    break;
                }
                case Kind::power:
                {
                    const float cx = 20.0f, cy = h * 0.5f + 0.0f;
                    juce::Path p;
                    p.addCentredArc (cx, cy, 8.0f, 8.0f, 0.0f, 0.69f, kPi * 2.0f - 0.69f, true);
                    p.startNewSubPath (cx, cy - 10.0f);
                    p.lineTo (cx, cy);
                    g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    drawFit (g, byp ? "Bypass" : "Active", { 34.0f, 0.0f, w - 38.0f, h }, juce::Justification::centred, 14.0f, Weight::semibold, ui, 8.5f);
                    break;
                }
                case Kind::chip:
                    drawFit (g, getButtonText(), b.reduced (3.0f, 0.0f), juce::Justification::centred, 10.5f, Weight::medium, ui, minPx);
                    break;
                case Kind::compare:
                case Kind::pill:
                case Kind::toggle:
                    drawFit (g, getButtonText(), b.reduced (4.0f, 0.0f), juce::Justification::centred, 13.0f, Weight::semibold, ui, minPx);
                    break;
            }
        }

        MrBossView& owner;
        Kind kind;
        float radius;
    };

    // =========================================================================================
    struct MrBossView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrBossView& o) : owner (o)
        {
            setTooltip ("Drag to resize (50% - 200%). Double-click resets this window to 100%. Right-click for sizes.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
            setTitle ("Resize");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (4.0f);
            g.setColour (hovering || dragging ? colour::accent : colour::textDim);
            for (int i = 0; i < 3; ++i)
            {
                const float inset = 2.0f + static_cast<float> (i) * 4.0f;
                g.drawLine (r.getRight() - inset, r.getBottom(), r.getRight(), r.getBottom() - inset, 1.3f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (*this);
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrBossView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrBossView::baseHeight);
            const float next = MrBossView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
            // Resets this window only; the saved default size is untouched.
            if (owner.onScaleRequested)
                owner.onScaleRequested (MrBossView::defaultScale);
        }

        MrBossView& owner;
        bool hovering = false, dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================================
    namespace
    {
        /** Scrollable, token-styled rendering of the built-in guide for the Help dialog. */
        struct HelpPage final : public juce::Component
        {
            explicit HelpPage (const model::guides::Guide& g) : guide (g) { setOpaque (true); }

            int layoutFor (int width)
            {
                layouts.clear();
                const float w = static_cast<float> (std::max (200, width)) - 2.0f * pad;
                float y = pad;
                auto addBlock = [&] (const juce::String& text, const juce::Font& f, const juce::Colour& c, float gapAfter)
                {
                    juce::AttributedString a;
                    a.setWordWrap (juce::AttributedString::byWord);
                    a.append (text, f, c);
                    juce::TextLayout l;
                    l.createLayout (a, w);
                    const float blockH = l.getHeight();
                    layouts.push_back ({ std::move (l), y });
                    y += blockH + gapAfter;
                };
                addBlock (juce::String::fromUTF8 (guide.title.c_str()), font (17.0f, Weight::semibold), colour::text, 6.0f);
                addBlock (juce::String::fromUTF8 (guide.summary.c_str()), font (12.0f), colour::textDim, 14.0f);
                int n = 1;
                for (const auto& s : guide.steps)
                {
                    addBlock (juce::String (n++) + ". " + juce::String::fromUTF8 (s.title.c_str()), font (13.0f, Weight::semibold), colour::text, 3.0f);
                    addBlock (juce::String::fromUTF8 (s.body.c_str()), font (12.0f), colour::textDim, s.hint.empty() ? 14.0f : 4.0f);
                    if (! s.hint.empty())
                        addBlock (juce::String::fromUTF8 (s.hint.c_str()), font (11.0f), colour::textDim, 14.0f);
                }
                return juce::roundToInt (y + pad);
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::panel);
                for (const auto& b : layouts)
                    b.layout.draw (g, juce::Rectangle<float> (pad, b.y, static_cast<float> (getWidth()) - 2.0f * pad, b.layout.getHeight()));
            }

            struct Block { juce::TextLayout layout; float y; };
            static constexpr float pad = 18.0f;
            const model::guides::Guide& guide;
            std::vector<Block> layouts;
        };

        struct HelpContent final : public juce::Component
        {
            explicit HelpContent (const model::guides::Guide& g) : page (g)
            {
                viewport.setViewedComponent (&page, false);
                viewport.setScrollBarsShown (true, false);
                viewport.setWantsKeyboardFocus (true);
                addAndMakeVisible (viewport);
            }
            ~HelpContent() override { viewport.setViewedComponent (nullptr, false); }

            void resized() override
            {
                viewport.setBounds (getLocalBounds());
                const int w = viewport.getMaximumVisibleWidth();
                page.setSize (w, page.layoutFor (w));
            }

            void parentHierarchyChanged() override
            {
                if (isShowing())
                    viewport.grabKeyboardFocus();
            }

            HelpPage page;
            juce::Viewport viewport;
        };

        juce::Component::SafePointer<juce::DialogWindow>& helpWindow()
        {
            static juce::Component::SafePointer<juce::DialogWindow> w;
            return w;
        }

        juce::Component::SafePointer<juce::DialogWindow>& rackWindow()
        {
            static juce::Component::SafePointer<juce::DialogWindow> w;
            return w;
        }
    }

    // =========================================================================================
    /** "All controls" rack: every parameter as a plain stock control (themed by the look and feel). */
    struct MrBossView::Rack final : public juce::Component, private juce::Timer
    {
        explicit Rack (MrBossView& o) : owner (o)
        {
            auto addLabel = [this] (juce::Label& l, const juce::String& text)
            {
                l.setText (text, juce::dontSendNotification);
                l.setFont (font (type::body, Weight::semibold));
                l.setColour (juce::Label::textColourId, colour::text);
                l.setJustificationType (juce::Justification::centredLeft);
                addAndMakeVisible (l);
            };
            for (int i = 0; i < 6; ++i)
                addLabel (labels[static_cast<size_t> (i)], juce::String::fromUTF8 (specAt (i)->name));

            for (int i = 0; i < 6; ++i)
                typeBox.addItem (kTypeNames[static_cast<size_t> (i)], i + 1);
            typeBox.setTitle ("Type");
            typeBox.onChange = [this] { owner.setChoice (mb::typeIndex, static_cast<float> (typeBox.getSelectedId() - 1)); };
            addAndMakeVisible (typeBox);

            auto setupSlider = [this] (juce::Slider& s, int idx, double lo, double hi, double step, const juce::String& suffix, double scale)
            {
                s.setSliderStyle (juce::Slider::LinearHorizontal);
                s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 78, 22);
                s.setRange (lo, hi, step);
                s.setTextValueSuffix (suffix);
                s.setTitle (juce::String::fromUTF8 (specAt (idx)->name));
                s.onDragStart = [this, idx] { dragging = true; owner.beginGesture (idx, true); };
                s.onDragEnd = [this, idx] { owner.beginGesture (idx, false); dragging = false; };
                s.onValueChange = [this, idx, &s, scale]
                {
                    if (syncing)
                        return;
                    const float v = static_cast<float> (s.getValue() / scale);
                    if (dragging)
                        owner.setParam (idx, v, false);
                    else
                    {
                        owner.beginGesture (idx, true);
                        owner.setParam (idx, v, false);
                        owner.beginGesture (idx, false);
                    }
                };
                addAndMakeVisible (s);
            };
            setupSlider (driveSlider, mb::driveIndex, 0.0, 100.0, 1.0, " %", 100.0);
            setupSlider (mixSlider, mb::mixIndex, 0.0, 100.0, 1.0, " %", 100.0);
            setupSlider (outSlider, mb::outDbIndex, -15.0, 15.0, 0.1, " dB", 1.0);
            driveSlider.setDoubleClickReturnValue (true, 30.0);
            mixSlider.setDoubleClickReturnValue (true, 100.0);
            outSlider.setDoubleClickReturnValue (true, 0.0);

            osToggle.setButtonText ("4x oversampling");
            osToggle.setTitle ("4x oversampling");
            osToggle.onClick = [this] { owner.setChoice (mb::oversample4xIndex, osToggle.getToggleState() ? 1.0f : 0.0f); };
            addAndMakeVisible (osToggle);
            activeToggle.setButtonText ("Active (off = bypass)");
            activeToggle.setTitle ("Active");
            activeToggle.onClick = [this] { owner.setChoice (mb::activeIndex, activeToggle.getToggleState() ? 1.0f : 0.0f); };
            addAndMakeVisible (activeToggle);

            sync();
            startTimerHz (15);
        }

        void sync()
        {
            syncing = true;
            typeBox.setSelectedId (clampType (owner.param (mb::typeIndex)) + 1, juce::dontSendNotification);
            if (! driveSlider.isMouseButtonDown())
                driveSlider.setValue (static_cast<double> (owner.param (mb::driveIndex)) * 100.0, juce::dontSendNotification);
            if (! mixSlider.isMouseButtonDown())
                mixSlider.setValue (static_cast<double> (owner.param (mb::mixIndex)) * 100.0, juce::dontSendNotification);
            if (! outSlider.isMouseButtonDown())
                outSlider.setValue (static_cast<double> (owner.param (mb::outDbIndex)), juce::dontSendNotification);
            osToggle.setToggleState (owner.param (mb::oversample4xIndex) >= 0.5f, juce::dontSendNotification);
            activeToggle.setToggleState (owner.param (mb::activeIndex) >= 0.5f, juce::dontSendNotification);
            syncing = false;
        }

        void timerCallback() override { sync(); }

        void paint (juce::Graphics& g) override { g.fillAll (colour::panel); }

        void resized() override
        {
            auto r = getLocalBounds().reduced (space::lg);
            const int rowH = 36;
            auto row = [&] (int i) { auto a = r.removeFromTop (rowH); r.removeFromTop (space::xs); labels[static_cast<size_t> (i)].setBounds (a.removeFromLeft (110)); return a; };
            typeBox.setBounds (row (0).reduced (0, 3));
            driveSlider.setBounds (row (1));
            mixSlider.setBounds (row (2));
            outSlider.setBounds (row (3));
            osToggle.setBounds (row (4));
            activeToggle.setBounds (row (5));
        }

        MrBossView& owner;
        std::array<juce::Label, 6> labels;
        juce::ComboBox typeBox;
        juce::Slider driveSlider, mixSlider, outSlider;
        juce::ToggleButton osToggle, activeToggle;
        bool syncing = false, dragging = false;
    };

    // =========================================================================================
    float MrBossView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const double saved = props.getDoubleValue (setup::key::mrBossDefaultScale, static_cast<double> (defaultScale));
        return (std::isfinite (saved) && saved > 0.0) ? clampScale (static_cast<float> (saved)) : defaultScale;
    }

    void MrBossView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrBossDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrBossView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrBossDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrBossView::MrBossView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = sanitize (static_cast<int> (i), specAt (static_cast<int> (i)) != nullptr ? specAt (static_cast<int> (i))->defaultValue : 0.0f);

        {
            const auto env = juce::SystemStats::getEnvironmentVariable ("MS_REDUCED_MOTION", "0").trim().toLowerCase();
            reducedMotion = env == "1" || env == "true" || env == "yes";
        }

        using K = Btn::Kind;
        prevBtn = std::make_unique<Btn> (*this, K::prev, juce::String(), "Previous Mr Boss preset (sound settings only)");
        prevBtn->onClick = [this] { stepPreset (-1); };
        presetBtn = std::make_unique<Btn> (*this, K::field, "Init - Default", "Choose a Mr Boss preset: factory and your own. A * marks changed settings");
        presetBtn->onClick = [this] { showPresetMenu(); };
        nextBtn = std::make_unique<Btn> (*this, K::next, juce::String(), "Next Mr Boss preset (sound settings only)");
        nextBtn->onClick = [this] { stepPreset (1); };

        slotABtn = std::make_unique<Btn> (*this, K::compare, "A", "A / B compare: bank A");
        slotABtn->onClick = [this] { switchAbSlot (0); };
        slotBBtn = std::make_unique<Btn> (*this, K::compare, "B", "A / B compare: bank B");
        slotBBtn->onClick = [this] { switchAbSlot (1); };
        copyBtn = std::make_unique<Btn> (*this, K::compare, "A" + arrowChar() + "B", "Copy the active bank to the other bank");
        copyBtn->onClick = [this] { copyAbSlot(); };

        powerBtn = std::make_unique<Btn> (*this, K::power, "Active", "Active / Bypass: a click-free 10 ms true bypass. Your settings are not changed", 8.0f);
        powerBtn->onClick = [this] { togglePower(); };

        sizeBtn = std::make_unique<Btn> (*this, K::chip, "Size 100%", "Window size 50% - 200%. Set Current Size as Default applies to new Mr Boss windows");
        sizeBtn->onClick = [this] { showScaleMenu (*sizeBtn); };
        helpBtn = std::make_unique<Btn> (*this, K::chip, "Help", "Open the Mr Boss walkthroughs");
        helpBtn->onClick = [this] { showHelp(); };

        for (int i = 0; i < 6; ++i)
        {
            auto& b = typeBtns[static_cast<size_t> (i)];
            b = std::make_unique<Btn> (*this, K::pill, kTypeNames[static_cast<size_t> (i)], juce::String ("Voicing: ") + kTypeNames[static_cast<size_t> (i)]);
            b->minPx = 7.0f;
            b->onClick = [this, i] { setChoice (mb::typeIndex, static_cast<float> (i)); };
            addAndMakeVisible (*b);
        }
        osBtn = std::make_unique<Btn> (*this, K::toggle, "4" + timesChar() + " OS", "4x polyphase oversampling (16 samples of latency, compensated) or 1x (no latency)");
        osBtn->onClick = [this] { setChoice (mb::oversample4xIndex, param (mb::oversample4xIndex) >= 0.5f ? 0.0f : 1.0f); };
        controlsBtn = std::make_unique<Btn> (*this, K::toggle, "All controls " + dotChar() + " 6", "Open every control in a plain list");
        controlsBtn->onClick = [this] { showAllControls(); };

        typeDial = std::make_unique<Dial> (*this, mb::typeIndex, "Type");
        driveDial = std::make_unique<Dial> (*this, mb::driveIndex, "Drive");
        mixDial = std::make_unique<Dial> (*this, mb::mixIndex, "Mix");
        outDial = std::make_unique<Dial> (*this, mb::outDbIndex, "Out");

        for (auto* b : { prevBtn.get(), presetBtn.get(), nextBtn.get(), slotABtn.get(), slotBBtn.get(), copyBtn.get(), powerBtn.get(),
                         sizeBtn.get(), helpBtn.get(), osBtn.get(), controlsBtn.get() })
            addAndMakeVisible (*b);
        for (auto* d : { typeDial.get(), driveDial.get(), mixDial.get(), outDial.get() })
            addAndMakeVisible (*d);

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrBossView::~MrBossView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrBossView::effect() { return studio.project().findEffect (effectId); }

    int MrBossView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    float MrBossView::param (int index) const noexcept
    {
        return index >= 0 && static_cast<size_t> (index) < values.size() ? values[static_cast<size_t> (index)] : 0.0f;
    }

    void MrBossView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrBossView::setParam (int index, float value, bool checkpoint)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        const float v = sanitize (index, value);
        values[static_cast<size_t> (index)] = v;
        const std::string pid (std::string_view (sp->id));
        edit ([pid, v] (model::Effect& e) { e.params[pid] = v; }, checkpoint);
    }

    void MrBossView::setChoice (int index, float value)
    {
        if (std::fabs (param (index) - value) < 1.0e-6f)
            return;
        beginGesture (index, true);
        setParam (index, value, false);
        beginGesture (index, false);
    }

    void MrBossView::beginGesture (int index, bool begin)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        if (begin)
            studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp->id, begin);
    }

    void MrBossView::setPreviewTelemetry (float inputLevel, float outputLevel, float driveActivity)
    {
        previewActive = true;
        liveAudio = true;
        inLevel = juce::jlimit (0.0f, 1.0f, inputLevel);
        outLevel = juce::jlimit (0.0f, 1.0f, outputLevel);
        activity = juce::jlimit (0.0f, 1.0f, driveActivity);
        phase = 0.8f;
        repaint();
    }

    void MrBossView::clearPreviewTelemetry() { previewActive = false; repaint(); }

    void MrBossView::setReducedMotion (bool reduced) { reducedMotion = reduced; repaint(); }

    bool MrBossView::animating() const noexcept
    {
        return ! reducedMotion && ! previewActive && liveAudio && ! bypassed;
    }

    void MrBossView::projectChanged() { refresh(); }

    void MrBossView::libraryChanged()
    {
        presetsLoaded = false;
        if (const auto* e = effect())
        {
            reloadPresets();
            updatePresetLabel (captureParams (*e));
            syncControls();
        }
    }

    // -----------------------------------------------------------------------------------------
    // Presets
    void MrBossView::reloadPresets()
    {
        presetEntries.clear();
        const auto& specs = mb::specs();
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrBoss))
        {
            PresetEntry entry;
            entry.name = juce::String::fromUTF8 (p.name.c_str());
            entry.group = juce::String::fromUTF8 (p.group.c_str());
            entry.readOnly = true;
            const auto vals = dsp::valuesFor (dsp::EffectType::mrBoss, p);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = sanitize (static_cast<int> (i), vals[i]);
            presetEntries.push_back (std::move (entry));
        }

        for (const auto& u : effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrBoss))
        {
            if (u.type != dsp::EffectType::mrBoss)
                continue;
            PresetEntry entry;
            entry.name = u.name;
            entry.group = "Your presets";
            entry.readOnly = false;
            const auto vals = effectPresets::valuesFor (u);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = sanitize (static_cast<int> (i), vals[i]);
            presetEntries.push_back (std::move (entry));
        }
        presetsLoaded = true;
    }

    void MrBossView::applyPresetByIndex (int idx)
    {
        if (idx < 0 || static_cast<size_t> (idx) >= presetEntries.size() || effect() == nullptr)
            return;
        const auto chosen = presetEntries[static_cast<size_t> (idx)];
        activePresetIndex = idx;
        lastLoadedPresetName = chosen.name;
        // A preset only changes the sound parameters: never the Active (I/O) state or the window size.
        edit ([params = chosen.params] (model::Effect& fx)
        {
            int i = 0;
            for (const auto& sp : mb::specs())
            {
                if (isSoundParam (i))
                    if (const auto it = params.find (sp.id); it != params.end())
                        fx.params[sp.id] = it->second;
                ++i;
            }
        }, true);
        studio.setMessage ("Mr Boss preset: " + chosen.name);
    }

    void MrBossView::applyInit()
    {
        if (effect() == nullptr)
            return;
        activePresetIndex = -1;
        lastLoadedPresetName = "Init - Default";
        edit ([] (model::Effect& fx)
        {
            int i = 0;
            for (const auto& sp : mb::specs())
            {
                if (isSoundParam (i))
                    fx.params[sp.id] = sp.defaultValue;
                ++i;
            }
        }, true);
        studio.setMessage ("Mr Boss: reset to Init - Default.");
    }

    void MrBossView::stepPreset (int delta)
    {
        reloadPresets();
        if (presetEntries.empty() || effect() == nullptr)
            return;
        const int count = static_cast<int> (presetEntries.size());
        int anchorIdx = activePresetIndex;
        if (anchorIdx < 0 || anchorIdx >= count)
        {
            anchorIdx = -1;
            for (int i = 0; i < count; ++i)
                if (presetEntries[static_cast<size_t> (i)].name == lastLoadedPresetName)
                    anchorIdx = i;
        }
        const int next = anchorIdx >= 0 ? (anchorIdx + delta + count) % count : (delta > 0 ? 0 : count - 1);
        applyPresetByIndex (next);
    }

    void MrBossView::showPresetMenu()
    {
        reloadPresets();
        juce::PopupMenu menu;
        juce::StringArray groups;
        for (const auto& p : presetEntries)
            if (p.readOnly && ! groups.contains (p.group))
                groups.add (p.group);
        for (const auto& grp : groups)
        {
            juce::PopupMenu sub;
            for (size_t i = 0; i < presetEntries.size(); ++i)
                if (presetEntries[i].readOnly && presetEntries[i].group == grp)
                    sub.addItem (1000 + static_cast<int> (i), presetEntries[i].name, true, static_cast<int> (i) == activePresetIndex);
            menu.addSubMenu (grp, sub);
        }
        bool anyUser = false;
        juce::PopupMenu user;
        for (size_t i = 0; i < presetEntries.size(); ++i)
            if (! presetEntries[i].readOnly)
            {
                user.addItem (1000 + static_cast<int> (i), presetEntries[i].name, true, static_cast<int> (i) == activePresetIndex);
                anyUser = true;
            }
        if (anyUser)
            menu.addSubMenu ("Your presets", user);
        menu.addSeparator();
        menu.addItem (1, "Save current settings as preset...");
        menu.addItem (2, "Reset to Init - Default");
        menu.addItem (3, "Open preset browser...");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presetBtn.get()),
                            [safe = juce::Component::SafePointer<MrBossView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1)
                                    safe->promptSaveUserPreset();
                                else if (result == 2)
                                    safe->applyInit();
                                else if (result == 3)
                                    EffectPresetView::open (safe->studio, safe->effectId, *safe->presetBtn);
                                else if (result >= 1000)
                                    safe->applyPresetByIndex (result - 1000);
                            });
    }

    void MrBossView::promptSaveUserPreset()
    {
        if (effect() == nullptr)
            return;
        auto* w = new juce::AlertWindow ("Save Mr Boss Preset", "Saves the current Mr Boss sound settings to your preset library.",
                                         juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", lastLoadedPresetName.isNotEmpty() ? (lastLoadedPresetName + " Custom") : juce::String ("My Boss Sound"));
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        centreWindowOnActiveMonitor (*w, this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrBossView> (this), w] (int result)
        {
            if (safe != nullptr && result == 1)
                safe->saveUserPreset (w->getTextEditorContents ("name"));
        }), true);
    }

    void MrBossView::saveUserPreset (const juce::String& rawName)
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const juce::String name = rawName.trim();
        if (name.isEmpty() || name.length() > 64 || name.containsAnyOf ("/\\:*?\"<>|") || name.contains (".."))
        {
            studio.setMessage ("Mr Boss: use a preset name of 1 to 64 characters without / \\ : * ? \" < > | or ..");
            return;
        }

        const auto live = captureParams (*e);
        effectPresets::UserPreset p;
        p.type = dsp::EffectType::mrBoss;
        p.name = name;
        int i = 0;
        for (const auto& sp : mb::specs())
        {
            const auto it = live.find (sp.id);
            p.params[sp.id] = it != live.end() ? it->second : sp.defaultValue;
            ++i;
        }
        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrBoss);
        const auto saved = effectPresets::save (folder, p);
        if (saved.failed())
        {
            studio.setMessage (saved.getErrorMessage());
            return;
        }
        lastLoadedPresetName = name;
        reloadPresets();
        studio.saveBrowserLibrary();
        refresh();
        studio.setMessage ("Mr Boss: saved user preset " + name + ".");
    }

    void MrBossView::updatePresetLabel (const std::map<std::string, float>& live)
    {
        int matched = -1;
        for (size_t i = 0; i < presetEntries.size(); ++i)
            if (soundEqual (live, presetEntries[i].params))
            {
                matched = static_cast<int> (i);
                break;
            }

        if (matched >= 0)
        {
            activePresetIndex = matched;
            lastLoadedPresetName = presetEntries[static_cast<size_t> (matched)].name;
            presetLabel = lastLoadedPresetName;
        }
        else
        {
            activePresetIndex = -1;
            presetLabel = lastLoadedPresetName.isNotEmpty() ? (lastLoadedPresetName + " *") : juce::String ("Custom *");
        }
        if (presetBtn != nullptr)
            presetBtn->setLabel (presetLabel);
    }

    // -----------------------------------------------------------------------------------------
    // A / B compare
    void MrBossView::captureActiveSlot()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const auto live = captureParams (*e);
        auto& dst = abSlots[static_cast<size_t> (activeAbSlot)];
        dst.clear();
        int i = 0;
        for (const auto& sp : mb::specs())
        {
            if (isSoundParam (i))
                dst[sp.id] = live.at (sp.id);
            ++i;
        }
        if (! abInitialized)
        {
            abSlots[1 - static_cast<size_t> (activeAbSlot)] = dst;
            abInitialized = true;
        }
    }

    void MrBossView::switchAbSlot (int slot)
    {
        slot = juce::jlimit (0, 1, slot);
        if (effect() == nullptr || slot == activeAbSlot)
            return;
        captureActiveSlot();
        activeAbSlot = slot;
        const auto snapshot = abSlots[static_cast<size_t> (slot)];
        edit ([snapshot] (model::Effect& e)
        {
            for (const auto& [k, v] : snapshot)
                e.params[k] = v;
        }, true);
        studio.setMessage (slot == 0 ? "Mr Boss: compare bank A." : "Mr Boss: compare bank B.");
    }

    void MrBossView::copyAbSlot()
    {
        if (effect() == nullptr)
            return;
        captureActiveSlot();
        const size_t src = static_cast<size_t> (activeAbSlot);
        abSlots[1 - src] = abSlots[src];
        studio.setMessage (activeAbSlot == 0 ? "Mr Boss: copied A to B." : "Mr Boss: copied B to A.");
        syncControls();
    }

    void MrBossView::togglePower()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const bool nowBypassed = e->bypassed || param (mb::activeIndex) < 0.5f;
        beginGesture (mb::activeIndex, true);
        edit ([nowBypassed] (model::Effect& fx)
        {
            if (nowBypassed)
            {
                fx.bypassed = false;
                fx.params["active"] = 1.0f;
            }
            else
                fx.params["active"] = 0.0f;
        }, false);
        beginGesture (mb::activeIndex, false);
    }

    // -----------------------------------------------------------------------------------------
    void MrBossView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
        {
            juce::MessageManager::callAsync ([id = effectId] { EffectEditor::close (id); });
            return;
        }

        const auto live = captureParams (*e);
        int i = 0;
        for (const auto& sp : mb::specs())
        {
            values[static_cast<size_t> (i)] = live.at (sp.id);
            ++i;
        }
        bypassed = e->bypassed || values[static_cast<size_t> (mb::activeIndex)] < 0.5f;

        captureActiveSlot();
        if (! presetsLoaded)
            reloadPresets();
        updatePresetLabel (live);
        syncControls();
    }

    void MrBossView::syncControls()
    {
        if (typeDial == nullptr)
            return;
        const int t = clampType (param (mb::typeIndex));
        for (auto* d : { typeDial.get(), driveDial.get(), mixDial.get(), outDial.get() })
            if (! d->isDragging())
                d->setValue (param (d->index), false);
        for (int i = 0; i < 6; ++i)
            typeBtns[static_cast<size_t> (i)]->setOn (i == t);
        const bool os = param (mb::oversample4xIndex) >= 0.5f;
        osBtn->setLabel ((os ? "4" : "1") + timesChar() + " OS");
        osBtn->setOn (os);
        slotABtn->setOn (activeAbSlot == 0);
        slotBBtn->setOn (activeAbSlot == 1);
        copyBtn->setLabel (activeAbSlot == 0 ? "A" + arrowChar() + "B" : "B" + arrowChar() + "A");
        powerBtn->setOn (! bypassed);
        powerBtn->setTooltip (juce::String (bypassed ? "Bypassed" : "Active") + ". Click to switch. A click-free 10 ms true bypass; settings are not changed.");

        const int pct = juce::roundToInt (currentScale() * 100.0f);
        sizeBtn->setLabel (isCompact() ? juce::String (pct) + "%" : "Size " + juce::String (pct) + "%");
        helpBtn->setLabel (isCompact() ? "?" : "Help");
        presetBtn->setLabel (presetLabel);
        repaint();
    }

    void MrBossView::timerCallback()
    {
        bool changed = false;
        if (const int ch = channel(); ch >= 0)
        {
            int i = 0;
            for (const auto& sp : mb::specs())
            {
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, sp.id))
                {
                    const float sv = sanitize (i, *v);
                    if (std::fabs (sv - values[static_cast<size_t> (i)]) > 1.0e-4f)
                    {
                        values[static_cast<size_t> (i)] = sv;
                        changed = true;
                    }
                }
                ++i;
            }
        }
        if (changed)
        {
            bypassed = (effect() != nullptr && effect()->bypassed) || values[static_cast<size_t> (mb::activeIndex)] < 0.5f;
            syncControls();
        }

        auto toLevel = [] (float linear)
        {
            const float db = 20.0f * std::log10 (std::max (1.0e-6f, std::isfinite (linear) ? linear : 0.0f));
            return juce::jlimit (0.0f, 1.0f, (db + 54.0f) / 48.0f);
        };

        if (! previewActive)
        {
            mb::Telemetry tel;
            bool have = false;
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                tel = mb::readTelemetry (*fx);
                have = true;
            }
            const bool audible = have && std::max (tel.inputPeak, tel.outputPeak) > 1.0e-4f;
            const float tin = audible ? toLevel (tel.inputRms) : 0.0f;
            const float tout = audible ? toLevel (tel.outputRms) : 0.0f;
            const float tact = audible && std::isfinite (tel.driveActivity) ? juce::jlimit (0.0f, 1.0f, tel.driveActivity) : 0.0f;
            const bool wasLive = liveAudio;
            liveAudio = audible;
            const float a = audible ? 0.45f : 0.2f;
            const float pin = inLevel, pout = outLevel, pact = activity;
            inLevel += (tin - inLevel) * a;
            outLevel += (tout - outLevel) * a;
            activity += (tact - activity) * a;
            if (std::fabs (inLevel - pin) + std::fabs (outLevel - pout) + std::fabs (activity - pact) > 0.004f || wasLive != liveAudio)
                changed = true;
            if (animating())
            {
                phase += 0.05f;
                if (phase > 4000.0f)
                    phase -= 4000.0f;
                changed = true;
            }
            else if (std::fabs (phase - 0.8f) > 1.0e-4f)
            {
                phase = 0.8f;   // idle or reduced motion: the static, sampled pose
                changed = true;
            }
            lastTel = tel;
        }
        if (changed)
            repaint (map.rect (12.0f, 79.0f, 936.0f, 222.0f).expanded (2));
    }

    void MrBossView::lookAndFeelChanged()
    {
        syncControls();
        repaint();
    }

    void MrBossView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (*this);
    }

    void MrBossView::showScaleMenu (juce::Component& anchor)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set Current Size as Default");
        menu.addItem (1002, "Reset Default Size");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                            [safe = juce::Component::SafePointer<MrBossView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                {
                                    MrBossView::saveDefaultScale (safe->currentScale());
                                    safe->studio.setMessage ("Mr Boss: saved " + juce::String (juce::roundToInt (safe->currentScale() * 100.0f)) + "% as the default size for new windows.");
                                }
                                else if (result == 1002)
                                {
                                    MrBossView::resetDefaultScale();
                                    safe->studio.setMessage ("Mr Boss: default size for new windows reset to 100%. This window is unchanged.");
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrBossView::showHelp()
    {
        if (helpWindow() != nullptr)
        {
            helpWindow()->toFront (true);
            return;
        }
        const auto* guide = guides::find ("mr-boss");
        if (guide == nullptr)
        {
            studio.setMessage ("Mr Boss: the help guide is not available in this build.");
            return;
        }
        auto content = std::make_unique<HelpContent> (*guide);
        const auto area = activeMonitorArea (this);
        content->setSize (std::max (320, std::min (720, area.getWidth() - 80)), std::max (240, std::min (640, area.getHeight() - 120)));

        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Mr Boss - walkthroughs and tips";
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        helpWindow() = launchDialogOnActiveMonitor (o, this);
    }

    std::unique_ptr<juce::Component> MrBossView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-boss");
        if (guide == nullptr)
            return nullptr;
        auto content = std::make_unique<HelpContent> (*guide);
        content->setSize (width, height);
        return content;
    }

    void MrBossView::showAllControls()
    {
        if (rackWindow() != nullptr)
        {
            rackWindow()->toFront (true);
            return;
        }
        auto content = std::make_unique<Rack> (*this);
        content->setSize (460, space::lg * 2 + 6 * (36 + space::xs));

        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Mr Boss " + dotChar() + " All controls (6)";
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = false;
        rackWindow() = launchDialogOnActiveMonitor (o, this);
    }

    // -----------------------------------------------------------------------------------------
    void MrBossView::layoutAll()
    {
        const float W = static_cast<float> (getWidth()), H = static_cast<float> (getHeight());
        const float s = currentScale();
        const bool compact = scaleIsCompact (s);

        map = {};
        map.compact = compact;
        if (! compact)
        {
            map.s = s;
            map.ox = (W - static_cast<float> (baseWidth) * s) * 0.5f;
            map.oy = 0.0f;
            map.yTop = 0.0f;
            map.headerH = juce::roundToInt (79.0f * s);
        }
        else
        {
            const float bodyH = H - static_cast<float> (compactHeaderPx);
            const float bodyDesign = static_cast<float> (baseHeight - 79);
            const float cs = std::max (0.3f, std::min (W / static_cast<float> (baseWidth), bodyH / bodyDesign));
            map.s = cs;
            map.ox = (W - static_cast<float> (baseWidth) * cs) * 0.5f;
            map.yTop = 79.0f;
            map.oy = static_cast<float> (compactHeaderPx) + std::max (0.0f, (bodyH - bodyDesign * cs) * 0.5f);
            map.headerH = compactHeaderPx;
        }

        auto all = { prevBtn.get(), presetBtn.get(), nextBtn.get(), slotABtn.get(), slotBBtn.get(), copyBtn.get(), powerBtn.get(),
                     sizeBtn.get(), helpBtn.get(), osBtn.get(), controlsBtn.get() };
        for (auto* b : all)
            b->ui = map.s;
        for (auto& b : typeBtns)
            b->ui = map.s;

        if (! compact)
        {
            prevBtn->setBounds (map.rect (267.0f, 20.0f, 34.0f, 40.0f));
            presetBtn->setBounds (map.rect (305.0f, 20.0f, 315.0f, 40.0f));
            nextBtn->setBounds (map.rect (624.0f, 20.0f, 34.0f, 40.0f));
            slotABtn->setBounds (map.rect (684.0f, 23.0f, 38.0f, 34.0f));
            slotBBtn->setBounds (map.rect (725.0f, 23.0f, 38.0f, 34.0f));
            copyBtn->setBounds (map.rect (767.0f, 23.0f, 54.0f, 34.0f));
            powerBtn->setBounds (map.rect (838.0f, 20.0f, 99.0f, 40.0f));
            sizeBtn->setBounds (map.rect (838.0f, 62.0f, 58.0f, 16.0f));
            helpBtn->setBounds (map.rect (900.0f, 62.0f, 37.0f, 16.0f));
            for (auto* b : { sizeBtn.get(), helpBtn.get() })
                b->minPx = 8.0f;
        }
        else
        {
            const int y = 4, h = 22;
            int x = 24;
            auto put = [&] (Btn& b, int w) { b.ui = 0.8f; b.setBounds (x, y, w, h); x += w + 4; };
            put (*prevBtn, 22);
            put (*presetBtn, std::max (60, getWidth() - x - 270));
            put (*nextBtn, 22);
            put (*slotABtn, 22);
            put (*slotBBtn, 22);
            put (*copyBtn, 38);
            put (*powerBtn, 64);
            put (*sizeBtn, 46);
            put (*helpBtn, 22);
            for (auto* b : { sizeBtn.get(), helpBtn.get() })
                b->minPx = 8.0f;
        }

        for (int i = 0; i < 6; ++i)
            typeBtns[static_cast<size_t> (i)]->setBounds (map.rect (24.0f + static_cast<float> (i) * 84.0f, 460.0f, 78.0f, 34.0f));
        osBtn->setBounds (map.rect (542.0f, 460.0f, 82.0f, 34.0f));
        controlsBtn->setBounds (map.rect (632.0f, 460.0f, 134.0f, 34.0f));
        for (auto* b : { osBtn.get(), controlsBtn.get() })
            b->minPx = 7.5f;
        for (auto* b : { slotABtn.get(), slotBBtn.get(), copyBtn.get() })
            b->minPx = 8.0f;

        const std::array<Dial*, 4> dials { typeDial.get(), driveDial.get(), mixDial.get(), outDial.get() };
        for (size_t i = 0; i < dials.size(); ++i)
        {
            const float cx = 12.0f + 936.0f * (static_cast<float> (i) + 0.5f) / 4.0f;
            dials[i]->ui = map.s;
            dials[i]->setBounds (map.rect (cx - Dial::cellW * 0.5f, 312.0f, Dial::cellW, Dial::cellH));
        }

        if (resizeHandle != nullptr)
        {
            const int grip = std::max (24, juce::roundToInt (18.0f * s));
            resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
            resizeHandle->toFront (false);
        }
    }

    void MrBossView::resized()
    {
        layoutAll();
        syncControls();
    }

    // -----------------------------------------------------------------------------------------
    void MrBossView::paintHeader (juce::Graphics& g)
    {
        const bool on = ! bypassed;
        const auto bg = colour::panel;
        g.setColour (hiStroke (on, bg));
        if (! map.compact)
        {
            const std::array<float, 5> hs { 9.0f, 20.0f, 31.0f, 15.0f, 7.0f };
            for (size_t i = 0; i < hs.size(); ++i)
                g.drawLine (28.0f + static_cast<float> (i) * 5.0f, 40.0f - hs[i] * 0.5f, 28.0f + static_cast<float> (i) * 5.0f, 40.0f + hs[i] * 0.5f, 3.1f);
            g.setColour (colour::text);
            drawFit (g, "Mr Boss", { 65.0f, 12.0f, 196.0f, 28.0f }, juce::Justification::centredLeft, 22.0f, Weight::semibold, map.s, 10.0f, false, -0.03f);
            g.setColour (colour::textDim);
            drawFit (g, "Mid-Frequency Saturator & Sweetener", { 65.0f, 43.0f, 196.0f, 18.0f }, juce::Justification::centredLeft, 13.0f, Weight::medium, map.s, 8.0f);
        }
        else
        {
            const std::array<float, 5> hs { 5.0f, 11.0f, 16.0f, 8.0f, 4.0f };
            for (size_t i = 0; i < hs.size(); ++i)
            {
                const float x = 5.0f + static_cast<float> (i) * 3.4f;
                g.drawLine (x, 15.0f - hs[i] * 0.5f, x, 15.0f + hs[i] * 0.5f, 2.0f);
            }
        }
    }

    void MrBossView::paintResponsePlot (juce::Graphics& g, juce::Rectangle<float> r)
    {
        const bool on = ! bypassed;
        const int t = clampType (param (mb::typeIndex));
        const auto& ts = kShapes[static_cast<size_t> (t)];
        const float driveN = param (mb::driveIndex), mixN = param (mb::mixIndex);
        const float tm = animating() ? phase : 0.8f;
        const float lvl = (liveAudio || previewActive) ? 0.25f + 0.75f * outLevel : 0.6f;
        const auto bg = colour::canvas;
        const auto hs = hiStroke (on, bg);

        g.setColour (bg);
        g.fillRoundedRectangle (r, 9.0f);
        g.setColour (colour::line);
        g.drawRoundedRectangle (r.reduced (0.5f), 9.0f, 1.0f);

        const float gx1 = r.getX() + 22.0f, gx2 = r.getRight() - 22.0f, gy1 = r.getY() + 34.0f, gy2 = r.getBottom() - 26.0f;
        const float gh = gy2 - gy1, midY = gy1 + gh * 0.54f;
        g.setColour (colour::line);
        for (int i = 0; i <= 6; ++i)
        {
            const float x = gx1 + static_cast<float> (i) * (gx2 - gx1) / 6.0f;
            g.drawLine (x, gy1, x, gy2, 1.0f);
        }
        for (int i = 0; i <= 4; ++i)
        {
            const float y = gy1 + static_cast<float> (i) * gh / 4.0f;
            g.drawLine (gx1, y, gx2, y, 1.0f);
        }
        {
            juce::Path mid, dashed;
            mid.startNewSubPath (gx1, midY);
            mid.lineTo (gx2, midY);
            const float dashes[] { 4.0f, 4.0f };
            juce::PathStrokeType (1.1f).createDashedStroke (dashed, mid, dashes, 2);
            g.setColour (colour::lineStrong);
            g.fillPath (dashed);
        }

        // Highlighted mid target band.
        const float bx = gx1 + (gx2 - gx1) * ts.midF;
        g.setColour (hiFill (on).withAlpha (0.05f + driveN * 0.11f));
        g.fillRoundedRectangle (bx - (gx2 - gx1) * 0.16f, gy1 + 2.0f, (gx2 - gx1) * 0.32f, gh - 4.0f, 4.0f);

        // Spectral bars, moved by the real signal.
        g.setColour (colour::lineStrong.withAlpha (0.32f));
        for (int b = 0; b < 42; ++b)
        {
            const float u = static_cast<float> (b) / 41.0f;
            const float gauss = std::exp (-std::pow ((u - ts.midF) * 4.5f, 2.0f));
            float barH = 10.0f + 24.0f * gauss * (0.4f + driveN) + 7.0f * std::sin (static_cast<float> (b) * 1.7f + tm * 2.4f) * lvl
                         + 9.0f * std::sin (u * 3.14f) + 10.0f * activity * gauss;
            barH = juce::jlimit (4.0f, gh - 12.0f, barH);
            g.fillRoundedRectangle (gx1 + u * (gx2 - gx1 - 4.0f), gy2 - barH, 4.0f, barH, 1.0f);
        }

        // Live contour: the selected voicing's low / mid / high shaping scaled by Drive and Mix.
        const float scale = (0.28f + 0.72f * driveN) * mixN * (on ? 1.0f : 0.0f);
        auto resp = [&] (float u)
        {
            const float low = ts.low * 24.0f * std::pow (1.0f - u, 3.2f);
            const float mid = ts.mid * 34.0f * std::exp (-std::pow ((u - ts.midF) / 0.19f, 2.0f));
            const float high = ts.high * 26.0f * std::pow (u, 3.0f);
            return juce::jlimit (gy1 + 6.0f, gy2 - 6.0f, midY - (low + mid + high) * scale);
        };
        juce::Path curve;
        for (int i = 0; i <= 110; ++i)
        {
            const float u = static_cast<float> (i) / 110.0f;
            const float x = gx1 + u * (gx2 - gx1);
            if (i == 0)
                curve.startNewSubPath (x, resp (u));
            else
                curve.lineTo (x, resp (u));
        }
        g.setColour (hs);
        g.strokePath (curve, juce::PathStrokeType (2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (bg);
        g.fillEllipse (bx - 5.0f, resp (ts.midF) - 5.0f, 10.0f, 10.0f);
        g.setColour (hs);
        g.drawEllipse (bx - 5.0f, resp (ts.midF) - 5.0f, 10.0f, 10.0f, 2.3f);

        g.setColour (colour::textDim);
        const float headW = map.compact ? (gx2 - gx1) - 74.0f : 190.0f;
        drawFit (g, "MID-TARGETED RESPONSE", { gx1, r.getY() + 8.0f, headW, 18.0f }, juce::Justification::centredLeft, 12.0f, Weight::semibold, map.s, 7.0f, false, 0.07f);
        g.setColour (hiText (on, bg));
        const juce::String tag = map.compact ? juce::String (kTypeNames[static_cast<size_t> (t)]) : typeTag (t);
        drawFit (g, tag, { gx1 + headW + 6.0f, r.getY() + 8.0f, gx2 - gx1 - headW - 6.0f, 18.0f }, juce::Justification::centredRight, 12.0f, Weight::semibold, map.s, 7.0f);

        const char* axis[] { "20", "120", "500", "1.5k", "5k", "20k" };
        g.setColour (colour::textDim);
        for (int i = 0; i < 6; ++i)
        {
            const float x = gx1 + static_cast<float> (i) * (gx2 - gx1) / 5.0f;
            drawFit (g, axis[i], { x - 24.0f, r.getBottom() - 20.0f, 48.0f, 15.0f }, juce::Justification::centred, 11.0f, Weight::medium, map.s, 7.5f, true);
        }
    }

    void MrBossView::paintTransferPlot (juce::Graphics& g, juce::Rectangle<float> r)
    {
        const bool on = ! bypassed;
        const int t = clampType (param (mb::typeIndex));
        const auto& ts = kShapes[static_cast<size_t> (t)];
        const float driveN = param (mb::driveIndex), mixN = param (mb::mixIndex);
        const float tm = animating() ? phase : 0.8f;
        const auto bg = colour::canvas;
        const auto hs = hiStroke (on, bg);

        g.setColour (bg);
        g.fillRoundedRectangle (r, 9.0f);
        g.setColour (colour::line);
        g.drawRoundedRectangle (r.reduced (0.5f), 9.0f, 1.0f);

        const float tx1 = r.getX() + 20.0f, tx2 = r.getX() + std::min (182.0f, r.getWidth() * 0.44f);
        const float ty1 = r.getY() + 36.0f, ty2 = r.getBottom() - 22.0f;
        g.setColour (colour::line);
        for (int i = 0; i <= 4; ++i)
        {
            const float fx = tx1 + static_cast<float> (i) * (tx2 - tx1) / 4.0f;
            const float fy = ty1 + static_cast<float> (i) * (ty2 - ty1) / 4.0f;
            g.drawLine (fx, ty1, fx, ty2, 1.0f);
            g.drawLine (tx1, fy, tx2, fy, 1.0f);
        }
        {
            juce::Path diag, dashed;
            diag.startNewSubPath (tx1, ty2);
            diag.lineTo (tx2, ty1);
            const float dashes[] { 3.0f, 3.0f };
            juce::PathStrokeType (1.2f).createDashedStroke (dashed, diag, dashes, 2);
            g.setColour (colour::lineStrong);
            g.fillPath (dashed);
        }

        const float kDrive = 1.0f + driveN * 4.2f * (on ? 1.0f : 0.0f);
        const float tk = std::tanh (kDrive);
        juce::Path tc;
        for (int i = 0; i <= 80; ++i)
        {
            const float u = static_cast<float> (i) / 80.0f;
            const float sIn = (u - 0.5f) * 2.0f;
            const float sat = std::tanh ((sIn + ts.asym * 0.25f * sIn * sIn) * kDrive) / tk;
            const float yOut = sIn * (1.0f - mixN) + sat * mixN;
            const float x = tx1 + u * (tx2 - tx1);
            const float y = (ty1 + ty2) * 0.5f - yOut * ((ty2 - ty1) * 0.5f - 6.0f);
            if (i == 0)
                tc.startNewSubPath (x, y);
            else
                tc.lineTo (x, y);
        }
        g.setColour (hs);
        g.strokePath (tc, juce::PathStrokeType (2.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Dry (ring) versus saturated (accent) waveform; its size follows the live input level.
        const float wx1 = tx2 + 22.0f, wx2 = r.getRight() - 20.0f, wyMid = (ty1 + ty2) * 0.5f, amp = (ty2 - ty1) * 0.40f;
        const float lvIn = (liveAudio || previewActive) ? 0.35f + 0.65f * inLevel : 1.0f;
        g.setColour (colour::line);
        g.drawLine (wx1, wyMid, wx2, wyMid, 1.0f);
        juce::Path dry, wet;
        for (int i = 0; i <= 90; ++i)
        {
            const float u = static_cast<float> (i) / 90.0f;
            const float x = wx1 + u * (wx2 - wx1);
            const float sIn = lvIn * std::sin (u * 18.0f + tm * 2.5f);
            const float sat = std::tanh ((sIn + ts.asym * 0.22f * sIn * sIn) * kDrive) / std::tanh (std::max (1.0f, kDrive));
            const float outW = on ? (sIn * (1.0f - mixN) + sat * mixN) : sIn;
            const float yd = wyMid - amp * 0.88f * sIn, yw = wyMid - amp * 0.85f * outW;
            if (i == 0)
            {
                dry.startNewSubPath (x, yd);
                wet.startNewSubPath (x, yw);
            }
            else
            {
                dry.lineTo (x, yd);
                wet.lineTo (x, yw);
            }
        }
        g.setColour (colour::lineStrong);
        g.strokePath (dry, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (hs);
        g.strokePath (wet, juce::PathStrokeType (2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        const float harmW = map.compact ? 86.0f : 84.0f;
        g.setColour (colour::textDim);
        drawFit (g, "TRANSFER", { tx1, r.getY() + 8.0f, wx1 - tx1 - 6.0f, 18.0f }, juce::Justification::centredLeft, 12.0f, Weight::semibold, map.s, 7.0f, false, 0.07f);
        drawFit (g, "HARMONICS", { wx1, r.getY() + 8.0f, harmW, 18.0f }, juce::Justification::centredLeft, 12.0f, Weight::semibold, map.s, 7.0f, false, 0.07f);
        g.setColour (hiText (on, bg));
        const juce::String readout = on ? juce::String (juce::roundToInt (driveN * 100.0f)) + (map.compact ? "%" : "% DRIVE") : juce::String ("BYPASSED");
        drawFit (g, readout, { wx1 + harmW + 4.0f, r.getY() + 8.0f, wx2 - wx1 - harmW - 4.0f, 18.0f }, juce::Justification::centredRight, 12.0f, Weight::semibold, map.s, 7.0f, true);
    }

    void MrBossView::paintBody (juce::Graphics& g, float)
    {
        g.setColour (colour::raised);
        g.fillRoundedRectangle (12.0f, 79.0f, 936.0f, 222.0f, 12.0f);
        g.fillRoundedRectangle (12.0f, 311.0f, 936.0f, 132.0f, 12.0f);

        paintResponsePlot (g, { 28.0f, 94.0f, 518.0f, 192.0f });
        paintTransferPlot (g, { 560.0f, 94.0f, 372.0f, 192.0f });

        g.setColour (colour::line);
        for (int i = 1; i < 4; ++i)
            g.drawLine (12.0f + static_cast<float> (i) * 234.0f, 336.0f, 12.0f + static_cast<float> (i) * 234.0f, 418.0f, 1.0f);

        g.setColour (colour::textDim);
        drawFit (g, "Color " + dotChar() + " Native", { 772.0f, 466.0f, 160.0f, 22.0f }, juce::Justification::centredRight, 14.0f, Weight::medium, map.s, 7.5f);
    }

    void MrBossView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);
        const float W = static_cast<float> (getWidth()), H = static_cast<float> (getHeight());
        if (! map.compact)
        {
            g.saveState();
            g.addTransform (juce::AffineTransform::scale (map.s).translated (map.ox, 0.0f));
            g.setColour (colour::panel);
            g.fillRoundedRectangle (1.0f, 1.0f, 958.0f, static_cast<float> (baseHeight) - 2.0f, 19.0f);
            g.setColour (colour::line);
            g.drawRoundedRectangle (1.5f, 1.5f, 957.0f, static_cast<float> (baseHeight) - 3.0f, 19.0f, 1.0f);
            paintHeader (g);
            paintBody (g, map.s);
            g.restoreState();
        }
        else
        {
            g.setColour (colour::panel);
            g.fillRoundedRectangle (0.5f, 0.5f, W - 1.0f, H - 1.0f, 10.0f);
            g.setColour (colour::line);
            g.drawRoundedRectangle (0.5f, 0.5f, W - 1.0f, H - 1.0f, 10.0f, 1.0f);
            paintHeader (g);
            g.saveState();
            g.addTransform (juce::AffineTransform::scale (map.s).translated (map.ox, map.oy - map.yTop * map.s));
            paintBody (g, map.s);
            g.restoreState();
        }
    }

    void MrBossView::paintOverChildren (juce::Graphics& g)
    {
        if (! draggingScale)
            return;
        const auto badge = juce::Rectangle<float> (static_cast<float> (getWidth()) - 84.0f, static_cast<float> (getHeight()) - 34.0f, 56.0f, 20.0f);
        g.setColour (colour::accent);
        g.fillRoundedRectangle (badge, ui::size::radiusSmall);
        g.setColour (textOnColour (colour::accent));
        g.setFont (monoFont (10.0f));
        g.drawText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%", badge.toNearestInt(), juce::Justification::centred, false);
    }
}
