#include "MrTranslatePanel.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr double kPi = 3.14159265358979323846;

        juce::String formatHzValue (double hz, bool offAtMin, double minHz, bool offAtMax, double maxHz)
        {
            if (offAtMin && hz <= minHz + 0.5)
                return "Off";
            if (offAtMax && hz >= maxHz - 5.0)
                return "Off";
            if (hz >= 1000.0)
                return juce::String (hz / 1000.0, 2) + " kHz";
            return juce::String (static_cast<int> (std::lround (hz))) + " Hz";
        }

        juce::String formatSignedDb (double db)
        {
            const double snapped = std::round (db * 10.0) * 0.1;
            if (std::abs (snapped) < 0.05)
                return "0.0 dB";
            return (snapped > 0.0 ? "+" : "-") + juce::String (std::abs (snapped), 1) + " dB";
        }

        std::optional<double> parseFreqText (const juce::String& raw, double offValue)
        {
            const auto t = raw.trim().toLowerCase();
            if (t.isEmpty())
                return std::nullopt;
            if (t == "off" || t == "bypass" || t == "none")
                return offValue;
            const bool isKhz = t.contains ("k");
            auto cleaned = t.replace (",", ".");
            juce::String num;
            for (int i = 0; i < cleaned.length(); ++i)
            {
                const auto ch = cleaned[i];
                if ((ch >= '0' && ch <= '9') || ch == '.' || ch == '-' || ch == '+')
                    num += ch;
                else if (num.isNotEmpty())
                    break;
            }
            if (num.isEmpty())
                return std::nullopt;
            const double val = num.getDoubleValue();
            if (! std::isfinite (val))
                return std::nullopt;
            return isKhz ? (val * 1000.0) : val;
        }

        std::optional<double> parsePlainNumber (const juce::String& raw)
        {
            auto cleaned = raw.trim().replace (",", ".").replace (juce::String::fromUTF8 ("\xE2\x88\x92"), "-");
            juce::String num;
            for (int i = 0; i < cleaned.length(); ++i)
            {
                const auto ch = cleaned[i];
                if ((ch >= '0' && ch <= '9') || ch == '.' || ch == '-' || ch == '+')
                    num += ch;
                else if (num.isNotEmpty())
                    break;
            }
            if (num.isEmpty())
                return std::nullopt;
            const double val = num.getDoubleValue();
            return std::isfinite (val) ? std::optional<double> (val) : std::nullopt;
        }

        void drawDeviceIcon (juce::Graphics& g, dsp::TranslateFactoryId id, juce::Rectangle<float> box, juce::Colour col)
        {
            g.setColour (col);
            const auto cx = box.getCentreX();
            const auto cy = box.getCentreY();
            const float s = std::min (box.getWidth(), box.getHeight()) / 38.0f;
            auto pt = [cx, cy, s] (float x, float y) { return juce::Point<float> (cx + x * s, cy + y * s); };
            const float stroke = std::max (1.3f, 1.8f * s);
            juce::Path p;

            switch (id)
            {
                case dsp::TranslateFactoryId::fullRange:
                    p.addRectangle (cx - 19 * s, cy - 14 * s, 15 * s, 28 * s);
                    p.addRectangle (cx + 4 * s, cy - 14 * s, 15 * s, 28 * s);
                    p.addEllipse (cx - 15 * s, cy - 1 * s, 8 * s, 8 * s);
                    p.addEllipse (cx + 7 * s, cy - 1 * s, 8 * s, 8 * s);
                    p.addEllipse (cx - 12.5f * s, cy - 9.5f * s, 3 * s, 3 * s);
                    p.addEllipse (cx + 9.5f * s, cy - 9.5f * s, 3 * s, 3 * s);
                    break;

                case dsp::TranslateFactoryId::phone:
                case dsp::TranslateFactoryId::smallPhone:
                    p.addRoundedRectangle (cx - 10 * s, cy - 16 * s, 20 * s, 32 * s, 2.5f * s);
                    p.startNewSubPath (pt (-2.5f, -12.0f)); p.lineTo (pt (2.5f, -12.0f));
                    p.startNewSubPath (pt (-1.5f, 12.0f));  p.lineTo (pt (1.5f, 12.0f));
                    p.startNewSubPath (pt (-5.0f, -1.0f));  p.lineTo (pt (-5.0f, 3.0f));
                    p.startNewSubPath (pt (0.0f, -5.0f));   p.lineTo (pt (0.0f, 6.0f));
                    p.startNewSubPath (pt (5.0f, -2.0f));   p.lineTo (pt (5.0f, 3.0f));
                    break;

                case dsp::TranslateFactoryId::laptop:
                    p.addRectangle (cx - 15 * s, cy - 12 * s, 30 * s, 20 * s);
                    p.startNewSubPath (pt (-17.0f, 8.0f));
                    p.lineTo (pt (17.0f, 8.0f));
                    p.lineTo (pt (21.0f, 13.0f));
                    p.lineTo (pt (-21.0f, 13.0f));
                    p.closeSubPath();
                    p.startNewSubPath (pt (-7.0f, 2.0f)); p.lineTo (pt (-7.0f, -3.0f));
                    p.startNewSubPath (pt (-2.0f, 2.0f)); p.lineTo (pt (-2.0f, -7.0f));
                    p.startNewSubPath (pt (3.0f, 2.0f));  p.lineTo (pt (3.0f, -2.0f));
                    p.startNewSubPath (pt (8.0f, 2.0f));  p.lineTo (pt (8.0f, -4.0f));
                    break;

                case dsp::TranslateFactoryId::monoRadio:
                case dsp::TranslateFactoryId::monoCompatibility:
                    p.startNewSubPath (pt (-16.0f, -8.0f)); p.lineTo (pt (8.0f, -17.0f));
                    p.addRectangle (cx - 17 * s, cy - 8 * s, 34 * s, 22 * s);
                    p.addEllipse (cx - 12 * s, cy - 2 * s, 10 * s, 10 * s);
                    p.startNewSubPath (pt (4.0f, -1.0f)); p.lineTo (pt (12.0f, -1.0f));
                    p.startNewSubPath (pt (4.0f, 4.0f));  p.lineTo (pt (12.0f, 4.0f));
                    p.startNewSubPath (pt (4.0f, 9.0f));  p.lineTo (pt (9.0f, 9.0f));
                    break;

                case dsp::TranslateFactoryId::earbuds:
                    p.addEllipse (cx - 16 * s, cy - 12 * s, 12 * s, 12 * s);
                    p.addRectangle (cx - 10 * s, cy - 1 * s, 3.5f * s, 14 * s);
                    p.addEllipse (cx + 4 * s, cy - 12 * s, 12 * s, 12 * s);
                    p.addRectangle (cx + 6.5f * s, cy - 1 * s, 3.5f * s, 14 * s);
                    break;

                case dsp::TranslateFactoryId::car:
                    p.startNewSubPath (pt (-17.0f, 10.0f));
                    p.lineTo (pt (-17.0f, 0.0f));
                    p.lineTo (pt (-11.0f, -12.0f));
                    p.lineTo (pt (11.0f, -12.0f));
                    p.lineTo (pt (17.0f, 0.0f));
                    p.lineTo (pt (17.0f, 10.0f));
                    p.closeSubPath();
                    p.startNewSubPath (pt (-16.0f, -2.0f)); p.lineTo (pt (16.0f, -2.0f));
                    p.startNewSubPath (pt (-12.0f, 4.0f));  p.lineTo (pt (-9.0f, 4.0f));
                    p.startNewSubPath (pt (9.0f, 4.0f));    p.lineTo (pt (12.0f, 4.0f));
                    p.startNewSubPath (pt (-14.0f, 10.0f)); p.lineTo (pt (-14.0f, 14.0f));
                    p.startNewSubPath (pt (14.0f, 10.0f));  p.lineTo (pt (14.0f, 14.0f));
                    break;
            }

            g.strokePath (p, juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        juce::String safetyReasonMessage (dsp::TranslateSafetyReason reason)
        {
            switch (reason)
            {
                case dsp::TranslateSafetyReason::recording:                    return "Audition disengaged while recording.";
                case dsp::TranslateSafetyReason::latencyProbe:                 return "Audition disengaged during round-trip latency test.";
                case dsp::TranslateSafetyReason::outputPairConflictCue:        return "Audition unavailable: active speaker pair collides with Performer Cue.";
                case dsp::TranslateSafetyReason::outputPairConflictDirectOut:  return "Audition unavailable: active speaker pair collides with a channel direct output.";
                case dsp::TranslateSafetyReason::outputPairUnavailable:        return "Audition unavailable: selected speaker output pair is not available.";
                case dsp::TranslateSafetyReason::referenceUnavailable:         return "Reference audio is not loaded.";
                case dsp::TranslateSafetyReason::none:                         return {};
            }
            return {};
        }
    }

    // ---------------------------------------------------------------------------------
    // TranslateDial: zero-focus-gate hover wheel, Shift fine step, drag, inline edit

    MrTranslatePanel::TranslateDial::TranslateDial (juce::String name, double minVal, double maxVal,
                                                    double defaultVal, double stepVal, bool logarithmic,
                                                    bool isHeroCenter, const juce::Colour& arcColourToken)
        : title (std::move (name)),
          minValue (minVal),
          maxValue (maxVal),
          defaultValue (defaultVal),
          step (stepVal),
          value (defaultVal),
          logScale (logarithmic),
          hero (isHeroCenter),
          arcColour (&arcColourToken)
    {
        setName (title);
        setTitle (title);
        setWantsKeyboardFocus (true);
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    }

    double MrTranslatePanel::TranslateDial::valueToNorm (double v) const noexcept
    {
        const double clamped = std::clamp (v, minValue, maxValue);
        if (logScale && minValue > 0.0 && maxValue > minValue)
            return std::log (clamped / minValue) / std::log (maxValue / minValue);
        return (maxValue > minValue) ? ((clamped - minValue) / (maxValue - minValue)) : 0.0;
    }

    double MrTranslatePanel::TranslateDial::normToValue (double n) const noexcept
    {
        const double c = std::clamp (n, 0.0, 1.0);
        if (logScale && minValue > 0.0 && maxValue > minValue)
            return minValue * std::pow (maxValue / minValue, c);
        return minValue + c * (maxValue - minValue);
    }

    double MrTranslatePanel::TranslateDial::snapValue (double v) const noexcept
    {
        const double clamped = std::clamp (v, minValue, maxValue);
        if (step <= 0.0)
            return clamped;
        const double snapped = std::round (clamped / step) * step;
        return std::clamp (snapped, minValue, maxValue);
    }

    void MrTranslatePanel::TranslateDial::setValue (double v, bool notify)
    {
        const double next = snapValue (v);
        if (std::abs (next - value) < 1.0e-7 && ! notify)
            return;
        value = next;
        repaint();
        if (notify && onValueChanged)
            onValueChanged (value);
    }

    void MrTranslatePanel::TranslateDial::setOverrideDisplayText (const juce::String& text)
    {
        if (overrideText != text)
        {
            overrideText = text;
            repaint();
        }
    }

    void MrTranslatePanel::TranslateDial::paint (juce::Graphics& g)
    {
        auto area = getLocalBounds().toFloat().reduced (2.0f);
        const float topLabelH = hero ? 4.0f : 18.0f;
        const float bottomReadoutH = 22.0f;
        const auto dialBox = area.withTrimmedTop (topLabelH).withTrimmedBottom (bottomReadoutH);
        const float maxR = std::max (14.0f, std::min (dialBox.getWidth(), dialBox.getHeight()) * 0.5f - 4.0f);
        const float outerR = hero ? maxR : std::min (maxR, 34.0f);
        const float faceR = std::max (10.0f, outerR - 6.0f);
        const auto cx = dialBox.getCentreX();
        const auto cy = dialBox.getCentreY();

        if (! hero)
        {
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::semibold));
            g.drawFittedText (title, area.removeFromTop (topLabelH).toNearestInt(), juce::Justification::centred, 1);
        }

        constexpr float startAngle = static_cast<float> (-kPi * 0.75);
        constexpr float endAngle = static_cast<float> (kPi * 0.75);
        const float norm = static_cast<float> (valueToNorm (value));
        const float curAngle = startAngle + norm * (endAngle - startAngle);

        // Background track arc
        juce::Path track;
        track.addCentredArc (cx, cy, outerR, outerR, 0.0f, startAngle, endAngle, true);
        g.setColour (colour::line.brighter (0.12f));
        g.strokePath (track, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Active value arc (muted when overridden by Mono)
        const bool mutedOverride = overrideText.isNotEmpty();
        const auto activeCol = mutedOverride ? colour::textDim : *arcColour;
        const float arcFrom = (minValue < 0.0 && maxValue > 0.0)
                                  ? (startAngle + static_cast<float> (valueToNorm (0.0)) * (endAngle - startAngle))
                                  : startAngle;
        if (std::abs (curAngle - arcFrom) > 0.01f)
        {
            juce::Path valArc;
            valArc.addCentredArc (cx, cy, outerR, outerR, 0.0f,
                                  std::min (arcFrom, curAngle), std::max (arcFrom, curAngle), true);
            g.setColour (activeCol);
            g.strokePath (valArc, juce::PathStrokeType (4.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Knob body
        g.setColour (colour::raised);
        g.fillEllipse (cx - faceR, cy - faceR, faceR * 2.0f, faceR * 2.0f);
        g.setColour (hasKeyboardFocus (true) ? colour::accent : colour::line);
        g.drawEllipse (cx - faceR, cy - faceR, faceR * 2.0f, faceR * 2.0f, hasKeyboardFocus (true) ? 2.0f : 1.0f);

        // Pointer tick (angles in JUCE Path: 0 = 12 o'clock clockwise)
        const float px0 = cx + std::sin (curAngle) * (faceR * 0.56f);
        const float py0 = cy - std::cos (curAngle) * (faceR * 0.56f);
        const float px1 = cx + std::sin (curAngle) * (faceR * 0.88f);
        const float py1 = cy - std::cos (curAngle) * (faceR * 0.88f);
        g.setColour (colour::text);
        g.drawLine (px0, py0, px1, py1, 2.6f);

        if (hero)
        {
            g.setColour (colour::text);
            g.setFont (font (type::body, Weight::semibold));
            g.drawFittedText (title,
                              juce::Rectangle<float> (cx - faceR, cy - 10.0f, faceR * 2.0f, 20.0f).toNearestInt(),
                              juce::Justification::centred, 1);
        }

        // Value readout underneath
        const auto readoutText = overrideText.isNotEmpty()
                                     ? overrideText
                                     : (formatter ? formatter (value) : juce::String (value, 1));
        const auto readoutRect = getLocalBounds().removeFromBottom (static_cast<int> (bottomReadoutH)).reduced (2, 1);
        if (inlineEditor == nullptr)
        {
            g.setColour (activeCol);
            g.setFont (monoFont (type::label));
            g.drawFittedText (readoutText, readoutRect, juce::Justification::centred, 1);
        }
    }

    void MrTranslatePanel::TranslateDial::mouseDown (const juce::MouseEvent& e)
    {
        if (! isEnabled() || e.mods.isPopupMenu())
            return;
        if (inlineEditor != nullptr)
            commitInlineEditor();
        dragging = true;
        movedDuringDrag = false;
        dragStartNorm = valueToNorm (value);
        dragStartY = e.y;
        if (onGestureBegin)
            onGestureBegin();
    }

    void MrTranslatePanel::TranslateDial::mouseDrag (const juce::MouseEvent& e)
    {
        if (! dragging || ! isEnabled())
            return;
        const int dy = dragStartY - e.y;
        if (std::abs (dy) >= 2)
            movedDuringDrag = true;
        const double scale = e.mods.isShiftDown() ? 0.0012 : 0.0055;
        const double nextNorm = std::clamp (dragStartNorm + static_cast<double> (dy) * scale, 0.0, 1.0);
        setValue (normToValue (nextNorm), true);
    }

    void MrTranslatePanel::TranslateDial::mouseUp (const juce::MouseEvent& e)
    {
        if (! dragging)
            return;
        dragging = false;
        if (onGestureEnd)
            onGestureEnd();

        // Single click directly on the readout opens inline numeric entry (matches DragNumber UX).
        const auto readoutRect = getLocalBounds().removeFromBottom (22);
        if (! movedDuringDrag && readoutRect.contains (e.getPosition()))
            showInlineEditor();
    }

    void MrTranslatePanel::TranslateDial::mouseDoubleClick (const juce::MouseEvent&)
    {
        if (! isEnabled())
            return;
        cancelInlineEditor();
        if (onGestureBegin)
            onGestureBegin();
        setValue (defaultValue, true);
        if (onGestureEnd)
            onGestureEnd();
    }

    void MrTranslatePanel::TranslateDial::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        // Immediate unfocused hover-wheel (UX03): NO keyboard-focus gate, handled exactly once,
        // never propagates to scroll parent!
        if (! isEnabled())
            return;

        const double rawDelta = (std::abs (w.deltaY) >= std::abs (w.deltaX))
                                    ? static_cast<double> (w.deltaY)
                                    : static_cast<double> (w.deltaX);
        if (std::abs (rawDelta) < 1.0e-5)
            return;

        const double fineMul = e.mods.isShiftDown() ? 0.2 : 1.0;
        const double normDelta = rawDelta * 0.12 * fineMul;

        // Preserve fine trackpad deltas without losing small increments, while ensuring
        // a single standard mouse wheel notch (+/-0.15..0.25) always moves at least 1 step!
        const double currentNorm = valueToNorm (value);
        double candidate = snapValue (normToValue (currentNorm + normDelta));
        if (std::abs (candidate - value) < 1.0e-7)
        {
            wheelAccum += rawDelta * fineMul;
            if (std::abs (wheelAccum) >= 0.04)
            {
                const double dir = (wheelAccum > 0.0) ? 1.0 : -1.0;
                candidate = snapValue (value + dir * step);
                wheelAccum = 0.0;
            }
        }
        else
        {
            wheelAccum = 0.0;
        }

        if (std::abs (candidate - value) >= 1.0e-7)
        {
            value = candidate;
            repaint();
            if (onWheelEdited)
                onWheelEdited (value);
            else if (onValueChanged)
                onValueChanged (value);
        }
    }

    bool MrTranslatePanel::TranslateDial::keyPressed (const juce::KeyPress& k)
    {
        if (! isEnabled())
            return false;
        const double mult = k.getModifiers().isShiftDown() ? 1.0 : (logScale ? 5.0 : 5.0);
        const double smallStep = step;
        const double bigStep = std::max (step, (maxValue - minValue) * 0.05);

        auto applyDelta = [this] (double target)
        {
            if (onGestureBegin)
                onGestureBegin();
            setValue (target, true);
            if (onGestureEnd)
                onGestureEnd();
        };

        if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
        {
            applyDelta (value + (k.getModifiers().isShiftDown() ? smallStep : std::max (smallStep, smallStep * mult)));
            return true;
        }
        if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
        {
            applyDelta (value - (k.getModifiers().isShiftDown() ? smallStep : std::max (smallStep, smallStep * mult)));
            return true;
        }
        if (k == juce::KeyPress::pageUpKey)   { applyDelta (value + bigStep); return true; }
        if (k == juce::KeyPress::pageDownKey) { applyDelta (value - bigStep); return true; }
        if (k == juce::KeyPress::homeKey)     { applyDelta (minValue); return true; }
        if (k == juce::KeyPress::endKey)      { applyDelta (maxValue); return true; }
        if (k == juce::KeyPress::returnKey)
        {
            showInlineEditor();
            return true;
        }
        return false;
    }

    void MrTranslatePanel::TranslateDial::showInlineEditor()
    {
        if (inlineEditor != nullptr)
            return;
        auto ed = std::make_unique<juce::TextEditor>();
        ed->setJustification (juce::Justification::centred);
        ed->setFont (monoFont (type::caption));
        ed->setColour (juce::TextEditor::backgroundColourId, colour::canvas);
        ed->setColour (juce::TextEditor::textColourId, colour::text);
        ed->setColour (juce::TextEditor::outlineColourId, colour::accent);
        ed->setText (formatter ? formatter (value) : juce::String (value, 1), false);
        ed->selectAll();
        ed->onReturnKey = [this] { commitInlineEditor(); };
        ed->onEscapeKey = [this] { cancelInlineEditor(); };
        ed->onFocusLost = [this] { commitInlineEditor(); };
        ed->setBounds (getLocalBounds().removeFromBottom (22).reduced (4, 1));
        addAndMakeVisible (*ed);
        ed->grabKeyboardFocus();
        inlineEditor = std::move (ed);
        repaint();
    }

    void MrTranslatePanel::TranslateDial::commitInlineEditor()
    {
        if (inlineEditor == nullptr)
            return;
        const auto text = inlineEditor->getText();
        auto ed = std::move (inlineEditor);
        ed->onFocusLost = nullptr;
        ed->onReturnKey = nullptr;
        ed->onEscapeKey = nullptr;
        removeChildComponent (ed.get());
        ed.reset();

        const auto parsed = parser ? parser (text) : parsePlainNumber (text);
        if (parsed.has_value())
        {
            if (onGestureBegin)
                onGestureBegin();
            setValue (*parsed, true);
            if (onGestureEnd)
                onGestureEnd();
        }
        repaint();
    }

    void MrTranslatePanel::TranslateDial::cancelInlineEditor()
    {
        if (inlineEditor == nullptr)
            return;
        auto ed = std::move (inlineEditor);
        ed->onFocusLost = nullptr;
        ed->onReturnKey = nullptr;
        ed->onEscapeKey = nullptr;
        removeChildComponent (ed.get());
        ed.reset();
        repaint();
    }

    // ---------------------------------------------------------------------------------
    // DeviceTileButton

    MrTranslatePanel::DeviceTileButton::DeviceTileButton (const dsp::TranslateFactoryPreset& preset)
        : juce::Button (preset.name),
          factoryId (preset.id),
          label (preset.name)
    {
        setTitle (preset.name);
        setDescription (preset.prompt);
        setTooltip (juce::String (preset.name) + ": " + preset.prompt);
        setWantsKeyboardFocus (true);
    }

    void MrTranslatePanel::DeviceTileButton::setSelectedTile (bool s)
    {
        if (selected != s)
        {
            selected = s;
            setToggleState (s, juce::dontSendNotification);
            repaint();
        }
    }

    void MrTranslatePanel::DeviceTileButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
    {
        const auto r = getLocalBounds().toFloat().reduced (1.0f);
        const auto bg = selected
                            ? colour::panel.interpolatedWith (colour::accent, 0.16f)
                            : (down ? colour::raised.brighter (0.08f)
                                    : (highlighted ? colour::raised : colour::panel));
        const auto border = selected
                                ? colour::accent
                                : (hasKeyboardFocus (true) ? colour::accent.withAlpha (0.85f) : colour::line);
        const auto fg = selected ? colour::accent : colour::text;

        g.setColour (bg);
        g.fillRoundedRectangle (r, 8.0f);
        g.setColour (border);
        g.drawRoundedRectangle (r, 8.0f, selected || hasKeyboardFocus (true) ? 1.6f : 1.0f);

        if (selected)
        {
            g.setColour (colour::accent);
            g.fillEllipse (r.getRight() - 14.0f, r.getY() + 8.0f, 7.0f, 7.0f);
        }

        auto inner = r.reduced (8.0f, 5.0f);
        const float textH = std::min (18.0f, inner.getHeight() * 0.36f);
        auto textBox = inner.removeFromBottom (textH);
        drawDeviceIcon (g, factoryId, inner.reduced (4.0f, 1.0f), fg);

        g.setColour (fg);
        g.setFont (font (type::label, Weight::semibold));
        g.drawFittedText (label, textBox.toNearestInt(), juce::Justification::centred, 1);
    }

    // ---------------------------------------------------------------------------------
    // TranslateGraph (Response + Compare)

    MrTranslatePanel::TranslateGraph::TranslateGraph()
    {
        setWantsKeyboardFocus (true);
        loadRefInlineButton.onClick = [this] { if (onLoadReference) onLoadReference(); };
        addChildComponent (loadRefInlineButton);
    }

    void MrTranslatePanel::TranslateGraph::setProfile (const dsp::TranslateProfile& p, bool active, double sr)
    {
        profile = dsp::sanitizeTranslateProfile (p);
        activeProfile = active;
        sampleRate = (sr >= 8000.0) ? sr : 48000.0;
        chain = dsp::computeTranslateFilterChain (profile, sampleRate);
        repaint();
    }

    void MrTranslatePanel::TranslateGraph::setCurves (const TranslationAnalysis::Curves& c)
    {
        curves = c;
        repaint();
    }

    void MrTranslatePanel::TranslateGraph::setReferenceStatus (bool hasRef, bool pastEof, const juce::String& notice)
    {
        hasReference = hasRef;
        refPastEof = pastEof;
        refNotice = notice;
        loadRefInlineButton.setVisible (compareMode && ! hasReference);
        repaint();
    }

    juce::Rectangle<float> MrTranslatePanel::TranslateGraph::plotRect() const noexcept
    {
        return getLocalBounds().toFloat().reduced (40.0f, 14.0f).withTrimmedBottom (10.0f);
    }

    float MrTranslatePanel::TranslateGraph::freqToX (double hz, juce::Rectangle<float> r) const noexcept
    {
        const double clamped = std::clamp (hz, 20.0, 20000.0);
        const double t = std::log10 (clamped / 20.0) / 3.0; // log10(20000/20) = 3.0
        return r.getX() + static_cast<float> (t) * r.getWidth();
    }

    double MrTranslatePanel::TranslateGraph::xToFreq (float x, juce::Rectangle<float> r) const noexcept
    {
        const double t = std::clamp (static_cast<double> ((x - r.getX()) / std::max (1.0f, r.getWidth())), 0.0, 1.0);
        return 20.0 * std::pow (1000.0, t);
    }

    float MrTranslatePanel::TranslateGraph::filterDbToY (double db, juce::Rectangle<float> r) const noexcept
    {
        // Left axis: +12 dB (top) .. -36 dB (bottom)
        const double t = std::clamp ((12.0 - db) / 48.0, 0.0, 1.0);
        return r.getY() + static_cast<float> (t) * r.getHeight();
    }

    double MrTranslatePanel::TranslateGraph::yToFilterDb (float y, juce::Rectangle<float> r) const noexcept
    {
        const double t = std::clamp (static_cast<double> ((y - r.getY()) / std::max (1.0f, r.getHeight())), 0.0, 1.0);
        return 12.0 - t * 48.0;
    }

    float MrTranslatePanel::TranslateGraph::specDbToY (double db, juce::Rectangle<float> r) const noexcept
    {
        // Right axis / Compare axis: -12 dBFS (top) .. -84 dBFS (bottom)
        const double t = std::clamp ((-12.0 - db) / 72.0, 0.0, 1.0);
        return r.getY() + static_cast<float> (t) * r.getHeight();
    }

    juce::Point<float> MrTranslatePanel::TranslateGraph::handlePoint (Handle h, juce::Rectangle<float> r) const noexcept
    {
        switch (h)
        {
            case Handle::lowCut:
            {
                const double f = profile.lowCutHz;
                const double db = dsp::evaluateTranslateResponseDb (chain, f, sampleRate);
                return { freqToX (f, r), filterDbToY (db, r) };
            }
            case Handle::highCut:
            {
                const double f = profile.highCutHz;
                const double db = dsp::evaluateTranslateResponseDb (chain, f, sampleRate);
                return { freqToX (f, r), filterDbToY (db, r) };
            }
            case Handle::bass:
                return { freqToX (150.0, r), filterDbToY (dsp::evaluateTranslateResponseDb (chain, 150.0, sampleRate), r) };
            case Handle::presence:
                return { freqToX (2400.0, r), filterDbToY (dsp::evaluateTranslateResponseDb (chain, 2400.0, sampleRate), r) };
            case Handle::air:
                return { freqToX (7400.0, r), filterDbToY (dsp::evaluateTranslateResponseDb (chain, 7400.0, sampleRate), r) };
            case Handle::none:
                break;
        }
        return {};
    }

    MrTranslatePanel::TranslateGraph::Handle MrTranslatePanel::TranslateGraph::hitTestHandle (juce::Point<float> pos) const noexcept
    {
        if (compareMode)
            return Handle::none;
        const auto r = plotRect();
        Handle best = Handle::none;
        float bestDist = 14.0f;
        for (auto h : { Handle::lowCut, Handle::highCut, Handle::bass, Handle::presence, Handle::air })
        {
            const float d = pos.getDistanceFrom (handlePoint (h, r));
            if (d < bestDist)
            {
                bestDist = d;
                best = h;
            }
        }
        return best;
    }

    void MrTranslatePanel::TranslateGraph::resized()
    {
        const auto r = plotRect().toNearestInt();
        loadRefInlineButton.setBounds (r.withSizeKeepingCentre (156, 30).translated (0, 18));
        loadRefInlineButton.setVisible (compareMode && ! hasReference);
    }

    void MrTranslatePanel::TranslateGraph::paint (juce::Graphics& g)
    {
        const auto bounds = getLocalBounds().toFloat();
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (bounds, 6.0f);
        g.setColour (colour::line);
        g.drawRoundedRectangle (bounds.reduced (0.5f), 6.0f, 1.0f);

        const auto r = plotRect();
        if (r.getWidth() < 40.0f || r.getHeight() < 30.0f)
            return;

        // Vertical log-frequency grid
        constexpr double freqTicks[] = { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 };
        constexpr const char* freqLabels[] = { "20", "50", "100", "200", "500", "1k", "2k", "5k", "10k", "20k" };
        g.setFont (monoFont (type::caption));
        for (int i = 0; i < 10; ++i)
        {
            const float x = freqToX (freqTicks[i], r);
            g.setColour (colour::line.withAlpha (0.45f));
            g.drawVerticalLine (static_cast<int> (std::lround (x)), r.getY(), r.getBottom());
            g.setColour (colour::textDim);
            g.drawFittedText (freqLabels[i],
                              juce::Rectangle<int> (static_cast<int> (x) - 18, static_cast<int> (r.getBottom()) + 2, 36, 14),
                              juce::Justification::centred, 1);
        }

        // Horizontal grid lines (5 rows matching SVG)
        constexpr int filterTicks[] = { 12, 0, -12, -24, -36 };
        constexpr int specTicks[] = { -12, -30, -48, -66, -84 };
        for (int i = 0; i < 5; ++i)
        {
            const float y = filterDbToY (static_cast<double> (filterTicks[i]), r);
            const bool isZero = (! compareMode && filterTicks[i] == 0);
            g.setColour (isZero ? colour::accent.withAlpha (0.35f) : colour::line.withAlpha (0.45f));
            g.drawHorizontalLine (static_cast<int> (std::lround (y)), r.getX(), r.getRight());

            g.setColour (colour::textDim);
            if (! compareMode)
            {
                const auto lTxt = filterTicks[i] > 0 ? ("+" + juce::String (filterTicks[i])) : juce::String (filterTicks[i]);
                g.drawFittedText (lTxt, juce::Rectangle<int> (2, static_cast<int> (y) - 7, 34, 14), juce::Justification::centredRight, 1);
                g.drawFittedText (juce::String (specTicks[i]),
                                  juce::Rectangle<int> (static_cast<int> (r.getRight()) + 4, static_cast<int> (y) - 7, 34, 14),
                                  juce::Justification::centredLeft, 1);
            }
            else
            {
                g.drawFittedText (juce::String (specTicks[i]),
                                  juce::Rectangle<int> (2, static_cast<int> (y) - 7, 34, 14),
                                  juce::Justification::centredRight, 1);
            }
        }

        const auto mintCol = colour::success;
        const auto amberCol = colour::warning;
        const auto eqCol = activeProfile ? colour::accent : colour::textDim;

        auto buildSpecPath = [&] (const std::array<float, TranslationAnalysis::displayPoints>& dbArr) -> juce::Path
        {
            juce::Path p;
            for (int i = 0; i < TranslationAnalysis::displayPoints; ++i)
            {
                const float x = freqToX (TranslationAnalysis::pointFrequencyHz (i), r);
                const float y = specDbToY (dbArr[static_cast<std::size_t> (i)], r);
                if (i == 0) p.startNewSubPath (x, y);
                else        p.lineTo (x, y);
            }
            return p;
        };

        if (! compareMode)
        {
            // Monitored spectrum trace (mint fill + stroke)
            if (curves.hasMonitored)
            {
                auto sp = buildSpecPath (curves.monitoredDb);
                juce::Path fill (sp);
                fill.lineTo (r.getRight(), r.getBottom());
                fill.lineTo (r.getX(), r.getBottom());
                fill.closeSubPath();
                g.setGradientFill (juce::ColourGradient (mintCol.withAlpha (0.28f), r.getX(), r.getY(),
                                                         mintCol.withAlpha (0.02f), r.getX(), r.getBottom(), false));
                g.fillPath (fill);
                g.setColour (mintCol.withAlpha (0.85f));
                g.strokePath (sp, juce::PathStrokeType (1.5f));
            }

            // Exact filter response curve from TranslateFilterChain coefficients
            juce::Path respPath;
            constexpr int steps = 160;
            for (int i = 0; i < steps; ++i)
            {
                const double f = TranslationAnalysis::pointFrequencyHz (i);
                const double db = dsp::evaluateTranslateResponseDb (chain, f, sampleRate);
                const float x = freqToX (f, r);
                const float y = filterDbToY (db, r);
                if (i == 0) respPath.startNewSubPath (x, y);
                else        respPath.lineTo (x, y);
            }
            g.setColour (eqCol);
            g.strokePath (respPath, juce::PathStrokeType (2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // 5 Draggable control handles (Low cut, High cut, Bass, Presence, Air)
            for (auto h : { Handle::lowCut, Handle::highCut, Handle::bass, Handle::presence, Handle::air })
            {
                const auto pt = handlePoint (h, r);
                const bool hot = (h == hoverHandle || h == dragHandle);
                const float rad = hot ? 6.5f : 5.0f;
                g.setColour (colour::canvas);
                g.fillEllipse (pt.x - rad, pt.y - rad, rad * 2.0f, rad * 2.0f);
                g.setColour (hot ? colour::text : eqCol);
                g.drawEllipse (pt.x - rad, pt.y - rad, rad * 2.0f, rad * 2.0f, 2.2f);
            }
        }
        else
        {
            if (! hasReference)
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::body, Weight::medium));
                g.drawFittedText ("Load a reference track to compare aligned Mix and Reference spectra.",
                                  r.toNearestInt().withTrimmedBottom (32), juce::Justification::centred, 2);
            }
            else
            {
                if (curves.hasMix)
                {
                    auto mixP = buildSpecPath (curves.mixDb);
                    g.setColour (mintCol);
                    g.strokePath (mixP, juce::PathStrokeType (1.9f));
                }
                if (curves.hasRef && ! refPastEof)
                {
                    auto refP = buildSpecPath (curves.refDb);
                    juce::Path dashed;
                    const float dashes[] = { 6.0f, 4.0f };
                    juce::PathStrokeType (1.9f).createDashedStroke (dashed, refP, dashes, 2);
                    g.setColour (amberCol);
                    g.fillPath (dashed);
                }
                else
                {
                    const auto msg = refPastEof
                                         ? juce::String ("Reference ended before the current playhead.")
                                         : (refNotice.isNotEmpty() ? refNotice : juce::String ("Press Play to compare aligned Mix and Reference spectra."));
                    g.setColour (colour::textDim);
                    g.setFont (font (type::label, Weight::medium));
                    g.drawFittedText (msg, r.toNearestInt().reduced (16, 0), juce::Justification::centred, 2);
                }
            }
        }

        // Hover frequency/dB readout badge
        if (mouseInside && r.contains (mousePos))
        {
            const double hz = xToFreq (mousePos.x, r);
            juce::String readout = formatHzValue (hz, false, 0.0, false, 1e9);
            if (! compareMode)
                readout += "   " + formatSignedDb (dsp::evaluateTranslateResponseDb (chain, hz, sampleRate));
            const auto badge = juce::Rectangle<float> (r.getRight() - 150.0f, r.getY() + 4.0f, 146.0f, 20.0f);
            g.setColour (colour::panel.withAlpha (0.88f));
            g.fillRoundedRectangle (badge, 4.0f);
            g.setColour (colour::text);
            g.setFont (monoFont (type::caption));
            g.drawFittedText (readout, badge.toNearestInt(), juce::Justification::centred, 1);
        }
    }

    void MrTranslatePanel::TranslateGraph::mouseMove (const juce::MouseEvent& e)
    {
        mouseInside = true;
        mousePos = e.position;
        const auto h = hitTestHandle (e.position);
        if (h != hoverHandle)
        {
            hoverHandle = h;
            setMouseCursor (h == Handle::lowCut || h == Handle::highCut
                                ? juce::MouseCursor::LeftRightResizeCursor
                                : (h != Handle::none ? juce::MouseCursor::UpDownResizeCursor
                                                     : juce::MouseCursor::NormalCursor));
        }
        repaint();
    }

    void MrTranslatePanel::TranslateGraph::mouseExit (const juce::MouseEvent&)
    {
        mouseInside = false;
        hoverHandle = Handle::none;
        setMouseCursor (juce::MouseCursor::NormalCursor);
        repaint();
    }

    void MrTranslatePanel::TranslateGraph::mouseDown (const juce::MouseEvent& e)
    {
        if (compareMode)
            return;
        dragHandle = hitTestHandle (e.position);
        if (dragHandle != Handle::none && onGestureBegin)
            onGestureBegin();
    }

    void MrTranslatePanel::TranslateGraph::mouseDrag (const juce::MouseEvent& e)
    {
        if (dragHandle == Handle::none)
            return;
        const auto r = plotRect();
        auto next = profile;
        switch (dragHandle)
        {
            case Handle::lowCut:
                next.lowCutHz = static_cast<float> (xToFreq (e.position.x, r));
                break;
            case Handle::highCut:
                next.highCutHz = static_cast<float> (xToFreq (e.position.x, r));
                break;
            case Handle::bass:
                next.bassDb = static_cast<float> (yToFilterDb (e.position.y, r));
                break;
            case Handle::presence:
                next.presenceDb = static_cast<float> (yToFilterDb (e.position.y, r));
                break;
            case Handle::air:
                next.airDb = static_cast<float> (yToFilterDb (e.position.y, r));
                break;
            case Handle::none:
                break;
        }
        next = dsp::sanitizeTranslateProfile (next);
        if (next != profile)
        {
            profile = next;
            chain = dsp::computeTranslateFilterChain (profile, sampleRate);
            if (onProfileEdited)
                onProfileEdited (profile);
            repaint();
        }
    }

    void MrTranslatePanel::TranslateGraph::mouseUp (const juce::MouseEvent&)
    {
        if (dragHandle != Handle::none)
        {
            dragHandle = Handle::none;
            if (onGestureEnd)
                onGestureEnd();
        }
    }

    void MrTranslatePanel::TranslateGraph::mouseDoubleClick (const juce::MouseEvent& e)
    {
        const auto h = hitTestHandle (e.position);
        if (h == Handle::none)
            return;
        auto next = profile;
        if (h == Handle::lowCut)        next.lowCutHz = 20.0f;
        else if (h == Handle::highCut)  next.highCutHz = 20000.0f;
        else if (h == Handle::bass)     next.bassDb = 0.0f;
        else if (h == Handle::presence) next.presenceDb = 0.0f;
        else if (h == Handle::air)      next.airDb = 0.0f;
        if (onGestureBegin) onGestureBegin();
        profile = dsp::sanitizeTranslateProfile (next);
        chain = dsp::computeTranslateFilterChain (profile, sampleRate);
        if (onProfileEdited) onProfileEdited (profile);
        if (onGestureEnd) onGestureEnd();
        repaint();
    }

    // ---------------------------------------------------------------------------------
    // MrTranslatePanel

    MrTranslatePanel::MrTranslatePanel (Studio& s)
        : studio (s),
          prefs (s.translatePreferences())
    {
        setWantsKeyboardFocus (true);

        // Header controls
        backButton.setTitle ("Back to Verify");
        backButton.setTooltip ("Return to Master > Verify and disengage monitor simulation (Esc)");
        backButton.onClick = [this] { exitWorkspace (true); };
        addAndMakeVisible (backButton);

        sourceSeg.setAccentSelected (true);
        sourceSeg.onChange = [this] (int idx)
        {
            setSource (idx == 1 ? dsp::TranslateSource::reference : dsp::TranslateSource::mix);
        };
        addAndMakeVisible (sourceSeg);

        presetButton.setTitle ("Mr Translate preset");
        presetButton.setTooltip ("Choose a factory device preset or saved user preset");
        presetButton.onClick = [this] { showPresetMenu(); };
        addAndMakeVisible (presetButton);

        bankSeg.setAccentSelected (true);
        bankSeg.onChange = [this] (int idx) { setActiveBank (idx); };
        addAndMakeVisible (bankSeg);

        copyBankButton.setTitle ("Copy monitor bank");
        copyBankButton.setTooltip ("Copy the active bank into the other bank without overwriting the source");
        copyBankButton.onClick = [this] { copyActiveBankToOther(); };
        addAndMakeVisible (copyBankButton);

        activeButton.setTitle ("Device simulation");
        activeButton.setTooltip ("Turn all Mr Translate monitor processing on or off (including Level). Choosing a device turns it on.");
        activeButton.onClick = [this] { setActiveAudition (! liveActive); };
        addAndMakeVisible (activeButton);

        moreButton.setTitle ("More Mr Translate options");
        moreButton.setTooltip ("Save preset, restore, undo/redo, reference, help, scale");
        moreButton.onClick = [this] { showMoreMenu(); };
        addAndMakeVisible (moreButton);

        compactSectionSeg.setAccentSelected (true);
        compactSectionSeg.onChange = [this] (int idx)
        {
            compactControlsTab = (idx == 1);
            resized();
            repaint();
        };
        addChildComponent (compactSectionSeg);

        // 6 Primary Device Tiles in canonical order
        const auto& factory = dsp::translateFactoryPresets();
        for (std::size_t i = 0; i < dsp::translateTileCount; ++i)
        {
            tiles[i] = std::make_unique<DeviceTileButton> (factory[i]);
            tiles[i]->onClick = [this, i] { selectDeviceTile (i); };
            addAndMakeVisible (*tiles[i]);
        }

        // Graph tabs + canvas
        graphTabSeg.setAccentSelected (true);
        graphTabSeg.onChange = [this] (int idx)
        {
            graph.setMode (idx == 1);
            syncReferenceAvailability();
            repaint();
        };
        addAndMakeVisible (graphTabSeg);

        graph.onGestureBegin = [this] { pushLocalUndoCheckpoint(); };
        graph.onProfileEdited = [this] (const dsp::TranslateProfile& p) { applyProfileEdit (p, false); };
        graph.onLoadReference = [this] { if (onLoadReference) onLoadReference(); };
        addAndMakeVisible (graph);

        // Status card toggles
        matchButton.setTitle ("Match levels");
        matchButton.setTooltip ("Weighted level compensation (+/-12 dB) so tonal balance is judged at equal loudness");
        matchButton.onClick = [this]
        {
            pushLocalUndoCheckpoint();
            auto p = prefs.currentBank().profile;
            p.matchLevels = ! p.matchLevels;
            applyProfileEdit (p, false);
        };
        addAndMakeVisible (matchButton);

        monoButton.setTitle ("Mono");
        monoButton.setTooltip ("Fold stereo to mono while remembering your Width setting");
        monoButton.onClick = [this]
        {
            pushLocalUndoCheckpoint();
            auto p = prefs.currentBank().profile;
            p.mono = ! p.mono;
            applyProfileEdit (p, false);
        };
        addAndMakeVisible (monoButton);

        // 7 Rotary Dials (left: Low cut, High cut, Width; center hero: Level; right: Bass, Presence, Air)
        dials[0] = std::make_unique<TranslateDial> ("Low cut", 20.0, 550.0, 20.0, 1.0, true, false, colour::success);
        dials[0]->setFormatter ([] (double v) { return formatHzValue (v, true, 20.0, false, 550.0); });
        dials[0]->setParser ([] (const juce::String& t) { return parseFreqText (t, 20.0); });

        dials[1] = std::make_unique<TranslateDial> ("High cut", 3000.0, 20000.0, 20000.0, 10.0, true, false, colour::success);
        dials[1]->setFormatter ([] (double v) { return formatHzValue (v, false, 3000.0, true, 20000.0); });
        dials[1]->setParser ([] (const juce::String& t) { return parseFreqText (t, 20000.0); });

        dials[2] = std::make_unique<TranslateDial> ("Width", 0.0, 150.0, 100.0, 1.0, false, false, colour::success);
        dials[2]->setFormatter ([] (double v) { return juce::String (static_cast<int> (std::lround (v))) + "%"; });

        dials[3] = std::make_unique<TranslateDial> ("Level", -18.0, 6.0, 0.0, 0.1, false, true, colour::accent);
        dials[3]->setFormatter (formatSignedDb);

        dials[4] = std::make_unique<TranslateDial> ("Bass", -12.0, 12.0, 0.0, 0.1, false, false, colour::solo);
        dials[4]->setFormatter (formatSignedDb);

        dials[5] = std::make_unique<TranslateDial> ("Presence", -9.0, 9.0, 0.0, 0.1, false, false, colour::solo);
        dials[5]->setFormatter (formatSignedDb);

        dials[6] = std::make_unique<TranslateDial> ("Air", -12.0, 12.0, 0.0, 0.1, false, false, colour::solo);
        dials[6]->setFormatter (formatSignedDb);

        for (std::size_t i = 0; i < dials.size(); ++i)
        {
            auto applyDialValue = [this, i] (double val, bool isWheel)
            {
                auto p = prefs.currentBank().profile;
                switch (static_cast<DialId> (i))
                {
                    case DialId::lowCut:   p.lowCutHz = static_cast<float> (val); break;
                    case DialId::highCut:  p.highCutHz = static_cast<float> (val); break;
                    case DialId::width:
                        p.widthPct = static_cast<float> (val);
                        // Editing Width releases the local Mono override (Spec §5).
                        p.mono = false;
                        break;
                    case DialId::level:    p.levelDb = static_cast<float> (val); break;
                    case DialId::bass:     p.bassDb = static_cast<float> (val); break;
                    case DialId::presence: p.presenceDb = static_cast<float> (val); break;
                    case DialId::air:      p.airDb = static_cast<float> (val); break;
                    case DialId::count:    break;
                }
                applyProfileEdit (p, isWheel);
            };

            dials[i]->onGestureBegin = [this] { pushLocalUndoCheckpoint(); };
            dials[i]->onValueChanged = [applyDialValue] (double v) { applyDialValue (v, false); };
            dials[i]->onWheelEdited = [this, applyDialValue] (double v)
            {
                const auto now = juce::Time::getMillisecondCounter();
                if (! wheelCoalescing || (now - lastWheelUndoMs) > 350u)
                    pushLocalUndoCheckpoint();
                wheelCoalescing = true;
                lastWheelUndoMs = now;
                applyDialValue (v, true);
            };
            addAndMakeVisible (*dials[i]);
        }

        refreshUiFromState();
    }

    MrTranslatePanel::~MrTranslatePanel()
    {
        exitWorkspace (false);
    }

    void MrTranslatePanel::enterWorkspace (bool transferFromLegacyRef)
    {
        workspaceOpen = true;
        prefs = studio.translatePreferences();
        liveActive = true;   // Opens On, like the other Mr plugins (ADR-0229)
        liveSource = dsp::TranslateSource::mix;
        transientNotice.clear();

        if (transferFromLegacyRef)
        {
            studio.stopPreview();
            if (studio.masterReference().valid())
                transientNotice = "Stopped standalone Ref preview; switched to Mix at the DAW playhead.";
        }

        analysis.clearHistory();
        analysis.setRunning (true);
        pushLiveStateToEngine();
        syncReferenceAvailability();
        refreshUiFromState();
        startTimerHz (25);
    }

    void MrTranslatePanel::exitWorkspace (bool invokeBackCallback)
    {
        const bool wasOpen = workspaceOpen;
        workspaceOpen = false;
        liveActive = false;
        liveSource = dsp::TranslateSource::mix;
        stopTimer();
        analysis.setRunning (false);
        analysis.clearHistory();
        studio.disengageTranslate();

        for (auto& d : dials)
            if (d != nullptr)
                d->cancelInlineEditor();

        if (wasOpen && invokeBackCallback && onBackToVerify)
            onBackToVerify();
    }

    void MrTranslatePanel::syncReferenceAvailability()
    {
        const auto& ref = studio.masterReference();
        const bool hasRef = ref.valid();
        if (! hasRef && liveSource == dsp::TranslateSource::reference)
        {
            liveSource = dsp::TranslateSource::mix;
            pushLiveStateToEngine();
        }
        juce::String notice;
        if (hasRef && ! ref.matchMeasured)
            notice = "Master match pending (-3.0 dB fallback)";
        else if (transientNotice.isNotEmpty())
            notice = transientNotice;
        graph.setReferenceStatus (hasRef, lastTelemetry.referencePastEof, notice);
        sourceSeg.setSelected (liveSource == dsp::TranslateSource::reference ? 1 : 0, false);
    }

    void MrTranslatePanel::pushLiveStateToEngine()
    {
        dsp::TranslateControlState st;
        st.open = workspaceOpen;
        st.active = workspaceOpen && liveActive;
        st.source = (workspaceOpen && studio.masterReference().valid()) ? liveSource : dsp::TranslateSource::mix;
        st.profile = prefs.currentBank().profile;
        studio.setTranslateState (st);
    }

    void MrTranslatePanel::pushLocalUndoCheckpoint()
    {
        if (localUndoStack.size() >= 64u)
            localUndoStack.erase (localUndoStack.begin());
        localUndoStack.push_back (prefs);
        localRedoStack.clear();
    }

    bool MrTranslatePanel::localUndo()
    {
        if (localUndoStack.empty())
            return false;
        localRedoStack.push_back (prefs);
        prefs = std::move (localUndoStack.back());
        localUndoStack.pop_back();
        studio.setTranslatePreferences (prefs);
        pushLiveStateToEngine();
        refreshUiFromState();
        return true;
    }

    bool MrTranslatePanel::localRedo()
    {
        if (localRedoStack.empty())
            return false;
        localUndoStack.push_back (prefs);
        prefs = std::move (localRedoStack.back());
        localRedoStack.pop_back();
        studio.setTranslatePreferences (prefs);
        pushLiveStateToEngine();
        refreshUiFromState();
        return true;
    }

    void MrTranslatePanel::applyProfileEdit (const dsp::TranslateProfile& next, bool /*fromDialWheel*/)
    {
        prefs.currentBank().profile = dsp::sanitizeTranslateProfile (next);
        studio.setTranslatePreferences (prefs);
        pushLiveStateToEngine();
        refreshUiFromState();
    }

    void MrTranslatePanel::selectDeviceTile (std::size_t tileIndex)
    {
        if (tileIndex >= dsp::translateTileCount)
            return;
        pushLocalUndoCheckpoint();
        const auto& fp = dsp::translateFactoryPresets()[tileIndex];
        auto& bank = prefs.currentBank();
        // Spec §5: Tile changes preserve Match and Level!
        const float keepLevel = bank.profile.levelDb;
        const bool keepMatch = bank.profile.matchLevels;
        bank.deviceKey = fp.key;
        bank.presetKey = fp.key;
        bank.profile = fp.profile;
        bank.profile.levelDb = keepLevel;
        bank.profile.matchLevels = keepMatch;
        studio.setTranslatePreferences (prefs);
        engageForChosenDevice();
        pushLiveStateToEngine();
        refreshUiFromState();
    }

    void MrTranslatePanel::selectFactoryPreset (const std::string& key)
    {
        const auto* fp = dsp::findTranslateFactoryPreset (key);
        if (fp == nullptr)
            return;
        pushLocalUndoCheckpoint();
        auto& bank = prefs.currentBank();
        // Spec §5: Loading a complete factory preset restores BOTH Match = On and Level = 0.0 dB!
        bank.deviceKey = fp->key;
        bank.presetKey = fp->key;
        bank.profile = fp->profile;
        bank.profile.matchLevels = true;
        bank.profile.levelDb = 0.0f;
        studio.setTranslatePreferences (prefs);
        engageForChosenDevice();
        pushLiveStateToEngine();
        refreshUiFromState();
    }

    void MrTranslatePanel::selectUserPreset (const std::string& id)
    {
        for (const auto& up : prefs.userPresets)
        {
            if (up.id == id)
            {
                pushLocalUndoCheckpoint();
                auto& bank = prefs.currentBank();
                bank.deviceKey = up.deviceKey;
                bank.presetKey = "user:" + up.id;
                bank.profile = dsp::sanitizeTranslateProfile (up.profile);
                studio.setTranslatePreferences (prefs);
                engageForChosenDevice();
                pushLiveStateToEngine();
                refreshUiFromState();
                return;
            }
        }
    }

    void MrTranslatePanel::engageForChosenDevice()
    {
        // Choosing a device means "let me hear it" (ADR-0229). The caller pushes the state to the engine.
        if (! workspaceOpen || liveActive)
            return;
        liveActive = true;
        transientNotice.clear();
    }

    void MrTranslatePanel::syncLiveStateFromEngine()
    {
        if (! workspaceOpen)
            return;
        const auto engine = studio.translateState();
        if (engine.open && engine.active == liveActive)
            return;

        // Recording, a song change or an audio device restart switched the engine off: never keep showing On.
        if (liveActive || liveSource == dsp::TranslateSource::reference)
            transientNotice = "Turned off by recording, a song change or an audio restart.";
        liveActive = false;
        liveSource = dsp::TranslateSource::mix;
        pushLiveStateToEngine();   // reopens the analysis tap, so the graph keeps running
        refreshUiFromState();
    }

    void MrTranslatePanel::setActiveAudition (bool on)
    {
        if (liveActive == on)
            return;
        liveActive = on;
        transientNotice.clear();
        pushLiveStateToEngine();
        refreshUiFromState();
    }

    void MrTranslatePanel::setSource (dsp::TranslateSource source)
    {
        if (source == dsp::TranslateSource::reference && ! studio.masterReference().valid())
        {
            liveSource = dsp::TranslateSource::mix;
            transientNotice = "Load a reference track first to audition Reference.";
            sourceSeg.setSelected (0, false);
            pushLiveStateToEngine();
            repaint();
            return;
        }
        if (liveSource != source)
        {
            liveSource = source;
            transientNotice.clear();
            analysis.clearHistory();
            pushLiveStateToEngine();
            refreshUiFromState();
        }
    }

    void MrTranslatePanel::setActiveBank (int bankIndex)
    {
        const int next = (bankIndex == 1) ? 1 : 0;
        if (prefs.activeBank == next)
            return;
        prefs.activeBank = next;
        studio.setTranslatePreferences (prefs);
        pushLiveStateToEngine();
        refreshUiFromState();
    }

    void MrTranslatePanel::copyActiveBankToOther()
    {
        pushLocalUndoCheckpoint();
        prefs.copyActiveBankToOther();
        studio.setTranslatePreferences (prefs);
        refreshUiFromState();
    }

    void MrTranslatePanel::restoreActivePreset()
    {
        const auto& bank = prefs.currentBank();
        if (bank.presetKey.rfind ("user:", 0) == 0)
            selectUserPreset (bank.presetKey.substr (5));
        else if (dsp::findTranslateFactoryPreset (bank.presetKey) != nullptr)
            selectFactoryPreset (bank.presetKey);
        else
            selectFactoryPreset (bank.deviceKey);
    }

    void MrTranslatePanel::saveCurrentAsUserPreset (const juce::String& name)
    {
        const auto clean = name.trim();
        if (clean.isEmpty())
            return;
        pushLocalUndoCheckpoint();
        TranslateUserPreset up;
        up.id = "preset-" + std::to_string (juce::Time::currentTimeMillis());
        up.name = clean.toStdString();
        up.deviceKey = prefs.currentBank().deviceKey;
        up.profile = prefs.currentBank().profile;
        prefs.userPresets.push_back (up);
        prefs.currentBank().presetKey = "user:" + up.id;
        studio.setTranslatePreferences (prefs);
        refreshUiFromState();
    }

    void MrTranslatePanel::deleteActiveUserPreset()
    {
        const auto& key = prefs.currentBank().presetKey;
        if (key.rfind ("user:", 0) != 0)
            return;
        const auto id = key.substr (5);
        pushLocalUndoCheckpoint();
        prefs.userPresets.erase (
            std::remove_if (prefs.userPresets.begin(), prefs.userPresets.end(),
                            [&id] (const auto& up) { return up.id == id; }),
            prefs.userPresets.end());
        prefs.currentBank().presetKey = prefs.currentBank().deviceKey;
        studio.setTranslatePreferences (prefs);
        refreshUiFromState();
    }

    juce::String MrTranslatePanel::activePresetDisplayName() const
    {
        const auto& bank = prefs.currentBank();
        if (bank.presetKey.rfind ("user:", 0) == 0)
        {
            const auto id = bank.presetKey.substr (5);
            for (const auto& up : prefs.userPresets)
            {
                if (up.id == id)
                {
                    const bool mod = ! dsp::translateToneMatches (bank.profile, up.profile);
                    return juce::String::fromUTF8 (up.name.c_str()) + (mod ? " *" : "");
                }
            }
        }
        if (const auto* fp = dsp::findTranslateFactoryPreset (bank.presetKey))
        {
            const bool mod = ! dsp::translateToneMatches (bank.profile, fp->profile);
            return juce::String (fp->name) + (mod ? " *" : "");
        }
        return "Custom";
    }

    juce::String MrTranslatePanel::activeDeviceTitle() const
    {
        if (const auto* fp = dsp::findTranslateFactoryPreset (prefs.currentBank().deviceKey))
            return fp->name;
        return "Custom";
    }

    juce::String MrTranslatePanel::activeListeningPrompt() const
    {
        if (const auto* fp = dsp::findTranslateFactoryPreset (prefs.currentBank().presetKey))
            return fp->prompt;
        if (const auto* dp = dsp::findTranslateFactoryPreset (prefs.currentBank().deviceKey))
            return dp->prompt;
        return "Compare vocal clarity, bass translation, and stereo focus against your mix.";
    }

    void MrTranslatePanel::styleAccentToggle (juce::TextButton& b, bool on)
    {
        b.setToggleState (on, juce::dontSendNotification);
        b.setColour (juce::TextButton::buttonColourId, on ? colour::accent : colour::raised);
        b.setColour (juce::TextButton::buttonOnColourId, colour::accent);
        b.setColour (juce::TextButton::textColourOffId, on ? colour::onAccent : colour::text);
        b.setColour (juce::TextButton::textColourOnId, colour::onAccent);
    }

    void MrTranslatePanel::refreshUiFromState()
    {
        const auto& bank = prefs.currentBank();
        const auto& p = bank.profile;

        sourceSeg.setSelected (liveSource == dsp::TranslateSource::reference ? 1 : 0, false);
        bankSeg.setSelected (prefs.activeBank, false);
        copyBankButton.setButtonText (prefs.activeBank == 0 ? "A -> B" : "B -> A");
        presetButton.setButtonText (activePresetDisplayName() + "  v");

        styleAccentToggle (activeButton, liveActive);
        activeButton.setButtonText (liveActive ? "On" : "Off");
        styleAccentToggle (matchButton, p.matchLevels);
        styleAccentToggle (monoButton, p.mono);
        monoButton.setButtonText (lastTelemetry.hostMonoActive ? "Mono (Host)" : "Mono");

        const auto& factory = dsp::translateFactoryPresets();
        for (std::size_t i = 0; i < dsp::translateTileCount; ++i)
            tiles[i]->setSelectedTile (bank.deviceKey == factory[i].key);

        dials[0]->setValue (p.lowCutHz, false);
        dials[1]->setValue (p.highCutHz, false);
        dials[2]->setValue (p.widthPct, false);
        dials[2]->setOverrideDisplayText (p.mono ? "Mono" : "");
        dials[3]->setValue (p.levelDb, false);
        dials[4]->setValue (p.bassDb, false);
        dials[5]->setValue (p.presenceDb, false);
        dials[6]->setValue (p.airDb, false);

        const double sr = studio.player().sampleRateInUse() > 0.0 ? studio.player().sampleRateInUse() : 48000.0;
        graph.setProfile (p, liveActive, sr);
        repaint();
    }

    void MrTranslatePanel::showPresetMenu()
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Factory presets");
        const auto& factory = dsp::translateFactoryPresets();
        for (std::size_t i = 0; i < factory.size(); ++i)
        {
            const bool isCurrent = (prefs.currentBank().presetKey == factory[i].key);
            menu.addItem (static_cast<int> (i) + 1, factory[i].name, true, isCurrent);
        }
        if (! prefs.userPresets.empty())
        {
            menu.addSeparator();
            menu.addSectionHeader ("User presets");
            for (std::size_t i = 0; i < prefs.userPresets.size(); ++i)
            {
                const bool isCurrent = (prefs.currentBank().presetKey == "user:" + prefs.userPresets[i].id);
                menu.addItem (100 + static_cast<int> (i),
                              juce::String::fromUTF8 (prefs.userPresets[i].name.c_str()),
                              true, isCurrent);
            }
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetButton),
                            [this] (int r)
                            {
                                if (r >= 1 && r <= static_cast<int> (dsp::translateFactoryPresetCount))
                                    selectFactoryPreset (dsp::translateFactoryPresets()[static_cast<std::size_t> (r - 1)].key);
                                else if (r >= 100 && r < 100 + static_cast<int> (prefs.userPresets.size()))
                                    selectUserPreset (prefs.userPresets[static_cast<std::size_t> (r - 100)].id);
                            });
    }

    void MrTranslatePanel::showMoreMenu()
    {
        juce::PopupMenu menu;
        menu.addItem (1, "Save preset...");
        menu.addItem (2, "Restore preset");
        menu.addSeparator();
        menu.addItem (3, "Undo", canLocalUndo());
        menu.addItem (4, "Redo", canLocalRedo());
        const bool isUser = prefs.currentBank().presetKey.rfind ("user:", 0) == 0;
        menu.addItem (5, "Delete user preset", isUser);
        menu.addSeparator();
        menu.addItem (6, "Load reference...");
        menu.addItem (7, "Clean return (Mix + Bypass)");
        menu.addItem (8, "Mastering Verify help");
        juce::PopupMenu scaleMenu;
        for (const int pct : { 100, 125, 150, 175, 200 })
            scaleMenu.addItem (200 + pct, juce::String (pct) + "%", true, std::abs (uiScale * 100.0 - pct) < 1.0);
        menu.addSubMenu ("Scale", scaleMenu);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&moreButton),
                            [this] (int r)
                            {
                                if (r == 1) promptSaveUserPreset();
                                else if (r == 2) restoreActivePreset();
                                else if (r == 3) localUndo();
                                else if (r == 4) localRedo();
                                else if (r == 5) deleteActiveUserPreset();
                                else if (r == 6 && onLoadReference) onLoadReference();
                                else if (r == 7) { liveSource = dsp::TranslateSource::mix; setActiveAudition (false); }
                                else if (r == 8 && onOpenHelp) onOpenHelp();
                                else if (r >= 300 && r <= 400)
                                {
                                    uiScale = static_cast<double> (r - 200) / 100.0;
                                    resized();
                                    repaint();
                                }
                            });
    }

    void MrTranslatePanel::promptSaveUserPreset()
    {
        auto* alert = new juce::AlertWindow ("Save Mr Translate preset",
                                             "Name this monitor profile (saved in your local preferences, never inside the song).",
                                             juce::MessageBoxIconType::NoIcon);
        alert->addTextEditor ("name", activeDeviceTitle() + " Custom", "Preset name");
        alert->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        alert->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        alert->enterModalState (true, juce::ModalCallbackFunction::create ([this, alert] (int res)
        {
            if (res == 1)
                saveCurrentAsUserPreset (alert->getTextEditorContents ("name"));
        }), true);
    }

    void MrTranslatePanel::timerCallback()
    {
        if (! workspaceOpen || ! isShowing())
            return;

        lastTelemetry = studio.translateTelemetry();
        if (lastTelemetry.safetyReason != dsp::TranslateSafetyReason::none)
        {
            liveActive = false;
            liveSource = dsp::TranslateSource::mix;
            transientNotice = safetyReasonMessage (lastTelemetry.safetyReason);
            refreshUiFromState();
        }
        else
        {
            syncLiveStateFromEngine();
        }

        if (lastTelemetry.referencePastEof && liveSource == dsp::TranslateSource::reference)
        {
            transientNotice = "Reference ended — faded smoothly back to Mix.";
        }

        // Submit bounded snapshot to off-thread FFT worker (only when Graph is visible!)
        const bool graphVisible = ! compactSectionSeg.isVisible() || ! compactControlsTab;
        if (graphVisible)
        {
            const int copied = studio.readTranslateAnalysisTap (tapScratch, TranslationAnalysis::fftSize);
            if (copied > 0)
            {
                analysis.submit (std::move (tapScratch),
                                 prefs.currentBank().profile,
                                 liveActive,
                                 graph.isCompareMode());
            }
            const auto curves = analysis.latestCurves();
            if (curves.revision != lastCurveRevision)
            {
                lastCurveRevision = curves.revision;
                graph.setCurves (curves);
            }
        }

        syncReferenceAvailability();
        repaint (statusCardArea);
    }

    bool MrTranslatePanel::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey)
        {
            // Dismiss inline editor first before treating Escape as Back (Spec §4).
            for (auto& d : dials)
            {
                if (d != nullptr && d->isEditingInline())
                {
                    d->cancelInlineEditor();
                    return true;
                }
            }
            exitWorkspace (true);
            return true;
        }
        if (k.getModifiers().isCommandDown() && (k.getTextCharacter() == 'z' || k.getKeyCode() == 'Z'))
        {
            return k.getModifiers().isShiftDown() ? localRedo() : localUndo();
        }
        return false;
    }

    void MrTranslatePanel::lookAndFeelChanged()
    {
        refreshUiFromState();
    }

    void MrTranslatePanel::resized()
    {
        const auto full = getLocalBounds().reduced (10, 8);
        auto area = full;
        const int w = area.getWidth();
        const int h = area.getHeight();
        const bool narrow = (w < 840);
        const bool compactH = (h < 450);

        // 1. Header bar (wraps cleanly into 2 rows on narrow docks; never hides Back, Source, Active)
        const int rowH = 30;
        if (! narrow)
        {
            headerArea = area.removeFromTop (rowH);
            auto hdr = headerArea;
            backButton.setBounds (hdr.removeFromLeft (132));
            hdr.removeFromLeft (10);
            titleBadgeArea = hdr.removeFromLeft (std::min (240, std::max (140, hdr.getWidth() - 560)));

            moreButton.setBounds (hdr.removeFromRight (34));
            hdr.removeFromRight (6);
            activeButton.setBounds (hdr.removeFromRight (78));
            hdr.removeFromRight (6);
            copyBankButton.setBounds (hdr.removeFromRight (56));
            hdr.removeFromRight (4);
            bankSeg.setBounds (hdr.removeFromRight (66));
            hdr.removeFromRight (8);
            presetButton.setBounds (hdr.removeFromRight (std::min (158, std::max (104, hdr.getWidth() - 180))));
            hdr.removeFromRight (8);
            sourceSeg.setBounds (hdr.removeFromRight (std::min (168, std::max (120, hdr.getWidth()))));
        }
        else
        {
            auto hdr1 = area.removeFromTop (rowH);
            backButton.setBounds (hdr1.removeFromLeft (120));
            hdr1.removeFromLeft (8);
            moreButton.setBounds (hdr1.removeFromRight (32));
            hdr1.removeFromRight (6);
            activeButton.setBounds (hdr1.removeFromRight (72));
            hdr1.removeFromRight (6);
            sourceSeg.setBounds (hdr1.removeFromRight (146));
            titleBadgeArea = hdr1;

            area.removeFromTop (4);
            auto hdr2 = area.removeFromTop (rowH);
            copyBankButton.setBounds (hdr2.removeFromRight (56));
            hdr2.removeFromRight (4);
            bankSeg.setBounds (hdr2.removeFromRight (64));
            hdr2.removeFromRight (8);
            presetButton.setBounds (hdr2);
            headerArea = hdr1.getUnion (hdr2);
        }

        area.removeFromTop (8);

        // 2. Six Device Tiles (1x6 wide, 2x3 narrow)
        const int tileGap = 6;
        if (! narrow)
        {
            const int tileH = compactH ? 52 : 66;
            auto tileRow = area.removeFromTop (tileH);
            const int tileW = (tileRow.getWidth() - tileGap * 5) / 6;
            for (std::size_t i = 0; i < dsp::translateTileCount; ++i)
            {
                auto slot = (i == dsp::translateTileCount - 1) ? tileRow : tileRow.removeFromLeft (tileW);
                tiles[i]->setBounds (slot);
                if (i + 1 < dsp::translateTileCount)
                    tileRow.removeFromLeft (tileGap);
            }
        }
        else
        {
            const int tileH = compactH ? 42 : 48;
            for (int r = 0; r < 2; ++r)
            {
                auto tileRow = area.removeFromTop (tileH);
                const int tileW = (tileRow.getWidth() - tileGap * 2) / 3;
                for (int c = 0; c < 3; ++c)
                {
                    const std::size_t idx = static_cast<std::size_t> (r * 3 + c);
                    auto slot = (c == 2) ? tileRow : tileRow.removeFromLeft (tileW);
                    tiles[idx]->setBounds (slot);
                    if (c < 2)
                        tileRow.removeFromLeft (tileGap);
                }
                if (r == 0)
                    area.removeFromTop (tileGap);
            }
        }

        area.removeFromTop (8);

        // 3. Compact-height Graph | Controls tab bar when height < 450 px (e.g. 1313 x 439 dock)
        compactSectionSeg.setVisible (compactH);
        if (compactH)
        {
            compactSectionSeg.setBounds (area.removeFromTop (26).removeFromLeft (200));
            area.removeFromTop (6);
        }

        const bool showGraph = ! compactH || ! compactControlsTab;
        const bool showControls = ! compactH || compactControlsTab;

        // 4. Bottom Controls strip (7 dials)
        if (showControls)
        {
            const int ctrlH = compactH ? area.getHeight() : std::clamp (static_cast<int> (area.getHeight() * 0.36), 124, 168);
            controlsCardArea = compactH ? area : area.removeFromBottom (ctrlH);
            if (! compactH)
                area.removeFromBottom (8);

            auto inner = controlsCardArea.reduced (10, 6);
            const int heroW = std::min (150, inner.getWidth() / 5);
            const int sideW = std::max (44, (inner.getWidth() - heroW) / 6);

            for (int i = 0; i < 3; ++i)
                dials[static_cast<std::size_t> (i)]->setBounds (inner.removeFromLeft (sideW));
            dials[3]->setBounds (inner.removeFromLeft (heroW));
            for (int i = 4; i < 7; ++i)
            {
                auto slot = (i == 6) ? inner : inner.removeFromLeft (sideW);
                dials[static_cast<std::size_t> (i)]->setBounds (slot);
            }
        }
        else
        {
            controlsCardArea = {};
        }

        for (auto& d : dials)
            d->setVisible (showControls);

        // 5. Middle Graph + Status cards
        if (showGraph)
        {
            const int statusW = std::clamp (static_cast<int> (area.getWidth() * 0.285), 250, 360);
            statusCardArea = area.removeFromRight (statusW);
            area.removeFromRight (8);
            graphCardArea = area;

            auto gInner = graphCardArea.reduced (10, 8);
            auto gTop = gInner.removeFromTop (26);
            graphTabSeg.setBounds (gTop.removeFromLeft (188));
            gInner.removeFromTop (6);
            graph.setBounds (gInner);

            auto sInner = statusCardArea.reduced (12, 10);
            sInner.removeFromTop (26); // title + Approximation
            auto toggleRow = sInner.removeFromTop (28);
            const int halfW = (toggleRow.getWidth() - 6) / 2;
            matchButton.setBounds (toggleRow.removeFromLeft (halfW));
            toggleRow.removeFromLeft (6);
            monoButton.setBounds (toggleRow);
        }
        else
        {
            graphCardArea = {};
            statusCardArea = {};
        }

        graphTabSeg.setVisible (showGraph);
        graph.setVisible (showGraph);
        matchButton.setVisible (showGraph);
        monoButton.setVisible (showGraph);
    }

    void MrTranslatePanel::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);

        // Title + Monitor-Only badge
        if (titleBadgeArea.getWidth() > 40)
        {
            auto t = titleBadgeArea;
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            const int titleW = std::min (128, t.getWidth());
            g.drawFittedText ("Mr Translate", t.removeFromLeft (titleW), juce::Justification::centredLeft, 1);
            if (t.getWidth() >= 86)
            {
                t.removeFromLeft (6);
                g.setColour (colour::accent);
                g.fillEllipse (static_cast<float> (t.getX()), static_cast<float> (t.getCentreY() - 3), 7.0f, 7.0f);
                g.setFont (font (type::caption, Weight::semibold));
                g.drawFittedText ("MONITOR ONLY", t.withTrimmedLeft (11), juce::Justification::centredLeft, 1);
            }
        }

        auto drawCard = [&g] (juce::Rectangle<int> r)
        {
            if (r.isEmpty())
                return;
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r.toFloat(), 9.0f);
            g.setColour (colour::line);
            g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 9.0f, 1.0f);
        };

        drawCard (graphCardArea);
        drawCard (statusCardArea);
        drawCard (controlsCardArea);

        // Graph trace legend (distinguished by solid vs dashed stroke + labels, never colour alone)
        if (! graphCardArea.isEmpty())
        {
            auto legend = graphCardArea.reduced (12, 10).removeFromTop (24).withTrimmedLeft (196);
            if (legend.getWidth() > 140)
            {
                g.setFont (font (type::caption, Weight::medium));
                if (! graph.isCompareMode())
                {
                    auto rightEq = legend.removeFromRight (96);
                    g.setColour (liveActive ? colour::accent : colour::textDim);
                    g.drawLine (static_cast<float> (rightEq.getX()), static_cast<float> (rightEq.getCentreY()),
                                static_cast<float> (rightEq.getX() + 18), static_cast<float> (rightEq.getCentreY()), 2.4f);
                    g.setColour (colour::textDim);
                    g.drawFittedText ("Device EQ", rightEq.withTrimmedLeft (22), juce::Justification::centredLeft, 1);

                    auto monLbl = legend.removeFromRight (126);
                    g.setColour (colour::success);
                    g.drawLine (static_cast<float> (monLbl.getX()), static_cast<float> (monLbl.getCentreY()),
                                static_cast<float> (monLbl.getX() + 18), static_cast<float> (monLbl.getCentreY()), 2.0f);
                    g.setColour (colour::textDim);
                    g.drawFittedText ("Monitored", monLbl.withTrimmedLeft (22), juce::Justification::centredLeft, 1);
                }
                else
                {
                    auto refLbl = legend.removeFromRight (106);
                    g.setColour (colour::warning);
                    const float cy = static_cast<float> (refLbl.getCentreY());
                    g.drawLine (static_cast<float> (refLbl.getX()), cy, static_cast<float> (refLbl.getX() + 7), cy, 2.0f);
                    g.drawLine (static_cast<float> (refLbl.getX() + 11), cy, static_cast<float> (refLbl.getX() + 18), cy, 2.0f);
                    g.setColour (colour::textDim);
                    g.drawFittedText ("Reference", refLbl.withTrimmedLeft (22), juce::Justification::centredLeft, 1);

                    auto mixLbl = legend.removeFromRight (64);
                    g.setColour (colour::success);
                    g.drawLine (static_cast<float> (mixLbl.getX()), cy, static_cast<float> (mixLbl.getX() + 18), cy, 2.0f);
                    g.setColour (colour::textDim);
                    g.drawFittedText ("Mix", mixLbl.withTrimmedLeft (22), juce::Justification::centredLeft, 1);
                }
            }
        }

        // Status card contents
        if (! statusCardArea.isEmpty())
        {
            auto s = statusCardArea.reduced (12, 10);
            auto topRow = s.removeFromTop (24);
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawFittedText (activeDeviceTitle(), topRow.removeFromLeft (topRow.getWidth() - 96), juce::Justification::centredLeft, 1);
            g.setColour (liveActive ? colour::textDim : colour::warning);
            g.setFont (font (type::caption, Weight::medium));
            g.drawFittedText (liveActive ? "Approximation" : "Bypassed", topRow, juce::Justification::centredRight, 1);

            s.removeFromTop (36); // space occupied by Match levels & Mono buttons

            auto drawMetric = [&g] (juce::Rectangle<int> row, const juce::String& name, const juce::String& val, juce::Colour valCol)
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::label, Weight::medium));
                g.drawFittedText (name, row.removeFromLeft (row.getWidth() - 92), juce::Justification::centredLeft, 1);
                g.setColour (valCol);
                g.setFont (monoFont (type::label));
                g.drawFittedText (val, row, juce::Justification::centredRight, 1);
            };

            const bool matchOn = prefs.currentBank().profile.matchLevels;
            const juce::String trimTxt = (! liveActive || ! matchOn) ? "Off" : formatSignedDb (lastTelemetry.matchTrimDb);
            drawMetric (s.removeFromTop (20), "Match trim", trimTxt, (liveActive && matchOn) ? colour::success : colour::textDim);

            const juce::String corrTxt = lastTelemetry.correlationValid
                                             ? ((lastTelemetry.sourceCorrelation >= 0.0f ? "+" : "")
                                                + juce::String (lastTelemetry.sourceCorrelation, 2))
                                             : juce::String::fromUTF8 ("\xE2\x80\x94");
            const auto corrCol = ! lastTelemetry.correlationValid
                                     ? colour::textDim
                                     : (lastTelemetry.sourceCorrelation < 0.0f ? colour::warning : colour::success);
            drawMetric (s.removeFromTop (20), "Source correlation", corrTxt, corrCol);

            const juce::String peakTxt = (lastTelemetry.monitorPeakDbfs > -110.0f)
                                             ? (juce::String (lastTelemetry.monitorPeakDbfs, 1) + " dBFS")
                                             : juce::String::fromUTF8 ("\xE2\x80\x94");
            const auto peakCol = (lastTelemetry.monitorPeakDbfs > -0.5f) ? colour::warning : colour::success;
            drawMetric (s.removeFromTop (20), "Monitor peak", peakTxt, peakCol);

            if (transientNotice.isNotEmpty() || (studio.masterReference().valid() && ! studio.masterReference().matchMeasured))
            {
                const auto msg = transientNotice.isNotEmpty() ? transientNotice : juce::String ("Ref match pending (-3.0 dB)");
                g.setColour (colour::warning);
                g.setFont (font (type::caption, Weight::medium));
                g.drawFittedText (msg, s.removeFromTop (16), juce::Justification::centredLeft, 1);
            }

            if (s.getHeight() >= 42)
            {
                s.removeFromTop (6);
                g.setColour (colour::line);
                g.drawHorizontalLine (s.getY(), static_cast<float> (s.getX()), static_cast<float> (s.getRight()));
                s.removeFromTop (6);
                g.setColour (colour::accent);
                g.setFont (font (type::caption, Weight::semibold));
                g.drawFittedText ("LISTEN FOR", s.removeFromTop (15), juce::Justification::centredLeft, 1);
                g.setColour (colour::text);
                g.setFont (font (type::body, Weight::medium));
                g.drawFittedText (activeListeningPrompt(), s, juce::Justification::topLeft, 3);
            }
        }
    }
}
