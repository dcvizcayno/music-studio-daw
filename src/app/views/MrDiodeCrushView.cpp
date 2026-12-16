#include "MrDiodeCrushView.h"

#include "EffectEditor.h"
#include "EffectPresetView.h"
#include "../EffectPresets.h"
#include "../SetupSettings.h"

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
        constexpr float kPi = juce::MathConstants<float>::pi;
        constexpr float kDegToRad = kPi / 180.0f;

        // Exact parameter indices & string IDs from charter-and-contract.md (ms::dsp::mrDiodeCrush)
        constexpr int kRatioIdx      = 0;
        constexpr int kThresholdIdx  = 1;
        constexpr int kAttackIdx     = 2;
        constexpr int kReleaseIdx    = 3;
        constexpr int kScFilterIdx   = 4;
        constexpr int kMakeupGainIdx = 5;
        constexpr int kMixIdx        = 6;
        constexpr int kPowerIdx      = 7;

        struct KnobLayoutSpec
        {
            const char* paramId;
            const char* title;
            const char* tooltip;
            float cx;
            float cy;
            double minVal;
            double maxVal;
            double defaultVal;
            bool stepped;
            int stepCount;
            bool logarithmic;
            float startDeg;
            float endDeg;
            const char* minLabel;
            const char* maxLabel;
        };

        // 7 rotary controls matching the weathered slate-blue hardware layout (720 x 360 base)
        constexpr std::array<KnobLayoutSpec, 7> kKnobSpecs {{
            { "ratio",       "ratio",     "Compression ratio: 1.5:1, 2:1, 3:1, 4:1, or 6:1 (double-click resets)",
              86.0f,  138.0f,  0.0,   4.0,   2.0,  true,  5, false, -90.0f,   30.0f, nullptr, nullptr },
            { "threshold",   "threshold", "Compression threshold: -64 dB to 0 dB (Shift-drag for fine, double-click resets)",
              223.0f, 138.0f, -64.0,  0.0, -12.0,  false, 0, false, -135.0f, 135.0f, "-64",   "0" },
            { "attack",      "attack",    "Stepped diode-bridge attack: 0.1, 1, 10, or 30 ms (double-click resets)",
              360.0f, 138.0f,  0.0,   3.0,   2.0,  true,  4, false, -90.0f,    0.0f, nullptr, nullptr },
            { "release",     "recovery",  "Stepped release / dual-stage Auto recovery: 100..1500 ms, Auto 1, Auto 2",
              497.0f, 138.0f,  0.0,   5.0,   4.0,  true,  6, false, -90.0f,   60.0f, nullptr, nullptr },
            { "sc_filter",   "sc filter", "Internal sidechain HPF: Off (10 Hz) to 200 Hz (logarithmic, double-click resets)",
              634.0f, 138.0f, 10.0, 200.0,  10.0,  false, 0, true,  -135.0f, 135.0f, "off",   "200" },
            { "makeup_gain", "gain",      "Clean post-transformer makeup gain: 0 to +25 dB (Shift-drag for fine)",
              86.0f,  284.0f,  0.0,  25.0,   0.0,  false, 0, false, -135.0f, 135.0f, "0",     "25" },
            { "mix",         "mix",       "Parallel dry/wet blend: 0% dry to 100% wet (0-sample latency aligned)",
              223.0f, 284.0f,  0.0,   1.0,   1.0,  false, 0, false, -135.0f, 135.0f, "dry",   "wet" }
        }};

        constexpr std::array<const char*, 5> kRatioStepLabels   { "1.5", "2", "3", "4", "6" };
        constexpr std::array<const char*, 5> kRatioFullLabels   { "1.5:1", "2:1", "3:1", "4:1", "6:1" };
        constexpr std::array<const char*, 4> kAttackStepLabels  { "0.1", "1", "10", "30" };
        constexpr std::array<const char*, 4> kAttackFullLabels  { "0.1 ms", "1 ms", "10 ms", "30 ms" };
        constexpr std::array<const char*, 6> kReleaseStepLabels { "100", "400", "800", "1500", "a1", "a2" };
        constexpr std::array<const char*, 6> kReleaseFullLabels { "100 ms", "400 ms", "800 ms", "1500 ms", "Auto 1", "Auto 2" };

        struct LiveColour
        {
            juce::Colour (*fn)();
            operator juce::Colour() const { return fn(); }
            juce::Colour withAlpha (float a) const { return fn().withAlpha (a); }
            juce::Colour withMultipliedAlpha (float a) const { return fn().withMultipliedAlpha (a); }
            juce::Colour withMultipliedBrightness (float b) const { return fn().withMultipliedBrightness (b); }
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
        constexpr LiveColour kPlateTop      { [] { return tRaised().interpolatedWith (tCtrl(), 0.35f); } };
        constexpr LiveColour kPlateMid      { [] { return tPanel().interpolatedWith (tCtrl(), 0.25f); } };
        constexpr LiveColour kPlateBottom   { [] { return tDeep().interpolatedWith (tPanel(), 0.55f); } };
        constexpr LiveColour kCreamInk      { [] { return tText(); } };
        constexpr LiveColour kCreamSoft     { [] { return tTextDim(); } };
        constexpr LiveColour kBakeliteDark  { [] { return tDeep(); } };
        constexpr LiveColour kBakeliteMid   { [] { return tCtrl(); } };
        constexpr LiveColour kIvoryHi       { [] { return tRaised().interpolatedWith (tText(), currentLook().dark ? 0.24f : 0.08f); } };
        constexpr LiveColour kIvoryMid      { [] { return tCtrl().interpolatedWith (tText(), currentLook().dark ? 0.16f : 0.04f); } };
        constexpr LiveColour kIvoryLo       { [] { return tCtrlDown(); } };
        constexpr LiveColour kPointerInk    { [] { return tVuInk(); } };
        constexpr LiveColour kVuBezelHi     { [] { return tCtrlHov(); } };
        constexpr LiveColour kVuBezelMid    { [] { return tPanel(); } };
        constexpr LiveColour kVuBezelLo     { [] { return tDeep(); } };
        constexpr LiveColour kVuFaceTop     { [] { return currentLook().id == "high-contrast" ? tDeep() : colour::meterTrack.interpolatedWith (tRaised(), 0.35f); } };
        constexpr LiveColour kVuFaceBot     { [] { return colour::meterTrack; } };
        constexpr LiveColour kDirtyGold     { [] { return colour::warning; } };

        juce::Rectangle<int> scaledRect (float ox, float oy, float s, float x, float y, float w, float h)
        {
            return { juce::roundToInt (ox + x * s), juce::roundToInt (oy + y * s),
                     std::max (1, juce::roundToInt (w * s)), std::max (1, juce::roundToInt (h * s)) };
        }

        juce::Rectangle<float> scaledRectF (float ox, float oy, float s, float x, float y, float w, float h)
        {
            return { ox + x * s, oy + y * s, w * s, h * s };
        }

        // Deterministic micro-hash for pure-vector steel grain & edge weathering (zero bitmaps)
        std::uint32_t hashU32 (std::uint32_t x) noexcept
        {
            x ^= x >> 16;
            x *= 0x7feb352du;
            x ^= x >> 15;
            x *= 0x846ca68bu;
            x ^= x >> 16;
            return x;
        }

        float hashFloat (std::uint32_t seed) noexcept
        {
            return static_cast<float> (hashU32 (seed) & 0x00ffffffu) / static_cast<float> (0x01000000u);
        }

        float readEffectParam (const model::Effect& e, const char* id, float fallback)
        {
            if (const auto it = e.params.find (id); it != e.params.end() && std::isfinite (it->second))
                return it->second;
            return fallback;
        }
    }

    // -----------------------------------------------------------------------------------------
    // Custom Pure-Vector Fluted Vintage Knob with Ivory Cap & Recessed Pointer Notch
    // -----------------------------------------------------------------------------------------
    struct MrDiodeCrushView::DiodeKnob final : public juce::Component, public juce::SettableTooltipClient
    {
        DiodeKnob (MrDiodeCrushView& o, const KnobLayoutSpec& spec)
            : owner (o), layout (spec), value (spec.defaultVal)
        {
            setTooltip (spec.tooltip);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            setRepaintsOnMouseActivity (true);
        }

        [[nodiscard]] double getValue() const noexcept { return value; }
        [[nodiscard]] bool isHoveredOrDragging() const noexcept { return hovering || dragging; }
        [[nodiscard]] bool isDragging() const noexcept { return dragging; }

        void setValue (double v, bool notify = false)
        {
            double next = std::clamp (v, layout.minVal, layout.maxVal);
            if (layout.stepped)
                next = std::clamp (std::round (next), layout.minVal, layout.maxVal);
            if (std::abs (next - value) <= 1.0e-7)
                return;
            value = next;
            repaint();
            if (notify && onValueChange)
                onValueChange (value);
        }

        [[nodiscard]] double normalized() const noexcept
        {
            if (layout.maxVal <= layout.minVal)
                return 0.0;
            if (layout.logarithmic && layout.minVal > 0.0)
            {
                const double clamped = std::clamp (value, layout.minVal, layout.maxVal);
                return std::clamp (std::log (clamped / layout.minVal) / std::log (layout.maxVal / layout.minVal), 0.0, 1.0);
            }
            return std::clamp ((value - layout.minVal) / (layout.maxVal - layout.minVal), 0.0, 1.0);
        }

        [[nodiscard]] double fromNormalized (double norm) const noexcept
        {
            const double t = std::clamp (norm, 0.0, 1.0);
            if (layout.logarithmic && layout.minVal > 0.0)
                return layout.minVal * std::pow (layout.maxVal / layout.minVal, t);
            const double raw = layout.minVal + t * (layout.maxVal - layout.minVal);
            return layout.stepped ? std::round (raw) : raw;
        }

        [[nodiscard]] float currentAngleRad() const noexcept
        {
            const float startRad = layout.startDeg * kDegToRad;
            const float endRad = layout.endDeg * kDegToRad;
            return startRad + static_cast<float> (normalized()) * (endRad - startRad);
        }

        void paint (juce::Graphics& g) override
        {
            const auto area = getLocalBounds().toFloat();
            const float side = std::min (area.getWidth(), area.getHeight());
            const float cx = area.getCentreX();
            const float cy = area.getCentreY();
            const float outerR = side * 0.455f;
            const float capR = outerR * 0.695f;
            const float s = owner.currentScale();
            const bool active = owner.isEffectActive();
            const float dimMul = active ? 1.0f : 0.72f;

            // Soft drop shadow cast below the bakelite skirt
            {
                juce::ColourGradient shadowGrad ((tDeep()).withAlpha (0.55f), cx, cy + outerR * 0.14f,
                                                 tClear(), cx, cy + outerR * 1.24f, true);
                g.setGradientFill (shadowGrad);
                g.fillEllipse (cx - outerR * 1.12f, cy - outerR * 0.96f + 3.0f * s,
                               outerR * 2.24f, outerR * 2.24f);
            }

            // Fluted dark bakelite skirt body (16 subtle scallops)
            constexpr int kFlutes = 16;
            constexpr int kSegments = kFlutes * 4;
            juce::Path skirt;
            for (int i = 0; i < kSegments; ++i)
            {
                const float theta = static_cast<float> (i) * (2.0f * kPi / static_cast<float> (kSegments));
                const float wave = std::cos (static_cast<float> (kFlutes) * theta);
                const float r = outerR * (0.955f + 0.045f * wave);
                const float px = cx + r * std::sin (theta);
                const float py = cy - r * std::cos (theta);
                if (i == 0)
                    skirt.startNewSubPath (px, py);
                else
                    skirt.lineTo (px, py);
            }
            skirt.closeSubPath();

            juce::ColourGradient skirtGrad (kBakeliteMid.brighter (hovering || dragging ? 0.10f : 0.0f),
                                            cx - outerR * 0.55f, cy - outerR * 0.65f,
                                            kBakeliteDark, cx + outerR * 0.6f, cy + outerR * 0.75f, false);
            g.setGradientFill (skirtGrad);
            g.fillPath (skirt);

            // Subtle specular ticks on each flute ridge for tactile vintage 3D depth
            for (int f = 0; f < kFlutes; ++f)
            {
                const float theta = static_cast<float> (f) * (2.0f * kPi / static_cast<float> (kFlutes));
                const float light = std::max (0.0f, -std::sin (theta + 0.7f) * 0.5f + 0.5f);
                const float x1 = cx + capR * 1.04f * std::sin (theta);
                const float y1 = cy - capR * 1.04f * std::cos (theta);
                const float x2 = cx + outerR * 0.96f * std::sin (theta);
                const float y2 = cy - outerR * 0.96f * std::cos (theta);
                g.setColour (tSheen().withAlpha (0.03f + 0.07f * light));
                g.drawLine (x1, y1, x2, y2, std::max (0.8f, 1.1f * s));
            }

            g.setColour (tDeep());
            g.strokePath (skirt, juce::PathStrokeType (std::max (0.9f, 1.1f * s)));

            // Recessed groove around the cream ivory top cap
            g.setColour (tDeep());
            g.fillEllipse (cx - capR - 1.3f * s, cy - capR - 1.3f * s,
                           (capR + 1.3f * s) * 2.0f, (capR + 1.3f * s) * 2.0f);

            // Warm cream / ivory top cap with directional studio lighting
            const auto capBounds = juce::Rectangle<float> (cx - capR, cy - capR, capR * 2.0f, capR * 2.0f);
            juce::ColourGradient capGrad (kIvoryHi.withMultipliedBrightness (dimMul), cx - capR * 0.55f, cy - capR * 0.65f,
                                          kIvoryLo.withMultipliedBrightness (dimMul), cx + capR * 0.65f, cy + capR * 0.70f, false);
            capGrad.addColour (0.48, kIvoryMid.withMultipliedBrightness (dimMul));
            g.setGradientFill (capGrad);
            g.fillEllipse (capBounds);

            // Inner chamfered highlight rim on ivory cap
            g.setColour (tSheen().withAlpha ((hovering || dragging ? 0.48f : 0.30f) * dimMul));
            g.drawEllipse (capBounds.reduced (std::max (0.7f, 0.9f * s)), std::max (0.8f, 1.0f * s));

            // Hover / drag subtle outer focus halo
            if (hovering || dragging)
            {
                g.setColour (kCreamInk.withAlpha (dragging ? 0.52f : 0.28f));
                g.drawEllipse (cx - outerR - 1.2f * s, cy - outerR - 1.2f * s,
                               (outerR + 1.2f * s) * 2.0f, (outerR + 1.2f * s) * 2.0f,
                               std::max (1.0f, 1.25f * s));
            }

            // Bold recessed dark pointer notch extending from center to outer edge of cream cap
            {
                const float angle = currentAngleRad();
                const float notchW = std::max (2.2f, capR * 0.21f);
                const float notchLen = capR * 0.96f;
                juce::Graphics::ScopedSaveState save (g);
                g.addTransform (juce::AffineTransform::rotation (angle, cx, cy));

                const juce::Rectangle<float> notchRect (cx - notchW * 0.5f, cy - notchLen, notchW, notchLen + notchW * 0.35f);
                // Subtle warm underside highlight simulating milled recess
                g.setColour (tSheen().withAlpha (0.28f * dimMul));
                g.fillRoundedRectangle (notchRect.translated (0.6f * s, 0.6f * s), notchW * 0.22f);
                // Deep dark pointer notch
                g.setColour (kPointerInk);
                g.fillRoundedRectangle (notchRect, notchW * 0.22f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override
        {
            hovering = true;
            if (onHoverChanged)
                onHoverChanged();
            repaint();
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hovering = false;
            if (onHoverChanged)
                onHoverChanged();
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            dragging = true;
            gestureStarted = false;
            dragStartY = e.getScreenY();
            dragStartNorm = normalized();
            dragStartValue = value;
            if (onHoverChanged)
                onHoverChanged();
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging || e.mods.isPopupMenu())
                return;
            if (! gestureStarted && e.mouseWasDraggedSinceMouseDown())
            {
                gestureStarted = true;
                if (onDragStart)
                    onDragStart();
            }
            if (! gestureStarted)
                return;

            const double dy = static_cast<double> (e.getScreenY() - dragStartY);
            if (layout.stepped)
            {
                const double pxPerStep = e.mods.isShiftDown() ? 46.0 : 24.0;
                const double deltaSteps = std::round (-dy / pxPerStep);
                setValue (dragStartValue + deltaSteps, true);
            }
            else
            {
                const double sensitivity = e.mods.isShiftDown() ? 720.0 : 165.0;
                const double nextNorm = std::clamp (dragStartNorm - dy / sensitivity, 0.0, 1.0);
                setValue (fromNormalized (nextNorm), true);
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (gestureStarted && onDragEnd)
                onDragEnd();
            dragging = false;
            gestureStarted = false;
            if (onHoverChanged)
                onHoverChanged();
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            if (std::abs (value - layout.defaultVal) > 1.0e-6)
            {
                if (onDragStart)
                    onDragStart();
                setValue (layout.defaultVal, true);
                if (onDragEnd)
                    onDragEnd();
            }
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::abs (wheel.deltaY) < 1.0e-5f)
                return;
            const double dir = wheel.deltaY > 0.0f ? 1.0 : -1.0;
            if (onDragStart)
                onDragStart();
            if (layout.stepped)
            {
                setValue (value + dir, true);
            }
            else
            {
                const double step = e.mods.isShiftDown() ? 0.008 : 0.035;
                setValue (fromNormalized (normalized() + dir * step), true);
            }
            if (onDragEnd)
                onDragEnd();
        }

        std::function<void()> onDragStart;
        std::function<void()> onDragEnd;
        std::function<void (double)> onValueChange;
        std::function<void()> onHoverChanged;

        MrDiodeCrushView& owner;
        KnobLayoutSpec layout;
        double value;
        bool hovering = false;
        bool dragging = false;
        bool gestureStarted = false;
        int dragStartY = 0;
        double dragStartNorm = 0.0;
        double dragStartValue = 0.0;
    };

    // -----------------------------------------------------------------------------------------
    // Illuminated Red Backlit Square POWER Push-Button Switch (Pure Vector)
    // -----------------------------------------------------------------------------------------
    struct MrDiodeCrushView::PowerSwitch final : public juce::Button
    {
        explicit PowerSwitch (MrDiodeCrushView& o) : juce::Button ("POWER"), owner (o)
        {
            setTooltip ("POWER: illuminated hardware power switch (synced with Host Bypass & power parameter)");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setClickingTogglesState (false);
        }

        void paintButton (juce::Graphics& g, bool isHighlighted, bool isDown) override
        {
            const float s = owner.currentScale();
            const bool on = owner.isEffectActive();
            const auto outer = getLocalBounds().toFloat().reduced (1.0f * s);

            // Soft outer shadow around dark square housing
            g.setColour ((tDeep()).withAlpha (0.47f));
            g.fillRoundedRectangle (outer.translated (0.0f, 2.0f * s), 3.0f * s);

            // Outer dark bakelite housing bezel
            juce::ColourGradient bezelGrad (tRaised(), outer.getX(), outer.getY(),
                                            tDeep(), outer.getRight(), outer.getBottom(), false);
            g.setGradientFill (bezelGrad);
            g.fillRoundedRectangle (outer, 3.0f * s);

            // Outer 3D chamfer lines
            g.setColour (tCtrl());
            g.drawLine (outer.getX() + 1.5f * s, outer.getY() + 0.8f * s, outer.getRight() - 1.5f * s, outer.getY() + 0.8f * s, std::max (0.8f, 1.0f * s));
            g.setColour (tDeep());
            g.drawRoundedRectangle (outer, 3.0f * s, std::max (1.0f, 1.2f * s));

            // Recessed inner well
            const auto well = outer.reduced (outer.getWidth() * 0.12f);
            g.setColour (tDeep());
            g.fillRoundedRectangle (well, 2.0f * s);

            // Spill glow on well when illuminated
            if (on)
            {
                juce::ColourGradient halo ((colour::danger).withAlpha (0.33f), well.getCentreX(), well.getCentreY(),
                                           tClear(), well.getX() - 4.0f * s, well.getY() - 4.0f * s, true);
                g.setGradientFill (halo);
                g.fillRoundedRectangle (outer.reduced (1.0f * s), 2.5f * s);
            }

            // Inner translucent ruby-red lens cap
            auto cap = well.reduced (std::max (1.5f, 2.2f * s));
            if (isDown)
                cap = cap.reduced (0.8f * s).translated (0.0f, 0.8f * s);

            if (on)
            {
                const float boost = isHighlighted ? 0.08f : 0.0f;
                juce::ColourGradient rubyGrad (colour::danger.brighter (boost), cap.getCentreX(), cap.getCentreY() - cap.getHeight() * 0.06f,
                                               colour::danger.brighter (boost), cap.getX(), cap.getY(), true);
                rubyGrad.addColour (0.55, colour::danger.brighter (boost));
                g.setGradientFill (rubyGrad);
                g.fillRoundedRectangle (cap, 2.2f * s);

                // Inner backlit bulb diffusion square
                const auto core = cap.reduced (cap.getWidth() * 0.16f);
                juce::ColourGradient coreGrad ((colour::danger).withAlpha (0.60f), core.getCentreX(), core.getCentreY(),
                                               tClear(), core.getX(), core.getY(), true);
                g.setGradientFill (coreGrad);
                g.fillRoundedRectangle (core, 3.0f * s);

                // Translucent bevel edges
                g.setColour ((colour::danger).withAlpha (0.60f));
                g.drawRoundedRectangle (cap.reduced (0.6f * s), 2.0f * s, std::max (0.8f, 1.0f * s));
            }
            else
            {
                // Unlit deep crimson/burgundy lens when Off/Bypassed
                const float hoverLift = isHighlighted ? 0.08f : 0.0f;
                juce::ColourGradient darkRuby (tPanel().brighter (hoverLift), cap.getCentreX(), cap.getCentreY(),
                                               colour::meterTrack.brighter (hoverLift), cap.getX(), cap.getY(), true);
                g.setGradientFill (darkRuby);
                g.fillRoundedRectangle (cap, 2.2f * s);

                // Subtle top glass edge sheen
                g.setColour (tSheen().withAlpha (0.09f));
                g.drawLine (cap.getX() + 2.0f * s, cap.getY() + 1.2f * s, cap.getRight() - 2.0f * s, cap.getY() + 1.2f * s, std::max (0.8f, 1.0f * s));
                g.setColour (tDeep());
                g.drawRoundedRectangle (cap, 2.2f * s, std::max (0.8f, 1.0f * s));
            }
        }

        MrDiodeCrushView& owner;
    };

    // -----------------------------------------------------------------------------------------
    // Scalable Crisp Header Button (<, >, Save, Del, Presets..., A, B, Copy)
    // -----------------------------------------------------------------------------------------
    struct MrDiodeCrushView::HeaderButton final : public juce::Button
    {
        HeaderButton (MrDiodeCrushView& o, const juce::String& text, const juce::String& tip)
            : juce::Button (text), owner (o), labelText (text)
        {
            setTooltip (tip);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setClickingTogglesState (false);
        }

        void setLabel (const juce::String& text)
        {
            if (labelText != text)
            {
                labelText = text;
                setButtonText (text);
                repaint();
            }
        }

        void setActiveStyle (bool active)
        {
            if (activeStyle != active)
            {
                activeStyle = active;
                repaint();
            }
        }

        void paintButton (juce::Graphics& g, bool isHighlighted, bool isDown) override
        {
            const float s = owner.currentScale();
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const bool enabled = isEnabled();
            const float rad = std::max (2.0f, 3.5f * s);

            juce::Colour bg = colour::control;
            juce::Colour border = colour::line;
            juce::Colour ink = colour::text;

            if (! enabled)
            {
                bg = colour::control.withAlpha (0.45f);
                border = colour::hairline;
                ink = colour::textFaint.withAlpha (0.65f);
            }
            else if (activeStyle)
            {
                bg = isDown ? colour::accent.darker (0.12f) : (isHighlighted ? colour::accent.brighter (0.08f) : colour::accent);
                border = colour::accent;
                ink = colour::onAccent;
            }
            else if (isDown)
            {
                bg = colour::controlDown;
                border = colour::lineStrong;
            }
            else if (isHighlighted)
            {
                bg = colour::controlHover;
                border = colour::lineStrong;
            }

            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (border);
            g.drawRoundedRectangle (r, rad, 1.0f);

            g.setColour (ink);
            g.setFont (font (std::max (7.5f, 10.5f * s), activeStyle ? Weight::semibold : Weight::medium));
            g.drawFittedText (labelText, getLocalBounds().reduced (std::max (1, juce::roundToInt (3.0f * s)), 0),
                              juce::Justification::centred, 1, 0.7f);
        }

        MrDiodeCrushView& owner;
        juce::String labelText;
        bool activeStyle = false;
    };

    // -----------------------------------------------------------------------------------------
    // Top Header Preset Dropdown Button with Dirty State (*) Indicator
    // -----------------------------------------------------------------------------------------
    struct MrDiodeCrushView::PresetMenuButton final : public juce::Button
    {
        explicit PresetMenuButton (MrDiodeCrushView& o) : juce::Button ("Preset"), owner (o)
        {
            setTooltip ("Select a Factory (read-only) or User preset; '*' indicates modified settings");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setClickingTogglesState (false);
        }

        void paintButton (juce::Graphics& g, bool isHighlighted, bool isDown) override
        {
            const float s = owner.currentScale();
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::max (2.0f, 3.5f * s);

            g.setColour (isDown ? colour::controlDown : (isHighlighted ? colour::controlHover : colour::control));
            g.fillRoundedRectangle (r, rad);
            g.setColour (isHighlighted ? colour::lineStrong : colour::line);
            g.drawRoundedRectangle (r, rad, 1.0f);

            juce::String title = "Custom";
            bool isUser = false;
            if (owner.currentPresetIndex >= 0 && owner.currentPresetIndex < static_cast<int> (owner.presets.size()))
            {
                const auto& p = owner.presets[static_cast<size_t> (owner.currentPresetIndex)];
                title = p.name;
                isUser = ! p.isFactory;
            }

            const float padX = std::max (4.0f, 7.0f * s);
            const float chevronW = std::max (10.0f, 14.0f * s);
            auto textArea = getLocalBounds().toFloat().withTrimmedLeft (padX).withTrimmedRight (chevronW + 2.0f * s);

            if (owner.presetDirty)
            {
                const float starW = std::max (9.0f, 12.0f * s);
                auto starArea = textArea.removeFromRight (starW);
                g.setColour (kDirtyGold);
                g.setFont (font (std::max (8.5f, 12.0f * s), Weight::semibold));
                g.drawText ("*", starArea.toNearestInt(), juce::Justification::centred, false);
            }

            g.setColour (isUser ? colour::accent.interpolatedWith (colour::text, 0.55f) : colour::text);
            g.setFont (font (std::max (7.5f, 10.5f * s), Weight::medium));
            g.drawFittedText (title, textArea.toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);

            // Downward chevron on right
            const float cx = r.getRight() - chevronW * 0.55f;
            const float cy = r.getCentreY();
            const float arm = std::max (2.2f, 3.2f * s);
            juce::Path chev;
            chev.startNewSubPath (cx - arm, cy - arm * 0.45f);
            chev.lineTo (cx, cy + arm * 0.55f);
            chev.lineTo (cx + arm, cy - arm * 0.45f);
            g.setColour (colour::textDim);
            g.strokePath (chev, juce::PathStrokeType (std::max (1.0f, 1.35f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        MrDiodeCrushView& owner;
    };

    // -----------------------------------------------------------------------------------------
    // Bottom-Right 50%..200% Aspect-Locked Corner Resize Handle
    // -----------------------------------------------------------------------------------------
    struct MrDiodeCrushView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrDiodeCrushView& o) : owner (o)
        {
            setTooltip ("Drag to resize (50% - 200%). Double-click resets to 100%. Right-click for zoom menu.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (2.0f);
            g.setColour (hovering || dragging ? colour::accent : kCreamSoft.withAlpha (0.55f));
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrDiodeCrushView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrDiodeCrushView::baseHeight);
            const float next = MrDiodeCrushView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrDiodeCrushView::defaultScale);
        }

        MrDiodeCrushView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    // Default Scale Persistence
    // -----------------------------------------------------------------------------------------
    float MrDiodeCrushView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrDiodeCrushDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrDiodeCrushView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrDiodeCrushDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrDiodeCrushView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrDiodeCrushDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    // Construction & Lifetime
    // -----------------------------------------------------------------------------------------
    MrDiodeCrushView::MrDiodeCrushView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        // Top DAW Header Bar: Preset Controls
        prevPresetButton = std::make_unique<HeaderButton> (*this, "<", "Previous preset");
        prevPresetButton->onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (*prevPresetButton);

        presetMenuButton = std::make_unique<PresetMenuButton> (*this);
        presetMenuButton->onClick = [this] { openPresetDropdown (*presetMenuButton); };
        addAndMakeVisible (*presetMenuButton);

        nextPresetButton = std::make_unique<HeaderButton> (*this, ">", "Next preset");
        nextPresetButton->onClick = [this] { stepPreset (1); };
        addAndMakeVisible (*nextPresetButton);

        savePresetButton = std::make_unique<HeaderButton> (*this, "Save", "Save current settings as a user preset");
        savePresetButton->onClick = [this] { askToSaveUserPreset(); };
        addAndMakeVisible (*savePresetButton);

        deletePresetButton = std::make_unique<HeaderButton> (*this, "Del", "Delete the currently loaded user preset (disabled for factory presets)");
        deletePresetButton->onClick = [this] { askToDeleteUserPreset(); };
        addAndMakeVisible (*deletePresetButton);

        browserPresetsButton = std::make_unique<HeaderButton> (*this, "Presets...", "Open the full preset browser with hover audition");
        browserPresetsButton->onClick = [this] { EffectPresetView::open (studio, effectId, *browserPresetsButton); };
        addAndMakeVisible (*browserPresetsButton);

        // Top DAW Header Bar: A/B Compare + Copy
        abSlotAButton = std::make_unique<HeaderButton> (*this, "A", "Switch to A/B Compare Slot A (Undo-safe)");
        abSlotAButton->onClick = [this] { selectAbSlot (0); };
        abSlotAButton->setActiveStyle (true);
        addAndMakeVisible (*abSlotAButton);

        abSlotBButton = std::make_unique<HeaderButton> (*this, "B", "Switch to A/B Compare Slot B (Undo-safe)");
        abSlotBButton->onClick = [this] { selectAbSlot (1); };
        addAndMakeVisible (*abSlotBButton);

        abCopyButton = std::make_unique<HeaderButton> (*this, "A -> B", "Copy Slot A settings to Slot B");
        abCopyButton->onClick = [this] { copyAbSlot(); };
        addAndMakeVisible (*abCopyButton);

        // Top DAW Header Bar: Host Bypass Pill (synced bidirectionally with faceplate POWER switch)
        hostBypassButton.setClickingTogglesState (false);
        hostBypassButton.setTooltip ("Host Bypass / Power: synced bidirectionally with the faceplate POWER switch");
        hostBypassButton.onClick = [this] { togglePowerAndBypass(); };
        addAndMakeVisible (hostBypassButton);

        // Faceplate 7 Vintage Knobs
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            const auto& spec = kKnobSpecs[i];
            auto knob = std::make_unique<DiodeKnob> (*this, spec);
            const char* pid = spec.paramId;
            knob->onDragStart = [this, pid]
            {
                studio.checkpoint();
                studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, pid, true);
            };
            knob->onDragEnd = [this, pid]
            {
                studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, pid, false);
            };
            knob->onValueChange = [this, pid] (double v)
            {
                const float fv = static_cast<float> (v);
                edit ([pid, fv] (model::Effect& e) { e.params[pid] = fv; }, false);
                abSlots[static_cast<size_t> (activeAbSlot)][pid] = fv;
                updatePresetDirtyState();
                repaint();
            };
            knob->onHoverChanged = [this] { repaint(); };
            addAndMakeVisible (*knob);
            knobs[i] = std::move (knob);
        }

        // Faceplate Illuminated Red Square POWER Switch
        powerSwitch = std::make_unique<PowerSwitch> (*this);
        powerSwitch->onClick = [this] { togglePowerAndBypass(); };
        addAndMakeVisible (*powerSwitch);

        // Bottom-Right 50%..200% Corner Resize Handle
        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        setSize (baseWidth, baseHeight);
        reloadPresetList();
        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrDiodeCrushView::~MrDiodeCrushView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrDiodeCrushView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrDiodeCrushView::effect() const { return studio.project().findEffect (effectId); }

    int MrDiodeCrushView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrDiodeCrushView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrDiodeCrushView::togglePowerAndBypass()
    {
        const bool nextActive = ! isEffectActive();
        const float nextPower = nextActive ? 1.0f : 0.0f;
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "power", true);
        edit ([nextActive, nextPower] (model::Effect& e)
        {
            e.bypassed = ! nextActive;
            e.params["power"] = nextPower;
        }, true);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "power", false);
    }

    void MrDiodeCrushView::syncBypassVisuals()
    {
        const bool active = isEffectActive();
        hostBypassButton.setToggleState (active, juce::dontSendNotification);
        hostBypassButton.setButtonText (active ? "ACTIVE" : "BYPASSED");
        if (powerSwitch != nullptr)
            powerSwitch->repaint();
    }

    // -----------------------------------------------------------------------------------------
    // Preset Store, Cycling, Dirty State, Save & Delete
    // -----------------------------------------------------------------------------------------
    std::map<std::string, float> MrDiodeCrushView::captureCurrentParams() const
    {
        std::map<std::string, float> out;
        const auto* e = effect();
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrDiodeCrush);
        if (! specs.empty())
        {
            for (const auto& sp : specs)
                out[sp.id] = e != nullptr ? readEffectParam (*e, sp.id, sp.defaultValue) : sp.defaultValue;
        }
        else
        {
            for (const auto& k : kKnobSpecs)
                out[k.paramId] = e != nullptr ? readEffectParam (*e, k.paramId, static_cast<float> (k.defaultVal))
                                              : static_cast<float> (k.defaultVal);
            out["power"] = e != nullptr ? readEffectParam (*e, "power", 1.0f) : 1.0f;
        }
        return out;
    }

    void MrDiodeCrushView::reloadPresetList()
    {
        juce::String prevName;
        bool prevFactory = true;
        if (currentPresetIndex >= 0 && currentPresetIndex < static_cast<int> (presets.size()))
        {
            prevName = presets[static_cast<size_t> (currentPresetIndex)].name;
            prevFactory = presets[static_cast<size_t> (currentPresetIndex)].isFactory;
        }

        presets.clear();
        for (const auto& bp : dsp::builtInPresets (dsp::EffectType::mrDiodeCrush))
        {
            PresetEntry entry;
            entry.name = juce::String::fromUTF8 (bp.name.c_str());
            entry.group = juce::String::fromUTF8 (bp.group.c_str());
            entry.description = juce::String::fromUTF8 (bp.description.c_str());
            entry.values = dsp::valuesFor (dsp::EffectType::mrDiodeCrush, bp);
            entry.isFactory = true;
            presets.push_back (std::move (entry));
        }

        for (const auto& up : effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrDiodeCrush))
        {
            if (up.type != dsp::EffectType::mrDiodeCrush)
                continue;
            PresetEntry entry;
            entry.name = up.name;
            entry.group = "User";
            entry.description = up.description;
            entry.values = effectPresets::valuesFor (up);
            entry.isFactory = false;
            entry.file = up.file;
            presets.push_back (std::move (entry));
        }

        currentPresetIndex = -1;
        if (prevName.isNotEmpty())
        {
            for (size_t i = 0; i < presets.size(); ++i)
            {
                if (presets[i].isFactory == prevFactory && presets[i].name.equalsIgnoreCase (prevName))
                {
                    currentPresetIndex = static_cast<int> (i);
                    break;
                }
            }
        }
        updatePresetDirtyState();
    }

    void MrDiodeCrushView::updatePresetDirtyState()
    {
        const auto* e = effect();
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrDiodeCrush);

        auto matchesEntry = [e, &specs] (const PresetEntry& entry) -> bool
        {
            if (e == nullptr || specs.empty() || entry.values.size() < specs.size())
                return false;
            for (size_t i = 0; i < specs.size(); ++i)
            {
                const float now = readEffectParam (*e, specs[i].id, specs[i].defaultValue);
                const float expected = entry.values[i];
                const float tol = 0.002f * std::max (1.0f, std::abs (expected));
                if (std::abs (now - expected) > tol)
                    return false;
            }
            return true;
        };

        // If no preset has been explicitly selected yet, try to auto-match the current parameter state
        if (currentPresetIndex < 0 && e != nullptr)
        {
            for (size_t i = 0; i < presets.size(); ++i)
            {
                if (matchesEntry (presets[i]))
                {
                    currentPresetIndex = static_cast<int> (i);
                    break;
                }
            }
        }

        if (currentPresetIndex >= 0 && currentPresetIndex < static_cast<int> (presets.size()))
            presetDirty = ! matchesEntry (presets[static_cast<size_t> (currentPresetIndex)]);
        else
            presetDirty = true;

        const bool canDelete = currentPresetIndex >= 0
                            && currentPresetIndex < static_cast<int> (presets.size())
                            && ! presets[static_cast<size_t> (currentPresetIndex)].isFactory
                            && presets[static_cast<size_t> (currentPresetIndex)].file.existsAsFile();
        if (deletePresetButton != nullptr)
            deletePresetButton->setEnabled (canDelete);
        if (presetMenuButton != nullptr)
            presetMenuButton->repaint();
    }

    void MrDiodeCrushView::applyPresetByIndex (int idx)
    {
        if (idx < 0 || idx >= static_cast<int> (presets.size()))
            return;
        const auto& entry = presets[static_cast<size_t> (idx)];
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrDiodeCrush);
        if (specs.empty() || entry.values.size() < specs.size())
            return;

        currentPresetIndex = idx;
        presetDirty = false;
        const juce::ScopedValueSetter<bool> guard (internalMutation, true);
        edit ([&specs, &entry] (model::Effect& e)
        {
            for (size_t i = 0; i < specs.size(); ++i)
                e.params[specs[i].id] = entry.values[i];
            if (static_cast<size_t> (kPowerIdx) < entry.values.size())
                e.bypassed = entry.values[static_cast<size_t> (kPowerIdx)] < 0.5f;
        }, true);

        abSlots[static_cast<size_t> (activeAbSlot)] = captureCurrentParams();
        updatePresetDirtyState();
        studio.setMessage ("Loaded preset " + entry.name + ".");
    }

    void MrDiodeCrushView::stepPreset (int delta)
    {
        if (presets.empty())
            return;
        const int count = static_cast<int> (presets.size());
        int nextIdx = 0;
        if (currentPresetIndex < 0)
            nextIdx = delta < 0 ? (count - 1) : 0;
        else
            nextIdx = (currentPresetIndex + delta + count) % count;
        applyPresetByIndex (nextIdx);
    }

    void MrDiodeCrushView::openPresetDropdown (juce::Component& anchor)
    {
        reloadPresetList();
        juce::PopupMenu menu;

        bool hasFactory = false;
        bool hasUser = false;
        for (const auto& p : presets)
        {
            if (p.isFactory) hasFactory = true;
            else hasUser = true;
        }

        if (hasFactory)
        {
            menu.addSectionHeader ("Factory Presets (Read-Only)");
            for (size_t i = 0; i < presets.size(); ++i)
            {
                if (! presets[i].isFactory)
                    continue;
                const auto label = presets[i].group.isNotEmpty()
                    ? (presets[i].name + "   [" + presets[i].group + "]")
                    : presets[i].name;
                const bool ticked = (static_cast<int> (i) == currentPresetIndex);
                menu.addItem (static_cast<int> (i) + 1, label, true, ticked);
            }
        }

        menu.addSeparator();
        menu.addSectionHeader ("User Presets");
        if (hasUser)
        {
            for (size_t i = 0; i < presets.size(); ++i)
            {
                if (presets[i].isFactory)
                    continue;
                const bool ticked = (static_cast<int> (i) == currentPresetIndex);
                menu.addItem (static_cast<int> (i) + 1, presets[i].name, true, ticked);
            }
        }
        else
        {
            menu.addItem (99999, "(No user presets saved yet)", false, false);
        }

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                            [safe = juce::Component::SafePointer<MrDiodeCrushView> (this)] (int result)
                            {
                                if (safe == nullptr || result <= 0)
                                    return;
                                const int idx = result - 1;
                                if (idx >= 0 && idx < static_cast<int> (safe->presets.size()))
                                    safe->applyPresetByIndex (idx);
                            });
    }

    void MrDiodeCrushView::askToSaveUserPreset()
    {
        juce::String suggested = "My Di-ODECrush";
        if (currentPresetIndex >= 0 && currentPresetIndex < static_cast<int> (presets.size())
            && ! presets[static_cast<size_t> (currentPresetIndex)].isFactory)
        {
            suggested = presets[static_cast<size_t> (currentPresetIndex)].name;
        }

        auto* w = new juce::AlertWindow ("Save User Preset",
                                         "Save the current Mr Di-ODECrush settings as a reusable user preset.",
                                         juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", suggested, "Preset name:");
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        centreWindowOnActiveMonitor (*w, this);
        w->enterModalState (true, juce::ModalCallbackFunction::create (
            [safe = juce::Component::SafePointer<MrDiodeCrushView> (this), w] (int result)
            {
                if (safe == nullptr || result != 1)
                    return;
                const auto trimmed = w->getTextEditorContents ("name").trim();
                if (trimmed.isEmpty())
                {
                    safe->studio.setMessage ("Give the preset a name.");
                    return;
                }
                effectPresets::UserPreset p;
                p.type = dsp::EffectType::mrDiodeCrush;
                p.name = trimmed;
                p.params = safe->captureCurrentParams();
                const auto folder = effectPresets::folderFor (safe->studio.userLibraryFolder(), dsp::EffectType::mrDiodeCrush);
                const auto res = effectPresets::save (folder, p);
                if (res.failed())
                {
                    safe->studio.setMessage (res.getErrorMessage());
                    return;
                }
                safe->reloadPresetList();
                for (size_t i = 0; i < safe->presets.size(); ++i)
                {
                    if (! safe->presets[i].isFactory && safe->presets[i].name.equalsIgnoreCase (trimmed))
                    {
                        safe->currentPresetIndex = static_cast<int> (i);
                        break;
                    }
                }
                safe->updatePresetDirtyState();
                safe->studio.saveBrowserLibrary();
                safe->studio.setMessage ("Saved user preset " + trimmed + ".");
                safe->repaint();
            }), true);
    }

    void MrDiodeCrushView::askToDeleteUserPreset()
    {
        if (currentPresetIndex < 0 || currentPresetIndex >= static_cast<int> (presets.size()))
            return;
        const auto entry = presets[static_cast<size_t> (currentPresetIndex)];
        if (entry.isFactory || ! entry.file.existsAsFile())
            return;

        juce::AlertWindow::showOkCancelBox (
            juce::MessageBoxIconType::QuestionIcon,
            "Delete User Preset",
            "Delete user preset \"" + entry.name + "\"? Songs already using these settings keep them.",
            "Delete", "Cancel", nullptr,
            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrDiodeCrushView> (this), entry] (int ok)
            {
                if (safe == nullptr || ok != 1)
                    return;
                const bool removed = entry.file.moveToTrash() || entry.file.deleteFile();
                safe->currentPresetIndex = -1;
                safe->reloadPresetList();
                safe->studio.saveBrowserLibrary();
                safe->studio.setMessage (removed ? ("Deleted user preset " + entry.name + ".")
                                                 : ("Could not delete preset " + entry.name + "."));
                safe->repaint();
            }));
    }

    // -----------------------------------------------------------------------------------------
    // A/B Compare Slots (Undo-Safe via studio.checkpoint())
    // -----------------------------------------------------------------------------------------
    void MrDiodeCrushView::selectAbSlot (int slotIndex)
    {
        const int target = std::clamp (slotIndex, 0, 1);
        if (target == activeAbSlot)
            return;

        if (! abInitialized)
        {
            const auto snap = captureCurrentParams();
            abSlots[0] = snap;
            abSlots[1] = snap;
            abInitialized = true;
        }

        // Save current active slot state before switching
        abSlots[static_cast<size_t> (activeAbSlot)] = captureCurrentParams();
        activeAbSlot = target;

        if (abSlotAButton != nullptr) abSlotAButton->setActiveStyle (activeAbSlot == 0);
        if (abSlotBButton != nullptr) abSlotBButton->setActiveStyle (activeAbSlot == 1);
        if (abCopyButton != nullptr)
        {
            abCopyButton->setLabel (activeAbSlot == 0 ? "A -> B" : "B -> A");
            abCopyButton->setTooltip (activeAbSlot == 0 ? "Copy Slot A settings to Slot B" : "Copy Slot B settings to Slot A");
        }

        const auto nextParams = abSlots[static_cast<size_t> (activeAbSlot)];
        const juce::ScopedValueSetter<bool> guard (internalMutation, true);
        edit ([&nextParams] (model::Effect& e)
        {
            for (const auto& [k, v] : nextParams)
                e.params[k] = v;
            if (const auto it = nextParams.find ("power"); it != nextParams.end())
                e.bypassed = it->second < 0.5f;
        }, true);

        updatePresetDirtyState();
        repaint();
    }

    void MrDiodeCrushView::copyAbSlot()
    {
        const auto current = captureCurrentParams();
        const int other = 1 - activeAbSlot;
        abSlots[static_cast<size_t> (activeAbSlot)] = current;
        abSlots[static_cast<size_t> (other)] = current;
        abInitialized = true;
        studio.setMessage (activeAbSlot == 0 ? "Copied Slot A to Slot B." : "Copied Slot B to Slot A.");
    }

    // -----------------------------------------------------------------------------------------
    // Studio Listener & 30 Hz Timer (Automation + Lock-Free VU Ballistics)
    // -----------------------------------------------------------------------------------------
    void MrDiodeCrushView::projectChanged()
    {
        refresh();
    }

    void MrDiodeCrushView::libraryChanged()
    {
        reloadPresetList();
        repaint();
    }

    void MrDiodeCrushView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
        {
            juce::MessageManager::callAsync ([id = effectId] { EffectEditor::close (id); });
            return;
        }

        hostBypassed = e->bypassed;
        powerParam = readEffectParam (*e, "power", 1.0f);
        syncBypassVisuals();

        for (size_t i = 0; i < knobs.size(); ++i)
        {
            if (knobs[i] != nullptr && ! knobs[i]->isDragging())
            {
                const float v = readEffectParam (*e, kKnobSpecs[i].paramId, static_cast<float> (kKnobSpecs[i].defaultVal));
                knobs[i]->setValue (static_cast<double> (v), false);
            }
        }

        const auto snap = captureCurrentParams();
        if (! abInitialized)
        {
            abSlots[0] = snap;
            abSlots[1] = snap;
            abInitialized = true;
        }
        else if (! internalMutation)
        {
            abSlots[static_cast<size_t> (activeAbSlot)] = snap;
        }

        updatePresetDirtyState();
        repaint();
    }

    void MrDiodeCrushView::timerCallback()
    {
        bool needsRepaint = false;

        // Follow live parameter automation while playing
        if (const int ch = channel(); ch >= 0)
        {
            for (size_t i = 0; i < knobs.size(); ++i)
            {
                if (knobs[i] == nullptr || knobs[i]->isDragging())
                    continue;
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, kKnobSpecs[i].paramId))
                {
                    if (std::abs (knobs[i]->getValue() - static_cast<double> (*v)) > 1.0e-4)
                    {
                        knobs[i]->setValue (static_cast<double> (*v), false);
                        needsRepaint = true;
                    }
                }
            }
            if (const auto pv = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "power"))
            {
                if (std::abs (powerParam - *pv) > 0.01f)
                {
                    powerParam = *pv;
                    syncBypassVisuals();
                    needsRepaint = true;
                }
            }
        }

        // Lock-free gain reduction read with smooth analog VU ballistics; resets cleanly to 0 dB when POWER is Off
        float targetGr = 0.0f;
        if (isEffectActive())
        {
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                const float rawDb = fx->gainReductionDb();
                if (std::isfinite (rawDb))
                    targetGr = std::clamp (-rawDb, 0.0f, 20.0f);
            }
        }

        const float coeff = targetGr > vuReductionDb ? 0.45f : 0.20f;
        float nextGr = vuReductionDb + (targetGr - vuReductionDb) * coeff;
        if (targetGr <= 0.005f && nextGr < 0.02f)
            nextGr = 0.0f;

        if (std::abs (nextGr - vuReductionDb) > 0.01f)
        {
            vuReductionDb = nextGr;
            needsRepaint = true;
        }

        if (needsRepaint)
            repaint();
    }

    // -----------------------------------------------------------------------------------------
    // Zoom Menu & Value Formatting
    // -----------------------------------------------------------------------------------------
    void MrDiodeCrushView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    void MrDiodeCrushView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const int curPct = juce::roundToInt (currentScale() * 100.0f);
        const int defPct = juce::roundToInt (loadDefaultScale() * 100.0f);
        menu.addSectionHeader ("Interface Size (" + juce::String (curPct) + "%)");

        constexpr std::array<int, 6> zoomLevels { 50, 75, 100, 125, 150, 200 };
        for (size_t i = 0; i < zoomLevels.size(); ++i)
            menu.addItem (static_cast<int> (i) + 1, juce::String (zoomLevels[i]) + "%", true, std::abs (curPct - zoomLevels[i]) <= 2);

        menu.addSeparator();
        menu.addItem (100, "Save current size (" + juce::String (curPct) + "%) as default for Mr Di-ODECrush");
        menu.addItem (101, "Reset default size to 100% (currently " + juce::String (defPct) + "%)", defPct != 100);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrDiodeCrushView> (this), zoomLevels] (int chosen)
                            {
                                if (safe == nullptr || chosen == 0)
                                    return;
                                if (chosen >= 1 && chosen <= static_cast<int> (zoomLevels.size()))
                                {
                                    const float target = static_cast<float> (zoomLevels[static_cast<size_t> (chosen - 1)]) * 0.01f;
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (target);
                                }
                                else if (chosen == 100)
                                    saveDefaultScale (safe->currentScale());
                                else if (chosen == 101)
                                {
                                    resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (defaultScale);
                                }
                            });
    }

    juce::String MrDiodeCrushView::formatParamValue (int knobIdx, double v) const
    {
        switch (knobIdx)
        {
            case kRatioIdx:
            {
                const int idx = std::clamp (juce::roundToInt (v), 0, static_cast<int> (kRatioFullLabels.size()) - 1);
                return kRatioFullLabels[static_cast<size_t> (idx)];
            }
            case kThresholdIdx:
                return juce::String (v, 1) + " dB";
            case kAttackIdx:
            {
                const int idx = std::clamp (juce::roundToInt (v), 0, static_cast<int> (kAttackFullLabels.size()) - 1);
                return kAttackFullLabels[static_cast<size_t> (idx)];
            }
            case kReleaseIdx:
            {
                const int idx = std::clamp (juce::roundToInt (v), 0, static_cast<int> (kReleaseFullLabels.size()) - 1);
                return kReleaseFullLabels[static_cast<size_t> (idx)];
            }
            case kScFilterIdx:
                return v <= 10.5 ? juce::String ("Off") : (juce::String (juce::roundToInt (v)) + " Hz");
            case kMakeupGainIdx:
                return (v > 0.05 ? "+" : "") + juce::String (v, 1) + " dB";
            case kMixIdx:
                return juce::String (juce::roundToInt (v * 100.0)) + "%";
            default:
                return juce::String (v, 2);
        }
    }

    // -----------------------------------------------------------------------------------------
    // Pure Vector Faceplate Texture, Scales & VU Meter Rendering
    // -----------------------------------------------------------------------------------------
    void MrDiodeCrushView::drawFaceplateTexture (juce::Graphics& g, juce::Rectangle<float> plate, float s) const
    {
        // Painted vintage slate-blue steel base gradient
        juce::ColourGradient baseGrad (kPlateTop, plate.getX(), plate.getY(),
                                       kPlateBottom, plate.getX(), plate.getBottom(), false);
        baseGrad.addColour (0.45, kPlateMid);
        g.setGradientFill (baseGrad);
        g.fillRect (plate);

        // Soft studio overhead vignette
        juce::ColourGradient vig ((tText()).withAlpha (0.09f), plate.getCentreX(), plate.getY() + plate.getHeight() * 0.25f,
                                  (tDeep()).withAlpha (0.15f), plate.getX(), plate.getBottom(), true);
        g.setGradientFill (vig);
        g.fillRect (plate);

        // Subtle horizontal brushed-steel micro grain (deterministic pure vector strokes)
        const float px = plate.getX();
        const float py = plate.getY();
        const float pw = plate.getWidth();
        const float ph = plate.getHeight();
        for (int i = 0; i < 42; ++i)
        {
            const std::uint32_t seed = static_cast<std::uint32_t> (i * 97 + 13);
            const float y = py + hashFloat (seed) * ph;
            const float x0 = px + hashFloat (seed + 1u) * pw * 0.65f;
            const float len = (0.15f + hashFloat (seed + 2u) * 0.35f) * pw;
            const bool light = (seed & 1u) == 0u;
            g.setColour ((light ? tSheen() : tShadow()).withAlpha (light ? 0.025f : 0.035f));
            g.drawLine (x0, y, std::min (plate.getRight(), x0 + len), y, std::max (0.6f, 0.8f * s));
        }

        // Authentic weathered edge wear & subtle paint scratches along outer steel margins
        for (int i = 0; i < 88; ++i)
        {
            const std::uint32_t seed = static_cast<std::uint32_t> (i * 193 + 7);
            const int edge = i % 4;
            float sx = px;
            float sy = py;
            if (edge == 0) // top edge margin
            {
                sx = px + hashFloat (seed) * pw;
                sy = py + hashFloat (seed + 1u) * (13.0f * s);
            }
            else if (edge == 1) // bottom edge margin
            {
                sx = px + hashFloat (seed) * pw;
                sy = plate.getBottom() - hashFloat (seed + 1u) * (13.0f * s);
            }
            else if (edge == 2) // left edge margin
            {
                sx = px + hashFloat (seed + 1u) * (15.0f * s);
                sy = py + hashFloat (seed) * ph;
            }
            else // right edge margin
            {
                sx = plate.getRight() - hashFloat (seed + 1u) * (15.0f * s);
                sy = py + hashFloat (seed) * ph;
            }

            const float angle = (hashFloat (seed + 2u) - 0.5f) * 2.4f;
            const float len = (2.0f + hashFloat (seed + 3u) * 7.5f) * s;
            const float ex = sx + std::cos (angle) * len;
            const float ey = sy + std::sin (angle) * len;
            const bool brightWear = (hashU32 (seed + 4u) % 3u) != 0u;
            g.setColour (brightWear ? kCreamSoft.withAlpha (0.08f + hashFloat (seed + 5u) * 0.13f)
                                    : colour::meterTrack.withAlpha (0.16f + hashFloat (seed + 5u) * 0.15f));
            g.drawLine (sx, sy, ex, ey, std::max (0.6f, (0.7f + hashFloat (seed + 6u) * 0.7f) * s));
        }

        // Subtle inner faceplate top highlight and bottom-right metal bevel
        g.setColour (tSheen().withAlpha (0.09f));
        g.drawHorizontalLine (juce::roundToInt (py), px, plate.getRight());
        g.setColour ((tDeep()).withAlpha (0.33f));
        g.drawRect (plate, std::max (1.0f, 1.2f * s));
    }

    void MrDiodeCrushView::drawKnobScaleAndTicks (juce::Graphics& g, int knobIdx, float ox, float oy, float s, bool active) const
    {
        const auto& spec = kKnobSpecs[static_cast<size_t> (knobIdx)];
        const float cx = ox + spec.cx * s;
        const float cy = oy + spec.cy * s;
        const float ringR = 36.5f * s;
        const float innerTickR = 30.0f * s;
        const float alpha = active ? 0.94f : 0.48f;
        const auto ink = kCreamInk.withAlpha (alpha);

        // Parameter title above knob
        const float titleY = (knobIdx < 5 ? 54.0f : 213.0f);
        g.setColour (ink);
        g.setFont (font (std::max (8.0f, 12.2f * s), Weight::medium));
        g.drawFittedText (spec.title, scaledRect (ox, oy, s, spec.cx - 56.0f, titleY, 112.0f, 16.0f),
                          juce::Justification::centred, 1, 0.78f);

        // Thin circular outer scale ring around every knob (matching reference image)
        g.setColour (ink.withAlpha (alpha * 0.78f));
        g.drawEllipse (cx - ringR, cy - ringR, ringR * 2.0f, ringR * 2.0f, std::max (0.9f, 1.15f * s));

        if (spec.stepped)
        {
            const float startRad = spec.startDeg * kDegToRad;
            const float endRad = spec.endDeg * kDegToRad;
            const int count = spec.stepCount;
            const int selectedStep = knobs[static_cast<size_t> (knobIdx)] != nullptr
                                   ? juce::roundToInt (knobs[static_cast<size_t> (knobIdx)]->getValue())
                                   : juce::roundToInt (spec.defaultVal);

            for (int step = 0; step < count; ++step)
            {
                const float frac = count > 1 ? static_cast<float> (step) / static_cast<float> (count - 1) : 0.0f;
                const float angle = startRad + frac * (endRad - startRad);
                const float sinA = std::sin (angle);
                const float cosA = std::cos (angle);

                // Radial tick inward from outer ring
                const float x1 = cx + innerTickR * sinA;
                const float y1 = cy - innerTickR * cosA;
                const float x2 = cx + ringR * sinA;
                const float y2 = cy - ringR * cosA;
                const bool isSel = (step == selectedStep);
                g.setColour (isSel && active ? tSheen() : ink);
                g.drawLine (x1, y1, x2, y2, std::max (1.0f, (isSel ? 1.8f : 1.3f) * s));

                // Exact stepped radial label
                const char* stepLbl = "";
                if (knobIdx == kRatioIdx && step < static_cast<int> (kRatioStepLabels.size()))
                    stepLbl = kRatioStepLabels[static_cast<size_t> (step)];
                else if (knobIdx == kAttackIdx && step < static_cast<int> (kAttackStepLabels.size()))
                    stepLbl = kAttackStepLabels[static_cast<size_t> (step)];
                else if (knobIdx == kReleaseIdx && step < static_cast<int> (kReleaseStepLabels.size()))
                    stepLbl = kReleaseStepLabels[static_cast<size_t> (step)];

                if (s >= 0.52f)
                {
                    const float deg = spec.startDeg + frac * (spec.endDeg - spec.startDeg);
                    const float labelR = (std::abs (deg) < 5.0f) ? 45.5f * s : 43.0f * s;
                    const float lx = cx + labelR * sinA;
                    const float ly = cy - labelR * cosA;
                    const float boxW = 34.0f * s;
                    const float boxH = 13.0f * s;

                    juce::Rectangle<float> lblBox;
                    juce::Justification just = juce::Justification::centred;
                    if (deg < -10.0f)
                    {
                        just = juce::Justification::centredRight;
                        lblBox = { lx - boxW + (deg > -40.0f ? 4.0f * s : 1.0f * s), ly - boxH * 0.5f, boxW, boxH };
                    }
                    else if (deg > 10.0f)
                    {
                        just = juce::Justification::centredLeft;
                        lblBox = { lx - (deg < 40.0f ? 4.0f * s : 1.0f * s), ly - boxH * 0.5f, boxW, boxH };
                    }
                    else
                    {
                        just = juce::Justification::centred;
                        lblBox = { lx - boxW * 0.5f, ly - boxH * 0.55f, boxW, boxH };
                    }

                    g.setColour (isSel && active ? tSheen() : ink);
                    g.setFont (font (std::max (6.8f, 10.2f * s), isSel ? Weight::semibold : Weight::medium));
                    g.drawFittedText (stepLbl, lblBox.toNearestInt(), just, 1, 0.72f);
                }
            }
        }
        else
        {
            // Continuous 11-tick radial dial (-135 deg to +135 deg)
            const float startRad = spec.startDeg * kDegToRad;
            const float endRad = spec.endDeg * kDegToRad;
            constexpr int kTicks = 11;
            for (int t = 0; t < kTicks; ++t)
            {
                const float frac = static_cast<float> (t) / static_cast<float> (kTicks - 1);
                const float angle = startRad + frac * (endRad - startRad);
                const float sinA = std::sin (angle);
                const float cosA = std::cos (angle);
                const bool major = (t == 0 || t == kTicks - 1 || t == kTicks / 2);
                const float rIn = major ? (innerTickR - 1.2f * s) : (innerTickR + 1.2f * s);
                g.setColour (ink.withAlpha (alpha * (major ? 0.95f : 0.75f)));
                g.drawLine (cx + rIn * sinA, cy - rIn * cosA,
                            cx + ringR * sinA, cy - ringR * cosA,
                            std::max (0.9f, (major ? 1.45f : 1.1f) * s));
            }

            // Min / Max bottom endpoint labels (-64/0, off/200, 0/25, dry/wet)
            if (s >= 0.52f && spec.minLabel != nullptr && spec.maxLabel != nullptr)
            {
                const float labelY = (knobIdx < 5 ? 174.0f : 320.0f);
                g.setColour (ink);
                g.setFont (font (std::max (7.0f, 10.8f * s), Weight::medium));
                g.drawFittedText (spec.minLabel, scaledRect (ox, oy, s, spec.cx - 46.0f, labelY, 34.0f, 15.0f),
                                  juce::Justification::centredRight, 1, 0.75f);
                g.drawFittedText (spec.maxLabel, scaledRect (ox, oy, s, spec.cx + 12.0f, labelY, 34.0f, 15.0f),
                                  juce::Justification::centredLeft, 1, 0.75f);
            }
        }

        // Live floating value readout pill when hovering or dragging this knob
        if (knobs[static_cast<size_t> (knobIdx)] != nullptr && knobs[static_cast<size_t> (knobIdx)]->isHoveredOrDragging())
        {
            const auto text = formatParamValue (knobIdx, knobs[static_cast<size_t> (knobIdx)]->getValue());
            const float pillY = (knobIdx < 5 ? 176.0f : 324.0f);
            const auto pill = scaledRectF (ox, oy, s, spec.cx - 33.0f, pillY, 66.0f, 16.0f);
            g.setColour ((colour::meterTrack).withAlpha (0.93f));
            g.fillRoundedRectangle (pill, 3.0f * s);
            g.setColour (kCreamInk.withAlpha (0.75f));
            g.drawRoundedRectangle (pill, 3.0f * s, std::max (0.8f, 1.0f * s));
            g.setColour (kCreamInk);
            g.setFont (monoFont (std::max (7.2f, 9.8f * s)));
            g.drawFittedText (text, pill.toNearestInt().reduced (2, 0), juce::Justification::centred, 1, 0.75f);
        }
    }

    void MrDiodeCrushView::drawVuMeter (juce::Graphics& g, juce::Rectangle<float> bounds, float s, bool active) const
    {
        // Outer drop shadow behind dark bakelite VU meter bezel
        g.setColour ((tDeep()).withAlpha (0.52f));
        g.fillRoundedRectangle (bounds.translated (0.0f, 3.0f * s), 3.0f * s);

        // Dark charcoal-brown bakelite bezel body
        juce::ColourGradient bezelGrad (kVuBezelHi, bounds.getX(), bounds.getY(),
                                        kVuBezelLo, bounds.getX(), bounds.getBottom(), false);
        bezelGrad.addColour (0.25, kVuBezelMid);
        g.setGradientFill (bezelGrad);
        g.fillRoundedRectangle (bounds, 2.5f * s);

        // Subtle outer chamfer bevel highlight & dark border
        g.setColour (tCtrl());
        g.drawLine (bounds.getX() + 1.5f * s, bounds.getY() + 0.8f * s,
                    bounds.getRight() - 1.5f * s, bounds.getY() + 0.8f * s, std::max (0.8f, 1.0f * s));
        g.setColour (tDeep());
        g.drawRoundedRectangle (bounds, 2.5f * s, std::max (1.0f, 1.25f * s));

        // Upper recessed VU meter window
        const float inset = 10.0f * s;
        const float winH = bounds.getHeight() * 0.59f;
        const juce::Rectangle<float> win (bounds.getX() + inset, bounds.getY() + inset,
                                          bounds.getWidth() - inset * 2.0f, winH);

        // Inner beveled window frame (dark top recess, warm light bottom lip matching reference)
        const auto winFrame = win.expanded (2.2f * s);
        g.setColour (tDeep());
        g.fillRect (winFrame);
        g.setColour (tCtrlHov());
        g.drawLine (winFrame.getX(), winFrame.getBottom(), winFrame.getRight(), winFrame.getBottom(), std::max (1.0f, 1.4f * s));
        g.drawLine (winFrame.getRight(), winFrame.getY(), winFrame.getRight(), winFrame.getBottom(), std::max (0.8f, 1.0f * s));

        // Dark charcoal dial face with subtle warm interior gradient
        {
            juce::Graphics::ScopedSaveState clipSave (g);
            g.reduceClipRegion (win.toNearestInt());

            juce::ColourGradient faceGrad (active ? kVuFaceTop : kVuFaceTop.darker (0.28f), win.getCentreX(), win.getY(),
                                           active ? kVuFaceBot : kVuFaceBot.darker (0.28f), win.getCentreX(), win.getBottom(), false);
            g.setGradientFill (faceGrad);
            g.fillRect (win);

            // Soft top glass sheen
            juce::ColourGradient glass ((tText()).withAlpha (0.08f), win.getX(), win.getY(),
                                        tClear(), win.getX(), win.getY() + win.getHeight() * 0.45f, false);
            g.setGradientFill (glass);
            g.fillRect (win);

            // Pivot geometry: needle sweeps left (0 dB) to right (20 dB)
            const float px = win.getCentreX();
            const float py = win.getBottom() + win.getHeight() * 0.30f;
            const float tickOuterR = win.getHeight() * 0.90f;
            const float tickInnerR = win.getHeight() * 0.77f;
            const float labelR     = win.getHeight() * 1.02f;
            constexpr float kStartDeg = -37.0f;
            constexpr float kEndDeg   =  37.0f;

            const auto scaleCol = active ? kCreamInk : kCreamSoft.withAlpha (0.45f);

            // Major & minor dB compression scale marks: 0, 4, 8, 12, 16, 20 dB
            for (int db = 0; db <= 20; db += 2)
            {
                const float norm = static_cast<float> (db) / 20.0f;
                const float angle = (kStartDeg + norm * (kEndDeg - kStartDeg)) * kDegToRad;
                const float sinA = std::sin (angle);
                const float cosA = std::cos (angle);
                const bool major = (db % 4) == 0;

                const float rIn = major ? tickInnerR : (tickInnerR + (tickOuterR - tickInnerR) * 0.42f);
                g.setColour (scaleCol.withAlpha (major ? 0.92f : 0.48f));
                g.drawLine (px + rIn * sinA, py - rIn * cosA,
                            px + tickOuterR * sinA, py - tickOuterR * cosA,
                            std::max (0.8f, (major ? 1.3f : 0.85f) * s));

                if (major && s >= 0.55f)
                {
                    const float lx = px + labelR * sinA;
                    const float ly = py - labelR * cosA;
                    g.setColour (scaleCol);
                    g.setFont (font (std::max (6.2f, 8.6f * s), Weight::medium));
                    g.drawFittedText (juce::String (db),
                                      juce::Rectangle<int> (juce::roundToInt (lx - 11.0f * s), juce::roundToInt (ly - 6.0f * s),
                                                            std::max (1, juce::roundToInt (22.0f * s)), std::max (1, juce::roundToInt (12.0f * s))),
                                      juce::Justification::centred, 1, 0.7f);
                }
            }

            // "dB" / "COMPRESSION" vintage dial caption
            g.setColour (scaleCol.withAlpha (active ? 0.85f : 0.42f));
            g.setFont (font (std::max (6.5f, 8.8f * s), Weight::semibold));
            g.drawFittedText ("dB",
                              juce::Rectangle<int> (juce::roundToInt (win.getX()), juce::roundToInt (win.getBottom() - 32.0f * s),
                                                    std::max (1, juce::roundToInt (win.getWidth())), std::max (1, juce::roundToInt (12.0f * s))),
                              juce::Justification::centred, 1);
            g.setFont (font (std::max (6.0f, 7.6f * s), Weight::semibold));
            g.drawFittedText ("COMPRESSION",
                              juce::Rectangle<int> (juce::roundToInt (win.getX() + 4.0f * s), juce::roundToInt (win.getBottom() - 20.0f * s),
                                                    std::max (1, juce::roundToInt (win.getWidth() - 8.0f * s)), std::max (1, juce::roundToInt (12.0f * s))),
                              juce::Justification::centred, 1, 0.72f);

            // Crisp white VU needle with soft drop shadow
            const float displayedDb = active ? std::clamp (vuReductionDb, 0.0f, 20.0f) : 0.0f;
            const float needleNorm = displayedDb / 20.0f;
            const float needleAngle = (kStartDeg + needleNorm * (kEndDeg - kStartDeg)) * kDegToRad;
            const float sinN = std::sin (needleAngle);
            const float cosN = std::cos (needleAngle);
            const float tipR = tickOuterR + 3.5f * s;
            const float tipX = px + tipR * sinN;
            const float tipY = py - tipR * cosN;

            // Needle shadow
            g.setColour ((tDeep()).withAlpha (0.47f));
            g.drawLine (px + 1.5f * s, py + 1.5f * s, tipX + 1.5f * s, tipY + 1.5f * s, std::max (1.2f, 1.8f * s));

            // Tapered white needle
            juce::Path needle;
            const float perpX = cosN;
            const float perpY = sinN;
            const float baseHalfW = std::max (1.1f, 1.6f * s);
            const float tipHalfW  = std::max (0.45f, 0.65f * s);
            needle.startNewSubPath (px - perpX * baseHalfW, py - perpY * baseHalfW);
            needle.lineTo (tipX - perpX * tipHalfW, tipY - perpY * tipHalfW);
            needle.lineTo (tipX + perpX * tipHalfW, tipY + perpY * tipHalfW);
            needle.lineTo (px + perpX * baseHalfW, py + perpY * baseHalfW);
            needle.closeSubPath();
            g.setColour (active ? tText() : tTextDim());
            g.fillPath (needle);

            // Inner window vignette shadow
            g.setColour ((tDeep()).withAlpha (0.33f));
            g.drawRect (win, std::max (1.0f, 1.4f * s));
        }

        // Bottom recessed slotted zero-adjustment screw on lower bezel
        const float screwCx = bounds.getCentreX();
        const float screwCy = win.getBottom() + (bounds.getBottom() - win.getBottom()) * 0.52f;
        const float screwR = 7.4f * s;

        g.setColour (tDeep());
        g.fillEllipse (screwCx - screwR - 1.2f * s, screwCy - screwR - 1.2f * s,
                       (screwR + 1.2f * s) * 2.0f, (screwR + 1.2f * s) * 2.0f);

        juce::ColourGradient screwGrad (tCtrl(), screwCx - screwR * 0.5f, screwCy - screwR * 0.5f,
                                        colour::meterTrack, screwCx + screwR * 0.6f, screwCy + screwR * 0.6f, false);
        g.setGradientFill (screwGrad);
        g.fillEllipse (screwCx - screwR, screwCy - screwR, screwR * 2.0f, screwR * 2.0f);

        // Diagonal screw slot
        const float slotD = screwR * 0.68f;
        g.setColour (tDeep());
        g.drawLine (screwCx - slotD, screwCy + slotD * 0.65f, screwCx + slotD, screwCy - slotD * 0.65f, std::max (1.2f, 1.8f * s));
        g.setColour ((tText()).withAlpha (0.20f));
        g.drawLine (screwCx - slotD, screwCy + slotD * 0.65f + 1.0f * s, screwCx + slotD, screwCy - slotD * 0.65f + 1.0f * s, std::max (0.7f, 0.9f * s));
    }

    // -----------------------------------------------------------------------------------------
    // Paint & Resized
    // -----------------------------------------------------------------------------------------
    void MrDiodeCrushView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);

        const float s = currentScale();
        const float drawW = static_cast<float> (baseWidth) * s;
        const float drawH = static_cast<float> (baseHeight) * s;
        const float ox = (static_cast<float> (getWidth()) - drawW) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - drawH) * 0.5f;
        const bool active = isEffectActive();

        // 1. Top DAW Header Bar (y: 0..34)
        const auto headerBar = scaledRectF (ox, oy, s, 0.0f, 0.0f, static_cast<float> (baseWidth), 34.0f);
        g.setColour (colour::raised);
        g.fillRect (headerBar);
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (oy + 34.0f * s), ox, ox + drawW);

        // Subtle vertical dividers in header bar
        g.setColour (colour::line);
        g.drawVerticalLine (juce::roundToInt (ox + 412.0f * s), oy + 7.0f * s, oy + 27.0f * s);
        g.drawVerticalLine (juce::roundToInt (ox + 536.0f * s), oy + 7.0f * s, oy + 27.0f * s);

        // Live GR readout OR live % zoom badge while dragging corner resize handle
        const auto badgeRect = scaledRectF (ox, oy, s, 544.0f, 7.0f, 76.0f, 20.0f);
        if (draggingScale)
        {
            g.setColour (colour::accent);
            g.fillRoundedRectangle (badgeRect, std::max (2.0f, 3.5f * s));
            g.setColour (colour::onAccent);
            g.setFont (monoFont (std::max (7.5f, 10.5f * s)));
            g.drawFittedText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                              badgeRect.toNearestInt(), juce::Justification::centred, 1);
        }
        else
        {
            g.setColour (colour::canvas.withAlpha (0.7f));
            g.fillRoundedRectangle (badgeRect, std::max (2.0f, 3.5f * s));
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (badgeRect, std::max (2.0f, 3.5f * s), 1.0f);
            const juce::String grText = active
                ? (juce::String (vuReductionDb > 0.05f ? "GR -" : "GR ") + juce::String (vuReductionDb, 1) + " dB")
                : juce::String ("BYPASSED");
            g.setColour (active ? (vuReductionDb > 0.2f ? kDirtyGold : colour::textDim) : colour::textFaint);
            g.setFont (monoFont (std::max (7.0f, 9.6f * s)));
            g.drawFittedText (grText, badgeRect.toNearestInt().reduced (2, 0), juce::Justification::centred, 1, 0.72f);
        }

        // 2. Weathered Slate-Blue Vintage Steel Faceplate (y: 34..360)
        const auto faceplate = scaledRectF (ox, oy, s, 0.0f, 34.0f, static_cast<float> (baseWidth), 326.0f);
        drawFaceplateTexture (g, faceplate, s);

        // 3. Crisp Cream/Off-White Technical Border Boxes
        const float boxStroke = std::max (1.2f, 2.2f * s);
        const auto borderCol = kCreamInk.withAlpha (active ? 0.90f : 0.50f);
        g.setColour (borderCol);
        g.drawRect (scaledRectF (ox, oy, s, 18.0f, 48.0f, 684.0f, 148.0f), boxStroke);
        g.drawRect (scaledRectF (ox, oy, s, 18.0f, 206.0f, 396.0f, 140.0f), boxStroke);

        // 4. Radial Scales, Ticks, Titles & Live Hover Readouts for all 7 Knobs
        for (int i = 0; i < static_cast<int> (kKnobSpecs.size()); ++i)
            drawKnobScaleAndTicks (g, i, ox, oy, s, active);

        // "power" title above the illuminated red square switch
        g.setColour (kCreamInk.withAlpha (active ? 0.94f : 0.56f));
        g.setFont (font (std::max (8.0f, 12.2f * s), Weight::medium));
        g.drawFittedText ("power", scaledRect (ox, oy, s, 310.0f, 213.0f, 76.0f, 16.0f),
                          juce::Justification::centred, 1, 0.78f);

        // 5. Bottom-Right Vintage Silkscreen Branding (x: 422..552, y: 206..346)
        {
            const float brandAlpha = active ? 0.94f : 0.55f;

            // Subtle "Mr Music Studio" badge
            const auto studioBadge = scaledRectF (ox, oy, s, 438.0f, 218.0f, 98.0f, 16.0f);
            g.setColour (kCreamSoft.withAlpha (brandAlpha * 0.30f));
            g.drawRoundedRectangle (studioBadge, 2.5f * s, std::max (0.7f, 0.9f * s));
            g.setColour (kCreamSoft.withAlpha (brandAlpha * 0.78f));
            g.setFont (font (std::max (6.2f, 8.2f * s), Weight::semibold));
            g.drawFittedText ("Mr Music Studio", studioBadge.toNearestInt().reduced (2, 0),
                              juce::Justification::centred, 1, 0.75f);

            // Stacked Vintage Nameplate: "Mr Di-ODECrush"
            g.setColour (kCreamInk.withAlpha (brandAlpha));
            g.setFont (font (std::max (10.5f, 19.5f * s), Weight::semibold));
            g.drawFittedText ("Mr Di-ODECrush", scaledRect (ox, oy, s, 422.0f, 250.0f, 130.0f, 28.0f),
                              juce::Justification::centred, 1, 0.72f);

            // Subtitle: "Versatile Diode-Bridge Compressor!"
            g.setColour (kCreamSoft.withAlpha (brandAlpha * 0.90f));
            g.setFont (font (std::max (6.8f, 9.8f * s), Weight::medium));
            g.drawFittedText ("Versatile Diode-Bridge\nCompressor!", scaledRect (ox, oy, s, 422.0f, 282.0f, 130.0f, 34.0f),
                              juce::Justification::centred, 2, 0.78f);

            // Decorative vintage silkscreen hairline rule
            g.setColour (kCreamSoft.withAlpha (brandAlpha * 0.35f));
            g.drawHorizontalLine (juce::roundToInt (oy + 324.0f * s), ox + 456.0f * s, ox + 518.0f * s);
        }

        // 6. Classic Dark-Bezel dB COMPRESSION VU Meter (x: 558..702, y: 206..346)
        drawVuMeter (g, scaledRectF (ox, oy, s, 558.0f, 206.0f, 144.0f, 140.0f), s, active);
    }

    void MrDiodeCrushView::resized()
    {
        const float s = currentScale();
        const float drawW = static_cast<float> (baseWidth) * s;
        const float drawH = static_cast<float> (baseHeight) * s;
        const float ox = (static_cast<float> (getWidth()) - drawW) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - drawH) * 0.5f;

        // Top DAW Header Bar controls (y: 5..29, h: 24)
        prevPresetButton->setBounds     (scaledRect (ox, oy, s,   8.0f, 5.0f,  22.0f, 24.0f));
        presetMenuButton->setBounds     (scaledRect (ox, oy, s,  32.0f, 5.0f, 184.0f, 24.0f));
        nextPresetButton->setBounds     (scaledRect (ox, oy, s, 218.0f, 5.0f,  22.0f, 24.0f));
        savePresetButton->setBounds     (scaledRect (ox, oy, s, 246.0f, 5.0f,  42.0f, 24.0f));
        deletePresetButton->setBounds   (scaledRect (ox, oy, s, 292.0f, 5.0f,  38.0f, 24.0f));
        browserPresetsButton->setBounds (scaledRect (ox, oy, s, 336.0f, 5.0f,  66.0f, 24.0f));

        abSlotAButton->setBounds        (scaledRect (ox, oy, s, 422.0f, 5.0f,  26.0f, 24.0f));
        abSlotBButton->setBounds        (scaledRect (ox, oy, s, 450.0f, 5.0f,  26.0f, 24.0f));
        abCopyButton->setBounds         (scaledRect (ox, oy, s, 480.0f, 5.0f,  52.0f, 24.0f));

        hostBypassButton.setBounds      (scaledRect (ox, oy, s, 628.0f, 6.0f,  84.0f, 22.0f));

        // 7 Custom Vintage Knobs (outer hitbox 66x66 centered at cx, cy -> outer skirt diameter ~60 px)
        constexpr float kKnobBox = 66.0f;
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            const auto& sp = kKnobSpecs[i];
            knobs[i]->setBounds (scaledRect (ox, oy, s, sp.cx - kKnobBox * 0.5f, sp.cy - kKnobBox * 0.5f, kKnobBox, kKnobBox));
        }

        // Illuminated Red Square POWER Switch (58x58 centered at 348, 284)
        powerSwitch->setBounds (scaledRect (ox, oy, s, 348.0f - 29.0f, 284.0f - 29.0f, 58.0f, 58.0f));

        // Bottom-Right Corner Resize Handle
        const int grip = std::max (14, juce::roundToInt (18.0f * s));
        resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
    }
}
