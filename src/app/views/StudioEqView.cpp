#include "StudioEqView.h"

#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../ThemeManager.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/Spectrum.h>
#include <ms/dsp/StudioEqPresets.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <numeric>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;
    namespace eq = dsp::studioEq;

    namespace
    {
        constexpr double kPi = std::numbers::pi;
        constexpr double kLowHz = 20.0;
        constexpr double kHighHz = 20000.0;
        constexpr float kRanges[] { 3.0f, 6.0f, 12.0f, 24.0f };
        constexpr double kHoldSeconds = 3.0;
        constexpr float kSpectrumFloorDb = -96.0f;

        // Logical artboard geometry (960 x 646)
        constexpr float kPlotDataX = 53.0f;
        constexpr float kPlotDataY = 115.0f;
        constexpr float kPlotDataW = 867.0f;
        constexpr float kPlotDataH = 239.0f;
        constexpr float kPlotZeroY = kPlotDataY + kPlotDataH * 0.5f; // 234.5

        constexpr float kGainColLeft = 357.0f;
        constexpr float kGainColRight = 603.0f; // 246 px clear center span
        constexpr float kGainCenterX = 480.0f;
        constexpr float kGainCenterY = 504.0f;
        constexpr float kGainReadoutX = 434.0f;
        constexpr float kGainReadoutY = 561.0f;
        constexpr float kGainReadoutW = 92.0f;
        constexpr float kGainReadoutH = 26.0f;

        constexpr float kLeftWingX = 28.0f;
        constexpr float kLeftWingW = 306.0f; // x 28..334
        constexpr float kRightWingX = 626.0f;
        constexpr float kRightWingW = 300.0f; // x 626..926

        [[nodiscard]] juce::String utf8Minus() { return juce::String::fromUTF8 ("\xE2\x88\x92"); }
        [[nodiscard]] juce::String utf8PlusMinus() { return juce::String::fromUTF8 ("\xC2\xB1"); }
        [[nodiscard]] juce::String utf8Middot() { return juce::String::fromUTF8 ("\xC2\xB7"); }
        [[nodiscard]] juce::String utf8Infinity() { return juce::String::fromUTF8 ("\xE2\x88\x9E"); }
        [[nodiscard]] juce::String utf8Ellipsis() { return juce::String::fromUTF8 ("\xE2\x80\xA6"); }

        [[nodiscard]] double pointHz (int i, int totalPoints) noexcept
        {
            return dsp::spectrum::pointFrequency (i, totalPoints, kLowHz, kHighHz);
        }

        [[nodiscard]] double srgbChannelLinear (double c) noexcept
        {
            return c <= 0.04045 ? (c / 12.92) : std::pow ((c + 0.055) / 1.055, 2.4);
        }

        [[nodiscard]] double relativeLuminance (juce::Colour c) noexcept
        {
            return 0.2126 * srgbChannelLinear (static_cast<double> (c.getFloatRed()))
                 + 0.7152 * srgbChannelLinear (static_cast<double> (c.getFloatGreen()))
                 + 0.0722 * srgbChannelLinear (static_cast<double> (c.getFloatBlue()));
        }

        [[nodiscard]] double contrastRatio (juce::Colour a, juce::Colour b) noexcept
        {
            const double la = relativeLuminance (a);
            const double lb = relativeLuminance (b);
            return (std::max (la, lb) + 0.05) / (std::min (la, lb) + 0.05);
        }

        [[nodiscard]] juce::Colour ensureContrastAgainst (juce::Colour fg, juce::Colour bg, double minRatio) noexcept
        {
            if (contrastRatio (fg, bg) >= minRatio)
                return fg;
            const bool bgIsDark = relativeLuminance (bg) < 0.22;
            const juce::Colour target = bgIsDark ? colour::pianoWhite : colour::pianoBlack;
            for (int step = 1; step <= 14; ++step)
            {
                const float t = static_cast<float> (step) / 14.0f;
                const auto candidate = fg.interpolatedWith (target, t);
                if (contrastRatio (candidate, bg) >= minRatio)
                    return candidate;
            }
            return target;
        }

        [[nodiscard]] juce::Point<float> polarPt (float cx, float cy, float r, float degFromTop) noexcept
        {
            const float rad = degFromTop * static_cast<float> (kPi / 180.0);
            return { cx + r * std::sin (rad), cy - r * std::cos (rad) };
        }

        [[nodiscard]] float linearToDbfs (float lin) noexcept
        {
            return lin > 1.0e-7f ? 20.0f * std::log10 (lin) : -120.0f;
        }

        [[nodiscard]] juce::String noteForHz (double hz)
        {
            static const char* const names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            const int midi = juce::roundToInt (69.0 + 12.0 * std::log2 (std::max (hz, 1.0) / 440.0));
            if (midi < 0 || midi > 135)
                return {};
            return juce::String (names[midi % 12]) + juce::String (midi / 12 - 1);
        }

        [[nodiscard]] juce::String peakDbText (float db, bool withFs)
        {
            if (! std::isfinite (db) || db <= -90.0f)
                return utf8Minus() + utf8Infinity() + (withFs ? " dBFS" : " dB");
            juce::String prefix;
            if (db < -0.049f)
                prefix = utf8Minus();
            else if (db > 0.049f)
                prefix = "+";
            return prefix + juce::String (std::abs (db), 1) + (withFs ? " dBFS" : " dB");
        }

        [[nodiscard]] std::array<float, StudioEqView::paramCount> defaultParamArray()
        {
            std::array<float, StudioEqView::paramCount> arr {};
            const auto& sp = eq::specs();
            for (size_t i = 0; i < arr.size() && i < sp.size(); ++i)
                arr[i] = sp[i].defaultValue;
            return arr;
        }

        [[nodiscard]] bool isChoiceParam (const dsp::ParamSpec& s) noexcept
        {
            return s.toggle || (s.choices != nullptr && s.choices[0] != '\0');
        }

        [[nodiscard]] juce::StringArray choiceLabelsFor (const dsp::ParamSpec& s)
        {
            if (s.toggle)
            {
                if (std::strcmp (s.id, "steep") == 0)
                    return { "12 dB/oct", "24 dB/oct" };
                return { "Off", "On" };
            }
            if (s.choices != nullptr && s.choices[0] != '\0')
                return juce::StringArray::fromTokens (juce::String (s.choices), "|", "");
            return {};
        }

        [[nodiscard]] bool paramsMatchIgnoringOutput (const std::array<float, StudioEqView::paramCount>& a,
                                                      const std::array<float, StudioEqView::paramCount>& b,
                                                      bool ignoreOutput) noexcept
        {
            for (size_t i = 0; i < a.size(); ++i)
            {
                if (ignoreOutput && static_cast<int> (i) == eq::outputIndex)
                    continue;
                const float tol = 0.002f * std::max (1.0f, std::abs (b[i]));
                if (std::abs (a[i] - b[i]) > tol)
                    return false;
            }
            return true;
        }

        void drawFocusRing (juce::Graphics& g, juce::Rectangle<float> bounds, float radius)
        {
            g.setColour (colour::accent);
            g.drawRoundedRectangle (bounds.reduced (0.8f), radius, 1.8f);
        }

        void drawChevronDown (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            juce::Path p;
            const float cx = box.getCentreX();
            const float cy = box.getCentreY();
            const float hw = std::clamp (std::min (box.getWidth(), box.getHeight()) * 0.28f, 2.2f, 6.5f);
            const float hh = hw * 0.55f;
            p.startNewSubPath (cx - hw, cy - hh * 0.8f);
            p.lineTo (cx, cy + hh);
            p.lineTo (cx + hw, cy - hh * 0.8f);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawInfoCircleIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float r = std::min (box.getWidth(), box.getHeight()) * 0.44f;
            const float cx = box.getCentreX();
            const float cy = box.getCentreY();
            g.setColour (col);
            g.drawEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f, strokeW);
            g.fillEllipse (cx - strokeW * 0.55f, cy - r * 0.46f, strokeW * 1.1f, strokeW * 1.1f);
            g.drawLine (cx, cy - r * 0.10f, cx, cy + r * 0.45f, strokeW);
        }

        void drawFloppySaveIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float s = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float ox = box.getCentreX() - 12.0f * s;
            const float oy = box.getCentreY() - 12.0f * s;
            juce::Path p;
            p.startNewSubPath (ox + 5.0f * s, oy + 3.0f * s);
            p.lineTo (ox + 17.0f * s, oy + 3.0f * s);
            p.lineTo (ox + 21.0f * s, oy + 7.0f * s);
            p.lineTo (ox + 21.0f * s, oy + 19.0f * s);
            p.quadraticTo (ox + 21.0f * s, oy + 21.0f * s, ox + 19.0f * s, oy + 21.0f * s);
            p.lineTo (ox + 5.0f * s, oy + 21.0f * s);
            p.quadraticTo (ox + 3.0f * s, oy + 21.0f * s, ox + 3.0f * s, oy + 19.0f * s);
            p.lineTo (ox + 3.0f * s, oy + 5.0f * s);
            p.quadraticTo (ox + 3.0f * s, oy + 3.0f * s, ox + 5.0f * s, oy + 3.0f * s);
            p.startNewSubPath (ox + 8.0f * s, oy + 3.0f * s);
            p.lineTo (ox + 8.0f * s, oy + 9.0f * s);
            p.lineTo (ox + 16.0f * s, oy + 9.0f * s);
            p.lineTo (ox + 16.0f * s, oy + 3.0f * s);
            p.startNewSubPath (ox + 7.0f * s, oy + 21.0f * s);
            p.lineTo (ox + 7.0f * s, oy + 13.0f * s);
            p.lineTo (ox + 17.0f * s, oy + 13.0f * s);
            p.lineTo (ox + 17.0f * s, oy + 21.0f * s);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawListDetailsIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float s = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float ox = box.getCentreX() - 12.0f * s;
            const float oy = box.getCentreY() - 12.0f * s;
            g.setColour (col);
            g.drawRoundedRectangle (ox + 3.0f * s, oy + 4.0f * s, 6.0f * s, 6.0f * s, 1.2f * s, strokeW);
            g.drawRoundedRectangle (ox + 3.0f * s, oy + 14.0f * s, 6.0f * s, 6.0f * s, 1.2f * s, strokeW);
            g.drawLine (ox + 13.0f * s, oy + 5.5f * s, ox + 21.0f * s, oy + 5.5f * s, strokeW);
            g.drawLine (ox + 13.0f * s, oy + 9.5f * s, ox + 18.0f * s, oy + 9.5f * s, strokeW);
            g.drawLine (ox + 13.0f * s, oy + 15.5f * s, ox + 21.0f * s, oy + 15.5f * s, strokeW);
            g.drawLine (ox + 13.0f * s, oy + 19.5f * s, ox + 18.0f * s, oy + 19.5f * s, strokeW);
        }

        void drawCurvedUndoRedoIcon (juce::Graphics& g, juce::Rectangle<float> box, bool isRedo, juce::Colour col, float strokeW)
        {
            const float cx = box.getCentreX();
            const float cy = box.getCentreY();
            const float s = std::min (box.getWidth(), box.getHeight()) / 22.0f;
            const float dir = isRedo ? -1.0f : 1.0f;
            juce::Path p;
            p.startNewSubPath (cx - 7.0f * s * dir, cy - 2.0f * s);
            p.lineTo (cx - 1.5f * s * dir, cy - 7.5f * s);
            p.startNewSubPath (cx - 7.0f * s * dir, cy - 2.0f * s);
            p.lineTo (cx - 1.5f * s * dir, cy + 3.5f * s);
            p.startNewSubPath (cx - 7.0f * s * dir, cy - 2.0f * s);
            p.lineTo (cx + 1.5f * s * dir, cy - 2.0f * s);
            p.quadraticTo (cx + 8.5f * s * dir, cy - 2.0f * s, cx + 8.5f * s * dir, cy + 5.5f * s);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void computePresetThumbnail (const std::array<float, StudioEqView::paramCount>& vals,
                                     std::array<float, 96>& outDb,
                                     bool& outHasDyn,
                                     float& outDynHz)
        {
            std::vector<float> vec (vals.begin(), vals.end());
            if (static_cast<size_t> (eq::outputIndex) < vec.size())
                vec[static_cast<size_t> (eq::outputIndex)] = 0.0f;
            auto st = eq::Settings::fromValues (vec);
            st.outputDb = 0.0f;
            st.matchLevel = false;
            outHasDyn = st.dynamicOn();
            outDynHz = st.dynFreq;
            for (size_t k = 0; k < outDb.size(); ++k)
            {
                const double t = static_cast<double> (k) / static_cast<double> (outDb.size() - 1);
                const double hz = kLowHz * std::pow (kHighHz / kLowHz, t);
                outDb[k] = eq::responseDb (st, hz, 48000.0, 0.0f);
            }
        }
    }

    // =========================================================================
    // Static scale persistence, coordinate math, and formatting helpers
    // =========================================================================
    float StudioEqView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = props.getDoubleValue (setup::key::studioEqDefaultScale, defaultScale);
        return clampScale (static_cast<float> (saved));
    }

    void StudioEqView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::studioEqDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void StudioEqView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::studioEqDefaultScale);
        props.saveIfNeeded();
    }

    float StudioEqView::freqToLogicalX (double hz) noexcept
    {
        const double f = std::clamp (hz, kLowHz, kHighHz);
        return static_cast<float> (static_cast<double> (kPlotDataX)
                                   + static_cast<double> (kPlotDataW) * std::log10 (f / kLowHz) / 3.0);
    }

    double StudioEqView::logicalXToFreq (float lx) noexcept
    {
        const double t = std::clamp ((static_cast<double> (lx) - static_cast<double> (kPlotDataX))
                                         / static_cast<double> (kPlotDataW),
                                     0.0, 1.0);
        return kLowHz * std::pow (1000.0, t);
    }

    float StudioEqView::dbToLogicalY (float db, float range) noexcept
    {
        const float r = std::max (1.0f, range);
        return kPlotZeroY - (db / (2.0f * r)) * kPlotDataH;
    }

    float StudioEqView::logicalYToDb (float ly, float range) noexcept
    {
        const float r = std::max (1.0f, range);
        return (kPlotZeroY - ly) * (2.0f * r) / kPlotDataH;
    }

    juce::String StudioEqView::formatHz (double hz)
    {
        if (hz >= 1000.0)
        {
            const int dec = hz >= 10000.0 ? 1 : 2;
            return juce::String (hz / 1000.0, dec).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " kHz";
        }
        return juce::String (juce::roundToInt (hz)) + " Hz";
    }

    juce::String StudioEqView::formatSignedDb (float db, int decimals)
    {
        const float snapped = std::abs (db) < 0.049f ? 0.0f : db;
        juce::String prefix;
        if (snapped < 0.0f)
            prefix = utf8Minus();
        else if (snapped > 0.0f)
            prefix = "+";
        return prefix + juce::String (std::abs (snapped), decimals) + " dB";
    }

    juce::String StudioEqView::formatParamValue (int paramIndex, float val)
    {
        const auto& sp = eq::specs();
        if (paramIndex < 0 || static_cast<size_t> (paramIndex) >= sp.size())
            return {};
        const auto& s = sp[static_cast<size_t> (paramIndex)];
        if (isChoiceParam (s))
        {
            const auto labels = choiceLabelsFor (s);
            const int idx = std::clamp (juce::roundToInt (val), 0, std::max (0, labels.size() - 1));
            return idx < labels.size() ? labels[idx] : juce::String (idx);
        }
        const juce::String unit (s.unit);
        if (unit == "Hz")
            return formatHz (static_cast<double> (val));
        if (unit == "dB")
            return formatSignedDb (val, 1);
        if (unit == "%")
            return juce::String (juce::roundToInt (val)) + "%";
        if (unit == "ms")
            return juce::String (val, val < 10.0f ? 1 : 0) + " ms";
        return juce::String (val, 2);
    }

    std::optional<float> StudioEqView::parseParamText (int paramIndex, const juce::String& text)
    {
        const auto& sp = eq::specs();
        if (paramIndex < 0 || static_cast<size_t> (paramIndex) >= sp.size())
            return std::nullopt;
        const auto& s = sp[static_cast<size_t> (paramIndex)];
        juce::String cleaned = text.trim();
        if (cleaned.isEmpty())
            return std::nullopt;

        if (isChoiceParam (s))
        {
            const auto labels = choiceLabelsFor (s);
            for (int i = 0; i < labels.size(); ++i)
                if (labels[i].equalsIgnoreCase (cleaned) || labels[i].containsIgnoreCase (cleaned))
                    return static_cast<float> (i);
        }

        cleaned = cleaned.replace (utf8Minus(), "-").replace (",", ".");
        const bool hasK = cleaned.containsIgnoreCase ("k");
        juce::String numeric;
        bool seenDot = false;
        bool seenSign = false;
        for (int idx = 0; idx < cleaned.length(); ++idx)
        {
            const juce::juce_wchar ch = cleaned[idx];
            if ((ch == '+' || ch == '-') && numeric.isEmpty() && ! seenSign)
            {
                numeric += ch;
                seenSign = true;
            }
            else if (ch >= '0' && ch <= '9')
            {
                numeric += ch;
            }
            else if (ch == '.' && ! seenDot)
            {
                numeric += ch;
                seenDot = true;
            }
            else if (! numeric.isEmpty())
            {
                break;
            }
        }
        if (numeric.isEmpty() || numeric == "-" || numeric == "+" || numeric == ".")
            return std::nullopt;
        double val = numeric.getDoubleValue();
        if (! std::isfinite (val))
            return std::nullopt;
        if (juce::String (s.unit) == "Hz" && hasK)
            val *= 1000.0;
        if (isChoiceParam (s))
            val = std::round (val);
        return std::clamp (static_cast<float> (val), s.min, s.max);
    }

    int StudioEqView::Slot::stableId() const noexcept
    {
        switch (kind)
        {
            case Kind::classicLowCut:  return 0;
            case Kind::classicHighCut: return 1;
            case Kind::classicBand:    return 2 + index;
            case Kind::dynamicBand:    return 9;
            case Kind::freeBand:       return 10 + index;
        }
        return 0;
    }

    // =========================================================================
    // Child Controls
    // =========================================================================
    struct StudioEqView::HeaderActionButton final : public juce::Button
    {
        enum class Kind { identity, prevPreset, nextPreset, restore, copyBank };

        HeaderActionButton (StudioEqView& o, Kind k, const juce::String& name)
            : juce::Button (name), owner (o), kind (k)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (name);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            if (kind == Kind::identity)
            {
                if (highlighted || down)
                {
                    g.setColour ((down ? colour::controlDown : colour::controlHover).withAlpha (0.45f));
                    g.fillRoundedRectangle (r.reduced (1.0f), 7.0f * s);
                }
                if (hasKeyboardFocus (false))
                    drawFocusRing (g, r.reduced (0.5f), 7.0f * s);
                return;
            }

            if (kind == Kind::prevPreset || kind == Kind::nextPreset)
            {
                if (highlighted || down)
                {
                    g.setColour ((down ? colour::controlDown : colour::controlHover).withAlpha (0.8f));
                    g.fillRoundedRectangle (r.reduced (1.5f), 5.0f * s);
                }
                const float ic = std::clamp (17.5f * s, 9.0f, 32.0f);
                tabler::draw (g, kind == Kind::prevPreset ? tabler::Icon::chevronLeft : tabler::Icon::chevronRight,
                              r.withSizeKeepingCentre (ic, ic), colour::text, 1.8f);
                if (hasKeyboardFocus (false))
                    drawFocusRing (g, r.reduced (1.0f), 5.0f * s);
                return;
            }

            const float rad = 7.5f * s;
            g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
            g.fillRoundedRectangle (r.reduced (0.5f), rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : owner.cardStrokeColour());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            if (kind == Kind::restore)
            {
                const float ic = std::clamp (18.5f * s, 9.5f, 34.0f);
                tabler::draw (g, tabler::Icon::restore, r.withSizeKeepingCentre (ic, ic), colour::text, 1.8f);
            }
            else if (kind == Kind::copyBank)
            {
                const bool fromA = (owner.activeBank == 0);
                const float fSz = std::clamp (14.0f * s, 8.0f, 26.0f);
                g.setColour (colour::text);
                g.setFont (font (fSz, Weight::semibold));
                const float third = r.getWidth() / 3.0f;
                g.drawText (fromA ? "A" : "B", r.withWidth (third), juce::Justification::centred);
                const float ic = std::clamp (14.5f * s, 7.5f, 26.0f);
                tabler::draw (g, tabler::Icon::copyArrowRight, r.withSizeKeepingCentre (ic, ic), colour::text, 1.8f);
                g.drawText (fromA ? "B" : "A", r.withX (r.getRight() - third).withWidth (third), juce::Justification::centred);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        StudioEqView& owner;
        Kind kind;
    };

    struct StudioEqView::PresetBarButton final : public juce::Button
    {
        explicit PresetBarButton (StudioEqView& o) : juce::Button ("Presets"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Browse and search presets");
            setTooltip ("Open searchable preset gallery with response cards and hover audition");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            if (highlighted || down)
            {
                g.setColour ((down ? colour::controlDown : colour::controlHover).withAlpha (0.85f));
                g.fillRoundedRectangle (r.reduced (1.5f), 5.0f * s);
            }
            if (hasKeyboardFocus (false))
                drawFocusRing (g, r.reduced (1.0f), 5.0f * s);

            auto inner = r.reduced (std::max (4.0f, 7.0f * s), 0.0f);
            const float ic = std::clamp (15.5f * s, 8.0f, 28.0f);
            tabler::draw (g, tabler::Icon::search, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), colour::textDim, 1.8f);
            inner.removeFromLeft (std::max (3.0f, 6.0f * s));
            const auto chevBox = inner.removeFromRight (std::max (10.0f, 16.0f * s));
            drawChevronDown (g, chevBox, colour::textDim, std::max (1.1f, 1.6f * s));

            const auto labelText = owner.currentPresetLabel();
            setTooltip ("Preset: " + labelText + " (click to open searchable preset gallery)");
            const float fSz = std::clamp ((labelText.length() > 21 ? 12.2f : 13.4f) * s, 7.5f, 24.0f);
            g.setColour (colour::text);
            g.setFont (font (fSz, Weight::semibold));
            g.drawText (labelText, inner, juce::Justification::centredLeft, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        StudioEqView& owner;
    };

    struct StudioEqView::BankSwitchButton final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit BankSwitchButton (StudioEqView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("A/B comparison bank");
            setTooltip ("Compare two complete EQ settings in banks A and B");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = 7.5f * s;
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : owner.cardStrokeColour());
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const auto inner = r.reduced (3.0f * s);
            const float halfW = inner.getWidth() * 0.5f;
            const auto pill = juce::Rectangle<float> (inner.getX() + (owner.activeBank == 1 ? halfW : 0.0f),
                                                      inner.getY(), halfW, inner.getHeight());
            g.setColour (colour::accent);
            g.fillRoundedRectangle (pill, 5.5f * s);

            const float fSz = std::clamp (14.0f * s, 8.0f, 26.0f);
            g.setFont (font (fSz, Weight::semibold));
            g.setColour (owner.activeBank == 0 ? colour::onAccent : colour::textDim);
            g.drawText ("A", inner.withWidth (halfW), juce::Justification::centred);
            g.setColour (owner.activeBank == 1 ? colour::onAccent : colour::textDim);
            g.drawText ("B", inner.withX (inner.getX() + halfW).withWidth (halfW), juce::Justification::centred);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            const int bank = (e.position.x < static_cast<float> (getWidth()) * 0.5f) ? 0 : 1;
            owner.selectBank (bank);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey
                || k == juce::KeyPress::leftKey || k == juce::KeyPress::rightKey)
            {
                owner.selectBank (1 - owner.activeBank);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        StudioEqView& owner;
    };

    struct StudioEqView::ActivePillButton final : public juce::Button
    {
        ActivePillButton (StudioEqView& o, const juce::String& name, bool isMatchSwitch)
            : juce::Button (name), owner (o), matchMode (isMatchSwitch)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (name);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const bool on = matchMode ? owner.settings.matchLevel : ! owner.bypassed;
            const float rad = r.getHeight() * 0.5f;
            const auto trackBg = on ? colour::accent
                                    : (down ? colour::controlDown : highlighted ? colour::controlHover
                                                                                : (matchMode ? colour::canvas : colour::control));
            g.setColour (trackBg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : (on ? colour::accent : colour::lineStrong));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const float thumbR = std::max (2.5f, r.getHeight() * 0.34f);
            const float cx = on ? (r.getRight() - r.getHeight() * 0.5f) : (r.getX() + r.getHeight() * 0.5f);
            const float cy = r.getCentreY();
            g.setColour (on ? colour::onAccent : colour::textDim);
            g.fillEllipse (cx - thumbR, cy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
            (void) s;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        StudioEqView& owner;
        bool matchMode = false;
    };

    struct StudioEqView::ToolbarButton final : public juce::Button
    {
        enum class Style { solidToggle, dotToggle, iconOnly, actionButton, arrowButton, inlineText };

        ToolbarButton (StudioEqView& o, Style st, const juce::String& text, tabler::Icon ic = tabler::Icon::sliders)
            : juce::Button (text), owner (o), style (st), labelText (text), icon (ic)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (text);
        }

        void setActiveState (bool on)
        {
            if (activeState != on)
            {
                activeState = on;
                repaint();
            }
        }

        void setLabelText (const juce::String& t)
        {
            if (labelText != t)
            {
                labelText = t;
                setTitle (t);
                repaint();
            }
        }

        void setActivityGlow (bool glow)
        {
            if (activityGlow != glow)
            {
                activityGlow = glow;
                repaint();
            }
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float rad = 6.0f * s;

            if (style == Style::inlineText)
            {
                if (highlighted || down)
                {
                    g.setColour ((down ? colour::controlDown : colour::controlHover).withAlpha (0.55f));
                    g.fillRoundedRectangle (r.reduced (0.5f), 4.0f * s);
                }
                if (hasKeyboardFocus (false))
                    drawFocusRing (g, r.reduced (0.5f), 4.0f * s);
                g.setColour (owner.bypassed ? colour::textDim : colour::accent);
                g.setFont (monoFont (std::clamp (14.0f * s, 8.5f, 26.0f)));
                g.drawText (labelText, r.reduced (2.0f, 0.0f), juce::Justification::centredRight, true);
                return;
            }

            if (style == Style::arrowButton)
            {
                if (isEnabled() && (highlighted || down))
                {
                    g.setColour ((down ? colour::controlDown : colour::controlHover).withAlpha (0.65f));
                    g.fillRoundedRectangle (r.reduced (1.0f), 5.0f * s);
                }
                const float icSz = std::clamp (15.0f * s, 8.0f, 26.0f);
                const auto col = isEnabled() ? colour::text : owner.cardStrokeColour();
                tabler::draw (g, icon, r.withSizeKeepingCentre (icSz, icSz), col, 1.8f);
                if (hasKeyboardFocus (false))
                    drawFocusRing (g, r.reduced (1.0f), 5.0f * s);
                return;
            }

            if (style == Style::iconOnly)
            {
                g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
                g.fillRoundedRectangle (r.reduced (0.5f), 5.0f * s);
                g.setColour (hasKeyboardFocus (false) ? colour::accent : owner.cardHairlineColour());
                g.drawRoundedRectangle (r.reduced (0.5f), 5.0f * s, hasKeyboardFocus (false) ? 1.8f : 1.0f);
                const float icSz = std::clamp (16.0f * s, 8.5f, 28.0f);
                tabler::draw (g, icon, r.withSizeKeepingCentre (icSz, icSz), activeState ? colour::accent : colour::textDim, 1.8f);
                return;
            }

            if (style == Style::dotToggle)
            {
                const auto bg = activeState ? colour::panel.interpolatedWith (colour::accent, 0.14f)
                                            : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
                const auto bd = hasKeyboardFocus (false) ? colour::accent
                                                         : (activeState ? colour::panel.interpolatedWith (colour::accent, 0.48f)
                                                                        : owner.cardHairlineColour());
                g.setColour (bg);
                g.fillRoundedRectangle (r.reduced (0.5f), rad);
                g.setColour (bd);
                g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

                const float dotR = std::max (2.0f, 3.2f * s);
                const float dotX = r.getX() + 15.0f * s;
                const auto fg = activeState ? ensureContrastAgainst (colour::accent, bg, 3.8) : colour::textDim;
                g.setColour (fg);
                g.fillEllipse (dotX - dotR, r.getCentreY() - dotR, dotR * 2.0f, dotR * 2.0f);
                g.setFont (font (std::clamp (12.2f * s, 7.5f, 22.0f), Weight::semibold));
                g.drawText (labelText, r.withTrimmedLeft (24.0f * s).withTrimmedRight (4.0f * s), juce::Justification::centredLeft, true);
                return;
            }

            const bool solidOn = (style == Style::solidToggle && activeState);
            const auto bg = solidOn ? colour::accent
                                    : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
            const auto bd = hasKeyboardFocus (false) ? colour::accent
                                                     : (solidOn ? colour::accent : owner.cardHairlineColour());
            g.setColour (bg);
            g.fillRoundedRectangle (r.reduced (0.5f), rad);
            g.setColour (bd);
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const auto fg = solidOn ? colour::onAccent : (isEnabled() ? colour::text : colour::textDim);
            g.setColour (fg);
            g.setFont (font (std::clamp (12.0f * s, 7.5f, 22.0f), Weight::semibold));
            const auto textBox = (activityGlow && solidOn)
                ? r.withTrimmedLeft (5.0f * s).withTrimmedRight (15.0f * s)
                : r.reduced (4.0f * s, 0.0f);
            g.drawText (labelText, textBox, juce::Justification::centred, true);

            if (activityGlow && solidOn)
            {
                const float dotR = std::max (2.0f, 2.7f * s);
                g.setColour (colour::onAccent);
                g.fillEllipse (r.getRight() - 9.0f * s - dotR, r.getCentreY() - dotR, dotR * 2.0f, dotR * 2.0f);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        StudioEqView& owner;
        Style style;
        juce::String labelText;
        tabler::Icon icon;
        bool activeState = false;
        bool activityGlow = false;
    };

    struct StudioEqView::RangeSegmentedControl final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit RangeSegmentedControl (StudioEqView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Graph dB display range");
            setTooltip ("Change vertical display scale (+/-3, +/-6, +/-12, +/-24 dB) without altering audio");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = 7.0f * s;
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : owner.cardHairlineColour());
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const auto inner = r.reduced (3.0f * s);
            const float cellW = inner.getWidth() * 0.25f;
            const float fSz = std::clamp (12.0f * s, 7.5f, 22.0f);
            g.setFont (font (fSz, Weight::semibold));
            for (int k = 0; k < 4; ++k)
            {
                const auto cell = juce::Rectangle<float> (inner.getX() + static_cast<float> (k) * cellW,
                                                          inner.getY(), cellW, inner.getHeight());
                const bool sel = (k == owner.plotRangeIndex);
                if (sel)
                {
                    g.setColour (colour::control);
                    g.fillRoundedRectangle (cell, 5.0f * s);
                    g.setColour (owner.cardStrokeColour());
                    g.drawRoundedRectangle (cell, 5.0f * s, 1.0f);
                }
                g.setColour (sel ? ensureContrastAgainst (colour::accent, colour::control, 3.8) : colour::textDim);
                g.drawText (utf8PlusMinus() + juce::String (juce::roundToInt (kRanges[k])),
                            cell, juce::Justification::centred);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            const int idx = std::clamp (static_cast<int> (e.position.x / std::max (1.0f, static_cast<float> (getWidth()) * 0.25f)), 0, 3);
            owner.setRange (idx);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey)
            {
                owner.setRange (std::max (0, owner.plotRangeIndex - 1));
                return true;
            }
            if (k == juce::KeyPress::rightKey)
            {
                owner.setRange (std::min (3, owner.plotRangeIndex + 1));
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        StudioEqView& owner;
    };

    // =========================================================================
    // Centered Output Gain Knob & Editable Readout
    // =========================================================================
    struct StudioEqView::GainKnobControl final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit GainKnobControl (StudioEqView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            setTitle ("Output Gain");
            setTooltip ("Output Gain (-18 to +18 dB). Drag vertically (Shift: fine), wheel, arrows, double-click or Home for 0 dB.");
        }

        ~GainKnobControl() override { closeGesture(); }

        void paint (juce::Graphics& g) override
        {
            const auto vt = owner.computeTransform();
            const float cx = vt.px (kGainCenterX) - static_cast<float> (getX());
            const float cy = vt.py (kGainCenterY) - static_cast<float> (getY());
            const float k = 1.115f * vt.s;

            const float gainDb = owner.cachedParams[static_cast<size_t> (eq::outputIndex)];
            const float ang = std::clamp (gainDb, -18.0f, 18.0f) * 7.5f; // -135..+135 deg, 0 at 12 o'clock
            const juce::Colour accentCol = owner.bypassed ? colour::textDim : colour::accent;
            const juce::Colour dialBase = colour::controlHover;
            const juce::Colour shadeCol = colour::canvas;

            // 37 radial ticks (-18 to +18 dB), with bright unity mark at 0 dB
            for (int i = -18; i <= 18; ++i)
            {
                const float deg = static_cast<float> (i) * 7.5f;
                const bool isUnity = (i == 0);
                const bool isMajor = (i % 3 == 0);
                const auto p1 = polarPt (cx, cy, 55.0f * k, deg);
                const auto p2 = polarPt (cx, cy, (isMajor ? 61.0f : 57.0f) * k, deg);
                g.setColour (isUnity ? accentCol : (isMajor ? colour::textDim : owner.cardStrokeColour()));
                g.drawLine (p1.x, p1.y, p2.x, p2.y, (isMajor ? 1.5f : 0.85f) * vt.s);
            }

            // Recessed track arc (-135..+135 deg)
            const float arcR = 49.0f * k;
            const float startRad = -135.0f * static_cast<float> (kPi / 180.0);
            const float endRad = 135.0f * static_cast<float> (kPi / 180.0);
            {
                juce::Path track;
                track.addCentredArc (cx, cy, arcR, arcR, 0.0f, startRad, endRad, true);
                g.setColour (shadeCol);
                g.strokePath (track, juce::PathStrokeType (7.0f * k, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setColour (colour::lineStrong);
                g.strokePath (track, juce::PathStrokeType (4.5f * k, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Bipolar active arc from 0 dB (12 o'clock) to current angle
            if (std::abs (ang) > 0.1f)
            {
                const float valRad = ang * static_cast<float> (kPi / 180.0);
                juce::Path activeArc;
                activeArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, std::min (0.0f, valRad), std::max (0.0f, valRad), true);
                g.setColour (accentCol);
                g.strokePath (activeArc, juce::PathStrokeType (4.8f * k, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Drop shadow below bevel
            {
                const float sr = 49.0f * k;
                juce::ColourGradient shGrad (shadeCol.withAlpha (0.82f), cx, cy + 6.0f * k,
                                             shadeCol.withAlpha (0.0f), cx + sr, cy + 6.0f * k, true);
                g.setGradientFill (shGrad);
                g.fillEllipse (cx - sr, cy + 6.0f * k - sr, sr * 2.0f, sr * 2.0f);
            }

            // Machined metallic bevel ring (r = 43)
            {
                const float br = 43.0f * k;
                juce::ColourGradient steel (dialBase.interpolatedWith (colour::text, 0.58f), cx, cy - br,
                                            dialBase.interpolatedWith (colour::text, 0.28f), cx, cy + br, false);
                steel.addColour (0.35, dialBase.interpolatedWith (colour::text, 0.22f));
                steel.addColour (0.68, dialBase.interpolatedWith (shadeCol, 0.60f));
                g.setGradientFill (steel);
                g.fillEllipse (cx - br, cy - br, br * 2.0f, br * 2.0f);
                g.setColour (shadeCol.withAlpha (0.9f));
                g.drawEllipse (cx - br, cy - br, br * 2.0f, br * 2.0f, 1.4f * vt.s);
            }

            // Brushed crown face (r = 39)
            {
                const float cr = 39.0f * k;
                juce::ColourGradient crown (dialBase.interpolatedWith (colour::text, 0.16f), cx - cr * 0.12f, cy - cr * 0.44f,
                                            dialBase.interpolatedWith (shadeCol, 0.68f), cx + cr * 0.9f, cy + cr * 0.9f, true);
                crown.addColour (0.5, dialBase.interpolatedWith (colour::text, 0.04f));
                g.setGradientFill (crown);
                g.fillEllipse (cx - cr, cy - cr, cr * 2.0f, cr * 2.0f);
                g.setColour (dialBase.interpolatedWith (shadeCol, 0.40f));
                g.drawEllipse (cx - cr, cy - cr, cr * 2.0f, cr * 2.0f, 1.3f * vt.s);
            }

            // Fine radial knurling texture (r 39.6..41.6)
            for (int deg = 0; deg < 360; deg += 4)
            {
                const auto p1 = polarPt (cx, cy, 39.6f * k, static_cast<float> (deg));
                const auto p2 = polarPt (cx, cy, 41.6f * k, static_cast<float> (deg));
                g.setColour (dialBase.interpolatedWith (colour::text, deg % 8 == 0 ? 0.26f : 0.08f));
                g.drawLine (p1.x, p1.y, p2.x, p2.y, 0.75f * vt.s);
            }

            // Top specular highlight arc (r = 36) & inner face ring (r = 31)
            {
                juce::Path sheen;
                const float shR = 36.0f * k;
                sheen.addCentredArc (cx, cy, shR, shR, 0.0f, -60.0f * static_cast<float> (kPi / 180.0),
                                     60.0f * static_cast<float> (kPi / 180.0), true);
                g.setColour (dialBase.interpolatedWith (colour::text, 0.28f));
                g.strokePath (sheen, juce::PathStrokeType (0.8f * k));

                const float ir = 31.0f * k;
                g.setColour (dialBase.interpolatedWith (colour::text, 0.12f));
                g.drawEllipse (cx - ir, cy - ir, ir * 2.0f, ir * 2.0f, 0.75f * k);
            }

            // Rotating pointer bar (r 24..36) and outer arc indicator dot (r 49)
            {
                const auto pIn = polarPt (cx, cy, 24.0f * k, ang);
                const auto pOut = polarPt (cx, cy, 36.0f * k, ang);
                g.setColour (accentCol);
                juce::Path ptr;
                ptr.startNewSubPath (pIn);
                ptr.lineTo (pOut);
                g.strokePath (ptr, juce::PathStrokeType (3.6f * k, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

                const auto dot = polarPt (cx, cy, arcR, ang);
                const float rOuter = 3.9f * k;
                const float rInner = 1.7f * k;
                g.setColour (accentCol);
                g.fillEllipse (dot.x - rOuter, dot.y - rOuter, rOuter * 2.0f, rOuter * 2.0f);
                g.setColour (colour::onAccent);
                g.fillEllipse (dot.x - rInner, dot.y - rInner, rInner * 2.0f, rInner * 2.0f);
            }

            // Upright "Gain" label centered on the knob face (NEVER rotates)
            g.setColour (ensureContrastAgainst (colour::text, dialBase, 4.5));
            g.setFont (font (std::clamp (17.0f * vt.s, 9.0f, 34.0f), Weight::semibold));
            const float lw = 64.0f * k;
            const float lh = 26.0f * k;
            g.drawText ("Gain", juce::Rectangle<float> (cx - lw * 0.5f, cy - lh * 0.5f, lw, lh), juce::Justification::centred);

            if (hasKeyboardFocus (false))
            {
                const float fr = 58.0f * k;
                g.setColour (colour::accent);
                g.drawEllipse (cx - fr, cy - fr, fr * 2.0f, fr * 2.0f, 1.8f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.openOverlay (OverlayKind::numericEntry, eq::outputIndex);
                return;
            }
            grabKeyboardFocus();
            dragging = true;
            gestureOpen = false;
            dragStartY = e.position.y;
            dragStartDb = owner.cachedParams[static_cast<size_t> (eq::outputIndex)];
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float dy = dragStartY - e.position.y;
            if (! gestureOpen && std::abs (dy) < 1.5f)
                return;
            if (! gestureOpen)
            {
                owner.studio.checkpoint();
                owner.beginAutomationGesture (eq::outputIndex);
                gestureOpen = true;
            }
            const float s = std::max (0.5f, owner.currentScale());
            const float fine = e.mods.isShiftDown() ? 0.18f : 1.0f;
            // 50 logical pixels = 6 dB (0.12 dB per logical px)
            const float nextDb = std::clamp (std::round ((dragStartDb + (dy / s) * 0.12f * fine) * 10.0f) / 10.0f, -18.0f, 18.0f);
            owner.writeParam (eq::outputIndex, nextDb, false);
        }

        void mouseUp (const juce::MouseEvent&) override { closeGesture(); }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            closeGesture();
            owner.resetOutputGain (true);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (std::abs (w.deltaY) < 1.0e-4f)
                return;
            owner.stepParamByKey (eq::outputIndex, w.deltaY > 0.0f ? 1 : -1, e.mods.isShiftDown());
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const bool fine = k.getModifiers().isShiftDown();
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                owner.stepParamByKey (eq::outputIndex, 1, fine);
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.stepParamByKey (eq::outputIndex, -1, fine);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.resetOutputGain (true);
                return true;
            }
            if (k == juce::KeyPress::returnKey)
            {
                owner.openOverlay (OverlayKind::numericEntry, eq::outputIndex);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { closeGesture(); repaint(); }

        void closeGesture()
        {
            if (gestureOpen)
            {
                owner.endAutomationGesture (eq::outputIndex);
                gestureOpen = false;
            }
            dragging = false;
        }

        StudioEqView& owner;
        bool dragging = false;
        bool gestureOpen = false;
        float dragStartY = 0.0f;
        float dragStartDb = 0.0f;
    };

    struct StudioEqView::GainReadoutButton final : public juce::Button
    {
        explicit GainReadoutButton (StudioEqView& o) : juce::Button ("Enter output gain"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Output Gain dB value");
            setTooltip ("Click or press Enter to type exact Output Gain in dB (-18 to +18 dB)");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = 6.0f * s;
            g.setColour (down ? colour::controlDown : colour::canvas);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent
                                                  : (highlighted ? owner.cardStrokeColour() : owner.cardHairlineColour()));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const float db = owner.cachedParams[static_cast<size_t> (eq::outputIndex)];
            const auto col = owner.bypassed ? colour::textDim : ensureContrastAgainst (colour::accent, colour::canvas, 4.5);
            g.setColour (col);
            g.setFont (monoFont (std::clamp (14.5f * s, 8.5f, 26.0f)));
            g.drawText (StudioEqView::formatSignedDb (db, 1), r.reduced (3.0f, 0.0f), juce::Justification::centred, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        StudioEqView& owner;
    };

    // =========================================================================
    // Amount Horizontal Slider (Right Wing) & Band Field Pills (Left Wing)
    // =========================================================================
    struct StudioEqView::AmountSliderControl final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit AmountSliderControl (StudioEqView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            setTitle ("EQ Amount");
            setTooltip ("Amount (0% to 200%, unity at 100%). Drag horizontally, double-click or Home for 100%.");
        }

        ~AmountSliderControl() override { closeGesture(); }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float cy = r.getCentreY();
            const float pad = 6.5f * s;
            const float x0 = r.getX() + pad;
            const float x1 = r.getRight() - pad;
            const float w = std::max (1.0f, x1 - x0);
            const float pct = std::clamp (owner.cachedParams[static_cast<size_t> (eq::amountIndex)], 0.0f, 200.0f);
            const float thumbX = x0 + w * (pct / 200.0f);
            const float midX = x0 + w * 0.5f;

            // Track
            g.setColour (colour::lineStrong);
            g.fillRoundedRectangle (x0, cy - 2.5f * s, w, 5.0f * s, 2.5f * s);
            // Active fill
            g.setColour (owner.bypassed ? colour::textDim : colour::accent);
            g.fillRoundedRectangle (x0, cy - 2.0f * s, std::max (0.0f, thumbX - x0), 4.0f * s, 2.0f * s);
            // Unity 100% tick
            g.setColour (colour::textDim);
            g.drawLine (midX, cy - 7.0f * s, midX, cy + 7.0f * s, std::max (1.0f, 1.2f * s));
            // Thumb
            const float tr = 6.4f * s;
            g.setColour (colour::text);
            g.fillEllipse (thumbX - tr, cy - tr, tr * 2.0f, tr * 2.0f);
            g.setColour (colour::panel);
            g.drawEllipse (thumbX - tr, cy - tr, tr * 2.0f, tr * 2.0f, 1.5f * s);

            if (hasKeyboardFocus (false))
                drawFocusRing (g, r.reduced (0.5f), 4.0f * s);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.openOverlay (OverlayKind::numericEntry, eq::amountIndex);
                return;
            }
            grabKeyboardFocus();
            dragging = true;
            gestureOpen = false;
            moved = false;
            dragStartX = e.position.x;
            dragStartPct = owner.cachedParams[static_cast<size_t> (eq::amountIndex)];
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float dx = e.position.x - dragStartX;
            if (! gestureOpen && std::abs (dx) < 1.5f)
                return;
            if (! gestureOpen)
            {
                owner.studio.checkpoint();
                owner.beginAutomationGesture (eq::amountIndex);
                gestureOpen = true;
                moved = true;
            }
            const float s = std::max (0.5f, owner.currentScale());
            const float fine = e.mods.isShiftDown() ? 0.2f : 1.0f;
            const float next = std::clamp (std::round (dragStartPct + (dx / std::max (1.0f, 297.0f * s)) * 200.0f * fine), 0.0f, 200.0f);
            owner.writeParam (eq::amountIndex, next, false);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (dragging && ! moved)
            {
                const float s = owner.currentScale();
                const float pad = 6.5f * s;
                const float w = std::max (1.0f, static_cast<float> (getWidth()) - 2.0f * pad);
                const float next = std::clamp (std::round (((e.position.x - pad) / w) * 200.0f), 0.0f, 200.0f);
                owner.setAmountPercent (next, true);
            }
            closeGesture();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            closeGesture();
            owner.setAmountPercent (100.0f, true);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (std::abs (w.deltaY) < 1.0e-4f)
                return;
            owner.stepParamByKey (eq::amountIndex, w.deltaY > 0.0f ? 1 : -1, e.mods.isShiftDown());
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const bool fine = k.getModifiers().isShiftDown();
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                owner.stepParamByKey (eq::amountIndex, 1, fine);
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.stepParamByKey (eq::amountIndex, -1, fine);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.setAmountPercent (100.0f, true);
                return true;
            }
            if (k == juce::KeyPress::returnKey)
            {
                owner.openOverlay (OverlayKind::numericEntry, eq::amountIndex);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { closeGesture(); repaint(); }

        void closeGesture()
        {
            if (gestureOpen)
            {
                owner.endAutomationGesture (eq::amountIndex);
                gestureOpen = false;
            }
            dragging = false;
            moved = false;
        }

        StudioEqView& owner;
        bool dragging = false;
        bool gestureOpen = false;
        bool moved = false;
        float dragStartX = 0.0f;
        float dragStartPct = 100.0f;
    };

    struct StudioEqView::BandFieldPill final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit BandFieldPill (StudioEqView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        }

        ~BandFieldPill() override { closeGesture(); }

        void configure (const juce::String& lbl, int pIdx, juce::Colour accent)
        {
            fieldLabel = lbl;
            paramIndex = pIdx;
            valueColour = accent;
            setTitle (lbl);
            setTooltip (lbl + ": drag vertically (Shift: fine), wheel, arrows, or click to type exact value");
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            if (paramIndex < 0)
                return;
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = 6.0f * s;
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent
                                                  : (hovering ? owner.cardStrokeColour() : owner.cardHairlineColour()));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const float val = owner.value (paramIndex);
            const auto txt = StudioEqView::formatParamValue (paramIndex, val);
            const float fSz = std::clamp ((txt.length() > 9 ? 11.6f : 12.8f) * s, 7.5f, 22.0f);
            g.setColour (ensureContrastAgainst (valueColour, colour::canvas, 4.5));
            g.setFont (monoFont (fSz));
            g.drawText (txt, r.reduced (3.0f, 0.0f), juce::Justification::centred, true);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (paramIndex < 0)
                return;
            if (e.mods.isPopupMenu())
            {
                owner.openOverlay (OverlayKind::numericEntry, paramIndex);
                return;
            }
            grabKeyboardFocus();
            dragging = true;
            moved = false;
            gestureOpen = false;
            dragStartY = e.position.y;
            dragStartVal = owner.value (paramIndex);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging || paramIndex < 0)
                return;
            const float dy = dragStartY - e.position.y;
            if (! gestureOpen && std::abs (dy) < 2.0f)
                return;
            if (! gestureOpen)
            {
                owner.studio.checkpoint();
                owner.beginAutomationGesture (paramIndex);
                gestureOpen = true;
                moved = true;
                if (owner.selected >= 0 && owner.selected < static_cast<int> (owner.visible.size()))
                    owner.retainedSlot = owner.visible[static_cast<size_t> (owner.selected)];
            }
            const auto& spec = eq::specs()[static_cast<size_t> (paramIndex)];
            const float s = std::max (0.5f, owner.currentScale());
            const float fine = e.mods.isShiftDown() ? 0.18f : 1.0f;
            float next = dragStartVal;
            if (isChoiceParam (spec))
                next = std::round (dragStartVal + (dy / (22.0f * s)));
            else if (spec.logarithmic && spec.min > 0.0f)
                next = dragStartVal * std::pow (spec.max / spec.min, (dy * fine) / (300.0f * s));
            else
                next = dragStartVal + (dy * fine / s) * 0.1f;
            owner.writeParam (paramIndex, std::clamp (next, spec.min, spec.max), false);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            const bool clicked = dragging && ! moved;
            closeGesture();
            if (clicked && paramIndex >= 0)
                owner.openOverlay (OverlayKind::numericEntry, paramIndex);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (paramIndex < 0 || std::abs (w.deltaY) < 1.0e-4f)
                return;
            if (owner.selected >= 0 && owner.selected < static_cast<int> (owner.visible.size()))
                owner.retainedSlot = owner.visible[static_cast<size_t> (owner.selected)];
            owner.stepParamByKey (paramIndex, w.deltaY > 0.0f ? 1 : -1, e.mods.isShiftDown());
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (paramIndex < 0)
                return false;
            const bool fine = k.getModifiers().isShiftDown();
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                if (owner.selected >= 0 && owner.selected < static_cast<int> (owner.visible.size()))
                    owner.retainedSlot = owner.visible[static_cast<size_t> (owner.selected)];
                owner.stepParamByKey (paramIndex, 1, fine);
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                if (owner.selected >= 0 && owner.selected < static_cast<int> (owner.visible.size()))
                    owner.retainedSlot = owner.visible[static_cast<size_t> (owner.selected)];
                owner.stepParamByKey (paramIndex, -1, fine);
                return true;
            }
            if (k == juce::KeyPress::returnKey)
            {
                owner.openOverlay (OverlayKind::numericEntry, paramIndex);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { closeGesture(); repaint(); }

        void closeGesture()
        {
            if (gestureOpen && paramIndex >= 0)
            {
                owner.endAutomationGesture (paramIndex);
                gestureOpen = false;
            }
            dragging = false;
            moved = false;
        }

        StudioEqView& owner;
        juce::String fieldLabel;
        int paramIndex = -1;
        juce::Colour valueColour;
        bool hovering = false;
        bool dragging = false;
        bool moved = false;
        bool gestureOpen = false;
        float dragStartY = 0.0f;
        float dragStartVal = 0.0f;
    };

    // =========================================================================
    // Footer Buttons & Resize Grip
    // =========================================================================
    struct StudioEqView::FooterButton final : public juce::Button
    {
        enum class Kind { controls, init, save, del, help, look, undo, redo, zoom };

        FooterButton (StudioEqView& o, Kind k, const juce::String& name)
            : juce::Button (name), owner (o), kind (k)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (name);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float rad = 6.0f * s;

            if (kind == Kind::controls)
            {
                const bool open = (owner.activeOverlay == OverlayKind::controlsDrawer);
                g.setColour (open ? colour::accent : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control));
                g.fillRoundedRectangle (r.reduced (0.5f), rad);
                g.setColour (hasKeyboardFocus (false) ? colour::accent : (open ? colour::accent : owner.cardStrokeColour()));
                g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

                const auto fg = open ? colour::onAccent : colour::text;
                const auto icCol = open ? colour::onAccent : colour::textDim;
                auto inner = r.reduced (std::max (3.0f, 8.0f * s), 1.0f);
                const float ic = std::clamp (14.5f * s, 7.5f, 26.0f);
                drawListDetailsIcon (g, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), icCol, std::max (1.1f, 1.5f * s));
                inner.removeFromLeft (std::max (2.5f, 6.0f * s));
                g.setColour (fg);
                g.setFont (font (std::clamp (12.0f * s, 6.8f, 23.0f), Weight::semibold));
                g.drawFittedText ("Controls " + utf8Middot() + " 98", inner.toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
                return;
            }

            if (isEnabled() && (highlighted || down))
            {
                g.setColour ((down ? colour::controlDown : colour::controlHover).withAlpha (0.55f));
                g.fillRoundedRectangle (r.reduced (1.0f), rad);
            }
            if (hasKeyboardFocus (false))
                drawFocusRing (g, r.reduced (0.5f), rad);

            const float fSz = std::clamp (12.0f * s, 6.8f, 23.0f);
            if (kind == Kind::init)
            {
                g.setColour (colour::text);
                g.setFont (font (fSz, Weight::semibold));
                g.drawFittedText ("Init", r.toNearestInt(), juce::Justification::centred, 1, 0.75f);
            }
            else if (kind == Kind::save)
            {
                auto inner = r.reduced (std::max (2.0f, 5.0f * s), 0.0f);
                const float ic = std::clamp (14.5f * s, 7.5f, 26.0f);
                drawFloppySaveIcon (g, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), colour::textDim, std::max (1.0f, 1.45f * s));
                inner.removeFromLeft (std::max (2.0f, 5.0f * s));
                g.setColour (colour::text);
                g.setFont (font (fSz, Weight::semibold));
                g.drawFittedText ("Save", inner.toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
            }
            else if (kind == Kind::del)
            {
                const auto col = isEnabled() ? colour::text : colour::panel.interpolatedWith (colour::text, 0.45f);
                g.setColour (col);
                g.setFont (font (fSz, Weight::medium));
                g.drawFittedText ("Delete", r.toNearestInt(), juce::Justification::centred, 1, 0.72f);
            }
            else if (kind == Kind::help)
            {
                auto inner = r.reduced (std::max (2.0f, 5.0f * s), 0.0f);
                const float ic = std::clamp (15.0f * s, 7.5f, 26.0f);
                drawInfoCircleIcon (g, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), colour::textDim, std::max (1.0f, 1.55f * s));
                inner.removeFromLeft (std::max (2.0f, 5.0f * s));
                g.setColour (colour::textDim);
                g.setFont (font (fSz, Weight::semibold));
                g.drawFittedText ("Help", inner.toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
            }
            else if (kind == Kind::look)
            {
                auto inner = r.reduced (std::max (2.0f, 5.0f * s), 0.0f);
                const float ic = std::clamp (17.0f * s, 8.5f, 30.0f);
                tabler::draw (g, tabler::Icon::palette, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), colour::textDim, 1.7f);
                inner.removeFromLeft (std::max (3.0f, 6.0f * s));
                g.setColour (colour::textDim);
                g.setFont (font (fSz, Weight::medium));
                g.drawText (currentLook().name, inner, juce::Justification::centredLeft, true);
            }
            else if (kind == Kind::undo || kind == Kind::redo)
            {
                const auto col = isEnabled() ? colour::textDim : colour::panel.interpolatedWith (colour::text, 0.28f);
                const float ic = std::clamp (19.0f * s, 9.5f, 34.0f);
                drawCurvedUndoRedoIcon (g, r.withSizeKeepingCentre (ic, ic), kind == Kind::redo, col, std::max (1.2f, 1.7f * s));
            }
            else if (kind == Kind::zoom)
            {
                auto inner = r.reduced (std::max (2.0f, 4.0f * s), 0.0f);
                const float ic = std::clamp (17.0f * s, 8.5f, 30.0f);
                tabler::draw (g, tabler::Icon::zoomIn, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), colour::textDim, 1.7f);
                const auto chevBox = inner.removeFromRight (std::max (8.0f, 15.0f * s));
                drawChevronDown (g, chevBox, colour::textDim, std::max (1.1f, 1.6f * s));
                g.setColour (colour::text);
                g.setFont (font (std::clamp (12.5f * s, 7.0f, 24.0f), Weight::semibold));
                g.drawFittedText (juce::String (juce::roundToInt (owner.currentScale() * 100.0f)) + "%",
                                  inner.toNearestInt(), juce::Justification::centred, 1, 0.72f);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        StudioEqView& owner;
        Kind kind;
    };

    struct StudioEqView::ResizeGrip final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeGrip (StudioEqView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Resize editor (50% to 200%)");
            setTooltip ("Drag to resize (50% - 200%). Double-click or press Enter for 100%. Right-click for zoom menu.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float ic = std::clamp (18.0f * s, 10.0f, 34.0f);
            tabler::draw (g, tabler::Icon::resizeCorner, r.withSizeKeepingCentre (ic, ic),
                          hovering || dragging || hasKeyboardFocus (false) ? colour::accent : colour::textDim, 1.8f);
            if (hasKeyboardFocus (false))
                drawFocusRing (g, r.reduced (1.0f), 4.0f * s);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showZoomMenu (e.getScreenPosition());
                return;
            }
            dragging = true;
            startScale = owner.currentScale();
            startScreen = e.getScreenPosition();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const auto delta = e.getScreenPosition() - startScreen;
            const float dx = static_cast<float> (delta.x) / static_cast<float> (baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (baseHeight);
            const float next = clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
            if (owner.onScaleRequested)
                owner.onScaleRequested (next);
        }

        void mouseUp (const juce::MouseEvent&) override { dragging = false; repaint(); }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (owner.onScaleRequested)
                owner.onScaleRequested (defaultScale);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (owner.onScaleRequested)
                    owner.onScaleRequested (defaultScale);
                return true;
            }
            return false;
        }

        StudioEqView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================
    // Bounded Owner-Contained Non-Modal Overlays (NEVER native DialogWindow)
    // =========================================================================
    struct StudioEqView::OwnerOverlay final : public juce::Component,
                                              private juce::Timer
    {
        struct ScrollContent final : public juce::Component
        {
            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::raised);
                if (customPaint)
                    customPaint (g, getLocalBounds());
            }
            std::function<void (juce::Graphics&, juce::Rectangle<int>)> customPaint;
        };

        struct ParamControlRow final : public juce::Component
        {
            ParamControlRow (StudioEqView& o, int idx, const juce::String& labelOverride = {})
                : owner (o), paramIdx (idx)
            {
                const auto& sp = eq::specs()[static_cast<size_t> (idx)];
                rowLabel = labelOverride.isNotEmpty() ? labelOverride : juce::String (sp.name);
                if (isChoiceParam (sp))
                {
                    choiceBox = std::make_unique<juce::ComboBox>();
                    const auto labels = choiceLabelsFor (sp);
                    for (int i = 0; i < labels.size(); ++i)
                        choiceBox->addItem (labels[i], i + 1);
                    choiceBox->setTitle (rowLabel);
                    choiceBox->onChange = [this]
                    {
                        const int sel = choiceBox->getSelectedId();
                        if (sel > 0)
                            owner.writeParam (paramIdx, static_cast<float> (sel - 1), true);
                    };
                    addAndMakeVisible (*choiceBox);
                }
                else
                {
                    slider = std::make_unique<juce::Slider> (juce::Slider::LinearHorizontal, juce::Slider::NoTextBox);
                    slider->setRange (static_cast<double> (sp.min), static_cast<double> (sp.max), 0.0);
                    slider->setDoubleClickReturnValue (true, static_cast<double> (sp.defaultValue));
                    if (sp.logarithmic && sp.min > 0.0f)
                        slider->setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (sp.min) * static_cast<double> (sp.max)));
                    slider->setTitle (rowLabel);
                    slider->onDragStart = [this]
                    {
                        owner.studio.checkpoint();
                        owner.beginAutomationGesture (paramIdx);
                    };
                    slider->onDragEnd = [this] { owner.endAutomationGesture (paramIdx); };
                    slider->onValueChange = [this]
                    {
                        owner.writeParam (paramIdx, static_cast<float> (slider->getValue()), false);
                        repaint();
                    };
                    addAndMakeVisible (*slider);
                }
                syncValue();
            }

            void syncValue()
            {
                const float v = owner.value (paramIdx);
                if (choiceBox != nullptr)
                    choiceBox->setSelectedId (juce::roundToInt (v) + 1, juce::dontSendNotification);
                if (slider != nullptr && ! slider->isMouseButtonDown())
                    slider->setValue (static_cast<double> (v), juce::dontSendNotification);
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds();
                g.setColour (colour::hairline);
                g.fillRect (r.getX(), r.getBottom() - 1, r.getWidth(), 1);
                auto left = r.removeFromLeft (170);
                g.setColour (colour::text);
                g.setFont (font (12.0f, Weight::medium));
                g.drawText (rowLabel, left.reduced (4, 0), juce::Justification::centredLeft, true);
                if (slider != nullptr)
                {
                    auto right = r.removeFromRight (102);
                    g.setColour (colour::accent);
                    g.setFont (monoFont (11.6f));
                    g.drawText (StudioEqView::formatParamValue (paramIdx, owner.value (paramIdx)),
                                right.reduced (8, 0), juce::Justification::centredRight, true);
                }
            }

            void resized() override
            {
                auto r = getLocalBounds();
                r.removeFromLeft (174);
                if (choiceBox != nullptr)
                    choiceBox->setBounds (r.reduced (6, 3));
                else if (slider != nullptr)
                {
                    r.removeFromRight (106);
                    slider->setBounds (r.reduced (4, 4));
                }
            }

            StudioEqView& owner;
            int paramIdx = 0;
            juce::String rowLabel;
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::ComboBox> choiceBox;
        };

        struct PresetCardGrid final : public juce::Component
        {
            explicit PresetCardGrid (OwnerOverlay& ov) : overlay (ov)
            {
                setWantsKeyboardFocus (true);
            }

            [[nodiscard]] int columnsForWidth (int w) const noexcept
            {
                if (w >= 610)
                    return 3;
                if (w >= 380)
                    return 2;
                return 1;
            }

            [[nodiscard]] juce::Rectangle<int> cardBounds (int shownIdx) const noexcept
            {
                const int cols = columnsForWidth (getWidth());
                const int gap = 9;
                const int pad = 6;
                const int cardW = std::max (120, (getWidth() - 2 * pad - (cols - 1) * gap) / cols);
                const int cardH = 114;
                const int row = shownIdx / cols;
                const int col = shownIdx % cols;
                return { pad + col * (cardW + gap), pad + row * (cardH + gap), cardW, cardH };
            }

            [[nodiscard]] int requiredHeight (int w) const noexcept
            {
                const int count = static_cast<int> (overlay.presetShown.size());
                if (count <= 0)
                    return 80;
                const int cols = columnsForWidth (w);
                const int rows = (count + cols - 1) / cols;
                return 12 + rows * 114 + std::max (0, rows - 1) * 9;
            }

            [[nodiscard]] int cardAt (juce::Point<int> pt) const noexcept
            {
                for (int i = 0; i < static_cast<int> (overlay.presetShown.size()); ++i)
                    if (cardBounds (i).contains (pt))
                        return i;
                return -1;
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::raised);
                if (overlay.presetShown.empty())
                {
                    g.setColour (colour::textDim);
                    g.setFont (font (13.0f, Weight::medium));
                    const juce::String msg = (overlay.selectedGroup == static_cast<int> (overlay.groupNames.size()) - 1
                                              && overlay.searchEditor != nullptr && overlay.searchEditor->getText().trim().isEmpty())
                        ? "No presets of your own yet. Set the EQ up, then click Save as preset."
                        : "No matching presets.";
                    g.drawFittedText (msg, getLocalBounds().reduced (16), juce::Justification::centred, 3);
                    return;
                }

                const auto& curBank = overlay.owner.banks[static_cast<size_t> (overlay.owner.activeBank)];
                for (int i = 0; i < static_cast<int> (overlay.presetShown.size()); ++i)
                {
                    const int catIdx = overlay.presetShown[static_cast<size_t> (i)];
                    const auto& entry = overlay.owner.presetCatalog[static_cast<size_t> (catIdx)];
                    const auto b = cardBounds (i);
                    const bool hover = (i == overlay.hoveredShownIdx);
                    const bool used = (! entry.isInit && curBank.presetName == entry.name
                                       && curBank.isUserPreset == (! entry.isFactory));

                    const auto bf = b.toFloat();
                    g.setColour (hover ? colour::controlHover : colour::control);
                    g.fillRoundedRectangle (bf, 7.0f);
                    g.setColour (used ? colour::accent : (hover ? colour::accent.withAlpha (0.8f) : overlay.owner.cardHairlineColour()));
                    g.drawRoundedRectangle (bf.reduced (0.5f), 7.0f, (used || hover) ? 1.5f : 1.0f);

                    auto inner = b.reduced (10, 8);
                    auto top = inner.removeFromTop (18);
                    if (used)
                    {
                        auto chip = top.removeFromRight (52).withSizeKeepingCentre (52, 16).toFloat();
                        g.setColour (colour::accentSoft);
                        g.fillRoundedRectangle (chip, 7.0f);
                        g.setColour (ensureContrastAgainst (colour::accent, colour::control, 3.8));
                        g.setFont (font (10.5f, Weight::semibold));
                        g.drawText ("In use", chip, juce::Justification::centred);
                    }
                    g.setColour (colour::text);
                    g.setFont (font (13.0f, Weight::semibold));
                    g.drawFittedText (entry.name, top, juce::Justification::centredLeft, 1, 0.7f);   // long names end in the part that matters

                    g.setColour (colour::textDim);
                    g.setFont (font (10.8f, Weight::regular));
                    g.drawText (entry.group, inner.removeFromTop (14), juce::Justification::centredLeft, true);

                    // Miniature EQ response curve on dark plot backing
                    auto plot = inner.removeFromTop (40).toFloat().reduced (0.0f, 2.0f);
                    g.setColour (overlay.owner.plotScreenTopColour());
                    g.fillRoundedRectangle (plot, 4.5f);
                    const float midY = plot.getCentreY();
                    g.setColour (overlay.owner.plotZeroLineColour().withAlpha (0.55f));
                    g.drawHorizontalLine (juce::roundToInt (midY), plot.getX() + 1.0f, plot.getRight() - 1.0f);
                    {
                        juce::Path curve, fill;
                        constexpr float thumbRange = 5.5f;
                        const size_t nPts = entry.thumbDb.size();
                        for (size_t k = 0; k < nPts; ++k)
                        {
                            const float t = static_cast<float> (k) / static_cast<float> (nPts - 1);
                            const float db = std::clamp (entry.thumbDb[k], -thumbRange, thumbRange);
                            const float x = plot.getX() + t * plot.getWidth();
                            const float y = midY - (db / thumbRange) * (plot.getHeight() * 0.45f);
                            if (k == 0)
                            {
                                curve.startNewSubPath (x, y);
                                fill.startNewSubPath (x, midY);
                            }
                            else
                            {
                                curve.lineTo (x, y);
                            }
                            fill.lineTo (x, y);
                        }
                        fill.lineTo (plot.getRight(), midY);
                        fill.closeSubPath();
                        const auto curveCol = overlay.owner.plotCurveAccentColour();
                        g.setColour (curveCol.withAlpha (0.16f));
                        g.fillPath (fill);
                        g.setColour (curveCol);
                        g.strokePath (curve, juce::PathStrokeType (1.5f));
                        if (entry.thumbHasDynamic)
                        {
                            const float t = static_cast<float> (std::log10 (std::clamp (static_cast<double> (entry.thumbDynHz), kLowHz, kHighHz) / kLowHz) / 3.0);
                            const float dx = plot.getX() + t * plot.getWidth();
                            juce::Path tri;
                            tri.addTriangle (dx, midY - 4.5f, dx - 3.5f, midY + 3.0f, dx + 3.5f, midY + 3.0f);
                            g.setColour (colour::warning);
                            g.fillPath (tri);
                        }
                    }

                    inner.removeFromTop (2);
                    g.setColour (colour::textDim);
                    g.setFont (font (10.8f, Weight::regular));
                    g.drawFittedText (entry.description.isNotEmpty() ? entry.description : juce::String ("Your saved settings."),
                                      inner, juce::Justification::topLeft, 2);
                }
            }

            void mouseMove (const juce::MouseEvent& e) override
            {
                const int idx = cardAt (e.getPosition());
                if (idx != overlay.hoveredShownIdx)
                {
                    overlay.hoveredShownIdx = idx;
                    overlay.scheduleHoverPreview (idx);
                    repaint();
                }
            }

            void mouseExit (const juce::MouseEvent&) override
            {
                overlay.hoveredShownIdx = -1;
                overlay.cancelHoverPreview();
                repaint();
            }

            void mouseDown (const juce::MouseEvent& e) override
            {
                grabKeyboardFocus();
                const int idx = cardAt (e.getPosition());
                if (idx >= 0)
                    overlay.commitPresetShown (idx);
            }

            bool keyPressed (const juce::KeyPress& k) override
            {
                const int count = static_cast<int> (overlay.presetShown.size());
                if (count <= 0)
                    return false;
                const int cols = columnsForWidth (getWidth());
                int next = overlay.hoveredShownIdx;
                if (k == juce::KeyPress::rightKey) next = std::min (count - 1, next < 0 ? 0 : next + 1);
                else if (k == juce::KeyPress::leftKey) next = std::max (0, next < 0 ? 0 : next - 1);
                else if (k == juce::KeyPress::downKey) next = std::min (count - 1, next < 0 ? 0 : next + cols);
                else if (k == juce::KeyPress::upKey) next = std::max (0, next < 0 ? 0 : next - cols);
                else if (k == juce::KeyPress::returnKey && overlay.hoveredShownIdx >= 0)
                {
                    overlay.commitPresetShown (overlay.hoveredShownIdx);
                    return true;
                }
                else
                    return false;

                if (next != overlay.hoveredShownIdx)
                {
                    overlay.hoveredShownIdx = next;
                    overlay.scheduleHoverPreview (next);
                    const auto b = cardBounds (next);
                    overlay.viewport.setViewPosition (0, std::max (0, b.getY() - 20));
                    repaint();
                }
                return true;
            }

            OwnerOverlay& overlay;
        };

        explicit OwnerOverlay (StudioEqView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setOpaque (false);

            closeBtn.setButtonText ("Close");
            closeBtn.setTitle ("Close panel (Esc)");
            closeBtn.setTooltip ("Close (Esc)");
            closeBtn.onClick = [this] { owner.closeOverlay(); };
            addAndMakeVisible (closeBtn);

            viewport.setScrollBarsShown (true, false);
            viewport.setViewedComponent (&content, false);
            addAndMakeVisible (viewport);

            groupNames.push_back ("All");
            for (const auto& g : eq::presetGroups())
                groupNames.push_back (juce::String::fromUTF8 (g.c_str()));
            groupNames.push_back ("Yours");
        }

        ~OwnerOverlay() override
        {
            stopTimer();
            cancelHoverPreview();
            viewport.setViewedComponent (nullptr, false);
        }

        void timerCallback() override
        {
            stopTimer();
            if (pendingHoverShownIdx >= 0 && owner.hearOnHoverPref && currentKind == OverlayKind::presetBrowser)
                applyHoverPreviewImmediate (pendingHoverShownIdx);
        }

        void scheduleHoverPreview (int shownIdx)
        {
            stopTimer();
            pendingHoverShownIdx = shownIdx;
            if (shownIdx < 0 || ! owner.hearOnHoverPref)
            {
                cancelHoverPreview();
                return;
            }
            startTimer (150);
        }

        void applyHoverPreviewImmediate (int shownIdx)
        {
            if (shownIdx < 0 || shownIdx >= static_cast<int> (presetShown.size()))
            {
                cancelHoverPreview();
                return;
            }
            auto* e = owner.effect();
            if (e == nullptr)
                return;
            const int catIdx = presetShown[static_cast<size_t> (shownIdx)];
            if (catIdx < 0 || catIdx >= static_cast<int> (owner.presetCatalog.size()))
                return;
            if (owner.hoverPreviewIndex == catIdx)
                return;

            if (! owner.hoverPreviewBase)
                owner.hoverPreviewBase = e->params;

            const auto& entry = owner.presetCatalog[static_cast<size_t> (catIdx)];
            const auto& sp = eq::specs();
            float keepGain = sp[static_cast<size_t> (eq::outputIndex)].defaultValue;
            if (const auto it = owner.hoverPreviewBase->find ("output"); it != owner.hoverPreviewBase->end())
                keepGain = it->second;

            for (size_t i = 0; i < sp.size() && i < entry.values.size(); ++i)
            {
                float v = entry.values[i];
                if (entry.isFactory && ! entry.isInit && static_cast<int> (i) == eq::outputIndex)
                    v = keepGain;
                e->params[sp[i].id] = v;
            }
            owner.hoverPreviewIndex = catIdx;
            const juce::ScopedValueSetter<bool> guard (owner.internalUpdate, true);
            owner.studio.changed();
            owner.refresh();
        }

        void cancelHoverPreview()
        {
            stopTimer();
            pendingHoverShownIdx = -1;
            if (! owner.hoverPreviewBase)
                return;
            if (auto* e = owner.effect())
                e->params = *owner.hoverPreviewBase;
            owner.hoverPreviewBase.reset();
            owner.hoverPreviewIndex = -1;
            const juce::ScopedValueSetter<bool> guard (owner.internalUpdate, true);
            owner.studio.changed();
            owner.refresh();
        }

        bool commitPresetShown (int shownIdx)
        {
            if (shownIdx < 0 || shownIdx >= static_cast<int> (presetShown.size()))
                return false;
            stopTimer();
            pendingHoverShownIdx = -1;
            const int catIdx = presetShown[static_cast<size_t> (shownIdx)];
            if (catIdx < 0 || catIdx >= static_cast<int> (owner.presetCatalog.size()))
                return false;

            auto before = owner.studio.project();
            if (owner.hoverPreviewBase)
                if (auto* oldFx = before.findEffect (owner.effectId))
                    oldFx->params = *owner.hoverPreviewBase;

            float keepGain = owner.value (eq::outputIndex);
            if (owner.hoverPreviewBase)
            {
                if (const auto it = owner.hoverPreviewBase->find ("output"); it != owner.hoverPreviewBase->end())
                    keepGain = it->second;
            }
            owner.hoverPreviewBase.reset();
            owner.hoverPreviewIndex = -1;

            const auto& entry = owner.presetCatalog[static_cast<size_t> (catIdx)];
            auto* e = owner.effect();
            if (e == nullptr)
                return false;
            const auto& sp = eq::specs();
            for (size_t i = 0; i < sp.size() && i < entry.values.size(); ++i)
            {
                float v = entry.values[i];
                if (entry.isFactory && ! entry.isInit && static_cast<int> (i) == eq::outputIndex)
                    v = keepGain;
                e->params[sp[i].id] = v;
            }

            auto& bank = owner.banks[static_cast<size_t> (owner.activeBank)];
            for (size_t i = 0; i < sp.size() && i < bank.params.size(); ++i)
                bank.params[i] = e->params[sp[i].id];
            bank.presetBaseline = entry.values;
            bank.presetId = entry.id;
            bank.presetName = entry.name;
            bank.isUserPreset = ! entry.isFactory;
            bank.userPresetFile = entry.file;
            bank.initialized = true;
            owner.retainedSlot.reset();
            owner.selected = -1;
            owner.stripOffset = 0;

            {
                const juce::ScopedValueSetter<bool> guard (owner.internalUpdate, true);
                owner.studio.checkpointFrom (std::move (before));
                owner.studio.changed();
            }
            owner.refresh();
            owner.closeOverlay();
            return true;
        }

        void rebuildPresetBrowserList()
        {
            cancelHoverPreview();
            presetShown.clear();
            hoveredShownIdx = -1;
            const juce::String group = (selectedGroup >= 0 && selectedGroup < static_cast<int> (groupNames.size()))
                ? groupNames[static_cast<size_t> (selectedGroup)]
                : juce::String ("All");
            const auto words = searchEditor != nullptr
                ? juce::StringArray::fromTokens (searchEditor->getText().trim(), true)
                : juce::StringArray();

            for (int i = 0; i < static_cast<int> (owner.presetCatalog.size()); ++i)
            {
                const auto& entry = owner.presetCatalog[static_cast<size_t> (i)];
                if (entry.isInit)
                    continue;
                if (group != "All" && entry.group != group)
                    continue;
                bool ok = true;
                for (const auto& w : words)
                    ok = ok && (entry.name.containsIgnoreCase (w) || entry.group.containsIgnoreCase (w) || entry.description.containsIgnoreCase (w));
                if (ok)
                    presetShown.push_back (i);
            }

            for (int i = 0; i < groupButtons.size(); ++i)
                groupButtons[i]->setToggleState (i == selectedGroup, juce::dontSendNotification);

            footerStatus = juce::String (static_cast<int> (presetShown.size()))
                         + (presetShown.size() == 1 ? " preset" : " presets")
                         + (owner.hearOnHoverPref ? " " + utf8Middot() + " Hover to listen. Click to apply."
                                                  : " " + utf8Middot() + " Click a card to apply.");

            if (presetGrid != nullptr)
            {
                const int vw = std::max (200, viewport.getMaximumVisibleWidth());
                presetGrid->setSize (vw, std::max (viewport.getHeight(), presetGrid->requiredHeight (vw)));
                presetGrid->repaint();
            }
            viewport.setViewPosition (0, 0);
            repaint();
        }

        void rebuild (OverlayKind kind, int targetParam)
        {
            stopTimer();
            cancelHoverPreview();
            currentKind = kind;
            target = targetParam;
            viewport.setViewedComponent (&content, false);
            content.removeAllChildren();
            content.customPaint = nullptr;
            presetGrid.reset();
            controlRows.clear();
            actionButtons.clear();
            choiceButtons.clear();
            groupButtons.clear();
            fieldEditors.clear();
            fieldCombos.clear();
            fieldParamIndices.clear();
            fieldIsCombo.clear();
            searchEditor.reset();
            hearHoverBtn.reset();
            saveAsBtn.reset();
            errorText.clear();
            footerStatus.clear();
            sectionHeaders.clear();
            helpStepsCache.clear();

            if (kind == OverlayKind::presetBrowser)
            {
                titleText = "Mr Studio EQ presets";
                selectedGroup = 0;
                searchEditor = std::make_unique<juce::TextEditor>();
                searchEditor->setTextToShowWhenEmpty ("Search presets...", colour::textDim);
                searchEditor->setTitle ("Search presets");
                searchEditor->onTextChange = [this] { rebuildPresetBrowserList(); };
                searchEditor->onEscapeKey = [this] { owner.closeOverlay(); };
                addAndMakeVisible (*searchEditor);

                hearHoverBtn = std::make_unique<juce::TextButton> ("Hear on hover");
                hearHoverBtn->setClickingTogglesState (true);
                hearHoverBtn->setToggleState (owner.hearOnHoverPref, juce::dontSendNotification);
                hearHoverBtn->setTooltip ("Preview presets while hovering without adding undo history (Gain preserved)");
                hearHoverBtn->onClick = [this]
                {
                    owner.hearOnHoverPref = hearHoverBtn->getToggleState();
                    if (! owner.hearOnHoverPref)
                        cancelHoverPreview();
                    rebuildPresetBrowserList();
                };
                addAndMakeVisible (*hearHoverBtn);

                for (int i = 0; i < static_cast<int> (groupNames.size()); ++i)
                {
                    auto* b = groupButtons.add (new juce::TextButton (groupNames[static_cast<size_t> (i)]));
                    b->setClickingTogglesState (false);
                    b->onClick = [this, i]
                    {
                        selectedGroup = i;
                        rebuildPresetBrowserList();
                    };
                    addAndMakeVisible (b);
                }

                saveAsBtn = std::make_unique<juce::TextButton> ("Save as preset" + utf8Ellipsis());
                saveAsBtn->onClick = [this]
                {
                    cancelHoverPreview();
                    owner.openOverlay (OverlayKind::savePreset);
                };
                addAndMakeVisible (*saveAsBtn);

                presetGrid = std::make_unique<PresetCardGrid> (*this);
                viewport.setViewedComponent (presetGrid.get(), false);
                rebuildPresetBrowserList();
            }
            else if (kind == OverlayKind::editBand || kind == OverlayKind::resonanceSettings || kind == OverlayKind::numericEntry)
            {
                std::vector<int> ids;
                if (kind == OverlayKind::resonanceSettings)
                {
                    titleText = "Adaptive resonance";
                    for (int idx = eq::resEnabledIndex; idx <= eq::resListenIndex; ++idx)
                        ids.push_back (idx);
                    footerStatus = "Resonance listen isolates the removed signal when Adaptive resonance is on.";
                }
                else if (kind == OverlayKind::editBand)
                {
                    if (owner.selected >= 0 && owner.selected < static_cast<int> (owner.visible.size()))
                    {
                        const auto& sl = owner.visible[static_cast<size_t> (owner.selected)];
                        titleText = owner.slotShortName (sl) + " " + utf8Middot() + " " + owner.slotClassLabel (sl);
                        ids = owner.editParamIndicesForSlot (sl);
                    }
                    else
                    {
                        titleText = "Edit band";
                    }
                }
                else
                {
                    const auto& sp = eq::specs();
                    if (targetParam == eq::outputIndex)
                        titleText = "Output Gain " + utf8Middot() + " Exact Entry";
                    else if (targetParam >= 0 && static_cast<size_t> (targetParam) < sp.size())
                        titleText = juce::String (sp[static_cast<size_t> (targetParam)].name) + " " + utf8Middot() + " Exact Entry";
                    else
                        titleText = "Exact Entry";
                    if (targetParam >= 0 && static_cast<size_t> (targetParam) < sp.size())
                        ids.push_back (targetParam);
                }

                fieldParamIndices = ids;
                const auto& sp = eq::specs();
                for (int id : ids)
                {
                    const auto& s = sp[static_cast<size_t> (id)];
                    if (isChoiceParam (s))
                    {
                        fieldIsCombo.push_back (true);
                        auto* cb = fieldCombos.add (new juce::ComboBox());
                        const auto labels = choiceLabelsFor (s);
                        for (int k = 0; k < labels.size(); ++k)
                            cb->addItem (labels[k], k + 1);
                        cb->setSelectedId (juce::roundToInt (owner.value (id)) + 1, juce::dontSendNotification);
                        cb->setTitle (s.name);
                        content.addAndMakeVisible (cb);
                    }
                    else
                    {
                        fieldIsCombo.push_back (false);
                        auto* ed = fieldEditors.add (new juce::TextEditor());
                        ed->setTitle (s.name);
                        ed->setText (StudioEqView::formatParamValue (id, owner.value (id)), false);
                        ed->setSelectAllWhenFocused (true);
                        ed->onReturnKey = [this] { commitFormFields(); };
                        ed->onEscapeKey = [this] { owner.closeOverlay(); };
                        content.addAndMakeVisible (ed);
                    }
                }

                auto* defBtn = actionButtons.add (new juce::TextButton ("Defaults"));
                defBtn->onClick = [this] { resetFormToDefaults(); };
                content.addAndMakeVisible (defBtn);
                auto* applyBtn = actionButtons.add (new juce::TextButton ("Apply"));
                applyBtn->onClick = [this] { commitFormFields(); };
                content.addAndMakeVisible (applyBtn);

                content.customPaint = [this] (juce::Graphics& g, juce::Rectangle<int> bounds)
                {
                    const auto& specs = eq::specs();
                    int y = 10;
                    for (size_t i = 0; i < fieldParamIndices.size(); ++i)
                    {
                        const int id = fieldParamIndices[i];
                        const auto& s = specs[static_cast<size_t> (id)];
                        juce::String lbl = (id == eq::outputIndex) ? juce::String ("Gain") : juce::String (s.name);
                        if (s.unit != nullptr && s.unit[0] != '\0')
                            lbl << " (" << s.unit << ")";
                        g.setColour (colour::text);
                        g.setFont (font (12.5f, Weight::medium));
                        g.drawText (lbl, 12, y, 195, 28, juce::Justification::centredLeft, true);
                        y += 34;
                    }
                    if (errorText.isNotEmpty())
                    {
                        g.setColour (colour::danger);
                        g.setFont (font (12.0f, Weight::semibold));
                        g.drawFittedText (errorText, juce::Rectangle<int> (12, y + 4, bounds.getWidth() - 24, 24), juce::Justification::centredLeft, 2);
                    }
                    else if (footerStatus.isNotEmpty())
                    {
                        g.setColour (colour::textDim);
                        g.setFont (font (11.5f, Weight::regular));
                        g.drawFittedText (footerStatus, juce::Rectangle<int> (12, y + 4, bounds.getWidth() - 24, 28), juce::Justification::centredLeft, 2);
                    }
                };
            }
            else if (kind == OverlayKind::controlsDrawer)
            {
                titleText = "Mr Studio EQ " + utf8Middot() + " All Controls (98) " + utf8Middot() + " Bank " + (owner.activeBank == 0 ? "A" : "B");
                struct Sec { const char* name; std::vector<int> ids; };
                std::vector<Sec> secs;
                secs.push_back ({ "Output and monitoring", { eq::outputIndex, eq::amountIndex, eq::matchLevelIndex, eq::hearChangeIndex, eq::linearPhaseIndex } });
                secs.push_back ({ "Classic cuts", { eq::lowCutIndex, eq::highCutIndex, eq::steepIndex } });
                {
                    std::vector<int> cIds;
                    for (int b = 0; b < eq::bandCount; ++b)
                    {
                        cIds.push_back (eq::freqIndex (b));
                        cIds.push_back (eq::gainIndex (b));
                        if (const int q = eq::qIndex (b); q >= 0)
                            cIds.push_back (q);
                    }
                    secs.push_back ({ "Classic bands (1-7)", std::move (cIds) });
                }
                secs.push_back ({ "Dynamic band", { eq::dynFreqIndex, eq::dynQIndex, eq::dynThresholdIndex, eq::dynRangeIndex, eq::dynAttackIndex, eq::dynReleaseIndex } });
                for (int b = 0; b < eq::freeBandCount; ++b)
                {
                    static const std::array<const char*, 8> names { "Free band 1", "Free band 2", "Free band 3", "Free band 4",
                                                                    "Free band 5", "Free band 6", "Free band 7", "Free band 8" };
                    secs.push_back ({ names[static_cast<size_t> (b)],
                                      { eq::freeShapeIndex (b), eq::freeFreqIndex (b), eq::freeGainIndex (b),
                                        eq::freeQIndex (b), eq::freeSlopeIndex (b), eq::freePlaceIndex (b), eq::freeTimingIndex (b) } });
                }
                secs.push_back ({ "Adaptive resonance",
                                  { eq::resEnabledIndex, eq::resLowHzIndex, eq::resHighHzIndex, eq::resSensIndex,
                                    eq::resMaxCutIndex, eq::resAttackIndex, eq::resReleaseIndex, eq::resTransientIndex, eq::resListenIndex } });

                int y = 6;
                for (const auto& sec : secs)
                {
                    sectionHeaders.push_back ({ y, juce::String (sec.name) });
                    y += 24;
                    for (int id : sec.ids)
                    {
                        const juce::String lbl = (id == eq::outputIndex) ? juce::String ("Output Gain") : juce::String();
                        auto* row = controlRows.add (new ParamControlRow (owner, id, lbl));
                        row->setTopLeftPosition (0, y);
                        content.addAndMakeVisible (row);
                        y += 30;
                    }
                    y += 6;
                }
                drawerTotalHeight = y + 8;
                content.customPaint = [this] (juce::Graphics& g, juce::Rectangle<int> bounds)
                {
                    for (const auto& [sy, name] : sectionHeaders)
                    {
                        g.setColour (colour::panel);
                        g.fillRect (0, sy, bounds.getWidth(), 22);
                        g.setColour (colour::accent);
                        g.setFont (font (11.5f, Weight::semibold));
                        g.drawText (name.toUpperCase(), 10, sy, bounds.getWidth() - 20, 22, juce::Justification::centredLeft);
                    }
                };
            }
            else if (kind == OverlayKind::savePreset)
            {
                titleText = "Save user preset";
                auto* ed = fieldEditors.add (new juce::TextEditor());
                ed->setTitle ("Preset name");
                ed->setInputRestrictions (24);
                ed->setTextToShowWhenEmpty ("My Studio EQ preset", colour::textDim);
                ed->onReturnKey = [this] { commitSavePreset(); };
                ed->onEscapeKey = [this] { owner.closeOverlay(); };
                content.addAndMakeVisible (ed);
                auto* btn = actionButtons.add (new juce::TextButton ("Save preset"));
                btn->onClick = [this] { commitSavePreset(); };
                content.addAndMakeVisible (btn);
                content.customPaint = [this] (juce::Graphics& g, juce::Rectangle<int> bounds)
                {
                    g.setColour (colour::textDim);
                    g.setFont (font (12.0f, Weight::regular));
                    g.drawFittedText ("Saves all 98 parameters into your Mr Music Studio user preset library under Yours.",
                                      juce::Rectangle<int> (12, 10, bounds.getWidth() - 24, 34), juce::Justification::centredLeft, 2);
                    if (errorText.isNotEmpty())
                    {
                        g.setColour (colour::danger);
                        g.setFont (font (12.0f, Weight::semibold));
                        g.drawText (errorText, 12, 92, bounds.getWidth() - 24, 22, juce::Justification::centredLeft);
                    }
                };
            }
            else if (kind == OverlayKind::deletePreset)
            {
                titleText = "Delete user preset";
                auto* delBtn = actionButtons.add (new juce::TextButton ("Delete preset"));
                delBtn->onClick = [this]
                {
                    owner.deleteCurrentUserPresetDirect();
                    owner.closeOverlay();
                };
                content.addAndMakeVisible (delBtn);
                auto* canBtn = actionButtons.add (new juce::TextButton ("Cancel"));
                canBtn->onClick = [this] { owner.closeOverlay(); };
                content.addAndMakeVisible (canBtn);
                content.customPaint = [this] (juce::Graphics& g, juce::Rectangle<int> bounds)
                {
                    const auto name = owner.banks[static_cast<size_t> (owner.activeBank)].presetName;
                    g.setColour (colour::text);
                    g.setFont (font (13.0f, Weight::medium));
                    g.drawFittedText ("Remove your user preset \"" + name + "\"? Songs that use it keep their saved parameters.",
                                      juce::Rectangle<int> (14, 14, bounds.getWidth() - 28, 48), juce::Justification::centredLeft, 3);
                };
            }
            else if (kind == OverlayKind::lookPicker)
            {
                titleText = "Look";
                const auto curId = currentLook().id;
                for (const auto& lk : ui::looks())
                {
                    const juce::String prefix = (lk.id == curId) ? "* " : "";
                    auto* b = choiceButtons.add (new juce::TextButton (prefix + lk.name));
                    const std::string idStr = lk.id.toStdString();
                    b->onClick = [this, idStr]
                    {
                        owner.applyLookSelection (idStr);
                        owner.closeOverlay();
                    };
                    content.addAndMakeVisible (b);
                }
            }
            else if (kind == OverlayKind::helpGuide)
            {
                titleText = "Mr Studio EQ " + utf8Middot() + " Help";
                if (const auto* guide = guides::find ("mr-studio-eq"))
                {
                    helpSummaryCache = juce::String::fromUTF8 (guide->summary.c_str());
                    for (const auto& st : guide->steps)
                        helpStepsCache.push_back ({ juce::String::fromUTF8 (st.title.c_str()),
                                                    juce::String::fromUTF8 (st.body.c_str()),
                                                    juce::String::fromUTF8 (st.hint.c_str()) });
                }
                content.customPaint = [this] (juce::Graphics& g, juce::Rectangle<int> bounds)
                {
                    int y = 10;
                    const int w = bounds.getWidth() - 24;
                    if (helpSummaryCache.isNotEmpty())
                    {
                        g.setColour (colour::textDim);
                        g.setFont (font (12.2f, Weight::medium));
                        g.drawFittedText (helpSummaryCache, juce::Rectangle<int> (12, y, w, 46), juce::Justification::topLeft, 3);
                        y += 52;
                    }
                    for (size_t i = 0; i < helpStepsCache.size(); ++i)
                    {
                        const auto& st = helpStepsCache[i];
                        g.setColour (colour::accent);
                        g.setFont (font (13.0f, Weight::semibold));
                        g.drawText (juce::String (static_cast<int> (i) + 1) + ". " + st.title, 12, y, w, 20, juce::Justification::centredLeft, true);
                        y += 22;
                        g.setColour (colour::text);
                        g.setFont (font (12.0f, Weight::regular));
                        g.drawFittedText (st.body, juce::Rectangle<int> (12, y, w, 78), juce::Justification::topLeft, 5);
                        y += 80;
                        if (st.hint.isNotEmpty())
                        {
                            g.setColour (colour::textDim);
                            g.setFont (font (11.2f, Weight::medium));
                            g.drawFittedText ("Tip: " + st.hint, juce::Rectangle<int> (12, y, w, 24), juce::Justification::topLeft, 2);
                            y += 26;
                        }
                        g.setColour (colour::hairline);
                        g.fillRect (12, y, w, 1);
                        y += 8;
                    }
                };
            }

            resized();
            repaint();
        }

        void syncLiveValues()
        {
            for (auto* row : controlRows)
                row->syncValue();
        }

        void resetFormToDefaults()
        {
            const auto& sp = eq::specs();
            int edIdx = 0;
            int cbIdx = 0;
            for (size_t i = 0; i < fieldParamIndices.size(); ++i)
            {
                const int id = fieldParamIndices[i];
                const auto& s = sp[static_cast<size_t> (id)];
                if (fieldIsCombo[i])
                {
                    if (cbIdx < fieldCombos.size())
                        fieldCombos[cbIdx++]->setSelectedId (juce::roundToInt (s.defaultValue) + 1, juce::dontSendNotification);
                }
                else
                {
                    if (edIdx < fieldEditors.size())
                        fieldEditors[edIdx++]->setText (StudioEqView::formatParamValue (id, s.defaultValue), false);
                }
            }
            errorText.clear();
            content.repaint();
        }

        void commitFormFields()
        {
            std::vector<std::pair<int, float>> parsed;
            int edIdx = 0;
            int cbIdx = 0;
            for (size_t i = 0; i < fieldParamIndices.size(); ++i)
            {
                const int id = fieldParamIndices[i];
                if (fieldIsCombo[i])
                {
                    const int sel = (cbIdx < fieldCombos.size()) ? fieldCombos[cbIdx++]->getSelectedId() : 1;
                    parsed.push_back ({ id, static_cast<float> (std::max (0, sel - 1)) });
                }
                else
                {
                    const juce::String txt = (edIdx < fieldEditors.size()) ? fieldEditors[edIdx++]->getText() : juce::String();
                    const auto val = StudioEqView::parseParamText (id, txt);
                    if (! val)
                    {
                        errorText = "Enter a valid number for " + juce::String (eq::specs()[static_cast<size_t> (id)].name) + ".";
                        content.repaint();
                        return;
                    }
                    parsed.push_back ({ id, *val });
                }
            }

            // Validate Resonance low < Resonance high when editing resonance settings
            float resLo = owner.value (eq::resLowHzIndex);
            float resHi = owner.value (eq::resHighHzIndex);
            for (const auto& [id, v] : parsed)
            {
                if (id == eq::resLowHzIndex) resLo = v;
                if (id == eq::resHighHzIndex) resHi = v;
            }
            if (currentKind == OverlayKind::resonanceSettings && resLo >= resHi)
            {
                errorText = "Set Resonance low below Resonance high.";
                content.repaint();
                return;
            }

            owner.studio.checkpoint();
            for (const auto& [id, v] : parsed)
                owner.setValue (id, v);
            owner.retainedSlot.reset();
            owner.studio.changed();
            owner.refresh();
            owner.closeOverlay();
        }

        void commitSavePreset()
        {
            const juce::String name = fieldEditors.isEmpty() ? juce::String() : fieldEditors[0]->getText().trim();
            if (name.isEmpty())
            {
                errorText = "Enter a preset name.";
                content.repaint();
                return;
            }
            for (const auto& p : owner.presetCatalog)
                if (p.name.equalsIgnoreCase (name))
                {
                    errorText = "Choose a new, unique preset name.";
                    content.repaint();
                    return;
                }
            if (! owner.saveUserPresetDirect (name))
            {
                errorText = "Could not save user preset.";
                content.repaint();
                return;
            }
            owner.closeOverlay();
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (colour::canvas.withAlpha (0.64f));
            g.fillAll();

            const auto card = panelBounds();
            g.setColour (colour::raised);
            g.fillRoundedRectangle (card.toFloat(), 10.0f);
            g.setColour (owner.cardStrokeColour());
            g.drawRoundedRectangle (card.toFloat().reduced (0.5f), 10.0f, 1.2f);

            const auto titleRow = card.withHeight (38).reduced (14, 0).withTrimmedRight (76);
            g.setColour (colour::text);
            g.setFont (font (15.0f, Weight::semibold));
            g.drawText (titleText, titleRow, juce::Justification::centredLeft, true);

            g.setColour (colour::hairline);
            g.fillRect (card.getX() + 1, card.getY() + 38, card.getWidth() - 2, 1);

            if (currentKind == OverlayKind::presetBrowser)
            {
                const int footY = card.getBottom() - 40;
                g.setColour (colour::hairline);
                g.fillRect (card.getX() + 1, footY, card.getWidth() - 2, 1);
                g.setColour (colour::textDim);
                g.setFont (font (11.8f, Weight::regular));
                g.drawText (footerStatus, card.getX() + 14, footY + 4, card.getWidth() - 175, 32, juce::Justification::centredLeft, true);
            }
        }

        [[nodiscard]] juce::Rectangle<int> panelBounds() const noexcept
        {
            const auto b = getLocalBounds();
            const int margin = std::min (18, std::max (6, b.getWidth() / 48));
            int targetW = 460;
            int targetH = 380;
            switch (currentKind)
            {
                case OverlayKind::presetBrowser:     targetW = 910; targetH = 590; break;
                case OverlayKind::controlsDrawer:    targetW = 620; targetH = 560; break;
                case OverlayKind::helpGuide:         targetW = 640; targetH = 520; break;
                case OverlayKind::resonanceSettings: targetW = 460; targetH = 445; break;
                case OverlayKind::editBand:          targetW = 440; targetH = 380; break;
                case OverlayKind::lookPicker:        targetW = 460; targetH = 420; break;
                case OverlayKind::numericEntry:      targetW = 380; targetH = 190; break;
                case OverlayKind::savePreset:        targetW = 420; targetH = 215; break;
                case OverlayKind::deletePreset:      targetW = 420; targetH = 190; break;
                case OverlayKind::none:              break;
            }
            const int w = std::min (targetW, std::max (200, b.getWidth() - 2 * margin));
            const int h = std::min (targetH, std::max (140, b.getHeight() - 2 * margin));
            return b.withSizeKeepingCentre (w, h);
        }

        void resized() override
        {
            const auto card = panelBounds();
            closeBtn.setBounds (card.getRight() - 74, card.getY() + 7, 62, 24);

            auto body = card.withTrimmedTop (40).reduced (10, 6);
            if (currentKind == OverlayKind::presetBrowser)
            {
                auto searchRow = body.removeFromTop (30);
                if (hearHoverBtn != nullptr)
                {
                    hearHoverBtn->setBounds (searchRow.removeFromRight (118));
                    searchRow.removeFromRight (8);
                }
                if (searchEditor != nullptr)
                    searchEditor->setBounds (searchRow);

                body.removeFromTop (6);
                // Group filter pills (wrap across 1-2 rows cleanly at any scale)
                int gx = body.getX();
                int gy = body.getY();
                const int pillH = 24;
                for (int i = 0; i < groupButtons.size(); ++i)
                {
                    const int pw = std::clamp (groupNames[static_cast<size_t> (i)].length() * 8 + 18, 42, 118);
                    if (gx + pw > body.getRight() && gx > body.getX())
                    {
                        gx = body.getX();
                        gy += pillH + 4;
                    }
                    groupButtons[i]->setBounds (gx, gy, pw, pillH);
                    gx += pw + 4;
                }
                body.setTop (gy + pillH + 8);

                auto foot = body.removeFromBottom (34);
                if (saveAsBtn != nullptr)
                    saveAsBtn->setBounds (foot.removeFromRight (144).reduced (0, 3));
                body.removeFromBottom (4);
                viewport.setBounds (body);
                if (presetGrid != nullptr)
                {
                    const int vw = std::max (160, viewport.getMaximumVisibleWidth());
                    presetGrid->setSize (vw, std::max (viewport.getHeight(), presetGrid->requiredHeight (vw)));
                }
                return;
            }

            viewport.setBounds (body);
            const int sbw = viewport.getScrollBarThickness();
            const int vw = std::max (160, body.getWidth() - sbw - 4);

            if (currentKind == OverlayKind::controlsDrawer)
            {
                for (auto* row : controlRows)
                    row->setSize (vw, 30);
                content.setSize (vw, std::max (viewport.getHeight(), drawerTotalHeight));
            }
            else if (currentKind == OverlayKind::editBand || currentKind == OverlayKind::resonanceSettings || currentKind == OverlayKind::numericEntry)
            {
                int y = 10;
                int edIdx = 0;
                int cbIdx = 0;
                const int ctrlX = std::min (212, vw / 2);
                const int ctrlW = std::max (90, vw - ctrlX - 12);
                for (size_t i = 0; i < fieldParamIndices.size(); ++i)
                {
                    if (fieldIsCombo[i])
                    {
                        if (cbIdx < fieldCombos.size())
                            fieldCombos[cbIdx++]->setBounds (ctrlX, y, ctrlW, 28);
                    }
                    else
                    {
                        if (edIdx < fieldEditors.size())
                            fieldEditors[edIdx++]->setBounds (ctrlX, y, ctrlW, 28);
                    }
                    y += 34;
                }
                y += 36;
                if (actionButtons.size() >= 2)
                {
                    actionButtons[1]->setBounds (vw - 98, y, 86, 28);
                    actionButtons[0]->setBounds (vw - 192, y, 86, 28);
                }
                content.setSize (vw, std::max (viewport.getHeight(), y + 40));
            }
            else if (currentKind == OverlayKind::savePreset)
            {
                if (! fieldEditors.isEmpty())
                    fieldEditors[0]->setBounds (12, 52, vw - 24, 30);
                if (! actionButtons.isEmpty())
                    actionButtons[0]->setBounds (vw - 122, 118, 110, 28);
                content.setSize (vw, std::max (viewport.getHeight(), 158));
            }
            else if (currentKind == OverlayKind::deletePreset)
            {
                if (actionButtons.size() >= 2)
                {
                    actionButtons[0]->setBounds (vw - 126, 80, 114, 28);
                    actionButtons[1]->setBounds (vw - 222, 80, 88, 28);
                }
                content.setSize (vw, std::max (viewport.getHeight(), 120));
            }
            else if (currentKind == OverlayKind::lookPicker)
            {
                const int cols = vw >= 340 ? 2 : 1;
                const int gap = 8;
                const int bw = (vw - 20 - (cols - 1) * gap) / cols;
                const int bh = 32;
                int y = 8;
                for (int i = 0; i < choiceButtons.size(); ++i)
                {
                    const int r = i / cols;
                    const int c = i % cols;
                    choiceButtons[i]->setBounds (10 + c * (bw + gap), 8 + r * (bh + gap), bw, bh);
                    y = 8 + (r + 1) * (bh + gap);
                }
                content.setSize (vw, std::max (viewport.getHeight(), y + 10));
            }
            else if (currentKind == OverlayKind::helpGuide)
            {
                const int totalH = 72 + static_cast<int> (helpStepsCache.size()) * 138;
                content.setSize (vw, std::max (viewport.getHeight(), totalH));
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! panelBounds().contains (e.getPosition()))
                owner.closeOverlay();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.closeOverlay();
                return true;
            }
            return false;
        }

        struct HelpStepItem { juce::String title, body, hint; };

        StudioEqView& owner;
        OverlayKind currentKind = OverlayKind::none;
        int target = -1;
        juce::String titleText;
        juce::String errorText;
        juce::String footerStatus;
        juce::TextButton closeBtn;
        juce::Viewport viewport;
        ScrollContent content;

        // Preset browser state
        std::vector<juce::String> groupNames;
        int selectedGroup = 0;
        std::vector<int> presetShown;
        int hoveredShownIdx = -1;
        int pendingHoverShownIdx = -1;
        std::unique_ptr<juce::TextEditor> searchEditor;
        std::unique_ptr<juce::TextButton> hearHoverBtn;
        std::unique_ptr<juce::TextButton> saveAsBtn;
        juce::OwnedArray<juce::TextButton> groupButtons;
        std::unique_ptr<PresetCardGrid> presetGrid;

        // Controls drawer & form editors
        juce::OwnedArray<ParamControlRow> controlRows;
        std::vector<std::pair<int, juce::String>> sectionHeaders;
        int drawerTotalHeight = 200;

        std::vector<int> fieldParamIndices;
        std::vector<bool> fieldIsCombo;
        juce::OwnedArray<juce::TextEditor> fieldEditors;
        juce::OwnedArray<juce::ComboBox> fieldCombos;
        juce::OwnedArray<juce::TextButton> actionButtons;
        juce::OwnedArray<juce::TextButton> choiceButtons;

        juce::String helpSummaryCache;
        std::vector<HelpStepItem> helpStepsCache;
    };

    // =========================================================================
    // StudioEqView Constructor, Destructor, and Theme Derivations
    // =========================================================================
    StudioEqView::StudioEqView (Studio& s, model::Id id)
        : studio (s), effectId (id)
    {
        setWantsKeyboardFocus (true);
        setTitle ("Mr Studio EQ");
        cachedParams = defaultParamArray();
        banks[0].params = cachedParams;
        banks[0].presetBaseline = cachedParams;
        banks[1].params = cachedParams;
        banks[1].presetBaseline = cachedParams;
        banks[1].presetId = "init";
        banks[1].presetName = "Init";
        banks[1].initialized = true;

        // Header controls
        identityBtn = std::make_unique<HeaderActionButton> (*this, HeaderActionButton::Kind::identity, "Mr Studio EQ (choose Look)");
        identityBtn->setTooltip ("Click to choose Look");
        identityBtn->onClick = [this] { openOverlay (OverlayKind::lookPicker); };
        addAndMakeVisible (*identityBtn);

        prevPresetBtn = std::make_unique<HeaderActionButton> (*this, HeaderActionButton::Kind::prevPreset, "Previous preset");
        prevPresetBtn->setTooltip ("Load previous preset (preserves Output Gain for factory presets)");
        prevPresetBtn->onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (*prevPresetBtn);

        presetBtn = std::make_unique<PresetBarButton> (*this);
        presetBtn->onClick = [this] { openOverlay (OverlayKind::presetBrowser); };
        addAndMakeVisible (*presetBtn);

        nextPresetBtn = std::make_unique<HeaderActionButton> (*this, HeaderActionButton::Kind::nextPreset, "Next preset");
        nextPresetBtn->setTooltip ("Load next preset (preserves Output Gain for factory presets)");
        nextPresetBtn->onClick = [this] { stepPreset (1); };
        addAndMakeVisible (*nextPresetBtn);

        restoreBtn = std::make_unique<HeaderActionButton> (*this, HeaderActionButton::Kind::restore, "Restore current preset");
        restoreBtn->setTooltip ("Restore the active bank to its loaded preset (preserves Output Gain for factory presets)");
        restoreBtn->onClick = [this] { restoreActiveBankToPreset(); };
        addAndMakeVisible (*restoreBtn);

        abBtn = std::make_unique<BankSwitchButton> (*this);
        addAndMakeVisible (*abBtn);

        copyBankBtn = std::make_unique<HeaderActionButton> (*this, HeaderActionButton::Kind::copyBank, "Copy active bank");
        copyBankBtn->setTooltip ("Copy active bank settings to the other bank");
        copyBankBtn->onClick = [this] { copyActiveBankToOther(); };
        addAndMakeVisible (*copyBankBtn);

        activeBtn = std::make_unique<ActivePillButton> (*this, "Active", false);
        activeBtn->setTooltip ("Toggle Mr Studio EQ active / bypassed (preserves all edits)");
        activeBtn->onClick = [this] { toggleActiveBypass(); };
        addAndMakeVisible (*activeBtn);

        // Plot toolbar controls
        watchBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Style::dotToggle, "Watch");
        watchBtn->setTooltip ("Toggle live input spectrum analyzer and 3-second peak hold");
        watchBtn->onClick = [this] { setWatching (! watching); };
        addAndMakeVisible (*watchBtn);

        hearBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Style::solidToggle, "Hear the change");
        hearBtn->setTooltip ("Audition only what the EQ adds or removes (difference signal)");
        hearBtn->onClick = [this] { setHearChange (! settings.hearChange); };
        addAndMakeVisible (*hearBtn);

        linearBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Style::solidToggle, "Linear phase");
        linearBtn->setTooltip ("Linear phase for always-on stereo bands (4352-sample mixer delay compensation)");
        linearBtn->onClick = [this] { setLinearPhase (! settings.linearPhase); };
        addAndMakeVisible (*linearBtn);

        resonanceBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Style::solidToggle, "Resonance");
        resonanceBtn->setTooltip ("Adaptive Resonance Control: dynamically tames moving narrow peaks (1024-sample compensation)");
        resonanceBtn->onClick = [this] { setResonanceEnabled (! settings.resEnabled); };
        addAndMakeVisible (*resonanceBtn);

        resSettingsBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Style::iconOnly, "Resonance settings", tabler::Icon::sliders);
        resSettingsBtn->setTooltip ("Open Adaptive Resonance settings (frequency bounds, sensitivity, cap, attack, release, transient protect, listen)");
        resSettingsBtn->onClick = [this] { openOverlay (OverlayKind::resonanceSettings); };
        addAndMakeVisible (*resSettingsBtn);

        hintsBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Style::dotToggle, "Hints");
        hintsBtn->setTooltip ("Show up to two non-overlapping corrective dip suggestions from the live spectrum");
        hintsBtn->onClick = [this] { setHintsEnabled (! hintsEnabled); };
        addAndMakeVisible (*hintsBtn);

        rangeControl = std::make_unique<RangeSegmentedControl> (*this);
        addAndMakeVisible (*rangeControl);

        // Band strip controls
        stripPrevBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Style::arrowButton, "Previous bands", tabler::Icon::chevronLeft);
        stripPrevBtn->setTooltip ("Scroll band strip left");
        stripPrevBtn->onClick = [this]
        {
            if (stripOffset > 0)
            {
                --stripOffset;
                if (selected >= stripOffset + 5)
                    selected = stripOffset + 4;
                syncLeftInspectorControls();
                repaint();
            }
        };
        addAndMakeVisible (*stripPrevBtn);

        stripNextBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Style::arrowButton, "Next bands", tabler::Icon::chevronRight);
        stripNextBtn->setTooltip ("Scroll band strip right");
        stripNextBtn->onClick = [this]
        {
            if (stripOffset + 5 < static_cast<int> (visible.size()))
            {
                ++stripOffset;
                if (selected < stripOffset)
                    selected = stripOffset;
                syncLeftInspectorControls();
                repaint();
            }
        };
        addAndMakeVisible (*stripNextBtn);

        addBandBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Style::actionButton, "+ Add band");
        addBandBtn->setTooltip ("Add a new free bell band (up to 8 free slots)");
        addBandBtn->onClick = [this]
        {
            const int b = freeSlotForNewBand();
            if (b >= 0)
                (void) addBand (eq::Shape::bell, eq::specs()[static_cast<size_t> (eq::freeFreqIndex (b))].defaultValue, 1.5f, 1.0f);
            else
                studio.setMessage ("All eight free bands are in use. Remove a free band first.");
        };
        addAndMakeVisible (*addBandBtn);

        // Left inspector wing controls
        for (auto& fp : bandFields)
        {
            fp = std::make_unique<BandFieldPill> (*this);
            addChildComponent (*fp);
        }

        editBandBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Style::actionButton, "Edit band");
        editBandBtn->setTooltip ("Edit all settings for the selected band (shape, placement, timing, slope, dynamic range)");
        editBandBtn->onClick = [this] { openOverlay (OverlayKind::editBand); };
        addChildComponent (*editBandBtn);

        removeBandBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Style::actionButton, "Remove");
        removeBandBtn->setTooltip ("Remove the selected band");
        removeBandBtn->onClick = [this] { removeSelectedBand(); };
        addChildComponent (*removeBandBtn);

        emptyAddBandBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Style::actionButton, "+ Add band");
        emptyAddBandBtn->setTooltip ("Add a free bell band");
        emptyAddBandBtn->onClick = [this] { (void) addFreeBandAt (1000.0, 1.5f, 1.0f); };
        addChildComponent (*emptyAddBandBtn);

        // Center Gain column controls
        gainKnob = std::make_unique<GainKnobControl> (*this);
        addAndMakeVisible (*gainKnob);

        gainReadout = std::make_unique<GainReadoutButton> (*this);
        gainReadout->onClick = [this] { openOverlay (OverlayKind::numericEntry, eq::outputIndex); };
        addAndMakeVisible (*gainReadout);

        // Right inspector wing controls
        amountSlider = std::make_unique<AmountSliderControl> (*this);
        addAndMakeVisible (*amountSlider);

        amountReadoutBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Style::inlineText, "100%");
        amountReadoutBtn->setTooltip ("Click to enter exact EQ Amount percentage (0% to 200%)");
        amountReadoutBtn->onClick = [this] { openOverlay (OverlayKind::numericEntry, eq::amountIndex); };
        addAndMakeVisible (*amountReadoutBtn);

        matchSwitch = std::make_unique<ActivePillButton> (*this, "Match level", true);
        matchSwitch->setTooltip ("Automatically compensate average loudness while boosting or cutting");
        matchSwitch->onClick = [this] { setMatchLevel (! settings.matchLevel); };
        addAndMakeVisible (*matchSwitch);

        // Footer controls
        controlsBtn = std::make_unique<FooterButton> (*this, FooterButton::Kind::controls, "Controls - 98");
        controlsBtn->setTooltip ("Open scrollable drawer for all 98 parameters");
        controlsBtn->onClick = [this]
        {
            if (activeOverlay == OverlayKind::controlsDrawer)
                closeOverlay();
            else
                openOverlay (OverlayKind::controlsDrawer);
        };
        addAndMakeVisible (*controlsBtn);

        initBtn = std::make_unique<FooterButton> (*this, FooterButton::Kind::init, "Init");
        initBtn->setTooltip ("Initialize active bank to default flat settings (resets Output Gain to 0 dB)");
        initBtn->onClick = [this] { initializeBank(); };
        addAndMakeVisible (*initBtn);

        saveBtn = std::make_unique<FooterButton> (*this, FooterButton::Kind::save, "Save");
        saveBtn->setTooltip ("Save current settings as a user preset");
        saveBtn->onClick = [this] { openOverlay (OverlayKind::savePreset); };
        addAndMakeVisible (*saveBtn);

        deleteBtn = std::make_unique<FooterButton> (*this, FooterButton::Kind::del, "Delete");
        deleteBtn->setTooltip ("Delete active user preset (factory presets are protected)");
        deleteBtn->onClick = [this]
        {
            if (canDeleteCurrentPreset())
                openOverlay (OverlayKind::deletePreset);
        };
        addAndMakeVisible (*deleteBtn);

        helpBtn = std::make_unique<FooterButton> (*this, FooterButton::Kind::help, "Help");
        helpBtn->setTooltip ("Open Mr Studio EQ walkthrough guide (F1)");
        helpBtn->onClick = [this] { openOverlay (OverlayKind::helpGuide); };
        addAndMakeVisible (*helpBtn);

        lookBtn = std::make_unique<FooterButton> (*this, FooterButton::Kind::look, "Choose Look");
        lookBtn->setTooltip ("Choose from all 14 built-in and custom JSON Looks");
        lookBtn->onClick = [this] { openOverlay (OverlayKind::lookPicker); };
        addAndMakeVisible (*lookBtn);

        undoBtn = std::make_unique<FooterButton> (*this, FooterButton::Kind::undo, "Undo");
        undoBtn->setTooltip ("Undo (Ctrl+Z)");
        undoBtn->onClick = [this] { studio.undo(); };
        addAndMakeVisible (*undoBtn);

        redoBtn = std::make_unique<FooterButton> (*this, FooterButton::Kind::redo, "Redo");
        redoBtn->setTooltip ("Redo (Ctrl+Shift+Z)");
        redoBtn->onClick = [this] { studio.redo(); };
        addAndMakeVisible (*redoBtn);

        zoomBtn = std::make_unique<FooterButton> (*this, FooterButton::Kind::zoom, "Zoom");
        zoomBtn->setTooltip ("Scale editor window (50% to 200%)");
        zoomBtn->onClick = [this] { showZoomMenu (zoomBtn->getScreenBounds().getBottomLeft()); };
        addAndMakeVisible (*zoomBtn);

        resizeGrip = std::make_unique<ResizeGrip> (*this);
        addAndMakeVisible (*resizeGrip);

        // Non-modal owner-contained overlay
        overlay = std::make_unique<OwnerOverlay> (*this);
        addChildComponent (*overlay);

        reloadPresets();
        studio.addListener (this);
        refresh();
        setSize (defaultWidth, defaultHeight);
        updateTimerState();
    }

    StudioEqView::~StudioEqView()
    {
        stopTimer();
        if (overlay != nullptr)
            overlay->cancelHoverPreview();
        studio.removeListener (this);
    }

    // =========================================================================
    // Theme-token colour derivations (100% tokenized, zero hardcoded hex)
    // =========================================================================
    juce::Colour StudioEqView::cardHairlineColour() const noexcept
    {
        return colour::panel.interpolatedWith (colour::text, 0.19f);
    }

    juce::Colour StudioEqView::cardStrokeColour() const noexcept
    {
        return colour::panel.interpolatedWith (colour::text, 0.27f);
    }

    juce::Colour StudioEqView::plotScreenTopColour() const noexcept
    {
        if (currentLook().dark)
            return colour::canvas.interpolatedWith (colour::panel, 0.22f);
        return colour::pianoBlack;
    }

    juce::Colour StudioEqView::plotScreenBottomColour() const noexcept
    {
        if (currentLook().dark)
            return colour::canvas.interpolatedWith (colour::meterTrack, 0.45f);
        return colour::pianoBlack.darker (0.34f);
    }

    juce::Colour StudioEqView::plotGridMajorColour() const noexcept
    {
        return plotScreenTopColour().interpolatedWith (colour::pianoWhite, 0.14f);
    }

    juce::Colour StudioEqView::plotGridMinorColour() const noexcept
    {
        return plotScreenTopColour().interpolatedWith (colour::pianoWhite, 0.06f);
    }

    juce::Colour StudioEqView::plotZeroLineColour() const noexcept
    {
        return plotScreenTopColour().interpolatedWith (colour::pianoWhite, 0.38f);
    }

    juce::Colour StudioEqView::plotAxisLabelColour() const noexcept
    {
        return ensureContrastAgainst (colour::pianoWhite.interpolatedWith (colour::textDim, 0.28f), plotScreenTopColour(), 4.8);
    }

    juce::Colour StudioEqView::plotCurveAccentColour() const noexcept
    {
        if (bypassed)
            return plotAxisLabelColour();
        if (currentLook().dark)
            return ensureContrastAgainst (colour::accent, plotScreenTopColour(), 4.5);
        return ensureContrastAgainst (colour::meterMid.brighter (0.28f), plotScreenTopColour(), 7.5);
    }

    juce::Colour StudioEqView::plotSideCurveColour() const noexcept
    {
        const auto base = currentLook().dark ? colour::band2 : colour::band2.brighter (0.35f);
        return ensureContrastAgainst (base, plotScreenTopColour(), 5.0);
    }

    juce::Colour StudioEqView::plotSpectrumMintColour() const noexcept
    {
        const auto base = colour::success.interpolatedWith (colour::band5, 0.45f);
        return ensureContrastAgainst (currentLook().dark ? base : base.brighter (0.35f), plotScreenTopColour(), 4.8);
    }

    juce::Colour StudioEqView::plotResonanceColour() const noexcept
    {
        const auto base = settings.resListen ? colour::danger : colour::warning;
        return ensureContrastAgainst (currentLook().dark ? base : base.brighter (0.25f), plotScreenTopColour(), 4.8);
    }

    juce::Colour StudioEqView::plotBadgeBgColour() const noexcept
    {
        return plotScreenTopColour().interpolatedWith (colour::pianoWhite, 0.08f);
    }

    juce::Colour StudioEqView::plotBadgeBorderColour() const noexcept
    {
        return plotScreenTopColour().interpolatedWith (colour::pianoWhite, 0.26f);
    }

    juce::Colour StudioEqView::slotColour (const Slot& s) const noexcept
    {
        const std::array<juce::Colour, 8> palette {{
            colour::success,
            colour::solo,
            colour::band2,
            colour::warning,
            colour::band4,
            colour::band7,
            colour::meterMid,
            colour::band3
        }};
        const auto raw = palette[static_cast<size_t> (s.stableId() % 8)];
        return ensureContrastAgainst (currentLook().dark ? raw : raw.brighter (0.35f), plotScreenTopColour(), 5.0);
    }

    juce::Colour StudioEqView::slotTextColour (const Slot& s) const noexcept
    {
        return ensureContrastAgainst (slotColour (s), colour::panel, 4.5);
    }

    // =========================================================================
    // Model, Bank, Preset, and Parameter Operations
    // =========================================================================
    StudioEqView::ViewTransform StudioEqView::computeTransform() const noexcept
    {
        const float w = static_cast<float> (std::max (1, getWidth()));
        const float h = static_cast<float> (std::max (1, getHeight()));
        const float s = std::min (w / static_cast<float> (baseWidth), h / static_cast<float> (baseHeight));
        const float ox = (w - static_cast<float> (baseWidth) * s) * 0.5f;
        const float oy = (h - static_cast<float> (baseHeight) * s) * 0.5f;
        return { ox, oy, s };
    }

    model::Effect* StudioEqView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* StudioEqView::effect() const { return studio.project().findEffect (effectId); }

    int StudioEqView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    float StudioEqView::value (int index) const
    {
        const auto& sp = eq::specs();
        if (index < 0 || static_cast<size_t> (index) >= sp.size())
            return 0.0f;
        const auto& spec = sp[static_cast<size_t> (index)];
        if (const auto* e = effect())
            if (const auto it = e->params.find (spec.id); it != e->params.end())
                return juce::jlimit (spec.min, spec.max, it->second);
        return spec.defaultValue;
    }

    void StudioEqView::setValue (int index, float v)
    {
        const auto& sp = eq::specs();
        if (index < 0 || static_cast<size_t> (index) >= sp.size())
            return;
        const auto& spec = sp[static_cast<size_t> (index)];
        const float clamped = juce::jlimit (spec.min, spec.max, v);
        if (auto* e = effect())
            e->params[spec.id] = clamped;
    }

    void StudioEqView::writeParam (int index, float v, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        setValue (index, v);
        studio.changed();
    }

    void StudioEqView::stepParamByKey (int index, int delta, bool fine)
    {
        const auto& sp = eq::specs();
        if (index < 0 || static_cast<size_t> (index) >= sp.size())
            return;
        const auto& s = sp[static_cast<size_t> (index)];
        const float cur = value (index);
        float next = cur;
        if (isChoiceParam (s))
            next = std::round (cur + static_cast<float> (delta));
        else if (s.logarithmic && s.min > 0.0f)
            next = cur * std::pow (1.05f, static_cast<float> (delta) * (fine ? 0.2f : 1.0f));
        else if (index == eq::outputIndex)
            next = cur + static_cast<float> (delta) * (fine ? 0.1f : 0.5f);
        else if (index == eq::amountIndex)
            next = cur + static_cast<float> (delta) * (fine ? 1.0f : 5.0f);
        else
            next = cur + static_cast<float> (delta) * (fine ? 0.1f : 0.5f);
        writeParam (index, std::clamp (next, s.min, s.max), true);
    }

    void StudioEqView::edited (bool checkpointFirst)
    {
        (void) checkpointFirst;
        studio.changed();
    }

    void StudioEqView::beginAutomationGesture (int paramIndex)
    {
        const auto& sp = eq::specs();
        if (paramIndex < 0 || static_cast<size_t> (paramIndex) >= sp.size())
            return;
        const int ch = channel();
        if (ch >= 0)
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, sp[static_cast<size_t> (paramIndex)].id, true);
    }

    void StudioEqView::endAutomationGesture (int paramIndex)
    {
        const auto& sp = eq::specs();
        if (paramIndex < 0 || static_cast<size_t> (paramIndex) >= sp.size())
            return;
        const int ch = channel();
        if (ch >= 0)
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, sp[static_cast<size_t> (paramIndex)].id, false);
    }

    void StudioEqView::reloadPresets()
    {
        presetCatalog.clear();

        // 0: Init
        {
            PresetEntry init;
            init.id = "init";
            init.name = "Init";
            init.group = "Default";
            init.description = "Start with a flat curve.";
            init.values = defaultParamArray();
            init.isFactory = true;
            init.isInit = true;
            init.file = juce::File();
            computePresetThumbnail (init.values, init.thumbDb, init.thumbHasDynamic, init.thumbDynHz);
            presetCatalog.push_back (std::move (init));
        }

        // Built-in factory presets
        for (const auto& p : eq::presets())
        {
            PresetEntry e;
            e.id = p.id;
            e.name = juce::String::fromUTF8 (p.name.c_str());
            e.group = juce::String::fromUTF8 (p.group.c_str());
            e.description = juce::String::fromUTF8 (p.description.c_str());
            const auto vals = eq::valuesFor (p, 0.0f);
            e.values = defaultParamArray();
            for (size_t i = 0; i < e.values.size() && i < vals.size(); ++i)
                e.values[i] = vals[i];
            e.isFactory = true;
            e.isInit = false;
            e.file = juce::File();
            computePresetThumbnail (e.values, e.thumbDb, e.thumbHasDynamic, e.thumbDynHz);
            presetCatalog.push_back (std::move (e));
        }

        // User presets
        for (const auto& u : effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::studioEq))
        {
            if (u.type != dsp::EffectType::studioEq)
                continue;
            PresetEntry e;
            e.id = "user:" + u.name.toStdString();
            e.name = u.name;
            e.group = "Yours";
            e.description = u.description.isNotEmpty() ? u.description : juce::String ("Your saved settings.");
            const auto vals = effectPresets::valuesFor (u);
            e.values = defaultParamArray();
            for (size_t i = 0; i < e.values.size() && i < vals.size(); ++i)
                e.values[i] = vals[i];
            e.isFactory = false;
            e.isInit = false;
            e.file = u.file;
            computePresetThumbnail (e.values, e.thumbDb, e.thumbHasDynamic, e.thumbDynHz);
            presetCatalog.push_back (std::move (e));
        }
    }

    void StudioEqView::identifyPresetForBank (BankState& bank) const
    {
        for (const auto& p : presetCatalog)
        {
            if (p.isInit)
            {
                if (paramsMatchIgnoringOutput (bank.params, p.values, false))
                {
                    bank.presetId = p.id;
                    bank.presetName = p.name;
                    bank.presetBaseline = p.values;
                    bank.isUserPreset = false;
                    bank.userPresetFile = juce::File();
                    return;
                }
                continue;
            }
            if (paramsMatchIgnoringOutput (bank.params, p.values, p.isFactory))
            {
                bank.presetId = p.id;
                bank.presetName = p.name;
                bank.presetBaseline = p.values;
                bank.isUserPreset = ! p.isFactory;
                bank.userPresetFile = p.file;
                return;
            }
        }
    }

    void StudioEqView::syncBankFromEffect (const model::Effect& e)
    {
        const auto& sp = eq::specs();
        auto& bank = banks[static_cast<size_t> (activeBank)];
        for (size_t i = 0; i < sp.size() && i < bank.params.size(); ++i)
        {
            const auto it = e.params.find (sp[i].id);
            bank.params[i] = (it != e.params.end()) ? std::clamp (it->second, sp[i].min, sp[i].max) : sp[i].defaultValue;
        }
        if (! bank.initialized)
        {
            bank.presetBaseline = bank.params;
            bank.presetId = "custom";
            bank.presetName = "Custom";
            bank.isUserPreset = false;
            bank.userPresetFile = juce::File();
            identifyPresetForBank (bank);
            bank.initialized = true;
        }
        else if (bank.presetId == "custom" || bank.presetId == "init")
        {
            identifyPresetForBank (bank);
        }
    }

    void StudioEqView::applyPresetEntry (const PresetEntry& entry, bool isInitReset, bool checkpoint)
    {
        auto* e = effect();
        if (e == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();

        const float keepGain = value (eq::outputIndex);
        const auto& sp = eq::specs();
        for (size_t i = 0; i < sp.size() && i < entry.values.size(); ++i)
        {
            float v = entry.values[i];
            if (! isInitReset && entry.isFactory && ! entry.isInit && static_cast<int> (i) == eq::outputIndex)
                v = keepGain;
            e->params[sp[i].id] = v;
        }

        auto& bank = banks[static_cast<size_t> (activeBank)];
        for (size_t i = 0; i < sp.size() && i < bank.params.size(); ++i)
            bank.params[i] = e->params[sp[i].id];
        bank.presetBaseline = entry.values;
        bank.presetId = entry.id;
        bank.presetName = entry.name;
        bank.isUserPreset = ! entry.isFactory;
        bank.userPresetFile = entry.file;
        bank.initialized = true;

        retainedSlot.reset();
        selected = -1;
        stripOffset = 0;
        studio.changed();
    }

    void StudioEqView::projectChanged()
    {
        if (internalUpdate)
            return;
        if (overlay != nullptr && hoverPreviewBase)
        {
            hoverPreviewBase.reset();
            hoverPreviewIndex = -1;
        }
        refresh();
    }

    void StudioEqView::libraryChanged()
    {
        reloadPresets();
        if (activeOverlay == OverlayKind::presetBrowser && overlay != nullptr)
            overlay->rebuildPresetBrowserList();
        repaint();
    }

    void StudioEqView::refresh()
    {
        const auto* e = effect();
        bypassed = (e != nullptr && e->bypassed);

        std::vector<float> values;
        values.reserve (eq::specs().size());
        for (size_t i = 0; i < eq::specs().size(); ++i)
        {
            const float v = value (static_cast<int> (i));
            values.push_back (v);
            if (i < cachedParams.size())
                cachedParams[i] = v;
        }
        settings = eq::Settings::fromValues (values);

        if (e != nullptr && ! hoverPreviewBase)
            syncBankFromEffect (*e);

        const auto previous = (selected >= 0 && selected < static_cast<int> (visible.size()))
            ? std::optional<Slot> (visible[static_cast<size_t> (selected)])
            : std::nullopt;

        visible.clear();
        if (settings.lowCutOn())
            visible.push_back ({ Slot::Kind::classicLowCut, 0 });
        for (int b = 0; b < eq::bandCount; ++b)
        {
            const Slot candidate { Slot::Kind::classicBand, b };
            if (std::abs (settings.gain[static_cast<size_t> (b)]) > 0.01f || (retainedSlot && *retainedSlot == candidate))
                visible.push_back (candidate);
        }
        if (settings.highCutOn())
            visible.push_back ({ Slot::Kind::classicHighCut, 0 });
        {
            const Slot dynCandidate { Slot::Kind::dynamicBand, 0 };
            if (settings.dynamicOn() || (retainedSlot && *retainedSlot == dynCandidate))
                visible.push_back (dynCandidate);
        }
        for (int b = 0; b < eq::freeBandCount; ++b)
            if (settings.free[static_cast<size_t> (b)].shape != eq::Shape::off)
                visible.push_back ({ Slot::Kind::freeBand, b });

        std::stable_sort (visible.begin(), visible.end(), [this] (const Slot& a, const Slot& b)
        {
            return value (freqParam (a)) < value (freqParam (b));
        });

        selected = -1;
        if (previous)
        {
            for (size_t i = 0; i < visible.size(); ++i)
                if (visible[i] == *previous)
                    selected = static_cast<int> (i);
        }
        normalizeSelection();
        if (draggingNode >= static_cast<int> (visible.size()))
            draggingNode = -1;

        // Sync button visual states
        watchBtn->setActiveState (watching);
        hearBtn->setActiveState (settings.hearChange);
        linearBtn->setActiveState (settings.linearPhase);
        resonanceBtn->setActiveState (settings.resEnabled);
        resonanceBtn->setActivityGlow (settings.resEnabled && liveResMaxCutDb < -0.25f);
        resSettingsBtn->setActiveState (settings.resEnabled);
        hintsBtn->setActiveState (hintsEnabled);
        amountReadoutBtn->setLabelText (juce::String (juce::roundToInt (settings.amount * 100.0f)) + "%");
        deleteBtn->setEnabled (canDeleteCurrentPreset());
        undoBtn->setEnabled (studio.canUndo());
        redoBtn->setEnabled (studio.canRedo());

        syncLeftInspectorControls();
        rebuildCurves();
        if (activeOverlay == OverlayKind::controlsDrawer && overlay != nullptr)
            overlay->syncLiveValues();

        updateTimerState();
        repaint();
    }

    void StudioEqView::normalizeSelection()
    {
        const int count = static_cast<int> (visible.size());
        if (count <= 0)
        {
            selected = -1;
            stripOffset = 0;
            return;
        }
        if (selected < 0 || selected >= count)
        {
            selected = 0;
            for (int i = 0; i < count; ++i)
                if (gainParam (visible[static_cast<size_t> (i)]) >= 0)
                {
                    selected = i;
                    break;
                }
        }
        stripOffset = std::clamp (stripOffset, 0, std::max (0, count - 5));
        if (selected < stripOffset)
            stripOffset = selected;
        else if (selected >= stripOffset + 5)
            stripOffset = selected - 4;
    }

    void StudioEqView::syncLeftInspectorControls()
    {
        const bool hasSel = (selected >= 0 && selected < static_cast<int> (visible.size()));
        editBandBtn->setVisible (hasSel);
        removeBandBtn->setVisible (hasSel);
        emptyAddBandBtn->setVisible (! hasSel);

        stripPrevBtn->setEnabled (stripOffset > 0);
        stripNextBtn->setEnabled (stripOffset + 5 < static_cast<int> (visible.size()));

        if (! hasSel)
        {
            for (auto& fp : bandFields)
                fp->setVisible (false);
            return;
        }

        const auto& sl = visible[static_cast<size_t> (selected)];
        const auto fields = fieldsForSlot (sl);
        const auto col = slotTextColour (sl);
        const auto vt = computeTransform();
        const int n = std::min (static_cast<int> (fields.size()), 3);
        const float step = (kLeftWingW + 8.0f) / static_cast<float> (std::max (1, n));
        for (int i = 0; i < 3; ++i)
        {
            if (i < n)
            {
                bandFields[static_cast<size_t> (i)]->configure (fields[static_cast<size_t> (i)].label,
                                                                fields[static_cast<size_t> (i)].paramIndex,
                                                                col);
                bandFields[static_cast<size_t> (i)]->setBounds (vt.rect (kLeftWingX + static_cast<float> (i) * step, 498.0f, step - 8.0f, 31.0f));
                bandFields[static_cast<size_t> (i)]->setVisible (true);
            }
            else
            {
                bandFields[static_cast<size_t> (i)]->setVisible (false);
            }
        }
    }

    void StudioEqView::rebuildCurves()
    {
        // Display-only copy: EQ shape is strictly independent of Output Gain and Match level
        auto disp = settings;
        disp.outputDb = 0.0f;
        disp.matchLevel = false;

        hasMidSideSplit = false;
        for (const auto& f : disp.free)
            if (f.shape != eq::Shape::off && f.place != eq::Place::stereo)
                hasMidSideSplit = true;

        const double sr = spectrumRate > 1000.0 ? spectrumRate : 48000.0;
        const float dynGain = disp.dynamicOn() ? liveDynamicGainDb : 0.0f;

        auto midDisp = disp;
        auto sideDisp = disp;
        for (auto& f : midDisp.free)
            if (f.place == eq::Place::side)
                f.shape = eq::Shape::off;
        for (auto& f : sideDisp.free)
            if (f.place == eq::Place::mid)
                f.shape = eq::Shape::off;

        midCurve.assign (points, 0.0f);
        sideCurve.assign (points, 0.0f);

        // Compute per-band curves first, then combine respecting Mid/Side and Timing weights
        bandCurves.assign (visible.size(), std::vector<float> (points, 0.0f));
        for (size_t v = 0; v < visible.size(); ++v)
        {
            const auto& slot = visible[v];
            auto& curve = bandCurves[v];
            if (slot.kind == Slot::Kind::freeBand)
            {
                for (int i = 0; i < points; ++i)
                    curve[static_cast<size_t> (i)] = eq::freeBandResponseDb (disp, slot.index, pointHz (i, points), sr);
                continue;
            }
            auto only = disp;
            only.dynRange = 0.0f;
            only.gain.fill (0.0f);
            for (auto& f : only.free)
                f.shape = eq::Shape::off;
            if (slot.kind != Slot::Kind::classicLowCut) only.lowCut = eq::cutOffLowHz;
            if (slot.kind != Slot::Kind::classicHighCut) only.highCut = eq::cutOffHighHz;
            if (slot.kind == Slot::Kind::classicBand)
                only.gain[static_cast<size_t> (slot.index)] = disp.gain[static_cast<size_t> (slot.index)];
            const float showDyn = (slot.kind == Slot::Kind::dynamicBand) ? disp.dynRange : 0.0f;
            if (slot.kind == Slot::Kind::dynamicBand)
                only.dynRange = disp.dynRange;
            for (int i = 0; i < points; ++i)
                curve[static_cast<size_t> (i)] = eq::responseDb (only, pointHz (i, points), sr, showDyn);
        }

        // Summed curves using authoritative native responseDb (Mid and Side separated cleanly)
        for (int i = 0; i < points; ++i)
        {
            const double hz = pointHz (i, points);
            midCurve[static_cast<size_t> (i)] = eq::responseDb (midDisp, hz, sr, dynGain);
            sideCurve[static_cast<size_t> (i)] = hasMidSideSplit ? eq::responseDb (sideDisp, hz, sr, dynGain)
                                                                 : midCurve[static_cast<size_t> (i)];
        }
    }

    // =========================================================================
    // Slot / Parameter Metadata Helpers
    // =========================================================================
    int StudioEqView::freqParam (const Slot& s) const noexcept
    {
        switch (s.kind)
        {
            case Slot::Kind::freeBand:       return eq::freeFreqIndex (s.index);
            case Slot::Kind::classicLowCut:  return eq::lowCutIndex;
            case Slot::Kind::classicHighCut: return eq::highCutIndex;
            case Slot::Kind::classicBand:    return eq::freqIndex (s.index);
            case Slot::Kind::dynamicBand:    return eq::dynFreqIndex;
        }
        return -1;
    }

    int StudioEqView::gainParam (const Slot& s) const noexcept
    {
        if (s.kind == Slot::Kind::classicBand)
            return eq::gainIndex (s.index);
        if (s.kind == Slot::Kind::dynamicBand)
            return eq::dynRangeIndex;
        if (s.kind == Slot::Kind::freeBand)
        {
            const auto shape = settings.free[static_cast<size_t> (s.index)].shape;
            return (shape == eq::Shape::bell || shape == eq::Shape::lowShelf || shape == eq::Shape::highShelf)
                ? eq::freeGainIndex (s.index) : -1;
        }
        return -1;
    }

    int StudioEqView::qParam (const Slot& s) const noexcept
    {
        if (s.kind == Slot::Kind::classicBand)
            return eq::qIndex (s.index);
        if (s.kind == Slot::Kind::dynamicBand)
            return eq::dynQIndex;
        if (s.kind == Slot::Kind::freeBand)
        {
            const auto shape = settings.free[static_cast<size_t> (s.index)].shape;
            return (shape == eq::Shape::bell || shape == eq::Shape::notch) ? eq::freeQIndex (s.index) : -1;
        }
        return -1;
    }

    int StudioEqView::slopeParam (const Slot& s) const noexcept
    {
        if (s.kind == Slot::Kind::classicLowCut || s.kind == Slot::Kind::classicHighCut)
            return eq::steepIndex;
        if (s.kind == Slot::Kind::freeBand)
        {
            const auto shape = settings.free[static_cast<size_t> (s.index)].shape;
            return (shape == eq::Shape::lowCut || shape == eq::Shape::highCut) ? eq::freeSlopeIndex (s.index) : -1;
        }
        return -1;
    }

    int StudioEqView::placeParam (const Slot& s) const noexcept
    {
        return s.kind == Slot::Kind::freeBand ? eq::freePlaceIndex (s.index) : -1;
    }

    int StudioEqView::timingParam (const Slot& s) const noexcept
    {
        return s.kind == Slot::Kind::freeBand ? eq::freeTimingIndex (s.index) : -1;
    }

    std::vector<StudioEqView::BandFieldDesc> StudioEqView::fieldsForSlot (const Slot& s) const
    {
        std::vector<BandFieldDesc> f;
        f.push_back ({ "Frequency", freqParam (s) });
        if (const int g = gainParam (s); g >= 0)
            f.push_back ({ s.kind == Slot::Kind::dynamicBand ? "Range" : "Band gain", g });
        if (const int q = qParam (s); q >= 0)
            f.push_back ({ "Q", q });
        if (const int sl = slopeParam (s); sl >= 0)
            f.push_back ({ "Slope", sl });
        if (f.size() < 3)
            if (const int p = placeParam (s); p >= 0)
                f.push_back ({ "Placement", p });
        return f;
    }

    std::vector<int> StudioEqView::editParamIndicesForSlot (const Slot& s) const
    {
        if (s.kind == Slot::Kind::dynamicBand)
            return { eq::dynFreqIndex, eq::dynQIndex, eq::dynThresholdIndex, eq::dynRangeIndex, eq::dynAttackIndex, eq::dynReleaseIndex };
        if (s.kind == Slot::Kind::freeBand)
            return { eq::freeShapeIndex (s.index), eq::freeFreqIndex (s.index), eq::freeGainIndex (s.index),
                     eq::freeQIndex (s.index), eq::freeSlopeIndex (s.index), eq::freePlaceIndex (s.index), eq::freeTimingIndex (s.index) };
        std::vector<int> ids;
        for (const auto& fd : fieldsForSlot (s))
            if (fd.paramIndex >= 0)
                ids.push_back (fd.paramIndex);
        return ids;
    }

    juce::String StudioEqView::slotShortName (const Slot& s) const
    {
        switch (s.kind)
        {
            case Slot::Kind::freeBand:       return eq::shapeName (settings.free[static_cast<size_t> (s.index)].shape);
            case Slot::Kind::classicLowCut:  return "Low cut";
            case Slot::Kind::classicHighCut: return "High cut";
            case Slot::Kind::classicBand:    return s.index == 0 ? "Low shelf" : s.index == eq::bandCount - 1 ? "High shelf" : "Bell";
            case Slot::Kind::dynamicBand:    return "Dynamic";
        }
        return {};
    }

    juce::String StudioEqView::slotClassLabel (const Slot& s) const
    {
        if (s.kind == Slot::Kind::freeBand) return "Free band";
        if (s.kind == Slot::Kind::dynamicBand) return "Dynamic";
        return "Classic";
    }

    juce::String StudioEqView::slotDetail (const Slot& s) const
    {
        juce::String t = formatHz (static_cast<double> (value (freqParam (s))));
        if (const int g = gainParam (s); g >= 0)
            t << "  " << formatSignedDb (value (g), 1);
        if (const int q = qParam (s); q >= 0)
            t << "  Q " << juce::String (value (q), 2);
        return t;
    }

    // =========================================================================
    // Geometry & Hit Testing
    // =========================================================================
    juce::Rectangle<float> StudioEqView::plotArea() const
    {
        return computeTransform().rectF (kPlotDataX, kPlotDataY, kPlotDataW, kPlotDataH);
    }

    juce::Rectangle<int> StudioEqView::stripArea() const
    {
        return computeTransform().rect (22.0f, 386.0f, 916.0f, 28.0f);
    }

    float StudioEqView::xFor (double hz) const
    {
        return computeTransform().px (freqToLogicalX (hz));
    }

    double StudioEqView::hzFor (float x) const
    {
        return logicalXToFreq (computeTransform().lx (x));
    }

    float StudioEqView::yFor (float db) const
    {
        return computeTransform().py (dbToLogicalY (db, rangeDb));
    }

    float StudioEqView::dbFor (float y) const
    {
        return logicalYToDb (computeTransform().ly (y), rangeDb);
    }

    float StudioEqView::ySpectrum (float dbfs, double hz) const
    {
        const float tilt = 2.0f * static_cast<float> (std::log2 (std::max (hz, kLowHz) / 1000.0));
        const float ly = std::clamp (354.0f - (dbfs + 88.0f + tilt) * 2.63f, kPlotDataY + 2.0f, kPlotDataY + kPlotDataH);
        return computeTransform().py (ly);
    }

    juce::Point<float> StudioEqView::nodePoint (size_t v) const
    {
        const auto& slot = visible[v];
        const double hz = static_cast<double> (value (freqParam (slot)));
        float db = 0.0f;
        if (const int g = gainParam (slot); g >= 0)
            db = value (g) * settings.amount;
        else if (slot.kind == Slot::Kind::freeBand && settings.free[static_cast<size_t> (slot.index)].shape == eq::Shape::notch)
            db = -rangeDb;
        else
            db = -3.0f;

        const float lx = std::clamp (freqToLogicalX (hz), kPlotDataX + 9.0f, kPlotDataX + kPlotDataW - 9.0f);
        const float ly = std::clamp (dbToLogicalY (db, rangeDb), kPlotDataY + 11.0f, kPlotDataY + kPlotDataH - 10.0f);
        const auto vt = computeTransform();
        return { vt.px (lx), vt.py (ly) };
    }

    int StudioEqView::nodeAt (juce::Point<float> p) const
    {
        const float hitR = std::max (11.0f, 15.0f * computeTransform().s);
        int best = -1;
        float bestD = hitR;
        // Prefer currently selected node when coincident
        if (selected >= 0 && selected < static_cast<int> (visible.size()))
            if (nodePoint (static_cast<size_t> (selected)).getDistanceFrom (p) < hitR)
                return selected;
        for (size_t v = 0; v < visible.size(); ++v)
        {
            const float d = nodePoint (v).getDistanceFrom (p);
            if (d < bestD)
            {
                bestD = d;
                best = static_cast<int> (v);
            }
        }
        return best;
    }

    int StudioEqView::cardAt (juce::Point<int> p) const
    {
        const auto vt = computeTransform();
        const float lx = vt.lx (static_cast<float> (p.x));
        const float ly = vt.ly (static_cast<float> (p.y));
        if (ly < 386.0f || ly > 414.0f || lx < 50.0f || lx > 795.0f)
            return -1;
        const int shown = std::min (5, std::max (0, static_cast<int> (visible.size()) - stripOffset));
        if (shown <= 0)
            return -1;
        const float bw = std::min (181.0f, std::floor (747.0f / static_cast<float> (shown)) - 6.0f);
        for (int j = 0; j < shown; ++j)
        {
            const float cx = 50.0f + static_cast<float> (j) * (bw + 6.0f);
            if (lx >= cx && lx <= cx + bw)
                return stripOffset + j;
        }
        return -1;
    }

    int StudioEqView::spotAt (juce::Point<float> p) const
    {
        for (size_t i = 0; i < spotBoxes.size(); ++i)
            if (spotBoxes[i].contains (p))
                return static_cast<int> (i);
        return -1;
    }

    int StudioEqView::freeSlotForNewBand() const noexcept
    {
        for (int b = 0; b < eq::freeBandCount; ++b)
            if (settings.free[static_cast<size_t> (b)].shape == eq::Shape::off)
                return b;
        return -1;
    }

    int StudioEqView::addBand (eq::Shape shape, double hz, float gainDb, float q)
    {
        const int b = freeSlotForNewBand();
        if (b < 0)
        {
            studio.setMessage ("All eight free bands are in use. Remove a free band first.");
            return -1;
        }
        studio.checkpoint();
        setValue (eq::freeShapeIndex (b), static_cast<float> (shape));
        setValue (eq::freeFreqIndex (b), static_cast<float> (std::clamp (hz, kLowHz, kHighHz)));
        setValue (eq::freeGainIndex (b), std::clamp (gainDb, -24.0f, 24.0f));
        setValue (eq::freeQIndex (b), std::clamp (q, 0.3f, 18.0f));
        setValue (eq::freeSlopeIndex (b), 0.0f);
        setValue (eq::freePlaceIndex (b), 0.0f);
        setValue (eq::freeTimingIndex (b), 0.0f);
        retainedSlot.reset();
        studio.changed();
        for (size_t v = 0; v < visible.size(); ++v)
            if (visible[v] == Slot { Slot::Kind::freeBand, b })
                selected = static_cast<int> (v);
        normalizeSelection();
        syncLeftInspectorControls();
        repaint();
        return b;
    }

    void StudioEqView::removeBand (const Slot& s)
    {
        studio.checkpoint();
        retainedSlot.reset();
        switch (s.kind)
        {
            case Slot::Kind::freeBand:
                setValue (eq::freeShapeIndex (s.index), 0.0f);
                setValue (eq::freeGainIndex (s.index), 0.0f);
                break;
            case Slot::Kind::classicLowCut:
                setValue (eq::lowCutIndex, eq::cutOffLowHz);
                break;
            case Slot::Kind::classicHighCut:
                setValue (eq::highCutIndex, eq::cutOffHighHz);
                break;
            case Slot::Kind::classicBand:
                setValue (eq::gainIndex (s.index), 0.0f);
                break;
            case Slot::Kind::dynamicBand:
                setValue (eq::dynRangeIndex, 0.0f);
                break;
        }
        selected = -1;
        studio.changed();
    }

    bool StudioEqView::addDipAt (const HotSpot& spot)
    {
        const float depth = -std::clamp (spot.excessDb * 0.6f, 2.0f, 9.0f);
        return addBand (eq::Shape::bell, spot.hz, depth, spot.narrow ? 6.0f : 2.5f) >= 0;
    }

    // =========================================================================
    // Watch Mode, Spectrum, and Live Telemetry Timer
    // =========================================================================
    void StudioEqView::takeSpectrum (const std::vector<float>& mono, double rate)
    {
        const auto levels = dsp::spectrum::logLevels (dsp::spectrum::binLevels (mono), rate, points, kLowHz, kHighHz);
        spectrumRate = rate > 1000.0 ? rate : 48000.0;
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        bool anyEnergy = false;
        for (float lv : levels)
            if (lv > kSpectrumFloorDb + 1.0f)
                anyEnergy = true;
        hasSpectrumData = anyEnergy;
        if (! anyEnergy)
        {
            spectrumDb.assign (points, kSpectrumFloorDb);
            holdDb.assign (points, kSpectrumFloorDb);
            holdUntil.assign (points, now);
            spots.clear();
            spotBoxes.clear();
            return;
        }

        // All three are read together below, and Watch clears only the held line.
        if (spectrumDb.size() != levels.size() || holdDb.size() != levels.size() || holdUntil.size() != levels.size())
        {
            spectrumDb = levels;
            holdDb = levels;
            holdUntil.assign (levels.size(), now + kHoldSeconds);
        }
        else
        {
            for (size_t i = 0; i < levels.size(); ++i)
            {
                spectrumDb[i] = std::max (levels[i], spectrumDb[i] - 1.2f);
                if (levels[i] >= holdDb[i] || now > holdUntil[i])
                {
                    holdDb[i] = std::max (levels[i], now > holdUntil[i] ? holdDb[i] - 1.5f : holdDb[i]);
                    if (levels[i] >= holdDb[i] - 0.01f)
                        holdUntil[i] = now + kHoldSeconds;
                }
            }
        }

        spots.clear();
        for (const auto& found : dsp::spectrum::findHotSpots (spectrumDb, 2, kLowHz, kHighHz))
            spots.push_back ({ found.hz, found.levelDb, found.excessDb, found.narrow, juce::String (found.name), -1 });

        for (auto& spot : spots)
        {
            for (size_t v = 0; v < visible.size(); ++v)
            {
                const int g = gainParam (visible[v]);
                const double hz = static_cast<double> (value (freqParam (visible[v])));
                if (g >= 0 && value (g) < -0.5f && std::abs (std::log2 (hz / std::max (spot.hz, 1.0))) < 1.0 / 6.0)
                    spot.dippedBy = visible[v].kind == Slot::Kind::freeBand ? visible[v].index + 1 : 0;
            }
        }
    }

    void StudioEqView::holdSpectrum (const std::vector<float>& mono, double rate)
    {
        spectrumDb.clear();
        takeSpectrum (mono, rate);
        spectrumLive = false;
        rebuildCurves();
        repaint();
    }

    void StudioEqView::setPreviewResonanceCurve (const std::vector<float>& curveDb)
    {
        resCurveDb.fill (0.0f);
        for (size_t i = 0; i < resCurveDb.size() && i < curveDb.size(); ++i)
            resCurveDb[i] = curveDb[i];
        resPreviewOverride = true;
        float minCut = 0.0f;
        for (float v : resCurveDb)
            minCut = std::min (minCut, v);
        liveResMaxCutDb = minCut;
        resonanceBtn->setActivityGlow (settings.resEnabled && liveResMaxCutDb < -0.25f);
        repaint();
    }

    void StudioEqView::setPreviewOutputPeaks (float peakDbL, float peakDbR)
    {
        meterPeakDbL = peakDbL;
        meterPeakDbR = peakDbR;
        meterPreviewOverride = true;
        repaint();
    }

    void StudioEqView::setPreviewLiveState (float dynGainDb, float hitWeight)
    {
        liveDynamicGainDb = dynGainDb;
        liveHitWeight = std::clamp (hitWeight, 0.0f, 1.0f);
        liveStatePreviewOverride = true;
        rebuildCurves();
        repaint();
    }

    bool StudioEqView::isReducedMotionActive() const noexcept
    {
        if (reducedMotionOverride)
            return *reducedMotionOverride;
        return setup::reducedMotionEnabled();
    }

    void StudioEqView::updateTimerState()
    {
        if (! isShowing())
        {
            if (isTimerRunning())
                stopTimer();
            activeTimerHz = 0;
            return;
        }
        const bool needTimer = studio.isPlaying() || meterPeakDbL > -95.0f || meterPeakDbR > -95.0f;
        if (! needTimer)
        {
            if (isTimerRunning())
                stopTimer();
            activeTimerHz = 0;
            return;
        }
        const int targetHz = isReducedMotionActive() ? 4 : 30;
        if (activeTimerHz != targetHz || ! isTimerRunning())
        {
            activeTimerHz = targetHz;
            startTimerHz (targetHz);
        }
    }

    void StudioEqView::timerCallback()
    {
        if (! isShowing())
        {
            stopTimer();
            activeTimerHz = 0;
            return;
        }

        bool dirtyPlot = false;
        bool dirtyMeters = false;
        const bool playing = studio.isPlaying();

        if (playing && ! bypassed)
        {
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                if (! meterPreviewOverride)
                {
                    eq::LiveTelemetry tel {};
                    if (eq::readLiveTelemetry (*fx, tel) && tel.active)
                    {
                        const float dbL = linearToDbfs (tel.outputPeakLinearL);
                        const float dbR = linearToDbfs (tel.outputPeakLinearR);
                        const float decay = isReducedMotionActive() ? 6.0f : 1.8f;
                        meterPeakDbL = std::max (dbL, meterPeakDbL - decay);
                        meterPeakDbR = std::max (dbR, meterPeakDbR - decay);
                        dirtyMeters = true;

                        if (! liveStatePreviewOverride)
                        {
                            const bool dynChanged = std::abs (tel.dynamicGainDb - liveDynamicGainDb) > 0.08f;
                            liveDynamicGainDb = tel.dynamicGainDb;
                            liveHitWeight = tel.hitWeight;
                            liveResMaxCutDb = tel.resMaxCutDb;
                            resonanceBtn->setActivityGlow (settings.resEnabled && liveResMaxCutDb < -0.25f);
                            if (dynChanged && settings.dynamicOn())
                            {
                                rebuildCurves();
                                dirtyPlot = true;
                            }
                        }
                    }
                }

                if (settings.resEnabled && ! resPreviewOverride)
                {
                    if (eq::readResonanceCurve (*fx, resCurveDb.data(), static_cast<int> (resCurveDb.size())) > 0)
                        dirtyPlot = true;
                }

                if (watching)
                {
                    std::vector<float> mono (static_cast<size_t> (dsp::spectrum::fftSize));
                    const int got = eq::readInput (*fx, mono.data(), static_cast<int> (mono.size()));
                    if (got >= 1024)
                    {
                        mono.resize (static_cast<size_t> (got));
                        const double sr = studio.player().sampleRateInUse() > 0.0 ? studio.player().sampleRateInUse() : 48000.0;
                        takeSpectrum (mono, sr);
                        spectrumLive = true;
                        dirtyPlot = true;
                    }
                }
            }
        }
        else if (! meterPreviewOverride)
        {
            if (meterPeakDbL > -115.0f || meterPeakDbR > -115.0f)
            {
                meterPeakDbL = std::max (-120.0f, meterPeakDbL - 4.0f);
                meterPeakDbR = std::max (-120.0f, meterPeakDbR - 4.0f);
                dirtyMeters = true;
            }
            if (spectrumLive)
            {
                spectrumLive = false;
                dirtyPlot = true;
            }
        }

        if (dirtyPlot || dirtyMeters)
            repaint();
        if (! playing && meterPeakDbL <= -115.0f && meterPeakDbR <= -115.0f)
            updateTimerState();
    }

    // =========================================================================
    // Layout & Static Grid Cache
    // =========================================================================
    void StudioEqView::resized()
    {
        const auto vt = computeTransform();
        constexpr float hScale = 1.11628f;

        // Header (exact scaled positions matching 960x646 artboard)
        identityBtn->setBounds (vt.rect (10.0f * hScale, 9.0f * hScale, 200.0f * hScale, 36.0f * hScale));
        prevPresetBtn->setBounds (vt.rect (216.0f * hScale, 10.0f * hScale, 34.0f * hScale, 33.0f * hScale));
        presetBtn->setBounds (vt.rect (250.0f * hScale, 10.0f * hScale, 215.0f * hScale, 33.0f * hScale));
        nextPresetBtn->setBounds (vt.rect (465.0f * hScale, 10.0f * hScale, 34.0f * hScale, 33.0f * hScale));
        restoreBtn->setBounds (vt.rect (506.0f * hScale, 10.0f * hScale, 34.0f * hScale, 33.0f * hScale));
        abBtn->setBounds (vt.rect (561.0f * hScale, 10.0f * hScale, 72.0f * hScale, 33.0f * hScale));
        copyBankBtn->setBounds (vt.rect (640.0f * hScale, 10.0f * hScale, 65.0f * hScale, 33.0f * hScale));
        activeBtn->setBounds (vt.rect (800.0f * hScale, 16.0f * hScale, 44.0f * hScale, 21.0f * hScale));

        // Plot toolbar (y = 78, h = 27)
        watchBtn->setBounds (vt.rect (23.0f, 78.0f, 87.0f, 27.0f));
        hearBtn->setBounds (vt.rect (117.0f, 78.0f, 136.0f, 27.0f));
        linearBtn->setBounds (vt.rect (260.0f, 78.0f, 105.0f, 27.0f));
        resonanceBtn->setBounds (vt.rect (372.0f, 78.0f, 99.0f, 27.0f));
        resSettingsBtn->setBounds (vt.rect (472.0f, 78.0f, 31.0f, 27.0f));
        hintsBtn->setBounds (vt.rect (519.0f, 78.0f, 83.0f, 27.0f));
        rangeControl->setBounds (vt.rect (742.0f, 77.0f, 193.0f, 29.0f));

        // Band strip controls (y = 386, h = 28)
        stripPrevBtn->setBounds (vt.rect (22.0f, 386.0f, 24.0f, 28.0f));
        stripNextBtn->setBounds (vt.rect (794.0f, 386.0f, 22.0f, 28.0f));
        addBandBtn->setBounds (vt.rect (822.0f, 386.0f, 114.0f, 28.0f));

        // Left inspector wing (x 28..334)
        editBandBtn->setBounds (vt.rect (28.0f, 545.0f, 150.0f, 31.0f));
        removeBandBtn->setBounds (vt.rect (186.0f, 545.0f, 148.0f, 31.0f));
        emptyAddBandBtn->setBounds (vt.rect (110.0f, 515.0f, 145.0f, 32.0f));
        syncLeftInspectorControls();

        // Center Gain column (x 357..603, knob centered at (480, 504), readout at (434, 561, 92, 26))
        gainKnob->setBounds (vt.rect (406.0f, 434.0f, 148.0f, 125.0f));
        gainReadout->setBounds (vt.rect (kGainReadoutX, kGainReadoutY, kGainReadoutW, kGainReadoutH));

        // Right inspector wing (x 626..926)
        amountReadoutBtn->setBounds (vt.rect (842.0f, 448.0f, 84.0f, 20.0f));
        amountSlider->setBounds (vt.rect (621.0f, 466.0f, 311.0f, 24.0f));
        matchSwitch->setBounds (vt.rect (891.0f, 497.0f, 35.0f, 18.0f));

        // Footer (y = 605..644)
        controlsBtn->setBounds (vt.rect (12.0f, 614.0f, 118.0f, 25.0f));
        initBtn->setBounds (vt.rect (135.0f, 613.0f, 43.0f, 27.0f));
        saveBtn->setBounds (vt.rect (182.0f, 613.0f, 62.0f, 27.0f));
        deleteBtn->setBounds (vt.rect (246.0f, 613.0f, 58.0f, 27.0f));
        helpBtn->setBounds (vt.rect (313.0f, 613.0f, 66.0f, 27.0f));
        lookBtn->setBounds (vt.rect (392.0f, 613.0f, 168.0f, 27.0f));
        undoBtn->setBounds (vt.rect (572.0f, 613.0f, 36.0f, 27.0f));
        redoBtn->setBounds (vt.rect (610.0f, 613.0f, 36.0f, 27.0f));
        zoomBtn->setBounds (vt.rect (809.0f, 613.0f, 99.0f, 27.0f));
        resizeGrip->setBounds (vt.rect (914.0f, 611.0f, 34.0f, 30.0f));

        if (overlay != nullptr)
            overlay->setBounds (getLocalBounds());

        cachedGridW = 0; // invalidate static grid cache
    }

    void StudioEqView::lookAndFeelChanged()
    {
        cachedGridW = 0;
        syncLeftInspectorControls();
        repaint();
    }

    void StudioEqView::visibilityChanged() { updateTimerState(); }
    void StudioEqView::parentHierarchyChanged() { updateTimerState(); }

    void StudioEqView::ensureGridCache (const ViewTransform& vt) const
    {
        const auto screenRect = vt.rect (22.0f, 114.0f, 916.0f, 265.0f);
        const int w = std::max (1, screenRect.getWidth());
        const int h = std::max (1, screenRect.getHeight());
        const auto lookId = currentLook().id;
        if (cachedGridImage.isValid() && cachedGridW == w && cachedGridH == h
            && cachedGridRange == rangeDb && cachedGridLookId == lookId)
            return;

        cachedGridImage = juce::Image (juce::Image::ARGB, w, h, true);
        cachedGridW = w;
        cachedGridH = h;
        cachedGridRange = rangeDb;
        cachedGridLookId = lookId;

        juce::Graphics g (cachedGridImage);
        const float s = vt.s;
        const float ox = static_cast<float> (screenRect.getX());
        const float oy = static_cast<float> (screenRect.getY());

        // Dark screen backing with subtle vertical gradient
        juce::ColourGradient bg (plotScreenTopColour(), 0.0f, 0.0f, plotScreenBottomColour(), 0.0f, static_cast<float> (h), false);
        g.setGradientFill (bg);
        g.fillRoundedRectangle (0.0f, 0.0f, static_cast<float> (w), static_cast<float> (h), 7.0f * s);

        const float dataTop = vt.py (kPlotDataY) - oy;
        const float dataBot = vt.py (kPlotDataY + kPlotDataH) - oy;
        const float dataLeft = vt.px (kPlotDataX) - ox;
        const float dataRight = vt.px (kPlotDataX + kPlotDataW) - ox;

        // Vertical frequency grid lines
        constexpr double freqs[] { 20, 30, 40, 50, 60, 70, 80, 90, 100, 150, 200, 300, 400, 500, 600, 700, 800, 900,
                                   1000, 1500, 2000, 3000, 4000, 5000, 6000, 7000, 8000, 9000, 10000, 15000, 20000 };
        const auto isMajor = [] (double f) noexcept
        {
            return f == 20.0 || f == 50.0 || f == 100.0 || f == 200.0 || f == 500.0
                || f == 1000.0 || f == 2000.0 || f == 5000.0 || f == 10000.0 || f == 20000.0;
        };
        const float freqFontSz = std::clamp (11.2f * s, 7.0f, 20.0f);
        for (double f : freqs)
        {
            const float x = vt.px (freqToLogicalX (f)) - ox;
            const bool maj = isMajor (f);
            g.setColour (maj ? plotGridMajorColour() : plotGridMinorColour());
            g.drawVerticalLine (juce::roundToInt (x), dataTop, dataBot);
            if (maj)
            {
                const juce::String lbl = f >= 1000.0 ? (juce::String (juce::roundToInt (f / 1000.0)) + "k")
                                                     : juce::String (juce::roundToInt (f));
                g.setColour (plotAxisLabelColour());
                g.setFont (font (freqFontSz, Weight::medium));
                g.drawText (lbl, juce::Rectangle<float> (x - 22.0f * s, dataBot + 3.0f * s, 44.0f * s, 18.0f * s),
                            juce::Justification::centred);
            }
        }

        // Horizontal dB grid lines (-range..+range in 8 steps, labels on left)
        const float dbFontSz = std::clamp (10.8f * s, 6.8f, 19.0f);
        for (int k = -4; k <= 4; ++k)
        {
            const float db = rangeDb * static_cast<float> (k) * 0.25f;
            const float y = vt.py (dbToLogicalY (db, rangeDb)) - oy;
            g.setColour (k == 0 ? plotZeroLineColour() : plotGridMajorColour().withAlpha (0.75f));
            g.fillRect (dataLeft, y, dataRight - dataLeft, k == 0 ? std::max (1.0f, 1.0f * s) : 0.75f);
            if (k % 2 == 0)
            {
                juce::String lbl;
                if (k == 0)
                    lbl = "0";
                else
                {
                    const int dec = (rangeDb < 6.0f && (k == 2 || k == -2)) ? 1 : 0;
                    lbl = (k > 0 ? "+" : "-") + juce::String (std::abs (db), dec);
                }
                const float ly = std::clamp (y - 7.5f * s, dataTop, dataBot - 13.0f * s);
                g.setColour (plotAxisLabelColour());
                g.setFont (font (dbFontSz, Weight::medium));
                g.drawText (lbl, juce::Rectangle<float> (2.0f * s, ly, dataLeft - 8.0f * s, 15.0f * s),
                            juce::Justification::centredRight);
            }
        }

        // Border
        g.setColour (cardHairlineColour());
        g.drawRoundedRectangle (0.5f, 0.5f, static_cast<float> (w) - 1.0f, static_cast<float> (h) - 1.0f, 7.0f * s, 1.0f);
    }

    // =========================================================================
    // Painting
    // =========================================================================
    void StudioEqView::paint (juce::Graphics& g)
    {
        const auto vt = computeTransform();
        g.fillAll (colour::canvas);

        // Outer chassis
        const auto outer = vt.rectF (1.0f, 1.0f, 958.0f, 644.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (outer, 14.0f * vt.s);
        g.setColour (cardStrokeColour());
        g.drawRoundedRectangle (outer, 14.0f * vt.s, 1.2f);

        paintHeader (g, vt);
        paintPlotPanel (g, vt);
        paintInspector (g, vt);
        paintFooter (g, vt);
    }

    void StudioEqView::paintHeader (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;
        constexpr float hs = 1.11628f;

        // Header backing
        g.setColour (colour::panel);
        g.fillRoundedRectangle (vt.rectF (2.0f, 2.0f, 956.0f, 55.0f), 12.0f * s);
        g.fillRect (vt.rectF (2.0f, 42.0f, 956.0f, 15.0f));
        g.setColour (cardHairlineColour());
        g.fillRect (vt.px (3.0f), vt.py (58.0f), 954.0f * s, 1.0f);

        // Identity badge (waveform icon)
        const auto badge = vt.rectF (13.0f * hs, 10.0f * hs, 33.0f * hs, 33.0f * hs);
        g.setColour (colour::panel.interpolatedWith (colour::accent, 0.12f));
        g.fillRoundedRectangle (badge, 8.5f * s);
        g.setColour (colour::panel.interpolatedWith (colour::accent, 0.34f));
        g.drawRoundedRectangle (badge, 8.5f * s, 1.0f);
        const float waveSz = std::clamp (24.0f * s, 12.0f, 44.0f);
        tabler::draw (g, tabler::Icon::waveform, badge.withSizeKeepingCentre (waveSz, waveSz), colour::accent, 1.9f);

        // Title & subtitle
        const bool compact = (s < 0.70f);
        g.setColour (colour::text);
        g.setFont (font (std::clamp ((compact ? 21.0f : 18.6f) * s, 10.0f, 34.0f), Weight::semibold));
        g.drawText ("Mr Studio EQ",
                    vt.rectF (55.0f * hs, (compact ? 12.0f : 9.0f) * hs, 158.0f * hs, (compact ? 30.0f : 22.0f) * hs),
                    juce::Justification::centredLeft, true);
        if (! compact)
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.1f * s, 6.5f, 20.0f), Weight::medium));
            g.drawText ("Adaptive studio equalizer",
                        vt.rectF (55.0f * hs, 30.0f * hs, 160.0f * hs, 15.0f * hs),
                        juce::Justification::centredLeft, true);
        }

        // Preset bar container + internal separators
        const auto pBar = vt.rectF (216.0f * hs, 10.0f * hs, 283.0f * hs, 33.0f * hs);
        g.setColour (colour::control);
        g.fillRoundedRectangle (pBar, 7.5f * s);
        g.setColour (cardStrokeColour());
        g.drawRoundedRectangle (pBar, 7.5f * s, 1.0f);
        g.setColour (cardHairlineColour());
        g.drawVerticalLine (juce::roundToInt (vt.px (250.0f * hs)), vt.py (15.0f * hs), vt.py (38.0f * hs));
        g.drawVerticalLine (juce::roundToInt (vt.px (465.0f * hs)), vt.py (15.0f * hs), vt.py (38.0f * hs));

        // Vertical dividers around A/B and Active
        g.drawVerticalLine (juce::roundToInt (vt.px (550.0f * hs)), vt.py (13.0f * hs), vt.py (40.0f * hs));
        g.drawVerticalLine (juce::roundToInt (vt.px (716.0f * hs)), vt.py (13.0f * hs), vt.py (40.0f * hs));

        // Active / Bypassed text label
        g.setColour (bypassed ? colour::textDim : colour::text);
        g.setFont (font (std::clamp (14.0f * s, 8.0f, 26.0f), Weight::semibold));
        const juce::String activeLabel = bypassed ? (compact ? "Bypass" : "Bypassed") : "Active";
        g.drawText (activeLabel, vt.rectF (722.0f * hs, 12.0f * hs, 69.0f * hs, 30.0f * hs), juce::Justification::centredRight);
    }

    void StudioEqView::paintPlotPanel (juce::Graphics& g, const ViewTransform& vt)
    {
        const float s = vt.s;
        const auto card = vt.rectF (12.0f, 68.0f, 936.0f, 354.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (card, 10.0f * s);
        g.setColour (cardHairlineColour());
        g.drawRoundedRectangle (card, 10.0f * s, 1.0f);

        // Toolbar divider and "Peak 3 s" dotted legend
        g.setColour (cardHairlineColour());
        g.drawVerticalLine (juce::roundToInt (vt.px (621.0f)), vt.py (83.0f), vt.py (100.0f));
        {
            juce::Path dashSrc, dashed;
            dashSrc.startNewSubPath (vt.px (638.0f), vt.py (91.0f));
            dashSrc.lineTo (vt.px (657.0f), vt.py (91.0f));
            const float dashes[] { 2.0f * s, 4.0f * s };
            juce::PathStrokeType (1.5f * s).createDashedStroke (dashed, dashSrc, dashes, 2);
            g.setColour (colour::textDim);
            g.fillPath (dashed);
            g.setFont (font (std::clamp (11.6f * s, 7.0f, 21.0f), Weight::medium));
            g.drawText ("Peak 3 s", vt.rectF (664.0f, 80.0f, 70.0f, 22.0f), juce::Justification::centredLeft);
        }

        paintPlot (g, vt);
        paintStrip (g, vt);
    }

    void StudioEqView::paintPlot (juce::Graphics& g, const ViewTransform& vt)
    {
        const float s = vt.s;
        ensureGridCache (vt);
        const auto screenRect = vt.rect (22.0f, 114.0f, 916.0f, 265.0f);
        g.drawImageAt (cachedGridImage, screenRect.getX(), screenRect.getY());

        const auto p = vt.rectF (kPlotDataX, kPlotDataY, kPlotDataW, kPlotDataH);
        const float step = p.getWidth() / static_cast<float> (points - 1);
        auto xAt = [&p, step] (int i) noexcept { return p.getX() + step * static_cast<float> (i); };
        const float zeroY = vt.py (kPlotZeroY);

        {
            juce::Graphics::ScopedSaveState clipState (g);
            g.reduceClipRegion (p.toNearestInt());

            // 1. Live / held input spectrum (ONLY when real spectrum data exists)
            if (hasSpectrumData && spectrumDb.size() == static_cast<size_t> (points))
            {
                juce::Path fill, strokePath, holdPath;
                const auto mint = plotSpectrumMintColour();
                fill.startNewSubPath (p.getX(), p.getBottom());
                for (int i = 0; i < points; ++i)
                {
                    const float x = xAt (i);
                    const double hz = pointHz (i, points);
                    const float y = ySpectrum (spectrumDb[static_cast<size_t> (i)], hz);
                    fill.lineTo (x, y);
                    if (i == 0) strokePath.startNewSubPath (x, y);
                    else strokePath.lineTo (x, y);

                    if (holdDb.size() == static_cast<size_t> (points))
                    {
                        const float hy = ySpectrum (holdDb[static_cast<size_t> (i)], hz);
                        if (i == 0) holdPath.startNewSubPath (x, hy);
                        else holdPath.lineTo (x, hy);
                    }
                }
                fill.lineTo (p.getRight(), p.getBottom());
                fill.closeSubPath();

                juce::ColourGradient sea (mint.withAlpha (0.52f), p.getX(), p.getY(),
                                          mint.withAlpha (0.06f), p.getX(), p.getBottom(), false);
                sea.addColour (0.5, mint.withAlpha (0.26f));
                g.setGradientFill (sea);
                g.fillPath (fill);

                g.setColour (mint.withAlpha (0.72f));
                g.strokePath (strokePath, juce::PathStrokeType (std::max (0.9f, 1.05f * s)));

                if (holdDb.size() == static_cast<size_t> (points))
                {
                    juce::Path dashed;
                    const float dashes[] { 1.5f * s, 3.8f * s };
                    juce::PathStrokeType (std::max (0.8f, 1.0f * s)).createDashedStroke (dashed, holdPath, dashes, 2);
                    g.setColour (mint.interpolatedWith (colour::pianoWhite, 0.55f).withAlpha (0.52f));
                    g.fillPath (dashed);
                }
            }

            // 2. Per-band contribution fills & thin colored strokes
            if (! bypassed)
            {
                for (size_t v = 0; v < visible.size() && v < bandCurves.size(); ++v)
                {
                    const auto& sl = visible[v];
                    const auto c = slotColour (sl);
                    const bool sel = (static_cast<int> (v) == selected);
                    const bool isDashed = (sl.kind == Slot::Kind::dynamicBand)
                                       || (sl.kind == Slot::Kind::freeBand && settings.free[static_cast<size_t> (sl.index)].timing != eq::Timing::always);

                    juce::Path fill, strokePath;
                    fill.startNewSubPath (p.getX(), zeroY);
                    for (int i = 0; i < points; ++i)
                    {
                        const float x = xAt (i);
                        const float y = yFor (bandCurves[v][static_cast<size_t> (i)]);
                        fill.lineTo (x, y);
                        if (i == 0) strokePath.startNewSubPath (x, y);
                        else strokePath.lineTo (x, y);
                    }
                    fill.lineTo (p.getRight(), zeroY);
                    fill.closeSubPath();

                    g.setColour (c.withAlpha (sel ? 0.27f : 0.12f));
                    g.fillPath (fill);

                    g.setColour (c.withAlpha (sel ? 0.92f : 0.56f));
                    if (isDashed)
                    {
                        juce::Path dPath;
                        const float dashes[] { 5.0f * s, 4.0f * s };
                        juce::PathStrokeType (sel ? 1.35f * s : 0.90f * s).createDashedStroke (dPath, strokePath, dashes, 2);
                        g.fillPath (dPath);
                    }
                    else
                    {
                        g.strokePath (strokePath, juce::PathStrokeType (sel ? 1.35f * s : 0.90f * s));
                    }
                }
            }

            // 3. Adaptive Resonance live attenuation overlay
            if (settings.resEnabled && ! bypassed)
            {
                const auto resCol = plotResonanceColour();
                const float xLo = xFor (std::min (settings.resLowHz, settings.resHighHz));
                const float xHi = xFor (std::max (settings.resLowHz, settings.resHighHz));
                g.setColour (resCol.withAlpha (0.35f));
                g.drawVerticalLine (juce::roundToInt (xLo), p.getY(), p.getBottom());
                g.drawVerticalLine (juce::roundToInt (xHi), p.getY(), p.getBottom());

                juce::Path resFill, resStroke;
                resFill.startNewSubPath (p.getX(), zeroY);
                for (int i = 0; i < eq::resCurvePoints; ++i)
                {
                    const double frac = static_cast<double> (i) / static_cast<double> (eq::resCurvePoints - 1);
                    const double hz = kLowHz * std::pow (kHighHz / kLowHz, frac);
                    const float x = xFor (hz);
                    const float y = yFor (resCurveDb[static_cast<size_t> (i)]);
                    resFill.lineTo (x, y);
                    if (i == 0) resStroke.startNewSubPath (x, y);
                    else resStroke.lineTo (x, y);
                }
                resFill.lineTo (p.getRight(), zeroY);
                resFill.closeSubPath();
                g.setColour (resCol.withAlpha (0.20f));
                g.fillPath (resFill);
                g.setColour (resCol.withAlpha (0.95f));
                g.strokePath (resStroke, juce::PathStrokeType (std::max (1.1f, 1.35f * s)));
            }

            // 4. Summed EQ curves (Mid solid accent, Side dashed violet when Mid/Side active)
            if (hasMidSideSplit && ! bypassed && sideCurve.size() == static_cast<size_t> (points))
            {
                juce::Path sPath, sDashed;
                for (int i = 0; i < points; ++i)
                {
                    const float x = xAt (i);
                    const float y = yFor (sideCurve[static_cast<size_t> (i)]);
                    if (i == 0) sPath.startNewSubPath (x, y);
                    else sPath.lineTo (x, y);
                }
                const float dashes[] { 4.0f * s, 3.0f * s };
                juce::PathStrokeType (1.7f * s).createDashedStroke (sDashed, sPath, dashes, 2);
                g.setColour (plotSideCurveColour());
                g.fillPath (sDashed);
            }

            if (midCurve.size() == static_cast<size_t> (points))
            {
                juce::Path total;
                for (int i = 0; i < points; ++i)
                {
                    const float x = xAt (i);
                    const float y = bypassed ? zeroY : yFor (midCurve[static_cast<size_t> (i)]);
                    if (i == 0) total.startNewSubPath (x, y);
                    else total.lineTo (x, y);
                }
                const auto curveCol = plotCurveAccentColour();
                g.setColour (curveCol.withAlpha (0.10f));
                g.strokePath (total, juce::PathStrokeType (6.0f * s));
                g.setColour (curveCol);
                g.strokePath (total, juce::PathStrokeType (std::max (1.6f, 2.25f * s)));
            }
        }

        // 5. Split Mid / Side legend badge (top right)
        if (hasMidSideSplit)
        {
            const auto box = vt.rectF (771.0f, 125.0f, 145.0f, 23.0f);
            g.setColour (plotBadgeBgColour());
            g.fillRoundedRectangle (box, 5.0f * s);
            g.setColour (plotBadgeBorderColour());
            g.drawRoundedRectangle (box, 5.0f * s, 1.0f);
            g.setFont (font (std::clamp (12.0f * s, 7.5f, 20.0f), Weight::semibold));
            g.setColour (plotCurveAccentColour());
            g.drawText ("Mid", vt.rectF (777.0f, 125.0f, 56.0f, 23.0f), juce::Justification::centred);
            g.setColour (plotSideCurveColour());
            g.drawText ("Side " + utf8Middot() + utf8Middot() + utf8Middot(), vt.rectF (833.0f, 125.0f, 78.0f, 23.0f), juce::Justification::centred);
        }

        // 6. Status badge (Removed signal / Hear the change / Spectrum held)
        const bool showRemoved = (settings.resEnabled && settings.resListen);
        const bool showHear = (! showRemoved && settings.hearChange);
        const bool showHeld = (! showRemoved && ! showHear && ! watching && hasSpectrumData);
        if (showRemoved || showHear || showHeld)
        {
            const auto box = vt.rectF (61.0f, 124.0f, 138.0f, 25.0f);
            g.setColour (plotBadgeBgColour());
            g.fillRoundedRectangle (box, 5.0f * s);
            g.setColour (plotBadgeBorderColour());
            g.drawRoundedRectangle (box, 5.0f * s, 1.0f);
            g.setColour (showRemoved ? plotResonanceColour() : plotCurveAccentColour());
            g.setFont (font (std::clamp (12.0f * s, 7.5f, 20.0f), Weight::semibold));
            g.drawText (showRemoved ? "Removed signal" : showHear ? "Hear the change" : "Spectrum held",
                        box, juce::Justification::centred);
        }

        // 7. Corrective Hints (max 2 non-overlapping, suppressed when obscuring nodes/split/status)
        spotBoxes.clear();
        if (hintsEnabled && watching && hasSpectrumData && ! hasMidSideSplit && ! showRemoved && ! showHear)
        {
            const auto mint = plotSpectrumMintColour();
            for (const auto& sp : spots)
            {
                if (spotBoxes.size() >= 2)
                    break;
                const float sx = xFor (sp.hz);
                if (sx < p.getX() || sx > p.getRight())
                    continue;
                const float lx = std::clamp (freqToLogicalX (sp.hz) - 85.0f, 60.0f, 742.0f);
                const auto box = vt.rectF (lx, 126.0f, 170.0f, 28.0f);
                bool overlaps = false;
                for (const auto& prev : spotBoxes)
                    if (prev.expanded (6.0f * s).intersects (box))
                        overlaps = true;
                for (size_t v = 0; v < visible.size() && ! overlaps; ++v)
                    if (box.expanded (10.0f * s).contains (nodePoint (v)))
                        overlaps = true;
                if (overlaps)
                    continue;

                const float specY = std::clamp (ySpectrum (sp.levelDb, sp.hz), box.getBottom() + 6.0f * s, vt.py (290.0f));
                {
                    juce::Path stem, dashed;
                    stem.startNewSubPath (sx, box.getBottom());
                    stem.lineTo (sx, specY);
                    const float dashes[] { 2.0f * s, 3.0f * s };
                    juce::PathStrokeType (1.0f * s).createDashedStroke (dashed, stem, dashes, 2);
                    g.setColour (plotAxisLabelColour().withAlpha (0.75f));
                    g.fillPath (dashed);
                }

                g.setColour (plotBadgeBgColour());
                g.fillRoundedRectangle (box, 6.0f * s);
                g.setColour (plotBadgeBorderColour());
                g.drawRoundedRectangle (box, 6.0f * s, 1.0f);

                const float fSz = std::clamp (11.6f * s, 7.2f, 20.0f);
                g.setColour (colour::pianoWhite);
                g.setFont (font (fSz, Weight::semibold));
                const juce::String nameText = (sp.narrow ? "Ring  " : "Build-up  ") + formatHz (std::round (sp.hz));
                g.drawText (nameText, box.withTrimmedLeft (9.0f * s).withTrimmedRight (46.0f * s), juce::Justification::centredLeft, true);

                g.setColour (sp.dippedBy >= 0 ? plotAxisLabelColour() : mint);
                g.drawText (sp.dippedBy >= 0 ? "Dipped" : "+ Dip", box.withTrimmedRight (9.0f * s), juce::Justification::centredRight);
                spotBoxes.push_back (box);
            }
        }

        // 8. Numbered band nodes (selection outer ring + crisp white inner ring)
        for (size_t v = 0; v < visible.size(); ++v)
        {
            const auto pt = nodePoint (v);
            const auto c = slotColour (visible[v]);
            const bool sel = (static_cast<int> (v) == selected);
            if (sel)
            {
                const float rHalo = 15.0f * s;
                const float rRing = 12.0f * s;
                g.setColour (plotScreenTopColour());
                g.fillEllipse (pt.x - rHalo, pt.y - rHalo, rHalo * 2.0f, rHalo * 2.0f);
                g.setColour (c);
                g.drawEllipse (pt.x - rHalo, pt.y - rHalo, rHalo * 2.0f, rHalo * 2.0f, 1.5f * s);
                g.setColour (colour::pianoWhite);
                g.drawEllipse (pt.x - rRing, pt.y - rRing, rRing * 2.0f, rRing * 2.0f, 1.3f * s);
            }
            const float rCore = (sel ? 10.0f : 9.5f) * s;
            g.setColour (c);
            g.fillEllipse (pt.x - rCore, pt.y - rCore, rCore * 2.0f, rCore * 2.0f);
            g.setColour (plotScreenTopColour());
            g.drawEllipse (pt.x - rCore, pt.y - rCore, rCore * 2.0f, rCore * 2.0f, 1.4f * s);

            g.setColour (colour::pianoBlack);
            g.setFont (font (std::clamp (11.5f * s, 7.2f, 20.0f), Weight::semibold));
            g.drawText (juce::String (static_cast<int> (v) + 1),
                        juce::Rectangle<float> (rCore * 2.0f, rCore * 2.0f).withCentre (pt),
                        juce::Justification::centred);
        }

        // 9. Empty-state prompt when zero bands exist
        if (visible.empty())
        {
            const auto emptyBox = vt.rectF (335.0f, 185.0f, 290.0f, 28.0f);
            g.setColour (plotBadgeBgColour());
            g.fillRoundedRectangle (emptyBox, 6.0f * s);
            g.setColour (plotBadgeBorderColour());
            g.drawRoundedRectangle (emptyBox, 6.0f * s, 1.0f);
            g.setColour (colour::pianoWhite);
            g.setFont (font (std::clamp (12.8f * s, 7.5f, 22.0f), Weight::medium));
            g.drawText ("Double-click the graph to add a band", emptyBox, juce::Justification::centred);
        }

        // 10. Hover cursor crosshair & readout pill
        if (hoverInPlot && p.contains (hoverPoint) && draggingNode < 0)
        {
            const double hz = hzFor (hoverPoint.x);
            const float db = dbFor (hoverPoint.y);
            g.setColour (plotZeroLineColour().withAlpha (0.55f));
            g.drawVerticalLine (juce::roundToInt (hoverPoint.x), p.getY(), p.getBottom());

            juce::String txt = formatHz (hz) + " " + utf8Middot() + " " + noteForHz (hz) + " " + utf8Middot() + " " + formatSignedDb (db, 1);
            const float fSz = std::clamp (11.5f * s, 7.5f, 20.0f);
            const float tw = static_cast<float> (juce::GlyphArrangement::getStringWidthInt (monoFont (fSz), txt)) + 16.0f * s;
            const float th = 22.0f * s;
            const float cx = std::clamp (hoverPoint.x, p.getX() + tw * 0.5f + 4.0f * s, p.getRight() - tw * 0.5f - 4.0f * s);
            const float cy = (hoverPoint.y > p.getBottom() - 40.0f * s) ? (hoverPoint.y - 26.0f * s) : (hoverPoint.y + 20.0f * s);
            const auto box = juce::Rectangle<float> (tw, th).withCentre ({ cx, cy });
            g.setColour (plotBadgeBgColour().withAlpha (0.95f));
            g.fillRoundedRectangle (box, 5.0f * s);
            g.setColour (plotBadgeBorderColour());
            g.drawRoundedRectangle (box, 5.0f * s, 1.0f);
            g.setColour (colour::pianoWhite);
            g.setFont (monoFont (fSz));
            g.drawText (txt, box, juce::Justification::centred);
        }
    }

    void StudioEqView::paintStrip (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;
        const int total = static_cast<int> (visible.size());
        const int shown = std::min (5, std::max (0, total - stripOffset));
        if (shown <= 0)
            return;

        const float bw = std::min (181.0f, std::floor (747.0f / static_cast<float> (shown)) - 6.0f);
        for (int j = 0; j < shown; ++j)
        {
            const int vIdx = stripOffset + j;
            const auto& sl = visible[static_cast<size_t> (vIdx)];
            const bool isSel = (vIdx == selected);
            const auto dotCol = slotColour (sl);
            const auto txtCol = slotTextColour (sl);
            const float lx = 50.0f + static_cast<float> (j) * (bw + 6.0f);
            const auto card = vt.rectF (lx, 386.0f, bw, 28.0f);

            const auto bg = isSel ? colour::panel.interpolatedWith (txtCol, 0.12f) : colour::control;
            const auto bd = isSel ? colour::panel.interpolatedWith (txtCol, 0.65f) : cardHairlineColour();
            g.setColour (bg);
            g.fillRoundedRectangle (card, 6.0f * s);
            g.setColour (bd);
            g.drawRoundedRectangle (card.reduced (0.5f), 6.0f * s, 1.0f);

            // Numbered circle badge
            const float br = 8.0f * s;
            const float bx = card.getX() + 15.0f * s;
            const float by = card.getCentreY();
            g.setColour (dotCol);
            g.fillEllipse (bx - br, by - br, br * 2.0f, br * 2.0f);
            g.setColour (colour::pianoBlack);
            g.setFont (font (std::clamp (10.4f * s, 6.5f, 18.0f), Weight::semibold));
            g.drawText (juce::String (vIdx + 1), juce::Rectangle<float> (br * 2.0f, br * 2.0f).withCentre ({ bx, by }), juce::Justification::centred);

            // Band name + right-aligned Hz
            const float fSz = std::clamp (11.6f * s, 7.0f, 20.0f);
            const juce::String hzStr = formatHz (static_cast<double> (value (freqParam (sl))));
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.2f * s, 6.8f, 19.0f), Weight::medium));
            const float hzW = std::min (card.getWidth() * 0.42f, 64.0f * s);
            g.drawText (hzStr, card.withTrimmedRight (8.0f * s).removeFromRight (hzW), juce::Justification::centredRight, true);

            g.setColour (isSel ? txtCol : colour::text);
            g.setFont (font (fSz, Weight::semibold));
            g.drawText (slotShortName (sl),
                        card.withTrimmedLeft (28.0f * s).withTrimmedRight (hzW + 10.0f * s),
                        juce::Justification::centredLeft, true);
        }
    }

    void StudioEqView::paintInspector (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;
        const auto card = vt.rectF (12.0f, 432.0f, 936.0f, 163.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (card, 10.0f * s);
        g.setColour (cardHairlineColour());
        g.drawRoundedRectangle (card, 10.0f * s, 1.0f);

        // Exact 246 px center Gain column dividers at x = 357 and x = 603
        g.drawVerticalLine (juce::roundToInt (vt.px (kGainColLeft)), vt.py (451.0f), vt.py (576.0f));
        g.drawVerticalLine (juce::roundToInt (vt.px (kGainColRight)), vt.py (451.0f), vt.py (576.0f));

        // ---- LEFT WING (x 28..334): Selected band header & field labels ----
        if (selected >= 0 && selected < static_cast<int> (visible.size()))
        {
            const auto& sl = visible[static_cast<size_t> (selected)];
            const auto dotCol = slotColour (sl);
            const float br = 10.0f * s;
            const float bx = vt.px (39.0f);
            const float by = vt.py (457.0f);
            g.setColour (dotCol);
            g.fillEllipse (bx - br, by - br, br * 2.0f, br * 2.0f);
            g.setColour (colour::pianoBlack);
            g.setFont (font (std::clamp (11.5f * s, 7.2f, 20.0f), Weight::semibold));
            g.drawText (juce::String (selected + 1), juce::Rectangle<float> (br * 2.0f, br * 2.0f).withCentre ({ bx, by }), juce::Justification::centred);

            g.setColour (colour::text);
            g.setFont (font (std::clamp (15.0f * s, 8.5f, 26.0f), Weight::semibold));
            g.drawText (slotShortName (sl), vt.rectF (57.0f, 446.0f, 180.0f, 24.0f), juce::Justification::centredLeft, true);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (12.0f * s, 7.5f, 21.0f), Weight::medium));
            g.drawText (slotClassLabel (sl), vt.rectF (235.0f, 447.0f, 99.0f, 22.0f), juce::Justification::centredRight, true);

            const auto fields = fieldsForSlot (sl);
            const int n = std::min (static_cast<int> (fields.size()), 3);
            const float step = (kLeftWingW + 8.0f) / static_cast<float> (std::max (1, n));
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.4f * s, 7.0f, 20.0f), Weight::semibold));
            for (int i = 0; i < n; ++i)
            {
                const float fx = kLeftWingX + static_cast<float> (i) * step;
                g.drawText (fields[static_cast<size_t> (i)].label,
                            vt.rectF (fx + 1.0f, 476.0f, step - 8.0f, 18.0f),
                            juce::Justification::centredLeft, true);
            }
        }
        else
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (15.0f * s, 8.5f, 26.0f), Weight::medium));
            g.drawText ("No band selected", vt.rectF (28.0f, 474.0f, 306.0f, 28.0f), juce::Justification::centred);
        }

        // ---- CENTER COLUMN (x 357..603): Gain -18 / +18 limit labels ----
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (11.2f * s, 7.0f, 20.0f), Weight::semibold));
        g.drawText (utf8Minus() + "18", vt.rectF (384.0f, 543.0f, 40.0f, 18.0f), juce::Justification::centred);
        g.drawText ("+18", vt.rectF (536.0f, 543.0f, 40.0f, 18.0f), juce::Justification::centred);

        // ---- RIGHT WING (x 626..926): Amount, Match level, L/R Output meters ----
        g.setColour (colour::text);
        g.setFont (font (std::clamp (14.0f * s, 8.0f, 24.0f), Weight::semibold));
        g.drawText ("Amount", vt.rectF (kRightWingX, 448.0f, 150.0f, 20.0f), juce::Justification::centredLeft);

        g.setFont (font (std::clamp (13.0f * s, 7.8f, 22.0f), Weight::medium));
        g.drawText ("Match level", vt.rectF (kRightWingX, 496.0f, 180.0f, 20.0f), juce::Justification::centredLeft);

        g.setColour (cardHairlineColour());
        g.fillRect (vt.px (kRightWingX), vt.py (526.0f), kRightWingW * s, 1.0f);

        const float maxPeakDb = bypassed ? -120.0f : std::max (meterPeakDbL, meterPeakDbR);
        const bool overload = (! bypassed && maxPeakDb > 0.0f);
        g.setColour (colour::text);
        g.setFont (font (std::clamp (12.7f * s, 7.5f, 22.0f), Weight::semibold));
        g.drawText ("Output", vt.rectF (kRightWingX, 535.0f, 100.0f, 18.0f), juce::Justification::centredLeft);

        g.setColour (overload ? colour::danger : colour::textDim);
        g.setFont (monoFont (std::clamp (12.0f * s, 7.5f, 21.0f)));
        g.drawText (peakDbText (maxPeakDb, true), vt.rectF (740.0f, 535.0f, 186.0f, 18.0f), juce::Justification::centredRight);

        // Two slim 56-segment L/R bars (-56..0 dBFS)
        const float peaks[2] { bypassed ? -120.0f : meterPeakDbL, bypassed ? -120.0f : meterPeakDbR };
        for (int chIdx = 0; chIdx < 2; ++chIdx)
        {
            const float rowY = 557.0f + 13.0f * static_cast<float> (chIdx);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (10.5f * s, 6.5f, 18.0f), Weight::semibold));
            g.drawText (chIdx == 0 ? "L" : "R", vt.rectF (kRightWingX, rowY - 2.0f, 14.0f, 11.0f), juce::Justification::centredLeft);

            for (int seg = 0; seg < 56; ++seg)
            {
                const float threshDb = -56.0f + static_cast<float> (seg);
                const bool lit = (peaks[chIdx] >= threshDb);
                juce::Colour col = colour::lineStrong;
                if (lit)
                {
                    if (seg < 43) col = colour::meterLow;
                    else if (seg < 52) col = colour::accent;
                    else if (seg < 55) col = colour::warning;
                    else col = colour::danger;
                }
                g.setColour (col);
                g.fillRoundedRectangle (vt.rectF (643.0f + 5.06f * static_cast<float> (seg), rowY, 4.0f, 7.0f), 1.0f * s);
            }
        }
    }

    void StudioEqView::paintFooter (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;
        g.setColour (cardHairlineColour());
        g.fillRect (vt.px (12.0f), vt.py (605.0f), 936.0f * s, 1.0f);
        g.drawVerticalLine (juce::roundToInt (vt.px (309.0f)), vt.py (617.0f), vt.py (637.0f));

        // Peak / Bypass status pill (x 656, y 613, w 144, h 28)
        const auto pill = vt.rectF (656.0f, 613.0f, 144.0f, 28.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (pill, 5.0f * s);
        g.setColour (cardHairlineColour());
        g.drawRoundedRectangle (pill, 5.0f * s, 1.0f);

        const float maxPeakDb = bypassed ? -120.0f : std::max (meterPeakDbL, meterPeakDbR);
        const bool overload = (! bypassed && maxPeakDb > 0.0f);
        const juce::String text = bypassed ? "Bypassed" : ("Peak  " + peakDbText (maxPeakDb, false));
        const auto col = bypassed ? colour::textDim
                                  : (overload ? colour::danger : ensureContrastAgainst (colour::meterLow, colour::canvas, 4.5));
        g.setColour (col);
        g.setFont (font (std::clamp (12.0f * s, 7.2f, 21.0f), Weight::semibold));
        g.drawText (text, pill.reduced (4.0f, 0.0f), juce::Justification::centred, true);
    }

    // =========================================================================
    // Mouse, Wheel, Keyboard, and Tooltip Interaction
    // =========================================================================
    void StudioEqView::mouseDown (const juce::MouseEvent& e)
    {
        if (activeOverlay != OverlayKind::none)
            return;
        grabKeyboardFocus();
        draggingNode = -1;
        nodeDragMoved = false;

        // 1. Corrective hint click (explicit dip insertion; never commits on hover)
        if (const int sp = spotAt (e.position); sp >= 0 && sp < static_cast<int> (spots.size()))
        {
            if (spots[static_cast<size_t> (sp)].dippedBy < 0)
                (void) addDipAt (spots[static_cast<size_t> (sp)]);
            return;
        }

        // 2. Band strip card click
        if (const int card = cardAt (e.getPosition()); card >= 0 && card < static_cast<int> (visible.size()))
        {
            retainedSlot.reset();
            selected = card;
            normalizeSelection();
            syncLeftInspectorControls();
            if (e.mods.isPopupMenu())
                openOverlay (OverlayKind::editBand);
            repaint();
            return;
        }

        // 3. Plot node click / drag start
        const int node = nodeAt (e.position);
        if (node >= 0 && node < static_cast<int> (visible.size()))
        {
            retainedSlot.reset();
            selected = node;
            normalizeSelection();
            syncLeftInspectorControls();
            if (e.mods.isPopupMenu())
            {
                openOverlay (OverlayKind::editBand);
                return;
            }
            draggingNode = node;
            nodeDragStart = e.position;
            repaint();
            return;
        }

        // Right-click background opens Zoom menu
        if (e.mods.isPopupMenu() && ! plotArea().contains (e.position))
            showZoomMenu (e.getScreenPosition());
    }

    void StudioEqView::mouseDrag (const juce::MouseEvent& e)
    {
        if (draggingNode < 0 || draggingNode >= static_cast<int> (visible.size()))
            return;
        if (e.getDistanceFromDragStart() < 2)
            return;

        const auto slot = visible[static_cast<size_t> (draggingNode)];
        const int fIdx = freqParam (slot);
        const int gIdx = gainParam (slot);

        if (! nodeDragMoved)
        {
            studio.checkpoint();
            nodeDragMoved = true;
            retainedSlot = slot;
            nodeDragGestureChannel = channel();
            if (fIdx >= 0) beginAutomationGesture (fIdx);
            if (gIdx >= 0) beginAutomationGesture (gIdx);
        }

        double hz = hzFor (e.position.x);
        if (slot.kind == Slot::Kind::classicBand)
            hz = juce::jlimit (static_cast<double> (eq::minFreq (slot.index)), static_cast<double> (eq::maxFreq (slot.index)), hz);
        if (e.mods.isShiftDown())
            hz = static_cast<double> (value (fIdx));
        setValue (fIdx, static_cast<float> (hz));

        if (gIdx >= 0 && ! e.mods.isAltDown())
        {
            const float amt = std::max (0.05f, settings.amount);
            setValue (gIdx, dbFor (e.position.y) / amt);
        }
        studio.changed();
    }

    void StudioEqView::mouseUp (const juce::MouseEvent&)
    {
        if (draggingNode >= 0 && nodeDragMoved && draggingNode < static_cast<int> (visible.size()))
        {
            const auto slot = visible[static_cast<size_t> (draggingNode)];
            if (const int fIdx = freqParam (slot); fIdx >= 0) endAutomationGesture (fIdx);
            if (const int gIdx = gainParam (slot); gIdx >= 0) endAutomationGesture (gIdx);
        }
        draggingNode = -1;
        nodeDragMoved = false;
    }

    void StudioEqView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (activeOverlay != OverlayKind::none)
            return;
        if (const int card = cardAt (e.getPosition()); card >= 0 && card < static_cast<int> (visible.size()))
        {
            selected = card;
            syncLeftInspectorControls();
            openOverlay (OverlayKind::editBand);
            return;
        }
        if (! plotArea().contains (e.position))
            return;
        if (const int node = nodeAt (e.position); node >= 0 && node < static_cast<int> (visible.size()))
        {
            selected = node;
            syncLeftInspectorControls();
            openOverlay (OverlayKind::editBand);
            return;
        }
        // Double-click blank plot space -> add new free bell
        float gain = dbFor (e.position.y) / std::max (0.05f, settings.amount);
        if (std::abs (gain) < 0.5f)
            gain = 0.0f;
        (void) addBand (eq::Shape::bell, hzFor (e.position.x), juce::jlimit (-24.0f, 24.0f, gain), 1.0f);
    }

    void StudioEqView::mouseMove (const juce::MouseEvent& e)
    {
        hoverPoint = e.position;
        const bool inP = plotArea().contains (e.position);
        if (inP || hoverInPlot)
        {
            hoverInPlot = inP;
            repaint (plotArea().expanded (8.0f).toNearestInt());
        }
    }

    void StudioEqView::mouseExit (const juce::MouseEvent&)
    {
        hoverPoint = { -1.0f, -1.0f };
        if (hoverInPlot)
        {
            hoverInPlot = false;
            repaint (plotArea().expanded (8.0f).toNearestInt());
        }
    }

    void StudioEqView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        if (activeOverlay != OverlayKind::none || ! plotArea().contains (e.position))
            return;
        int node = nodeAt (e.position);
        if (node < 0)
            node = selected;
        if (node < 0 || node >= static_cast<int> (visible.size()))
            return;
        const int q = qParam (visible[static_cast<size_t> (node)]);
        if (q < 0)
            return;
        studio.checkpoint();
        const float factor = std::pow (1.14f, w.deltaY * 4.0f);
        setValue (q, value (q) * factor);
        selected = node;
        studio.changed();
    }

    bool StudioEqView::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::escapeKey && activeOverlay != OverlayKind::none)
        {
            closeOverlay();
            return true;
        }
        if (key == juce::KeyPress::F1Key)
        {
            openOverlay (OverlayKind::helpGuide);
            return true;
        }
        if (key.getModifiers().isCommandDown())
        {
            if (key.getKeyCode() == 'Z' || key.getKeyCode() == 'z')
            {
                if (key.getModifiers().isShiftDown())
                    studio.redo();
                else
                    studio.undo();
                return true;
            }
        }
        if (activeOverlay != OverlayKind::none)
            return false;

        const int count = static_cast<int> (visible.size());
        if (key == juce::KeyPress::tabKey && count > 0)
        {
            retainedSlot.reset();
            selected = (selected + (key.getModifiers().isShiftDown() ? count - 1 : 1)) % count;
            normalizeSelection();
            syncLeftInspectorControls();
            repaint();
            return true;
        }
        if (selected < 0 || selected >= count)
            return false;

        const auto slot = visible[static_cast<size_t> (selected)];
        if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
        {
            removeBand (slot);
            return true;
        }
        const bool fine = key.getModifiers().isShiftDown();
        if (key == juce::KeyPress::leftKey || key == juce::KeyPress::rightKey)
        {
            studio.checkpoint();
            const int f = freqParam (slot);
            const float factor = std::pow (2.0f, (fine ? 1.0f / 24.0f : 1.0f / 6.0f) * (key == juce::KeyPress::rightKey ? 1.0f : -1.0f));
            setValue (f, value (f) * factor);
            studio.changed();
            return true;
        }
        if (key == juce::KeyPress::upKey || key == juce::KeyPress::downKey)
        {
            if (const int g = gainParam (slot); g >= 0)
            {
                studio.checkpoint();
                retainedSlot = slot;
                setValue (g, value (g) + (fine ? 0.1f : 0.5f) * (key == juce::KeyPress::upKey ? 1.0f : -1.0f));
                studio.changed();
                return true;
            }
        }
        return false;
    }

    juce::String StudioEqView::getTooltip()
    {
        const auto pos = getMouseXYRelative().toFloat();
        if (const int sp = spotAt (pos); sp >= 0 && sp < static_cast<int> (spots.size()))
        {
            const auto& h = spots[static_cast<size_t> (sp)];
            return (h.narrow ? "Ring " : "Build-up ") + formatHz (h.hz) + " " + utf8Middot() + " " + noteForHz (h.hz)
                 + " " + utf8Middot() + " " + juce::String (h.excessDb, 1) + " dB above neighbours. Click + Dip to cut.";
        }
        if (const int node = nodeAt (pos); node >= 0 && node < static_cast<int> (visible.size()))
        {
            const auto& sl = visible[static_cast<size_t> (node)];
            return slotShortName (sl) + " (" + slotClassLabel (sl) + "): " + slotDetail (sl);
        }
        return {};
    }

    // =========================================================================
    // Public Programmatic & Inspection API
    // =========================================================================
    void StudioEqView::setWatching (bool on)
    {
        watching = on;
        watchBtn->setActiveState (on);
        if (on && ! spectrumLive)
            holdDb.clear();
        updateTimerState();
        repaint();
    }

    void StudioEqView::selectBand (int visibleIndex)
    {
        retainedSlot.reset();
        if (visibleIndex >= 0 && visibleIndex < static_cast<int> (visible.size()))
            selected = visibleIndex;
        else
            selected = -1;
        normalizeSelection();
        syncLeftInspectorControls();
        repaint();
    }

    void StudioEqView::setHover (juce::Point<float> p)
    {
        hoverPoint = p;
        hoverInPlot = plotArea().contains (p);
        repaint();
    }

    void StudioEqView::setRange (int index)
    {
        plotRangeIndex = std::clamp (index, 0, 3);
        rangeDb = kRanges[plotRangeIndex];
        cachedGridW = 0;
        rangeControl->repaint();
        repaint();
    }

    void StudioEqView::setHintsEnabled (bool on)
    {
        hintsEnabled = on;
        hintsBtn->setActiveState (on);
        repaint();
    }

    void StudioEqView::setOutputGainDb (float db, bool checkpoint)
    {
        writeParam (eq::outputIndex, std::clamp (db, -18.0f, 18.0f), checkpoint);
    }

    float StudioEqView::outputGainDb() const
    {
        return value (eq::outputIndex);
    }

    void StudioEqView::resetOutputGain (bool checkpoint)
    {
        setOutputGainDb (0.0f, checkpoint);
    }

    void StudioEqView::setAmountPercent (float pct, bool checkpoint)
    {
        writeParam (eq::amountIndex, std::clamp (pct, 0.0f, 200.0f), checkpoint);
    }

    float StudioEqView::amountPercent() const
    {
        return value (eq::amountIndex);
    }

    void StudioEqView::setMatchLevel (bool on) { writeParam (eq::matchLevelIndex, on ? 1.0f : 0.0f, true); }
    void StudioEqView::setHearChange (bool on) { writeParam (eq::hearChangeIndex, on ? 1.0f : 0.0f, true); }
    void StudioEqView::setLinearPhase (bool on) { writeParam (eq::linearPhaseIndex, on ? 1.0f : 0.0f, true); }
    void StudioEqView::setResonanceEnabled (bool on) { writeParam (eq::resEnabledIndex, on ? 1.0f : 0.0f, true); }
    void StudioEqView::setResonanceListen (bool on) { writeParam (eq::resListenIndex, on ? 1.0f : 0.0f, true); }

    void StudioEqView::selectBank (int bankIndex)
    {
        const int targetBank = std::clamp (bankIndex, 0, 1);
        if (targetBank == activeBank)
            return;
        auto* e = effect();
        if (e == nullptr)
            return;
        // Snapshot current bank before switching
        syncBankFromEffect (*e);
        studio.checkpoint();
        activeBank = targetBank;
        const auto& nextBank = banks[static_cast<size_t> (activeBank)];
        const auto& sp = eq::specs();
        for (size_t i = 0; i < sp.size() && i < nextBank.params.size(); ++i)
            e->params[sp[i].id] = nextBank.params[i];
        retainedSlot.reset();
        selected = -1;
        stripOffset = 0;
        studio.changed();
    }

    void StudioEqView::copyActiveBankToOther()
    {
        if (const auto* e = effect())
            syncBankFromEffect (*e);
        const int other = 1 - activeBank;
        banks[static_cast<size_t> (other)] = banks[static_cast<size_t> (activeBank)];
        repaint();
    }

    void StudioEqView::restoreActiveBankToPreset()
    {
        const auto& bank = banks[static_cast<size_t> (activeBank)];
        for (const auto& entry : presetCatalog)
        {
            if (entry.id == bank.presetId)
            {
                applyPresetEntry (entry, entry.isInit, true);
                return;
            }
        }
        // Fallback: restore saved baseline (preserving Gain)
        auto* e = effect();
        if (e == nullptr)
            return;
        studio.checkpoint();
        const float keepGain = value (eq::outputIndex);
        const auto& sp = eq::specs();
        for (size_t i = 0; i < sp.size() && i < bank.presetBaseline.size(); ++i)
            e->params[sp[i].id] = (static_cast<int> (i) == eq::outputIndex) ? keepGain : bank.presetBaseline[i];
        studio.changed();
    }

    void StudioEqView::initializeBank()
    {
        if (! presetCatalog.empty())
            applyPresetEntry (presetCatalog[0], true, true);
    }

    void StudioEqView::stepPreset (int delta)
    {
        if (presetCatalog.size() <= 1)
            return;
        const auto& bank = banks[static_cast<size_t> (activeBank)];
        int curIdx = 0;
        for (int i = 0; i < static_cast<int> (presetCatalog.size()); ++i)
            if (presetCatalog[static_cast<size_t> (i)].id == bank.presetId)
            {
                curIdx = i;
                break;
            }
        const int count = static_cast<int> (presetCatalog.size());
        const int nextIdx = ((curIdx + delta) % count + count) % count;
        applyPresetEntry (presetCatalog[static_cast<size_t> (nextIdx)], presetCatalog[static_cast<size_t> (nextIdx)].isInit, true);
    }

    bool StudioEqView::applyFactoryPresetById (const std::string& presetId)
    {
        for (const auto& entry : presetCatalog)
        {
            if (entry.id == presetId)
            {
                applyPresetEntry (entry, entry.isInit, true);
                return true;
            }
        }
        return false;
    }

    bool StudioEqView::saveUserPresetDirect (const juce::String& name)
    {
        const auto* e = effect();
        const auto trimmed = name.trim();
        if (e == nullptr || trimmed.isEmpty())
            return false;

        effectPresets::UserPreset p;
        p.type = dsp::EffectType::studioEq;
        p.name = trimmed;
        p.description = "Your saved settings.";
        const auto& sp = eq::specs();
        for (size_t i = 0; i < sp.size(); ++i)
            p.params[sp[i].id] = value (static_cast<int> (i));

        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::studioEq);
        const auto res = effectPresets::save (folder, p);
        if (res.failed())
            return false;

        reloadPresets();
        auto& bank = banks[static_cast<size_t> (activeBank)];
        bank.presetId = "user:" + trimmed.toStdString();
        bank.presetName = trimmed;
        bank.isUserPreset = true;
        bank.userPresetFile = effectPresets::fileFor (folder, trimmed);
        bank.presetBaseline = cachedParams;
        deleteBtn->setEnabled (canDeleteCurrentPreset());
        studio.setMessage ("Saved user preset " + trimmed + ".");
        repaint();
        return true;
    }

    bool StudioEqView::deleteCurrentUserPresetDirect()
    {
        if (! canDeleteCurrentPreset())
            return false;
        auto& bank = banks[static_cast<size_t> (activeBank)];
        const auto f = bank.userPresetFile;
        const auto name = bank.presetName;
        const bool removed = f.moveToTrash() || f.deleteFile();
        if (! removed)
            return false;

        reloadPresets();
        for (auto& b : banks)
        {
            if (b.isUserPreset && b.userPresetFile == f)
            {
                b.presetId = "custom";
                b.presetName = "Custom";
                b.isUserPreset = false;
                b.userPresetFile = juce::File();
            }
        }
        deleteBtn->setEnabled (canDeleteCurrentPreset());
        studio.setMessage ("Deleted user preset " + name + ".");
        repaint();
        return true;
    }

    juce::String StudioEqView::currentPresetLabel() const
    {
        const auto& bank = banks[static_cast<size_t> (activeBank)];
        const bool dirty = (bank.presetId != "custom")
            && ! paramsMatchIgnoringOutput (cachedParams, bank.presetBaseline, ! bank.isUserPreset && bank.presetId != "init");
        return bank.presetName + (dirty ? " *" : "");
    }

    bool StudioEqView::canDeleteCurrentPreset() const noexcept
    {
        const auto& bank = banks[static_cast<size_t> (activeBank)];
        return bank.isUserPreset && bank.userPresetFile.existsAsFile();
    }

    void StudioEqView::toggleActiveBypass()
    {
        if (auto* e = effect())
        {
            studio.checkpoint();
            e->bypassed = ! e->bypassed;
            studio.changed();
        }
    }

    void StudioEqView::openOverlay (OverlayKind kind, int targetParam)
    {
        if (kind == OverlayKind::none)
        {
            closeOverlay();
            return;
        }
        if (activeOverlay == OverlayKind::none)
            focusBeforeOverlay = juce::Component::getCurrentlyFocusedComponent();
        activeOverlay = kind;
        overlayTargetParam = targetParam;
        overlay->rebuild (kind, targetParam);
        overlay->setBounds (getLocalBounds());
        overlay->setVisible (true);
        overlay->toFront (true);
        if (overlay->searchEditor != nullptr)
            overlay->searchEditor->grabKeyboardFocus();
        else if (! overlay->fieldEditors.isEmpty())
            overlay->fieldEditors[0]->grabKeyboardFocus();
        else
            overlay->grabKeyboardFocus();
        controlsBtn->repaint();
    }

    void StudioEqView::closeOverlay()
    {
        if (activeOverlay == OverlayKind::none)
            return;
        overlay->cancelHoverPreview();
        activeOverlay = OverlayKind::none;
        overlayTargetParam = -1;
        overlay->setVisible (false);
        if (focusBeforeOverlay != nullptr && focusBeforeOverlay->isShowing())
            focusBeforeOverlay->grabKeyboardFocus();
        else if (isShowing())
            grabKeyboardFocus();
        focusBeforeOverlay = nullptr;
        controlsBtn->repaint();
        repaint();
    }

    juce::Rectangle<int> StudioEqView::activeOverlayBounds() const noexcept
    {
        if (activeOverlay == OverlayKind::none || overlay == nullptr || ! overlay->isVisible())
            return {};
        return overlay->panelBounds();
    }

    void StudioEqView::setControlsDrawerOpen (bool open)
    {
        if (open)
            openOverlay (OverlayKind::controlsDrawer);
        else if (activeOverlay == OverlayKind::controlsDrawer)
            closeOverlay();
    }

    void StudioEqView::setPresetBrowserGroup (int groupIndex)
    {
        if (overlay == nullptr)
            return;
        overlay->selectedGroup = std::clamp (groupIndex, 0, static_cast<int> (overlay->groupNames.size()) - 1);
        overlay->rebuildPresetBrowserList();
    }

    void StudioEqView::setPresetBrowserSearch (const juce::String& query)
    {
        if (overlay == nullptr || overlay->searchEditor == nullptr)
            return;
        overlay->searchEditor->setText (query, juce::dontSendNotification);
        overlay->rebuildPresetBrowserList();
    }

    void StudioEqView::setPresetBrowserHearOnHover (bool on)
    {
        hearOnHoverPref = on;
        if (overlay != nullptr && overlay->hearHoverBtn != nullptr)
            overlay->hearHoverBtn->setToggleState (on, juce::dontSendNotification);
        if (! on && overlay != nullptr)
            overlay->cancelHoverPreview();
    }

    int StudioEqView::presetBrowserShownCount() const noexcept
    {
        return overlay != nullptr ? static_cast<int> (overlay->presetShown.size()) : 0;
    }

    juce::String StudioEqView::presetBrowserShownName (int shownIndex) const
    {
        if (overlay == nullptr || shownIndex < 0 || shownIndex >= static_cast<int> (overlay->presetShown.size()))
            return {};
        const int catIdx = overlay->presetShown[static_cast<size_t> (shownIndex)];
        return presetCatalog[static_cast<size_t> (catIdx)].name;
    }

    void StudioEqView::presetBrowserHoverPreview (int shownIndex)
    {
        if (overlay != nullptr && activeOverlay == OverlayKind::presetBrowser)
        {
            overlay->hoveredShownIdx = shownIndex;
            overlay->applyHoverPreviewImmediate (shownIndex);
            if (overlay->presetGrid != nullptr)
                overlay->presetGrid->repaint();
        }
    }

    void StudioEqView::presetBrowserCancelPreview()
    {
        if (overlay != nullptr)
        {
            overlay->hoveredShownIdx = -1;
            overlay->cancelHoverPreview();
            if (overlay->presetGrid != nullptr)
                overlay->presetGrid->repaint();
        }
    }

    bool StudioEqView::presetBrowserCommit (int shownIndex)
    {
        if (overlay == nullptr || activeOverlay != OverlayKind::presetBrowser)
            return false;
        return overlay->commitPresetShown (shownIndex);
    }

    bool StudioEqView::commitValueText (int paramIndex, const juce::String& text)
    {
        const auto parsed = parseParamText (paramIndex, text);
        if (! parsed)
            return false;
        writeParam (paramIndex, *parsed, true);
        return true;
    }

    int StudioEqView::addFreeBandAt (double hz, float gainDb, float q)
    {
        return addBand (eq::Shape::bell, hz, gainDb, q);
    }

    void StudioEqView::removeSelectedBand()
    {
        if (selected >= 0 && selected < static_cast<int> (visible.size()))
            removeBand (visible[static_cast<size_t> (selected)]);
    }

    void StudioEqView::setReducedMotionOverride (std::optional<bool> state)
    {
        reducedMotionOverride = state;
        updateTimerState();
    }

    void StudioEqView::applyLookSelection (const std::string& lookId)
    {
        if (auto* tm = ThemeManager::globalInstance())
        {
            (void) tm->applyConfirmedLook (lookId, true);
        }
        else
        {
            applyLook (juce::String (lookId));
            sendLookAndFeelChange();
        }
        lookAndFeelChanged();
    }

    void StudioEqView::showZoomMenu (juce::Point<int> screenPos)
    {
        juce::PopupMenu m;
        const int curPct = juce::roundToInt (currentScale() * 100.0f);
        for (int pct : { 50, 75, 100, 125, 150, 175, 200 })
            m.addItem (pct, juce::String (pct) + "%", true, std::abs (curPct - pct) <= 2);
        m.addSeparator();
        m.addItem (1001, "Save " + juce::String (curPct) + "% as default scale");
        m.addItem (1002, "Reset default scale (100%)");
        juce::Component::SafePointer<StudioEqView> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (juce::Rectangle<int> (1, 1).withPosition (screenPos)),
                         [safe] (int r)
        {
            if (safe == nullptr || r == 0)
                return;
            if (r >= 50 && r <= 200)
            {
                if (safe->onScaleRequested)
                    safe->onScaleRequested (static_cast<float> (r) / 100.0f);
            }
            else if (r == 1001)
            {
                saveDefaultScale (safe->currentScale());
            }
            else if (r == 1002)
            {
                resetDefaultScale();
                if (safe->onScaleRequested)
                    safe->onScaleRequested (defaultScale);
            }
        });
    }

    // =========================================================================
    // Geometry Inspection Helpers
    // =========================================================================
    juce::Point<float> StudioEqView::gainKnobCenterPixels() const noexcept
    {
        const auto vt = computeTransform();
        return { vt.px (kGainCenterX), vt.py (kGainCenterY) };
    }

    juce::Rectangle<int> StudioEqView::gainColumnBoundsPixels() const noexcept
    {
        return computeTransform().rect (kGainColLeft, 432.0f, kGainColRight - kGainColLeft, 163.0f);
    }

    juce::Rectangle<int> StudioEqView::gainReadoutBoundsPixels() const noexcept
    {
        return gainReadout != nullptr ? gainReadout->getBounds() : computeTransform().rect (kGainReadoutX, kGainReadoutY, kGainReadoutW, kGainReadoutH);
    }

    juce::Rectangle<int> StudioEqView::leftWingBoundsPixels() const noexcept
    {
        return computeTransform().rect (kLeftWingX, 432.0f, kLeftWingW, 163.0f);
    }

    juce::Rectangle<int> StudioEqView::rightWingBoundsPixels() const noexcept
    {
        return computeTransform().rect (kRightWingX, 432.0f, kRightWingW, 163.0f);
    }

    juce::Rectangle<int> StudioEqView::plotRectPixels() const noexcept
    {
        return computeTransform().rect (kPlotDataX, kPlotDataY, kPlotDataW, kPlotDataH);
    }

    juce::Rectangle<int> StudioEqView::stripRectPixels() const noexcept
    {
        return stripArea();
    }
}
