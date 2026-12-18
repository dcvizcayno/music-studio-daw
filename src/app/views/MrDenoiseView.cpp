#include "MrDenoiseView.h"

#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"

#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr float kSpecMinFreq = 50.0f;
        constexpr float kSpecMaxFreq = 20000.0f;
        constexpr float kSpecMinDb   = -100.0f;
        constexpr float kMeterMinDb  = -60.0f;
        constexpr float kHannFftRef  = 326.0f; // sqrt-Hann coherent full-scale sine FFT magnitude (~N/pi)

        [[nodiscard]] juce::Colour roseColour() noexcept
        {
            return colour::record;
        }

        [[nodiscard]] juce::Colour tealColour() noexcept
        {
            return colour::success;
        }

        [[nodiscard]] juce::Colour onFillColour (juce::Colour fill) noexcept
        {
            const bool dark = currentLook().dark;
            if (fill == colour::accent)
                return colour::onAccent;
            return fill.getPerceivedBrightness() > 0.50f
                ? (dark ? colour::canvas : colour::text)
                : (dark ? colour::text : colour::onAccent);
        }

        [[nodiscard]] juce::Colour readableToneColour (juce::Colour c) noexcept
        {
            return c.interpolatedWith (colour::text, currentLook().dark ? 0.18f : 0.42f);
        }

        [[nodiscard]] juce::Colour cardHairline() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.19f);
        }

        [[nodiscard]] juce::Colour controlStroke() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.27f);
        }

        [[nodiscard]] juce::Colour gridLineColour() noexcept
        {
            return colour::canvas.interpolatedWith (colour::text, currentLook().dark ? 0.125f : 0.14f);
        }

        [[nodiscard]] juce::Colour activeAccent (bool isBypassed) noexcept
        {
            return isBypassed ? colour::textDim : colour::accent;
        }

        [[nodiscard]] juce::Colour dialColourForParam (int paramIndex, bool isBypassed) noexcept
        {
            if (isBypassed)
                return colour::textDim;
            if (paramIndex == dsp::mrDenoise::reductionDbIndex || paramIndex == dsp::mrDenoise::deHissDbIndex)
                return roseColour();
            if (paramIndex == dsp::mrDenoise::outputDbIndex || paramIndex == dsp::mrDenoise::airDbIndex)
                return tealColour();
            return colour::accent;
        }

        [[nodiscard]] float paramNorm (int paramIndex, float value) noexcept
        {
            const auto& sp = dsp::mrDenoise::specs()[static_cast<size_t> (paramIndex)];
            const float clamped = std::clamp (value, sp.min, sp.max);
            if (sp.logarithmic && sp.min > 0.0f && sp.max > sp.min)
                return std::clamp (std::log (clamped / sp.min) / std::log (sp.max / sp.min), 0.0f, 1.0f);
            return std::clamp ((clamped - sp.min) / std::max (1.0e-6f, sp.max - sp.min), 0.0f, 1.0f);
        }

        [[nodiscard]] float normToParam (int paramIndex, float norm) noexcept
        {
            const auto& sp = dsp::mrDenoise::specs()[static_cast<size_t> (paramIndex)];
            const float u = std::clamp (norm, 0.0f, 1.0f);
            if (sp.logarithmic && sp.min > 0.0f && sp.max > sp.min)
                return std::clamp (sp.min * std::pow (sp.max / sp.min, u), sp.min, sp.max);
            return std::clamp (sp.min + (sp.max - sp.min) * u, sp.min, sp.max);
        }

        [[nodiscard]] float paramStep (int paramIndex, bool fine) noexcept
        {
            float base = 0.5f;
            switch (paramIndex)
            {
                case dsp::mrDenoise::smoothingIndex:  base = 0.01f; break;
                case dsp::mrDenoise::hissCutoffIndex:
                case dsp::mrDenoise::highCutHzIndex:  base = 100.0f; break;
                case dsp::mrDenoise::warmthIndex:
                case dsp::mrDenoise::colourIndex:     base = 1.0f; break;
                default:                              base = 0.5f; break;
            }
            return fine ? (base * 0.1f) : base;
        }

        void drawPaneCard (juce::Graphics& g, juce::Rectangle<float> r, float s)
        {
            const float rad = std::clamp (10.0f * s, 5.0f, 14.0f);
            const bool dark = currentLook().dark;
            const auto topC = colour::panel.interpolatedWith (colour::text, dark ? 0.045f : 0.015f);
            const auto botC = colour::panel.interpolatedWith (colour::canvas, 0.12f);
            juce::ColourGradient grad (topC, r.getX(), r.getY(), botC, r.getX(), r.getBottom(), false);
            g.setGradientFill (grad);
            g.fillRoundedRectangle (r, rad);
            g.setColour (cardHairline());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.0f);
        }

        void drawHeartbeatIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            juce::Path p;
            const float x = box.getX(), y = box.getY(), w = box.getWidth(), h = box.getHeight();
            p.startNewSubPath (x + w * 0.04f, y + h * 0.50f);
            p.lineTo (x + w * 0.25f, y + h * 0.50f);
            p.lineTo (x + w * 0.34f, y + h * 0.18f);
            p.lineTo (x + w * 0.50f, y + h * 0.84f);
            p.lineTo (x + w * 0.62f, y + h * 0.34f);
            p.lineTo (x + w * 0.72f, y + h * 0.50f);
            p.lineTo (x + w * 0.96f, y + h * 0.50f);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawInfoIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const auto c = box.reduced (strokeW * 0.7f);
            g.setColour (col);
            g.drawEllipse (c, strokeW);
            const float cx = c.getCentreX();
            const float topY = c.getY() + c.getHeight() * 0.28f;
            const float midY = c.getY() + c.getHeight() * 0.46f;
            const float botY = c.getY() + c.getHeight() * 0.74f;
            g.fillEllipse (cx - strokeW * 0.6f, topY - strokeW * 0.6f, strokeW * 1.2f, strokeW * 1.2f);
            g.drawLine (cx, midY, cx, botY, strokeW);
        }

        void drawSaveIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const auto r = box.reduced (strokeW * 0.6f);
            const float x = r.getX(), y = r.getY(), w = r.getWidth(), h = r.getHeight();
            juce::Path outer;
            outer.startNewSubPath (x + w * 0.08f, y);
            outer.lineTo (x + w * 0.75f, y);
            outer.lineTo (x + w, y + h * 0.25f);
            outer.lineTo (x + w, y + h);
            outer.lineTo (x, y + h);
            outer.lineTo (x, y + h * 0.08f);
            outer.closeSubPath();
            g.setColour (col);
            g.strokePath (outer, juce::PathStrokeType (strokeW, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
            g.drawRect (juce::Rectangle<float> (x + w * 0.22f, y, w * 0.44f, h * 0.34f), strokeW * 0.85f);
            g.drawRect (juce::Rectangle<float> (x + w * 0.20f, y + h * 0.56f, w * 0.60f, h * 0.44f), strokeW * 0.85f);
        }

        [[nodiscard]] float magToPlotDb (float m) noexcept
        {
            const float scaled = m / kHannFftRef;
            return scaled > 1.0e-6f ? std::clamp (20.0f * std::log10 (scaled), kSpecMinDb, 0.0f) : kSpecMinDb;
        }
    }

    // =========================================================================
    // PillBtn: token-driven rounded button/pill/flat action/legend item
    // =========================================================================
    struct MrDenoiseView::PillBtn final : public juce::Button
    {
        enum class Style { pill, flat, legend, stopLabel };
        enum class Tone  { accent, rose, teal, neutral };
        enum class IconKind { none, heartbeat, info, save };

        PillBtn (const juce::String& text, Style st, Tone tn = Tone::accent, IconKind ic = IconKind::none)
            : juce::Button (text), style (st), tone (tn), iconKind (ic)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (text);
        }

        void setTone (Tone t) { if (tone != t) { tone = t; repaint(); } }
        void setActive (bool a) { if (active != a) { active = a; repaint(); } }
        void setBypassed (bool b) { if (dimmed != b) { dimmed = b; repaint(); } }
        void setDashedLegend (bool d) { dashedLegend = d; repaint(); }
        void setCustomFontScale (float f) { fontScale = f; }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const float alpha = (isEnabled() ? 1.0f : 0.42f) * (dimmed ? 0.50f : 1.0f);
            const float fs = std::clamp (r.getHeight() * fontScale, 8.5f, 16.0f);

            auto resolvedToneColour = [&] () -> juce::Colour
            {
                switch (tone)
                {
                    case Tone::rose:    return roseColour();
                    case Tone::teal:    return tealColour();
                    case Tone::neutral: return colour::text;
                    case Tone::accent:
                    default:            return colour::accent;
                }
            };

            if (style == Style::legend)
            {
                const juce::Colour lineCol = active
                    ? (tone == Tone::rose ? roseColour() : (tone == Tone::neutral ? colour::text : colour::textDim))
                    : controlStroke();
                const float cy = r.getCentreY();
                const float lx1 = r.getX() + 2.0f;
                const float lx2 = lx1 + std::min (20.0f, r.getHeight() * 0.72f);
                g.setColour (lineCol.withMultipliedAlpha (alpha));
                if (dashedLegend)
                {
                    const float dashes[2] = { 4.0f, 3.0f };
                    g.drawDashedLine ({ lx1, cy, lx2, cy }, dashes, 2, 2.0f);
                }
                else
                {
                    g.drawLine (lx1, cy, lx2, cy, 2.2f);
                }
                g.setFont (font (std::clamp (r.getHeight() * 0.46f, 8.5f, 14.0f), Weight::semibold));
                g.drawFittedText (getButtonText(),
                                  juce::Rectangle<int> (juce::roundToInt (lx2 + 5.0f), 0,
                                                        std::max (10, getWidth() - juce::roundToInt (lx2 + 5.0f)), getHeight()),
                                  juce::Justification::centredLeft, 1, 0.75f);
                if (hasKeyboardFocus (false))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.5f);
                }
                return;
            }

            if (style == Style::stopLabel)
            {
                const auto fg = active ? colour::text : colour::textDim;
                g.setColour (fg.withMultipliedAlpha (alpha));
                g.setFont (font (std::clamp (r.getHeight() * 0.62f, 8.0f, 14.0f), active ? Weight::semibold : Weight::medium));
                g.drawFittedText (getButtonText(), getLocalBounds(), juce::Justification::centred, 1, 0.75f);
                if (hasKeyboardFocus (false))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.4f);
                }
                return;
            }

            if (style == Style::flat)
            {
                if (highlighted || down)
                {
                    g.setColour ((down ? colour::controlDown : colour::controlHover).withMultipliedAlpha (alpha));
                    g.fillRoundedRectangle (r.reduced (0.5f), 6.0f);
                }
                if (hasKeyboardFocus (false))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.5f);
                }
                const auto fg = (isEnabled() ? colour::text : colour::textFaint).withMultipliedAlpha (dimmed ? 0.50f : 1.0f);
                auto content = r.reduced (4.0f, 1.0f);
                if (iconKind != IconKind::none)
                {
                    const float icSz = std::clamp (r.getHeight() * 0.52f, 10.0f, 16.0f);
                    auto icBox = content.removeFromLeft (icSz).withSizeKeepingCentre (icSz, icSz);
                    const auto icCol = (isEnabled() ? colour::textDim : colour::textFaint).withMultipliedAlpha (dimmed ? 0.50f : 1.0f);
                    if (iconKind == IconKind::info)      drawInfoIcon (g, icBox, icCol, 1.55f);
                    else if (iconKind == IconKind::save) drawSaveIcon (g, icBox, icCol, 1.45f);
                    content.removeFromLeft (4.0f);
                }
                g.setColour (fg);
                g.setFont (font (std::clamp (r.getHeight() * 0.44f, 8.5f, 14.0f), Weight::semibold));
                g.drawFittedText (getButtonText(), content.toNearestInt(),
                                  iconKind != IconKind::none ? juce::Justification::centredLeft : juce::Justification::centred,
                                  1, 0.75f);
                return;
            }

            // Style::pill
            const float rad = std::clamp (r.getHeight() * 0.22f, 4.0f, 7.0f);
            const auto fillCol = resolvedToneColour();
            const auto bg = active
                ? (down ? fillCol.darker (0.12f) : highlighted ? fillCol.brighter (0.06f) : fillCol)
                : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
            g.setColour (bg.withMultipliedAlpha (alpha));
            g.fillRoundedRectangle (r.reduced (0.5f), rad);

            const auto borderCol = hasKeyboardFocus (false)
                ? colour::accent
                : (active ? fillCol : controlStroke());
            g.setColour (borderCol.withMultipliedAlpha (alpha));
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const auto fg = (active ? onFillColour (fillCol) : colour::text).withMultipliedAlpha (alpha);
            auto inner = r.reduced (std::max (4.0f, r.getHeight() * 0.16f), 2.0f);
            if (iconKind == IconKind::heartbeat)
            {
                const float icSz = std::clamp (r.getHeight() * 0.44f, 10.0f, 18.0f);
                const float textW = juce::GlyphArrangement::getStringWidth (font (fs, Weight::semibold), getButtonText());
                const float totalW = std::min (inner.getWidth(), icSz + 6.0f + textW);
                const float startX = inner.getCentreX() - totalW * 0.5f;
                const auto icBox = juce::Rectangle<float> (startX, inner.getCentreY() - icSz * 0.5f, icSz, icSz);
                drawHeartbeatIcon (g, icBox, active ? fg : tealColour().withMultipliedAlpha (alpha), 1.8f);
                g.setColour (fg);
                g.setFont (font (fs, Weight::semibold));
                g.drawFittedText (getButtonText(),
                                  juce::Rectangle<int> (juce::roundToInt (icBox.getRight() + 5.0f),
                                                        inner.toNearestInt().getY(),
                                                        std::max (12, juce::roundToInt (inner.getRight() - (icBox.getRight() + 5.0f))),
                                                        inner.toNearestInt().getHeight()),
                                  juce::Justification::centredLeft, 1, 0.72f);
                return;
            }

            g.setColour (fg);
            g.setFont (font (fs, Weight::semibold));
            g.drawFittedText (getButtonText(), inner.toNearestInt(), juce::Justification::centred, 1, 0.72f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        Style style;
        Tone tone;
        IconKind iconKind;
        bool active = false;
        bool dimmed = false;
        bool dashedLegend = false;
        float fontScale = 0.48f;
    };

    // =========================================================================
    // DialWidget: metallic v5.1 rotary dial with label + editable value pill
    // =========================================================================
    struct MrDenoiseView::DialWidget final : public juce::Component, public juce::SettableTooltipClient
    {
        DialWidget (MrDenoiseView& o, int pIdx, const juce::String& lbl)
            : owner (o), paramIndex (pIdx), label (lbl)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            setTitle (lbl);
        }

        [[nodiscard]] juce::Rectangle<int> readoutBoundsInOwner() const
        {
            const auto local = getLocalBounds();
            const int rh = std::max (14, juce::roundToInt (local.getHeight() * 0.22f));
            const auto rLocal = juce::Rectangle<int> (local.getX() + 4, local.getBottom() - rh, std::max (20, local.getWidth() - 8), rh);
            return rLocal.translated (getX(), getY());
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float w = b.getWidth();
            const float h = b.getHeight();
            const float s = std::clamp (h / 92.0f, 0.45f, 2.2f);
            const float dimAlpha = owner.bypassed ? 0.45f : 1.0f;
            const bool dark = currentLook().dark;
            const float val = owner.cachedParams[static_cast<size_t> (paramIndex)];
            const auto& sp = dsp::mrDenoise::specs()[static_cast<size_t> (paramIndex)];
            const bool bipolar = (sp.min < 0.0f && sp.max > 0.0f);
            const juce::Colour accentCol = dialColourForParam (paramIndex, owner.bypassed);

            // 1. Top title label
            const float labelH = std::max (11.0f, 16.0f * s);
            g.setColour (colour::text.withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::clamp (12.8f * s, 8.0f, 18.0f), Weight::semibold));
            g.drawFittedText (label, juce::Rectangle<int> (0, 0, getWidth(), juce::roundToInt (labelH)),
                              juce::Justification::centred, 1, 0.72f);

            // 2. Dial circle geometry
            const float readoutH = std::max (13.0f, 18.0f * s);
            const float dialAreaTop = labelH + 2.0f * s;
            const float dialAreaBot = h - readoutH - 2.0f * s;
            const float cx = w * 0.5f;
            const float cy = (dialAreaTop + dialAreaBot) * 0.5f;
            const float r = std::max (9.0f, std::min (w * 0.36f, (dialAreaBot - dialAreaTop) * 0.41f));

            const float startDeg = -139.0f;
            const float endDeg   =  139.0f;
            const float startRad = startDeg * (std::numbers::pi_v<float> / 180.0f);
            const float endRad   = endDeg   * (std::numbers::pi_v<float> / 180.0f);
            const float norm     = paramNorm (paramIndex, val);
            const float curRad   = startRad + (endRad - startRad) * norm;
            const float zeroRad  = bipolar ? 0.0f : startRad;

            // Shadow + base ring
            g.setColour (colour::canvas.withAlpha (0.42f * dimAlpha));
            g.fillEllipse (cx - (r + 3.0f * s), cy - (r + 1.0f * s) + 3.5f * s, (r + 3.0f * s) * 2.0f, (r + 3.0f * s) * 2.0f);
            g.setColour (colour::canvas.withMultipliedAlpha (dimAlpha));
            g.fillEllipse (cx - (r + 1.5f * s), cy - (r + 1.5f * s), (r + 1.5f * s) * 2.0f, (r + 1.5f * s) * 2.0f);

            // 20 outer tick marks
            const int ticks = 20;
            for (int j = 0; j <= ticks; ++j)
            {
                const bool major = (j % 5 == 0);
                if (! major && s < 0.68f && (j % 2 != 0))
                    continue;
                const float rad = startRad + (endRad - startRad) * (static_cast<float> (j) / static_cast<float> (ticks));
                const float sn = std::sin (rad), cs = std::cos (rad);
                const float r1 = r + 2.8f * s;
                const float r2 = r + (major ? 5.8f : 4.8f) * s;
                g.setColour ((major ? colour::textDim : controlStroke()).withMultipliedAlpha (dimAlpha));
                g.drawLine (cx + r1 * sn, cy - r1 * cs, cx + r2 * sn, cy - r2 * cs, major ? std::max (1.0f, 1.5f * s) : std::max (0.8f, 1.0f * s));
            }

            // Track arc
            juce::Path trackArc;
            trackArc.addCentredArc (cx, cy, r, r, 0.0f, startRad, endRad, true);
            g.setColour (controlStroke().withMultipliedAlpha (dimAlpha));
            g.strokePath (trackArc, juce::PathStrokeType (std::max (2.0f, 3.1f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // Active arc + subtle glow
            if (std::abs (curRad - zeroRad) > 0.015f)
            {
                const float a0 = std::min (zeroRad, curRad);
                const float a1 = std::max (zeroRad, curRad);
                juce::Path glowArc;
                glowArc.addCentredArc (cx, cy, r, r, 0.0f, a0, a1, true);
                g.setColour (accentCol.withAlpha (0.14f * dimAlpha));
                g.strokePath (glowArc, juce::PathStrokeType (std::max (5.0f, 9.0f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setColour (accentCol.withMultipliedAlpha (dimAlpha));
                g.strokePath (glowArc, juce::PathStrokeType (std::max (2.2f, 3.6f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Outer metallic bevel + recessed face
            const float rOuter = std::max (4.0f, r - 2.8f * s);
            const auto bevelTop = colour::controlHover.interpolatedWith (colour::text, dark ? 0.30f : 0.20f);
            const auto bevelBot = colour::canvas;
            juce::ColourGradient bevelGrad (bevelTop, cx, cy - rOuter, bevelBot, cx, cy + rOuter, false);
            g.setGradientFill (bevelGrad);
            g.fillEllipse (cx - rOuter, cy - rOuter, rOuter * 2.0f, rOuter * 2.0f);

            const float rFace = std::max (3.0f, r - 6.5f * s);
            const auto faceHi = colour::controlHover.interpolatedWith (colour::text, dark ? 0.14f : 0.10f);
            const auto faceLo = colour::control.interpolatedWith (colour::canvas, 0.45f);
            juce::ColourGradient faceGrad (faceHi, cx - rFace * 0.2f, cy - rFace * 0.45f, faceLo, cx + rFace, cy + rFace, true);
            g.setGradientFill (faceGrad);
            g.fillEllipse (cx - rFace, cy - rFace, rFace * 2.0f, rFace * 2.0f);
            g.setColour (cardHairline().withMultipliedAlpha (dimAlpha));
            g.drawEllipse (cx - rFace, cy - rFace, rFace * 2.0f, rFace * 2.0f, 0.9f);

            // Pointer line + colored tip dot
            const float sn = std::sin (curRad), cs = std::cos (curRad);
            const float p1 = std::max (2.0f, rFace * 0.42f);
            const float p2 = std::max (3.0f, r - 3.6f * s);
            g.setColour (colour::text.withMultipliedAlpha (dimAlpha));
            g.drawLine (cx + p1 * sn, cy - p1 * cs, cx + p2 * sn, cy - p2 * cs, std::max (1.6f, 2.5f * s));
            const float dotR = std::max (1.8f, 2.9f * s);
            const float dotX = cx + r * sn;
            const float dotY = cy - r * cs;
            g.setColour (accentCol.withMultipliedAlpha (dimAlpha));
            g.fillEllipse (dotX - dotR, dotY - dotR, dotR * 2.0f, dotR * 2.0f);
            g.setColour (colour::canvas.withMultipliedAlpha (dimAlpha));
            g.drawEllipse (dotX - dotR, dotY - dotR, dotR * 2.0f, dotR * 2.0f, 1.0f);

            // Hover / focus ring
            if (hasKeyboardFocus (false) || hovered)
            {
                g.setColour ((hasKeyboardFocus (false) ? colour::accent : accentCol.withAlpha (0.55f)).withMultipliedAlpha (dimAlpha));
                g.drawEllipse (cx - (r + 5.0f * s), cy - (r + 5.0f * s), (r + 5.0f * s) * 2.0f, (r + 5.0f * s) * 2.0f,
                               hasKeyboardFocus (false) ? 1.8f : 1.1f);
            }

            // 3. Bottom editable numerical readout
            const auto rArea = juce::Rectangle<int> (2, getHeight() - juce::roundToInt (readoutH),
                                                     std::max (12, getWidth() - 4), juce::roundToInt (readoutH));
            if (hoverReadout)
            {
                g.setColour (colour::controlHover.withAlpha (0.65f));
                g.fillRoundedRectangle (rArea.toFloat().reduced (4.0f, 0.5f), 4.0f);
            }
            g.setColour (readableToneColour (accentCol).withMultipliedAlpha (dimAlpha));
            g.setFont (monoFont (std::clamp (13.0f * s, 8.5f, 17.5f)));
            g.drawFittedText (MrDenoiseView::formatParamValue (paramIndex, val), rArea, juce::Justification::centred, 1, 0.72f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered = false; hoverReadout = false; repaint(); }
        void mouseMove (const juce::MouseEvent& e) override
        {
            const bool onVal = e.y >= getHeight() - std::max (14, juce::roundToInt (getHeight() * 0.22f));
            if (onVal != hoverReadout)
            {
                hoverReadout = onVal;
                setMouseCursor (onVal ? juce::MouseCursor::IBeamCursor : juce::MouseCursor::UpDownResizeCursor);
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                if (owner.chrome != nullptr)
                    owner.chrome->showZoomMenu (e.getScreenPosition());
                return;
            }
            if (! e.mods.isLeftButtonDown())
                return;
            grabKeyboardFocus();
            const bool onVal = e.y >= getHeight() - std::max (14, juce::roundToInt (getHeight() * 0.22f));
            if (onVal)
            {
                owner.openInlineEditor (paramIndex, readoutBoundsInOwner());
                return;
            }
            dragStartY = e.position.y;
            dragStartNorm = paramNorm (paramIndex, owner.cachedParams[static_cast<size_t> (paramIndex)]);
            dragActive = false;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown())
                return;
            const float dy = dragStartY - e.position.y;
            if (! dragActive && std::abs (dy) < 2.0f)
                return;
            if (! dragActive)
            {
                dragActive = true;
                owner.beginParamGesture (paramIndex);
            }
            const float s = std::max (0.5f, owner.currentScale());
            const float denom = (e.mods.isShiftDown() ? 900.0f : 155.0f) * s;
            const float nextNorm = std::clamp (dragStartNorm + dy / denom, 0.0f, 1.0f);
            owner.updateParamDuringGesture (paramIndex, normToParam (paramIndex, nextNorm));
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragActive)
            {
                dragActive = false;
                owner.endParamGesture (paramIndex);
            }
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (e.y >= getHeight() - std::max (14, juce::roundToInt (getHeight() * 0.22f)))
            {
                owner.openInlineEditor (paramIndex, readoutBoundsInOwner());
                return;
            }
            const auto& sp = dsp::mrDenoise::specs()[static_cast<size_t> (paramIndex)];
            owner.setParamSingleCheckpoint (paramIndex, sp.defaultValue);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (! hasKeyboardFocus (false) || std::abs (wheel.deltaY) < 1.0e-4f)
                return;
            const float step = paramStep (paramIndex, e.mods.isShiftDown());
            const float cur = owner.cachedParams[static_cast<size_t> (paramIndex)];
            const float next = cur + (wheel.deltaY > 0.0f ? step : -step);
            owner.setParamSingleCheckpoint (paramIndex, next);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const auto& sp = dsp::mrDenoise::specs()[static_cast<size_t> (paramIndex)];
            const float cur = owner.cachedParams[static_cast<size_t> (paramIndex)];
            const float step = paramStep (paramIndex, k.getModifiers().isShiftDown());
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.openInlineEditor (paramIndex, readoutBoundsInOwner());
                return true;
            }
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)   { owner.setParamSingleCheckpoint (paramIndex, cur + step); return true; }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)  { owner.setParamSingleCheckpoint (paramIndex, cur - step); return true; }
            if (k == juce::KeyPress::pageUpKey)                                { owner.setParamSingleCheckpoint (paramIndex, cur + step * 10.0f); return true; }
            if (k == juce::KeyPress::pageDownKey)                              { owner.setParamSingleCheckpoint (paramIndex, cur - step * 10.0f); return true; }
            if (k == juce::KeyPress::homeKey)                                  { owner.setParamSingleCheckpoint (paramIndex, sp.min); return true; }
            if (k == juce::KeyPress::endKey)                                   { owner.setParamSingleCheckpoint (paramIndex, sp.max); return true; }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrDenoiseView& owner;
        int paramIndex;
        juce::String label;
        bool hovered = false;
        bool hoverReadout = false;
        bool dragActive = false;
        float dragStartY = 0.0f;
        float dragStartNorm = 0.0f;
    };

    // =========================================================================
    // StrengthSlider: Quick continuous slider linked to reductionDb (0..24 dB)
    // =========================================================================
    struct MrDenoiseView::StrengthSlider final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit StrengthSlider (MrDenoiseView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Denoising strength");
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float pad = std::max (8.0f, b.getHeight() * 0.45f);
            const float x0 = b.getX() + pad;
            const float x1 = b.getRight() - pad;
            const float cy = b.getCentreY();
            const float s = std::max (0.5f, owner.currentScale());
            const float dimAlpha = owner.bypassed ? 0.45f : 1.0f;
            const float redDb = std::clamp (owner.cachedParams[dsp::mrDenoise::reductionDbIndex], 0.0f, 24.0f);
            const float frac = redDb / 24.0f;
            const float thumbX = x0 + (x1 - x0) * frac;
            const auto rose = owner.bypassed ? colour::textDim : roseColour();

            // Track background
            const float trackH = std::max (4.0f, 7.0f * s);
            g.setColour (colour::canvas.withMultipliedAlpha (dimAlpha));
            g.fillRoundedRectangle (x0, cy - trackH * 0.5f, x1 - x0, trackH, trackH * 0.5f);

            // Active fill
            const float fillH = std::max (2.5f, 4.2f * s);
            if (thumbX > x0 + 0.5f)
            {
                g.setColour (rose.withMultipliedAlpha (dimAlpha));
                g.fillRoundedRectangle (x0, cy - fillH * 0.5f, thumbX - x0, fillH, fillH * 0.5f);
            }

            // 5 stop markers (Off, Light, Regular, Strong, Max)
            const float dotR = std::max (1.8f, 2.9f * s);
            for (int j = 0; j < 5; ++j)
            {
                const float sx = x0 + (x1 - x0) * (static_cast<float> (j) * 0.25f);
                const bool reached = (static_cast<float> (j) * 6.0f <= redDb + 0.05f);
                g.setColour ((reached ? rose : colour::textDim).withMultipliedAlpha (dimAlpha));
                g.fillEllipse (sx - dotR, cy - dotR, dotR * 2.0f, dotR * 2.0f);
            }

            // Thumb
            const float thumbR = std::max (5.0f, 9.0f * s);
            g.setColour (rose.withMultipliedAlpha (dimAlpha));
            g.fillEllipse (thumbX - thumbR, cy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
            g.setColour (colour::canvas.withMultipliedAlpha (dimAlpha));
            g.drawEllipse (thumbX - thumbR, cy - thumbR, thumbR * 2.0f, thumbR * 2.0f, std::max (1.0f, 1.6f * s));
            const float innerR = std::max (2.0f, 3.2f * s);
            g.fillEllipse (thumbX - innerR, cy - innerR, innerR * 2.0f, innerR * 2.0f);

            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (b.reduced (0.5f), 6.0f, 1.6f);
            }
        }

        [[nodiscard]] float xToDb (float px) const noexcept
        {
            const float pad = std::max (8.0f, static_cast<float> (getHeight()) * 0.45f);
            const float x0 = pad;
            const float x1 = static_cast<float> (getWidth()) - pad;
            const float u = std::clamp ((px - x0) / std::max (1.0f, x1 - x0), 0.0f, 1.0f);
            return std::round (u * 240.0f) * 0.1f;
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                if (owner.chrome != nullptr)
                    owner.chrome->showZoomMenu (e.getScreenPosition());
                return;
            }
            if (! e.mods.isLeftButtonDown())
                return;
            grabKeyboardFocus();
            dragging = true;
            owner.beginStrengthDrag();
            owner.updateStrengthDrag (xToDb (e.position.x));
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            owner.updateStrengthDrag (xToDb (e.position.x));
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging)
            {
                dragging = false;
                owner.endStrengthDrag();
            }
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            owner.setParamSingleCheckpoint (dsp::mrDenoise::reductionDbIndex, 12.0f);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const float cur = owner.cachedParams[dsp::mrDenoise::reductionDbIndex];
            const float step = k.getModifiers().isShiftDown() ? 0.1f : 0.5f;
            if (k == juce::KeyPress::rightKey || k == juce::KeyPress::upKey)   { owner.setParamSingleCheckpoint (0, cur + step); return true; }
            if (k == juce::KeyPress::leftKey || k == juce::KeyPress::downKey)  { owner.setParamSingleCheckpoint (0, cur - step); return true; }
            if (k == juce::KeyPress::homeKey)                                  { owner.setParamSingleCheckpoint (0, 0.0f); return true; }
            if (k == juce::KeyPress::endKey)                                   { owner.setParamSingleCheckpoint (0, 24.0f); return true; }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrDenoiseView& owner;
        bool dragging = false;
    };

    // =========================================================================
    // BiasCurveOverlay: interactive 9-point log-spaced bias curve in Detail mode
    // =========================================================================
    struct MrDenoiseView::BiasCurveOverlay final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit BiasCurveOverlay (MrDenoiseView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Nine-point bias curve");
        }

        [[nodiscard]] float maxUsableFreq() const noexcept
        {
            return static_cast<float> (std::min (20000.0, owner.hostSampleRate() * 0.49));
        }

        [[nodiscard]] float bandX (int j) const noexcept
        {
            const float w = static_cast<float> (getWidth());
            const float left = w * (43.0f / 830.0f);   // maps 108 within 65..895
            const float right = w * (797.0f / 830.0f); // maps 862 within 65..895
            const float f = dsp::mrDenoise::biasAnchorsHz[static_cast<size_t> (j)];
            return MrDenoiseView::freqToPlotX (f, false, kSpecMaxFreq, left, right);
        }

        [[nodiscard]] float dbToY (float db) const noexcept
        {
            const float h = static_cast<float> (getHeight());
            const float midY = h * 0.44f;
            const float halfSpan = h * 0.275f;
            return midY - std::clamp (db, -12.0f, 12.0f) / 12.0f * halfSpan;
        }

        [[nodiscard]] float yToDb (float py) const noexcept
        {
            const float h = static_cast<float> (getHeight());
            const float midY = h * 0.44f;
            const float halfSpan = std::max (6.0f, h * 0.275f);
            const float db = std::clamp ((midY - py) / halfSpan * 12.0f, -12.0f, 12.0f);
            return std::round (db * 2.0f) * 0.5f;
        }

        [[nodiscard]] int hitBand (juce::Point<float> p) const noexcept
        {
            const float nyq = maxUsableFreq();
            int best = -1;
            float bestDist = 28.0f * std::max (0.6f, owner.currentScale());
            for (int j = 0; j < numBiasBands; ++j)
            {
                if (dsp::mrDenoise::biasAnchorsHz[static_cast<size_t> (j)] > nyq)
                    continue;
                const float x = bandX (j);
                const float dx = std::abs (p.x - x);
                if (dx < bestDist)
                {
                    bestDist = dx;
                    best = j;
                }
            }
            return best;
        }

        void paint (juce::Graphics& g) override
        {
            const float s = std::max (0.5f, owner.currentScale());
            const float dimAlpha = owner.bypassed ? 0.45f : 1.0f;
            const float w = static_cast<float> (getWidth());
            const float left = w * (43.0f / 830.0f);
            const float right = w * (797.0f / 830.0f);
            const float topY = dbToY (12.0f);
            const float midY = dbToY (0.0f);
            const float botY = dbToY (-12.0f);
            const float nyq = maxUsableFreq();

            const int baseIdx = owner.biasMode == 0 ? dsp::mrDenoise::threshBias0Index : dsp::mrDenoise::redBias0Index;
            const auto curveCol = (owner.bypassed ? colour::textDim : (owner.biasMode == 0 ? roseColour() : tealColour())).withMultipliedAlpha (dimAlpha);

            // Subtle upper strip background
            g.setColour (colour::panel.withAlpha (0.28f));
            g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (2.0f, 2.0f), 5.0f);

            // Horizontal +12 / 0 / -12 lines & labels
            g.setFont (font (std::clamp (10.5f * s, 7.5f, 14.0f), Weight::medium));
            for (const int dbTick : { 12, 0, -12 })
            {
                const float y = dbToY (static_cast<float> (dbTick));
                g.setColour (cardHairline().withMultipliedAlpha (dimAlpha * (dbTick == 0 ? 0.9f : 0.55f)));
                g.drawHorizontalLine (juce::roundToInt (y), left, right);
                g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
                const juce::String txt = dbTick == 12 ? "+12" : juce::String (dbTick);
                g.drawFittedText (txt, juce::Rectangle<int> (2, juce::roundToInt (y - 7.0f * s),
                                                             std::max (16, juce::roundToInt (left - 9.0f * s)),
                                                             std::max (10, juce::roundToInt (14.0f * s))),
                                  juce::Justification::centredRight, 1, 0.8f);
            }

            // Curve path + vertical anchor hairlines
            juce::Path curve;
            bool started = false;
            float lastY = midY;
            for (int j = 0; j < numBiasBands; ++j)
            {
                if (dsp::mrDenoise::biasAnchorsHz[static_cast<size_t> (j)] > nyq)
                    continue;
                const float x = bandX (j);
                const float v = owner.cachedParams[static_cast<size_t> (baseIdx + j)];
                const float y = dbToY (v);
                lastY = y;
                g.setColour (cardHairline().withMultipliedAlpha (dimAlpha * 0.5f));
                g.drawLine (x, topY, x, botY, 1.0f);
                if (! started) { curve.startNewSubPath (x, y); started = true; }
                else           { curve.lineTo (x, y); }
            }
            if (started)
            {
                curve.lineTo (right, lastY);
                g.setColour (curveCol);
                g.strokePath (curve, juce::PathStrokeType (std::max (1.4f, 1.9f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Draggable circles + anchor labels
            const float outerR = std::max (3.5f, 5.4f * s);
            const float innerR = std::max (1.5f, 2.2f * s);
            const int lblY = juce::roundToInt (botY + 3.0f * s);
            const int lblH = std::max (11, getHeight() - lblY);
            g.setFont (font (std::clamp (11.0f * s, 7.5f, 14.5f), Weight::medium));

            for (int j = 0; j < numBiasBands; ++j)
            {
                if (dsp::mrDenoise::biasAnchorsHz[static_cast<size_t> (j)] > nyq)
                    continue;
                const float x = bandX (j);
                const float v = owner.cachedParams[static_cast<size_t> (baseIdx + j)];
                const float y = dbToY (v);
                const bool isSel = (hasKeyboardFocus (false) && j == focusedBand) || (j == owner.draggingBiasBand);

                if (isSel)
                {
                    g.setColour (curveCol.withAlpha (0.28f));
                    g.fillEllipse (x - outerR * 1.7f, y - outerR * 1.7f, outerR * 3.4f, outerR * 3.4f);
                }
                g.setColour (colour::canvas);
                g.fillEllipse (x - outerR, y - outerR, outerR * 2.0f, outerR * 2.0f);
                g.setColour (curveCol);
                g.drawEllipse (x - outerR, y - outerR, outerR * 2.0f, outerR * 2.0f, std::max (1.5f, 2.2f * s));
                g.fillEllipse (x - innerR, y - innerR, innerR * 2.0f, innerR * 2.0f);

                g.setColour ((isSel ? colour::text : colour::textDim).withMultipliedAlpha (dimAlpha));
                g.drawFittedText (MrDenoiseView::formatAnchorLabel (j),
                                  juce::Rectangle<int> (juce::roundToInt (x - 18.0f * s), lblY,
                                                        std::max (18, juce::roundToInt (36.0f * s)), lblH),
                                  juce::Justification::centred, 1, 0.75f);
            }

            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 5.0f, 1.5f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                if (owner.chrome != nullptr)
                    owner.chrome->showZoomMenu (e.getScreenPosition());
                return;
            }
            if (! e.mods.isLeftButtonDown())
                return;
            grabKeyboardFocus();
            const int band = hitBand (e.position);
            if (band < 0)
                return;
            focusedBand = band;
            dragBand = band;
            dragStartY = e.position.y;
            const int baseIdx = owner.biasMode == 0 ? dsp::mrDenoise::threshBias0Index : dsp::mrDenoise::redBias0Index;
            dragStartDb = owner.cachedParams[static_cast<size_t> (baseIdx + band)];
            owner.beginBiasDrag (band);
            owner.updateBiasDrag (band, yToDb (e.position.y));
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (dragBand < 0)
                return;
            float nextDb = 0.0f;
            if (e.mods.isShiftDown())
            {
                const float dy = dragStartY - e.position.y;
                nextDb = std::clamp (std::round ((dragStartDb + dy * 0.05f) * 10.0f) * 0.1f, -12.0f, 12.0f);
            }
            else
            {
                nextDb = yToDb (e.position.y);
            }
            owner.updateBiasDrag (dragBand, nextDb);
            repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragBand >= 0)
            {
                dragBand = -1;
                owner.endBiasDrag();
                repaint();
            }
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const int band = hitBand (e.position);
            if (band < 0)
                return;
            const int baseIdx = owner.biasMode == 0 ? dsp::mrDenoise::threshBias0Index : dsp::mrDenoise::redBias0Index;
            owner.setParamSingleCheckpoint (baseIdx + band, 0.0f);
            repaint();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const int baseIdx = owner.biasMode == 0 ? dsp::mrDenoise::threshBias0Index : dsp::mrDenoise::redBias0Index;
            const int pIdx = baseIdx + focusedBand;
            const float cur = owner.cachedParams[static_cast<size_t> (pIdx)];
            const float step = k.getModifiers().isShiftDown() ? 0.1f : 0.5f;
            if (k == juce::KeyPress::leftKey)  { focusedBand = std::max (0, focusedBand - 1); repaint(); return true; }
            if (k == juce::KeyPress::rightKey) { focusedBand = std::min (numBiasBands - 1, focusedBand + 1); repaint(); return true; }
            if (k == juce::KeyPress::upKey)    { owner.setParamSingleCheckpoint (pIdx, cur + step); return true; }
            if (k == juce::KeyPress::downKey)  { owner.setParamSingleCheckpoint (pIdx, cur - step); return true; }
            if (k == juce::KeyPress::homeKey)  { owner.setParamSingleCheckpoint (pIdx, -12.0f); return true; }
            if (k == juce::KeyPress::endKey)   { owner.setParamSingleCheckpoint (pIdx, 12.0f); return true; }
            if (k == juce::KeyPress::returnKey) { owner.setCurveEditorOpen (true); return true; }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrDenoiseView& owner;
        int focusedBand = 4;
        int dragBand = -1;
        float dragStartY = 0.0f;
        float dragStartDb = 0.0f;
    };

    // =========================================================================
    // InputTrimPill: footer "In 0.0 dB" draggable & editable pill
    // =========================================================================
    struct MrDenoiseView::InputTrimPill final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit InputTrimPill (MrDenoiseView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            setTitle ("Input trim");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (r.getHeight() * 0.24f, 4.0f, 7.0f);
            const float dimAlpha = owner.bypassed ? 0.45f : 1.0f;
            g.setColour ((hovered ? colour::controlHover : colour::control).withMultipliedAlpha (dimAlpha));
            g.fillRoundedRectangle (r, rad);
            g.setColour ((hasKeyboardFocus (false) ? colour::accent : controlStroke()).withMultipliedAlpha (dimAlpha));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const float val = owner.cachedParams[dsp::mrDenoise::inputTrimDbIndex];
            const juce::String txt = "In " + MrDenoiseView::formatParamValue (dsp::mrDenoise::inputTrimDbIndex, val);
            g.setColour (colour::text.withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::clamp (r.getHeight() * 0.46f, 8.5f, 13.5f), Weight::semibold));
            g.drawFittedText (txt, getLocalBounds().reduced (4, 1), juce::Justification::centred, 1, 0.72f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                if (owner.chrome != nullptr)
                    owner.chrome->showZoomMenu (e.getScreenPosition());
                return;
            }
            if (! e.mods.isLeftButtonDown())
                return;
            grabKeyboardFocus();
            startY = e.position.y;
            startDb = owner.cachedParams[dsp::mrDenoise::inputTrimDbIndex];
            dragged = false;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            const float dy = startY - e.position.y;
            if (! dragged && std::abs (dy) < 2.5f)
                return;
            if (! dragged)
            {
                dragged = true;
                owner.beginParamGesture (dsp::mrDenoise::inputTrimDbIndex);
            }
            const float scale = e.mods.isShiftDown() ? 0.02f : 0.12f;
            const float next = std::clamp (std::round ((startDb + dy * scale) * 10.0f) * 0.1f, -12.0f, 12.0f);
            owner.updateParamDuringGesture (dsp::mrDenoise::inputTrimDbIndex, next);
            repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragged)
            {
                dragged = false;
                owner.endParamGesture (dsp::mrDenoise::inputTrimDbIndex);
            }
            else
            {
                owner.openInlineEditor (dsp::mrDenoise::inputTrimDbIndex, getBounds());
            }
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            owner.setParamSingleCheckpoint (dsp::mrDenoise::inputTrimDbIndex, 0.0f);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const float cur = owner.cachedParams[dsp::mrDenoise::inputTrimDbIndex];
            const float step = k.getModifiers().isShiftDown() ? 0.1f : 0.5f;
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.openInlineEditor (dsp::mrDenoise::inputTrimDbIndex, getBounds());
                return true;
            }
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)  { owner.setParamSingleCheckpoint (dsp::mrDenoise::inputTrimDbIndex, cur + step); return true; }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey) { owner.setParamSingleCheckpoint (dsp::mrDenoise::inputTrimDbIndex, cur - step); return true; }
            if (k == juce::KeyPress::homeKey)                                 { owner.setParamSingleCheckpoint (dsp::mrDenoise::inputTrimDbIndex, -12.0f); return true; }
            if (k == juce::KeyPress::endKey)                                  { owner.setParamSingleCheckpoint (dsp::mrDenoise::inputTrimDbIndex, 12.0f); return true; }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrDenoiseView& owner;
        bool hovered = false;
        bool dragged = false;
        float startY = 0.0f;
        float startDb = 0.0f;
    };

    // =========================================================================
    // HelpOverlay: non-modal in-editor guide reader (zero OS DialogWindow)
    // =========================================================================
    struct MrDenoiseView::HelpOverlay final : public juce::Component
    {
        struct ContentList final : public juce::Component
        {
            explicit ContentList (const model::guides::Guide& g) : guide (g) {}

            int layoutHeight (int w) const
            {
                int y = 8;
                const int innerW = std::max (160, w - 24);
                auto measureText = [innerW] (const juce::String& text, const juce::Font& f) -> int
                {
                    juce::AttributedString as;
                    as.append (text, f, colour::text);
                    as.setWordWrap (juce::AttributedString::byWord);
                    juce::TextLayout tl;
                    tl.createLayout (as, static_cast<float> (innerW));
                    return std::max (16, juce::roundToInt (std::ceil (tl.getHeight())));
                };

                y += measureText (guide.summary, font (12.5f)) + 14;
                for (const auto& st : guide.steps)
                {
                    y += 22; // step heading
                    y += measureText (st.body, font (12.0f)) + 6;
                    if (! st.hint.empty())
                        y += measureText ("Tip: " + juce::String (st.hint), font (11.2f)) + 6;
                    y += 12;
                }
                return y + 8;
            }

            void paint (juce::Graphics& g) override
            {
                const int innerW = std::max (160, getWidth() - 24);
                int y = 8;
                auto drawWrapped = [&] (const juce::String& text, const juce::Font& f, juce::Colour col) -> int
                {
                    juce::AttributedString as;
                    as.append (text, f, col);
                    as.setWordWrap (juce::AttributedString::byWord);
                    juce::TextLayout tl;
                    tl.createLayout (as, static_cast<float> (innerW));
                    const int h = std::max (16, juce::roundToInt (std::ceil (tl.getHeight())));
                    tl.draw (g, juce::Rectangle<float> (12.0f, static_cast<float> (y), static_cast<float> (innerW), static_cast<float> (h + 4)));
                    return h;
                };

                y += drawWrapped (guide.summary, font (12.5f), colour::textDim) + 14;
                int idx = 1;
                for (const auto& st : guide.steps)
                {
                    g.setColour (cardHairline());
                    g.drawHorizontalLine (y - 4, 12.0f, static_cast<float> (getWidth() - 12));
                    g.setColour (colour::accent);
                    g.setFont (font (13.0f, Weight::semibold));
                    g.drawText (juce::String (idx++) + ". " + juce::String (st.title),
                                12, y, innerW, 20, juce::Justification::centredLeft, true);
                    y += 22;
                    y += drawWrapped (st.body, font (12.0f), colour::text) + 6;
                    if (! st.hint.empty())
                        y += drawWrapped ("Tip: " + juce::String (st.hint), font (11.2f), readableToneColour (tealColour())) + 6;
                    y += 12;
                }
            }

            model::guides::Guide guide;
        };

        HelpOverlay (std::function<void()> onCloseCb, const model::guides::Guide* g)
            : onClose (std::move (onCloseCb))
        {
            setWantsKeyboardFocus (true);
            closeBtn.onClick = [this] { if (onClose) onClose(); };
            addAndMakeVisible (closeBtn);

            if (g != nullptr)
            {
                titleText = g->title;
                content = std::make_unique<ContentList> (*g);
                viewport.setViewedComponent (content.get(), false);
            }
            else
            {
                titleText = "Mr Denoise - Guide";
            }
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (colour::canvas.withAlpha (0.72f));
            g.fillRect (r);
            const auto card = cardBounds().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (card, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (card.reduced (0.5f), 12.0f, 1.2f);

            g.setColour (colour::text);
            g.setFont (font (15.0f, Weight::semibold));
            g.drawFittedText (titleText,
                              juce::Rectangle<int> (juce::roundToInt (card.getX() + 16.0f),
                                                    juce::roundToInt (card.getY() + 10.0f),
                                                    std::max (80, juce::roundToInt (card.getWidth() - 96.0f)), 26),
                              juce::Justification::centredLeft, 1, 0.75f);
            g.setColour (cardHairline());
            g.drawHorizontalLine (juce::roundToInt (card.getY() + 42.0f), card.getX() + 12.0f, card.getRight() - 12.0f);
        }

        void resized() override
        {
            const auto card = cardBounds();
            closeBtn.setBounds (card.getRight() - 74, card.getY() + 9, 62, 26);
            auto body = card.reduced (8, 0);
            body.removeFromTop (46);
            body.removeFromBottom (10);
            viewport.setBounds (body);
            if (content != nullptr)
            {
                const int cw = std::max (180, body.getWidth() - 12);
                content->setSize (cw, std::max (body.getHeight(), content->layoutHeight (cw)));
            }
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                if (onClose) onClose();
                return true;
            }
            return false;
        }

        [[nodiscard]] juce::Rectangle<int> cardBounds() const
        {
            const int padX = std::max (12, getWidth() / 10);
            const int padY = std::max (12, getHeight() / 12);
            return getLocalBounds().reduced (padX, padY);
        }

        std::function<void()> onClose;
        juce::String titleText;
        juce::TextButton closeBtn { "Close" };
        juce::Viewport viewport;
        std::unique_ptr<ContentList> content;
    };

    // =========================================================================
    // CurveEditOverlay: non-modal 9-band numeric editor for active bias curve
    // =========================================================================
    struct MrDenoiseView::CurveEditOverlay final : public juce::Component
    {
        CurveEditOverlay (MrDenoiseView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            for (int j = 0; j < numBiasBands; ++j)
            {
                auto ed = std::make_unique<juce::TextEditor>();
                ed->setJustification (juce::Justification::centred);
                ed->setFont (monoFont (12.0f));
                ed->onReturnKey = [this] { applyAndClose(); };
                ed->onEscapeKey = [this] { owner.setCurveEditorOpen (false); };
                addAndMakeVisible (*ed);
                editors[static_cast<size_t> (j)] = std::move (ed);
            }
            applyBtn.onClick = [this] { applyAndClose(); };
            cancelBtn.onClick = [this] { owner.setCurveEditorOpen (false); };
            addAndMakeVisible (applyBtn);
            addAndMakeVisible (cancelBtn);
        }

        void loadFromOwner()
        {
            const int baseIdx = owner.biasMode == 0 ? dsp::mrDenoise::threshBias0Index : dsp::mrDenoise::redBias0Index;
            for (int j = 0; j < numBiasBands; ++j)
            {
                const float v = owner.cachedParams[static_cast<size_t> (baseIdx + j)];
                editors[static_cast<size_t> (j)]->setText (juce::String (v, 1), juce::dontSendNotification);
            }
        }

        void applyAndClose()
        {
            const int baseIdx = owner.biasMode == 0 ? dsp::mrDenoise::threshBias0Index : dsp::mrDenoise::redBias0Index;
            const auto& specs = dsp::mrDenoise::specs();
            std::array<float, numBiasBands> vals {};
            for (int j = 0; j < numBiasBands; ++j)
            {
                const auto txt = editors[static_cast<size_t> (j)]->getText().trim();
                const float v = txt.getFloatValue();
                vals[static_cast<size_t> (j)] = std::isfinite (v) ? std::clamp (v, -12.0f, 12.0f) : 0.0f;
            }
            owner.edit ([baseIdx, &specs, vals] (model::Effect& e)
            {
                for (int j = 0; j < numBiasBands; ++j)
                    e.params[specs[static_cast<size_t> (baseIdx + j)].id] = vals[static_cast<size_t> (j)];
            }, true);
            owner.setCurveEditorOpen (false);
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (colour::canvas.withAlpha (0.72f));
            g.fillRect (getLocalBounds());
            const auto card = cardBounds().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (card, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (card.reduced (0.5f), 12.0f, 1.2f);

            const juce::String hdr = owner.biasMode == 0 ? "Edit Threshold Bias (dB)" : "Edit Reduction Bias (dB)";
            g.setColour (colour::text);
            g.setFont (font (14.5f, Weight::semibold));
            g.drawFittedText (hdr, juce::Rectangle<int> (cardBounds().getX() + 16, cardBounds().getY() + 10,
                                                         cardBounds().getWidth() - 32, 24),
                              juce::Justification::centredLeft, 1);

            g.setFont (font (11.5f, Weight::medium));
            g.setColour (colour::textDim);
            for (int j = 0; j < numBiasBands; ++j)
            {
                const auto eb = editors[static_cast<size_t> (j)]->getBounds();
                const float fHz = dsp::mrDenoise::biasAnchorsHz[static_cast<size_t> (j)];
                const juce::String bandTitle = fHz < 1000.0f
                    ? (juce::String (juce::roundToInt (fHz)) + " Hz")
                    : (juce::String (juce::roundToInt (fHz / 1000.0f)) + " kHz");
                g.drawFittedText (bandTitle,
                                  juce::Rectangle<int> (eb.getX(), eb.getY() - 16, eb.getWidth(), 15),
                                  juce::Justification::centred, 1);
            }
        }

        void resized() override
        {
            const auto card = cardBounds();
            const int cols = 3;
            const int cellW = std::max (64, (card.getWidth() - 48) / cols);
            const int startX = card.getX() + 16;
            const int startY = card.getY() + 56;
            for (int j = 0; j < numBiasBands; ++j)
            {
                const int r = j / cols;
                const int c = j % cols;
                editors[static_cast<size_t> (j)]->setBounds (startX + c * (cellW + 8), startY + r * 52, cellW, 24);
            }
            const int btnY = card.getBottom() - 38;
            cancelBtn.setBounds (card.getRight() - 160, btnY, 68, 26);
            applyBtn.setBounds  (card.getRight() - 84,  btnY, 68, 26);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey) { owner.setCurveEditorOpen (false); return true; }
            return false;
        }

        [[nodiscard]] juce::Rectangle<int> cardBounds() const
        {
            const int cw = std::min (420, std::max (260, getWidth() - 40));
            const int ch = std::min (260, std::max (210, getHeight() - 40));
            return getLocalBounds().withSizeKeepingCentre (cw, ch);
        }

        MrDenoiseView& owner;
        std::array<std::unique_ptr<juce::TextEditor>, numBiasBands> editors;
        juce::TextButton applyBtn { "Apply" };
        juce::TextButton cancelBtn { "Cancel" };
    };

    // =========================================================================
    // SavePresetOverlay: non-modal user preset name prompt
    // =========================================================================
    struct MrDenoiseView::SavePresetOverlay final : public juce::Component
    {
        explicit SavePresetOverlay (MrDenoiseView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            nameEd.setTextToShowWhenEmpty ("My Mr Denoise preset", colour::textFaint);
            nameEd.setInputRestrictions (40);
            nameEd.onReturnKey = [this] { commitSave(); };
            nameEd.onEscapeKey = [this] { setVisible (false); };
            addAndMakeVisible (nameEd);

            saveBtn.onClick = [this] { commitSave(); };
            cancelBtn.onClick = [this] { setVisible (false); };
            addAndMakeVisible (saveBtn);
            addAndMakeVisible (cancelBtn);
        }

        void open()
        {
            statusMsg.clear();
            nameEd.clear();
            setVisible (true);
            toFront (true);
            nameEd.grabKeyboardFocus();
            repaint();
        }

        void commitSave()
        {
            const auto name = nameEd.getText().trim();
            if (name.isEmpty())
            {
                statusMsg = "Enter a preset name.";
                repaint();
                return;
            }
            const auto* e = owner.effect();
            if (e == nullptr)
            {
                setVisible (false);
                return;
            }
            effectPresets::UserPreset up;
            up.type = dsp::EffectType::mrDenoise;
            up.name = name;
            up.description = "User Mr Denoise preset";
            const auto& specs = dsp::mrDenoise::specs();
            for (const auto& sp : specs)
            {
                float v = sp.defaultValue;
                if (const auto it = e->params.find (sp.id); it != e->params.end())
                    v = it->second;
                if (std::string_view (sp.id) == "learn" || std::string_view (sp.id) == "noiseOnly")
                    v = 0.0f;
                up.params[sp.id] = v;
            }
            const auto folder = effectPresets::folderFor (owner.studio.userLibraryFolder(), dsp::EffectType::mrDenoise);
            const auto res = effectPresets::save (folder, up);
            if (res.failed())
            {
                statusMsg = res.getErrorMessage();
                repaint();
                return;
            }
            setVisible (false);
            if (owner.chrome != nullptr)
                owner.chrome->refreshFromModel();
            owner.updateUserPresetDeleteState();
            owner.studio.setMessage ("Saved Mr Denoise preset: " + name);
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (colour::canvas.withAlpha (0.72f));
            g.fillRect (getLocalBounds());
            const auto card = cardBounds().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (card, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (card.reduced (0.5f), 12.0f, 1.2f);
            g.setColour (colour::text);
            g.setFont (font (14.5f, Weight::semibold));
            g.drawText ("Save User Preset", cardBounds().getX() + 16, cardBounds().getY() + 12,
                        cardBounds().getWidth() - 32, 24, juce::Justification::centredLeft);
            g.setColour (statusMsg.isNotEmpty() ? colour::danger : colour::textDim);
            g.setFont (font (11.5f));
            g.drawFittedText (statusMsg.isNotEmpty() ? statusMsg : "Excludes learned noise profile and Noise only monitor mode.",
                              juce::Rectangle<int> (cardBounds().getX() + 16, cardBounds().getY() + 74,
                                                    cardBounds().getWidth() - 32, 24),
                              juce::Justification::centredLeft, 2);
        }

        void resized() override
        {
            const auto card = cardBounds();
            nameEd.setBounds (card.getX() + 16, card.getY() + 42, card.getWidth() - 32, 26);
            cancelBtn.setBounds (card.getRight() - 156, card.getBottom() - 36, 66, 26);
            saveBtn.setBounds   (card.getRight() - 82,  card.getBottom() - 36, 66, 26);
        }

        [[nodiscard]] juce::Rectangle<int> cardBounds() const
        {
            const int cw = std::min (360, std::max (240, getWidth() - 40));
            return getLocalBounds().withSizeKeepingCentre (cw, 146);
        }

        MrDenoiseView& owner;
        juce::TextEditor nameEd;
        juce::TextButton saveBtn { "Save" };
        juce::TextButton cancelBtn { "Cancel" };
        juce::String statusMsg;
    };

    // =========================================================================
    // Static scale persistence & pure formatting helpers
    // =========================================================================
    float MrDenoiseView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrDenoiseDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrDenoiseView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrDenoiseDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrDenoiseView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrDenoiseDefaultScale);
        props.saveIfNeeded();
    }

    juce::String MrDenoiseView::formatDbReadout (float db, bool signedPlus)
    {
        if (! std::isfinite (db) || db <= -119.5f)
            return "-inf";
        const float clean = (std::abs (db) < 0.05f) ? 0.0f : db;
        const juce::String sign = (signedPlus && clean >= 0.05f) ? "+" : "";
        return sign + juce::String (clean, 1);
    }

    juce::String MrDenoiseView::formatAnchorLabel (int bandIndex)
    {
        const float f = dsp::mrDenoise::biasAnchorsHz[static_cast<size_t> (std::clamp (bandIndex, 0, numBiasBands - 1))];
        if (f < 1000.0f)
            return juce::String (juce::roundToInt (f));
        return juce::String (juce::roundToInt (f / 1000.0f)) + "k";
    }

    float MrDenoiseView::freqToPlotX (float freqHz, bool isLinear, float maxFreqHz, float leftX, float rightX) noexcept
    {
        const float hi = std::max (kSpecMinFreq + 100.0f, maxFreqHz);
        const float f = std::clamp (freqHz, kSpecMinFreq, hi);
        const float u = isLinear
            ? ((f - kSpecMinFreq) / (hi - kSpecMinFreq))
            : (std::log (f / kSpecMinFreq) / std::log (hi / kSpecMinFreq));
        return leftX + std::clamp (u, 0.0f, 1.0f) * (rightX - leftX);
    }

    juce::String MrDenoiseView::formatParamValue (int paramIndex, double value)
    {
        const auto& specs = dsp::mrDenoise::specs();
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return {};
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        const double v = std::clamp (value, static_cast<double> (sp.min), static_cast<double> (sp.max));
        if (paramIndex == dsp::mrDenoise::routeIndex)
        {
            const int c = std::clamp (juce::roundToInt (v), 0, 2);
            return c == 1 ? "Mid" : c == 2 ? "Side" : "Stereo";
        }
        if (sp.toggle)
            return v >= 0.5 ? "On" : "Off";
        if (paramIndex == dsp::mrDenoise::highCutHzIndex && v >= 21999.0)
            return "Off";
        if (std::string_view (sp.unit) == "Hz")
            return juce::String (v / 1000.0, 1) + " kHz";
        if (paramIndex == dsp::mrDenoise::smoothingIndex)
            return juce::String (juce::roundToInt (v * 100.0)) + "%";
        if (std::string_view (sp.unit) == "%")
            return juce::String (juce::roundToInt (v)) + "%";
        if (paramIndex == dsp::mrDenoise::reductionDbIndex || paramIndex == dsp::mrDenoise::deHissDbIndex)
            return juce::String (v, 1) + " dB";
        const float fv = static_cast<float> (v);
        return formatDbReadout (fv, sp.min < 0.0f) + " dB";
    }

    // =========================================================================
    // Constructor & Destructor
    // =========================================================================
    MrDenoiseView::MrDenoiseView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        const auto& specs = dsp::mrDenoise::specs();
        for (size_t i = 0; i < static_cast<size_t> (numParams); ++i)
            cachedParams[i] = specs[i].defaultValue;

        // Spectrum header buttons
        legendInBtn = std::make_unique<PillBtn> ("Input", PillBtn::Style::legend, PillBtn::Tone::accent);
        legendInBtn->setDashedLegend (true);
        legendInBtn->setActive (true);
        legendInBtn->setTooltip ("Show or hide measured Input spectrum");
        legendInBtn->onClick = [this] { setTraceVisible (0, ! showTrace[0]); };
        addAndMakeVisible (*legendInBtn);

        legendOutBtn = std::make_unique<PillBtn> ("Output", PillBtn::Style::legend, PillBtn::Tone::neutral);
        legendOutBtn->setActive (true);
        legendOutBtn->setTooltip ("Show or hide measured Output / Noise only spectrum");
        legendOutBtn->onClick = [this] { setTraceVisible (1, ! showTrace[1]); };
        addAndMakeVisible (*legendOutBtn);

        legendThreshBtn = std::make_unique<PillBtn> ("Threshold", PillBtn::Style::legend, PillBtn::Tone::rose);
        legendThreshBtn->setActive (true);
        legendThreshBtn->setTooltip ("Show or hide effective Threshold curve");
        legendThreshBtn->onClick = [this] { setTraceVisible (2, ! showTrace[2]); };
        addAndMakeVisible (*legendThreshBtn);

        logBtn = std::make_unique<PillBtn> ("Log", PillBtn::Style::pill, PillBtn::Tone::accent);
        logBtn->setActive (true);
        logBtn->setTooltip ("Logarithmic frequency scale (50 Hz to Nyquist)");
        logBtn->onClick = [this] { setLinearAxis (false); };
        addAndMakeVisible (*logBtn);

        linBtn = std::make_unique<PillBtn> ("Lin", PillBtn::Style::pill, PillBtn::Tone::accent);
        linBtn->setTooltip ("Linear frequency scale for spectrum only");
        linBtn->onClick = [this] { setLinearAxis (true); };
        addAndMakeVisible (*linBtn);

        holdBtn = std::make_unique<PillBtn> ("Hold", PillBtn::Style::pill, PillBtn::Tone::accent);
        holdBtn->setCustomFontScale (0.44f);
        holdBtn->setTooltip ("Freeze display without pausing audio");
        holdBtn->onClick = [this] { setHoldActive (! holdActive); };
        addAndMakeVisible (*holdBtn);

        acceptAutoBtn = std::make_unique<PillBtn> ("Accept", PillBtn::Style::pill, PillBtn::Tone::teal);
        acceptAutoBtn->setActive (true);
        acceptAutoBtn->setCustomFontScale (0.44f);
        acceptAutoBtn->setTooltip ("Replace current profile with the quieter Auto candidate");
        acceptAutoBtn->onClick = [this]
        {
            if (auto* fx = studio.player().builtInEffect (effectId))
            {
                dsp::mrDenoise::acceptAutoCandidate (*fx);
                const auto st = fx->saveState();
                if (! st.empty())
                    edit ([st] (model::Effect& e) { e.pluginState = model::SharedBlob (st); }, true);
            }
            repaint();
        };
        addChildComponent (*acceptAutoBtn);

        dismissAutoBtn = std::make_unique<PillBtn> ("Keep", PillBtn::Style::pill, PillBtn::Tone::neutral);
        dismissAutoBtn->setCustomFontScale (0.44f);
        dismissAutoBtn->setTooltip ("Keep existing noise profile and dismiss Auto candidate");
        dismissAutoBtn->onClick = [this]
        {
            if (auto* fx = studio.player().builtInEffect (effectId))
                dsp::mrDenoise::dismissAutoCandidate (*fx);
            repaint();
        };
        addChildComponent (*dismissAutoBtn);

        // Detail 9-point bias overlay
        biasOverlay = std::make_unique<BiasCurveOverlay> (*this);
        addChildComponent (*biasOverlay);

        // Quick strength slider + 5 clickable stops
        strengthSlider = std::make_unique<StrengthSlider> (*this);
        strengthSlider->setTooltip ("Denoising strength (0 to 24 dB, linked to Reduction dial)");
        addAndMakeVisible (*strengthSlider);

        const std::array<const char*, 5> stopNames { "Off", "Light", "Regular", "Strong", "Max" };
        for (int j = 0; j < 5; ++j)
        {
            auto b = std::make_unique<PillBtn> (stopNames[static_cast<size_t> (j)], PillBtn::Style::stopLabel);
            b->setTooltip ("Set Reduction to " + juce::String (j * 6) + " dB");
            b->onClick = [this, j] { setParamSingleCheckpoint (dsp::mrDenoise::reductionDbIndex, static_cast<float> (j * 6)); };
            addAndMakeVisible (*b);
            strengthStops[static_cast<size_t> (j)] = std::move (b);
        }

        // Detail middle strip buttons
        biasThreshBtn = std::make_unique<PillBtn> ("Threshold", PillBtn::Style::pill, PillBtn::Tone::rose);
        biasThreshBtn->setActive (true);
        biasThreshBtn->setTooltip ("Edit 9-point Threshold bias curve");
        biasThreshBtn->onClick = [this] { setBiasCurveMode (0); };
        addChildComponent (*biasThreshBtn);

        biasRedBtn = std::make_unique<PillBtn> ("Reduction", PillBtn::Style::pill, PillBtn::Tone::teal);
        biasRedBtn->setTooltip ("Edit 9-point Reduction bias curve");
        biasRedBtn->onClick = [this] { setBiasCurveMode (1); };
        addChildComponent (*biasRedBtn);

        biasResetBtn = std::make_unique<PillBtn> ("Reset", PillBtn::Style::pill, PillBtn::Tone::neutral);
        biasResetBtn->setTooltip ("Reset only the currently selected 9-point curve to 0 dB");
        biasResetBtn->onClick = [this] { resetSelectedBiasCurve(); };
        addChildComponent (*biasResetBtn);

        biasEditBtn = std::make_unique<PillBtn> ("Edit", PillBtn::Style::pill, PillBtn::Tone::neutral);
        biasEditBtn->setTooltip ("Enter exact dB offsets for all nine bands");
        biasEditBtn->onClick = [this] { setCurveEditorOpen (true); };
        addChildComponent (*biasEditBtn);

        deHissToggleBtn = std::make_unique<PillBtn> ("De-hiss", PillBtn::Style::pill, PillBtn::Tone::teal);
        deHissToggleBtn->setTooltip ("Enable high-frequency De-hiss stage");
        deHissToggleBtn->onClick = [this]
        {
            const float next = cachedParams[dsp::mrDenoise::hissOnIndex] >= 0.5f ? 0.0f : 1.0f;
            setParamSingleCheckpoint (dsp::mrDenoise::hissOnIndex, next);
        };
        addChildComponent (*deHissToggleBtn);

        routeBtn = std::make_unique<PillBtn> ("Stereo", PillBtn::Style::pill, PillBtn::Tone::neutral);
        routeBtn->setTooltip ("Processing routing: Stereo, Mid, or Side");
        routeBtn->onClick = [this] { cycleRoutingMode(); };
        addChildComponent (*routeBtn);

        // Quick / Detail tabs (always visible at right of middle strip)
        quickTabBtn = std::make_unique<PillBtn> ("Quick", PillBtn::Style::pill, PillBtn::Tone::accent);
        quickTabBtn->setActive (true);
        quickTabBtn->setTooltip ("Quick workflow with linked Denoising slider and 4 primary dials");
        quickTabBtn->onClick = [this] { setDetailMode (false); };
        addAndMakeVisible (*quickTabBtn);

        detailTabBtn = std::make_unique<PillBtn> ("Detail", PillBtn::Style::pill, PillBtn::Tone::accent);
        detailTabBtn->setTooltip ("Detail workflow with 9-point bias curves, De-hiss, tone shaping, and M/S");
        detailTabBtn->onClick = [this] { setDetailMode (true); };
        addAndMakeVisible (*detailTabBtn);

        // Bottom-left Capture controls
        manualModeBtn = std::make_unique<PillBtn> ("Manual", PillBtn::Style::pill, PillBtn::Tone::accent);
        manualModeBtn->setActive (true);
        manualModeBtn->setTooltip ("Manual noise profile mode (retains profile until Learn noise or Reset)");
        manualModeBtn->onClick = [this] { setDetectionModeUi (dsp::mrDenoise::DetectionMode::manual); };
        addAndMakeVisible (*manualModeBtn);

        autoModeBtn = std::make_unique<PillBtn> ("Auto", PillBtn::Style::pill, PillBtn::Tone::accent);
        autoModeBtn->setTooltip ("Auto quiet-section estimator (scans for a steady 0.55 s quiet gap)");
        autoModeBtn->onClick = [this] { setDetectionModeUi (dsp::mrDenoise::DetectionMode::autoDetect); };
        addAndMakeVisible (*autoModeBtn);

        freezeModeBtn = std::make_unique<PillBtn> ("Freeze", PillBtn::Style::pill, PillBtn::Tone::accent);
        freezeModeBtn->setTooltip ("Lock current noise profile against automatic updates");
        freezeModeBtn->onClick = [this] { setDetectionModeUi (dsp::mrDenoise::DetectionMode::freeze); };
        addAndMakeVisible (*freezeModeBtn);

        learnBtn = std::make_unique<PillBtn> ("Learn noise", PillBtn::Style::pill, PillBtn::Tone::accent, PillBtn::IconKind::heartbeat);
        learnBtn->setCustomFontScale (0.31f);
        learnBtn->setTooltip ("Capture stationary noise profile during a quiet gap; click again to stop and save");
        learnBtn->onClick = [this] { toggleLearnNoise(); };
        addAndMakeVisible (*learnBtn);

        cancelLearnBtn = std::make_unique<PillBtn> ("Cancel", PillBtn::Style::pill, PillBtn::Tone::neutral);
        cancelLearnBtn->setCustomFontScale (0.30f);
        cancelLearnBtn->setTooltip ("Cancel capture and restore previous noise profile");
        cancelLearnBtn->onClick = [this] { cancelLearnNoise(); };
        addChildComponent (*cancelLearnBtn);

        resetProfBtn = std::make_unique<PillBtn> ("Reset", PillBtn::Style::pill, PillBtn::Tone::neutral);
        resetProfBtn->setCustomFontScale (0.31f);
        resetProfBtn->setTooltip ("Clear the learned noise profile and return to normal monitoring");
        resetProfBtn->onClick = [this] { resetNoiseProfile(); };
        addAndMakeVisible (*resetProfBtn);

        noiseOnlyBtn = std::make_unique<PillBtn> ("Noise only", PillBtn::Style::pill, PillBtn::Tone::rose);
        noiseOnlyBtn->setCustomFontScale (0.29f);
        noiseOnlyBtn->setTooltip ("Monitor only the removed signal (time-aligned input minus cleaned audio)");
        noiseOnlyBtn->onClick = [this] { toggleNoiseOnly(); };
        addAndMakeVisible (*noiseOnlyBtn);

        // Quick 4 dials
        const std::array<const char*, 4> qLabels { "Reduction", "Sensitivity", "Smoothing", "Output" };
        for (size_t i = 0; i < 4; ++i)
        {
            quickDials[i] = std::make_unique<DialWidget> (*this, quickDialParams[i], qLabels[i]);
            quickDials[i]->setTooltip (juce::String (qLabels[i]) + " (drag vertically, Shift for fine, double-click to reset, click value to type)");
            addAndMakeVisible (*quickDials[i]);
        }

        // Detail 6 dials
        const std::array<const char*, 6> dLabels { "De-hiss", "Hiss cutoff", "High cut", "Warmth", "Colour", "Air" };
        for (size_t i = 0; i < 6; ++i)
        {
            detailDials[i] = std::make_unique<DialWidget> (*this, detailDialParams[i], dLabels[i]);
            detailDials[i]->setTooltip (juce::String (dLabels[i]) + " (drag vertically, Shift for fine, double-click to reset, click value to type)");
            addChildComponent (*detailDials[i]);
        }

        // Footer controls
        initBtn = std::make_unique<PillBtn> ("Init", PillBtn::Style::flat);
        initBtn->setTooltip ("Reset all parameters to Default without clearing your learned noise profile");
        initBtn->onClick = [this] { initParameters(); };
        addAndMakeVisible (*initBtn);

        savePresetBtn = std::make_unique<PillBtn> ("Save", PillBtn::Style::flat, PillBtn::Tone::neutral, PillBtn::IconKind::save);
        savePresetBtn->setTooltip ("Save current settings as a user preset (excludes noise profile and Noise only)");
        savePresetBtn->onClick = [this] { openSavePresetOverlay(); };
        addAndMakeVisible (*savePresetBtn);

        deletePresetBtn = std::make_unique<PillBtn> ("Delete", PillBtn::Style::flat);
        deletePresetBtn->setTooltip ("Delete current user preset (only enabled for user presets)");
        deletePresetBtn->setEnabled (false);
        deletePresetBtn->onClick = [this] { deleteCurrentUserPreset(); };
        addAndMakeVisible (*deletePresetBtn);

        helpBtn = std::make_unique<PillBtn> ("Help", PillBtn::Style::flat, PillBtn::Tone::neutral, PillBtn::IconKind::info);
        helpBtn->setTooltip ("Open Mr Denoise control guide and measurement notes");
        helpBtn->onClick = [this] { setHelpOpen (! isHelpOpen()); };
        addAndMakeVisible (*helpBtn);

        denoiserStageBtn = std::make_unique<PillBtn> ("Denoiser", PillBtn::Style::pill, PillBtn::Tone::teal);
        denoiserStageBtn->setActive (true);
        denoiserStageBtn->setCustomFontScale (0.46f);
        denoiserStageBtn->setTooltip ("Enable or bypass spectral denoiser stage without losing Reduction setting");
        denoiserStageBtn->onClick = [this]
        {
            const float next = cachedParams[dsp::mrDenoise::coreEnableIndex] >= 0.5f ? 0.0f : 1.0f;
            setParamSingleCheckpoint (dsp::mrDenoise::coreEnableIndex, next);
        };
        addAndMakeVisible (*denoiserStageBtn);

        inputTrimPill = std::make_unique<InputTrimPill> (*this);
        inputTrimPill->setTooltip ("Input trim (-12 to +12 dB). Drag vertically, double-click to reset, or click to type.");
        addAndMakeVisible (*inputTrimPill);

        // Shared PluginChrome (header, Controls drawer, Zoom, Resize grip)
        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrDenoise, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float next) { MrDenoiseView::saveDefaultScale (next); };
        chrome->onResetDefaultScale = [] { MrDenoiseView::resetDefaultScale(); };
        chrome->attachToHost();

        // Non-modal in-editor overlays (always on top when open)
        helpOverlay = std::make_unique<HelpOverlay> ([this] { setHelpOpen (false); }, guides::find ("mr-denoise"));
        addChildComponent (*helpOverlay);

        curveEditOverlay = std::make_unique<CurveEditOverlay> (*this);
        addChildComponent (*curveEditOverlay);

        savePresetOverlay = std::make_unique<SavePresetOverlay> (*this);
        addChildComponent (*savePresetOverlay);

        studio.addListener (this);
        refresh();
        syncControlVisibility();
        updateTimerState();
    }

    MrDenoiseView::~MrDenoiseView()
    {
        stopTimer();
        closeInlineEditor (false);
        if (activeGestureParam >= 0)
            endParamGesture (activeGestureParam);
        studio.removeListener (this);
    }

    // =========================================================================
    // Model helpers & gestures
    // =========================================================================
    model::Effect* MrDenoiseView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    const model::Effect* MrDenoiseView::effect() const
    {
        return studio.project().findEffect (effectId);
    }

    int MrDenoiseView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    juce::String MrDenoiseView::channelLocationLabel() const
    {
        const int ch = channel();
        if (ch == 0)
            return "Master";
        if (ch > 0 && ch < static_cast<int> (studio.project().mixer.size()))
        {
            const auto& n = studio.project().mixer[static_cast<size_t> (ch)].name;
            if (! n.empty())
                return n;
            return "Ch " + juce::String (ch);
        }
        return "Insert";
    }

    void MrDenoiseView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    void MrDenoiseView::beginParamGesture (int paramIndex)
    {
        if (paramIndex < 0 || paramIndex >= numParams)
            return;
        if (activeGestureParam >= 0)
            endParamGesture (activeGestureParam);
        studio.checkpoint();
        activeGestureParam = paramIndex;
        activeGestureChannel = channel();
        const char* pid = dsp::mrDenoise::specs()[static_cast<size_t> (paramIndex)].id;
        studio.automationGesture (model::AutomationTarget::effectParam, activeGestureChannel, effectId, pid, true);
    }

    void MrDenoiseView::updateParamDuringGesture (int paramIndex, float value)
    {
        if (paramIndex < 0 || paramIndex >= numParams)
            return;
        const auto& sp = dsp::mrDenoise::specs()[static_cast<size_t> (paramIndex)];
        const float clamped = std::clamp (value, sp.min, sp.max);
        cachedParams[static_cast<size_t> (paramIndex)] = clamped;
        edit ([id = sp.id, clamped] (model::Effect& e) { e.params[id] = clamped; }, false);
        repaint();
    }

    void MrDenoiseView::endParamGesture (int paramIndex)
    {
        if (activeGestureParam < 0)
            return;
        const int idx = (paramIndex >= 0 && paramIndex < numParams) ? paramIndex : activeGestureParam;
        const char* pid = dsp::mrDenoise::specs()[static_cast<size_t> (idx)].id;
        studio.automationGesture (model::AutomationTarget::effectParam, activeGestureChannel, effectId, pid, false);
        activeGestureParam = -1;
        activeGestureChannel = -1;
    }

    void MrDenoiseView::setParamSingleCheckpoint (int paramIndex, float value)
    {
        if (paramIndex < 0 || paramIndex >= numParams)
            return;
        const auto& sp = dsp::mrDenoise::specs()[static_cast<size_t> (paramIndex)];
        const float clamped = std::clamp (value, sp.min, sp.max);
        if (std::abs (cachedParams[static_cast<size_t> (paramIndex)] - clamped) < 1.0e-5f)
            return;
        beginParamGesture (paramIndex);
        updateParamDuringGesture (paramIndex, clamped);
        endParamGesture (paramIndex);
    }

    void MrDenoiseView::openInlineEditor (int paramIndex, juce::Rectangle<int> bounds)
    {
        closeInlineEditor (false);
        if (paramIndex < 0 || paramIndex >= numParams)
            return;
        inlineEditorParam = paramIndex;
        inlineEditor = std::make_unique<juce::TextEditor>();
        inlineEditor->setJustification (juce::Justification::centred);
        inlineEditor->setFont (monoFont (std::clamp (12.5f * currentScale(), 9.0f, 16.0f)));
        const float v = cachedParams[static_cast<size_t> (paramIndex)];
        if (paramIndex == dsp::mrDenoise::smoothingIndex)
            inlineEditor->setText (juce::String (juce::roundToInt (v * 100.0f)), false);
        else if (paramIndex == dsp::mrDenoise::hissCutoffIndex || paramIndex == dsp::mrDenoise::highCutHzIndex)
            inlineEditor->setText (juce::String (v, 0), false);
        else
            inlineEditor->setText (juce::String (v, 1), false);
        inlineEditor->selectAll();
        inlineEditor->setBounds (bounds.expanded (4, 2));
        inlineEditor->onReturnKey = [this] { closeInlineEditor (true); };
        inlineEditor->onEscapeKey = [this] { closeInlineEditor (false); };
        inlineEditor->onFocusLost = [this] { closeInlineEditor (true); };
        addAndMakeVisible (*inlineEditor);
        inlineEditor->toFront (true);
        inlineEditor->grabKeyboardFocus();
    }

    void MrDenoiseView::closeInlineEditor (bool commit)
    {
        if (inlineEditor == nullptr)
            return;
        const int pIdx = inlineEditorParam;
        const auto txt = inlineEditor->getText();
        inlineEditorParam = -1;
        removeChildComponent (inlineEditor.get());
        inlineEditor.reset();
        if (commit && pIdx >= 0)
            (void) commitValueText (pIdx, txt);
        repaint();
    }

    bool MrDenoiseView::commitValueText (int paramIndex, const juce::String& text)
    {
        if (paramIndex < 0 || paramIndex >= numParams)
            return false;
        const auto clean = text.trim().toLowerCase();
        if (clean.isEmpty())
            return false;
        const auto& sp = dsp::mrDenoise::specs()[static_cast<size_t> (paramIndex)];
        if (paramIndex == dsp::mrDenoise::highCutHzIndex && clean == "off")
        {
            setParamSingleCheckpoint (paramIndex, sp.max);
            return true;
        }
        if (paramIndex == dsp::mrDenoise::routeIndex)
        {
            if (clean == "stereo") { setParamSingleCheckpoint (paramIndex, 0.0f); return true; }
            if (clean == "mid" && ! monoBus)  { setParamSingleCheckpoint (paramIndex, 1.0f); return true; }
            if (clean == "side" && ! monoBus) { setParamSingleCheckpoint (paramIndex, 2.0f); return true; }
            return false;
        }

        // Parse numeric prefix (supporting kHz suffix!)
        bool isKhz = clean.contains ("khz") || clean.endsWithChar ('k');
        juce::String numStr;
        for (int i = 0; i < clean.length(); ++i)
        {
            const auto ch = clean[i];
            if ((ch >= '0' && ch <= '9') || ch == '.' || ch == '-' || ch == '+')
                numStr += ch;
        }
        if (numStr.isEmpty())
            return false;
        double parsed = numStr.getDoubleValue();
        if (! std::isfinite (parsed))
            return false;
        if (paramIndex == dsp::mrDenoise::smoothingIndex)
        {
            if (parsed > 1.0 || clean.containsChar ('%'))
                parsed *= 0.01;
        }
        else if (isKhz && std::string_view (sp.unit) == "Hz")
        {
            parsed *= 1000.0;
        }
        else if (std::string_view (sp.unit) == "Hz" && parsed > 0.0 && parsed < 100.0)
        {
            parsed *= 1000.0;
        }

        setParamSingleCheckpoint (paramIndex, static_cast<float> (parsed));
        return true;
    }

    // =========================================================================
    // Interactive actions & modes
    // =========================================================================
    void MrDenoiseView::setDetailMode (bool detail)
    {
        if (detailMode == detail)
            return;
        closeInlineEditor (false);
        detailMode = detail;
        syncControlVisibility();
        resized();
        repaint();
    }

    void MrDenoiseView::setBiasCurveMode (int mode)
    {
        const int next = std::clamp (mode, 0, 1);
        if (biasMode == next)
            return;
        biasMode = next;
        biasThreshBtn->setActive (biasMode == 0);
        biasRedBtn->setActive (biasMode == 1);
        if (curveEditOverlay != nullptr && curveEditOverlay->isVisible())
            curveEditOverlay->loadFromOwner();
        repaint();
    }

    void MrDenoiseView::setLinearAxis (bool linear)
    {
        if (linearAxis == linear)
            return;
        linearAxis = linear;
        logBtn->setActive (! linearAxis);
        linBtn->setActive (linearAxis);
        repaint();
    }

    void MrDenoiseView::setHoldActive (bool hold)
    {
        if (holdActive == hold)
            return;
        holdActive = hold;
        if (holdActive)
            heldTel = injectedTel.has_value() ? *injectedTel : liveTel;
        holdBtn->setActive (holdActive);
        holdBtn->setButtonText (holdActive ? "Release" : "Hold");
        repaint();
    }

    void MrDenoiseView::setTraceVisible (int traceIndex, bool visible)
    {
        if (traceIndex < 0 || traceIndex >= 3)
            return;
        showTrace[static_cast<size_t> (traceIndex)] = visible;
        legendInBtn->setActive (showTrace[0]);
        legendOutBtn->setActive (showTrace[1]);
        legendThreshBtn->setActive (showTrace[2]);
        repaint();
    }

    bool MrDenoiseView::isTraceVisible (int traceIndex) const noexcept
    {
        if (traceIndex < 0 || traceIndex >= 3)
            return false;
        return showTrace[static_cast<size_t> (traceIndex)];
    }

    void MrDenoiseView::setDetectionModeUi (dsp::mrDenoise::DetectionMode mode)
    {
        const auto& tel = injectedTel.has_value() ? *injectedTel : liveTel;
        if (mode == dsp::mrDenoise::DetectionMode::freeze && ! tel.learned)
        {
            studio.setMessage ("Mr Denoise: learn a noise profile before freezing it.");
            return;
        }
        uiDetectionMode = mode;
        if (auto* fx = studio.player().builtInEffect (effectId))
        {
            dsp::mrDenoise::setDetectionMode (*fx, mode);
            const auto st = fx->saveState();
            edit ([st] (model::Effect& e) { e.pluginState = model::SharedBlob (st); }, true);
        }
        manualModeBtn->setActive (mode == dsp::mrDenoise::DetectionMode::manual);
        autoModeBtn->setActive (mode == dsp::mrDenoise::DetectionMode::autoDetect);
        freezeModeBtn->setActive (mode == dsp::mrDenoise::DetectionMode::freeze);
        repaint();
    }

    void MrDenoiseView::toggleLearnNoise()
    {
        const bool turningOff = cachedParams[dsp::mrDenoise::learnIndex] >= 0.5f;
        std::string capturedState;
        if (turningOff)
            if (const auto* fx = studio.player().builtInEffect (effectId))
                capturedState = fx->saveState();
        edit ([turningOff, capturedState] (model::Effect& e)
        {
            e.params["learn"] = turningOff ? 0.0f : 1.0f;
            if (turningOff && ! capturedState.empty())
                e.pluginState = model::SharedBlob (capturedState);
        }, true);
    }

    void MrDenoiseView::cancelLearnNoise()
    {
        if (auto* fx = studio.player().builtInEffect (effectId))
            dsp::mrDenoise::cancelLearn (*fx);
        edit ([] (model::Effect& e) { e.params["learn"] = 0.0f; }, false);
    }

    void MrDenoiseView::resetNoiseProfile()
    {
        if (auto* fx = studio.player().builtInEffect (effectId))
        {
            dsp::mrDenoise::clearProfile (*fx);
            dsp::mrDenoise::setDetectionMode (*fx, dsp::mrDenoise::DetectionMode::manual);
        }
        uiDetectionMode = dsp::mrDenoise::DetectionMode::manual;
        holdActive = false;
        holdBtn->setActive (false);
        holdBtn->setButtonText ("Hold");
        edit ([] (model::Effect& e)
        {
            e.params["learn"] = 0.0f;
            e.params["noiseOnly"] = 0.0f;
            e.pluginState.clear();
        }, true);
    }

    void MrDenoiseView::toggleNoiseOnly()
    {
        const float next = cachedParams[dsp::mrDenoise::noiseOnlyIndex] >= 0.5f ? 0.0f : 1.0f;
        setParamSingleCheckpoint (dsp::mrDenoise::noiseOnlyIndex, next);
    }

    void MrDenoiseView::resetSelectedBiasCurve()
    {
        const int baseIdx = biasMode == 0 ? dsp::mrDenoise::threshBias0Index : dsp::mrDenoise::redBias0Index;
        const auto& specs = dsp::mrDenoise::specs();
        edit ([baseIdx, &specs] (model::Effect& e)
        {
            for (int j = 0; j < numBiasBands; ++j)
                e.params[specs[static_cast<size_t> (baseIdx + j)].id] = 0.0f;
        }, true);
    }

    void MrDenoiseView::initParameters()
    {
        const auto& specs = dsp::mrDenoise::specs();
        edit ([&specs] (model::Effect& e)
        {
            for (const auto& sp : specs)
                e.params[sp.id] = sp.defaultValue;
        }, true);
    }

    void MrDenoiseView::cycleRoutingMode()
    {
        if (monoBus)
        {
            studio.setMessage ("Mr Denoise: Mid and Side routing require a stereo bus.");
            return;
        }
        const int cur = std::clamp (juce::roundToInt (cachedParams[dsp::mrDenoise::routeIndex]), 0, 2);
        const int next = (cur + 1) % 3;
        setParamSingleCheckpoint (dsp::mrDenoise::routeIndex, static_cast<float> (next));
    }

    void MrDenoiseView::setHelpOpen (bool open)
    {
        if (helpOverlay == nullptr)
            return;
        if (open)
        {
            if (curveEditOverlay != nullptr) curveEditOverlay->setVisible (false);
            if (savePresetOverlay != nullptr) savePresetOverlay->setVisible (false);
            helpOverlay->setBounds (getLocalBounds());
            helpOverlay->setVisible (true);
            helpOverlay->toFront (true);
            helpOverlay->grabKeyboardFocus();
        }
        else
        {
            helpOverlay->setVisible (false);
        }
        repaint();
    }

    bool MrDenoiseView::isHelpOpen() const noexcept
    {
        return helpOverlay != nullptr && helpOverlay->isVisible();
    }

    std::unique_ptr<juce::Component> MrDenoiseView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-denoise");
        if (guide == nullptr)
            return nullptr;
        auto overlay = std::make_unique<HelpOverlay> ([] {}, guide);
        overlay->setSize (std::max (280, width), std::max (200, height));
        overlay->resized();
        return overlay;
    }

    void MrDenoiseView::setCurveEditorOpen (bool open)
    {
        if (curveEditOverlay == nullptr)
            return;
        if (open)
        {
            if (helpOverlay != nullptr) helpOverlay->setVisible (false);
            if (savePresetOverlay != nullptr) savePresetOverlay->setVisible (false);
            curveEditOverlay->loadFromOwner();
            curveEditOverlay->setBounds (getLocalBounds());
            curveEditOverlay->setVisible (true);
            curveEditOverlay->toFront (true);
        }
        else
        {
            curveEditOverlay->setVisible (false);
        }
        repaint();
    }

    bool MrDenoiseView::isCurveEditorOpen() const noexcept
    {
        return curveEditOverlay != nullptr && curveEditOverlay->isVisible();
    }

    void MrDenoiseView::openSavePresetOverlay()
    {
        if (savePresetOverlay == nullptr)
            return;
        if (helpOverlay != nullptr) helpOverlay->setVisible (false);
        if (curveEditOverlay != nullptr) curveEditOverlay->setVisible (false);
        savePresetOverlay->setBounds (getLocalBounds());
        savePresetOverlay->open();
    }

    void MrDenoiseView::deleteCurrentUserPreset()
    {
        if (! currentPresetIsUser || ! currentUserPresetFile.existsAsFile())
            return;
        const auto deletedName = currentPresetLabel();
        (void) currentUserPresetFile.deleteFile();
        currentPresetIsUser = false;
        currentUserPresetFile = juce::File();
        if (chrome != nullptr)
            chrome->refreshFromModel();
        updateUserPresetDeleteState();
        studio.setMessage ("Deleted user preset: " + deletedName);
    }

    void MrDenoiseView::updateUserPresetDeleteState()
    {
        currentPresetIsUser = false;
        currentUserPresetFile = juce::File();
        if (chrome != nullptr)
        {
            const auto curLabel = chrome->currentPresetLabel();
            const auto userList = effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrDenoise);
            for (const auto& up : userList)
            {
                if (up.name == curLabel && up.file.existsAsFile())
                {
                    currentPresetIsUser = true;
                    currentUserPresetFile = up.file;
                    break;
                }
            }
        }
        if (deletePresetBtn != nullptr)
            deletePresetBtn->setEnabled (currentPresetIsUser);
    }

    // =========================================================================
    // Test / PluginChrome forwarding helpers
    // =========================================================================
    void MrDenoiseView::setReducedMotionOverride (std::optional<bool> state)
    {
        reducedMotionOverride = state;
        updateTimerState();
    }

    bool MrDenoiseView::isReducedMotionActive() const noexcept
    {
        return reducedMotionOverride.has_value() ? *reducedMotionOverride : setup::reducedMotionEnabled();
    }

    void MrDenoiseView::setMonoBusForTest (bool mono)
    {
        monoBus = mono;
        if (monoBus && cachedParams[dsp::mrDenoise::routeIndex] != 0.0f)
            setParamSingleCheckpoint (dsp::mrDenoise::routeIndex, 0.0f);
        if (routeBtn != nullptr)
            routeBtn->setEnabled (! monoBus);
        repaint();
    }

    void MrDenoiseView::injectTelemetryForTest (const dsp::mrDenoise::Telemetry& snapshot)
    {
        injectedTel = snapshot;
        liveTel = snapshot;
        dispInMag = snapshot.inputMag;
        dispOutMag = snapshot.outputMag;
        dispInPeakDbL = snapshot.inPeakDbL;
        dispInPeakDbR = snapshot.inPeakDbR;
        dispOutPeakDbL = snapshot.outPeakDbL;
        dispOutPeakDbR = snapshot.outPeakDbR;
        dispAttenDb = snapshot.avgAttenuationDb;
        uiDetectionMode = snapshot.detectionMode;
        manualModeBtn->setActive (uiDetectionMode == dsp::mrDenoise::DetectionMode::manual);
        autoModeBtn->setActive (uiDetectionMode == dsp::mrDenoise::DetectionMode::autoDetect);
        freezeModeBtn->setActive (uiDetectionMode == dsp::mrDenoise::DetectionMode::freeze);
        repaint();
    }

    void MrDenoiseView::clearInjectedTelemetryForTest()
    {
        injectedTel.reset();
        repaint();
    }

    void MrDenoiseView::selectBank (int bankIndex) { if (chrome != nullptr) chrome->selectBank (bankIndex); }
    void MrDenoiseView::copyActiveBankToOther() { if (chrome != nullptr) chrome->copyActiveBankToOther(); }
    void MrDenoiseView::restoreActiveBankToPreset() { if (chrome != nullptr) chrome->restoreActiveBankToPreset(); }
    int MrDenoiseView::activeBankIndex() const noexcept { return chrome != nullptr ? chrome->activeBankIndex() : 0; }
    void MrDenoiseView::setControlsDrawerOpen (bool open) { if (chrome != nullptr) chrome->setControlsDrawerOpen (open); }
    bool MrDenoiseView::isControlsDrawerOpen() const noexcept { return chrome != nullptr && chrome->isControlsDrawerOpen(); }
    int MrDenoiseView::controlsDrawerParamCount() const noexcept { return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0; }
    juce::String MrDenoiseView::currentPresetLabel() const { return chrome != nullptr ? chrome->currentPresetLabel() : "Default"; }

    void MrDenoiseView::beginStrengthDrag() { beginParamGesture (dsp::mrDenoise::reductionDbIndex); }
    void MrDenoiseView::updateStrengthDrag (float reductionDb) { updateParamDuringGesture (dsp::mrDenoise::reductionDbIndex, reductionDb); }
    void MrDenoiseView::endStrengthDrag() { endParamGesture (dsp::mrDenoise::reductionDbIndex); }

    void MrDenoiseView::beginBiasDrag (int bandIndex)
    {
        draggingBiasBand = std::clamp (bandIndex, 0, numBiasBands - 1);
        const int baseIdx = biasMode == 0 ? dsp::mrDenoise::threshBias0Index : dsp::mrDenoise::redBias0Index;
        beginParamGesture (baseIdx + draggingBiasBand);
        repaint();
    }

    void MrDenoiseView::updateBiasDrag (int bandIndex, float dbValue)
    {
        const int b = std::clamp (bandIndex, 0, numBiasBands - 1);
        const int baseIdx = biasMode == 0 ? dsp::mrDenoise::threshBias0Index : dsp::mrDenoise::redBias0Index;
        updateParamDuringGesture (baseIdx + b, dbValue);
    }

    void MrDenoiseView::endBiasDrag()
    {
        if (draggingBiasBand >= 0)
        {
            const int baseIdx = biasMode == 0 ? dsp::mrDenoise::threshBias0Index : dsp::mrDenoise::redBias0Index;
            endParamGesture (baseIdx + draggingBiasBand);
            draggingBiasBand = -1;
            repaint();
        }
    }

    void MrDenoiseView::triggerTimerTickForTest() { timerCallback(); }

    double MrDenoiseView::hostSampleRate() const noexcept
    {
        const auto& t = injectedTel.has_value() ? *injectedTel : liveTel;
        return (std::isfinite (t.sampleRate) && t.sampleRate >= 22050.0) ? t.sampleRate : 48000.0;
    }

    // =========================================================================
    // Refresh, Visibility, Timer & Keyboard
    // =========================================================================
    void MrDenoiseView::projectChanged()
    {
        refresh();
    }

    void MrDenoiseView::lookAndFeelChanged()
    {
        repaint();
    }

    void MrDenoiseView::visibilityChanged()
    {
        updateTimerState();
    }

    void MrDenoiseView::updateTimerState()
    {
        if (! isVisible())
        {
            stopTimer();
            return;
        }
        const int hz = isReducedMotionActive() ? 10 : 25;
        startTimerHz (hz);
    }

    void MrDenoiseView::syncControlVisibility()
    {
        biasOverlay->setVisible (detailMode);
        strengthSlider->setVisible (! detailMode);
        for (auto& st : strengthStops)
            st->setVisible (! detailMode);

        biasThreshBtn->setVisible (detailMode);
        biasRedBtn->setVisible (detailMode);
        biasResetBtn->setVisible (detailMode);
        biasEditBtn->setVisible (detailMode);
        deHissToggleBtn->setVisible (detailMode);
        routeBtn->setVisible (detailMode);

        for (auto& d : quickDials)  d->setVisible (! detailMode);
        for (auto& d : detailDials) d->setVisible (detailMode);

        quickTabBtn->setActive (! detailMode);
        detailTabBtn->setActive (detailMode);
    }

    void MrDenoiseView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        const auto& specs = dsp::mrDenoise::specs();
        for (size_t i = 0; i < static_cast<size_t> (numParams); ++i)
        {
            const auto it = e->params.find (specs[i].id);
            cachedParams[i] = (it != e->params.end() && std::isfinite (it->second))
                ? std::clamp (it->second, specs[i].min, specs[i].max)
                : specs[i].defaultValue;
        }

        bypassed = e->bypassed;
        if (chrome != nullptr)
            chrome->refreshFromModel();

        const bool isLearning = cachedParams[dsp::mrDenoise::learnIndex] >= 0.5f;
        const bool isNoiseOnly = cachedParams[dsp::mrDenoise::noiseOnlyIndex] >= 0.5f;
        const bool isHissOn = cachedParams[dsp::mrDenoise::hissOnIndex] >= 0.5f;
        const bool isCoreOn = cachedParams[dsp::mrDenoise::coreEnableIndex] >= 0.5f;
        const float redDb = cachedParams[dsp::mrDenoise::reductionDbIndex];

        learnBtn->setActive (isLearning);
        learnBtn->setTone (isLearning ? PillBtn::Tone::rose : PillBtn::Tone::accent);
        learnBtn->setButtonText (isLearning ? "Stop learn" : "Learn noise");
        cancelLearnBtn->setVisible (isLearning);

        noiseOnlyBtn->setActive (isNoiseOnly);
        legendOutBtn->setButtonText (isNoiseOnly ? "Noise only" : "Output");

        deHissToggleBtn->setActive (isHissOn);
        routeBtn->setButtonText (formatParamValue (dsp::mrDenoise::routeIndex, cachedParams[dsp::mrDenoise::routeIndex]));
        routeBtn->setEnabled (! monoBus);

        denoiserStageBtn->setActive (isCoreOn);

        for (int j = 0; j < 5; ++j)
            strengthStops[static_cast<size_t> (j)]->setActive (std::abs (redDb - static_cast<float> (j * 6)) < 0.15f);

        for (auto* btn : { legendInBtn.get(), legendOutBtn.get(), legendThreshBtn.get(),
                           logBtn.get(), linBtn.get(), holdBtn.get(),
                           biasThreshBtn.get(), biasRedBtn.get(), biasResetBtn.get(), biasEditBtn.get(),
                           deHissToggleBtn.get(), routeBtn.get(), quickTabBtn.get(), detailTabBtn.get(),
                           manualModeBtn.get(), autoModeBtn.get(), freezeModeBtn.get(),
                           learnBtn.get(), cancelLearnBtn.get(), resetProfBtn.get(), noiseOnlyBtn.get(),
                           initBtn.get(), savePresetBtn.get(), deletePresetBtn.get(), helpBtn.get(), denoiserStageBtn.get() })
        {
            if (btn != nullptr)
                btn->setBypassed (bypassed);
        }

        if (const auto* fx = studio.player().builtInEffect (effectId))
            uiDetectionMode = dsp::mrDenoise::detectionMode (*fx);
        manualModeBtn->setActive (uiDetectionMode == dsp::mrDenoise::DetectionMode::manual);
        autoModeBtn->setActive (uiDetectionMode == dsp::mrDenoise::DetectionMode::autoDetect);
        freezeModeBtn->setActive (uiDetectionMode == dsp::mrDenoise::DetectionMode::freeze);

        updateUserPresetDeleteState();
        resized();
        repaint();
    }

    void MrDenoiseView::timerCallback()
    {
        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        if (injectedTel.has_value())
            return;

        if (const auto* fx = studio.player().builtInEffect (effectId))
            liveTel = dsp::mrDenoise::readTelemetry (*fx);

        const bool hasNewFrame = (liveTel.frameCounter != lastSeenFrameCounter && liveTel.frameCounter > 0);
        if (hasNewFrame)
        {
            lastSeenFrameCounter = liveTel.frameCounter;
            idleTicksSinceFrame = 0;
        }
        else
        {
            ++idleTicksSinceFrame;
        }

        if (holdActive)
            return;

        const bool decayingToIdle = (! hasNewFrame && idleTicksSinceFrame > 3);
        const float specSmooth = isReducedMotionActive() ? 0.50f : 0.35f;
        const float meterDecay = isReducedMotionActive() ? 5.0f : 2.8f;

        if (decayingToIdle)
        {
            for (size_t k = 0; k < static_cast<size_t> (dsp::mrDenoise::numBins); ++k)
            {
                dispInMag[k] *= 0.72f;
                dispOutMag[k] *= 0.72f;
                if (dispInMag[k] < 1.0e-5f) dispInMag[k] = 0.0f;
                if (dispOutMag[k] < 1.0e-5f) dispOutMag[k] = 0.0f;
            }
            dispInPeakDbL  = std::max (-120.0f, dispInPeakDbL - meterDecay);
            dispInPeakDbR  = std::max (-120.0f, dispInPeakDbR - meterDecay);
            dispOutPeakDbL = std::max (-120.0f, dispOutPeakDbL - meterDecay);
            dispOutPeakDbR = std::max (-120.0f, dispOutPeakDbR - meterDecay);
            dispAttenDb *= 0.75f;
            if (std::abs (dispAttenDb) < 0.05f) dispAttenDb = 0.0f;
        }
        else
        {
            for (size_t k = 0; k < static_cast<size_t> (dsp::mrDenoise::numBins); ++k)
            {
                const float inT = liveTel.inputMag[k];
                const float outT = liveTel.outputMag[k];
                dispInMag[k]  = (inT > dispInMag[k])   ? (dispInMag[k]  + (inT  - dispInMag[k])  * 0.65f) : (dispInMag[k]  + (inT  - dispInMag[k])  * specSmooth);
                dispOutMag[k] = (outT > dispOutMag[k]) ? (dispOutMag[k] + (outT - dispOutMag[k]) * 0.65f) : (dispOutMag[k] + (outT - dispOutMag[k]) * specSmooth);
            }
            auto trackPeak = [meterDecay] (float cur, float target) noexcept
            {
                return target >= cur ? target : std::max (target, cur - meterDecay);
            };
            dispInPeakDbL  = trackPeak (dispInPeakDbL,  liveTel.inPeakDbL);
            dispInPeakDbR  = trackPeak (dispInPeakDbR,  liveTel.inPeakDbR);
            dispOutPeakDbL = trackPeak (dispOutPeakDbL, liveTel.outPeakDbL);
            dispOutPeakDbR = trackPeak (dispOutPeakDbR, liveTel.outPeakDbR);
            dispAttenDb = liveTel.avgAttenuationDb;
        }

        // Update learning elapsed text when learning is active
        if (liveTel.learning)
            learnBtn->setButtonText ("Stop (" + juce::String (liveTel.learningElapsedSec, 1) + "s)");

        const bool showAutoPrompt = liveTel.autoCandidateReady && ! bypassed;
        if (acceptAutoBtn->isVisible() != showAutoPrompt)
        {
            acceptAutoBtn->setVisible (showAutoPrompt);
            dismissAutoBtn->setVisible (showAutoPrompt);
            resized();
        }

        repaint();
    }

    void MrDenoiseView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    bool MrDenoiseView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey)
        {
            if (isHelpOpen()) { setHelpOpen (false); return true; }
            if (isCurveEditorOpen()) { setCurveEditorOpen (false); return true; }
            if (savePresetOverlay != nullptr && savePresetOverlay->isVisible()) { savePresetOverlay->setVisible (false); return true; }
        }
        return false;
    }

    // =========================================================================
    // Layout (exact 960x508 proportions scaled cleanly 50%..200%)
    // =========================================================================
    void MrDenoiseView::resized()
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->layout (getLocalBounds(), cs);

        const float sx = static_cast<float> (getWidth()) / static_cast<float> (baseWidth);
        const float sy = static_cast<float> (getHeight()) / static_cast<float> (baseHeight);
        auto rx = [sx, sy] (float x, float y, float w, float h) -> juce::Rectangle<int>
        {
            return { juce::roundToInt (x * sx), juce::roundToInt (y * sy),
                     std::max (12, juce::roundToInt (w * sx)), std::max (12, juce::roundToInt (h * sy)) };
        };

        // Spectrum header controls (y=86..112)
        legendInBtn->setBounds     (rx (212.0f, 84.0f, 82.0f, 28.0f));
        legendOutBtn->setBounds    (rx (302.0f, 84.0f, 106.0f, 28.0f));
        legendThreshBtn->setBounds (rx (414.0f, 84.0f, 118.0f, 28.0f));
        logBtn->setBounds          (rx (698.0f, 86.0f, 49.0f, 26.0f));
        linBtn->setBounds          (rx (751.0f, 86.0f, 48.0f, 26.0f));
        holdBtn->setBounds         (rx (809.0f, 86.0f, 64.0f, 26.0f));

        // Auto candidate accept/keep pills (shown only when autoCandidateReady)
        acceptAutoBtn->setBounds   (rx (878.0f, 86.0f, 34.0f, 26.0f));
        dismissAutoBtn->setBounds  (rx (914.0f, 86.0f, 28.0f, 26.0f));

        // Detail 9-point bias overlay inside upper portion of plot box (65..895, 117..188)
        biasOverlay->setBounds (rx (65.0f, 116.0f, 830.0f, 72.0f));

        // Middle strip (x=12..948, y=298..347)
        strengthSlider->setBounds (rx (128.0f, 303.0f, 612.0f, 24.0f));
        for (int j = 0; j < 5; ++j)
            strengthStops[static_cast<size_t> (j)]->setBounds (rx (139.0f + static_cast<float> (j) * 147.5f - 34.0f, 327.0f, 68.0f, 18.0f));

        biasThreshBtn->setBounds   (rx (68.0f,  309.0f, 102.0f, 27.0f));
        biasRedBtn->setBounds      (rx (176.0f, 309.0f, 102.0f, 27.0f));
        biasResetBtn->setBounds    (rx (287.0f, 309.0f,  64.0f, 27.0f));
        biasEditBtn->setBounds     (rx (359.0f, 309.0f,  61.0f, 27.0f));
        deHissToggleBtn->setBounds (rx (551.0f, 309.0f,  94.0f, 27.0f));
        routeBtn->setBounds        (rx (651.0f, 309.0f,  92.0f, 27.0f));

        quickTabBtn->setBounds     (rx (766.0f, 307.0f,  81.0f, 31.0f));
        detailTabBtn->setBounds    (rx (852.0f, 307.0f,  81.0f, 31.0f));

        // Bottom-left Capture card (x=12..328, y=354..456)
        manualModeBtn->setBounds (rx (24.0f,  365.0f, 94.0f, 26.0f));
        autoModeBtn->setBounds   (rx (122.0f, 365.0f, 94.0f, 26.0f));
        freezeModeBtn->setBounds (rx (220.0f, 365.0f, 94.0f, 26.0f));

        const bool isLearning = cachedParams[dsp::mrDenoise::learnIndex] >= 0.5f;
        if (isLearning)
        {
            learnBtn->setBounds       (rx (24.0f,  400.0f, 86.0f, 43.0f));
            cancelLearnBtn->setBounds (rx (114.0f, 400.0f, 49.0f, 43.0f));
        }
        else
        {
            learnBtn->setBounds (rx (24.0f, 400.0f, 139.0f, 43.0f));
        }
        resetProfBtn->setBounds (rx (169.0f, 400.0f, 63.0f, 43.0f));
        noiseOnlyBtn->setBounds (rx (238.0f, 400.0f, 76.0f, 43.0f));

        // Bottom-right Knobs card (x=336..948, y=354..456)
        for (int i = 0; i < 4; ++i)
        {
            const float cx = 411.0f + static_cast<float> (i) * 151.0f;
            quickDials[static_cast<size_t> (i)]->setBounds (rx (cx - 56.0f, 359.0f, 112.0f, 92.0f));
        }
        for (int i = 0; i < 6; ++i)
        {
            const float cx = 389.0f + static_cast<float> (i) * 100.0f;
            detailDials[static_cast<size_t> (i)]->setBounds (rx (cx - 48.0f, 359.0f, 96.0f, 92.0f));
        }

        // Footer custom strip cleanly aligned with PluginChrome footer buttons
        const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * sy));
        const int footY = getHeight() - footH - std::max (2, juce::roundToInt (6.0f * sy));
        const int btnH = std::clamp (juce::roundToInt (28.0f * sy), 18, 32);
        const int btnY = footY + (footH - btnH) / 2;

        const int controlsRight = std::max (8, juce::roundToInt (12.0f * sx)) + std::clamp (juce::roundToInt (136.0f * sx), 88, 170);
        const int gripSz = std::clamp (juce::roundToInt (20.0f * sy), 14, 24);
        const int zoomW = std::clamp (juce::roundToInt (56.0f * sx), 42, 72);
        const int zoomLeft = getWidth() - std::max (8, juce::roundToInt (12.0f * sx)) - gripSz - zoomW - 8;

        const bool compact = (cs < 0.72f);
        auto placeFoot = [btnY, btnH] (juce::Component& c, int x, int w) { c.setBounds (x, btnY, std::max (18, w), btnH); };

        int cursor = controlsRight + std::max (5, juce::roundToInt (10.0f * sx));
        const int initW = std::max (26, juce::roundToInt (40.0f * sx));
        placeFoot (*initBtn, cursor, initW);
        cursor += initW + std::max (2, juce::roundToInt (6.0f * sx));

        const int saveW = std::max (42, juce::roundToInt (64.0f * sx));
        placeFoot (*savePresetBtn, cursor, saveW);
        cursor += saveW + std::max (2, juce::roundToInt (4.0f * sx));

        const int delW = std::max (36, juce::roundToInt (54.0f * sx));
        placeFoot (*deletePresetBtn, cursor, delW);

        // Right-aligned footer block before Zoom: Help, Denoiser, Input trim
        const int trimW = std::clamp (juce::roundToInt (112.0f * sx), 62, 168);
        const int denW  = std::clamp (juce::roundToInt (86.0f * sx),  50, 128);
        const int helpW = std::clamp (juce::roundToInt (66.0f * sx),  42, 100);
        const int gap   = std::max (3, juce::roundToInt (8.0f * sx));

        const int trimX = zoomLeft - trimW - gap * 2;
        const int denX  = trimX - denW - gap;
        const int helpX = denX - helpW - gap;

        placeFoot (*helpBtn, helpX, helpW);
        placeFoot (*denoiserStageBtn, denX, denW);
        placeFoot (*inputTrimPill, trimX, trimW);

        if (helpOverlay != nullptr && helpOverlay->isVisible())
            helpOverlay->setBounds (getLocalBounds());
        if (curveEditOverlay != nullptr && curveEditOverlay->isVisible())
            curveEditOverlay->setBounds (getLocalBounds());
        if (savePresetOverlay != nullptr && savePresetOverlay->isVisible())
            savePresetOverlay->setBounds (getLocalBounds());
    }

    // =========================================================================
    // Painting
    // =========================================================================
    void MrDenoiseView::paintStereoMeter (juce::Graphics& g,
                                          juce::Rectangle<float> bounds,
                                          const juce::String& label,
                                          float peakDbL,
                                          float peakDbR,
                                          float s,
                                          float dimAlpha) const
    {
        const float cx = bounds.getCentreX();
        g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::clamp (10.8f * s, 7.5f, 14.0f), Weight::semibold));
        g.drawFittedText (label, juce::Rectangle<int> (juce::roundToInt (bounds.getX()),
                                                       juce::roundToInt (bounds.getY()),
                                                       juce::roundToInt (bounds.getWidth()),
                                                       std::max (11, juce::roundToInt (15.0f * s))),
                          juce::Justification::centred, 1);

        const float barTop = bounds.getY() + 18.0f * s;
        const float barBot = bounds.getBottom() - 20.0f * s;
        const float barH = std::max (20.0f, barBot - barTop);
        const float barW = std::max (4.0f, 8.0f * s);
        const float barGap = std::max (1.5f, 2.0f * s);

        juce::ColourGradient vuGrad (colour::meterHigh.withMultipliedAlpha (dimAlpha), 0.0f, barTop,
                                     colour::meterLow.withMultipliedAlpha (dimAlpha),  0.0f, barBot, false);
        vuGrad.addColour (0.28, colour::meterMid.withMultipliedAlpha (dimAlpha));
        vuGrad.addColour (0.58, colour::meterLow.withMultipliedAlpha (dimAlpha));

        const float peaks[2] = { peakDbL, peakDbR };
        for (int ch = 0; ch < 2; ++ch)
        {
            const float bx = cx - barW - barGap * 0.5f + static_cast<float> (ch) * (barW + barGap);
            const auto barRect = juce::Rectangle<float> (bx, barTop, barW, barH);
            g.setGradientFill (vuGrad);
            g.fillRoundedRectangle (barRect, 2.0f);

            const float norm = std::clamp (1.0f + peaks[ch] / std::abs (kMeterMinDb), 0.0f, 1.0f);
            const float maskH = barH * (1.0f - norm);
            if (maskH > 0.5f)
            {
                g.setColour (colour::canvas);
                g.fillRect (bx, barTop, barW, maskH);
            }

            // Segmented dividers
            g.setColour (colour::canvas);
            const float step = std::max (2.5f, 4.0f * s);
            for (float y = barTop + step; y < barBot; y += step)
                g.drawHorizontalLine (juce::roundToInt (y), bx, bx + barW);
        }

        const float maxPeak = std::max (peakDbL, peakDbR);
        g.setColour (readableToneColour (tealColour()).withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::clamp (11.2f * s, 7.5f, 14.5f)));
        g.drawFittedText (formatDbReadout (maxPeak, false),
                          juce::Rectangle<int> (juce::roundToInt (bounds.getX() - 4.0f * s),
                                                juce::roundToInt (barBot + 3.0f * s),
                                                juce::roundToInt (bounds.getWidth() + 8.0f * s),
                                                std::max (11, juce::roundToInt (16.0f * s))),
                          juce::Justification::centred, 1, 0.7f);
    }

    void MrDenoiseView::paintSpectrumDeck (juce::Graphics& g, float sx, float sy, float s) const
    {
        const float dimAlpha = bypassed ? 0.45f : 1.0f;
        const auto& tel = holdActive ? heldTel : (injectedTel.has_value() ? *injectedTel : liveTel);
        const auto& inSpec = holdActive ? heldTel.inputMag : dispInMag;
        const auto& outSpec = holdActive ? heldTel.outputMag : dispOutMag;
        const auto& thSpec = tel.thresholdMag;

        const float inPkL  = holdActive ? heldTel.inPeakDbL  : dispInPeakDbL;
        const float inPkR  = holdActive ? heldTel.inPeakDbR  : dispInPeakDbR;
        const float outPkL = holdActive ? heldTel.outPeakDbL : dispOutPeakDbL;
        const float outPkR = holdActive ? heldTel.outPeakDbR : dispOutPeakDbR;
        const float atten  = bypassed ? 0.0f : (holdActive ? heldTel.avgAttenuationDb : dispAttenDb);

        // Card container (12, 77, 936, 214)
        drawPaneCard (g, { 12.0f * sx, 77.0f * sy, 936.0f * sx, 214.0f * sy }, s);

        // Status dot + profile state + duration
        const bool isLearning = cachedParams[dsp::mrDenoise::learnIndex] >= 0.5f || tel.learning;
        juce::Colour dotCol = colour::textDim;
        juce::String statusTitle;
        juce::String statusSub;
        if (isLearning)
        {
            dotCol = roseColour();
            statusTitle = "Learning...";
            statusSub = juce::String (tel.learningElapsedSec, 2) + " s";
        }
        else if (tel.autoCandidateReady)
        {
            dotCol = colour::warning;
            statusTitle = "Auto candidate";
            statusSub = "Accept?";
        }
        else if (! tel.learned)
        {
            dotCol = tel.autoWaiting ? colour::warning : colour::textDim;
            statusTitle = tel.autoWaiting ? "Auto waiting" : "Profile empty";
            statusSub = tel.autoWaiting ? "Quiet gap" : "";
        }
        else
        {
            dotCol = tealColour();
            if (uiDetectionMode == dsp::mrDenoise::DetectionMode::autoDetect)
                statusTitle = "Auto profile";
            else if (uiDetectionMode == dsp::mrDenoise::DetectionMode::freeze)
                statusTitle = "Frozen profile";
            else
                statusTitle = "Manual profile";
            statusSub = juce::String (tel.profileDurationSec, 2) + " s";
        }

        const float dotR = std::max (2.5f, 4.0f * s);
        g.setColour (dotCol.withMultipliedAlpha (dimAlpha));
        g.fillEllipse (29.0f * sx - dotR, 99.0f * sy - dotR, dotR * 2.0f, dotR * 2.0f);

        g.setColour (colour::text.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::clamp (12.8f * s, 8.2f, 16.5f), Weight::semibold));
        g.drawFittedText (statusTitle,
                          juce::Rectangle<int> (juce::roundToInt (41.0f * sx), juce::roundToInt (87.0f * sy),
                                                juce::roundToInt (92.0f * sx), juce::roundToInt (22.0f * sy)),
                          juce::Justification::centredLeft, 1, 0.68f);

        if (statusSub.isNotEmpty())
        {
            g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
            g.setFont (monoFont (std::clamp (11.0f * s, 7.2f, 14.5f)));
            g.drawFittedText (statusSub,
                              juce::Rectangle<int> (juce::roundToInt (138.0f * sx), juce::roundToInt (88.0f * sy),
                                                    juce::roundToInt (68.0f * sx), juce::roundToInt (20.0f * sy)),
                              juce::Justification::centredLeft, 1, 0.68f);
        }

        // ATTEN readout
        g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::clamp (11.3f * s, 7.5f, 14.5f), Weight::semibold));
        g.drawFittedText ("ATTEN",
                          juce::Rectangle<int> (juce::roundToInt (548.0f * sx), juce::roundToInt (88.0f * sy),
                                                juce::roundToInt (52.0f * sx), juce::roundToInt (20.0f * sy)),
                          juce::Justification::centredLeft, 1);

        const float cleanAtten = (std::abs (atten) < 0.05f) ? 0.0f : atten;
        g.setColour (readableToneColour (tealColour()).withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::clamp (13.8f * s, 8.5f, 17.5f)));
        g.drawFittedText (juce::String (cleanAtten, 1) + " dB",
                          juce::Rectangle<int> (juce::roundToInt (600.0f * sx), juce::roundToInt (87.0f * sy),
                                                juce::roundToInt (86.0f * sx), juce::roundToInt (22.0f * sy)),
                          juce::Justification::centredRight, 1, 0.75f);

        // HELD badge (only when Hold is active; zero DEMO badge in native plug-in!)
        if (holdActive && ! tel.autoCandidateReady)
        {
            g.setColour (readableToneColour (tealColour()).withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::clamp (11.0f * s, 7.5f, 14.0f), Weight::semibold));
            g.drawFittedText ("HELD",
                              juce::Rectangle<int> (juce::roundToInt (878.0f * sx), juce::roundToInt (88.0f * sy),
                                                    juce::roundToInt (58.0f * sx), juce::roundToInt (20.0f * sy)),
                              juce::Justification::centred, 1);
        }

        // Stereo IN & OUT meters
        paintStereoMeter (g, { 22.0f * sx, 118.0f * sy, 34.0f * sx, 168.0f * sy }, "IN",  inPkL,  inPkR,  s, dimAlpha);
        paintStereoMeter (g, { 902.0f * sx, 118.0f * sy, 34.0f * sx, 168.0f * sy }, "OUT", outPkL, outPkR, s, dimAlpha);

        // Plot container (65, 115, 830, 168)
        const auto plotBox = juce::Rectangle<float> (65.0f * sx, 115.0f * sy, 830.0f * sx, 168.0f * sy);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plotBox, std::clamp (7.0f * s, 4.0f, 10.0f));
        g.setColour (cardHairline());
        g.drawRoundedRectangle (plotBox.reduced (0.5f), std::clamp (7.0f * s, 4.0f, 10.0f), 1.0f);

        // Spectrum coordinate box
        const float pLeft  = 108.0f * sx;
        const float pRight = 862.0f * sx;
        const float pTop   = (detailMode ? 193.0f : 126.0f) * sy;
        const float pBot   = 263.0f * sy;
        const double sr    = hostSampleRate();
        const float maxF   = static_cast<float> (std::min (static_cast<double> (kSpecMaxFreq), sr * 0.5));

        auto dbToY = [pTop, pBot] (float db) noexcept -> float
        {
            const float norm = std::clamp (-db / 100.0f, 0.0f, 1.0f);
            return pTop + (pBot - pTop) * norm;
        };

        // Horizontal dBFS gridlines + labels
        const int dbStep = detailMode ? 50 : 20;
        g.setFont (font (std::clamp (10.8f * s, 7.5f, 14.0f), Weight::medium));
        for (int db = 0; db >= -100; db -= dbStep)
        {
            const float y = dbToY (static_cast<float> (db));
            g.setColour (gridLineColour().withMultipliedAlpha (dimAlpha));
            g.drawHorizontalLine (juce::roundToInt (y), pLeft, pRight);
            g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
            g.drawFittedText (juce::String (db),
                              juce::Rectangle<int> (juce::roundToInt (68.0f * sx), juce::roundToInt (y - 7.0f * sy),
                                                    juce::roundToInt (32.0f * sx), std::max (10, juce::roundToInt (14.0f * sy))),
                              juce::Justification::centredRight, 1, 0.75f);
        }

        // Vertical frequency gridlines + labels
        const std::vector<float> logFreqs { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f, 20000.0f };
        const std::vector<float> linFreqs { 50.0f, 2000.0f, 4000.0f, 6000.0f, 8000.0f, 10000.0f, 12000.0f, 14000.0f, 16000.0f, 18000.0f, 20000.0f };
        const auto& freqs = linearAxis ? linFreqs : logFreqs;

        for (float f : freqs)
        {
            if (f > maxF * 1.001f)
                continue;
            const float x = freqToPlotX (f, linearAxis, maxF, pLeft, pRight);
            g.setColour (gridLineColour().withMultipliedAlpha (dimAlpha));
            g.drawLine (x, pTop, x, pBot, 1.0f);
            g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
            const juce::String fl = (f < 1000.0f) ? juce::String (juce::roundToInt (f))
                                                  : (juce::String (juce::roundToInt (f / 1000.0f)) + "k");
            g.drawFittedText (fl,
                              juce::Rectangle<int> (juce::roundToInt (x - 18.0f * sx), juce::roundToInt (266.0f * sy),
                                                    std::max (18, juce::roundToInt (36.0f * sx)), std::max (10, juce::roundToInt (15.0f * sy))),
                              juce::Justification::centred, 1, 0.75f);
        }

        // Unit labels ("dBFS" and "Hz")
        g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::clamp (9.8f * s, 6.8f, 13.0f), Weight::medium));
        g.drawFittedText ("dBFS",
                          juce::Rectangle<int> (juce::roundToInt (69.0f * sx), juce::roundToInt (266.0f * sy),
                                                juce::roundToInt (28.0f * sx), std::max (10, juce::roundToInt (15.0f * sy))),
                          juce::Justification::centredLeft, 1, 0.68f);
        g.drawFittedText ("Hz",
                          juce::Rectangle<int> (juce::roundToInt (876.0f * sx), juce::roundToInt (266.0f * sy),
                                                juce::roundToInt (18.0f * sx), std::max (10, juce::roundToInt (15.0f * sy))),
                          juce::Justification::centredLeft, 1, 0.68f);

        // Plot Input (0), Output/NoiseOnly (1), and Threshold (2) traces
        auto buildTracePath = [&] (const std::array<float, dsp::mrDenoise::numBins>& magArr) -> juce::Path
        {
            juce::Path p;
            constexpr int pts = 260;
            for (int k = 0; k <= pts; ++k)
            {
                const float u = static_cast<float> (k) / static_cast<float> (pts);
                const float f = linearAxis
                    ? (kSpecMinFreq + (maxF - kSpecMinFreq) * u)
                    : (kSpecMinFreq * std::pow (maxF / kSpecMinFreq, u));
                const float binF = std::clamp (static_cast<float> (static_cast<double> (f) * dsp::mrDenoise::fftSize / sr),
                                               0.0f, static_cast<float> (dsp::mrDenoise::numBins - 2));
                const int b0 = static_cast<int> (binF);
                const float frac = binF - static_cast<float> (b0);
                const float m = magArr[static_cast<size_t> (b0)] * (1.0f - frac)
                              + magArr[static_cast<size_t> (b0 + 1)] * frac;
                const float x = pLeft + (pRight - pLeft) * u;
                const float y = dbToY (magToPlotDb (m));
                if (k == 0) p.startNewSubPath (x, y);
                else        p.lineTo (x, y);
            }
            return p;
        };

        {
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (juce::Rectangle<float> (pLeft, pTop, pRight - pLeft, pBot - pTop).toNearestInt());

            // 1. Input trace (dashed + subtle fill)
            if (showTrace[0])
            {
                const auto pIn = buildTracePath (inSpec);
                juce::Path fill (pIn);
                fill.lineTo (pRight, pBot);
                fill.lineTo (pLeft, pBot);
                fill.closeSubPath();
                juce::ColourGradient ig (colour::text.withAlpha (0.12f * dimAlpha), 0.0f, pTop,
                                         colour::text.withAlpha (0.015f * dimAlpha), 0.0f, pBot, false);
                g.setGradientFill (ig);
                g.fillPath (fill);

                juce::Path dashed;
                const float pat[2] = { 4.0f * s, 3.0f * s };
                juce::PathStrokeType (std::max (1.0f, 1.45f * s)).createDashedStroke (dashed, pIn, pat, 2);
                g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
                g.fillPath (dashed);
            }

            // 2. Output / Noise-only trace (solid + mint fill)
            if (showTrace[1])
            {
                const auto pOut = buildTracePath (outSpec);
                juce::Path fill (pOut);
                fill.lineTo (pRight, pBot);
                fill.lineTo (pLeft, pBot);
                fill.closeSubPath();
                juce::ColourGradient og (tealColour().withAlpha (0.24f * dimAlpha), 0.0f, pTop,
                                         tealColour().withAlpha (0.02f * dimAlpha), 0.0f, pBot, false);
                g.setGradientFill (og);
                g.fillPath (fill);

                g.setColour (colour::text.withMultipliedAlpha (dimAlpha));
                g.strokePath (pOut, juce::PathStrokeType (std::max (1.2f, 1.55f * s),
                                                          juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // 3. Effective Threshold curve (solid rose; hidden when profile is empty)
            if (showTrace[2] && tel.learned)
            {
                const auto pTh = buildTracePath (thSpec);
                g.setColour (roseColour().withMultipliedAlpha (dimAlpha));
                g.strokePath (pTh, juce::PathStrokeType (std::max (1.5f, 2.0f * s),
                                                         juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
        }
    }

    void MrDenoiseView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->paint (g, getLocalBounds(), cs, true);

        const float sx = static_cast<float> (getWidth()) / static_cast<float> (baseWidth);
        const float sy = static_cast<float> (getHeight()) / static_cast<float> (baseHeight);
        const float s = std::min (sx, sy);
        const float dimAlpha = bypassed ? 0.45f : 1.0f;

        // 1. Upper Spectrum & Meters Card
        paintSpectrumDeck (g, sx, sy, s);

        // 2. Middle Strip Card (x=12..948, y=298..347)
        drawPaneCard (g, { 12.0f * sx, 298.0f * sy, 936.0f * sx, 49.0f * sy }, s);

        if (! detailMode)
        {
            g.setColour (colour::text.withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::clamp (13.2f * s, 8.5f, 17.0f), Weight::semibold));
            g.drawFittedText ("Denoising",
                              juce::Rectangle<int> (juce::roundToInt (24.0f * sx), juce::roundToInt (304.0f * sy),
                                                    juce::roundToInt (96.0f * sx), juce::roundToInt (18.0f * sy)),
                              juce::Justification::centredLeft, 1, 0.72f);

            g.setColour (readableToneColour (bypassed ? colour::textDim : roseColour()).withMultipliedAlpha (dimAlpha));
            g.setFont (monoFont (std::clamp (13.0f * s, 8.5f, 17.0f)));
            g.drawFittedText (formatParamValue (dsp::mrDenoise::reductionDbIndex, cachedParams[dsp::mrDenoise::reductionDbIndex]),
                              juce::Rectangle<int> (juce::roundToInt (24.0f * sx), juce::roundToInt (323.0f * sy),
                                                    juce::roundToInt (96.0f * sx), juce::roundToInt (18.0f * sy)),
                              juce::Justification::centredLeft, 1, 0.72f);
        }
        else
        {
            g.setColour (colour::text.withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::clamp (13.0f * s, 8.5f, 16.5f), Weight::semibold));
            g.drawFittedText ("Bias",
                              juce::Rectangle<int> (juce::roundToInt (24.0f * sx), juce::roundToInt (309.0f * sy),
                                                    juce::roundToInt (40.0f * sx), juce::roundToInt (27.0f * sy)),
                              juce::Justification::centredLeft, 1);

            juce::String dragTxt = "Drag points";
            if (draggingBiasBand >= 0 && draggingBiasBand < numBiasBands)
            {
                const int baseIdx = biasMode == 0 ? dsp::mrDenoise::threshBias0Index : dsp::mrDenoise::redBias0Index;
                dragTxt = formatAnchorLabel (draggingBiasBand) + "  "
                        + formatParamValue (baseIdx + draggingBiasBand, cachedParams[static_cast<size_t> (baseIdx + draggingBiasBand)]);
            }
            g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::clamp (11.8f * s, 8.0f, 15.0f), Weight::semibold));
            g.drawFittedText (dragTxt,
                              juce::Rectangle<int> (juce::roundToInt (426.0f * sx), juce::roundToInt (309.0f * sy),
                                                    juce::roundToInt (120.0f * sx), juce::roundToInt (27.0f * sy)),
                              juce::Justification::centred, 1, 0.72f);
        }

        // Subtle separator before Quick/Detail tabs
        g.setColour (cardHairline());
        g.drawVerticalLine (juce::roundToInt (754.0f * sx), 306.0f * sy, 339.0f * sy);

        // 3. Bottom-Left Capture Card (12, 354, 316, 102) & Bottom-Right Knobs Card (336, 354, 612, 102)
        drawPaneCard (g, { 12.0f * sx,  354.0f * sy, 316.0f * sx, 102.0f * sy }, s);
        drawPaneCard (g, { 336.0f * sx, 354.0f * sy, 612.0f * sx, 102.0f * sy }, s);

        // 4. Clean middle footer strip (between PluginChrome Controls and Zoom)
        const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * sy));
        const int footY = getHeight() - footH - std::max (2, juce::roundToInt (6.0f * sy));
        const int controlsRight = std::max (8, juce::roundToInt (12.0f * sx)) + std::clamp (juce::roundToInt (136.0f * sx), 88, 170);
        const int gripSz = std::clamp (juce::roundToInt (20.0f * sy), 14, 24);
        const int zoomW = std::clamp (juce::roundToInt (56.0f * sx), 42, 72);
        const int zoomLeft = getWidth() - std::max (8, juce::roundToInt (12.0f * sx)) - gripSz - zoomW - 8;

        // Paint top footer hairline & clean panel backing over PluginChrome's raw middle text
        g.setColour (cardHairline());
        g.drawHorizontalLine (juce::roundToInt (462.0f * sy), 12.0f * sx, 948.0f * sx);
        g.setColour (colour::panel);
        g.fillRect (controlsRight + 4, footY, std::max (10, zoomLeft - controlsRight - 8), footH);

        // Dividers & insert channel location between Delete and Help
        if (deletePresetBtn != nullptr && helpBtn != nullptr)
        {
            const int div1X = controlsRight + std::max (3, juce::roundToInt (5.0f * sx));
            const int div2X = deletePresetBtn->getRight() + std::max (4, juce::roundToInt (8.0f * sx));
            const int div3X = zoomLeft - std::max (4, juce::roundToInt (8.0f * sx));
            g.setColour (cardHairline());
            g.drawVerticalLine (div1X, static_cast<float> (footY + 9), static_cast<float> (footY + footH - 9));
            g.drawVerticalLine (div2X, static_cast<float> (footY + 9), static_cast<float> (footY + footH - 9));
            g.drawVerticalLine (div3X, static_cast<float> (footY + 9), static_cast<float> (footY + footH - 9));

            const int chLeft = div2X + std::max (6, juce::roundToInt (10.0f * sx));
            const int chRight = helpBtn->getX() - std::max (4, juce::roundToInt (8.0f * sx));
            if (chRight - chLeft > 42 && cs >= 0.72f)
            {
                const float icSz = std::clamp (15.0f * s, 10.0f, 18.0f);
                const float cy = static_cast<float> (footY) + static_cast<float> (footH) * 0.5f;
                tabler::draw (g, tabler::Icon::waveform,
                              { static_cast<float> (chLeft), cy - icSz * 0.5f, icSz, icSz },
                              activeAccent (bypassed).withMultipliedAlpha (dimAlpha), 1.7f);
                g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
                g.setFont (font (std::clamp (12.4f * s, 9.0f, 14.5f), Weight::medium));
                g.drawFittedText (channelLocationLabel(),
                                  juce::Rectangle<int> (chLeft + juce::roundToInt (icSz + 5.0f), footY,
                                                        chRight - chLeft - juce::roundToInt (icSz + 5.0f), footH),
                                  juce::Justification::centredLeft, 1, 0.75f);
            }
        }
    }
}
