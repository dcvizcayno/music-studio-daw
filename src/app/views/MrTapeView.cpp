#include "MrTapeView.h"

#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../Theme.h"
#include "../ui/TablerIcons.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;
    namespace mt = dsp::mrTape;

    namespace
    {
        constexpr float kBaseW = 960.0f;
        constexpr float kBaseH = 508.0f;
        constexpr float kPiF   = juce::MathConstants<float>::pi;
        constexpr float kTwoPiF = juce::MathConstants<float>::twoPi;
        constexpr float kDegToRad = kPiF / 180.0f;
        constexpr double kTwoPiD = 2.0 * std::numbers::pi;
        constexpr float kDialStartDeg = -139.0f;
        constexpr float kDialEndDeg   =  139.0f;
        constexpr float kDialSweepDeg =  278.0f;

        constexpr const char* kOxideFinishKey = "mrTapeOxideRedFinish";

        [[nodiscard]] juce::String utf8Minus()  { return juce::String::fromUTF8 ("\xE2\x88\x92"); }
        [[nodiscard]] juce::String utf8Middot() { return juce::String::fromUTF8 ("\xC2\xB7"); }
        [[nodiscard]] juce::String utf8Times()  { return juce::String::fromUTF8 ("\xC3\x97"); }

        struct ParamMeta
        {
            const char* id;
            const char* label;
            const char* tooltip;
            double minVal;
            double maxVal;
            double defVal;
            bool logarithmic;
            bool stepped;
            double coarseStep;
        };

        constexpr std::array<ParamMeta, 8> kParamMeta {{
            { "speed", "Tape Speed",
              "Tape speed in IPS (7.5 IPS = 55 Hz bump / 10.5 kHz cap, 15 IPS = 85 Hz / 16.5 kHz, 30 IPS = 120 Hz / 21 kHz)",
              0.0, 2.0, 1.0, false, true, 1.0 },
            { "driveDb", "Drive",
              "4x oversampled asymmetric magnetic hysteresis drive (0 to +24 dB; Shift for fine drag, double-click resets to +4.0 dB)",
              0.0, 24.0, 4.0, false, false, 0.5 },
            { "bumpDb", "Head Bump",
              "Speed-linked magnetic head low-end resonance boost (0 to +6 dB; omitted at 0.01 dB or below)",
              0.0, 6.0, 1.5, false, false, 0.2 },
            { "hfRollHz", "HF Roll-off",
              "Smooth tape high-frequency roll-off (6.0 to 20.0 kHz logarithmic; effective cutoff capped by tape speed)",
              6000.0, 20000.0, 15000.0, true, false, 500.0 },
            { "wowFlutter", "Wow / Flutter",
              "Deterministic capstan wow and guide flutter pitch modulation on the wet path (0% = bypassed)",
              0.0, 1.0, 0.0, false, false, 0.02 },
            { "noiseOn", "Tape Hiss",
              "Optional deterministic analog tape hiss (Off by default so silent tracks stay exact 0.0)",
              0.0, 1.0, 0.0, false, true, 1.0 },
            { "mix", "Mix",
              "16-sample latency-aligned Dry / Tape parallel blend (0% bit-exact dry to 100% wet)",
              0.0, 1.0, 1.0, false, false, 0.02 },
            { "outputDb", "Output",
              "Post-blend output trim (-18.0 to +12.0 dB; unity 0.0 dB; Shift for fine drag, double-click resets)",
              -18.0, 12.0, 0.0, false, false, 0.5 }
        }};

        [[nodiscard]] float sanitizeParam (int idx, float v) noexcept
        {
            if (idx < 0 || idx >= static_cast<int> (kParamMeta.size()))
                return 0.0f;
            const auto& m = kParamMeta[static_cast<size_t> (idx)];
            if (! std::isfinite (v))
                v = static_cast<float> (m.defVal);
            v = std::clamp (v, static_cast<float> (m.minVal), static_cast<float> (m.maxVal));
            if (m.stepped)
                v = std::round (v);
            return v;
        }

        [[nodiscard]] double paramToNorm (int idx, double v) noexcept
        {
            const auto& m = kParamMeta[static_cast<size_t> (std::clamp (idx, 0, 7))];
            const double clamped = std::clamp (std::isfinite (v) ? v : m.defVal, m.minVal, m.maxVal);
            if (m.logarithmic)
                return std::clamp (std::log (clamped / m.minVal) / std::log (m.maxVal / m.minVal), 0.0, 1.0);
            return std::clamp ((clamped - m.minVal) / (m.maxVal - m.minVal), 0.0, 1.0);
        }

        [[nodiscard]] double normToParam (int idx, double f) noexcept
        {
            const auto& m = kParamMeta[static_cast<size_t> (std::clamp (idx, 0, 7))];
            const double t = std::clamp (std::isfinite (f) ? f : 0.0, 0.0, 1.0);
            double v = m.logarithmic ? (m.minVal * std::pow (m.maxVal / m.minVal, t))
                                     : (m.minVal + (m.maxVal - m.minVal) * t);
            if (m.stepped)
                v = std::round (v);
            return std::clamp (v, m.minVal, m.maxVal);
        }

        [[nodiscard]] juce::Point<float> polarPoint (float cx, float cy, float r, float degFromTop) noexcept
        {
            const float rad = degFromTop * kDegToRad;
            return { cx + r * std::sin (rad), cy - r * std::cos (rad) };
        }

        void strokeArcDeg (juce::Graphics& g, float cx, float cy, float r, float deg0, float deg1,
                           juce::Colour col, float strokeW)
        {
            if (std::fabs (deg1 - deg0) < 0.05f)
                return;
            juce::Path p;
            p.addCentredArc (cx, cy, r, r, 0.0f, deg0 * kDegToRad, deg1 * kDegToRad, true);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // =========================================================================
        // Token-derived palette helpers (100% theme tokens, zero hardcoded colours)
        // =========================================================================
        [[nodiscard]] juce::Colour pureLightAnchor() noexcept
        {
            return colour::pianoWhite.brighter (0.65f);
        }

        [[nodiscard]] juce::Colour deepHardwareBlack() noexcept
        {
            return colour::pianoBlack.darker (0.28f);
        }

        [[nodiscard]] juce::Colour hardwareShadow() noexcept
        {
            return colour::pianoBlack.darker (0.70f);
        }

        struct PlatePalette
        {
            juce::Colour plateTop;
            juce::Colour plateMid;
            juce::Colour plateBot;
            juce::Colour plateTail;
            juce::Colour fg;
            juce::Colour muted;
            juce::Colour trim;
            juce::Colour onTrim;
            juce::Colour split;
            juce::Colour groove;
            juce::Colour badgeFill;
            juce::Colour badgeBorder;
            juce::Colour wellFill;
            juce::Colour wellBorder;
            juce::Colour offPillText;
        };

        [[nodiscard]] PlatePalette makePlatePalette (bool oxideRed, bool isBypassed) noexcept
        {
            PlatePalette p {};
            const auto& lk = currentLook();
            const auto lightA = pureLightAnchor();
            const auto darkA = deepHardwareBlack();

            p.wellFill = darkA;
            p.wellBorder = lightA.withAlpha (oxideRed ? 0.34f : (lk.dark ? 0.24f : 0.20f));
            p.offPillText = lightA.interpolatedWith (colour::pianoWhite, 0.20f);

            if (oxideRed)
            {
                // Oxide-red studio enamel derived cleanly from semantic danger token
                const auto redAnchor = colour::danger.withHue (0.988f);
                p.plateTop  = redAnchor.withSaturation (0.65f).withBrightness (0.72f);
                p.plateMid  = redAnchor.withSaturation (0.71f).withBrightness (0.59f);
                p.plateBot  = redAnchor.withSaturation (0.72f).withBrightness (0.52f);
                p.plateTail = redAnchor.withSaturation (0.70f).withBrightness (0.58f);
                p.fg        = lightA.interpolatedWith (colour::warning, 0.14f);
                p.muted     = p.fg.interpolatedWith (p.plateTop, 0.28f);
                const auto creamTrim = colour::warning.interpolatedWith (lightA, 0.62f);
                p.trim      = isBypassed ? p.muted.withSaturation (0.14f) : creamTrim;
                p.onTrim    = darkA.interpolatedWith (colour::warning, 0.16f).darker (0.20f);
                p.split     = p.plateBot.darker (0.42f);
                p.groove    = p.plateTop.brighter (0.18f);
                p.badgeFill = p.split.withAlpha (0.28f);
                p.badgeBorder = lightA.withAlpha (0.35f);
            }
            else
            {
                p.plateTop  = colour::panel.interpolatedWith (colour::text, lk.dark ? 0.055f : 0.02f);
                p.plateMid  = colour::panel;
                p.plateBot  = colour::panel.interpolatedWith (colour::canvas, lk.dark ? 0.14f : 0.06f);
                p.plateTail = p.plateMid;
                p.fg        = colour::text;
                p.muted     = colour::textDim;
                p.trim      = isBypassed ? colour::textDim : colour::accent;
                p.onTrim    = isBypassed ? colour::canvas : colour::onAccent;
                p.split     = colour::lineStrong;
                p.groove    = colour::panel.interpolatedWith (colour::text, lk.dark ? 0.14f : 0.08f);
                p.badgeFill = colour::raised.withAlpha (0.85f);
                p.badgeBorder = colour::lineStrong;
            }
            return p;
        }

        [[nodiscard]] juce::Colour vuPaperCentre (bool isBypassed) noexcept
        {
            const auto ivory = pureLightAnchor().interpolatedWith (colour::warning, 0.12f);
            return isBypassed ? ivory.interpolatedWith (colour::pianoWhite, 0.40f).darker (0.08f) : ivory;
        }

        [[nodiscard]] juce::Colour vuPaperMid (bool isBypassed) noexcept
        {
            const auto cream = pureLightAnchor().interpolatedWith (colour::warning, 0.28f);
            return isBypassed ? cream.withSaturation (0.18f).darker (0.16f) : cream;
        }

        [[nodiscard]] juce::Colour vuPaperEdge (bool isBypassed) noexcept
        {
            const auto warmEdge = pureLightAnchor().interpolatedWith (colour::warning, 0.42f).darker (0.12f);
            return isBypassed ? warmEdge.withSaturation (0.16f).darker (0.20f) : warmEdge;
        }

        [[nodiscard]] juce::Colour vuInkBrown() noexcept
        {
            return deepHardwareBlack().interpolatedWith (colour::warning, 0.18f);
        }

        [[nodiscard]] juce::Colour vuHotRed() noexcept
        {
            return colour::danger.withHue (0.018f).withSaturation (0.78f).withBrightness (0.69f);
        }

        [[nodiscard]] juce::Colour copperCapHi() noexcept
        {
            return colour::warning.withHue (0.058f).withSaturation (0.58f).withBrightness (0.74f);
        }

        [[nodiscard]] juce::Colour copperCapMid() noexcept
        {
            return colour::warning.withHue (0.036f).withSaturation (0.62f).withBrightness (0.56f);
        }

        [[nodiscard]] juce::Colour copperCapDark() noexcept
        {
            return colour::warning.withHue (0.025f).withSaturation (0.53f).withBrightness (0.25f);
        }

        [[nodiscard]] juce::Colour steelBlueCapHi() noexcept
        {
            return colour::band4.withHue (0.530f).withSaturation (0.37f).withBrightness (0.64f);
        }

        [[nodiscard]] juce::Colour steelBlueCapMid() noexcept
        {
            return colour::band4.withHue (0.550f).withSaturation (0.53f).withBrightness (0.41f);
        }

        [[nodiscard]] juce::Colour steelBlueCapDark() noexcept
        {
            return colour::band4.withHue (0.560f).withSaturation (0.59f).withBrightness (0.21f);
        }

        [[nodiscard]] juce::Colour graphiteCapHi() noexcept
        {
            return colour::pianoBlack.interpolatedWith (colour::pianoWhite, 0.42f);
        }

        [[nodiscard]] juce::Colour graphiteCapMid() noexcept
        {
            return colour::pianoBlack.interpolatedWith (colour::pianoWhite, 0.19f);
        }

        [[nodiscard]] juce::Colour graphiteCapDark() noexcept
        {
            return deepHardwareBlack();
        }

        [[nodiscard]] juce::Colour dialArcColour (int paramIdx, bool isBypassed) noexcept
        {
            if (isBypassed)
                return colour::textDim;
            const auto lightA = pureLightAnchor();
            if (paramIdx == mt::driveIndex)
                return colour::warning.withHue (0.068f).withSaturation (0.52f).withBrightness (0.98f);
            if (paramIdx == mt::wowFlutterIndex)
                return colour::meterLow.interpolatedWith (lightA, 0.52f);
            return colour::band4.interpolatedWith (lightA, 0.36f);
        }

        [[nodiscard]] juce::Colour readoutTextColour (bool isBypassed) noexcept
        {
            if (isBypassed)
                return colour::pianoWhite.withAlpha (0.78f);
            return colour::warning.interpolatedWith (pureLightAnchor(), 0.56f);
        }

        [[nodiscard]] juce::Colour plasticCapLight() noexcept
        {
            return pureLightAnchor().interpolatedWith (colour::warning, 0.08f);
        }

        [[nodiscard]] juce::Colour plasticCapMid() noexcept
        {
            return colour::pianoWhite.interpolatedWith (colour::warning, 0.16f);
        }

        [[nodiscard]] juce::Colour plasticCapShade() noexcept
        {
            return colour::pianoWhite.interpolatedWith (colour::pianoBlack, 0.24f);
        }

        [[nodiscard]] juce::Colour toneCurveCyan (bool isBypassed) noexcept
        {
            if (isBypassed)
                return colour::textDim;
            return colour::band4.interpolatedWith (pureLightAnchor(), 0.42f);
        }

        [[nodiscard]] juce::Colour toneBumpGold (bool isBypassed) noexcept
        {
            if (isBypassed)
                return colour::textDim;
            return colour::warning.interpolatedWith (pureLightAnchor(), 0.45f);
        }

        [[nodiscard]] juce::Colour oxidePackBrown (bool alternate) noexcept
        {
            const auto base = colour::warning.withHue (0.055f).withSaturation (0.48f);
            return base.withBrightness (alternate ? 0.30f : 0.40f);
        }

        [[nodiscard]] juce::Colour tapeRibbonCopper() noexcept
        {
            return colour::warning.withHue (0.072f).withSaturation (0.52f).withBrightness (0.64f);
        }

        void drawSlottedScrew (juce::Graphics& g, float cx, float cy, float s)
        {
            const float rOuter = 4.4f * s;
            const float rInner = 3.1f * s;
            g.setColour (deepHardwareBlack());
            g.fillEllipse (cx - rOuter, cy - rOuter, rOuter * 2.0f, rOuter * 2.0f);
            g.setColour (pureLightAnchor().withAlpha (0.20f));
            g.drawEllipse (cx - rOuter, cy - rOuter, rOuter * 2.0f, rOuter * 2.0f, std::max (0.7f, 1.0f * s));
            g.setColour (graphiteCapMid());
            g.fillEllipse (cx - rInner, cy - rInner, rInner * 2.0f, rInner * 2.0f);
            g.setColour (hardwareShadow());
            g.drawEllipse (cx - rInner, cy - rInner, rInner * 2.0f, rInner * 2.0f, std::max (0.6f, 0.9f * s));
            g.drawLine (cx - 1.6f * s, cy + 1.6f * s, cx + 1.6f * s, cy - 1.6f * s, std::max (0.8f, 1.3f * s));
        }

        void drawNickelGradientRect (juce::Graphics& g, juce::Rectangle<float> r, float rad)
        {
            const auto hi = pureLightAnchor().interpolatedWith (colour::warning, 0.04f);
            const auto mid = colour::pianoWhite.interpolatedWith (colour::pianoBlack, 0.32f);
            const auto lo = colour::pianoWhite.interpolatedWith (colour::pianoBlack, 0.48f);
            juce::ColourGradient grad (hi, r.getX(), r.getY(), lo, r.getX(), r.getBottom(), false);
            grad.addColour (0.35, mid);
            grad.addColour (0.68, hi.interpolatedWith (mid, 0.30f));
            g.setGradientFill (grad);
            g.fillRoundedRectangle (r, rad);
        }

        void drawPlasticCapRect (juce::Graphics& g, juce::Rectangle<float> r, float rad)
        {
            juce::ColourGradient grad (plasticCapMid(), r.getX(), r.getY(), plasticCapMid(), r.getX(), r.getBottom(), false);
            grad.addColour (0.32, plasticCapLight());
            grad.addColour (0.72, plasticCapShade());
            g.setGradientFill (grad);
            g.fillRoundedRectangle (r, rad);
        }

        void drawBiquadMag (double b0, double b1, double b2, double a1, double a2,
                            double c, double s, double c2, double s2, double& magAcc) noexcept
        {
            const double numRe = b0 + b1 * c + b2 * c2;
            const double numIm = -(b1 * s + b2 * s2);
            const double denRe = 1.0 + a1 * c + a2 * c2;
            const double denIm = -(a1 * s + a2 * s2);
            const double den = std::hypot (denRe, denIm);
            if (den > 1.0e-12)
                magAcc *= std::hypot (numRe, numIm) / den;
        }
    }

    // =========================================================================
    // Layout coordinate mapping (exact 960x508 design space)
    // =========================================================================
    struct MrTapeView::Layout
    {
        float sx = 1.0f;
        float sy = 1.0f;
        float s  = 1.0f;
        bool compact = false;

        [[nodiscard]] float mx (float x) const noexcept { return x * sx; }
        [[nodiscard]] float my (float y) const noexcept { return y * sy; }
        [[nodiscard]] juce::Rectangle<float> rectF (float x, float y, float w, float h) const noexcept
        {
            return { x * sx, y * sy, w * sx, h * sy };
        }
        [[nodiscard]] juce::Rectangle<int> rect (float x, float y, float w, float h) const noexcept
        {
            return rectF (x, y, w, h).toNearestInt();
        }
    };

    MrTapeView::Layout MrTapeView::computeLayout (juce::Rectangle<int> bounds) const noexcept
    {
        Layout lt;
        lt.sx = static_cast<float> (std::max (1, bounds.getWidth())) / kBaseW;
        lt.sy = static_cast<float> (std::max (1, bounds.getHeight())) / kBaseH;
        lt.s  = std::min (lt.sx, lt.sy);
        lt.compact = currentScale() < 0.70f;
        return lt;
    }

    // =========================================================================
    // Static Preferences & Pure DSP / Calibration Math
    // =========================================================================
    float MrTapeView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrTapeDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrTapeView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrTapeDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrTapeView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrTapeDefaultScale);
        props.saveIfNeeded();
    }

    bool MrTapeView::loadOxideRedFinish()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        return props.getBoolValue (kOxideFinishKey, true);
    }

    void MrTapeView::saveOxideRedFinish (bool oxideRed)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (kOxideFinishKey, oxideRed);
        props.saveIfNeeded();
    }

    double MrTapeView::speedHeadBumpHz (int speedIdx) noexcept
    {
        const int sp = std::clamp (speedIdx, 0, 2);
        return sp == 0 ? 55.0 : (sp == 1 ? 85.0 : 120.0);
    }

    double MrTapeView::speedHpfHz (int speedIdx) noexcept
    {
        const int sp = std::clamp (speedIdx, 0, 2);
        return sp == 0 ? 22.0 : (sp == 1 ? 28.0 : 38.0);
    }

    double MrTapeView::speedTrebleCapHz (int speedIdx) noexcept
    {
        const int sp = std::clamp (speedIdx, 0, 2);
        return sp == 0 ? 10500.0 : (sp == 1 ? 16500.0 : 21000.0);
    }

    double MrTapeView::speedDriveScale (int speedIdx) noexcept
    {
        const int sp = std::clamp (speedIdx, 0, 2);
        return sp == 0 ? 1.25 : (sp == 1 ? 1.00 : 0.78);
    }

    double MrTapeView::speedReelRadPerSec (int speedIdx) noexcept
    {
        const int sp = std::clamp (speedIdx, 0, 2);
        return sp == 0 ? 1.6 : (sp == 1 ? 3.2 : 6.4);
    }

    double MrTapeView::effectiveHfRollHz (int speedIdx, double hfRollHz, double sampleRate) noexcept
    {
        const double sr = std::max (8000.0, std::isfinite (sampleRate) ? sampleRate : 48000.0);
        const double clamped = std::clamp (std::isfinite (hfRollHz) ? hfRollHz : 15000.0, 6000.0, 20000.0);
        const double capped = std::min (clamped, speedTrebleCapHz (speedIdx));
        return std::min (capped, sr * 0.45);
    }

    bool MrTapeView::isHfRollStageActive (int speedIdx, double hfRollHz, double sampleRate) noexcept
    {
        const double sr = std::max (8000.0, std::isfinite (sampleRate) ? sampleRate : 48000.0);
        const double clamped = std::clamp (std::isfinite (hfRollHz) ? hfRollHz : 15000.0, 6000.0, 20000.0);
        const double capped = std::min (clamped, speedTrebleCapHz (speedIdx));
        return capped < 19800.0 && capped < sr * 0.45;
    }

    double MrTapeView::computeToneMagnitudeDb (double freqHz,
                                               int speedIdx,
                                               float bumpDb,
                                               float hfRollHz,
                                               double sampleRate) noexcept
    {
        const double sr = std::max (8000.0, std::isfinite (sampleRate) ? sampleRate : 48000.0);
        const double nyqSafe = sr * 0.45;
        const double f = std::clamp (std::isfinite (freqHz) ? freqHz : 1000.0, 10.0, nyqSafe);
        const int sp = std::clamp (speedIdx, 0, 2);
        const double w  = kTwoPiD * f / sr;
        const double c  = std::cos (w);
        const double s  = std::sin (w);
        const double c2 = std::cos (2.0 * w);
        const double s2 = std::sin (2.0 * w);

        double mag = 1.0;

        // 1. Sub-head HPF (Q = 0.7071)
        {
            const double fh = std::min (speedHpfHz (sp), nyqSafe);
            const double wh = kTwoPiD * fh / sr;
            const double ch = std::cos (wh);
            const double a  = std::sin (wh) / (2.0 * 0.7071);
            const double k  = (1.0 + ch) * 0.5;
            const double a0 = 1.0 + a;
            drawBiquadMag (k / a0, (-2.0 * k) / a0, k / a0, (-2.0 * ch) / a0, (1.0 - a) / a0, c, s, c2, s2, mag);
        }

        // 2. Head Bump peaking bell (Q = 1.15, omitted when bumpDb <= 0.01 dB)
        const double bDb = std::clamp (std::isfinite (bumpDb) ? static_cast<double> (bumpDb) : 1.5, 0.0, 6.0);
        if (bDb > 0.01)
        {
            const double fb = std::min (speedHeadBumpHz (sp), nyqSafe);
            const double wb = kTwoPiD * fb / sr;
            const double cb = std::cos (wb);
            const double a  = std::sin (wb) / (2.0 * 1.15);
            const double g  = std::pow (10.0, bDb / 40.0);
            const double a0 = 1.0 + a / g;
            drawBiquadMag ((1.0 + a * g) / a0, (-2.0 * cb) / a0, (1.0 - a * g) / a0,
                           (-2.0 * cb) / a0, (1.0 - a / g) / a0, c, s, c2, s2, mag);
        }

        // 3. HF Roll-off low-pass (Q = 0.68, active only when effRollHz < 19.8 kHz and < 0.45 * sr)
        const double reqRoll = std::clamp (std::isfinite (hfRollHz) ? static_cast<double> (hfRollHz) : 15000.0, 6000.0, 20000.0);
        const double effRoll = std::min (reqRoll, speedTrebleCapHz (sp));
        if (effRoll < 19800.0 && effRoll < nyqSafe)
        {
            const double wl = kTwoPiD * effRoll / sr;
            const double cl = std::cos (wl);
            const double a  = std::sin (wl) / (2.0 * 0.68);
            const double k  = (1.0 - cl) * 0.5;
            const double a0 = 1.0 + a;
            drawBiquadMag (k / a0, (2.0 * k) / a0, k / a0, (-2.0 * cl) / a0, (1.0 - a) / a0, c, s, c2, s2, mag);
        }

        return mag > 1.0e-6 ? 20.0 * std::log10 (mag) : -120.0;
    }

    float MrTapeView::vuLinearToAngleDeg (float vuLinear) noexcept
    {
        const float safe = (std::isfinite (vuLinear) && vuLinear > 0.0f) ? vuLinear : 0.0f;
        const float norm = std::clamp (safe / std::sqrt (2.0f), 0.0f, 1.0f);
        return -53.0f + 106.0f * norm;
    }

    float MrTapeView::vuDbToAngleDeg (float vuDb) noexcept
    {
        if (! std::isfinite (vuDb) || vuDb <= -60.0f)
            return -53.0f;
        return vuLinearToAngleDeg (std::pow (10.0f, vuDb / 20.0f));
    }

    float MrTapeView::peakLinearToBarNorm (float peakLinear) noexcept
    {
        if (! std::isfinite (peakLinear) || peakLinear <= 1.0e-6f)
            return 0.0f;
        const float db = 20.0f * std::log10 (peakLinear);
        return std::clamp ((db + 54.0f) / 66.0f, 0.0f, 1.0f);
    }

    float MrTapeView::outputDbToFaderY (float outputDb) noexcept
    {
        const float clamped = std::clamp (std::isfinite (outputDb) ? outputDb : 0.0f, -18.0f, 12.0f);
        return 154.0f + (12.0f - clamped) * 232.0f / 30.0f;
    }

    juce::String MrTapeView::formatParamValue (int paramIndex, float value)
    {
        const float v = sanitizeParam (paramIndex, value);
        switch (paramIndex)
        {
            case mt::speedIndex:
            {
                const int sp = std::clamp (juce::roundToInt (v), 0, 2);
                return sp == 0 ? "7.5 IPS" : (sp == 1 ? "15 IPS" : "30 IPS");
            }
            case mt::driveIndex:
            case mt::bumpIndex:
            case mt::outputIndex:
            {
                const double rounded = std::fabs (v) < 0.05f ? 0.0 : static_cast<double> (v);
                if (rounded < -0.05)
                    return utf8Minus() + juce::String (std::fabs (rounded), 1) + " dB";
                return (rounded > 0.05 ? "+" : "") + juce::String (rounded, 1) + " dB";
            }
            case mt::hfRollIndex:
            {
                const int hzInt = juce::roundToInt (v);
                const bool needsTwo = (hzInt % 100) != 0;
                return juce::String (static_cast<double> (hzInt) / 1000.0, needsTwo ? 2 : 1) + " kHz";
            }
            case mt::wowFlutterIndex:
            case mt::mixIndex:
                return juce::String (juce::roundToInt (v * 100.0f)) + "%";
            case mt::noiseOnIndex:
                return v >= 0.5f ? "On" : "Off";
            default:
                return juce::String (v, 2);
        }
    }

    juce::String MrTapeView::formatEffectiveCutoff (int speedIdx, float hfRollHz, double sampleRate)
    {
        if (! isHfRollStageActive (speedIdx, static_cast<double> (hfRollHz), sampleRate))
            return "Open";
        const double eff = effectiveHfRollHz (speedIdx, static_cast<double> (hfRollHz), sampleRate);
        const int hzInt = juce::roundToInt (eff);
        const bool needsTwo = (hzInt % 100) != 0;
        return juce::String (static_cast<double> (hzInt) / 1000.0, needsTwo ? 2 : 1) + " kHz";
    }

    std::optional<float> MrTapeView::parseParamValue (int paramIndex, const juce::String& raw)
    {
        if (paramIndex < 0 || paramIndex >= 8)
            return std::nullopt;
        juce::String s = raw.trim();
        if (s.isEmpty())
            return std::nullopt;
        // Replace Unicode minus U+2212 with ASCII '-'
        s = s.replace (utf8Minus(), "-");
        const juce::String low = s.toLowerCase();

        if (paramIndex == mt::noiseOnIndex)
        {
            if (low == "on" || low == "1" || low == "true" || low == "yes") return 1.0f;
            if (low == "off" || low == "0" || low == "false" || low == "no") return 0.0f;
            return std::nullopt;
        }
        if (paramIndex == mt::speedIndex)
        {
            if (low.contains ("7.5") || low == "0") return 0.0f;
            if (low.contains ("15")  || low == "1") return 1.0f;
            if (low.contains ("30")  || low == "2") return 2.0f;
            return std::nullopt;
        }

        const bool hasKhz = low.contains ("khz") || (paramIndex == mt::hfRollIndex && low.endsWith ("k"));
        const bool hasPct = low.contains ("%");

        juce::String numStr;
        bool seenDigit = false;
        for (int i = 0; i < s.length(); ++i)
        {
            const auto ch = s[i];
            if ((ch >= '0' && ch <= '9') || ch == '.' || ((ch == '-' || ch == '+') && numStr.isEmpty()))
            {
                if (ch >= '0' && ch <= '9')
                    seenDigit = true;
                numStr += ch;
            }
            else if (seenDigit)
            {
                break;
            }
            else if (ch != ' ')
            {
                return std::nullopt;
            }
        }
        if (! seenDigit)
            return std::nullopt;

        const double val = numStr.getDoubleValue();
        if (! std::isfinite (val))
            return std::nullopt;

        if (paramIndex == mt::hfRollIndex)
        {
            const double hz = (hasKhz || val <= 25.0) ? val * 1000.0 : val;
            return sanitizeParam (paramIndex, static_cast<float> (hz));
        }
        if (paramIndex == mt::wowFlutterIndex || paramIndex == mt::mixIndex)
        {
            const double norm = (hasPct || val > 1.0) ? (val * 0.01) : val;
            return sanitizeParam (paramIndex, static_cast<float> (norm));
        }
        return sanitizeParam (paramIndex, static_cast<float> (val));
    }

    // =========================================================================
    // Native Child Controls
    // =========================================================================
    struct MrTapeView::RotaryDial final : public juce::Component,
                                          public juce::SettableTooltipClient
    {
        MrTapeView& owner;
        int paramIdx = 1;
        bool largeDrive = false;
        bool dragging = false;
        bool gestureOpen = false;
        float dragStartY = 0.0f;
        float dragOrigValue = 0.0f;
        double dragStartNorm = 0.0;
        bool hovered = false;

        RotaryDial (MrTapeView& o, int idx, bool isLarge)
            : owner (o), paramIdx (idx), largeDrive (isLarge)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            setTitle (kParamMeta[static_cast<size_t> (idx)].label);
            setTooltip (kParamMeta[static_cast<size_t> (idx)].tooltip);
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float cx = b.getCentreX();
            const float cy = b.getCentreY();
            const float s  = owner.currentScale();
            const bool compact = s < 0.70f;
            const float r = std::min (b.getWidth(), b.getHeight()) * 0.5f - 6.0f * s;
            if (r < 6.0f)
                return;

            const float val = owner.cachedParams[static_cast<size_t> (paramIdx)];
            const float pos = static_cast<float> (paramToNorm (paramIdx, static_cast<double> (val)));
            const float angleDeg = kDialStartDeg + kDialSweepDeg * pos;
            const int ticks = largeDrive ? 48 : 30;
            const int majorEvery = largeDrive ? 6 : 5;
            const auto activeCol = dialArcColour (paramIdx, owner.bypassed);
            const auto darkRim = deepHardwareBlack();
            const auto lightA = pureLightAnchor();

            // 1. Cast shadow
            {
                const float shR = r + 7.0f * s;
                const float shY = cy + 4.5f * s;
                juce::ColourGradient shGrad (hardwareShadow().withAlpha (0.85f), cx, shY,
                                             hardwareShadow().withAlpha (0.0f), cx + shR, shY, true);
                g.setGradientFill (shGrad);
                g.fillEllipse (cx - shR, shY - shR, shR * 2.0f, shR * 2.0f);
            }

            // 2. Dark recessed bezel ring
            {
                const float recR = r + 2.5f * s;
                g.setColour (darkRim);
                g.fillEllipse (cx - recR, cy - recR, recR * 2.0f, recR * 2.0f);
                g.setColour (hasKeyboardFocus (false) ? colour::accent
                                                      : lightA.withAlpha (hovered ? 0.42f : 0.27f));
                g.drawEllipse (cx - recR, cy - recR, recR * 2.0f, recR * 2.0f,
                               std::max (0.9f, (hasKeyboardFocus (false) ? 1.8f : 1.15f) * s));
            }

            // 3. Perimeter radial ticks
            for (int j = 0; j <= ticks; ++j)
            {
                const bool major = (j % majorEvery == 0);
                if (! major && compact)
                    continue;
                const float deg = kDialStartDeg + kDialSweepDeg * static_cast<float> (j) / static_cast<float> (ticks);
                const float rIn  = r - 2.0f * s;
                const float rOut = r + (major ? 3.2f : 1.0f) * s;
                g.setColour (major ? lightA.interpolatedWith (colour::warning, 0.08f)
                                   : colour::pianoWhite.withAlpha (0.55f));
                g.drawLine ({ polarPoint (cx, cy, rIn, deg), polarPoint (cx, cy, rOut, deg) },
                            std::max (0.7f, (major ? 1.4f : 0.8f) * s));
            }

            // 4. 278-deg track + active value arc
            const float arcR = r - 4.8f * s;
            strokeArcDeg (g, cx, cy, arcR, kDialStartDeg, kDialEndDeg,
                          colour::pianoBlack.interpolatedWith (colour::pianoWhite, 0.22f),
                          std::max (1.5f, 2.2f * s));
            strokeArcDeg (g, cx, cy, arcR, kDialStartDeg, angleDeg, activeCol, std::max (1.7f, 2.5f * s));

            // 5. Brushed aluminum skirt + material cap (copper / steel-blue / graphite)
            const float alumR = r - 7.8f * s;
            {
                juce::ColourGradient ag (colour::pianoWhite.interpolatedWith (colour::pianoBlack, 0.26f), cx, cy - alumR,
                                         colour::pianoWhite.interpolatedWith (colour::pianoBlack, 0.46f), cx, cy + alumR, false);
                ag.addColour (0.28, pureLightAnchor().interpolatedWith (colour::warning, 0.05f));
                ag.addColour (0.55, colour::pianoWhite.interpolatedWith (colour::pianoBlack, 0.36f));
                g.setGradientFill (ag);
                g.fillEllipse (cx - alumR, cy - alumR, alumR * 2.0f, alumR * 2.0f);
                g.setColour (hardwareShadow());
                g.drawEllipse (cx - alumR, cy - alumR, alumR * 2.0f, alumR * 2.0f, std::max (0.9f, 1.35f * s));
            }

            const float capR = std::max (3.0f, r - 9.8f * s);
            {
                const juce::Colour hi  = paramIdx == mt::driveIndex ? copperCapHi()
                                       : (paramIdx == mt::wowFlutterIndex ? graphiteCapHi() : steelBlueCapHi());
                const juce::Colour mid = paramIdx == mt::driveIndex ? copperCapMid()
                                       : (paramIdx == mt::wowFlutterIndex ? graphiteCapMid() : steelBlueCapMid());
                const juce::Colour lo  = paramIdx == mt::driveIndex ? copperCapDark()
                                       : (paramIdx == mt::wowFlutterIndex ? graphiteCapDark() : steelBlueCapDark());
                juce::ColourGradient cg (hi, cx - capR * 0.08f, cy - capR * 0.42f,
                                         lo, cx + capR * 0.95f, cy + capR * 0.95f, true);
                cg.addColour (0.52, mid);
                g.setGradientFill (cg);
                g.fillEllipse (cx - capR, cy - capR, capR * 2.0f, capR * 2.0f);
                g.setColour (darkRim);
                g.drawEllipse (cx - capR, cy - capR, capR * 2.0f, capR * 2.0f, std::max (0.8f, 1.2f * s));

                // Subtle spun lathe rings
                g.setColour (lightA.withAlpha (0.06f));
                for (int ring = 0; ring < 4; ++ring)
                {
                    const float rr = capR - (2.0f + static_cast<float> (ring) * 1.6f) * s;
                    if (rr > 2.5f)
                        g.drawEllipse (cx - rr, cy - rr, rr * 2.0f, rr * 2.0f, 0.7f);
                }
            }

            // 6. High-contrast radial pointer with dark under-stroke
            const auto p0 = polarPoint (cx, cy, r * 0.30f, angleDeg);
            const auto p1 = polarPoint (cx, cy, std::max (r * 0.35f, capR - 0.5f * s), angleDeg);
            g.setColour (darkRim);
            g.drawLine ({ p0, p1 }, std::max (2.2f, 4.0f * s));
            g.setColour (owner.bypassed ? colour::pianoWhite.withAlpha (0.65f)
                                        : pureLightAnchor().interpolatedWith (colour::warning, 0.14f));
            g.drawLine ({ p0, p1 }, std::max (1.4f, 2.7f * s));
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override  { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override   { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showContextMenu (e.getScreenPosition());
                return;
            }
            if (! e.mods.isLeftButtonDown())
                return;
            grabKeyboardFocus();
            dragging = true;
            gestureOpen = false;
            dragStartY = e.position.y;
            dragOrigValue = owner.cachedParams[static_cast<size_t> (paramIdx)];
            dragStartNorm = paramToNorm (paramIdx, static_cast<double> (dragOrigValue));
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float deltaY = dragStartY - e.position.y;
            if (! gestureOpen && std::fabs (deltaY) < 2.0f)
                return;
            if (! gestureOpen)
            {
                gestureOpen = true;
                owner.beginParamGesture (paramIdx);
            }
            const float s = std::max (0.5f, owner.currentScale());
            const double sens = (e.mods.isShiftDown() ? 8.0 : 1.0) * 162.0 * static_cast<double> (s);
            const double nextNorm = std::clamp (dragStartNorm + static_cast<double> (deltaY) / sens, 0.0, 1.0);
            owner.updateParamGesture (paramIdx, static_cast<float> (normToParam (paramIdx, nextNorm)));
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging && gestureOpen)
                owner.endParamGesture (paramIdx, false, dragOrigValue);
            dragging = false;
            gestureOpen = false;
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown())
                return;
            owner.setParamImmediate (paramIdx, static_cast<float> (kParamMeta[static_cast<size_t> (paramIdx)].defVal), true);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::fabs (wheel.deltaY) < 1.0e-5f)
                return;
            const auto& m = kParamMeta[static_cast<size_t> (paramIdx)];
            const double step = m.coarseStep / (e.mods.isShiftDown() ? 10.0 : 1.0);
            const double cur = static_cast<double> (owner.cachedParams[static_cast<size_t> (paramIdx)]);
            const double next = std::clamp (cur + (wheel.deltaY > 0.0f ? step : -step), m.minVal, m.maxVal);
            owner.setParamImmediate (paramIdx, static_cast<float> (next), true);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (dragging && key.isKeyCode (juce::KeyPress::escapeKey))
            {
                if (gestureOpen)
                    owner.endParamGesture (paramIdx, true, dragOrigValue);
                dragging = false;
                gestureOpen = false;
                return true;
            }
            if (key.isKeyCode (juce::KeyPress::returnKey) || key.isKeyCode (juce::KeyPress::spaceKey))
            {
                owner.openInlineValueEditor (paramIdx, getBounds());
                return true;
            }
            const auto& m = kParamMeta[static_cast<size_t> (paramIdx)];
            const bool fine = key.getModifiers().isShiftDown();
            const double step = m.coarseStep / (fine ? 10.0 : 1.0);
            const double cur = static_cast<double> (owner.cachedParams[static_cast<size_t> (paramIdx)]);
            double next = cur;
            bool handled = true;
            if (key.isKeyCode (juce::KeyPress::upKey) || key.isKeyCode (juce::KeyPress::rightKey))
                next = cur + step;
            else if (key.isKeyCode (juce::KeyPress::downKey) || key.isKeyCode (juce::KeyPress::leftKey))
                next = cur - step;
            else if (key.isKeyCode (juce::KeyPress::pageUpKey))
                next = cur + 10.0 * step;
            else if (key.isKeyCode (juce::KeyPress::pageDownKey))
                next = cur - 10.0 * step;
            else if (key.isKeyCode (juce::KeyPress::homeKey))
                next = m.minVal;
            else if (key.isKeyCode (juce::KeyPress::endKey))
                next = m.maxVal;
            else
                handled = false;

            if (! handled)
                return false;
            owner.setParamImmediate (paramIdx, static_cast<float> (std::clamp (next, m.minVal, m.maxVal)), true);
            return true;
        }
    };

    struct MrTapeView::ValuePill final : public juce::Button
    {
        MrTapeView& owner;
        int paramIdx = 1;
        bool bareInline = false; // Mix readout sits directly on plate without dark capsule

        ValuePill (MrTapeView& o, int idx, bool bare = false)
            : juce::Button (juce::String ("Edit ") + kParamMeta[static_cast<size_t> (idx)].label),
              owner (o), paramIdx (idx), bareInline (bare)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::IBeamCursor);
            setTooltip ("Click or press Enter to type an exact value");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const float s = owner.currentScale();
            const bool compact = s < 0.70f;
            const auto r = getLocalBounds().toFloat();
            const juce::String valStr = MrTapeView::formatParamValue (paramIdx, owner.cachedParams[static_cast<size_t> (paramIdx)]);

            if (bareInline)
            {
                const auto pal = makePlatePalette (owner.isEffectiveOxideRed(), owner.bypassed);
                if (highlighted || hasKeyboardFocus (false))
                {
                    g.setColour (pal.wellFill.withAlpha (0.28f));
                    g.fillRoundedRectangle (r.reduced (0.5f), std::clamp (4.0f * s, 2.0f, 6.0f));
                }
                if (hasKeyboardFocus (false))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (r.reduced (0.8f), std::clamp (4.0f * s, 2.0f, 6.0f), 1.3f);
                }
                g.setColour (pal.fg);
                g.setFont (monoFont (std::clamp ((compact ? 14.5f : 13.8f) * s, 8.5f, 24.0f)));
                g.drawFittedText (valStr, getLocalBounds().reduced (2, 0), juce::Justification::centredRight, 1, 0.75f);
                return;
            }

            const float rad = std::clamp (5.0f * s, 2.5f, 8.0f);
            const auto bg = down ? deepHardwareBlack().brighter (0.08f)
                                 : (highlighted ? deepHardwareBlack().brighter (0.04f) : deepHardwareBlack());
            g.setColour (bg);
            g.fillRoundedRectangle (r.reduced (0.5f), rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent
                                                  : pureLightAnchor().withAlpha (highlighted ? 0.38f : 0.22f));
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.5f : 1.0f);

            g.setColour (readoutTextColour (owner.bypassed));
            g.setFont (monoFont (std::clamp ((compact ? 14.5f : 13.6f) * s, 8.5f, 24.0f)));
            g.drawFittedText (valStr, getLocalBounds().reduced (3, 1), juce::Justification::centred, 1, 0.72f);
        }

        void clicked() override
        {
            owner.openInlineValueEditor (paramIdx, getBounds());
        }
    };

    struct MrTapeView::SegmentedControl final : public juce::Component,
                                                public juce::SettableTooltipClient
    {
        MrTapeView& owner;
        std::vector<juce::String> labels;
        int selected = 0;
        std::function<void (int)> onSelect;

        SegmentedControl (MrTapeView& o, std::vector<juce::String> opts, const juce::String& titleStr, const juce::String& tipStr)
            : owner (o), labels (std::move (opts))
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (titleStr);
            setTooltip (tipStr);
        }

        void setSelected (int idx)
        {
            const int clamped = std::clamp (idx, 0, std::max (0, static_cast<int> (labels.size()) - 1));
            if (selected != clamped)
            {
                selected = clamped;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const bool compact = s < 0.70f;
            const auto b = getLocalBounds().toFloat();
            const auto pal = makePlatePalette (owner.isEffectiveOxideRed(), owner.bypassed);
            const float rad = std::clamp (6.0f * s, 3.0f, 9.0f);
            const float innerRad = std::clamp (4.0f * s, 2.0f, 6.5f);

            g.setColour (pal.wellFill);
            g.fillRoundedRectangle (b.reduced (0.5f), rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : pal.wellBorder);
            g.drawRoundedRectangle (b.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.5f : 1.0f);

            const int count = static_cast<int> (labels.size());
            if (count <= 0)
                return;
            const auto inner = b.reduced (std::max (1.5f, 2.5f * s));
            const float segW = inner.getWidth() / static_cast<float> (count);

            const auto selRect = juce::Rectangle<float> (inner.getX() + segW * static_cast<float> (selected),
                                                         inner.getY(), segW, inner.getHeight());
            g.setColour (pal.trim);
            g.fillRoundedRectangle (selRect, innerRad);

            const float fs = std::clamp ((compact ? 13.5f : (count == 2 && b.getHeight() < 26.0f * s ? 12.2f : 13.0f)) * s, 8.0f, 22.0f);
            g.setFont (font (fs, Weight::semibold));
            for (int i = 0; i < count; ++i)
            {
                const auto cell = juce::Rectangle<float> (inner.getX() + segW * static_cast<float> (i),
                                                          inner.getY(), segW, inner.getHeight());
                g.setColour (i == selected ? pal.onTrim : pal.offPillText);
                g.drawFittedText (labels[static_cast<size_t> (i)], cell.toNearestInt().reduced (2, 0),
                                  juce::Justification::centred, 1, 0.72f);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override   { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showContextMenu (e.getScreenPosition());
                return;
            }
            if (! e.mods.isLeftButtonDown() || labels.empty())
                return;
            grabKeyboardFocus();
            const int count = static_cast<int> (labels.size());
            const int idx = std::clamp (static_cast<int> (e.position.x / static_cast<float> (std::max (1, getWidth())) * static_cast<float> (count)),
                                        0, count - 1);
            if (idx != selected && onSelect)
                onSelect (idx);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            const int count = static_cast<int> (labels.size());
            if (count <= 0)
                return false;
            int next = selected;
            if (key.isKeyCode (juce::KeyPress::leftKey) || key.isKeyCode (juce::KeyPress::downKey))
                next = (selected + count - 1) % count;
            else if (key.isKeyCode (juce::KeyPress::rightKey) || key.isKeyCode (juce::KeyPress::upKey)
                     || key.isKeyCode (juce::KeyPress::spaceKey) || key.isKeyCode (juce::KeyPress::returnKey))
                next = (selected + 1) % count;
            else if (key.isKeyCode (juce::KeyPress::homeKey))
                next = 0;
            else if (key.isKeyCode (juce::KeyPress::endKey))
                next = count - 1;
            else
                return false;

            if (next != selected && onSelect)
                onSelect (next);
            return true;
        }
    };

    struct MrTapeView::MixSlider final : public juce::Component,
                                         public juce::SettableTooltipClient
    {
        MrTapeView& owner;
        bool dragging = false;
        float dragOrigValue = 1.0f;
        double dragStartNorm = 1.0;
        float dragStartX = 0.0f;

        explicit MixSlider (MrTapeView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            setTitle ("Mix");
            setTooltip (kParamMeta[mt::mixIndex].tooltip);
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.currentScale();
            const auto b = getLocalBounds().toFloat();
            const auto pal = makePlatePalette (owner.isEffectiveOxideRed(), owner.bypassed);

            const float padX = 7.0f * s;
            const float trackX = padX;
            const float trackW = std::max (10.0f, b.getWidth() - 2.0f * padX);
            const float trackH = std::max (4.5f, 7.0f * s);
            const float trackY = b.getCentreY() - trackH * 0.5f;
            const float val = std::clamp (owner.cachedParams[mt::mixIndex], 0.0f, 1.0f);

            // Recessed slot
            g.setColour (pal.wellFill);
            g.fillRoundedRectangle (trackX, trackY, trackW, trackH, trackH * 0.5f);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : pal.wellBorder);
            g.drawRoundedRectangle (trackX, trackY, trackW, trackH, trackH * 0.5f, hasKeyboardFocus (false) ? 1.4f : 0.9f);

            // Active fill
            const float fillW = std::max (0.0f, (trackW - 2.0f) * val);
            if (fillW > 0.5f)
            {
                g.setColour (pal.trim);
                g.fillRoundedRectangle (trackX + 1.0f, trackY + 1.0f, fillW, std::max (2.0f, trackH - 2.0f), (trackH - 2.0f) * 0.5f);
            }

            // Mechanical cream thumb
            const float mx = trackX + 1.0f + (trackW - 2.0f) * val;
            const float thumbW = std::max (8.0f, 12.0f * s);
            const float thumbH = std::max (13.0f, 19.0f * s);
            const auto thumb = juce::Rectangle<float> (mx - thumbW * 0.5f, b.getCentreY() - thumbH * 0.5f, thumbW, thumbH);
            drawPlasticCapRect (g, thumb, std::clamp (3.0f * s, 1.8f, 5.0f));
            g.setColour (deepHardwareBlack());
            g.drawRoundedRectangle (thumb, std::clamp (3.0f * s, 1.8f, 5.0f), std::max (0.9f, 1.0f * s));
            g.setColour (vuInkBrown());
            g.drawLine (mx, thumb.getY() + 3.0f * s, mx, thumb.getBottom() - 3.0f * s, std::max (1.0f, 1.5f * s));
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override   { repaint(); }

        [[nodiscard]] double normAtX (float x) const noexcept
        {
            const float padX = 7.0f * owner.currentScale();
            const float trackW = std::max (10.0f, static_cast<float> (getWidth()) - 2.0f * padX);
            return std::clamp (static_cast<double> ((x - padX) / trackW), 0.0, 1.0);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showContextMenu (e.getScreenPosition());
                return;
            }
            if (! e.mods.isLeftButtonDown())
                return;
            grabKeyboardFocus();
            dragging = true;
            dragOrigValue = owner.cachedParams[mt::mixIndex];
            dragStartNorm = static_cast<double> (dragOrigValue);
            dragStartX = e.position.x;
            owner.beginParamGesture (mt::mixIndex);
            if (! e.mods.isShiftDown())
                owner.updateParamGesture (mt::mixIndex, static_cast<float> (normAtX (e.position.x)));
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            double next = normAtX (e.position.x);
            if (e.mods.isShiftDown())
            {
                const double deltaNorm = normAtX (e.position.x) - normAtX (dragStartX);
                next = std::clamp (dragStartNorm + deltaNorm / 8.0, 0.0, 1.0);
            }
            owner.updateParamGesture (mt::mixIndex, static_cast<float> (next));
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging)
                owner.endParamGesture (mt::mixIndex, false, dragOrigValue);
            dragging = false;
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (e.mods.isLeftButtonDown())
                owner.setParamImmediate (mt::mixIndex, 1.0f, true);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (std::fabs (w.deltaY) < 1.0e-5f)
                return;
            const float step = e.mods.isShiftDown() ? 0.005f : 0.02f;
            const float next = std::clamp (owner.cachedParams[mt::mixIndex] + (w.deltaY > 0.0f ? step : -step), 0.0f, 1.0f);
            owner.setParamImmediate (mt::mixIndex, next, true);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (dragging && key.isKeyCode (juce::KeyPress::escapeKey))
            {
                owner.endParamGesture (mt::mixIndex, true, dragOrigValue);
                dragging = false;
                return true;
            }
            if (key.isKeyCode (juce::KeyPress::returnKey) || key.isKeyCode (juce::KeyPress::spaceKey))
            {
                owner.openInlineValueEditor (mt::mixIndex, getBounds());
                return true;
            }
            const float step = key.getModifiers().isShiftDown() ? 0.005f : 0.02f;
            const float cur = owner.cachedParams[mt::mixIndex];
            float next = cur;
            bool handled = true;
            if (key.isKeyCode (juce::KeyPress::rightKey) || key.isKeyCode (juce::KeyPress::upKey))
                next = cur + step;
            else if (key.isKeyCode (juce::KeyPress::leftKey) || key.isKeyCode (juce::KeyPress::downKey))
                next = cur - step;
            else if (key.isKeyCode (juce::KeyPress::pageUpKey))
                next = cur + 0.10f;
            else if (key.isKeyCode (juce::KeyPress::pageDownKey))
                next = cur - 0.10f;
            else if (key.isKeyCode (juce::KeyPress::homeKey))
                next = 0.0f;
            else if (key.isKeyCode (juce::KeyPress::endKey))
                next = 1.0f;
            else
                handled = false;

            if (! handled)
                return false;
            owner.setParamImmediate (mt::mixIndex, std::clamp (next, 0.0f, 1.0f), true);
            return true;
        }
    };

    struct MrTapeView::OutputFader final : public juce::Component,
                                           public juce::SettableTooltipClient
    {
        MrTapeView& owner;
        bool dragging = false;
        float dragOrigValue = 0.0f;
        double dragStartNorm = 0.6;
        float dragStartY = 0.0f;

        explicit OutputFader (MrTapeView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            setTitle ("Output");
            setTooltip (kParamMeta[mt::outputIndex].tooltip);
        }

        // Local bounds span logical x=792..838, y=135..405 so cap (34x36) never clips at top/bottom!
        [[nodiscard]] float trackTopY() const noexcept    { return (154.0f - 135.0f) * owner.computeLayout (owner.getLocalBounds()).sy; }
        [[nodiscard]] float trackBottomY() const noexcept { return (386.0f - 135.0f) * owner.computeLayout (owner.getLocalBounds()).sy; }

        void paint (juce::Graphics& g) override
        {
            const auto lt = owner.computeLayout (owner.getLocalBounds());
            const float s = lt.s;
            const float cx = (816.0f - 792.0f) * lt.sx;
            const float topY = trackTopY();
            const float botY = trackBottomY();
            const float slotH = std::max (16.0f, botY - topY);

            // Recessed slot well
            const float outerW = std::max (6.0f, 10.0f * lt.sx);
            const auto outerSlot = juce::Rectangle<float> (cx - outerW * 0.5f, topY, outerW, slotH);
            g.setColour (deepHardwareBlack());
            g.fillRoundedRectangle (outerSlot, outerW * 0.5f);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : pureLightAnchor().withAlpha (0.30f));
            g.drawRoundedRectangle (outerSlot, outerW * 0.5f, hasKeyboardFocus (false) ? 1.5f : 0.9f);

            const float innerW = std::max (2.5f, 4.0f * lt.sx);
            g.setColour (hardwareShadow());
            g.fillRoundedRectangle (cx - innerW * 0.5f, topY + 2.0f * lt.sy, innerW, std::max (4.0f, slotH - 4.0f * lt.sy), innerW * 0.5f);

            // Tactile mechanical cream slide cap (34x36 logical)
            const float outDb = owner.cachedParams[mt::outputIndex];
            const float fy = (MrTapeView::outputDbToFaderY (outDb) - 135.0f) * lt.sy;
            const float capW = 34.0f * lt.sx;
            const float capH = 36.0f * lt.sy;
            const float rad  = std::clamp (3.0f * s, 1.8f, 5.0f);

            // Cast shadow
            g.setColour (hardwareShadow().withAlpha (0.48f));
            g.fillRoundedRectangle (cx - capW * 0.5f + 1.0f * lt.sx, fy - capH * 0.5f + 3.0f * lt.sy, capW, capH + 1.0f * lt.sy, rad);

            // Cream cap body
            const auto cap = juce::Rectangle<float> (cx - capW * 0.5f, fy - capH * 0.5f, capW, capH);
            drawPlasticCapRect (g, cap, rad);
            g.setColour (vuInkBrown());
            g.drawRoundedRectangle (cap, rad, std::max (0.9f, 1.2f * s));

            // Tactile grip grooves
            g.setColour (vuInkBrown().withAlpha (0.28f));
            for (const float dy : { -12.0f, -8.0f, -4.0f, 4.0f, 8.0f, 12.0f })
                g.drawLine (cap.getX() + 4.0f * lt.sx, fy + dy * lt.sy,
                            cap.getRight() - 4.0f * lt.sx, fy + dy * lt.sy, std::max (0.6f, 0.8f * s));

            // Dark oxide centre pointer groove
            g.setColour (vuHotRed().darker (0.42f));
            g.drawLine (cap.getX(), fy, cap.getRight(), fy, std::max (1.4f, 2.1f * s));
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override   { repaint(); }

        [[nodiscard]] double normAtY (float y) const noexcept
        {
            const float topY = trackTopY();
            const float botY = trackBottomY();
            const float span = std::max (10.0f, botY - topY);
            return std::clamp (static_cast<double> ((botY - y) / span), 0.0, 1.0);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showContextMenu (e.getScreenPosition());
                return;
            }
            if (! e.mods.isLeftButtonDown())
                return;
            grabKeyboardFocus();
            dragging = true;
            dragOrigValue = owner.cachedParams[mt::outputIndex];
            dragStartNorm = paramToNorm (mt::outputIndex, static_cast<double> (dragOrigValue));
            dragStartY = e.position.y;
            owner.beginParamGesture (mt::outputIndex);
            if (! e.mods.isShiftDown())
                owner.updateParamGesture (mt::outputIndex, static_cast<float> (normToParam (mt::outputIndex, normAtY (e.position.y))));
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            double next = normAtY (e.position.y);
            if (e.mods.isShiftDown())
            {
                const double deltaNorm = normAtY (e.position.y) - normAtY (dragStartY);
                next = std::clamp (dragStartNorm + deltaNorm / 8.0, 0.0, 1.0);
            }
            owner.updateParamGesture (mt::outputIndex, static_cast<float> (normToParam (mt::outputIndex, next)));
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging)
                owner.endParamGesture (mt::outputIndex, false, dragOrigValue);
            dragging = false;
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (e.mods.isLeftButtonDown())
                owner.setParamImmediate (mt::outputIndex, 0.0f, true);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (std::fabs (w.deltaY) < 1.0e-5f)
                return;
            const float step = e.mods.isShiftDown() ? 0.1f : 0.5f;
            const float next = std::clamp (owner.cachedParams[mt::outputIndex] + (w.deltaY > 0.0f ? step : -step), -18.0f, 12.0f);
            owner.setParamImmediate (mt::outputIndex, next, true);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (dragging && key.isKeyCode (juce::KeyPress::escapeKey))
            {
                owner.endParamGesture (mt::outputIndex, true, dragOrigValue);
                dragging = false;
                return true;
            }
            if (key.isKeyCode (juce::KeyPress::returnKey) || key.isKeyCode (juce::KeyPress::spaceKey))
            {
                owner.openInlineValueEditor (mt::outputIndex, owner.outputReadout != nullptr ? owner.outputReadout->getBounds() : getBounds());
                return true;
            }
            const float step = key.getModifiers().isShiftDown() ? 0.1f : 0.5f;
            const float cur = owner.cachedParams[mt::outputIndex];
            float next = cur;
            bool handled = true;
            if (key.isKeyCode (juce::KeyPress::upKey) || key.isKeyCode (juce::KeyPress::rightKey))
                next = cur + step;
            else if (key.isKeyCode (juce::KeyPress::downKey) || key.isKeyCode (juce::KeyPress::leftKey))
                next = cur - step;
            else if (key.isKeyCode (juce::KeyPress::pageUpKey))
                next = cur + 3.0f;
            else if (key.isKeyCode (juce::KeyPress::pageDownKey))
                next = cur - 3.0f;
            else if (key.isKeyCode (juce::KeyPress::homeKey))
                next = -18.0f;
            else if (key.isKeyCode (juce::KeyPress::endKey))
                next = 12.0f;
            else
                handled = false;

            if (! handled)
                return false;
            owner.setParamImmediate (mt::outputIndex, std::clamp (next, -18.0f, 12.0f), true);
            return true;
        }
    };

    struct MrTapeView::FooterPillButton final : public juce::Button
    {
        MrTapeView& owner;
        bool isFinishToggle = false;

        FooterPillButton (MrTapeView& o, const juce::String& nameStr, bool finishToggle)
            : juce::Button (nameStr), owner (o), isFinishToggle (finishToggle)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const float s = owner.currentScale();
            const bool compact = s < 0.70f;
            const auto r = getLocalBounds().toFloat();
            const float rad = std::clamp (6.0f * s, 3.0f, 8.0f);

            // Always paint an opaque themed fill so footer metadata never bleeds through at compact zoom
            const bool activeState = isFinishToggle ? owner.isEffectiveOxideRed() : owner.isHelpOverlayOpen();
            const auto bg = down ? colour::controlDown
                                 : (highlighted ? colour::controlHover : colour::raised);
            g.setColour (bg);
            g.fillRoundedRectangle (r.reduced (0.5f), rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : (activeState ? colour::accent.withAlpha (0.65f) : colour::line));
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.5f : 1.0f);

            const float iconSz = std::clamp (14.0f * s, 9.5f, 20.0f);
            if (isFinishToggle)
            {
                const float dotR = std::clamp (4.5f * s, 3.0f, 7.0f);
                const float dotCx = compact ? r.getCentreX() : (r.getX() + 10.0f * s);
                const auto swatch = owner.isEffectiveOxideRed()
                    ? colour::danger.withHue (0.988f).withSaturation (0.70f).withBrightness (0.64f)
                    : colour::accent;
                g.setColour (swatch);
                g.fillEllipse (dotCx - dotR, r.getCentreY() - dotR, dotR * 2.0f, dotR * 2.0f);
                g.setColour (colour::lineStrong);
                g.drawEllipse (dotCx - dotR, r.getCentreY() - dotR, dotR * 2.0f, dotR * 2.0f, 0.8f);

                if (! compact)
                {
                    const juce::String txt = owner.isEffectiveOxideRed() ? "Oxide Red" : "Follow Look";
                    g.setColour (colour::text);
                    g.setFont (font (std::clamp (11.5f * s, 8.5f, 16.0f), Weight::semibold));
                    g.drawFittedText (txt,
                                      juce::Rectangle<int> (juce::roundToInt (dotCx + dotR + 4.0f * s),
                                                            getLocalBounds().getY(),
                                                            std::max (12, getWidth() - juce::roundToInt (dotCx + dotR + 8.0f * s)),
                                                            getHeight()),
                                      juce::Justification::centredLeft, 1, 0.72f);
                }
                return;
            }

            // Help button (crisp info-circle outline matching Tabler info-circle 1.8 stroke)
            auto drawInfoCircle = [] (juce::Graphics& gg, juce::Rectangle<float> box, juce::Colour col, float sw)
            {
                const float r = std::min (box.getWidth(), box.getHeight()) * 0.42f;
                const float cx = box.getCentreX();
                const float cy = box.getCentreY();
                gg.setColour (col);
                gg.drawEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f, sw);
                gg.fillEllipse (cx - sw * 0.55f, cy - r * 0.48f, sw * 1.1f, sw * 1.1f);
                gg.drawLine (cx, cy - r * 0.08f, cx, cy + r * 0.46f, sw);
            };
            const auto iconCol = activeState ? colour::accent : colour::textDim;
            if (compact)
            {
                drawInfoCircle (g, r.withSizeKeepingCentre (iconSz, iconSz), iconCol, std::max (1.2f, 1.5f * s));
            }
            else
            {
                const auto iconRect = juce::Rectangle<float> (r.getX() + 7.0f * s, r.getCentreY() - iconSz * 0.5f, iconSz, iconSz);
                drawInfoCircle (g, iconRect, iconCol, std::max (1.2f, 1.5f * s));
                g.setColour (colour::text);
                g.setFont (font (std::clamp (12.0f * s, 8.5f, 16.0f), Weight::semibold));
                g.drawFittedText ("Help",
                                  juce::Rectangle<int> (juce::roundToInt (iconRect.getRight() + 4.0f * s),
                                                        getLocalBounds().getY(),
                                                        std::max (12, getWidth() - juce::roundToInt (iconRect.getRight() + 8.0f * s)),
                                                        getHeight()),
                                  juce::Justification::centredLeft, 1, 0.78f);
            }
        }
    };

    struct MrTapeView::HelpOverlay final : public juce::Component
    {
        MrTapeView& owner;
        juce::TextButton closeBtn { "Close" };
        juce::Viewport viewport;

        struct Content final : public juce::Component
        {
            void paint (juce::Graphics& g) override
            {
                const auto* guide = guides::find ("mr-tape");
                if (guide == nullptr)
                    return;
                auto area = getLocalBounds().reduced (12, 8);
                g.setColour (colour::textDim);
                g.setFont (font (12.5f, Weight::regular));
                g.drawFittedText (juce::String::fromUTF8 (guide->summary.c_str()),
                                  area.removeFromTop (40), juce::Justification::topLeft, 3);
                area.removeFromTop (6);

                for (size_t i = 0; i < guide->steps.size(); ++i)
                {
                    const auto& step = guide->steps[i];
                    auto card = area.removeFromTop (84);
                    g.setColour (colour::raised);
                    g.fillRoundedRectangle (card.toFloat(), 6.0f);
                    g.setColour (colour::line);
                    g.drawRoundedRectangle (card.toFloat().reduced (0.5f), 6.0f, 1.0f);

                    auto inner = card.reduced (10, 6);
                    g.setColour (colour::accent);
                    g.setFont (font (12.5f, Weight::semibold));
                    g.drawFittedText (juce::String (static_cast<int> (i + 1)) + ". " + juce::String::fromUTF8 (step.title.c_str()),
                                      inner.removeFromTop (18), juce::Justification::centredLeft, 1);
                    g.setColour (colour::text);
                    g.setFont (font (11.5f, Weight::regular));
                    g.drawFittedText (juce::String::fromUTF8 (step.body.c_str()),
                                      inner, juce::Justification::topLeft, 4);
                    area.removeFromTop (6);
                }
            }
        };

        Content content;

        explicit HelpOverlay (MrTapeView& o) : owner (o)
        {
            setOpaque (true);
            setWantsKeyboardFocus (true);
            closeBtn.onClick = [this] { owner.setHelpOverlayOpen (false); };
            addAndMakeVisible (closeBtn);
            viewport.setViewedComponent (&content, false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, 10.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.2f);

            const auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            g.setColour (colour::text);
            g.setFont (font (15.0f, Weight::semibold));
            g.drawText ("Mr Tape - Control Guide", hdr.withTrimmedRight (76), juce::Justification::centredLeft, true);
            g.setColour (colour::hairline);
            g.drawLine (12.0f, 44.0f, static_cast<float> (getWidth()) - 12.0f, 44.0f, 1.0f);
        }

        void resized() override
        {
            closeBtn.setBounds (getWidth() - 78, 10, 64, 26);
            auto body = getLocalBounds().reduced (6, 6);
            body.removeFromTop (42);
            viewport.setBounds (body);
            content.setSize (std::max (200, body.getWidth() - 14), 600);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key.isKeyCode (juce::KeyPress::escapeKey))
            {
                owner.setHelpOverlayOpen (false);
                return true;
            }
            return false;
        }
    };

    // =========================================================================
    // Constructor / Destructor
    // =========================================================================
    MrTapeView::MrTapeView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        oxideRedFinish = loadOxideRedFinish();

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrTape, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float sc) { MrTapeView::saveDefaultScale (sc); };
        chrome->onResetDefaultScale = [this]
        {
            MrTapeView::resetDefaultScale();
            if (onScaleRequested)
                onScaleRequested (MrTapeView::defaultScale);
        };
        chrome->attachToHost();

        driveDial  = std::make_unique<RotaryDial> (*this, mt::driveIndex, true);
        bumpDial   = std::make_unique<RotaryDial> (*this, mt::bumpIndex, false);
        hfRollDial = std::make_unique<RotaryDial> (*this, mt::hfRollIndex, false);
        wowDial    = std::make_unique<RotaryDial> (*this, mt::wowFlutterIndex, false);

        driveReadout  = std::make_unique<ValuePill> (*this, mt::driveIndex, false);
        bumpReadout   = std::make_unique<ValuePill> (*this, mt::bumpIndex, false);
        hfRollReadout = std::make_unique<ValuePill> (*this, mt::hfRollIndex, false);
        wowReadout    = std::make_unique<ValuePill> (*this, mt::wowFlutterIndex, false);
        mixReadout    = std::make_unique<ValuePill> (*this, mt::mixIndex, true);
        outputReadout = std::make_unique<ValuePill> (*this, mt::outputIndex, false);

        hissSwitch = std::make_unique<SegmentedControl> (
            *this, std::vector<juce::String> { "Off", "On" },
            "Tape Hiss", kParamMeta[mt::noiseOnIndex].tooltip);
        hissSwitch->onSelect = [this] (int idx) { setNoiseOn (idx != 0); };

        vuSourceSwitch = std::make_unique<SegmentedControl> (
            *this, std::vector<juce::String> { "In", "Out" },
            "VU Monitor Source",
            "Switch both VU meters between stereo input and post-output without changing audio routing. Output Peak bars always follow final output.");
        vuSourceSwitch->setSelected (vuMonitor);
        vuSourceSwitch->onSelect = [this] (int idx) { setVuMonitorSource (idx); };

        speedSwitch = std::make_unique<SegmentedControl> (
            *this, std::vector<juce::String> { "7.5 IPS", "15 IPS", "30 IPS" },
            "Tape Speed", kParamMeta[mt::speedIndex].tooltip);
        speedSwitch->onSelect = [this] (int idx) { selectSpeed (idx); };

        mixSlider   = std::make_unique<MixSlider> (*this);
        outputFader = std::make_unique<OutputFader> (*this);

        finishBtn = std::make_unique<FooterPillButton> (*this, "Faceplate finish", true);
        finishBtn->setTooltip ("Toggle local faceplate finish between Oxide Red reference and Follow Look (High Contrast always takes priority)");
        finishBtn->onClick = [this] { setOxideRedFinish (! oxideRedFinish, true); };

        helpBtn = std::make_unique<FooterPillButton> (*this, "Help", false);
        helpBtn->setTooltip ("Open Mr Tape control guide");
        helpBtn->onClick = [this] { setHelpOverlayOpen (! isHelpOverlayOpen()); };

        helpOverlay = std::make_unique<HelpOverlay> (*this);

        for (auto* c : std::initializer_list<juce::Component*> {
                 driveDial.get(), driveReadout.get(), hissSwitch.get(),
                 bumpDial.get(), bumpReadout.get(), hfRollDial.get(), hfRollReadout.get(),
                 vuSourceSwitch.get(), wowDial.get(), wowReadout.get(), speedSwitch.get(),
                 mixSlider.get(), mixReadout.get(), outputFader.get(), outputReadout.get(),
                 finishBtn.get(), helpBtn.get() })
        {
            addAndMakeVisible (*c);
        }
        addChildComponent (*helpOverlay);

        // Deterministic left-to-right keyboard focus order across all four sections
        driveDial->setExplicitFocusOrder (1);
        driveReadout->setExplicitFocusOrder (2);
        hissSwitch->setExplicitFocusOrder (3);
        bumpDial->setExplicitFocusOrder (4);
        bumpReadout->setExplicitFocusOrder (5);
        hfRollDial->setExplicitFocusOrder (6);
        hfRollReadout->setExplicitFocusOrder (7);
        vuSourceSwitch->setExplicitFocusOrder (8);
        wowDial->setExplicitFocusOrder (9);
        wowReadout->setExplicitFocusOrder (10);
        speedSwitch->setExplicitFocusOrder (11);
        mixSlider->setExplicitFocusOrder (12);
        mixReadout->setExplicitFocusOrder (13);
        outputFader->setExplicitFocusOrder (14);
        outputReadout->setExplicitFocusOrder (15);
        finishBtn->setExplicitFocusOrder (16);
        helpBtn->setExplicitFocusOrder (17);

        setSize (baseWidth, baseHeight);
        studio.addListener (this);
        refresh();
        updateTimerState();
    }

    MrTapeView::~MrTapeView()
    {
        stopTimer();
        closeInlineValueEditor (false);
        studio.removeListener (this);
    }

    // =========================================================================
    // Local Finish, VU Source, Metering & Public Introspection
    // =========================================================================
    bool MrTapeView::isEffectiveOxideRed() const noexcept
    {
        return oxideRedFinish && currentLook().id != "high-contrast";
    }

    void MrTapeView::setOxideRedFinish (bool oxideRed, bool persist)
    {
        if (oxideRedFinish != oxideRed)
        {
            oxideRedFinish = oxideRed;
            plateCacheDirty = true;
            if (finishBtn != nullptr)
                finishBtn->repaint();
            repaint();
        }
        if (persist)
            saveOxideRedFinish (oxideRed);
    }

    void MrTapeView::setVuMonitorSource (int source)
    {
        const int clamped = (source == 0) ? 0 : 1;
        if (vuMonitor != clamped)
        {
            vuMonitor = clamped;
            if (vuSourceSwitch != nullptr)
                vuSourceSwitch->setSelected (vuMonitor);
            invalidateDynamicRegions();
        }
    }

    void MrTapeView::pushInsertAudioBlocks (const float* inL,
                                            const float* inR,
                                            const float* outL,
                                            const float* outR,
                                            int numSamples,
                                            double sampleRate) noexcept
    {
        if (numSamples <= 0)
            return;
        const double sr = std::max (8000.0, std::isfinite (sampleRate) ? sampleRate : 48000.0);
        const int blockLen = std::max (1, static_cast<int> (std::lround (sr * 0.005))); // 5 ms VU integration blocks
        const double vuScale = (std::numbers::pi * 0.5) / std::pow (10.0, -18.0 / 20.0); // 0 VU = -18 dBFS peak sine
        constexpr double alpha = 0.077; // ~290 ms to 99% step response

        auto safeAbs = [] (const float* ptr, int i) noexcept -> double
        {
            if (ptr == nullptr)
                return 0.0;
            const float x = ptr[i];
            return std::isfinite (x) ? std::min (16.0, std::fabs (static_cast<double> (x))) : 0.0;
        };

        double blockPeakOutL = 0.0;
        double blockPeakOutR = 0.0;

        for (int i = 0; i < numSamples; ++i)
        {
            const double aInL  = safeAbs (inL, i);
            const double aInR  = safeAbs (inR, i);
            const double aOutL = safeAbs (outL, i);
            const double aOutR = safeAbs (outR, i);

            vuBlockAcc[0] += aInL;
            vuBlockAcc[1] += aInR;
            vuBlockAcc[2] += aOutL;
            vuBlockAcc[3] += aOutR;
            blockPeakOutL = std::max (blockPeakOutL, aOutL);
            blockPeakOutR = std::max (blockPeakOutR, aOutR);

            if (++vuBlockSamples >= blockLen)
            {
                const double inv = vuScale / static_cast<double> (vuBlockSamples);
                for (size_t c = 0; c < 4; ++c)
                {
                    vuEnvState[c] += (vuBlockAcc[c] * inv - vuEnvState[c]) * alpha;
                    vuBlockAcc[c] = 0.0;
                }
                vuBlockSamples = 0;
            }
        }

        meterTel.available = true;
        meterTel.inVuL    = static_cast<float> (vuEnvState[0]);
        meterTel.inVuR    = static_cast<float> (vuEnvState[1]);
        meterTel.outVuL   = static_cast<float> (vuEnvState[2]);
        meterTel.outVuR   = static_cast<float> (vuEnvState[3]);
        meterTel.outPeakL = static_cast<float> (blockPeakOutL);
        meterTel.outPeakR = static_cast<float> (blockPeakOutR);
        invalidateDynamicRegions();
    }

    void MrTapeView::setInsertMeterTelemetry (const InsertMeterTelemetry& telemetry)
    {
        meterTel = telemetry;
        vuEnvState = { telemetry.inVuL, telemetry.inVuR, telemetry.outVuL, telemetry.outVuR };
        vuBlockAcc = { 0.0, 0.0, 0.0, 0.0 };
        vuBlockSamples = 0;
        invalidateDynamicRegions();
    }

    void MrTapeView::clearInsertMeterTelemetry()
    {
        meterTel = {};
        vuEnvState = { 0.0, 0.0, 0.0, 0.0 };
        vuBlockAcc = { 0.0, 0.0, 0.0, 0.0 };
        vuBlockSamples = 0;
        invalidateDynamicRegions();
    }

    void MrTapeView::setReelTelemetryOverride (std::optional<dsp::mrTape::Telemetry> overrideTel)
    {
        telOverride = overrideTel;
        if (telOverride.has_value())
            tel = *telOverride;
        invalidateDynamicRegions();
    }

    void MrTapeView::setReducedMotionOverride (std::optional<bool> overrideReduced)
    {
        reducedMotionOverride = overrideReduced;
    }

    void MrTapeView::setPreviewSampleRate (std::optional<double> overrideSampleRate)
    {
        previewSampleRate = overrideSampleRate;
        toneCurveDirty = true;
        syncControlAccessibility();
        repaint();
    }

    bool MrTapeView::isReducedMotionActive() const noexcept
    {
        return reducedMotionOverride.has_value() ? *reducedMotionOverride : setup::reducedMotionEnabled();
    }

    double MrTapeView::effectiveSampleRate() const noexcept
    {
        if (previewSampleRate.has_value() && std::isfinite (*previewSampleRate) && *previewSampleRate >= 8000.0)
            return *previewSampleRate;
        const double sr = studio.player().sampleRateInUse();
        return (std::isfinite (sr) && sr >= 8000.0) ? sr : 48000.0;
    }

    // =========================================================================
    // Model / Parameter Editing & Gestures
    // =========================================================================
    model::Effect* MrTapeView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrTapeView::effect() const { return studio.project().findEffect (effectId); }

    int MrTapeView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrTapeView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrTapeView::beginParamGesture (int paramIndex)
    {
        if (paramIndex < 0 || paramIndex >= 8)
            return;
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId,
                                  kParamMeta[static_cast<size_t> (paramIndex)].id, true);
    }

    void MrTapeView::updateParamGesture (int paramIndex, float value)
    {
        if (paramIndex < 0 || paramIndex >= 8)
            return;
        const float safe = sanitizeParam (paramIndex, value);
        const char* pid = kParamMeta[static_cast<size_t> (paramIndex)].id;
        edit ([pid, safe] (model::Effect& e) { e.params[pid] = safe; }, false);
    }

    void MrTapeView::endParamGesture (int paramIndex, bool cancelled, float originalValue)
    {
        if (paramIndex < 0 || paramIndex >= 8)
            return;
        const char* pid = kParamMeta[static_cast<size_t> (paramIndex)].id;
        if (cancelled)
        {
            const float orig = sanitizeParam (paramIndex, originalValue);
            edit ([pid, orig] (model::Effect& e) { e.params[pid] = orig; }, false);
        }
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, pid, false);
    }

    void MrTapeView::setParamImmediate (int paramIndex, float value, bool checkpoint)
    {
        if (paramIndex < 0 || paramIndex >= 8)
            return;
        const float safe = sanitizeParam (paramIndex, value);
        const char* pid = kParamMeta[static_cast<size_t> (paramIndex)].id;
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, pid, true);
        edit ([pid, safe] (model::Effect& e) { e.params[pid] = safe; }, checkpoint);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, pid, false);
    }

    bool MrTapeView::commitParamValueText (int paramIndex, const juce::String& text)
    {
        const auto parsed = parseParamValue (paramIndex, text);
        if (! parsed.has_value())
            return false;
        setParamImmediate (paramIndex, *parsed, true);
        return true;
    }

    void MrTapeView::selectSpeed (int speedIdx)
    {
        setParamImmediate (mt::speedIndex, static_cast<float> (std::clamp (speedIdx, 0, 2)), true);
    }

    void MrTapeView::setNoiseOn (bool on)
    {
        setParamImmediate (mt::noiseOnIndex, on ? 1.0f : 0.0f, true);
    }

    void MrTapeView::setControlsDrawerOpen (bool open)
    {
        if (open && isHelpOverlayOpen())
            setHelpOverlayOpen (false);
        if (chrome != nullptr)
            chrome->setControlsDrawerOpen (open);
    }

    bool MrTapeView::isControlsDrawerOpen() const noexcept
    {
        return chrome != nullptr && chrome->isControlsDrawerOpen();
    }

    int MrTapeView::controlsDrawerParamCount() const noexcept
    {
        return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0;
    }

    void MrTapeView::selectBank (int bankIndex)
    {
        if (chrome != nullptr)
            chrome->selectBank (bankIndex);
    }

    void MrTapeView::copyActiveBankToOther()
    {
        if (chrome != nullptr)
            chrome->copyActiveBankToOther();
    }

    void MrTapeView::restoreActiveBankToPreset()
    {
        if (chrome != nullptr)
            chrome->restoreActiveBankToPreset();
    }

    juce::String MrTapeView::currentPresetLabel() const
    {
        return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default");
    }

    void MrTapeView::setHelpOverlayOpen (bool open)
    {
        if (helpOverlay == nullptr)
            return;
        if (open && isControlsDrawerOpen())
            chrome->setControlsDrawerOpen (false);
        helpOverlay->setVisible (open);
        if (open)
        {
            helpOverlay->toFront (true);
            helpOverlay->grabKeyboardFocus();
        }
        if (helpBtn != nullptr)
            helpBtn->repaint();
        repaint();
    }

    bool MrTapeView::isHelpOverlayOpen() const noexcept
    {
        return helpOverlay != nullptr && helpOverlay->isVisible();
    }

    void MrTapeView::openInlineValueEditor (int paramIndex, juce::Rectangle<int> anchorBounds)
    {
        closeInlineValueEditor (false);
        if (paramIndex < 0 || paramIndex >= 8)
            return;
        inlineEditParamIndex = paramIndex;
        inlineEditor = std::make_unique<juce::TextEditor>();
        inlineEditor->setFont (monoFont (std::clamp (13.0f * currentScale(), 9.0f, 20.0f)));
        inlineEditor->setJustification (juce::Justification::centred);
        inlineEditor->setText (formatParamValue (paramIndex, cachedParams[static_cast<size_t> (paramIndex)]), false);
        inlineEditor->selectAll();
        inlineEditor->onReturnKey = [this] { closeInlineValueEditor (true); };
        inlineEditor->onEscapeKey = [this] { closeInlineValueEditor (false); };
        inlineEditor->onFocusLost = [this] { closeInlineValueEditor (true); };

        auto box = anchorBounds;
        if (box.getHeight() > 36)
            box = box.withSizeKeepingCentre (std::max (84, box.getWidth()), std::max (24, juce::roundToInt (25.0f * currentScale())));
        inlineEditor->setBounds (box.getIntersection (getLocalBounds()));
        addAndMakeVisible (*inlineEditor);
        inlineEditor->toFront (true);
        inlineEditor->grabKeyboardFocus();
    }

    void MrTapeView::closeInlineValueEditor (bool commit)
    {
        if (inlineEditor == nullptr)
            return;
        const int idx = inlineEditParamIndex;
        const juce::String text = inlineEditor->getText();
        inlineEditParamIndex = -1;
        inlineEditor->onFocusLost = nullptr;
        inlineEditor->onReturnKey = nullptr;
        inlineEditor->onEscapeKey = nullptr;
        removeChildComponent (inlineEditor.get());
        inlineEditor.reset();
        if (commit && idx >= 0)
            (void) commitParamValueText (idx, text);
    }

    // =========================================================================
    // Refresh, Sync & Timer
    // =========================================================================
    void MrTapeView::syncControlAccessibility()
    {
        const int sp = std::clamp (juce::roundToInt (cachedParams[mt::speedIndex]), 0, 2);
        const float rollHz = cachedParams[mt::hfRollIndex];
        const double sr = effectiveSampleRate();
        const juce::String effStr = formatEffectiveCutoff (sp, rollHz, sr);

        if (hfRollDial != nullptr)
        {
            const juce::String storedStr = formatParamValue (mt::hfRollIndex, rollHz);
            const juce::String extra = (effStr != storedStr)
                ? (" (effective cutoff at " + formatParamValue (mt::speedIndex, static_cast<float> (sp)) + ": " + effStr + ")")
                : juce::String();
            hfRollDial->setDescription ("Stored HF Roll-off " + storedStr + extra);
            hfRollDial->setTooltip (juce::String (kParamMeta[mt::hfRollIndex].tooltip) + extra);
        }
        if (driveDial != nullptr)
            driveDial->setDescription (formatParamValue (mt::driveIndex, cachedParams[mt::driveIndex]));
        if (bumpDial != nullptr)
            bumpDial->setDescription (formatParamValue (mt::bumpIndex, cachedParams[mt::bumpIndex])
                                      + " at " + juce::String (juce::roundToInt (speedHeadBumpHz (sp))) + " Hz");
        if (wowDial != nullptr)
            wowDial->setDescription (formatParamValue (mt::wowFlutterIndex, cachedParams[mt::wowFlutterIndex]));
        if (mixSlider != nullptr)
            mixSlider->setDescription (formatParamValue (mt::mixIndex, cachedParams[mt::mixIndex]));
        if (outputFader != nullptr)
            outputFader->setDescription (formatParamValue (mt::outputIndex, cachedParams[mt::outputIndex]));
    }

    void MrTapeView::projectChanged() { refresh(); }

    void MrTapeView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        if (chrome != nullptr)
            chrome->refreshFromModel();

        auto readParam = [e] (int idx) -> float
        {
            const auto& m = kParamMeta[static_cast<size_t> (idx)];
            if (const auto it = e->params.find (m.id); it != e->params.end())
                return sanitizeParam (idx, it->second);
            return static_cast<float> (m.defVal);
        };

        const bool prevBypass = bypassed;
        const std::array<float, 8> prevParams = cachedParams;
        bypassed = e->bypassed;
        for (int i = 0; i < 8; ++i)
            cachedParams[static_cast<size_t> (i)] = readParam (i);

        if (bypassed != prevBypass)
            plateCacheDirty = true;

        if (cachedParams[mt::speedIndex] != prevParams[mt::speedIndex]
            || cachedParams[mt::bumpIndex] != prevParams[mt::bumpIndex]
            || cachedParams[mt::hfRollIndex] != prevParams[mt::hfRollIndex])
            toneCurveDirty = true;

        if (speedSwitch != nullptr)
            speedSwitch->setSelected (std::clamp (juce::roundToInt (cachedParams[mt::speedIndex]), 0, 2));
        if (hissSwitch != nullptr)
            hissSwitch->setSelected (cachedParams[mt::noiseOnIndex] >= 0.5f ? 1 : 0);

        syncControlAccessibility();
        repaint();
    }

    void MrTapeView::updateTimerState()
    {
        if (isVisible())
        {
            if (! isTimerRunning())
                startTimerHz (30);
        }
        else
        {
            if (isTimerRunning())
                stopTimer();
        }
    }

    void MrTapeView::visibilityChanged()
    {
        updateTimerState();
    }

    void MrTapeView::feedMetersFromEngine()
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();
        const auto* fx = studio.player().builtInEffect (effectId);
        const auto rate = studio.player().sampleRateInUse();
        if (toneSpectrum.update (fx, rate))
            repaint (computeLayout (getLocalBounds()).rect (188.0f, 126.0f, 146.0f, 68.0f));
        if (insertFeed.poll (fx, now))
        {
            for (auto& lane : insertLanes)
                lane.resize (static_cast<size_t> (dsp::InsertTap::maxRead));
            const int n = fx->insertTap().read (insertReadFrom, dsp::InsertTap::maxRead, insertLanes[0].data(), insertLanes[1].data(),
                                                insertLanes[2].data(), insertLanes[3].data());
            pushInsertAudioBlocks (insertLanes[0].data(), insertLanes[1].data(), insertLanes[2].data(), insertLanes[3].data(), n, rate);
            insertLastMs = now;
        }
        else if (! insertFeed.isLive() && meterTel.available)
        {
            // Bypassed or no engine: the needles fall back at their own speed.
            const bool resting = std::max ({ meterTel.inVuL, meterTel.inVuR, meterTel.outVuL, meterTel.outVuR, meterTel.outPeakL, meterTel.outPeakR }) < 1.0e-4f;
            if (! resting)
                pushInsertAudioBlocks (nullptr, nullptr, nullptr, nullptr,
                                       static_cast<int> (std::clamp ((now - insertLastMs) * 0.001, 0.0, 0.5) * (rate > 100.0 ? rate : 48000.0)), rate);
            insertLastMs = now;
        }
    }

    void MrTapeView::timerCallback()
    {
        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        if (telOverride.has_value())
            return;

        feedMetersFromEngine();

        dsp::mrTape::Telemetry next {};
        if (! bypassed)
        {
            if (const auto* fx = studio.player().builtInEffect (effectId))
                next = dsp::mrTape::readTelemetry (*fx);
        }
        else
        {
            next.reelAngle = tel.reelAngle;
            next.saturation = 0.0f;
        }

        if (isReducedMotionActive())
            next.reelAngle = tel.reelAngle;

        const bool angleChanged = std::fabs (next.reelAngle - tel.reelAngle) > 0.004f;
        const bool satChanged   = std::fabs (next.saturation - tel.saturation) > 0.005f;
        if (angleChanged || satChanged)
        {
            tel = next;
            invalidateDynamicRegions();
        }
    }

    void MrTapeView::invalidateDynamicRegions()
    {
        const auto lt = computeLayout (getLocalBounds());
        repaint (lt.rect (32.0f, 308.0f, 128.0f, 44.0f));  // Flux percentage & bar
        repaint (lt.rect (360.0f, 122.0f, 402.0f, 194.0f)); // Dual VU meters + transport reel bay
        repaint (lt.rect (872.0f, 148.0f, 52.0f, 248.0f));  // Stereo Output Peak bars
    }

    void MrTapeView::showContextMenu (juce::Point<int> screenPos)
    {
        juce::PopupMenu menu;
        menu.addItem ("Faceplate: Oxide Red (Reference)", true, oxideRedFinish,
                      [this] { setOxideRedFinish (true, true); });
        menu.addItem ("Faceplate: Follow Look", true, ! oxideRedFinish,
                      [this] { setOxideRedFinish (false, true); });
        menu.addSeparator();
        menu.addItem ("VU Monitor: Input (In)", true, vuMonitor == 0,
                      [this] { setVuMonitorSource (0); });
        menu.addItem ("VU Monitor: Output (Out)", true, vuMonitor == 1,
                      [this] { setVuMonitorSource (1); });
        menu.addSeparator();
        menu.addItem ("Open Help Guide", true, isHelpOverlayOpen(),
                      [this] { setHelpOverlayOpen (! isHelpOverlayOpen()); });
        if (chrome != nullptr)
        {
            menu.addSeparator();
            const float cur = currentScale();
            for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
            {
                menu.addItem ("Zoom: " + juce::String (juce::roundToInt (pct * 100.0f)) + "%", true,
                              std::fabs (cur - pct) < 0.03f,
                              [this, pct] { if (onScaleRequested) onScaleRequested (pct); });
            }
            menu.addItem ("Save current size as default", true, false,
                          [cur] { MrTapeView::saveDefaultScale (cur); });
            menu.addItem ("Reset saved default size", true, false,
                          [this]
                          {
                              MrTapeView::resetDefaultScale();
                              if (onScaleRequested)
                                  onScaleRequested (MrTapeView::defaultScale);
                          });
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPos.x, screenPos.y, 1, 1 }));
    }

    void MrTapeView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showContextMenu (e.getScreenPosition());
    }

    bool MrTapeView::keyPressed (const juce::KeyPress& key)
    {
        if (key.isKeyCode (juce::KeyPress::escapeKey))
        {
            if (inlineEditor != nullptr) { closeInlineValueEditor (false); return true; }
            if (isHelpOverlayOpen())     { setHelpOverlayOpen (false); return true; }
            if (isControlsDrawerOpen())  { setControlsDrawerOpen (false); return true; }
        }
        return false;
    }

    void MrTapeView::lookAndFeelChanged()
    {
        plateCacheDirty = true;
        toneCurveDirty = true;
        repaint();
    }

    // =========================================================================
    // Bounds Introspection & Resized Layout
    // =========================================================================
    juce::Rectangle<int> MrTapeView::plateBounds() const noexcept       { return computeLayout (getLocalBounds()).rect (12.0f, 78.0f, 936.0f, 378.0f); }
    juce::Rectangle<int> MrTapeView::driveKnobBounds() const noexcept   { return driveDial != nullptr ? driveDial->getBounds() : juce::Rectangle<int>{}; }
    juce::Rectangle<int> MrTapeView::bumpKnobBounds() const noexcept    { return bumpDial != nullptr ? bumpDial->getBounds() : juce::Rectangle<int>{}; }
    juce::Rectangle<int> MrTapeView::hfRollKnobBounds() const noexcept  { return hfRollDial != nullptr ? hfRollDial->getBounds() : juce::Rectangle<int>{}; }
    juce::Rectangle<int> MrTapeView::wowKnobBounds() const noexcept     { return wowDial != nullptr ? wowDial->getBounds() : juce::Rectangle<int>{}; }
    juce::Rectangle<int> MrTapeView::mixFaderBounds() const noexcept    { return mixSlider != nullptr ? mixSlider->getBounds() : juce::Rectangle<int>{}; }
    juce::Rectangle<int> MrTapeView::outputFaderBounds() const noexcept { return outputFader != nullptr ? outputFader->getBounds() : juce::Rectangle<int>{}; }
    juce::Rectangle<int> MrTapeView::vuBounds (int ch) const noexcept   { return computeLayout (getLocalBounds()).rect (ch == 0 ? 363.0f : 564.0f, 125.0f, 194.0f, 92.0f); }
    juce::Rectangle<int> MrTapeView::transportBounds() const noexcept   { return computeLayout (getLocalBounds()).rect (363.0f, 223.0f, 395.0f, 89.0f); }
    juce::Rectangle<int> MrTapeView::peakBounds() const noexcept        { return computeLayout (getLocalBounds()).rect (875.0f, 150.0f, 46.0f, 243.0f); }
    juce::Rectangle<int> MrTapeView::helpButtonBounds() const noexcept  { return helpBtn != nullptr ? helpBtn->getBounds() : juce::Rectangle<int>{}; }
    juce::Rectangle<int> MrTapeView::finishButtonBounds() const noexcept { return finishBtn != nullptr ? finishBtn->getBounds() : juce::Rectangle<int>{}; }

    void MrTapeView::resized()
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->layout (getLocalBounds(), cs);

        const auto lt = computeLayout (getLocalBounds());

        // Exact SVG logical centers & hit boxes:
        // Drive (95, 213, r=49), Head Bump (261, 254, r=31), HF Roll-off (261, 372, r=31), Wow / Flutter (408, 374, r=32)
        auto dialRect = [&] (float cx, float cy, float r)
        {
            const float pad = r + 6.0f;
            return lt.rect (cx - pad, cy - pad, pad * 2.0f, pad * 2.0f);
        };
        if (driveDial != nullptr)  driveDial->setBounds  (dialRect (95.0f,  213.0f, 49.0f));
        if (bumpDial != nullptr)   bumpDial->setBounds   (dialRect (261.0f, 254.0f, 31.0f));
        if (hfRollDial != nullptr) hfRollDial->setBounds (dialRect (261.0f, 372.0f, 31.0f));
        if (wowDial != nullptr)    wowDial->setBounds    (dialRect (408.0f, 374.0f, 32.0f));

        // Editable value pills matching SVG positions
        if (driveReadout != nullptr)  driveReadout->setBounds  (lt.rect (95.0f  - 50.0f, 289.0f - 17.0f, 100.0f, 25.0f));
        if (bumpReadout != nullptr)   bumpReadout->setBounds   (lt.rect (261.0f - 50.0f, 307.0f - 17.0f, 100.0f, 25.0f));
        if (hfRollReadout != nullptr) hfRollReadout->setBounds (lt.rect (261.0f - 50.0f, 425.0f - 17.0f, 100.0f, 25.0f));
        if (wowReadout != nullptr)    wowReadout->setBounds    (lt.rect (408.0f - 41.0f, 426.0f - 17.0f,  82.0f, 25.0f));
        if (mixReadout != nullptr)    mixReadout->setBounds    (lt.rect (683.0f, 378.0f, 75.0f, 22.0f));
        if (outputReadout != nullptr) outputReadout->setBounds (lt.rect (858.0f - 54.0f, 431.0f - 17.0f, 108.0f, 25.0f));

        // Segmented switches & mechanical faders
        if (hissSwitch != nullptr)     hissSwitch->setBounds     (lt.rect (44.0f,  401.0f, 101.0f, 30.0f));
        if (vuSourceSwitch != nullptr) vuSourceSwitch->setBounds (lt.rect (669.0f,  88.0f,  89.0f, 24.0f));
        if (speedSwitch != nullptr)    speedSwitch->setBounds    (lt.rect (469.0f, 341.0f, 289.0f, 31.0f));
        if (mixSlider != nullptr)      mixSlider->setBounds      (lt.rect (468.0f, 396.0f, 290.0f, 26.0f));
        if (outputFader != nullptr)    outputFader->setBounds    (lt.rect (792.0f, 135.0f,  46.0f, 270.0f));

        // Footer Finish + Help buttons cleanly in the open middle-right gap of PluginChrome's footer
        const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * lt.sy));
        const int footY = getHeight() - footH - std::max (2, juce::roundToInt (6.0f * lt.sy));
        const int btnH  = std::clamp (juce::roundToInt (28.0f * lt.sy), 18, 32);
        const int btnY  = footY + (footH - btnH) / 2;
        if (lt.compact)
        {
            const int finW  = std::max (22, juce::roundToInt (44.0f * lt.sx));
            const int helpW = std::max (22, juce::roundToInt (44.0f * lt.sx));
            if (finishBtn != nullptr) finishBtn->setBounds (juce::roundToInt (590.0f * lt.sx), btnY, finW, btnH);
            if (helpBtn != nullptr)   helpBtn->setBounds   (juce::roundToInt (642.0f * lt.sx), btnY, helpW, btnH);
        }
        else
        {
            const int finW  = std::clamp (juce::roundToInt (96.0f * lt.sx), 74, 150);
            const int helpW = std::clamp (juce::roundToInt (66.0f * lt.sx), 50, 110);
            const int finX  = juce::roundToInt (442.0f * lt.sx);
            const int helpX = finX + finW + std::max (6, juce::roundToInt (8.0f * lt.sx));
            if (finishBtn != nullptr) finishBtn->setBounds (finX, btnY, finW, btnH);
            if (helpBtn != nullptr)   helpBtn->setBounds   (helpX, btnY, helpW, btnH);
        }

        if (helpOverlay != nullptr)
        {
            auto ov = lt.rect (130.0f, 92.0f, 700.0f, 352.0f);
            helpOverlay->setBounds (ov.getIntersection (getLocalBounds().reduced (8)));
        }

        plateCacheDirty = true;
        toneCurveDirty = true;
    }

    // =========================================================================
    // Static Faceplate & Tone Curve Caching
    // =========================================================================
    void MrTapeView::rebuildStaticPlateCache()
    {
        const int w = std::max (1, getWidth());
        const int h = std::max (1, getHeight());
        const bool effOxide = isEffectiveOxideRed();
        const auto lookId = currentLook().id;

        if (! plateCacheDirty && cachedPlate.isValid()
            && cachedPlateW == w && cachedPlateH == h
            && cachedPlateLookId == lookId && cachedPlateOxide == effOxide
            && cachedPlateBypass == bypassed)
            return;

        cachedPlateW = w;
        cachedPlateH = h;
        cachedPlateLookId = lookId;
        cachedPlateOxide = effOxide;
        cachedPlateBypass = bypassed;
        plateCacheDirty = false;

        cachedPlate = juce::Image (juce::Image::ARGB, w, h, true);
        juce::Graphics g (cachedPlate);
        const auto lt = computeLayout (getLocalBounds());
        const float s = lt.s;
        const auto pal = makePlatePalette (effOxide, bypassed);
        const auto plate = lt.rectF (12.0f, 78.0f, 936.0f, 378.0f);
        const float rad = std::clamp (10.0f * s, 5.0f, 16.0f);

        // 1. Faceplate gradient + subtle horizontal brushed metal grain
        {
            juce::ColourGradient pg (pal.plateTop, plate.getX(), plate.getY(),
                                     pal.plateTail, plate.getX(), plate.getBottom(), false);
            pg.addColour (0.33, pal.plateMid);
            pg.addColour (0.70, pal.plateBot);
            g.setGradientFill (pg);
            g.fillRoundedRectangle (plate, rad);

            g.saveState();
            juce::Path clip;
            clip.addRoundedRectangle (plate.reduced (1.0f), std::max (1.0f, rad - 1.0f));
            g.reduceClipRegion (clip);
            const float stepY = std::max (2.0f, 3.5f * lt.sy);
            const auto lightGrain = pureLightAnchor().withAlpha (effOxide ? 0.042f : 0.025f);
            const auto darkGrain  = hardwareShadow().withAlpha (effOxide ? 0.050f : 0.028f);
            bool lightRow = true;
            for (float y = plate.getY(); y < plate.getBottom(); y += stepY)
            {
                g.setColour (lightRow ? lightGrain : darkGrain);
                g.drawHorizontalLine (juce::roundToInt (y), plate.getX(), plate.getRight());
                lightRow = ! lightRow;
            }
            g.restoreState();

            // Top bevel highlight + outer border
            g.setColour (pal.groove);
            g.drawLine (lt.mx (21.0f), lt.my (79.0f), lt.mx (939.0f), lt.my (79.0f), std::max (0.8f, 1.0f * s));
            g.setColour (pal.split);
            g.drawRoundedRectangle (plate.reduced (0.5f), rad, std::max (1.0f, 1.2f * s));
        }

        // 2. Corner screws
        for (const float sxPos : { 22.0f, 938.0f })
            for (const float syPos : { 88.0f, 446.0f })
                drawSlottedScrew (g, lt.mx (sxPos), lt.my (syPos), s);

        // 3. Engraved vertical section dividers (x = 173, 348, 773)
        for (const float divX : { 173.0f, 348.0f, 773.0f })
        {
            g.setColour (pal.split);
            g.drawLine (lt.mx (divX), lt.my (91.0f), lt.mx (divX), lt.my (443.0f), std::max (1.0f, 1.5f * s));
            g.setColour (pal.groove);
            g.drawLine (lt.mx (divX + 1.4f), lt.my (91.0f), lt.mx (divX + 1.4f), lt.my (443.0f), std::max (0.6f, 0.85f * s));
        }

        // 4. Numbered section badges + titles + underlines
        struct SecDef { const char* num; float x; float endX; const char* title; };
        constexpr std::array<SecDef, 4> secs {{
            { "01",  35.0f, 159.0f, "INPUT" },
            { "02", 188.0f, 334.0f, "TONE" },
            { "03", 363.0f, 758.0f, "TAPE" },
            { "04", 788.0f, 925.0f, "OUTPUT" }
        }};
        for (const auto& sec : secs)
        {
            const auto badge = lt.rectF (sec.x, 92.0f, 24.0f, 17.0f);
            g.setColour (pal.badgeFill);
            g.fillRoundedRectangle (badge, std::clamp (3.0f * s, 1.5f, 5.0f));
            g.setColour (pal.badgeBorder);
            g.drawRoundedRectangle (badge, std::clamp (3.0f * s, 1.5f, 5.0f), std::max (0.7f, 0.9f * s));
            g.setColour (pal.fg);
            g.setFont (font (std::clamp (11.2f * s, 7.5f, 18.0f), Weight::semibold));
            g.drawFittedText (sec.num, badge.toNearestInt(), juce::Justification::centred, 1, 0.78f);

            g.setFont (font (std::clamp ((lt.compact ? 13.5f : 12.0f) * s, 8.0f, 20.0f), Weight::semibold));
            g.drawFittedText (sec.title, lt.rect (sec.x + 30.0f, 91.0f, sec.endX - sec.x - 32.0f, 19.0f),
                              juce::Justification::centredLeft, 1, 0.78f);

            g.setColour (pal.split);
            g.drawLine (lt.mx (sec.x), lt.my (116.0f), lt.mx (sec.endX), lt.my (116.0f), std::max (0.8f, 1.0f * s));
            g.setColour (pal.groove);
            g.drawLine (lt.mx (sec.x), lt.my (117.0f), lt.mx (sec.endX), lt.my (117.0f), std::max (0.6f, 0.8f * s));
        }

        // 5. Static Section 01 labels & divider
        g.setColour (pal.fg);
        g.setFont (font (std::clamp ((lt.compact ? 15.5f : 14.0f) * s, 8.5f, 23.0f), Weight::semibold));
        g.drawFittedText ("Drive", lt.rect (35.0f, 129.0f, 120.0f, 22.0f), juce::Justification::centred, 1, 0.8f);
        g.drawFittedText ("Tape Hiss", lt.rect (35.0f, 375.0f, 120.0f, 22.0f), juce::Justification::centred, 1, 0.8f);

        g.setColour (pal.muted);
        g.setFont (font (std::clamp (12.0f * s, 7.5f, 19.0f), Weight::semibold));
        g.drawFittedText ("0",   lt.rect (32.0f, 249.0f, 24.0f, 18.0f), juce::Justification::centred, 1, 0.8f);
        g.drawFittedText ("+24", lt.rect (131.0f, 249.0f, 30.0f, 18.0f), juce::Justification::centred, 1, 0.8f);

        g.setColour (pal.fg);
        g.setFont (font (std::clamp (13.2f * s, 8.0f, 21.0f), Weight::semibold));
        g.drawFittedText ("Flux", lt.rect (37.0f, 312.0f, 52.0f, 19.0f), juce::Justification::centredLeft, 1, 0.8f);

        g.setColour (pal.split);
        g.drawLine (lt.mx (37.0f), lt.my (365.0f), lt.mx (152.0f), lt.my (365.0f), std::max (0.8f, 1.0f * s));
        g.setColour (pal.groove);
        g.drawLine (lt.mx (37.0f), lt.my (366.0f), lt.mx (152.0f), lt.my (366.0f), std::max (0.6f, 0.8f * s));

        // 6. Static Section 02 labels
        g.setColour (pal.fg);
        g.setFont (font (std::clamp ((lt.compact ? 14.5f : 13.4f) * s, 8.0f, 22.0f), Weight::semibold));
        g.drawFittedText ("Head Bump",  lt.rect (188.0f, 197.0f, 146.0f, 20.0f), juce::Justification::centred, 1, 0.78f);
        g.drawFittedText ("HF Roll-off", lt.rect (188.0f, 316.0f, 146.0f, 20.0f), juce::Justification::centred, 1, 0.78f);

        // 7. Static Section 03 labels (Wow/Flutter, Tape Speed, IPS, Mix, Dry, Tape)
        g.setColour (pal.fg);
        g.setFont (font (std::clamp ((lt.compact ? 13.5f : 12.6f) * s, 7.5f, 21.0f), Weight::semibold));
        g.drawFittedText ("Wow / Flutter", lt.rect (354.0f, 317.0f, 108.0f, 20.0f), juce::Justification::centred, 1, 0.75f);
        g.setFont (font (std::clamp (13.0f * s, 8.0f, 21.0f), Weight::semibold));
        g.drawFittedText ("Tape Speed", lt.rect (469.0f, 318.0f, 120.0f, 20.0f), juce::Justification::centredLeft, 1, 0.8f);
        g.drawFittedText ("Mix",        lt.rect (469.0f, 380.0f, 70.0f, 20.0f),  juce::Justification::centredLeft, 1, 0.8f);
        g.setColour (pal.muted);
        g.setFont (font (std::clamp (11.8f * s, 7.5f, 18.0f), Weight::semibold));
        g.drawFittedText ("IPS",  lt.rect (710.0f, 318.0f, 47.0f, 20.0f), juce::Justification::centredRight, 1, 0.8f);
        g.drawFittedText ("Dry",  lt.rect (469.0f, 422.0f, 50.0f, 18.0f), juce::Justification::centredLeft, 1, 0.8f);
        g.drawFittedText ("Tape", lt.rect (707.0f, 422.0f, 50.0f, 18.0f), juce::Justification::centredRight, 1, 0.8f);

        // 8. Static Section 03 VU bezels & printed scales (needles are painted live on top)
        for (int j = 0; j < 2; ++j)
        {
            const float cx = lt.mx (j == 0 ? 460.0f : 661.0f);
            const float cy = lt.my (206.0f);
            const auto outer = lt.rectF (j == 0 ? 363.0f : 564.0f, 125.0f, 194.0f, 92.0f);
            const auto nickel = lt.rectF (j == 0 ? 367.0f : 568.0f, 129.0f, 186.0f, 84.0f);
            const auto paper  = lt.rectF (j == 0 ? 369.0f : 570.0f, 131.0f, 182.0f, 80.0f);

            g.setColour (deepHardwareBlack());
            g.fillRoundedRectangle (outer, std::clamp (5.0f * s, 2.5f, 8.0f));
            g.setColour (pureLightAnchor().withAlpha (0.38f));
            g.drawRoundedRectangle (outer.reduced (0.5f), std::clamp (5.0f * s, 2.5f, 8.0f), std::max (0.8f, 1.0f * s));

            drawNickelGradientRect (g, nickel, std::clamp (3.0f * s, 1.5f, 5.0f));

            juce::ColourGradient pGrad (vuPaperCentre (bypassed), paper.getCentreX(), paper.getY() + paper.getHeight() * 0.25f,
                                        vuPaperEdge (bypassed), paper.getRight(), paper.getBottom(), true);
            pGrad.addColour (0.55, vuPaperMid (bypassed));
            g.setGradientFill (pGrad);
            g.fillRoundedRectangle (paper, std::clamp (2.0f * s, 1.0f, 4.0f));
            g.setColour (vuInkBrown().withAlpha (0.45f));
            g.drawRoundedRectangle (paper, std::clamp (2.0f * s, 1.0f, 4.0f), 0.85f);

            const auto brown = vuInkBrown();
            const auto hot   = vuHotRed();
            const float arcR = 54.0f * s;
            const float zeroDeg = vuLinearToAngleDeg (1.0f);
            strokeArcDeg (g, cx, cy, arcR, -53.0f, zeroDeg, brown, std::max (0.85f, 1.1f * s));
            strokeArcDeg (g, cx, cy, arcR, zeroDeg, 53.0f,  hot,   std::max (1.6f, 2.4f * s));

            for (int k = -20; k <= 3; ++k)
            {
                const bool major = (k == -20 || k == -10 || k == -7 || k == -5 || k == -3
                                    || k == -2 || k == -1 || k == 0 || k == 1 || k == 2 || k == 3);
                if (k < -10 && ! major && (k % 2 != 0))
                    continue;
                const float deg = vuDbToAngleDeg (static_cast<float> (k));
                const float rIn  = 55.0f * s;
                const float rOut = (major ? 60.0f : 57.0f) * s;
                g.setColour (k > 0 ? hot : brown);
                g.drawLine ({ polarPoint (cx, cy, rIn, deg), polarPoint (cx, cy, rOut, deg) },
                            std::max (0.6f, (major ? 1.15f : 0.7f) * s));
            }

            g.setFont (font (std::clamp (9.3f * s, 6.5f, 16.0f), Weight::semibold));
            for (const int k : { -20, -10, -5, -3, 0, 1, 2, 3 })
            {
                const float deg = vuDbToAngleDeg (static_cast<float> (k));
                const auto pt = polarPoint (cx, cy, 66.5f * s, deg);
                const juce::String txt = k < 0 ? (utf8Minus() + juce::String (std::abs (k))) : juce::String (k);
                g.setColour (k > 0 ? hot : brown);
                g.drawFittedText (txt,
                                  juce::Rectangle<int> (juce::roundToInt (pt.x - 13.0f * s), juce::roundToInt (pt.y - 6.0f * s),
                                                        juce::roundToInt (26.0f * s), juce::roundToInt (12.0f * s)),
                                  juce::Justification::centred, 1, 0.72f);
            }

            // L / R channel badge, VU caption, and + mark
            const float bx = cx - 71.0f * lt.sx;
            const float by = lt.my (194.0f);
            const float br = 8.0f * s;
            g.setColour (brown);
            g.fillEllipse (bx - br, by - br, br * 2.0f, br * 2.0f);
            g.setColour (pureLightAnchor().interpolatedWith (colour::warning, 0.12f));
            g.setFont (font (std::clamp (10.5f * s, 7.0f, 17.0f), Weight::semibold));
            g.drawText (j == 0 ? "L" : "R",
                        juce::Rectangle<float> (bx - br, by - br, br * 2.0f, br * 2.0f).toNearestInt(),
                        juce::Justification::centred, false);

            g.setColour (brown);
            g.setFont (font (std::clamp (13.0f * s, 8.0f, 22.0f), Weight::semibold));
            g.drawText ("VU", juce::Rectangle<float> (cx - 20.0f * s, lt.my (175.0f), 40.0f * s, 18.0f * s).toNearestInt(),
                        juce::Justification::centred, false);

            g.setColour (hot);
            g.setFont (font (std::clamp (11.0f * s, 7.5f, 18.0f), Weight::semibold));
            g.drawText ("+", juce::Rectangle<float> (cx + 62.0f * lt.sx, lt.my (187.0f), 16.0f * s, 16.0f * s).toNearestInt(),
                        juce::Justification::centred, false);
        }

        // 9. Static Section 03 Transport Bay housing, screws, tape ribbon, rollers & 3 tape heads
        {
            const auto bay = lt.rectF (363.0f, 223.0f, 395.0f, 89.0f);
            juce::ColourGradient bg (deepHardwareBlack().brighter (0.04f), bay.getX(), bay.getY(),
                                     deepHardwareBlack().brighter (0.02f), bay.getX(), bay.getBottom(), false);
            bg.addColour (0.5, hardwareShadow());
            g.setGradientFill (bg);
            g.fillRoundedRectangle (bay, std::clamp (5.0f * s, 2.5f, 8.0f));
            g.setColour (pureLightAnchor().interpolatedWith (colour::warning, 0.14f).withAlpha (0.38f));
            g.drawRoundedRectangle (bay.reduced (0.5f), std::clamp (5.0f * s, 2.5f, 8.0f), std::max (0.8f, 1.0f * s));
            g.setColour (hardwareShadow());
            g.drawRoundedRectangle (bay.reduced (3.0f * s), std::clamp (4.0f * s, 2.0f, 6.0f), std::max (1.0f, 1.4f * s));

            for (const float bxPos : { 372.0f, 749.0f })
                for (const float byPos : { 232.0f, 303.0f })
                    drawSlottedScrew (g, lt.mx (bxPos), lt.my (byPos), s);

            // Magnetic tape path running across rollers and heads
            juce::Path tape;
            tape.startNewSubPath (lt.mx (400.0f), lt.my (288.0f));
            tape.lineTo (lt.mx (471.0f), lt.my (300.0f));
            tape.quadraticTo (lt.mx (474.0f), lt.my (302.0f), lt.mx (479.0f), lt.my (302.0f));
            tape.lineTo (lt.mx (641.0f), lt.my (302.0f));
            tape.quadraticTo (lt.mx (646.0f), lt.my (302.0f), lt.mx (650.0f), lt.my (300.0f));
            tape.lineTo (lt.mx (721.0f), lt.my (288.0f));
            g.setColour (hardwareShadow());
            g.strokePath (tape, juce::PathStrokeType (std::max (2.2f, 4.0f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (tapeRibbonCopper());
            g.strokePath (tape, juce::PathStrokeType (std::max (1.0f, 1.6f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // Two brushed-nickel tape guide rollers
            for (const float gxPos : { 477.0f, 644.0f })
            {
                const float rx = lt.mx (gxPos);
                const float ry = lt.my (293.0f);
                const float r1 = 9.5f * s;
                const float r2 = 6.3f * s;
                const float r3 = 2.8f * s;
                g.setColour (hardwareShadow());
                g.fillEllipse (rx - r1, ry - r1, r1 * 2.0f, r1 * 2.0f);
                g.setColour (graphiteCapHi());
                g.drawEllipse (rx - r1, ry - r1, r1 * 2.0f, r1 * 2.0f, std::max (0.7f, 1.0f * s));
                g.setColour (pureLightAnchor().interpolatedWith (colour::pianoBlack, 0.25f));
                g.fillEllipse (rx - r2, ry - r2, r2 * 2.0f, r2 * 2.0f);
                g.setColour (deepHardwareBlack());
                g.fillEllipse (rx - r3, ry - r3, r3 * 2.0f, r3 * 2.0f);
            }

            // Three magnetic head blocks (erase / record / repro)
            for (const float hxPos : { 527.0f, 561.0f, 595.0f })
            {
                const auto hb = lt.rectF (hxPos - 9.0f, 282.0f, 18.0f, 18.0f);
                drawNickelGradientRect (g, hb, std::clamp (3.0f * s, 1.5f, 5.0f));
                g.setColour (hardwareShadow());
                g.drawRoundedRectangle (hb, std::clamp (3.0f * s, 1.5f, 5.0f), std::max (0.8f, 1.0f * s));
                const auto core = lt.rectF (hxPos - 5.0f, 285.0f, 10.0f, 13.0f);
                g.setColour (graphiteCapMid());
                g.fillRoundedRectangle (core, 1.0f);
                g.setColour (toneBumpGold (false));
                g.drawLine (lt.mx (hxPos), lt.my (285.0f), lt.mx (hxPos), lt.my (298.0f), std::max (1.2f, 2.0f * s));
            }

            // Transport title
            g.setColour (pureLightAnchor().interpolatedWith (colour::warning, 0.14f));
            g.setFont (font (std::clamp (13.0f * s, 8.0f, 21.0f), Weight::semibold));
            g.drawFittedText ("MR  /  TAPE", lt.rect (492.0f, 232.0f, 136.0f, 18.0f), juce::Justification::centred, 1, 0.8f);
        }

        // 10. Static Section 04 labels, Output fader calibrated ticks, and Peak well frame
        {
            g.setColour (pal.fg);
            g.setFont (font (std::clamp (13.0f * s, 8.0f, 21.0f), Weight::semibold));
            g.drawFittedText ("Level", lt.rect (784.0f, 125.0f, 64.0f, 18.0f), juce::Justification::centred, 1, 0.8f);
            g.drawFittedText ("Peak",  lt.rect (866.0f, 125.0f, 64.0f, 18.0f), juce::Justification::centred, 1, 0.8f);

            // Calibrated +12..0..-18 dB fader ticks (31 steps = 1 dB each)
            g.setFont (monoFont (std::clamp (11.5f * s, 7.5f, 18.0f)));
            for (int i = 0; i <= 30; ++i)
            {
                const float y = lt.my (154.0f + 232.0f * static_cast<float> (i) / 30.0f);
                const bool major = (i % 3 == 0);
                g.setColour (pal.muted);
                g.drawLine (lt.mx (825.0f), y, lt.mx (major ? 833.0f : 829.0f), y, std::max (0.6f, (major ? 1.2f : 0.6f) * s));
                if (i % 6 == 0)
                {
                    const int dbVal = 12 - i;
                    const juce::String dbStr = dbVal > 0 ? ("+" + juce::String (dbVal))
                                             : (dbVal < 0 ? (utf8Minus() + juce::String (std::abs (dbVal))) : "0");
                    g.setColour (pal.fg);
                    g.drawFittedText (dbStr,
                                      juce::Rectangle<int> (juce::roundToInt (lt.mx (837.0f)), juce::roundToInt (y - 7.0f * s),
                                                            juce::roundToInt (32.0f * lt.sx), juce::roundToInt (14.0f * s)),
                                      juce::Justification::centredLeft, 1, 0.72f);
                }
            }

            // Peak meter well frame & L / R labels
            const auto peakWell = lt.rectF (875.0f, 150.0f, 46.0f, 243.0f);
            g.setColour (deepHardwareBlack());
            g.fillRoundedRectangle (peakWell, std::clamp (4.0f * s, 2.0f, 6.0f));
            g.setColour (pureLightAnchor().withAlpha (0.22f));
            g.drawRoundedRectangle (peakWell.reduced (0.5f), std::clamp (4.0f * s, 2.0f, 6.0f), std::max (0.7f, 0.9f * s));

            g.setColour (pal.muted);
            g.setFont (font (std::clamp (11.2f * s, 7.5f, 18.0f), Weight::semibold));
            g.drawFittedText ("L", lt.rect (883.0f, 396.0f, 13.0f, 16.0f), juce::Justification::centred, 1, 0.8f);
            g.drawFittedText ("R", lt.rect (900.0f, 396.0f, 13.0f, 16.0f), juce::Justification::centred, 1, 0.8f);
        }
    }

    void MrTapeView::rebuildToneCurveCache()
    {
        if (! toneCurveDirty)
            return;
        toneCurveDirty = false;

        const auto lt = computeLayout (getLocalBounds());
        const int sp = std::clamp (juce::roundToInt (cachedParams[mt::speedIndex]), 0, 2);
        const float bumpDb = cachedParams[mt::bumpIndex];
        const float rollHz = cachedParams[mt::hfRollIndex];
        const double sr = effectiveSampleRate();

        auto gx = [&] (double f) noexcept -> float
        {
            const double norm = std::clamp (std::log10 (std::max (20.0, f) / 20.0) / 3.0, 0.0, 1.0);
            return lt.mx (195.0f + 132.0f * static_cast<float> (norm));
        };
        auto gy = [&] (double db) noexcept -> float
        {
            return lt.my (155.0f - std::clamp (static_cast<float> (db), -7.0f, 7.0f) * 2.7f);
        };

        cachedToneCurvePath.clear();
        constexpr int kPoints = 141;
        for (int i = 0; i < kPoints; ++i)
        {
            const double f = 20.0 * std::pow (1000.0, static_cast<double> (i) / static_cast<double> (kPoints - 1));
            const double db = computeToneMagnitudeDb (f, sp, bumpDb, rollHz, sr);
            const float x = gx (f);
            const float y = gy (db);
            if (i == 0)
                cachedToneCurvePath.startNewSubPath (x, y);
            else
                cachedToneCurvePath.lineTo (x, y);
        }

        const double bumpF = speedHeadBumpHz (sp);
        cachedBumpDotX = gx (bumpF);
        cachedBumpDotY = gy (computeToneMagnitudeDb (bumpF, sp, bumpDb, rollHz, sr));
    }

    // =========================================================================
    // Main Paint (Static Cache + Dynamic Live Displays)
    // =========================================================================
    void MrTapeView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->paint (g, getLocalBounds(), cs, true);

        rebuildStaticPlateCache();
        rebuildToneCurveCache();

        if (cachedPlate.isValid())
            g.drawImageAt (cachedPlate, 0, 0);

        const auto lt = computeLayout (getLocalBounds());
        const float s = lt.s;
        const auto pal = makePlatePalette (isEffectiveOxideRed(), bypassed);
        const int sp = std::clamp (juce::roundToInt (cachedParams[mt::speedIndex]), 0, 2);
        const double sr = effectiveSampleRate();

        // 1. Dynamic Flux saturation readout + 23-cell segmented strip (from real tel.saturation)
        {
            const float satAmt = bypassed ? 0.0f : std::clamp (std::isfinite (tel.saturation) ? tel.saturation : 0.0f, 0.0f, 1.0f);
            g.setColour (pal.fg);
            g.setFont (monoFont (std::clamp (12.8f * s, 8.0f, 20.0f)));
            g.drawFittedText (juce::String (juce::roundToInt (satAmt * 100.0f)) + "%",
                              lt.rect (94.0f, 312.0f, 58.0f, 19.0f), juce::Justification::centredRight, 1, 0.8f);

            const auto barOuter = lt.rectF (37.0f, 335.0f, 115.0f, 10.0f);
            g.setColour (deepHardwareBlack());
            g.fillRoundedRectangle (barOuter, std::clamp (2.0f * s, 1.0f, 4.0f));
            g.setColour (pureLightAnchor().withAlpha (0.29f));
            g.drawRoundedRectangle (barOuter, std::clamp (2.0f * s, 1.0f, 4.0f), std::max (0.7f, 0.9f * s));

            const float fillW = 113.0f * satAmt * lt.sx;
            if (fillW > 0.5f)
            {
                const auto fillR = juce::Rectangle<float> (lt.mx (38.0f), lt.my (336.0f), fillW, 8.0f * lt.sy);
                juce::ColourGradient fgGrad (colour::meterLow, lt.mx (38.0f), fillR.getY(),
                                             colour::meterHigh, lt.mx (151.0f), fillR.getY(), false);
                fgGrad.addColour (0.64, colour::meterMid);
                g.setGradientFill (fgGrad);
                g.fillRoundedRectangle (fillR, 1.0f);
            }
            g.setColour (deepHardwareBlack());
            for (int k = 1; k < 23; ++k)
            {
                const float x = lt.mx (38.0f + 113.0f * static_cast<float> (k) / 23.0f);
                g.drawLine (x, lt.my (336.0f), x, lt.my (344.0f), std::max (0.7f, 1.0f * s));
            }
        }

        // 2. Tone section recessed linear filter chart (HPF + Head Bump + speed-capped HF Roll-off)
        {
            const auto outer = lt.rectF (188.0f, 126.0f, 146.0f, 68.0f);
            const auto inner = lt.rectF (191.0f, 129.0f, 140.0f, 62.0f);
            g.setColour (deepHardwareBlack());
            g.fillRoundedRectangle (outer, std::clamp (5.0f * s, 2.5f, 8.0f));
            g.setColour (pureLightAnchor().withAlpha (0.34f));
            g.drawRoundedRectangle (outer.reduced (0.5f), std::clamp (5.0f * s, 2.5f, 8.0f), std::max (0.8f, 1.0f * s));

            g.setColour (deepHardwareBlack().interpolatedWith (colour::band4, 0.06f));
            g.fillRoundedRectangle (inner, std::clamp (3.0f * s, 1.5f, 5.0f));

            auto gx = [&] (double f) noexcept -> float
            {
                return lt.mx (195.0f + 132.0f * static_cast<float> (std::log10 (f / 20.0) / 3.0));
            };
            const auto gridMinor = colour::band4.interpolatedWith (deepHardwareBlack(), 0.78f);
            const auto gridZero  = colour::band4.interpolatedWith (deepHardwareBlack(), 0.62f);
            g.setColour (gridMinor);
            for (const double fxHz : { 100.0, 1000.0, 10000.0 })
                g.drawLine (gx (fxHz), lt.my (131.0f), gx (fxHz), lt.my (175.0f), std::max (0.6f, 0.85f * s));
            for (const float gyPos : { 139.0f, 155.0f, 171.0f })
            {
                g.setColour (gyPos == 155.0f ? gridZero : gridMinor);
                g.drawLine (lt.mx (195.0f), lt.my (gyPos), lt.mx (327.0f), lt.my (gyPos), std::max (0.6f, 0.9f * s));
            }

            toneSpectrum.paint (g, juce::Rectangle<float>::leftTopRightBottom (lt.mx (195.0f), lt.my (131.0f), lt.mx (327.0f), lt.my (175.0f)),
                                gx, toneCurveCyan (bypassed), std::max (0.6f, 0.8f * s));

            g.setColour (toneCurveCyan (bypassed));
            g.strokePath (cachedToneCurvePath,
                          juce::PathStrokeType (std::max (1.2f, 1.65f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            const float dotR = std::max (2.0f, 3.2f * s);
            g.setColour (toneBumpGold (bypassed));
            g.fillEllipse (cachedBumpDotX - dotR, cachedBumpDotY - dotR, dotR * 2.0f, dotR * 2.0f);
            g.setColour (deepHardwareBlack());
            g.drawEllipse (cachedBumpDotX - dotR, cachedBumpDotY - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.7f, 1.0f * s));

            // Bottom Tone chart readouts: left bump Hz, right effective cutoff (or Open)
            g.setFont (font (std::clamp (11.0f * s, 7.5f, 18.0f), Weight::semibold));
            g.setColour (toneBumpGold (bypassed));
            g.drawFittedText (juce::String (juce::roundToInt (speedHeadBumpHz (sp))) + " Hz",
                              lt.rect (195.0f, 175.0f, 60.0f, 15.0f), juce::Justification::centredLeft, 1, 0.78f);
            g.setColour (toneCurveCyan (bypassed));
            g.drawFittedText (formatEffectiveCutoff (sp, cachedParams[mt::hfRollIndex], sr),
                              lt.rect (255.0f, 175.0f, 72.0f, 15.0f), juce::Justification::centredRight, 1, 0.78f);
        }

        // 3. Section 03 calibration label (honestly indicates when live insert stereo tap is unavailable)
        if (! lt.compact)
        {
            g.setColour (pal.muted);
            g.setFont (monoFont (std::clamp (11.2f * s, 7.5f, 18.0f)));
            const juce::String calTxt = meterTel.available
                ? ("0 VU = " + utf8Minus() + "18 dBFS")
                : "No insert tap";
            g.drawFittedText (calTxt, lt.rect (525.0f, 92.0f, 138.0f, 18.0f), juce::Justification::centredRight, 1, 0.75f);
        }

        // 4. Dual calibrated VU needles (real stereo In/Out audio only; rest at -53 deg when bypassed/silent/unavailable)
        for (int j = 0; j < 2; ++j)
        {
            const float cx = lt.mx (j == 0 ? 460.0f : 661.0f);
            const float cy = lt.my (206.0f);
            const auto paperClip = lt.rectF (j == 0 ? 369.0f : 570.0f, 131.0f, 182.0f, 80.0f);

            float vuLin = 0.0f;
            if (! bypassed && meterTel.available)
                vuLin = (vuMonitor == 0) ? (j == 0 ? meterTel.inVuL : meterTel.inVuR)
                                         : (j == 0 ? meterTel.outVuL : meterTel.outVuR);
            const float deg = vuLinearToAngleDeg (vuLin);
            const float rad = deg * kDegToRad;

            g.saveState();
            g.reduceClipRegion (paperClip.toNearestInt());

            const auto tip    = polarPoint (cx, cy, 63.0f * s, deg);
            const auto baseL  = juce::Point<float> (cx - 1.35f * s * std::cos (rad), cy - 1.35f * s * std::sin (rad));
            const auto baseR  = juce::Point<float> (cx + 1.35f * s * std::cos (rad), cy + 1.35f * s * std::sin (rad));
            const auto tipL   = juce::Point<float> (tip.x - 0.40f * s * std::cos (rad), tip.y - 0.40f * s * std::sin (rad));
            const auto tipR   = juce::Point<float> (tip.x + 0.40f * s * std::cos (rad), tip.y + 0.40f * s * std::sin (rad));

            // Soft needle shadow
            g.setColour (vuInkBrown().withAlpha (0.28f));
            g.drawLine (cx + 1.2f * s, cy, tip.x + 1.2f * s, tip.y, std::max (1.2f, 2.0f * s));

            // Crisp tapered black needle
            juce::Path needle;
            needle.startNewSubPath (baseL);
            needle.lineTo (tipL);
            needle.lineTo (tipR);
            needle.lineTo (baseR);
            needle.closeSubPath();
            g.setColour (deepHardwareBlack());
            g.fillPath (needle);

            // Pivot boss & brass pin
            const float pivR = 4.3f * s;
            const float pinR = 1.6f * s;
            g.setColour (vuInkBrown());
            g.fillEllipse (cx - pivR, cy - pivR, pivR * 2.0f, pivR * 2.0f);
            g.setColour (toneBumpGold (bypassed).darker (0.25f));
            g.fillEllipse (cx - pinR, cy - pinR, pinR * 2.0f, pinR * 2.0f);
            g.restoreState();
        }

        // 5. Transport IPS readout & twin brushed-aluminum 3-spoke NAB reels driven by real tel.reelAngle
        {
            g.setColour (toneBumpGold (bypassed));
            g.setFont (monoFont (std::clamp (14.0f * s, 8.5f, 22.0f)));
            g.drawFittedText (formatParamValue (mt::speedIndex, cachedParams[mt::speedIndex]),
                              lt.rect (498.0f, 252.0f, 124.0f, 20.0f), juce::Justification::centred, 1, 0.8f);

            const float baseAngleDeg = tel.reelAngle * (180.0f / kPiF);
            const auto alumHi  = pureLightAnchor().interpolatedWith (colour::warning, 0.05f);
            const auto alumMid = colour::pianoWhite.interpolatedWith (colour::pianoBlack, 0.30f);
            const auto alumLo  = colour::pianoWhite.interpolatedWith (colour::pianoBlack, 0.50f);

            for (int j = 0; j < 2; ++j)
            {
                const float rx = lt.mx (j == 0 ? 422.0f : 699.0f);
                const float ry = lt.my (267.5f);
                const float rOuter = 39.0f * s;
                const float rPack  = 36.0f * s;
                const float rHub   = 13.0f * s;
                const float rCap   = 9.8f * s;
                const float rSpin  = 3.3f * s;

                // Drop shadow + brushed outer rim + dark tape pack with concentric oxide turns
                g.setColour (hardwareShadow());
                g.fillEllipse (rx - 41.0f * s, ry + 2.0f * s - 41.0f * s, 82.0f * s, 82.0f * s);
                g.setColour (alumMid);
                g.fillEllipse (rx - rOuter, ry - rOuter, rOuter * 2.0f, rOuter * 2.0f);
                g.setColour (alumHi);
                g.drawEllipse (rx - rOuter, ry - rOuter, rOuter * 2.0f, rOuter * 2.0f, std::max (0.7f, 0.9f * s));
                g.setColour (oxidePackBrown (true).darker (0.35f));
                g.fillEllipse (rx - rPack, ry - rPack, rPack * 2.0f, rPack * 2.0f);
                for (int n = 0; n < 9; ++n)
                {
                    const float rr = (14.0f + static_cast<float> (n) * 2.4f) * s;
                    g.setColour (oxidePackBrown ((n % 2) != 0));
                    g.drawEllipse (rx - rr, ry - rr, rr * 2.0f, rr * 2.0f, std::max (0.6f, 1.05f * s));
                }

                // Rotating 3 flared aluminum spokes + flange punch holes + hub screws
                const float spoolDeg = baseAngleDeg + static_cast<float> (j) * 42.0f;
                juce::ColourGradient spokeGrad (alumMid, rx - rPack, ry - rPack, alumLo, rx + rPack, ry + rPack, false);
                spokeGrad.addColour (0.28, alumHi);
                spokeGrad.addColour (0.62, alumMid);

                for (int k = 0; k < 3; ++k)
                {
                    const float ang = spoolDeg + static_cast<float> (k) * 120.0f;
                    const auto pA = polarPoint (rx, ry, 11.0f * s, ang - 31.0f);
                    const auto pB = polarPoint (rx, ry, 36.6f * s, ang - 12.0f);
                    const auto pC = polarPoint (rx, ry, 36.6f * s, ang + 12.0f);
                    const auto pD = polarPoint (rx, ry, 11.0f * s, ang + 31.0f);

                    juce::Path spoke;
                    spoke.startNewSubPath (pA);
                    spoke.lineTo (pB);
                    spoke.addCentredArc (rx, ry, 36.6f * s, 36.6f * s, 0.0f,
                                         (ang - 12.0f) * kDegToRad, (ang + 12.0f) * kDegToRad, false);
                    spoke.lineTo (pD);
                    spoke.closeSubPath();

                    g.setGradientFill (spokeGrad);
                    g.fillPath (spoke);
                    g.setColour (vuInkBrown());
                    g.strokePath (spoke, juce::PathStrokeType (std::max (0.7f, 1.1f * s)));

                    const auto hole = polarPoint (rx, ry, 26.0f * s, ang);
                    const float hr = 2.6f * s;
                    g.setColour (deepHardwareBlack().brighter (0.05f));
                    g.fillEllipse (hole.x - hr, hole.y - hr, hr * 2.0f, hr * 2.0f);
                    g.setColour (alumHi.withAlpha (0.85f));
                    g.drawEllipse (hole.x - hr, hole.y - hr, hr * 2.0f, hr * 2.0f, std::max (0.5f, 0.75f * s));
                }

                // Inner hub + 3 rotating flange pins + stationary spindle cap
                g.setGradientFill (spokeGrad);
                g.fillEllipse (rx - rHub, ry - rHub, rHub * 2.0f, rHub * 2.0f);
                g.setColour (vuInkBrown());
                g.drawEllipse (rx - rHub, ry - rHub, rHub * 2.0f, rHub * 2.0f, std::max (0.7f, 1.0f * s));
                g.setColour (graphiteCapMid());
                g.fillEllipse (rx - rCap, ry - rCap, rCap * 2.0f, rCap * 2.0f);
                g.setColour (hardwareShadow());
                g.drawEllipse (rx - rCap, ry - rCap, rCap * 2.0f, rCap * 2.0f, std::max (0.7f, 0.95f * s));

                g.setColour (alumHi);
                for (int k = 0; k < 3; ++k)
                {
                    const auto pin = polarPoint (rx, ry, 6.0f * s, spoolDeg + static_cast<float> (k) * 120.0f);
                    const float pr = 1.45f * s;
                    g.fillEllipse (pin.x - pr, pin.y - pr, pr * 2.0f, pr * 2.0f);
                }

                g.setColour (alumHi);
                g.fillEllipse (rx - rSpin, ry - rSpin, rSpin * 2.0f, rSpin * 2.0f);
                g.setColour (hardwareShadow());
                g.drawEllipse (rx - rSpin, ry - rSpin, rSpin * 2.0f, rSpin * 2.0f, std::max (0.7f, 0.9f * s));
            }
        }

        // 6. Post-output stereo Peak bars (ALWAYS follow Output, never switch to In!)
        {
            const float peakTopY = lt.my (154.0f);
            const float peakBotY = lt.my (386.0f);
            const float peakTotalH = std::max (16.0f, peakBotY - peakTopY);
            const float zeroDbY = lt.my (196.2f); // 0 dBFS = +12 down to -54 (54/66 from bottom)

            for (int j = 0; j < 2; ++j)
            {
                const float x = lt.mx (j == 0 ? 883.0f : 900.0f);
                const float barW = 13.0f * lt.sx;
                const auto trackR = juce::Rectangle<float> (x, peakTopY, barW, peakTotalH);

                // Unlit segmented track
                g.setColour (deepHardwareBlack().interpolatedWith (colour::meterLow, 0.12f));
                g.fillRoundedRectangle (trackR, 2.0f);

                const float pkLin = (! bypassed && meterTel.available)
                    ? (j == 0 ? meterTel.outPeakL : meterTel.outPeakR)
                    : 0.0f;
                const float norm = peakLinearToBarNorm (pkLin);
                const float litH = peakTotalH * norm;
                if (litH > 0.5f)
                {
                    juce::ColourGradient grad (colour::danger, x, peakTopY, colour::meterLow.darker (0.18f), x, peakBotY, false);
                    grad.addColour (0.12, colour::meterMid);
                    grad.addColour (0.29, colour::meterLow);
                    g.setGradientFill (grad);
                    g.fillRoundedRectangle (juce::Rectangle<float> (x, peakBotY - litH, barW, litH), 1.0f);
                }

                // 58 crisp horizontal segment dividers
                g.setColour (deepHardwareBlack());
                for (int k = 1; k < 58; ++k)
                {
                    const float segY = peakTopY + peakTotalH * static_cast<float> (k) / 58.0f;
                    g.drawLine (x, segY, x + barW, segY, std::max (0.8f, 1.3f * lt.sy));
                }

                // Red 0 dBFS calibration marker
                g.setColour (colour::danger);
                g.drawLine (x - 1.0f * lt.sx, zeroDbY, x + barW + 1.0f * lt.sx, zeroDbY, std::max (1.0f, 1.4f * s));
            }
        }

        // 7. Footer processing status badge ("4x OS . 16 samples" or "Bypassed", hidden below 70%)
        if (! lt.compact)
        {
            const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * lt.sy));
            const int footY = getHeight() - footH - std::max (2, juce::roundToInt (6.0f * lt.sy));
            const int leftX = helpBtn != nullptr ? (helpBtn->getRight() + 8) : juce::roundToInt (615.0f * lt.sx);
            const int rightX = juce::roundToInt (774.0f * lt.sx);
            if (rightX > leftX + 36)
            {
                const juce::String statusTxt = bypassed
                    ? "Bypassed"
                    : ("4" + utf8Times() + " OS " + utf8Middot() + " 16 samples");
                g.setColour (colour::textDim);
                g.setFont (monoFont (std::clamp (12.0f * cs, 8.5f, 18.0f)));
                g.drawFittedText (statusTxt,
                                  juce::Rectangle<int> (leftX, footY, rightX - leftX, footH),
                                  juce::Justification::centredRight, 1, 0.72f);
            }
        }
    }
}
