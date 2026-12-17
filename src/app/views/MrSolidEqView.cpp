#include "MrSolidEqView.h"

#include "../SetupSettings.h"
#include "../ui/LookAndFeel.h"

#include <ms/dsp/Spectrum.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <numbers>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr float kKnobStartDeg = 221.0f; // -139 deg from 12 o'clock (278 deg sweep)
        constexpr float kKnobEndDeg   = 499.0f; // +139 deg from 12 o'clock

        constexpr float kPlotLeft   = 61.0f;
        constexpr float kPlotTop    = 133.0f;
        constexpr float kPlotWidth  = 577.0f;
        constexpr float kPlotHeight = 144.0f;
        constexpr float kPlotZeroY  = 205.0f; // 133 + 144/2
        constexpr float kMinPlotHz  = 20.0f;
        constexpr float kMaxPlotHz  = 20000.0f;
        constexpr float kDbRange    = 18.0f;

        constexpr int kCurveSamples = 320;
        constexpr int kSpectrumPoints = 200;

        constexpr std::array<const char*, MrSolidEqView::numParams> kParamIds {{
            "mode", "hpfHz", "lpfHz",
            "lfGain", "lfFreq", "lfBell",
            "lmfGain", "lmfFreq", "lmfQ",
            "hmfGain", "hmfFreq", "hmfQ",
            "hfGain", "hfFreq", "hfBell",
            "driveDb", "outputDb", "oversample"
        }};

        constexpr std::array<float, MrSolidEqView::numParams> kParamDefaults {{
            0.0f, 20.0f, 20000.0f,
            0.0f, 80.0f, 0.0f,
            0.0f, 500.0f, 1.2f,
            0.0f, 2500.0f, 1.2f,
            0.0f, 10000.0f, 0.0f,
            0.0f, 0.0f, 0.0f
        }};

        constexpr std::array<const char*, MrSolidEqView::numBands> kBandCodes {{ "LF", "LMF", "HMF", "HF" }};
        constexpr std::array<const char*, MrSolidEqView::numBands> kBandSubtitles {{ "Low", "Low mid", "High mid", "High" }};
        constexpr std::array<float, MrSolidEqView::numBands> kBandStripX {{ 12.0f, 248.0f, 484.0f, 720.0f }};

        constexpr std::array<int, 31> kGridFreqs {{
            20, 30, 40, 50, 60, 70, 80, 90, 100, 150, 200, 300, 400, 500, 600, 700, 800, 900,
            1000, 1500, 2000, 3000, 4000, 5000, 6000, 7000, 8000, 9000, 10000, 15000, 20000
        }};

        [[nodiscard]] bool isMajorGridFreq (int f) noexcept
        {
            return f == 20 || f == 50 || f == 100 || f == 200 || f == 500
                || f == 1000 || f == 2000 || f == 5000 || f == 10000 || f == 20000;
        }

        [[nodiscard]] juce::String utf8Times()
        {
            return juce::String::fromUTF8 ("\xC3\x97");
        }

        [[nodiscard]] juce::String utf8Middot()
        {
            return juce::String::fromUTF8 ("\xC2\xB7");
        }

        [[nodiscard]] juce::String utf8Minus()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92");
        }

        [[nodiscard]] int bandGainParamIndex (int band) noexcept
        {
            return 3 + 3 * band;
        }

        [[nodiscard]] int bandFreqParamIndex (int band) noexcept
        {
            return 4 + 3 * band;
        }

        [[nodiscard]] int bandThirdParamIndex (int band) noexcept
        {
            return 5 + 3 * band;
        }

        [[nodiscard]] int bandForParam (int paramIndex) noexcept
        {
            if (paramIndex >= 3 && paramIndex <= 14)
                return (paramIndex - 3) / 3;
            return -1;
        }

        [[nodiscard]] bool isBipolarParam (int paramIndex) noexcept
        {
            return paramIndex == dsp::mrSolidEq::lfGainIndex
                || paramIndex == dsp::mrSolidEq::lmfGainIndex
                || paramIndex == dsp::mrSolidEq::hmfGainIndex
                || paramIndex == dsp::mrSolidEq::hfGainIndex
                || paramIndex == dsp::mrSolidEq::outputIndex;
        }

        [[nodiscard]] bool isFreqParam (int paramIndex) noexcept
        {
            return paramIndex == dsp::mrSolidEq::hpfIndex
                || paramIndex == dsp::mrSolidEq::lpfIndex
                || paramIndex == dsp::mrSolidEq::lfFreqIndex
                || paramIndex == dsp::mrSolidEq::lmfFreqIndex
                || paramIndex == dsp::mrSolidEq::hmfFreqIndex
                || paramIndex == dsp::mrSolidEq::hfFreqIndex;
        }

        [[nodiscard]] bool isQParam (int paramIndex) noexcept
        {
            return paramIndex == dsp::mrSolidEq::lmfQIndex
                || paramIndex == dsp::mrSolidEq::hmfQIndex;
        }

        [[nodiscard]] bool isContinuousParam (int paramIndex) noexcept
        {
            return paramIndex != dsp::mrSolidEq::modeIndex
                && paramIndex != dsp::mrSolidEq::lfBellIndex
                && paramIndex != dsp::mrSolidEq::hfBellIndex
                && paramIndex != dsp::mrSolidEq::oversampleIndex;
        }

        [[nodiscard]] juce::Colour cardHairline() noexcept
        {
            return colour::raised.interpolatedWith (colour::text, 0.19f);
        }

        [[nodiscard]] juce::Colour controlStroke() noexcept
        {
            return colour::raised.interpolatedWith (colour::text, 0.27f);
        }

        struct BiquadCoeffs
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0;
            double a0 = 1.0, a1 = 0.0, a2 = 0.0;
        };

        [[nodiscard]] BiquadCoeffs makeOnePoleHpf (double sr, double fc) noexcept
        {
            const double w = std::tan (std::clamp (fc / std::max (8000.0, sr), 1.0e-5, 0.45) * std::numbers::pi);
            const float a = static_cast<float> ((1.0 - w) / (1.0 + w));
            const float g = static_cast<float> (1.0 / (1.0 + w));
            return { static_cast<double> (g), -static_cast<double> (g), 0.0,
                     1.0, -static_cast<double> (a), 0.0 };
        }

        [[nodiscard]] BiquadCoeffs makeHighPass (double sr, double f, double q) noexcept
        {
            const double w = 2.0 * std::numbers::pi * f / sr;
            const double c = std::cos (w);
            const double alpha = std::sin (w) / (2.0 * q);
            return { (1.0 + c) * 0.5, -(1.0 + c), (1.0 + c) * 0.5,
                     1.0 + alpha, -2.0 * c, 1.0 - alpha };
        }

        [[nodiscard]] BiquadCoeffs makeLowPass (double sr, double f, double q) noexcept
        {
            const double w = 2.0 * std::numbers::pi * f / sr;
            const double c = std::cos (w);
            const double alpha = std::sin (w) / (2.0 * q);
            return { (1.0 - c) * 0.5, 1.0 - c, (1.0 - c) * 0.5,
                     1.0 + alpha, -2.0 * c, 1.0 - alpha };
        }

        [[nodiscard]] BiquadCoeffs makePeak (double sr, double f, double q, double db) noexcept
        {
            const double A = std::pow (10.0, db / 40.0);
            const double w = 2.0 * std::numbers::pi * f / sr;
            const double c = std::cos (w);
            const double alpha = std::sin (w) / (2.0 * q);
            return { 1.0 + alpha * A, -2.0 * c, 1.0 - alpha * A,
                     1.0 + alpha / A, -2.0 * c, 1.0 - alpha / A };
        }

        [[nodiscard]] BiquadCoeffs makeLowShelf (double sr, double f, double db) noexcept
        {
            const double A = std::pow (10.0, db / 40.0);
            const double w = 2.0 * std::numbers::pi * f / sr;
            const double c = std::cos (w);
            const double alpha = std::sin (w) * 0.5 * std::sqrt (2.0);
            const double sa = 2.0 * std::sqrt (A) * alpha;
            return { A * ((A + 1.0) - (A - 1.0) * c + sa),
                     2.0 * A * ((A - 1.0) - (A + 1.0) * c),
                     A * ((A + 1.0) - (A - 1.0) * c - sa),
                     (A + 1.0) + (A - 1.0) * c + sa,
                     -2.0 * ((A - 1.0) + (A + 1.0) * c),
                     (A + 1.0) + (A - 1.0) * c - sa };
        }

        [[nodiscard]] BiquadCoeffs makeHighShelf (double sr, double f, double db) noexcept
        {
            const double A = std::pow (10.0, db / 40.0);
            const double w = 2.0 * std::numbers::pi * f / sr;
            const double c = std::cos (w);
            const double alpha = std::sin (w) * 0.5 * std::sqrt (2.0);
            const double sa = 2.0 * std::sqrt (A) * alpha;
            return { A * ((A + 1.0) + (A - 1.0) * c + sa),
                     -2.0 * A * ((A - 1.0) + (A + 1.0) * c),
                     A * ((A + 1.0) + (A - 1.0) * c - sa),
                     (A + 1.0) - (A - 1.0) * c + sa,
                     2.0 * ((A - 1.0) - (A + 1.0) * c),
                     (A + 1.0) - (A - 1.0) * c - sa };
        }

        [[nodiscard]] double sectionMagnitudeDb (const BiquadCoeffs& q, double c, double s, double cc, double ss) noexcept
        {
            const double numRe = q.b0 + q.b1 * c + q.b2 * cc;
            const double numIm = q.b1 * s + q.b2 * ss;
            const double denRe = q.a0 + q.a1 * c + q.a2 * cc;
            const double denIm = q.a1 * s + q.a2 * ss;
            const double numP = numRe * numRe + numIm * numIm;
            const double denP = std::max (1.0e-30, denRe * denRe + denIm * denIm);
            return 10.0 * std::log10 (std::max (1.0e-30, numP / denP));
        }

        [[nodiscard]] bool parseNumericInput (const juce::String& raw, int paramIndex, double& outVal)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");

            if (s == "off")
            {
                if (paramIndex == dsp::mrSolidEq::hpfIndex)
                {
                    outVal = 20.0;
                    return true;
                }
                if (paramIndex == dsp::mrSolidEq::lpfIndex)
                {
                    outVal = 20000.0;
                    return true;
                }
            }

            const bool isKhz = isFreqParam (paramIndex)
                            && (s.contains ("khz") || (s.endsWith ("k") && ! s.endsWith ("ok")));

            s = s.replace ("khz", "").replace ("hz", "").replace ("db", "")
                 .replace ("q", "").replace ("+", "").trim();
            if (isKhz && s.endsWith ("k"))
                s = s.dropLastCharacters (1).trim();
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

            outVal = isKhz ? (val * 1000.0) : val;
            return true;
        }

        [[nodiscard]] juce::Point<float> polarPoint (juce::Point<float> c, float r, float angleRad) noexcept
        {
            return { c.x + r * std::sin (angleRad), c.y - r * std::cos (angleRad) };
        }
    }

    // =========================================================================
    // Local v5.1 Knob LookAndFeel (scoped strictly to MrSolidEqView's 14 knobs)
    // =========================================================================
    struct MrSolidEqView::KnobLookAndFeel final : public juce::LookAndFeel_V4
    {
        explicit KnobLookAndFeel (MrSolidEqView& o) : owner (o) {}

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                               float startAngle, float endAngle, juce::Slider& s) override
        {
            const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
            const float side = std::min (bounds.getWidth(), bounds.getHeight());
            const float logicalArcR = static_cast<float> (s.getProperties().getWithDefault ("seArcR", 21.0));
            const float logicalBox  = static_cast<float> (s.getProperties().getWithDefault ("seBoxSide", 54.0));
            const float scale = side / std::max (1.0f, logicalBox);
            const float arcR = logicalArcR * scale;
            const auto centre = bounds.getCentre();
            const float angle = startAngle + pos * (endAngle - startAngle);
            const int paramIdx = static_cast<int> (s.getProperties().getWithDefault ("seParamIndex", 0));

            const auto& lk = currentLook();
            const bool enabled = owner.isParamVisuallyEnabled (paramIdx);
            const bool compact = owner.currentScale() < 0.70f;
            const bool isLfCap = (paramIdx == dsp::mrSolidEq::lfFreqIndex || paramIdx == dsp::mrSolidEq::lfGainIndex);

            const juce::Colour activeCol = owner.semanticColourForParam (paramIdx);
            const juce::Colour dialCol = colour::controlHover;
            const juce::Colour shadeCol = colour::canvas;
            const juce::Colour trackCol = colour::raised.interpolatedWith (colour::text, 0.22f);
            const juce::Colour minorTickCol = colour::raised.interpolatedWith (colour::text, 0.34f);

            // 1. Surrounding radial ticks (16 normal, 8 compact)
            const int steps = compact ? 8 : 16;
            for (int k = 0; k <= steps; ++k)
            {
                const float frac = static_cast<float> (k) / static_cast<float> (steps);
                const float a = startAngle + frac * (endAngle - startAngle);
                const bool major = compact || (k % 4 == 0);
                const float r1 = arcR + 3.5f * scale;
                const float r2 = arcR + (major ? 5.0f : 4.0f) * scale;
                const auto p1 = polarPoint (centre, r1, a);
                const auto p2 = polarPoint (centre, r2, a);
                g.setColour (major ? colour::textDim : minorTickCol);
                g.drawLine (p1.x, p1.y, p2.x, p2.y, (major ? 1.4f : 1.0f) * std::max (0.65f, scale));
            }

            // 2. Background track arc
            juce::Path bgArc;
            bgArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
            g.setColour (trackCol);
            g.strokePath (bgArc, juce::PathStrokeType (std::max (1.6f, 3.6f * scale),
                                                       juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));

            // 3. Active value arc (bipolar zero-anchored for Gain & Output)
            float anchorAngle = startAngle;
            if (isBipolarParam (paramIdx))
            {
                const double zeroProp = s.valueToProportionOfLength (0.0);
                anchorAngle = startAngle + static_cast<float> (zeroProp) * (endAngle - startAngle);
                const auto zp1 = polarPoint (centre, arcR + 3.0f * scale, anchorAngle);
                const auto zp2 = polarPoint (centre, arcR + 5.0f * scale, anchorAngle);
                g.setColour (activeCol);
                g.drawLine (zp1.x, zp1.y, zp2.x, zp2.y, std::max (1.1f, 2.0f * scale));
            }

            if (std::abs (angle - anchorAngle) > 0.004f)
            {
                juce::Path valArc;
                valArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f,
                                      std::min (anchorAngle, angle), std::max (anchorAngle, angle), true);
                g.setColour (activeCol);
                g.strokePath (valArc, juce::PathStrokeType (std::max (1.8f, 4.0f * scale),
                                                            juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));
            }

            // 4. Drop shadow + rim + bevel + face (with Brown/Black LF cap)
            {
                const float shR = arcR * 0.97f;
                const auto shC = centre.translated (0.0f, 3.0f * scale);
                juce::ColourGradient shGrad (shadeCol.withAlpha (0.85f), shC.x, shC.y,
                                             shadeCol.withAlpha (0.0f), shC.x + shR, shC.y, true);
                g.setGradientFill (shGrad);
                g.fillEllipse (shC.x - shR, shC.y - shR, shR * 2.0f, shR * 2.0f);
            }

            const float rimR = arcR * 0.91f;
            g.setColour (shadeCol);
            g.fillEllipse (centre.x - rimR, centre.y - rimR, rimR * 2.0f, rimR * 2.0f);

            const float bevR = arcR * 0.87f;
            {
                juce::ColourGradient bevGrad (dialCol.interpolatedWith (colour::text, lk.dark ? 0.36f : 0.15f),
                                              centre.x, centre.y - bevR,
                                              dialCol.interpolatedWith (shadeCol, 0.62f),
                                              centre.x, centre.y + bevR, false);
                g.setGradientFill (bevGrad);
                g.fillEllipse (centre.x - bevR, centre.y - bevR, bevR * 2.0f, bevR * 2.0f);
            }

            const float midR = arcR * 0.82f;
            g.setColour (dialCol);
            g.fillEllipse (centre.x - midR, centre.y - midR, midR * 2.0f, midR * 2.0f);

            const float faceR = arcR * 0.77f;
            const juce::Colour lfCap = owner.lfCapColour();
            if (isLfCap)
            {
                juce::ColourGradient capGrad (lfCap.brighter (0.14f), centre.x - faceR * 0.15f, centre.y - faceR * 0.35f,
                                              lfCap.darker (0.28f), centre.x + faceR, centre.y + faceR, true);
                g.setGradientFill (capGrad);
                g.fillEllipse (centre.x - faceR, centre.y - faceR, faceR * 2.0f, faceR * 2.0f);
            }
            else
            {
                juce::ColourGradient faceGrad (dialCol.interpolatedWith (colour::text, lk.dark ? 0.14f : 0.06f),
                                               centre.x - faceR * 0.10f, centre.y - faceR * 0.35f,
                                               dialCol.interpolatedWith (shadeCol, 0.42f),
                                               centre.x + faceR, centre.y + faceR, true);
                g.setGradientFill (faceGrad);
                g.fillEllipse (centre.x - faceR, centre.y - faceR, faceR * 2.0f, faceR * 2.0f);
            }
            g.setColour (shadeCol);
            g.drawEllipse (centre.x - faceR, centre.y - faceR, faceR * 2.0f, faceR * 2.0f, std::max (0.6f, 0.82f * scale));

            const float innerRimR = arcR * 0.73f;
            g.setColour (dialCol.interpolatedWith (colour::text, 0.16f));
            g.drawEllipse (centre.x - innerRimR, centre.y - innerRimR, innerRimR * 2.0f, innerRimR * 2.0f, std::max (0.6f, 0.85f * scale));

            if (! compact)
            {
                g.setColour (dialCol.interpolatedWith (colour::text, 0.14f).withAlpha (0.55f));
                for (int j = 0; j < 7; ++j)
                {
                    const float gr = arcR * (0.22f + 0.065f * static_cast<float> (j));
                    g.drawEllipse (centre.x - gr, centre.y - gr, gr * 2.0f, gr * 2.0f, std::max (0.25f, 0.28f * scale));
                }
            }

            // 5. High-contrast pointer line + arc tip dot
            const auto pShadow1 = polarPoint (centre, arcR * 0.18f, angle);
            const auto pShadow2 = polarPoint (centre, arcR * 0.72f, angle);
            g.setColour (shadeCol);
            g.drawLine (pShadow1.x, pShadow1.y, pShadow2.x, pShadow2.y, std::max (2.0f, 4.1f * scale));

            const auto pLine1 = polarPoint (centre, arcR * 0.24f, angle);
            const auto pLine2 = polarPoint (centre, arcR * 0.68f, angle);
            const juce::Colour ptrCol = isLfCap
                ? textOnColour (lfCap)
                : (enabled ? colour::text : colour::textDim);
            g.setColour (ptrCol);
            g.drawLine (pLine1.x, pLine1.y, pLine2.x, pLine2.y, std::max (1.4f, 2.9f * scale));

            const auto tip = polarPoint (centre, arcR, angle);
            const float tipR = std::max (1.6f, 2.85f * scale);
            g.setColour (activeCol);
            g.fillEllipse (tip.x - tipR, tip.y - tipR, tipR * 2.0f, tipR * 2.0f);
            g.setColour (shadeCol);
            g.drawEllipse (tip.x - tipR, tip.y - tipR, tipR * 2.0f, tipR * 2.0f, std::max (0.7f, 1.15f * scale));

            if (s.hasKeyboardFocus (false))
            {
                const float fR = arcR + 6.5f * scale;
                g.setColour (colour::accent);
                g.drawEllipse (centre.x - fR, centre.y - fR, fR * 2.0f, fR * 2.0f, 1.6f);
            }
        }

        MrSolidEqView& owner;
    };

    // =========================================================================
    // Clickable & Keyboard-Editable Inset Value Readout Pill
    // =========================================================================
    struct MrSolidEqView::ValueReadout final : public juce::Component,
                                               public juce::SettableTooltipClient
    {
        ValueReadout (MrSolidEqView& o, int idx, float wLogical)
            : owner (o), paramIndex (idx), logicalW (wLogical)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::IBeamCursor);
            const auto& sp = dsp::mrSolidEq::specs()[static_cast<size_t> (idx)];
            setTitle (juce::String (sp.name) + " value");
            setTooltip ("Click or press Enter to type " + juce::String (sp.name) + " directly");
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
            if (inlineEditor != nullptr && inlineEditor->isVisible())
                return;

            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = std::min (r.getWidth() / std::max (1.0f, logicalW), r.getHeight() / 20.0f);
            const float rad = std::clamp (5.0f * s, 2.5f, 9.0f);
            const bool focused = hasKeyboardFocus (false);
            const bool enabled = owner.isParamVisuallyEnabled (paramIndex);
            const bool compact = owner.currentScale() < 0.70f;

            g.setColour (colour::canvas);
            g.fillRoundedRectangle (r, rad);
            g.setColour (focused ? colour::accent : (hovered ? controlStroke() : cardHairline()));
            g.drawRoundedRectangle (r, rad, focused ? 1.5f : 1.0f);

            const juce::Colour valCol = enabled
                ? owner.semanticColourForParam (paramIndex).interpolatedWith (colour::text, currentLook().dark ? 0.20f : 0.48f)
                : colour::text.interpolatedWith (colour::textDim, 0.61f);
            g.setColour (valCol);
            const float baseFont = compact ? 14.0f : 12.2f;
            g.setFont (monoFont (std::clamp (baseFont * s, 7.5f, 30.0f)));
            g.drawFittedText (text, getLocalBounds().reduced (2, 0), juce::Justification::centred, 1, 0.70f);
        }

        void resized() override
        {
            if (inlineEditor != nullptr)
                inlineEditor->setBounds (getLocalBounds().reduced (2, 1));
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            if (const int b = bandForParam (paramIndex); b >= 0)
                owner.setSelectedBand (b);
            beginEdit();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                beginEdit();
                return true;
            }
            const bool fine = k.getModifiers().isShiftDown();
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                owner.stepParamByKey (paramIndex, 1, fine);
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.stepParamByKey (paramIndex, -1, fine);
                return true;
            }
            return false;
        }

        void beginEdit()
        {
            if (inlineEditor == nullptr)
            {
                inlineEditor = std::make_unique<juce::TextEditor>();
                inlineEditor->setJustification (juce::Justification::centred);
                inlineEditor->setSelectAllWhenFocused (true);
                inlineEditor->onReturnKey = [this]
                {
                    owner.commitValueText (paramIndex, inlineEditor->getText());
                    dismissEditor();
                };
                inlineEditor->onEscapeKey = [this] { dismissEditor(); };
                inlineEditor->onFocusLost = [this]
                {
                    if (inlineEditor != nullptr && inlineEditor->isVisible())
                    {
                        owner.commitValueText (paramIndex, inlineEditor->getText());
                        dismissEditor();
                    }
                };
                addAndMakeVisible (*inlineEditor);
            }

            const float s = std::max (0.5f, owner.currentScale());
            inlineEditor->setFont (monoFont (std::clamp (12.0f * s, 8.5f, 18.0f)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, colour::canvas);
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
            inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
            inlineEditor->setBounds (getLocalBounds().reduced (2, 1));

            const float cur = owner.cachedParams[static_cast<size_t> (paramIndex)];
            juce::String initial;
            if (isFreqParam (paramIndex))
                initial = juce::String (juce::roundToInt (cur));
            else if (isQParam (paramIndex))
                initial = juce::String (cur, 2);
            else
                initial = juce::String (cur, 1);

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

        MrSolidEqView& owner;
        int paramIndex = 0;
        float logicalW = 75.0f;
        bool hovered = false;
        juce::String text;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // =========================================================================
    // Tactile Segmented Strip (Brown / Black curve & Spectrum Off / Pre / Post)
    // =========================================================================
    struct MrSolidEqView::SegmentedStrip final : public juce::Component,
                                                 public juce::SettableTooltipClient
    {
        SegmentedStrip (MrSolidEqView& o, std::vector<juce::String> labels, bool accentActive, const juce::String& accessibleName)
            : owner (o), items (std::move (labels)), useAccentFill (accentActive)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (accessibleName);
        }

        std::function<void (int)> onSelect;

        void setSelectedIndex (int idx)
        {
            if (selected != idx)
            {
                selected = idx;
                repaint();
            }
        }

        [[nodiscard]] int selectedIndex() const noexcept { return selected; }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = std::max (0.5f, owner.currentScale());
            const bool compact = s < 0.70f;
            const float rad = std::clamp (7.0f * s, 3.5f, 12.0f);

            g.setColour (colour::canvas);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : controlStroke());
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.5f : 1.0f);

            const int count = static_cast<int> (items.size());
            if (count <= 0)
                return;

            const float pad = std::max (1.5f, 3.0f * s);
            const float segW = (r.getWidth() - pad * 2.0f) / static_cast<float> (count);
            const float segH = std::max (4.0f, r.getHeight() - pad * 2.0f);
            const float innerRad = std::clamp (5.0f * s, 2.5f, 9.0f);

            for (int i = 0; i < count; ++i)
            {
                const juce::Rectangle<float> seg (r.getX() + pad + static_cast<float> (i) * segW,
                                                  r.getY() + pad, segW, segH);
                const bool isSel = (i == selected);
                if (isSel)
                {
                    if (useAccentFill)
                    {
                        g.setColour (colour::accent);
                        g.fillRoundedRectangle (seg, innerRad);
                    }
                    else
                    {
                        g.setColour (colour::control);
                        g.fillRoundedRectangle (seg, innerRad);
                        g.setColour (colour::lineStrong);
                        g.drawRoundedRectangle (seg.reduced (0.4f), innerRad, 1.0f);
                    }
                }
                else if (i == hoveredIdx)
                {
                    g.setColour (colour::accent.withAlpha (0.09f));
                    g.fillRoundedRectangle (seg, innerRad);
                }

                juce::Colour textCol;
                if (isSel)
                {
                    textCol = useAccentFill
                        ? textOnColour (colour::accent)
                        : colour::accent.interpolatedWith (colour::text, currentLook().dark ? 0.20f : 0.48f);
                }
                else
                {
                    textCol = useAccentFill ? colour::text : colour::textDim;
                }

                g.setColour (textCol);
                const float fSize = compact ? (useAccentFill ? 15.0f : 14.0f) : (useAccentFill ? 13.0f : 12.4f);
                g.setFont (font (std::clamp (fSize * s, 7.5f, 30.0f), Weight::semibold));
                g.drawFittedText (items[static_cast<size_t> (i)], seg.toNearestInt(), juce::Justification::centred, 1, 0.72f);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int count = static_cast<int> (items.size());
            const int idx = count > 0 ? std::clamp (e.x * count / std::max (1, getWidth()), 0, count - 1) : -1;
            if (idx != hoveredIdx)
            {
                hoveredIdx = idx;
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoveredIdx != -1)
            {
                hoveredIdx = -1;
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() || items.empty())
                return;
            grabKeyboardFocus();
            const int count = static_cast<int> (items.size());
            const int idx = std::clamp (e.x * count / std::max (1, getWidth()), 0, count - 1);
            if (onSelect)
                onSelect (idx);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const int count = static_cast<int> (items.size());
            if (count <= 0)
                return false;
            if (k == juce::KeyPress::leftKey || k == juce::KeyPress::upKey)
            {
                if (onSelect)
                    onSelect ((selected + count - 1) % count);
                return true;
            }
            if (k == juce::KeyPress::rightKey || k == juce::KeyPress::downKey
                || k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                if (onSelect)
                    onSelect ((selected + 1) % count);
                return true;
            }
            return false;
        }

        MrSolidEqView& owner;
        std::vector<juce::String> items;
        bool useAccentFill = false;
        int selected = 0;
        int hoveredIdx = -1;
    };

    // =========================================================================
    // LF / HF Shelf-Bell Visual Shape Toggle Card (64 x 71 logical)
    // =========================================================================
    struct MrSolidEqView::ShapeToggleButton final : public juce::Button
    {
        ShapeToggleButton (MrSolidEqView& o, int b)
            : juce::Button (juce::String (kBandCodes[static_cast<size_t> (b)]) + " Shape"), owner (o), band (b)
        {
            setWantsKeyboardFocus (true);
            setClickingTogglesState (false);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (juce::String (kBandCodes[static_cast<size_t> (b)]) + " Shape");
            setTooltip ("Toggle " + juce::String (kBandCodes[static_cast<size_t> (b)]) + " band between Shelf and Bell mode (Space/Enter)");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = std::min (r.getWidth() / 64.0f, r.getHeight() / 71.0f);
            const float rad = std::clamp (7.0f * s, 3.5f, 12.0f);
            const bool bell = getToggleState();
            const bool compact = owner.currentScale() < 0.70f;
            const bool focused = hasKeyboardFocus (false);
            const juce::Colour bg = down ? colour::controlDown : (highlighted ? colour::controlHover : colour::control);
            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (focused ? colour::accent : controlStroke());
            g.drawRoundedRectangle (r, rad, focused ? 1.6f : 1.0f);

            const juce::Colour bandCol = owner.bandBaseColour (band);
            const juce::Colour textCol = owner.bandReadableColour (band);

            // Vector Shelf or Bell glyph centered around y = +21 logical from top of card (375 + 21 = 396)
            const float cx = r.getCentreX();
            const float cy = r.getY() + 21.0f * s;
            juce::Path icon;
            if (bell)
            {
                icon.startNewSubPath (cx - 21.0f * s, cy + 6.0f * s);
                icon.cubicTo (cx - 8.0f * s, cy + 6.0f * s, cx - 10.0f * s, cy - 7.0f * s, cx, cy - 7.0f * s);
                icon.cubicTo (cx + 10.0f * s, cy - 7.0f * s, cx + 8.0f * s, cy + 6.0f * s, cx + 21.0f * s, cy + 6.0f * s);
            }
            else if (band == 3)
            {
                // High shelf: rises left -> right
                icon.startNewSubPath (cx - 21.0f * s, cy + 6.0f * s);
                icon.lineTo (cx - 9.0f * s, cy + 6.0f * s);
                icon.cubicTo (cx, cy + 6.0f * s, cx - 2.0f * s, cy - 6.0f * s, cx + 9.0f * s, cy - 6.0f * s);
                icon.lineTo (cx + 21.0f * s, cy - 6.0f * s);
            }
            else
            {
                // Low shelf: elevated left -> drops right
                icon.startNewSubPath (cx - 21.0f * s, cy - 6.0f * s);
                icon.lineTo (cx - 9.0f * s, cy - 6.0f * s);
                icon.cubicTo (cx, cy - 6.0f * s, cx - 2.0f * s, cy + 6.0f * s, cx + 9.0f * s, cy + 6.0f * s);
                icon.lineTo (cx + 21.0f * s, cy + 6.0f * s);
            }
            g.setColour (bandCol);
            g.strokePath (icon, juce::PathStrokeType (std::max (1.4f, 2.35f * s),
                                                      juce::PathStrokeType::curved,
                                                      juce::PathStrokeType::rounded));

            g.setColour (textCol);
            g.setFont (font (std::clamp ((compact ? 14.5f : 12.8f) * s, 7.5f, 28.0f), Weight::semibold));
            const auto labelRect = juce::Rectangle<float> (r.getX(), r.getBottom() - 24.0f * s, r.getWidth(), 20.0f * s);
            g.drawFittedText (bell ? "Bell" : "Shelf", labelRect.toNearestInt(), juce::Justification::centred, 1, 0.75f);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                triggerClick();
                return true;
            }
            return juce::Button::keyPressed (k);
        }

        MrSolidEqView& owner;
        int band = 0;
    };

    // =========================================================================
    // Mr 1x / 4x Oversampling Strip Button (751, 275, 186x28 logical)
    // =========================================================================
    struct MrSolidEqView::MrOsStripButton final : public juce::Button
    {
        explicit MrOsStripButton (MrSolidEqView& o) : juce::Button ("Mr Oversampling"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setClickingTogglesState (false);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Mr oversampling 1x / 4x");
            setTooltip ("Mr Oversampling: toggles 1x (0 smp latency) or 4x OS (16 smp APDC latency reported to host delay compensation, reducing Nyquist HF cramping and drive aliasing).");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = std::min (r.getWidth() / 186.0f, r.getHeight() / 28.0f);
            const float rad = std::clamp (6.0f * s, 3.0f, 11.0f);
            const bool is4x = owner.isOversample4x();
            const bool compact = owner.currentScale() < 0.70f;
            const bool focused = hasKeyboardFocus (false);

            const juce::Colour bg = is4x
                ? colour::raised.interpolatedWith (colour::danger, down ? 0.24f : (highlighted ? 0.19f : 0.13f))
                : (down ? colour::controlDown : (highlighted ? colour::controlHover : colour::control));
            const juce::Colour border = focused ? colour::accent : (is4x ? colour::danger : controlStroke());

            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (border);
            g.drawRoundedRectangle (r, rad, (focused || is4x) ? 1.25f : 1.0f);

            const juce::Colour mrCol = is4x
                ? colour::danger.interpolatedWith (colour::text, currentLook().dark ? 0.20f : 0.45f)
                : colour::text;

            const auto mrRect = juce::Rectangle<float> (r.getX() + 9.0f * s, r.getY(), 30.0f * s, r.getHeight());
            g.setColour (mrCol);
            g.setFont (font (std::clamp ((compact ? 15.5f : 14.0f) * s, 8.0f, 30.0f), Weight::semibold));
            g.drawFittedText ("Mr", mrRect.toNearestInt(), juce::Justification::centredLeft, 1, 0.75f);

            const juce::String osText = (is4x ? "4" : "1") + utf8Times() + " OS";
            const auto osRect = juce::Rectangle<float> (r.getX() + 40.0f * s, r.getY(), 68.0f * s, r.getHeight());
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((compact ? 14.5f : 12.7f) * s, 7.5f, 28.0f), Weight::semibold));
            g.drawFittedText (osText, osRect.toNearestInt(), juce::Justification::centredLeft, 1, 0.75f);

            const juce::String smpText = juce::String (owner.reportedLatencySamples()) + " smp";
            const auto smpRect = juce::Rectangle<float> (r.getRight() - 72.0f * s, r.getY(), 64.0f * s, r.getHeight());
            g.setColour (colour::textDim);
            g.setFont (monoFont (std::clamp ((compact ? 13.5f : 12.0f) * s, 7.0f, 26.0f)));
            g.drawFittedText (smpText, smpRect.toNearestInt(), juce::Justification::centredRight, 1, 0.75f);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                triggerClick();
                return true;
            }
            return juce::Button::keyPressed (k);
        }

        MrSolidEqView& owner;
    };

    // =========================================================================
    // Numbered Draggable Graph Node Handle (1..4) - Keyboard + Pointer + Wheel
    // =========================================================================
    struct MrSolidEqView::NodeHandleButton final : public juce::Component,
                                                   public juce::SettableTooltipClient
    {
        NodeHandleButton (MrSolidEqView& o, int b) : owner (o), band (b)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
            refreshAccessibility();
        }

        void refreshAccessibility()
        {
            const int gIdx = bandGainParamIndex (band);
            const int fIdx = bandFreqParamIndex (band);
            const juce::String desc = juce::String (band + 1) + " " + kBandCodes[static_cast<size_t> (band)]
                + " " + utf8Middot() + " " + MrSolidEqView::formatFreq (owner.cachedParams[static_cast<size_t> (fIdx)])
                + " " + utf8Middot() + " " + MrSolidEqView::formatDb (owner.cachedParams[static_cast<size_t> (gIdx)]);
            setTitle (desc);
            setTooltip (desc + " | Drag to adjust Frequency/Gain (Shift fine), Wheel for Q, Double-click to zero gain, Arrows to step.");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const auto c = r.getCentre();
            const float s = std::min (r.getWidth(), r.getHeight()) / 28.0f;
            const bool sel = (owner.selectedBandIdx == band);
            const bool compact = owner.currentScale() < 0.70f;
            const bool focused = hasKeyboardFocus (false);
            const juce::Colour bandCol = owner.bypassed ? colour::textDim : owner.bandBaseColour (band);
            const juce::Colour readableCol = owner.bypassed ? colour::textDim : owner.bandReadableColour (band);

            if (sel || focused)
            {
                const float outerR = 13.0f * s;
                g.setColour (focused ? colour::accent : bandCol);
                g.drawEllipse (c.x - outerR, c.y - outerR, outerR * 2.0f, outerR * 2.0f,
                               std::max (1.0f, (focused ? 1.5f : 1.15f) * s));
            }

            const float nodeR = 10.2f * s;
            g.setColour (sel ? bandCol : colour::canvas);
            g.fillEllipse (c.x - nodeR, c.y - nodeR, nodeR * 2.0f, nodeR * 2.0f);
            g.setColour (bandCol);
            g.drawEllipse (c.x - nodeR, c.y - nodeR, nodeR * 2.0f, nodeR * 2.0f, std::max (1.2f, 2.0f * s));

            g.setColour (sel ? textOnColour (bandCol) : readableCol);
            g.setFont (font (std::clamp ((compact ? 14.5f : 12.7f) * s, 8.0f, 22.0f), Weight::semibold));
            g.drawFittedText (juce::String (band + 1), getLocalBounds(), juce::Justification::centred, 1, 0.8f);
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
            owner.setSelectedBand (band);
            const auto parentEv = e.getEventRelativeTo (&owner);
            owner.dragStartPixel = parentEv.position;
            owner.beginNodeDrag (band);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (owner.dragBand != band)
                return;
            const auto parentEv = e.getEventRelativeTo (&owner);
            const auto bg = owner.computeBodyGeom();
            const float fineDiv = e.mods.isShiftDown() ? 8.0f : 1.0f;
            const float dxLogical = (parentEv.position.x - owner.dragStartPixel.x) / (std::max (0.01f, bg.sx) * fineDiv);
            const float dyLogical = (owner.dragStartPixel.y - parentEv.position.y) / (std::max (0.01f, bg.sy) * fineDiv);
            const float nextFreq = owner.dragStartFreqHz * std::pow (1000.0f, dxLogical / kPlotWidth);
            const float nextGain = owner.dragStartGainDb + dyLogical / 4.0f;
            owner.updateNodeDrag (band, nextFreq, nextGain);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            owner.endNodeDrag (false);
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            owner.endNodeDrag (false);
            owner.resetNodeGain (band);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::abs (wheel.deltaY) < 1.0e-4f)
                return;
            owner.setSelectedBand (band);
            const int dir = wheel.deltaY > 0.0f ? 1 : -1;
            const bool fine = e.mods.isShiftDown();
            if (band == 1 || band == 2)
                owner.stepParamByKey (bandThirdParamIndex (band), dir, fine);
            else
                owner.stepParamByKey (bandGainParamIndex (band), dir, fine);
        }

        void focusLost (FocusChangeType) override
        {
            if (owner.dragBand == band)
                owner.endNodeDrag (false);
            repaint();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            owner.setSelectedBand (band);
            const bool fine = k.getModifiers().isShiftDown();
            if (k == juce::KeyPress::leftKey)  { owner.stepParamByKey (bandFreqParamIndex (band), -1, fine); return true; }
            if (k == juce::KeyPress::rightKey) { owner.stepParamByKey (bandFreqParamIndex (band),  1, fine); return true; }
            if (k == juce::KeyPress::upKey)    { owner.stepParamByKey (bandGainParamIndex (band),  1, fine); return true; }
            if (k == juce::KeyPress::downKey)  { owner.stepParamByKey (bandGainParamIndex (band), -1, fine); return true; }
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (auto* ro = owner.readouts[static_cast<size_t> (bandGainParamIndex (band))].get())
                    ro->beginEdit();
                return true;
            }
            if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)
            {
                owner.resetNodeGain (band);
                return true;
            }
            return false;
        }

        MrSolidEqView& owner;
        int band = 0;
    };

    // =========================================================================
    // Default Scale Persistence
    // =========================================================================
    float MrSolidEqView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrSolidEqDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrSolidEqView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrSolidEqDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrSolidEqView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrSolidEqDefaultScale);
        props.saveIfNeeded();
    }

    // =========================================================================
    // Pure Static Math, Mapping & Formatting Helpers
    // =========================================================================
    float MrSolidEqView::freqToLogicalX (float hz) noexcept
    {
        const float safe = std::clamp (std::isfinite (hz) ? hz : 1000.0f, kMinPlotHz, kMaxPlotHz);
        return kPlotLeft + kPlotWidth * std::log10 (safe / kMinPlotHz) / 3.0f;
    }

    float MrSolidEqView::logicalXToFreq (float logicalX) noexcept
    {
        const float norm = std::clamp ((logicalX - kPlotLeft) / kPlotWidth, 0.0f, 1.0f);
        return kMinPlotHz * std::pow (1000.0f, norm);
    }

    float MrSolidEqView::gainToLogicalY (float gainDb) noexcept
    {
        const float safe = std::clamp (std::isfinite (gainDb) ? gainDb : 0.0f, -kDbRange, kDbRange);
        return kPlotZeroY - safe * 4.0f;
    }

    float MrSolidEqView::logicalYToGain (float logicalY) noexcept
    {
        return std::clamp ((kPlotZeroY - logicalY) / 4.0f, -kDbRange, kDbRange);
    }

    bool MrSolidEqView::isHpfOff (float hpfHz) noexcept
    {
        return ! std::isfinite (hpfHz) || hpfHz <= 20.5f;
    }

    bool MrSolidEqView::isLpfOff (float lpfHz, double effectiveSampleRate) noexcept
    {
        const double sr = (std::isfinite (effectiveSampleRate) && effectiveSampleRate >= 8000.0) ? effectiveSampleRate : 48000.0;
        return ! std::isfinite (lpfHz) || lpfHz >= 19900.0f || static_cast<double> (lpfHz) >= sr * 0.45;
    }

    double MrSolidEqView::computeEqResponseDb (double freqHz,
                                               const std::array<float, numParams>& p,
                                               double hostSampleRate,
                                               int onlyBand) noexcept
    {
        const double baseSr = (std::isfinite (hostSampleRate) && hostSampleRate >= 8000.0) ? hostSampleRate : 48000.0;
        const bool useOs = p[dsp::mrSolidEq::oversampleIndex] >= 0.5f;
        const double sr = useOs ? baseSr * 4.0 : baseSr;
        const double nyqSafe = sr * 0.45;
        const double fEval = std::clamp (std::isfinite (freqHz) ? freqHz : 1000.0, 1.0, sr * 0.499);

        const double w = 2.0 * std::numbers::pi * fEval / sr;
        const double c = std::cos (w);
        const double s = std::sin (w);
        const double cc = std::cos (2.0 * w);
        const double ss = std::sin (2.0 * w);

        const bool blackMode = p[dsp::mrSolidEq::modeIndex] >= 0.5f;
        double totalDb = 0.0;

        if (onlyBand == -1)
        {
            if (p[dsp::mrSolidEq::hpfIndex] > 20.5f)
            {
                const double fc = std::min (static_cast<double> (p[dsp::mrSolidEq::hpfIndex]), nyqSafe);
                totalDb += sectionMagnitudeDb (makeOnePoleHpf (sr, fc), c, s, cc, ss);
                totalDb += sectionMagnitudeDb (makeHighPass (sr, fc, 1.0), c, s, cc, ss);
            }
            if (p[dsp::mrSolidEq::lpfIndex] < 19900.0f && static_cast<double> (p[dsp::mrSolidEq::lpfIndex]) < nyqSafe)
            {
                const double fc = std::min (static_cast<double> (p[dsp::mrSolidEq::lpfIndex]), nyqSafe);
                totalDb += sectionMagnitudeDb (makeLowPass (sr, fc, 0.7071), c, s, cc, ss);
            }
        }

        auto propQ = [blackMode] (double baseQ, double gainDb) noexcept -> double
        {
            const double absG = std::fabs (gainDb);
            const double mult = blackMode ? (1.05 + 0.085 * absG) : (0.78 + 0.045 * absG);
            return std::clamp (baseQ * mult, 0.35, 9.0);
        };

        for (int b = 0; b < numBands; ++b)
        {
            if (onlyBand != -1 && b != onlyBand)
                continue;
            const double gain = static_cast<double> (p[static_cast<size_t> (bandGainParamIndex (b))]);
            if (std::fabs (gain) <= 1.0e-4)
                continue;

            const double freq = static_cast<double> (p[static_cast<size_t> (bandFreqParamIndex (b))]);
            const double third = static_cast<double> (p[static_cast<size_t> (bandThirdParamIndex (b))]);
            if (b == 0)
            {
                if (third >= 0.5)
                {
                    const double q = blackMode ? (1.15 + 0.05 * std::fabs (gain)) : (0.72 + 0.025 * std::fabs (gain));
                    totalDb += sectionMagnitudeDb (makePeak (sr, std::min (freq, nyqSafe), q, gain), c, s, cc, ss);
                }
                else
                {
                    const double fc = std::min (freq * (blackMode ? 0.94 : 1.08), nyqSafe);
                    totalDb += sectionMagnitudeDb (makeLowShelf (sr, fc, gain), c, s, cc, ss);
                }
            }
            else if (b == 1 || b == 2)
            {
                const double q = propQ (third, gain);
                totalDb += sectionMagnitudeDb (makePeak (sr, std::min (freq, nyqSafe), q, gain), c, s, cc, ss);
            }
            else
            {
                if (third >= 0.5)
                {
                    const double q = blackMode ? (1.15 + 0.05 * std::fabs (gain)) : (0.72 + 0.025 * std::fabs (gain));
                    totalDb += sectionMagnitudeDb (makePeak (sr, std::min (freq, nyqSafe), q, gain), c, s, cc, ss);
                }
                else
                {
                    const double fc = std::min (freq * (blackMode ? 1.06 : 0.94), nyqSafe);
                    totalDb += sectionMagnitudeDb (makeHighShelf (sr, fc, gain), c, s, cc, ss);
                }
            }
        }

        return std::isfinite (totalDb) ? totalDb : 0.0;
    }

    std::array<MrSolidEqView::NodeLayout, MrSolidEqView::numBands>
    MrSolidEqView::computeNodeLayouts (const std::array<float, numParams>& params, double hostSampleRate) noexcept
    {
        std::array<NodeLayout, numBands> out {};
        for (int b = 0; b < numBands; ++b)
        {
            const float f = params[static_cast<size_t> (bandFreqParamIndex (b))];
            const float g = params[static_cast<size_t> (bandGainParamIndex (b))];
            const float trueX = freqToLogicalX (f);
            const float drawY = gainToLogicalY (g);
            const float curveY = gainToLogicalY (static_cast<float> (computeEqResponseDb (f, params, hostSampleRate, -1)));

            float drawX = trueX;
            for (int k = 0; k < 20; ++k)
            {
                const int step = (k + 1) / 2;
                const float candX = (k == 0) ? trueX : (trueX + ((k % 2 != 0) ? 1.0f : -1.0f) * static_cast<float> (step) * 30.0f);
                if (candX < 57.0f || candX > 641.0f)
                    continue;
                bool collides = false;
                for (int prev = 0; prev < b; ++prev)
                {
                    if (std::abs (out[static_cast<size_t> (prev)].drawX - candX) < 29.0f
                        && std::abs (out[static_cast<size_t> (prev)].drawY - drawY) < 29.0f)
                    {
                        collides = true;
                        break;
                    }
                }
                if (! collides)
                {
                    drawX = candX;
                    break;
                }
            }
            out[static_cast<size_t> (b)] = { trueX, drawX, drawY, curveY };
        }
        return out;
    }

    juce::String MrSolidEqView::formatFreq (float hz)
    {
        const float safe = std::isfinite (hz) ? std::max (1.0f, hz) : 80.0f;
        if (safe < 999.5f)
            return juce::String (juce::roundToInt (safe)) + " Hz";
        const double khz = static_cast<double> (safe) * 0.001;
        juce::String s (khz, 2);
        while (s.containsChar ('.') && (s.endsWithChar ('0') || s.endsWithChar ('.')))
            s = s.dropLastCharacters (1);
        return s + " kHz";
    }

    juce::String MrSolidEqView::formatDb (float db)
    {
        const float safe = std::isfinite (db) ? db : 0.0f;
        if (std::fabs (safe) < 0.005f)
            return "0.0 dB";
        const float scaled10 = safe * 10.0f;
        const int dec = (std::fabs (scaled10 - std::round (scaled10)) < 0.05f) ? 1 : 2;
        return (safe > 0.0f ? "+" : "") + juce::String (safe, dec) + " dB";
    }

    juce::String MrSolidEqView::formatQ (float q)
    {
        const float safe = std::isfinite (q) ? q : 1.2f;
        return juce::String (safe, 2);
    }

    juce::String MrSolidEqView::formatParamValue (int paramIndex, float value, double effectiveSampleRate)
    {
        if (paramIndex == dsp::mrSolidEq::modeIndex)
            return value >= 0.5f ? "Black" : "Brown";
        if (paramIndex == dsp::mrSolidEq::lfBellIndex || paramIndex == dsp::mrSolidEq::hfBellIndex)
            return value >= 0.5f ? "Bell" : "Shelf";
        if (paramIndex == dsp::mrSolidEq::oversampleIndex)
            return (value >= 0.5f ? "4" : "1") + utf8Times();
        if (paramIndex == dsp::mrSolidEq::hpfIndex && isHpfOff (value))
            return "Off";
        if (paramIndex == dsp::mrSolidEq::lpfIndex && isLpfOff (value, effectiveSampleRate))
            return "Off";
        if (isFreqParam (paramIndex))
            return formatFreq (value);
        if (isQParam (paramIndex))
            return formatQ (value);
        return formatDb (value);
    }

    // =========================================================================
    // Constructor & Destructor
    // =========================================================================
    MrSolidEqView::MrSolidEqView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        cachedParams = kParamDefaults;

        knobLnf = std::make_unique<KnobLookAndFeel> (*this);

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrSolidEq, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float sc) { MrSolidEqView::saveDefaultScale (sc); };
        chrome->onResetDefaultScale = [this]
        {
            MrSolidEqView::resetDefaultScale();
            if (onScaleRequested)
                onScaleRequested (MrSolidEqView::defaultScale);
        };
        chrome->attachToHost();

        // Curve mode selector (Brown / Black)
        curveToggle = std::make_unique<SegmentedStrip> (*this, std::vector<juce::String> { "Brown", "Black" }, true, "Console EQ curve mode");
        curveToggle->setTooltip ("Brown: broad musical proportional-Q curves and shelves. Black: tighter surgical proportional-Q curves.");
        curveToggle->onSelect = [this] (int idx) { setCurveMode (idx > 0); };
        addAndMakeVisible (*curveToggle);

        // Spectrum overlay selector (Off / Pre / Post)
        spectrumToggle = std::make_unique<SegmentedStrip> (*this, std::vector<juce::String> { "Off", "Pre", "Post" }, false, "Channel spectrum overlay");
        spectrumToggle->setTooltip ("Spectrum overlay: Off stops analysis; Pre taps the mixer channel mono signal before effects; Post taps the mixer channel mono signal after downstream inserts and fader (not an isolated insert measurement).");
        spectrumToggle->onSelect = [this] (int idx)
        {
            setSpectrumMode (static_cast<SpectrumMode> (std::clamp (idx, 0, 2)));
        };
        addAndMakeVisible (*spectrumToggle);

        // Mr 1x/4x oversampling strip
        mrOsButton = std::make_unique<MrOsStripButton> (*this);
        mrOsButton->onClick = [this] { toggleOversample(); };
        addAndMakeVisible (*mrOsButton);

        // Outer band Shape cards
        lfShapeButton = std::make_unique<ShapeToggleButton> (*this, 0);
        lfShapeButton->onClick = [this] { toggleBandShape (0); };
        addAndMakeVisible (*lfShapeButton);

        hfShapeButton = std::make_unique<ShapeToggleButton> (*this, 3);
        hfShapeButton->onClick = [this] { toggleBandShape (3); };
        addAndMakeVisible (*hfShapeButton);

        // Logarithmic skew matching DSP paramSpecs
        hpfKnob.setSkewFactorFromMidPoint (std::sqrt (20.0 * 350.0));
        lpfKnob.setSkewFactorFromMidPoint (std::sqrt (3000.0 * 20000.0));
        lfFreqKnob.setSkewFactorFromMidPoint (std::sqrt (30.0 * 450.0));
        lmfFreqKnob.setSkewFactorFromMidPoint (std::sqrt (200.0 * 2500.0));
        lmfQKnob.setSkewFactorFromMidPoint (std::sqrt (0.4 * 4.0));
        hmfFreqKnob.setSkewFactorFromMidPoint (std::sqrt (600.0 * 7000.0));
        hmfQKnob.setSkewFactorFromMidPoint (std::sqrt (0.4 * 4.0));
        hfFreqKnob.setSkewFactorFromMidPoint (std::sqrt (1500.0 * 16000.0));

        hpfKnob.setTooltip ("18 dB/oct console high-pass filter (20 Hz = Off up to 350 Hz). Drag vertically, Shift fine, double-click to reset.");
        lpfKnob.setTooltip ("12 dB/oct console low-pass filter (3 kHz to 20 kHz = Off). Drag vertically, Shift fine, double-click to reset.");
        driveKnob.setTooltip ("Gain-compensated console analog input drive (0 to +18 dB). Excluded from the linear EQ curve.");
        outputKnob.setTooltip ("Clean output trim (-18 to +18 dB). Excluded from the linear EQ curve.");
        lfFreqKnob.setTooltip ("LF Band frequency (30 to 450 Hz)");
        lfGainKnob.setTooltip ("LF Band gain (-15 to +15 dB)");
        lmfFreqKnob.setTooltip ("LMF Band frequency (200 to 2500 Hz)");
        lmfGainKnob.setTooltip ("LMF Band gain (-15 to +15 dB)");
        lmfQKnob.setTooltip ("LMF Band Q factor (0.40 to 4.00)");
        hmfFreqKnob.setTooltip ("HMF Band frequency (600 to 7000 Hz)");
        hmfGainKnob.setTooltip ("HMF Band gain (-15 to +15 dB)");
        hmfQKnob.setTooltip ("HMF Band Q factor (0.40 to 4.00)");
        hfFreqKnob.setTooltip ("HF Band frequency (1.5 to 16 kHz)");
        hfGainKnob.setTooltip ("HF Band gain (-15 to +15 dB)");

        wireKnob (hpfKnob,     dsp::mrSolidEq::hpfIndex);
        wireKnob (lpfKnob,     dsp::mrSolidEq::lpfIndex);
        wireKnob (driveKnob,   dsp::mrSolidEq::driveIndex);
        wireKnob (outputKnob,  dsp::mrSolidEq::outputIndex);
        wireKnob (lfGainKnob,  dsp::mrSolidEq::lfGainIndex);
        wireKnob (lfFreqKnob,  dsp::mrSolidEq::lfFreqIndex);
        wireKnob (lmfGainKnob, dsp::mrSolidEq::lmfGainIndex);
        wireKnob (lmfFreqKnob, dsp::mrSolidEq::lmfFreqIndex);
        wireKnob (lmfQKnob,    dsp::mrSolidEq::lmfQIndex);
        wireKnob (hmfGainKnob, dsp::mrSolidEq::hmfGainIndex);
        wireKnob (hmfFreqKnob, dsp::mrSolidEq::hmfFreqIndex);
        wireKnob (hmfQKnob,    dsp::mrSolidEq::hmfQIndex);
        wireKnob (hfGainKnob,  dsp::mrSolidEq::hfGainIndex);
        wireKnob (hfFreqKnob,  dsp::mrSolidEq::hfFreqIndex);

        // Inline editable value readouts under all 14 knobs
        for (int i = 0; i < numParams; ++i)
        {
            if (! isContinuousParam (i))
                continue;
            const float w = (i == dsp::mrSolidEq::hpfIndex || i == dsp::mrSolidEq::lpfIndex
                             || i == dsp::mrSolidEq::driveIndex || i == dsp::mrSolidEq::outputIndex)
                ? 85.0f
                : (isQParam (i) ? 62.0f : 75.0f);
            readouts[static_cast<size_t> (i)] = std::make_unique<ValueReadout> (*this, i, w);
            addAndMakeVisible (*readouts[static_cast<size_t> (i)]);
        }

        // Four numbered draggable handles over the plot
        for (int b = 0; b < numBands; ++b)
        {
            nodeHandles[static_cast<size_t> (b)] = std::make_unique<NodeHandleButton> (*this, b);
            addAndMakeVisible (*nodeHandles[static_cast<size_t> (b)]);
        }

        setSize (baseWidth, baseHeight);
        studio.addListener (this);
        refresh();
        updateTimerState();
    }

    MrSolidEqView::~MrSolidEqView()
    {
        closeActiveDragGesture (false);
        stopTimer();
        releaseOwnedSpectrumChannel();
        studio.removeListener (this);
        for (int i = 0; i < numParams; ++i)
            if (auto* k = knobForParam (i))
                k->setLookAndFeel (nullptr);
    }

    // =========================================================================
    // Chrome, State & Test Inspection Helpers
    // =========================================================================
    void MrSolidEqView::setControlsDrawerOpen (bool open)
    {
        if (chrome != nullptr)
            chrome->setControlsDrawerOpen (open);
    }

    bool MrSolidEqView::isControlsDrawerOpen() const noexcept
    {
        return chrome != nullptr && chrome->isControlsDrawerOpen();
    }

    int MrSolidEqView::controlsDrawerParamCount() const noexcept
    {
        return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0;
    }

    juce::String MrSolidEqView::currentPresetLabel() const
    {
        return chrome != nullptr ? chrome->currentPresetLabel() : juce::String();
    }

    void MrSolidEqView::selectBank (int bankIndex)
    {
        if (chrome != nullptr)
            chrome->selectBank (bankIndex);
    }

    void MrSolidEqView::copyActiveBankToOther()
    {
        if (chrome != nullptr)
            chrome->copyActiveBankToOther();
    }

    void MrSolidEqView::restoreActiveBankToPreset()
    {
        if (chrome != nullptr)
            chrome->restoreActiveBankToPreset();
    }

    void MrSolidEqView::setSelectedBand (int band)
    {
        const int clamped = std::clamp (band, 0, numBands - 1);
        if (selectedBandIdx != clamped)
        {
            selectedBandIdx = clamped;
            invalidateCurveCache();
            for (auto& h : nodeHandles)
                if (h != nullptr)
                    h->repaint();
            repaint();
        }
    }

    void MrSolidEqView::setSpectrumMode (SpectrumMode mode)
    {
        if (currentSpectrumMode == mode)
            return;
        currentSpectrumMode = mode;
        if (spectrumToggle != nullptr)
            spectrumToggle->setSelectedIndex (static_cast<int> (mode));
        if (mode == SpectrumMode::off)
        {
            releaseOwnedSpectrumChannel();
            spectrumLevelsDb.clear();
            spectrumValid = false;
            spectrumBusyOtherChannel = false;
        }
        else
        {
            pollChannelSpectrum();
        }
        updateTimerState();
        repaint();
    }

    juce::String MrSolidEqView::spectrumStatusText() const
    {
        if (currentSpectrumMode == SpectrumMode::off)
            return "EQ";
        if (previewSpectrumDb.has_value())
            return currentSpectrumMode == SpectrumMode::pre ? "Pre" : "Post";
        if (spectrumBusyOtherChannel)
            return "Busy";
        if (! spectrumValid || spectrumLevelsDb.empty())
            return "Silent";
        return currentSpectrumMode == SpectrumMode::pre ? "Pre" : "Post";
    }

    void MrSolidEqView::setPreviewSpectrumPose (std::vector<float> levelsDb, std::optional<std::array<float, 2>> stereoPeaksDb)
    {
        previewSpectrumDb = std::move (levelsDb);
        previewStereoPeaks = stereoPeaksDb;
        spectrumLevelsDb = *previewSpectrumDb;
        spectrumValid = ! spectrumLevelsDb.empty();
        spectrumBusyOtherChannel = false;
        repaint();
    }

    void MrSolidEqView::clearPreviewSpectrumPose()
    {
        previewSpectrumDb.reset();
        previewStereoPeaks.reset();
        spectrumLevelsDb.clear();
        spectrumValid = false;
        repaint();
    }

    juce::Rectangle<int> MrSolidEqView::plotRectPixels() const noexcept
    {
        return computeBodyGeom().rect (kPlotLeft, kPlotTop, kPlotWidth, kPlotHeight);
    }

    juce::Rectangle<int> MrSolidEqView::nodeBoundsPixels (int band) const noexcept
    {
        if (band < 0 || band >= numBands || nodeHandles[static_cast<size_t> (band)] == nullptr)
            return {};
        return nodeHandles[static_cast<size_t> (band)]->getBounds();
    }

    juce::Rectangle<int> MrSolidEqView::readoutBoundsPixels (int paramIndex) const noexcept
    {
        if (paramIndex < 0 || paramIndex >= numParams || readouts[static_cast<size_t> (paramIndex)] == nullptr)
            return {};
        return readouts[static_cast<size_t> (paramIndex)]->getBounds();
    }

    // =========================================================================
    // Model Plumbing, Semantic Colours & Interaction Commits
    // =========================================================================
    double MrSolidEqView::hostSampleRate() const noexcept
    {
        const double sr = studio.player().sampleRateInUse();
        return (std::isfinite (sr) && sr >= 8000.0) ? sr : 48000.0;
    }

    double MrSolidEqView::effectiveSampleRate() const noexcept
    {
        return hostSampleRate() * (isOversample4x() ? 4.0 : 1.0);
    }

    model::Effect* MrSolidEqView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    const model::Effect* MrSolidEqView::effect() const
    {
        return studio.project().findEffect (effectId);
    }

    int MrSolidEqView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrSolidEqView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    ui::Knob* MrSolidEqView::knobForParam (int paramIndex) noexcept
    {
        switch (paramIndex)
        {
            case dsp::mrSolidEq::hpfIndex:     return &hpfKnob;
            case dsp::mrSolidEq::lpfIndex:     return &lpfKnob;
            case dsp::mrSolidEq::lfGainIndex:  return &lfGainKnob;
            case dsp::mrSolidEq::lfFreqIndex:  return &lfFreqKnob;
            case dsp::mrSolidEq::lmfGainIndex: return &lmfGainKnob;
            case dsp::mrSolidEq::lmfFreqIndex: return &lmfFreqKnob;
            case dsp::mrSolidEq::lmfQIndex:    return &lmfQKnob;
            case dsp::mrSolidEq::hmfGainIndex: return &hmfGainKnob;
            case dsp::mrSolidEq::hmfFreqIndex: return &hmfFreqKnob;
            case dsp::mrSolidEq::hmfQIndex:    return &hmfQKnob;
            case dsp::mrSolidEq::hfGainIndex:  return &hfGainKnob;
            case dsp::mrSolidEq::hfFreqIndex:  return &hfFreqKnob;
            case dsp::mrSolidEq::driveIndex:   return &driveKnob;
            case dsp::mrSolidEq::outputIndex:  return &outputKnob;
            default:                           return nullptr;
        }
    }

    const ui::Knob* MrSolidEqView::knobForParam (int paramIndex) const noexcept
    {
        return const_cast<MrSolidEqView*> (this)->knobForParam (paramIndex);
    }

    juce::Colour MrSolidEqView::bandBaseColour (int band) const noexcept
    {
        const bool dark = currentLook().dark;
        switch (band)
        {
            case 0:  return colour::band6.interpolatedWith (colour::danger, dark ? 0.28f : 0.25f);
            case 1:  return colour::band3;
            case 2:  return colour::band5;
            default: return colour::band7;
        }
    }

    juce::Colour MrSolidEqView::bandReadableColour (int band) const noexcept
    {
        const auto c = bandBaseColour (band);
        return c.interpolatedWith (colour::text, currentLook().dark ? 0.20f : 0.48f);
    }

    juce::Colour MrSolidEqView::lfCapColour() const noexcept
    {
        const bool dark = currentLook().dark;
        if (isBlackMode())
        {
            const auto base = dark ? colour::canvas.interpolatedWith (colour::textDim, 0.16f)
                                   : colour::text.interpolatedWith (colour::panel, 0.22f);
            return base;
        }
        return colour::band6.interpolatedWith (colour::danger, 0.38f).darker (dark ? 0.60f : 0.45f);
    }

    bool MrSolidEqView::isParamVisuallyEnabled (int) const noexcept
    {
        return ! bypassed;
    }

    juce::Colour MrSolidEqView::semanticColourForParam (int paramIndex) const noexcept
    {
        if (! isParamVisuallyEnabled (paramIndex))
            return colour::raised.interpolatedWith (colour::textDim, 0.69f);
        const int b = bandForParam (paramIndex);
        if (b >= 0)
            return bandBaseColour (b);
        return colour::accent;
    }

    void MrSolidEqView::wireKnob (ui::Knob& knob, int paramIndex)
    {
        const char* paramId = kParamIds[static_cast<size_t> (paramIndex)];
        knob.getProperties().set ("seParamIndex", paramIndex);
        knob.setLookAndFeel (knobLnf.get());
        knob.setRotaryParameters (juce::degreesToRadians (kKnobStartDeg),
                                  juce::degreesToRadians (kKnobEndDeg), true);

        knob.onDragStart = [this, paramId, paramIndex]
        {
            if (const int b = bandForParam (paramIndex); b >= 0)
                setSelectedBand (b);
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
            cachedParams[static_cast<size_t> (paramIndex)] = v;
            invalidateCurveCache();
            edit ([paramId, v] (model::Effect& e) { e.params[paramId] = v; }, false);
            if (auto* ro = readouts[static_cast<size_t> (paramIndex)].get())
                ro->setDisplayText (formatParamValue (paramIndex, v, effectiveSampleRate()));
            updateNodeHandleBounds();
            repaint();
        };
        addAndMakeVisible (knob);
    }

    void MrSolidEqView::commitParam (int paramIndex, float rawValue, bool withCheckpoint)
    {
        if (paramIndex < 0 || paramIndex >= numParams)
            return;

        const auto& sp = dsp::mrSolidEq::specs()[static_cast<size_t> (paramIndex)];
        float clamped = std::clamp (std::isfinite (rawValue) ? rawValue : sp.defaultValue, sp.min, sp.max);
        if (! isContinuousParam (paramIndex))
            clamped = clamped >= 0.5f ? 1.0f : 0.0f;

        const char* paramId = kParamIds[static_cast<size_t> (paramIndex)];
        const int ch = channel();
        if (withCheckpoint)
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, paramId, true);
        }

        cachedParams[static_cast<size_t> (paramIndex)] = clamped;
        if (auto* k = knobForParam (paramIndex))
            k->setValue (static_cast<double> (clamped), juce::dontSendNotification);

        invalidateCurveCache();
        edit ([paramId, clamped] (model::Effect& e) { e.params[paramId] = clamped; }, false);

        if (withCheckpoint)
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, paramId, false);

        refreshReadouts();
        updateNodeHandleBounds();
        repaint();
    }

    bool MrSolidEqView::commitValueText (int paramIndex, const juce::String& text)
    {
        if (paramIndex < 0 || paramIndex >= numParams)
            return false;

        if (! isContinuousParam (paramIndex))
        {
            const auto t = text.trim().toLowerCase();
            if (t == "black" || t == "bell" || t == "4x" || t == "1" || t == "on" || t == "true")
            {
                commitParam (paramIndex, 1.0f, true);
                return true;
            }
            if (t == "brown" || t == "shelf" || t == "1x" || t == "0" || t == "off" || t == "false")
            {
                commitParam (paramIndex, 0.0f, true);
                return true;
            }
            return false;
        }

        double parsed = 0.0;
        if (! parseNumericInput (text, paramIndex, parsed))
            return false;

        commitParam (paramIndex, static_cast<float> (parsed), true);
        return true;
    }

    void MrSolidEqView::stepParamByKey (int paramIndex, int dir, bool fine)
    {
        if (paramIndex < 0 || paramIndex >= numParams || ! isContinuousParam (paramIndex))
            return;
        const float cur = cachedParams[static_cast<size_t> (paramIndex)];
        float step = 0.1f;
        if (isFreqParam (paramIndex))
            step = fine ? 1.0f : std::max (1.0f, std::round (cur * 0.02f));
        else if (isQParam (paramIndex))
            step = fine ? 0.01f : 0.1f;
        else
            step = fine ? 0.05f : 0.5f;

        commitParam (paramIndex, cur + static_cast<float> (dir) * step, true);
    }

    void MrSolidEqView::beginNodeDrag (int band)
    {
        if (band < 0 || band >= numBands)
            return;
        closeActiveDragGesture (false);

        selectedBandIdx = band;
        dragBand = band;
        dragStartFreqHz = cachedParams[static_cast<size_t> (bandFreqParamIndex (band))];
        dragStartGainDb = cachedParams[static_cast<size_t> (bandGainParamIndex (band))];

        const int ch = channel();
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId,
                                  kParamIds[static_cast<size_t> (bandFreqParamIndex (band))], true);
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId,
                                  kParamIds[static_cast<size_t> (bandGainParamIndex (band))], true);
        dragGestureOpen = true;
        probeVisible = false;
        invalidateCurveCache();
        repaint();
    }

    void MrSolidEqView::updateNodeDrag (int band, float freqHz, float gainDb)
    {
        if (dragBand != band || band < 0 || band >= numBands)
            return;

        const int fIdx = bandFreqParamIndex (band);
        const int gIdx = bandGainParamIndex (band);
        const auto& spF = dsp::mrSolidEq::specs()[static_cast<size_t> (fIdx)];
        const auto& spG = dsp::mrSolidEq::specs()[static_cast<size_t> (gIdx)];

        const float nextF = std::clamp (std::isfinite (freqHz) ? freqHz : spF.defaultValue, spF.min, spF.max);
        const float nextG = std::clamp (std::isfinite (gainDb) ? gainDb : spG.defaultValue, spG.min, spG.max);

        cachedParams[static_cast<size_t> (fIdx)] = nextF;
        cachedParams[static_cast<size_t> (gIdx)] = nextG;

        if (auto* kf = knobForParam (fIdx))
            kf->setValue (static_cast<double> (nextF), juce::dontSendNotification);
        if (auto* kg = knobForParam (gIdx))
            kg->setValue (static_cast<double> (nextG), juce::dontSendNotification);

        invalidateCurveCache();
        edit ([fId = kParamIds[static_cast<size_t> (fIdx)], gId = kParamIds[static_cast<size_t> (gIdx)], nextF, nextG] (model::Effect& e)
        {
            e.params[fId] = nextF;
            e.params[gId] = nextG;
        }, false);

        refreshReadouts();
        updateNodeHandleBounds();
        repaint();
    }

    void MrSolidEqView::endNodeDrag (bool cancel)
    {
        closeActiveDragGesture (cancel);
    }

    void MrSolidEqView::closeActiveDragGesture (bool cancel)
    {
        if (dragBand < 0)
            return;

        const int band = dragBand;
        const int fIdx = bandFreqParamIndex (band);
        const int gIdx = bandGainParamIndex (band);

        if (cancel)
        {
            cachedParams[static_cast<size_t> (fIdx)] = dragStartFreqHz;
            cachedParams[static_cast<size_t> (gIdx)] = dragStartGainDb;
            if (auto* kf = knobForParam (fIdx))
                kf->setValue (static_cast<double> (dragStartFreqHz), juce::dontSendNotification);
            if (auto* kg = knobForParam (gIdx))
                kg->setValue (static_cast<double> (dragStartGainDb), juce::dontSendNotification);
            invalidateCurveCache();
            edit ([fId = kParamIds[static_cast<size_t> (fIdx)], gId = kParamIds[static_cast<size_t> (gIdx)],
                   sf = dragStartFreqHz, sg = dragStartGainDb] (model::Effect& e)
            {
                e.params[fId] = sf;
                e.params[gId] = sg;
            }, false);
            refreshReadouts();
            updateNodeHandleBounds();
        }

        if (dragGestureOpen)
        {
            const int ch = channel();
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId,
                                      kParamIds[static_cast<size_t> (fIdx)], false);
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId,
                                      kParamIds[static_cast<size_t> (gIdx)], false);
            dragGestureOpen = false;
        }
        dragBand = -1;
        repaint();
    }

    void MrSolidEqView::resetNodeGain (int band)
    {
        if (band < 0 || band >= numBands)
            return;
        setSelectedBand (band);
        commitParam (bandGainParamIndex (band), 0.0f, true);
    }

    void MrSolidEqView::toggleOversample()
    {
        commitParam (dsp::mrSolidEq::oversampleIndex, isOversample4x() ? 0.0f : 1.0f, true);
    }

    void MrSolidEqView::toggleBandShape (int band)
    {
        if (band != 0 && band != 3)
            return;
        setSelectedBand (band);
        const int idx = bandThirdParamIndex (band);
        const float cur = cachedParams[static_cast<size_t> (idx)];
        commitParam (idx, cur >= 0.5f ? 0.0f : 1.0f, true);
    }

    void MrSolidEqView::setCurveMode (bool black)
    {
        commitParam (dsp::mrSolidEq::modeIndex, black ? 1.0f : 0.0f, true);
    }

    void MrSolidEqView::triggerTimerTickForTest()
    {
        timerCallback();
    }

    // =========================================================================
    // Refresh, Automation Sync & Honest Channel Spectrum Polling
    // =========================================================================
    void MrSolidEqView::projectChanged()
    {
        refresh();
    }

    void MrSolidEqView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        bypassed = e->bypassed;
        if (chrome != nullptr)
            chrome->refreshFromModel();

        const auto& specs = dsp::mrSolidEq::specs();
        for (int i = 0; i < numParams; ++i)
        {
            const auto ui = static_cast<size_t> (i);
            const auto it = e->params.find (kParamIds[ui]);
            const float val = it != e->params.end() ? std::clamp (it->second, specs[ui].min, specs[ui].max) : kParamDefaults[ui];
            const bool isDraggedNodeParam = (dragBand >= 0) && (i == bandFreqParamIndex (dragBand) || i == bandGainParamIndex (dragBand));
            const auto* k = knobForParam (i);
            const bool isDraggedKnob = (k != nullptr && k->isMouseButtonDown());

            if (! isDraggedNodeParam && ! isDraggedKnob)
            {
                cachedParams[ui] = val;
                if (auto* mutK = knobForParam (i))
                    mutK->setValue (static_cast<double> (val), juce::dontSendNotification);
            }
        }

        if (curveToggle != nullptr)
            curveToggle->setSelectedIndex (isBlackMode() ? 1 : 0);
        if (spectrumToggle != nullptr)
            spectrumToggle->setSelectedIndex (static_cast<int> (currentSpectrumMode));
        if (lfShapeButton != nullptr)
            lfShapeButton->setToggleState (cachedParams[dsp::mrSolidEq::lfBellIndex] >= 0.5f, juce::dontSendNotification);
        if (hfShapeButton != nullptr)
            hfShapeButton->setToggleState (cachedParams[dsp::mrSolidEq::hfBellIndex] >= 0.5f, juce::dontSendNotification);
        if (mrOsButton != nullptr)
            mrOsButton->repaint();

        invalidateCurveCache();
        refreshReadouts();
        syncKnobLookColours();
        updateNodeHandleBounds();
        repaint();
    }

    void MrSolidEqView::refreshReadouts()
    {
        const double effSr = effectiveSampleRate();
        for (int i = 0; i < numParams; ++i)
        {
            if (auto* ro = readouts[static_cast<size_t> (i)].get())
                ro->setDisplayText (formatParamValue (i, cachedParams[static_cast<size_t> (i)], effSr));
        }
        for (auto& h : nodeHandles)
            if (h != nullptr)
                h->refreshAccessibility();
    }

    void MrSolidEqView::syncKnobLookColours()
    {
        for (int i = 0; i < numParams; ++i)
            if (auto* k = knobForParam (i))
                k->repaint();
        if (lfShapeButton != nullptr)
            lfShapeButton->repaint();
        if (hfShapeButton != nullptr)
            hfShapeButton->repaint();
        if (mrOsButton != nullptr)
            mrOsButton->repaint();
    }

    void MrSolidEqView::visibilityChanged()
    {
        if (! isShowing())
            releaseOwnedSpectrumChannel();
        updateTimerState();
    }

    void MrSolidEqView::parentHierarchyChanged()
    {
        if (! isShowing())
            releaseOwnedSpectrumChannel();
        updateTimerState();
    }

    void MrSolidEqView::updateTimerState()
    {
        if (! isShowing())
        {
            stopTimer();
            return;
        }
        // Only run the 30 Hz timer while visible and either spectrum overlay is active or transport is playing
        if (currentSpectrumMode != SpectrumMode::off || studio.isPlaying())
        {
            if (! isTimerRunning())
                startTimerHz (30);
        }
        else
        {
            stopTimer();
        }
    }

    void MrSolidEqView::releaseOwnedSpectrumChannel()
    {
        if (ownedSpectrumChannel >= 0)
        {
            auto& player = studio.player();
            if (player.spectrumChannelInUse() == ownedSpectrumChannel)
                player.setSpectrumChannel (-1);
            ownedSpectrumChannel = -1;
        }
    }

    void MrSolidEqView::pollChannelSpectrum()
    {
        if (currentSpectrumMode == SpectrumMode::off)
            return;

        if (previewSpectrumDb.has_value())
        {
            spectrumLevelsDb = *previewSpectrumDb;
            spectrumValid = ! spectrumLevelsDb.empty();
            spectrumBusyOtherChannel = false;
            return;
        }

        const int myCh = channel();
        if (myCh < 0)
        {
            spectrumLevelsDb.clear();
            spectrumValid = false;
            spectrumBusyOtherChannel = false;
            return;
        }

        if (myCh != lastSpectrumChannel)
        {
            releaseOwnedSpectrumChannel();
            spectrumLevelsDb.clear();
            spectrumValid = false;
            lastSpectrumChannel = myCh;
        }

        auto& player = studio.player();
        const int activeCh = player.spectrumChannelInUse();

        // Never steal the shared analyzer away from another channel owned by another view (e.g., FrequencyView)
        if (activeCh >= 0 && activeCh != myCh)
        {
            spectrumBusyOtherChannel = true;
            spectrumLevelsDb.clear();
            spectrumValid = false;
            return;
        }
        spectrumBusyOtherChannel = false;

        // Only claim the shared analyzer if idle (-1) so we never interfere with other views
        if (activeCh < 0)
        {
            player.setSpectrumChannel (myCh);
            ownedSpectrumChannel = myCh;
        }

        if (! studio.isPlaying())
        {
            spectrumLevelsDb.clear();
            spectrumValid = false;
            return;
        }

        std::vector<float> mono (static_cast<size_t> (dsp::spectrum::fftSize));
        const int copied = (currentSpectrumMode == SpectrumMode::pre)
            ? player.readPreSpectrum (mono.data(), static_cast<int> (mono.size()))
            : player.readSpectrum (mono.data(), static_cast<int> (mono.size()));

        if (copied < 1024)
        {
            spectrumLevelsDb.clear();
            spectrumValid = false;
            return;
        }

        float maxAbs = 0.0f;
        for (int i = 0; i < copied; ++i)
            maxAbs = std::max (maxAbs, std::abs (mono[static_cast<size_t> (i)]));

        if (maxAbs < 1.0e-6f)
        {
            spectrumLevelsDb.clear();
            spectrumValid = false;
            return;
        }

        mono.resize (static_cast<size_t> (copied));
        const auto next = dsp::spectrum::logLevels (dsp::spectrum::binLevels (mono),
                                                    hostSampleRate(), kSpectrumPoints,
                                                    kMinPlotHz, kMaxPlotHz);
        if (spectrumLevelsDb.size() != next.size() || setup::reducedMotionEnabled())
        {
            spectrumLevelsDb = next;
        }
        else
        {
            for (size_t i = 0; i < next.size(); ++i)
                spectrumLevelsDb[i] = std::max (next[i], spectrumLevelsDb[i] - 1.5f);
        }
        spectrumValid = ! spectrumLevelsDb.empty();
    }

    void MrSolidEqView::timerCallback()
    {
        if (! isShowing())
        {
            stopTimer();
            return;
        }

        // 1. Sync live automated values from engine without write-back feedback
        bool anyAutoChanged = false;
        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            const auto& specs = dsp::mrSolidEq::specs();
            for (int i = 0; i < numParams; ++i)
            {
                const auto ui = static_cast<size_t> (i);
                const bool draggingThis = (dragBand >= 0 && (i == bandFreqParamIndex (dragBand) || i == bandGainParamIndex (dragBand)));
                const auto* k = knobForParam (i);
                if (draggingThis || (k != nullptr && k->isMouseButtonDown()))
                    continue;

                const float live = std::clamp (fx->param (i), specs[ui].min, specs[ui].max);
                if (std::fabs (live - cachedParams[ui]) > 1.0e-4f)
                {
                    cachedParams[ui] = live;
                    if (auto* mutK = knobForParam (i))
                        mutK->setValue (static_cast<double> (live), juce::dontSendNotification);
                    anyAutoChanged = true;
                }
            }
        }

        if (anyAutoChanged)
        {
            if (curveToggle != nullptr)
                curveToggle->setSelectedIndex (isBlackMode() ? 1 : 0);
            if (lfShapeButton != nullptr)
                lfShapeButton->setToggleState (cachedParams[dsp::mrSolidEq::lfBellIndex] >= 0.5f, juce::dontSendNotification);
            if (hfShapeButton != nullptr)
                hfShapeButton->setToggleState (cachedParams[dsp::mrSolidEq::hfBellIndex] >= 0.5f, juce::dontSendNotification);
            if (chrome != nullptr)
                chrome->syncAutomatedValues();
            invalidateCurveCache();
            refreshReadouts();
            updateNodeHandleBounds();
            repaint();
        }

        // 2. Honest channel spectrum polling (respects reduced motion at ~4 Hz)
        if (currentSpectrumMode != SpectrumMode::off)
        {
            const bool reduced = setup::reducedMotionEnabled();
            ++reducedMotionTickCount;
            if (! reduced || reducedMotionTickCount >= 7)
            {
                reducedMotionTickCount = 0;
                const bool wasValid = spectrumValid;
                const bool wasBusy = spectrumBusyOtherChannel;
                pollChannelSpectrum();
                if (spectrumValid || wasValid || spectrumBusyOtherChannel != wasBusy)
                    repaint (computeBodyGeom().rect (23.0f, 124.0f, 695.0f, 177.0f).expanded (2));
            }
        }
        else if (! studio.isPlaying())
        {
            stopTimer();
        }
    }

    // =========================================================================
    // Single Unified Geometry Transform & Layout
    // =========================================================================
    MrSolidEqView::BodyGeom MrSolidEqView::computeBodyGeom() const noexcept
    {
        const float cs = currentScale();
        const auto ca = chrome != nullptr
            ? chrome->contentArea (getLocalBounds(), cs)
            : juce::Rectangle<int> (12, 79, std::max (40, getWidth() - 24), std::max (40, getHeight() - 130));

        BodyGeom g;
        g.content = ca;
        g.ox = static_cast<float> (ca.getX());
        g.oy = static_cast<float> (ca.getY());
        g.sx = static_cast<float> (ca.getWidth())  / 936.0f; // 12..948
        g.sy = static_cast<float> (ca.getHeight()) / 378.0f; // 79..457
        g.s  = std::min (g.sx, g.sy);
        return g;
    }

    void MrSolidEqView::ensureCurveCache (const BodyGeom& bg) const
    {
        const double sr = hostSampleRate();
        if (! curveCacheDirty
            && std::abs (cachedOx - bg.ox) < 0.05f
            && std::abs (cachedOy - bg.oy) < 0.05f
            && std::abs (cachedSx - bg.sx) < 1.0e-4f
            && std::abs (cachedSy - bg.sy) < 1.0e-4f
            && std::abs (cachedSr - sr) < 1.0
            && cachedSelBand == selectedBandIdx
            && cachedCurveParams == cachedParams)
        {
            return;
        }

        cachedOx = bg.ox;
        cachedOy = bg.oy;
        cachedSx = bg.sx;
        cachedSy = bg.sy;
        cachedSr = sr;
        cachedSelBand = selectedBandIdx;
        cachedCurveParams = cachedParams;
        curveCacheDirty = false;

        cachedCombinedPath.clear();
        cachedBandPath.clear();
        cachedBandFillPath.clear();

        const float zeroPy = bg.py (kPlotZeroY);
        for (int j = 0; j < kCurveSamples; ++j)
        {
            const float norm = static_cast<float> (j) / static_cast<float> (kCurveSamples - 1);
            const float lx = kPlotLeft + kPlotWidth * norm;
            const double f = static_cast<double> (logicalXToFreq (lx));
            const float totDb = static_cast<float> (computeEqResponseDb (f, cachedParams, sr, -1));
            const float bandDb = static_cast<float> (computeEqResponseDb (f, cachedParams, sr, selectedBandIdx));

            const float px = bg.px (lx);
            const float totPy = bg.py (gainToLogicalY (totDb));
            const float bandPy = bg.py (gainToLogicalY (bandDb));

            if (j == 0)
            {
                cachedCombinedPath.startNewSubPath (px, totPy);
                cachedBandPath.startNewSubPath (px, bandPy);
                cachedBandFillPath.startNewSubPath (px, zeroPy);
                cachedBandFillPath.lineTo (px, bandPy);
            }
            else
            {
                cachedCombinedPath.lineTo (px, totPy);
                cachedBandPath.lineTo (px, bandPy);
                cachedBandFillPath.lineTo (px, bandPy);
            }
        }
        cachedBandFillPath.lineTo (bg.px (kPlotLeft + kPlotWidth), zeroPy);
        cachedBandFillPath.closeSubPath();

        cachedNodes = computeNodeLayouts (cachedParams, sr);
    }

    void MrSolidEqView::updateNodeHandleBounds()
    {
        if (getWidth() <= 0 || getHeight() <= 0)
            return;
        const auto bg = computeBodyGeom();
        ensureCurveCache (bg);
        for (int b = 0; b < numBands; ++b)
        {
            if (auto* h = nodeHandles[static_cast<size_t> (b)].get())
            {
                const auto& nl = cachedNodes[static_cast<size_t> (b)];
                h->setBounds (bg.rect (nl.drawX - 14.0f, nl.drawY - 14.0f, 28.0f, 28.0f));
                h->repaint();
            }
        }
    }

    void MrSolidEqView::resized()
    {
        const float cs = currentScale();
        if (chrome == nullptr)
            return;
        chrome->layout (getLocalBounds(), cs);

        const auto bg = computeBodyGeom();

        if (curveToggle != nullptr)
            curveToggle->setBounds (bg.rect (23.0f, 87.0f, 166.0f, 30.0f));
        if (spectrumToggle != nullptr)
            spectrumToggle->setBounds (bg.rect (514.0f, 87.0f, 204.0f, 30.0f));
        if (mrOsButton != nullptr)
            mrOsButton->setBounds (bg.rect (751.0f, 275.0f, 186.0f, 28.0f));

        auto placeKnobAndReadout = [&] (int paramIndex, float cx, float cy, float arcR, float roW, float roCy)
        {
            const float boxSide = arcR * 2.0f + 12.0f;
            if (auto* k = knobForParam (paramIndex))
            {
                k->getProperties().set ("seArcR", static_cast<double> (arcR));
                k->getProperties().set ("seBoxSide", static_cast<double> (boxSide));
                k->setBounds (bg.rect (cx - boxSide * 0.5f, cy - boxSide * 0.5f, boxSide, boxSide));
            }
            if (auto* ro = readouts[static_cast<size_t> (paramIndex)].get())
                ro->setBounds (bg.rect (cx - roW * 0.5f, roCy - 10.0f, roW, 20.0f));
        };

        // Utility panel controls
        placeKnobAndReadout (dsp::mrSolidEq::hpfIndex,    793.0f, 135.0f, 21.0f, 85.0f, 172.0f);
        placeKnobAndReadout (dsp::mrSolidEq::lpfIndex,    895.0f, 135.0f, 21.0f, 85.0f, 172.0f);
        placeKnobAndReadout (dsp::mrSolidEq::driveIndex,  793.0f, 225.0f, 20.0f, 85.0f, 261.0f);
        placeKnobAndReadout (dsp::mrSolidEq::outputIndex, 895.0f, 225.0f, 20.0f, 85.0f, 261.0f);

        // Four band strips
        for (int b = 0; b < numBands; ++b)
        {
            const float x = kBandStripX[static_cast<size_t> (b)];
            placeKnobAndReadout (bandFreqParamIndex (b), x + 40.0f,  395.0f, 21.0f, 75.0f, 438.0f);
            placeKnobAndReadout (bandGainParamIndex (b), x + 117.0f, 395.0f, 21.0f, 75.0f, 438.0f);

            if (b == 1 || b == 2)
                placeKnobAndReadout (bandThirdParamIndex (b), x + 190.0f, 395.0f, 19.0f, 62.0f, 438.0f);
            else if (b == 0 && lfShapeButton != nullptr)
                lfShapeButton->setBounds (bg.rect (x + 158.0f, 375.0f, 64.0f, 71.0f));
            else if (b == 3 && hfShapeButton != nullptr)
                hfShapeButton->setBounds (bg.rect (x + 158.0f, 375.0f, 64.0f, 71.0f));
        }

        invalidateCurveCache();
        updateNodeHandleBounds();
    }

    void MrSolidEqView::lookAndFeelChanged()
    {
        syncKnobLookColours();
        repaint();
    }

    // =========================================================================
    // Mouse & Keyboard Handling (Band Strip Header Selection + Plot Hover Probe)
    // =========================================================================
    void MrSolidEqView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
        {
            chrome->showZoomMenu (e.getScreenPosition());
            return;
        }

        const auto bg = computeBodyGeom();
        const float lx = bg.lx (e.position.x);
        const float ly = bg.ly (e.position.y);

        // Clicking anywhere on a band strip header selects that band
        if (ly >= 319.0f && ly <= 457.0f)
        {
            for (int b = 0; b < numBands; ++b)
            {
                const float bx = kBandStripX[static_cast<size_t> (b)];
                if (lx >= bx && lx <= bx + 228.0f)
                {
                    setSelectedBand (b);
                    return;
                }
            }
        }
    }

    void MrSolidEqView::mouseDrag (const juce::MouseEvent&) {}
    void MrSolidEqView::mouseUp (const juce::MouseEvent&) { closeActiveDragGesture (false); }
    void MrSolidEqView::mouseDoubleClick (const juce::MouseEvent&) {}
    void MrSolidEqView::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) {}
    void MrSolidEqView::mouseCaptureLost() { closeActiveDragGesture (false); }

    void MrSolidEqView::mouseMove (const juce::MouseEvent& e)
    {
        if (dragBand >= 0 || isControlsDrawerOpen())
        {
            if (probeVisible)
            {
                probeVisible = false;
                repaint (computeBodyGeom().rect (23.0f, 84.0f, 695.0f, 220.0f));
            }
            return;
        }

        const auto bg = computeBodyGeom();
        const float lx = bg.lx (e.position.x);
        const float ly = bg.ly (e.position.y);

        if (lx >= kPlotLeft && lx <= kPlotLeft + kPlotWidth && ly >= kPlotTop && ly <= kPlotTop + kPlotHeight)
        {
            probeVisible = true;
            probeLogicalX = lx;
            probeFreqHz = logicalXToFreq (lx);
            probeGainDb = bypassed ? 0.0f
                : static_cast<float> (computeEqResponseDb (static_cast<double> (probeFreqHz), cachedParams, hostSampleRate(), -1));
            repaint (bg.rect (23.0f, 84.0f, 695.0f, 220.0f));
        }
        else if (probeVisible)
        {
            probeVisible = false;
            repaint (bg.rect (23.0f, 84.0f, 695.0f, 220.0f));
        }
    }

    void MrSolidEqView::mouseExit (const juce::MouseEvent&)
    {
        if (probeVisible)
        {
            probeVisible = false;
            repaint (computeBodyGeom().rect (23.0f, 84.0f, 695.0f, 220.0f));
        }
    }

    bool MrSolidEqView::keyPressed (const juce::KeyPress& k)
    {
        const auto ch = k.getTextCharacter();
        if (ch >= '1' && ch <= '4')
        {
            setSelectedBand (static_cast<int> (ch - '1'));
            if (auto* h = nodeHandles[static_cast<size_t> (selectedBandIdx)].get())
                h->grabKeyboardFocus();
            return true;
        }
        if (k == juce::KeyPress::escapeKey && dragBand >= 0)
        {
            closeActiveDragGesture (true);
            return true;
        }
        return false;
    }

    // =========================================================================
    // Painting: Response Panel, Utility Panel & Four Band Strips
    // =========================================================================
    void MrSolidEqView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome == nullptr)
            return;

        chrome->paint (g, getLocalBounds(), cs, true);

        const auto bg = computeBodyGeom();
        ensureCurveCache (bg);

        paintResponsePanel (g, bg);
        paintUtilityPanel (g, bg);
        paintBandStrips (g, bg);
    }

    void MrSolidEqView::paintResponsePanel (juce::Graphics& g, const BodyGeom& bg) const
    {
        const float s = bg.s;
        const bool compact = currentScale() < 0.70f;
        const bool dark = currentLook().dark;

        // Outer response card (12, 79, 718x231, rx=11)
        const auto card = bg.rectF (12.0f, 79.0f, 718.0f, 231.0f);
        const float cardRad = std::clamp (11.0f * s, 5.0f, 16.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (card, cardRad);
        g.setColour (cardHairline());
        g.drawRoundedRectangle (card.reduced (0.5f), cardRad, 1.0f);

        // Selected band or hover probe caption (x=203..448, y=87..117)
        juce::String captionText;
        juce::Colour captionCol = colour::text;
        if (probeVisible)
        {
            captionText = formatFreq (probeFreqHz) + "   /   " + formatDb (probeGainDb);
            captionCol = colour::text;
        }
        else if (bypassed)
        {
            captionText = "Bypass " + utf8Middot() + " Dry path";
            captionCol = colour::text;
        }
        else
        {
            const int fIdx = bandFreqParamIndex (selectedBandIdx);
            const int gIdx = bandGainParamIndex (selectedBandIdx);
            captionText = juce::String (selectedBandIdx + 1) + "  " + kBandCodes[static_cast<size_t> (selectedBandIdx)]
                + "   " + formatFreq (cachedParams[static_cast<size_t> (fIdx)])
                + "   " + formatDb (cachedParams[static_cast<size_t> (gIdx)]);
            captionCol = bandReadableColour (selectedBandIdx);
        }

        const float capRight = compact ? 506.0f : 444.0f;
        g.setColour (captionCol);
        g.setFont (monoFont (std::clamp ((compact ? 14.0f : 12.6f) * s, 7.5f, 28.0f)));
        g.drawFittedText (captionText, bg.rect (203.0f, 88.0f, capRight - 203.0f, 28.0f),
                          juce::Justification::centredLeft, 1, 0.72f);

        // "Spectrum" secondary copy hidden below 70%
        if (! compact)
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (12.0f * s, 8.0f, 26.0f), Weight::semibold));
            g.drawText ("Spectrum", bg.rect (444.0f, 88.0f, 60.0f, 28.0f), juce::Justification::centredRight, false);
        }

        // Inset plot well (23, 124, 695x177, rx=7)
        const auto well = bg.rectF (23.0f, 124.0f, 695.0f, 177.0f);
        const float wellRad = std::clamp (7.0f * s, 3.5f, 12.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (well, wellRad);
        g.setColour (cardHairline());
        g.drawRoundedRectangle (well.reduced (0.5f), wellRad, 1.0f);

        const float plotTopPy = bg.py (kPlotTop);
        const float plotBotPy = bg.py (kPlotTop + kPlotHeight);
        const float plotLeftPx = bg.px (kPlotLeft);
        const float plotRightPx = bg.px (kPlotLeft + kPlotWidth);

        // Vertical log-frequency gridlines + bottom labels
        const juce::Colour majorGridCol = colour::canvas.interpolatedWith (colour::text, 0.165f);
        const juce::Colour minorGridCol = colour::canvas.interpolatedWith (colour::text, 0.06f);
        g.setFont (font (std::clamp ((compact ? 13.0f : 11.4f) * s, 7.0f, 18.0f), Weight::medium));

        for (int f : kGridFreqs)
        {
            const float lx = freqToLogicalX (static_cast<float> (f));
            const float px = bg.px (lx);
            const bool major = isMajorGridFreq (f);
            g.setColour (major ? majorGridCol : minorGridCol);
            g.drawLine (px, plotTopPy, px, plotBotPy, std::max (0.6f, 0.85f * s));

            if (major)
            {
                const juce::String lbl = f >= 1000 ? (juce::String (f / 1000) + "k") : juce::String (f);
                g.setColour (colour::textDim);
                if (f == 20)
                    g.drawText (lbl, bg.rect (lx, 281.0f, 28.0f, 16.0f), juce::Justification::centredLeft, false);
                else if (f == 20000)
                    g.drawText (lbl, bg.rect (lx - 32.0f, 281.0f, 32.0f, 16.0f), juce::Justification::centredRight, false);
                else
                    g.drawText (lbl, bg.rect (lx - 20.0f, 281.0f, 40.0f, 16.0f), juce::Justification::centred, false);
            }
        }

        // Horizontal dB gridlines (-18..+18) + left dB scale (+ right dBFS scale when spectrum active)
        const bool showSpectrumScale = (currentSpectrumMode != SpectrumMode::off) && (spectrumValid || previewSpectrumDb.has_value());
        const juce::Colour zeroLineCol = colour::canvas.interpolatedWith (colour::text, 0.42f);
        const juce::Colour dbGridCol   = colour::canvas.interpolatedWith (colour::text, 0.135f);

        for (int n = -3; n <= 3; ++n)
        {
            const float ly = kPlotZeroY - 24.0f * static_cast<float> (n);
            const float py = bg.py (ly);
            g.setColour (n == 0 ? zeroLineCol : dbGridCol);
            g.drawLine (plotLeftPx, py, plotRightPx, py, (n == 0 ? 1.25f : 0.85f) * std::max (0.7f, s));

            const juce::String leftLbl = (n > 0 ? "+" : "") + juce::String (n * 6);
            g.setColour (colour::textDim);
            g.setFont (monoFont (std::clamp ((compact ? 12.8f : 11.4f) * s, 7.0f, 18.0f)));
            g.drawText (leftLbl, bg.rect (26.0f, ly - 8.0f, 27.0f, 16.0f), juce::Justification::centredRight, false);

            if (showSpectrumScale)
            {
                const int dbfs = (n - 3) * 12;
                g.setFont (monoFont (std::clamp ((compact ? 12.0f : 10.5f) * s, 6.5f, 17.0f)));
                g.drawText (juce::String (dbfs), bg.rect (648.0f, ly - 8.0f, 32.0f, 16.0f), juce::Justification::centredLeft, false);
            }
        }

        g.setColour (colour::textDim);
        g.setFont (font (std::clamp ((compact ? 12.0f : 10.5f) * s, 6.5f, 17.0f), Weight::semibold));
        g.drawText ("dB", bg.rect (26.0f, 281.0f, 27.0f, 16.0f), juce::Justification::centredRight, false);

        // Channel spectrum silhouette + honest right-side readout / optional non-consuming stereo L/R bars
        if (showSpectrumScale && ! spectrumLevelsDb.empty())
        {
            const juce::Colour scopeCol = dark
                ? colour::band4.interpolatedWith (colour::textDim, 0.45f)
                : colour::band4.interpolatedWith (colour::text, 0.25f);

            juce::Path specFill, specStroke;
            const size_t nPts = spectrumLevelsDb.size();
            specFill.startNewSubPath (plotLeftPx, plotBotPy);
            for (size_t j = 0; j < nPts; ++j)
            {
                const float norm = (nPts > 1) ? static_cast<float> (j) / static_cast<float> (nPts - 1) : 0.0f;
                const float px = bg.px (kPlotLeft + kPlotWidth * norm);
                const float db = std::clamp (spectrumLevelsDb[j], -72.0f, 0.0f);
                const float py = bg.py (kPlotTop - db * 2.0f);
                specFill.lineTo (px, py);
                if (j == 0) specStroke.startNewSubPath (px, py);
                else        specStroke.lineTo (px, py);
            }
            specFill.lineTo (plotRightPx, plotBotPy);
            specFill.closeSubPath();

            juce::ColourGradient specGrad (scopeCol.withAlpha (0.48f), plotLeftPx, plotTopPy,
                                           scopeCol.withAlpha (0.14f), plotLeftPx, plotBotPy, false);
            g.setGradientFill (specGrad);
            g.fillPath (specFill);

            g.setColour (scopeCol.withAlpha (0.58f));
            g.strokePath (specStroke, juce::PathStrokeType (std::max (0.8f, 1.05f * s)));

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp ((compact ? 11.0f : 10.0f) * s, 6.5f, 16.0f), Weight::medium));
            g.drawText ("dBFS", bg.rect (645.0f, 281.0f, 36.0f, 16.0f), juce::Justification::centredLeft, false);

            // Show L/R bars ONLY when valid non-consuming stereo peak data exists (never call takeChannelPeak)
            if (previewStereoPeaks.has_value())
            {
                const char* chLbl[2] = { "L", "R" };
                for (int c = 0; c < 2; ++c)
                {
                    const float barX = 685.0f + static_cast<float> (c) * 15.0f;
                    const auto trackR = bg.rectF (barX, kPlotTop, 9.0f, kPlotHeight);
                    g.setColour (colour::panel);
                    g.fillRoundedRectangle (trackR, std::clamp (3.0f * s, 1.5f, 5.0f));
                    g.setColour (cardHairline());
                    g.drawRoundedRectangle (trackR.reduced (0.4f), std::clamp (3.0f * s, 1.5f, 5.0f), 1.0f);

                    const float pkDb = std::clamp ((*previewStereoPeaks)[static_cast<size_t> (c)], -72.0f, 0.0f);
                    const float topOff = -2.0f * pkDb;
                    const float fillH = std::max (0.0f, kPlotHeight - topOff);
                    if (fillH > 0.5f)
                    {
                        const auto fillR = bg.rectF (barX + 1.0f, kPlotTop + topOff, 7.0f, fillH);
                        g.setColour (pkDb > -3.0f ? colour::danger : colour::success);
                        g.fillRoundedRectangle (fillR, std::clamp (2.0f * s, 1.0f, 4.0f));
                    }

                    g.setColour (colour::textDim);
                    g.setFont (font (std::clamp ((compact ? 11.8f : 10.6f) * s, 6.5f, 17.0f), Weight::semibold));
                    g.drawText (chLbl[c], bg.rect (barX - 2.0f, 281.0f, 13.0f, 16.0f), juce::Justification::centred, false);
                }
            }
            else
            {
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp ((compact ? 10.5f : 9.8f) * s, 6.5f, 16.0f), Weight::semibold));
                g.drawFittedText ("MONO", bg.rect (680.0f, 196.0f, 34.0f, 18.0f), juce::Justification::centred, 1, 0.7f);
            }
        }
        else
        {
            const float divPx = bg.px (674.0f);
            g.setColour (cardHairline());
            g.drawLine (divPx, bg.py (147.0f), divPx, bg.py (262.0f), 1.0f);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp ((compact ? 12.5f : 11.8f) * s, 7.0f, 18.0f), Weight::semibold));
            g.drawFittedText (spectrumStatusText(), bg.rect (676.0f, 195.0f, 38.0f, 22.0f), juce::Justification::centred, 1, 0.7f);
        }

        // Clip curves & filter guides cleanly to active plot rectangle
        {
            juce::Graphics::ScopedSaveState clipGuard (g);
            g.reduceClipRegion (bg.rect (kPlotLeft, kPlotTop, kPlotWidth, kPlotHeight).expanded (1));

            // HPF & LPF visual cutoff guides (dashed vertical line + top triangle)
            const double effSr = effectiveSampleRate();
            const std::array<std::pair<bool, float>, 2> filterGuides {{
                { ! isHpfOff (cachedParams[dsp::mrSolidEq::hpfIndex]), cachedParams[dsp::mrSolidEq::hpfIndex] },
                { ! isLpfOff (cachedParams[dsp::mrSolidEq::lpfIndex], effSr), cachedParams[dsp::mrSolidEq::lpfIndex] }
            }};
            for (const auto& [active, hz] : filterGuides)
            {
                if (! active)
                    continue;
                const float px = bg.px (freqToLogicalX (hz));
                const float dashLengths[2] = { 3.0f * s, 5.0f * s };
                g.setColour (colour::textDim);
                g.drawDashedLine (juce::Line<float> (px, plotTopPy, px, plotBotPy), dashLengths, 2, std::max (0.8f, 1.0f * s));

                juce::Path tri;
                tri.addTriangle (px - 4.0f * s, plotTopPy, px + 4.0f * s, plotTopPy, px, plotTopPy + 6.0f * s);
                g.fillPath (tri);
            }

            // Selected band shaded contribution + dashed trace (only when active & band non-zero)
            const float selGain = cachedParams[static_cast<size_t> (bandGainParamIndex (selectedBandIdx))];
            if (! bypassed && std::fabs (selGain) > 1.0e-4f)
            {
                const juce::Colour focus = bandBaseColour (selectedBandIdx);
                g.setColour (focus.withAlpha (0.17f));
                g.fillPath (cachedBandFillPath);

                juce::Path dashedBand;
                const float bandDash[2] = { 4.0f * s, 4.0f * s };
                juce::PathStrokeType (std::max (1.0f, 1.4f * s)).createDashedStroke (dashedBand, cachedBandPath, bandDash, 2);
                g.setColour (focus);
                g.fillPath (dashedBand);
            }

            // Combined EQ response curve (or Bypass dry line + dashed stored EQ)
            if (! bypassed)
            {
                g.setColour (colour::text.withAlpha (0.10f));
                g.strokePath (cachedCombinedPath, juce::PathStrokeType (std::max (2.5f, 5.0f * s),
                                                                        juce::PathStrokeType::curved,
                                                                        juce::PathStrokeType::rounded));
                g.setColour (colour::text);
                g.strokePath (cachedCombinedPath, juce::PathStrokeType (std::max (1.4f, 2.25f * s),
                                                                        juce::PathStrokeType::curved,
                                                                        juce::PathStrokeType::rounded));
            }
            else
            {
                juce::Path dashedEq;
                const float bypDash[2] = { 5.0f * s, 4.0f * s };
                juce::PathStrokeType (std::max (1.0f, 1.5f * s)).createDashedStroke (dashedEq, cachedCombinedPath, bypDash, 2);
                g.setColour (colour::textDim);
                g.fillPath (dashedEq);

                const float zeroPy = bg.py (kPlotZeroY);
                g.setColour (colour::text);
                g.drawLine (plotLeftPx, zeroPy, plotRightPx, zeroPy, std::max (1.4f, 2.0f * s));
            }

            // Short leader connectors from displaced or offset handles to true curve point
            for (int b = 0; b < numBands; ++b)
            {
                const auto& nl = cachedNodes[static_cast<size_t> (b)];
                if (std::abs (nl.drawY - nl.curveY) > 10.0f || std::abs (nl.drawX - nl.trueX) > 0.5f)
                {
                    const juce::Colour c = bypassed ? colour::textDim : bandBaseColour (b);
                    const float x1 = bg.px (nl.drawX), y1 = bg.py (nl.drawY);
                    const float x2 = bg.px (nl.trueX), y2 = bg.py (nl.curveY);
                    g.setColour (c);
                    g.drawLine (x1, y1, x2, y2, std::max (0.9f, 1.2f * s));
                    const float dotR = std::max (1.5f, 2.4f * s);
                    g.fillEllipse (x2 - dotR, y2 - dotR, dotR * 2.0f, dotR * 2.0f);
                }
            }

            // Hover inspection probe
            if (probeVisible)
            {
                const float px = bg.px (probeLogicalX);
                const float py = bg.py (gainToLogicalY (probeGainDb));
                const float pDash[2] = { 3.0f * s, 3.0f * s };
                g.setColour (colour::text.withAlpha (0.75f));
                g.drawDashedLine (juce::Line<float> (px, plotTopPy, px, plotBotPy), pDash, 2, std::max (0.8f, 1.0f * s));

                const float tipR = std::max (2.2f, 3.8f * s);
                g.setColour (colour::text);
                g.fillEllipse (px - tipR, py - tipR, tipR * 2.0f, tipR * 2.0f);
                g.setColour (colour::canvas);
                g.drawEllipse (px - tipR, py - tipR, tipR * 2.0f, tipR * 2.0f, std::max (0.9f, 1.4f * s));
            }
        }
    }

    void MrSolidEqView::paintUtilityPanel (juce::Graphics& g, const BodyGeom& bg) const
    {
        const float s = bg.s;
        const bool compact = currentScale() < 0.70f;
        const float cardRad = std::clamp (11.0f * s, 5.0f, 16.0f);

        const auto card = bg.rectF (740.0f, 79.0f, 208.0f, 231.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (card, cardRad);
        g.setColour (cardHairline());
        g.drawRoundedRectangle (card.reduced (0.5f), cardRad, 1.0f);

        // Divider between filters (HPF/LPF) and Drive/Output
        g.setColour (cardHairline());
        g.drawLine (bg.px (752.0f), bg.py (185.0f), bg.px (936.0f), bg.py (185.0f), 1.0f);

        const juce::Colour lblCol = bypassed ? colour::text.interpolatedWith (colour::textDim, 0.54f) : colour::text;
        g.setColour (lblCol);
        g.setFont (font (std::clamp ((compact ? 14.2f : 12.5f) * s, 7.5f, 28.0f), Weight::semibold));

        g.drawFittedText ("HPF",    bg.rect (748.0f, 88.0f,  90.0f, 18.0f), juce::Justification::centred, 1, 0.75f);
        g.drawFittedText ("LPF",    bg.rect (850.0f, 88.0f,  90.0f, 18.0f), juce::Justification::centred, 1, 0.75f);
        g.drawFittedText ("Drive",  bg.rect (748.0f, 186.0f, 90.0f, 18.0f), juce::Justification::centred, 1, 0.75f);
        g.drawFittedText ("Output", bg.rect (850.0f, 186.0f, 90.0f, 18.0f), juce::Justification::centred, 1, 0.75f);
    }

    void MrSolidEqView::paintBandStrips (juce::Graphics& g, const BodyGeom& bg) const
    {
        const float s = bg.s;
        const bool compact = currentScale() < 0.70f;
        const float cardRad = std::clamp (10.0f * s, 5.0f, 15.0f);

        for (int b = 0; b < numBands; ++b)
        {
            const float bx = kBandStripX[static_cast<size_t> (b)];
            const bool sel = (selectedBandIdx == b);
            const juce::Colour bandCol = bandBaseColour (b);
            const juce::Colour readableCol = bandReadableColour (b);

            const auto card = bg.rectF (bx, 319.0f, 228.0f, 138.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (card, cardRad);

            // Header tint band (top 28 logical px)
            {
                juce::Graphics::ScopedSaveState clipGuard (g);
                juce::Path cardClip;
                cardClip.addRoundedRectangle (card.reduced (0.8f), cardRad);
                g.reduceClipRegion (cardClip);
                g.setColour (colour::raised.interpolatedWith (bandCol, sel ? 0.15f : 0.07f));
                g.fillRect (bg.rectF (bx, 319.0f, 228.0f, 29.0f));
            }

            g.setColour (sel ? bandCol : cardHairline());
            g.drawRoundedRectangle (card.reduced (0.5f), cardRad, sel ? 1.25f : 1.0f);

            // Band number badge (circle at bx + 17, 334, r = 9)
            const float cx = bg.px (bx + 17.0f);
            const float cy = bg.py (334.0f);
            const float badgeR = 9.0f * s;
            g.setColour (bandCol);
            g.fillEllipse (cx - badgeR, cy - badgeR, badgeR * 2.0f, badgeR * 2.0f);
            g.setColour (textOnColour (bandCol));
            g.setFont (font (std::clamp ((compact ? 13.5f : 11.6f) * s, 7.0f, 19.0f), Weight::semibold));
            g.drawFittedText (juce::String (b + 1),
                              juce::Rectangle<float> (cx - badgeR, cy - badgeR, badgeR * 2.0f, badgeR * 2.0f).toNearestInt(),
                              juce::Justification::centred, 1, 0.8f);

            // Band code (LF / LMF / HMF / HF) + right-aligned subtitle (Low / Low mid / High mid / High)
            g.setColour (readableCol);
            g.setFont (font (std::clamp ((compact ? 15.5f : 14.0f) * s, 8.0f, 30.0f), Weight::semibold));
            g.drawFittedText (kBandCodes[static_cast<size_t> (b)], bg.rect (bx + 32.0f, 322.0f, 80.0f, 24.0f),
                              juce::Justification::centredLeft, 1, 0.75f);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp ((compact ? 14.0f : 12.6f) * s, 7.5f, 28.0f), Weight::semibold));
            g.drawFittedText (kBandSubtitles[static_cast<size_t> (b)], bg.rect (bx + 112.0f, 322.0f, 104.0f, 24.0f),
                              juce::Justification::centredRight, 1, 0.75f);

            // Control labels (Freq, Gain, Q or Shape)
            const juce::Colour lblCol = bypassed ? colour::text.interpolatedWith (colour::textDim, 0.54f) : colour::text;
            g.setColour (lblCol);
            g.setFont (font (std::clamp ((compact ? 14.2f : 12.5f) * s, 7.5f, 28.0f), Weight::semibold));
            g.drawFittedText ("Freq", bg.rect (bx + 4.0f,   352.0f, 72.0f, 18.0f), juce::Justification::centred, 1, 0.75f);
            g.drawFittedText ("Gain", bg.rect (bx + 81.0f,  352.0f, 72.0f, 18.0f), juce::Justification::centred, 1, 0.75f);
            g.drawFittedText ((b == 1 || b == 2) ? "Q" : "Shape",
                              bg.rect (bx + 156.0f, 352.0f, 68.0f, 18.0f), juce::Justification::centred, 1, 0.75f);
        }
    }
}
