#include "MrComperoView.h"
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
#include <map>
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

        // Visual dial order per stage (note: stored param order puts hpf [4/13] before makeup [5/14])
        constexpr std::array<std::array<int, 6>, 2> kStageDialParamIdx {{
            { dsp::mrCompero::s1ThresholdIndex, dsp::mrCompero::s1RatioIndex,
              dsp::mrCompero::s1AttackIndex,    dsp::mrCompero::s1ReleaseIndex,
              dsp::mrCompero::s1MakeupIndex,    dsp::mrCompero::s1HpfIndex },
            { dsp::mrCompero::s2ThresholdIndex, dsp::mrCompero::s2RatioIndex,
              dsp::mrCompero::s2AttackIndex,    dsp::mrCompero::s2ReleaseIndex,
              dsp::mrCompero::s2MakeupIndex,    dsp::mrCompero::s2HpfIndex }
        }};

        constexpr std::array<std::array<int, 3>, 2> kStageCircuitParamIdx {{
            { dsp::mrCompero::s1VcaIndex, dsp::mrCompero::s1FetIndex, dsp::mrCompero::s1OptoIndex },
            { dsp::mrCompero::s2VcaIndex, dsp::mrCompero::s2FetIndex, dsp::mrCompero::s2OptoIndex }
        }};

        constexpr std::array<float, 6> kStageDialXs { 67.0f, 169.0f, 271.0f, 373.0f, 475.0f, 577.0f };
        constexpr std::array<float, 3> kCircuitXs   { 129.0f, 210.0f, 291.0f };
        constexpr std::array<const char*, 3> kCircuitNames { "VCA", "FET", "OPTO" };
        constexpr std::array<const char*, 6> kDialLabelsFull    { "Threshold", "Ratio", "Attack", "Release", "Make-up", "SC HPF" };
        constexpr std::array<const char*, 6> kDialLabelsCompact { "Thresh",    "Ratio", "Atk",    "Rel",     "Gain",    "HPF" };

        // Live semantic surface & contrast tokens (zero hardcoded hex, reacts to all 14 Looks + custom JSON)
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

        // Token-derived warm incandescent analog VU face (never hardcoded hex)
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

        // UTF-8 safe special characters (pure ASCII source files)
        [[nodiscard]] inline juce::String utf8Minus()    { return juce::String::fromUTF8 ("\xE2\x88\x92"); }
        [[nodiscard]] inline juce::String utf8Middot()   { return juce::String::fromUTF8 (" \xC2\xB7 "); }
        [[nodiscard]] inline juce::String utf8Times()    { return juce::String::fromUTF8 ("\xC3\x97"); }
        [[nodiscard]] inline juce::String utf8OneThird() { return juce::String::fromUTF8 ("\xE2\x85\x93"); }
        [[nodiscard]] inline juce::String utf8Ellipsis() { return juce::String::fromUTF8 ("\xE2\x80\xA6"); }

        // Additional Tabler 24x24 outline icons matching Mr-Compero-v5.1.svg
        enum class LocalIcon { chevronDown, heartbeat, waveformBars, listDetails, save, infoCircle };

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
                case LocalIcon::heartbeat:
                    p.startNewSubPath (3.0f, 12.0f);
                    p.lineTo (7.5f, 12.0f);
                    p.lineTo (9.0f, 6.0f);
                    p.lineTo (13.0f, 18.0f);
                    p.lineTo (15.0f, 9.0f);
                    p.lineTo (16.5f, 12.0f);
                    p.lineTo (21.0f, 12.0f);
                    break;
                case LocalIcon::waveformBars:
                    p.startNewSubPath (4.0f, 10.5f);  p.lineTo (4.0f, 13.5f);
                    p.startNewSubPath (8.0f, 7.0f);   p.lineTo (8.0f, 17.0f);
                    p.startNewSubPath (12.0f, 8.0f);  p.lineTo (12.0f, 16.0f);
                    p.startNewSubPath (16.0f, 4.0f);  p.lineTo (16.0f, 20.0f);
                    p.startNewSubPath (20.0f, 10.0f); p.lineTo (20.0f, 14.0f);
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
            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
            for (size_t i = 0; i < specs.size() && i < values.size(); ++i)
            {
                if (std::string_view (specs[i].id) == "power")
                    continue;
                const float now = readParamValue (e, specs[i].id, specs[i].defaultValue);
                const float tol = 0.002f * std::max (1.0f, std::fabs (values[i]));
                if (std::fabs (now - values[i]) > tol)
                    return false;
            }
            return true;
        }

        [[nodiscard]] bool paramsMatchDefaults (const model::Effect& e)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
            for (const auto& sp : specs)
            {
                if (std::string_view (sp.id) == "power")
                    continue;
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
            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
            const auto& sp = specs[static_cast<size_t> (paramIndex)];
            if (paramIndex == dsp::mrCompero::mixIndex)
                return fine ? 0.005 : 0.02;
            if (std::string_view (sp.unit) == "Hz")
                return fine ? 1.0 : 5.0;
            if (std::string_view (sp.unit) == "ms")
                return fine ? 0.1 : 1.0;
            if (std::string_view (sp.unit) == "s")
                return fine ? 0.01 : 0.05;
            if (std::string_view (sp.unit) == ":1")
                return fine ? 0.1 : 0.5;
            return fine ? 0.1 : 0.5;
        }

        [[nodiscard]] bool parseComperoParamText (int paramIndex, const juce::String& raw, double& outVal)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
            if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
                return false;
            const auto& sp = specs[static_cast<size_t> (paramIndex)];

            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            if (s.isEmpty())
                return false;

            if (sp.toggle)
            {
                if (s == "on" || s == "1" || s == "true" || s == "yes" || s == "4x" || s == "4")
                {
                    outVal = 1.0;
                    return true;
                }
                if (s == "off" || s == "0" || s == "false" || s == "no" || s == "1x")
                {
                    outVal = 0.0;
                    return true;
                }
                return false;
            }

            const std::string_view unit (sp.unit);
            if (unit == "Hz" && (s == "off" || s == "bypass"))
            {
                outVal = 20.0;
                return true;
            }
            if (unit == ":1" && (s == "color" || s == "1:1 color" || s == "1.0:1 color" || s == "1:1"))
            {
                outVal = 1.0;
                return true;
            }

            bool isKhz = false;
            bool isMs = false;
            bool isSec = false;
            if (unit == "Hz" && s.endsWith ("khz"))
            {
                isKhz = true;
                s = s.dropLastCharacters (3).trim();
            }
            else if (unit == "ms" || unit == "s")
            {
                if (s.endsWith ("ms"))
                {
                    isMs = true;
                    s = s.dropLastCharacters (2).trim();
                }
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
                s = s.replace ("color", "").trim();
            }

            s = s.replace ("db", "").replace ("hz", "").replace ("%", "").replace ("+", "").trim();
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
            if (paramIndex == dsp::mrCompero::mixIndex)
                v = parsed * 0.01; // Mix text entry is always 0..100% -> 0..1 storage
            else if (unit == "Hz" && isKhz)
                v = parsed * 1000.0;
            else if (unit == "ms" && isSec)
                v = parsed * 1000.0;
            else if (unit == "s" && isMs)
                v = parsed * 0.001;

            outVal = juce::jlimit (static_cast<double> (sp.min), static_cast<double> (sp.max), v);
            return true;
        }

        // Elliptical arc point for analog VU meter (horizontal stretch 1.78 matching SVG)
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
    float MrComperoView::grDbToNeedleAngleRad (float grDb) noexcept
    {
        const float clamped = std::clamp (std::isfinite (grDb) ? grDb : 0.0f, -20.0f, 0.0f);
        return -0.68f + 1.10f * (1.0f - std::pow (-clamped / 20.0f, 0.68f));
    }

    juce::String MrComperoView::formatGainReduction (float grDb) noexcept
    {
        if (! std::isfinite (grDb) || grDb > -0.05f)
            return "0.0 dB";
        return juce::String (grDb, 1) + " dB";
    }

    juce::String MrComperoView::formatParamValue (int paramIndex, double val, bool compact)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return {};
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        if (paramIndex == dsp::mrCompero::mixIndex)
        {
            const double pct = std::round (val * 1000.0) * 0.1;
            const bool isWhole = std::fabs (pct - std::round (pct)) < 0.05;
            return (isWhole ? juce::String (juce::roundToInt (pct)) : juce::String (pct, 1)) + "%";
        }
        if (paramIndex == dsp::mrCompero::oversample4xIndex)
            return val >= 0.5 ? ("4" + utf8Times()) : ("1" + utf8Times());
        if (sp.toggle)
            return val >= 0.5 ? "On" : "Off";

        const std::string_view unit (sp.unit);
        if (unit == ":1")
        {
            if (val <= 1.02)
                return compact ? "1:1" : "1:1 Color";
            return juce::String (val, 1) + ":1";
        }
        if (unit == "Hz")
            return val <= 20.5 ? "Off" : (juce::String (juce::roundToInt (val)) + " Hz");
        if (unit == "ms")
        {
            const double r1 = std::round (val * 10.0) * 0.1;
            const bool whole = (r1 >= 10.0) || std::fabs (r1 - std::round (r1)) < 0.05;
            return (whole ? juce::String (juce::roundToInt (r1)) : juce::String (r1, 1)) + " ms";
        }
        if (unit == "s")
            return juce::String (val, 2) + " s";
        // dB values (Threshold, Make-up, Input)
        const double rounded = std::round (val * 10.0) * 0.1;
        if (std::fabs (rounded) < 0.05)
            return "0.0 dB";
        return (rounded > 0.0 ? "+" : "") + juce::String (rounded, 1) + " dB";
    }

    juce::String MrComperoView::blendSummaryText (bool vca, bool fet, bool opto, bool compact)
    {
        const int active = (vca ? 1 : 0) + (fet ? 1 : 0) + (opto ? 1 : 0);
        if (active == 0)
            return compact ? "Bypassed" : "Stage bypassed";
        if (active == 1)
        {
            if (compact)
                return "100%";
            return vca ? "100% VCA" : (fet ? "100% FET" : "100% OPTO");
        }
        if (active == 2)
            return compact ? "50/50" : "50 / 50";
        return utf8OneThird() + " each";
    }

    // =========================================================================================
    // Interactive v5.1 ActionButton (transparent hitbox or self-drawn pill/icon button)
    // =========================================================================================
    struct MrComperoView::ActionButton final : public juce::Component, public juce::SettableTooltipClient
    {
        ActionButton (MrComperoView& o, juce::String accessTitle, juce::String tip)
            : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle (accessTitle);
            setTooltip (tip);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setRepaintsOnMouseActivity (true);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float rad = std::clamp (6.0f * owner.currentScale(), 3.0f, 10.0f);
            if (isEnabled() && (hovered || pressed))
            {
                g.setColour (colour::accent.withAlpha (pressed ? 0.16f : 0.09f));
                g.fillRoundedRectangle (r, rad);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (0.8f), rad, std::max (1.4f, 1.8f * owner.currentScale()));
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override  { hovered = false; pressed = false; repaint(); }
        void focusGained (FocusChangeType) override        { repaint(); }
        void focusLost (FocusChangeType) override          { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            if (! isEnabled())
                return;
            grabKeyboardFocus();
            pressed = true;
            repaint();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            const bool fire = isEnabled() && pressed && getLocalBounds().contains (e.getPosition());
            pressed = false;
            repaint();
            if (fire && onClick)
                onClick();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (isEnabled() && (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey))
            {
                if (onClick)
                    onClick();
                return true;
            }
            return false;
        }

        std::function<void()> onClick;
        MrComperoView& owner;
        bool hovered = false;
        bool pressed = false;
    };

    // =========================================================================================
    // Accessible ToggleSwitch hitbox (Header Active & Global Power)
    // =========================================================================================
    struct MrComperoView::ToggleSwitch final : public juce::Component, public juce::SettableTooltipClient
    {
        ToggleSwitch (MrComperoView& o, juce::String accessTitle, juce::String tip)
            : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle (accessTitle);
            setTooltip (tip);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setRepaintsOnMouseActivity (true);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float rad = std::clamp (7.0f * owner.currentScale(), 3.0f, 12.0f);
            if (hovered)
            {
                g.setColour (colour::accent.withAlpha (0.09f));
                g.fillRoundedRectangle (r, rad);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (0.8f), rad, std::max (1.4f, 1.8f * owner.currentScale()));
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
            grabKeyboardFocus();
            if (onToggle)
                onToggle();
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

        std::function<void()> onToggle;
        MrComperoView& owner;
        bool hovered = false;
    };

    // =========================================================================================
    // Two-option SegmentedPair (A|B and 1x|4x)
    // =========================================================================================
    struct MrComperoView::SegmentedPair final : public juce::Component, public juce::SettableTooltipClient
    {
        SegmentedPair (MrComperoView& o, juce::String accessTitle, juce::String tip)
            : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle (accessTitle);
            setTooltip (tip);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setRepaintsOnMouseActivity (true);
        }

        void setSelected (int idx) noexcept { selected = idx == 1 ? 1 : 0; }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float rad = std::clamp (6.0f * owner.currentScale(), 3.0f, 10.0f);
            if (hoverHalf >= 0)
            {
                auto half = r;
                if (hoverHalf == 0) half.setWidth (r.getWidth() * 0.5f);
                else                half.removeFromLeft (r.getWidth() * 0.5f);
                g.setColour (colour::accent.withAlpha (0.09f));
                g.fillRoundedRectangle (half, rad);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (0.8f), rad, std::max (1.4f, 1.8f * owner.currentScale()));
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int h = e.position.x < getWidth() * 0.5f ? 0 : 1;
            if (h != hoverHalf) { hoverHalf = h; repaint(); }
        }
        void mouseExit (const juce::MouseEvent&) override { hoverHalf = -1; repaint(); }
        void focusGained (FocusChangeType) override       { repaint(); }
        void focusLost (FocusChangeType) override         { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            grabKeyboardFocus();
            const int idx = e.position.x < getWidth() * 0.5f ? 0 : 1;
            if (onSelect)
                onSelect (idx);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey)
            {
                if (onSelect) onSelect (0);
                return true;
            }
            if (k == juce::KeyPress::rightKey)
            {
                if (onSelect) onSelect (1);
                return true;
            }
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (onSelect) onSelect (1 - selected);
                return true;
            }
            return false;
        }

        std::function<void (int)> onSelect;
        MrComperoView& owner;
        int selected = 0;
        int hoverHalf = -1;
    };

    // =========================================================================================
    // Independent CircuitToggle hitbox (VCA / FET / OPTO)
    // =========================================================================================
    struct MrComperoView::CircuitToggle final : public juce::Component, public juce::SettableTooltipClient
    {
        CircuitToggle (MrComperoView& o, int stageIdx, int circIdx)
            : owner (o), stage (stageIdx), circuit (circIdx)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Stage " + juce::String (stageIdx + 1) + " " + kCircuitNames[static_cast<size_t> (circIdx)]);
            setTooltip ("Stage " + juce::String (stageIdx + 1) + " " + kCircuitNames[static_cast<size_t> (circIdx)]
                        + " circuit (independent toggle; multi-select for equal 1/N parallel blend, or turn all 3 off to bypass stage)");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setRepaintsOnMouseActivity (true);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float rad = std::clamp (5.0f * owner.currentScale(), 2.5f, 9.0f);
            if (hovered)
            {
                g.setColour (colour::accent.withAlpha (0.09f));
                g.fillRoundedRectangle (r, rad);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (0.6f), rad, std::max (1.4f, 1.8f * owner.currentScale()));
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
            grabKeyboardFocus();
            if (onToggle)
                onToggle();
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

        std::function<void()> onToggle;
        MrComperoView& owner;
        int stage = 0;
        int circuit = 0;
        bool hovered = false;
    };

    // =========================================================================================
    // Shared v5.1 Layered Rotary DialControl (with static dial face caching)
    // =========================================================================================
    struct MrComperoView::DialControl final : public juce::Component, public juce::SettableTooltipClient
    {
        DialControl (MrComperoView& o, int pIdx, float logicalRingRadius, int cacheSlotIdx)
            : owner (o), paramIndex (pIdx), ringRadius (logicalRingRadius), cacheSlot (cacheSlotIdx)
        {
            const auto& sp = dsp::paramSpecs (dsp::EffectType::mrCompero)[static_cast<size_t> (pIdx)];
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
            const auto& sp = dsp::paramSpecs (dsp::EffectType::mrCompero)[static_cast<size_t> (paramIndex)];
            const double clamped = juce::jlimit (static_cast<double> (sp.min), static_cast<double> (sp.max),
                                                 std::isfinite (v) ? v : static_cast<double> (sp.defaultValue));
            if (std::fabs (clamped - value) <= 1.0e-7 && ! notify)
                return;
            value = clamped;
            repaint();
            if (notify && onValueChange)
                onValueChange (value);
        }

        void setVisualState (juce::Colour col, bool en)
        {
            if (accentCol != col || dialEnabled != en)
            {
                accentCol = col;
                dialEnabled = en;
                repaint();
            }
        }

        void ensureStaticDialCached (int sidePx, float backingScale, bool small) const
        {
            auto& cache = owner.dialCaches[static_cast<size_t> (cacheSlot)];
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
            const float r = ringRadius * s;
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

            // 3. Cast shadow, metallic alloy bevel, radial dome face, concentric finish rings
            {
                const float shR = r * 0.98f;
                const auto shC = c.translated (0.0f, 2.5f * s);
                juce::ColourGradient shGrad (shadeCol.withAlpha (dark ? 0.90f : 0.30f), shC.x, shC.y,
                                             shadeCol.withAlpha (0.0f), shC.x + shR, shC.y, true);
                shGrad.addColour (0.5, shadeCol.withAlpha (dark ? 0.60f : 0.18f));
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
                juce::ColourGradient faceGrad (dialCol.brighter (dark ? 0.22f : 0.38f),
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
            const float r = ringRadius * s;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::mrCompero)[static_cast<size_t> (paramIndex)];
            const float norm = paramNormalized (sp, value);
            const float angle = kDialStartRad + norm * (kDialEndRad - kDialStartRad);
            const bool bipolar = (sp.min < 0.0f && sp.max > 0.0f);
            const float zeroRad = bipolar ? (kDialStartRad + paramNormalized (sp, 0.0) * (kDialEndRad - kDialStartRad))
                                          : kDialStartRad;

            const auto activeCol = dialEnabled ? accentCol : cPanel().interpolatedWith (colour::text, 0.42f);

            // 1. Blit cached static ticks + track + metallic dome body
            const auto& cache = owner.dialCaches[static_cast<size_t> (cacheSlot)];
            if (cache.image.isValid())
            {
                const auto dst = juce::Rectangle<float> (static_cast<float> (sidePx), static_cast<float> (sidePx)).withCentre (c);
                g.drawImage (cache.image, dst);
            }

            // 2. Dynamic value arc (from zeroRad to angle)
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

            // 3. Bipolar signed zero marker tick
            if (bipolar)
            {
                g.setColour (activeCol);
                g.drawLine ({ c.getPointOnCircumference (r + 3.4f * s, zeroRad),
                              c.getPointOnCircumference (r + 7.0f * s, zeroRad) },
                            std::max (1.1f, 1.75f * s));
            }

            // 4. Short high-contrast pointer + endpoint dot on value arc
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

            // 5. Hover / Focus ring
            if (hasKeyboardFocus (false) || hovered || dragging)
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
            grabKeyboardFocus();
            dragging = true;
            gestureStarted = false;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::mrCompero)[static_cast<size_t> (paramIndex)];
            accumulatedNorm = static_cast<double> (paramNormalized (sp, value));
            lastDragY = e.position.y;
            notifyDragOverlay (true);
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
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

            const double sens = (e.mods.isShiftDown() ? 800.0 : 162.0) * static_cast<double> (owner.currentScale());
            accumulatedNorm = juce::jlimit (0.0, 1.0, accumulatedNorm + static_cast<double> (dy) / std::max (40.0, sens));
            const auto& sp = dsp::paramSpecs (dsp::EffectType::mrCompero)[static_cast<size_t> (paramIndex)];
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
            if (e.mods.isPopupMenu())
                return;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::mrCompero)[static_cast<size_t> (paramIndex)];
            if (onDragStart) onDragStart();
            setValue (sp.defaultValue, true);
            if (onDragEnd) onDragEnd();
            notifyDragOverlay (false);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::fabs (wheel.deltaY) < 1.0e-5f)
                return;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::mrCompero)[static_cast<size_t> (paramIndex)];
            const double step = (e.mods.isShiftDown() ? 0.008 : 0.04) * (wheel.deltaY > 0.0f ? 1.0 : -1.0);
            if (onDragStart) onDragStart();
            setValue (paramFromNormalized (sp, static_cast<double> (paramNormalized (sp, value)) + step), true);
            if (onDragEnd) onDragEnd();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const bool fine = k.getModifiers().isShiftDown();
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (onRequestExactEdit)
                    onRequestExactEdit();
                return true;
            }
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
            if (k == juce::KeyPress::homeKey)
            {
                const auto& sp = dsp::paramSpecs (dsp::EffectType::mrCompero)[static_cast<size_t> (paramIndex)];
                if (onDragStart) onDragStart();
                setValue (sp.min, true);
                if (onDragEnd) onDragEnd();
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                const auto& sp = dsp::paramSpecs (dsp::EffectType::mrCompero)[static_cast<size_t> (paramIndex)];
                if (onDragStart) onDragStart();
                setValue (sp.max, true);
                if (onDragEnd) onDragEnd();
                return true;
            }
            return false;
        }

        void notifyDragOverlay (bool show)
        {
            if (onDragOverlay)
                onDragOverlay (show, paramIndex, value, getBounds().toFloat().getCentre());
        }

        std::function<void()> onDragStart;
        std::function<void()> onDragEnd;
        std::function<void (double)> onValueChange;
        std::function<void()> onRequestExactEdit;
        std::function<void (bool, int, double, juce::Point<float>)> onDragOverlay;

        MrComperoView& owner;
        int paramIndex = 0;
        float ringRadius = 22.0f;
        int cacheSlot = 1;
        double value = 0.0;
        juce::Colour accentCol;
        bool dialEnabled = true;
        bool hovered = false;
        bool dragging = false;
        bool gestureStarted = false;
        double accumulatedNorm = 0.0;
        float lastDragY = 0.0f;
    };

    // =========================================================================================
    // Clickable Exact-Entry ValueReadout Pill (inline TextEditor + keyboard focus)
    // =========================================================================================
    struct MrComperoView::ValueReadout final : public juce::Component, public juce::SettableTooltipClient
    {
        ValueReadout (MrComperoView& o, int pIdx) : owner (o), paramIndex (pIdx)
        {
            const auto& sp = dsp::paramSpecs (dsp::EffectType::mrCompero)[static_cast<size_t> (pIdx)];
            setWantsKeyboardFocus (true);
            setTitle (juce::String (sp.name) + " value");
            setTooltip ("Edit " + juce::String (sp.name) + " - click or press Enter to type exact value (Esc cancels)");
            setMouseCursor (juce::MouseCursor::IBeamCursor);
            setRepaintsOnMouseActivity (true);
        }

        void setDisplay (const juce::String& txt, juce::Colour inkCol)
        {
            if (text != txt || ink != inkCol)
            {
                text = txt;
                ink = inkCol;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const bool small = owner.isCompactScale();
            const float rad = std::clamp (4.5f * s, 2.5f, 8.0f);

            g.setColour (cPlot());
            g.fillRoundedRectangle (r, rad);
            const bool focused = hasKeyboardFocus (true) || (inlineEditor != nullptr && inlineEditor->isVisible());
            g.setColour (focused ? colour::accent : (hovered ? cStroke() : cHair()));
            g.drawRoundedRectangle (r.reduced (0.5f), rad, focused ? std::max (1.3f, 1.6f * s) : std::max (0.8f, 1.0f * s));

            if (inlineEditor != nullptr && inlineEditor->isVisible())
                return;

            const float fontSize = small ? ((text.length() > 7 ? 13.0f : 14.0f) * s) : (11.6f * s);
            g.setColour (ink);
            g.setFont (monoFont (std::clamp (fontSize, 6.5f, 24.0f)));
            g.drawFittedText (text, getLocalBounds().reduced (std::max (2, juce::roundToInt (3.0f * s)), 0),
                              juce::Justification::centred, 1, 0.72f);
        }

        void resized() override
        {
            if (inlineEditor != nullptr)
                inlineEditor->setBounds (getLocalBounds().reduced (1, 1));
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

            const float s = owner.currentScale();
            inlineEditor->setFont (monoFont (std::clamp (11.6f * s, 8.0f, 22.0f)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, cPlot());
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
            inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
            inlineEditor->setBounds (getLocalBounds().reduced (1, 1));

            const auto& sp = dsp::paramSpecs (dsp::EffectType::mrCompero)[static_cast<size_t> (paramIndex)];
            double cur = sp.defaultValue;
            if (const auto* e = owner.effect())
                cur = readParamValue (*e, sp.id, sp.defaultValue);
            juce::String initial;
            if (paramIndex == dsp::mrCompero::mixIndex)
                initial = juce::String (juce::roundToInt (cur * 100.0));
            else if (std::string_view (sp.unit) == "Hz")
                initial = juce::String (juce::roundToInt (cur));
            else if (std::string_view (sp.unit) == "s")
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

        MrComperoView& owner;
        int paramIndex = 0;
        bool hovered = false;
        juce::String text;
        juce::Colour ink;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // =========================================================================================
    // Bottom-right aspect-locked corner resize handle (50% - 200%)
    // =========================================================================================
    struct MrComperoView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrComperoView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Resize Mr Compero (50% to 200%)");
            setTooltip ("Drag to resize (50% - 200%). Double-click or press Enter to reset to 100%. Right-click for zoom presets.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
            setRepaintsOnMouseActivity (true);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (1.0f), 4.0f * s, std::max (1.3f, 1.6f * s));
            }
            const float iconSz = std::clamp (17.0f * s, 9.0f, 34.0f);
            tabler::draw (g, tabler::Icon::resizeCorner,
                          juce::Rectangle<float> (iconSz, iconSz).withCentre (r.getCentre()),
                          (hovering || dragging || hasKeyboardFocus (false)) ? colour::accent : colour::textDim, 1.8f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override  { hovering = false; repaint(); }
        void focusGained (FocusChangeType) override        { repaint(); }
        void focusLost (FocusChangeType) override          { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            grabKeyboardFocus();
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrComperoView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrComperoView::baseHeight);
            const float next = MrComperoView::clampScale (startScale + (std::fabs (dx) >= std::fabs (dy) ? dx : dy));
            owner.liveDragScale = next;
            if (owner.onScaleRequested)
                owner.onScaleRequested (next);
            owner.repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging)
            {
                dragging = false;
                owner.draggingScale = false;
                owner.repaint();
            }
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (owner.onScaleRequested)
                owner.onScaleRequested (MrComperoView::defaultScale);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (owner.onScaleRequested)
                    owner.onScaleRequested (MrComperoView::defaultScale);
                return true;
            }
            return false;
        }

        MrComperoView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================================
    // Scrollable All-23-Controls Drawer (grouped Stage 1, Stage 2, Global)
    // =========================================================================================
    struct MrComperoView::ControlsDrawer final : public juce::Component
    {
        struct ParamRow final : public juce::Component
        {
            ParamRow (MrComperoView& o, int idx, const dsp::ParamSpec& sp)
                : owner (o), paramIndex (idx), spec (sp), toggle ("On", "Off", colour::accent)
            {
                if (sp.toggle)
                {
                    if (idx == dsp::mrCompero::oversample4xIndex)
                        toggle.setLabels ("4" + utf8Times(), "1" + utf8Times());
                    toggle.setTitle (sp.name);
                    toggle.setClickingTogglesState (false);
                    toggle.onClick = [this]
                    {
                        if (paramIndex == dsp::mrCompero::powerIndex)
                            owner.togglePower();
                        else if (paramIndex == dsp::mrCompero::oversample4xIndex)
                            owner.setOversample4x (! toggle.getToggleState());
                        else
                            owner.toggleBoolParam (spec.id);
                    };
                    addAndMakeVisible (toggle);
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

                auto right = r.removeFromRight (92);
                g.setColour (readableTone (colour::accent));
                g.setFont (monoFont (type::caption));
                g.drawText (MrComperoView::formatParamValue (paramIndex, currentVal, false),
                            right.reduced (6, 0), juce::Justification::centredRight, true);
            }

            void resized() override
            {
                auto r = getLocalBounds();
                r.removeFromLeft (160);
                r.removeFromRight (96);
                if (spec.toggle)
                    toggle.setBounds (r.withSizeKeepingCentre (std::min (92, r.getWidth()), 24));
                else
                    slider.setBounds (r.reduced (4, 4));
            }

            MrComperoView& owner;
            int paramIndex = 0;
            dsp::ParamSpec spec;
            float currentVal = 0.0f;
            juce::Slider slider;
            PillSwitch toggle;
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

        explicit ControlsDrawer (MrComperoView& o)
            : owner (o), container (std::make_unique<RowContainer>())
        {
            setWantsKeyboardFocus (true);
            setTitle ("Mr Compero - All 23 Controls");

            closeBtn.setTooltip ("Close controls drawer (Esc)");
            closeBtn.onClick = [this] { owner.setControlsDrawerOpen (false); };
            addAndMakeVisible (closeBtn);

            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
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
                if (r->paramIndex == dsp::mrCompero::powerIndex)
                {
                    const bool active = ! e->bypassed && readParamValue (*e, "power", 1.0f) >= 0.5f;
                    r->setValue (active ? 1.0f : 0.0f);
                }
                else
                {
                    r->setValue (readParamValue (*e, r->spec.id, r->spec.defaultValue));
                }
            }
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
            g.drawText ("All 23 controls" + utf8Middot() + "Bank " + bankName,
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

        MrComperoView& owner;
        juce::TextButton closeBtn { "Close" };
        juce::Viewport viewport;
        std::unique_ptr<RowContainer> container;
    };

    // =========================================================================================
    // Local Help Overlay (used when no host guide exists in GuideLibrary)
    // =========================================================================================
    struct MrComperoView::HelpOverlay final : public juce::Component
    {
        explicit HelpOverlay (MrComperoView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Mr Compero v5.1 Help");

            closeBtn.setTooltip ("Close help (Esc)");
            closeBtn.onClick = [this] { owner.setHelpOpen (false); };
            addAndMakeVisible (closeBtn);

            bodyEditor.setMultiLine (true);
            bodyEditor.setReadOnly (true);
            bodyEditor.setScrollbarsShown (true);
            bodyEditor.setCaretVisible (false);
            bodyEditor.setPopupMenuEnabled (false);
            bodyEditor.setText (
                "Serial Stages & Parallel Circuits\n"
                "Stage 1 feeds Stage 2 in series. Within each stage, VCA, FET and OPTO run in parallel with equal 1/N weights (100%, 50/50, or 1/3 each). "
                "Clear all three switches to bypass only that stage while retaining its settings. A 1:1 ratio keeps harmonic circuit color with zero gain reduction.\n\n"
                "Global Drive, Mix & Calibration\n"
                "Input is gain-compensated (-15 to +15 dB in, inverse out). Mix blends phase-aligned dry and wet paths (0% to 100%). "
                "The threshold reference is 0 dB = -18 dBFS. SC HPF filters the detector only (20 Hz = Off).\n\n"
                "Stage 2 External Key & Fallback\n"
                "Stage 1 always detects internally. Choose a valid mixer route and enable EXT for Stage 2 external detection. "
                "When EXT is on without a connected bus, Stage 2 displays Internal fallback and continues detecting Stage 1 output, resuming external operation when a key reconnects.\n\n"
                "Meters, Oversampling & Shortcuts\n"
                "Both analog VU dials display stage gain reduction directly from lock-free telemetry; Total GR reports combined sample-by-sample reduction. "
                "4x oversampling adds 16 samples of APDC latency (0 samples at 1x); click the Mr Compero logo or the 1x/4x switch to toggle. "
                "Power and Active share host-synchronized bypass. Drag vertically on any dial, hold Shift for precision, double-click to reset, or click any readout to type an exact value.");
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
            g.drawText ("Mr Compero v5.1" + utf8Middot() + "Control Guide",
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

        MrComperoView& owner;
        juce::TextButton closeBtn { "Close" };
        juce::TextEditor bodyEditor;
    };

    // =========================================================================================
    // Persistent default scale helpers
    // =========================================================================================
    float MrComperoView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrComperoDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrComperoView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrComperoDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrComperoView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrComperoDefaultScale);
        props.saveIfNeeded();
    }

    // =========================================================================================
    // Constructor & Destructor
    // =========================================================================================
    MrComperoView::MrComperoView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        // --- Header controls ---
        logoOsBtn = std::make_unique<ActionButton> (*this, "Mr Compero Oversampling",
            "Click Mr Compero identity to toggle 1x / 4x polyphase oversampling (0 / 16 samples APDC)");
        logoOsBtn->onClick = [this] { setOversample4x (! oversample4x); };
        addAndMakeVisible (*logoOsBtn);

        prevPresetBtn = std::make_unique<ActionButton> (*this, "Previous preset", "Load previous preset");
        prevPresetBtn->onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (*prevPresetBtn);

        presetBrowserBtn = std::make_unique<ActionButton> (*this, "Search presets",
            "Search and browse categorized factory and user presets with hover audition");
        presetBrowserBtn->onClick = [this] { openPresetBrowser(); };
        addAndMakeVisible (*presetBrowserBtn);

        nextPresetBtn = std::make_unique<ActionButton> (*this, "Next preset", "Load next preset");
        nextPresetBtn->onClick = [this] { stepPreset (1); };
        addAndMakeVisible (*nextPresetBtn);

        restoreBankBtn = std::make_unique<ActionButton> (*this, "Restore active bank",
            "Restore active A/B bank to its loaded preset (preserves opposite bank, bypass, key route and zoom)");
        restoreBankBtn->onClick = [this] { restoreActiveBankToPreset(); };
        addAndMakeVisible (*restoreBankBtn);

        abSelector = std::make_unique<SegmentedPair> (*this, "A/B comparison banks",
            "Switch between Bank A and Bank B (each carries sound and bypass; Undo-safe)");
        abSelector->onSelect = [this] (int idx) { selectBank (idx); };
        addAndMakeVisible (*abSelector);

        copyAbBtn = std::make_unique<ActionButton> (*this, "Copy active bank",
            "Copy active A/B bank (sound + bypass) into the opposite slot without switching");
        copyAbBtn->onClick = [this] { copyActiveBankToOther(); };
        addAndMakeVisible (*copyAbBtn);

        headerActiveSwitch = std::make_unique<ToggleSwitch> (*this, "Processing Active",
            "Toggle Mr Compero active or bypassed (synchronized with Global Power and host bypass)");
        headerActiveSwitch->onToggle = [this] { togglePower(); };
        addAndMakeVisible (*headerActiveSwitch);

        // --- Global row controls ---
        globalPowerSwitch = std::make_unique<ToggleSwitch> (*this, "Power",
            "Click-free insert power switch (synchronized with Active and host bypass)");
        globalPowerSwitch->onToggle = [this] { togglePower(); };
        addAndMakeVisible (*globalPowerSwitch);

        inputDial = std::make_unique<DialControl> (*this, dsp::mrCompero::inputGainIndex, 19.0f, 0);
        inputReadout = std::make_unique<ValueReadout> (*this, dsp::mrCompero::inputGainIndex);
        inputDial->onRequestExactEdit = [this] { inputReadout->activateEditor(); };
        wireDial (*inputDial, dsp::mrCompero::inputGainIndex);
        addAndMakeVisible (*inputReadout);

        mixDial = std::make_unique<DialControl> (*this, dsp::mrCompero::mixIndex, 19.0f, 0);
        mixReadout = std::make_unique<ValueReadout> (*this, dsp::mrCompero::mixIndex);
        mixDial->onRequestExactEdit = [this] { mixReadout->activateEditor(); };
        wireDial (*mixDial, dsp::mrCompero::mixIndex);
        addAndMakeVisible (*mixReadout);

        s2ExtBtn = std::make_unique<ActionButton> (*this, "Stage 2 External Sidechain",
            "Request Stage 2 external detector key (falls back to Stage 1 internal signal if no bus is connected)");
        s2ExtBtn->onClick = [this] { toggleBoolParam ("s2_ext"); };
        addAndMakeVisible (*s2ExtBtn);

        keyChooserBtn = std::make_unique<ActionButton> (*this, "Stage 2 key route",
            "Choose a host mixer channel as the Stage 2 external sidechain key (cycle-safe)");
        keyChooserBtn->onClick = [this] { openKeyMenu(); };
        addAndMakeVisible (*keyChooserBtn);

        osSelector = std::make_unique<SegmentedPair> (*this, "Oversampling 1x / 4x",
            "Select 1x (0 samples latency) or 4x polyphase oversampling (16 samples APDC)");
        osSelector->onSelect = [this] (int idx) { setOversample4x (idx == 1); };
        addAndMakeVisible (*osSelector);

        // --- Stage 1 & 2 controls ---
        for (int stage = 0; stage < 2; ++stage)
        {
            for (int c = 0; c < 3; ++c)
            {
                const int pIdx = kStageCircuitParamIdx[static_cast<size_t> (stage)][static_cast<size_t> (c)];
                const char* paramId = dsp::paramSpecs (dsp::EffectType::mrCompero)[static_cast<size_t> (pIdx)].id;
                auto btn = std::make_unique<CircuitToggle> (*this, stage, c);
                btn->onToggle = [this, paramId] { toggleBoolParam (paramId); };
                addAndMakeVisible (*btn);
                circuitBtns[static_cast<size_t> (stage)][static_cast<size_t> (c)] = std::move (btn);
            }

            for (int d = 0; d < 6; ++d)
            {
                const int pIdx = kStageDialParamIdx[static_cast<size_t> (stage)][static_cast<size_t> (d)];
                auto dial = std::make_unique<DialControl> (*this, pIdx, 22.0f, 1);
                auto ro   = std::make_unique<ValueReadout> (*this, pIdx);
                auto* roPtr = ro.get();
                dial->onRequestExactEdit = [roPtr] { roPtr->activateEditor(); };
                wireDial (*dial, pIdx);
                addAndMakeVisible (*ro);
                stageDials[static_cast<size_t> (stage)][static_cast<size_t> (d)] = std::move (dial);
                stageReadouts[static_cast<size_t> (stage)][static_cast<size_t> (d)] = std::move (ro);
            }
        }

        // --- Footer controls ---
        controlsDrawerBtn = std::make_unique<ActionButton> (*this, "All 23 controls",
            "Open scrollable drawer listing all 23 Mr Compero parameters");
        controlsDrawerBtn->onClick = [this] { setControlsDrawerOpen (! isControlsDrawerOpen()); };
        addAndMakeVisible (*controlsDrawerBtn);

        initBtn = std::make_unique<ActionButton> (*this, "Init",
            "Restore all 23 processor defaults and enable power (separate from the 12 factory presets)");
        initBtn->onClick = [this] { resetToInit(); };
        addAndMakeVisible (*initBtn);

        saveBtn = std::make_unique<ActionButton> (*this, "Save preset",
            "Save current Mr Compero settings as a reusable user preset (.mseffect)");
        saveBtn->onClick = [this] { askToSaveUserPreset(); };
        addAndMakeVisible (*saveBtn);

        deleteBtn = std::make_unique<ActionButton> (*this, "Delete user preset",
            "Delete selected user preset (factory presets are read-only)");
        deleteBtn->onClick = [this] { askToDeleteUserPreset(); };
        addAndMakeVisible (*deleteBtn);

        helpBtn = std::make_unique<ActionButton> (*this, "Help",
            "Open Mr Compero v5.1 control and signal-flow guide");
        helpBtn->onClick = [this]
        {
            if (guides::find ("mrCompero") != nullptr)
                studio.setMessage ("Opened Mr Compero guide.");
            setHelpOpen (! isHelpOpen());
        };
        addAndMakeVisible (*helpBtn);

        zoomBtn = std::make_unique<ActionButton> (*this, "Interface scale",
            "Change interface zoom (50% - 200%) or save/reset default size");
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

    MrComperoView::~MrComperoView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    // =========================================================================================
    // Geometry & Cache Invalidation
    // =========================================================================================
    MrComperoView::LayoutGeom MrComperoView::computeGeom() const noexcept
    {
        LayoutGeom g;
        g.s = currentScale();
        g.ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * g.s) * 0.5f;
        g.oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * g.s) * 0.5f;
        g.small = juce::roundToInt (g.s * 100.0f) < 70;
        return g;
    }

    void MrComperoView::invalidateGraphicCaches()
    {
        ++lookGeneration;
        for (auto& mc : meterCaches) mc.image = {};
        for (auto& dc : dialCaches)  dc.image = {};
    }

    void MrComperoView::lookAndFeelChanged()
    {
        invalidateGraphicCaches();
        if (helpOverlay != nullptr && helpOverlay->isVisible())
            helpOverlay->resized();
        refresh();
        repaint();
    }

    juce::Colour MrComperoView::stageAccentColour (int stageIndex) const noexcept
    {
        if (isHighContrastLook())
            return colour::accent;
        return stageIndex == 0 ? colour::band4 : colour::band6;
    }

    juce::Colour MrComperoView::circuitColour (int circuitIdx) const noexcept
    {
        if (isHighContrastLook())
            return colour::accent;
        if (circuitIdx == 0) return colour::band3;
        if (circuitIdx == 1) return colour::success;
        return colour::band6;
    }

    // =========================================================================================
    // Model & Parameter Wiring
    // =========================================================================================
    model::Effect* MrComperoView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    const model::Effect* MrComperoView::effect() const
    {
        return studio.project().findEffect (effectId);
    }

    int MrComperoView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrComperoView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrComperoView::wireDial (DialControl& dial, int paramIndex)
    {
        const char* paramId = dsp::paramSpecs (dsp::EffectType::mrCompero)[static_cast<size_t> (paramIndex)].id;
        dial.onDragStart = [this, paramId]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        dial.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        dial.onValueChange = [this, paramId] (double val)
        {
            const float fval = static_cast<float> (val);
            edit ([paramId, fval] (model::Effect& e) { e.params[paramId] = fval; }, false);
            repaint();
        };
        dial.onDragOverlay = [this] (bool show, int pIdx, double val, juce::Point<float> anchor)
        {
            showingDragTip = show;
            if (show)
            {
                const auto& sp = dsp::paramSpecs (dsp::EffectType::mrCompero)[static_cast<size_t> (pIdx)];
                activeDragLabel = sp.name;
                activeDragValue = formatParamValue (pIdx, val, false);
                activeDragAnchor = anchor;
            }
            repaint();
        };
        addAndMakeVisible (dial);
    }

    void MrComperoView::stepParamByKey (int paramIndex, int dir, bool fine)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return;
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        const double now = readParamValue (*cur, sp.id, sp.defaultValue);
        const double delta = paramKeyboardStep (paramIndex, fine) * static_cast<double> (dir);
        const float next = static_cast<float> (juce::jlimit (static_cast<double> (sp.min),
                                                             static_cast<double> (sp.max),
                                                             now + delta));
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, true);
        edit ([id = sp.id, next] (model::Effect& e) { e.params[id] = next; }, true);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, false);
    }

    bool MrComperoView::commitValueText (int paramIndex, const juce::String& text)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return false;
        double parsed = 0.0;
        if (! parseComperoParamText (paramIndex, text, parsed))
            return false;

        if (paramIndex == dsp::mrCompero::powerIndex)
        {
            const bool wantOn = parsed >= 0.5;
            if (wantOn == bypassed)
                togglePower();
            return true;
        }
        if (paramIndex == dsp::mrCompero::oversample4xIndex)
        {
            setOversample4x (parsed >= 0.5);
            return true;
        }

        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        const float fval = static_cast<float> (parsed);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, true);
        edit ([id = sp.id, fval] (model::Effect& e) { e.params[id] = fval; }, true);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, false);
        return true;
    }

    void MrComperoView::togglePower()
    {
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        const bool currentlyBypassed = cur->bypassed || (readParamValue (*cur, "power", 1.0f) < 0.5f);
        const bool nextBypassed = ! currentlyBypassed;
        edit ([nextBypassed] (model::Effect& e)
        {
            e.bypassed = nextBypassed;
            e.params["power"] = 1.0f;
        }, true);
    }

    void MrComperoView::toggleBoolParam (const char* paramId)
    {
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        if (std::string_view (paramId) == "power")
        {
            togglePower();
            return;
        }
        if (std::string_view (paramId) == "oversample_4x")
        {
            setOversample4x (! oversample4x);
            return;
        }
        const float def = (std::string_view (paramId) == "s1_vca" || std::string_view (paramId) == "s2_opto")
                              ? 1.0f : 0.0f;
        const float next = readParamValue (*cur, paramId, def) >= 0.5f ? 0.0f : 1.0f;
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        edit ([paramId, next] (model::Effect& e) { e.params[paramId] = next; }, true);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
    }

    void MrComperoView::setOversample4x (bool enable4x)
    {
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        const float next = enable4x ? 1.0f : 0.0f;
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "oversample_4x", true);
        edit ([next] (model::Effect& e) { e.params["oversample_4x"] = next; }, true);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "oversample_4x", false);
        studio.setMessage (enable4x
            ? ("Mr Compero: 4" + utf8Times() + " oversampling" + utf8Middot() + "16 samples APDC")
            : ("Mr Compero: 1" + utf8Times() + " oversampling" + utf8Middot() + "0 samples latency"));
    }

    bool MrComperoView::selectSidechainChannel (int ch)
    {
        const auto* cur = effect();
        if (cur == nullptr)
            return false;
        if (ch <= 0)
        {
            edit ([] (model::Effect& e) { e.sidechain = -1; }, true);
            return true;
        }
        const int selfCh = channel();
        const auto& mixer = studio.project().mixer;
        if (ch >= static_cast<int> (mixer.size()) || ch == selfCh || selfCh <= 0)
            return false;

        auto test = studio.project();
        if (auto* t = test.findEffect (effectId))
            t->sidechain = -1;
        if (! test.canRoute (ch, selfCh))
            return false;

        edit ([ch] (model::Effect& e) { e.sidechain = ch; }, true);
        return true;
    }

    // =========================================================================================
    // Presets (12 read-only Factory + User .mseffect + Separate Init)
    // =========================================================================================
    void MrComperoView::reloadPresets()
    {
        presets.clear();
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrCompero))
        {
            PresetEntry entry;
            entry.name = juce::String::fromUTF8 (p.name.c_str());
            entry.group = juce::String::fromUTF8 (p.group.c_str());
            entry.isFactory = true;
            entry.values = dsp::valuesFor (dsp::EffectType::mrCompero, p);
            presets.push_back (std::move (entry));
        }

        const auto userList = effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrCompero);
        for (const auto& u : userList)
        {
            if (u.type != dsp::EffectType::mrCompero)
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

    void MrComperoView::syncPresetSelection (const model::Effect& e)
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

    juce::String MrComperoView::currentPresetLabel() const
    {
        juce::String base = "Init";
        if (activePresetIndex >= 0 && activePresetIndex < static_cast<int> (presets.size()))
            base = presets[static_cast<size_t> (activePresetIndex)].name;
        return presetDirty ? (base + " *") : base;
    }

    void MrComperoView::applyPresetByIndex (int index)
    {
        if (index < 0 || index >= static_cast<int> (presets.size()))
            return;
        const auto& chosen = presets[static_cast<size_t> (index)];
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
        activePresetIndex = index;
        abPresetIndex[static_cast<size_t> (activeAbSlot)] = index;
        presetDirty = false;
        edit ([&] (model::Effect& e)
        {
            // Ordinary preset recall preserves host bypass, sidechain route and zoom
            for (size_t i = 0; i < specs.size() && i < chosen.values.size(); ++i)
            {
                if (std::string_view (specs[i].id) == "power")
                    continue;
                e.params[specs[i].id] = chosen.values[i];
            }
        }, true);
        studio.setMessage ("Loaded Mr Compero preset: " + chosen.name);
    }

    void MrComperoView::stepPreset (int delta)
    {
        reloadPresets();
        if (presets.empty())
            return;
        const int count = static_cast<int> (presets.size());
        const int next = activePresetIndex < 0 ? (delta > 0 ? 0 : count - 1)
                                               : ((activePresetIndex + delta) % count + count) % count;
        applyPresetByIndex (next);
    }

    void MrComperoView::resetToInit()
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
        activePresetIndex = -1;
        abPresetIndex[static_cast<size_t> (activeAbSlot)] = -1;
        presetDirty = false;
        edit ([&specs] (model::Effect& e)
        {
            // Explicit Init enables power and restores all 23 processor defaults (preserves route & zoom)
            e.bypassed = false;
            for (const auto& sp : specs)
                e.params[sp.id] = sp.defaultValue;
        }, true);
        studio.setMessage ("Mr Compero initialized to default settings.");
    }

    void MrComperoView::restoreActiveBankToPreset()
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
        if (activePresetIndex >= 0 && activePresetIndex < static_cast<int> (presets.size()))
        {
            applyPresetByIndex (activePresetIndex);
            return;
        }
        // Restore active bank to Init parameter defaults while preserving bypass, opposite bank, route & zoom
        presetDirty = false;
        edit ([&specs] (model::Effect& e)
        {
            for (const auto& sp : specs)
            {
                if (std::string_view (sp.id) == "power")
                    continue;
                e.params[sp.id] = sp.defaultValue;
            }
        }, true);
        studio.setMessage ("Restored active bank to Init defaults.");
    }

    void MrComperoView::openPresetBrowser()
    {
        EffectPresetView::open (studio, effectId, *presetBrowserBtn);
    }

    void MrComperoView::askToSaveUserPreset()
    {
        auto* w = new juce::AlertWindow ("Save Mr Compero Preset",
                                         "Save current Mr Compero settings as a reusable user preset (.mseffect).",
                                         juce::MessageBoxIconType::NoIcon);
        juce::String defaultName = "My Compero Preset";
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
            [safe = juce::Component::SafePointer<MrComperoView> (this), w] (int result)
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
                p.type = dsp::EffectType::mrCompero;
                p.name = name;
                for (const auto& sp : dsp::paramSpecs (dsp::EffectType::mrCompero))
                    p.params[sp.id] = (std::string_view (sp.id) == "power") ? 1.0f : readParamValue (*cur, sp.id, sp.defaultValue);

                const auto folder = effectPresets::folderFor (safe->studio.userLibraryFolder(), dsp::EffectType::mrCompero);
                const auto res = effectPresets::save (folder, p);
                safe->reloadPresets();
                if (const auto* after = safe->effect())
                    safe->syncPresetSelection (*after);
                safe->studio.setMessage (res.failed() ? res.getErrorMessage() : ("Saved Mr Compero preset: " + name));
                safe->repaint();
            }), true);
    }

    void MrComperoView::askToDeleteUserPreset()
    {
        if (activePresetIndex < 0 || activePresetIndex >= static_cast<int> (presets.size()))
            return;
        const auto entry = presets[static_cast<size_t> (activePresetIndex)];
        if (entry.isFactory || ! entry.file.existsAsFile())
            return;

        juce::AlertWindow::showOkCancelBox (
            juce::MessageBoxIconType::QuestionIcon,
            "Delete User Preset",
            "Delete \"" + entry.name + "\"? Factory presets are never affected.",
            "Delete", "Cancel", this,
            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrComperoView> (this), entry] (int ok)
            {
                if (ok != 1 || safe == nullptr)
                    return;
                const bool gone = entry.file.moveToTrash() || entry.file.deleteFile();
                safe->activePresetIndex = -1;
                safe->reloadPresets();
                if (const auto* cur = safe->effect())
                    safe->syncPresetSelection (*cur);
                safe->studio.setMessage (gone ? ("Deleted user preset: " + entry.name)
                                              : ("Could not delete preset: " + entry.name));
                safe->repaint();
            }));
    }

    // =========================================================================================
    // Stage 2 External Sidechain Chooser (with canRoute cycle check)
    // =========================================================================================
    bool MrComperoView::hasValidRoutedKey() const noexcept
    {
        return sidechainChannel > 0 && sidechainChannelValid;
    }

    bool MrComperoView::isExtSidechainConnected() const noexcept
    {
        if (! s2Ext)
            return false;
        if (previewTelemetry.has_value())
            return previewTelemetry->extScActive;
        // Connected requires a valid host route (silent connected bus stays connected; missing route falls back)
        return hasValidRoutedKey();
    }

    juce::String MrComperoView::keyBoxDisplayText() const
    {
        if (hasValidRoutedKey())
            return sidechainName.isNotEmpty() ? sidechainName : ("Ch " + juce::String (sidechainChannel));
        return "No route";
    }

    juce::String MrComperoView::effectiveKeyStatusText() const
    {
        const bool small = isCompactScale();
        if (s2Ext && isExtSidechainConnected())
            return "External" + utf8Middot() + "Ch " + juce::String (sidechainChannel > 0 ? sidechainChannel : 2);
        if (s2Ext)
            return "Internal fallback";
        if (hasValidRoutedKey() && ! small)
            return "Internal" + utf8Middot() + "key ready";
        return "Internal";
    }

    juce::String MrComperoView::stageStatusText (int stageIndex) const
    {
        const bool small = isCompactScale();
        const int activeCount = stageIndex == 0
            ? ((s1Vca ? 1 : 0) + (s1Fet ? 1 : 0) + (s1Opto ? 1 : 0))
            : ((s2Vca ? 1 : 0) + (s2Fet ? 1 : 0) + (s2Opto ? 1 : 0));

        juce::String st;
        if (bypassed)
            st = "Host bypass";
        else if (activeCount == 0)
            st = "No circuits";
        else
        {
            const double ratioVal = stageDials[static_cast<size_t> (stageIndex)][1]->getValue();
            if (ratioVal <= 1.02)
                st = "Color" + utf8Middot() + "1:1";
            else if (stageIndex == 0)
                st = "Internal key";
            else if (isExtSidechainConnected())
                st = "External" + utf8Middot() + "Ch " + juce::String (sidechainChannel > 0 ? sidechainChannel : 2);
            else
                st = "From Stage 1";
        }

        if (small && st.length() > 11)
        {
            if (st.containsIgnoreCase ("fallback")) return "Fallback";
            if (st.containsIgnoreCase ("External")) return "EXT";
            if (st.containsIgnoreCase ("Host"))     return "Bypass";
            return "Internal";
        }
        return st;
    }

    int MrComperoView::currentReportedLatencySamples() const noexcept
    {
        if (const auto* fx = studio.player().builtInEffect (effectId))
            return fx->latencySamples();
        return oversample4x ? 16 : 0;
    }

    void MrComperoView::openKeyMenu()
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Stage 2 External Sidechain Key");
        menu.addItem (1, "No route", true, sidechainChannel <= 0);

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

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (keyChooserBtn.get()),
                            [safe = juce::Component::SafePointer<MrComperoView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                (void) safe->selectSidechainChannel (result == 1 ? -1 : (result - 1));
                            });
    }

    // =========================================================================================
    // Undo-Safe A/B Compare & Directional Copy
    // =========================================================================================
    void MrComperoView::captureActiveSlot (const model::Effect& e)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
        auto& dst = abSlots[static_cast<size_t> (activeAbSlot)];
        dst.clear();
        for (const auto& sp : specs)
            dst[sp.id] = readParamValue (e, sp.id, sp.defaultValue);
        abBypassed[static_cast<size_t> (activeAbSlot)] = e.bypassed;

        if (! abInitialized)
        {
            abSlots[1] = abSlots[0];
            abBypassed[1] = abBypassed[0];
            abInitialized = true;
        }
    }

    void MrComperoView::selectBank (int bankIndex)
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
        const bool targetByp = abBypassed[static_cast<size_t> (activeAbSlot)];
        edit ([&snapshot, targetByp] (model::Effect& e)
        {
            e.bypassed = targetByp;
            for (const auto& [k, v] : snapshot)
                e.params[k] = v;
            e.params["power"] = 1.0f;
        }, true);
    }

    void MrComperoView::copyActiveBankToOther()
    {
        const auto* cur = effect();
        if (cur == nullptr)
            return;
        captureActiveSlot (*cur);
        const int dstSlot = 1 - activeAbSlot;
        abSlots[static_cast<size_t> (dstSlot)] = abSlots[static_cast<size_t> (activeAbSlot)];
        abBypassed[static_cast<size_t> (dstSlot)] = abBypassed[static_cast<size_t> (activeAbSlot)];
        abPresetIndex[static_cast<size_t> (dstSlot)] = abPresetIndex[static_cast<size_t> (activeAbSlot)];
        studio.setMessage (activeAbSlot == 0 ? "Mr Compero: copied A to B." : "Mr Compero: copied B to A.");
    }

    // =========================================================================================
    // Overlays (Controls Drawer & Help)
    // =========================================================================================
    void MrComperoView::setControlsDrawerOpen (bool open)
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

    bool MrComperoView::isControlsDrawerOpen() const noexcept
    {
        return controlsDrawer != nullptr && controlsDrawer->isVisible();
    }

    int MrComperoView::controlsDrawerParamCount() const noexcept
    {
        return controlsDrawer != nullptr ? controlsDrawer->rowCount() : 0;
    }

    void MrComperoView::setHelpOpen (bool open)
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

    bool MrComperoView::isHelpOpen() const noexcept
    {
        return helpOverlay != nullptr && helpOverlay->isVisible();
    }

    // =========================================================================================
    // Test / Telemetry Preview Fixtures & Reduced Motion
    // =========================================================================================
    void MrComperoView::setPreviewTelemetry (float s1GrDb, float s2GrDb, float totalGrDb,
                                             bool extScActive, bool os4x)
    {
        dsp::mrCompero::Telemetry t {};
        t.stage1GrDb = std::clamp (s1GrDb, -40.0f, 0.0f);
        t.stage2GrDb = std::clamp (s2GrDb, -40.0f, 0.0f);
        t.totalGrDb  = std::clamp (totalGrDb, -40.0f, 0.0f);
        t.extScActive = extScActive;
        t.oversample4x = os4x;
        previewTelemetry = t;
        telemetry = t;

        const bool s1En = ! bypassed && (s1Vca || s1Fet || s1Opto);
        const bool s2En = ! bypassed && (s2Vca || s2Fet || s2Opto);
        s1DisplayGrDb = s1En ? t.stage1GrDb : 0.0f;
        s2DisplayGrDb = s2En ? t.stage2GrDb : 0.0f;
        totalDisplayGrDb = ! bypassed ? t.totalGrDb : 0.0f;
        repaint();
    }

    void MrComperoView::clearPreviewTelemetry()
    {
        previewTelemetry.reset();
        telemetry = {};
        s1DisplayGrDb = 0.0f;
        s2DisplayGrDb = 0.0f;
        totalDisplayGrDb = 0.0f;
        repaint();
    }

    void MrComperoView::setReducedMotionOverride (std::optional<bool> enabled)
    {
        reducedMotionOverride = enabled;
        lastReducedSampleMs = -1000.0;
        repaint();
    }

    bool MrComperoView::isReducedMotionActive() const noexcept
    {
        if (reducedMotionOverride.has_value())
            return *reducedMotionOverride;
        return setup::reducedMotionEnabled();
    }

    void MrComperoView::runTimerTickForTest (double nowMs)
    {
        pollTelemetryAndAutomation (nowMs);
    }

    // =========================================================================================
    // Refresh & 30 Hz / 4 Hz Reduced-Motion Telemetry Poll
    // =========================================================================================
    void MrComperoView::projectChanged()
    {
        refresh();
    }

    void MrComperoView::libraryChanged()
    {
        reloadPresets();
        if (const auto* e = effect())
            syncPresetSelection (*e);
        repaint();
    }

    void MrComperoView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
        {
            juce::MessageManager::callAsync ([id = effectId] { EffectEditor::close (id); });
            return;
        }

        captureActiveSlot (*e);

        const float powerParam = readParamValue (*e, "power", 1.0f);
        bypassed = e->bypassed || (powerParam < 0.5f);

        abSelector->setSelected (activeAbSlot);
        copyAbBtn->setTooltip (activeAbSlot == 0
            ? "Copy Bank A (sound + bypass) into Bank B without switching"
            : "Copy Bank B (sound + bypass) into Bank A without switching");

        s1Vca  = readParamValue (*e, "s1_vca",  1.0f) >= 0.5f;
        s1Fet  = readParamValue (*e, "s1_fet",  0.0f) >= 0.5f;
        s1Opto = readParamValue (*e, "s1_opto", 0.0f) >= 0.5f;
        s2Vca  = readParamValue (*e, "s2_vca",  0.0f) >= 0.5f;
        s2Fet  = readParamValue (*e, "s2_fet",  0.0f) >= 0.5f;
        s2Opto = readParamValue (*e, "s2_opto", 1.0f) >= 0.5f;
        s2Ext  = readParamValue (*e, "s2_ext",  0.0f) >= 0.5f;
        oversample4x = readParamValue (*e, "oversample_4x", 0.0f) >= 0.5f;
        osSelector->setSelected (oversample4x ? 1 : 0);

        const bool small = isCompactScale();
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);

        auto syncDialAndReadout = [&] (DialControl& d, ValueReadout& ro, int pIdx, juce::Colour col, bool enabled)
        {
            const auto& sp = specs[static_cast<size_t> (pIdx)];
            const float val = readParamValue (*e, sp.id, sp.defaultValue);
            if (! d.isDragging())
                d.setValue (static_cast<double> (val), false);
            d.setVisualState (col, enabled);
            const auto ink = enabled ? readableTone (col) : colour::text.interpolatedWith (colour::textDim, 0.65f);
            ro.setDisplay (formatParamValue (pIdx, d.getValue(), small), ink);
        };

        const auto globalCol = ! bypassed ? colour::accent : colour::textDim;
        syncDialAndReadout (*inputDial, *inputReadout, dsp::mrCompero::inputGainIndex, globalCol, ! bypassed);
        syncDialAndReadout (*mixDial,   *mixReadout,   dsp::mrCompero::mixIndex,       globalCol, ! bypassed);

        const std::array<bool, 2> stageEnabled {
            ! bypassed && (s1Vca || s1Fet || s1Opto),
            ! bypassed && (s2Vca || s2Fet || s2Opto)
        };
        for (int st = 0; st < 2; ++st)
        {
            const auto col = stageAccentColour (st);
            for (int d = 0; d < 6; ++d)
            {
                const int pIdx = kStageDialParamIdx[static_cast<size_t> (st)][static_cast<size_t> (d)];
                syncDialAndReadout (*stageDials[static_cast<size_t> (st)][static_cast<size_t> (d)],
                                    *stageReadouts[static_cast<size_t> (st)][static_cast<size_t> (d)],
                                    pIdx, col, stageEnabled[static_cast<size_t> (st)]);
            }
        }

        // Validate host sidechain route against mixer & canRoute
        sidechainChannel = e->sidechain;
        sidechainName.clear();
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
                sidechainName = "Ch " + juce::String (sidechainChannel) + (chName.isNotEmpty() ? (utf8Middot() + chName) : juce::String());
            }
        }

        // Clear displayed GR readings immediately on stage or unit bypass
        if (! stageEnabled[0]) s1DisplayGrDb = 0.0f;
        if (! stageEnabled[1]) s2DisplayGrDb = 0.0f;
        if (bypassed)          totalDisplayGrDb = 0.0f;

        if (controlsDrawer != nullptr && controlsDrawer->isVisible())
            controlsDrawer->refreshFromEffect (e);

        syncPresetSelection (*e);
        repaint();
    }

    void MrComperoView::timerCallback()
    {
        pollTelemetryAndAutomation (juce::Time::getMillisecondCounterHiRes());
    }

    void MrComperoView::pollTelemetryAndAutomation (double nowMs)
    {
        bool needsRepaint = false;
        const bool small = isCompactScale();
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);

        // 1. Follow live DAW automation
        if (const int ch = channel(); ch >= 0)
        {
            auto followDial = [&] (DialControl& d, ValueReadout& ro, int pIdx, juce::Colour col, bool en)
            {
                if (d.isDragging())
                    return;
                const auto& sp = specs[static_cast<size_t> (pIdx)];
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, sp.id))
                {
                    if (std::fabs (d.getValue() - static_cast<double> (*v)) > 1.0e-4)
                    {
                        d.setValue (static_cast<double> (*v), false);
                        const auto ink = en ? readableTone (col) : colour::text.interpolatedWith (colour::textDim, 0.65f);
                        ro.setDisplay (formatParamValue (pIdx, d.getValue(), small), ink);
                        needsRepaint = true;
                    }
                }
            };

            const auto globalCol = ! bypassed ? colour::accent : colour::textDim;
            followDial (*inputDial, *inputReadout, dsp::mrCompero::inputGainIndex, globalCol, ! bypassed);
            followDial (*mixDial,   *mixReadout,   dsp::mrCompero::mixIndex,       globalCol, ! bypassed);

            const std::array<bool, 2> stageEn {
                ! bypassed && (s1Vca || s1Fet || s1Opto),
                ! bypassed && (s2Vca || s2Fet || s2Opto)
            };
            for (int st = 0; st < 2; ++st)
            {
                const auto col = stageAccentColour (st);
                for (int d = 0; d < 6; ++d)
                {
                    const int pIdx = kStageDialParamIdx[static_cast<size_t> (st)][static_cast<size_t> (d)];
                    followDial (*stageDials[static_cast<size_t> (st)][static_cast<size_t> (d)],
                                *stageReadouts[static_cast<size_t> (st)][static_cast<size_t> (d)],
                                pIdx, col, stageEn[static_cast<size_t> (st)]);
                }
            }

            auto followBool = [&] (bool& state, const char* id)
            {
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, id))
                {
                    const bool on = (*v >= 0.5f);
                    if (on != state)
                    {
                        state = on;
                        needsRepaint = true;
                    }
                }
            };
            followBool (s1Vca, "s1_vca");
            followBool (s1Fet, "s1_fet");
            followBool (s1Opto, "s1_opto");
            followBool (s2Vca, "s2_vca");
            followBool (s2Fet, "s2_fet");
            followBool (s2Opto, "s2_opto");
            followBool (s2Ext, "s2_ext");
            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "oversample_4x"))
            {
                const bool on = (*v >= 0.5f);
                if (on != oversample4x)
                {
                    oversample4x = on;
                    osSelector->setSelected (on ? 1 : 0);
                    needsRepaint = true;
                }
            }
            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "power"))
            {
                const auto* e = effect();
                const bool effByp = (e != nullptr && e->bypassed) || (*v < 0.5f);
                if (effByp != bypassed)
                {
                    bypassed = effByp;
                    needsRepaint = true;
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

        const bool s1Active = ! bypassed && (s1Vca || s1Fet || s1Opto);
        const bool s2Active = ! bypassed && (s2Vca || s2Fet || s2Opto);

        float targetS1 = 0.0f;
        float targetS2 = 0.0f;
        float targetTot = 0.0f;

        if (! bypassed)
        {
            dsp::mrCompero::Telemetry nextTel {};
            if (previewTelemetry.has_value())
            {
                nextTel = *previewTelemetry;
            }
            else if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                nextTel = dsp::mrCompero::readTelemetry (*fx);
            }
            if (nextTel.extScActive != telemetry.extScActive || nextTel.oversample4x != telemetry.oversample4x)
                needsRepaint = true;
            telemetry = nextTel;

            targetS1  = s1Active ? std::clamp (telemetry.stage1GrDb, -40.0f, 0.0f) : 0.0f;
            targetS2  = s2Active ? std::clamp (telemetry.stage2GrDb, -40.0f, 0.0f) : 0.0f;
            // Drive Total GR directly from processor telemetry.totalGrDb (NEVER sum stage1 + stage2!)
            targetTot = std::clamp (telemetry.totalGrDb, -40.0f, 0.0f);
        }
        else
        {
            telemetry.stage1GrDb = 0.0f;
            telemetry.stage2GrDb = 0.0f;
            telemetry.totalGrDb  = 0.0f;
        }

        auto updateMeter = [reduced] (float current, float target) noexcept -> float
        {
            if (reduced)
                return target; // Zero tweening at 4 Hz in reduced motion
            const float coeff = target < current ? 0.55f : 0.20f;
            float next = current + (target - current) * coeff;
            if (std::fabs (next) < 0.02f && target == 0.0f)
                next = 0.0f;
            return next;
        };

        const float nextS1  = s1Active ? updateMeter (s1DisplayGrDb, targetS1) : 0.0f;
        const float nextS2  = s2Active ? updateMeter (s2DisplayGrDb, targetS2) : 0.0f;
        const float nextTot = ! bypassed ? updateMeter (totalDisplayGrDb, targetTot) : 0.0f;

        if (std::fabs (nextS1 - s1DisplayGrDb) > 0.005f
            || std::fabs (nextS2 - s2DisplayGrDb) > 0.005f
            || std::fabs (nextTot - totalDisplayGrDb) > 0.005f)
        {
            s1DisplayGrDb = nextS1;
            s2DisplayGrDb = nextS2;
            totalDisplayGrDb = nextTot;
            needsRepaint = true;
        }

        if (needsRepaint)
            repaint();
    }

    // =========================================================================================
    // Scale Menu, Mouse & Keyboard
    // =========================================================================================
    void MrComperoView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        const int curPct = juce::roundToInt (cur * 100.0f);
        const int defPct = juce::roundToInt (loadDefaultScale() * 100.0f);
        menu.addSectionHeader ("Interface Scale (" + juce::String (curPct) + "%)");

        for (const int pct : { 50, 69, 70, 75, 100, 125, 150, 200 })
            menu.addItem (pct, juce::String (pct) + "%", true, std::abs (curPct - pct) <= 1);

        menu.addSeparator();
        menu.addItem (1001, "Save current size (" + juce::String (curPct) + "%) as default");
        menu.addItem (1002, "Reset default size to 100% (currently " + juce::String (defPct) + "%)", defPct != 100);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrComperoView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrComperoView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrComperoView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrComperoView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrComperoView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    bool MrComperoView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey)
        {
            if (isControlsDrawerOpen()) { setControlsDrawerOpen (false); return true; }
            if (isHelpOpen())           { setHelpOpen (false); return true; }
        }
        if (k.getModifiers().isCommandDown())
        {
            const auto ch = k.getTextCharacter();
            if (ch == 'z' || ch == 'Z')
            {
                if (k.getModifiers().isShiftDown())
                    studio.redo();
                else
                    studio.undo();
                return true;
            }
            if (ch == 'y' || ch == 'Y')
            {
                studio.redo();
                return true;
            }
        }
        return false;
    }

    // =========================================================================================
    // Single-Source Layout (860 x 460 logical grid, matching SVG Frame 01..06 exactly)
    // =========================================================================================
    void MrComperoView::resized()
    {
        const auto g = computeGeom();

        // Header (y: 0..52)
        logoOsBtn->setBounds          (g.rect (10.0f,  6.0f, 200.0f, 41.0f));
        prevPresetBtn->setBounds      (g.rect (216.0f, 10.0f,  34.0f, 33.0f));
        presetBrowserBtn->setBounds   (g.rect (250.0f, 10.0f, 215.0f, 33.0f));
        nextPresetBtn->setBounds      (g.rect (465.0f, 10.0f,  34.0f, 33.0f));
        restoreBankBtn->setBounds     (g.rect (506.0f, 10.0f,  34.0f, 33.0f));
        abSelector->setBounds         (g.rect (561.0f, 10.0f,  72.0f, 33.0f));
        copyAbBtn->setBounds          (g.rect (640.0f, 10.0f,  65.0f, 33.0f));
        headerActiveSwitch->setBounds (g.rect (721.0f,  9.0f, 126.0f, 35.0f));

        // Global row (x=12, y=60, w=836, h=61)
        globalPowerSwitch->setBounds  (g.rect (15.0f,  65.0f,  68.0f, 52.0f));
        inputDial->setBounds          (g.rect (127.0f - 27.0f, 91.0f - 27.0f, 54.0f, 54.0f));
        inputReadout->setBounds       (g.rect (162.5f, 92.0f,  73.0f, 20.0f));
        mixDial->setBounds            (g.rect (279.0f - 27.0f, 91.0f - 27.0f, 54.0f, 54.0f));
        mixReadout->setBounds         (g.rect (313.5f, 92.0f,  69.0f, 20.0f));
        s2ExtBtn->setBounds           (g.rect (407.0f, 87.0f,  68.0f, 26.0f));
        keyChooserBtn->setBounds      (g.rect (486.0f, 68.0f, 166.0f, 25.0f));
        osSelector->setBounds         (g.rect (678.0f, 87.0f, 157.0f, 26.0f));

        // Two Stage rows (y = 129 and y = 276, 147 px apart, each 836 x 139)
        for (int st = 0; st < 2; ++st)
        {
            const float Y = 129.0f + 147.0f * static_cast<float> (st);
            for (int c = 0; c < 3; ++c)
                circuitBtns[static_cast<size_t> (st)][static_cast<size_t> (c)]->setBounds (
                    g.rect (kCircuitXs[static_cast<size_t> (c)], Y + 8.0f, 74.0f, 24.0f));

            for (int d = 0; d < 6; ++d)
            {
                const float cx = kStageDialXs[static_cast<size_t> (d)];
                const float cy = Y + 81.0f;
                stageDials[static_cast<size_t> (st)][static_cast<size_t> (d)]->setBounds (
                    g.rect (cx - 30.0f, cy - 30.0f, 60.0f, 60.0f));
                stageReadouts[static_cast<size_t> (st)][static_cast<size_t> (d)]->setBounds (
                    g.rect (cx - 41.0f, Y + 111.0f, 82.0f, 20.0f));
            }
        }

        // Footer (y: 422..460)
        controlsDrawerBtn->setBounds (g.rect (12.0f,  428.0f, 118.0f, 26.0f));
        initBtn->setBounds           (g.rect (134.0f, 426.0f,  43.0f, 30.0f));
        saveBtn->setBounds           (g.rect (182.0f, 426.0f,  65.0f, 30.0f));
        deleteBtn->setBounds         (g.rect (249.0f, 426.0f,  55.0f, 30.0f));
        helpBtn->setBounds           (g.rect (314.0f, 426.0f,  64.0f, 30.0f));
        zoomBtn->setBounds           (g.rect (712.0f, 426.0f,  94.0f, 30.0f));
        resizeHandle->setBounds      (g.rect (811.0f, 425.0f,  47.0f, 34.0f));

        // Overlays
        const auto overlayBounds = getLocalBounds().reduced (std::max (12, juce::roundToInt (40.0f * g.s)),
                                                             std::max (10, juce::roundToInt (28.0f * g.s)));
        if (controlsDrawer != nullptr)
            controlsDrawer->setBounds (overlayBounds);
        if (helpOverlay != nullptr)
            helpOverlay->setBounds (overlayBounds);

        // Update readout text compaction on scale crossings (69% <-> 70%)
        if (const auto* e = effect())
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
            const auto globalInk = ! bypassed ? readableTone (colour::accent)
                                              : colour::text.interpolatedWith (colour::textDim, 0.65f);
            inputReadout->setDisplay (formatParamValue (dsp::mrCompero::inputGainIndex, inputDial->getValue(), g.small), globalInk);
            mixReadout->setDisplay   (formatParamValue (dsp::mrCompero::mixIndex,       mixDial->getValue(),   g.small), globalInk);
            const std::array<bool, 2> stEn { ! bypassed && (s1Vca || s1Fet || s1Opto), ! bypassed && (s2Vca || s2Fet || s2Opto) };
            for (int st = 0; st < 2; ++st)
            {
                const auto ink = stEn[static_cast<size_t> (st)]
                                     ? readableTone (stageAccentColour (st))
                                     : colour::text.interpolatedWith (colour::textDim, 0.65f);
                for (int d = 0; d < 6; ++d)
                {
                    const int pIdx = kStageDialParamIdx[static_cast<size_t> (st)][static_cast<size_t> (d)];
                    (void) specs;
                    (void) e;
                    stageReadouts[static_cast<size_t> (st)][static_cast<size_t> (d)]->setDisplay (
                        formatParamValue (pIdx, stageDials[static_cast<size_t> (st)][static_cast<size_t> (d)]->getValue(), g.small), ink);
                }
            }
        }
    }

    // =========================================================================================
    // Painting
    // =========================================================================================
    void MrComperoView::paintHeader (juce::Graphics& g, const LayoutGeom& geom) const
    {
        const float s = geom.s;
        const bool small = geom.small;

        // Top header bar (rounded top, flat bottom at y=52)
        g.setColour (cPanel());
        g.fillRoundedRectangle (geom.rectF (2.0f, 2.0f, 856.0f, 50.0f), 12.0f * s);
        g.fillRect (geom.rectF (2.0f, 37.0f, 856.0f, 15.0f));
        g.setColour (cHair());
        g.drawLine (geom.px (3.0f), geom.py (52.0f), geom.px (857.0f), geom.py (52.0f), std::max (0.9f, 1.0f * s));

        // 1. Clickable Mr Compero identity badge + title/subtitle
        const auto badge = geom.rectF (13.0f, 10.0f, 33.0f, 33.0f);
        g.setColour (cPanel().interpolatedWith (colour::accent, 0.10f));
        g.fillRoundedRectangle (badge, 8.0f * s);
        g.setColour (cPanel().interpolatedWith (colour::accent, 0.30f));
        g.drawRoundedRectangle (badge, 8.0f * s, std::max (0.8f, 1.0f * s));
        tabler::draw (g, tabler::Icon::gauge,
                      juce::Rectangle<float> (21.0f * s, 21.0f * s).withCentre ({ geom.px (29.5f), geom.py (26.5f) }),
                      colour::accent, 1.8f);

        g.setColour (colour::text);
        g.setFont (font (std::max (8.5f, (small ? 19.5f : 16.4f) * s), Weight::semibold));
        if (small)
        {
            g.drawText ("Mr Compero", geom.rect (55.0f, 10.0f, 154.0f, 33.0f), juce::Justification::centredLeft, false);
        }
        else
        {
            g.drawText ("Mr Compero", geom.rect (55.0f, 8.0f, 154.0f, 22.0f), juce::Justification::centredLeft, false);
            g.setColour (colour::textDim);
            g.setFont (font (std::max (7.5f, 10.7f * s), Weight::medium));
            g.drawText ("Dual-stage serial compressor", geom.rect (55.0f, 28.0f, 158.0f, 16.0f), juce::Justification::centredLeft, false);
        }

        // 2. Unified Preset Bar (216, 10, 283, 33)
        const auto pBar = geom.rectF (216.0f, 10.0f, 283.0f, 33.0f);
        g.setColour (cRaised());
        g.fillRoundedRectangle (pBar, 7.0f * s);
        g.setColour (cStroke());
        g.drawRoundedRectangle (pBar, 7.0f * s, std::max (0.8f, 1.0f * s));

        tabler::draw (g, tabler::Icon::chevronLeft,
                      juce::Rectangle<float> (16.0f * s, 16.0f * s).withCentre ({ geom.px (233.0f), geom.py (26.5f) }),
                      colour::text, 1.8f);
        tabler::draw (g, tabler::Icon::chevronRight,
                      juce::Rectangle<float> (16.0f * s, 16.0f * s).withCentre ({ geom.px (482.0f), geom.py (26.5f) }),
                      colour::text, 1.8f);

        g.setColour (cHair());
        g.drawLine (geom.px (250.0f), geom.py (15.0f), geom.px (250.0f), geom.py (38.0f), std::max (0.8f, 1.0f * s));
        g.drawLine (geom.px (465.0f), geom.py (15.0f), geom.px (465.0f), geom.py (38.0f), std::max (0.8f, 1.0f * s));

        tabler::draw (g, tabler::Icon::search,
                      juce::Rectangle<float> (14.0f * s, 14.0f * s).withCentre ({ geom.px (264.0f), geom.py (26.5f) }),
                      colour::textDim, 1.8f);

        const juce::String fullLabel = currentPresetLabel();
        const int maxChars = small ? 17 : 25;
        juce::String shownLabel = fullLabel;
        if (shownLabel.length() > maxChars)
            shownLabel = shownLabel.substring (0, maxChars - 1).trimEnd() + utf8Ellipsis();
        const float pFontSz = small ? 14.6f : (fullLabel.length() > 21 ? 11.2f : 12.2f);
        g.setColour (colour::text);
        g.setFont (font (std::max (7.5f, pFontSz * s), Weight::semibold));
        g.drawText (shownLabel, geom.rect (276.0f, 10.0f, 164.0f, 33.0f), juce::Justification::centredLeft, true);

        drawLocalIcon (g, LocalIcon::chevronDown,
                       juce::Rectangle<float> (14.0f * s, 14.0f * s).withCentre ({ geom.px (451.0f), geom.py (26.5f) }),
                       colour::textDim, 1.8f);

        // 3. Restore active bank button (506, 10, 34, 33)
        const auto rstR = geom.rectF (506.0f, 10.0f, 34.0f, 33.0f);
        g.setColour (cRaised());
        g.fillRoundedRectangle (rstR, 7.0f * s);
        g.setColour (cStroke());
        g.drawRoundedRectangle (rstR, 7.0f * s, std::max (0.8f, 1.0f * s));
        tabler::draw (g, tabler::Icon::restore,
                      juce::Rectangle<float> (17.0f * s, 17.0f * s).withCentre ({ geom.px (523.0f), geom.py (26.5f) }),
                      colour::text, 1.8f);

        g.setColour (cHair());
        g.drawLine (geom.px (550.0f), geom.py (13.0f), geom.px (550.0f), geom.py (40.0f), std::max (0.8f, 1.0f * s));

        // 4. A | B Segmented Selector (561, 10, 72, 33)
        const auto abTray = geom.rectF (561.0f, 10.0f, 72.0f, 33.0f);
        g.setColour (cPlot());
        g.fillRoundedRectangle (abTray, 7.0f * s);
        g.setColour (cStroke());
        g.drawRoundedRectangle (abTray, 7.0f * s, std::max (0.8f, 1.0f * s));

        const auto activePill = geom.rectF (564.0f + 33.0f * static_cast<float> (activeAbSlot), 13.0f, 33.0f, 27.0f);
        g.setColour (colour::accent);
        g.fillRoundedRectangle (activePill, 5.0f * s);

        g.setFont (font (std::max (7.5f, (small ? 15.2f : 12.8f) * s), Weight::semibold));
        for (int b = 0; b < 2; ++b)
        {
            g.setColour (b == activeAbSlot ? colour::onAccent : colour::textDim);
            g.drawText (b == 0 ? "A" : "B",
                        geom.rect (564.0f + 33.0f * static_cast<float> (b), 13.0f, 33.0f, 27.0f),
                        juce::Justification::centred, false);
        }

        // 5. Directional Copy button (640, 10, 65, 33)
        const auto cpR = geom.rectF (640.0f, 10.0f, 65.0f, 33.0f);
        g.setColour (cRaised());
        g.fillRoundedRectangle (cpR, 7.0f * s);
        g.setColour (cStroke());
        g.drawRoundedRectangle (cpR, 7.0f * s, std::max (0.8f, 1.0f * s));
        g.setColour (colour::text);
        g.setFont (font (std::max (7.5f, 13.0f * s), Weight::semibold));
        g.drawText (activeAbSlot == 0 ? "A" : "B", geom.rect (644.0f, 10.0f, 22.0f, 33.0f), juce::Justification::centred, false);
        tabler::draw (g, tabler::Icon::copyArrowRight,
                      juce::Rectangle<float> (14.0f * s, 14.0f * s).withCentre ({ geom.px (672.5f), geom.py (26.5f) }),
                      colour::text, 1.8f);
        g.drawText (activeAbSlot == 0 ? "B" : "A", geom.rect (679.0f, 10.0f, 22.0f, 33.0f), juce::Justification::centred, false);

        g.setColour (cHair());
        g.drawLine (geom.px (716.0f), geom.py (13.0f), geom.px (716.0f), geom.py (40.0f), std::max (0.8f, 1.0f * s));

        // 6. Global Active switch (721..847)
        const bool isActive = ! bypassed;
        g.setColour (colour::text);
        g.setFont (font (std::max (7.5f, (small ? 14.5f : 12.6f) * s), Weight::semibold));
        g.drawText (isActive ? "Active" : (small ? "Bypass" : "Bypassed"),
                    geom.rect (720.0f, 10.0f, 71.0f, 33.0f), juce::Justification::centredRight, false);

        const auto track = geom.rectF (800.0f, 16.0f, 44.0f, 21.0f);
        g.setColour (isActive ? colour::accent : cRaised());
        g.fillRoundedRectangle (track, 10.5f * s);
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (track, 10.5f * s, std::max (0.8f, 1.0f * s));

        const float thumbR = 7.2f * s;
        const float thumbCx = geom.px (isActive ? 833.0f : 811.0f);
        const float thumbCy = geom.py (26.5f);
        g.setColour (isActive ? colour::onAccent : colour::textDim);
        g.fillEllipse (thumbCx - thumbR, thumbCy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
    }

    void MrComperoView::paintGlobalRow (juce::Graphics& g, const LayoutGeom& geom) const
    {
        const float s = geom.s;
        const bool small = geom.small;
        const bool isActive = ! bypassed;

        // Global card (12, 60, 836, 61)
        const auto card = geom.rectF (12.0f, 60.0f, 836.0f, 61.0f);
        g.setColour (cPanel());
        g.fillRoundedRectangle (card, 9.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (card, 9.0f * s, std::max (0.8f, 1.0f * s));

        for (const float dx : { 87.0f, 247.0f, 394.0f, 665.0f })
            g.drawLine (geom.px (dx), geom.py (69.0f), geom.px (dx), geom.py (112.0f), std::max (0.8f, 1.0f * s));

        // 1. Power switch
        g.setColour (colour::text);
        g.setFont (font (std::max (7.0f, (small ? 14.4f : 11.6f) * s), Weight::semibold));
        g.drawText ("Power", geom.rect (14.0f, 66.0f, 70.0f, 19.0f), juce::Justification::centred, false);

        const auto pTrack = geom.rectF (30.0f, 89.0f, 38.0f, 19.0f);
        g.setColour (isActive ? colour::accent : cPlot());
        g.fillRoundedRectangle (pTrack, 9.5f * s);
        g.setColour (isActive ? colour::accent : cStroke());
        g.drawRoundedRectangle (pTrack, 9.5f * s, std::max (0.8f, 1.0f * s));
        const float pThumbR = 6.8f * s;
        g.setColour (isActive ? colour::onAccent : colour::textDim);
        g.fillEllipse (geom.px (isActive ? 58.0f : 40.0f) - pThumbR, geom.py (98.5f) - pThumbR, pThumbR * 2.0f, pThumbR * 2.0f);

        // 2. Input & Mix titles (dials and readout pills are child components)
        const auto lblCol = isActive ? colour::text : colour::text.interpolatedWith (colour::textDim, 0.60f);
        g.setColour (lblCol);
        g.setFont (font (std::max (7.0f, (small ? 14.4f : 11.7f) * s), Weight::semibold));
        g.drawText ("Input", geom.rect (162.5f, 66.0f, 73.0f, 19.0f), juce::Justification::centred, false);
        g.drawText ("Mix",   geom.rect (313.5f, 66.0f, 69.0f, 19.0f), juce::Justification::centred, false);

        // 3. Stage 2 key section (394..665)
        const bool extConnected = isExtSidechainConnected();
        const bool warning = s2Ext && ! extConnected;

        g.setColour (colour::text);
        g.setFont (font (std::max (7.0f, (small ? 13.8f : 11.4f) * s), Weight::semibold));
        g.drawText (small ? "S2 key" : "Stage 2 key", geom.rect (407.0f, 66.0f, 76.0f, 18.0f), juce::Justification::centredLeft, false);

        // EXT button (407, 87, 68, 26)
        const auto extR = geom.rectF (407.0f, 87.0f, 68.0f, 26.0f);
        g.setColour (s2Ext ? colour::accent : cRaised());
        g.fillRoundedRectangle (extR, 6.0f * s);
        g.setColour (s2Ext ? colour::accent : cStroke());
        g.drawRoundedRectangle (extR, 6.0f * s, std::max (0.8f, 1.0f * s));
        const float extDotR = 3.2f * s;
        g.setColour (s2Ext ? colour::onAccent : colour::textDim);
        g.fillEllipse (geom.px (420.0f) - extDotR, geom.py (100.0f) - extDotR, extDotR * 2.0f, extDotR * 2.0f);
        g.setColour (s2Ext ? colour::onAccent : colour::text);
        g.setFont (font (std::max (7.0f, (small ? 14.2f : 12.2f) * s), Weight::semibold));
        g.drawText ("EXT", geom.rect (426.0f, 87.0f, 44.0f, 26.0f), juce::Justification::centred, false);

        // Key route chooser (486, 68, 166, 25)
        const auto keyR = geom.rectF (486.0f, 68.0f, 166.0f, 25.0f);
        g.setColour (cRaised());
        g.fillRoundedRectangle (keyR, 6.0f * s);
        g.setColour (warning ? colour::warning : cStroke());
        g.drawRoundedRectangle (keyR, 6.0f * s, std::max (0.8f, 1.0f * s));
        g.setColour (colour::text);
        g.setFont (font (std::max (7.0f, (small ? 14.0f : 11.8f) * s), Weight::semibold));
        g.drawText (keyBoxDisplayText(), geom.rect (495.0f, 68.0f, 134.0f, 25.0f), juce::Justification::centredLeft, true);
        drawLocalIcon (g, LocalIcon::chevronDown,
                       juce::Rectangle<float> (13.0f * s, 13.0f * s).withCentre ({ geom.px (638.0f), geom.py (80.5f) }),
                       colour::textDim, 1.8f);

        // Effective key status line (y = 106)
        const float stDotR = 3.1f * s;
        g.setColour (warning ? colour::warning : (extConnected ? colour::success : colour::textDim));
        g.fillEllipse (geom.px (492.0f) - stDotR, geom.py (106.0f) - stDotR, stDotR * 2.0f, stDotR * 2.0f);
        g.setColour (warning ? readableTone (colour::warning) : colour::textDim);
        g.setFont (font (std::max (7.0f, (small ? 13.8f : 11.4f) * s), Weight::medium));
        g.drawText (effectiveKeyStatusText(), geom.rect (501.0f, 97.0f, 158.0f, 18.0f), juce::Justification::centredLeft, true);

        // 4. Oversampling section (665..848)
        g.setColour (colour::text);
        g.setFont (font (std::max (7.0f, (small ? 14.2f : 11.6f) * s), Weight::semibold));
        g.drawText (small ? "OS" : "Oversampling", geom.rect (679.0f, 66.0f, 96.0f, 18.0f), juce::Justification::centredLeft, false);

        const int lat = currentReportedLatencySamples();
        g.setColour (colour::textDim);
        g.setFont (monoFont (std::max (7.4f, (small ? 14.0f : 11.2f) * s)));
        g.drawText (juce::String (lat) + " smp", geom.rect (752.0f, 66.0f, 82.0f, 18.0f), juce::Justification::centredRight, false);

        const auto osTray = geom.rectF (678.0f, 87.0f, 157.0f, 26.0f);
        g.setColour (cPlot());
        g.fillRoundedRectangle (osTray, 6.0f * s);
        g.setColour (cStroke());
        g.drawRoundedRectangle (osTray, 6.0f * s, std::max (0.8f, 1.0f * s));

        const int osIdx = oversample4x ? 1 : 0;
        const auto osPill = geom.rectF (681.0f + 75.5f * static_cast<float> (osIdx), 90.0f, 75.5f, 20.0f);
        g.setColour (colour::accent);
        g.fillRoundedRectangle (osPill, 4.0f * s);

        g.setFont (font (std::max (7.0f, (small ? 13.8f : 12.2f) * s), Weight::semibold));
        for (int n = 0; n < 2; ++n)
        {
            g.setColour (osIdx == n ? colour::onAccent : colour::textDim);
            g.drawText ((n == 0 ? "1" : "4") + utf8Times(),
                        geom.rect (681.0f + 75.5f * static_cast<float> (n), 90.0f, 75.5f, 20.0f),
                        juce::Justification::centred, false);
        }
    }

    void MrComperoView::paintAnalogVuMeter (juce::Graphics& g, int stageIndex, const LayoutGeom& geom,
                                            juce::Rectangle<float> bounds, float grDb,
                                            bool stageEnabled) const
    {
        const float s = geom.s;
        const bool small = geom.small;
        const bool hc = isHighContrastLook();
        const bool lit = stageEnabled && ! hc;
        const float backing = std::clamp (static_cast<float> (g.getInternalContext().getPhysicalPixelScaleFactor()), 1.0f, 3.0f);

        const int wPx = std::max (16, juce::roundToInt (bounds.getWidth()));
        const int hPx = std::max (12, juce::roundToInt (bounds.getHeight()));

        auto& cache = meterCaches[static_cast<size_t> (stageIndex)];
        if (! cache.image.isValid() || cache.widthPx != wPx || cache.heightPx != hPx
            || std::fabs (cache.backingScale - backing) > 0.01f
            || cache.lit != lit || cache.enabled != stageEnabled || cache.small != small
            || cache.lookGen != lookGeneration)
        {
            const int imgW = std::max (16, juce::roundToInt (static_cast<float> (wPx) * backing));
            const int imgH = std::max (12, juce::roundToInt (static_cast<float> (hPx) * backing));
            cache.image = juce::Image (juce::Image::ARGB, imgW, imgH, true);
            cache.widthPx = wPx;
            cache.heightPx = hPx;
            cache.backingScale = backing;
            cache.lit = lit;
            cache.enabled = stageEnabled;
            cache.small = small;
            cache.lookGen = lookGeneration;

            juce::Graphics mg (cache.image);
            mg.addTransform (juce::AffineTransform::scale (backing));

            const float sx = static_cast<float> (wPx) / 190.0f;
            const float sy = static_cast<float> (hPx) / 98.0f;
            const float ms = std::min (sx, sy);

            // Outer recessed bezel (0, 0, 190, 98)
            const juce::Rectangle<float> outer (0.0f, 0.0f, static_cast<float> (wPx), static_cast<float> (hPx));
            mg.setColour (cShade());
            mg.fillRoundedRectangle (outer, 7.0f * ms);
            mg.setColour (cStroke());
            mg.drawRoundedRectangle (outer.reduced (0.5f), 7.0f * ms, std::max (0.8f, 1.0f * ms));

            // Inner meter glass (4, 4, 182, 90)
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
                mg.setColour (stageEnabled ? cPlot() : cRaised());
                mg.fillRoundedRectangle (inner, 4.0f * ms);
            }

            // Clip scale art to inner glass
            juce::Path glassClip;
            glassClip.addRoundedRectangle (inner, 4.0f * ms);
            mg.reduceClipRegion (glassClip);

            const float opacity = stageEnabled ? 1.0f : 0.72f;
            const auto inkCol = (lit ? vuPaperInk() : colour::text).withMultipliedAlpha (opacity);
            const auto redCol = (lit ? vuPaperRed() : colour::danger).withMultipliedAlpha (opacity);

            // Pivot in local meter coordinates: logical (741 - 646, Y+123 - (Y+31)) = (95, 92)
            const float cx = 95.0f * sx;
            const float cy = 92.0f * sy;
            constexpr float angMin = -0.68f;
            constexpr float angZero = 0.42f;
            constexpr float angMax = 0.68f;

            // Main dark scale arc (-20..0), red +3 arc (0..+3), inner fine arc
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

            // Calibrated GR ticks & labels (-20..+3)
            auto isMajorTick = [small] (int k) noexcept -> bool
            {
                if (small)
                    return k == -20 || k == -10 || k == -5 || k == 0 || k == 3;
                return k == -20 || k == -10 || k == -7 || k == -5 || k == -3 || k == -2 || k == -1 || k == 0 || k == 3;
            };

            mg.setFont (font (std::max (5.8f, (small ? 11.4f : 9.0f) * ms), Weight::semibold));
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
                    const juce::String txt = k == 3 ? "+3" : juce::String (k);
                    mg.drawText (txt,
                                 juce::Rectangle<float> (26.0f * ms, 12.0f * ms).withCentre ({ lp.x, lp.y + 0.5f * ms }).toNearestInt(),
                                 juce::Justification::centred, false);
                }
            }

            // Bottom-left engraving: "GR  VU" or "BYPASS"
            mg.setColour (inkCol);
            mg.setFont (font (std::max (6.5f, (small ? 12.8f : 11.0f) * ms), Weight::semibold));
            mg.drawText (stageEnabled ? "GR  VU" : "BYPASS",
                         juce::Rectangle<float> (15.0f * sx, 72.0f * sy, 74.0f * sx, 16.0f * sy).toNearestInt(),
                         juce::Justification::centredLeft, false);
        }

        // Blit static cached meter face
        g.drawImage (cache.image, bounds);

        // Draw dynamic needle + pivot dome on top (clipped to inner glass)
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

            const float opacity = stageEnabled ? 1.0f : 0.72f;
            const auto inkCol = (lit ? vuPaperInk() : colour::text).withMultipliedAlpha (opacity);
            const float cx = bounds.getX() + 95.0f * sx;
            const float cy = bounds.getY() + 92.0f * sy;
            const float angleRad = grDbToNeedleAngleRad (stageEnabled ? grDb : 0.0f);

            // Needle with matching 1.78 horizontal stretch transform
            auto xformPt = [&] (float lx, float ly) noexcept -> juce::Point<float>
            {
                const float ca = std::cos (angleRad);
                const float sa = std::sin (angleRad);
                const float rx = lx * ca - ly * sa;
                const float ry = lx * sa + ly * ca;
                return { cx + 1.78f * rx * ms, cy + ry * ms };
            };

            g.setColour (colour::onContent.withAlpha (0.16f * opacity));
            g.drawLine ({ xformPt (0.85f, -4.0f), xformPt (0.85f, -61.0f) }, std::max (1.0f, 1.6f * s));
            g.setColour (inkCol);
            g.drawLine ({ xformPt (0.0f, -4.0f), xformPt (0.0f, -62.0f) }, std::max (0.9f, 1.25f * s));

            // Pivot hood dome: M 81 93 q 3 -11 14 -11 t 14 11 Z (relative to 646, Y+31)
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

    void MrComperoView::paintStageRow (juce::Graphics& g, int stageIndex, const LayoutGeom& geom) const
    {
        const float s = geom.s;
        const bool small = geom.small;
        const float Y = 129.0f + 147.0f * static_cast<float> (stageIndex);

        const bool vca  = stageIndex == 0 ? s1Vca  : s2Vca;
        const bool fet  = stageIndex == 0 ? s1Fet  : s2Fet;
        const bool opto = stageIndex == 0 ? s1Opto : s2Opto;
        const std::array<bool, 3> circOn { vca, fet, opto };
        const int activeCount = (vca ? 1 : 0) + (fet ? 1 : 0) + (opto ? 1 : 0);
        const bool enabled = ! bypassed && activeCount > 0;

        const auto stageHue = stageAccentColour (stageIndex);
        const auto activeTone = enabled ? stageHue : colour::textDim;
        const auto readTone = readableTone (activeTone);

        // Card frame (12, Y, 836, 139)
        const auto card = geom.rectF (12.0f, Y, 836.0f, 139.0f);
        g.setColour (cPanel());
        g.fillRoundedRectangle (card, 10.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (card, 10.0f * s, std::max (0.8f, 1.0f * s));

        // Top accent stripe (24..622 at Y+1)
        g.setColour (stageHue);
        g.drawLine (geom.px (24.0f), geom.py (Y + 1.0f), geom.px (622.0f), geom.py (Y + 1.0f), std::max (1.4f, 2.0f * s));

        // Stage badge (24, Y+8, 26, 24)
        const auto badge = geom.rectF (24.0f, Y + 8.0f, 26.0f, 24.0f);
        g.setColour (cPanel().interpolatedWith (stageHue, 0.10f));
        g.fillRoundedRectangle (badge, 6.0f * s);
        g.setColour (cPanel().interpolatedWith (stageHue, 0.40f));
        g.drawRoundedRectangle (badge, 6.0f * s, std::max (0.8f, 1.0f * s));
        const auto iconBox = juce::Rectangle<float> (17.0f * s, 17.0f * s).withCentre ({ geom.px (37.0f), geom.py (Y + 20.0f) });
        if (stageIndex == 0)
            drawLocalIcon (g, LocalIcon::heartbeat, iconBox, readableTone (stageHue), 1.8f);
        else
            drawLocalIcon (g, LocalIcon::waveformBars, iconBox, readableTone (stageHue), 1.8f);

        // Stage title
        g.setColour (colour::text);
        g.setFont (font (std::max (8.0f, (small ? 15.6f : 13.6f) * s), Weight::semibold));
        g.drawText (stageIndex == 0 ? "Stage 1" : "Stage 2",
                    geom.rect (58.0f, Y + 8.0f, 68.0f, 24.0f), juce::Justification::centredLeft, false);

        // Three independent circuit toggles (129, 210, 291; 74 x 24)
        for (int c = 0; c < 3; ++c)
        {
            const float bx = kCircuitXs[static_cast<size_t> (c)];
            const float by = Y + 8.0f;
            const auto br = geom.rectF (bx, by, 74.0f, 24.0f);
            const bool on = circOn[static_cast<size_t> (c)];
            const auto cCol = circuitColour (c);
            const auto fg = readableTone (cCol);

            g.setColour (on ? cPanel().interpolatedWith (cCol, 0.15f) : cRaised());
            g.fillRoundedRectangle (br, 5.0f * s);
            g.setColour (on ? cCol : cStroke());
            g.drawRoundedRectangle (br, 5.0f * s, std::max (0.8f, 1.1f * s));

            if (on)
            {
                tabler::draw (g, tabler::Icon::check,
                              juce::Rectangle<float> (14.0f * s, 14.0f * s).withCentre ({ geom.px (bx + 13.0f), geom.py (by + 12.0f) }),
                              fg, 1.8f);
            }
            else
            {
                const float rDot = 3.4f * s;
                g.setColour (colour::textDim);
                g.drawEllipse (geom.px (bx + 13.0f) - rDot, geom.py (by + 12.0f) - rDot,
                               rDot * 2.0f, rDot * 2.0f, std::max (0.8f, 1.15f * s));
            }

            g.setColour (on ? fg : colour::textDim);
            g.setFont (font (std::max (7.0f, (small ? 13.6f : 11.5f) * s), Weight::semibold));
            g.drawText (kCircuitNames[static_cast<size_t> (c)],
                        geom.rect (bx + 21.0f, by, 49.0f, 24.0f), juce::Justification::centred, false);
        }

        // Equal-weight segment bars + blend summary text
        if (activeCount > 0)
        {
            const float totalW = 57.0f;
            const float gap = 2.0f;
            const float segW = (totalW - gap * static_cast<float> (activeCount - 1)) / static_cast<float> (activeCount);
            int slot = 0;
            for (int c = 0; c < 3; ++c)
            {
                if (! circOn[static_cast<size_t> (c)])
                    continue;
                g.setColour (circuitColour (c));
                g.fillRoundedRectangle (geom.rectF (382.0f + static_cast<float> (slot) * (segW + gap), Y + 16.0f, segW, 8.0f), 2.0f * s);
                ++slot;
            }
            g.setColour (readTone);
            g.setFont (font (std::max (6.8f, (small ? 13.2f : 11.3f) * s), Weight::semibold));
            g.drawText (blendSummaryText (vca, fet, opto, small),
                        geom.rect (448.0f, Y + 10.0f, 92.0f, 20.0f), juce::Justification::centredLeft, false);
        }
        else
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::max (7.0f, (small ? 13.6f : 11.6f) * s), Weight::semibold));
            g.drawText (blendSummaryText (false, false, false, small),
                        geom.rect (382.0f, Y + 10.0f, 130.0f, 20.0f), juce::Justification::centredLeft, false);
        }

        // Right-aligned stage status text (ends at x=622)
        const bool s2Warn = (stageIndex == 1) && s2Ext && ! isExtSidechainConnected() && enabled;
        g.setColour (s2Warn ? readableTone (colour::warning) : colour::textDim);
        g.setFont (font (std::max (6.8f, (small ? 12.8f : 11.2f) * s), Weight::medium));
        g.drawText (stageStatusText (stageIndex),
                    geom.rect (520.0f, Y + 10.0f, 102.0f, 20.0f), juce::Justification::centredRight, true);

        // Six dial labels (Threshold, Ratio, Attack, Release, Make-up, SC HPF)
        const auto lblCol = enabled ? colour::text : colour::text.interpolatedWith (colour::textDim, 0.60f);
        g.setColour (lblCol);
        g.setFont (font (std::max (7.0f, (small ? 14.2f : 11.7f) * s), Weight::semibold));
        for (size_t d = 0; d < 6; ++d)
        {
            const float cx = kStageDialXs[d];
            g.drawText (small ? kDialLabelsCompact[d] : kDialLabelsFull[d],
                        geom.rect (cx - 46.0f, Y + 36.0f, 92.0f, 16.0f), juce::Justification::centred, false);
        }

        // Vertical divider separating controls from analog GR meter
        g.setColour (cHair());
        g.drawLine (geom.px (634.0f), geom.py (Y + 10.0f), geom.px (634.0f), geom.py (Y + 129.0f), std::max (0.8f, 1.0f * s));

        // Meter header: "Gain reduction" (compact "GR") + signed dB readout
        const float dispGr = stageIndex == 0 ? s1DisplayGrDb : s2DisplayGrDb;
        g.setColour (colour::text);
        g.setFont (font (std::max (7.0f, (small ? 13.8f : 11.6f) * s), Weight::semibold));
        g.drawText (small ? "GR" : "Gain reduction",
                    geom.rect (648.0f, Y + 8.0f, 112.0f, 20.0f), juce::Justification::centredLeft, false);

        g.setColour (readTone);
        g.setFont (monoFont (std::max (7.0f, (small ? 14.6f : 12.0f) * s)));
        g.drawText (formatGainReduction (enabled ? dispGr : 0.0f),
                    geom.rect (750.0f, Y + 8.0f, 85.0f, 20.0f), juce::Justification::centredRight, false);

        // Independent warm analog GR VU meter (646, Y+31, 190, 98)
        paintAnalogVuMeter (g, stageIndex, geom, geom.rectF (646.0f, Y + 31.0f, 190.0f, 98.0f), dispGr, enabled);
    }

    void MrComperoView::paintFooter (juce::Graphics& g, const LayoutGeom& geom) const
    {
        const float s = geom.s;
        const bool small = geom.small;

        g.setColour (cHair());
        g.drawLine (geom.px (12.0f), geom.py (422.0f), geom.px (848.0f), geom.py (422.0f), std::max (0.8f, 1.0f * s));

        // 1. Controls - 23 button (12, 428, 118, 26)
        const bool drawerOpen = isControlsDrawerOpen();
        const auto ctrlR = geom.rectF (12.0f, 428.0f, 118.0f, 26.0f);
        g.setColour (drawerOpen ? colour::accent : cRaised());
        g.fillRoundedRectangle (ctrlR, 6.0f * s);
        g.setColour (drawerOpen ? colour::accent : cStroke());
        g.drawRoundedRectangle (ctrlR, 6.0f * s, std::max (0.8f, 1.0f * s));
        drawLocalIcon (g, LocalIcon::listDetails,
                       juce::Rectangle<float> (14.0f * s, 14.0f * s).withCentre ({ geom.px (27.0f), geom.py (441.0f) }),
                       drawerOpen ? colour::onAccent : colour::textDim, 1.8f);
        g.setColour (drawerOpen ? colour::onAccent : colour::text);
        g.setFont (font (std::max (7.0f, (small ? 14.2f : 11.9f) * s), Weight::semibold));
        g.drawText (small ? "23 params" : ("Controls" + utf8Middot() + "23"),
                    geom.rect (39.0f, 428.0f, 88.0f, 26.0f), juce::Justification::centredLeft, false);

        // 2. Init, Save, Delete
        g.setColour (colour::text);
        g.setFont (font (std::max (7.0f, (small ? 14.2f : 12.0f) * s), Weight::semibold));
        g.drawText ("Init", geom.rect (136.0f, 428.0f, 40.0f, 26.0f), juce::Justification::centred, false);

        drawLocalIcon (g, LocalIcon::save,
                       juce::Rectangle<float> (14.0f * s, 14.0f * s).withCentre ({ geom.px (195.0f), geom.py (441.0f) }),
                       colour::textDim, 1.8f);
        g.setColour (colour::text);
        g.setFont (font (std::max (7.0f, (small ? 13.8f : 12.0f) * s), Weight::semibold));
        g.drawText ("Save", geom.rect (207.0f, 428.0f, 40.0f, 26.0f), juce::Justification::centredLeft, false);

        const bool canDel = deleteBtn->isEnabled();
        g.setColour (canDel ? colour::text : cPanel().interpolatedWith (colour::text, 0.54f));
        g.setFont (font (std::max (7.0f, (small ? 13.8f : 12.0f) * s), Weight::medium));
        g.drawText ("Delete", geom.rect (252.0f, 428.0f, 52.0f, 26.0f), juce::Justification::centredLeft, false);

        // 3. Divider + Help
        g.setColour (cHair());
        g.drawLine (geom.px (309.0f), geom.py (431.0f), geom.px (309.0f), geom.py (451.0f), std::max (0.8f, 1.0f * s));

        const bool helpOn = isHelpOpen();
        drawLocalIcon (g, LocalIcon::infoCircle,
                       juce::Rectangle<float> (15.0f * s, 15.0f * s).withCentre ({ geom.px (326.0f), geom.py (441.0f) }),
                       helpOn ? colour::accent : colour::textDim, 1.8f);
        g.setColour (helpOn ? colour::accent : colour::textDim);
        g.setFont (font (std::max (7.0f, (small ? 13.8f : 12.0f) * s), Weight::semibold));
        g.drawText ("Help", geom.rect (338.0f, 428.0f, 40.0f, 26.0f), juce::Justification::centredLeft, false);

        // 4. Nominal calibration reference (hidden when compact)
        if (! small)
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::max (7.0f, 11.5f * s), Weight::medium));
            g.drawText ("0 VU = " + utf8Minus() + "18 dBFS",
                        geom.rect (386.0f, 428.0f, 124.0f, 26.0f), juce::Justification::centredLeft, false);
        }

        // 5. Total GR box (518, 428, 170, 26)
        const auto totR = geom.rectF (518.0f, 428.0f, 170.0f, 26.0f);
        g.setColour (cPlot());
        g.fillRoundedRectangle (totR, 6.0f * s);
        g.setColour (cHair());
        g.drawRoundedRectangle (totR, 6.0f * s, std::max (0.8f, 1.0f * s));
        g.setColour (colour::textDim);
        g.setFont (font (std::max (7.0f, (small ? 13.8f : 11.6f) * s), Weight::semibold));
        g.drawText ("Total GR", geom.rect (529.0f, 428.0f, 76.0f, 26.0f), juce::Justification::centredLeft, false);

        const auto totAccent = ! bypassed ? colour::accent : colour::textDim;
        g.setColour (readableTone (totAccent));
        g.setFont (monoFont (std::max (7.0f, (small ? 14.2f : 12.1f) * s)));
        g.drawText (formatGainReduction (! bypassed ? totalDisplayGrDb : 0.0f),
                    geom.rect (602.0f, 428.0f, 77.0f, 26.0f), juce::Justification::centredRight, false);

        // 6. Divider + Zoom readout + corner grip
        g.setColour (cHair());
        g.drawLine (geom.px (706.0f), geom.py (431.0f), geom.px (706.0f), geom.py (451.0f), std::max (0.8f, 1.0f * s));

        tabler::draw (g, tabler::Icon::zoomIn,
                      juce::Rectangle<float> (16.0f * s, 16.0f * s).withCentre ({ geom.px (726.0f), geom.py (441.0f) }),
                      colour::textDim, 1.8f);
        g.setColour (colour::text);
        g.setFont (font (std::max (7.0f, (small ? 14.6f : 12.0f) * s), Weight::semibold));
        g.drawText (juce::String (juce::roundToInt (s * 100.0f)) + "%",
                    geom.rect (740.0f, 428.0f, 46.0f, 26.0f), juce::Justification::centredLeft, false);
        drawLocalIcon (g, LocalIcon::chevronDown,
                       juce::Rectangle<float> (14.0f * s, 14.0f * s).withCentre ({ geom.px (793.0f), geom.py (441.0f) }),
                       colour::textDim, 1.8f);
    }

    void MrComperoView::paintLiveDragOverlay (juce::Graphics& g, const LayoutGeom& geom) const
    {
        const float s = geom.s;
        if (showingDragTip && activeDragValue.isNotEmpty())
        {
            const juce::String text = activeDragLabel + "  " + activeDragValue;
            const auto f = monoFont (std::max (8.5f, 10.5f * s));
            const float w = std::max (96.0f * s, juce::GlyphArrangement::getStringWidth (f, text) + 18.0f * s);
            const float h = 22.0f * s;
            const float tx = juce::jlimit (8.0f, static_cast<float> (getWidth()) - w - 8.0f, activeDragAnchor.x - w * 0.5f);
            const float ty = juce::jlimit (54.0f * s, static_cast<float> (getHeight()) - h - 8.0f, activeDragAnchor.y - 44.0f * s);
            const juce::Rectangle<float> tip (tx, ty, w, h);

            g.setColour (cPlot().withAlpha (0.95f));
            g.fillRoundedRectangle (tip, 5.0f * s);
            g.setColour (colour::accent);
            g.drawRoundedRectangle (tip, 5.0f * s, std::max (1.0f, 1.2f * s));
            g.setColour (colour::text);
            g.setFont (f);
            g.drawText (text, tip.toNearestInt(), juce::Justification::centred, false);
        }

        if (draggingScale)
        {
            const auto badge = geom.rectF (776.0f, 396.0f, 56.0f, 22.0f);
            g.setColour (cPanel());
            g.fillRoundedRectangle (badge, 5.0f * s);
            g.setColour (colour::accent);
            g.drawRoundedRectangle (badge, 5.0f * s, 1.2f);
            g.setColour (colour::text);
            g.setFont (monoFont (std::max (8.5f, 10.5f * s)));
            g.drawText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                        badge.toNearestInt(), juce::Justification::centred, false);
        }
    }

    void MrComperoView::paint (juce::Graphics& g)
    {
        g.fillAll (cPlot());

        const auto geom = computeGeom();
        const float s = geom.s;

        // Outer rounded v5.1 plugin chassis (1, 1, 858, 458, rx=13)
        const auto chassis = geom.rectF (1.0f, 1.0f, 858.0f, 458.0f);
        g.setColour (cBase());
        g.fillRoundedRectangle (chassis, 13.0f * s);
        g.setColour (cStroke());
        g.drawRoundedRectangle (chassis, 13.0f * s, std::max (0.9f, 1.3f * s));

        paintHeader (g, geom);
        paintGlobalRow (g, geom);
        paintStageRow (g, 0, geom);
        paintStageRow (g, 1, geom);
        paintFooter (g, geom);
        paintLiveDragOverlay (g, geom);
    }
}
