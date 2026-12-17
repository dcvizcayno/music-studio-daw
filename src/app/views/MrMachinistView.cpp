#include "MrMachinistView.h"

#include "EffectEditor.h"
#include "EffectPresetView.h"
#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../Theme.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ms::app
{
    using namespace ui;
    namespace mm = dsp::mrMachinist;

    namespace
    {
        constexpr float piF = juce::MathConstants<float>::pi;
        constexpr float degToRad = piF / 180.0f;

        [[nodiscard]] const dsp::ParamSpec* specAt (int i)
        {
            const auto& sp = mm::specs();
            return (i >= 0 && static_cast<size_t> (i) < sp.size()) ? &sp[static_cast<size_t> (i)] : nullptr;
        }

        [[nodiscard]] float sanitize (int i, float v)
        {
            const auto* sp = specAt (i);
            if (sp == nullptr)
                return 0.0f;
            if (! std::isfinite (v))
                v = sp->defaultValue;
            v = juce::jlimit (sp->min, sp->max, v);
            if (i == mm::noiseIndex || i == mm::ipsIndex)
                v = std::round (v);
            return v;
        }

        [[nodiscard]] float finiteOr (float v, float lo, float hi, float fallback) noexcept
        {
            return std::isfinite (v) ? juce::jlimit (lo, hi, v) : fallback;
        }

        [[nodiscard]] std::map<std::string, float> captureParams (const model::Effect& e)
        {
            std::map<std::string, float> out;
            int i = 0;
            for (const auto& sp : mm::specs())
            {
                const auto it = e.params.find (sp.id);
                out[sp.id] = sanitize (i, it != e.params.end() ? it->second : sp.defaultValue);
                ++i;
            }
            return out;
        }

        [[nodiscard]] std::map<std::string, float> defaultParamMap()
        {
            std::map<std::string, float> out;
            for (const auto& sp : mm::specs())
                out[sp.id] = sp.defaultValue;
            return out;
        }

        [[nodiscard]] bool paramsEqual (const std::map<std::string, float>& a, const std::map<std::string, float>& b)
        {
            for (const auto& sp : mm::specs())
            {
                const auto ia = a.find (sp.id);
                const auto ib = b.find (sp.id);
                const float va = (ia != a.end()) ? ia->second : sp.defaultValue;
                const float vb = (ib != b.end()) ? ib->second : sp.defaultValue;
                if (std::fabs (va - vb) > 1.0e-3f * std::max (1.0f, std::fabs (vb)))
                    return false;
            }
            return true;
        }

        [[nodiscard]] bool isHighContrastLook() noexcept
        {
            return currentLook().id == "high-contrast";
        }

        [[nodiscard]] float relativeLuminance (juce::Colour c) noexcept
        {
            auto lin = [] (float ch) noexcept
            {
                return ch <= 0.03928f ? (ch / 12.92f) : std::pow ((ch + 0.055f) / 1.055f, 2.4f);
            };
            return 0.2126f * lin (c.getFloatRed()) + 0.7152f * lin (c.getFloatGreen()) + 0.0722f * lin (c.getFloatBlue());
        }

        [[nodiscard]] float contrastRatio (juce::Colour a, juce::Colour b) noexcept
        {
            const float la = relativeLuminance (a);
            const float lb = relativeLuminance (b);
            return (std::max (la, lb) + 0.05f) / (std::min (la, lb) + 0.05f);
        }

        /** Ensures readable foreground colour over `bg` using only theme-derived adjustments. */
        [[nodiscard]] juce::Colour readableOn (juce::Colour fg, juce::Colour bg, float minRatio = 4.5f) noexcept
        {
            if (contrastRatio (fg, bg) >= minRatio)
                return fg;
            const juce::Colour toward = relativeLuminance (bg) < 0.35f ? colour::text : colour::canvas;
            for (int step = 1; step <= 8; ++step)
            {
                const auto cand = fg.interpolatedWith (toward, static_cast<float> (step) / 8.0f);
                if (contrastRatio (cand, bg) >= minRatio)
                    return cand;
            }
            return contrastRatio (colour::text, bg) >= contrastRatio (colour::onAccent, bg) ? colour::text : colour::onAccent;
        }

        [[nodiscard]] juce::Colour warmCalibrationAccent() noexcept
        {
            if (isHighContrastLook())
                return colour::warning;
            return currentLook().dark
                       ? colour::warning.interpolatedWith (colour::text, 0.14f)
                       : colour::warning.darker (0.28f);
        }

        [[nodiscard]] juce::Point<float> polarPoint (float cx, float cy, float r, float degFromUp) noexcept
        {
            const float rad = (degFromUp - 90.0f) * degToRad;
            return { cx + r * std::cos (rad), cy + r * std::sin (rad) };
        }

        void drawArcDeg (juce::Graphics& g, float cx, float cy, float r, float deg0, float deg1, juce::Colour c, float strokeW)
        {
            if (std::fabs (deg1 - deg0) < 0.05f)
                return;
            juce::Path p;
            p.addCentredArc (cx, cy, r, r, 0.0f, deg0 * degToRad, deg1 * degToRad, true);
            g.setColour (c);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawFocusOutline (juce::Graphics& g, juce::Rectangle<float> bounds, float radius, float s)
        {
            g.setColour (colour::accent);
            g.drawRoundedRectangle (bounds.reduced (std::max (0.75f, 1.0f * s)), radius, std::max (1.25f, 1.8f * s));
        }

        void drawChevronDown (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour c, float strokeW)
        {
            const float cx = box.getCentreX();
            const float cy = box.getCentreY();
            const float w = box.getWidth() * 0.28f;
            const float h = box.getHeight() * 0.18f;
            juce::Path p;
            p.startNewSubPath (cx - w, cy - h);
            p.lineTo (cx, cy + h);
            p.lineTo (cx + w, cy - h);
            g.setColour (c);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawInfoCircleIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour c, float strokeW)
        {
            const float r = std::min (box.getWidth(), box.getHeight()) * 0.40f;
            const float cx = box.getCentreX();
            const float cy = box.getCentreY();
            g.setColour (c);
            g.drawEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f, strokeW);
            g.fillEllipse (cx - strokeW * 0.6f, cy - r * 0.48f, strokeW * 1.2f, strokeW * 1.2f);
            g.drawLine (cx, cy - r * 0.08f, cx, cy + r * 0.48f, strokeW);
        }

        void drawSaveFloppyIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour c, float strokeW)
        {
            const auto r = box.reduced (box.getWidth() * 0.16f);
            juce::Path p;
            p.startNewSubPath (r.getX(), r.getY());
            p.lineTo (r.getRight() - r.getWidth() * 0.26f, r.getY());
            p.lineTo (r.getRight(), r.getY() + r.getHeight() * 0.26f);
            p.lineTo (r.getRight(), r.getBottom());
            p.lineTo (r.getX(), r.getBottom());
            p.closeSubPath();
            g.setColour (c);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.drawRect (juce::Rectangle<float> (r.getX() + r.getWidth() * 0.24f, r.getY(),
                                                r.getWidth() * 0.42f, r.getHeight() * 0.30f),
                        std::max (0.8f, strokeW * 0.85f));
            g.drawRect (juce::Rectangle<float> (r.getX() + r.getWidth() * 0.22f, r.getY() + r.getHeight() * 0.56f,
                                                r.getWidth() * 0.56f, r.getHeight() * 0.44f),
                        std::max (0.8f, strokeW * 0.85f));
        }

        constexpr std::array<int, 6> kDialParamIndices {
            mm::inputDbIndex,
            mm::driveIndex,
            mm::outputDbIndex,
            mm::wowFlutterIndex,
            mm::noiseIndex,
            mm::biasIndex
        };

        constexpr std::array<float, 6> kDialCentersX {
            83.0f, 227.0f, 371.0f,
            529.0f, 673.0f, 817.0f
        };

        [[nodiscard]] const char* dialFullLabel (int paramIndex) noexcept
        {
            switch (paramIndex)
            {
                case mm::inputDbIndex:    return "Input";
                case mm::driveIndex:      return "Drive";
                case mm::outputDbIndex:   return "Output";
                case mm::wowFlutterIndex: return "Wow / flutter";
                case mm::noiseIndex:      return "Noise";
                case mm::biasIndex:       return "Bias";
                default:                  return "";
            }
        }

        [[nodiscard]] const char* dialCompactLabel (int paramIndex) noexcept
        {
            return paramIndex == mm::wowFlutterIndex ? "W/F" : dialFullLabel (paramIndex);
        }

        [[nodiscard]] const char* dialTooltipText (int paramIndex) noexcept
        {
            switch (paramIndex)
            {
                case mm::inputDbIndex:    return "Compensated input drive (-24 to +24 dB). Double-click resets to 0.0 dB.";
                case mm::driveIndex:      return "Tube and tape saturation drive (0.0 to 10.0). Double-click resets to 0.0.";
                case mm::outputDbIndex:   return "Clean linear output trim (-24 to +24 dB). Double-click resets to 0.0 dB.";
                case mm::wowFlutterIndex: return "Stereo-linked tape transport pitch drift (0% to 100%). Double-click resets to 0%.";
                case mm::noiseIndex:      return "Calibrated tape hiss (Off or -120 to -40 dBFS RMS). Double-click resets to Off.";
                case mm::biasIndex:       return "Tape bias calibration (-100% underbias to +100% overbias). Double-click resets to 0%.";
                default:                  return "";
            }
        }
    }

    // =========================================================================================
    // Static pure helpers (testable without a GUI window)
    // =========================================================================================
    float MrMachinistView::vuNeedleAngleDeg (float vuDb) noexcept
    {
        const float clamped = juce::jlimit (0.0f, 1.0f, (finiteOr (vuDb, -60.0f, 24.0f, -20.0f) + 20.0f) / 23.0f);
        return -54.0f + 108.0f * clamped;
    }

    juce::String MrMachinistView::formatParamDisplay (int index, float value)
    {
        const float v = sanitize (index, value);
        switch (index)
        {
            case mm::inputDbIndex:
            case mm::outputDbIndex:
            {
                const float r = std::fabs (v) < 0.05f ? 0.0f : v;
                return (r > 0.0f ? "+" : "") + juce::String (r, 1) + " dB";
            }
            case mm::driveIndex:
                return juce::String (v, 1);
            case mm::ipsIndex:
                return v >= 0.5f ? "15 IPS" : "7.5 IPS";
            case mm::wowFlutterIndex:
                return juce::String (juce::roundToInt (v * 100.0f)) + "%";
            case mm::noiseIndex:
            {
                const int idx = juce::roundToInt (v);
                if (idx <= 0)
                    return "Off";
                return juce::String (idx - 121) + " dBFS";
            }
            case mm::biasIndex:
            {
                const int pct = juce::roundToInt (v * 100.0f);
                return (pct > 0 ? "+" : "") + juce::String (pct) + "%";
            }
            default:
                return juce::String (v, 2);
        }
    }

    std::optional<float> MrMachinistView::parseParamInput (int index, const juce::String& raw)
    {
        juce::String s = raw.trim();
        if (s.isEmpty())
            return std::nullopt;
        // Normalise Unicode minus sign (U+2212) to ASCII '-'
        s = s.replace (juce::String::fromUTF8 ("\xe2\x88\x92"), "-");
        const juce::String lower = s.toLowerCase();

        if (index == mm::ipsIndex)
        {
            if (lower.contains ("7.5") || lower == "7" || lower == "0")
                return 0.0f;
            if (lower.contains ("15") || lower == "1")
                return 1.0f;
            return std::nullopt;
        }

        if (index == mm::noiseIndex)
        {
            if (lower == "off" || lower == "none" || lower == "silent" || lower == "0")
                return 0.0f;
            juce::String cleaned = lower.replace ("dbfs", "").replace ("db", "").trim();
            char* endPtr = nullptr;
            const double parsed = std::strtod (cleaned.toRawUTF8(), &endPtr);
            if (endPtr == cleaned.toRawUTF8() || *endPtr != '\0' || ! std::isfinite (parsed))
                return std::nullopt;
            const int db = juce::roundToInt (parsed);
            if (std::fabs (parsed - static_cast<double> (db)) > 1.0e-4 || db < -120 || db > -40)
                return std::nullopt;
            return static_cast<float> (db + 121);
        }

        juce::String cleaned = lower.replace ("dbfs", "").replace ("db", "").replace ("%", "").trim();
        char* endPtr = nullptr;
        const double parsed = std::strtod (cleaned.toRawUTF8(), &endPtr);
        if (endPtr == cleaned.toRawUTF8() || *endPtr != '\0' || ! std::isfinite (parsed))
            return std::nullopt;

        if (index == mm::wowFlutterIndex || index == mm::biasIndex)
            return sanitize (index, static_cast<float> (parsed / 100.0));
        return sanitize (index, static_cast<float> (parsed));
    }

    juce::String MrMachinistView::formatVuReadout (float vuDb, bool isBypassed)
    {
        if (isBypassed)
            return "Bypassed";
        const float v = finiteOr (vuDb, -60.0f, 24.0f, -40.0f);
        const float r = std::fabs (v) < 0.05f ? 0.0f : v;
        return (r > 0.0f ? "+" : "") + juce::String (r, 1) + " VU";
    }

    juce::String MrMachinistView::formatPeakReadout (float peakDb, bool isBypassed)
    {
        if (isBypassed)
            return "Bypassed";
        const float p = finiteOr (peakDb, -120.0f, 24.0f, -96.0f);
        if (p <= -95.5f)
            return juce::String::fromUTF8 ("\xe2\x89\xa4 -96 dBFS");
        const float r = std::fabs (p) < 0.05f ? 0.0f : p;
        return (r > 0.0f ? "+" : "") + juce::String (r, 1) + " dBFS";
    }

    // =========================================================================================
    // Interactive Subcomponents
    // =========================================================================================
    struct MrMachinistView::ActionButton final : public juce::Component, public juce::SettableTooltipClient
    {
        enum class Style
        {
            iconOnly,
            copyBank,
            footerPill,
            footerFlat
        };

        ActionButton (Style st, juce::String labelText, std::function<void()> cb)
            : style (st), text (std::move (labelText)), onClick (std::move (cb))
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (text);
        }

        void setIcon (tabler::Icon ic) { hasTablerIcon = true; icon = ic; repaint(); }
        void setCustomGlyph (int gId) { customGlyph = gId; repaint(); } // 1=save, 2=info
        void setLabel (const juce::String& t) { text = t; setTitle (t); repaint(); }
        void setSubActive (bool a) { activeHighlight = a; repaint(); }
        void setCopyDirection (bool aToB) { copyAToB = aToB; repaint(); }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float s = ui;
            const bool enabled = isEnabled();
            const float alpha = enabled ? 1.0f : 0.42f;
            const bool compact = compactMode;

            if (style == Style::iconOnly || style == Style::copyBank || style == Style::footerPill)
            {
                const float rx = (style == Style::footerPill ? 5.0f : 8.0f) * s;
                const auto fill = activeHighlight
                                      ? colour::accent.withAlpha (0.18f)
                                      : (hovering && enabled ? colour::raised.brighter (0.06f) : colour::raised);
                const auto border = activeHighlight ? colour::accent : colour::lineStrong;
                if (drawFrame)
                {
                    g.setColour (fill);
                    g.fillRoundedRectangle (b.reduced (0.5f), rx);
                    g.setColour (border);
                    g.drawRoundedRectangle (b.reduced (0.5f), rx, std::max (0.9f, 1.0f * s));
                }
                else if (hovering && enabled)
                {
                    g.setColour (colour::raised.withAlpha (0.55f));
                    g.fillRoundedRectangle (b.reduced (1.5f), rx * 0.7f);
                }
            }
            else if (hovering && enabled)
            {
                g.setColour (colour::raised.withAlpha (0.65f));
                g.fillRoundedRectangle (b.reduced (0.5f), 5.0f * s);
            }

            if (style == Style::iconOnly)
            {
                if (hasTablerIcon)
                {
                    const float icSz = std::min (b.getWidth(), b.getHeight()) * 0.50f;
                    const auto icBox = juce::Rectangle<float> (b.getCentreX() - icSz * 0.5f, b.getCentreY() - icSz * 0.5f, icSz, icSz);
                    tabler::draw (g, icon, icBox, (hovering && enabled ? colour::text : colour::textDim).withAlpha (alpha),
                                  std::max (1.25f, 1.8f * s));
                }
            }
            else if (style == Style::copyBank)
            {
                const float fSize = std::max (9.0f, (compact ? 17.0f : 14.5f) * s);
                g.setFont (font (fSize, Weight::semibold));
                g.setColour (colour::text.withAlpha (alpha));
                const juce::String leftCh = copyAToB ? "A" : "B";
                const juce::String rightCh = copyAToB ? "B" : "A";
                const float third = b.getWidth() / 3.0f;
                g.drawText (leftCh, juce::Rectangle<float> (b.getX(), b.getY(), third, b.getHeight()).toNearestInt(),
                            juce::Justification::centred, false);
                g.drawText (rightCh, juce::Rectangle<float> (b.getRight() - third, b.getY(), third, b.getHeight()).toNearestInt(),
                            juce::Justification::centred, false);
                const float icSz = std::max (9.0f, 14.0f * s);
                const auto icBox = juce::Rectangle<float> (b.getCentreX() - icSz * 0.5f, b.getCentreY() - icSz * 0.5f, icSz, icSz);
                tabler::draw (g, tabler::Icon::copyArrowRight, icBox, colour::text.withAlpha (alpha), std::max (1.2f, 1.6f * s));
            }
            else
            {
                const float padX = compact ? std::max (2.0f, 3.0f * s) : std::max (4.0f, 8.0f * s);
                const float icSz = std::max (8.5f, (compact ? 14.0f : 14.5f) * s);
                const float gap = compact ? std::max (2.0f, 3.0f * s) : std::max (3.0f, 5.0f * s);
                float tx = b.getX() + padX;
                const auto icCol = (activeHighlight ? colour::accent : colour::textDim).withAlpha (alpha);
                if (hasTablerIcon)
                {
                    const auto icBox = juce::Rectangle<float> (tx, b.getCentreY() - icSz * 0.5f, icSz, icSz);
                    tabler::draw (g, icon, icBox, icCol, std::max (1.15f, 1.6f * s));
                    tx += icSz + gap;
                }
                else if (customGlyph == 1)
                {
                    const auto icBox = juce::Rectangle<float> (tx, b.getCentreY() - icSz * 0.5f, icSz, icSz);
                    drawSaveFloppyIcon (g, icBox, icCol, std::max (1.1f, 1.4f * s));
                    tx += icSz + gap;
                }
                else if (customGlyph == 2)
                {
                    const auto icBox = juce::Rectangle<float> (tx, b.getCentreY() - icSz * 0.5f, icSz, icSz);
                    drawInfoCircleIcon (g, icBox, icCol, std::max (1.1f, 1.4f * s));
                    tx += icSz + gap;
                }

                float rightPad = showDownChevron ? (std::max (11.0f, 18.0f * s)) : (compact ? 1.0f : std::max (3.0f, 5.0f * s));
                const float fSize = std::max (8.5f, (compact ? 15.5f : 12.6f) * s);
                g.setFont (font (fSize, Weight::semibold));
                g.setColour ((enabled ? colour::text : colour::textDim).withAlpha (enabled ? 1.0f : 0.55f));
                const auto textRect = juce::Rectangle<float> (tx, b.getY(), std::max (4.0f, b.getRight() - tx - rightPad), b.getHeight());
                g.drawText (text, textRect.toNearestInt(), (hasTablerIcon || customGlyph != 0) ? juce::Justification::centredLeft : juce::Justification::centred, true);

                if (showDownChevron)
                {
                    const float chSz = std::max (8.0f, 13.0f * s);
                    const auto chBox = juce::Rectangle<float> (b.getRight() - chSz - std::max (2.0f, 4.0f * s),
                                                               b.getCentreY() - chSz * 0.5f, chSz, chSz);
                    drawChevronDown (g, chBox, colour::textDim.withAlpha (alpha), std::max (1.1f, 1.5f * s));
                }
            }

            if (hasKeyboardFocus (true))
                drawFocusOutline (g, b, (style == Style::footerPill || style == Style::footerFlat ? 5.0f : 8.0f) * s, s);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (isEnabled() && ! e.mods.isPopupMenu() && getLocalBounds().contains (e.getPosition()) && onClick)
                onClick();
        }
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (isEnabled() && (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey) && onClick)
            {
                onClick();
                return true;
            }
            return false;
        }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        Style style = Style::iconOnly;
        juce::String text;
        std::function<void()> onClick;
        bool hasTablerIcon = false;
        tabler::Icon icon = tabler::Icon::restore;
        int customGlyph = 0;
        bool drawFrame = true;
        bool showDownChevron = false;
        bool activeHighlight = false;
        bool copyAToB = true;
        bool hovering = false;
        bool compactMode = false;
        float ui = 1.0f;
    };

    struct MrMachinistView::PresetPickerButton final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit PresetPickerButton (std::function<void()> cb) : onClick (std::move (cb))
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Presets");
        }

        void setLabel (const juce::String& t)
        {
            if (label != t)
            {
                label = t;
                setTitle ("Preset: " + t);
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float s = ui;
            if (hovering)
            {
                g.setColour (colour::raised.withAlpha (0.50f));
                g.fillRoundedRectangle (b.reduced (1.0f), 6.0f * s);
            }

            const float pad = std::max (4.0f, 8.0f * s);
            const float icSz = std::max (9.0f, 14.5f * s);
            const auto searchBox = juce::Rectangle<float> (b.getX() + pad, b.getCentreY() - icSz * 0.5f, icSz, icSz);
            tabler::draw (g, tabler::Icon::search, searchBox, colour::textDim, std::max (1.2f, 1.6f * s));

            const float chSz = std::max (8.0f, 13.0f * s);
            const auto chBox = juce::Rectangle<float> (b.getRight() - chSz - pad, b.getCentreY() - chSz * 0.5f, chSz, chSz);
            drawChevronDown (g, chBox, colour::textDim, std::max (1.1f, 1.5f * s));

            const float tx = searchBox.getRight() + std::max (4.0f, 7.0f * s);
            const float tw = std::max (10.0f, chBox.getX() - tx - std::max (2.0f, 4.0f * s));
            g.setColour (colour::text);
            g.setFont (font (std::max (8.5f, (compactMode ? 17.0f : 13.5f) * s), Weight::semibold));
            g.drawText (label, juce::Rectangle<float> (tx, b.getY(), tw, b.getHeight()).toNearestInt(),
                        juce::Justification::centredLeft, true);

            if (hasKeyboardFocus (true))
                drawFocusOutline (g, b, 6.0f * s, s);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (! e.mods.isPopupMenu() && getLocalBounds().contains (e.getPosition()) && onClick)
                onClick();
        }
        bool keyPressed (const juce::KeyPress& k) override
        {
            if ((k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey) && onClick)
            {
                onClick();
                return true;
            }
            return false;
        }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        std::function<void()> onClick;
        juce::String label { "Init / Clean" };
        bool hovering = false;
        bool compactMode = false;
        float ui = 1.0f;
    };

    struct MrMachinistView::BankToggle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit BankToggle (std::function<void (int)> cb) : onSelect (std::move (cb))
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("A / B comparison bank");
            setTooltip ("Compare two independent sound settings (A and B). Bypass stays with the insert.");
        }

        void setBank (int b)
        {
            if (bank != b)
            {
                bank = b;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float s = ui;
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (b.reduced (0.5f), 8.0f * s);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (b.reduced (0.5f), 8.0f * s, std::max (0.9f, 1.0f * s));

            const float pad = std::max (2.0f, 3.0f * s);
            const float halfW = (b.getWidth() - pad * 2.0f) * 0.5f;
            const auto pill = juce::Rectangle<float> (b.getX() + pad + static_cast<float> (bank) * halfW,
                                                      b.getY() + pad, halfW, b.getHeight() - pad * 2.0f);
            g.setColour (colour::accent);
            g.fillRoundedRectangle (pill, 6.0f * s);

            g.setFont (font (std::max (9.0f, (compactMode ? 18.0f : 14.0f) * s), Weight::semibold));
            for (int i = 0; i < 2; ++i)
            {
                const auto cell = juce::Rectangle<float> (b.getX() + pad + static_cast<float> (i) * halfW,
                                                          b.getY(), halfW, b.getHeight());
                g.setColour (i == bank ? colour::onAccent : colour::textDim);
                g.drawText (i == 0 ? "A" : "B", cell.toNearestInt(), juce::Justification::centred, false);
            }

            if (hasKeyboardFocus (true))
                drawFocusOutline (g, b, 8.0f * s, s);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() || ! getLocalBounds().contains (e.getPosition()))
                return;
            const int chosen = e.position.x < static_cast<float> (getWidth()) * 0.5f ? 0 : 1;
            if (onSelect)
                onSelect (chosen);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey && onSelect) { onSelect (0); return true; }
            if (k == juce::KeyPress::rightKey && onSelect) { onSelect (1); return true; }
            if ((k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey) && onSelect)
            {
                onSelect (1 - bank);
                return true;
            }
            return false;
        }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        std::function<void (int)> onSelect;
        int bank = 0;
        bool compactMode = false;
        float ui = 1.0f;
    };

    struct MrMachinistView::ActiveSwitch final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ActiveSwitch (std::function<void()> cb) : onToggle (std::move (cb))
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("I/O processing active");
            setTooltip ("Host insert bypass (I/O). Click or press Space to toggle Active / Bypassed.");
        }

        void setActive (bool a)
        {
            if (active != a)
            {
                active = a;
                setTitle (active ? "Active (I/O engaged)" : "Bypassed (I/O dry)");
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float s = ui;

            const float pillW = 48.0f * s;
            const float pillH = 24.0f * s;
            const auto pill = juce::Rectangle<float> (b.getRight() - pillW - 1.0f * s,
                                                      b.getCentreY() - pillH * 0.5f, pillW, pillH);

            const juce::String txt = active ? "Active" : (compactMode ? "Bypass" : "Bypassed");
            g.setColour (colour::text);
            g.setFont (font (std::max (8.5f, (compactMode ? 17.0f : 13.0f) * s), Weight::semibold));
            g.drawText (txt, juce::Rectangle<float> (b.getX(), b.getY(), std::max (8.0f, pill.getX() - b.getX() - 7.0f * s), b.getHeight()).toNearestInt(),
                        juce::Justification::centredRight, false);

            g.setColour (active ? colour::accent : colour::raised);
            g.fillRoundedRectangle (pill, pillH * 0.5f);
            g.setColour (active ? colour::accent : colour::lineStrong);
            g.drawRoundedRectangle (pill, pillH * 0.5f, std::max (0.9f, 1.0f * s));

            const float knobR = 8.2f * s;
            const float knobCx = active ? (pill.getRight() - 12.0f * s) : (pill.getX() + 12.0f * s);
            g.setColour (active ? colour::onAccent : colour::textDim);
            g.fillEllipse (knobCx - knobR, pill.getCentreY() - knobR, knobR * 2.0f, knobR * 2.0f);

            if (hasKeyboardFocus (true))
                drawFocusOutline (g, b, 8.0f * s, s);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (! e.mods.isPopupMenu() && getLocalBounds().contains (e.getPosition()) && onToggle)
                onToggle();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if ((k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey) && onToggle)
            {
                onToggle();
                return true;
            }
            return false;
        }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        std::function<void()> onToggle;
        bool active = true;
        bool compactMode = false;
        float ui = 1.0f;
    };

    struct MrMachinistView::SpeedSwitch final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit SpeedSwitch (std::function<void (int)> cb) : onSelect (std::move (cb))
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Tape speed (7.5 IPS / 15 IPS)");
            setTooltip ("Tape speed: 7.5 IPS for warmer low bump and earlier top roll-off; 15 IPS for wider studio bandwidth.");
        }

        void setIpsIndex (int idx)
        {
            if (ipsIdx != idx)
            {
                ipsIdx = idx;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float s = ui;
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (b.reduced (0.5f), 7.0f * s);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (b.reduced (0.5f), 7.0f * s, std::max (0.9f, 1.0f * s));

            const float pad = std::max (2.0f, 3.0f * s);
            const float halfW = (b.getWidth() - pad * 2.0f) * 0.5f;
            const auto pill = juce::Rectangle<float> (b.getX() + pad + static_cast<float> (ipsIdx) * halfW,
                                                      b.getY() + pad, halfW, b.getHeight() - pad * 2.0f);
            g.setColour (colour::accent);
            g.fillRoundedRectangle (pill, 5.0f * s);

            g.setFont (font (std::max (8.5f, (compactMode ? 17.0f : 14.0f) * s), Weight::semibold));
            for (int i = 0; i < 2; ++i)
            {
                const auto cell = juce::Rectangle<float> (b.getX() + pad + static_cast<float> (i) * halfW,
                                                          b.getY(), halfW, b.getHeight());
                g.setColour (i == ipsIdx ? colour::onAccent : colour::textDim);
                g.drawText (i == 0 ? "7.5 IPS" : "15 IPS", cell.toNearestInt(), juce::Justification::centred, false);
            }

            if (hasKeyboardFocus (true))
                drawFocusOutline (g, b, 7.0f * s, s);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() || ! getLocalBounds().contains (e.getPosition()))
                return;
            const int chosen = e.position.x < static_cast<float> (getWidth()) * 0.5f ? 0 : 1;
            if (onSelect)
                onSelect (chosen);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey && onSelect) { onSelect (0); return true; }
            if (k == juce::KeyPress::rightKey && onSelect) { onSelect (1); return true; }
            if ((k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey) && onSelect)
            {
                onSelect (1 - ipsIdx);
                return true;
            }
            return false;
        }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        std::function<void (int)> onSelect;
        int ipsIdx = 1;
        bool compactMode = false;
        float ui = 1.0f;
    };

    struct MrMachinistView::OverloadButton final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit OverloadButton (std::function<void()> cb) : onClear (std::move (cb))
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Output overload indicator");
            setTooltip ("Latches when the final output reaches 0 dBFS. Click or press Space to clear.");
        }

        void setLatched (bool l)
        {
            if (latched != l)
            {
                latched = l;
                setTitle (latched ? "OVERLOAD latched - click to clear" : "Overload clear");
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float s = ui;
            const juce::Colour bg = latched ? colour::danger.darker (0.42f) : colour::raised;
            const juce::Colour border = latched ? colour::danger : colour::lineStrong;
            const juce::Colour lightFg = currentLook().dark ? colour::text : colour::panel;
            const juce::Colour fg = latched ? readableOn (lightFg, bg, 4.5f) : colour::text;
            const juce::Colour sub = latched ? fg : colour::textDim;

            g.setColour (bg);
            g.fillRoundedRectangle (b.reduced (0.5f), 6.0f * s);
            g.setColour (border);
            g.drawRoundedRectangle (b.reduced (0.5f), 6.0f * s, std::max (0.9f, 1.0f * s));

            const float dotR = std::max (2.2f, 4.0f * s);
            const float dotCx = b.getX() + 15.0f * s;
            g.setColour (latched ? fg : colour::textDim);
            g.fillEllipse (dotCx - dotR, b.getCentreY() - dotR, dotR * 2.0f, dotR * 2.0f);

            const float leftX = b.getX() + 28.0f * s;
            const float rightPad = 11.0f * s;
            g.setColour (fg);
            g.setFont (font (std::max (8.0f, (compactMode ? 15.0f : 11.5f) * s), Weight::semibold));
            g.drawText ("OVERLOAD", juce::Rectangle<float> (leftX, b.getY(), b.getWidth() * 0.48f, b.getHeight()).toNearestInt(),
                        juce::Justification::centredLeft, false);

            g.setColour (sub);
            g.setFont (font (std::max (8.0f, (compactMode ? 15.0f : 12.0f) * s), Weight::semibold));
            g.drawText (latched ? "Click to clear" : "Clear",
                        juce::Rectangle<float> (b.getCentreX(), b.getY(), b.getWidth() * 0.5f - rightPad, b.getHeight()).toNearestInt(),
                        juce::Justification::centredRight, false);

            if (hasKeyboardFocus (true))
                drawFocusOutline (g, b, 6.0f * s, s);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (! e.mods.isPopupMenu() && getLocalBounds().contains (e.getPosition()) && onClear)
                onClear();
        }
        bool keyPressed (const juce::KeyPress& k) override
        {
            if ((k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey) && onClear)
            {
                onClear();
                return true;
            }
            return false;
        }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        std::function<void()> onClear;
        bool latched = false;
        bool compactMode = false;
        float ui = 1.0f;
    };

    // =========================================================================================
    // Twin-Reel Transport Deck (read-only visual panel with cached static chassis)
    // =========================================================================================
    struct MrMachinistView::ReelDeck final : public juce::Component
    {
        ReelDeck()
        {
            setInterceptsMouseClicks (false, false);
            setTitle ("Twin-reel tape transport display");
        }

        void setState (bool ips15Now, double rollDegNow, bool compactNow)
        {
            const bool staticChanged = (ips15 != ips15Now) || (compactMode != compactNow);
            const bool angleChanged = std::fabs (rollDeg - rollDegNow) > 0.05;
            ips15 = ips15Now;
            rollDeg = rollDegNow;
            compactMode = compactNow;
            if (staticChanged)
                cacheValid = false;
            if (staticChanged || angleChanged)
                repaint();
        }

        void invalidateCache() { cacheValid = false; repaint(); }

        void rebuildStaticCache()
        {
            const int w = getWidth();
            const int h = getHeight();
            if (w <= 0 || h <= 0)
                return;

            staticCache = juce::Image (juce::Image::ARGB, w, h, true);
            juce::Graphics g (staticCache);
            const float s = ui;

            // Outer card (12, 65, 294, 162) in local coords (0, 0, w, h)
            const auto outer = juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (w), static_cast<float> (h));
            g.setColour (colour::panel);
            g.fillRoundedRectangle (outer.reduced (0.5f), 10.0f * s);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (outer.reduced (0.5f), 10.0f * s, std::max (0.9f, 1.0f * s));

            // Map original deck coordinate system (22..464 x 99..348 -> 442x249) cleanly into local bounds.
            const float sx = static_cast<float> (w) / 442.0f;
            const float sy = static_cast<float> (h) / 249.0f;
            const float avgS = 0.5f * (sx + sy);
            auto dx = [&] (float x) { return (x - 22.0f) * sx; };
            auto dy = [&] (float y) { return (y - 99.0f) * sy; };

            const juce::Colour deckPlate = colour::canvas.interpolatedWith (colour::panel, 0.34f);
            const juce::Colour deckBorder = colour::panel.interpolatedWith (colour::text, 0.15f);
            const auto inner = juce::Rectangle<float> (dx (34.0f), dy (111.0f), 418.0f * sx, 225.0f * sy);
            g.setColour (deckPlate);
            g.fillRoundedRectangle (inner, 9.0f * avgS);
            g.setColour (deckBorder);
            g.drawRoundedRectangle (inner, 9.0f * avgS, std::max (0.8f, 1.0f * avgS));

            // 4 corner slotted screws
            const juce::Colour screwBg = colour::panel.interpolatedWith (colour::text, 0.16f);
            for (float X : { 48.0f, 438.0f })
                for (float Y : { 125.0f, 322.0f })
                {
                    const float cx = dx (X), cy = dy (Y), sr = 4.1f * avgS;
                    g.setColour (screwBg);
                    g.fillEllipse (cx - sr, cy - sr, sr * 2.0f, sr * 2.0f);
                    g.setColour (colour::hairline);
                    g.drawEllipse (cx - sr, cy - sr, sr * 2.0f, sr * 2.0f, std::max (0.7f, 0.9f * avgS));
                    g.setColour (colour::panel);
                    g.drawLine (cx - 1.8f * avgS, cy + 1.8f * avgS, cx + 1.8f * avgS, cy - 1.8f * avgS, std::max (0.8f, 1.4f * avgS));
                }

            // Tape oxide ribbon path
            const juce::Colour oxide = colour::warning.interpolatedWith (colour::canvas, currentLook().dark ? 0.44f : 0.42f).darker (0.14f);
            juce::Path ribbon;
            ribbon.startNewSubPath (dx (74.0f), dy (206.0f));
            ribbon.lineTo (dx (77.0f), dy (289.0f));
            ribbon.quadraticTo (dx (78.0f), dy (302.0f), dx (93.0f), dy (305.0f));
            ribbon.lineTo (dx (205.0f), dy (319.0f));
            ribbon.lineTo (dx (281.0f), dy (319.0f));
            ribbon.lineTo (dx (393.0f), dy (305.0f));
            ribbon.quadraticTo (dx (408.0f), dy (302.0f), dx (409.0f), dy (289.0f));
            ribbon.lineTo (dx (398.0f), dy (206.0f));
            g.setColour (oxide);
            g.strokePath (ribbon, juce::PathStrokeType (std::max (1.4f, 3.0f * avgS), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // Metallic guide posts (dark anodized metal in both dark and light Looks)
            const juce::Colour darkBase = currentLook().dark ? colour::canvas : colour::text;
            const juce::Colour lightBase = currentLook().dark ? colour::text : colour::panel;
            const juce::Colour gun = darkBase.darker (0.35f);
            const juce::Colour steelTop = darkBase.interpolatedWith (lightBase, 0.52f);
            const juce::Colour steelBot = darkBase.interpolatedWith (lightBase, 0.22f);
            const juce::Colour silver = darkBase.interpolatedWith (lightBase, 0.72f);

            auto drawPost = [&] (float X, float Y, float r)
            {
                const float cx = dx (X), cy = dy (Y), pr = r * avgS;
                g.setColour (colour::canvas.withAlpha (0.45f));
                g.fillEllipse (cx - pr - avgS, cy + 2.0f * avgS - pr - avgS, (pr + avgS) * 2.0f, (pr + avgS) * 2.0f);
                juce::ColourGradient grad (steelTop, cx - pr, cy - pr, steelBot, cx + pr, cy + pr, false);
                g.setGradientFill (grad);
                g.fillEllipse (cx - pr, cy - pr, pr * 2.0f, pr * 2.0f);
                g.setColour (gun);
                g.drawEllipse (cx - pr, cy - pr, pr * 2.0f, pr * 2.0f, std::max (0.8f, 1.2f * avgS));
                g.setColour (silver);
                g.fillEllipse (cx - pr * 0.63f, cy - pr * 0.63f, pr * 1.26f, pr * 1.26f);
                g.setColour (gun);
                g.fillEllipse (cx - pr * 0.27f, cy - pr * 0.27f, pr * 0.54f, pr * 0.54f);
            };
            drawPost (91.0f, 291.0f, 13.0f);
            drawPost (395.0f, 291.0f, 13.0f);
            drawPost (159.0f, 302.0f, 8.0f);
            drawPost (327.0f, 302.0f, 8.0f);

            // Center IPS plate
            const auto plateOuter = juce::Rectangle<float> (dx (186.0f), dy (286.0f), 114.0f * sx, 33.0f * sy);
            juce::ColourGradient plateGrad (steelTop, plateOuter.getX(), plateOuter.getY(),
                                            steelBot, plateOuter.getX(), plateOuter.getBottom(), false);
            g.setGradientFill (plateGrad);
            g.fillRoundedRectangle (plateOuter, 6.0f * avgS);
            g.setColour (gun);
            g.drawRoundedRectangle (plateOuter, 6.0f * avgS, std::max (0.9f, 1.5f * avgS));

            const auto plateInner = juce::Rectangle<float> (dx (191.0f), dy (291.0f), 104.0f * sx, 23.0f * sy);
            const juce::Colour plateDark = currentLook().dark ? colour::canvas.brighter (0.04f) : colour::text.darker (0.2f);
            g.setColour (plateDark);
            g.fillRoundedRectangle (plateInner, 4.0f * avgS);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (plateInner, 4.0f * avgS, std::max (0.7f, 0.9f * avgS));

            for (float rxPos : { 199.0f, 287.0f })
            {
                const float rDot = 2.4f * avgS;
                g.setColour (silver);
                g.fillEllipse (dx (rxPos) - rDot, dy (302.0f) - rDot, rDot * 2.0f, rDot * 2.0f);
            }
            const juce::Colour plateText = readableOn (colour::text, plateDark, 4.5f);
            g.setColour (plateText);
            g.setFont (monoFont (std::max (8.0f, (compactMode ? 21.0f : 15.5f) * avgS)));
            g.drawText (ips15 ? "15 IPS" : "7.5 IPS", plateInner.toNearestInt(), juce::Justification::centred, false);

            // Static tape reel bases (shadow, dark outer rim, oxide tape pack & concentric windings)
            auto drawReelBase = [&] (float X, float packR)
            {
                const float cx = dx (X), cy = dy (206.0f);
                const float r88 = 88.0f * avgS, r85 = 85.0f * avgS, r82 = 82.0f * avgS, rp = packR * avgS;
                g.setColour (colour::canvas.withAlpha (0.36f));
                g.fillEllipse (cx - r88, cy + 4.0f * avgS - r88, r88 * 2.0f, r88 * 2.0f);

                g.setColour (gun);
                g.fillEllipse (cx - r85, cy - r85, r85 * 2.0f, r85 * 2.0f);
                g.setColour (steelTop);
                g.drawEllipse (cx - r82, cy - r82, r82 * 2.0f, r82 * 2.0f, std::max (1.0f, 2.0f * avgS));

                const juce::Colour tapeInner = oxide.darker (0.28f);
                const juce::Colour tapeOuter = oxide.brighter (0.14f);
                juce::ColourGradient tapeGrad (tapeOuter, cx, cy, tapeInner, cx + rp, cy + rp, true);
                g.setGradientFill (tapeGrad);
                g.fillEllipse (cx - rp, cy - rp, rp * 2.0f, rp * 2.0f);
                g.setColour (oxide.brighter (0.22f));
                g.drawEllipse (cx - rp, cy - rp, rp * 2.0f, rp * 2.0f, std::max (0.8f, 1.3f * avgS));

                g.setColour (oxide.brighter (0.35f).withAlpha (0.45f));
                for (float rr = 27.0f; rr < packR; rr += 3.5f)
                {
                    const float sr = rr * avgS;
                    g.drawEllipse (cx - sr, cy - sr, sr * 2.0f, sr * 2.0f, std::max (0.45f, 0.55f * avgS));
                }
            };
            drawReelBase (146.0f, 72.0f);
            drawReelBase (340.0f, 58.0f);

            // Pre-render one metallic slotted flange at 0 deg so runtime paint() is a single fast image blit!
            const int flangeDim = std::max (16, juce::roundToInt (176.0f * avgS));
            flangeCache = juce::Image (juce::Image::ARGB, flangeDim, flangeDim, true);
            {
                juce::Graphics fg (flangeCache);
                const float fcx = static_cast<float> (flangeDim) * 0.5f;
                const float fcy = static_cast<float> (flangeDim) * 0.5f;
                drawFlangeInto (fg, fcx, fcy, avgS);
            }

            cachedLookId = currentLook().id;
            cachedDark = currentLook().dark;
            cacheValid = true;
        }

        void drawFlangeInto (juce::Graphics& g, float cx, float cy, float avgS) const
        {
            const juce::Colour darkBase = currentLook().dark ? colour::canvas : colour::text;
            const juce::Colour lightBase = currentLook().dark ? colour::text : colour::panel;
            const juce::Colour gun = darkBase.darker (0.35f);
            const juce::Colour rimMid = darkBase.interpolatedWith (lightBase, 0.28f);
            const juce::Colour rimHi = darkBase.interpolatedWith (lightBase, 0.62f);
            const juce::Colour rimLo = darkBase.interpolatedWith (lightBase, 0.16f);
            const juce::Colour slotDark = darkBase.darker (0.45f);

            // Outer metallic flange rings
            g.setColour (rimMid);
            g.drawEllipse (cx - 80.0f * avgS, cy - 80.0f * avgS, 160.0f * avgS, 160.0f * avgS, std::max (3.0f, 8.0f * avgS));
            g.setColour (rimHi);
            g.drawEllipse (cx - 83.0f * avgS, cy - 83.0f * avgS, 166.0f * avgS, 166.0f * avgS, std::max (0.9f, 1.6f * avgS));
            g.setColour (rimLo);
            g.drawEllipse (cx - 76.0f * avgS, cy - 76.0f * avgS, 152.0f * avgS, 152.0f * avgS, std::max (0.7f, 1.2f * avgS));

            // 6 sculpted spokes with cutouts; spoke 0 gets the active theme accent marker!
            for (int j = 0; j < 6; ++j)
            {
                juce::Graphics::ScopedSaveState spokeSave (g);
                g.addTransform (juce::AffineTransform::rotation (static_cast<float> (j * 60) * degToRad, cx, cy));

                juce::Path spoke;
                spoke.startNewSubPath (cx - 18.0f * avgS, cy - 17.0f * avgS);
                spoke.quadraticTo (cx - 6.0f * avgS, cy - 44.0f * avgS, cx - 17.0f * avgS, cy - 77.0f * avgS);
                spoke.lineTo (cx + 17.0f * avgS, cy - 77.0f * avgS);
                spoke.quadraticTo (cx + 6.0f * avgS, cy - 44.0f * avgS, cx + 18.0f * avgS, cy - 17.0f * avgS);
                spoke.closeSubPath();

                juce::ColourGradient spokeGrad (rimHi.interpolatedWith (rimMid, 0.35f), cx - 18.0f * avgS, cy - 77.0f * avgS,
                                                rimLo, cx + 18.0f * avgS, cy - 17.0f * avgS, false);
                g.setGradientFill (spokeGrad);
                g.fillPath (spoke);
                g.setColour (gun);
                g.strokePath (spoke, juce::PathStrokeType (std::max (0.7f, 1.15f * avgS)));

                const auto slot = juce::Rectangle<float> (cx - 3.0f * avgS, cy - 65.0f * avgS, 6.0f * avgS, 24.0f * avgS);
                g.setColour (slotDark);
                g.fillRoundedRectangle (slot, 3.0f * avgS);
                g.setColour (rimLo);
                g.drawRoundedRectangle (slot, 3.0f * avgS, std::max (0.5f, 0.7f * avgS));

                if (j == 0)
                {
                    const auto accentBar = juce::Rectangle<float> (cx - 2.0f * avgS, cy - 64.0f * avgS, 4.0f * avgS, 22.0f * avgS);
                    g.setColour (colour::accent);
                    g.fillRoundedRectangle (accentBar, 2.0f * avgS);
                }
            }

            // Center NAB hub & 3 clamping pins
            g.setColour (gun);
            g.fillEllipse (cx - 31.0f * avgS, cy - 31.0f * avgS, 62.0f * avgS, 62.0f * avgS);
            g.setColour (rimHi);
            g.drawEllipse (cx - 31.0f * avgS, cy - 31.0f * avgS, 62.0f * avgS, 62.0f * avgS, std::max (0.8f, 1.1f * avgS));

            juce::ColourGradient hubGrad (rimHi, cx - 27.0f * avgS, cy - 27.0f * avgS,
                                          rimLo, cx + 27.0f * avgS, cy + 27.0f * avgS, false);
            g.setGradientFill (hubGrad);
            g.fillEllipse (cx - 27.0f * avgS, cy - 27.0f * avgS, 54.0f * avgS, 54.0f * avgS);

            g.setColour (slotDark);
            g.fillEllipse (cx - 22.0f * avgS, cy - 22.0f * avgS, 44.0f * avgS, 44.0f * avgS);
            g.setColour (rimMid);
            g.drawEllipse (cx - 22.0f * avgS, cy - 22.0f * avgS, 44.0f * avgS, 44.0f * avgS, std::max (1.0f, 2.0f * avgS));

            g.setColour (colour::accent);
            g.drawEllipse (cx - 17.0f * avgS, cy - 17.0f * avgS, 34.0f * avgS, 34.0f * avgS, std::max (1.2f, 2.4f * avgS));

            g.setColour (rimHi);
            for (int j = 0; j < 3; ++j)
            {
                const auto pt = polarPoint (cx, cy, 12.0f * avgS, static_cast<float> (j * 120));
                const float pr = 2.6f * avgS;
                g.fillEllipse (pt.x - pr, pt.y - pr, pr * 2.0f, pr * 2.0f);
            }

            g.setColour (rimHi);
            g.fillEllipse (cx - 7.0f * avgS, cy - 7.0f * avgS, 14.0f * avgS, 14.0f * avgS);
            g.setColour (gun);
            g.fillEllipse (cx - 3.0f * avgS, cy - 3.0f * avgS, 6.0f * avgS, 6.0f * avgS);
        }

        void paint (juce::Graphics& g) override
        {
            const int w = getWidth();
            const int h = getHeight();
            if (w <= 0 || h <= 0)
                return;
            if (! cacheValid || staticCache.getWidth() != w || staticCache.getHeight() != h
                || cachedLookId != currentLook().id || cachedDark != currentLook().dark)
                rebuildStaticCache();

            g.drawImageAt (staticCache, 0, 0);

            if (flangeCache.isValid())
            {
                const float sx = static_cast<float> (w) / 442.0f;
                const float sy = static_cast<float> (h) / 249.0f;
                const float supplyCx = (146.0f - 22.0f) * sx;
                const float takeupCx = (340.0f - 22.0f) * sx;
                const float reelCy = (206.0f - 99.0f) * sy;
                const float half = static_cast<float> (flangeCache.getWidth()) * 0.5f;

                auto blitFlange = [&] (float cx, float cy, float deg)
                {
                    const auto xf = juce::AffineTransform::translation (-half, -half)
                                        .rotated (deg * degToRad)
                                        .translated (cx, cy);
                    g.drawImageTransformed (flangeCache, xf, false);
                };
                blitFlange (supplyCx, reelCy, static_cast<float> (8.0 + rollDeg));
                blitFlange (takeupCx, reelCy, static_cast<float> (-18.0 + rollDeg * (72.0 / 58.0)));
            }
        }

        void resized() override { cacheValid = false; }

        juce::Image staticCache;
        juce::Image flangeCache;
        juce::String cachedLookId;
        bool cachedDark = true;
        bool cacheValid = false;
        bool ips15 = true;
        bool compactMode = false;
        double rollDeg = 0.0;
        float ui = 1.0f;
    };

    // =========================================================================================
    // Illuminated Analog Tape VU Meter (cached static dial face + fast needle/readout paint)
    // =========================================================================================
    struct MrMachinistView::VuMeter final : public juce::Component
    {
        VuMeter()
        {
            setInterceptsMouseClicks (false, false);
            setTitle ("Analog tape VU meter");
        }

        void setReading (float vuDbNow, bool bypassedNow, bool compactNow)
        {
            const bool staticChanged = (bypassed != bypassedNow) || (compactMode != compactNow);
            const bool needleChanged = std::fabs (vuDb - vuDbNow) > 0.02f;
            vuDb = vuDbNow;
            bypassed = bypassedNow;
            compactMode = compactNow;
            if (staticChanged)
                cacheValid = false;
            if (staticChanged || needleChanged)
                repaint();
        }

        void invalidateCache() { cacheValid = false; repaint(); }

        void rebuildStaticCache()
        {
            const int w = getWidth();
            const int h = getHeight();
            if (w <= 0 || h <= 0)
                return;

            staticCache = juce::Image (juce::Image::ARGB, w, h, true);
            juce::Graphics g (staticCache);

            // Local coords correspond to logical (316, 65, 288, 162)
            const float sx = static_cast<float> (w) / 288.0f;
            const float sy = static_cast<float> (h) / 162.0f;
            const float s = 0.5f * (sx + sy);
            const bool hc = isHighContrastLook();

            // Outer panel card
            g.setColour (colour::panel);
            g.fillRoundedRectangle (juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (w), static_cast<float> (h)).reduced (0.5f), 10.0f * s);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (w), static_cast<float> (h)).reduced (0.5f), 10.0f * s, std::max (0.9f, 1.0f * s));

            // Recessed bezel (6, 6, 276, 150)
            const auto bezel = juce::Rectangle<float> (6.0f * sx, 6.0f * sy, 276.0f * sx, 150.0f * sy);
            g.setColour (colour::canvas.darker (0.25f));
            g.fillRoundedRectangle (bezel, 7.0f * s);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (bezel, 7.0f * s, std::max (0.8f, 1.0f * s));

            // Illuminated face (10, 10, 268, 142)
            const auto face = juce::Rectangle<float> (10.0f * sx, 10.0f * sy, 268.0f * sx, 142.0f * sy);
            if (hc)
            {
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (face, 5.0f * s);
            }
            else
            {
                // Warm vintage illuminated paper derived solely from theme tokens (zero hex literals!)
                const juce::Colour lightBase = currentLook().dark ? colour::text : colour::panel;
                const juce::Colour paperCentre = lightBase.interpolatedWith (colour::warning, 0.14f);
                const juce::Colour paperMid = lightBase.interpolatedWith (colour::warning, 0.28f);
                const juce::Colour paperEdge = paperMid.interpolatedWith (colour::warning, 0.34f).darker (0.14f);
                juce::ColourGradient glow (paperCentre, face.getCentreX(), face.getY() + face.getHeight() * 0.22f,
                                           paperEdge, face.getX(), face.getBottom(), true);
                glow.addColour (0.58, paperMid);
                g.setGradientFill (glow);
                g.fillRoundedRectangle (face, 5.0f * s);
            }

            const juce::Colour ink = hc ? colour::text
                                        : (currentLook().dark ? colour::canvas : colour::text).interpolatedWith (colour::warning, 0.16f).darker (0.50f);
            const juce::Colour hot = hc ? colour::danger : colour::danger.darker (0.18f);

            const float cx = 144.0f * sx;   // 460 - 316
            const float cy = 141.0f * sy;   // 206 - 65
            const float rArc = 103.0f * s;
            const float zeroDeg = MrMachinistView::vuNeedleAngleDeg (0.0f);

            drawArcDeg (g, cx, cy, rArc, -54.0f, zeroDeg, ink, std::max (1.2f, 2.1f * s));
            drawArcDeg (g, cx, cy, rArc, zeroDeg, 54.0f, hot, std::max (2.0f, 4.0f * s));

            auto isMajor = [&] (int k)
            {
                if (compactMode)
                    return k == -20 || k == -10 || k == -5 || k == 0 || k == 3;
                return k == -20 || k == -10 || k == -7 || k == -5 || k == -3 || k == 0 || k == 3;
            };

            g.setFont (font (std::max (8.0f, (compactMode ? 16.0f : 12.1f) * s), Weight::semibold));
            for (int k = -20; k <= 3; k += (k < -10 ? 2 : 1))
            {
                const bool maj = isMajor (k);
                const float deg = MrMachinistView::vuNeedleAngleDeg (static_cast<float> (k));
                const auto col = k > 0 ? hot : ink;
                const auto p0 = polarPoint (cx, cy, (maj ? 94.0f : 98.0f) * s, deg);
                const auto p1 = polarPoint (cx, cy, 104.0f * s, deg);
                g.setColour (col);
                g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.8f, (maj ? 1.7f : 1.0f) * s));
                if (maj)
                {
                    const auto lp = polarPoint (cx, cy, 118.0f * s, deg);
                    const juce::String lbl = (k > 0 ? "+" : "") + juce::String (k);
                    const float bw = 34.0f * s;
                    const float bh = 18.0f * s;
                    g.drawText (lbl, juce::Rectangle<float> (lp.x - bw * 0.5f, lp.y - bh * 0.5f + 2.0f * s, bw, bh).toNearestInt(),
                                juce::Justification::centred, false);
                }
            }

            // Center VU legend & calibration note
            g.setColour (ink);
            g.setFont (font (std::max (10.5f, (compactMode ? 21.0f : 19.0f) * s), Weight::semibold));
            g.drawText ("VU", juce::Rectangle<float> (cx - 40.0f * s, 68.0f * sy, 80.0f * s, 24.0f * sy).toNearestInt(),
                        juce::Justification::centred, false);

            if (! compactMode)
            {
                g.setFont (font (std::max (8.5f, 11.2f * s), Weight::semibold));
                g.drawText (juce::String::fromUTF8 ("0 VU = \xe2\x88\x92" "18 dBFS"),
                            juce::Rectangle<float> (cx - 75.0f * s, 91.0f * sy, 150.0f * s, 16.0f * sy).toNearestInt(),
                            juce::Justification::centred, false);
            }

            // Bottom-left TAPE / DRY badge
            g.setFont (font (std::max (8.0f, (compactMode ? 15.0f : 11.5f) * s), Weight::semibold));
            g.drawText (bypassed ? "DRY" : "TAPE",
                        juce::Rectangle<float> (21.0f * sx, 130.0f * sy, 70.0f * sx, 18.0f * sy).toNearestInt(),
                        juce::Justification::centredLeft, false);

            cachedLookId = currentLook().id;
            cachedDark = currentLook().dark;
            cacheValid = true;
        }

        void paint (juce::Graphics& g) override
        {
            const int w = getWidth();
            const int h = getHeight();
            if (w <= 0 || h <= 0)
                return;
            if (! cacheValid || staticCache.getWidth() != w || staticCache.getHeight() != h
                || cachedLookId != currentLook().id || cachedDark != currentLook().dark)
                rebuildStaticCache();

            g.drawImageAt (staticCache, 0, 0);

            const float sx = static_cast<float> (w) / 288.0f;
            const float sy = static_cast<float> (h) / 162.0f;
            const float s = 0.5f * (sx + sy);
            const bool hc = isHighContrastLook();
            const juce::Colour ink = hc ? colour::text
                                        : (currentLook().dark ? colour::canvas : colour::text).interpolatedWith (colour::warning, 0.16f).darker (0.50f);

            const float cx = 144.0f * sx;
            const float cy = 141.0f * sy;

            // Clip needle inside the meter window face
            {
                juce::Graphics::ScopedSaveState clipState (g);
                const auto face = juce::Rectangle<float> (10.0f * sx, 10.0f * sy, 268.0f * sx, 142.0f * sy);
                g.reduceClipRegion (face.toNearestInt());

                const float shownVu = bypassed ? -20.0f : vuDb;
                const float deg = MrMachinistView::vuNeedleAngleDeg (shownVu);
                const auto tip = polarPoint (cx, cy, 108.0f * s, deg);

                // Subtle needle shadow
                if (! hc)
                {
                    g.setColour (colour::canvas.withAlpha (0.20f));
                    g.drawLine (cx + 1.6f * s, cy, tip.x + 1.6f * s, tip.y, std::max (1.4f, 2.5f * s));
                }
                g.setColour (ink);
                g.drawLine (cx, cy, tip.x, tip.y, std::max (1.1f, 1.8f * s));

                // Bottom pivot housing dome + metallic center screw
                juce::Path dome;
                dome.startNewSubPath (119.0f * sx, 151.0f * sy);
                dome.quadraticTo (122.0f * sx, 131.0f * sy, 135.0f * sx, 131.0f * sy);
                dome.lineTo (153.0f * sx, 131.0f * sy);
                dome.quadraticTo (166.0f * sx, 131.0f * sy, 169.0f * sx, 151.0f * sy);
                dome.closeSubPath();
                g.setColour (ink);
                g.fillPath (dome);

                const float rOuter = 5.6f * s;
                const float rInner = 2.5f * s;
                g.setColour (hc ? colour::lineStrong : colour::panel.interpolatedWith (colour::text, 0.45f));
                g.fillEllipse (cx - rOuter, cy - rOuter, rOuter * 2.0f, rOuter * 2.0f);
                g.setColour (colour::canvas.darker (0.3f));
                g.fillEllipse (cx - rInner, cy - rInner, rInner * 2.0f, rInner * 2.0f);
            }

            // Bottom-right signed VU numeric readout (or "Bypassed")
            g.setColour (ink);
            g.setFont (monoFont (std::max (8.0f, (compactMode ? 15.5f : 12.6f) * s)));
            const juce::String numText = MrMachinistView::formatVuReadout (vuDb, bypassed);
            g.drawText (numText,
                        juce::Rectangle<float> (168.0f * sx, 130.0f * sy, 100.0f * sx, 18.0f * sy).toNearestInt(),
                        juce::Justification::centredRight, false);
        }

        void resized() override { cacheValid = false; }

        juce::Image staticCache;
        juce::String cachedLookId;
        bool cachedDark = true;
        bool cacheValid = false;
        float vuDb = -40.0f;
        bool bypassed = false;
        bool compactMode = false;
        float ui = 1.0f;
    };

    // =========================================================================================
    // Speed & Output Status Panel (x=613..888, y=65..227)
    // =========================================================================================
    struct MrMachinistView::StatusPanel final : public juce::Component
    {
        StatusPanel (std::function<void (int)> onIps, std::function<void()> onClearOverload)
        {
            speedSwitch = std::make_unique<SpeedSwitch> (std::move (onIps));
            overloadBtn = std::make_unique<OverloadButton> (std::move (onClearOverload));
            addAndMakeVisible (*speedSwitch);
            addAndMakeVisible (*overloadBtn);
        }

        void setState (int ipsIdx, float driveAct, float peakDbNow, bool overloadNow, bool bypassedNow, bool compactNow)
        {
            const bool dirty = (std::fabs (driveActivity - driveAct) > 0.01f)
                               || (std::fabs (peakDb - peakDbNow) > 0.05f)
                               || (bypassed != bypassedNow)
                               || (compactMode != compactNow);
            driveActivity = driveAct;
            peakDb = peakDbNow;
            bypassed = bypassedNow;
            compactMode = compactNow;
            speedSwitch->compactMode = compactNow;
            speedSwitch->ui = ui;
            speedSwitch->setIpsIndex (ipsIdx);
            overloadBtn->compactMode = compactNow;
            overloadBtn->ui = ui;
            overloadBtn->setLatched (! bypassed && overloadNow);
            if (dirty)
                repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float sx = b.getWidth() / 275.0f;
            const float sy = b.getHeight() / 162.0f;
            const float s = 0.5f * (sx + sy);

            // Outer panel card
            g.setColour (colour::panel);
            g.fillRoundedRectangle (b.reduced (0.5f), 10.0f * s);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (b.reduced (0.5f), 10.0f * s, std::max (0.9f, 1.0f * s));

            // Title row: tape icon + "Tape speed"
            const float icSz = std::max (10.0f, 16.5f * s);
            const auto icBox = juce::Rectangle<float> (13.0f * sx, 11.0f * sy, icSz, icSz);
            tabler::draw (g, tabler::Icon::tape, icBox, warmCalibrationAccent(), std::max (1.2f, 1.6f * s));

            g.setColour (colour::text);
            g.setFont (font (std::max (9.0f, (compactMode ? 17.0f : 14.0f) * s), Weight::semibold));
            g.drawText ("Tape speed", juce::Rectangle<float> (36.0f * sx, 9.0f * sy, 224.0f * sx, 22.0f * sy).toNearestInt(),
                        juce::Justification::centredLeft, false);

            // Drive activity row (y=80..92 local -> 145..157 global)
            g.setColour (colour::textDim);
            g.setFont (font (std::max (8.0f, (compactMode ? 16.0f : 12.3f) * s), Weight::semibold));
            g.drawText (compactMode ? "Drive" : "Drive activity",
                        juce::Rectangle<float> (13.0f * sx, 77.0f * sy, 98.0f * sx, 18.0f * sy).toNearestInt(),
                        juce::Justification::centredLeft, false);

            const int litCount = bypassed ? 0 : juce::jlimit (0, 20, juce::roundToInt (driveActivity * 20.0f));
            const juce::Colour unlitCol = colour::panel.interpolatedWith (colour::text, 0.16f);
            const juce::Colour hotLed = warmCalibrationAccent();
            for (int j = 0; j < 20; ++j)
            {
                const float lx = (115.0f + 7.5f * static_cast<float> (j)) * sx;
                const float ly = 80.0f * sy;
                const float lw = std::max (1.5f, 5.1f * sx);
                const float lh = std::max (4.0f, 12.0f * sy);
                g.setColour (j < litCount ? (j > 15 ? hotLed : colour::accent) : unlitCol);
                g.fillRoundedRectangle (lx, ly, lw, lh, std::max (0.8f, 1.6f * s));
            }

            // Output peak row (y=101..116 local -> 166..181 global)
            g.setColour (colour::textDim);
            g.setFont (font (std::max (8.0f, (compactMode ? 16.0f : 12.3f) * s), Weight::semibold));
            g.drawText (compactMode ? "Peak" : "Output peak",
                        juce::Rectangle<float> (13.0f * sx, 100.0f * sy, 100.0f * sx, 18.0f * sy).toNearestInt(),
                        juce::Justification::centredLeft, false);

            g.setColour (colour::text);
            g.setFont (monoFont (std::max (8.0f, (compactMode ? 16.5f : 13.0f) * s)));
            g.drawText (MrMachinistView::formatPeakReadout (peakDb, bypassed),
                        juce::Rectangle<float> (118.0f * sx, 100.0f * sy, 144.0f * sx, 18.0f * sy).toNearestInt(),
                        juce::Justification::centredRight, false);
        }

        void resized() override
        {
            const float sx = static_cast<float> (getWidth()) / 275.0f;
            const float sy = static_cast<float> (getHeight()) / 162.0f;
            speedSwitch->ui = ui;
            speedSwitch->setBounds (juce::roundToInt (12.0f * sx), juce::roundToInt (34.0f * sy),
                                    std::max (20, juce::roundToInt (251.0f * sx)), std::max (14, juce::roundToInt (34.0f * sy)));
            overloadBtn->ui = ui;
            overloadBtn->setBounds (juce::roundToInt (12.0f * sx), juce::roundToInt (122.0f * sy),
                                    std::max (20, juce::roundToInt (251.0f * sx)), std::max (14, juce::roundToInt (30.0f * sy)));
        }

        std::unique_ptr<SpeedSwitch> speedSwitch;
        std::unique_ptr<OverloadButton> overloadBtn;
        float driveActivity = 0.0f;
        float peakDb = -96.0f;
        bool bypassed = false;
        bool compactMode = false;
        float ui = 1.0f;
    };

    // =========================================================================================
    // Vector Rotary Dial + Clickable Inline Value Field (y=235..352)
    // =========================================================================================
    struct MrMachinistView::DialControl final : public juce::Component, public juce::SettableTooltipClient
    {
        DialControl (int pIndex,
                     std::function<void (float)> onVal,
                     std::function<void (bool)> onGest)
            : paramIndex (pIndex), onValueChanged (std::move (onVal)), onGesture (std::move (onGest))
        {
            const auto* sp = specAt (paramIndex);
            minVal = sp != nullptr ? sp->min : 0.0f;
            maxVal = sp != nullptr ? sp->max : 1.0f;
            defVal = sp != nullptr ? sp->defaultValue : 0.0f;
            value = defVal;
            setWantsKeyboardFocus (true);
            setTitle (dialFullLabel (paramIndex));
            setTooltip (dialTooltipText (paramIndex));
        }

        void setValue (float v)
        {
            const float sv = sanitize (paramIndex, v);
            if (std::fabs (value - sv) > 1.0e-5f)
            {
                value = sv;
                repaint();
            }
        }

        [[nodiscard]] bool isDraggingNow() const noexcept { return dragging; }

        void openInlineEditor()
        {
            if (inlineEditor != nullptr)
                return;
            inlineEditor = std::make_unique<juce::TextEditor> ("valueEditor");
            inlineEditor->setMultiLine (false);
            inlineEditor->setSelectAllWhenFocused (true);
            inlineEditor->setFont (monoFont (std::max (9.0f, 12.5f * ui)));
            inlineEditor->setJustification (juce::Justification::centred);
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, colour::canvas);
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setText (MrMachinistView::formatParamDisplay (paramIndex, value), false);
            inlineEditor->setBounds (valueFieldRect().toNearestInt());

            inlineEditor->onReturnKey = [this]
            {
                if (inlineEditor == nullptr)
                    return;
                const auto text = inlineEditor->getText();
                if (const auto parsed = MrMachinistView::parseParamInput (paramIndex, text))
                {
                    if (onGesture) onGesture (true);
                    value = *parsed;
                    if (onValueChanged) onValueChanged (value);
                    if (onGesture) onGesture (false);
                }
                closeInlineEditor();
            };
            inlineEditor->onEscapeKey = [this] { closeInlineEditor(); };
            inlineEditor->onFocusLost = [this] { closeInlineEditor(); };

            addAndMakeVisible (*inlineEditor);
            inlineEditor->grabKeyboardFocus();
        }

        void closeInlineEditor()
        {
            if (inlineEditor != nullptr)
            {
                removeChildComponent (inlineEditor.get());
                inlineEditor.reset();
                repaint();
            }
        }

        [[nodiscard]] juce::Rectangle<float> valueFieldRect() const noexcept
        {
            // Local cell is 144 x 117 (covering y=235..352); value field is 110 x 22 at local y=89
            const float sx = static_cast<float> (getWidth()) / 144.0f;
            const float sy = static_cast<float> (getHeight()) / 117.0f;
            return { 17.0f * sx, 89.0f * sy, 110.0f * sx, 22.0f * sy };
        }

        void invalidateCache() { cacheValid = false; }

        void rebuildStaticCache()
        {
            const int iw = getWidth();
            const int ih = getHeight();
            if (iw <= 0 || ih <= 0)
                return;
            staticCache = juce::Image (juce::Image::ARGB, iw, ih, true);
            juce::Graphics g (staticCache);

            const float w = static_cast<float> (iw);
            const float h = static_cast<float> (ih);
            const float sx = w / 144.0f;
            const float sy = h / 117.0f;
            const float s = 0.5f * (sx + sy);
            const float cx = w * 0.5f;
            const float cy = 56.0f * sy;
            const float r = 27.0f * s;

            // Title label above dial
            g.setColour (colour::text);
            g.setFont (font (std::max (8.5f, (compactMode ? 17.0f : 13.0f) * s), Weight::semibold));
            g.drawText (compactMode ? dialCompactLabel (paramIndex) : dialFullLabel (paramIndex),
                        juce::Rectangle<float> (2.0f * sx, 4.0f * sy, w - 4.0f * sx, 19.0f * sy).toNearestInt(),
                        juce::Justification::centred, true);

            // Outer tick ring (24 ticks full, 8 ticks compact)
            const int steps = compactMode ? 8 : 24;
            for (int k = 0; k <= steps; ++k)
            {
                const float deg = -135.0f + 270.0f * static_cast<float> (k) / static_cast<float> (steps);
                const bool maj = compactMode || (k % 3 == 0);
                const auto p0 = polarPoint (cx, cy, r + 4.0f * s, deg);
                const auto p1 = polarPoint (cx, cy, r + (maj ? 7.0f : 5.4f) * s, deg);
                g.setColour (maj ? colour::textDim : colour::panel.interpolatedWith (colour::text, 0.34f));
                g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.7f, (maj ? 1.35f : 0.9f) * s));
            }

            // Track arc
            drawArcDeg (g, cx, cy, r, -135.0f, 135.0f, colour::panel.interpolatedWith (colour::text, 0.24f), std::max (1.8f, 3.5f * s));

            // Multi-layer metallic knob body
            const juce::Colour shade = colour::canvas.darker (0.28f);
            const juce::Colour dialBody = currentLook().dark
                                              ? colour::raised.interpolatedWith (colour::canvas, 0.35f)
                                              : colour::raised.interpolatedWith (colour::panel, 0.40f);
            const juce::Colour alloyHi = dialBody.interpolatedWith (colour::text, currentLook().dark ? 0.28f : 0.14f);
            const juce::Colour alloyLo = dialBody.interpolatedWith (colour::canvas, 0.42f);

            g.setColour (shade.withAlpha (0.36f));
            g.fillEllipse (cx - r * 0.96f, cy + 3.0f * s - r * 0.96f, r * 1.92f, r * 1.92f);
            g.setColour (shade);
            g.fillEllipse (cx - r * 0.91f, cy - r * 0.91f, r * 1.82f, r * 1.82f);

            juce::ColourGradient rimGrad (alloyHi, cx - r * 0.6f, cy - r * 0.8f, alloyLo, cx + r * 0.6f, cy + r * 0.8f, false);
            g.setGradientFill (rimGrad);
            g.fillEllipse (cx - r * 0.87f, cy - r * 0.87f, r * 1.74f, r * 1.74f);

            g.setColour (dialBody);
            g.fillEllipse (cx - r * 0.81f, cy - r * 0.81f, r * 1.62f, r * 1.62f);

            juce::ColourGradient faceGrad (dialBody.brighter (0.10f), cx - r * 0.4f, cy - r * 0.6f,
                                           dialBody.darker (0.14f), cx + r * 0.5f, cy + r * 0.6f, false);
            g.setGradientFill (faceGrad);
            g.fillEllipse (cx - r * 0.76f, cy - r * 0.76f, r * 1.52f, r * 1.52f);
            g.setColour (dialBody.interpolatedWith (colour::text, 0.18f));
            g.drawEllipse (cx - r * 0.74f, cy - r * 0.74f, r * 1.48f, r * 1.48f, std::max (0.6f, 0.85f * s));

            if (! compactMode)
            {
                g.setColour (dialBody.interpolatedWith (colour::text, 0.14f).withAlpha (0.32f));
                for (int j = 0; j < 6; ++j)
                {
                    const float lr = r * (0.24f + 0.07f * static_cast<float> (j));
                    g.drawEllipse (cx - lr, cy - lr, lr * 2.0f, lr * 2.0f, std::max (0.35f, 0.4f * s));
                }
            }

            cachedLookId = currentLook().id;
            cachedDark = currentLook().dark;
            cachedCompact = compactMode;
            cacheValid = true;
        }

        void paint (juce::Graphics& g) override
        {
            const int iw = getWidth();
            const int ih = getHeight();
            if (iw <= 0 || ih <= 0)
                return;
            if (! cacheValid || staticCache.getWidth() != iw || staticCache.getHeight() != ih
                || cachedLookId != currentLook().id || cachedDark != currentLook().dark || cachedCompact != compactMode)
                rebuildStaticCache();

            g.drawImageAt (staticCache, 0, 0);

            const float w = static_cast<float> (iw);
            const float h = static_cast<float> (ih);
            const float sx = w / 144.0f;
            const float sy = h / 117.0f;
            const float s = 0.5f * (sx + sy);
            const float cx = w * 0.5f;
            const float cy = 56.0f * sy;
            const float r = 27.0f * s;

            const bool isCalib = paramIndex >= mm::wowFlutterIndex;
            const juce::Colour rawRing = bypassed ? colour::textDim
                                                  : (isCalib ? warmCalibrationAccent() : colour::accent);
            const juce::Colour shade = colour::canvas.darker (0.28f);

            const auto norm = [&] (float val) noexcept
            {
                return (maxVal > minVal) ? juce::jlimit (0.0f, 1.0f, (val - minVal) / (maxVal - minVal)) : 0.0f;
            };
            const float thetaDeg = -135.0f + 270.0f * norm (value);
            const float zeroDeg = -135.0f + 270.0f * norm (juce::jlimit (minVal, maxVal, 0.0f));

            const float arcA = std::min (zeroDeg, thetaDeg);
            const float arcB = std::max (zeroDeg, thetaDeg);
            drawArcDeg (g, cx, cy, r, arcA, arcB, rawRing, std::max (2.0f, 3.8f * s));

            if (zeroDeg > -134.5f)
            {
                const auto z0 = polarPoint (cx, cy, r + 4.0f * s, zeroDeg);
                const auto z1 = polarPoint (cx, cy, r + 7.2f * s, zeroDeg);
                g.setColour (rawRing);
                g.drawLine (z0.x, z0.y, z1.x, z1.y, std::max (1.2f, 2.0f * s));
            }

            // Pointer line + accent arc head dot
            const auto pStart = polarPoint (cx, cy, r * 0.24f, thetaDeg);
            const auto pEnd = polarPoint (cx, cy, r * 0.68f, thetaDeg);
            g.setColour (shade);
            g.drawLine (pStart.x, pStart.y, pEnd.x, pEnd.y, std::max (2.0f, 4.0f * s));
            g.setColour (colour::text);
            g.drawLine (pStart.x, pStart.y, pEnd.x, pEnd.y, std::max (1.4f, 2.7f * s));

            const auto tipDot = polarPoint (cx, cy, r, thetaDeg);
            const float dotR = std::max (1.8f, 3.2f * s);
            g.setColour (rawRing);
            g.fillEllipse (tipDot.x - dotR, tipDot.y - dotR, dotR * 2.0f, dotR * 2.0f);
            g.setColour (colour::canvas);
            g.drawEllipse (tipDot.x - dotR, tipDot.y - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.6f, 1.0f * s));

            // Clickable value pill field (110 x 22 at local y=89)
            const auto vr = valueFieldRect();
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (vr, 5.0f * s);
            g.setColour (hoveringValue ? colour::accent : colour::hairline);
            g.drawRoundedRectangle (vr, 5.0f * s, std::max (0.8f, 1.0f * s));

            if (inlineEditor == nullptr)
            {
                g.setColour (readableOn (rawRing, colour::canvas, 4.5f));
                g.setFont (monoFont (std::max (8.5f, (compactMode ? 17.0f : 13.0f) * s)));
                g.drawText (MrMachinistView::formatParamDisplay (paramIndex, value), vr.toNearestInt(),
                            juce::Justification::centred, false);
            }

            if (hasKeyboardFocus (true))
                drawFocusOutline (g, getLocalBounds().toFloat().reduced (2.0f * s), 7.0f * s, s);
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const bool overVal = valueFieldRect().contains (e.position);
            if (overVal != hoveringValue)
            {
                hoveringValue = overVal;
                setMouseCursor (overVal ? juce::MouseCursor::IBeamCursor : juce::MouseCursor::UpDownResizeCursor);
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoveringValue)
            {
                hoveringValue = false;
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            grabKeyboardFocus();
            if (valueFieldRect().contains (e.position))
            {
                openInlineEditor();
                return;
            }
            dragging = true;
            gestureStarted = false;
            dragStartY = e.position.y;
            dragStartVal = value;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float deltaY = dragStartY - e.position.y;
            if (! gestureStarted && std::fabs (deltaY) < 2.0f)
                return;
            if (! gestureStarted)
            {
                gestureStarted = true;
                if (onGesture) onGesture (true);
            }
            const float denom = (e.mods.isShiftDown() ? 1440.0f : 180.0f) * std::max (0.5f, ui);
            const float next = sanitize (paramIndex, dragStartVal + (maxVal - minVal) * (deltaY / denom));
            if (std::fabs (next - value) > 1.0e-5f)
            {
                value = next;
                if (onValueChanged) onValueChanged (value);
                repaint();
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (gestureStarted && onGesture)
                onGesture (false);
            dragging = false;
            gestureStarted = false;
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (valueFieldRect().contains (e.position))
            {
                openInlineEditor();
                return;
            }
            if (std::fabs (value - defVal) > 1.0e-5f)
            {
                if (onGesture) onGesture (true);
                value = defVal;
                if (onValueChanged) onValueChanged (value);
                if (onGesture) onGesture (false);
                repaint();
            }
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::fabs (wheel.deltaY) < 1.0e-4f)
                return;
            const float dir = wheel.deltaY > 0.0f ? 1.0f : -1.0f;
            const float step = stepFor (e.mods.isShiftDown());
            const float next = sanitize (paramIndex, value + dir * step);
            if (std::fabs (next - value) > 1.0e-5f)
            {
                if (onGesture) onGesture (true);
                value = next;
                if (onValueChanged) onValueChanged (value);
                if (onGesture) onGesture (false);
                repaint();
            }
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                openInlineEditor();
                return true;
            }
            const bool fine = k.getModifiers().isShiftDown();
            const float step = stepFor (fine);
            float next = value;
            bool handled = true;
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)        next = value + step;
            else if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey) next = value - step;
            else if (k == juce::KeyPress::pageUpKey)                                next = value + step * 10.0f;
            else if (k == juce::KeyPress::pageDownKey)                              next = value - step * 10.0f;
            else if (k == juce::KeyPress::homeKey)                                  next = minVal;
            else if (k == juce::KeyPress::endKey)                                   next = maxVal;
            else                                                                     handled = false;

            if (! handled)
                return false;

            next = sanitize (paramIndex, next);
            if (std::fabs (next - value) > 1.0e-5f)
            {
                if (onGesture) onGesture (true);
                value = next;
                if (onValueChanged) onValueChanged (value);
                if (onGesture) onGesture (false);
                repaint();
            }
            return true;
        }

        void resized() override
        {
            cacheValid = false;
            if (inlineEditor != nullptr)
                inlineEditor->setBounds (valueFieldRect().toNearestInt());
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        [[nodiscard]] float stepFor (bool fine) const noexcept
        {
            if (paramIndex == mm::noiseIndex) return 1.0f;
            if (paramIndex == mm::wowFlutterIndex || paramIndex == mm::biasIndex) return fine ? 0.01f : 0.05f;
            return fine ? 0.1f : 0.5f;
        }

        juce::Image staticCache;
        juce::String cachedLookId;
        bool cachedDark = true;
        bool cachedCompact = false;
        bool cacheValid = false;

        int paramIndex = 0;
        float minVal = 0.0f, maxVal = 1.0f, defVal = 0.0f, value = 0.0f;
        std::function<void (float)> onValueChanged;
        std::function<void (bool)> onGesture;
        std::unique_ptr<juce::TextEditor> inlineEditor;
        bool dragging = false;
        bool gestureStarted = false;
        bool hoveringValue = false;
        bool bypassed = false;
        bool compactMode = false;
        float dragStartY = 0.0f;
        float dragStartVal = 0.0f;
        float ui = 1.0f;
    };

    // =========================================================================================
    // Inline Scrollable Controls - 7 Drawer
    // =========================================================================================
    struct MrMachinistView::ControlsDrawer final : public juce::Component
    {
        explicit ControlsDrawer (MrMachinistView& o) : owner (o)
        {
            setOpaque (true);
            setWantsKeyboardFocus (true);
            closeBtn = std::make_unique<ActionButton> (ActionButton::Style::footerPill, "Close", [this] { owner.setControlsDrawerOpen (false); });
            addAndMakeVisible (*closeBtn);

            listContent = std::make_unique<ListContent> (owner);
            viewport.setViewedComponent (listContent.get(), false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
        }

        ~ControlsDrawer() override { viewport.setViewedComponent (nullptr, false); }

        void syncFromOwner()
        {
            if (listContent != nullptr)
                listContent->syncFromOwner();
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::canvas.withAlpha (0.97f));
            const auto b = getLocalBounds().toFloat();
            const float s = ui;
            const auto card = b.reduced (12.0f * s, 8.0f * s);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (card, 10.0f * s);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (card, 10.0f * s, std::max (0.9f, 1.0f * s));

            g.setColour (colour::text);
            g.setFont (font (std::max (10.0f, 14.0f * s), Weight::semibold));
            const juce::String bankName = owner.activeBankIndex() == 0 ? "A" : "B";
            g.drawText ("All 7 controls - Bank " + bankName,
                        juce::Rectangle<float> (card.getX() + 14.0f * s, card.getY() + 8.0f * s,
                                                card.getWidth() - 100.0f * s, 26.0f * s).toNearestInt(),
                        juce::Justification::centredLeft, false);

            g.setColour (colour::hairline);
            g.drawHorizontalLine (juce::roundToInt (card.getY() + 38.0f * s), card.getX() + 10.0f * s, card.getRight() - 10.0f * s);
        }

        void resized() override
        {
            const float s = ui;
            const auto card = getLocalBounds().toFloat().reduced (12.0f * s, 8.0f * s);
            closeBtn->ui = s;
            closeBtn->setBounds (juce::roundToInt (card.getRight() - 78.0f * s), juce::roundToInt (card.getY() + 8.0f * s),
                                 std::max (48, juce::roundToInt (66.0f * s)), std::max (20, juce::roundToInt (24.0f * s)));
            const auto vpArea = juce::Rectangle<float> (card.getX() + 10.0f * s, card.getY() + 42.0f * s,
                                                        card.getWidth() - 20.0f * s, std::max (20.0f, card.getHeight() - 50.0f * s)).toNearestInt();
            viewport.setBounds (vpArea);
            if (listContent != nullptr)
            {
                listContent->ui = s;
                const int rowH = std::max (28, juce::roundToInt (34.0f * s));
                listContent->setSize (std::max (120, viewport.getMaximumVisibleWidth()), rowH * 7 + 8);
                listContent->resized();
            }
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

        struct ListContent final : public juce::Component
        {
            explicit ListContent (MrMachinistView& o) : owner (o)
            {
                const auto& specs = mm::specs();
                for (int i = 0; i < 7 && i < static_cast<int> (specs.size()); ++i)
                {
                    auto sld = std::make_unique<juce::Slider> (juce::Slider::LinearHorizontal, juce::Slider::NoTextBox);
                    const double step = (i == mm::noiseIndex || i == mm::ipsIndex) ? 1.0 : 0.0;
                    sld->setRange (static_cast<double> (specs[static_cast<size_t> (i)].min),
                                   static_cast<double> (specs[static_cast<size_t> (i)].max), step);
                    sld->setDoubleClickReturnValue (true, static_cast<double> (specs[static_cast<size_t> (i)].defaultValue));
                    sld->setTitle (juce::String (specs[static_cast<size_t> (i)].name));
                    sld->onDragStart = [this, i] { owner.beginGesture (i, true); };
                    sld->onValueChange = [this, i, ptr = sld.get()]
                    {
                        if (! syncing)
                        {
                            owner.setParam (i, static_cast<float> (ptr->getValue()), false);
                            repaint();
                        }
                    };
                    sld->onDragEnd = [this, i] { owner.beginGesture (i, false); };
                    addAndMakeVisible (*sld);
                    sliders[static_cast<size_t> (i)] = std::move (sld);
                }
            }

            void syncFromOwner()
            {
                syncing = true;
                for (int i = 0; i < 7; ++i)
                    if (sliders[static_cast<size_t> (i)] != nullptr)
                        sliders[static_cast<size_t> (i)]->setValue (static_cast<double> (owner.param (i)), juce::dontSendNotification);
                syncing = false;
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::panel);
                const float s = ui;
                const int rowH = std::max (28, juce::roundToInt (34.0f * s));
                const int w = getWidth();
                const int labelW = std::max (90, juce::roundToInt (145.0f * s));
                const int valW = std::max (72, juce::roundToInt (96.0f * s));
                const auto& specs = mm::specs();

                for (int i = 0; i < 7 && i < static_cast<int> (specs.size()); ++i)
                {
                    const int y = 4 + i * rowH;
                    if (i > 0)
                    {
                        g.setColour (colour::hairline.withAlpha (0.6f));
                        g.drawHorizontalLine (y, 4.0f, static_cast<float> (w - 4));
                    }
                    g.setColour (colour::text);
                    g.setFont (font (std::max (9.0f, 12.5f * s), Weight::semibold));
                    const juce::String rowLabel = (i == mm::ipsIndex) ? juce::String ("Tape speed") : juce::String (dialFullLabel (i));
                    g.drawText (rowLabel, 8, y, labelW - 10, rowH, juce::Justification::centredLeft, true);

                    g.setColour (readableOn (i < 3 ? colour::accent : warmCalibrationAccent(), colour::panel, 4.5f));
                    g.setFont (monoFont (std::max (9.0f, 12.0f * s)));
                    g.drawText (MrMachinistView::formatParamDisplay (i, owner.param (i)),
                                w - valW - 8, y, valW, rowH, juce::Justification::centredRight, false);
                }
            }

            void resized() override
            {
                const float s = ui;
                const int rowH = std::max (28, juce::roundToInt (34.0f * s));
                const int w = getWidth();
                const int labelW = std::max (90, juce::roundToInt (145.0f * s));
                const int valW = std::max (72, juce::roundToInt (96.0f * s));
                const int sliderW = std::max (40, w - labelW - valW - 20);
                for (int i = 0; i < 7; ++i)
                    if (sliders[static_cast<size_t> (i)] != nullptr)
                        sliders[static_cast<size_t> (i)]->setBounds (labelW, 4 + i * rowH + 3, sliderW, rowH - 6);
            }

            MrMachinistView& owner;
            std::array<std::unique_ptr<juce::Slider>, 7> sliders;
            bool syncing = false;
            float ui = 1.0f;
        };

        MrMachinistView& owner;
        std::unique_ptr<ActionButton> closeBtn;
        std::unique_ptr<ListContent> listContent;
        juce::Viewport viewport;
        float ui = 1.0f;
    };

    // =========================================================================================
    // Aspect-Locked Bottom-Right Resize Grip
    // =========================================================================================
    struct MrMachinistView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrMachinistView& o) : owner (o)
        {
            setTooltip ("Drag to resize (50% - 200%). Double-click resets this window to 100%. Right-click for sizes.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
            setTitle ("Resize");
            setWantsKeyboardFocus (true);
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float icSz = std::min (b.getWidth(), b.getHeight()) * 0.70f;
            const auto icBox = juce::Rectangle<float> (b.getCentreX() - icSz * 0.5f, b.getCentreY() - icSz * 0.5f, icSz, icSz);
            tabler::draw (g, tabler::Icon::resizeCorner, icBox, hovering || dragging ? colour::accent : colour::textDim,
                          std::max (1.2f, 1.7f * owner.uiScale));
            if (hasKeyboardFocus (true))
                drawFocusOutline (g, b, 4.0f * owner.uiScale, owner.uiScale);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (*this);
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrMachinistView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrMachinistView::baseHeight);
            const float next = MrMachinistView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrMachinistView::defaultScale);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.showScaleMenu (*this);
                return true;
            }
            return false;
        }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrMachinistView& owner;
        bool hovering = false, dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================================
    // Built-in Help Guide Content (preserved verbatim from ADR-0190)
    // =========================================================================================
    namespace
    {
        struct HelpPage final : public juce::Component
        {
            explicit HelpPage (const model::guides::Guide& g) : guide (g) { setOpaque (true); }

            int layoutFor (int width)
            {
                layouts.clear();
                const float w = static_cast<float> (std::max (200, width)) - 2.0f * pad;
                float y = pad;
                auto addBlock = [&] (const juce::String& text, const juce::Font& f, const juce::Colour& c, float gapAfter)
                {
                    juce::AttributedString a;
                    a.setWordWrap (juce::AttributedString::byWord);
                    a.append (text, f, c);
                    juce::TextLayout l;
                    l.createLayout (a, w);
                    const float blockH = l.getHeight();
                    layouts.push_back ({ std::move (l), y });
                    y += blockH + gapAfter;
                };
                addBlock (juce::String::fromUTF8 (guide.title.c_str()), font (17.0f, Weight::semibold), colour::text, 6.0f);
                addBlock (juce::String::fromUTF8 (guide.summary.c_str()), font (12.0f), colour::textDim, 14.0f);
                int n = 1;
                for (const auto& s : guide.steps)
                {
                    addBlock (juce::String (n++) + ". " + juce::String::fromUTF8 (s.title.c_str()), font (13.0f, Weight::semibold), colour::text, 3.0f);
                    addBlock (juce::String::fromUTF8 (s.body.c_str()), font (12.0f), colour::textDim, s.hint.empty() ? 14.0f : 4.0f);
                    if (! s.hint.empty())
                        addBlock (juce::String::fromUTF8 (s.hint.c_str()), font (11.0f), colour::textDim, 14.0f);
                }
                return juce::roundToInt (y + pad);
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::panel);
                for (const auto& b : layouts)
                    b.layout.draw (g, juce::Rectangle<float> (pad, b.y, static_cast<float> (getWidth()) - 2.0f * pad, b.layout.getHeight()));
            }

            struct Block { juce::TextLayout layout; float y; };
            static constexpr float pad = 18.0f;
            const model::guides::Guide& guide;
            std::vector<Block> layouts;
        };

        struct HelpContent final : public juce::Component
        {
            explicit HelpContent (const model::guides::Guide& g) : page (g)
            {
                viewport.setViewedComponent (&page, false);
                viewport.setScrollBarsShown (true, false);
                viewport.setWantsKeyboardFocus (true);
                addAndMakeVisible (viewport);
            }
            ~HelpContent() override { viewport.setViewedComponent (nullptr, false); }

            void resized() override
            {
                viewport.setBounds (getLocalBounds());
                const int w = viewport.getMaximumVisibleWidth();
                page.setSize (w, page.layoutFor (w));
            }

            void parentHierarchyChanged() override
            {
                if (isShowing())
                    viewport.grabKeyboardFocus();
            }

            HelpPage page;
            juce::Viewport viewport;
        };

        juce::Component::SafePointer<juce::DialogWindow>& helpWindow()
        {
            static juce::Component::SafePointer<juce::DialogWindow> w;
            return w;
        }
    }

    // =========================================================================================
    // Persisted Default Window Scale (preserved settings key)
    // =========================================================================================
    float MrMachinistView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const double saved = props.getDoubleValue (setup::key::mrMachinistDefaultScale, static_cast<double> (defaultScale));
        return (std::isfinite (saved) && saved > 0.0) ? clampScale (static_cast<float> (saved)) : defaultScale;
    }

    void MrMachinistView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrMachinistDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrMachinistView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrMachinistDefaultScale);
        props.saveIfNeeded();
    }

    // =========================================================================================
    // Constructor & Destructor
    // =========================================================================================
    MrMachinistView::MrMachinistView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        // Header buttons
        prevPresetBtn = std::make_unique<ActionButton> (ActionButton::Style::iconOnly, "Previous preset", [this] { stepPreset (-1); });
        prevPresetBtn->setIcon (tabler::Icon::chevronLeft);
        prevPresetBtn->drawFrame = false;
        prevPresetBtn->setTooltip ("Previous preset");

        presetBtn = std::make_unique<PresetPickerButton> ([this] { EffectPresetView::open (studio, effectId, *presetBtn); });

        nextPresetBtn = std::make_unique<ActionButton> (ActionButton::Style::iconOnly, "Next preset", [this] { stepPreset (1); });
        nextPresetBtn->setIcon (tabler::Icon::chevronRight);
        nextPresetBtn->drawFrame = false;
        nextPresetBtn->setTooltip ("Next preset");

        resetBtn = std::make_unique<ActionButton> (ActionButton::Style::iconOnly, "Reset to Init / Clean", [this] { resetToInitClean(); });
        resetBtn->setIcon (tabler::Icon::restore);
        resetBtn->setTooltip ("Reset sound parameters to Init / Clean (preserves host bypass and scale).");

        bankToggle = std::make_unique<BankToggle> ([this] (int idx) { selectBank (idx); });

        copyBankBtn = std::make_unique<ActionButton> (ActionButton::Style::copyBank, "Copy A to B", [this] { copyActiveBankToOther(); });
        copyBankBtn->setTooltip ("Copy current comparison bank to the other bank.");

        activeSwitch = std::make_unique<ActiveSwitch> ([this]
        {
            const bool nextBypass = ! bypassed;
            edit ([nextBypass] (model::Effect& fx) { fx.bypassed = nextBypass; }, true);
        });

        for (juce::Component* c : std::initializer_list<juce::Component*> {
                 prevPresetBtn.get(), presetBtn.get(), nextPresetBtn.get(), resetBtn.get(),
                 bankToggle.get(), copyBankBtn.get(), activeSwitch.get() })
            addAndMakeVisible (*c);

        // Upper deck panels
        reelDeck = std::make_unique<ReelDeck>();
        vuMeter = std::make_unique<VuMeter>();
        statusPanel = std::make_unique<StatusPanel> (
            [this] (int ipsChoice) { setChoice (mm::ipsIndex, static_cast<float> (ipsChoice)); },
            [this] { clearOverload(); });
        addAndMakeVisible (*reelDeck);
        addAndMakeVisible (*vuMeter);
        addAndMakeVisible (*statusPanel);

        // Lower 6 rotary dials
        for (size_t i = 0; i < kDialParamIndices.size(); ++i)
        {
            const int pIdx = kDialParamIndices[i];
            dials[i] = std::make_unique<DialControl> (
                pIdx,
                [this, pIdx] (float v) { setParam (pIdx, v, false); },
                [this, pIdx] (bool begin) { beginGesture (pIdx, begin); });
            addAndMakeVisible (*dials[i]);
        }

        // Footer buttons
        controlsBtn = std::make_unique<ActionButton> (
            ActionButton::Style::footerPill,
            juce::String::fromUTF8 ("Controls \xc2\xb7 7"),
            [this] { setControlsDrawerOpen (! isControlsDrawerOpen()); });
        controlsBtn->setIcon (tabler::Icon::sliders);
        controlsBtn->setTooltip ("Show all 7 sound controls in a linear accessible list.");

        saveBtn = std::make_unique<ActionButton> (ActionButton::Style::footerFlat, "Save", [this] { promptSaveUserPreset(); });
        saveBtn->setCustomGlyph (1);
        saveBtn->setTooltip ("Save current sound settings as a user preset.");

        deleteBtn = std::make_unique<ActionButton> (ActionButton::Style::footerFlat, "Delete", [this] { promptDeleteUserPreset(); });
        deleteBtn->setTooltip ("Delete the active user preset (factory presets are read-only).");

        helpBtn = std::make_unique<ActionButton> (ActionButton::Style::footerFlat, "Help", [this] { showHelp(); });
        helpBtn->setCustomGlyph (2);
        helpBtn->setTooltip ("Open the Mr Machinist guide and walkthroughs.");

        sizeBtn = std::make_unique<ActionButton> (ActionButton::Style::footerFlat, "100%", [this] { showScaleMenu (*sizeBtn); });
        sizeBtn->setIcon (tabler::Icon::zoomIn);
        sizeBtn->showDownChevron = true;
        sizeBtn->setTooltip ("Interface scale (50% - 200%), Save as Default, or Reset Default Size.");

        resizeHandle = std::make_unique<ResizeHandle> (*this);

        for (juce::Component* c : std::initializer_list<juce::Component*> {
                 controlsBtn.get(), saveBtn.get(), deleteBtn.get(), helpBtn.get(), sizeBtn.get(), resizeHandle.get() })
            addAndMakeVisible (*c);

        controlsDrawer = std::make_unique<ControlsDrawer> (*this);
        controlsDrawer->setVisible (false);
        addChildComponent (*controlsDrawer);

        studio.addListener (this);
        refresh();
        lastTickMs = juce::Time::getMillisecondCounter();
        startTimerHz (30);
    }

    MrMachinistView::~MrMachinistView()
    {
        stopTimer();
        studio.removeListener (this);
        EffectPresetView::close (effectId);
    }

    // =========================================================================================
    // Model & Host Binding
    // =========================================================================================
    model::Effect* MrMachinistView::effect() const
    {
        return studio.project().findEffect (effectId);
    }

    int MrMachinistView::channel() const
    {
        const auto& mixer = studio.project().mixer;
        for (size_t i = 0; i < mixer.size(); ++i)
            for (const auto& fx : mixer[i].effects)
                if (fx.id == effectId)
                    return static_cast<int> (i);
        return -1;
    }

    juce::String MrMachinistView::currentChannelContextLabel() const
    {
        const int ch = channel();
        const auto& mixer = studio.project().mixer;
        if (ch <= 0 || ch >= static_cast<int> (mixer.size()))
            return "Master";
        const auto name = juce::String::fromUTF8 (mixer[static_cast<size_t> (ch)].name.c_str()).trim();
        if (name.isEmpty())
            return "Ch " + juce::String (ch);
        return "Ch " + juce::String (ch) + " / " + name;
    }

    float MrMachinistView::param (int index) const noexcept
    {
        return (index >= 0 && index < 7) ? values[static_cast<size_t> (index)] : 0.0f;
    }

    void MrMachinistView::syncActiveBankFromValues()
    {
        bankValues[static_cast<size_t> (activeBank)] = values;
        bankInitialised[static_cast<size_t> (activeBank)] = true;
        if (! bankInitialised[static_cast<size_t> (1 - activeBank)])
        {
            bankValues[static_cast<size_t> (1 - activeBank)] = values;
            bankInitialised[static_cast<size_t> (1 - activeBank)] = true;
        }
    }

    void MrMachinistView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* fx = effect())
        {
            fn (*fx);
            studio.changed();
        }
    }

    void MrMachinistView::setParam (int index, float value, bool checkpoint)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        const float v = sanitize (index, value);
        values[static_cast<size_t> (index)] = v;
        syncActiveBankFromValues();
        const std::string id (std::string_view (sp->id));
        edit ([id, v] (model::Effect& e) { e.params[id] = v; }, checkpoint);
    }

    void MrMachinistView::setChoice (int index, float value)
    {
        const float sv = sanitize (index, value);
        if (std::fabs (param (index) - sv) < 1.0e-6f)
            return;
        beginGesture (index, true);
        setParam (index, sv, false);
        beginGesture (index, false);
    }

    void MrMachinistView::beginGesture (int index, bool begin)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        if (begin)
            studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp->id, begin);
    }

    // =========================================================================================
    // Comparison Banks A/B, Reset, Controls Drawer, Overload
    // =========================================================================================
    void MrMachinistView::selectBank (int bankIndex)
    {
        const int target = bankIndex == 1 ? 1 : 0;
        if (target == activeBank || effect() == nullptr)
            return;
        syncActiveBankFromValues();
        activeBank = target;
        const auto nextVals = bankValues[static_cast<size_t> (activeBank)];
        values = nextVals;
        edit ([nextVals] (model::Effect& fx)
        {
            const auto& specs = mm::specs();
            for (size_t i = 0; i < specs.size() && i < nextVals.size(); ++i)
                fx.params[specs[i].id] = sanitize (static_cast<int> (i), nextVals[i]);
        }, true);
        syncControls();
    }

    void MrMachinistView::copyActiveBankToOther()
    {
        syncActiveBankFromValues();
        const int other = 1 - activeBank;
        bankValues[static_cast<size_t> (other)] = bankValues[static_cast<size_t> (activeBank)];
        bankInitialised[static_cast<size_t> (other)] = true;
        studio.setMessage (activeBank == 0 ? "Mr Machinist: copied Bank A to Bank B." : "Mr Machinist: copied Bank B to Bank A.");
    }

    void MrMachinistView::resetToInitClean()
    {
        if (effect() == nullptr)
            return;
        activePresetIndex = 0;
        lastLoadedPresetName = "Init / Clean";
        edit ([] (model::Effect& fx)
        {
            for (const auto& sp : mm::specs())
                fx.params[sp.id] = sp.defaultValue;
        }, true);
        studio.setMessage ("Mr Machinist: reset to Init / Clean.");
    }

    void MrMachinistView::setControlsDrawerOpen (bool open)
    {
        if (controlsDrawer == nullptr)
            return;
        controlsDrawer->setVisible (open);
        if (open)
        {
            controlsDrawer->syncFromOwner();
            controlsDrawer->toFront (true);
            resized();
        }
        if (controlsBtn != nullptr)
            controlsBtn->setSubActive (open);
    }

    bool MrMachinistView::isControlsDrawerOpen() const noexcept
    {
        return controlsDrawer != nullptr && controlsDrawer->isVisible();
    }

    void MrMachinistView::clearOverload()
    {
        if (const auto* fx = studio.player().builtInEffect (effectId))
            mm::clearOverload (const_cast<dsp::Effect&> (*fx));
        previewTel.overload = false;
        lastTel.overload = false;
        if (statusPanel != nullptr)
            statusPanel->setState (param (mm::ipsIndex) >= 0.5f ? 1 : 0, activityShown, peakShown, false, bypassed, isCompact());
    }

    void MrMachinistView::triggerClearOverload() { clearOverload(); }

    void MrMachinistView::setPreviewTelemetry (float vuDb, bool overload, float driveActivity)
    {
        setPreviewTelemetryFull (vuDb, -96.0f, overload, driveActivity, false);
    }

    void MrMachinistView::setPreviewTelemetryFull (float vuDb, float outputPeakDb, bool overload, float driveActivity, bool transportPlaying)
    {
        previewActive = true;
        previewTransportPlaying = transportPlaying;
        previewTel.vuDb = vuDb;
        previewTel.outputPeakDb = outputPeakDb;
        previewTel.overload = overload;
        previewTel.driveActivity = driveActivity;
        vuShown = vuDb;
        peakShown = outputPeakDb;
        activityShown = driveActivity;
        lastTel = previewTel;
        lastLive = true;
        if (vuMeter != nullptr)
            vuMeter->setReading (vuShown, bypassed, isCompact());
        if (statusPanel != nullptr)
            statusPanel->setState (param (mm::ipsIndex) >= 0.5f ? 1 : 0, activityShown, peakShown, overload, bypassed, isCompact());
        if (reelDeck != nullptr)
            reelDeck->setState (param (mm::ipsIndex) >= 0.5f, reelRollDeg, isCompact());
    }

    void MrMachinistView::clearPreviewTelemetry()
    {
        previewActive = false;
        previewTransportPlaying = false;
    }

    float MrMachinistView::supplyReelAngleDeg() const noexcept { return static_cast<float> (8.0 + reelRollDeg); }
    float MrMachinistView::takeupReelAngleDeg() const noexcept { return static_cast<float> (-18.0 + reelRollDeg * (72.0 / 58.0)); }
    juce::String MrMachinistView::currentPresetLabel() const { return shownPresetLabel; }

    // =========================================================================================
    // Presets (45 read-only factory + user .mseffect save & user-only delete)
    // =========================================================================================
    void MrMachinistView::reloadPresets()
    {
        presetEntries.clear();
        const auto& specs = mm::specs();
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrMachinist))
        {
            PresetEntry entry;
            entry.name = juce::String::fromUTF8 (p.name.c_str());
            entry.readOnly = true;
            const auto vals = dsp::valuesFor (dsp::EffectType::mrMachinist, p);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = sanitize (static_cast<int> (i), vals[i]);
            presetEntries.push_back (std::move (entry));
        }

        for (const auto& u : effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrMachinist))
        {
            if (u.type != dsp::EffectType::mrMachinist)
                continue;
            PresetEntry entry;
            entry.name = u.name;
            entry.readOnly = false;
            entry.file = u.file;
            const auto vals = effectPresets::valuesFor (u);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = sanitize (static_cast<int> (i), vals[i]);
            presetEntries.push_back (std::move (entry));
        }
        presetsLoaded = true;
    }

    void MrMachinistView::applyPresetByIndex (int idx)
    {
        if (idx < 0 || static_cast<size_t> (idx) >= presetEntries.size() || effect() == nullptr)
            return;
        const auto chosen = presetEntries[static_cast<size_t> (idx)];
        activePresetIndex = idx;
        lastLoadedPresetName = chosen.name;
        edit ([params = chosen.params] (model::Effect& fx)
        {
            for (const auto& sp : mm::specs())
            {
                const auto it = params.find (sp.id);
                if (it != params.end())
                    fx.params[sp.id] = it->second;
            }
        }, true);
        studio.setMessage ("Mr Machinist preset: " + chosen.name);
    }

    void MrMachinistView::stepPreset (int delta)
    {
        reloadPresets();
        if (presetEntries.empty() || effect() == nullptr)
            return;
        const int count = static_cast<int> (presetEntries.size());
        int anchorIdx = activePresetIndex;
        if (anchorIdx < 0 || anchorIdx >= count)
        {
            anchorIdx = -1;
            for (int i = 0; i < count; ++i)
                if (presetEntries[static_cast<size_t> (i)].name == lastLoadedPresetName)
                    anchorIdx = i;
        }
        const int next = anchorIdx >= 0 ? (anchorIdx + delta + count) % count : (delta > 0 ? 0 : count - 1);
        applyPresetByIndex (next);
    }

    void MrMachinistView::promptSaveUserPreset()
    {
        if (effect() == nullptr)
            return;
        auto* w = new juce::AlertWindow ("Save Mr Machinist Preset",
                                         "Saves the current 7 sound settings to your preset library. Host bypass stays with the insert.",
                                         juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", lastLoadedPresetName.isNotEmpty() ? (lastLoadedPresetName + " Custom") : juce::String ("My Tape Sound"));
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        centreWindowOnActiveMonitor (*w, this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrMachinistView> (this), w] (int result)
        {
            if (safe != nullptr && result == 1)
                safe->saveUserPresetDirect (w->getTextEditorContents ("name"));
        }), true);
    }

    bool MrMachinistView::saveUserPresetDirect (const juce::String& rawName)
    {
        const auto* e = effect();
        if (e == nullptr)
            return false;
        const juce::String name = rawName.trim();
        if (name.isEmpty() || name.length() > 64 || name.containsAnyOf ("/\\:*?\"<>|") || name.contains (".."))
        {
            studio.setMessage ("Mr Machinist: use a preset name of 1 to 64 characters without / \\ : * ? \" < > | or ..");
            return false;
        }

        const auto live = captureParams (*e);
        effectPresets::UserPreset p;
        p.type = dsp::EffectType::mrMachinist;
        p.name = name;
        for (const auto& sp : mm::specs())
        {
            const auto it = live.find (sp.id);
            p.params[sp.id] = it != live.end() ? it->second : sp.defaultValue;
        }
        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrMachinist);
        const auto saved = effectPresets::save (folder, p);
        if (saved.failed())
        {
            studio.setMessage (saved.getErrorMessage());
            return false;
        }
        lastLoadedPresetName = name;
        reloadPresets();
        studio.saveBrowserLibrary();
        refresh();
        studio.setMessage ("Mr Machinist: saved user preset " + name + ".");
        return true;
    }

    bool MrMachinistView::canDeleteCurrentPreset() const noexcept
    {
        if (activePresetIndex < 0 || static_cast<size_t> (activePresetIndex) >= presetEntries.size())
            return false;
        const auto& entry = presetEntries[static_cast<size_t> (activePresetIndex)];
        return ! entry.readOnly && entry.file.existsAsFile();
    }

    void MrMachinistView::promptDeleteUserPreset()
    {
        if (! canDeleteCurrentPreset())
            return;
        const auto name = presetEntries[static_cast<size_t> (activePresetIndex)].name;
        auto* w = new juce::AlertWindow ("Delete User Preset",
                                         "Remove user preset \"" + name + "\" from your library? Current sound settings will stay loaded.",
                                         juce::MessageBoxIconType::NoIcon);
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->addButton ("Delete", 1, juce::KeyPress (juce::KeyPress::returnKey));
        centreWindowOnActiveMonitor (*w, this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrMachinistView> (this)] (int result)
        {
            if (safe != nullptr && result == 1)
                safe->deleteCurrentUserPresetDirect();
        }), true);
    }

    bool MrMachinistView::deleteCurrentUserPresetDirect()
    {
        if (! canDeleteCurrentPreset())
            return false;
        const auto entry = presetEntries[static_cast<size_t> (activePresetIndex)];
        if (! entry.file.deleteFile())
        {
            studio.setMessage ("Mr Machinist: could not delete preset " + entry.name + ".");
            return false;
        }
        activePresetIndex = -1;
        reloadPresets();
        studio.saveBrowserLibrary();
        refresh();
        studio.setMessage ("Mr Machinist: deleted user preset " + entry.name + ".");
        return true;
    }

    void MrMachinistView::updatePresetLabel (const std::map<std::string, float>& live)
    {
        // Prefer user preset match if lastLoadedPresetName matches a user preset with identical params.
        int matched = -1;
        for (size_t i = 0; i < presetEntries.size(); ++i)
        {
            if (paramsEqual (live, presetEntries[i].params))
            {
                if (presetEntries[i].name == lastLoadedPresetName)
                {
                    matched = static_cast<int> (i);
                    break;
                }
                if (matched < 0)
                    matched = static_cast<int> (i);
            }
        }

        juce::String text;
        if (matched >= 0)
        {
            activePresetIndex = matched;
            lastLoadedPresetName = presetEntries[static_cast<size_t> (matched)].name;
            text = lastLoadedPresetName;
            presetBtn->setTooltip ("Preset: " + text + (presetEntries[static_cast<size_t> (matched)].readOnly ? " (factory)" : " (user)")
                                   + ". Click to browse and search presets.");
        }
        else
        {
            activePresetIndex = -1;
            const bool isDefault = paramsEqual (live, defaultParamMap());
            text = (isDefault && lastLoadedPresetName.isEmpty()) ? juce::String ("Init / Clean")
                   : (lastLoadedPresetName.isNotEmpty() ? (lastLoadedPresetName + " *") : juce::String ("Custom"));
            presetBtn->setTooltip ("Modified from " + lastLoadedPresetName + ". Click to browse and search presets.");
        }
        shownPresetLabel = text;
        if (presetBtn != nullptr)
            presetBtn->setLabel (text);
        if (deleteBtn != nullptr)
        {
            const bool deletable = canDeleteCurrentPreset();
            deleteBtn->setEnabled (deletable);
            deleteBtn->setTooltip (deletable
                                       ? ("Delete user preset \"" + text + "\"")
                                       : "Only saved user presets can be deleted (factory presets are protected).");
            deleteBtn->repaint();
        }
    }

    // =========================================================================================
    // Sync, Refresh, Timer & Reel / Reduced Motion Cadence
    // =========================================================================================
    void MrMachinistView::syncControls()
    {
        const bool compact = isCompact();
        const bool ips15 = param (mm::ipsIndex) >= 0.5f;

        if (bankToggle != nullptr)
        {
            bankToggle->compactMode = compact;
            bankToggle->setBank (activeBank);
        }
        if (copyBankBtn != nullptr)
        {
            copyBankBtn->compactMode = compact;
            copyBankBtn->setCopyDirection (activeBank == 0);
            copyBankBtn->setTooltip (activeBank == 0 ? "Copy Bank A to Bank B" : "Copy Bank B to Bank A");
        }
        if (activeSwitch != nullptr)
        {
            activeSwitch->compactMode = compact;
            activeSwitch->setActive (! bypassed);
        }
        if (presetBtn != nullptr)
            presetBtn->compactMode = compact;

        for (size_t i = 0; i < dials.size(); ++i)
        {
            auto& d = *dials[i];
            d.compactMode = compact;
            d.bypassed = bypassed;
            if (! d.isDraggingNow())
                d.setValue (param (d.paramIndex));
            d.repaint();
        }

        if (reelDeck != nullptr)
            reelDeck->setState (ips15, reelRollDeg, compact);
        if (vuMeter != nullptr)
            vuMeter->setReading (vuShown, bypassed, compact);
        if (statusPanel != nullptr)
            statusPanel->setState (ips15 ? 1 : 0, activityShown, peakShown, lastLive && lastTel.overload, bypassed, compact);
        if (controlsDrawer != nullptr && controlsDrawer->isVisible())
            controlsDrawer->syncFromOwner();
    }

    void MrMachinistView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
        {
            juce::MessageManager::callAsync ([id = effectId] { EffectEditor::close (id); });
            return;
        }

        const auto live = captureParams (*e);
        int i = 0;
        for (const auto& sp : mm::specs())
        {
            values[static_cast<size_t> (i)] = live.at (sp.id);
            ++i;
        }
        bypassed = e->bypassed;
        syncActiveBankFromValues();

        if (! presetsLoaded)
            reloadPresets();
        updatePresetLabel (live);
        syncControls();
    }

    void MrMachinistView::projectChanged() { refresh(); }

    void MrMachinistView::libraryChanged()
    {
        presetsLoaded = false;
        if (const auto* e = effect())
        {
            reloadPresets();
            updatePresetLabel (captureParams (*e));
        }
    }

    void MrMachinistView::stepTimerForTest (double dtMs)
    {
        advanceMetersAndReels (dtMs, false);
    }

    void MrMachinistView::advanceMetersAndReels (double dtMs, bool forceImmediate)
    {
        bool paramChanged = false;
        if (const int ch = channel(); ch >= 0)
        {
            int i = 0;
            for (const auto& sp : mm::specs())
            {
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, sp.id))
                {
                    const float sv = sanitize (i, *v);
                    if (std::fabs (sv - values[static_cast<size_t> (i)]) > 1.0e-4f)
                    {
                        values[static_cast<size_t> (i)] = sv;
                        paramChanged = true;
                    }
                }
                ++i;
            }
        }

        mm::Telemetry tel;
        bool live = false;
        if (previewActive)
        {
            tel = previewTel;
            live = true;
        }
        else if (! bypassed)
        {
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                tel = mm::readTelemetry (*fx);
                live = true;
            }
        }
        tel.vuDb = finiteOr (tel.vuDb, -60.0f, 24.0f, -40.0f);
        tel.outputPeakDb = finiteOr (tel.outputPeakDb, -120.0f, 24.0f, -96.0f);
        tel.driveActivity = finiteOr (tel.driveActivity, 0.0f, 1.0f, 0.0f);

        const bool reducedMotion = setup::reducedMotionEnabled();
        const bool ips15 = param (mm::ipsIndex) >= 0.5f;
        const bool hostRunning = previewActive ? previewTransportPlaying : studio.isPlaying();
        const bool visible = isShowing() || previewActive;

        // Twin-reel motion: strictly only when host transport is actively running, not bypassed, visible, and motion is allowed.
        bool reelsMoved = false;
        if (! bypassed && visible && ! reducedMotion && hostRunning && dtMs > 0.0)
        {
            const double degPerMs = ips15 ? 0.046 : 0.023; // exact 2:1 speed ratio between 15 IPS and 7.5 IPS
            reelRollDeg = std::fmod (reelRollDeg + dtMs * degPerMs, 10440.0);
            reelsMoved = true;
        }

        // Meter update: 30 Hz smooth damped needle normally; ~4 Hz stepped readout without sweeping in Reduced Motion.
        bool updateReadouts = forceImmediate;
        if (reducedMotion)
        {
            reducedMotionAccumMs += dtMs;
            if (reducedMotionAccumMs >= 250.0)
            {
                reducedMotionAccumMs = std::fmod (reducedMotionAccumMs, 250.0);
                updateReadouts = true;
            }
        }
        else
        {
            reducedMotionAccumMs = 0.0;
            updateReadouts = true;
        }

        const float prevVu = vuShown;
        const float prevPeak = peakShown;
        const float prevAct = activityShown;

        if (updateReadouts)
        {
            const float targetVu = (live && ! bypassed) ? tel.vuDb : -40.0f;
            const float targetPeak = (live && ! bypassed) ? tel.outputPeakDb : -96.0f;
            const float targetAct = (live && ! bypassed) ? tel.driveActivity : 0.0f;

            if (reducedMotion || forceImmediate)
            {
                vuShown = targetVu;
                peakShown = targetPeak;
                activityShown = targetAct;
            }
            else
            {
                vuShown += (targetVu - vuShown) * 0.35f;
                if (std::fabs (targetVu - vuShown) < 0.02f)
                    vuShown = targetVu;
                peakShown = targetPeak;
                activityShown += (targetAct - activityShown) * 0.30f;
                if (std::fabs (targetAct - activityShown) < 0.005f)
                    activityShown = targetAct;
            }
        }

        const bool stateChanged = (tel.overload != lastTel.overload) || (live != lastLive);
        lastTel = tel;
        lastLive = live;

        if (paramChanged)
        {
            syncControls();
            return;
        }

        const bool compact = isCompact();
        if (reelsMoved && reelDeck != nullptr)
            reelDeck->setState (ips15, reelRollDeg, compact);
        if (vuMeter != nullptr && (std::fabs (vuShown - prevVu) > 0.02f || stateChanged))
            vuMeter->setReading (vuShown, bypassed, compact);
        if (statusPanel != nullptr && (std::fabs (activityShown - prevAct) > 0.01f
                                       || std::fabs (peakShown - prevPeak) > 0.05f
                                       || stateChanged))
            statusPanel->setState (ips15 ? 1 : 0, activityShown, peakShown, live && tel.overload, bypassed, compact);
    }

    void MrMachinistView::timerCallback()
    {
        const auto now = juce::Time::getMillisecondCounter();
        const double dtMs = juce::jlimit (0.0, 120.0, static_cast<double> (now - lastTickMs));
        lastTickMs = now;
        advanceMetersAndReels (dtMs, false);
    }

    // =========================================================================================
    // Scale Menu, Help Dialog, LookAndFeel & Keyboard
    // =========================================================================================
    void MrMachinistView::invalidateStaticCaches()
    {
        if (reelDeck != nullptr) reelDeck->invalidateCache();
        if (vuMeter != nullptr) vuMeter->invalidateCache();
        for (auto& d : dials)
            if (d != nullptr) d->invalidateCache();
    }

    void MrMachinistView::lookAndFeelChanged()
    {
        invalidateStaticCaches();
        syncControls();
        repaint();
    }

    void MrMachinistView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (*this);
    }

    bool MrMachinistView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey && isControlsDrawerOpen())
        {
            setControlsDrawerOpen (false);
            return true;
        }
        return false;
    }

    void MrMachinistView::showScaleMenu (juce::Component& anchor)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Save as Default");
        menu.addItem (1002, "Reset Default Size");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                            [safe = juce::Component::SafePointer<MrMachinistView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                {
                                    MrMachinistView::saveDefaultScale (safe->currentScale());
                                    safe->studio.setMessage ("Mr Machinist: saved "
                                                             + juce::String (juce::roundToInt (safe->currentScale() * 100.0f))
                                                             + "% as the default size for new windows.");
                                }
                                else if (result == 1002)
                                {
                                    MrMachinistView::resetDefaultScale();
                                    safe->studio.setMessage ("Mr Machinist: default size for new windows reset to 100%. This window is unchanged.");
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrMachinistView::showHelp()
    {
        if (helpWindow() != nullptr)
        {
            helpWindow()->toFront (true);
            return;
        }
        const auto* guide = guides::find ("mr-machinist");
        if (guide == nullptr)
        {
            studio.setMessage ("Mr Machinist: the help guide is not available in this build.");
            return;
        }
        auto content = std::make_unique<HelpContent> (*guide);
        const auto area = activeMonitorArea (this);
        content->setSize (std::max (320, std::min (720, area.getWidth() - 80)),
                          std::max (240, std::min (640, area.getHeight() - 120)));

        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Mr Machinist - walkthroughs and troubleshooting";
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        helpWindow() = launchDialogOnActiveMonitor (o, this);
    }

    std::unique_ptr<juce::Component> MrMachinistView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-machinist");
        if (guide == nullptr)
            return nullptr;
        auto content = std::make_unique<HelpContent> (*guide);
        content->setSize (width, height);
        return content;
    }

    // =========================================================================================
    // Unified Coordinate Layout (900x390 logical client, single transform for paint/layout/hits)
    // =========================================================================================
    void MrMachinistView::resized()
    {
        const float W = static_cast<float> (getWidth());
        const float H = static_cast<float> (getHeight());
        uiScale = clampScale (std::min (W / static_cast<float> (baseWidth), H / static_cast<float> (baseHeight)));
        originX = (W - static_cast<float> (baseWidth) * uiScale) * 0.5f;
        originY = (H - static_cast<float> (baseHeight) * uiScale) * 0.5f;

        const float s = uiScale;
        const bool compact = scaleIsCompact (s);

        auto L = [&] (float x, float y, float w, float h)
        {
            return juce::Rectangle<int> (juce::roundToInt (originX + x * s),
                                         juce::roundToInt (originY + y * s),
                                         std::max (1, juce::roundToInt (w * s)),
                                         std::max (1, juce::roundToInt (h * s)));
        };

        // Header controls (y=0..55)
        prevPresetBtn->ui = s; prevPresetBtn->compactMode = compact;
        prevPresetBtn->setBounds (L (218.0f, 10.0f, 36.0f, 36.0f));

        presetBtn->ui = s; presetBtn->compactMode = compact;
        presetBtn->setBounds (L (254.0f, 10.0f, 234.0f, 36.0f));

        nextPresetBtn->ui = s; nextPresetBtn->compactMode = compact;
        nextPresetBtn->setBounds (L (488.0f, 10.0f, 36.0f, 36.0f));

        resetBtn->ui = s; resetBtn->compactMode = compact;
        resetBtn->setBounds (L (532.0f, 10.0f, 38.0f, 36.0f));

        bankToggle->ui = s; bankToggle->compactMode = compact;
        bankToggle->setBounds (L (591.0f, 10.0f, 78.0f, 36.0f));

        copyBankBtn->ui = s; copyBankBtn->compactMode = compact;
        copyBankBtn->setBounds (L (677.0f, 10.0f, 72.0f, 36.0f));

        activeSwitch->ui = s; activeSwitch->compactMode = compact;
        activeSwitch->setBounds (L (762.0f, 9.0f, 127.0f, 38.0f));

        // Top 3 panels (y=65..227)
        reelDeck->ui = s;
        reelDeck->setBounds (L (12.0f, 65.0f, 294.0f, 162.0f));

        vuMeter->ui = s;
        vuMeter->setBounds (L (316.0f, 65.0f, 288.0f, 162.0f));

        statusPanel->ui = s;
        statusPanel->setBounds (L (613.0f, 65.0f, 275.0f, 162.0f));

        // Lower 6 rotary dials (y=235..352)
        for (size_t i = 0; i < dials.size(); ++i)
        {
            dials[i]->ui = s;
            dials[i]->compactMode = compact;
            dials[i]->setBounds (L (kDialCentersX[i] - 72.0f, 235.0f, 144.0f, 117.0f));
        }

        // Footer bar (y=358..389)
        controlsBtn->ui = s; controlsBtn->compactMode = compact;
        controlsBtn->setBounds (L (12.0f, 363.0f, 131.0f, 22.0f));

        saveBtn->ui = s; saveBtn->compactMode = compact;
        saveBtn->setBounds (L (148.0f, 363.0f, 78.0f, 22.0f));

        deleteBtn->ui = s; deleteBtn->compactMode = compact;
        deleteBtn->setBounds (L (228.0f, 363.0f, 74.0f, 22.0f));

        helpBtn->ui = s; helpBtn->compactMode = compact;
        helpBtn->setBounds (L (316.0f, 363.0f, 74.0f, 22.0f));

        sizeBtn->ui = s; sizeBtn->compactMode = compact;
        sizeBtn->setLabel (juce::String (juce::roundToInt (s * 100.0f)) + "%");
        sizeBtn->setBounds (L (738.0f, 363.0f, 108.0f, 22.0f));

        resizeHandle->setBounds (L (856.0f, 360.0f, 32.0f, 26.0f));
        resizeHandle->toFront (false);

        if (controlsDrawer != nullptr)
        {
            controlsDrawer->ui = s;
            controlsDrawer->setBounds (L (0.0f, 56.0f, 900.0f, 301.0f));
        }

        syncControls();
    }

    // =========================================================================================
    // Static Chassis & Structural Painting (Header chrome, Lower cards, Footer dividers/context)
    // =========================================================================================
    void MrMachinistView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);
        const float s = uiScale;
        const bool compact = scaleIsCompact (s);

        auto LF = [&] (float x, float y, float w, float h)
        {
            return juce::Rectangle<float> (originX + x * s, originY + y * s, w * s, h * s);
        };

        // Header bottom hairline (y=55)
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (originY + 55.0f * s), originX, originX + 900.0f * s);

        // Brand badge (13, 10, 36x36) with Tabler tape icon
        const auto badge = LF (13.0f, 10.0f, 36.0f, 36.0f);
        g.setColour (colour::accent.withAlpha (0.14f));
        g.fillRoundedRectangle (badge, 9.0f * s);
        g.setColour (colour::accent.withAlpha (0.42f));
        g.drawRoundedRectangle (badge, 9.0f * s, std::max (0.9f, 1.0f * s));
        tabler::draw (g, tabler::Icon::tape, badge.reduced (7.5f * s), colour::accent, std::max (1.2f, 1.7f * s));

        // Title and subtitle (subtitle hidden in compact < 75%)
        g.setColour (colour::text);
        if (compact)
        {
            g.setFont (font (std::max (10.0f, 20.0f * s), Weight::semibold));
            g.drawText ("Mr Machinist", LF (58.0f, 10.0f, 154.0f, 36.0f).toNearestInt(), juce::Justification::centredLeft, true);
        }
        else
        {
            g.setFont (font (std::max (11.0f, 18.5f * s), Weight::semibold));
            g.drawText ("Mr Machinist", LF (58.0f, 9.0f, 154.0f, 24.0f).toNearestInt(), juce::Justification::centredLeft, true);
            g.setColour (colour::textDim);
            g.setFont (font (std::max (8.5f, 11.4f * s), Weight::regular));
            g.drawText ("Vintage tube tape machine", LF (58.0f, 32.0f, 154.0f, 16.0f).toNearestInt(), juce::Justification::centredLeft, true);
        }

        // Unified preset container shell (218, 10, 306x36)
        const auto presetShell = LF (218.0f, 10.0f, 306.0f, 36.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (presetShell, 8.0f * s);
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (presetShell, 8.0f * s, std::max (0.9f, 1.0f * s));
        g.setColour (colour::hairline);
        g.drawVerticalLine (juce::roundToInt (originX + 254.0f * s), originY + 14.0f * s, originY + 42.0f * s);
        g.drawVerticalLine (juce::roundToInt (originX + 488.0f * s), originY + 14.0f * s, originY + 42.0f * s);

        // Header section hairlines (x=580, x=759)
        g.setColour (colour::hairline);
        g.drawVerticalLine (juce::roundToInt (originX + 580.0f * s), originY + 14.0f * s, originY + 42.0f * s);
        g.drawVerticalLine (juce::roundToInt (originX + 759.0f * s), originY + 14.0f * s, originY + 42.0f * s);

        // Lower two control cards: Signal Path (12, 235, 433x117) and Calibration (455, 235, 433x117)
        for (float cardX : { 12.0f, 455.0f })
        {
            const auto card = LF (cardX, 235.0f, 433.0f, 117.0f);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (card, 10.0f * s);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (card, 10.0f * s, std::max (0.9f, 1.0f * s));
            g.drawVerticalLine (juce::roundToInt (originX + (cardX + 144.0f) * s), originY + 251.0f * s, originY + 336.0f * s);
            g.drawVerticalLine (juce::roundToInt (originX + (cardX + 288.0f) * s), originY + 251.0f * s, originY + 336.0f * s);
        }

        // Footer top hairline (y=358) & vertical dividers
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (originY + 358.0f * s), originX + 12.0f * s, originX + 888.0f * s);
        g.drawVerticalLine (juce::roundToInt (originX + 307.0f * s), originY + 364.0f * s, originY + 384.0f * s);
        g.drawVerticalLine (juce::roundToInt (originX + 730.0f * s), originY + 364.0f * s, originY + 384.0f * s);

        if (! compact)
        {
            g.drawVerticalLine (juce::roundToInt (originX + 398.0f * s), originY + 364.0f * s, originY + 384.0f * s);
            const auto waveBox = LF (410.0f, 366.0f, 16.0f, 16.0f);
            tabler::draw (g, tabler::Icon::waveform, waveBox, colour::accent, std::max (1.2f, 1.6f * s));

            g.setColour (colour::textDim);
            g.setFont (font (std::max (8.5f, 12.6f * s), Weight::regular));
            g.drawText (currentChannelContextLabel(), LF (432.0f, 363.0f, 224.0f, 22.0f).toNearestInt(),
                        juce::Justification::centredLeft, true);

            g.setFont (font (std::max (8.5f, 12.5f * s), Weight::semibold));
            g.drawText ("Tape", LF (660.0f, 363.0f, 56.0f, 22.0f).toNearestInt(),
                        juce::Justification::centredRight, false);
        }
        else
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::max (8.0f, 15.5f * s), Weight::semibold));
            g.drawText (juce::String::fromUTF8 ("0 VU = \xe2\x88\x92" "18 dBFS"),
                        LF (400.0f, 363.0f, 320.0f, 22.0f).toNearestInt(),
                        juce::Justification::centred, false);
        }
    }

    void MrMachinistView::paintOverChildren (juce::Graphics& g)
    {
        if (! draggingScale)
            return;
        const auto badge = juce::Rectangle<float> (static_cast<float> (getWidth()) - 84.0f,
                                                   static_cast<float> (getHeight()) - 34.0f, 56.0f, 20.0f);
        g.setColour (colour::accent);
        g.fillRoundedRectangle (badge, ui::size::radiusSmall);
        g.setColour (colour::onAccent);
        g.setFont (monoFont (10.0f));
        g.drawText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                    badge.toNearestInt(), juce::Justification::centred, false);
    }
}
