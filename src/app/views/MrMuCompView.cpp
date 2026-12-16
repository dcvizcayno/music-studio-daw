#include "MrMuCompView.h"

#include "EffectEditor.h"
#include "EffectPresetView.h"
#include "../EffectPresets.h"
#include "../SetupSettings.h"

#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr float piF = juce::MathConstants<float>::pi;
        constexpr float twoPiF = juce::MathConstants<float>::twoPi;
        constexpr float rotaryStartAngle = piF * 1.25f;   // 7:30 (-135 deg from 12 o'clock)
        constexpr float rotaryEndAngle   = piF * 2.75f;   // 4:30 (+135 deg from 12 o'clock)
        constexpr float switchStartAngle = -piF * 0.528f; // ~-95 deg (Pos 1)
        constexpr float switchEndAngle   =  piF * 0.528f; // ~+95 deg (Pos 6)

        struct LiveColour
        {
            juce::Colour (*fn)();
            operator juce::Colour() const { return fn(); }
            juce::Colour withAlpha (float a) const { return fn().withAlpha (a); }
            juce::Colour withMultipliedAlpha (float a) const { return fn().withMultipliedAlpha (a); }
            juce::Colour brighter (float a = 0.4f) const { return fn().brighter (a); }
            juce::Colour darker (float a = 0.4f) const { return fn().darker (a); }
            juce::Colour interpolatedWith (juce::Colour other, float p) const { return fn().interpolatedWith (other, p); }
        };

        // Semantic theme-derived helpers (live on every paint; warm analog VU stays legible in High Contrast)
        inline juce::Colour tShadow()    { return colour::onContent; }
        inline juce::Colour tSheen()     { return colour::text; }
        inline juce::Colour tClear()     { return colour::canvas.withAlpha (0.0f); }
        inline juce::Colour tDeep()      { return colour::canvas; }
        inline juce::Colour tPanel()     { return colour::panel; }
        inline juce::Colour tRaised()    { return colour::raised; }
        inline juce::Colour tCtrl()      { return colour::control; }
        inline juce::Colour tCtrlHov()   { return colour::controlHover; }
        inline juce::Colour tCtrlDown()  { return colour::controlDown; }
        inline juce::Colour tLine()      { return colour::line; }
        inline juce::Colour tLineStr()   { return colour::lineStrong; }
        inline juce::Colour tHair()      { return colour::hairline; }
        inline juce::Colour tText()      { return colour::text; }
        inline juce::Colour tTextDim()   { return colour::textDim; }
        inline juce::Colour tTextFaint() { return colour::textFaint; }
        inline juce::Colour tVuCentre()
        {
            return currentLook().id == "high-contrast"
                ? colour::text.interpolatedWith (colour::meterMid, 0.14f)
                : colour::pianoWhite.interpolatedWith (colour::meterMid, 0.28f);
        }
        inline juce::Colour tVuEdge()
        {
            return currentLook().id == "high-contrast"
                ? colour::textDim.interpolatedWith (colour::meterMid, 0.22f)
                : colour::pianoWhite.interpolatedWith (colour::warning, 0.42f);
        }
        inline juce::Colour tVuDimCentre() { return colour::control.interpolatedWith (colour::lineStrong, 0.35f); }
        inline juce::Colour tVuDimEdge()   { return colour::panel.interpolatedWith (colour::line, 0.35f); }
        inline juce::Colour tVuInk()
        {
            return currentLook().id == "high-contrast" ? colour::canvas : colour::onContent;
        }
        inline juce::Colour tVuRed()       { return colour::danger; }


        [[nodiscard]] float specDefault (int paramIndex, float fallback)
        {
            const auto& specs = dsp::mrMuComp::specs();
            if (paramIndex >= 0 && static_cast<size_t> (paramIndex) < specs.size())
                return specs[static_cast<size_t> (paramIndex)].defaultValue;
            return fallback;
        }

        juce::Rectangle<int> scaledRect (float ox, float oy, float s, float x, float y, float w, float h)
        {
            return { juce::roundToInt (ox + x * s), juce::roundToInt (oy + y * s),
                     std::max (1, juce::roundToInt (w * s)), std::max (1, juce::roundToInt (h * s)) };
        }

        juce::Rectangle<float> scaledRectF (float ox, float oy, float s, float x, float y, float w, float h)
        {
            return { ox + x * s, oy + y * s, w * s, h * s };
        }

        juce::Rectangle<int> centredBox (float ox, float oy, float s, float cx, float cy, float w, float h)
        {
            const int bw = std::max (16, juce::roundToInt (w * s));
            const int bh = std::max (16, juce::roundToInt (h * s));
            return juce::Rectangle<int> (bw, bh).withCentre ({ juce::roundToInt (ox + cx * s), juce::roundToInt (oy + cy * s) });
        }

        [[nodiscard]] juce::String formatSignedDb (double db)
        {
            if (std::abs (db) < 0.05)
                return "0.0 dB";
            return (db > 0.0 ? "+" : "") + juce::String (db, 1) + " dB";
        }

        [[nodiscard]] juce::String formatScFilter (double hz)
        {
            if (hz <= 20.5)
                return "OFF";
            if (hz >= 995.0)
                return "1.0 kHz";
            return juce::String (juce::roundToInt (hz)) + " Hz";
        }

        [[nodiscard]] juce::String formatTimeConstant (int posIndex)
        {
            constexpr std::array<const char*, 6> suffixes {
                "0.3s", "0.8s", "2.0s", "5.0s", "Auto", "Master"
            };
            const int clamped = std::clamp (posIndex, 0, 5);
            return juce::String (clamped + 1) + " " + juce::String::charToString (0x00b7) + " "
                   + suffixes[static_cast<size_t> (clamped)];
        }

        [[nodiscard]] std::map<std::string, float> captureParams (const model::Effect& e)
        {
            std::map<std::string, float> out;
            for (const auto& sp : dsp::mrMuComp::specs())
            {
                const auto it = e.params.find (sp.id);
                out[sp.id] = (it != e.params.end()) ? it->second : sp.defaultValue;
            }
            return out;
        }

        [[nodiscard]] std::map<std::string, float> defaultParamMap()
        {
            std::map<std::string, float> out;
            for (const auto& sp : dsp::mrMuComp::specs())
                out[sp.id] = sp.defaultValue;
            return out;
        }

        [[nodiscard]] bool paramsEqual (const std::map<std::string, float>& a, const std::map<std::string, float>& b)
        {
            for (const auto& sp : dsp::mrMuComp::specs())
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

        /** Maps gain reduction in dB [-20..0] to normalized VU arc position [0..1]
            where 0 = -20 dB (far left) and 1 = 0 dB (far right), using authentic
            expanded low-GR resolution like a classic analog GR VU meter. */
        [[nodiscard]] float grDbToVuNorm (float grDb) noexcept
        {
            struct Knot { float db; float norm; };
            constexpr std::array<Knot, 9> knots { {
                { -20.0f, 0.00f },
                { -15.0f, 0.12f },
                { -10.0f, 0.27f },
                {  -7.0f, 0.41f },
                {  -5.0f, 0.54f },
                {  -3.0f, 0.68f },
                {  -2.0f, 0.78f },
                {  -1.0f, 0.89f },
                {   0.0f, 1.00f }
            } };
            const float clamped = std::clamp (grDb, -20.0f, 0.0f);
            for (size_t i = 0; i + 1 < knots.size(); ++i)
            {
                if (clamped <= knots[i + 1].db)
                {
                    const float span = knots[i + 1].db - knots[i].db;
                    const float frac = span > 1.0e-6f ? (clamped - knots[i].db) / span : 0.0f;
                    return knots[i].norm + frac * (knots[i + 1].norm - knots[i].norm);
                }
            }
            return 1.0f;
        }
    }

    // -----------------------------------------------------------------------------------------
    struct MrMuCompView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrMuCompView& o) : owner (o)
        {
            setTooltip ("Drag to resize (50% - 200%). Double-click resets to 100%. Right-click for zoom presets.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (2.0f);
            g.setColour (hovering || dragging ? colour::accent : tText().interpolatedWith (tTextDim(), 0.25f).withAlpha (0.55f));
            const float stroke = std::max (1.2f, r.getWidth() * 0.09f);
            for (int i = 0; i < 3; ++i)
            {
                const float inset = 2.5f + static_cast<float> (i) * (r.getWidth() * 0.26f);
                g.drawLine (r.getRight() - inset, r.getBottom(), r.getRight(), r.getBottom() - inset, stroke);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }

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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrMuCompView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrMuCompView::baseHeight);
            const float next = MrMuCompView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
            owner.liveDragScale = next;
            if (owner.onScaleRequested)
                owner.onScaleRequested (next);
            owner.repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging)
            {
                dragging = false;
                owner.draggingScale = false;
                owner.repaint();
            }
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (owner.onScaleRequested)
                owner.onScaleRequested (MrMuCompView::defaultScale);
        }

        MrMuCompView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    struct MrMuCompView::BakeliteKnob final : public juce::Component, public juce::SettableTooltipClient
    {
        enum class Style { fluted, chickenHead };

        BakeliteKnob (MrMuCompView& o, double minV, double maxV, double defV, Style st)
            : owner (o), minVal (minV), maxVal (maxV), defaultVal (defV), value (defV), style (st)
        {
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        }

        void setLogarithmic (bool isLog) noexcept { logarithmic = isLog; }
        void setSteps (int count) noexcept { steps = count; }
        void setDimmed (bool d) noexcept { if (dimmed != d) { dimmed = d; repaint(); } }

        [[nodiscard]] double getValue() const noexcept { return value; }
        [[nodiscard]] bool isDragging() const noexcept { return dragging; }

        void setValue (double nextVal, bool notify = false)
        {
            const double clamped = std::clamp (nextVal, minVal, maxVal);
            const double snapped = steps >= 2 ? std::round (clamped) : clamped;
            if (std::abs (snapped - value) > 1.0e-7)
            {
                value = snapped;
                repaint();
                if (notify && onValueChange)
                    onValueChange();
            }
        }

        std::function<void()> onDragStart;
        std::function<void()> onDragEnd;
        std::function<void()> onValueChange;

        [[nodiscard]] double valueToNorm (double v) const noexcept
        {
            const double c = std::clamp (v, minVal, maxVal);
            if (logarithmic && minVal > 0.0 && maxVal > minVal)
                return std::clamp (std::log (c / minVal) / std::log (maxVal / minVal), 0.0, 1.0);
            const double span = maxVal - minVal;
            return span > 1.0e-9 ? std::clamp ((c - minVal) / span, 0.0, 1.0) : 0.0;
        }

        [[nodiscard]] double normToValue (double t) const noexcept
        {
            const double ct = std::clamp (t, 0.0, 1.0);
            double raw = 0.0;
            if (logarithmic && minVal > 0.0 && maxVal > minVal)
                raw = minVal * std::pow (maxVal / minVal, ct);
            else
                raw = minVal + ct * (maxVal - minVal);
            if (steps >= 2)
                raw = std::clamp (std::round (raw), minVal, maxVal);
            return std::clamp (raw, minVal, maxVal);
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float dim = std::min (b.getWidth(), b.getHeight());
            const float radius = dim * 0.46f;
            const auto c = b.getCentre();
            const float norm = static_cast<float> (valueToNorm (value));
            const float alphaMul = dimmed ? 0.58f : 1.0f;

            if (style == Style::chickenHead)
            {
                const float angle = switchStartAngle + norm * (switchEndAngle - switchStartAngle);

                // Recessed circular mounting collar
                const float collarR = radius * 0.64f;
                g.setColour (tShadow().withAlpha (0.48f * alphaMul));
                g.fillEllipse (c.x - collarR, c.y - collarR + radius * 0.08f, collarR * 2.0f, collarR * 2.0f);

                juce::ColourGradient collarGrad (tCtrlDown().withMultipliedAlpha (alphaMul),
                                                 c.x - collarR * 0.6f, c.y - collarR * 0.7f,
                                                 tPanel().withMultipliedAlpha (alphaMul),
                                                 c.x + collarR * 0.6f, c.y + collarR * 0.7f, false);
                g.setGradientFill (collarGrad);
                g.fillEllipse (c.x - collarR, c.y - collarR, collarR * 2.0f, collarR * 2.0f);
                g.setColour (colour::meterTrack.withMultipliedAlpha (alphaMul));
                g.drawEllipse (c.x - collarR, c.y - collarR, collarR * 2.0f, collarR * 2.0f, std::max (1.0f, radius * 0.04f));

                // Inner brass/steel shaft ring
                const float ringR = radius * 0.44f;
                g.setColour (tRaised().withMultipliedAlpha (alphaMul));
                g.fillEllipse (c.x - ringR, c.y - ringR, ringR * 2.0f, ringR * 2.0f);

                // Sculpted vintage chicken-head pointer silhouette (pointing 12 o'clock before rotation)
                juce::Path body;
                body.startNewSubPath (c.x - radius * 0.08f, c.y - radius * 0.92f);
                body.lineTo          (c.x + radius * 0.08f, c.y - radius * 0.92f);
                body.cubicTo         (c.x + radius * 0.24f, c.y - radius * 0.42f,
                                      c.x + radius * 0.44f, c.y - radius * 0.04f,
                                      c.x + radius * 0.36f, c.y + radius * 0.38f);
                body.cubicTo         (c.x + radius * 0.26f, c.y + radius * 0.56f,
                                      c.x - radius * 0.26f, c.y + radius * 0.56f,
                                      c.x - radius * 0.36f, c.y + radius * 0.38f);
                body.cubicTo         (c.x - radius * 0.44f, c.y - radius * 0.04f,
                                      c.x - radius * 0.24f, c.y - radius * 0.42f,
                                      c.x - radius * 0.08f, c.y - radius * 0.92f);
                body.closeSubPath();

                const auto rot = juce::AffineTransform::rotation (angle, c.x, c.y);

                // Drop shadow
                g.setColour (tShadow().withAlpha (0.55f * alphaMul));
                g.fillPath (body, rot.translated (0.0f, radius * 0.11f));

                // Glossy black bakelite pointer body
                juce::ColourGradient bodyGrad (tCtrl().withMultipliedAlpha (alphaMul),
                                               c.x - radius * 0.5f, c.y - radius * 0.7f,
                                               tDeep().withMultipliedAlpha (alphaMul),
                                               c.x + radius * 0.5f, c.y + radius * 0.6f, false);
                g.setGradientFill (bodyGrad);
                g.fillPath (body, rot);

                g.setColour (tSheen().withAlpha ((hovered || dragging ? 0.28f : 0.15f) * alphaMul));
                g.strokePath (body, juce::PathStrokeType (std::max (0.9f, radius * 0.038f)), rot);

                // Raised center ridge + bright ivory pointer line toward beak tip
                juce::Path ridge;
                ridge.startNewSubPath (c.x, c.y + radius * 0.26f);
                ridge.lineTo          (c.x, c.y - radius * 0.84f);
                g.setColour (((hovered || dragging) ? tText() : tText()).withMultipliedAlpha (alphaMul));
                g.strokePath (ridge, juce::PathStrokeType (std::max (1.4f, radius * 0.08f),
                                                           juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded), rot);
                return;
            }

            // Style::fluted — Vintage 8-lobe scalloped bakelite knob
            const float angle = rotaryStartAngle + norm * (rotaryEndAngle - rotaryStartAngle);

            // Soft multi-layer drop shadow
            g.setColour (tShadow().withAlpha (0.45f * alphaMul));
            g.fillEllipse (c.x - radius * 0.96f, c.y - radius * 0.88f, radius * 1.92f, radius * 1.96f);
            g.setColour (tShadow().withAlpha (0.28f * alphaMul));
            g.fillEllipse (c.x - radius * 1.02f, c.y - radius * 0.86f, radius * 2.04f, radius * 2.06f);

            // Rotating 8-flute scalloped glossy bakelite skirt
            constexpr int segments = 96;
            juce::Path skirt;
            for (int i = 0; i < segments; ++i)
            {
                const float theta = twoPiF * static_cast<float> (i) / static_cast<float> (segments);
                const float flute = 0.925f + 0.075f * std::cos (8.0f * (theta - angle));
                const float r = radius * flute;
                const float px = c.x + r * std::sin (theta);
                const float py = c.y - r * std::cos (theta);
                if (i == 0)
                    skirt.startNewSubPath (px, py);
                else
                    skirt.lineTo (px, py);
            }
            skirt.closeSubPath();

            juce::ColourGradient skirtGrad (tCtrl().withMultipliedAlpha (alphaMul),
                                            c.x - radius * 0.72f, c.y - radius * 0.82f,
                                            tDeep().withMultipliedAlpha (alphaMul),
                                            c.x + radius * 0.72f, c.y + radius * 0.82f, false);
            skirtGrad.addColour (0.45, colour::meterTrack.withMultipliedAlpha (alphaMul));
            g.setGradientFill (skirtGrad);
            g.fillPath (skirt);

            // Subtle specular rim highlight along top-left flutes
            juce::ColourGradient rimGrad (tSheen().withAlpha ((hovered || dragging ? 0.34f : 0.20f) * alphaMul),
                                          c.x - radius * 0.6f, c.y - radius * 0.9f,
                                          tShadow().withAlpha (0.72f * alphaMul),
                                          c.x + radius * 0.6f, c.y + radius * 0.9f, false);
            g.setGradientFill (rimGrad);
            g.strokePath (skirt, juce::PathStrokeType (std::max (1.0f, radius * 0.045f)));

            // Recessed groove ring between scalloped skirt and satin cap
            const float capR = radius * 0.73f;
            g.setColour (tDeep().withMultipliedAlpha (alphaMul));
            g.fillEllipse (c.x - capR - 1.2f, c.y - capR - 1.2f, (capR + 1.2f) * 2.0f, (capR + 1.2f) * 2.0f);

            // Satin matte black bakelite top cap
            juce::ColourGradient capGrad (tRaised().withMultipliedAlpha (alphaMul),
                                          c.x - capR * 0.65f, c.y - capR * 0.75f,
                                          colour::meterTrack.withMultipliedAlpha (alphaMul),
                                          c.x + capR * 0.65f, c.y + capR * 0.75f, false);
            g.setGradientFill (capGrad);
            g.fillEllipse (c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f);

            // Crisp top bevel edge on cap
            juce::ColourGradient capBevel (tSheen().withAlpha ((hovered || dragging ? 0.24f : 0.14f) * alphaMul),
                                           c.x - capR * 0.5f, c.y - capR,
                                           tShadow().withAlpha (0.55f * alphaMul),
                                           c.x + capR * 0.5f, c.y + capR, false);
            g.setGradientFill (capBevel);
            g.drawEllipse (c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f, std::max (0.9f, radius * 0.036f));

            // Bright ivory pointer indicator dot near perimeter (matching reference bakelite knobs)
            const auto dotCentre = c.getPointOnCircumference (capR * 0.75f, angle);
            const float dotR = std::max (1.6f, capR * 0.115f);
            g.setColour (((hovered || dragging) ? tText() : tText()).withMultipliedAlpha (alphaMul));
            g.fillEllipse (dotCentre.x - dotR, dotCentre.y - dotR, dotR * 2.0f, dotR * 2.0f);

            // Subtle short radial pointer hairline extending inward from dot for precision readability
            const auto pInner = c.getPointOnCircumference (capR * 0.48f, angle);
            const auto pOuter = c.getPointOnCircumference (capR * 0.72f, angle);
            g.setColour (tText().withAlpha ((hovered || dragging ? 0.85f : 0.42f) * alphaMul));
            g.drawLine (pInner.x, pInner.y, pOuter.x, pOuter.y, std::max (1.0f, capR * 0.065f));
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            dragging = true;
            gestureActive = true;
            lastDragY = e.position.y;
            dragNorm = valueToNorm (value);
            if (onDragStart)
                onDragStart();
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float dy = lastDragY - e.position.y;
            lastDragY = e.position.y;
            const float sweepPx = e.mods.isShiftDown() ? 680.0f : (steps >= 2 ? 115.0f : 155.0f);
            dragNorm = std::clamp (dragNorm + static_cast<double> (dy / sweepPx), 0.0, 1.0);
            const double next = normToValue (dragNorm);
            if (std::abs (next - value) > 1.0e-7)
            {
                value = next;
                if (onValueChange)
                    onValueChange();
                repaint();
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging)
            {
                dragging = false;
                if (gestureActive)
                {
                    gestureActive = false;
                    if (onDragEnd)
                        onDragEnd();
                }
                repaint();
            }
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (onDragStart)
                onDragStart();
            value = defaultVal;
            dragNorm = valueToNorm (value);
            if (onValueChange)
                onValueChange();
            if (onDragEnd)
                onDragEnd();
            repaint();
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::abs (wheel.deltaY) < 1.0e-5f)
                return;
            double next = value;
            if (steps >= 2)
                next = std::clamp (std::round (value) + (wheel.deltaY > 0.0f ? 1.0 : -1.0), minVal, maxVal);
            else
            {
                const double step = e.mods.isShiftDown() ? 0.008 : 0.035;
                next = normToValue (valueToNorm (value) + (wheel.deltaY > 0.0f ? step : -step));
            }
            if (std::abs (next - value) > 1.0e-7)
            {
                if (onDragStart)
                    onDragStart();
                value = next;
                dragNorm = valueToNorm (value);
                if (onValueChange)
                    onValueChange();
                if (onDragEnd)
                    onDragEnd();
                repaint();
            }
        }

        MrMuCompView& owner;
        double minVal = 0.0;
        double maxVal = 1.0;
        double defaultVal = 0.0;
        double value = 0.0;
        double dragNorm = 0.0;
        Style style = Style::fluted;
        bool logarithmic = false;
        int steps = 0;
        bool hovered = false;
        bool dragging = false;
        bool gestureActive = false;
        bool dimmed = false;
        float lastDragY = 0.0f;
    };

    // -----------------------------------------------------------------------------------------
    struct MrMuCompView::HardwareToggle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit HardwareToggle (MrMuCompView& o) : owner (o)
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void setState (bool on) noexcept { if (state != on) { state = on; repaint(); } }
        [[nodiscard]] bool getState() const noexcept { return state; }

        std::function<void()> onToggle;

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const auto c = b.getCentre();
            const float unit = std::min (b.getWidth(), b.getHeight()) * 0.45f;

            // Outer circular mounting washer & cast shadow
            const float washerR = unit * 0.78f;
            g.setColour (tShadow().withAlpha (0.50f));
            g.fillEllipse (c.x - washerR, c.y - washerR + unit * 0.08f, washerR * 2.0f, washerR * 2.0f);

            juce::ColourGradient washerGrad (tLineStr(), c.x - washerR, c.y - washerR,
                                             tPanel(), c.x + washerR, c.y + washerR, false);
            g.setGradientFill (washerGrad);
            g.fillEllipse (c.x - washerR, c.y - washerR, washerR * 2.0f, washerR * 2.0f);

            // Brushed chrome hexagonal mounting nut
            const float hexR = unit * 0.64f;
            juce::Path hex;
            for (int i = 0; i < 6; ++i)
            {
                const float a = static_cast<float> (i) * (twoPiF / 6.0f) + piF / 6.0f;
                const float hx = c.x + hexR * std::cos (a);
                const float hy = c.y + hexR * std::sin (a);
                if (i == 0) hex.startNewSubPath (hx, hy);
                else        hex.lineTo (hx, hy);
            }
            hex.closeSubPath();

            juce::ColourGradient hexGrad (((hovered) ? tText().interpolatedWith (tTextDim(), 0.25f) : tTextDim()),
                                          c.x - hexR, c.y - hexR,
                                          tCtrl(),
                                          c.x + hexR, c.y + hexR, false);
            g.setGradientFill (hexGrad);
            g.fillPath (hex);
            g.setColour (colour::meterTrack);
            g.strokePath (hex, juce::PathStrokeType (std::max (0.9f, unit * 0.05f)));

            // Threaded bushing ring + dark recessed socket well
            const float bushR = unit * 0.40f;
            g.setColour (tCtrlHov());
            g.fillEllipse (c.x - bushR, c.y - bushR, bushR * 2.0f, bushR * 2.0f);
            const float wellR = unit * 0.28f;
            g.setColour (tDeep());
            g.fillEllipse (c.x - wellR, c.y - wellR, wellR * 2.0f, wellR * 2.0f);

            // Tapered chrome bat-handle lever (UP when ON, DOWN when OFF)
            const float dir = state ? -1.0f : 1.0f;
            const float tipY = c.y + dir * unit * 0.86f;
            const float baseHalfW = unit * 0.15f;
            const float tipR = unit * 0.24f;

            juce::Path lever;
            lever.startNewSubPath (c.x - baseHalfW, c.y);
            lever.lineTo          (c.x - tipR, tipY);
            if (state)
                lever.addCentredArc (c.x, tipY, tipR, tipR, 0.0f, -piF * 0.5f, piF * 0.5f, false);
            else
                lever.addCentredArc (c.x, tipY, tipR, tipR, 0.0f, piF * 1.5f, piF * 0.5f, false);
            lever.lineTo          (c.x + baseHalfW, c.y);
            lever.closeSubPath();

            // Cast shadow on faceplate
            g.setColour (tShadow().withAlpha (0.48f));
            g.fillPath (lever, juce::AffineTransform::translation (unit * 0.10f, unit * 0.14f));

            // Cylindrical chrome shaft gradient
            juce::ColourGradient chromeGrad (tCtrlHov(), c.x - tipR, c.y,
                                             tRaised(), c.x + tipR, c.y, false);
            chromeGrad.addColour (0.34, tText());
            chromeGrad.addColour (0.58, tTextDim());
            g.setGradientFill (chromeGrad);
            g.fillPath (lever);

            // Specular highlight dot on the bat tip
            const float specR = tipR * 0.44f;
            g.setColour (tSheen().withAlpha (hovered ? 0.78f : 0.58f));
            g.fillEllipse (c.x - specR * 1.1f, tipY - specR * 0.9f, specR * 1.5f, specR * 1.3f);
            g.setColour (tPanel().withAlpha (0.7f));
            g.strokePath (lever, juce::PathStrokeType (std::max (0.8f, unit * 0.04f)));
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            if (onToggle)
                onToggle();
        }

        MrMuCompView& owner;
        bool state = false;
        bool hovered = false;
    };

    // -----------------------------------------------------------------------------------------
    float MrMuCompView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrMuCompDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrMuCompView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrMuCompDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrMuCompView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrMuCompDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrMuCompView::MrMuCompView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        // Top DAW header bar controls: Full Preset System, Sidechain Source, A/B Compare, Bypass
        prevPresetButton.setTooltip ("Load previous Mr MUComp preset");
        prevPresetButton.onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (prevPresetButton);

        presetBox.setTooltip ("Select a factory (read-only) or user Mr MUComp preset; * indicates modified settings");
        presetBox.setTextWhenNothingSelected ("Init / Clean");
        presetBox.onChange = [this]
        {
            const int chosenId = presetBox.getSelectedId();
            if (chosenId >= 1 && static_cast<size_t> (chosenId - 1) < presetEntries.size())
                applyPresetByIndex (chosenId - 1);
        };
        addAndMakeVisible (presetBox);

        nextPresetButton.setTooltip ("Load next Mr MUComp preset");
        nextPresetButton.onClick = [this] { stepPreset (1); };
        addAndMakeVisible (nextPresetButton);

        savePresetButton.setTooltip ("Save current Mr MUComp settings as a user preset");
        savePresetButton.onClick = [this] { promptSaveUserPreset(); };
        addAndMakeVisible (savePresetButton);

        deletePresetButton.setTooltip ("Delete selected user preset (factory presets are read-only)");
        deletePresetButton.setEnabled (false);
        deletePresetButton.onClick = [this] { deleteSelectedUserPreset(); };
        addAndMakeVisible (deletePresetButton);

        presetsButton.setTooltip ("Open full Mr MUComp Preset Browser (audition on hover, search, manage user presets)");
        presetsButton.onClick = [this]
        {
            reloadPresets();
            EffectPresetView::open (studio, effectId, presetsButton);
        };
        addAndMakeVisible (presetsButton);

        keyBox.setTooltip ("External Sidechain Source: channel whose signal keys the Vari-Mu detector when EXT SC is enabled");
        keyBox.onChange = [this]
        {
            const int key = keyBox.getSelectedId() - 1;
            edit ([key] (model::Effect& e) { e.sidechain = key > 0 ? key : -1; }, true);
        };
        addAndMakeVisible (keyBox);

        slotAButton.setClickingTogglesState (false);
        slotAButton.setTooltip ("Compare slot A (Undo-safe)");
        slotAButton.onClick = [this] { selectSlot (0); };
        addAndMakeVisible (slotAButton);

        slotBButton.setClickingTogglesState (false);
        slotBButton.setTooltip ("Compare slot B (Undo-safe)");
        slotBButton.onClick = [this] { selectSlot (1); };
        addAndMakeVisible (slotBButton);

        abCopyButton.setTooltip ("Copy slot A settings to slot B");
        abCopyButton.onClick = [this] { copyActiveSlotToOther(); };
        addAndMakeVisible (abCopyButton);

        powerButton.setClickingTogglesState (false);
        powerButton.setTooltip ("Toggle Mr MUComp active or bypassed (synced with faceplate I/O switch)");
        powerButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (powerButton);

        // Faceplate hardware controls (pure JUCE vector)
        ioToggle = std::make_unique<HardwareToggle> (*this);
        ioToggle->setTooltip ("I/O Bypass Switch: Up = Active, Down = Bypassed");
        ioToggle->onToggle = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (*ioToggle);

        inputKnob = std::make_unique<BakeliteKnob> (*this, -24.0, 24.0,
                                                    static_cast<double> (specDefault (dsp::mrMuComp::inputGainIndex, 0.0f)),
                                                    BakeliteKnob::Style::fluted);
        inputKnob->setTooltip ("INPUT: Input transformer drive (-24 to +24 dB; Shift for fine drag, double-click resets)");
        wireKnob (*inputKnob, "input_gain");

        thresholdKnob = std::make_unique<BakeliteKnob> (*this, 0.0, 10.0,
                                                        static_cast<double> (specDefault (dsp::mrMuComp::thresholdIndex, 0.0f)),
                                                        BakeliteKnob::Style::fluted);
        thresholdKnob->setTooltip ("THRESHOLD: Vari-Mu compression threshold dial (0 = 0 dB .. 10 = -40 dB; clockwise = deeper GR)");
        wireKnob (*thresholdKnob, "threshold");

        timeConstKnob = std::make_unique<BakeliteKnob> (*this, 0.0, 5.0,
                                                        static_cast<double> (specDefault (dsp::mrMuComp::timeConstantIndex, 0.0f)),
                                                        BakeliteKnob::Style::chickenHead);
        timeConstKnob->setSteps (6);
        timeConstKnob->setTooltip ("TIME CONSTANT: 6-position attack/release switch (1..4 fixed, 5 dual-stage Auto, 6 mastering 3-stage Auto)");
        wireKnob (*timeConstKnob, "time_constant");

        scFilterKnob = std::make_unique<BakeliteKnob> (*this, 20.0, 1000.0,
                                                       static_cast<double> (specDefault (dsp::mrMuComp::scFilterIndex, 20.0f)),
                                                       BakeliteKnob::Style::fluted);
        scFilterKnob->setLogarithmic (true);
        scFilterKnob->setTooltip ("SC FILTER: Detector-only sidechain high-pass filter (20 Hz = OFF up to 1 kHz)");
        wireKnob (*scFilterKnob, "sc_filter");

        dcBiasKnob = std::make_unique<BakeliteKnob> (*this, 0.0, 10.0,
                                                     static_cast<double> (specDefault (dsp::mrMuComp::dcBiasIndex, 2.0f)),
                                                     BakeliteKnob::Style::fluted);
        dcBiasKnob->setTooltip ("DC: Tube grid DC bias continuously morphing ratio (~1.5:1 to 20:1) and knee (18 dB soft to 2 dB tight)");
        wireKnob (*dcBiasKnob, "dc_bias");

        outputKnob = std::make_unique<BakeliteKnob> (*this, -24.0, 24.0,
                                                     static_cast<double> (specDefault (dsp::mrMuComp::outputGainIndex, 0.0f)),
                                                     BakeliteKnob::Style::fluted);
        outputKnob->setTooltip ("OUTPUT: Clean post-stage output makeup gain (-24 to +24 dB; double-click resets)");
        wireKnob (*outputKnob, "output_gain");

        extScToggle = std::make_unique<HardwareToggle> (*this);
        extScToggle->setTooltip ("EXT SC: Up = Key detector from external sidechain source (select channel in header); Down = Internal feedback");
        extScToggle->onToggle = [this]
        {
            const float next = extScOn ? 0.0f : 1.0f;
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "ext_sc", true);
            edit ([next] (model::Effect& e) { e.params["ext_sc"] = next; }, false);
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "ext_sc", false);
        };
        addAndMakeVisible (*extScToggle);

        mixKnob = std::make_unique<BakeliteKnob> (*this, 0.0, 1.0,
                                                  static_cast<double> (specDefault (dsp::mrMuComp::mixIndex, 1.0f)),
                                                  BakeliteKnob::Style::fluted);
        mixKnob->setTooltip ("MIX: Zero-latency phase-coherent parallel dry/wet blend (0% dry to 100% wet)");
        wireKnob (*mixKnob, "mix");

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        setSize (baseWidth, baseHeight);
        reloadPresets();
        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrMuCompView::~MrMuCompView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrMuCompView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    int MrMuCompView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrMuCompView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrMuCompView::wireKnob (BakeliteKnob& knob, const char* paramId)
    {
        knob.onDragStart = [this, paramId]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        knob.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        knob.onValueChange = [this, &knob, paramId]
        {
            const float v = static_cast<float> (knob.getValue());
            edit ([paramId, v] (model::Effect& e) { e.params[paramId] = v; }, false);
            repaint();
        };
        addAndMakeVisible (knob);
    }

    void MrMuCompView::reloadPresets()
    {
        presetEntries.clear();
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrMuComp);

        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrMuComp))
        {
            PresetEntry entry;
            entry.name = juce::String::fromUTF8 (p.name.c_str());
            entry.readOnly = true;
            const auto vals = dsp::valuesFor (dsp::EffectType::mrMuComp, p);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = vals[i];
            presetEntries.push_back (std::move (entry));
        }

        for (const auto& u : effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrMuComp))
        {
            if (u.type != dsp::EffectType::mrMuComp)
                continue;
            PresetEntry entry;
            entry.name = u.name;
            entry.readOnly = false;
            entry.file = u.file;
            const auto vals = effectPresets::valuesFor (u);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = vals[i];
            presetEntries.push_back (std::move (entry));
        }

        rebuildPresetMenu();
    }

    void MrMuCompView::rebuildPresetMenu()
    {
        presetBox.clear (juce::dontSendNotification);

        bool addedFactoryHeader = false;
        bool addedUserHeader = false;
        for (size_t i = 0; i < presetEntries.size(); ++i)
        {
            const auto& entry = presetEntries[i];
            if (entry.readOnly && ! addedFactoryHeader)
            {
                presetBox.addSectionHeading ("Factory Presets (Read-Only)");
                addedFactoryHeader = true;
            }
            else if (! entry.readOnly && ! addedUserHeader)
            {
                if (addedFactoryHeader)
                    presetBox.addSeparator();
                presetBox.addSectionHeading ("User Presets");
                addedUserHeader = true;
            }
            presetBox.addItem (entry.name, static_cast<int> (i) + 1);
        }
    }

    void MrMuCompView::applyPresetByIndex (int idx)
    {
        if (idx < 0 || static_cast<size_t> (idx) >= presetEntries.size() || effect() == nullptr)
            return;

        const auto& chosen = presetEntries[static_cast<size_t> (idx)];
        activePresetIndex = idx;
        lastLoadedPresetIndex = idx;
        lastLoadedPresetName = chosen.name;

        edit ([params = chosen.params] (model::Effect& fx)
        {
            for (const auto& [k, v] : params)
                fx.params[k] = v;
        }, true);
        studio.setMessage ("Mr MUComp preset: " + chosen.name);
    }

    void MrMuCompView::promptSaveUserPreset()
    {
        if (effect() == nullptr)
            return;
        auto* w = new juce::AlertWindow ("Save Mr MUComp Preset",
                                         "Saves current Mr MUComp settings to your user preset library.",
                                         juce::MessageBoxIconType::NoIcon);
        const juce::String suggested = lastLoadedPresetName.isNotEmpty() ? (lastLoadedPresetName + " Custom") : juce::String ("My MUComp");
        w->addTextEditor ("name", suggested);
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        centreWindowOnActiveMonitor (*w, this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrMuCompView> (this), w] (int result)
        {
            if (safe != nullptr && result == 1)
                safe->saveUserPreset (w->getTextEditorContents ("name"));
        }), true);
    }

    void MrMuCompView::saveUserPreset (const juce::String& rawName)
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        const juce::String name = rawName.trim();
        if (name.isEmpty())
        {
            studio.setMessage ("Mr MUComp: preset name cannot be empty.");
            return;
        }

        const auto live = captureParams (*e);
        effectPresets::UserPreset p;
        p.type = dsp::EffectType::mrMuComp;
        p.name = name;
        for (const auto& sp : dsp::mrMuComp::specs())
        {
            const auto it = live.find (sp.id);
            p.params[sp.id] = (it != live.end()) ? it->second : sp.defaultValue;
        }

        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrMuComp);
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
        studio.setMessage ("Mr MUComp: saved user preset " + name + ".");
    }

    void MrMuCompView::deleteSelectedUserPreset()
    {
        if (activePresetIndex < 0 || static_cast<size_t> (activePresetIndex) >= presetEntries.size())
            return;

        const auto entry = presetEntries[static_cast<size_t> (activePresetIndex)];
        if (entry.readOnly || ! entry.file.existsAsFile())
        {
            studio.setMessage ("Mr MUComp: factory presets are read-only and cannot be deleted.");
            return;
        }

        juce::AlertWindow::showOkCancelBox (
            juce::MessageBoxIconType::QuestionIcon,
            "Delete User Preset",
            "Delete user preset \"" + entry.name + "\"? Songs using it keep their settings.",
            "Delete", "Cancel", this,
            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrMuCompView> (this), entry] (int ok)
            {
                if (ok != 1 || safe == nullptr)
                    return;
                const bool removed = entry.file.moveToTrash() || entry.file.deleteFile();
                if (removed)
                {
                    safe->activePresetIndex = -1;
                    safe->lastLoadedPresetIndex = -1;
                    safe->lastLoadedPresetName.clear();
                    safe->reloadPresets();
                    safe->studio.saveBrowserLibrary();
                    safe->refresh();
                    safe->studio.setMessage ("Mr MUComp: deleted user preset " + entry.name + ".");
                }
                else
                {
                    safe->studio.setMessage ("Mr MUComp: could not delete preset " + entry.name + ".");
                }
            }));
    }

    void MrMuCompView::updatePresetIndicator (const std::map<std::string, float>& liveParams)
    {
        int matched = -1;
        for (size_t i = 0; i < presetEntries.size(); ++i)
        {
            if (paramsEqual (liveParams, presetEntries[i].params))
            {
                matched = static_cast<int> (i);
                break;
            }
        }

        if (matched >= 0)
        {
            activePresetIndex = matched;
            lastLoadedPresetIndex = matched;
            activePresetName = presetEntries[static_cast<size_t> (matched)].name;
            lastLoadedPresetName = activePresetName;
            presetDirty = false;

            presetBox.setSelectedId (matched + 1, juce::dontSendNotification);
            presetBox.setTextWhenNothingSelected (activePresetName);
            const bool canDelete = ! presetEntries[static_cast<size_t> (matched)].readOnly
                                && presetEntries[static_cast<size_t> (matched)].file.existsAsFile();
            deletePresetButton.setEnabled (canDelete);
            deletePresetButton.setTooltip (canDelete ? ("Delete user preset \"" + activePresetName + "\"")
                                                     : "Factory presets are read-only and cannot be deleted");
            presetBox.setTooltip ("Active preset: " + activePresetName
                                  + (presetEntries[static_cast<size_t> (matched)].readOnly ? " (Factory, Read-Only)" : " (User)"));
        }
        else
        {
            activePresetIndex = -1;
            activePresetName.clear();
            const bool isFactoryDefault = paramsEqual (liveParams, defaultParamMap());
            presetDirty = ! isFactoryDefault || lastLoadedPresetName.isNotEmpty();

            const juce::String baseName = lastLoadedPresetName.isNotEmpty() ? lastLoadedPresetName : juce::String ("Custom");
            presetBox.setSelectedId (0, juce::dontSendNotification);
            presetBox.setTextWhenNothingSelected (presetDirty ? (baseName + " *") : baseName);
            deletePresetButton.setEnabled (false);
            deletePresetButton.setTooltip ("Select a saved user preset to delete it (factory presets are read-only)");
            presetBox.setTooltip (presetDirty ? ("Modified from " + baseName + " (*) - click Save to store as a user preset")
                                              : "Select a factory or user Mr MUComp preset");
        }
    }

    void MrMuCompView::selectSlot (int targetSlot)
    {
        targetSlot = std::clamp (targetSlot, 0, 1);
        auto* e = effect();
        if (e == nullptr || targetSlot == activeSlot)
            return;

        if (! abInitialized)
        {
            const auto snap = captureParams (*e);
            abSlots[0] = snap;
            abSlots[1] = snap;
            abInitialized = true;
        }

        abSlots[static_cast<size_t> (activeSlot)] = captureParams (*e);
        activeSlot = targetSlot;

        const juce::ScopedValueSetter<bool> guard (switchingSlot, true);
        const auto targetParams = abSlots[static_cast<size_t> (activeSlot)];
        edit ([&targetParams] (model::Effect& fx)
        {
            for (const auto& [k, v] : targetParams)
                fx.params[k] = v;
        }, true);

        studio.setMessage (activeSlot == 0 ? "Mr MUComp: switched to slot A." : "Mr MUComp: switched to slot B.");
    }

    void MrMuCompView::copyActiveSlotToOther()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        const auto snap = captureParams (*e);
        abSlots[static_cast<size_t> (activeSlot)] = snap;
        abSlots[static_cast<size_t> (1 - activeSlot)] = snap;
        abInitialized = true;
        studio.setMessage (activeSlot == 0 ? "Mr MUComp: copied slot A to slot B."
                                           : "Mr MUComp: copied slot B to slot A.");
    }

    void MrMuCompView::stepPreset (int delta)
    {
        reloadPresets();
        if (presetEntries.empty() || effect() == nullptr)
            return;

        const int count = static_cast<int> (presetEntries.size());
        const int anchorIdx = (activePresetIndex >= 0 && activePresetIndex < count)
                                  ? activePresetIndex
                                  : ((lastLoadedPresetIndex >= 0 && lastLoadedPresetIndex < count) ? lastLoadedPresetIndex : -1);
        int nextIdx = 0;
        if (anchorIdx >= 0)
            nextIdx = (anchorIdx + delta + count) % count;
        else
            nextIdx = delta > 0 ? 0 : (count - 1);

        applyPresetByIndex (nextIdx);
    }

    void MrMuCompView::projectChanged() { refresh(); }

    void MrMuCompView::libraryChanged()
    {
        reloadPresets();
        if (const auto* e = effect())
            updatePresetIndicator (captureParams (*e));
    }

    void MrMuCompView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
        {
            juce::MessageManager::callAsync ([id = effectId] { EffectEditor::close (id); });
            return;
        }

        const auto liveParams = captureParams (*e);
        if (! abInitialized)
        {
            abSlots[0] = liveParams;
            abSlots[1] = liveParams;
            activeSlot = 0;
            abInitialized = true;
        }
        else if (! switchingSlot)
        {
            abSlots[static_cast<size_t> (activeSlot)] = liveParams;
        }

        auto readParam = [&liveParams] (const char* id, float fallback) -> float
        {
            const auto it = liveParams.find (id);
            return it != liveParams.end() ? it->second : fallback;
        };

        bypassed = e->bypassed;
        sidechainChannel = e->sidechain;
        extScOn = readParam ("ext_sc", 0.0f) >= 0.5f;

        powerButton.setToggleState (! bypassed, juce::dontSendNotification);
        powerButton.setButtonText (bypassed ? "BYPASSED" : "ACTIVE");
        ioToggle->setState (! bypassed);
        extScToggle->setState (extScOn);

        slotAButton.setToggleState (activeSlot == 0, juce::dontSendNotification);
        slotBButton.setToggleState (activeSlot == 1, juce::dontSendNotification);
        abCopyButton.setButtonText (activeSlot == 0 ? "A -> B" : "B -> A");
        abCopyButton.setTooltip (activeSlot == 0 ? "Copy slot A settings to slot B"
                                                 : "Copy slot B settings to slot A");

        auto setIdle = [&] (BakeliteKnob& k, const char* id, float def)
        {
            if (! k.isDragging())
                k.setValue (static_cast<double> (readParam (id, def)), false);
            k.setDimmed (bypassed);
        };
        setIdle (*inputKnob,     "input_gain",    specDefault (dsp::mrMuComp::inputGainIndex, 0.0f));
        setIdle (*thresholdKnob, "threshold",     specDefault (dsp::mrMuComp::thresholdIndex, 0.0f));
        setIdle (*timeConstKnob, "time_constant", specDefault (dsp::mrMuComp::timeConstantIndex, 0.0f));
        setIdle (*scFilterKnob,  "sc_filter",     specDefault (dsp::mrMuComp::scFilterIndex, 20.0f));
        setIdle (*dcBiasKnob,    "dc_bias",       specDefault (dsp::mrMuComp::dcBiasIndex, 2.0f));
        setIdle (*outputKnob,    "output_gain",   specDefault (dsp::mrMuComp::outputGainIndex, 0.0f));
        setIdle (*mixKnob,       "mix",           specDefault (dsp::mrMuComp::mixIndex, 1.0f));

        // Sidechain Source selector (respecting routing::canRoute cycle guard)
        const int selfCh = channel();
        keyBox.clear (juce::dontSendNotification);
        keyBox.addItem ("Key: Int", 1);
        const auto& mixer = studio.project().mixer;
        for (int c = 1; c < static_cast<int> (mixer.size()); ++c)
        {
            if (c == selfCh)
                continue;
            auto test = studio.project();
            if (auto* t = test.findEffect (effectId))
                t->sidechain = -1;
            const auto name = juce::String::fromUTF8 (mixer[static_cast<size_t> (c)].name.c_str());
            keyBox.addItem ("Ch " + juce::String (c) + (name.isNotEmpty() ? (" " + name) : juce::String()), c + 1);
            keyBox.setItemEnabled (c + 1, selfCh > 0 && test.canRoute (c, selfCh));
        }
        keyBox.setSelectedId (e->sidechain > 0 ? (e->sidechain + 1) : 1, juce::dontSendNotification);

        updatePresetIndicator (liveParams);
        repaint();
    }

    void MrMuCompView::timerCallback()
    {
        bool dirtyVisual = false;

        if (const int ch = channel(); ch >= 0)
        {
            auto followKnob = [this, ch, &dirtyVisual] (BakeliteKnob& k, const char* id)
            {
                if (k.isDragging())
                    return;
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, id))
                {
                    if (std::abs (k.getValue() - static_cast<double> (*v)) > 1.0e-4)
                    {
                        k.setValue (static_cast<double> (*v), false);
                        dirtyVisual = true;
                    }
                }
            };
            followKnob (*inputKnob,     "input_gain");
            followKnob (*thresholdKnob, "threshold");
            followKnob (*timeConstKnob, "time_constant");
            followKnob (*scFilterKnob,  "sc_filter");
            followKnob (*dcBiasKnob,    "dc_bias");
            followKnob (*outputKnob,    "output_gain");
            followKnob (*mixKnob,       "mix");

            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "ext_sc"))
            {
                const bool nextExt = *v >= 0.5f;
                if (nextExt != extScOn)
                {
                    extScOn = nextExt;
                    extScToggle->setState (extScOn);
                    dirtyVisual = true;
                }
            }
        }

        // Authentic 30 Hz VU ballistics reading lock-free fx->gainReductionDb()
        float targetGr = 0.0f;
        if (! bypassed)
        {
            if (const auto* fx = studio.player().builtInEffect (effectId))
                targetGr = std::clamp (fx->gainReductionDb(), -20.0f, 0.0f);
        }

        const float prevGr = reductionDb;
        const float coeff = (targetGr < reductionDb) ? 0.65f : 0.18f;
        reductionDb += (targetGr - reductionDb) * coeff;
        if (std::fabs (reductionDb) < 0.02f && targetGr >= -0.02f)
            reductionDb = 0.0f;

        if (std::fabs (reductionDb - prevGr) > 0.008f)
            dirtyVisual = true;

        if (dirtyVisual)
            repaint();
    }

    void MrMuCompView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    void MrMuCompView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        const int curPct = juce::roundToInt (cur * 100.0f);
        const int defPct = juce::roundToInt (loadDefaultScale() * 100.0f);

        menu.addSectionHeader ("Mr MUComp Size (" + juce::String (curPct) + "%)");
        constexpr std::array<int, 6> presets { 50, 75, 100, 125, 150, 200 };
        for (const int pct : presets)
            menu.addItem (pct, juce::String (pct) + "%", true, std::abs (curPct - pct) <= 2);

        menu.addSeparator();
        menu.addItem (1001, "Set current size (" + juce::String (curPct) + "%) as default for Mr MUComp");
        menu.addItem (1002, "Reset Mr MUComp default size to 100% (currently " + juce::String (defPct) + "%)", defPct != 100);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrMuCompView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrMuCompView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrMuCompView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrMuCompView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) * 0.01f);
                            });
    }

    // -----------------------------------------------------------------------------------------
    void MrMuCompView::resized()
    {
        const float s = currentScale();
        const float drawW = static_cast<float> (baseWidth) * s;
        const float drawH = static_cast<float> (baseHeight) * s;
        const float ox = (static_cast<float> (getWidth())  - drawW) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - drawH) * 0.5f;

        // Top DAW wrapper header bar (y: 0..34)
        prevPresetButton.setBounds   (scaledRect (ox, oy, s, 100.0f, 6.0f,  20.0f, 22.0f));
        presetBox.setBounds          (scaledRect (ox, oy, s, 121.0f, 6.0f, 142.0f, 22.0f));
        nextPresetButton.setBounds   (scaledRect (ox, oy, s, 264.0f, 6.0f,  20.0f, 22.0f));
        savePresetButton.setBounds   (scaledRect (ox, oy, s, 287.0f, 6.0f,  36.0f, 22.0f));
        deletePresetButton.setBounds (scaledRect (ox, oy, s, 324.0f, 6.0f,  30.0f, 22.0f));
        presetsButton.setBounds      (scaledRect (ox, oy, s, 356.0f, 6.0f,  58.0f, 22.0f));
        keyBox.setBounds             (scaledRect (ox, oy, s, 422.0f, 6.0f, 102.0f, 22.0f));
        slotAButton.setBounds        (scaledRect (ox, oy, s, 524.0f, 6.0f,  22.0f, 22.0f));
        slotBButton.setBounds        (scaledRect (ox, oy, s, 547.0f, 6.0f,  22.0f, 22.0f));
        abCopyButton.setBounds       (scaledRect (ox, oy, s, 571.0f, 6.0f,  48.0f, 22.0f));
        powerButton.setBounds        (scaledRect (ox, oy, s, 625.0f, 6.0f,  85.0f, 22.0f));

        // Top row faceplate controls
        ioToggle->setBounds      (centredBox (ox, oy, s, 258.0f, 122.0f, 38.0f, 46.0f));
        inputKnob->setBounds     (centredBox (ox, oy, s, 356.0f, 124.0f, 64.0f, 64.0f));
        thresholdKnob->setBounds (centredBox (ox, oy, s, 478.0f, 124.0f, 64.0f, 64.0f));
        timeConstKnob->setBounds (centredBox (ox, oy, s, 606.0f, 124.0f, 58.0f, 58.0f));

        // Bottom row faceplate controls
        scFilterKnob->setBounds  (centredBox (ox, oy, s, 110.0f, 278.0f, 62.0f, 62.0f));
        dcBiasKnob->setBounds    (centredBox (ox, oy, s, 232.0f, 278.0f, 62.0f, 62.0f));
        outputKnob->setBounds    (centredBox (ox, oy, s, 356.0f, 278.0f, 62.0f, 62.0f));
        extScToggle->setBounds   (centredBox (ox, oy, s, 478.0f, 278.0f, 38.0f, 46.0f));
        mixKnob->setBounds       (centredBox (ox, oy, s, 598.0f, 278.0f, 62.0f, 62.0f));

        const int grip = std::max (14, juce::roundToInt (18.0f * s));
        resizeHandle->setBounds (getWidth() - grip - 2, getHeight() - grip - 2, grip, grip);
    }

    // -----------------------------------------------------------------------------------------
    void MrMuCompView::paintRackBolt (juce::Graphics& g, float cx, float cy, float r) const
    {
        // Drop shadow
        g.setColour (tShadow().withAlpha (0.55f));
        g.fillEllipse (cx - r, cy - r + r * 0.14f, r * 2.0f, r * 2.0f);

        // Dark anodized flange
        juce::ColourGradient flangeGrad (tCtrlHov(), cx - r * 0.7f, cy - r * 0.7f,
                                         colour::meterTrack, cx + r * 0.7f, cy + r * 0.7f, false);
        g.setGradientFill (flangeGrad);
        g.fillEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f);

        // Hexagonal bolt head
        const float hexR = r * 0.70f;
        juce::Path hex;
        for (int i = 0; i < 6; ++i)
        {
            const float a = static_cast<float> (i) * (twoPiF / 6.0f);
            const float px = cx + hexR * std::cos (a);
            const float py = cy + hexR * std::sin (a);
            if (i == 0) hex.startNewSubPath (px, py);
            else        hex.lineTo (px, py);
        }
        hex.closeSubPath();

        juce::ColourGradient headGrad (tRaised(), cx - hexR, cy - hexR,
                                       colour::meterTrack, cx + hexR, cy + hexR, false);
        g.setGradientFill (headGrad);
        g.fillPath (hex);
        g.setColour (tSheen().withAlpha (0.14f));
        g.strokePath (hex, juce::PathStrokeType (std::max (0.8f, r * 0.10f)));
    }

    void MrMuCompView::paintFaceplate (juce::Graphics& g, float ox, float oy, float s) const
    {
        const auto plate = scaledRectF (ox, oy, s, 0.0f, 34.0f, static_cast<float> (baseWidth), static_cast<float> (baseHeight - 34));

        // Brushed gunmetal-slate anodized aluminum gradient
        juce::ColourGradient metalGrad (tCtrlHov(), plate.getX(), plate.getY(),
                                        tCtrl(), plate.getX(), plate.getBottom(), false);
        metalGrad.addColour (0.18, tCtrlHov());
        metalGrad.addColour (0.55, tCtrlHov());
        metalGrad.addColour (0.88, tCtrl());
        g.setGradientFill (metalGrad);
        g.fillRect (plate);

        // Horizontal vector brushed-metal micro-grain lines (deterministic, zero bitmaps)
        {
            juce::Graphics::ScopedSaveState clipState (g);
            g.reduceClipRegion (plate.toNearestInt());
            constexpr int grainCount = 74;
            for (int i = 0; i < grainCount; ++i)
            {
                const float frac = (static_cast<float> (i) + 0.5f) / static_cast<float> (grainCount);
                const float y = plate.getY() + frac * plate.getHeight();
                const float h = std::sin (static_cast<float> (i) * 12.9898f) * 43758.5453f;
                const float n = h - std::floor (h);
                const bool bright = (i & 1) == 0;
                const float alpha = 0.018f + 0.028f * n;
                g.setColour (bright ? tSheen().withAlpha (alpha)
                                    : tShadow().withAlpha (alpha * 1.15f));
                g.drawLine (plate.getX(), y, plate.getRight(), y, std::max (0.7f, 0.85f * s));
            }
        }

        // Subtle recessed bevel framing around the faceplate
        g.setColour (tSheen().withAlpha (0.18f));
        g.drawHorizontalLine (juce::roundToInt (plate.getY()), plate.getX(), plate.getRight());
        g.setColour (tShadow().withAlpha (0.55f));
        g.drawHorizontalLine (juce::roundToInt (plate.getBottom() - 1.0f), plate.getX(), plate.getRight());
        g.drawVerticalLine (juce::roundToInt (plate.getX()), plate.getY(), plate.getBottom());
        g.drawVerticalLine (juce::roundToInt (plate.getRight() - 1.0f), plate.getY(), plate.getBottom());

        // Left & right rack-ear vertical groove seams (matching reference chassis)
        for (const float gx : { 30.0f, 690.0f })
        {
            const float x = ox + gx * s;
            g.setColour (tShadow().withAlpha (0.48f));
            g.drawLine (x, plate.getY() + 1.0f, x, plate.getBottom() - 1.0f, std::max (1.0f, 1.3f * s));
            g.setColour (tSheen().withAlpha (0.11f));
            g.drawLine (x + std::max (1.0f, 1.3f * s), plate.getY() + 1.0f,
                        x + std::max (1.0f, 1.3f * s), plate.getBottom() - 1.0f, std::max (0.8f, 1.0f * s));
        }

        // 4 corner hex rack bolts (bottom-right sits cleanly above corner resize grip)
        const float boltR = 8.2f * s;
        paintRackBolt (g, ox + 15.0f * s,  oy + 56.0f * s,  boltR);
        paintRackBolt (g, ox + 15.0f * s,  oy + 322.0f * s, boltR);
        paintRackBolt (g, ox + 705.0f * s, oy + 56.0f * s,  boltR);
        paintRackBolt (g, ox + 705.0f * s, oy + 322.0f * s, boltR);
    }

    void MrMuCompView::paintVuMeter (juce::Graphics& g, juce::Rectangle<float> bezel, float s) const
    {
        const float corner = 8.0f * s;

        // Outer bakelite meter housing shadow
        g.setColour (tShadow().withAlpha (0.52f));
        g.fillRoundedRectangle (bezel.translated (0.0f, 3.0f * s).expanded (1.0f * s), corner + 1.0f * s);

        // Dark bakelite housing body
        juce::ColourGradient housingGrad (tRaised(), bezel.getX(), bezel.getY(),
                                          colour::meterTrack, bezel.getX(), bezel.getBottom(), false);
        housingGrad.addColour (0.45, colour::meterTrack);
        g.setGradientFill (housingGrad);
        g.fillRoundedRectangle (bezel, corner);

        // Outer metallic/bakelite rim bevel
        g.setColour (tSheen().withAlpha (0.16f));
        g.drawRoundedRectangle (bezel.reduced (0.5f), corner, std::max (0.9f, 1.1f * s));

        // Upper warm-backlit arched dial window
        const auto win = juce::Rectangle<float> (bezel.getX() + 10.0f * s, bezel.getY() + 9.0f * s,
                                                 bezel.getWidth() - 20.0f * s, bezel.getHeight() * 0.565f);
        const float winCorner = 6.0f * s;

        // Arched window clipping path (curved top dome + rounded lower corners)
        juce::Path winPath;
        winPath.addRoundedRectangle (win, winCorner);

        {
            juce::Graphics::ScopedSaveState clipState (g);
            g.reduceClipRegion (winPath);

            // Warm vintage incandescent cream/amber radial backlight (dims cool when bypassed)
            const auto lampCenter = juce::Point<float> (win.getCentreX(), win.getBottom() + 4.0f * s);
            const auto cCentre = bypassed ? tVuDimCentre() : tVuCentre();
            const auto cEdge   = bypassed ? tVuDimEdge() : tVuEdge();
            juce::ColourGradient lampGrad (cCentre, lampCenter.x, lampCenter.y,
                                           cEdge, win.getX(), win.getY(), true);
            g.setGradientFill (lampGrad);
            g.fillRect (win);

            // Subtle warm top-arch shadow inside dial cavity
            juce::ColourGradient topShade (tShadow().withAlpha (0.28f), win.getCentreX(), win.getY(),
                                           tClear(), win.getCentreX(), win.getY() + win.getHeight() * 0.32f, false);
            g.setGradientFill (topShade);
            g.fillRect (win);

            // Calibrated GR arc geometry (pivot sits below bottom-center of window)
            const auto pivot = juce::Point<float> (win.getCentreX(), win.getBottom() + 26.0f * s);
            const float arcR = win.getHeight() * 1.08f;
            constexpr float minAng = -0.68f;  // -39 deg (left = -20 dB)
            constexpr float maxAng =  0.66f;  // +38 deg (right = 0 dB)

            auto dbToAngle = [&] (float db) -> float
            {
                return minAng + grDbToVuNorm (db) * (maxAng - minAng);
            };

            const float redBoundaryAng = dbToAngle (-10.0f);
            const auto inkDark = bypassed ? tTextDim() : tVuInk();
            const auto inkRed  = bypassed ? colour::danger.withAlpha (0.55f) : tVuRed();

            // Main black arc (-10 .. 0 dB)
            juce::Path blackArc;
            blackArc.addCentredArc (pivot.x, pivot.y, arcR, arcR, 0.0f, redBoundaryAng, maxAng, true);
            g.setColour (inkDark);
            g.strokePath (blackArc, juce::PathStrokeType (std::max (0.9f, 1.3f * s)));

            // Red zone arc (-20 .. -10 dB)
            juce::Path redArc;
            redArc.addCentredArc (pivot.x, pivot.y, arcR, arcR, 0.0f, minAng, redBoundaryAng, true);
            g.setColour (inkRed);
            g.strokePath (redArc, juce::PathStrokeType (std::max (1.4f, 2.2f * s)));

            // Subtle lower percentage scale arc
            juce::Path subArc;
            subArc.addCentredArc (pivot.x, pivot.y, arcR - 6.5f * s, arcR - 6.5f * s, 0.0f, minAng, maxAng, true);
            g.setColour (inkDark.withAlpha (0.35f));
            g.strokePath (subArc, juce::PathStrokeType (std::max (0.6f, 0.75f * s)));

            // Calibrated major ticks and numerals
            constexpr std::array<int, 9> majorDbs { -20, -15, -10, -7, -5, -3, -2, -1, 0 };
            g.setFont (monoFont (std::max (5.5f, 6.8f * s)));
            for (const int db : majorDbs)
            {
                const float ang = dbToAngle (static_cast<float> (db));
                const bool inRed = db <= -10;
                const auto p1 = pivot.getPointOnCircumference (arcR - 2.0f * s, ang);
                const auto p2 = pivot.getPointOnCircumference (arcR + 4.8f * s, ang);
                g.setColour (inRed ? inkRed : inkDark);
                g.drawLine (p1.x, p1.y, p2.x, p2.y, std::max (0.9f, (db == 0 || db == -10 ? 1.4f : 1.0f) * s));

                if (s >= 0.65f)
                {
                    const auto lblPos = pivot.getPointOnCircumference (arcR + 10.5f * s, ang);
                    const juce::String txt = (db == 0) ? "0" : juce::String (std::abs (db));
                    g.drawFittedText (txt,
                                      juce::Rectangle<int> (juce::roundToInt (lblPos.x - 10.0f * s),
                                                            juce::roundToInt (lblPos.y - 5.0f * s),
                                                            juce::roundToInt (20.0f * s),
                                                            juce::roundToInt (10.0f * s)),
                                      juce::Justification::centred, 1);
                }
            }

            // Minor intermediate ticks
            constexpr std::array<float, 6> minorDbs { -17.5f, -12.5f, -8.5f, -6.0f, -4.0f, -0.5f };
            for (const float db : minorDbs)
            {
                const float ang = dbToAngle (db);
                const auto p1 = pivot.getPointOnCircumference (arcR - 1.0f * s, ang);
                const auto p2 = pivot.getPointOnCircumference (arcR + 2.6f * s, ang);
                g.setColour ((db <= -10.0f ? inkRed : inkDark).withAlpha (0.75f));
                g.drawLine (p1.x, p1.y, p2.x, p2.y, std::max (0.7f, 0.85f * s));
            }

            // "GR" & "VU" legend on dial face
            if (s >= 0.60f)
            {
                g.setColour (inkDark.withAlpha (0.68f));
                g.setFont (font (std::max (6.0f, 7.2f * s), Weight::semibold));
                g.drawText ("GR dB",
                            juce::Rectangle<int> (juce::roundToInt (win.getCentreX() - 22.0f * s),
                                                  juce::roundToInt (win.getY() + win.getHeight() * 0.44f),
                                                  juce::roundToInt (44.0f * s),
                                                  juce::roundToInt (11.0f * s)),
                            juce::Justification::centred, false);
            }

            // Pivoted VU needle with subtle shadow
            const float needleAng = dbToAngle (bypassed ? 0.0f : reductionDb);
            const auto tip = pivot.getPointOnCircumference (arcR + 5.5f * s, needleAng);
            const auto base = pivot.getPointOnCircumference (18.0f * s, needleAng);

            g.setColour (tShadow().withAlpha (0.24f));
            g.drawLine (base.x + 1.6f * s, base.y + 1.4f * s, tip.x + 1.6f * s, tip.y + 1.4f * s, std::max (1.2f, 1.8f * s));

            g.setColour (bypassed ? tTextDim() : tVuInk());
            g.drawLine (base.x, base.y, tip.x, tip.y, std::max (1.2f, 1.7f * s));

            // Semi-circular dark pivot hub cap at bottom center of window
            const float hubR = 13.5f * s;
            g.setColour (colour::meterTrack);
            g.fillEllipse (win.getCentreX() - hubR, win.getBottom() - hubR * 0.52f, hubR * 2.0f, hubR * 1.4f);

            // Subtle curved glass highlight reflection across upper dial
            juce::Path glare;
            glare.startNewSubPath (win.getX(), win.getY());
            glare.lineTo          (win.getRight(), win.getY());
            glare.lineTo          (win.getRight(), win.getY() + win.getHeight() * 0.24f);
            glare.quadraticTo     (win.getCentreX(), win.getY() + win.getHeight() * 0.44f,
                                   win.getX(), win.getY() + win.getHeight() * 0.36f);
            glare.closeSubPath();
            juce::ColourGradient glassGrad (tSheen().withAlpha (0.20f), win.getX(), win.getY(),
                                            tClear(), win.getCentreX(), win.getY() + win.getHeight() * 0.44f, false);
            g.setGradientFill (glassGrad);
            g.fillPath (glare);
        }

        // Recessed inner border around glass window
        g.setColour (tDeep());
        g.drawRoundedRectangle (win, winCorner, std::max (1.0f, 1.4f * s));

        // Lower bakelite meter housing: left & right vertical louver ribs + center zero-adjust screw
        const float ribTop = win.getBottom() + 7.0f * s;
        const float ribBot = bezel.getBottom() - 7.0f * s;
        const float ribH = std::max (4.0f, ribBot - ribTop);
        const float ribW = std::max (1.6f, 2.8f * s);
        const float ribStep = 7.2f * s;

        for (int side = 0; side < 2; ++side)
        {
            const float startX = (side == 0) ? (bezel.getX() + 14.0f * s) : (bezel.getRight() - 14.0f * s - ribStep * 3.0f);
            for (int r = 0; r < 4; ++r)
            {
                const float rx = startX + static_cast<float> (r) * ribStep;
                const float extraTop = (r == 0 || r == 3) ? 2.5f * s : 0.0f;
                const auto slot = juce::Rectangle<float> (rx, ribTop + extraTop, ribW, std::max (2.0f, ribH - extraTop));
                g.setColour (tDeep());
                g.fillRoundedRectangle (slot, ribW * 0.4f);
                g.setColour (tSheen().withAlpha (0.09f));
                g.drawLine (slot.getRight() + 0.5f, slot.getY(), slot.getRight() + 0.5f, slot.getBottom(), std::max (0.6f, 0.8f * s));
            }
        }

        // Center circular zero-adjust trim screw
        const float screwCx = bezel.getCentreX();
        const float screwCy = (ribTop + ribBot) * 0.52f;
        const float screwR = 7.2f * s;
        g.setColour (tDeep());
        g.fillEllipse (screwCx - screwR, screwCy - screwR, screwR * 2.0f, screwR * 2.0f);
        g.setColour (tRaised());
        g.drawEllipse (screwCx - screwR, screwCy - screwR, screwR * 2.0f, screwR * 2.0f, std::max (0.8f, 1.0f * s));
        g.setColour (tPanel());
        g.fillEllipse (screwCx - screwR * 0.65f, screwCy - screwR * 0.65f, screwR * 1.3f, screwR * 1.3f);
        g.setColour (tDeep());
        g.drawLine (screwCx - screwR * 0.45f, screwCy - screwR * 0.25f,
                    screwCx + screwR * 0.45f, screwCy + screwR * 0.25f, std::max (1.0f, 1.3f * s));

        // Crisp numeric GR readout neatly centered directly below meter housing
        const juce::String grTxt = bypassed ? "BYPASSED"
                                            : (std::fabs (reductionDb) < 0.05f ? "0.0 dB GR"
                                                                               : (juce::String (reductionDb, 1) + " dB GR"));
        g.setColour (bypassed ? tTextDim() : tText().interpolatedWith (tTextDim(), 0.25f));
        g.setFont (monoFont (std::max (7.5f, 9.5f * s)));
        g.drawFittedText (grTxt,
                          juce::Rectangle<int> (juce::roundToInt (bezel.getX()),
                                                juce::roundToInt (bezel.getBottom() + 3.0f * s),
                                                juce::roundToInt (bezel.getWidth()),
                                                juce::roundToInt (14.0f * s)),
                          juce::Justification::centred, 1);
    }

    void MrMuCompView::paintDialScales (juce::Graphics& g, float ox, float oy, float s) const
    {
        const float dimAlpha = bypassed ? 0.55f : 1.0f;
        const auto silkInk  = tText().withAlpha (0.90f * dimAlpha);
        const auto silkDim  = tText().interpolatedWith (tTextDim(), 0.25f).withAlpha (0.78f * dimAlpha);
        const auto valueInk = tText().withAlpha (0.95f * dimAlpha);

        // Helper for subtle radial tick ring around fluted knobs
        auto drawTicks = [&] (float cx, float cy, float innerR, float tickLen, int count, bool emphasizeCenter)
        {
            const juce::Point<float> ctr { ox + cx * s, oy + cy * s };
            for (int i = 0; i < count; ++i)
            {
                const float frac = static_cast<float> (i) / static_cast<float> (count - 1);
                const float ang = rotaryStartAngle + frac * (rotaryEndAngle - rotaryStartAngle);
                const bool isEnd = (i == 0 || i == count - 1);
                const bool isMid = emphasizeCenter && (i == count / 2);
                const float len = (isEnd || isMid) ? tickLen * 1.35f : tickLen * 0.85f;
                const auto p1 = ctr.getPointOnCircumference (innerR * s, ang);
                const auto p2 = ctr.getPointOnCircumference ((innerR + len) * s, ang);
                g.setColour ((isMid ? silkInk : silkDim).withAlpha ((isMid || isEnd ? 0.85f : 0.45f) * dimAlpha));
                g.drawLine (p1.x, p1.y, p2.x, p2.y, std::max (0.85f, (isMid ? 1.4f : 1.0f) * s));
            }
        };

        // Top Row Labels
        g.setColour (silkInk);
        g.setFont (font (std::max (7.5f, 10.5f * s), Weight::semibold));
        g.drawFittedText ("I/O",           scaledRect (ox, oy, s, 224.0f, 76.0f,  68.0f, 14.0f), juce::Justification::centred, 1);
        g.drawFittedText ("INPUT",         scaledRect (ox, oy, s, 312.0f, 54.0f,  88.0f, 14.0f), juce::Justification::centred, 1);
        g.drawFittedText ("THRESHOLD",     scaledRect (ox, oy, s, 424.0f, 54.0f, 108.0f, 14.0f), juce::Justification::centred, 1);
        g.drawFittedText ("TIME CONSTANT", scaledRect (ox, oy, s, 544.0f, 54.0f, 124.0f, 14.0f), juce::Justification::centred, 1);

        // INPUT radial tick ring + endpoints
        drawTicks (356.0f, 124.0f, 34.0f, 4.2f, 13, true);
        if (s >= 0.65f)
        {
            g.setColour (silkDim);
            g.setFont (monoFont (std::max (6.5f, 8.8f * s)));
            g.drawText ("-24", scaledRect (ox, oy, s, 314.0f, 152.0f, 26.0f, 12.0f), juce::Justification::centredRight, false);
            g.drawText ("+24", scaledRect (ox, oy, s, 372.0f, 152.0f, 26.0f, 12.0f), juce::Justification::centredLeft, false);
        }

        // THRESHOLD numbered dial 0..10 (matching reference layout!)
        {
            const juce::Point<float> ctr { ox + 478.0f * s, oy + 124.0f * s };
            g.setFont (font (std::max (6.5f, 9.2f * s), Weight::medium));
            for (int n = 0; n <= 10; ++n)
            {
                const float frac = static_cast<float> (n) / 10.0f;
                const float ang = rotaryStartAngle + frac * (rotaryEndAngle - rotaryStartAngle);
                const auto p1 = ctr.getPointOnCircumference (33.0f * s, ang);
                const auto p2 = ctr.getPointOnCircumference (35.8f * s, ang);
                g.setColour (silkDim.withAlpha (0.55f * dimAlpha));
                g.drawLine (p1.x, p1.y, p2.x, p2.y, std::max (0.8f, 1.0f * s));

                if (s >= 0.60f)
                {
                    const auto np = ctr.getPointOnCircumference (42.5f * s, ang);
                    g.setColour (silkInk);
                    g.drawFittedText (juce::String (n),
                                      juce::Rectangle<int> (juce::roundToInt (np.x - 9.0f * s),
                                                            juce::roundToInt (np.y - 6.0f * s),
                                                            juce::roundToInt (18.0f * s),
                                                            juce::roundToInt (12.0f * s)),
                                      juce::Justification::centred, 1);
                }
            }
        }

        // TIME CONSTANT 6-position arc numerals 1..6 (matching reference layout!)
        {
            const juce::Point<float> ctr { ox + 606.0f * s, oy + 124.0f * s };
            const int curPos = std::clamp (juce::roundToInt (timeConstKnob->getValue()), 0, 5);
            g.setFont (font (std::max (6.8f, 9.8f * s), Weight::semibold));
            for (int idx = 0; idx < 6; ++idx)
            {
                const float frac = static_cast<float> (idx) / 5.0f;
                const float ang = switchStartAngle + frac * (switchEndAngle - switchStartAngle);
                const auto np = ctr.getPointOnCircumference (39.5f * s, ang);
                const bool activeDetent = (idx == curPos);
                g.setColour (activeDetent ? colour::warning.withAlpha (dimAlpha) : silkInk);
                g.drawFittedText (juce::String (idx + 1),
                                  juce::Rectangle<int> (juce::roundToInt (np.x - 9.0f * s),
                                                        juce::roundToInt (np.y - 6.5f * s),
                                                        juce::roundToInt (18.0f * s),
                                                        juce::roundToInt (13.0f * s)),
                                  juce::Justification::centred, 1);
            }
        }

        // Branding Silkscreen (right-mid between Top Row & Bottom Row, matching reference position)
        {
            const auto brandArea = scaledRect (ox, oy, s, 510.0f, 182.0f, 174.0f, 24.0f);
            g.setColour (tShadow().withAlpha (0.35f));
            g.setFont (displayFont (std::max (11.0f, 22.0f * s)));
            g.drawFittedText ("Mr MUComp", brandArea.translated (0, 1), juce::Justification::centred, 1, 0.7f);

            g.setColour (tText().withAlpha (0.94f * dimAlpha));
            g.drawFittedText ("Mr MUComp", brandArea, juce::Justification::centred, 1, 0.7f);

            g.setColour (tText().interpolatedWith (tTextDim(), 0.25f).withAlpha (0.76f * dimAlpha));
            g.setFont (font (std::max (6.5f, 8.8f * s), Weight::medium));
            g.drawFittedText ("Holy Grail Of Compressors",
                              scaledRect (ox, oy, s, 504.0f, 205.0f, 186.0f, 13.0f),
                              juce::Justification::centred, 1, 0.75f);
        }

        // Bottom Row Labels
        g.setColour (silkInk);
        g.setFont (font (std::max (7.5f, 10.5f * s), Weight::semibold));
        g.drawFittedText ("SC FILTER", scaledRect (ox, oy, s,  66.0f, 226.0f, 88.0f, 14.0f), juce::Justification::centred, 1);
        g.drawFittedText ("DC",        scaledRect (ox, oy, s, 188.0f, 226.0f, 88.0f, 14.0f), juce::Justification::centred, 1);
        g.drawFittedText ("OUTPUT",    scaledRect (ox, oy, s, 312.0f, 226.0f, 88.0f, 14.0f), juce::Justification::centred, 1);
        g.drawFittedText ("EXT SC",    scaledRect (ox, oy, s, 438.0f, 234.0f, 80.0f, 14.0f), juce::Justification::centred, 1);
        g.drawFittedText ("MIX",       scaledRect (ox, oy, s, 554.0f, 226.0f, 88.0f, 14.0f), juce::Justification::centred, 1);

        // Bottom Row Tick Rings & Endpoint Legends
        drawTicks (110.0f, 278.0f, 33.0f, 3.8f, 11, false);
        drawTicks (232.0f, 278.0f, 33.0f, 3.8f, 11, false);
        drawTicks (356.0f, 278.0f, 33.0f, 3.8f, 13, true);
        drawTicks (598.0f, 278.0f, 33.0f, 3.8f, 11, false);

        if (s >= 0.65f)
        {
            g.setColour (silkDim);
            g.setFont (monoFont (std::max (6.5f, 8.6f * s)));
            // SC FILTER: OFF / 1k
            g.drawText ("OFF", scaledRect (ox, oy, s,  66.0f, 307.0f, 26.0f, 12.0f), juce::Justification::centredRight, false);
            g.drawText ("1k",  scaledRect (ox, oy, s, 128.0f, 307.0f, 24.0f, 12.0f), juce::Justification::centredLeft, false);
            // DC: 0 / 10
            g.drawText ("0",   scaledRect (ox, oy, s, 194.0f, 307.0f, 20.0f, 12.0f), juce::Justification::centredRight, false);
            g.drawText ("10",  scaledRect (ox, oy, s, 250.0f, 307.0f, 22.0f, 12.0f), juce::Justification::centredLeft, false);
            // OUTPUT: -24 / dB / +24
            g.drawText ("-24", scaledRect (ox, oy, s, 312.0f, 307.0f, 26.0f, 12.0f), juce::Justification::centredRight, false);
            g.drawText ("dB",  scaledRect (ox, oy, s, 344.0f, 310.0f, 24.0f, 11.0f), juce::Justification::centred, false);
            g.drawText ("+24", scaledRect (ox, oy, s, 374.0f, 307.0f, 26.0f, 12.0f), juce::Justification::centredLeft, false);
            // MIX: 0 / % / 100
            g.drawText ("0",   scaledRect (ox, oy, s, 560.0f, 307.0f, 20.0f, 12.0f), juce::Justification::centredRight, false);
            g.drawText ("%",   scaledRect (ox, oy, s, 588.0f, 310.0f, 20.0f, 11.0f), juce::Justification::centred, false);
            g.drawText ("100", scaledRect (ox, oy, s, 616.0f, 307.0f, 26.0f, 12.0f), juce::Justification::centredLeft, false);
        }

        // Crisp Live Mono Value Readouts Underneath Each Control
        g.setColour (valueInk);
        g.setFont (monoFont (std::max (7.2f, 9.5f * s)));

        // Top row readouts
        const float threshDial = static_cast<float> (thresholdKnob->getValue());
        const juce::String threshTxt = s >= 0.82f
            ? (juce::String (threshDial, 1) + " (" + juce::String (juce::roundToInt (dsp::mrMuComp::thresholdDb (threshDial))) + " dB)")
            : juce::String (threshDial, 1);

        g.drawFittedText (formatSignedDb (inputKnob->getValue()),
                          scaledRect (ox, oy, s, 312.0f, 170.0f, 88.0f, 15.0f), juce::Justification::centred, 1);
        g.drawFittedText (threshTxt,
                          scaledRect (ox, oy, s, 428.0f, 170.0f, 100.0f, 15.0f), juce::Justification::centred, 1);
        g.drawFittedText (formatTimeConstant (juce::roundToInt (timeConstKnob->getValue())),
                          scaledRect (ox, oy, s, 554.0f, 160.0f, 104.0f, 15.0f), juce::Justification::centred, 1);

        // Bottom row readouts
        const float dcDial = static_cast<float> (dcBiasKnob->getValue());
        const juce::String dcTxt = s >= 0.82f
            ? (juce::String (dcDial, 1) + " (" + juce::String (dsp::mrMuComp::dcBiasRatio (dcDial), 1) + ":1)")
            : juce::String (dcDial, 1);

        g.drawFittedText (formatScFilter (scFilterKnob->getValue()),
                          scaledRect (ox, oy, s,  66.0f, 324.0f, 88.0f, 15.0f), juce::Justification::centred, 1);
        g.drawFittedText (dcTxt,
                          scaledRect (ox, oy, s, 182.0f, 324.0f, 100.0f, 15.0f), juce::Justification::centred, 1);
        g.drawFittedText (formatSignedDb (outputKnob->getValue()),
                          scaledRect (ox, oy, s, 312.0f, 324.0f, 88.0f, 15.0f), juce::Justification::centred, 1);
        g.drawFittedText (juce::String (juce::roundToInt (mixKnob->getValue() * 100.0)) + "%",
                          scaledRect (ox, oy, s, 554.0f, 324.0f, 88.0f, 15.0f), juce::Justification::centred, 1);

        // Subtle "Mr Music Studio" bottom-center engraved badge (clear of bottom-right resize handle)
        g.setColour (tText().interpolatedWith (tTextDim(), 0.25f).withAlpha (0.42f));
        g.setFont (font (std::max (6.5f, 8.2f * s), Weight::semibold));
        g.drawFittedText ("MR MUSIC STUDIO",
                          scaledRect (ox, oy, s, 260.0f, 344.0f, 200.0f, 12.0f),
                          juce::Justification::centred, 1);
    }

    void MrMuCompView::paintStatusLeds (juce::Graphics& g, float ox, float oy, float s) const
    {
        auto drawJewelLed = [&] (float cx, float cy, bool lit, juce::Colour glowCol)
        {
            const float x = ox + cx * s;
            const float y = oy + cy * s;
            const float r = std::max (2.6f, 4.2f * s);

            if (lit)
            {
                juce::ColourGradient halo (glowCol.withAlpha (0.45f), x, y,
                                           glowCol.withAlpha (0.0f), x + r * 3.0f, y, true);
                g.setGradientFill (halo);
                g.fillEllipse (x - r * 3.0f, y - r * 3.0f, r * 6.0f, r * 6.0f);
            }

            // Metallic LED bezel
            g.setColour (tPanel());
            g.fillEllipse (x - r - 1.1f * s, y - r - 1.1f * s, (r + 1.1f * s) * 2.0f, (r + 1.1f * s) * 2.0f);

            // Jewel lens
            if (lit)
            {
                juce::ColourGradient jewel (glowCol.brighter (0.55f), x - r * 0.35f, y - r * 0.35f,
                                            glowCol.darker (0.25f), x + r, y + r, true);
                g.setGradientFill (jewel);
            }
            else
            {
                g.setColour (tRaised());
            }
            g.fillEllipse (x - r, y - r, r * 2.0f, r * 2.0f);

            // Specular highlight dot on jewel
            g.setColour (tSheen().withAlpha (lit ? 0.72f : 0.16f));
            g.fillEllipse (x - r * 0.45f, y - r * 0.50f, r * 0.55f, r * 0.45f);
        };

        // I/O warm amber jewel lamp (below I/O toggle)
        drawJewelLed (258.0f, 157.0f, ! bypassed, colour::warning);
        g.setColour (bypassed ? tTextDim() : colour::warning);
        g.setFont (monoFont (std::max (6.8f, 8.6f * s)));
        g.drawFittedText (bypassed ? "BYP" : "ON",
                          scaledRect (ox, oy, s, 230.0f, 166.0f, 56.0f, 13.0f),
                          juce::Justification::centred, 1);

        // EXT SC indicator LED (below EXT SC toggle)
        const bool hasKey = sidechainChannel > 0;
        const bool extActive = ! bypassed && extScOn;
        const juce::Colour scCol = hasKey ? colour::solo : colour::warning;
        drawJewelLed (478.0f, 312.0f, extActive, scCol);

        juce::String scTxt = "INT";
        juce::Colour scTxtCol = tTextDim().withAlpha (bypassed ? 0.55f : 0.85f);
        if (extScOn)
        {
            if (hasKey)
            {
                scTxt = "CH " + juce::String (sidechainChannel);
                scTxtCol = colour::solo.withAlpha (bypassed ? 0.55f : 1.0f);
            }
            else
            {
                scTxt = "NO KEY";
                scTxtCol = colour::warning.withAlpha (bypassed ? 0.55f : 1.0f);
            }
        }
        g.setColour (scTxtCol);
        g.setFont (monoFont (std::max (6.8f, 8.8f * s)));
        g.drawFittedText (scTxt,
                          scaledRect (ox, oy, s, 444.0f, 324.0f, 68.0f, 14.0f),
                          juce::Justification::centred, 1);
    }

    // -----------------------------------------------------------------------------------------
    void MrMuCompView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);

        const float s = currentScale();
        const float drawW = static_cast<float> (baseWidth) * s;
        const float drawH = static_cast<float> (baseHeight) * s;
        const float ox = (static_cast<float> (getWidth())  - drawW) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - drawH) * 0.5f;

        // Top DAW Wrapper Header Bar (y: 0..34, follows active Music Studio look tokens)
        const auto header = scaledRectF (ox, oy, s, 0.0f, 0.0f, static_cast<float> (baseWidth), 34.0f);
        g.setColour (colour::raised);
        g.fillRect (header);
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (header.getBottom() - 1.0f), header.getX(), header.getRight());

        g.setColour (colour::text);
        g.setFont (font (std::max (8.5f, 12.5f * s), Weight::semibold));
        g.drawFittedText ("Mr MUComp", scaledRect (ox, oy, s, 10.0f, 6.0f, 84.0f, 22.0f), juce::Justification::centredLeft, 1, 0.72f);

        // Vintage Brushed Dark-Metal Faceplate (y: 34..360)
        paintFaceplate (g, ox, oy, s);

        // Centerpiece Warm-Backlit Analog GR VU Meter (top-left of faceplate)
        paintVuMeter (g, scaledRectF (ox, oy, s, 62.0f, 56.0f, 148.0f, 114.0f), s);

        // Dial scales, labels, branding silkscreen & live mono readouts
        paintDialScales (g, ox, oy, s);

        // Jewel status LEDs & toggle captions
        paintStatusLeds (g, ox, oy, s);

        // Live resize % badge while dragging the corner resize handle
        if (draggingScale)
        {
            const auto badge = scaledRectF (ox, oy, s, static_cast<float> (baseWidth) - 82.0f,
                                            static_cast<float> (baseHeight) - 34.0f, 58.0f, 20.0f);
            g.setColour (colour::accent);
            g.fillRoundedRectangle (badge, size::radiusSmall * s);
            g.setColour (colour::onAccent);
            g.setFont (monoFont (std::max (7.5f, 10.5f * s)));
            g.drawFittedText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                              badge.toNearestInt(), juce::Justification::centred, 1);
        }
    }
}
