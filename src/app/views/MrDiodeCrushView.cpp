#include "MrDiodeCrushView.h"

#include "EffectEditor.h"
#include "EffectPresetView.h"
#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../ThemeManager.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/MrDiodeCrush.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr float kPi = juce::MathConstants<float>::pi;
        constexpr float kDegToRad = kPi / 180.0f;

        // Exact parameter indices & string IDs from ms::dsp::mrDiodeCrush
        constexpr int kRatioIdx      = dsp::mrDiodeCrush::ratioIndex;       // 0
        constexpr int kThresholdIdx  = dsp::mrDiodeCrush::thresholdIndex;   // 1
        constexpr int kAttackIdx     = dsp::mrDiodeCrush::attackIndex;      // 2
        constexpr int kReleaseIdx    = dsp::mrDiodeCrush::releaseIndex;     // 3
        constexpr int kScFilterIdx   = dsp::mrDiodeCrush::scFilterIndex;    // 4
        constexpr int kMakeupGainIdx = dsp::mrDiodeCrush::makeupGainIndex;  // 5
        constexpr int kMixIdx        = dsp::mrDiodeCrush::mixIndex;         // 6
        constexpr int kPowerIdx      = dsp::mrDiodeCrush::powerIndex;       // 7

        constexpr float kDesignW = 1080.0f;
        constexpr float kDesignH = 540.0f;
        constexpr float kDialStartDeg = -139.0f;
        constexpr float kDialEndDeg   =  139.0f;
        constexpr float kDialSweepDeg =  278.0f;

        [[nodiscard]] juce::String utf8ArrowRight() { return juce::String::fromUTF8 ("\xE2\x86\x92"); }
        [[nodiscard]] juce::String utf8Middot()     { return juce::String::fromUTF8 ("\xC2\xB7"); }
        [[nodiscard]] juce::String utf8Minus()      { return juce::String::fromUTF8 ("\xE2\x88\x92"); }

        struct KnobSpec
        {
            const char* paramId;
            const char* label;
            const char* tooltip;
            double minVal;
            double maxVal;
            double defaultVal;
            bool stepped;
            int stepCount;
            bool logarithmic;
            bool largeUpper;
            float cx;
            float cy;
            float faceR;
            float readoutY;
        };

        // Indexed 0..6 matching ParamSpec 0..6 (ratio..mix); visual geometry matches 1080x540 design canvas
        constexpr std::array<KnobSpec, 7> kKnobSpecs {{
            { "ratio",       "Ratio",       "Compression ratio: 1.5:1, 2:1, 3:1, 4:1, or 6:1 (double-click resets)",
              0.0,   4.0,   2.0, true,  5, false, false, 124.0f, 401.0f, 29.0f, 458.0f },
            { "threshold",   "Threshold",   "Compression threshold: -64 to 0 dB (Shift-drag for fine, double-click resets)",
              -64.0, 0.0, -12.0, false, 0, false, true,  167.0f, 188.0f, 52.0f, 279.0f },
            { "attack",      "Attack",      "Stepped diode-bridge attack: 0.1, 1, 10, or 30 ms (double-click resets)",
              0.0,   3.0,   2.0, true,  4, false, false, 332.0f, 401.0f, 29.0f, 458.0f },
            { "release",     "Recovery",    "Stepped release / dual-stage Auto recovery: 100..1500 ms, Auto 1, Auto 2",
              0.0,   5.0,   4.0, true,  6, false, false, 540.0f, 401.0f, 29.0f, 458.0f },
            { "sc_filter",   "SC Filter",   "Detector-only sidechain HPF: Off (<= 10.5 Hz) to 200 Hz logarithmic",
              10.0, 200.0, 10.0, false, 0, true,  false, 748.0f, 401.0f, 29.0f, 458.0f },
            { "makeup_gain", "Makeup Gain", "Clean post-compression makeup gain: 0 to +25 dB (Shift-drag for fine)",
              0.0,  25.0,   0.0, false, 0, false, true,  913.0f, 188.0f, 52.0f, 279.0f },
            { "mix",         "Mix",         "Parallel dry/wet blend: 0% Dry to 100% Wet (0-sample latency aligned)",
              0.0,   1.0,   1.0, false, 0, false, false, 956.0f, 401.0f, 29.0f, 458.0f }
        }};

        constexpr std::array<const char*, 5> kRatioStepLabels   { "1.5", "2", "3", "4", "6" };
        constexpr std::array<const char*, 5> kRatioFullLabels   { "1.5:1", "2:1", "3:1", "4:1", "6:1" };
        constexpr std::array<const char*, 4> kAttackStepLabels  { "0.1", "1", "10", "30" };
        constexpr std::array<const char*, 4> kAttackFullLabels  { "0.1 ms", "1 ms", "10 ms", "30 ms" };
        constexpr std::array<const char*, 6> kReleaseStepLabels { "100", "400", "800", "1500", "A1", "A2" };
        constexpr std::array<const char*, 6> kReleaseFullLabels { "100 ms", "400 ms", "800 ms", "1500 ms", "Auto 1", "Auto 2" };

        // Pure token-derived palette helpers (ZERO hardcoded hex or colour literals)
        [[nodiscard]] bool isHighContrast() noexcept { return currentLook().id == "high-contrast"; }
        [[nodiscard]] juce::Colour hairlineCol() noexcept { return colour::panel.interpolatedWith (colour::text, 0.17f); }
        [[nodiscard]] juce::Colour strokeCol() noexcept   { return colour::panel.interpolatedWith (colour::text, 0.26f); }
        [[nodiscard]] juce::Colour ringTrackCol() noexcept { return colour::panel.interpolatedWith (colour::text, 0.23f); }
        [[nodiscard]] juce::Colour minorTickCol() noexcept { return colour::panel.interpolatedWith (colour::text, 0.42f); }
        [[nodiscard]] juce::Colour dialBaseCol() noexcept  { return colour::control.interpolatedWith (colour::text, currentLook().dark ? 0.035f : -0.02f); }
        [[nodiscard]] juce::Colour shadeCol() noexcept
        {
            return currentLook().dark
                ? colour::canvas.interpolatedWith (colour::onContent, 0.65f).darker (0.45f)
                : colour::onContent.withAlpha (0.48f);
        }
        [[nodiscard]] juce::Colour brightSpecularCol() noexcept { return colour::pianoWhite.brighter (0.85f); }
        [[nodiscard]] juce::Colour readoutBgCol() noexcept { return currentLook().dark ? colour::meterTrack : colour::canvas; }

        [[nodiscard]] float readEffectParam (const model::Effect& e, const char* id, float fallback)
        {
            if (const auto it = e.params.find (id); it != e.params.end() && std::isfinite (it->second))
                return it->second;
            return fallback;
        }

        [[nodiscard]] juce::Point<float> polarPoint (float cx, float cy, float r, float degFromTop) noexcept
        {
            const float rad = degFromTop * kDegToRad;
            return { cx + r * std::sin (rad), cy - r * std::cos (rad) };
        }

        [[nodiscard]] bool parseNumericInput (const juce::String& raw, double& outVal)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            s = s.replace ("db", "").replace ("hz", "").replace ("ms", "").replace ("%", "").replace ("+", "").trim();
            if (s.isEmpty())
                return false;
            const std::string utf = s.toStdString();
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

        // Static dialog tracker for non-modal Help window
        juce::Component::SafePointer<juce::DialogWindow>& diodeCrushHelpWindow()
        {
            static juce::Component::SafePointer<juce::DialogWindow> w;
            return w;
        }

        struct BuiltInHelpPanel final : public juce::Component
        {
            explicit BuiltInHelpPanel (const model::guides::Guide* guide)
            {
                if (guide != nullptr)
                {
                    titleText = juce::String::fromUTF8 (guide->title.c_str());
                    bodyText = juce::String::fromUTF8 (guide->summary.c_str()) + "\n\n";
                    for (size_t i = 0; i < guide->steps.size(); ++i)
                    {
                        bodyText += juce::String (static_cast<int> (i + 1)) + ". "
                                  + juce::String::fromUTF8 (guide->steps[i].title.c_str()) + "\n"
                                  + juce::String::fromUTF8 (guide->steps[i].body.c_str()) + "\n\n";
                    }
                }
                else
                {
                    titleText = "Mr Di-ODECrush " + utf8Middot() + " Diode-bridge compressor";
                    bodyText =
                        "Controls & Signal Flow\n"
                        "  Threshold (-64 to 0 dB): Sets the level where diode-bridge compression engages.\n"
                        "  Makeup Gain (0 to +25 dB): Clean post-compression output level adjustment.\n"
                        "  Ratio (1.5:1, 2:1, 3:1, 4:1, 6:1): Stepped compression slope.\n"
                        "  Attack (0.1, 1, 10, 30 ms): Stepped transient clamp speed.\n"
                        "  Recovery (100, 400, 800, 1500 ms, Auto 1, Auto 2): Fixed or dual-stage program-dependent release.\n"
                        "  SC Filter (Off / 10 to 200 Hz, log): Internal 12 dB/oct Butterworth sidechain high-pass filter.\n"
                        "    Off through 10.5 Hz inclusive. Affects the detector only, never the audible signal path.\n"
                        "  Mix (0% Dry to 100% Wet): Phase-coherent parallel blend (0-sample latency).\n"
                        "  Active switch: Unified host bypass and power control.\n\n"
                        "Editing & Shortcuts\n"
                        "  Drag dials vertically; hold Shift for fine adjustment.\n"
                        "  Mouse wheel or Arrow keys adjust focused dials (Shift for fine, Home/End for limits).\n"
                        "  Double-click or press Delete on a dial to reset to its default value.\n"
                        "  Click or press Enter on any value pill to type an exact value or pick a stepped option.\n"
                        "  Press Escape to cancel an active drag or value edit without changing parameters.\n"
                        "  Use A / B and the directional copy button to compare settings, and Controls to inspect all 8 parameters.";
                }

                editor.setMultiLine (true);
                editor.setReadOnly (true);
                editor.setScrollbarsShown (true);
                editor.setCaretVisible (false);
                editor.setColour (juce::TextEditor::backgroundColourId, colour::canvas);
                editor.setColour (juce::TextEditor::textColourId, colour::text);
                editor.setColour (juce::TextEditor::outlineColourId, hairlineCol());
                editor.setFont (font (13.0f, Weight::regular));
                editor.setText (bodyText, false);
                addAndMakeVisible (editor);
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::panel);
                g.setColour (colour::text);
                g.setFont (font (16.0f, Weight::semibold));
                g.drawFittedText (titleText, getLocalBounds().reduced (16, 12).removeFromTop (24),
                                  juce::Justification::centredLeft, 1);
            }

            void resized() override
            {
                editor.setBounds (getLocalBounds().reduced (16, 14).withTrimmedTop (32));
            }

            juce::String titleText;
            juce::String bodyText;
            juce::TextEditor editor;
        };
    }

    // -----------------------------------------------------------------------------------------
    // v5.1 Tactile Metallic Rotary Dial (278 deg sweep, arc + dot, drag/Shift/wheel/keyboard)
    // -----------------------------------------------------------------------------------------
    struct MrDiodeCrushView::RotaryDial final : public juce::Component, public juce::SettableTooltipClient
    {
        RotaryDial (MrDiodeCrushView& o, int idx, const KnobSpec& spec)
            : owner (o), knobIdx (idx), layout (spec), value (spec.defaultVal)
        {
            setWantsKeyboardFocus (true);
            setTitle (spec.label);
            setTooltip (spec.tooltip);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            setRepaintsOnMouseActivity (true);
        }

        [[nodiscard]] double getValue() const noexcept { return value; }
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

        [[nodiscard]] float currentAngleDeg() const noexcept
        {
            return kDialStartDeg + static_cast<float> (normalized()) * kDialSweepDeg;
        }

        void paint (juce::Graphics& g) override
        {
            const auto area = getLocalBounds().toFloat();
            const float cx = area.getCentreX();
            const float cy = area.getCentreY();
            const float side = std::min (area.getWidth(), area.getHeight());
            // Bounds are sized to (faceR + 10) * 2 so faceR = side * faceRatio
            const float faceR = layout.largeUpper ? (side * (52.0f / 124.0f)) : (side * (29.0f / 76.0f));
            const float u = faceR / layout.faceR;
            const bool active = owner.isEffectActive();
            const auto& lk = currentLook();

            const juce::Colour accentCol = active ? colour::accent : colour::textDim;
            const juce::Colour dial = dialBaseCol();
            const juce::Colour shade = shadeCol();
            const juce::Colour hiSpec = brightSpecularCol();

            const float startRad = kDialStartDeg * kDegToRad;
            const float endRad   = kDialEndDeg * kDegToRad;
            const float posDeg   = currentAngleDeg();
            const float posRad   = posDeg * kDegToRad;

            // 1. Track arc and active accent arc (radius = faceR + 4*u)
            const float arcR = faceR + 4.0f * u;
            const float arcStroke = std::max (1.8f, (layout.largeUpper ? 4.7f : 3.6f) * u);
            {
                juce::Path track;
                track.addCentredArc (cx, cy, arcR, arcR, 0.0f, startRad, endRad, true);
                g.setColour (ringTrackCol());
                g.strokePath (track, juce::PathStrokeType (arcStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            if (std::abs (posDeg - kDialStartDeg) > 0.05f)
            {
                juce::Path valArc;
                valArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, startRad, posRad, true);
                g.setColour (accentCol);
                g.strokePath (valArc, juce::PathStrokeType (arcStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // 2. Cast shadow below dial
            {
                const float shR = faceR + 2.0f * u;
                const float shCy = cy + 4.0f * u;
                juce::ColourGradient shGrad (shade.withAlpha (lk.dark ? 0.85f : 0.25f), cx, shCy,
                                             shade.withAlpha (0.0f), cx + shR, shCy, true);
                shGrad.addColour (0.5, shade.withAlpha (lk.dark ? 0.45f : 0.12f));
                g.setGradientFill (shGrad);
                g.fillEllipse (cx - shR, shCy - shR, shR * 2.0f, shR * 2.0f);
            }

            // 3. Dark outer collar (r = faceR)
            g.setColour (lk.dark ? shade : colour::lineStrong);
            g.fillEllipse (cx - faceR, cy - faceR, faceR * 2.0f, faceR * 2.0f);

            // 4. Metallic vertical bevel ring (r = faceR - 2*u)
            const float bevelR = std::max (2.0f, faceR - 2.0f * u);
            {
                juce::ColourGradient bevGrad (dial.interpolatedWith (hiSpec, lk.dark ? 0.40f : 0.55f), cx, cy - bevelR,
                                              dial.interpolatedWith (colour::text, 0.19f), cx, cy + bevelR, false);
                bevGrad.addColour (0.33, dial);
                bevGrad.addColour (0.67, dial.interpolatedWith (shade, lk.dark ? 0.65f : 0.22f));
                g.setGradientFill (bevGrad);
                g.fillEllipse (cx - bevelR, cy - bevelR, bevelR * 2.0f, bevelR * 2.0f);
            }

            // 5. Radial dome face (r = faceR - 5*u)
            const float domeR = std::max (2.0f, faceR - 5.0f * u);
            {
                const float lx = cx - domeR * 0.06f;
                const float ly = cy - domeR * 0.44f;
                const float lr = domeR * 1.48f;
                juce::ColourGradient faceGrad (dial.interpolatedWith (hiSpec, hovering || dragging ? 0.22f : 0.15f), lx, ly,
                                               dial.interpolatedWith (shade, lk.dark ? 0.45f : 0.18f), lx + lr, ly, true);
                faceGrad.addColour (0.5, dial);
                g.setGradientFill (faceGrad);
                g.fillEllipse (cx - domeR, cy - domeR, domeR * 2.0f, domeR * 2.0f);

                g.setColour (dial.interpolatedWith (shade, 0.55f));
                g.drawEllipse (cx - domeR, cy - domeR, domeR * 2.0f, domeR * 2.0f, std::max (0.7f, 1.0f * u));
            }

            // 6. Subtle inner chamfer ring (r = faceR - 7*u)
            const float innerR = std::max (1.5f, faceR - 7.0f * u);
            g.setColour (dial.interpolatedWith (colour::text, 0.12f));
            g.drawEllipse (cx - innerR, cy - innerR, innerR * 2.0f, innerR * 2.0f, std::max (0.6f, 0.8f * u));

            // 7. Pointer notch line on face + endpoint dot on value arc
            {
                const float rIn = (faceR - 5.0f * u) * 0.40f;
                const float rOut = std::max (rIn + 2.0f, faceR - 8.0f * u);
                const auto p0 = polarPoint (cx, cy, rIn, posDeg);
                const auto p1 = polarPoint (cx, cy, rOut, posDeg);
                g.setColour (active ? colour::text : colour::textDim);
                g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (1.6f, (layout.largeUpper ? 3.6f : 2.6f) * u));

                const auto dot = polarPoint (cx, cy, arcR, posDeg);
                const float dotR = std::max (1.8f, (layout.largeUpper ? 3.0f : 2.5f) * u);
                g.setColour (accentCol);
                g.fillEllipse (dot.x - dotR, dot.y - dotR, dotR * 2.0f, dotR * 2.0f);
            }

            // 8. Hover / Keyboard focus ring
            if (hasKeyboardFocus (false) || hovering || dragging)
            {
                const float haloR = arcR + arcStroke * 0.5f + 2.0f * u;
                g.setColour (colour::accent.withAlpha (hasKeyboardFocus (false) ? 0.95f : (dragging ? 0.55f : 0.30f)));
                g.drawEllipse (cx - haloR, cy - haloR, haloR * 2.0f, haloR * 2.0f,
                               hasKeyboardFocus (false) ? std::max (1.4f, 1.8f * u) : std::max (0.9f, 1.1f * u));
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.openReadoutEditor (knobIdx);
                return;
            }
            grabKeyboardFocus();
            dragging = true;
            gestureStarted = false;
            dragStartY = e.getScreenY();
            dragStartNorm = normalized();
            dragStartValue = value;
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
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            if (std::abs (value - layout.defaultVal) > 1.0e-6)
                owner.commitKnobParam (knobIdx, layout.defaultVal, true);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (dragging || std::abs (wheel.deltaY) < 1.0e-5f)
                return;
            const double dir = wheel.deltaY > 0.0f ? 1.0 : -1.0;
            const double next = layout.stepped
                ? (value + dir)
                : fromNormalized (normalized() + dir * (e.mods.isShiftDown() ? 0.008 : 0.035));
            owner.commitKnobParam (knobIdx, next, true);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey && dragging)
            {
                setValue (dragStartValue, gestureStarted);
                if (gestureStarted && onDragEnd)
                    onDragEnd();
                dragging = false;
                gestureStarted = false;
                repaint();
                return true;
            }
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.openReadoutEditor (knobIdx);
                return true;
            }
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                owner.stepKnobByKey (knobIdx, +1, k.getModifiers().isShiftDown());
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.stepKnobByKey (knobIdx, -1, k.getModifiers().isShiftDown());
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.commitKnobParam (knobIdx, layout.minVal, true);
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                owner.commitKnobParam (knobIdx, layout.maxVal, true);
                return true;
            }
            if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)
            {
                owner.commitKnobParam (knobIdx, layout.defaultVal, true);
                return true;
            }
            return false;
        }

        std::function<void()> onDragStart;
        std::function<void()> onDragEnd;
        std::function<void (double)> onValueChange;

        MrDiodeCrushView& owner;
        int knobIdx;
        KnobSpec layout;
        double value;
        bool hovering = false;
        bool dragging = false;
        bool gestureStarted = false;
        int dragStartY = 0;
        double dragStartNorm = 0.0;
        double dragStartValue = 0.0;
    };

    // -----------------------------------------------------------------------------------------
    // Editable Inset Value Pill (inline numeric editor for continuous, choice menu for stepped)
    // -----------------------------------------------------------------------------------------
    struct MrDiodeCrushView::ValuePill final : public juce::Component, public juce::SettableTooltipClient
    {
        ValuePill (MrDiodeCrushView& o, int idx, const KnobSpec& spec)
            : owner (o), knobIdx (idx), layout (spec)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (juce::String (spec.label) + " value");
            setTooltip (spec.stepped
                            ? ("Click or press Enter to choose " + juce::String (spec.label))
                            : ("Click or press Enter to type " + juce::String (spec.label) + " value (Escape cancels)"));
        }

        void setDisplayText (const juce::String& t)
        {
            if (text != t)
            {
                text = t;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float refW = layout.largeUpper ? 116.0f : 96.0f;
            const float refH = layout.largeUpper ? 30.0f : 26.0f;
            const float u = std::min (r.getWidth() / refW, r.getHeight() / refH);
            const float rad = std::clamp (6.0f * u, 3.0f, 9.0f);

            const juce::Colour bg = hovered ? readoutBgCol().interpolatedWith (colour::controlHover, 0.30f)
                                            : readoutBgCol();
            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (true) ? colour::accent : (hovered ? strokeCol() : hairlineCol()));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (true) ? 1.5f : 1.0f);

            if (inlineEditor != nullptr && inlineEditor->isVisible())
                return;

            const bool active = owner.isEffectActive();
            const juce::Colour baseAccent = active ? colour::accent : colour::textDim;
            const juce::Colour ink = currentLook().dark
                ? baseAccent.interpolatedWith (colour::text, 0.24f)
                : (active ? colour::accent.interpolatedWith (colour::text, 0.28f) : colour::textDim);

            g.setColour (ink);
            const float baseFontPt = layout.largeUpper ? 15.0f : 13.5f;
            g.setFont (monoFont (std::clamp (baseFontPt * u, 8.5f, 22.0f)));
            g.drawFittedText (text, getLocalBounds().reduced (std::max (2, juce::roundToInt (4.0f * u)), 0),
                              juce::Justification::centred, 1, 0.72f);
        }

        void resized() override
        {
            if (inlineEditor != nullptr)
                inlineEditor->setBounds (getLocalBounds().reduced (2, 1));
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent&) override
        {
            grabKeyboardFocus();
            activateEditor();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                activateEditor();
                return true;
            }
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                owner.stepKnobByKey (knobIdx, +1, k.getModifiers().isShiftDown());
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.stepKnobByKey (knobIdx, -1, k.getModifiers().isShiftDown());
                return true;
            }
            return false;
        }

        void activateEditor()
        {
            if (layout.stepped)
            {
                const auto& specs = dsp::mrDiodeCrush::specs();
                const auto& sp = specs[static_cast<size_t> (knobIdx)];
                const int n = dsp::choiceCount (sp);
                const int cur = owner.knobs[static_cast<size_t> (knobIdx)] != nullptr
                    ? std::clamp (juce::roundToInt (owner.knobs[static_cast<size_t> (knobIdx)]->getValue()), 0, std::max (0, n - 1))
                    : 0;
                juce::PopupMenu menu;
                for (int i = 0; i < n; ++i)
                {
                    const auto label = juce::String::fromUTF8 (dsp::choiceName (sp, static_cast<float> (i)).c_str());
                    menu.addItem (i + 1, label, true, i == cur);
                }
                juce::Component::SafePointer<MrDiodeCrushView> safeOwner (&owner);
                const int idx = knobIdx;
                menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                                    [safeOwner, idx] (int chosen)
                                    {
                                        if (chosen > 0 && safeOwner != nullptr)
                                            safeOwner->commitKnobParam (idx, static_cast<double> (chosen - 1), true);
                                    });
                return;
            }

            if (inlineEditor == nullptr)
            {
                inlineEditor = std::make_unique<juce::TextEditor>();
                inlineEditor->setMultiLine (false);
                inlineEditor->setReturnKeyStartsNewLine (false);
                inlineEditor->setJustification (juce::Justification::centred);
                inlineEditor->setBorder (juce::BorderSize<int> (0));
                inlineEditor->onReturnKey = [this]
                {
                    commitIfChanged();
                };
                inlineEditor->onEscapeKey = [this]
                {
                    escapeCancelled = true;
                    dismissEditor();
                };
                inlineEditor->onFocusLost = [this]
                {
                    if (! escapeCancelled && inlineEditor != nullptr && inlineEditor->isVisible())
                        commitIfChanged();
                };
                addChildComponent (*inlineEditor);
            }

            const float refH = layout.largeUpper ? 30.0f : 26.0f;
            const float u = static_cast<float> (getHeight()) / refH;
            inlineEditor->setFont (monoFont (std::clamp ((layout.largeUpper ? 14.0f : 13.0f) * u, 8.5f, 20.0f)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, readoutBgCol());
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
            inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
            inlineEditor->setBounds (getLocalBounds().reduced (2, 1));

            const double curVal = owner.knobs[static_cast<size_t> (knobIdx)] != nullptr
                                ? owner.knobs[static_cast<size_t> (knobIdx)]->getValue()
                                : layout.defaultVal;
            if (knobIdx == kMixIdx)
                initialEditText = juce::String (curVal * 100.0, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
            else if (knobIdx == kScFilterIdx)
                initialEditText = curVal <= 10.5 ? "Off" : juce::String (curVal, 1);
            else
                initialEditText = juce::String (curVal, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".");

            escapeCancelled = false;
            inlineEditor->setText (initialEditText, false);
            inlineEditor->setVisible (true);
            inlineEditor->grabKeyboardFocus();
            inlineEditor->selectAll();
            repaint();
        }

        void dismissEditor()
        {
            if (inlineEditor != nullptr)
                inlineEditor->setVisible (false);
            repaint();
        }

    private:
        void commitIfChanged()
        {
            if (inlineEditor == nullptr)
                return;
            const auto entered = inlineEditor->getText().trim();
            dismissEditor();
            // Preserve untouched precision if the user pressed Enter or blurred without changing text
            if (entered.isEmpty() || entered == initialEditText.trim())
                return;
            (void) owner.commitValueText (knobIdx, entered);
        }

        MrDiodeCrushView& owner;
        int knobIdx;
        KnobSpec layout;
        bool hovered = false;
        bool escapeCancelled = false;
        juce::String text;
        juce::String initialEditText;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // -----------------------------------------------------------------------------------------
    // Single Unified Active / Bypass Pill Switch (routed strictly via togglePowerAndBypass())
    // -----------------------------------------------------------------------------------------
    struct MrDiodeCrushView::ActiveSwitch final : public juce::Button
    {
        explicit ActiveSwitch (MrDiodeCrushView& o) : juce::Button ("Active"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Active / Bypass power switch");
            setTooltip ("Active / Bypass: unified host bypass and compressor power switch");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setClickingTogglesState (false);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const float u = std::min (r.getWidth() / 114.0f, r.getHeight() / 42.0f);
            const bool active = owner.isEffectActive();
            const bool compact = r.getWidth() < 62.0f;

            // Pill track on right
            const float trackW = std::clamp (49.0f * u, 28.0f, 96.0f);
            const float trackH = std::clamp (26.0f * u, 15.0f, 52.0f);
            const juce::Rectangle<float> track (r.getRight() - trackW - 1.0f,
                                                r.getCentreY() - trackH * 0.5f,
                                                trackW, trackH);
            const float trackRad = trackH * 0.5f;

            if (! compact)
            {
                const juce::Rectangle<float> labelBox (r.getX(), r.getY(),
                                                       std::max (1.0f, track.getX() - r.getX() - std::max (6.0f, 11.0f * u)),
                                                       r.getHeight());
                g.setColour (active ? colour::text : colour::textDim);
                g.setFont (font (std::clamp (14.0f * u, 9.5f, 24.0f), Weight::semibold));
                g.drawFittedText (active ? "Active" : "Bypass", labelBox.toNearestInt(),
                                  juce::Justification::centredRight, 1, 0.78f);
            }

            juce::Colour trackFill = active ? colour::accent : colour::raised;
            if (down)
                trackFill = trackFill.darker (0.12f);
            else if (highlighted)
                trackFill = active ? trackFill.brighter (0.06f) : colour::controlHover;

            g.setColour (trackFill);
            g.fillRoundedRectangle (track, trackRad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : (active ? colour::accent : strokeCol()));
            g.drawRoundedRectangle (track, trackRad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const float thumbR = trackH * (9.0f / 26.0f);
            const float thumbInset = trackH * 0.5f;
            const float thumbCx = active ? (track.getRight() - thumbInset) : (track.getX() + thumbInset);
            const float thumbCy = track.getCentreY();
            g.setColour (active ? colour::onAccent : colour::textDim);
            g.fillEllipse (thumbCx - thumbR, thumbCy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrDiodeCrushView& owner;
    };

    // -----------------------------------------------------------------------------------------
    // v5.1 Action Button (supports optional Tabler icon, label, solid-accent active, seamless capsule)
    // -----------------------------------------------------------------------------------------
    struct MrDiodeCrushView::ActionButton final : public juce::Button
    {
        ActionButton (MrDiodeCrushView& o,
                      const juce::String& text,
                      const juce::String& tip,
                      std::optional<tabler::Icon> ic = std::nullopt,
                      bool seamless = false)
            : juce::Button (text.isNotEmpty() ? text : tip),
              owner (o),
              labelText (text),
              icon (ic),
              seamlessSegment (seamless)
        {
            setWantsKeyboardFocus (true);
            setTitle (text.isNotEmpty() ? text : tip);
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
                setToggleState (active, juce::dontSendNotification);
                repaint();
            }
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float u = owner.computeFrame().u;
            const bool enabled = isEnabled();
            const float rad = std::clamp (std::min (8.0f, currentLook().radius) * u, 3.0f, 12.0f);

            juce::Colour bg = colour::raised;
            juce::Colour border = strokeCol();
            juce::Colour ink = colour::text;

            if (seamlessSegment)
            {
                bg = down ? colour::controlDown
                          : (highlighted ? colour::controlHover.withAlpha (0.65f) : colour::canvas.withAlpha (0.0f));
                border = hasKeyboardFocus (false) ? colour::accent : colour::canvas.withAlpha (0.0f);
                ink = enabled ? colour::text : colour::textFaint;
            }
            else if (! enabled)
            {
                bg = colour::panel;
                border = hairlineCol();
                ink = colour::panel.interpolatedWith (colour::text, 0.43f);
            }
            else if (activeStyle)
            {
                bg = down ? colour::accent.darker (0.12f)
                          : (highlighted ? colour::accent.brighter (0.06f) : colour::accent);
                border = colour::accent;
                ink = colour::onAccent;
            }
            else if (down)
            {
                bg = colour::controlDown;
                border = colour::lineStrong;
            }
            else if (highlighted)
            {
                bg = colour::controlHover;
                border = colour::lineStrong;
            }

            if (bg.getAlpha() > 0)
            {
                g.setColour (bg);
                g.fillRoundedRectangle (r, rad);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r, rad, 1.6f);
            }
            else if (border.getAlpha() > 0)
            {
                g.setColour (border);
                g.drawRoundedRectangle (r, rad, 1.0f);
            }

            const float fontSize = std::clamp (13.5f * u, 8.8f, 20.0f);
            const float iconSize = std::clamp (18.0f * u, 11.0f, 26.0f);

            if (icon.has_value() && labelText.isEmpty())
            {
                tabler::draw (g, *icon, r.withSizeKeepingCentre (iconSize, iconSize), ink, 1.8f);
            }
            else if (icon.has_value() && labelText.isNotEmpty())
            {
                const float padL = std::max (5.0f, 9.0f * u);
                const float gap = std::max (4.0f, 6.0f * u);
                const juce::Rectangle<float> icBox (r.getX() + padL, r.getCentreY() - iconSize * 0.5f, iconSize, iconSize);
                tabler::draw (g, *icon, icBox, ink, 1.8f);
                const juce::Rectangle<float> textArea (icBox.getRight() + gap, r.getY(),
                                                       std::max (1.0f, r.getRight() - (icBox.getRight() + gap) - std::max (4.0f, 6.0f * u)),
                                                       r.getHeight());
                g.setColour (ink);
                g.setFont (font (fontSize, Weight::semibold));
                g.drawFittedText (labelText, textArea.toNearestInt(), juce::Justification::centred, 1, 0.72f);
            }
            else
            {
                g.setColour (ink);
                g.setFont (font (fontSize, Weight::semibold));
                g.drawFittedText (labelText, getLocalBounds().reduced (std::max (2, juce::roundToInt (4.0f * u)), 0),
                                  juce::Justification::centred, 1, 0.72f);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrDiodeCrushView& owner;
        juce::String labelText;
        std::optional<tabler::Icon> icon;
        bool seamlessSegment = false;
        bool activeStyle = false;
    };

    // -----------------------------------------------------------------------------------------
    // Unified Preset Capsule Center Selector (Search icon + Name + Dirty Dot + Down Chevron)
    // -----------------------------------------------------------------------------------------
    struct MrDiodeCrushView::PresetMenuButton final : public juce::Button
    {
        explicit PresetMenuButton (MrDiodeCrushView& o) : juce::Button ("Select preset"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Select preset");
            setTooltip ("Select a Factory (read-only) or User preset; accent dot indicates edited settings");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setClickingTogglesState (false);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float u = owner.computeFrame().u;

            if (down || highlighted)
            {
                g.setColour (down ? colour::controlDown : colour::controlHover.withAlpha (0.55f));
                g.fillRect (r);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRect (r, 1.5f);
            }

            const juce::String title = owner.currentPresetName();
            const float padX = std::max (5.0f, 11.0f * u);
            const float searchSz = std::clamp (17.0f * u, 10.0f, 22.0f);
            const float chevW = std::clamp (16.0f * u, 10.0f, 22.0f);

            auto inner = r.withTrimmedLeft (padX).withTrimmedRight (std::max (5.0f, 10.0f * u));
            if (r.getWidth() > 90.0f)
            {
                const auto sBox = inner.removeFromLeft (searchSz).withSizeKeepingCentre (searchSz, searchSz);
                tabler::draw (g, tabler::Icon::search, sBox, colour::textDim, 1.8f);
                inner.removeFromLeft (std::max (4.0f, 8.0f * u));
            }

            const auto chevBox = inner.removeFromRight (chevW);
            {
                const float cx = chevBox.getCentreX();
                const float cy = chevBox.getCentreY();
                const float arm = std::clamp (4.5f * u, 2.5f, 6.5f);
                juce::Path chev;
                chev.startNewSubPath (cx - arm, cy - arm * 0.45f);
                chev.lineTo (cx, cy + arm * 0.55f);
                chev.lineTo (cx + arm, cy - arm * 0.45f);
                g.setColour (colour::textDim);
                g.strokePath (chev, juce::PathStrokeType (std::max (1.2f, 1.7f * u),
                                                          juce::PathStrokeType::curved,
                                                          juce::PathStrokeType::rounded));
            }

            if (owner.presetDirty)
            {
                const float dotW = std::clamp (14.0f * u, 9.0f, 18.0f);
                const auto dotArea = inner.removeFromRight (dotW);
                const float dotR = std::clamp (3.1f * u, 2.2f, 4.5f);
                g.setColour (colour::accent);
                g.fillEllipse (dotArea.getCentreX() - dotR, dotArea.getCentreY() - dotR, dotR * 2.0f, dotR * 2.0f);
            }

            g.setColour (colour::text);
            g.setFont (font (std::clamp (13.5f * u, 8.8f, 20.0f), Weight::semibold));
            g.drawFittedText (title, inner.toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrDiodeCrushView& owner;
    };

    // -----------------------------------------------------------------------------------------
    // Bottom-Right 50%..200% Aspect-Locked Corner Resize Grip (Tabler resizeCorner icon)
    // -----------------------------------------------------------------------------------------
    struct MrDiodeCrushView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrDiodeCrushView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Resize editor (50% to 200%)");
            setTooltip ("Drag to resize (50% - 200%). Double-click resets to 100%. Right-click or Enter for zoom menu.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float u = owner.computeFrame().u;
            const float iconSz = std::clamp (19.0f * u, 12.0f, 26.0f);
            const auto col = (hovering || dragging || hasKeyboardFocus (false)) ? colour::accent : colour::textDim;
            tabler::draw (g, tabler::Icon::resizeCorner, r.withSizeKeepingCentre (iconSz, iconSz), col, 1.8f);
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (1.0f), 4.0f, 1.5f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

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

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.showScaleMenu (getScreenBounds().getBottomLeft());
                return true;
            }
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                if (owner.onScaleRequested)
                    owner.onScaleRequested (MrDiodeCrushView::clampScale (owner.currentScale() + 0.05f));
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                if (owner.onScaleRequested)
                    owner.onScaleRequested (MrDiodeCrushView::clampScale (owner.currentScale() - 0.05f));
                return true;
            }
            return false;
        }

        MrDiodeCrushView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    // Scrollable Inline Controls Drawer (exposes all 8 registered ParamSpec entries)
    // -----------------------------------------------------------------------------------------
    struct MrDiodeCrushView::ControlsDrawer final : public juce::Component
    {
        struct ParamRow final : public juce::Component
        {
            ParamRow (MrDiodeCrushView& o, int idx, const dsp::ParamSpec& sp)
                : owner (o), paramIndex (idx), spec (sp), toggle ("Active", "Bypass", colour::accent)
            {
                if (dsp::choiceCount (spec) > 0)
                {
                    for (int i = 0; i < dsp::choiceCount (spec); ++i)
                        choice.addItem (juce::String::fromUTF8 (dsp::choiceName (spec, static_cast<float> (i)).c_str()), i + 1);
                    choice.setTitle (spec.name);
                    choice.onChange = [this]
                    {
                        const int sel = choice.getSelectedId() - 1;
                        if (sel >= 0)
                            owner.commitKnobParam (paramIndex, static_cast<double> (sel), true);
                    };
                    addAndMakeVisible (choice);
                }
                else if (spec.toggle)
                {
                    toggle.setTitle ("Active / Bypass");
                    toggle.setClickingTogglesState (false);
                    toggle.onClick = [this] { owner.togglePowerAndBypass(); };
                    addAndMakeVisible (toggle);
                }
                else
                {
                    slider.setSliderStyle (juce::Slider::LinearHorizontal);
                    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                    slider.setRange (spec.min, spec.max, 0.0);
                    slider.setDoubleClickReturnValue (true, spec.defaultValue);
                    if (spec.logarithmic && spec.min > 0.0f)
                        slider.setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (spec.min) * spec.max));
                    slider.setTitle (spec.name);
                    slider.onDragStart = [this]
                    {
                        owner.studio.checkpoint();
                        owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, spec.id, true);
                    };
                    slider.onDragEnd = [this]
                    {
                        owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, spec.id, false);
                    };
                    slider.onValueChange = [this]
                    {
                        const double v = slider.getValue();
                        currentVal = static_cast<float> (v);
                        owner.commitKnobParam (paramIndex, v, false);
                        repaint();
                    };
                    addAndMakeVisible (slider);
                }
            }

            void setValue (float v)
            {
                currentVal = v;
                if (dsp::choiceCount (spec) > 0)
                    choice.setSelectedId (std::clamp (juce::roundToInt (v), 0, dsp::choiceCount (spec) - 1) + 1,
                                          juce::dontSendNotification);
                else if (spec.toggle)
                    toggle.setToggleState (owner.isEffectActive(), juce::dontSendNotification);
                else if (! slider.isMouseButtonDown())
                    slider.setValue (static_cast<double> (v), juce::dontSendNotification);
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds();
                g.setColour (colour::hairline);
                g.fillRect (r.getX(), r.getBottom() - 1, r.getWidth(), 1);

                const int nameW = std::min (145, std::max (80, r.getWidth() / 3));
                const int valW  = std::min (92, std::max (64, r.getWidth() / 4));
                const juce::String displayName = (paramIndex == kReleaseIdx) ? juce::String ("Recovery")
                                               : (paramIndex == kMakeupGainIdx) ? juce::String ("Makeup Gain")
                                               : (paramIndex == kPowerIdx) ? juce::String ("Active")
                                               : juce::String (spec.name);

                g.setColour (colour::text);
                g.setFont (font (12.0f, Weight::medium));
                g.drawFittedText (displayName, r.removeFromLeft (nameW).reduced (6, 0),
                                  juce::Justification::centredLeft, 1, 0.78f);

                g.setColour (colour::accent);
                g.setFont (monoFont (11.5f));
                const juce::String valStr = (paramIndex == kPowerIdx)
                    ? (owner.isEffectActive() ? juce::String ("Active") : juce::String ("Bypass"))
                    : owner.formatParamValue (paramIndex, currentVal);
                g.drawFittedText (valStr, r.removeFromRight (valW).reduced (6, 0),
                                  juce::Justification::centredRight, 1, 0.78f);
            }

            void resized() override
            {
                auto r = getLocalBounds();
                const int nameW = std::min (145, std::max (80, r.getWidth() / 3));
                const int valW  = std::min (92, std::max (64, r.getWidth() / 4));
                r.removeFromLeft (nameW + 4);
                r.removeFromRight (valW + 4);
                if (dsp::choiceCount (spec) > 0)
                    choice.setBounds (r.reduced (2, 4));
                else if (spec.toggle)
                    toggle.setBounds (r.withSizeKeepingCentre (std::min (92, std::max (54, r.getWidth())), 24));
                else
                    slider.setBounds (r.reduced (2, 4));
            }

            MrDiodeCrushView& owner;
            int paramIndex;
            dsp::ParamSpec spec;
            float currentVal = 0.0f;
            juce::Slider slider;
            PillSwitch toggle;
            juce::ComboBox choice;
        };

        struct RowContainer final : public juce::Component
        {
            static constexpr int rowH = 32;
            juce::OwnedArray<ParamRow> rows;

            void layoutRows (int width)
            {
                const int w = std::max (200, width);
                int y = 0;
                for (auto* r : rows)
                {
                    r->setBounds (0, y, w, rowH);
                    y += rowH;
                }
                setSize (w, std::max (rowH, y));
            }
        };

        explicit ControlsDrawer (MrDiodeCrushView& o)
            : owner (o), container (std::make_unique<RowContainer>())
        {
            setWantsKeyboardFocus (true);
            setTitle ("Mr Di-ODECrush Controls");

            closeBtn.setTooltip ("Close controls list (Esc)");
            closeBtn.onClick = [this] { owner.setControlsDrawerOpen (false); };
            addAndMakeVisible (closeBtn);

            const auto& specs = dsp::mrDiodeCrush::specs();
            for (size_t i = 0; i < specs.size(); ++i)
            {
                auto* row = container->rows.add (new ParamRow (owner, static_cast<int> (i), specs[i]));
                container->addAndMakeVisible (row);
            }

            viewport.setViewedComponent (container.get(), false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
        }

        void refreshFromEffect (const model::Effect* e)
        {
            if (e == nullptr)
                return;
            for (auto* r : container->rows)
            {
                if (r->paramIndex == kPowerIdx)
                    r->setValue (owner.isEffectActive() ? 1.0f : 0.0f);
                else
                    r->setValue (readEffectParam (*e, r->spec.id, r->spec.defaultValue));
            }
        }

        [[nodiscard]] int rowCount() const noexcept { return container->rows.size(); }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, 10.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.5f);

            auto hdr = getLocalBounds().reduced (12, 8).removeFromTop (24);
            g.setColour (colour::text);
            g.setFont (font (13.5f, Weight::semibold));
            g.drawFittedText ("Mr Di-ODECrush " + utf8Middot() + " Controls (" + juce::String (rowCount()) + ")",
                              hdr.withTrimmedRight (68), juce::Justification::centredLeft, 1, 0.78f);

            g.setColour (hairlineCol());
            g.fillRect (10, 38, std::max (1, getWidth() - 20), 1);
        }

        void resized() override
        {
            auto hdr = getLocalBounds().reduced (12, 8).removeFromTop (24);
            closeBtn.setBounds (hdr.removeFromRight (60));
            auto body = getLocalBounds().reduced (10, 8).withTrimmedTop (34);
            viewport.setBounds (body);
            container->layoutRows (std::max (200, body.getWidth() - viewport.getScrollBarThickness() - 2));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.setControlsDrawerOpen (false);
                return true;
            }
            return false;
        }

        MrDiodeCrushView& owner;
        juce::TextButton closeBtn { "Close" };
        juce::Viewport viewport;
        std::unique_ptr<RowContainer> container;
    };

    // -----------------------------------------------------------------------------------------
    // Static Helpers: Scale Persistence & Pure 30 Hz Gain-Reduction Ballistics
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

    float MrDiodeCrushView::smoothGainReductionStep (float currentDb, float rawProcessorDb, bool active) noexcept
    {
        const float safeCurrent = (std::isfinite (currentDb) && currentDb > 0.0f)
            ? std::clamp (currentDb, 0.0f, 20.0f)
            : 0.0f;
        float targetGr = 0.0f;
        if (active && std::isfinite (rawProcessorDb))
            targetGr = std::clamp (-rawProcessorDb, 0.0f, 20.0f);

        const float coeff = targetGr > safeCurrent ? 0.45f : 0.20f;
        float nextGr = safeCurrent + (targetGr - safeCurrent) * coeff;
        if (targetGr <= 0.005f && nextGr < 0.02f)
            nextGr = 0.0f;
        return std::clamp (nextGr, 0.0f, 20.0f);
    }

    // -----------------------------------------------------------------------------------------
    // Construction & Lifetime
    // -----------------------------------------------------------------------------------------
    MrDiodeCrushView::MrDiodeCrushView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        // Header: unified preset capsule (<, selector, >), Save, Delete, Browse, A, B, A->B, Overflow, Active
        prevPresetButton = std::make_unique<ActionButton> (*this, "", "Previous preset", tabler::Icon::chevronLeft, true);
        prevPresetButton->onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (*prevPresetButton);

        presetMenuButton = std::make_unique<PresetMenuButton> (*this);
        presetMenuButton->onClick = [this] { openPresetDropdown (*presetMenuButton); };
        addAndMakeVisible (*presetMenuButton);

        nextPresetButton = std::make_unique<ActionButton> (*this, "", "Next preset", tabler::Icon::chevronRight, true);
        nextPresetButton->onClick = [this] { stepPreset (1); };
        addAndMakeVisible (*nextPresetButton);

        savePresetButton = std::make_unique<ActionButton> (*this, "Save", "Save current settings as a user preset");
        savePresetButton->onClick = [this] { askToSaveUserPreset(); };
        addAndMakeVisible (*savePresetButton);

        deletePresetButton = std::make_unique<ActionButton> (*this, "", "Delete current user preset (factory presets are read-only)", tabler::Icon::trash);
        deletePresetButton->onClick = [this] { askToDeleteUserPreset(); };
        addAndMakeVisible (*deletePresetButton);

        browserPresetsButton = std::make_unique<ActionButton> (*this, "", "Browse presets with hover audition", tabler::Icon::folderOpen);
        browserPresetsButton->onClick = [this] { EffectPresetView::open (studio, effectId, *browserPresetsButton); };
        addAndMakeVisible (*browserPresetsButton);

        abSlotAButton = std::make_unique<ActionButton> (*this, "A", "Compare Bank A (Undo-safe)");
        abSlotAButton->onClick = [this] { selectAbSlot (0); };
        abSlotAButton->setActiveStyle (true);
        addAndMakeVisible (*abSlotAButton);

        abSlotBButton = std::make_unique<ActionButton> (*this, "B", "Compare Bank B (Undo-safe)");
        abSlotBButton->onClick = [this] { selectAbSlot (1); };
        addAndMakeVisible (*abSlotBButton);

        abCopyButton = std::make_unique<ActionButton> (*this, "A " + utf8ArrowRight() + " B", "Copy Bank A settings to Bank B");
        abCopyButton->onClick = [this] { copyAbSlot(); };
        addAndMakeVisible (*abCopyButton);

        headerOverflowButton = std::make_unique<ActionButton> (*this, "More", "Presets, A/B compare, Look and Help actions");
        headerOverflowButton->onClick = [this] { showOverflowMenu (*headerOverflowButton); };
        addChildComponent (*headerOverflowButton);

        activeSwitch = std::make_unique<ActiveSwitch> (*this);
        activeSwitch->onClick = [this] { togglePowerAndBypass(); };
        addAndMakeVisible (*activeSwitch);

        // 7 Rotary Dials & 7 Editable Value Pills (indices 0..6 = ratio..mix)
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            const int idx = static_cast<int> (i);
            const auto& spec = kKnobSpecs[i];
            auto knob = std::make_unique<RotaryDial> (*this, idx, spec);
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
            knob->onValueChange = [this, idx, pid] (double v)
            {
                const float fv = static_cast<float> (v);
                edit ([pid, fv] (model::Effect& e) { e.params[pid] = fv; }, false);
                abSlots[static_cast<size_t> (activeAbSlot)][pid] = fv;
                if (readouts[static_cast<size_t> (idx)] != nullptr)
                    readouts[static_cast<size_t> (idx)]->setDisplayText (formatParamValue (idx, v));
                updatePresetDirtyState();
                repaint();
            };
            addAndMakeVisible (*knob);
            knobs[i] = std::move (knob);

            auto pill = std::make_unique<ValuePill> (*this, idx, spec);
            pill->setDisplayText (formatParamValue (idx, spec.defaultVal));
            addAndMakeVisible (*pill);
            readouts[i] = std::move (pill);
        }

        // Footer controls: Controls - 8, Compact Page Switcher (50% only), Look, Zoom, Help, Resize
        controlsButton = std::make_unique<ActionButton> (*this, "Controls " + utf8Middot() + " 8",
                                                         "Open full parameter list (all 8 controls)", tabler::Icon::sliders);
        controlsButton->onClick = [this] { setControlsDrawerOpen (! isControlsDrawerOpen()); };
        addAndMakeVisible (*controlsButton);

        compactPageButton = std::make_unique<ActionButton> (*this, "Controls 2/2",
                                                            "Switch between upper main view (Threshold, GR Meter, Makeup) and lower controls (Ratio..Mix)");
        compactPageButton->onClick = [this] { setCompactDeckPage (1 - compactPage); };
        addChildComponent (*compactPageButton);

        lookButton = std::make_unique<ActionButton> (*this, currentLook().name,
                                                     "Change appearance Look via Theme Manager (does not affect audio)",
                                                     tabler::Icon::palette);
        lookButton->onClick = [this] { showLookMenu (*lookButton); };
        addAndMakeVisible (*lookButton);

        zoomButton = std::make_unique<ActionButton> (*this, "100%",
                                                     "Change interface zoom (50% - 200%) or save default size",
                                                     tabler::Icon::zoomIn);
        zoomButton->onClick = [this] { showScaleMenu (zoomButton->getScreenBounds().getBottomLeft()); };
        addAndMakeVisible (*zoomButton);

        helpButton = std::make_unique<ActionButton> (*this, "Help", "Open Mr Di-ODECrush reference and shortcuts");
        helpButton->onClick = [this] { showHelpDialog(); };
        addAndMakeVisible (*helpButton);

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        controlsDrawer = std::make_unique<ControlsDrawer> (*this);
        controlsDrawer->setVisible (false);
        addChildComponent (*controlsDrawer);

        // Clean keyboard tab order across upper and lower controls
        knobs[kThresholdIdx]->setExplicitFocusOrder (1);
        readouts[kThresholdIdx]->setExplicitFocusOrder (2);
        knobs[kMakeupGainIdx]->setExplicitFocusOrder (3);
        readouts[kMakeupGainIdx]->setExplicitFocusOrder (4);
        knobs[kRatioIdx]->setExplicitFocusOrder (5);
        readouts[kRatioIdx]->setExplicitFocusOrder (6);
        knobs[kAttackIdx]->setExplicitFocusOrder (7);
        readouts[kAttackIdx]->setExplicitFocusOrder (8);
        knobs[kReleaseIdx]->setExplicitFocusOrder (9);
        readouts[kReleaseIdx]->setExplicitFocusOrder (10);
        knobs[kScFilterIdx]->setExplicitFocusOrder (11);
        readouts[kScFilterIdx]->setExplicitFocusOrder (12);
        knobs[kMixIdx]->setExplicitFocusOrder (13);
        readouts[kMixIdx]->setExplicitFocusOrder (14);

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

    MrDiodeCrushView::LayoutFrame MrDiodeCrushView::computeFrame() const noexcept
    {
        LayoutFrame f;
        f.s = currentScale();
        f.drawW = static_cast<float> (baseWidth) * f.s;
        f.drawH = static_cast<float> (baseHeight) * f.s;
        f.ox = (static_cast<float> (getWidth()) - f.drawW) * 0.5f;
        f.oy = (static_cast<float> (getHeight()) - f.drawH) * 0.5f;
        f.u = f.drawW / kDesignW;
        f.compact50 = f.s < 0.65f;
        f.compact75 = ! f.compact50 && f.s < 0.92f;
        return f;
    }

    model::Effect* MrDiodeCrushView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrDiodeCrushView::effect() const { return studio.project().findEffect (effectId); }

    int MrDiodeCrushView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    juce::String MrDiodeCrushView::channelContextText() const
    {
        const int ch = channel();
        if (ch < 0)
            return {};
        if (ch == 0)
            return "Master";
        const auto& mixer = studio.project().mixer;
        if (ch < static_cast<int> (mixer.size()))
        {
            const auto name = juce::String::fromUTF8 (mixer[static_cast<size_t> (ch)].name.c_str()).trim();
            if (name.isNotEmpty())
                return "Ch " + juce::String (ch) + " / " + name;
        }
        return "Ch " + juce::String (ch);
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
        abSlots[static_cast<size_t> (activeAbSlot)]["power"] = nextPower;
        updatePresetDirtyState();
    }

    void MrDiodeCrushView::triggerPowerToggle()
    {
        togglePowerAndBypass();
    }

    void MrDiodeCrushView::syncBypassVisuals()
    {
        const bool active = isEffectActive();
        if (activeSwitch != nullptr)
        {
            activeSwitch->setToggleState (active, juce::dontSendNotification);
            activeSwitch->setButtonText (active ? "Active" : "Bypass");
            activeSwitch->repaint();
        }
        if (controlsDrawer != nullptr && controlsDrawer->isVisible())
            controlsDrawer->refreshFromEffect (effect());
    }

    // -----------------------------------------------------------------------------------------
    // Parameter Editing, Value Parsing & Keyboard Stepping
    // -----------------------------------------------------------------------------------------
    void MrDiodeCrushView::commitKnobParam (int knobIdx, double value, bool withCheckpoint)
    {
        if (knobIdx < 0 || knobIdx >= static_cast<int> (knobs.size()))
            return;
        const auto& spec = kKnobSpecs[static_cast<size_t> (knobIdx)];
        double clamped = std::clamp (value, spec.minVal, spec.maxVal);
        if (spec.stepped)
            clamped = std::clamp (std::round (clamped), spec.minVal, spec.maxVal);

        const float fv = static_cast<float> (clamped);
        const char* pid = spec.paramId;
        const int ch = channel();

        if (withCheckpoint)
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, pid, true);
        }

        if (knobs[static_cast<size_t> (knobIdx)] != nullptr)
            knobs[static_cast<size_t> (knobIdx)]->setValue (clamped, false);

        edit ([pid, fv] (model::Effect& e) { e.params[pid] = fv; }, false);
        abSlots[static_cast<size_t> (activeAbSlot)][pid] = fv;

        if (withCheckpoint)
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, pid, false);

        if (readouts[static_cast<size_t> (knobIdx)] != nullptr)
            readouts[static_cast<size_t> (knobIdx)]->setDisplayText (formatParamValue (knobIdx, clamped));
        updatePresetDirtyState();
        repaint();
    }

    void MrDiodeCrushView::stepKnobByKey (int knobIdx, int dir, bool fine)
    {
        if (knobIdx < 0 || knobIdx >= static_cast<int> (knobs.size()) || knobs[static_cast<size_t> (knobIdx)] == nullptr)
            return;
        auto& k = *knobs[static_cast<size_t> (knobIdx)];
        if (k.layout.stepped)
        {
            commitKnobParam (knobIdx, k.getValue() + static_cast<double> (dir), true);
            return;
        }
        const double stepNorm = fine ? 0.008 : 0.035;
        commitKnobParam (knobIdx, k.fromNormalized (k.normalized() + static_cast<double> (dir) * stepNorm), true);
    }

    void MrDiodeCrushView::openReadoutEditor (int knobIdx)
    {
        if (knobIdx >= 0 && knobIdx < static_cast<int> (readouts.size()) && readouts[static_cast<size_t> (knobIdx)] != nullptr)
            readouts[static_cast<size_t> (knobIdx)]->activateEditor();
    }

    void MrDiodeCrushView::refreshReadouts()
    {
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            if (knobs[i] != nullptr && readouts[i] != nullptr)
                readouts[i]->setDisplayText (formatParamValue (static_cast<int> (i), knobs[i]->getValue()));
        }
    }

    bool MrDiodeCrushView::commitValueText (int paramIndex, const juce::String& text)
    {
        const auto trimmed = text.trim();
        if (trimmed.isEmpty())
            return false;

        if (paramIndex == kPowerIdx)
        {
            const auto low = trimmed.toLowerCase();
            if (low == "active" || low == "on" || low == "1")
            {
                if (! isEffectActive())
                    togglePowerAndBypass();
                return true;
            }
            if (low == "bypass" || low == "bypassed" || low == "off" || low == "0")
            {
                if (isEffectActive())
                    togglePowerAndBypass();
                return true;
            }
            return false;
        }

        if (paramIndex < 0 || paramIndex >= static_cast<int> (knobs.size()))
            return false;

        const auto& spec = kKnobSpecs[static_cast<size_t> (paramIndex)];
        if (spec.stepped)
        {
            const auto needle = trimmed.toLowerCase();
            const auto& specs = dsp::mrDiodeCrush::specs();
            const auto& sp = specs[static_cast<size_t> (paramIndex)];
            const int n = dsp::choiceCount (sp);
            for (int i = 0; i < n; ++i)
            {
                const auto full = juce::String::fromUTF8 (dsp::choiceName (sp, static_cast<float> (i)).c_str()).trim().toLowerCase();
                if (needle == full)
                {
                    commitKnobParam (paramIndex, static_cast<double> (i), true);
                    return true;
                }
                if (paramIndex == kRatioIdx && needle == juce::String (kRatioStepLabels[static_cast<size_t> (i)]).toLowerCase())
                {
                    commitKnobParam (paramIndex, static_cast<double> (i), true);
                    return true;
                }
                if (paramIndex == kAttackIdx && needle == juce::String (kAttackStepLabels[static_cast<size_t> (i)]).toLowerCase())
                {
                    commitKnobParam (paramIndex, static_cast<double> (i), true);
                    return true;
                }
                if (paramIndex == kReleaseIdx && needle == juce::String (kReleaseStepLabels[static_cast<size_t> (i)]).toLowerCase())
                {
                    commitKnobParam (paramIndex, static_cast<double> (i), true);
                    return true;
                }
            }
            double idxVal = 0.0;
            if (parseNumericInput (trimmed, idxVal))
            {
                commitKnobParam (paramIndex, std::round (idxVal), true);
                return true;
            }
            return false;
        }

        if (paramIndex == kScFilterIdx && trimmed.equalsIgnoreCase ("off"))
        {
            commitKnobParam (paramIndex, 10.0, true);
            return true;
        }

        double parsed = 0.0;
        if (! parseNumericInput (trimmed, parsed))
            return false;

        if (paramIndex == kMixIdx)
        {
            // Typed input uses display units (0..100%) and stores normalized 0..1 wet fraction
            commitKnobParam (paramIndex, parsed * 0.01, true);
            return true;
        }

        commitKnobParam (paramIndex, parsed, true);
        return true;
    }

    juce::String MrDiodeCrushView::formattedParamValue (int paramIndex) const
    {
        if (paramIndex == kPowerIdx)
            return isEffectActive() ? "Active" : "Bypass";
        if (paramIndex < 0 || paramIndex >= static_cast<int> (knobs.size()) || knobs[static_cast<size_t> (paramIndex)] == nullptr)
            return {};
        return formatParamValue (paramIndex, knobs[static_cast<size_t> (paramIndex)]->getValue());
    }

    // -----------------------------------------------------------------------------------------
    // Preset Store, Cycling, Dirty State, Save & Protected Delete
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

    juce::String MrDiodeCrushView::currentPresetName() const
    {
        if (currentPresetIndex >= 0 && currentPresetIndex < static_cast<int> (presets.size()))
            return presets[static_cast<size_t> (currentPresetIndex)].name;
        return "Custom";
    }

    bool MrDiodeCrushView::canDeleteCurrentPreset() const noexcept
    {
        return currentPresetIndex >= 0
            && currentPresetIndex < static_cast<int> (presets.size())
            && ! presets[static_cast<size_t> (currentPresetIndex)].isFactory
            && presets[static_cast<size_t> (currentPresetIndex)].file.existsAsFile();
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

        if (deletePresetButton != nullptr)
            deletePresetButton->setEnabled (canDeleteCurrentPreset());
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
        const int nextIdx = currentPresetIndex < 0
            ? (delta < 0 ? (count - 1) : 0)
            : ((currentPresetIndex + delta + count) % count);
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
                menu.addItem (static_cast<int> (i) + 1, label, true, static_cast<int> (i) == currentPresetIndex);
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
                menu.addItem (static_cast<int> (i) + 1, presets[i].name, true, static_cast<int> (i) == currentPresetIndex);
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

    bool MrDiodeCrushView::saveUserPresetByName (const juce::String& name)
    {
        const auto trimmed = name.trim();
        if (trimmed.isEmpty())
        {
            studio.setMessage ("Give the preset a name.");
            return false;
        }
        effectPresets::UserPreset p;
        p.type = dsp::EffectType::mrDiodeCrush;
        p.name = trimmed;
        p.params = captureCurrentParams();
        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrDiodeCrush);
        const auto res = effectPresets::save (folder, p);
        if (res.failed())
        {
            studio.setMessage (res.getErrorMessage());
            return false;
        }
        reloadPresetList();
        for (size_t i = 0; i < presets.size(); ++i)
        {
            if (! presets[i].isFactory && presets[i].name.equalsIgnoreCase (trimmed))
            {
                currentPresetIndex = static_cast<int> (i);
                break;
            }
        }
        updatePresetDirtyState();
        studio.saveBrowserLibrary();
        studio.setMessage ("Saved user preset " + trimmed + ".");
        repaint();
        return true;
    }

    bool MrDiodeCrushView::deleteCurrentUserPreset()
    {
        if (! canDeleteCurrentPreset())
            return false;
        const auto entry = presets[static_cast<size_t> (currentPresetIndex)];
        const bool removed = entry.file.moveToTrash() || entry.file.deleteFile();
        currentPresetIndex = -1;
        reloadPresetList();
        studio.saveBrowserLibrary();
        studio.setMessage (removed ? ("Deleted user preset " + entry.name + ".")
                                   : ("Could not delete preset " + entry.name + "."));
        repaint();
        return removed;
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
                (void) safe->saveUserPresetByName (w->getTextEditorContents ("name"));
            }), true);
    }

    void MrDiodeCrushView::askToDeleteUserPreset()
    {
        if (! canDeleteCurrentPreset())
            return;
        const auto entry = presets[static_cast<size_t> (currentPresetIndex)];

        juce::AlertWindow::showOkCancelBox (
            juce::MessageBoxIconType::QuestionIcon,
            "Delete User Preset",
            "Delete user preset \"" + entry.name + "\"? Songs already using these settings keep them.",
            "Delete", "Cancel", nullptr,
            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrDiodeCrushView> (this)] (int ok)
            {
                if (safe == nullptr || ok != 1)
                    return;
                (void) safe->deleteCurrentUserPreset();
            }));
    }

    // -----------------------------------------------------------------------------------------
    // A/B Compare Slots (Undo-safe, preserves power & directional copy)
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

        abSlots[static_cast<size_t> (activeAbSlot)] = captureCurrentParams();
        activeAbSlot = target;

        if (abSlotAButton != nullptr) abSlotAButton->setActiveStyle (activeAbSlot == 0);
        if (abSlotBButton != nullptr) abSlotBButton->setActiveStyle (activeAbSlot == 1);
        if (abCopyButton != nullptr)
        {
            abCopyButton->setLabel (activeAbSlot == 0 ? ("A " + utf8ArrowRight() + " B")
                                                      : ("B " + utf8ArrowRight() + " A"));
            abCopyButton->setTooltip (activeAbSlot == 0 ? "Copy Bank A settings to Bank B"
                                                        : "Copy Bank B settings to Bank A");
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
        studio.setMessage (activeAbSlot == 0 ? "Copied Bank A to Bank B." : "Copied Bank B to Bank A.");
    }

    // -----------------------------------------------------------------------------------------
    // Controls Drawer, Compact Deck Page, Look Menu, Overflow Menu & Help
    // -----------------------------------------------------------------------------------------
    bool MrDiodeCrushView::isControlsDrawerOpen() const noexcept
    {
        return controlsDrawer != nullptr && controlsDrawer->isVisible();
    }

    void MrDiodeCrushView::setControlsDrawerOpen (bool open)
    {
        if (controlsDrawer == nullptr)
            return;
        controlsDrawer->setVisible (open);
        if (controlsButton != nullptr)
            controlsButton->setActiveStyle (open);
        if (open)
        {
            controlsDrawer->refreshFromEffect (effect());
            controlsDrawer->toFront (true);
            controlsDrawer->grabKeyboardFocus();
        }
        resized();
        repaint();
    }

    int MrDiodeCrushView::controlsDrawerParamCount() const noexcept
    {
        return controlsDrawer != nullptr ? controlsDrawer->rowCount() : 0;
    }

    void MrDiodeCrushView::setCompactDeckPage (int page)
    {
        const int clamped = std::clamp (page, 0, 1);
        if (compactPage == clamped)
            return;
        compactPage = clamped;
        resized();
        repaint();
    }

    void MrDiodeCrushView::showLookMenu (juce::Component& anchor)
    {
        juce::PopupMenu menu;
        const auto currentId = currentLook().id.toStdString();
        std::vector<std::string> ids;

        if (auto* tm = ThemeManager::globalInstance())
        {
            const auto snap = tm->snapshot();
            menu.addSectionHeader ("Registered Looks (Theme Manager)");
            for (const auto& entry : snap.entries)
            {
                if (entry.status != ThemeManager::EntryStatus::ok)
                    continue;
                ids.push_back (entry.id);
                const int itemId = static_cast<int> (ids.size());
                menu.addItem (itemId, juce::String::fromUTF8 (entry.theme.name.c_str()), true, entry.id == currentId);
            }
        }
        else
        {
            menu.addSectionHeader ("Registered Looks");
            for (const auto& lk : ui::looks())
            {
                ids.push_back (lk.id.toStdString());
                const int itemId = static_cast<int> (ids.size());
                menu.addItem (itemId, lk.name, true, lk.id.toStdString() == currentId);
            }
        }

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                            [safe = juce::Component::SafePointer<MrDiodeCrushView> (this), ids] (int chosen)
                            {
                                if (safe == nullptr || chosen <= 0 || chosen > static_cast<int> (ids.size()))
                                    return;
                                const auto& chosenId = ids[static_cast<size_t> (chosen - 1)];
                                if (auto* tm = ThemeManager::globalInstance())
                                {
                                    (void) tm->applyConfirmedLook (chosenId, true);
                                }
                                else
                                {
                                    ui::applyLook (juce::String (chosenId));
                                    safe->sendLookAndFeelChange();
                                }
                            });
    }

    void MrDiodeCrushView::showOverflowMenu (juce::Component& anchor)
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Presets");
        menu.addItem (1, "Save User Preset...");
        menu.addItem (2, "Delete User Preset", canDeleteCurrentPreset());
        menu.addItem (3, "Open Preset Browser...");

        menu.addSeparator();
        menu.addSectionHeader ("A/B Compare");
        menu.addItem (10, "Bank A", true, activeAbSlot == 0);
        menu.addItem (11, "Bank B", true, activeAbSlot == 1);
        menu.addItem (12, activeAbSlot == 0 ? ("Copy A " + utf8ArrowRight() + " B")
                                            : ("Copy B " + utf8ArrowRight() + " A"));

        menu.addSeparator();
        menu.addItem (20, "Look: " + currentLook().name + "...");
        menu.addItem (21, "Help...");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                            [safe = juce::Component::SafePointer<MrDiodeCrushView> (this)] (int result)
                            {
                                if (safe == nullptr || result <= 0)
                                    return;
                                switch (result)
                                {
                                    case 1:  safe->askToSaveUserPreset(); break;
                                    case 2:  safe->askToDeleteUserPreset(); break;
                                    case 3:  if (safe->headerOverflowButton != nullptr) EffectPresetView::open (safe->studio, safe->effectId, *safe->headerOverflowButton); break;
                                    case 10: safe->selectAbSlot (0); break;
                                    case 11: safe->selectAbSlot (1); break;
                                    case 12: safe->copyAbSlot(); break;
                                    case 20: if (safe->headerOverflowButton != nullptr) safe->showLookMenu (*safe->headerOverflowButton); break;
                                    case 21: safe->showHelpDialog(); break;
                                    default: break;
                                }
                            });
    }

    void MrDiodeCrushView::showHelpDialog()
    {
        if (diodeCrushHelpWindow() != nullptr)
        {
            diodeCrushHelpWindow()->toFront (true);
            return;
        }
        const auto* guide = guides::find ("mr-diodecrush");
        auto content = std::make_unique<BuiltInHelpPanel> (guide);
        const auto area = activeMonitorArea (this);
        content->setSize (std::max (340, std::min (620, area.getWidth() - 80)),
                          std::max (260, std::min (460, area.getHeight() - 120)));

        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Mr Di-ODECrush - Help";
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        diodeCrushHelpWindow() = launchDialogOnActiveMonitor (o, this);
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

        const bool wasActive = isEffectActive();
        hostBypassed = e->bypassed;
        powerParam = readEffectParam (*e, "power", 1.0f);
        if (wasActive != isEffectActive())
            invalidateStaticCaches();
        syncBypassVisuals();

        for (size_t i = 0; i < knobs.size(); ++i)
        {
            if (knobs[i] != nullptr && ! knobs[i]->isDragging())
            {
                const float v = readEffectParam (*e, kKnobSpecs[i].paramId, static_cast<float> (kKnobSpecs[i].defaultVal));
                knobs[i]->setValue (static_cast<double> (v), false);
            }
        }
        refreshReadouts();

        if (controlsDrawer != nullptr && controlsDrawer->isVisible())
            controlsDrawer->refreshFromEffect (e);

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
        bool fullRepaint = false;
        bool meterRepaint = false;

        // Follow live parameter automation while playing (strictly read-only, never fires writes back)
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
                        if (readouts[i] != nullptr)
                            readouts[i]->setDisplayText (formatParamValue (static_cast<int> (i), *v));
                        fullRepaint = true;
                    }
                }
            }
            if (const auto pv = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "power"))
            {
                if (std::abs (powerParam - *pv) > 0.01f)
                {
                    const bool wasActive = isEffectActive();
                    powerParam = *pv;
                    if (wasActive != isEffectActive())
                        invalidateStaticCaches();
                    syncBypassVisuals();
                    fullRepaint = true;
                }
            }
        }

        // Lock-free gain reduction read with exact 30 Hz ballistics (0..20 dB positive, rise 0.45, fall 0.20)
        float rawDb = 0.0f;
        if (previewMeterDb.has_value())
        {
            rawDb = -std::clamp (*previewMeterDb, 0.0f, 20.0f);
        }
        else if (isEffectActive())
        {
            if (const auto* fx = studio.player().builtInEffect (effectId))
                rawDb = fx->gainReductionDb();
        }

        const float nextGr = smoothGainReductionStep (vuReductionDb, rawDb, isEffectActive());
        if (std::abs (nextGr - vuReductionDb) > 0.01f)
        {
            vuReductionDb = nextGr;
            meterRepaint = true;
        }

        if (fullRepaint)
            repaint();
        else if (meterRepaint)
        {
            if (! cachedMeterDirtyRect.isEmpty())
                repaint (cachedMeterDirtyRect);
            else
                repaint();
        }
    }

    void MrDiodeCrushView::stepMeterTickForTest()
    {
        timerCallback();
    }

    void MrDiodeCrushView::setPreviewMeterDb (float positiveGrDb)
    {
        const float clamped = std::isfinite (positiveGrDb) ? std::clamp (positiveGrDb, 0.0f, 20.0f) : 0.0f;
        previewMeterDb = clamped;
        vuReductionDb = isEffectActive() ? clamped : 0.0f;
        repaint();
    }

    void MrDiodeCrushView::clearPreviewMeterDb()
    {
        previewMeterDb.reset();
        vuReductionDb = 0.0f;
        repaint();
    }

    // -----------------------------------------------------------------------------------------
    // Zoom Menu, Keyboard & Value Formatting
    // -----------------------------------------------------------------------------------------
    void MrDiodeCrushView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    bool MrDiodeCrushView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey && isControlsDrawerOpen())
        {
            setControlsDrawerOpen (false);
            return true;
        }
        return false;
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
            {
                const double clean = std::abs (v) < 0.05 ? 0.0 : v;
                return juce::String (clean, 1) + " dB";
            }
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
                return (v > 0.05 ? "+" : "") + juce::String (std::max (0.0, v), 1) + " dB";
            case kMixIdx:
                return juce::String (juce::roundToInt (std::clamp (v, 0.0, 1.0) * 100.0)) + "%";
            default:
                return juce::String (v, 2);
        }
    }

    // -----------------------------------------------------------------------------------------
    // Static Artwork Caching & Look Invalidation
    // -----------------------------------------------------------------------------------------
    void MrDiodeCrushView::invalidateStaticCaches() noexcept
    {
        meterStaticCache = {};
        cachedMeterPxBounds = {};
        cachedMeterDisplayScale = 0.0f;
        cachedMeterLookId.clear();
    }

    void MrDiodeCrushView::lookAndFeelChanged()
    {
        invalidateStaticCaches();
        if (lookButton != nullptr)
            lookButton->setLabel (currentLook().name);
        repaint();
    }

    void MrDiodeCrushView::ensureMeterStaticCache (juce::Rectangle<int> pixelBounds, float displayScale, bool active) const
    {
        const auto lookId = currentLook().id;
        if (meterStaticCache.isValid()
            && cachedMeterPxBounds == pixelBounds
            && std::abs (cachedMeterDisplayScale - displayScale) < 1.0e-3f
            && cachedMeterLookId == lookId
            && cachedMeterActive == active)
        {
            return;
        }

        const int imgW = std::max (2, juce::roundToInt (static_cast<float> (pixelBounds.getWidth()) * displayScale));
        const int imgH = std::max (2, juce::roundToInt (static_cast<float> (pixelBounds.getHeight()) * displayScale));
        meterStaticCache = juce::Image (juce::Image::ARGB, imgW, imgH, true);
        cachedMeterPxBounds = pixelBounds;
        cachedMeterDisplayScale = displayScale;
        cachedMeterLookId = lookId;
        cachedMeterActive = active;
        ++meterCacheRebuilds;

        juce::Graphics g (meterStaticCache);
        g.addTransform (juce::AffineTransform::scale (displayScale));

        const juce::Rectangle<float> bezel (0.0f, 0.0f,
                                            static_cast<float> (pixelBounds.getWidth()),
                                            static_cast<float> (pixelBounds.getHeight()));
        const float u = std::min (bezel.getWidth() / 450.0f, bezel.getHeight() / 180.0f);
        const bool hc = isHighContrast();
        const juce::Colour shade = shadeCol();

        // 1. Outer metallic rim bezel (450x180, rx=12)
        if (hc)
        {
            g.setColour (colour::control);
            g.fillRoundedRectangle (bezel, 12.0f * u);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (bezel.reduced (0.5f), 12.0f * u, 1.5f);
        }
        else
        {
            juce::ColourGradient rimGrad (colour::panel.interpolatedWith (colour::text, 0.30f), bezel.getX(), bezel.getY(),
                                          colour::panel.interpolatedWith (colour::text, 0.18f), bezel.getX(), bezel.getBottom(), false);
            rimGrad.addColour (0.5, shade);
            g.setGradientFill (rimGrad);
            g.fillRoundedRectangle (bezel, 12.0f * u);
            g.setColour (strokeCol());
            g.drawRoundedRectangle (bezel.reduced (0.5f), 12.0f * u, 1.0f);
        }

        // 2. Inner dark recessed housing (inset 4*u, rx=9)
        const auto inner = bezel.reduced (4.0f * u);
        g.setColour (hc ? colour::canvas : colour::onContent);
        g.fillRoundedRectangle (inner, 9.0f * u);
        g.setColour (hc ? colour::line : colour::onContent.darker (0.4f));
        g.drawRoundedRectangle (inner, 9.0f * u, std::max (1.0f, 1.5f * u));

        // 3. Glass window (inset 11*u from outer bezel -> 428x158 on 450x180, rx=6)
        const auto glass = bezel.reduced (11.0f * u);
        {
            juce::Path glassClip;
            glassClip.addRoundedRectangle (glass, 6.0f * u);
            juce::Graphics::ScopedSaveState clipState (g);
            g.reduceClipRegion (glassClip);

            if (hc)
            {
                // Flat dark High Contrast variant
                g.setColour (colour::meterTrack);
                g.fillRect (glass);
            }
            else
            {
                // Warm backlit analog VU cream paper radial gradient (token-derived, zero hex)
                const juce::Colour paperHi  = brightSpecularCol().interpolatedWith (colour::meterMid, 0.14f);
                const juce::Colour paperMid = colour::pianoWhite.brighter (0.42f).interpolatedWith (colour::meterMid, 0.28f);
                const juce::Colour paperLo  = colour::pianoWhite.interpolatedWith (colour::warning, 0.36f);
                const float lx = glass.getX() + glass.getWidth() * 0.48f;
                const float ly = glass.getY() + glass.getHeight() * 0.28f;
                const float lr = glass.getWidth() * 0.74f;
                juce::ColourGradient paperGrad (active ? paperHi : paperHi.darker (0.14f), lx, ly,
                                                active ? paperLo : paperLo.darker (0.14f), lx + lr, ly, true);
                paperGrad.addColour (0.5, active ? paperMid : paperMid.darker (0.14f));
                g.setGradientFill (paperGrad);
                g.fillRect (glass);
            }

            // Pivot & scale geometry matching SVG exactly:
            // bezel origin (315, 83), pivot (540, 271) -> local (225, 188) * u
            const float px = bezel.getX() + 225.0f * u;
            const float py = bezel.getY() + 188.0f * u;
            const float arcR = 135.0f * u;

            const juce::Colour meterInk = hc
                ? (active ? colour::text : colour::textDim)
                : (active ? colour::onContent.interpolatedWith (colour::warning, 0.08f)
                          : colour::onContent.interpolatedWith (colour::textDim, 0.32f));
            const juce::Colour hotCol = hc
                ? colour::danger
                : (active ? colour::danger.darker (0.34f) : colour::danger.darker (0.45f).withAlpha (0.70f));
            const juce::Colour ruleCol = hc
                ? colour::line
                : colour::pianoWhite.interpolatedWith (colour::onContent, 0.38f);

            // Arc 0..16 dB (-60 deg .. +36 deg)
            {
                juce::Path normalArc;
                normalArc.addCentredArc (px, py, arcR, arcR, 0.0f, -60.0f * kDegToRad, 36.0f * kDegToRad, true);
                g.setColour (meterInk);
                g.strokePath (normalArc, juce::PathStrokeType (std::max (1.2f, 2.2f * u),
                                                               juce::PathStrokeType::curved,
                                                               juce::PathStrokeType::rounded));
            }
            // Heavy-compression red zone arc 16..20 dB (+36 deg .. +60 deg)
            {
                juce::Path hotArc;
                hotArc.addCentredArc (px, py, arcR, arcR, 0.0f, 36.0f * kDegToRad, 60.0f * kDegToRad, true);
                g.setColour (hotCol);
                g.strokePath (hotArc, juce::PathStrokeType (std::max (1.8f, 3.8f * u),
                                                            juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));
            }

            // Ticks 0..20 dB + major labels 0, 4, 8, 12, 16, 20
            for (int k = 0; k <= 20; ++k)
            {
                const bool major = (k % 4) == 0;
                const bool midTick = (k % 2) == 0;
                if (! major && ! midTick && u < 0.55f)
                    continue;
                const float deg = -60.0f + static_cast<float> (k) * 6.0f;
                const float rIn = (major ? 124.0f : (midTick ? 129.0f : 132.0f)) * u;
                const float rOut = 139.0f * u;
                const auto p0 = polarPoint (px, py, rIn, deg);
                const auto p1 = polarPoint (px, py, rOut, deg);
                const auto col = k >= 16 ? hotCol : meterInk;
                g.setColour (col);
                g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.8f, (major ? 1.8f : 1.0f) * u));

                if (major)
                {
                    const auto lp = polarPoint (px, py, 153.0f * u, deg);
                    const float boxW = 28.0f * u;
                    const float boxH = 16.0f * u;
                    g.setColour (col);
                    g.setFont (font (std::clamp (13.5f * u, 7.5f, 22.0f), Weight::semibold));
                    g.drawFittedText (juce::String (k),
                                      juce::Rectangle<int> (juce::roundToInt (lp.x - boxW * 0.5f),
                                                            juce::roundToInt (lp.y - boxH * 0.5f),
                                                            std::max (1, juce::roundToInt (boxW)),
                                                            std::max (1, juce::roundToInt (boxH))),
                                      juce::Justification::centred, 1, 0.72f);
                }
            }

            // Center dial captions: "GAIN REDUCTION", "dB", and decorative flanking hairlines
            g.setColour (meterInk);
            auto capFont = font (std::clamp (12.5f * u, 7.0f, 20.0f), Weight::semibold);
            capFont.setExtraKerningFactor (0.11f);
            g.setFont (capFont);
            g.drawFittedText ("GAIN REDUCTION",
                              juce::Rectangle<int> (juce::roundToInt (glass.getX() + 10.0f * u),
                                                    juce::roundToInt (bezel.getY() + 89.0f * u),
                                                    std::max (1, juce::roundToInt (glass.getWidth() - 20.0f * u)),
                                                    std::max (1, juce::roundToInt (18.0f * u))),
                              juce::Justification::centred, 1, 0.75f);

            g.setFont (font (std::clamp (12.5f * u, 7.0f, 20.0f), Weight::medium));
            g.drawFittedText ("dB",
                              juce::Rectangle<int> (juce::roundToInt (glass.getX()),
                                                    juce::roundToInt (bezel.getY() + 109.0f * u),
                                                    std::max (1, juce::roundToInt (glass.getWidth())),
                                                    std::max (1, juce::roundToInt (18.0f * u))),
                              juce::Justification::centred, 1, 0.8f);

            const float ruleY = bezel.getY() + 115.0f * u;
            g.setColour (ruleCol);
            g.drawLine (bezel.getX() + 127.0f * u, ruleY, bezel.getX() + 169.0f * u, ruleY, std::max (0.8f, 1.0f * u));
            g.drawLine (bezel.getX() + 281.0f * u, ruleY, bezel.getX() + 323.0f * u, ruleY, std::max (0.8f, 1.0f * u));

            if (hc)
            {
                g.setColour (colour::lineStrong);
                g.drawRoundedRectangle (glass.reduced (0.5f), 6.0f * u, 1.2f);
            }
        }
    }

    // -----------------------------------------------------------------------------------------
    // Drawing Helpers: Header, Dial Scales, VU Meter, Footer
    // -----------------------------------------------------------------------------------------
    void MrDiodeCrushView::drawHeaderChrome (juce::Graphics& g, const LayoutFrame& f) const
    {
        const float u = f.u;
        const float rad = std::clamp (std::min (8.0f, currentLook().radius) * u, 3.0f, 12.0f);

        // 1. Identity Badge (20, 15, 44, 44) + Title & Subtitle (hidden/trimmed gracefully at 50%)
        if (! f.compact50)
        {
            const auto badge = f.rectF (20.0f, 15.0f, 44.0f, 44.0f);
            g.setColour (colour::panel.interpolatedWith (colour::accent, 0.10f));
            g.fillRoundedRectangle (badge, rad);
            g.setColour (colour::panel.interpolatedWith (colour::accent, 0.33f));
            g.drawRoundedRectangle (badge, rad, 1.0f);

            const float iconSz = std::clamp (27.0f * u, 14.0f, 36.0f);
            tabler::draw (g, tabler::Icon::gauge, badge.withSizeKeepingCentre (iconSz, iconSz), colour::accent, 1.8f);

            const float titleW = f.compact75 ? 168.0f : 196.0f;
            g.setColour (colour::text);
            g.setFont (font (std::clamp (20.0f * u, 11.5f, 28.0f), Weight::semibold));
            g.drawFittedText ("Mr Di-ODECrush", f.rect (77.0f, 16.0f, titleW, 24.0f),
                              juce::Justification::centredLeft, 1, 0.72f);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (13.0f * u, 8.2f, 18.0f), Weight::medium));
            g.drawFittedText ("Diode-bridge compressor", f.rect (78.0f, 40.0f, titleW, 18.0f),
                              juce::Justification::centredLeft, 1, 0.72f);
        }

        // 2. Unified Preset Capsule frame enclosing prevPresetButton, presetMenuButton, nextPresetButton
        if (prevPresetButton != nullptr && nextPresetButton != nullptr)
        {
            const auto capsule = prevPresetButton->getBounds().getUnion (nextPresetButton->getBounds()).toFloat().reduced (0.5f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (capsule, rad);
            g.setColour (strokeCol());
            g.drawRoundedRectangle (capsule, rad, 1.0f);

            g.setColour (hairlineCol());
            const float divTop = capsule.getY() + std::max (4.0f, 7.0f * u);
            const float divBot = capsule.getBottom() - std::max (4.0f, 7.0f * u);
            g.drawLine (static_cast<float> (prevPresetButton->getRight()), divTop,
                        static_cast<float> (prevPresetButton->getRight()), divBot, 1.0f);
            g.drawLine (static_cast<float> (nextPresetButton->getX()), divTop,
                        static_cast<float> (nextPresetButton->getX()), divBot, 1.0f);
        }

        // 3. Header vertical dividers in full mode
        if (! f.compact75 && ! f.compact50)
        {
            g.setColour (hairlineCol());
            g.drawLine (f.px (757.0f), f.py (20.0f), f.px (757.0f), f.py (54.0f), 1.0f);
            g.drawLine (f.px (937.0f), f.py (20.0f), f.px (937.0f), f.py (54.0f), 1.0f);
        }
    }

    void MrDiodeCrushView::drawKnobScaleAndTicks (juce::Graphics& g, int knobIdx, float cx, float cy, float faceR,
                                                  bool big, float u, bool active) const
    {
        const auto& spec = kKnobSpecs[static_cast<size_t> (knobIdx)];
        const juce::Colour accentCol = active ? colour::accent : colour::textDim;
        const juce::Colour subCol = colour::textDim;
        const juce::Colour minorCol = minorTickCol();

        // Parameter title above dial (exact SVG alignment: y=81..101 for upper, y=324..341 for lower -> zero overlap with top ticks/labels)
        const float titleY = big ? (cy - faceR - 55.0f * u) : (cy - faceR - 48.0f * u);
        const float titleH = (big ? 21.0f : 17.0f) * u;
        const float titleW = (big ? 164.0f : 148.0f) * u;
        g.setColour (active ? colour::text : colour::textDim);
        g.setFont (font (std::clamp ((big ? 17.0f : 14.5f) * u, 9.0f, 24.0f), Weight::semibold));
        g.drawFittedText (spec.label,
                          juce::Rectangle<int> (juce::roundToInt (cx - titleW * 0.5f),
                                                juce::roundToInt (titleY),
                                                std::max (1, juce::roundToInt (titleW)),
                                                std::max (1, juce::roundToInt (titleH))),
                          juce::Justification::centred, 1, 0.76f);

        const int totalSteps = spec.stepped
            ? (spec.stepCount - 1)
            : (big ? (knobIdx == kThresholdIdx ? 32 : 25) : 24);
        const int selectedStep = (spec.stepped && knobs[static_cast<size_t> (knobIdx)] != nullptr)
            ? juce::roundToInt (knobs[static_cast<size_t> (knobIdx)]->getValue())
            : -1;

        for (int k = 0; k <= totalSteps; ++k)
        {
            const float frac = totalSteps > 0 ? static_cast<float> (k) / static_cast<float> (totalSteps) : 0.0f;
            const float deg = kDialStartDeg + frac * kDialSweepDeg;
            const bool major = spec.stepped
                || (knobIdx == kMakeupGainIdx ? (k % 5 == 0) : (big ? (k % 4 == 0) : (k % 6 == 0)));

            // Reduce minor tick density at compact scales so ticks never clump
            if (! major && u < 0.62f && (k % 2 != 0))
                continue;

            const float rIn = faceR + 9.0f * u;
            const float rOut = faceR + (major ? 15.0f : 11.5f) * u;
            const auto p0 = polarPoint (cx, cy, rIn, deg);
            const auto p1 = polarPoint (cx, cy, rOut, deg);
            g.setColour (major ? subCol : minorCol);
            g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.75f, (major ? 1.65f : 1.0f) * u));

            // Scale labels
            juce::String lbl;
            if (spec.stepped)
            {
                if (knobIdx == kRatioIdx && k < static_cast<int> (kRatioStepLabels.size()))
                    lbl = kRatioStepLabels[static_cast<size_t> (k)];
                else if (knobIdx == kAttackIdx && k < static_cast<int> (kAttackStepLabels.size()))
                    lbl = kAttackStepLabels[static_cast<size_t> (k)];
                else if (knobIdx == kReleaseIdx && k < static_cast<int> (kReleaseStepLabels.size()))
                    lbl = kReleaseStepLabels[static_cast<size_t> (k)];
            }
            else if (big)
            {
                if (knobIdx == kThresholdIdx && (k % 8 == 0))
                    lbl = juce::String (-64 + 2 * k);
                else if (knobIdx == kMakeupGainIdx && (k % 5 == 0))
                    lbl = juce::String (k);
            }
            else if (k == 0 || k == totalSteps)
            {
                if (knobIdx == kScFilterIdx)
                    lbl = (k == 0) ? "Off" : "200";
                else if (knobIdx == kMixIdx)
                    lbl = (k == 0) ? "Dry" : "Wet";
            }

            if (lbl.isNotEmpty())
            {
                auto lp = polarPoint (cx, cy, faceR + (big ? 28.0f : 22.0f) * u, deg);
                if (! big && (k == 0 || k == totalSteps))
                {
                    lp.x = cx + (k == 0 ? -55.0f : 55.0f) * u;
                    lp.y = cy + 33.0f * u;
                }
                const bool isSel = spec.stepped && (k == selectedStep);
                g.setColour (isSel ? accentCol : subCol);
                g.setFont (font (std::clamp ((big ? 12.0f : 11.5f) * u, 7.2f, 18.0f),
                                 isSel ? Weight::semibold : Weight::medium));
                const float boxW = 36.0f * u;
                const float boxH = 14.0f * u;
                g.drawFittedText (lbl,
                                  juce::Rectangle<int> (juce::roundToInt (lp.x - boxW * 0.5f),
                                                        juce::roundToInt (lp.y - boxH * 0.5f),
                                                        std::max (1, juce::roundToInt (boxW)),
                                                        std::max (1, juce::roundToInt (boxH))),
                                  juce::Justification::centred, 1, 0.72f);
            }
        }
    }

    void MrDiodeCrushView::drawVuMeter (juce::Graphics& g, juce::Rectangle<float> bezelBounds, float u, bool active) const
    {
        const auto pxBounds = bezelBounds.toNearestInt();
        const float displayScale = std::clamp (g.getInternalContext().getPhysicalPixelScaleFactor(), 1.0f, 4.0f);
        ensureMeterStaticCache (pxBounds, displayScale, active);

        // 1. Blit cached static bezel, glass paper, scale arcs, ticks, and typography
        if (meterStaticCache.isValid())
        {
            g.drawImage (meterStaticCache,
                         pxBounds.getX(), pxBounds.getY(), pxBounds.getWidth(), pxBounds.getHeight(),
                         0, 0, meterStaticCache.getWidth(), meterStaticCache.getHeight());
        }

        // 2. Dynamic needle, pivot cap & top glass shine clipped inside glass window
        const auto glass = bezelBounds.reduced (11.0f * u);
        const bool hc = isHighContrast();
        {
            juce::Path glassClip;
            glassClip.addRoundedRectangle (glass, 6.0f * u);
            juce::Graphics::ScopedSaveState clipState (g);
            g.reduceClipRegion (glassClip);

            const float px = bezelBounds.getX() + 225.0f * u;
            const float py = bezelBounds.getY() + 188.0f * u;
            const float displayedDb = std::clamp (vuReductionDb, 0.0f, 20.0f);
            const float needleDeg = -60.0f + displayedDb * 6.0f;
            const float needleRad = needleDeg * kDegToRad;

            {
                juce::Graphics::ScopedSaveState rotState (g);
                g.addTransform (juce::AffineTransform::rotation (needleRad, px, py));

                if (! hc)
                {
                    // Soft needle shadow
                    g.setColour (colour::onContent.withAlpha (0.20f));
                    g.drawLine (px + 3.0f * u, py, px + 3.0f * u, py - 145.0f * u, std::max (1.6f, 3.2f * u));
                }

                // Tapered needle pointer
                juce::Path needle;
                const float baseW = std::max (1.4f, 3.0f * u);
                const float tipW  = std::max (0.45f, 0.6f * u);
                const float len   = 147.0f * u;
                needle.startNewSubPath (px - baseW, py);
                needle.lineTo (px - tipW, py - len);
                needle.lineTo (px + tipW, py - len);
                needle.lineTo (px + baseW, py);
                needle.closeSubPath();

                const juce::Colour needleCol = hc
                    ? (active ? colour::accent : colour::textDim)
                    : (active ? colour::onContent : colour::onContent.interpolatedWith (colour::textDim, 0.35f));
                g.setColour (needleCol);
                g.fillPath (needle);
            }

            // Pivot cap centered at (225, 184) * u inside bezel (matches SVG cy=267 vs pivot 271)
            const float capCy = bezelBounds.getY() + 184.0f * u;
            const float capR = 25.0f * u;
            g.setColour (hc ? colour::control : colour::onContent.brighter (0.08f));
            g.fillEllipse (px - capR, capCy - capR, capR * 2.0f, capR * 2.0f);
            g.setColour (hc ? colour::lineStrong : colour::onContent.darker (0.35f));
            g.drawEllipse (px - capR, capCy - capR, capR * 2.0f, capR * 2.0f, std::max (1.2f, 2.0f * u));

            // Subtle top glass reflection sheen (skipped in High Contrast flat variant)
            if (! hc)
            {
                const juce::Rectangle<float> shineRect (glass.getX(), glass.getY(), glass.getWidth(), 33.0f * u);
                juce::ColourGradient shineGrad (brightSpecularCol().withAlpha (0.26f), shineRect.getX(), shineRect.getY(),
                                                brightSpecularCol().withAlpha (0.0f), shineRect.getX(), shineRect.getBottom(), false);
                g.setGradientFill (shineGrad);
                g.fillRect (shineRect);
            }
        }

        // 3. Synchronized live GR numeric readout centered below the bezel
        const float readoutTop = bezelBounds.getBottom() + 8.0f * u;
        const float readoutH = std::max (14.0f, 26.0f * u);
        const float centerX = bezelBounds.getCentreX();
        const float displayedDb = std::clamp (vuReductionDb, 0.0f, 20.0f);
        const juce::String grNum = juce::String (displayedDb, 1) + " dB";

        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (13.0f * u, 8.0f, 20.0f), Weight::semibold));
        g.drawFittedText ("GR",
                          juce::Rectangle<int> (juce::roundToInt (centerX - 68.0f * u),
                                                juce::roundToInt (readoutTop),
                                                std::max (1, juce::roundToInt (50.0f * u)),
                                                std::max (1, juce::roundToInt (readoutH))),
                          juce::Justification::centredRight, 1, 0.8f);

        g.setColour (active ? colour::text : colour::textDim);
        g.setFont (monoFont (std::clamp (16.0f * u, 9.5f, 24.0f)));
        g.drawFittedText (grNum,
                          juce::Rectangle<int> (juce::roundToInt (centerX - 4.0f * u),
                                                juce::roundToInt (readoutTop),
                                                std::max (1, juce::roundToInt (104.0f * u)),
                                                std::max (1, juce::roundToInt (readoutH))),
                          juce::Justification::centredLeft, 1, 0.78f);
    }

    void MrDiodeCrushView::drawFooterChrome (juce::Graphics& g, const LayoutFrame& f) const
    {
        const float u = f.u;
        if (f.compact50)
            return;

        // Real channel context + divider + "Dynamics" family label
        if (controlsButton != nullptr)
        {
            const float startX = static_cast<float> (controlsButton->getRight()) + std::max (10.0f, 19.0f * u);
            const float footerY = f.py (492.0f);
            const float footerH = std::max (20.0f, 34.0f * u);
            const auto chText = channelContextText();
            const float chW = f.compact75 ? std::max (56.0f, 92.0f * u) : std::max (70.0f, 108.0f * u);

            if (chText.isNotEmpty())
            {
                g.setColour (colour::text);
                g.setFont (font (std::clamp (13.0f * u, 8.5f, 18.0f), Weight::semibold));
                g.drawFittedText (chText,
                                  juce::Rectangle<int> (juce::roundToInt (startX), juce::roundToInt (footerY),
                                                        std::max (1, juce::roundToInt (chW)), std::max (1, juce::roundToInt (footerH))),
                                  juce::Justification::centredLeft, 1, 0.72f);
            }

            if (! f.compact75)
            {
                const float divX = startX + chW + std::max (6.0f, 10.0f * u);
                g.setColour (hairlineCol());
                g.drawLine (divX, footerY + 6.0f * u, divX, footerY + footerH - 6.0f * u, 1.0f);

                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (13.0f * u, 8.5f, 18.0f), Weight::medium));
                g.drawFittedText ("Dynamics",
                                  juce::Rectangle<int> (juce::roundToInt (divX + std::max (8.0f, 16.0f * u)),
                                                        juce::roundToInt (footerY),
                                                        std::max (1, juce::roundToInt (92.0f * u)),
                                                        std::max (1, juce::roundToInt (footerH))),
                                  juce::Justification::centredLeft, 1, 0.75f);
            }
        }

        // Native live zoom badge ONLY while dragging the corner resize grip (center area stays clean otherwise)
        if (draggingScale)
        {
            const auto badge = f.rectF (486.0f, 496.0f, 108.0f, 26.0f);
            g.setColour (colour::accent);
            g.fillRoundedRectangle (badge, std::clamp (6.0f * u, 3.0f, 8.0f));
            g.setColour (colour::onAccent);
            g.setFont (monoFont (std::clamp (12.5f * u, 9.0f, 18.0f)));
            g.drawFittedText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                              badge.toNearestInt(), juce::Justification::centred, 1);
        }
    }

    // -----------------------------------------------------------------------------------------
    // Paint & Responsive Layout
    // -----------------------------------------------------------------------------------------
    void MrDiodeCrushView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);

        const auto f = computeFrame();
        const float u = f.u;
        const bool active = isEffectActive();
        const float cardRad = std::clamp ((currentLook().radius + 3.0f) * u, 4.0f, 16.0f);

        // 1. Outer rounded chassis border
        {
            const auto frame = f.rectF (1.0f, 1.0f, kDesignW - 2.0f, kDesignH - 2.0f);
            const float frameRad = std::clamp (14.0f * u, 5.0f, 20.0f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (frame, frameRad);
            g.setColour (strokeCol());
            g.drawRoundedRectangle (frame, frameRad, std::max (1.0f, 1.5f * u));
        }

        // 2. Header identity & preset capsule frame
        drawHeaderChrome (g, f);

        // 3. Upper & Lower Panels (or active compact page at 50% scale)
        if (f.compact50)
        {
            const auto card = f.rectF (20.0f, 92.0f, 1040.0f, 344.0f);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (card, cardRad);
            g.setColour (hairlineCol());
            g.drawRoundedRectangle (card, cardRad, 1.0f);

            if (compactPage == 0)
            {
                const float cxL = f.px (167.0f);
                const float cxR = f.px (913.0f);
                const float cy  = f.py (258.0f);
                const float faceR = 60.0f * u;
                drawKnobScaleAndTicks (g, kThresholdIdx, cxL, cy, faceR, true, u * 1.15f, active);
                drawKnobScaleAndTicks (g, kMakeupGainIdx, cxR, cy, faceR, true, u * 1.15f, active);
                drawVuMeter (g, f.rectF (315.0f, 132.0f, 450.0f, 180.0f), u, active);
            }
            else
            {
                const std::array<int, 5> lowerOrder { kRatioIdx, kAttackIdx, kReleaseIdx, kScFilterIdx, kMixIdx };
                for (int k = 0; k < 5; ++k)
                {
                    if (k > 0)
                    {
                        const float dx = f.px (20.0f + static_cast<float> (k) * 208.0f);
                        g.setColour (hairlineCol());
                        g.drawLine (dx, f.py (116.0f), dx, f.py (410.0f), 1.0f);
                    }
                    const int idx = lowerOrder[static_cast<size_t> (k)];
                    drawKnobScaleAndTicks (g, idx, f.px (124.0f + static_cast<float> (k) * 208.0f),
                                           f.py (268.0f), 38.0f * u, false, u * 1.25f, active);
                }
            }
        }
        else
        {
            // Main Upper Card (x20, y73, w1040, h233)
            const auto mainCard = f.rectF (20.0f, 73.0f, 1040.0f, 233.0f);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (mainCard, cardRad);
            g.setColour (hairlineCol());
            g.drawRoundedRectangle (mainCard, cardRad, 1.0f);

            // Lower Deck Card (x20, y318, w1040, h162)
            const auto lowerCard = f.rectF (20.0f, 318.0f, 1040.0f, 162.0f);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (lowerCard, cardRad);
            g.setColour (hairlineCol());
            g.drawRoundedRectangle (lowerCard, cardRad, 1.0f);

            // Upper dials: Threshold (left) & Makeup Gain (right) + Central VU Meter
            drawKnobScaleAndTicks (g, kThresholdIdx, f.px (167.0f), f.py (188.0f), 52.0f * u, true, u, active);
            drawKnobScaleAndTicks (g, kMakeupGainIdx, f.px (913.0f), f.py (188.0f), 52.0f * u, true, u, active);
            drawVuMeter (g, f.rectF (315.0f, 83.0f, 450.0f, 180.0f), u, active);

            // Lower 5 controls with subtle vertical dividers at x228, 436, 644, 852
            const std::array<int, 5> lowerOrder { kRatioIdx, kAttackIdx, kReleaseIdx, kScFilterIdx, kMixIdx };
            for (int k = 0; k < 5; ++k)
            {
                if (k > 0)
                {
                    const float dx = f.px (20.0f + static_cast<float> (k) * 208.0f);
                    g.setColour (hairlineCol());
                    g.drawLine (dx, f.py (337.0f), dx, f.py (461.0f), 1.0f);
                }
                const int idx = lowerOrder[static_cast<size_t> (k)];
                drawKnobScaleAndTicks (g, idx, f.px (124.0f + static_cast<float> (k) * 208.0f),
                                       f.py (401.0f), 29.0f * u, false, u, active);
            }
        }

        // 4. Footer labels & live zoom drag badge
        drawFooterChrome (g, f);
    }

    void MrDiodeCrushView::resized()
    {
        const auto f = computeFrame();
        const float u = f.u;

        // Keep dynamic button labels up to date
        if (zoomButton != nullptr)
            zoomButton->setLabel (juce::String (juce::roundToInt (f.s * 100.0f)) + "%");
        if (lookButton != nullptr)
            lookButton->setLabel (currentLook().name);

        const auto placeDial = [&] (int idx, float cx, float cy, float faceR, float pillW, float pillH, float pillCy, bool visible)
        {
            if (knobs[static_cast<size_t> (idx)] != nullptr)
            {
                knobs[static_cast<size_t> (idx)]->setVisible (visible);
                if (visible)
                {
                    const float boxSide = (faceR + (kKnobSpecs[static_cast<size_t> (idx)].largeUpper ? 10.0f : 9.0f) * u) * 2.0f;
                    knobs[static_cast<size_t> (idx)]->setBounds (juce::Rectangle<float> (boxSide, boxSide)
                                                                     .withCentre ({ cx, cy }).toNearestInt());
                }
            }
            if (readouts[static_cast<size_t> (idx)] != nullptr)
            {
                readouts[static_cast<size_t> (idx)]->setVisible (visible);
                if (visible)
                {
                    readouts[static_cast<size_t> (idx)]->setBounds (juce::Rectangle<float> (pillW, pillH)
                                                                        .withCentre ({ cx, pillCy }).toNearestInt());
                }
            }
        };

        if (f.compact50)
        {
            // 50% ultra-compact (360x180): keep >= 20px touch targets, collapse secondary actions to More, split upper/lower deck
            const int hdrY = juce::roundToInt (f.py (16.0f));
            const int hdrH = std::max (20, juce::roundToInt (56.0f * u));
            const int stepW = std::max (20, juce::roundToInt (52.0f * u));
            const int leftX = juce::roundToInt (f.px (20.0f));
            const int rightX = juce::roundToInt (f.px (1060.0f));
            const int actW = std::max (66, juce::roundToInt (200.0f * u));
            const int moreW = std::max (40, juce::roundToInt (122.0f * u));

            activeSwitch->setVisible (true);
            activeSwitch->setBounds (rightX - actW, hdrY, actW, hdrH);

            headerOverflowButton->setVisible (true);
            headerOverflowButton->setBounds (activeSwitch->getX() - moreW - 6, hdrY, moreW, hdrH);

            const int presRight = headerOverflowButton->getX() - 6;
            const int presW = std::max (40, presRight - leftX - stepW * 2);
            prevPresetButton->setBounds (leftX, hdrY, stepW, hdrH);
            presetMenuButton->setBounds (leftX + stepW, hdrY, presW, hdrH);
            nextPresetButton->setBounds (leftX + stepW + presW, hdrY, stepW, hdrH);

            savePresetButton->setVisible (false);
            deletePresetButton->setVisible (false);
            browserPresetsButton->setVisible (false);
            abSlotAButton->setVisible (false);
            abSlotBButton->setVisible (false);
            abCopyButton->setVisible (false);

            // Split Upper (Page 0) / Lower (Page 1) deck
            const bool showUpper = (compactPage == 0);
            placeDial (kThresholdIdx,  f.px (167.0f), f.py (258.0f), 60.0f * u, 160.0f * u, std::max (16.0f, 38.0f * u), f.py (384.0f), showUpper);
            placeDial (kMakeupGainIdx, f.px (913.0f), f.py (258.0f), 60.0f * u, 160.0f * u, std::max (16.0f, 38.0f * u), f.py (384.0f), showUpper);

            const std::array<int, 5> lowerOrder { kRatioIdx, kAttackIdx, kReleaseIdx, kScFilterIdx, kMixIdx };
            for (int k = 0; k < 5; ++k)
            {
                placeDial (lowerOrder[static_cast<size_t> (k)],
                           f.px (124.0f + static_cast<float> (k) * 208.0f), f.py (268.0f),
                           38.0f * u, 152.0f * u, std::max (16.0f, 38.0f * u), f.py (384.0f), ! showUpper);
            }

            cachedMeterDirtyRect = showUpper ? f.rect (310.0f, 126.0f, 460.0f, 240.0f) : juce::Rectangle<int>();

            // Footer at 50%: Controls, Upper/Lower switcher, Zoom, Resize
            const int ftrH = std::max (20, juce::roundToInt (56.0f * u));
            const int ftrY = juce::roundToInt (f.py (528.0f)) - ftrH;
            const int ctrlW = std::max (78, juce::roundToInt (250.0f * u));
            const int pageW = std::max (74, juce::roundToInt (240.0f * u));
            const int gripW = std::max (20, juce::roundToInt (60.0f * u));
            const int zoomW = std::max (52, juce::roundToInt (165.0f * u));

            controlsButton->setVisible (true);
            controlsButton->setBounds (leftX, ftrY, ctrlW, ftrH);

            compactPageButton->setVisible (true);
            compactPageButton->setLabel (compactPage == 0 ? "Lower (5)" : "Main + GR");
            compactPageButton->setBounds (controlsButton->getRight() + 6, ftrY, pageW, ftrH);

            lookButton->setVisible (false);
            helpButton->setVisible (false);

            resizeHandle->setVisible (true);
            resizeHandle->setBounds (rightX - gripW, ftrY, gripW, ftrH);

            zoomButton->setVisible (true);
            zoomButton->setBounds (resizeHandle->getX() - zoomW - 6, ftrY, zoomW, ftrH);
        }
        else if (f.compact75)
        {
            // 75% compact (540x270): all 7 dials + GR meter visible; secondary header/footer actions in More overflow
            const int hdrH = std::max (24, juce::roundToInt (40.0f * u));
            const int hdrY = juce::roundToInt (f.py (37.0f)) - hdrH / 2;
            const int rightX = juce::roundToInt (f.px (1060.0f));
            const int actW = std::max (80, juce::roundToInt (128.0f * u));
            const int moreW = std::max (48, juce::roundToInt (86.0f * u));
            const int stepW = std::max (24, juce::roundToInt (40.0f * u));
            const int presLeft = juce::roundToInt (f.px (252.0f));

            activeSwitch->setVisible (true);
            activeSwitch->setBounds (rightX - actW, hdrY, actW, hdrH);

            headerOverflowButton->setVisible (true);
            headerOverflowButton->setBounds (activeSwitch->getX() - moreW - 6, hdrY, moreW, hdrH);

            const int presRight = headerOverflowButton->getX() - 6;
            const int presMidW = std::max (56, presRight - presLeft - stepW * 2);
            prevPresetButton->setBounds (presLeft, hdrY, stepW, hdrH);
            presetMenuButton->setBounds (presLeft + stepW, hdrY, presMidW, hdrH);
            nextPresetButton->setBounds (presLeft + stepW + presMidW, hdrY, stepW, hdrH);

            savePresetButton->setVisible (false);
            deletePresetButton->setVisible (false);
            browserPresetsButton->setVisible (false);
            abSlotAButton->setVisible (false);
            abSlotBButton->setVisible (false);
            abCopyButton->setVisible (false);

            // All 7 dials & readouts visible at 75%
            placeDial (kThresholdIdx,  f.px (167.0f), f.py (188.0f), 52.0f * u, std::max (56.0f, 116.0f * u), std::max (16.0f, 30.0f * u), f.py (279.0f), true);
            placeDial (kMakeupGainIdx, f.px (913.0f), f.py (188.0f), 52.0f * u, std::max (56.0f, 116.0f * u), std::max (16.0f, 30.0f * u), f.py (279.0f), true);
            const std::array<int, 5> lowerOrder { kRatioIdx, kAttackIdx, kReleaseIdx, kScFilterIdx, kMixIdx };
            for (int k = 0; k < 5; ++k)
            {
                placeDial (lowerOrder[static_cast<size_t> (k)],
                           f.px (124.0f + static_cast<float> (k) * 208.0f), f.py (401.0f),
                           29.0f * u, std::max (48.0f, 96.0f * u), std::max (15.0f, 26.0f * u), f.py (458.0f), true);
            }

            cachedMeterDirtyRect = f.rect (310.0f, 78.0f, 460.0f, 224.0f);

            // Footer at 75%: Controls, Channel context, Zoom, Help, Resize (Look reachable in More menu)
            const int ftrH = std::max (24, juce::roundToInt (34.0f * u));
            const int ftrY = juce::roundToInt (f.py (509.0f)) - ftrH / 2;
            const int leftX = juce::roundToInt (f.px (20.0f));
            const int gripW = std::max (24, juce::roundToInt (36.0f * u));
            const int helpW = std::max (44, juce::roundToInt (74.0f * u));
            const int zoomW = std::max (56, juce::roundToInt (96.0f * u));
            const int ctrlW = std::max (84, juce::roundToInt (148.0f * u));

            controlsButton->setVisible (true);
            controlsButton->setBounds (leftX, ftrY, ctrlW, ftrH);
            compactPageButton->setVisible (false);
            lookButton->setVisible (false);

            resizeHandle->setVisible (true);
            resizeHandle->setBounds (rightX - gripW, ftrY, gripW, ftrH);

            helpButton->setVisible (true);
            helpButton->setBounds (resizeHandle->getX() - helpW - 6, ftrY, helpW, ftrH);

            zoomButton->setVisible (true);
            zoomButton->setBounds (helpButton->getX() - zoomW - 6, ftrY, zoomW, ftrH);
        }
        else
        {
            // Full v5.1 layout (100%..200%): exact 1080x540 SVG geometry with >= 24px action floor at 100%
            const int hdrH = std::max (24, juce::roundToInt (40.0f * u));
            const int hdrY = juce::roundToInt (f.py (37.0f)) - hdrH / 2;

            headerOverflowButton->setVisible (false);
            compactPageButton->setVisible (false);

            prevPresetButton->setBounds     (juce::roundToInt (f.px (280.0f)), hdrY, std::max (24, juce::roundToInt (40.0f * u)), hdrH);
            nextPresetButton->setBounds     (juce::roundToInt (f.px (544.0f)), hdrY, std::max (24, juce::roundToInt (40.0f * u)), hdrH);
            presetMenuButton->setBounds     (prevPresetButton->getRight(), hdrY,
                                             std::max (40, nextPresetButton->getX() - prevPresetButton->getRight()), hdrH);

            savePresetButton->setVisible (true);
            savePresetButton->setBounds     (juce::roundToInt (f.px (592.0f)), hdrY, std::max (36, juce::roundToInt (60.0f * u)), hdrH);

            deletePresetButton->setVisible (true);
            deletePresetButton->setBounds   (juce::roundToInt (f.px (658.0f)), hdrY, std::max (24, juce::roundToInt (38.0f * u)), hdrH);

            browserPresetsButton->setVisible (true);
            browserPresetsButton->setBounds (juce::roundToInt (f.px (702.0f)), hdrY, std::max (26, juce::roundToInt (42.0f * u)), hdrH);

            abSlotAButton->setVisible (true);
            abSlotAButton->setBounds        (juce::roundToInt (f.px (770.0f)), hdrY, std::max (24, juce::roundToInt (36.0f * u)), hdrH);

            abSlotBButton->setVisible (true);
            abSlotBButton->setBounds        (juce::roundToInt (f.px (810.0f)), hdrY, std::max (24, juce::roundToInt (36.0f * u)), hdrH);

            abCopyButton->setVisible (true);
            abCopyButton->setBounds         (juce::roundToInt (f.px (854.0f)), hdrY, std::max (44, juce::roundToInt (70.0f * u)), hdrH);

            activeSwitch->setVisible (true);
            activeSwitch->setBounds         (juce::roundToInt (f.px (946.0f)), hdrY, std::max (76, juce::roundToInt (114.0f * u)), hdrH);

            // Upper dials: Threshold & Makeup Gain
            placeDial (kThresholdIdx,  f.px (167.0f), f.py (188.0f), 52.0f * u, 116.0f * u, std::max (18.0f, 30.0f * u), f.py (279.0f), true);
            placeDial (kMakeupGainIdx, f.px (913.0f), f.py (188.0f), 52.0f * u, 116.0f * u, std::max (18.0f, 30.0f * u), f.py (279.0f), true);

            // Lower 5 dials: Ratio, Attack, Recovery, SC Filter, Mix
            const std::array<int, 5> lowerOrder { kRatioIdx, kAttackIdx, kReleaseIdx, kScFilterIdx, kMixIdx };
            for (int k = 0; k < 5; ++k)
            {
                placeDial (lowerOrder[static_cast<size_t> (k)],
                           f.px (124.0f + static_cast<float> (k) * 208.0f), f.py (401.0f),
                           29.0f * u, 96.0f * u, std::max (17.0f, 26.0f * u), f.py (458.0f), true);
            }

            cachedMeterDirtyRect = f.rect (310.0f, 78.0f, 460.0f, 224.0f);

            // Footer: Controls - 8, Look, Zoom, Help, Resize
            const int ftrH = std::max (24, juce::roundToInt (34.0f * u));
            const int ftrY = juce::roundToInt (f.py (509.0f)) - ftrH / 2;

            controlsButton->setVisible (true);
            controlsButton->setBounds (juce::roundToInt (f.px (20.0f)), ftrY, std::max (88, juce::roundToInt (138.0f * u)), ftrH);

            lookButton->setVisible (true);
            lookButton->setBounds (juce::roundToInt (f.px (663.0f)), ftrY, std::max (108, juce::roundToInt (178.0f * u)), ftrH);

            zoomButton->setVisible (true);
            zoomButton->setBounds (juce::roundToInt (f.px (851.0f)), ftrY, std::max (58, juce::roundToInt (90.0f * u)), ftrH);

            helpButton->setVisible (true);
            helpButton->setBounds (juce::roundToInt (f.px (951.0f)), ftrY, std::max (46, juce::roundToInt (70.0f * u)), ftrH);

            resizeHandle->setVisible (true);
            resizeHandle->setBounds (juce::roundToInt (f.px (1026.0f)), ftrY, std::max (24, juce::roundToInt (36.0f * u)), ftrH);
        }

        // Inline Controls Drawer overlays the main body cleanly when open
        if (controlsDrawer != nullptr && controlsDrawer->isVisible())
        {
            const int pad = std::max (10, juce::roundToInt (20.0f * u));
            const int topY = std::max (34, juce::roundToInt (f.py (72.0f)));
            const int botY = std::min (getHeight() - 32, juce::roundToInt (f.py (484.0f)));
            controlsDrawer->setBounds (pad, topY, std::max (240, getWidth() - pad * 2), std::max (110, botY - topY));
        }
    }
}
