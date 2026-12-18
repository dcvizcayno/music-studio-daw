#include "MrVocalRiderView.h"

#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <numbers>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr float kKnobStartDeg = 221.0f; // -139 deg from 12 o'clock (278 deg sweep)
        constexpr float kKnobEndDeg   = 499.0f; // +139 deg from 12 o'clock
        constexpr float kDegToRad     = juce::MathConstants<float>::pi / 180.0f;

        constexpr std::array<float, 7> kKnobCentersX {{ 81.0f, 214.0f, 347.0f, 480.0f, 613.0f, 746.0f, 879.0f }};
        constexpr float kKnobCenterY = 402.0f;
        constexpr float kKnobBoxSide = 68.0f;

        constexpr std::array<const char*, 7> kKnobLabels {{
            "Target", "Max up", "Max down", "Vocal sense", "Music sense", "Speed", "Pause hold"
        }};

        constexpr std::array<const char*, 11> kParamIds {{
            "rideGain", "mode", "target", "maxUp", "maxDown",
            "sensitivity", "smoothing", "pauseThresh", "breathProtect",
            "outputDb", "musicSense"
        }};

        constexpr std::array<float, 11> kParamDefaults {{
            0.0f, 0.0f, 0.0f, 3.0f, 3.0f, 65.0f, 140.0f, -42.0f, 1.0f, 0.0f, 100.0f
        }};

        [[nodiscard]] juce::File scaleSettingsFile()
        {
            return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                .getChildFile ("Music Studio")
                .getChildFile ("app.settings");
        }

        [[nodiscard]] bool parseNumericInput (const juce::String& raw, double& outVal)
        {
            auto cleaned = raw.trim().toLowerCase();
            cleaned = cleaned.replace ("db", "").replace ("ms", "").replace ("%", "").replace ("+", "").trim();
            if (cleaned.isEmpty())
                return false;
            const std::string utf = cleaned.toStdString();
            char* endPtr = nullptr;
            const double val = std::strtod (utf.c_str(), &endPtr);
            if (endPtr == utf.c_str() || ! std::isfinite (val))
                return false;
            while (*endPtr == ' ' || *endPtr == '\t')
                ++endPtr;
            if (*endPtr != '\0')
                return false;
            outVal = val;
            return true;
        }

        void drawVectorCheck (juce::Graphics& g, juce::Point<float> c, float sz, juce::Colour col, float stroke)
        {
            juce::Path p;
            p.startNewSubPath (c.x - sz * 0.42f, c.y + sz * 0.04f);
            p.lineTo (c.x - sz * 0.10f, c.y + sz * 0.36f);
            p.lineTo (c.x + sz * 0.44f, c.y - sz * 0.34f);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawVectorCross (juce::Graphics& g, juce::Point<float> c, float sz, juce::Colour col, float stroke)
        {
            const float h = sz * 0.34f;
            juce::Path p;
            p.startNewSubPath (c.x - h, c.y - h);
            p.lineTo (c.x + h, c.y + h);
            p.startNewSubPath (c.x + h, c.y - h);
            p.lineTo (c.x - h, c.y + h);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }

    // =========================================================================
    // Scoped v5.1 Knob LookAndFeel (pure Look-token driven, zero hardcoded hex)
    // =========================================================================
    struct MrVocalRiderView::KnobLookAndFeel final : public juce::LookAndFeel_V4
    {
        explicit KnobLookAndFeel (MrVocalRiderView& o) : owner (o) {}

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                               float startAngle, float endAngle, juce::Slider& slider) override
        {
            const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
            const float side = std::min (bounds.getWidth(), bounds.getHeight());
            const float scale = side / kKnobBoxSide;
            const auto centre = bounds.getCentre();
            const int paramIdx = static_cast<int> (slider.getProperties().getWithDefault ("mvrParamIndex", dsp::vocalRider::targetIndex));
            const bool isTarget = (paramIdx == dsp::vocalRider::targetIndex);
            const float r = (isTarget ? 26.0f : 25.0f) * scale;
            const float angle = startAngle + pos * (endAngle - startAngle);
            const auto activeCol = owner.bypassed ? colour::textDim : owner.semanticColourForParam (paramIdx);
            const auto& lk = currentLook();

            const juce::Colour dialBase = colour::controlHover;
            const juce::Colour shadeCol = colour::canvas;
            const juce::Colour hairCol = owner.cardHairlineColour();
            const juce::Colour strokeCol = owner.controlStrokeColour();

            // 1. Subtle drop shadow
            {
                juce::ColourGradient shGrad (shadeCol.withAlpha (lk.dark ? 0.65f : 0.22f),
                                             centre.x, centre.y + 4.0f * scale,
                                             shadeCol.withAlpha (0.0f),
                                             centre.x, centre.y + r + 8.0f * scale, true);
                g.setGradientFill (shGrad);
                g.fillEllipse (centre.x - (r + 5.0f * scale), centre.y - (r + 2.0f * scale),
                               (r + 5.0f * scale) * 2.0f, (r + 5.0f * scale) * 2.0f);
            }

            // 2. Dark recessed well
            g.setColour (colour::canvas);
            g.fillEllipse (centre.x - (r + 1.8f * scale), centre.y - (r + 1.8f * scale),
                           (r + 1.8f * scale) * 2.0f, (r + 1.8f * scale) * 2.0f);

            // 3. Perimeter radial ticks (20 divisions)
            const int ticks = scale < 0.70f ? 10 : 20;
            for (int k = 0; k <= ticks; ++k)
            {
                const bool major = (k % 5 == 0);
                const float deg = -139.0f + 278.0f * static_cast<float> (k) / static_cast<float> (ticks);
                const float rad = deg * kDegToRad;
                const float rIn = r + 2.6f * scale;
                const float rOut = r + (major ? 5.6f : 4.8f) * scale;
                const float sx0 = centre.x + rIn * std::sin (rad);
                const float sy0 = centre.y - rIn * std::cos (rad);
                const float sx1 = centre.x + rOut * std::sin (rad);
                const float sy1 = centre.y - rOut * std::cos (rad);
                g.setColour (major ? colour::textDim : strokeCol);
                g.drawLine (sx0, sy0, sx1, sy1, std::max (0.85f, (major ? 1.5f : 1.0f) * scale));
            }

            // 4. Track arc & zero-anchored (Target) or min-anchored active value arc with soft glow
            {
                juce::Path bgArc;
                bgArc.addCentredArc (centre.x, centre.y, r, r, 0.0f, startAngle, endAngle, true);
                g.setColour (colour::panel.interpolatedWith (colour::text, 0.26f));
                g.strokePath (bgArc, juce::PathStrokeType (std::max (2.0f, 3.2f * scale),
                                                           juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
            }

            float zeroAngle = startAngle;
            if (isTarget)
            {
                const float zeroNorm = static_cast<float> ((0.0 - slider.getMinimum()) / std::max (1.0e-6, slider.getMaximum() - slider.getMinimum()));
                zeroAngle = startAngle + zeroNorm * (endAngle - startAngle);
            }
            if (std::abs (angle - zeroAngle) > 0.008f)
            {
                const float a0 = std::min (zeroAngle, angle);
                const float a1 = std::max (zeroAngle, angle);
                juce::Path valArc;
                valArc.addCentredArc (centre.x, centre.y, r, r, 0.0f, a0, a1, true);
                g.setColour (activeCol.withAlpha (lk.dark ? 0.14f : 0.10f));
                g.strokePath (valArc, juce::PathStrokeType (std::max (5.0f, 9.5f * scale),
                                                            juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));
                g.setColour (activeCol.withAlpha (lk.dark ? 0.24f : 0.16f));
                g.strokePath (valArc, juce::PathStrokeType (std::max (3.5f, 5.5f * scale),
                                                            juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));
                g.setColour (activeCol);
                g.strokePath (valArc, juce::PathStrokeType (std::max (2.2f, 3.6f * scale),
                                                            juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));
            }

            // 5. Metallic outer bezel -> dark batten -> concentric grip rings -> radial face
            const float rOuter = r - 3.0f * scale;
            {
                juce::ColourGradient outerGrad (dialBase.interpolatedWith (colour::text, lk.dark ? 0.42f : 0.18f),
                                                centre.x, centre.y - rOuter,
                                                shadeCol.interpolatedWith (colour::text, lk.dark ? 0.25f : 0.08f),
                                                centre.x, centre.y + rOuter, false);
                g.setGradientFill (outerGrad);
                g.fillEllipse (centre.x - rOuter, centre.y - rOuter, rOuter * 2.0f, rOuter * 2.0f);
                g.setColour (shadeCol.withAlpha (0.85f));
                g.drawEllipse (centre.x - rOuter, centre.y - rOuter, rOuter * 2.0f, rOuter * 2.0f, std::max (0.8f, 1.0f * scale));
            }

            const float rBatten = r - 5.0f * scale;
            {
                juce::ColourGradient batGrad (dialBase.interpolatedWith (colour::text, 0.14f),
                                              centre.x - rBatten * 0.15f, centre.y - rBatten * 0.4f,
                                              colour::canvas,
                                              centre.x + rBatten, centre.y + rBatten, true);
                g.setGradientFill (batGrad);
                g.fillEllipse (centre.x - rBatten, centre.y - rBatten, rBatten * 2.0f, rBatten * 2.0f);
            }

            for (int ring = 0; ring < 3; ++ring)
            {
                const float rr = r - (6.0f + static_cast<float> (ring) * 1.25f) * scale;
                if (rr > 3.0f)
                {
                    g.setColour (colour::canvas.interpolatedWith (colour::text, 0.14f));
                    g.drawEllipse (centre.x - rr, centre.y - rr, rr * 2.0f, rr * 2.0f, 0.55f);
                }
            }

            const float rFace = r - 8.0f * scale;
            {
                juce::ColourGradient faceGrad (dialBase.interpolatedWith (colour::text, lk.dark ? 0.14f : 0.04f),
                                               centre.x - rFace * 0.15f, centre.y - rFace * 0.45f,
                                               dialBase.interpolatedWith (shadeCol, 0.45f),
                                               centre.x + rFace, centre.y + rFace, true);
                g.setGradientFill (faceGrad);
                g.fillEllipse (centre.x - rFace, centre.y - rFace, rFace * 2.0f, rFace * 2.0f);
                g.setColour (hairCol);
                g.drawEllipse (centre.x - rFace, centre.y - rFace, rFace * 2.0f, rFace * 2.0f, std::max (0.7f, 0.9f * scale));
            }

            // 6. Pointer radial + illuminated tip dot on arc
            {
                const float pRad = angle;
                const float x0 = centre.x + (r - 8.2f * scale) * std::sin (pRad);
                const float y0 = centre.y - (r - 8.2f * scale) * std::cos (pRad);
                const float x1 = centre.x + (r - 3.8f * scale) * std::sin (pRad);
                const float y1 = centre.y - (r - 3.8f * scale) * std::cos (pRad);
                g.setColour (colour::text);
                g.drawLine (x0, y0, x1, y1, std::max (1.6f, 2.5f * scale));

                const float tx = centre.x + r * std::sin (pRad);
                const float ty = centre.y - r * std::cos (pRad);
                const float dotR = std::max (2.0f, 3.1f * scale);
                g.setColour (activeCol);
                g.fillEllipse (tx - dotR, ty - dotR, dotR * 2.0f, dotR * 2.0f);
                g.setColour (colour::canvas);
                g.drawEllipse (tx - dotR, ty - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.8f, 1.0f * scale));
            }

            if (slider.hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawEllipse (centre.x - (r + 5.0f * scale), centre.y - (r + 5.0f * scale),
                               (r + 5.0f * scale) * 2.0f, (r + 5.0f * scale) * 2.0f, 1.6f);
            }
        }

    private:
        MrVocalRiderView& owner;
    };

    // =========================================================================
    // Custom v5.1 Toolbar / Graph / Footer Buttons (100% Look-token driven)
    // =========================================================================
    struct MrVocalRiderView::ActionButton final : public juce::Button
    {
        enum class Tone { accent, cyan, violet, mint, record, subtle };

        ActionButton (MrVocalRiderView& o, const juce::String& text, Tone t = Tone::accent)
            : juce::Button (text), owner (o), label (text), tone (t)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (text);
        }

        void setLabelText (const juce::String& next)
        {
            if (label != next) { label = next; setButtonText (next); setTitle (next); repaint(); }
        }

        void setActiveLook (bool on)
        {
            if (activeLook != on) { activeLook = on; repaint(); }
        }

        void setTone (Tone t)
        {
            if (tone != t) { tone = t; repaint(); }
        }

        void setFontScale (float f) { fontPt = f; }
        void setInfoIcon (bool on) { drawInfoIcon = on; repaint(); }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (r.getHeight() * 0.21f, 4.0f, 7.0f);

            juce::Colour activeFill = colour::accent;
            if (tone == Tone::cyan)        activeFill = owner.cyanColour();
            else if (tone == Tone::violet) activeFill = owner.violetColour();
            else if (tone == Tone::mint)   activeFill = owner.mintColour();
            else if (tone == Tone::record) activeFill = colour::record;

            const bool enabled = isEnabled();
            juce::Colour bg = colour::control;
            juce::Colour border = owner.controlStrokeColour();
            juce::Colour fg = colour::text;

            if (tone == Tone::subtle && ! activeLook)
            {
                bg = down ? colour::controlDown : (highlighted ? colour::controlHover : colour::panel.withAlpha (0.0f));
                border = highlighted ? owner.controlStrokeColour() : colour::panel.withAlpha (0.0f);
                fg = enabled ? colour::text : colour::textFaint;
            }
            else if (activeLook)
            {
                bg = down ? activeFill.darker (0.12f) : (highlighted ? activeFill.brighter (0.08f) : activeFill);
                border = activeFill;
                fg = (tone == Tone::accent) ? colour::onAccent
                                            : (currentLook().dark ? colour::canvas : colour::onAccent);
            }
            else
            {
                bg = down ? colour::controlDown : (highlighted ? colour::controlHover : colour::control);
                border = highlighted ? colour::accent.withAlpha (0.7f) : owner.controlStrokeColour();
                fg = enabled ? colour::text : colour::textFaint;
            }

            if (! enabled)
            {
                bg = bg.withMultipliedAlpha (0.48f);
                border = border.withMultipliedAlpha (0.48f);
                fg = colour::textFaint;
            }

            if (bg.getAlpha() > 0)
            {
                g.setColour (bg);
                g.fillRoundedRectangle (r, rad);
            }
            if (border.getAlpha() > 0 || hasKeyboardFocus (false))
            {
                g.setColour (hasKeyboardFocus (false) ? colour::accent : border);
                g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);
            }

            const float fSize = std::clamp (r.getHeight() * fontPt, 9.0f, 15.0f);
            g.setColour (fg);
            g.setFont (font (fSize, Weight::semibold));

            if (drawInfoIcon)
            {
                const float icSz = std::clamp (r.getHeight() * 0.50f, 10.0f, 16.0f);
                const float textW = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), label);
                const float totalW = icSz + 5.0f + textW;
                const float startX = r.getCentreX() - totalW * 0.5f;
                const auto icRect = juce::Rectangle<float> (startX, r.getCentreY() - icSz * 0.5f, icSz, icSz);
                const auto icCol = activeLook ? fg : (enabled ? colour::textDim : colour::textFaint);
                g.setColour (icCol);
                g.drawEllipse (icRect.reduced (1.0f), 1.4f);
                const float cx = icRect.getCentreX();
                const float cy = icRect.getCentreY();
                g.fillEllipse (cx - 0.9f, cy - icSz * 0.24f, 1.8f, 1.8f);
                g.drawLine (cx, cy - icSz * 0.04f, cx, cy + icSz * 0.26f, 1.4f);
                g.setColour (fg);
                g.drawText (label, juce::Rectangle<float> (startX + icSz + 5.0f, r.getY(), textW + 6.0f, r.getHeight()),
                            juce::Justification::centredLeft, true);
            }
            else
            {
                g.drawText (label, r.reduced (4.0f, 0.0f), juce::Justification::centred, true);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

    private:
        MrVocalRiderView& owner;
        juce::String label;
        Tone tone;
        bool activeLook = false;
        float fontPt = 0.42f;
        bool drawInfoIcon = false;
    };

    struct MrVocalRiderView::MenuPillButton final : public juce::Button
    {
        MenuPillButton (MrVocalRiderView& o, const juce::String& text)
            : juce::Button (text), owner (o), label (text)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (text);
        }

        void setLabelText (const juce::String& next)
        {
            if (label != next) { label = next; setTitle (next); repaint(); }
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (r.getHeight() * 0.21f, 4.0f, 7.0f);
            g.setColour (down ? colour::controlDown : (highlighted ? colour::controlHover : colour::control));
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : (highlighted ? colour::accent.withAlpha (0.7f) : owner.controlStrokeColour()));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const float pad = std::max (6.0f, r.getHeight() * 0.28f);
            auto inner = r.reduced (pad, 0.0f);
            auto chevRect = inner.removeFromRight (std::max (12.0f, r.getHeight() * 0.42f));

            juce::Path chev;
            const float cx = chevRect.getCentreX();
            const float cy = chevRect.getCentreY();
            const float cw = std::clamp (r.getHeight() * 0.13f, 2.5f, 4.5f);
            chev.startNewSubPath (cx - cw, cy - cw * 0.45f);
            chev.lineTo (cx, cy + cw * 0.55f);
            chev.lineTo (cx + cw, cy - cw * 0.45f);
            g.setColour (colour::textDim);
            g.strokePath (chev, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            g.setColour (isEnabled() ? colour::text : colour::textFaint);
            g.setFont (font (std::clamp (r.getHeight() * 0.40f, 9.0f, 14.0f), Weight::medium));
            g.drawText (label, inner, juce::Justification::centredLeft, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

    private:
        MrVocalRiderView& owner;
        juce::String label;
    };

    struct MrVocalRiderView::LegendToggleButton final : public juce::Button
    {
        LegendToggleButton (MrVocalRiderView& o, const juce::String& name, int idx)
            : juce::Button (name), owner (o), label (name), traceIdx (idx)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Toggle " + name + " trace");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool /*down*/) override
        {
            const auto r = getLocalBounds().toFloat();
            const bool on = owner.isTraceVisible (traceIdx);
            juce::Colour col = owner.controlStrokeColour();
            if (on)
            {
                if (traceIdx == 0) col = colour::textDim;
                else if (traceIdx == 1) col = owner.mintColour();
                else col = owner.cyanColour();
            }

            if (highlighted || hasKeyboardFocus (false))
            {
                g.setColour (colour::controlHover.withAlpha (0.55f));
                g.fillRoundedRectangle (r.reduced (1.0f), 5.0f);
                if (hasKeyboardFocus (false))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (r.reduced (1.0f), 5.0f, 1.4f);
                }
            }

            const float cy = r.getCentreY();
            const float x0 = r.getX() + 4.0f;
            const float lineW = std::clamp (r.getWidth() * 0.22f, 10.0f, 18.0f);
            g.setColour (col);
            if (traceIdx == 0)
            {
                const float dash[2] { 3.0f, 2.5f };
                g.drawDashedLine ({ x0, cy, x0 + lineW, cy }, dash, 2, 1.6f);
            }
            else
            {
                g.drawLine (x0, cy, x0 + lineW, cy, traceIdx == 2 ? 2.4f : 1.7f);
            }

            g.setFont (font (std::clamp (r.getHeight() * 0.45f, 9.5f, 13.5f), Weight::semibold));
            g.drawText (label, juce::Rectangle<float> (x0 + lineW + 5.0f, r.getY(), r.getRight() - (x0 + lineW + 5.0f), r.getHeight()),
                        juce::Justification::centredLeft, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

    private:
        MrVocalRiderView& owner;
        juce::String label;
        int traceIdx = 0;
    };

    struct MrVocalRiderView::ReadoutButton final : public juce::Button
    {
        ReadoutButton (MrVocalRiderView& o, int pIdx)
            : juce::Button ("Edit value"), owner (o), paramIndex (pIdx)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::IBeamCursor);
        }

        void setValueText (const juce::String& t)
        {
            if (text != t) { text = t; repaint(); }
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool /*down*/) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            if (highlighted || hasKeyboardFocus (false))
            {
                g.setColour (colour::controlHover.withAlpha (0.65f));
                g.fillRoundedRectangle (r, 4.0f);
                g.setColour (hasKeyboardFocus (false) ? colour::accent : owner.controlStrokeColour());
                g.drawRoundedRectangle (r, 4.0f, hasKeyboardFocus (false) ? 1.5f : 1.0f);
            }
            const auto col = owner.bypassed
                                 ? colour::textDim
                                 : owner.readableValueColour (owner.semanticColourForParam (paramIndex));
            g.setColour (col);
            g.setFont (monoFont (std::clamp (r.getHeight() * 0.68f, 9.5f, 15.5f)));
            g.drawText (text, r, juce::Justification::centred, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

    private:
        MrVocalRiderView& owner;
        int paramIndex = 0;
        juce::String text;
    };

    // =========================================================================
    // Non-Modal In-Editor Overlays (Help, Scrollable Phrase List, Conflict)
    // =========================================================================
    struct MrVocalRiderView::HelpOverlay final : public juce::Component
    {
        struct StepList final : public juce::Component
        {
            explicit StepList (const model::guides::Guide& g) : guide (g) {}

            void paint (juce::Graphics& gr) override
            {
                const int w = getWidth();
                int y = 4;

                gr.setColour (colour::textDim);
                gr.setFont (font (12.5f));
                const auto sumRect = juce::Rectangle<int> (8, y, std::max (80, w - 16), 44);
                gr.drawFittedText (juce::String::fromUTF8 (guide.summary.c_str()), sumRect, juce::Justification::topLeft, 3);
                y += 48;

                int idx = 1;
                for (const auto& step : guide.steps)
                {
                    const auto card = juce::Rectangle<float> (4.0f, static_cast<float> (y),
                                                              static_cast<float> (std::max (80, w - 8)), 108.0f);
                    gr.setColour (colour::raised);
                    gr.fillRoundedRectangle (card, 7.0f);
                    gr.setColour (colour::hairline);
                    gr.drawRoundedRectangle (card.reduced (0.5f), 7.0f, 1.0f);

                    auto inner = card.reduced (10.0f, 7.0f).toNearestInt();
                    gr.setColour (colour::accent);
                    gr.setFont (font (12.5f, Weight::semibold));
                    gr.drawText (juce::String (idx++) + ". " + juce::String::fromUTF8 (step.title.c_str()),
                                 inner.removeFromTop (20), juce::Justification::centredLeft, true);

                    gr.setColour (colour::text);
                    gr.setFont (font (11.5f));
                    gr.drawFittedText (juce::String::fromUTF8 (step.body.c_str()),
                                       inner.removeFromTop (60), juce::Justification::topLeft, 5);

                    if (! step.hint.empty())
                    {
                        gr.setColour (colour::textDim);
                        gr.setFont (font (10.5f));
                        gr.drawText ("Tip: " + juce::String::fromUTF8 (step.hint.c_str()),
                                     inner, juce::Justification::centredLeft, true);
                    }
                    y += 116;
                }
            }

            void layoutForWidth (int width)
            {
                const int totalH = 56 + static_cast<int> (guide.steps.size()) * 116;
                setSize (std::max (200, width), std::max (140, totalH));
            }

            model::guides::Guide guide;
        };

        explicit HelpOverlay (MrVocalRiderView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Mr Vocal Rider Guide");
            closeBtn.setTooltip ("Close guide (Esc)");
            closeBtn.onClick = [this] { owner.setHelpOverlayOpen (false); };
            addAndMakeVisible (closeBtn);

            if (const auto* g = guides::find ("mr-vocal-rider"))
                list = std::make_unique<StepList> (*g);
            else
            {
                model::guides::Guide fallback;
                fallback.title = "Mr Vocal Rider";
                fallback.summary = "Phrase-aware vocal gain riding and zero-latency real-time sidechain riding.";
                list = std::make_unique<StepList> (fallback);
            }
            viewport.setViewedComponent (list.get(), false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.5f);

            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText ("Mr Vocal Rider - Guide & Controls", hdr.withTrimmedRight (76), juce::Justification::centredLeft, true);

            g.setColour (colour::hairline);
            g.fillRect (12, 44, getWidth() - 24, 1);
        }

        void resized() override
        {
            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            closeBtn.setBounds (hdr.removeFromRight (68));
            auto body = getLocalBounds().reduced (12, 10).withTrimmedTop (40);
            viewport.setBounds (body);
            if (list != nullptr)
                list->layoutForWidth (std::max (200, body.getWidth() - viewport.getScrollBarThickness() - 2));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.setHelpOverlayOpen (false);
                return true;
            }
            return false;
        }

        MrVocalRiderView& owner;
        juce::TextButton closeBtn { "Close" };
        juce::Viewport viewport;
        std::unique_ptr<StepList> list;
    };

    struct MrVocalRiderView::PhraseListOverlay final : public juce::Component
    {
        struct PhraseRow final : public juce::Component
        {
            PhraseRow (MrVocalRiderView& o, int idx) : owner (o), phraseIndex (idx)
            {
                toggleBtn.setTooltip ("Include or skip this phrase");
                toggleBtn.onClick = [this]
                {
                    if (phraseIndex >= 0 && phraseIndex < owner.phraseCount())
                    {
                        const bool cur = owner.currentAnalysis().phrases[static_cast<size_t> (phraseIndex)].accepted;
                        owner.setPhraseAccepted (phraseIndex, ! cur);
                    }
                };
                addAndMakeVisible (toggleBtn);

                minusBtn.setTooltip ("Decrease phrase trim by 0.5 dB");
                minusBtn.onClick = [this]
                {
                    if (phraseIndex >= 0 && phraseIndex < owner.phraseCount())
                        owner.setPhraseTrimDb (phraseIndex, owner.currentAnalysis().phrases[static_cast<size_t> (phraseIndex)].trimDb - 0.5f);
                };
                addAndMakeVisible (minusBtn);

                plusBtn.setTooltip ("Increase phrase trim by 0.5 dB");
                plusBtn.onClick = [this]
                {
                    if (phraseIndex >= 0 && phraseIndex < owner.phraseCount())
                        owner.setPhraseTrimDb (phraseIndex, owner.currentAnalysis().phrases[static_cast<size_t> (phraseIndex)].trimDb + 0.5f);
                };
                addAndMakeVisible (plusBtn);

                resetBtn.setTooltip ("Reset phrase trim to 0.0 dB");
                resetBtn.onClick = [this] { owner.resetPhraseTrim (phraseIndex); };
                addAndMakeVisible (resetBtn);

                trimEditor.setJustification (juce::Justification::centred);
                trimEditor.setFont (monoFont (11.5f));
                trimEditor.onReturnKey = [this] { commitTrimText(); };
                trimEditor.onFocusLost = [this] { commitTrimText(); };
                addAndMakeVisible (trimEditor);
            }

            void commitTrimText()
            {
                double val = 0.0;
                if (parseNumericInput (trimEditor.getText(), val))
                    owner.setPhraseTrimDb (phraseIndex, static_cast<float> (std::clamp (val, -12.0, 12.0)));
                syncFromModel();
            }

            void syncFromModel()
            {
                if (phraseIndex < 0 || phraseIndex >= owner.phraseCount())
                    return;
                const auto& ph = owner.currentAnalysis().phrases[static_cast<size_t> (phraseIndex)];
                toggleBtn.setButtonText (ph.accepted ? "Accepted" : "Skipped");
                if (! trimEditor.hasKeyboardFocus (true))
                    trimEditor.setText (MrVocalRiderView::formatDbSigned (ph.trimDb, false), false);
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds();
                g.setColour (colour::hairline);
                g.fillRect (r.getX(), r.getBottom() - 1, r.getWidth(), 1);
                if (phraseIndex < 0 || phraseIndex >= owner.phraseCount())
                    return;
                const auto& ph = owner.currentAnalysis().phrases[static_cast<size_t> (phraseIndex)];
                auto left = r.withWidth (std::min (260, r.getWidth() / 2));
                g.setColour (ph.accepted ? colour::text : colour::textFaint);
                g.setFont (monoFont (11.5f));
                const juce::String num = juce::String (ph.id).paddedLeft ('0', 2);
                const juce::String span = juce::String (ph.startSec, 2) + " s - " + juce::String (ph.endSec, 2) + " s";
                g.drawText ("#" + num + "  " + span, left.reduced (6, 0), juce::Justification::centredLeft, true);
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (4, 4);
                resetBtn.setBounds (r.removeFromRight (52));
                r.removeFromRight (4);
                plusBtn.setBounds (r.removeFromRight (28));
                r.removeFromRight (4);
                trimEditor.setBounds (r.removeFromRight (58));
                r.removeFromRight (4);
                minusBtn.setBounds (r.removeFromRight (28));
                r.removeFromRight (8);
                toggleBtn.setBounds (r.removeFromRight (78));
            }

            MrVocalRiderView& owner;
            int phraseIndex = 0;
            juce::TextButton toggleBtn { "Accepted" };
            juce::TextButton minusBtn { "-" };
            juce::TextButton plusBtn { "+" };
            juce::TextButton resetBtn { "Reset" };
            juce::TextEditor trimEditor;
        };

        struct RowContainer final : public juce::Component
        {
            static constexpr int rowH = 34;
            juce::OwnedArray<PhraseRow> rows;

            void layoutRows (int w)
            {
                int y = 0;
                for (auto* row : rows)
                {
                    row->setBounds (0, y, w, rowH);
                    y += rowH;
                }
                setSize (std::max (240, w), std::max (rowH, y));
            }
        };

        explicit PhraseListOverlay (MrVocalRiderView& o)
            : owner (o), container (std::make_unique<RowContainer>())
        {
            setWantsKeyboardFocus (true);
            setTitle ("Detected phrases list");
            closeBtn.setTooltip ("Close phrase list (Esc)");
            closeBtn.onClick = [this] { owner.setPhraseListOpen (false); };
            addAndMakeVisible (closeBtn);

            viewport.setViewedComponent (container.get(), false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
        }

        void rebuildRows()
        {
            container->rows.clear();
            const int count = owner.phraseCount();
            for (int i = 0; i < count; ++i)
            {
                auto* row = container->rows.add (new PhraseRow (owner, i));
                row->syncFromModel();
                container->addAndMakeVisible (row);
            }
            resized();
            repaint();
        }

        void syncRows()
        {
            if (container->rows.size() != owner.phraseCount())
            {
                rebuildRows();
                return;
            }
            for (auto* row : container->rows)
                row->syncFromModel();
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.5f);

            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText ("Detected Phrases (" + juce::String (owner.phraseCount()) + ") - Status & Reversible Trim (dB)",
                        hdr.withTrimmedRight (76), juce::Justification::centredLeft, true);

            g.setColour (colour::hairline);
            g.fillRect (12, 44, getWidth() - 24, 1);

            if (owner.phraseCount() == 0)
            {
                g.setColour (colour::textDim);
                g.setFont (font (12.5f));
                g.drawText ("No detected phrases. Run Analyze in Written Curve mode first.",
                            getLocalBounds().reduced (20, 56), juce::Justification::centred, true);
            }
        }

        void resized() override
        {
            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            closeBtn.setBounds (hdr.removeFromRight (68));
            auto body = getLocalBounds().reduced (12, 10).withTrimmedTop (40);
            viewport.setBounds (body);
            container->layoutRows (std::max (240, body.getWidth() - viewport.getScrollBarThickness() - 2));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.setPhraseListOpen (false);
                return true;
            }
            return false;
        }

        MrVocalRiderView& owner;
        juce::TextButton closeBtn { "Close" };
        juce::Viewport viewport;
        std::unique_ptr<RowContainer> container;
    };

    struct MrVocalRiderView::ConflictOverlay final : public juce::Component
    {
        explicit ConflictOverlay (MrVocalRiderView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Existing automation conflict resolution");
            mergeBtn.onClick = [this]
            {
                setVisible (false);
                owner.performCommit (model::vocalRider::CommitConflictPolicy::mergeAcceptedPhrases);
            };
            replaceBtn.onClick = [this]
            {
                setVisible (false);
                owner.performCommit (model::vocalRider::CommitConflictPolicy::replaceRange);
            };
            keepBtn.onClick = [this]
            {
                setVisible (false);
                owner.performCommit (model::vocalRider::CommitConflictPolicy::keepExisting);
            };
            addAndMakeVisible (mergeBtn);
            addAndMakeVisible (replaceBtn);
            addAndMakeVisible (keepBtn);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.5f);

            auto inner = getLocalBounds().reduced (16, 14);
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText ("Existing automation in region", inner.removeFromTop (24), juce::Justification::centredLeft, true);

            inner.removeFromTop (6);
            g.setColour (colour::textDim);
            g.setFont (font (12.5f));
            g.drawFittedText ("This lane already contains automation inside the analyzed range. Choose how Mr Vocal Rider should apply the accepted phrases without disturbing points outside the region:",
                              inner.removeFromTop (52), juce::Justification::topLeft, 4);
        }

        void resized() override
        {
            auto row = getLocalBounds().reduced (16, 14).removeFromBottom (32);
            const int gap = 8;
            const int bw = (row.getWidth() - 2 * gap) / 3;
            mergeBtn.setBounds (row.removeFromLeft (bw));
            row.removeFromLeft (gap);
            replaceBtn.setBounds (row.removeFromLeft (bw));
            row.removeFromLeft (gap);
            keepBtn.setBounds (row);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                setVisible (false);
                return true;
            }
            return false;
        }

        MrVocalRiderView& owner;
        juce::TextButton mergeBtn   { "Merge accepted phrases" };
        juce::TextButton replaceBtn { "Replace range" };
        juce::TextButton keepBtn    { "Keep existing" };
    };

    // =========================================================================
    // Static Helpers (Scale Persistence & Formatting)
    // =========================================================================
    float MrVocalRiderView::loadDefaultScale()
    {
        const auto f = scaleSettingsFile();
        if (! f.existsAsFile())
            return defaultScale;
        const auto parsed = juce::JSON::parse (f.loadFileAsString());
        if (auto* obj = parsed.getDynamicObject())
            if (obj->hasProperty (setup::key::mrVocalRiderDefaultScale))
                return clampScale (static_cast<float> (static_cast<double> (obj->getProperty (setup::key::mrVocalRiderDefaultScale))));
        return defaultScale;
    }

    void MrVocalRiderView::saveDefaultScale (float scale)
    {
        const auto f = scaleSettingsFile();
        f.getParentDirectory().createDirectory();
        auto parsed = f.existsAsFile() ? juce::JSON::parse (f.loadFileAsString()) : juce::var (new juce::DynamicObject());
        if (! parsed.isObject())
            parsed = juce::var (new juce::DynamicObject());
        parsed.getDynamicObject()->setProperty (setup::key::mrVocalRiderDefaultScale, static_cast<double> (clampScale (scale)));
        f.replaceWithText (juce::JSON::toString (parsed, true));
    }

    void MrVocalRiderView::resetDefaultScale()
    {
        saveDefaultScale (defaultScale);
    }

    juce::String MrVocalRiderView::formatDbSigned (float db, bool withUnit)
    {
        if (db <= -95.5f)
            return withUnit ? "-inf dB" : "-inf";
        const float rounded = std::abs (db) < 0.05f ? 0.0f : db;
        const juce::String prefix = rounded > 0.0f ? "+" : "";
        return prefix + juce::String (rounded, 1) + (withUnit ? " dB" : "");
    }

    juce::String MrVocalRiderView::formatParamValue (int paramIndex, double value)
    {
        switch (paramIndex)
        {
            case dsp::vocalRider::rideGainIndex:
            case dsp::vocalRider::targetIndex:
            case dsp::vocalRider::outputDbIndex:
                return formatDbSigned (static_cast<float> (value), true);
            case dsp::vocalRider::maxUpIndex:
                return "+" + juce::String (std::max (0.0, value), 1) + " dB";
            case dsp::vocalRider::maxDownIndex:
            {
                const double mag = std::max (0.0, value);
                return (mag < 0.05 ? "0.0 dB" : ("-" + juce::String (mag, 1) + " dB"));
            }
            case dsp::vocalRider::sensitivityIndex:
            case dsp::vocalRider::musicSenseIndex:
                return juce::String (juce::roundToInt (value)) + "%";
            case dsp::vocalRider::smoothingIndex:
                return juce::String (juce::roundToInt (value)) + " ms";
            case dsp::vocalRider::pauseThreshIndex:
                return juce::String (value, 1) + " dB";
            case dsp::vocalRider::modeIndex:
                return value >= 0.5 ? "Real-Time Ride" : "Written Curve";
            case dsp::vocalRider::breathProtectIndex:
                return value >= 0.5 ? "On" : "Off";
            default:
                return juce::String (value, 1);
        }
    }

    // =========================================================================
    // Semantic Colour Derivation (100% Look-token driven)
    // =========================================================================
    juce::Colour MrVocalRiderView::cyanColour() const noexcept
    {
        return colour::band4;
    }

    juce::Colour MrVocalRiderView::violetColour() const noexcept
    {
        return colour::band2;
    }

    juce::Colour MrVocalRiderView::mintColour() const noexcept
    {
        return colour::success;
    }

    juce::Colour MrVocalRiderView::amberColour() const noexcept
    {
        return colour::warning;
    }

    juce::Colour MrVocalRiderView::cardHairlineColour() const noexcept
    {
        return colour::panel.interpolatedWith (colour::text, 0.19f);
    }

    juce::Colour MrVocalRiderView::controlStrokeColour() const noexcept
    {
        return colour::panel.interpolatedWith (colour::text, 0.27f);
    }

    juce::Colour MrVocalRiderView::semanticColourForParam (int paramIndex) const noexcept
    {
        switch (paramIndex)
        {
            case dsp::vocalRider::targetIndex:
                return colour::accent;
            case dsp::vocalRider::maxUpIndex:
            case dsp::vocalRider::maxDownIndex:
            case dsp::vocalRider::outputDbIndex:
                return violetColour();
            case dsp::vocalRider::sensitivityIndex:
            case dsp::vocalRider::musicSenseIndex:
            case dsp::vocalRider::rideGainIndex:
                return cyanColour();
            case dsp::vocalRider::smoothingIndex:
            case dsp::vocalRider::pauseThreshIndex:
            case dsp::vocalRider::breathProtectIndex:
                return mintColour();
            default:
                return colour::accent;
        }
    }

    juce::Colour MrVocalRiderView::readableValueColour (juce::Colour base) const noexcept
    {
        return base.interpolatedWith (colour::text, currentLook().dark ? 0.16f : 0.22f);
    }

    // =========================================================================
    // Constructor & Destructor
    // =========================================================================
    MrVocalRiderView::MrVocalRiderView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setWantsKeyboardFocus (true);
        knobLnf = std::make_unique<KnobLookAndFeel> (*this);

        // 1. Toolbar persistent mode tabs
        writtenTabBtn = std::make_unique<ActionButton> (*this, "Written Curve", ActionButton::Tone::accent);
        writtenTabBtn->setTooltip ("Written Curve mode: analyze offline, trim/accept phrases, preview, and apply to an editable lane.");
        writtenTabBtn->onClick = [this] { setMode (false); };
        addAndMakeVisible (*writtenTabBtn);

        realTimeTabBtn = std::make_unique<ActionButton> (*this, "Real-Time Ride", ActionButton::Tone::accent);
        realTimeTabBtn->setTooltip ("Real-Time Ride mode: zero-latency live vocal riding following a lead-free sidechain key or solo reference.");
        realTimeTabBtn->onClick = [this] { setMode (true); };
        addAndMakeVisible (*realTimeTabBtn);

        referenceMenuBtn = std::make_unique<MenuPillButton> (*this, "Backing - Instrumental");
        referenceMenuBtn->setTooltip ("Choose lead-free Backing reference (Written Curve) or Real-Time sidechain Key.");
        referenceMenuBtn->onClick = [this] { openBackingMenu (*referenceMenuBtn); };
        addAndMakeVisible (*referenceMenuBtn);

        // 2. Written Curve toolbar actions
        analyzeBtn = std::make_unique<ActionButton> (*this, "Analyze", ActionButton::Tone::accent);
        analyzeBtn->setTooltip ("Analyze the selected vocal region asynchronously against the backing bus without blocking audio.");
        analyzeBtn->onClick = [this]
        {
            if (analyzing)
                cancelOfflineAnalysis();
            else
                startOfflineAnalysis();
        };
        addAndMakeVisible (*analyzeBtn);

        previewBtn = std::make_unique<ActionButton> (*this, "Preview", ActionButton::Tone::cyan);
        previewBtn->setTooltip ("Audition the proposed vocal ride curve independently of song automation.");
        previewBtn->onClick = [this] { togglePreview (! previewOn); };
        addAndMakeVisible (*previewBtn);

        destinationMenuBtn = std::make_unique<MenuPillButton> (*this, "Rider gain lane");
        destinationMenuBtn->setTooltip ("Destination automation lane when clicking Apply.");
        destinationMenuBtn->onClick = [this] { openDestinationMenu (*destinationMenuBtn); };
        addAndMakeVisible (*destinationMenuBtn);

        applyBtn = std::make_unique<ActionButton> (*this, "Apply", ActionButton::Tone::accent);
        applyBtn->setTooltip ("Commit accepted phrases to the chosen automation lane in one Undo step (never double-applies).");
        applyBtn->onClick = [this] { applyAcceptedPhrases(); };
        addAndMakeVisible (*applyBtn);

        cancelDraftBtn = std::make_unique<ActionButton> (*this, "Cancel", ActionButton::Tone::accent);
        cancelDraftBtn->setTooltip ("Discard draft or stop analysis and restore previous playback without modifying the song.");
        cancelDraftBtn->onClick = [this] { cancelDraft(); };
        addAndMakeVisible (*cancelDraftBtn);

        // 3. Real-Time Ride toolbar actions
        const std::array<const char*, 3> spLabels {{ "Fast", "Natural", "Slow" }};
        const std::array<const char*, 3> spTips {{
            "Fast speed shortcut (70 ms smoothing)",
            "Natural speed shortcut (140 ms smoothing)",
            "Slow speed shortcut (240 ms smoothing)"
        }};
        for (int i = 0; i < 3; ++i)
        {
            speedBtns[static_cast<size_t> (i)] = std::make_unique<ActionButton> (*this, spLabels[static_cast<size_t> (i)], ActionButton::Tone::violet);
            speedBtns[static_cast<size_t> (i)]->setTooltip (spTips[static_cast<size_t> (i)]);
            speedBtns[static_cast<size_t> (i)]->onClick = [this, i] { setSpeedShortcut (i); };
            addChildComponent (*speedBtns[static_cast<size_t> (i)]);
        }

        autoTargetRtBtn = std::make_unique<ActionButton> (*this, "Auto target", ActionButton::Tone::accent);
        autoTargetRtBtn->setTooltip ("Estimate median voiced relative Target from recent live history (excludes pauses and breaths).");
        autoTargetRtBtn->onClick = [this]
        {
            if (writeCapturing)
                stopWriteCapture (true);
            else
                (void) triggerAutoTarget();
        };
        addChildComponent (*autoTargetRtBtn);

        writeCaptureBtn = std::make_unique<ActionButton> (*this, "Write to curve", ActionButton::Tone::record);
        writeCaptureBtn->setTooltip ("Arm reviewed capture of live ride gain during playback; stop to review and Apply.");
        writeCaptureBtn->onClick = [this] { toggleWriteCapture(); };
        addChildComponent (*writeCaptureBtn);

        // 4. Graph header controls
        const std::array<const char*, 3> legendNames {{ "Input", "Output", "Ride" }};
        for (int i = 0; i < 3; ++i)
        {
            traceBtns[static_cast<size_t> (i)] = std::make_unique<LegendToggleButton> (*this, legendNames[static_cast<size_t> (i)], i);
            traceBtns[static_cast<size_t> (i)]->onClick = [this, i] { setTraceVisible (i, ! traceVisible[static_cast<size_t> (i)]); };
            addAndMakeVisible (*traceBtns[static_cast<size_t> (i)]);
        }

        linkRangeBtn = std::make_unique<ActionButton> (*this, "Link range", ActionButton::Tone::violet);
        linkRangeBtn->setFontScale (0.44f);
        linkRangeBtn->setTooltip ("Link Max up and Max down magnitudes symmetrically (one Undo step for linked edits).");
        linkRangeBtn->onClick = [this] { setLinkRange (! linkRange); };
        addAndMakeVisible (*linkRangeBtn);

        autoTargetWrittenBtn = std::make_unique<ActionButton> (*this, "Auto target", ActionButton::Tone::accent);
        autoTargetWrittenBtn->setFontScale (0.44f);
        autoTargetWrittenBtn->setTooltip ("One-shot estimate of median voiced offset from analyzed frames (excludes pauses and breaths).");
        autoTargetWrittenBtn->onClick = [this] { (void) triggerAutoTarget(); };
        addAndMakeVisible (*autoTargetWrittenBtn);

        holdBtn = std::make_unique<ActionButton> (*this, "Hold", ActionButton::Tone::accent);
        holdBtn->setFontScale (0.44f);
        holdBtn->setTooltip ("Freeze graph display while audio processing continues uninterrupted.");
        holdBtn->onClick = [this] { setHold (! holdDisplay); };
        addAndMakeVisible (*holdBtn);

        // 5. 7 Rotary Knobs + clickable direct-entry readouts
        knobs[5].setSkewFactorFromMidPoint (100.0); // Speed (smoothing, 20..500 ms log)
        for (int i = 0; i < numKnobs; ++i)
        {
            const int pIdx = kKnobParamIndices[static_cast<size_t> (i)];
            knobs[static_cast<size_t> (i)].setLookAndFeel (knobLnf.get());
            knobs[static_cast<size_t> (i)].setRotaryParameters (kKnobStartDeg * kDegToRad, kKnobEndDeg * kDegToRad, true);
            knobs[static_cast<size_t> (i)].getProperties().set ("mvrParamIndex", pIdx);
            knobs[static_cast<size_t> (i)].setTitle (kKnobLabels[static_cast<size_t> (i)]);
            wireKnob (knobs[static_cast<size_t> (i)], pIdx);

            readouts[static_cast<size_t> (i)] = std::make_unique<ReadoutButton> (*this, pIdx);
            readouts[static_cast<size_t> (i)]->setTooltip ("Click to type an exact value for " + juce::String (kKnobLabels[static_cast<size_t> (i)]));
            readouts[static_cast<size_t> (i)]->setTitle ("Edit " + juce::String (kKnobLabels[static_cast<size_t> (i)]));
            readouts[static_cast<size_t> (i)]->onClick = [this, i, pIdx]
            {
                openSingleParamEditor (pIdx, readouts[static_cast<size_t> (i)].get());
            };
            addAndMakeVisible (*readouts[static_cast<size_t> (i)]);
        }

        // 6. Footer controls
        initBtn = std::make_unique<ActionButton> (*this, "Init", ActionButton::Tone::subtle);
        initBtn->setTooltip ("Initialize Mr Vocal Rider parameters to default neutral settings.");
        initBtn->onClick = [this] { initializeToDefaultPreset(); };
        addAndMakeVisible (*initBtn);

        helpBtn = std::make_unique<ActionButton> (*this, "Help", ActionButton::Tone::subtle);
        helpBtn->setInfoIcon (true);
        helpBtn->setTooltip ("Open Mr Vocal Rider guide (F1).");
        helpBtn->onClick = [this] { showHelp(); };
        addAndMakeVisible (*helpBtn);

        phrasesBtn = std::make_unique<ActionButton> (*this, "Phrases", ActionButton::Tone::subtle);
        phrasesBtn->setTooltip ("Open scrollable phrase list with start, end, status, and numeric trim.");
        phrasesBtn->onClick = [this] { setPhraseListOpen (! isPhraseListOpen()); };
        addAndMakeVisible (*phrasesBtn);

        breathGuardBtn = std::make_unique<ActionButton> (*this, "Breath guard", ActionButton::Tone::mint);
        breathGuardBtn->setTooltip ("Protect breaths and unvoiced inhales from upward gain boosts.");
        breathGuardBtn->onClick = [this]
        {
            const bool cur = readParam (dsp::vocalRider::breathProtectIndex) >= 0.5f;
            writeParam (dsp::vocalRider::breathProtectIndex, cur ? 0.0f : 1.0f, true);
        };
        addAndMakeVisible (*breathGuardBtn);

        monitorBtn = std::make_unique<ActionButton> (*this, "Manual", ActionButton::Tone::accent);
        monitorBtn->setTooltip ("Toggle active riding / readback / audition without clearing written automation.");
        monitorBtn->onClick = [this]
        {
            if (! realTimeMode && draftStage)
                togglePreview (! previewOn);
            else
                setMonitorEnabled (! monitorOn);
        };
        addAndMakeVisible (*monitorBtn);

        // 7. Shared PluginChrome (header, Controls - 11 drawer, Zoom, resize grip)
        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrVocalRider, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next)
        {
            if (onScaleRequested)
                onScaleRequested (next);
            edit ([next] (model::Effect& fx) { fx.windowScale = next; }, false);
        };
        chrome->onSaveDefaultScale = [] (float next) { MrVocalRiderView::saveDefaultScale (next); };
        chrome->onResetDefaultScale = [] { MrVocalRiderView::resetDefaultScale(); };
        chrome->attachToHost();
        hideChromeSidechainBox();

        // 8. In-editor non-modal overlays (on top of body controls, below ControlsDrawer when open)
        helpOverlay = std::make_unique<HelpOverlay> (*this);
        addChildComponent (*helpOverlay);

        phraseListOverlay = std::make_unique<PhraseListOverlay> (*this);
        addChildComponent (*phraseListOverlay);

        conflictOverlay = std::make_unique<ConflictOverlay> (*this);
        addChildComponent (*conflictOverlay);

        const auto range = model::vocalRider::defaultAnalysisRange (studio.project(), channel());
        regionStartBeat = range.first;
        regionEndBeat = range.second;
        lastLoadedPresetName = chrome->currentPresetLabel();

        studio.addListener (this);
        refreshBackingChoices();
        refreshSidechainChoices();
        refresh();
        startTimerHz (24);
        setSize (baseWidth, baseHeight);
    }

    MrVocalRiderView::~MrVocalRiderView()
    {
        stopTimer();
        dismissInlineEditors();
        for (auto& k : knobs)
            k.setLookAndFeel (nullptr);
        cancelOfflineAnalysis();
        writeCapturing = false;
        studio.clearVocalRiderPreview();
        studio.removeListener (this);
    }

    // =========================================================================
    // Model & Parameter Helpers
    // =========================================================================
    model::Effect* MrVocalRiderView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrVocalRiderView::effect() const { return studio.project().findEffect (effectId); }

    int MrVocalRiderView::channel() const
    {
        int ch = 1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    juce::String MrVocalRiderView::channelLabelText() const
    {
        const int ch = channel();
        if (ch == 0)
            return "Master";
        const auto& mixer = studio.project().mixer;
        if (ch > 0 && ch < static_cast<int> (mixer.size()))
        {
            const auto name = juce::String::fromUTF8 (mixer[static_cast<size_t> (ch)].name.c_str()).trim();
            if (name.isNotEmpty())
                return "Ch " + juce::String (ch) + " " + name;
        }
        return "Ch " + juce::String (ch);
    }

    float MrVocalRiderView::readParam (int paramIndex) const
    {
        if (paramIndex < 0 || paramIndex >= numParams)
            return 0.0f;
        const auto* fx = effect();
        if (fx != nullptr)
        {
            if (const auto it = fx->params.find (kParamIds[static_cast<size_t> (paramIndex)]); it != fx->params.end())
                return it->second;
        }
        return kParamDefaults[static_cast<size_t> (paramIndex)];
    }

    void MrVocalRiderView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* fx = effect())
            fn (*fx);
        studio.changed();
    }

    void MrVocalRiderView::writeParam (int paramIndex, float value, bool checkpoint)
    {
        if (paramIndex < 0 || paramIndex >= numParams)
            return;
        const auto& sp = dsp::vocalRider::specs()[static_cast<size_t> (paramIndex)];
        const float clamped = std::clamp (value, sp.min, sp.max);
        if (linkRange && (paramIndex == dsp::vocalRider::maxUpIndex || paramIndex == dsp::vocalRider::maxDownIndex))
        {
            writeLimitPair (paramIndex == dsp::vocalRider::maxUpIndex, clamped, checkpoint);
            return;
        }
        const char* id = kParamIds[static_cast<size_t> (paramIndex)];
        edit ([id, clamped] (model::Effect& fx) { fx.params[id] = clamped; }, checkpoint);
    }

    void MrVocalRiderView::writeLimitPair (bool fromUp, float value, bool checkpoint)
    {
        const float clamped = std::clamp (value, 0.0f, 12.0f);
        if (linkRange)
        {
            edit ([clamped] (model::Effect& fx)
            {
                fx.params["maxUp"] = clamped;
                fx.params["maxDown"] = clamped;
            }, checkpoint);
        }
        else
        {
            const char* id = fromUp ? "maxUp" : "maxDown";
            edit ([id, clamped] (model::Effect& fx) { fx.params[id] = clamped; }, checkpoint);
        }
    }

    void MrVocalRiderView::wireKnob (ui::Knob& knob, int paramIndex)
    {
        const char* paramId = kParamIds[static_cast<size_t> (paramIndex)];
        knob.setTooltip (juce::String (kKnobLabels[static_cast<size_t> (
            std::distance (kKnobParamIndices.begin(),
                           std::find (kKnobParamIndices.begin(), kKnobParamIndices.end(), paramIndex)))])
            + " (drag vertically, Shift for fine, double-click resets)");

        knob.onDragStart = [this, paramIndex, paramId]
        {
            dismissInlineEditors();
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
            if (linkRange && (paramIndex == dsp::vocalRider::maxUpIndex || paramIndex == dsp::vocalRider::maxDownIndex))
            {
                const char* otherId = (paramIndex == dsp::vocalRider::maxUpIndex) ? "maxDown" : "maxUp";
                studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, otherId, true);
            }
        };
        knob.onDragEnd = [this, paramIndex, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
            if (linkRange && (paramIndex == dsp::vocalRider::maxUpIndex || paramIndex == dsp::vocalRider::maxDownIndex))
            {
                const char* otherId = (paramIndex == dsp::vocalRider::maxUpIndex) ? "maxDown" : "maxUp";
                studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, otherId, false);
            }
        };
        knob.onValueChange = [this, &knob, paramIndex]
        {
            const float v = static_cast<float> (knob.getValue());
            writeParam (paramIndex, v, false);
        };
        addAndMakeVisible (knob);
    }

    dsp::vocalRider::Settings MrVocalRiderView::currentSettings() const
    {
        dsp::vocalRider::Settings s;
        s.targetDb = cachedParams[dsp::vocalRider::targetIndex];
        s.maxUpDb = cachedParams[dsp::vocalRider::maxUpIndex];
        s.maxDownDb = cachedParams[dsp::vocalRider::maxDownIndex];
        s.sensitivity = cachedParams[dsp::vocalRider::sensitivityIndex] * 0.01f;
        s.musicSensitivity = cachedParams[dsp::vocalRider::musicSenseIndex] * 0.01f;
        s.smoothingMs = cachedParams[dsp::vocalRider::smoothingIndex];
        s.pauseThresholdDb = cachedParams[dsp::vocalRider::pauseThreshIndex];
        s.breathProtect = cachedParams[dsp::vocalRider::breathProtectIndex] >= 0.5f;
        s.edgeFadeMs = 60.0f;
        return s;
    }

    bool MrVocalRiderView::hasCommittedRiderLane() const
    {
        const int ch = channel();
        if (const auto* rLane = studio.project().findLaneFor (model::AutomationTarget::effectParam, ch, effectId, "rideGain"))
            if (rLane->enabled && ! rLane->points.empty())
                return true;
        return false;
    }

    bool MrVocalRiderView::isManualRiderEditable() const
    {
        return ! realTimeMode && ! draftStage && ! hasCommittedRiderLane();
    }

    // =========================================================================
    // Interactive Actions & Workflows
    // =========================================================================
    void MrVocalRiderView::setMode (bool realTime)
    {
        if (writeCapturing)
            stopWriteCapture (true);
        togglePreview (false);
        writeParam (dsp::vocalRider::modeIndex, realTime ? 1.0f : 0.0f, true);
    }

    void MrVocalRiderView::setLinkRange (bool linked)
    {
        if (linkRange == linked)
            return;
        linkRange = linked;
        if (linkRange)
        {
            const float up = cachedParams[dsp::vocalRider::maxUpIndex];
            if (std::abs (up - cachedParams[dsp::vocalRider::maxDownIndex]) > 1.0e-4f)
                writeLimitPair (true, up, true);
        }
        refresh();
    }

    void MrVocalRiderView::setHold (bool hold)
    {
        if (holdDisplay == hold)
            return;
        holdDisplay = hold;
        if (holdDisplay)
        {
            heldHistory = liveHistory;
            heldTel = tel;
            heldCursorSec = displayCursorSec;
        }
        refresh();
    }

    void MrVocalRiderView::setTraceVisible (int traceIndex, bool visible)
    {
        if (traceIndex < 0 || traceIndex >= 3)
            return;
        traceVisible[static_cast<size_t> (traceIndex)] = visible;
        if (traceBtns[static_cast<size_t> (traceIndex)] != nullptr)
            traceBtns[static_cast<size_t> (traceIndex)]->repaint();
        repaint();
    }

    bool MrVocalRiderView::isTraceVisible (int traceIndex) const noexcept
    {
        if (traceIndex < 0 || traceIndex >= 3)
            return false;
        return traceVisible[static_cast<size_t> (traceIndex)];
    }

    void MrVocalRiderView::setDestination (int destIndex)
    {
        commitDestination = (destIndex == 1) ? 1 : 0;
        if (destinationMenuBtn != nullptr)
            destinationMenuBtn->setLabelText (commitDestination == 1 ? "Channel volume" : "Rider gain lane");
        repaint();
    }

    void MrVocalRiderView::setBackingSelection (int backingBusId)
    {
        const int ch = channel();
        if (backingBusId > 0 && ! model::vocalRider::isBackingBusLeadFree (studio.project(), ch, backingBusId))
        {
            statusMessage = "Lead-fed bus rejected. Pick Solo or a lead-free bus.";
            refresh();
            return;
        }
        selectedBackingBus = backingBusId;
        refreshBackingChoices();
        repaint();
    }

    void MrVocalRiderView::setMonitorEnabled (bool on)
    {
        if (monitorOn == on)
            return;
        monitorOn = on;
        edit ([on] (model::Effect& fx)
        {
            fx.pluginState = on ? model::SharedBlob {} : model::SharedBlob ("monitor=0");
        }, false);
        refresh();
    }

    void MrVocalRiderView::setSpeedShortcut (int shortcutIndex)
    {
        static constexpr std::array<float, 3> kSpeeds {{ 70.0f, 140.0f, 240.0f }};
        if (shortcutIndex < 0 || shortcutIndex >= 3)
            return;
        writeParam (dsp::vocalRider::smoothingIndex, kSpeeds[static_cast<size_t> (shortcutIndex)], true);
    }

    bool MrVocalRiderView::triggerAutoTarget()
    {
        const float mSense = cachedParams[dsp::vocalRider::musicSenseIndex] * 0.01f;
        std::optional<float> est;
        if (! realTimeMode && analysis.valid && ! analysis.frames.empty())
        {
            est = dsp::vocalRider::estimateAutoTargetDb (analysis, mSense);
        }
        else
        {
            const auto& hist = holdDisplay ? heldHistory : liveHistory;
            const auto* fx = effect();
            const bool useKey = fx != nullptr && fx->sidechain > 0;
            est = dsp::vocalRider::estimateAutoTargetDb (hist, cachedParams[dsp::vocalRider::pauseThreshIndex], mSense, useKey);
        }

        if (! est.has_value())
        {
            statusMessage = "Auto target needs voiced signal above Pause hold.";
            repaint();
            return false;
        }

        writeParam (dsp::vocalRider::targetIndex, *est, true);
        statusMessage = "Auto target set to " + formatDbSigned (*est, true) + ".";
        repaint();
        return true;
    }

    void MrVocalRiderView::toggleWriteCapture()
    {
        if (! realTimeMode)
            return;
        if (writeCapturing)
        {
            stopWriteCapture (false);
        }
        else
        {
            writeCaptureBuffer.clear();
            writeCapturing = true;
            statusMessage = "Capturing live ride against song time. Click Stop write to review.";
            refresh();
        }
    }

    void MrVocalRiderView::stopWriteCapture (bool discard)
    {
        if (! writeCapturing)
            return;
        writeCapturing = false;

        if (discard || writeCaptureBuffer.size() < 2)
        {
            writeCaptureBuffer.clear();
            statusMessage = discard ? "Write capture discarded; automation unchanged."
                                    : "No live ride samples captured during playback.";
            refresh();
            return;
        }

        const double sr = studio.player().sampleRateInUse() > 8000.0 ? studio.player().sampleRateInUse() : 48000.0;
        auto outcome = vocalRiderOffline::buildCapturedDraft (studio.project(), writeCaptureBuffer, currentSettings(), sr);
        writeCaptureBuffer.clear();

        if (! outcome.status.ok())
        {
            statusMessage = juce::String::fromUTF8 (outcome.status.message().c_str());
            refresh();
            return;
        }

        regionStartBeat = outcome.fromBeat;
        regionEndBeat = outcome.toBeat;
        analysis = std::move (outcome.analysis);
        draftStage = true;
        selectedPhraseIndex = -1;
        // Switch to Written Curve mode for review (never writes automation until Apply)
        writeParam (dsp::vocalRider::modeIndex, 0.0f, true);
        rebuildCurveAndSyncPreview();
        togglePreview (true);
        statusMessage = "Captured " + juce::String (static_cast<int> (analysis.phrases.size()))
                        + " phrases for review. Click Apply to commit or Cancel to discard.";
        if (phraseListOverlay != nullptr && phraseListOverlay->isVisible())
            phraseListOverlay->rebuildRows();
        refresh();
    }

    void MrVocalRiderView::setPhraseAccepted (int phraseIndex, bool accepted)
    {
        if (! analysis.valid || phraseIndex < 0 || phraseIndex >= static_cast<int> (analysis.phrases.size()))
            return;
        analysis.phrases[static_cast<size_t> (phraseIndex)].accepted = accepted;
        rebuildCurveAndSyncPreview();
        if (phraseListOverlay != nullptr && phraseListOverlay->isVisible())
            phraseListOverlay->syncRows();
        refresh();
    }

    void MrVocalRiderView::setPhraseTrimDb (int phraseIndex, float trimDb)
    {
        if (! analysis.valid || phraseIndex < 0 || phraseIndex >= static_cast<int> (analysis.phrases.size()))
            return;
        auto& ph = analysis.phrases[static_cast<size_t> (phraseIndex)];
        ph.trimDb = std::clamp (trimDb, -12.0f, 12.0f);
        ph.accepted = true;
        rebuildCurveAndSyncPreview();
        if (phraseListOverlay != nullptr && phraseListOverlay->isVisible())
            phraseListOverlay->syncRows();
        repaint();
    }

    void MrVocalRiderView::resetPhraseTrim (int phraseIndex)
    {
        if (! analysis.valid || phraseIndex < 0 || phraseIndex >= static_cast<int> (analysis.phrases.size()))
            return;
        analysis.phrases[static_cast<size_t> (phraseIndex)].trimDb = 0.0f;
        rebuildCurveAndSyncPreview();
        if (phraseListOverlay != nullptr && phraseListOverlay->isVisible())
            phraseListOverlay->syncRows();
        repaint();
    }

    void MrVocalRiderView::setSelectedPhrase (int phraseIndex)
    {
        if (phraseIndex < -1 || phraseIndex >= static_cast<int> (analysis.phrases.size()))
            selectedPhraseIndex = -1;
        else
            selectedPhraseIndex = phraseIndex;
        repaint();
    }

    void MrVocalRiderView::initializeToDefaultPreset()
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrVocalRider);
        if (presets.empty())
            return;
        const auto vals = dsp::valuesFor (dsp::EffectType::mrVocalRider, presets.front());
        const auto& sp = dsp::vocalRider::specs();
        if (writeCapturing)
            stopWriteCapture (true);
        linkRange = false;
        edit ([&] (model::Effect& fx)
        {
            for (size_t i = 0; i < sp.size() && i < vals.size(); ++i)
                fx.params[sp[i].id] = vals[i];
            fx.pluginState = {};
        }, true);
        monitorOn = true;
        statusMessage = "Initialized to Gentle +-3 dB Ride.";
        refresh();
    }

    void MrVocalRiderView::refreshBackingChoices()
    {
        const int ch = channel();
        if (selectedBackingBus > 0 && ! model::vocalRider::isBackingBusLeadFree (studio.project(), ch, selectedBackingBus))
            selectedBackingBus = vocalRiderOffline::backingAutoInstrumental;

        if (! realTimeMode && referenceMenuBtn != nullptr)
        {
            if (selectedBackingBus == vocalRiderOffline::backingNone)
                referenceMenuBtn->setLabelText ("Backing - Solo");
            else if (selectedBackingBus == vocalRiderOffline::backingAutoInstrumental)
                referenceMenuBtn->setLabelText ("Backing - Instrumental");
            else
            {
                const auto& mixer = studio.project().mixer;
                const auto busName = (selectedBackingBus > 0 && selectedBackingBus < static_cast<int> (mixer.size()))
                                         ? juce::String::fromUTF8 (mixer[static_cast<size_t> (selectedBackingBus)].name.c_str())
                                         : ("Ch " + juce::String (selectedBackingBus));
                referenceMenuBtn->setLabelText ("Backing - " + busName);
            }
        }
    }

    void MrVocalRiderView::refreshSidechainChoices()
    {
        const auto* fx = effect();
        const int curSc = fx != nullptr ? fx->sidechain : -1;
        const int ch = channel();
        const bool validKey = curSc > 0 && model::vocalRider::isBackingBusLeadFree (studio.project(), ch, curSc);

        if (realTimeMode && referenceMenuBtn != nullptr)
        {
            if (! validKey)
                referenceMenuBtn->setLabelText ("Key - Self / Solo");
            else
            {
                const auto& mixer = studio.project().mixer;
                const auto busName = (curSc < static_cast<int> (mixer.size()))
                                         ? juce::String::fromUTF8 (mixer[static_cast<size_t> (curSc)].name.c_str())
                                         : ("Ch " + juce::String (curSc));
                referenceMenuBtn->setLabelText ("Key - " + busName);
            }
        }
    }

    void MrVocalRiderView::openBackingMenu (juce::Component& anchor)
    {
        juce::PopupMenu menu;
        const int ch = channel();
        const auto& mixer = studio.project().mixer;
        const auto buses = model::vocalRider::eligibleBackingBuses (studio.project(), ch);

        if (! realTimeMode)
        {
            menu.addItem ("Auto Instrumental (excl. lead)", true, selectedBackingBus == vocalRiderOffline::backingAutoInstrumental,
                          [this] { setBackingSelection (vocalRiderOffline::backingAutoInstrumental); });
            menu.addItem ("Solo (no backing)", true, selectedBackingBus == vocalRiderOffline::backingNone,
                          [this] { setBackingSelection (vocalRiderOffline::backingNone); });
            if (! buses.empty())
                menu.addSeparator();
            for (int bus : buses)
            {
                const auto name = bus < static_cast<int> (mixer.size())
                                      ? juce::String::fromUTF8 (mixer[static_cast<size_t> (bus)].name.c_str())
                                      : ("Ch " + juce::String (bus));
                menu.addItem ("Ch " + juce::String (bus) + " - " + name, true, selectedBackingBus == bus,
                              [this, bus] { setBackingSelection (bus); });
            }
        }
        else
        {
            const auto* fx = effect();
            const int curSc = fx != nullptr ? fx->sidechain : -1;
            menu.addItem ("Self / Solo", true, curSc <= 0,
                          [this]
                          {
                              edit ([] (model::Effect& e) { e.sidechain = -1; }, true);
                              refreshSidechainChoices();
                          });
            if (! buses.empty())
                menu.addSeparator();
            for (int bus : buses)
            {
                const auto name = bus < static_cast<int> (mixer.size())
                                      ? juce::String::fromUTF8 (mixer[static_cast<size_t> (bus)].name.c_str())
                                      : ("Ch " + juce::String (bus));
                menu.addItem ("Key: Ch " + juce::String (bus) + " - " + name, true, curSc == bus,
                              [this, bus]
                              {
                                  edit ([bus] (model::Effect& e) { e.sidechain = bus; }, true);
                                  refreshSidechainChoices();
                              });
            }
        }

        menu.showMenuAsync (juce::PopupMenu::Options()
                                .withTargetComponent (&anchor)
                                .withParentComponent (this));
    }

    void MrVocalRiderView::openDestinationMenu (juce::Component& anchor)
    {
        juce::PopupMenu menu;
        menu.addItem ("Rider gain lane", true, commitDestination == 0, [this] { setDestination (0); });
        menu.addItem ("Channel volume", true, commitDestination == 1, [this] { setDestination (1); });
        menu.showMenuAsync (juce::PopupMenu::Options()
                                .withTargetComponent (&anchor)
                                .withParentComponent (this));
    }

    void MrVocalRiderView::openRiderManualPrompt()
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Rider follows active curve");
        menu.addItem ("Keep following", true, true, [] {});
        menu.addItem ("Switch to manual rideGain (preserves existing lanes)", true, false,
                      [this]
                      {
                          if (writeCapturing)
                              stopWriteCapture (true);
                          togglePreview (false);
                          draftStage = false;
                          const float curGain = activeRiderDisplayGainDb();
                          const int ch = channel();
                          edit ([this, curGain, ch] (model::Effect& fx)
                          {
                              fx.params["mode"] = 0.0f;
                              fx.params["rideGain"] = std::clamp (curGain, -12.0f, 12.0f);
                              if (const auto* lane = studio.project().findLaneFor (model::AutomationTarget::effectParam, ch, effectId, "rideGain"))
                                  if (auto* mutLane = studio.project().findLane (lane->id))
                                      mutLane->enabled = false;
                          }, true);
                          statusMessage = "Manual rideGain enabled (existing lane preserved, disabled).";
                          refresh();
                      });
        menu.showMenuAsync (juce::PopupMenu::Options()
                                .withTargetScreenArea (localAreaToGlobal (riderFaderRect.toNearestInt()))
                                .withParentComponent (this));
    }

    // =========================================================================
    // Offline Analysis, Preview, Commit & Cancellation
    // =========================================================================
    void MrVocalRiderView::cancelOfflineAnalysis()
    {
        cancelFlag.store (true, std::memory_order_relaxed);
        ++analysisRev;
        if (worker.joinable())
            worker.join();
        analyzing = false;
        if (analyzeBtn != nullptr)
            analyzeBtn->setLabelText ("Analyze");
    }

    void MrVocalRiderView::startOfflineAnalysis()
    {
        cancelOfflineAnalysis();
        togglePreview (false);

        const int ch = channel();
        const auto range = model::vocalRider::defaultAnalysisRange (studio.project(), ch);
        regionStartBeat = range.first;
        regionEndBeat = range.second;

        vocalRiderOffline::AnalyzeRequest req;
        req.vocalChannel = ch;
        req.riderEffectId = effectId;
        req.backingBus = selectedBackingBus;
        req.fromBeat = regionStartBeat;
        req.toBeat = regionEndBeat;
        req.sampleRate = studio.player().sampleRateInUse() > 8000.0 ? studio.player().sampleRateInUse() : 48000.0;
        req.settings = currentSettings();

        auto projectCopy = studio.project();
        const auto myRev = ++analysisRev;
        cancelFlag.store (false, std::memory_order_relaxed);
        analyzing = true;
        if (analyzeBtn != nullptr)
            analyzeBtn->setLabelText ("Stop");
        statusMessage = "Analyzing vocal region off the audio thread...";
        repaint();

        juce::Component::SafePointer<MrVocalRiderView> safe (this);
        worker = std::thread ([safe, projectCopy = std::move (projectCopy), req, myRev, cancelPtr = &cancelFlag] () mutable
        {
            auto outcome = vocalRiderOffline::analyzeProject (projectCopy, req, cancelPtr);
            juce::MessageManager::callAsync ([safe, outcome = std::move (outcome), myRev] () mutable
            {
                if (safe == nullptr || safe->analysisRev.load (std::memory_order_relaxed) != myRev)
                    return;
                safe->analyzing = false;
                if (safe->analyzeBtn != nullptr)
                    safe->analyzeBtn->setLabelText ("Analyze");
                if (! outcome.status.ok())
                {
                    safe->statusMessage = juce::String::fromUTF8 (outcome.status.message().c_str());
                    safe->refresh();
                    return;
                }
                safe->regionStartBeat = outcome.fromBeat;
                safe->regionEndBeat = outcome.toBeat;
                safe->analysis = std::move (outcome.analysis);
                safe->draftStage = safe->analysis.valid && ! safe->analysis.phrases.empty();
                safe->selectedPhraseIndex = -1;
                safe->rebuildCurveAndSyncPreview();
                if (safe->draftStage)
                    safe->togglePreview (true);
                safe->statusMessage = juce::String (static_cast<int> (safe->analysis.phrases.size()))
                                      + (safe->analysis.phrases.size() == 1 ? " phrase ready" : " phrases ready")
                                      + (safe->analysis.hasActiveBacking ? " (backing reference)." : " (solo reference).");
                if (safe->phraseListOverlay != nullptr && safe->phraseListOverlay->isVisible())
                    safe->phraseListOverlay->rebuildRows();
                safe->refresh();
            });
        });
    }

    void MrVocalRiderView::analyzeSynchronouslyForPreview()
    {
        cancelOfflineAnalysis();
        const int ch = channel();
        const auto range = model::vocalRider::defaultAnalysisRange (studio.project(), ch);
        regionStartBeat = range.first;
        regionEndBeat = range.second;

        vocalRiderOffline::AnalyzeRequest req;
        req.vocalChannel = ch;
        req.riderEffectId = effectId;
        req.backingBus = selectedBackingBus;
        req.fromBeat = regionStartBeat;
        req.toBeat = regionEndBeat;
        req.sampleRate = 48000.0;
        req.settings = currentSettings();

        auto outcome = vocalRiderOffline::analyzeProject (studio.project(), req, nullptr);
        if (outcome.status.ok())
        {
            analysis = std::move (outcome.analysis);
            draftStage = analysis.valid && ! analysis.phrases.empty();
            selectedPhraseIndex = -1;
            rebuildCurveAndSyncPreview();
            if (draftStage)
                togglePreview (true);
            statusMessage = juce::String (static_cast<int> (analysis.phrases.size())) + " phrases ready.";
        }
        refresh();
    }

    void MrVocalRiderView::rebuildCurveAndSyncPreview()
    {
        if (! analysis.valid)
        {
            currentCurve.clear();
            return;
        }
        // Keep current limits reflected in curve rebuild
        analysis.settings.maxUpDb = cachedParams[dsp::vocalRider::maxUpIndex];
        analysis.settings.maxDownDb = cachedParams[dsp::vocalRider::maxDownIndex];
        currentCurve = dsp::vocalRider::buildCurve (analysis);
        if (previewOn)
        {
            engine::ProjectPlayer::VocalRiderPreview pv;
            pv.effectId = effectId;
            pv.channel = channel();
            pv.points = vocalRiderOffline::curveToAutomationPoints (studio.project(), currentCurve);
            studio.setVocalRiderPreview (std::move (pv));
        }
    }

    void MrVocalRiderView::togglePreview (bool on)
    {
        if (on && (! analysis.valid || ! draftStage || currentCurve.empty()))
            on = false;
        previewOn = on;
        if (previewOn)
        {
            engine::ProjectPlayer::VocalRiderPreview pv;
            pv.effectId = effectId;
            pv.channel = channel();
            pv.points = vocalRiderOffline::curveToAutomationPoints (studio.project(), currentCurve);
            studio.setVocalRiderPreview (std::move (pv));
            statusMessage = "Previewing draft curve (song automation untouched).";
        }
        else
        {
            studio.clearVocalRiderPreview();
        }
        refresh();
    }

    void MrVocalRiderView::applyAcceptedPhrases (std::optional<model::vocalRider::CommitConflictPolicy> directPolicy)
    {
        if (! analysis.valid || ! draftStage || currentCurve.empty())
            return;

        bool anyAccepted = false;
        for (const auto& ph : analysis.phrases)
            if (ph.accepted) { anyAccepted = true; break; }
        if (! anyAccepted)
        {
            statusMessage = "Include at least one phrase before applying.";
            repaint();
            return;
        }

        if (directPolicy.has_value())
        {
            performCommit (*directPolicy);
            return;
        }

        const bool toVolume = (commitDestination == 1);
        const auto target = toVolume ? model::AutomationTarget::volume : model::AutomationTarget::effectParam;
        const std::string param = toVolume ? std::string {} : std::string ("rideGain");
        const int ch = channel();

        const bool hasConflict = model::vocalRider::hasExistingAutomationInRange (
            studio.project(), target, ch, effectId, param, regionStartBeat, regionEndBeat);

        if (! hasConflict)
        {
            performCommit (model::vocalRider::CommitConflictPolicy::mergeAcceptedPhrases);
            return;
        }

        if (conflictOverlay != nullptr)
        {
            setHelpOverlayOpen (false);
            setPhraseListOpen (false);
            conflictOverlay->setVisible (true);
            conflictOverlay->toFront (true);
            resized();
        }
    }

    void MrVocalRiderView::performCommit (model::vocalRider::CommitConflictPolicy policy)
    {
        togglePreview (false);
        if (! analysis.valid || currentCurve.empty())
            return;

        const bool toVolume = (commitDestination == 1);
        model::vocalRider::CommitOptions opts;
        opts.vocalChannel = channel();
        opts.effectId = effectId;
        opts.target = toVolume ? model::AutomationTarget::volume : model::AutomationTarget::effectParam;
        opts.regionStartBeat = regionStartBeat;
        opts.regionEndBeat = regionEndBeat;
        opts.policy = policy;
        opts.acceptedSpans = vocalRiderOffline::acceptedPhraseSpansBeats (studio.project(), analysis);

        const auto beatPts = vocalRiderOffline::curveToBeatPairs (studio.project(), currentCurve);

        studio.checkpoint();
        const auto summary = model::vocalRider::commitRiderCurve (studio.project(), opts, beatPts);
        studio.changed();

        if (summary.skipped)
        {
            statusMessage = "Commit skipped; existing automation kept.";
        }
        else
        {
            draftStage = false;
            selectedPhraseIndex = -1;
            setPhraseListOpen (false);
            statusMessage = "Committed " + juce::String (summary.pointsWritten) + " points to "
                            + (toVolume ? "Channel volume" : "Rider gain lane")
                            + " (1 Undo step, Written Curve active).";
            studio.setMessage (statusMessage);
        }
        refresh();
    }

    void MrVocalRiderView::cancelDraft()
    {
        cancelOfflineAnalysis();
        togglePreview (false);
        if (conflictOverlay != nullptr)
            conflictOverlay->setVisible (false);
        setPhraseListOpen (false);
        draftStage = false;
        analysis = {};
        currentCurve.clear();
        selectedPhraseIndex = -1;
        statusMessage = "Draft discarded; previous playback restored.";
        refresh();
    }

    // =========================================================================
    // Overlays, Direct Numeric Entry & PluginChrome Forwarding
    // =========================================================================
    void MrVocalRiderView::showHelp()
    {
        setHelpOverlayOpen (! isHelpOverlayOpen());
    }

    void MrVocalRiderView::setHelpOverlayOpen (bool open)
    {
        if (helpOverlay == nullptr)
            return;
        if (open)
        {
            dismissInlineEditors();
            setControlsDrawerOpen (false);
            setPhraseListOpen (false);
            if (conflictOverlay != nullptr)
                conflictOverlay->setVisible (false);
        }
        helpOverlay->setVisible (open);
        if (open)
            helpOverlay->toFront (true);
        repaint();
    }

    bool MrVocalRiderView::isHelpOverlayOpen() const noexcept
    {
        return helpOverlay != nullptr && helpOverlay->isVisible();
    }

    void MrVocalRiderView::setPhraseListOpen (bool open)
    {
        if (phraseListOverlay == nullptr)
            return;
        if (open)
        {
            dismissInlineEditors();
            setControlsDrawerOpen (false);
            setHelpOverlayOpen (false);
            if (conflictOverlay != nullptr)
                conflictOverlay->setVisible (false);
            phraseListOverlay->rebuildRows();
        }
        phraseListOverlay->setVisible (open);
        if (open)
            phraseListOverlay->toFront (true);
        repaint();
    }

    bool MrVocalRiderView::isPhraseListOpen() const noexcept
    {
        return phraseListOverlay != nullptr && phraseListOverlay->isVisible();
    }

    void MrVocalRiderView::dismissInlineEditors()
    {
        if (inlineEditor != nullptr)
        {
            removeChildComponent (inlineEditor.get());
            inlineEditor.reset();
        }
        inlineEditorParam = -1;
    }

    bool MrVocalRiderView::commitValueText (int paramIndex, const juce::String& text)
    {
        if (paramIndex < 0 || paramIndex >= numParams)
            return false;
        double parsed = 0.0;
        if (! parseNumericInput (text, parsed))
            return false;
        // Max down is displayed negative (-3.0 dB) but stored as positive magnitude (0..12 dB)
        if (paramIndex == dsp::vocalRider::maxDownIndex)
            parsed = std::abs (parsed);
        writeParam (paramIndex, static_cast<float> (parsed), true);
        return true;
    }

    void MrVocalRiderView::openSingleParamEditor (int paramIndex, juce::Component* anchor)
    {
        if (paramIndex < 0 || paramIndex >= numParams)
            return;
        dismissInlineEditors();

        auto ed = std::make_unique<juce::TextEditor>();
        const float s = currentScale();
        ed->setFont (monoFont (std::clamp (13.0f * s, 9.5f, 18.0f)));
        ed->setJustification (juce::Justification::centred);
        ed->setSelectAllWhenFocused (true);

        const float val = cachedParams[static_cast<size_t> (paramIndex)];
        if (paramIndex == dsp::vocalRider::maxDownIndex)
            ed->setText (juce::String (-val, 1), false);
        else if (paramIndex == dsp::vocalRider::sensitivityIndex
                 || paramIndex == dsp::vocalRider::musicSenseIndex
                 || paramIndex == dsp::vocalRider::smoothingIndex)
            ed->setText (juce::String (juce::roundToInt (val)), false);
        else
            ed->setText (juce::String (val, 1), false);

        juce::Rectangle<int> bounds;
        if (anchor != nullptr)
            bounds = anchor->getBounds().expanded (2, 2);
        else if (paramIndex == dsp::vocalRider::outputDbIndex)
            bounds = outputReadoutRect.toNearestInt().expanded (6, 2);
        else
            bounds = riderReadoutRect.toNearestInt().expanded (6, 2);

        ed->setBounds (bounds);
        ed->onReturnKey = [this, paramIndex]
        {
            if (inlineEditor != nullptr)
            {
                const auto txt = inlineEditor->getText();
                dismissInlineEditors();
                (void) commitValueText (paramIndex, txt);
            }
        };
        ed->onEscapeKey = [this] { dismissInlineEditors(); };
        ed->onFocusLost = [this, paramIndex]
        {
            if (inlineEditor != nullptr)
            {
                const auto txt = inlineEditor->getText();
                dismissInlineEditors();
                (void) commitValueText (paramIndex, txt);
            }
        };

        inlineEditorParam = paramIndex;
        inlineEditor = std::move (ed);
        addAndMakeVisible (*inlineEditor);
        inlineEditor->grabKeyboardFocus();
    }

    void MrVocalRiderView::setReducedMotionOverride (std::optional<bool> state)
    {
        reducedMotionOverride = state;
        repaint();
    }

    bool MrVocalRiderView::isReducedMotionActive() const noexcept
    {
        if (reducedMotionOverride.has_value())
            return *reducedMotionOverride;
        return setup::reducedMotionEnabled();
    }

    void MrVocalRiderView::selectBank (int bankIndex)
    {
        if (chrome != nullptr)
            chrome->selectBank (bankIndex);
    }

    void MrVocalRiderView::copyActiveBankToOther()
    {
        if (chrome != nullptr)
            chrome->copyActiveBankToOther();
    }

    void MrVocalRiderView::restoreActiveBankToPreset()
    {
        if (chrome != nullptr)
            chrome->restoreActiveBankToPreset();
    }

    int MrVocalRiderView::activeBankIndex() const noexcept
    {
        return chrome != nullptr ? chrome->activeBankIndex() : 0;
    }

    void MrVocalRiderView::setControlsDrawerOpen (bool open)
    {
        if (open)
        {
            dismissInlineEditors();
            setHelpOverlayOpen (false);
            setPhraseListOpen (false);
        }
        if (chrome != nullptr)
            chrome->setControlsDrawerOpen (open);
    }

    bool MrVocalRiderView::isControlsDrawerOpen() const noexcept
    {
        return chrome != nullptr && chrome->isControlsDrawerOpen();
    }

    int MrVocalRiderView::controlsDrawerParamCount() const noexcept
    {
        return chrome != nullptr ? chrome->controlsDrawerParamCount() : numParams;
    }

    juce::String MrVocalRiderView::currentPresetLabel() const
    {
        return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default");
    }

    // =========================================================================
    // Deterministic Headless Preview Injection
    // =========================================================================
    void MrVocalRiderView::injectTelemetryForPreview (const dsp::vocalRider::Telemetry& t,
                                                      const std::vector<dsp::vocalRider::HistoryPoint>& history,
                                                      double displayTimeSec)
    {
        hasInjectedPreview = true;
        tel = t;
        liveHistory = history;
        displayCursorSec = displayTimeSec;
        repaint();
    }

    void MrVocalRiderView::injectAnalysisForPreview (dsp::vocalRider::AnalysisResult result,
                                                     double cursorTimeSec,
                                                     bool enterDraftStage,
                                                     bool previewActive)
    {
        hasInjectedPreview = true;
        analysis = std::move (result);
        draftStage = enterDraftStage && analysis.valid;
        previewOn = previewActive && draftStage;
        displayCursorSec = cursorTimeSec;
        if (! draftStage && ! analysis.valid)
            statusMessage.clear();
        if (analysis.valid)
            currentCurve = dsp::vocalRider::buildCurve (analysis);
        else
            currentCurve.clear();
        refresh();
    }

    void MrVocalRiderView::clearPreviewInjection()
    {
        hasInjectedPreview = false;
        liveHistory.clear();
        tel = {};
        repaint();
    }

    void MrVocalRiderView::triggerTimerTickForTest()
    {
        timerCallback();
    }

    // =========================================================================
    // Listeners, Timer & Refresh
    // =========================================================================
    void MrVocalRiderView::projectChanged()
    {
        // Guard against stale async replies or accidental write capture on project/preset change
        if (analyzing)
            cancelOfflineAnalysis();

        const auto nextPreset = chrome != nullptr ? chrome->currentPresetLabel() : juce::String();
        if (nextPreset != lastLoadedPresetName)
        {
            lastLoadedPresetName = nextPreset;
            linkRange = false; // Restore asymmetric presets accurately
            if (writeCapturing)
                stopWriteCapture (true);
        }

        refreshBackingChoices();
        refreshSidechainChoices();
        refresh();
    }

    void MrVocalRiderView::timerCallback()
    {
        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        if (hasInjectedPreview)
            return;

        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            const auto newTel = dsp::vocalRider::readTelemetry (*fx);
            std::array<dsp::vocalRider::HistoryPoint, 64> chunk {};
            const size_t n = dsp::vocalRider::readHistory (*fx, chunk.data(), chunk.size(), lastHistorySeq);

            tel = newTel;
            if (n > 0)
            {
                for (size_t i = 0; i < n; ++i)
                {
                    liveHistory.push_back (chunk[i]);
                    if (writeCapturing && chunk[i].playing)
                        writeCaptureBuffer.push_back (chunk[i]);
                }
                constexpr size_t kMaxVisibleHistory = 400; // ~8 seconds at 20 ms
                if (liveHistory.size() > kMaxVisibleHistory)
                    liveHistory.erase (liveHistory.begin(),
                                       liveHistory.begin() + static_cast<std::ptrdiff_t> (liveHistory.size() - kMaxVisibleHistory));
            }
            if (studio.player().isPlaying())
                displayCursorSec = studio.project().secondsAt (studio.player().playheadBeat());

            if (! holdDisplay)
                repaint();
        }
    }

    void MrVocalRiderView::hideChromeSidechainBox()
    {
        // Hide PluginChrome's generic sidechain ComboBox (MrVocalRiderView owns its lead-free Key/Backing selector)
        for (int i = 0; i < getNumChildComponents(); ++i)
        {
            if (auto* cb = dynamic_cast<juce::ComboBox*> (getChildComponent (i)))
                cb->setVisible (false);
        }
    }

    void MrVocalRiderView::updateToolbarVisibility()
    {
        const bool rt = realTimeMode;
        if (writtenTabBtn != nullptr)  writtenTabBtn->setActiveLook (! rt);
        if (realTimeTabBtn != nullptr) realTimeTabBtn->setActiveLook (rt);

        if (analyzeBtn != nullptr)         analyzeBtn->setVisible (! rt);
        if (previewBtn != nullptr)         previewBtn->setVisible (! rt);
        if (destinationMenuBtn != nullptr) destinationMenuBtn->setVisible (! rt);
        if (applyBtn != nullptr)           applyBtn->setVisible (! rt);
        if (cancelDraftBtn != nullptr)     cancelDraftBtn->setVisible (! rt);

        for (auto& b : speedBtns)
            if (b != nullptr) b->setVisible (rt);
        if (autoTargetRtBtn != nullptr)      autoTargetRtBtn->setVisible (rt);
        if (writeCaptureBtn != nullptr)      writeCaptureBtn->setVisible (rt);
        if (autoTargetWrittenBtn != nullptr) autoTargetWrittenBtn->setVisible (! rt);
    }

    void MrVocalRiderView::refresh()
    {
        const auto* fx = effect();
        if (fx == nullptr)
            return;

        bypassed = fx->bypassed;
        if (chrome != nullptr)
            chrome->refreshFromModel();
        hideChromeSidechainBox();

        for (int i = 0; i < numParams; ++i)
            cachedParams[static_cast<size_t> (i)] = readParam (i);

        monitorOn = fx->pluginState.str().find ("monitor=0") == std::string::npos;
        realTimeMode = cachedParams[dsp::vocalRider::modeIndex] >= 0.5f;

        for (int i = 0; i < numKnobs; ++i)
        {
            const int pIdx = kKnobParamIndices[static_cast<size_t> (i)];
            const float val = cachedParams[static_cast<size_t> (pIdx)];
            if (! knobs[static_cast<size_t> (i)].isMouseButtonDown())
                knobs[static_cast<size_t> (i)].setValue (val, juce::dontSendNotification);
            if (readouts[static_cast<size_t> (i)] != nullptr)
                readouts[static_cast<size_t> (i)]->setValueText (formatParamValue (pIdx, val));
            knobs[static_cast<size_t> (i)].setAlpha (bypassed ? 0.55f : 1.0f);
        }

        if (analysis.valid && draftStage)
            rebuildCurveAndSyncPreview();

        updateToolbarVisibility();
        refreshBackingChoices();
        refreshSidechainChoices();

        const bool committed = hasCommittedRiderLane();
        const bool emptyBeforeAnalysis = ! realTimeMode && ! draftStage && ! committed;
        const bool hasValidDraft = draftStage && analysis.valid && ! currentCurve.empty();
        bool anyAccepted = false;
        for (const auto& ph : analysis.phrases)
            if (ph.accepted) { anyAccepted = true; break; }

        if (analyzeBtn != nullptr)
        {
            analyzeBtn->setActiveLook (emptyBeforeAnalysis || analyzing);
            analyzeBtn->setLabelText (analyzing ? "Stop" : "Analyze");
        }
        if (previewBtn != nullptr)
        {
            previewBtn->setEnabled (hasValidDraft && ! analyzing);
            previewBtn->setActiveLook (hasValidDraft && previewOn);
            previewBtn->setTooltip (hasValidDraft
                                        ? "Audition proposed ride curve independently of song automation."
                                        : "Unavailable until you Analyze a vocal region.");
        }
        if (destinationMenuBtn != nullptr)
            destinationMenuBtn->setLabelText (commitDestination == 1 ? "Channel volume" : "Rider gain lane");
        if (applyBtn != nullptr)
        {
            applyBtn->setEnabled (hasValidDraft && anyAccepted && ! analyzing);
            applyBtn->setActiveLook (hasValidDraft && anyAccepted);
            applyBtn->setTooltip ((hasValidDraft && anyAccepted)
                                      ? "Commit accepted phrases to the chosen automation lane in one Undo step."
                                      : "Analyze and include at least one phrase before applying.");
        }
        if (cancelDraftBtn != nullptr)
        {
            cancelDraftBtn->setEnabled (hasValidDraft || analyzing || previewOn);
            cancelDraftBtn->setTooltip ((hasValidDraft || analyzing || previewOn)
                                            ? "Discard draft and restore previous playback."
                                            : "No active draft or scan to cancel.");
        }

        // Real-Time speed shortcuts & capture button states
        const float speedMs = cachedParams[dsp::vocalRider::smoothingIndex];
        const int speedIdx = (speedMs < 90.0f) ? 0 : (speedMs < 200.0f ? 1 : 2);
        for (int i = 0; i < 3; ++i)
            if (speedBtns[static_cast<size_t> (i)] != nullptr)
                speedBtns[static_cast<size_t> (i)]->setActiveLook (i == speedIdx);

        if (autoTargetRtBtn != nullptr)
            autoTargetRtBtn->setLabelText (writeCapturing ? "Discard" : "Auto target");
        if (writeCaptureBtn != nullptr)
        {
            writeCaptureBtn->setLabelText (writeCapturing ? "Stop write" : "Write to curve");
            writeCaptureBtn->setActiveLook (writeCapturing);
        }

        if (linkRangeBtn != nullptr)
        {
            linkRangeBtn->setLabelText (linkRange ? "Linked" : "Link range");
            linkRangeBtn->setActiveLook (linkRange);
        }
        if (holdBtn != nullptr)
        {
            holdBtn->setLabelText (holdDisplay ? "Release" : "Hold");
            holdBtn->setActiveLook (holdDisplay);
        }

        if (phrasesBtn != nullptr)
        {
            phrasesBtn->setEnabled (! realTimeMode && draftStage && ! analysis.phrases.empty());
            phrasesBtn->setActiveLook (! realTimeMode && isPhraseListOpen());
        }
        if (breathGuardBtn != nullptr)
            breathGuardBtn->setActiveLook (cachedParams[dsp::vocalRider::breathProtectIndex] >= 0.5f);

        if (monitorBtn != nullptr)
        {
            const bool activeState = (! realTimeMode && draftStage) ? previewOn : monitorOn;
            juce::String mLabel;
            if (realTimeMode)
                mLabel = activeState ? "Ride" : "Idle";
            else if (draftStage)
                mLabel = activeState ? "Audition" : "Off";
            else if (committed)
                mLabel = activeState ? "Read" : "Off";
            else
                mLabel = activeState ? "Manual" : "Off";
            monitorBtn->setLabelText (mLabel);
            monitorBtn->setActiveLook (activeState);
        }

        repaint();
    }

    void MrVocalRiderView::lookAndFeelChanged()
    {
        repaint();
    }

    void MrVocalRiderView::visibilityChanged()
    {
        if (! isVisible())
        {
            if (writeCapturing)
                stopWriteCapture (true);
            dismissInlineEditors();
        }
    }

    // =========================================================================
    // Geometry & Static Path Caching
    // =========================================================================
    MrVocalRiderView::BodyGeometry MrVocalRiderView::computeBodyGeometry() const noexcept
    {
        BodyGeometry bg;
        bg.sx = static_cast<float> (std::max (1, getWidth())) / static_cast<float> (baseWidth);
        bg.sy = static_cast<float> (std::max (1, getHeight())) / static_cast<float> (baseHeight);
        bg.s  = std::min (bg.sx, bg.sy);
        bg.ox = 0.0f;
        bg.oy = 0.0f;
        return bg;
    }

    float MrVocalRiderView::currentGraphSpanDb() const noexcept
    {
        float maxGain = std::max (cachedParams[dsp::vocalRider::maxUpIndex], cachedParams[dsp::vocalRider::maxDownIndex]);
        if (! realTimeMode && draftStage && ! currentCurve.empty())
        {
            for (const auto& pt : currentCurve)
                maxGain = std::max (maxGain, std::abs (pt.gainDb));
        }
        else if (realTimeMode)
        {
            const auto& hist = holdDisplay ? heldHistory : liveHistory;
            for (const auto& hp : hist)
                maxGain = std::max (maxGain, std::abs (hp.gainDb));
        }
        return std::max (5.0f, maxGain + 1.5f);
    }

    float MrVocalRiderView::gainDbToPlotY (float db, const BodyGeometry& bg, float spanDb) const noexcept
    {
        const float norm = std::clamp (db / std::max (1.0f, spanDb), -1.0f, 1.0f);
        return bg.py (233.0f - 67.0f * norm);
    }

    float MrVocalRiderView::levelDbToPlotY (float db, const BodyGeometry& bg) const noexcept
    {
        const float clamped = std::clamp (db / 60.0f, -1.0f, 0.0f);
        return bg.py (166.0f - 134.0f * clamped);
    }

    float MrVocalRiderView::activeRiderDisplayGainDb() const noexcept
    {
        if (bypassed)
            return 0.0f;
        if (! realTimeMode && draftStage && ! currentCurve.empty())
        {
            if (! previewOn)
                return 0.0f;
            const double t = holdDisplay ? heldCursorSec : displayCursorSec;
            return dsp::vocalRider::evaluateCurveDb (currentCurve, t);
        }
        if (! realTimeMode && ! draftStage)
        {
            if (! monitorOn)
                return 0.0f;
            if (hasCommittedRiderLane())
            {
                const auto& tSnap = holdDisplay ? heldTel : tel;
                if (hasInjectedPreview || studio.player().isPlaying())
                    return tSnap.appliedGainDb;
                const int ch = channel();
                if (const auto* lane = studio.project().findLaneFor (model::AutomationTarget::effectParam, ch, effectId, "rideGain"))
                    return model::automationValueAt (lane->points, studio.project().beatAt (displayCursorSec));
            }
            return cachedParams[dsp::vocalRider::rideGainIndex];
        }
        const auto& tSnap = holdDisplay ? heldTel : tel;
        return monitorOn ? tSnap.appliedGainDb : 0.0f;
    }

    void MrVocalRiderView::rebuildStaticGraphCache (const BodyGeometry& bg)
    {
        if (cachedGridW == getWidth() && cachedGridH == getHeight())
            return;
        cachedGridW = getWidth();
        cachedGridH = getHeight();

        cachedMajorVGrid.clear();
        cachedMinorVGrid.clear();
        cachedHGrid.clear();
        cachedZeroLine.clear();

        for (int j = 0; j <= 8; ++j)
        {
            const float lx = 80.0f + 639.0f * static_cast<float> (j) / 8.0f;
            auto& target = (j % 2 == 0) ? cachedMajorVGrid : cachedMinorVGrid;
            target.startNewSubPath (bg.px (lx), bg.py (166.0f));
            target.lineTo (bg.px (lx), bg.py (300.0f));
        }

        for (int j = 0; j <= 5; ++j)
        {
            const float ly = 166.0f + 134.0f * (static_cast<float> (j) / 5.0f);
            cachedHGrid.startNewSubPath (bg.px (80.0f), bg.py (ly));
            cachedHGrid.lineTo (bg.px (719.0f), bg.py (ly));
        }

        cachedZeroLine.startNewSubPath (bg.px (80.0f), bg.py (233.0f));
        cachedZeroLine.lineTo (bg.px (719.0f), bg.py (233.0f));
    }

    void MrVocalRiderView::resized()
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->layout (getLocalBounds(), cs);
        hideChromeSidechainBox();

        const auto bg = computeBodyGeometry();
        rebuildStaticGraphCache (bg);

        // Toolbar (y = 80..111 inside content area, matching v5.1 coordinates cleanly below PluginChrome header y=78)
        constexpr float kToolY = 80.0f;
        constexpr float kToolH = 30.0f;
        if (writtenTabBtn != nullptr)  writtenTabBtn->setBounds (bg.rect (12.0f, kToolY, 119.0f, kToolH));
        if (realTimeTabBtn != nullptr) realTimeTabBtn->setBounds (bg.rect (135.0f, kToolY, 123.0f, kToolH));
        if (referenceMenuBtn != nullptr) referenceMenuBtn->setBounds (bg.rect (267.0f, kToolY, 171.0f, kToolH));

        if (analyzeBtn != nullptr)         analyzeBtn->setBounds (bg.rect (447.0f, kToolY, 82.0f, kToolH));
        if (previewBtn != nullptr)         previewBtn->setBounds (bg.rect (535.0f, kToolY, 82.0f, kToolH));
        if (destinationMenuBtn != nullptr) destinationMenuBtn->setBounds (bg.rect (625.0f, kToolY, 143.0f, kToolH));
        if (applyBtn != nullptr)           applyBtn->setBounds (bg.rect (776.0f, kToolY, 77.0f, kToolH));
        if (cancelDraftBtn != nullptr)     cancelDraftBtn->setBounds (bg.rect (861.0f, kToolY, 87.0f, kToolH));

        for (int i = 0; i < 3; ++i)
            if (speedBtns[static_cast<size_t> (i)] != nullptr)
                speedBtns[static_cast<size_t> (i)]->setBounds (bg.rect (447.0f + 82.0f * static_cast<float> (i), kToolY, 77.0f, kToolH));
        if (autoTargetRtBtn != nullptr) autoTargetRtBtn->setBounds (bg.rect (704.0f, kToolY, 100.0f, kToolH));
        if (writeCaptureBtn != nullptr) writeCaptureBtn->setBounds (bg.rect (812.0f, kToolY, 136.0f, kToolH));

        // Graph header controls (y = 125..151)
        const std::array<float, 3> legX {{ 156.0f, 240.0f, 334.0f }};
        const std::array<float, 3> legW {{ 78.0f, 88.0f, 82.0f }};
        for (int i = 0; i < 3; ++i)
            if (traceBtns[static_cast<size_t> (i)] != nullptr)
                traceBtns[static_cast<size_t> (i)]->setBounds (bg.rect (legX[static_cast<size_t> (i)], 125.0f, legW[static_cast<size_t> (i)], 26.0f));

        if (linkRangeBtn != nullptr)         linkRangeBtn->setBounds (bg.rect (426.0f, 125.0f, 101.0f, 26.0f));
        if (autoTargetWrittenBtn != nullptr) autoTargetWrittenBtn->setBounds (bg.rect (535.0f, 125.0f, 99.0f, 26.0f));
        if (holdBtn != nullptr)              holdBtn->setBounds (bg.rect (642.0f, 125.0f, 64.0f, 26.0f));

        // 7 Knobs + clickable numeric readouts (y = 348..455)
        const int boxPx = std::max (26, juce::roundToInt (kKnobBoxSide * bg.s));
        for (int i = 0; i < numKnobs; ++i)
        {
            const float cx = bg.px (kKnobCentersX[static_cast<size_t> (i)]);
            const float cy = bg.py (kKnobCenterY);
            knobs[static_cast<size_t> (i)].setBounds (juce::roundToInt (cx - boxPx * 0.5f),
                                                      juce::roundToInt (cy - boxPx * 0.5f),
                                                      boxPx, boxPx);
            if (readouts[static_cast<size_t> (i)] != nullptr)
                readouts[static_cast<size_t> (i)]->setBounds (bg.rect (kKnobCentersX[static_cast<size_t> (i)] - 46.0f, 434.0f, 92.0f, 20.0f));
        }

        // Footer custom controls aligned with PluginChrome's footer bar
        const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * bg.sy));
        const int footY = getHeight() - footH - std::max (2, juce::roundToInt (6.0f * bg.sy));
        const int btnH = std::clamp (juce::roundToInt (28.0f * bg.sy), 20, 32);
        const int btnY = footY + (footH - btnH) / 2;

        if (initBtn != nullptr)        initBtn->setBounds (juce::roundToInt (bg.px (158.0f)), btnY, std::max (32, juce::roundToInt (44.0f * bg.sx)), btnH);
        if (helpBtn != nullptr)        helpBtn->setBounds (juce::roundToInt (bg.px (414.0f)), btnY, std::max (48, juce::roundToInt (70.0f * bg.sx)), btnH);
        if (phrasesBtn != nullptr)     phrasesBtn->setBounds (juce::roundToInt (bg.px (490.0f)), btnY, std::max (54, juce::roundToInt (74.0f * bg.sx)), btnH);
        if (breathGuardBtn != nullptr) breathGuardBtn->setBounds (juce::roundToInt (bg.px (570.0f)), btnY, std::max (82, juce::roundToInt (132.0f * bg.sx)), btnH);
        if (monitorBtn != nullptr)     monitorBtn->setBounds (juce::roundToInt (bg.px (710.0f)), btnY, std::max (74, juce::roundToInt (122.0f * bg.sx)), btnH);

        // Overlays constrained strictly inside owner bounds
        const auto overlayBounds = (chrome != nullptr ? chrome->contentArea (getLocalBounds(), cs) : getLocalBounds())
                                       .reduced (std::max (8, juce::roundToInt (18.0f * bg.sx)),
                                                 std::max (6, juce::roundToInt (10.0f * bg.sy)));
        if (helpOverlay != nullptr)
            helpOverlay->setBounds (overlayBounds);
        if (phraseListOverlay != nullptr)
            phraseListOverlay->setBounds (overlayBounds);
        if (conflictOverlay != nullptr)
        {
            const int cw = std::min (overlayBounds.getWidth(), std::max (340, juce::roundToInt (520.0f * bg.sx)));
            const int ch = std::min (overlayBounds.getHeight(), std::max (140, juce::roundToInt (168.0f * bg.sy)));
            conflictOverlay->setBounds (overlayBounds.withSizeKeepingCentre (cw, ch));
        }

        // Hit rects for faders & readouts
        riderFaderRect    = bg.rectF (796.0f, 155.0f, 42.0f, 160.0f);
        outputFaderRect   = bg.rectF (853.0f, 155.0f, 42.0f, 160.0f);
        riderReadoutRect  = bg.rectF (794.0f, 315.0f, 46.0f, 20.0f);
        outputReadoutRect = bg.rectF (851.0f, 315.0f, 46.0f, 20.0f);
    }

    // =========================================================================
    // Mouse & Keyboard Interactions (Limit Handles, Phrase Nodes, Strips, Faders)
    // =========================================================================
    void MrVocalRiderView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
        {
            if (chrome != nullptr)
                chrome->showZoomMenu (e.getScreenPosition());
            return;
        }

        dismissInlineEditors();
        const auto pt = e.position;

        // 1. Phrase pill clicks (toggle acceptance reversibly)
        for (const auto& pill : phrasePillHits)
        {
            if (pill.bounds.contains (pt) && pill.index >= 0 && pill.index < phraseCount())
            {
                const bool curAcc = analysis.phrases[static_cast<size_t> (pill.index)].accepted;
                setPhraseAccepted (pill.index, ! curAcc);
                return;
            }
        }

        // 2. Phrase node drag (reversible vertical trim)
        if (! realTimeMode && draftStage && traceVisible[2] && ! holdDisplay)
        {
            for (const auto& node : phraseNodeHits)
            {
                if (pt.getDistanceFrom (node.centre) <= std::max (11.0f, node.radius + 4.0f))
                {
                    activeDrag = DragTarget::phraseNode;
                    dragPhraseIndex = node.index;
                    selectedPhraseIndex = node.index;
                    dragStartY = pt.y;
                    dragStartValue = analysis.phrases[static_cast<size_t> (node.index)].trimDb;
                    dragMoved = false;
                    repaint();
                    return;
                }
            }
        }

        // 3. Draggable violet limit pills (separate hit targets even at 0 dB)
        if (upperLimitPillRect.expanded (4.0f, 3.0f).contains (pt))
        {
            activeDrag = DragTarget::limitMaxUp;
            dragStartY = pt.y;
            dragStartValue = cachedParams[dsp::vocalRider::maxUpIndex];
            dragMoved = false;
            return;
        }
        if (lowerLimitPillRect.expanded (4.0f, 3.0f).contains (pt))
        {
            activeDrag = DragTarget::limitMaxDown;
            dragStartY = pt.y;
            dragStartValue = cachedParams[dsp::vocalRider::maxDownIndex];
            dragMoved = false;
            return;
        }

        // 4. Fader numeric readouts (click to type exact value)
        if (outputReadoutRect.contains (pt))
        {
            openSingleParamEditor (dsp::vocalRider::outputDbIndex, nullptr);
            return;
        }
        if (riderReadoutRect.contains (pt))
        {
            if (isManualRiderEditable())
                openSingleParamEditor (dsp::vocalRider::rideGainIndex, nullptr);
            else
                openRiderManualPrompt();
            return;
        }

        // 5. Output trim fader drag
        if (outputFaderRect.contains (pt))
        {
            activeDrag = DragTarget::outputFader;
            dragStartY = pt.y;
            dragStartValue = cachedParams[dsp::vocalRider::outputDbIndex];
            dragMoved = false;
            return;
        }

        // 6. Rider fader (manual drag when editable, explicit non-destructive menu when in auto modes)
        if (riderFaderRect.contains (pt))
        {
            if (isManualRiderEditable())
            {
                activeDrag = DragTarget::riderFader;
                dragStartY = pt.y;
                dragStartValue = cachedParams[dsp::vocalRider::rideGainIndex];
                dragMoved = false;
            }
            else
            {
                openRiderManualPrompt();
            }
            return;
        }
    }

    void MrVocalRiderView::mouseDrag (const juce::MouseEvent& e)
    {
        if (activeDrag == DragTarget::none)
            return;

        const float dy = dragStartY - e.position.y;
        if (! dragMoved && std::abs (dy) < 2.0f)
            return;

        const auto bg = computeBodyGeometry();
        const float fine = e.mods.isShiftDown() ? 0.15f : 1.0f;

        if (! dragMoved)
        {
            dragMoved = true;
            if (activeDrag == DragTarget::limitMaxUp || activeDrag == DragTarget::limitMaxDown
                || activeDrag == DragTarget::riderFader || activeDrag == DragTarget::outputFader)
            {
                studio.checkpoint();
                dragGestureParam = (activeDrag == DragTarget::limitMaxUp) ? "maxUp"
                                 : (activeDrag == DragTarget::limitMaxDown) ? "maxDown"
                                 : (activeDrag == DragTarget::outputFader) ? "outputDb" : "rideGain";
                studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, dragGestureParam, true);
                if (linkRange && (activeDrag == DragTarget::limitMaxUp || activeDrag == DragTarget::limitMaxDown))
                {
                    const char* other = (activeDrag == DragTarget::limitMaxUp) ? "maxDown" : "maxUp";
                    studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, other, true);
                }
                dragGestureOpen = true;
            }
        }

        if (activeDrag == DragTarget::phraseNode)
        {
            const float spanDb = currentGraphSpanDb();
            const float dbPerPx = spanDb / std::max (10.0f, 67.0f * bg.sy);
            const float nextTrim = std::clamp (dragStartValue + dy * dbPerPx * fine, -12.0f, 12.0f);
            setPhraseTrimDb (dragPhraseIndex, nextTrim);
        }
        else if (activeDrag == DragTarget::limitMaxUp)
        {
            const float spanDb = currentGraphSpanDb();
            const float dbPerPx = spanDb / std::max (10.0f, 67.0f * bg.sy);
            const float next = std::clamp (dragStartValue + dy * dbPerPx * fine, 0.0f, 12.0f);
            writeLimitPair (true, next, false);
        }
        else if (activeDrag == DragTarget::limitMaxDown)
        {
            const float spanDb = currentGraphSpanDb();
            const float dbPerPx = spanDb / std::max (10.0f, 67.0f * bg.sy);
            const float next = std::clamp (dragStartValue - dy * dbPerPx * fine, 0.0f, 12.0f);
            writeLimitPair (false, next, false);
        }
        else if (activeDrag == DragTarget::outputFader)
        {
            const float dbPerPx = 1.0f / std::max (1.0f, 5.16f * bg.sy);
            const float next = std::clamp (dragStartValue + dy * dbPerPx * fine, -12.0f, 12.0f);
            writeParam (dsp::vocalRider::outputDbIndex, next, false);
        }
        else if (activeDrag == DragTarget::riderFader)
        {
            const float dbPerPx = 1.0f / std::max (1.0f, 5.16f * bg.sy);
            const float next = std::clamp (dragStartValue + dy * dbPerPx * fine, -12.0f, 12.0f);
            writeParam (dsp::vocalRider::rideGainIndex, next, false);
        }
    }

    void MrVocalRiderView::mouseUp (const juce::MouseEvent&)
    {
        if (dragGestureOpen)
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, dragGestureParam, false);
            if (linkRange && (activeDrag == DragTarget::limitMaxUp || activeDrag == DragTarget::limitMaxDown))
            {
                const char* other = (activeDrag == DragTarget::limitMaxUp) ? "maxDown" : "maxUp";
                studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, other, false);
            }
            dragGestureOpen = false;
            dragGestureParam.clear();
        }
        activeDrag = DragTarget::none;
        dragPhraseIndex = -1;
        dragMoved = false;
    }

    void MrVocalRiderView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        const auto pt = e.position;
        if (! realTimeMode && draftStage && traceVisible[2] && ! holdDisplay)
        {
            for (const auto& node : phraseNodeHits)
            {
                if (pt.getDistanceFrom (node.centre) <= std::max (11.0f, node.radius + 4.0f))
                {
                    resetPhraseTrim (node.index);
                    return;
                }
            }
        }
        if (upperLimitPillRect.expanded (4.0f, 3.0f).contains (pt))
        {
            writeLimitPair (true, 3.0f, true);
            return;
        }
        if (lowerLimitPillRect.expanded (4.0f, 3.0f).contains (pt))
        {
            writeLimitPair (false, 3.0f, true);
            return;
        }
        if (outputFaderRect.contains (pt))
        {
            writeParam (dsp::vocalRider::outputDbIndex, 0.0f, true);
            return;
        }
        if (riderFaderRect.contains (pt) && isManualRiderEditable())
        {
            writeParam (dsp::vocalRider::rideGainIndex, 0.0f, true);
            return;
        }
    }

    void MrVocalRiderView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        if (std::abs (w.deltaY) < 1.0e-4f)
            return;
        const auto pt = e.position;
        const float step = (e.mods.isShiftDown() ? 0.1f : 0.5f) * (w.deltaY > 0.0f ? 1.0f : -1.0f);
        if (outputFaderRect.contains (pt))
        {
            const float cur = readParam (dsp::vocalRider::outputDbIndex);
            writeParam (dsp::vocalRider::outputDbIndex, std::clamp (cur + step, -12.0f, 12.0f), true);
            return;
        }
        if (riderFaderRect.contains (pt) && isManualRiderEditable())
        {
            const float cur = readParam (dsp::vocalRider::rideGainIndex);
            writeParam (dsp::vocalRider::rideGainIndex, std::clamp (cur + step, -12.0f, 12.0f), true);
            return;
        }
    }

    bool MrVocalRiderView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::F1Key)
        {
            showHelp();
            return true;
        }
        if (k == juce::KeyPress::escapeKey)
        {
            if (isHelpOverlayOpen()) { setHelpOverlayOpen (false); return true; }
            if (isPhraseListOpen())  { setPhraseListOpen (false); return true; }
            if (conflictOverlay != nullptr && conflictOverlay->isVisible()) { conflictOverlay->setVisible (false); return true; }
            if (inlineEditor != nullptr) { dismissInlineEditors(); return true; }
        }
        if (selectedPhraseIndex >= 0 && selectedPhraseIndex < phraseCount() && ! realTimeMode && draftStage)
        {
            if (k == juce::KeyPress::upKey)
            {
                setPhraseTrimDb (selectedPhraseIndex, analysis.phrases[static_cast<size_t> (selectedPhraseIndex)].trimDb + (k.getModifiers().isShiftDown() ? 0.1f : 0.25f));
                return true;
            }
            if (k == juce::KeyPress::downKey)
            {
                setPhraseTrimDb (selectedPhraseIndex, analysis.phrases[static_cast<size_t> (selectedPhraseIndex)].trimDb - (k.getModifiers().isShiftDown() ? 0.1f : 0.25f));
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                resetPhraseTrim (selectedPhraseIndex);
                return true;
            }
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                setPhraseAccepted (selectedPhraseIndex, ! analysis.phrases[static_cast<size_t> (selectedPhraseIndex)].accepted);
                return true;
            }
        }
        return false;
    }

    // =========================================================================
    // Main Paint (100% Semantic Look Tokens, Matching All 6 v5.1 Reference States)
    // =========================================================================
    void MrVocalRiderView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->paint (g, getLocalBounds(), cs, true);

        const auto bg = computeBodyGeometry();
        rebuildStaticGraphCache (bg);

        const auto& lk = currentLook();
        const juce::Colour hairCol   = cardHairlineColour();
        const juce::Colour strokeCol = controlStrokeColour();
        const juce::Colour cyanCol   = cyanColour();
        const juce::Colour violetCol = violetColour();
        const juce::Colour mintCol   = mintColour();
        const juce::Colour amberCol  = amberColour();

        auto paintCard = [&] (juce::Rectangle<float> rect)
        {
            const float rad = std::clamp (10.0f * bg.s, 5.0f, 14.0f);
            juce::ColourGradient grad (colour::raised.interpolatedWith (colour::text, lk.dark ? 0.04f : 0.01f),
                                       rect.getX(), rect.getY(),
                                       colour::raised.interpolatedWith (colour::canvas, lk.dark ? 0.12f : 0.04f),
                                       rect.getX(), rect.getBottom(), false);
            g.setGradientFill (grad);
            g.fillRoundedRectangle (rect, rad);
            g.setColour (hairCol);
            g.drawRoundedRectangle (rect.reduced (0.5f), rad, 1.0f);
        };

        // 1. Main Graph Card (x=12..777, y=119..340) & Faders Card (x=786..948, y=119..340)
        const auto graphCard  = bg.rectF (12.0f, 119.0f, 765.0f, 221.0f);
        const auto fadersCard = bg.rectF (786.0f, 119.0f, 162.0f, 221.0f);
        const auto knobCard   = bg.rectF (12.0f, 348.0f, 936.0f, 108.0f);
        paintCard (graphCard);
        paintCard (fadersCard);
        paintCard (knobCard);

        // 2. Graph Header Status LED, Status Label, Real-Time Key Readout, and Time Readout
        const auto& activeTel = holdDisplay ? heldTel : tel;
        const bool committed = hasCommittedRiderLane();
        const bool inactiveMonitor = bypassed || (realTimeMode ? ! monitorOn : (draftStage ? ! previewOn : ! monitorOn));

        juce::String statusLabel;
        juce::Colour dotCol = mintCol;
        if (bypassed)
        {
            statusLabel = "BYPASSED";
            dotCol = colour::textDim;
        }
        else if (writeCapturing)
        {
            statusLabel = "CAPTURING";
            dotCol = colour::record;
        }
        else if (analyzing)
        {
            statusLabel = "ANALYZING";
            dotCol = colour::accent;
        }
        else if (inactiveMonitor)
        {
            statusLabel = realTimeMode ? "IDLE" : "OFF";
            dotCol = colour::textDim;
        }
        else if (realTimeMode && activeTel.breathGuarded)
        {
            statusLabel = "BREATH GUARD";
            dotCol = amberCol;
        }
        else if (realTimeMode && activeTel.holdingPause && ! hasInjectedPreview && liveHistory.empty())
        {
            statusLabel = "PAUSE HOLD";
            dotCol = amberCol;
        }
        else if (realTimeMode)
        {
            statusLabel = "LIVE RIDE";
            dotCol = mintCol;
        }
        else if (draftStage)
        {
            statusLabel = "PREVIEW";
            dotCol = mintCol;
        }
        else if (committed)
        {
            statusLabel = "READ";
            dotCol = mintCol;
        }
        else
        {
            statusLabel = "MANUAL";
            dotCol = mintCol;
        }

        const float dotR = std::max (2.5f, 3.8f * bg.s);
        g.setColour (dotCol);
        g.fillEllipse (bg.px (29.0f) - dotR, bg.py (138.0f) - dotR, dotR * 2.0f, dotR * 2.0f);
        g.setColour (inactiveMonitor ? colour::textDim : colour::text);
        g.setFont (font (std::clamp (11.6f * bg.s, 8.5f, 15.0f), Weight::semibold));
        g.drawText (statusLabel, bg.rect (40.0f, 127.0f, 112.0f, 22.0f), juce::Justification::centredLeft, true);

        // Real-time Key level readout (slot x=535..634 where Auto target sits in Written mode)
        if (realTimeMode)
        {
            const auto* fx = effect();
            const bool scAssigned = fx != nullptr && fx->sidechain > 0;
            juce::String keyText = "Self / Solo";
            juce::Colour keyCol = mintCol;
            if (scAssigned)
            {
                if (activeTel.musicActive && activeTel.musicLevelDb > -60.0f)
                    keyText = "Key " + formatDbSigned (activeTel.musicLevelDb, true);
                else
                {
                    keyText = "Key silent";
                    keyCol = colour::textDim;
                }
            }
            g.setColour (keyCol);
            g.setFont (font (std::clamp (11.8f * bg.s, 8.5f, 14.5f), Weight::semibold));
            g.drawText (keyText, bg.rect (532.0f, 127.0f, 106.0f, 22.0f), juce::Justification::centred, true);
        }

        // Right-aligned Time Readout
        const double shownSec = holdDisplay ? heldCursorSec : displayCursorSec;
        g.setColour (colour::textDim);
        g.setFont (monoFont (std::clamp (12.0f * bg.s, 8.5f, 15.0f)));
        g.drawText (juce::String (std::max (0.0, shownSec), 2) + " s",
                    bg.rect (708.0f, 127.0f, 58.0f, 22.0f), juce::Justification::centredRight, true);

        // 3. Plot Canvas (x=22..767, y=158..309)
        const auto plotOuter = bg.rectF (22.0f, 158.0f, 745.0f, 151.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plotOuter, std::clamp (7.0f * bg.s, 4.0f, 10.0f));
        g.setColour (hairCol);
        g.drawRoundedRectangle (plotOuter.reduced (0.5f), std::clamp (7.0f * bg.s, 4.0f, 10.0f), 1.0f);

        // Static cached grid lines
        g.setColour (colour::canvas.interpolatedWith (colour::text, 0.145f));
        g.strokePath (cachedMajorVGrid, juce::PathStrokeType (1.0f));
        g.setColour (colour::canvas.interpolatedWith (colour::text, 0.065f));
        g.strokePath (cachedMinorVGrid, juce::PathStrokeType (1.0f));
        g.setColour (colour::canvas.interpolatedWith (colour::text, 0.10f));
        g.strokePath (cachedHGrid, juce::PathStrokeType (1.0f));

        // Right-side dBFS axis labels (0, -12, -24, -36, -48, -60)
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (10.6f * bg.s, 7.5f, 13.5f), Weight::medium));
        for (int j = 0; j <= 5; ++j)
        {
            const float ly = 166.0f + 134.0f * (static_cast<float> (j) / 5.0f);
            const juce::String lbl = (j == 0) ? "0" : juce::String (-j * 12);
            g.drawText (lbl, juce::Rectangle<int> (juce::roundToInt (bg.px (722.0f)),
                                                   juce::roundToInt (bg.py (ly) - 7.0f * bg.s),
                                                   std::max (20, juce::roundToInt (36.0f * bg.sx)),
                                                   std::max (12, juce::roundToInt (14.0f * bg.s))),
                        juce::Justification::centredRight, false);
        }

        // 4. Signal & Gain Curves inside plot [x=80..719, y=166..300]
        const float spanDb = currentGraphSpanDb();
        const float outTrim = bypassed ? 0.0f : cachedParams[dsp::vocalRider::outputDbIndex];
        phraseNodeHits.clear();
        phrasePillHits.clear();

        const bool hasOfflineFrames = analysis.valid && ! analysis.frames.empty();
        const auto& rtHist = holdDisplay ? heldHistory : liveHistory;
        const bool showOfflineData = ! realTimeMode && hasOfflineFrames;
        const bool showRtHistory   = realTimeMode && ! rtHist.empty();

        double xStartSec = 0.0;
        double xDurSec = 8.0;

        if (showOfflineData)
        {
            xStartSec = analysis.regionStartSec;
            xDurSec = std::max (0.05, analysis.regionEndSec - analysis.regionStartSec);
            auto timeToX = [&] (double t) -> float
            {
                const float u = static_cast<float> (std::clamp ((t - xStartSec) / xDurSec, 0.0, 1.0));
                return bg.px (80.0f + 639.0f * u);
            };

            const size_t nFrames = analysis.frames.size();
            const size_t step = std::max<size_t> (1, nFrames / 320);

            juce::Path inPath, outPath, outFill, ridePath;
            bool started = false;
            float firstX = bg.px (80.0f);
            float lastX = bg.px (719.0f);

            const auto* committedLane = (! draftStage && committed)
                                            ? studio.project().findLaneFor (model::AutomationTarget::effectParam, channel(), effectId, "rideGain")
                                            : nullptr;

            for (size_t i = 0; i < nFrames; i += step)
            {
                const auto& fr = analysis.frames[i];
                const float x = timeToX (fr.timeSec);
                float gDb = 0.0f;
                if (draftStage)
                    gDb = dsp::vocalRider::evaluateCurveDb (currentCurve, fr.timeSec);
                else if (committedLane != nullptr)
                    gDb = model::automationValueAt (committedLane->points, studio.project().beatAt (fr.timeSec));
                else
                    gDb = cachedParams[dsp::vocalRider::rideGainIndex];

                const float appliedHere = (bypassed || inactiveMonitor) ? 0.0f : gDb;
                const float outDb = fr.vocalDb <= -95.0f ? -96.0f : (fr.vocalDb + appliedHere + outTrim);
                const float yIn  = levelDbToPlotY (fr.vocalDb, bg);
                const float yOut = levelDbToPlotY (outDb, bg);
                const float yRd  = gainDbToPlotY (gDb, bg, spanDb);

                if (! started)
                {
                    firstX = x;
                    inPath.startNewSubPath (x, yIn);
                    outPath.startNewSubPath (x, yOut);
                    outFill.startNewSubPath (x, bg.py (300.0f));
                    outFill.lineTo (x, yOut);
                    ridePath.startNewSubPath (x, yRd);
                    started = true;
                }
                else
                {
                    inPath.lineTo (x, yIn);
                    outPath.lineTo (x, yOut);
                    outFill.lineTo (x, yOut);
                    ridePath.lineTo (x, yRd);
                }
                lastX = x;
            }

            if (started)
            {
                outFill.lineTo (lastX, bg.py (300.0f));
                outFill.closeSubPath();

                if (traceVisible[1])
                {
                    juce::ColourGradient fillGrad (cyanCol.withAlpha (lk.dark ? 0.34f : 0.24f),
                                                   firstX, bg.py (166.0f),
                                                   cyanCol.withAlpha (0.02f),
                                                   firstX, bg.py (300.0f), false);
                    g.setGradientFill (fillGrad);
                    g.fillPath (outFill);
                    g.setColour (mintCol.withAlpha (0.86f));
                    g.strokePath (outPath, juce::PathStrokeType (std::max (1.0f, 1.3f * bg.s)));
                }
                if (traceVisible[0])
                {
                    juce::Path dashedIn;
                    const float dPat[2] { 3.0f * bg.s, 3.0f * bg.s };
                    juce::PathStrokeType (std::max (1.0f, 1.2f * bg.s)).createDashedStroke (dashedIn, inPath, dPat, 2);
                    g.setColour (colour::textDim.withAlpha (0.85f));
                    g.fillPath (dashedIn);
                }
                if (traceVisible[2])
                {
                    if (! inactiveMonitor)
                    {
                        g.setColour (cyanCol.withAlpha (lk.dark ? 0.11f : 0.08f));
                        g.strokePath (ridePath, juce::PathStrokeType (std::max (5.0f, 7.5f * bg.s),
                                                                      juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                        g.setColour (colour::canvas.withAlpha (0.65f));
                        g.strokePath (ridePath, juce::PathStrokeType (std::max (3.0f, 4.0f * bg.s),
                                                                      juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                        g.setColour (cyanCol);
                        g.strokePath (ridePath, juce::PathStrokeType (std::max (1.8f, 2.35f * bg.s),
                                                                      juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    }
                    else
                    {
                        juce::Path dashedRide;
                        const float dPat[2] { 6.0f * bg.s, 4.0f * bg.s };
                        juce::PathStrokeType (std::max (1.6f, 2.2f * bg.s)).createDashedStroke (dashedRide, ridePath, dPat, 2);
                        g.setColour (colour::textDim);
                        g.fillPath (dashedRide);
                    }
                }
            }
        }
        else if (showRtHistory)
        {
            const size_t n = rtHist.size();
            xStartSec = rtHist.front().timeSec;
            xDurSec = std::max (0.1, rtHist.back().timeSec - xStartSec);
            if (xDurSec < 1.0)
                xDurSec = std::max (1.0, static_cast<double> (n) * 0.02);

            auto idxToX = [&] (size_t idx) -> float
            {
                const float u = n > 1 ? static_cast<float> (idx) / static_cast<float> (n - 1) : 1.0f;
                return bg.px (80.0f + 639.0f * u);
            };

            // Break paths cleanly on transport discontinuities (never interpolate across seeks/loops!)
            juce::Path inPath, outPath, outFill, ridePath;
            bool segOpen = false;
            float segStartX = bg.px (80.0f);
            float segLastX = bg.px (80.0f);

            auto closeFillSeg = [&]
            {
                if (segOpen)
                {
                    outFill.lineTo (segLastX, bg.py (300.0f));
                    outFill.lineTo (segStartX, bg.py (300.0f));
                    outFill.closeSubPath();
                    segOpen = false;
                }
            };

            for (size_t i = 0; i < n; ++i)
            {
                const auto& hp = rtHist[i];
                const float x = idxToX (i);
                const float yIn  = levelDbToPlotY (hp.vocalDb, bg);
                const float yOut = levelDbToPlotY (hp.outputDb, bg);
                const float yRd  = gainDbToPlotY (hp.gainDb, bg, spanDb);

                if (i == 0 || hp.discontinuity)
                {
                    closeFillSeg();
                    inPath.startNewSubPath (x, yIn);
                    outPath.startNewSubPath (x, yOut);
                    outFill.startNewSubPath (x, bg.py (300.0f));
                    outFill.lineTo (x, yOut);
                    ridePath.startNewSubPath (x, yRd);
                    segStartX = x;
                    segOpen = true;
                }
                else
                {
                    inPath.lineTo (x, yIn);
                    outPath.lineTo (x, yOut);
                    outFill.lineTo (x, yOut);
                    ridePath.lineTo (x, yRd);
                }
                segLastX = x;
            }
            closeFillSeg();

            if (traceVisible[1])
            {
                juce::ColourGradient fillGrad (cyanCol.withAlpha (lk.dark ? 0.34f : 0.24f),
                                               bg.px (80.0f), bg.py (166.0f),
                                               cyanCol.withAlpha (0.02f),
                                               bg.px (80.0f), bg.py (300.0f), false);
                g.setGradientFill (fillGrad);
                g.fillPath (outFill);
                g.setColour (mintCol.withAlpha (0.86f));
                g.strokePath (outPath, juce::PathStrokeType (std::max (1.0f, 1.3f * bg.s)));
            }
            if (traceVisible[0])
            {
                juce::Path dashedIn;
                const float dPat[2] { 3.0f * bg.s, 3.0f * bg.s };
                juce::PathStrokeType (std::max (1.0f, 1.2f * bg.s)).createDashedStroke (dashedIn, inPath, dPat, 2);
                g.setColour (colour::textDim.withAlpha (0.85f));
                g.fillPath (dashedIn);
            }
            if (traceVisible[2])
            {
                if (! inactiveMonitor)
                {
                    g.setColour (cyanCol.withAlpha (lk.dark ? 0.11f : 0.08f));
                    g.strokePath (ridePath, juce::PathStrokeType (std::max (5.0f, 7.5f * bg.s),
                                                                  juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    g.setColour (colour::canvas.withAlpha (0.65f));
                    g.strokePath (ridePath, juce::PathStrokeType (std::max (3.0f, 4.0f * bg.s),
                                                                  juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    g.setColour (cyanCol);
                    g.strokePath (ridePath, juce::PathStrokeType (std::max (1.8f, 2.35f * bg.s),
                                                                  juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }
                else
                {
                    juce::Path dashedRide;
                    const float dPat[2] { 6.0f * bg.s, 4.0f * bg.s };
                    juce::PathStrokeType (std::max (1.6f, 2.2f * bg.s)).createDashedStroke (dashedRide, ridePath, dPat, 2);
                    g.setColour (colour::textDim);
                    g.fillPath (dashedRide);
                }
            }
        }
        else if (! realTimeMode && committed)
        {
            // Honest Read-mode rendering directly from the committed automation lane (no invented vocal waveform!)
            const auto* lane = studio.project().findLaneFor (model::AutomationTarget::effectParam, channel(), effectId, "rideGain");
            if (lane != nullptr && ! lane->points.empty() && traceVisible[2])
            {
                xStartSec = studio.project().secondsAt (regionStartBeat);
                xDurSec = std::max (0.1, studio.project().secondsAt (regionEndBeat) - xStartSec);
                juce::Path ridePath;
                constexpr int steps = 160;
                for (int i = 0; i <= steps; ++i)
                {
                    const double u = static_cast<double> (i) / static_cast<double> (steps);
                    const double tSec = xStartSec + u * xDurSec;
                    const float gDb = model::automationValueAt (lane->points, studio.project().beatAt (tSec));
                    const float x = bg.px (80.0f + 639.0f * static_cast<float> (u));
                    const float y = gainDbToPlotY (gDb, bg, spanDb);
                    if (i == 0) ridePath.startNewSubPath (x, y);
                    else        ridePath.lineTo (x, y);
                }
                g.setColour (inactiveMonitor ? colour::textDim : cyanCol);
                g.strokePath (ridePath, juce::PathStrokeType (std::max (1.8f, 2.35f * bg.s)));
            }
        }
        else if (traceVisible[2])
        {
            // Honest flat line at manual rideGain (0 dB before analysis) - never fabricates audio!
            const float flatY = gainDbToPlotY (realTimeMode ? 0.0f : cachedParams[dsp::vocalRider::rideGainIndex], bg, spanDb);
            g.setColour (inactiveMonitor ? colour::textDim : cyanCol);
            g.drawLine (bg.px (80.0f), flatY, bg.px (719.0f), flatY, std::max (1.8f, 2.35f * bg.s));
        }

        // 5. Center 0 dB dashed line + label
        {
            const float dash[2] { 2.0f * bg.s, 4.0f * bg.s };
            g.setColour (colour::canvas.interpolatedWith (colour::text, 0.38f));
            g.drawDashedLine ({ bg.px (80.0f), bg.py (233.0f), bg.px (719.0f), bg.py (233.0f) }, dash, 2, 1.0f);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.0f * bg.s, 8.0f, 14.0f), Weight::semibold));
            g.drawText ("0 dB", bg.rect (24.0f, 224.0f, 42.0f, 18.0f), juce::Justification::centredRight, false);
        }

        // 6. Draggable Violet Limit Handles (+maxUp & -maxDown, with guaranteed non-overlapping pills at 0 dB)
        for (int j = 0; j < 2; ++j)
        {
            const float valDb = (j == 0) ? cachedParams[dsp::vocalRider::maxUpIndex] : -cachedParams[dsp::vocalRider::maxDownIndex];
            const float lineY = gainDbToPlotY (valDb, bg, spanDb);
            const float pillCenterY = (j == 0) ? std::min (lineY, bg.py (211.0f)) : std::max (lineY, bg.py (255.0f));

            const float dash[2] { 5.0f * bg.s, 5.0f * bg.s };
            g.setColour (violetCol.withAlpha (0.80f));
            g.drawDashedLine ({ bg.px (80.0f), lineY, bg.px (719.0f), lineY }, dash, 2, std::max (1.0f, 1.15f * bg.s));
            g.setColour (violetCol);
            g.drawLine (bg.px (68.0f), pillCenterY, bg.px (80.0f), lineY, std::max (1.0f, 1.2f * bg.s));

            const auto pillRect = juce::Rectangle<float> (bg.px (29.0f), pillCenterY - 10.0f * bg.sy,
                                                          39.0f * bg.sx, 20.0f * bg.sy);
            if (j == 0) upperLimitPillRect = pillRect;
            else        lowerLimitPillRect = pillRect;

            g.setColour (colour::canvas.interpolatedWith (violetCol, 0.16f));
            g.fillRoundedRectangle (pillRect, std::clamp (5.0f * bg.s, 3.0f, 7.0f));
            g.setColour (colour::canvas.interpolatedWith (violetCol, 0.58f));
            g.drawRoundedRectangle (pillRect.reduced (0.5f), std::clamp (5.0f * bg.s, 3.0f, 7.0f), 1.0f);

            const juce::String txt = (j == 0)
                                         ? ("+" + juce::String (cachedParams[dsp::vocalRider::maxUpIndex], 1))
                                         : (cachedParams[dsp::vocalRider::maxDownIndex] < 0.05f
                                                ? "0.0"
                                                : ("-" + juce::String (cachedParams[dsp::vocalRider::maxDownIndex], 1)));
            g.setColour (violetCol);
            g.setFont (font (std::clamp (11.2f * bg.s, 8.0f, 14.0f), Weight::semibold));
            g.drawText (txt, pillRect, juce::Justification::centred, false);
        }

        // 7. Draggable Phrase Nodes (Written Curve Draft Review)
        if (showOfflineData && draftStage && traceVisible[2])
        {
            auto timeToX = [&] (double t) -> float
            {
                const float u = static_cast<float> (std::clamp ((t - xStartSec) / xDurSec, 0.0, 1.0));
                return bg.px (80.0f + 639.0f * u);
            };

            const float outerR = std::max (4.5f, 6.6f * bg.s);
            const float innerR = std::max (2.0f, 3.2f * bg.s);

            for (size_t i = 0; i < analysis.phrases.size(); ++i)
            {
                const auto& ph = analysis.phrases[i];
                const double midSec = 0.5 * (ph.startSec + ph.endSec);
                const float nx = timeToX (midSec);
                const float gDb = dsp::vocalRider::evaluateCurveDb (currentCurve, midSec);
                const float ny = gainDbToPlotY (gDb, bg, spanDb);

                phraseNodeHits.push_back ({ static_cast<int> (i), { nx, ny }, outerR });

                g.setColour (colour::canvas);
                g.fillEllipse (nx - outerR, ny - outerR, outerR * 2.0f, outerR * 2.0f);
                g.setColour (ph.accepted ? cyanCol : colour::textDim);
                g.drawEllipse (nx - outerR, ny - outerR, outerR * 2.0f, outerR * 2.0f, std::max (1.3f, 1.7f * bg.s));
                if (ph.accepted)
                {
                    g.setColour (static_cast<int> (i) == selectedPhraseIndex ? amberCol : cyanCol);
                    g.fillEllipse (nx - innerR, ny - innerR, innerR * 2.0f, innerR * 2.0f);
                }
            }
        }

        // 8. Vertical Playhead Cursor Line + Top Triangle Marker
        if (showOfflineData || showRtHistory)
        {
            float cursorX = bg.px (719.0f);
            if (showOfflineData)
            {
                const float u = static_cast<float> (std::clamp ((shownSec - xStartSec) / xDurSec, 0.0, 1.0));
                cursorX = bg.px (80.0f + 639.0f * u);
            }
            else if (showRtHistory)
            {
                const float u = static_cast<float> (std::clamp ((shownSec - xStartSec) / xDurSec, 0.0, 1.0));
                cursorX = bg.px (80.0f + 639.0f * (hasInjectedPreview ? u : 1.0f));
            }

            g.setColour (colour::text.withAlpha (0.72f));
            g.drawLine (cursorX, bg.py (163.0f), cursorX, bg.py (303.0f), std::max (1.0f, 1.1f * bg.s));
            juce::Path tri;
            const float tw = 4.0f * bg.s;
            tri.addTriangle (cursorX - tw, bg.py (160.0f), cursorX + tw, bg.py (160.0f), cursorX, bg.py (166.0f));
            g.setColour (colour::text);
            g.fillPath (tri);
        }

        // 9. Empty / Guidance Banner (before analysis or when live RT is idle with no history)
        const bool showBeforeBanner = (! realTimeMode && ! draftStage && ! committed)
                                      || (realTimeMode && ! showRtHistory && ! writeCapturing);
        if (showBeforeBanner)
        {
            const auto banner = bg.rectF (224.0f, 173.0f, 351.0f, 27.0f);
            g.setColour (colour::control);
            g.fillRoundedRectangle (banner, std::clamp (6.0f * bg.s, 4.0f, 8.0f));
            g.setColour (strokeCol);
            g.drawRoundedRectangle (banner.reduced (0.5f), std::clamp (6.0f * bg.s, 4.0f, 8.0f), 1.0f);

            juce::String msg;
            if (! realTimeMode)
                msg = statusMessage.isNotEmpty() ? statusMessage : "Choose Analyze to build a phrase curve.";
            else
                msg = statusMessage.isNotEmpty() ? statusMessage : "Real-Time Ride ready. Play audio to view gain history.";

            g.setColour (colour::text);
            g.setFont (font (std::clamp (12.4f * bg.s, 8.5f, 15.0f), Weight::semibold));
            g.drawText (msg, banner.reduced (8.0f, 0.0f), juce::Justification::centred, true);
        }

        // 10. Bottom Strip of Graph Card: Numbered Phrase Pills (draft review) OR Time Axis Ticks
        const bool showPhraseStrip = (! realTimeMode && draftStage && ! analysis.phrases.empty());
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (10.2f * bg.s, 7.5f, 13.0f), Weight::semibold));
        g.drawText (showPhraseStrip ? "PHRASES" : "TIME", bg.rect (26.0f, 315.0f, 52.0f, 18.0f), juce::Justification::centredLeft, false);
        g.drawText ("dBFS", bg.rect (720.0f, 315.0f, 42.0f, 18.0f), juce::Justification::centredRight, false);

        if (showPhraseStrip)
        {
            auto timeToX = [&] (double t) -> float
            {
                const float u = static_cast<float> (std::clamp ((t - xStartSec) / xDurSec, 0.0, 1.0));
                return bg.px (80.0f + 639.0f * u);
            };
            for (size_t i = 0; i < analysis.phrases.size(); ++i)
            {
                const auto& ph = analysis.phrases[i];
                const float l = timeToX (ph.startSec);
                const float r = timeToX (ph.endSec);
                const float w = std::max (2.0f, r - l);
                const auto pill = juce::Rectangle<float> (l, bg.py (315.0f), w, 18.0f * bg.sy);
                phrasePillHits.push_back ({ static_cast<int> (i), pill });

                const bool on = ph.accepted;
                g.setColour (on ? colour::panel.interpolatedWith (cyanCol, 0.13f) : colour::canvas);
                g.fillRoundedRectangle (pill, std::clamp (4.0f * bg.s, 2.0f, 6.0f));
                g.setColour (on ? colour::panel.interpolatedWith (cyanCol, 0.30f) : hairCol);
                g.drawRoundedRectangle (pill.reduced (0.5f), std::clamp (4.0f * bg.s, 2.0f, 6.0f), 1.0f);

                if (w > 20.0f * bg.sx)
                {
                    const juce::Colour fg = on ? cyanCol : colour::textDim;
                    const juce::String numStr = juce::String (static_cast<int> (i) + 1).paddedLeft ('0', 2);
                    g.setFont (font (std::clamp (11.0f * bg.s, 8.0f, 13.5f), Weight::semibold));
                    if (w > 46.0f * bg.sx)
                    {
                        const float icSz = std::clamp (8.8f * bg.s, 6.0f, 11.5f);
                        const float gap = std::max (3.5f, 4.5f * bg.s);
                        const float numW = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), numStr);
                        const float totalW = icSz + gap + numW;
                        const float startX = pill.getCentreX() - totalW * 0.5f;
                        const float cx = startX + icSz * 0.5f;
                        const float cy = pill.getCentreY();
                        if (on) drawVectorCheck (g, { cx, cy }, icSz, fg, std::max (1.2f, 1.5f * bg.s));
                        else    drawVectorCross (g, { cx, cy }, icSz, fg, std::max (1.2f, 1.5f * bg.s));
                        g.setColour (fg);
                        g.drawText (numStr,
                                    juce::Rectangle<float> (startX + icSz + gap, pill.getY(), numW + 4.0f, pill.getHeight()),
                                    juce::Justification::centredLeft, false);
                    }
                    else
                    {
                        g.setColour (fg);
                        g.drawText (juce::String (static_cast<int> (i) + 1), pill, juce::Justification::centred, false);
                    }
                }
            }
        }
        else
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.0f * bg.s, 8.0f, 13.5f), Weight::medium));
            const double dur = (showOfflineData || showRtHistory || committed) ? xDurSec : 8.0;
            for (int i = 0; i <= 4; ++i)
            {
                const float lx = 80.0f + 639.0f * static_cast<float> (i) / 4.0f;
                const double tVal = dur * static_cast<double> (i) / 4.0;
                const juce::String lbl = (std::abs (tVal - std::round (tVal)) < 0.05)
                                             ? (juce::String (juce::roundToInt (tVal)) + " s")
                                             : (juce::String (tVal, 1) + " s");
                g.drawText (lbl, juce::Rectangle<int> (juce::roundToInt (bg.px (lx) - 24.0f * bg.sx),
                                                       juce::roundToInt (bg.py (315.0f)),
                                                       std::max (24, juce::roundToInt (48.0f * bg.sx)),
                                                       std::max (12, juce::roundToInt (18.0f * bg.sy))),
                            juce::Justification::centred, false);
            }
        }

        // 11. Faders & Segmented Peak Meters (x=786..948, y=119..340)
        const float riderGainNow = activeRiderDisplayGainDb();
        const float outTrimNow   = cachedParams[dsp::vocalRider::outputDbIndex];

        for (int j = 0; j < 2; ++j)
        {
            const float lx = (j == 0) ? 817.0f : 874.0f;
            const float gDb = std::clamp (j == 0 ? riderGainNow : outTrimNow, -12.0f, 12.0f);
            const juce::Colour col = (j == 0) ? cyanCol : violetCol;
            const float cx = bg.px (lx);
            const float yZero = bg.py (234.0f);
            const float yVal = bg.py (234.0f - 5.16f * gDb);

            g.setColour (colour::text);
            g.setFont (font (std::clamp (12.4f * bg.s, 8.5f, 15.0f), Weight::semibold));
            g.drawText (j == 0 ? "Rider" : "Output",
                        bg.rect (lx - 26.0f, 130.0f, 52.0f, 18.0f), juce::Justification::centred, false);

            // Track recess
            const auto track = bg.rectF (lx - 4.0f, 165.0f, 8.0f, 138.0f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (track, std::clamp (4.0f * bg.s, 2.0f, 6.0f));
            g.setColour (hairCol);
            g.drawRoundedRectangle (track.reduced (0.5f), std::clamp (4.0f * bg.s, 2.0f, 6.0f), 1.0f);

            // Side scale ticks every 2 dB
            for (int k = -12; k <= 12; k += 2)
            {
                const float yy = bg.py (234.0f - static_cast<float> (k) * 5.16f);
                g.setColour (k == 0 ? colour::text : strokeCol);
                g.drawLine (bg.px (lx - 14.0f), yy, bg.px (lx - 8.0f), yy, std::max (0.9f, 1.15f * bg.s));
                g.drawLine (bg.px (lx + 8.0f), yy, bg.px (lx + 14.0f), yy, std::max (0.9f, 1.15f * bg.s));
            }

            // Illuminated fill bar from 0 dB center to fader value
            g.setColour (col);
            g.drawLine (cx, yZero, cx, yVal, std::max (2.0f, 3.2f * bg.s));

            // Metallic fader cap (100% token gradient)
            const auto capShadow = juce::Rectangle<float> (cx - 15.0f * bg.sx, yVal - 11.0f * bg.sy, 30.0f * bg.sx, 24.0f * bg.sy);
            g.setColour (colour::canvas.withAlpha (0.85f));
            g.fillRoundedRectangle (capShadow, std::clamp (4.0f * bg.s, 2.0f, 6.0f));

            const auto cap = juce::Rectangle<float> (cx - 14.0f * bg.sx, yVal - 12.0f * bg.sy, 28.0f * bg.sx, 23.0f * bg.sy);
            juce::ColourGradient metalGrad (colour::textDim.interpolatedWith (colour::control, 0.35f), cap.getX(), cap.getY(),
                                            colour::textDim.interpolatedWith (colour::canvas, 0.35f), cap.getX(), cap.getBottom(), false);
            metalGrad.addColour (0.22, colour::text.interpolatedWith (colour::controlHover, 0.15f));
            metalGrad.addColour (0.55, colour::textDim.interpolatedWith (colour::control, 0.55f));
            metalGrad.addColour (0.82, colour::text.interpolatedWith (colour::controlHover, 0.22f));
            g.setGradientFill (metalGrad);
            g.fillRoundedRectangle (cap, std::clamp (3.0f * bg.s, 2.0f, 5.0f));
            g.setColour (colour::canvas);
            g.drawRoundedRectangle (cap.reduced (0.5f), std::clamp (3.0f * bg.s, 2.0f, 5.0f), 1.0f);

            const auto groove = juce::Rectangle<float> (cx - 13.0f * bg.sx, yVal - 2.5f * bg.sy, 26.0f * bg.sx, 5.0f * bg.sy);
            g.setColour (colour::canvas);
            g.fillRect (groove);
            g.setColour (col);
            g.drawLine (cx - 11.0f * bg.sx, yVal, cx + 11.0f * bg.sx, yVal, std::max (1.4f, 1.9f * bg.s));

            // Numeric readout below fader
            g.setColour (readableValueColour (col));
            g.setFont (monoFont (std::clamp (12.6f * bg.s, 8.5f, 15.0f)));
            g.drawText (formatDbSigned (gDb, false),
                        j == 0 ? riderReadoutRect : outputReadoutRect,
                        juce::Justification::centred, false);
        }

        // Center fader scale labels (+12, +6, 0, -6, -12)
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (9.8f * bg.s, 7.5f, 12.5f), Weight::semibold));
        for (int k : { 12, 6, 0, -6, -12 })
        {
            const float yy = bg.py (234.0f - static_cast<float> (k) * 5.16f);
            const juce::String lbl = (k > 0 ? "+" : "") + juce::String (k);
            g.drawText (lbl, juce::Rectangle<int> (juce::roundToInt (bg.px (833.0f)),
                                                   juce::roundToInt (yy - 7.0f * bg.s),
                                                   std::max (16, juce::roundToInt (25.0f * bg.sx)),
                                                   std::max (10, juce::roundToInt (14.0f * bg.s))),
                        juce::Justification::centred, false);
        }

        // Segmented IN / OUT peak meters (100% tokenized gradient)
        float inPeakDb = activeTel.vocalPeakDb;
        float outPeakDb = activeTel.outputPeakDb;
        if (showOfflineData && ! hasInjectedPreview && ! studio.player().isPlaying())
        {
            // When stopped in offline preview, reflect the analyzed frame at cursor honestly
            const auto it = std::lower_bound (analysis.frames.begin(), analysis.frames.end(), shownSec,
                                              [] (const dsp::vocalRider::Frame& f, double t) { return f.timeSec < t; });
            if (it != analysis.frames.end())
            {
                inPeakDb = it->vocalDb;
                outPeakDb = it->vocalDb <= -95.0f ? -96.0f : (it->vocalDb + riderGainNow + outTrim);
            }
        }

        for (int j = 0; j < 2; ++j)
        {
            const float lx = (j == 0) ? 912.0f : 931.0f;
            const float pkDb = (j == 0) ? inPeakDb : outPeakDb;
            const float norm = std::clamp (1.0f + pkDb / 60.0f, 0.0f, 1.0f);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (9.2f * bg.s, 7.0f, 11.5f), Weight::semibold));
            g.drawText (j == 0 ? "IN" : "OUT", bg.rect (lx - 10.0f, 131.0f, 20.0f, 16.0f), juce::Justification::centred, false);

            const auto bar = bg.rectF (lx - 5.0f, 160.0f, 10.0f, 142.0f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (bar, std::clamp (2.0f * bg.s, 1.0f, 3.0f));

            const float litH = bar.getHeight() * norm;
            if (litH > 0.5f)
            {
                juce::ColourGradient vuGrad (colour::meterHigh, bar.getX(), bar.getY(),
                                             colour::meterLow, bar.getX(), bar.getBottom(), false);
                vuGrad.addColour (0.28, colour::meterMid);
                vuGrad.addColour (0.55, colour::meterLow);
                g.setGradientFill (vuGrad);
                g.fillRect (bar.getX(), bar.getBottom() - litH, bar.getWidth(), litH);
            }

            // Crisp horizontal segment dividers every 4 logical px
            g.setColour (colour::canvas);
            for (float sy = 164.0f; sy < 302.0f; sy += 4.0f)
                g.drawLine (bar.getX(), bg.py (sy), bar.getRight(), bg.py (sy), std::max (0.8f, 1.0f * bg.sy));
        }

        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (11.4f * bg.s, 8.0f, 14.0f), Weight::semibold));
        g.drawText ("dB", bg.rect (906.0f, 315.0f, 32.0f, 18.0f), juce::Justification::centred, false);

        // 12. Bottom 7-Knob Deck Labels & Group Dividers
        g.setColour (hairCol);
        for (float lx : { 148.0f, 414.0f, 680.0f })
            g.drawLine (bg.px (lx), bg.py (365.0f), bg.px (lx), bg.py (439.0f), 1.0f);

        g.setColour (colour::text);
        g.setFont (font (std::clamp (13.0f * bg.s, 9.0f, 16.0f), Weight::semibold));
        for (int i = 0; i < numKnobs; ++i)
        {
            g.drawText (kKnobLabels[static_cast<size_t> (i)],
                        bg.rect (kKnobCentersX[static_cast<size_t> (i)] - 60.0f, 353.0f, 120.0f, 18.0f),
                        juce::Justification::centred, true);
        }

        // 13. Clean v5.1 Footer Metadata Row (covers PluginChrome's middle/right text cleanly between Controls and Zoom)
        const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * bg.sy));
        const int footY = getHeight() - footH - std::max (2, juce::roundToInt (6.0f * bg.sy));
        const int coverLeft = juce::roundToInt (bg.px (152.0f));
        const int coverRight = juce::roundToInt (bg.px (862.0f));
        if (coverRight > coverLeft)
        {
            g.setColour (colour::panel);
            g.fillRect (coverLeft, footY, coverRight - coverLeft, footH);

            // Top divider line above footer
            g.setColour (hairCol);
            g.drawLine (bg.px (12.0f), static_cast<float> (footY - 2), bg.px (948.0f), static_cast<float> (footY - 2), 1.0f);

            // Vertical separators
            const float sepTop = static_cast<float> (footY) + static_cast<float> (footH) * 0.25f;
            const float sepBot = static_cast<float> (footY) + static_cast<float> (footH) * 0.75f;
            g.drawLine (bg.px (153.0f), sepTop, bg.px (153.0f), sepBot, 1.0f);
            g.drawLine (bg.px (208.0f), sepTop, bg.px (208.0f), sepBot, 1.0f);
            g.drawLine (bg.px (844.0f), sepTop, bg.px (844.0f), sepBot, 1.0f);

            // Actual channel tag with waveform icon
            const float icSz = std::clamp (15.0f * bg.s, 10.0f, 18.0f);
            const float icX = bg.px (218.0f);
            const float icY = static_cast<float> (footY) + (static_cast<float> (footH) - icSz) * 0.5f;
            tabler::draw (g, tabler::Icon::waveform, { icX, icY, icSz, icSz }, colour::accent, 1.75f);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (12.2f * bg.s, 8.5f, 14.5f), Weight::medium));
            const int chTextX = juce::roundToInt (icX + icSz + 6.0f * bg.s);
            const int chTextW = std::max (20, juce::roundToInt (bg.px (406.0f)) - chTextX);
            g.drawText (channelLabelText(), juce::Rectangle<int> (chTextX, footY, chTextW, footH),
                        juce::Justification::centredLeft, true);
        }
    }
}
