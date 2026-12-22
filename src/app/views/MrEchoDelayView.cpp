#include "MrEchoDelayView.h"

#include "../SetupSettings.h"
#include "../Theme.h"
#include "../ui/LookAndFeel.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/Effects.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr const char* kScalePrefKey = "mrEchoDelay.defaultScale";
        constexpr double kMaxFanAngleDeg = 79.07;
        constexpr double kMaxFanAngleRad = 1.38; // 79.068 deg

        struct BeatShortcut
        {
            double beats;
            const char* label;
        };

        constexpr std::array<BeatShortcut, 9> kBeatShortcuts {{
            { 0.0625, "1/64" },
            { 0.125,  "1/32" },
            { 0.25,   "1/16" },
            { 0.375,  "1/16 dot" },
            { 0.5,    "1/8" },
            { 0.75,   "1/8 dot" },
            { 1.0,    "1/4" },
            { 1.5,    "1/4 dot" },
            { 2.0,    "1/2" }
        }};

        juce::String middleDot() { return juce::String::fromUTF8 ("\xC2\xB7"); }
        juce::String minusSign() { return juce::String::fromUTF8 ("\xE2\x88\x92"); }

        juce::String formatCleanNumber (double v, int maxDecimals = 2)
        {
            const double scale = std::pow (10.0, maxDecimals);
            const double rounded = std::round (v * scale) / scale;
            if (std::abs (rounded - std::round (rounded)) < 1.0e-6)
                return juce::String (static_cast<long long> (std::llround (rounded)));
            juce::String s (rounded, maxDecimals);
            while (s.containsChar ('.') && s.endsWithChar ('0'))
                s = s.dropLastCharacters (1);
            if (s.endsWithChar ('.'))
                s = s.dropLastCharacters (1);
            return s;
        }

        double parseNumericPrefix (const juce::String& raw, bool& ok)
        {
            auto s = raw.trim();
            // Normalize Unicode minus to ASCII hyphen for parsing
            s = s.replace (minusSign(), "-");
            // Check beat shortcut names first (e.g. "1/8 dot", "1/16")
            for (const auto& sc : kBeatShortcuts)
            {
                if (s.equalsIgnoreCase (sc.label))
                {
                    ok = true;
                    return sc.beats;
                }
            }
            // Strip common unit suffixes
            auto lower = s.toLowerCase();
            bool isKilo = false;
            bool isSeconds = false;
            if (lower.endsWith ("khz")) { isKilo = true; s = s.dropLastCharacters (3).trim(); }
            else if (lower.endsWith ("hz")) { s = s.dropLastCharacters (2).trim(); }
            else if (lower.endsWith ("beats")) { s = s.dropLastCharacters (5).trim(); }
            else if (lower.endsWith ("beat")) { s = s.dropLastCharacters (4).trim(); }
            else if (lower.endsWith ("ms")) { s = s.dropLastCharacters (2).trim(); }
            else if (lower.endsWith ("db")) { s = s.dropLastCharacters (2).trim(); }
            else if (lower.endsWith ("ct")) { s = s.dropLastCharacters (2).trim(); }
            else if (lower.endsWith ("%")) { s = s.dropLastCharacters (1).trim(); }
            else if (lower.endsWith ("s")) { isSeconds = true; s = s.dropLastCharacters (1).trim(); }

            if (s.isEmpty())
            {
                ok = false;
                return 0.0;
            }
            // Validate numeric characters only
            bool hasDigit = false;
            for (int i = 0; i < s.length(); ++i)
            {
                const auto ch = s[i];
                if (ch >= '0' && ch <= '9') { hasDigit = true; continue; }
                if ((ch == '+' || ch == '-') && i == 0) continue;
                if (ch == '.') continue;
                ok = false;
                return 0.0;
            }
            if (! hasDigit)
            {
                ok = false;
                return 0.0;
            }
            double val = s.getDoubleValue();
            if (! std::isfinite (val))
            {
                ok = false;
                return 0.0;
            }
            if (isKilo || isSeconds)
                val *= 1000.0;
            ok = true;
            return val;
        }

        juce::Rectangle<int> rectOnGrid (juce::Rectangle<int> bounds, float x, float y, float w, float h) noexcept
        {
            const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (PluginChrome::standardWidth);
            const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (PluginChrome::standardHeight);
            return { bounds.getX() + juce::roundToInt (x * sx),
                     bounds.getY() + juce::roundToInt (y * sy),
                     std::max (8, juce::roundToInt (w * sx)),
                     std::max (8, juce::roundToInt (h * sy)) };
        }

        juce::Rectangle<float> rectFOnGrid (juce::Rectangle<int> bounds, float x, float y, float w, float h) noexcept
        {
            const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (PluginChrome::standardWidth);
            const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (PluginChrome::standardHeight);
            return { static_cast<float> (bounds.getX()) + x * sx,
                     static_cast<float> (bounds.getY()) + y * sy,
                     w * sx,
                     h * sy };
        }
    }

    // ------------------------------------------------------------------------- Custom v5.1 rotary dial LookAndFeel
    struct MrEchoDelayView::KnobLookAndFeel final : public juce::LookAndFeel_V4
    {
        explicit KnobLookAndFeel (const MrEchoDelayView& o) : owner (o) {}

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h,
                               float sliderPos, float startAngle, float endAngle,
                               juce::Slider& slider) override
        {
            const auto area = juce::Rectangle<float> (static_cast<float> (x), static_cast<float> (y),
                                                      static_cast<float> (w), static_cast<float> (h));
            const float cx = area.getCentreX();
            const float cy = area.getCentreY();
            const float radius = std::min (area.getWidth(), area.getHeight()) * 0.5f;
            const float s = radius / 38.0f;
            const float faceR = 26.0f * s;
            const float arcR  = 30.0f * s;
            const float tickIn = 34.0f * s;
            const float tickOutMinor = 36.0f * s;
            const float tickOutMajor = 38.0f * s;

            const auto accentCol = owner.bypassed ? colour::textDim : colour::accent;
            const auto trackBg   = colour::panel.interpolatedWith (colour::text, 0.24f);
            const auto tickStroke = colour::panel.interpolatedWith (colour::text, 0.26f);
            const auto dialBase  = colour::control.interpolatedWith (colour::text, 0.035f);
            const auto shadeCol  = colour::canvas.darker (0.65f);
            const bool focused   = slider.hasKeyboardFocus (false);

            // 25 radial ticks (-139..+139 deg)
            for (int k = 0; k <= 24; ++k)
            {
                const bool major = (k % 4 == 0);
                const float frac = static_cast<float> (k) / 24.0f;
                const float ang = startAngle + frac * (endAngle - startAngle);
                const float sn = std::sin (ang), cs = std::cos (ang);
                const float rOut = major ? tickOutMajor : tickOutMinor;
                g.setColour (major ? colour::textDim : tickStroke);
                g.drawLine (cx + tickIn * sn, cy - tickIn * cs,
                            cx + rOut * sn,   cy - rOut * cs,
                            std::max (0.8f, (major ? 1.45f : 1.0f) * s));
            }

            // Track arc
            juce::Path bgArc;
            bgArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, startAngle, endAngle, true);
            g.setColour (trackBg);
            g.strokePath (bgArc, juce::PathStrokeType (std::max (2.2f, 3.8f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // Active value arc
            const float valAngle = startAngle + std::clamp (sliderPos, 0.0f, 1.0f) * (endAngle - startAngle);
            if (std::abs (valAngle - startAngle) > 0.005f)
            {
                juce::Path valArc;
                valArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, startAngle, valAngle, true);
                g.setColour (accentCol);
                g.strokePath (valArc, juce::PathStrokeType (std::max (2.2f, 3.8f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Soft drop shadow
            juce::ColourGradient shGrad (shadeCol.withAlpha (0.85f), cx, cy + 3.0f * s,
                                         shadeCol.withAlpha (0.0f), cx + 30.0f * s, cy + 3.0f * s, true);
            g.setGradientFill (shGrad);
            g.fillEllipse (cx - 30.0f * s, cy - 27.0f * s, 60.0f * s, 60.0f * s);

            // Outer rim + bevel + radial face
            g.setColour (shadeCol);
            g.fillEllipse (cx - faceR, cy - faceR, faceR * 2.0f, faceR * 2.0f);

            const float bevelR = std::max (2.0f, faceR - 1.0f * s);
            juce::ColourGradient bevGrad (dialBase.brighter (0.40f), cx, cy - bevelR,
                                          dialBase.interpolatedWith (colour::text, 0.18f), cx, cy + bevelR, false);
            bevGrad.addColour (0.35, dialBase);
            bevGrad.addColour (0.68, dialBase.interpolatedWith (shadeCol, 0.65f));
            g.setGradientFill (bevGrad);
            g.fillEllipse (cx - bevelR, cy - bevelR, bevelR * 2.0f, bevelR * 2.0f);

            const float capR = std::max (2.0f, faceR - 4.0f * s);
            juce::ColourGradient faceGrad (dialBase.brighter (0.16f), cx - capR * 0.06f, cy - capR * 0.44f,
                                           dialBase.interpolatedWith (shadeCol, 0.45f), cx + capR * 1.1f, cy + capR * 1.1f, true);
            g.setGradientFill (faceGrad);
            g.fillEllipse (cx - capR, cy - capR, capR * 2.0f, capR * 2.0f);

            g.setColour (dialBase.interpolatedWith (colour::text, 0.12f));
            g.drawEllipse (cx - (capR - 1.0f * s), cy - (capR - 1.0f * s), (capR - 1.0f * s) * 2.0f, (capR - 1.0f * s) * 2.0f, 0.8f);

            // Pointer line + glowing tip dot on arc
            const float sn = std::sin (valAngle), cs = std::cos (valAngle);
            g.setColour (colour::text);
            g.drawLine (cx + 8.0f * s * sn, cy - 8.0f * s * cs,
                        cx + 20.0f * s * sn, cy - 20.0f * s * cs,
                        std::max (1.6f, 2.7f * s));
            const float dotR = std::max (1.6f, 2.4f * s);
            g.setColour (accentCol);
            g.fillEllipse (cx + arcR * sn - dotR, cy - arcR * cs - dotR, dotR * 2.0f, dotR * 2.0f);

            if (focused)
            {
                g.setColour (colour::accent);
                g.drawEllipse (cx - arcR - 3.0f, cy - arcR - 3.0f, (arcR + 3.0f) * 2.0f, (arcR + 3.0f) * 2.0f, 1.5f);
            }
        }

        const MrEchoDelayView& owner;
    };

    // ------------------------------------------------------------------------- Sync framed toggle pill
    struct MrEchoDelayView::SyncToggleButton final : public juce::Button
    {
        explicit SyncToggleButton (MrEchoDelayView& o) : juce::Button ("Tempo sync"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Tempo sync");
            setTooltip ("Sync delay times to host tempo (Space or Enter toggles)");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = std::clamp (6.0f * s, 3.0f, 8.0f);
            const bool on = getToggleState();
            g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : colour::raised);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const float padX = std::max (6.0f, 10.0f * s);
            const float trackW = std::clamp (34.0f * s, 22.0f, 44.0f);
            const float trackH = std::clamp (17.0f * s, 11.0f, 22.0f);
            const auto track = juce::Rectangle<float> (r.getRight() - padX - trackW,
                                                       r.getCentreY() - trackH * 0.5f,
                                                       trackW, trackH);
            const auto activeCol = owner.bypassed ? colour::textDim : colour::accent;
            g.setColour (on ? activeCol : colour::meterTrack);
            g.fillRoundedRectangle (track, trackH * 0.5f);
            g.setColour (on ? activeCol : colour::line);
            g.drawRoundedRectangle (track, trackH * 0.5f, 1.0f);

            const float thumbD = trackH - std::max (4.0f, 5.2f * s);
            const float thumbX = on ? (track.getRight() - thumbD - 2.6f * s) : (track.getX() + 2.6f * s);
            g.setColour (on ? colour::onAccent : colour::textDim);
            g.fillEllipse (thumbX, track.getCentreY() - thumbD * 0.5f, thumbD, thumbD);

            g.setColour (colour::text);
            g.setFont (font (std::clamp (12.0f * s, 8.5f, 15.0f), Weight::semibold));
            g.drawText ("Sync",
                        juce::Rectangle<float> (r.getX() + padX, r.getY(),
                                                std::max (16.0f, track.getX() - r.getX() - padX - 4.0f), r.getHeight()),
                        juce::Justification::centredLeft, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrEchoDelayView& owner;
    };

    // ------------------------------------------------------------------------- Square icon buttons (Play preview & Timing sliders)
    struct MrEchoDelayView::IconSquareButton final : public juce::Button
    {
        IconSquareButton (MrEchoDelayView& o, const juce::String& name, bool isPlay)
            : juce::Button (name), owner (o), playMode (isPlay)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (name);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = std::clamp (8.0f * s, 4.0f, 10.0f);
            const bool active = isEnabled();
            g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : colour::raised);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const auto fg = active ? colour::text : colour::textDim;
            const float iconSz = std::clamp (16.0f * s, 10.0f, 22.0f);
            const auto box = r.withSizeKeepingCentre (iconSz, iconSz);
            if (playMode)
            {
                if (getToggleState())
                {
                    // Pause bars
                    const float bw = std::max (2.0f, iconSz * 0.22f);
                    const float bh = iconSz * 0.72f;
                    const float gap = iconSz * 0.22f;
                    g.setColour (fg);
                    g.fillRoundedRectangle (box.getCentreX() - gap * 0.5f - bw, box.getCentreY() - bh * 0.5f, bw, bh, 1.0f);
                    g.fillRoundedRectangle (box.getCentreX() + gap * 0.5f, box.getCentreY() - bh * 0.5f, bw, bh, 1.0f);
                }
                else
                {
                    // Outlined play triangle (matches SVG target)
                    juce::Path tri;
                    tri.startNewSubPath (box.getX() + iconSz * 0.24f, box.getY() + iconSz * 0.14f);
                    tri.lineTo (box.getRight() - iconSz * 0.16f, box.getCentreY());
                    tri.lineTo (box.getX() + iconSz * 0.24f, box.getBottom() - iconSz * 0.14f);
                    tri.closeSubPath();
                    g.setColour (fg);
                    g.strokePath (tri, juce::PathStrokeType (std::max (1.3f, 1.7f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }
            }
            else
            {
                tabler::draw (g, tabler::Icon::sliders, box, fg, std::max (1.3f, 1.75f * s));
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrEchoDelayView& owner;
        bool playMode = false;
    };

    // ------------------------------------------------------------------------- Interactive L / R Time chip
    struct MrEchoDelayView::TimeChipButton final : public juce::Button
    {
        TimeChipButton (MrEchoDelayView& o, bool rightSide)
            : juce::Button (rightSide ? "Edit right delay" : "Edit left delay"), owner (o), isRight (rightSide)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (rightSide ? "Right delay time" : "Left delay time");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = std::clamp (6.0f * s, 3.0f, 8.0f);
            g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : colour::raised);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::panel.interpolatedWith (colour::text, 0.17f));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const auto col = isRight ? owner.rightTraceColour() : owner.leftTraceColour();
            const float dotR = std::clamp (3.5f * s, 2.2f, 5.0f);
            const float dotX = r.getX() + std::max (10.0f, 14.0f * s);
            g.setColour (col);
            g.fillEllipse (dotX - dotR, r.getCentreY() - dotR, dotR * 2.0f, dotR * 2.0f);

            const float fSize = std::clamp (12.5f * s, 9.0f, 16.0f);
            g.setFont (font (fSize, Weight::semibold));
            g.drawText (isRight ? "R" : "L",
                        juce::Rectangle<float> (r.getX() + 23.0f * s, r.getY(), 18.0f * s, r.getHeight()),
                        juce::Justification::centredLeft, false);

            const auto& snap = owner.cachedTiming;
            const bool mono = (snap.mode == dsp::echo::Mode::mono);
            juce::String midLabel;
            if (mono && isRight)
                midLabel = "Follows L";
            else if (snap.sync)
                midLabel = MrEchoDelayView::formatBeatsShortcut (owner.readEffectiveParam (isRight ? dsp::echo::beatsRightIndex : dsp::echo::beatsLeftIndex));
            else
                midLabel = "Free";

            const double effMs = isRight ? snap.rightMs : snap.leftMs;
            const juce::String msLabel = formatCleanNumber (effMs, 1) + " ms";

            const float msW = std::max (48.0f, 76.0f * s);
            const float padR = std::max (8.0f, 12.0f * s);
            const float midX = r.getX() + 44.0f * s;
            const float midW = std::max (24.0f, (r.getRight() - padR - msW) - midX);

            g.setColour (mono && isRight ? colour::textDim : colour::text);
            g.setFont (font (fSize, Weight::semibold));
            g.drawText (midLabel, juce::Rectangle<float> (midX, r.getY(), midW, r.getHeight()), juce::Justification::centredLeft, true);

            g.setColour (colour::text);
            g.setFont (monoFont (fSize));
            g.drawText (msLabel, juce::Rectangle<float> (r.getRight() - padR - msW, r.getY(), msW, r.getHeight()), juce::Justification::centredRight, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrEchoDelayView& owner;
        bool isRight = false;
    };

    // ------------------------------------------------------------------------- Inline Width / Duck status buttons
    struct MrEchoDelayView::InlineStatButton final : public juce::Button
    {
        InlineStatButton (MrEchoDelayView& o, const juce::String& name, bool isDuckBtn)
            : juce::Button (name), owner (o), isDuck (isDuckBtn)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (name);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            if (highlighted || down || hasKeyboardFocus (false))
            {
                g.setColour (down ? colour::controlDown : colour::controlHover.withAlpha (0.55f));
                g.fillRoundedRectangle (r, std::clamp (5.0f * s, 3.0f, 7.0f));
                if (hasKeyboardFocus (false))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (r, std::clamp (5.0f * s, 3.0f, 7.0f), 1.4f);
                }
            }

            const float fSize = std::clamp (12.0f * s, 8.5f, 15.0f);
            g.setFont (font (fSize, Weight::semibold));
            if (! isDuck)
            {
                const float w = owner.readEffectiveParam (dsp::echo::widthIndex);
                const juce::String txt = "Width  " + MrEchoDelayView::formatParamReadout (dsp::echo::widthIndex, w);
                g.setColour (colour::textDim);
                g.drawText (txt, r.reduced (4.0f, 0.0f), juce::Justification::centredRight, true);
            }
            else
            {
                const float d = owner.readEffectiveParam (dsp::echo::duckIndex);
                juce::String txt = "Duck  " + MrEchoDelayView::formatParamReadout (dsp::echo::duckIndex, d);
                // Keep Duck depth and measured live reduction strictly distinct: only append live GR when actively ducking!
                if (! owner.bypassed && owner.reductionDb < -0.15f)
                    txt += "  (" + juce::String (owner.reductionDb, 1) + ")";
                g.setColour (colour::text);
                g.drawText (txt, r.reduced (4.0f, 0.0f), juce::Justification::centredRight, true);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrEchoDelayView& owner;
        bool isDuck = false;
    };

    // ------------------------------------------------------------------------- Accessible L/R Fan hit region
    struct MrEchoDelayView::FanHitButton final : public juce::Button
    {
        FanHitButton (MrEchoDelayView& o, bool rightSide)
            : juce::Button (rightSide ? "Edit right delay" : "Edit left delay"), owner (o), isRight (rightSide)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (rightSide ? "Edit right delay and offset" : "Edit left delay");
            setTooltip (rightSide ? "Click or press Enter to edit right delay (and R offset when synced)"
                                  : "Click or press Enter to edit left delay");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool) override
        {
            if (hasKeyboardFocus (false) || highlighted)
            {
                const auto r = getLocalBounds().toFloat().reduced (1.5f);
                const auto col = isRight ? owner.rightTraceColour() : owner.leftTraceColour();
                g.setColour (col.withAlpha (hasKeyboardFocus (false) ? 0.85f : 0.25f));
                g.drawRoundedRectangle (r, 6.0f, hasKeyboardFocus (false) ? 1.6f : 1.0f);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrEchoDelayView& owner;
        bool isRight = false;
    };

    // ------------------------------------------------------------------------- Clickable value readout pill under rotary knobs
    struct MrEchoDelayView::ValueReadoutButton final : public juce::Button
    {
        ValueReadoutButton (MrEchoDelayView& o, int slot)
            : juce::Button ("Edit parameter"), owner (o), slotIdx (slot)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = std::clamp (6.0f * s, 3.0f, 8.0f);
            const auto fieldBg = colour::canvas.interpolatedWith (colour::meterTrack, 0.42f);
            const auto hairCol = colour::panel.interpolatedWith (colour::text, 0.17f);
            g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : fieldBg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : hairCol);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const int pIdx = owner.slotParamIndices[static_cast<size_t> (slotIdx)];
            const float val = owner.readEffectiveParam (pIdx);
            const auto text = MrEchoDelayView::formatParamReadout (pIdx, val);
            const auto txtCol = owner.bypassed ? colour::textDim
                                               : colour::accent.interpolatedWith (colour::text, 0.28f);
            g.setColour (txtCol);
            g.setFont (monoFont (std::clamp (12.5f * s, 9.0f, 16.0f)));
            g.drawText (text, r.reduced (4.0f, 0.0f), juce::Justification::centred, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrEchoDelayView& owner;
        int slotIdx = 0;
    };

    // ------------------------------------------------------------------------- Upper Echo Spread + Repeat Timeline Canvas
    struct MrEchoDelayView::EchoDeckCanvas final : public juce::Component
    {
        explicit EchoDeckCanvas (const MrEchoDelayView& o) : owner (o)
        {
            setInterceptsMouseClicks (false, false);
        }

        void paint (juce::Graphics& g) override
        {
            const auto hostBounds = owner.getLocalBounds();
            const float sx = static_cast<float> (hostBounds.getWidth()) / static_cast<float> (PluginChrome::standardWidth);
            const float sy = static_cast<float> (hostBounds.getHeight()) / static_cast<float> (PluginChrome::standardHeight);
            const float s  = std::min (sx, sy);

            auto toLocal = [this, sx, sy] (float gx, float gy) -> juce::Point<float>
            {
                return { gx * sx - static_cast<float> (getX()), gy * sy - static_cast<float> (getY()) };
            };
            auto toLocalRect = [this, sx, sy] (float gx, float gy, float gw, float gh) -> juce::Rectangle<float>
            {
                return { gx * sx - static_cast<float> (getX()),
                         gy * sy - static_cast<float> (getY()),
                         gw * sx, gh * sy };
            };

            const auto& snap = owner.cachedTiming;
            const auto fieldBg  = colour::canvas.interpolatedWith (colour::meterTrack, 0.42f);
            const auto hairCol  = colour::panel.interpolatedWith (colour::text, 0.17f);
            const auto gridCol  = fieldBg.interpolatedWith (colour::text, 0.165f);
            const auto outerCol = fieldBg.interpolatedWith (colour::text, 0.27f);
            const auto axisCol  = fieldBg.interpolatedWith (colour::text, 0.30f);
            const auto roseCol  = owner.leftTraceColour();
            const auto goldCol  = owner.rightTraceColour();
            const float cardRad = std::clamp ((currentLook().radius + 3.0f) * s, 5.0f, 14.0f);
            const float fieldRad = std::clamp (currentLook().radius * s, 4.0f, 11.0f);

            // Outer Upper Deck card (16, 77, 928, 242)
            const auto outerDeck = toLocalRect (16.0f, 77.0f, 928.0f, 242.0f);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (outerDeck, cardRad);
            g.setColour (hairCol);
            g.drawRoundedRectangle (outerDeck.reduced (0.5f), cardRad, 1.0f);

            // ============================================================ LEFT: ECHO SPREAD FIELD (24, 85, 396, 226)
            const auto spreadBox = toLocalRect (24.0f, 85.0f, 396.0f, 226.0f);
            g.setColour (fieldBg);
            g.fillRoundedRectangle (spreadBox, fieldRad);
            g.setColour (colour::line);
            g.drawRoundedRectangle (spreadBox.reduced (0.5f), fieldRad, 1.0f);

            const float capSize = std::clamp (11.5f * s, 8.5f, 14.5f);
            g.setColour (colour::text);
            g.setFont (font (capSize, Weight::semibold));
            g.drawText ("ECHO SPREAD", toLocalRect (38.0f, 94.0f, 150.0f, 18.0f), juce::Justification::centredLeft, true);

            const juce::String diffText = MrEchoDelayView::formatSpreadSummary (snap);
            g.setFont (font (std::clamp (12.5f * s, 9.0f, 15.5f), Weight::semibold));
            g.drawText (diffText, toLocalRect (186.0f, 94.0f, 217.0f, 18.0f), juce::Justification::centredRight, true);

            // Polar grid around (222, 283)
            const auto origin = toLocal (222.0f, 283.0f);
            const float maxR = 156.0f * s;
            auto polarPt = [&] (float r, float deg) -> juce::Point<float>
            {
                const float rad = deg * juce::MathConstants<float>::pi / 180.0f;
                return { origin.x + r * std::sin (rad), origin.y - r * std::cos (rad) };
            };

            const std::array<float, 4> ringRadii { 39.0f, 78.0f, 117.0f, 156.0f };
            for (size_t i = 0; i < ringRadii.size(); ++i)
            {
                const float r = ringRadii[i] * s;
                juce::Path arc;
                arc.addCentredArc (origin.x, origin.y, r, r, 0.0f,
                                   -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
                g.setColour (i == 3 ? outerCol : gridCol);
                g.strokePath (arc, juce::PathStrokeType (1.0f));
            }

            // Degree ticks (-90..+90 every 3 deg) + major radial guides (-90, -45, 0, +45, +90)
            for (int deg = -90; deg <= 90; deg += 3)
            {
                const bool main = (deg % 45 == 0);
                const float rOut = (main ? 163.0f : (deg % 15 == 0 ? 161.0f : 158.0f)) * s;
                g.setColour (main ? colour::textDim : gridCol);
                g.drawLine ({ polarPt (maxR, static_cast<float> (deg)), polarPt (rOut, static_cast<float> (deg)) }, 1.0f);
                if (main)
                {
                    g.setColour (gridCol);
                    g.drawLine ({ origin, polarPt (maxR, static_cast<float> (deg)) }, 1.0f);
                }
            }
            g.setColour (gridCol);
            g.drawLine ({ toLocal (61.0f, 283.0f), toLocal (383.0f, 283.0f) }, 1.0f);

            // L & R labels
            g.setFont (font (std::clamp (12.0f * s, 9.0f, 15.0f), Weight::semibold));
            g.setColour (roseCol);
            g.drawText ("L", toLocalRect (91.0f, 154.0f, 24.0f, 18.0f), juce::Justification::centred);
            g.setColour (goldCol);
            g.drawText ("R", toLocalRect (329.0f, 154.0f, 24.0f, 18.0f), juce::Justification::centred);

            if (! owner.bypassed)
            {
                const double scaleMs = std::max (1.0, snap.scaleMs);
                const double fbEff = (snap.mode == dsp::echo::Mode::doubler) ? 0.0 : static_cast<double> (snap.feedback);

                auto buildFanPath = [&] (double layerScale) -> juce::Path
                {
                    juce::Path p;
                    p.startNewSubPath (origin);
                    for (int i = -96; i <= 96; ++i)
                    {
                        const double v = static_cast<double> (i) / 96.0;
                        const double xAbs = std::abs (v);
                        const double sideMs = (i < 0) ? snap.leftMs : snap.rightMs;
                        const double sinTerm = std::sin (8.5 * std::numbers::pi * xAbs);
                        const double h = 0.945 - 0.34 * xAbs - 0.095 * (sinTerm * sinTerm) * (0.75 + fbEff * 0.55) + 0.09 * fbEff * xAbs;
                        const double ang = v * kMaxFanAngleRad * (sideMs / scaleMs);
                        const float level = static_cast<float> (h * 154.0 * layerScale) * s;
                        p.lineTo (origin.x + level * static_cast<float> (std::sin (ang)),
                                  origin.y - level * static_cast<float> (std::cos (ang)));
                    }
                    p.closeSubPath();
                    return p;
                };

                const auto outerFan = buildFanPath (1.0);
                {
                    juce::ColourGradient fanGrad (goldCol.withAlpha (0.39f), origin.x, origin.y - 154.0f * s,
                                                  goldCol.withAlpha (0.05f), origin.x, origin.y, false);
                    g.setGradientFill (fanGrad);
                    g.fillPath (outerFan);
                    g.setColour (goldCol);
                    g.strokePath (outerFan, juce::PathStrokeType (std::max (1.1f, 1.65f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }

                const auto innerBloom = buildFanPath (0.78);
                {
                    juce::ColourGradient bloomGrad (roseCol.withAlpha (0.37f), origin.x, origin.y - 120.0f * s,
                                                    roseCol.withAlpha (0.035f), origin.x, origin.y, false);
                    g.setGradientFill (bloomGrad);
                    g.fillPath (innerBloom);
                    g.setColour (roseCol);
                    g.strokePath (innerBloom, juce::PathStrokeType (std::max (0.9f, 1.25f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }

                // Subtle radial spokes
                for (int k = -36; k <= 36; ++k)
                {
                    const double f = static_cast<double> (k) / 36.0;
                    const double d = std::abs (f);
                    const double sideMs = (k < 0) ? snap.leftMs : snap.rightMs;
                    const float deg = static_cast<float> (f * kMaxFanAngleDeg * (sideMs / scaleMs));
                    const auto spokeCol = fieldBg.interpolatedWith (k < 0 ? roseCol : goldCol, 0.20f);
                    g.setColour (spokeCol);
                    g.drawLine ({ polarPt (10.0f * s, deg), polarPt (static_cast<float> (126.0 - 48.0 * d) * s, deg) }, 0.65f);
                }

                // Center zero-reference teardrop
                juce::Path tear;
                const auto topZero = toLocal (222.0f, 137.0f);
                tear.startNewSubPath (origin);
                tear.quadraticTo (toLocal (211.0f, 209.0f), topZero);
                tear.quadraticTo (toLocal (233.0f, 209.0f), origin);
                tear.closeSubPath();
                {
                    juce::ColourGradient tearGrad (goldCol.withAlpha (0.39f), topZero.x, topZero.y,
                                                   goldCol.withAlpha (0.05f), origin.x, origin.y, false);
                    g.setGradientFill (tearGrad);
                    g.fillPath (tear);
                    g.setColour (goldCol.interpolatedWith (colour::text, 0.38f));
                    g.strokePath (tear, juce::PathStrokeType (std::max (0.9f, 1.2f * s)));
                }

                // L and R boundary timing rays + endpoint dots
                const float lDeg = static_cast<float> (snap.leftAngleDeg);
                const float rDeg = static_cast<float> (snap.rightAngleDeg);
                const auto lTip = polarPt (80.0f * s, lDeg);
                const auto rTip = polarPt (80.0f * s, rDeg);
                g.setColour (roseCol);
                g.drawLine ({ origin, lTip }, std::max (1.1f, 1.45f * s));
                g.fillEllipse (lTip.x - 3.0f * s, lTip.y - 3.0f * s, 6.0f * s, 6.0f * s);
                g.setColour (goldCol);
                g.drawLine ({ origin, rTip }, std::max (1.1f, 1.45f * s));
                g.fillEllipse (rTip.x - 3.0f * s, rTip.y - 3.0f * s, 6.0f * s, 6.0f * s);
                g.fillEllipse (origin.x - 3.0f * s, origin.y - 3.0f * s, 6.0f * s, 6.0f * s);
            }
            else
            {
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (15.0f * s, 11.0f, 18.0f), Weight::semibold));
                g.drawText ("Bypassed", toLocalRect (122.0f, 224.0f, 200.0f, 26.0f), juce::Justification::centred);
            }

            // Scale readout under baseline
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.5f), Weight::medium));
            g.drawText ("Scale  " + middleDot() + "  " + formatCleanNumber (snap.scaleMs, 1) + " ms",
                        toLocalRect (102.0f, 290.0f, 240.0f, 18.0f), juce::Justification::centred, true);

            // ============================================================ RIGHT: REPEAT TIMELINE (428, 85, 508, 226)
            const auto timeBox = toLocalRect (428.0f, 85.0f, 508.0f, 226.0f);
            g.setColour (fieldBg);
            g.fillRoundedRectangle (timeBox, fieldRad);
            g.setColour (colour::line);
            g.drawRoundedRectangle (timeBox.reduced (0.5f), fieldRad, 1.0f);

            g.setColour (colour::text);
            g.setFont (font (capSize, Weight::semibold));
            g.drawText ("REPEAT TIMELINE", toLocalRect (443.0f, 94.0f, 175.0f, 18.0f), juce::Justification::centredLeft, true);

            // Live host BPM readout beside Sync
            const juce::String bpmStr = (snap.hostBpm >= 20.0 && snap.hostBpm <= 999.0)
                ? (formatCleanNumber (snap.hostBpm, 1) + " BPM")
                : juce::String ("Tempo N/A");
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (12.0f * s, 8.5f, 15.0f), Weight::semibold));
            g.drawText (bpmStr, toLocalRect (705.0f, 94.0f, 92.0f, 18.0f), juce::Justification::centredRight, true);

            // Timeline plot (x = 471..912, y = 167..255, axis = 213)
            const auto events = MrEchoDelayView::computeRepeatPlan (snap);
            const double spanMs = MrEchoDelayView::timelineSpanFor (snap);

            const float plotX0 = toLocal (471.0f, 167.0f).x;
            const float plotX1 = toLocal (912.0f, 167.0f).x;
            const float plotY0 = toLocal (471.0f, 167.0f).y;
            const float plotY1 = toLocal (471.0f, 255.0f).y;
            const float axisY  = toLocal (471.0f, 213.0f).y;
            const float plotW  = std::max (10.0f, plotX1 - plotX0);

            g.setFont (monoFont (std::clamp (10.8f * s, 8.0f, 13.0f)));
            for (int i = 0; i <= 4; ++i)
            {
                const float gx = plotX0 + plotW * static_cast<float> (i) / 4.0f;
                g.setColour (gridCol);
                g.drawLine (gx, plotY0, gx, plotY1, 1.0f);
                g.setColour (colour::textDim);
                const juce::String lbl = MrEchoDelayView::formatAxisTime (spanMs * static_cast<double> (i) / 4.0);
                const float lblW = std::max (40.0f, 64.0f * s);
                float lx = gx - lblW * 0.5f;
                auto just = juce::Justification::centred;
                if (i == 0) { lx = gx; just = juce::Justification::centredLeft; }
                else if (i == 4) { lx = gx - lblW; just = juce::Justification::centredRight; }
                g.drawText (lbl, juce::Rectangle<float> (lx, plotY1 + 4.0f * s, lblW, 15.0f * s), just, true);
            }

            // Horizontal zero axis + L/R lane labels
            g.setColour (axisCol);
            g.drawLine (plotX0, axisY, plotX1, axisY, 1.0f);
            g.setFont (font (std::clamp (12.0f * s, 9.0f, 15.0f), Weight::semibold));
            g.setColour (roseCol);
            g.drawText ("L", toLocalRect (441.0f, 178.0f, 20.0f, 18.0f), juce::Justification::centred);
            g.setColour (goldCol);
            g.drawText ("R", toLocalRect (441.0f, 228.0f, 20.0f, 18.0f), juce::Justification::centred);

            // The song itself on its way through the repeats (ADR-0209)
            if (! owner.bypassed)
            {
                const bool oneInput = snap.mode == dsp::echo::Mode::pingPong || snap.mode == dsp::echo::Mode::mono;
                for (int ch = 0; ch < 2; ++ch)
                    owner.levels.paintTrail (g, plotX0, plotW, axisY, spanMs * 0.001,
                        [&] (double secondsAgo)
                        {
                            const auto l = owner.levels.inputAgo (secondsAgo, 0), r = owner.levels.inputAgo (secondsAgo, 1);
                            const auto in = oneInput ? 0.5f * (l + r) : (ch == 0 ? l : r);
                            const auto gain = static_cast<float> (MrEchoDelayView::trailGain (events, snap, secondsAgo * 1000.0, ch));
                            return (ch == 0 ? -39.0f : 39.0f) * sy * ui::LiveLevels::fraction (in * gain);
                        },
                        ch == 0 ? roseCol : goldCol, std::max (0.8f, 1.0f * s));
            }

            // Nominal repeat stems (-60 dB to 0 dB display scale, grouping colliding <3px screen markers for drawing only)
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto col = (ch == 0) ? roseCol : goldCol;
                const float sign = (ch == 0) ? -1.0f : 1.0f;
                const auto haloCol = fieldBg.interpolatedWith (col, 0.14f);
                float lastDrawnX = -1000.0f;

                for (const auto& ev : events)
                {
                    if (ev.channel != ch)
                        continue;
                    const float x = plotX0 + static_cast<float> (std::clamp (ev.timeMs / std::max (1.0, spanMs), 0.0, 1.0)) * plotW;
                    if (lastDrawnX > -500.0f && (x - lastDrawnX) < std::max (2.5f, 3.0f * s))
                        continue;
                    lastDrawnX = x;

                    const double db = 20.0 * std::log10 (std::max (1.0e-6, ev.gain));
                    const float normH = static_cast<float> (std::clamp (1.0 + db / 60.0, 0.0, 1.0));
                    const float stemH = (5.0f + 34.0f * normH) * sy;
                    const float tipY = axisY + sign * stemH;

                    const float haloW = std::max (4.0f, 8.0f * s);
                    g.setColour (haloCol);
                    g.fillRoundedRectangle (x - haloW * 0.5f, std::min (tipY, axisY), haloW, stemH, std::clamp (3.0f * s, 1.5f, 4.0f));

                    g.setColour (col);
                    g.drawLine (x, axisY, x, tipY, std::max (1.5f, 2.2f * s));
                    const float dotR = (ev.gain >= 0.999 ? 3.9f : 2.8f) * s;
                    g.fillEllipse (x - dotR, tipY - dotR, dotR * 2.0f, dotR * 2.0f);
                }
            }

            // Optional silent visualization cursor (never affects audio or host transport; honors reduced motion)
            if (owner.visualPlaying && ! owner.bypassed && ! setup::reducedMotionEnabled())
            {
                const double cycleSec = std::max (0.65, spanMs * 0.001);
                const float frac = static_cast<float> (std::fmod (owner.visualPhaseSec, cycleSec) / cycleSec);
                const float scanX = plotX0 + frac * plotW;
                g.setColour (colour::text.withAlpha (0.85f));
                g.drawLine (scanX, plotY0, scanX, plotY1, std::max (1.0f, 1.25f * s));
            }

            // Bottom divider + mode summary text inside Repeat Timeline
            const float divY = toLocal (443.0f, 280.0f).y;
            g.setColour (gridCol);
            g.drawLine (toLocal (443.0f, 280.0f).x, divY, toLocal (921.0f, 280.0f).x, divY, 1.0f);

            const char* modeDesc = snap.mode == dsp::echo::Mode::doubler  ? "Base taps only"
                                 : snap.mode == dsp::echo::Mode::pingPong ? "Alternating L / R"
                                 : snap.mode == dsp::echo::Mode::mono     ? "Mono return"
                                                                          : "Stereo return";
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (12.0f * s, 8.5f, 15.0f), Weight::medium));
            g.drawText (modeDesc, toLocalRect (443.0f, 285.0f, 200.0f, 20.0f), juce::Justification::centredLeft, true);
        }

        const MrEchoDelayView& owner;
    };

    // ------------------------------------------------------------------------- Pure timing & repeat helpers
    MrEchoDelayView::TimingSnapshot MrEchoDelayView::computeTiming (const std::array<float, 17>& values, double hostBpm) noexcept
    {
        TimingSnapshot out;
        out.hostBpm = (std::isfinite (hostBpm) && hostBpm >= 20.0 && hostBpm <= 999.0) ? hostBpm : 120.0;
        const int modeInt = std::clamp (static_cast<int> (std::lround (values[static_cast<size_t> (dsp::echo::modeIndex)])), 0, 3);
        out.mode = static_cast<dsp::echo::Mode> (modeInt);
        out.sync = values[static_cast<size_t> (dsp::echo::syncIndex)] >= 0.5f;
        out.feedback = std::clamp (values[static_cast<size_t> (dsp::echo::feedbackIndex)], 0.0f, 0.95f);

        // Authoritative DSP timing helper
        const auto sec = dsp::echo::times (values.data(), values.size(), out.hostBpm);
        out.leftMs = sec.left * 1000.0;
        out.rightMs = (out.mode == dsp::echo::Mode::mono) ? out.leftMs : (sec.right * 1000.0);
        out.scaleMs = std::max (1.0, std::max (out.leftMs, out.rightMs));
        out.deltaMs = out.rightMs - out.leftMs; // R - L before rounding!
        out.leftAngleDeg = -kMaxFanAngleDeg * (out.leftMs / out.scaleMs);
        out.rightAngleDeg = kMaxFanAngleDeg * (out.rightMs / out.scaleMs);
        return out;
    }

    std::vector<MrEchoDelayView::RepeatEvent> MrEchoDelayView::computeRepeatPlan (const TimingSnapshot& timing)
    {
        std::vector<RepeatEvent> events;
        const double fb = (timing.mode == dsp::echo::Mode::doubler) ? 0.0 : static_cast<double> (timing.feedback);
        double cumMs = 0.0;

        for (int j = 0; j < 12; ++j)
        {
            const double g = (j == 0) ? 1.0 : std::pow (fb, static_cast<double> (j));
            if (g < 0.001) // -60 dB cutoff (and stops after 1st return at 0% feedback)
                break;

            if (timing.mode == dsp::echo::Mode::pingPong)
            {
                const int ch = j % 2;
                cumMs += (ch == 0 ? timing.leftMs : timing.rightMs);
                events.push_back ({ cumMs, ch, g });
            }
            else
            {
                events.push_back ({ timing.leftMs * static_cast<double> (j + 1), 0, g });
                events.push_back ({ timing.rightMs * static_cast<double> (j + 1), 1, g });
            }
        }
        return events;
    }

    double MrEchoDelayView::computeTimelineSpanMs (double maxEventMs) noexcept
    {
        const double d = std::max (1.0, maxEventMs);
        const double base = std::pow (10.0, std::floor (std::log10 (d)));
        static constexpr std::array<double, 11> steps { 1.0, 1.25, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0, 6.0, 8.0, 10.0 };
        for (double v : steps)
            if (v * base >= d - 1.0e-9)
                return v * base;
        return 10.0 * base;
    }

    double MrEchoDelayView::timelineSpanFor (const TimingSnapshot& timing)
    {
        double last = std::max (timing.leftMs, timing.rightMs);
        for (const auto& ev : computeRepeatPlan (timing))
            last = std::max (last, ev.timeMs);
        return computeTimelineSpanMs (last);
    }

    double MrEchoDelayView::trailGain (const std::vector<RepeatEvent>& events, const TimingSnapshot& timing, double ageMs, int side)
    {
        const bool alternating = timing.mode == dsp::echo::Mode::pingPong;
        const RepeatEvent* before = nullptr;
        for (const auto& ev : events)
        {
            if (! alternating && ev.channel != side)
                continue;
            if (ev.timeMs + 1.0e-6 >= ageMs)
            {
                if (ev.channel != side)
                    return 0.0;   // on its way to the other side
                if (before == nullptr || ev.timeMs <= before->timeMs)
                    return ev.gain;
                const auto along = std::clamp ((ageMs - before->timeMs) / (ev.timeMs - before->timeMs), 0.0, 1.0);
                return before->gain * std::pow (ev.gain / before->gain, along);
            }
            before = &ev;
        }
        return 0.0;
    }

    juce::String MrEchoDelayView::formatSpreadSummary (const TimingSnapshot& timing)
    {
        const double full = std::round (timing.deltaMs * 100.0) / 100.0;
        const double absFull = std::abs (full);
        if (timing.mode == dsp::echo::Mode::pingPong)
        {
            if (absFull < 0.005)
                return "Equal intervals";
            return juce::String (full > 0.0 ? "R" : "L") + " interval +" + formatCleanNumber (absFull, 1) + " ms";
        }
        if (absFull < 0.005)
            return "0 ms  " + middleDot() + "  Aligned";
        return juce::String (full > 0.0 ? "R" : "L") + " later  " + middleDot() + "  " + formatCleanNumber (absFull, 1) + " ms";
    }

    juce::String MrEchoDelayView::formatAxisTime (double ms)
    {
        if (ms >= 1000.0 - 1.0e-6)
            return formatCleanNumber (ms / 1000.0, 3) + " s";
        return formatCleanNumber (ms, 1) + " ms";
    }

    juce::String MrEchoDelayView::formatBeatsShortcut (double beats)
    {
        for (const auto& sc : kBeatShortcuts)
            if (std::abs (beats - sc.beats) < 0.002)
                return sc.label;
        return formatCleanNumber (beats, 3) + " beats";
    }

    juce::String MrEchoDelayView::formatParamReadout (int paramIndex, double value)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::echoDelay);
        if (paramIndex < 0 || static_cast<size_t> (paramIndex) >= specs.size())
            return {};
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        if (dsp::choiceCount (sp) > 0)
            return juce::String::fromUTF8 (dsp::choiceName (sp, static_cast<float> (value)).c_str());
        if (sp.toggle)
            return value >= 0.5 ? "On" : "Off";

        switch (paramIndex)
        {
            case dsp::echo::beatsLeftIndex:
            case dsp::echo::beatsRightIndex:
                return formatBeatsShortcut (value);
            case dsp::echo::offsetRightIndex:
            {
                const double r = std::round (value * 10.0) / 10.0;
                if (std::abs (r) < 0.05) return "0 ms";
                return (r > 0.0 ? "+" : minusSign()) + formatCleanNumber (std::abs (r), 1) + " ms";
            }
            case dsp::echo::msLeftIndex:
            case dsp::echo::msRightIndex:
                return formatCleanNumber (value, value < 10.0 ? 1 : 0) + " ms";
            case dsp::echo::feedbackIndex:
            case dsp::echo::saturationIndex:
            case dsp::echo::modulationIndex:
            case dsp::echo::widthIndex:
            case dsp::echo::mixIndex:
                return formatCleanNumber (value * 100.0, 0) + "%";
            case dsp::echo::detuneIndex:
                return formatCleanNumber (value, 1) + " ct";
            case dsp::echo::lowCutIndex:
            case dsp::echo::highCutIndex:
                return value >= 1000.0 ? (formatCleanNumber (value / 1000.0, 2) + " kHz")
                                       : (formatCleanNumber (value, 0) + " Hz");
            case dsp::echo::duckIndex:
            {
                const double r = std::round (value * 10.0) / 10.0;
                if (std::abs (r) < 0.05) return "0.0 dB";
                return (r < 0.0 ? minusSign() : "") + juce::String (std::abs (r), 1) + " dB";
            }
            default:
                return PluginChrome::formatParamValue (sp, value);
        }
    }

    // ------------------------------------------------------------------------- Scale persistence
    float MrEchoDelayView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (kScalePrefKey, static_cast<double> (defaultScale)));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrEchoDelayView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (kScalePrefKey, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrEchoDelayView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (kScalePrefKey);
        props.saveIfNeeded();
    }

    // ------------------------------------------------------------------------- Lifecycle
    MrEchoDelayView::MrEchoDelayView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        // 1. Construct and attach PluginChrome FIRST so first-open layout is guaranteed overlap-free
        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::echoDelay, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next)
        {
            if (onScaleRequested)
                onScaleRequested (next);
        };
        chrome->onSaveDefaultScale = [] (float cur) { saveDefaultScale (cur); };
        chrome->onResetDefaultScale = [] { resetDefaultScale(); };
        chrome->attachToHost();

        knobLnf = std::make_unique<KnobLookAndFeel> (*this);

        // 2. Upper deck canvas & interactive controls
        deckCanvas = std::make_unique<EchoDeckCanvas> (*this);
        addAndMakeVisible (*deckCanvas);

        visualPlayBtn = std::make_unique<IconSquareButton> (*this, "Preview tap timing", true);
        visualPlayBtn->setTooltip ("Pause or resume silent visual repeat cursor (does not affect audio or transport)");
        visualPlayBtn->onClick = [this] { toggleVisualPreviewPlay(); };
        addAndMakeVisible (*visualPlayBtn);

        timingEditBtn = std::make_unique<IconSquareButton> (*this, "Edit echo timing", false);
        timingEditBtn->setTooltip ("Edit both delay times (and R offset when Sync is on)");
        timingEditBtn->onClick = [this]
        {
            if (cachedTiming.sync)
                openParamEditorCallout ({ dsp::echo::beatsLeftIndex, dsp::echo::beatsRightIndex, dsp::echo::offsetRightIndex },
                                        "Echo timing", *timingEditBtn);
            else
                openParamEditorCallout ({ dsp::echo::msLeftIndex, dsp::echo::msRightIndex },
                                        "Echo timing", *timingEditBtn);
        };
        addAndMakeVisible (*timingEditBtn);

        leftFanHit = std::make_unique<FanHitButton> (*this, false);
        leftFanHit->onClick = [this]
        {
            openParamEditorCallout ({ cachedTiming.sync ? dsp::echo::beatsLeftIndex : dsp::echo::msLeftIndex },
                                    "Left delay", *leftFanHit);
        };
        addAndMakeVisible (*leftFanHit);

        rightFanHit = std::make_unique<FanHitButton> (*this, true);
        rightFanHit->onClick = [this]
        {
            if (cachedTiming.sync)
                openParamEditorCallout ({ dsp::echo::beatsRightIndex, dsp::echo::offsetRightIndex },
                                        "Right delay", *rightFanHit);
            else
                openParamEditorCallout ({ dsp::echo::msRightIndex },
                                        "Right delay", *rightFanHit);
        };
        addAndMakeVisible (*rightFanHit);

        syncBtn = std::make_unique<SyncToggleButton> (*this);
        syncBtn->onClick = [this] { toggleSync(); };
        addAndMakeVisible (*syncBtn);

        leftChip = std::make_unique<TimeChipButton> (*this, false);
        leftChip->onClick = [this]
        {
            openParamEditorCallout ({ cachedTiming.sync ? dsp::echo::beatsLeftIndex : dsp::echo::msLeftIndex },
                                    "Left delay", *leftChip);
        };
        addAndMakeVisible (*leftChip);

        rightChip = std::make_unique<TimeChipButton> (*this, true);
        rightChip->onClick = [this]
        {
            if (cachedTiming.sync)
                openParamEditorCallout ({ dsp::echo::beatsRightIndex, dsp::echo::offsetRightIndex },
                                        "Right delay", *rightChip);
            else
                openParamEditorCallout ({ dsp::echo::msRightIndex },
                                        "Right delay", *rightChip);
        };
        addAndMakeVisible (*rightChip);

        widthBtn = std::make_unique<InlineStatButton> (*this, "Edit stereo width", false);
        widthBtn->setTooltip ("Stereo width of wet return (independent of echo time spread)");
        widthBtn->onClick = [this] { openParamEditorCallout ({ dsp::echo::widthIndex }, "Width", *widthBtn); };
        addAndMakeVisible (*widthBtn);

        duckBtn = std::make_unique<InlineStatButton> (*this, "Edit duck depth", true);
        duckBtn->setTooltip ("Ducking depth (-24 to 0 dB); live reduction shown separately when active");
        duckBtn->onClick = [this] { openParamEditorCallout ({ dsp::echo::duckIndex }, "Duck", *duckBtn); };
        addAndMakeVisible (*duckBtn);

        // 3. Lower primary deck controls (Character, Mode, plus 4 bound rotary slots)
        const auto& specs = dsp::paramSpecs (dsp::EffectType::echoDelay);
        for (int i = 0; i < dsp::choiceCount (specs[static_cast<size_t> (dsp::echo::characterIndex)]); ++i)
            characterBox.addItem (juce::String::fromUTF8 (dsp::choiceName (specs[static_cast<size_t> (dsp::echo::characterIndex)], static_cast<float> (i)).c_str()), i + 1);
        characterBox.setTitle ("Character");
        characterBox.setTooltip ("Delay loop character: Digital, Analog, Tape, or Lo-fi");
        characterBox.onChange = [this]
        {
            if (refreshing) return;
            const int idx = characterBox.getSelectedId() - 1;
            if (idx >= 0)
                setCharacterChoice (idx);
        };
        addAndMakeVisible (characterBox);

        for (int i = 0; i < dsp::choiceCount (specs[static_cast<size_t> (dsp::echo::modeIndex)]); ++i)
            modeBox.addItem (juce::String::fromUTF8 (dsp::choiceName (specs[static_cast<size_t> (dsp::echo::modeIndex)], static_cast<float> (i)).c_str()), i + 1);
        modeBox.setTitle ("Mode");
        modeBox.setTooltip ("Routing topology: Mono, Stereo, Ping-pong, or Doubler");
        modeBox.onChange = [this]
        {
            if (refreshing) return;
            const int idx = modeBox.getSelectedId() - 1;
            if (idx >= 0)
                setModeChoice (idx);
        };
        addAndMakeVisible (modeBox);

        for (int slot = 0; slot < 4; ++slot)
        {
            wireKnob (slotKnobs[static_cast<size_t> (slot)], slot);
            slotKnobs[static_cast<size_t> (slot)].setLookAndFeel (knobLnf.get());
            addAndMakeVisible (slotKnobs[static_cast<size_t> (slot)]);

            slotReadouts[static_cast<size_t> (slot)] = std::make_unique<ValueReadoutButton> (*this, slot);
            slotReadouts[static_cast<size_t> (slot)]->onClick = [this, slot]
            {
                const int pIdx = slotParamIndices[static_cast<size_t> (slot)];
                const auto& sp = dsp::paramSpecs (dsp::EffectType::echoDelay)[static_cast<size_t> (pIdx)];
                openParamEditorCallout ({ pIdx }, sp.name, *slotReadouts[static_cast<size_t> (slot)]);
            };
            addAndMakeVisible (*slotReadouts[static_cast<size_t> (slot)]);
        }

        // Keep chrome Controls drawer on top of body widgets when opened
        chrome->attachToHost();

        studio.addListener (this);
        refresh();

        // Final size + explicit layout pass AFTER all children and chrome are attached
        setSize (baseWidth, baseHeight);
        resized();

        lastTimerMs = juce::Time::getMillisecondCounterHiRes();
        startTimerHz (30);
    }

    MrEchoDelayView::~MrEchoDelayView()
    {
        stopTimer();
        endActiveGesture();
        studio.removeListener (this);
        for (auto& k : slotKnobs)
            k.setLookAndFeel (nullptr);
    }

    // ------------------------------------------------------------------------- Model & telemetry access
    model::Effect* MrEchoDelayView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrEchoDelayView::effect() const { return studio.project().findEffect (effectId); }

    int MrEchoDelayView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    std::array<float, 17> MrEchoDelayView::effectiveParamValues() const
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::echoDelay);
        std::array<float, 17> vals {};
        const auto* e = effect();
        const int ch = channel();

        for (size_t i = 0; i < vals.size() && i < specs.size(); ++i)
        {
            float v = specs[i].defaultValue;
            if (e != nullptr)
                if (const auto it = e->params.find (specs[i].id); it != e->params.end())
                    v = it->second;
            if (ch >= 0)
                if (const auto autoVal = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, specs[i].id))
                    v = *autoVal;
            vals[i] = std::clamp (v, specs[i].min, specs[i].max);
        }
        return vals;
    }

    float MrEchoDelayView::readEffectiveParam (int paramIndex) const
    {
        const auto vals = effectiveParamValues();
        if (paramIndex >= 0 && static_cast<size_t> (paramIndex) < vals.size())
            return vals[static_cast<size_t> (paramIndex)];
        return 0.0f;
    }

    void MrEchoDelayView::writeParam (int paramIndex, float value, bool checkpoint)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::echoDelay);
        if (paramIndex < 0 || static_cast<size_t> (paramIndex) >= specs.size())
            return;
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        const float clamped = std::clamp (value, sp.min, sp.max);
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            e->params[sp.id] = clamped;
        studio.changed();
    }

    void MrEchoDelayView::endActiveGesture()
    {
        if (activeGestureSlot >= 0 && ! activeGestureParamId.empty())
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, activeGestureParamId, false);
            activeGestureSlot = -1;
            activeGestureParamId.clear();
        }
    }

    void MrEchoDelayView::wireKnob (ui::Knob& knob, int slotIndex)
    {
        knob.setRotaryParameters (-2.42600766f, 2.42600766f, true); // -139..+139 deg
        knob.onDragStart = [this, slotIndex]
        {
            endActiveGesture();
            const int pIdx = slotParamIndices[static_cast<size_t> (slotIndex)];
            const auto& sp = dsp::paramSpecs (dsp::EffectType::echoDelay)[static_cast<size_t> (pIdx)];
            activeGestureSlot = slotIndex;
            activeGestureParamId = sp.id;
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, true);
        };
        knob.onDragEnd = [this]
        {
            endActiveGesture();
        };
        knob.onValueChange = [this, slotIndex]
        {
            if (refreshing) return;
            const int pIdx = slotParamIndices[static_cast<size_t> (slotIndex)];
            const float val = static_cast<float> (slotKnobs[static_cast<size_t> (slotIndex)].getValue());
            const bool needCheckpoint = (activeGestureSlot != slotIndex);
            writeParam (pIdx, val, needCheckpoint);
        };
    }

    void MrEchoDelayView::rebindDynamicSlots (bool syncOn, dsp::echo::Mode mode)
    {
        const std::array<int, 4> desired { {
            syncOn ? dsp::echo::beatsLeftIndex : dsp::echo::msLeftIndex,
            syncOn ? dsp::echo::beatsRightIndex : dsp::echo::msRightIndex,
            (mode == dsp::echo::Mode::doubler) ? dsp::echo::detuneIndex : dsp::echo::feedbackIndex,
            dsp::echo::mixIndex
        } };

        const auto& specs = dsp::paramSpecs (dsp::EffectType::echoDelay);
        for (int slot = 0; slot < 4; ++slot)
        {
            const int nextIdx = desired[static_cast<size_t> (slot)];
            const bool changed = (slotParamIndices[static_cast<size_t> (slot)] != nextIdx);
            if (changed && activeGestureSlot == slot)
                endActiveGesture();

            slotParamIndices[static_cast<size_t> (slot)] = nextIdx;
            const auto& sp = specs[static_cast<size_t> (nextIdx)];
            auto& k = slotKnobs[static_cast<size_t> (slot)];

            // Configure range & log skew cleanly without emitting spurious edits
            const bool wasRefreshing = refreshing;
            refreshing = true;
            k.setRange (static_cast<double> (sp.min), static_cast<double> (sp.max), 0.0);
            if (sp.logarithmic && sp.min > 0.0f)
                k.setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (sp.min) * static_cast<double> (sp.max)));
            else
                k.setSkewFactor (1.0);
            k.setDoubleClickReturnValue (true, static_cast<double> (sp.defaultValue));
            k.setTitle (primarySlotLabel (slot));
            juce::String tip = primarySlotLabel (slot) + " (" + juce::String (sp.id) + ") - Drag, Shift for fine, double-click to reset";
            if (slot == 1 && mode == dsp::echo::Mode::mono)
                tip = "R setting retained for Stereo, Ping-pong and Doubler modes; Mono uses L on both sides";
            k.setTooltip (tip);
            slotReadouts[static_cast<size_t> (slot)]->setTitle ("Edit " + primarySlotLabel (slot));
            slotReadouts[static_cast<size_t> (slot)]->setTooltip (tip);
            refreshing = wasRefreshing;
        }
    }

    void MrEchoDelayView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        refreshing = true;
        bypassed = e->bypassed;
        if (bypassed)
            visualPlaying = false;

        const auto vals = effectiveParamValues();
        cachedTiming = computeTiming (vals, studio.project().bpm);

        rebindDynamicSlots (cachedTiming.sync, cachedTiming.mode);

        characterBox.setSelectedId (std::clamp (static_cast<int> (std::lround (vals[static_cast<size_t> (dsp::echo::characterIndex)])), 0, 3) + 1,
                                    juce::dontSendNotification);
        modeBox.setSelectedId (static_cast<int> (cachedTiming.mode) + 1, juce::dontSendNotification);
        syncBtn->setToggleState (cachedTiming.sync, juce::dontSendNotification);
        visualPlayBtn->setEnabled (! bypassed);
        visualPlayBtn->setToggleState (visualPlaying, juce::dontSendNotification);

        for (int slot = 0; slot < 4; ++slot)
        {
            auto& k = slotKnobs[static_cast<size_t> (slot)];
            if (! k.isMouseButtonDown())
                k.setValue (static_cast<double> (vals[static_cast<size_t> (slotParamIndices[static_cast<size_t> (slot)])]),
                            juce::dontSendNotification);
        }

        if (chrome != nullptr)
            chrome->refreshFromModel();

        refreshing = false;
        repaint();
        if (deckCanvas != nullptr) deckCanvas->repaint();
        for (auto& r : slotReadouts) if (r != nullptr) r->repaint();
        if (leftChip != nullptr) leftChip->repaint();
        if (rightChip != nullptr) rightChip->repaint();
        if (widthBtn != nullptr) widthBtn->repaint();
        if (duckBtn != nullptr) duckBtn->repaint();
    }

    void MrEchoDelayView::projectChanged() { refresh(); }

    void MrEchoDelayView::timerCallback()
    {
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        const double dtSec = std::clamp ((nowMs - lastTimerMs) * 0.001, 0.0, 0.2);
        lastTimerMs = nowMs;

        // Read actual live ducking gain reduction through existing safe lifetime path (never fabricated!)
        if (! usePreviewReduction)
        {
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                const float nowGr = fx->gainReductionDb();
                if (setup::reducedMotionEnabled())
                    reductionDb = nowGr;
                else
                    reductionDb = nowGr < reductionDb ? nowGr : reductionDb + (nowGr - reductionDb) * 0.2f;
            }
            else
            {
                reductionDb = 0.0f;
            }
        }

        // Sync effective automated values & host BPM without writing back
        const auto vals = effectiveParamValues();
        const auto nextSnap = computeTiming (vals, studio.project().bpm);
        const bool snapChanged = std::abs (nextSnap.leftMs - cachedTiming.leftMs) > 1.0e-4
                              || std::abs (nextSnap.rightMs - cachedTiming.rightMs) > 1.0e-4
                              || std::abs (nextSnap.hostBpm - cachedTiming.hostBpm) > 1.0e-3
                              || nextSnap.mode != cachedTiming.mode
                              || nextSnap.sync != cachedTiming.sync
                              || std::abs (nextSnap.feedback - cachedTiming.feedback) > 1.0e-4f;
        if (snapChanged)
        {
            cachedTiming = nextSnap;
            rebindDynamicSlots (cachedTiming.sync, cachedTiming.mode);
            refreshing = true;
            for (int slot = 0; slot < 4; ++slot)
                if (! slotKnobs[static_cast<size_t> (slot)].isMouseButtonDown())
                    slotKnobs[static_cast<size_t> (slot)].setValue (vals[static_cast<size_t> (slotParamIndices[static_cast<size_t> (slot)])],
                                                                    juce::dontSendNotification);
            refreshing = false;
            if (deckCanvas != nullptr) deckCanvas->repaint();
            if (leftChip != nullptr) leftChip->repaint();
            if (rightChip != nullptr) rightChip->repaint();
            for (auto& r : slotReadouts) if (r != nullptr) r->repaint();
            repaint();
        }

        if (levels.update (studio.player().builtInEffect (effectId), studio.player().sampleRateInUse(), timelineSpanFor (cachedTiming) * 0.001)
            && deckCanvas != nullptr)
            deckCanvas->repaint();

        if (visualPlaying && ! bypassed && ! setup::reducedMotionEnabled())
        {
            visualPhaseSec += dtSec;
            if (deckCanvas != nullptr)
                deckCanvas->repaint();
        }

        if (duckBtn != nullptr)
            duckBtn->repaint();
        if (chrome != nullptr)
            chrome->syncAutomatedValues();
    }

    // ------------------------------------------------------------------------- Popover numeric & note-shortcut editors
    void MrEchoDelayView::openParamEditorCallout (const std::vector<int>& paramIndices, const juce::String& title, juce::Component& target)
    {
        if (paramIndices.empty())
            return;

        struct EditorPanel final : public juce::Component
        {
            MrEchoDelayView& owner;
            std::vector<int> indices;
            juce::Label heading;
            juce::OwnedArray<juce::Label> labels;
            juce::OwnedArray<juce::TextEditor> editors;
            juce::OwnedArray<juce::ComboBox> noteBoxes;
            juce::TextButton applyBtn { "Apply" };

            EditorPanel (MrEchoDelayView& o, const std::vector<int>& idxs, const juce::String& ttl)
                : owner (o), indices (idxs)
            {
                heading.setText (ttl, juce::dontSendNotification);
                heading.setFont (font (13.5f, Weight::semibold));
                heading.setColour (juce::Label::textColourId, colour::text);
                addAndMakeVisible (heading);

                const auto& specs = dsp::paramSpecs (dsp::EffectType::echoDelay);
                for (int pIdx : indices)
                {
                    const auto& sp = specs[static_cast<size_t> (pIdx)];
                    auto* lbl = labels.add (new juce::Label());
                    lbl->setText (sp.name, juce::dontSendNotification);
                    lbl->setFont (font (12.0f, Weight::medium));
                    lbl->setColour (juce::Label::textColourId, colour::textDim);
                    addAndMakeVisible (lbl);

                    auto* ed = editors.add (new juce::TextEditor());
                    ed->setFont (monoFont (12.5f));
                    ed->setText (MrEchoDelayView::formatParamReadout (pIdx, owner.readEffectiveParam (pIdx)), false);
                    ed->setSelectAllWhenFocused (true);
                    ed->onReturnKey = [this] { commitAndClose(); };
                    addAndMakeVisible (ed);

                    if (pIdx == dsp::echo::beatsLeftIndex || pIdx == dsp::echo::beatsRightIndex)
                    {
                        auto* cb = noteBoxes.add (new juce::ComboBox());
                        cb->setTitle (juce::String (sp.name) + " note length");
                        for (size_t k = 0; k < kBeatShortcuts.size(); ++k)
                            cb->addItem (kBeatShortcuts[k].label, static_cast<int> (k) + 1);
                        const double cur = owner.readEffectiveParam (pIdx);
                        for (size_t k = 0; k < kBeatShortcuts.size(); ++k)
                            if (std::abs (cur - kBeatShortcuts[k].beats) < 0.002)
                                cb->setSelectedId (static_cast<int> (k) + 1, juce::dontSendNotification);
                        cb->onChange = [this, ed, cb, pIdx]
                        {
                            const int sel = cb->getSelectedId() - 1;
                            if (sel >= 0 && static_cast<size_t> (sel) < kBeatShortcuts.size())
                            {
                                owner.writeParam (pIdx, static_cast<float> (kBeatShortcuts[static_cast<size_t> (sel)].beats), true);
                                ed->setText (kBeatShortcuts[static_cast<size_t> (sel)].label, false);
                            }
                        };
                        addAndMakeVisible (cb);
                    }
                    else
                    {
                        noteBoxes.add (nullptr);
                    }
                }

                applyBtn.onClick = [this] { commitAndClose(); };
                addAndMakeVisible (applyBtn);

                const int rowH = 34;
                int totalH = 44 + static_cast<int> (indices.size()) * rowH + 38;
                for (auto* cb : noteBoxes)
                    if (cb != nullptr)
                        totalH += 30;
                setSize (276, totalH);
            }

            void commitAndClose()
            {
                for (size_t i = 0; i < indices.size(); ++i)
                    (void) owner.commitValueText (indices[i], editors[static_cast<int> (i)]->getText());
                if (auto* callout = findParentComponentOfClass<juce::CallOutBox>())
                    callout->dismiss();
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::panel);
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (12);
                heading.setBounds (r.removeFromTop (24));
                r.removeFromTop (6);
                for (size_t i = 0; i < indices.size(); ++i)
                {
                    auto row = r.removeFromTop (28);
                    labels[static_cast<int> (i)]->setBounds (row.removeFromLeft (84));
                    editors[static_cast<int> (i)]->setBounds (row);
                    r.removeFromTop (6);
                    if (auto* cb = noteBoxes[static_cast<int> (i)])
                    {
                        auto cbRow = r.removeFromTop (26);
                        cbRow.removeFromLeft (84);
                        cb->setBounds (cbRow);
                        r.removeFromTop (4);
                    }
                }
                r.removeFromTop (4);
                applyBtn.setBounds (r.removeFromTop (28).removeFromRight (82));
            }
        };

        auto panel = std::make_unique<EditorPanel> (*this, paramIndices, title);
        juce::CallOutBox::launchAsynchronously (std::move (panel), target.getScreenBounds(), nullptr);
    }

    void MrEchoDelayView::showNoteShortcutMenu (int paramIndex, juce::Component& target)
    {
        juce::PopupMenu menu;
        const double cur = readEffectiveParam (paramIndex);
        for (const auto& sc : kBeatShortcuts)
        {
            const bool ticked = std::abs (cur - sc.beats) < 0.002;
            menu.addItem (sc.label, true, ticked, [this, paramIndex, b = sc.beats]
            {
                writeParam (paramIndex, static_cast<float> (b), true);
            });
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target));
    }

    // ------------------------------------------------------------------------- Public actions & test helpers
    MrEchoDelayView::TimingSnapshot MrEchoDelayView::currentTimingSnapshot() const
    {
        return cachedTiming;
    }

    std::string MrEchoDelayView::primarySlotParamId (int slot) const
    {
        if (slot < 0 || slot >= 4)
            return {};
        const int idx = slotParamIndices[static_cast<size_t> (slot)];
        const auto& specs = dsp::paramSpecs (dsp::EffectType::echoDelay);
        return (idx >= 0 && static_cast<size_t> (idx) < specs.size()) ? std::string (specs[static_cast<size_t> (idx)].id) : std::string();
    }

    juce::String MrEchoDelayView::primarySlotLabel (int slot) const
    {
        switch (slot)
        {
            case 0: return cachedTiming.sync ? "Time L" : "Free L";
            case 1: return cachedTiming.mode == dsp::echo::Mode::mono ? ("R " + middleDot() + " stored")
                                                                      : (cachedTiming.sync ? "Time R" : "Free R");
            case 2: return cachedTiming.mode == dsp::echo::Mode::doubler ? "Detune" : "Feedback";
            case 3: return "Mix";
            default: return {};
        }
    }

    bool MrEchoDelayView::commitValueText (int paramIndex, const juce::String& text)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::echoDelay);
        if (paramIndex < 0 || static_cast<size_t> (paramIndex) >= specs.size())
            return false;
        const auto& sp = specs[static_cast<size_t> (paramIndex)];

        if (dsp::choiceCount (sp) > 0)
        {
            for (int i = 0; i < dsp::choiceCount (sp); ++i)
            {
                if (text.trim().equalsIgnoreCase (dsp::choiceName (sp, static_cast<float> (i)).c_str()))
                {
                    writeParam (paramIndex, static_cast<float> (i), true);
                    return true;
                }
            }
        }

        bool ok = false;
        double parsed = parseNumericPrefix (text, ok);
        if (! ok)
            return false;

        // Percent-displayed normalized [0..1] parameters convert % -> [0..1] at display boundary only
        if (std::string_view (sp.unit) == "%" && sp.max <= 1.0f)
            parsed *= 0.01;

        writeParam (paramIndex, static_cast<float> (parsed), true);
        return true;
    }

    void MrEchoDelayView::toggleSync()
    {
        endActiveGesture();
        const float next = cachedTiming.sync ? 0.0f : 1.0f;
        writeParam (dsp::echo::syncIndex, next, true);
    }

    void MrEchoDelayView::setModeChoice (int modeIdx)
    {
        endActiveGesture();
        writeParam (dsp::echo::modeIndex, static_cast<float> (std::clamp (modeIdx, 0, 3)), true);
    }

    void MrEchoDelayView::setCharacterChoice (int charIdx)
    {
        writeParam (dsp::echo::characterIndex, static_cast<float> (std::clamp (charIdx, 0, 3)), true);
    }

    void MrEchoDelayView::toggleVisualPreviewPlay()
    {
        if (bypassed)
        {
            visualPlaying = false;
            return;
        }
        visualPlaying = ! visualPlaying;
        if (visualPlaying)
            visualPhaseSec = 0.0;
        if (visualPlayBtn != nullptr)
            visualPlayBtn->setToggleState (visualPlaying, juce::dontSendNotification);
        if (deckCanvas != nullptr)
            deckCanvas->repaint();
    }

    void MrEchoDelayView::setPreviewDuckingReductionDb (float db)
    {
        usePreviewReduction = true;
        reductionDb = std::min (0.0f, db);
        if (duckBtn != nullptr)
            duckBtn->repaint();
    }

    void MrEchoDelayView::selectBank (int bankIndex) { if (chrome != nullptr) chrome->selectBank (bankIndex); }
    void MrEchoDelayView::copyActiveBankToOther() { if (chrome != nullptr) chrome->copyActiveBankToOther(); }
    void MrEchoDelayView::restoreActiveBankToPreset() { if (chrome != nullptr) chrome->restoreActiveBankToPreset(); }
    int MrEchoDelayView::activeBankIndex() const noexcept { return chrome != nullptr ? chrome->activeBankIndex() : 0; }
    void MrEchoDelayView::setControlsDrawerOpen (bool open) { if (chrome != nullptr) chrome->setControlsDrawerOpen (open); }
    bool MrEchoDelayView::isControlsDrawerOpen() const noexcept { return chrome != nullptr && chrome->isControlsDrawerOpen(); }
    int MrEchoDelayView::controlsDrawerParamCount() const noexcept { return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0; }
    juce::String MrEchoDelayView::currentPresetLabel() const { return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default"); }

    juce::Colour MrEchoDelayView::leftTraceColour() const noexcept
    {
        return bypassed ? colour::textDim : colour::accent;
    }

    juce::Colour MrEchoDelayView::rightTraceColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return currentLook().dark ? colour::band6 : colour::band6.interpolatedWith (colour::text, 0.32f);
    }

    // ------------------------------------------------------------------------- Paint & layout
    void MrEchoDelayView::lookAndFeelChanged()
    {
        repaint();
        if (deckCanvas != nullptr) deckCanvas->repaint();
    }

    void MrEchoDelayView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && cachedTiming.sync)
        {
            const auto pos = e.getPosition();
            if (slotKnobs[0].getBounds().contains (pos) || slotReadouts[0]->getBounds().contains (pos))
            {
                showNoteShortcutMenu (dsp::echo::beatsLeftIndex, slotKnobs[0]);
                return;
            }
            if (slotKnobs[1].getBounds().contains (pos) || slotReadouts[1]->getBounds().contains (pos))
            {
                showNoteShortcutMenu (dsp::echo::beatsRightIndex, slotKnobs[1]);
                return;
            }
        }
        juce::Component::mouseDown (e);
    }

    void MrEchoDelayView::paint (juce::Graphics& g)
    {
        if (chrome == nullptr)
            return;
        const float s = currentScale();
        chrome->paint (g, getLocalBounds(), s, true);

        const auto bounds = getLocalBounds();
        const auto hairCol = colour::panel.interpolatedWith (colour::text, 0.17f);
        const float cardRad = std::clamp ((currentLook().radius + 3.0f) * s, 5.0f, 14.0f);

        // Lower Primary Controls deck card (16, 329, 928, 129)
        const auto lowerCard = rectFOnGrid (bounds, 16.0f, 329.0f, 928.0f, 129.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (lowerCard, cardRad);
        g.setColour (hairCol);
        g.drawRoundedRectangle (lowerCard.reduced (0.5f), cardRad, 1.0f);

        // Section dividers at x=321 and x=621
        const auto div1 = rectFOnGrid (bounds, 321.0f, 346.0f, 1.0f, 95.0f);
        const auto div2 = rectFOnGrid (bounds, 621.0f, 346.0f, 1.0f, 95.0f);
        g.setColour (hairCol);
        g.drawVerticalLine (juce::roundToInt (div1.getX()), div1.getY(), div1.getBottom());
        g.drawVerticalLine (juce::roundToInt (div2.getX()), div2.getY(), div2.getBottom());

        // Labels for Character, Mode, and 4 rotary slots
        const float lblSize = std::clamp (13.5f * s, 9.5f, 17.0f);
        g.setFont (font (lblSize, Weight::semibold));
        g.setColour (colour::text);
        g.drawText ("Character", rectFOnGrid (bounds, 28.0f, 338.0f, 130.0f, 20.0f), juce::Justification::centred, true);
        g.drawText ("Mode",      rectFOnGrid (bounds, 178.0f, 338.0f, 130.0f, 20.0f), juce::Justification::centred, true);

        static constexpr std::array<float, 4> slotCentersX { 396.0f, 546.0f, 703.0f, 861.0f };
        for (int slot = 0; slot < 4; ++slot)
        {
            const bool dimMonoR = (slot == 1 && cachedTiming.mode == dsp::echo::Mode::mono);
            g.setColour (dimMonoR ? colour::textDim : colour::text);
            g.drawText (primarySlotLabel (slot),
                        rectFOnGrid (bounds, slotCentersX[static_cast<size_t> (slot)] - 66.0f, 338.0f, 132.0f, 20.0f),
                        juce::Justification::centred, true);
        }
    }

    void MrEchoDelayView::resized()
    {
        if (chrome == nullptr)
            return;
        const auto bounds = getLocalBounds();
        const float s = currentScale();
        chrome->layout (bounds, s);

        // Upper deck canvas & interactive controls
        deckCanvas->setBounds (rectOnGrid (bounds, 16.0f, 77.0f, 928.0f, 242.0f));
        visualPlayBtn->setBounds (rectOnGrid (bounds, 36.0f, 269.0f, 32.0f, 30.0f));
        timingEditBtn->setBounds (rectOnGrid (bounds, 375.0f, 269.0f, 32.0f, 30.0f));
        leftFanHit->setBounds    (rectOnGrid (bounds, 42.0f, 125.0f, 179.0f, 138.0f));
        rightFanHit->setBounds   (rectOnGrid (bounds, 223.0f, 125.0f, 179.0f, 138.0f));
        syncBtn->setBounds       (rectOnGrid (bounds, 810.0f, 90.0f, 112.0f, 27.0f));
        leftChip->setBounds      (rectOnGrid (bounds, 443.0f, 122.0f, 234.0f, 33.0f));
        rightChip->setBounds     (rectOnGrid (bounds, 686.0f, 122.0f, 234.0f, 33.0f));
        widthBtn->setBounds      (rectOnGrid (bounds, 650.0f, 282.0f, 118.0f, 26.0f));
        duckBtn->setBounds       (rectOnGrid (bounds, 774.0f, 282.0f, 152.0f, 26.0f));

        // Lower deck controls
        characterBox.setBounds (rectOnGrid (bounds, 32.0f, 375.0f, 122.0f, 36.0f));
        modeBox.setBounds      (rectOnGrid (bounds, 182.0f, 375.0f, 122.0f, 36.0f));

        static constexpr std::array<float, 4> slotCentersX { 396.0f, 546.0f, 703.0f, 861.0f };
        for (int slot = 0; slot < 4; ++slot)
        {
            const float cx = slotCentersX[static_cast<size_t> (slot)];
            slotKnobs[static_cast<size_t> (slot)].setBounds (rectOnGrid (bounds, cx - 38.0f, 354.0f, 76.0f, 76.0f));
            slotReadouts[static_cast<size_t> (slot)]->setBounds (rectOnGrid (bounds, cx - 53.0f, 425.0f, 106.0f, 25.0f));
        }
    }
}
