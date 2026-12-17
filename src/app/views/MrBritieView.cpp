#include "MrBritieView.h"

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
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ms::app
{
    using namespace ui;
    namespace mb = dsp::mrBritie;

    namespace
    {
        constexpr float kPi = juce::MathConstants<float>::pi;
        constexpr float kKnobStartDeg = 221.0f;   // -139 deg from 12 o'clock (278 deg sweep)
        constexpr float kKnobEndDeg   = 499.0f;   // +139 deg from 12 o'clock
        constexpr float kKnobStartRad = kKnobStartDeg * kPi / 180.0f;
        constexpr float kKnobEndRad   = kKnobEndDeg * kPi / 180.0f;

        // Exact native 940x440 v5.1 layout geometry (Frame 01)
        constexpr float kHeaderH = 42.0f;
        constexpr float kCardTopInPane = 10.0f;   // 42 + 10 = 52 in chassis
        constexpr float kCardH = 376.0f;          // 52 + 376 = 428 (12 px bottom margin)
        constexpr float kPaneDesignH = 398.0f;    // 440 - 42
        constexpr float kCompactScale = 1.0f;
        constexpr float kColX[3] = { 12.0f, 246.0f, 532.0f };
        constexpr float kColW[3] = { 224.0f, 276.0f, 396.0f };

        [[nodiscard]] juce::String utf8Times() { return juce::String::fromUTF8 ("\xC3\x97"); }
        [[nodiscard]] juce::String utf8Minus() { return juce::String::fromUTF8 ("\xE2\x88\x92"); }
        [[nodiscard]] juce::String utf8Dot()   { return juce::String::fromUTF8 ("\xC2\xB7"); }
        [[nodiscard]] juce::String utf8Inf()   { return juce::String::fromUTF8 ("\xE2\x88\x9E"); }
        [[nodiscard]] juce::String utf8Phase() { return juce::String::fromUTF8 ("\xC3\x98"); }

        [[nodiscard]] float fs (float height, float s) noexcept
        {
            return std::max (8.0f, height * s);
        }

        [[nodiscard]] juce::Colour hairlineCol() noexcept
        {
            return colour::raised.interpolatedWith (colour::text, currentLook().dark ? 0.19f : 0.16f);
        }

        [[nodiscard]] juce::Colour strokeCol() noexcept
        {
            return colour::raised.interpolatedWith (colour::text, currentLook().dark ? 0.27f : 0.26f);
        }

        [[nodiscard]] juce::Colour fieldBg() noexcept
        {
            return currentLook().dark ? colour::canvas : colour::canvas.interpolatedWith (colour::panel, 0.35f);
        }

        [[nodiscard]] juce::Colour stageTextCol (juce::Colour tone) noexcept
        {
            return tone.interpolatedWith (colour::text, currentLook().dark ? 0.18f : 0.36f);
        }

        [[nodiscard]] const dsp::ParamSpec* specAt (int i)
        {
            const auto& sp = mb::specs();
            return (i >= 0 && static_cast<size_t> (i) < sp.size()) ? &sp[static_cast<size_t> (i)] : nullptr;
        }

        /** SC-02: every value read from a song or preset is finite and inside the spec range. */
        [[nodiscard]] float sanitize (int i, float v)
        {
            const auto* sp = specAt (i);
            if (sp == nullptr)
                return 0.0f;
            if (! std::isfinite (v))
                v = sp->defaultValue;
            return juce::jlimit (sp->min, sp->max, v);
        }

        [[nodiscard]] float finiteOr (float v, float lo, float hi, float fallback) noexcept
        {
            return std::isfinite (v) ? juce::jlimit (lo, hi, v) : fallback;
        }

        [[nodiscard]] std::map<std::string, float> captureParams (const model::Effect& e)
        {
            std::map<std::string, float> out;
            int i = 0;
            for (const auto& sp : mb::specs())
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
            for (const auto& sp : mb::specs())
                out[sp.id] = sp.defaultValue;
            return out;
        }

        [[nodiscard]] bool paramsEqual (const std::map<std::string, float>& a, const std::map<std::string, float>& b)
        {
            for (const auto& sp : mb::specs())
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

        [[nodiscard]] juce::String toggleDisplayText (int idx, bool on)
        {
            switch (idx)
            {
                case mb::viaPreampIndex:    return on ? "Via Preamp" : "Direct";
                case mb::preAmpInIndex:     return on ? "Amp in" : "Amp out";
                case mb::preMicIndex:       return on ? "Mic" : "Line";
                case mb::preFiltersInIndex: return on ? "Filters in" : "Filters out";
                case mb::prePhaseIndex:     return on ? "Invert" : "Normal";
                case mb::preOsIndex:        return on ? ("4" + utf8Times()) : ("1" + utf8Times());
                case mb::chInIndex:         return on ? "In" : "Bypass";
                case mb::chMicIndex:        return on ? "Mic" : "Line";
                case mb::chOsIndex:         return on ? ("4" + utf8Times()) : ("1" + utf8Times());
                case mb::dynInIndex:        return on ? "In" : "Bypass";
                case mb::dynExtIndex:       return on ? "Request external" : "Internal";
                case mb::dynOsIndex:        return on ? ("4" + utf8Times()) : ("1" + utf8Times());
                default:                    return on ? "On" : "Off";
            }
        }

        [[nodiscard]] juce::String calibrationTip (int idx, float v)
        {
            if (idx == mb::limThreshIndex)
            {
                const float dbr = 15.0f - 0.5f * std::round (v);
                return juce::String (" (") + juce::String (dbr + mb::kRefZeroDbrDbfs, 1) + " dBFS peak; clockwise lowers threshold)";
            }
            if (idx == mb::compThreshIndex)
            {
                const float dbr = 10.0f - 2.0f * std::round (v);
                return juce::String (" (") + juce::String (dbr + mb::kRefZeroDbrDbfs, 1) + " dBFS peak; clockwise lowers threshold)";
            }
            return {};
        }

        [[nodiscard]] juce::Point<float> onCircle (float cx, float cy, float r, float angleRad) noexcept
        {
            return { cx + r * std::sin (angleRad), cy - r * std::cos (angleRad) };
        }

        [[nodiscard]] bool parseNumericValue (const juce::String& raw, double& out)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            s = s.replace ("dbr", "").replace ("dbfs", "").replace ("db", "")
                 .replace ("khz", "").replace ("hz", "").replace ("ms", "")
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
            out = val;
            return true;
        }

        void drawDownChevron (juce::Graphics& g, juce::Point<float> centre, float halfW, juce::Colour col, float strokeW)
        {
            juce::Path p;
            p.startNewSubPath (centre.x - halfW, centre.y - halfW * 0.45f);
            p.lineTo (centre.x, centre.y + halfW * 0.55f);
            p.lineTo (centre.x + halfW, centre.y - halfW * 0.45f);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawWaveSineGlyph (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            juce::Path p;
            const float x = box.getX(), y = box.getY(), w = box.getWidth(), h = box.getHeight();
            const float mid = y + h * 0.5f;
            p.startNewSubPath (x + w * 0.08f, mid);
            p.lineTo (x + w * 0.18f, mid);
            p.cubicTo (x + w * 0.27f, mid, x + w * 0.28f, y + h * 0.18f, x + w * 0.38f, y + h * 0.18f);
            p.cubicTo (x + w * 0.48f, y + h * 0.18f, x + w * 0.52f, y + h * 0.82f, x + w * 0.62f, y + h * 0.82f);
            p.cubicTo (x + w * 0.72f, y + h * 0.82f, x + w * 0.73f, mid, x + w * 0.82f, mid);
            p.lineTo (x + w * 0.92f, mid);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawListDetailsGlyph (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float x = box.getX(), y = box.getY(), w = box.getWidth(), h = box.getHeight();
            const float sx = w / 24.0f, sy = h / 24.0f;
            g.setColour (col);
            g.drawRoundedRectangle (x + 3.0f * sx, y + 4.0f * sy, 6.0f * sx, 6.0f * sy, 1.2f * sx, strokeW);
            g.drawRoundedRectangle (x + 3.0f * sx, y + 14.0f * sy, 6.0f * sx, 6.0f * sy, 1.2f * sx, strokeW);
            g.drawLine (x + 13.0f * sx, y + 5.5f * sy, x + 21.0f * sx, y + 5.5f * sy, strokeW);
            g.drawLine (x + 13.0f * sx, y + 9.0f * sy, x + 18.0f * sx, y + 9.0f * sy, strokeW);
            g.drawLine (x + 13.0f * sx, y + 15.5f * sy, x + 21.0f * sx, y + 15.5f * sy, strokeW);
            g.drawLine (x + 13.0f * sx, y + 19.0f * sy, x + 18.0f * sx, y + 19.0f * sy, strokeW);
        }

        struct Scaled
        {
            virtual ~Scaled() = default;
            float ui = 1.0f;
        };
    }

    // =========================================================================================
    juce::String MrBritieView::formatParamValue (int paramIndex, float value)
    {
        const auto* sp = specAt (paramIndex);
        if (sp == nullptr)
            return {};
        const float v = sanitize (paramIndex, value);
        if (sp->toggle)
            return toggleDisplayText (paramIndex, v >= 0.5f);
        if (dsp::choiceCount (*sp) > 0)
            return juce::String::fromUTF8 (dsp::choiceName (*sp, v).c_str());
        const std::string_view unit (sp->unit);
        if (unit == "%")
            return juce::String (juce::roundToInt (v * 100.0f)) + "%";
        if (std::fabs (v) < 0.049f)
            return "0.0 dB";
        return juce::String (v > 0.0f ? "+" : "") + juce::String (v, 1) + " dB";
    }

    // =========================================================================================
    /** Compact flat v5.1 header button (Save, Size, Help, Controls 34). */
    struct MrBritieView::HeaderButton final : public juce::Button, public Scaled
    {
        explicit HeaderButton (const juce::String& text, bool listIcon = false)
            : juce::Button (text), showListIcon (listIcon)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (text);
        }

        void setHighlightedState (bool active)
        {
            if (activeState != active)
            {
                activeState = active;
                repaint();
            }
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const float s = ui;
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (6.5f * s, 4.0f, 10.0f);
            const auto bg = activeState ? colour::accent
                                        : (down ? colour::controlDown : (highlighted ? colour::controlHover : colour::control));
            const auto border = activeState ? colour::accent
                                            : (hasKeyboardFocus (false) ? colour::accent : (highlighted ? colour::lineStrong : strokeCol()));
            const auto fg = activeState ? colour::onAccent : colour::text;

            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (border);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            g.setFont (font (fs (11.3f, s), Weight::semibold));
            if (showListIcon)
            {
                const float iconSz = std::clamp (13.5f * s, 9.0f, 22.0f);
                const float padL = std::max (5.0f, 6.0f * s);
                const juce::Rectangle<float> iconBox (r.getX() + padL, r.getCentreY() - iconSz * 0.5f, iconSz, iconSz);
                drawListDetailsGlyph (g, iconBox, activeState ? colour::onAccent : colour::textDim, std::max (1.1f, 1.4f * s));
                g.setColour (fg);
                const auto textBox = juce::Rectangle<float> (iconBox.getRight() + 4.0f * s, r.getY(),
                                                             std::max (8.0f, r.getRight() - iconBox.getRight() - 6.0f * s), r.getHeight());
                g.drawFittedText (getButtonText(), textBox.toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
            }
            else
            {
                g.setColour (fg);
                g.drawFittedText (getButtonText(), r.reduced (3.0f * s, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.78f);
            }
        }

        void focusGained (FocusChangeType t) override { juce::Button::focusGained (t); repaint(); }
        void focusLost (FocusChangeType t) override { juce::Button::focusLost (t); repaint(); }

    private:
        bool showListIcon = false;
        bool activeState = false;
    };

    // =========================================================================================
    /** Unified v5.1 Preset stepper + searchable browser capsule (< | Preset Name v | >). */
    struct MrBritieView::PresetBar final : public juce::Component, public Scaled
    {
        struct NavSegment final : public juce::Button
        {
            NavSegment (const juce::String& name, int kindIdx) : juce::Button (name), kind (kindIdx)
            {
                setWantsKeyboardFocus (true);
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
                setTitle (name);
            }

            void setDisplayLabel (const juce::String& txt)
            {
                if (label != txt)
                {
                    label = txt;
                    repaint();
                }
            }

            void paintButton (juce::Graphics& g, bool highlighted, bool down) override
            {
                const float s = scale;
                const auto r = getLocalBounds().toFloat();
                if (down || highlighted)
                {
                    g.setColour (down ? colour::controlDown : colour::controlHover);
                    g.fillRoundedRectangle (r.reduced (1.0f), std::clamp (5.0f * s, 3.0f, 8.0f));
                }

                if (kind == 0 || kind == 2)
                {
                    const float iconSz = std::clamp (14.0f * s, 10.0f, 22.0f);
                    tabler::draw (g, kind == 0 ? tabler::Icon::chevronLeft : tabler::Icon::chevronRight,
                                  r.withSizeKeepingCentre (iconSz, iconSz), colour::text, std::max (1.3f, 1.8f * s));
                }
                else
                {
                    const float padL = std::max (6.0f, 8.0f * s);
                    const float chevW = std::max (14.0f, 18.0f * s);
                    const auto textR = juce::Rectangle<float> (r.getX() + padL, r.getY(),
                                                               std::max (12.0f, r.getWidth() - padL - chevW), r.getHeight());
                    g.setColour (colour::text);
                    g.setFont (font (fs (11.5f, s), Weight::semibold));
                    g.drawText (label, textR.toNearestInt(), juce::Justification::centredLeft, true);
                    drawDownChevron (g, { r.getRight() - chevW * 0.55f, r.getCentreY() },
                                     std::clamp (3.6f * s, 2.4f, 5.5f), colour::textDim, std::max (1.2f, 1.5f * s));
                }

                if (hasKeyboardFocus (false))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (r.reduced (1.0f), std::clamp (5.0f * s, 3.0f, 8.0f), 1.6f);
                }
            }

            void focusGained (FocusChangeType t) override { juce::Button::focusGained (t); repaint(); }
            void focusLost (FocusChangeType t) override { juce::Button::focusLost (t); repaint(); }

            int kind = 0; // 0 prev, 1 main, 2 next
            float scale = 1.0f;
            juce::String label { "Init / Clean" };
        };

        PresetBar()
        {
            addAndMakeVisible (prevBtn);
            addAndMakeVisible (mainBtn);
            addAndMakeVisible (nextBtn);
        }

        void setScaleAndLayout (float s)
        {
            ui = s;
            prevBtn.scale = s;
            mainBtn.scale = s;
            nextBtn.scale = s;
            resized();
        }

        void resized() override
        {
            const auto r = getLocalBounds();
            const int stepW = std::clamp (juce::roundToInt (28.0f * ui), 22, std::max (22, r.getWidth() / 4));
            prevBtn.setBounds (r.getX(), r.getY(), stepW, r.getHeight());
            nextBtn.setBounds (r.getRight() - stepW, r.getY(), stepW, r.getHeight());
            mainBtn.setBounds (prevBtn.getRight(), r.getY(), std::max (16, nextBtn.getX() - prevBtn.getRight()), r.getHeight());
        }

        void paint (juce::Graphics& g) override
        {
            const float s = ui;
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (6.0f * s, 4.0f, 10.0f);
            g.setColour (colour::control);
            g.fillRoundedRectangle (r, rad);
            g.setColour (strokeCol());
            g.drawRoundedRectangle (r, rad, 1.0f);

            const float divPad = std::max (3.0f, 4.0f * s);
            g.setColour (hairlineCol());
            g.drawLine (static_cast<float> (prevBtn.getRight()), r.getY() + divPad,
                        static_cast<float> (prevBtn.getRight()), r.getBottom() - divPad, 1.0f);
            g.drawLine (static_cast<float> (nextBtn.getX()), r.getY() + divPad,
                        static_cast<float> (nextBtn.getX()), r.getBottom() - divPad, 1.0f);
        }

        NavSegment prevBtn { "Previous preset", 0 };
        NavSegment mainBtn { "Browse presets", 1 };
        NavSegment nextBtn { "Next preset", 2 };
    };

    // =========================================================================================
    /** Sidechain source selector button (`SC - Internal` / `SC - Ch N ...`), warning-framed on Ext fallback. */
    struct MrBritieView::KeySelectorButton final : public juce::Button, public Scaled
    {
        KeySelectorButton() : juce::Button ("Sidechain source")
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Sidechain source");
        }

        void setSourceText (const juce::String& text, bool warn)
        {
            if (sourceText != text || warningState != warn)
            {
                sourceText = text;
                warningState = warn;
                repaint();
            }
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const float s = ui;
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (6.0f * s, 4.0f, 10.0f);
            g.setColour (down ? colour::controlDown : (highlighted ? colour::controlHover : colour::control));
            g.fillRoundedRectangle (r, rad);
            const auto border = hasKeyboardFocus (false) ? colour::accent
                                                         : (warningState ? colour::warning : (highlighted ? colour::lineStrong : strokeCol()));
            g.setColour (border);
            g.drawRoundedRectangle (r, rad, (hasKeyboardFocus (false) || warningState) ? 1.5f : 1.0f);

            const float padL = std::max (6.0f, 8.0f * s);
            const float chevW = std::max (14.0f, 18.0f * s);
            const auto textR = juce::Rectangle<float> (r.getX() + padL, r.getY(),
                                                       std::max (12.0f, r.getWidth() - padL - chevW), r.getHeight());
            g.setColour (colour::text);
            g.setFont (font (fs (10.9f, s), Weight::semibold));
            g.drawText ("SC " + utf8Dot() + " " + sourceText, textR.toNearestInt(), juce::Justification::centredLeft, true);
            drawDownChevron (g, { r.getRight() - chevW * 0.55f, r.getCentreY() },
                             std::clamp (3.4f * s, 2.2f, 5.2f), colour::textDim, std::max (1.2f, 1.5f * s));
        }

        void focusGained (FocusChangeType t) override { juce::Button::focusGained (t); repaint(); }
        void focusLost (FocusChangeType t) override { juce::Button::focusLost (t); repaint(); }

    private:
        juce::String sourceText { "Internal" };
        bool warningState = false;
    };

    // =========================================================================================
    /** Host Active / Bypass switch matching Frame 01 (label left + pill thumb right). */
    struct MrBritieView::ActiveSwitch final : public juce::Button, public Scaled
    {
        ActiveSwitch() : juce::Button ("Active")
        {
            setClickingTogglesState (false);
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Host active switch");
        }

        void setActive (bool isActive)
        {
            if (getToggleState() != isActive)
            {
                setToggleState (isActive, juce::dontSendNotification);
                setDescription (isActive ? "Active" : "Bypassed");
                repaint();
            }
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool) override
        {
            const float s = ui;
            const bool active = getToggleState();
            const auto r = getLocalBounds().toFloat();
            const float trackW = std::clamp (40.0f * s, 28.0f, 76.0f);
            const float trackH = std::clamp (20.0f * s, 15.0f, 38.0f);
            const bool showLabel = (r.getWidth() >= trackW + 34.0f * std::min (1.0f, s));
            const float trackX = showLabel ? (r.getRight() - trackW - 1.0f) : (r.getCentreX() - trackW * 0.5f);
            const juce::Rectangle<float> track (trackX, r.getCentreY() - trackH * 0.5f, trackW, trackH);

            if (showLabel)
            {
                const auto labelR = juce::Rectangle<float> (r.getX(), r.getY(),
                                                            std::max (16.0f, track.getX() - r.getX() - 6.0f * s), r.getHeight());
                g.setColour (active ? colour::text : colour::textDim);
                g.setFont (font (fs (11.8f, s), Weight::semibold));
                g.drawFittedText (active ? "Active" : "Bypass", labelR.toNearestInt(), juce::Justification::centredRight, 1, 0.78f);
            }

            const float rad = trackH * 0.5f;
            g.setColour (active ? colour::accent : (highlighted ? colour::controlHover : colour::control));
            g.fillRoundedRectangle (track, rad);
            g.setColour (active ? colour::accent : (highlighted ? colour::lineStrong : strokeCol()));
            g.drawRoundedRectangle (track, rad, 1.0f);

            const float thumbR = trackH * 0.35f;
            const float thumbCx = active ? (track.getRight() - trackH * 0.5f) : (track.getX() + trackH * 0.5f);
            g.setColour (active ? colour::onAccent : colour::textDim);
            g.fillEllipse (thumbCx - thumbR, track.getCentreY() - thumbR, thumbR * 2.0f, thumbR * 2.0f);

            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (0.5f), std::clamp (7.0f * s, 4.0f, 10.0f), 1.7f);
            }
        }

        void focusGained (FocusChangeType t) override { juce::Button::focusGained (t); repaint(); }
        void focusLost (FocusChangeType t) override { juce::Button::focusLost (t); repaint(); }
    };

    // =========================================================================================
    /** Toggle pill for module switches (Via/Direct, In/Byp, Amp in, Mic/Line, Phase, Filters, Ext key, 1x/4x OS). */
    struct MrBritieView::Pill final : public juce::Button, public Scaled
    {
        enum class Style { stagePrimary, toggle, os, clip, tab };

        Pill (const juce::String& labelText, Style st)
            : juce::Button (labelText), style (st)
        {
            setClickingTogglesState (false);
            setWantsKeyboardFocus (true);
            setTitle (labelText);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void setOn (bool on)
        {
            if (getToggleState() != on)
            {
                setToggleState (on, juce::dontSendNotification);
                repaint();
            }
        }

        void setEngaged (bool live)
        {
            if (engagedFlag != live)
            {
                engagedFlag = live;
                repaint();
            }
        }

        void setAccentColour (juce::Colour col)
        {
            if (accentCol != col)
            {
                accentCol = col;
                repaint();
            }
        }

        void setBase (const juce::String& tip) { base = tip; setTooltip (tip); }
        void setNote (const juce::String& n) { setTooltip (n.isNotEmpty() ? (base + " " + n) : base); }
        void setLabels (const juce::String& onText, const juce::String& offText) { textOn = onText; textOff = offText; }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const float s = ui;
            const bool on = getToggleState();
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp ((style == Style::clip ? 4.5f : 6.5f) * s, 3.5f, 10.0f);
            const auto idleBg = down ? colour::controlDown : (highlighted ? colour::controlHover : colour::control);
            const bool dark = currentLook().dark;
            const bool hc = currentLook().id == "high-contrast";

            juce::Colour bg = idleBg;
            juce::Colour border = highlighted ? colour::lineStrong : strokeCol();
            juce::Colour ink = colour::text;
            float borderW = 1.0f;
            bool showDot = false;
            juce::Colour dotCol = accentCol;

            if (style == Style::clip)
            {
                if (on)
                {
                    bg = colour::danger;
                    border = colour::danger;
                    ink = textOnColour (colour::danger);
                }
                else
                {
                    bg = idleBg;
                    border = strokeCol();
                    ink = colour::textDim;
                }
            }
            else if (style == Style::os)
            {
                if (on && engagedFlag)
                {
                    bg = colour::raised.interpolatedWith (colour::accent, dark ? 0.14f : 0.12f);
                    border = colour::raised.interpolatedWith (colour::accent, dark ? 0.56f : 0.55f);
                    dotCol = colour::accent;
                    showDot = true;
                    ink = colour::text;
                }
                else if (on && ! engagedFlag)
                {
                    bg = colour::raised.interpolatedWith (colour::accent, 0.08f);
                    border = colour::raised.interpolatedWith (colour::accent, 0.34f);
                    dotCol = colour::textDim;
                    showDot = true;
                    ink = colour::textDim;
                }
                else
                {
                    bg = idleBg;
                    border = highlighted ? colour::lineStrong : strokeCol();
                    ink = engagedFlag ? colour::text : colour::textDim;
                }
            }
            else if (style == Style::tab)
            {
                if (on)
                {
                    bg = colour::accent;
                    border = colour::accent;
                    ink = colour::onAccent;
                }
                else
                {
                    bg = idleBg;
                    border = highlighted ? colour::lineStrong : strokeCol();
                    ink = colour::text;
                }
            }
            else
            {
                // stagePrimary or toggle
                if (on && engagedFlag)
                {
                    bg = down ? colour::accent.darker (0.1f) : colour::accent;
                    border = colour::accent;
                    ink = colour::onAccent;
                }
                else if (on && ! engagedFlag)
                {
                    // Remembered ON while parent stage is skipped/bypassed (see Frame 03)
                    const auto softTone = hc ? colour::accent : accentCol;
                    bg = colour::raised.interpolatedWith (softTone, dark ? 0.10f : 0.12f);
                    border = colour::raised.interpolatedWith (softTone, dark ? 0.40f : 0.45f);
                    ink = softTone.interpolatedWith (colour::text, dark ? 0.35f : 0.45f);
                }
                else
                {
                    bg = idleBg;
                    border = highlighted ? colour::lineStrong : strokeCol();
                    ink = (engagedFlag || style == Style::stagePrimary) ? colour::text : colour::textDim;
                }
            }

            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (border);
            g.drawRoundedRectangle (r, rad, borderW);

            auto textR = r.reduced (3.0f * s, 0.0f);
            if (showDot && r.getWidth() >= 34.0f * s)
            {
                const float dr = std::clamp (4.8f * s, 3.2f, 7.0f);
                const float dx = r.getX() + 6.0f * s;
                g.setColour (dotCol);
                g.fillEllipse (dx, r.getCentreY() - dr * 0.5f, dr, dr);
                textR = textR.withTrimmedLeft (8.0f * s);
            }

            const auto shownText = on && textOn.isNotEmpty() ? textOn
                                   : (! on && textOff.isNotEmpty() ? textOff : getButtonText());
            g.setColour (ink);
            g.setFont (font (fs (style == Style::clip ? 9.6f : 10.9f, s),
                             (on && engagedFlag) ? Weight::semibold : Weight::medium));
            g.drawFittedText (shownText, textR.toNearestInt(), juce::Justification::centred, 1, 0.78f);

            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r, rad, 1.8f);
            }
        }

        void focusGained (FocusChangeType t) override { juce::Button::focusGained (t); repaint(); }
        void focusLost (FocusChangeType t) override { juce::Button::focusLost (t); repaint(); }

    private:
        Style style;
        bool engagedFlag = true;
        juce::Colour accentCol;
        juce::String base, textOn, textOff;
    };

    // =========================================================================================
    /** Layered v5.1 vector knob + tabular readout field with exact click/Enter editing & wheel guard. */
    struct MrBritieView::Dial final : public juce::Component, public juce::SettableTooltipClient, public Scaled
    {
        Dial (MrBritieView& o, int paramIndex, const juce::String& labelText, float radiusPx, float readoutWidthPx)
            : owner (o), index (paramIndex), label (labelText), arcRadiusBase (radiusPx), readoutWidthBase (readoutWidthPx)
        {
            if (const auto* sp = specAt (index))
            {
                lo = sp->min;
                hi = sp->max;
                def = sp->defaultValue;
                stepped = dsp::choiceCount (*sp) > 0;
                choiceN = dsp::choiceCount (*sp);
                fullName = juce::String::fromUTF8 (sp->name);
            }
            bipolar = ! stepped && lo < 0.0f && hi > 0.0f;
            fineStep = stepped ? 1.0f : ((hi - lo) <= 1.01f ? 0.01f : 0.5f);
            value = def;
            setWantsKeyboardFocus (true);
            setTitle (fullName.isNotEmpty() ? fullName : label);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            updateTip();
        }

        [[nodiscard]] bool isDragging() const noexcept { return dragging; }
        void setNote (const juce::String& n) { if (note != n) { note = n; updateTip(); } }

        void setToneAndEngaged (juce::Colour tone, bool live)
        {
            if (stageCol != tone || engagedFlag != live)
            {
                stageCol = tone;
                engagedFlag = live;
                repaint();
            }
        }

        void setValue (float v, bool notify)
        {
            v = juce::jlimit (lo, hi, std::isfinite (v) ? v : def);
            if (stepped)
                v = std::round (v);
            if (std::fabs (v - value) < 1.0e-6f && ! notify)
                return;
            const bool changed = std::fabs (v - value) >= 1.0e-6f;
            value = v;
            updateTip();
            repaint();
            if (notify && changed)
                owner.setParam (index, v, false);
        }

        [[nodiscard]] juce::Rectangle<float> readoutRect() const noexcept
        {
            const float s = ui;
            const auto b = getLocalBounds().toFloat();
            const float w = std::min (b.getWidth() - 2.0f, readoutWidthBase * s);
            const float h = std::max (14.0f, 18.0f * s);
            return { b.getCentreX() - w * 0.5f, b.getBottom() - h - 1.0f, w, h };
        }

        [[nodiscard]] juce::Point<float> knobCentre() const noexcept
        {
            const float s = ui;
            const auto b = getLocalBounds().toFloat();
            const float labelH = 14.0f * s;
            const float r = arcRadiusBase * s;
            return { b.getCentreX(), b.getY() + labelH + r + 5.0f * s };
        }

        void resized() override
        {
            if (inlineEditor != nullptr && inlineEditor->isVisible())
                inlineEditor->setBounds (readoutRect().reduced (1.0f).toNearestInt());
        }

        void paint (juce::Graphics& g) override
        {
            const float s = ui;
            const auto b = getLocalBounds().toFloat();
            const auto& lk = currentLook();
            const float labelH = 14.0f * s;
            const float r = arcRadiusBase * s;
            const auto centre = knobCentre();
            const float cx = centre.x, cy = centre.y;

            const auto activeCol = engagedFlag ? stageCol : colour::raised.interpolatedWith (colour::textDim, 0.55f);
            const auto textTone = engagedFlag ? stageTextCol (stageCol) : colour::textDim;
            const auto labelCol = engagedFlag ? colour::text : colour::text.interpolatedWith (colour::textDim, 0.55f);

            // 1. Top parameter label
            g.setColour (labelCol);
            g.setFont (font (fs (10.5f, s), Weight::semibold));
            g.drawFittedText (label, juce::Rectangle<float> (b.getX(), b.getY(), b.getWidth(), labelH).toNearestInt(),
                              juce::Justification::centred, 1, 0.78f);

            // 2. Stepped choice dots or continuous perimeter ticks
            const float norm = hi > lo ? juce::jlimit (0.0f, 1.0f, (value - lo) / (hi - lo)) : 0.0f;
            const float angle = kKnobStartRad + norm * (kKnobEndRad - kKnobStartRad);
            const float dotRingR = r + 4.0f * s;

            if (stepped && choiceN > 1)
            {
                const int activeIdx = juce::jlimit (0, choiceN - 1, juce::roundToInt (value - lo));
                const float baseDotR = std::max (0.65f, (choiceN > 16 ? 0.75f : 1.05f) * s);
                for (int k = 0; k < choiceN; ++k)
                {
                    const float f = static_cast<float> (k) / static_cast<float> (choiceN - 1);
                    const float a = kKnobStartRad + f * (kKnobEndRad - kKnobStartRad);
                    const auto pt = onCircle (cx, cy, dotRingR, a);
                    const bool isCur = (k == activeIdx);
                    const float dr = isCur ? std::max (1.25f, baseDotR * 1.45f) : baseDotR;
                    g.setColour (isCur ? activeCol : colour::textDim);
                    g.fillEllipse (pt.x - dr, pt.y - dr, dr * 2.0f, dr * 2.0f);
                }
            }
            else
            {
                const int tickCount = (arcRadiusBase >= 24.0f) ? 16 : 16;
                const float dotR = std::max (0.75f, 1.0f * s);
                for (int k = 0; k <= tickCount; ++k)
                {
                    const float f = static_cast<float> (k) / static_cast<float> (tickCount);
                    const float a = kKnobStartRad + f * (kKnobEndRad - kKnobStartRad);
                    const auto pt = onCircle (cx, cy, dotRingR, a);
                    g.setColour (colour::textDim);
                    g.fillEllipse (pt.x - dotR, pt.y - dotR, dotR * 2.0f, dotR * 2.0f);
                }
            }

            // 3. 278-degree track arc and anchored value arc (bipolar @ 0, preamp gain @ index 4)
            const float arcStroke = std::max (1.6f, 2.6f * s);
            {
                juce::Path track;
                track.addCentredArc (cx, cy, r, r, 0.0f, kKnobStartRad, kKnobEndRad, true);
                g.setColour (strokeCol());
                g.strokePath (track, juce::PathStrokeType (arcStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            float anchorNorm = 0.0f;
            if (index == mb::preGainIndex && hi > lo)
                anchorNorm = (4.0f - lo) / (hi - lo);
            else if (bipolar && hi > lo)
                anchorNorm = (0.0f - lo) / (hi - lo);
            const float anchorRad = kKnobStartRad + anchorNorm * (kKnobEndRad - kKnobStartRad);

            if (std::fabs (angle - anchorRad) > 0.008f)
            {
                juce::Path valArc;
                valArc.addCentredArc (cx, cy, r, r, 0.0f, std::min (anchorRad, angle), std::max (anchorRad, angle), true);
                g.setColour (activeCol);
                g.strokePath (valArc, juce::PathStrokeType (arcStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // 4. Layered metallic bevel + radial dome face (100% theme-token derived)
            const juce::Colour dialBase = colour::controlHover.interpolatedWith (colour::control, lk.dark ? 0.15f : 0.45f);
            const juce::Colour shade = colour::canvas.darker (lk.dark ? 0.50f : 0.18f);

            const float bevelR = r * 0.86f;
            {
                juce::ColourGradient alloy (dialBase.interpolatedWith (colour::text, lk.dark ? 0.48f : 0.25f), cx, cy - bevelR,
                                            dialBase.interpolatedWith (colour::text, lk.dark ? 0.26f : 0.10f), cx, cy + bevelR, false);
                alloy.addColour (0.35, dialBase.interpolatedWith (colour::text, 0.14f));
                alloy.addColour (0.68, shade);
                g.setGradientFill (alloy);
                g.fillEllipse (cx - bevelR, cy - bevelR, bevelR * 2.0f, bevelR * 2.0f);
            }

            const float faceR = r * 0.76f;
            {
                juce::ColourGradient face (dialBase.brighter (lk.dark ? 0.18f : 0.30f), cx - faceR * 0.12f, cy - faceR * 0.42f,
                                           dialBase.interpolatedWith (shade, lk.dark ? 0.42f : 0.16f), cx + faceR * 0.65f, cy + faceR * 0.70f, true);
                face.addColour (0.50, dialBase);
                g.setGradientFill (face);
                g.fillEllipse (cx - faceR, cy - faceR, faceR * 2.0f, faceR * 2.0f);
                g.setColour (shade.withAlpha (0.85f));
                g.drawEllipse (cx - faceR, cy - faceR, faceR * 2.0f, faceR * 2.0f, std::max (0.6f, 0.75f * s));
            }

            // 5. High-contrast pointer & arc endpoint dot
            const auto p0 = onCircle (cx, cy, r * 0.22f, angle);
            const auto p1 = onCircle (cx, cy, r * 0.67f, angle);
            g.setColour (engagedFlag ? colour::text : colour::textDim);
            g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (1.4f, 2.1f * s));

            const auto endPt = onCircle (cx, cy, r, angle);
            const float endDotR = std::max (1.3f, 1.9f * s);
            g.setColour (activeCol);
            g.fillEllipse (endPt.x - endDotR, endPt.y - endDotR, endDotR * 2.0f, endDotR * 2.0f);

            // 6. Tabular readout pill
            const auto ro = readoutRect();
            const bool editing = (inlineEditor != nullptr && inlineEditor->isVisible());
            g.setColour (fieldBg());
            g.fillRoundedRectangle (ro, std::clamp (4.0f * s, 2.5f, 6.0f));
            g.setColour (editing ? colour::accent : (hoverReadout ? strokeCol() : hairlineCol()));
            g.drawRoundedRectangle (ro, std::clamp (4.0f * s, 2.5f, 6.0f), editing ? 1.5f : 1.0f);

            if (! editing)
            {
                g.setColour (textTone);
                g.setFont (monoFont (fs (10.3f, s)));
                g.drawFittedText (formatParamValue (index, value), ro.reduced (2.0f, 0.0f).toNearestInt(),
                                  juce::Justification::centred, 1, 0.78f);
            }

            // 7. Keyboard focus ring
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (b.reduced (0.8f), std::clamp (5.0f * s, 3.0f, 8.0f), 1.8f);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const bool inRo = readoutRect().contains (e.position);
            if (inRo != hoverReadout)
            {
                hoverReadout = inRo;
                setMouseCursor (inRo ? (stepped ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::IBeamCursor)
                                     : juce::MouseCursor::UpDownResizeCursor);
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverReadout)
            {
                hoverReadout = false;
                setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                openValueEditor();
                return;
            }
            grabKeyboardFocus();
            if (readoutRect().contains (e.position))
            {
                openValueEditor();
                return;
            }
            dragging = true;
            gestureOpen = false;
            startX = e.position.x;
            lastY = e.position.y;
            dragNorm = hi > lo ? (value - lo) / (hi - lo) : 0.0f;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const bool fine = e.mods.isShiftDown() || std::fabs (e.position.x - startX) > 75.0f * ui;
            const float perFull = fine ? 1400.0f : 165.0f;
            dragNorm = juce::jlimit (0.0f, 1.0f, dragNorm + (lastY - e.position.y) / perFull);
            lastY = e.position.y;
            float v = lo + dragNorm * (hi - lo);
            if (stepped)
                v = std::round (v);
            if (std::fabs (v - value) < 1.0e-6f)
                return;
            if (! gestureOpen)
            {
                gestureOpen = true;
                owner.beginGesture (index, true);
            }
            setValue (v, true);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (gestureOpen)
                owner.beginGesture (index, false);
            gestureOpen = false;
            dragging = false;
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (! readoutRect().contains (e.position))
                commit (def);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            // Keep wheel events away from unfocused controls so scrolling never tweaks knobs.
            if (! hasKeyboardFocus (true))
            {
                juce::Component::mouseWheelMove (e, w);
                return;
            }
            if (std::fabs (w.deltaY) < 1.0e-4f)
                return;
            const float dir = w.deltaY > 0.0f ? 1.0f : -1.0f;
            const float step = stepped ? 1.0f : (e.mods.isShiftDown() ? fineStep * 0.2f : fineStep);
            commit (value + dir * step);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                openValueEditor();
                return true;
            }
            const float step = stepped ? 1.0f : (k.getModifiers().isShiftDown() ? fineStep * 0.2f : fineStep);
            if (k.getKeyCode() == juce::KeyPress::upKey || k.getKeyCode() == juce::KeyPress::rightKey)
                return commit (value + step);
            if (k.getKeyCode() == juce::KeyPress::downKey || k.getKeyCode() == juce::KeyPress::leftKey)
                return commit (value - step);
            if (k.getKeyCode() == juce::KeyPress::pageUpKey)
                return commit (value + 5.0f * step);
            if (k.getKeyCode() == juce::KeyPress::pageDownKey)
                return commit (value - 5.0f * step);
            if (k.getKeyCode() == juce::KeyPress::homeKey)
                return commit (lo);
            if (k.getKeyCode() == juce::KeyPress::endKey)
                return commit (hi);
            if (k.getKeyCode() == juce::KeyPress::backspaceKey || k.getKeyCode() == juce::KeyPress::deleteKey)
                return commit (def);
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void openValueEditor()
        {
            const auto* sp = specAt (index);
            if (sp == nullptr)
                return;

            if (stepped && choiceN > 0)
            {
                juce::PopupMenu menu;
                const int curIdx = juce::jlimit (0, choiceN - 1, juce::roundToInt (value - lo));
                for (int k = 0; k < choiceN; ++k)
                    menu.addItem (k + 1, juce::String::fromUTF8 (dsp::choiceName (*sp, static_cast<float> (k)).c_str()), true, k == curIdx);
                menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                                    [safe = juce::Component::SafePointer<Dial> (this)] (int result)
                                    {
                                        if (safe != nullptr && result > 0)
                                            safe->commit (safe->lo + static_cast<float> (result - 1));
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
                    (void) owner.commitParamText (index, entered);
                };
                inlineEditor->onEscapeKey = [this] { dismissEditor(); };
                inlineEditor->onFocusLost = [this]
                {
                    if (inlineEditor != nullptr && inlineEditor->isVisible())
                    {
                        const auto entered = inlineEditor->getText();
                        dismissEditor();
                        (void) owner.commitParamText (index, entered);
                    }
                };
                addChildComponent (*inlineEditor);
            }

            inlineEditor->setFont (monoFont (fs (10.3f, ui)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, fieldBg());
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
            inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
            inlineEditor->setBounds (readoutRect().reduced (1.0f).toNearestInt());
            if (index == mb::dynMixIndex)
                inlineEditor->setText (juce::String (juce::roundToInt (value * 100.0f)), false);
            else
                inlineEditor->setText (juce::String (value, 1), false);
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

        MrBritieView& owner;
        int index;
        juce::String label, fullName, note;
        float arcRadiusBase;
        float readoutWidthBase;

    private:
        bool commit (float v)
        {
            v = juce::jlimit (lo, hi, v);
            if (stepped)
                v = std::round (v);
            if (std::fabs (v - value) < 1.0e-6f)
                return true;
            owner.beginGesture (index, true);
            setValue (v, true);
            owner.beginGesture (index, false);
            return true;
        }

        void updateTip()
        {
            setTooltip (fullName + ": " + formatParamValue (index, value) + calibrationTip (index, value)
                        + (note.isNotEmpty() ? (". " + note) : juce::String())
                        + ". Drag vertically, Shift for fine, click value or Enter to edit, double-click resets.");
            setDescription (formatParamValue (index, value));
        }

        float lo = 0.0f, hi = 1.0f, def = 0.0f, value = 0.0f, fineStep = 0.5f, dragNorm = 0.0f, lastY = 0.0f, startX = 0.0f;
        int choiceN = 0;
        bool stepped = false, bipolar = false, dragging = false, gestureOpen = false, hoverReadout = false, engagedFlag = true;
        juce::Colour stageCol;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // =========================================================================================
    /** Analog wet GR needle meter with cached static face: 0 dB right -> -20 dB left (pre-Mix). */
    struct MrBritieView::GrMeter final : public juce::Component, public juce::SettableTooltipClient, public Scaled
    {
        explicit GrMeter (const juce::String& titleText) : title (titleText)
        {
            setTitle (titleText + " wet gain reduction");
        }

        void setReading (float grDb, bool stageActive)
        {
            const bool activeChanged = (stageActive != activeFlag);
            if (std::fabs (grDb - shown) > 0.004f || activeChanged)
            {
                shown = grDb;
                activeFlag = stageActive;
                if (activeChanged)
                    cacheValid = false;
                repaint();
            }
        }

        void invalidateCache() noexcept
        {
            cacheValid = false;
            repaint();
        }

        void resized() override { cacheValid = false; }

        void paint (juce::Graphics& g) override
        {
            const int w = getWidth(), h = getHeight();
            if (w <= 2 || h <= 2)
                return;

            const auto& lk = currentLook();
            const juce::String lookKey = lk.id + "|" + juce::String (lk.dark ? 1 : 0) + "|"
                                       + juce::String (static_cast<int> (colour::canvas.getARGB())) + "|"
                                       + juce::String (static_cast<int> (colour::accent.getARGB())) + "|"
                                       + juce::String (activeFlag ? 1 : 0);
            if (! cacheValid || cachedKey != lookKey || faceCache.getWidth() != w || faceCache.getHeight() != h)
                rebuildStaticFace (w, h, lookKey);

            g.drawImageAt (faceCache, 0, 0);

            // Moving needle + pivot + tabular readout only
            const float sx = static_cast<float> (w) / 143.0f;
            const float sy = static_cast<float> (h) / 93.0f;
            const float s = std::min (sx, sy);
            const bool hc = (lk.id == "high-contrast");
            const bool litPaper = activeFlag && ! hc;

            const juce::Colour paperInk = colour::onContent.interpolatedWith (colour::warning.darker (0.78f), 0.30f);
            const juce::Colour markCol = litPaper ? paperInk : colour::text;
            const juce::Colour pivotInner = litPaper ? paperInk.interpolatedWith (colour::pianoWhite, 0.25f) : colour::textDim;

            const float cx = static_cast<float> (w) * 0.5f;
            const float cy = 72.0f * sy;
            const float needleLen = 42.0f * s;

            const float gr = juce::jlimit (0.0f, 20.0f, shown);
            const float angDeg = 54.0f - (gr / 20.0f) * 108.0f;   // 0 dB -> +54 deg (right), -20 dB -> -54 deg (left)
            const float angRad = angDeg * kPi / 180.0f;
            const auto tip = onCircle (cx, cy, needleLen, angRad);

            g.setColour (markCol);
            g.drawLine (cx, cy, tip.x, tip.y, std::max (1.2f, 1.55f * s));
            const float pivR = std::max (2.0f, 2.8f * s);
            g.fillEllipse (cx - pivR, cy - pivR, pivR * 2.0f, pivR * 2.0f);
            g.setColour (pivotInner);
            g.fillEllipse (cx - pivR * 0.42f, cy - pivR * 0.42f, pivR * 0.84f, pivR * 0.84f);

            const juce::String readout = (gr < 0.05f)
                                       ? juce::String ("0.0 dB")
                                       : (utf8Minus() + juce::String (gr, 1) + " dB");
            g.setColour (markCol);
            g.setFont (monoFont (std::max (8.5f, 10.5f * s)));
            g.drawText (readout, juce::Rectangle<float> (4.0f * sx, cy + 4.5f * sy, static_cast<float> (w) - 8.0f * sx, 14.0f * sy).toNearestInt(),
                        juce::Justification::centred, false);
        }

    private:
        void rebuildStaticFace (int w, int h, const juce::String& lookKey)
        {
            faceCache = juce::Image (juce::Image::ARGB, w, h, true);
            juce::Graphics g (faceCache);

            const float sx = static_cast<float> (w) / 143.0f;
            const float sy = static_cast<float> (h) / 93.0f;
            const float s = std::min (sx, sy);
            const auto b = juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (w), static_cast<float> (h));
            const auto& lk = currentLook();
            const bool hc = (lk.id == "high-contrast");
            const bool litPaper = activeFlag && ! hc;

            // Outer recessed bezel
            g.setColour (fieldBg());
            g.fillRoundedRectangle (b, std::clamp (6.5f * s, 4.0f, 10.0f));
            g.setColour (strokeCol());
            g.drawRoundedRectangle (b.reduced (0.5f), std::clamp (6.5f * s, 4.0f, 10.0f), 1.0f);

            // Inner meter face
            const auto face = b.reduced (std::max (2.0f, 3.2f * s));
            const float faceRad = std::clamp (4.2f * s, 2.5f, 7.0f);
            const juce::Colour paperHi  = colour::pianoWhite.brighter (0.45f).interpolatedWith (colour::band6, 0.14f);
            const juce::Colour paperMid = colour::pianoWhite.brighter (0.20f).interpolatedWith (colour::band6, 0.28f);
            const juce::Colour paperLo  = colour::pianoWhite.darker (0.04f).interpolatedWith (colour::band6, 0.36f);
            const juce::Colour paperInk = colour::onContent.interpolatedWith (colour::warning.darker (0.78f), 0.30f);
            const juce::Colour paperSub = paperInk.interpolatedWith (paperMid, 0.28f);

            if (litPaper)
            {
                juce::ColourGradient paper (paperHi, face.getX() + face.getWidth() * 0.48f, face.getY() + face.getHeight() * 0.28f,
                                            paperLo, face.getRight(), face.getBottom(), true);
                paper.addColour (0.55, paperMid);
                g.setGradientFill (paper);
                g.fillRoundedRectangle (face, faceRad);
            }
            else if (activeFlag && hc)
            {
                // High Contrast flat dark meter face (Frame 03 style)
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (face, faceRad);
            }
            else
            {
                // Bypassed / inactive muted face
                g.setColour (colour::control);
                g.fillRoundedRectangle (face, faceRad);
            }
            g.setColour (hairlineCol());
            g.drawRoundedRectangle (face, faceRad, 1.0f);

            const juce::Colour markCol  = litPaper ? paperInk : colour::text;
            const juce::Colour mutedCol = litPaper ? paperSub : colour::textDim;
            const juce::Colour redCol   = litPaper ? colour::danger.darker (0.34f) : colour::danger;

            // Header labels: COMPRESSOR / LIMITER left, WET GR / BYPASS right
            g.setColour (markCol);
            g.setFont (font (std::max (7.5f, 9.2f * s), Weight::semibold));
            g.drawText (title, juce::Rectangle<float> (face.getX() + 6.0f * sx, face.getY() + 2.5f * sy, 80.0f * sx, 13.0f * sy).toNearestInt(),
                        juce::Justification::centredLeft, true);
            g.setColour (mutedCol);
            g.setFont (font (std::max (7.0f, 8.6f * s), Weight::semibold));
            g.drawText (activeFlag ? "WET GR" : "BYPASS",
                        juce::Rectangle<float> (face.getRight() - 52.0f * sx, face.getY() + 2.5f * sy, 46.0f * sx, 13.0f * sy).toNearestInt(),
                        juce::Justification::centredRight, true);

            // Scale arc: -20 dB at -54 deg (left) .. 0 dB at +54 deg (right)
            const float cx = static_cast<float> (w) * 0.5f;
            const float cy = 72.0f * sy;
            const float arcR = 39.5f * s;
            auto angleFor = [] (float gr) noexcept { return (54.0f - (gr / 20.0f) * 108.0f) * kPi / 180.0f; };

            {
                juce::Path scaleArc;
                scaleArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, angleFor (20.0f), angleFor (0.0f), true);
                g.setColour (markCol);
                g.strokePath (scaleArc, juce::PathStrokeType (std::max (1.0f, 1.25f * s)));
            }
            {
                juce::Path redArc;
                redArc.addCentredArc (cx, cy, arcR - 1.6f * s, arcR - 1.6f * s, 0.0f, angleFor (20.0f), angleFor (12.0f), true);
                g.setColour (redCol);
                g.strokePath (redArc, juce::PathStrokeType (std::max (1.6f, 2.5f * s)));
            }

            // 21 ticks (0..20 dB) + numeric marks (-20, -15, -10, -5, 0)
            for (int d = 0; d <= 20; ++d)
            {
                const bool major = (d % 5 == 0);
                const float ang = angleFor (static_cast<float> (d));
                const auto p0 = onCircle (cx, cy, arcR, ang);
                const auto p1 = onCircle (cx, cy, arcR + (major ? 4.4f : 2.5f) * s, ang);
                g.setColour (major ? markCol : mutedCol);
                g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.8f, 0.95f * s));
            }

            g.setColour (mutedCol);
            g.setFont (font (std::max (7.0f, 8.2f * s), Weight::semibold));
            for (int d = 0; d <= 20; d += 5)
            {
                const float ang = angleFor (static_cast<float> (d));
                const auto pt = onCircle (cx, cy, arcR + 10.6f * s, ang);
                const juce::String lbl = (d == 0) ? "0" : ("-" + juce::String (d));
                g.drawText (lbl, juce::Rectangle<float> (pt.x - 11.0f * s, pt.y - 5.0f * s, 22.0f * s, 10.0f * s).toNearestInt(),
                            juce::Justification::centred, false);
            }

            cachedKey = lookKey;
            cacheValid = true;
        }

        juce::String title;
        float shown = 0.0f;
        bool activeFlag = false;
        juce::Image faceCache;
        juce::String cachedKey;
        bool cacheValid = false;
    };

    // =========================================================================================
    /** Compact IN / OUT peak bars + dBFS numeric readouts inside the Dynamics peak rail. */
    struct MrBritieView::IoMeter final : public juce::Component, public juce::SettableTooltipClient, public Scaled
    {
        IoMeter()
        {
            setTooltip ("Peak level at insert input (IN) and output (OUT) in dBFS");
            setTitle ("Input and output peak levels");
        }

        void setLevels (float inDb, float outDb)
        {
            if (std::fabs (inDb - inShown) > 0.1f || std::fabs (outDb - outShown) > 0.1f)
            {
                inShown = inDb;
                outShown = outDb;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float sx = b.getWidth() / 76.0f;
            const float sy = b.getHeight() / 68.0f;
            const float s = std::min (sx, sy);

            const float cxIn = 20.0f * sx;
            const float cxOut = 56.0f * sx;
            const float barW = std::max (5.0f, 6.8f * sx);
            const float barTop = 19.0f * sy;
            const float barH = std::max (14.0f, 32.0f * sy);

            g.setColour (colour::textDim);
            g.setFont (font (std::max (7.2f, 8.6f * s), Weight::semibold));
            g.drawText ("IN", juce::Rectangle<float> (cxIn - 16.0f * sx, 2.0f * sy, 32.0f * sx, 13.0f * sy).toNearestInt(), juce::Justification::centred, false);
            g.drawText ("OUT", juce::Rectangle<float> (cxOut - 16.0f * sx, 2.0f * sy, 32.0f * sx, 13.0f * sy).toNearestInt(), juce::Justification::centred, false);

            drawPeakBar (g, { cxIn - barW * 0.5f, barTop, barW, barH }, inShown, s);
            drawPeakBar (g, { cxOut - barW * 0.5f, barTop, barW, barH }, outShown, s);

            g.setColour (colour::textDim);
            g.setFont (monoFont (std::max (7.0f, 8.4f * s)));
            g.drawText (formatPeak (inShown), juce::Rectangle<float> (cxIn - 18.0f * sx, barTop + barH + 2.0f * sy, 36.0f * sx, 13.0f * sy).toNearestInt(), juce::Justification::centred, false);
            g.drawText (formatPeak (outShown), juce::Rectangle<float> (cxOut - 18.0f * sx, barTop + barH + 2.0f * sy, 36.0f * sx, 13.0f * sy).toNearestInt(), juce::Justification::centred, false);
        }

    private:
        [[nodiscard]] static juce::String formatPeak (float db)
        {
            if (db <= -75.0f)
                return utf8Minus() + utf8Inf();
            if (std::fabs (db) < 0.05f)
                return "0.0";
            return (db > 0.0f ? "+" : "") + juce::String (db, 1);
        }

        void drawPeakBar (juce::Graphics& g, juce::Rectangle<float> r, float db, float s) const
        {
            const float rad = std::clamp (2.5f * s, 1.5f, 4.0f);
            g.setColour (colour::control);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hairlineCol());
            g.drawRoundedRectangle (r, rad, 0.9f);

            const float frac = juce::jlimit (0.0f, 1.0f, (db + 54.0f) / 54.0f);
            const float fillH = frac * r.getHeight();
            if (fillH >= 0.8f)
            {
                const auto col = db >= 0.0f ? colour::danger : colour::meterLow;
                g.setColour (col);
                g.fillRoundedRectangle (r.getX(), r.getBottom() - fillH, r.getWidth(), fillH, std::clamp (1.8f * s, 1.0f, 3.0f));
            }
        }

        float inShown = -96.0f, outShown = -96.0f;
    };

    // =========================================================================================
    struct MrBritieView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrBritieView& o) : owner (o)
        {
            setTooltip ("Drag to resize (50% - 200%). Double-click resets to 100%. Right-click for sizes.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
            setTitle ("Resize");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (4.0f);
            g.setColour (hovering || dragging ? colour::accent : colour::textDim);
            for (int i = 0; i < 3; ++i)
            {
                const float inset = 2.0f + static_cast<float> (i) * 4.0f;
                g.drawLine (r.getRight() - inset, r.getBottom(), r.getRight(), r.getBottom() - inset, 1.3f);
            }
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrBritieView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrBritieView::baseHeight);
            const float next = MrBritieView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrBritieView::defaultScale);
        }

        MrBritieView& owner;
        bool hovering = false, dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================================
    /** Scrollable inline Controls drawer covering all 34 parameters grouped by stage. */
    struct MrBritieView::ControlsDrawer final : public juce::Component
    {
        struct Row final : public juce::Component
        {
            Row (MrBritieView& o, int idx) : owner (o), paramIdx (idx), toggle ("On", "Off", colour::accent)
            {
                const auto* sp = specAt (idx);
                if (sp == nullptr)
                    return;
                name = juce::String::fromUTF8 (sp->name);
                if (dsp::choiceCount (*sp) > 0)
                {
                    kind = Kind::choice;
                    for (int k = 0; k < dsp::choiceCount (*sp); ++k)
                        combo.addItem (juce::String::fromUTF8 (dsp::choiceName (*sp, static_cast<float> (k)).c_str()), k + 1);
                    combo.setTitle (name);
                    combo.onChange = [this]
                    {
                        const int sel = combo.getSelectedId() - 1;
                        if (sel >= 0)
                            owner.setParamWithGesture (paramIdx, static_cast<float> (sel));
                    };
                    addAndMakeVisible (combo);
                }
                else if (sp->toggle)
                {
                    kind = Kind::toggle;
                    toggle.setLabels (toggleDisplayText (idx, true), toggleDisplayText (idx, false));
                    toggle.setClickingTogglesState (false);
                    toggle.setTitle (name);
                    toggle.onClick = [this] { owner.toggleParam (paramIdx); };
                    addAndMakeVisible (toggle);
                }
                else
                {
                    kind = Kind::slider;
                    slider.setSliderStyle (juce::Slider::LinearHorizontal);
                    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                    slider.setRange (sp->min, sp->max, (sp->max - sp->min <= 1.01f) ? 0.01 : 0.1);
                    slider.setDoubleClickReturnValue (true, sp->defaultValue);
                    slider.setTitle (name);
                    slider.onDragStart = [this] { owner.beginGesture (paramIdx, true); };
                    slider.onDragEnd   = [this] { owner.beginGesture (paramIdx, false); };
                    slider.onValueChange = [this]
                    {
                        if (! syncing)
                            owner.setParam (paramIdx, static_cast<float> (slider.getValue()), false);
                        repaint();
                    };
                    addAndMakeVisible (slider);
                }
            }

            void syncFromOwner()
            {
                syncing = true;
                const float v = owner.param (paramIdx);
                if (kind == Kind::choice)
                    combo.setSelectedId (juce::roundToInt (v) + 1, juce::dontSendNotification);
                else if (kind == Kind::toggle)
                    toggle.setToggleState (v >= 0.5f, juce::dontSendNotification);
                else if (! slider.isMouseButtonDown())
                    slider.setValue (v, juce::dontSendNotification);
                syncing = false;
                repaint();
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (6, 2);
                const int nameW = std::min (190, r.getWidth() / 2);
                r.removeFromLeft (nameW);
                if (kind == Kind::choice)
                    combo.setBounds (r.removeFromRight (std::min (148, r.getWidth())));
                else if (kind == Kind::toggle)
                    toggle.setBounds (r.removeFromRight (std::min (132, r.getWidth())).withSizeKeepingCentre (std::min (132, r.getWidth()), 22));
                else
                {
                    r.removeFromRight (74);
                    slider.setBounds (r.reduced (4, 0));
                }
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().reduced (6, 0);
                g.setColour (colour::text);
                g.setFont (font (11.5f, Weight::medium));
                g.drawText (name, r.withWidth (std::min (190, r.getWidth() / 2)), juce::Justification::centredLeft, true);

                if (kind == Kind::slider)
                {
                    g.setColour (colour::textDim);
                    g.setFont (monoFont (10.5f));
                    g.drawText (formatParamValue (paramIdx, owner.param (paramIdx)),
                                r.withLeft (r.getRight() - 70), juce::Justification::centredRight, true);
                }
                g.setColour (hairlineCol().withAlpha (0.6f));
                g.drawHorizontalLine (getHeight() - 1, 6.0f, static_cast<float> (getWidth() - 6));
            }

            enum class Kind { slider, toggle, choice };
            MrBritieView& owner;
            int paramIdx = 0;
            Kind kind = Kind::slider;
            juce::String name;
            bool syncing = false;
            juce::Slider slider;
            PillSwitch toggle;
            juce::ComboBox combo;
        };

        struct ListContent final : public juce::Component
        {
            explicit ListContent (MrBritieView& o)
            {
                for (int i = 0; i < mb::paramCount; ++i)
                {
                    auto row = std::make_unique<Row> (o, i);
                    addAndMakeVisible (*row);
                    rows.push_back (std::move (row));
                }
            }

            void syncAll()
            {
                for (auto& r : rows)
                    r->syncFromOwner();
            }

            int preferredHeight() const noexcept { return 3 * 24 + mb::paramCount * 30 + 12; }

            void resized() override
            {
                const int w = getWidth();
                int y = 4;
                auto placeGroup = [&] (int from, int to)
                {
                    y += 24;
                    for (int i = from; i <= to; ++i)
                    {
                        rows[static_cast<size_t> (i)]->setBounds (0, y, w, 30);
                        y += 30;
                    }
                };
                placeGroup (0, 9);
                placeGroup (10, 20);
                placeGroup (21, 33);
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::raised);
                const int w = getWidth();
                int y = 4;
                auto drawHeader = [&] (const juce::String& title, juce::Colour accent, int count)
                {
                    g.setColour (colour::control);
                    g.fillRect (0, y, w, 24);
                    g.setColour (accent);
                    g.fillRect (0, y, 3, 24);
                    g.setColour (colour::text);
                    g.setFont (font (11.5f, Weight::semibold));
                    g.drawText (title, 10, y, w - 20, 24, juce::Justification::centredLeft, true);
                    y += 24 + count * 30;
                };
                drawHeader ("Preamp (0-9)", colour::band6, 10);
                drawHeader ("Channel (10-20)", colour::band4, 11);
                drawHeader ("Dynamics (21-33)", colour::accent, 13);
            }

            std::vector<std::unique_ptr<Row>> rows;
        };

        explicit ControlsDrawer (MrBritieView& o) : owner (o), list (o)
        {
            setWantsKeyboardFocus (true);
            closeBtn.setTooltip ("Close controls drawer (Escape)");
            closeBtn.onClick = [this] { owner.setControlsDrawerOpen (false); };
            addAndMakeVisible (closeBtn);

            vp.setViewedComponent (&list, false);
            vp.setScrollBarsShown (true, false);
            vp.setScrollBarThickness (10);
            addAndMakeVisible (vp);
        }

        ~ControlsDrawer() override { vp.setViewedComponent (nullptr, false); }

        void syncAll() { list.syncAll(); }

        void resized() override
        {
            auto r = getLocalBounds().reduced (1);
            auto hdr = r.removeFromTop (32);
            closeBtn.setBounds (hdr.removeFromRight (64).reduced (4, 4));
            vp.setBounds (r);
            list.setSize (std::max (200, vp.getMaximumVisibleWidth()), list.preferredHeight());
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (colour::raised);
            g.fillRoundedRectangle (r, 8.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.2f);
            g.setColour (colour::text);
            g.setFont (font (12.5f, Weight::semibold));
            g.drawText ("All Controls (" + juce::String (mb::paramCount) + ")", 12, 4, getWidth() - 88, 24, juce::Justification::centredLeft, true);
            g.setColour (hairlineCol());
            g.drawHorizontalLine (32, 1.0f, static_cast<float> (getWidth() - 1));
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

        MrBritieView& owner;
        ListContent list;
        juce::Viewport vp;
        juce::TextButton closeBtn { "Close" };
    };

    // =========================================================================================
    /** All three signal-order module panels & controls. Lives inside the bounded viewport. */
    struct MrBritieView::Pane final : public juce::Component
    {
        using Style = Pill::Style;

        explicit Pane (MrBritieView& o) : owner (o)
        {
            setOpaque (true);
            setWantsKeyboardFocus (false);

            auto makeDialBounds = [] (float cx, float cy, float r, float roW) -> juce::Rectangle<float>
            {
                const float w = std::max (roW + 2.0f, r * 2.0f + 16.0f);
                const float top = cy - r - 19.0f;
                const float bottom = cy + r + 26.0f;
                return { cx - w * 0.5f, top, w, bottom - top };
            };

            // ---- Preamp (section 0: card x=12, y=52 -> local x=0..224, y=0..376)
            addPill (viaPill, 0, 122.0f, 7.0f, 49.0f, 22.0f, "Via preamp: inserts the preamp ahead of Channel; Direct skips the entire Preamp.", mb::viaPreampIndex);
            addPill (preOsPill, 0, 176.0f, 7.0f, 40.0f, 22.0f, "Preamp oversampling (1x normal or 4x oversampled at constant 48-sample latency).", mb::preOsIndex);
            addPill (ampPill, 0, 12.0f, 64.0f, 67.0f, 24.0f, "Amp stage enable: on Via, Amp out still permits filters, polarity and output.", mb::preAmpInIndex);
            addPill (micPill, 0, 84.0f, 64.0f, 55.0f, 24.0f, "Preamp input mode: Line or Mic (independent of Channel mode).", mb::preMicIndex);
            addPill (phasePill, 0, 144.0f, 64.0f, 67.0f, 24.0f, "Polarity invert for both channels while Via Preamp is active.", mb::prePhaseIndex);
            addDial (preGain, 0, makeDialBounds (62.0f, 149.0f, 28.0f, 85.0f));
            addDial (preOutput, 0, makeDialBounds (162.0f, 149.0f, 28.0f, 85.0f));
            addPill (filtPill, 0, 12.0f, 229.0f, 103.0f, 25.0f, "Preamp 12 dB/oct HPF and LPF enable. Independent of Amp in.", mb::preFiltersInIndex);
            addDial (preHpf, 0, makeDialBounds (62.0f, 310.0f, 26.0f, 85.0f));
            addDial (preLpf, 0, makeDialBounds (162.0f, 310.0f, 26.0f, 85.0f));

            // ---- Channel (section 1: card x=246, y=52 -> local x=0..276, y=0..376)
            addPill (chInPill, 1, 174.0f, 7.0f, 49.0f, 22.0f, "Channel In: engages channel amp, HPF, 3-band EQ and Trim. Byp skips all of them.", mb::chInIndex);
            addPill (chOsPill, 1, 228.0f, 7.0f, 40.0f, 22.0f, "Channel oversampling (1x normal or 4x oversampled at constant 48-sample latency).", mb::chOsIndex);
            addDial (chHigh, 1, makeDialBounds (220.0f, 74.0f, 16.0f, 76.0f));
            addDial (chMidFreq, 1, makeDialBounds (133.0f, 153.0f, 16.0f, 76.0f));
            addDial (chMidGain, 1, makeDialBounds (220.0f, 153.0f, 16.0f, 76.0f));
            addDial (chLowFreq, 1, makeDialBounds (133.0f, 232.0f, 16.0f, 76.0f));
            addDial (chLowGain, 1, makeDialBounds (220.0f, 232.0f, 16.0f, 76.0f));
            addPill (chMicPill, 1, 168.0f, 277.0f, 95.0f, 21.0f, "Channel input mode: Line or Mic (independent of Preamp mode).", mb::chMicIndex);
            addDial (chGain, 1, makeDialBounds (50.0f, 333.0f, 16.0f, 72.0f));
            addDial (chHpf, 1, makeDialBounds (138.0f, 333.0f, 16.0f, 72.0f));
            addDial (chTrim, 1, makeDialBounds (226.0f, 333.0f, 16.0f, 72.0f));

            // ---- Dynamics (section 2: card x=532, y=52 -> local x=0..396, y=0..376)
            addPill (dynInPill, 2, 294.0f, 7.0f, 49.0f, 22.0f, "Dynamics In: stereo-linked Compressor -> Limiter -> Mix -> Post gain.", mb::dynInIndex);
            addPill (dynOsPill, 2, 348.0f, 7.0f, 40.0f, 22.0f, "Dynamics oversampling (1x normal or 4x oversampled at constant 48-sample latency).", mb::dynOsIndex);
            add (compMeter, compMeter, 2, { 12.0f, 41.0f, 143.0f, 93.0f });
            add (limMeter, limMeter, 2, { 160.0f, 41.0f, 143.0f, 93.0f });
            add (ioMeter, ioMeter, 2, { 309.0f, 41.0f, 76.0f, 68.0f });
            add (clipPill, clipPill, 2, { 314.0f, 110.0f, 66.0f, 20.0f });
            clipPill.setBase ("Output reached 0 dBFS or above. Click to clear overload latch.");
            clipPill.setLabels ("CLIP", "CLIP");
            clipPill.onClick = [this] { owner.clearOverload(); };
            compMeter.setTooltip ("Compressor wet gain reduction measured pre-Mix (0 dB right to -20 dB left).");
            limMeter.setTooltip ("Limiter wet gain reduction measured pre-Mix (0 dB right to -20 dB left).");

            addDial (compThresh, 2, makeDialBounds (146.0f, 175.0f, 15.0f, 81.0f));
            addDial (compRecovery, 2, makeDialBounds (240.0f, 175.0f, 15.0f, 81.0f));
            addDial (compRatio, 2, makeDialBounds (334.0f, 175.0f, 15.0f, 81.0f));

            addDial (limThresh, 2, makeDialBounds (55.0f, 251.0f, 15.0f, 81.0f));
            addDial (limRecovery, 2, makeDialBounds (146.0f, 251.0f, 15.0f, 81.0f));
            addDial (dynMix, 2, makeDialBounds (240.0f, 251.0f, 15.0f, 81.0f));
            addDial (dynGain, 2, makeDialBounds (334.0f, 251.0f, 15.0f, 81.0f));

            addPill (extPill, 2, 13.0f, 323.0f, 82.0f, 23.0f, "External key (compressor detector only; limiter always tracks post-compressor program).", mb::dynExtIndex);
            addDial (scLow, 2, makeDialBounds (146.0f, 329.0f, 15.0f, 81.0f));
            addDial (scMid, 2, makeDialBounds (240.0f, 329.0f, 15.0f, 81.0f));
            addDial (scHigh, 2, makeDialBounds (334.0f, 329.0f, 15.0f, 81.0f));

            viaPill.setLabels ("Via", "Direct");
            ampPill.setLabels ("Amp in", "Amp out");
            micPill.setLabels ("Mic", "Line");
            phasePill.setLabels (utf8Phase() + " Inv.", "Phase");
            filtPill.setLabels ("Filters in", "Filters out");
            chInPill.setLabels ("In", "Byp");
            chMicPill.setLabels ("Ch " + utf8Dot() + " Mic", "Ch " + utf8Dot() + " Line");
            dynInPill.setLabels ("In", "Byp");
            extPill.setLabels ("Ext key on", "Ext key off");
            const juce::String os1 = "1" + utf8Times();
            const juce::String os4 = "4" + utf8Times();
            preOsPill.setLabels (os4, os1);
            chOsPill.setLabels (os4, os1);
            dynOsPill.setLabels (os4, os1);
        }

        struct Item
        {
            juce::Component* c;
            Scaled* sc;
            int section;
            juce::Rectangle<float> r;
        };

        void add (juce::Component& c, Scaled& sc, int section, juce::Rectangle<float> r)
        {
            items.push_back ({ &c, &sc, section, r });
            addAndMakeVisible (c);
        }

        void addDial (Dial& d, int section, juce::Rectangle<float> r)
        {
            add (d, d, section, r);
            dials.push_back (&d);
        }

        void addPill (Pill& p, int section, float x, float y, float w, float h, const juce::String& tip, int paramIndex)
        {
            add (p, p, section, { x, y, w, h });
            p.setBase (tip);
            p.onClick = [this, paramIndex] { owner.toggleParam (paramIndex); };
            pills.push_back (&p);
            pillParams.push_back (paramIndex);
        }

        void layoutAll (bool compact, float s, int tab)
        {
            const float W = static_cast<float> (getWidth()), H = static_cast<float> (getHeight());
            if (! compact)
            {
                secScale = s;
                const float ox = (W - static_cast<float> (baseWidth) * s) * 0.5f;
                const float oy = (H - kPaneDesignH * s) * 0.5f;
                for (int i = 0; i < 3; ++i)
                {
                    secShown[static_cast<size_t> (i)] = true;
                    secOrigin[static_cast<size_t> (i)] = { ox + kColX[i] * s, oy + kCardTopInPane * s };
                }
            }
            else
            {
                secScale = kCompactScale;
                for (int i = 0; i < 3; ++i)
                {
                    secShown[static_cast<size_t> (i)] = (i == tab);
                    secOrigin[static_cast<size_t> (i)] = { std::max (6.0f, (W - kColW[i] * kCompactScale) * 0.5f), 6.0f };
                }
            }

            for (auto& it : items)
            {
                const bool shown = secShown[static_cast<size_t> (it.section)];
                it.c->setVisible (shown);
                if (! shown)
                    continue;
                const auto o = secOrigin[static_cast<size_t> (it.section)];
                it.sc->ui = secScale;
                it.c->setBounds (juce::roundToInt (o.x + it.r.getX() * secScale),
                                 juce::roundToInt (o.y + it.r.getY() * secScale),
                                 std::max (1, juce::roundToInt (it.r.getWidth() * secScale)),
                                 std::max (1, juce::roundToInt (it.r.getHeight() * secScale)));
                it.c->repaint();
            }
            repaint();
        }

        void focusOfChildComponentChanged (FocusChangeType) override
        {
            auto* f = juce::Component::getCurrentlyFocusedComponent();
            if (f == nullptr || ! isParentOf (f) || ! owner.isCompact())
                return;
            const auto view = owner.viewport.getViewArea();
            const auto r = getLocalArea (f, f->getLocalBounds()).expanded (4);
            int nx = view.getX(), ny = view.getY();
            if (r.getBottom() > view.getBottom()) ny = r.getBottom() - view.getHeight();
            if (r.getY() < ny) ny = r.getY();
            if (r.getRight() > view.getRight()) nx = r.getRight() - view.getWidth();
            if (r.getX() < nx) nx = r.getX();
            owner.viewport.setViewPosition (std::max (0, nx), std::max (0, ny));
        }

        void setLive (const mb::Telemetry& t, bool live)
        {
            tel = t;
            hasLive = live;
        }

        void invalidateMeters()
        {
            compMeter.invalidateCache();
            limMeter.invalidateCache();
        }

        void sync()
        {
            auto v = [this] (int i) { return owner.values[static_cast<size_t> (i)]; };
            const bool active = ! owner.bypassed;
            const bool via = v (mb::viaPreampIndex) >= 0.5f;
            const bool amp = v (mb::preAmpInIndex) >= 0.5f;
            const bool filt = v (mb::preFiltersInIndex) >= 0.5f;
            const bool chIn = v (mb::chInIndex) >= 0.5f;
            const bool dynIn = v (mb::dynInIndex) >= 0.5f;
            const bool lowOff = std::round (v (mb::chLowFreqIndex)) < 0.5f;
            const bool midOff = std::round (v (mb::chMidFreqIndex)) < 0.5f;

            for (size_t i = 0; i < pills.size(); ++i)
            {
                const int idx = pillParams[i];
                pills[i]->setOn (v (idx) >= 0.5f);
                const int sec = (idx < 10) ? 0 : (idx < 21 ? 1 : 2);
                pills[i]->setAccentColour (owner.stageAccent (sec));
                const bool isStageMaster = (idx == mb::viaPreampIndex || idx == mb::chInIndex || idx == mb::dynInIndex);
                pills[i]->setEngaged (isStageMaster ? active : owner.stageEngaged (idx));
            }

            if (hasLive)
            {
                preOsPill.setOn (tel.preOsActive);
                chOsPill.setOn (tel.chOsActive);
                dynOsPill.setOn (tel.dynOsActive);
                clipPill.setOn (tel.overload);
            }
            else
            {
                clipPill.setOn (false);
            }

            for (auto* d : dials)
            {
                if (! d->isDragging())
                    d->setValue (v (d->index), false);
                const int sec = (d->index < 10) ? 0 : (d->index < 21 ? 1 : 2);
                d->setToneAndEngaged (owner.stageAccent (sec), owner.stageEngaged (d->index));
            }

            const juce::String direct ("Preamp skipped in Direct path - enable Via to insert it ahead of Channel.");
            const juce::String ampOff ("Amp out: gain bypassed; Filters, Phase and Output remain active on Via.");
            const juce::String filtOff ("Filters out: HPF and LPF bypassed.");
            const juce::String chOff ("Channel bypassed: amp, HPF, EQ and Trim are skipped.");
            const juce::String dynOff ("Dynamics bypassed: compressor, limiter, Mix and Post gain are skipped.");

            preOsPill.setNote (! via ? direct : (amp ? juce::String() : juce::String ("Remembered while Amp is out.")));
            ampPill.setNote (via ? juce::String() : direct);
            micPill.setNote (! via ? direct : (amp ? juce::String() : ampOff));
            preGain.setNote (! via ? direct : (amp ? juce::String() : ampOff));
            phasePill.setNote (via ? juce::String() : direct);
            preOutput.setNote (via ? juce::String() : direct);
            filtPill.setNote (via ? juce::String() : direct);
            preHpf.setNote (! via ? direct : (filt ? juce::String() : filtOff));
            preLpf.setNote (! via ? direct : (filt ? juce::String() : filtOff));

            chOsPill.setNote (chIn ? juce::String() : chOff);
            for (auto* d : { &chHigh, &chMidFreq, &chLowFreq, &chGain, &chHpf, &chTrim })
                d->setNote (chIn ? juce::String() : chOff);
            chMicPill.setNote (chIn ? juce::String() : chOff);
            chMidGain.setNote (! chIn ? chOff : (midOff ? juce::String ("Mid freq is Off - filter removed; gain retained for recall.") : juce::String()));
            chLowGain.setNote (! chIn ? chOff : (lowOff ? juce::String ("Low freq is Off - filter removed; gain retained for recall.") : juce::String()));

            dynOsPill.setNote (dynIn ? juce::String() : dynOff);
            for (auto* d : { &limThresh, &limRecovery, &compThresh, &compRecovery, &compRatio, &dynGain, &dynMix, &scHigh, &scMid, &scLow })
                d->setNote (dynIn ? juce::String() : dynOff);
            extPill.setNote (dynIn ? juce::String() : dynOff);

            const bool dynActive = active && dynIn;
            compMeter.setReading (owner.compShown, dynActive);
            limMeter.setReading (owner.limShown, dynActive);
            repaint();
        }

        void updateMeters (float compGr, float limGr, float inDb, float outDb)
        {
            const bool dynActive = (! owner.bypassed) && (owner.param (mb::dynInIndex) >= 0.5f);
            compMeter.setReading (compGr, dynActive);
            limMeter.setReading (limGr, dynActive);
            ioMeter.setLevels (inDb, outDb);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::panel);
            const bool active = ! owner.bypassed;

            for (int sec = 0; sec < 3; ++sec)
            {
                if (! secShown[static_cast<size_t> (sec)])
                    continue;
                const auto o = secOrigin[static_cast<size_t> (sec)];
                const float sc = secScale;
                auto R = [&] (float x, float y, float w, float h) -> juce::Rectangle<float>
                {
                    return { o.x + x * sc, o.y + y * sc, w * sc, h * sc };
                };

                const auto card = R (0.0f, 0.0f, kColW[sec], kCardH);
                const float cardRad = std::clamp (9.0f * sc, 5.0f, 14.0f);
                const juce::Colour accent = owner.stageAccent (sec);
                const juce::Colour iconCol = stageTextCol (accent);

                // Card body + hairline border
                g.setColour (colour::raised);
                g.fillRoundedRectangle (card, cardRad);
                g.setColour (hairlineCol());
                g.drawRoundedRectangle (card.reduced (0.5f), cardRad, 1.0f);

                // Top 2.3 px stage accent bar
                g.setColour (accent);
                g.drawLine (o.x + 10.0f * sc, o.y + 1.2f * sc, o.x + (kColW[sec] - 10.0f) * sc, o.y + 1.2f * sc, std::max (1.8f, 2.3f * sc));

                // Stage icon + title + header separator
                const auto iconBox = R (10.5f, 9.5f, 17.0f, 17.0f);
                if (sec == 0)
                    drawWaveSineGlyph (g, iconBox, iconCol, std::max (1.2f, 1.55f * sc));
                else if (sec == 1)
                    tabler::draw (g, tabler::Icon::sliders, iconBox, iconCol, std::max (1.2f, 1.6f * sc));
                else
                    tabler::draw (g, tabler::Icon::gauge, iconBox, iconCol, std::max (1.2f, 1.6f * sc));

                static const char* const titles[3] = { "Preamp", "Channel", "Dynamics" };
                g.setColour (colour::text);
                g.setFont (font (fs (12.8f, sc), Weight::semibold));
                g.drawText (titles[sec], R (34.0f, 5.0f, 96.0f, 26.0f).toNearestInt(), juce::Justification::centredLeft, true);

                g.setColour (hairlineCol());
                g.drawLine (o.x + 9.0f * sc, o.y + 35.0f * sc, o.x + (kColW[sec] - 9.0f) * sc, o.y + 35.0f * sc, 1.0f);

                if (sec == 0)
                {
                    const bool via = owner.param (mb::viaPreampIndex) >= 0.5f;
                    const bool amp = owner.param (mb::preAmpInIndex) >= 0.5f;
                    const juce::String pathStatus = ! active ? "Host bypass"
                                                  : ! via    ? ("Direct " + utf8Dot() + " skipped")
                                                  : amp      ? "In path"
                                                             : "Amp out";
                    g.setColour (colour::text);
                    g.setFont (font (fs (11.2f, sc), Weight::semibold));
                    g.drawText ("Amp stage", R (12.0f, 42.0f, 100.0f, 18.0f).toNearestInt(), juce::Justification::centredLeft, true);
                    g.setColour (via && active ? iconCol : colour::textDim);
                    g.setFont (font (fs (10.5f, sc), Weight::medium));
                    g.drawText (pathStatus, R (104.0f, 42.0f, 107.0f, 18.0f).toNearestInt(), juce::Justification::centredRight, true);

                    g.setColour (hairlineCol());
                    g.drawLine (o.x + 12.0f * sc, o.y + 216.0f * sc, o.x + 211.0f * sc, o.y + 216.0f * sc, 1.0f);

                    g.setColour (colour::textDim);
                    g.setFont (font (fs (10.8f, sc), Weight::semibold));
                    g.drawText ("12 dB/oct", R (120.0f, 231.0f, 90.0f, 20.0f).toNearestInt(), juce::Justification::centredRight, true);
                }
                else if (sec == 1)
                {
                    // Three EQ row dividers matching Frame 01 (y = 116, 195, 274 local)
                    g.setColour (hairlineCol());
                    for (float dy : { 116.0f, 195.0f, 274.0f })
                        g.drawLine (o.x + 11.0f * sc, o.y + dy * sc, o.x + 264.0f * sc, o.y + dy * sc, 1.0f);

                    const auto drawEqShape = [&] (float baseY, int gainIdx, int shapeKind, const juce::String& titleTxt, const juce::String& subTxt)
                    {
                        const float x0 = o.x + 15.0f * sc;
                        const float y0 = o.y + baseY * sc;
                        const float w = 59.0f * sc;
                        const bool liveBand = owner.stageEngaged (gainIdx);
                        const float gainVal = owner.param (gainIdx); // -15..+15
                        const float dyGain = juce::jlimit (-10.0f, 10.0f, -gainVal * 0.62f) * sc;

                        g.setColour (strokeCol());
                        g.drawLine (x0, y0, x0 + w, y0, std::max (0.8f, 1.0f * sc));

                        juce::Path curve;
                        if (shapeKind == 0) // High shelf
                        {
                            curve.startNewSubPath (x0, y0);
                            curve.cubicTo (x0 + w * 0.45f, y0, x0 + w * 0.50f, y0 + dyGain, x0 + w, y0 + dyGain);
                        }
                        else if (shapeKind == 1) // Mid bell
                        {
                            curve.startNewSubPath (x0, y0);
                            curve.cubicTo (x0 + w * 0.28f, y0, x0 + w * 0.30f, y0 + dyGain, x0 + w * 0.50f, y0 + dyGain);
                            curve.cubicTo (x0 + w * 0.70f, y0 + dyGain, x0 + w * 0.72f, y0, x0 + w, y0);
                        }
                        else // Low shelf
                        {
                            curve.startNewSubPath (x0, y0 + dyGain);
                            curve.cubicTo (x0 + w * 0.50f, y0 + dyGain, x0 + w * 0.55f, y0, x0 + w, y0);
                        }
                        g.setColour (liveBand ? iconCol : colour::textDim);
                        g.strokePath (curve, juce::PathStrokeType (std::max (1.2f, 1.7f * sc),
                                                                   juce::PathStrokeType::curved,
                                                                   juce::PathStrokeType::rounded));

                        g.setColour (colour::text);
                        g.setFont (font (fs (10.9f, sc), Weight::semibold));
                        g.drawText (titleTxt, R (14.0f, baseY + 9.0f, 92.0f, 15.0f).toNearestInt(), juce::Justification::centredLeft, true);
                        g.setColour (colour::textDim);
                        g.setFont (font (fs (10.2f, sc), Weight::regular));
                        g.drawText (subTxt, R (14.0f, baseY + 24.0f, 92.0f, 15.0f).toNearestInt(), juce::Justification::centredLeft, true);
                    };

                    const bool midOn = std::round (owner.param (mb::chMidFreqIndex)) >= 0.5f;
                    const bool lowOn = std::round (owner.param (mb::chLowFreqIndex)) >= 0.5f;
                    drawEqShape (68.0f, mb::chHighGainIndex, 0, "High shelf", "10 kHz fixed");
                    drawEqShape (147.0f, mb::chMidGainIndex, 1, "Mid bell", midOn ? "Q 0.8" : ("Off " + utf8Dot() + " Q 0.8"));
                    drawEqShape (226.0f, mb::chLowGainIndex, 2, "Low shelf", lowOn ? "Broad" : "Off");

                    g.setColour (colour::text);
                    g.setFont (font (fs (11.2f, sc), Weight::semibold));
                    g.drawText ("Channel amp", R (12.0f, 279.0f, 110.0f, 18.0f).toNearestInt(), juce::Justification::centredLeft, true);
                }
                else
                {
                    // Peak rail frame around IN/OUT + CLIP
                    const auto rail = R (309.0f, 41.0f, 76.0f, 93.0f);
                    g.setColour (fieldBg());
                    g.fillRoundedRectangle (rail, std::clamp (6.5f * sc, 4.0f, 10.0f));
                    g.setColour (hairlineCol());
                    g.drawRoundedRectangle (rail.reduced (0.5f), std::clamp (6.5f * sc, 4.0f, 10.0f), 1.0f);

                    // Horizontal dividers between Compressor / Limiter+Mix / Detector EQ rows
                    g.setColour (hairlineCol());
                    g.drawLine (o.x + 11.0f * sc, o.y + 218.0f * sc, o.x + 384.0f * sc, o.y + 218.0f * sc, 1.0f);
                    g.drawLine (o.x + 11.0f * sc, o.y + 294.0f * sc, o.x + 384.0f * sc, o.y + 294.0f * sc, 1.0f);

                    // Compressor left heading
                    g.setColour (colour::text);
                    g.setFont (font (fs (11.5f, sc), Weight::semibold));
                    g.drawText ("Compressor", R (14.0f, 162.0f, 90.0f, 16.0f).toNearestInt(), juce::Justification::centredLeft, true);
                    g.setColour (colour::textDim);
                    g.setFont (font (fs (10.4f, sc), Weight::regular));
                    g.drawText ("Stereo link", R (14.0f, 179.0f, 90.0f, 15.0f).toNearestInt(), juce::Justification::centredLeft, true);

                    // Detector EQ left heading + Ext key status
                    g.setColour (colour::text);
                    g.setFont (font (fs (11.3f, sc), Weight::semibold));
                    g.drawText ("Detector EQ", R (14.0f, 302.0f, 90.0f, 16.0f).toNearestInt(), juce::Justification::centredLeft, true);

                    const juce::String keyStatus = owner.extKeyStatusText();
                    const bool isFallback = (keyStatus == "Int. fallback");
                    g.setColour (isFallback ? colour::warning.interpolatedWith (colour::text, currentLook().dark ? 0.25f : 0.05f)
                                            : colour::textDim);
                    g.setFont (font (fs (10.3f, sc), isFallback ? Weight::semibold : Weight::medium));
                    g.drawFittedText (keyStatus, R (10.0f, 350.0f, 88.0f, 16.0f).toNearestInt(), juce::Justification::centred, 1, 0.78f);
                }
            }
        }

        MrBritieView& owner;
        mb::Telemetry tel;
        bool hasLive = false;
        std::array<juce::Point<float>, 3> secOrigin {};
        std::array<bool, 3> secShown { true, true, true };
        float secScale = 1.0f;
        std::vector<Item> items;
        std::vector<Dial*> dials;
        std::vector<Pill*> pills;
        std::vector<int> pillParams;

        // Preamp
        Pill viaPill { "Via", Style::stagePrimary };
        Pill preOsPill { "1x", Style::os };
        Pill ampPill { "Amp in", Style::toggle };
        Pill micPill { "Line", Style::toggle };
        Pill phasePill { "Phase", Style::toggle };
        Dial preGain { owner, mb::preGainIndex, "Gain", 28.0f, 85.0f };
        Dial preOutput { owner, mb::preOutputIndex, "Output", 28.0f, 85.0f };
        Pill filtPill { "Filters in", Style::toggle };
        Dial preHpf { owner, mb::preHpfIndex, "HPF", 26.0f, 85.0f };
        Dial preLpf { owner, mb::preLpfIndex, "LPF", 26.0f, 85.0f };

        // Channel
        Pill chInPill { "In", Style::stagePrimary };
        Pill chOsPill { "1x", Style::os };
        Dial chHigh { owner, mb::chHighGainIndex, "Gain", 16.0f, 76.0f };
        Dial chMidFreq { owner, mb::chMidFreqIndex, "Frequency", 16.0f, 76.0f };
        Dial chMidGain { owner, mb::chMidGainIndex, "Gain", 16.0f, 76.0f };
        Dial chLowFreq { owner, mb::chLowFreqIndex, "Frequency", 16.0f, 76.0f };
        Dial chLowGain { owner, mb::chLowGainIndex, "Gain", 16.0f, 76.0f };
        Pill chMicPill { "Ch Line", Style::toggle };
        Dial chGain { owner, mb::chGainIndex, "Gain", 16.0f, 72.0f };
        Dial chHpf { owner, mb::chHpfIndex, "HPF", 16.0f, 72.0f };
        Dial chTrim { owner, mb::chTrimIndex, "Trim", 16.0f, 72.0f };

        // Dynamics
        Pill dynInPill { "In", Style::stagePrimary };
        Pill dynOsPill { "1x", Style::os };
        GrMeter compMeter { "COMPRESSOR" };
        GrMeter limMeter { "LIMITER" };
        IoMeter ioMeter;
        Pill clipPill { "CLIP", Style::clip };
        Dial compThresh { owner, mb::compThreshIndex, "Threshold", 15.0f, 81.0f };
        Dial compRecovery { owner, mb::compRecoveryIndex, "Recovery", 15.0f, 81.0f };
        Dial compRatio { owner, mb::compRatioIndex, "Ratio", 15.0f, 81.0f };
        Dial limThresh { owner, mb::limThreshIndex, "Lim. thresh", 15.0f, 81.0f };
        Dial limRecovery { owner, mb::limRecoveryIndex, "Lim. recovery", 15.0f, 81.0f };
        Dial dynMix { owner, mb::dynMixIndex, "Mix", 15.0f, 81.0f };
        Dial dynGain { owner, mb::dynGainIndex, "Post gain", 15.0f, 81.0f };
        Pill extPill { "Ext key off", Style::toggle };
        Dial scLow { owner, mb::scLowIndex, "Low " + utf8Dot() + " 120 Hz", 15.0f, 81.0f };
        Dial scMid { owner, mb::scMidIndex, "Mid " + utf8Dot() + " 1.6 kHz", 15.0f, 81.0f };
        Dial scHigh { owner, mb::scHighIndex, "High " + utf8Dot() + " 6 kHz", 15.0f, 81.0f };
    };

    // =========================================================================================
    namespace
    {
        /** Scrollable, token-styled rendering of the built-in guide for the Help dialog. */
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
    float MrBritieView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const double saved = props.getDoubleValue (setup::key::mrBritieDefaultScale, static_cast<double> (defaultScale));
        return (std::isfinite (saved) && saved > 0.0) ? clampScale (static_cast<float> (saved)) : defaultScale;
    }

    void MrBritieView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrBritieDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrBritieView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrBritieDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrBritieView::MrBritieView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        helpAvailable = (guides::find ("mr-britie") != nullptr);

        for (size_t i = 0; i < values.size(); ++i)
        {
            const auto* sp = specAt (static_cast<int> (i));
            values[i] = sanitize (static_cast<int> (i), sp != nullptr ? sp->defaultValue : 0.0f);
        }

        pathPill = std::make_unique<Pill> ("Direct", Pill::Style::stagePrimary);
        pathPill->setLabels ("Via Preamp", "Direct");
        pathPill->setBase ("Active signal path: Direct skips the Preamp; Via Preamp inserts it ahead of Channel.");
        pathPill->onClick = [this] { toggleParam (mb::viaPreampIndex); };
        addAndMakeVisible (*pathPill);

        presetBar = std::make_unique<PresetBar>();
        presetBar->prevBtn.setTooltip ("Load previous Mr Britie preset (sound settings only)");
        presetBar->prevBtn.onClick = [this] { stepPreset (-1); };
        presetBar->mainBtn.setTooltip ("Open searchable Mr Britie preset browser (factory, Init and user presets)");
        presetBar->mainBtn.onClick = [this] { reloadPresets(); EffectPresetView::open (studio, effectId, presetBar->mainBtn); };
        presetBar->nextBtn.setTooltip ("Load next Mr Britie preset (sound settings only)");
        presetBar->nextBtn.onClick = [this] { stepPreset (1); };
        addAndMakeVisible (*presetBar);

        savePresetButton = std::make_unique<HeaderButton> ("Save");
        savePresetButton->setTooltip ("Save current Mr Britie sound settings as your own preset");
        savePresetButton->onClick = [this] { promptSaveUserPreset(); };
        addAndMakeVisible (*savePresetButton);

        keyButton = std::make_unique<KeySelectorButton>();
        keyButton->setTooltip ("External key source for the compressor detector (limiter always tracks post-compressor program)");
        keyButton->onClick = [this] { showSidechainMenu (*keyButton); };
        addAndMakeVisible (*keyButton);

        sizeButton = std::make_unique<HeaderButton> ("100%");
        sizeButton->setTooltip ("View size (50% - 200%). Save as Default sets the size for new Mr Britie windows.");
        sizeButton->onClick = [this] { showScaleMenu (*sizeButton); };
        addAndMakeVisible (*sizeButton);

        helpButton = std::make_unique<HeaderButton> ("Help");
        helpButton->setTooltip ("Open Mr Britie walkthroughs and troubleshooting");
        helpButton->onClick = [this] { showHelp(); };
        if (helpAvailable)
            addAndMakeVisible (*helpButton);
        else
            addChildComponent (*helpButton);

        controlsButton = std::make_unique<HeaderButton> (juce::String (mb::paramCount), true);
        controlsButton->setTitle ("All 34 controls drawer");
        controlsButton->setTooltip ("Toggle full list of all 34 Mr Britie parameters");
        controlsButton->onClick = [this] { setControlsDrawerOpen (! isControlsDrawerOpen()); };
        addAndMakeVisible (*controlsButton);

        activeSwitch = std::make_unique<ActiveSwitch>();
        activeSwitch->setTooltip ("Global host Active/Bypass for this insert. Sound settings are never altered.");
        activeSwitch->onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (*activeSwitch);

        static const char* const tabNames[3] = { "Preamp", "Channel", "Dynamics" };
        for (size_t i = 0; i < tabPills.size(); ++i)
        {
            tabPills[i] = std::make_unique<Pill> (tabNames[i], Pill::Style::tab);
            tabPills[i]->setBase (juce::String ("Show ") + tabNames[i] + " stage (Alt+" + juce::String (static_cast<int> (i) + 1) + ")");
            tabPills[i]->onClick = [this, i] { selectTab (static_cast<int> (i)); };
            addChildComponent (*tabPills[i]);
        }

        pane = std::make_unique<Pane> (*this);
        viewport.setViewedComponent (pane.get(), false);
        viewport.setScrollBarThickness (10);
        viewport.setWantsKeyboardFocus (false);
        addAndMakeVisible (viewport);

        controlsDrawer = std::make_unique<ControlsDrawer> (*this);
        addChildComponent (*controlsDrawer);

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrBritieView::~MrBritieView()
    {
        stopTimer();
        studio.removeListener (this);
        viewport.setViewedComponent (nullptr, false);
    }

    model::Effect* MrBritieView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrBritieView::effectConst() const { return studio.project().findEffect (effectId); }

    int MrBritieView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    float MrBritieView::param (int index) const noexcept
    {
        return index >= 0 && static_cast<size_t> (index) < values.size() ? values[static_cast<size_t> (index)] : 0.0f;
    }

    bool MrBritieView::stageEngaged (int idx) const noexcept
    {
        if (bypassed)
            return false;
        if (idx < 10)
        {
            const bool via = param (mb::viaPreampIndex) >= 0.5f;
            if (! via)
                return false;
            if (idx == mb::preMicIndex || idx == mb::preGainIndex || idx == mb::preOsIndex)
                return param (mb::preAmpInIndex) >= 0.5f;
            if (idx == mb::preHpfIndex || idx == mb::preLpfIndex)
                return param (mb::preFiltersInIndex) >= 0.5f;
            return true;
        }
        if (idx < 21)
        {
            if (param (mb::chInIndex) < 0.5f)
                return false;
            if (idx == mb::chLowGainIndex)
                return std::round (param (mb::chLowFreqIndex)) >= 0.5f;
            if (idx == mb::chMidGainIndex)
                return std::round (param (mb::chMidFreqIndex)) >= 0.5f;
            return true;
        }
        return param (mb::dynInIndex) >= 0.5f;
    }

    juce::Colour MrBritieView::stageAccent (int sectionIndex) const noexcept
    {
        if (bypassed)
            return colour::textDim;
        if (currentLook().id == "high-contrast")
            return colour::accent;
        if (sectionIndex == 0)
            return colour::band6;
        if (sectionIndex == 1)
            return colour::band4;
        return colour::accent;
    }

    void MrBritieView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrBritieView::setParam (int index, float value, bool checkpoint)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        const float v = sanitize (index, value);
        values[static_cast<size_t> (index)] = v;
        const std::string id (std::string_view (sp->id));
        edit ([id, v] (model::Effect& e) { e.params[id] = v; }, checkpoint);
    }

    void MrBritieView::setParamWithGesture (int index, float value)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        beginGesture (index, true);
        setParam (index, value, false);
        beginGesture (index, false);
    }

    void MrBritieView::toggleParam (int index)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        const float next = param (index) >= 0.5f ? 0.0f : 1.0f;
        setParamWithGesture (index, next);
    }

    void MrBritieView::beginGesture (int index, bool begin)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        if (begin)
            studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp->id, begin);
    }

    bool MrBritieView::commitParamText (int paramIndex, const juce::String& text)
    {
        const auto* sp = specAt (paramIndex);
        if (sp == nullptr)
            return false;

        const auto trimmed = text.trim();
        if (trimmed.isEmpty())
            return false;

        if (sp->toggle)
        {
            const auto low = trimmed.toLowerCase();
            if (low == "1" || low == "on" || low == "true" || low == "in" || low == "via" || low == "mic" || low == "4x")
            {
                setParamWithGesture (paramIndex, 1.0f);
                return true;
            }
            if (low == "0" || low == "off" || low == "false" || low == "byp" || low == "bypass" || low == "direct" || low == "line" || low == "1x")
            {
                setParamWithGesture (paramIndex, 0.0f);
                return true;
            }
            return false;
        }

        const int choices = dsp::choiceCount (*sp);
        if (choices > 0)
        {
            const auto low = trimmed.toLowerCase().replace (utf8Minus(), "-");
            for (int k = 0; k < choices; ++k)
            {
                const auto cname = juce::String::fromUTF8 (dsp::choiceName (*sp, static_cast<float> (k)).c_str()).toLowerCase();
                if (cname == low)
                {
                    setParamWithGesture (paramIndex, static_cast<float> (k));
                    return true;
                }
            }
            double num = 0.0;
            if (parseNumericValue (trimmed, num))
            {
                const int idx = juce::jlimit (0, choices - 1, static_cast<int> (std::lround (num)));
                setParamWithGesture (paramIndex, static_cast<float> (idx));
                return true;
            }
            return false;
        }

        double parsed = 0.0;
        if (! parseNumericValue (trimmed, parsed))
            return false;
        if (paramIndex == mb::dynMixIndex)
        {
            // Accept both 0..100 (%) and 0..1 when <= 1.0 and no '%' suffix
            const bool hadPct = trimmed.containsChar ('%');
            if (hadPct || parsed > 1.0)
                parsed /= 100.0;
        }
        setParamWithGesture (paramIndex, static_cast<float> (parsed));
        return true;
    }

    juce::String MrBritieView::extKeyStatusText() const
    {
        if (bypassed || param (mb::dynInIndex) < 0.5f)
            return "Bypassed";

        const bool req = lastLive ? lastTel.extRequested : (param (mb::dynExtIndex) >= 0.5f);
        if (! req)
            return "Internal";

        const bool conn = lastLive ? lastTel.extConnected : (sidechainSource > 0);
        if (! conn)
            return "Int. fallback";
        if (sidechainSource > 0)
            return "Ch " + juce::String (sidechainSource) + " key";
        return "Ext connected";
    }

    void MrBritieView::clearOverload()
    {
        if (const auto* fx = studio.player().builtInEffect (effectId))
            mb::clearOverload (const_cast<dsp::Effect&> (*fx));
        if (telemetryOverride)
            overrideTel.overload = false;
        lastTel.overload = false;
        if (pane != nullptr)
        {
            pane->tel.overload = false;
            pane->clipPill.setOn (false);
        }
    }

    void MrBritieView::setControlsDrawerOpen (bool open)
    {
        if (controlsDrawer == nullptr)
            return;
        if (open)
            controlsDrawer->syncAll();
        controlsDrawer->setVisible (open);
        if (controlsButton != nullptr)
            controlsButton->setHighlightedState (open);
        if (open)
        {
            resized();
            controlsDrawer->toFront (true);
            controlsDrawer->grabKeyboardFocus();
        }
        repaint();
    }

    bool MrBritieView::isControlsDrawerOpen() const noexcept
    {
        return controlsDrawer != nullptr && controlsDrawer->isVisible();
    }

    void MrBritieView::injectTelemetryForTest (const mb::Telemetry& telemetry, bool live)
    {
        telemetryOverride = true;
        overrideTel = telemetry;
        overrideLive = live;
        syncTelemetryDisplay (telemetry, live, true);
    }

    void MrBritieView::clearTelemetryOverrideForTest()
    {
        telemetryOverride = false;
        overrideTel = {};
        overrideLive = false;
    }

    void MrBritieView::projectChanged() { refresh(); }

    void MrBritieView::libraryChanged()
    {
        presetsLoaded = false;
        if (const auto* e = effect())
        {
            reloadPresets();
            updatePresetLabel (captureParams (*e));
        }
    }

    // -----------------------------------------------------------------------------------------
    void MrBritieView::reloadPresets()
    {
        presetEntries.clear();
        const auto& specs = mb::specs();
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrBritie))
        {
            PresetEntry entry;
            entry.name = juce::String::fromUTF8 (p.name.c_str());
            entry.readOnly = true;
            const auto vals = dsp::valuesFor (dsp::EffectType::mrBritie, p);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = sanitize (static_cast<int> (i), vals[i]);
            presetEntries.push_back (std::move (entry));
        }

        for (const auto& u : effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrBritie))
        {
            if (u.type != dsp::EffectType::mrBritie)
                continue;
            PresetEntry entry;
            entry.name = u.name;
            entry.readOnly = false;
            const auto vals = effectPresets::valuesFor (u);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = sanitize (static_cast<int> (i), vals[i]);
            presetEntries.push_back (std::move (entry));
        }
        presetsLoaded = true;
    }

    void MrBritieView::applyPresetByIndex (int idx)
    {
        if (idx < 0 || static_cast<size_t> (idx) >= presetEntries.size() || effect() == nullptr)
            return;
        const auto chosen = presetEntries[static_cast<size_t> (idx)];
        activePresetIndex = idx;
        lastLoadedPresetName = chosen.name;
        // A preset only ever changes sound parameters: never host bypass, sidechain route or zoom.
        edit ([params = chosen.params] (model::Effect& fx)
        {
            for (const auto& sp : mb::specs())
            {
                const auto it = params.find (sp.id);
                if (it != params.end())
                    fx.params[sp.id] = it->second;
            }
        }, true);
        studio.setMessage ("Mr Britie preset: " + chosen.name);
    }

    void MrBritieView::stepPreset (int delta)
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

    void MrBritieView::promptSaveUserPreset()
    {
        if (effect() == nullptr)
            return;
        auto* w = new juce::AlertWindow ("Save Mr Britie Preset", "Saves the current Mr Britie sound settings to your preset library.",
                                         juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", lastLoadedPresetName.isNotEmpty() ? (lastLoadedPresetName + " Custom") : juce::String ("My Britie"));
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        centreWindowOnActiveMonitor (*w, this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrBritieView> (this), w] (int result)
        {
            if (safe != nullptr && result == 1)
                safe->saveUserPreset (w->getTextEditorContents ("name"));
        }), true);
    }

    void MrBritieView::saveUserPreset (const juce::String& rawName)
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const juce::String name = rawName.trim();
        if (name.isEmpty() || name.length() > 64 || name.containsAnyOf ("/\\:*?\"<>|") || name.contains (".."))
        {
            studio.setMessage ("Mr Britie: use a preset name of 1 to 64 characters without / \\ : * ? \" < > | or ..");
            return;
        }

        const auto live = captureParams (*e);
        effectPresets::UserPreset p;
        p.type = dsp::EffectType::mrBritie;
        p.name = name;
        for (const auto& sp : mb::specs())
        {
            const auto it = live.find (sp.id);
            p.params[sp.id] = it != live.end() ? it->second : sp.defaultValue;
        }
        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrBritie);
        const auto saved = effectPresets::save (folder, p);
        if (saved.failed())
        {
            studio.setMessage (saved.getErrorMessage());
            return;
        }
        lastLoadedPresetName = name;
        reloadPresets();
        studio.saveBrowserLibrary();
        refresh();
        studio.setMessage ("Mr Britie: saved user preset " + name + ".");
    }

    void MrBritieView::updatePresetLabel (const std::map<std::string, float>& live)
    {
        int matched = -1;
        for (size_t i = 0; i < presetEntries.size(); ++i)
            if (paramsEqual (live, presetEntries[i].params))
            {
                matched = static_cast<int> (i);
                break;
            }

        if (matched >= 0)
        {
            activePresetIndex = matched;
            lastLoadedPresetName = presetEntries[static_cast<size_t> (matched)].name;
            presetDisplayName = lastLoadedPresetName;
            presetModified = false;
            presetBar->mainBtn.setTooltip ("Preset: " + presetDisplayName
                                           + (presetEntries[static_cast<size_t> (matched)].readOnly ? " (factory)" : " (yours)")
                                           + ". Click to browse, search, Init or delete user presets.");
        }
        else
        {
            activePresetIndex = -1;
            const bool isDefault = paramsEqual (live, defaultParamMap());
            presetDisplayName = (isDefault && lastLoadedPresetName.isEmpty())
                              ? juce::String ("Init / Clean")
                              : (lastLoadedPresetName.isNotEmpty() ? (lastLoadedPresetName + " *") : juce::String ("Custom"));
            presetModified = ! isDefault;
            presetBar->mainBtn.setTooltip ("Settings differ from saved preset (" + presetDisplayName + "). Click to browse presets.");
        }
        presetBar->mainBtn.setDisplayLabel (presetDisplayName);
    }

    bool MrBritieView::selectSidechainChannel (int mixerChannel)
    {
        const int selfCh = channel();
        const auto& mixer = studio.project().mixer;
        bool ok = (mixerChannel <= 0);
        if (mixerChannel > 0)
        {
            if (mixerChannel >= static_cast<int> (mixer.size()) || mixerChannel == selfCh || selfCh <= 0)
                ok = false;
            else
            {
                auto test = studio.project();
                if (auto* t = test.findEffect (effectId))
                    t->sidechain = -1;
                ok = test.canRoute (mixerChannel, selfCh);
            }
        }
        if (! ok)
        {
            studio.setMessage ("Mr Britie: that channel would create a feedback loop and cannot be the key source.");
            sidechainSignature.clear();
            refresh();
            return false;
        }
        edit ([mixerChannel] (model::Effect& e) { e.sidechain = mixerChannel > 0 ? mixerChannel : -1; }, true);
        return true;
    }

    void MrBritieView::rebuildSidechainItems()
    {
        const int selfCh = channel();
        const auto& mixer = studio.project().mixer;
        const auto* e = effect();
        const int sc = (e != nullptr) ? e->sidechain : -1;
        juce::String sig = juce::String (selfCh) + "|" + juce::String (sc) + "|" + juce::String (static_cast<int> (mixer.size()));
        for (const auto& c : mixer)
            sig += "|" + juce::String::fromUTF8 (c.name.c_str()) + ":" + juce::String (c.output) + ":" + juce::String (static_cast<int> (c.sends.size()));

        if (sig != sidechainSignature)
        {
            sidechainSignature = sig;
            if (sc > 0 && sc < static_cast<int> (mixer.size()))
            {
                const auto chName = juce::String::fromUTF8 (mixer[static_cast<size_t> (sc)].name.c_str());
                sidechainDisplayText = "Ch " + juce::String (sc) + (chName.isNotEmpty() ? (" " + chName) : juce::String());
            }
            else
                sidechainDisplayText = "Internal";
        }

        const bool warnFallback = (extKeyStatusText() == "Int. fallback");
        if (keyButton != nullptr)
        {
            keyButton->setSourceText (sidechainDisplayText, warnFallback);
            keyButton->setTooltip ("Sidechain source: " + sidechainDisplayText + " (" + extKeyStatusText() + "). Click to change.");
            keyButton->setTitle ("Sidechain source: " + sidechainDisplayText);
        }
    }

    void MrBritieView::showSidechainMenu (juce::Component& anchor)
    {
        const int selfCh = channel();
        const auto& mixer = studio.project().mixer;
        const auto* e = effect();
        const int curSc = (e != nullptr && e->sidechain > 0) ? e->sidechain : 0;

        juce::PopupMenu menu;
        menu.addItem (1, "Internal (No external key)", true, curSc <= 0);
        for (int c = 1; c < static_cast<int> (mixer.size()); ++c) // channel 0 is Master and never offered
        {
            if (c == selfCh)
                continue;
            auto test = studio.project();
            if (auto* t = test.findEffect (effectId))
                t->sidechain = -1;
            const bool valid = (selfCh > 0 && test.canRoute (c, selfCh));
            const auto name = juce::String::fromUTF8 (mixer[static_cast<size_t> (c)].name.c_str());
            menu.addItem (c + 1, "Ch " + juce::String (c) + (name.isNotEmpty() ? (" " + utf8Dot() + " " + name) : juce::String()), valid, curSc == c);
        }

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                            [safe = juce::Component::SafePointer<MrBritieView> (this)] (int result)
                            {
                                if (safe == nullptr || result <= 0)
                                    return;
                                (void) safe->selectSidechainChannel (result - 1);
                            });
    }

    // -----------------------------------------------------------------------------------------
    void MrBritieView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
        {
            juce::MessageManager::callAsync ([id = effectId] { EffectEditor::close (id); });
            return;
        }

        const auto live = captureParams (*e);
        int i = 0;
        for (const auto& sp : mb::specs())
        {
            values[static_cast<size_t> (i)] = live.at (sp.id);
            ++i;
        }
        bypassed = e->bypassed;
        sidechainSource = e->sidechain;

        const bool via = param (mb::viaPreampIndex) >= 0.5f;
        pathPill->setOn (via);
        pathPill->setEngaged (! bypassed);
        pathPill->setAccentColour (stageAccent (0));
        activeSwitch->setActive (! bypassed);

        for (size_t t = 0; t < tabPills.size(); ++t)
            tabPills[t]->setOn (static_cast<int> (t) == activeTab);
        tabPills[0]->setButtonText (via ? "Preamp (Via)" : "Preamp (Direct)");
        tabPills[1]->setButtonText (param (mb::chInIndex) >= 0.5f ? "Channel (In)" : "Channel (Byp)");
        tabPills[2]->setButtonText (param (mb::dynInIndex) >= 0.5f ? "Dynamics (In)" : "Dynamics (Byp)");

        if (! presetsLoaded)
            reloadPresets();
        updatePresetLabel (live);
        rebuildSidechainItems();
        pane->sync();
        if (controlsDrawer != nullptr && controlsDrawer->isVisible())
            controlsDrawer->syncAll();
        repaint();
    }

    void MrBritieView::syncTelemetryDisplay (const mb::Telemetry& rawTel, bool live, bool instant)
    {
        mb::Telemetry tel = rawTel;
        tel.compGrDb = finiteOr (tel.compGrDb, -40.0f, 0.0f, 0.0f);
        tel.limGrDb = finiteOr (tel.limGrDb, -40.0f, 0.0f, 0.0f);
        tel.inputPeakDb = finiteOr (tel.inputPeakDb, -96.0f, 24.0f, -96.0f);
        tel.outputPeakDb = finiteOr (tel.outputPeakDb, -96.0f, 24.0f, -96.0f);

        const bool stateChanged = tel.preOsActive != lastTel.preOsActive
                               || tel.chOsActive != lastTel.chOsActive
                               || tel.dynOsActive != lastTel.dynOsActive
                               || tel.overload != lastTel.overload
                               || tel.extRequested != lastTel.extRequested
                               || tel.extConnected != lastTel.extConnected
                               || live != lastLive;
        lastTel = tel;
        lastLive = live;
        pane->setLive (tel, live);

        const bool reduced = instant || setup::reducedMotionEnabled();
        const float targetComp = live ? -tel.compGrDb : 0.0f;
        const float targetLim  = live ? -tel.limGrDb  : 0.0f;

        if (reduced)
        {
            compShown = targetComp;
            limShown = targetLim;
            inShown = live ? tel.inputPeakDb : -96.0f;
            outShown = live ? tel.outputPeakDb : -96.0f;
        }
        else
        {
            auto ease = [] (float& shown, float target)
            {
                const float coeff = target > shown ? 0.65f : 0.18f;
                shown += (target - shown) * coeff;
                if (shown < 0.02f && target < 0.02f)
                    shown = 0.0f;
            };
            ease (compShown, targetComp);
            ease (limShown, targetLim);
            inShown = live ? std::max (tel.inputPeakDb, inShown - 1.5f) : -96.0f;
            outShown = live ? std::max (tel.outputPeakDb, outShown - 1.5f) : -96.0f;
        }

        if (stateChanged)
        {
            rebuildSidechainItems();
            pane->sync();
        }
        pane->updateMeters (compShown, limShown, inShown, outShown);
    }

    void MrBritieView::timerCallback()
    {
        bool changed = false;
        if (const int ch = channel(); ch >= 0)
        {
            int i = 0;
            for (const auto& sp : mb::specs())
            {
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, sp.id))
                {
                    const float sv = sanitize (i, *v);
                    if (std::fabs (sv - values[static_cast<size_t> (i)]) > 1.0e-4f)
                    {
                        values[static_cast<size_t> (i)] = sv;
                        changed = true;
                    }
                }
                ++i;
            }
        }

        if (changed)
        {
            pane->sync();
            if (controlsDrawer != nullptr && controlsDrawer->isVisible())
                controlsDrawer->syncAll();
        }

        if (telemetryOverride)
        {
            syncTelemetryDisplay (overrideTel, overrideLive && ! bypassed, true);
            return;
        }

        mb::Telemetry tel;
        bool live = false;
        if (! bypassed)
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                tel = mb::readTelemetry (*fx);
                live = true;
            }
        syncTelemetryDisplay (tel, live, false);
    }

    // -----------------------------------------------------------------------------------------
    void MrBritieView::selectTab (int index)
    {
        activeTab = juce::jlimit (0, 2, index);
        for (size_t t = 0; t < tabPills.size(); ++t)
            tabPills[t]->setOn (static_cast<int> (t) == activeTab);
        resized();
        viewport.setViewPosition (0, 0);
    }

    bool MrBritieView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey && isControlsDrawerOpen())
        {
            setControlsDrawerOpen (false);
            return true;
        }
        if (isCompact() && k.getModifiers().isAltDown())
        {
            for (int t = 0; t < 3; ++t)
                if (k.getKeyCode() == '1' + t)
                {
                    selectTab (t);
                    return true;
                }
        }
        return false;
    }

    void MrBritieView::lookAndFeelChanged()
    {
        if (pane != nullptr)
        {
            pane->invalidateMeters();
            pane->sync();
        }
        repaint();
    }

    void MrBritieView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (*this);
    }

    void MrBritieView::showScaleMenu (juce::Component& anchor)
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
        menu.addItem (1002, "Reset Default to 100%");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                            [safe = juce::Component::SafePointer<MrBritieView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                {
                                    MrBritieView::saveDefaultScale (safe->currentScale());
                                    safe->studio.setMessage ("Mr Britie: saved " + juce::String (juce::roundToInt (safe->currentScale() * 100.0f)) + "% as the default size.");
                                }
                                else if (result == 1002)
                                {
                                    MrBritieView::resetDefaultScale();
                                    safe->studio.setMessage ("Mr Britie: default size reset to 100%.");
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrBritieView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrBritieView::showHelp()
    {
        if (helpWindow() != nullptr)
        {
            helpWindow()->toFront (true);
            return;
        }
        const auto* guide = guides::find ("mr-britie");
        if (guide == nullptr)
        {
            studio.setMessage ("Mr Britie: the help guide is not available in this build.");
            return;
        }
        auto content = std::make_unique<HelpContent> (*guide);
        const auto area = activeMonitorArea (this);
        content->setSize (std::max (320, std::min (720, area.getWidth() - 80)),
                          std::max (240, std::min (640, area.getHeight() - 120)));

        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Mr Britie - walkthroughs and troubleshooting";
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        helpWindow() = launchDialogOnActiveMonitor (o, this);
    }

    std::unique_ptr<juce::Component> MrBritieView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-britie");
        if (guide == nullptr)
            return nullptr;
        auto content = std::make_unique<HelpContent> (*guide);
        content->setSize (width, height);
        return content;
    }

    // -----------------------------------------------------------------------------------------
    void MrBritieView::layoutHeader (float s, bool compact)
    {
        const float ox = (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;
        auto R = [&] (float x, float y, float w, float h) -> juce::Rectangle<int>
        {
            return { juce::roundToInt (ox + x * s), juce::roundToInt (y * s),
                     std::max (1, juce::roundToInt (w * s)), std::max (1, juce::roundToInt (h * s)) };
        };

        for (auto& t : tabPills)
            t->setVisible (compact);

        if (! compact)
        {
            pathPill->setVisible (true);
            savePresetButton->setVisible (true);
            helpButton->setVisible (helpAvailable);
            controlsButton->setVisible (true);

            pathPill->ui = s;
            savePresetButton->ui = s;
            keyButton->ui = s;
            sizeButton->ui = s;
            helpButton->ui = s;
            controlsButton->ui = s;
            activeSwitch->ui = s;

            // Exact Frame 01 coordinates (if Help is unavailable, spend its 55 px on the preset bar)
            const float extraPresetW = helpAvailable ? 0.0f : 55.0f;
            pathPill->setBounds (R (121.0f, 7.0f, 86.0f, 28.0f));
            presetBar->setBounds (R (215.0f, 7.0f, 236.0f + extraPresetW, 28.0f));
            presetBar->setScaleAndLayout (s);
            savePresetButton->setBounds (R (458.0f + extraPresetW, 7.0f, 48.0f, 28.0f));
            keyButton->setBounds (R (513.0f + extraPresetW, 7.0f, 131.0f, 28.0f));
            sizeButton->setBounds (R (651.0f + extraPresetW, 7.0f, 57.0f, 28.0f));
            if (helpAvailable)
                helpButton->setBounds (R (715.0f, 7.0f, 48.0f, 28.0f));
            controlsButton->setBounds (R (770.0f, 7.0f, 51.0f, 28.0f));
            activeSwitch->setBounds (R (828.0f, 7.0f, 94.0f, 28.0f));
            return;
        }

        // Compact header (50%..74%): clean single-row bar with absolute readable sizes
        pathPill->setVisible (false);
        helpButton->setVisible (helpAvailable);
        controlsButton->setVisible (true);

        const float cs = 0.88f;
        savePresetButton->ui = cs;
        keyButton->ui = cs;
        sizeButton->ui = cs;
        helpButton->ui = cs;
        controlsButton->ui = cs;
        activeSwitch->ui = cs;

        const int W = getWidth();
        const int h = 24;
        const int y = 5;
        int x = 6;
        auto place = [&] (juce::Component& c, int w)
        {
            c.setBounds (x, y, w, h);
            x += w + 3;
        };
        x += 62; // compact "Mr Britie" title

        const int saveW = 34;
        const int scW   = (W >= 580) ? 94 : 66;
        const int szW   = 40;
        const int hlpW  = helpAvailable ? 24 : 0;
        const int ctlW  = 38;
        const int actW  = (W >= 560) ? 74 : 44;
        const int gaps  = 3 * (helpAvailable ? 6 : 5) + 6;
        const int fixedRight = saveW + scW + szW + hlpW + ctlW + actW + gaps;
        const int presetW = std::max (90, W - x - fixedRight);

        presetBar->setBounds (x, y, presetW, h);
        presetBar->setScaleAndLayout (cs);
        x += presetW + 3;
        place (*savePresetButton, saveW);
        place (*keyButton, scW);
        place (*sizeButton, szW);
        if (helpAvailable)
            place (*helpButton, hlpW);
        place (*controlsButton, ctlW);
        activeSwitch->setBounds (x, y, std::max (36, W - x - 6), h);
    }

    void MrBritieView::resized()
    {
        const float s = currentScale();
        const bool compact = s < compactBelow;
        sizeButton->setButtonText (juce::String (juce::roundToInt (s * 100.0f)) + "%");
        helpButton->setButtonText (compact ? "?" : "Help");
        layoutHeader (s, compact);

        int top = 0;
        if (! compact)
            top = juce::roundToInt (kHeaderH * s);
        else
        {
            const int tw = (getWidth() - 12) / 3;
            for (size_t t = 0; t < tabPills.size(); ++t)
            {
                tabPills[t]->ui = 0.92f;
                tabPills[t]->setBounds (6 + static_cast<int> (t) * tw, 35, std::max (40, tw - 4), 24);
            }
            top = 63;
        }

        viewport.setScrollBarsShown (compact, compact);
        viewport.setBounds (0, top, getWidth(), std::max (1, getHeight() - top));
        if (! compact)
            pane->setBounds (0, 0, viewport.getWidth(), viewport.getHeight());
        else
        {
            const int w = std::max (viewport.getMaximumVisibleWidth(), juce::roundToInt (kColW[activeTab] * kCompactScale) + 16);
            const int h = juce::roundToInt (kCardH * kCompactScale) + 12;
            pane->setSize (w, h);
        }
        pane->layoutAll (compact, s, activeTab);

        if (controlsDrawer != nullptr && controlsDrawer->isVisible())
        {
            const int margin = std::max (8, juce::roundToInt (12.0f * s));
            controlsDrawer->setBounds (margin, top + 6, std::max (200, getWidth() - margin * 2),
                                       std::max (140, getHeight() - top - 14));
        }

        if (resizeHandle != nullptr)
        {
            const int grip = std::max (20, juce::roundToInt (16.0f * s));
            resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
            resizeHandle->toFront (false);
        }
    }

    void MrBritieView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        const float s = currentScale();
        const bool compact = s < compactBelow;
        const float hh = compact ? 34.0f : kHeaderH * s;
        const float ox = compact ? 0.0f : (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;

        // Top bar fill + bottom hairline
        g.setColour (colour::raised);
        g.fillRect (0.0f, 0.0f, static_cast<float> (getWidth()), hh);
        g.setColour (hairlineCol());
        g.drawLine (0.0f, hh - 0.5f, static_cast<float> (getWidth()), hh - 0.5f, 1.0f);

        if (compact)
        {
            g.setColour (colour::text);
            g.setFont (font (12.5f, Weight::semibold));
            g.drawText ("Mr Britie", juce::Rectangle<int> (8, 5, 58, 24), juce::Justification::centredLeft, true);
            return;
        }

        // Frame 01 waveform icon (x=14, y=10, 22x22) + Mr Britie title (x=44, 15 px bold)
        const juce::Rectangle<float> iconBox (ox + 14.0f * s, 10.0f * s, 22.0f * s, 22.0f * s);
        tabler::draw (g, tabler::Icon::waveform, iconBox, bypassed ? colour::textDim : colour::accent, std::max (1.4f, 1.85f * s));

        g.setColour (colour::text);
        g.setFont (font (fs (15.0f, s), Weight::semibold));
        g.drawText ("Mr Britie", juce::Rectangle<float> (ox + 44.0f * s, 4.0f * s, 76.0f * s, 34.0f * s).toNearestInt(),
                    juce::Justification::centredLeft, true);
    }

    void MrBritieView::paintOverChildren (juce::Graphics& g)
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
