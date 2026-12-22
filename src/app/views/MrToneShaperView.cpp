#include "MrToneShaperView.h"
#include "EffectPresetView.h"

#include "../SetupSettings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr const char* kParamIds[3] { "tone", "body", "outputDb" };
        constexpr float kParamMins[3]      { -10.0f, -10.0f, -18.0f };
        constexpr float kParamMaxs[3]      {  10.0f,  10.0f,  18.0f };
        constexpr float kParamDefaults[3]  {   0.0f,   0.0f,   0.0f };

        constexpr int kCurveSamples = 121;
        constexpr double kBodyProbeHz = 185.0;
        constexpr double kToneProbeHz = 8000.0;

        [[nodiscard]] juce::String utf8Minus()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92");
        }

        [[nodiscard]] juce::String utf8Middot()
        {
            return juce::String::fromUTF8 (" \xC2\xB7 ");
        }

        [[nodiscard]] juce::Colour plotSurface() noexcept
        {
            return colour::canvas.interpolatedWith (colour::meterTrack, 0.42f);
        }

        [[nodiscard]] juce::Colour sectionHairline() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.19f);
        }

        [[nodiscard]] juce::Colour strokeLine() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.27f);
        }

        struct BiquadCoeffs
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0;
            double a0 = 1.0, a1 = 0.0, a2 = 0.0;
        };

        [[nodiscard]] BiquadCoeffs makePeak (double sr, double fc, double q, double gainDb) noexcept
        {
            const double w = 2.0 * std::numbers::pi * std::min (fc, sr * 0.45) / sr;
            const double c = std::cos (w);
            const double alpha = std::sin (w) / (2.0 * q);
            const double A = std::pow (10.0, gainDb / 40.0);
            return { 1.0 + alpha * A, -2.0 * c, 1.0 - alpha * A,
                     1.0 + alpha / A, -2.0 * c, 1.0 - alpha / A };
        }

        [[nodiscard]] BiquadCoeffs makeLowShelf (double sr, double fc, double gainDb) noexcept
        {
            const double w = 2.0 * std::numbers::pi * std::min (fc, sr * 0.45) / sr;
            const double c = std::cos (w);
            const double s = std::sin (w);
            const double A = std::pow (10.0, gainDb / 40.0);
            const double sa = std::sqrt (2.0 * A) * s;
            const double U = A + 1.0;
            const double V = A - 1.0;
            return { A * (U - V * c + sa), 2.0 * A * (V - U * c), A * (U - V * c - sa),
                     U + V * c + sa,      -2.0 * (V + U * c),     U + V * c - sa };
        }

        [[nodiscard]] BiquadCoeffs makeHighShelf (double sr, double fc, double gainDb) noexcept
        {
            const double w = 2.0 * std::numbers::pi * std::min (fc, sr * 0.45) / sr;
            const double c = std::cos (w);
            const double s = std::sin (w);
            const double A = std::pow (10.0, gainDb / 40.0);
            const double sa = std::sqrt (2.0 * A) * s;
            const double U = A + 1.0;
            const double V = A - 1.0;
            return { A * (U + V * c + sa), -2.0 * A * (V + U * c), A * (U + V * c - sa),
                     U - V * c + sa,        2.0 * (V - U * c),     U - V * c - sa };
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

        [[nodiscard]] juce::String formatSignedCompact (double v)
        {
            if (std::abs (v) < 0.005)
                return "0.0";
            const bool isTenth = std::abs (v * 10.0 - std::round (v * 10.0)) < 1.0e-4;
            const juce::String sign = v > 0.0 ? "+" : "-";
            return sign + juce::String (std::abs (v), isTenth ? 1 : 2);
        }

        [[nodiscard]] juce::String formatProbeHz (double hz)
        {
            if (hz >= 1000.0)
            {
                const double khz = hz / 1000.0;
                const bool oneDec = std::abs (khz * 10.0 - std::round (khz * 10.0)) < 0.05;
                return juce::String (khz, oneDec ? 1 : 2) + " kHz";
            }
            return juce::String (juce::roundToInt (hz)) + " Hz";
        }

        [[nodiscard]] juce::String formatProbeDb (double db)
        {
            if (std::abs (db) < 0.005)
                return "0.00 dB";
            return (db > 0.0 ? juce::String ("+") : juce::String ("-"))
                 + juce::String (std::abs (db), 2) + " dB";
        }

        [[nodiscard]] bool parseNumericInput (const juce::String& raw, double& outVal)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            s = s.replace ("db", "").replace ("+", "").trim();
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

        [[nodiscard]] double maxDisplayFreqForRate (double sr) noexcept
        {
            const double safeSr = std::max (8000.0, sr);
            return std::min (20000.0, safeSr * 0.48);
        }

        [[nodiscard]] float freqToNormX (double freqHz, double maxFreqHz) noexcept
        {
            const double clampedMax = std::max (1000.0, maxFreqHz);
            const double clampedF = std::clamp (freqHz, 20.0, clampedMax);
            return static_cast<float> (std::log10 (clampedF / 20.0) / std::log10 (clampedMax / 20.0));
        }

        [[nodiscard]] double normXToFreq (double normX, double maxFreqHz) noexcept
        {
            const double clampedMax = std::max (1000.0, maxFreqHz);
            const double u = std::clamp (normX, 0.0, 1.0);
            return 20.0 * std::pow (clampedMax / 20.0, u);
        }

        void drawWaveSineIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeWidth)
        {
            // Tabler wave-sine outline on a 24x24 grid
            juce::Path p;
            p.startNewSubPath (21.0f, 12.0f);
            p.lineTo (19.0f, 12.0f);
            p.cubicTo (18.106f, 12.0f, 17.338f, 11.143f, 17.239f, 10.0f);
            p.cubicTo (16.943f, 6.55f, 16.49f, 4.0f, 14.49f, 4.0f);
            p.cubicTo (12.49f, 4.0f, 11.99f, 7.582f, 11.99f, 12.0f);
            p.cubicTo (11.99f, 16.418f, 11.49f, 20.0f, 9.49f, 20.0f);
            p.cubicTo (7.49f, 20.0f, 7.038f, 17.453f, 6.741f, 14.0f);
            p.cubicTo (6.641f, 12.853f, 5.874f, 12.0f, 4.978f, 12.0f);
            p.lineTo (3.0f, 12.0f);

            const float sx = box.getWidth() / 24.0f;
            const float sy = box.getHeight() / 24.0f;
            const float sc = std::min (sx, sy);
            const float ox = box.getCentreX() - 12.0f * sc;
            const float oy = box.getCentreY() - 12.0f * sc;
            p.applyTransform (juce::AffineTransform::scale (sc).translated (ox, oy));

            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (std::max (1.1f, strokeWidth * sc),
                                                   juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
        }
    }

    // =========================================================================
    // Static Pure DSP Settled Frequency Response & Formatting
    // =========================================================================
    MrToneShaperView::ToneResponse MrToneShaperView::evaluateResponse (double freqHz,
                                                                       double sampleRate,
                                                                       float tone,
                                                                       float body,
                                                                       float outputDb) noexcept
    {
        const double sr = std::max (8000.0, sampleRate);
        const double f = std::clamp (freqHz, 1.0, sr * 0.499);
        const float clampedTone = std::clamp (tone, -10.0f, 10.0f);
        const float clampedBody = std::clamp (body, -10.0f, 10.0f);
        const float clampedOut  = std::clamp (outputDb, -18.0f, 18.0f);

        const double w = 2.0 * std::numbers::pi * f / sr;
        const double cosW = std::cos (w);
        const double sinW = std::sin (w);

        double shapeDb = 0.0;

        // Exact match to src/dsp/src/MrToneShaper.cpp updateFilters() + process() neutral tolerances
        if (std::fabs (clampedTone) > 1.0e-5f)
        {
            const double toneDb = static_cast<double> (clampedTone) * 1.2;
            const double toneHz = clampedTone >= 0.0f ? 2400.0 : 1500.0;
            shapeDb += biquadDbAt (makeHighShelf (sr, toneHz, toneDb), cosW, sinW);
        }

        if (std::fabs (clampedBody) > 1.0e-5f)
        {
            const double bodyBellDb  = static_cast<double> (clampedBody) * 0.65;
            const double bodyShelfDb = static_cast<double> (clampedBody) * 0.35;
            const double bodyBellHz  = clampedBody >= 0.0f ? 185.0 : 240.0;
            const double bodyShelfHz = clampedBody >= 0.0f ? 110.0 : 140.0;
            shapeDb += biquadDbAt (makePeak (sr, bodyBellHz, 0.65, bodyBellDb), cosW, sinW);
            shapeDb += biquadDbAt (makeLowShelf (sr, bodyShelfHz, bodyShelfDb), cosW, sinW);
        }

        ToneResponse resp;
        resp.shapeDb = shapeDb;
        resp.totalDb = shapeDb + static_cast<double> (clampedOut);
        return resp;
    }

    juce::String MrToneShaperView::formatParamValue (int paramIndex, double value)
    {
        if (paramIndex == dsp::mrToneShaper::outputIndex)
            return formatSignedCompact (value) + " dB";
        return formatSignedCompact (value);
    }

    // =========================================================================
    // Default Scale Persistence (preserves existing host settings key)
    // =========================================================================
    float MrToneShaperView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrToneShaperDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrToneShaperView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrToneShaperDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrToneShaperView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrToneShaperDefaultScale);
        props.saveIfNeeded();
    }

    // =========================================================================
    // Local v5.1 Bipolar Knob LookAndFeel (zero hardcoded colours)
    // =========================================================================
    struct MrToneShaperView::KnobLookAndFeel final : public juce::LookAndFeel_V4
    {
        explicit KnobLookAndFeel (MrToneShaperView& o) : owner (o) {}

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                               float startAngle, float endAngle, juce::Slider& s) override
        {
            const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
            const float side = std::min (bounds.getWidth(), bounds.getHeight());
            const int paramIdx = static_cast<int> (s.getProperties().getWithDefault ("tsParamIndex", 0));
            const float arcR = side * (46.0f / 122.0f);
            const float sc = arcR / 46.0f;
            const auto centre = bounds.getCentre();
            const float angle = startAngle + pos * (endAngle - startAngle);
            const float midAngle = 0.5f * (startAngle + endAngle);
            const auto activeCol = owner.semanticColourForParam (paramIdx);
            const bool compact = owner.currentScale() < 0.70f;

            const auto& lk = currentLook();
            const juce::Colour dialBase = colour::control.interpolatedWith (colour::text, lk.dark ? 0.035f : -0.02f);
            const juce::Colour shade = colour::canvas.darker (lk.dark ? 0.65f : 0.22f);
            const juce::Colour ringBg = sectionHairline();
            const juce::Colour minorTickCol = strokeLine();
            const juce::Colour majorTickCol = colour::textDim;

            // 1. 21 bipolar radial ticks (-10..+10), major every 5, zero tick highlighted
            for (int k = -10; k <= 10; ++k)
            {
                const bool major = (k % 5 == 0);
                if (compact && ! major)
                    continue;
                const float frac = static_cast<float> (k + 10) / 20.0f;
                const float ta = startAngle + frac * (endAngle - startAngle);
                const float rIn  = arcR + 5.0f * sc;
                const float rOut = arcR + (major ? 11.0f : 7.0f) * sc;
                g.setColour (k == 0 ? activeCol : (major ? majorTickCol : minorTickCol));
                g.drawLine ({ centre.getPointOnCircumference (rIn, ta),
                              centre.getPointOnCircumference (rOut, ta) },
                            std::max (0.75f, (major ? 1.8f : 1.1f) * sc));
            }

            // 2. 270-degree track arc + bipolar active arc from 12 o'clock (0)
            {
                juce::Path track;
                track.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
                g.setColour (ringBg);
                g.strokePath (track, juce::PathStrokeType (std::max (2.0f, 4.2f * sc),
                                                           juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
            }
            if (std::abs (angle - midAngle) > 0.01f)
            {
                juce::Path valArc;
                valArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f,
                                      std::min (midAngle, angle), std::max (midAngle, angle), true);
                g.setColour (activeCol);
                g.strokePath (valArc, juce::PathStrokeType (std::max (2.2f, 4.6f * sc),
                                                            juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));
            }

            // 3. Cast shadow, metallic alloy bevel, radial dome & concentric lathe grooves
            {
                const float shR = 47.0f * sc;
                const auto shC = centre.translated (0.0f, 4.0f * sc);
                juce::ColourGradient shGrad (shade.withAlpha (lk.dark ? 0.90f : 0.28f), shC.x, shC.y,
                                             shade.withAlpha (0.0f), shC.x + shR, shC.y, true);
                g.setGradientFill (shGrad);
                g.fillEllipse (juce::Rectangle<float> (shR * 2.0f, shR * 2.0f).withCentre (shC));
            }
            {
                const float outerR = 42.0f * sc;
                g.setColour (shade);
                g.fillEllipse (juce::Rectangle<float> (outerR * 2.0f, outerR * 2.0f).withCentre (centre));

                const float alloyR = 40.5f * sc;
                juce::ColourGradient alloyGrad (dialBase.interpolatedWith (colour::text, 0.50f), centre.x, centre.y - alloyR,
                                                dialBase.interpolatedWith (colour::text, 0.28f), centre.x, centre.y + alloyR, false);
                alloyGrad.addColour (0.33, dialBase.interpolatedWith (colour::text, 0.16f));
                alloyGrad.addColour (0.67, dialBase.interpolatedWith (shade, 0.72f));
                g.setGradientFill (alloyGrad);
                g.fillEllipse (juce::Rectangle<float> (alloyR * 2.0f, alloyR * 2.0f).withCentre (centre));

                const float midR = 38.5f * sc;
                g.setColour (dialBase);
                g.fillEllipse (juce::Rectangle<float> (midR * 2.0f, midR * 2.0f).withCentre (centre));

                const float faceR = 36.6f * sc;
                juce::ColourGradient faceGrad (dialBase.brighter (lk.dark ? 0.16f : 0.30f),
                                               centre.x - faceR * 0.08f, centre.y - faceR * 0.44f,
                                               dialBase.interpolatedWith (shade, lk.dark ? 0.45f : 0.18f),
                                               centre.x + faceR * 0.65f, centre.y + faceR * 0.72f, true);
                faceGrad.addColour (0.50, dialBase);
                g.setGradientFill (faceGrad);
                g.fillEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre));
                g.setColour (shade.withAlpha (0.90f));
                g.drawEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre), std::max (0.6f, 1.0f * sc));

                if (! compact && side >= 72.0f)
                {
                    g.setColour (dialBase.interpolatedWith (colour::text, 0.14f).withAlpha (0.42f));
                    for (int k = 0; k < 12; ++k)
                    {
                        const float rr = (14.0f + static_cast<float> (k) * 1.6f) * sc;
                        g.drawEllipse (juce::Rectangle<float> (rr * 2.0f, rr * 2.0f).withCentre (centre), 0.35f * sc);
                    }
                }

                g.setColour (dialBase.interpolatedWith (colour::text, 0.15f));
                g.drawEllipse (juce::Rectangle<float> (64.0f * sc, 64.0f * sc).withCentre (centre), std::max (0.5f, 0.85f * sc));
                g.setColour (dialBase.interpolatedWith (colour::text, 0.13f));
                g.drawEllipse (juce::Rectangle<float> (42.0f * sc, 42.0f * sc).withCentre (centre), std::max (0.5f, 0.80f * sc));
            }

            // 4. High-contrast pointer line & colored arc endpoint dot
            {
                const auto p0 = centre.getPointOnCircumference (16.0f * sc, angle);
                const auto p1 = centre.getPointOnCircumference (33.0f * sc, angle);
                g.setColour (shade.withAlpha (0.92f));
                g.drawLine ({ p0, p1 }, std::max (2.2f, 5.3f * sc));
                g.setColour (colour::text);
                g.drawLine ({ p0, p1 }, std::max (1.5f, 3.25f * sc));

                const auto dotPt = centre.getPointOnCircumference (arcR, angle);
                const float dotR = std::max (2.0f, 3.7f * sc);
                g.setColour (activeCol);
                g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt));
                g.setColour (plotSurface());
                g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt), std::max (0.7f, 1.2f * sc));
            }

            // 5. Keyboard focus ring
            if (s.hasKeyboardFocus (false) || owner.focusOverrideForTest == paramIdx)
            {
                const float focusR = arcR + 12.5f * sc;
                g.setColour (colour::accent);
                g.drawEllipse (juce::Rectangle<float> (focusR * 2.0f, focusR * 2.0f).withCentre (centre), std::max (1.4f, 1.9f * sc));
            }
        }

        MrToneShaperView& owner;
    };

    // =========================================================================
    // Shape | Total Segmented Selector (never mutates audio / preset / undo)
    // =========================================================================
    struct MrToneShaperView::ModeSegmented final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ModeSegmented (MrToneShaperView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Response view: Shape or Total");
            setTooltip ("Shape shows the two passive filters alone; Total adds Output trim (display only)");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = std::min (r.getWidth() / 183.0f, r.getHeight() / 29.0f);
            const float rad = std::clamp (7.0f * s, 4.0f, 12.0f);
            const float innerRad = std::clamp (5.0f * s, 3.0f, 9.0f);
            const float pad = std::max (2.0f, 3.0f * s);

            g.setColour (plotSurface());
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : strokeLine());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const float halfW = (r.getWidth() - pad * 2.0f) * 0.5f;
            const auto leftSeg  = juce::Rectangle<float> (r.getX() + pad, r.getY() + pad, halfW, r.getHeight() - pad * 2.0f);
            const auto rightSeg = juce::Rectangle<float> (r.getX() + pad + halfW, r.getY() + pad, halfW, r.getHeight() - pad * 2.0f);

            const bool totalOn = owner.showTotal;
            const auto activeSeg = totalOn ? rightSeg : leftSeg;
            g.setColour (colour::accent);
            g.fillRoundedRectangle (activeSeg, innerRad);

            if (hoverSeg >= 0 && ((hoverSeg == 0 && totalOn) || (hoverSeg == 1 && ! totalOn)))
            {
                g.setColour (colour::accent.withAlpha (0.12f));
                g.fillRoundedRectangle (hoverSeg == 0 ? leftSeg : rightSeg, innerRad);
            }

            const float fontSz = std::clamp ((owner.currentScale() < 0.70f ? 14.5f : 12.6f) * s, 8.2f, 20.0f);
            g.setFont (font (fontSz, Weight::semibold));

            g.setColour (! totalOn ? colour::onAccent : colour::textDim);
            g.drawFittedText ("Shape", leftSeg.toNearestInt(), juce::Justification::centred, 1, 0.75f);

            g.setColour (totalOn ? colour::onAccent : colour::textDim);
            g.drawFittedText ("Total", rightSeg.toNearestInt(), juce::Justification::centred, 1, 0.75f);
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int next = e.x < getWidth() / 2 ? 0 : 1;
            if (hoverSeg != next)
            {
                hoverSeg = next;
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hoverSeg = -1;
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            owner.setResponseMode (e.x >= getWidth() / 2);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey)
            {
                owner.setResponseMode (false);
                return true;
            }
            if (k == juce::KeyPress::rightKey)
            {
                owner.setResponseMode (true);
                return true;
            }
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                owner.setResponseMode (! owner.showTotal);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrToneShaperView& owner;
        int hoverSeg = -1;
    };

    // =========================================================================
    // Front-Panel I / O Switch (synced with header Active / effect.bypassed)
    // =========================================================================
    struct MrToneShaperView::IoSwitchButton final : public juce::Button
    {
        explicit IoSwitchButton (MrToneShaperView& o) : juce::Button ("I / O"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setClickingTogglesState (false);
            setTitle ("I/O switch");
            setTooltip ("I/O switch synchronized with header Active (In = active, Out = bypassed)");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = std::min (r.getWidth() / 119.0f, r.getHeight() / 36.0f);
            const float rad = std::clamp (8.0f * s, 4.0f, 14.0f);
            const bool active = ! owner.bypassed;

            const auto bg = active
                ? colour::panel.interpolatedWith (colour::accent, down ? 0.18f : (highlighted ? 0.14f : 0.09f))
                : (down ? colour::controlDown : (highlighted ? colour::controlHover : colour::raised));
            const auto border = hasKeyboardFocus (false)
                ? colour::accent
                : (active ? colour::accent : strokeLine());

            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (border);
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            // Label on left ("In" / "Out")
            const float padL = std::max (6.0f, 13.0f * s);
            const float pillW = std::clamp (51.0f * s, 26.0f, 96.0f);
            const float pillH = std::clamp (22.0f * s, 12.0f, 42.0f);
            const float padR = std::max (5.0f, 12.0f * s);
            const auto pillRect = juce::Rectangle<float> (r.getRight() - padR - pillW,
                                                          r.getCentreY() - pillH * 0.5f,
                                                          pillW, pillH);

            g.setColour (colour::text);
            g.setFont (font (std::clamp ((owner.currentScale() < 0.70f ? 16.0f : 14.0f) * s, 9.0f, 24.0f), Weight::semibold));
            g.drawFittedText (active ? "In" : "Out",
                              juce::Rectangle<float> (r.getX() + padL, r.getY(),
                                                      std::max (14.0f, pillRect.getX() - r.getX() - padL - 4.0f * s),
                                                      r.getHeight()).toNearestInt(),
                              juce::Justification::centredLeft, 1, 0.75f);

            // Moving-thumb pill track on right
            const float pillRad = pillH * 0.5f;
            g.setColour (active ? colour::accent : plotSurface());
            g.fillRoundedRectangle (pillRect, pillRad);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (pillRect.reduced (0.5f), pillRad, 1.0f);

            const float thumbR = std::max (3.5f, 7.8f * s);
            const float thumbCx = active ? (pillRect.getRight() - pillRad) : (pillRect.getX() + pillRad);
            g.setColour (active ? colour::onAccent : colour::textDim);
            g.fillEllipse (thumbCx - thumbR, pillRect.getCentreY() - thumbR, thumbR * 2.0f, thumbR * 2.0f);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                triggerClick();
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrToneShaperView& owner;
    };

    // =========================================================================
    // Vertical Output Fader (-18..+18 dB, unity at logical y = 264)
    // =========================================================================
    struct MrToneShaperView::OutputFader final : public juce::Component, public juce::SettableTooltipClient
    {
        static constexpr float kOriginX = 845.0f;
        static constexpr float kOriginY = 116.0f;
        static constexpr float kLogicalW = 99.0f;
        static constexpr float kLogicalH = 296.0f;

        explicit OutputFader (MrToneShaperView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Output fader");
            setTooltip ("Clean linear output trim (-18.0 to +18.0 dB; 0.0 dB = unity). Drag vertically, Shift for fine, double-click to reset.");
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        }

        void setValue (float db) noexcept
        {
            const float clamped = std::clamp (db, -18.0f, 18.0f);
            if (std::abs (valueDb - clamped) > 1.0e-5f)
            {
                valueDb = clamped;
                repaint();
            }
        }

        [[nodiscard]] float getValue() const noexcept { return valueDb; }
        [[nodiscard]] bool isDragging() const noexcept { return dragging; }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float sx = r.getWidth() / kLogicalW;
            const float sy = r.getHeight() / kLogicalH;
            const float s = std::min (sx, sy);

            auto lx = [sx] (float x) { return (x - kOriginX) * sx; };
            auto ly = [sy] (float y) { return (y - kOriginY) * sy; };
            auto lr = [&] (float x, float y, float w, float h) -> juce::Rectangle<float>
            {
                return { lx (x), ly (y), w * sx, h * sy };
            };

            const auto& lk = currentLook();
            const auto plotCol = plotSurface();
            const auto hairCol = sectionHairline();
            const auto strkCol = strokeLine();
            const auto fc = owner.outputColour();
            const auto shade = colour::canvas.darker (lk.dark ? 0.65f : 0.22f);
            const auto dialCol = colour::control.interpolatedWith (colour::text, lk.dark ? 0.035f : -0.02f);
            const bool compact = owner.currentScale() < 0.70f;

            // Focus ring
            if (hasKeyboardFocus (false) || owner.focusOverrideForTest == dsp::mrToneShaper::outputIndex)
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (1.0f), std::clamp (6.0f * s, 3.0f, 10.0f), 1.6f);
            }

            // Track slot (871, 127, 11 x 274)
            const auto slot = lr (871.0f, 127.0f, 11.0f, 274.0f);
            g.setColour (plotCol);
            g.fillRoundedRectangle (slot, 5.5f * s);
            g.setColour (hairCol);
            g.drawRoundedRectangle (slot.reduced (0.4f), 5.5f * s, 1.0f);

            // Track centerline (876.5, 133.5..394.5)
            const float cx = lx (876.5f);
            const float yTop = ly (133.5f);
            const float yBot = ly (394.5f);
            const float yUnity = ly (264.0f);
            const float fyLogical = 264.0f - valueDb * 7.25f;
            const float fy = ly (fyLogical);

            g.setColour (plotCol.interpolatedWith (colour::text, 0.21f));
            g.drawLine (cx, yTop, cx, yBot, std::max (1.0f, 1.5f * s));

            // Bipolar accent bar from unity to fader cap
            if (std::abs (fyLogical - 264.0f) > 0.25f)
            {
                g.setColour (fc);
                g.drawLine (cx, yUnity, cx, fy, std::max (1.8f, 3.1f * s));
            }

            // Scale ticks (-18..+18 step 1.5, major every 6 dB)
            const float fontSz = std::clamp ((compact ? 13.5f : 11.6f) * s, 7.6f, 18.0f);
            for (int step = -12; step <= 12; ++step)
            {
                const float db = static_cast<float> (step) * 1.5f;
                const bool major = (step % 4 == 0);
                if (compact && ! major)
                    continue;
                const float yy = ly (264.0f - db * 7.25f);
                g.setColour (major ? colour::textDim : strkCol);
                g.drawLine (lx (889.0f), yy, lx (major ? 901.0f : 895.0f), yy,
                            std::max (0.7f, (major ? 1.55f : 0.95f) * s));
                if (major)
                {
                    const int dbInt = juce::roundToInt (db);
                    const juce::String lbl = dbInt > 0 ? ("+" + juce::String (dbInt)) : juce::String (dbInt);
                    g.setColour (dbInt == 0 ? colour::text : colour::textDim);
                    g.setFont (dbInt == 0 ? monoFont (fontSz).boldened() : monoFont (fontSz));
                    g.drawText (lbl,
                                juce::Rectangle<float> (lx (902.0f), yy - 8.0f * sy, 36.0f * sx, 16.0f * sy),
                                juce::Justification::centredRight, false);
                }
            }

            // Metallic fader cap centered at (876, fyLogical)
            const float capRad = std::clamp (5.0f * s, 2.5f, 8.0f);
            const auto shadowRect = lr (854.0f, fyLogical - 11.0f, 44.0f, 27.0f);
            g.setColour (shade.withAlpha (lk.dark ? 0.92f : 0.30f));
            g.fillRoundedRectangle (shadowRect, capRad);

            const auto railRect = lr (854.0f, fyLogical - 13.0f, 44.0f, 26.0f);
            juce::ColourGradient railGrad (colour::text.interpolatedWith (shade, 0.38f), railRect.getX(), railRect.getY(),
                                           colour::text.interpolatedWith (shade, 0.18f), railRect.getX(), railRect.getBottom(), false);
            railGrad.addColour (0.33, colour::text.interpolatedWith (shade, 0.11f));
            railGrad.addColour (0.67, shade);
            g.setGradientFill (railGrad);
            g.fillRoundedRectangle (railRect, capRad);
            g.setColour (hovered || dragging ? colour::accent : strkCol);
            g.drawRoundedRectangle (railRect.reduced (0.4f), capRad, (hovered || dragging) ? 1.2f : 1.0f);

            const auto innerCap = lr (856.0f, fyLogical - 11.0f, 40.0f, 22.0f);
            g.setColour (dialCol);
            g.fillRoundedRectangle (innerCap, std::clamp (4.0f * s, 2.0f, 7.0f));

            g.setColour (hairCol);
            g.drawLine (lx (860.0f), ly (fyLogical - 6.0f), lx (892.0f), ly (fyLogical - 6.0f), std::max (0.8f, 1.2f * s));
            g.drawLine (lx (860.0f), ly (fyLogical + 6.0f), lx (892.0f), ly (fyLogical + 6.0f), std::max (0.8f, 1.2f * s));

            g.setColour (fc);
            g.drawLine (lx (858.0f), fy, lx (894.0f), fy, std::max (1.8f, 3.2f * s));
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                if (owner.chrome != nullptr)
                    owner.chrome->showZoomMenu (e.getScreenPosition());
                return;
            }
            grabKeyboardFocus();
            dragging = true;
            dragMoved = false;
            dragStartY = static_cast<float> (e.y);
            dragStartDb = valueDb;
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float deltaPx = dragStartY - static_cast<float> (e.y);
            if (! dragMoved && std::abs (deltaPx) < 2.0f)
                return;
            if (! dragMoved)
            {
                dragMoved = true;
                owner.studio.checkpoint();
                owner.studio.automationGesture (model::AutomationTarget::effectParam,
                                                owner.channel(), owner.effectId, "outputDb", true);
            }
            const float sy = static_cast<float> (std::max (1, getHeight())) / kLogicalH;
            const float fineDiv = e.mods.isShiftDown() ? 8.0f : 1.0f;
            const float deltaDb = (deltaPx / sy) / (7.25f * fineDiv);
            const float next = std::clamp (std::round ((dragStartDb + deltaDb) * 100.0f) / 100.0f, -18.0f, 18.0f);
            valueDb = next;
            owner.edit ([next] (model::Effect& fx) { fx.params["outputDb"] = next; }, false);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            finishDrag (false);
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            finishDrag (false);
            owner.setParamWithGesture (dsp::mrToneShaper::outputIndex, 0.0f);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::abs (wheel.deltaY) < 1.0e-4f)
                return;
            const int dir = wheel.deltaY > 0.0f ? 1 : -1;
            owner.stepParamByKey (dsp::mrToneShaper::outputIndex, dir, e.mods.isShiftDown());
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (dragging && k == juce::KeyPress::escapeKey)
            {
                finishDrag (true);
                return true;
            }
            const bool fine = k.getModifiers().isShiftDown();
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                owner.stepParamByKey (dsp::mrToneShaper::outputIndex, +1, fine);
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.stepParamByKey (dsp::mrToneShaper::outputIndex, -1, fine);
                return true;
            }
            if (k == juce::KeyPress::pageUpKey)
            {
                owner.stepParamByKey (dsp::mrToneShaper::outputIndex, +10, fine);
                return true;
            }
            if (k == juce::KeyPress::pageDownKey)
            {
                owner.stepParamByKey (dsp::mrToneShaper::outputIndex, -10, fine);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.setParamWithGesture (dsp::mrToneShaper::outputIndex, -18.0f);
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                owner.setParamWithGesture (dsp::mrToneShaper::outputIndex, 18.0f);
                return true;
            }
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.setParamWithGesture (dsp::mrToneShaper::outputIndex, 0.0f);
                return true;
            }
            return false;
        }

        void finishDrag (bool cancel)
        {
            if (! dragging)
                return;
            const bool hadGesture = dragMoved;
            const float restoreDb = dragStartDb;
            dragging = false;
            dragMoved = false;
            if (hadGesture)
            {
                if (cancel)
                {
                    valueDb = restoreDb;
                    owner.edit ([restoreDb] (model::Effect& fx) { fx.params["outputDb"] = restoreDb; }, false);
                }
                owner.studio.automationGesture (model::AutomationTarget::effectParam,
                                                owner.channel(), owner.effectId, "outputDb", false);
            }
            repaint();
        }

        MrToneShaperView& owner;
        float valueDb = 0.0f;
        bool hovered = false;
        bool dragging = false;
        bool dragMoved = false;
        float dragStartY = 0.0f;
        float dragStartDb = 0.0f;
    };

    // =========================================================================
    // Click-to-Type Value Readout (Body, Tone, Output)
    // =========================================================================
    struct MrToneShaperView::ValueReadout final : public juce::Component, public juce::SettableTooltipClient
    {
        ValueReadout (MrToneShaperView& o, int idx) : owner (o), paramIndex (idx)
        {
            const auto& sp = dsp::mrToneShaper::specs()[static_cast<size_t> (idx)];
            setWantsKeyboardFocus (true);
            setTitle (juce::String (sp.name) + " value");
            setTooltip (juce::String (sp.name) + " - click or press Enter to type a value (Escape cancels)");
            setMouseCursor (juce::MouseCursor::IBeamCursor);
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
            const bool isOut = (paramIndex == dsp::mrToneShaper::outputIndex);
            const float s = std::min (r.getWidth() / (isOut ? 89.0f : 136.0f), r.getHeight() / (isOut ? 28.0f : 29.0f));
            const float rad = std::clamp ((isOut ? 5.0f : 6.0f) * s, 3.0f, 10.0f);

            g.setColour (plotSurface());
            g.fillRoundedRectangle (r, rad);
            const bool focused = hasKeyboardFocus (true) || (inlineEditor != nullptr && inlineEditor->isVisible());
            g.setColour (focused ? colour::accent : (hovered ? strokeLine() : sectionHairline()));
            g.drawRoundedRectangle (r.reduced (0.5f), rad, focused ? 1.6f : 1.0f);

            if (inlineEditor != nullptr && inlineEditor->isVisible())
                return;

            const auto baseCol = owner.semanticColourForParam (paramIndex);
            const auto ink = owner.bypassed ? colour::text : owner.readableAccent (baseCol);
            const bool compact = owner.currentScale() < 0.70f;
            const float baseFont = isOut ? (compact ? 14.0f : 13.2f) : (compact ? 18.0f : 16.5f);

            g.setColour (ink);
            g.setFont (monoFont (std::clamp (baseFont * s, 8.5f, 26.0f)).boldened());
            g.drawFittedText (text, getLocalBounds().reduced (std::max (2, juce::roundToInt (4.0f * s)), 0),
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
            const bool fine = k.getModifiers().isShiftDown();
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                owner.stepParamByKey (paramIndex, +1, fine);
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.stepParamByKey (paramIndex, -1, fine);
                return true;
            }
            return false;
        }

        void activateEditor()
        {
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

            const bool isOut = (paramIndex == dsp::mrToneShaper::outputIndex);
            const float s = std::min (static_cast<float> (getWidth()) / (isOut ? 89.0f : 136.0f),
                                      static_cast<float> (getHeight()) / (isOut ? 28.0f : 29.0f));
            inlineEditor->setFont (monoFont (std::clamp ((isOut ? 13.0f : 15.0f) * s, 8.5f, 22.0f)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, plotSurface());
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
            inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
            inlineEditor->setBounds (getLocalBounds().reduced (2, 1));
            inlineEditor->setText (formatSignedCompact (owner.currentParamValue (paramIndex)), false);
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

        MrToneShaperView& owner;
        int paramIndex = 0;
        bool hovered = false;
        juce::String text;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // =========================================================================
    // Settled Biquad Frequency Response Plot with Fixed-Probe Handles & Hover
    // =========================================================================
    struct MrToneShaperView::ResponsePlot final : public juce::Component, public juce::SettableTooltipClient
    {
        static constexpr float kOriginX = 23.0f;
        static constexpr float kOriginY = 122.0f;
        static constexpr float kLogicalW = 797.0f;
        static constexpr float kLogicalH = 178.0f;

        explicit ResponsePlot (MrToneShaperView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Frequency response plot");
            setDescription ("Settled magnitude response from 20 Hz to 20 kHz. Drag the round Body marker at 185 Hz or square Tone marker at 8 kHz vertically.");
            setTooltip ("Hover to inspect frequency and dB; drag the round Body marker (185 Hz) or square Tone marker (8 kHz) vertically; double-click to reset.");
        }

        void invalidateCache()
        {
            cacheValid = false;
            pathsValid = false;
            repaint();
        }

        void resized() override
        {
            pathsValid = false;
        }

        void ensureCache()
        {
            const float t = owner.currentParamValue (dsp::mrToneShaper::toneIndex);
            const float b = owner.currentParamValue (dsp::mrToneShaper::bodyIndex);
            const float o = owner.currentParamValue (dsp::mrToneShaper::outputIndex);
            const double sr = owner.activeSampleRate();
            const bool tot = owner.showTotal;

            if (cacheValid
                && std::abs (t - cachedTone) < 1.0e-5f
                && std::abs (b - cachedBody) < 1.0e-5f
                && std::abs (o - cachedOut) < 1.0e-5f
                && std::abs (sr - cachedSr) < 0.5
                && tot == cachedTotal)
                return;

            cachedTone = t;
            cachedBody = b;
            cachedOut  = o;
            cachedSr   = sr;
            cachedTotal = tot;
            cachedMaxFreq = maxDisplayFreqForRate (sr);

            double peak = 0.0;
            for (int j = 0; j < kCurveSamples; ++j)
            {
                const double norm = static_cast<double> (j) / static_cast<double> (kCurveSamples - 1);
                const double f = normXToFreq (norm, cachedMaxFreq);
                const auto resp = evaluateResponse (f, sr, t, b, o);
                const double db = tot ? resp.totalDb : resp.shapeDb;
                cachedDb[static_cast<size_t> (j)] = db;
                peak = std::max (peak, std::abs (db));
            }

            cachedRangeDb = peak > 24.0001 ? 36.0
                          : peak > 18.0001 ? 24.0
                          : peak > 12.0001 ? 18.0
                                           : 12.0;

            const double bodyF = std::min (kBodyProbeHz, cachedMaxFreq * 0.95);
            const double toneF = std::min (kToneProbeHz, cachedMaxFreq * 0.95);
            const auto rBody = evaluateResponse (bodyF, sr, t, b, o);
            const auto rTone = evaluateResponse (toneF, sr, t, b, o);
            cachedBodyDb = tot ? rBody.totalDb : rBody.shapeDb;
            cachedToneDb = tot ? rTone.totalDb : rTone.shapeDb;
            cacheValid = true;
            pathsValid = false;
        }

        void ensurePaths (const juce::Rectangle<float>& d, float s)
        {
            if (pathsValid && d == cachedPathBounds && std::abs (s - cachedPathScale) < 1.0e-4f)
                return;

            cachedPathBounds = d;
            cachedPathScale = s;
            const float X = d.getX();
            const float W = d.getWidth();
            const float midY = d.getCentreY();

            cachedLinePath.clear();
            cachedFillPath.clear();
            cachedDashedPath.clear();
            cachedGlowOuterPath.clear();
            cachedGlowInnerPath.clear();
            cachedCorePath.clear();

            float minY = 1.0e9f, maxY = -1.0e9f;
            for (int j = 0; j < kCurveSamples; ++j)
            {
                const float py = yForDb (cachedDb[static_cast<size_t> (j)]);
                minY = std::min (minY, py);
                maxY = std::max (maxY, py);
            }

            cachedIsFlat = (maxY - minY) < 0.15f;
            cachedFlatY = 0.5f * (minY + maxY);

            if (cachedIsFlat)
            {
                cachedLinePath.startNewSubPath (X, cachedFlatY);
                cachedLinePath.lineTo (d.getRight(), cachedFlatY);

                if (std::abs (cachedFlatY - midY) > 0.25f)
                {
                    cachedFillPath.addRectangle (X, std::min (midY, cachedFlatY),
                                                 W, std::abs (cachedFlatY - midY));
                }
            }
            else
            {
                cachedFillPath.startNewSubPath (X, midY);
                for (int j = 0; j < kCurveSamples; ++j)
                {
                    const float frac = static_cast<float> (j) / static_cast<float> (kCurveSamples - 1);
                    const float px = X + frac * W;
                    const float py = yForDb (cachedDb[static_cast<size_t> (j)]);
                    if (j == 0)
                        cachedLinePath.startNewSubPath (px, py);
                    else
                        cachedLinePath.lineTo (px, py);
                    cachedFillPath.lineTo (px, py);
                }
                cachedFillPath.lineTo (d.getRight(), midY);
                cachedFillPath.closeSubPath();

                juce::PathStrokeType (std::max (4.5f, 10.0f * s), juce::PathStrokeType::beveled, juce::PathStrokeType::rounded)
                    .createStrokedPath (cachedGlowOuterPath, cachedLinePath);
                juce::PathStrokeType (std::max (2.8f, 5.6f * s), juce::PathStrokeType::beveled, juce::PathStrokeType::rounded)
                    .createStrokedPath (cachedGlowInnerPath, cachedLinePath);
                juce::PathStrokeType (std::max (1.6f, 2.65f * s), juce::PathStrokeType::beveled, juce::PathStrokeType::rounded)
                    .createStrokedPath (cachedCorePath, cachedLinePath);
            }

            const float dash[2] { std::max (3.0f, 5.0f * s), std::max (3.0f, 5.0f * s) };
            juce::PathStrokeType (std::max (1.0f, 1.5f * s),
                                  juce::PathStrokeType::beveled,
                                  juce::PathStrokeType::rounded)
                .createDashedStroke (cachedDashedPath, cachedLinePath, dash, 2);
            pathsValid = true;
        }

        [[nodiscard]] juce::Rectangle<float> dataBounds() const noexcept
        {
            const auto r = getLocalBounds().toFloat();
            const float sx = r.getWidth() / kLogicalW;
            const float sy = r.getHeight() / kLogicalH;
            // Reference data bounds x66..805 (relative 43..782, w=739) and y135..271 (relative 13..149, h=136)
            return { 43.0f * sx, 13.0f * sy, 739.0f * sx, 136.0f * sy };
        }

        [[nodiscard]] float yForDb (double db) const noexcept
        {
            const auto d = dataBounds();
            const float midY = d.getCentreY();
            const float halfH = d.getHeight() * 0.5f;
            return static_cast<float> (midY - (db / cachedRangeDb) * halfH);
        }

        [[nodiscard]] juce::Point<float> bodyHandlePos() noexcept
        {
            ensureCache();
            const auto d = dataBounds();
            const double f = std::min (kBodyProbeHz, cachedMaxFreq * 0.95);
            return { d.getX() + freqToNormX (f, cachedMaxFreq) * d.getWidth(), yForDb (cachedBodyDb) };
        }

        [[nodiscard]] juce::Point<float> toneHandlePos() noexcept
        {
            ensureCache();
            const auto d = dataBounds();
            const double f = std::min (kToneProbeHz, cachedMaxFreq * 0.95);
            return { d.getX() + freqToNormX (f, cachedMaxFreq) * d.getWidth(), yForDb (cachedToneDb) };
        }

        void paint (juce::Graphics& g) override
        {
            ensureCache();

            const auto r = getLocalBounds().toFloat();
            const float sx = r.getWidth() / kLogicalW;
            const float sy = r.getHeight() / kLogicalH;
            const float s = std::min (sx, sy);
            const float rad = std::clamp (7.0f * s, 4.0f, 12.0f);
            const bool compact = owner.currentScale() < 0.70f;

            const auto plotBg = plotSurface();
            const auto gridMajor = plotBg.interpolatedWith (colour::text, 0.145f);
            const auto gridMinor = plotBg.interpolatedWith (colour::text, 0.049f);
            const auto hMajor    = plotBg.interpolatedWith (colour::text, 0.180f);
            const auto hMinor    = plotBg.interpolatedWith (colour::text, 0.070f);
            const auto zeroCol   = plotBg.interpolatedWith (colour::text, 0.400f);

            const auto bodyCol = owner.bodyColour();
            const auto toneCol = owner.toneColour();

            g.setColour (plotBg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : sectionHairline());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const auto d = dataBounds();
            const float X = d.getX();
            const float Y = d.getY();
            const float W = d.getWidth();
            const float midY = d.getCentreY();
            const float botY = d.getBottom();

            // 1. Vertical log-frequency grid lines & bottom labels (20 Hz .. maxFreq)
            static constexpr double kGridFreqs[] {
                20, 30, 40, 50, 60, 70, 80, 90, 100, 150, 200, 300, 400, 500,
                600, 700, 800, 900, 1000, 1500, 2000, 3000, 4000, 5000,
                6000, 7000, 8000, 9000, 10000, 15000, 20000
            };
            const float freqFontSz = std::clamp ((compact ? 13.5f : 11.2f) * s, 7.6f, 17.5f);
            g.setFont (font (freqFontSz, Weight::medium));

            for (const double f : kGridFreqs)
            {
                if (f > cachedMaxFreq + 1.0)
                    continue;
                const bool major = (f == 20 || f == 50 || f == 100 || f == 200 || f == 500
                                    || f == 1000 || f == 2000 || f == 5000 || f == 10000 || f == 20000);
                const float gx = X + freqToNormX (f, cachedMaxFreq) * W;
                g.setColour (major ? gridMajor : gridMinor);
                g.drawLine (gx, Y, gx, botY, std::max (0.65f, 0.9f * s));

                if (major)
                {
                    const juce::String lbl = f >= 1000.0
                        ? (juce::String (juce::roundToInt (f / 1000.0)) + "k")
                        : juce::String (juce::roundToInt (f));
                    const bool isLeftEdge = (f == 20.0);
                    const bool isRightEdge = (std::abs (f - cachedMaxFreq) < 50.0);
                    const auto just = isLeftEdge ? juce::Justification::centredLeft
                                    : isRightEdge ? juce::Justification::centredRight
                                                  : juce::Justification::centred;
                    const float lblW = 36.0f * sx;
                    const float lx = isLeftEdge ? gx : (isRightEdge ? (gx - lblW) : (gx - lblW * 0.5f));
                    g.setColour (colour::textDim);
                    g.drawText (lbl, juce::Rectangle<float> (lx, botY + 7.0f * sy, lblW, 18.0f * sy), just, false);
                }
            }

            // 2. Horizontal dB grid lines & left axis labels
            const float dbFontSz = std::clamp ((compact ? 13.5f : 11.5f) * s, 7.6f, 17.5f);
            g.setFont (monoFont (dbFontSz));
            for (int n = -4; n <= 4; ++n)
            {
                const double db = static_cast<double> (n) * cachedRangeDb * 0.25;
                const float gy = yForDb (db);
                g.setColour (n == 0 ? zeroCol : ((n % 2 == 0) ? hMajor : hMinor));
                g.drawLine (X, gy, d.getRight(), gy, std::max (0.65f, (n == 0 ? 1.2f : 0.85f) * s));

                if (n % 2 == 0)
                {
                    const int dbInt = juce::roundToInt (db);
                    const juce::String lbl = dbInt > 0 ? ("+" + juce::String (dbInt)) : juce::String (dbInt);
                    g.setColour (colour::textDim);
                    g.drawText (lbl, juce::Rectangle<float> (2.0f * sx, gy - 8.0f * sy, X - 11.0f * sx, 16.0f * sy),
                                juce::Justification::centredRight, false);
                }
            }
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp ((compact ? 12.5f : 10.5f) * s, 7.4f, 16.0f), Weight::semibold));
            g.drawText ("dB", juce::Rectangle<float> (2.0f * sx, botY + 7.0f * sy, X - 11.0f * sx, 18.0f * sy),
                        juce::Justification::centredRight, false);

            // Live output spectrum on the same frequency axis, behind the curve (ADR-0208)
            owner.spectrum.paint (g, d, [&] (double hz) { return X + freqToNormX (hz, cachedMaxFreq) * W; },
                                  colour::textDim, std::max (0.8f, 1.0f * s));

            // 3. Cached response curve path (fast flat path & cached beveled strokes, clipped cleanly)
            ensurePaths (d, s);

            {
                juce::Graphics::ScopedSaveState clip (g);
                g.reduceClipRegion (d.expanded (2.0f, 12.0f * sy).toNearestInt());

                if (! owner.bypassed)
                {
                    // Vertical subtle gradient fill between curve and 0 dB axis
                    if (! cachedFillPath.isEmpty())
                    {
                        juce::ColourGradient fillGrad (bodyCol.withAlpha (0.21f), X, Y,
                                                       toneCol.withAlpha (0.19f), X, botY, false);
                        fillGrad.addColour (0.50, bodyCol.withAlpha (0.035f));
                        g.setGradientFill (fillGrad);
                        g.fillPath (cachedFillPath);
                    }

                    // Horizontal cyan-to-violet gradient matching HTML SVG (0..30% cyan, 70..100% violet)
                    auto makeResponseGrad = [&] (float alpha)
                    {
                        juce::ColourGradient gr (bodyCol.withAlpha (alpha), X, midY,
                                                 toneCol.withAlpha (alpha), d.getRight(), midY, false);
                        gr.addColour (0.30, bodyCol.withAlpha (alpha));
                        gr.addColour (0.70, toneCol.withAlpha (alpha));
                        return gr;
                    };

                    if (cachedIsFlat)
                    {
                        // Fast zero-tessellation flat stroke (remains vivid even at exact 0 dB neutral)
                        const float glowOuterH = std::max (4.5f, 10.0f * s);
                        const float glowInnerH = std::max (2.8f, 5.6f * s);
                        const float coreH      = std::max (1.6f, 2.65f * s);
                        g.setGradientFill (makeResponseGrad (0.08f));
                        g.fillRoundedRectangle (X, cachedFlatY - glowOuterH * 0.5f, W, glowOuterH, glowOuterH * 0.5f);
                        g.setGradientFill (makeResponseGrad (0.15f));
                        g.fillRoundedRectangle (X, cachedFlatY - glowInnerH * 0.5f, W, glowInnerH, glowInnerH * 0.5f);
                        g.setGradientFill (makeResponseGrad (1.0f));
                        g.fillRoundedRectangle (X, cachedFlatY - coreH * 0.5f, W, coreH, coreH * 0.5f);
                    }
                    else
                    {
                        g.setGradientFill (makeResponseGrad (0.08f));
                        g.fillPath (cachedGlowOuterPath);
                        g.setGradientFill (makeResponseGrad (0.15f));
                        g.fillPath (cachedGlowInnerPath);
                        g.setGradientFill (makeResponseGrad (1.0f));
                        g.fillPath (cachedCorePath);
                    }
                }
                else
                {
                    // Bypassed: stored response dashed behind solid dry 0 dB line
                    g.setColour (colour::textDim.withAlpha (0.78f));
                    g.fillPath (cachedDashedPath);

                    g.setColour (colour::text);
                    g.drawLine (X, midY, d.getRight(), midY, std::max (1.4f, 2.0f * s));
                }
            }

            // 4. Fixed-probe handles: round Body circle @ 185 Hz, square Tone marker @ 8 kHz
            auto drawBodyMarker = [&] (juce::Point<float> p, bool focusedOrHover)
            {
                const float haloR = (focusedOrHover ? 14.0f : 12.0f) * s;
                const float rOuter = 6.2f * s;
                const float rInner = 2.0f * s;
                g.setColour (bodyCol.withAlpha (focusedOrHover ? 0.24f : 0.14f));
                g.fillEllipse (p.x - haloR, p.y - haloR, haloR * 2.0f, haloR * 2.0f);
                g.setColour (plotBg);
                g.fillEllipse (p.x - rOuter, p.y - rOuter, rOuter * 2.0f, rOuter * 2.0f);
                g.setColour (bodyCol);
                g.drawEllipse (p.x - rOuter, p.y - rOuter, rOuter * 2.0f, rOuter * 2.0f, std::max (1.5f, 2.4f * s));
                g.fillEllipse (p.x - rInner, p.y - rInner, rInner * 2.0f, rInner * 2.0f);
            };

            auto drawToneMarker = [&] (juce::Point<float> p, bool focusedOrHover)
            {
                const float haloR = (focusedOrHover ? 14.0f : 12.0f) * s;
                const float sz = 11.4f * s;
                const float rInner = 2.0f * s;
                const auto sq = juce::Rectangle<float> (sz, sz).withCentre (p);
                g.setColour (toneCol.withAlpha (focusedOrHover ? 0.24f : 0.14f));
                g.fillEllipse (p.x - haloR, p.y - haloR, haloR * 2.0f, haloR * 2.0f);
                g.setColour (plotBg);
                g.fillRoundedRectangle (sq, std::clamp (2.8f * s, 1.5f, 5.0f));
                g.setColour (toneCol);
                g.drawRoundedRectangle (sq, std::clamp (2.8f * s, 1.5f, 5.0f), std::max (1.5f, 2.3f * s));
                g.fillEllipse (p.x - rInner, p.y - rInner, rInner * 2.0f, rInner * 2.0f);
            };

            const bool bodyHot = (hoveredHandle == dsp::mrToneShaper::bodyIndex)
                              || (owner.handleDragParam == dsp::mrToneShaper::bodyIndex)
                              || (hasKeyboardFocus (false) && keyboardHandleParam == dsp::mrToneShaper::bodyIndex);
            const bool toneHot = (hoveredHandle == dsp::mrToneShaper::toneIndex)
                              || (owner.handleDragParam == dsp::mrToneShaper::toneIndex)
                              || (hasKeyboardFocus (false) && keyboardHandleParam == dsp::mrToneShaper::toneIndex);

            drawBodyMarker (bodyHandlePos(), bodyHot);
            drawToneMarker (toneHandlePos(), toneHot);

            // 5. Hover cursor probe (vertical dashed hairline + dot on live/dry curve)
            if (probeHz.has_value() && owner.handleDragParam < 0)
            {
                const double f = std::clamp (*probeHz, 20.0, cachedMaxFreq);
                const float px = X + freqToNormX (f, cachedMaxFreq) * W;
                const double db = owner.bypassed
                    ? 0.0
                    : (owner.showTotal
                        ? evaluateResponse (f, cachedSr, cachedTone, cachedBody, cachedOut).totalDb
                        : evaluateResponse (f, cachedSr, cachedTone, cachedBody, cachedOut).shapeDb);
                const float py = yForDb (db);

                const float dash[2] { std::max (2.0f, 3.0f * s), std::max (2.0f, 3.0f * s) };
                juce::Path vLine, vDashed;
                vLine.startNewSubPath (px, Y);
                vLine.lineTo (px, botY);
                juce::PathStrokeType (std::max (0.8f, 1.0f * s)).createDashedStroke (vDashed, vLine, dash, 2);
                g.setColour (colour::text.withAlpha (0.85f));
                g.fillPath (vDashed);

                const float tipR = std::max (2.4f, 4.3f * s);
                g.setColour (colour::text);
                g.fillEllipse (px - tipR, py - tipR, tipR * 2.0f, tipR * 2.0f);
                g.setColour (plotBg);
                g.drawEllipse (px - tipR, py - tipR, tipR * 2.0f, tipR * 2.0f, std::max (0.9f, 1.4f * s));
            }
        }

        int hitTestHandle (juce::Point<float> p) noexcept
        {
            const float tol = std::max (14.0f, 18.0f * owner.currentScale());
            const float dBody = p.getDistanceFrom (bodyHandlePos());
            const float dTone = p.getDistanceFrom (toneHandlePos());
            if (dBody <= tol && dBody <= dTone)
                return dsp::mrToneShaper::bodyIndex;
            if (dTone <= tol)
                return dsp::mrToneShaper::toneIndex;
            return -1;
        }

        void updateProbeAt (juce::Point<float> p)
        {
            const auto d = dataBounds();
            if (p.x >= d.getX() && p.x <= d.getRight() && p.y >= d.getY() - 6.0f && p.y <= d.getBottom() + 10.0f)
            {
                ensureCache();
                const double norm = static_cast<double> ((p.x - d.getX()) / std::max (1.0f, d.getWidth()));
                const double f = normXToFreq (norm, cachedMaxFreq);
                if (! probeHz.has_value() || std::abs (*probeHz - f) > 0.2)
                {
                    probeHz = f;
                    repaint();
                    owner.repaint(); // refresh response panel header caption
                }
            }
            else if (probeHz.has_value())
            {
                probeHz.reset();
                repaint();
                owner.repaint();
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int hit = hitTestHandle (e.position);
            if (hit != hoveredHandle)
            {
                hoveredHandle = hit;
                setMouseCursor (hit >= 0 ? juce::MouseCursor::UpDownResizeCursor
                                         : juce::MouseCursor::NormalCursor);
                repaint();
            }
            updateProbeAt (e.position);
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            bool changed = false;
            if (hoveredHandle >= 0) { hoveredHandle = -1; changed = true; }
            if (probeHz.has_value()) { probeHz.reset(); changed = true; }
            setMouseCursor (juce::MouseCursor::NormalCursor);
            if (changed)
            {
                repaint();
                owner.repaint();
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
            grabKeyboardFocus();
            const int hit = hitTestHandle (e.position);
            if (hit >= 0)
            {
                keyboardHandleParam = hit;
                dragStartY = e.position.y;
                dragMoved = false;
                pendingHandleParam = hit;
                probeHz.reset();
                owner.repaint();
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (pendingHandleParam < 0)
                return;
            const float deltaPx = dragStartY - e.position.y;
            if (! dragMoved && std::abs (deltaPx) < 2.0f)
                return;
            if (! dragMoved)
            {
                dragMoved = true;
                owner.beginHandleDrag (pendingHandleParam);
            }
            const float sy = static_cast<float> (std::max (1, getHeight())) / kLogicalH;
            const float fineDiv = e.mods.isShiftDown() ? 8.0f : 1.0f;
            const float deltaUnits = (deltaPx / sy) / (7.0f * fineDiv);
            owner.updateHandleDrag (deltaUnits);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (owner.isHandleDragging())
                owner.endHandleDrag (false);
            pendingHandleParam = -1;
            dragMoved = false;
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (owner.isHandleDragging())
                owner.endHandleDrag (false);
            pendingHandleParam = -1;
            dragMoved = false;
            const int hit = hitTestHandle (e.position);
            if (hit >= 0)
                owner.setParamWithGesture (hit, 0.0f);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (owner.isHandleDragging() && k == juce::KeyPress::escapeKey)
            {
                owner.endHandleDrag (true);
                pendingHandleParam = -1;
                dragMoved = false;
                return true;
            }
            if (k == juce::KeyPress::leftKey || k == juce::KeyPress::rightKey)
            {
                keyboardHandleParam = (keyboardHandleParam == dsp::mrToneShaper::bodyIndex)
                                    ? dsp::mrToneShaper::toneIndex
                                    : dsp::mrToneShaper::bodyIndex;
                repaint();
                return true;
            }
            const bool fine = k.getModifiers().isShiftDown();
            if (k == juce::KeyPress::upKey)
            {
                owner.stepParamByKey (keyboardHandleParam, +1, fine);
                return true;
            }
            if (k == juce::KeyPress::downKey)
            {
                owner.stepParamByKey (keyboardHandleParam, -1, fine);
                return true;
            }
            if (k == juce::KeyPress::pageUpKey)
            {
                owner.stepParamByKey (keyboardHandleParam, +10, fine);
                return true;
            }
            if (k == juce::KeyPress::pageDownKey)
            {
                owner.stepParamByKey (keyboardHandleParam, -10, fine);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.setParamWithGesture (keyboardHandleParam, -10.0f);
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                owner.setParamWithGesture (keyboardHandleParam, 10.0f);
                return true;
            }
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.setParamWithGesture (keyboardHandleParam, 0.0f);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override
        {
            if (owner.isHandleDragging())
                owner.endHandleDrag (false);
            pendingHandleParam = -1;
            dragMoved = false;
            repaint();
        }

        MrToneShaperView& owner;
        bool cacheValid = false;
        float cachedTone = 0.0f;
        float cachedBody = 0.0f;
        float cachedOut  = 0.0f;
        double cachedSr  = 48000.0;
        bool cachedTotal = true;
        double cachedMaxFreq = 20000.0;
        double cachedRangeDb = 12.0;
        double cachedBodyDb  = 0.0;
        double cachedToneDb  = 0.0;
        std::array<double, kCurveSamples> cachedDb {};

        bool pathsValid = false;
        bool cachedIsFlat = true;
        float cachedFlatY = 0.0f;
        float cachedPathScale = 1.0f;
        juce::Rectangle<float> cachedPathBounds;
        juce::Path cachedLinePath;
        juce::Path cachedFillPath;
        juce::Path cachedDashedPath;
        juce::Path cachedGlowOuterPath;
        juce::Path cachedGlowInnerPath;
        juce::Path cachedCorePath;

        int hoveredHandle = -1;
        int pendingHandleParam = -1;
        int keyboardHandleParam = dsp::mrToneShaper::bodyIndex;
        float dragStartY = 0.0f;
        bool dragMoved = false;
        std::optional<double> probeHz;
    };

    // =========================================================================
    // Constructor & Destructor
    // =========================================================================
    MrToneShaperView::MrToneShaperView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        knobLnf = std::make_unique<KnobLookAndFeel> (*this);

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrToneShaper, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float sc) { MrToneShaperView::saveDefaultScale (sc); };
        chrome->onResetDefaultScale = [this]
        {
            MrToneShaperView::resetDefaultScale();
            if (onScaleRequested)
                onScaleRequested (MrToneShaperView::defaultScale);
        };
        chrome->attachToHost();

        modeSegmented = std::make_unique<ModeSegmented> (*this);
        addAndMakeVisible (*modeSegmented);

        responsePlot = std::make_unique<ResponsePlot> (*this);
        addAndMakeVisible (*responsePlot);

        ioSwitchButton = std::make_unique<IoSwitchButton> (*this);
        ioSwitchButton->onClick = [this] { toggleSharedBypass(); };
        addAndMakeVisible (*ioSwitchButton);

        outputFader = std::make_unique<OutputFader> (*this);
        addAndMakeVisible (*outputFader);

        bodyKnob.setTooltip ("Passive low-mid body contour (-10.0 clean to +10.0 weighty; unitless)");
        toneKnob.setTooltip ("Broad asymmetric passive high shelf (-10.0 warm to +10.0 airy; unitless)");

        // Bind strictly by parameter ID (visual Body=left is index 1, Tone=right is index 0)
        wireKnob (bodyKnob, dsp::mrToneShaper::bodyIndex, "body");
        wireKnob (toneKnob, dsp::mrToneShaper::toneIndex, "tone");

        for (int i = 0; i < 3; ++i)
        {
            readouts[static_cast<size_t> (i)] = std::make_unique<ValueReadout> (*this, i);
            addAndMakeVisible (*readouts[static_cast<size_t> (i)]);
        }

        // Logical keyboard focus order: Shape/Total -> Plot -> Body dial/readout -> I/O -> Tone dial/readout -> Output fader/readout
        modeSegmented->setExplicitFocusOrder (10);
        responsePlot->setExplicitFocusOrder (11);
        bodyKnob.setExplicitFocusOrder (12);
        readouts[dsp::mrToneShaper::bodyIndex]->setExplicitFocusOrder (13);
        ioSwitchButton->setExplicitFocusOrder (14);
        toneKnob.setExplicitFocusOrder (15);
        readouts[dsp::mrToneShaper::toneIndex]->setExplicitFocusOrder (16);
        outputFader->setExplicitFocusOrder (17);
        readouts[dsp::mrToneShaper::outputIndex]->setExplicitFocusOrder (18);

        setSize (baseWidth, baseHeight);
        studio.addListener (this);
        refresh();
        startTimerHz (20); // lightweight automation & sample-rate poll; does zero work/repaints when idle
    }

    MrToneShaperView::~MrToneShaperView()
    {
        stopTimer();
        studio.removeListener (this);
        toneKnob.setLookAndFeel (nullptr);
        bodyKnob.setLookAndFeel (nullptr);
    }

    // =========================================================================
    // Layout Transform (Single Unified Mapping for Children, Paint & Pointer)
    // =========================================================================
    MrToneShaperView::LayoutTransform MrToneShaperView::computeLayout (juce::Rectangle<int> bounds) const noexcept
    {
        LayoutTransform lt;
        lt.ox = static_cast<float> (bounds.getX());
        lt.oy = static_cast<float> (bounds.getY());
        lt.sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (baseWidth);
        lt.sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (baseHeight);
        lt.s  = std::min (lt.sx, lt.sy);

        // At 69%..200%, bodyTop = 79 * sy and bodyBottom = 457 * sy (exact 1:1 with SVG reference).
        // Below ~62% (e.g. 50% = 480x254), PluginChrome clamps its footer button height to 20px,
        // so clamp the bottom edge 3px clear of the footer bar with zero overlap.
        const float rawTop = 79.0f * lt.sy;
        const float rawBot = 457.0f * lt.sy;
        const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * lt.sy));
        const int footY = bounds.getHeight() - footH - std::max (2, juce::roundToInt (6.0f * lt.sy));
        const int btnH  = std::clamp (juce::roundToInt (30.0f * lt.sy), 20, 34);
        const int footBtnTop = footY + (footH - btnH) / 2;

        const float safeBot = std::min (rawBot, static_cast<float> (footBtnTop - 3));
        lt.bodyTop = rawTop;
        lt.bodyScaleY = std::max (0.1f, (safeBot - rawTop) / (457.0f - 79.0f));
        return lt;
    }

    // =========================================================================
    // Helpers, Semantic Look Colours & State Synchronization
    // =========================================================================
    model::Effect* MrToneShaperView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrToneShaperView::effect() const { return studio.project().findEffect (effectId); }

    int MrToneShaperView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    double MrToneShaperView::activeSampleRate() const noexcept
    {
        if (previewSampleRate > 0.0)
            return previewSampleRate;
        const double hostSr = studio.player().sampleRateInUse();
        return hostSr > 0.0 ? hostSr : 48000.0;
    }

    void MrToneShaperView::setPreviewSampleRate (double sr)
    {
        previewSampleRate = sr > 0.0 ? sr : 0.0;
        invalidateGraphCache();
    }

    juce::Colour MrToneShaperView::bodyColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return currentLook().dark ? colour::band4 : colour::band4.interpolatedWith (colour::text, 0.24f);
    }

    juce::Colour MrToneShaperView::toneColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return currentLook().dark ? colour::band2 : colour::band2.interpolatedWith (colour::text, 0.20f);
    }

    juce::Colour MrToneShaperView::outputColour() const noexcept
    {
        return bypassed ? colour::textDim : colour::accent;
    }

    juce::Colour MrToneShaperView::semanticColourForParam (int paramIndex) const noexcept
    {
        if (paramIndex == dsp::mrToneShaper::bodyIndex)
            return bodyColour();
        if (paramIndex == dsp::mrToneShaper::toneIndex)
            return toneColour();
        return outputColour();
    }

    juce::Colour MrToneShaperView::readableAccent (juce::Colour base) const noexcept
    {
        return base.interpolatedWith (colour::text, currentLook().dark ? 0.20f : 0.32f);
    }

    float MrToneShaperView::currentParamValue (int paramIndex) const noexcept
    {
        if (paramIndex == dsp::mrToneShaper::toneIndex)
            return static_cast<float> (toneKnob.getValue());
        if (paramIndex == dsp::mrToneShaper::bodyIndex)
            return static_cast<float> (bodyKnob.getValue());
        return outputFader != nullptr ? outputFader->getValue() : cachedOutputDb;
    }

    void MrToneShaperView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrToneShaperView::wireKnob (ui::Knob& knob, int paramIndex, const char* paramId)
    {
        const float startRad = juce::degreesToRadians (225.0f);
        const float endRad   = juce::degreesToRadians (495.0f);
        knob.setRotaryParameters (startRad, endRad, true);
        knob.getProperties().set ("tsParamIndex", paramIndex);
        knob.setLookAndFeel (knobLnf.get());
        knob.setWantsKeyboardFocus (true);
        knob.setTitle (dsp::mrToneShaper::specs()[static_cast<size_t> (paramIndex)].name);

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
            const float v = std::clamp (std::round (static_cast<float> (knob.getValue()) * 100.0f) / 100.0f,
                                        kParamMins[paramIndex], kParamMaxs[paramIndex]);
            edit ([paramId, v] (model::Effect& e) { e.params[paramId] = v; }, false);
            syncReadoutText (paramIndex);
            invalidateGraphCache();
        };
        addAndMakeVisible (knob);
    }

    void MrToneShaperView::setParamWithGesture (int paramIndex, float value)
    {
        if (paramIndex < 0 || paramIndex >= 3)
            return;
        const float clamped = std::clamp (std::round (value * 100.0f) / 100.0f,
                                          kParamMins[paramIndex], kParamMaxs[paramIndex]);
        const int ch = channel();
        const char* id = kParamIds[paramIndex];
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, id, true);
        if (auto* e = effect())
            e->params[id] = clamped;
        studio.changed();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, id, false);
    }

    bool MrToneShaperView::commitValueText (int paramIndex, const juce::String& text)
    {
        if (paramIndex < 0 || paramIndex >= 3)
            return false;
        double parsed = 0.0;
        if (! parseNumericInput (text, parsed))
            return false;
        setParamWithGesture (paramIndex, static_cast<float> (parsed));
        return true;
    }

    void MrToneShaperView::stepParamByKey (int paramIndex, int dir, bool fine)
    {
        if (paramIndex < 0 || paramIndex >= 3)
            return;
        const float step = fine ? 0.01f : 0.1f;
        const float next = currentParamValue (paramIndex) + static_cast<float> (dir) * step;
        setParamWithGesture (paramIndex, next);
    }

    void MrToneShaperView::beginHandleDrag (int paramIndex)
    {
        if (paramIndex != dsp::mrToneShaper::toneIndex && paramIndex != dsp::mrToneShaper::bodyIndex)
            return;
        if (handleDragParam >= 0)
            return;
        handleDragParam = paramIndex;
        handleDragStartVal = currentParamValue (paramIndex);
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam,
                                  channel(), effectId, kParamIds[paramIndex], true);
    }

    void MrToneShaperView::updateHandleDrag (float deltaUnits)
    {
        if (handleDragParam < 0 || handleDragParam >= 2)
            return;
        const float next = std::clamp (std::round ((handleDragStartVal + deltaUnits) * 100.0f) / 100.0f,
                                       kParamMins[handleDragParam], kParamMaxs[handleDragParam]);
        const char* id = kParamIds[handleDragParam];
        edit ([id, next] (model::Effect& e) { e.params[id] = next; }, false);
    }

    void MrToneShaperView::endHandleDrag (bool cancel)
    {
        if (handleDragParam < 0)
            return;
        const int pIdx = handleDragParam;
        const float restoreVal = handleDragStartVal;
        handleDragParam = -1;
        const char* id = kParamIds[pIdx];
        if (cancel)
            edit ([id, restoreVal] (model::Effect& e) { e.params[id] = restoreVal; }, false);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, id, false);
        if (responsePlot != nullptr)
            responsePlot->repaint();
    }

    void MrToneShaperView::setResponseMode (bool includeOutput)
    {
        if (showTotal == includeOutput)
            return;
        showTotal = includeOutput;
        if (modeSegmented != nullptr)
            modeSegmented->repaint();
        invalidateGraphCache();
        repaint();
    }

    void MrToneShaperView::toggleSharedBypass()
    {
        edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true);
    }

    bool MrToneShaperView::isHeaderActiveOn() const noexcept
    {
        return chrome != nullptr ? chrome->isActiveOn() : ! bypassed;
    }

    void MrToneShaperView::setHoverProbeForTest (std::optional<double> freqHz)
    {
        if (responsePlot != nullptr)
        {
            responsePlot->probeHz = freqHz;
            responsePlot->repaint();
        }
        repaint();
    }

    void MrToneShaperView::syncAutomationNow()
    {
        timerCallback();
    }

    void MrToneShaperView::selectBank (int bankIndex) { if (chrome != nullptr) chrome->selectBank (bankIndex); }
    void MrToneShaperView::copyActiveBankToOther() { if (chrome != nullptr) chrome->copyActiveBankToOther(); }
    void MrToneShaperView::restoreActiveBankToPreset() { if (chrome != nullptr) chrome->restoreActiveBankToPreset(); }
    int MrToneShaperView::activeBankIndex() const noexcept { return chrome != nullptr ? chrome->activeBankIndex() : 0; }
    void MrToneShaperView::setControlsDrawerOpen (bool open) { if (chrome != nullptr) chrome->setControlsDrawerOpen (open); }
    bool MrToneShaperView::isControlsDrawerOpen() const noexcept { return chrome != nullptr && chrome->isControlsDrawerOpen(); }
    int MrToneShaperView::controlsDrawerParamCount() const noexcept { return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0; }
    juce::String MrToneShaperView::currentPresetLabel() const { return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default"); }

    void MrToneShaperView::focusBodyKnobForTest()
    {
        focusOverrideForTest = dsp::mrToneShaper::bodyIndex;
        bodyKnob.grabKeyboardFocus();
        bodyKnob.repaint();
        repaint();
    }

    void MrToneShaperView::focusOutputFaderForTest()
    {
        focusOverrideForTest = dsp::mrToneShaper::outputIndex;
        if (outputFader != nullptr)
        {
            outputFader->grabKeyboardFocus();
            outputFader->repaint();
        }
        repaint();
    }

    void MrToneShaperView::clearFocusOverrideForTest()
    {
        focusOverrideForTest = -1;
        bodyKnob.repaint();
        if (outputFader != nullptr)
            outputFader->repaint();
        repaint();
    }
    juce::Rectangle<int> MrToneShaperView::outputFaderBounds() const noexcept { return outputFader != nullptr ? outputFader->getBounds() : juce::Rectangle<int>(); }
    juce::Rectangle<int> MrToneShaperView::ioSwitchBounds() const noexcept { return ioSwitchButton != nullptr ? ioSwitchButton->getBounds() : juce::Rectangle<int>(); }
    juce::Rectangle<int> MrToneShaperView::plotBounds() const noexcept { return responsePlot != nullptr ? responsePlot->getBounds() : juce::Rectangle<int>(); }

    void MrToneShaperView::syncReadoutText (int paramIndex)
    {
        if (paramIndex >= 0 && paramIndex < 3 && readouts[static_cast<size_t> (paramIndex)] != nullptr)
            readouts[static_cast<size_t> (paramIndex)]->setText (
                formatParamValue (paramIndex, currentParamValue (paramIndex)));
    }

    void MrToneShaperView::invalidateGraphCache()
    {
        if (responsePlot != nullptr)
            responsePlot->invalidateCache();
    }

    void MrToneShaperView::projectChanged()
    {
        refresh();
    }

    void MrToneShaperView::timerCallback()
    {
        bool dirty = false;
        const double sr = activeSampleRate();
        if (std::abs (sr - lastObservedSampleRate) > 0.5)
        {
            lastObservedSampleRate = sr;
            dirty = true;
        }

        if (const int ch = channel(); ch >= 0)
        {
            // Tone (0)
            if (! toneKnob.isMouseButtonDown() && handleDragParam != dsp::mrToneShaper::toneIndex)
            {
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "tone"))
                {
                    if (std::abs (static_cast<double> (*v) - toneKnob.getValue()) > 1.0e-4)
                    {
                        toneKnob.setValue (*v, juce::dontSendNotification);
                        syncReadoutText (dsp::mrToneShaper::toneIndex);
                        dirty = true;
                    }
                }
            }
            // Body (1)
            if (! bodyKnob.isMouseButtonDown() && handleDragParam != dsp::mrToneShaper::bodyIndex)
            {
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "body"))
                {
                    if (std::abs (static_cast<double> (*v) - bodyKnob.getValue()) > 1.0e-4)
                    {
                        bodyKnob.setValue (*v, juce::dontSendNotification);
                        syncReadoutText (dsp::mrToneShaper::bodyIndex);
                        dirty = true;
                    }
                }
            }
            // Output (2)
            if (outputFader != nullptr && ! outputFader->isDragging())
            {
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "outputDb"))
                {
                    if (std::abs (*v - outputFader->getValue()) > 1.0e-4f)
                    {
                        cachedOutputDb = *v;
                        outputFader->setValue (*v);
                        syncReadoutText (dsp::mrToneShaper::outputIndex);
                        dirty = true;
                    }
                }
            }
        }

        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        if (dirty)
        {
            invalidateGraphCache();
            repaint();
        }
        if (spectrum.update (studio.player().builtInEffect (effectId), studio.player().sampleRateInUse()) && responsePlot != nullptr)
            responsePlot->repaint();
    }

    void MrToneShaperView::refresh()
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

        const float toneVal = std::clamp (readParam ("tone", kParamDefaults[0]), kParamMins[0], kParamMaxs[0]);
        const float bodyVal = std::clamp (readParam ("body", kParamDefaults[1]), kParamMins[1], kParamMaxs[1]);
        const float outVal  = std::clamp (readParam ("outputDb", kParamDefaults[2]), kParamMins[2], kParamMaxs[2]);

        if (! toneKnob.isMouseButtonDown() && handleDragParam != dsp::mrToneShaper::toneIndex)
            toneKnob.setValue (toneVal, juce::dontSendNotification);
        if (! bodyKnob.isMouseButtonDown() && handleDragParam != dsp::mrToneShaper::bodyIndex)
            bodyKnob.setValue (bodyVal, juce::dontSendNotification);
        cachedOutputDb = outVal;
        if (outputFader != nullptr && ! outputFader->isDragging())
            outputFader->setValue (outVal);

        for (int i = 0; i < 3; ++i)
            syncReadoutText (i);

        // Controls remain accessible & legible while bypassed (accent tokens shift cleanly to textDim)
        if (ioSwitchButton != nullptr)
            ioSwitchButton->repaint();
        if (modeSegmented != nullptr)
            modeSegmented->repaint();
        invalidateGraphCache();
        repaint();
    }

    void MrToneShaperView::lookAndFeelChanged()
    {
        toneKnob.setLookAndFeel (knobLnf.get());
        bodyKnob.setLookAndFeel (knobLnf.get());
        for (auto& ro : readouts)
            if (ro != nullptr) ro->repaint();
        if (modeSegmented != nullptr) modeSegmented->repaint();
        if (ioSwitchButton != nullptr) ioSwitchButton->repaint();
        if (outputFader != nullptr) outputFader->repaint();
        if (responsePlot != nullptr) responsePlot->repaint();
        repaint();
    }

    void MrToneShaperView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    // =========================================================================
    // Unified 960x508 Layout & Paint
    // =========================================================================
    void MrToneShaperView::resized()
    {
        const float cs = currentScale();
        if (chrome == nullptr)
            return;
        chrome->layout (getLocalBounds(), cs);

        const auto lt = computeLayout (getLocalBounds());

        // Response panel interactive children
        if (modeSegmented != nullptr)
            modeSegmented->setBounds (lt.rectI (228.0f, 87.0f, 183.0f, 29.0f));
        if (responsePlot != nullptr)
            responsePlot->setBounds (lt.rectI (23.0f, 122.0f, 797.0f, 178.0f));

        // Body dial centered at (92, 389), radius 46 (box 122x122 scaled)
        const float dialBox = 122.0f * std::min (lt.sx, lt.bodyScaleY);
        const int d = std::max (40, juce::roundToInt (dialBox));
        const auto bodyCenter = lt.pt (92.0f, 389.0f);
        const auto toneCenter = lt.pt (590.0f, 389.0f);
        bodyKnob.setBounds (juce::Rectangle<int> (d, d).withCentre (bodyCenter.roundToInt()));
        toneKnob.setBounds (juce::Rectangle<int> (d, d).withCentre (toneCenter.roundToInt()));

        // I/O switch row at (362, 358), 119 x 36
        if (ioSwitchButton != nullptr)
            ioSwitchButton->setBounds (lt.rectI (362.0f, 358.0f, 119.0f, 36.0f));

        // Vertical Output fader inside Output panel (841, 79, 107 x 378)
        if (outputFader != nullptr)
            outputFader->setBounds (lt.rectI (OutputFader::kOriginX, OutputFader::kOriginY,
                                              OutputFader::kLogicalW, OutputFader::kLogicalH));

        // Editable value readouts
        if (readouts[dsp::mrToneShaper::bodyIndex] != nullptr)
            readouts[dsp::mrToneShaper::bodyIndex]->setBounds (lt.rectI (170.0f, 385.0f, 136.0f, 29.0f));
        if (readouts[dsp::mrToneShaper::toneIndex] != nullptr)
            readouts[dsp::mrToneShaper::toneIndex]->setBounds (lt.rectI (668.0f, 385.0f, 136.0f, 29.0f));
        if (readouts[dsp::mrToneShaper::outputIndex] != nullptr)
            readouts[dsp::mrToneShaper::outputIndex]->setBounds (lt.rectI (850.0f, 415.0f, 89.0f, 28.0f));
    }

    void MrToneShaperView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome == nullptr)
            return;
        chrome->paint (g, getLocalBounds(), cs, true);

        const auto lt = computeLayout (getLocalBounds());
        const float s = std::min (lt.sx, lt.bodyScaleY);
        const bool compact = cs < 0.70f;
        const auto hairCol = sectionHairline();

        auto drawCard = [&] (float x, float y, float w, float h, float rx)
        {
            const auto rect = lt.rectF (x, y, w, h);
            const float rad = std::clamp (rx * s, 5.0f, 16.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (rect, rad);
            g.setColour (hairCol);
            g.drawRoundedRectangle (rect.reduced (0.5f), rad, 1.0f);
        };

        const auto bCol = bodyColour();
        const auto tCol = toneColour();
        const float bodyVal = currentParamValue (dsp::mrToneShaper::bodyIndex);
        const float toneVal = currentParamValue (dsp::mrToneShaper::toneIndex);
        const float outVal  = currentParamValue (dsp::mrToneShaper::outputIndex);

        // ---------------- 1. RESPONSE PANEL (12, 79, 819 x 231) ----------------
        drawCard (12.0f, 79.0f, 819.0f, 231.0f, 11.0f);

        drawWaveSineIcon (g, lt.rectF (25.0f, 91.0f, 20.0f, 20.0f), colour::accent, 1.85f);
        g.setColour (colour::text);
        g.setFont (font (std::clamp ((compact ? 15.5f : 14.0f) * s, 8.8f, 22.0f), Weight::semibold));
        g.drawText ("Frequency response", lt.rectF (53.0f, 90.0f, 170.0f, 22.0f),
                    juce::Justification::centredLeft, true);

        // Legend (hidden below 70% compact scale to keep header clean, matching Frames 05-06)
        if (! compact)
        {
            const auto bodyDot = lt.pt (440.0f, 101.0f);
            const float dr = 4.0f * s;
            g.setColour (bCol);
            g.fillEllipse (bodyDot.x - dr, bodyDot.y - dr, dr * 2.0f, dr * 2.0f);
            g.setColour (colour::text);
            g.setFont (font (std::clamp (12.6f * s, 8.5f, 19.0f), Weight::medium));
            g.drawText ("Body", lt.rectF (451.0f, 90.0f, 48.0f, 22.0f), juce::Justification::centredLeft, false);

            const auto toneSq = lt.rectF (505.0f, 97.0f, 8.0f, 8.0f);
            g.setColour (tCol);
            g.fillRoundedRectangle (toneSq, std::clamp (1.5f * s, 1.0f, 3.0f));
            g.setColour (colour::text);
            g.drawText ("Tone", lt.rectF (520.0f, 90.0f, 52.0f, 22.0f), juce::Justification::centredLeft, false);
        }

        // Right-aligned status / hover probe caption
        {
            juce::String caption;
            bool isProbe = false;
            if (responsePlot != nullptr && responsePlot->probeHz.has_value() && handleDragParam < 0)
            {
                isProbe = true;
                const double f = *responsePlot->probeHz;
                const double db = bypassed
                    ? 0.0
                    : (showTotal
                        ? evaluateResponse (f, activeSampleRate(), toneVal, bodyVal, outVal).totalDb
                        : evaluateResponse (f, activeSampleRate(), toneVal, bodyVal, outVal).shapeDb);
                caption = formatProbeHz (f) + "   /   " + formatProbeDb (db);
            }
            else if (bypassed)
            {
                caption = "Bypassed" + utf8Middot() + "Flat";
            }
            else if (std::abs (toneVal) <= 1.0e-5f && std::abs (bodyVal) <= 1.0e-5f
                     && (! showTotal || std::abs (outVal) <= 1.0e-5f))
            {
                caption = "Flat" + utf8Middot() + "0.00 dB";
            }
            else
            {
                caption = showTotal ? "Includes Output" : "Before Output";
            }

            g.setColour (isProbe ? colour::text : colour::textDim);
            g.setFont (isProbe ? monoFont (std::clamp ((compact ? 14.0f : 12.5f) * s, 8.2f, 19.0f))
                               : font (std::clamp ((compact ? 14.5f : 12.5f) * s, 8.2f, 19.0f), Weight::medium));
            g.drawText (caption, lt.rectF (575.0f, 90.0f, 236.0f, 22.0f),
                        juce::Justification::centredRight, true);
        }

        // ---------------- 2. BODY CARD (12, 320, 327 x 137) ----------------
        drawCard (12.0f, 320.0f, 327.0f, 137.0f, 10.0f);
        {
            // Dial - / + signs
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (15.5f * s, 9.0f, 22.0f), Weight::semibold));
            g.drawText (utf8Minus(), lt.rectF (38.0f, 433.0f, 24.0f, 20.0f), juce::Justification::centred, false);
            g.drawText ("+",         lt.rectF (122.0f, 433.0f, 24.0f, 20.0f), juce::Justification::centred, false);

            // Cyan circle cue + "Body" title
            const auto dotPt = lt.pt (175.0f, 352.0f);
            const float dr = 4.5f * s;
            g.setColour (bCol);
            g.fillEllipse (dotPt.x - dr, dotPt.y - dr, dr * 2.0f, dr * 2.0f);

            g.setColour (bypassed ? colour::text : readableAccent (bCol));
            g.setFont (font (std::clamp ((compact ? 20.0f : 18.0f) * s, 10.5f, 28.0f), Weight::semibold));
            g.drawText ("Body", lt.rectF (187.0f, 340.0f, 130.0f, 24.0f), juce::Justification::centredLeft, false);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp ((compact ? 14.5f : 12.4f) * s, 8.0f, 19.0f), Weight::medium));
            g.drawText ("Low-mid contour", lt.rectF (170.0f, 363.0f, 145.0f, 18.0f), juce::Justification::centredLeft, true);

            // Bottom state & actual bell center frequency caption
            const juce::String state = bodyVal > 0.005f ? "Weight" : (bodyVal < -0.005f ? "Clean" : "Neutral");
            const juce::String freqCaption = std::abs (bodyVal) <= 0.005f ? ""
                                           : (bodyVal > 0.0f ? "185 Hz" : "240 Hz");
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((compact ? 14.5f : 12.4f) * s, 8.0f, 19.0f), Weight::semibold));
            g.drawText (state, lt.rectF (170.0f, 422.0f, 76.0f, 20.0f), juce::Justification::centredLeft, false);

            if (freqCaption.isNotEmpty())
            {
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp ((compact ? 13.8f : 12.0f) * s, 8.0f, 18.0f), Weight::medium));
                g.drawText (freqCaption, lt.rectF (238.0f, 422.0f, 68.0f, 20.0f), juce::Justification::centredRight, false);
            }
        }

        // ---------------- 3. I / O CARD (349, 320, 145 x 137) ----------------
        drawCard (349.0f, 320.0f, 145.0f, 137.0f, 10.0f);
        {
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((compact ? 16.5f : 14.0f) * s, 9.0f, 22.0f), Weight::semibold));
            g.drawText ("I / O", lt.rectF (349.0f, 332.0f, 145.0f, 22.0f), juce::Justification::centred, false);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp ((compact ? 13.8f : 12.2f) * s, 7.8f, 18.5f), Weight::medium));
            g.drawText (bypassed ? "Bypassed" : "Passive network",
                        lt.rectF (353.0f, 402.0f, 137.0f, 18.0f), juce::Justification::centred, true);
            g.drawText (bypassed ? "Dry signal" : "20 dB recovery",
                        lt.rectF (353.0f, 422.0f, 137.0f, 18.0f), juce::Justification::centred, true);
        }

        // ---------------- 4. TONE CARD (504, 320, 327 x 137) ----------------
        drawCard (504.0f, 320.0f, 327.0f, 137.0f, 10.0f);
        {
            // Dial - / + signs
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (15.5f * s, 9.0f, 22.0f), Weight::semibold));
            g.drawText (utf8Minus(), lt.rectF (536.0f, 433.0f, 24.0f, 20.0f), juce::Justification::centred, false);
            g.drawText ("+",         lt.rectF (620.0f, 433.0f, 24.0f, 20.0f), juce::Justification::centred, false);

            // Violet square cue + "Tone" title
            const auto sq = lt.rectF (668.0f, 347.0f, 10.0f, 10.0f);
            g.setColour (tCol);
            g.fillRoundedRectangle (sq, std::clamp (2.0f * s, 1.0f, 4.0f));

            g.setColour (bypassed ? colour::text : readableAccent (tCol));
            g.setFont (font (std::clamp ((compact ? 20.0f : 18.0f) * s, 10.5f, 28.0f), Weight::semibold));
            g.drawText ("Tone", lt.rectF (685.0f, 340.0f, 130.0f, 24.0f), juce::Justification::centredLeft, false);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp ((compact ? 14.5f : 12.4f) * s, 8.0f, 19.0f), Weight::medium));
            g.drawText ("High shelf", lt.rectF (668.0f, 363.0f, 145.0f, 18.0f), juce::Justification::centredLeft, true);

            // Bottom state & actual high-shelf center frequency caption
            const juce::String state = toneVal > 0.005f ? "Air" : (toneVal < -0.005f ? "Warm" : "Neutral");
            const juce::String freqCaption = std::abs (toneVal) <= 0.005f ? ""
                                           : (toneVal > 0.0f ? "2.4 kHz" : "1.5 kHz");
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((compact ? 14.5f : 12.4f) * s, 8.0f, 19.0f), Weight::semibold));
            g.drawText (state, lt.rectF (668.0f, 422.0f, 76.0f, 20.0f), juce::Justification::centredLeft, false);

            if (freqCaption.isNotEmpty())
            {
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp ((compact ? 13.8f : 12.0f) * s, 8.0f, 18.0f), Weight::medium));
                g.drawText (freqCaption, lt.rectF (736.0f, 422.0f, 68.0f, 20.0f), juce::Justification::centredRight, false);
            }
        }

        // ---------------- 5. OUTPUT CARD (841, 79, 107 x 378) ----------------
        drawCard (841.0f, 79.0f, 107.0f, 378.0f, 11.0f);
        {
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((compact ? 16.5f : 14.0f) * s, 9.0f, 22.0f), Weight::semibold));
            g.drawText ("Output", lt.rectF (841.0f, 90.0f, 107.0f, 22.0f), juce::Justification::centred, false);
        }
    }
}
