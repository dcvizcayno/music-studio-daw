#include "MrCompressorView.h"
#include "EffectEditor.h"
#include "EffectPresetView.h"

#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <map>
#include <sstream>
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
        constexpr float kDegToRad = kPi / 180.0f;
        constexpr float kDialStartRad = -139.0f * kDegToRad;
        constexpr float kDialEndRad   =  139.0f * kDegToRad;
        constexpr float kHeaderScale  = 960.0f / 860.0f;

        // 10 rotary controls in left-to-right visual order:
        // Loudness: Gain(7), Saturation(8), Threshold(0), Knee(4), Ratio(1)
        // Envelope: Attack(2), Release(3), Sustain(9)
        // Output:   Makeup(5), Mix(6)
        constexpr std::array<int, 10> kVisualParamIdx {
            dsp::mrCompressor::inputIndex,
            dsp::mrCompressor::satIndex,
            dsp::mrCompressor::thresholdIndex,
            dsp::mrCompressor::kneeIndex,
            dsp::mrCompressor::ratioIndex,
            dsp::mrCompressor::attackIndex,
            dsp::mrCompressor::releaseIndex,
            dsp::mrCompressor::holdIndex,
            dsp::mrCompressor::makeupIndex,
            dsp::mrCompressor::mixIndex
        };

        constexpr std::array<float, 10> kDialCenterXs {
            60.0f, 151.0f, 247.0f, 338.0f, 429.0f,
            526.0f, 617.0f, 708.0f,
            806.0f, 897.0f
        };
        constexpr float kDialCenterY = 418.0f;
        constexpr float kDialRadius  = 28.0f;
        constexpr float kReadoutY    = 466.0f;
        constexpr float kReadoutW    = 80.0f;
        constexpr float kReadoutH    = 20.0f;

        constexpr std::array<const char*, 10> kDialLabelsFull {
            "Gain", "Saturation", "Threshold", "Knee", "Ratio",
            "Attack", "Release", "Sustain",
            "Makeup", "Mix"
        };
        constexpr std::array<const char*, 10> kDialLabelsCompact {
            "Gain", "Sat", "Thresh", "Knee", "Ratio",
            "Atk", "Rel", "Sust",
            "Makeup", "Mix"
        };

        constexpr std::array<const char*, 3> kShapeNames { "Natural", "Fast tail", "Slow tail" };
        constexpr std::array<const char*, 2> kModeNames  { "Comp", "Limit" };
        constexpr std::array<const char*, 3> kTraceNames { "Input", "Output", "GR" };

        // Plot bounds inside Analyzer card (12, 69, 632, 246)
        constexpr float kPlotX = 61.0f;
        constexpr float kPlotW = 555.0f;
        constexpr float kPlotY = 127.0f;
        constexpr float kPlotH = 150.0f;
        constexpr float kPlotBottom = kPlotY + kPlotH;

        // Live theme-token surface and semantic colours (zero hardcoded literals)
        [[nodiscard]] inline bool isHighContrastLook() noexcept
        {
            return currentLook().id == "high-contrast";
        }

        [[nodiscard]] inline juce::Colour cBase() noexcept   { return colour::panel; }
        [[nodiscard]] inline juce::Colour cPanel() noexcept  { return colour::raised; }
        [[nodiscard]] inline juce::Colour cRaised() noexcept { return colour::control; }
        [[nodiscard]] inline juce::Colour cDial() noexcept   { return colour::controlHover; }
        [[nodiscard]] inline juce::Colour cPlot() noexcept   { return colour::canvas; }
        [[nodiscard]] inline juce::Colour cShade() noexcept  { return colour::canvas; }
        [[nodiscard]] inline juce::Colour cHair() noexcept   { return cPanel().interpolatedWith (colour::text, 0.19f); }
        [[nodiscard]] inline juce::Colour cStroke() noexcept { return cPanel().interpolatedWith (colour::text, 0.27f); }

        [[nodiscard]] inline juce::Colour readableTone (juce::Colour c) noexcept
        {
            return c.interpolatedWith (colour::text, currentLook().dark ? 0.20f : 0.54f);
        }

        // Token-derived trace and group hues reacting cleanly across all 14 Looks + custom JSON
        [[nodiscard]] inline juce::Colour blueCol() noexcept
        {
            return currentLook().dark ? colour::band3.brighter (0.26f) : colour::band3.darker (0.28f);
        }

        [[nodiscard]] inline juce::Colour aquaCol() noexcept
        {
            const auto blend = colour::band4.interpolatedWith (colour::band5, 0.52f);
            return currentLook().dark ? blend.brighter (0.14f) : blend.darker (0.38f);
        }

        [[nodiscard]] inline juce::Colour goldCol() noexcept
        {
            return currentLook().dark ? colour::warning.brighter (0.12f) : colour::warning.darker (0.24f);
        }

        [[nodiscard]] inline juce::Colour violetCol() noexcept
        {
            return currentLook().dark ? colour::band2.brighter (0.22f) : colour::band1.darker (0.22f);
        }

        // Token-derived warm incandescent analog VU face (Mr Compero family, never hardcoded)
        [[nodiscard]] inline juce::Colour vuPaperCentre() noexcept
        {
            return colour::pianoWhite.interpolatedWith (colour::meterMid, 0.16f).brighter (0.35f);
        }

        [[nodiscard]] inline juce::Colour vuPaperMid() noexcept
        {
            return colour::pianoWhite.interpolatedWith (colour::meterMid, 0.25f).brighter (0.20f);
        }

        [[nodiscard]] inline juce::Colour vuPaperEdge() noexcept
        {
            return colour::pianoWhite.interpolatedWith (colour::warning, 0.32f).darker (0.04f);
        }

        [[nodiscard]] inline juce::Colour vuPaperInk() noexcept
        {
            return colour::onContent.interpolatedWith (colour::warning, 0.12f);
        }

        [[nodiscard]] inline juce::Colour vuPaperRed() noexcept
        {
            return colour::danger.darker (0.28f);
        }

        // Pure-ASCII UTF-8 symbol builders
        [[nodiscard]] inline juce::String utf8Minus()    { return juce::String::fromUTF8 ("\xE2\x88\x92"); }
        [[nodiscard]] inline juce::String utf8Middot()   { return juce::String::fromUTF8 (" \xC2\xB7 "); }
        [[nodiscard]] inline juce::String utf8Infinity() { return juce::String::fromUTF8 ("\xE2\x88\x9E"); }
        [[nodiscard]] inline juce::String utf8Ellipsis() { return juce::String::fromUTF8 ("\xE2\x80\xA6"); }

        enum class LocalIcon { chevronDown, waveSine, listDetails, save, infoCircle, undoArrow, redoArrow };

        void drawLocalIcon (juce::Graphics& g, LocalIcon ic, juce::Rectangle<float> box,
                            juce::Colour col, float strokeWidth = 1.8f)
        {
            juce::Path p;
            switch (ic)
            {
                case LocalIcon::chevronDown:
                    p.startNewSubPath (6.0f, 9.0f);
                    p.lineTo (12.0f, 15.0f);
                    p.lineTo (18.0f, 9.0f);
                    break;
                case LocalIcon::waveSine:
                    p.startNewSubPath (21.0f, 12.0f);
                    p.lineTo (19.0f, 12.0f);
                    p.cubicTo (18.106f, 12.0f, 17.338f, 11.143f, 17.239f, 10.0f);
                    p.cubicTo (16.943f, 6.55f, 16.49f, 4.0f, 14.49f, 4.0f);
                    p.cubicTo (12.49f, 4.0f, 11.99f, 7.582f, 11.99f, 12.0f);
                    p.cubicTo (11.99f, 16.418f, 11.49f, 20.0f, 9.49f, 20.0f);
                    p.cubicTo (7.49f, 20.0f, 7.038f, 17.453f, 6.741f, 14.0f);
                    p.cubicTo (6.641f, 12.853f, 5.874f, 12.0f, 4.978f, 12.0f);
                    p.lineTo (3.0f, 12.0f);
                    break;
                case LocalIcon::listDetails:
                    p.startNewSubPath (13.0f, 5.0f);  p.lineTo (21.0f, 5.0f);
                    p.startNewSubPath (13.0f, 9.0f);  p.lineTo (18.0f, 9.0f);
                    p.startNewSubPath (13.0f, 15.0f); p.lineTo (21.0f, 15.0f);
                    p.startNewSubPath (13.0f, 19.0f); p.lineTo (18.0f, 19.0f);
                    p.addRoundedRectangle (3.0f, 4.0f, 6.0f, 6.0f, 1.0f);
                    p.addRoundedRectangle (3.0f, 14.0f, 6.0f, 6.0f, 1.0f);
                    break;
                case LocalIcon::save:
                    p.startNewSubPath (5.0f, 3.0f);
                    p.lineTo (17.0f, 3.0f);
                    p.lineTo (21.0f, 7.0f);
                    p.lineTo (21.0f, 19.0f);
                    p.quadraticTo (21.0f, 21.0f, 19.0f, 21.0f);
                    p.lineTo (5.0f, 21.0f);
                    p.quadraticTo (3.0f, 21.0f, 3.0f, 19.0f);
                    p.lineTo (3.0f, 5.0f);
                    p.quadraticTo (3.0f, 3.0f, 5.0f, 3.0f);
                    p.closeSubPath();
                    p.startNewSubPath (8.0f, 3.0f);  p.lineTo (8.0f, 9.0f);  p.lineTo (16.0f, 9.0f);  p.lineTo (16.0f, 3.0f);
                    p.startNewSubPath (7.0f, 21.0f); p.lineTo (7.0f, 13.0f); p.lineTo (17.0f, 13.0f); p.lineTo (17.0f, 21.0f);
                    break;
                case LocalIcon::infoCircle:
                    p.addEllipse (3.0f, 3.0f, 18.0f, 18.0f);
                    p.startNewSubPath (12.0f, 9.0f); p.lineTo (12.01f, 9.0f);
                    p.startNewSubPath (11.0f, 12.0f); p.lineTo (12.0f, 12.0f); p.lineTo (12.0f, 16.0f); p.lineTo (13.0f, 16.0f);
                    break;
                case LocalIcon::undoArrow:
                    p.startNewSubPath (5.0f, 10.0f); p.lineTo (11.0f, 4.0f);
                    p.startNewSubPath (5.0f, 10.0f); p.lineTo (11.0f, 16.0f);
                    p.startNewSubPath (5.0f, 10.0f); p.lineTo (14.0f, 10.0f);
                    p.quadraticTo (20.0f, 10.0f, 20.0f, 17.0f);
                    break;
                case LocalIcon::redoArrow:
                    p.startNewSubPath (19.0f, 10.0f); p.lineTo (13.0f, 4.0f);
                    p.startNewSubPath (19.0f, 10.0f); p.lineTo (13.0f, 16.0f);
                    p.startNewSubPath (19.0f, 10.0f); p.lineTo (10.0f, 10.0f);
                    p.quadraticTo (4.0f, 10.0f, 4.0f, 17.0f);
                    break;
            }
            const float side = std::min (box.getWidth(), box.getHeight());
            const float scale = side / 24.0f;
            const auto tx = juce::AffineTransform::scale (scale)
                                .translated (box.getCentreX() - 12.0f * scale, box.getCentreY() - 12.0f * scale);
            p.applyTransform (tx);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (std::max (0.9f, strokeWidth * scale),
                                                   juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
        }

        [[nodiscard]] float readParamValue (const model::Effect& e, const char* id, float fallback)
        {
            if (const auto it = e.params.find (id); it != e.params.end())
                return it->second;
            return fallback;
        }

        [[nodiscard]] bool paramsMatchValues (const model::Effect& e, const std::vector<float>& values)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
            for (size_t i = 0; i < specs.size() && i < values.size(); ++i)
            {
                const float now = readParamValue (e, specs[i].id, specs[i].defaultValue);
                const float tol = 0.002f * std::max (1.0f, std::fabs (values[i]));
                if (std::fabs (now - values[i]) > tol)
                    return false;
            }
            return true;
        }

        [[nodiscard]] bool paramsMatchDefaults (const model::Effect& e)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
            for (const auto& sp : specs)
            {
                const float now = readParamValue (e, sp.id, sp.defaultValue);
                const float tol = 0.002f * std::max (1.0f, std::fabs (sp.defaultValue));
                if (std::fabs (now - sp.defaultValue) > tol)
                    return false;
            }
            return true;
        }

        [[nodiscard]] float paramNormalized (const dsp::ParamSpec& sp, double val) noexcept
        {
            const double clamped = juce::jlimit (static_cast<double> (sp.min), static_cast<double> (sp.max), val);
            if (sp.max <= sp.min)
                return 0.0f;
            if (sp.logarithmic && sp.min > 0.0f)
            {
                const double logMin = std::log (static_cast<double> (sp.min));
                const double logMax = std::log (static_cast<double> (sp.max));
                return static_cast<float> (juce::jlimit (0.0, 1.0, (std::log (clamped) - logMin) / (logMax - logMin)));
            }
            return static_cast<float> (juce::jlimit (0.0, 1.0, (clamped - sp.min) / (sp.max - sp.min)));
        }

        [[nodiscard]] double paramFromNormalized (const dsp::ParamSpec& sp, double norm) noexcept
        {
            const double t = juce::jlimit (0.0, 1.0, norm);
            if (sp.logarithmic && sp.min > 0.0f)
            {
                const double logMin = std::log (static_cast<double> (sp.min));
                const double logMax = std::log (static_cast<double> (sp.max));
                return std::exp (logMin + t * (logMax - logMin));
            }
            return static_cast<double> (sp.min) + t * static_cast<double> (sp.max - sp.min);
        }

        [[nodiscard]] double paramKeyboardStep (int paramIndex, bool fine) noexcept
        {
            if (paramIndex == dsp::mrCompressor::mixIndex || paramIndex == dsp::mrCompressor::satIndex)
                return fine ? 0.001 : 0.01;
            if (paramIndex == dsp::mrCompressor::limitIndex || paramIndex == dsp::mrCompressor::shapeIndex)
                return 1.0;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::compressor)[static_cast<size_t> (paramIndex)];
            if (std::string_view (sp.unit) == "ms")
                return fine ? 0.1 : 1.0;
            if (std::string_view (sp.unit) == ":1")
                return fine ? 0.1 : 0.5;
            return fine ? 0.1 : 0.5;
        }

        [[nodiscard]] bool parseCompressorParamText (int paramIndex, const juce::String& raw, double& outVal)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
            if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
                return false;
            const auto& sp = specs[static_cast<size_t> (paramIndex)];

            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            if (s.isEmpty())
                return false;

            if (paramIndex == dsp::mrCompressor::limitIndex)
            {
                if (s == "limit" || s == "1" || s == "on" || s == "true")
                {
                    outVal = 1.0;
                    return true;
                }
                if (s == "comp" || s == "0" || s == "off" || s == "false")
                {
                    outVal = 0.0;
                    return true;
                }
                return false;
            }
            if (paramIndex == dsp::mrCompressor::shapeIndex)
            {
                if (s == "natural" || s == "0") { outVal = 0.0; return true; }
                if (s == "fast" || s == "fast tail" || s == "1") { outVal = 1.0; return true; }
                if (s == "slow" || s == "slow tail" || s == "2") { outVal = 2.0; return true; }
                return false;
            }

            const std::string_view unit (sp.unit);
            bool isSec = false;
            if (unit == "ms")
            {
                if (s.endsWith ("ms"))
                    s = s.dropLastCharacters (2).trim();
                else if (s.endsWith ("s"))
                {
                    isSec = true;
                    s = s.dropLastCharacters (1).trim();
                }
            }
            if (unit == ":1")
            {
                const int colon = s.indexOf (":");
                if (colon > 0)
                    s = s.substring (0, colon).trim();
            }

            s = s.replace ("db", "").replace ("%", "").replace ("+", "").trim();
            if (s.isEmpty())
                return false;

            char* endPtr = nullptr;
            const std::string utf = s.toStdString();
            const double parsed = std::strtod (utf.c_str(), &endPtr);
            if (endPtr == utf.c_str() || ! std::isfinite (parsed))
                return false;
            while (*endPtr == ' ' || *endPtr == '\t')
                ++endPtr;
            if (*endPtr != '\0')
                return false;

            double v = parsed;
            if (paramIndex == dsp::mrCompressor::mixIndex || paramIndex == dsp::mrCompressor::satIndex)
                v = parsed * 0.01;
            else if (unit == "ms" && isSec)
                v = parsed * 1000.0;

            outVal = juce::jlimit (static_cast<double> (sp.min), static_cast<double> (sp.max), v);
            return true;
        }

        // Plot coordinate helpers in logical 960 x 548 space
        [[nodiscard]] inline float dbToPlotY (float db) noexcept
        {
            const float c = std::clamp (std::isfinite (db) ? db : -60.0f, -60.0f, 0.0f);
            return kPlotY - c * (kPlotH / 60.0f);
        }

        [[nodiscard]] inline float dbToPlotX (float db) noexcept
        {
            const float c = std::clamp (std::isfinite (db) ? db : -60.0f, -60.0f, 0.0f);
            return kPlotX + (c + 60.0f) * (kPlotW / 60.0f);
        }

        // Elliptical arc point for Mr Compero-style analog VU meter (horizontal stretch 1.78)
        [[nodiscard]] inline juce::Point<float> vuArcPoint (float cx, float cy, float r, float angRad) noexcept
        {
            return { cx + 1.78f * r * std::sin (angRad), cy - r * std::cos (angRad) };
        }

        void addVuEllipticalArc (juce::Path& p, float cx, float cy, float r,
                                 float aStartRad, float aEndRad, int segments = 40)
        {
            for (int i = 0; i <= segments; ++i)
            {
                const float t = static_cast<float> (i) / static_cast<float> (segments);
                const float a = aStartRad + t * (aEndRad - aStartRad);
                const auto pt = vuArcPoint (cx, cy, r, a);
                if (i == 0) p.startNewSubPath (pt);
                else        p.lineTo (pt);
            }
        }
    }

    // =========================================================================================
    // Pure static calibration & formatting helpers
    // =========================================================================================
    float MrCompressorView::grDbToNeedleAngleRad (float grDb) noexcept
    {
        const float clamped = std::clamp (std::isfinite (grDb) ? grDb : 0.0f, -20.0f, 0.0f);
        return -0.68f + 1.10f * (1.0f - std::pow (-clamped / 20.0f, 0.68f));
    }

    juce::String MrCompressorView::formatGainReduction (float grDb) noexcept
    {
        if (! std::isfinite (grDb) || grDb > -0.05f)
            return "0.0 dB";
        return juce::String (grDb, 1) + " dB";
    }

    juce::String MrCompressorView::formatOutputPeak (float peakDb) noexcept
    {
        if (! std::isfinite (peakDb) || peakDb < -100.0f)
            return utf8Minus() + utf8Infinity() + " dB";
        const juce::String prefix = peakDb > 0.05f ? "+" : "";
        return prefix + juce::String (peakDb, 1) + " dB";
    }

    juce::String MrCompressorView::formatParamValue (int paramIndex, double val, bool limitMode)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return {};

        if (paramIndex == dsp::mrCompressor::ratioIndex && limitMode)
            return utf8Infinity() + " : 1";

        if (paramIndex == dsp::mrCompressor::limitIndex)
            return val >= 0.5 ? kModeNames[1] : kModeNames[0];

        if (paramIndex == dsp::mrCompressor::shapeIndex)
        {
            const int idx = std::clamp (juce::roundToInt (val), 0, 2);
            return kShapeNames[static_cast<size_t> (idx)];
        }

        if (paramIndex == dsp::mrCompressor::mixIndex || paramIndex == dsp::mrCompressor::satIndex)
        {
            const double pct = std::round (val * 1000.0) * 0.1;
            const bool isWhole = std::fabs (pct - std::round (pct)) < 0.05;
            return (isWhole ? juce::String (juce::roundToInt (pct)) : juce::String (pct, 1)) + "%";
        }

        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        const std::string_view unit (sp.unit);
        if (unit == ":1")
            return juce::String (val, 1) + ":1";

        if (unit == "ms")
        {
            const double r1 = std::round (val * 10.0) * 0.1;
            const bool whole = std::fabs (r1 - std::round (r1)) < 0.05;
            return (whole ? juce::String (juce::roundToInt (r1)) : juce::String (r1, 1)) + " ms";
        }

        if (unit == "dB")
        {
            double rounded = std::round (val * 10.0) * 0.1;
            if (std::fabs (rounded) < 0.05)
                rounded = 0.0;
            const bool wantPlus = (paramIndex != dsp::mrCompressor::kneeIndex) && (rounded > 0.0);
            return (wantPlus ? "+" : "") + juce::String (rounded, 1) + " dB";
        }

        return juce::String (val, 1);
    }

    // =========================================================================================
    // Inner Interactive Controls
    // =========================================================================================
    struct MrCompressorView::ActionButton final : public juce::Component, public juce::SettableTooltipClient
    {
        ActionButton (MrCompressorView& o, juce::String accessibleTitle, juce::String tip)
            : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle (std::move (accessibleTitle));
            setTooltip (std::move (tip));
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setRepaintsOnMouseActivity (true);
        }

        std::function<void()> onClick;

        void paint (juce::Graphics& g) override
        {
            if (! isEnabled())
                return;
            const auto r = getLocalBounds().toFloat();
            const float rad = std::min (7.0f, r.getHeight() * 0.28f);
            if (hovered || pressed)
            {
                g.setColour (colour::accent.withAlpha (pressed ? 0.16f : 0.09f));
                g.fillRoundedRectangle (r, rad);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (1.0f), rad, 1.8f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override  { hovered = false; pressed = false; repaint(); }
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! isEnabled() || e.mods.isPopupMenu())
                return;
            grabKeyboardFocus();
            pressed = true;
            repaint();
        }
        void mouseUp (const juce::MouseEvent& e) override
        {
            const bool fire = pressed && isEnabled() && getLocalBounds().contains (e.getPosition());
            pressed = false;
            repaint();
            if (fire && onClick)
                onClick();
        }
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (! isEnabled())
                return false;
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (onClick)
                    onClick();
                return true;
            }
            return false;
        }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override   { repaint(); }

        MrCompressorView& owner;
        bool hovered = false;
        bool pressed = false;
    };

    struct MrCompressorView::ToggleSwitch final : public juce::Component, public juce::SettableTooltipClient
    {
        ToggleSwitch (MrCompressorView& o, juce::String accessibleTitle, juce::String tip)
            : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle (std::move (accessibleTitle));
            setTooltip (std::move (tip));
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setRepaintsOnMouseActivity (true);
        }

        std::function<void()> onToggle;

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float rad = std::min (10.0f, r.getHeight() * 0.45f);
            if (hovered)
            {
                g.setColour (colour::accent.withAlpha (0.09f));
                g.fillRoundedRectangle (r, rad);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (1.0f), rad, 1.8f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override  { hovered = false; repaint(); }
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            if (getLocalBounds().contains (e.getPosition()) && onToggle)
            {
                grabKeyboardFocus();
                onToggle();
            }
        }
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (onToggle)
                    onToggle();
                return true;
            }
            return false;
        }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override   { repaint(); }

        MrCompressorView& owner;
        bool hovered = false;
    };

    struct MrCompressorView::SegmentedPair final : public juce::Component, public juce::SettableTooltipClient
    {
        SegmentedPair (MrCompressorView& o, juce::String accessibleTitle, juce::String tip)
            : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle (std::move (accessibleTitle));
            setTooltip (std::move (tip));
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setRepaintsOnMouseActivity (true);
        }

        void setSelected (int idx) noexcept { selected = (idx == 0 ? 0 : 1); }

        std::function<void (int)> onSelect;

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            if (hovered)
            {
                g.setColour (colour::accent.withAlpha (0.09f));
                g.fillRoundedRectangle (r, 6.0f);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (1.0f), 6.0f, 1.8f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override  { hovered = false; repaint(); }
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            grabKeyboardFocus();
            const int chosen = (e.position.x < static_cast<float> (getWidth()) * 0.5f) ? 0 : 1;
            if (onSelect)
                onSelect (chosen);
        }
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey || k == juce::KeyPress::homeKey)
            {
                if (onSelect) onSelect (0);
                return true;
            }
            if (k == juce::KeyPress::rightKey || k == juce::KeyPress::endKey)
            {
                if (onSelect) onSelect (1);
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
        void focusLost (FocusChangeType) override   { repaint(); }

        MrCompressorView& owner;
        int selected = 0;
        bool hovered = false;
    };

    // =========================================================================================
    // Cached Metallic Layered Dial Control (r = 28 logical, 32 ticks / 8 compact)
    // =========================================================================================
    struct MrCompressorView::DialControl final : public juce::Component, public juce::SettableTooltipClient
    {
        DialControl (MrCompressorView& o, int pIdx)
            : owner (o), paramIndex (pIdx)
        {
            const auto& sp = dsp::paramSpecs (dsp::EffectType::compressor)[static_cast<size_t> (pIdx)];
            value = sp.defaultValue;
            setWantsKeyboardFocus (true);
            setTitle (sp.name);
            setTooltip (juce::String (sp.name) + " - drag vertically, Shift for fine adjust, double-click to reset, Enter to type");
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            setRepaintsOnMouseActivity (true);
        }

        [[nodiscard]] double getValue() const noexcept { return value; }
        [[nodiscard]] bool isDragging() const noexcept { return dragging; }

        void setValue (double v, bool notify = false)
        {
            const auto& sp = dsp::paramSpecs (dsp::EffectType::compressor)[static_cast<size_t> (paramIndex)];
            const double clamped = juce::jlimit (static_cast<double> (sp.min), static_cast<double> (sp.max),
                                                 std::isfinite (v) ? v : static_cast<double> (sp.defaultValue));
            if (std::fabs (clamped - value) <= 1.0e-7 && ! notify)
                return;
            value = clamped;
            repaint();
            if (notify && onValueChange)
                onValueChange (value);
        }

        void setVisualState (juce::Colour col, bool en, bool interactive)
        {
            if (accentCol != col || dialEnabled != en || dialInteractive != interactive)
            {
                accentCol = col;
                dialEnabled = en;
                dialInteractive = interactive;
                setMouseCursor (interactive ? juce::MouseCursor::UpDownResizeCursor
                                            : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void ensureStaticDialCached (int sidePx, float backingScale, bool small) const
        {
            auto& cache = owner.dialCache;
            if (cache.image.isValid() && cache.sizePx == sidePx
                && std::fabs (cache.backingScale - backingScale) < 0.01f
                && cache.small == small && cache.lookGen == owner.lookGeneration)
                return;

            const int imgW = std::max (8, juce::roundToInt (static_cast<float> (sidePx) * backingScale));
            cache.image = juce::Image (juce::Image::ARGB, imgW, imgW, true);
            cache.sizePx = sidePx;
            cache.backingScale = backingScale;
            cache.small = small;
            cache.lookGen = owner.lookGeneration;

            juce::Graphics g (cache.image);
            g.addTransform (juce::AffineTransform::scale (backingScale));

            const float side = static_cast<float> (sidePx);
            const float s = owner.currentScale();
            const float r = kDialRadius * s;
            const juce::Point<float> c (side * 0.5f, side * 0.5f);

            const auto panelCol = cPanel();
            const auto dialCol  = cDial();
            const auto shadeCol = cShade();
            const auto txtCol   = colour::text;
            const auto subCol   = colour::textDim;
            const bool dark     = currentLook().dark;

            // 1. Perimeter radial ticks (32 intervals at >=70%, 8 when compact)
            const int count = small ? 8 : 32;
            const auto minorCol = panelCol.interpolatedWith (txtCol, 0.34f);
            for (int k = 0; k <= count; ++k)
            {
                const bool major = small || (k % 4 == 0);
                const float frac = static_cast<float> (k) / static_cast<float> (count);
                const float a = kDialStartRad + frac * (kDialEndRad - kDialStartRad);
                const float rIn  = r + 3.5f * s;
                const float rOut = r + (major ? 6.8f : 4.8f) * s;
                g.setColour (major ? subCol : minorCol);
                g.drawLine ({ c.getPointOnCircumference (rIn, a), c.getPointOnCircumference (rOut, a) },
                            std::max (0.65f, (major ? 1.2f : 0.8f) * s));
            }

            // 2. 278-degree background track arc
            {
                juce::Path track;
                track.addCentredArc (c.x, c.y, r, r, 0.0f, kDialStartRad, kDialEndRad, true);
                g.setColour (panelCol.interpolatedWith (txtCol, 0.24f));
                g.strokePath (track, juce::PathStrokeType (std::max (1.6f, 2.9f * s),
                                                           juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
            }

            // 3. Cast shadow, alloy bevel, radial dome face, concentric finish rings
            {
                const float shR = r * 0.98f;
                const auto shC = c.translated (0.0f, 2.5f * s);
                juce::ColourGradient shGrad (shadeCol.withAlpha (dark ? 0.90f : 0.28f), shC.x, shC.y,
                                             shadeCol.withAlpha (0.0f), shC.x + shR, shC.y, true);
                shGrad.addColour (0.5, shadeCol.withAlpha (dark ? 0.60f : 0.16f));
                g.setGradientFill (shGrad);
                g.fillEllipse (juce::Rectangle<float> (shR * 2.0f, shR * 2.0f).withCentre (shC));
            }
            {
                const float rOuter = r * 0.90f;
                g.setColour (shadeCol);
                g.fillEllipse (juce::Rectangle<float> (rOuter * 2.0f, rOuter * 2.0f).withCentre (c));

                const float rAlloy = r * 0.86f;
                juce::ColourGradient alloyGrad (dialCol.interpolatedWith (txtCol, dark ? 0.65f : 0.35f), c.x, c.y - rAlloy,
                                                dialCol.interpolatedWith (txtCol, 0.34f), c.x, c.y + rAlloy, false);
                alloyGrad.addColour (0.33, dialCol.interpolatedWith (txtCol, 0.22f));
                alloyGrad.addColour (0.67, shadeCol);
                g.setGradientFill (alloyGrad);
                g.fillEllipse (juce::Rectangle<float> (rAlloy * 2.0f, rAlloy * 2.0f).withCentre (c));

                const float rMid = r * 0.80f;
                g.setColour (dialCol);
                g.fillEllipse (juce::Rectangle<float> (rMid * 2.0f, rMid * 2.0f).withCentre (c));

                const float rFace = r * 0.75f;
                juce::ColourGradient faceGrad (dialCol.brighter (dark ? 0.22f : 0.36f),
                                               c.x - rFace * 0.04f, c.y - rFace * 0.44f,
                                               dialCol.interpolatedWith (shadeCol, dark ? 0.45f : 0.20f),
                                               c.x + rFace * 0.65f, c.y + rFace * 0.70f, true);
                faceGrad.addColour (0.50, dialCol);
                g.setGradientFill (faceGrad);
                g.fillEllipse (juce::Rectangle<float> (rFace * 2.0f, rFace * 2.0f).withCentre (c));
                g.setColour (shadeCol);
                g.drawEllipse (juce::Rectangle<float> (rFace * 2.0f, rFace * 2.0f).withCentre (c), std::max (0.6f, 0.7f * s));

                const float rRim = r * 0.70f;
                g.setColour (dialCol.interpolatedWith (txtCol, 0.14f));
                g.drawEllipse (juce::Rectangle<float> (rRim * 2.0f, rRim * 2.0f).withCentre (c), std::max (0.5f, 0.7f * s));

                if (! small)
                {
                    g.setColour (dialCol.interpolatedWith (txtCol, 0.13f).withAlpha (0.45f));
                    for (int j = 0; j < 4; ++j)
                    {
                        const float rr = r * (0.25f + 0.088f * static_cast<float> (j));
                        g.drawEllipse (juce::Rectangle<float> (rr * 2.0f, rr * 2.0f).withCentre (c), std::max (0.25f, 0.3f * s));
                    }
                }
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto bounds = getLocalBounds().toFloat();
            const int sidePx = std::min (getWidth(), getHeight());
            const float s = owner.currentScale();
            const bool small = owner.isCompactScale();
            const float backing = static_cast<float> (g.getInternalContext().getPhysicalPixelScaleFactor());
            ensureStaticDialCached (sidePx, std::clamp (backing, 1.0f, 3.0f), small);

            const auto c = bounds.getCentre();
            const float r = kDialRadius * s;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::compressor)[static_cast<size_t> (paramIndex)];
            const float norm = paramNormalized (sp, value);
            const float angle = kDialStartRad + norm * (kDialEndRad - kDialStartRad);
            const bool bipolar = (sp.min < 0.0f && sp.max > 0.0f);
            const float zeroRad = bipolar ? (kDialStartRad + paramNormalized (sp, 0.0) * (kDialEndRad - kDialStartRad))
                                          : kDialStartRad;

            const auto activeCol = dialEnabled ? accentCol : cPanel().interpolatedWith (colour::text, 0.42f);

            const auto& cache = owner.dialCache;
            if (cache.image.isValid())
            {
                const auto dst = juce::Rectangle<float> (static_cast<float> (sidePx), static_cast<float> (sidePx)).withCentre (c);
                g.drawImage (cache.image, dst);
            }

            if (std::fabs (angle - zeroRad) > 0.008f)
            {
                juce::Path arc;
                const float a0 = std::min (zeroRad, angle);
                const float a1 = std::max (zeroRad, angle);
                arc.addCentredArc (c.x, c.y, r, r, 0.0f, a0, a1, true);
                g.setColour (activeCol);
                g.strokePath (arc, juce::PathStrokeType (std::max (1.7f, 3.0f * s),
                                                         juce::PathStrokeType::curved,
                                                         juce::PathStrokeType::rounded));
            }

            if (bipolar)
            {
                g.setColour (activeCol);
                g.drawLine ({ c.getPointOnCircumference (r + 3.4f * s, zeroRad),
                              c.getPointOnCircumference (r + 7.0f * s, zeroRad) },
                            std::max (1.1f, 1.75f * s));
            }

            {
                const auto p0 = c.getPointOnCircumference (r * 0.23f, angle);
                const auto p1 = c.getPointOnCircumference (r * 0.66f, angle);
                g.setColour (cShade());
                g.drawLine ({ p0, p1 }, std::max (1.8f, 3.3f * s));
                g.setColour (dialEnabled ? colour::text : colour::textDim);
                g.drawLine ({ p0, p1 }, std::max (1.2f, 2.3f * s));

                const auto dot = c.getPointOnCircumference (r, angle);
                const float dotR = std::max (1.5f, 2.45f * s);
                g.setColour (activeCol);
                g.fillEllipse (dot.x - dotR, dot.y - dotR, dotR * 2.0f, dotR * 2.0f);
                g.setColour (cPlot());
                g.drawEllipse (dot.x - dotR, dot.y - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.6f, 0.95f * s));
            }

            if (dialInteractive && (hasKeyboardFocus (false) || hovered || dragging))
            {
                const float focusR = r + (hasKeyboardFocus (false) ? 7.8f : 7.0f) * s;
                g.setColour (colour::accent.withAlpha (hasKeyboardFocus (false) ? 0.95f : 0.45f));
                g.drawEllipse (c.x - focusR, c.y - focusR, focusR * 2.0f, focusR * 2.0f,
                               std::max (1.2f, (hasKeyboardFocus (false) ? 1.8f : 1.3f) * s));
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override  { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override        { repaint(); }
        void focusLost (FocusChangeType) override          { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            if (! dialInteractive)
                return;
            grabKeyboardFocus();
            dragging = true;
            gestureStarted = false;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::compressor)[static_cast<size_t> (paramIndex)];
            accumulatedNorm = static_cast<double> (paramNormalized (sp, value));
            lastDragY = e.position.y;
            notifyDragOverlay (true);
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging || ! dialInteractive)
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

            const double sens = (e.mods.isShiftDown() ? 1296.0 : 162.0) * static_cast<double> (owner.currentScale());
            accumulatedNorm = juce::jlimit (0.0, 1.0, accumulatedNorm + static_cast<double> (dy) / std::max (40.0, sens));
            const auto& sp = dsp::paramSpecs (dsp::EffectType::compressor)[static_cast<size_t> (paramIndex)];
            setValue (paramFromNormalized (sp, accumulatedNorm), true);
            notifyDragOverlay (true);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (! dragging)
                return;
            dragging = false;
            if (gestureStarted && onDragEnd)
                onDragEnd();
            gestureStarted = false;
            notifyDragOverlay (false);
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() || ! dialInteractive)
                return;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::compressor)[static_cast<size_t> (paramIndex)];
            if (onDragStart) onDragStart();
            setValue (sp.defaultValue, true);
            if (onDragEnd) onDragEnd();
            notifyDragOverlay (false);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (! dialInteractive || ! hasKeyboardFocus (false) || std::fabs (wheel.deltaY) < 1.0e-5f)
                return;
            const double step = paramKeyboardStep (paramIndex, e.mods.isShiftDown()) * (wheel.deltaY > 0.0f ? 1.0 : -1.0);
            if (onDragStart) onDragStart();
            setValue (value + step, true);
            if (onDragEnd) onDragEnd();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (! dialInteractive)
                return false;
            const bool fine = k.getModifiers().isShiftDown();
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (onRequestExactEdit)
                    onRequestExactEdit();
                return true;
            }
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
            if (k == juce::KeyPress::pageUpKey)
            {
                owner.stepParamByKey (paramIndex, 10, fine);
                return true;
            }
            if (k == juce::KeyPress::pageDownKey)
            {
                owner.stepParamByKey (paramIndex, -10, fine);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                const auto& sp = dsp::paramSpecs (dsp::EffectType::compressor)[static_cast<size_t> (paramIndex)];
                if (onDragStart) onDragStart();
                setValue (sp.min, true);
                if (onDragEnd) onDragEnd();
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                const auto& sp = dsp::paramSpecs (dsp::EffectType::compressor)[static_cast<size_t> (paramIndex)];
                if (onDragStart) onDragStart();
                setValue (sp.max, true);
                if (onDragEnd) onDragEnd();
                return true;
            }
            return false;
        }

        void notifyDragOverlay (bool show)
        {
            const auto& sp = dsp::paramSpecs (dsp::EffectType::compressor)[static_cast<size_t> (paramIndex)];
            owner.showingDragTip = show;
            if (show)
            {
                owner.activeDragLabel = sp.name;
                owner.activeDragValue = MrCompressorView::formatParamValue (paramIndex, value, owner.limitMode);
                const auto centreInOwner = owner.getLocalPoint (this, getLocalBounds().getCentre()).toFloat();
                owner.activeDragAnchor = centreInOwner;
            }
            owner.repaint();
        }

        std::function<void()> onDragStart;
        std::function<void()> onDragEnd;
        std::function<void (double)> onValueChange;
        std::function<void()> onRequestExactEdit;

        MrCompressorView& owner;
        int paramIndex = 0;
        double value = 0.0;
        juce::Colour accentCol;
        bool dialEnabled = true;
        bool dialInteractive = true;
        bool hovered = false;
        bool dragging = false;
        bool gestureStarted = false;
        double accumulatedNorm = 0.0;
        float lastDragY = 0.0f;
    };

    // =========================================================================================
    // Clickable Value Readout Pill with Inline Exact Text Entry
    // =========================================================================================
    struct MrCompressorView::ValueReadout final : public juce::Component, public juce::SettableTooltipClient
    {
        ValueReadout (MrCompressorView& o, int pIdx)
            : owner (o), paramIndex (pIdx)
        {
            const auto& sp = dsp::paramSpecs (dsp::EffectType::compressor)[static_cast<size_t> (pIdx)];
            setWantsKeyboardFocus (true);
            setTitle (juce::String ("Edit ") + sp.name);
            setTooltip (juce::String ("Click or press Enter to type exact ") + sp.name + " value");
            setMouseCursor (juce::MouseCursor::IBeamCursor);
            setRepaintsOnMouseActivity (true);
        }

        void setDisplay (juce::String text, juce::Colour ink, bool interactive)
        {
            if (displayText != text || textInk != ink || editable != interactive)
            {
                displayText = std::move (text);
                textInk = ink;
                editable = interactive;
                setMouseCursor (interactive ? juce::MouseCursor::IBeamCursor : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const bool small = owner.isCompactScale();
            const float rad = std::max (2.5f, 4.5f * s);
            const bool focused = hasKeyboardFocus (false);

            g.setColour (cPlot());
            g.fillRoundedRectangle (r, rad);
            g.setColour (focused ? colour::accent : ((hovered && editable) ? cStroke() : cHair()));
            g.drawRoundedRectangle (r.reduced (0.5f), rad, focused ? 1.5f : std::max (0.8f, 1.0f * s));

            if (inlineEditor == nullptr)
            {
                const float basePt = small ? (displayText.length() > 7 ? 13.0f : 14.0f) : 12.2f;
                g.setColour (textInk);
                g.setFont (monoFont (std::max (7.5f, basePt * s)));
                g.drawText (displayText, getLocalBounds().reduced (2, 0), juce::Justification::centred, false);
            }
        }

        void resized() override
        {
            if (inlineEditor != nullptr)
                inlineEditor->setBounds (getLocalBounds());
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override  { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override        { repaint(); }
        void focusLost (FocusChangeType) override          { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() || ! editable)
                return;
            activateEditor();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (! editable)
                return false;
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                activateEditor();
                return true;
            }
            return false;
        }

        void activateEditor()
        {
            if (! editable || inlineEditor != nullptr)
                return;

            inlineEditor = std::make_unique<juce::TextEditor>();
            inlineEditor->setMultiLine (false);
            inlineEditor->setReturnKeyStartsNewLine (false);
            inlineEditor->setJustification (juce::Justification::centred);
            inlineEditor->setFont (monoFont (std::max (8.5f, 11.8f * owner.currentScale())));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, cPlot());
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
            inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
            inlineEditor->setText (displayText, false);
            inlineEditor->selectAll();

            inlineEditor->onReturnKey = [this] { commitAndClose (true); };
            inlineEditor->onEscapeKey = [this] { commitAndClose (false); };
            inlineEditor->onFocusLost = [this] { commitAndClose (true); };

            addAndMakeVisible (*inlineEditor);
            inlineEditor->setBounds (getLocalBounds());
            inlineEditor->grabKeyboardFocus();
            repaint();
        }

        void commitAndClose (bool commit)
        {
            if (closingEditor || inlineEditor == nullptr)
                return;
            closingEditor = true;
            const juce::String entered = inlineEditor->getText();
            auto oldEd = std::move (inlineEditor);
            removeChildComponent (oldEd.get());
            closingEditor = false;
            if (commit)
                (void) owner.commitValueText (paramIndex, entered);
            repaint();
        }

        MrCompressorView& owner;
        int paramIndex = 0;
        juce::String displayText;
        juce::Colour textInk;
        bool editable = true;
        bool hovered = false;
        bool closingEditor = false;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // =========================================================================================
    // Draggable Gold Threshold Line & Badge Handle inside the Analyzer Plot
    // =========================================================================================
    struct MrCompressorView::ThresholdLineHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ThresholdLineHandle (MrCompressorView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Threshold line (dBFS)");
            setTooltip ("Drag vertically to adjust Threshold (Shift for fine, double-click to edit, Arrows to nudge)");
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            setRepaintsOnMouseActivity (true);
        }

        void paint (juce::Graphics& g) override
        {
            if (hasKeyboardFocus (false))
            {
                const auto r = getLocalBounds().toFloat();
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (1.0f), 4.0f, 1.5f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            grabKeyboardFocus();
            dragging = true;
            gestureStarted = false;
            startThresholdDb = owner.paramValues[dsp::mrCompressor::thresholdIndex];
            startScreenY = e.getScreenPosition().y;
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float s = std::max (0.25f, owner.currentScale());
            const float dyScreen = static_cast<float> (startScreenY - e.getScreenPosition().y);
            if (! gestureStarted && std::fabs (dyScreen) < 2.0f)
                return;
            if (! gestureStarted)
            {
                gestureStarted = true;
                owner.beginThresholdLineDrag();
            }
            const float pxPerDb = (kPlotH / 60.0f) * s * (e.mods.isShiftDown() ? 8.0f : 1.0f);
            const float nextDb = std::clamp (startThresholdDb + dyScreen / pxPerDb, -60.0f, 0.0f);
            owner.updateThresholdLineDragDb (nextDb);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (! dragging)
                return;
            dragging = false;
            if (gestureStarted)
                owner.endThresholdLineDrag();
            gestureStarted = false;
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            // Index 2 in dials/readouts is Threshold
            if (owner.readouts[2] != nullptr)
                owner.readouts[2]->activateEditor();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (owner.dials[2] != nullptr)
                return owner.dials[2]->keyPressed (k);
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override   { repaint(); }

        MrCompressorView& owner;
        bool dragging = false;
        bool gestureStarted = false;
        float startThresholdDb = -18.0f;
        int startScreenY = 0;
    };

    // =========================================================================================
    // Aspect-Locked Corner Resize Grip (50%-200%, double-click -> 100%)
    // =========================================================================================
    struct MrCompressorView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrCompressorView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Resize interface");
            setTooltip ("Drag diagonally to resize (50%-200%), double-click for 100%");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
            setRepaintsOnMouseActivity (true);
        }

        void paint (juce::Graphics& g) override
        {
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.5f), 5.0f, 1.8f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            dragStartScreen = e.getScreenPosition();
            dragStartScale = owner.currentScale();
            owner.draggingScale = true;
            owner.liveDragScale = dragStartScale;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! owner.draggingScale)
                return;
            const auto d = e.getScreenPosition() - dragStartScreen;
            const float deltaScale = (static_cast<float> (d.x) / static_cast<float> (baseWidth)
                                    + static_cast<float> (d.y) / static_cast<float> (baseHeight)) * 0.5f;
            const float next = clampScale (dragStartScale + deltaScale);
            owner.liveDragScale = next;
            if (owner.onScaleRequested)
                owner.onScaleRequested (next);
            owner.repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            owner.draggingScale = false;
            owner.repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            owner.draggingScale = false;
            if (owner.onScaleRequested)
                owner.onScaleRequested (defaultScale);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.showScaleMenu (getScreenBounds().getCentre());
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override   { repaint(); }

        MrCompressorView& owner;
        juce::Point<int> dragStartScreen;
        float dragStartScale = 1.0f;
    };

    // =========================================================================================
    // Bounded Scrollable 12-Control Drawer Overlay
    // =========================================================================================
    struct MrCompressorView::ControlsDrawer final : public juce::Component
    {
        struct ParamRow final : public juce::Component
        {
            ParamRow (MrCompressorView& o, int pIdx, const dsp::ParamSpec& sp)
                : owner (o), paramIndex (pIdx), spec (sp), currentVal (sp.defaultValue)
            {
                if (sp.toggle)
                {
                    toggle.setTitle (sp.name);
                    toggle.onClick = [this]
                    {
                        owner.setLimitMode (toggle.getToggleState());
                    };
                    addAndMakeVisible (toggle);
                }
                else if (sp.choices != nullptr)
                {
                    combo.setTitle (sp.name);
                    const int n = dsp::choiceCount (sp);
                    for (int i = 0; i < n; ++i)
                        combo.addItem (dsp::choiceName (sp, static_cast<float> (i)), i + 1);
                    combo.onChange = [this]
                    {
                        const int sel = combo.getSelectedId() - 1;
                        if (sel >= 0)
                            owner.setReleaseShape (sel);
                    };
                    addAndMakeVisible (combo);
                }
                else
                {
                    slider.setSliderStyle (juce::Slider::LinearHorizontal);
                    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                    slider.setRange (sp.min, sp.max, 0.0);
                    slider.setDoubleClickReturnValue (true, sp.defaultValue);
                    if (sp.logarithmic && sp.min > 0.0f)
                        slider.setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (sp.min) * sp.max));
                    slider.setTitle (sp.name);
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
                        const float v = static_cast<float> (slider.getValue());
                        currentVal = v;
                        owner.edit ([id = spec.id, v] (model::Effect& e) { e.params[id] = v; }, false);
                        repaint();
                    };
                    addAndMakeVisible (slider);
                }
            }

            void setValue (float v)
            {
                currentVal = v;
                if (spec.toggle)
                    toggle.setToggleState (v >= 0.5f, juce::dontSendNotification);
                else if (spec.choices != nullptr)
                    combo.setSelectedId (std::clamp (juce::roundToInt (v), 0, std::max (0, dsp::choiceCount (spec) - 1)) + 1,
                                         juce::dontSendNotification);
                else if (! slider.isMouseButtonDown())
                    slider.setValue (v, juce::dontSendNotification);
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds();
                g.setColour (cHair());
                g.fillRect (r.getX(), r.getBottom() - 1, r.getWidth(), 1);

                auto left = r.removeFromLeft (156);
                g.setColour (colour::text);
                g.setFont (font (type::label, Weight::medium));
                g.drawText (spec.name, left.reduced (6, 0), juce::Justification::centredLeft, true);

                auto right = r.removeFromRight (96);
                g.setColour (readableTone (colour::accent));
                g.setFont (monoFont (type::caption));
                g.drawText (MrCompressorView::formatParamValue (paramIndex, currentVal,
                                                               paramIndex == dsp::mrCompressor::ratioIndex && owner.limitMode),
                            right.reduced (6, 0), juce::Justification::centredRight, true);
            }

            void resized() override
            {
                auto r = getLocalBounds();
                r.removeFromLeft (160);
                r.removeFromRight (100);
                if (spec.toggle)
                    toggle.setBounds (r.withSizeKeepingCentre (std::min (104, r.getWidth()), 24));
                else if (spec.choices != nullptr)
                    combo.setBounds (r.reduced (4, 3));
                else
                    slider.setBounds (r.reduced (4, 4));
            }

            MrCompressorView& owner;
            int paramIndex = 0;
            dsp::ParamSpec spec;
            float currentVal = 0.0f;
            juce::Slider slider;
            PillSwitch toggle { "Limit", "Comp", colour::accent };
            juce::ComboBox combo;
        };

        struct RowContainer final : public juce::Component
        {
            static constexpr int rowH = 32;
            juce::OwnedArray<ParamRow> rows;

            void layoutRows (int width)
            {
                const int w = std::max (240, width);
                int y = 0;
                for (auto* r : rows)
                {
                    r->setBounds (0, y, w, rowH);
                    y += rowH;
                }
                setSize (w, std::max (rowH, y));
            }
        };

        explicit ControlsDrawer (MrCompressorView& o)
            : owner (o), container (std::make_unique<RowContainer>())
        {
            setWantsKeyboardFocus (true);
            setTitle ("Mr Compressor - All 12 Controls");

            closeBtn.setTooltip ("Close controls drawer (Esc)");
            closeBtn.onClick = [this] { owner.setControlsDrawerOpen (false); };
            addAndMakeVisible (closeBtn);

            const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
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
                r->setValue (readParamValue (*e, r->spec.id, r->spec.defaultValue));
        }

        void syncAutomated (int ch)
        {
            if (ch < 0)
                return;
            for (auto* r : container->rows)
                if (const auto v = owner.studio.automatedValue (model::AutomationTarget::effectParam, ch, owner.effectId, r->spec.id))
                    r->setValue (*v);
        }

        [[nodiscard]] int rowCount() const noexcept { return container->rows.size(); }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (cPanel());
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.5f);

            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            const juce::String bankName = owner.activeAbSlot == 0 ? "A" : "B";
            g.drawText ("All 12 controls" + utf8Middot() + "Bank " + bankName,
                        hdr.withTrimmedRight (76), juce::Justification::centredLeft, true);

            g.setColour (cHair());
            g.fillRect (12, 44, getWidth() - 24, 1);
        }

        void resized() override
        {
            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            closeBtn.setBounds (hdr.removeFromRight (68));
            auto body = getLocalBounds().reduced (12, 10).withTrimmedTop (40);
            viewport.setBounds (body);
            container->layoutRows (std::max (240, body.getWidth() - viewport.getScrollBarThickness() - 2));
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

        MrCompressorView& owner;
        juce::TextButton closeBtn { "Close" };
        juce::Viewport viewport;
        std::unique_ptr<RowContainer> container;
    };

    // =========================================================================================
    // In-Editor Non-Modal Help Overlay (never spawns a native top-level DialogWindow)
    // =========================================================================================
    struct MrCompressorView::HelpOverlay final : public juce::Component
    {
        explicit HelpOverlay (MrCompressorView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Mr Compressor v5.1 Help");

            closeBtn.setTooltip ("Close help (Esc)");
            closeBtn.onClick = [this] { owner.setHelpOpen (false); };
            addAndMakeVisible (closeBtn);

            bodyEditor.setMultiLine (true);
            bodyEditor.setReadOnly (true);
            bodyEditor.setScrollbarsShown (true);
            bodyEditor.setCaretVisible (false);
            bodyEditor.setPopupMenuEnabled (false);
            bodyEditor.setText (
                "History & Transfer Curve\n"
                "History shows a 3.0-second scrolling window of stereo Input peak (blue), post-mix Output peak (teal), "
                "and pre-makeup Gain Reduction (violet) from 0 dB at the top. Click Input, Output or GR in the toolbar "
                "to isolate traces. Hold freezes only the history graph while audio, meters and controls keep running. "
                "Drag the dashed gold line vertically to set Threshold; the shaded band shows the soft Knee width. "
                "Curve plots static wet response against the unity diagonal with a live detector operating point.\n\n"
                "Permanent Analog GR VU Meter & Sidechain\n"
                "The analog GR VU dial displays pre-makeup, pre-saturation, pre-blend gain reduction directly from the detector. "
                "Zero rests toward the right and heavier compression swings the needle left toward -20 dB. "
                "The numeric readout above the face reports the full signed depth even beyond -20 dB. "
                "Makeup and Mix change output level only and never move the GR needle. "
                "Choose Internal to follow the channel's own signal, or select another mixer channel as an external sidechain key "
                "(for example a Kick channel ducking a Bass track).\n\n"
                "Loudness, Envelope & Output Controls\n"
                "Comp uses Ratio (1:1 to 20:1) with soft Knee (0 to 12 dB). Limit engages an infinite ratio using the same "
                "Attack, Release and Knee while preserving your Ratio setting for when you return to Comp. "
                "Gain applies wet input trim (-18 to +18 dB) on the wet path and internal detector while keeping external sidechain keys independent. "
                "Saturation adds smooth soft clipping on the wet path (0% is transparent). "
                "Sustain holds the detector envelope (0 to 500 ms) before release begins. "
                "Envelope curve chooses Natural, Fast tail (0.5x release time) or Slow tail (2x release time). "
                "Makeup (+0 to +24 dB) lifts the wet path before Mix (0% to 100%) blends dry and wet.\n\n"
                "Presets, A/B Compare & Shortcuts\n"
                "All 40 factory presets are read-only and reset the five v5.1 extensions to neutral defaults on recall. "
                "A/B banks store independent parameter sets; host Active/Bypass, sidechain routing and graph view stay outside A/B copies. "
                "Drag dials vertically, hold Shift for fine adjustment, double-click to reset, click any readout to type exact numbers, "
                "or use Arrow, PageUp/PageDown, Home and End keys on focused controls. Press Escape to close overlays.");
            addAndMakeVisible (bodyEditor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (cPanel());
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.5f);

            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText ("Mr Compressor v5.1" + utf8Middot() + "Control Guide",
                        hdr.withTrimmedRight (76), juce::Justification::centredLeft, true);

            g.setColour (cHair());
            g.fillRect (12, 44, getWidth() - 24, 1);
        }

        void resized() override
        {
            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            closeBtn.setBounds (hdr.removeFromRight (68));
            bodyEditor.setBounds (getLocalBounds().reduced (14, 12).withTrimmedTop (40));
            bodyEditor.setColour (juce::TextEditor::backgroundColourId, cPlot());
            bodyEditor.setColour (juce::TextEditor::textColourId, colour::text);
            bodyEditor.setColour (juce::TextEditor::outlineColourId, cHair());
            bodyEditor.setFont (font (type::body, Weight::regular));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.setHelpOpen (false);
                return true;
            }
            return false;
        }

        MrCompressorView& owner;
        juce::TextButton closeBtn { "Close" };
        juce::TextEditor bodyEditor;
    };

    // =========================================================================================
    // Persistent Default Scale Helpers
    // =========================================================================================
    float MrCompressorView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrCompressorDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrCompressorView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrCompressorDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrCompressorView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrCompressorDefaultScale);
        props.saveIfNeeded();
    }

    // =========================================================================================
    // Constructor & Destructor
    // =========================================================================================
    MrCompressorView::MrCompressorView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
        for (size_t i = 0; i < specs.size() && i < paramValues.size(); ++i)
            paramValues[i] = specs[i].defaultValue;

        // --- Header controls ---
        prevPresetBtn = std::make_unique<ActionButton> (*this, "Previous preset", "Load previous preset");
        prevPresetBtn->onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (*prevPresetBtn);

        presetBrowserBtn = std::make_unique<ActionButton> (*this, "Search presets",
            "Search and browse all 40 factory presets and saved user presets");
        presetBrowserBtn->onClick = [this] { openPresetBrowser(); };
        addAndMakeVisible (*presetBrowserBtn);

        nextPresetBtn = std::make_unique<ActionButton> (*this, "Next preset", "Load next preset");
        nextPresetBtn->onClick = [this] { stepPreset (1); };
        addAndMakeVisible (*nextPresetBtn);

        restoreBankBtn = std::make_unique<ActionButton> (*this, "Restore preset in current bank",
            "Restore active bank to its loaded preset (preserves other bank, bypass, sidechain and display)");
        restoreBankBtn->onClick = [this] { restoreActiveBankToPreset(); };
        addAndMakeVisible (*restoreBankBtn);

        abSelector = std::make_unique<SegmentedPair> (*this, "A/B comparison banks",
            "Switch between independent Bank A and Bank B parameter sets (Undo-safe)");
        abSelector->onSelect = [this] (int idx) { selectBank (idx); };
        addAndMakeVisible (*abSelector);

        copyAbBtn = std::make_unique<ActionButton> (*this, "Copy comparison bank",
            "Copy active bank parameters to the opposite slot without switching");
        copyAbBtn->onClick = [this] { copyActiveBankToOther(); };
        addAndMakeVisible (*copyAbBtn);

        activeSwitch = std::make_unique<ToggleSwitch> (*this, "Processing active",
            "Toggle Mr Compressor Active or Bypassed (host-synchronized)");
        activeSwitch->onToggle = [this] { toggleActive(); };
        addAndMakeVisible (*activeSwitch);

        // --- Analyzer controls ---
        graphModeSelector = std::make_unique<SegmentedPair> (*this, "Graph view: History / Curve",
            "Switch between 3.0 s scrolling History and static wet transfer Curve");
        graphModeSelector->onSelect = [this] (int idx) { setGraphMode (idx); };
        addAndMakeVisible (*graphModeSelector);

        for (int j = 0; j < 3; ++j)
        {
            traceToggleBtns[static_cast<size_t> (j)] = std::make_unique<ActionButton> (
                *this, juce::String ("Toggle ") + kTraceNames[static_cast<size_t> (j)] + " trace",
                juce::String ("Show or hide ") + kTraceNames[static_cast<size_t> (j)] + " trace in History view");
            traceToggleBtns[static_cast<size_t> (j)]->onClick = [this, j]
            {
                setTraceVisible (j, ! isTraceVisible (j));
            };
            addAndMakeVisible (*traceToggleBtns[static_cast<size_t> (j)]);
        }

        holdBtn = std::make_unique<ActionButton> (*this, "Hold history",
            "Freeze the 3.0 s history trace only (audio, GR VU meter and controls keep running)");
        holdBtn->onClick = [this] { setHistoryHold (! historyHeld); };
        addAndMakeVisible (*holdBtn);

        thresholdHandle = std::make_unique<ThresholdLineHandle> (*this);
        addAndMakeVisible (*thresholdHandle);

        // --- VU card sidechain chooser ---
        sidechainBtn = std::make_unique<ActionButton> (*this, "Sidechain source",
            "Choose Internal detection or a host mixer channel as the external sidechain key (cycle-safe)");
        sidechainBtn->onClick = [this] { openSidechainMenu(); };
        addAndMakeVisible (*sidechainBtn);

        // --- Lower deck controls ---
        compLimitSelector = std::make_unique<SegmentedPair> (*this, "Comp / Limit mode",
            "Comp uses Ratio; Limit uses infinite ratio while retaining your Ratio value");
        compLimitSelector->onSelect = [this] (int idx) { setLimitMode (idx == 1); };
        addAndMakeVisible (*compLimitSelector);

        shapeBtn = std::make_unique<ActionButton> (*this, "Envelope release curve",
            "Choose Natural, Fast tail (0.5x release) or Slow tail (2x release)");
        shapeBtn->onClick = [this] { openShapeMenu(); };
        addAndMakeVisible (*shapeBtn);

        for (size_t slot = 0; slot < 10; ++slot)
        {
            const int pIdx = kVisualParamIdx[slot];
            auto dial = std::make_unique<DialControl> (*this, pIdx);
            auto ro   = std::make_unique<ValueReadout> (*this, pIdx);
            auto* roPtr = ro.get();
            dial->onRequestExactEdit = [roPtr] { roPtr->activateEditor(); };
            wireDial (*dial, pIdx);
            addAndMakeVisible (*ro);
            dials[slot] = std::move (dial);
            readouts[slot] = std::move (ro);
        }

        // --- Footer controls ---
        controlsDrawerBtn = std::make_unique<ActionButton> (*this, "All 12 controls",
            "Open scrollable drawer listing all 12 Mr Compressor parameters");
        controlsDrawerBtn->onClick = [this] { setControlsDrawerOpen (! isControlsDrawerOpen()); };
        addAndMakeVisible (*controlsDrawerBtn);

        initBtn = std::make_unique<ActionButton> (*this, "Init",
            "Initialize active bank to neutral defaults (preserves bypass, sidechain and display)");
        initBtn->onClick = [this] { resetToInit(); };
        addAndMakeVisible (*initBtn);

        saveBtn = std::make_unique<ActionButton> (*this, "Save user preset",
            "Save current Mr Compressor settings as a reusable user preset (.mseffect)");
        saveBtn->onClick = [this] { askToSaveUserPreset(); };
        addAndMakeVisible (*saveBtn);

        deleteBtn = std::make_unique<ActionButton> (*this, "Delete user preset",
            "Delete selected user preset (factory presets are read-only)");
        deleteBtn->onClick = [this] { askToDeleteUserPreset(); };
        addAndMakeVisible (*deleteBtn);

        helpBtn = std::make_unique<ActionButton> (*this, "Help",
            "Open Mr Compressor v5.1 control and signal-flow guide");
        helpBtn->onClick = [this]
        {
            if (guides::find ("mr-compressor") != nullptr)
                studio.setMessage ("Opened Mr Compressor guide.");
            setHelpOpen (! isHelpOpen());
        };
        addAndMakeVisible (*helpBtn);

        undoBtn = std::make_unique<ActionButton> (*this, "Undo", "Undo last edit (Ctrl+Z)");
        undoBtn->onClick = [this] { (void) studio.undo(); };
        addAndMakeVisible (*undoBtn);

        redoBtn = std::make_unique<ActionButton> (*this, "Redo", "Redo last edit (Ctrl+Shift+Z)");
        redoBtn->onClick = [this] { (void) studio.redo(); };
        addAndMakeVisible (*redoBtn);

        zoomBtn = std::make_unique<ActionButton> (*this, "Interface scale",
            "Change interface zoom (50%-200%) or save/reset default size");
        zoomBtn->onClick = [this] { showScaleMenu (zoomBtn->getScreenBounds().getBottomLeft()); };
        addAndMakeVisible (*zoomBtn);

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        // --- Overlays ---
        controlsDrawer = std::make_unique<ControlsDrawer> (*this);
        controlsDrawer->setVisible (false);
        addChildComponent (*controlsDrawer);

        helpOverlay = std::make_unique<HelpOverlay> (*this);
        helpOverlay->setVisible (false);
        addChildComponent (*helpOverlay);

        reloadPresets();
        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrCompressorView::~MrCompressorView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    // =========================================================================================
    // Geometry & Cache Invalidation
    // =========================================================================================
    MrCompressorView::LayoutGeom MrCompressorView::computeGeom() const noexcept
    {
        LayoutGeom g;
        g.s = currentScale();
        g.ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * g.s) * 0.5f;
        g.oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * g.s) * 0.5f;
        g.small = juce::roundToInt (g.s * 100.0f) < 70;
        return g;
    }

    void MrCompressorView::invalidateGraphicCaches()
    {
        ++lookGeneration;
        meterCache.image = {};
        dialCache.image = {};
    }

    void MrCompressorView::lookAndFeelChanged()
    {
        invalidateGraphicCaches();
        if (helpOverlay != nullptr && helpOverlay->isVisible())
            helpOverlay->resized();
        refresh();
        repaint();
    }

    juce::Colour MrCompressorView::dialAccentColour (int visualSlot) const noexcept
    {
        if (isHighContrastLook())
            return colour::accent;
        switch (visualSlot)
        {
            case 0:  return blueCol();     // Gain
            case 1:  return violetCol();   // Saturation
            case 2:  return goldCol();     // Threshold
            case 3:  return aquaCol();     // Knee
            case 4:  return aquaCol();     // Ratio
            case 5:  return violetCol();   // Attack
            case 6:  return violetCol();   // Release
            case 7:  return violetCol();   // Sustain
            case 8:  return goldCol();     // Makeup
            default: return colour::accent;// Mix
        }
    }

    // =========================================================================================
    // Model & Parameter Wiring
    // =========================================================================================
    model::Effect* MrCompressorView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    const model::Effect* MrCompressorView::effect() const
    {
        return studio.project().findEffect (effectId);
    }

    int MrCompressorView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    juce::String MrCompressorView::channelLabelText() const
    {
        const int ch = channel();
        const auto& mixer = studio.project().mixer;
        if (ch == 0)
            return "Master";
        if (ch > 0 && ch < static_cast<int> (mixer.size()))
        {
            const auto name = juce::String::fromUTF8 (mixer[static_cast<size_t> (ch)].name.c_str());
            if (name.isNotEmpty())
                return "Ch " + juce::String (ch) + " / " + name;
            return "Ch " + juce::String (ch);
        }
        return "Insert";
    }

    void MrCompressorView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        auto* e = effect();
        if (e == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        fn (*e);
        studio.changed();
    }

    void MrCompressorView::wireDial (DialControl& dial, int paramIndex)
    {
        const auto& sp = dsp::paramSpecs (dsp::EffectType::compressor)[static_cast<size_t> (paramIndex)];
        const char* paramId = sp.id;
        dial.onDragStart = [this, paramId]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        dial.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        dial.onValueChange = [this, paramId] (double v)
        {
            edit ([paramId, v] (model::Effect& e)
            {
                e.params[paramId] = static_cast<float> (v);
            }, false);
        };
        addAndMakeVisible (dial);
    }

    void MrCompressorView::stepParamByKey (int paramIndex, int dir, bool fine)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return;
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        const double current = static_cast<double> (readParamValue (*cur, sp.id, sp.defaultValue));
        const double step = paramKeyboardStep (paramIndex, fine) * static_cast<double> (dir);
        const float next = static_cast<float> (juce::jlimit (static_cast<double> (sp.min),
                                                             static_cast<double> (sp.max),
                                                             current + step));
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, true);
        edit ([id = sp.id, next] (model::Effect& e) { e.params[id] = next; }, true);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, false);
    }

    bool MrCompressorView::commitValueText (int paramIndex, const juce::String& text)
    {
        double parsed = 0.0;
        if (! parseCompressorParamText (paramIndex, text, parsed))
            return false;

        const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return false;

        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        const float next = static_cast<float> (parsed);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, true);
        edit ([id = sp.id, next] (model::Effect& e) { e.params[id] = next; }, true);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, false);
        return true;
    }

    void MrCompressorView::beginThresholdLineDrag()
    {
        if (thresholdDragGestureOpen)
            return;
        thresholdDragGestureOpen = true;
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "threshold", true);
    }

    void MrCompressorView::updateThresholdLineDragDb (float newThresholdDb)
    {
        const float clamped = std::clamp (std::isfinite (newThresholdDb) ? newThresholdDb : -18.0f, -60.0f, 0.0f);
        const float snapped = std::round (clamped * 10.0f) * 0.1f;
        edit ([snapped] (model::Effect& e) { e.params["threshold"] = snapped; }, false);
    }

    void MrCompressorView::endThresholdLineDrag()
    {
        if (! thresholdDragGestureOpen)
            return;
        thresholdDragGestureOpen = false;
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "threshold", false);
    }

    void MrCompressorView::toggleActive()
    {
        edit ([] (model::Effect& e)
        {
            e.bypassed = ! e.bypassed;
        }, true);
    }

    void MrCompressorView::setLimitMode (bool limitOn)
    {
        // Preserves underlying Ratio value in e.params["ratio"] when switching to Limit and returning to Comp!
        const float v = limitOn ? 1.0f : 0.0f;
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "limit", true);
        edit ([v] (model::Effect& e) { e.params["limit"] = v; }, true);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "limit", false);
    }

    void MrCompressorView::setReleaseShape (int shapeIndex)
    {
        const int clamped = std::clamp (shapeIndex, 0, 2);
        const float v = static_cast<float> (clamped);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "shape", true);
        edit ([v] (model::Effect& e) { e.params["shape"] = v; }, true);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "shape", false);
    }

    void MrCompressorView::setGraphMode (int mode)
    {
        const int next = (mode == 1) ? 1 : 0;
        if (currentGraphMode == next)
            return;
        currentGraphMode = next;
        graphModeSelector->setSelected (currentGraphMode);
        resized();
        repaint();
    }

    void MrCompressorView::setTraceVisible (int traceIndex, bool visible)
    {
        if (traceIndex < 0 || traceIndex >= 3)
            return;
        traceVisible[static_cast<size_t> (traceIndex)] = visible;
        repaint();
    }

    bool MrCompressorView::isTraceVisible (int traceIndex) const noexcept
    {
        if (traceIndex < 0 || traceIndex >= 3)
            return false;
        return traceVisible[static_cast<size_t> (traceIndex)];
    }

    void MrCompressorView::setHistoryHold (bool hold)
    {
        if (historyHeld == hold)
            return;
        historyHeld = hold;
        if (historyHeld)
        {
            heldHistory = liveHistory;
            heldHistoryCount = liveHistoryCount;
        }
        repaint();
    }

    bool MrCompressorView::selectSidechainChannel (int ch)
    {
        const int selfCh = channel();
        if (ch > 0)
        {
            const auto& mixer = studio.project().mixer;
            if (ch >= static_cast<int> (mixer.size()) || ch == selfCh)
                return false;
            auto test = studio.project();
            if (auto* t = test.findEffect (effectId))
                t->sidechain = -1;
            if (selfCh <= 0 || ! test.canRoute (ch, selfCh))
                return false;
        }
        const int target = ch > 0 ? ch : -1;
        edit ([target] (model::Effect& e) { e.sidechain = target; }, true);
        return true;
    }

    // =========================================================================================
    // Presets (40 Factory Read-Only + Host User .mseffect Presets)
    // =========================================================================================
    void MrCompressorView::reloadPresets()
    {
        presets.clear();
        for (const auto& bp : dsp::builtInPresets (dsp::EffectType::compressor))
        {
            PresetEntry entry;
            entry.name = juce::String::fromUTF8 (bp.name.c_str());
            entry.group = juce::String::fromUTF8 (bp.group.c_str());
            entry.description = juce::String::fromUTF8 (bp.description.c_str());
            entry.isFactory = true;
            entry.values = dsp::valuesFor (dsp::EffectType::compressor, bp);
            presets.push_back (std::move (entry));
        }

        const auto userList = effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::compressor);
        for (const auto& u : userList)
        {
            if (u.type != dsp::EffectType::compressor)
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

    void MrCompressorView::syncPresetSelection (const model::Effect& e)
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
            abPresetIndex[static_cast<size_t> (activeAbSlot)] = matched;
            presetDirty = false;
        }
        else if (paramsMatchDefaults (e))
        {
            activePresetIndex = -1;
            abPresetIndex[static_cast<size_t> (activeAbSlot)] = -1;
            presetDirty = false;
        }
        else
        {
            presetDirty = true;
        }

        const bool canDelete = activePresetIndex >= 0
                            && activePresetIndex < static_cast<int> (presets.size())
                            && ! presets[static_cast<size_t> (activePresetIndex)].isFactory
                            && presets[static_cast<size_t> (activePresetIndex)].file.existsAsFile();
        deleteBtn->setEnabled (canDelete);
        deleteBtn->setTooltip (canDelete
            ? ("Delete user preset \"" + presets[static_cast<size_t> (activePresetIndex)].name + "\"")
            : "Only saved user presets (.mseffect) can be deleted; factory presets are read-only");
    }

    juce::String MrCompressorView::currentPresetLabel() const
    {
        juce::String base = "Init";
        if (activePresetIndex >= 0 && activePresetIndex < static_cast<int> (presets.size()))
            base = presets[static_cast<size_t> (activePresetIndex)].name;
        return presetDirty ? (base + " *") : base;
    }

    void MrCompressorView::applyPresetByIndex (int index)
    {
        if (index < 0 || index >= static_cast<int> (presets.size()))
            return;
        const auto& chosen = presets[static_cast<size_t> (index)];
        const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
        activePresetIndex = index;
        abPresetIndex[static_cast<size_t> (activeAbSlot)] = index;
        presetDirty = false;
        edit ([&] (model::Effect& e)
        {
            // Recall resets all 12 parameters (including the 5 extensions on legacy factory recall)
            // while preserving host bypass, sidechain routing, opposite bank, and display state.
            for (size_t i = 0; i < specs.size() && i < chosen.values.size(); ++i)
                e.params[specs[i].id] = chosen.values[i];
        }, true);
        persistBankState();
        studio.setMessage ("Loaded Mr Compressor preset: " + chosen.name);
    }

    void MrCompressorView::stepPreset (int delta)
    {
        reloadPresets();
        if (presets.empty())
            return;
        const int count = static_cast<int> (presets.size());
        const int next = activePresetIndex < 0 ? (delta > 0 ? 0 : count - 1)
                                               : ((activePresetIndex + delta) % count + count) % count;
        applyPresetByIndex (next);
    }

    void MrCompressorView::resetToInit()
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
        activePresetIndex = -1;
        abPresetIndex[static_cast<size_t> (activeAbSlot)] = -1;
        presetDirty = false;
        edit ([&specs] (model::Effect& e)
        {
            for (const auto& sp : specs)
                e.params[sp.id] = sp.defaultValue;
        }, true);
        persistBankState();
        studio.setMessage ("Mr Compressor initialized to default settings.");
    }

    void MrCompressorView::restoreActiveBankToPreset()
    {
        if (activePresetIndex >= 0 && activePresetIndex < static_cast<int> (presets.size()))
        {
            applyPresetByIndex (activePresetIndex);
            return;
        }
        resetToInit();
    }

    void MrCompressorView::openPresetBrowser()
    {
        EffectPresetView::open (studio, effectId, *presetBrowserBtn);
    }

    void MrCompressorView::askToSaveUserPreset()
    {
        auto* w = new juce::AlertWindow ("Save Mr Compressor Preset",
                                         "Save current Mr Compressor settings as a reusable user preset (.mseffect).",
                                         juce::MessageBoxIconType::NoIcon);
        juce::String defaultName = "My Compression";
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
            [safe = juce::Component::SafePointer<MrCompressorView> (this), w] (int result)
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
                p.type = dsp::EffectType::compressor;
                p.name = name;
                for (const auto& sp : dsp::paramSpecs (dsp::EffectType::compressor))
                    p.params[sp.id] = readParamValue (*cur, sp.id, sp.defaultValue);

                const auto folder = effectPresets::folderFor (safe->studio.userLibraryFolder(), dsp::EffectType::compressor);
                const auto res = effectPresets::save (folder, p);
                safe->reloadPresets();
                if (const auto* after = safe->effect())
                    safe->syncPresetSelection (*after);
                safe->studio.setMessage (res.failed() ? res.getErrorMessage() : ("Saved Mr Compressor preset: " + name));
                safe->repaint();
            }), true);
    }

    void MrCompressorView::askToDeleteUserPreset()
    {
        if (activePresetIndex < 0 || activePresetIndex >= static_cast<int> (presets.size()))
            return;
        const auto entry = presets[static_cast<size_t> (activePresetIndex)];
        if (entry.isFactory || ! entry.file.existsAsFile())
            return;

        juce::AlertWindow::showOkCancelBox (
            juce::MessageBoxIconType::QuestionIcon,
            "Delete User Preset",
            "Delete saved user preset \"" + entry.name + "\"? Current settings stay intact.",
            "Delete", "Cancel", this,
            juce::ModalCallbackFunction::create (
                [safe = juce::Component::SafePointer<MrCompressorView> (this), file = entry.file, name = entry.name] (int result)
                {
                    if (safe == nullptr || result != 1)
                        return;
                    (void) file.deleteFile();
                    safe->activePresetIndex = -1;
                    safe->reloadPresets();
                    if (const auto* after = safe->effect())
                        safe->syncPresetSelection (*after);
                    safe->studio.setMessage ("Deleted Mr Compressor preset: " + name);
                    safe->repaint();
                }));
    }

    // =========================================================================================
    // Menus (Sidechain, Release Curve, Scale/Zoom)
    // =========================================================================================
    void MrCompressorView::openSidechainMenu()
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Sidechain Source");
        menu.addItem (1, "Internal", true, sidechainChannel <= 0);

        const int selfCh = channel();
        const auto& mixer = studio.project().mixer;
        for (int c = 1; c < static_cast<int> (mixer.size()); ++c)
        {
            if (c == selfCh)
                continue;
            auto test = studio.project();
            if (auto* t = test.findEffect (effectId))
                t->sidechain = -1;
            const bool allowed = (selfCh > 0 && test.canRoute (c, selfCh));
            const auto chName = juce::String::fromUTF8 (mixer[static_cast<size_t> (c)].name.c_str());
            const auto label = "Ch " + juce::String (c) + (chName.isNotEmpty() ? (utf8Middot() + chName) : juce::String());
            menu.addItem (c + 1, allowed ? label : (label + " (cycle blocked)"), allowed, c == sidechainChannel);
        }

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (sidechainBtn.get()),
                            [safe = juce::Component::SafePointer<MrCompressorView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                (void) safe->selectSidechainChannel (result == 1 ? -1 : (result - 1));
                            });
    }

    void MrCompressorView::openShapeMenu()
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Envelope Release Curve");
        menu.addItem (1, "Natural (1x release)",   true, releaseShape == 0);
        menu.addItem (2, "Fast tail (0.5x release)", true, releaseShape == 1);
        menu.addItem (3, "Slow tail (2x release)", true, releaseShape == 2);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (shapeBtn.get()),
                            [safe = juce::Component::SafePointer<MrCompressorView> (this)] (int result)
                            {
                                if (safe == nullptr || result < 1 || result > 3)
                                    return;
                                safe->setReleaseShape (result - 1);
                            });
    }

    void MrCompressorView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Interface Zoom (50% - 200%)");
        constexpr std::array<int, 10> pcts { 50, 60, 75, 85, 100, 110, 125, 150, 175, 200 };
        const int curPct = juce::roundToInt (currentScale() * 100.0f);
        for (size_t i = 0; i < pcts.size(); ++i)
            menu.addItem (static_cast<int> (i) + 1, juce::String (pcts[i]) + "%", true, std::abs (curPct - pcts[i]) <= 2);
        menu.addSeparator();
        menu.addItem (101, "Save current size as default");
        menu.addItem (102, "Reset default size to 100%");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrCompressorView> (this), pcts] (int r)
                            {
                                if (safe == nullptr || r == 0)
                                    return;
                                if (r >= 1 && r <= static_cast<int> (pcts.size()))
                                {
                                    const float sc = static_cast<float> (pcts[static_cast<size_t> (r - 1)]) * 0.01f;
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (sc);
                                }
                                else if (r == 101)
                                {
                                    saveDefaultScale (safe->currentScale());
                                    safe->studio.setMessage ("Saved Mr Compressor default size.");
                                }
                                else if (r == 102)
                                {
                                    resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (defaultScale);
                                    safe->studio.setMessage ("Reset Mr Compressor default size to 100%.");
                                }
                            });
    }

    // =========================================================================================
    // Versioned A/B Compare State (Isolated from Bypass, Sidechain, and Display)
    // =========================================================================================
    void MrCompressorView::persistBankState()
    {
        auto* e = effect();
        if (e == nullptr || ! abInitialized)
            return;

        const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
        std::ostringstream ss;
        ss << std::fixed << std::setprecision (6);
        ss << "v=5.1;bank=" << activeAbSlot
           << ";ap=" << abPresetIndex[0]
           << ";bp=" << abPresetIndex[1] << ";a=";
        for (size_t i = 0; i < specs.size(); ++i)
        {
            if (i > 0) ss << ',';
            const auto it = abSlots[0].find (specs[i].id);
            ss << (it != abSlots[0].end() ? it->second : specs[i].defaultValue);
        }
        ss << ";b=";
        for (size_t i = 0; i < specs.size(); ++i)
        {
            if (i > 0) ss << ',';
            const auto it = abSlots[1].find (specs[i].id);
            ss << (it != abSlots[1].end() ? it->second : specs[i].defaultValue);
        }

        const std::string blob = ss.str();
        if (blob == lastPluginStateBlob)
            return;
        lastPluginStateBlob = blob;
        e->pluginState = model::SharedBlob (blob);
    }

    void MrCompressorView::restoreBankStateFromBlob (const std::string& blob, const model::Effect& e)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
        if (blob.rfind ("v=5.1;", 0) != 0)
            return;

        auto extractField = [&blob] (const std::string& key) -> std::string
        {
            const std::string needle = ";" + key + "=";
            const auto pos = blob.find (needle);
            if (pos == std::string::npos)
                return {};
            const auto start = pos + needle.size();
            const auto end = blob.find (';', start);
            return blob.substr (start, end == std::string::npos ? std::string::npos : (end - start));
        };

        auto parseVec = [&specs] (const std::string& csv, std::map<std::string, float>& dst)
        {
            if (csv.empty())
                return false;
            std::vector<float> vals;
            size_t pos = 0;
            while (pos < csv.size())
            {
                const auto comma = csv.find (',', pos);
                const std::string tok = csv.substr (pos, comma == std::string::npos ? std::string::npos : (comma - pos));
                char* endPtr = nullptr;
                const float f = std::strtof (tok.c_str(), &endPtr);
                if (endPtr == tok.c_str() || ! std::isfinite (f))
                    return false;
                vals.push_back (f);
                if (comma == std::string::npos)
                    break;
                pos = comma + 1;
            }
            dst.clear();
            for (size_t i = 0; i < specs.size(); ++i)
            {
                const float v = (i < vals.size()) ? vals[i] : specs[i].defaultValue;
                dst[specs[i].id] = std::clamp (v, specs[i].min, specs[i].max);
            }
            return true;
        };

        const std::string bankStr = extractField ("bank");
        if (! bankStr.empty())
            activeAbSlot = std::clamp (std::atoi (bankStr.c_str()), 0, 1);

        const std::string apStr = extractField ("ap");
        const std::string bpStr = extractField ("bp");
        if (! apStr.empty()) abPresetIndex[0] = std::atoi (apStr.c_str());
        if (! bpStr.empty()) abPresetIndex[1] = std::atoi (bpStr.c_str());

        std::map<std::string, float> parsedA, parsedB;
        if (parseVec (extractField ("a"), parsedA) && parseVec (extractField ("b"), parsedB))
        {
            abSlots[0] = std::move (parsedA);
            abSlots[1] = std::move (parsedB);
            abInitialized = true;
            // Sync active slot with live effect params (source of truth for current sound)
            for (const auto& sp : specs)
                abSlots[static_cast<size_t> (activeAbSlot)][sp.id] = readParamValue (e, sp.id, sp.defaultValue);
            activePresetIndex = abPresetIndex[static_cast<size_t> (activeAbSlot)];
        }
    }

    void MrCompressorView::captureActiveSlot (const model::Effect& e)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
        auto& dst = abSlots[static_cast<size_t> (activeAbSlot)];
        dst.clear();
        for (const auto& sp : specs)
            dst[sp.id] = readParamValue (e, sp.id, sp.defaultValue);

        if (! abInitialized)
        {
            abSlots[1 - activeAbSlot] = dst;
            abPresetIndex[1 - activeAbSlot] = activePresetIndex;
            abInitialized = true;
        }
    }

    void MrCompressorView::selectBank (int bankIndex)
    {
        bankIndex = std::clamp (bankIndex, 0, 1);
        const auto* cur = effect();
        if (cur == nullptr || bankIndex == activeAbSlot)
            return;

        captureActiveSlot (*cur);
        activeAbSlot = bankIndex;
        activePresetIndex = abPresetIndex[static_cast<size_t> (activeAbSlot)];
        abSelector->setSelected (activeAbSlot);

        const auto snapshot = abSlots[static_cast<size_t> (activeAbSlot)];
        edit ([&snapshot] (model::Effect& e)
        {
            // Keep host bypass, sidechain routing, and display state strictly outside A/B bank switch!
            for (const auto& [k, v] : snapshot)
                e.params[k] = v;
        }, true);
        persistBankState();
    }

    void MrCompressorView::copyActiveBankToOther()
    {
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        captureActiveSlot (*cur);
        const int dstSlot = 1 - activeAbSlot;
        abSlots[static_cast<size_t> (dstSlot)] = abSlots[static_cast<size_t> (activeAbSlot)];
        abPresetIndex[static_cast<size_t> (dstSlot)] = abPresetIndex[static_cast<size_t> (activeAbSlot)];
        persistBankState();
        studio.setMessage (activeAbSlot == 0 ? "Mr Compressor: copied A to B." : "Mr Compressor: copied B to A.");
    }

    // =========================================================================================
    // Overlays
    // =========================================================================================
    void MrCompressorView::setControlsDrawerOpen (bool open)
    {
        if (open && helpOverlay != nullptr && helpOverlay->isVisible())
            helpOverlay->setVisible (false);
        if (controlsDrawer != nullptr)
        {
            controlsDrawer->setVisible (open);
            if (open)
            {
                controlsDrawer->refreshFromEffect (effect());
                controlsDrawer->toFront (true);
                controlsDrawer->grabKeyboardFocus();
            }
            resized();
            repaint();
        }
    }

    bool MrCompressorView::isControlsDrawerOpen() const noexcept
    {
        return controlsDrawer != nullptr && controlsDrawer->isVisible();
    }

    int MrCompressorView::controlsDrawerParamCount() const noexcept
    {
        return controlsDrawer != nullptr ? controlsDrawer->rowCount() : 0;
    }

    void MrCompressorView::setHelpOpen (bool open)
    {
        if (open && controlsDrawer != nullptr && controlsDrawer->isVisible())
            controlsDrawer->setVisible (false);
        if (helpOverlay != nullptr)
        {
            helpOverlay->setVisible (open);
            if (open)
            {
                helpOverlay->toFront (true);
                helpOverlay->grabKeyboardFocus();
            }
            resized();
            repaint();
        }
    }

    bool MrCompressorView::isHelpOpen() const noexcept
    {
        return helpOverlay != nullptr && helpOverlay->isVisible();
    }

    // =========================================================================================
    // Test / Preview Telemetry & Reduced Motion
    // =========================================================================================
    void MrCompressorView::setPreviewTelemetry (const dsp::mrCompressor::Telemetry& t,
                                                const std::vector<dsp::mrCompressor::HistoryBin>& history)
    {
        previewTelemetry = t;
        telemetry = t;
        displayGrDb = bypassed ? 0.0f : std::min (0.0f, t.grDb);
        displayOutPeakDb = t.outputPeakDb;
        displayDetectorDb = t.detectorDb;

        if (! history.empty())
        {
            hasPreviewHistory = true;
            const int count = std::min (static_cast<int> (history.size()), dsp::mrCompressor::kHistoryWindowBins);
            const int startSrc = static_cast<int> (history.size()) - count;
            for (int i = 0; i < count; ++i)
                liveHistory[static_cast<size_t> (i)] = history[static_cast<size_t> (startSrc + i)];
            liveHistoryCount = count;
        }
        repaint();
    }

    void MrCompressorView::clearPreviewTelemetry()
    {
        previewTelemetry.reset();
        hasPreviewHistory = false;
        telemetry = {};
        displayGrDb = 0.0f;
        displayOutPeakDb = -120.0f;
        displayDetectorDb = -120.0f;
        liveHistoryCount = 0;
        repaint();
    }

    void MrCompressorView::setReducedMotionOverride (std::optional<bool> enabled)
    {
        reducedMotionOverride = enabled;
        lastReducedSampleMs = -1000.0;
        repaint();
    }

    bool MrCompressorView::isReducedMotionActive() const noexcept
    {
        if (reducedMotionOverride.has_value())
            return *reducedMotionOverride;
        return setup::reducedMotionEnabled();
    }

    void MrCompressorView::runTimerTickForTest (double nowMs)
    {
        pollTelemetryAndAutomation (nowMs);
    }

    // =========================================================================================
    // Refresh & 30 Hz / 4 Hz Reduced-Motion Telemetry Poll
    // =========================================================================================
    void MrCompressorView::projectChanged()
    {
        refresh();
    }

    void MrCompressorView::libraryChanged()
    {
        reloadPresets();
        if (const auto* e = effect())
            syncPresetSelection (*e);
        repaint();
    }

    juce::String MrCompressorView::sidechainDisplayText() const
    {
        if (sidechainChannel <= 0)
            return "Internal";
        if (sidechainChannelValid && sidechainChannelName.isNotEmpty())
            return sidechainChannelName;
        return "Missing key";
    }

    void MrCompressorView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
        {
            juce::MessageManager::callAsync ([id = effectId] { EffectEditor::close (id); });
            return;
        }

        const std::string blob = e->pluginState.str();
        if (! blob.empty() && blob != lastPluginStateBlob)
        {
            lastPluginStateBlob = blob;
            restoreBankStateFromBlob (blob, *e);
        }

        captureActiveSlot (*e);
        bypassed = e->bypassed;

        const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);
        for (size_t i = 0; i < specs.size() && i < paramValues.size(); ++i)
            paramValues[i] = readParamValue (*e, specs[i].id, specs[i].defaultValue);

        limitMode = paramValues[dsp::mrCompressor::limitIndex] >= 0.5f;
        releaseShape = std::clamp (juce::roundToInt (paramValues[dsp::mrCompressor::shapeIndex]), 0, 2);

        abSelector->setSelected (activeAbSlot);
        compLimitSelector->setSelected (limitMode ? 1 : 0);
        graphModeSelector->setSelected (currentGraphMode);
        copyAbBtn->setTooltip (activeAbSlot == 0
            ? "Copy Bank A parameters into Bank B without switching"
            : "Copy Bank B parameters into Bank A without switching");

        for (size_t slot = 0; slot < 10; ++slot)
        {
            const int pIdx = kVisualParamIdx[slot];
            const bool isRatioDisabledByLimit = (pIdx == dsp::mrCompressor::ratioIndex) && limitMode;
            const bool visualEnabled = ! bypassed && ! isRatioDisabledByLimit;
            const bool interactive = ! isRatioDisabledByLimit;
            const auto col = dialAccentColour (static_cast<int> (slot));
            auto& d = *dials[slot];
            if (! d.isDragging())
                d.setValue (static_cast<double> (paramValues[static_cast<size_t> (pIdx)]), false);
            d.setVisualState (col, visualEnabled, interactive);
            const auto ink = visualEnabled ? readableTone (col) : colour::text.interpolatedWith (colour::textDim, 0.65f);
            readouts[slot]->setDisplay (formatParamValue (pIdx, d.getValue(), limitMode), ink, interactive);
        }

        // Validate host sidechain route against mixer & cycle check
        sidechainChannel = e->sidechain;
        sidechainChannelName.clear();
        sidechainChannelValid = false;
        const int selfCh = channel();
        const auto& mixer = studio.project().mixer;
        if (sidechainChannel > 0 && sidechainChannel < static_cast<int> (mixer.size()) && sidechainChannel != selfCh)
        {
            auto test = studio.project();
            if (auto* t = test.findEffect (effectId))
                t->sidechain = -1;
            if (selfCh > 0 && test.canRoute (sidechainChannel, selfCh))
            {
                sidechainChannelValid = true;
                const auto chName = juce::String::fromUTF8 (mixer[static_cast<size_t> (sidechainChannel)].name.c_str());
                sidechainChannelName = chName.isNotEmpty()
                    ? (juce::String (sidechainChannel) + " " + chName)
                    : ("Ch " + juce::String (sidechainChannel));
            }
        }

        if (bypassed)
            displayGrDb = 0.0f;

        undoBtn->setEnabled (studio.canUndo());
        redoBtn->setEnabled (studio.canRedo());

        if (controlsDrawer != nullptr && controlsDrawer->isVisible())
            controlsDrawer->refreshFromEffect (e);

        syncPresetSelection (*e);
        resized();
        repaint();
    }

    void MrCompressorView::timerCallback()
    {
        pollTelemetryAndAutomation (juce::Time::getMillisecondCounterHiRes());
    }

    void MrCompressorView::pollTelemetryAndAutomation (double nowMs)
    {
        bool needsRepaint = false;
        const auto& specs = dsp::paramSpecs (dsp::EffectType::compressor);

        // 1. Follow live DAW automation
        if (const int ch = channel(); ch >= 0)
        {
            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "limit"))
            {
                const bool lm = (*v >= 0.5f);
                if (lm != limitMode)
                {
                    limitMode = lm;
                    paramValues[dsp::mrCompressor::limitIndex] = lm ? 1.0f : 0.0f;
                    compLimitSelector->setSelected (lm ? 1 : 0);
                    needsRepaint = true;
                }
            }
            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "shape"))
            {
                const int sh = std::clamp (juce::roundToInt (*v), 0, 2);
                if (sh != releaseShape)
                {
                    releaseShape = sh;
                    paramValues[dsp::mrCompressor::shapeIndex] = static_cast<float> (sh);
                    needsRepaint = true;
                }
            }

            for (size_t slot = 0; slot < 10; ++slot)
            {
                const int pIdx = kVisualParamIdx[slot];
                auto& d = *dials[slot];
                if (d.isDragging())
                    continue;
                const auto& sp = specs[static_cast<size_t> (pIdx)];
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, sp.id))
                {
                    if (std::fabs (d.getValue() - static_cast<double> (*v)) > 1.0e-4)
                    {
                        paramValues[static_cast<size_t> (pIdx)] = *v;
                        d.setValue (static_cast<double> (*v), false);
                        const bool ratioOff = (pIdx == dsp::mrCompressor::ratioIndex) && limitMode;
                        const bool en = ! bypassed && ! ratioOff;
                        const auto col = dialAccentColour (static_cast<int> (slot));
                        const auto ink = en ? readableTone (col) : colour::text.interpolatedWith (colour::textDim, 0.65f);
                        readouts[slot]->setDisplay (formatParamValue (pIdx, d.getValue(), limitMode), ink, ! ratioOff);
                        needsRepaint = true;
                    }
                }
            }

            if (controlsDrawer != nullptr && controlsDrawer->isVisible())
                controlsDrawer->syncAutomated (ch);
        }

        // 2. Poll lock-free telemetry (30 Hz smooth analog ballistics OR 4 Hz un-tweened in Reduced Motion)
        const bool reduced = isReducedMotionActive();
        if (reduced && (nowMs - lastReducedSampleMs) < 250.0)
        {
            if (needsRepaint)
                repaint();
            return;
        }
        if (reduced)
            lastReducedSampleMs = nowMs;

        float targetGr = 0.0f;
        float targetOut = -120.0f;
        float targetDet = -120.0f;

        if (previewTelemetry.has_value())
        {
            telemetry = *previewTelemetry;
            targetGr  = bypassed ? 0.0f : std::min (0.0f, telemetry.grDb);
            targetOut = telemetry.outputPeakDb;
            targetDet = telemetry.detectorDb;
        }
        else if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            const auto nextTel = dsp::mrCompressor::readTelemetry (*fx);
            if (nextTel.writeSeq != telemetry.writeSeq)
            {
                liveHistoryCount = dsp::mrCompressor::readHistory (*fx, liveHistory.data(), dsp::mrCompressor::kHistoryWindowBins);
                needsRepaint = true;
            }
            telemetry = nextTel;
            targetGr  = bypassed ? 0.0f : std::min (0.0f, telemetry.grDb);
            targetOut = telemetry.outputPeakDb;
            targetDet = telemetry.detectorDb;
        }
        else
        {
            telemetry = {};
            targetGr = 0.0f;
            targetOut = -120.0f;
            targetDet = -120.0f;
        }

        auto stepMeter = [reduced] (float cur, float tgt, float attackC, float releaseC) noexcept -> float
        {
            if (reduced)
                return tgt;
            const float c = (tgt < cur) ? attackC : releaseC;
            float next = cur + (tgt - cur) * c;
            if (std::fabs (next - tgt) < 0.02f)
                next = tgt;
            return next;
        };

        const float nextGr  = bypassed ? 0.0f : stepMeter (displayGrDb, targetGr, 0.58f, 0.22f);
        const float nextOut = reduced ? targetOut : (targetOut > displayOutPeakDb ? targetOut : displayOutPeakDb + (targetOut - displayOutPeakDb) * 0.25f);
        const float nextDet = reduced ? targetDet : (targetDet > displayDetectorDb ? targetDet : displayDetectorDb + (targetDet - displayDetectorDb) * 0.30f);

        if (std::fabs (nextGr - displayGrDb) > 0.01f
            || std::fabs (nextOut - displayOutPeakDb) > 0.05f
            || std::fabs (nextDet - displayDetectorDb) > 0.05f)
        {
            displayGrDb = nextGr;
            displayOutPeakDb = nextOut;
            displayDetectorDb = nextDet;
            needsRepaint = true;
        }

        if (needsRepaint)
            repaint();
    }

    // =========================================================================================
    // Keyboard & Mouse Handling
    // =========================================================================================
    void MrCompressorView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
        {
            showScaleMenu (e.getScreenPosition());
            return;
        }
        grabKeyboardFocus();
    }

    bool MrCompressorView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey)
        {
            if (isControlsDrawerOpen()) { setControlsDrawerOpen (false); return true; }
            if (isHelpOpen())           { setHelpOpen (false);           return true; }
        }
        if (k.getModifiers().isCommandDown() && (k.getKeyCode() == 'z' || k.getKeyCode() == 'Z'))
        {
            if (k.getModifiers().isShiftDown())
                return studio.redo();
            return studio.undo();
        }
        return false;
    }

    // =========================================================================================
    // Layout (exact 960 x 548 logical bounds from Mr-Compressor-v5.1-Antigravity.md)
    // =========================================================================================
    void MrCompressorView::resized()
    {
        const auto g = computeGeom();
        auto hdrRect = [&g] (float x, float y, float w, float h)
        {
            return g.rect (x * kHeaderScale, y * kHeaderScale, w * kHeaderScale, h * kHeaderScale);
        };

        // Header (0, 0, 960, 58)
        prevPresetBtn->setBounds    (hdrRect (216.0f, 10.0f,  34.0f, 33.0f));
        presetBrowserBtn->setBounds (hdrRect (250.0f, 10.0f, 215.0f, 33.0f));
        nextPresetBtn->setBounds    (hdrRect (465.0f, 10.0f,  34.0f, 33.0f));
        restoreBankBtn->setBounds   (hdrRect (506.0f, 10.0f,  34.0f, 33.0f));
        abSelector->setBounds       (hdrRect (561.0f, 10.0f,  72.0f, 33.0f));
        copyAbBtn->setBounds        (hdrRect (640.0f, 10.0f,  65.0f, 33.0f));
        activeSwitch->setBounds     (hdrRect (721.0f,  9.0f, 126.0f, 35.0f));

        // Analyzer toolbar (12, 69, 632, 246)
        graphModeSelector->setBounds (g.rect (23.0f, 79.0f, 156.0f, 27.0f));
        const bool isHistory = (currentGraphMode == 0);
        for (int j = 0; j < 3; ++j)
        {
            traceToggleBtns[static_cast<size_t> (j)]->setVisible (isHistory);
            traceToggleBtns[static_cast<size_t> (j)]->setBounds (g.rect (202.0f + 83.0f * static_cast<float> (j), 79.0f, 80.0f, 27.0f));
        }
        holdBtn->setVisible (isHistory);
        holdBtn->setBounds (g.rect (561.0f, 79.0f, 70.0f, 27.0f));

        const float threshY = dbToPlotY (paramValues[dsp::mrCompressor::thresholdIndex]);
        thresholdHandle->setBounds (g.rect (60.0f, threshY - 10.0f, 561.0f, 20.0f));

        // VU card sidechain chooser (654, 69, 294, 246)
        sidechainBtn->setBounds (g.rect (763.0f, 272.0f, 171.0f, 32.0f));

        // Lower deck controls (y = 326, h = 170)
        compLimitSelector->setBounds (g.rect (337.0f, 332.0f, 125.0f, 22.0f));
        shapeBtn->setBounds          (g.rect (615.0f, 332.0f, 127.0f, 22.0f));

        for (size_t slot = 0; slot < 10; ++slot)
        {
            const float cx = kDialCenterXs[slot];
            dials[slot]->setBounds    (g.rect (cx - 36.0f, kDialCenterY - 36.0f, 72.0f, 72.0f));
            readouts[slot]->setBounds (g.rect (cx - kReadoutW * 0.5f, kReadoutY - kReadoutH * 0.5f, kReadoutW, kReadoutH));
        }

        // Footer (0, 505, 960, 43)
        controlsDrawerBtn->setBounds (g.rect ( 12.0f, 511.0f, 118.0f, 26.0f));
        initBtn->setBounds           (g.rect (134.0f, 510.0f,  42.0f, 30.0f));
        saveBtn->setBounds           (g.rect (180.0f, 510.0f,  62.0f, 30.0f));
        deleteBtn->setBounds         (g.rect (246.0f, 510.0f,  54.0f, 30.0f));
        helpBtn->setBounds           (g.rect (305.0f, 510.0f,  60.0f, 30.0f));
        undoBtn->setBounds           (g.rect (573.0f, 508.0f,  35.0f, 34.0f));
        redoBtn->setBounds           (g.rect (611.0f, 508.0f,  35.0f, 34.0f));
        zoomBtn->setBounds           (g.rect (809.0f, 507.0f, 102.0f, 36.0f));
        resizeHandle->setBounds      (g.rect (912.0f, 505.0f,  44.0f, 40.0f));

        // Overlays
        const auto overlayBounds = getLocalBounds().reduced (std::max (14, juce::roundToInt (44.0f * g.s)),
                                                             std::max (12, juce::roundToInt (32.0f * g.s)));
        if (controlsDrawer != nullptr)
            controlsDrawer->setBounds (overlayBounds);
        if (helpOverlay != nullptr)
            helpOverlay->setBounds (overlayBounds);
    }

    // =========================================================================================
    // Painting
    // =========================================================================================
    void MrCompressorView::paintHeader (juce::Graphics& g, const LayoutGeom& geom) const
    {
        const float s = geom.s;
        const float hs = s * kHeaderScale;
        const bool small = geom.small;

        auto hRectF = [&geom] (float x, float y, float w, float h)
        {
            return geom.rectF (x * kHeaderScale, y * kHeaderScale, w * kHeaderScale, h * kHeaderScale);
        };
        auto hRect = [&geom] (float x, float y, float w, float h)
        {
            return geom.rect (x * kHeaderScale, y * kHeaderScale, w * kHeaderScale, h * kHeaderScale);
        };
        auto hpx = [&geom] (float x) { return geom.px (x * kHeaderScale); };
        auto hpy = [&geom] (float y) { return geom.py (y * kHeaderScale); };

        // Header fill (rounded top, flat bottom at y=58)
        g.setColour (cPanel());
        g.fillRoundedRectangle (geom.rectF (2.0f, 2.0f, 956.0f, 55.0f), 12.0f * s);
        g.fillRect (geom.rectF (2.0f, 42.0f, 956.0f, 15.0f));
        g.setColour (cHair());
        g.drawLine (geom.px (3.0f), geom.py (58.0f), geom.px (957.0f), geom.py (58.0f), std::max (0.9f, 1.0f * s));

        // 1. Identity badge + title/subtitle
        const auto badge = hRectF (13.0f, 10.0f, 33.0f, 33.0f);
        g.setColour (cPanel().interpolatedWith (colour::accent, 0.10f));
        g.fillRoundedRectangle (badge, 8.0f * hs);
        g.setColour (cPanel().interpolatedWith (colour::accent, 0.30f));
        g.drawRoundedRectangle (badge, 8.0f * hs, std::max (0.8f, 1.0f * hs));
        tabler::draw (g, tabler::Icon::gauge,
                      juce::Rectangle<float> (21.0f * hs, 21.0f * hs).withCentre ({ hpx (29.5f), hpy (26.5f) }),
                      colour::accent, 1.8f);

        g.setColour (colour::text);
        g.setFont (font (std::max (9.0f, (small ? 19.5f : 16.8f) * hs), Weight::semibold));
        if (small)
        {
            g.drawText ("Mr Compressor", hRect (55.0f, 10.0f, 154.0f, 33.0f), juce::Justification::centredLeft, false);
        }
        else
        {
            g.drawText ("Mr Compressor", hRect (55.0f, 8.0f, 154.0f, 22.0f), juce::Justification::centredLeft, false);
            g.setColour (colour::textDim);
            g.setFont (font (std::max (7.5f, 10.7f * hs), Weight::medium));
            g.drawText ("Soft-knee dynamics", hRect (55.0f, 28.0f, 158.0f, 16.0f), juce::Justification::centredLeft, false);
        }

        // 2. Unified Preset Bar (216, 10, 283, 33)
        const auto pBar = hRectF (216.0f, 10.0f, 283.0f, 33.0f);
        g.setColour (cRaised());
        g.fillRoundedRectangle (pBar, 7.0f * hs);
        g.setColour (cStroke());
        g.drawRoundedRectangle (pBar, 7.0f * hs, std::max (0.8f, 1.0f * hs));

        tabler::draw (g, tabler::Icon::chevronLeft,
                      juce::Rectangle<float> (16.0f * hs, 16.0f * hs).withCentre ({ hpx (233.0f), hpy (26.5f) }),
                      colour::text, 1.8f);
        tabler::draw (g, tabler::Icon::chevronRight,
                      juce::Rectangle<float> (16.0f * hs, 16.0f * hs).withCentre ({ hpx (482.0f), hpy (26.5f) }),
                      colour::text, 1.8f);

        g.setColour (cHair());
        g.drawLine (hpx (250.0f), hpy (15.0f), hpx (250.0f), hpy (38.0f), std::max (0.8f, 1.0f * hs));
        g.drawLine (hpx (465.0f), hpy (15.0f), hpx (465.0f), hpy (38.0f), std::max (0.8f, 1.0f * hs));

        tabler::draw (g, tabler::Icon::search,
                      juce::Rectangle<float> (14.0f * hs, 14.0f * hs).withCentre ({ hpx (264.0f), hpy (26.5f) }),
                      colour::textDim, 1.8f);

        const juce::String fullLabel = currentPresetLabel();
        const int maxChars = small ? 17 : 25;
        juce::String shownLabel = fullLabel;
        if (shownLabel.length() > maxChars)
            shownLabel = shownLabel.substring (0, maxChars - 1).trimEnd() + utf8Ellipsis();
        const float pFontSz = small ? 14.6f : (fullLabel.length() > 21 ? 11.2f : 12.2f);
        g.setColour (colour::text);
        g.setFont (font (std::max (7.5f, pFontSz * hs), Weight::semibold));
        g.drawText (shownLabel, hRect (276.0f, 10.0f, 164.0f, 33.0f), juce::Justification::centredLeft, true);

        drawLocalIcon (g, LocalIcon::chevronDown,
                       juce::Rectangle<float> (14.0f * hs, 14.0f * hs).withCentre ({ hpx (451.0f), hpy (26.5f) }),
                       colour::textDim, 1.8f);

        // 3. Restore active bank button
        const auto rstR = hRectF (506.0f, 10.0f, 34.0f, 33.0f);
        g.setColour (cRaised());
        g.fillRoundedRectangle (rstR, 7.0f * hs);
        g.setColour (cStroke());
        g.drawRoundedRectangle (rstR, 7.0f * hs, std::max (0.8f, 1.0f * hs));
        tabler::draw (g, tabler::Icon::restore,
                      juce::Rectangle<float> (17.0f * hs, 17.0f * hs).withCentre ({ hpx (523.0f), hpy (26.5f) }),
                      colour::text, 1.8f);

        g.setColour (cHair());
        g.drawLine (hpx (550.0f), hpy (13.0f), hpx (550.0f), hpy (40.0f), std::max (0.8f, 1.0f * hs));

        // 4. A | B Segmented Selector
        const auto abTray = hRectF (561.0f, 10.0f, 72.0f, 33.0f);
        g.setColour (cPlot());
        g.fillRoundedRectangle (abTray, 7.0f * hs);
        g.setColour (cStroke());
        g.drawRoundedRectangle (abTray, 7.0f * hs, std::max (0.8f, 1.0f * hs));

        const auto activePill = hRectF (564.0f + 33.0f * static_cast<float> (activeAbSlot), 13.0f, 33.0f, 27.0f);
        g.setColour (colour::accent);
        g.fillRoundedRectangle (activePill, 5.0f * hs);

        g.setFont (font (std::max (7.5f, (small ? 15.2f : 12.8f) * hs), Weight::semibold));
        for (int b = 0; b < 2; ++b)
        {
            g.setColour (b == activeAbSlot ? colour::onAccent : colour::textDim);
            g.drawText (b == 0 ? "A" : "B",
                        hRect (564.0f + 33.0f * static_cast<float> (b), 13.0f, 33.0f, 27.0f),
                        juce::Justification::centred, false);
        }

        // 5. Directional Copy button
        const auto cpR = hRectF (640.0f, 10.0f, 65.0f, 33.0f);
        g.setColour (cRaised());
        g.fillRoundedRectangle (cpR, 7.0f * hs);
        g.setColour (cStroke());
        g.drawRoundedRectangle (cpR, 7.0f * hs, std::max (0.8f, 1.0f * hs));
        g.setColour (colour::text);
        g.setFont (font (std::max (7.5f, 13.0f * hs), Weight::semibold));
        g.drawText (activeAbSlot == 0 ? "A" : "B", hRect (644.0f, 10.0f, 22.0f, 33.0f), juce::Justification::centred, false);
        tabler::draw (g, tabler::Icon::copyArrowRight,
                      juce::Rectangle<float> (14.0f * hs, 14.0f * hs).withCentre ({ hpx (672.5f), hpy (26.5f) }),
                      colour::text, 1.8f);
        g.drawText (activeAbSlot == 0 ? "B" : "A", hRect (679.0f, 10.0f, 22.0f, 33.0f), juce::Justification::centred, false);

        g.setColour (cHair());
        g.drawLine (hpx (716.0f), hpy (13.0f), hpx (716.0f), hpy (40.0f), std::max (0.8f, 1.0f * hs));

        // 6. Global Active / Bypassed switch
        const bool isActive = ! bypassed;
        g.setColour (colour::text);
        g.setFont (font (std::max (7.5f, (small ? 14.5f : 12.6f) * hs), Weight::semibold));
        g.drawText (isActive ? "Active" : (small ? "Bypass" : "Bypassed"),
                    hRect (720.0f, 10.0f, 71.0f, 33.0f), juce::Justification::centredRight, false);

        const auto track = hRectF (800.0f, 16.0f, 44.0f, 21.0f);
        g.setColour (isActive ? colour::accent : cRaised());
        g.fillRoundedRectangle (track, 10.5f * hs);
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (track, 10.5f * hs, std::max (0.8f, 1.0f * hs));

        const float thumbR = 7.2f * hs;
        const float thumbCx = hpx (isActive ? 833.0f : 811.0f);
        const float thumbCy = hpy (26.5f);
        g.setColour (isActive ? colour::onAccent : colour::textDim);
        g.fillEllipse (thumbCx - thumbR, thumbCy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
    }

    void MrCompressorView::paintAnalyzerCard (juce::Graphics& g, const LayoutGeom& geom) const
    {
        const float s = geom.s;
        const bool isHistory = (currentGraphMode == 0);
        const bool isActive = ! bypassed;

        // Card frame (12, 69, 632, 246)
        const auto card = geom.rectF (12.0f, 69.0f, 632.0f, 246.0f);
        g.setColour (cPanel());
        g.fillRoundedRectangle (card, 10.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (card, 10.0f * s, std::max (0.8f, 1.0f * s));

        // History / Curve buttons
        auto drawPillBtn = [&] (float x, float y, float w, float h, const juce::String& lbl, bool on)
        {
            const auto br = geom.rectF (x, y, w, h);
            g.setColour (on ? colour::accent : cRaised());
            g.fillRoundedRectangle (br, 6.0f * s);
            g.setColour (on ? colour::accent : cHair());
            g.drawRoundedRectangle (br, 6.0f * s, std::max (0.8f, 1.0f * s));
            g.setColour (on ? colour::onAccent : colour::text);
            g.setFont (font (std::max (7.5f, 12.0f * s), Weight::semibold));
            g.drawText (lbl, geom.rect (x, y, w, h), juce::Justification::centred, false);
        };

        drawPillBtn (23.0f,  79.0f, 76.0f, 27.0f, "History", isHistory);
        drawPillBtn (103.0f, 79.0f, 76.0f, 27.0f, "Curve",   ! isHistory);

        if (isHistory)
        {
            const std::array<juce::Colour, 3> traceCols { blueCol(), aquaCol(), violetCol() };
            for (int j = 0; j < 3; ++j)
            {
                const bool on = traceVisible[static_cast<size_t> (j)];
                const float lx = 209.0f + 83.0f * static_cast<float> (j);
                g.setColour (on ? traceCols[static_cast<size_t> (j)] : colour::lineStrong);
                g.drawLine (geom.px (lx), geom.py (93.0f), geom.px (lx + 16.0f), geom.py (93.0f), std::max (1.5f, 2.4f * s));
                g.setColour (on ? colour::text : colour::textDim);
                g.setFont (font (std::max (7.5f, 12.0f * s), Weight::semibold));
                g.drawText (kTraceNames[static_cast<size_t> (j)],
                            geom.rect (lx + 21.0f, 79.0f, 60.0f, 27.0f), juce::Justification::centredLeft, false);
            }

            g.setColour (colour::textDim);
            g.setFont (monoFont (std::max (7.5f, 11.8f * s)));
            g.drawText ("3.0 s", geom.rect (492.0f, 79.0f, 56.0f, 27.0f), juce::Justification::centredRight, false);

            drawPillBtn (561.0f, 79.0f, 70.0f, 27.0f, historyHeld ? "Held" : "Hold", historyHeld);
        }
        else
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::max (7.5f, 12.4f * s), Weight::medium));
            g.drawText ("Detector level  /  Wet response",
                        geom.rect (213.0f, 79.0f, 320.0f, 27.0f), juce::Justification::centredLeft, false);

            const juce::String modeReadout = limitMode
                ? "Limit"
                : formatParamValue (dsp::mrCompressor::ratioIndex, paramValues[dsp::mrCompressor::ratioIndex], false);
            g.setColour (readableTone (colour::accent));
            g.setFont (monoFont (std::max (8.0f, 13.0f * s)));
            g.drawText (modeReadout, geom.rect (540.0f, 79.0f, 89.0f, 27.0f), juce::Justification::centredRight, false);
        }

        // Plot canvas box (23, 115, 610, 189)
        const auto plotBox = geom.rectF (23.0f, 115.0f, 610.0f, 189.0f);
        g.setColour (cPlot());
        g.fillRoundedRectangle (plotBox, 6.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (plotBox, 6.0f * s, std::max (0.8f, 1.0f * s));

        // Horizontal dB gridlines (0, -12, -24, -36, -48, -60)
        g.setFont (monoFont (std::max (6.8f, 10.6f * s)));
        for (int k = 0; k <= 5; ++k)
        {
            const float db = static_cast<float> (-k * 12);
            const float yLog = dbToPlotY (db);
            g.setColour (cPlot().interpolatedWith (colour::text, k == 0 ? 0.23f : 0.115f));
            g.drawLine (geom.px (kPlotX), geom.py (yLog), geom.px (kPlotX + kPlotW), geom.py (yLog), std::max (0.7f, 1.0f * s));
            g.setColour (colour::textDim);
            g.drawText (k == 0 ? "0" : ("-" + juce::String (k * 12)),
                        geom.rect (25.0f, yLog - 7.0f, 29.0f, 14.0f), juce::Justification::centredRight, false);
        }

        // Vertical gridlines (7 columns)
        for (int j = 0; j <= 6; ++j)
        {
            const float xLog = kPlotX + kPlotW * static_cast<float> (j) / 6.0f;
            g.setColour (cPlot().interpolatedWith (colour::text, 0.10f));
            g.drawLine (geom.px (xLog), geom.py (kPlotY), geom.px (xLog), geom.py (kPlotBottom), std::max (0.7f, 1.0f * s));

            juce::String xLbl;
            if (isHistory)
                xLbl = (j == 6) ? "Now" : (juce::String ((j - 6) * 0.5, 1) + "s");
            else
                xLbl = (j == 6) ? "0 dB" : juce::String ((j - 6) * 10);

            g.setColour (colour::textDim);
            g.drawText (xLbl, geom.rect (xLog - 22.0f, 282.0f, 44.0f, 16.0f), juce::Justification::centred, false);
        }

        const float threshDb = paramValues[dsp::mrCompressor::thresholdIndex];
        const float kneeDb   = paramValues[dsp::mrCompressor::kneeIndex];
        const float ratio    = paramValues[dsp::mrCompressor::ratioIndex];
        const float yThresh  = dbToPlotY (threshDb);

        // Knee shaded horizontal band
        if (kneeDb > 0.05f)
        {
            const float yHi = dbToPlotY (threshDb + kneeDb * 0.5f);
            const float yLo = dbToPlotY (threshDb - kneeDb * 0.5f);
            g.setColour (cPlot().interpolatedWith (goldCol(), 0.13f));
            g.fillRect (geom.rectF (kPlotX, yHi, kPlotW, std::max (1.0f, yLo - yHi)));
        }

        // Traces clipped to plot area
        {
            juce::Graphics::ScopedSaveState clipState (g);
            g.reduceClipRegion (geom.rect (kPlotX - 1.0f, kPlotY - 1.0f, kPlotW + 3.0f, kPlotH + 3.0f));

            if (isHistory)
            {
                const auto& buf = historyHeld ? heldHistory : liveHistory;
                const int count = historyHeld ? heldHistoryCount : liveHistoryCount;

                if (count > 1)
                {
                    constexpr int N = dsp::mrCompressor::kHistoryWindowBins;
                    auto buildTrace = [&] (int traceIdx, juce::Colour col, float strokeW, float topAlpha, float botAlpha, bool fillFromTop)
                    {
                        if (! traceVisible[static_cast<size_t> (traceIdx)])
                            return;

                        juce::Path line;
                        float lastY = fillFromTop ? geom.py (kPlotY) : geom.py (kPlotBottom);
                        const int offset = N - count;
                        for (int i = 0; i < count; ++i)
                        {
                            const float normX = static_cast<float> (offset + i) / static_cast<float> (N - 1);
                            const float px = geom.px (kPlotX + normX * kPlotW);
                            const auto& bin = buf[static_cast<size_t> (i)];
                            float db = -60.0f;
                            if (traceIdx == 0)
                                db = bin.inputPeakDb;
                            else if (traceIdx == 1)
                                db = bin.outputPeakDb;
                            else
                                db = isActive ? bin.grDb : 0.0f;
                            const float py = geom.py (dbToPlotY (db));
                            if (i == 0) line.startNewSubPath (px, py);
                            else        line.lineTo (px, py);
                            lastY = py;
                        }

                        juce::Path area (line);
                        const float edgeY = fillFromTop ? geom.py (kPlotY) : geom.py (kPlotBottom);
                        const float firstX = geom.px (kPlotX + static_cast<float> (offset) / static_cast<float> (N - 1) * kPlotW);
                        const float lastX  = geom.px (kPlotX + kPlotW);
                        area.lineTo (lastX, edgeY);
                        area.lineTo (firstX, edgeY);
                        area.closeSubPath();

                        juce::ColourGradient grad (col.withAlpha (topAlpha), 0.0f, geom.py (kPlotY),
                                                   col.withAlpha (botAlpha), 0.0f, geom.py (kPlotBottom), false);
                        g.setGradientFill (grad);
                        g.fillPath (area);

                        g.setColour (col);
                        g.strokePath (line, juce::PathStrokeType (std::max (1.0f, strokeW * s),
                                                                  juce::PathStrokeType::curved,
                                                                  juce::PathStrokeType::rounded));

                        const float dotR = std::max (1.8f, 2.9f * s);
                        g.setColour (col);
                        g.fillEllipse (lastX - dotR, lastY - dotR, dotR * 2.0f, dotR * 2.0f);
                        g.setColour (cPlot());
                        g.drawEllipse (lastX - dotR, lastY - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.6f, 0.8f * s));
                    };

                    buildTrace (0, blueCol(),   1.55f, 0.62f, 0.06f, false);
                    buildTrace (1, aquaCol(),   1.55f, 0.69f, 0.08f, false);
                    buildTrace (2, violetCol(), 2.00f, 0.26f, 0.04f, true);
                }
            }
            else
            {
                // Curve view: unity dashed diagonal
                const float dashUnity[2] { 4.0f * s, 5.0f * s };
                g.setColour (colour::textDim);
                g.drawDashedLine ({ geom.px (kPlotX), geom.py (kPlotBottom), geom.px (kPlotX + kPlotW), geom.py (kPlotY) },
                                  dashUnity, 2, std::max (0.8f, 1.0f * s));

                // Wet static transfer response (becomes unity on bypass)
                juce::Path curve;
                for (int i = 0; i <= 240; ++i)
                {
                    const float m = static_cast<float> (i) * 0.25f - 60.0f;
                    const float chg = isActive ? dsp::mrCompressor::staticGainChangeDb (m, threshDb, ratio, kneeDb, limitMode) : 0.0f;
                    const float px = geom.px (dbToPlotX (m));
                    const float py = geom.py (dbToPlotY (m + chg));
                    if (i == 0) curve.startNewSubPath (px, py);
                    else        curve.lineTo (px, py);
                }

                juce::Path fill (curve);
                fill.lineTo (geom.px (kPlotX + kPlotW), geom.py (kPlotBottom));
                fill.lineTo (geom.px (kPlotX), geom.py (kPlotBottom));
                fill.closeSubPath();
                juce::ColourGradient grad (aquaCol().withAlpha (0.58f), 0.0f, geom.py (kPlotY),
                                           aquaCol().withAlpha (0.06f), 0.0f, geom.py (kPlotBottom), false);
                g.setGradientFill (grad);
                g.fillPath (fill);

                g.setColour (aquaCol());
                g.strokePath (curve, juce::PathStrokeType (std::max (1.6f, 2.8f * s),
                                                           juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));

                // Vertical dashed gold threshold line
                const float xTh = geom.px (dbToPlotX (threshDb));
                const float dashV[2] { 4.0f * s, 4.0f * s };
                g.setColour (goldCol());
                g.drawDashedLine ({ xTh, geom.py (kPlotY), xTh, geom.py (kPlotBottom) },
                                  dashV, 2, std::max (0.8f, 1.0f * s));

                // Live detector operating point dot
                const float detDb = std::clamp (displayDetectorDb, -60.0f, 0.0f);
                const float detChg = isActive ? dsp::mrCompressor::staticGainChangeDb (detDb, threshDb, ratio, kneeDb, limitMode) : 0.0f;
                const float opX = geom.px (dbToPlotX (detDb));
                const float opY = geom.py (dbToPlotY (detDb + detChg));
                const float opR = std::max (3.0f, 5.3f * s);
                g.setColour (colour::accent);
                g.fillEllipse (opX - opR, opY - opR, opR * 2.0f, opR * 2.0f);
                g.setColour (cPlot());
                g.drawEllipse (opX - opR, opY - opR, opR * 2.0f, opR * 2.0f, std::max (1.1f, 1.9f * s));
            }
        }

        // Draggable horizontal dashed gold Threshold line + pill badge
        const float dashH[2] { 6.0f * s, 4.0f * s };
        g.setColour (goldCol());
        g.drawDashedLine ({ geom.px (kPlotX), geom.py (yThresh), geom.px (kPlotX + kPlotW), geom.py (yThresh) },
                          dashH, 2, std::max (1.0f, 1.4f * s));

        const auto pill = geom.rectF (540.0f, yThresh - 9.0f, 78.0f, 18.0f);
        g.setColour (goldCol());
        g.fillRoundedRectangle (pill, 4.0f * s);
        g.setColour (textOnColour (goldCol()));
        g.setFont (font (std::max (7.2f, 11.0f * s), Weight::semibold));
        g.drawText (formatParamValue (dsp::mrCompressor::thresholdIndex, threshDb, false),
                    geom.rect (540.0f, yThresh - 9.0f, 78.0f, 18.0f), juce::Justification::centred, false);
    }

    void MrCompressorView::paintAnalogVuMeter (juce::Graphics& g, const LayoutGeom& geom,
                                               juce::Rectangle<float> bounds, float grDb, bool active) const
    {
        const float s = geom.s;
        const bool small = geom.small;
        const bool hc = isHighContrastLook();
        const bool lit = active && ! hc;
        const float backing = std::clamp (static_cast<float> (g.getInternalContext().getPhysicalPixelScaleFactor()), 1.0f, 3.0f);

        const int wPx = std::max (24, juce::roundToInt (bounds.getWidth()));
        const int hPx = std::max (16, juce::roundToInt (bounds.getHeight()));

        if (! meterCache.image.isValid() || meterCache.widthPx != wPx || meterCache.heightPx != hPx
            || std::fabs (meterCache.backingScale - backing) > 0.01f
            || meterCache.lit != lit || meterCache.active != active || meterCache.small != small
            || meterCache.lookGen != lookGeneration)
        {
            const int imgW = std::max (24, juce::roundToInt (static_cast<float> (wPx) * backing));
            const int imgH = std::max (16, juce::roundToInt (static_cast<float> (hPx) * backing));
            meterCache.image = juce::Image (juce::Image::ARGB, imgW, imgH, true);
            meterCache.widthPx = wPx;
            meterCache.heightPx = hPx;
            meterCache.backingScale = backing;
            meterCache.lit = lit;
            meterCache.active = active;
            meterCache.small = small;
            meterCache.lookGen = lookGeneration;

            juce::Graphics mg (meterCache.image);
            mg.addTransform (juce::AffineTransform::scale (backing));

            // 190 x 98 logical reference face scaled into bounds (1.41x at 100%)
            const float sx = static_cast<float> (wPx) / 190.0f;
            const float sy = static_cast<float> (hPx) / 98.0f;
            const float ms = std::min (sx, sy);

            // Outer recessed bezel
            const juce::Rectangle<float> outer (0.0f, 0.0f, static_cast<float> (wPx), static_cast<float> (hPx));
            mg.setColour (cShade());
            mg.fillRoundedRectangle (outer, 7.0f * ms);
            mg.setColour (cStroke());
            mg.drawRoundedRectangle (outer.reduced (0.5f), 7.0f * ms, std::max (0.8f, 1.0f * ms));

            // Inner glass face (4, 4, 182, 90)
            const juce::Rectangle<float> inner (4.0f * sx, 4.0f * sy, 182.0f * sx, 90.0f * sy);
            if (lit)
            {
                juce::ColourGradient paper (vuPaperCentre(),
                                            inner.getX() + inner.getWidth() * 0.48f,
                                            inner.getY() + inner.getHeight() * 0.28f,
                                            vuPaperEdge(),
                                            inner.getX() + inner.getWidth() * 1.15f,
                                            inner.getY() + inner.getHeight() * 0.95f, true);
                paper.addColour (0.50, vuPaperMid());
                mg.setGradientFill (paper);
                mg.fillRoundedRectangle (inner, 4.0f * ms);
            }
            else
            {
                mg.setColour (active ? cPlot() : cRaised());
                mg.fillRoundedRectangle (inner, 4.0f * ms);
            }

            juce::Path glassClip;
            glassClip.addRoundedRectangle (inner, 4.0f * ms);
            mg.reduceClipRegion (glassClip);

            const float opacity = active ? 1.0f : 0.72f;
            const auto inkCol = (lit ? vuPaperInk() : colour::text).withMultipliedAlpha (opacity);
            const auto redCol = (lit ? vuPaperRed() : colour::danger).withMultipliedAlpha (opacity);

            // Pivot at local (95, 92) -> logical (667 + 95*1.41, 113 + 92*1.41) = (801, 243)
            const float cx = 95.0f * sx;
            const float cy = 92.0f * sy;
            constexpr float angMin  = -0.68f;
            constexpr float angZero =  0.42f;
            constexpr float angMax  =  0.68f;

            // Main dark scale arc (-20..0), red end zone (0..+3), inner fine arc
            {
                juce::Path mainArc;
                addVuEllipticalArc (mainArc, cx, cy, 59.0f * ms, angMin, angZero);
                mg.setColour (inkCol);
                mg.strokePath (mainArc, juce::PathStrokeType (std::max (0.9f, 1.45f * ms),
                                                              juce::PathStrokeType::curved,
                                                              juce::PathStrokeType::rounded));

                juce::Path redArc;
                addVuEllipticalArc (redArc, cx, cy, 59.0f * ms, angZero, angMax, 16);
                mg.setColour (redCol);
                mg.strokePath (redArc, juce::PathStrokeType (std::max (1.6f, 3.1f * ms),
                                                             juce::PathStrokeType::curved,
                                                             juce::PathStrokeType::rounded));

                juce::Path subArc;
                addVuEllipticalArc (subArc, cx, cy, 54.0f * ms, angMin, angMax);
                mg.setColour (inkCol);
                mg.strokePath (subArc, juce::PathStrokeType (std::max (0.4f, 0.52f * ms)));
            }

            auto isMajorTick = [small] (int k) noexcept -> bool
            {
                if (small)
                    return k == -20 || k == -10 || k == -5 || k == 0 || k == 3;
                return k == -20 || k == -10 || k == -7 || k == -5 || k == -3 || k == -2 || k == -1 || k == 0 || k == 3;
            };

            mg.setFont (font (std::max (6.2f, (small ? 11.4f : 9.0f) * ms), Weight::semibold));
            for (int k = -20; k <= 3; ++k)
            {
                const bool major = isMajorTick (k);
                if (! major && (small || (k < -10 && (k % 2 != 0))))
                    continue;
                const float ang = k > 0 ? (angZero + (angMax - angZero) * (static_cast<float> (k) / 3.0f))
                                        : grDbToNeedleAngleRad (static_cast<float> (k));
                const auto col = k > 0 ? redCol : inkCol;
                const auto p1 = vuArcPoint (cx, cy, 57.5f * ms, ang);
                const auto p2 = vuArcPoint (cx, cy, (major ? 63.5f : 60.5f) * ms, ang);
                mg.setColour (col);
                mg.drawLine ({ p1, p2 }, std::max (0.65f, (major ? 1.18f : 0.85f) * ms));

                if (major)
                {
                    const float lblR = (k == -2 && ! small) ? 79.0f : 70.5f;
                    const auto lp = vuArcPoint (cx, cy, lblR * ms, ang);
                    const juce::String txt = (k == 3) ? "+3" : juce::String (k);
                    mg.drawText (txt,
                                 juce::Rectangle<float> (28.0f * ms, 12.0f * ms).withCentre ({ lp.x, lp.y + 0.4f * ms }).toNearestInt(),
                                 juce::Justification::centred, false);
                }
            }

            // Bottom-left face engraving: "GR  VU" or "BYPASS"
            mg.setColour (inkCol);
            mg.setFont (font (std::max (6.8f, (small ? 12.6f : 11.0f) * ms), Weight::semibold));
            mg.drawText (active ? "GR  VU" : "BYPASS",
                         juce::Rectangle<float> (15.0f * sx, 72.0f * sy, 76.0f * sx, 16.0f * sy).toNearestInt(),
                         juce::Justification::centredLeft, false);
        }

        // Blit static cached meter artwork
        g.drawImage (meterCache.image, bounds);

        // Draw live needle + shadow + pivot dome on top (clipped to inner glass)
        {
            juce::Graphics::ScopedSaveState clipState (g);
            const float sx = bounds.getWidth() / 190.0f;
            const float sy = bounds.getHeight() / 98.0f;
            const float ms = std::min (sx, sy);
            const juce::Rectangle<float> inner (bounds.getX() + 4.0f * sx, bounds.getY() + 4.0f * sy,
                                                182.0f * sx, 90.0f * sy);
            juce::Path glassClip;
            glassClip.addRoundedRectangle (inner, 4.0f * ms);
            g.reduceClipRegion (glassClip);

            const float opacity = active ? 1.0f : 0.72f;
            const auto inkCol = (lit ? vuPaperInk() : colour::text).withMultipliedAlpha (opacity);
            const float cx = bounds.getX() + 95.0f * sx;
            const float cy = bounds.getY() + 92.0f * sy;
            const float angleRad = grDbToNeedleAngleRad (active ? grDb : 0.0f);

            auto xformPt = [&] (float lx, float ly) noexcept -> juce::Point<float>
            {
                const float ca = std::cos (angleRad);
                const float sa = std::sin (angleRad);
                const float rx = lx * ca - ly * sa;
                const float ry = lx * sa + ly * ca;
                return { cx + 1.78f * rx * ms, cy + ry * ms };
            };

            g.setColour (colour::onContent.withAlpha (0.16f * opacity));
            g.drawLine ({ xformPt (0.85f, -4.0f), xformPt (0.85f, -61.0f) }, std::max (1.2f, 2.2f * s));
            g.setColour (inkCol);
            g.drawLine ({ xformPt (0.0f, -4.0f), xformPt (0.0f, -62.0f) }, std::max (1.0f, 1.75f * s));

            // Pivot dome: M 81 93 q 3 -11 14 -11 t 14 11 Z
            juce::Path dome;
            dome.startNewSubPath (bounds.getX() + 81.0f * sx, bounds.getY() + 93.0f * sy);
            dome.quadraticTo (bounds.getX() + 84.0f * sx, bounds.getY() + 82.0f * sy,
                              bounds.getX() + 95.0f * sx, bounds.getY() + 82.0f * sy);
            dome.quadraticTo (bounds.getX() + 106.0f * sx, bounds.getY() + 82.0f * sy,
                              bounds.getX() + 109.0f * sx, bounds.getY() + 93.0f * sy);
            dome.closeSubPath();
            g.setColour (inkCol);
            g.fillPath (dome);
        }
    }

    void MrCompressorView::paintVuCard (juce::Graphics& g, const LayoutGeom& geom) const
    {
        const float s = geom.s;
        const bool isActive = ! bypassed;

        // Card frame (654, 69, 294, 246)
        const auto card = geom.rectF (654.0f, 69.0f, 294.0f, 246.0f);
        g.setColour (cPanel());
        g.fillRoundedRectangle (card, 10.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (card, 10.0f * s, std::max (0.8f, 1.0f * s));

        // Header row: "GAIN REDUCTION" + unclamped signed readout
        g.setColour (colour::text);
        auto tagFont = font (std::max (7.2f, 10.7f * s), Weight::semibold);
        tagFont.setExtraKerningFactor (0.10f);
        g.setFont (tagFont);
        g.drawText ("GAIN REDUCTION", geom.rect (670.0f, 82.0f, 146.0f, 22.0f), juce::Justification::centredLeft, false);

        g.setColour (isActive ? goldCol() : colour::textDim);
        g.setFont (monoFont (std::max (9.5f, 17.0f * s)));
        g.drawText (formatGainReduction (isActive ? displayGrDb : 0.0f),
                    geom.rect (814.0f, 79.0f, 118.0f, 26.0f), juce::Justification::centredRight, false);

        // Permanent analog GR VU meter: 190 x 98 scaled by 1.41 at (667, 113)
        const auto vuBounds = geom.rectF (667.0f, 113.0f, 190.0f * 1.41f, 98.0f * 1.41f);
        paintAnalogVuMeter (g, geom, vuBounds, isActive ? displayGrDb : 0.0f, isActive);

        // Hairline divider
        g.setColour (cHair());
        g.drawLine (geom.px (668.0f), geom.py (262.0f), geom.px (934.0f), geom.py (262.0f), std::max (0.8f, 1.0f * s));

        // Sidechain row
        g.setColour (colour::textDim);
        g.setFont (tagFont);
        g.drawText ("SIDECHAIN", geom.rect (670.0f, 272.0f, 88.0f, 32.0f), juce::Justification::centredLeft, false);

        const bool missingRoute = (sidechainChannel > 0 && ! sidechainChannelValid);
        const auto scRect = geom.rectF (763.0f, 272.0f, 171.0f, 32.0f);
        g.setColour (cRaised());
        g.fillRoundedRectangle (scRect, 6.0f * s);
        g.setColour (missingRoute ? colour::warning : cStroke());
        g.drawRoundedRectangle (scRect, 6.0f * s, std::max (0.8f, 1.0f * s));

        drawLocalIcon (g, LocalIcon::waveSine,
                       juce::Rectangle<float> (18.0f * s, 18.0f * s).withCentre ({ geom.px (780.0f), geom.py (288.0f) }),
                       missingRoute ? colour::warning : colour::accent, 1.8f);

        g.setColour (missingRoute ? readableTone (colour::warning) : colour::text);
        g.setFont (font (std::max (7.5f, 12.6f * s), Weight::semibold));
        g.drawText (sidechainDisplayText(), geom.rect (796.0f, 272.0f, 108.0f, 32.0f), juce::Justification::centredLeft, true);

        drawLocalIcon (g, LocalIcon::chevronDown,
                       juce::Rectangle<float> (15.0f * s, 15.0f * s).withCentre ({ geom.px (917.0f), geom.py (288.0f) }),
                       colour::textDim, 1.8f);
    }

    void MrCompressorView::paintControlGroups (juce::Graphics& g, const LayoutGeom& geom) const
    {
        const float s = geom.s;
        const bool small = geom.small;
        const bool isActive = ! bypassed;

        struct GroupDef { float x, w; const char* title; juce::Colour col; };
        const std::array<GroupDef, 3> groups {{
            {  12.0f, 464.0f, "LOUDNESS", aquaCol()   },
            { 486.0f, 268.0f, "ENVELOPE", violetCol() },
            { 764.0f, 184.0f, "OUTPUT",   goldCol()   }
        }};

        auto tagFont = font (std::max (7.2f, 10.7f * s), Weight::semibold);
        tagFont.setExtraKerningFactor (0.10f);

        for (const auto& grp : groups)
        {
            const auto card = geom.rectF (grp.x, 326.0f, grp.w, 170.0f);
            g.setColour (cPanel());
            g.fillRoundedRectangle (card, 10.0f * s);
            g.setColour (cHair());
            g.drawRoundedRectangle (card, 10.0f * s, std::max (0.8f, 1.0f * s));

            g.setColour (grp.col);
            g.setFont (tagFont);
            g.drawText (grp.title, geom.rect (grp.x + 14.0f, 332.0f, 120.0f, 22.0f), juce::Justification::centredLeft, false);

            g.setColour (cHair());
            g.drawLine (geom.px (grp.x + 12.0f), geom.py (359.0f), geom.px (grp.x + grp.w - 12.0f), geom.py (359.0f),
                        std::max (0.8f, 1.0f * s));
        }

        // Comp / Limit buttons (337, 332, 60, 22) and (402, 332, 60, 22)
        for (int j = 0; j < 2; ++j)
        {
            const bool on = (limitMode ? 1 : 0) == j;
            const auto br = geom.rectF (337.0f + 65.0f * static_cast<float> (j), 332.0f, 60.0f, 22.0f);
            g.setColour (on ? colour::accent : cRaised());
            g.fillRoundedRectangle (br, 6.0f * s);
            g.setColour (on ? colour::accent : cHair());
            g.drawRoundedRectangle (br, 6.0f * s, std::max (0.8f, 1.0f * s));
            g.setColour (on ? colour::onAccent : colour::text);
            g.setFont (font (std::max (7.2f, 11.5f * s), Weight::semibold));
            g.drawText (kModeNames[static_cast<size_t> (j)],
                        geom.rect (337.0f + 65.0f * static_cast<float> (j), 332.0f, 60.0f, 22.0f),
                        juce::Justification::centred, false);
        }

        // Release envelope curve dropdown (615, 332, 127, 22)
        const auto shRect = geom.rectF (615.0f, 332.0f, 127.0f, 22.0f);
        g.setColour (cRaised());
        g.fillRoundedRectangle (shRect, 5.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (shRect, 5.0f * s, std::max (0.8f, 1.0f * s));
        g.setColour (colour::text);
        g.setFont (font (std::max (7.2f, 11.5f * s), Weight::semibold));
        g.drawText (kShapeNames[static_cast<size_t> (std::clamp (releaseShape, 0, 2))],
                    geom.rect (623.0f, 332.0f, 96.0f, 22.0f), juce::Justification::centredLeft, true);
        drawLocalIcon (g, LocalIcon::chevronDown,
                       juce::Rectangle<float> (13.0f * s, 13.0f * s).withCentre ({ geom.px (728.0f), geom.py (343.0f) }),
                       colour::textDim, 1.8f);

        // Dial labels (above each of the 10 dials)
        g.setFont (font (std::max (7.5f, (small ? 14.0f : 12.6f) * s), Weight::semibold));
        for (size_t slot = 0; slot < 10; ++slot)
        {
            const int pIdx = kVisualParamIdx[slot];
            const bool enabled = isActive && ! (pIdx == dsp::mrCompressor::ratioIndex && limitMode);
            g.setColour (enabled ? colour::text : colour::text.interpolatedWith (colour::textDim, 0.60f));
            const float cx = kDialCenterXs[slot];
            g.drawText (small ? kDialLabelsCompact[slot] : kDialLabelsFull[slot],
                        geom.rect (cx - 42.0f, 366.0f, 84.0f, 19.0f), juce::Justification::centred, false);
        }
    }

    void MrCompressorView::paintFooter (juce::Graphics& g, const LayoutGeom& geom) const
    {
        const float s = geom.s;
        const bool small = geom.small;

        // Top hairline divider
        g.setColour (cHair());
        g.drawLine (geom.px (12.0f), geom.py (505.0f), geom.px (948.0f), geom.py (505.0f), std::max (0.8f, 1.0f * s));

        // 1. Controls - 12 pill button (12, 511, 118, 26)
        const auto ctrlR = geom.rectF (12.0f, 511.0f, 118.0f, 26.0f);
        g.setColour (isControlsDrawerOpen() ? colour::accentSoft : cRaised());
        g.fillRoundedRectangle (ctrlR, 6.0f * s);
        g.setColour (isControlsDrawerOpen() ? colour::accent : cStroke());
        g.drawRoundedRectangle (ctrlR, 6.0f * s, std::max (0.8f, 1.0f * s));
        drawLocalIcon (g, LocalIcon::listDetails,
                       juce::Rectangle<float> (14.0f * s, 14.0f * s).withCentre ({ geom.px (27.0f), geom.py (524.0f) }),
                       colour::textDim, 1.8f);
        g.setColour (colour::text);
        g.setFont (font (std::max (7.5f, (small ? 13.8f : 11.9f) * s), Weight::semibold));
        g.drawText (small ? "12 params" : ("Controls" + utf8Middot() + "12"),
                    geom.rect (38.0f, 511.0f, 88.0f, 26.0f), juce::Justification::centredLeft, false);

        // 2. Init / Save / Delete / Help actions
        g.setFont (font (std::max (7.5f, (small ? 13.5f : 12.0f) * s), Weight::semibold));
        g.setColour (colour::text);
        g.drawText ("Init", geom.rect (134.0f, 511.0f, 42.0f, 26.0f), juce::Justification::centred, false);

        drawLocalIcon (g, LocalIcon::save,
                       juce::Rectangle<float> (14.0f * s, 14.0f * s).withCentre ({ geom.px (192.0f), geom.py (524.0f) }),
                       colour::textDim, 1.8f);
        g.setColour (colour::text);
        g.drawText ("Save", geom.rect (203.0f, 511.0f, 38.0f, 26.0f), juce::Justification::centredLeft, false);

        const bool canDel = deleteBtn->isEnabled();
        g.setColour (canDel ? colour::text : cPanel().interpolatedWith (colour::text, 0.54f));
        g.drawText ("Delete", geom.rect (246.0f, 511.0f, 54.0f, 26.0f), juce::Justification::centred, false);

        drawLocalIcon (g, LocalIcon::infoCircle,
                       juce::Rectangle<float> (14.0f * s, 14.0f * s).withCentre ({ geom.px (317.0f), geom.py (524.0f) }),
                       isHelpOpen() ? colour::accent : colour::textDim, 1.8f);
        g.setColour (isHelpOpen() ? readableTone (colour::accent) : colour::text);
        g.drawText ("Help", geom.rect (328.0f, 511.0f, 36.0f, 26.0f), juce::Justification::centredLeft, false);

        // 3. Center host channel tag
        g.setColour (colour::textDim);
        g.setFont (font (std::max (7.5f, 12.2f * s), Weight::semibold));
        g.drawText (channelLabelText(), geom.rect (372.0f, 511.0f, 194.0f, 26.0f), juce::Justification::centred, true);

        // 4. Undo / Redo arrows
        drawLocalIcon (g, LocalIcon::undoArrow,
                       juce::Rectangle<float> (18.0f * s, 18.0f * s).withCentre ({ geom.px (591.0f), geom.py (524.0f) }),
                       studio.canUndo() ? colour::text : colour::textDim.withAlpha (0.55f), 1.7f);
        drawLocalIcon (g, LocalIcon::redoArrow,
                       juce::Rectangle<float> (18.0f * s, 18.0f * s).withCentre ({ geom.px (628.0f), geom.py (524.0f) }),
                       studio.canRedo() ? colour::text : colour::textDim.withAlpha (0.55f), 1.7f);

        // 5. Post-mix output peak readout pill (668, 511, 130, 29)
        const auto outR = geom.rectF (668.0f, 511.0f, 130.0f, 29.0f);
        g.setColour (cPlot());
        g.fillRoundedRectangle (outR, 5.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (outR, 5.0f * s, std::max (0.8f, 1.0f * s));
        g.setColour (colour::textDim);
        g.setFont (font (std::max (7.0f, 10.8f * s), Weight::semibold));
        g.drawText ("OUT", geom.rect (677.0f, 511.0f, 36.0f, 29.0f), juce::Justification::centredLeft, false);

        const bool clipping = displayOutPeakDb >= 0.0f;
        g.setColour (clipping ? colour::danger : aquaCol());
        g.setFont (monoFont (std::max (7.5f, 12.2f * s)));
        g.drawText (formatOutputPeak (displayOutPeakDb),
                    geom.rect (712.0f, 511.0f, 78.0f, 29.0f), juce::Justification::centredRight, false);

        // 6. Zoom readout & Resize grip
        tabler::draw (g, tabler::Icon::zoomIn,
                      juce::Rectangle<float> (17.0f * s, 17.0f * s).withCentre ({ geom.px (824.0f), geom.py (525.0f) }),
                      colour::textDim, 1.8f);
        const int zoomPct = juce::roundToInt ((draggingScale ? liveDragScale : currentScale()) * 100.0f);
        g.setColour (colour::text);
        g.setFont (font (std::max (7.5f, 12.5f * s), Weight::semibold));
        g.drawText (juce::String (zoomPct) + "%", geom.rect (839.0f, 511.0f, 46.0f, 28.0f), juce::Justification::centredLeft, false);
        drawLocalIcon (g, LocalIcon::chevronDown,
                       juce::Rectangle<float> (14.0f * s, 14.0f * s).withCentre ({ geom.px (894.0f), geom.py (525.0f) }),
                       colour::textDim, 1.8f);
        tabler::draw (g, tabler::Icon::resizeCorner,
                      juce::Rectangle<float> (18.0f * s, 18.0f * s).withCentre ({ geom.px (931.0f), geom.py (525.0f) }),
                      colour::textDim, 1.8f);
    }

    void MrCompressorView::paintLiveDragOverlay (juce::Graphics& g, const LayoutGeom& geom) const
    {
        if (! showingDragTip)
            return;
        const float s = geom.s;
        const juce::String text = activeDragLabel + ": " + activeDragValue;
        const auto f = monoFont (std::max (9.0f, 11.5f * s));
        const float w = std::max (86.0f * s, static_cast<float> (juce::GlyphArrangement::getStringWidthInt (f, text)) + 16.0f * s);
        const float h = 22.0f * s;
        float x = std::clamp (activeDragAnchor.x - w * 0.5f, 6.0f, static_cast<float> (getWidth()) - w - 6.0f);
        float y = std::clamp (activeDragAnchor.y - 46.0f * s, 6.0f, static_cast<float> (getHeight()) - h - 6.0f);
        const juce::Rectangle<float> tip (x, y, w, h);

        g.setColour (cPlot().withAlpha (0.94f));
        g.fillRoundedRectangle (tip, 5.0f * s);
        g.setColour (colour::accent);
        g.drawRoundedRectangle (tip, 5.0f * s, 1.2f);
        g.setColour (colour::text);
        g.setFont (f);
        g.drawText (text, tip.toNearestInt(), juce::Justification::centred, false);
    }

    void MrCompressorView::paint (juce::Graphics& g)
    {
        const auto geom = computeGeom();
        const float s = geom.s;

        // Fill letterbox margin cleanly
        g.fillAll (cBase());

        // Outer rounded chassis (1, 1, 958, 546, rx=14)
        const auto chassis = geom.rectF (1.0f, 1.0f, 958.0f, 546.0f);
        g.setColour (cBase());
        g.fillRoundedRectangle (chassis, 14.0f * s);
        g.setColour (cStroke());
        g.drawRoundedRectangle (chassis, 14.0f * s, std::max (0.9f, 1.2f * s));

        paintHeader (g, geom);
        paintAnalyzerCard (g, geom);
        paintVuCard (g, geom);
        paintControlGroups (g, geom);
        paintFooter (g, geom);
        paintLiveDragOverlay (g, geom);
    }
}
