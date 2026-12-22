#include "MrLimiterView.h"

#include "../SetupSettings.h"
#include "../Theme.h"
#include "../ui/LookAndFeel.h"
#include "../ui/TablerIcons.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr const char* kScalePrefKey = "mrLimiter.defaultScale";

        juce::String middleDot() { return juce::String::fromUTF8 ("\xC2\xB7"); }
        juce::String minusSign() { return juce::String::fromUTF8 ("\xE2\x88\x92"); }

        juce::Rectangle<int> rectOnGrid (juce::Rectangle<int> bounds, float x, float y, float w, float h) noexcept
        {
            const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (PluginChrome::standardWidth);
            const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (PluginChrome::standardHeight);
            return { bounds.getX() + juce::roundToInt (x * sx),
                     bounds.getY() + juce::roundToInt (y * sy),
                     std::max (8, juce::roundToInt (w * sx)),
                     std::max (8, juce::roundToInt (h * sy)) };
        }

        juce::Rectangle<float> rectFOnGrid (juce::Rectangle<int> bounds, float x, float y, float w, float h) noexcept
        {
            const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (PluginChrome::standardWidth);
            const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (PluginChrome::standardHeight);
            return { static_cast<float> (bounds.getX()) + x * sx,
                     static_cast<float> (bounds.getY()) + y * sy,
                     w * sx,
                     h * sy };
        }

        double parseNumericValue (const juce::String& raw, bool& ok)
        {
            auto s = raw.trim().replace (minusSign(), "-");
            auto lower = s.toLowerCase();
            if (lower.endsWith ("dbtp")) s = s.dropLastCharacters (4).trim();
            else if (lower.endsWith ("dbfs")) s = s.dropLastCharacters (4).trim();
            else if (lower.endsWith ("db")) s = s.dropLastCharacters (2).trim();
            else if (lower.endsWith ("ms")) s = s.dropLastCharacters (2).trim();
            else if (lower.endsWith ("s"))
            {
                s = s.dropLastCharacters (1).trim();
                bool subOk = false;
                const double sec = parseNumericValue (s, subOk);
                ok = subOk;
                return sec * 1000.0;
            }

            if (s.isEmpty())
            {
                ok = false;
                return 0.0;
            }
            bool hasDigit = false;
            for (int i = 0; i < s.length(); ++i)
            {
                const auto ch = s[i];
                if (ch >= '0' && ch <= '9') { hasDigit = true; continue; }
                if ((ch == '+' || ch == '-') && i == 0) continue;
                if (ch == '.') continue;
                ok = false;
                return 0.0;
            }
            if (! hasDigit)
            {
                ok = false;
                return 0.0;
            }
            const double val = s.getDoubleValue();
            ok = std::isfinite (val);
            return val;
        }
    }

    // ------------------------------------------------------------------------- Face-radius-37 rotary knob LNF
    struct MrLimiterView::KnobLookAndFeel final : public juce::LookAndFeel_V4
    {
        explicit KnobLookAndFeel (const MrLimiterView& o) : owner (o) {}

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h,
                               float sliderPos, float startAngle, float endAngle,
                               juce::Slider& slider) override
        {
            const auto area = juce::Rectangle<float> (static_cast<float> (x), static_cast<float> (y),
                                                      static_cast<float> (w), static_cast<float> (h));
            const float cx = area.getCentreX();
            const float cy = area.getCentreY();
            const float radius = std::min (area.getWidth(), area.getHeight()) * 0.5f;
            const float s = radius / 52.0f;
            const float faceR = 37.0f * s;
            const float arcR  = 41.0f * s;
            const float tickIn = 46.0f * s;
            const float tickMinor = 48.0f * s;
            const float tickMajor = 51.0f * s;

            const int pIdx = slider.getProperties().getWithDefault ("paramIndex", 0);
            const auto arcCol = owner.bypassed ? colour::textDim
                              : (pIdx == 0 ? owner.ceilingColour()
                               : pIdx == 1 ? owner.inputColour()
                                           : owner.reductionColour());
            const auto trackBg    = colour::panel.interpolatedWith (colour::text, 0.22f);
            const auto tickStroke = colour::panel.interpolatedWith (colour::text, 0.26f);
            const auto dialBase   = colour::control.interpolatedWith (colour::text, 0.035f);
            const auto shadeCol   = colour::canvas.darker (0.65f);
            const bool focused    = slider.hasKeyboardFocus (false);

            // 33 radial ticks (-139..+139 deg)
            for (int k = 0; k <= 32; ++k)
            {
                const bool major = (k % 4 == 0);
                const float frac = static_cast<float> (k) / 32.0f;
                const float ang = startAngle + frac * (endAngle - startAngle);
                const float sn = std::sin (ang), cs = std::cos (ang);
                const float rOut = major ? tickMajor : tickMinor;
                g.setColour (major ? colour::textDim : tickStroke);
                g.drawLine (cx + tickIn * sn, cy - tickIn * cs,
                            cx + rOut * sn,   cy - rOut * cs,
                            std::max (0.8f, (major ? 1.55f : 1.0f) * s));
            }

            // Track arc
            juce::Path bgArc;
            bgArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, startAngle, endAngle, true);
            g.setColour (trackBg);
            g.strokePath (bgArc, juce::PathStrokeType (std::max (2.4f, 4.4f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // Value arc
            const float valAngle = startAngle + std::clamp (sliderPos, 0.0f, 1.0f) * (endAngle - startAngle);
            if (std::abs (valAngle - startAngle) > 0.005f)
            {
                juce::Path valArc;
                valArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, startAngle, valAngle, true);
                g.setColour (arcCol);
                g.strokePath (valArc, juce::PathStrokeType (std::max (2.4f, 4.4f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Drop shadow
            juce::ColourGradient shGrad (shadeCol.withAlpha (0.88f), cx, cy + 5.0f * s,
                                         shadeCol.withAlpha (0.0f), cx + 40.0f * s, cy + 5.0f * s, true);
            g.setGradientFill (shGrad);
            g.fillEllipse (cx - 40.0f * s, cy - 35.0f * s, 80.0f * s, 80.0f * s);

            // Outer rim + bevel + radial face
            g.setColour (shadeCol);
            g.fillEllipse (cx - faceR, cy - faceR, faceR * 2.0f, faceR * 2.0f);

            const float bevelR = std::max (2.0f, faceR - 2.0f * s);
            juce::ColourGradient bevGrad (dialBase.brighter (0.42f), cx, cy - bevelR,
                                          dialBase.interpolatedWith (colour::text, 0.19f), cx, cy + bevelR, false);
            bevGrad.addColour (0.34, dialBase);
            bevGrad.addColour (0.67, dialBase.interpolatedWith (shadeCol, 0.66f));
            g.setGradientFill (bevGrad);
            g.fillEllipse (cx - bevelR, cy - bevelR, bevelR * 2.0f, bevelR * 2.0f);

            const float capR = std::max (2.0f, faceR - 5.0f * s);
            juce::ColourGradient faceGrad (dialBase.brighter (0.15f), cx - capR * 0.05f, cy - capR * 0.44f,
                                           dialBase.interpolatedWith (shadeCol, 0.45f), cx + capR * 1.1f, cy + capR * 1.1f, true);
            g.setGradientFill (faceGrad);
            g.fillEllipse (cx - capR, cy - capR, capR * 2.0f, capR * 2.0f);

            const float innerRingR = std::max (1.5f, faceR - 7.0f * s);
            g.setColour (dialBase.interpolatedWith (colour::text, 0.10f));
            g.drawEllipse (cx - innerRingR, cy - innerRingR, innerRingR * 2.0f, innerRingR * 2.0f, 0.8f);

            // Pointer line + glowing tip dot
            const float sn = std::sin (valAngle), cs = std::cos (valAngle);
            g.setColour (colour::text);
            g.drawLine (cx + 11.0f * s * sn, cy - 11.0f * s * cs,
                        cx + 27.0f * s * sn, cy - 27.0f * s * cs,
                        std::max (1.8f, 3.1f * s));
            const float dotR = std::max (1.8f, 2.7f * s);
            g.setColour (arcCol);
            g.fillEllipse (cx + arcR * sn - dotR, cy - arcR * cs - dotR, dotR * 2.0f, dotR * 2.0f);

            if (focused)
            {
                g.setColour (colour::accent);
                g.drawEllipse (cx - arcR - 3.5f, cy - arcR - 3.5f, (arcR + 3.5f) * 2.0f, (arcR + 3.5f) * 2.0f, 1.6f);
            }
        }

        const MrLimiterView& owner;
    };

    // ------------------------------------------------------------------------- History / Curve / Spectrum Tab Button
    struct MrLimiterView::ViewTabButton final : public juce::Button
    {
        ViewTabButton (MrLimiterView& o, const juce::String& label)
            : juce::Button (label), owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (label);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = std::clamp (6.0f * s, 3.0f, 8.0f);
            const bool active = getToggleState();
            g.setColour (active ? colour::accent
                                : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::raised));
            g.fillRoundedRectangle (r, rad);
            g.setColour (active ? colour::accent : (hasKeyboardFocus (false) ? colour::accent : colour::line));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            g.setColour (active ? colour::onAccent : colour::text);
            g.setFont (font (std::clamp (13.0f * s, 9.0f, 16.0f), Weight::semibold));
            g.drawText (getName(), r, juce::Justification::centred, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrLimiterView& owner;
    };

    // ------------------------------------------------------------------------- Freeze / Span Pill Action Button
    struct MrLimiterView::PillActionButton final : public juce::Button
    {
        PillActionButton (MrLimiterView& o, const juce::String& name)
            : juce::Button (name), owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (name);
        }

        void setDisplayText (const juce::String& t)
        {
            if (text != t)
            {
                text = t;
                repaint();
            }
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = std::clamp (6.0f * s, 3.0f, 8.0f);
            const bool active = getToggleState();
            g.setColour (active ? colour::accent
                                : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::raised));
            g.fillRoundedRectangle (r, rad);
            g.setColour (active ? colour::accent : (hasKeyboardFocus (false) ? colour::accent : colour::line));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            g.setColour (active ? colour::onAccent : colour::text);
            g.setFont (font (std::clamp (12.0f * s, 8.5f, 15.0f), Weight::semibold));
            g.drawText (text.isNotEmpty() ? text : getName(), r.reduced (4.0f, 0.0f), juce::Justification::centred, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrLimiterView& owner;
        juce::String text;
    };

    // ------------------------------------------------------------------------- Editable Value Readout Box
    struct MrLimiterView::ValueReadoutButton final : public juce::Button
    {
        ValueReadoutButton (MrLimiterView& o, int pIdx)
            : juce::Button ("Edit value"), owner (o), paramIndex (pIdx)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = std::clamp (6.0f * s, 3.0f, 8.0f);
            const auto fieldBg = colour::canvas.interpolatedWith (colour::meterTrack, 0.42f);
            const auto hairCol = colour::panel.interpolatedWith (colour::text, 0.17f);
            g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : fieldBg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : hairCol);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const auto col = owner.bypassed ? colour::textDim
                           : (paramIndex == 0 ? owner.ceilingColour()
                            : paramIndex == 1 ? owner.inputColour()
                                              : owner.reductionColour());
            const float val = owner.readEffectiveParam (paramIndex);
            g.setColour (col.interpolatedWith (colour::text, 0.24f));
            g.setFont (monoFont (std::clamp (13.0f * s, 9.0f, 16.5f)));
            g.drawText (MrLimiterView::formatParamReadout (paramIndex, val), r.reduced (4.0f, 0.0f), juce::Justification::centred, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrLimiterView& owner;
        int paramIndex = 0;
    };

    // ------------------------------------------------------------------------- Upper Display + Meter Canvas
    struct MrLimiterView::LimiterPlotCanvas final : public juce::Component
    {
        explicit LimiterPlotCanvas (MrLimiterView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Limiter gain reduction history, transfer curve and live spectrum");
        }

        juce::Rectangle<float> plotRectLocal() const noexcept
        {
            const auto hostBounds = owner.getLocalBounds();
            const float sx = static_cast<float> (hostBounds.getWidth()) / static_cast<float> (PluginChrome::standardWidth);
            const float sy = static_cast<float> (hostBounds.getHeight()) / static_cast<float> (PluginChrome::standardHeight);
            return { 73.0f * sx - static_cast<float> (getX()),
                     138.0f * sy - static_cast<float> (getY()),
                     603.0f * sx,
                     150.0f * sy };
        }

        void updateProbeFromEvent (const juce::MouseEvent& e)
        {
            if (owner.activeView != ViewMode::history)
                return;
            const auto pr = plotRectLocal();
            if (pr.contains (e.position))
            {
                const float normX = std::clamp ((e.position.x - pr.getX()) / std::max (1.0f, pr.getWidth()), 0.0f, 1.0f);
                owner.setInspectNormX (normX);
            }
            else
            {
                owner.setInspectNormX (-1.0f);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override { updateProbeFromEvent (e); }
        void mouseDrag (const juce::MouseEvent& e) override { updateProbeFromEvent (e); }
        void mouseDown (const juce::MouseEvent& e) override { grabKeyboardFocus(); updateProbeFromEvent (e); }
        void mouseExit (const juce::MouseEvent&) override { owner.setInspectNormX (-1.0f); }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (owner.activeView != ViewMode::history)
                return false;
            const float step = key.getModifiers().isShiftDown() ? 0.01f : 0.05f;
            if (key == juce::KeyPress::leftKey)
            {
                const float cur = owner.probeNormX < 0.0f ? 1.0f : owner.probeNormX;
                owner.setInspectNormX (std::clamp (cur - step, 0.0f, 1.0f));
                return true;
            }
            if (key == juce::KeyPress::rightKey)
            {
                const float cur = owner.probeNormX < 0.0f ? 0.0f : owner.probeNormX;
                owner.setInspectNormX (std::clamp (cur + step, 0.0f, 1.0f));
                return true;
            }
            if (key == juce::KeyPress::escapeKey)
            {
                owner.setInspectNormX (-1.0f);
                return true;
            }
            return false;
        }

        void paint (juce::Graphics& g) override
        {
            const auto hostBounds = owner.getLocalBounds();
            const float sx = static_cast<float> (hostBounds.getWidth()) / static_cast<float> (PluginChrome::standardWidth);
            const float sy = static_cast<float> (hostBounds.getHeight()) / static_cast<float> (PluginChrome::standardHeight);
            const float s  = std::min (sx, sy);

            auto toLocal = [this, sx, sy] (float gx, float gy) -> juce::Point<float>
            {
                return { gx * sx - static_cast<float> (getX()), gy * sy - static_cast<float> (getY()) };
            };
            auto toLocalRect = [this, sx, sy] (float gx, float gy, float gw, float gh) -> juce::Rectangle<float>
            {
                return { gx * sx - static_cast<float> (getX()),
                         gy * sy - static_cast<float> (getY()),
                         gw * sx, gh * sy };
            };

            const auto fieldBg = colour::canvas.interpolatedWith (colour::meterTrack, 0.42f);
            const auto hairCol = colour::panel.interpolatedWith (colour::text, 0.17f);
            const auto axisCol = fieldBg.interpolatedWith (colour::text, 0.16f);
            const auto subGrid = fieldBg.interpolatedWith (colour::text, 0.08f);
            const auto roseCol = owner.reductionColour();
            const auto mintCol = owner.outputColour();
            const auto ceilCol = owner.ceilingColour();
            const float cardRad  = std::clamp ((currentLook().radius + 3.0f) * s, 5.0f, 14.0f);
            const float fieldRad = std::clamp (currentLook().radius * s, 4.0f, 11.0f);

            // Outer upper display card (16, 77, 928, 248)
            const auto outerCard = toLocalRect (16.0f, 77.0f, 928.0f, 248.0f);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (outerCard, cardRad);
            g.setColour (hairCol);
            g.drawRoundedRectangle (outerCard.reduced (0.5f), cardRad, 1.0f);

            // Legend items (honest sources only!)
            auto drawLegend = [&] (float gx, juce::Colour col, const juce::String& label, bool dashed)
            {
                const auto p1 = toLocal (gx, 102.0f);
                const auto p2 = toLocal (gx + 15.0f, 102.0f);
                g.setColour (col);
                if (dashed)
                {
                    const float dashes[2] { 3.0f * s, 3.0f * s };
                    g.drawDashedLine ({ p1, p2 }, dashes, 2, std::max (1.4f, 2.0f * s));
                }
                else
                {
                    g.drawLine ({ p1, p2 }, std::max (1.4f, 2.2f * s));
                }
                g.setColour (colour::text);
                g.setFont (font (std::clamp (12.0f * s, 8.5f, 15.0f), Weight::medium));
                g.drawText (label, toLocalRect (gx + 21.0f, 92.0f, 175.0f, 20.0f), juce::Justification::centredLeft, true);
            };

            if (owner.activeView == ViewMode::history)
            {
                drawLegend (290.0f, roseCol, "Reduction (GR)", false);
            }
            else if (owner.activeView == ViewMode::spectrum)
            {
                drawLegend (290.0f, mintCol, "Output", false);
                drawLegend (372.0f, colour::textDim, "Input", false);
            }
            else
            {
                drawLegend (290.0f, mintCol, "Transfer", false);
                drawLegend (376.0f, colour::textDim, "Unity", true);
                drawLegend (446.0f, ceilCol, "Ceiling", true);
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (12.0f * s, 8.5f, 14.5f), Weight::medium));
                g.drawText ("Static response", toLocalRect (560.0f, 92.0f, 136.0f, 20.0f), juce::Justification::centredRight, true);
            }

            // Left Plot Box (28, 125, 669, 188)
            const auto plotCard = toLocalRect (28.0f, 125.0f, 669.0f, 188.0f);
            g.setColour (fieldBg);
            g.fillRoundedRectangle (plotCard, fieldRad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
            g.drawRoundedRectangle (plotCard.reduced (0.5f), fieldRad, hasKeyboardFocus (false) ? 1.5f : 1.0f);

            const float x0 = toLocal (73.0f, 138.0f).x;
            const float x1 = toLocal (676.0f, 138.0f).x;
            const float y0 = toLocal (73.0f, 138.0f).y;
            const float y1 = toLocal (73.0f, 288.0f).y;
            const float pw = std::max (10.0f, x1 - x0);
            const float ph = std::max (10.0f, y1 - y0);

            const auto& hist = owner.frozen ? owner.frozenHistory : owner.liveHistory;
            const float shownGr = owner.frozen ? owner.frozenReductionDb : owner.reductionDb;
            const float maxWindowGr = owner.observedWindowMaxReductionDb(); // <= 0 dB

            if (owner.activeView == ViewMode::history)
            {
                // Auto-range GR scale cleanly in 6 dB steps (6, 12, 18, 24 dB)
                const float deepestAbs = std::max (std::abs (maxWindowGr), std::abs (shownGr));
                const float grMax = std::clamp (std::ceil (std::max (6.0f, deepestAbs) / 6.0f) * 6.0f, 6.0f, 24.0f);

                // Vertical time gridlines (-span .. Now)
                g.setFont (monoFont (std::clamp (10.5f * s, 8.0f, 13.0f)));
                for (int k = 0; k <= 8; ++k)
                {
                    const float gx = x0 + pw * static_cast<float> (k) / 8.0f;
                    g.setColour ((k % 2 == 1) ? subGrid : axisCol);
                    g.drawLine (gx, y0, gx, y1, 1.0f);
                    if (k % 2 == 0)
                    {
                        g.setColour (colour::textDim);
                        const double secAgo = static_cast<double> (owner.spanSeconds) * (1.0 - static_cast<double> (k) / 8.0);
                        const juce::String lbl = (k == 8) ? "Now"
                                                          : (minusSign() + juce::String (secAgo, std::abs (secAgo - std::round (secAgo)) < 0.05 ? 0 : 1) + " s");
                        const float lw = 48.0f * s;
                        float lx = gx - lw * 0.5f;
                        auto just = juce::Justification::centred;
                        if (k == 0) { lx = gx; just = juce::Justification::centredLeft; }
                        else if (k == 8) { lx = gx - lw; just = juce::Justification::centredRight; }
                        g.drawText (lbl, juce::Rectangle<float> (lx, y1 + 4.0f * s, lw, 15.0f * s), just, true);
                    }
                }

                // Horizontal GR dB gridlines (0 dB at top falling downward to -grMax at bottom)
                auto grToY = [&] (float grDb) -> float
                {
                    const float mag = std::clamp (-grDb, 0.0f, grMax);
                    return y0 + (mag / grMax) * ph;
                };

                const int rows = 4;
                for (int rIdx = 0; rIdx <= rows; ++rIdx)
                {
                    const float dbVal = -grMax * static_cast<float> (rIdx) / static_cast<float> (rows);
                    const float gy = grToY (dbVal);
                    g.setColour (rIdx == 0 ? colour::lineStrong : axisCol);
                    g.drawLine (x0, gy, x1, gy, 1.0f);
                    g.setColour (colour::textDim);
                    const juce::String lbl = (rIdx == 0) ? "0" : (minusSign() + juce::String (juce::roundToInt (-dbVal)));
                    g.drawText (lbl, juce::Rectangle<float> (plotCard.getX() + 4.0f * s, gy - 7.0f * s, (x0 - plotCard.getX()) - 12.0f * s, 14.0f * s),
                                juce::Justification::centredRight, false);
                }

                // "GR (dB)" axis label
                g.setColour (roseCol);
                g.setFont (font (std::clamp (9.8f * s, 7.5f, 12.0f), Weight::semibold));
                g.drawText ("GR", juce::Rectangle<float> (plotCard.getX() + 6.0f * s, y0 + 14.0f * s, 32.0f * s, 14.0f * s), juce::Justification::centred);

                // Plot observed GR history (never connecting across valid == false gaps!)
                const double latestT = hist.empty() ? owner.clockSec : hist.back().timeSec;
                const double startT  = latestT - static_cast<double> (owner.spanSeconds);
                bool anyVisible = false;
                juce::Point<float> lastValidPt { x1, y0 };

                size_t idx = 0;
                while (idx < hist.size())
                {
                    if (! hist[idx].valid || hist[idx].timeSec < startT - 0.1)
                    {
                        ++idx;
                        continue;
                    }
                    juce::Path strokePath;
                    juce::Path fillPath;
                    float segStartX = x0;
                    float segEndX = x0;
                    int segPts = 0;

                    while (idx < hist.size() && hist[idx].valid)
                    {
                        const auto& smp = hist[idx];
                        const double u = (smp.timeSec - startT) / static_cast<double> (owner.spanSeconds);
                        if (u >= -0.02 && u <= 1.02)
                        {
                            const float px = x0 + static_cast<float> (std::clamp (u, 0.0, 1.0)) * pw;
                            const float py = grToY (smp.reductionDb);
                            if (segPts == 0)
                            {
                                segStartX = px;
                                strokePath.startNewSubPath (px, py);
                                fillPath.startNewSubPath (px, y0);
                                fillPath.lineTo (px, py);
                            }
                            else
                            {
                                strokePath.lineTo (px, py);
                                fillPath.lineTo (px, py);
                            }
                            segEndX = px;
                            lastValidPt = { px, py };
                            ++segPts;
                            anyVisible = true;
                        }
                        ++idx;
                    }

                    if (segPts >= 2)
                    {
                        fillPath.lineTo (segEndX, y0);
                        fillPath.closeSubPath();
                        juce::Graphics::ScopedSaveState clip (g);
                        g.reduceClipRegion (juce::Rectangle<float> (x0, y0, pw, ph).toNearestInt());
                        juce::ColourGradient grGrad (roseCol.withAlpha (0.50f), x0, y0,
                                                     roseCol.withAlpha (0.08f), x0, y1, false);
                        g.setGradientFill (grGrad);
                        g.fillPath (fillPath);
                        g.setColour (roseCol);
                        g.strokePath (strokePath, juce::PathStrokeType (std::max (1.4f, 1.85f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    }
                    else if (segPts == 1)
                    {
                        g.setColour (roseCol);
                        g.fillEllipse (lastValidPt.x - 2.5f * s, lastValidPt.y - 2.5f * s, 5.0f * s, 5.0f * s);
                    }
                }

                // Latest sample endpoint dot
                if (anyVisible && ! owner.bypassed)
                {
                    const float r = std::max (2.2f, 3.0f * s);
                    g.setColour (roseCol);
                    g.fillEllipse (lastValidPt.x - r, lastValidPt.y - r, r * 2.0f, r * 2.0f);
                }

                // Bypass badge inside top-right of plot when bypassed (Ceiling setting is shown in Meter panel)
                if (owner.bypassed)
                {
                    const auto bypPill = toLocalRect (478.0f, 136.0f, 188.0f, 24.0f);
                    g.setColour (colour::raised);
                    g.fillRoundedRectangle (bypPill, 5.0f * s);
                    g.setColour (hairCol);
                    g.drawRoundedRectangle (bypPill, 5.0f * s, 1.0f);
                    g.setColour (colour::text);
                    g.setFont (font (std::clamp (11.5f * s, 8.5f, 14.0f), Weight::semibold));
                    g.drawText ("Bypassed " + middleDot() + " dry signal", bypPill, juce::Justification::centred, true);
                }

                // Empty-history honest state hint
                if (! anyVisible && ! owner.bypassed)
                {
                    g.setColour (colour::textDim);
                    g.setFont (font (std::clamp (12.0f * s, 9.0f, 15.0f), Weight::medium));
                    g.drawText ("Observing live gain reduction (GR-only history)",
                                juce::Rectangle<float> (x0, y0 + ph * 0.42f, pw, 22.0f * s), juce::Justification::centred, true);
                }

                // Pointer / keyboard inspection probe
                if (owner.probeNormX >= 0.0f && anyVisible)
                {
                    const float probeX = x0 + owner.probeNormX * pw;
                    const double probeT = startT + static_cast<double> (owner.probeNormX) * static_cast<double> (owner.spanSeconds);
                    const double agoSec = std::max (0.0, latestT - probeT);

                    // Find nearest valid sample
                    const HistorySample* nearest = nullptr;
                    double bestDist = 1.0e9;
                    for (const auto& smp : hist)
                    {
                        if (! smp.valid) continue;
                        const double d = std::abs (smp.timeSec - probeT);
                        if (d < bestDist)
                        {
                            bestDist = d;
                            nearest = &smp;
                        }
                    }

                    g.setColour (colour::text.withAlpha (0.80f));
                    g.drawLine (probeX, y0, probeX, y1, 1.2f);
                    if (nearest != nullptr && bestDist <= 0.35)
                    {
                        const float py = grToY (nearest->reductionDb);
                        g.setColour (roseCol);
                        g.fillEllipse (probeX - 3.5f * s, py - 3.5f * s, 7.0f * s, 7.0f * s);

                        const float tipW = 136.0f * s;
                        const float tipH = 46.0f * s;
                        const float tipX = (probeX + tipW + 10.0f * s < x1) ? (probeX + 8.0f * s) : (probeX - tipW - 8.0f * s);
                        const auto tipRect = juce::Rectangle<float> (tipX, y0 + 10.0f * s, tipW, tipH);
                        g.setColour (colour::panel.withAlpha (0.95f));
                        g.fillRoundedRectangle (tipRect, 6.0f * s);
                        g.setColour (colour::line);
                        g.drawRoundedRectangle (tipRect, 6.0f * s, 1.0f);
                        g.setFont (monoFont (std::clamp (11.0f * s, 8.5f, 13.5f)));
                        g.setColour (colour::text);
                        g.drawText (minusSign() + juce::String (agoSec, 2) + " s", tipRect.reduced (8.0f * s, 4.0f * s).removeFromTop (tipH * 0.45f), juce::Justification::centredLeft);
                        g.setColour (roseCol);
                        g.drawText ("GR " + MrLimiterView::formatSignedDb (nearest->reductionDb) + " dB",
                                    tipRect.reduced (8.0f * s, 4.0f * s).removeFromBottom (tipH * 0.48f), juce::Justification::centredLeft);
                    }
                }
            }
            else if (owner.activeView == ViewMode::spectrum)
            {
                // ============================================================ SPECTRUM VIEW (20 Hz..20 kHz, dBFS)
                using LS = LiveSpectrum;
                const auto plot = juce::Rectangle<float> (x0, y0, pw, ph);
                const auto xForHz = [&] (double hz)
                {
                    return x0 + pw * static_cast<float> (std::log (hz / LS::lowHz) / std::log (LS::highHz / LS::lowHz));
                };
                g.setFont (monoFont (std::clamp (10.5f * s, 8.0f, 13.0f)));
                for (const double hz : { 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 })
                {
                    const float gx = xForHz (hz);
                    g.setColour (axisCol);
                    g.drawLine (gx, y0, gx, y1, 1.0f);
                    const auto lbl = hz >= 1000.0 ? juce::String (juce::roundToInt (hz / 1000.0)) + "k" : juce::String (juce::roundToInt (hz));
                    g.setColour (colour::textDim);
                    g.drawText (lbl, juce::Rectangle<float> (gx - 20.0f * s, y1 + 4.0f * s, 40.0f * s, 15.0f * s), juce::Justification::centred, false);
                }
                for (int db = 0; db >= -90; db -= 18)
                {
                    const float gy = LS::yForDb (static_cast<float> (db), plot);
                    g.setColour (db == 0 ? colour::lineStrong : axisCol);
                    g.drawLine (x0, gy, x1, gy, 1.0f);
                    g.setColour (colour::textDim);
                    g.drawText (db == 0 ? juce::String ("0") : minusSign() + juce::String (-db),
                                juce::Rectangle<float> (plotCard.getX() + 4.0f * s, gy - 7.0f * s, (x0 - plotCard.getX()) - 12.0f * s, 14.0f * s),
                                juce::Justification::centredRight, false);
                }
                owner.outputSpectrum.paint (g, plot, xForHz, mintCol, std::max (1.2f, 1.6f * s));
                owner.inputSpectrum.paint (g, plot, xForHz, colour::textDim, std::max (1.0f, 1.2f * s), false);
                if (! owner.outputSpectrum.isVisible() && ! owner.inputSpectrum.isVisible())
                {
                    g.setColour (colour::textDim);
                    g.setFont (font (std::clamp (12.0f * s, 9.0f, 15.0f), Weight::medium));
                    g.drawText (owner.bypassed ? "Bypassed" : "Play to see the spectrum",
                                juce::Rectangle<float> (x0, y0 + ph * 0.42f, pw, 22.0f * s), juce::Justification::centred, true);
                }
            }
            else
            {
                // ============================================================ CURVE VIEW (-48..+12 dB)
                auto dbToX = [&] (double db) -> float { return x0 + pw * static_cast<float> ((db + 48.0) / 60.0); };
                auto dbToY = [&] (double db) -> float { return y1 - ph * static_cast<float> ((db + 48.0) / 60.0); };

                g.setFont (monoFont (std::clamp (10.5f * s, 8.0f, 13.0f)));
                for (int v = -48; v <= 12; v += 12)
                {
                    const float gx = dbToX (static_cast<double> (v));
                    const float gy = dbToY (static_cast<double> (v));
                    g.setColour (axisCol);
                    g.drawLine (gx, y0, gx, y1, 1.0f);
                    g.drawLine (x0, gy, x1, gy, 1.0f);
                    const juce::String lbl = (v > 0 ? "+" : (v < 0 ? minusSign() : "")) + juce::String (std::abs (v));
                    g.setColour (colour::textDim);
                    g.drawText (lbl, juce::Rectangle<float> (plotCard.getX() + 4.0f * s, gy - 7.0f * s, (x0 - plotCard.getX()) - 12.0f * s, 14.0f * s), juce::Justification::centredRight, false);
                    g.drawText (lbl, juce::Rectangle<float> (gx - 20.0f * s, y1 + 4.0f * s, 40.0f * s, 15.0f * s), juce::Justification::centred, false);
                }

                // Dashed Unity reference diagonal
                {
                    const float dashes[2] { 3.0f * s, 4.0f * s };
                    g.setColour (colour::textDim);
                    g.drawDashedLine ({ { x0, y1 }, { x1, y0 } }, dashes, 2, std::max (1.0f, 1.2f * s));
                }

                const double ceilDb = static_cast<double> (owner.readEffectiveParam (0));
                const double gainDb = static_cast<double> (owner.readEffectiveParam (1));
                const double kneeIn = std::clamp (ceilDb - gainDb, -48.0, 12.0);

                // Dashed Ceiling guide
                {
                    const float dashes[2] { 5.0f * s, 5.0f * s };
                    const float cy = dbToY (ceilDb);
                    g.setColour (ceilCol);
                    g.drawDashedLine ({ { x0, cy }, { x1, cy } }, dashes, 2, std::max (1.1f, 1.4f * s));
                }

                // Transfer curve: output = min(ceiling, input + gain)
                {
                    juce::Graphics::ScopedSaveState clip (g);
                    g.reduceClipRegion (juce::Rectangle<float> (x0, y0, pw, ph).toNearestInt());
                    juce::Path transfer;
                    constexpr int steps = 120;
                    for (int i = 0; i <= steps; ++i)
                    {
                        const double inDb = -48.0 + 60.0 * static_cast<double> (i) / static_cast<double> (steps);
                        const double outDb = MrLimiterView::evaluateStaticTransferDb (inDb, ceilDb, gainDb);
                        const float px = dbToX (inDb);
                        const float py = dbToY (outDb);
                        if (i == 0) transfer.startNewSubPath (px, py); else transfer.lineTo (px, py);
                    }
                    g.setColour (mintCol);
                    g.strokePath (transfer, juce::PathStrokeType (std::max (1.8f, 2.3f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }

                // Knee dot at (ceiling - gain, ceiling) when in plot range
                if (ceilDb - gainDb >= -48.0 && ceilDb - gainDb <= 12.0)
                {
                    const float kx = dbToX (kneeIn);
                    const float ky = dbToY (ceilDb);
                    const float r = std::max (3.5f, 4.8f * s);
                    g.setColour (mintCol);
                    g.fillEllipse (kx - r, ky - r, r * 2.0f, r * 2.0f);
                    g.setColour (fieldBg);
                    g.drawEllipse (kx - r, ky - r, r * 2.0f, r * 2.0f, std::max (1.1f, 1.5f * s));
                }

                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (11.5f * s, 8.5f, 14.0f), Weight::semibold));
                g.drawText (owner.bypassed ? ("Output (dB)  " + middleDot() + "  Bypassed") : "Output (dB)",
                            toLocalRect (84.0f, 141.0f, 200.0f, 18.0f), juce::Justification::centredLeft, true);
                g.drawText ("Input (dB)", toLocalRect (560.0f, 267.0f, 108.0f, 18.0f), juce::Justification::centredRight, true);
            }

            // ============================================================ RIGHT METER PANEL (709, 89, 223, 224)
            const auto meterBox = toLocalRect (709.0f, 89.0f, 223.0f, 224.0f);
            g.setColour (fieldBg);
            g.fillRoundedRectangle (meterBox, fieldRad);
            g.setColour (colour::line);
            g.drawRoundedRectangle (meterBox.reduced (0.5f), fieldRad, 1.0f);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.5f), Weight::semibold));
            g.drawText ("GAIN REDUCTION", toLocalRect (725.0f, 100.0f, 175.0f, 16.0f), juce::Justification::centredLeft, true);

            // Big signed GR value + dB unit
            g.setColour (roseCol);
            g.setFont (monoFont (std::clamp (30.0f * s, 18.0f, 38.0f)));
            g.drawText (MrLimiterView::formatSignedDb (shownGr),
                        toLocalRect (724.0f, 118.0f, 150.0f, 36.0f), juce::Justification::centredLeft, true);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (14.0f * s, 10.0f, 17.0f), Weight::semibold));
            g.drawText ("dB", toLocalRect (874.0f, 130.0f, 40.0f, 22.0f), juce::Justification::centredRight, true);

            // 37-segment horizontal meter growing RIGHT-TO-LEFT over 0 to -24 dB
            constexpr int kSegments = 37;
            const float mag24 = std::clamp (-shownGr, 0.0f, 24.0f);
            const int litCount = juce::roundToInt (static_cast<float> (kSegments) * mag24 / 24.0f);
            const auto unlitCol = fieldBg.interpolatedWith (colour::text, 0.16f);
            for (int k = 0; k < kSegments; ++k)
            {
                const bool hot = (k < litCount);
                const auto seg = toLocalRect (911.0f - static_cast<float> (k) * 5.1f, 162.0f, 3.9f, 16.0f);
                g.setColour (hot ? roseCol : unlitCol);
                g.fillRoundedRectangle (seg, std::max (0.8f, 1.0f * s));
            }

            // Scale labels: -24, -18, -12, -6, 0
            g.setColour (colour::textDim);
            g.setFont (monoFont (std::clamp (10.2f * s, 7.5f, 12.5f)));
            for (int k = 0; k <= 4; ++k)
            {
                const int val = 24 - k * 6;
                const juce::String lbl = (k < 4) ? (minusSign() + juce::String (val)) : "0";
                const float lx = toLocal (727.0f + static_cast<float> (k) * 46.6f, 184.0f).x;
                const float lw = 34.0f * s;
                float drawX = lx - lw * 0.5f;
                auto just = juce::Justification::centred;
                if (k == 0) { drawX = lx - 4.0f * s; just = juce::Justification::centredLeft; }
                else if (k == 4) { drawX = lx - lw + 4.0f * s; just = juce::Justification::centredRight; }
                g.drawText (lbl, juce::Rectangle<float> (drawX, toLocal (727.0f, 182.0f).y, lw, 14.0f * s), just, false);
            }

            // Divider
            g.setColour (axisCol);
            const float mDivY = toLocal (725.0f, 205.0f).y;
            g.drawLine (toLocal (725.0f, 205.0f).x, mDivY, toLocal (916.0f, 205.0f).x, mDivY, 1.0f);

            // Honest GR-only summary rows (NO fabricated Input/Output peaks!)
            auto drawStatRow = [&] (float gy, juce::Colour dotCol, const juce::String& label, const juce::String& value)
            {
                const auto pt = toLocal (728.0f, gy);
                const float r = std::clamp (3.0f * s, 2.0f, 4.5f);
                g.setColour (dotCol);
                g.fillEllipse (pt.x - r, pt.y - r, r * 2.0f, r * 2.0f);
                g.setColour (colour::text);
                g.setFont (font (std::clamp (11.8f * s, 8.5f, 14.5f), Weight::medium));
                g.drawText (label, toLocalRect (738.0f, gy - 9.0f, 108.0f, 18.0f), juce::Justification::centredLeft, true);
                g.setColour (dotCol);
                g.setFont (monoFont (std::clamp (12.0f * s, 8.5f, 15.0f)));
                g.drawText (value, toLocalRect (844.0f, gy - 9.0f, 72.0f, 18.0f), juce::Justification::centredRight, true);
            };

            drawStatRow (225.0f, roseCol, "Max reduction", MrLimiterView::formatSignedDb (maxWindowGr) + " dB");
            drawStatRow (251.0f, ceilCol, "Ceiling setting", MrLimiterView::formatParamReadout (0, owner.readEffectiveParam (0)));
            drawStatRow (277.0f, colour::textDim, "Latency", juce::String (owner.cachedLatencySamples) + " smp");

            // Honest source / window footer caption
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (10.5f * s, 8.0f, 13.0f), Weight::medium));
            const juce::String footNote = owner.bypassed ? ("Bypassed  " + middleDot() + "  dry signal")
                                        : owner.frozen   ? ("Frozen  " + middleDot() + "  " + juce::String (owner.spanSeconds) + " s window")
                                                         : ("Observed GR  " + middleDot() + "  " + juce::String (owner.spanSeconds) + " s window");
            g.drawText (footNote, toLocalRect (725.0f, 293.0f, 192.0f, 16.0f), juce::Justification::centredLeft, true);
        }

        MrLimiterView& owner;
    };

    // ------------------------------------------------------------------------- Pure math & formatting helpers
    double MrLimiterView::evaluateStaticTransferDb (double inputDb, double ceilingDb, double gainDb) noexcept
    {
        return std::min (ceilingDb, inputDb + gainDb);
    }

    juce::String MrLimiterView::formatSignedDb (double db)
    {
        if (std::abs (db) < 0.05)
            return "0.0";
        return (db > 0.0 ? "+" : minusSign()) + juce::String (std::abs (db), 1);
    }

    juce::String MrLimiterView::formatParamReadout (int paramIndex, double value)
    {
        if (paramIndex == 2) // Release (ms)
            return juce::String (value, value < 10.0 ? 1 : 0) + " ms";
        if (paramIndex == 1) // Input gain (0..+24 dB, keep '+' for positive!)
        {
            if (value > 0.05)
                return "+" + juce::String (value, 1) + " dB";
            return "0.0 dB";
        }
        // Ceiling (-12..0 dB)
        return formatSignedDb (value) + " dB";
    }

    // ------------------------------------------------------------------------- Scale persistence
    float MrLimiterView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (kScalePrefKey, static_cast<double> (defaultScale)));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrLimiterView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (kScalePrefKey, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrLimiterView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (kScalePrefKey);
        props.saveIfNeeded();
    }

    // ------------------------------------------------------------------------- Lifecycle
    MrLimiterView::MrLimiterView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        // Query actual processor latency once at construction (never fabricate 1.5 ms!)
        if (auto tmp = dsp::createEffect (dsp::EffectType::limiter))
        {
            tmp->prepare (48000.0, 256);
            cachedLatencySamples = tmp->latencySamples();
        }

        // 1. Construct and attach PluginChrome FIRST
        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::limiter, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next)
        {
            if (onScaleRequested)
                onScaleRequested (next);
        };
        chrome->onSaveDefaultScale = [] (float cur) { saveDefaultScale (cur); };
        chrome->onResetDefaultScale = [] { resetDefaultScale(); };
        chrome->attachToHost();

        knobLnf = std::make_unique<KnobLookAndFeel> (*this);

        // 2. Upper plot canvas + tabs + Freeze + Span selector
        plotCanvas = std::make_unique<LimiterPlotCanvas> (*this);
        addAndMakeVisible (*plotCanvas);

        historyTabBtn = std::make_unique<ViewTabButton> (*this, "History");
        historyTabBtn->setTooltip ("Observed gain reduction history over time");
        historyTabBtn->onClick = [this] { setViewMode (ViewMode::history); };
        addAndMakeVisible (*historyTabBtn);

        curveTabBtn = std::make_unique<ViewTabButton> (*this, "Curve");
        curveTabBtn->setTooltip ("Static limiter transfer response (independent of Release)");
        curveTabBtn->onClick = [this] { setViewMode (ViewMode::curve); };
        addAndMakeVisible (*curveTabBtn);

        spectrumTabBtn = std::make_unique<ViewTabButton> (*this, "Spectrum");
        spectrumTabBtn->setTooltip ("Live spectrum of the sound going in and coming out");
        spectrumTabBtn->onClick = [this] { setViewMode (ViewMode::spectrum); };
        addAndMakeVisible (*spectrumTabBtn);

        freezeBtn = std::make_unique<PillActionButton> (*this, "Freeze");
        freezeBtn->setDisplayText ("Freeze");
        freezeBtn->setTooltip ("Pause or resume display scrolling only (never holds audio or transport)");
        freezeBtn->onClick = [this] { setFrozen (! frozen); };
        addAndMakeVisible (*freezeBtn);

        spanBtn = std::make_unique<PillActionButton> (*this, "History window");
        spanBtn->setDisplayText ("4 s");
        spanBtn->setTooltip ("Select history duration (2 s, 4 s, or 8 s)");
        spanBtn->onClick = [this]
        {
            juce::PopupMenu menu;
            for (int sec : { 2, 4, 8 })
                menu.addItem (juce::String (sec) + " s", true, spanSeconds == sec, [this, sec] { setWindowSeconds (sec); });
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (spanBtn.get()));
        };
        addAndMakeVisible (*spanBtn);

        // 3. Three registered parameter controls in exact order (0=ceiling, 1=gain, 2=release)
        const auto& specs = dsp::paramSpecs (dsp::EffectType::limiter);
        for (int i = 0; i < 3; ++i)
        {
            const auto& sp = specs[static_cast<size_t> (i)];
            auto& k = knobs[static_cast<size_t> (i)];
            k.getProperties().set ("paramIndex", i);
            k.setRange (static_cast<double> (sp.min), static_cast<double> (sp.max), 0.0);
            if (sp.logarithmic && sp.min > 0.0f)
                k.setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (sp.min) * static_cast<double> (sp.max)));
            k.setDoubleClickReturnValue (true, static_cast<double> (sp.defaultValue));
            k.setRotaryParameters (-2.42600766f, 2.42600766f, true);
            k.setTitle (sp.name);
            k.setTooltip (juce::String (sp.name) + " - Drag, Shift for fine, double-click to reset");
            k.setLookAndFeel (knobLnf.get());
            wireKnob (k, i);
            addAndMakeVisible (k);

            readouts[static_cast<size_t> (i)] = std::make_unique<ValueReadoutButton> (*this, i);
            readouts[static_cast<size_t> (i)]->setTitle ("Edit " + juce::String (sp.name));
            readouts[static_cast<size_t> (i)]->onClick = [this, i] { openNumericCallout (i, *readouts[static_cast<size_t> (i)]); };
            addAndMakeVisible (*readouts[static_cast<size_t> (i)]);
        }

        // Ensure PluginChrome Controls drawer sits on top
        chrome->attachToHost();

        studio.addListener (this);
        setViewMode (ViewMode::history);
        refresh();

        setSize (baseWidth, baseHeight);
        resized();

        lastTimerMs = juce::Time::getMillisecondCounterHiRes();
        startTimerHz (30);
    }

    MrLimiterView::~MrLimiterView()
    {
        stopTimer();
        studio.removeListener (this);
        for (auto& k : knobs)
            k.setLookAndFeel (nullptr);
    }

    // ------------------------------------------------------------------------- Model & telemetry
    model::Effect* MrLimiterView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrLimiterView::effect() const { return studio.project().findEffect (effectId); }

    int MrLimiterView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    float MrLimiterView::readEffectiveParam (int paramIndex) const
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::limiter);
        if (paramIndex < 0 || static_cast<size_t> (paramIndex) >= specs.size())
            return 0.0f;
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        float v = sp.defaultValue;
        if (const auto* e = effect())
            if (const auto it = e->params.find (sp.id); it != e->params.end())
                v = it->second;
        if (const int ch = channel(); ch >= 0)
            if (const auto a = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, sp.id))
                v = *a;
        return std::clamp (v, sp.min, sp.max);
    }

    void MrLimiterView::writeParam (int paramIndex, float value, bool checkpoint)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::limiter);
        if (paramIndex < 0 || static_cast<size_t> (paramIndex) >= specs.size())
            return;
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        const float clamped = std::clamp (value, sp.min, sp.max);
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            e->params[sp.id] = clamped;
        studio.changed();
    }

    void MrLimiterView::wireKnob (ui::Knob& knob, int paramIndex)
    {
        const auto id = std::string (dsp::paramSpecs (dsp::EffectType::limiter)[static_cast<size_t> (paramIndex)].id);
        knob.onDragStart = [this, id]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, id, true);
        };
        knob.onDragEnd = [this, id]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, id, false);
        };
        knob.onValueChange = [this, paramIndex]
        {
            if (refreshing) return;
            const bool needCheckpoint = ! knobs[static_cast<size_t> (paramIndex)].isMouseButtonDown();
            writeParam (paramIndex, static_cast<float> (knobs[static_cast<size_t> (paramIndex)].getValue()), needCheckpoint);
        };
    }

    void MrLimiterView::openNumericCallout (int paramIndex, juce::Component& target)
    {
        const auto& sp = dsp::paramSpecs (dsp::EffectType::limiter)[static_cast<size_t> (paramIndex)];

        struct NumericEditor final : public juce::Component
        {
            MrLimiterView& owner;
            int idx;
            juce::Label heading;
            juce::TextEditor input;
            juce::TextButton apply { "Apply" };

            NumericEditor (MrLimiterView& o, int pIdx, const juce::String& title)
                : owner (o), idx (pIdx)
            {
                heading.setText (title, juce::dontSendNotification);
                heading.setFont (font (13.0f, Weight::semibold));
                heading.setColour (juce::Label::textColourId, colour::text);
                addAndMakeVisible (heading);

                input.setFont (monoFont (13.0f));
                input.setText (MrLimiterView::formatParamReadout (idx, owner.readEffectiveParam (idx)), false);
                input.setSelectAllWhenFocused (true);
                input.onReturnKey = [this] { commitAndClose(); };
                addAndMakeVisible (input);

                apply.onClick = [this] { commitAndClose(); };
                addAndMakeVisible (apply);
                setSize (220, 96);
            }

            void commitAndClose()
            {
                (void) owner.commitValueText (idx, input.getText());
                if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
                    box->dismiss();
            }

            void paint (juce::Graphics& g) override { g.fillAll (colour::panel); }

            void resized() override
            {
                auto r = getLocalBounds().reduced (10);
                heading.setBounds (r.removeFromTop (20));
                r.removeFromTop (6);
                input.setBounds (r.removeFromTop (26));
                r.removeFromTop (6);
                apply.setBounds (r.removeFromTop (24).removeFromRight (72));
            }
        };

        auto ed = std::make_unique<NumericEditor> (*this, paramIndex, sp.name);
        juce::CallOutBox::launchAsynchronously (std::move (ed), target.getScreenBounds(), nullptr);
    }

    void MrLimiterView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        refreshing = true;
        const bool wasBypassed = bypassed;
        bypassed = e->bypassed;
        if (bypassed && ! wasBypassed && ! liveHistory.empty())
            liveHistory.push_back ({ clockSec, 0.0f, false }); // discontinuity marker on bypass

        for (int i = 0; i < 3; ++i)
        {
            if (! knobs[static_cast<size_t> (i)].isMouseButtonDown())
                knobs[static_cast<size_t> (i)].setValue (static_cast<double> (readEffectiveParam (i)), juce::dontSendNotification);
            if (readouts[static_cast<size_t> (i)] != nullptr)
                readouts[static_cast<size_t> (i)]->repaint();
        }
        if (chrome != nullptr)
            chrome->refreshFromModel();

        refreshing = false;
        repaint();
        if (plotCanvas != nullptr)
            plotCanvas->repaint();
    }

    void MrLimiterView::projectChanged() { refresh(); }

    void MrLimiterView::timerCallback()
    {
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        const double dtSec = std::clamp ((nowMs - lastTimerMs) * 0.001, 0.0, 0.25);
        lastTimerMs = nowMs;

        // Sync automated knobs without writing back
        refreshing = true;
        for (int i = 0; i < 3; ++i)
            if (! knobs[static_cast<size_t> (i)].isMouseButtonDown())
                knobs[static_cast<size_t> (i)].setValue (static_cast<double> (readEffectiveParam (i)), juce::dontSendNotification);
        refreshing = false;
        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        if (! externalTelemetryInjected)
        {
            const bool playing = studio.player().isPlaying();
            const double beat = studio.player().playheadBeat();
            const bool jumpedBack = (lastTransportBeat >= 0.0 && beat + 0.05 < lastTransportBeat);
            if (jumpedBack)
                clearHistory();
            lastTransportBeat = beat;

            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                cachedLatencySamples = fx->latencySamples();
                const float nowGr = std::min (0.0f, fx->gainReductionDb());
                if (setup::reducedMotionEnabled())
                    reductionDb = nowGr;
                else
                {
                    // 20% of the way back per 30 Hz tick, by elapsed time: a busy computer drops ticks,
                    // and the meter must not fall slower for it.
                    const auto back = 1.0f - static_cast<float> (std::pow (0.8, dtSec * 30.0));
                    reductionDb = nowGr < reductionDb ? nowGr : reductionDb + (nowGr - reductionDb) * back;
                }

                if (! bypassed)
                {
                    clockSec += dtSec;
                    if (! playing && wasPlaying)
                        liveHistory.push_back ({ clockSec, 0.0f, false }); // gap on transport stop
                    else if (playing || std::abs (nowGr) > 0.01f)
                        recordReduction (clockSec, nowGr, true);
                }
            }
            else
            {
                reductionDb = 0.0f;
            }
            wasPlaying = playing;
        }

        if (activeView == ViewMode::spectrum)
        {
            const auto* live = studio.player().builtInEffect (effectId);
            const double rate = studio.player().sampleRateInUse();
            inputSpectrum.update (live, rate);
            outputSpectrum.update (live, rate);
        }

        if (plotCanvas != nullptr && (! frozen || activeView == ViewMode::spectrum))
            plotCanvas->repaint();
    }

    // ------------------------------------------------------------------------- Public actions & test helpers
    void MrLimiterView::setViewMode (ViewMode mode)
    {
        activeView = mode;
        const bool isHist = (activeView == ViewMode::history);
        if (historyTabBtn != nullptr) historyTabBtn->setToggleState (isHist, juce::dontSendNotification);
        if (curveTabBtn != nullptr)   curveTabBtn->setToggleState (activeView == ViewMode::curve, juce::dontSendNotification);
        if (spectrumTabBtn != nullptr) spectrumTabBtn->setToggleState (activeView == ViewMode::spectrum, juce::dontSendNotification);
        if (freezeBtn != nullptr)     freezeBtn->setVisible (isHist);
        if (spanBtn != nullptr)       spanBtn->setVisible (isHist);
        if (! isHist)
            probeNormX = -1.0f;
        if (plotCanvas != nullptr)
            plotCanvas->repaint();
    }

    void MrLimiterView::setWindowSeconds (int seconds)
    {
        if (seconds != 2 && seconds != 4 && seconds != 8)
            return;
        spanSeconds = seconds;
        if (spanBtn != nullptr)
            spanBtn->setDisplayText (juce::String (spanSeconds) + " s");
        if (plotCanvas != nullptr)
            plotCanvas->repaint();
    }

    void MrLimiterView::setFrozen (bool f)
    {
        if (frozen == f)
            return;
        frozen = f;
        if (frozen)
        {
            frozenHistory = liveHistory;
            frozenReductionDb = reductionDb;
        }
        if (freezeBtn != nullptr)
            freezeBtn->setToggleState (frozen, juce::dontSendNotification);
        if (plotCanvas != nullptr)
            plotCanvas->repaint();
    }

    void MrLimiterView::clearHistory()
    {
        liveHistory.clear();
        if (! frozen)
            probeNormX = -1.0f;
        if (plotCanvas != nullptr)
            plotCanvas->repaint();
    }

    void MrLimiterView::pushObservedReductionSample (double timeSec, float grDb, bool valid)
    {
        externalTelemetryInjected = true;
        clockSec = std::max (clockSec, timeSec);
        if (valid)
            reductionDb = std::min (0.0f, grDb);
        recordReduction (timeSec, grDb, valid);
    }

    void MrLimiterView::recordReduction (double timeSec, float grDb, bool valid)
    {
        liveHistory.push_back ({ timeSec, std::min (0.0f, grDb), valid });
        while (liveHistory.size() > kMaxHistorySamples)
            liveHistory.pop_front();
        if (plotCanvas != nullptr && ! frozen)
            plotCanvas->repaint();
    }

    float MrLimiterView::observedWindowMaxReductionDb() const noexcept
    {
        const auto& hist = frozen ? frozenHistory : liveHistory;
        if (hist.empty())
            return 0.0f;
        const double latestT = hist.back().timeSec;
        const double startT  = latestT - static_cast<double> (spanSeconds);
        float deepest = 0.0f;
        for (const auto& smp : hist)
            if (smp.valid && smp.timeSec >= startT)
                deepest = std::min (deepest, smp.reductionDb);
        return deepest;
    }

    bool MrLimiterView::commitValueText (int paramIndex, const juce::String& text)
    {
        bool ok = false;
        const double v = parseNumericValue (text, ok);
        if (! ok)
            return false;
        writeParam (paramIndex, static_cast<float> (v), true);
        return true;
    }

    void MrLimiterView::setInspectNormX (float normX)
    {
        const float next = (normX < 0.0f) ? -1.0f : std::clamp (normX, 0.0f, 1.0f);
        if (std::abs (next - probeNormX) > 1.0e-4f)
        {
            probeNormX = next;
            if (plotCanvas != nullptr)
                plotCanvas->repaint();
        }
    }

    void MrLimiterView::selectBank (int bankIndex) { if (chrome != nullptr) chrome->selectBank (bankIndex); }
    void MrLimiterView::copyActiveBankToOther() { if (chrome != nullptr) chrome->copyActiveBankToOther(); }
    void MrLimiterView::restoreActiveBankToPreset() { if (chrome != nullptr) chrome->restoreActiveBankToPreset(); }
    int MrLimiterView::activeBankIndex() const noexcept { return chrome != nullptr ? chrome->activeBankIndex() : 0; }
    void MrLimiterView::setControlsDrawerOpen (bool open) { if (chrome != nullptr) chrome->setControlsDrawerOpen (open); }
    bool MrLimiterView::isControlsDrawerOpen() const noexcept { return chrome != nullptr && chrome->isControlsDrawerOpen(); }
    int MrLimiterView::controlsDrawerParamCount() const noexcept { return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0; }
    juce::String MrLimiterView::currentPresetLabel() const { return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default Clean"); }

    // ------------------------------------------------------------------------- Semantic colours
    juce::Colour MrLimiterView::ceilingColour() const noexcept
    {
        return currentLook().dark ? colour::band4 : colour::band4.interpolatedWith (colour::text, 0.29f);
    }

    juce::Colour MrLimiterView::inputColour() const noexcept
    {
        return currentLook().dark ? colour::band6 : colour::band6.interpolatedWith (colour::text, 0.32f);
    }

    juce::Colour MrLimiterView::outputColour() const noexcept
    {
        return currentLook().dark ? colour::band5 : colour::band5.interpolatedWith (colour::text, 0.32f);
    }

    juce::Colour MrLimiterView::reductionColour() const noexcept
    {
        return bypassed ? colour::textDim : colour::accent;
    }

    // ------------------------------------------------------------------------- Paint & layout
    void MrLimiterView::lookAndFeelChanged()
    {
        repaint();
        if (plotCanvas != nullptr)
            plotCanvas->repaint();
    }

    void MrLimiterView::paint (juce::Graphics& g)
    {
        if (chrome == nullptr)
            return;
        const float s = currentScale();
        chrome->paint (g, getLocalBounds(), s, true);

        const auto bounds = getLocalBounds();
        const auto hairCol = colour::panel.interpolatedWith (colour::text, 0.17f);
        const float cardRad = std::clamp ((currentLook().radius + 3.0f) * s, 5.0f, 14.0f);

        // Lower Control Deck card (16, 335, 928, 121)
        const auto lowerCard = rectFOnGrid (bounds, 16.0f, 335.0f, 928.0f, 121.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (lowerCard, cardRad);
        g.setColour (hairCol);
        g.drawRoundedRectangle (lowerCard.reduced (0.5f), cardRad, 1.0f);

        // Two equal vertical dividers
        for (int j = 1; j <= 2; ++j)
        {
            const float dx = 16.0f + static_cast<float> (j) * (928.0f / 3.0f);
            const auto dRect = rectFOnGrid (bounds, dx, 351.0f, 1.0f, 89.0f);
            g.setColour (hairCol);
            g.drawVerticalLine (juce::roundToInt (dRect.getX()), dRect.getY(), dRect.getBottom());
        }

        // Labels and ranges beside each of the 3 face-radius-37 knobs
        static constexpr std::array<float, 3> knobCentersX { 99.0f, 408.0f, 717.0f };
        const std::array<juce::String, 3> names { "Ceiling", "Input", "Release" };
        const std::array<juce::String, 3> ranges {
            minusSign() + "12 to 0 dB",
            "0 to +24 dB",
            "1 to 500 ms"
        };

        for (int i = 0; i < 3; ++i)
        {
            const float textX = knobCentersX[static_cast<size_t> (i)] + 72.0f;
            g.setColour (colour::text);
            g.setFont (font (std::clamp (14.5f * s, 10.0f, 18.0f), Weight::semibold));
            g.drawText (names[static_cast<size_t> (i)],
                        rectFOnGrid (bounds, textX, 353.0f, 120.0f, 22.0f),
                        juce::Justification::centredLeft, true);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.5f * s, 8.5f, 14.5f), Weight::medium));
            g.drawText (ranges[static_cast<size_t> (i)],
                        rectFOnGrid (bounds, textX, 417.0f, 120.0f, 18.0f),
                        juce::Justification::centredLeft, true);
        }
    }

    void MrLimiterView::resized()
    {
        if (chrome == nullptr)
            return;
        const auto bounds = getLocalBounds();
        const float s = currentScale();
        chrome->layout (bounds, s);

        plotCanvas->setBounds    (rectOnGrid (bounds, 16.0f, 77.0f, 928.0f, 248.0f));
        historyTabBtn->setBounds (rectOnGrid (bounds, 28.0f, 88.0f, 83.0f, 28.0f));
        curveTabBtn->setBounds   (rectOnGrid (bounds, 115.0f, 88.0f, 69.0f, 28.0f));
        spectrumTabBtn->setBounds (rectOnGrid (bounds, 188.0f, 88.0f, 88.0f, 28.0f));
        freezeBtn->setBounds     (rectOnGrid (bounds, 554.0f, 88.0f, 72.0f, 28.0f));
        spanBtn->setBounds       (rectOnGrid (bounds, 633.0f, 88.0f, 64.0f, 28.0f));

        static constexpr std::array<float, 3> knobCentersX { 99.0f, 408.0f, 717.0f };
        for (int i = 0; i < 3; ++i)
        {
            const float cx = knobCentersX[static_cast<size_t> (i)];
            knobs[static_cast<size_t> (i)].setBounds (rectOnGrid (bounds, cx - 52.0f, 394.0f - 52.0f, 104.0f, 104.0f));
            readouts[static_cast<size_t> (i)]->setBounds (rectOnGrid (bounds, cx + 72.0f, 381.0f, 114.0f, 28.0f));
        }
    }
}
