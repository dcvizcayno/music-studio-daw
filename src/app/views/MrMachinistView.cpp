#include "MrMachinistView.h"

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
    namespace mm = dsp::mrMachinist;

    namespace
    {
        constexpr float piF = juce::MathConstants<float>::pi;
        constexpr float rotaryStart = piF * 1.25f;   // 7:30
        constexpr float rotaryEnd = piF * 2.75f;     // 4:30

        // Compact (50%..74%) arrangement, in its own design units.
        constexpr float compactW = 450.0f;
        constexpr float compactBodyH = 168.0f;
        constexpr int compactHeader = 30;
        constexpr float headerBase = 40.0f;

        [[nodiscard]] float fs (float height, float s) noexcept { return std::max (8.5f, height * s); }

        [[nodiscard]] const dsp::ParamSpec* specAt (int i)
        {
            const auto& sp = mm::specs();
            return (i >= 0 && static_cast<size_t> (i) < sp.size()) ? &sp[static_cast<size_t> (i)] : nullptr;
        }

        /** SC-02: every value read from a song or preset is finite and inside the spec range; stepped values snap. */
        [[nodiscard]] float sanitize (int i, float v)
        {
            const auto* sp = specAt (i);
            if (sp == nullptr)
                return 0.0f;
            if (! std::isfinite (v))
                v = sp->defaultValue;
            v = juce::jlimit (sp->min, sp->max, v);
            if (i == mm::noiseIndex || i == mm::ipsIndex)
                v = std::round (v);
            return v;
        }

        [[nodiscard]] float finiteOr (float v, float lo, float hi, float fallback) noexcept
        {
            return std::isfinite (v) ? juce::jlimit (lo, hi, v) : fallback;
        }

        [[nodiscard]] std::map<std::string, float> captureParams (const model::Effect& e)
        {
            std::map<std::string, float> out;
            int i = 0;
            for (const auto& sp : mm::specs())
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
            for (const auto& sp : mm::specs())
                out[sp.id] = sp.defaultValue;
            return out;
        }

        [[nodiscard]] bool paramsEqual (const std::map<std::string, float>& a, const std::map<std::string, float>& b)
        {
            for (const auto& sp : mm::specs())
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

        [[nodiscard]] juce::String signed1 (float v)
        {
            float r = std::round (v * 10.0f) / 10.0f;
            if (r == 0.0f)
                r = 0.0f;
            return juce::String (r > 0.0f ? "+" : "") + juce::String (r, 1);
        }

        [[nodiscard]] juce::String formatValue (int idx, float v)
        {
            switch (idx)
            {
                case mm::inputDbIndex:
                case mm::outputDbIndex:    return signed1 (v) + " dB";
                case mm::driveIndex:       return juce::String (std::round (v * 10.0f) / 10.0f, 1);
                case mm::wowFlutterIndex:  return juce::String (juce::roundToInt (v * 100.0f)) + "%";
                case mm::noiseIndex:
                {
                    const int k = juce::roundToInt (v);
                    return k <= 0 ? juce::String ("Off") : (juce::String (k - 121) + " dBFS");
                }
                case mm::biasIndex:
                {
                    const int pct = juce::roundToInt (v * 100.0f);
                    return juce::String (pct > 0 ? "+" : "") + juce::String (pct) + "%";
                }
                case mm::ipsIndex:
                    return v >= 0.5f ? "15 IPS" : "7.5 IPS";
                default: break;
            }
            return {};
        }

        /** The number shown when typing starts (no unit, easy to overwrite). */
        [[nodiscard]] juce::String typingSeed (int idx, float v)
        {
            switch (idx)
            {
                case mm::inputDbIndex:
                case mm::outputDbIndex:
                case mm::driveIndex:       return juce::String (std::round (v * 10.0f) / 10.0f, 1);
                case mm::wowFlutterIndex:
                case mm::biasIndex:        return juce::String (juce::roundToInt (v * 100.0f));
                case mm::noiseIndex:       return juce::roundToInt (v) <= 0 ? juce::String ("Off") : juce::String (juce::roundToInt (v) - 121);
                default: break;
            }
            return {};
        }

        /** Typed entry: dB / drive as numbers, W/F and BIAS as percent, NOISE as dBFS or "off". */
        [[nodiscard]] float parseTyped (int idx, const juce::String& raw, bool& ok)
        {
            ok = false;
            const auto text = raw.trim().toLowerCase();
            if (idx == mm::noiseIndex && text.startsWith ("off"))
            {
                ok = true;
                return 0.0f;
            }
            const auto digits = text.retainCharacters ("0123456789.-+");
            if (! digits.containsAnyOf ("0123456789"))
                return 0.0f;
            const double n = digits.getDoubleValue();
            if (! std::isfinite (n))
                return 0.0f;
            ok = true;
            switch (idx)
            {
                case mm::wowFlutterIndex:
                case mm::biasIndex:   return static_cast<float> (n / 100.0);
                case mm::noiseIndex:  return static_cast<float> (n + 121.0);
                default:              return static_cast<float> (n);
            }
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
    /** Rotary control for one parameter: continuous or stepped, keyboard, pointer and typed entry. */
    struct MrMachinistView::Dial final : public juce::Component, public juce::SettableTooltipClient, public Scaled
    {
        Dial (MrMachinistView& o, int paramIndex, const juce::String& labelText, const juce::Colour& token, float dia)
            : owner (o), index (paramIndex), label (labelText), fill (&token), diameter (dia)
        {
            if (const auto* sp = specAt (index))
            {
                lo = sp->min;
                hi = sp->max;
                def = sp->defaultValue;
                fullName = juce::String::fromUTF8 (sp->name);
            }
            stepped = index == mm::noiseIndex;
            bipolar = lo < 0.0f && hi > 0.0f;
            switch (index)
            {
                case mm::inputDbIndex:
                case mm::outputDbIndex:
                case mm::driveIndex:      step = 0.1f; fineStep = 0.1f; detent = bipolar ? 0.12f : 0.0f; break;
                case mm::wowFlutterIndex: step = 0.01f; fineStep = 0.01f; break;
                case mm::biasIndex:       step = 0.01f; fineStep = 0.01f; detent = 0.03f; break;
                default:                  step = 1.0f; fineStep = 1.0f; break;
            }
            value = def;
            setWantsKeyboardFocus (true);
            setTitle (label);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            updateTip();
        }

        [[nodiscard]] bool isDragging() const noexcept { return dragging; }
        void setCaption (const juce::String& c) { if (caption != c) { caption = c; repaint(); } }
        void setShowCaption (bool b) { if (showCaption != b) { showCaption = b; repaint(); } }
        void setNote (const juce::String& n) { if (note != n) { note = n; updateTip(); } }

        /** Cell height for a given scale (label + knob + value + optional caption). */
        [[nodiscard]] float cellHeight (float s) const noexcept
        {
            return (12.0f + (diameter > 70.0f ? 9.0f : 0.0f) + diameter + 15.0f + (showCaption && caption.isNotEmpty() ? 12.0f : 0.0f) + 6.0f) * s;
        }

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
            const float s = ui;
            const auto b = getLocalBounds().toFloat();
            const float d = diameter * s;
            const float labelH = 12.0f * s;
            const float topPad = (diameter > 70.0f ? 9.0f : 0.0f) * s;   // room for the printed scale ticks above the knob
            const juce::Rectangle<float> knob (b.getCentreX() - d * 0.5f, b.getY() + labelH + s + topPad, d, d);

            g.setColour (colour::textDim);
            g.setFont (font (fs (9.5f, s), Weight::semibold));
            g.drawText (label, b.withHeight (labelH).toNearestInt(), juce::Justification::centred, true);
            if (gfx < 0.999f)
                g.beginTransparencyLayer (gfx);

            const float cx = knob.getCentreX(), cy = knob.getCentreY();
            const float rr = d * 0.5f - 2.5f * s;
            const float norm = hi > lo ? juce::jlimit (0.0f, 1.0f, (value - lo) / (hi - lo)) : 0.0f;
            const float ang = rotaryStart + norm * (rotaryEnd - rotaryStart);
            const float thick = std::max (2.0f, (diameter > 70.0f ? 4.0f : 3.0f) * s);

            // Scale ticks around the large knobs (printed scale on the panel).
            if (diameter > 70.0f)
            {
                g.setColour (colour::textDim);
                for (int i = 0; i <= 10; ++i)
                {
                    const float a = rotaryStart + (rotaryEnd - rotaryStart) * static_cast<float> (i) / 10.0f;
                    const auto p0 = onCircle (cx, cy, rr + 3.0f * s, a);
                    const auto p1 = onCircle (cx, cy, rr + (i % 5 == 0 ? 8.0f : 5.5f) * s, a);
                    g.drawLine (p0.x, p0.y, p1.x, p1.y, 1.0f);
                }
            }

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

            if (stepped && diameter <= 70.0f)
            {
                g.setColour (colour::textDim);
                const int n = 8;   // eight landmarks along the 82-step scale
                for (int i = 0; i <= n; ++i)
                {
                    const auto p = onCircle (cx, cy, rr + 4.0f * s, rotaryStart + (rotaryEnd - rotaryStart) * static_cast<float> (i) / static_cast<float> (n));
                    g.fillEllipse (p.x - 1.0f * s, p.y - 1.0f * s, 2.0f * s, 2.0f * s);
                }
            }
            if (bipolar)
            {
                const auto p = onCircle (cx, cy, rr + (diameter > 70.0f ? 11.0f : 4.5f) * s, (rotaryStart + rotaryEnd) * 0.5f);
                g.setColour (colour::text);
                g.fillEllipse (p.x - 1.3f * s, p.y - 1.3f * s, 2.6f * s, 2.6f * s);
            }

            const auto cap = knob.reduced ((diameter > 70.0f ? 9.0f : 5.5f) * s);
            g.setColour (colour::control);
            g.fillEllipse (cap);
            g.setColour (colour::lineStrong);
            g.drawEllipse (cap, 1.2f);
            g.setColour (colour::line);
            g.drawEllipse (cap.reduced (cap.getWidth() * 0.12f), 1.0f);
            const auto p0 = onCircle (cx, cy, cap.getWidth() * 0.2f, ang);
            const auto p1 = onCircle (cx, cy, cap.getWidth() * 0.5f - 2.0f * s, ang);
            g.setColour (colour::text);
            g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (2.0f, (diameter > 70.0f ? 3.2f : 2.4f) * s));

            if (gfx < 0.999f)
                g.endTransparencyLayer();

            // End labels of the printed scale on the large knobs.
            if (diameter > 70.0f)
            {
                g.setColour (colour::textDim);
                g.setFont (monoFont (fs (8.5f, s)));
                const auto pl = onCircle (cx, cy, rr + 2.0f * s, rotaryStart);
                const auto pr = onCircle (cx, cy, rr + 2.0f * s, rotaryEnd);
                const auto minTxt = bipolar ? juce::String (juce::roundToInt (lo)) : juce::String (juce::roundToInt (lo));
                const auto maxTxt = bipolar ? ("+" + juce::String (juce::roundToInt (hi))) : juce::String (juce::roundToInt (hi));
                g.drawText (minTxt, juce::Rectangle<float> (pl.x - 20.0f * s, pl.y + 1.0f * s, 24.0f * s, 11.0f * s).toNearestInt(), juce::Justification::centredRight, false);
                g.drawText (maxTxt, juce::Rectangle<float> (pr.x - 4.0f * s, pr.y + 1.0f * s, 24.0f * s, 11.0f * s).toNearestInt(), juce::Justification::centredLeft, false);
            }

            valueRect = juce::Rectangle<float> (b.getX(), knob.getBottom() + 1.0f * s, b.getWidth(), 14.0f * s);
            g.setColour (colour::text);
            const auto shownValue = formatValue (index, value);
            if (shownValue == "Off")
                g.setFont (font (fs (10.5f, s), Weight::semibold));   // a word, not a number: avoids the zero-like mono "O"
            else
                g.setFont (monoFont (fs (diameter > 70.0f ? 11.0f : 10.0f, s)));
            if (editor == nullptr)
                g.drawText (shownValue, valueRect.toNearestInt(), juce::Justification::centred, true);

            if (showCaption && caption.isNotEmpty())
            {
                g.setColour (colour::textDim);
                g.setFont (font (fs (9.0f, s), Weight::regular));
                g.drawText (caption, juce::Rectangle<float> (b.getX(), valueRect.getBottom() + 0.5f * s, b.getWidth(), 12.0f * s).toNearestInt(),
                            juce::Justification::centred, true);
            }

            if (hasKeyboardFocus (true))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (b.reduced (1.0f), ui::size::radiusSmall * s, 2.0f);
            }
        }

        void resized() override
        {
            if (editor != nullptr)
                editor->setBounds (editorBounds());
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            grabKeyboardFocus();
            if (editor != nullptr)
                return;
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
            if (detent > 0.0f && std::fabs (v - 0.5f * (lo + hi)) < detent * (e.mods.isShiftDown() ? 0.25f : 1.0f))
                v = 0.5f * (lo + hi);
            v = quantise (v);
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

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (valueRect.contains (e.position))
                beginTyping();
            else
                commit (def);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const float st = k.getModifiers().isShiftDown() ? fineStep : (stepped ? 1.0f : fineStep * (hi - lo > 12.0f ? 1.0f : 1.0f));
            const float coarse = stepped ? 1.0f : (k.getModifiers().isShiftDown() ? fineStep : fineStep * 5.0f);
            if (k.getKeyCode() == juce::KeyPress::upKey || k.getKeyCode() == juce::KeyPress::rightKey)
                return commit (value + (k.getModifiers().isShiftDown() ? st : coarse * (stepped ? 1.0f : 0.2f)));
            if (k.getKeyCode() == juce::KeyPress::downKey || k.getKeyCode() == juce::KeyPress::leftKey)
                return commit (value - (k.getModifiers().isShiftDown() ? st : coarse * (stepped ? 1.0f : 0.2f)));
            if (k.getKeyCode() == juce::KeyPress::pageUpKey)
                return commit (value + (stepped ? 5.0f : coarse));
            if (k.getKeyCode() == juce::KeyPress::pageDownKey)
                return commit (value - (stepped ? 5.0f : coarse));
            if (k.getKeyCode() == juce::KeyPress::homeKey)
                return commit (lo);
            if (k.getKeyCode() == juce::KeyPress::endKey)
                return commit (hi);
            if (k.getKeyCode() == juce::KeyPress::backspaceKey || k.getKeyCode() == juce::KeyPress::deleteKey)
                return commit (def);
            if (k.getKeyCode() == juce::KeyPress::returnKey)
            {
                beginTyping();
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrMachinistView& owner;
        int index;
        juce::String label, fullName, note, caption;
        const juce::Colour* fill;
        float diameter;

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

        [[nodiscard]] juce::Rectangle<int> editorBounds() const
        {
            const auto r = valueRect.expanded (4.0f * ui, 1.0f * ui);
            return r.getIntersection (getLocalBounds().toFloat()).toNearestInt();
        }

        void beginTyping()
        {
            if (editor != nullptr || closing)
                return;
            editor = std::make_unique<juce::TextEditor>();
            editor->setMultiLine (false);
            editor->setReturnKeyStartsNewLine (false);
            editor->setFont (monoFont (fs (10.5f, ui)));
            editor->setJustification (juce::Justification::centred);
            editor->setInputRestrictions (12);
            editor->setTitle (fullName + " value");
            editor->setText (typingSeed (index, value), false);
            editor->setTooltip ("Type a value and press Enter; Escape cancels.");
            editor->onReturnKey = [this]
            {
                bool ok = false;
                const float v = parseTyped (index, editor->getText(), ok);
                if (ok)
                    commit (v);
                else
                    owner.studio.setMessage ("Mr Machinist: could not read that value for " + fullName + ".");
                closeTyping();
            };
            editor->onEscapeKey = [this] { closeTyping(); };
            editor->onFocusLost = [this] { closeTyping(); };
            addAndMakeVisible (*editor);
            editor->setBounds (editorBounds());
            editor->grabKeyboardFocus();
            editor->selectAll();
            repaint();
        }

        void closeTyping()
        {
            if (editor == nullptr || closing)
                return;
            closing = true;
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<Dial> (this)]
            {
                if (safe == nullptr)
                    return;
                safe->editor.reset();
                safe->closing = false;
                safe->grabKeyboardFocus();
                safe->repaint();
            });
        }

        void updateTip()
        {
            setTooltip (fullName + ": " + formatValue (index, value)
                        + (note.isNotEmpty() ? (". " + note) : juce::String())
                        + ". Arrows or drag to change, Shift for fine, double-click resets, double-click the value or press Enter to type.");
            setDescription (formatValue (index, value));
        }

        float lo = 0.0f, hi = 1.0f, def = 0.0f, value = 0.0f, step = 0.1f, fineStep = 0.1f, detent = 0.0f, dragNorm = 0.0f, lastY = 0.0f;
        bool stepped = false, bipolar = false, dragging = false, gestureOpen = false, showCaption = true, closing = false;
        juce::Rectangle<float> valueRect;
        std::unique_ptr<juce::TextEditor> editor;
    };

    // =========================================================================================
    /** Toggle pill. Semantic colours are always drawn as tint + border + dot with `text` ink, so the
        label keeps AA contrast on every look; solid fills use the matching on-colour token. */
    struct MrMachinistView::Pill final : public juce::Button, public Scaled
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
                const float dr = 5.0f * s;
                g.setColour (dotColour);
                g.fillEllipse (r.getX() + 7.0f * s, r.getCentreY() - dr * 0.5f, dr, dr);
                textArea = textArea.withTrimmedLeft (11.0f * s);
            }

            if (layerAlpha < 0.999f)
                g.endTransparencyLayer();

            const auto shownText = (on && textOn.isNotEmpty()) ? textOn : (! on && textOff.isNotEmpty() ? textOff : getButtonText());
            g.setColour (ink);
            g.setFont (font (fs (10.0f, s), Weight::semibold));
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
    /** Warm illuminated VU meter: -20 .. +3 VU, 0 VU = -18 dBFS at the meter tap, damped needle and live readout. */
    struct MrMachinistView::VuMeter final : public juce::Component, public juce::SettableTooltipClient, public Scaled
    {
        VuMeter()
        {
            setTitle ("VU meter");
            setTooltip ("VU meter after replay and wow/flutter, before the inverse input trim and hiss. 0 VU = a 1 kHz sine at -18 dBFS peak. "
                        "INPUT moves it; OUTPUT does not.");
        }

        void setReading (float vuDb, bool byp, bool denseScale)
        {
            if (std::fabs (vuDb - shown) > 0.01f || byp != bypassedFlag || denseScale != dense)
            {
                shown = vuDb;
                bypassedFlag = byp;
                dense = denseScale;
                setDescription (byp ? juce::String ("Bypassed") : (signed1 (vuDb) + " VU"));
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const float s = ui;
            const auto b = getLocalBounds().toFloat();
            drawSunkenField (g, b);
            const auto window = b.reduced (3.0f * s);
            const juce::Colour face = colour::warning.interpolatedWith (colour::raised, 0.22f);
            const juce::Colour ink = textOnColour (face);

            // Warm illuminated window: brighter in the middle, darker at the rim.
            g.setGradientFill (juce::ColourGradient (face.brighter (0.12f), window.getCentreX(), window.getY() + window.getHeight() * 0.55f,
                                                     face.darker (0.22f), window.getX(), window.getBottom(), true));
            g.fillRoundedRectangle (window, ui::size::radiusSmall * s);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (window, ui::size::radiusSmall * s, 1.0f);

            if (gfx < 0.999f)
                g.beginTransparencyLayer (gfx);

            const float pivotX = window.getCentreX();
            const float R = std::min (window.getWidth() * 0.46f, window.getHeight() * 0.74f);
            const float pivotY = window.getY() + window.getHeight() * 0.90f;
            const float spanDeg = 54.0f;
            auto angleFor = [spanDeg] (float vu)
            {
                const float t = juce::jlimit (0.0f, 1.0f, (vu + 20.0f) / 23.0f);
                return juce::degreesToRadians (-spanDeg + t * 2.0f * spanDeg);
            };

            // Scale arc: ink for the main range, danger red over 0..+3 VU.
            juce::Path arcMain, arcRed;
            arcMain.addCentredArc (pivotX, pivotY, R, R, 0.0f, angleFor (-20.0f), angleFor (0.0f), true);
            arcRed.addCentredArc (pivotX, pivotY, R, R, 0.0f, angleFor (0.0f), angleFor (3.0f), true);
            g.setColour (ink);
            g.strokePath (arcMain, juce::PathStrokeType (std::max (1.5f, 1.6f * s)));
            g.setColour (colour::danger);
            g.strokePath (arcRed, juce::PathStrokeType (std::max (3.0f, 4.0f * s)));

            // Ticks every 1 VU from -10..+3, every 2 from -20..-10; labels at the classic marks.
            g.setColour (ink);
            for (float v = -20.0f; v <= 3.001f; v += (v < -10.0f ? 2.0f : 1.0f))
            {
                const bool major = std::fabs (v - std::round (v / 5.0f) * 5.0f) < 0.01f || v == -7.0f || v == -3.0f || v == 3.0f;
                const float len = (major ? 8.0f : 4.5f) * s;
                const auto a = onCircle (pivotX, pivotY, R, angleFor (v));
                const auto c = onCircle (pivotX, pivotY, R - len, angleFor (v));
                g.setColour (v > 0.0f ? juce::Colour (colour::danger) : ink);
                g.drawLine (a.x, a.y, c.x, c.y, major ? 1.5f : 1.0f);
            }
            g.setFont (monoFont (fs (9.0f, s)));
            const std::array<float, 7> full { -20.0f, -10.0f, -7.0f, -5.0f, -3.0f, 0.0f, 3.0f };
            const std::array<float, 5> denseMarks { -20.0f, -10.0f, -5.0f, 0.0f, 3.0f };
            auto drawMark = [&] (float v)
            {
                const auto t = onCircle (pivotX, pivotY, R - 17.0f * s, angleFor (v));
                const auto txt = v > 0.0f ? ("+" + juce::String (juce::roundToInt (v))) : juce::String (juce::roundToInt (v));
                g.setColour (v > 0.0f ? juce::Colour (colour::danger).interpolatedWith (ink, 0.35f) : ink);
                g.drawText (txt, juce::Rectangle<float> (t.x - 13.0f * s, t.y - 6.0f * s, 26.0f * s, 12.0f * s).toNearestInt(), juce::Justification::centred, false);
            };
            if (dense)
                for (const float v : denseMarks) drawMark (v);
            else
                for (const float v : full) drawMark (v);

            // VU legend and calibration caption.
            g.setColour (ink);
            g.setFont (font (fs (13.0f, s), Weight::semibold));
            g.drawText ("VU", juce::Rectangle<float> (window.getCentreX() - 20.0f * s, window.getY() + window.getHeight() * 0.38f, 40.0f * s, 16.0f * s).toNearestInt(),
                        juce::Justification::centred, false);
            if (! dense)
            {
                g.setFont (font (fs (9.0f, s), Weight::regular));
                g.drawText ("0 VU = -18 dBFS", juce::Rectangle<float> (window.getX() + 8.0f * s, window.getY() + 6.0f * s, 110.0f * s, 12.0f * s).toNearestInt(),
                            juce::Justification::centredLeft, false);
            }

            // Needle (damped by the view) with hub.
            const float needleVu = bypassedFlag ? -20.0f : juce::jlimit (-20.0f, 3.4f, shown);
            const auto tip = onCircle (pivotX, pivotY, R + 3.0f * s, angleFor (needleVu));
            const auto tail = onCircle (pivotX, pivotY, 6.0f * s, angleFor (needleVu));
            g.setColour (ink);
            g.drawLine (tail.x, tail.y, tip.x, tip.y, std::max (1.6f, 2.0f * s));
            g.fillEllipse (pivotX - 5.0f * s, pivotY - 5.0f * s, 10.0f * s, 10.0f * s);

            if (gfx < 0.999f)
                g.endTransparencyLayer();

            // Live numeric readout (always full strength).
            g.setColour (ink);
            g.setFont (monoFont (fs (11.0f, s)));
            const auto reading = bypassedFlag ? juce::String ("BYPASSED") : (signed1 (shown) + " VU");
            g.drawText (reading, juce::Rectangle<float> (window.getRight() - 96.0f * s, window.getBottom() - 16.0f * s, 90.0f * s, 14.0f * s).toNearestInt(),
                        juce::Justification::centredRight, false);
        }

    private:
        float shown = -20.0f;
        bool bypassedFlag = false, dense = false;
    };

    // =========================================================================================
    struct MrMachinistView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrMachinistView& o) : owner (o)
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrMachinistView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrMachinistView::baseHeight);
            const float next = MrMachinistView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrMachinistView::defaultScale);
        }

        MrMachinistView& owner;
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
    }

    // =========================================================================================
    float MrMachinistView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const double saved = props.getDoubleValue (setup::key::mrMachinistDefaultScale, static_cast<double> (defaultScale));
        return (std::isfinite (saved) && saved > 0.0) ? clampScale (static_cast<float> (saved)) : defaultScale;
    }

    void MrMachinistView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrMachinistDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrMachinistView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrMachinistDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrMachinistView::MrMachinistView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = sanitize (static_cast<int> (i), specAt (static_cast<int> (i)) != nullptr ? specAt (static_cast<int> (i))->defaultValue : 0.0f);

        prevPresetButton.setTooltip ("Load the previous Mr Machinist preset (sound settings only)");
        prevPresetButton.setTitle ("Previous preset");
        prevPresetButton.onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (prevPresetButton);

        presetButton.setTooltip ("Open the searchable Mr Machinist preset browser (factory and your own presets)");
        presetButton.setTitle ("Preset browser");
        presetButton.onClick = [this] { reloadPresets(); EffectPresetView::open (studio, effectId, presetButton); };
        addAndMakeVisible (presetButton);

        nextPresetButton.setTooltip ("Load the next Mr Machinist preset (sound settings only)");
        nextPresetButton.setTitle ("Next preset");
        nextPresetButton.onClick = [this] { stepPreset (1); };
        addAndMakeVisible (nextPresetButton);

        savePresetButton.setTooltip ("Save the current Mr Machinist sound settings as your own preset");
        savePresetButton.onClick = [this] { promptSaveUserPreset(); };
        addAndMakeVisible (savePresetButton);

        resetPresetButton.setTooltip ("Reset the seven sound controls to Init / Clean (host bypass and window size are not changed)");
        resetPresetButton.onClick = [this] { applyInitClean(); };
        addAndMakeVisible (resetPresetButton);

        sizeButton.setTooltip ("View size (50% - 200%). Save as Default sets the size for new Mr Machinist windows; Reset Default Size restores 100% for future windows");
        sizeButton.setTitle ("Window size");
        sizeButton.onClick = [this] { showScaleMenu (sizeButton); };
        addAndMakeVisible (sizeButton);

        helpButton.setTooltip ("Open the Mr Machinist walkthroughs and troubleshooting");
        helpButton.onClick = [this] { showHelp(); };
        addAndMakeVisible (helpButton);

        overloadPill = std::make_unique<Pill> ("OVERLOAD", Pill::Style::over, colour::danger);
        overloadPill->setLabels ("OVERLOAD", "OVERLOAD");
        overloadPill->setBase ("Final output peak reached 0 dBFS or above (after the OUTPUT trim). Separate from the VU meter. Click to clear.");
        overloadPill->onClick = [this] { clearOverload(); };
        addAndMakeVisible (*overloadPill);

        vu = std::make_unique<VuMeter>();
        addAndMakeVisible (*vu);

        ips75Pill = std::make_unique<Pill> ("7.5 IPS", Pill::Style::tint, colour::warning);
        ips75Pill->setBase ("7.5 inches per second: broader low bump near 55 Hz, earlier top softening and more compression on strong highs. Never changes pitch or timing.");
        ips75Pill->onClick = [this] { setChoice (mm::ipsIndex, 0.0f); };
        addAndMakeVisible (*ips75Pill);

        ips15Pill = std::make_unique<Pill> ("15 IPS", Pill::Style::tint, colour::warning);
        ips15Pill->setBase ("15 inches per second: tighter bump near 85 Hz, clearer top and more transient definition. Never changes pitch or timing.");
        ips15Pill->onClick = [this] { setChoice (mm::ipsIndex, 1.0f); };
        addAndMakeVisible (*ips15Pill);

        ioPill = std::make_unique<Pill> ("I  ACTIVE", Pill::Style::os, colour::success);
        ioPill->setLabels ("O  BYPASSED", "I  ACTIVE");
        ioPill->setBase ("I / O: the host bypass for the whole insert. I = Active, O = Bypassed. Bypass removes all processing, compensation, hiss and OUTPUT. Your settings are not changed.");
        ioPill->onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (*ioPill);

        inputDial = std::make_unique<Dial> (*this, mm::inputDbIndex, "INPUT", colour::warning, 100.0f);
        inputDial->setCaption ("Compensated");
        inputDial->setNote ("Drives the tube and tape harder; a reciprocal trim after them keeps a quiet linear signal at the same level");
        driveDial = std::make_unique<Dial> (*this, mm::driveIndex, "DRIVE", colour::warning, 100.0f);
        driveDial->setCaption ("Tube and tape");
        driveDial->setNote ("Tube operating point and tape saturation; the small-signal level stays the same");
        outputDial = std::make_unique<Dial> (*this, mm::outputDbIndex, "OUTPUT", colour::warning, 100.0f);
        outputDial->setCaption ("Clean trim");
        outputDial->setNote ("Last, clean digital trim; it also scales the hiss. No saturation or limiter");
        wowDial = std::make_unique<Dial> (*this, mm::wowFlutterIndex, "W/F", colour::band7, 58.0f);
        wowDial->setCaption ("Wow and flutter");
        wowDial->setNote ("One amount for linked slow wow and faster flutter; zero disables movement");
        noiseDial = std::make_unique<Dial> (*this, mm::noiseIndex, "NOISE", colour::band7, 58.0f);
        noiseDial->setNote ("Off, or tape hiss from -120 to -40 dBFS RMS with OUTPUT at 0 dB. -120 dBFS is still enabled");
        biasDial = std::make_unique<Dial> (*this, mm::biasIndex, "BIAS", colour::band7, 58.0f);
        biasDial->setNote ("Underbias (negative) to overbias (positive); changes the saturation shape and the top end. Double-click centres");
        for (auto* d : { inputDial.get(), driveDial.get(), outputDial.get(), wowDial.get(), noiseDial.get(), biasDial.get() })
            addAndMakeVisible (*d);

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrMachinistView::~MrMachinistView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrMachinistView::effect() { return studio.project().findEffect (effectId); }

    int MrMachinistView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    float MrMachinistView::param (int index) const noexcept
    {
        return index >= 0 && static_cast<size_t> (index) < values.size() ? values[static_cast<size_t> (index)] : 0.0f;
    }

    void MrMachinistView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrMachinistView::setParam (int index, float value, bool checkpoint)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        const float v = sanitize (index, value);
        values[static_cast<size_t> (index)] = v;
        const std::string id (std::string_view (sp->id));
        edit ([id, v] (model::Effect& e) { e.params[id] = v; }, checkpoint);
    }

    void MrMachinistView::setChoice (int index, float value)
    {
        if (std::fabs (param (index) - value) < 1.0e-6f)
            return;
        beginGesture (index, true);
        setParam (index, value, false);
        beginGesture (index, false);
    }

    void MrMachinistView::beginGesture (int index, bool begin)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        if (begin)
            studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp->id, begin);
    }

    void MrMachinistView::clearOverload()
    {
        if (const auto* fx = studio.player().builtInEffect (effectId))
            mm::clearOverload (const_cast<dsp::Effect&> (*fx));   // lock-free latch owned by the audio thread's atomics
        previewTel.overload = false;
        if (overloadPill != nullptr)
            overloadPill->setOn (false);
    }

    void MrMachinistView::setPreviewTelemetry (float vuDb, bool overload, float driveActivity)
    {
        previewActive = true;
        previewTel.vuDb = vuDb;
        previewTel.overload = overload;
        previewTel.driveActivity = driveActivity;
        vuShown = vuDb;
        activityShown = driveActivity;
        if (vu != nullptr)
            vu->setReading (vuDb, bypassed, isCompact());
        if (overloadPill != nullptr)
            overloadPill->setOn (overload);
    }

    void MrMachinistView::clearPreviewTelemetry() { previewActive = false; }

    void MrMachinistView::projectChanged() { refresh(); }

    void MrMachinistView::libraryChanged()
    {
        presetsLoaded = false;
        if (const auto* e = effect())
        {
            reloadPresets();
            updatePresetLabel (captureParams (*e));
        }
    }

    // -----------------------------------------------------------------------------------------
    void MrMachinistView::reloadPresets()
    {
        presetEntries.clear();
        const auto& specs = mm::specs();
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrMachinist))
        {
            PresetEntry entry;
            entry.name = juce::String::fromUTF8 (p.name.c_str());
            entry.readOnly = true;
            const auto vals = dsp::valuesFor (dsp::EffectType::mrMachinist, p);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = sanitize (static_cast<int> (i), vals[i]);
            presetEntries.push_back (std::move (entry));
        }

        for (const auto& u : effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrMachinist))
        {
            if (u.type != dsp::EffectType::mrMachinist)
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

    void MrMachinistView::applyPresetByIndex (int idx)
    {
        if (idx < 0 || static_cast<size_t> (idx) >= presetEntries.size() || effect() == nullptr)
            return;
        const auto chosen = presetEntries[static_cast<size_t> (idx)];
        activePresetIndex = idx;
        lastLoadedPresetName = chosen.name;
        // A preset only ever changes the seven sound parameters: never the host bypass or the window view state.
        edit ([params = chosen.params] (model::Effect& fx)
        {
            for (const auto& sp : mm::specs())
            {
                const auto it = params.find (sp.id);
                if (it != params.end())
                    fx.params[sp.id] = it->second;
            }
        }, true);
        studio.setMessage ("Mr Machinist preset: " + chosen.name);
    }

    void MrMachinistView::applyInitClean()
    {
        if (effect() == nullptr)
            return;
        activePresetIndex = -1;
        lastLoadedPresetName = "Init / Clean";
        edit ([] (model::Effect& fx)
        {
            for (const auto& sp : mm::specs())
                fx.params[sp.id] = sp.defaultValue;
        }, true);
        studio.setMessage ("Mr Machinist: reset to Init / Clean.");
    }

    void MrMachinistView::stepPreset (int delta)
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

    void MrMachinistView::promptSaveUserPreset()
    {
        if (effect() == nullptr)
            return;
        auto* w = new juce::AlertWindow ("Save Mr Machinist Preset", "Saves the current Mr Machinist sound settings to your preset library.",
                                         juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", lastLoadedPresetName.isNotEmpty() ? (lastLoadedPresetName + " Custom") : juce::String ("My Tape Sound"));
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        centreWindowOnActiveMonitor (*w, this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrMachinistView> (this), w] (int result)
        {
            if (safe != nullptr && result == 1)
                safe->saveUserPreset (w->getTextEditorContents ("name"));
        }), true);
    }

    void MrMachinistView::saveUserPreset (const juce::String& rawName)
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const juce::String name = rawName.trim();
        if (name.isEmpty() || name.length() > 64 || name.containsAnyOf ("/\\:*?\"<>|") || name.contains (".."))
        {
            studio.setMessage ("Mr Machinist: use a preset name of 1 to 64 characters without / \\ : * ? \" < > | or ..");
            return;
        }

        const auto live = captureParams (*e);
        effectPresets::UserPreset p;
        p.type = dsp::EffectType::mrMachinist;
        p.name = name;
        for (const auto& sp : mm::specs())
        {
            const auto it = live.find (sp.id);
            p.params[sp.id] = it != live.end() ? it->second : sp.defaultValue;
        }
        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrMachinist);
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
        studio.setMessage ("Mr Machinist: saved user preset " + name + ".");
    }

    void MrMachinistView::updatePresetLabel (const std::map<std::string, float>& live)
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

    // -----------------------------------------------------------------------------------------
    void MrMachinistView::syncControls()
    {
        const bool byp = bypassed;
        const float bypA = byp ? 0.45f : 1.0f;
        for (auto* d : { inputDial.get(), driveDial.get(), outputDial.get(), wowDial.get(), noiseDial.get(), biasDial.get() })
        {
            if (! d->isDragging())
                d->setValue (param (d->index), false);
            d->gfx = bypA;
            d->repaint();
        }
        const float noise = param (mm::noiseIndex);
        noiseDial->setCaption (noise < 0.5f ? "No hiss" : "Hiss on");
        const float bias = param (mm::biasIndex);
        biasDial->setCaption (bias < -0.02f ? "Underbias" : (bias > 0.02f ? "Overbias" : "Nominal"));

        const bool ips15 = param (mm::ipsIndex) >= 0.5f;
        ips75Pill->setOn (! ips15);
        ips15Pill->setOn (ips15);
        ips75Pill->gfx = ips15Pill->gfx = bypA;
        ioPill->setOn (bypassed);
        ioPill->setTooltip (juce::String (bypassed ? "Bypassed" : "Active") + ". " + "Host bypass for the whole insert. Click to switch.");
        vu->gfx = bypA;
        vu->setReading (vuShown, bypassed, isCompact());
        repaint();
    }

    void MrMachinistView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
        {
            juce::MessageManager::callAsync ([id = effectId] { EffectEditor::close (id); });
            return;
        }

        const auto live = captureParams (*e);
        int i = 0;
        for (const auto& sp : mm::specs())
        {
            values[static_cast<size_t> (i)] = live.at (sp.id);
            ++i;
        }
        bypassed = e->bypassed;

        if (! presetsLoaded)
            reloadPresets();
        updatePresetLabel (live);
        syncControls();
    }

    void MrMachinistView::timerCallback()
    {
        bool changed = false;
        if (const int ch = channel(); ch >= 0)
        {
            int i = 0;
            for (const auto& sp : mm::specs())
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

        mm::Telemetry tel;
        bool live = false;
        if (previewActive)
        {
            tel = previewTel;
            live = true;
        }
        else if (! bypassed)
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                tel = mm::readTelemetry (*fx);
                live = true;
            }
        tel.vuDb = finiteOr (tel.vuDb, -40.0f, 12.0f, -20.0f);
        tel.driveActivity = finiteOr (tel.driveActivity, 0.0f, 1.0f, 0.0f);

        // 30 Hz damped needle on top of the engine's 300 ms VU ballistics.
        const float target = live ? tel.vuDb : -20.0f;
        vuShown += (target - vuShown) * 0.35f;
        if (std::fabs (target - vuShown) < 0.02f)
            vuShown = target;
        activityShown += (tel.driveActivity - activityShown) * 0.3f;

        const bool badgeChanged = tel.overload != lastTel.overload || live != lastLive;
        lastTel = tel;
        lastLive = live;
        overloadPill->setOn (live && tel.overload);
        if (changed || badgeChanged)
            syncControls();
        else
            vu->setReading (vuShown, bypassed, isCompact());
    }

    // -----------------------------------------------------------------------------------------
    void MrMachinistView::lookAndFeelChanged()
    {
        syncControls();
        repaint();
    }

    void MrMachinistView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (*this);
    }

    void MrMachinistView::showScaleMenu (juce::Component& anchor)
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
        menu.addItem (1002, "Reset Default Size");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                            [safe = juce::Component::SafePointer<MrMachinistView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                {
                                    MrMachinistView::saveDefaultScale (safe->currentScale());
                                    safe->studio.setMessage ("Mr Machinist: saved " + juce::String (juce::roundToInt (safe->currentScale() * 100.0f)) + "% as the default size for new windows.");
                                }
                                else if (result == 1002)
                                {
                                    MrMachinistView::resetDefaultScale();
                                    safe->studio.setMessage ("Mr Machinist: default size for new windows reset to 100%. This window is unchanged.");
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrMachinistView::showHelp()
    {
        if (helpWindow() != nullptr)
        {
            helpWindow()->toFront (true);
            return;
        }
        const auto* guide = guides::find ("mr-machinist");
        if (guide == nullptr)
        {
            studio.setMessage ("Mr Machinist: the help guide is not available in this build.");
            return;
        }
        auto content = std::make_unique<HelpContent> (*guide);
        const auto area = activeMonitorArea (this);
        content->setSize (std::max (320, std::min (720, area.getWidth() - 80)), std::max (240, std::min (640, area.getHeight() - 120)));

        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Mr Machinist - walkthroughs and troubleshooting";
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        helpWindow() = launchDialogOnActiveMonitor (o, this);
    }

    std::unique_ptr<juce::Component> MrMachinistView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-machinist");
        if (guide == nullptr)
            return nullptr;
        auto content = std::make_unique<HelpContent> (*guide);
        content->setSize (width, height);
        return content;
    }

    // -----------------------------------------------------------------------------------------
    void MrMachinistView::layoutFull (float s)
    {
        const float ox = (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;
        auto R = [&] (float x, float y, float w, float h)
        {
            return juce::Rectangle<int> (juce::roundToInt (ox + x * s), juce::roundToInt (y * s),
                                         std::max (1, juce::roundToInt (w * s)), std::max (1, juce::roundToInt (h * s)));
        };
        auto F = [&] (float x, float y, float w, float h)
        {
            return juce::Rectangle<float> (ox + x * s, y * s, w * s, h * s);
        };

        prevPresetButton.setBounds (R (12.0f, 7.0f, 26.0f, 26.0f));
        presetButton.setBounds (R (40.0f, 7.0f, 214.0f, 26.0f));
        nextPresetButton.setBounds (R (256.0f, 7.0f, 26.0f, 26.0f));
        savePresetButton.setBounds (R (288.0f, 7.0f, 46.0f, 26.0f));
        resetPresetButton.setBounds (R (338.0f, 7.0f, 52.0f, 26.0f));
        sizeButton.setBounds (R (646.0f, 7.0f, 66.0f, 26.0f));
        helpButton.setBounds (R (718.0f, 7.0f, 56.0f, 26.0f));
        overloadPill->ui = s;
        overloadPill->setBounds (R (780.0f, 7.0f, 108.0f, 26.0f));

        art = {};
        art.compact = false;
        art.s = s;
        art.face = F (8.0f, 44.0f, 884.0f, 338.0f);
        art.titleBox = F (26.0f, 54.0f, 230.0f, 50.0f);
        art.calibrationLabel = F (704.0f, 50.0f, 188.0f, 14.0f);
        art.ioCaption = F (262.0f, 352.0f, 300.0f, 20.0f);

        vu->ui = s;
        vu->setBounds (R (262.0f, 56.0f, 300.0f, 212.0f));
        for (auto* p : { ips75Pill.get(), ips15Pill.get(), ioPill.get() })
            p->ui = s;
        ips75Pill->setBounds (R (300.0f, 282.0f, 108.0f, 28.0f));
        ips15Pill->setBounds (R (414.0f, 282.0f, 108.0f, 28.0f));
        ioPill->setBounds (R (300.0f, 318.0f, 222.0f, 30.0f));

        auto place = [&] (Dial& d, float cx, float top, float cellW, bool caption)
        {
            d.ui = s;
            d.setShowCaption (caption);
            const float h = d.cellHeight (1.0f);
            d.setBounds (R (cx - cellW * 0.5f, top, cellW, h));
        };
        inputDial->diameter = driveDial->diameter = outputDial->diameter = 100.0f;
        wowDial->diameter = noiseDial->diameter = biasDial->diameter = 58.0f;
        place (*inputDial, 76.0f, 143.0f, 116.0f, true);
        place (*driveDial, 196.0f, 143.0f, 116.0f, true);
        place (*outputDial, 632.0f, 143.0f, 116.0f, true);
        place (*wowDial, 798.0f, 68.0f, 120.0f, true);
        place (*noiseDial, 798.0f, 172.0f, 120.0f, true);
        place (*biasDial, 798.0f, 276.0f, 120.0f, true);
    }

    void MrMachinistView::layoutCompact()
    {
        const float W = static_cast<float> (getWidth());
        const float bodyH = static_cast<float> (getHeight() - compactHeader);
        const float cs = std::max (0.5f, std::min (W / compactW, bodyH / compactBodyH));
        const float ox = (W - compactW * cs) * 0.5f;
        const float oy = static_cast<float> (compactHeader);
        auto R = [&] (float x, float y, float w, float h)
        {
            return juce::Rectangle<int> (juce::roundToInt (ox + x * cs), juce::roundToInt (oy + y * cs),
                                         std::max (1, juce::roundToInt (w * cs)), std::max (1, juce::roundToInt (h * cs)));
        };

        // Header: absolute sizes so every control stays at least 24 px and legible.
        int x = 6;
        auto put = [&] (juce::Component& c, int w)
        {
            c.setBounds (x, 3, w, 24);
            x += w + 4;
        };
        const int fixedRight = 36 + 44 + 46 + 26 + 78 + 7 * 4 + 6;
        put (prevPresetButton, 24);
        const int presetW = std::max (60, getWidth() - x - 4 - 24 - 4 - fixedRight);
        put (presetButton, presetW);
        put (nextPresetButton, 24);
        put (savePresetButton, 36);
        put (resetPresetButton, 44);
        put (sizeButton, 46);
        put (helpButton, 26);
        overloadPill->ui = 1.0f;
        put (*overloadPill, 78);

        art = {};
        art.compact = true;
        art.s = cs;
        art.face = juce::Rectangle<float> (2.0f, oy, W - 4.0f, bodyH - 2.0f);

        vu->ui = cs;
        vu->setBounds (R (6.0f, 4.0f, 170.0f, 100.0f));
        for (auto* p : { ips75Pill.get(), ips15Pill.get(), ioPill.get() })
            p->ui = cs;
        ips75Pill->setBounds (R (6.0f, 108.0f, 82.0f, 24.0f));
        ips15Pill->setBounds (R (94.0f, 108.0f, 82.0f, 24.0f));
        ioPill->setBounds (R (6.0f, 136.0f, 170.0f, 28.0f));

        std::array<Dial*, 6> order { inputDial.get(), driveDial.get(), outputDial.get(), wowDial.get(), noiseDial.get(), biasDial.get() };
        for (size_t i = 0; i < order.size(); ++i)
        {
            auto& d = *order[i];
            d.diameter = 40.0f;
            d.ui = cs;
            d.setShowCaption (false);
            const float cx = 182.0f + static_cast<float> (i % 3) * 88.0f;
            const float cy = 4.0f + static_cast<float> (i / 3) * 82.0f;
            d.setBounds (R (cx, cy, 86.0f, d.cellHeight (1.0f)));
        }
    }

    void MrMachinistView::resized()
    {
        const float s = currentScale();
        const bool compact = scaleIsCompact (s);
        sizeButton.setButtonText (juce::String (juce::roundToInt (s * 100.0f)) + "%");
        helpButton.setButtonText (compact ? "?" : "Help");
        if (compact)
            layoutCompact();
        else
            layoutFull (s);

        if (resizeHandle != nullptr)
        {
            const int grip = std::max (24, juce::roundToInt (18.0f * s));
            resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
            resizeHandle->toFront (false);
        }
        syncControls();
    }

    void MrMachinistView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        const float s = currentScale();
        const bool compact = scaleIsCompact (s);
        const float hh = compact ? static_cast<float> (compactHeader) : headerBase * s;

        g.setColour (colour::raised);
        g.fillRect (0.0f, 0.0f, static_cast<float> (getWidth()), hh);
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (hh) - 1, 0.0f, static_cast<float> (getWidth()));

        // Rack face: dark inset rim around a warm face built from the raised surface tinted with the warning token.
        const juce::Colour warmFace = colour::raised.interpolatedWith (colour::warning, 0.06f);
        const float cs = art.s;
        const float rimR = (compact ? 6.0f : 10.0f) * cs;
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (art.face, rimR);
        const auto inner = art.face.reduced ((compact ? 2.5f : 5.0f) * cs);
        g.setColour (warmFace);
        g.fillRoundedRectangle (inner, rimR * 0.7f);
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (inner, rimR * 0.7f, 1.0f);

        if (compact)
            return;

        // Rack screws.
        g.setColour (colour::lineStrong);
        for (const auto& c : { inner.getTopLeft().translated (11.0f * cs, 11.0f * cs), inner.getTopRight().translated (-11.0f * cs, 11.0f * cs),
                               inner.getBottomLeft().translated (11.0f * cs, -11.0f * cs), inner.getBottomRight().translated (-11.0f * cs, -11.0f * cs) })
        {
            g.fillEllipse (c.x - 4.0f * cs, c.y - 4.0f * cs, 8.0f * cs, 8.0f * cs);
        }
        g.setColour (colour::line);
        for (const auto& c : { inner.getTopLeft().translated (11.0f * cs, 11.0f * cs), inner.getTopRight().translated (-11.0f * cs, 11.0f * cs),
                               inner.getBottomLeft().translated (11.0f * cs, -11.0f * cs), inner.getBottomRight().translated (-11.0f * cs, -11.0f * cs) })
            g.drawLine (c.x - 3.0f * cs, c.y + 1.0f * cs, c.x + 3.0f * cs, c.y - 1.0f * cs, 1.0f);

        // Title and subtitle above INPUT and DRIVE.
        g.setColour (colour::text);
        if (currentLook().editorialHeadings)
            g.setFont (displayFont (26.0f * cs));
        else
            g.setFont (font (std::max (13.0f, 21.0f * cs), Weight::semibold));
        g.drawText ("Mr Machinist", art.titleBox.withHeight (art.titleBox.getHeight() * 0.58f).toNearestInt(), juce::Justification::centredLeft, true);
        g.setColour (colour::textDim);
        g.setFont (font (fs (11.0f, cs), Weight::regular));
        g.drawText ("Vintage Tube-Driven Tape Machine",
                    juce::Rectangle<float> (art.titleBox.getX(), art.titleBox.getY() + art.titleBox.getHeight() * 0.60f, art.titleBox.getWidth(), art.titleBox.getHeight() * 0.40f).toNearestInt(),
                    juce::Justification::centredLeft, true);

        // Column separators and the calibration label.
        const float sepY0 = art.face.getY() + 14.0f * cs, sepY1 = art.face.getBottom() - 14.0f * cs;
        const float sepX1 = art.face.getX() + (258.0f - 8.0f) * cs, sepX2 = art.face.getX() + (700.0f - 8.0f) * cs;
        g.setColour (colour::line);
        g.drawLine (sepX1, sepY0, sepX1, sepY1, 1.0f);
        g.drawLine (sepX2, sepY0, sepX2, sepY1, 1.0f);
        g.setColour (colour::textDim);
        g.setFont (font (fs (9.0f, cs), Weight::semibold));
        g.drawText ("CALIBRATION", art.calibrationLabel.toNearestInt(), juce::Justification::centred, true);
        g.setFont (font (fs (9.0f, cs), Weight::regular));
        g.drawText ("I = Active    O = Bypassed", art.ioCaption.toNearestInt(), juce::Justification::centred, true);
    }

    void MrMachinistView::paintOverChildren (juce::Graphics& g)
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
