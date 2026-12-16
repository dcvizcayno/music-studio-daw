#include "MrOssView.h"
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
#include <functional>
#include <map>
#include <memory>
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
        constexpr float kTwoPi = juce::MathConstants<float>::twoPi;
        constexpr float kRotaryStart = kPi * 1.25f;      // 7:30 (-135 deg from 12 o'clock)
        constexpr float kRotaryEnd   = kPi * 2.75f;      // 4:30 (+135 deg from 12 o'clock)
        constexpr float kRatioStart  = -kPi * 0.583333f; // -105 deg
        constexpr float kRatioEnd    =  kPi * 0.583333f; // +105 deg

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

        // Live theme-bound faceplate palette (ADR-0195, zero hardcoded hex)
        constexpr LiveColour kBezelBg       { [] { return tDeep(); } };
        constexpr LiveColour kBezelLine     { [] { return tLine(); } };
        constexpr LiveColour kChassisTop    { [] { return tRaised().interpolatedWith (tCtrl(), 0.35f); } };
        constexpr LiveColour kChassisMid    { [] { return tPanel().interpolatedWith (tCtrl(), 0.25f); } };
        constexpr LiveColour kChassisBottom { [] { return tDeep().interpolatedWith (tPanel(), 0.55f); } };
        constexpr LiveColour kStripFill     { [] { return tDeep().withAlpha (0.22f); } };
        constexpr LiveColour kSilkText      { [] { return tText(); } };
        constexpr LiveColour kSilkDim       { [] { return tTextDim(); } };
        constexpr LiveColour kReadoutInk    { [] { return tText().interpolatedWith (colour::warning, 0.16f); } };
        constexpr LiveColour kCrimsonOs     { [] { return colour::danger; } };
        constexpr LiveColour kAmberLit      { [] { return colour::warning; } };
        constexpr LiveColour kExtTeal       { [] { return colour::solo; } };
        constexpr LiveColour kVuCreamCenter { [] { return tVuCentre(); } };
        constexpr LiveColour kVuCreamEdge   { [] { return tVuEdge(); } };
        constexpr LiveColour kVuDimCenter   { [] { return tVuDimCentre(); } };
        constexpr LiveColour kVuDimEdge     { [] { return tVuDimEdge(); } };
        constexpr LiveColour kVuInk         { [] { return tVuInk(); } };
        constexpr LiveColour kVuCrimson     { [] { return tVuRed(); } };
        constexpr LiveColour kCapIvoryHi    { [] { return tRaised().interpolatedWith (tText(), currentLook().dark ? 0.24f : 0.08f); } };
        constexpr LiveColour kCapIvoryMid   { [] { return tCtrl().interpolatedWith (tText(), currentLook().dark ? 0.16f : 0.04f); } };
        constexpr LiveColour kCapIvoryLo    { [] { return tCtrlDown(); } };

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
            const int bw = std::max (18, juce::roundToInt (w * s));
            const int bh = std::max (18, juce::roundToInt (h * s));
            return juce::Rectangle<int> (bw, bh).withCentre ({ juce::roundToInt (ox + cx * s),
                                                               juce::roundToInt (oy + cy * s) });
        }

        float readParamValue (const model::Effect& e, std::string_view id, float fallback)
        {
            if (const auto it = e.params.find (std::string (id)); it != e.params.end() && std::isfinite (it->second))
                return it->second;
            return fallback;
        }

        bool paramsMatchValues (const model::Effect& e, const std::vector<float>& values)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrOss);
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

        /** Nonlinear analog VU calibration mapping [-20..0 dB] to normalized [0..1]
            with expanded resolution near 0 dB for authentic moving-coil readability. */
        float grDbToVuNorm (float grDb) noexcept
        {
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

    // =========================================================================================
    // Slim Dark Top Bezel Categorized Preset Menu Button (pure vector chevron)
    // =========================================================================================
    struct MrOssView::PresetMenuButton final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit PresetMenuButton (MrOssView& o) : owner (o)
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setRepaintsOnMouseActivity (true);
        }

        void setDisplay (const juce::String& name, bool dirty)
        {
            if (presetText != name || isDirty != dirty)
            {
                presetText = name;
                isDirty = dirty;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto r = getLocalBounds().toFloat().reduced (0.5f);

            g.setColour (hovered ? tRaised() : tPanel());
            g.fillRoundedRectangle (r, 3.5f * s);
            g.setColour (hovered ? tCtrlDown() : tCtrl());
            g.drawRoundedRectangle (r, 3.5f * s, std::max (0.8f, 1.0f * s));

            const float chevAreaW = 18.0f * s;
            auto textArea = r.withTrimmedLeft (8.0f * s).withTrimmedRight (chevAreaW);

            if (isDirty)
            {
                const auto starArea = textArea.removeFromLeft (11.0f * s);
                g.setColour (kAmberLit);
                g.setFont (font (std::max (9.0f, 12.0f * s), Weight::semibold));
                g.drawText ("*", starArea.toNearestInt(), juce::Justification::centredLeft, false);
            }

            g.setColour (kSilkText);
            g.setFont (font (std::max (8.5f, 11.0f * s), Weight::medium));
            g.drawFittedText (presetText.isNotEmpty() ? presetText : "Custom",
                              textArea.toNearestInt(), juce::Justification::centredLeft, 1, 0.85f);

            // Pure vector downward triangle chevron
            const float cx = r.getRight() - chevAreaW * 0.5f;
            const float cy = r.getCentreY() + 0.5f * s;
            const float hw = 3.6f * s;
            const float hh = 2.4f * s;
            juce::Path tri;
            tri.startNewSubPath (cx - hw, cy - hh);
            tri.lineTo (cx + hw, cy - hh);
            tri.lineTo (cx, cy + hh);
            tri.closeSubPath();
            g.setColour (kSilkDim);
            g.fillPath (tri);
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
            if (onClick)
                onClick();
        }

        std::function<void()> onClick;
        MrOssView& owner;
        juce::String presetText { "Init / Default" };
        bool isDirty = false;
        bool hovered = false;
    };

    // =========================================================================================
    // Bottom-Right Aspect-Locked Corner Resize Handle (50% - 200%)
    // =========================================================================================
    struct MrOssView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrOssView& o) : owner (o)
        {
            setTooltip ("Drag to resize (50% - 200%). Double-click resets to 100%. Right-click for Size menu.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (2.0f);
            g.setColour (hovering || dragging ? kAmberLit : kSilkDim.withAlpha (0.68f));
            const float stroke = std::max (1.2f, r.getWidth() * 0.085f);
            for (int i = 0; i < 3; ++i)
            {
                const float inset = 2.5f + static_cast<float> (i) * (r.getWidth() * 0.25f);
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrOssView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrOssView::baseHeight);
            const float next = MrOssView::clampScale (startScale + (std::fabs (dx) >= std::fabs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrOssView::defaultScale);
        }

        MrOssView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================================
    // Custom Pure-Vector Hardware Knob (Large Bakelite w/ Matte Off-White Cap & Small Fluted)
    // Supports Shift fine drag, horizontal touch slide-away fine drag, detent, & double-click reset
    // =========================================================================================
    struct MrOssView::HardwareKnob final : public juce::Component, public juce::SettableTooltipClient
    {
        enum class Style { largeSkirtedIvory, smallFluted };

        HardwareKnob (MrOssView& o, Style st, juce::String displayLabel,
                      double minV, double maxV, double defV, bool logScale, int stepCount = 0)
            : owner (o), style (st), label (std::move (displayLabel)),
              minVal (minV), maxVal (maxV), defaultVal (defV), value (defV),
              logarithmic (logScale), steps (stepCount)
        {
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            setRepaintsOnMouseActivity (true);
        }

        void setCenterDetent (bool enabled, double target = 0.0, double window = 0.22) noexcept
        {
            hasDetent = enabled;
            detentTarget = target;
            detentWindow = window;
        }

        [[nodiscard]] double getValue() const noexcept { return value; }
        [[nodiscard]] bool isDragging() const noexcept { return dragging; }

        void setValue (double v, bool notify = false)
        {
            double clamped = juce::jlimit (minVal, maxVal, std::isfinite (v) ? v : defaultVal);
            if (steps >= 2)
                clamped = juce::jlimit (minVal, maxVal, std::round (clamped));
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
            double raw = 0.0;
            if (logarithmic && minVal > 0.0)
            {
                const double logMin = std::log (minVal);
                const double logMax = std::log (maxVal);
                raw = std::exp (logMin + t * (logMax - logMin));
            }
            else
            {
                raw = minVal + t * (maxVal - minVal);
            }
            if (steps >= 2)
                raw = std::round (raw);
            return juce::jlimit (minVal, maxVal, raw);
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto bounds = getLocalBounds().toFloat();
            const float side = std::min (bounds.getWidth(), bounds.getHeight());
            const auto c = bounds.getCentre();
            const float alpha = owner.bypassed ? 0.58f : 1.0f;
            const float norm = normalized();

            if (style == Style::largeSkirtedIvory)
            {
                const float angle = kRotaryStart + norm * (kRotaryEnd - kRotaryStart);
                const float rOuter = side * 0.445f;
                const float rSkirtInner = rOuter * 0.80f;
                const float rCap = rOuter * 0.62f;

                // Soft multi-layer hardware drop shadow
                g.setColour (tShadow().withAlpha (0.50f * alpha));
                g.fillEllipse (c.x - rOuter * 1.01f, c.y - rOuter * 0.94f + 3.2f * s, rOuter * 2.02f, rOuter * 2.02f);
                g.setColour (tShadow().withAlpha (0.24f * alpha));
                g.fillEllipse (c.x - rOuter * 1.08f, c.y - rOuter * 0.96f + 4.4f * s, rOuter * 2.16f, rOuter * 2.16f);

                // Wide black vintage bakelite skirt base
                juce::ColourGradient baseGrad (tRaised().withAlpha (alpha),
                                               c.x - rOuter * 0.55f, c.y - rOuter * 0.70f,
                                               tDeep().withAlpha (alpha),
                                               c.x + rOuter * 0.55f, c.y + rOuter * 0.75f, false);
                baseGrad.addColour (0.45, colour::meterTrack.withAlpha (alpha));
                g.setGradientFill (baseGrad);
                g.fillEllipse (c.x - rOuter, c.y - rOuter, rOuter * 2.0f, rOuter * 2.0f);

                // Subtle outer chamfer rim
                g.setColour ((hovered || dragging ? kSilkText : tCtrlHov()).withAlpha ((hovered || dragging ? 0.42f : 0.55f) * alpha));
                g.drawEllipse (c.x - rOuter, c.y - rOuter, rOuter * 2.0f, rOuter * 2.0f, std::max (0.9f, 1.15f * s));

                // Tactile scalloped 16-flute bakelite grip body inside skirt
                constexpr int kFlutes = 16;
                constexpr int kSegs = kFlutes * 4;
                juce::Path flutes;
                for (int i = 0; i < kSegs; ++i)
                {
                    const float theta = kTwoPi * static_cast<float> (i) / static_cast<float> (kSegs) + angle;
                    const float wave = 0.5f + 0.5f * std::cos (static_cast<float> (kFlutes) * (theta - angle));
                    const float r = rSkirtInner * (0.925f + 0.075f * wave);
                    const float px = c.x + r * std::sin (theta);
                    const float py = c.y - r * std::cos (theta);
                    if (i == 0) flutes.startNewSubPath (px, py);
                    else        flutes.lineTo (px, py);
                }
                flutes.closeSubPath();

                juce::ColourGradient fluteGrad (tCtrl().withAlpha (alpha),
                                                c.x - rSkirtInner * 0.5f, c.y - rSkirtInner * 0.7f,
                                                tDeep().withAlpha (alpha),
                                                c.x + rSkirtInner * 0.5f, c.y + rSkirtInner * 0.7f, false);
                g.setGradientFill (fluteGrad);
                g.fillPath (flutes);
                g.setColour (tDeep().withAlpha (0.85f * alpha));
                g.strokePath (flutes, juce::PathStrokeType (std::max (0.8f, 1.0f * s)));

                // Recessed dark bevel groove surrounding the matte off-white center cap
                g.setColour (tDeep().withAlpha (alpha));
                g.fillEllipse (c.x - rCap - 1.6f * s, c.y - rCap - 1.6f * s,
                               (rCap + 1.6f * s) * 2.0f, (rCap + 1.6f * s) * 2.0f);

                // Matte off-white / warm ivory center cap
                const juce::Rectangle<float> capRect (c.x - rCap, c.y - rCap, rCap * 2.0f, rCap * 2.0f);
                juce::ColourGradient capGrad (kCapIvoryHi.withAlpha (alpha), c.x - rCap * 0.50f, c.y - rCap * 0.65f,
                                              kCapIvoryLo.withAlpha (alpha), c.x + rCap * 0.60f, c.y + rCap * 0.65f, false);
                capGrad.addColour (0.52, kCapIvoryMid.withAlpha (alpha));
                g.setGradientFill (capGrad);
                g.fillEllipse (capRect);

                // Subtle top specular highlight on matte ivory cap
                g.setColour (tSheen().withAlpha ((hovered || dragging ? 0.45f : 0.25f) * alpha));
                g.drawEllipse (capRect.reduced (0.8f * s), std::max (0.8f, 1.0f * s));

                // Milled dark indicator pointer extending across ivory cap + matching skirt notch
                {
                    juce::Graphics::ScopedSaveState save (g);
                    g.addTransform (juce::AffineTransform::rotation (angle, c.x, c.y));

                    // Pointer notch on outer black skirt (high contrast white hairline)
                    g.setColour (kSilkText.withAlpha (0.92f * alpha));
                    g.drawLine (c.x, c.y - rCap - 2.0f * s, c.x, c.y - rOuter + 1.8f * s, std::max (1.4f, 2.0f * s));

                    // Milled dark indicator line on off-white cap
                    const float lineW = std::max (2.0f, rCap * 0.145f);
                    const juce::Rectangle<float> slot (c.x - lineW * 0.5f, c.y - rCap * 0.94f, lineW, rCap * 0.86f);
                    g.setColour (tSheen().withAlpha (0.28f * alpha));
                    g.fillRoundedRectangle (slot.translated (0.6f * s, 0.5f * s), lineW * 0.35f);
                    g.setColour (colour::meterTrack.withAlpha (alpha));
                    g.fillRoundedRectangle (slot, lineW * 0.35f);
                }
            }
            else
            {
                // Small black fluted pointer knob (RATIO, ATTACK, RELEASE, DETECTOR strip, MIX)
                const float angle = (steps >= 2)
                    ? (kRatioStart + norm * (kRatioEnd - kRatioStart))
                    : (kRotaryStart + norm * (kRotaryEnd - kRotaryStart));
                const float rOuter = side * 0.405f;
                const float rCap = rOuter * 0.72f;

                // Soft cast drop shadow
                g.setColour (tShadow().withAlpha (0.54f * alpha));
                g.fillEllipse (c.x - rOuter * 0.98f, c.y - rOuter * 0.92f + 2.2f * s, rOuter * 1.96f, rOuter * 1.96f);

                // Subtle hover/drag focus halo
                if (hovered || dragging)
                {
                    g.setColour ((dragging ? kAmberLit : kSilkText).withAlpha (dragging ? 0.55f : 0.25f));
                    g.drawEllipse (c.x - rOuter - 1.8f * s, c.y - rOuter - 1.8f * s,
                                   (rOuter + 1.8f * s) * 2.0f, (rOuter + 1.8f * s) * 2.0f,
                                   std::max (0.9f, 1.15f * s));
                }

                // 10-flute scalloped black bakelite outer body
                constexpr int kFlutes = 10;
                constexpr int kSegs = kFlutes * 5;
                juce::Path skirt;
                for (int i = 0; i < kSegs; ++i)
                {
                    const float theta = kTwoPi * static_cast<float> (i) / static_cast<float> (kSegs) + angle;
                    const float wave = 0.5f + 0.5f * std::cos (static_cast<float> (kFlutes) * (theta - angle));
                    const float r = rOuter * (0.91f + 0.09f * wave);
                    const float px = c.x + r * std::sin (theta);
                    const float py = c.y - r * std::cos (theta);
                    if (i == 0) skirt.startNewSubPath (px, py);
                    else        skirt.lineTo (px, py);
                }
                skirt.closeSubPath();

                juce::ColourGradient skirtGrad (tCtrl().withAlpha (alpha),
                                                c.x - rOuter * 0.45f, c.y - rOuter * 0.80f,
                                                tDeep().withAlpha (alpha),
                                                c.x + rOuter * 0.45f, c.y + rOuter * 0.80f, false);
                g.setGradientFill (skirtGrad);
                g.fillPath (skirt);
                g.setColour (((hovered || dragging) ? tCtrlDown() : tPanel()).withAlpha (alpha));
                g.strokePath (skirt, juce::PathStrokeType (std::max (0.8f, 0.95f * s)));

                // Recessed inner charcoal-black cap
                juce::ColourGradient capGrad (tRaised().withAlpha (alpha), c.x, c.y - rCap,
                                              colour::meterTrack.withAlpha (alpha), c.x, c.y + rCap, false);
                g.setGradientFill (capGrad);
                g.fillEllipse (c.x - rCap, c.y - rCap, rCap * 2.0f, rCap * 2.0f);

                g.setColour ((dragging ? kAmberLit : kSilkText).withAlpha ((dragging ? 0.72f : 0.20f) * alpha));
                g.drawEllipse (c.x - rCap, c.y - rCap, rCap * 2.0f, rCap * 2.0f, std::max (0.75f, 0.95f * s));

                // Crisp off-white pointer bar from inner cap to outer rim
                const auto pInner = c.getPointOnCircumference (rCap * 0.14f, angle);
                const auto pOuter = c.getPointOnCircumference (rOuter * 0.92f, angle);
                g.setColour (kSilkText.withAlpha (alpha));
                g.drawLine ({ pInner, pOuter }, std::max (1.6f, 2.2f * s));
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
            fineActive = e.mods.isShiftDown();
            dragStartX = e.position.x;
            lastDragY = e.position.y;
            accumulatedNorm = static_cast<double> (normalized());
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

            // Desktop Shift fine mode OR touch horizontal slide-away fine mode
            const float scale = owner.currentScale();
            const float absDx = std::fabs (e.position.x - dragStartX);
            const float slideThreshold = 34.0f * scale;
            double fineMultiplier = 1.0;
            if (e.mods.isShiftDown())
            {
                fineMultiplier = 5.0;
                fineActive = true;
            }
            else if (absDx > slideThreshold)
            {
                const double t = std::clamp (static_cast<double> ((absDx - slideThreshold) / (110.0f * scale)), 0.0, 1.0);
                fineMultiplier = 1.0 + 3.5 * t;
                fineActive = true;
            }
            else
            {
                fineActive = false;
            }

            const double baseSweep = (steps >= 2) ? 105.0 : 158.0;
            const double sensitivity = baseSweep * fineMultiplier;
            accumulatedNorm = juce::jlimit (0.0, 1.0, accumulatedNorm + static_cast<double> (dy) / sensitivity);

            double nextVal = fromNormalized (accumulatedNorm);
            if (hasDetent && ! fineActive && std::fabs (nextVal - detentTarget) <= detentWindow)
                nextVal = detentTarget;

            setValue (nextVal, true);
            notifyDragOverlay (true);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (! dragging)
                return;
            dragging = false;
            fineActive = false;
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
            accumulatedNorm = static_cast<double> (normalized());
            if (onDragEnd)
                onDragEnd();
            notifyDragOverlay (false);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::fabs (wheel.deltaY) < 1.0e-5f)
                return;
            if (onDragStart)
                onDragStart();
            if (steps >= 2)
            {
                const double dir = wheel.deltaY > 0.0f ? 1.0 : -1.0;
                setValue (std::round (value) + dir, true);
            }
            else
            {
                const double step = (e.mods.isShiftDown() ? 0.008 : 0.038) * (wheel.deltaY > 0.0f ? 1.0 : -1.0);
                setValue (fromNormalized (static_cast<double> (normalized()) + step), true);
            }
            if (onDragEnd)
                onDragEnd();
        }

        void notifyDragOverlay (bool show)
        {
            if (onDragOverlay)
                onDragOverlay (show, label, value, getBounds().toFloat().getCentre(), fineActive);
        }

        std::function<void()> onDragStart;
        std::function<void()> onDragEnd;
        std::function<void (double)> onValueChange;
        std::function<void (bool, const juce::String&, double, juce::Point<float>, bool)> onDragOverlay;

        MrOssView& owner;
        Style style;
        juce::String label;
        double minVal = 0.0;
        double maxVal = 1.0;
        double defaultVal = 0.0;
        double value = 0.0;
        bool logarithmic = false;
        int steps = 0;
        bool hasDetent = false;
        double detentTarget = 0.0;
        double detentWindow = 0.22;
        bool hovered = false;
        bool dragging = false;
        bool gestureStarted = false;
        bool fineActive = false;
        double accumulatedNorm = 0.0;
        float dragStartX = 0.0f;
        float lastDragY = 0.0f;
    };

    // =========================================================================================
    // Machined Brushed Chrome Bat-Handle Metallic Toggle Switch (Vertical or Horizontal)
    // =========================================================================================
    struct MrOssView::MetallicToggle final : public juce::Component, public juce::SettableTooltipClient
    {
        enum class Orientation { vertical, horizontal };

        MetallicToggle (MrOssView& o, Orientation orient)
            : owner (o), orientation (orient)
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setRepaintsOnMouseActivity (true);
        }

        void setState (bool on) noexcept
        {
            if (state != on)
            {
                state = on;
                repaint();
            }
        }

        [[nodiscard]] bool getState() const noexcept { return state; }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const auto c = b.getCentre();
            const float unit = std::min (b.getWidth(), b.getHeight()) * 0.42f;

            // Cast drop shadow under circular mounting washer
            const float washerR = unit * 0.78f;
            g.setColour (tShadow().withAlpha (0.54f));
            g.fillEllipse (c.x - washerR, c.y - washerR + unit * 0.10f, washerR * 2.0f, washerR * 2.0f);

            // Outer brushed metallic washer
            juce::ColourGradient washerGrad (tLineStr(), c.x - washerR, c.y - washerR,
                                             tPanel(), c.x + washerR, c.y + washerR, false);
            g.setGradientFill (washerGrad);
            g.fillEllipse (c.x - washerR, c.y - washerR, washerR * 2.0f, washerR * 2.0f);

            // Brushed chrome hexagonal mounting nut
            const float hexR = unit * 0.63f;
            juce::Path hex;
            for (int i = 0; i < 6; ++i)
            {
                const float a = static_cast<float> (i) * (kTwoPi / 6.0f) + kPi / 6.0f;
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
            g.strokePath (hex, juce::PathStrokeType (std::max (0.85f, unit * 0.05f)));

            // Threaded bushing & recessed socket well
            const float bushR = unit * 0.39f;
            g.setColour (tCtrlDown());
            g.fillEllipse (c.x - bushR, c.y - bushR, bushR * 2.0f, bushR * 2.0f);
            const float wellR = unit * 0.27f;
            g.setColour (tDeep());
            g.fillEllipse (c.x - wellR, c.y - wellR, wellR * 2.0f, wellR * 2.0f);

            // Tapered chrome bat-handle lever (vertical: UP=on/DOWN=off; horizontal: RIGHT=IN/LEFT=OUT)
            const float len = unit * 0.88f;
            const float baseHalfW = unit * 0.15f;
            const float tipR = unit * 0.23f;

            juce::Path lever;
            lever.startNewSubPath (-baseHalfW, 0.0f);
            lever.lineTo (-tipR, -len);
            lever.addCentredArc (0.0f, -len, tipR, tipR, 0.0f, -kPi * 0.5f, kPi * 0.5f, false);
            lever.lineTo (baseHalfW, 0.0f);
            lever.closeSubPath();

            float rotRad = 0.0f;
            if (orientation == Orientation::vertical)
                rotRad = state ? 0.0f : kPi;
            else
                rotRad = state ? (kPi * 0.5f) : (-kPi * 0.5f);

            const auto xform = juce::AffineTransform::rotation (rotRad).translated (c.x, c.y);

            // Cast shadow onto faceplate
            g.setColour (tShadow().withAlpha (0.50f));
            g.fillPath (lever, xform.translated (unit * 0.10f, unit * 0.15f));

            // Cylindrical brushed chrome gradient
            {
                juce::Graphics::ScopedSaveState save (g);
                g.addTransform (xform);

                juce::ColourGradient chromeGrad (tCtrlHov(), -tipR, 0.0f,
                                                 tPanel(),  tipR, 0.0f, false);
                chromeGrad.addColour (0.34, tText());
                chromeGrad.addColour (0.60, tTextDim());
                g.setGradientFill (chromeGrad);
                g.fillPath (lever);

                const float specR = tipR * 0.44f;
                g.setColour (tSheen().withAlpha (hovered ? 0.82f : 0.60f));
                g.fillEllipse (-specR * 1.0f, -len - specR * 0.85f, specR * 1.45f, specR * 1.25f);

                g.setColour (colour::meterTrack.withAlpha (0.72f));
                g.strokePath (lever, juce::PathStrokeType (std::max (0.8f, unit * 0.042f)));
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
            if (onToggle)
                onToggle();
        }

        std::function<void()> onToggle;
        MrOssView& owner;
        Orientation orientation;
        bool state = false;
        bool hovered = false;
    };

    // =========================================================================================
    // Clickable Lower Right-Center Silkscreen Logo Badge (toggles 4x Oversampling)
    // =========================================================================================
    struct MrOssView::OversampleBadge final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit OversampleBadge (MrOssView& o) : owner (o)
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setRepaintsOnMouseActivity (true);
        }

        void setOversample (bool on) noexcept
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
            const float alpha = owner.bypassed ? 0.62f : 1.0f;

            // Subtle interactive hover/press outline so badge reads cleanly as silkscreen until interacted with
            if (hovered || pressed || is4x)
            {
                const auto frame = b.reduced (2.0f * s, 4.0f * s);
                if (hovered || pressed)
                {
                    g.setColour (tShadow().withAlpha (pressed ? 0.24f : 0.14f));
                    g.fillRoundedRectangle (frame, 4.0f * s);
                }
                g.setColour ((is4x ? kCrimsonOs : kSilkText).withAlpha ((hovered ? 0.55f : 0.22f) * alpha));
                g.drawRoundedRectangle (frame, 4.0f * s, std::max (0.8f, 1.0f * s));
            }

            const juce::Colour textCol = (is4x ? kCrimsonOs : kSilkText).withAlpha (alpha);
            const juce::Colour subCol  = (is4x ? kCrimsonOs.brighter (0.12f) : kSilkDim).withAlpha (alpha);

            // Subtle crisp engraving shadow
            const float shY = std::max (0.8f, 1.0f * s);

            // Line 1: MR. MUSIC STUDIO (small)
            const auto line1 = juce::Rectangle<float> (b.getX(), b.getY() + 10.0f * s, b.getWidth(), 14.0f * s);
            g.setFont (font (std::max (6.8f, 8.6f * s), Weight::semibold));
            g.setColour (tShadow().withAlpha (0.35f));
            g.drawFittedText ("MR. MUSIC STUDIO", line1.translated (0.0f, shY).toNearestInt(), juce::Justification::centred, 1, 0.85f);
            g.setColour (subCol);
            g.drawFittedText ("MR. MUSIC STUDIO", line1.toNearestInt(), juce::Justification::centred, 1, 0.85f);

            // Line 2: MR OSS (bold)
            const auto line2 = juce::Rectangle<float> (b.getX(), b.getY() + 25.0f * s, b.getWidth(), 28.0f * s);
            g.setFont (font (std::max (13.0f, 22.0f * s), Weight::semibold));
            g.setColour (tShadow().withAlpha (0.42f));
            g.drawFittedText ("MR OSS", line2.translated (0.0f, shY).toNearestInt(), juce::Justification::centred, 1, 0.80f);
            g.setColour (textCol);
            g.drawFittedText ("MR OSS", line2.toNearestInt(), juce::Justification::centred, 1, 0.80f);

            // Line 3: LIMITING AMPLIFIER (medium)
            const auto line3 = juce::Rectangle<float> (b.getX(), b.getY() + 53.0f * s, b.getWidth(), 15.0f * s);
            g.setFont (font (std::max (7.2f, 9.8f * s), Weight::medium));
            g.setColour (tShadow().withAlpha (0.35f));
            g.drawFittedText ("LIMITING AMPLIFIER", line3.translated (0.0f, shY).toNearestInt(), juce::Justification::centred, 1, 0.85f);
            g.setColour (textCol.withAlpha (0.92f * alpha));
            g.drawFittedText ("LIMITING AMPLIFIER", line3.toNearestInt(), juce::Justification::centred, 1, 0.85f);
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
        MrOssView& owner;
        bool is4x = false;
        bool hovered = false;
        bool pressed = false;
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

        // --- Slim Dark Top Bezel Controls ---
        prevPresetBtn.setTooltip ("Load previous Mr OSS preset");
        prevPresetBtn.onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (prevPresetBtn);

        presetMenuBtn = std::make_unique<PresetMenuButton> (*this);
        presetMenuBtn->setTooltip ("Open categorized Mr OSS presets menu (* indicates modified parameters)");
        presetMenuBtn->onClick = [this] { showCategorizedPresetMenu(); };
        addAndMakeVisible (*presetMenuBtn);

        nextPresetBtn.setTooltip ("Load next Mr OSS preset");
        nextPresetBtn.onClick = [this] { stepPreset (1); };
        addAndMakeVisible (nextPresetBtn);

        savePresetBtn.setTooltip ("Save current Mr OSS settings as a user preset (.mseffect)");
        savePresetBtn.onClick = [this] { askToSaveUserPreset(); };
        addAndMakeVisible (savePresetBtn);

        initPresetBtn.setTooltip ("Initialize all Mr OSS controls to default settings");
        initPresetBtn.onClick = [this] { resetToInit(); };
        addAndMakeVisible (initPresetBtn);

        deletePresetBtn.setTooltip ("Delete selected user preset (factory presets are read-only)");
        deletePresetBtn.onClick = [this] { askToDeleteUserPreset(); };
        addAndMakeVisible (deletePresetBtn);

        slotABtn.setClickingTogglesState (false);
        slotABtn.setTooltip ("Switch to A comparison state (Undo-safe)");
        slotABtn.onClick = [this] { switchAbSlot (0); };
        addAndMakeVisible (slotABtn);

        slotBBtn.setClickingTogglesState (false);
        slotBBtn.setTooltip ("Switch to B comparison state (Undo-safe)");
        slotBBtn.onClick = [this] { switchAbSlot (1); };
        addAndMakeVisible (slotBBtn);

        copyABBtn.setTooltip ("Copy active A/B state into the alternate slot");
        copyABBtn.onClick = [this] { copyAbSlot(); };
        addAndMakeVisible (copyABBtn);

        keyBox.setTooltip ("External Sidechain Source (used when faceplate EXT-SC switch is ON)");
        keyBox.onChange = [this]
        {
            const int key = keyBox.getSelectedId() - 1;
            edit ([key] (model::Effect& e) { e.sidechain = key > 0 ? key : -1; }, true);
        };
        addAndMakeVisible (keyBox);

        sizeMenuBtn.setTooltip ("Choose Mr OSS window size (50% - 200%) or set current size as default");
        sizeMenuBtn.onClick = [this]
        {
            const auto pt = sizeMenuBtn.getScreenBounds().getBottomLeft();
            showScaleMenu (pt);
        };
        addAndMakeVisible (sizeMenuBtn);

        // --- Top Row Faceplate Controls ---
        interstageToggle = std::make_unique<MetallicToggle> (*this, MetallicToggle::Orientation::horizontal);
        interstageToggle->setTooltip ("INTERSTAGE: Switchable interstage transformer (OUT = clean bypass, IN = iron-core warmth & harmonics)");
        interstageToggle->onToggle = [this] { toggleBoolParam ("interstage", 1.0f); };
        addAndMakeVisible (*interstageToggle);

        inputKnob = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::largeSkirtedIvory, "INPUT", 0.0, 60.0, 18.0, false);
        inputKnob->setTooltip ("INPUT: Gain-compensated tube input drive (0 to 60 dB, 0-100 dial). Shift or slide-away: fine, Double-click: reset");
        wireKnob (*inputKnob, "input_db");

        ratioKnob = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::smallFluted, "RATIO", 0.0, 3.0, 1.0, false, 4);
        ratioKnob->setTooltip ("RATIO: 4-step variable-mu feedback ratio (2:1, 4:1, 8:1, 12:1). Double-click: reset");
        wireKnob (*ratioKnob, "ratio");

        attackKnob = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::smallFluted, "ATTACK", 0.1, 2.0, 0.6, true);
        attackKnob->setTooltip ("ATTACK: Fast (0.1 ms, CCW) to Slow (2.0 ms, CW). Shift or slide-away: fine, Double-click: reset");
        wireKnob (*attackKnob, "attack_ms");

        outputKnob = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::largeSkirtedIvory, "OUTPUT", -30.0, 30.0, 0.0, false);
        outputKnob->setCenterDetent (true, 0.0, 0.6);
        outputKnob->setTooltip ("OUTPUT: Output stage level (-30 to +30 dB, 50 = 0 dB). Shift or slide-away: fine, Double-click: reset");
        wireKnob (*outputKnob, "output_db");

        releaseKnob = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::smallFluted, "RELEASE", 27.0, 572.0, 160.0, true);
        releaseKnob->setTooltip ("RELEASE: Fast (27 ms, CCW) to Slow (572 ms, CW). Shift or slide-away: fine, Double-click: reset");
        wireKnob (*releaseKnob, "release_ms");

        powerToggle = std::make_unique<MetallicToggle> (*this, MetallicToggle::Orientation::vertical);
        powerToggle->setTooltip ("POWER: Click-free hardware bypass (synced bidirectionally with host bypass)");
        powerToggle->onToggle = [this] { togglePower(); };
        addAndMakeVisible (*powerToggle);

        // --- Bottom Row Faceplate Controls (Detector Strip, 4x OS Badge, Mix, Ext-SC) ---
        hpfKnob = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::smallFluted, "HPF", 20.0, 500.0, 20.0, true);
        hpfKnob->setTooltip ("DETECTOR HPF: 12 dB/oct sidechain high-pass filter (20 Hz = Off up to 500 Hz)");
        wireKnob (*hpfKnob, "sc_hpf_hz");

        midFreqKnob = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::smallFluted, "MID F.", 500.0, 10000.0, 2500.0, true);
        midFreqKnob->setTooltip ("DETECTOR MID F.: Sidechain mid bell center frequency (500 Hz to 10 kHz)");
        wireKnob (*midFreqKnob, "sc_mid_freq_hz");

        midGainKnob = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::smallFluted, "MID G.", -6.0, 6.0, 0.0, false);
        midGainKnob->setCenterDetent (true, 0.0, 0.22);
        midGainKnob->setTooltip ("DETECTOR MID G.: Sidechain mid bell gain (-6 to +6 dB, center detent at 0 dB)");
        wireKnob (*midGainKnob, "sc_mid_gain_db");

        hfKnob = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::smallFluted, "HF / FLAT", -16.0, 0.0, 0.0, false);
        hfKnob->setTooltip ("DETECTOR HF / FLAT: Dynamic HF emphasis & attenuation (-16 dB HF at CCW to 0 dB FLAT at CW)");
        wireKnob (*hfKnob, "sc_hf_db");

        oversampleBadge = std::make_unique<OversampleBadge> (*this);
        oversampleBadge->setTooltip ("Click MR OSS logo to toggle 4x polyphase oversampling (1x = 0 smp, 4x = 16 smp APDC)");
        oversampleBadge->onClick = [this] { toggleOversampling(); };
        addAndMakeVisible (*oversampleBadge);

        mixKnob = std::make_unique<HardwareKnob> (*this, HardwareKnob::Style::smallFluted, "MIX", 0.0, 1.0, 1.0, false);
        mixKnob->setTooltip ("MIX: Phase-coherent parallel Dry/Wet blend (0% DRY to 100% WET)");
        wireKnob (*mixKnob, "mix_pct");

        extScToggle = std::make_unique<MetallicToggle> (*this, MetallicToggle::Orientation::vertical);
        extScToggle->setTooltip ("EXT-SC: Key detector from external sidechain source (fails safely to 0 dB GR if no bus is routed)");
        extScToggle->onToggle = [this] { toggleBoolParam ("ext_sc", 0.0f); };
        addAndMakeVisible (*extScToggle);

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        reloadPresets();
        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrOssView::~MrOssView()
    {
        stopTimer();
        studio.removeListener (this);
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

    void MrOssView::wireKnob (HardwareKnob& knob, const char* paramId)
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
        addAndMakeVisible (knob);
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

    void MrOssView::toggleOversampling()
    {
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        const bool next4x = readParamValue (*cur, "oversample_4x", 0.0f) < 0.5f;
        const float nextVal = next4x ? 1.0f : 0.0f;
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "oversample_4x", true);
        edit ([nextVal] (model::Effect& e) { e.params["oversample_4x"] = nextVal; }, true);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "oversample_4x", false);
        showToast (next4x ? "4x Oversampling Enabled" : "4x Oversampling Disabled");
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
        deletePresetBtn.setEnabled (canDelete);
    }

    void MrOssView::showCategorizedPresetMenu()
    {
        reloadPresets();
        if (const auto* e = effect())
            syncPresetSelection (*e);

        juce::PopupMenu menu;
        menu.addSectionHeader ("Mr OSS Factory Presets");

        // Preserve category encounter order from builtInPresets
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

    void MrOssView::resetToInit()
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrOss);
        activePresetIndex = -1;
        presetDirty = false;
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
            abInitialized = true;
        }
    }

    void MrOssView::switchAbSlot (int targetSlot)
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

    void MrOssView::copyAbSlot()
    {
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        captureActiveSlot (*cur);
        const int dstSlot = 1 - activeAbSlot;
        abSlots[static_cast<size_t> (dstSlot)] = abSlots[static_cast<size_t> (activeAbSlot)];
        abBypassed[static_cast<size_t> (dstSlot)] = abBypassed[static_cast<size_t> (activeAbSlot)];
        studio.setMessage (activeAbSlot == 0 ? "Mr OSS: copied A to B." : "Mr OSS: copied B to A.");
    }

    // =========================================================================================
    // Refresh & 30 Hz Telemetry Timer
    // =========================================================================================
    void MrOssView::projectChanged()
    {
        refresh();
    }

    void MrOssView::libraryChanged()
    {
        reloadPresets();
        if (const auto* e = effect())
            syncPresetSelection (*e);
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
        powerToggle->setState (! bypassed);

        slotABtn.setToggleState (activeAbSlot == 0, juce::dontSendNotification);
        slotBBtn.setToggleState (activeAbSlot == 1, juce::dontSendNotification);
        copyABBtn.setButtonText (activeAbSlot == 0 ? "A>B" : "B>A");

        auto setIdle = [e] (HardwareKnob& k, const char* id, float def)
        {
            if (! k.isDragging())
                k.setValue (static_cast<double> (readParamValue (*e, id, def)), false);
        };

        setIdle (*inputKnob,   "input_db",       18.0f);
        setIdle (*outputKnob,  "output_db",       0.0f);
        setIdle (*ratioKnob,   "ratio",           1.0f);
        setIdle (*attackKnob,  "attack_ms",       0.6f);
        setIdle (*releaseKnob, "release_ms",    160.0f);
        setIdle (*mixKnob,     "mix_pct",         1.0f);
        setIdle (*hpfKnob,     "sc_hpf_hz",      20.0f);
        setIdle (*midFreqKnob, "sc_mid_freq_hz", 2500.0f);
        setIdle (*midGainKnob, "sc_mid_gain_db",  0.0f);
        setIdle (*hfKnob,      "sc_hf_db",        0.0f);

        interstageIn = readParamValue (*e, "interstage", 1.0f) >= 0.5f;
        extScOn      = readParamValue (*e, "ext_sc",     0.0f) >= 0.5f;
        oversample4x = readParamValue (*e, "oversample_4x", 0.0f) >= 0.5f;

        interstageToggle->setState (interstageIn);
        extScToggle->setState (extScOn);
        oversampleBadge->setOversample (oversample4x);
        oversampleBadge->setTooltip (oversample4x
            ? "4x Oversampling: ON (16 samples APDC) - click MR OSS logo to switch to 1x"
            : "4x Oversampling: OFF (0 samples latency) - click MR OSS logo to enable 4x polyphase oversampling");

        // External sidechain source dropdown with routing cycle check (canRoute)
        sidechainChannel = e->sidechain;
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
            const auto chName = juce::String::fromUTF8 (mixer[static_cast<size_t> (c)].name.c_str());
            const auto label = juce::String ("Ch ") + juce::String (c)
                             + (chName.isNotEmpty() ? (juce::String (" ") + chName) : juce::String());
            keyBox.addItem (label, c + 1);
            keyBox.setItemEnabled (c + 1, selfCh > 0 && test.canRoute (c, selfCh));
            if (c == sidechainChannel)
                sidechainName = label;
        }
        keyBox.setSelectedId (sidechainChannel > 0 ? (sidechainChannel + 1) : 1, juce::dontSendNotification);

        syncPresetSelection (*e);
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

            followKnob (*inputKnob,   "input_db");
            followKnob (*outputKnob,  "output_db");
            followKnob (*ratioKnob,   "ratio");
            followKnob (*attackKnob,  "attack_ms");
            followKnob (*releaseKnob, "release_ms");
            followKnob (*mixKnob,     "mix_pct");
            followKnob (*hpfKnob,     "sc_hpf_hz");
            followKnob (*midFreqKnob, "sc_mid_freq_hz");
            followKnob (*midGainKnob, "sc_mid_gain_db");
            followKnob (*hfKnob,      "sc_hf_db");

            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "interstage"))
            {
                const bool on = (*v >= 0.5f);
                if (on != interstageIn)
                {
                    interstageIn = on;
                    interstageToggle->setState (on);
                    needsRepaint = true;
                }
            }

            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "ext_sc"))
            {
                const bool on = (*v >= 0.5f);
                if (on != extScOn)
                {
                    extScOn = on;
                    extScToggle->setState (on);
                    needsRepaint = true;
                }
            }

            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "oversample_4x"))
            {
                const bool on = (*v >= 0.5f);
                if (on != oversample4x)
                {
                    oversample4x = on;
                    oversampleBadge->setOversample (on);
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
                    powerToggle->setState (! bypassed);
                    needsRepaint = true;
                }
            }
        }

        // Poll 30 Hz lock-free telemetry from DSP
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
            // Fast needle swing into GR, smooth damped mechanical return to 0 dB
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
    // Scale Context Menu & Mouse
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

    void MrOssView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    // =========================================================================================
    // Value Formatting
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
            const juce::String sign = (val > 0.05) ? "+" : "";
            const juce::String dbStr = (std::fabs (val) < 0.05) ? juce::String ("0.0 dB") : (sign + juce::String (val, 1) + " dB");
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
            if (! verbose && pct == 0)
                return "DRY";
            if (! verbose && pct == 100)
                return "WET";
            return juce::String (pct) + "%";
        }
        if (id == "sc_hpf_hz")
            return val <= 20.5 ? juce::String ("OFF") : (juce::String (juce::roundToInt (val)) + " Hz");
        if (id == "sc_mid_freq_hz")
            return val >= 1000.0 ? (juce::String (val / 1000.0, val >= 9950.0 ? 1 : 2) + " kHz")
                                 : (juce::String (juce::roundToInt (val)) + " Hz");
        if (id == "sc_mid_gain_db")
        {
            if (std::fabs (val) < 0.05)
                return "0.0 dB";
            return juce::String (val > 0.0 ? "+" : "") + juce::String (val, 1) + " dB";
        }
        if (id == "sc_hf_db")
            return val >= -0.05 ? juce::String ("FLAT") : (juce::String (val, 1) + " dB");
        return juce::String (val, 2);
    }

    // =========================================================================================
    // Layout (840 x 430 logical grid, >= 48x48 faceplate touch hitboxes, ZERO overlap)
    // =========================================================================================
    void MrOssView::resized()
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        // Slim dark top bezel bar (y: 0..34)
        prevPresetBtn.setBounds   (scaledRect (ox, oy, s,   8.0f, 4.0f,  24.0f, 26.0f));
        presetMenuBtn->setBounds  (scaledRect (ox, oy, s,  34.0f, 4.0f, 200.0f, 26.0f));
        nextPresetBtn.setBounds   (scaledRect (ox, oy, s, 236.0f, 4.0f,  24.0f, 26.0f));
        savePresetBtn.setBounds   (scaledRect (ox, oy, s, 266.0f, 4.0f,  42.0f, 26.0f));
        initPresetBtn.setBounds   (scaledRect (ox, oy, s, 311.0f, 4.0f,  36.0f, 26.0f));
        deletePresetBtn.setBounds (scaledRect (ox, oy, s, 350.0f, 4.0f,  34.0f, 26.0f));

        slotABtn.setBounds        (scaledRect (ox, oy, s, 398.0f, 4.0f,  26.0f, 26.0f));
        slotBBtn.setBounds        (scaledRect (ox, oy, s, 426.0f, 4.0f,  26.0f, 26.0f));
        copyABBtn.setBounds       (scaledRect (ox, oy, s, 455.0f, 4.0f,  40.0f, 26.0f));

        keyBox.setBounds          (scaledRect (ox, oy, s, 534.0f, 4.0f, 162.0f, 26.0f));

        sizeMenuBtn.setButtonText (juce::String ("Size ") + juce::String (juce::roundToInt (s * 100.0f)) + "%");
        sizeMenuBtn.setBounds     (scaledRect (ox, oy, s, 748.0f, 4.0f,  84.0f, 26.0f));

        // Top Row Faceplate Controls (all hitboxes >= 48x48 at 100%, zero overlap)
        interstageToggle->setBounds (centredBox (ox, oy, s,  68.0f, 148.0f, 48.0f, 48.0f));
        inputKnob->setBounds        (centredBox (ox, oy, s, 164.0f, 148.0f, 90.0f, 90.0f));
        ratioKnob->setBounds        (centredBox (ox, oy, s, 272.0f, 148.0f, 54.0f, 54.0f));
        // Center VU Meter spans x: 320..508, y: 62..200
        attackKnob->setBounds       (centredBox (ox, oy, s, 560.0f, 148.0f, 54.0f, 54.0f));
        outputKnob->setBounds       (centredBox (ox, oy, s, 666.0f, 148.0f, 90.0f, 90.0f));
        releaseKnob->setBounds      (centredBox (ox, oy, s, 766.0f, 114.0f, 54.0f, 54.0f));
        powerToggle->setBounds      (centredBox (ox, oy, s, 766.0f, 212.0f, 48.0f, 48.0f));

        // Bottom Row Faceplate Controls: Detector Strip (x: 40..462), 4x OS Badge, Mix, Ext-SC
        hpfKnob->setBounds          (centredBox (ox, oy, s,  88.0f, 336.0f, 54.0f, 54.0f));
        midFreqKnob->setBounds      (centredBox (ox, oy, s, 182.0f, 336.0f, 54.0f, 54.0f));
        // Centered DETECTOR silkscreen sits in gap x: 209..293
        midGainKnob->setBounds      (centredBox (ox, oy, s, 320.0f, 336.0f, 54.0f, 54.0f));
        hfKnob->setBounds           (centredBox (ox, oy, s, 414.0f, 336.0f, 54.0f, 54.0f));

        oversampleBadge->setBounds  (scaledRect (ox, oy, s, 478.0f, 296.0f, 150.0f, 82.0f));
        mixKnob->setBounds          (centredBox (ox, oy, s, 680.0f, 336.0f, 54.0f, 54.0f));
        extScToggle->setBounds      (centredBox (ox, oy, s, 766.0f, 336.0f, 48.0f, 48.0f));

        if (resizeHandle != nullptr)
        {
            const int grip = std::max (16, juce::roundToInt (18.0f * s));
            resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
        }
    }

    // =========================================================================================
    // Pure Vector Painting
    // =========================================================================================
    void MrOssView::paintTopBezel (juce::Graphics& g, float ox, float oy, float s) const
    {
        const auto bar = scaledRectF (ox, oy, s, 0.0f, 0.0f, static_cast<float> (baseWidth), 34.0f);
        g.setColour (kBezelBg);
        g.fillRect (bar);
        g.setColour (kBezelLine);
        g.drawHorizontalLine (juce::roundToInt (bar.getBottom() - 1.0f), bar.getX(), bar.getRight());

        // Subtle section dividers
        g.setColour (kBezelLine.brighter (0.15f));
        for (const float divX : { 391.0f, 502.0f, 703.0f })
            g.drawVerticalLine (juce::roundToInt (ox + divX * s), oy + 6.0f * s, oy + 28.0f * s);

        // "SC:" label before sidechain dropdown
        g.setColour (kSilkDim);
        g.setFont (font (std::max (8.0f, 10.0f * s), Weight::semibold));
        g.drawText ("SC:", scaledRect (ox, oy, s, 507.0f, 5.0f, 25.0f, 24.0f), juce::Justification::centredRight, false);

        // Compact 1X / 4X indicator pill next to Size button
        const auto osPill = scaledRectF (ox, oy, s, 708.0f, 7.0f, 35.0f, 20.0f);
        g.setColour (oversample4x ? kCrimsonOs.withAlpha (0.20f) : tPanel());
        g.fillRoundedRectangle (osPill, 3.0f * s);
        g.setColour (oversample4x ? kCrimsonOs : tCtrlHov());
        g.drawRoundedRectangle (osPill, 3.0f * s, std::max (0.8f, 1.0f * s));
        g.setColour (oversample4x ? kCrimsonOs.brighter (0.15f) : kSilkDim);
        g.setFont (monoFont (std::max (7.5f, 9.0f * s)));
        g.drawText (oversample4x ? "4x" : "1x", osPill.toNearestInt(), juce::Justification::centred, false);
    }

    void MrOssView::paintRackScrew (juce::Graphics& g, float cx, float cy, float r) const
    {
        // Cast shadow
        g.setColour (tShadow().withAlpha (0.48f));
        g.fillEllipse (cx - r, cy - r + r * 0.16f, r * 2.0f, r * 2.0f);

        // Darkened brushed steel screw head
        juce::ColourGradient headGrad (tCtrlDown(), cx - r * 0.65f, cy - r * 0.70f,
                                       tPanel(), cx + r * 0.65f, cy + r * 0.70f, false);
        g.setGradientFill (headGrad);
        g.fillEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f);

        g.setColour (colour::meterTrack);
        g.drawEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f, std::max (0.8f, r * 0.14f));

        // Slotted screw groove
        g.setColour (colour::meterTrack);
        g.drawLine (cx - r * 0.62f, cy - r * 0.24f, cx + r * 0.62f, cy + r * 0.24f, std::max (1.1f, r * 0.22f));
        g.setColour (tSheen().withAlpha (0.14f));
        g.drawLine (cx - r * 0.58f, cy - r * 0.10f, cx + r * 0.58f, cy + r * 0.36f, std::max (0.6f, r * 0.10f));
    }

    void MrOssView::paintChassis (juce::Graphics& g, float ox, float oy, float s) const
    {
        const auto plate = scaledRectF (ox, oy, s, 0.0f, 34.0f, static_cast<float> (baseWidth), static_cast<float> (baseHeight - 34));

        // Matte dark charcoal-olive metallic gradient (#4A4740 -> #34322D)
        juce::ColourGradient plateGrad (kChassisTop, plate.getX(), plate.getY(),
                                        kChassisBottom, plate.getX(), plate.getBottom(), false);
        plateGrad.addColour (0.45, kChassisMid);
        g.setGradientFill (plateGrad);
        g.fillRect (plate);

        // Subtle deterministic brushed metallic micro-grain (pure vector hairlines)
        {
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (plate.toNearestInt());
            constexpr int kLines = 78;
            for (int i = 0; i < kLines; ++i)
            {
                const float frac = (static_cast<float> (i) + 0.5f) / static_cast<float> (kLines);
                const float y = plate.getY() + frac * plate.getHeight();
                const float h = std::sin (static_cast<float> (i) * 19.371f) * 43758.5453f;
                const float n = h - std::floor (h);
                const float a = 0.012f + 0.020f * n;
                g.setColour ((i & 1) == 0 ? tSheen().withAlpha (a)
                                          : tShadow().withAlpha (a * 1.25f));
                g.drawLine (plate.getX(), y, plate.getRight(), y, std::max (0.65f, 0.85f * s));
            }
        }

        // Hairline chassis bevel framing
        g.setColour (tSheen().withAlpha (0.14f));
        g.drawHorizontalLine (juce::roundToInt (plate.getY()), plate.getX(), plate.getRight());
        g.setColour (tShadow().withAlpha (0.50f));
        g.drawHorizontalLine (juce::roundToInt (plate.getBottom() - 1.0f), plate.getX(), plate.getRight());
        g.drawVerticalLine (juce::roundToInt (plate.getX()), plate.getY(), plate.getBottom());
        g.drawVerticalLine (juce::roundToInt (plate.getRight() - 1.0f), plate.getY(), plate.getBottom());

        // Subtle inner faceplate perimeter hairline
        const auto innerBorder = scaledRectF (ox, oy, s, 32.0f, 44.0f, 776.0f, 372.0f);
        g.setColour (kSilkText.withAlpha (0.12f));
        g.drawRoundedRectangle (innerBorder, 3.0f * s, std::max (0.8f, 1.0f * s));

        // 4 subtle rack mounting screws at corners (bottom-right clears resize grip cleanly)
        const float screwR = 6.5f * s;
        paintRackScrew (g, ox + 16.0f * s,  oy + 54.0f * s,  screwR);
        paintRackScrew (g, ox + 824.0f * s, oy + 54.0f * s,  screwR);
        paintRackScrew (g, ox + 16.0f * s,  oy + 398.0f * s, screwR);
        paintRackScrew (g, ox + 824.0f * s, oy + 398.0f * s, screwR);

        // Framed silkscreen Detector Strip section (lower left, x: 40..462, y: 266..404)
        const auto detFrame = scaledRectF (ox, oy, s, 40.0f, 266.0f, 422.0f, 138.0f);
        g.setColour (kStripFill);
        g.fillRoundedRectangle (detFrame, 4.0f * s);
        g.setColour (kSilkText.withAlpha (bypassed ? 0.25f : 0.45f));
        g.drawRoundedRectangle (detFrame, 4.0f * s, std::max (0.9f, 1.15f * s));
    }

    void MrOssView::paintAnalogVuMeter (juce::Graphics& g, juce::Rectangle<float> bezel, float s) const
    {
        const bool lit = ! bypassed;
        const float corner = 7.0f * s;

        // Cast drop shadow under recessed VU bezel
        g.setColour (tShadow().withAlpha (0.55f));
        g.fillRoundedRectangle (bezel.translated (0.0f, 3.0f * s).expanded (1.0f * s), corner + 1.0f * s);

        // Dark recessed bakelite housing
        juce::ColourGradient houseGrad (tRaised(), bezel.getX(), bezel.getY(),
                                        tDeep(), bezel.getX(), bezel.getBottom(), false);
        houseGrad.addColour (0.45, colour::meterTrack);
        g.setGradientFill (houseGrad);
        g.fillRoundedRectangle (bezel, corner);

        g.setColour (tSheen().withAlpha (0.16f));
        g.drawRoundedRectangle (bezel.reduced (0.5f), corner, std::max (0.9f, 1.1f * s));

        // Illuminated dial window inside bezel
        const auto glass = juce::Rectangle<float> (bezel.getX() + 9.0f * s, bezel.getY() + 9.0f * s,
                                                   bezel.getWidth() - 18.0f * s, bezel.getHeight() - 32.0f * s);
        const float glassCorner = 5.0f * s;

        juce::Path winPath;
        winPath.addRoundedRectangle (glass, glassCorner);

        {
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (winPath);

            // Warm vintage incandescent cream/amber radial backlight
            const auto lampCtr = juce::Point<float> (glass.getCentreX(), glass.getBottom() + 4.0f * s);
            juce::ColourGradient lampGrad (lit ? kVuCreamCenter : kVuDimCenter, lampCtr.x, lampCtr.y,
                                           lit ? kVuCreamEdge   : kVuDimEdge,   glass.getX(), glass.getY(), true);
            g.setGradientFill (lampGrad);
            g.fillRect (glass);

            // Inner top shadow vignette
            juce::ColourGradient topShade (tShadow().withAlpha (0.28f), glass.getCentreX(), glass.getY(),
                                           tClear(), glass.getCentreX(), glass.getY() + glass.getHeight() * 0.30f, false);
            g.setGradientFill (topShade);
            g.fillRect (glass);

            // Moving-coil arc geometry (inset so -20 and +3 labels have >= 4 px margin inside glass at 50%-200%)
            const auto pivot = juce::Point<float> (glass.getCentreX(), glass.getBottom() + glass.getHeight() * 0.44f);
            const float arcR = glass.getHeight() * 1.07f;

            // Scale angles: -20 dB (left) -> 0 dB (right of center) -> +3 dB red zone (right)
            constexpr float angMin   = -0.60f;
            constexpr float angZero  =  0.36f;
            constexpr float angPlus3 =  0.60f;

            auto dbToAngle = [&] (float db) noexcept -> float
            {
                return angMin + grDbToVuNorm (db) * (angZero - angMin);
            };

            const auto inkBlack = kVuInk.withAlpha (lit ? 0.90f : 0.56f);
            const auto inkRed   = kVuCrimson.withAlpha (lit ? 0.94f : 0.48f);

            // Black scale arc (-20 to 0)
            juce::Path blackArc;
            blackArc.addCentredArc (pivot.x, pivot.y, arcR, arcR, 0.0f, angMin, angZero, true);
            g.setColour (inkBlack);
            g.strokePath (blackArc, juce::PathStrokeType (std::max (0.95f, 1.3f * s)));

            // Red zone arc (0 to +3)
            juce::Path redArc;
            redArc.addCentredArc (pivot.x, pivot.y, arcR, arcR, 0.0f, angZero, angPlus3, true);
            g.setColour (inkRed);
            g.strokePath (redArc, juce::PathStrokeType (std::max (1.6f, 2.5f * s)));

            // Subtle secondary fine scale arc beneath main arc
            juce::Path subArc;
            subArc.addCentredArc (pivot.x, pivot.y, arcR - 5.5f * s, arcR - 5.5f * s, 0.0f, angMin, angPlus3, true);
            g.setColour (inkBlack.withAlpha (0.30f));
            g.strokePath (subArc, juce::PathStrokeType (std::max (0.6f, 0.75f * s)));

            // Major GR ticks & numerals (-20..0)
            struct Tick { float db; const char* text; };
            constexpr std::array<Tick, 8> ticks {{
                { -20.0f, "-20" }, { -10.0f, "-10" }, { -7.0f, "-7" }, { -5.0f, "-5" },
                {  -3.0f,  "-3" }, {  -2.0f,  "-2" }, { -1.0f, "-1" }, {  0.0f,  "0" }
            }};

            g.setFont (monoFont (std::max (5.8f, 7.2f * s)));
            for (const auto& tk : ticks)
            {
                const float a = dbToAngle (tk.db);
                const auto p1 = pivot.getPointOnCircumference (arcR - 3.5f * s, a);
                const auto p2 = pivot.getPointOnCircumference (arcR + 4.2f * s, a);
                g.setColour (inkBlack);
                g.drawLine ({ p1, p2 }, std::max (0.85f, (tk.db == 0.0f ? 1.4f : 1.05f) * s));

                if (s >= 0.60f)
                {
                    const auto lblPt = pivot.getPointOnCircumference (arcR + 10.5f * s, a);
                    g.drawFittedText (tk.text,
                                      juce::Rectangle<float> (22.0f * s, 10.0f * s).withCentre (lblPt).toNearestInt(),
                                      juce::Justification::centred, 1);
                }
            }

            // Red zone +1, +2, +3 marks and "+3" numeral
            for (int r = 1; r <= 3; ++r)
            {
                const float a = angZero + (static_cast<float> (r) / 3.0f) * (angPlus3 - angZero);
                const auto p1 = pivot.getPointOnCircumference (arcR - 2.8f * s, a);
                const auto p2 = pivot.getPointOnCircumference (arcR + 4.2f * s, a);
                g.setColour (inkRed);
                g.drawLine ({ p1, p2 }, std::max (0.85f, (r == 3 ? 1.3f : 1.0f) * s));
                if (r == 3 && s >= 0.65f)
                {
                    const auto lblPt = pivot.getPointOnCircumference (arcR + 10.5f * s, a);
                    g.drawFittedText ("+3",
                                      juce::Rectangle<float> (18.0f * s, 10.0f * s).withCentre (lblPt).toNearestInt(),
                                      juce::Justification::centred, 1);
                }
            }

            // Centered crimson "MR OSS" text on meter face
            g.setColour (inkRed);
            g.setFont (font (std::max (8.0f, 11.5f * s), Weight::semibold));
            g.drawText ("MR OSS",
                        juce::Rectangle<float> (glass.getCentreX() - 42.0f * s, glass.getY() + glass.getHeight() * 0.44f,
                                                84.0f * s, 16.0f * s).toNearestInt(),
                        juce::Justification::centred, false);

            // Small "GR" designation under crimson title
            g.setColour (inkBlack.withAlpha (0.65f));
            g.setFont (monoFont (std::max (6.0f, 7.6f * s)));
            g.drawText ("GR",
                        juce::Rectangle<float> (glass.getCentreX() - 20.0f * s, glass.getY() + glass.getHeight() * 0.62f,
                                                40.0f * s, 12.0f * s).toNearestInt(),
                        juce::Justification::centred, false);

            // Moving needle + subtle needle shadow
            const float needleAng = dbToAngle (lit ? meterGrDb : 0.0f);
            const auto nBase = pivot.getPointOnCircumference (arcR * 0.28f, needleAng);
            const auto nTip  = pivot.getPointOnCircumference (arcR + 3.5f * s, needleAng);

            g.setColour (tShadow().withAlpha (0.22f));
            g.drawLine (nBase.x + 1.5f * s, nBase.y + 1.4f * s, nTip.x + 1.5f * s, nTip.y + 1.4f * s, std::max (1.2f, 1.7f * s));
            g.setColour (lit ? colour::meterTrack : tCtrl());
            g.drawLine ({ nBase, nTip }, std::max (1.15f, 1.55f * s));

            // Semi-circular dark pivot hub at bottom center
            const float hubR = 13.0f * s;
            g.setColour (colour::meterTrack);
            g.fillEllipse (glass.getCentreX() - hubR, glass.getBottom() - hubR * 0.52f, hubR * 2.0f, hubR * 1.4f);

            // Curved subtle glass highlight glare
            juce::Path glare;
            glare.startNewSubPath (glass.getX(), glass.getY());
            glare.lineTo (glass.getRight(), glass.getY());
            glare.lineTo (glass.getRight(), glass.getY() + glass.getHeight() * 0.22f);
            glare.quadraticTo (glass.getCentreX(), glass.getY() + glass.getHeight() * 0.38f,
                               glass.getX(), glass.getY() + glass.getHeight() * 0.30f);
            glare.closeSubPath();
            juce::ColourGradient glareGrad (tSheen().withAlpha (0.18f), glass.getX(), glass.getY(),
                                            tClear(), glass.getCentreX(), glass.getY() + glass.getHeight() * 0.38f, false);
            g.setGradientFill (glareGrad);
            g.fillPath (glare);
        }

        // Recessed inner glass rim
        g.setColour (tDeep());
        g.drawRoundedRectangle (glass, glassCorner, std::max (1.0f, 1.35f * s));

        // Lower bakelite meter bezel detail: center zero-adjust screw
        const float screwCx = bezel.getCentreX();
        const float screwCy = (glass.getBottom() + bezel.getBottom()) * 0.52f;
        const float screwR = 6.2f * s;
        g.setColour (tDeep());
        g.fillEllipse (screwCx - screwR, screwCy - screwR, screwR * 2.0f, screwR * 2.0f);
        g.setColour (tRaised());
        g.drawEllipse (screwCx - screwR, screwCy - screwR, screwR * 2.0f, screwR * 2.0f, std::max (0.8f, 0.95f * s));
        g.setColour (colour::meterTrack);
        g.fillEllipse (screwCx - screwR * 0.65f, screwCy - screwR * 0.65f, screwR * 1.3f, screwR * 1.3f);
        g.setColour (tDeep());
        g.drawLine (screwCx - screwR * 0.45f, screwCy - screwR * 0.22f,
                    screwCx + screwR * 0.45f, screwCy + screwR * 0.22f, std::max (0.9f, 1.2f * s));

        // Crisp live mono GR readout directly beneath VU bezel
        juce::String grTxt;
        if (bypassed)
            grTxt = "BYPASSED";
        else
        {
            grTxt = (std::fabs (meterGrDb) < 0.05f ? juce::String ("0.0 dB GR")
                                                   : (juce::String (meterGrDb, 1) + " dB GR"));
            if (meterHfDb < -0.15f)
                grTxt += " | HF " + juce::String (meterHfDb, 1) + " dB";
        }
        g.setColour (bypassed ? kSilkDim.withAlpha (0.65f) : kReadoutInk);
        g.setFont (monoFont (std::max (7.2f, 9.2f * s)));
        g.drawFittedText (grTxt,
                          juce::Rectangle<int> (juce::roundToInt (bezel.getX() - 10.0f * s),
                                                juce::roundToInt (bezel.getBottom() + 4.0f * s),
                                                juce::roundToInt (bezel.getWidth() + 20.0f * s),
                                                juce::roundToInt (15.0f * s)),
                          juce::Justification::centred, 1);
    }

    void MrOssView::paintFaceplateMarkings (juce::Graphics& g, float ox, float oy, float s) const
    {
        const float dimAlpha = bypassed ? 0.56f : 1.0f;
        const auto silk = kSilkText.withAlpha (0.94f * dimAlpha);
        const auto silkSoft = kSilkDim.withAlpha (0.84f * dimAlpha);
        const auto valCol = kReadoutInk.withAlpha (0.95f * dimAlpha);

        // Helper for radial tick marks around small knobs
        auto drawSmallTicks = [&] (float cx, float cy, int count, bool emphasizeCenter)
        {
            const juce::Point<float> ctr { ox + cx * s, oy + cy * s };
            for (int i = 0; i < count; ++i)
            {
                const float frac = static_cast<float> (i) / static_cast<float> (count - 1);
                const float ang = kRotaryStart + frac * (kRotaryEnd - kRotaryStart);
                const bool isEnd = (i == 0 || i == count - 1);
                const bool isMid = emphasizeCenter && (i == count / 2);
                const float innerR = 25.0f * s;
                const float len = (isEnd || isMid) ? 4.4f * s : 2.8f * s;
                const auto p1 = ctr.getPointOnCircumference (innerR, ang);
                const auto p2 = ctr.getPointOnCircumference (innerR + len, ang);
                g.setColour ((isMid ? silk : silkSoft).withAlpha ((isMid || isEnd ? 0.90f : 0.55f) * dimAlpha));
                g.drawLine ({ p1, p2 }, std::max (0.8f, (isMid ? 1.5f : 1.0f) * s));
            }
        };

        // Helper for 0-100 perimeter scale around large INPUT / OUTPUT bakelite knobs
        auto drawLarge0To100Scale = [&] (float cx, float cy)
        {
            const juce::Point<float> ctr { ox + cx * s, oy + cy * s };
            g.setFont (monoFont (std::max (5.8f, 7.6f * s)));
            for (int step = 0; step <= 20; ++step)
            {
                const float frac = static_cast<float> (step) / 20.0f;
                const float ang = kRotaryStart + frac * (kRotaryEnd - kRotaryStart);
                const bool major = (step % 2 == 0);
                const float r1 = 41.5f * s;
                const float r2 = (major ? 46.2f : 44.2f) * s;
                const auto p1 = ctr.getPointOnCircumference (r1, ang);
                const auto p2 = ctr.getPointOnCircumference (r2, ang);
                g.setColour ((major ? silk : silkSoft).withAlpha ((major ? 0.88f : 0.45f) * dimAlpha));
                g.drawLine ({ p1, p2 }, std::max (0.75f, (major ? 1.15f : 0.85f) * s));

                if (major && s >= 0.65f)
                {
                    const int dialNum = step * 5; // 0, 10, 20 .. 100
                    const auto np = ctr.getPointOnCircumference (52.5f * s, ang);
                    g.setColour (silkSoft);
                    g.drawFittedText (juce::String (dialNum),
                                      juce::Rectangle<float> (20.0f * s, 10.0f * s).withCentre (np).toNearestInt(),
                                      juce::Justification::centred, 1);
                }
            }
        };

        // --- TOP ROW LABELS & SCALES ---
        // INTERSTAGE (x=68, y=148)
        g.setColour (silk);
        g.setFont (font (std::max (7.5f, 9.6f * s), Weight::semibold));
        g.drawFittedText ("INTERSTAGE", scaledRect (ox, oy, s, 32.0f, 94.0f, 72.0f, 14.0f), juce::Justification::centred, 1);
        g.setFont (monoFont (std::max (6.5f, 8.2f * s)));
        g.setColour (interstageIn ? silkSoft.withAlpha (0.55f * dimAlpha) : silk);
        g.drawText ("OUT", scaledRect (ox, oy, s, 34.0f, 110.0f, 28.0f, 12.0f), juce::Justification::centredRight, false);
        g.setColour (interstageIn ? kAmberLit.withAlpha (dimAlpha) : silkSoft.withAlpha (0.55f * dimAlpha));
        g.drawText ("IN", scaledRect (ox, oy, s, 74.0f, 110.0f, 24.0f, 12.0f), juce::Justification::centredLeft, false);

        // INPUT (x=164, y=148)
        g.setColour (silk);
        g.setFont (font (std::max (8.0f, 11.2f * s), Weight::semibold));
        g.drawFittedText ("INPUT", scaledRect (ox, oy, s, 118.0f, 64.0f, 92.0f, 15.0f), juce::Justification::centred, 1);
        drawLarge0To100Scale (164.0f, 148.0f);
        g.setColour (valCol);
        g.setFont (monoFont (std::max (7.0f, 9.0f * s)));
        g.drawFittedText (formatParamValue ("input_db", inputKnob->getValue(), false),
                          scaledRect (ox, oy, s, 114.0f, 208.0f, 100.0f, 15.0f), juce::Justification::centred, 1);

        // RATIO (x=272, y=148) - 4 stepped dots & numerals (2, 4, 8, 12)
        g.setColour (silk);
        g.setFont (font (std::max (7.8f, 10.2f * s), Weight::semibold));
        g.drawFittedText ("RATIO", scaledRect (ox, oy, s, 236.0f, 90.0f, 72.0f, 14.0f), juce::Justification::centred, 1);
        {
            const juce::Point<float> ctr { ox + 272.0f * s, oy + 148.0f * s };
            const int curStep = std::clamp (juce::roundToInt (ratioKnob->getValue()), 0, 3);
            constexpr std::array<const char*, 4> stepNums { "2", "4", "8", "12" };
            g.setFont (monoFont (std::max (6.8f, 8.8f * s)));
            for (int i = 0; i < 4; ++i)
            {
                const float frac = static_cast<float> (i) / 3.0f;
                const float ang = kRatioStart + frac * (kRatioEnd - kRatioStart);
                const bool active = (i == curStep);
                const auto dotPt = ctr.getPointOnCircumference (25.5f * s, ang);
                const float dotR = (active ? 2.1f : 1.5f) * s;
                g.setColour (active ? kAmberLit.withAlpha (dimAlpha) : silkSoft);
                g.fillEllipse (dotPt.x - dotR, dotPt.y - dotR, dotR * 2.0f, dotR * 2.0f);

                const auto lblPt = ctr.getPointOnCircumference (34.0f * s, ang);
                g.setColour (active ? kReadoutInk.withAlpha (dimAlpha) : silk);
                g.drawFittedText (stepNums[static_cast<size_t> (i)],
                                  juce::Rectangle<float> (18.0f * s, 11.0f * s).withCentre (lblPt).toNearestInt(),
                                  juce::Justification::centred, 1);
            }
        }
        g.setColour (valCol);
        g.setFont (monoFont (std::max (7.0f, 8.8f * s)));
        g.drawFittedText (formatParamValue ("ratio", ratioKnob->getValue(), false),
                          scaledRect (ox, oy, s, 240.0f, 184.0f, 64.0f, 14.0f), juce::Justification::centred, 1);

        // ATTACK (x=560, y=148) - 10..100, FAST left / SLOW right
        g.setColour (silk);
        g.setFont (font (std::max (7.8f, 10.2f * s), Weight::semibold));
        g.drawFittedText ("ATTACK", scaledRect (ox, oy, s, 524.0f, 90.0f, 72.0f, 14.0f), juce::Justification::centred, 1);
        drawSmallTicks (560.0f, 148.0f, 10, false);
        if (s >= 0.65f)
        {
            g.setColour (silkSoft);
            g.setFont (monoFont (std::max (6.2f, 7.6f * s)));
            g.drawText ("FAST", scaledRect (ox, oy, s, 514.0f, 171.0f, 30.0f, 11.0f), juce::Justification::centredRight, false);
            g.drawText ("SLOW", scaledRect (ox, oy, s, 576.0f, 171.0f, 30.0f, 11.0f), juce::Justification::centredLeft, false);
            g.drawText ("10-100", scaledRect (ox, oy, s, 536.0f, 105.0f, 48.0f, 10.0f), juce::Justification::centred, false);
        }
        g.setColour (valCol);
        g.setFont (monoFont (std::max (7.0f, 8.8f * s)));
        g.drawFittedText (formatParamValue ("attack_ms", attackKnob->getValue(), false),
                          scaledRect (ox, oy, s, 526.0f, 184.0f, 68.0f, 14.0f), juce::Justification::centred, 1);

        // OUTPUT (x=666, y=148)
        g.setColour (silk);
        g.setFont (font (std::max (8.0f, 11.2f * s), Weight::semibold));
        g.drawFittedText ("OUTPUT", scaledRect (ox, oy, s, 620.0f, 64.0f, 92.0f, 15.0f), juce::Justification::centred, 1);
        drawLarge0To100Scale (666.0f, 148.0f);
        g.setColour (valCol);
        g.setFont (monoFont (std::max (7.0f, 9.0f * s)));
        g.drawFittedText (formatParamValue ("output_db", outputKnob->getValue(), false),
                          scaledRect (ox, oy, s, 616.0f, 208.0f, 100.0f, 15.0f), juce::Justification::centred, 1);

        // RELEASE (x=766, y=114) - 10..100, FAST left / SLOW right
        g.setColour (silk);
        g.setFont (font (std::max (7.6f, 10.0f * s), Weight::semibold));
        g.drawFittedText ("RELEASE", scaledRect (ox, oy, s, 730.0f, 56.0f, 72.0f, 14.0f), juce::Justification::centred, 1);
        drawSmallTicks (766.0f, 114.0f, 10, false);
        if (s >= 0.65f)
        {
            g.setColour (silkSoft);
            g.setFont (monoFont (std::max (6.0f, 7.4f * s)));
            g.drawText ("FAST", scaledRect (ox, oy, s, 722.0f, 137.0f, 28.0f, 10.0f), juce::Justification::centredRight, false);
            g.drawText ("SLOW", scaledRect (ox, oy, s, 782.0f, 137.0f, 28.0f, 10.0f), juce::Justification::centredLeft, false);
            g.drawText ("10-100", scaledRect (ox, oy, s, 742.0f, 71.0f, 48.0f, 10.0f), juce::Justification::centred, false);
        }
        g.setColour (valCol);
        g.setFont (monoFont (std::max (7.0f, 8.8f * s)));
        g.drawFittedText (formatParamValue ("release_ms", releaseKnob->getValue(), false),
                          scaledRect (ox, oy, s, 734.0f, 149.0f, 64.0f, 13.0f), juce::Justification::centred, 1);

        // POWER toggle label directly beneath RELEASE (x=766, y=212)
        g.setColour (kSilkText.withAlpha (0.95f));
        g.setFont (font (std::max (7.6f, 9.8f * s), Weight::semibold));
        g.drawFittedText ("POWER", scaledRect (ox, oy, s, 734.0f, 171.0f, 64.0f, 13.0f), juce::Justification::centred, 1);

        // --- BOTTOM ROW: DETECTOR STRIP (HPF, MID F., DETECTOR, MID G., HF / FLAT) ---
        g.setColour (silk);
        g.setFont (font (std::max (7.5f, 9.8f * s), Weight::semibold));
        g.drawFittedText ("HPF",       scaledRect (ox, oy, s,  54.0f, 276.0f, 68.0f, 14.0f), juce::Justification::centred, 1);
        g.drawFittedText ("MID F.",    scaledRect (ox, oy, s, 148.0f, 276.0f, 68.0f, 14.0f), juce::Justification::centred, 1);
        g.drawFittedText ("MID G.",    scaledRect (ox, oy, s, 286.0f, 276.0f, 68.0f, 14.0f), juce::Justification::centred, 1);
        g.drawFittedText ("HF / FLAT", scaledRect (ox, oy, s, 376.0f, 276.0f, 76.0f, 14.0f), juce::Justification::centred, 1);

        // Centered DETECTOR silkscreen label inside Detector Strip (between MID F. and MID G.)
        {
            const float midX = ox + 251.0f * s;
            const float midY = oy + 336.0f * s;
            g.setColour (kSilkText.withAlpha (0.35f * dimAlpha));
            g.drawLine (midX - 28.0f * s, midY - 14.0f * s, midX + 28.0f * s, midY - 14.0f * s, std::max (0.8f, 1.0f * s));
            g.drawLine (midX - 28.0f * s, midY + 14.0f * s, midX + 28.0f * s, midY + 14.0f * s, std::max (0.8f, 1.0f * s));

            g.setColour (silk);
            g.setFont (font (std::max (7.8f, 10.4f * s), Weight::semibold));
            g.drawFittedText ("DETECTOR", scaledRect (ox, oy, s, 212.0f, 327.0f, 78.0f, 18.0f), juce::Justification::centred, 1);

            g.setColour (silkSoft.withAlpha (0.72f * dimAlpha));
            g.setFont (monoFont (std::max (6.2f, 7.6f * s)));
            g.drawFittedText ("SIDECHAIN", scaledRect (ox, oy, s, 214.0f, 354.0f, 74.0f, 12.0f), juce::Justification::centred, 1);
        }

        drawSmallTicks ( 88.0f, 336.0f, 11, false);
        drawSmallTicks (182.0f, 336.0f, 11, false);
        drawSmallTicks (320.0f, 336.0f, 13, true);   // Center detent at 0 dB
        drawSmallTicks (414.0f, 336.0f, 11, false);

        if (s >= 0.65f)
        {
            g.setColour (silkSoft);
            g.setFont (monoFont (std::max (6.2f, 7.6f * s)));
            // HPF: 20 .. 500
            g.drawText ("20",   scaledRect (ox, oy, s,  44.0f, 360.0f, 24.0f, 11.0f), juce::Justification::centredRight, false);
            g.drawText ("500",  scaledRect (ox, oy, s, 108.0f, 360.0f, 26.0f, 11.0f), juce::Justification::centredLeft, false);
            // MID F.: 500 .. 10k
            g.drawText ("500",  scaledRect (ox, oy, s, 138.0f, 360.0f, 24.0f, 11.0f), juce::Justification::centredRight, false);
            g.drawText ("10k",  scaledRect (ox, oy, s, 202.0f, 360.0f, 24.0f, 11.0f), juce::Justification::centredLeft, false);
            // MID G.: -6 .. +6
            g.drawText ("-6",   scaledRect (ox, oy, s, 276.0f, 360.0f, 24.0f, 11.0f), juce::Justification::centredRight, false);
            g.drawText ("+6",   scaledRect (ox, oy, s, 340.0f, 360.0f, 24.0f, 11.0f), juce::Justification::centredLeft, false);
            // HF / FLAT: HF .. FLAT
            g.drawText ("HF",   scaledRect (ox, oy, s, 370.0f, 360.0f, 24.0f, 11.0f), juce::Justification::centredRight, false);
            g.drawText ("FLAT", scaledRect (ox, oy, s, 432.0f, 360.0f, 28.0f, 11.0f), juce::Justification::centredLeft, false);
        }

        // Live mono readouts under the 4 Detector knobs
        g.setColour (valCol);
        g.setFont (monoFont (std::max (6.8f, 8.6f * s)));
        g.drawFittedText (formatParamValue ("sc_hpf_hz", hpfKnob->getValue(), false),
                          scaledRect (ox, oy, s,  52.0f, 376.0f, 72.0f, 14.0f), juce::Justification::centred, 1);
        g.drawFittedText (formatParamValue ("sc_mid_freq_hz", midFreqKnob->getValue(), false),
                          scaledRect (ox, oy, s, 146.0f, 376.0f, 72.0f, 14.0f), juce::Justification::centred, 1);
        g.drawFittedText (formatParamValue ("sc_mid_gain_db", midGainKnob->getValue(), false),
                          scaledRect (ox, oy, s, 284.0f, 376.0f, 72.0f, 14.0f), juce::Justification::centred, 1);
        g.drawFittedText (formatParamValue ("sc_hf_db", hfKnob->getValue(), false),
                          scaledRect (ox, oy, s, 378.0f, 376.0f, 72.0f, 14.0f), juce::Justification::centred, 1);

        // --- BOTTOM RIGHT: MIX & EXT-SC ---
        g.setColour (silk);
        g.setFont (font (std::max (7.6f, 10.0f * s), Weight::semibold));
        g.drawFittedText ("MIX",    scaledRect (ox, oy, s, 646.0f, 276.0f, 68.0f, 14.0f), juce::Justification::centred, 1);
        g.drawFittedText ("EXT-SC", scaledRect (ox, oy, s, 732.0f, 292.0f, 68.0f, 14.0f), juce::Justification::centred, 1);

        drawSmallTicks (680.0f, 336.0f, 11, false);
        if (s >= 0.65f)
        {
            g.setColour (silkSoft);
            g.setFont (monoFont (std::max (6.2f, 7.6f * s)));
            g.drawText ("DRY", scaledRect (ox, oy, s, 642.0f, 360.0f, 26.0f, 11.0f), juce::Justification::centredRight, false);
            g.drawText ("WET", scaledRect (ox, oy, s, 694.0f, 360.0f, 26.0f, 11.0f), juce::Justification::centredLeft, false);
        }
        g.setColour (valCol);
        g.setFont (monoFont (std::max (6.8f, 8.8f * s)));
        g.drawFittedText (formatParamValue ("mix_pct", mixKnob->getValue(), false),
                          scaledRect (ox, oy, s, 646.0f, 376.0f, 68.0f, 14.0f), juce::Justification::centred, 1);
    }

    void MrOssView::paintStatusLeds (juce::Graphics& g, float ox, float oy, float s) const
    {
        auto drawJewelLed = [&] (float cx, float cy, bool lit, juce::Colour glowCol)
        {
            const float x = ox + cx * s;
            const float y = oy + cy * s;
            const float r = std::max (2.6f, 4.0f * s);

            if (lit)
            {
                juce::ColourGradient halo (glowCol.withAlpha (0.45f), x, y,
                                           glowCol.withAlpha (0.0f), x + r * 3.0f, y, true);
                g.setGradientFill (halo);
                g.fillEllipse (x - r * 3.0f, y - r * 3.0f, r * 6.0f, r * 6.0f);
            }

            g.setColour (colour::meterTrack);
            g.fillEllipse (x - r - 1.1f * s, y - r - 1.1f * s, (r + 1.1f * s) * 2.0f, (r + 1.1f * s) * 2.0f);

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

            g.setColour (tSheen().withAlpha (lit ? 0.72f : 0.16f));
            g.fillEllipse (x - r * 0.45f, y - r * 0.50f, r * 0.55f, r * 0.45f);
        };

        // INTERSTAGE warm amber indicator below INTERSTAGE toggle (68, 182)
        const bool interLit = interstageIn && ! bypassed;
        drawJewelLed (68.0f, 182.0f, interLit, kAmberLit);
        g.setColour (interLit ? kAmberLit : kSilkDim.withAlpha (0.65f));
        g.setFont (monoFont (std::max (6.5f, 8.2f * s)));
        g.drawFittedText (interstageIn ? "IN" : "OUT",
                          scaledRect (ox, oy, s, 44.0f, 191.0f, 48.0f, 12.0f), juce::Justification::centred, 1);

        // POWER warm crimson-amber jewel lamp below POWER toggle (766, 245)
        drawJewelLed (766.0f, 245.0f, ! bypassed, kCrimsonOs.interpolatedWith (kAmberLit, 0.35f));
        g.setColour (bypassed ? kSilkDim.withAlpha (0.65f) : kReadoutInk);
        g.setFont (monoFont (std::max (6.5f, 8.2f * s)));
        g.drawFittedText (bypassed ? "BYP" : "ON",
                          scaledRect (ox, oy, s, 742.0f, 254.0f, 48.0f, 12.0f), juce::Justification::centred, 1);

        // EXT-SC status indicator below EXT-SC toggle (766, 369)
        const bool busRouted = (sidechainChannel > 0) || telemetry.extScActive;
        const bool extActiveNow = ! bypassed && extScOn && busRouted;
        const bool extWaitingKey = ! bypassed && extScOn && ! busRouted;
        const juce::Colour scCol = extActiveNow ? kExtTeal : kAmberLit;
        drawJewelLed (766.0f, 369.0f, extActiveNow || extWaitingKey, scCol);

        juce::String scTxt = "INT";
        juce::Colour scTxtCol = kSilkDim.withAlpha (bypassed ? 0.50f : 0.85f);
        if (extScOn)
        {
            if (busRouted)
            {
                scTxt = sidechainChannel > 0 ? (juce::String ("CH ") + juce::String (sidechainChannel)) : juce::String ("EXT");
                scTxtCol = kExtTeal.withAlpha (bypassed ? 0.55f : 1.0f);
            }
            else
            {
                scTxt = "NO KEY";
                scTxtCol = kAmberLit.withAlpha (bypassed ? 0.55f : 1.0f);
            }
        }
        g.setColour (scTxtCol);
        g.setFont (monoFont (std::max (6.5f, 8.2f * s)));
        g.drawFittedText (scTxt,
                          scaledRect (ox, oy, s, 734.0f, 378.0f, 64.0f, 13.0f), juce::Justification::centred, 1);
    }

    void MrOssView::paintOverlays (juce::Graphics& g, float ox, float oy, float s) const
    {
        // Live floating drag readout tooltip
        if (showingDragTip && activeDragValue.isNotEmpty())
        {
            const juce::String text = activeDragLabel + "  " + activeDragValue
                                    + (dragFineMode ? juce::String (" [FINE]") : juce::String());
            const auto f = monoFont (std::max (8.5f, 10.0f * s));
            const float w = std::max (108.0f * s, juce::GlyphArrangement::getStringWidth (f, text) + 20.0f * s);
            const float h = 23.0f * s;
            const float tx = juce::jlimit (8.0f, static_cast<float> (getWidth()) - w - 8.0f, activeDragAnchor.x - w * 0.5f);
            const float ty = juce::jlimit (38.0f * s, static_cast<float> (getHeight()) - h - 8.0f, activeDragAnchor.y - 54.0f * s);
            const juce::Rectangle<float> tip (tx, ty, w, h);

            g.setColour ((colour::meterTrack).withAlpha (0.94f));
            g.fillRoundedRectangle (tip, 4.0f * s);
            g.setColour (dragFineMode ? kAmberLit : kSilkText.withAlpha (0.85f));
            g.drawRoundedRectangle (tip, 4.0f * s, std::max (1.0f, 1.2f * s));
            g.setColour (kSilkText);
            g.setFont (f);
            g.drawText (text, tip.toNearestInt(), juce::Justification::centred, false);
        }

        // Non-blocking oversampling / scale toast (~1.8 s with smooth fade-out over last 10 ticks)
        if (toastTicksRemaining > 0 && toastText.isNotEmpty())
        {
            const float fade = std::clamp (static_cast<float> (toastTicksRemaining) / 10.0f, 0.0f, 1.0f);
            const auto f = font (std::max (9.0f, 11.2f * s), Weight::semibold);
            const float w = std::max (180.0f * s, juce::GlyphArrangement::getStringWidth (f, toastText) + 28.0f * s);
            const float h = 28.0f * s;
            const auto box = juce::Rectangle<float> (w, h).withCentre ({ ox + 420.0f * s, oy + 244.0f * s });

            g.setColour ((colour::meterTrack).withAlpha (0.93f).withAlpha (0.94f * fade));
            g.fillRoundedRectangle (box, 5.0f * s);
            g.setColour ((oversample4x ? kCrimsonOs : kSilkText).withAlpha (0.85f * fade));
            g.drawRoundedRectangle (box, 5.0f * s, std::max (1.0f, 1.25f * s));
            g.setColour (kSilkText.withAlpha (fade));
            g.setFont (f);
            g.drawText (toastText, box.toNearestInt(), juce::Justification::centred, false);
        }

        // Live scale badge while dragging bottom-right corner handle
        if (draggingScale)
        {
            const auto badge = scaledRectF (ox, oy, s, static_cast<float> (baseWidth) - 82.0f,
                                            static_cast<float> (baseHeight) - 32.0f, 56.0f, 20.0f);
            g.setColour (kBezelBg);
            g.fillRoundedRectangle (badge, 4.0f * s);
            g.setColour (kAmberLit);
            g.drawRoundedRectangle (badge, 4.0f * s, 1.0f);
            g.setColour (kSilkText);
            g.setFont (monoFont (std::max (8.5f, 10.0f * s)));
            g.drawText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                        badge.toNearestInt(), juce::Justification::centred, false);
        }
    }

    void MrOssView::paint (juce::Graphics& g)
    {
        g.fillAll (kChassisBottom);

        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        paintChassis (g, ox, oy, s);
        paintAnalogVuMeter (g, scaledRectF (ox, oy, s, 320.0f, 62.0f, 188.0f, 138.0f), s);
        paintFaceplateMarkings (g, ox, oy, s);
        paintStatusLeds (g, ox, oy, s);
        paintTopBezel (g, ox, oy, s);
    }

    void MrOssView::paintOverChildren (juce::Graphics& g)
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;
        paintOverlays (g, ox, oy, s);
    }
}
