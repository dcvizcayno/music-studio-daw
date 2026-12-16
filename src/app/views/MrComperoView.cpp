#include "MrComperoView.h"
#include "EffectEditor.h"
#include "EffectPresetView.h"

#include "../EffectPresets.h"
#include "../SetupSettings.h"

#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr float kPi = juce::MathConstants<float>::pi;
        constexpr float kRotaryStart = kPi * 1.25f;
        constexpr float kRotaryEnd = kPi * 2.75f;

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

        // Live theme-bound rack faceplate palette (ADR-0195, zero hardcoded hex)
        constexpr LiveColour kChassisTop    { [] { return tRaised().interpolatedWith (tCtrl(), 0.25f); } };
        constexpr LiveColour kChassisBottom { [] { return tDeep().interpolatedWith (tPanel(), 0.55f); } };
        constexpr LiveColour kRackEarBg     { [] { return tDeep(); } };
        constexpr LiveColour kPanelFill     { [] { return tPanel(); } };
        constexpr LiveColour kPanelBorder   { [] { return tLineStr().withAlpha (0.85f); } };
        constexpr LiveColour kSilkText      { [] { return tText(); } };
        constexpr LiveColour kSilkDim       { [] { return tTextDim(); } };
        constexpr LiveColour kVuCreamCenter { [] { return tVuCentre(); } };
        constexpr LiveColour kVuCreamEdge   { [] { return tVuEdge(); } };
        constexpr LiveColour kVuDimCenter   { [] { return tVuDimCentre(); } };
        constexpr LiveColour kVuDimEdge     { [] { return tVuDimEdge(); } };
        constexpr LiveColour kVuInk         { [] { return tVuInk(); } };
        constexpr LiveColour kVuRed         { [] { return tVuRed(); } };
        constexpr LiveColour kVcaGlow       { [] { return colour::solo; } };
        constexpr LiveColour kFetGlow       { [] { return colour::warning; } };
        constexpr LiveColour kOptoGlow      { [] { return colour::success; } };
        constexpr LiveColour kExtAmber      { [] { return colour::warning; } };
        constexpr LiveColour kPowerWhite    { [] { return tText(); } };
        constexpr LiveColour kOsGlow        { [] { return colour::accent; } };

        juce::Rectangle<int> scaledRect (float ox, float oy, float s, float x, float y, float w, float h)
        {
            return { juce::roundToInt (ox + x * s), juce::roundToInt (oy + y * s),
                     std::max (1, juce::roundToInt (w * s)), std::max (1, juce::roundToInt (h * s)) };
        }

        juce::Rectangle<float> scaledRectF (float ox, float oy, float s, float x, float y, float w, float h)
        {
            return { ox + x * s, oy + y * s, w * s, h * s };
        }

        juce::String middot()
        {
            return juce::String (" ") + juce::String::charToString (0x00b7) + " ";
        }

        juce::String multiplySign()
        {
            return juce::String::charToString (0x00d7);
        }

        float readParamValue (const model::Effect& e, const char* id, float fallback)
        {
            if (const auto it = e.params.find (id); it != e.params.end())
                return it->second;
            return fallback;
        }

        bool paramsMatchValues (const model::Effect& e, const std::vector<float>& values)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
            for (size_t i = 0; i < specs.size() && i < values.size(); ++i)
            {
                if (std::string_view (specs[i].id) == "power")
                    continue;
                const float now = readParamValue (e, specs[i].id, specs[i].defaultValue);
                const float tol = 0.002f * std::max (1.0f, std::fabs (values[i]));
                if (std::fabs (now - values[i]) > tol)
                    return false;
            }
            return true;
        }
    }

    // =========================================================================================
    // Bottom-right aspect-locked corner resize handle (50% - 200%)
    // =========================================================================================
    struct MrComperoView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrComperoView& o) : owner (o)
        {
            setTooltip ("Drag to resize (50% - 200%). Double-click resets to 100%. Right-click for zoom presets.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (2.0f);
            g.setColour (hovering || dragging ? colour::accent : kSilkDim.withAlpha (0.7f));
            for (int i = 0; i < 3; ++i)
            {
                const float inset = 2.5f + static_cast<float> (i) * 4.0f;
                g.drawLine (r.getRight() - inset, r.getBottom(), r.getRight(), r.getBottom() - inset, 1.4f);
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrComperoView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrComperoView::baseHeight);
            const float next = MrComperoView::clampScale (startScale + (std::fabs (dx) >= std::fabs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrComperoView::defaultScale);
        }

        MrComperoView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================================
    // Custom pure-vector hardware rotary knob (fluted main dial & metallic trim pot)
    // =========================================================================================
    struct MrComperoView::HardwareKnob final : public juce::Component, public juce::SettableTooltipClient
    {
        enum class Style { flutedMain, metalTrim };

        HardwareKnob (MrComperoView& o, Style st, juce::String displayLabel,
                      double minV, double maxV, double defV, bool logScale)
            : owner (o), style (st), label (std::move (displayLabel)),
              minVal (minV), maxVal (maxV), defaultVal (defV), value (defV), logarithmic (logScale)
        {
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            setRepaintsOnMouseActivity (true);
        }

        [[nodiscard]] double getValue() const noexcept { return value; }
        [[nodiscard]] bool isDragging() const noexcept { return dragging; }

        void setValue (double v, bool notify = false)
        {
            const double clamped = juce::jlimit (minVal, maxVal, std::isfinite (v) ? v : defaultVal);
            if (std::fabs (clamped - value) <= 1.0e-7 && ! notify)
                return;
            value = clamped;
            repaint();
            if (notify && onValueChange)
                onValueChange (value);
        }

        [[nodiscard]] float normalized() const noexcept
        {
            if (maxVal <= minVal)
                return 0.0f;
            if (logarithmic && minVal > 0.0)
            {
                const double logMin = std::log (minVal);
                const double logMax = std::log (maxVal);
                const double cur = std::log (std::max (minVal, value));
                return static_cast<float> (juce::jlimit (0.0, 1.0, (cur - logMin) / (logMax - logMin)));
            }
            return static_cast<float> (juce::jlimit (0.0, 1.0, (value - minVal) / (maxVal - minVal)));
        }

        [[nodiscard]] double fromNormalized (double norm) const noexcept
        {
            const double t = juce::jlimit (0.0, 1.0, norm);
            if (logarithmic && minVal > 0.0)
            {
                const double logMin = std::log (minVal);
                const double logMax = std::log (maxVal);
                return std::exp (logMin + t * (logMax - logMin));
            }
            return minVal + t * (maxVal - minVal);
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto bounds = getLocalBounds().toFloat();
            const auto centre = bounds.getCentre();
            const float alpha = owner.bypassed ? 0.50f : 1.0f;
            const float norm = normalized();
            const float angle = kRotaryStart + norm * (kRotaryEnd - kRotaryStart);

            if (style == Style::flutedMain)
            {
                const float rBody = std::min (bounds.getWidth(), bounds.getHeight()) * 0.375f;
                const float rDotRing = rBody + 5.0f * s;

                // 11 crisp calibrated white dots around perimeter
                constexpr int numDots = 11;
                for (int i = 0; i < numDots; ++i)
                {
                    const float t = static_cast<float> (i) / static_cast<float> (numDots - 1);
                    const float a = kRotaryStart + t * (kRotaryEnd - kRotaryStart);
                    const auto pt = centre.getPointOnCircumference (rDotRing, a);
                    const bool major = (i == 0 || i == 5 || i == 10);
                    const float dotR = (major ? 1.55f : 1.15f) * s;
                    g.setColour ((major ? kSilkText : kSilkDim).withAlpha (alpha * (major ? 0.95f : 0.78f)));
                    g.fillEllipse (pt.x - dotR, pt.y - dotR, dotR * 2.0f, dotR * 2.0f);
                }

                // Soft drop shadow
                g.setColour (tShadow().withAlpha (0.55f * alpha));
                g.fillEllipse (centre.x - rBody + 1.0f * s, centre.y - rBody + 2.4f * s, rBody * 2.0f, rBody * 2.0f);

                // Fluted scalloped outer skirt (12 tactile flutes)
                juce::Path flutePath;
                constexpr int flutes = 12;
                constexpr int steps = flutes * 6;
                for (int i = 0; i <= steps; ++i)
                {
                    const float a = (static_cast<float> (i) / static_cast<float> (steps)) * (2.0f * kPi) + angle;
                    const float wave = 0.5f + 0.5f * std::cos (static_cast<float> (flutes) * (a - angle));
                    const float r = rBody * (0.93f + 0.07f * wave);
                    const float px = centre.x + std::sin (a) * r;
                    const float py = centre.y - std::cos (a) * r;
                    if (i == 0) flutePath.startNewSubPath (px, py);
                    else flutePath.lineTo (px, py);
                }
                flutePath.closeSubPath();

                juce::ColourGradient skirtGrad (tCtrl().withAlpha (alpha), centre.x - rBody * 0.4f, centre.y - rBody,
                                                colour::meterTrack.withAlpha (alpha), centre.x + rBody * 0.4f, centre.y + rBody, false);
                g.setGradientFill (skirtGrad);
                g.fillPath (flutePath);

                g.setColour (((dragging || hovered) ? tLineStr() : tCtrlHov()).withAlpha (alpha * 0.85f));
                g.strokePath (flutePath, juce::PathStrokeType (std::max (0.8f, 1.0f * s)));

                // Inner beveled matte charcoal cap
                const float rCap = rBody * 0.78f;
                juce::ColourGradient capGrad (tRaised().withAlpha (alpha), centre.x, centre.y - rCap,
                                              colour::meterTrack.withAlpha (alpha), centre.x, centre.y + rCap, false);
                g.setGradientFill (capGrad);
                g.fillEllipse (centre.x - rCap, centre.y - rCap, rCap * 2.0f, rCap * 2.0f);

                // Metallic specular top rim
                g.setColour ((dragging ? colour::accent : kSilkText).withAlpha (alpha * (dragging ? 0.85f : 0.25f)));
                g.drawEllipse (centre.x - rCap, centre.y - rCap, rCap * 2.0f, rCap * 2.0f, std::max (0.8f, 1.1f * s));

                // Crisp white hardware pointer line
                const auto pInner = centre.getPointOnCircumference (rCap * 0.22f, angle);
                const auto pOuter = centre.getPointOnCircumference (rCap * 0.94f, angle);
                g.setColour (kSilkText.withAlpha (alpha));
                g.drawLine ({ pInner, pOuter }, std::max (1.4f, 2.1f * s));
            }
            else
            {
                // Brushed silver/chrome miniature metallic trim pot inside generous 44x44 touch hitbox
                const float rOuter = 13.0f * s;
                const float rNut = 10.6f * s;
                const float rShaft = 7.4f * s;

                // Subtle touch hover ring
                if (hovered || dragging)
                {
                    g.setColour ((dragging ? colour::accent : kSilkText).withAlpha (0.28f));
                    g.drawEllipse (centre.x - rOuter - 2.5f * s, centre.y - rOuter - 2.5f * s,
                                   (rOuter + 2.5f * s) * 2.0f, (rOuter + 2.5f * s) * 2.0f, std::max (1.0f, 1.2f * s));
                }

                // Drop shadow
                g.setColour (tShadow().withAlpha (0.60f * alpha));
                g.fillEllipse (centre.x - rOuter + 0.8f * s, centre.y - rOuter + 1.8f * s, rOuter * 2.0f, rOuter * 2.0f);

                // Outer washer ring
                juce::ColourGradient washerGrad (tText().interpolatedWith (tTextDim(), 0.25f).withAlpha (alpha), centre.x - rOuter, centre.y - rOuter,
                                                 tCtrlHov().withAlpha (alpha), centre.x + rOuter, centre.y + rOuter, false);
                g.setGradientFill (washerGrad);
                g.fillEllipse (centre.x - rOuter, centre.y - rOuter, rOuter * 2.0f, rOuter * 2.0f);

                // Hex nut collar
                juce::Path hex;
                for (int i = 0; i < 6; ++i)
                {
                    const float a = static_cast<float> (i) * (kPi / 3.0f) + kPi / 6.0f;
                    const float px = centre.x + std::cos (a) * rNut;
                    const float py = centre.y + std::sin (a) * rNut;
                    if (i == 0) hex.startNewSubPath (px, py);
                    else hex.lineTo (px, py);
                }
                hex.closeSubPath();
                juce::ColourGradient nutGrad (tTextDim().withAlpha (alpha), centre.x, centre.y - rNut,
                                              tCtrl().withAlpha (alpha), centre.x, centre.y + rNut, false);
                g.setGradientFill (nutGrad);
                g.fillPath (hex);
                g.setColour (colour::meterTrack.withAlpha (alpha));
                g.strokePath (hex, juce::PathStrokeType (std::max (0.7f, 0.9f * s)));

                // Inner rotary metal cap
                juce::ColourGradient shaftGrad (tCtrlHov().withAlpha (alpha), centre.x - rShaft, centre.y - rShaft,
                                                tPanel().withAlpha (alpha), centre.x + rShaft, centre.y + rShaft, false);
                g.setGradientFill (shaftGrad);
                g.fillEllipse (centre.x - rShaft, centre.y - rShaft, rShaft * 2.0f, rShaft * 2.0f);
                g.setColour (tTextDim().withAlpha (0.55f * alpha));
                g.drawEllipse (centre.x - rShaft, centre.y - rShaft, rShaft * 2.0f, rShaft * 2.0f, std::max (0.7f, 0.9f * s));

                // Red/white micro-dot pointer matching classic rack trim pots
                const auto p1 = centre.getPointOnCircumference (rShaft * 0.15f, angle);
                const auto p2 = centre.getPointOnCircumference (rShaft * 0.88f, angle);
                g.setColour (colour::danger.withAlpha (alpha));
                g.drawLine ({ p1, p2 }, std::max (1.4f, 1.8f * s));
                const auto tip = centre.getPointOnCircumference (rShaft * 0.80f, angle);
                g.setColour (kSilkText.withAlpha (alpha));
                g.fillEllipse (tip.x - 1.1f * s, tip.y - 1.1f * s, 2.2f * s, 2.2f * s);
            }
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
            gestureStarted = false;
            dragStartNorm = static_cast<double> (normalized());
            lastDragY = e.position.y;
            accumulatedNorm = dragStartNorm;
            notifyDragOverlay (true);
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float dy = lastDragY - e.position.y;
            lastDragY = e.position.y;
            if (std::fabs (dy) < 0.001f)
                return;

            if (! gestureStarted)
            {
                gestureStarted = true;
                if (onDragStart)
                    onDragStart();
            }

            const double sensitivity = e.mods.isShiftDown() ? 800.0 : 160.0;
            accumulatedNorm = juce::jlimit (0.0, 1.0, accumulatedNorm + static_cast<double> (dy) / sensitivity);
            setValue (fromNormalized (accumulatedNorm), true);
            notifyDragOverlay (true);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (! dragging)
                return;
            dragging = false;
            if (gestureStarted && onDragEnd)
                onDragEnd();
            gestureStarted = false;
            notifyDragOverlay (false);
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            if (onDragStart)
                onDragStart();
            setValue (defaultVal, true);
            if (onDragEnd)
                onDragEnd();
            notifyDragOverlay (false);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::fabs (wheel.deltaY) < 1.0e-5f)
                return;
            const double step = (e.mods.isShiftDown() ? 0.008 : 0.04) * (wheel.deltaY > 0.0f ? 1.0 : -1.0);
            if (onDragStart)
                onDragStart();
            setValue (fromNormalized (static_cast<double> (normalized()) + step), true);
            if (onDragEnd)
                onDragEnd();
        }

        void notifyDragOverlay (bool show)
        {
            if (onDragOverlay)
                onDragOverlay (show, label, value, getBounds().toFloat().getCentre());
        }

        std::function<void()> onDragStart;
        std::function<void()> onDragEnd;
        std::function<void (double)> onValueChange;
        std::function<void (bool, const juce::String&, double, juce::Point<float>)> onDragOverlay;

        MrComperoView& owner;
        Style style;
        juce::String label;
        double minVal = 0.0;
        double maxVal = 1.0;
        double defaultVal = 0.0;
        double value = 0.0;
        bool logarithmic = false;
        bool hovered = false;
        bool dragging = false;
        bool gestureStarted = false;
        double dragStartNorm = 0.0;
        double accumulatedNorm = 0.0;
        float lastDragY = 0.0f;
    };

    // =========================================================================================
    // Custom illuminated hardware pushbutton (POWER, EXT, VCA, FET, OPTO)
    // =========================================================================================
    struct MrComperoView::HardwarePushButton final : public juce::Component, public juce::SettableTooltipClient
    {
        enum class Variant { powerWhite, extAmber, circuitMode };

        HardwarePushButton (MrComperoView& o, Variant v, juce::String text, juce::Colour glowCol)
            : owner (o), variant (v), label (std::move (text)), glowColour (glowCol)
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setRepaintsOnMouseActivity (true);
        }

        void setActive (bool isOn)
        {
            if (active != isOn)
            {
                active = isOn;
                repaint();
            }
        }

        void setSecondaryWarning (bool warn)
        {
            if (secondaryWarning != warn)
            {
                secondaryWarning = warn;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto b = getLocalBounds().toFloat();
            const float unitAlpha = (variant == Variant::powerWhite) ? 1.0f : (owner.bypassed ? 0.50f : 1.0f);

            if (variant == Variant::powerWhite || variant == Variant::extAmber)
            {
                // Rectangular backlit hardware rocker/lens with label underneath
                const float lensW = std::min (b.getWidth() - 10.0f * s, 38.0f * s);
                const float lensH = 19.0f * s;
                const auto bezel = juce::Rectangle<float> (lensW + 4.0f * s, lensH + 4.0f * s)
                                       .withCentre ({ b.getCentreX(), b.getY() + 15.0f * s });
                const auto lens = bezel.reduced (2.0f * s);

                // Recessed dark housing
                g.setColour (tDeep().withAlpha (unitAlpha));
                g.fillRoundedRectangle (bezel, 3.0f * s);
                g.setColour (((hovered) ? tLineStr() : tCtrlHov()).withAlpha (unitAlpha));
                g.drawRoundedRectangle (bezel, 3.0f * s, std::max (0.8f, 1.0f * s));

                if (active)
                {
                    const auto litCol = (variant == Variant::extAmber && secondaryWarning)
                                            ? colour::warning.withAlpha (0.85f)
                                            : glowColour;
                    // Soft halo
                    g.setColour (litCol.withAlpha (0.28f * unitAlpha));
                    g.fillRoundedRectangle (bezel.expanded (2.5f * s), 5.0f * s);

                    // Illuminated acrylic face
                    juce::ColourGradient grad (litCol.brighter (0.25f).withAlpha (unitAlpha), lens.getCentreX(), lens.getY(),
                                               litCol.darker (0.18f).withAlpha (unitAlpha), lens.getCentreX(), lens.getBottom(), false);
                    g.setGradientFill (grad);
                    g.fillRoundedRectangle (lens, 2.0f * s);

                    // Bright inner filament core
                    g.setColour (tSheen().withAlpha (0.45f * unitAlpha));
                    g.fillRoundedRectangle (lens.reduced (3.5f * s, 4.0f * s), 1.5f * s);
                }
                else
                {
                    juce::ColourGradient offGrad (tRaised().withAlpha (unitAlpha), lens.getCentreX(), lens.getY(),
                                                  tPanel().withAlpha (unitAlpha), lens.getCentreX(), lens.getBottom(), false);
                    g.setGradientFill (offGrad);
                    g.fillRoundedRectangle (lens, 2.0f * s);
                    g.setColour (tCtrlHov().withAlpha (0.6f * unitAlpha));
                    g.drawRoundedRectangle (lens, 2.0f * s, std::max (0.7f, 0.8f * s));
                }

                // Silkscreen legend beneath switch
                g.setColour ((active ? kSilkText : kSilkDim).withAlpha (unitAlpha));
                g.setFont (font (std::max (8.0f, 9.5f * s), Weight::semibold));
                g.drawText (label,
                            juce::Rectangle<float> (b.getX(), bezel.getBottom() + 2.0f * s, b.getWidth(), 14.0f * s).toNearestInt(),
                            juce::Justification::centred, false);
            }
            else
            {
                // Circuit Mode pushbutton (VCA / FET / OPTO): silkscreen label on top, tactile illuminated cap below
                const auto textRect = juce::Rectangle<float> (b.getX(), b.getY(), b.getWidth(), 14.0f * s);
                g.setColour ((active ? kSilkText : kSilkDim).withAlpha (unitAlpha));
                g.setFont (font (std::max (8.0f, 9.5f * s), Weight::semibold));
                g.drawText (label, textRect.toNearestInt(), juce::Justification::centred, false);

                const auto bezel = juce::Rectangle<float> (b.getX() + 3.0f * s, b.getY() + 15.0f * s,
                                                           b.getWidth() - 6.0f * s, b.getHeight() - 18.0f * s);
                const auto cap = bezel.reduced (2.0f * s);

                // Recessed switch socket
                g.setColour (tDeep().withAlpha (unitAlpha));
                g.fillRoundedRectangle (bezel, 3.0f * s);
                g.setColour (((hovered) ? tLineStr() : tCtrlHov()).withAlpha (unitAlpha));
                g.drawRoundedRectangle (bezel, 3.0f * s, std::max (0.8f, 1.0f * s));

                if (active)
                {
                    // Subtle ambient backlight around cap
                    g.setColour (glowColour.withAlpha (0.20f * unitAlpha));
                    g.fillRoundedRectangle (bezel.expanded (1.5f * s), 4.0f * s);

                    juce::ColourGradient capGrad (glowColour.interpolatedWith (tCtrl(), 0.58f).withAlpha (unitAlpha),
                                                  cap.getCentreX(), cap.getY(),
                                                  tPanel().withAlpha (unitAlpha),
                                                  cap.getCentreX(), cap.getBottom(), false);
                    g.setGradientFill (capGrad);
                    g.fillRoundedRectangle (cap, 2.0f * s);

                    // Bright illuminated LED strip across top of button cap
                    const auto led = juce::Rectangle<float> (cap.getX() + 6.0f * s, cap.getY() + 3.0f * s,
                                                             cap.getWidth() - 12.0f * s, 3.2f * s);
                    g.setColour (glowColour.withAlpha (unitAlpha));
                    g.fillRoundedRectangle (led, 1.5f * s);

                    // Crisp ON state text inside cap
                    g.setColour (kSilkText.withAlpha (unitAlpha));
                    g.setFont (monoFont (std::max (7.0f, 8.2f * s)));
                    g.drawText ("ON", cap.withTrimmedTop (6.5f * s).toNearestInt(), juce::Justification::centred, false);

                    g.setColour (glowColour.withAlpha (0.75f * unitAlpha));
                    g.drawRoundedRectangle (cap, 2.0f * s, std::max (0.8f, 1.0f * s));
                }
                else
                {
                    juce::ColourGradient capGrad (tCtrl().withAlpha (unitAlpha), cap.getCentreX(), cap.getY(),
                                                  tPanel().withAlpha (unitAlpha), cap.getCentreX(), cap.getBottom(), false);
                    g.setGradientFill (capGrad);
                    g.fillRoundedRectangle (cap, 2.0f * s);

                    const auto led = juce::Rectangle<float> (cap.getX() + 6.0f * s, cap.getY() + 3.0f * s,
                                                             cap.getWidth() - 12.0f * s, 2.6f * s);
                    g.setColour (colour::meterTrack.withAlpha (unitAlpha));
                    g.fillRoundedRectangle (led, 1.2f * s);

                    g.setColour (kSilkDim.withAlpha (0.55f * unitAlpha));
                    g.setFont (monoFont (std::max (7.0f, 8.0f * s)));
                    g.drawText ("OFF", cap.withTrimmedTop (6.5f * s).toNearestInt(), juce::Justification::centred, false);

                    g.setColour (tCtrlHov().withAlpha (0.65f * unitAlpha));
                    g.drawRoundedRectangle (cap, 2.0f * s, std::max (0.7f, 0.85f * s));
                }

                if (pressed)
                {
                    g.setColour (tShadow().withAlpha (0.18f));
                    g.fillRoundedRectangle (cap, 2.0f * s);
                }
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered = false; pressed = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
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

        std::function<void()> onClick;

        MrComperoView& owner;
        Variant variant;
        juce::String label;
        juce::Colour glowColour;
        bool active = false;
        bool secondaryWarning = false;
        bool hovered = false;
        bool pressed = false;
    };

    // =========================================================================================
    // Clickable bottom-right "MR COMPERO" logo badge toggling 4x oversampling
    // =========================================================================================
    struct MrComperoView::OversampleLogoButton final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit OversampleLogoButton (MrComperoView& o) : owner (o)
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setRepaintsOnMouseActivity (true);
        }

        void setOversample (bool on)
        {
            if (is4x != on)
            {
                is4x = on;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto b = getLocalBounds().toFloat();
            // Visual badge sits comfortably on bottom rail while component keeps 196x44 touch zone
            const auto pill = juce::Rectangle<float> (b.getX() + 4.0f * s, b.getBottom() - 32.0f * s,
                                                      b.getWidth() - 8.0f * s, 26.0f * s);

            // Subtle hover / active frame
            g.setColour (((is4x) ? tRaised() : ((hovered) ? tRaised() : colour::meterTrack)));
            g.fillRoundedRectangle (pill, 4.0f * s);
            g.setColour (is4x ? kOsGlow.withAlpha (0.85f)
                              : ((hovered) ? tLineStr() : tCtrl()));
            g.drawRoundedRectangle (pill, 4.0f * s, std::max (0.9f, (is4x ? 1.3f : 0.9f) * s));

            // Left "4x OS" status pill
            const auto osTag = juce::Rectangle<float> (pill.getX() + 5.0f * s, pill.getY() + 4.0f * s,
                                                       50.0f * s, pill.getHeight() - 8.0f * s);
            if (is4x)
            {
                g.setColour (kOsGlow.withAlpha (0.22f));
                g.fillRoundedRectangle (osTag.expanded (1.5f * s), 4.0f * s);
                g.setColour (kOsGlow);
                g.fillRoundedRectangle (osTag, 3.0f * s);
                g.setColour (colour::meterTrack);
                g.setFont (monoFont (std::max (7.5f, 9.0f * s)));
                g.drawText ("4x OS", osTag.toNearestInt(), juce::Justification::centred, false);
            }
            else
            {
                g.setColour (tRaised());
                g.fillRoundedRectangle (osTag, 3.0f * s);
                g.setColour (kSilkDim);
                g.setFont (monoFont (std::max (7.5f, 8.8f * s)));
                g.drawText ("1x OS", osTag.toNearestInt(), juce::Justification::centred, false);
            }

            // Right bold "MR COMPERO" nameplate
            const auto titleRect = juce::Rectangle<float> (osTag.getRight() + 6.0f * s, pill.getY(),
                                                           pill.getRight() - osTag.getRight() - 10.0f * s, pill.getHeight());
            g.setColour (is4x ? tSheen() : kSilkText);
            g.setFont (font (std::max (9.0f, 12.8f * s), Weight::semibold));
            g.drawFittedText ("MR COMPERO", titleRect.toNearestInt(), juce::Justification::centredRight, 1, 0.8f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered = false; pressed = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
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

        std::function<void()> onClick;

        MrComperoView& owner;
        bool is4x = false;
        bool hovered = false;
        bool pressed = false;
    };

    // =========================================================================================
    // Persistent default scale helpers
    // =========================================================================================
    float MrComperoView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrComperoDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrComperoView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrComperoDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrComperoView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrComperoDefaultScale);
        props.saveIfNeeded();
    }

    // =========================================================================================
    // Constructor & Destructor
    // =========================================================================================
    MrComperoView::MrComperoView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        // --- Top DAW Header Controls ---
        prevPresetBtn.setTooltip ("Load previous preset");
        prevPresetBtn.onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (prevPresetBtn);

        nextPresetBtn.setTooltip ("Load next preset");
        nextPresetBtn.onClick = [this] { stepPreset (1); };
        addAndMakeVisible (nextPresetBtn);

        presetBox.setTooltip ("Select factory or saved user preset (* indicates modified parameters)");
        presetBox.setTextWhenNothingSelected ("Custom");
        presetBox.onChange = [this]
        {
            if (syncingPresetUi)
                return;
            const int chosenId = presetBox.getSelectedId();
            if (chosenId >= 1)
                applyPreset (chosenId - 1);
        };
        addAndMakeVisible (presetBox);

        initPresetBtn.setTooltip ("Initialize all Mr Compero controls to default values");
        initPresetBtn.onClick = [this] { resetToInit(); };
        addAndMakeVisible (initPresetBtn);

        savePresetBtn.setTooltip ("Save current Mr Compero settings as a user preset (.mseffect)");
        savePresetBtn.onClick = [this] { askToSaveUserPreset(); };
        addAndMakeVisible (savePresetBtn);

        deletePresetBtn.setTooltip ("Delete selected user preset (factory presets are read-only)");
        deletePresetBtn.onClick = [this] { askToDeleteUserPreset(); };
        addAndMakeVisible (deletePresetBtn);

        presetsBrowserBtn.setTooltip ("Open full Mr Compero preset browser with hover audition");
        presetsBrowserBtn.onClick = [this] { EffectPresetView::open (studio, effectId, presetsBrowserBtn); };
        addAndMakeVisible (presetsBrowserBtn);

        keyBox.setTooltip ("Stage 2 external sidechain source (active when Stage 2 EXT switch is engaged)");
        keyBox.onChange = [this]
        {
            const int key = keyBox.getSelectedId() - 1;
            edit ([key] (model::Effect& e) { e.sidechain = key > 0 ? key : -1; }, true);
        };
        addAndMakeVisible (keyBox);

        slotABtn.setClickingTogglesState (false);
        slotABtn.setTooltip ("Switch to A comparison state (Undo-safe)");
        slotABtn.onClick = [this] { switchAbSlot (0); };
        addAndMakeVisible (slotABtn);

        slotBBtn.setClickingTogglesState (false);
        slotBBtn.setTooltip ("Switch to B comparison state (Undo-safe)");
        slotBBtn.onClick = [this] { switchAbSlot (1); };
        addAndMakeVisible (slotBBtn);

        copyABBtn.setTooltip ("Copy current A/B state into the alternate slot");
        copyABBtn.onClick = [this] { copyAbSlot(); };
        addAndMakeVisible (copyABBtn);

        headerPowerBtn.setClickingTogglesState (false);
        headerPowerBtn.setTooltip ("Toggle Mr Compero active or bypassed (synced with Stage 1 POWER switch)");
        headerPowerBtn.onClick = [this] { togglePower(); };
        addAndMakeVisible (headerPowerBtn);

        // --- Stage 1 Controls ---
        s1ThreshKnob  = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::flutedMain, "S1 THRESHOLD", -20.0, 10.0, 0.0, false);
        s1RatioKnob   = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::flutedMain, "S1 RATIO",     1.0, 20.0, 4.0, true);
        s1AttackKnob  = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::flutedMain, "S1 ATTACK",    0.1, 50.0, 10.0, true);
        s1ReleaseKnob = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::flutedMain, "S1 RELEASE",   0.05, 2.0, 0.25, true);
        s1MakeupKnob  = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::flutedMain, "S1 MAKE-UP",   -15.0, 15.0, 0.0, false);
        s1HpfKnob     = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::metalTrim,  "S1 SC HPF",    20.0, 750.0, 20.0, true);
        inputGainKnob = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::metalTrim,  "INPUT DRIVE",  -15.0, 15.0, 0.0, false);
        mixKnob       = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::metalTrim,  "MIX",          0.0, 1.0, 1.0, false);

        s1ThreshKnob->setTooltip  ("Stage 1 Threshold (-20 to +10 dB; 0 dB = -18 dBFS). Shift: fine, Double-click: reset");
        s1RatioKnob->setTooltip   ("Stage 1 Ratio (1:1 color mode to 20:1 limiting). Shift: fine, Double-click: reset");
        s1AttackKnob->setTooltip  ("Stage 1 Attack (0.1 to 50 ms, scaled per VCA/FET/OPTO circuit)");
        s1ReleaseKnob->setTooltip ("Stage 1 Release (0.05 to 2.0 sec.)");
        s1MakeupKnob->setTooltip  ("Stage 1 Make-Up gain (-15 to +15 dB)");
        s1HpfKnob->setTooltip     ("Stage 1 Detector Sidechain HPF (20 Hz = Off, up to 750 Hz)");
        inputGainKnob->setTooltip ("Global gain-compensated Input Drive (-15 to +15 dB in, inverse out)");
        mixKnob->setTooltip       ("PDC-aligned parallel Dry/Wet Mix (0% dry to 100% wet)");

        wireKnob (*s1ThreshKnob,  "s1_threshold");
        wireKnob (*s1RatioKnob,   "s1_ratio");
        wireKnob (*s1AttackKnob,  "s1_attack");
        wireKnob (*s1ReleaseKnob, "s1_release");
        wireKnob (*s1MakeupKnob,  "s1_makeup");
        wireKnob (*s1HpfKnob,     "s1_hpf");
        wireKnob (*inputGainKnob, "input_gain");
        wireKnob (*mixKnob,       "mix");

        s1PowerBtn = std::make_unique<HardwarePushButton> (*this, HardwarePushButton::Variant::powerWhite, "POWER", kPowerWhite);
        s1PowerBtn->setTooltip ("Click-free hardware POWER bypass (synced bidirectionally with host bypass & power parameter)");
        s1PowerBtn->onClick = [this] { togglePower(); };
        addAndMakeVisible (*s1PowerBtn);

        s1VcaBtn = std::make_unique<HardwarePushButton> (*this, HardwarePushButton::Variant::circuitMode, "VCA", kVcaGlow);
        s1VcaBtn->setTooltip ("Stage 1 VCA circuit (clean feed-forward punch). Multi-select with FET/OPTO for equal 1/N blend");
        s1VcaBtn->onClick = [this] { toggleBoolParam ("s1_vca"); };
        addAndMakeVisible (*s1VcaBtn);

        s1FetBtn = std::make_unique<HardwarePushButton> (*this, HardwarePushButton::Variant::circuitMode, "FET", kFetGlow);
        s1FetBtn->setTooltip ("Stage 1 FET circuit (ultra-fast transient grab & rich harmonics). Multi-select with VCA/OPTO");
        s1FetBtn->onClick = [this] { toggleBoolParam ("s1_fet"); };
        addAndMakeVisible (*s1FetBtn);

        s1OptoBtn = std::make_unique<HardwarePushButton> (*this, HardwarePushButton::Variant::circuitMode, "OPTO", kOptoGlow);
        s1OptoBtn->setTooltip ("Stage 1 OPTO circuit (smooth optical RMS & warm tube stage). Multi-select with VCA/FET");
        s1OptoBtn->onClick = [this] { toggleBoolParam ("s1_opto"); };
        addAndMakeVisible (*s1OptoBtn);

        // --- Stage 2 Controls ---
        s2ThreshKnob  = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::flutedMain, "S2 THRESHOLD", -20.0, 10.0, 0.0, false);
        s2RatioKnob   = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::flutedMain, "S2 RATIO",     1.0, 20.0, 2.0, true);
        s2AttackKnob  = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::flutedMain, "S2 ATTACK",    0.1, 50.0, 20.0, true);
        s2ReleaseKnob = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::flutedMain, "S2 RELEASE",   0.05, 2.0, 0.40, true);
        s2MakeupKnob  = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::flutedMain, "S2 MAKE-UP",   -15.0, 15.0, 0.0, false);
        s2HpfKnob     = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::metalTrim,  "S2 SC HPF",    20.0, 750.0, 20.0, true);

        s2ThreshKnob->setTooltip  ("Stage 2 Threshold (-20 to +10 dB; 0 dB = -18 dBFS). Shift: fine, Double-click: reset");
        s2RatioKnob->setTooltip   ("Stage 2 Ratio (1:1 color mode to 20:1 limiting). Shift: fine, Double-click: reset");
        s2AttackKnob->setTooltip  ("Stage 2 Attack (0.1 to 50 ms, scaled per VCA/FET/OPTO circuit)");
        s2ReleaseKnob->setTooltip ("Stage 2 Release (0.05 to 2.0 sec.)");
        s2MakeupKnob->setTooltip  ("Stage 2 Make-Up gain (-15 to +15 dB)");
        s2HpfKnob->setTooltip     ("Stage 2 Detector Sidechain HPF (20 Hz = Off, up to 750 Hz)");

        wireKnob (*s2ThreshKnob,  "s2_threshold");
        wireKnob (*s2RatioKnob,   "s2_ratio");
        wireKnob (*s2AttackKnob,  "s2_attack");
        wireKnob (*s2ReleaseKnob, "s2_release");
        wireKnob (*s2MakeupKnob,  "s2_makeup");
        wireKnob (*s2HpfKnob,     "s2_hpf");

        s2ExtBtn = std::make_unique<HardwarePushButton> (*this, HardwarePushButton::Variant::extAmber, "EXT", kExtAmber);
        s2ExtBtn->setTooltip ("Stage 2 External Sidechain switch (falls back cleanly to internal signal if no key source is routed)");
        s2ExtBtn->onClick = [this] { toggleBoolParam ("s2_ext"); };
        addAndMakeVisible (*s2ExtBtn);

        s2VcaBtn = std::make_unique<HardwarePushButton> (*this, HardwarePushButton::Variant::circuitMode, "VCA", kVcaGlow);
        s2VcaBtn->setTooltip ("Stage 2 VCA circuit. Multi-select with FET/OPTO for equal 1/N blend, or turn all 3 off to bypass Stage 2");
        s2VcaBtn->onClick = [this] { toggleBoolParam ("s2_vca"); };
        addAndMakeVisible (*s2VcaBtn);

        s2FetBtn = std::make_unique<HardwarePushButton> (*this, HardwarePushButton::Variant::circuitMode, "FET", kFetGlow);
        s2FetBtn->setTooltip ("Stage 2 FET circuit. Multi-select with VCA/OPTO for equal 1/N blend");
        s2FetBtn->onClick = [this] { toggleBoolParam ("s2_fet"); };
        addAndMakeVisible (*s2FetBtn);

        s2OptoBtn = std::make_unique<HardwarePushButton> (*this, HardwarePushButton::Variant::circuitMode, "OPTO", kOptoGlow);
        s2OptoBtn->setTooltip ("Stage 2 OPTO circuit. Multi-select with VCA/FET for equal 1/N blend");
        s2OptoBtn->onClick = [this] { toggleBoolParam ("s2_opto"); };
        addAndMakeVisible (*s2OptoBtn);

        // --- Bottom-Right Clickable MR COMPERO 4x OS Logo & Corner Resizer ---
        oversampleBtn = std::make_unique<OversampleLogoButton> (*this);
        oversampleBtn->setTooltip ("Click MR COMPERO logo to toggle 4x polyphase oversampling (1x = 0 smp, 4x = 16 smp APDC)");
        oversampleBtn->onClick = [this] { toggleBoolParam ("oversample_4x"); };
        addAndMakeVisible (*oversampleBtn);

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        reloadPresets();
        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrComperoView::~MrComperoView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    // =========================================================================================
    // Model & Parameter Wiring
    // =========================================================================================
    model::Effect* MrComperoView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    const model::Effect* MrComperoView::effect() const
    {
        return studio.project().findEffect (effectId);
    }

    int MrComperoView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrComperoView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrComperoView::wireKnob (HardwareKnob& knob, const char* paramId)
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
        knob.onValueChange = [this, paramId] (double val)
        {
            const float fval = static_cast<float> (val);
            edit ([paramId, fval] (model::Effect& e) { e.params[paramId] = fval; }, false);
            repaint();
        };
        knob.onDragOverlay = [this, paramId] (bool show, const juce::String& lbl, double val, juce::Point<float> anchor)
        {
            showingDragTip = show;
            if (show)
            {
                activeDragLabel = lbl;
                activeDragValue = formatParamValue (paramId, val);
                activeDragAnchor = anchor;
            }
            repaint();
        };
        addAndMakeVisible (knob);
    }

    void MrComperoView::togglePower()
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

    void MrComperoView::toggleBoolParam (const char* paramId)
    {
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        const float def = (std::string (paramId) == "s1_vca" || std::string (paramId) == "s2_opto" || std::string (paramId) == "power")
                              ? 1.0f : 0.0f;
        const float next = readParamValue (*cur, paramId, def) >= 0.5f ? 0.0f : 1.0f;
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        edit ([paramId, next] (model::Effect& e) { e.params[paramId] = next; }, true);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
    }

    // =========================================================================================
    // Preset Bar (12 Factory + User .mseffect Presets)
    // =========================================================================================
    void MrComperoView::reloadPresets()
    {
        presets.clear();
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrCompero))
        {
            PresetEntry entry;
            entry.name = juce::String::fromUTF8 (p.name.c_str());
            entry.group = juce::String::fromUTF8 (p.group.c_str());
            entry.isFactory = true;
            entry.values = dsp::valuesFor (dsp::EffectType::mrCompero, p);
            presets.push_back (std::move (entry));
        }

        const auto userList = effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrCompero);
        for (const auto& u : userList)
        {
            if (u.type != dsp::EffectType::mrCompero)
                continue;
            PresetEntry entry;
            entry.name = u.name;
            entry.group = "User";
            entry.isFactory = false;
            entry.values = effectPresets::valuesFor (u);
            entry.file = u.file;
            presets.push_back (std::move (entry));
        }

        syncingPresetUi = true;
        presetBox.clear (juce::dontSendNotification);
        bool addedFactoryHeader = false;
        bool addedUserHeader = false;
        for (size_t i = 0; i < presets.size(); ++i)
        {
            const auto& entry = presets[i];
            if (entry.isFactory && ! addedFactoryHeader)
            {
                presetBox.addSectionHeading ("Factory Presets");
                addedFactoryHeader = true;
            }
            if (! entry.isFactory && ! addedUserHeader)
            {
                if (addedFactoryHeader)
                    presetBox.addSeparator();
                presetBox.addSectionHeading ("User Presets");
                addedUserHeader = true;
            }
            const juce::String label = entry.isFactory && entry.group.isNotEmpty()
                                           ? (entry.group + " : " + entry.name)
                                           : entry.name;
            presetBox.addItem (label, static_cast<int> (i) + 1);
        }
        syncingPresetUi = false;
    }

    void MrComperoView::syncPresetSelection (const model::Effect& e)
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

        syncingPresetUi = true;
        if (matched >= 0)
        {
            activePresetIndex = matched;
            presetDirty = false;
            presetBox.setSelectedId (matched + 1, juce::dontSendNotification);
        }
        else if (activePresetIndex >= 0 && activePresetIndex < static_cast<int> (presets.size()))
        {
            presetDirty = true;
            presetBox.setSelectedId (activePresetIndex + 1, juce::dontSendNotification);
        }
        else
        {
            presetDirty = false;
            presetBox.setSelectedId (0, juce::dontSendNotification);
        }
        syncingPresetUi = false;

        const bool canDelete = activePresetIndex >= 0
                            && activePresetIndex < static_cast<int> (presets.size())
                            && ! presets[static_cast<size_t> (activePresetIndex)].isFactory
                            && presets[static_cast<size_t> (activePresetIndex)].file.existsAsFile();
        deletePresetBtn.setEnabled (canDelete);
    }

    void MrComperoView::applyPreset (int index)
    {
        if (index < 0 || index >= static_cast<int> (presets.size()))
            return;
        const auto& chosen = presets[static_cast<size_t> (index)];
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
        activePresetIndex = index;
        presetDirty = false;
        edit ([&] (model::Effect& e)
        {
            for (size_t i = 0; i < specs.size() && i < chosen.values.size(); ++i)
            {
                if (std::string_view (specs[i].id) == "power")
                    continue;
                e.params[specs[i].id] = chosen.values[i];
            }
        }, true);
        studio.setMessage ("Loaded Mr Compero preset: " + chosen.name);
    }

    void MrComperoView::stepPreset (int delta)
    {
        if (presets.empty())
            return;
        const int count = static_cast<int> (presets.size());
        int next = activePresetIndex < 0 ? (delta > 0 ? 0 : count - 1)
                                         : ((activePresetIndex + delta) % count + count) % count;
        applyPreset (next);
    }

    void MrComperoView::resetToInit()
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
        activePresetIndex = -1;
        presetDirty = false;
        edit ([&specs] (model::Effect& e)
        {
            e.bypassed = false;
            for (const auto& sp : specs)
                e.params[sp.id] = sp.defaultValue;
        }, true);
        studio.setMessage ("Mr Compero initialized to default settings.");
    }

    void MrComperoView::askToSaveUserPreset()
    {
        auto* w = new juce::AlertWindow ("Save Mr Compero Preset",
                                         "Save current Mr Compero settings as a reusable user preset.",
                                         juce::MessageBoxIconType::NoIcon);
        juce::String defaultName = "My Compero Preset";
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
            [safe = juce::Component::SafePointer<MrComperoView> (this), w] (int result)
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
                p.type = dsp::EffectType::mrCompero;
                p.name = name;
                for (const auto& sp : dsp::paramSpecs (dsp::EffectType::mrCompero))
                    p.params[sp.id] = (std::string_view (sp.id) == "power") ? 1.0f : readParamValue (*cur, sp.id, sp.defaultValue);

                const auto folder = effectPresets::folderFor (safe->studio.userLibraryFolder(), dsp::EffectType::mrCompero);
                const auto res = effectPresets::save (folder, p);
                safe->reloadPresets();
                if (const auto* after = safe->effect())
                    safe->syncPresetSelection (*after);
                safe->studio.setMessage (res.failed() ? res.getErrorMessage() : ("Saved Mr Compero preset: " + name));
                safe->repaint();
            }), true);
    }

    void MrComperoView::askToDeleteUserPreset()
    {
        if (activePresetIndex < 0 || activePresetIndex >= static_cast<int> (presets.size()))
            return;
        const auto entry = presets[static_cast<size_t> (activePresetIndex)];
        if (entry.isFactory || ! entry.file.existsAsFile())
            return;

        juce::AlertWindow::showOkCancelBox (
            juce::MessageBoxIconType::QuestionIcon,
            "Delete User Preset",
            "Delete \"" + entry.name + "\"? Factory presets are never affected.",
            "Delete", "Cancel", this,
            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrComperoView> (this), entry] (int ok)
            {
                if (ok != 1 || safe == nullptr)
                    return;
                const bool gone = entry.file.moveToTrash() || entry.file.deleteFile();
                safe->activePresetIndex = -1;
                safe->reloadPresets();
                if (const auto* cur = safe->effect())
                    safe->syncPresetSelection (*cur);
                safe->studio.setMessage (gone ? ("Deleted user preset: " + entry.name)
                                              : ("Could not delete preset: " + entry.name));
                safe->repaint();
            }));
    }

    // =========================================================================================
    // Undo-Safe A/B Compare & Copy
    // =========================================================================================
    void MrComperoView::captureActiveSlot (const model::Effect& e)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
        auto& dst = abSlots[static_cast<size_t> (activeAbSlot)];
        dst.clear();
        for (const auto& sp : specs)
            dst[sp.id] = readParamValue (e, sp.id, sp.defaultValue);
        abBypassed[static_cast<size_t> (activeAbSlot)] = e.bypassed;

        if (! abInitialized)
        {
            abSlots[1] = abSlots[0];
            abBypassed[1] = abBypassed[0];
            abInitialized = true;
        }
    }

    void MrComperoView::switchAbSlot (int targetSlot)
    {
        targetSlot = std::clamp (targetSlot, 0, 1);
        const auto* cur = effect();
        if (cur == nullptr || targetSlot == activeAbSlot)
            return;

        captureActiveSlot (*cur);
        activeAbSlot = targetSlot;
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

    void MrComperoView::copyAbSlot()
    {
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        captureActiveSlot (*cur);
        const int dstSlot = 1 - activeAbSlot;
        abSlots[static_cast<size_t> (dstSlot)] = abSlots[static_cast<size_t> (activeAbSlot)];
        abBypassed[static_cast<size_t> (dstSlot)] = abBypassed[static_cast<size_t> (activeAbSlot)];
        studio.setMessage (activeAbSlot == 0 ? "Mr Compero: copied A to B." : "Mr Compero: copied B to A.");
    }

    // =========================================================================================
    // Refresh & 30 Hz Lock-Free Telemetry Timer
    // =========================================================================================
    void MrComperoView::projectChanged()
    {
        refresh();
    }

    void MrComperoView::libraryChanged()
    {
        reloadPresets();
        if (const auto* e = effect())
            syncPresetSelection (*e);
        repaint();
    }

    void MrComperoView::refresh()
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

        headerPowerBtn.setToggleState (! bypassed, juce::dontSendNotification);
        headerPowerBtn.setButtonText (bypassed ? "BYPASSED" : "ACTIVE");
        s1PowerBtn->setActive (! bypassed);

        slotABtn.setToggleState (activeAbSlot == 0, juce::dontSendNotification);
        slotBBtn.setToggleState (activeAbSlot == 1, juce::dontSendNotification);
        copyABBtn.setButtonText (activeAbSlot == 0 ? "A>B" : "B>A");

        auto setIdle = [e] (HardwareKnob& k, const char* id, float def)
        {
            if (! k.isDragging())
                k.setValue (static_cast<double> (readParamValue (*e, id, def)), false);
        };

        setIdle (*s1ThreshKnob,  "s1_threshold", 0.0f);
        setIdle (*s1RatioKnob,   "s1_ratio",     4.0f);
        setIdle (*s1AttackKnob,  "s1_attack",    10.0f);
        setIdle (*s1ReleaseKnob, "s1_release",   0.25f);
        setIdle (*s1MakeupKnob,  "s1_makeup",    0.0f);
        setIdle (*s1HpfKnob,     "s1_hpf",       20.0f);
        setIdle (*inputGainKnob, "input_gain",   0.0f);
        setIdle (*mixKnob,       "mix",          1.0f);

        setIdle (*s2ThreshKnob,  "s2_threshold", 0.0f);
        setIdle (*s2RatioKnob,   "s2_ratio",     2.0f);
        setIdle (*s2AttackKnob,  "s2_attack",    20.0f);
        setIdle (*s2ReleaseKnob, "s2_release",   0.40f);
        setIdle (*s2MakeupKnob,  "s2_makeup",    0.0f);
        setIdle (*s2HpfKnob,     "s2_hpf",       20.0f);

        s1Vca  = readParamValue (*e, "s1_vca",  1.0f) >= 0.5f;
        s1Fet  = readParamValue (*e, "s1_fet",  0.0f) >= 0.5f;
        s1Opto = readParamValue (*e, "s1_opto", 0.0f) >= 0.5f;
        s2Vca  = readParamValue (*e, "s2_vca",  0.0f) >= 0.5f;
        s2Fet  = readParamValue (*e, "s2_fet",  0.0f) >= 0.5f;
        s2Opto = readParamValue (*e, "s2_opto", 1.0f) >= 0.5f;
        s2Ext  = readParamValue (*e, "s2_ext",  0.0f) >= 0.5f;
        oversample4x = readParamValue (*e, "oversample_4x", 0.0f) >= 0.5f;

        s1VcaBtn->setActive (s1Vca);
        s1FetBtn->setActive (s1Fet);
        s1OptoBtn->setActive (s1Opto);
        s2VcaBtn->setActive (s2Vca);
        s2FetBtn->setActive (s2Fet);
        s2OptoBtn->setActive (s2Opto);
        s2ExtBtn->setActive (s2Ext);
        s2ExtBtn->setSecondaryWarning (s2Ext && e->sidechain <= 0);
        oversampleBtn->setOversample (oversample4x);
        oversampleBtn->setTooltip (oversample4x
            ? "4x Oversampling: ON (16 samples APDC) - click MR COMPERO logo to switch to 1x"
            : "4x Oversampling: OFF (0 samples latency) - click MR COMPERO logo to enable 4x polyphase oversampling");

        // Populate Stage 2 external sidechain key dropdown (respecting canRoute cycle prevention)
        sidechainChannel = e->sidechain;
        sidechainName.clear();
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
            const auto chName = juce::String::fromUTF8 (mixer[static_cast<size_t> (c)].name.c_str());
            const auto label = "Ch " + juce::String (c) + (chName.isNotEmpty() ? (" " + chName) : juce::String());
            keyBox.addItem (label, c + 1);
            keyBox.setItemEnabled (c + 1, selfCh > 0 && test.canRoute (c, selfCh));
            if (c == sidechainChannel)
                sidechainName = label;
        }
        keyBox.setSelectedId (sidechainChannel > 0 ? (sidechainChannel + 1) : 1, juce::dontSendNotification);

        syncPresetSelection (*e);
        repaint();
    }

    void MrComperoView::timerCallback()
    {
        bool needsRepaint = false;

        // Follow live DAW automation during playback
        if (const int ch = channel(); ch >= 0)
        {
            auto followKnob = [this, ch, &needsRepaint] (HardwareKnob& k, const char* id)
            {
                if (k.isDragging())
                    return;
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, id))
                {
                    if (std::fabs (k.getValue() - static_cast<double> (*v)) > 1.0e-4)
                    {
                        k.setValue (static_cast<double> (*v), false);
                        needsRepaint = true;
                    }
                }
            };

            followKnob (*s1ThreshKnob,  "s1_threshold");
            followKnob (*s1RatioKnob,   "s1_ratio");
            followKnob (*s1AttackKnob,  "s1_attack");
            followKnob (*s1ReleaseKnob, "s1_release");
            followKnob (*s1MakeupKnob,  "s1_makeup");
            followKnob (*s1HpfKnob,     "s1_hpf");
            followKnob (*inputGainKnob, "input_gain");
            followKnob (*mixKnob,       "mix");

            followKnob (*s2ThreshKnob,  "s2_threshold");
            followKnob (*s2RatioKnob,   "s2_ratio");
            followKnob (*s2AttackKnob,  "s2_attack");
            followKnob (*s2ReleaseKnob, "s2_release");
            followKnob (*s2MakeupKnob,  "s2_makeup");
            followKnob (*s2HpfKnob,     "s2_hpf");

            auto followToggle = [this, ch, &needsRepaint] (bool& state, HardwarePushButton& btn, const char* id)
            {
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, id))
                {
                    const bool on = (*v >= 0.5f);
                    if (on != state)
                    {
                        state = on;
                        btn.setActive (on);
                        needsRepaint = true;
                    }
                }
            };

            followToggle (s1Vca,  *s1VcaBtn,  "s1_vca");
            followToggle (s1Fet,  *s1FetBtn,  "s1_fet");
            followToggle (s1Opto, *s1OptoBtn, "s1_opto");
            followToggle (s2Vca,  *s2VcaBtn,  "s2_vca");
            followToggle (s2Fet,  *s2FetBtn,  "s2_fet");
            followToggle (s2Opto, *s2OptoBtn, "s2_opto");
            followToggle (s2Ext,  *s2ExtBtn,  "s2_ext");
            s2ExtBtn->setSecondaryWarning (s2Ext && sidechainChannel <= 0);

            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "oversample_4x"))
            {
                const bool on = (*v >= 0.5f);
                if (on != oversample4x)
                {
                    oversample4x = on;
                    oversampleBtn->setOversample (on);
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
                    s1PowerBtn->setActive (! bypassed);
                    headerPowerBtn.setToggleState (! bypassed, juce::dontSendNotification);
                    headerPowerBtn.setButtonText (bypassed ? "BYPASSED" : "ACTIVE");
                    needsRepaint = true;
                }
            }
        }

        // Poll lock-free dual-stage VU telemetry at 30 Hz with smooth analog ballistics
        float targetS1 = 0.0f;
        float targetS2 = 0.0f;
        if (! bypassed)
        {
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                const auto nextTel = dsp::mrCompero::readTelemetry (*fx);
                if (nextTel.extScActive != telemetry.extScActive || nextTel.oversample4x != telemetry.oversample4x)
                    needsRepaint = true;
                telemetry = nextTel;
                targetS1 = std::clamp (telemetry.stage1GrDb, -24.0f, 0.0f);
                targetS2 = std::clamp (telemetry.stage2GrDb, -24.0f, 0.0f);
            }
        }
        else
        {
            telemetry.stage1GrDb = 0.0f;
            telemetry.stage2GrDb = 0.0f;
            telemetry.totalGrDb = 0.0f;
        }

        auto smoothVu = [] (float current, float target) noexcept -> float
        {
            // Fast needle swing into GR, smooth damped mechanical return to 0 dB
            const float coeff = target < current ? 0.55f : 0.20f;
            float next = current + (target - current) * coeff;
            if (std::fabs (next) < 0.02f && target == 0.0f)
                next = 0.0f;
            return next;
        };

        const float nextS1 = smoothVu (s1MeterGrDb, targetS1);
        const float nextS2 = smoothVu (s2MeterGrDb, targetS2);
        if (std::fabs (nextS1 - s1MeterGrDb) > 0.01f || std::fabs (nextS2 - s2MeterGrDb) > 0.01f)
        {
            s1MeterGrDb = nextS1;
            s2MeterGrDb = nextS2;
            needsRepaint = true;
        }

        if (needsRepaint)
            repaint();
    }

    // =========================================================================================
    // Scale Context Menu & Mouse
    // =========================================================================================
    void MrComperoView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        const int curPct = juce::roundToInt (cur * 100.0f);
        const int defPct = juce::roundToInt (loadDefaultScale() * 100.0f);
        menu.addSectionHeader ("Mr Compero Size (" + juce::String (curPct) + "%)");

        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Save current size (" + juce::String (curPct) + "%) as default for Mr Compero");
        menu.addItem (1002, "Reset default size to 100% (currently " + juce::String (defPct) + "%)", defPct != 100);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrComperoView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrComperoView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrComperoView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrComperoView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrComperoView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    // =========================================================================================
    // Formatting & Blend Readout Helpers
    // =========================================================================================
    juce::String MrComperoView::blendSummaryText (bool vca, bool fet, bool opto) const
    {
        const int active = (vca ? 1 : 0) + (fet ? 1 : 0) + (opto ? 1 : 0);
        if (active == 0)
            return "BYPASS";
        if (active == 1)
            return vca ? "100% VCA" : (fet ? "100% FET" : "100% OPTO");
        if (active == 2)
        {
            if (vca && fet)  return "50/50 VCA+FET";
            if (vca && opto) return "50/50 VCA+OPTO";
            return "50/50 FET+OPTO";
        }
        return "33.3% " + multiplySign() + "3";
    }

    juce::String MrComperoView::formatParamValue (const char* paramId, double val) const
    {
        const std::string id (paramId);
        if (id == "s1_threshold" || id == "s2_threshold" || id == "s1_makeup" || id == "s2_makeup" || id == "input_gain")
            return (val > 0.05 ? "+" : "") + juce::String (val, 1) + " dB";
        if (id == "s1_ratio" || id == "s2_ratio")
            return val <= 1.02 ? "1.0:1 Color" : (juce::String (val, 1) + ":1");
        if (id == "s1_attack" || id == "s2_attack")
            return val < 10.0 ? (juce::String (val, 1) + " ms") : (juce::String (juce::roundToInt (val)) + " ms");
        if (id == "s1_release" || id == "s2_release")
            return juce::String (val, 2) + " s";
        if (id == "s1_hpf" || id == "s2_hpf")
            return val <= 20.5 ? "OFF" : (juce::String (juce::roundToInt (val)) + " Hz");
        if (id == "mix")
            return juce::String (juce::roundToInt (val * 100.0)) + "%";
        return juce::String (val, 2);
    }

    // =========================================================================================
    // Layout (860 x 460 logical grid, >= 44x44 touch hitboxes, zero overlaps)
    // =========================================================================================
    void MrComperoView::resized()
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        // Top DAW Header Strip (y: 0..36)
        prevPresetBtn.setBounds     (scaledRect (ox, oy, s, 8.0f,   5.0f, 24.0f, 26.0f));
        nextPresetBtn.setBounds     (scaledRect (ox, oy, s, 34.0f,  5.0f, 24.0f, 26.0f));
        presetBox.setBounds         (scaledRect (ox, oy, s, 62.0f,  5.0f, 184.0f, 26.0f));
        initPresetBtn.setBounds     (scaledRect (ox, oy, s, 264.0f, 5.0f, 36.0f, 26.0f));
        savePresetBtn.setBounds     (scaledRect (ox, oy, s, 303.0f, 5.0f, 40.0f, 26.0f));
        deletePresetBtn.setBounds   (scaledRect (ox, oy, s, 346.0f, 5.0f, 34.0f, 26.0f));
        presetsBrowserBtn.setBounds (scaledRect (ox, oy, s, 383.0f, 5.0f, 66.0f, 26.0f));
        keyBox.setBounds            (scaledRect (ox, oy, s, 460.0f, 5.0f, 132.0f, 26.0f));
        slotABtn.setBounds          (scaledRect (ox, oy, s, 603.0f, 5.0f, 26.0f, 26.0f));
        slotBBtn.setBounds          (scaledRect (ox, oy, s, 631.0f, 5.0f, 26.0f, 26.0f));
        copyABBtn.setBounds         (scaledRect (ox, oy, s, 660.0f, 5.0f, 40.0f, 26.0f));
        headerPowerBtn.setBounds    (scaledRect (ox, oy, s, 786.0f, 5.0f, 66.0f, 26.0f));

        // Stage 1 (panelY = 46)
        constexpr float s1Y = 46.0f;
        constexpr float mainD = 62.0f;
        constexpr float trimD = 44.0f;
        const std::array<float, 5> mainXs { 96.0f, 200.0f, 304.0f, 408.0f, 512.0f };

        s1ThreshKnob->setBounds  (scaledRect (ox, oy, s, mainXs[0] - mainD * 0.5f, s1Y + 31.0f, mainD, mainD));
        s1RatioKnob->setBounds   (scaledRect (ox, oy, s, mainXs[1] - mainD * 0.5f, s1Y + 31.0f, mainD, mainD));
        s1AttackKnob->setBounds  (scaledRect (ox, oy, s, mainXs[2] - mainD * 0.5f, s1Y + 31.0f, mainD, mainD));
        s1ReleaseKnob->setBounds (scaledRect (ox, oy, s, mainXs[3] - mainD * 0.5f, s1Y + 31.0f, mainD, mainD));
        s1MakeupKnob->setBounds  (scaledRect (ox, oy, s, mainXs[4] - mainD * 0.5f, s1Y + 31.0f, mainD, mainD));

        s1HpfKnob->setBounds     (scaledRect (ox, oy, s, 148.0f - trimD * 0.5f, s1Y + 126.0f, trimD, trimD));
        s1PowerBtn->setBounds    (scaledRect (ox, oy, s, 224.0f,                s1Y + 126.0f, 56.0f, 44.0f));
        inputGainKnob->setBounds (scaledRect (ox, oy, s, 460.0f - trimD * 0.5f, s1Y + 126.0f, trimD, trimD));
        mixKnob->setBounds       (scaledRect (ox, oy, s, 562.0f - trimD * 0.5f, s1Y + 126.0f, trimD, trimD));

        s1VcaBtn->setBounds      (scaledRect (ox, oy, s, 597.0f, s1Y + 108.0f, 68.0f, 44.0f));
        s1FetBtn->setBounds      (scaledRect (ox, oy, s, 670.0f, s1Y + 108.0f, 68.0f, 44.0f));
        s1OptoBtn->setBounds     (scaledRect (ox, oy, s, 743.0f, s1Y + 108.0f, 68.0f, 44.0f));

        // Stage 2 (panelY = 236)
        constexpr float s2Y = 236.0f;
        s2ThreshKnob->setBounds  (scaledRect (ox, oy, s, mainXs[0] - mainD * 0.5f, s2Y + 31.0f, mainD, mainD));
        s2RatioKnob->setBounds   (scaledRect (ox, oy, s, mainXs[1] - mainD * 0.5f, s2Y + 31.0f, mainD, mainD));
        s2AttackKnob->setBounds  (scaledRect (ox, oy, s, mainXs[2] - mainD * 0.5f, s2Y + 31.0f, mainD, mainD));
        s2ReleaseKnob->setBounds (scaledRect (ox, oy, s, mainXs[3] - mainD * 0.5f, s2Y + 31.0f, mainD, mainD));
        s2MakeupKnob->setBounds  (scaledRect (ox, oy, s, mainXs[4] - mainD * 0.5f, s2Y + 31.0f, mainD, mainD));

        s2HpfKnob->setBounds     (scaledRect (ox, oy, s, 148.0f - trimD * 0.5f, s2Y + 126.0f, trimD, trimD));
        s2ExtBtn->setBounds      (scaledRect (ox, oy, s, 224.0f,                s2Y + 126.0f, 56.0f, 44.0f));

        s2VcaBtn->setBounds      (scaledRect (ox, oy, s, 597.0f, s2Y + 108.0f, 68.0f, 44.0f));
        s2FetBtn->setBounds      (scaledRect (ox, oy, s, 670.0f, s2Y + 108.0f, 68.0f, 44.0f));
        s2OptoBtn->setBounds     (scaledRect (ox, oy, s, 743.0f, s2Y + 108.0f, 68.0f, 44.0f));

        // Bottom-right clickable MR COMPERO 4x OS logo (196 x 44 px logical touch zone)
        oversampleBtn->setBounds (scaledRect (ox, oy, s, 626.0f, 416.0f, 196.0f, 44.0f));

        if (resizeHandle != nullptr)
        {
            const int grip = std::max (16, juce::roundToInt (18.0f * s));
            resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
        }
    }

    // =========================================================================================
    // Painting
    // =========================================================================================
    void MrComperoView::paintHeader (juce::Graphics& g, float ox, float oy, float s) const
    {
        const auto bar = scaledRectF (ox, oy, s, 0.0f, 0.0f, static_cast<float> (baseWidth), 36.0f);
        g.setColour (colour::raised);
        g.fillRect (bar);
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (bar.getBottom()), bar.getX(), bar.getRight());

        // Dirty (*) indicator next to preset dropdown
        if (presetDirty)
        {
            g.setColour (colour::warning);
            g.setFont (font (std::max (10.0f, 14.0f * s), Weight::semibold));
            g.drawText ("*", scaledRect (ox, oy, s, 248.0f, 6.0f, 14.0f, 24.0f), juce::Justification::centred, false);
        }

        // Subtle section dividers
        g.setColour (colour::line.withAlpha (0.7f));
        for (const float divX : { 454.0f, 597.0f, 705.0f })
            g.drawVerticalLine (juce::roundToInt (ox + divX * s), oy + 7.0f * s, oy + 29.0f * s);

        // Compact live OS / PDC status readout before ACTIVE/BYPASSED pill
        const juce::String osTxt = oversample4x ? "4X 16smp" : "1X 0smp";
        g.setColour (oversample4x ? kOsGlow : colour::textDim);
        g.setFont (monoFont (std::max (7.5f, 9.2f * s)));
        g.drawFittedText (osTxt, scaledRect (ox, oy, s, 709.0f, 6.0f, 73.0f, 24.0f), juce::Justification::centred, 1, 0.8f);
    }

    void MrComperoView::paintRackChassis (juce::Graphics& g, float ox, float oy, float s) const
    {
        const auto chassis = scaledRectF (ox, oy, s, 0.0f, 36.0f, static_cast<float> (baseWidth), static_cast<float> (baseHeight - 36));
        juce::ColourGradient bgGrad (kChassisTop, chassis.getX(), chassis.getY(),
                                     kChassisBottom, chassis.getX(), chassis.getBottom(), false);
        g.setGradientFill (bgGrad);
        g.fillRect (chassis);

        // Subtle procedural brushed-charcoal anodized texture (pure vector hairlines)
        for (int row = 0; row < 52; ++row)
        {
            const float y = chassis.getY() + static_cast<float> (row) * (chassis.getHeight() / 52.0f);
            const float alpha = ((row % 3 == 0) ? 0.032f : 0.015f);
            g.setColour ((row % 2 == 0 ? tSheen() : tShadow()).withAlpha (alpha));
            g.drawHorizontalLine (juce::roundToInt (y), chassis.getX(), chassis.getRight());
        }

        // Left & right rack ears
        const auto leftEar  = scaledRectF (ox, oy, s, 0.0f, 36.0f, 34.0f, static_cast<float> (baseHeight - 36));
        const auto rightEar = scaledRectF (ox, oy, s, static_cast<float> (baseWidth - 34), 36.0f, 34.0f, static_cast<float> (baseHeight - 36));
        g.setColour (kRackEarBg.withAlpha (0.65f));
        g.fillRect (leftEar);
        g.fillRect (rightEar);

        // 4 recessed rack-mount bolt slots
        const std::array<juce::Rectangle<float>, 4> slots {
            scaledRectF (ox, oy, s, 7.0f,   52.0f,  20.0f, 12.0f),
            scaledRectF (ox, oy, s, 833.0f, 52.0f,  20.0f, 12.0f),
            scaledRectF (ox, oy, s, 7.0f,   404.0f, 20.0f, 12.0f),
            scaledRectF (ox, oy, s, 833.0f, 404.0f, 20.0f, 12.0f)
        };
        for (const auto& sl : slots)
        {
            g.setColour (tDeep());
            g.fillRoundedRectangle (sl, 2.5f * s);
            g.setColour (tCtrl().withAlpha (0.7f));
            g.drawRoundedRectangle (sl, 2.5f * s, std::max (0.8f, 1.0f * s));
        }

        // Bottom strip clean-room silkscreen: Left "Mr. Music Studio", Center spec tagline
        g.setColour (kSilkText.withAlpha (0.92f));
        g.setFont (font (std::max (9.0f, 13.0f * s), Weight::semibold));
        g.drawText ("Mr. Music Studio", scaledRect (ox, oy, s, 38.0f, 424.0f, 210.0f, 28.0f),
                    juce::Justification::centredLeft, false);

        g.setColour (kSilkDim.withAlpha (0.72f));
        g.setFont (font (std::max (7.5f, 9.2f * s), Weight::medium));
        g.drawFittedText ("DUAL-STAGE SERIAL COMPRESSOR" + middot() + "VCA / FET / OPTO",
                          scaledRect (ox, oy, s, 250.0f, 425.0f, 360.0f, 26.0f),
                          juce::Justification::centred, 1, 0.8f);
    }

    void MrComperoView::paintAnalogVuMeter (juce::Graphics& g, juce::Rectangle<float> bounds, float grDb,
                                            bool stageActive, bool unitBypassed, float s) const
    {
        const bool lit = stageActive && ! unitBypassed;

        // Outer recessed bezel
        g.setColour (tDeep());
        g.fillRoundedRectangle (bounds, 6.0f * s);

        // Arched analog VU window clipped inside bezel
        const auto glass = bounds.reduced (3.0f * s);
        juce::Path arch;
        const float archLift = glass.getHeight() * 0.24f;
        arch.startNewSubPath (glass.getX(), glass.getBottom());
        arch.lineTo (glass.getX(), glass.getY() + archLift);
        arch.quadraticTo (glass.getCentreX(), glass.getY() - archLift * 0.65f,
                          glass.getRight(), glass.getY() + archLift);
        arch.lineTo (glass.getRight(), glass.getBottom());
        arch.closeSubPath();

        {
            juce::Graphics::ScopedSaveState clipState (g);
            g.reduceClipRegion (arch);

            // Warm vintage incandescent cream-amber radial lamp glow
            const auto lampCenter = juce::Point<float> (glass.getCentreX(), glass.getBottom() - glass.getHeight() * 0.18f);
            juce::ColourGradient faceGrad (lit ? kVuCreamCenter : kVuDimCenter, lampCenter.x, lampCenter.y,
                                           lit ? kVuCreamEdge   : kVuDimEdge,   glass.getX(), glass.getY(), true);
            g.setGradientFill (faceGrad);
            g.fillRect (glass);

            // Pivot geometry below bottom of VU window (classic moving-coil arc)
            const auto pivot = juce::Point<float> (glass.getCentreX(), glass.getBottom() + glass.getHeight() * 0.42f);
            const float rArc = glass.getHeight() * 1.12f;

            // Scale angles: -20 dB (far left) -> 0 dB (right of center) -> +3 red accent (far right)
            constexpr float angMin = -0.68f;   // -20 dB GR
            constexpr float angZero = 0.42f;   // 0 dB resting
            constexpr float angPlus3 = 0.68f;  // +3 VU red arc

            auto dbToAngle = [&] (float db) noexcept -> float
            {
                // Nonlinear analog VU spacing: tighter near -20, wider near 0 dB
                const float clamped = std::clamp (db, -20.0f, 0.0f);
                const float norm = 1.0f - std::pow (-clamped / 20.0f, 0.68f);
                return angMin + norm * (angZero - angMin);
            };

            // Main black scale arc (-20..0)
            juce::Path blackArc;
            blackArc.addCentredArc (pivot.x, pivot.y, rArc, rArc, 0.0f, angMin, angZero, true);
            g.setColour (kVuInk.withAlpha (lit ? 0.85f : 0.55f));
            g.strokePath (blackArc, juce::PathStrokeType (std::max (0.9f, 1.2f * s)));

            // Red overload/VU accent arc (0..+3) matching reference hardware meter
            juce::Path redArc;
            redArc.addCentredArc (pivot.x, pivot.y, rArc, rArc, 0.0f, angZero, angPlus3, true);
            g.setColour (kVuRed.withAlpha (lit ? 0.92f : 0.45f));
            g.strokePath (redArc, juce::PathStrokeType (std::max (1.6f, 2.6f * s)));

            // Calibrated GR tick marks & numeric scale
            struct Tick { float db; const char* text; };
            const std::array<Tick, 8> ticks {{
                { -20.0f, "-20" }, { -10.0f, "-10" }, { -7.0f, "-7" }, { -5.0f, "-5" },
                { -3.0f,  "-3"  }, { -2.0f,  "-2"  }, { -1.0f, "-1" }, { 0.0f,  "0"  }
            }};

            g.setFont (monoFont (std::max (6.0f, 7.2f * s)));
            for (const auto& tk : ticks)
            {
                const float a = dbToAngle (tk.db);
                const auto p1 = pivot.getPointOnCircumference (rArc - 4.0f * s, a);
                const auto p2 = pivot.getPointOnCircumference (rArc + 3.5f * s, a);
                g.setColour (kVuInk.withAlpha (lit ? 0.88f : 0.55f));
                g.drawLine ({ p1, p2 }, std::max (0.8f, 1.1f * s));

                const auto lblPt = pivot.getPointOnCircumference (rArc + 10.5f * s, a);
                g.drawText (tk.text,
                            juce::Rectangle<float> (22.0f * s, 10.0f * s).withCentre (lblPt).toNearestInt(),
                            juce::Justification::centred, false);
            }

            // Red +1, +2, +3 micro-marks
            for (int r = 1; r <= 3; ++r)
            {
                const float a = angZero + (static_cast<float> (r) / 3.0f) * (angPlus3 - angZero);
                const auto p1 = pivot.getPointOnCircumference (rArc - 3.0f * s, a);
                const auto p2 = pivot.getPointOnCircumference (rArc + 3.5f * s, a);
                g.setColour (kVuRed.withAlpha (lit ? 0.9f : 0.45f));
                g.drawLine ({ p1, p2 }, std::max (0.8f, 1.1f * s));
            }

            // Center "GR / VU" engraving
            g.setColour (kVuInk.withAlpha (lit ? 0.65f : 0.42f));
            g.setFont (font (std::max (7.0f, 8.8f * s), Weight::semibold));
            g.drawText ("GR VU",
                        juce::Rectangle<float> (glass.getCentreX() - 28.0f * s, glass.getY() + 38.0f * s, 56.0f * s, 14.0f * s).toNearestInt(),
                        juce::Justification::centred, false);

            // Live numeric dB readout tucked cleanly in bottom-right of meter face
            const juce::String dbStr = lit ? (juce::String (grDb, 1) + " dB") : "BYP";
            g.setColour (kVuInk.withAlpha (lit ? 0.82f : 0.55f));
            g.setFont (monoFont (std::max (6.5f, 8.2f * s)));
            g.drawText (dbStr,
                        juce::Rectangle<float> (glass.getRight() - 56.0f * s, glass.getBottom() - 15.0f * s, 52.0f * s, 13.0f * s).toNearestInt(),
                        juce::Justification::centredRight, false);

            // Moving needle + subtle needle shadow
            const float needleAngle = dbToAngle (lit ? grDb : 0.0f);
            const auto nBase = pivot.getPointOnCircumference (rArc * 0.25f, needleAngle);
            const auto nTip  = pivot.getPointOnCircumference (rArc + 2.0f * s, needleAngle);

            g.setColour (tShadow().withAlpha (0.20f));
            g.drawLine (nBase.x + 1.5f * s, nBase.y + 1.5f * s, nTip.x + 1.5f * s, nTip.y + 1.5f * s, std::max (1.2f, 1.7f * s));
            g.setColour (colour::meterTrack);
            g.drawLine ({ nBase, nTip }, std::max (1.1f, 1.5f * s));

            // Pivot hood at bottom center
            const float hoodR = 11.0f * s;
            g.setColour (tPanel());
            g.fillEllipse (glass.getCentreX() - hoodR, glass.getBottom() - hoodR * 0.55f, hoodR * 2.0f, hoodR * 1.4f);

            // Subtle top glass reflection sheen & inner top vignette
            juce::ColourGradient topShadow (tShadow().withAlpha (0.35f), glass.getCentreX(), glass.getY(),
                                            tClear(), glass.getCentreX(), glass.getY() + 18.0f * s, false);
            g.setGradientFill (topShadow);
            g.fillRect (glass.withHeight (20.0f * s));
        }

        // Crisp arched metallic bezel highlight
        g.setColour (tCtrlDown().withAlpha (0.75f));
        g.strokePath (arch, juce::PathStrokeType (std::max (0.9f, 1.2f * s)));
    }

    void MrComperoView::paintStagePanel (juce::Graphics& g, int stageIndex, float ox, float oy, float s) const
    {
        const bool isS1 = (stageIndex == 0);
        const float panelY = isS1 ? 46.0f : 236.0f;
        const float alpha = bypassed ? 0.50f : 1.0f;
        const auto frame = scaledRectF (ox, oy, s, 38.0f, panelY, 784.0f, 184.0f);

        // Recessed matte panel interior + crisp off-white thin border matching reference faceplate
        g.setColour (kPanelFill.withAlpha (0.72f));
        g.fillRect (frame);
        g.setColour (kPanelBorder.withAlpha (bypassed ? 0.45f : 0.82f));
        g.drawRect (frame, std::max (1.0f, 1.25f * s));

        // 5 main knob top units, endpoint legends, bottom parameter titles & crisp mono values
        const std::array<float, 5> mainXs { 96.0f, 200.0f, 304.0f, 408.0f, 512.0f };
        const std::array<const char*, 5> units  { "dB", "X:1", "ms", "sec.", "dB" };
        const std::array<const char*, 5> mins   { "-20", "1", ".1", ".05", "-15" };
        const std::array<const char*, 5> maxs   { "+10", "20", "50", "2", "+15" };
        const std::array<const char*, 5> names  { "THRESHOLD", "RATIO", "ATTACK", "RELEASE", "MAKE-UP" };

        const std::array<const HardwareKnob*, 5> stageKnobs = isS1
            ? std::array<const HardwareKnob*, 5> { s1ThreshKnob.get(), s1RatioKnob.get(), s1AttackKnob.get(), s1ReleaseKnob.get(), s1MakeupKnob.get() }
            : std::array<const HardwareKnob*, 5> { s2ThreshKnob.get(), s2RatioKnob.get(), s2AttackKnob.get(), s2ReleaseKnob.get(), s2MakeupKnob.get() };

        const std::array<const char*, 5> paramIds = isS1
            ? std::array<const char*, 5> { "s1_threshold", "s1_ratio", "s1_attack", "s1_release", "s1_makeup" }
            : std::array<const char*, 5> { "s2_threshold", "s2_ratio", "s2_attack", "s2_release", "s2_makeup" };

        for (size_t i = 0; i < 5; ++i)
        {
            const float cx = mainXs[i];

            // Unit above knob
            g.setColour (kSilkDim.withAlpha (alpha));
            g.setFont (font (std::max (7.5f, 9.0f * s), Weight::medium));
            g.drawText (units[i], scaledRect (ox, oy, s, cx - 24.0f, panelY + 9.0f, 48.0f, 13.0f), juce::Justification::centred, false);

            // Endpoint legends
            g.setColour (kSilkDim.withAlpha (alpha * 0.90f));
            g.setFont (monoFont (std::max (6.8f, 8.0f * s)));
            g.drawText (mins[i], scaledRect (ox, oy, s, cx - 44.0f, panelY + 89.0f, 26.0f, 12.0f), juce::Justification::centredRight, false);
            g.drawText (maxs[i], scaledRect (ox, oy, s, cx + 18.0f, panelY + 89.0f, 26.0f, 12.0f), juce::Justification::centredLeft, false);

            // Parameter title
            g.setColour (kSilkText.withAlpha (alpha));
            g.setFont (font (std::max (7.8f, 9.4f * s), Weight::semibold));
            g.drawText (names[i], scaledRect (ox, oy, s, cx - 44.0f, panelY + 101.0f, 88.0f, 13.0f), juce::Justification::centred, false);

            // Crisp live mono value readout beneath title
            g.setColour (kSilkDim.withAlpha (alpha * 0.85f));
            g.setFont (monoFont (std::max (6.8f, 8.0f * s)));
            g.drawText (formatParamValue (paramIds[i], stageKnobs[i]->getValue()),
                        scaledRect (ox, oy, s, cx - 42.0f, panelY + 113.0f, 84.0f, 12.0f), juce::Justification::centred, false);
        }

        // HPF mini-knob label & live value (both stages)
        g.setColour (kSilkText.withAlpha (alpha));
        g.setFont (font (std::max (7.5f, 8.8f * s), Weight::semibold));
        g.drawText ("HPF", scaledRect (ox, oy, s, 126.0f, panelY + 120.0f, 44.0f, 12.0f), juce::Justification::centred, false);
        g.setColour (kSilkDim.withAlpha (alpha * 0.88f));
        g.setFont (monoFont (std::max (6.8f, 7.8f * s)));
        const double hpfVal = isS1 ? s1HpfKnob->getValue() : s2HpfKnob->getValue();
        g.drawText (formatParamValue (isS1 ? "s1_hpf" : "s2_hpf", hpfVal),
                    scaledRect (ox, oy, s, 118.0f, panelY + 167.0f, 60.0f, 12.0f), juce::Justification::centred, false);

        if (isS1)
        {
            // Stage 1 center silkscreen badge
            g.setColour (kSilkDim.withAlpha (alpha * 0.72f));
            g.setFont (font (std::max (7.5f, 8.8f * s), Weight::semibold));
            g.drawText ("STAGE 1  " + juce::String::charToString (0x2022) + "  0 VU = -18 dBFS",
                        scaledRect (ox, oy, s, 286.0f, panelY + 144.0f, 148.0f, 16.0f), juce::Justification::centred, false);

            // Global INPUT mini-knob silkscreen
            g.setColour (kSilkText.withAlpha (alpha));
            g.setFont (font (std::max (7.5f, 8.8f * s), Weight::semibold));
            g.drawText ("INPUT", scaledRect (ox, oy, s, 434.0f, panelY + 120.0f, 52.0f, 12.0f), juce::Justification::centred, false);
            g.setColour (kSilkDim.withAlpha (alpha * 0.88f));
            g.setFont (monoFont (std::max (6.8f, 7.8f * s)));
            g.drawText (formatParamValue ("input_gain", inputGainKnob->getValue()),
                        scaledRect (ox, oy, s, 428.0f, panelY + 167.0f, 64.0f, 12.0f), juce::Justification::centred, false);

            // Global MIX mini-knob silkscreen
            g.setColour (kSilkText.withAlpha (alpha));
            g.setFont (font (std::max (7.5f, 8.8f * s), Weight::semibold));
            g.drawText ("MIX", scaledRect (ox, oy, s, 538.0f, panelY + 120.0f, 48.0f, 12.0f), juce::Justification::centred, false);
            g.setColour (kSilkDim.withAlpha (alpha * 0.88f));
            g.setFont (monoFont (std::max (6.8f, 7.8f * s)));
            const double mixV = mixKnob->getValue();
            const juce::String mixTxt = mixV <= 0.01 ? "DRY" : (mixV >= 0.99 ? "WET" : formatParamValue ("mix", mixV));
            g.drawText (mixTxt, scaledRect (ox, oy, s, 534.0f, panelY + 167.0f, 56.0f, 12.0f), juce::Justification::centred, false);
        }
        else
        {
            // Stage 2 lower-right external sidechain routing & fallback status pill
            const auto scPill = scaledRectF (ox, oy, s, 304.0f, panelY + 136.0f, 276.0f, 28.0f);
            const bool extRouted = s2Ext && (sidechainChannel > 0);
            const bool extFallback = s2Ext && (sidechainChannel <= 0);

            g.setColour (colour::meterTrack.withAlpha (alpha));
            g.fillRoundedRectangle (scPill, 4.0f * s);
            g.setColour ((extRouted ? kExtAmber : (extFallback ? colour::warning : tCtrlHov())).withAlpha (alpha * 0.85f));
            g.drawRoundedRectangle (scPill, 4.0f * s, std::max (0.8f, 1.0f * s));

            // Key status LED dot
            const float dotR = 3.5f * s;
            const float dotX = scPill.getX() + 12.0f * s;
            const float dotY = scPill.getCentreY();
            const auto ledCol = extRouted ? kExtAmber : (extFallback ? colour::warning : kSilkDim.withAlpha (0.45f));
            g.setColour (ledCol.withAlpha (alpha));
            g.fillEllipse (dotX - dotR, dotY - dotR, dotR * 2.0f, dotR * 2.0f);

            juce::String scStatus;
            if (extRouted)
                scStatus = "EXT KEY: " + (sidechainName.isNotEmpty() ? sidechainName : ("Ch " + juce::String (sidechainChannel)));
            else if (extFallback)
                scStatus = "EXT ON " + juce::String::charToString (0x2022) + " NO KEY (INT FALLBACK)";
            else if (sidechainChannel > 0)
                scStatus = "INT KEY (" + sidechainName + " READY)";
            else
                scStatus = "STAGE 2 KEY: INTERNAL";

            g.setColour ((extRouted || extFallback ? kSilkText : kSilkDim).withAlpha (alpha));
            g.setFont (monoFont (std::max (7.2f, 8.6f * s)));
            g.drawFittedText (scStatus,
                              juce::Rectangle<float> (dotX + 9.0f * s, scPill.getY(), scPill.getWidth() - 26.0f * s, scPill.getHeight()).toNearestInt(),
                              juce::Justification::centredLeft, 1, 0.8f);
        }

        // Right Bay: Warm Cream-Backlit Analog GR VU Meter
        const bool stageHasMode = isS1 ? (s1Vca || s1Fet || s1Opto) : (s2Vca || s2Fet || s2Opto);
        paintAnalogVuMeter (g, scaledRectF (ox, oy, s, 602.0f, panelY + 10.0f, 204.0f, 92.0f),
                            isS1 ? s1MeterGrDb : s2MeterGrDb, stageHasMode, bypassed, s);

        // Stage Footer Row (under VCA / FET / OPTO buttons): INTERNAL label + live blend pill
        g.setColour (kSilkText.withAlpha (alpha * 0.92f));
        g.setFont (font (std::max (7.8f, 9.6f * s), Weight::semibold));
        g.drawFittedText (isS1 ? "INTERNAL" : "INTERNAL / EXTERNAL",
                          scaledRect (ox, oy, s, 597.0f, panelY + 157.0f, 114.0f, 20.0f),
                          juce::Justification::centredLeft, 1, 0.78f);

        const juce::String blendTxt = isS1 ? blendSummaryText (s1Vca, s1Fet, s1Opto)
                                           : blendSummaryText (s2Vca, s2Fet, s2Opto);
        const auto blendPill = scaledRectF (ox, oy, s, 713.0f, panelY + 158.0f, 98.0f, 18.0f);
        g.setColour ((stageHasMode ? tRaised() : tPanel()).withAlpha (alpha));
        g.fillRoundedRectangle (blendPill, 3.5f * s);
        g.setColour ((stageHasMode ? kSilkDim : colour::warning).withAlpha (alpha * 0.75f));
        g.drawRoundedRectangle (blendPill, 3.5f * s, std::max (0.8f, 0.95f * s));
        g.setColour ((stageHasMode ? kSilkText : colour::warning).withAlpha (alpha));
        g.setFont (monoFont (std::max (7.0f, 8.2f * s)));
        g.drawFittedText (blendTxt, blendPill.reduced (3.0f * s, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.75f);
    }

    void MrComperoView::paintLiveDragOverlay (juce::Graphics& g, float ox, float oy, float s) const
    {
        if (showingDragTip && activeDragValue.isNotEmpty())
        {
            const juce::String text = activeDragLabel + "  " + activeDragValue;
            const auto f = monoFont (std::max (8.5f, 10.0f * s));
            const float w = std::max (96.0f * s, juce::GlyphArrangement::getStringWidth (f, text) + 18.0f * s);
            const float h = 22.0f * s;
            const float tx = juce::jlimit (8.0f, static_cast<float> (getWidth()) - w - 8.0f, activeDragAnchor.x - w * 0.5f);
            const float ty = juce::jlimit (38.0f * s, static_cast<float> (getHeight()) - h - 8.0f, activeDragAnchor.y - 46.0f * s);
            const juce::Rectangle<float> tip (tx, ty, w, h);

            g.setColour ((colour::meterTrack).withAlpha (0.93f));
            g.fillRoundedRectangle (tip, 4.0f * s);
            g.setColour (colour::accent);
            g.drawRoundedRectangle (tip, 4.0f * s, std::max (1.0f, 1.2f * s));
            g.setColour (kSilkText);
            g.setFont (f);
            g.drawText (text, tip.toNearestInt(), juce::Justification::centred, false);
        }

        if (draggingScale)
        {
            const auto badge = scaledRectF (ox, oy, s, static_cast<float> (baseWidth) - 82.0f,
                                            static_cast<float> (baseHeight) - 30.0f, 56.0f, 20.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (badge, 4.0f * s);
            g.setColour (colour::accent);
            g.drawRoundedRectangle (badge, 4.0f * s, 1.0f);
            g.setColour (colour::text);
            g.setFont (monoFont (std::max (8.5f, 10.0f * s)));
            g.drawText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                        badge.toNearestInt(), juce::Justification::centred, false);
        }
    }

    void MrComperoView::paint (juce::Graphics& g)
    {
        g.fillAll (kChassisBottom);

        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        paintRackChassis (g, ox, oy, s);
        paintStagePanel (g, 0, ox, oy, s);
        paintStagePanel (g, 1, ox, oy, s);
        paintHeader (g, ox, oy, s);
        paintLiveDragOverlay (g, ox, oy, s);
    }
}
