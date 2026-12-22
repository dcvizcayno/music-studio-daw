#include "MrPoorManTecView.h"
#include "EffectPresetView.h"

#include "../SetupSettings.h"
#include "../ui/TablerIcons.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr const char* kParamIds[8] {
            "lfBoost", "lfAtten", "lfHz", "hfBoost", "hfAtten", "hfKHz", "tpDriveDb", "outputDb"
        };

        constexpr float kParamDefaults[8] {
            0.0f, 0.0f, 3.0f, 0.0f, 0.0f, 4.0f, 0.0f, 0.0f
        };

        constexpr std::array<double, 6> kLfFreqs { 20.0, 30.0, 40.0, 60.0, 70.0, 100.0 };
        constexpr std::array<double, 7> kHfFreqs { 3000.0, 4000.0, 5000.0, 8000.0, 10000.0, 12000.0, 16000.0 };

        [[nodiscard]] juce::String utf8Minus()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92");
        }

        [[nodiscard]] juce::String utf8Middot()
        {
            return juce::String::fromUTF8 (" \xC2\xB7 ");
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

        [[nodiscard]] double dialTaper (double dial0to10) noexcept
        {
            const double u = std::clamp (dial0to10 / 10.0, 0.0, 1.0);
            return 0.65 * u + 0.35 * u * u;
        }

        struct BiquadCoeffs
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0;
            double a0 = 1.0, a1 = 0.0, a2 = 0.0;
        };

        [[nodiscard]] BiquadCoeffs makeLowShelf (double sr, double fc, double gainDb) noexcept
        {
            const double w = 2.0 * std::numbers::pi * std::min (fc, sr * 0.45) / sr;
            const double c = std::cos (w), s = std::sin (w);
            const double A = std::pow (10.0, gainDb / 40.0);
            const double sa = std::sqrt (2.0 * A) * s;
            const double U = A + 1.0, V = A - 1.0;
            return { A * (U - V * c + sa), 2.0 * A * (V - U * c), A * (U - V * c - sa),
                     U + V * c + sa,      -2.0 * (V + U * c),     U + V * c - sa };
        }

        [[nodiscard]] BiquadCoeffs makeHighShelf (double sr, double fc, double gainDb) noexcept
        {
            const double w = 2.0 * std::numbers::pi * std::min (fc, sr * 0.45) / sr;
            const double c = std::cos (w), s = std::sin (w);
            const double A = std::pow (10.0, gainDb / 40.0);
            const double sa = std::sqrt (2.0 * A) * s;
            const double U = A + 1.0, V = A - 1.0;
            return { A * (U + V * c + sa), -2.0 * A * (V + U * c), A * (U + V * c - sa),
                     U - V * c + sa,        2.0 * (V - U * c),     U - V * c - sa };
        }

        [[nodiscard]] BiquadCoeffs makePeak (double sr, double fc, double q, double gainDb) noexcept
        {
            const double w = 2.0 * std::numbers::pi * std::min (fc, sr * 0.45) / sr;
            const double c = std::cos (w), alpha = std::sin (w) / (2.0 * q);
            const double A = std::pow (10.0, gainDb / 40.0);
            return { 1.0 + alpha * A, -2.0 * c, 1.0 - alpha * A,
                     1.0 + alpha / A, -2.0 * c, 1.0 - alpha / A };
        }

        [[nodiscard]] double biquadDbAt (const BiquadCoeffs& q, double cosW, double sinW) noexcept
        {
            const auto magSq = [cosW, sinW] (double p0, double p1, double p2) noexcept -> double
            {
                const double re = (p0 + p2) * cosW + p1;
                const double im = (p0 - p2) * sinW;
                return re * re + im * im;
            };
            const double num = magSq (q.b0, q.b1, q.b2);
            const double den = std::max (1.0e-24, magSq (q.a0, q.a1, q.a2));
            return 10.0 * std::log10 (std::max (1.0e-18, num / den));
        }

        [[nodiscard]] juce::String formatSignedDb (double v)
        {
            if (std::abs (v) < 0.05)
                return "0.0 dB";
            return (v > 0.0 ? juce::String ("+") : utf8Minus()) + juce::String (std::abs (v), 1) + " dB";
        }

        [[nodiscard]] juce::String formatProbeHz (double hz)
        {
            if (hz >= 1000.0)
                return juce::String (hz / 1000.0, 2) + " kHz";
            return juce::String (juce::roundToInt (hz)) + " Hz";
        }

        [[nodiscard]] bool parseNumeric (const juce::String& raw, double& outVal, bool& hadKhz)
        {
            hadKhz = false;
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            if (s.contains ("khz"))
            {
                hadKhz = true;
                s = s.replace ("khz", "");
            }
            s = s.replace ("hz", "").replace ("db", "").replace ("+", "").trim();
            if (s.isEmpty())
                return false;
            char* endPtr = nullptr;
            const std::string utf = s.toStdString();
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

        [[nodiscard]] double freqToNorm (double hz) noexcept
        {
            return std::clamp (std::log (std::clamp (hz, 10.0, 20000.0) / 10.0) / std::log (2000.0), 0.0, 1.0);
        }

        [[nodiscard]] double normToFreq (double normX) noexcept
        {
            return 10.0 * std::pow (2000.0, std::clamp (normX, 0.0, 1.0));
        }
    }

    // =========================================================================
    // Local v5.1 Knob LookAndFeel (pure semantic tokens, zero hardcoded colours)
    // =========================================================================
    struct MrPoorManTecView::KnobLookAndFeel final : public juce::LookAndFeel_V4
    {
        explicit KnobLookAndFeel (MrPoorManTecView& o) : owner (o) {}

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                               float startAngle, float endAngle, juce::Slider& s) override
        {
            const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
            const float side = std::min (bounds.getWidth(), bounds.getHeight());
            const int paramIdx = static_cast<int> (s.getProperties().getWithDefault ("pmtParamIndex", 0));
            const int stepCount = static_cast<int> (s.getProperties().getWithDefault ("pmtStepCount", 0));
            const bool bipolarOutput = (paramIdx == dsp::mrPoorManTec::outputIndex);
            const float arcRatio = stepCount > 0 ? (32.0f / 86.0f) : (36.0f / 92.0f);
            const float arcR = side * arcRatio;
            const float scale = arcR / 36.0f;
            const auto centre = bounds.getCentre();
            const float angle = startAngle + pos * (endAngle - startAngle);
            const auto activeCol = owner.semanticColourForParam (paramIdx);
            const int activeStep = stepCount > 1 ? std::clamp (static_cast<int> (std::lround (s.getValue())), 0, stepCount - 1) : -1;

            const auto& lk = currentLook();
            const juce::Colour dialBase = colour::control.interpolatedWith (colour::text, lk.dark ? 0.035f : -0.02f);
            const juce::Colour shade = colour::canvas.darker (lk.dark ? 0.65f : 0.22f);
            const juce::Colour ringBg = colour::panel.interpolatedWith (colour::text, 0.23f);
            const juce::Colour minorTickCol = strokeLine();
            const juce::Colour majorTickCol = colour::textDim;

            // 1. Stepped detent dots (LF Freq: 6, HF Freq: 7) OR 32 radial ticks for continuous dials
            if (stepCount > 1)
            {
                const float dotR = std::max (1.5f, 2.35f * scale);
                const float detentR = arcR + 6.8f * scale;
                for (int k = 0; k < stepCount; ++k)
                {
                    const float frac = static_cast<float> (k) / static_cast<float> (stepCount - 1);
                    const float ta = startAngle + frac * (endAngle - startAngle);
                    const auto pt = centre.getPointOnCircumference (detentR, ta);
                    g.setColour (k == activeStep ? activeCol : majorTickCol);
                    g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (pt));
                }
            }
            else
            {
                const int totalTicks = side < 62.0f ? 8 : 32;
                const int majorStride = side < 62.0f ? 2 : 4;
                for (int k = 0; k <= totalTicks; ++k)
                {
                    const bool major = (k % majorStride == 0);
                    const float frac = static_cast<float> (k) / static_cast<float> (totalTicks);
                    const float ta = startAngle + frac * (endAngle - startAngle);
                    const float rIn  = arcR + 4.0f * scale;
                    const float rOut = arcR + (major ? 8.6f : 5.8f) * scale;
                    g.setColour (major ? majorTickCol : minorTickCol);
                    g.drawLine ({ centre.getPointOnCircumference (rIn, ta),
                                  centre.getPointOnCircumference (rOut, ta) },
                                std::max (0.65f, (major ? 1.45f : 0.95f) * scale));
                }
            }

            // 2. 278-degree track arc & value arc (Output uses bipolar arc relative to 0 dB unity!)
            const float arcStroke = std::max (1.8f, 3.6f * scale);
            {
                juce::Path track;
                track.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
                g.setColour (ringBg);
                g.strokePath (track, juce::PathStrokeType (arcStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            const float zeroPos = bipolarOutput ? (24.0f / 36.0f) : 0.0f; // 0 dB on -24..+12 dB
            const float arcOrigin = startAngle + zeroPos * (endAngle - startAngle);
            if (std::abs (angle - arcOrigin) > 0.01f)
            {
                juce::Path valArc;
                valArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f,
                                      std::min (arcOrigin, angle), std::max (arcOrigin, angle), true);
                g.setColour (activeCol);
                g.strokePath (valArc, juce::PathStrokeType (arcStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            if (bipolarOutput)
            {
                // Unity 0 dB marker dot on Output perimeter
                const float uDotR = std::max (1.5f, 2.35f * scale);
                const auto uPt = centre.getPointOnCircumference (arcR + 6.8f * scale, arcOrigin);
                g.setColour (activeCol);
                g.fillEllipse (juce::Rectangle<float> (uDotR * 2.0f, uDotR * 2.0f).withCentre (uPt));
            }

            // 3. Cast shadow, metallic bevel, radial dome & concentric lathe grooves
            {
                const float shR = arcR * 0.94f;
                const auto shC = centre.translated (0.0f, 2.8f * scale);
                juce::ColourGradient shGrad (shade.withAlpha (lk.dark ? 0.82f : 0.25f), shC.x, shC.y,
                                             shade.withAlpha (0.0f), shC.x + shR, shC.y, true);
                g.setGradientFill (shGrad);
                g.fillEllipse (juce::Rectangle<float> (shR * 2.0f, shR * 2.0f).withCentre (shC));
            }
            {
                const float outerR = arcR * 0.90f;
                g.setColour (shade);
                g.fillEllipse (juce::Rectangle<float> (outerR * 2.0f, outerR * 2.0f).withCentre (centre));

                const float alloyR = arcR * 0.87f;
                juce::ColourGradient alloyGrad (dialBase.interpolatedWith (colour::text, 0.39f), centre.x, centre.y - alloyR,
                                                dialBase.interpolatedWith (colour::text, 0.24f), centre.x, centre.y + alloyR, false);
                alloyGrad.addColour (0.33, dialBase.interpolatedWith (colour::text, 0.08f));
                alloyGrad.addColour (0.67, dialBase.interpolatedWith (shade, 0.50f));
                g.setGradientFill (alloyGrad);
                g.fillEllipse (juce::Rectangle<float> (alloyR * 2.0f, alloyR * 2.0f).withCentre (centre));

                const float midR = arcR * 0.82f;
                g.setColour (dialBase);
                g.fillEllipse (juce::Rectangle<float> (midR * 2.0f, midR * 2.0f).withCentre (centre));

                const float faceR = arcR * 0.77f;
                juce::ColourGradient faceGrad (dialBase.brighter (lk.dark ? 0.15f : 0.32f),
                                               centre.x - faceR * 0.12f, centre.y - faceR * 0.44f,
                                               dialBase.interpolatedWith (shade, lk.dark ? 0.45f : 0.18f),
                                               centre.x + faceR * 0.65f, centre.y + faceR * 0.72f, true);
                faceGrad.addColour (0.50, dialBase);
                g.setGradientFill (faceGrad);
                g.fillEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre));
                g.setColour (shade.withAlpha (0.85f));
                g.drawEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre), std::max (0.6f, 0.8f * scale));

                const float rimR = arcR * 0.73f;
                g.setColour (dialBase.interpolatedWith (colour::text, 0.12f));
                g.drawEllipse (juce::Rectangle<float> (rimR * 2.0f, rimR * 2.0f).withCentre (centre), std::max (0.5f, 0.85f * scale));

                if (side >= 66.0f)
                {
                    g.setColour (dialBase.interpolatedWith (colour::text, 0.13f).withAlpha (0.30f));
                    for (int j = 0; j < 7; ++j)
                    {
                        const float rr = arcR * (0.28f + static_cast<float> (j) * 0.056f);
                        g.drawEllipse (juce::Rectangle<float> (rr * 2.0f, rr * 2.0f).withCentre (centre), 0.30f * scale);
                    }
                }
            }

            // 4. High-contrast pointer line & arc endpoint dot
            {
                const auto p0 = centre.getPointOnCircumference (arcR * 0.24f, angle);
                const auto p1 = centre.getPointOnCircumference (arcR * 0.68f, angle);
                g.setColour (shade.withAlpha (0.90f));
                g.drawLine ({ p0, p1 }, std::max (1.8f, 3.8f * scale));
                g.setColour (colour::text);
                g.drawLine ({ p0, p1 }, std::max (1.3f, 2.6f * scale));

                const auto dotPt = centre.getPointOnCircumference (arcR, angle);
                const float dotR = std::max (1.8f, 3.1f * scale);
                g.setColour (activeCol);
                g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt));
                g.setColour (fieldSurface());
                g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt), std::max (0.65f, 1.0f * scale));
            }

            // 5. Keyboard focus ring
            if (s.hasKeyboardFocus (false))
            {
                const float focusR = arcR + 10.0f * scale;
                g.setColour (colour::accent);
                g.drawEllipse (juce::Rectangle<float> (focusR * 2.0f, focusR * 2.0f).withCentre (centre), std::max (1.4f, 1.8f * scale));
            }
        }

        MrPoorManTecView& owner;
    };

    // =========================================================================
    // Shared Hardware Bypass Button (synced with header Active / effect.bypassed)
    // =========================================================================
    struct MrPoorManTecView::RedBypassButton final : public juce::Button
    {
        explicit RedBypassButton (MrPoorManTecView& o) : juce::Button ("Bypass"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Hardware bypass");
            setTooltip ("Hardware bypass synced with header Active: red Dry = bypassed, neutral = active");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = std::min (r.getWidth() / 110.0f, r.getHeight() / 26.0f);
            const float rad = std::clamp (6.0f * s, 3.5f, 10.0f);
            const bool isByp = owner.bypassed;

            const auto bg = isByp
                ? (down ? colour::danger.darker (0.14f) : colour::danger)
                : (down ? colour::controlDown : (highlighted ? colour::controlHover : colour::raised));
            const auto border = hasKeyboardFocus (false) ? colour::accent
                              : (isByp ? colour::danger : strokeLine());

            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (border);
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const float dotR = std::max (2.2f, 3.6f * s);
            const float dotX = r.getX() + std::max (8.0f, 14.0f * s);
            const float cy = r.getCentreY();
            g.setColour (isByp ? colour::onAccent : colour::textDim);
            g.fillEllipse (dotX - dotR, cy - dotR, dotR * 2.0f, dotR * 2.0f);

            g.setColour (isByp ? colour::onAccent : colour::text);
            g.setFont (font (std::clamp (12.1f * s, 8.0f, 18.0f), Weight::semibold));
            const juce::String lbl = isByp ? ("Dry" + utf8Middot() + "Bypass") : juce::String ("Bypass");
            const auto textRect = juce::Rectangle<float> (dotX + dotR + 4.0f * s, r.getY(),
                                                          std::max (12.0f, r.getRight() - (dotX + dotR + 6.0f * s)),
                                                          r.getHeight());
            g.drawFittedText (lbl, textRect.toNearestInt(), juce::Justification::centred, 1, 0.72f);
        }

        MrPoorManTecView& owner;
    };

    // =========================================================================
    // Passive EQ Display Mode Button ("Sum" | "Boost + Atten")
    // =========================================================================
    struct MrPoorManTecView::ModeButton final : public juce::Component, public juce::SettableTooltipClient
    {
        ModeButton (MrPoorManTecView& o, int idx, juce::String lbl, juce::String tip)
            : owner (o), modeIdx (idx), label (std::move (lbl))
        {
            setWantsKeyboardFocus (true);
            setTitle (label + " graph view");
            setTooltip (tip);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = r.getHeight() / 28.0f;
            const float rad = std::clamp (6.0f * s, 3.5f, 10.0f);
            const bool active = (owner.displayMode == modeIdx);
            const auto accentCol = owner.bypassed ? colour::textDim : colour::accent;

            const auto bg = active ? colour::panel.interpolatedWith (accentCol, 0.14f)
                                   : (hovered ? colour::controlHover : colour::raised);
            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : (active ? accentCol : strokeLine()));
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            g.setColour (active ? accentCol : colour::text);
            g.setFont (font (std::clamp (12.6f * s, 8.2f, 18.0f), Weight::semibold));
            g.drawFittedText (label, getLocalBounds().reduced (4, 0), juce::Justification::centred, 1, 0.72f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent&) override
        {
            grabKeyboardFocus();
            owner.setGraphMode (modeIdx);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.setGraphMode (modeIdx);
                return true;
            }
            if (k == juce::KeyPress::leftKey || k == juce::KeyPress::rightKey)
            {
                owner.setGraphMode (1 - modeIdx);
                return true;
            }
            return false;
        }

        MrPoorManTecView& owner;
        int modeIdx = 0;
        juce::String label;
        bool hovered = false;
    };

    // =========================================================================
    // Accessible Direct-Entry / Stepped-Choice Value Readout Pill
    // =========================================================================
    struct MrPoorManTecView::ValueReadout final : public juce::Component, public juce::SettableTooltipClient
    {
        ValueReadout (MrPoorManTecView& o, int idx, bool isStepped)
            : owner (o), paramIndex (idx), stepped (isStepped)
        {
            const auto& sp = dsp::mrPoorManTec::specs()[static_cast<size_t> (idx)];
            setWantsKeyboardFocus (true);
            setTitle (juce::String (sp.name) + " value");
            setTooltip (stepped ? (juce::String (sp.name) + " - click or press Enter to choose frequency")
                                : (juce::String (sp.name) + " - click or press Enter to type a value (Escape cancels)"));
            setMouseCursor (stepped ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::IBeamCursor);
        }

        void setText (const juce::String& t)
        {
            if (text != t)
            {
                text = t;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = std::min (r.getWidth() / 92.0f, r.getHeight() / 28.0f);
            const float rad = std::clamp (6.0f * s, 3.5f, 10.0f);

            g.setColour (fieldSurface());
            g.fillRoundedRectangle (r, rad);
            const bool focused = hasKeyboardFocus (true) || (inlineEditor != nullptr && inlineEditor->isVisible());
            g.setColour (focused ? colour::accent : (hovered ? strokeLine() : sectionHairline()));
            g.drawRoundedRectangle (r.reduced (0.5f), rad, focused ? 1.5f : 1.0f);

            if (inlineEditor != nullptr && inlineEditor->isVisible())
                return;

            const auto& lk = currentLook();
            const auto baseCol = owner.semanticColourForParam (paramIndex);
            const auto ink = owner.bypassed
                ? colour::textDim
                : baseCol.interpolatedWith (colour::text, lk.dark ? 0.27f : 0.14f);

            g.setColour (ink);
            g.setFont (monoFont (std::clamp (13.6f * s, 8.2f, 20.5f)));
            auto textArea = getLocalBounds().reduced (std::max (2, juce::roundToInt (4.0f * s)), 0);
            if (stepped)
                textArea.removeFromRight (std::max (9, juce::roundToInt (15.0f * s)));
            g.drawFittedText (text, textArea, juce::Justification::centred, 1, 0.72f);

            if (stepped)
            {
                const float cx = r.getRight() - std::max (8.0f, 14.0f * s);
                const float cy = r.getCentreY();
                const float cw = std::clamp (3.8f * s, 2.2f, 6.0f);
                juce::Path chev;
                chev.startNewSubPath (cx - cw, cy - cw * 0.45f);
                chev.lineTo (cx, cy + cw * 0.55f);
                chev.lineTo (cx + cw, cy - cw * 0.45f);
                g.setColour (baseCol);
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
                const auto& sp = dsp::mrPoorManTec::specs()[static_cast<size_t> (paramIndex)];
                const int n = dsp::choiceCount (sp);
                const int cur = std::clamp (static_cast<int> (std::lround (owner.knobForParam (paramIndex).getValue())), 0, std::max (0, n - 1));
                juce::PopupMenu menu;
                for (int i = 0; i < n; ++i)
                {
                    const auto lbl = juce::String::fromUTF8 (dsp::choiceName (sp, static_cast<float> (i)).c_str());
                    menu.addItem (i + 1, lbl, true, i == cur);
                }
                juce::Component::SafePointer<MrPoorManTecView> safeOwner (&owner);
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
                inlineEditor->onEscapeKey = [this] { dismissEditor(); };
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

            const float s = std::min (static_cast<float> (getWidth()) / 92.0f, static_cast<float> (getHeight()) / 28.0f);
            inlineEditor->setFont (monoFont (std::clamp (13.0f * s, 8.5f, 19.5f)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, fieldSurface());
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
            inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
            inlineEditor->setBounds (getLocalBounds().reduced (2, 1));

            const double curVal = owner.knobForParam (paramIndex).getValue();
            if (paramIndex == dsp::mrPoorManTec::tpDriveIndex && curVal < 0.05)
                inlineEditor->setText ("CAL", false);
            else
                inlineEditor->setText (juce::String (curVal, 1), false);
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

        MrPoorManTecView& owner;
        int paramIndex = 0;
        bool stepped = false;
        bool hovered = false;
        juce::String text;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // =========================================================================
    // Interactive Passive EQ Response Graph (Pre-Amp 5-Section Model)
    // =========================================================================
    struct MrPoorManTecView::PassiveEqGraph final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit PassiveEqGraph (MrPoorManTecView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Passive EQ response graph");
            setDescription ("Calculated pre-amplifier passive EQ response. Drag the LF or HF frequency marker horizontally to snap to stepped frequencies; Escape cancels.");
            setTooltip ("Calculated passive EQ response (before TP Drive and Output) - drag LF or HF markers horizontally");
        }

        [[nodiscard]] juce::Rectangle<float> chartBounds() const noexcept
        {
            // Local well is (28, 122, 904 x 123); SVG chart is (69, 134, 842 x 92) -> local (41, 12, 842 x 92)
            const auto r = getLocalBounds().toFloat();
            const float sx = r.getWidth() / 904.0f;
            const float sy = r.getHeight() / 123.0f;
            return { 41.0f * sx, 12.0f * sy, std::max (20.0f, 842.0f * sx), std::max (16.0f, 92.0f * sy) };
        }

        void invalidateCache()
        {
            cacheValid = false;
            repaint();
        }

        void ensureCurveCache() const
        {
            const float lfB = static_cast<float> (owner.lfBoostKnob.getValue());
            const float lfA = static_cast<float> (owner.lfAttenKnob.getValue());
            const int   lfI = std::clamp (static_cast<int> (std::lround (owner.lfFreqKnob.getValue())), 0, 5);
            const float hfB = static_cast<float> (owner.hfBoostKnob.getValue());
            const float hfA = static_cast<float> (owner.hfAttenKnob.getValue());
            const int   hfI = std::clamp (static_cast<int> (std::lround (owner.hfFreqKnob.getValue())), 0, 6);
            const double sr = owner.activeSampleRate();
            const int mode = owner.displayMode;
            const bool byp = owner.bypassed;

            if (cacheValid && cachedLfB == lfB && cachedLfA == lfA && cachedLfI == lfI
                && cachedHfB == hfB && cachedHfA == hfA && cachedHfI == hfI
                && std::abs (cachedSr - sr) < 0.5 && cachedMode == mode && cachedBypass == byp)
                return;

            cachedLfB = lfB; cachedLfA = lfA; cachedLfI = lfI;
            cachedHfB = hfB; cachedHfA = hfA; cachedHfI = hfI;
            cachedSr = sr; cachedMode = mode; cachedBypass = byp;
            cacheValid = true;

            constexpr int kPoints = 360;
            cachedSamples.clear();
            cachedSamples.reserve (kPoints + 1);
            const double nyquist = sr * 0.5;
            double maxAbs = 0.0;

            for (int i = 0; i <= kPoints; ++i)
            {
                const double t = static_cast<double> (i) / static_cast<double> (kPoints);
                const double f = normToFreq (t);
                if (f >= nyquist * 0.999)
                    break;
                PassiveResponse resp {};
                if (! byp)
                    resp = MrPoorManTecView::evaluatePassiveResponse (f, sr, lfB, lfA, lfI, hfB, hfA, hfI);
                maxAbs = std::max (maxAbs, std::abs (resp.sumDb));
                if (mode != 0 && ! byp)
                {
                    maxAbs = std::max (maxAbs, std::abs (resp.boostDb));
                    maxAbs = std::max (maxAbs, std::abs (resp.attenDb));
                }
                cachedSamples.push_back ({ static_cast<float> (t), resp });
            }

            cachedSpanDb = 24.0;
            for (const double candidate : { 3.0, 6.0, 12.0, 18.0, 24.0 })
            {
                if (maxAbs <= candidate * 0.96)
                {
                    cachedSpanDb = candidate;
                    break;
                }
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float sx = r.getWidth() / 904.0f;
            const float sy = r.getHeight() / 123.0f;
            const float s = std::min (sx, sy);
            const float rad = std::clamp (7.0f * s, 4.0f, 12.0f);

            const auto field = fieldSurface();
            const auto gridMajor = field.interpolatedWith (colour::text, 0.126f);
            const auto gridWeak  = field.interpolatedWith (colour::text, 0.062f);
            const auto zeroLine  = strokeLine();
            const auto sumCol    = owner.bypassed ? colour::textDim : colour::accent;
            const auto lowCol    = owner.lowBandColour();
            const auto hiCol     = owner.highBandColour();
            const auto boostCol  = owner.boostTraceColour();
            const auto attenCol  = owner.attenTraceColour();

            g.setColour (field);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const auto chart = chartBounds();
            const float X = chart.getX(), Y = chart.getY(), W = chart.getWidth(), H = chart.getHeight();
            const float CY = chart.getCentreY();
            const float bot = chart.getBottom();

            ensureCurveCache();
            const double sr = owner.activeSampleRate();
            const double span = cachedSpanDb;

            auto xForHz = [&] (double f) -> float { return X + static_cast<float> (freqToNorm (f)) * W; };
            auto yForDb = [&] (double db) -> float
            {
                return CY - static_cast<float> (std::clamp (db, -span, span) / (span * 2.0)) * H;
            };

            // 1. Logarithmic vertical grid lines (10 Hz..20 kHz)
            for (int p = 1; p <= 4; ++p)
            {
                const double base = std::pow (10.0, static_cast<double> (p));
                for (int k = 1; k <= 9; ++k)
                {
                    const double f = static_cast<double> (k) * base;
                    if (f > 20000.0)
                        continue;
                    const bool major = (k == 1 || k == 2 || k == 5);
                    if (! major && s < 0.72f)
                        continue;
                    const float x = xForHz (f);
                    g.setColour (major ? gridMajor : gridWeak);
                    g.drawLine (x, Y, x, bot, 1.0f);
                }
            }

            // 2. Symmetric horizontal dB grid lines & tick labels
            const float tickFontSz = std::clamp (10.6f * s, 6.8f, 15.0f);
            g.setFont (monoFont (tickFontSz));
            for (int j = -2; j <= 2; ++j)
            {
                if (s < 0.65f && (j == -1 || j == 1))
                    continue;
                const double z = static_cast<double> (j) * span * 0.5;
                const float y = yForDb (z);
                g.setColour (j == 0 ? zeroLine : gridMajor);
                g.drawLine (X, y, X + W, y, j == 0 ? 1.25f : 1.0f);

                g.setColour (j == 0 ? colour::text : colour::textDim);
                juce::String lbl;
                const double az = std::abs (z);
                const bool frac = std::abs (az - std::round (az)) > 0.05;
                if (j == 0)
                    lbl = "0";
                else
                    lbl = (z > 0.0 ? juce::String ("+") : utf8Minus()) + juce::String (az, frac ? 1 : 0);
                g.drawText (lbl, juce::Rectangle<float> (1.0f * sx, y - 7.0f * sy, X - 8.0f * sx, 14.0f * sy),
                            juce::Justification::centredRight, false);
            }

            // 3. Bottom frequency tick labels (drop secondary labels at compact scales)
            struct FreqTick { double hz; const char* lbl; bool primary; };
            constexpr FreqTick fTicks[] {
                {    10.0, "10",     true  },
                {    20.0, "20",     false },
                {    50.0, "50",     true  },
                {   100.0, "100",    true  },
                {   200.0, "200",    false },
                {   500.0, "500",    true  },
                {  1000.0, "1k",     true  },
                {  2000.0, "2k",     false },
                {  5000.0, "5k",     true  },
                { 10000.0, "10k",    true  },
                { 20000.0, "20k Hz", true  }
            };
            for (const auto& ft : fTicks)
            {
                if (! ft.primary && s < 0.72f)
                    continue;
                const float x = xForHz (ft.hz);
                g.setColour (colour::textDim);
                const bool isFirst = (ft.hz <= 10.5);
                const bool isLast  = (ft.hz >= 19900.0);
                const auto just = isFirst ? juce::Justification::centredLeft
                                : isLast  ? juce::Justification::centredRight
                                          : juce::Justification::centred;
                const float boxW = isLast ? 48.0f * sx : 34.0f * sx;
                const float boxX = isFirst ? x : (isLast ? (x - boxW) : (x - boxW * 0.5f));
                g.drawText (ft.lbl, juce::Rectangle<float> (boxX, bot + 2.0f * sy, boxW, 14.0f * sy), just, false);
            }

            // Live output spectrum on the same frequency axis, behind the curves (ADR-0208)
            owner.spectrum.paint (g, chart, xForHz, colour::textDim, std::max (0.8f, 1.0f * s));

            // 4. Curves (Sum fill + optional dashed Boost & dotted Atten + solid Sum)
            if (cachedSamples.size() >= 2u)
            {
                juce::Path sumLine, sumFill, boostLine, attenLine;
                const float xFirst = X + cachedSamples.front().normX * W;
                const float xLast  = X + cachedSamples.back().normX * W;
                sumFill.startNewSubPath (xFirst, CY);

                for (size_t i = 0; i < cachedSamples.size(); ++i)
                {
                    const float px = X + cachedSamples[i].normX * W;
                    const float syVal = yForDb (cachedSamples[i].resp.sumDb);
                    const float byVal = yForDb (cachedSamples[i].resp.boostDb);
                    const float ayVal = yForDb (cachedSamples[i].resp.attenDb);
                    if (i == 0)
                    {
                        sumLine.startNewSubPath (px, syVal);
                        boostLine.startNewSubPath (px, byVal);
                        attenLine.startNewSubPath (px, ayVal);
                    }
                    else
                    {
                        sumLine.lineTo (px, syVal);
                        boostLine.lineTo (px, byVal);
                        attenLine.lineTo (px, ayVal);
                    }
                    sumFill.lineTo (px, syVal);
                }
                sumFill.lineTo (xLast, CY);
                sumFill.closeSubPath();

                {
                    juce::Graphics::ScopedSaveState clipState (g);
                    g.reduceClipRegion (chart.expanded (1.0f, 2.0f).toNearestInt());

                    juce::ColourGradient fillGrad (sumCol.withAlpha (0.28f), X, Y,
                                                   sumCol.withAlpha (0.24f), X, bot, false);
                    fillGrad.addColour (0.50, sumCol.withAlpha (0.06f));
                    g.setGradientFill (fillGrad);
                    g.fillPath (sumFill);

                    if (owner.displayMode != 0 && ! owner.bypassed)
                    {
                        // Boost: dashed line (5, 4)
                        const float bDash[2] { std::max (3.0f, 5.0f * s), std::max (2.5f, 4.0f * s) };
                        juce::Path bStroked;
                        juce::PathStrokeType (std::max (1.2f, 1.65f * s),
                                              juce::PathStrokeType::curved,
                                              juce::PathStrokeType::rounded)
                            .createDashedStroke (bStroked, boostLine, bDash, 2);
                        g.setColour (boostCol);
                        g.fillPath (bStroked);

                        // Atten: dotted line (1.5, 4)
                        const float aDash[2] { std::max (1.2f, 1.6f * s), std::max (2.5f, 4.0f * s) };
                        juce::Path aStroked;
                        juce::PathStrokeType (std::max (1.3f, 1.8f * s),
                                              juce::PathStrokeType::curved,
                                              juce::PathStrokeType::rounded)
                            .createDashedStroke (aStroked, attenLine, aDash, 2);
                        g.setColour (attenCol);
                        g.fillPath (aStroked);
                    }

                    g.setColour (sumCol);
                    g.strokePath (sumLine, juce::PathStrokeType (std::max (1.5f, 2.4f * s),
                                                                 juce::PathStrokeType::curved,
                                                                 juce::PathStrokeType::rounded));
                }
            }

            // 5. Draggable LF & HF Frequency Markers + Badges clamped inside plot bounds
            const int lfIdx = std::clamp (static_cast<int> (std::lround (owner.lfFreqKnob.getValue())), 0, 5);
            const int hfIdx = std::clamp (static_cast<int> (std::lround (owner.hfFreqKnob.getValue())), 0, 6);
            const float lfB = static_cast<float> (owner.lfBoostKnob.getValue());
            const float lfA = static_cast<float> (owner.lfAttenKnob.getValue());
            const float hfB = static_cast<float> (owner.hfBoostKnob.getValue());
            const float hfA = static_cast<float> (owner.hfAttenKnob.getValue());

            auto drawMarker = [&] (int paramIdx, double freqHz, juce::Colour col)
            {
                const float mx = xForHz (freqHz);
                const double sumAtF = owner.bypassed
                    ? 0.0
                    : MrPoorManTecView::evaluatePassiveResponse (freqHz, sr, lfB, lfA, lfIdx, hfB, hfA, hfIdx).sumDb;
                const float my = yForDb (sumAtF);

                // Dashed vertical marker line
                const float dash[2] { std::max (2.0f, 3.0f * s), std::max (2.5f, 4.0f * s) };
                juce::Path vline;
                vline.startNewSubPath (mx, Y);
                vline.lineTo (mx, bot);
                juce::Path stroked;
                juce::PathStrokeType (std::max (0.9f, 1.05f * s)).createDashedStroke (stroked, vline, dash, 2);
                g.setColour (col);
                g.fillPath (stroked);

                // Badge pill clamped strictly inside chart
                const float bw = std::max (42.0f, 74.0f * sx);
                const float bh = std::max (15.0f, 22.0f * sy);
                float bx = (paramIdx == dsp::mrPoorManTec::lfHzIndex) ? (mx + 11.0f * sx) : (mx - bw - 11.0f * sx);
                bx = std::clamp (bx, X + 4.0f * sx, X + W - bw - 4.0f * sx);
                const float by = (my > CY + 1.0f) ? (Y + 3.0f * sy) : (bot - bh - 4.0f * sy);
                const juce::Rectangle<float> badge (bx, by, bw, bh);

                g.setColour (field.interpolatedWith (col, 0.14f));
                g.fillRoundedRectangle (badge, std::clamp (5.0f * s, 3.0f, 8.0f));
                g.setColour (field.interpolatedWith (col, 0.54f));
                g.drawRoundedRectangle (badge.reduced (0.5f), std::clamp (5.0f * s, 3.0f, 8.0f), 1.0f);
                g.setColour (col.interpolatedWith (colour::text, 0.26f));
                g.setFont (monoFont (std::clamp (11.6f * s, 7.5f, 16.0f)));
                const auto lbl = MrPoorManTecView::formatParamValue (paramIdx, paramIdx == dsp::mrPoorManTec::lfHzIndex ? lfIdx : hfIdx);
                g.drawFittedText (lbl, badge.reduced (2.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.72f);

                // Concentric handle circle
                const float outerR = std::max (5.0f, 8.2f * s);
                const float innerR = std::max (2.8f, 4.5f * s);
                g.setColour (field);
                g.fillEllipse (mx - outerR, my - outerR, outerR * 2.0f, outerR * 2.0f);
                g.setColour (col);
                g.drawEllipse (mx - outerR, my - outerR, outerR * 2.0f, outerR * 2.0f, std::max (1.2f, 1.7f * s));
                g.fillEllipse (mx - innerR, my - innerR, innerR * 2.0f, innerR * 2.0f);
            };
            drawMarker (dsp::mrPoorManTec::lfHzIndex,  kLfFreqs[static_cast<size_t> (lfIdx)], lowCol);
            drawMarker (dsp::mrPoorManTec::hfKHzIndex, kHfFreqs[static_cast<size_t> (hfIdx)], hiCol);

            // 6. Cursor hover probe crosshair & dot
            if (probeHz.has_value())
            {
                const float px = xForHz (*probeHz);
                const double pDb = owner.bypassed
                    ? 0.0
                    : MrPoorManTecView::evaluatePassiveResponse (*probeHz, sr, lfB, lfA, lfIdx, hfB, hfA, hfIdx).sumDb;
                const float py = yForDb (pDb);
                g.setColour (colour::textDim.withAlpha (0.75f));
                g.drawLine (px, Y, px, bot, 1.0f);
                const float pr = std::max (3.0f, 4.5f * s);
                g.setColour (colour::text);
                g.fillEllipse (px - pr, py - pr, pr * 2.0f, pr * 2.0f);
                g.setColour (field);
                g.drawEllipse (px - pr, py - pr, pr * 2.0f, pr * 2.0f, std::max (1.0f, 1.5f * s));
            }
        }

        void mouseMove (const juce::MouseEvent& ev) override
        {
            const auto chart = chartBounds();
            if (chart.contains (ev.position))
            {
                const double norm = std::clamp (static_cast<double> ((ev.position.x - chart.getX()) / std::max (1.0f, chart.getWidth())), 0.0, 1.0);
                const double f = normToFreq (norm);
                probeHz = std::min (f, owner.activeSampleRate() * 0.499);
                const int hit = hitTestMarker (ev.position.x);
                setMouseCursor (hit >= 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::CrosshairCursor);
            }
            else
            {
                probeHz.reset();
                setMouseCursor (juce::MouseCursor::NormalCursor);
            }
            repaint();
            owner.repaint (owner.getLocalBounds().removeFromTop (juce::roundToInt (130.0f * owner.currentScale())));
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            probeHz.reset();
            repaint();
            owner.repaint (owner.getLocalBounds().removeFromTop (juce::roundToInt (130.0f * owner.currentScale())));
        }

        void mouseDown (const juce::MouseEvent& ev) override
        {
            grabKeyboardFocus();
            const int hit = hitTestMarker (ev.position.x);
            if (hit >= 0)
            {
                owner.beginMarkerDrag (hit);
                applyMarkerPointer (ev.position.x);
            }
        }

        void mouseDrag (const juce::MouseEvent& ev) override
        {
            if (owner.isMarkerDragging())
                applyMarkerPointer (ev.position.x);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (owner.isMarkerDragging())
                owner.endMarkerDrag (false);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey && owner.isMarkerDragging())
            {
                owner.endMarkerDrag (true);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        [[nodiscard]] int hitTestMarker (float localX) const noexcept
        {
            const auto chart = chartBounds();
            const float X = chart.getX(), W = chart.getWidth();
            const int lfIdx = std::clamp (static_cast<int> (std::lround (owner.lfFreqKnob.getValue())), 0, 5);
            const int hfIdx = std::clamp (static_cast<int> (std::lround (owner.hfFreqKnob.getValue())), 0, 6);
            const float lfX = X + static_cast<float> (freqToNorm (kLfFreqs[static_cast<size_t> (lfIdx)])) * W;
            const float hfX = X + static_cast<float> (freqToNorm (kHfFreqs[static_cast<size_t> (hfIdx)])) * W;
            const float dLf = std::abs (localX - lfX);
            const float dHf = std::abs (localX - hfX);
            const float hitRadius = std::max (14.0f, 18.0f * (W / 842.0f));
            if (dLf <= hitRadius && dLf <= dHf)
                return dsp::mrPoorManTec::lfHzIndex;
            if (dHf <= hitRadius)
                return dsp::mrPoorManTec::hfKHzIndex;
            return -1;
        }

        void applyMarkerPointer (float localX)
        {
            const auto chart = chartBounds();
            const float normX = std::clamp ((localX - chart.getX()) / std::max (1.0f, chart.getWidth()), 0.0f, 1.0f);
            owner.updateMarkerDrag (normX);
        }

        struct CachedSample
        {
            float normX = 0.0f;
            PassiveResponse resp {};
        };

        MrPoorManTecView& owner;
        std::optional<double> probeHz;

        mutable bool cacheValid = false;
        mutable float cachedLfB = -1.0f, cachedLfA = -1.0f, cachedHfB = -1.0f, cachedHfA = -1.0f;
        mutable int cachedLfI = -1, cachedHfI = -1, cachedMode = -1;
        mutable double cachedSr = 0.0, cachedSpanDb = 3.0;
        mutable bool cachedBypass = false;
        mutable std::vector<CachedSample> cachedSamples;
    };

    // =========================================================================
    // Static Pure Helpers & Default Scale Persistence
    // =========================================================================
    MrPoorManTecView::PassiveResponse MrPoorManTecView::evaluatePassiveResponse (
        double freqHz, double sampleRate,
        float lfBoost, float lfAtten, int lfIdx,
        float hfBoost, float hfAtten, int hfIdx) noexcept
    {
        const double sr = std::max (8000.0, sampleRate);
        const double f = std::clamp (freqHz, 1.0, sr * 0.499);
        const double L = dsp::mrPoorManTec::lfChoiceHz (std::clamp (lfIdx, 0, 5));
        const double H = dsp::mrPoorManTec::hfChoiceHz (std::clamp (hfIdx, 0, 6));
        const double lfB = dialTaper (lfBoost);
        const double lfA = dialTaper (lfAtten);
        const double hfB = dialTaper (hfBoost);
        const double hfA = dialTaper (hfAtten);

        const BiquadCoeffs s0 = makeLowShelf  (sr, 1.05 * L,  13.5 * lfB);
        const BiquadCoeffs s1 = makeLowShelf  (sr, 1.75 * L, -12.5 * lfA);
        const BiquadCoeffs s2 = makePeak      (sr, 2.15 * L, 0.72, -4.5 * lfA);
        const BiquadCoeffs s3 = makeHighShelf (sr, H,         14.0 * hfB);
        const BiquadCoeffs s4 = makeHighShelf (sr, 1.32 * H, -15.0 * hfA);

        const double w = 2.0 * std::numbers::pi * f / sr;
        const double cosW = std::cos (w), sinW = std::sin (w);

        const double boostDb = biquadDbAt (s0, cosW, sinW) + biquadDbAt (s3, cosW, sinW);
        const double attenDb = biquadDbAt (s1, cosW, sinW) + biquadDbAt (s2, cosW, sinW) + biquadDbAt (s4, cosW, sinW);
        return { boostDb + attenDb, boostDb, attenDb };
    }

    int MrPoorManTecView::nearestFreqChoiceIndex (int paramIndex, float normX) noexcept
    {
        const double x = std::clamp (static_cast<double> (normX), 0.0, 1.0);
        if (paramIndex == dsp::mrPoorManTec::lfHzIndex)
        {
            int best = 0;
            double bestDist = std::abs (freqToNorm (kLfFreqs[0]) - x);
            for (int i = 1; i < static_cast<int> (kLfFreqs.size()); ++i)
            {
                const double d = std::abs (freqToNorm (kLfFreqs[static_cast<size_t> (i)]) - x);
                if (d < bestDist) { bestDist = d; best = i; }
            }
            return best;
        }
        if (paramIndex == dsp::mrPoorManTec::hfKHzIndex)
        {
            int best = 0;
            double bestDist = std::abs (freqToNorm (kHfFreqs[0]) - x);
            for (int i = 1; i < static_cast<int> (kHfFreqs.size()); ++i)
            {
                const double d = std::abs (freqToNorm (kHfFreqs[static_cast<size_t> (i)]) - x);
                if (d < bestDist) { bestDist = d; best = i; }
            }
            return best;
        }
        return 0;
    }

    juce::String MrPoorManTecView::formatParamValue (int paramIndex, double value)
    {
        if (paramIndex == dsp::mrPoorManTec::lfHzIndex || paramIndex == dsp::mrPoorManTec::hfKHzIndex)
        {
            const auto& sp = dsp::mrPoorManTec::specs()[static_cast<size_t> (paramIndex)];
            return juce::String::fromUTF8 (dsp::choiceName (sp, static_cast<float> (value)).c_str());
        }
        if (paramIndex == dsp::mrPoorManTec::tpDriveIndex)
            return value < 0.05 ? juce::String ("CAL") : ("+" + juce::String (value, 1) + " dB");
        if (paramIndex == dsp::mrPoorManTec::outputIndex)
            return formatSignedDb (value);
        // Tone dials (LF/HF Boost & Atten): unitless 0.0..10.0 positions (NEVER labeled dB)
        return juce::String (std::clamp (value, 0.0, 10.0), 1);
    }

    float MrPoorManTecView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrPoorManTecDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrPoorManTecView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrPoorManTecDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrPoorManTecView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrPoorManTecDefaultScale);
        props.saveIfNeeded();
    }

    // =========================================================================
    // Lifecycle & Wiring
    // =========================================================================
    MrPoorManTecView::MrPoorManTecView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        knobLnf = std::make_unique<KnobLookAndFeel> (*this);

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrPoorManTec, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float sc) { MrPoorManTecView::saveDefaultScale (sc); };
        chrome->onResetDefaultScale = [this]
        {
            MrPoorManTecView::resetDefaultScale();
            if (onScaleRequested)
                onScaleRequested (MrPoorManTecView::defaultScale);
        };
        chrome->attachToHost();

        modeButtons[0] = std::make_unique<ModeButton> (*this, 0, "Sum", "Show combined passive EQ curve");
        modeButtons[1] = std::make_unique<ModeButton> (*this, 1, "Boost + Atten", "Overlay Boost and Atten contributions alongside Sum");
        for (auto& mb : modeButtons)
            addAndMakeVisible (*mb);

        eqGraph = std::make_unique<PassiveEqGraph> (*this);
        addAndMakeVisible (*eqGraph);

        redBypassButton = std::make_unique<RedBypassButton> (*this);
        redBypassButton->onClick = [this] { toggleSharedBypass(); };
        addAndMakeVisible (*redBypassButton);

        lfFreqKnob.setRange (0.0, 5.0, 1.0);
        hfFreqKnob.setRange (0.0, 6.0, 1.0);

        lfBoostKnob.setTooltip ("Low-frequency passive boost dial (0.0 to 10.0; unitless position)");
        lfAttenKnob.setTooltip ("Low-frequency passive attenuation dial (0.0 to 10.0; distinct curve from Boost)");
        lfFreqKnob.setTooltip  ("Stepped LF frequency selector: 20, 30, 40, 60, 70, 100 Hz");
        tpDriveKnob.setTooltip ("Line-amp TP Drive above calibrated CAL unity (0.0 CAL to +12.0 dB; no oversampling)");
        outputKnob.setTooltip  ("Clean post-amplifier output trim (-24.0 to +12.0 dB; 0.0 dB unity)");
        hfBoostKnob.setTooltip ("High-frequency passive boost dial (0.0 to 10.0; unitless position)");
        hfAttenKnob.setTooltip ("High-frequency passive attenuation dial (0.0 to 10.0; shares HF Freq selector)");
        hfFreqKnob.setTooltip  ("Shared stepped HF frequency selector: 3, 4, 5, 8, 10, 12, 16 kHz");

        wireKnob (lfBoostKnob, dsp::mrPoorManTec::lfBoostIndex, "lfBoost");
        wireKnob (lfAttenKnob, dsp::mrPoorManTec::lfAttenIndex, "lfAtten");
        wireKnob (lfFreqKnob,  dsp::mrPoorManTec::lfHzIndex,    "lfHz");
        wireKnob (hfBoostKnob, dsp::mrPoorManTec::hfBoostIndex, "hfBoost");
        wireKnob (hfAttenKnob, dsp::mrPoorManTec::hfAttenIndex, "hfAtten");
        wireKnob (hfFreqKnob,  dsp::mrPoorManTec::hfKHzIndex,   "hfKHz");
        wireKnob (tpDriveKnob, dsp::mrPoorManTec::tpDriveIndex, "tpDriveDb");
        wireKnob (outputKnob,  dsp::mrPoorManTec::outputIndex,  "outputDb");

        for (int i = 0; i < 8; ++i)
        {
            const bool stepped = (i == dsp::mrPoorManTec::lfHzIndex || i == dsp::mrPoorManTec::hfKHzIndex);
            readouts[static_cast<size_t> (i)] = std::make_unique<ValueReadout> (*this, i, stepped);
            addAndMakeVisible (*readouts[static_cast<size_t> (i)]);
        }

        // Logical keyboard focus order: Mode buttons -> Graph -> LF (Boost, Freq, Atten) -> Line Amp (Bypass, TP Drive, Output) -> HF (Boost, Freq, Atten)
        modeButtons[0]->setExplicitFocusOrder (10);
        modeButtons[1]->setExplicitFocusOrder (11);
        eqGraph->setExplicitFocusOrder (12);
        lfBoostKnob.setExplicitFocusOrder (13);
        readouts[dsp::mrPoorManTec::lfBoostIndex]->setExplicitFocusOrder (14);
        lfFreqKnob.setExplicitFocusOrder (15);
        readouts[dsp::mrPoorManTec::lfHzIndex]->setExplicitFocusOrder (16);
        lfAttenKnob.setExplicitFocusOrder (17);
        readouts[dsp::mrPoorManTec::lfAttenIndex]->setExplicitFocusOrder (18);
        redBypassButton->setExplicitFocusOrder (19);
        tpDriveKnob.setExplicitFocusOrder (20);
        readouts[dsp::mrPoorManTec::tpDriveIndex]->setExplicitFocusOrder (21);
        outputKnob.setExplicitFocusOrder (22);
        readouts[dsp::mrPoorManTec::outputIndex]->setExplicitFocusOrder (23);
        hfBoostKnob.setExplicitFocusOrder (24);
        readouts[dsp::mrPoorManTec::hfBoostIndex]->setExplicitFocusOrder (25);
        hfFreqKnob.setExplicitFocusOrder (26);
        readouts[dsp::mrPoorManTec::hfKHzIndex]->setExplicitFocusOrder (27);
        hfAttenKnob.setExplicitFocusOrder (28);
        readouts[dsp::mrPoorManTec::hfAttenIndex]->setExplicitFocusOrder (29);

        setSize (baseWidth, baseHeight);
        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrPoorManTecView::~MrPoorManTecView()
    {
        stopTimer();
        studio.removeListener (this);
        for (int i = 0; i < 8; ++i)
            knobForParam (i).setLookAndFeel (nullptr);
    }

    // =========================================================================
    // Helpers, Colours, State Sync & Edits
    // =========================================================================
    model::Effect* MrPoorManTecView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrPoorManTecView::effect() const { return studio.project().findEffect (effectId); }

    int MrPoorManTecView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    double MrPoorManTecView::activeSampleRate() const noexcept
    {
        if (previewSampleRate > 0.0)
            return previewSampleRate;
        const double hostSr = studio.player().sampleRateInUse();
        return hostSr > 0.0 ? hostSr : 48000.0;
    }

    void MrPoorManTecView::setPreviewSampleRate (double sr)
    {
        previewSampleRate = sr > 0.0 ? sr : 0.0;
        invalidateGraphCache();
    }

    ui::Knob& MrPoorManTecView::knobForParam (int paramIndex) noexcept
    {
        switch (paramIndex)
        {
            case dsp::mrPoorManTec::lfBoostIndex: return lfBoostKnob;
            case dsp::mrPoorManTec::lfAttenIndex: return lfAttenKnob;
            case dsp::mrPoorManTec::lfHzIndex:    return lfFreqKnob;
            case dsp::mrPoorManTec::hfBoostIndex: return hfBoostKnob;
            case dsp::mrPoorManTec::hfAttenIndex: return hfAttenKnob;
            case dsp::mrPoorManTec::hfKHzIndex:   return hfFreqKnob;
            case dsp::mrPoorManTec::tpDriveIndex: return tpDriveKnob;
            case dsp::mrPoorManTec::outputIndex:  return outputKnob;
            default:                              return lfBoostKnob;
        }
    }

    juce::Colour MrPoorManTecView::lowBandColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return currentLook().dark ? colour::band4 : colour::band4.interpolatedWith (colour::text, 0.42f);
    }

    juce::Colour MrPoorManTecView::highBandColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return currentLook().dark ? colour::band2 : colour::band2.interpolatedWith (colour::text, 0.25f);
    }

    juce::Colour MrPoorManTecView::boostTraceColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return currentLook().dark ? colour::band5 : colour::band5.interpolatedWith (colour::text, 0.32f);
    }

    juce::Colour MrPoorManTecView::attenTraceColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return currentLook().dark ? colour::band7 : colour::band7.interpolatedWith (colour::text, 0.40f);
    }

    juce::Colour MrPoorManTecView::semanticColourForParam (int paramIndex) const noexcept
    {
        if (bypassed)
            return colour::textDim;
        if (paramIndex == dsp::mrPoorManTec::lfBoostIndex
            || paramIndex == dsp::mrPoorManTec::lfAttenIndex
            || paramIndex == dsp::mrPoorManTec::lfHzIndex)
            return lowBandColour();
        if (paramIndex == dsp::mrPoorManTec::hfBoostIndex
            || paramIndex == dsp::mrPoorManTec::hfAttenIndex
            || paramIndex == dsp::mrPoorManTec::hfKHzIndex)
            return highBandColour();
        return colour::accent;
    }

    void MrPoorManTecView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrPoorManTecView::wireKnob (ui::Knob& knob, int paramIndex, const char* paramId)
    {
        const float startRad = juce::degreesToRadians (221.0f);
        const float endRad   = juce::degreesToRadians (499.0f);
        knob.setRotaryParameters (startRad, endRad, true);
        knob.getProperties().set ("pmtParamIndex", paramIndex);
        knob.getProperties().set ("pmtStepCount",
                                  paramIndex == dsp::mrPoorManTec::lfHzIndex ? 6
                                : paramIndex == dsp::mrPoorManTec::hfKHzIndex ? 7 : 0);
        knob.setLookAndFeel (knobLnf.get());
        knob.setWantsKeyboardFocus (true);
        knob.setTitle (dsp::mrPoorManTec::specs()[static_cast<size_t> (paramIndex)].name);

        knob.onDragStart = [this, paramId]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        knob.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        knob.onValueChange = [this, &knob, paramIndex, paramId]
        {
            const float v = static_cast<float> (knob.getValue());
            edit ([paramId, v] (model::Effect& e) { e.params[paramId] = v; }, false);
            syncReadoutText (paramIndex);
            invalidateGraphCache();
        };
        addAndMakeVisible (knob);
    }

    void MrPoorManTecView::commitDiscreteParam (int paramIndex, int choiceIdx)
    {
        const auto& sp = dsp::mrPoorManTec::specs()[static_cast<size_t> (paramIndex)];
        const int maxIdx = std::max (0, dsp::choiceCount (sp) - 1);
        const float clamped = static_cast<float> (std::clamp (choiceIdx, 0, maxIdx));
        const int ch = channel();
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, sp.id, true);
        if (auto* e = effect())
            e->params[sp.id] = clamped;
        studio.changed();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, sp.id, false);
    }

    bool MrPoorManTecView::commitValueText (int paramIndex, const juce::String& text)
    {
        if (paramIndex < 0 || paramIndex >= 8)
            return false;
        const auto& sp = dsp::mrPoorManTec::specs()[static_cast<size_t> (paramIndex)];
        const auto trimmed = text.trim().toLowerCase();

        if (paramIndex == dsp::mrPoorManTec::tpDriveIndex && trimmed == "cal")
        {
            const int ch = channel();
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, sp.id, true);
            if (auto* e = effect())
                e->params[sp.id] = 0.0f;
            studio.changed();
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, sp.id, false);
            return true;
        }

        double parsed = 0.0;
        bool hadKhz = false;
        if (! parseNumeric (text, parsed, hadKhz))
            return false;

        if (paramIndex == dsp::mrPoorManTec::lfHzIndex)
        {
            const double hz = hadKhz ? (parsed * 1000.0) : parsed;
            int best = 0;
            double bestDist = std::abs (kLfFreqs[0] - hz);
            for (int i = 1; i < static_cast<int> (kLfFreqs.size()); ++i)
            {
                const double d = std::abs (kLfFreqs[static_cast<size_t> (i)] - hz);
                if (d < bestDist) { bestDist = d; best = i; }
            }
            commitDiscreteParam (paramIndex, best);
            return true;
        }
        if (paramIndex == dsp::mrPoorManTec::hfKHzIndex)
        {
            const double hz = (hadKhz || parsed < 100.0) ? (parsed * 1000.0) : parsed;
            int best = 0;
            double bestDist = std::abs (kHfFreqs[0] - hz);
            for (int i = 1; i < static_cast<int> (kHfFreqs.size()); ++i)
            {
                const double d = std::abs (kHfFreqs[static_cast<size_t> (i)] - hz);
                if (d < bestDist) { bestDist = d; best = i; }
            }
            commitDiscreteParam (paramIndex, best);
            return true;
        }

        const float clamped = std::clamp (static_cast<float> (parsed), sp.min, sp.max);
        const int ch = channel();
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, sp.id, true);
        if (auto* e = effect())
            e->params[sp.id] = clamped;
        studio.changed();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, sp.id, false);
        return true;
    }

    void MrPoorManTecView::stepParamByKey (int paramIndex, int dir, bool fine)
    {
        if (paramIndex < 0 || paramIndex >= 8)
            return;
        const auto& sp = dsp::mrPoorManTec::specs()[static_cast<size_t> (paramIndex)];
        if (paramIndex == dsp::mrPoorManTec::lfHzIndex || paramIndex == dsp::mrPoorManTec::hfKHzIndex)
        {
            const int cur = static_cast<int> (std::lround (knobForParam (paramIndex).getValue()));
            commitDiscreteParam (paramIndex, cur + dir);
            return;
        }
        const float delta = (paramIndex == dsp::mrPoorManTec::tpDriveIndex || paramIndex == dsp::mrPoorManTec::outputIndex)
            ? (fine ? 0.1f : 0.5f)
            : (fine ? 0.1f : 0.5f);
        const float next = std::clamp (static_cast<float> (knobForParam (paramIndex).getValue()) + static_cast<float> (dir) * delta,
                                       sp.min, sp.max);
        const int ch = channel();
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, sp.id, true);
        if (auto* e = effect())
            e->params[sp.id] = next;
        studio.changed();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, sp.id, false);
    }

    void MrPoorManTecView::beginMarkerDrag (int markerParamIndex)
    {
        if (markerParamIndex != dsp::mrPoorManTec::lfHzIndex && markerParamIndex != dsp::mrPoorManTec::hfKHzIndex)
            return;
        if (markerDragParam >= 0)
            return;
        markerDragParam = markerParamIndex;
        markerDragStartIdx = static_cast<int> (std::lround (knobForParam (markerParamIndex).getValue()));
        const auto& sp = dsp::mrPoorManTec::specs()[static_cast<size_t> (markerParamIndex)];
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, true);
    }

    void MrPoorManTecView::updateMarkerDrag (float normX)
    {
        if (markerDragParam < 0)
            return;
        const int nextIdx = nearestFreqChoiceIndex (markerDragParam, normX);
        const auto& sp = dsp::mrPoorManTec::specs()[static_cast<size_t> (markerDragParam)];
        edit ([id = sp.id, v = static_cast<float> (nextIdx)] (model::Effect& e) { e.params[id] = v; }, false);
    }

    void MrPoorManTecView::endMarkerDrag (bool cancel)
    {
        if (markerDragParam < 0)
            return;
        const int pIdx = markerDragParam;
        const int restoreIdx = markerDragStartIdx;
        markerDragParam = -1;
        const auto& sp = dsp::mrPoorManTec::specs()[static_cast<size_t> (pIdx)];
        if (cancel)
            edit ([id = sp.id, v = static_cast<float> (restoreIdx)] (model::Effect& e) { e.params[id] = v; }, false);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, false);
    }

    void MrPoorManTecView::setGraphMode (int modeIndex)
    {
        const int next = std::clamp (modeIndex, 0, 1);
        if (displayMode == next)
            return;
        displayMode = next;
        for (auto& mb : modeButtons)
            if (mb != nullptr)
                mb->repaint();
        invalidateGraphCache();
        repaint();
    }

    void MrPoorManTecView::toggleSharedBypass()
    {
        edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true);
    }

    void MrPoorManTecView::selectBank (int bankIndex) { if (chrome != nullptr) chrome->selectBank (bankIndex); }
    void MrPoorManTecView::copyActiveBankToOther() { if (chrome != nullptr) chrome->copyActiveBankToOther(); }
    void MrPoorManTecView::restoreActiveBankToPreset() { if (chrome != nullptr) chrome->restoreActiveBankToPreset(); }
    int MrPoorManTecView::activeBankIndex() const noexcept { return chrome != nullptr ? chrome->activeBankIndex() : 0; }
    void MrPoorManTecView::setControlsDrawerOpen (bool open) { if (chrome != nullptr) chrome->setControlsDrawerOpen (open); }
    bool MrPoorManTecView::isControlsDrawerOpen() const noexcept { return chrome != nullptr && chrome->isControlsDrawerOpen(); }
    int MrPoorManTecView::controlsDrawerParamCount() const noexcept { return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0; }
    juce::String MrPoorManTecView::currentPresetLabel() const { return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default"); }

    void MrPoorManTecView::syncReadoutText (int paramIndex)
    {
        if (paramIndex >= 0 && paramIndex < 8 && readouts[static_cast<size_t> (paramIndex)] != nullptr)
            readouts[static_cast<size_t> (paramIndex)]->setText (
                formatParamValue (paramIndex, knobForParam (paramIndex).getValue()));
    }

    void MrPoorManTecView::invalidateGraphCache()
    {
        if (eqGraph != nullptr)
            eqGraph->invalidateCache();
    }

    void MrPoorManTecView::projectChanged()
    {
        refresh();
    }

    void MrPoorManTecView::timerCallback()
    {
        bool graphDirty = false;
        const double sr = activeSampleRate();
        if (std::abs (sr - lastObservedSampleRate) > 0.5)
        {
            lastObservedSampleRate = sr;
            graphDirty = true;
        }

        if (const auto ch = channel(); ch >= 0)
        {
            for (int i = 0; i < 8; ++i)
            {
                auto& k = knobForParam (i);
                if (k.isMouseButtonDown() || markerDragParam == i)
                    continue;
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, kParamIds[i]))
                {
                    if (std::abs (static_cast<double> (*v) - k.getValue()) > 1.0e-4)
                    {
                        k.setValue (*v, juce::dontSendNotification);
                        syncReadoutText (i);
                        if (i < 6)
                            graphDirty = true;
                    }
                }
            }
        }

        if (chrome != nullptr)
            chrome->syncAutomatedValues();
        if (graphDirty)
            invalidateGraphCache();
        if (spectrum.update (studio.player().builtInEffect (effectId), studio.player().sampleRateInUse()) && eqGraph != nullptr)
            eqGraph->repaint();
    }

    void MrPoorManTecView::refresh()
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
        if (chrome != nullptr)
            chrome->refreshFromModel();

        for (int i = 0; i < 8; ++i)
        {
            auto& k = knobForParam (i);
            if (! k.isMouseButtonDown() && markerDragParam != i)
                k.setValue (readParam (kParamIds[i], kParamDefaults[i]), juce::dontSendNotification);
            syncReadoutText (i);
        }

        if (redBypassButton != nullptr)
            redBypassButton->repaint();
        for (auto& mb : modeButtons)
            if (mb != nullptr)
                mb->repaint();
        invalidateGraphCache();
        repaint();
    }

    void MrPoorManTecView::lookAndFeelChanged()
    {
        for (int i = 0; i < 8; ++i)
            knobForParam (i).setLookAndFeel (knobLnf.get());
        for (auto& ro : readouts)
            if (ro != nullptr) ro->repaint();
        for (auto& mb : modeButtons)
            if (mb != nullptr) mb->repaint();
        if (redBypassButton != nullptr)
            redBypassButton->repaint();
        if (eqGraph != nullptr)
            eqGraph->repaint();
        repaint();
    }

    void MrPoorManTecView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    // =========================================================================
    // Unified 960x508 Layout & Paint
    // =========================================================================
    void MrPoorManTecView::resized()
    {
        const float cs = currentScale();
        if (chrome == nullptr)
            return;
        chrome->layout (getLocalBounds(), cs);

        const auto bounds = getLocalBounds();
        const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (baseWidth);
        const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (baseHeight);
        const float s = std::min (sx, sy);

        auto rx = [&] (float x, float y, float w, float h) -> juce::Rectangle<int>
        {
            return { bounds.getX() + juce::roundToInt (x * sx),
                     bounds.getY() + juce::roundToInt (y * sy),
                     std::max (14, juce::roundToInt (w * sx)),
                     std::max (14, juce::roundToInt (h * sy)) };
        };
        auto sqCentered = [&] (float cx, float cy, float size) -> juce::Rectangle<int>
        {
            const int d = std::max (28, juce::roundToInt (size * s));
            return juce::Rectangle<int> (d, d).withCentre ({ bounds.getX() + juce::roundToInt (cx * sx),
                                                             bounds.getY() + juce::roundToInt (cy * sy) });
        };

        // Top PASSIVE EQ controls
        modeButtons[0]->setBounds (rx (688.0f, 87.0f,  86.0f, 28.0f));
        modeButtons[1]->setBounds (rx (780.0f, 87.0f, 148.0f, 28.0f));
        eqGraph->setBounds        (rx ( 28.0f, 122.0f, 904.0f, 123.0f));

        // Center shared hardware bypass button
        redBypassButton->setBounds (rx (477.0f, 274.0f, 110.0f, 26.0f));

        // 8 rotaries centered at y=374 (x = 75, 182, 290 | 424, 536 | 670, 777, 885)
        // Visual order differs from storage order; each knob & readout is bound by exact parameter index
        struct KnobSlot { int paramIdx; float cx; float dialBox; float pillW; };
        constexpr KnobSlot slots[8] {
            { dsp::mrPoorManTec::lfBoostIndex,  75.0f, 92.0f, 92.0f },
            { dsp::mrPoorManTec::lfHzIndex,    182.0f, 86.0f, 92.0f },
            { dsp::mrPoorManTec::lfAttenIndex, 290.0f, 92.0f, 92.0f },
            { dsp::mrPoorManTec::tpDriveIndex, 424.0f, 92.0f, 99.0f },
            { dsp::mrPoorManTec::outputIndex,  536.0f, 92.0f, 99.0f },
            { dsp::mrPoorManTec::hfBoostIndex, 670.0f, 92.0f, 92.0f },
            { dsp::mrPoorManTec::hfKHzIndex,   777.0f, 86.0f, 92.0f },
            { dsp::mrPoorManTec::hfAttenIndex, 885.0f, 92.0f, 92.0f }
        };
        for (const auto& sl : slots)
        {
            knobForParam (sl.paramIdx).setBounds (sqCentered (sl.cx, 372.0f, sl.dialBox));
            readouts[static_cast<size_t> (sl.paramIdx)]->setBounds (
                rx (sl.cx - sl.pillW * 0.5f, 419.0f, sl.pillW, 28.0f));
        }
    }

    void MrPoorManTecView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome == nullptr)
            return;
        chrome->paint (g, getLocalBounds(), cs, true);

        const auto bounds = getLocalBounds();
        const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (baseWidth);
        const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (baseHeight);
        const float s = std::min (sx, sy);

        auto rf = [&] (float x, float y, float w, float h) -> juce::Rectangle<float>
        {
            return { bounds.getX() + x * sx, bounds.getY() + y * sy, w * sx, h * sy };
        };

        const float cardRad = std::clamp ((currentLook().radius + 3.0f) * s, 5.0f, 16.0f);
        auto drawCard = [&] (juce::Rectangle<float> r)
        {
            g.setColour (colour::raised);
            g.fillRoundedRectangle (r, cardRad);
            g.setColour (sectionHairline());
            g.drawRoundedRectangle (r.reduced (0.5f), cardRad, 1.0f);
        };

        const auto sumCol   = bypassed ? colour::textDim : colour::accent;
        const auto lowCol   = lowBandColour();
        const auto hiCol    = highBandColour();
        const auto boostCol = boostTraceColour();
        const auto attenCol = attenTraceColour();

        // ---------------- 1. TOP PASSIVE EQ CARD (16, 79, 928 x 177) ----------------
        drawCard (rf (16.0f, 79.0f, 928.0f, 177.0f));

        g.setColour (colour::text);
        g.setFont (font (std::clamp (11.8f * s, 8.0f, 17.0f), Weight::semibold));
        g.drawText ("PASSIVE EQ", rf (32.0f, 91.0f, 108.0f, 20.0f), juce::Justification::centredLeft, true);

        // Legend (Sum / Dry, and in Boost + Atten mode: dashed Boost + dotted Atten)
        {
            const float ly = bounds.getY() + 101.0f * sy;
            const auto legFont = font (std::clamp (11.8f * s, 7.6f, 16.0f), Weight::medium);
            g.setFont (legFont);

            auto drawLegend = [&] (float lxLogical, const juce::String& name, juce::Colour col, int style)
            {
                const float lx = bounds.getX() + lxLogical * sx;
                const float lw = 19.0f * sx;
                if (style == 0)
                {
                    g.setColour (col);
                    g.drawLine (lx, ly, lx + lw, ly, std::max (1.5f, 2.3f * s));
                }
                else
                {
                    const float dash[2] { style == 1 ? std::max (2.5f, 4.0f * s) : std::max (1.2f, 1.5f * s),
                                          style == 1 ? std::max (2.0f, 3.0f * s) : std::max (2.2f, 3.5f * s) };
                    juce::Path p;
                    p.startNewSubPath (lx, ly);
                    p.lineTo (lx + lw, ly);
                    juce::Path sp;
                    juce::PathStrokeType (std::max (1.4f, 2.2f * s),
                                          juce::PathStrokeType::curved,
                                          juce::PathStrokeType::rounded)
                        .createDashedStroke (sp, p, dash, 2);
                    g.setColour (col);
                    g.fillPath (sp);
                }
                g.setColour (colour::textDim);
                g.drawText (name, juce::Rectangle<float> (lx + lw + 5.0f * sx, ly - 9.0f * sy, 62.0f * sx, 18.0f * sy),
                            juce::Justification::centredLeft, true);
            };

            drawLegend (144.0f, bypassed ? "Dry" : "Sum", sumCol, 0);
            if (displayMode != 0 && ! bypassed)
            {
                drawLegend (215.0f, "Boost", boostCol, 1);
                drawLegend (300.0f, "Atten", attenCol, 2);
            }
        }

        // Right-aligned passive descriptor OR live cursor probe readout
        if (eqGraph != nullptr && eqGraph->probeHz.has_value())
        {
            const double f = *eqGraph->probeHz;
            const double pDb = bypassed
                ? 0.0
                : evaluatePassiveResponse (f, activeSampleRate(),
                                           static_cast<float> (lfBoostKnob.getValue()),
                                           static_cast<float> (lfAttenKnob.getValue()),
                                           std::clamp (static_cast<int> (std::lround (lfFreqKnob.getValue())), 0, 5),
                                           static_cast<float> (hfBoostKnob.getValue()),
                                           static_cast<float> (hfAttenKnob.getValue()),
                                           std::clamp (static_cast<int> (std::lround (hfFreqKnob.getValue())), 0, 6)).sumDb;
            g.setFont (monoFont (std::clamp (12.4f * s, 8.0f, 17.0f)));
            g.setColour (colour::text);
            g.drawText (formatProbeHz (f), rf (440.0f, 91.0f, 118.0f, 20.0f), juce::Justification::centredRight, true);
            g.setColour (sumCol);
            g.drawText (formatSignedDb (pDb), rf (566.0f, 91.0f, 100.0f, 20.0f), juce::Justification::centredRight, true);
        }
        else if (s >= 0.62f)
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (12.0f * s, 8.0f, 16.0f), Weight::medium));
            const juce::String desc = bypassed ? ("Bypassed" + utf8Middot() + "Dry signal")
                                               : juce::String ("Before TP Drive and Output");
            g.drawText (desc, rf (400.0f, 91.0f, 266.0f, 20.0f), juce::Justification::centredRight, true);
        }

        // ---------------- 2. BOTTOM THREE CARDS (y = 266, h = 190) ----------------
        auto drawSection = [&] (float x, float w, const char* title, juce::Colour accent)
        {
            drawCard (rf (x, 266.0f, w, 190.0f));
            g.setColour (accent);
            g.fillRoundedRectangle (rf (x + 14.0f, 281.0f, 3.0f, 12.0f), 1.5f * s);
            g.setColour (colour::textDim.interpolatedWith (colour::text, 0.60f));
            g.setFont (font (std::clamp (11.8f * s, 8.0f, 16.5f), Weight::semibold));
            g.drawText (title, rf (x + 25.0f, 278.0f, w - 70.0f, 18.0f), juce::Justification::centredLeft, true);
            g.setColour (sectionHairline());
            g.drawLine (bounds.getX() + (x + 13.0f) * sx, bounds.getY() + 305.0f * sy,
                        bounds.getX() + (x + w - 13.0f) * sx, bounds.getY() + 305.0f * sy, 1.0f);
        };

        drawSection ( 16.0f, 333.0f, "LOW FREQUENCY",  lowCol);
        drawSection (359.0f, 242.0f, "LINE AMP",       sumCol);
        drawSection (611.0f, 333.0f, "HIGH FREQUENCY", hiCol);

        // Miniature shelf curve icons on Low Frequency & High Frequency headers
        auto drawShelfGlyph = [&] (float gx, juce::Colour col, bool highShelf)
        {
            const float x0 = bounds.getX() + gx * sx;
            const float yMid = bounds.getY() + 287.0f * sy;
            g.setColour (strokeLine());
            g.drawLine (x0, yMid, x0 + 37.0f * sx, yMid, 1.0f);

            juce::Path p;
            const float yTop = bounds.getY() + 282.0f * sy;
            const float yBot = bounds.getY() + 292.0f * sy;
            if (! highShelf)
            {
                p.startNewSubPath (x0, yTop);
                p.lineTo (x0 + 9.0f * sx, yTop);
                p.cubicTo (x0 + 18.0f * sx, yTop, x0 + 20.0f * sx, yBot, x0 + 29.0f * sx, yBot);
                p.lineTo (x0 + 37.0f * sx, yBot);
            }
            else
            {
                p.startNewSubPath (x0, yBot);
                p.lineTo (x0 + 9.0f * sx, yBot);
                p.cubicTo (x0 + 18.0f * sx, yBot, x0 + 20.0f * sx, yTop, x0 + 29.0f * sx, yTop);
                p.lineTo (x0 + 37.0f * sx, yTop);
            }
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (std::max (1.2f, 1.8f * s),
                                                   juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
        };
        drawShelfGlyph (296.0f, lowCol, false);
        drawShelfGlyph (891.0f, hiCol,  true);

        // Knob labels aligned at baseline y=326
        struct LabelSlot { float cx; const char* text; };
        constexpr LabelSlot labels[8] {
            {  75.0f, "LF Boost" },
            { 182.0f, "LF Freq"  },
            { 290.0f, "LF Atten" },
            { 424.0f, "TP Drive" },
            { 536.0f, "Output"   },
            { 670.0f, "HF Boost" },
            { 777.0f, "HF Freq"  },
            { 885.0f, "HF Atten" }
        };
        g.setColour (colour::text);
        g.setFont (font (std::clamp (13.3f * s, 8.8f, 19.0f), Weight::semibold));
        for (const auto& lb : labels)
            g.drawText (lb.text, rf (lb.cx - 48.0f, 312.0f, 96.0f, 20.0f), juce::Justification::centred, true);
    }
}
