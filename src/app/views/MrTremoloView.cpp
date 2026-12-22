#include "MrTremoloView.h"

#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../ui/TablerIcons.h"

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
        constexpr double kPi    = 3.14159265358979323846;
        constexpr double kTwoPi = 6.28318530717958647692;
        constexpr double kSqrt2 = 1.41421356237309504880;

        constexpr const char* kShapeNames[4] { "Sine", "Triangle", "Soft Square", "Saw" };

        constexpr const char* kSyncRateNames[11] {
            "1/32", "1/16T", "1/16", "1/8T", "1/8", "1/8.",
            "1/4", "1/2", "1 bar", "2 bars", "4 bars"
        };

        [[nodiscard]] juce::String utf8Degree()
        {
            return juce::String::fromUTF8 ("\xC2\xB0");
        }

        [[nodiscard]] juce::String utf8Middot()
        {
            return juce::String::fromUTF8 (" \xC2\xB7 ");
        }

        [[nodiscard]] juce::String utf8Minus()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92");
        }

        [[nodiscard]] juce::String utf8NegInf()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92\xE2\x88\x9E");
        }

        [[nodiscard]] double wrap01 (double p) noexcept
        {
            p -= std::floor (p);
            return p < 0.0 ? p + 1.0 : p;
        }

        [[nodiscard]] juce::Colour plotSurface() noexcept
        {
            const auto& lk = currentLook();
            return colour::canvas.interpolatedWith (colour::meterTrack, lk.dark ? 0.45f : 0.10f);
        }

        [[nodiscard]] juce::Colour sectionHairline() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.19f);
        }

        [[nodiscard]] juce::Colour strokeLine() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.27f);
        }

        void paintMetalCard (juce::Graphics& g, juce::Rectangle<float> r, float s)
        {
            const auto& lk = currentLook();
            const float rad = std::clamp (11.0f * s, 6.0f, 16.0f);
            const auto base = colour::raised;
            const auto topCol = base.interpolatedWith (colour::text, lk.dark ? 0.045f : 0.01f);
            const auto botCol = base.interpolatedWith (colour::canvas, lk.dark ? 0.14f : 0.04f);
            juce::ColourGradient grad (topCol, r.getX(), r.getY(),
                                       botCol, r.getX(), r.getBottom(), false);
            grad.addColour (0.50, base);
            g.setGradientFill (grad);
            g.fillRoundedRectangle (r, rad);
            g.setColour (sectionHairline());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.0f);
        }

        [[nodiscard]] bool parseNumericInput (const juce::String& raw, double& outVal)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            s = s.replace (utf8Degree(), "");
            s = s.replace ("deg", "").replace ("hz", "").replace ("db", "")
                 .replace ("%", "").replace ("+", "").trim();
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

        [[nodiscard]] juce::String formatRateReadout (double rateHz)
        {
            auto s = juce::String (rateHz, 3);
            if (s.endsWithChar ('0'))
                s = s.dropLastCharacters (1);
            return s;
        }

        juce::Component::SafePointer<juce::DialogWindow>& helpWindowRef()
        {
            static juce::Component::SafePointer<juce::DialogWindow> win;
            return win;
        }

        [[nodiscard]] float measureWrappedHeight (const juce::String& text, const juce::Font& f, float width)
        {
            juce::AttributedString as;
            as.setWordWrap (juce::AttributedString::byWord);
            as.setLineSpacing (2.0f);
            as.append (text, f, colour::text);
            juce::TextLayout tl;
            tl.createLayout (as, std::max (40.0f, width));
            return tl.getHeight();
        }

        void drawWrappedText (juce::Graphics& g, const juce::String& text, const juce::Font& f,
                              juce::Colour col, juce::Rectangle<float> area)
        {
            juce::AttributedString as;
            as.setWordWrap (juce::AttributedString::byWord);
            as.setLineSpacing (2.0f);
            as.append (text, f, col);
            juce::TextLayout tl;
            tl.createLayout (as, std::max (40.0f, area.getWidth()));
            tl.draw (g, area);
        }
    }

    // =========================================================================
    // Pure DSP Math & Formatting Helpers
    // =========================================================================
    double MrTremoloView::evalRawWave (int shapeIdx, double phase) noexcept
    {
        const double p = wrap01 (phase);
        switch (shapeIdx)
        {
            case 1: // Triangle
                if (p < 0.25) return 4.0 * p;
                if (p < 0.75) return 2.0 - 4.0 * p;
                return 4.0 * p - 4.0;
            case 2: // Soft Square
                return std::tanh (4.5 * std::sin (kTwoPi * p)) / std::tanh (4.5);
            case 3: // Saw (falling ramp +1..-1 with 2% soft wrap)
                if (p < 0.02)
                    return -1.0 + 2.0 * (p / 0.02);
                return 1.0 - 2.0 * p;
            case 0: // Sine
            default:
                return std::sin (kTwoPi * p);
        }
    }

    MrTremoloView::StereoGain MrTremoloView::evaluateTargetGain (int modeIdx, int shapeIdx,
                                                                 double phase, float depth,
                                                                 float phaseDeg) noexcept
    {
        const double d = static_cast<double> (std::clamp (depth, 0.0f, 1.0f));
        if (d <= 1.0e-6)
            return { 1.0, 1.0 };

        const double off = static_cast<double> (std::clamp (phaseDeg, 0.0f, 180.0f)) / 360.0;
        if (modeIdx == 1)
        {
            // Constant-power (-3 dB equal-power) AutoPan matching MrTremolo.cpp
            const double w = evalRawWave (shapeIdx, phase + off);
            const double pan = std::clamp (w * d, -1.0, 1.0);
            const double theta = (pan + 1.0) * (kPi * 0.25);
            return { std::cos (theta) * kSqrt2, std::sin (theta) * kSqrt2 };
        }

        // Tremolo: unipolar attenuation with Phase offsetting right channel only
        const double wL = evalRawWave (shapeIdx, phase);
        const double wR = evalRawWave (shapeIdx, phase + off);
        return { 1.0 - 0.5 * d * (1.0 - wL),
                 1.0 - 0.5 * d * (1.0 - wR) };
    }

    MrTremoloView::StereoGain MrTremoloView::SettledCycle::sampleAt (double wrappedPhase) const noexcept
    {
        const double p = wrap01 (wrappedPhase);
        const double fIdx = p * static_cast<double> (resolution);
        const int i0 = std::clamp (static_cast<int> (std::floor (fIdx)), 0, resolution - 1);
        const int i1 = i0 + 1;
        const double frac = fIdx - static_cast<double> (i0);
        const auto& a = samples[static_cast<size_t> (i0)];
        const auto& b = samples[static_cast<size_t> (i1)];
        return { a.left  + (b.left  - a.left)  * frac,
                 a.right + (b.right - a.right) * frac };
    }

    MrTremoloView::SettledCycle MrTremoloView::computeSettledCycle (int modeIdx, int shapeIdx,
                                                                    float depth, float phaseDeg,
                                                                    float smooth, double rateHz) noexcept
    {
        SettledCycle out;
        const double safeRate = std::clamp (std::isfinite (rateHz) ? rateHz : 2.0, 0.01, 40.0);
        const double smoothAmt = static_cast<double> (std::clamp (smooth, 0.0f, 1.0f));
        const double tauSec = (0.8 + 21.2 * smoothAmt) * 0.001;
        const double dtSec = 1.0 / (static_cast<double> (SettledCycle::resolution) * safeRate);
        const double coef = 1.0 - std::exp (-dtSec / std::max (1.0e-6, tauSec));

        double sL = 1.0;
        double sR = 1.0;
        constexpr int n = SettledCycle::resolution;
        constexpr int warmupCycles = 8;
        bool primed = false;

        for (int j = -n * warmupCycles; j <= n; ++j)
        {
            const double p = static_cast<double> (j) / static_cast<double> (n);
            const auto target = evaluateTargetGain (modeIdx, shapeIdx, p, depth, phaseDeg);
            if (! primed)
            {
                sL = target.left;
                sR = target.right;
                primed = true;
            }
            else
            {
                sL += (target.left - sL) * coef;
                sR += (target.right - sR) * coef;
            }
            if (j >= 0)
                out.samples[static_cast<size_t> (j)] = { sL, sR };
        }
        return out;
    }

    double MrTremoloView::effectiveRateHz (bool isSync, float freeRateHz, int syncChoice, double bpm) noexcept
    {
        if (! isSync)
            return static_cast<double> (std::clamp (freeRateHz, 0.1f, 20.0f));
        const double safeBpm = std::clamp (std::isfinite (bpm) && bpm > 0.0 ? bpm : 120.0, 20.0, 300.0);
        const double beats = dsp::mrTremolo::syncChoiceBeats (syncChoice);
        const double periodSec = (60.0 / safeBpm) * beats;
        return std::clamp (1.0 / std::max (0.005, periodSec), 0.01, 40.0);
    }

    juce::String MrTremoloView::formatParamValue (int paramIndex, double value)
    {
        switch (paramIndex)
        {
            case dsp::mrTremolo::modeIndex:
                return juce::roundToInt (value) == 1 ? "AutoPan" : "Tremolo";
            case dsp::mrTremolo::syncIndex:
                return value >= 0.5 ? "Sync" : "Free";
            case dsp::mrTremolo::rateIndex:
                return juce::String (std::clamp (value, 0.1, 20.0), 2) + " Hz";
            case dsp::mrTremolo::syncRateIndex:
                return kSyncRateNames[std::clamp (juce::roundToInt (value), 0, 10)];
            case dsp::mrTremolo::depthIndex:
            case dsp::mrTremolo::smoothIndex:
                return juce::String (juce::roundToInt (std::clamp (value, 0.0, 1.0) * 100.0)) + "%";
            case dsp::mrTremolo::shapeIndex:
                return kShapeNames[std::clamp (juce::roundToInt (value), 0, 3)];
            case dsp::mrTremolo::phaseIndex:
                return juce::String (juce::roundToInt (std::clamp (value, 0.0, 180.0))) + utf8Degree();
            case dsp::mrTremolo::outputIndex:
            {
                const double clamped = std::clamp (value, -12.0, 12.0);
                if (std::abs (clamped) < 0.05)
                    return "0.0 dB";
                const bool oneDec = std::abs (clamped * 10.0 - std::round (clamped * 10.0)) < 1.0e-4;
                return (clamped > 0.0 ? "+" : "") + juce::String (clamped, oneDec ? 1 : 2) + " dB";
            }
            default:
                return juce::String (value, 2);
        }
    }

    juce::String MrTremoloView::formatPeakDb (float peakLinear)
    {
        if (! std::isfinite (peakLinear) || peakLinear <= 1.0e-6f)
            return utf8NegInf();
        const double db = 20.0 * std::log10 (static_cast<double> (peakLinear));
        if (db <= -119.99)
            return utf8NegInf();
        if (std::abs (db) < 0.05)
            return "0.0";
        return (db >= 0.05 ? "+" : "") + juce::String (db, 1);
    }

    // =========================================================================
    // Default Scale Persistence
    // =========================================================================
    float MrTremoloView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrTremoloDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrTremoloView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrTremoloDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrTremoloView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrTremoloDefaultScale);
        props.saveIfNeeded();
    }

    // =========================================================================
    // Local v5.1 Rotary Knob LookAndFeel (zero hardcoded hex)
    // =========================================================================
    struct MrTremoloView::KnobLookAndFeel final : public juce::LookAndFeel_V4
    {
        explicit KnobLookAndFeel (MrTremoloView& o) : owner (o) {}

        struct CachedKnob
        {
            juce::Image img;
            int w = 0, h = 0;
            int posQ = -1;
            bool bypassed = false;
            bool focused = false;
            bool compact = false;
            juce::String lookId;
            juce::uint32 accentArgb = 0;
        };

        std::array<CachedKnob, 9> cache {};

        void invalidateAll()
        {
            for (auto& c : cache)
                c.img = {};
        }

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                               float startAngle, float endAngle, juce::Slider& s) override
        {
            if (w <= 0 || h <= 0)
                return;
            const int paramIdx = std::clamp (static_cast<int> (s.getProperties().getWithDefault ("trParamIndex", 0)), 0, 8);
            const bool focused = s.hasKeyboardFocus (false) || owner.focusOverrideForTest == paramIdx;
            const bool compact = owner.currentScale() < 0.70f;
            const int posQ = juce::roundToInt (pos * 2048.0f);
            const auto& lk = currentLook();
            const auto accentArgb = owner.semanticColourForParam (paramIdx).getARGB();

            auto& entry = cache[static_cast<size_t> (paramIdx)];
            const bool valid = entry.img.isValid()
                            && entry.w == w && entry.h == h
                            && entry.posQ == posQ
                            && entry.bypassed == owner.bypassed
                            && entry.focused == focused
                            && entry.compact == compact
                            && entry.lookId == lk.id
                            && entry.accentArgb == accentArgb;

            if (! valid)
            {
                entry.img = juce::Image (juce::Image::ARGB, w, h, true);
                juce::Graphics ig (entry.img);
                renderKnobUncached (ig, 0, 0, w, h, pos, startAngle, endAngle, paramIdx, focused, compact);
                entry.w = w;
                entry.h = h;
                entry.posQ = posQ;
                entry.bypassed = owner.bypassed;
                entry.focused = focused;
                entry.compact = compact;
                entry.lookId = lk.id;
                entry.accentArgb = accentArgb;
            }
            g.drawImageAt (entry.img, x, y);
        }

        void renderKnobUncached (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                 float startAngle, float endAngle, int paramIdx,
                                 bool focused, bool compact)
        {
            const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
            const float side = std::min (bounds.getWidth(), bounds.getHeight());
            const bool bipolar = (paramIdx == dsp::mrTremolo::outputIndex);
            const bool isSyncRate = (paramIdx == dsp::mrTremolo::syncRateIndex);
            const float arcR = side * (34.0f / 94.0f);
            const float sc = arcR / 34.0f;
            const auto centre = bounds.getCentre();
            const float angle = startAngle + pos * (endAngle - startAngle);
            const float zeroAngle = bipolar ? (0.5f * (startAngle + endAngle)) : startAngle;
            const auto activeCol = owner.semanticColourForParam (paramIdx);

            const auto& lk = currentLook();
            const juce::Colour dialBase = colour::control.interpolatedWith (colour::text, lk.dark ? 0.04f : -0.02f);
            const juce::Colour shade = colour::canvas.darker (lk.dark ? 0.65f : 0.22f);
            const juce::Colour plotCol = plotSurface();
            const juce::Colour ringBg = strokeLine();

            // 1. Cast shadow + dark collar bezel
            {
                const float shR = 44.0f * sc;
                const auto shC = centre.translated (0.0f, 5.5f * sc);
                juce::ColourGradient shGrad (shade.withAlpha (lk.dark ? 0.88f : 0.24f), shC.x, shC.y,
                                             shade.withAlpha (0.0f), shC.x + shR, shC.y, true);
                g.setGradientFill (shGrad);
                g.fillEllipse (juce::Rectangle<float> (shR * 2.0f, shR * 2.0f).withCentre (shC));

                const float bezelR = 36.0f * sc;
                g.setColour (plotCol);
                g.fillEllipse (juce::Rectangle<float> (bezelR * 2.0f, bezelR * 2.0f).withCentre (centre));
                g.setColour (shade.withAlpha (lk.dark ? 0.85f : 0.35f));
                g.drawEllipse (juce::Rectangle<float> (bezelR * 2.0f, bezelR * 2.0f).withCentre (centre),
                               std::max (0.8f, 1.2f * sc));
            }

            // 2. Radial scale ticks (11 major ticks for Sync Rate, 31 ticks for continuous dials)
            const int ticks = isSyncRate ? 10 : 30;
            for (int j = 0; j <= ticks; ++j)
            {
                const bool major = isSyncRate || (j % 5 == 0);
                if (! major && compact && (j % 2 != 0))
                    continue;
                const float frac = static_cast<float> (j) / static_cast<float> (ticks);
                const float ta = startAngle + frac * (endAngle - startAngle);
                const float rIn  = arcR + 5.0f * sc;
                const float rOut = arcR + (major ? 10.0f : 6.5f) * sc;
                g.setColour (major ? colour::textDim : ringBg);
                g.drawLine ({ centre.getPointOnCircumference (rIn, ta),
                              centre.getPointOnCircumference (rOut, ta) },
                            std::max (0.7f, (major ? 1.7f : 1.15f) * sc));
            }

            // 3. Soft glow + track arc + active value arc
            {
                juce::Path track;
                track.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
                g.setColour (ringBg);
                g.strokePath (track, juce::PathStrokeType (std::max (1.8f, 3.3f * sc),
                                                           juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
            }
            if (std::abs (angle - zeroAngle) > 0.01f)
            {
                juce::Path valArc;
                valArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f,
                                      std::min (zeroAngle, angle), std::max (zeroAngle, angle), true);
                if (lk.dark && ! owner.bypassed)
                {
                    g.setColour (activeCol.withAlpha (0.06f));
                    g.strokePath (valArc, juce::PathStrokeType (12.0f * sc, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    g.setColour (activeCol.withAlpha (0.14f));
                    g.strokePath (valArc, juce::PathStrokeType (7.5f * sc, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }
                g.setColour (activeCol);
                g.strokePath (valArc, juce::PathStrokeType (std::max (2.0f, 3.7f * sc),
                                                            juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));
            }

            // 4. Outer metallic rim, recessed batten, concentric rings & radial dome face
            {
                const float outerR = 31.0f * sc;
                juce::ColourGradient outerGrad (dialBase.interpolatedWith (colour::text, 0.55f), centre.x, centre.y - outerR,
                                                dialBase.interpolatedWith (colour::text, 0.25f), centre.x, centre.y + outerR, false);
                outerGrad.addColour (0.33, dialBase);
                outerGrad.addColour (0.67, shade);
                g.setGradientFill (outerGrad);
                g.fillEllipse (juce::Rectangle<float> (outerR * 2.0f, outerR * 2.0f).withCentre (centre));
                g.setColour (shade.withAlpha (0.9f));
                g.drawEllipse (juce::Rectangle<float> (outerR * 2.0f, outerR * 2.0f).withCentre (centre), std::max (0.6f, 1.1f * sc));

                const float batR = 29.0f * sc;
                juce::ColourGradient batGrad (dialBase.interpolatedWith (colour::text, 0.16f),
                                              centre.x - batR * 0.1f, centre.y - batR * 0.4f,
                                              plotCol,
                                              centre.x + batR * 0.6f, centre.y + batR * 0.6f, true);
                batGrad.addColour (0.50, dialBase.interpolatedWith (plotCol, 0.42f));
                g.setGradientFill (batGrad);
                g.fillEllipse (juce::Rectangle<float> (batR * 2.0f, batR * 2.0f).withCentre (centre));

                if (! compact && side >= 64.0f)
                {
                    g.setColour (plotCol.interpolatedWith (colour::text, 0.14f).withAlpha (0.55f));
                    for (int k = 0; k < 4; ++k)
                    {
                        const float rr = (28.0f - static_cast<float> (k) * 1.25f) * sc;
                        g.drawEllipse (juce::Rectangle<float> (rr * 2.0f, rr * 2.0f).withCentre (centre), 0.5f * sc);
                    }
                }

                const float faceR = 23.0f * sc;
                juce::ColourGradient faceGrad (dialBase.brighter (lk.dark ? 0.18f : 0.28f),
                                               centre.x - faceR * 0.1f, centre.y - faceR * 0.42f,
                                               dialBase.interpolatedWith (shade, lk.dark ? 0.45f : 0.18f),
                                               centre.x + faceR * 0.6f, centre.y + faceR * 0.65f, true);
                faceGrad.addColour (0.50, dialBase);
                g.setGradientFill (faceGrad);
                g.fillEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre));
                g.setColour (sectionHairline());
                g.drawEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre), std::max (0.5f, 0.8f * sc));
            }

            // 5. Crisp pointer line & colored endpoint indicator dot
            {
                const auto p0 = centre.getPointOnCircumference (12.0f * sc, angle);
                const auto p1 = centre.getPointOnCircumference (29.0f * sc, angle);
                g.setColour (colour::text);
                g.drawLine ({ p0, p1 }, std::max (1.6f, 3.0f * sc));

                const auto dotPt = centre.getPointOnCircumference (arcR, angle);
                const float dotR = std::max (1.8f, 3.2f * sc);
                g.setColour (activeCol);
                g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt));
                g.setColour (plotCol);
                g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt), std::max (0.6f, 1.0f * sc));
            }

            // 6. High-contrast keyboard focus ring
            if (focused)
            {
                const float focusR = arcR + 11.5f * sc;
                g.setColour (colour::accent);
                g.drawEllipse (juce::Rectangle<float> (focusR * 2.0f, focusR * 2.0f).withCentre (centre),
                               std::max (1.4f, 1.8f * sc));
            }
        }

        MrTremoloView& owner;
    };

    // =========================================================================
    // Binary Segmented Control (MODE: Tremolo|AutoPan, CLOCK: Free|Sync)
    // =========================================================================
    struct MrTremoloView::BinarySegmented final : public juce::Component, public juce::SettableTooltipClient
    {
        BinarySegmented (MrTremoloView& o, juce::String optA, juce::String optB,
                         bool lightenAccentInDark, int focusParamIdx)
            : owner (o), labelA (std::move (optA)), labelB (std::move (optB)),
              lighten (lightenAccentInDark), paramIdx (focusParamIdx)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void setSelected (int idx)
        {
            const int clamped = std::clamp (idx, 0, 1);
            if (selected != clamped)
            {
                selected = clamped;
                repaint();
            }
        }

        std::function<void (int)> onSelect;

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = std::min (r.getWidth() / 197.0f, r.getHeight() / 34.0f);
            const float rad = std::clamp (7.0f * s, 4.0f, 12.0f);
            const float innerRad = std::clamp (5.0f * s, 3.0f, 9.0f);
            const float pad = std::max (2.0f, 3.0f * s);

            g.setColour (plotSurface());
            g.fillRoundedRectangle (r, rad);
            const bool focused = hasKeyboardFocus (false) || owner.focusOverrideForTest == paramIdx;
            g.setColour (focused ? colour::accent : strokeLine());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, focused ? 1.8f : 1.0f);

            const float halfW = (r.getWidth() - pad * 2.0f) * 0.5f;
            const auto segA = juce::Rectangle<float> (r.getX() + pad, r.getY() + pad, halfW, r.getHeight() - pad * 2.0f);
            const auto segB = juce::Rectangle<float> (r.getX() + pad + halfW, r.getY() + pad, halfW, r.getHeight() - pad * 2.0f);

            const auto& lk = currentLook();
            const auto pillCol = (lighten && lk.dark)
                                     ? colour::accent.interpolatedWith (colour::text, 0.16f)
                                     : colour::accent;
            g.setColour (pillCol);
            g.fillRoundedRectangle (selected == 0 ? segA : segB, innerRad);

            const float fSize = std::clamp (13.5f * s, 9.0f, 18.0f);
            g.setFont (font (fSize, Weight::semibold));
            const auto onInk = textOnColour (pillCol);
            g.setColour (selected == 0 ? onInk : colour::textDim);
            g.drawText (labelA, segA, juce::Justification::centred, true);
            g.setColour (selected == 1 ? onInk : colour::textDim);
            g.drawText (labelB, segB, juce::Justification::centred, true);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const int next = e.position.x >= static_cast<float> (getWidth()) * 0.5f ? 1 : 0;
            if (next != selected && onSelect)
                onSelect (next);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey || k == juce::KeyPress::upKey)
            {
                if (selected != 0 && onSelect) onSelect (0);
                return true;
            }
            if (k == juce::KeyPress::rightKey || k == juce::KeyPress::downKey)
            {
                if (selected != 1 && onSelect) onSelect (1);
                return true;
            }
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                if (onSelect) onSelect (1 - selected);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrTremoloView& owner;
        juce::String labelA, labelB;
        bool lighten = false;
        int paramIdx = 0;
        int selected = 0;
    };

    // =========================================================================
    // Clickable Value Readout Pill (Inline Text Entry or Sync Division Menu)
    // =========================================================================
    struct MrTremoloView::ValueReadout final : public juce::Component, public juce::SettableTooltipClient
    {
        ValueReadout (MrTremoloView& o, int pIdx) : owner (o), paramIdx (pIdx)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void setDisplayText (const juce::String& t)
        {
            if (displayText != t)
            {
                displayText = t;
                repaint();
            }
        }

        void openEditorOrMenu()
        {
            if (paramIdx == dsp::mrTremolo::syncRateIndex)
            {
                owner.showSyncRateMenu (*this);
                return;
            }
            if (editor != nullptr)
                return;

            editor = std::make_unique<juce::TextEditor>();
            editor->setMultiLine (false);
            editor->setSelectAllWhenFocused (true);
            editor->setJustification (juce::Justification::centred);
            const float s = owner.currentScale();
            editor->setFont (monoFont (std::clamp (13.0f * s, 9.0f, 17.0f)));
            editor->setColour (juce::TextEditor::backgroundColourId, plotSurface());
            editor->setColour (juce::TextEditor::textColourId, colour::text);
            editor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            editor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);

            const float cur = owner.currentParamValue (paramIdx);
            juce::String initText;
            if (paramIdx == dsp::mrTremolo::depthIndex || paramIdx == dsp::mrTremolo::smoothIndex)
                initText = juce::String (juce::roundToInt (cur * 100.0f));
            else if (paramIdx == dsp::mrTremolo::phaseIndex)
                initText = juce::String (juce::roundToInt (cur));
            else if (paramIdx == dsp::mrTremolo::rateIndex)
                initText = juce::String (cur, 2);
            else
                initText = juce::String (cur, 1);

            editor->setText (initText, false);
            editor->setBounds (getLocalBounds());
            editor->onReturnKey = [this]
            {
                const auto txt = editor != nullptr ? editor->getText() : juce::String();
                closeEditor();
                (void) owner.commitValueText (paramIdx, txt);
            };
            editor->onEscapeKey = [this] { closeEditor(); };
            editor->onFocusLost = [this]
            {
                if (closing) return;
                const auto txt = editor != nullptr ? editor->getText() : juce::String();
                closeEditor();
                (void) owner.commitValueText (paramIdx, txt);
            };
            addAndMakeVisible (*editor);
            editor->grabKeyboardFocus();
            editor->selectAll();
        }

        void closeEditor()
        {
            if (editor == nullptr)
                return;
            closing = true;
            editor.reset();
            closing = false;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float rad = std::clamp (5.0f * s, 3.0f, 8.0f);
            g.setColour (plotSurface());
            g.fillRoundedRectangle (r, rad);
            const bool focused = hasKeyboardFocus (false);
            g.setColour (focused ? colour::accent : (hovering ? strokeLine() : sectionHairline()));
            g.drawRoundedRectangle (r.reduced (0.5f), rad, focused ? 1.6f : 1.0f);

            const auto col = owner.readableAccent (owner.semanticColourForParam (paramIdx));
            g.setColour (col);
            g.setFont (monoFont (std::clamp (13.6f * s, 9.0f, 18.0f)));
            g.drawText (displayText, r.reduced (3.0f * s, 0.0f), juce::Justification::centred, true);
        }

        void resized() override
        {
            if (editor != nullptr)
                editor->setBounds (getLocalBounds());
        }

        void mouseDown (const juce::MouseEvent&) override { openEditorOrMenu(); }
        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                openEditorOrMenu();
                return true;
            }
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                owner.stepParamByKey (paramIdx, 1, k.getModifiers().isShiftDown());
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.stepParamByKey (paramIdx, -1, k.getModifiers().isShiftDown());
                return true;
            }
            return false;
        }

        MrTremoloView& owner;
        int paramIdx = 0;
        juce::String displayText;
        bool hovering = false;
        bool closing = false;
        std::unique_ptr<juce::TextEditor> editor;
    };

    // =========================================================================
    // Raw Single-Cycle LFO Preview (always readable even at Depth = 0%)
    // =========================================================================
    struct MrTremoloView::ShapePreview final : public juce::Component
    {
        explicit ShapePreview (MrTremoloView& o) : owner (o)
        {
            setInterceptsMouseClicks (false, false);
        }

        void invalidate()
        {
            cacheDirty = true;
            repaint();
        }

        void ensureCache()
        {
            const auto r = getLocalBounds().toFloat();
            if (! cacheDirty && r == cachedBounds)
                return;
            cachedBounds = r;
            cacheDirty = false;
            linePath.clear();
            fillPath.clear();
            if (r.getWidth() < 12.0f || r.getHeight() < 10.0f)
                return;

            const float padX = std::max (3.0f, r.getWidth() * (5.0f / 240.0f));
            const float x0 = r.getX() + padX;
            const float w = r.getWidth() - 2.0f * padX;
            const float midY = r.getCentreY();
            const float ampY = r.getHeight() * (21.0f / 57.0f);
            const float bottomY = r.getBottom() - std::max (2.0f, r.getHeight() * (4.0f / 57.0f));

            constexpr int n = 200;
            for (int i = 0; i <= n; ++i)
            {
                const double u = static_cast<double> (i) / static_cast<double> (n);
                const float px = x0 + static_cast<float> (u) * w;
                const float py = midY - static_cast<float> (MrTremoloView::evalRawWave (owner.shape, u)) * ampY;
                if (i == 0)
                {
                    linePath.startNewSubPath (px, py);
                    fillPath.startNewSubPath (px, py);
                }
                else
                {
                    linePath.lineTo (px, py);
                    fillPath.lineTo (px, py);
                }
            }
            fillPath.lineTo (x0 + w, bottomY);
            fillPath.lineTo (x0, bottomY);
            fillPath.closeSubPath();
        }

        void paint (juce::Graphics& g) override
        {
            const int w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0)
                return;
            if (cacheDirty || ! cachedImage.isValid() || cachedImage.getWidth() != w || cachedImage.getHeight() != h)
            {
                ensureCache();
                cachedImage = juce::Image (juce::Image::ARGB, w, h, true);
                juce::Graphics ig (cachedImage);
                const auto r = getLocalBounds().toFloat();
                const float s = owner.currentScale();
                const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);
                const auto plotCol = plotSurface();

                ig.setColour (plotCol);
                ig.fillRoundedRectangle (r, rad);
                ig.setColour (sectionHairline());
                ig.drawRoundedRectangle (r.reduced (0.5f), rad, 1.0f);

                const float padX = std::max (3.0f, r.getWidth() * (5.0f / 240.0f));
                const float x0 = r.getX() + padX;
                const float pw = r.getWidth() - 2.0f * padX;
                const float topY = r.getY() + 2.0f;
                const float botY = r.getBottom() - 2.0f;

                for (int i = 1; i < 8; ++i)
                {
                    const float gx = x0 + pw * (static_cast<float> (i) / 8.0f);
                    ig.setColour (plotCol.interpolatedWith (colour::text, (i % 2 != 0) ? 0.05f : 0.13f));
                    ig.drawLine (gx, topY, gx, botY, 1.0f);
                }
                ig.setColour (sectionHairline());
                ig.drawLine (x0, r.getCentreY(), x0 + pw, r.getCentreY(), 1.0f);

                const auto col = owner.primaryAccent();
                juce::ColourGradient wash (col.withAlpha (0.18f), r.getX(), r.getY(),
                                           col.withAlpha (0.012f), r.getX(), r.getBottom(), false);
                wash.addColour (0.50, col.withAlpha (0.075f));
                ig.setGradientFill (wash);
                ig.fillPath (fillPath);

                ig.setColour (col);
                ig.strokePath (linePath, juce::PathStrokeType (std::max (1.4f, 2.25f * s),
                                                               juce::PathStrokeType::curved,
                                                               juce::PathStrokeType::rounded));
            }
            g.drawImageAt (cachedImage, 0, 0);
        }

        void resized() override { cacheDirty = true; }

        MrTremoloView& owner;
        bool cacheDirty = true;
        juce::Rectangle<float> cachedBounds;
        juce::Path linePath, fillPath;
        juce::Image cachedImage;
    };

    // =========================================================================
    // Four Exclusive Waveform Buttons (Sine, Triangle, Soft Square, Saw)
    // =========================================================================
    struct MrTremoloView::WaveformSelector final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit WaveformSelector (MrTremoloView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Waveform selector: Sine, Triangle, Soft Square, Saw");
            setTooltip ("Choose LFO waveform shape (Left/Right arrows or click)");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        [[nodiscard]] juce::Rectangle<float> buttonRect (int j) const noexcept
        {
            const auto r = getLocalBounds().toFloat();
            const float gap = std::max (4.0f, r.getWidth() * (7.0f / 413.0f));
            const float bw = (r.getWidth() - 3.0f * gap) * 0.25f;
            return { r.getX() + static_cast<float> (j) * (bw + gap), r.getY(), bw, r.getHeight() };
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const float rad = std::clamp (7.0f * s, 4.0f, 11.0f);
            const auto activeCol = owner.primaryAccent();
            const auto plotCol = plotSurface();
            const bool focused = hasKeyboardFocus (false) || owner.focusOverrideForTest == dsp::mrTremolo::shapeIndex;

            for (int j = 0; j < 4; ++j)
            {
                const auto br = buttonRect (j);
                const bool on = (j == owner.shape);
                const bool hov = (j == hoverIdx);

                const auto fill = on
                    ? plotCol.interpolatedWith (activeCol, currentLook().dark ? 0.11f : 0.12f)
                    : (hov ? colour::controlHover : colour::control);
                g.setColour (fill);
                g.fillRoundedRectangle (br, rad);

                g.setColour (on ? activeCol : (hov ? colour::lineStrong : strokeLine()));
                g.drawRoundedRectangle (br.reduced (0.5f), rad, on ? std::max (1.2f, 1.45f * s) : 1.0f);

                // Vector 1-cycle line icon
                const float iconW = std::min (br.getWidth() * 0.56f, 52.0f * s);
                const float iconH = std::min (br.getHeight() * 0.34f, 20.0f * s);
                const float ix0 = br.getCentreX() - iconW * 0.5f;
                const float iyMid = br.getY() + br.getHeight() * 0.35f;

                juce::Path p;
                constexpr int steps = 48;
                for (int k = 0; k <= steps; ++k)
                {
                    const double u = static_cast<double> (k) / static_cast<double> (steps);
                    const float px = ix0 + static_cast<float> (u) * iconW;
                    const float py = iyMid - static_cast<float> (MrTremoloView::evalRawWave (j, u)) * (iconH * 0.5f);
                    if (k == 0) p.startNewSubPath (px, py);
                    else p.lineTo (px, py);
                }
                g.setColour (on ? activeCol : colour::textDim);
                g.strokePath (p, juce::PathStrokeType (std::max (1.3f, 2.1f * s),
                                                       juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));

                const auto textRect = br.withTop (br.getY() + br.getHeight() * 0.58f).reduced (2.0f, 1.0f);
                g.setColour (on ? owner.readableAccent (activeCol) : colour::text);
                g.setFont (font (std::clamp (13.0f * s, 8.5f, 17.0f), Weight::semibold));
                g.drawText (kShapeNames[j], textRect, juce::Justification::centred, true);

                if (focused && on)
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (br.reduced (1.5f), rad, 1.6f);
                }
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            int next = -1;
            for (int j = 0; j < 4; ++j)
                if (buttonRect (j).contains (e.position))
                    next = j;
            if (next != hoverIdx)
            {
                hoverIdx = next;
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverIdx != -1)
            {
                hoverIdx = -1;
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            for (int j = 0; j < 4; ++j)
            {
                if (buttonRect (j).contains (e.position))
                {
                    owner.selectShape (j);
                    break;
                }
            }
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey || k == juce::KeyPress::upKey)
            {
                owner.selectShape ((owner.shape + 3) % 4);
                return true;
            }
            if (k == juce::KeyPress::rightKey || k == juce::KeyPress::downKey || k == juce::KeyPress::spaceKey)
            {
                owner.selectShape ((owner.shape + 1) % 4);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.selectShape (0);
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                owner.selectShape (3);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrTremoloView& owner;
        int hoverIdx = -1;
    };

    // =========================================================================
    // Stereo Post-Insert Output Peak Meter (rendered ONLY when real peaks exist)
    // =========================================================================
    struct MrTremoloView::OutputMeter final : public juce::Component
    {
        explicit OutputMeter (MrTremoloView& o) : owner (o)
        {
            setInterceptsMouseClicks (false, false);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            paintMetalCard (g, r, s);

            const float sx = r.getWidth() / 226.0f;
            const float sy = r.getHeight() / 96.0f;
            const auto plotCol = plotSurface();

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.8f * s, 8.0f, 15.0f), Weight::semibold));
            g.drawText ("OUTPUT",
                        juce::Rectangle<float> (r.getX() + 14.0f * sx, r.getY() + 8.0f * sy, 82.0f * sx, 16.0f * sy),
                        juce::Justification::centredLeft, true);

            if (s >= 0.70f)
            {
                g.setFont (font (std::clamp (11.5f * s, 8.0f, 14.5f), Weight::medium));
                g.drawText ("Peak" + utf8Middot() + "dBFS",
                            juce::Rectangle<float> (r.getX() + 92.0f * sx, r.getY() + 8.0f * sy, 120.0f * sx, 16.0f * sy),
                            juce::Justification::centredRight, true);
            }

            const float peaks[2] { owner.insertTelemetry.peakL, owner.insertTelemetry.peakR };
            const char* chLabels[2] { "L", "R" };
            const juce::Colour chCols[2] { owner.primaryAccent(), owner.rightChannelColour() };

            const float barX = r.getX() + 30.0f * sx;
            const float barW = 122.0f * sx;
            const float barH = std::max (6.0f, 10.0f * sy);
            const float zeroX = barX + barW * (48.0f / 54.0f);

            juce::ColourGradient meterGrad (owner.rightChannelColour(), barX, 0.0f,
                                            colour::danger, barX + barW, 0.0f, false);
            meterGrad.addColour (0.71, colour::accent);
            meterGrad.addColour (0.88, colour::warning);

            for (int j = 0; j < 2; ++j)
            {
                const float cy = r.getY() + (40.0f + 26.0f * static_cast<float> (j)) * sy;
                const float pk = std::max (0.0f, peaks[j]);
                const double db = pk > 1.0e-6f ? 20.0 * std::log10 (static_cast<double> (pk)) : -120.0;
                const float norm = static_cast<float> (std::clamp ((db + 48.0) / 54.0, 0.0, 1.0));
                const float fillW = barW * norm;

                g.setColour (chCols[j]);
                g.setFont (font (std::clamp (13.0f * s, 8.5f, 16.0f), Weight::semibold));
                g.drawText (chLabels[j],
                            juce::Rectangle<float> (r.getX() + 12.0f * sx, cy - 8.0f * sy, 16.0f * sx, 16.0f * sy),
                            juce::Justification::centredLeft, true);

                const auto track = juce::Rectangle<float> (barX, cy - barH * 0.5f, barW, barH);
                g.setColour (plotCol);
                g.fillRoundedRectangle (track, 2.0f * s);
                g.setColour (sectionHairline());
                g.drawRoundedRectangle (track, 2.0f * s, 1.0f);

                if (fillW > 0.5f)
                {
                    g.setGradientFill (meterGrad);
                    g.fillRoundedRectangle (juce::Rectangle<float> (barX, track.getY(), fillW, barH), 2.0f * s);
                }

                // 27 crisp LED segment dividers
                g.setColour (plotCol);
                constexpr int segs = 27;
                for (int k = 1; k < segs; ++k)
                {
                    const float sxLine = barX + barW * (static_cast<float> (k) / static_cast<float> (segs));
                    g.drawLine (sxLine, track.getY(), sxLine, track.getBottom(), std::max (0.8f, 0.95f * sx));
                }

                // Red 0 dBFS tick mark
                g.setColour (colour::danger);
                g.drawLine (zeroX, cy - 7.0f * sy, zeroX, cy + 7.0f * sy, std::max (1.1f, 1.3f * s));

                // Monospace dBFS readout
                g.setColour (pk > 1.0f ? colour::danger : colour::text);
                g.setFont (monoFont (std::clamp (12.8f * s, 8.5f, 16.0f)));
                g.drawText (MrTremoloView::formatPeakDb (pk),
                            juce::Rectangle<float> (barX + barW + 4.0f * sx, cy - 9.0f * sy,
                                                    r.getRight() - (barX + barW + 14.0f * sx), 18.0f * sy),
                            juce::Justification::centredRight, true);
            }
        }

        MrTremoloView& owner;
    };

    // =========================================================================
    // Local Display Span Selector (1 | 2 | 4 bars or cycles; NEVER a DSP param)
    // =========================================================================
    struct MrTremoloView::SpanSegmented final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit SpanSegmented (MrTremoloView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Rhythm display span: 1, 2, or 4");
            setTooltip ("Viewing window only (bars in Sync, cycles in Free). Never changes audio or presets.");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);
            const float innerRad = std::clamp (4.0f * s, 2.5f, 7.0f);
            const float pad = std::max (1.5f, 2.0f * s);

            g.setColour (plotSurface());
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : strokeLine());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const float cellW = (r.getWidth() - pad * 2.0f) / 3.0f;
            const int spans[3] { 1, 2, 4 };
            const auto activeTextCol = owner.primaryAccent();

            for (int j = 0; j < 3; ++j)
            {
                const auto cell = juce::Rectangle<float> (r.getX() + pad + static_cast<float> (j) * cellW,
                                                          r.getY() + pad, cellW, r.getHeight() - pad * 2.0f);
                const bool on = (owner.localSpan == spans[j]);
                if (on)
                {
                    g.setColour (colour::control);
                    g.fillRoundedRectangle (cell, innerRad);
                    g.setColour (colour::lineStrong);
                    g.drawRoundedRectangle (cell.reduced (0.4f), innerRad, 1.0f);
                }
                g.setColour (on ? activeTextCol : colour::textDim);
                g.setFont (font (std::clamp (13.0f * s, 8.5f, 16.0f), Weight::semibold));
                g.drawText (juce::String (spans[j]), cell, juce::Justification::centred, true);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const int idx = std::clamp (static_cast<int> (e.position.x / (static_cast<float> (getWidth()) / 3.0f)), 0, 2);
            const int spans[3] { 1, 2, 4 };
            owner.setDisplaySpan (spans[idx]);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const int spans[3] { 1, 2, 4 };
            int curIdx = owner.localSpan == 1 ? 0 : (owner.localSpan == 2 ? 1 : 2);
            if (k == juce::KeyPress::leftKey || k == juce::KeyPress::downKey)
            {
                owner.setDisplaySpan (spans[std::max (0, curIdx - 1)]);
                return true;
            }
            if (k == juce::KeyPress::rightKey || k == juce::KeyPress::upKey)
            {
                owner.setDisplaySpan (spans[std::min (2, curIdx + 1)]);
                return true;
            }
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                owner.setDisplaySpan (spans[(curIdx + 1) % 3]);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrTremoloView& owner;
    };

    // =========================================================================
    // Full-Width Smoothed Stereo Gain Rhythm Plot (Cached Paths + Partial Playhead Repaint)
    // =========================================================================
    struct MrTremoloView::RhythmPlot final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit RhythmPlot (MrTremoloView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Rhythm smoothed stereo gain plot");
            setTooltip ("Drag or use Left/Right arrows to inspect smoothed L/R gain percentages");
            setMouseCursor (juce::MouseCursor::CrosshairCursor);
        }

        void invalidateGeometry()
        {
            pathsDirty = true;
            repaint();
        }

        [[nodiscard]] juce::Rectangle<float> plotInnerRect() const noexcept
        {
            const auto r = getLocalBounds().toFloat();
            const float padX = std::max (4.0f, r.getWidth() * (8.0f / 908.0f));
            const bool compact = owner.currentScale() < 0.70f;
            const float topY = r.getY() + r.getHeight() * (compact ? (5.0f / 83.0f) : (6.0f / 83.0f));
            const float botY = r.getY() + r.getHeight() * (compact ? (60.0f / 83.0f) : (66.0f / 83.0f));
            return { r.getX() + padX, topY, std::max (10.0f, r.getWidth() - 2.0f * padX), std::max (10.0f, botY - topY) };
        }

        [[nodiscard]] juce::Rectangle<int> playheadDirtyStrip (double normA, double normB) const noexcept
        {
            const auto inner = plotInnerRect();
            const float xA = inner.getX() + static_cast<float> (std::clamp (normA, 0.0, 1.0)) * inner.getWidth();
            const float xB = inner.getX() + static_cast<float> (std::clamp (normB, 0.0, 1.0)) * inner.getWidth();
            const float pad = std::max (8.0f, 10.0f * owner.currentScale());
            const int x0 = std::max (0, static_cast<int> (std::floor (std::min (xA, xB) - pad)));
            const int x1 = std::min (getWidth(), static_cast<int> (std::ceil (std::max (xA, xB) + pad)));
            return { x0, 0, std::max (1, x1 - x0), getHeight() };
        }

        void ensurePaths()
        {
            const auto r = getLocalBounds().toFloat();
            if (! pathsDirty && r == cachedBounds)
                return;
            cachedBounds = r;
            pathsDirty = false;
            pathL.clear();
            fillL.clear();
            pathR.clear();
            pathRDashed.clear();
            fillR.clear();
            if (r.getWidth() < 16.0f || r.getHeight() < 16.0f)
                return;

            owner.ensureSettledCycle();
            const auto inner = plotInnerRect();
            const double totalCycles = owner.computeWindowCycles();
            const double maxGain = (owner.mode == 1) ? kSqrt2 : 1.0;
            const bool merged = owner.channelsMerged();
            const float s = owner.currentScale();

            // Preserve narrow peaks at high cycle counts by sampling >= 48 pts/cycle (clamped to 4096)
            const int rawPts = static_cast<int> (std::ceil (totalCycles * 48.0));
            const int numPts = std::clamp (std::max (768, rawPts), 768, 4096);
            cachedStrokeW = std::max (1.1f, (totalCycles > 36.0 ? 1.45f : 2.15f) * s);

            for (int i = 0; i <= numPts; ++i)
            {
                const double u = static_cast<double> (i) / static_cast<double> (numPts);
                const auto gPair = owner.settledCache.sampleAt (u * totalCycles);
                const float px = inner.getX() + static_cast<float> (u) * inner.getWidth();
                const float yL = inner.getBottom() - static_cast<float> (std::clamp (gPair.left / maxGain, 0.0, 1.0)) * inner.getHeight();
                if (i == 0)
                {
                    pathL.startNewSubPath (px, yL);
                    fillL.startNewSubPath (px, yL);
                }
                else
                {
                    pathL.lineTo (px, yL);
                    fillL.lineTo (px, yL);
                }
                if (! merged)
                {
                    const float yR = inner.getBottom() - static_cast<float> (std::clamp (gPair.right / maxGain, 0.0, 1.0)) * inner.getHeight();
                    if (i == 0)
                    {
                        pathR.startNewSubPath (px, yR);
                        fillR.startNewSubPath (px, yR);
                    }
                    else
                    {
                        pathR.lineTo (px, yR);
                        fillR.lineTo (px, yR);
                    }
                }
            }
            fillL.lineTo (inner.getRight(), inner.getBottom());
            fillL.lineTo (inner.getX(), inner.getBottom());
            fillL.closeSubPath();

            if (! merged)
            {
                fillR.lineTo (inner.getRight(), inner.getBottom());
                fillR.lineTo (inner.getX(), inner.getBottom());
                fillR.closeSubPath();

                const float dashes[2] { std::max (3.0f, 5.0f * s), std::max (2.5f, 4.0f * s) };
                juce::PathStrokeType (cachedStrokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded)
                    .createDashedStroke (pathRDashed, pathR, dashes, 2);
            }
        }

        void ensureStaticBitmap()
        {
            const int w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0)
                return;
            if (! pathsDirty && cachedPlotImage.isValid() && cachedPlotImage.getWidth() == w && cachedPlotImage.getHeight() == h)
                return;

            ensurePaths();
            cachedPlotImage = juce::Image (juce::Image::ARGB, w, h, true);
            juce::Graphics ig (cachedPlotImage);

            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);
            const auto plotCol = plotSurface();
            const auto inner = plotInnerRect();

            ig.setColour (plotCol);
            ig.fillRoundedRectangle (r, rad);

            // Alternating bar / cycle bands and grid lines
            int meterNum = 4, meterDen = 4;
            bool hasMeter = true;
            const double beatsPerBar = owner.computeMeterBeatsPerBar (meterNum, meterDen, hasMeter);
            const int span = std::max (1, owner.localSpan);
            const int subDivs = owner.syncOn ? std::clamp (static_cast<int> (std::round (beatsPerBar)), 1, 12) : 4;
            const float bandW = inner.getWidth() / static_cast<float> (span);

            const float gridTop = r.getY() + 2.0f;
            const float gridBot = r.getBottom() - 2.0f;
            const float labelY  = inner.getBottom() + 1.0f;
            const float labelH  = std::max (10.0f, r.getBottom() - labelY - 1.0f);

            ig.setFont (font (std::clamp (11.2f * s, 7.5f, 14.5f), Weight::medium));

            for (int j = 0; j < span; ++j)
            {
                const float bx = inner.getX() + static_cast<float> (j) * bandW;
                if (j % 2 == 0)
                {
                    ig.setColour (plotCol.interpolatedWith (colour::text, currentLook().dark ? 0.025f : 0.03f));
                    ig.fillRect (juce::Rectangle<float> (bx, gridTop, bandW, gridBot - gridTop));
                }

                for (int k = 0; k < subDivs; ++k)
                {
                    const float gx = bx + bandW * (static_cast<float> (k) / static_cast<float> (subDivs));
                    ig.setColour (k == 0 ? strokeLine() : plotCol.interpolatedWith (colour::text, 0.085f));
                    ig.drawLine (gx, gridTop + 1.0f, gx, gridBot - 1.0f, k == 0 ? 1.25f : 1.0f);
                }

                juce::String rulerTxt;
                if (! owner.syncOn)
                    rulerTxt = "Cycle " + juce::String (j + 1);
                else if (hasMeter)
                    rulerTxt = "Bar " + juce::String (j + 1);
                else
                {
                    const int b0 = j * 4 + 1;
                    rulerTxt = "Beat " + juce::String (b0);
                }
                ig.setColour (colour::textDim);
                ig.drawText (rulerTxt,
                             juce::Rectangle<float> (bx + 5.0f * s, labelY, std::max (20.0f, bandW - 6.0f * s), labelH),
                             juce::Justification::centredLeft, true);
            }

            // Horizontal gain grid lines (0%, 50%, 100% of plot height)
            ig.setColour (plotCol.interpolatedWith (colour::text, 0.12f));
            for (const float frac : { 0.0f, 0.5f, 1.0f })
            {
                const float hy = inner.getBottom() - frac * inner.getHeight();
                ig.drawLine (inner.getX(), hy, inner.getRight(), hy, 1.0f);
            }

            // Smoothed gain wash fills + curves (solid L, dashed R when separated)
            const auto colL = owner.primaryAccent();
            const auto colR = owner.rightChannelColour();
            const bool merged = owner.channelsMerged();

            {
                juce::ColourGradient washL (colL.withAlpha (0.18f), inner.getX(), inner.getY(),
                                            colL.withAlpha (0.012f), inner.getX(), inner.getBottom(), false);
                washL.addColour (0.50, colL.withAlpha (0.075f));
                ig.setGradientFill (washL);
                ig.fillPath (fillL);
            }
            if (! merged)
            {
                juce::ColourGradient washR (colR.withAlpha (0.16f), inner.getX(), inner.getY(),
                                            colR.withAlpha (0.012f), inner.getX(), inner.getBottom(), false);
                washR.addColour (0.50, colR.withAlpha (0.065f));
                ig.setGradientFill (washR);
                ig.fillPath (fillR);
            }

            ig.setColour (colL);
            ig.strokePath (pathL, juce::PathStrokeType (cachedStrokeW,
                                                        juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));
            if (! merged)
            {
                ig.setColour (colR);
                ig.fillPath (pathRDashed);
            }
        }

        void paint (juce::Graphics& g) override
        {
            ensureStaticBitmap();
            if (cachedPlotImage.isValid())
                g.drawImageAt (cachedPlotImage, 0, 0);

            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);
            const auto inner = plotInnerRect();
            const float gridTop = r.getY() + 2.0f;

            // Moving playhead or inspection cursor (hidden in Bypass unless inspecting)
            const bool showCursor = owner.inspecting || (! owner.bypassed && owner.hasPlayhead);
            if (showCursor)
            {
                const double norm = owner.inspecting ? owner.inspectNorm : owner.playheadNorm;
                const float px = inner.getX() + static_cast<float> (std::clamp (norm, 0.0, 1.0)) * inner.getWidth();
                const auto cursorCol = owner.inspecting ? colour::warning : owner.warmAccent();
                g.setColour (cursorCol);
                g.drawLine (px, gridTop + 1.0f, px, inner.getBottom() + 1.0f, std::max (1.1f, 1.3f * s));

                const float triW = std::max (3.0f, 4.0f * s);
                const float triH = std::max (4.5f, 6.0f * s);
                juce::Path tri;
                tri.addTriangle (px - triW, gridTop, px + triW, gridTop, px, gridTop + triH);
                g.fillPath (tri);
            }

            // Crisp border & focus ring
            g.setColour (hasKeyboardFocus (false) ? colour::accent : sectionHairline());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);
        }

        void updateInspectAtX (float x)
        {
            const auto inner = plotInnerRect();
            const double norm = std::clamp (static_cast<double> ((x - inner.getX()) / std::max (1.0f, inner.getWidth())), 0.0, 1.0);
            const double prev = owner.inspectNorm;
            owner.inspecting = true;
            owner.inspectNorm = norm;
            repaint (playheadDirtyStrip (prev, norm));
            owner.repaint (owner.computeLayout (owner.getLocalBounds()).rectI (216.0f, 332.0f, 220.0f, 26.0f));
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            updateInspectAtX (e.position.x);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            updateInspectAtX (e.position.x);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            owner.inspecting = false;
            repaint();
            owner.repaint (owner.computeLayout (owner.getLocalBounds()).rectI (216.0f, 332.0f, 220.0f, 26.0f));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const double step = (k.getModifiers().isShiftDown() ? 1.0 : 15.0) / 360.0;
            double next = owner.inspectNorm;
            if (k == juce::KeyPress::leftKey)       next = std::clamp (next - step, 0.0, 1.0);
            else if (k == juce::KeyPress::rightKey) next = std::clamp (next + step, 0.0, 1.0);
            else if (k == juce::KeyPress::homeKey)  next = 0.0;
            else if (k == juce::KeyPress::endKey)   next = 1.0;
            else if (k == juce::KeyPress::escapeKey)
            {
                owner.inspecting = false;
                repaint();
                owner.repaint (owner.computeLayout (owner.getLocalBounds()).rectI (216.0f, 332.0f, 220.0f, 26.0f));
                return true;
            }
            else
                return false;

            const double prev = owner.inspectNorm;
            owner.inspecting = true;
            owner.inspectNorm = next;
            repaint (playheadDirtyStrip (prev, next));
            owner.repaint (owner.computeLayout (owner.getLocalBounds()).rectI (216.0f, 332.0f, 220.0f, 26.0f));
            return true;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override
        {
            owner.inspecting = false;
            repaint();
            owner.repaint (owner.computeLayout (owner.getLocalBounds()).rectI (216.0f, 332.0f, 220.0f, 26.0f));
        }

        void resized() override { pathsDirty = true; }

        MrTremoloView& owner;
        bool pathsDirty = true;
        juce::Rectangle<float> cachedBounds;
        float cachedStrokeW = 2.0f;
        juce::Path pathL, fillL, pathR, pathRDashed, fillR;
        juce::Image cachedPlotImage;
    };

    // =========================================================================
    // Accessible Footer Help Button (non-modal Help dialog trigger)
    // =========================================================================
    struct MrTremoloView::HelpButton final : public juce::Button
    {
        explicit HelpButton (MrTremoloView& o) : juce::Button ("Help"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Mr Tremolo Help guide");
            setTooltip ("Open Mr Tremolo control guide and workflow tips (F1)");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::min (7.0f, r.getHeight() * 0.26f);
            g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const float iconSz = std::clamp (r.getHeight() * 0.50f, 10.0f, 16.0f);
            auto inner = r.reduced (std::max (5.0f, r.getHeight() * 0.22f), 2.0f);

            // Clean vector info-circle icon
            const auto iconBox = (r.getWidth() < 42.0f)
                                     ? r.withSizeKeepingCentre (iconSz, iconSz)
                                     : inner.removeFromLeft (iconSz).withSizeKeepingCentre (iconSz, iconSz);
            g.setColour (colour::textDim);
            g.drawEllipse (iconBox.reduced (1.0f), 1.4f);
            const float cx = iconBox.getCentreX();
            const float cy = iconBox.getCentreY();
            g.fillEllipse (cx - 0.9f, cy - iconSz * 0.24f, 1.8f, 1.8f);
            g.drawLine (cx, cy - iconSz * 0.04f, cx, cy + iconSz * 0.25f, 1.5f);

            if (r.getWidth() >= 42.0f)
            {
                inner.removeFromLeft (4.0f);
                g.setColour (colour::text);
                g.setFont (font (std::clamp (r.getHeight() * 0.42f, 9.5f, 13.0f), Weight::semibold));
                g.drawText ("Help", inner, juce::Justification::centredLeft, true);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrTremoloView& owner;
    };

    // =========================================================================
    // Scrollable Non-Modal Help Dialog Content (reads ms_guide_data)
    // =========================================================================
    struct MrTremoloView::HelpContent final : public juce::Component
    {
        struct StepCard final : public juce::Component
        {
            StepCard (int number, const model::guides::Step& s) : idx (number), step (s) {}

            [[nodiscard]] int requiredHeight (int width) const
            {
                const float textW = static_cast<float> (std::max (160, width - 32));
                const float bodyH = measureWrappedHeight (juce::String::fromUTF8 (step.body.c_str()), font (type::body), textW);
                const float hintH = step.hint.empty()
                                        ? 0.0f
                                        : (8.0f + measureWrappedHeight ("Tip: " + juce::String::fromUTF8 (step.hint.c_str()),
                                                                        font (type::caption), textW));
                return static_cast<int> (std::ceil (16.0f + 22.0f + 6.0f + bodyH + hintH + 14.0f));
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat().reduced (0.5f);
                g.setColour (colour::raised);
                g.fillRoundedRectangle (r, 8.0f);
                g.setColour (colour::hairline);
                g.drawRoundedRectangle (r, 8.0f, 1.0f);

                auto inner = getLocalBounds().reduced (16, 12);
                auto hdr = inner.removeFromTop (22);
                g.setColour (colour::accent);
                g.setFont (monoFont (type::caption));
                g.drawText (juce::String (idx).paddedLeft ('0', 2), hdr.removeFromLeft (28), juce::Justification::centredLeft);

                g.setColour (colour::text);
                g.setFont (font (type::title, Weight::semibold));
                g.drawText (juce::String::fromUTF8 (step.title.c_str()), hdr, juce::Justification::centredLeft, true);

                inner.removeFromTop (6);
                const auto bodyTxt = juce::String::fromUTF8 (step.body.c_str());
                const float bodyH = measureWrappedHeight (bodyTxt, font (type::body), static_cast<float> (inner.getWidth()));
                drawWrappedText (g, bodyTxt, font (type::body), colour::textDim,
                                 inner.removeFromTop (static_cast<int> (std::ceil (bodyH))).toFloat());

                if (! step.hint.empty())
                {
                    inner.removeFromTop (6);
                    drawWrappedText (g, "Tip: " + juce::String::fromUTF8 (step.hint.c_str()),
                                     font (type::caption, Weight::medium), colour::accent, inner.toFloat());
                }
            }

            int idx = 1;
            model::guides::Step step;
        };

        struct BodyList final : public juce::Component
        {
            juce::OwnedArray<StepCard> cards;
            void layoutCards (int width)
            {
                const int w = std::max (240, width);
                int y = 0;
                for (auto* c : cards)
                {
                    const int h = c->requiredHeight (w);
                    c->setBounds (0, y, w, h);
                    y += h + 10;
                }
                setSize (w, std::max (120, y));
            }
        };

        explicit HelpContent (const model::guides::Guide& g)
            : title (juce::String::fromUTF8 (g.title.c_str())),
              summary (juce::String::fromUTF8 (g.summary.c_str())),
              list (std::make_unique<BodyList>())
        {
            int n = 1;
            for (const auto& step : g.steps)
            {
                auto* card = list->cards.add (new StepCard (n++, step));
                list->addAndMakeVisible (card);
            }
            viewport.setViewedComponent (list.get(), false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::panel);
            auto hdr = getLocalBounds().reduced (18, 14).removeFromTop (66);
            g.setColour (colour::text);
            g.setFont (font (18.0f, Weight::semibold));
            g.drawText (title, hdr.removeFromTop (26), juce::Justification::centredLeft, true);
            drawWrappedText (g, summary, font (type::label), colour::textDim, hdr.toFloat());
            g.setColour (colour::hairline);
            g.fillRect (16, 86, getWidth() - 32, 1);
        }

        void resized() override
        {
            auto body = getLocalBounds().reduced (16, 14).withTrimmedTop (78);
            viewport.setBounds (body);
            list->layoutCards (std::max (240, body.getWidth() - viewport.getScrollBarThickness() - 4));
        }

        juce::String title, summary;
        juce::Viewport viewport;
        std::unique_ptr<BodyList> list;
    };

    // =========================================================================
    // Constructor / Destructor
    // =========================================================================
    MrTremoloView::MrTremoloView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        knobLnf = std::make_unique<KnobLookAndFeel> (*this);

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrTremolo, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float sc) { MrTremoloView::saveDefaultScale (sc); };
        chrome->onResetDefaultScale = [this]
        {
            MrTremoloView::resetDefaultScale();
            if (onScaleRequested)
                onScaleRequested (MrTremoloView::defaultScale);
        };
        chrome->attachToHost();

        // Add all custom controls at z-index 0 so PluginChrome's ControlsDrawer stays cleanly on top
        modeSegmented = std::make_unique<BinarySegmented> (*this, "Tremolo", "AutoPan", true, dsp::mrTremolo::modeIndex);
        modeSegmented->setTitle ("Mode: Tremolo or AutoPan");
        modeSegmented->setTooltip ("Tremolo modulates stereo amplitude; AutoPan sweeps constant-power stereo panning");
        modeSegmented->onSelect = [this] (int idx) { selectMode (idx); };
        addAndMakeVisible (*modeSegmented, 0);

        clockSegmented = std::make_unique<BinarySegmented> (*this, "Free", "Sync", false, dsp::mrTremolo::syncIndex);
        clockSegmented->setTitle ("Clock: Free Hz or Tempo Sync");
        clockSegmented->setTooltip ("Switch between Free Hz and beat-locked Tempo Sync (stores both rates separately)");
        clockSegmented->onSelect = [this] (int idx) { selectSync (idx == 1); };
        addAndMakeVisible (*clockSegmented, 0);

        rateKnob.setSkewFactorFromMidPoint (std::sqrt (0.1 * 20.0));
        syncRateKnob.setRange (0.0, 10.0, 1.0);

        rateKnob.setTitle ("Rate");
        syncRateKnob.setTitle ("Sync Rate");
        depthKnob.setTitle ("Depth");
        phaseKnob.setTitle ("Phase");
        smoothKnob.setTitle ("Smooth");
        outputKnob.setTitle ("Output");

        rateKnob.setTooltip ("Free LFO frequency (0.10 to 20.00 Hz). Drag vertically, Shift for fine, double-click to reset.");
        syncRateKnob.setTooltip ("Beat-locked musical division (1/32 to 4 bars). Click readout for division menu.");
        depthKnob.setTooltip ("Modulation depth (0% dry to 100% full sweep).");
        phaseKnob.setTooltip ("Phase offset (0 to 180 degrees). Offsets R in Tremolo; shifts shared pan LFO in AutoPan.");
        smoothKnob.setTooltip ("Envelope smoothing (0.8 ms to 22 ms) for click-free Soft Square and Saw edges.");
        outputKnob.setTooltip ("Output trim (-12.0 to +12.0 dB, centered at 0.0 dB).");

        wireKnob (rateKnob,     dsp::mrTremolo::rateIndex,     "rate");
        wireKnob (syncRateKnob, dsp::mrTremolo::syncRateIndex, "syncRate");
        wireKnob (depthKnob,    dsp::mrTremolo::depthIndex,    "depth");
        wireKnob (phaseKnob,    dsp::mrTremolo::phaseIndex,    "phaseDeg");
        wireKnob (smoothKnob,   dsp::mrTremolo::smoothIndex,   "smooth");
        wireKnob (outputKnob,   dsp::mrTremolo::outputIndex,   "outputDb");

        auto makeReadout = [this] (int pIdx, const char* title, const char* tip)
        {
            auto ro = std::make_unique<ValueReadout> (*this, pIdx);
            ro->setTitle (title);
            ro->setTooltip (tip);
            addAndMakeVisible (*ro, 0);
            return ro;
        };
        rateReadout     = makeReadout (dsp::mrTremolo::rateIndex,     "Edit Rate value",      "Click or press Enter to type Rate in Hz");
        syncRateReadout = makeReadout (dsp::mrTremolo::syncRateIndex, "Choose Sync Rate",     "Click or press Enter to choose musical division");
        depthReadout    = makeReadout (dsp::mrTremolo::depthIndex,    "Edit Depth value",     "Click or press Enter to type Depth (0 to 100%)");
        phaseReadout    = makeReadout (dsp::mrTremolo::phaseIndex,    "Edit Phase value",     "Click or press Enter to type Phase (0 to 180 degrees)");
        smoothReadout   = makeReadout (dsp::mrTremolo::smoothIndex,   "Edit Smooth value",    "Click or press Enter to type Smooth (0 to 100%)");
        outputReadout   = makeReadout (dsp::mrTremolo::outputIndex,   "Edit Output value",    "Click or press Enter to type Output (-12 to +12 dB)");

        shapePreview = std::make_unique<ShapePreview> (*this);
        addAndMakeVisible (*shapePreview, 0);

        waveformSelector = std::make_unique<WaveformSelector> (*this);
        addAndMakeVisible (*waveformSelector, 0);

        outputMeter = std::make_unique<OutputMeter> (*this);
        addChildComponent (*outputMeter, 0); // hidden until real post-insert peak telemetry is supplied

        spanSegmented = std::make_unique<SpanSegmented> (*this);
        addAndMakeVisible (*spanSegmented, 0);

        rhythmPlot = std::make_unique<RhythmPlot> (*this);
        addAndMakeVisible (*rhythmPlot, 0);

        helpButton = std::make_unique<HelpButton> (*this);
        helpButton->onClick = [this] { showHelp(); };
        addAndMakeVisible (*helpButton, 0);

        // Logical keyboard focus order (only active rate control is visible & focusable)
        modeSegmented->setExplicitFocusOrder (10);
        clockSegmented->setExplicitFocusOrder (11);
        rateKnob.setExplicitFocusOrder (12);
        syncRateKnob.setExplicitFocusOrder (12);
        rateReadout->setExplicitFocusOrder (13);
        syncRateReadout->setExplicitFocusOrder (13);
        depthKnob.setExplicitFocusOrder (14);
        depthReadout->setExplicitFocusOrder (15);
        phaseKnob.setExplicitFocusOrder (16);
        phaseReadout->setExplicitFocusOrder (17);
        smoothKnob.setExplicitFocusOrder (18);
        smoothReadout->setExplicitFocusOrder (19);
        outputKnob.setExplicitFocusOrder (20);
        outputReadout->setExplicitFocusOrder (21);
        waveformSelector->setExplicitFocusOrder (22);
        spanSegmented->setExplicitFocusOrder (23);
        rhythmPlot->setExplicitFocusOrder (24);
        helpButton->setExplicitFocusOrder (25);

        setSize (baseWidth, baseHeight);
        studio.addListener (this);
        refresh();
        if (isVisible())
            startTimerHz (30);
    }

    MrTremoloView::~MrTremoloView()
    {
        stopTimer();
        studio.removeListener (this);
        for (auto* k : { &rateKnob, &syncRateKnob, &depthKnob, &phaseKnob, &smoothKnob, &outputKnob })
            k->setLookAndFeel (nullptr);
    }

    // =========================================================================
    // Layout Transform (960x508 design grid clamped safely above PluginChrome footer)
    // =========================================================================
    MrTremoloView::LayoutTransform MrTremoloView::computeLayout (juce::Rectangle<int> bounds) const noexcept
    {
        LayoutTransform lt;
        lt.ox = static_cast<float> (bounds.getX());
        lt.oy = static_cast<float> (bounds.getY());
        lt.sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (baseWidth);
        lt.sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (baseHeight);
        lt.s  = std::min (lt.sx, lt.sy);

        const float rawTop = 78.0f * lt.sy;
        const float rawBot = 456.0f * lt.sy;
        const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * lt.sy));
        const int footY = bounds.getHeight() - footH - std::max (2, juce::roundToInt (6.0f * lt.sy));
        const int btnH  = std::clamp (juce::roundToInt (30.0f * lt.sy), 20, 34);
        const int footBtnTop = footY + (footH - btnH) / 2;

        const float safeBot = std::min (rawBot, static_cast<float> (footBtnTop - 3));
        lt.bodyTop = rawTop;
        lt.bodyScaleY = std::max (0.1f, (safeBot - rawTop) / (456.0f - 78.0f));
        return lt;
    }

    // =========================================================================
    // Helpers, Semantic Colours & Parameter Wiring
    // =========================================================================
    model::Effect* MrTremoloView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrTremoloView::effect() const { return studio.project().findEffect (effectId); }

    int MrTremoloView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrTremoloView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrTremoloView::wireKnob (ui::Knob& knob, int paramIndex, const char* paramId)
    {
        constexpr float startRad = juce::MathConstants<float>::pi * (1.0f + 41.0f / 180.0f);
        constexpr float endRad   = juce::MathConstants<float>::pi * (3.0f - 41.0f / 180.0f);
        knob.setRotaryParameters (startRad, endRad, true);
        knob.setLookAndFeel (knobLnf.get());
        knob.getProperties().set ("trParamIndex", paramIndex);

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
            if (refreshing)
                return;
            const float v = static_cast<float> (knob.getValue());
            edit ([paramId, v] (model::Effect& e) { e.params[paramId] = v; }, false);
        };
        addAndMakeVisible (knob, 0);
    }

    void MrTremoloView::setParamWithGesture (int paramIndex, float value)
    {
        const auto& specs = dsp::mrTremolo::specs();
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return;
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        const float clamped = std::clamp (value, sp.min, sp.max);
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, true);
        if (auto* e = effect())
            e->params[sp.id] = clamped;
        studio.changed();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, false);
    }

    void MrTremoloView::stepParamByKey (int paramIndex, int dir, bool fine)
    {
        const float cur = currentParamValue (paramIndex);
        float delta = 0.0f;
        switch (paramIndex)
        {
            case dsp::mrTremolo::rateIndex:     delta = fine ? 0.01f : 0.10f; break;
            case dsp::mrTremolo::syncRateIndex: delta = 1.0f; break;
            case dsp::mrTremolo::depthIndex:
            case dsp::mrTremolo::smoothIndex:   delta = fine ? 0.001f : 0.01f; break;
            case dsp::mrTremolo::phaseIndex:    delta = fine ? 0.5f : 1.0f; break;
            case dsp::mrTremolo::outputIndex:   delta = fine ? 0.05f : 0.1f; break;
            default: return;
        }
        setParamWithGesture (paramIndex, cur + static_cast<float> (dir) * delta);
    }

    void MrTremoloView::showSyncRateMenu (juce::Component& anchor)
    {
        juce::PopupMenu menu;
        const int cur = std::clamp (cachedSyncRate, 0, 10);
        for (int i = 0; i < 11; ++i)
        {
            const double hz = effectiveRateHz (true, cachedRateHz, i, activeBpm());
            const juce::String label = juce::String (kSyncRateNames[i])
                                     + "  (" + formatRateReadout (hz) + " Hz)";
            menu.addItem (i + 1, label, true, i == cur);
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (anchor),
                            [safe = juce::Component::SafePointer<MrTremoloView> (this)] (int result)
                            {
                                if (safe != nullptr && result >= 1 && result <= 11)
                                    safe->selectSyncRateChoice (result - 1);
                            });
    }

    float MrTremoloView::currentParamValue (int paramIndex) const noexcept
    {
        const auto& specs = dsp::mrTremolo::specs();
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return 0.0f;
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        if (const auto* e = effect())
            if (const auto it = e->params.find (sp.id); it != e->params.end())
                return std::clamp (it->second, sp.min, sp.max);
        return sp.defaultValue;
    }

    juce::Colour MrTremoloView::primaryAccent() const noexcept
    {
        return bypassed ? colour::textDim : colour::accent;
    }

    juce::Colour MrTremoloView::rightChannelColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        const auto& lk = currentLook();
        return lk.dark ? colour::band4.interpolatedWith (colour::success, 0.28f)
                       : colour::band4.darker (0.22f);
    }

    juce::Colour MrTremoloView::warmAccent() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        const auto& lk = currentLook();
        return lk.dark ? colour::warning.brighter (0.12f)
                       : colour::warning.darker (0.12f);
    }

    juce::Colour MrTremoloView::semanticColourForParam (int paramIndex) const noexcept
    {
        if (bypassed)
            return colour::textDim;
        switch (paramIndex)
        {
            case dsp::mrTremolo::phaseIndex:
            case dsp::mrTremolo::smoothIndex:
                return rightChannelColour();
            case dsp::mrTremolo::outputIndex:
                return warmAccent();
            default:
                return primaryAccent();
        }
    }

    juce::Colour MrTremoloView::readableAccent (juce::Colour base) const noexcept
    {
        const auto& lk = currentLook();
        return base.interpolatedWith (colour::text, lk.dark ? 0.20f : 0.45f);
    }

    bool MrTremoloView::channelsMerged() const noexcept
    {
        return cachedDepth <= 1.0e-6f || (mode == 0 && cachedPhaseDeg <= 1.0e-4f);
    }

    double MrTremoloView::activeBpm() const noexcept
    {
        if (insertTelemetry.bpmOverride.has_value())
            return std::clamp (*insertTelemetry.bpmOverride, 20.0, 300.0);
        const double songBpm = studio.project().tempoAt (studio.player().playheadBeat());
        if (std::isfinite (songBpm) && songBpm > 0.0)
            return std::clamp (songBpm, 20.0, 300.0);
        return std::clamp (studio.project().bpm, 20.0, 300.0);
    }

    double MrTremoloView::displayedRateHz() const noexcept
    {
        return effectiveRateHz (syncOn, cachedRateHz, cachedSyncRate, activeBpm());
    }

    double MrTremoloView::computeMeterBeatsPerBar (int& numOut, int& denOut, bool& hasMeterOut) const noexcept
    {
        const auto& proj = studio.project();
        if (proj.timeSigNumerator > 0 && proj.timeSigDenominator > 0)
        {
            numOut = proj.timeSigNumerator;
            denOut = proj.timeSigDenominator;
            hasMeterOut = true;
            return std::max (0.5, proj.beatsPerBar());
        }
        numOut = 4;
        denOut = 4;
        hasMeterOut = false;
        return 4.0;
    }

    double MrTremoloView::computeWindowCycles() const noexcept
    {
        if (! syncOn)
            return static_cast<double> (std::max (1, localSpan));
        int num = 4, den = 4;
        bool hasMeter = true;
        const double bpb = computeMeterBeatsPerBar (num, den, hasMeter);
        const double periodBeats = dsp::mrTremolo::syncChoiceBeats (cachedSyncRate);
        return (bpb * static_cast<double> (std::max (1, localSpan))) / std::max (0.01, periodBeats);
    }

    void MrTremoloView::invalidateCurveCache()
    {
        settledDirty = true;
        if (shapePreview != nullptr)
            shapePreview->invalidate();
        if (rhythmPlot != nullptr)
            rhythmPlot->invalidateGeometry();
    }

    void MrTremoloView::ensureSettledCycle() const
    {
        const double r = displayedRateHz();
        if (! settledDirty && std::abs (r - settledRateHz) <= 1.0e-6)
            return;
        settledDirty = false;
        settledRateHz = r;
        settledCache = computeSettledCycle (mode, shape, cachedDepth, cachedPhaseDeg, cachedSmooth, r);
    }

    void MrTremoloView::syncReadoutTexts()
    {
        if (rateReadout != nullptr)     rateReadout->setDisplayText (formatParamValue (dsp::mrTremolo::rateIndex, cachedRateHz));
        if (syncRateReadout != nullptr) syncRateReadout->setDisplayText (formatParamValue (dsp::mrTremolo::syncRateIndex, cachedSyncRate));
        if (depthReadout != nullptr)    depthReadout->setDisplayText (formatParamValue (dsp::mrTremolo::depthIndex, cachedDepth));
        if (phaseReadout != nullptr)    phaseReadout->setDisplayText (formatParamValue (dsp::mrTremolo::phaseIndex, cachedPhaseDeg));
        if (smoothReadout != nullptr)   smoothReadout->setDisplayText (formatParamValue (dsp::mrTremolo::smoothIndex, cachedSmooth));
        if (outputReadout != nullptr)   outputReadout->setDisplayText (formatParamValue (dsp::mrTremolo::outputIndex, cachedOutputDb));
    }

    // =========================================================================
    // Public Actions & Test / Inspection API
    // =========================================================================
    void MrTremoloView::selectMode (int newMode)
    {
        const int clamped = std::clamp (newMode, 0, 1);
        if (clamped == mode)
            return;
        setParamWithGesture (dsp::mrTremolo::modeIndex, static_cast<float> (clamped));
    }

    void MrTremoloView::selectSync (bool enableSync)
    {
        if (enableSync == syncOn)
            return;
        // Switching clock leaves the dormant rate value untouched in e->params
        setParamWithGesture (dsp::mrTremolo::syncIndex, enableSync ? 1.0f : 0.0f);
    }

    void MrTremoloView::selectShape (int newShape)
    {
        const int clamped = std::clamp (newShape, 0, 3);
        if (clamped == shape)
            return;
        setParamWithGesture (dsp::mrTremolo::shapeIndex, static_cast<float> (clamped));
    }

    void MrTremoloView::selectSyncRateChoice (int choiceIndex)
    {
        const int clamped = std::clamp (choiceIndex, 0, 10);
        setParamWithGesture (dsp::mrTremolo::syncRateIndex, static_cast<float> (clamped));
    }

    bool MrTremoloView::commitValueText (int paramIndex, const juce::String& text)
    {
        if (paramIndex == dsp::mrTremolo::syncRateIndex)
        {
            const auto trimmed = text.trim();
            for (int i = 0; i < 11; ++i)
            {
                if (trimmed.equalsIgnoreCase (kSyncRateNames[i]))
                {
                    selectSyncRateChoice (i);
                    return true;
                }
            }
            double num = 0.0;
            if (parseNumericInput (trimmed, num))
            {
                selectSyncRateChoice (juce::roundToInt (num));
                return true;
            }
            return false;
        }

        double parsed = 0.0;
        if (! parseNumericInput (text, parsed))
            return false;

        if (paramIndex == dsp::mrTremolo::depthIndex || paramIndex == dsp::mrTremolo::smoothIndex)
            parsed *= 0.01;

        setParamWithGesture (paramIndex, static_cast<float> (parsed));
        return true;
    }

    void MrTremoloView::setDisplaySpan (int spanBarsOrCycles)
    {
        const int next = spanBarsOrCycles <= 1 ? 1 : (spanBarsOrCycles <= 2 ? 2 : 4);
        if (next == localSpan)
            return;
        localSpan = next;
        if (spanSegmented != nullptr)
            spanSegmented->repaint();
        if (rhythmPlot != nullptr)
            rhythmPlot->invalidateGeometry();
        repaint();
    }

    void MrTremoloView::setReducedMotion (bool reduced)
    {
        reducedMotion = reduced;
        repaint();
    }

    void MrTremoloView::setInspectNormForTest (std::optional<double> normPos)
    {
        if (normPos.has_value())
        {
            inspecting = true;
            inspectNorm = std::clamp (*normPos, 0.0, 1.0);
        }
        else
        {
            inspecting = false;
        }
        if (rhythmPlot != nullptr)
            rhythmPlot->repaint();
        repaint();
    }

    void MrTremoloView::setInsertTelemetry (const InsertTelemetry& telemetry)
    {
        const bool layoutChanged = (insertTelemetry.hasPeakLevels != telemetry.hasPeakLevels);
        const bool bpmChanged = (insertTelemetry.bpmOverride != telemetry.bpmOverride);
        insertTelemetry = telemetry;
        if (outputMeter != nullptr)
            outputMeter->setVisible (insertTelemetry.hasPeakLevels);
        if (insertTelemetry.playheadNormOverride.has_value())
        {
            hasPlayhead = true;
            playheadNorm = std::clamp (*insertTelemetry.playheadNormOverride, 0.0, 1.0);
        }
        if (bpmChanged)
            invalidateCurveCache();
        if (layoutChanged)
            resized();
        if (outputMeter != nullptr && outputMeter->isVisible())
            outputMeter->repaint();
        if (rhythmPlot != nullptr)
            rhythmPlot->repaint();
        repaint();
    }

    void MrTremoloView::clearInsertTelemetry()
    {
        setInsertTelemetry (InsertTelemetry {});
        hasPlayhead = false;
        if (rhythmPlot != nullptr)
            rhythmPlot->repaint();
    }

    bool MrTremoloView::isHeaderActiveOn() const noexcept { return chrome != nullptr && chrome->isActiveOn(); }
    void MrTremoloView::selectBank (int bankIndex) { if (chrome != nullptr) chrome->selectBank (bankIndex); }
    void MrTremoloView::copyActiveBankToOther() { if (chrome != nullptr) chrome->copyActiveBankToOther(); }
    void MrTremoloView::restoreActiveBankToPreset() { if (chrome != nullptr) chrome->restoreActiveBankToPreset(); }
    int MrTremoloView::activeBankIndex() const noexcept { return chrome != nullptr ? chrome->activeBankIndex() : 0; }
    void MrTremoloView::setControlsDrawerOpen (bool open) { if (chrome != nullptr) chrome->setControlsDrawerOpen (open); }
    bool MrTremoloView::isControlsDrawerOpen() const noexcept { return chrome != nullptr && chrome->isControlsDrawerOpen(); }
    int MrTremoloView::controlsDrawerParamCount() const noexcept { return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0; }
    juce::String MrTremoloView::currentPresetLabel() const { return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default"); }

    void MrTremoloView::showHelp()
    {
        if (helpWindowRef() != nullptr)
        {
            helpWindowRef()->toFront (true);
            return;
        }
        auto content = createHelpContent (680, 560);
        if (content == nullptr)
        {
            studio.setMessage ("Mr Tremolo: the help guide is not available in this build.");
            return;
        }
        const auto area = activeMonitorArea (this);
        content->setSize (std::max (320, std::min (680, area.getWidth() - 80)),
                          std::max (240, std::min (580, area.getHeight() - 120)));
        juce::DialogWindow::LaunchOptions opts;
        opts.dialogTitle = "Mr Tremolo - Control Guide";
        opts.dialogBackgroundColour = colour::panel;
        opts.content.setOwned (content.release());
        opts.escapeKeyTriggersCloseButton = true;
        opts.useNativeTitleBar = true;
        opts.resizable = true;
        helpWindowRef() = launchDialogOnActiveMonitor (opts, this);
    }

    std::unique_ptr<juce::Component> MrTremoloView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-tremolo");
        if (guide == nullptr)
            return nullptr;
        auto content = std::make_unique<HelpContent> (*guide);
        content->setSize (width, height);
        return content;
    }

    void MrTremoloView::focusControlForTest (int paramIndex)
    {
        focusOverrideForTest = paramIndex;
        repaint();
    }

    void MrTremoloView::clearFocusOverrideForTest()
    {
        focusOverrideForTest = -1;
        repaint();
    }

    juce::Rectangle<int> MrTremoloView::modeSelectorBounds() const noexcept { return modeSegmented != nullptr ? modeSegmented->getBounds() : juce::Rectangle<int>(); }
    juce::Rectangle<int> MrTremoloView::clockSelectorBounds() const noexcept { return clockSegmented != nullptr ? clockSegmented->getBounds() : juce::Rectangle<int>(); }
    juce::Rectangle<int> MrTremoloView::activeRateKnobBounds() const noexcept { return syncOn ? syncRateKnob.getBounds() : rateKnob.getBounds(); }
    juce::Rectangle<int> MrTremoloView::shapeCardBounds() const noexcept
    {
        const auto lt = computeLayout (getLocalBounds());
        return lt.rectI (12.0f, 225.0f, insertTelemetry.hasPeakLevels ? 702.0f : 936.0f, 96.0f);
    }
    juce::Rectangle<int> MrTremoloView::outputMeterBounds() const noexcept { return outputMeter != nullptr ? outputMeter->getBounds() : juce::Rectangle<int>(); }
    juce::Rectangle<int> MrTremoloView::rhythmPlotBounds() const noexcept { return rhythmPlot != nullptr ? rhythmPlot->getBounds() : juce::Rectangle<int>(); }
    juce::Rectangle<int> MrTremoloView::helpButtonBounds() const noexcept { return helpButton != nullptr ? helpButton->getBounds() : juce::Rectangle<int>(); }

    // =========================================================================
    // Model Sync, Automation Sync & 30 Hz Partial-Repaint Timer
    // =========================================================================
    void MrTremoloView::projectChanged() { refresh(); }

    void MrTremoloView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        refreshing = true;
        if (chrome != nullptr)
            chrome->refreshFromModel();

        auto readParam = [e] (const char* id, float fallback) -> float
        {
            if (const auto it = e->params.find (id); it != e->params.end())
                return it->second;
            return fallback;
        };

        const bool prevBypassed = bypassed;
        const int  prevMode     = mode;
        const bool prevSync     = syncOn;
        const int  prevShape    = shape;
        const float prevRate    = cachedRateHz;
        const int  prevSyncRate = cachedSyncRate;
        const float prevDepth   = cachedDepth;
        const float prevPhase   = cachedPhaseDeg;
        const float prevSmooth  = cachedSmooth;
        const float prevOut     = cachedOutputDb;

        bypassed       = e->bypassed;
        mode           = std::clamp (juce::roundToInt (readParam ("mode", 0.0f)), 0, 1);
        syncOn         = readParam ("sync", 1.0f) >= 0.5f;
        cachedRateHz   = std::clamp (readParam ("rate", 2.0f), 0.1f, 20.0f);
        cachedSyncRate = std::clamp (juce::roundToInt (readParam ("syncRate", 4.0f)), 0, 10);
        cachedDepth    = std::clamp (readParam ("depth", 0.70f), 0.0f, 1.0f);
        shape          = std::clamp (juce::roundToInt (readParam ("shape", 0.0f)), 0, 3);
        cachedPhaseDeg = std::clamp (readParam ("phaseDeg", 0.0f), 0.0f, 180.0f);
        cachedSmooth   = std::clamp (readParam ("smooth", 0.20f), 0.0f, 1.0f);
        cachedOutputDb = std::clamp (readParam ("outputDb", 0.0f), -12.0f, 12.0f);

        if (modeSegmented != nullptr)
            modeSegmented->setSelected (mode);
        if (clockSegmented != nullptr)
            clockSegmented->setSelected (syncOn ? 1 : 0);

        auto setIdle = [] (ui::Knob& k, float v)
        {
            if (! k.isMouseButtonDown())
                k.setValue (static_cast<double> (v), juce::dontSendNotification);
        };
        setIdle (rateKnob,     cachedRateHz);
        setIdle (syncRateKnob, static_cast<float> (cachedSyncRate));
        setIdle (depthKnob,    cachedDepth);
        setIdle (phaseKnob,    cachedPhaseDeg);
        setIdle (smoothKnob,   cachedSmooth);
        setIdle (outputKnob,   cachedOutputDb);

        // Only the active rate control sits in the visible dial slot and tab order
        rateKnob.setVisible (! syncOn);
        syncRateKnob.setVisible (syncOn);
        rateKnob.setWantsKeyboardFocus (! syncOn);
        syncRateKnob.setWantsKeyboardFocus (syncOn);
        if (rateReadout != nullptr)
        {
            rateReadout->setVisible (! syncOn);
            rateReadout->setWantsKeyboardFocus (! syncOn);
        }
        if (syncRateReadout != nullptr)
        {
            syncRateReadout->setVisible (syncOn);
            syncRateReadout->setWantsKeyboardFocus (syncOn);
        }

        syncReadoutTexts();

        const bool curveParamsChanged = (prevBypassed != bypassed)
            || (prevMode != mode)
            || (prevSync != syncOn)
            || (prevShape != shape)
            || (std::abs (prevRate - cachedRateHz) > 1.0e-5f)
            || (prevSyncRate != cachedSyncRate)
            || (std::abs (prevDepth - cachedDepth) > 1.0e-5f)
            || (std::abs (prevPhase - cachedPhaseDeg) > 1.0e-4f)
            || (std::abs (prevSmooth - cachedSmooth) > 1.0e-5f);

        if (curveParamsChanged)
            invalidateCurveCache();

        if (prevShape != shape && waveformSelector != nullptr)
            waveformSelector->repaint();

        if (curveParamsChanged || std::abs (prevOut - cachedOutputDb) > 1.0e-4f)
            repaint();

        refreshing = false;
    }

    void MrTremoloView::syncAutomationNow()
    {
        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        const int ch = channel();
        if (ch < 0)
            return;

        refreshing = true;
        bool anyChanged = false;
        auto poll = [&] (ui::Knob& k, const char* id, float& target)
        {
            if (k.isMouseButtonDown())
                return;
            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, id))
            {
                if (std::abs (*v - target) > 1.0e-4f)
                {
                    target = *v;
                    k.setValue (static_cast<double> (*v), juce::dontSendNotification);
                    anyChanged = true;
                }
            }
        };
        poll (rateKnob,   "rate",     cachedRateHz);
        poll (depthKnob,  "depth",    cachedDepth);
        poll (phaseKnob,  "phaseDeg", cachedPhaseDeg);
        poll (smoothKnob, "smooth",   cachedSmooth);
        poll (outputKnob, "outputDb", cachedOutputDb);
        if (anyChanged)
        {
            syncReadoutTexts();
            invalidateCurveCache();
            repaint();
        }
        refreshing = false;
    }

    void MrTremoloView::updatePlayheadFromRuntime()
    {
        if (insertTelemetry.playheadNormOverride.has_value())
        {
            hasPlayhead = true;
            playheadNorm = std::clamp (*insertTelemetry.playheadNormOverride, 0.0, 1.0);
            return;
        }

        const auto* fx = studio.player().builtInEffect (effectId);
        if (fx != nullptr)
            tel = dsp::mrTremolo::readTelemetry (*fx);

        if (bypassed || reducedMotion)
        {
            hasPlayhead = false;
            return;
        }

        const bool playing = studio.player().isPlaying();
        if (syncOn)
        {
            if (! playing)
            {
                hasPlayhead = false;
                return;
            }
            int num = 4, den = 4;
            bool hasMeter = true;
            const double windowBeats = computeMeterBeatsPerBar (num, den, hasMeter) * static_cast<double> (std::max (1, localSpan));
            const double beat = studio.player().playheadBeat();
            if (! std::isfinite (beat) || windowBeats <= 0.0)
            {
                hasPlayhead = false;
                return;
            }
            hasPlayhead = true;
            playheadNorm = wrap01 (beat / windowBeats);
            return;
        }

        // Free mode: unwrap telemetry LFO phase while editor is visible (never invent motion if idle)
        if (fx == nullptr || ! playing)
        {
            hasPlayhead = false;
            lastTelPhase = -1.0f;
            return;
        }
        const float pNow = std::clamp (tel.phase, 0.0f, 1.0f);
        if (lastTelPhase < 0.0f)
        {
            lastTelPhase = pNow;
            freeUnwrappedPhase = static_cast<double> (pNow);
        }
        else
        {
            double delta = static_cast<double> (pNow - lastTelPhase);
            if (delta < -0.5)
                delta += 1.0;
            else if (delta > 0.5)
                delta -= 1.0;
            if (delta >= 0.0)
                freeUnwrappedPhase += delta;
            lastTelPhase = pNow;
        }
        const double windowCycles = static_cast<double> (std::max (1, localSpan));
        hasPlayhead = true;
        playheadNorm = wrap01 (freeUnwrappedPhase / windowCycles);
    }

    void MrTremoloView::timerCallback()
    {
        if (! isVisible())
        {
            stopTimer();
            return;
        }

        syncAutomationNow();

        if (levels.update (studio.player().builtInEffect (effectId), studio.player().sampleRateInUse())
            || (levels.hasBeenLive() && ! insertTelemetry.hasPeakLevels))
        {
            const bool wasShown = insertTelemetry.hasPeakLevels;
            auto next = insertTelemetry;
            next.hasPeakLevels = true;
            next.peakL = levels.outputPeak (0);
            next.peakR = levels.outputPeak (1);
            if (! wasShown)
                setInsertTelemetry (next);
            else
            {
                insertTelemetry = next;
                if (outputMeter != nullptr)
                    outputMeter->repaint();
            }
        }

        const double bpmNow = activeBpm();
        if (std::abs (bpmNow - lastObservedBpm) > 0.01)
        {
            lastObservedBpm = bpmNow;
            if (syncOn)
            {
                invalidateCurveCache();
                repaint();
            }
        }

        const bool prevHad = hasPlayhead;
        const double prevNorm = playheadNorm;
        updatePlayheadFromRuntime();

        // Repaint ONLY the narrow moving playhead strip during steady playback
        if (! inspecting && rhythmPlot != nullptr)
        {
            if (hasPlayhead != prevHad || (hasPlayhead && std::abs (playheadNorm - prevNorm) > 1.0e-4))
            {
                rhythmPlot->repaint (rhythmPlot->playheadDirtyStrip (prevHad ? prevNorm : playheadNorm, playheadNorm));
                ++partialRepaintCount;
            }
        }
    }

    void MrTremoloView::stepTimerForTest()
    {
        timerCallback();
    }

    // =========================================================================
    // Events, Visibility, Resizing & Painting
    // =========================================================================
    void MrTremoloView::lookAndFeelChanged()
    {
        if (knobLnf != nullptr)
            knobLnf->invalidateAll();
        invalidateCurveCache();
        repaint();
    }

    void MrTremoloView::visibilityChanged()
    {
        if (isVisible())
        {
            lastTelPhase = -1.0f;
            if (! isTimerRunning())
                startTimerHz (30);
        }
        else
        {
            stopTimer();
        }
    }

    void MrTremoloView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    bool MrTremoloView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::F1Key)
        {
            showHelp();
            return true;
        }
        return false;
    }

    void MrTremoloView::resized()
    {
        const float s = currentScale();
        if (chrome == nullptr)
            return;
        chrome->layout (getLocalBounds(), s);

        const auto lt = computeLayout (getLocalBounds());

        if (modeSegmented != nullptr)
            modeSegmented->setBounds (lt.rectI (26.0f, 105.0f, 197.0f, 34.0f));
        if (clockSegmented != nullptr)
            clockSegmented->setBounds (lt.rectI (26.0f, 168.0f, 197.0f, 34.0f));

        // Five visible dials centered at x = 310, 451, 592, 733, 874; y = 148
        const float dialXs[5] { 310.0f, 451.0f, 592.0f, 733.0f, 874.0f };
        const int dialSide = std::max (42, juce::roundToInt (94.0f * std::min (lt.sx, lt.bodyScaleY)));
        auto placeDial = [&] (int slot, ui::Knob& k)
        {
            const auto c = lt.pt (dialXs[slot], 148.0f);
            k.setBounds (juce::Rectangle<int> (dialSide, dialSide).withCentre ({ juce::roundToInt (c.x), juce::roundToInt (c.y) }));
        };
        placeDial (0, rateKnob);
        placeDial (0, syncRateKnob);
        placeDial (1, depthKnob);
        placeDial (2, phaseKnob);
        placeDial (3, smoothKnob);
        placeDial (4, outputKnob);

        auto placeReadout = [&] (int slot, ValueReadout* ro)
        {
            if (ro != nullptr)
                ro->setBounds (lt.rectI (dialXs[slot] - 49.0f, 186.0f, 98.0f, 24.0f));
        };
        placeReadout (0, rateReadout.get());
        placeReadout (0, syncRateReadout.get());
        placeReadout (1, depthReadout.get());
        placeReadout (2, phaseReadout.get());
        placeReadout (3, smoothReadout.get());
        placeReadout (4, outputReadout.get());

        // Shape & Waveform row (expands to 936px when Output peak telemetry is absent)
        if (insertTelemetry.hasPeakLevels)
        {
            if (shapePreview != nullptr)     shapePreview->setBounds     (lt.rectI (26.0f, 253.0f, 240.0f, 57.0f));
            if (waveformSelector != nullptr) waveformSelector->setBounds (lt.rectI (284.0f, 253.0f, 413.0f, 57.0f));
            if (outputMeter != nullptr)
            {
                outputMeter->setVisible (true);
                outputMeter->setBounds (lt.rectI (722.0f, 225.0f, 226.0f, 96.0f));
            }
        }
        else
        {
            if (shapePreview != nullptr)     shapePreview->setBounds     (lt.rectI (26.0f, 253.0f, 344.0f, 57.0f));
            if (waveformSelector != nullptr) waveformSelector->setBounds (lt.rectI (388.0f, 253.0f, 546.0f, 57.0f));
            if (outputMeter != nullptr)
            {
                outputMeter->setVisible (false);
                outputMeter->setBounds (0, 0, 0, 0);
            }
        }

        // Rhythm span selector & plot
        if (spanSegmented != nullptr)
            spanSegmented->setBounds (lt.rectI (788.0f, 334.0f, 146.0f, 25.0f));
        if (rhythmPlot != nullptr)
            rhythmPlot->setBounds (lt.rectI (26.0f, 362.0f, 908.0f, 83.0f));

        // Footer Help button tucked cleanly to the left of PluginChrome's "Modulation" label
        if (helpButton != nullptr)
        {
            const auto bounds = getLocalBounds();
            const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (baseWidth);
            const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (baseHeight);
            const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * sy));
            const int footY = bounds.getBottom() - footH - std::max (2, juce::roundToInt (6.0f * sy));
            const int btnH  = std::clamp (juce::roundToInt (30.0f * sy), 20, 34);
            const int btnY  = footY + (footH - btnH) / 2;
            const int gripSz = std::clamp (juce::roundToInt (20.0f * sy), 14, 24);
            const int zoomW  = std::clamp (juce::roundToInt (56.0f * sx), 42, 72);
            const int footRight = bounds.getX() + std::max (8, juce::roundToInt (12.0f * sx))
                                + std::max (80, bounds.getWidth() - std::max (16, juce::roundToInt (24.0f * sx)));
            const int zoomX = footRight - gripSz - zoomW - 8;
            const int famW  = std::clamp (juce::roundToInt (78.0f * sx), 52, 104);
            const int famX  = zoomX - famW - 6;
            const int helpW = s < 0.70f ? std::max (28, btnH + 6) : std::clamp (juce::roundToInt (68.0f * sx), 52, 92);
            helpButton->setBounds (famX - helpW - 8, btnY, helpW, btnH);
        }
    }

    void MrTremoloView::paint (juce::Graphics& g)
    {
        const float s = currentScale();
        if (chrome == nullptr)
            return;

        chrome->paint (g, getLocalBounds(), s, true);

        const auto lt = computeLayout (getLocalBounds());
        const bool compact = s < 0.70f;

        // 1. Control Strip Card (12, 78, 936, 139)
        const auto ctrlCard = lt.rectF (12.0f, 78.0f, 936.0f, 139.0f);
        paintMetalCard (g, ctrlCard, s);

        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (11.5f * s, 8.0f, 15.0f), Weight::semibold));
        g.drawText ("MODE",  lt.rectF (27.0f, 86.0f, 120.0f, 16.0f), juce::Justification::centredLeft, true);
        g.drawText ("CLOCK", lt.rectF (27.0f, 149.0f, 120.0f, 16.0f), juce::Justification::centredLeft, true);

        // Vertical dividers around the modulation dial bank
        g.setColour (sectionHairline());
        const auto div1Top = lt.pt (238.0f, 93.0f),  div1Bot = lt.pt (238.0f, 203.0f);
        const auto div2Top = lt.pt (803.0f, 93.0f),  div2Bot = lt.pt (803.0f, 203.0f);
        g.drawLine (div1Top.x, div1Top.y, div1Bot.x, div1Bot.y, 1.0f);
        g.drawLine (div2Top.x, div2Top.y, div2Bot.x, div2Bot.y, 1.0f);

        // Five visible dial headings
        const float dialXs[5] { 310.0f, 451.0f, 592.0f, 733.0f, 874.0f };
        const char* dialLabels[5] { syncOn ? "Sync Rate" : "Rate", "Depth", "Phase", "Smooth", "Output" };
        g.setColour (colour::text);
        g.setFont (font (std::clamp (14.0f * s, 9.5f, 18.0f), Weight::semibold));
        for (int i = 0; i < 5; ++i)
        {
            g.drawText (dialLabels[i],
                        lt.rectF (dialXs[i] - 58.0f, 85.0f, 116.0f, 20.0f),
                        juce::Justification::centred, true);
        }

        // 2. Shape + Waveform Card (702px with Output meter, 936px when expanded)
        const float shapeW = insertTelemetry.hasPeakLevels ? 702.0f : 936.0f;
        const float shapePlotRight = insertTelemetry.hasPeakLevels ? 266.0f : 370.0f;
        const float waveHeaderX = insertTelemetry.hasPeakLevels ? 284.0f : 388.0f;
        paintMetalCard (g, lt.rectF (12.0f, 225.0f, shapeW, 96.0f), s);

        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (11.8f * s, 8.0f, 15.0f), Weight::semibold));
        g.drawText ("SHAPE",    lt.rectF (26.0f, 232.0f, 90.0f, 16.0f), juce::Justification::centredLeft, true);
        g.drawText ("WAVEFORM", lt.rectF (waveHeaderX, 232.0f, 120.0f, 16.0f), juce::Justification::centredLeft, true);
        if (! compact)
        {
            g.setFont (font (std::clamp (11.8f * s, 8.0f, 14.5f), Weight::medium));
            g.drawText ("One cycle",
                        lt.rectF (shapePlotRight - 100.0f, 232.0f, 100.0f, 16.0f),
                        juce::Justification::centredRight, true);
        }

        // 3. Rhythm Card (12, 329, 936, 127)
        paintMetalCard (g, lt.rectF (12.0f, 329.0f, 936.0f, 127.0f), s);

        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (11.8f * s, 8.0f, 15.0f), Weight::semibold));
        g.drawText ("RHYTHM", lt.rectF (26.0f, 338.0f, 80.0f, 18.0f), juce::Justification::centredLeft, true);

        // Channel legend (solid L + R when merged; solid L + dashed R when split)
        const bool merged = channelsMerged();
        const auto legA0 = lt.pt (114.0f, 347.0f), legA1 = lt.pt (134.0f, 347.0f);
        g.setColour (primaryAccent());
        g.drawLine (legA0.x, legA0.y, legA1.x, legA1.y, std::max (1.5f, 2.3f * s));
        g.setColour (colour::text);
        g.setFont (font (std::clamp (12.8f * s, 8.5f, 16.0f), Weight::semibold));
        g.drawText (merged ? "L + R" : "L",
                    lt.rectF (140.0f, 338.0f, merged ? 54.0f : 22.0f, 18.0f),
                    juce::Justification::centredLeft, true);

        if (! merged)
        {
            const auto legB0 = lt.pt (166.0f, 347.0f), legB1 = lt.pt (189.0f, 347.0f);
            juce::Path dashSrc, dashOut;
            dashSrc.startNewSubPath (legB0);
            dashSrc.lineTo (legB1);
            const float dd[2] { std::max (2.5f, 4.0f * s), std::max (2.0f, 3.5f * s) };
            juce::PathStrokeType (std::max (1.5f, 2.2f * s)).createDashedStroke (dashOut, dashSrc, dd, 2);
            g.setColour (rightChannelColour());
            g.fillPath (dashOut);
            g.setColour (colour::text);
            g.drawText ("R", lt.rectF (195.0f, 338.0f, 22.0f, 18.0f), juce::Justification::centredLeft, true);
        }

        // Subtitle or live inspection percentage readout
        if (! compact)
        {
            juce::String subTxt;
            if (inspecting)
            {
                ensureSettledCycle();
                const auto gp = settledCache.sampleAt (inspectNorm * computeWindowCycles());
                subTxt = "L " + juce::String (juce::roundToInt (gp.left * 100.0)) + "%   R "
                       + juce::String (juce::roundToInt (gp.right * 100.0)) + "%";
            }
            else
            {
                subTxt = (mode == 1) ? "Stereo pan gains" : "Stereo gain";
            }
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (12.6f * s, 8.5f, 15.5f), Weight::medium));
            g.drawText (subTxt, lt.rectF (226.0f, 338.0f, 180.0f, 18.0f), juce::Justification::centredLeft, true);
        }

        // Center-right effective frequency & cycle period readout
        {
            const double hz = displayedRateHz();
            const double sec = 1.0 / std::max (0.001, hz);
            const juce::String timingStr = formatRateReadout (hz) + " Hz" + utf8Middot()
                                         + juce::String (sec, 3) + " s / cycle";
            g.setColour (colour::text);
            g.setFont (monoFont (std::clamp (12.6f * s, 8.5f, 15.5f)));
            g.drawText (timingStr, lt.rectF (390.0f, 338.0f, 232.0f, 18.0f), juce::Justification::centredRight, true);
        }

        // Span ruler label (respects real host time signature)
        {
            int num = 4, den = 4;
            bool hasMeter = true;
            (void) computeMeterBeatsPerBar (num, den, hasMeter);
            juce::String spanLabel;
            if (! syncOn)
                spanLabel = "Cycles";
            else if (hasMeter)
                spanLabel = "Bars" + utf8Middot() + juce::String (num) + "/" + juce::String (den);
            else
                spanLabel = "Beats";

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (12.5f * s, 8.5f, 15.5f), Weight::semibold));
            g.drawText (spanLabel, lt.rectF (650.0f, 338.0f, 126.0f, 18.0f), juce::Justification::centredRight, true);
        }

        // Subtle live clock status readout in footer (left of Help button, hidden at compact scales)
        if (! compact && helpButton != nullptr)
        {
            const juce::String clockStatus = bypassed
                ? juce::String ("Bypassed")
                : (syncOn ? (juce::String (juce::roundToInt (activeBpm())) + " BPM") : juce::String ("Free rate"));
            const auto hb = helpButton->getBounds();
            const auto statusBox = juce::Rectangle<int> (hb.getX() - juce::roundToInt (86.0f * s),
                                                         hb.getY(),
                                                         juce::roundToInt (76.0f * s),
                                                         hb.getHeight());
            g.setColour (colour::textDim);
            g.setFont (monoFont (std::clamp (12.0f * s, 9.0f, 14.0f)));
            g.drawText (clockStatus, statusBox, juce::Justification::centredRight, true);
        }
    }
}
