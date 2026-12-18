#include "MrEqView.h"

#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../Theme.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Spectrum.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;
    namespace meq = dsp::mrEq;

    namespace
    {
        constexpr double kPi = std::numbers::pi;
        constexpr double kDegToRad = kPi / 180.0;

        juce::String utf8PlusMinus() { return juce::String::fromUTF8 ("\xC2\xB1"); }
        juce::String utf8Middot()    { return juce::String::fromUTF8 ("\xC2\xB7"); }
        juce::String utf8Delta()     { return juce::String::fromUTF8 ("\xCE\x94"); }
        juce::String utf8NegInf()    { return juce::String::fromUTF8 ("\xE2\x88\x92\xE2\x88\x9E"); }

        const char* const kShapeNames[5] = { "Bell", "Low shelf", "High shelf", "Notch", "Band pass" };
        const char* const kSlopeNames[3] = { "12 dB/oct", "24 dB/oct", "48 dB/oct" };

        [[nodiscard]] bool isCutSlot (int slot) noexcept { return slot == 0 || slot == 7; }

        [[nodiscard]] juce::Colour hairlineCol() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.19f);
        }

        [[nodiscard]] juce::Colour strokeCol() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.27f);
        }

        [[nodiscard]] juce::Colour readableAccent (juce::Colour c) noexcept
        {
            return c.interpolatedWith (colour::text, currentLook().dark ? 0.22f : 0.48f);
        }

        [[nodiscard]] juce::Colour steelCol() noexcept
        {
            return colour::band3.interpolatedWith (colour::textDim, 0.48f);
        }

        void drawDeckPanel (juce::Graphics& g, juce::Rectangle<float> r, float rad)
        {
            juce::ColourGradient grad (colour::raised.interpolatedWith (colour::text, 0.03f), r.getTopLeft(),
                                       colour::panel.interpolatedWith (colour::canvas, 0.14f), r.getBottomLeft(), false);
            grad.addColour (0.5, colour::raised);
            g.setGradientFill (grad);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hairlineCol());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.0f);
        }

        /** Draws one of the 7 filter shape glyphs centred at (cx, cy), scaled by `sc`. */
        void drawFilterGlyph (juce::Graphics& g, int shapeType, float cx, float cy, float sc, juce::Colour col, float strokeW = 1.65f)
        {
            juce::Path p;
            auto pt = [cx, cy, sc] (float x, float y) -> juce::Point<float> { return { cx + x * sc, cy + y * sc }; };
            switch (shapeType)
            {
                case 0: // Bell
                    p.startNewSubPath (pt (-8.0f, 3.0f));
                    p.quadraticTo (pt (-5.0f, 3.0f), pt (-3.0f, -1.0f));
                    p.quadraticTo (pt (0.0f, -9.0f), pt (3.0f, -1.0f));
                    p.quadraticTo (pt (5.0f, 3.0f), pt (8.0f, 3.0f));
                    break;
                case 1: // Low shelf
                    p.startNewSubPath (pt (-8.0f, -4.0f));
                    p.lineTo (pt (-4.0f, -4.0f));
                    p.cubicTo (pt (0.0f, -4.0f), pt (0.0f, 3.0f), pt (4.0f, 3.0f));
                    p.lineTo (pt (8.0f, 3.0f));
                    break;
                case 2: // High shelf
                    p.startNewSubPath (pt (-8.0f, 3.0f));
                    p.lineTo (pt (-4.0f, 3.0f));
                    p.cubicTo (pt (0.0f, 3.0f), pt (0.0f, -4.0f), pt (4.0f, -4.0f));
                    p.lineTo (pt (8.0f, -4.0f));
                    break;
                case 3: // Notch
                    p.startNewSubPath (pt (-8.0f, -4.0f));
                    p.lineTo (pt (-4.0f, -4.0f));
                    p.quadraticTo (pt (-2.0f, -4.0f), pt (0.0f, 5.0f));
                    p.quadraticTo (pt (2.0f, -4.0f), pt (4.0f, -4.0f));
                    p.lineTo (pt (8.0f, -4.0f));
                    break;
                case 4: // Band pass
                    p.startNewSubPath (pt (-8.0f, 5.0f));
                    p.lineTo (pt (-4.0f, -3.0f));
                    p.quadraticTo (pt (-3.0f, -5.0f), pt (0.0f, -5.0f));
                    p.quadraticTo (pt (3.0f, -5.0f), pt (4.0f, -3.0f));
                    p.lineTo (pt (8.0f, 5.0f));
                    break;
                case 5: // Low cut (HPF)
                    p.startNewSubPath (pt (-8.0f, 5.0f));
                    p.lineTo (pt (-4.0f, -2.0f));
                    p.quadraticTo (pt (-3.0f, -4.0f), pt (0.0f, -4.0f));
                    p.lineTo (pt (8.0f, -4.0f));
                    break;
                case 6: // High cut (LPF)
                default:
                    p.startNewSubPath (pt (-8.0f, -4.0f));
                    p.lineTo (pt (0.0f, -4.0f));
                    p.quadraticTo (pt (3.0f, -4.0f), pt (4.0f, -2.0f));
                    p.lineTo (pt (8.0f, 5.0f));
                    break;
            }
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (std::max (1.1f, strokeW * sc),
                                                   juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
        }

        struct BandInfo
        {
            int slot = 0;        // 0=LC, 1..6=bands, 7=HC
            int freqParam = -1;
            int gainParam = -1;
            int qParam = -1;
            int shape = 0;       // 0..4 band shapes, 5=LC, 6=HC
            double hz = 1000.0;
            double gainDb = 0.0;
            double q = 0.7071;
            bool on = true;
            bool dyn = false;
            double rangeDb = -3.0;
            double thrDb = -36.0;
            double attackMs = 18.0;
            double releaseMs = 190.0;
            int slopeStages = 1;
        };

        BandInfo readBandInfo (int slot, const std::array<float, meq::paramCount>& v) noexcept
        {
            BandInfo b;
            b.slot = slot;
            const bool sixBand = v[meq::pView] >= 0.5f;
            if (! sixBand)
            {
                if (slot == 0)
                {
                    b.freqParam = meq::pLowCut; b.shape = 5; b.hz = v[meq::pLowCut]; b.on = b.hz > 20.5;
                }
                else if (slot == 1)
                {
                    b.gainParam = meq::pLowGain; b.shape = 1; b.hz = 120.0; b.gainDb = v[meq::pLowGain]; b.on = true;
                }
                else if (slot == 3)
                {
                    b.freqParam = meq::pMidFreq; b.gainParam = meq::pMidGain; b.qParam = meq::pMidQ;
                    b.shape = 0; b.hz = v[meq::pMidFreq]; b.gainDb = v[meq::pMidGain]; b.q = v[meq::pMidQ]; b.on = true;
                }
                else if (slot == 6)
                {
                    b.gainParam = meq::pHighGain; b.shape = 2; b.hz = 8000.0; b.gainDb = v[meq::pHighGain]; b.on = true;
                }
                else
                {
                    b.slot = 7; b.freqParam = meq::pHighCut; b.shape = 6; b.hz = v[meq::pHighCut]; b.on = b.hz < 19900.0;
                }
                return b;
            }

            if (slot == 0 || slot == 7)
            {
                const bool hi = (slot == 7);
                b.freqParam = hi ? meq::pHc : meq::pLc;
                b.shape = hi ? 6 : 5;
                b.hz = v[static_cast<size_t> (b.freqParam)];
                b.on = v[static_cast<size_t> (hi ? meq::pHcOn : meq::pLcOn)] >= 0.5f;
                const int sl = std::clamp (static_cast<int> (std::lround (v[static_cast<size_t> (hi ? meq::pHiSlope : meq::pLoSlope)])), 0, 2);
                b.slopeStages = sl == 0 ? 1 : (sl == 1 ? 2 : 4);
                return b;
            }

            const int base = meq::bandIndex (std::clamp (slot, 1, 6), 0);
            b.freqParam = base + meq::bFreq;
            b.gainParam = base + meq::bGain;
            b.qParam    = base + meq::bQ;
            b.shape     = std::clamp (static_cast<int> (std::lround (v[static_cast<size_t> (base + meq::bType)])), 0, 4);
            b.hz        = v[static_cast<size_t> (base + meq::bFreq)];
            b.gainDb    = b.shape < 3 ? v[static_cast<size_t> (base + meq::bGain)] : 0.0;
            b.q         = v[static_cast<size_t> (base + meq::bQ)];
            b.on        = v[static_cast<size_t> (base + meq::bOn)] >= 0.5f;
            b.dyn       = b.shape < 3 && v[static_cast<size_t> (base + meq::bDyn)] >= 0.5f;
            b.rangeDb   = v[static_cast<size_t> (base + meq::bRange)];
            b.thrDb     = v[static_cast<size_t> (base + meq::bThreshold)];
            b.attackMs  = v[static_cast<size_t> (base + meq::bAttack)];
            b.releaseMs = v[static_cast<size_t> (base + meq::bRelease)];
            return b;
        }

        std::vector<int> activeSlotList (bool sixBand)
        {
            if (sixBand)
                return { 0, 1, 2, 3, 4, 5, 6, 7 };
            return { 0, 1, 3, 6, 7 };
        }

        double paramToNorm (const dsp::ParamSpec& sp, double v) noexcept
        {
            const double lo = sp.min, hi = sp.max;
            const double c = std::clamp (v, lo, hi);
            if (sp.logarithmic && lo > 0.0 && hi > lo)
                return std::log (c / lo) / std::log (hi / lo);
            return (hi > lo) ? (c - lo) / (hi - lo) : 0.0;
        }

        double normToParam (const dsp::ParamSpec& sp, double norm) noexcept
        {
            const double f = std::clamp (norm, 0.0, 1.0);
            const double lo = sp.min, hi = sp.max;
            if (sp.logarithmic && lo > 0.0 && hi > lo)
                return lo * std::pow (hi / lo, f);
            return lo + (hi - lo) * f;
        }

        juce::String shortHzLabel (double hz)
        {
            if (hz >= 1000.0)
            {
                const double k = hz / 1000.0;
                const int dec = k >= 10.0 ? 1 : (std::abs (k - std::round (k)) < 0.04 ? 0 : 2);
                auto s = juce::String (k, dec);
                if (dec == 2 && s.endsWithChar ('0'))
                    s = s.dropLastCharacters (1);
                return s + "k";
            }
            return juce::String (juce::roundToInt (hz));
        }

        void stylePillButton (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& text,
                              bool on, juce::Colour activeFill, bool highlighted, bool down, bool focused,
                              float fontSize, float rad = 6.0f, bool enabled = true)
        {
            juce::Colour bg = on ? activeFill
                                 : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
            if (! enabled)
                bg = bg.withMultipliedAlpha (0.45f);
            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);

            juce::Colour border = focused ? colour::accent : (on ? activeFill : strokeCol());
            g.setColour (border);
            g.drawRoundedRectangle (r.reduced (0.5f), rad, focused ? 1.8f : 1.0f);

            juce::Colour fg = on ? (activeFill == colour::accent ? colour::onAccent : textOnColour (activeFill))
                                 : (enabled ? colour::text : colour::textFaint);
            g.setColour (fg);
            g.setFont (font (fontSize, Weight::semibold));
            g.drawText (text, r.reduced (3.0f, 0.0f), juce::Justification::centred, true);
        }

        /** Lightweight button LookAndFeel for MrEqView buttons using dynamic properties for band accent color. */
        struct EqButtonLnf final : public juce::LookAndFeel_V4
        {
            void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override {}

            void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool highlighted, bool down) override
            {
                const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
                const float sc = std::clamp (r.getHeight() / 28.0f, 0.55f, 1.8f);
                const float rad = std::clamp (6.0f * sc, 3.0f, 10.0f);
                const bool on = b.getToggleState();
                const bool focused = b.hasKeyboardFocus (false);
                const juce::String kind = b.getProperties().getWithDefault ("eqKind", "").toString();

                juce::Colour activeCol = colour::accent;
                if (b.getProperties().contains ("eqColArg"))
                    activeCol = juce::Colour (static_cast<juce::uint32> (static_cast<int> (b.getProperties()["eqColArg"])));

                if (kind == "trace")
                {
                    const int idx = static_cast<int> (b.getProperties().getWithDefault ("traceIdx", 0));
                    if (highlighted || focused)
                    {
                        g.setColour (highlighted ? colour::controlHover.withAlpha (0.55f) : colour::control.withAlpha (0.3f));
                        g.fillRoundedRectangle (r, rad);
                        if (focused)
                        {
                            g.setColour (colour::accent);
                            g.drawRoundedRectangle (r, rad, 1.6f);
                        }
                    }
                    const float cy = r.getCentreY();
                    const float sx0 = r.getX() + 7.0f * sc;
                    if (idx == 0) // Pre dashed
                    {
                        const juce::Colour lc = on ? colour::textDim : strokeCol();
                        g.setColour (lc);
                        const float dashes[2] = { 3.0f * sc, 3.0f * sc };
                        juce::Path p;
                        p.startNewSubPath (sx0, cy);
                        p.lineTo (sx0 + 17.0f * sc, cy);
                        juce::Path dashed;
                        juce::PathStrokeType (std::max (1.2f, 1.85f * sc)).createDashedStroke (dashed, p, dashes, 2);
                        g.fillPath (dashed);
                    }
                    else if (idx == 1) // Post solid
                    {
                        g.setColour (on ? steelCol() : strokeCol());
                        g.drawLine (sx0, cy, sx0 + 17.0f * sc, cy, std::max (1.2f, 1.85f * sc));
                    }
                    else // Bands 3 dots
                    {
                        const juce::Colour cols[3] = { colour::band5, colour::band2, colour::band3 };
                        for (int k = 0; k < 3; ++k)
                        {
                            g.setColour (on ? cols[k] : strokeCol());
                            const float radDot = 2.6f * sc;
                            g.fillEllipse (sx0 + static_cast<float> (k) * 7.0f * sc - radDot, cy - radDot, radDot * 2.0f, radDot * 2.0f);
                        }
                    }
                    g.setColour (on ? colour::text : colour::textDim);
                    g.setFont (font (std::clamp (12.4f * sc, 8.5f, 17.0f), Weight::semibold));
                    g.drawText (b.getButtonText(), r.withTrimmedLeft (28.0f * sc), juce::Justification::centredLeft, true);
                    return;
                }

                if (kind == "shape")
                {
                    const int shapeId = static_cast<int> (b.getProperties().getWithDefault ("shapeId", 0));
                    g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
                    g.fillRoundedRectangle (r, rad);
                    g.setColour (focused ? colour::accent : strokeCol());
                    g.drawRoundedRectangle (r, rad, focused ? 1.8f : 1.0f);
                    drawFilterGlyph (g, shapeId, r.getX() + 15.0f * sc, r.getCentreY(), sc * 0.92f, activeCol, 1.65f);
                    g.setColour (colour::text);
                    g.setFont (font (std::clamp (11.8f * sc, 8.0f, 16.0f), Weight::semibold));
                    g.drawText (b.getButtonText(), r.withTrimmedLeft (28.0f * sc).withTrimmedRight (18.0f * sc), juce::Justification::centredLeft, true);
                    // Chevron
                    const float cx = r.getRight() - 10.0f * sc;
                    const float cy = r.getCentreY();
                    const float cw = 3.5f * sc;
                    juce::Path chev;
                    chev.startNewSubPath (cx - cw, cy - cw * 0.45f);
                    chev.lineTo (cx, cy + cw * 0.55f);
                    chev.lineTo (cx + cw, cy - cw * 0.45f);
                    g.setColour (colour::textDim);
                    g.strokePath (chev, juce::PathStrokeType (std::max (1.1f, 1.5f * sc), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    return;
                }

                if (kind == "footerText")
                {
                    if (highlighted || down || focused)
                    {
                        g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control.withAlpha (0.4f));
                        g.fillRoundedRectangle (r, rad);
                        if (focused)
                        {
                            g.setColour (colour::accent);
                            g.drawRoundedRectangle (r, rad, 1.6f);
                        }
                    }
                    const bool en = b.isEnabled();
                    const int iconId = static_cast<int> (b.getProperties().getWithDefault ("footerIcon", -1));
                    auto textRect = r.reduced (4.0f * sc, 0.0f);
                    if (iconId >= 0)
                    {
                        const float isz = std::clamp (14.5f * sc, 9.0f, 20.0f);
                        const auto ibox = textRect.removeFromLeft (isz + 5.0f * sc).withSizeKeepingCentre (isz, isz);
                        tabler::draw (g, static_cast<tabler::Icon> (iconId), ibox, en ? colour::textDim : colour::textFaint, 1.65f);
                    }
                    g.setColour (en ? colour::text : colour::textFaint);
                    g.setFont (font (std::clamp (12.6f * sc, 8.5f, 17.0f), Weight::medium));
                    g.drawText (b.getButtonText(), textRect, iconId >= 0 ? juce::Justification::centredLeft : juce::Justification::centred, true);
                    return;
                }

                if (kind == "footerIcon")
                {
                    if (highlighted || down || focused)
                    {
                        g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control.withAlpha (0.4f));
                        g.fillRoundedRectangle (r, rad);
                        if (focused)
                        {
                            g.setColour (colour::accent);
                            g.drawRoundedRectangle (r, rad, 1.6f);
                        }
                    }
                    const int iconId = static_cast<int> (b.getProperties().getWithDefault ("footerIcon", static_cast<int> (tabler::Icon::undo)));
                    const float isz = std::clamp (16.0f * sc, 10.0f, 22.0f);
                    tabler::draw (g, static_cast<tabler::Icon> (iconId), r.withSizeKeepingCentre (isz, isz),
                                  b.isEnabled() ? colour::text : colour::textFaint, 1.65f);
                    return;
                }

                // Default pill button (Classic, 6 Band, Span, Hold, On, Solo, Slopes, Dynamic)
                stylePillButton (g, r, b.getButtonText(), on, activeCol, highlighted, down, focused,
                                 std::clamp (12.4f * sc, 8.5f, 17.5f), rad, b.isEnabled());
            }
        };

        EqButtonLnf& sharedButtonLnf()
        {
            static EqButtonLnf lnf;
            return lnf;
        }
    }

    // ========================================================================= EqDialControl
    struct MrEqView::EqDialControl final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit EqDialControl (MrEqView& v) : owner (v)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        }

        void configure (int pIndex, juce::Colour accentCol, bool activeVisual)
        {
            paramIdx = pIndex;
            ringCol = accentCol;
            visualActive = activeVisual;
            setVisible (paramIdx >= 0);
            if (paramIdx >= 0)
            {
                const auto& sp = dsp::paramSpecs (dsp::EffectType::eq)[static_cast<size_t> (paramIdx)];
                const float val = owner.readParam (paramIdx);
                const auto txt = MrEqView::formatParamValue (paramIdx, val);
                setTitle (juce::String (sp.name) + " " + txt);
                setTooltip (juce::String (sp.name) + ": " + txt + " (drag vertical, Shift fine, double-click reset, click value to type)");
            }
            repaint();
        }

        [[nodiscard]] int boundParamIndex() const noexcept { return paramIdx; }

        void paint (juce::Graphics& g) override
        {
            if (paramIdx < 0)
                return;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::eq)[static_cast<size_t> (paramIdx)];
            const float val = owner.readParam (paramIdx);
            const double norm = paramToNorm (sp, val);

            const auto b = getLocalBounds().toFloat();
            const float sc = std::min (b.getWidth() / 84.0f, b.getHeight() / 112.0f);
            const float cx = b.getCentreX();
            const float cy = b.getY() + 54.0f * sc;
            const float r  = 25.5f * sc;
            const bool compact = owner.currentScale() < 0.70f;

            // Label above
            const juce::String shortLabel = shortParamName (paramIdx);
            g.setColour (visualActive ? colour::text : colour::textDim);
            g.setFont (font (std::clamp (12.0f * sc, 8.0f, 16.5f), Weight::semibold));
            g.drawText (shortLabel,
                        juce::Rectangle<float> (b.getX(), b.getY() + 2.0f * sc, b.getWidth(), 18.0f * sc),
                        juce::Justification::centred, true);

            // Outer shadow & recess
            g.setColour (colour::canvas.withAlpha (0.55f));
            g.fillEllipse (cx - (r + 3.0f * sc), cy - (r + 3.0f * sc) + 2.5f * sc, (r + 3.0f * sc) * 2.0f, (r + 3.0f * sc) * 2.0f);
            g.setColour (colour::canvas);
            g.fillEllipse (cx - (r + 1.5f * sc), cy - (r + 1.5f * sc), (r + 1.5f * sc) * 2.0f, (r + 1.5f * sc) * 2.0f);

            // 21 radial ticks (-139 .. +139 deg from 12 o'clock)
            constexpr int ticks = 20;
            for (int t = 0; t <= ticks; ++t)
            {
                const bool major = (t % 5 == 0);
                if (! major && compact && (t % 2 != 0))
                    continue;
                const double deg = -139.0 + 278.0 * static_cast<double> (t) / static_cast<double> (ticks);
                const double radA = deg * kDegToRad;
                const float sinA = static_cast<float> (std::sin (radA));
                const float cosA = static_cast<float> (std::cos (radA));
                const float r0 = r + 3.0f * sc;
                const float r1 = r + (major ? 6.0f : 5.0f) * sc;
                g.setColour (major ? colour::textDim : strokeCol());
                g.drawLine (cx + r0 * sinA, cy - r0 * cosA, cx + r1 * sinA, cy - r1 * cosA,
                            std::max (0.9f, (major ? 1.6f : 1.1f) * sc));
            }

            // Track arc
            const float startRad = static_cast<float> (-139.0 * kDegToRad);
            const float endRad   = static_cast<float> ( 139.0 * kDegToRad);
            const float valRad   = static_cast<float> ((-139.0 + 278.0 * norm) * kDegToRad);
            const bool bipolar   = (sp.min < 0.0f && sp.max > 0.0f);
            const float zeroRad  = bipolar ? 0.0f : startRad;

            juce::Path trackArc;
            trackArc.addCentredArc (cx, cy, r, r, 0.0f, startRad, endRad, true);
            g.setColour (strokeCol());
            g.strokePath (trackArc, juce::PathStrokeType (std::max (2.2f, 4.4f * sc),
                                                          juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // Active colored arc + subtle halo
            const juce::Colour col = visualActive ? ringCol : colour::textDim;
            if (std::abs (valRad - zeroRad) > 0.005f)
            {
                juce::Path activeArc;
                activeArc.addCentredArc (cx, cy, r, r, 0.0f, std::min (zeroRad, valRad), std::max (zeroRad, valRad), true);
                g.setColour (col.withAlpha (0.18f));
                g.strokePath (activeArc, juce::PathStrokeType (std::max (4.0f, 8.5f * sc),
                                                               juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setColour (col);
                g.strokePath (activeArc, juce::PathStrokeType (std::max (2.4f, 4.7f * sc),
                                                               juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Concentric bevelled dial cap
            const float rOuter = r - 3.2f * sc;
            juce::ColourGradient outerGrad (colour::controlHover.interpolatedWith (colour::text, 0.25f), cx, cy - rOuter,
                                            colour::canvas, cx, cy + rOuter, false);
            g.setGradientFill (outerGrad);
            g.fillEllipse (cx - rOuter, cy - rOuter, rOuter * 2.0f, rOuter * 2.0f);

            const float rInner = r - 5.5f * sc;
            juce::ColourGradient faceGrad (colour::controlHover.interpolatedWith (colour::text, 0.14f), cx - rInner * 0.2f, cy - rInner * 0.45f,
                                           colour::panel.interpolatedWith (colour::canvas, 0.45f), cx + rInner, cy + rInner, true);
            g.setGradientFill (faceGrad);
            g.fillEllipse (cx - rInner, cy - rInner, rInner * 2.0f, rInner * 2.0f);
            g.setColour (hairlineCol());
            g.drawEllipse (cx - rInner, cy - rInner, rInner * 2.0f, rInner * 2.0f, 0.9f);

            // Pointer line + endpoint dot
            const float sinV = static_cast<float> (std::sin (valRad));
            const float cosV = static_cast<float> (std::cos (valRad));
            g.setColour (colour::text);
            g.drawLine (cx + (r - 12.0f * sc) * sinV, cy - (r - 12.0f * sc) * cosV,
                        cx + (r - 4.0f * sc) * sinV,  cy - (r - 4.0f * sc) * cosV,
                        std::max (1.8f, 3.2f * sc));
            const float dotR = std::max (2.0f, 3.5f * sc);
            const float dx = cx + r * sinV;
            const float dy = cy - r * cosV;
            g.setColour (col);
            g.fillEllipse (dx - dotR, dy - dotR, dotR * 2.0f, dotR * 2.0f);
            g.setColour (colour::canvas);
            g.drawEllipse (dx - dotR, dy - dotR, dotR * 2.0f, dotR * 2.0f, 1.0f);

            // Hover / focus ring
            if (hasKeyboardFocus (false) || hoveringDial)
            {
                g.setColour (hasKeyboardFocus (false) ? colour::accent : col.withAlpha (0.55f));
                g.drawEllipse (cx - (r + 2.0f * sc), cy - (r + 2.0f * sc), (r + 2.0f * sc) * 2.0f, (r + 2.0f * sc) * 2.0f,
                               hasKeyboardFocus (false) ? 2.0f : 1.2f);
            }

            // Clickable monospace readout below
            const auto valRect = valueRectF();
            if (hoveringValue)
            {
                g.setColour (colour::controlHover.withAlpha (0.6f));
                g.fillRoundedRectangle (valRect, 4.0f * sc);
            }
            g.setColour (readableAccent (col));
            g.setFont (monoFont (std::clamp (12.2f * sc, 8.2f, 16.5f)));
            g.drawText (MrEqView::formatParamValue (paramIdx, val), valRect, juce::Justification::centred, true);
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const bool overVal = valueRectF().contains (e.position);
            const bool overDial = ! overVal;
            if (overVal != hoveringValue || overDial != hoveringDial)
            {
                hoveringValue = overVal;
                hoveringDial = overDial;
                setMouseCursor (overVal ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::UpDownResizeCursor);
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hoveringValue = false;
            hoveringDial = false;
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (paramIdx < 0 || ! e.mods.isLeftButtonDown())
                return;
            grabKeyboardFocus();
            if (valueRectF().contains (e.position))
            {
                const auto& sp = dsp::paramSpecs (dsp::EffectType::eq)[static_cast<size_t> (paramIdx)];
                owner.openValueEditor ({ paramIdx }, sp.name);
                return;
            }
            dragging = true;
            dragMoved = false;
            dragStartY = e.position.y;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::eq)[static_cast<size_t> (paramIdx)];
            dragStartNorm = paramToNorm (sp, owner.readParam (paramIdx));
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging || paramIdx < 0)
                return;
            const float dy = dragStartY - e.position.y;
            if (! dragMoved && std::abs (dy) < 2.0f)
                return;
            if (! dragMoved)
            {
                dragMoved = true;
                owner.beginParamGesture (paramIdx);
            }
            const float sc = std::max (0.5f, owner.currentScale());
            const double sens = (e.mods.isShiftDown() ? 1280.0 : 162.0) * static_cast<double> (sc);
            const auto& sp = dsp::paramSpecs (dsp::EffectType::eq)[static_cast<size_t> (paramIdx)];
            const float next = static_cast<float> (normToParam (sp, std::clamp (dragStartNorm + static_cast<double> (dy) / sens, 0.0, 1.0)));
            owner.updateParamGesture (paramIdx, next);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging && dragMoved && paramIdx >= 0)
                owner.endParamGesture (paramIdx);
            dragging = false;
            dragMoved = false;
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (paramIdx < 0 || valueRectF().contains (e.position))
                return;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::eq)[static_cast<size_t> (paramIdx)];
            owner.setParamValue (paramIdx, sp.defaultValue, true, true);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (paramIdx < 0 || std::abs (wheel.deltaY) < 1.0e-4f)
                return;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::eq)[static_cast<size_t> (paramIdx)];
            const double step = (e.mods.isShiftDown() ? 0.005 : 0.025) * (wheel.deltaY > 0.0f ? 1.0 : -1.0);
            const double nextNorm = std::clamp (paramToNorm (sp, owner.readParam (paramIdx)) + step, 0.0, 1.0);
            owner.setParamValue (paramIdx, static_cast<float> (normToParam (sp, nextNorm)), true, true);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (paramIdx < 0)
                return false;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::eq)[static_cast<size_t> (paramIdx)];
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.openValueEditor ({ paramIdx }, sp.name);
                return true;
            }
            const bool fine = k.getModifiers().isShiftDown();
            const double curN = paramToNorm (sp, owner.readParam (paramIdx));
            const double delta = fine ? 0.004 : 0.02;
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                owner.setParamValue (paramIdx, static_cast<float> (normToParam (sp, curN + delta)), true, true);
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.setParamValue (paramIdx, static_cast<float> (normToParam (sp, curN - delta)), true, true);
                return true;
            }
            if (k == juce::KeyPress::pageUpKey)
            {
                owner.setParamValue (paramIdx, static_cast<float> (normToParam (sp, curN + delta * 5.0)), true, true);
                return true;
            }
            if (k == juce::KeyPress::pageDownKey)
            {
                owner.setParamValue (paramIdx, static_cast<float> (normToParam (sp, curN - delta * 5.0)), true, true);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.setParamValue (paramIdx, sp.min, true, true);
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                owner.setParamValue (paramIdx, sp.max, true, true);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

    private:
        [[nodiscard]] juce::Rectangle<float> valueRectF() const noexcept
        {
            const auto b = getLocalBounds().toFloat();
            const float h = std::max (14.0f, b.getHeight() * 0.21f);
            return { b.getX() + 1.0f, b.getBottom() - h, b.getWidth() - 2.0f, h };
        }

        [[nodiscard]] static juce::String shortParamName (int idx)
        {
            if (idx >= meq::bandParamBase)
            {
                const int off = (idx - meq::bandParamBase) % meq::paramsPerBand;
                switch (off)
                {
                    case meq::bFreq:      return "Frequency";
                    case meq::bGain:      return "Gain";
                    case meq::bQ:         return "Q";
                    case meq::bRange:     return "Range";
                    case meq::bThreshold: return "Threshold";
                    case meq::bAttack:    return "Attack";
                    case meq::bRelease:   return "Release";
                    default: break;
                }
            }
            if (idx == meq::pLc) return "Frequency";
            if (idx == meq::pHc) return "Frequency";
            return dsp::paramSpecs (dsp::EffectType::eq)[static_cast<size_t> (idx)].name;
        }

        MrEqView& owner;
        int paramIdx = -1;
        juce::Colour ringCol { colour::accent };
        bool visualActive = true;
        bool hoveringDial = false;
        bool hoveringValue = false;
        bool dragging = false;
        bool dragMoved = false;
        float dragStartY = 0.0f;
        double dragStartNorm = 0.0;
    };

    // ========================================================================= EqGraphComponent
    struct MrEqView::EqGraphComponent final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit EqGraphComponent (MrEqView& v) : owner (v)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Mr EQ frequency response and dynamic analyzer");
            setTooltip ("Drag numbered nodes for frequency and gain, scroll for Q, drag hollow dots for Dynamic Range, double-click for numeric entry.");
        }

        [[nodiscard]] juce::Rectangle<float> plotRectF() const noexcept
        {
            // Maps logical graph box (x=22..895, y=118..399) to plot area (x=60..852, y=128..380)
            const float sx = static_cast<float> (getWidth()) / 924.0f;
            const float sy = static_cast<float> (getHeight()) / 281.0f;
            return { 38.0f * sx, 10.0f * sy, 792.0f * sx, 252.0f * sy };
        }

        [[nodiscard]] juce::Rectangle<float> plotFrameF() const noexcept
        {
            const float sx = static_cast<float> (getWidth()) / 924.0f;
            const float sy = static_cast<float> (getHeight()) / 281.0f;
            return { 0.0f, 0.0f, 873.0f * sx, 281.0f * sy };
        }

        [[nodiscard]] float freqToX (double hz) const noexcept
        {
            const auto p = plotRectF();
            const double norm = std::log10 (std::clamp (hz, 20.0, 20000.0) / 20.0) / 3.0;
            return p.getX() + static_cast<float> (norm) * p.getWidth();
        }

        [[nodiscard]] double xToFreq (float x) const noexcept
        {
            const auto p = plotRectF();
            const double norm = std::clamp (static_cast<double> ((x - p.getX()) / std::max (1.0f, p.getWidth())), 0.0, 1.0);
            return 20.0 * std::pow (1000.0, norm);
        }

        [[nodiscard]] float gainToY (double db) const noexcept
        {
            const auto p = plotRectF();
            const double span = static_cast<double> (owner.graphSpan);
            const double clamped = std::clamp (db / span, -1.0, 1.0);
            return p.getCentreY() - static_cast<float> (clamped) * (p.getHeight() * 0.5f);
        }

        [[nodiscard]] double yToGain (float y) const noexcept
        {
            const auto p = plotRectF();
            const double span = static_cast<double> (owner.graphSpan);
            return span * static_cast<double> ((p.getCentreY() - y) / std::max (1.0f, p.getHeight() * 0.5f));
        }

        [[nodiscard]] float dbfsToY (double dbfs) const noexcept
        {
            const auto p = plotRectF();
            const double norm = std::clamp (1.0 + dbfs / 72.0, 0.0, 1.0);
            return p.getBottom() - static_cast<float> (norm) * p.getHeight();
        }

        void paint (juce::Graphics& g) override
        {
            const float sx = static_cast<float> (getWidth()) / 924.0f;
            const float sy = static_cast<float> (getHeight()) / 281.0f;
            const float s  = std::min (sx, sy);

            const auto frame = plotFrameF();
            const auto plot  = plotRectF();
            const float zeroY = plot.getCentreY();

            // Plot recess background
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (frame, 7.0f * s);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : hairlineCol());
            g.drawRoundedRectangle (frame.reduced (0.5f), 7.0f * s, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            // Vertical log frequency grid
            static constexpr double kGridFreqs[] = {
                20, 30, 40, 50, 60, 80, 100, 150, 200, 300, 400, 500, 600, 800,
                1000, 1500, 2000, 3000, 4000, 5000, 6000, 8000, 10000, 15000, 20000
            };
            auto isMajorFreq = [] (double f) noexcept
            {
                return f == 20.0 || f == 50.0 || f == 100.0 || f == 200.0 || f == 500.0
                    || f == 1000.0 || f == 2000.0 || f == 5000.0 || f == 10000.0 || f == 20000.0;
            };
            g.setFont (font (std::clamp (10.8f * s, 7.5f, 15.0f), Weight::medium));
            for (double f : kGridFreqs)
            {
                const float x = freqToX (f);
                const bool maj = isMajorFreq (f);
                g.setColour (colour::canvas.interpolatedWith (colour::text, maj ? 0.145f : 0.055f));
                g.drawLine (x, plot.getY(), x, plot.getBottom(), 1.0f);
                if (maj)
                {
                    g.setColour (colour::textDim);
                    g.drawText (shortHzLabel (f),
                                juce::Rectangle<float> (x - 18.0f * sx, plot.getBottom() + 2.0f * sy, 36.0f * sx, 14.0f * sy),
                                juce::Justification::centred, false);
                }
            }

            // Horizontal gain & dBFS grid
            g.setFont (font (std::clamp (10.3f * s, 7.2f, 14.0f), Weight::medium));
            for (int j = -3; j <= 3; ++j)
            {
                const double db = static_cast<double> (j * owner.graphSpan) / 3.0;
                const float y = gainToY (db);
                g.setColour (colour::canvas.interpolatedWith (colour::text, j == 0 ? 0.38f : 0.12f));
                g.drawLine (plot.getX(), y, plot.getRight(), y, j == 0 ? 1.2f : 1.0f);

                g.setColour (colour::textDim);
                const juce::String gainLbl = (j > 0 ? "+" : "") + juce::String (juce::roundToInt (db));
                g.drawText (gainLbl, juce::Rectangle<float> (2.0f * sx, y - 6.5f * sy, 30.0f * sx, 13.0f * sy),
                            juce::Justification::centredRight, false);

                const int dbfsLbl = 12 * (j - 3);
                g.drawText (juce::String (dbfsLbl),
                            juce::Rectangle<float> (plot.getRight() + 3.0f * sx, y - 6.5f * sy, 34.0f * sx, 13.0f * sy),
                            juce::Justification::centredRight, false);
            }

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (9.8f * s, 7.0f, 13.5f), Weight::medium));
            g.drawText ("dB", juce::Rectangle<float> (6.0f * sx, plot.getBottom() + 2.0f * sy, 26.0f * sx, 14.0f * sy),
                        juce::Justification::centredLeft, false);
            g.drawText ("dBFS", juce::Rectangle<float> (plot.getRight() + 2.0f * sx, plot.getBottom() + 2.0f * sy, 36.0f * sx, 14.0f * sy),
                        juce::Justification::centredRight, false);

            // Clipped plot contents: Pre/Post FFT spectra, individual band fills, dynamic range limits, composite curves
            {
                juce::Graphics::ScopedSaveState clipState (g);
                g.reduceClipRegion (plot.toNearestInt());

                const auto& preSpec  = owner.holdActive ? owner.heldPreSpecDb  : owner.preSpecDb;
                const auto& postSpec = owner.holdActive ? owner.heldPostSpecDb : owner.postSpecDb;

                auto buildSpecPath = [&] (const std::array<float, kSpecPoints>& arr, bool closeBottom) -> juce::Path
                {
                    juce::Path p;
                    for (int i = 0; i < kSpecPoints; ++i)
                    {
                        const float x = plot.getX() + plot.getWidth() * static_cast<float> (i) / static_cast<float> (kSpecPoints - 1);
                        const float y = dbfsToY (arr[static_cast<size_t> (i)]);
                        if (i == 0) p.startNewSubPath (x, y);
                        else        p.lineTo (x, y);
                    }
                    if (closeBottom)
                    {
                        p.lineTo (plot.getRight(), plot.getBottom());
                        p.lineTo (plot.getX(), plot.getBottom());
                        p.closeSubPath();
                    }
                    return p;
                };

                if (owner.histHasData && owner.showPre)
                {
                    const auto prePath = buildSpecPath (preSpec, false);
                    juce::Path dashed;
                    const float dashes[2] = { 3.0f * s, 3.0f * s };
                    juce::PathStrokeType (std::max (0.9f, 1.15f * s)).createDashedStroke (dashed, prePath, dashes, 2);
                    g.setColour (colour::textDim.withAlpha (0.58f));
                    g.fillPath (dashed);
                }
                if (owner.histHasData && owner.showPost)
                {
                    const auto fillP = buildSpecPath (postSpec, true);
                    const auto lineP = buildSpecPath (postSpec, false);
                    juce::ColourGradient fftGrad (steelCol().withAlpha (0.40f), plot.getTopLeft(),
                                                  steelCol().withAlpha (0.03f), plot.getBottomLeft(), false);
                    fftGrad.addColour (0.55, steelCol().withAlpha (0.16f));
                    g.setGradientFill (fftGrad);
                    g.fillPath (fillP);
                    g.setColour (steelCol().withAlpha (0.80f));
                    g.strokePath (lineP, juce::PathStrokeType (std::max (1.0f, 1.25f * s)));
                }

                // Frequency evaluation grid (199 points across 20 Hz..20 kHz)
                constexpr int kCurvePts = 199;
                std::array<double, kCurvePts> evalHz {};
                std::array<float, kCurvePts> evalX {};
                for (int i = 0; i < kCurvePts; ++i)
                {
                    const double t = static_cast<double> (i) / static_cast<double> (kCurvePts - 1);
                    evalHz[static_cast<size_t> (i)] = 20.0 * std::pow (1000.0, t);
                    evalX[static_cast<size_t> (i)] = plot.getX() + static_cast<float> (t) * plot.getWidth();
                }

                const auto& v = owner.cachedParams;
                const bool sixBand = v[meq::pView] >= 0.5f;
                const bool active = ! owner.hostBypassed;
                const auto slots = activeSlotList (sixBand);

                bool anyDynamicMovement = false;
                for (int b = 0; b < meq::bandCount; ++b)
                {
                    const auto bi = readBandInfo (b + 1, v);
                    if (sixBand && bi.on && bi.dyn && std::abs (owner.liveBandDeltaDb[static_cast<size_t> (b)]) > 0.05f)
                        anyDynamicMovement = true;
                }

                // Individual band curves, fills, and dynamic range limit shading
                if (owner.showBands)
                {
                    for (int slot : slots)
                    {
                        const auto bi = readBandInfo (slot, v);
                        if (! bi.on)
                            continue;
                        const juce::Colour col = owner.bandColour (slot);
                        const bool isSelected = sixBand && (slot == owner.selectedSlot);

                        juce::Path curveP, fillP;
                        bool nonFlat = false;
                        std::array<float, kCurvePts> baseYs {};
                        for (int i = 0; i < kCurvePts; ++i)
                        {
                            const double db = meq::computeSingleBandMagnitudeDb (static_cast<meq::Shape> (bi.shape),
                                                                                 bi.hz, bi.q, bi.gainDb, bi.slopeStages,
                                                                                 evalHz[static_cast<size_t> (i)], owner.activeSampleRate);
                            if (std::abs (db) > 0.02)
                                nonFlat = true;
                            const float py = gainToY (db);
                            baseYs[static_cast<size_t> (i)] = py;
                            if (i == 0)
                            {
                                curveP.startNewSubPath (evalX[0], py);
                                fillP.startNewSubPath (evalX[0], zeroY);
                                fillP.lineTo (evalX[0], py);
                            }
                            else
                            {
                                curveP.lineTo (evalX[static_cast<size_t> (i)], py);
                                fillP.lineTo (evalX[static_cast<size_t> (i)], py);
                            }
                        }
                        if (nonFlat)
                        {
                            fillP.lineTo (evalX[kCurvePts - 1], zeroY);
                            fillP.closeSubPath();
                            const bool isCutOrNeg = bi.gainDb < 0.0 || bi.shape >= 3;
                            const float topA = isSelected ? 0.42f : 0.30f;
                            const float botA = 0.05f;
                            juce::ColourGradient fillGrad (col.withAlpha (isCutOrNeg ? botA : topA), plot.getTopLeft(),
                                                           col.withAlpha (isCutOrNeg ? topA : botA), plot.getBottomLeft(), false);
                            g.setGradientFill (fillGrad);
                            g.fillPath (fillP);

                            g.setColour (col.withAlpha (0.85f));
                            g.strokePath (curveP, juce::PathStrokeType (std::max (1.0f, 1.35f * s)));
                        }

                        // Dynamic full-range limit shading & dashed envelope
                        if (sixBand && bi.dyn && bi.shape < 3)
                        {
                            juce::Path limitP, spanFill;
                            for (int i = 0; i < kCurvePts; ++i)
                            {
                                const double ldb = meq::computeSingleBandMagnitudeDb (static_cast<meq::Shape> (bi.shape),
                                                                                      bi.hz, bi.q, bi.gainDb + bi.rangeDb, 1,
                                                                                      evalHz[static_cast<size_t> (i)], owner.activeSampleRate);
                                const float ly = gainToY (ldb);
                                if (i == 0)
                                {
                                    limitP.startNewSubPath (evalX[0], ly);
                                    spanFill.startNewSubPath (evalX[0], baseYs[0]);
                                }
                                else
                                {
                                    limitP.lineTo (evalX[static_cast<size_t> (i)], ly);
                                    spanFill.lineTo (evalX[static_cast<size_t> (i)], baseYs[static_cast<size_t> (i)]);
                                }
                            }
                            for (int i = kCurvePts - 1; i >= 0; --i)
                            {
                                const double ldb = meq::computeSingleBandMagnitudeDb (static_cast<meq::Shape> (bi.shape),
                                                                                      bi.hz, bi.q, bi.gainDb + bi.rangeDb, 1,
                                                                                      evalHz[static_cast<size_t> (i)], owner.activeSampleRate);
                                spanFill.lineTo (evalX[static_cast<size_t> (i)], gainToY (ldb));
                            }
                            spanFill.closeSubPath();
                            g.setColour (col.withAlpha (0.18f));
                            g.fillPath (spanFill);

                            juce::Path dashedLim;
                            const float dashes[2] = { 3.0f * s, 4.0f * s };
                            juce::PathStrokeType (std::max (1.0f, 1.25f * s)).createDashedStroke (dashedLim, limitP, dashes, 2);
                            g.setColour (col.withAlpha (0.90f));
                            g.fillPath (dashedLim);
                        }
                    }
                }

                // Dashed base composite response when dynamic gain is actively moving
                if (active && anyDynamicMovement && ! owner.soloActive)
                {
                    juce::Path baseComp;
                    for (int i = 0; i < kCurvePts; ++i)
                    {
                        const double db = meq::computeCompositeMagnitudeDb (v, owner.liveBandDeltaDb, evalHz[static_cast<size_t> (i)],
                                                                            owner.activeSampleRate, false, false, 1000.0f, 1.0f);
                        const float py = gainToY (db);
                        if (i == 0) baseComp.startNewSubPath (evalX[0], py);
                        else        baseComp.lineTo (evalX[static_cast<size_t> (i)], py);
                    }
                    juce::Path dashedBase;
                    const float dashes[2] = { 4.0f * s, 4.0f * s };
                    juce::PathStrokeType (std::max (1.1f, 1.5f * s)).createDashedStroke (dashedBase, baseComp, dashes, 2);
                    g.setColour (colour::text.withAlpha (0.68f));
                    g.fillPath (dashedBase);
                }

                // Solid live composite response (or Solo band-pass, or flat unity in Bypass)
                juce::Path totalPath;
                const auto selInfo = readBandInfo (sixBand ? owner.selectedSlot : 3, v);
                if (! active)
                {
                    totalPath.startNewSubPath (plot.getX(), zeroY);
                    totalPath.lineTo (plot.getRight(), zeroY);
                }
                else
                {
                    for (int i = 0; i < kCurvePts; ++i)
                    {
                        const double db = meq::computeCompositeMagnitudeDb (v, owner.liveBandDeltaDb, evalHz[static_cast<size_t> (i)],
                                                                            owner.activeSampleRate, true, owner.soloActive,
                                                                            static_cast<float> (selInfo.hz),
                                                                            static_cast<float> (selInfo.q));
                        const float py = gainToY (db);
                        if (i == 0) totalPath.startNewSubPath (evalX[0], py);
                        else        totalPath.lineTo (evalX[static_cast<size_t> (i)], py);
                    }
                }

                // Dark halo behind composite stroke for legibility against spectrum
                g.setColour (colour::canvas.withAlpha (0.65f));
                g.strokePath (totalPath, juce::PathStrokeType (std::max (3.0f, 5.0f * s),
                                                               juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                if (active && ! owner.soloActive && sixBand && owner.showBands)
                {
                    juce::ColourGradient sweep (owner.bandColour (1), plot.getX(), 0.0f,
                                                owner.bandColour (6), plot.getRight(), 0.0f, false);
                    sweep.addColour (0.32, owner.bandColour (2));
                    sweep.addColour (0.47, owner.bandColour (3));
                    sweep.addColour (0.64, owner.bandColour (4));
                    sweep.addColour (0.79, owner.bandColour (5));
                    g.setGradientFill (sweep);
                }
                else
                {
                    g.setColour (active ? colour::text : colour::textDim);
                }
                g.strokePath (totalPath, juce::PathStrokeType (std::max (1.8f, 2.9f * s),
                                                               juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

                // Hover crosshair + live frequency/dB tooltip pill
                if (hoverPos.has_value() && dragMode == DragMode::none)
                {
                    const float hx = hoverPos->x;
                    const float hy = hoverPos->y;
                    juce::Path cross;
                    cross.startNewSubPath (hx, plot.getY());
                    cross.lineTo (hx, plot.getBottom());
                    juce::Path dashedCross;
                    const float cd[2] = { 3.0f * s, 3.0f * s };
                    juce::PathStrokeType (1.0f).createDashedStroke (dashedCross, cross, cd, 2);
                    g.setColour (colour::textDim.withAlpha (0.65f));
                    g.fillPath (dashedCross);

                    const juce::String tip = MrEqView::formatFrequency (xToFreq (hx)) + "  " + utf8Middot() + "  " + MrEqView::formatDb (yToGain (hy));
                    const auto tf = monoFont (std::clamp (11.2f * s, 8.0f, 15.0f));
                    const float tw = juce::GlyphArrangement::getStringWidth (tf, tip) + 14.0f * s;
                    const float th = 22.0f * s;
                    const float tx = (hx < plot.getX() + plot.getWidth() * 0.78f) ? (hx + 8.0f * s) : (hx - tw - 8.0f * s);
                    const float ty = (hy < plot.getY() + 56.0f * s) ? (plot.getBottom() - th - 6.0f * s) : (plot.getY() + 6.0f * s);
                    const juce::Rectangle<float> pill (tx, ty, tw, th);
                    g.setColour (colour::raised.withAlpha (0.94f));
                    g.fillRoundedRectangle (pill, 5.0f * s);
                    g.setColour (colour::lineStrong);
                    g.drawRoundedRectangle (pill, 5.0f * s, 1.0f);
                    g.setColour (colour::text);
                    g.setFont (tf);
                    g.drawText (tip, pill, juce::Justification::centred, false);
                }
            }

            // Draggable nodes & hollow dynamic range handles (drawn non-selected first, selected on top)
            const auto& v = owner.cachedParams;
            const bool sixBand = v[meq::pView] >= 0.5f;
            auto drawOrder = activeSlotList (sixBand);
            std::stable_sort (drawOrder.begin(), drawOrder.end(), [&] (int a, int b)
            {
                return (a == owner.selectedSlot ? 1 : 0) < (b == owner.selectedSlot ? 1 : 0);
            });

            for (int slot : drawOrder)
            {
                const auto bi = readBandInfo (slot, v);
                const float nx = freqToX (bi.hz);
                const float ny = gainToY (bi.gainDb);
                const juce::Colour col = bi.on ? owner.bandColour (slot) : colour::textDim;
                const bool chosen = sixBand && (slot == owner.selectedSlot);

                // Hollow dynamic range dot + stem
                if (sixBand && bi.on && bi.dyn && bi.shape < 3 && owner.showBands)
                {
                    const float ty = gainToY (bi.gainDb + bi.rangeDb);
                    if (std::abs (ny - ty) > 16.0f * s)
                    {
                        g.setColour (col);
                        g.drawLine (nx, ny, nx, ty, std::max (1.1f, 1.4f * s));
                        const float rr = (chosen ? 4.6f : 3.4f) * s;
                        g.setColour (colour::canvas);
                        g.fillEllipse (nx - rr, ty - rr, rr * 2.0f, rr * 2.0f);
                        g.setColour (col);
                        g.drawEllipse (nx - rr, ty - rr, rr * 2.0f, rr * 2.0f, std::max (1.3f, 1.7f * s));
                    }
                }

                // Selected outer glow + ring
                if (chosen)
                {
                    const float rGlow = 17.0f * s;
                    g.setColour (col.withAlpha (0.16f));
                    g.fillEllipse (nx - rGlow, ny - rGlow, rGlow * 2.0f, rGlow * 2.0f);
                    const float rRing = 14.1f * s;
                    g.setColour (col);
                    g.drawEllipse (nx - rRing, ny - rRing, rRing * 2.0f, rRing * 2.0f, std::max (1.1f, 1.35f * s));
                }

                // Node circle
                const float nr = 10.9f * s;
                const juce::Colour nodeFill = chosen ? col : colour::canvas.interpolatedWith (col, bi.on ? 0.17f : 0.04f);
                g.setColour (nodeFill);
                g.fillEllipse (nx - nr, ny - nr, nr * 2.0f, nr * 2.0f);
                g.setColour (col);
                g.drawEllipse (nx - nr, ny - nr, nr * 2.0f, nr * 2.0f, std::max (1.2f, 1.65f * s));

                const juce::Colour ink = chosen ? textOnColour (col) : col;
                if (isCutSlot (slot))
                {
                    drawFilterGlyph (g, bi.shape, nx, ny, s * 0.85f, ink, 1.65f);
                }
                else
                {
                    const juce::String lbl = sixBand ? juce::String (slot)
                                                     : (slot == 1 ? "L" : slot == 3 ? "M" : "H");
                    g.setColour (ink);
                    g.setFont (font (std::clamp (12.4f * s, 8.5f, 17.0f), Weight::semibold));
                    g.drawText (lbl, juce::Rectangle<float> (nx - nr, ny - nr, nr * 2.0f, nr * 2.0f),
                                juce::Justification::centred, false);
                }
            }

            // Right-edge stereo L/R post-trim output meters (x=905 -> local 883, x=922 -> local 900, y=10..262)
            const float peaksDb[2] = { owner.meterPeakDbL, owner.meterPeakDbR };
            const char* chLabels[2] = { "L", "R" };
            for (int c = 0; c < 2; ++c)
            {
                const float mx = (883.0f + static_cast<float> (c) * 17.0f) * sx;
                const float mw = 11.0f * sx;
                const juce::Rectangle<float> bar (mx, plot.getY(), mw, plot.getHeight());

                g.setColour (colour::meterTrack);
                g.fillRoundedRectangle (bar, 2.0f * s);

                const double norm = std::clamp (1.0 + static_cast<double> (peaksDb[c]) / 72.0, 0.0, 1.0);
                const float litH = static_cast<float> (norm) * bar.getHeight();
                if (litH > 0.5f)
                {
                    juce::ColourGradient vu (colour::meterHigh, bar.getTopLeft(), colour::meterLow, bar.getBottomLeft(), false);
                    vu.addColour (0.25, colour::meterMid);
                    vu.addColour (0.55, colour::meterLow);
                    g.setGradientFill (vu);
                    g.fillRect (juce::Rectangle<float> (bar.getX(), bar.getBottom() - litH, bar.getWidth(), litH));
                }

                // Segmented 4 px dark dividers
                g.setColour (colour::canvas);
                const float stepY = std::max (2.5f, 4.0f * sy);
                for (float y = bar.getY() + stepY; y < bar.getBottom(); y += stepY)
                    g.drawLine (bar.getX(), y, bar.getRight(), y, std::max (0.8f, 0.95f * sy));

                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (10.5f * s, 7.5f, 14.0f), Weight::semibold));
                g.drawText (chLabels[c],
                            juce::Rectangle<float> (mx - 3.0f * sx, plot.getBottom() + 2.0f * sy, mw + 6.0f * sx, 14.0f * sy),
                            juce::Justification::centred, false);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto plot = plotRectF();
            if (plot.contains (e.position))
                hoverPos = e.position;
            else
                hoverPos.reset();

            const auto hit = hitTestTarget (e.position);
            if (hit.mode == DragMode::rangeDot)
                setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            else if (hit.mode == DragMode::node)
                setMouseCursor (juce::MouseCursor::DraggingHandCursor);
            else
                setMouseCursor (juce::MouseCursor::NormalCursor);
            repaint();
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hoverPos.reset();
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown())
                return;
            grabKeyboardFocus();
            const auto hit = hitTestTarget (e.position);
            dragMode = hit.mode;
            dragSlot = hit.slot;
            dragMoved = false;
            dragStartPos = e.position;
            if (dragMode == DragMode::none)
                return;

            const auto& v = owner.cachedParams;
            const bool sixBand = v[meq::pView] >= 0.5f;
            if (sixBand)
                owner.selectBand (dragSlot);

            const auto bi = readBandInfo (dragSlot, v);
            dragStartHz = bi.hz;
            dragStartGain = bi.gainDb;
            dragStartRange = bi.rangeDb;
            dragWasDisabled = sixBand && ! bi.on;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (dragMode == DragMode::none)
                return;
            const float dx = e.position.x - dragStartPos.x;
            const float dy = e.position.y - dragStartPos.y;
            if (! dragMoved && (std::abs (dx) + std::abs (dy) < 2.0f))
                return;

            const auto& v = owner.cachedParams;
            const bool sixBand = v[meq::pView] >= 0.5f;
            const auto bi = readBandInfo (dragSlot, v);
            const double fineScale = e.mods.isShiftDown() ? 6.0 : 1.0;

            if (! dragMoved)
            {
                dragMoved = true;
                owner.studio.checkpoint();
                if (dragMode == DragMode::rangeDot)
                {
                    const int rIdx = meq::bandIndex (dragSlot, meq::bRange);
                    owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId,
                                                    dsp::paramSpecs (dsp::EffectType::eq)[static_cast<size_t> (rIdx)].id, true);
                }
                else
                {
                    if (bi.freqParam >= 0)
                        owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId,
                                                        dsp::paramSpecs (dsp::EffectType::eq)[static_cast<size_t> (bi.freqParam)].id, true);
                    if (bi.gainParam >= 0 && bi.shape < 3)
                        owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId,
                                                        dsp::paramSpecs (dsp::EffectType::eq)[static_cast<size_t> (bi.gainParam)].id, true);
                }
            }

            const auto plot = plotRectF();
            const double span = static_cast<double> (owner.graphSpan);

            owner.edit ([&] (model::Effect& fx)
            {
                const auto& specs = dsp::paramSpecs (dsp::EffectType::eq);
                if (dragMode == DragMode::rangeDot)
                {
                    const int rIdx = meq::bandIndex (dragSlot, meq::bRange);
                    const double deltaDb = (-static_cast<double> (dy) / std::max (1.0f, plot.getHeight() * 0.5f)) * span / fineScale;
                    const float nextRange = static_cast<float> (std::clamp (dragStartRange + deltaDb, -18.0, 18.0));
                    fx.params[specs[static_cast<size_t> (rIdx)].id] = nextRange;
                }
                else
                {
                    if (bi.freqParam >= 0)
                    {
                        const auto& fsp = specs[static_cast<size_t> (bi.freqParam)];
                        const float startX = freqToX (dragStartHz);
                        const double nextHz = xToFreq (startX + static_cast<float> (static_cast<double> (dx) / fineScale));
                        fx.params[fsp.id] = static_cast<float> (std::clamp (nextHz, static_cast<double> (fsp.min), static_cast<double> (fsp.max)));
                    }
                    if (bi.gainParam >= 0 && bi.shape < 3)
                    {
                        const auto& gsp = specs[static_cast<size_t> (bi.gainParam)];
                        const double deltaDb = (-static_cast<double> (dy) / std::max (1.0f, plot.getHeight() * 0.5f)) * span / fineScale;
                        fx.params[gsp.id] = static_cast<float> (std::clamp (dragStartGain + deltaDb, static_cast<double> (gsp.min), static_cast<double> (gsp.max)));
                    }
                    if (sixBand && dragWasDisabled)
                    {
                        const int onIdx = isCutSlot (dragSlot) ? (dragSlot == 7 ? meq::pHcOn : meq::pLcOn)
                                                               : meq::bandIndex (dragSlot, meq::bOn);
                        fx.params[specs[static_cast<size_t> (onIdx)].id] = 1.0f;
                    }
                }
            }, false);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragMode != DragMode::none && dragMoved)
            {
                const auto& specs = dsp::paramSpecs (dsp::EffectType::eq);
                if (dragMode == DragMode::rangeDot)
                {
                    const int rIdx = meq::bandIndex (dragSlot, meq::bRange);
                    owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId,
                                                    specs[static_cast<size_t> (rIdx)].id, false);
                }
                else
                {
                    const auto bi = readBandInfo (dragSlot, owner.cachedParams);
                    if (bi.freqParam >= 0)
                        owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId,
                                                        specs[static_cast<size_t> (bi.freqParam)].id, false);
                    if (bi.gainParam >= 0 && bi.shape < 3)
                        owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId,
                                                        specs[static_cast<size_t> (bi.gainParam)].id, false);
                }
            }
            dragMode = DragMode::none;
            dragMoved = false;
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const auto hit = hitTestTarget (e.position);
            if (hit.mode == DragMode::rangeDot)
            {
                const int rIdx = meq::bandIndex (hit.slot, meq::bRange);
                owner.openValueEditor ({ rIdx }, "Band " + juce::String (hit.slot) + " Dynamic Range");
                return;
            }
            if (hit.mode == DragMode::node)
            {
                const auto bi = readBandInfo (hit.slot, owner.cachedParams);
                std::vector<int> ids;
                if (bi.freqParam >= 0) ids.push_back (bi.freqParam);
                if (bi.gainParam >= 0 && bi.shape < 3) ids.push_back (bi.gainParam);
                if (bi.qParam >= 0) ids.push_back (bi.qParam);
                if (! ids.empty())
                {
                    const juce::String title = isCutSlot (hit.slot)
                        ? (hit.slot == 7 ? "High cut" : "Low cut")
                        : ("Band " + juce::String (hit.slot));
                    owner.openValueEditor (ids, title);
                }
            }
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::abs (wheel.deltaY) < 1.0e-4f)
                return;
            const auto hit = hitTestTarget (e.position);
            const bool sixBand = owner.cachedParams[meq::pView] >= 0.5f;
            const int targetSlot = (hit.mode == DragMode::node) ? hit.slot : (sixBand ? owner.selectedSlot : 3);
            const auto bi = readBandInfo (targetSlot, owner.cachedParams);
            if (bi.qParam < 0)
                return;
            if (sixBand)
                owner.selectBand (targetSlot);
            const auto& qsp = dsp::paramSpecs (dsp::EffectType::eq)[static_cast<size_t> (bi.qParam)];
            const double mult = std::exp ((wheel.deltaY > 0.0f ? 1.0 : -1.0) * (e.mods.isShiftDown() ? 0.025 : 0.12));
            const float nextQ = static_cast<float> (std::clamp (bi.q * mult, static_cast<double> (qsp.min), static_cast<double> (qsp.max)));
            owner.setParamValue (bi.qParam, nextQ, true, true);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const bool sixBand = owner.cachedParams[meq::pView] >= 0.5f;
            const int slot = sixBand ? owner.selectedSlot : 3;
            const auto bi = readBandInfo (slot, owner.cachedParams);
            const bool fine = k.getModifiers().isShiftDown();
            const double step = fine ? 0.1 : 0.5;
            if (k == juce::KeyPress::returnKey)
            {
                std::vector<int> ids;
                if (bi.freqParam >= 0) ids.push_back (bi.freqParam);
                if (bi.gainParam >= 0 && bi.shape < 3) ids.push_back (bi.gainParam);
                if (bi.qParam >= 0) ids.push_back (bi.qParam);
                if (! ids.empty())
                    owner.openValueEditor (ids, isCutSlot (slot) ? (slot == 7 ? "High cut" : "Low cut") : ("Band " + juce::String (slot)));
                return true;
            }
            if ((k == juce::KeyPress::upKey || k == juce::KeyPress::downKey) && bi.gainParam >= 0 && bi.shape < 3)
            {
                const double next = bi.gainDb + (k == juce::KeyPress::upKey ? step : -step);
                owner.setParamValue (bi.gainParam, static_cast<float> (std::clamp (next, -18.0, 18.0)), true, true);
                return true;
            }
            if ((k == juce::KeyPress::leftKey || k == juce::KeyPress::rightKey) && bi.freqParam >= 0)
            {
                const auto& fsp = dsp::paramSpecs (dsp::EffectType::eq)[static_cast<size_t> (bi.freqParam)];
                const double next = bi.hz * std::pow (2.0, (k == juce::KeyPress::rightKey ? step : -step) / 6.0);
                owner.setParamValue (bi.freqParam, static_cast<float> (std::clamp (next, static_cast<double> (fsp.min), static_cast<double> (fsp.max))), true, true);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

    private:
        enum class DragMode { none, node, rangeDot };
        struct HitResult { DragMode mode = DragMode::none; int slot = -1; };

        HitResult hitTestTarget (juce::Point<float> pos) const noexcept
        {
            const float s = std::min (static_cast<float> (getWidth()) / 924.0f, static_cast<float> (getHeight()) / 281.0f);
            const auto& v = owner.cachedParams;
            const bool sixBand = v[meq::pView] >= 0.5f;
            auto slots = activeSlotList (sixBand);
            // Prioritize selected node first
            std::stable_sort (slots.begin(), slots.end(), [&] (int a, int b)
            {
                return (a == owner.selectedSlot ? 0 : 1) < (b == owner.selectedSlot ? 0 : 1);
            });

            // 1. Check hollow range dots first
            if (sixBand && owner.showBands)
            {
                for (int slot : slots)
                {
                    if (isCutSlot (slot)) continue;
                    const auto bi = readBandInfo (slot, v);
                    if (! bi.on || ! bi.dyn || bi.shape >= 3) continue;
                    const float nx = freqToX (bi.hz);
                    const float ny = gainToY (bi.gainDb);
                    const float ty = gainToY (bi.gainDb + bi.rangeDb);
                    if (std::abs (ny - ty) > 16.0f * s)
                    {
                        if (pos.getDistanceFrom ({ nx, ty }) <= std::max (10.0f, 12.0f * s))
                            return { DragMode::rangeDot, slot };
                    }
                }
            }

            // 2. Check numbered nodes
            for (int slot : slots)
            {
                const auto bi = readBandInfo (slot, v);
                const float nx = freqToX (bi.hz);
                const float ny = gainToY (bi.gainDb);
                if (pos.getDistanceFrom ({ nx, ny }) <= std::max (12.0f, 15.0f * s))
                    return { DragMode::node, slot };
            }
            return {};
        }

        MrEqView& owner;
        std::optional<juce::Point<float>> hoverPos;
        DragMode dragMode = DragMode::none;
        int dragSlot = -1;
        bool dragMoved = false;
        bool dragWasDisabled = false;
        juce::Point<float> dragStartPos;
        double dragStartHz = 1000.0;
        double dragStartGain = 0.0;
        double dragStartRange = -3.0;
    };

    // ========================================================================= BandTabRow
    struct MrEqView::BandTabRow final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit BandTabRow (MrEqView& v) : owner (v)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Band selector row");
            setTooltip ("Select a band to inspect it; click the left dot to enable or bypass a band in 6 Band mode.");
        }

        void paint (juce::Graphics& g) override
        {
            const auto& v = owner.cachedParams;
            const bool sixBand = v[meq::pView] >= 0.5f;
            const auto slots = activeSlotList (sixBand);
            const int count = static_cast<int> (slots.size());
            const float w = static_cast<float> (getWidth()) / static_cast<float> (std::max (1, count));
            const float h = static_cast<float> (getHeight());
            const float sc = std::clamp (h / 38.0f, 0.5f, 2.0f);
            static const char* const kClassicNames[5] = { "Low cut", "Low shelf", "Mid bell", "High shelf", "High cut" };

            for (int i = 0; i < count; ++i)
            {
                const int slot = slots[static_cast<size_t> (i)];
                const auto bi = readBandInfo (slot, v);
                const juce::Colour col = bi.on ? owner.bandColour (slot) : colour::textDim;
                const bool active = sixBand && (slot == owner.selectedSlot);
                const bool hovered = (i == hoverIndex);

                const juce::Rectangle<float> r (static_cast<float> (i) * w + 2.0f * sc, 0.5f,
                                                std::max (20.0f, w - 4.0f * sc), std::max (14.0f, h - 1.0f));
                const float rad = std::clamp (6.0f * sc, 3.0f, 10.0f);

                const float tint = active ? 0.23f : (bi.on ? (hovered ? 0.13f : 0.07f) : (hovered ? 0.06f : 0.015f));
                g.setColour (colour::raised.interpolatedWith (col, tint));
                g.fillRoundedRectangle (r, rad);

                g.setColour (active ? col : (hovered ? strokeCol() : hairlineCol()));
                g.drawRoundedRectangle (r.reduced (0.5f), rad, active ? 1.6f : 1.0f);

                // Enable/bypass dot
                const float dotCx = r.getX() + 13.0f * sc;
                const float dotCy = r.getCentreY();
                const float dotR  = 4.0f * sc;
                g.setColour (bi.on ? col : colour::canvas);
                g.fillEllipse (dotCx - dotR, dotCy - dotR, dotR * 2.0f, dotR * 2.0f);
                g.setColour (col);
                g.drawEllipse (dotCx - dotR, dotCy - dotR, dotR * 2.0f, dotR * 2.0f, std::max (1.0f, 1.3f * sc));

                // Filter glyph
                drawFilterGlyph (g, bi.shape, r.getX() + 31.0f * sc, dotCy, sc * 0.85f, col, 1.55f);

                // Tab text
                juce::String label;
                if (sixBand)
                    label = isCutSlot (slot) ? (slot == 7 ? "High cut" : "Low cut")
                                             : (juce::String (slot) + " " + utf8Middot() + " " + shortHzLabel (bi.hz));
                else
                    label = juce::String (kClassicNames[i]) + "  " + shortHzLabel (bi.hz);

                g.setColour (bi.on ? colour::text : colour::textDim);
                g.setFont (font (std::clamp (11.8f * sc, 8.0f, 16.5f), Weight::semibold));
                g.drawText (label, r.withTrimmedLeft (42.0f * sc).withTrimmedRight (4.0f * sc),
                            juce::Justification::centredLeft, true);

                // Dynamic indicator stripe at bottom
                if (sixBand && bi.dyn)
                {
                    g.setColour (col);
                    g.fillRoundedRectangle (juce::Rectangle<float> (r.getX() + 5.0f * sc, r.getBottom() - 3.0f * sc,
                                                                    r.getWidth() - 10.0f * sc, 2.3f * sc), 1.0f);
                }
            }

            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 6.0f * sc, 1.6f);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int idx = indexAt (e.position.x);
            if (idx != hoverIndex)
            {
                hoverIndex = idx;
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverIndex != -1)
            {
                hoverIndex = -1;
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown())
                return;
            grabKeyboardFocus();
            const bool sixBand = owner.cachedParams[meq::pView] >= 0.5f;
            const auto slots = activeSlotList (sixBand);
            const int idx = indexAt (e.position.x);
            if (idx < 0 || idx >= static_cast<int> (slots.size()))
                return;
            const int slot = slots[static_cast<size_t> (idx)];
            const float w = static_cast<float> (getWidth()) / static_cast<float> (slots.size());
            const float localX = e.position.x - static_cast<float> (idx) * w;
            const float sc = std::clamp (static_cast<float> (getHeight()) / 38.0f, 0.5f, 2.0f);

            if (! sixBand)
            {
                const auto bi = readBandInfo (slot, owner.cachedParams);
                std::vector<int> ids;
                if (bi.freqParam >= 0) ids.push_back (bi.freqParam);
                if (bi.gainParam >= 0) ids.push_back (bi.gainParam);
                if (bi.qParam >= 0) ids.push_back (bi.qParam);
                if (! ids.empty())
                    owner.openValueEditor (ids, isCutSlot (slot) ? (slot == 7 ? "High cut" : "Low cut") : "Classic band");
                return;
            }

            if (localX <= 24.0f * sc)
                owner.toggleBandEnabled (slot);
            else
                owner.selectBand (slot);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (owner.cachedParams[meq::pView] < 0.5f)
                return false;
            if (k == juce::KeyPress::leftKey)
            {
                owner.selectBand ((owner.selectedSlot + 7) % 8);
                return true;
            }
            if (k == juce::KeyPress::rightKey)
            {
                owner.selectBand ((owner.selectedSlot + 1) % 8);
                return true;
            }
            if (k == juce::KeyPress::spaceKey)
            {
                owner.toggleBandEnabled (owner.selectedSlot);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

    private:
        [[nodiscard]] int indexAt (float x) const noexcept
        {
            const bool sixBand = owner.cachedParams[meq::pView] >= 0.5f;
            const int count = sixBand ? 8 : 5;
            const float w = static_cast<float> (getWidth()) / static_cast<float> (count);
            return std::clamp (static_cast<int> (x / std::max (1.0f, w)), 0, count - 1);
        }

        MrEqView& owner;
        int hoverIndex = -1;
    };

    // ========================================================================= Non-modal In-Editor Overlays
    struct MrEqView::HelpOverlay final : public juce::Component
    {
        explicit HelpOverlay (MrEqView& v) : owner (v)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Mr EQ Help");

            closeBtn.setButtonText ("Close");
            closeBtn.setTooltip ("Close help (Esc)");
            closeBtn.onClick = [this] { owner.setHelpOpen (false); };
            addAndMakeVisible (closeBtn);

            body.setMultiLine (true);
            body.setReadOnly (true);
            body.setScrollbarsShown (true);
            body.setCaretVisible (false);
            body.setPopupMenuEnabled (false);
            populateFromGuide();
            addAndMakeVisible (body);
        }

        void populateFromGuide()
        {
            juce::String text;
            if (const auto* g = guides::find ("mr-eq"))
            {
                text << juce::String::fromUTF8 (g->summary.c_str()) << "\n\n";
                for (size_t i = 0; i < g->steps.size(); ++i)
                {
                    const auto& st = g->steps[i];
                    text << juce::String (static_cast<int> (i + 1)) << ". "
                         << juce::String::fromUTF8 (st.title.c_str()) << "\n"
                         << juce::String::fromUTF8 (st.body.c_str()) << "\n";
                    if (! st.hint.empty())
                        text << "Tip: " << juce::String::fromUTF8 (st.hint.c_str()) << "\n";
                    text << "\n";
                }
            }
            else
            {
                text = "Mr EQ v5.1 Dynamic combines Classic 3-band compatibility with a 6-band parametric and dynamic equalizer.\n\n"
                       "Drag numbered nodes for frequency and gain, scroll for Q, drag hollow handles for Dynamic Range, and press Solo to audition any band cleanly.";
            }
            body.setText (text.trimEnd(), false);
        }

        void applyTheme()
        {
            body.setColour (juce::TextEditor::backgroundColourId, colour::canvas);
            body.setColour (juce::TextEditor::textColourId, colour::text);
            body.setColour (juce::TextEditor::outlineColourId, hairlineCol());
            body.setFont (font (std::clamp (13.0f * owner.currentScale(), 10.0f, 18.0f), Weight::regular));
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float sc = owner.currentScale();
            const float rad = std::clamp (12.0f * sc, 6.0f, 18.0f);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, rad);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.5f);

            const int padX = std::max (10, juce::roundToInt (14.0f * sc));
            const int padY = std::max (6, juce::roundToInt (10.0f * sc));
            const int hdrH = std::max (20, juce::roundToInt (28.0f * sc));
            g.setColour (colour::text);
            g.setFont (font (std::clamp (15.0f * sc, 11.0f, 22.0f), Weight::semibold));
            g.drawText ("Mr EQ " + utf8Middot() + " v5.1 Dynamic Guide",
                        juce::Rectangle<int> (padX, padY, getWidth() - padX * 2 - std::max (56, juce::roundToInt (76.0f * sc)), hdrH),
                        juce::Justification::centredLeft, true);
            g.setColour (hairlineCol());
            g.fillRect (padX, padY + hdrH + std::max (4, juce::roundToInt (6.0f * sc)), getWidth() - padX * 2, 1);
        }

        void resized() override
        {
            const float sc = owner.currentScale();
            const int padX = std::max (10, juce::roundToInt (14.0f * sc));
            const int padY = std::max (6, juce::roundToInt (10.0f * sc));
            const int hdrH = std::max (20, juce::roundToInt (28.0f * sc));
            const int btnW = std::max (52, juce::roundToInt (68.0f * sc));
            closeBtn.setBounds (getWidth() - padX - btnW, padY, btnW, hdrH);
            const int topBody = padY + hdrH + std::max (10, juce::roundToInt (12.0f * sc));
            body.setBounds (padX, topBody, std::max (40, getWidth() - padX * 2), std::max (40, getHeight() - topBody - padY));
            applyTheme();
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

        MrEqView& owner;
        juce::TextButton closeBtn;
        juce::TextEditor body;
    };

    struct MrEqView::ValueEntryOverlay final : public juce::Component
    {
        explicit ValueEntryOverlay (MrEqView& v) : owner (v)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Edit numeric values");

            cancelBtn.setButtonText ("Cancel");
            cancelBtn.onClick = [this] { setVisible (false); owner.repaint(); };
            applyBtn.setButtonText ("Apply");
            applyBtn.onClick = [this] { commitAndClose(); };
            addAndMakeVisible (cancelBtn);
            addAndMakeVisible (applyBtn);
        }

        void openFor (const std::vector<int>& paramIndices, const juce::String& heading)
        {
            titleText = heading;
            ids = paramIndices;
            editors.clear();
            labels.clear();
            errorText.clear();
            const auto& specs = dsp::paramSpecs (dsp::EffectType::eq);
            for (int pIdx : ids)
            {
                const auto& sp = specs[static_cast<size_t> (pIdx)];
                auto lbl = std::make_unique<juce::Label>();
                const juce::String unit = juce::String (sp.unit).isNotEmpty() ? (" (" + juce::String (sp.unit) + ")") : "";
                lbl->setText (juce::String (sp.name) + unit, juce::dontSendNotification);
                lbl->setColour (juce::Label::textColourId, colour::text);
                addAndMakeVisible (*lbl);
                labels.push_back (std::move (lbl));

                auto ed = std::make_unique<juce::TextEditor>();
                ed->setText (juce::String (owner.readParam (pIdx), 2), false);
                ed->selectAll();
                ed->onReturnKey = [this] { commitAndClose(); };
                ed->onEscapeKey = [this] { setVisible (false); owner.repaint(); };
                addAndMakeVisible (*ed);
                editors.push_back (std::move (ed));
            }
            applyTheme();
            setVisible (true);
            toFront (true);
            resized();
            if (! editors.empty())
                editors.front()->grabKeyboardFocus();
        }

        void applyTheme()
        {
            for (auto& lbl : labels)
                lbl->setColour (juce::Label::textColourId, colour::text);
            for (auto& ed : editors)
            {
                ed->setColour (juce::TextEditor::backgroundColourId, colour::canvas);
                ed->setColour (juce::TextEditor::textColourId, colour::text);
                ed->setColour (juce::TextEditor::outlineColourId, colour::lineStrong);
            }
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float sc = owner.currentScale();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, 12.0f * sc);
            g.setColour (colour::accent);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f * sc, 1.5f);

            const int pad = std::max (10, juce::roundToInt (14.0f * sc));
            g.setColour (colour::text);
            g.setFont (font (std::clamp (14.5f * sc, 10.5f, 20.0f), Weight::semibold));
            g.drawText (titleText, juce::Rectangle<int> (pad, pad, getWidth() - pad * 2, std::max (18, juce::roundToInt (24.0f * sc))),
                        juce::Justification::centredLeft, true);
            if (errorText.isNotEmpty())
            {
                g.setColour (colour::danger);
                g.setFont (font (std::clamp (11.5f * sc, 8.5f, 15.0f), Weight::medium));
                g.drawText (errorText, juce::Rectangle<int> (pad, getHeight() - std::max (50, juce::roundToInt (56.0f * sc)),
                                                             getWidth() - pad * 2, 18), juce::Justification::centredLeft, true);
            }
        }

        void resized() override
        {
            const float sc = owner.currentScale();
            const int pad = std::max (10, juce::roundToInt (14.0f * sc));
            int y = pad + std::max (24, juce::roundToInt (32.0f * sc));
            const int rowH = std::max (22, juce::roundToInt (28.0f * sc));
            const int edW  = std::max (80, juce::roundToInt (120.0f * sc));
            for (size_t i = 0; i < editors.size(); ++i)
            {
                labels[i]->setBounds (pad, y, std::max (60, getWidth() - pad * 3 - edW), rowH);
                editors[i]->setBounds (getWidth() - pad - edW, y, edW, rowH);
                y += rowH + std::max (6, juce::roundToInt (8.0f * sc));
            }
            const int btnW = std::max (64, juce::roundToInt (86.0f * sc));
            const int btnH = std::max (24, juce::roundToInt (30.0f * sc));
            applyBtn.setBounds  (getWidth() - pad - btnW, getHeight() - pad - btnH, btnW, btnH);
            cancelBtn.setBounds (applyBtn.getX() - btnW - 8, getHeight() - pad - btnH, btnW, btnH);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                setVisible (false);
                owner.repaint();
                return true;
            }
            if (k == juce::KeyPress::returnKey)
            {
                commitAndClose();
                return true;
            }
            return false;
        }

    private:
        void commitAndClose()
        {
            std::vector<float> parsed;
            parsed.reserve (ids.size());
            for (size_t i = 0; i < ids.size(); ++i)
            {
                const auto v = MrEqView::parseParamText (ids[i], editors[i]->getText());
                if (! v.has_value())
                {
                    errorText = "Enter a valid number.";
                    repaint();
                    return;
                }
                parsed.push_back (*v);
            }
            owner.edit ([&] (model::Effect& fx)
            {
                const auto& specs = dsp::paramSpecs (dsp::EffectType::eq);
                for (size_t i = 0; i < ids.size(); ++i)
                    fx.params[specs[static_cast<size_t> (ids[i])].id] = parsed[i];
            }, true);
            setVisible (false);
            owner.repaint();
        }

        MrEqView& owner;
        juce::String titleText;
        juce::String errorText;
        std::vector<int> ids;
        std::vector<std::unique_ptr<juce::Label>> labels;
        std::vector<std::unique_ptr<juce::TextEditor>> editors;
        juce::TextButton cancelBtn, applyBtn;
    };

    struct MrEqView::SavePresetOverlay final : public juce::Component
    {
        explicit SavePresetOverlay (MrEqView& v) : owner (v)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Save user preset");
            nameEdit.setTextToShowWhenEmpty ("My Mr EQ setting", colour::textFaint);
            nameEdit.onReturnKey = [this] { submit(); };
            nameEdit.onEscapeKey = [this] { setVisible (false); owner.repaint(); };
            cancelBtn.setButtonText ("Cancel");
            cancelBtn.onClick = [this] { setVisible (false); owner.repaint(); };
            saveBtn.setButtonText ("Save");
            saveBtn.onClick = [this] { submit(); };
            addAndMakeVisible (nameEdit);
            addAndMakeVisible (cancelBtn);
            addAndMakeVisible (saveBtn);
        }

        void open()
        {
            nameEdit.clear();
            msg.clear();
            applyTheme();
            setVisible (true);
            toFront (true);
            resized();
            nameEdit.grabKeyboardFocus();
        }

        void applyTheme()
        {
            nameEdit.setColour (juce::TextEditor::backgroundColourId, colour::canvas);
            nameEdit.setColour (juce::TextEditor::textColourId, colour::text);
            nameEdit.setColour (juce::TextEditor::outlineColourId, colour::lineStrong);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float sc = owner.currentScale();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, 12.0f * sc);
            g.setColour (colour::accent);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f * sc, 1.5f);
            const int pad = std::max (10, juce::roundToInt (14.0f * sc));
            g.setColour (colour::text);
            g.setFont (font (std::clamp (14.5f * sc, 10.5f, 20.0f), Weight::semibold));
            g.drawText ("Save user preset", juce::Rectangle<int> (pad, pad, getWidth() - pad * 2, 24), juce::Justification::centredLeft, true);
            g.setColour (msg.isNotEmpty() ? colour::danger : colour::textDim);
            g.setFont (font (std::clamp (11.5f * sc, 8.5f, 15.0f), Weight::regular));
            g.drawText (msg.isNotEmpty() ? msg : "Saves both Classic and 6 Band settings as a .mseffect preset.",
                        juce::Rectangle<int> (pad, pad + 64, getWidth() - pad * 2, 22), juce::Justification::centredLeft, true);
        }

        void resized() override
        {
            const int pad = 14;
            nameEdit.setBounds (pad, pad + 32, std::max (80, getWidth() - pad * 2), 28);
            const int btnW = 84, btnH = 28;
            saveBtn.setBounds (getWidth() - pad - btnW, getHeight() - pad - btnH, btnW, btnH);
            cancelBtn.setBounds (saveBtn.getX() - btnW - 8, getHeight() - pad - btnH, btnW, btnH);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey) { setVisible (false); owner.repaint(); return true; }
            return false;
        }

    private:
        void submit()
        {
            const auto nm = nameEdit.getText().trim();
            if (nm.isEmpty())
            {
                msg = "Enter a preset name.";
                repaint();
                return;
            }
            if (! owner.saveUserPresetByName (nm))
            {
                msg = "Could not save preset.";
                repaint();
                return;
            }
            setVisible (false);
            owner.repaint();
        }

        MrEqView& owner;
        juce::TextEditor nameEdit;
        juce::TextButton cancelBtn, saveBtn;
        juce::String msg;
    };

    struct MrEqView::DeletePresetOverlay final : public juce::Component
    {
        explicit DeletePresetOverlay (MrEqView& v) : owner (v)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Delete user preset");
            cancelBtn.setButtonText ("Cancel");
            cancelBtn.onClick = [this] { setVisible (false); owner.repaint(); };
            confirmBtn.setButtonText ("Delete");
            confirmBtn.onClick = [this]
            {
                owner.deleteCurrentUserPreset();
                setVisible (false);
                owner.repaint();
            };
            addAndMakeVisible (cancelBtn);
            addAndMakeVisible (confirmBtn);
        }

        void open (const juce::String& name)
        {
            presetName = name;
            setVisible (true);
            toFront (true);
            resized();
            cancelBtn.grabKeyboardFocus();
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float sc = owner.currentScale();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, 12.0f * sc);
            g.setColour (colour::danger);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f * sc, 1.5f);
            const int pad = 14;
            g.setColour (colour::text);
            g.setFont (font (std::clamp (14.5f * sc, 10.5f, 20.0f), Weight::semibold));
            g.drawText ("Delete user preset", juce::Rectangle<int> (pad, pad, getWidth() - pad * 2, 24), juce::Justification::centredLeft, true);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (12.0f * sc, 9.0f, 16.0f), Weight::regular));
            g.drawText ("Remove \"" + presetName + "\" from disk? Current EQ settings remain active.",
                        juce::Rectangle<int> (pad, pad + 32, getWidth() - pad * 2, 42), juce::Justification::centredLeft, true);
        }

        void resized() override
        {
            const int pad = 14, btnW = 84, btnH = 28;
            confirmBtn.setBounds (getWidth() - pad - btnW, getHeight() - pad - btnH, btnW, btnH);
            cancelBtn.setBounds (confirmBtn.getX() - btnW - 8, getHeight() - pad - btnH, btnW, btnH);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey) { setVisible (false); owner.repaint(); return true; }
            return false;
        }

        MrEqView& owner;
        juce::String presetName;
        juce::TextButton cancelBtn, confirmBtn;
    };

    // ========================================================================= MrEqView
    MrEqView::MrEqView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setWantsKeyboardFocus (true);
        setTitle ("Mr EQ v5.1 Dynamic");

        preHistL.assign (kFftSize, 0.0f);
        preHistR.assign (kFftSize, 0.0f);
        postHistL.assign (kFftSize, 0.0f);
        postHistR.assign (kFftSize, 0.0f);
        preSpecDb.fill (-120.0f);
        postSpecDb.fill (-120.0f);
        heldPreSpecDb.fill (-120.0f);
        heldPostSpecDb.fill (-120.0f);

        const auto& specs = dsp::paramSpecs (dsp::EffectType::eq);
        for (size_t i = 0; i < specs.size() && i < cachedParams.size(); ++i)
            cachedParams[i] = specs[i].defaultValue;

        // Shared PluginChrome in Mr EQ 960x640 layout
        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::eq, baseWidth, baseHeight);
        chrome->setMrEqLayout (true);
        chrome->onScaleRequested = [this] (float nextScale)
        {
            if (onScaleRequested)
                onScaleRequested (clampScale (nextScale));
        };
        chrome->onSaveDefaultScale = [] (float sc) { saveDefaultScale (sc); };
        chrome->onResetDefaultScale = [] { resetDefaultScale(); };
        chrome->onChromeStateChanged = [this] { clearSoloEverywhere(); refreshFromModel(); };
        chrome->attachToHost();

        auto initBtnHelper = [] (juce::TextButton& b, const juce::String& title, const juce::String& tip, const char* kind = "")
        {
            b.setLookAndFeel (&sharedButtonLnf());
            b.setWantsKeyboardFocus (true);
            b.setMouseCursor (juce::MouseCursor::PointingHandCursor);
            b.setTitle (title);
            b.setTooltip (tip);
            if (*kind != '\0')
                b.getProperties().set ("eqKind", juce::String (kind));
        };

        // Toolbar buttons
        initBtnHelper (classicBtn, "Classic engine", "Classic 3-band EQ with bit-identical legacy sound");
        classicBtn.onClick = [this] { setEngineMode (0); };
        addAndMakeVisible (classicBtn);

        initBtnHelper (sixBandBtn, "6 Band engine", "6-band parametric and dynamic EQ with independent cuts");
        sixBandBtn.onClick = [this] { setEngineMode (1); };
        addAndMakeVisible (sixBandBtn);

        initBtnHelper (preToggleBtn, "Pre spectrum", "Toggle pre-EQ input spectrum trace", "trace");
        preToggleBtn.getProperties().set ("traceIdx", 0);
        preToggleBtn.onClick = [this] { setShowPre (! showPre); };
        addAndMakeVisible (preToggleBtn);

        initBtnHelper (postToggleBtn, "Post spectrum", "Toggle post-EQ output spectrum trace", "trace");
        postToggleBtn.getProperties().set ("traceIdx", 1);
        postToggleBtn.onClick = [this] { setShowPost (! showPost); };
        addAndMakeVisible (postToggleBtn);

        initBtnHelper (bandsToggleBtn, "Individual band curves", "Toggle individual band fills and dynamic shading", "trace");
        bandsToggleBtn.getProperties().set ("traceIdx", 2);
        bandsToggleBtn.onClick = [this] { setShowBands (! showBands); };
        addAndMakeVisible (bandsToggleBtn);

        initBtnHelper (spanBtn, "Graph gain scale", "Select graph dB range (+/-6, +/-12, +/-18, +/-24 dB)");
        spanBtn.onClick = [this] { showSpanMenu(); };
        addAndMakeVisible (spanBtn);

        initBtnHelper (holdBtn, "Hold spectrum", "Freeze the spectrum display while audio and output meters continue");
        holdBtn.onClick = [this] { setHoldEnabled (! holdActive); };
        addAndMakeVisible (holdBtn);

        // Graph & Band selector row
        graph = std::make_unique<EqGraphComponent> (*this);
        addAndMakeVisible (*graph);

        tabRow = std::make_unique<BandTabRow> (*this);
        addAndMakeVisible (*tabRow);

        // Inspector controls
        initBtnHelper (shapeBtn, "Filter shape or cut slope", "Choose filter shape (Bell, Shelf, Notch, Band pass) or cut slope", "shape");
        shapeBtn.onClick = [this] { showShapeOrSlopeMenu(); };
        addAndMakeVisible (shapeBtn);

        initBtnHelper (bandOnBtn, "Band enable", "Enable or bypass the selected band");
        bandOnBtn.onClick = [this] { toggleBandEnabled (selectedSlot); };
        addAndMakeVisible (bandOnBtn);

        initBtnHelper (soloBtn, "Temporary band solo", "Audition selected frequency through a band-pass (temporary monitoring only)");
        soloBtn.onClick = [this] { setSoloActive (! soloActive); };
        addAndMakeVisible (soloBtn);

        for (int j = 0; j < 3; ++j)
        {
            slopeBtns[static_cast<size_t> (j)].setButtonText (kSlopeNames[j]);
            initBtnHelper (slopeBtns[static_cast<size_t> (j)], kSlopeNames[j], "Set Butterworth cut slope to " + juce::String (kSlopeNames[j]));
            slopeBtns[static_cast<size_t> (j)].onClick = [this, j]
            {
                const int pIdx = (selectedSlot == 7) ? meq::pHiSlope : meq::pLoSlope;
                setParamValue (pIdx, static_cast<float> (j), true, true);
            };
            addAndMakeVisible (slopeBtns[static_cast<size_t> (j)]);
        }

        for (auto& d : dials)
        {
            d = std::make_unique<EqDialControl> (*this);
            addAndMakeVisible (*d);
        }

        // Footer controls
        initBtnHelper (initBtn, "Initialize bank", "Reset active bank to flat Classic Default (one undo step)", "footerText");
        initBtn.onClick = [this] { initializeBank(); };
        addAndMakeVisible (initBtn);

        initBtnHelper (saveBtn, "Save user preset", "Save current Mr EQ state as a persistent user preset", "footerText");
        saveBtn.getProperties().set ("footerIcon", static_cast<int> (tabler::Icon::download));
        saveBtn.onClick = [this] { openSavePresetOverlay(); };
        addAndMakeVisible (saveBtn);

        initBtnHelper (deleteBtn, "Delete user preset", "Delete the currently loaded user preset (factory presets are read-only)", "footerText");
        deleteBtn.onClick = [this] { openDeletePresetOverlay(); };
        addAndMakeVisible (deleteBtn);

        initBtnHelper (undoBtn, "Undo", "Undo last edit (Ctrl+Z)", "footerIcon");
        undoBtn.getProperties().set ("footerIcon", static_cast<int> (tabler::Icon::undo));
        undoBtn.onClick = [this] { clearSoloEverywhere(); studio.undo(); refreshFromModel(); };
        addAndMakeVisible (undoBtn);

        initBtnHelper (redoBtn, "Redo", "Redo edit (Ctrl+Shift+Z)", "footerIcon");
        redoBtn.getProperties().set ("footerIcon", static_cast<int> (tabler::Icon::redo));
        redoBtn.onClick = [this] { clearSoloEverywhere(); studio.redo(); refreshFromModel(); };
        addAndMakeVisible (redoBtn);

        initBtnHelper (helpBtn, "Help guide", "Open built-in Mr EQ v5.1 Dynamic guide", "footerText");
        helpBtn.getProperties().set ("footerIcon", static_cast<int> (tabler::Icon::shieldCheck));
        helpBtn.onClick = [this] { setHelpOpen (! isHelpOpen()); };
        addAndMakeVisible (helpBtn);

        initBtnHelper (dynamicBtn, "Toggle Dynamic EQ", "Enable or disable stereo-linked Dynamic EQ on the selected band");
        dynamicBtn.onClick = [this]
        {
            if (isCutSlot (selectedSlot))
                return;
            const int dIdx = meq::bandIndex (selectedSlot, meq::bDyn);
            setParamValue (dIdx, readParam (dIdx) >= 0.5f ? 0.0f : 1.0f, true, true);
        };
        addAndMakeVisible (dynamicBtn);

        // Non-modal in-editor overlays
        helpOverlay = std::make_unique<HelpOverlay> (*this);
        helpOverlay->setVisible (false);
        addChildComponent (*helpOverlay);

        valueOverlay = std::make_unique<ValueEntryOverlay> (*this);
        valueOverlay->setVisible (false);
        addChildComponent (*valueOverlay);

        saveOverlay = std::make_unique<SavePresetOverlay> (*this);
        saveOverlay->setVisible (false);
        addChildComponent (*saveOverlay);

        deleteOverlay = std::make_unique<DeletePresetOverlay> (*this);
        deleteOverlay->setVisible (false);
        addChildComponent (*deleteOverlay);

        studio.addListener (this);
        refreshFromModel();
        updateTimerState();
    }

    MrEqView::~MrEqView()
    {
        stopTimer();
        clearSoloEverywhere();
        studio.removeListener (this);
        classicBtn.setLookAndFeel (nullptr);
        sixBandBtn.setLookAndFeel (nullptr);
        preToggleBtn.setLookAndFeel (nullptr);
        postToggleBtn.setLookAndFeel (nullptr);
        bandsToggleBtn.setLookAndFeel (nullptr);
        spanBtn.setLookAndFeel (nullptr);
        holdBtn.setLookAndFeel (nullptr);
        shapeBtn.setLookAndFeel (nullptr);
        bandOnBtn.setLookAndFeel (nullptr);
        soloBtn.setLookAndFeel (nullptr);
        for (auto& b : slopeBtns) b.setLookAndFeel (nullptr);
        initBtn.setLookAndFeel (nullptr);
        saveBtn.setLookAndFeel (nullptr);
        deleteBtn.setLookAndFeel (nullptr);
        undoBtn.setLookAndFeel (nullptr);
        redoBtn.setLookAndFeel (nullptr);
        helpBtn.setLookAndFeel (nullptr);
        dynamicBtn.setLookAndFeel (nullptr);
    }

    // ------------------------------------------------------------------------ Scale persistence
    float MrEqView::loadDefaultScale()
    {
        juce::PropertiesFile prefs (setup::appSettingsOptions());
        return clampScale (static_cast<float> (prefs.getDoubleValue (setup::key::mrEqDefaultScale, defaultScale)));
    }

    void MrEqView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile prefs (setup::appSettingsOptions());
        prefs.setValue (setup::key::mrEqDefaultScale, static_cast<double> (clampScale (scale)));
        prefs.saveIfNeeded();
    }

    void MrEqView::resetDefaultScale()
    {
        juce::PropertiesFile prefs (setup::appSettingsOptions());
        prefs.removeValue (setup::key::mrEqDefaultScale);
        prefs.saveIfNeeded();
    }

    // ------------------------------------------------------------------------ Formatting & Parsing
    juce::String MrEqView::formatFrequency (double hz)
    {
        if (hz >= 1000.0)
            return juce::String (hz / 1000.0, 2) + " kHz";
        return juce::String (juce::roundToInt (hz)) + " Hz";
    }

    juce::String MrEqView::formatDb (double db)
    {
        if (db <= -119.5)
            return utf8NegInf() + " dB";
        const double shown = std::abs (db) < 0.05 ? 0.0 : db;
        return (shown >= 0.05 ? "+" : "") + juce::String (shown, 1) + " dB";
    }

    juce::String MrEqView::formatParamValue (int paramIndex, double value)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::eq);
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return {};
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        if (dsp::choiceCount (sp) > 0)
            return juce::String::fromUTF8 (dsp::choiceName (sp, static_cast<float> (value)).c_str());
        if (sp.toggle)
            return value >= 0.5 ? "On" : "Off";
        const juce::String u (sp.unit);
        if (u == "Hz") return formatFrequency (value);
        if (u == "dB") return formatDb (value);
        if (u == "%")  return juce::String (juce::roundToInt (value)) + "%";
        if (u == "ms") return juce::String (juce::roundToInt (value)) + " ms";
        return juce::String (value, 2);
    }

    std::optional<float> MrEqView::parseParamText (int paramIndex, const juce::String& text)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::eq);
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return std::nullopt;
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        auto s = text.trim().toLowerCase();
        if (s.isEmpty())
            return std::nullopt;

        if (dsp::choiceCount (sp) > 0)
        {
            for (int j = 0; j < dsp::choiceCount (sp); ++j)
                if (juce::String (dsp::choiceName (sp, static_cast<float> (j))).toLowerCase() == s)
                    return static_cast<float> (j);
        }
        if (sp.toggle)
        {
            if (s == "on" || s == "true" || s == "1")  return 1.0f;
            if (s == "off" || s == "false" || s == "0") return 0.0f;
        }

        double multiplier = 1.0;
        if (std::string_view (sp.unit) == "Hz" && (s.contains ("khz") || s.endsWithChar ('k')))
            multiplier = 1000.0;
        s = s.replace ("khz", "").replace ("hz", "").replace ("db", "").replace ("ms", "").replace ("%", "").replace ("k", "").trim();
        if (s.isEmpty())
            return std::nullopt;

        const char* startPtr = s.toRawUTF8();
        char* endPtr = nullptr;
        const double val = std::strtod (startPtr, &endPtr);
        if (endPtr == startPtr || ! std::isfinite (val))
            return std::nullopt;
        return static_cast<float> (std::clamp (val * multiplier, static_cast<double> (sp.min), static_cast<double> (sp.max)));
    }

    // ------------------------------------------------------------------------ Helpers & Tokens
    MrEqView::Geom MrEqView::geom() const noexcept
    {
        const float sx = static_cast<float> (std::max (1, getWidth())) / static_cast<float> (baseWidth);
        const float sy = static_cast<float> (std::max (1, getHeight())) / static_cast<float> (baseHeight);
        return { sx, sy, std::min (sx, sy) };
    }

    model::Effect* MrEqView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrEqView::effect() const { return studio.project().findEffect (effectId); }

    int MrEqView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    bool MrEqView::isHostBypassed() const noexcept { return hostBypassed; }

    juce::Colour MrEqView::bandColour (int slotId) const noexcept
    {
        switch (slotId)
        {
            case 0:
            case 7: return colour::textDim.interpolatedWith (colour::text, 0.30f);
            case 1: return colour::danger.interpolatedWith (colour::warning, 0.45f);
            case 2: return colour::band6;
            case 3: return colour::band5;
            case 4: return colour::band2; // Violet hero band
            case 5: return colour::band3;
            case 6: return colour::band7;
            default: return colour::accent;
        }
    }

    juce::Colour MrEqView::activeBandColour() const noexcept
    {
        const bool sixBand = cachedParams[meq::pView] >= 0.5f;
        return bandColour (sixBand ? selectedSlot : 3);
    }

    float MrEqView::readParam (int paramIndex) const noexcept
    {
        if (paramIndex < 0 || paramIndex >= meq::paramCount)
            return 0.0f;
        return cachedParams[static_cast<size_t> (paramIndex)];
    }

    std::array<float, meq::paramCount> MrEqView::readAllParams() const noexcept
    {
        std::array<float, meq::paramCount> out {};
        const auto& specs = dsp::paramSpecs (dsp::EffectType::eq);
        const auto* e = effect();
        const int ch = channel();
        for (size_t i = 0; i < specs.size() && i < out.size(); ++i)
        {
            float v = specs[i].defaultValue;
            if (e != nullptr)
            {
                if (const auto it = e->params.find (specs[i].id); it != e->params.end())
                    v = it->second;
            }
            if (const auto av = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, specs[i].id))
                v = *av;
            out[i] = std::clamp (v, specs[i].min, specs[i].max);
        }
        return out;
    }

    void MrEqView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
        refreshFromModel();
    }

    void MrEqView::setParamValue (int paramIndex, float value, bool checkpoint, bool withGesture)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::eq);
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return;
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        const float clamped = std::clamp (value, sp.min, sp.max);
        if (withGesture)
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, true);
        edit ([&] (model::Effect& e) { e.params[sp.id] = clamped; }, checkpoint);
        if (withGesture)
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, false);
    }

    void MrEqView::beginParamGesture (int paramIndex)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::eq);
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return;
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, specs[static_cast<size_t> (paramIndex)].id, true);
    }

    void MrEqView::updateParamGesture (int paramIndex, float value)
    {
        setParamValue (paramIndex, value, false, false);
    }

    void MrEqView::endParamGesture (int paramIndex)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::eq);
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return;
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, specs[static_cast<size_t> (paramIndex)].id, false);
    }

    // ------------------------------------------------------------------------ Public Mode & State API
    void MrEqView::setEngineMode (int modeIndex)
    {
        const int clamped = std::clamp (modeIndex, 0, 1);
        if (engineMode() == clamped)
            return;
        clearSoloEverywhere();
        edit ([clamped] (model::Effect& e)
        {
            if (clamped == 1 && ! meq::hasExtendedParams (e.params))
                meq::seedSixBandFromClassic (e.params);
            e.params["view"] = static_cast<float> (clamped);
        }, true);
        if (clamped == 1 && (selectedSlot < 0 || selectedSlot > 7))
            selectedSlot = 4;
        refreshFromModel();
    }

    int MrEqView::engineMode() const noexcept
    {
        return cachedParams[meq::pView] >= 0.5f ? 1 : 0;
    }

    void MrEqView::selectBand (int slotId)
    {
        const int next = std::clamp (slotId, 0, 7);
        if (selectedSlot != next)
        {
            selectedSlot = next;
            clearSoloEverywhere();
            refreshFromModel();
        }
    }

    void MrEqView::toggleBandEnabled (int slotId)
    {
        if (engineMode() == 0)
            return;
        clearSoloEverywhere();
        selectedSlot = std::clamp (slotId, 0, 7);
        const int onIdx = isCutSlot (selectedSlot) ? (selectedSlot == 7 ? meq::pHcOn : meq::pLcOn)
                                                   : meq::bandIndex (selectedSlot, meq::bOn);
        const float next = readParam (onIdx) >= 0.5f ? 0.0f : 1.0f;
        setParamValue (onIdx, next, true, true);
    }

    void MrEqView::setSoloActive (bool soloOn)
    {
        if (engineMode() == 0 || hostBypassed)
            soloOn = false;
        if (soloActive != soloOn)
        {
            soloActive = soloOn;
            syncSoloToEngine();
            refreshFromModel();
        }
    }

    void MrEqView::syncSoloToEngine()
    {
        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            auto& mutFx = const_cast<dsp::Effect&> (*fx); // ephemeral atomic monitor state on live DSP instance
            if (soloActive && ! hostBypassed && engineMode() == 1)
            {
                const auto bi = readBandInfo (selectedSlot, cachedParams);
                meq::setSoloMonitor (mutFx, true, static_cast<float> (bi.hz), static_cast<float> (bi.q));
            }
            else
            {
                meq::clearSoloMonitor (mutFx);
            }
        }
    }

    void MrEqView::clearSoloEverywhere()
    {
        soloActive = false;
        if (const auto* fx = studio.player().builtInEffect (effectId))
            meq::clearSoloMonitor (const_cast<dsp::Effect&> (*fx));
    }

    void MrEqView::setGraphSpanDb (int spanDb)
    {
        if (spanDb == 6 || spanDb == 12 || spanDb == 18 || spanDb == 24)
        {
            graphSpan = spanDb;
            spanBtn.setButtonText (utf8PlusMinus() + juce::String (graphSpan) + " dB");
            if (graph != nullptr) graph->repaint();
        }
    }

    void MrEqView::setHoldEnabled (bool held)
    {
        if (holdActive != held)
        {
            holdActive = held;
            if (holdActive)
            {
                heldPreSpecDb = preSpecDb;
                heldPostSpecDb = postSpecDb;
            }
            holdBtn.setToggleState (holdActive, juce::dontSendNotification);
            holdBtn.setButtonText (holdActive ? "Release" : "Hold");
            if (graph != nullptr) graph->repaint();
        }
    }

    void MrEqView::setShowPre (bool on)
    {
        showPre = on;
        preToggleBtn.setToggleState (showPre, juce::dontSendNotification);
        if (graph != nullptr) graph->repaint();
    }

    void MrEqView::setShowPost (bool on)
    {
        showPost = on;
        postToggleBtn.setToggleState (showPost, juce::dontSendNotification);
        if (graph != nullptr) graph->repaint();
    }

    void MrEqView::setShowBands (bool on)
    {
        showBands = on;
        bandsToggleBtn.setToggleState (showBands, juce::dontSendNotification);
        if (graph != nullptr) graph->repaint();
    }

    void MrEqView::loadAuditionExample (int exampleIndex)
    {
        const auto& examples = meq::auditionExamples();
        if (exampleIndex < 0 || exampleIndex >= static_cast<int> (examples.size()))
            return;
        clearSoloEverywhere();
        const auto& ex = examples[static_cast<size_t> (exampleIndex)];
        edit ([&ex] (model::Effect& e) { e.params = ex.params; }, true);
        if (chrome != nullptr)
            chrome->setLoadedPresetOverride (juce::String::fromUTF8 (ex.name.c_str()), ex.params);
        selectedSlot = 4;
        refreshFromModel();
    }

    void MrEqView::initializeBank()
    {
        clearSoloEverywhere();
        const auto& specs = dsp::paramSpecs (dsp::EffectType::eq);
        std::map<std::string, float> defaults;
        for (const auto& sp : specs)
            defaults[sp.id] = sp.defaultValue;
        edit ([&defaults] (model::Effect& e) { e.params = defaults; }, true);
        if (chrome != nullptr)
            chrome->setLoadedPresetOverride ("Default", defaults);
        refreshFromModel();
    }

    bool MrEqView::saveUserPresetByName (const juce::String& name)
    {
        const auto trimmed = name.trim();
        if (trimmed.isEmpty())
            return false;
        const auto* e = effect();
        if (e == nullptr)
            return false;

        effectPresets::UserPreset up;
        up.type = dsp::EffectType::eq;
        up.name = trimmed;
        up.description = engineMode() == 1 ? "Mr EQ 6 Band user preset" : "Mr EQ Classic user preset";
        up.params = e->params;
        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::eq);
        if (effectPresets::save (folder, up).failed())
            return false;

        if (chrome != nullptr)
            chrome->reloadPresets();
        refreshFromModel();
        return true;
    }

    bool MrEqView::deleteCurrentUserPreset()
    {
        if (chrome == nullptr || ! chrome->isCurrentPresetUser())
            return false;
        const auto file = chrome->currentUserPresetFile();
        if (! file.existsAsFile())
            return false;
        if (! file.deleteFile())
            return false;
        chrome->reloadPresets();
        refreshFromModel();
        return true;
    }

    bool MrEqView::canDeleteCurrentPreset() const noexcept
    {
        return chrome != nullptr && chrome->isCurrentPresetUser();
    }

    bool MrEqView::commitValueText (int paramIndex, const juce::String& text)
    {
        const auto parsed = parseParamText (paramIndex, text);
        if (! parsed.has_value())
            return false;
        setParamValue (paramIndex, *parsed, true, true);
        return true;
    }

    void MrEqView::setHelpOpen (bool open)
    {
        if (helpOverlay == nullptr)
            return;
        helpOverlay->setVisible (open);
        if (open)
        {
            helpOverlay->applyTheme();
            helpOverlay->toFront (true);
            helpOverlay->grabKeyboardFocus();
        }
        repaint();
    }

    bool MrEqView::isHelpOpen() const noexcept
    {
        return helpOverlay != nullptr && helpOverlay->isVisible();
    }

    void MrEqView::setControlsDrawerOpen (bool open)
    {
        if (chrome != nullptr)
            chrome->setControlsDrawerOpen (open);
    }

    bool MrEqView::isControlsDrawerOpen() const noexcept
    {
        return chrome != nullptr && chrome->isControlsDrawerOpen();
    }

    int MrEqView::controlsDrawerParamCount() const noexcept
    {
        return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0;
    }

    void MrEqView::selectBank (int bankIndex)
    {
        clearSoloEverywhere();
        if (chrome != nullptr)
            chrome->selectBank (bankIndex);
        refreshFromModel();
    }

    void MrEqView::copyActiveBankToOther()
    {
        if (chrome != nullptr)
            chrome->copyActiveBankToOther();
    }

    void MrEqView::restoreActiveBankToPreset()
    {
        clearSoloEverywhere();
        if (chrome != nullptr)
            chrome->restoreActiveBankToPreset();
        refreshFromModel();
    }

    int MrEqView::activeBankIndex() const noexcept
    {
        return chrome != nullptr ? chrome->activeBankIndex() : 0;
    }

    juce::String MrEqView::currentPresetLabel() const
    {
        return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default");
    }

    // ------------------------------------------------------------------------ Menus & Overlays
    void MrEqView::openValueEditor (const std::vector<int>& paramIndices, const juce::String& title)
    {
        if (valueOverlay == nullptr || paramIndices.empty())
            return;
        valueOverlay->openFor (paramIndices, title);
    }

    void MrEqView::openSavePresetOverlay()
    {
        if (saveOverlay != nullptr)
            saveOverlay->open();
    }

    void MrEqView::openDeletePresetOverlay()
    {
        if (deleteOverlay != nullptr && canDeleteCurrentPreset())
            deleteOverlay->open (currentPresetLabel());
    }

    void MrEqView::showShapeOrSlopeMenu()
    {
        if (engineMode() == 0)
            return;
        juce::PopupMenu menu;
        if (isCutSlot (selectedSlot))
        {
            const int pIdx = (selectedSlot == 7) ? meq::pHiSlope : meq::pLoSlope;
            const int cur = std::clamp (static_cast<int> (std::lround (readParam (pIdx))), 0, 2);
            for (int j = 0; j < 3; ++j)
                menu.addItem (kSlopeNames[j], true, j == cur, [this, pIdx, j] { setParamValue (pIdx, static_cast<float> (j), true, true); });
        }
        else
        {
            const int pIdx = meq::bandIndex (selectedSlot, meq::bType);
            const int cur = std::clamp (static_cast<int> (std::lround (readParam (pIdx))), 0, 4);
            for (int j = 0; j < 5; ++j)
                menu.addItem (kShapeNames[j], true, j == cur, [this, pIdx, j] { setParamValue (pIdx, static_cast<float> (j), true, true); });
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&shapeBtn));
    }

    void MrEqView::showSpanMenu()
    {
        juce::PopupMenu menu;
        for (int sp : { 6, 12, 18, 24 })
            menu.addItem (utf8PlusMinus() + juce::String (sp) + " dB", true, sp == graphSpan, [this, sp] { setGraphSpanDb (sp); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&spanBtn));
    }

    // ------------------------------------------------------------------------ Real Off-Thread Spectrum & Telemetry
    void MrEqView::updateSpectrumFromBuffers()
    {
        auto computeStereoSpectrum = [&] (const std::vector<float>& ringL, const std::vector<float>& ringR,
                                          std::array<float, kSpecPoints>& dst)
        {
            std::vector<float> bufL (static_cast<size_t> (2 * kFftSize), 0.0f);
            std::vector<float> bufR (static_cast<size_t> (2 * kFftSize), 0.0f);
            double winSum = 0.0;
            for (int i = 0; i < kFftSize; ++i)
            {
                const int idx = (histWritePos + i) % kFftSize;
                const double w = 0.5 - 0.5 * std::cos (2.0 * kPi * static_cast<double> (i) / static_cast<double> (kFftSize - 1));
                winSum += w;
                bufL[static_cast<size_t> (2 * i)] = static_cast<float> (ringL[static_cast<size_t> (idx)] * w);
                bufR[static_cast<size_t> (2 * i)] = static_cast<float> (ringR[static_cast<size_t> (idx)] * w);
            }
            dsp::spectrum::fft (bufL, kFftSize);
            dsp::spectrum::fft (bufR, kFftSize);

            const double scale = 2.0 / std::max (1.0, winSum);
            const int half = kFftSize / 2;
            std::vector<float> binDb (static_cast<size_t> (half + 1), -120.0f);
            for (int k = 0; k <= half; ++k)
            {
                const double pL = static_cast<double> (bufL[static_cast<size_t> (2 * k)]) * bufL[static_cast<size_t> (2 * k)]
                                + static_cast<double> (bufL[static_cast<size_t> (2 * k + 1)]) * bufL[static_cast<size_t> (2 * k + 1)];
                const double pR = static_cast<double> (bufR[static_cast<size_t> (2 * k)]) * bufR[static_cast<size_t> (2 * k)]
                                + static_cast<double> (bufR[static_cast<size_t> (2 * k + 1)]) * bufR[static_cast<size_t> (2 * k + 1)];
                const double mag = std::sqrt (0.5 * (pL + pR)) * scale;
                binDb[static_cast<size_t> (k)] = static_cast<float> (mag > 1.0e-6 ? 20.0 * std::log10 (mag) : -120.0);
            }

            const auto logged = dsp::spectrum::logLevels (binDb, activeSampleRate, kSpecPoints, 20.0, 20000.0);
            for (int i = 0; i < kSpecPoints; ++i)
                dst[static_cast<size_t> (i)] = logged[static_cast<size_t> (i)];
        };

        computeStereoSpectrum (preHistL, preHistR, preSpecDb);
        computeStereoSpectrum (postHistL, postHistR, postSpecDb);
    }

    void MrEqView::feedRealAudioSnapshot (const float* preL, const float* preR,
                                          const float* postL, const float* postR,
                                          int numSamples, double sampleRate,
                                          const std::array<float, meq::bandCount>& bandDeltasDb)
    {
        if (numSamples <= 0 || preL == nullptr || preR == nullptr || postL == nullptr || postR == nullptr)
            return;
        activeSampleRate = std::max (8000.0, sampleRate);
        const int take = std::min (numSamples, kFftSize);
        const int start = numSamples - take;
        float pkL = 0.0f, pkR = 0.0f;
        for (int i = 0; i < take; ++i)
        {
            const int s = start + i;
            preHistL[static_cast<size_t> (histWritePos)]  = preL[s];
            preHistR[static_cast<size_t> (histWritePos)]  = preR[s];
            postHistL[static_cast<size_t> (histWritePos)] = postL[s];
            postHistR[static_cast<size_t> (histWritePos)] = postR[s];
            pkL = std::max (pkL, std::fabs (postL[s]));
            pkR = std::max (pkR, std::fabs (postR[s]));
            if (++histWritePos >= kFftSize)
                histWritePos = 0;
        }
        histHasData = true;
        meterPeakDbL = pkL > 1.0e-6f ? 20.0f * std::log10 (pkL) : -120.0f;
        meterPeakDbR = pkR > 1.0e-6f ? 20.0f * std::log10 (pkR) : -120.0f;
        liveBandDeltaDb = bandDeltasDb;
        if (! holdActive)
            updateSpectrumFromBuffers();
        repaint();
    }

    void MrEqView::clearAudioSnapshot()
    {
        std::fill (preHistL.begin(), preHistL.end(), 0.0f);
        std::fill (preHistR.begin(), preHistR.end(), 0.0f);
        std::fill (postHistL.begin(), postHistL.end(), 0.0f);
        std::fill (postHistR.begin(), postHistR.end(), 0.0f);
        preSpecDb.fill (-120.0f);
        postSpecDb.fill (-120.0f);
        heldPreSpecDb.fill (-120.0f);
        heldPostSpecDb.fill (-120.0f);
        histWritePos = 0;
        histHasData = false;
        meterPeakDbL = -120.0f;
        meterPeakDbR = -120.0f;
        liveBandDeltaDb.fill (0.0f);
        repaint();
    }

    // ------------------------------------------------------------------------ Model Sync & Timer
    void MrEqView::projectChanged() { refreshFromModel(); }

    void MrEqView::visibilityChanged() { updateTimerState(); }
    void MrEqView::parentHierarchyChanged() { updateTimerState(); }

    void MrEqView::updateTimerState()
    {
        if (isShowing())
        {
            if (! isTimerRunning())
                startTimerHz (30);
        }
        else
        {
            stopTimer();
        }
    }

    void MrEqView::timerCallback()
    {
        if (! isShowing())
        {
            stopTimer();
            return;
        }

        // Respect global reduced motion by slowing analyzer repaint rate while keeping meters/numbers fresh
        const bool reduced = setup::reducedMotionEnabled();
        if (reduced && (++reducedMotionDivider % 8 != 0))
            return;

        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        const auto latestParams = readAllParams();
        const bool paramsMoved = (latestParams != cachedParams);
        if (paramsMoved)
        {
            cachedParams = latestParams;
            syncSoloToEngine();
        }

        bool needRepaint = paramsMoved;
        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            const auto tel = meq::readTelemetry (*fx);
            activeSampleRate = tel.sampleRate;
            liveBandDeltaDb = tel.bandDeltaDb;

            // Smooth meter ballistics (fast peak, ~18 dB/s release)
            const float newL = tel.peakOutL > 1.0e-6f ? 20.0f * std::log10 (tel.peakOutL) : -120.0f;
            const float newR = tel.peakOutR > 1.0e-6f ? 20.0f * std::log10 (tel.peakOutR) : -120.0f;
            meterPeakDbL = newL >= meterPeakDbL ? newL : std::max (-120.0f, meterPeakDbL - 0.7f);
            meterPeakDbR = newR >= meterPeakDbR ? newR : std::max (-120.0f, meterPeakDbR - 0.7f);

            std::array<float, 2048> tmpPreL {}, tmpPreR {}, tmpPostL {}, tmpPostR {};
            const int drained = meq::drainAudioRing (*fx, tmpPreL.data(), tmpPreR.data(), tmpPostL.data(), tmpPostR.data(), 2048);
            if (drained > 0)
            {
                for (int i = 0; i < drained; ++i)
                {
                    preHistL[static_cast<size_t> (histWritePos)]  = tmpPreL[static_cast<size_t> (i)];
                    preHistR[static_cast<size_t> (histWritePos)]  = tmpPreR[static_cast<size_t> (i)];
                    postHistL[static_cast<size_t> (histWritePos)] = tmpPostL[static_cast<size_t> (i)];
                    postHistR[static_cast<size_t> (histWritePos)] = tmpPostR[static_cast<size_t> (i)];
                    if (++histWritePos >= kFftSize)
                        histWritePos = 0;
                }
                histHasData = true;
                if (! holdActive)
                    updateSpectrumFromBuffers();
                needRepaint = true;
            }
            else if (tel.hasAudio)
            {
                needRepaint = true;
            }
        }

        if (needRepaint)
            repaint();
    }

    void MrEqView::refreshFromModel()
    {
        const auto* e = effect();
        hostBypassed = (e != nullptr) ? e->bypassed : false;
        if (hostBypassed && soloActive)
            clearSoloEverywhere();

        cachedParams = readAllParams();
        const bool sixBand = cachedParams[meq::pView] >= 0.5f;
        if (chrome != nullptr)
        {
            chrome->setSubtitleOverride (sixBand ? "Dynamic equalizer" : "Three-band equalizer");
            chrome->refreshFromModel();
        }

        // Toolbar button states
        classicBtn.setToggleState (! sixBand, juce::dontSendNotification);
        sixBandBtn.setToggleState (sixBand, juce::dontSendNotification);
        preToggleBtn.setToggleState (showPre, juce::dontSendNotification);
        postToggleBtn.setToggleState (showPost, juce::dontSendNotification);
        bandsToggleBtn.setToggleState (showBands, juce::dontSendNotification);
        spanBtn.setButtonText (utf8PlusMinus() + juce::String (graphSpan) + " dB");
        holdBtn.setToggleState (holdActive, juce::dontSendNotification);
        holdBtn.setButtonText (holdActive ? "Release" : "Hold");

        // Inspector controls
        const auto sel = readBandInfo (sixBand ? selectedSlot : 3, cachedParams);
        const juce::Colour sc = activeBandColour();
        const int scArgb = static_cast<int> (sc.getARGB());
        const bool cutSel = sixBand && isCutSlot (selectedSlot);

        shapeBtn.setVisible (sixBand);
        bandOnBtn.setVisible (sixBand);
        soloBtn.setVisible (sixBand);
        if (sixBand)
        {
            shapeBtn.setButtonText (cutSel ? kSlopeNames[std::clamp (static_cast<int> (std::lround (cachedParams[static_cast<size_t> (selectedSlot == 7 ? meq::pHiSlope : meq::pLoSlope)])), 0, 2)]
                                           : kShapeNames[sel.shape]);
            shapeBtn.getProperties().set ("shapeId", sel.shape);
            shapeBtn.getProperties().set ("eqColArg", scArgb);

            bandOnBtn.setButtonText (sel.on ? "On" : "Off");
            bandOnBtn.setToggleState (sel.on, juce::dontSendNotification);
            bandOnBtn.getProperties().set ("eqColArg", scArgb);

            soloBtn.setToggleState (soloActive, juce::dontSendNotification);
            soloBtn.getProperties().set ("eqColArg", scArgb);
        }

        for (int j = 0; j < 3; ++j)
        {
            auto& sb = slopeBtns[static_cast<size_t> (j)];
            sb.setVisible (cutSel);
            if (cutSel)
            {
                const int curSlope = std::clamp (static_cast<int> (std::lround (cachedParams[static_cast<size_t> (selectedSlot == 7 ? meq::pHiSlope : meq::pLoSlope)])), 0, 2);
                sb.setToggleState (curSlope == j, juce::dontSendNotification);
                sb.getProperties().set ("eqColArg", scArgb);
            }
        }

        // Configure the 9 dial slots
        std::array<int, 9> dialParams { -1, -1, -1, -1, -1, -1, -1, -1, -1 };
        if (! sixBand)
        {
            dialParams = { meq::pLowCut, meq::pLowGain, meq::pMidFreq, meq::pMidGain, meq::pMidQ, meq::pHighGain, meq::pHighCut, meq::pMix, meq::pOutput };
        }
        else if (cutSel)
        {
            dialParams[0] = (selectedSlot == 7) ? meq::pHc : meq::pLc;
            dialParams[7] = meq::pMix;
            dialParams[8] = meq::pOutput;
        }
        else
        {
            const int base = meq::bandIndex (selectedSlot, 0);
            dialParams[0] = base + meq::bFreq;
            dialParams[1] = sel.shape < 3 ? (base + meq::bGain) : -1;
            dialParams[2] = base + meq::bQ;
            if (sel.shape < 3)
            {
                dialParams[3] = base + meq::bRange;
                dialParams[4] = base + meq::bThreshold;
                dialParams[5] = base + meq::bAttack;
                dialParams[6] = base + meq::bRelease;
            }
            dialParams[7] = meq::pMix;
            dialParams[8] = meq::pOutput;
        }

        for (int j = 0; j < 9; ++j)
        {
            const int pIdx = dialParams[static_cast<size_t> (j)];
            juce::Colour col = sc;
            bool activeVis = true;
            if (pIdx == meq::pMix)         col = colour::success;
            else if (pIdx == meq::pOutput) col = colour::accent;
            else if (! sixBand)
            {
                const int classicSlotMap[7] = { 0, 1, 3, 3, 3, 6, 7 };
                col = bandColour (classicSlotMap[std::clamp (pIdx, 0, 6)]);
            }
            else if (j >= 3 && j <= 6 && ! sel.dyn)
            {
                activeVis = false;
            }
            dials[static_cast<size_t> (j)]->configure (pIdx, col, activeVis);
        }

        // Footer states
        deleteBtn.setEnabled (canDeleteCurrentPreset());
        undoBtn.setEnabled (studio.canUndo());
        redoBtn.setEnabled (studio.canRedo());

        const bool showDynToggle = sixBand && ! cutSel && sel.shape < 3;
        dynamicBtn.setVisible (showDynToggle);
        if (showDynToggle)
        {
            dynamicBtn.setToggleState (sel.dyn, juce::dontSendNotification);
            dynamicBtn.getProperties().set ("eqColArg", scArgb);
        }

        syncSoloToEngine();
        resized();
        repaint();
    }

    // ------------------------------------------------------------------------ Layout & Painting
    void MrEqView::lookAndFeelChanged()
    {
        if (helpOverlay != nullptr)  helpOverlay->applyTheme();
        if (valueOverlay != nullptr) valueOverlay->applyTheme();
        if (saveOverlay != nullptr)  saveOverlay->applyTheme();
        refreshFromModel();
    }

    void MrEqView::resized()
    {
        const auto g = geom();
        if (chrome != nullptr)
            chrome->layout (getLocalBounds(), currentScale());

        // Toolbar (y = 83..114)
        classicBtn.setBounds     (g.rect ( 23.0f,  85.0f,  79.0f, 27.0f));
        sixBandBtn.setBounds     (g.rect (106.0f,  85.0f,  82.0f, 27.0f));
        preToggleBtn.setBounds   (g.rect (211.0f,  83.0f,  72.0f, 31.0f));
        postToggleBtn.setBounds  (g.rect (285.0f,  83.0f,  74.0f, 31.0f));
        bandsToggleBtn.setBounds (g.rect (362.0f,  83.0f,  91.0f, 31.0f));
        spanBtn.setBounds        (g.rect (663.0f,  85.0f,  82.0f, 27.0f));
        holdBtn.setBounds        (g.rect (752.0f,  85.0f,  66.0f, 27.0f));

        // Graph + meters container (x=22..946, y=118..399 -> w=924, h=281)
        if (graph != nullptr)
            graph->setBounds (g.rect (22.0f, 118.0f, 924.0f, 281.0f));

        // Band selector strip (x=12..948, y=415..453 -> w=936, h=38)
        if (tabRow != nullptr)
            tabRow->setBounds (g.rect (12.0f, 415.0f, 936.0f, 38.0f));

        // Inspector left controls (6 Band)
        shapeBtn.setBounds  (g.rect ( 23.0f, 494.0f, 113.0f, 32.0f));
        bandOnBtn.setBounds (g.rect ( 23.0f, 537.0f,  52.0f, 34.0f));
        soloBtn.setBounds   (g.rect ( 81.0f, 537.0f,  55.0f, 34.0f));

        for (int j = 0; j < 3; ++j)
            slopeBtns[static_cast<size_t> (j)].setBounds (g.rect (379.0f + static_cast<float> (j) * 109.0f, 522.0f, 99.0f, 32.0f));

        // Dial positions matching exact HTML 960x640 geometry
        const bool sixBand = cachedParams[meq::pView] >= 0.5f;
        const bool cutSel = sixBand && isCutSlot (selectedSlot);
        static constexpr float kClassicX[9] = { 65.0f, 169.0f, 273.0f, 377.0f, 481.0f, 585.0f, 689.0f, 793.0f, 897.0f };
        static constexpr float kSixBandX[9] = { 193.0f, 279.0f, 365.0f, 455.0f, 541.0f, 627.0f, 713.0f, 806.0f, 898.0f };
        static constexpr float kCutX[9]     = { 222.0f, 279.0f, 365.0f, 455.0f, 541.0f, 627.0f, 713.0f, 806.0f, 898.0f };

        for (int j = 0; j < 9; ++j)
        {
            const float cx = ! sixBand ? kClassicX[j] : (cutSel ? kCutX[j] : kSixBandX[j]);
            dials[static_cast<size_t> (j)]->setBounds (g.rect (cx - 42.0f, 471.0f, 84.0f, 111.0f));
        }

        // Footer controls (y = 602..632)
        initBtn.setBounds    (g.rect (142.0f, 602.0f, 42.0f, 30.0f));
        saveBtn.setBounds    (g.rect (188.0f, 602.0f, 68.0f, 30.0f));
        deleteBtn.setBounds  (g.rect (260.0f, 602.0f, 58.0f, 30.0f));
        undoBtn.setBounds    (g.rect (333.0f, 602.0f, 34.0f, 30.0f));
        redoBtn.setBounds    (g.rect (369.0f, 602.0f, 34.0f, 30.0f));
        helpBtn.setBounds    (g.rect (415.0f, 602.0f, 72.0f, 30.0f));
        dynamicBtn.setBounds (g.rect (499.0f, 602.0f, 98.0f, 30.0f));

        // Centered bounded in-editor overlays
        const auto overlayBounds = getLocalBounds().reduced (std::max (14, juce::roundToInt (80.0f * g.sx)),
                                                             std::max (14, juce::roundToInt (60.0f * g.sy)));
        if (helpOverlay != nullptr)
            helpOverlay->setBounds (overlayBounds);
        if (valueOverlay != nullptr)
            valueOverlay->setBounds (getLocalBounds().withSizeKeepingCentre (std::clamp (juce::roundToInt (360.0f * g.s), 220, getWidth() - 24),
                                                                             std::clamp (juce::roundToInt (220.0f * g.s), 150, getHeight() - 24)));
        if (saveOverlay != nullptr)
            saveOverlay->setBounds (getLocalBounds().withSizeKeepingCentre (std::clamp (juce::roundToInt (380.0f * g.s), 240, getWidth() - 24),
                                                                            std::clamp (juce::roundToInt (150.0f * g.s), 130, getHeight() - 24)));
        if (deleteOverlay != nullptr)
            deleteOverlay->setBounds (getLocalBounds().withSizeKeepingCentre (std::clamp (juce::roundToInt (380.0f * g.s), 240, getWidth() - 24),
                                                                              std::clamp (juce::roundToInt (145.0f * g.s), 125, getHeight() - 24)));
    }

    void MrEqView::paint (juce::Graphics& g)
    {
        const auto gm = geom();
        if (chrome != nullptr)
            chrome->paint (g, getLocalBounds(), currentScale(), true);

        // 1. Upper Graph Deck Card (x=12, y=77, w=936, h=330)
        drawDeckPanel (g, gm.rectF (12.0f, 77.0f, 936.0f, 330.0f), 10.0f * gm.s);

        // Toolbar dividers
        g.setColour (hairlineCol());
        g.drawLine (201.0f * gm.sx, 89.0f * gm.sy, 201.0f * gm.sx, 108.0f * gm.sy, 1.0f);
        g.drawLine (459.0f * gm.sx, 89.0f * gm.sy, 459.0f * gm.sx, 108.0f * gm.sy, 1.0f);

        // Toolbar live status text (x=472..656)
        const bool sixBand = cachedParams[meq::pView] >= 0.5f;
        const auto sel = readBandInfo (sixBand ? selectedSlot : 3, cachedParams);
        const juce::Colour sc = activeBandColour();
        const float liveDelta = (sixBand && ! isCutSlot (selectedSlot) && sel.on && sel.dyn && ! hostBypassed && ! soloActive)
                                ? liveBandDeltaDb[static_cast<size_t> (std::clamp (selectedSlot - 1, 0, 5))] : 0.0f;

        juce::String stat;
        if (hostBypassed)
            stat = "BYPASSED";
        else if (soloActive)
            stat = "SOLO  " + utf8Middot() + "  " + formatFrequency (sel.hz);
        else if (! sixBand)
            stat = "MID Q   " + juce::String (cachedParams[meq::pMidQ], 2);
        else if (! sel.on)
            stat = "BAND OFF";
        else if (sel.dyn)
            stat = "B" + juce::String (sel.slot) + "  " + formatFrequency (sel.hz) + "  " + formatDb (sel.gainDb);
        else if (isCutSlot (sel.slot))
            stat = kSlopeNames[std::clamp (static_cast<int> (std::lround (cachedParams[static_cast<size_t> (sel.slot == 7 ? meq::pHiSlope : meq::pLoSlope)])), 0, 2)];
        else
            stat = juce::String (kShapeNames[sel.shape]).toUpperCase() + "  " + formatFrequency (sel.hz);

        const float dotR = 3.5f * gm.s;
        g.setColour (hostBypassed ? colour::textDim : sc);
        g.fillEllipse (476.0f * gm.sx - dotR, 98.5f * gm.sy - dotR, dotR * 2.0f, dotR * 2.0f);
        g.setColour (sel.on && ! hostBypassed ? sc : colour::textDim);
        g.setFont (font (std::clamp (12.0f * gm.s, 8.2f, 16.5f), Weight::semibold));
        g.drawText (stat, gm.rectF (486.0f, 85.0f, 174.0f, 27.0f), juce::Justification::centredLeft, true);

        // Toolbar post-trim Output peak readout (right-aligned mono)
        const float maxPk = std::max (meterPeakDbL, meterPeakDbR);
        g.setColour (maxPk >= 0.0f ? colour::danger : colour::text);
        g.setFont (monoFont (std::clamp (12.0f * gm.s, 8.2f, 16.5f)));
        g.drawText ("OUT  " + formatDb (maxPk), gm.rectF (820.0f, 85.0f, 118.0f, 27.0f), juce::Justification::centredRight, true);

        // 2. Lower Inspector Deck Card (x=12, y=462, w=936, h=124)
        drawDeckPanel (g, gm.rectF (12.0f, 462.0f, 936.0f, 124.0f), 10.0f * gm.s);

        if (sixBand)
        {
            const bool cutSel = isCutSlot (selectedSlot);
            g.setColour (sc);
            g.setFont (font (std::clamp (10.7f * gm.s, 7.5f, 14.5f), Weight::semibold));
            const juce::String tag = cutSel ? (selectedSlot == 7 ? "HIGH CUT" : "LOW CUT")
                                            : ("BAND 0" + juce::String (selectedSlot));
            g.drawText (tag, gm.rectF (23.0f, 471.0f, 118.0f, 18.0f), juce::Justification::centredLeft, true);

            g.setColour (hairlineCol());
            g.drawLine (149.0f * gm.sx, 474.0f * gm.sy, 149.0f * gm.sx, 573.0f * gm.sy, 1.0f);
            g.drawLine (760.0f * gm.sx, 474.0f * gm.sy, 760.0f * gm.sx, 573.0f * gm.sy, 1.0f);

            if (cutSel)
            {
                g.setColour (colour::text);
                g.setFont (font (std::clamp (16.5f * gm.s, 10.5f, 22.0f), Weight::semibold));
                g.drawText (selectedSlot == 7 ? "High cut" : "Low cut",
                            gm.rectF (320.0f, 486.0f, 260.0f, 26.0f), juce::Justification::centredLeft, true);
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (12.2f * gm.s, 8.5f, 16.0f), Weight::medium));
                g.drawText ("Slope", gm.rectF (320.0f, 526.0f, 52.0f, 24.0f), juce::Justification::centredLeft, true);
            }
            else if (sel.shape >= 3)
            {
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (12.0f * gm.s, 8.2f, 16.0f), Weight::semibold));
                g.drawText ("Fixed gain", gm.rectF (237.0f, 515.0f, 84.0f, 24.0f), juce::Justification::centred, true);

                g.setColour (hairlineCol());
                g.drawLine (409.0f * gm.sx, 474.0f * gm.sy, 409.0f * gm.sx, 573.0f * gm.sy, 1.0f);

                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (10.5f * gm.s, 7.5f, 14.0f), Weight::semibold));
                g.drawText ("STATIC FILTER", gm.rectF (434.0f, 496.0f, 240.0f, 18.0f), juce::Justification::centredLeft, true);

                g.setColour (colour::text);
                g.setFont (font (std::clamp (15.5f * gm.s, 10.0f, 21.0f), Weight::semibold));
                g.drawText (sel.shape == 3 ? "Cut a narrow resonance" : "Isolate a frequency range",
                            gm.rectF (434.0f, 518.0f, 300.0f, 24.0f), juce::Justification::centredLeft, true);

                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (12.2f * gm.s, 8.5f, 16.0f), Weight::regular));
                g.drawText ("Adjust the bandwidth with Q.",
                            gm.rectF (434.0f, 544.0f, 300.0f, 20.0f), juce::Justification::centredLeft, true);
            }
            else
            {
                // Highlighted Dynamic sub-panel box (x=411, y=469, w=345, h=109)
                const auto dynBox = gm.rectF (411.0f, 469.0f, 345.0f, 109.0f);
                g.setColour (colour::panel.interpolatedWith (sc, sel.dyn ? 0.08f : 0.015f));
                g.fillRoundedRectangle (dynBox, 7.0f * gm.s);
                g.setColour (colour::panel.interpolatedWith (sc, sel.dyn ? 0.30f : 0.14f));
                g.drawRoundedRectangle (dynBox.reduced (0.5f), 7.0f * gm.s, 1.0f);
                if (sel.dyn)
                {
                    g.setColour (colour::panel.interpolatedWith (sc, 0.65f));
                    g.drawLine (dynBox.getX() + 12.0f * gm.sx, dynBox.getY() + 0.8f,
                                dynBox.getRight() - 12.0f * gm.sx, dynBox.getY() + 0.8f, 1.6f);
                }
            }
        }
        else
        {
            // Classic dividers between Low / Mid / High / Masters
            g.setColour (hairlineCol());
            g.drawLine (221.0f * gm.sx, 475.0f * gm.sy, 221.0f * gm.sx, 572.0f * gm.sy, 1.0f);
            g.drawLine (533.0f * gm.sx, 475.0f * gm.sy, 533.0f * gm.sx, 572.0f * gm.sy, 1.0f);
            g.drawLine (741.0f * gm.sx, 475.0f * gm.sy, 741.0f * gm.sx, 572.0f * gm.sy, 1.0f);
        }

        // 3. Footer vertical dividers & dynamic delta bar / status readout
        g.setColour (hairlineCol());
        for (float dx : { 136.0f, 325.0f, 409.0f, 793.0f })
            g.drawLine (dx * gm.sx, 605.0f * gm.sy, dx * gm.sx, 628.0f * gm.sy, 1.0f);

        const juce::String chLbl = chrome != nullptr ? chrome->currentChannelLabel() : juce::String ("Master");
        if (sixBand && ! isCutSlot (selectedSlot) && sel.shape < 3)
        {
            if (sel.dyn)
            {
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (12.8f * gm.s, 8.5f, 17.0f), Weight::semibold));
                g.drawText (utf8Delta(), gm.rectF (606.0f, 604.0f, 18.0f, 26.0f), juce::Justification::centred, false);

                const auto bar = gm.rectF (627.0f, 614.0f, 81.0f, 6.0f);
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (bar, 3.0f * gm.s);
                g.setColour (hairlineCol());
                g.drawRoundedRectangle (bar, 3.0f * gm.s, 0.9f);

                const float midX = bar.getCentreX();
                const float frac = std::clamp (liveDelta / static_cast<float> (std::max (0.1, std::abs (sel.rangeDb))), -1.0f, 1.0f);
                const float fillW = std::abs (frac) * (bar.getWidth() * 0.5f);
                if (fillW > 0.5f)
                {
                    g.setColour (sc);
                    g.fillRoundedRectangle (juce::Rectangle<float> (frac >= 0.0f ? midX : (midX - fillW), bar.getY(), fillW, bar.getHeight()), 2.0f * gm.s);
                }
                g.setColour (colour::textDim);
                g.drawLine (midX, bar.getY() - 3.0f * gm.sy, midX, bar.getBottom() + 3.0f * gm.sy, 1.2f);

                g.setColour (sc);
                g.setFont (monoFont (std::clamp (12.2f * gm.s, 8.2f, 16.0f)));
                g.drawText (formatDb (liveDelta), gm.rectF (712.0f, 604.0f, 74.0f, 26.0f), juce::Justification::centredRight, true);
            }
            else
            {
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (12.2f * gm.s, 8.5f, 16.0f), Weight::medium));
                g.drawText ("Static gain  " + utf8Middot() + "  " + chLbl,
                            gm.rectF (604.0f, 604.0f, 180.0f, 26.0f), juce::Justification::centredRight, true);
            }
        }
        else
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (12.2f * gm.s, 8.5f, 16.0f), Weight::medium));
            const juce::String desc = sixBand
                ? (isCutSlot (selectedSlot) ? juce::String ("Cut filter") : juce::String (kShapeNames[sel.shape]))
                : juce::String ("Classic  " + utf8Middot() + "  3 bands");
            g.drawText (desc + "  " + utf8Middot() + "  " + chLbl,
                        gm.rectF (499.0f, 604.0f, 285.0f, 26.0f), juce::Justification::centredRight, true);
        }
    }

    bool MrEqView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey)
        {
            if (isHelpOpen()) { setHelpOpen (false); return true; }
            if (valueOverlay != nullptr && valueOverlay->isVisible()) { valueOverlay->setVisible (false); repaint(); return true; }
            if (saveOverlay != nullptr && saveOverlay->isVisible()) { saveOverlay->setVisible (false); repaint(); return true; }
            if (deleteOverlay != nullptr && deleteOverlay->isVisible()) { deleteOverlay->setVisible (false); repaint(); return true; }
            if (isControlsDrawerOpen()) { setControlsDrawerOpen (false); return true; }
        }
        if (k.getModifiers().isCommandDown())
        {
            const auto ch = juce::CharacterFunctions::toLowerCase (k.getTextCharacter());
            if (ch == 'z')
            {
                clearSoloEverywhere();
                if (k.getModifiers().isShiftDown()) studio.redo();
                else                                studio.undo();
                refreshFromModel();
                return true;
            }
            if (ch == 'y')
            {
                clearSoloEverywhere();
                studio.redo();
                refreshFromModel();
                return true;
            }
        }
        return false;
    }
}
