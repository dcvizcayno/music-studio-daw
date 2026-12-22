#include "MrGlueView.h"

#include "../SetupSettings.h"
#include "../ui/LookAndFeel.h"
#include "../ui/TablerIcons.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr float kPi = juce::MathConstants<float>::pi;
        constexpr float kKnobStartDeg = 221.0f; // -139 deg from 12 o'clock (278 deg sweep)
        constexpr float kKnobEndDeg   = 499.0f; // +139 deg from 12 o'clock

        constexpr const char* kParamIds[7] {
            "threshold", "ratio", "attack", "release", "scHpf", "makeup", "mix"
        };

        constexpr float kParamDefaults[7] {
            -12.0f, 1.0f, 4.0f, 4.0f, 60.0f, 0.0f, 1.0f
        };

        [[nodiscard]] juce::String utf8Minus()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92");
        }

        [[nodiscard]] juce::Colour fieldSurface() noexcept
        {
            return colour::canvas.interpolatedWith (colour::meterTrack, 0.42f);
        }

        [[nodiscard]] juce::Colour sectionHairline() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.17f);
        }

        [[nodiscard]] juce::Colour strokeLine() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.26f);
        }

        [[nodiscard]] juce::String formatChoice (int paramIdx, double v)
        {
            const auto& specs = dsp::mrGlue::specs();
            if (paramIdx < 0 || paramIdx >= static_cast<int> (specs.size()))
                return {};
            return juce::String::fromUTF8 (dsp::choiceName (specs[static_cast<size_t> (paramIdx)], static_cast<float> (v)).c_str());
        }

        [[nodiscard]] int choiceCountFor (int paramIdx) noexcept
        {
            const auto& specs = dsp::mrGlue::specs();
            if (paramIdx < 0 || paramIdx >= static_cast<int> (specs.size()))
                return 0;
            return dsp::choiceCount (specs[static_cast<size_t> (paramIdx)]);
        }

        [[nodiscard]] bool parseNumericInput (const juce::String& raw, double& outVal)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            s = s.replace ("db", "").replace ("hz", "").replace ("%", "").replace ("+", "").trim();
            if (s.isEmpty())
                return false;
            char* endPtr = nullptr;
            const std::string utf = s.toStdString();
            const double val = std::strtod (utf.c_str(), &endPtr);
            if (endPtr == utf.c_str() || ! std::isfinite (val))
                return false;
            // Allow trailing whitespace only
            while (*endPtr == ' ' || *endPtr == '\t')
                ++endPtr;
            if (*endPtr != '\0')
                return false;
            outVal = val;
            return true;
        }
    }

    // ==========================================================================
    // Local v5.1 Knob LookAndFeel (scoped strictly to MrGlueView's 7 ui::Knobs)
    // ==========================================================================
    struct MrGlueView::KnobLookAndFeel final : public juce::LookAndFeel_V4
    {
        explicit KnobLookAndFeel (MrGlueView& o) : owner (o) {}

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                               float startAngle, float endAngle, juce::Slider& s) override
        {
            const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
            const float side = std::min (bounds.getWidth(), bounds.getHeight());
            const float scale = side / 106.0f; // 106 logical px box -> arc radius 40, major tick 50
            const auto centre = bounds.getCentre();
            const float angle = startAngle + pos * (endAngle - startAngle);
            const int paramIdx = static_cast<int> (s.getProperties().getWithDefault ("mvsParamIndex", 0));
            const auto activeCol = owner.semanticColourForParam (paramIdx);
            const int stepCount = static_cast<int> (s.getProperties().getWithDefault ("mvsStepCount", 0));
            const int activeStep = stepCount > 1 ? std::clamp (static_cast<int> (std::lround (s.getValue())), 0, stepCount - 1) : -1;

            const auto& lk = currentLook();
            const juce::Colour dialBase = colour::control.interpolatedWith (colour::text, lk.dark ? 0.035f : -0.02f);
            const juce::Colour shade = colour::canvas.darker (lk.dark ? 0.65f : 0.22f);
            const juce::Colour ringBg = colour::panel.interpolatedWith (colour::text, 0.24f);
            const juce::Colour minorTickCol = strokeLine();
            const juce::Colour majorTickCol = colour::textDim;

            // 1. Perimeter radial ticks (33 ticks at full size; reduced density at small scales)
            const int totalTicks = scale < 0.72f ? 8 : 32;
            const int majorStride = scale < 0.72f ? 2 : 4;
            for (int k = 0; k <= totalTicks; ++k)
            {
                const bool major = (k % majorStride == 0) && (stepCount == 0);
                const float frac = static_cast<float> (k) / static_cast<float> (totalTicks);
                const float ta = startAngle + frac * (endAngle - startAngle);
                const float rIn  = 45.0f * scale;
                const float rOut = (major ? 50.0f : 47.0f) * scale;
                g.setColour (major ? majorTickCol : minorTickCol);
                g.drawLine ({ centre.getPointOnCircumference (rIn, ta),
                              centre.getPointOnCircumference (rOut, ta) },
                            std::max (0.75f, (major ? 1.5f : 1.0f) * scale));
            }

            // 2. Discrete step detent dots for Ratio (3), Attack (6), Release (5)
            if (stepCount > 1)
            {
                const float dotR = std::max (1.6f, 2.55f * scale);
                const float detentRadius = 48.0f * scale;
                for (int k = 0; k < stepCount; ++k)
                {
                    const float frac = static_cast<float> (k) / static_cast<float> (stepCount - 1);
                    const float ta = startAngle + frac * (endAngle - startAngle);
                    const auto pt = centre.getPointOnCircumference (detentRadius, ta);
                    g.setColour (k == activeStep ? activeCol : colour::textDim);
                    g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (pt));
                }
            }

            // 3. 278-degree track arc & value arc (exact 80-unit diameter -> r = 40)
            const float arcR = 40.0f * scale;
            const float arcStroke = std::max (2.0f, 4.2f * scale);
            {
                juce::Path track;
                track.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
                g.setColour (ringBg);
                g.strokePath (track, juce::PathStrokeType (arcStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            if (std::abs (angle - startAngle) > 0.01f)
            {
                juce::Path valArc;
                valArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, angle, true);
                g.setColour (activeCol);
                g.strokePath (valArc, juce::PathStrokeType (arcStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // 4. Cast shadow, metallic alloy bevel, and radial knob dome
            {
                const float shR = 37.5f * scale;
                const auto shCenter = centre.translated (0.0f, 3.0f * scale);
                juce::ColourGradient shGrad (shade.withAlpha (lk.dark ? 0.82f : 0.28f), shCenter.x, shCenter.y,
                                             shade.withAlpha (0.0f), shCenter.x + shR, shCenter.y, true);
                g.setGradientFill (shGrad);
                g.fillEllipse (juce::Rectangle<float> (shR * 2.0f, shR * 2.0f).withCentre (shCenter));
            }
            {
                const float outerR = 35.8f * scale;
                g.setColour (shade);
                g.fillEllipse (juce::Rectangle<float> (outerR * 2.0f, outerR * 2.0f).withCentre (centre));

                const float alloyR = 34.7f * scale;
                juce::ColourGradient alloyGrad (dialBase.interpolatedWith (colour::text, 0.36f), centre.x, centre.y - alloyR,
                                                dialBase.interpolatedWith (colour::text, 0.22f), centre.x, centre.y + alloyR, false);
                alloyGrad.addColour (0.35, dialBase.interpolatedWith (colour::text, 0.08f));
                alloyGrad.addColour (0.68, dialBase.interpolatedWith (shade, 0.50f));
                g.setGradientFill (alloyGrad);
                g.fillEllipse (juce::Rectangle<float> (alloyR * 2.0f, alloyR * 2.0f).withCentre (centre));

                const float midR = 33.0f * scale;
                g.setColour (dialBase);
                g.fillEllipse (juce::Rectangle<float> (midR * 2.0f, midR * 2.0f).withCentre (centre));

                const float faceR = 31.0f * scale;
                juce::ColourGradient faceGrad (dialBase.brighter (lk.dark ? 0.14f : 0.35f),
                                               centre.x - faceR * 0.12f, centre.y - faceR * 0.44f,
                                               dialBase.interpolatedWith (shade, lk.dark ? 0.45f : 0.18f),
                                               centre.x + faceR * 0.65f, centre.y + faceR * 0.72f, true);
                faceGrad.addColour (0.50, dialBase);
                g.setGradientFill (faceGrad);
                g.fillEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre));
                g.setColour (shade.withAlpha (0.85f));
                g.drawEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre), std::max (0.6f, 0.8f * scale));

                const float rimR = 29.5f * scale;
                g.setColour (dialBase.interpolatedWith (colour::text, 0.12f));
                g.drawEllipse (juce::Rectangle<float> (rimR * 2.0f, rimR * 2.0f).withCentre (centre), std::max (0.5f, 0.8f * scale));

                if (scale >= 0.75f)
                {
                    g.setColour (dialBase.interpolatedWith (colour::text, 0.13f).withAlpha (0.35f));
                    for (int j = 0; j < 7; ++j)
                    {
                        const float rr = (12.0f + static_cast<float> (j) * 2.2f) * scale;
                        g.drawEllipse (juce::Rectangle<float> (rr * 2.0f, rr * 2.0f).withCentre (centre), 0.35f * scale);
                    }
                }
            }

            // 5. High-contrast pointer line + endpoint dot on value ring (non-color-only state cue)
            {
                const auto p0 = centre.getPointOnCircumference (10.0f * scale, angle);
                const auto p1 = centre.getPointOnCircumference (27.0f * scale, angle);
                g.setColour (shade.withAlpha (0.9f));
                g.drawLine ({ p0, p1 }, std::max (2.0f, 4.0f * scale));
                g.setColour (colour::text);
                g.drawLine ({ p0, p1 }, std::max (1.4f, 2.7f * scale));

                const auto dotPt = centre.getPointOnCircumference (arcR, angle);
                const float dotR = std::max (2.0f, 3.3f * scale);
                g.setColour (activeCol);
                g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt));
                g.setColour (fieldSurface());
                g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt), std::max (0.7f, 1.0f * scale));
            }

            // 6. Keyboard focus ring
            if (s.hasKeyboardFocus (false))
            {
                const float focusR = 50.5f * scale;
                g.setColour (colour::accent);
                g.drawEllipse (juce::Rectangle<float> (focusR * 2.0f, focusR * 2.0f).withCentre (centre), std::max (1.4f, 1.8f * scale));
            }
        }

    private:
        MrGlueView& owner;
    };

    // ==========================================================================
    // Interactive Detector HPF Response Graph (10 Hz..1 kHz log, 0..-24 dB)
    // ==========================================================================
    struct MrGlueView::DetectorGraph final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit DetectorGraph (MrGlueView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Detector response graph");
            setDescription ("Drag horizontally to adjust sidechain high-pass filter cutoff between Off (20 Hz) and 250 Hz");
            setTooltip ("Drag horizontally to set SC HPF cutoff (20 Hz = Off, up to 250 Hz; Escape cancels)");
            setMouseCursor (juce::MouseCursor::CrosshairCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float sx = r.getWidth() / 181.0f;
            const float sy = r.getHeight() / 122.0f;
            const float s = std::min (sx, sy);

            const juce::Colour field = fieldSurface();
            const juce::Colour detCol = owner.detectorColour();
            const juce::Colour gridCol = field.interpolatedWith (colour::text, 0.12f);
            const juce::Colour minorVCol = field.interpolatedWith (colour::text, 0.062f);
            const juce::Colour majorVCol = colour::panel.interpolatedWith (colour::text, 0.14f);
            const float rad = std::clamp (7.0f * s, 4.0f, 12.0f);

            g.setColour (field);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            // Inner plot coords match SVG (30..211 -> plot x=14..167, y=9..94; 0 dB at y=18, -24 dB at y=92.88)
            const float plotL = 14.0f * sx;
            const float plotR = 167.0f * sx;
            const float plotW = std::max (8.0f, plotR - plotL);
            const float plotTop = 9.0f * sy;
            const float plotBot = 94.0f * sy;
            const float y0Db = 18.0f * sy;
            const float pxPerDb = 3.12f * sy;

            auto xForFreq = [&] (double f) -> float
            {
                const double norm = std::log10 (std::max (10.0, f) / 10.0) * 0.5;
                return plotL + static_cast<float> (norm) * plotW;
            };
            auto yForDb = [&] (double db) -> float
            {
                return y0Db - static_cast<float> (std::max (-24.0, std::min (0.0, db))) * pxPerDb;
            };

            // Horizontal dB gridlines: 0, -6, -12, -18, -24 dB
            for (const double db : { 0.0, -6.0, -12.0, -18.0, -24.0 })
            {
                if (s < 0.65f && (db == -6.0 || db == -18.0))
                    continue;
                const float y = yForDb (db);
                g.setColour (db == 0.0 ? strokeLine() : gridCol);
                g.drawLine (plotL, y, plotR, y, 1.0f);
            }

            // Vertical log frequency gridlines: 10..100..1000 Hz (reduce minor density at compact sizes)
            for (const double f : { 10.0, 20.0, 30.0, 40.0, 50.0, 60.0, 70.0, 80.0, 90.0,
                                    100.0, 200.0, 300.0, 400.0, 500.0, 600.0, 700.0, 800.0, 900.0, 1000.0 })
            {
                const bool decade = (f == 10.0 || f == 100.0 || f == 1000.0);
                if (! decade && s < 0.72f)
                    continue;
                const float x = xForFreq (f);
                g.setColour (decade ? majorVCol : minorVCol);
                g.drawLine (x, plotTop, x, plotBot, 1.0f);
            }

            // Static Butterworth HPF response curve (flat 0 dB unity line when Off <= 20.5 Hz)
            const double cutoffHz = owner.scHpfKnob.getValue();
            const bool hpfOn = cutoffHz > 20.5;
            const double sr = 48000.0;

            juce::Path curve;
            constexpr int numPts = 120;
            for (int k = 0; k <= numPts; ++k)
            {
                const double f = 10.0 * std::pow (10.0, static_cast<double> (k) / 60.0);
                const double db = hpfOn ? MrGlueView::detectorResponseDb (f, cutoffHz, sr) : 0.0;
                const float px = xForFreq (f);
                const float py = yForDb (db);
                if (k == 0)
                    curve.startNewSubPath (px, py);
                else
                    curve.lineTo (px, py);
            }

            // What the detector hears right now: the input after this filter (ADR-0209)
            if (owner.detectorHearsItself())
                owner.detectorSpectrum.paint (g, { plotL, plotTop, plotW, plotBot - plotTop },
                                              [&] (double hz) { return xForFreq (hz); }, colour::text, std::max (0.8f, 1.0f * s), true,
                                              [&] (double hz) { return hpfOn ? MrGlueView::detectorResponseDb (hz, cutoffHz, sr) : 0.0; });

            juce::Path fillPath (curve);
            fillPath.lineTo (plotR, plotBot);
            fillPath.lineTo (plotL, plotBot);
            fillPath.closeSubPath();

            juce::ColourGradient fillGrad (detCol.withAlpha (owner.bypassed ? 0.14f : 0.36f), 0.0f, y0Db,
                                           detCol.withAlpha (0.018f), 0.0f, plotBot, false);
            g.setGradientFill (fillGrad);
            g.fillPath (fillPath);

            g.setColour (detCol);
            g.strokePath (curve, juce::PathStrokeType (std::max (1.4f, 2.2f * s),
                                                       juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));

            // Dashed cutoff marker + dot only when HPF is active (> 20.5 Hz)
            if (hpfOn)
            {
                const float cx = xForFreq (cutoffHz);
                const float cy = yForDb (MrGlueView::detectorResponseDb (cutoffHz, cutoffHz, sr));

                const float dashLen[2] { std::max (2.0f, 3.0f * s), std::max (2.0f, 3.0f * s) };
                juce::Path dashed;
                juce::Path lineP;
                lineP.startNewSubPath (cx, plotTop - 1.0f * sy);
                lineP.lineTo (cx, plotBot);
                juce::PathStrokeType (std::max (0.9f, 1.1f * s)).createDashedStroke (dashed, lineP, dashLen, 2);
                g.setColour (detCol);
                g.fillPath (dashed);

                const float dotR = std::max (2.6f, 4.1f * s);
                g.setColour (detCol);
                g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre ({ cx, cy }));
                g.setColour (field);
                g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre ({ cx, cy }), std::max (1.0f, 1.5f * s));
            }

            // Axis labels: 10, 100, 1k Hz (at compact sizes keep 10 and 1k Hz cleanly readable)
            const int lblY = juce::roundToInt (99.0f * sy);
            const int lblH = std::max (11, juce::roundToInt (18.0f * sy));
            g.setColour (colour::textDim);
            g.setFont (monoFont (std::clamp (11.0f * s, 8.0f, 16.0f)));
            g.drawFittedText ("10", juce::Rectangle<int> (juce::roundToInt (plotL), lblY, juce::roundToInt (36.0f * sx), lblH),
                              juce::Justification::centredLeft, 1);
            if (s >= 0.68f)
                g.drawFittedText ("100", juce::Rectangle<int> (juce::roundToInt (xForFreq (100.0) - 24.0f * sx), lblY, juce::roundToInt (48.0f * sx), lblH),
                                  juce::Justification::centred, 1);
            g.drawFittedText ("1k Hz", juce::Rectangle<int> (juce::roundToInt (plotR - 50.0f * sx), lblY, juce::roundToInt (50.0f * sx), lblH),
                              juce::Justification::centredRight, 1);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.openReadoutEditor (dsp::mrGlue::scHpfIndex);
                return;
            }
            grabKeyboardFocus();
            owner.beginGraphDrag();
            owner.updateGraphDrag (normXFor (e.position.x));
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (owner.graphDragging)
                owner.updateGraphDrag (normXFor (e.position.x));
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (owner.graphDragging)
                owner.endGraphDrag (false);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey && owner.graphDragging)
            {
                owner.endGraphDrag (true);
                return true;
            }
            if (k == juce::KeyPress::leftKey || k == juce::KeyPress::downKey)
            {
                owner.stepParamByKey (dsp::mrGlue::scHpfIndex, -1, k.getModifiers().isShiftDown());
                return true;
            }
            if (k == juce::KeyPress::rightKey || k == juce::KeyPress::upKey)
            {
                owner.stepParamByKey (dsp::mrGlue::scHpfIndex, +1, k.getModifiers().isShiftDown());
                return true;
            }
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.openReadoutEditor (dsp::mrGlue::scHpfIndex);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override
        {
            if (owner.graphDragging)
                owner.endGraphDrag (false);
            repaint();
        }

    private:
        [[nodiscard]] float normXFor (float localX) const noexcept
        {
            const float sx = static_cast<float> (getWidth()) / 181.0f;
            const float plotL = 14.0f * sx;
            const float plotW = std::max (1.0f, 153.0f * sx);
            return std::clamp ((localX - plotL) / plotW, 0.0f, 1.0f);
        }

        MrGlueView& owner;
    };

    // ==========================================================================
    // Accessible Inset Value Readout (104 x 26 pill: menu for stepped, inline editor for continuous)
    // ==========================================================================
    struct MrGlueView::ValueReadout final : public juce::Component, public juce::SettableTooltipClient
    {
        ValueReadout (MrGlueView& o, int idx) : owner (o), paramIndex (idx), stepped (choiceCountFor (idx) > 0)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            const auto& sp = dsp::mrGlue::specs()[static_cast<size_t> (idx)];
            setTitle (juce::String (sp.name) + " value");
            setTooltip (stepped ? ("Choose " + juce::String (sp.name) + " option")
                                : ("Click or press Enter to type " + juce::String (sp.name) + " value"));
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
            const float s = std::min (r.getWidth() / 104.0f, r.getHeight() / 26.0f);
            const float rad = std::clamp (6.0f * s, 3.0f, 9.0f);
            const auto& lk = currentLook();
            const juce::Colour bg = hovered ? fieldSurface().interpolatedWith (colour::controlHover, 0.35f) : fieldSurface();

            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (true) ? colour::accent : (hovered ? strokeLine() : sectionHairline()));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (true) ? 1.5f : 1.0f);

            if (inlineEditor != nullptr && inlineEditor->isVisible())
                return;

            const juce::Colour baseCol = owner.semanticColourForParam (paramIndex);
            const juce::Colour ink = owner.bypassed
                ? colour::textDim
                : baseCol.interpolatedWith (colour::text, lk.dark ? 0.31f : 0.14f);

            g.setColour (ink);
            g.setFont (monoFont (std::clamp (13.8f * s, 8.5f, 22.0f)));
            auto textArea = getLocalBounds().reduced (std::max (2, juce::roundToInt (4.0f * s)), 0);
            if (stepped)
                textArea.removeFromRight (std::max (10, juce::roundToInt (16.0f * s)));
            g.drawFittedText (text, textArea, juce::Justification::centred, 1, 0.72f);

            if (stepped)
            {
                const float cx = r.getRight() - std::max (8.0f, 15.0f * s);
                const float cy = r.getCentreY();
                const float cw = std::clamp (4.0f * s, 2.5f, 6.5f);
                juce::Path chev;
                chev.startNewSubPath (cx - cw, cy - cw * 0.45f);
                chev.lineTo (cx, cy + cw * 0.55f);
                chev.lineTo (cx + cw, cy - cw * 0.45f);
                g.setColour (colour::textDim);
                g.strokePath (chev, juce::PathStrokeType (std::max (1.1f, 1.5f * s),
                                                          juce::PathStrokeType::curved,
                                                          juce::PathStrokeType::rounded));
            }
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
                owner.stepParamByKey (paramIndex, +1, k.getModifiers().isShiftDown());
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.stepParamByKey (paramIndex, -1, k.getModifiers().isShiftDown());
                return true;
            }
            return false;
        }

        void activateEditor()
        {
            if (stepped)
            {
                const auto& sp = dsp::mrGlue::specs()[static_cast<size_t> (paramIndex)];
                const int n = dsp::choiceCount (sp);
                const int cur = std::clamp (static_cast<int> (std::lround (owner.knobForParam (paramIndex).getValue())), 0, std::max (0, n - 1));
                juce::PopupMenu menu;
                for (int i = 0; i < n; ++i)
                {
                    const auto label = juce::String::fromUTF8 (dsp::choiceName (sp, static_cast<float> (i)).c_str());
                    menu.addItem (i + 1, label, true, i == cur);
                }
                juce::Component::SafePointer<MrGlueView> safeOwner (&owner);
                const int pIdx = paramIndex;
                menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                                    [safeOwner, pIdx] (int chosen)
                                    {
                                        if (chosen > 0 && safeOwner != nullptr)
                                            safeOwner->commitDiscreteParam (pIdx, chosen - 1);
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
                    const auto entered = inlineEditor->getText();
                    dismissEditor();
                    (void) owner.commitValueText (paramIndex, entered);
                };
                inlineEditor->onEscapeKey = [this]
                {
                    dismissEditor();
                };
                inlineEditor->onFocusLost = [this]
                {
                    if (inlineEditor != nullptr && inlineEditor->isVisible())
                    {
                        const auto entered = inlineEditor->getText();
                        dismissEditor();
                        (void) owner.commitValueText (paramIndex, entered);
                    }
                };
                addChildComponent (*inlineEditor);
            }

            const float s = std::min (static_cast<float> (getWidth()) / 104.0f, static_cast<float> (getHeight()) / 26.0f);
            inlineEditor->setFont (monoFont (std::clamp (13.0f * s, 9.0f, 20.0f)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, fieldSurface());
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
            inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
            inlineEditor->setBounds (getLocalBounds().reduced (2, 1));

            const double curVal = owner.knobForParam (paramIndex).getValue();
            juce::String initial;
            if (paramIndex == dsp::mrGlue::mixIndex)
                initial = juce::String (juce::roundToInt (curVal * 100.0));
            else if (paramIndex == dsp::mrGlue::scHpfIndex)
                initial = curVal <= 20.5 ? "Off" : juce::String (juce::roundToInt (curVal));
            else
                initial = juce::String (curVal, 1);

            inlineEditor->setText (initial, false);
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
        MrGlueView& owner;
        int paramIndex = 0;
        bool stepped = false;
        bool hovered = false;
        juce::String text;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // ==========================================================================
    // Static Pure Helpers (Tested Directly in MrGlueViewTests)
    // ==========================================================================
    float MrGlueView::meterDistancePx (float magnitudeDb) noexcept
    {
        if (! std::isfinite (magnitudeDb) || magnitudeDb <= 0.0f)
            return 0.0f;
        const float m = std::min (20.0f, magnitudeDb);
        if (m <= 4.0f)
            return 30.0f * m;
        if (m <= 12.0f)
            return 120.0f + 11.0f * (m - 4.0f);
        return 208.0f + 6.5f * (m - 12.0f);
    }

    juce::String MrGlueView::formatGainReduction (float grDb, bool isBypassed) noexcept
    {
        if (isBypassed)
            return "BYPASS";
        const float m = std::isfinite (grDb) ? std::max (0.0f, -grDb) : 0.0f;
        if (m < 0.05f)
            return "0.0 dB";
        return utf8Minus() + juce::String (m, 1) + " dB";
    }

    double MrGlueView::detectorResponseDb (double freqHz, double cutoffHz, double sampleRate) noexcept
    {
        if (cutoffHz <= 20.5 || freqHz <= 0.0)
            return 0.0;
        const double sr = (std::isfinite (sampleRate) && sampleRate >= 8000.0) ? sampleRate : 48000.0;
        const double fc = std::clamp (cutoffHz, 20.0, sr * 0.45);
        constexpr double q = 0.7071067811865476;
        const double w0 = 2.0 * std::numbers::pi * fc / sr;
        const double cosW = std::cos (w0);
        const double sinW = std::sin (w0);
        const double alpha = sinW / (2.0 * q);
        const double a0 = 1.0 + alpha;
        const double b0 = (1.0 + cosW) * 0.5 / a0;
        const double b1 = -(1.0 + cosW) / a0;
        const double b2 = (1.0 + cosW) * 0.5 / a0;
        const double a1 = (-2.0 * cosW) / a0;
        const double a2 = (1.0 - alpha) / a0;

        const double w = 2.0 * std::numbers::pi * std::clamp (freqHz, 1.0, sr * 0.499) / sr;
        const std::complex<double> z1 (std::cos (-w), std::sin (-w));
        const std::complex<double> z2 (std::cos (-2.0 * w), std::sin (-2.0 * w));
        const auto num = b0 + b1 * z1 + b2 * z2;
        const auto den = 1.0 + a1 * z1 + a2 * z2;
        const double d = std::norm (den);
        const double magSq = d > 1.0e-18 ? (std::norm (num) / d) : 1.0;
        return 10.0 * std::log10 (std::max (1.0e-12, magSq));
    }

    float MrGlueView::graphNormXToScHpfHz (float normX) noexcept
    {
        const double x = std::clamp (static_cast<double> (normX), 0.0, 1.0);
        const double hz = 10.0 * std::pow (10.0, 2.0 * x);
        return static_cast<float> (std::clamp (hz, 20.0, 250.0));
    }

    // --------------------------------------------------------------------------
    float MrGlueView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrGlueDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrGlueView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrGlueDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrGlueView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrGlueDefaultScale);
        props.saveIfNeeded();
    }

    // ==========================================================================
    // Constructor / Destructor
    // ==========================================================================
    MrGlueView::MrGlueView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        knobLnf = std::make_unique<KnobLookAndFeel> (*this);

        // Preserve exact stepped ranges and continuous skew midpoint
        ratioKnob.setRange   (0.0, 2.0, 1.0);
        attackKnob.setRange  (0.0, 5.0, 1.0);
        releaseKnob.setRange (0.0, 4.0, 1.0);
        scHpfKnob.setSkewFactorFromMidPoint (std::sqrt (20.0 * 250.0));

        ratioKnob.getProperties().set   ("mvsStepCount", 3);
        attackKnob.getProperties().set  ("mvsStepCount", 6);
        releaseKnob.getProperties().set ("mvsStepCount", 5);

        threshKnob.setTitle  ("Threshold");
        ratioKnob.setTitle   ("Ratio");
        attackKnob.setTitle  ("Attack");
        releaseKnob.setTitle ("Release");
        scHpfKnob.setTitle   ("SC HPF");
        makeupKnob.setTitle  ("Makeup");
        mixKnob.setTitle     ("Mix");

        threshKnob.setTooltip  ("Compression threshold (-40 to 0 dB; double-click resets)");
        ratioKnob.setTooltip   ("Stepped bus ratio: 2:1, 4:1, or 10:1");
        attackKnob.setTooltip  ("Stepped attack time: 0.1, 0.3, 1, 3, 10, or 30 ms");
        releaseKnob.setTooltip ("Stepped release time: 0.1, 0.3, 0.6, 1.2 s, or dual-stage Auto");
        scHpfKnob.setTooltip   ("Detector-only Sidechain HPF (20 Hz = Off, up to 250 Hz)");
        makeupKnob.setTooltip  ("Makeup gain (0 to +20 dB; double-click resets)");
        mixKnob.setTooltip     ("Parallel wet/dry blend (0% to 100%, 0-sample aligned)");

        // Add interactive detector response graph
        detectorGraph = std::make_unique<DetectorGraph> (*this);
        addAndMakeVisible (*detectorGraph);

        // Wire all 7 preserved ui::Knob instances with v5.1 278-deg local LookAndFeel
        wireKnob (threshKnob,  "threshold", dsp::mrGlue::thresholdIndex);
        wireKnob (ratioKnob,   "ratio",     dsp::mrGlue::ratioIndex);
        wireKnob (attackKnob,  "attack",    dsp::mrGlue::attackIndex);
        wireKnob (releaseKnob, "release",   dsp::mrGlue::releaseIndex);
        wireKnob (scHpfKnob,   "scHpf",     dsp::mrGlue::scHpfIndex);
        wireKnob (makeupKnob,  "makeup",    dsp::mrGlue::makeupIndex);
        wireKnob (mixKnob,     "mix",       dsp::mrGlue::mixIndex);

        for (int i = 0; i < 7; ++i)
        {
            readouts[static_cast<size_t> (i)] = std::make_unique<ValueReadout> (*this, i);
            addAndMakeVisible (*readouts[static_cast<size_t> (i)]);
        }

        // Logical keyboard traversal order: Sidechain -> Compression -> Output
        detectorGraph->setExplicitFocusOrder (1);
        scHpfKnob.setExplicitFocusOrder (2);
        readouts[dsp::mrGlue::scHpfIndex]->setExplicitFocusOrder (3);
        threshKnob.setExplicitFocusOrder (4);
        readouts[dsp::mrGlue::thresholdIndex]->setExplicitFocusOrder (5);
        ratioKnob.setExplicitFocusOrder (6);
        readouts[dsp::mrGlue::ratioIndex]->setExplicitFocusOrder (7);
        attackKnob.setExplicitFocusOrder (8);
        readouts[dsp::mrGlue::attackIndex]->setExplicitFocusOrder (9);
        releaseKnob.setExplicitFocusOrder (10);
        readouts[dsp::mrGlue::releaseIndex]->setExplicitFocusOrder (11);
        makeupKnob.setExplicitFocusOrder (12);
        readouts[dsp::mrGlue::makeupIndex]->setExplicitFocusOrder (13);
        mixKnob.setExplicitFocusOrder (14);
        readouts[dsp::mrGlue::mixIndex]->setExplicitFocusOrder (15);

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrGlue, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float next) { MrGlueView::saveDefaultScale (next); };
        chrome->onResetDefaultScale = [] { MrGlueView::resetDefaultScale(); };
        chrome->attachToHost();

        syncKnobLookColours();
        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrGlueView::~MrGlueView()
    {
        stopTimer();
        studio.removeListener (this);
        for (int i = 0; i < 7; ++i)
            knobForParam (i).setLookAndFeel (nullptr);
    }

    // ==========================================================================
    // Test / Fixture & Inspection Helpers
    // ==========================================================================
    void MrGlueView::setPreviewMeterDb (float simulatedGrDb)
    {
        previewMeterDb = simulatedGrDb;
        reductionDb = bypassed ? 0.0f : simulatedGrDb;
        repaint();
    }

    void MrGlueView::clearPreviewMeterDb()
    {
        previewMeterDb.reset();
        reductionDb = 0.0f;
        repaint();
    }

    void MrGlueView::setControlsDrawerOpen (bool open)
    {
        if (chrome != nullptr)
            chrome->setControlsDrawerOpen (open);
    }

    bool MrGlueView::isControlsDrawerOpen() const noexcept
    {
        return chrome != nullptr && chrome->isControlsDrawerOpen();
    }

    int MrGlueView::controlsDrawerParamCount() const noexcept
    {
        return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0;
    }

    juce::String MrGlueView::currentPresetLabel() const
    {
        return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default");
    }

    void MrGlueView::selectBank (int bankIndex)
    {
        if (chrome != nullptr)
            chrome->selectBank (bankIndex);
    }

    void MrGlueView::copyActiveBankToOther()
    {
        if (chrome != nullptr)
            chrome->copyActiveBankToOther();
    }

    void MrGlueView::restoreActiveBankToPreset()
    {
        if (chrome != nullptr)
            chrome->restoreActiveBankToPreset();
    }

    float MrGlueView::displayedReductionDb() const noexcept
    {
        return bypassed ? 0.0f : reductionDb;
    }

    // ==========================================================================
    // Semantic Colours & Model Plumbing
    // ==========================================================================
    juce::Colour MrGlueView::detectorColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return currentLook().dark ? colour::band4 : colour::band4.interpolatedWith (colour::text, 0.42f);
    }

    juce::Colour MrGlueView::compressionColour() const noexcept
    {
        return bypassed ? colour::textDim : colour::accent;
    }

    juce::Colour MrGlueView::outputColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return currentLook().dark ? colour::band5 : colour::band5.interpolatedWith (colour::text, 0.32f);
    }

    juce::Colour MrGlueView::meterTopColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return currentLook().dark ? colour::band3 : colour::band3.interpolatedWith (colour::text, 0.20f);
    }

    juce::Colour MrGlueView::semanticColourForParam (int paramIndex) const noexcept
    {
        if (paramIndex == dsp::mrGlue::scHpfIndex)
            return detectorColour();
        if (paramIndex == dsp::mrGlue::makeupIndex || paramIndex == dsp::mrGlue::mixIndex)
            return outputColour();
        return compressionColour();
    }

    void MrGlueView::openReadoutEditor (int paramIndex)
    {
        if (paramIndex >= 0 && paramIndex < 7 && readouts[static_cast<size_t> (paramIndex)] != nullptr)
            readouts[static_cast<size_t> (paramIndex)]->activateEditor();
    }

    void MrGlueView::syncKnobLookColours()
    {
        for (int i = 0; i < 7; ++i)
        {
            auto& k = knobForParam (i);
            k.setColour (juce::Slider::rotarySliderFillColourId, semanticColourForParam (i));
            k.repaint();
        }
    }

    void MrGlueView::lookAndFeelChanged()
    {
        syncKnobLookColours();
        if (detectorGraph != nullptr)
            detectorGraph->repaint();
        for (auto& ro : readouts)
            if (ro != nullptr)
                ro->repaint();
        repaint();
    }

    ui::Knob& MrGlueView::knobForParam (int paramIndex) noexcept
    {
        switch (paramIndex)
        {
            case dsp::mrGlue::thresholdIndex: return threshKnob;
            case dsp::mrGlue::ratioIndex:     return ratioKnob;
            case dsp::mrGlue::attackIndex:    return attackKnob;
            case dsp::mrGlue::releaseIndex:   return releaseKnob;
            case dsp::mrGlue::scHpfIndex:     return scHpfKnob;
            case dsp::mrGlue::makeupIndex:    return makeupKnob;
            case dsp::mrGlue::mixIndex:       return mixKnob;
            default:                          return threshKnob;
        }
    }

    const ui::Knob& MrGlueView::knobForParam (int paramIndex) const noexcept
    {
        return const_cast<MrGlueView*> (this)->knobForParam (paramIndex);
    }

    model::Effect* MrGlueView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    const model::Effect* MrGlueView::effect() const
    {
        return studio.project().findEffect (effectId);
    }

    int MrGlueView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrGlueView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    void MrGlueView::wireKnob (ui::Knob& knob, const char* paramId, int paramIndex)
    {
        knob.getProperties().set ("mvsParamIndex", paramIndex);
        knob.setLookAndFeel (knobLnf.get());
        knob.setRotaryParameters (juce::degreesToRadians (kKnobStartDeg),
                                  juce::degreesToRadians (kKnobEndDeg), true);

        knob.onDragStart = [this, paramId]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        knob.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        knob.onValueChange = [this, &knob, paramId, paramIndex]
        {
            const float v = static_cast<float> (knob.getValue());
            edit ([paramId, v] (model::Effect& e) { e.params[paramId] = v; }, false);
            if (readouts[static_cast<size_t> (paramIndex)] != nullptr)
                readouts[static_cast<size_t> (paramIndex)]->setDisplayText (formatParamReadout (paramIndex));
            if (paramIndex == dsp::mrGlue::scHpfIndex && detectorGraph != nullptr)
                detectorGraph->repaint();
            repaint();
        };
        addAndMakeVisible (knob);
    }

    void MrGlueView::commitDiscreteParam (int paramIndex, int choiceIndex)
    {
        if (paramIndex < 0 || paramIndex >= 7)
            return;
        const auto& sp = dsp::mrGlue::specs()[static_cast<size_t> (paramIndex)];
        const int n = dsp::choiceCount (sp);
        if (n <= 0)
            return;
        const int clamped = std::clamp (choiceIndex, 0, n - 1);
        const char* paramId = kParamIds[paramIndex];
        const int ch = channel();

        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, paramId, true);
        knobForParam (paramIndex).setValue (static_cast<double> (clamped), juce::dontSendNotification);
        edit ([paramId, clamped] (model::Effect& e) { e.params[paramId] = static_cast<float> (clamped); }, false);
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, paramId, false);
        refreshReadouts();
    }

    void MrGlueView::commitContinuousParam (int paramIndex, float value, bool withCheckpoint)
    {
        if (paramIndex < 0 || paramIndex >= 7)
            return;
        const auto& sp = dsp::mrGlue::specs()[static_cast<size_t> (paramIndex)];
        const float clamped = std::clamp (value, sp.min, sp.max);
        const char* paramId = kParamIds[paramIndex];
        const int ch = channel();

        if (withCheckpoint)
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, paramId, true);
        }
        knobForParam (paramIndex).setValue (static_cast<double> (clamped), juce::dontSendNotification);
        edit ([paramId, clamped] (model::Effect& e) { e.params[paramId] = clamped; }, false);
        if (withCheckpoint)
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, paramId, false);

        refreshReadouts();
        if (paramIndex == dsp::mrGlue::scHpfIndex && detectorGraph != nullptr)
            detectorGraph->repaint();
    }

    bool MrGlueView::commitValueText (int paramIndex, const juce::String& text)
    {
        if (paramIndex < 0 || paramIndex >= 7)
            return false;

        const auto& sp = dsp::mrGlue::specs()[static_cast<size_t> (paramIndex)];
        const int nChoices = dsp::choiceCount (sp);
        if (nChoices > 0)
        {
            const auto needle = text.trim().toLowerCase();
            for (int i = 0; i < nChoices; ++i)
            {
                const auto label = juce::String::fromUTF8 (dsp::choiceName (sp, static_cast<float> (i)).c_str()).trim().toLowerCase();
                if (needle == label)
                {
                    commitDiscreteParam (paramIndex, i);
                    return true;
                }
            }
            double idxVal = 0.0;
            if (parseNumericInput (text, idxVal))
            {
                commitDiscreteParam (paramIndex, static_cast<int> (std::lround (idxVal)));
                return true;
            }
            return false;
        }

        if (paramIndex == dsp::mrGlue::scHpfIndex && text.trim().equalsIgnoreCase ("off"))
        {
            commitContinuousParam (paramIndex, 20.0f, true);
            return true;
        }

        double parsed = 0.0;
        if (! parseNumericInput (text, parsed))
            return false;

        if (paramIndex == dsp::mrGlue::mixIndex)
        {
            // Display is 0..100%; store 0..1 wet fraction (accept either 0..100% or explicit <=1.0 decimal if no %?)
            const bool hasPercent = text.containsChar ('%');
            const double wet = (hasPercent || parsed > 1.0) ? (parsed / 100.0) : parsed;
            commitContinuousParam (paramIndex, static_cast<float> (wet), true);
            return true;
        }

        commitContinuousParam (paramIndex, static_cast<float> (parsed), true);
        return true;
    }

    void MrGlueView::stepParamByKey (int paramIndex, int dir, bool fine)
    {
        if (paramIndex < 0 || paramIndex >= 7)
            return;
        const int nChoices = choiceCountFor (paramIndex);
        if (nChoices > 0)
        {
            const int cur = static_cast<int> (std::lround (knobForParam (paramIndex).getValue()));
            commitDiscreteParam (paramIndex, cur + dir);
            return;
        }
        const float cur = static_cast<float> (knobForParam (paramIndex).getValue());
        float delta = 0.0f;
        switch (paramIndex)
        {
            case dsp::mrGlue::thresholdIndex: delta = fine ? 0.1f : 0.5f; break;
            case dsp::mrGlue::scHpfIndex:     delta = fine ? 1.0f : 5.0f; break;
            case dsp::mrGlue::makeupIndex:    delta = fine ? 0.1f : 0.5f; break;
            case dsp::mrGlue::mixIndex:       delta = fine ? 0.01f : 0.05f; break;
            default: break;
        }
        commitContinuousParam (paramIndex, cur + static_cast<float> (dir) * delta, true);
    }

    void MrGlueView::beginGraphDrag()
    {
        if (graphDragging)
            return;
        graphDragging = true;
        graphDragStartHz = static_cast<float> (scHpfKnob.getValue());
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "scHpf", true);
    }

    void MrGlueView::updateGraphDrag (float normX)
    {
        if (! graphDragging)
            return;
        const float hz = graphNormXToScHpfHz (normX);
        commitContinuousParam (dsp::mrGlue::scHpfIndex, hz, false);
    }

    void MrGlueView::endGraphDrag (bool cancel)
    {
        if (! graphDragging)
            return;
        if (cancel)
            commitContinuousParam (dsp::mrGlue::scHpfIndex, graphDragStartHz, false);
        graphDragging = false;
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "scHpf", false);
        if (detectorGraph != nullptr)
            detectorGraph->repaint();
    }

    juce::String MrGlueView::formatParamReadout (int paramIndex) const
    {
        const double v = knobForParam (paramIndex).getValue();
        switch (paramIndex)
        {
            case dsp::mrGlue::thresholdIndex:
            {
                const double r = std::abs (v) < 0.05 ? 0.0 : v;
                return (r < 0.0 ? utf8Minus() : juce::String()) + juce::String (std::abs (r), 1) + " dB";
            }
            case dsp::mrGlue::ratioIndex:
            case dsp::mrGlue::attackIndex:
            case dsp::mrGlue::releaseIndex:
                return formatChoice (paramIndex, v);
            case dsp::mrGlue::scHpfIndex:
                return v <= 20.5 ? "Off" : (juce::String (juce::roundToInt (v)) + " Hz");
            case dsp::mrGlue::makeupIndex:
            {
                const double r = std::abs (v) < 0.05 ? 0.0 : v;
                return (r > 0.0 ? "+" : "") + juce::String (r, 1) + " dB";
            }
            case dsp::mrGlue::mixIndex:
                return juce::String (juce::roundToInt (std::clamp (v, 0.0, 1.0) * 100.0)) + "%";
            default:
                return {};
        }
    }

    void MrGlueView::refreshReadouts()
    {
        for (int i = 0; i < 7; ++i)
            if (readouts[static_cast<size_t> (i)] != nullptr)
                readouts[static_cast<size_t> (i)]->setDisplayText (formatParamReadout (i));
    }

    // ==========================================================================
    // Model Refresh & 30 Hz Meter / Automation Timer
    // ==========================================================================
    void MrGlueView::projectChanged()
    {
        refresh();
    }

    void MrGlueView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        auto readParam = [e] (const char* id, float fallback) -> float
        {
            if (const auto it = e->params.find (id); it != e->params.end())
                return it->second;
            return fallback;
        };

        bypassed = e->bypassed;
        if (bypassed)
            reductionDb = 0.0f;
        else if (previewMeterDb.has_value())
            reductionDb = *previewMeterDb;

        if (chrome != nullptr)
            chrome->refreshFromModel();

        for (int i = 0; i < 7; ++i)
        {
            auto& k = knobForParam (i);
            const bool busy = k.isMouseButtonDown() || (i == dsp::mrGlue::scHpfIndex && graphDragging);
            if (! busy)
                k.setValue (readParam (kParamIds[i], kParamDefaults[i]), juce::dontSendNotification);
        }

        const float alpha = bypassed ? 0.65f : 1.0f;
        for (int i = 0; i < 7; ++i)
            knobForParam (i).setAlpha (alpha);

        syncKnobLookColours();
        refreshReadouts();
        if (detectorGraph != nullptr)
            detectorGraph->repaint();
        repaint();
    }

    /** With another channel as its key the detector does not hear this insert's input, which is all the
        live feed carries. */
    bool MrGlueView::detectorHearsItself() const
    {
        const auto* e = studio.project().findEffect (effectId);
        return e != nullptr && e->sidechain < 0;
    }

    void MrGlueView::timerCallback()
    {
        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        bool anyAutoChanged = false;
        if (const int ch = channel(); ch >= 0)
        {
            for (int i = 0; i < 7; ++i)
            {
                auto& k = knobForParam (i);
                const bool busy = k.isMouseButtonDown() || (i == dsp::mrGlue::scHpfIndex && graphDragging);
                if (! busy)
                {
                    if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, kParamIds[i]))
                    {
                        if (std::abs (k.getValue() - static_cast<double> (*v)) > 1.0e-4)
                        {
                            k.setValue (*v, juce::dontSendNotification);
                            anyAutoChanged = true;
                        }
                    }
                }
            }
        }
        if (anyAutoChanged)
        {
            refreshReadouts();
            if (detectorGraph != nullptr)
                detectorGraph->repaint();
        }

        if (detectorSpectrum.update (studio.player().builtInEffect (effectId), studio.player().sampleRateInUse()) && detectorGraph != nullptr)
            detectorGraph->repaint();

        if (previewMeterDb.has_value())
        {
            const float target = bypassed ? 0.0f : *previewMeterDb;
            if (std::fabs (target - reductionDb) > 0.005f)
            {
                reductionDb = target;
                repaint (cachedMeterCard.isEmpty() ? getLocalBounds() : cachedMeterCard);
            }
            return;
        }

        float nextGr = 0.0f;
        if (! bypassed)
        {
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                const float now = fx->gainReductionDb();
                nextGr = now < reductionDb ? now : reductionDb + (now - reductionDb) * 0.22f;
                if (std::fabs (nextGr) < 0.02f)
                    nextGr = 0.0f;
            }
        }
        if (std::fabs (nextGr - reductionDb) > 0.01f)
        {
            reductionDb = nextGr;
            repaint (cachedMeterCard.isEmpty() ? getLocalBounds() : cachedMeterCard);
        }
    }

    void MrGlueView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    bool MrGlueView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey && graphDragging)
        {
            endGraphDrag (true);
            return true;
        }
        if (k.getModifiers().isCommandDown())
        {
            const auto ch = k.getTextCharacter();
            if (ch == '0' && onScaleRequested)
            {
                onScaleRequested (defaultScale);
                return true;
            }
            if ((ch == '+' || ch == '=') && onScaleRequested)
            {
                onScaleRequested (clampScale (currentScale() + 0.25f));
                return true;
            }
            if ((ch == '-' || ch == '_') && onScaleRequested)
            {
                onScaleRequested (clampScale (currentScale() - 0.25f));
                return true;
            }
        }
        return false;
    }

    // ==========================================================================
    // Unified Body Geometry (derived directly from PluginChrome::contentArea)
    // ==========================================================================
    MrGlueView::BodyGeom MrGlueView::computeBodyGeom() const noexcept
    {
        const float cs = currentScale();
        const auto ca = chrome != nullptr
            ? chrome->contentArea (getLocalBounds(), cs)
            : juce::Rectangle<int> (12, 79, std::max (40, getWidth() - 24), std::max (40, getHeight() - 128));

        const float rawSx = static_cast<float> (getWidth()) / static_cast<float> (baseWidth);
        const float rawSy = static_cast<float> (getHeight()) / static_cast<float> (baseHeight);
        const float padX = 4.0f * rawSx;
        const float availW = std::max (40.0f, static_cast<float> (ca.getWidth()) - 2.0f * padX);
        const float availH = std::max (40.0f, static_cast<float> (ca.getHeight()) - 1.0f * rawSy);

        BodyGeom g;
        g.content = ca;
        g.ox = static_cast<float> (ca.getX()) + padX;
        g.oy = static_cast<float> (ca.getY());
        g.sx = availW / 928.0f; // 16..944 logical width = 928
        g.sy = availH / 377.0f; // 79..456 logical height = 377
        g.s = std::min (g.sx, g.sy);
        return g;
    }

    // ==========================================================================
    // Paint & Resize (Single Source of Geometry Truth)
    // ==========================================================================
    void MrGlueView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->paint (g, getLocalBounds(), cs, true);

        const auto bg = computeBodyGeom();
        const float s = bg.s;
        const auto& lk = currentLook();
        const juce::Colour hair = sectionHairline();
        const juce::Colour titleInk = colour::textDim.interpolatedWith (colour::text, 0.58f);
        const juce::Colour detCol = detectorColour();
        const juce::Colour compCol = compressionColour();
        const juce::Colour outCol = outputColour();
        const float cardRad = std::clamp ((lk.radius + 3.0f) * s, 5.0f, 18.0f);

        auto drawColumnCard = [&] (float x, float w, const juce::String& title, juce::Colour accentCol,
                                   bool withAccentBar, std::optional<tabler::Icon> icon)
        {
            const auto card = bg.rectF (x, 79.0f, w, 377.0f);
            if (lk.glow)
            {
                g.setColour (colour::line.withAlpha (0.28f));
                g.drawRoundedRectangle (card.expanded (1.2f * s), cardRad + 1.0f, 2.2f * s);
            }
            // Match SVG card depth against PluginChrome's panel chassis
            g.setColour (colour::raised);
            g.fillRoundedRectangle (card, cardRad);
            g.setColour (hair);
            g.drawRoundedRectangle (card.reduced (0.5f), cardRad, 1.0f);

            const float hdrFontSz = std::clamp (11.5f * s, 7.5f, 18.0f);
            g.setFont (font (hdrFontSz, Weight::semibold).withExtraKerningFactor (0.07f));
            if (withAccentBar)
            {
                const auto bar = bg.rectF (x + 15.0f, 94.0f, 3.2f, 12.0f);
                g.setColour (accentCol);
                g.fillRoundedRectangle (bar, 1.6f * s);

                g.setColour (titleInk);
                g.drawFittedText (title, bg.rect (x + 26.0f, 91.0f, w - 58.0f, 18.0f), juce::Justification::centredLeft, 1, 0.72f);
            }
            else
            {
                g.setColour (titleInk);
                g.drawFittedText (title, bg.rect (x + 8.0f, 91.0f, w - 16.0f, 18.0f), juce::Justification::centred, 1, 0.72f);
            }

            if (icon.has_value())
            {
                const float icSz = std::clamp (17.0f * s, 10.0f, 26.0f);
                const auto icBox = juce::Rectangle<float> (icSz, icSz).withCentre ({ bg.px (x + w - 22.0f), bg.py (100.0f) });
                tabler::draw (g, *icon, icBox, accentCol, std::max (1.2f, 1.8f * s));
            }

            g.setColour (hair);
            g.drawLine (bg.px (x + 15.0f), bg.py (118.0f), bg.px (x + w - 15.0f), bg.py (118.0f), 1.0f);
        };

        // 4 Columns matching exact SVG coordinates: 16..225, 235..574, 584..735, 745..944
        drawColumnCard (16.0f,  209.0f, "SIDECHAIN",      detCol,  true,  tabler::Icon::filter);
        drawColumnCard (235.0f, 339.0f, "COMPRESSION",    compCol, true,  tabler::Icon::gauge);
        drawColumnCard (584.0f, 151.0f, "GAIN REDUCTION", detCol,  false, std::nullopt);
        drawColumnCard (745.0f, 199.0f, "OUTPUT",         outCol,  true,  tabler::Icon::waveform);

        // Horizontal mid-card dividers at y=285
        g.setColour (hair);
        g.drawLine (bg.px (31.0f),  bg.py (285.0f), bg.px (210.0f), bg.py (285.0f), 1.0f);
        g.drawLine (bg.px (250.0f), bg.py (285.0f), bg.px (559.0f), bg.py (285.0f), 1.0f);
        g.drawLine (bg.px (760.0f), bg.py (285.0f), bg.px (929.0f), bg.py (285.0f), 1.0f);

        // Subtle vertical compression grid dividers at x=404.5
        g.setColour (colour::panel.interpolatedWith (colour::text, 0.095f));
        g.drawLine (bg.px (404.5f), bg.py (149.0f), bg.px (404.5f), bg.py (257.0f), 1.0f);
        g.drawLine (bg.px (404.5f), bg.py (315.0f), bg.px (404.5f), bg.py (423.0f), 1.0f);

        // Section & Knob Labels aligned to SVG baselines y=141 and y=305
        const float lblFontSz = std::clamp (13.8f * s, 8.5f, 22.0f);
        const float subFontSz = std::clamp (13.0f * s, 8.0f, 20.0f);
        g.setColour (colour::text);
        g.setFont (font (subFontSz, Weight::semibold));
        g.drawFittedText ("Detector response", bg.rect (26.0f, 127.0f, 189.0f, 20.0f), juce::Justification::centred, 1, 0.72f);

        auto drawKnobLabel = [&] (float cx, float baselineY, const juce::String& name)
        {
            g.setColour (colour::text);
            g.setFont (font (lblFontSz, Weight::semibold));
            g.drawFittedText (name, bg.rect (cx - 64.0f, baselineY - 14.0f, 128.0f, 20.0f), juce::Justification::centred, 1, 0.72f);
        };
        drawKnobLabel (120.5f, 305.0f, "SC HPF");
        drawKnobLabel (320.0f, 141.0f, "Threshold");
        drawKnobLabel (489.0f, 141.0f, "Ratio");
        drawKnobLabel (320.0f, 305.0f, "Attack");
        drawKnobLabel (489.0f, 305.0f, "Release");
        drawKnobLabel (844.5f, 141.0f, "Makeup");
        drawKnobLabel (844.5f, 305.0f, "Mix");

        // ======================================================================
        // Vertical Gain Reduction Meter (x=584..735, track y=140..400, 260 px)
        // ======================================================================
        const juce::Colour field = fieldSurface();
        const auto meterWell = bg.rectF (599.0f, 130.0f, 121.0f, 277.0f);
        g.setColour (field);
        g.fillRoundedRectangle (meterWell, std::clamp (7.0f * s, 4.0f, 12.0f));
        g.setColour (colour::line);
        g.drawRoundedRectangle (meterWell.reduced (0.5f), std::clamp (7.0f * s, 4.0f, 12.0f), 1.0f);

        const auto trackFrame = bg.rectF (650.0f, 138.0f, 37.0f, 264.0f);
        g.setColour (field.interpolatedWith (colour::text, 0.105f));
        g.fillRoundedRectangle (trackFrame, std::clamp (4.0f * s, 2.5f, 7.0f));
        g.setColour (hair);
        g.drawRoundedRectangle (trackFrame.reduced (0.5f), std::clamp (4.0f * s, 2.5f, 7.0f), 1.0f);

        // Dual-side signed scale ticks (0..20 dB with expanded 0..-4 dB bus range)
        const float tickFontSz = std::clamp (11.4f * s, 7.5f, 17.0f);
        g.setFont (monoFont (tickFontSz));
        const juce::Colour minorTickCol = strokeLine();

        auto isMajorTick = [] (int q) noexcept -> bool
        {
            // q = quarter-dB units (0..80 => 0.00..20.00 dB)
            return q == 0 || q == 4 || q == 8 || q == 12 || q == 16
                || q == 24 || q == 32 || q == 40 || q == 48 || q == 64 || q == 80;
        };

        for (int q = 0; q <= 80; ++q)
        {
            const float db = static_cast<float> (q) * 0.25f;
            const bool major = isMajorTick (q);
            if (! major)
            {
                if (s < 0.72f)
                    continue;
                if (db > 12.0f && (q % 4 != 0))
                    continue;
                if (db > 4.0f && (q % 2 != 0))
                    continue;
            }
            const float ly = 140.0f + meterDistancePx (db);
            const float y = bg.py (ly);
            const float strokeW = std::max (0.8f, (major ? 1.4f : 1.0f) * s);
            g.setColour (major ? colour::textDim : minorTickCol);
            g.drawLine (bg.px (major ? 637.0f : 642.0f), y, bg.px (646.0f), y, strokeW);
            g.drawLine (bg.px (691.0f), y, bg.px (major ? 700.0f : 695.0f), y, strokeW);

            if (major)
            {
                if (s < 0.62f && (q == 4 || q == 12 || q == 24 || q == 40 || q == 64))
                    continue;
                const int intDb = q / 4;
                const juce::String lbl = intDb == 0 ? "0" : (utf8Minus() + juce::String (intDb));
                const int lblH = std::max (10, juce::roundToInt (13.0f * bg.sy));
                const int lblY = std::clamp (juce::roundToInt (y - static_cast<float> (lblH) * 0.5f),
                                             juce::roundToInt (meterWell.getY()) + 2,
                                             juce::roundToInt (meterWell.getBottom()) - lblH - 2);
                g.setColour (intDb <= 4 ? colour::text : colour::textDim);
                g.drawFittedText (lbl,
                                  juce::Rectangle<int> (juce::roundToInt (bg.px (601.0f)),
                                                        lblY,
                                                        std::max (14, juce::roundToInt (31.0f * bg.sx)),
                                                        lblH),
                                  juce::Justification::centredRight, 1, 0.72f);
            }
        }

        // Active vertical gain-reduction fill growing downward from y=140
        const float magDb = bypassed ? 0.0f : std::max (0.0f, -reductionDb);
        const bool overRange = (! bypassed && magDb > 20.0f);
        const float fillLogicalH = meterDistancePx (magDb);

        if (! bypassed && fillLogicalH > 0.3f)
        {
            const auto ledRect = bg.rectF (652.0f, 140.0f, 33.0f, fillLogicalH);
            const juce::Colour topCol = meterTopColour().withAlpha (0.94f);
            const juce::Colour botCol = (overRange ? colour::warning : detCol).withAlpha (0.99f);
            juce::ColourGradient grad (topCol, ledRect.getX(), bg.py (140.0f),
                                       botCol, ledRect.getX(), bg.py (400.0f), false);
            g.setGradientFill (grad);
            g.fillRoundedRectangle (ledRect, std::clamp (1.5f * s, 1.0f, 3.0f));
        }

        // Subtle LED segment dividers every 5 logical px across 145..395
        if (s >= 0.62f)
        {
            g.setColour (field.withAlpha (0.68f));
            for (int k = 5; k < 260; k += 5)
            {
                const float y = bg.py (140.0f + static_cast<float> (k));
                g.drawLine (bg.px (652.0f), y, bg.px (685.0f), y, std::max (0.6f, 0.85f * s));
            }
        }

        // Crisp leading edge line meeting the exact tick coordinate (y=200 at -2 dB)
        if (! bypassed && fillLogicalH > 0.3f)
        {
            const float edgeY = bg.py (140.0f + fillLogicalH);
            g.setColour (overRange ? colour::warning : detCol);
            g.drawLine (bg.px (649.0f), edgeY, bg.px (688.0f), edgeY, std::max (1.5f, 2.4f * s));
        }

        // Signed numeric gain-reduction readout well (x=599, y=413, 121x26)
        const auto grReadoutRect = bg.rectF (599.0f, 413.0f, 121.0f, 26.0f);
        g.setColour (field);
        g.fillRoundedRectangle (grReadoutRect, std::clamp (6.0f * s, 3.0f, 9.0f));
        g.setColour (overRange ? colour::warning : hair);
        g.drawRoundedRectangle (grReadoutRect.reduced (0.5f), std::clamp (6.0f * s, 3.0f, 9.0f), 1.0f);

        const juce::Colour grInk = bypassed
            ? colour::textDim
            : (overRange ? colour::warning : detCol.interpolatedWith (colour::text, lk.dark ? 0.22f : 0.10f));
        g.setColour (grInk);
        g.setFont (monoFont (std::clamp (14.5f * s, 9.0f, 22.0f)));
        g.drawFittedText (formatGainReduction (reductionDb, bypassed),
                          grReadoutRect.toNearestInt().reduced (4, 0),
                          juce::Justification::centred, 1, 0.72f);
    }

    void MrGlueView::resized()
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->layout (getLocalBounds(), cs);

        const auto bg = computeBodyGeom();
        cachedMeterCard = bg.rect (584.0f, 79.0f, 151.0f, 377.0f).expanded (2);

        if (detectorGraph != nullptr)
            detectorGraph->setBounds (bg.rect (30.0f, 151.0f, 181.0f, 122.0f));

        // Exact SVG knob centers (x=120.5, 320, 489, 844.5; y=198, 362) & 104x26 readouts at y+51
        const float knobSide = 106.0f * bg.s;
        auto placeControl = [&] (int paramIndex, float cx, float cy)
        {
            const float px = bg.px (cx);
            const float py = bg.py (cy);
            knobForParam (paramIndex).setBounds (
                juce::roundToInt (px - knobSide * 0.5f),
                juce::roundToInt (py - knobSide * 0.5f),
                std::max (24, juce::roundToInt (knobSide)),
                std::max (24, juce::roundToInt (knobSide)));

            if (readouts[static_cast<size_t> (paramIndex)] != nullptr)
                readouts[static_cast<size_t> (paramIndex)]->setBounds (bg.rect (cx - 52.0f, cy + 51.0f, 104.0f, 26.0f));
        };

        placeControl (dsp::mrGlue::scHpfIndex,     120.5f, 362.0f);
        placeControl (dsp::mrGlue::thresholdIndex, 320.0f, 198.0f);
        placeControl (dsp::mrGlue::ratioIndex,     489.0f, 198.0f);
        placeControl (dsp::mrGlue::attackIndex,    320.0f, 362.0f);
        placeControl (dsp::mrGlue::releaseIndex,   489.0f, 362.0f);
        placeControl (dsp::mrGlue::makeupIndex,    844.5f, 198.0f);
        placeControl (dsp::mrGlue::mixIndex,       844.5f, 362.0f);
    }
}
