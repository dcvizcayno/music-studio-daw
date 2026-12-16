#include "MrBritieView.h"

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
#include <initializer_list>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ms::app
{
    using namespace ui;
    namespace mb = dsp::mrBritie;

    namespace
    {
        constexpr float piF = juce::MathConstants<float>::pi;
        constexpr float rotaryStart = piF * 1.25f;   // 7:30
        constexpr float rotaryEnd = piF * 2.75f;     // 4:30

        // Design geometry (base units at 100%): three module cards in signal order.
        constexpr float colX[3] = { 12.0f, 246.0f, 532.0f };
        constexpr float colW[3] = { 224.0f, 276.0f, 396.0f };
        constexpr float cardTop = 10.0f;
        constexpr float cardH = 376.0f;
        constexpr float paneDesignH = 398.0f;
        constexpr float compactScale = 1.0f;
        constexpr float headerBase = 42.0f;

        [[nodiscard]] float fs (float height, float s) noexcept { return std::max (8.5f, height * s); }

        [[nodiscard]] const dsp::ParamSpec* specAt (int i)
        {
            const auto& sp = mb::specs();
            return (i >= 0 && static_cast<size_t> (i) < sp.size()) ? &sp[static_cast<size_t> (i)] : nullptr;
        }

        /** SC-02: every value read from a song or preset is finite and inside the spec range. */
        [[nodiscard]] float sanitize (int i, float v)
        {
            const auto* sp = specAt (i);
            if (sp == nullptr)
                return 0.0f;
            if (! std::isfinite (v))
                v = sp->defaultValue;
            return juce::jlimit (sp->min, sp->max, v);
        }

        [[nodiscard]] float finiteOr (float v, float lo, float hi, float fallback) noexcept
        {
            return std::isfinite (v) ? juce::jlimit (lo, hi, v) : fallback;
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

        [[nodiscard]] std::map<std::string, float> defaultParamMap()
        {
            std::map<std::string, float> out;
            for (const auto& sp : mb::specs())
                out[sp.id] = sp.defaultValue;
            return out;
        }

        [[nodiscard]] bool paramsEqual (const std::map<std::string, float>& a, const std::map<std::string, float>& b)
        {
            for (const auto& sp : mb::specs())
            {
                const auto ia = a.find (sp.id);
                const auto ib = b.find (sp.id);
                const float va = (ia != a.end()) ? ia->second : sp.defaultValue;
                const float vb = (ib != b.end()) ? ib->second : sp.defaultValue;
                if (std::fabs (va - vb) > 1.0e-3f * std::max (1.0f, std::fabs (vb)))
                    return false;
            }
            return true;
        }

        [[nodiscard]] juce::String formatValue (int idx, float v)
        {
            const auto* sp = specAt (idx);
            if (sp == nullptr)
                return {};
            if (dsp::choiceCount (*sp) > 0)
                return juce::String::fromUTF8 (dsp::choiceName (*sp, v).c_str());
            const std::string_view unit (sp->unit);
            if (unit == "%")
                return juce::String (juce::roundToInt (v * 100.0f)) + "%";
            return juce::String (v > 0.049f ? "+" : "") + juce::String (v, 1) + " dB";
        }

        /** Calibration context for the threshold knobs (0 dBr = -18 dBFS). */
        [[nodiscard]] juce::String calibrationTip (int idx, float v)
        {
            if (idx == mb::limThreshIndex)
            {
                const float dbr = 15.0f - 0.5f * std::round (v);
                return juce::String (" (") + juce::String (dbr + mb::kRefZeroDbrDbfs, 1) + " dBFS peak; clockwise = more limiting)";
            }
            if (idx == mb::compThreshIndex)
            {
                const float dbr = 10.0f - 2.0f * std::round (v);
                return juce::String (" (") + juce::String (dbr + mb::kRefZeroDbrDbfs, 1) + " dBFS peak; clockwise = more compression)";
            }
            return {};
        }

        [[nodiscard]] juce::Rectangle<float> dialRect (float cx, float cy, float d)
        {
            return { cx - 31.0f, cy - d * 0.5f - 13.0f, 62.0f, d + 27.0f };
        }

        [[nodiscard]] juce::Point<float> onCircle (float cx, float cy, float r, float angleRad) noexcept
        {
            return { cx + r * std::sin (angleRad), cy - r * std::cos (angleRad) };
        }

        struct Scaled
        {
            virtual ~Scaled() = default;
            float ui = 1.0f;
            float gfx = 1.0f;   ///< opacity of the drawn graphics only; text always keeps full strength (AA contrast)
        };
    }

    // =========================================================================================
    /** Rotary control for one parameter: continuous or stepped, keyboard + pointer operable. */
    struct MrBritieView::Dial final : public juce::Component, public juce::SettableTooltipClient, public Scaled
    {
        Dial (MrBritieView& o, int paramIndex, const juce::String& labelText, const juce::Colour& token, float dia)
            : owner (o), index (paramIndex), label (labelText), fill (&token), diameter (dia)
        {
            if (const auto* sp = specAt (index))
            {
                lo = sp->min;
                hi = sp->max;
                def = sp->defaultValue;
                stepped = dsp::choiceCount (*sp) > 0;
                fullName = juce::String::fromUTF8 (sp->name);
            }
            bipolar = ! stepped && lo < 0.0f && hi > 0.0f;
            fineStep = stepped ? 1.0f : ((hi - lo) <= 1.01f ? 0.01f : 0.5f);
            value = def;
            setWantsKeyboardFocus (true);
            setTitle (label);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            updateTip();
        }

        [[nodiscard]] bool isDragging() const noexcept { return dragging; }
        void setNote (const juce::String& n) { if (note != n) { note = n; updateTip(); } }

        void setValue (float v, bool notify)
        {
            v = juce::jlimit (lo, hi, std::isfinite (v) ? v : def);
            if (stepped)
                v = std::round (v);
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
            const float s = ui;
            const auto b = getLocalBounds().toFloat();
            const float d = diameter * s;
            const float labelH = 12.0f * s;
            const juce::Rectangle<float> knob (b.getCentreX() - d * 0.5f, b.getY() + labelH + s, d, d);

            g.setColour (colour::textDim);
            g.setFont (font (fs (9.0f, s), Weight::semibold));
            g.drawText (label, b.withHeight (labelH).toNearestInt(), juce::Justification::centred, true);
            if (gfx < 0.999f)
                g.beginTransparencyLayer (gfx);

            const float cx = knob.getCentreX(), cy = knob.getCentreY();
            const float rr = d * 0.5f - 2.5f * s;
            const float norm = hi > lo ? juce::jlimit (0.0f, 1.0f, (value - lo) / (hi - lo)) : 0.0f;
            const float ang = rotaryStart + norm * (rotaryEnd - rotaryStart);
            const float thick = std::max (2.0f, 3.0f * s);

            juce::Path track;
            track.addCentredArc (cx, cy, rr, rr, 0.0f, rotaryStart, rotaryEnd, true);
            g.setColour (colour::lineStrong);
            g.strokePath (track, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            const float from = bipolar ? (rotaryStart + rotaryEnd) * 0.5f : rotaryStart;
            if (std::fabs (ang - from) > 0.005f)
            {
                juce::Path arc;
                arc.addCentredArc (cx, cy, rr, rr, 0.0f, std::min (from, ang), std::max (from, ang), true);
                g.setColour (*fill);
                g.strokePath (arc, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            if (stepped && hi > lo)
            {
                g.setColour (colour::textDim);
                const int n = juce::roundToInt (hi - lo);
                for (int i = 0; i <= n; ++i)
                {
                    const auto p = onCircle (cx, cy, rr, rotaryStart + (rotaryEnd - rotaryStart) * static_cast<float> (i) / static_cast<float> (n));
                    g.fillEllipse (p.x - 1.1f * s, p.y - 1.1f * s, 2.2f * s, 2.2f * s);
                }
            }
            else if (bipolar)
            {
                const auto p = onCircle (cx, cy, rr + 2.5f * s, (rotaryStart + rotaryEnd) * 0.5f);
                g.setColour (colour::textDim);
                g.fillEllipse (p.x - 1.1f * s, p.y - 1.1f * s, 2.2f * s, 2.2f * s);
            }

            const auto cap = knob.reduced (5.0f * s);
            g.setColour (colour::control);
            g.fillEllipse (cap);
            g.setColour (colour::line);
            g.drawEllipse (cap, 1.0f);
            const auto p0 = onCircle (cx, cy, cap.getWidth() * 0.18f, ang);
            const auto p1 = onCircle (cx, cy, cap.getWidth() * 0.5f - 1.5f * s, ang);
            g.setColour (colour::text);
            g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (1.6f, 2.0f * s));

            if (gfx < 0.999f)
                g.endTransparencyLayer();
            g.setColour (colour::text);
            g.setFont (monoFont (fs (9.5f, s)));
            g.drawText (formatValue (index, value),
                        juce::Rectangle<float> (b.getX(), knob.getBottom() + 1.0f * s, b.getWidth(), 14.0f * s).toNearestInt(),
                        juce::Justification::centred, true);

            if (hasKeyboardFocus (true))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (b.reduced (1.0f), ui::size::radiusSmall * s, 2.0f);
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
            const float perFull = e.mods.isShiftDown() ? 1800.0f : 180.0f;   // Shift = fine drag
            dragNorm = juce::jlimit (0.0f, 1.0f, dragNorm + (lastY - e.position.y) / perFull);
            lastY = e.position.y;
            float v = lo + dragNorm * (hi - lo);
            if (stepped)
                v = std::round (v);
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

        bool keyPressed (const juce::KeyPress& k) override
        {
            const float step = stepped ? 1.0f : (k.getModifiers().isShiftDown() ? fineStep * 0.2f : fineStep);
            if (k.getKeyCode() == juce::KeyPress::upKey || k.getKeyCode() == juce::KeyPress::rightKey)
                return commit (value + step);
            if (k.getKeyCode() == juce::KeyPress::downKey || k.getKeyCode() == juce::KeyPress::leftKey)
                return commit (value - step);
            if (k.getKeyCode() == juce::KeyPress::pageUpKey)
                return commit (value + 5.0f * step);
            if (k.getKeyCode() == juce::KeyPress::pageDownKey)
                return commit (value - 5.0f * step);
            if (k.getKeyCode() == juce::KeyPress::homeKey)
                return commit (lo);
            if (k.getKeyCode() == juce::KeyPress::endKey)
                return commit (hi);
            if (k.getKeyCode() == juce::KeyPress::backspaceKey || k.getKeyCode() == juce::KeyPress::deleteKey)
                return commit (def);
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrBritieView& owner;
        int index;
        juce::String label, fullName, note;
        const juce::Colour* fill;
        float diameter;

    private:
        bool commit (float v)
        {
            v = juce::jlimit (lo, hi, v);
            if (stepped)
                v = std::round (v);
            if (std::fabs (v - value) < 1.0e-6f)
                return true;
            owner.beginGesture (index, true);
            setValue (v, true);
            owner.beginGesture (index, false);
            return true;
        }

        void updateTip()
        {
            setTooltip (fullName + ": " + formatValue (index, value) + calibrationTip (index, value)
                        + (note.isNotEmpty() ? (". " + note) : juce::String())
                        + ". Arrows or drag to change, Shift for fine, double-click resets.");
            setDescription (formatValue (index, value));
        }

        float lo = 0.0f, hi = 1.0f, def = 0.0f, value = 0.0f, fineStep = 0.5f, dragNorm = 0.0f, lastY = 0.0f;
        bool stepped = false, bipolar = false, dragging = false, gestureOpen = false;
    };

    // =========================================================================================
    /** Toggle pill. Semantic colours are always drawn as tint + border + dot with `text` ink, so the
        label keeps AA contrast on every look; solid fills use the matching on-colour token. */
    struct MrBritieView::Pill final : public juce::Button, public Scaled
    {
        enum class Style { tint, accent, os, over };

        Pill (const juce::String& labelText, Style st, const juce::Colour& token)
            : juce::Button (labelText), style (st), tone (&token)
        {
            setClickingTogglesState (false);
            setWantsKeyboardFocus (true);
            setTitle (labelText);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void setOn (bool on) { if (getToggleState() != on) { setToggleState (on, juce::dontSendNotification); repaint(); } }
        void setBase (const juce::String& tip) { base = tip; setTooltip (tip); }
        void setNote (const juce::String& n) { setTooltip (n.isNotEmpty() ? (base + " " + n) : base); }
        void setLabels (const juce::String& onText, const juce::String& offText) { textOn = onText; textOff = offText; }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const float s = ui;
            const bool on = getToggleState();
            const auto r = getLocalBounds().toFloat().reduced (1.0f);
            const float rad = ui::size::radiusSmall * s;
            const auto idle = down ? colour::controlDown : (highlighted ? colour::controlHover : colour::control);
            const juce::Colour& tone0 = *tone;
            const float layerAlpha = (style == Style::accent) ? 1.0f : gfx;
            if (layerAlpha < 0.999f)
                g.beginTransparencyLayer (layerAlpha);

            juce::Colour border = highlighted ? colour::lineStrong : colour::line;
            juce::Colour ink = on ? colour::text : colour::textDim;
            float borderW = 1.0f;
            bool dot = false;
            juce::Colour dotColour = tone0;

            g.setColour (idle);
            g.fillRoundedRectangle (r, rad);

            switch (style)
            {
                case Style::tint:
                    if (on)
                    {
                        g.setColour (tone0.withAlpha (0.18f));
                        g.fillRoundedRectangle (r, rad);
                        border = tone0;
                        borderW = 1.2f;
                        dot = true;
                    }
                    break;
                case Style::accent:
                    if (on)
                    {
                        g.setColour (down ? colour::accent.darker (0.12f) : colour::accent);
                        g.fillRoundedRectangle (r, rad);
                        border = colour::accent;
                        ink = colour::onAccent;
                    }
                    else
                    {
                        border = colour::lineStrong;
                        ink = colour::text;
                    }
                    break;
                case Style::os:
                {
                    const auto& tint = on ? colour::danger : colour::success;
                    g.setColour (tint.withAlpha (on ? 0.20f : 0.16f));
                    g.fillRoundedRectangle (r, rad);
                    border = tint;
                    borderW = on ? 1.6f : 1.2f;
                    dotColour = tint;
                    ink = colour::text;
                    dot = true;
                    break;
                }
                case Style::over:
                    if (on)
                    {
                        g.setColour (colour::danger);
                        g.fillRoundedRectangle (r, rad);
                        border = colour::danger;
                        ink = juce::Colour (textOnColour (colour::danger));
                    }
                    else
                    {
                        border = colour::hairline;
                        ink = colour::textDim;
                    }
                    break;
            }

            g.setColour (border);
            g.drawRoundedRectangle (r, rad, borderW * std::max (1.0f, s));

            auto textArea = r.reduced (3.0f * s, 0.0f);
            if (dot)
            {
                const float dr = 4.0f * s;
                g.setColour (dotColour);
                g.fillEllipse (r.getX() + 6.0f * s, r.getCentreY() - dr * 0.5f, dr, dr);
                textArea = textArea.withTrimmedLeft (10.0f * s);
            }

            if (layerAlpha < 0.999f)
                g.endTransparencyLayer();

            const auto shownText = (style == Style::os || style == Style::over || style == Style::tint || style == Style::accent)
                                  ? (on && textOn.isNotEmpty() ? textOn : (! on && textOff.isNotEmpty() ? textOff : getButtonText()))
                                  : getButtonText();
            g.setColour (ink);
            g.setFont (font (fs (style == Style::os ? 9.0f : 9.5f, s), Weight::semibold));
            g.drawText (shownText, textArea.toNearestInt(), juce::Justification::centred, true);

            if (hasKeyboardFocus (true))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), rad + 1.0f, 2.0f);
            }
        }

        void focusGained (FocusChangeType t) override { juce::Button::focusGained (t); repaint(); }
        void focusLost (FocusChangeType t) override { juce::Button::focusLost (t); repaint(); }

    private:
        Style style;
        const juce::Colour* tone;
        juce::String base, textOn, textOff;
    };

    // =========================================================================================
    /** Needle meter for wet gain reduction: 0 dB at the right, deflecting left up to -20 dB. */
    struct MrBritieView::GrMeter final : public juce::Component, public juce::SettableTooltipClient, public Scaled
    {
        GrMeter (const juce::String& titleText, const juce::Colour& dotToken) : title (titleText), dotTone (&dotToken)
        {
            setTitle (titleText + " wet gain reduction");
        }

        void setReading (float grDb, bool byp)
        {
            if (std::fabs (grDb - shown) > 0.004f || byp != bypassedFlag)
            {
                shown = grDb;
                bypassedFlag = byp;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const float s = ui;
            const auto b = getLocalBounds().toFloat();
            drawSunkenField (g, b);
            const auto face = b.reduced (1.0f);
            g.setColour (colour::meterTrack);
            g.fillRoundedRectangle (face, ui::size::radiusSmall * s);
            const juce::Colour ink = textOnColour (colour::meterTrack);

            const float dotR = 5.0f * s;
            g.setColour (*dotTone);
            g.fillEllipse (b.getX() + 7.0f * s, b.getY() + 7.0f * s - dotR * 0.5f, dotR, dotR);
            g.setColour (ink);
            g.setFont (font (fs (9.0f, s), Weight::semibold));
            g.drawText (title, juce::Rectangle<float> (b.getX() + 15.0f * s, b.getY() + 1.0f * s, 78.0f * s, 12.0f * s).toNearestInt(),
                        juce::Justification::centredLeft, true);
            g.setColour (ink.withAlpha (0.75f));
            g.drawText ("WET GR", juce::Rectangle<float> (b.getRight() - 50.0f * s, b.getY() + 1.0f * s, 44.0f * s, 12.0f * s).toNearestInt(),
                        juce::Justification::centredRight, true);

            const float cx = b.getX() + 73.0f * s, cy = b.getY() + 76.0f * s, R = 38.0f * s;
            auto angleFor = [] (float gr) { return juce::degreesToRadians (50.0f - gr * 5.0f); };

            auto zone = [&] (float grA, float grB, const juce::Colour& c)
            {
                juce::Path p;
                p.addCentredArc (cx, cy, R, R, 0.0f, angleFor (grB), angleFor (grA), true);
                g.setColour (c);
                g.strokePath (p, juce::PathStrokeType (std::max (2.0f, 4.0f * s)));
            };
            zone (0.0f, 4.0f, colour::meterLow);
            zone (4.0f, 10.0f, colour::warning);
            zone (10.0f, 20.0f, colour::meterHigh);

            g.setColour (ink.withAlpha (0.8f));
            for (int d = 0; d <= 20; ++d)
            {
                const float len = (d % 5 == 0 ? 6.0f : 3.0f) * s;
                const auto a = onCircle (cx, cy, R + 3.0f * s, angleFor (static_cast<float> (d)));
                const auto c = onCircle (cx, cy, R + 3.0f * s + len, angleFor (static_cast<float> (d)));
                g.drawLine (a.x, a.y, c.x, c.y, 1.0f);
            }
            g.setFont (monoFont (fs (8.5f, s)));
            for (int d = 0; d <= 20; d += 5)
            {
                const auto t = onCircle (cx, cy, R + 15.0f * s, angleFor (static_cast<float> (d)));
                g.drawText (d == 0 ? juce::String ("0") : ("-" + juce::String (d)),
                            juce::Rectangle<float> (t.x - 11.0f * s, t.y - 5.0f * s, 22.0f * s, 10.0f * s).toNearestInt(),
                            juce::Justification::centred, false);
            }

            const float gr = juce::jlimit (0.0f, 20.0f, shown);
            const auto tip = onCircle (cx, cy, R + 2.0f * s, angleFor (gr));
            g.setColour (ink);
            g.drawLine (cx, cy, tip.x, tip.y, std::max (1.5f, 1.8f * s));
            g.fillEllipse (cx - 3.5f * s, cy - 3.5f * s, 7.0f * s, 7.0f * s);

            g.setFont (monoFont (fs (10.0f, s)));
            const auto reading = bypassedFlag ? juce::String ("0.0 dB (BYP)")
                                              : (gr < 0.05f ? juce::String ("0.0 dB") : ("-" + juce::String (gr, 1) + " dB"));
            g.drawText (reading, juce::Rectangle<float> (b.getX(), cy + 5.0f * s, b.getWidth(), 14.0f * s).toNearestInt(),
                        juce::Justification::centred, true);
        }

    private:
        juce::String title;
        const juce::Colour* dotTone;
        float shown = 0.0f;
        bool bypassedFlag = false;
    };

    // =========================================================================================
    /** Compact stereo-summed IN / OUT peak bars. */
    struct MrBritieView::IoMeter final : public juce::Component, public juce::SettableTooltipClient, public Scaled
    {
        IoMeter()
        {
            setTooltip ("Peak level at the insert input (IN) and output (OUT) in dBFS");
            setTitle ("Input and output level");
        }

        void setLevels (float inDb, float outDb)
        {
            if (std::fabs (inDb - inShown) > 0.2f || std::fabs (outDb - outShown) > 0.2f)
            {
                inShown = inDb;
                outShown = outDb;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const float s = ui;
            const auto b = getLocalBounds().toFloat();
            const float barH = b.getHeight() - 16.0f * s;
            drawBar (g, { b.getX() + 7.0f * s, b.getY() + 2.0f * s, 22.0f * s, barH }, inShown);
            drawBar (g, { b.getX() + 43.0f * s, b.getY() + 2.0f * s, 22.0f * s, barH }, outShown);
            g.setColour (colour::textDim);
            g.setFont (font (fs (8.5f, s), Weight::semibold));
            g.drawText ("IN", juce::Rectangle<float> (b.getX() + 2.0f * s, b.getBottom() - 13.0f * s, 32.0f * s, 12.0f * s).toNearestInt(), juce::Justification::centred, false);
            g.drawText ("OUT", juce::Rectangle<float> (b.getX() + 38.0f * s, b.getBottom() - 13.0f * s, 32.0f * s, 12.0f * s).toNearestInt(), juce::Justification::centred, false);
        }

    private:
        static float position (float db) noexcept { return juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 63.0f); }

        void drawBar (juce::Graphics& g, juce::Rectangle<float> r, float db) const
        {
            g.setColour (colour::meterTrack);
            g.fillRoundedRectangle (r, 2.0f);
            const float p = position (db);
            const float p1 = position (-18.0f), p2 = position (-6.0f);
            auto seg = [&] (float a, float c, const juce::Colour& col)
            {
                if (c <= a)
                    return;
                g.setColour (col);
                g.fillRect (juce::Rectangle<float> (r.getX() + 1.0f, r.getBottom() - c * r.getHeight(), r.getWidth() - 2.0f, (c - a) * r.getHeight()));
            };
            seg (0.0f, std::min (p, p1), colour::meterLow);
            seg (p1, std::min (p, p2), colour::meterMid);
            seg (p2, p, colour::meterHigh);
        }

        float inShown = -96.0f, outShown = -96.0f;
    };

    // =========================================================================================
    struct MrBritieView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrBritieView& o) : owner (o)
        {
            setTooltip ("Drag to resize (50% - 200%). Double-click resets to 100%. Right-click for sizes.");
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrBritieView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrBritieView::baseHeight);
            const float next = MrBritieView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrBritieView::defaultScale);
        }

        MrBritieView& owner;
        bool hovering = false, dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================================
    /** All module controls and the static module artwork. Lives inside the bounded viewport. */
    struct MrBritieView::Pane final : public juce::Component
    {
        using Style = Pill::Style;

        explicit Pane (MrBritieView& o) : owner (o)
        {
            setOpaque (true);
            setWantsKeyboardFocus (false);

            // ---- Preamp (section 0)
            addPill (viaPill, 0, 64, 5, 40, 24, "Via preamp: ON inserts the preamp ahead of Channel; OFF is Direct (preamp skipped).", mb::viaPreampIndex);
            addPill (preOsPill, 0, 108, 5, 108, 24, "Preamp oversampling (green 1x NORMAL, red 4x OS for smoother amp colour; costs more CPU).", mb::preOsIndex);
            addPill (ampPill, 0, 16, 54, 58, 24, "AMP IN: the preamp's gain and colour stage. Filters, phase and OUTPUT work with AMP off.", mb::preAmpInIndex);
            addPill (micPill, 0, 80, 54, 74, 24, "Preamp input type: LINE (cleaner) or MIC (richer coloration at the same level).", mb::preMicIndex);
            addPill (phasePill, 0, 160, 54, 50, 24, "Polarity invert for both channels while the preamp path is in use.", mb::prePhaseIndex);
            addDial (preGain, 0, dialRect (60.0f, 140.0f, 48.0f));
            addDial (preOutput, 0, dialRect (164.0f, 140.0f, 48.0f));
            addPill (filtPill, 0, 16, 240, 84, 24, "FILTERS IN: the preamp's HPF and LPF (12 dB/oct). Independent of AMP IN.", mb::preFiltersInIndex);
            addDial (preHpf, 0, dialRect (60.0f, 306.0f, 44.0f));
            addDial (preLpf, 0, dialRect (164.0f, 306.0f, 44.0f));

            // ---- Channel (section 1)
            addPill (chInPill, 1, 112, 5, 44, 24, "Channel IN: engages the channel amp, filter, EQ and TRIM. BYP skips all of them.", mb::chInIndex);
            addPill (chOsPill, 1, 160, 5, 108, 24, "Channel oversampling (green 1x NORMAL, red 4x OS; costs more CPU).", mb::chOsIndex);
            addDial (chHigh, 1, dialRect (206.0f, 78.0f, 40.0f));
            addDial (chMidFreq, 1, dialRect (74.0f, 158.0f, 40.0f));
            addDial (chMidGain, 1, dialRect (206.0f, 158.0f, 40.0f));
            addDial (chLowFreq, 1, dialRect (74.0f, 238.0f, 40.0f));
            addDial (chLowGain, 1, dialRect (206.0f, 238.0f, 40.0f));
            addPill (chMicPill, 1, 10, 311, 58, 26, "Channel input type: LINE or MIC. Independent of the preamp's setting.", mb::chMicIndex);
            addDial (chGain, 1, dialRect (108.0f, 324.0f, 38.0f));
            addDial (chHpf, 1, dialRect (176.0f, 324.0f, 38.0f));
            addDial (chTrim, 1, dialRect (240.0f, 324.0f, 38.0f));

            // ---- Dynamics (section 2)
            addPill (dynInPill, 2, 232, 5, 44, 24, "Dynamics IN: compressor, limiter, MIX and final GAIN. BYP skips all four.", mb::dynInIndex);
            addPill (dynOsPill, 2, 280, 5, 108, 24, "Dynamics oversampling (green 1x NORMAL, red 4x OS; costs more CPU).", mb::dynOsIndex);
            add (compMeter, compMeter, 2, { 8.0f, 40.0f, 146.0f, 96.0f });
            add (limMeter, limMeter, 2, { 162.0f, 40.0f, 146.0f, 96.0f });
            add (ioMeter, ioMeter, 2, { 316.0f, 40.0f, 72.0f, 68.0f });
            add (overPill, overPill, 2, { 322.0f, 110.0f, 60.0f, 24.0f });
            overPill.setBase ("Output reached 0 dBFS or above. MIX (dry blend) and the final GAIN come after the limiter, so they can exceed its threshold. Click to clear.");
            overPill.setLabels ("OVER", "CLIP");
            compMeter.setTooltip ("Compressor gain reduction on the wet path, 0 to 20 dB. MIX is not included.");
            limMeter.setTooltip ("Limiter gain reduction on the wet path, 0 to 20 dB. MIX is not included.");
            overPill.onClick = [this] { owner.clearOverload(); };
            addDial (limThresh, 2, dialRect (48.0f, 178.0f, 40.0f));
            addDial (limRecovery, 2, dialRect (186.0f, 178.0f, 40.0f));
            addDial (compThresh, 2, dialRect (48.0f, 256.0f, 40.0f));
            addDial (compRecovery, 2, dialRect (186.0f, 256.0f, 40.0f));
            addDial (compRatio, 2, dialRect (48.0f, 332.0f, 40.0f));
            addDial (dynGain, 2, dialRect (186.0f, 332.0f, 40.0f));
            addDial (dynMix, 2, dialRect (285.0f, 192.0f, 36.0f));
            addDial (scHigh, 2, dialRect (353.0f, 192.0f, 36.0f));
            addDial (scMid, 2, dialRect (285.0f, 264.0f, 36.0f));
            addDial (scLow, 2, dialRect (353.0f, 264.0f, 36.0f));
            addPill (extPill, 2, 258, 306, 122, 26, "External key: the compressor detector listens to the SC source chosen in the header. The limiter always senses the post-compressor program.", mb::dynExtIndex);

            viaPill.setLabels ("VIA", "VIA");
            micPill.setLabels ("MIC", "LINE");
            phasePill.setLabels ("INVERT", "PHASE");
            chMicPill.setLabels ("CH MIC", "CH LINE");
            chInPill.setLabels ("IN", "BYP");
            dynInPill.setLabels ("IN", "BYP");
            extPill.setLabels ("EXT KEY: ON", "EXT KEY: OFF");
            preOsPill.setLabels ("4x OVERSAMPLE", "1x NORMAL");
            chOsPill.setLabels ("4x OVERSAMPLE", "1x NORMAL");
            dynOsPill.setLabels ("4x OVERSAMPLE", "1x NORMAL");
        }

        // ---- construction helpers
        struct Item
        {
            juce::Component* c;
            Scaled* sc;
            int section;
            juce::Rectangle<float> r;
        };

        void add (juce::Component& c, Scaled& sc, int section, juce::Rectangle<float> r)
        {
            items.push_back ({ &c, &sc, section, r });
            addAndMakeVisible (c);
        }

        void addDial (Dial& d, int section, juce::Rectangle<float> r)
        {
            add (d, d, section, r);
            dials.push_back (&d);
        }

        void addPill (Pill& p, int section, float x, float y, float w, float h, const juce::String& tip, int paramIndex)
        {
            add (p, p, section, { x, y, w, h });
            p.setBase (tip);
            p.onClick = [this, paramIndex] { owner.toggleParam (paramIndex); };
            pills.push_back (&p);
            pillParams.push_back (paramIndex);
        }

        // ---- layout
        void layoutAll (bool compact, float s, int tab)
        {
            const float W = static_cast<float> (getWidth()), H = static_cast<float> (getHeight());
            if (! compact)
            {
                secScale = s;
                const float ox = (W - 940.0f * s) * 0.5f, oy = (H - paneDesignH * s) * 0.5f;
                for (int i = 0; i < 3; ++i)
                {
                    secShown[static_cast<size_t> (i)] = true;
                    secOrigin[static_cast<size_t> (i)] = { ox + colX[i] * s, oy + cardTop * s };
                }
            }
            else
            {
                secScale = compactScale;
                for (int i = 0; i < 3; ++i)
                {
                    secShown[static_cast<size_t> (i)] = (i == tab);
                    secOrigin[static_cast<size_t> (i)] = { (W - colW[i] * compactScale) * 0.5f, 6.0f };
                }
            }

            for (auto& it : items)
            {
                const bool shown = secShown[static_cast<size_t> (it.section)];
                it.c->setVisible (shown);
                if (! shown)
                    continue;
                const auto o = secOrigin[static_cast<size_t> (it.section)];
                it.sc->ui = secScale;
                it.c->setBounds (juce::roundToInt (o.x + it.r.getX() * secScale), juce::roundToInt (o.y + it.r.getY() * secScale),
                                 std::max (1, juce::roundToInt (it.r.getWidth() * secScale)),
                                 std::max (1, juce::roundToInt (it.r.getHeight() * secScale)));
                it.c->repaint();
            }
            repaint();
        }

        void focusOfChildComponentChanged (FocusChangeType) override
        {
            auto* f = juce::Component::getCurrentlyFocusedComponent();
            if (f == nullptr || ! isParentOf (f) || ! owner.isCompact())
                return;
            const auto view = owner.viewport.getViewArea();
            const auto r = getLocalArea (f, f->getLocalBounds()).expanded (4);
            int nx = view.getX(), ny = view.getY();
            if (r.getBottom() > view.getBottom()) ny = r.getBottom() - view.getHeight();
            if (r.getY() < ny) ny = r.getY();
            if (r.getRight() > view.getRight()) nx = r.getRight() - view.getWidth();
            if (r.getX() < nx) nx = r.getX();
            owner.viewport.setViewPosition (std::max (0, nx), std::max (0, ny));
        }

        // ---- state
        void setLive (const mb::Telemetry& t, bool live)
        {
            tel = t;
            hasLive = live;
        }

        void sync()
        {
            auto v = [this] (int i) { return owner.values[static_cast<size_t> (i)]; };
            const bool byp = owner.bypassed;
            const float bypA = byp ? 0.45f : 1.0f;
            const bool via = v (mb::viaPreampIndex) >= 0.5f, amp = v (mb::preAmpInIndex) >= 0.5f, filt = v (mb::preFiltersInIndex) >= 0.5f;
            const bool chIn = v (mb::chInIndex) >= 0.5f, dynIn = v (mb::dynInIndex) >= 0.5f;
            const bool lowOff = std::round (v (mb::chLowFreqIndex)) < 0.5f, midOff = std::round (v (mb::chMidFreqIndex)) < 0.5f;

            for (size_t i = 0; i < pills.size(); ++i)
                pills[i]->setOn (v (pillParams[i]) >= 0.5f);
            if (hasLive)
            {
                preOsPill.setOn (tel.preOsActive);
                chOsPill.setOn (tel.chOsActive);
                dynOsPill.setOn (tel.dynOsActive);
                overPill.setOn (tel.overload);
            }
            else
                overPill.setOn (false);
            for (auto* d : dials)
                if (! d->isDragging())
                    d->setValue (v (d->index), false);

            auto dim = [bypA] (juce::Component& c, float a, const juce::String& why = {})
            {
                if (auto* sc = dynamic_cast<Scaled*> (&c))
                    sc->gfx = std::min (a, bypA);   // graphics dim; labels and values stay at full strength
                c.repaint();
                if (auto* d = dynamic_cast<Dial*> (&c)) d->setNote (why);
                else if (auto* p = dynamic_cast<Pill*> (&c)) p->setNote (why);
            };

            const juce::String direct ("Preamp skipped in Direct path - enable VIA to insert it before Channel.");
            const juce::String ampOff ("Preamp AMP is off - gain is bypassed; Filters, Phase and OUTPUT remain active.");
            const juce::String filtOff ("Preamp FILTERS are off - HPF and LPF are bypassed.");
            const juce::String chOff ("Channel bypassed - amp, EQ and TRIM are skipped.");
            const juce::String dynOff ("Dynamics bypassed - compressor, limiter, MIX and final GAIN are skipped.");

            dim (viaPill, 1.0f);
            dim (preOsPill, via ? (amp ? 1.0f : 0.55f) : 0.42f, via ? (amp ? juce::String() : juce::String ("Remembered while AMP is off.")) : direct);
            dim (ampPill, via ? 1.0f : 0.42f, via ? juce::String() : direct);
            dim (micPill, via ? (amp ? 1.0f : 0.42f) : 0.42f, via ? (amp ? juce::String() : ampOff) : direct);
            dim (preGain, via ? (amp ? 1.0f : 0.42f) : 0.42f, via ? (amp ? juce::String() : ampOff) : direct);
            dim (phasePill, via ? 1.0f : 0.42f, via ? juce::String() : direct);
            dim (preOutput, via ? 1.0f : 0.42f, via ? juce::String() : direct);
            dim (filtPill, via ? 1.0f : 0.42f, via ? juce::String() : direct);
            dim (preHpf, via ? (filt ? 1.0f : 0.42f) : 0.42f, via ? (filt ? juce::String() : filtOff) : direct);
            dim (preLpf, via ? (filt ? 1.0f : 0.42f) : 0.42f, via ? (filt ? juce::String() : filtOff) : direct);

            dim (chInPill, 1.0f);
            dim (chOsPill, chIn ? 1.0f : 0.55f, chIn ? juce::String() : chOff);
            const float chA = chIn ? 1.0f : 0.45f;
            const juce::String chNote = chIn ? juce::String() : chOff;
            for (auto* c : std::initializer_list<juce::Component*> { &chHigh, &chMidFreq, &chLowFreq, &chGain, &chHpf, &chTrim, &chMicPill })
                dim (*c, chA, chNote);
            dim (chMidGain, std::min (chA, midOff ? 0.45f : 1.0f), chIn ? (midOff ? juce::String ("Band frequency is Off - filter removed; gain value retained for recall.") : juce::String()) : chOff);
            dim (chLowGain, std::min (chA, lowOff ? 0.45f : 1.0f), chIn ? (lowOff ? juce::String ("Band frequency is Off - filter removed; gain value retained for recall.") : juce::String()) : chOff);

            dim (dynInPill, 1.0f);
            dim (dynOsPill, dynIn ? 1.0f : 0.55f, dynIn ? juce::String() : dynOff);
            const float dA = dynIn ? 1.0f : 0.45f;
            const juce::String dNote = dynIn ? juce::String() : dynOff;
            for (auto* c : std::initializer_list<juce::Component*> { &limThresh, &limRecovery, &compThresh, &compRecovery, &compRatio, &dynGain, &dynMix, &scHigh, &scMid, &scLow, &extPill })
                dim (*c, dA, dNote);
            dim (compMeter, 1.0f);
            dim (limMeter, 1.0f);
            dim (ioMeter, 1.0f);
            dim (overPill, 1.0f);
            repaint();
        }

        void updateMeters (float compGr, float limGr, float inDb, float outDb)
        {
            const bool byp = owner.bypassed;
            compMeter.setReading (compGr, byp);
            limMeter.setReading (limGr, byp);
            ioMeter.setLevels (inDb, outDb);
        }

        // ---- painting
        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::panel);
            const auto& look = currentLook();
            for (int sec = 0; sec < 3; ++sec)
            {
                if (! secShown[static_cast<size_t> (sec)])
                    continue;
                const auto o = secOrigin[static_cast<size_t> (sec)];
                const float sc = secScale;
                auto R = [&] (float x, float y, float w, float h) { return juce::Rectangle<float> (o.x + x * sc, o.y + y * sc, w * sc, h * sc); };
                auto label = [&] (const juce::String& t, juce::Rectangle<float> r, float h, const juce::Colour& c, Weight w, juce::Justification j)
                {
                    g.setColour (c);
                    g.setFont (font (fs (h, sc), w));
                    g.drawText (t, r.toNearestInt(), j, true);
                };
                auto mono = [&] (const juce::String& t, juce::Rectangle<float> r, float h, const juce::Colour& c, juce::Justification j)
                {
                    g.setColour (c);
                    g.setFont (monoFont (fs (h, sc)));
                    g.drawText (t, r.toNearestInt(), j, true);
                };

                drawCard (g, R (0.0f, 0.0f, colW[sec], cardH), colour::hairline, ui::size::radius * sc);
                static const char* const titles[3] = { "Preamp", "Channel", "Dynamics" };
                if (look.editorialHeadings)
                {
                    g.setColour (colour::text);
                    g.setFont (displayFont (std::max (12.0f, 16.0f * sc)));
                    g.drawText (titles[sec], R (10.0f, 0.0f, 90.0f, 34.0f).toNearestInt(), juce::Justification::centredLeft, true);
                }
                else
                    label (juce::String (titles[sec]).toUpperCase(), R (10.0f, 0.0f, 80.0f, 34.0f), 10.5f, colour::text, Weight::semibold, juce::Justification::centredLeft);

                const auto bar = R (0.0f, 34.0f, colW[sec], 1.0f);
                g.setColour (colour::hairline);
                g.fillRect (bar);

                if (sec == 0)
                {
                    drawSunkenField (g, R (8.0f, 40.0f, 208.0f, 170.0f));
                    label ("AMP STAGE", R (16.0f, 42.0f, 90.0f, 12.0f), 8.5f, colour::textDim, Weight::semibold, juce::Justification::centredLeft);
                    if (owner.values[static_cast<size_t> (mb::viaPreampIndex)] < 0.5f)
                        label ("SKIPPED (DIRECT)", R (104.0f, 42.0f, 106.0f, 12.0f), 8.5f, colour::text, Weight::semibold, juce::Justification::centredRight);
                    drawSunkenField (g, R (8.0f, 218.0f, 208.0f, 150.0f));
                    label ("FILTERS", R (16.0f, 222.0f, 90.0f, 12.0f), 8.5f, colour::textDim, Weight::semibold, juce::Justification::centredLeft);
                    label ("12 dB/oct", R (108.0f, 244.0f, 100.0f, 16.0f), 8.5f, colour::textDim, Weight::regular, juce::Justification::centredRight);
                }
                else if (sec == 1)
                {
                    const float rowY[4] = { 40.0f, 120.0f, 200.0f, 280.0f };
                    for (int r = 0; r < 4; ++r)
                        drawSunkenField (g, R (8.0f, rowY[r], 260.0f, r == 3 ? 88.0f : 74.0f));
                    label ("HIGH SHELF", R (16.0f, 48.0f, 110.0f, 12.0f), 8.5f, colour::textDim, Weight::semibold, juce::Justification::centredLeft);
                    const auto badge = R (16.0f, 66.0f, 92.0f, 18.0f);
                    g.setColour (colour::canvas);
                    g.fillRoundedRectangle (badge, ui::size::radiusSmall * sc);
                    g.setColour (colour::hairline);
                    g.drawRoundedRectangle (badge, ui::size::radiusSmall * sc, 1.0f);
                    mono ("10 kHz FIXED", badge, 8.5f, colour::textDim, juce::Justification::centred);
                    label ("BELL Q 0.8", R (108.0f, 150.0f, 68.0f, 16.0f), 8.5f, colour::textDim, Weight::regular, juce::Justification::centred);
                    label ("LOW SHELF", R (108.0f, 230.0f, 68.0f, 16.0f), 8.5f, colour::textDim, Weight::regular, juce::Justification::centred);
                    label ("CH AMP", R (10.0f, 286.0f, 58.0f, 12.0f), 8.5f, colour::textDim, Weight::semibold, juce::Justification::centredLeft);
                }
                else
                {
                    if (sc >= 0.85f)
                        label ("Comp > Lim > Mix > Gain", R (78.0f, 8.0f, 148.0f, 18.0f), 8.5f, colour::textDim, Weight::regular, juce::Justification::centredLeft);
                    drawSunkenField (g, R (316.0f, 40.0f, 72.0f, 96.0f));
                    for (int row = 0; row < 3; ++row)
                        drawSunkenField (g, R (8.0f, row == 0 ? 140.0f : (row == 1 ? 220.0f : 298.0f), 234.0f, row == 2 ? 70.0f : 74.0f));
                    g.setColour (colour::text);
                    g.fillRoundedRectangle (R (8.0f, 140.0f, 3.0f, 74.0f), 1.5f);
                    g.setColour (colour::warning);
                    g.fillRoundedRectangle (R (8.0f, 220.0f, 3.0f, 74.0f), 1.5f);
                    label ("LIMITER", R (80.0f, 170.0f, 74.0f, 16.0f), 9.0f, colour::text, Weight::semibold, juce::Justification::centred);
                    label ("COMPRESSOR", R (80.0f, 248.0f, 74.0f, 16.0f), 9.0f, colour::text, Weight::semibold, juce::Justification::centred);
                    label ("POST MIX", R (80.0f, 324.0f, 74.0f, 16.0f), 8.5f, colour::textDim, Weight::regular, juce::Justification::centred);
                    drawSunkenField (g, R (250.0f, 140.0f, 138.0f, 228.0f));
                    label ("MIX & DETECTOR", R (256.0f, 144.0f, 126.0f, 12.0f), 8.5f, colour::textDim, Weight::semibold, juce::Justification::centred);

                    const bool unavailable = hasLive ? (tel.extRequested && ! tel.extConnected)
                                                     : (owner.values[static_cast<size_t> (mb::dynExtIndex)] >= 0.5f && owner.sidechainSource <= 0);
                    const bool extOn = owner.values[static_cast<size_t> (mb::dynExtIndex)] >= 0.5f;
                    const auto status = R (258.0f, 336.0f, 122.0f, 28.0f);
                    if (unavailable)
                    {
                        g.setColour (colour::raised);
                        g.fillRoundedRectangle (status, ui::size::radiusSmall * sc);
                        g.setColour (colour::line);
                        g.drawRoundedRectangle (status, ui::size::radiusSmall * sc, 1.0f);
                        g.setColour (colour::warning);
                        g.fillRoundedRectangle (status.withWidth (3.0f * sc), 1.5f);
                        g.setColour (colour::text);
                        g.setFont (font (fs (8.5f, sc), Weight::medium));
                        g.drawFittedText (juce::String ("EXT unavailable ") + juce::String::charToString (0x00b7) + " Internal", status.reduced (7.0f * sc, 2.0f).toNearestInt(), juce::Justification::centredLeft, 2, 0.9f);
                    }
                    else
                        label (extOn ? ("Key: Ch " + juce::String (owner.sidechainSource)) : juce::String ("Internal"), status, 9.0f,
                               colour::textDim, Weight::regular, juce::Justification::centred);
                }
            }
        }

        MrBritieView& owner;
        mb::Telemetry tel;
        bool hasLive = false;
        std::array<juce::Point<float>, 3> secOrigin {};
        std::array<bool, 3> secShown { true, true, true };
        float secScale = 1.0f;
        std::vector<Item> items;
        std::vector<Dial*> dials;
        std::vector<Pill*> pills;
        std::vector<int> pillParams;

        // Preamp
        Pill viaPill { "VIA", Style::accent, colour::accent };
        Pill preOsPill { "1x NORMAL", Style::os, colour::success };
        Pill ampPill { "AMP IN", Style::tint, colour::accent };
        Pill micPill { "LINE", Style::tint, colour::accent };
        Pill phasePill { "PHASE", Style::tint, colour::accent };
        Dial preGain { owner, mb::preGainIndex, "GAIN", colour::record, 48.0f };
        Dial preOutput { owner, mb::preOutputIndex, "OUTPUT", colour::band3, 48.0f };
        Pill filtPill { "FILTERS IN", Style::tint, colour::accent };
        Dial preHpf { owner, mb::preHpfIndex, "HPF", colour::textDim, 44.0f };
        Dial preLpf { owner, mb::preLpfIndex, "LPF", colour::textDim, 44.0f };

        // Channel
        Pill chInPill { "IN", Style::tint, colour::accent };
        Pill chOsPill { "1x NORMAL", Style::os, colour::success };
        Dial chHigh { owner, mb::chHighGainIndex, "HIGH", colour::accent, 40.0f };
        Dial chMidFreq { owner, mb::chMidFreqIndex, "MID FREQ", colour::textDim, 40.0f };
        Dial chMidGain { owner, mb::chMidGainIndex, "MID GAIN", colour::accent, 40.0f };
        Dial chLowFreq { owner, mb::chLowFreqIndex, "LOW FREQ", colour::textDim, 40.0f };
        Dial chLowGain { owner, mb::chLowGainIndex, "LOW GAIN", colour::accent, 40.0f };
        Pill chMicPill { "CH LINE", Style::tint, colour::accent };
        Dial chGain { owner, mb::chGainIndex, "GAIN", colour::record, 38.0f };
        Dial chHpf { owner, mb::chHpfIndex, "HPF", colour::band3, 38.0f };
        Dial chTrim { owner, mb::chTrimIndex, "TRIM", colour::accent, 38.0f };

        // Dynamics
        Pill dynInPill { "IN", Style::tint, colour::accent };
        Pill dynOsPill { "1x NORMAL", Style::os, colour::success };
        GrMeter compMeter { "COMPRESSOR", colour::warning };
        GrMeter limMeter { "LIMITER", colour::text };
        IoMeter ioMeter;
        Pill overPill { "CLIP", Style::over, colour::danger };
        Dial limThresh { owner, mb::limThreshIndex, "THRESH", colour::text, 40.0f };
        Dial limRecovery { owner, mb::limRecoveryIndex, "RECOVERY", colour::text, 40.0f };
        Dial compThresh { owner, mb::compThreshIndex, "THRESH", colour::warning, 40.0f };
        Dial compRecovery { owner, mb::compRecoveryIndex, "RECOVERY", colour::warning, 40.0f };
        Dial compRatio { owner, mb::compRatioIndex, "RATIO", colour::warning, 40.0f };
        Dial dynGain { owner, mb::dynGainIndex, "GAIN", colour::accent, 40.0f };
        Dial dynMix { owner, mb::dynMixIndex, "MIX", colour::accent, 36.0f };
        Dial scHigh { owner, mb::scHighIndex, "SC HIGH", colour::band4, 36.0f };
        Dial scMid { owner, mb::scMidIndex, "SC MID", colour::band4, 36.0f };
        Dial scLow { owner, mb::scLowIndex, "SC LOW", colour::band4, 36.0f };
        Pill extPill { "EXT KEY: OFF", Style::accent, colour::accent };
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
    }

    // =========================================================================================
    float MrBritieView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const double saved = props.getDoubleValue (setup::key::mrBritieDefaultScale, static_cast<double> (defaultScale));
        return (std::isfinite (saved) && saved > 0.0) ? clampScale (static_cast<float> (saved)) : defaultScale;
    }

    void MrBritieView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrBritieDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrBritieView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrBritieDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrBritieView::MrBritieView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = sanitize (static_cast<int> (i), specAt (static_cast<int> (i)) != nullptr ? specAt (static_cast<int> (i))->defaultValue : 0.0f);

        pathPill = std::make_unique<Pill> ("DIRECT", Pill::Style::accent, colour::accent);
        pathPill->setLabels ("VIA PREAMP", "DIRECT");
        pathPill->setBase ("Active signal path: DIRECT skips the preamp, VIA PREAMP runs it ahead of Channel. Click to switch.");
        pathPill->onClick = [this] { toggleParam (mb::viaPreampIndex); };
        addAndMakeVisible (*pathPill);

        prevPresetButton.setTooltip ("Load the previous Mr Britie preset (sound settings only)");
        prevPresetButton.onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (prevPresetButton);

        presetButton.setTooltip ("Open the searchable Mr Britie preset browser (factory and your own presets)");
        presetButton.onClick = [this] { reloadPresets(); EffectPresetView::open (studio, effectId, presetButton); };
        addAndMakeVisible (presetButton);

        nextPresetButton.setTooltip ("Load the next Mr Britie preset (sound settings only)");
        nextPresetButton.onClick = [this] { stepPreset (1); };
        addAndMakeVisible (nextPresetButton);

        savePresetButton.setTooltip ("Save the current Mr Britie sound settings as your own preset");
        savePresetButton.onClick = [this] { promptSaveUserPreset(); };
        addAndMakeVisible (savePresetButton);

        keyBox.setTooltip ("External key source: the channel that drives the compressor detector when EXT KEY is on");
        keyBox.setTitle ("Sidechain source");
        keyBox.onChange = [this]
        {
            const int key = keyBox.getSelectedId() - 1;
            int selfCh = channel();
            bool ok = key <= 0;
            if (key > 0 && selfCh > 0)
            {
                auto test = studio.project();
                if (auto* t = test.findEffect (effectId))
                    t->sidechain = -1;
                ok = test.canRoute (key, selfCh);
            }
            if (! ok)
            {
                studio.setMessage ("Mr Britie: that channel would create a feedback loop and cannot be the key source.");
                sidechainSignature.clear();
                refresh();
                return;
            }
            edit ([key] (model::Effect& e) { e.sidechain = key > 0 ? key : -1; }, true);
        };
        addAndMakeVisible (keyBox);

        sizeButton.setTooltip ("View size (50% - 200%). Save as Default sets the size for new Mr Britie windows");
        sizeButton.onClick = [this] { showScaleMenu (sizeButton); };
        addAndMakeVisible (sizeButton);

        helpButton.setTooltip ("Open the Mr Britie walkthroughs and troubleshooting");
        helpButton.onClick = [this] { showHelp(); };
        addAndMakeVisible (helpButton);

        bypassPill = std::make_unique<Pill> ("ACTIVE", Pill::Style::accent, colour::accent);
        bypassPill->setLabels ("ACTIVE", "BYPASSED");
        bypassPill->setBase ("Global bypass for the whole insert (host bypass). Your sound settings are not changed.");
        bypassPill->onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (*bypassPill);

        static const char* const tabNames[3] = { "Preamp", "Channel", "Dynamics" };
        for (size_t i = 0; i < tabPills.size(); ++i)
        {
            tabPills[i] = std::make_unique<Pill> (tabNames[i], Pill::Style::accent, colour::accent);
            tabPills[i]->setBase (juce::String ("Show the ") + tabNames[i] + " section (Alt+" + juce::String (static_cast<int> (i) + 1) + ")");
            tabPills[i]->onClick = [this, i] { selectTab (static_cast<int> (i)); };
            addChildComponent (*tabPills[i]);
        }

        pane = std::make_unique<Pane> (*this);
        viewport.setViewedComponent (pane.get(), false);
        viewport.setScrollBarThickness (10);
        viewport.setWantsKeyboardFocus (false);
        addAndMakeVisible (viewport);

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrBritieView::~MrBritieView()
    {
        stopTimer();
        studio.removeListener (this);
        viewport.setViewedComponent (nullptr, false);
    }

    model::Effect* MrBritieView::effect() { return studio.project().findEffect (effectId); }

    int MrBritieView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    float MrBritieView::param (int index) const noexcept
    {
        return index >= 0 && static_cast<size_t> (index) < values.size() ? values[static_cast<size_t> (index)] : 0.0f;
    }

    void MrBritieView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrBritieView::setParam (int index, float value, bool checkpoint)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        const float v = sanitize (index, value);
        values[static_cast<size_t> (index)] = v;
        const std::string id (std::string_view (sp->id));
        edit ([id, v] (model::Effect& e) { e.params[id] = v; }, checkpoint);
    }

    void MrBritieView::toggleParam (int index)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        const float next = param (index) >= 0.5f ? 0.0f : 1.0f;
        beginGesture (index, true);
        setParam (index, next, false);
        beginGesture (index, false);
    }

    void MrBritieView::beginGesture (int index, bool begin)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        if (begin)
            studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp->id, begin);
    }

    void MrBritieView::clearOverload()
    {
        if (const auto* fx = studio.player().builtInEffect (effectId))
            mb::clearOverload (const_cast<dsp::Effect&> (*fx));   // lock-free latch owned by the audio thread's atomics
        if (pane != nullptr)
            pane->overPill.setOn (false);
    }

    void MrBritieView::projectChanged() { refresh(); }

    void MrBritieView::libraryChanged()
    {
        presetsLoaded = false;
        if (const auto* e = effect())
        {
            reloadPresets();
            updatePresetLabel (captureParams (*e));
        }
    }

    // -----------------------------------------------------------------------------------------
    void MrBritieView::reloadPresets()
    {
        presetEntries.clear();
        const auto& specs = mb::specs();
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrBritie))
        {
            PresetEntry entry;
            entry.name = juce::String::fromUTF8 (p.name.c_str());
            entry.readOnly = true;
            const auto vals = dsp::valuesFor (dsp::EffectType::mrBritie, p);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = sanitize (static_cast<int> (i), vals[i]);
            presetEntries.push_back (std::move (entry));
        }

        for (const auto& u : effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrBritie))
        {
            if (u.type != dsp::EffectType::mrBritie)
                continue;
            PresetEntry entry;
            entry.name = u.name;
            entry.readOnly = false;
            const auto vals = effectPresets::valuesFor (u);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = sanitize (static_cast<int> (i), vals[i]);
            presetEntries.push_back (std::move (entry));
        }
        presetsLoaded = true;
    }

    void MrBritieView::applyPresetByIndex (int idx)
    {
        if (idx < 0 || static_cast<size_t> (idx) >= presetEntries.size() || effect() == nullptr)
            return;
        const auto chosen = presetEntries[static_cast<size_t> (idx)];
        activePresetIndex = idx;
        lastLoadedPresetName = chosen.name;
        // A preset only ever changes sound parameters: never the host bypass, key source or window view state.
        edit ([params = chosen.params] (model::Effect& fx)
        {
            for (const auto& sp : mb::specs())
            {
                const auto it = params.find (sp.id);
                if (it != params.end())
                    fx.params[sp.id] = it->second;
            }
        }, true);
        studio.setMessage ("Mr Britie preset: " + chosen.name);
    }

    void MrBritieView::stepPreset (int delta)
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

    void MrBritieView::promptSaveUserPreset()
    {
        if (effect() == nullptr)
            return;
        auto* w = new juce::AlertWindow ("Save Mr Britie Preset", "Saves the current Mr Britie sound settings to your preset library.",
                                         juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", lastLoadedPresetName.isNotEmpty() ? (lastLoadedPresetName + " Custom") : juce::String ("My Britie"));
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        centreWindowOnActiveMonitor (*w, this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrBritieView> (this), w] (int result)
        {
            if (safe != nullptr && result == 1)
                safe->saveUserPreset (w->getTextEditorContents ("name"));
        }), true);
    }

    void MrBritieView::saveUserPreset (const juce::String& rawName)
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const juce::String name = rawName.trim();
        if (name.isEmpty() || name.length() > 64 || name.containsAnyOf ("/\\:*?\"<>|") || name.contains (".."))
        {
            studio.setMessage ("Mr Britie: use a preset name of 1 to 64 characters without / \\ : * ? \" < > | or ..");
            return;
        }

        const auto live = captureParams (*e);
        effectPresets::UserPreset p;
        p.type = dsp::EffectType::mrBritie;
        p.name = name;
        for (const auto& sp : mb::specs())
        {
            const auto it = live.find (sp.id);
            p.params[sp.id] = it != live.end() ? it->second : sp.defaultValue;
        }
        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrBritie);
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
        studio.setMessage ("Mr Britie: saved user preset " + name + ".");
    }

    void MrBritieView::updatePresetLabel (const std::map<std::string, float>& live)
    {
        int matched = -1;
        for (size_t i = 0; i < presetEntries.size(); ++i)
            if (paramsEqual (live, presetEntries[i].params))
            {
                matched = static_cast<int> (i);
                break;
            }

        juce::String text;
        if (matched >= 0)
        {
            activePresetIndex = matched;
            lastLoadedPresetName = presetEntries[static_cast<size_t> (matched)].name;
            text = lastLoadedPresetName;
            presetButton.setTooltip ("Preset: " + text + (presetEntries[static_cast<size_t> (matched)].readOnly ? " (factory)" : " (yours)")
                                     + ". Click to browse and search presets");
        }
        else
        {
            activePresetIndex = -1;
            const bool isDefault = paramsEqual (live, defaultParamMap());
            text = (isDefault && lastLoadedPresetName.isEmpty()) ? juce::String ("Init / Clean")
                   : (lastLoadedPresetName.isNotEmpty() ? (lastLoadedPresetName + " *") : juce::String ("Custom"));
            presetButton.setTooltip ("Settings differ from any saved preset. Click to browse presets");
        }
        presetButton.setButtonText (text);
    }

    void MrBritieView::rebuildSidechainItems()
    {
        const int selfCh = channel();
        const auto& mixer = studio.project().mixer;
        const auto* e = effect();
        juce::String sig = juce::String (selfCh) + "|" + juce::String (e != nullptr ? e->sidechain : -1) + "|" + juce::String (static_cast<int> (mixer.size()));
        for (const auto& c : mixer)
            sig += "|" + juce::String::fromUTF8 (c.name.c_str()) + ":" + juce::String (c.output) + ":" + juce::String (static_cast<int> (c.sends.size()));
        if (sig == sidechainSignature)
            return;
        sidechainSignature = sig;

        keyBox.clear (juce::dontSendNotification);
        keyBox.addItem ("SC: Int", 1);
        for (int c = 1; c < static_cast<int> (mixer.size()); ++c)   // channel 0 is Master and is never a key source
        {
            if (c == selfCh)
                continue;
            auto test = studio.project();
            if (auto* t = test.findEffect (effectId))
                t->sidechain = -1;
            const auto name = juce::String::fromUTF8 (mixer[static_cast<size_t> (c)].name.c_str());
            keyBox.addItem ("SC: Ch " + juce::String (c) + (name.isNotEmpty() ? (" " + name) : juce::String()), c + 1);
            keyBox.setItemEnabled (c + 1, selfCh > 0 && test.canRoute (c, selfCh));
        }
        keyBox.setSelectedId (e != nullptr && e->sidechain > 0 ? (e->sidechain + 1) : 1, juce::dontSendNotification);
        keyBox.setTooltip ("External sidechain key: " + keyBox.getText());
        keyBox.setTitle ("Sidechain source: " + keyBox.getText());
    }

    // -----------------------------------------------------------------------------------------
    void MrBritieView::refresh()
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
        bypassed = e->bypassed;
        sidechainSource = e->sidechain;

        pathPill->setOn (param (mb::viaPreampIndex) >= 0.5f);
        pathPill->setButtonText (pathPill->getToggleState() ? "VIA PREAMP" : "DIRECT");
        bypassPill->setOn (! bypassed);
        bypassPill->setButtonText (bypassed ? "BYPASSED" : "ACTIVE");
        for (size_t t = 0; t < tabPills.size(); ++t)
            tabPills[t]->setOn (static_cast<int> (t) == activeTab);
        tabPills[0]->setButtonText (param (mb::viaPreampIndex) >= 0.5f ? "Preamp (Via)" : "Preamp (Direct)");

        if (! presetsLoaded)
            reloadPresets();
        updatePresetLabel (live);
        rebuildSidechainItems();
        keyBox.setTooltip ("External sidechain key: " + keyBox.getText());
        keyBox.setTitle ("Sidechain source: " + keyBox.getText());
        pane->sync();
        repaint();
    }

    void MrBritieView::timerCallback()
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

        mb::Telemetry tel;
        bool live = false;
        if (! bypassed)
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                tel = mb::readTelemetry (*fx);
                live = true;
            }
        tel.compGrDb = finiteOr (tel.compGrDb, -40.0f, 0.0f, 0.0f);
        tel.limGrDb = finiteOr (tel.limGrDb, -40.0f, 0.0f, 0.0f);
        tel.inputPeakDb = finiteOr (tel.inputPeakDb, -96.0f, 24.0f, -96.0f);
        tel.outputPeakDb = finiteOr (tel.outputPeakDb, -96.0f, 24.0f, -96.0f);

        const bool osChanged = tel.preOsActive != lastTel.preOsActive || tel.chOsActive != lastTel.chOsActive
                            || tel.dynOsActive != lastTel.dynOsActive || tel.overload != lastTel.overload
                            || tel.extRequested != lastTel.extRequested || tel.extConnected != lastTel.extConnected
                            || live != lastLive;
        lastTel = tel;
        lastLive = live;
        pane->setLive (tel, live);
        if (changed || osChanged)
            pane->sync();

        // 30 Hz damped needle ballistics: fast attack, slower release.
        auto ease = [] (float& shown, float target)
        {
            const float coeff = target > shown ? 0.65f : 0.18f;
            shown += (target - shown) * coeff;
            if (shown < 0.02f && target < 0.02f)
                shown = 0.0f;
        };
        ease (compShown, live ? -tel.compGrDb : 0.0f);
        ease (limShown, live ? -tel.limGrDb : 0.0f);
        inShown = live ? std::max (tel.inputPeakDb, inShown - 1.5f) : -96.0f;
        outShown = live ? std::max (tel.outputPeakDb, outShown - 1.5f) : -96.0f;
        pane->updateMeters (compShown, limShown, inShown, outShown);
    }

    // -----------------------------------------------------------------------------------------
    void MrBritieView::selectTab (int index)
    {
        activeTab = juce::jlimit (0, 2, index);
        for (size_t t = 0; t < tabPills.size(); ++t)
            tabPills[t]->setOn (static_cast<int> (t) == activeTab);
        resized();
        viewport.setViewPosition (0, 0);
    }

    bool MrBritieView::keyPressed (const juce::KeyPress& k)
    {
        if (isCompact() && k.getModifiers().isAltDown())
            for (int t = 0; t < 3; ++t)
                if (k.getKeyCode() == '1' + t)
                {
                    selectTab (t);
                    return true;
                }
        return false;
    }

    void MrBritieView::lookAndFeelChanged()
    {
        if (pane != nullptr)
            pane->sync();
        repaint();
    }

    void MrBritieView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (*this);
    }

    void MrBritieView::showScaleMenu (juce::Component& anchor)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Save as Default");
        menu.addItem (1002, "Reset Default to 100%");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                            [safe = juce::Component::SafePointer<MrBritieView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                {
                                    MrBritieView::saveDefaultScale (safe->currentScale());
                                    safe->studio.setMessage ("Mr Britie: saved " + juce::String (juce::roundToInt (safe->currentScale() * 100.0f)) + "% as the default size.");
                                }
                                else if (result == 1002)
                                {
                                    MrBritieView::resetDefaultScale();
                                    safe->studio.setMessage ("Mr Britie: default size reset to 100%.");
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrBritieView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrBritieView::showHelp()
    {
        if (helpWindow() != nullptr)
        {
            helpWindow()->toFront (true);
            return;
        }
        const auto* guide = guides::find ("mr-britie");
        if (guide == nullptr)
        {
            studio.setMessage ("Mr Britie: the help guide is not available in this build.");
            return;
        }
        auto content = std::make_unique<HelpContent> (*guide);
        const auto area = activeMonitorArea (this);
        content->setSize (std::max (320, std::min (720, area.getWidth() - 80)), std::max (240, std::min (640, area.getHeight() - 120)));

        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Mr Britie - walkthroughs and troubleshooting";
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        helpWindow() = launchDialogOnActiveMonitor (o, this);
    }

    std::unique_ptr<juce::Component> MrBritieView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-britie");
        if (guide == nullptr)
            return nullptr;
        auto content = std::make_unique<HelpContent> (*guide);
        content->setSize (width, height);
        return content;
    }

    // -----------------------------------------------------------------------------------------
    void MrBritieView::layoutHeader (float s, bool compact)
    {
        const float ox = (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;
        auto R = [&] (float x, float y, float w, float h)
        {
            return juce::Rectangle<int> (juce::roundToInt (ox + x * s), juce::roundToInt (y * s), std::max (1, juce::roundToInt (w * s)), std::max (1, juce::roundToInt (h * s)));
        };

        for (auto& t : tabPills)
            t->setVisible (compact);

        if (! compact)
        {
            pathPill->setVisible (true);
            savePresetButton.setVisible (true);
            pathPill->ui = s;
            bypassPill->ui = s;
            pathPill->setBounds (R (200.0f, 8.0f, 108.0f, 26.0f));
            prevPresetButton.setBounds (R (316.0f, 8.0f, 26.0f, 26.0f));
            presetButton.setBounds (R (344.0f, 8.0f, 158.0f, 26.0f));
            nextPresetButton.setBounds (R (504.0f, 8.0f, 26.0f, 26.0f));
            savePresetButton.setBounds (R (534.0f, 8.0f, 38.0f, 26.0f));
            keyBox.setBounds (R (578.0f, 8.0f, 122.0f, 26.0f));
            sizeButton.setBounds (R (708.0f, 8.0f, 62.0f, 26.0f));
            helpButton.setBounds (R (778.0f, 8.0f, 52.0f, 26.0f));
            bypassPill->setBounds (R (838.0f, 8.0f, 90.0f, 26.0f));
            return;
        }

        // Compact header: absolute sizes so every control stays at least 24 px and legible.
        pathPill->setVisible (false);
        pathPill->ui = 1.0f;
        bypassPill->ui = 1.0f;
        const int W = getWidth();
        int x = 6;
        auto place = [&] (juce::Component& c, int w)
        {
            c.setBounds (x, 4, w, 24);
            x += w + 4;
        };
        x += 64;                       // title
        place (prevPresetButton, 24);
        const int fixedRight = 36 + 72 + 46 + 26 + 62 + 4 * 4 + 6;   // Save, SC, Size, Help, Bypass, gaps, margin
        const int presetW = std::max (60, W - x - fixedRight - 28);
        place (presetButton, presetW);
        place (nextPresetButton, 24);
        place (savePresetButton, 36);
        place (keyBox, 72);
        place (sizeButton, 46);
        place (helpButton, 26);
        place (*bypassPill, 62);
    }

    void MrBritieView::resized()
    {
        const float s = currentScale();
        const bool compact = s < compactBelow;
        sizeButton.setButtonText (juce::String (juce::roundToInt (s * 100.0f)) + "%");
        helpButton.setButtonText (compact ? "?" : "Help");
        layoutHeader (s, compact);

        int top = 0;
        if (! compact)
            top = juce::roundToInt (headerBase * s);
        else
        {
            top = 32;
            const int tw = (getWidth() - 12) / 3;
            for (size_t t = 0; t < tabPills.size(); ++t)
            {
                tabPills[t]->ui = 1.0f;
                tabPills[t]->setBounds (6 + static_cast<int> (t) * tw, 34, tw - 4, 24);
            }
            top = 62;
        }

        viewport.setScrollBarsShown (compact, compact);
        viewport.setBounds (0, top, getWidth(), std::max (1, getHeight() - top));
        if (! compact)
            pane->setBounds (0, 0, viewport.getWidth(), viewport.getHeight());
        else
        {
            const int w = std::max (viewport.getMaximumVisibleWidth(), juce::roundToInt (colW[activeTab] * compactScale) + 16);
            const int h = juce::roundToInt (cardH * compactScale) + 12;
            pane->setSize (w, h);
        }
        pane->layoutAll (compact, s, activeTab);

        if (resizeHandle != nullptr)
        {
            const int grip = std::max (24, juce::roundToInt (18.0f * s));
            resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
            resizeHandle->toFront (false);
        }
    }

    void MrBritieView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        const float s = currentScale();
        const bool compact = s < compactBelow;
        const float hh = compact ? 32.0f : headerBase * s;
        const float ox = compact ? 0.0f : (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;

        g.setColour (colour::raised);
        g.fillRect (0.0f, 0.0f, static_cast<float> (getWidth()), hh);
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (hh) - 1, 0.0f, static_cast<float> (getWidth()));

        g.setColour (colour::text);
        if (compact)
        {
            g.setFont (font (13.0f, Weight::semibold));
            g.drawText ("Mr Britie", juce::Rectangle<int> (8, 4, 62, 24), juce::Justification::centredLeft, true);
            return;
        }

        if (currentLook().editorialHeadings)
            g.setFont (displayFont (19.0f * s));
        else
            g.setFont (font (13.5f * s, Weight::semibold));
        g.drawText ("Mr Britie", juce::Rectangle<float> (ox + 12.0f * s, 3.0f * s, 182.0f * s, 20.0f * s).toNearestInt(), juce::Justification::centredLeft, true);
        g.setColour (colour::textDim);
        g.setFont (font (fs (10.5f, s), Weight::regular));
        g.drawText ("Classic British Compressor", juce::Rectangle<float> (ox + 12.0f * s, 22.0f * s, 182.0f * s, 16.0f * s).toNearestInt(), juce::Justification::centredLeft, true);
    }

    void MrBritieView::paintOverChildren (juce::Graphics& g)
    {
        if (! draggingScale)
            return;
        const auto badge = juce::Rectangle<float> (static_cast<float> (getWidth()) - 84.0f, static_cast<float> (getHeight()) - 34.0f, 56.0f, 20.0f);
        g.setColour (colour::accent);
        g.fillRoundedRectangle (badge, ui::size::radiusSmall);
        g.setColour (colour::onAccent);
        g.setFont (monoFont (10.0f));
        g.drawText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%", badge.toNearestInt(), juce::Justification::centred, false);
    }
}
