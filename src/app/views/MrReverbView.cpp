#include "MrReverbView.h"

#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../Theme.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr double kPi = std::numbers::pi;
        constexpr double kTau = 2.0 * std::numbers::pi;
        constexpr float kDialStartDeg = -139.0f;
        constexpr float kDialSweepDeg = 278.0f;

        constexpr std::array<int, 8> kMainDialIndices {
            dsp::mrReverb::sizeIndex,
            dsp::mrReverb::dampingIndex,
            dsp::mrReverb::widthIndex,
            dsp::mrReverb::predelayIndex,
            dsp::mrReverb::lowCutIndex,
            dsp::mrReverb::brightIndex,
            dsp::mrReverb::characterIndex,
            dsp::mrReverb::mixIndex
        };

        constexpr std::array<int, 6> kRoomRow {
            dsp::mrReverb::attackIndex,
            dsp::mrReverb::earlyIndex,
            dsp::mrReverb::earlyWidthIndex,
            dsp::mrReverb::diffusionIndex,
            dsp::mrReverb::distanceIndex,
            dsp::mrReverb::rateIndex
        };

        constexpr std::array<int, 6> kTimingRow {
            dsp::mrReverb::syncIndex,
            dsp::mrReverb::feedbackIndex,
            dsp::mrReverb::duckIndex,
            dsp::mrReverb::recoverIndex,
            dsp::mrReverb::modIndex,
            dsp::mrReverb::modHzIndex
        };

        constexpr std::array<int, 5> kFiltersRow {
            dsp::mrReverb::inputHPIndex,
            dsp::mrReverb::inputLPIndex,
            dsp::mrReverb::diffFreqIndex,
            dsp::mrReverb::diffGainIndex,
            dsp::mrReverb::postQIndex
        };

        constexpr std::array<int, 6> kDecayEqRow {
            dsp::mrReverb::decayLowHzIndex,
            dsp::mrReverb::decayLowIndex,
            dsp::mrReverb::decayMidHzIndex,
            dsp::mrReverb::decayMidIndex,
            dsp::mrReverb::decayHighHzIndex,
            dsp::mrReverb::decayHighIndex
        };

        constexpr std::array<int, 6> kPostEqRow {
            dsp::mrReverb::postLowHzIndex,
            dsp::mrReverb::postLowIndex,
            dsp::mrReverb::postMidHzIndex,
            dsp::mrReverb::postMidIndex,
            dsp::mrReverb::postHighHzIndex,
            dsp::mrReverb::postHighIndex
        };

        float paramToNorm (const dsp::ParamSpec& sp, float value) noexcept
        {
            const float v = std::clamp (value, sp.min, sp.max);
            if (sp.logarithmic && sp.min > 0.0f && sp.max > sp.min)
                return std::clamp (std::log (v / sp.min) / std::log (sp.max / sp.min), 0.0f, 1.0f);
            const float span = std::max (1.0e-6f, sp.max - sp.min);
            return std::clamp ((v - sp.min) / span, 0.0f, 1.0f);
        }

        float normToParam (const dsp::ParamSpec& sp, float norm) noexcept
        {
            const float n = std::clamp (norm, 0.0f, 1.0f);
            float raw = sp.min;
            if (sp.logarithmic && sp.min > 0.0f && sp.max > sp.min)
                raw = sp.min * std::pow (sp.max / sp.min, n);
            else
                raw = sp.min + (sp.max - sp.min) * n;
            if (dsp::choiceCount (sp) > 0)
                raw = std::round (raw);
            return std::clamp (raw, sp.min, sp.max);
        }

        float paramStep (int paramIndex, bool fine) noexcept
        {
            const auto& sp = dsp::mrReverb::specs()[static_cast<size_t> (paramIndex)];
            if (dsp::choiceCount (sp) > 0)
                return 1.0f;
            const std::string_view unit (sp.unit);
            if (unit == "%")
                return fine ? 0.001f : 0.01f;
            if (paramIndex == dsp::mrReverb::modHzIndex)
                return fine ? 0.01f : 0.05f;
            if (paramIndex == dsp::mrReverb::spaceIndex)
                return fine ? 0.01f : 0.05f;
            if (paramIndex == dsp::mrReverb::postQIndex)
                return fine ? 0.01f : 0.1f;
            if (unit == "Hz")
                return fine ? 1.0f : 5.0f;
            if (unit == "ms")
                return fine ? 0.1f : 1.0f;
            return fine ? 0.1f : 0.5f;
        }

        juce::Point<float> dialPoint (float cx, float cy, float r, float degFromTop) noexcept
        {
            const float rad = degFromTop * static_cast<float> (kPi / 180.0);
            return { cx + r * std::sin (rad), cy - r * std::cos (rad) };
        }

        void drawDialArc (juce::Graphics& g, float cx, float cy, float r,
                          float startDeg, float endDeg, juce::Colour col, float strokeW)
        {
            if (std::abs (endDeg - startDeg) < 0.05f)
                return;
            juce::Path p;
            const float a0 = startDeg * static_cast<float> (kPi / 180.0);
            const float a1 = endDeg * static_cast<float> (kPi / 180.0);
            p.addCentredArc (cx, cy, r, r, 0.0f, a0, a1, true);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void computeFft129 (const std::array<float, static_cast<size_t> (dsp::mrReverb::telemetryRingSize)>& ring,
                            double sampleRate,
                            std::array<float, 129>& outNorm) noexcept
        {
            constexpr int N = dsp::mrReverb::telemetryRingSize;
            std::array<float, N> re {};
            std::array<float, N> im {};
            for (int i = 0; i < N; ++i)
            {
                const float win = 0.5f - 0.5f * std::cos (static_cast<float> (kTau * static_cast<double> (i) / static_cast<double> (N)));
                re[static_cast<size_t> (i)] = ring[static_cast<size_t> (i)] * win;
            }
            // In-place radix-2 Cooley-Tukey FFT
            for (int i = 1, j = 0; i < N; ++i)
            {
                int bit = N >> 1;
                while ((j & bit) != 0)
                {
                    j ^= bit;
                    bit >>= 1;
                }
                j ^= bit;
                if (i < j)
                    std::swap (re[static_cast<size_t> (i)], re[static_cast<size_t> (j)]);
            }
            for (int len = 2; len <= N; len <<= 1)
            {
                const int half = len >> 1;
                const double ang = -kTau / static_cast<double> (len);
                const float wStepRe = static_cast<float> (std::cos (ang));
                const float wStepIm = static_cast<float> (std::sin (ang));
                for (int k = 0; k < N; k += len)
                {
                    float wRe = 1.0f;
                    float wIm = 0.0f;
                    for (int j = 0; j < half; ++j)
                    {
                        const size_t i0 = static_cast<size_t> (k + j);
                        const size_t i1 = static_cast<size_t> (k + j + half);
                        const float tRe = re[i1] * wRe - im[i1] * wIm;
                        const float tIm = re[i1] * wIm + im[i1] * wRe;
                        re[i1] = re[i0] - tRe;
                        im[i1] = im[i0] - tIm;
                        re[i0] += tRe;
                        im[i0] += tIm;
                        const float nextRe = wRe * wStepRe - wIm * wStepIm;
                        wIm = wRe * wStepIm + wIm * wStepRe;
                        wRe = nextRe;
                    }
                }
            }

            std::array<float, N / 2> mag {};
            const float normScale = 4.0f / static_cast<float> (N);
            for (int k = 0; k < N / 2; ++k)
                mag[static_cast<size_t> (k)] = std::hypot (re[static_cast<size_t> (k)], im[static_cast<size_t> (k)]) * normScale;

            const double sr = std::max (8000.0, sampleRate);
            for (int k = 0; k < 129; ++k)
            {
                const double freq = 20.0 * std::pow (1000.0, static_cast<double> (k) / 128.0);
                const double bin = freq * static_cast<double> (N) / sr;
                const int b0 = std::clamp (static_cast<int> (std::floor (bin)), 0, (N / 2) - 2);
                const float frac = static_cast<float> (std::clamp (bin - static_cast<double> (b0), 0.0, 1.0));
                float m = mag[static_cast<size_t> (b0)] + (mag[static_cast<size_t> (b0 + 1)] - mag[static_cast<size_t> (b0)]) * frac;
                const int jLo = std::clamp (static_cast<int> (std::ceil (bin * 0.97)), 0, (N / 2) - 1);
                const int jHi = std::clamp (static_cast<int> (std::floor (bin * 1.03)), 0, (N / 2) - 1);
                for (int j = jLo; j <= jHi; ++j)
                    m = std::max (m, mag[static_cast<size_t> (j)]);
                const float db = 20.0f * std::log10 (std::max (1.0e-7f, m));
                outNorm[static_cast<size_t> (k)] = std::clamp ((db + 88.0f) / 82.0f, 0.0f, 1.0f);
            }
        }
    }

    // ---------------------------------------------------------------------- PillButton
    struct MrReverbView::PillButton final : public juce::Button
    {
        PillButton (const juce::String& labelText, std::function<juce::Colour()> activeColourFn)
            : juce::Button (labelText), activeColour (std::move (activeColourFn))
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (labelText);
        }

        void setActiveState (bool on)
        {
            if (active != on)
            {
                active = on;
                repaint();
            }
        }

        void setLabel (const juce::String& t)
        {
            if (getButtonText() != t)
            {
                setButtonText (t);
                repaint();
            }
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::min (6.0f, r.getHeight() * 0.25f);
            const auto accentCol = activeColour ? activeColour() : colour::accent;
            juce::Colour bg = active ? accentCol
                                     : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
            if (! isEnabled())
                bg = bg.withMultipliedAlpha (0.45f);
            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            const auto border = hasKeyboardFocus (false) ? colour::accent : (active ? accentCol : colour::hairline);
            g.setColour (border);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const auto txtCol = active ? ui::textOnColour (accentCol)
                                       : (isEnabled() ? colour::text : colour::textFaint);
            g.setColour (txtCol);
            const float fontH = std::clamp (r.getHeight() * 0.47f, 8.5f, 16.0f);
            g.setFont (font (fontH, Weight::semibold));
            g.drawFittedText (getButtonText(), r.reduced (4.0f, 1.0f).toNearestInt(), juce::Justification::centred, 1, 0.78f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        std::function<juce::Colour()> activeColour;
        bool active = false;
    };

    // ---------------------------------------------------------------------- FooterTextButton
    struct MrReverbView::FooterTextButton final : public juce::Button
    {
        FooterTextButton (const juce::String& labelText, std::optional<tabler::Icon> ic = std::nullopt, bool dimDefault = false)
            : juce::Button (labelText), icon (ic), muted (dimDefault)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (labelText);
        }

        void setRightValueText (const juce::String& val)
        {
            if (rightValue != val)
            {
                rightValue = val;
                repaint();
            }
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::min (6.0f, r.getHeight() * 0.25f);
            if (highlighted || down)
            {
                g.setColour (down ? colour::controlDown : colour::controlHover.withAlpha (0.65f));
                g.fillRoundedRectangle (r, rad);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r, rad, 1.6f);
            }

            if (rightValue.isNotEmpty())
            {
                const float fH = std::clamp (r.getHeight() * 0.46f, 8.5f, 15.0f);
                g.setColour (colour::textDim);
                g.setFont (font (fH, Weight::medium));
                g.drawText (getButtonText(), r.reduced (4.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft, true);
                g.setColour (colour::text);
                g.setFont (monoFont (fH));
                g.drawText (rightValue, r.reduced (4.0f, 0.0f).toNearestInt(), juce::Justification::centredRight, true);
                return;
            }

            auto area = r.reduced (2.0f, 0.0f);
            const auto col = ! isEnabled() ? colour::textFaint
                                           : (muted ? colour::textDim : colour::text);
            const float fH = std::clamp (r.getHeight() * 0.46f, 8.0f, 15.0f);
            const bool showIcon = icon.has_value() && r.getWidth() >= 44.0f;
            if (showIcon)
            {
                const float icSz = std::clamp (r.getHeight() * 0.54f, 10.0f, 16.0f);
                const auto icBox = area.removeFromLeft (icSz + 3.0f).withSizeKeepingCentre (icSz, icSz);
                tabler::draw (g, *icon, icBox, isEnabled() ? colour::textDim : colour::textFaint, 1.7f);
                area.removeFromLeft (2.0f);
            }
            g.setColour (col);
            g.setFont (font (fH, Weight::semibold));
            g.drawFittedText (getButtonText(), area.toNearestInt(),
                              showIcon ? juce::Justification::centredLeft : juce::Justification::centred, 1, 0.65f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        std::optional<tabler::Icon> icon;
        bool muted = false;
        juce::String rightValue;
    };

    // ---------------------------------------------------------------------- FooterIconButton
    struct MrReverbView::FooterIconButton final : public juce::Button
    {
        FooterIconButton (const juce::String& name, tabler::Icon ic)
            : juce::Button (name), icon (ic)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (name);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::min (6.0f, r.getHeight() * 0.25f);
            if (highlighted || down)
            {
                g.setColour (down ? colour::controlDown : colour::controlHover.withAlpha (0.65f));
                g.fillRoundedRectangle (r, rad);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r, rad, 1.6f);
            }
            const float sz = std::clamp (std::min (r.getWidth(), r.getHeight()) * 0.62f, 11.0f, 18.0f);
            tabler::draw (g, icon, r.withSizeKeepingCentre (sz, sz),
                          isEnabled() ? colour::textDim : colour::textFaint.withAlpha (0.45f), 1.8f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        tabler::Icon icon;
    };

    // ---------------------------------------------------------------------- DialWidget
    struct MrReverbView::DialWidget final : public juce::Component, public juce::SettableTooltipClient
    {
        DialWidget (MrReverbView& o, int idx, bool isMainRow)
            : owner (o), paramIdx (idx), mainRow (isMainRow)
        {
            const auto& sp = dsp::mrReverb::specs()[static_cast<size_t> (paramIdx)];
            setWantsKeyboardFocus (true);
            setTitle (sp.name);
            setTooltip (juce::String (sp.name) + " (drag vertically, Shift for fine, double-click to reset, click readout for exact entry)");
        }

        void paint (juce::Graphics& g) override
        {
            const auto& sp = dsp::mrReverb::specs()[static_cast<size_t> (paramIdx)];
            const auto b = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const bool active = ! owner.bypassed;
            const auto baseCol = owner.dialColourForParam (paramIdx);
            const auto arcCol = active ? baseCol : colour::raised.interpolatedWith (colour::text, 0.42f);

            const float cx = b.getCentreX();
            const float r = std::clamp ((mainRow ? 28.0f : 25.0f) * s, 12.0f, 56.0f);
            const float labelH = std::clamp (17.0f * s, 10.0f, 32.0f);
            const float pillH = std::clamp (20.0f * s, 12.0f, 38.0f);
            const float cy = b.getY() + labelH + r + std::clamp (11.0f * s, 4.0f, 22.0f);
            dialCentre = { cx, cy };
            dialRadius = r;

            // Label
            g.setColour (active ? colour::text : colour::text.interpolatedWith (colour::textDim, 0.6f));
            g.setFont (font (std::clamp ((s < 0.70f ? 13.5f : 12.5f) * s, 8.5f, 24.0f), Weight::semibold));
            g.drawFittedText (sp.name,
                              juce::Rectangle<int> (juce::roundToInt (b.getX()), juce::roundToInt (b.getY()),
                                                    juce::roundToInt (b.getWidth()), juce::roundToInt (labelH)),
                              juce::Justification::centred, 1, 0.75f);

            // Radial tick marks
            const int ticks = s < 0.70f ? 8 : 32;
            const auto minorTickCol = colour::raised.interpolatedWith (colour::text, 0.34f);
            for (int k = 0; k <= ticks; ++k)
            {
                const float deg = kDialStartDeg + kDialSweepDeg * static_cast<float> (k) / static_cast<float> (ticks);
                const bool major = (s < 0.70f) || (k % 4 == 0);
                const auto p0 = dialPoint (cx, cy, r + 3.4f * s, deg);
                const auto p1 = dialPoint (cx, cy, r + (major ? 6.6f : 4.6f) * s, deg);
                g.setColour (major ? colour::textDim : minorTickCol);
                g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.7f, (major ? 1.2f : 0.8f) * s));
            }

            // Track & value arc
            const float val = owner.cachedParams[static_cast<size_t> (paramIdx)];
            const float norm = paramToNorm (sp, val);
            const float angleDeg = kDialStartDeg + kDialSweepDeg * norm;
            const bool bipolar = (sp.min < 0.0f && sp.max > 0.0f);
            const float zeroDeg = bipolar ? (kDialStartDeg + kDialSweepDeg * paramToNorm (sp, 0.0f)) : kDialStartDeg;

            drawDialArc (g, cx, cy, r, kDialStartDeg, kDialStartDeg + kDialSweepDeg,
                         colour::raised.interpolatedWith (colour::text, 0.24f), std::max (1.6f, 2.8f * s));
            drawDialArc (g, cx, cy, r, std::min (zeroDeg, angleDeg), std::max (zeroDeg, angleDeg),
                         arcCol, std::max (1.8f, 3.0f * s));

            if (bipolar)
            {
                const auto z0 = dialPoint (cx, cy, r + 3.2f * s, zeroDeg);
                const auto z1 = dialPoint (cx, cy, r + 7.0f * s, zeroDeg);
                g.setColour (arcCol);
                g.drawLine (z0.x, z0.y, z1.x, z1.y, std::max (1.2f, 1.7f * s));
            }

            // Knob cap body (drop shadow + alloy bevel + face gradient + fine groove rings)
            g.setColour (colour::canvas.withAlpha (0.75f));
            g.fillEllipse (cx - r * 0.96f, cy - r * 0.96f + 2.2f * s, r * 1.92f, r * 1.92f);

            g.setColour (colour::canvas);
            g.fillEllipse (cx - r * 0.90f, cy - r * 0.90f, r * 1.80f, r * 1.80f);

            {
                juce::ColourGradient bevel (colour::controlHover.interpolatedWith (colour::text, 0.55f), cx, cy - r * 0.86f,
                                            colour::controlHover.interpolatedWith (colour::text, 0.26f), cx, cy + r * 0.86f, false);
                bevel.addColour (0.38, colour::controlHover.interpolatedWith (colour::text, 0.16f));
                bevel.addColour (0.68, colour::canvas);
                g.setGradientFill (bevel);
                g.fillEllipse (cx - r * 0.86f, cy - r * 0.86f, r * 1.72f, r * 1.72f);
            }

            g.setColour (colour::controlHover);
            g.fillEllipse (cx - r * 0.80f, cy - r * 0.80f, r * 1.60f, r * 1.60f);

            {
                juce::ColourGradient face (colour::controlHover.interpolatedWith (colour::text, 0.14f), cx - r * 0.12f, cy - r * 0.30f,
                                           colour::controlHover.interpolatedWith (colour::canvas, 0.45f), cx, cy + r * 0.75f, true);
                g.setGradientFill (face);
                g.fillEllipse (cx - r * 0.75f, cy - r * 0.75f, r * 1.50f, r * 1.50f);
            }
            g.setColour (colour::controlHover.interpolatedWith (colour::text, 0.14f));
            g.drawEllipse (cx - r * 0.70f, cy - r * 0.70f, r * 1.40f, r * 1.40f, 0.7f);

            // Pointer + arc indicator dot
            const auto pt0 = dialPoint (cx, cy, r * 0.23f, angleDeg);
            const auto pt1 = dialPoint (cx, cy, r * 0.66f, angleDeg);
            g.setColour (colour::canvas);
            g.drawLine (pt0.x, pt0.y, pt1.x, pt1.y, std::max (2.0f, 3.3f * s));
            g.setColour (active ? colour::text : colour::textDim);
            g.drawLine (pt0.x, pt0.y, pt1.x, pt1.y, std::max (1.4f, 2.3f * s));

            const auto dot = dialPoint (cx, cy, r, angleDeg);
            const float dotR = std::max (1.6f, 2.5f * s);
            g.setColour (arcCol);
            g.fillEllipse (dot.x - dotR, dot.y - dotR, dotR * 2.0f, dotR * 2.0f);
            g.setColour (colour::canvas);
            g.drawEllipse (dot.x - dotR, dot.y - dotR, dotR * 2.0f, dotR * 2.0f, 0.9f);

            if (hasKeyboardFocus (false) || hoveringDial)
            {
                g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::accent.withAlpha (0.55f));
                g.drawEllipse (cx - r - 5.0f * s, cy - r - 5.0f * s, (r + 5.0f * s) * 2.0f, (r + 5.0f * s) * 2.0f,
                               hasKeyboardFocus (false) ? 1.8f : 1.2f);
            }

            // Readout pill
            const float pillW = std::min (b.getWidth() - 4.0f, (mainRow ? 95.0f : 96.0f) * s);
            pillBounds = juce::Rectangle<float> (cx - pillW * 0.5f, b.getBottom() - pillH - 1.0f, pillW, pillH);
            const float pillRad = std::clamp (4.5f * s, 2.5f, 8.0f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (pillBounds, pillRad);
            g.setColour (hoveringPill ? colour::accent : colour::hairline);
            g.drawRoundedRectangle (pillBounds.reduced (0.5f), pillRad, 1.0f);

            juce::String readoutText;
            if (paramIdx == dsp::mrReverb::predelayIndex && static_cast<int> (std::lround (owner.cachedParams[dsp::mrReverb::syncIndex])) > 0)
                readoutText = formatParamValue (dsp::mrReverb::syncIndex, owner.cachedParams[dsp::mrReverb::syncIndex]);
            else
                readoutText = formatParamValue (paramIdx, val);

            g.setColour (active ? owner.readableTone (baseCol) : colour::text.interpolatedWith (colour::textDim, 0.65f));
            g.setFont (monoFont (std::clamp (12.0f * s, 8.5f, 22.0f)));
            g.drawFittedText (readoutText, pillBounds.reduced (3.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.75f);
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const bool overP = pillBounds.contains (e.position);
            const bool overD = ! overP && e.position.getDistanceFrom (dialCentre) <= dialRadius + 9.0f;
            if (overP != hoveringPill || overD != hoveringDial)
            {
                hoveringPill = overP;
                hoveringDial = overD;
                setMouseCursor (overP ? juce::MouseCursor::PointingHandCursor
                                      : overD ? juce::MouseCursor::UpDownResizeCursor
                                              : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoveringPill || hoveringDial)
            {
                hoveringPill = false;
                hoveringDial = false;
                setMouseCursor (juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown())
                return;
            grabKeyboardFocus();
            if (pillBounds.contains (e.position))
            {
                owner.openNumericEntryOverlay ({ paramIdx });
                return;
            }
            dragging = true;
            gestureStarted = false;
            dragStartY = e.position.y;
            const auto& sp = dsp::mrReverb::specs()[static_cast<size_t> (paramIdx)];
            dragStartNorm = paramToNorm (sp, owner.cachedParams[static_cast<size_t> (paramIdx)]);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float deltaY = dragStartY - e.position.y;
            if (! gestureStarted && std::abs (deltaY) < 2.0f)
                return;
            if (! gestureStarted)
            {
                gestureStarted = true;
                owner.beginParamGesture (paramIdx);
            }
            const float sens = (e.mods.isShiftDown() ? 8.0f : 1.0f) * 162.0f * std::max (0.5f, owner.currentScale());
            const auto& sp = dsp::mrReverb::specs()[static_cast<size_t> (paramIdx)];
            const float nextVal = normToParam (sp, dragStartNorm + deltaY / sens);
            owner.setParamValue (paramIdx, nextVal, false);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging && gestureStarted)
                owner.endParamGesture (paramIdx);
            dragging = false;
            gestureStarted = false;
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (pillBounds.contains (e.position))
                return;
            const auto& sp = dsp::mrReverb::specs()[static_cast<size_t> (paramIdx)];
            owner.setParamValue (paramIdx, sp.defaultValue, true);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (std::abs (w.deltaY) < 1.0e-4f)
                return;
            const float dir = w.deltaY > 0.0f ? 1.0f : -1.0f;
            const float step = paramStep (paramIdx, e.mods.isShiftDown());
            owner.setParamValue (paramIdx, owner.cachedParams[static_cast<size_t> (paramIdx)] + dir * step, true);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const auto& sp = dsp::mrReverb::specs()[static_cast<size_t> (paramIdx)];
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.openNumericEntryOverlay ({ paramIdx });
                return true;
            }
            const juce::juce_wchar ch = k.getTextCharacter();
            if ((ch >= '0' && ch <= '9') || ch == '-' || ch == '+')
            {
                owner.openNumericEntryOverlay ({ paramIdx });
                return true;
            }
            const bool fine = k.getModifiers().isShiftDown();
            const float step = paramStep (paramIdx, fine);
            const float cur = owner.cachedParams[static_cast<size_t> (paramIdx)];
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                owner.setParamValue (paramIdx, cur + step, true);
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.setParamValue (paramIdx, cur - step, true);
                return true;
            }
            if (k == juce::KeyPress::pageUpKey)
            {
                owner.setParamValue (paramIdx, cur + 10.0f * step, true);
                return true;
            }
            if (k == juce::KeyPress::pageDownKey)
            {
                owner.setParamValue (paramIdx, cur - 10.0f * step, true);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.setParamValue (paramIdx, sp.min, true);
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                owner.setParamValue (paramIdx, sp.max, true);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrReverbView& owner;
        int paramIdx = 0;
        bool mainRow = true;
        juce::Point<float> dialCentre {};
        float dialRadius = 26.0f;
        juce::Rectangle<float> pillBounds {};
        bool hoveringDial = false;
        bool hoveringPill = false;
        bool dragging = false;
        bool gestureStarted = false;
        float dragStartY = 0.0f;
        float dragStartNorm = 0.0f;
    };

    // ---------------------------------------------------------------------- SpaceDialWidget
    struct MrReverbView::SpaceDialWidget final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit SpaceDialWidget (MrReverbView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Space decay time");
            setTooltip ("Space nominal decay time (drag ring for manual time, click center digits for exact seconds, double-click to reset)");
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float cx = b.getCentreX();
            const float cy = b.getCentreY();
            const float r = std::clamp (std::min (b.getWidth(), b.getHeight()) * 0.39f, 26.0f, 120.0f);
            centerPt = { cx, cy };
            ringR = r;

            const auto& sp = dsp::mrReverb::specs()[dsp::mrReverb::spaceIndex];
            const double sec = dsp::mrReverb::effectiveSpaceSeconds (
                owner.cachedParams[dsp::mrReverb::sizeIndex],
                owner.cachedParams[dsp::mrReverb::spaceIndex],
                owner.cachedParams[dsp::mrReverb::followIndex] >= 0.5f);
            const float norm = paramToNorm (sp, static_cast<float> (sec));
            const float angleDeg = kDialStartDeg + kDialSweepDeg * norm;
            const auto activeCol = owner.bypassed ? colour::textDim : colour::accent;

            // 41 radial ticks (major every 5)
            for (int j = 0; j <= 40; ++j)
            {
                const float deg = kDialStartDeg + kDialSweepDeg * static_cast<float> (j) / 40.0f;
                const bool major = (j % 5 == 0);
                const auto p0 = dialPoint (cx, cy, r + 5.0f * s, deg);
                const auto p1 = dialPoint (cx, cy, r + (major ? 11.0f : 7.0f) * s, deg);
                g.setColour (major ? colour::textDim : colour::line);
                g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.8f, (major ? 1.5f : 0.85f) * s));
            }

            // Track + accent arc
            drawDialArc (g, cx, cy, r, kDialStartDeg, kDialStartDeg + kDialSweepDeg, colour::line, std::max (2.0f, 3.5f * s));
            drawDialArc (g, cx, cy, r, kDialStartDeg, angleDeg, activeCol, std::max (2.2f, 3.8f * s));

            // Multi-ring dial center
            const float rShadow = r * (55.0f / 60.0f);
            const float rAlloy  = r * (54.0f / 60.0f);
            const float rFace   = r * (50.0f / 60.0f);
            const float rWell   = r * (46.0f / 60.0f);

            g.setColour (colour::canvas.withAlpha (0.85f));
            g.fillEllipse (cx - rShadow, cy - rShadow + 2.0f * s, rShadow * 2.0f, rShadow * 2.0f);

            {
                juce::ColourGradient alloy (colour::controlHover.interpolatedWith (colour::text, 0.62f), cx, cy - rAlloy,
                                            colour::controlHover.interpolatedWith (colour::text, 0.30f), cx, cy + rAlloy, false);
                alloy.addColour (0.35, colour::controlHover.interpolatedWith (colour::text, 0.20f));
                alloy.addColour (0.68, colour::canvas);
                g.setGradientFill (alloy);
                g.fillEllipse (cx - rAlloy, cy - rAlloy, rAlloy * 2.0f, rAlloy * 2.0f);
            }
            {
                juce::ColourGradient face (colour::controlHover.interpolatedWith (colour::text, 0.14f), cx, cy - rFace * 0.4f,
                                           colour::controlHover.interpolatedWith (colour::canvas, 0.45f), cx, cy + rFace, true);
                g.setGradientFill (face);
                g.fillEllipse (cx - rFace, cy - rFace, rFace * 2.0f, rFace * 2.0f);
            }
            g.setColour (colour::canvas);
            g.fillEllipse (cx - rWell, cy - rWell, rWell * 2.0f, rWell * 2.0f);
            g.setColour (colour::hairline);
            g.drawEllipse (cx - rWell, cy - rWell, rWell * 2.0f, rWell * 2.0f, 1.0f);

            // Pointer notch on bezel + dot on arc
            const auto np0 = dialPoint (cx, cy, r * (47.0f / 60.0f), angleDeg);
            const auto np1 = dialPoint (cx, cy, r * (55.0f / 60.0f), angleDeg);
            g.setColour (colour::text);
            g.drawLine (np0.x, np0.y, np1.x, np1.y, std::max (1.8f, 3.0f * s));

            const auto dot = dialPoint (cx, cy, r, angleDeg);
            const float dotR = std::max (2.2f, 3.8f * s);
            g.setColour (activeCol);
            g.fillEllipse (dot.x - dotR, dot.y - dotR, dotR * 2.0f, dotR * 2.0f);
            g.setColour (colour::canvas);
            g.drawEllipse (dot.x - dotR, dot.y - dotR, dotR * 2.0f, dotR * 2.0f, 1.0f);

            // Center digits + DECAY caption
            centerHit = juce::Rectangle<float> (cx - rWell * 0.82f, cy - 18.0f * s, rWell * 1.64f, 32.0f * s);
            g.setColour (colour::text);
            g.setFont (font (std::clamp (22.0f * s, 11.5f, 44.0f), Weight::semibold));
            g.drawFittedText (juce::String (sec, 2) + " s", centerHit.toNearestInt(), juce::Justification::centred, 1, 0.78f);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (9.8f * s, 7.5f, 18.0f), Weight::semibold));
            g.drawText ("DECAY", juce::Rectangle<int> (juce::roundToInt (cx - rWell), juce::roundToInt (cy + 14.0f * s),
                                                       juce::roundToInt (rWell * 2.0f), juce::roundToInt (16.0f * s)),
                        juce::Justification::centred);

            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawEllipse (cx - r - 12.0f * s, cy - r - 12.0f * s, (r + 12.0f * s) * 2.0f, (r + 12.0f * s) * 2.0f, 1.8f);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            setMouseCursor (centerHit.contains (e.position) ? juce::MouseCursor::PointingHandCursor
                                                            : juce::MouseCursor::UpDownResizeCursor);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown())
                return;
            grabKeyboardFocus();
            if (centerHit.contains (e.position))
            {
                owner.openNumericEntryOverlay ({ dsp::mrReverb::spaceIndex });
                return;
            }
            dragging = true;
            gestureStarted = false;
            dragStartY = e.position.y;
            const auto& sp = dsp::mrReverb::specs()[dsp::mrReverb::spaceIndex];
            const double sec = dsp::mrReverb::effectiveSpaceSeconds (
                owner.cachedParams[dsp::mrReverb::sizeIndex],
                owner.cachedParams[dsp::mrReverb::spaceIndex],
                owner.cachedParams[dsp::mrReverb::followIndex] >= 0.5f);
            dragStartNorm = paramToNorm (sp, static_cast<float> (sec));
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float deltaY = dragStartY - e.position.y;
            if (! gestureStarted && std::abs (deltaY) < 2.0f)
                return;
            if (! gestureStarted)
            {
                gestureStarted = true;
                owner.beginParamGesture (dsp::mrReverb::spaceIndex);
            }
            const float sens = (e.mods.isShiftDown() ? 8.0f : 1.0f) * 162.0f * std::max (0.5f, owner.currentScale());
            const auto& sp = dsp::mrReverb::specs()[dsp::mrReverb::spaceIndex];
            const float nextSec = normToParam (sp, dragStartNorm + deltaY / sens);
            owner.setParamValue (dsp::mrReverb::spaceIndex, nextSec, false);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging && gestureStarted)
                owner.endParamGesture (dsp::mrReverb::spaceIndex);
            dragging = false;
            gestureStarted = false;
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            const auto& sp = dsp::mrReverb::specs()[dsp::mrReverb::spaceIndex];
            owner.setParamValue (dsp::mrReverb::spaceIndex, sp.defaultValue, true);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const auto& sp = dsp::mrReverb::specs()[dsp::mrReverb::spaceIndex];
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.openNumericEntryOverlay ({ dsp::mrReverb::spaceIndex });
                return true;
            }
            const double cur = dsp::mrReverb::effectiveSpaceSeconds (
                owner.cachedParams[dsp::mrReverb::sizeIndex],
                owner.cachedParams[dsp::mrReverb::spaceIndex],
                owner.cachedParams[dsp::mrReverb::followIndex] >= 0.5f);
            const float step = paramStep (dsp::mrReverb::spaceIndex, k.getModifiers().isShiftDown());
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                owner.setParamValue (dsp::mrReverb::spaceIndex, static_cast<float> (cur) + step, true);
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.setParamValue (dsp::mrReverb::spaceIndex, static_cast<float> (cur) - step, true);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.setParamValue (dsp::mrReverb::spaceIndex, sp.min, true);
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                owner.setParamValue (dsp::mrReverb::spaceIndex, sp.max, true);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrReverbView& owner;
        juce::Point<float> centerPt {};
        float ringR = 58.0f;
        juce::Rectangle<float> centerHit {};
        bool dragging = false;
        bool gestureStarted = false;
        float dragStartY = 0.0f;
        float dragStartNorm = 0.0f;
    };

    // ---------------------------------------------------------------------- DiffusionMiniPlot
    struct MrReverbView::DiffusionMiniPlot final : public juce::Component
    {
        explicit DiffusionMiniPlot (MrReverbView& o) : owner (o) {}

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (b, rad);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (b.reduced (0.5f), rad, 1.0f);

            const float padX = 11.0f * s;
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (10.5f * s, 7.5f, 18.0f), Weight::semibold));
            g.drawText ("DIFFUSION",
                        juce::Rectangle<int> (juce::roundToInt (b.getX() + padX), juce::roundToInt (b.getY() + 6.0f * s),
                                              juce::roundToInt (b.getWidth() - 2.0f * padX), juce::roundToInt (15.0f * s)),
                        juce::Justification::centredLeft);

            const float left = b.getX() + 11.0f * s;
            const float right = b.getRight() - 11.0f * s;
            const float w = std::max (20.0f, right - left);
            const float zeroY = b.getY() + b.getHeight() * 0.37f;
            const float bottomY = b.getBottom() - 10.0f * s;
            const float pxPerDb = (bottomY - zeroY) / 38.0f;

            const float diffFreq = owner.cachedParams[dsp::mrReverb::diffFreqIndex];
            const float diffGain = owner.cachedParams[dsp::mrReverb::diffGainIndex];
            const double sr = owner.currentSampleRate();

            juce::Path curve, fill;
            constexpr int steps = 90;
            for (int k = 0; k <= steps; ++k)
            {
                const float u = static_cast<float> (k) / static_cast<float> (steps);
                const float x = left + u * w;
                const double f = 100.0 * std::pow (200.0, static_cast<double> (u));
                const double db = dsp::mrReverb::diffusionShelfMagnitudeDb (f, diffFreq, diffGain, sr);
                const float y = std::clamp (zeroY - static_cast<float> (db) * pxPerDb, b.getY() + 18.0f * s, bottomY);
                if (k == 0)
                {
                    curve.startNewSubPath (x, y);
                    fill.startNewSubPath (x, y);
                }
                else
                {
                    curve.lineTo (x, y);
                    fill.lineTo (x, y);
                }
            }
            fill.lineTo (right, bottomY);
            fill.lineTo (left, bottomY);
            fill.closeSubPath();

            const auto violet = owner.tokenViolet();
            juce::ColourGradient grad (violet.withAlpha (0.28f), left, zeroY, violet.withAlpha (0.04f), left, bottomY, false);
            g.setGradientFill (grad);
            g.fillPath (fill);

            g.setColour (violet);
            g.strokePath (curve, juce::PathStrokeType (std::max (1.4f, 2.0f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            const float dotU = static_cast<float> (std::clamp (std::log (std::max (100.0f, diffFreq) / 100.0f) / std::log (200.0f), 0.0f, 1.0f));
            const float dotX = left + dotU * w;
            const float dotY = std::clamp (zeroY - diffGain * 0.5f * pxPerDb, b.getY() + 18.0f * s, bottomY);
            const float dotR = std::clamp (4.5f * s, 2.5f, 7.5f);
            g.setColour (violet);
            g.fillEllipse (dotX - dotR, dotY - dotR, dotR * 2.0f, dotR * 2.0f);
            g.setColour (colour::canvas);
            g.drawEllipse (dotX - dotR, dotY - dotR, dotR * 2.0f, dotR * 2.0f, 1.0f);
        }

        MrReverbView& owner;
    };

    // ---------------------------------------------------------------------- AnalyzerCanvas
    // Plot well logical bounds inside MrReverbView: x = 23, y = 114, w = 700, h = 205
    struct MrReverbView::AnalyzerCanvas final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit AnalyzerCanvas (MrReverbView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Reverb analyzer and EQ display");
            setTooltip ("Reflections: drag gold marker for pre-delay, violet handle for early/late. Decay EQ / Post EQ: drag nodes, double-click for values, scroll middle Post node for Q.");
        }

        [[nodiscard]] juce::Point<float> logicalToLocal (float lx, float ly) const noexcept
        {
            const float sx = static_cast<float> (getWidth()) / 700.0f;
            const float sy = static_cast<float> (getHeight()) / 205.0f;
            return { (lx - 23.0f) * sx, (ly - 114.0f) * sy };
        }

        [[nodiscard]] juce::Point<float> localToLogical (juce::Point<float> p) const noexcept
        {
            const float sx = 700.0f / std::max (1.0f, static_cast<float> (getWidth()));
            const float sy = 205.0f / std::max (1.0f, static_cast<float> (getHeight()));
            return { 23.0f + p.x * sx, 114.0f + p.y * sy };
        }

        [[nodiscard]] std::array<juce::Point<float>, 2> reflectionHandlesLogical (const std::array<float, static_cast<size_t> (dsp::mrReverb::paramCount)>& pv,
                                                                                   double preMs) const noexcept
        {
            const double cut = std::max (140.0, preMs + 128.0);
            const double tailSec = dsp::mrReverb::effectiveTailSeconds (
                pv[dsp::mrReverb::sizeIndex], pv[dsp::mrReverb::spaceIndex],
                pv[dsp::mrReverb::followIndex] >= 0.5f, pv[dsp::mrReverb::rateIndex]);
            const float preX = static_cast<float> (48.0 + 300.0 * preMs / cut);
            const float atkFactor = pv[dsp::mrReverb::attackIndex] > 0.01f
                ? (0.15f + 0.85f * std::clamp (static_cast<float> ((cut - preMs - 24.0) / std::max (1.0f, pv[dsp::mrReverb::attackIndex])), 0.0f, 1.0f))
                : 1.0f;
            const float envAtCut = std::exp (-3.65f * static_cast<float> (std::max (0.0, cut - preMs - 27.0) / std::max (50.0, tailSec * 1000.0))) * atkFactor;
            const float earlyY = 206.0f - 69.0f * (1.0f - pv[dsp::mrReverb::earlyIndex] * 0.8f) * envAtCut;
            return { juce::Point<float> (preX, 208.0f), juce::Point<float> (348.0f, earlyY) };
        }

        [[nodiscard]] juce::Point<float> eqNodeLogical (int gMode, int bandIndex) const noexcept
        {
            const int base = (gMode == 1 ? dsp::mrReverb::decayLowHzIndex : dsp::mrReverb::postLowHzIndex) + 2 * bandIndex;
            const float hz = owner.cachedParams[static_cast<size_t> (base)];
            const float amt = owner.cachedParams[static_cast<size_t> (base + 1)];
            const float x = static_cast<float> (eqFreqToLogicalX (hz));
            const float y = static_cast<float> (gMode == 1 ? decayMultToLogicalY (amt) : postGainToLogicalY (amt));
            return { x, y };
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float rad = std::clamp (7.0f * s, 3.0f, 12.0f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (b, rad);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (b.reduced (0.5f), rad, 1.0f);

            g.saveState();
            g.reduceClipRegion (getLocalBounds().reduced (1));

            const auto thinGrid = colour::canvas.interpolatedWith (colour::text, 0.105f);
            const auto guideGrid = colour::canvas.interpolatedWith (colour::text, 0.19f);
            const auto aqua = owner.tokenAqua();
            const auto blue = owner.tokenBlue();
            const auto gold = owner.tokenGold();
            const auto violet = owner.tokenViolet();

            if (owner.graphMode == 0)
            {
                paintReflections (g, s, thinGrid, guideGrid, aqua, gold, violet);
            }
            else
            {
                paintEqView (g, s, thinGrid, guideGrid, aqua, blue, gold);
            }

            g.restoreState();
        }

        void paintReflections (juce::Graphics& g, float s,
                               juce::Colour thinGrid, juce::Colour guideGrid,
                               juce::Colour aqua, juce::Colour gold, juce::Colour violet)
        {
            const bool frozen = owner.holdEnabled && owner.heldSnapshot.has_value();
            const auto& pv = frozen ? owner.heldSnapshot->params : owner.cachedParams;
            const double preMs = frozen ? owner.heldSnapshot->preMs
                                        : dsp::mrReverb::effectivePreDelayMs (
                                            pv[dsp::mrReverb::predelayIndex],
                                            static_cast<int> (std::lround (pv[dsp::mrReverb::syncIndex])),
                                            owner.currentBpm());
            const double tailSec = dsp::mrReverb::effectiveTailSeconds (
                pv[dsp::mrReverb::sizeIndex], pv[dsp::mrReverb::spaceIndex],
                pv[dsp::mrReverb::followIndex] >= 0.5f, pv[dsp::mrReverb::rateIndex]);
            const double cut = std::max (140.0, preMs + 128.0);
            const double end = std::max (cut + 100.0, preMs + tailSec * 1000.0);

            auto timeToX = [&] (double tMs) -> float
            {
                const double lx = tMs < cut
                    ? (48.0 + 300.0 * tMs / cut)
                    : (348.0 + 350.0 * (tMs - cut) / std::max (1.0, end - cut));
                return logicalToLocal (static_cast<float> (lx), 208.0f).x;
            };

            const float leftX = logicalToLocal (48.0f, 208.0f).x;
            const float rightX = logicalToLocal (698.0f, 208.0f).x;
            const float centerY = logicalToLocal (48.0f, 208.0f).y;
            const float topY = logicalToLocal (48.0f, 128.0f).y;
            const float botY = logicalToLocal (48.0f, 290.0f).y;

            // Horizontal grid
            g.setColour (thinGrid);
            for (int dir : { -1, 1 })
                for (int k = 1; k <= 3; ++k)
                {
                    const float y = logicalToLocal (48.0f, 208.0f + static_cast<float> (dir * k * 25)).y;
                    g.drawLine (leftX, y, rightX, y, 1.0f);
                }

            // Vertical time ticks + labels
            g.setFont (font (std::clamp (10.5f * s, 7.5f, 18.0f), Weight::medium));
            for (int i = 0; i <= 6; ++i)
            {
                const double tMs = i < 3 ? (static_cast<double> (i) * cut / 3.0)
                                         : (cut + (end - cut) * static_cast<double> (i - 3) / 3.0);
                const float x = timeToX (tMs);
                g.setColour (thinGrid);
                g.drawLine (x, topY, x, botY, 1.0f);
                g.setColour (colour::textDim);
                const juce::String tickLabel = tMs < 500.0
                    ? (juce::String (juce::roundToInt (tMs)) + " ms")
                    : (juce::String (tMs / 1000.0, 2) + " s");
                const float labelY = logicalToLocal (48.0f, 294.0f).y;
                g.drawText (tickLabel,
                            juce::Rectangle<int> (juce::roundToInt (x - 28.0f * s), juce::roundToInt (labelY),
                                                  juce::roundToInt (56.0f * s), juce::roundToInt (18.0f * s)),
                            juce::Justification::centred, false);
            }

            // Late-field envelopes + depth ribbons + early taps + impulse bars
            owner.ensureImpulseTrace();
            const auto& trace = frozen ? owner.heldSnapshot->trace : owner.cachedTrace;
            const float originLx = static_cast<float> (preMs + 23.0 < cut
                ? (48.0 + 300.0 * (preMs + 23.0) / cut)
                : (348.0 + 350.0 * (preMs + 23.0 - cut) / std::max (1.0, end - cut)));
            const float sy = static_cast<float> (getHeight()) / 205.0f;

            for (int c = 0; c < 2; ++c)
            {
                const float dir = c == 0 ? -1.0f : 1.0f;
                const auto col = c == 0 ? violet : aqua;
                const float floorLy = 208.0f + dir * 2.0f;
                const float floorY = logicalToLocal (48.0f, floorLy).y;

                juce::Path envStroke, envFill;
                constexpr int steps = 200;
                for (int k = 0; k <= steps; ++k)
                {
                    const float lx = originLx + (698.0f - originLx) * static_cast<float> (k) / static_cast<float> (steps);
                    const double tMs = lx < 348.0f
                        ? (static_cast<double> (lx - 48.0f) * cut / 300.0)
                        : (cut + static_cast<double> (lx - 348.0f) * (end - cut) / 350.0);
                    const float atkMul = pv[dsp::mrReverb::attackIndex] > 0.01f
                        ? (0.15f + 0.85f * std::clamp (static_cast<float> ((tMs - preMs - 24.0) / std::max (1.0f, pv[dsp::mrReverb::attackIndex])), 0.0f, 1.0f))
                        : 1.0f;
                    const float env = std::exp (-3.65f * static_cast<float> (std::max (0.0, tMs - preMs - 27.0) / std::max (50.0, tailSec * 1000.0))) * atkMul;
                    const float ly = floorLy + dir * env * (69.0f - 10.0f * static_cast<float> (c)) * (1.0f - pv[dsp::mrReverb::earlyIndex] * 0.8f);
                    const auto pt = logicalToLocal (lx, ly);
                    if (k == 0)
                    {
                        envStroke.startNewSubPath (pt);
                        envFill.startNewSubPath (pt);
                    }
                    else
                    {
                        envStroke.lineTo (pt);
                        envFill.lineTo (pt);
                    }
                }
                const auto endFloor = logicalToLocal (698.0f, floorLy);
                const auto startFloor = logicalToLocal (originLx, floorLy);
                envFill.lineTo (endFloor);
                envFill.lineTo (startFloor);
                envFill.closeSubPath();

                if (c == 0)
                {
                    juce::ColourGradient tailGrad (violet.withAlpha (0.44f), startFloor.x, topY,
                                                   colour::band4.withAlpha (0.04f), startFloor.x, floorY, false);
                    g.setGradientFill (tailGrad);
                }
                else
                {
                    juce::ColourGradient lowerGrad (colour::band3.withAlpha (0.04f), startFloor.x, floorY,
                                                    aqua.withAlpha (0.40f), startFloor.x, botY, false);
                    g.setGradientFill (lowerGrad);
                }
                g.fillPath (envFill);

                // The song in the room: what went in t ago, under the tail's own fall (ADR-0209)
                if (! frozen)
                {
                    const auto trailAt = [&] (double secondsAgo)
                    {
                        const double tMs = secondsAgo * 1000.0;
                        const float env = std::exp (-3.65f * static_cast<float> (std::max (0.0, tMs - preMs - 27.0) / std::max (50.0, tailSec * 1000.0)));
                        return dir * env * (69.0f - 10.0f * static_cast<float> (c)) * sy * ui::LiveLevels::fraction (owner.levels.inputAgo (secondsAgo, c));
                    };
                    const float cutX = timeToX (cut);
                    owner.levels.paintTrail (g, leftX, cutX - leftX, floorY, cut * 0.001, trailAt, colour::text, std::max (0.8f, 1.0f * s));
                    owner.levels.paintTrail (g, cutX, rightX - cutX, floorY, (end - cut) * 0.001, trailAt, colour::text, std::max (0.8f, 1.0f * s), cut * 0.001);
                }

                g.setColour (col.withAlpha (0.85f));
                g.strokePath (envStroke, juce::PathStrokeType (std::max (1.1f, 1.4f * s)));

                // 7 subtle layered depth ribbons
                for (int k = 0; k < 7; ++k)
                {
                    const float rx = timeToX (preMs + 24.0 + static_cast<double> (k) * 8.0);
                    const float ry = floorY + dir * (60.0f - static_cast<float> (k) * 6.0f) * (1.0f - 0.65f * pv[dsp::mrReverb::earlyIndex]) * sy;
                    const float ctrlX = rx + 75.0f * (static_cast<float> (getWidth()) / 700.0f);
                    const float endX = logicalToLocal (686.0f, floorLy).x;
                    juce::Path rib;
                    rib.startNewSubPath (rx, floorY);
                    rib.lineTo (rx, ry);
                    rib.quadraticTo (ctrlX, ry + dir * 3.0f * sy, endX, floorY);
                    rib.closeSubPath();
                    g.setColour (col.withAlpha (0.055f));
                    g.fillPath (rib);
                }

                if (owner.traceVisible)
                {
                    // 326 thin impulse response bars
                    const auto& bins = c == 0 ? trace.left : trace.right;
                    g.setColour (col.withAlpha (0.54f));
                    for (int k = 0; k < dsp::mrReverb::ImpulseTrace::binCount; ++k)
                    {
                        const float h = bins[static_cast<size_t> (k)] * 63.0f;
                        if (h > 1.0f)
                        {
                            const float bx = logicalToLocal (48.0f + 2.0f * static_cast<float> (k), floorLy).x;
                            const float by = floorY + dir * h * sy;
                            g.drawLine (bx, floorY, bx, by, std::max (0.8f, 0.92f * s));
                        }
                    }

                    // 8 capped stereo early-reflection tap markers (always shown when Taps on, even at 0% early)
                    const auto taps = dsp::mrReverb::earlyTaps (pv[dsp::mrReverb::sizeIndex], pv[dsp::mrReverb::distanceIndex], c);
                    const float capR = std::max (1.6f, 2.2f * s);
                    g.setColour (col);
                    for (const auto& tap : taps)
                    {
                        const float tx = timeToX (preMs + tap.timeMs);
                        const float ty = floorY + dir * (16.0f + tap.gain * 53.0f) * (0.74f + 0.26f * pv[dsp::mrReverb::earlyIndex]) * sy;
                        g.drawLine (tx, floorY, tx, ty, std::max (1.2f, 1.7f * s));
                        g.fillEllipse (tx - capR, ty - capR, capR * 2.0f, capR * 2.0f);
                    }
                }
            }

            // Center line
            g.setColour (guideGrid);
            g.drawLine (leftX, centerY, rightX, centerY, 1.0f);

            // Pre-delay vertical dashed line + interactive handles
            const auto hPts = reflectionHandlesLogical (pv, preMs);
            const auto preLocal = logicalToLocal (hPts[0].x, hPts[0].y);
            const auto earlyLocal = logicalToLocal (hPts[1].x, hPts[1].y);

            const float preTop = logicalToLocal (hPts[0].x, 125.0f).y;
            const float preBot = logicalToLocal (hPts[0].x, 288.0f).y;
            juce::Path preLine;
            preLine.startNewSubPath (preLocal.x, preTop);
            preLine.lineTo (preLocal.x, preBot);
            const float dashLengths[2] { std::max (2.0f, 3.0f * s), std::max (2.5f, 4.0f * s) };
            juce::Path dashedPre;
            juce::PathStrokeType (std::max (1.0f, 1.3f * s)).createDashedStroke (dashedPre, preLine, dashLengths, 2);
            g.setColour (gold);
            g.fillPath (dashedPre);

            const float hr = std::clamp (5.0f * s, 3.5f, 9.0f);
            g.setColour (gold);
            g.fillEllipse (preLocal.x - hr, preLocal.y - hr, hr * 2.0f, hr * 2.0f);
            g.setColour (colour::canvas);
            g.drawEllipse (preLocal.x - hr, preLocal.y - hr, hr * 2.0f, hr * 2.0f, 1.2f);
            if (focusedHandle == 0 && hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawEllipse (preLocal.x - hr - 3.0f, preLocal.y - hr - 3.0f, (hr + 3.0f) * 2.0f, (hr + 3.0f) * 2.0f, 1.6f);
            }

            if (! frozen)
            {
                g.setColour (colour::canvas);
                g.fillEllipse (earlyLocal.x - hr, earlyLocal.y - hr, hr * 2.0f, hr * 2.0f);
                g.setColour (violet);
                g.drawEllipse (earlyLocal.x - hr, earlyLocal.y - hr, hr * 2.0f, hr * 2.0f, std::max (1.5f, 2.0f * s));
                if (focusedHandle == 1 && hasKeyboardFocus (false))
                {
                    g.setColour (colour::accent);
                    g.drawEllipse (earlyLocal.x - hr - 3.0f, earlyLocal.y - hr - 3.0f, (hr + 3.0f) * 2.0f, (hr + 3.0f) * 2.0f, 1.6f);
                }
            }

            // L / R markers
            g.setFont (font (std::clamp (11.5f * s, 8.5f, 20.0f), Weight::semibold));
            const auto lPt = logicalToLocal (37.0f, 157.0f);
            const auto rPt = logicalToLocal (37.0f, 263.0f);
            g.setColour (violet);
            g.drawText ("L", juce::Rectangle<int> (juce::roundToInt (lPt.x - 10.0f * s), juce::roundToInt (lPt.y - 9.0f * s),
                                                   juce::roundToInt (20.0f * s), juce::roundToInt (18.0f * s)), juce::Justification::centred);
            g.setColour (aqua);
            g.drawText ("R", juce::Rectangle<int> (juce::roundToInt (rPt.x - 10.0f * s), juce::roundToInt (rPt.y - 9.0f * s),
                                                   juce::roundToInt (20.0f * s), juce::roundToInt (18.0f * s)), juce::Justification::centred);

            // Top-right PRE / TAIL readout box (468, 125, 241, 24)
            const auto boxTL = logicalToLocal (468.0f, 125.0f);
            const auto boxBR = logicalToLocal (709.0f, 149.0f);
            const juce::Rectangle<float> box (boxTL.x, boxTL.y, boxBR.x - boxTL.x, boxBR.y - boxTL.y);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (box, std::clamp (5.0f * s, 2.5f, 8.0f));
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (box.reduced (0.5f), std::clamp (5.0f * s, 2.5f, 8.0f), 1.0f);

            const float sx = static_cast<float> (getWidth()) / 700.0f;
            const auto monoF = monoFont (std::clamp (11.8f * s, 8.0f, 20.0f));
            const auto tagF = font (std::clamp (10.0f * s, 7.5f, 17.0f), Weight::semibold);
            g.setFont (tagF);
            g.setColour (colour::textDim);
            g.drawText ("PRE", juce::Rectangle<int> (juce::roundToInt (box.getX() + 10.0f * sx), juce::roundToInt (box.getY()),
                                                     juce::roundToInt (32.0f * sx), juce::roundToInt (box.getHeight())),
                        juce::Justification::centredLeft);
            g.setFont (monoF);
            g.setColour (gold);
            const juce::String preText = (std::abs (preMs - std::round (preMs)) < 0.05
                                              ? juce::String (juce::roundToInt (preMs))
                                              : juce::String (preMs, 1)) + " ms";
            g.drawText (preText, juce::Rectangle<int> (juce::roundToInt (box.getX() + 40.0f * sx), juce::roundToInt (box.getY()),
                                                       juce::roundToInt (80.0f * sx), juce::roundToInt (box.getHeight())),
                        juce::Justification::centredLeft);
            g.setFont (tagF);
            g.setColour (colour::textDim);
            g.drawText ("TAIL", juce::Rectangle<int> (juce::roundToInt (box.getX() + 124.0f * sx), juce::roundToInt (box.getY()),
                                                      juce::roundToInt (36.0f * sx), juce::roundToInt (box.getHeight())),
                        juce::Justification::centredLeft);
            g.setFont (monoF);
            g.setColour (colour::text);
            g.drawText (juce::String (tailSec, 2) + " s",
                        juce::Rectangle<int> (juce::roundToInt (box.getX() + 158.0f * sx), juce::roundToInt (box.getY()),
                                              juce::roundToInt (72.0f * sx), juce::roundToInt (box.getHeight())),
                        juce::Justification::centredRight);

            // Bottom-right subtle caption
            const auto capBR = logicalToLocal (694.0f, 282.0f);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.2f * s, 8.0f, 18.0f), Weight::medium));
            g.drawText ("Early reflections  /  Late field",
                        juce::Rectangle<int> (juce::roundToInt (capBR.x - 210.0f * sx), juce::roundToInt (capBR.y - 16.0f * s),
                                              juce::roundToInt (210.0f * sx), juce::roundToInt (18.0f * s)),
                        juce::Justification::centredRight);
        }

        void paintEqView (juce::Graphics& g, float s,
                          juce::Colour thinGrid, juce::Colour guideGrid,
                          juce::Colour aqua, juce::Colour blue, juce::Colour gold)
        {
            const float topY = logicalToLocal (71.0f, 128.0f).y;
            const float botY = logicalToLocal (71.0f, 288.0f).y;
            const float leftX = logicalToLocal (71.0f, 208.0f).x;
            const float rightX = logicalToLocal (679.0f, 208.0f).x;

            // Log frequency grid lines (20 Hz .. 20 kHz)
            static constexpr double freqs[] { 20, 30, 40, 50, 60, 80, 100, 150, 200, 300, 400, 500, 600, 800,
                                              1000, 1500, 2000, 3000, 4000, 5000, 6000, 8000, 10000, 15000, 20000 };
            g.setFont (font (std::clamp (10.5f * s, 7.5f, 18.0f), Weight::medium));
            for (double f : freqs)
            {
                const float lx = static_cast<float> (eqFreqToLogicalX (f));
                const float x = logicalToLocal (lx, 208.0f).x;
                const bool major = (f == 20 || f == 50 || f == 100 || f == 200 || f == 500
                                 || f == 1000 || f == 2000 || f == 5000 || f == 10000 || f == 20000);
                g.setColour (major ? guideGrid : thinGrid);
                g.drawLine (x, topY, x, botY, major ? 1.0f : 0.65f);
                if (major)
                {
                    g.setColour (colour::textDim);
                    const juce::String lbl = f < 1000.0 ? juce::String (static_cast<int> (f))
                                                        : (juce::String (static_cast<int> (f / 1000.0)) + "k");
                    const float labelY = logicalToLocal (lx, 294.0f).y;
                    g.drawText (lbl, juce::Rectangle<int> (juce::roundToInt (x - 18.0f * s), juce::roundToInt (labelY),
                                                           juce::roundToInt (36.0f * s), juce::roundToInt (18.0f * s)),
                                juce::Justification::centred, false);
                }
            }

            // Horizontal axis lines + left (%) and right (dB) labels
            static constexpr const char* kDecayLabels[5] { "25%", "50%", "100%", "141%", "200%" };
            static constexpr const char* kGainLabels[5]  { "-18", "-9", "0", "+9", "+18" };
            for (int k = -2; k <= 2; ++k)
            {
                const float ly = 208.0f - 40.0f * static_cast<float> (k);
                const float y = logicalToLocal (71.0f, ly).y;
                g.setColour (k == 0 ? guideGrid : thinGrid);
                g.drawLine (leftX, y, rightX, y, 1.0f);

                g.setFont (font (std::clamp (10.5f * s, 7.5f, 18.0f), Weight::semibold));
                g.setColour (owner.readableTone (blue));
                g.drawText (kDecayLabels[k + 2],
                            juce::Rectangle<int> (juce::roundToInt (logicalToLocal (26.0f, ly).x), juce::roundToInt (y - 8.0f * s),
                                                  juce::roundToInt ((leftX - logicalToLocal (26.0f, ly).x) - 6.0f * s), juce::roundToInt (16.0f * s)),
                            juce::Justification::centredRight, false);
                g.setColour (owner.readableTone (gold));
                g.drawText (kGainLabels[k + 2],
                            juce::Rectangle<int> (juce::roundToInt (rightX + 6.0f * s), juce::roundToInt (y - 8.0f * s),
                                                  juce::roundToInt (34.0f * s), juce::roundToInt (16.0f * s)),
                            juce::Justification::centredLeft, false);
            }

            // Wet FFT spectrum (left gold + right aqua)
            if (owner.traceVisible)
            {
                const bool frozen = owner.holdEnabled && owner.heldSnapshot.has_value();
                const auto& specL = frozen ? owner.heldSnapshot->specL
                                           : (owner.previewTelemetry.active ? owner.previewTelemetry.specL : owner.liveSpecL);
                const auto& specR = frozen ? owner.heldSnapshot->specR
                                           : (owner.previewTelemetry.active ? owner.previewTelemetry.specR : owner.liveSpecR);

                for (int c = 0; c < 2; ++c)
                {
                    const auto& arr = c == 0 ? specL : specR;
                    juce::Path stroke, fill;
                    for (int i = 0; i < 129; ++i)
                    {
                        const float lx = 71.0f + static_cast<float> (i) * (608.0f / 128.0f);
                        const float ly = 288.0f - std::clamp (arr[static_cast<size_t> (i)], 0.0f, 1.0f) * 160.0f;
                        const auto pt = logicalToLocal (lx, ly);
                        if (i == 0)
                        {
                            stroke.startNewSubPath (pt);
                            fill.startNewSubPath (pt);
                        }
                        else
                        {
                            stroke.lineTo (pt);
                            fill.lineTo (pt);
                        }
                    }
                    fill.lineTo (rightX, botY);
                    fill.lineTo (leftX, botY);
                    fill.closeSubPath();

                    if (c == 0)
                    {
                        juce::ColourGradient sg (gold.withAlpha (0.42f), leftX, topY, gold.withAlpha (0.02f), leftX, botY, false);
                        g.setGradientFill (sg);
                        g.fillPath (fill);
                        g.setColour (colour::text.withAlpha (0.42f));
                        g.strokePath (stroke, juce::PathStrokeType (std::max (0.8f, 1.0f * s)));
                    }
                    else
                    {
                        juce::ColourGradient wg (aqua.withAlpha (0.48f), leftX, topY, aqua.withAlpha (0.05f), leftX, botY, false);
                        g.setGradientFill (wg);
                        g.fillPath (fill);
                        g.setColour (aqua.withAlpha (0.50f));
                        g.strokePath (stroke, juce::PathStrokeType (std::max (0.8f, 1.0f * s)));
                    }
                }
            }

            // Build Decay EQ (blue) and Post EQ (gold) curves
            const auto& v = owner.cachedParams;
            const double sr = owner.currentSampleRate();
            juce::Path decayPath, postPath;
            constexpr int curvePts = 260;
            for (int j = 0; j <= curvePts; ++j)
            {
                const double u = static_cast<double> (j) / static_cast<double> (curvePts);
                const float lx = 71.0f + 608.0f * static_cast<float> (u);
                const double freq = 20.0 * std::pow (1000.0, u);
                const double mult = dsp::mrReverb::decayEqMultiplierAt (
                    freq,
                    v[dsp::mrReverb::decayLowHzIndex],  v[dsp::mrReverb::decayLowIndex],
                    v[dsp::mrReverb::decayMidHzIndex],  v[dsp::mrReverb::decayMidIndex],
                    v[dsp::mrReverb::decayHighHzIndex], v[dsp::mrReverb::decayHighIndex]);
                const double postDb = dsp::mrReverb::postEqCombinedMagnitudeDb (
                    freq,
                    v[dsp::mrReverb::postLowHzIndex],  v[dsp::mrReverb::postLowIndex],
                    v[dsp::mrReverb::postMidHzIndex],  v[dsp::mrReverb::postMidIndex], v[dsp::mrReverb::postQIndex],
                    v[dsp::mrReverb::postHighHzIndex], v[dsp::mrReverb::postHighIndex], sr);

                const auto dp = logicalToLocal (lx, static_cast<float> (std::clamp (decayMultToLogicalY (mult), 127.0, 289.0)));
                const auto pp = logicalToLocal (lx, static_cast<float> (std::clamp (postGainToLogicalY (postDb), 127.0, 289.0)));
                if (j == 0)
                {
                    decayPath.startNewSubPath (dp);
                    postPath.startNewSubPath (pp);
                }
                else
                {
                    decayPath.lineTo (dp);
                    postPath.lineTo (pp);
                }
            }

            // Draw inactive layer dashed first, then active layer solid + 3 draggable nodes
            const int activeLayer = owner.graphMode;     // 1 or 2
            const int inactiveLayer = 3 - activeLayer;   // 2 or 1
            for (int layer : { inactiveLayer, activeLayer })
            {
                const auto col = layer == 1 ? blue : gold;
                const auto& path = layer == 1 ? decayPath : postPath;
                if (layer != activeLayer)
                {
                    const float dashes[2] { std::max (3.0f, 5.0f * s), std::max (2.5f, 4.0f * s) };
                    juce::Path dashed;
                    juce::PathStrokeType (std::max (1.1f, 1.5f * s)).createDashedStroke (dashed, path, dashes, 2);
                    g.setColour (col.withAlpha (0.65f));
                    g.fillPath (dashed);
                }
                else
                {
                    g.setColour (col);
                    g.strokePath (path, juce::PathStrokeType (std::max (1.8f, 2.5f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

                    // 3 interactive handles on the active EQ layer
                    const float outerR = std::clamp (7.1f * s, 4.5f, 12.0f);
                    const float innerR = std::clamp (3.5f * s, 2.0f, 6.0f);
                    for (int i = 0; i < 3; ++i)
                    {
                        const auto nodeL = eqNodeLogical (layer, i);
                        const auto nodeP = logicalToLocal (nodeL.x, nodeL.y);

                        // In Post EQ, connect individual band handle to combined curve when separated
                        if (layer == 2)
                        {
                            const float bandHz = v[static_cast<size_t> (dsp::mrReverb::postLowHzIndex + 2 * i)];
                            const double combDb = dsp::mrReverb::postEqCombinedMagnitudeDb (
                                bandHz,
                                v[dsp::mrReverb::postLowHzIndex],  v[dsp::mrReverb::postLowIndex],
                                v[dsp::mrReverb::postMidHzIndex],  v[dsp::mrReverb::postMidIndex], v[dsp::mrReverb::postQIndex],
                                v[dsp::mrReverb::postHighHzIndex], v[dsp::mrReverb::postHighIndex], sr);
                            const float combLy = static_cast<float> (std::clamp (postGainToLogicalY (combDb), 127.0, 289.0));
                            if (std::abs (nodeL.y - combLy) > 8.0f)
                            {
                                const auto combP = logicalToLocal (nodeL.x, combLy);
                                juce::Path guide;
                                guide.startNewSubPath (nodeP);
                                guide.lineTo (combP);
                                const float gd[2] { 2.0f * s, 2.0f * s };
                                juce::Path gdPath;
                                juce::PathStrokeType (std::max (0.9f, 1.1f * s)).createDashedStroke (gdPath, guide, gd, 2);
                                g.setColour (gold);
                                g.fillPath (gdPath);
                            }
                        }

                        g.setColour (colour::canvas);
                        g.fillEllipse (nodeP.x - outerR, nodeP.y - outerR, outerR * 2.0f, outerR * 2.0f);
                        g.setColour (col);
                        g.drawEllipse (nodeP.x - outerR, nodeP.y - outerR, outerR * 2.0f, outerR * 2.0f, std::max (1.5f, 2.0f * s));
                        g.fillEllipse (nodeP.x - innerR, nodeP.y - innerR, innerR * 2.0f, innerR * 2.0f);

                        if (focusedHandle == i && hasKeyboardFocus (false))
                        {
                            g.setColour (colour::accent);
                            g.drawEllipse (nodeP.x - outerR - 3.0f, nodeP.y - outerR - 3.0f,
                                           (outerR + 3.0f) * 2.0f, (outerR + 3.0f) * 2.0f, 1.6f);
                        }
                    }
                }
            }
        }

        int hitTestHandle (juce::Point<float> localPt) const noexcept
        {
            const float hitR = std::max (14.0f, 15.0f * owner.currentScale());
            if (owner.graphMode == 0)
            {
                if (owner.holdEnabled)
                    return -1;
                const double preMs = dsp::mrReverb::effectivePreDelayMs (
                    owner.cachedParams[dsp::mrReverb::predelayIndex],
                    static_cast<int> (std::lround (owner.cachedParams[dsp::mrReverb::syncIndex])),
                    owner.currentBpm());
                const auto pts = reflectionHandlesLogical (owner.cachedParams, preMs);
                for (int i = 0; i < 2; ++i)
                    if (localPt.getDistanceFrom (logicalToLocal (pts[static_cast<size_t> (i)].x, pts[static_cast<size_t> (i)].y)) <= hitR)
                        return i;
                return -1;
            }
            for (int i = 0; i < 3; ++i)
            {
                const auto np = eqNodeLogical (owner.graphMode, i);
                if (localPt.getDistanceFrom (logicalToLocal (np.x, np.y)) <= hitR)
                    return i;
            }
            return -1;
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int h = hitTestHandle (e.position);
            if (h >= 0)
                setMouseCursor (owner.graphMode == 0
                                    ? (h == 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::UpDownResizeCursor)
                                    : juce::MouseCursor::DraggingHandCursor);
            else
                setMouseCursor (juce::MouseCursor::NormalCursor);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown())
                return;
            grabKeyboardFocus();
            const int h = hitTestHandle (e.position);
            if (h < 0)
                return;
            focusedHandle = h;
            activeDragHandle = h;
            dragMoved = false;
            dragStartLogical = localToLogical (e.position);
            dragStartParams = owner.cachedParams;
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (activeDragHandle < 0)
                return;
            const auto curL = localToLogical (e.position);
            const float scaleDiv = e.mods.isShiftDown() ? 6.0f : 1.0f;
            const float dx = (curL.x - dragStartLogical.x) / scaleDiv;
            const float dy = (curL.y - dragStartLogical.y) / scaleDiv;
            if (! dragMoved && (std::abs (dx) + std::abs (dy)) < 0.5f)
                return;
            if (! dragMoved)
            {
                dragMoved = true;
                owner.studio.checkpoint();
            }

            if (owner.graphMode == 0)
            {
                if (activeDragHandle == 0)
                {
                    const float nextPre = std::clamp (dragStartParams[dsp::mrReverb::predelayIndex] + dx * 0.62f, 0.0f, 100.0f);
                    owner.setParamValue (dsp::mrReverb::predelayIndex, nextPre, false);
                }
                else
                {
                    const float nextEarly = std::clamp (dragStartParams[dsp::mrReverb::earlyIndex] + dy / 52.0f, 0.0f, 1.0f);
                    owner.setParamValue (dsp::mrReverb::earlyIndex, nextEarly, false);
                }
                owner.setDetailPane (0);
            }
            else
            {
                const int freqIdx = (owner.graphMode == 1 ? dsp::mrReverb::decayLowHzIndex : dsp::mrReverb::postLowHzIndex) + 2 * activeDragHandle;
                const int amtIdx = freqIdx + 1;
                const auto& fSpec = dsp::mrReverb::specs()[static_cast<size_t> (freqIdx)];
                const auto& aSpec = dsp::mrReverb::specs()[static_cast<size_t> (amtIdx)];
                const double startX = eqFreqToLogicalX (dragStartParams[static_cast<size_t> (freqIdx)]);
                const double startY = owner.graphMode == 1
                    ? decayMultToLogicalY (dragStartParams[static_cast<size_t> (amtIdx)])
                    : postGainToLogicalY (dragStartParams[static_cast<size_t> (amtIdx)]);
                const double nextFreq = std::clamp (logicalXToEqFreq (startX + dx), static_cast<double> (fSpec.min), static_cast<double> (fSpec.max));
                const double clampedY = std::clamp (startY + dy, 127.0, 289.0);
                const double nextAmt = std::clamp (owner.graphMode == 1 ? logicalYToDecayMult (clampedY) : logicalYToPostGain (clampedY),
                                                   static_cast<double> (aSpec.min), static_cast<double> (aSpec.max));
                owner.edit ([&] (model::Effect& fx)
                {
                    fx.params[fSpec.id] = static_cast<float> (nextFreq);
                    fx.params[aSpec.id] = static_cast<float> (nextAmt);
                }, false);
                owner.setDetailPane (3);
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            activeDragHandle = -1;
            dragMoved = false;
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const int h = hitTestHandle (e.position);
            if (h < 0)
                return;
            if (owner.graphMode == 0)
            {
                owner.openNumericEntryOverlay ({ h == 0 ? dsp::mrReverb::predelayIndex : dsp::mrReverb::earlyIndex });
            }
            else
            {
                const int base = (owner.graphMode == 1 ? dsp::mrReverb::decayLowHzIndex : dsp::mrReverb::postLowHzIndex) + 2 * h;
                if (owner.graphMode == 2 && h == 1)
                    owner.openNumericEntryOverlay ({ base, base + 1, dsp::mrReverb::postQIndex });
                else
                    owner.openNumericEntryOverlay ({ base, base + 1 });
            }
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (owner.graphMode != 2 || std::abs (w.deltaY) < 1.0e-4f)
                return;
            const int h = hitTestHandle (e.position);
            if (h != 1 && focusedHandle != 1)
                return;
            const float curQ = owner.cachedParams[dsp::mrReverb::postQIndex];
            const float nextQ = std::clamp (curQ * std::exp ((w.deltaY > 0.0f ? 0.1f : -0.1f)), 0.25f, 6.0f);
            owner.setParamValue (dsp::mrReverb::postQIndex, nextQ, true);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::tabKey)
            {
                const int count = owner.graphMode == 0 ? 2 : 3;
                focusedHandle = (focusedHandle + 1) % count;
                repaint();
                return true;
            }
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (owner.graphMode == 0)
                    owner.openNumericEntryOverlay ({ focusedHandle == 0 ? dsp::mrReverb::predelayIndex : dsp::mrReverb::earlyIndex });
                else
                {
                    const int idx = std::clamp (focusedHandle, 0, 2);
                    const int base = (owner.graphMode == 1 ? dsp::mrReverb::decayLowHzIndex : dsp::mrReverb::postLowHzIndex) + 2 * idx;
                    if (owner.graphMode == 2 && idx == 1)
                        owner.openNumericEntryOverlay ({ base, base + 1, dsp::mrReverb::postQIndex });
                    else
                        owner.openNumericEntryOverlay ({ base, base + 1 });
                }
                return true;
            }
            const bool fine = k.getModifiers().isShiftDown();
            const float mult = fine ? 0.1f : 1.0f;
            if (owner.graphMode == 0)
            {
                const int idx = focusedHandle == 0 ? dsp::mrReverb::predelayIndex : dsp::mrReverb::earlyIndex;
                const float delta = focusedHandle == 0 ? (1.0f * mult) : (0.01f * mult);
                if (k == juce::KeyPress::rightKey || k == juce::KeyPress::upKey)
                {
                    owner.setParamValue (idx, owner.cachedParams[static_cast<size_t> (idx)] + delta, true);
                    return true;
                }
                if (k == juce::KeyPress::leftKey || k == juce::KeyPress::downKey)
                {
                    owner.setParamValue (idx, owner.cachedParams[static_cast<size_t> (idx)] - delta, true);
                    return true;
                }
            }
            else
            {
                const int h = std::clamp (focusedHandle, 0, 2);
                const int freqIdx = (owner.graphMode == 1 ? dsp::mrReverb::decayLowHzIndex : dsp::mrReverb::postLowHzIndex) + 2 * h;
                const int amtIdx = freqIdx + 1;
                if (k == juce::KeyPress::leftKey || k == juce::KeyPress::rightKey)
                {
                    const float dir = k == juce::KeyPress::rightKey ? 1.0f : -1.0f;
                    const float cur = owner.cachedParams[static_cast<size_t> (freqIdx)];
                    owner.setParamValue (freqIdx, cur * std::pow (2.0f, dir * mult / 12.0f), true);
                    return true;
                }
                if (k == juce::KeyPress::upKey || k == juce::KeyPress::downKey)
                {
                    const float dir = k == juce::KeyPress::upKey ? 1.0f : -1.0f;
                    const float step = (owner.graphMode == 1 ? 0.01f : 0.5f) * mult;
                    owner.setParamValue (amtIdx, owner.cachedParams[static_cast<size_t> (amtIdx)] + dir * step, true);
                    return true;
                }
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrReverbView& owner;
        int focusedHandle = 0;
        int activeDragHandle = -1;
        bool dragMoved = false;
        juce::Point<float> dragStartLogical {};
        std::array<float, static_cast<size_t> (dsp::mrReverb::paramCount)> dragStartParams {};
    };

    // ---------------------------------------------------------------------- OverlayHost
    // Owner-contained non-modal overlay (Presets / Save / Delete / Numeric / Help) -- zero top-level windows!
    struct MrReverbView::OverlayHost final : public juce::Component
    {
        enum class Kind { none, presets, savePreset, deletePreset, numeric, help };

        explicit OverlayHost (MrReverbView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setInterceptsMouseClicks (true, true);

            closeBtn.setButtonText ("x");
            closeBtn.setTitle ("Close overlay");
            closeBtn.onClick = [this] { close(); };
            addAndMakeVisible (closeBtn);

            searchBox.setTextToShowWhenEmpty ("Search by name, group or ID", colour::textFaint);
            searchBox.onTextChange = [this] { rebuildPresetRows(); };
            searchBox.onReturnKey = [this]
            {
                if (! filteredEntries.empty())
                    applyPresetEntry (filteredEntries.front());
            };
            addChildComponent (searchBox);

            nameInput.setTextToShowWhenEmpty ("My reverb", colour::textFaint);
            nameInput.onReturnKey = [this] { commitSavePreset(); };
            addChildComponent (nameInput);

            viewport.setScrollBarsShown (true, false);
            viewport.setViewedComponent (&listContent, false);
            addAndMakeVisible (viewport);

            cancelBtn.setButtonText ("Cancel");
            cancelBtn.onClick = [this] { close(); };
            addChildComponent (cancelBtn);

            primaryBtn.setButtonText ("Apply");
            primaryBtn.onClick = [this] { onPrimaryClicked(); };
            addChildComponent (primaryBtn);
        }

        struct PresetRowEntry
        {
            juce::String name;
            juce::String group;
            juce::String id;
            juce::String description;
            std::map<std::string, float> params;
            bool isUser = false;
        };

        void openPresets()
        {
            kind = Kind::presets;
            heading = "Presets  " + juce::String::charToString (0x00b7) + "  " + (owner.activeBankIndex() == 0 ? "A" : "B");
            statusMessage.clear();
            allEntries.clear();

            const auto& specs = dsp::mrReverb::specs();
            {
                PresetRowEntry def;
                def.name = "Default";
                def.group = "Init";
                def.id = "init";
                def.description = "Original stereo room settings";
                for (const auto& sp : specs)
                    def.params[sp.id] = sp.defaultValue;
                allEntries.push_back (std::move (def));
            }
            for (const auto& bp : dsp::builtInPresets (dsp::EffectType::reverb))
            {
                PresetRowEntry row;
                row.name = juce::String::fromUTF8 (bp.name.c_str());
                row.group = juce::String::fromUTF8 (bp.group.c_str());
                row.id = juce::String::fromUTF8 (bp.id.c_str());
                row.description = juce::String::fromUTF8 (bp.description.c_str());
                const auto vals = dsp::valuesFor (dsp::EffectType::reverb, bp);
                for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                    row.params[specs[i].id] = vals[i];
                allEntries.push_back (std::move (row));
            }
            for (const auto& ex : MrReverbView::examplePresets())
            {
                PresetRowEntry row;
                row.name = ex.name;
                row.group = "Example";
                row.id = ex.id;
                row.description = ex.description;
                for (size_t i = 0; i < specs.size(); ++i)
                    row.params[specs[i].id] = ex.values[i];
                allEntries.push_back (std::move (row));
            }
            for (const auto& up : effectPresets::listFor (owner.studio.userLibraryFolder(), dsp::EffectType::reverb))
            {
                PresetRowEntry row;
                row.name = up.name;
                row.group = "User";
                row.id = "user";
                row.description = up.description.isNotEmpty() ? up.description : "User preset";
                row.isUser = true;
                const auto vals = effectPresets::valuesFor (up);
                for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                    row.params[specs[i].id] = vals[i];
                allEntries.push_back (std::move (row));
            }

            searchBox.setText ({}, juce::dontSendNotification);
            searchBox.setVisible (true);
            nameInput.setVisible (false);
            cancelBtn.setVisible (false);
            primaryBtn.setVisible (false);
            viewport.setVisible (true);
            setVisible (true);
            toFront (true);
            resized();
            rebuildPresetRows();
            searchBox.grabKeyboardFocus();
        }

        void openSavePreset()
        {
            kind = Kind::savePreset;
            heading = "Save user preset";
            statusMessage = "Saves a reusable .mseffect preset in your Music Studio Presets folder. Power, Hold, and Wet solo stay local.";
            nameInput.setText ({}, juce::dontSendNotification);
            searchBox.setVisible (false);
            nameInput.setVisible (true);
            viewport.setVisible (false);
            cancelBtn.setVisible (true);
            primaryBtn.setButtonText ("Save");
            primaryBtn.setVisible (true);
            clearListWidgets();
            setVisible (true);
            toFront (true);
            resized();
            nameInput.grabKeyboardFocus();
        }

        void openDeletePreset()
        {
            if (! owner.chrome->isCurrentPresetUser())
                return;
            kind = Kind::deletePreset;
            heading = "Delete user preset";
            statusMessage = "Remove \"" + owner.chrome->currentUserPresetName()
                          + "\" from your user presets folder? Your current settings will remain.";
            searchBox.setVisible (false);
            nameInput.setVisible (false);
            viewport.setVisible (false);
            cancelBtn.setVisible (true);
            primaryBtn.setButtonText ("Delete");
            primaryBtn.setVisible (true);
            clearListWidgets();
            setVisible (true);
            toFront (true);
            resized();
            cancelBtn.grabKeyboardFocus();
        }

        void openNumeric (const std::vector<int>& paramIndices)
        {
            kind = Kind::numeric;
            numericParams = paramIndices;
            const auto& specs = dsp::mrReverb::specs();
            heading = paramIndices.size() == 1
                ? juce::String (specs[static_cast<size_t> (paramIndices[0])].name)
                : ("Edit values  " + juce::String::charToString (0x00b7) + "  " + (owner.activeBankIndex() == 0 ? "A" : "B"));
            statusMessage.clear();
            searchBox.setVisible (false);
            nameInput.setVisible (false);
            viewport.setVisible (true);
            cancelBtn.setVisible (true);
            primaryBtn.setButtonText ("Apply");
            primaryBtn.setVisible (true);
            buildNumericRows();
            setVisible (true);
            toFront (true);
            resized();
            if (! numericEditors.isEmpty())
                numericEditors.getFirst()->grabKeyboardFocus();
            else if (! numericBoxes.isEmpty())
                numericBoxes.getFirst()->grabKeyboardFocus();
        }

        void openHelp()
        {
            kind = Kind::help;
            heading = "Mr Reverb  " + juce::String::charToString (0x00b7) + "  v5.1 Guide";
            statusMessage.clear();
            searchBox.setVisible (false);
            nameInput.setVisible (false);
            viewport.setVisible (true);
            cancelBtn.setVisible (false);
            primaryBtn.setVisible (false);
            buildHelpContent();
            setVisible (true);
            toFront (true);
            resized();
            grabKeyboardFocus();
        }

        void close()
        {
            kind = Kind::none;
            setVisible (false);
            clearListWidgets();
            owner.repaint();
        }

        [[nodiscard]] bool isOpen() const noexcept { return kind != Kind::none && isVisible(); }
        [[nodiscard]] Kind currentKind() const noexcept { return kind; }

        void paint (juce::Graphics& g) override
        {
            g.setColour (colour::canvas.withAlpha (0.72f));
            g.fillRect (getLocalBounds());

            const auto card = cardBounds().toFloat();
            const float rad = std::clamp (12.0f * owner.currentScale(), 6.0f, 18.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (card, rad);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (card.reduced (0.5f), rad, 1.2f);

            const float s = owner.currentScale();
            g.setColour (colour::text);
            g.setFont (font (std::clamp (16.5f * s, 11.0f, 24.0f), Weight::semibold));
            g.drawText (heading,
                        juce::Rectangle<int> (juce::roundToInt (card.getX() + 16.0f * s), juce::roundToInt (card.getY() + 12.0f * s),
                                              juce::roundToInt (card.getWidth() - 58.0f * s), juce::roundToInt (26.0f * s)),
                        juce::Justification::centredLeft, true);

            if (statusMessage.isNotEmpty())
            {
                const int msgY = kind == Kind::savePreset
                    ? juce::roundToInt (card.getY() + 92.0f * s)
                    : juce::roundToInt (card.getY() + 56.0f * s);
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (12.5f * s, 9.0f, 18.0f), Weight::regular));
                g.drawFittedText (statusMessage,
                                  juce::Rectangle<int> (juce::roundToInt (card.getX() + 16.0f * s), msgY,
                                                        juce::roundToInt (card.getWidth() - 32.0f * s), juce::roundToInt (56.0f * s)),
                                  juce::Justification::topLeft, 4);
            }
        }

        void resized() override
        {
            const auto card = cardBounds();
            const float s = owner.currentScale();
            const int pad = std::max (8, juce::roundToInt (16.0f * s));
            const int topH = std::max (24, juce::roundToInt (44.0f * s));
            const int closeSz = std::max (20, juce::roundToInt (26.0f * s));
            closeBtn.setBounds (card.getRight() - pad - closeSz, card.getY() + std::max (6, juce::roundToInt (10.0f * s)), closeSz, closeSz);

            int bodyTop = card.getY() + topH;
            int bodyBot = card.getBottom() - pad;

            if (cancelBtn.isVisible() || primaryBtn.isVisible())
            {
                const int btnH = std::max (22, juce::roundToInt (30.0f * s));
                const int btnW = std::max (64, juce::roundToInt (92.0f * s));
                bodyBot -= btnH + std::max (8, juce::roundToInt (12.0f * s));
                primaryBtn.setBounds (card.getRight() - pad - btnW, card.getBottom() - pad - btnH, btnW, btnH);
                cancelBtn.setBounds (card.getX() + pad, card.getBottom() - pad - btnH, btnW, btnH);
            }

            if (searchBox.isVisible())
            {
                const int sh = std::max (22, juce::roundToInt (30.0f * s));
                searchBox.setBounds (card.getX() + pad, bodyTop, card.getWidth() - 2 * pad, sh);
                bodyTop += sh + std::max (6, juce::roundToInt (8.0f * s));
            }
            if (nameInput.isVisible())
            {
                const int nh = std::max (24, juce::roundToInt (32.0f * s));
                nameInput.setBounds (card.getX() + pad, bodyTop + std::max (4, juce::roundToInt (8.0f * s)),
                                     card.getWidth() - 2 * pad, nh);
            }
            if (viewport.isVisible())
            {
                viewport.setBounds (card.getX() + pad, bodyTop,
                                    std::max (80, card.getWidth() - 2 * pad),
                                    std::max (40, bodyBot - bodyTop));
                layoutListContent();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! cardBounds().contains (e.getPosition()))
                close();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                close();
                return true;
            }
            return false;
        }

    private:
        [[nodiscard]] juce::Rectangle<int> cardBounds() const noexcept
        {
            const float s = owner.currentScale();
            int w = juce::roundToInt (440.0f * s);
            int h = juce::roundToInt (440.0f * s);
            if (kind == Kind::help)
            {
                w = juce::roundToInt (560.0f * s);
                h = juce::roundToInt (470.0f * s);
            }
            else if (kind == Kind::savePreset || kind == Kind::deletePreset)
            {
                w = juce::roundToInt (410.0f * s);
                h = juce::roundToInt (220.0f * s);
            }
            else if (kind == Kind::numeric)
            {
                w = juce::roundToInt (410.0f * s);
                h = juce::roundToInt (std::clamp (130.0f + static_cast<float> (numericParams.size()) * 42.0f, 175.0f, 440.0f) * s);
            }
            w = std::min (w, std::max (160, getWidth() - 24));
            h = std::min (h, std::max (120, getHeight() - 24));
            return getLocalBounds().withSizeKeepingCentre (w, h);
        }

        void clearListWidgets()
        {
            listContent.removeAllChildren();
            presetButtons.clear();
            numericLabels.clear();
            numericEditors.clear();
            numericBoxes.clear();
            helpLabels.clear();
        }

        void rebuildPresetRows()
        {
            clearListWidgets();
            filteredEntries.clear();
            const auto q = searchBox.getText().trim().toLowerCase();
            const auto curLabel = owner.currentPresetLabel();

            for (const auto& entry : allEntries)
            {
                const auto haystack = (entry.name + " " + entry.group + " " + entry.id).toLowerCase();
                if (q.isNotEmpty() && ! haystack.contains (q))
                    continue;
                filteredEntries.push_back (entry);
                auto* btn = presetButtons.add (new juce::TextButton (entry.name + "   [" + entry.group + "]"));
                btn->setTooltip (entry.description);
                btn->setToggleState (entry.name == curLabel, juce::dontSendNotification);
                const auto copyEntry = entry;
                btn->onClick = [this, copyEntry] { applyPresetEntry (copyEntry); };
                listContent.addAndMakeVisible (btn);
            }
            layoutListContent();
        }

        void applyPresetEntry (const PresetRowEntry& entry)
        {
            owner.chrome->recallPreset (entry.name, entry.params, entry.isUser);
            owner.refresh();
            close();
        }

        void buildNumericRows()
        {
            clearListWidgets();
            const auto& specs = dsp::mrReverb::specs();
            for (int pIdx : numericParams)
            {
                const auto& sp = specs[static_cast<size_t> (pIdx)];
                juce::String labelStr (sp.name);
                if (sp.unit != nullptr && *sp.unit != '\0')
                    labelStr += " (" + juce::String (sp.unit) + ")";
                auto* lbl = numericLabels.add (new juce::Label ({}, labelStr));
                lbl->setColour (juce::Label::textColourId, colour::text);
                listContent.addAndMakeVisible (lbl);

                if (dsp::choiceCount (sp) > 0)
                {
                    auto* cb = numericBoxes.add (new juce::ComboBox());
                    for (int c = 0; c < dsp::choiceCount (sp); ++c)
                        cb->addItem (juce::String::fromUTF8 (dsp::choiceName (sp, static_cast<float> (c)).c_str()), c + 1);
                    cb->setSelectedId (juce::roundToInt (owner.cachedParams[static_cast<size_t> (pIdx)]) + 1, juce::dontSendNotification);
                    listContent.addAndMakeVisible (cb);
                    numericEditors.add (nullptr);
                }
                else
                {
                    auto* ed = numericEditors.add (new juce::TextEditor());
                    float val = owner.cachedParams[static_cast<size_t> (pIdx)];
                    if (pIdx == dsp::mrReverb::spaceIndex && numericParams.size() == 1)
                        val = static_cast<float> (dsp::mrReverb::effectiveSpaceSeconds (
                            owner.cachedParams[dsp::mrReverb::sizeIndex],
                            owner.cachedParams[dsp::mrReverb::spaceIndex],
                            owner.cachedParams[dsp::mrReverb::followIndex] >= 0.5f));
                    const std::string_view unit (sp.unit);
                    const double dispVal = (unit == "%" && sp.max <= 2.0f) ? (static_cast<double> (val) * 100.0) : static_cast<double> (val);
                    ed->setText (juce::String (dispVal, unit == "Hz" ? 1 : 2), false);
                    ed->selectAll();
                    ed->onReturnKey = [this] { commitNumeric(); };
                    ed->onEscapeKey = [this] { close(); };
                    listContent.addAndMakeVisible (ed);
                    numericBoxes.add (nullptr);
                }
            }
            layoutListContent();
        }

        void buildHelpContent()
        {
            clearListWidgets();
            const auto* guide = guides::find ("mr-reverb");
            if (guide != nullptr)
            {
                auto* sum = helpLabels.add (new juce::Label ({}, juce::String::fromUTF8 (guide->summary.c_str())));
                sum->setColour (juce::Label::textColourId, colour::textDim);
                sum->setJustificationType (juce::Justification::topLeft);
                listContent.addAndMakeVisible (sum);

                for (const auto& step : guide->steps)
                {
                    auto* hdr = helpLabels.add (new juce::Label ({}, juce::String::fromUTF8 (step.title.c_str())));
                    hdr->setColour (juce::Label::textColourId, colour::text);
                    hdr->setJustificationType (juce::Justification::topLeft);
                    listContent.addAndMakeVisible (hdr);

                    auto* body = helpLabels.add (new juce::Label ({}, juce::String::fromUTF8 (step.body.c_str())));
                    body->setColour (juce::Label::textColourId, colour::textDim);
                    body->setJustificationType (juce::Justification::topLeft);
                    listContent.addAndMakeVisible (body);
                }
            }
            else
            {
                auto* fallback = helpLabels.add (new juce::Label ({}, "Mr Reverb v5.1: Reflections, Decay EQ, Post EQ, Space, Room, Timing, Filters, Wet solo, and Mix Lock."));
                fallback->setColour (juce::Label::textColourId, colour::textDim);
                listContent.addAndMakeVisible (fallback);
            }
            layoutListContent();
        }

        void layoutListContent()
        {
            const int availW = std::max (120, viewport.getWidth() - viewport.getScrollBarThickness() - 4);
            const float s = owner.currentScale();
            int y = 4;

            if (kind == Kind::presets)
            {
                const int rowH = std::max (24, juce::roundToInt (30.0f * s));
                for (auto* b : presetButtons)
                {
                    b->setBounds (0, y, availW, rowH);
                    y += rowH + 4;
                }
            }
            else if (kind == Kind::numeric)
            {
                const int rowH = std::max (24, juce::roundToInt (32.0f * s));
                const int inputW = std::min (150, availW / 2);
                for (int i = 0; i < numericLabels.size(); ++i)
                {
                    numericLabels[i]->setBounds (0, y, availW - inputW - 8, rowH);
                    if (auto* ed = numericEditors[i])
                        ed->setBounds (availW - inputW, y + 2, inputW, rowH - 4);
                    else if (auto* cb = numericBoxes[i])
                        cb->setBounds (availW - inputW, y + 2, inputW, rowH - 4);
                    y += rowH + 6;
                }
            }
            else if (kind == Kind::help)
            {
                for (int i = 0; i < helpLabels.size(); ++i)
                {
                    const bool isTitle = (i > 0 && (i % 2) == 1);
                    const float fH = std::clamp ((isTitle ? 13.5f : 12.0f) * s, 9.0f, 18.0f);
                    helpLabels[i]->setFont (font (fH, isTitle ? Weight::semibold : Weight::regular));
                    const int charsPerLine = std::max (24, availW / std::max (6, juce::roundToInt (fH * 0.54f)));
                    const int lines = std::max (1, static_cast<int> (std::ceil (static_cast<double> (helpLabels[i]->getText().length()) / static_cast<double> (charsPerLine))));
                    const int h = std::max (20, lines * juce::roundToInt (fH * 1.42f) + 6);
                    helpLabels[i]->setBounds (0, y, availW, h);
                    y += h + (isTitle ? 2 : 8);
                }
            }
            listContent.setSize (availW, std::max (40, y + 4));
        }

        void onPrimaryClicked()
        {
            if (kind == Kind::savePreset)
                commitSavePreset();
            else if (kind == Kind::deletePreset)
                commitDeletePreset();
            else if (kind == Kind::numeric)
                commitNumeric();
        }

        void commitSavePreset()
        {
            const auto name = nameInput.getText().trim();
            if (name.isEmpty())
            {
                statusMessage = "Enter a preset name.";
                repaint();
                return;
            }
            const auto res = owner.saveUserPreset (name);
            if (res.failed())
            {
                statusMessage = res.getErrorMessage();
                repaint();
                return;
            }
            close();
        }

        void commitDeletePreset()
        {
            (void) owner.deleteCurrentUserPreset();
            close();
        }

        void commitNumeric()
        {
            owner.studio.checkpoint();
            const auto& specs = dsp::mrReverb::specs();
            for (int i = 0; i < static_cast<int> (numericParams.size()); ++i)
            {
                const int pIdx = numericParams[static_cast<size_t> (i)];
                const auto& sp = specs[static_cast<size_t> (pIdx)];
                if (auto* cb = numericBoxes[i])
                {
                    const float chosen = static_cast<float> (std::max (0, cb->getSelectedId() - 1));
                    owner.setParamValue (pIdx, chosen, false);
                }
                else if (auto* ed = numericEditors[i])
                {
                    if (const auto parsed = MrReverbView::parseParamText (pIdx, ed->getText()))
                        owner.setParamValue (pIdx, std::clamp (*parsed, sp.min, sp.max), false);
                }
            }
            close();
        }

        MrReverbView& owner;
        Kind kind = Kind::none;
        juce::String heading;
        juce::String statusMessage;

        juce::TextButton closeBtn;
        juce::TextEditor searchBox;
        juce::TextEditor nameInput;
        juce::Viewport viewport;
        juce::Component listContent;
        juce::TextButton cancelBtn;
        juce::TextButton primaryBtn;

        std::vector<PresetRowEntry> allEntries;
        std::vector<PresetRowEntry> filteredEntries;
        juce::OwnedArray<juce::TextButton> presetButtons;

        std::vector<int> numericParams;
        juce::OwnedArray<juce::Label> numericLabels;
        juce::OwnedArray<juce::TextEditor> numericEditors;
        juce::OwnedArray<juce::ComboBox> numericBoxes;
        juce::OwnedArray<juce::Label> helpLabels;
    };

    // ---------------------------------------------------------------------- Example presets (separate from factory 40)
    const std::vector<MrReverbView::ExamplePreset>& MrReverbView::examplePresets()
    {
        static const std::vector<ExamplePreset> list = []
        {
            const auto& specs = dsp::mrReverb::specs();
            auto makeVals = [&specs] (std::initializer_list<std::pair<int, float>> overrides)
            {
                std::array<float, static_cast<size_t> (dsp::mrReverb::paramCount)> v {};
                for (size_t i = 0; i < specs.size(); ++i)
                    v[i] = specs[i].defaultValue;
                for (const auto& [idx, val] : overrides)
                    v[static_cast<size_t> (idx)] = val;
                return v;
            };

            return std::vector<ExamplePreset> {
                { "velvet", "Velvet Hall",
                  "A long hall with an open midrange and a shorter high tail.",
                  makeVals ({
                      { 0, 0.81f }, { 1, 0.46f }, { 3, 38.0f }, { 4, 180.0f }, { 5, 0.39f },
                      { 6, 3.20f }, { 7, 0.0f }, { 9, 1.5f }, { 10, 0.18f }, { 11, 0.18f },
                      { 12, 19.0f }, { 13, 0.17f }, { 14, 0.94f }, { 17, 0.26f }, { 19, 0.12f },
                      { 21, 16300.0f }, { 23, -4.0f },
                      { 26, 1.38f }, { 28, 1.0f }, { 30, 0.54f },
                      { 32, -5.0f }, { 34, 2.0f }, { 36, -6.0f } }) },
                { "pocket", "Vocal Pocket",
                  "Ducks behind an incoming phrase, then blooms in the gap.",
                  makeVals ({
                      { 0, 0.46f }, { 1, 0.54f }, { 3, 48.0f }, { 4, 220.0f }, { 5, 0.29f },
                      { 6, 1.82f }, { 7, 0.0f }, { 13, 0.24f }, { 15, 0.07f }, { 17, 0.62f },
                      { 18, 290.0f }, { 19, 0.13f }, { 21, 12500.0f },
                      { 26, 0.68f }, { 28, 1.12f }, { 30, 0.75f },
                      { 32, -3.0f }, { 34, -2.0f }, { 36, 1.5f } }) }
            };
        }();
        return list;
    }

    // ---------------------------------------------------------------------- Scale persistence
    float MrReverbView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const double saved = props.getDoubleValue (setup::key::mrReverbDefaultScale, static_cast<double> (defaultScale));
        return clampScale (static_cast<float> (saved));
    }

    void MrReverbView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrReverbDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrReverbView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrReverbDefaultScale);
        props.saveIfNeeded();
    }

    // ---------------------------------------------------------------------- Formatting & coordinate math
    juce::String MrReverbView::formatParamValue (int paramIndex, double value)
    {
        const auto& specs = dsp::mrReverb::specs();
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return {};
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        if (dsp::choiceCount (sp) > 0)
            return juce::String::fromUTF8 (dsp::choiceName (sp, static_cast<float> (value)).c_str());
        const std::string_view unit (sp.unit);
        if (unit == "%")
        {
            const double pct = std::round (value * 10000.0) / 100.0;
            return (std::abs (pct - std::round (pct)) < 0.05
                        ? juce::String (juce::roundToInt (pct))
                        : juce::String (pct, 1)) + "%";
        }
        if (unit == "Hz")
        {
            if (value >= 1000.0)
            {
                const double khz = value / 1000.0;
                const int dec = (std::abs (khz * 10.0 - std::round (khz * 10.0)) < 0.05) ? 1 : 2;
                return juce::String (khz, dec) + " kHz";
            }
            if (value < 10.0)
                return juce::String (value, 2) + " Hz";
            return juce::String (juce::roundToInt (value)) + " Hz";
        }
        if (unit == "dB")
            return (value > 0.04 ? "+" : "") + juce::String (value, 1) + " dB";
        if (unit == "s")
            return juce::String (value, 2) + " s";
        if (unit == "ms")
        {
            const double rounded = std::round (value * 10.0) / 10.0;
            return (std::abs (rounded - std::round (rounded)) < 0.05
                        ? juce::String (juce::roundToInt (rounded))
                        : juce::String (rounded, 1)) + " ms";
        }
        return juce::String (value, 2);
    }

    std::optional<float> MrReverbView::parseParamText (int paramIndex, const juce::String& rawText)
    {
        const auto& specs = dsp::mrReverb::specs();
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return std::nullopt;
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        const auto trimmed = rawText.trim();
        if (trimmed.isEmpty())
            return std::nullopt;

        if (dsp::choiceCount (sp) > 0)
        {
            for (int i = 0; i < dsp::choiceCount (sp); ++i)
                if (trimmed.equalsIgnoreCase (juce::String::fromUTF8 (dsp::choiceName (sp, static_cast<float> (i)).c_str())))
                    return static_cast<float> (i);
        }

        const auto lower = trimmed.toLowerCase();
        const bool hasKhz = lower.contains ("khz") || lower.endsWithChar ('k');
        const bool hasSec = lower.endsWith (" s") || (lower.endsWithChar ('s') && ! lower.endsWith ("ms"));
        const bool hasMs = lower.contains ("ms");

        juce::String numStr;
        bool seenDot = false;
        for (int i = 0; i < trimmed.length(); ++i)
        {
            const auto ch = trimmed[i];
            if ((ch >= '0' && ch <= '9') || ((ch == '-' || ch == '+') && numStr.isEmpty()))
                numStr << ch;
            else if (ch == '.' && ! seenDot)
            {
                seenDot = true;
                numStr << ch;
            }
            else if (numStr.isNotEmpty())
                break;
        }
        if (numStr.isEmpty() || numStr == "-" || numStr == "+" || numStr == ".")
            return std::nullopt;

        double val = numStr.getDoubleValue();
        if (! std::isfinite (val))
            return std::nullopt;

        const std::string_view unit (sp.unit);
        if (unit == "%")
        {
            if (trimmed.containsChar ('%') || val > sp.max + 0.01)
                val *= 0.01;
            else if (sp.max <= 2.0f && val > 2.0)
                val *= 0.01;
            else if (sp.max <= 2.0f && ! trimmed.containsChar ('%'))
                val *= 0.01;
        }
        else if (unit == "Hz" && hasKhz)
        {
            val *= 1000.0;
        }
        else if (unit == "ms" && hasSec)
        {
            val *= 1000.0;
        }
        else if (unit == "s" && hasMs)
        {
            val *= 0.001;
        }

        return std::clamp (static_cast<float> (val), sp.min, sp.max);
    }

    double MrReverbView::eqFreqToLogicalX (double freqHz) noexcept
    {
        const double f = std::clamp (freqHz, 20.0, 20000.0);
        return 71.0 + 608.0 * std::log10 (f / 20.0) / 3.0;
    }

    double MrReverbView::logicalXToEqFreq (double x) noexcept
    {
        const double u = std::clamp ((x - 71.0) / 608.0, 0.0, 1.0);
        return 20.0 * std::pow (1000.0, u);
    }

    double MrReverbView::decayMultToLogicalY (double mult) noexcept
    {
        const double m = std::clamp (mult, 0.25, 2.0);
        return 208.0 - (m >= 1.0 ? 80.0 : 40.0) * std::log2 (m);
    }

    double MrReverbView::logicalYToDecayMult (double y) noexcept
    {
        const double dy = 208.0 - y;
        return std::clamp (std::pow (2.0, dy / (dy >= 0.0 ? 80.0 : 40.0)), 0.25, 2.0);
    }

    double MrReverbView::postGainToLogicalY (double db) noexcept
    {
        return 208.0 - 4.5 * std::clamp (db, -18.0, 18.0);
    }

    double MrReverbView::logicalYToPostGain (double y) noexcept
    {
        return std::clamp ((208.0 - y) / 4.5, -18.0, 18.0);
    }

    // ---------------------------------------------------------------------- Construction / Destruction
    MrReverbView::MrReverbView (Studio& s, model::Id id)
        : studio (s), effectId (id)
    {
        const auto& specs = dsp::mrReverb::specs();
        for (size_t i = 0; i < specs.size(); ++i)
            cachedParams[i] = specs[i].defaultValue;

        setWantsKeyboardFocus (true);
        reducedMotion = setup::reducedMotionEnabled();

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::reverb, baseWidth, baseHeight);
        chrome->setCompact960x654Mode (true);
        chrome->onScaleRequested = [this] (float sc) { if (onScaleRequested) onScaleRequested (sc); };
        chrome->onSaveDefaultScale = [] (float sc) { saveDefaultScale (sc); };
        chrome->onResetDefaultScale = [] { resetDefaultScale(); };
        chrome->onPresetSelectorClicked = [this] { openPresetOverlay(); };
        chrome->onBypassToggled = [this]
        {
            if (const auto* e = effect(); e != nullptr && e->bypassed)
                setWetSoloEnabled (false);
            refresh();
        };
        chrome->attachToHost();

        // Analyzer tabs & action toggles
        static constexpr const char* kGraphTabNames[3] { "Reflections", "Decay EQ", "Post EQ" };
        for (int i = 0; i < 3; ++i)
        {
            graphTabs[static_cast<size_t> (i)] = std::make_unique<PillButton> (kGraphTabNames[i], [] { return colour::accent; });
            graphTabs[static_cast<size_t> (i)]->onClick = [this, i]
            {
                graphMode = i;
                paneMode = (i == 0 ? 0 : 3);
                syncControlVisibility();
                repaint();
            };
            addAndMakeVisible (*graphTabs[static_cast<size_t> (i)], 0);
        }

        traceBtn = std::make_unique<PillButton> ("Taps", [this] { return tokenAqua(); });
        traceBtn->setTooltip ("Toggle reflection taps or wet FFT trace visibility");
        traceBtn->onClick = [this] { setTraceVisible (! traceVisible); };
        addAndMakeVisible (*traceBtn, 0);

        holdBtn = std::make_unique<PillButton> ("Hold", [this] { return tokenAqua(); });
        holdBtn->setTooltip ("Freeze the analyzer view while audio and output meters continue");
        holdBtn->onClick = [this] { setHoldEnabled (! holdEnabled); };
        addAndMakeVisible (*holdBtn, 0);

        wetSoloBtn = std::make_unique<PillButton> ("Wet solo", [this] { return tokenGold(); });
        wetSoloBtn->setTooltip ("Audition the wet return before Mix (temporary monitoring only; never exported)");
        wetSoloBtn->onClick = [this] { setWetSoloEnabled (! wetSoloEnabled); };
        addAndMakeVisible (*wetSoloBtn, 0);

        analyzerCanvas = std::make_unique<AnalyzerCanvas> (*this);
        addAndMakeVisible (*analyzerCanvas, 0);

        // Space card controls
        spaceDial = std::make_unique<SpaceDialWidget> (*this);
        addAndMakeVisible (*spaceDial, 0);

        followBtn = std::make_unique<PillButton> ("Follow size", [] { return colour::accent; });
        followBtn->setTooltip ("Link Space decay time to Size, or switch to Manual seconds");
        followBtn->onClick = [this] { toggleFollowSize(); };
        addAndMakeVisible (*followBtn, 0);

        decayRateBtn = std::make_unique<FooterTextButton> ("Decay rate");
        decayRateBtn->setTooltip ("Click to enter exact global Decay rate percentage");
        decayRateBtn->onClick = [this] { openNumericEntryOverlay ({ dsp::mrReverb::rateIndex }); };
        addAndMakeVisible (*decayRateBtn, 0);

        // Main row + detail pane rotary dials
        for (int idx : kMainDialIndices)
        {
            auto dial = std::make_unique<DialWidget> (*this, idx, true);
            addAndMakeVisible (*dial, 0);
            dials[idx] = std::move (dial);
        }
        auto addDetailRow = [this] (const auto& indices)
        {
            for (int idx : indices)
            {
                if (dials.find (idx) != dials.end())
                    continue;
                auto dial = std::make_unique<DialWidget> (*this, idx, false);
                addChildComponent (*dial);
                dials[idx] = std::move (dial);
            }
        };
        addDetailRow (kRoomRow);
        addDetailRow (kTimingRow);
        addDetailRow (kFiltersRow);
        addDetailRow (kDecayEqRow);
        addDetailRow (kPostEqRow);

        static constexpr const char* kPaneNames[4] { "Room", "Timing", "Filters", "EQ nodes" };
        for (int i = 0; i < 4; ++i)
        {
            paneTabs[static_cast<size_t> (i)] = std::make_unique<PillButton> (kPaneNames[i], [] { return colour::accent; });
            paneTabs[static_cast<size_t> (i)]->onClick = [this, i]
            {
                paneMode = i;
                if (i == 3 && graphMode == 0)
                    graphMode = 1;
                syncControlVisibility();
                repaint();
            };
            addAndMakeVisible (*paneTabs[static_cast<size_t> (i)], 0);
        }

        diffusionPlot = std::make_unique<DiffusionMiniPlot> (*this);
        addChildComponent (*diffusionPlot);

        // Footer middle actions
        initBtn = std::make_unique<FooterTextButton> ("Init");
        initBtn->setTooltip ("Initialize active bank to Default (respects Mix Lock)");
        initBtn->onClick = [this] { initBank(); };
        addAndMakeVisible (*initBtn, 0);

        saveBtn = std::make_unique<FooterTextButton> ("Save", tabler::Icon::download);
        saveBtn->setTooltip ("Save current settings as a reusable user preset");
        saveBtn->onClick = [this] { openSavePresetOverlay(); };
        addAndMakeVisible (*saveBtn, 0);

        deleteBtn = std::make_unique<FooterTextButton> ("Delete");
        deleteBtn->setTooltip ("Delete the selected user preset (factory presets are read-only)");
        deleteBtn->onClick = [this] { openDeletePresetOverlay(); };
        addAndMakeVisible (*deleteBtn, 0);

        helpBtn = std::make_unique<FooterTextButton> ("Help", tabler::Icon::eye, true);
        helpBtn->setTooltip ("Open Mr Reverb v5.1 guide");
        helpBtn->onClick = [this] { openHelpOverlay(); };
        addAndMakeVisible (*helpBtn, 0);

        lockMixBtn = std::make_unique<PillButton> ("Lock mix", [this] { return tokenGold(); });
        lockMixBtn->setTooltip ("Keep current Mix value when recalling presets, Restore, or Init");
        lockMixBtn->onClick = [this] { setMixLockEnabled (! mixLockEnabled); };
        addAndMakeVisible (*lockMixBtn, 0);

        undoBtn = std::make_unique<FooterIconButton> ("Undo", tabler::Icon::undo);
        undoBtn->setTooltip ("Undo last change (Ctrl+Z)");
        undoBtn->onClick = [this] { studio.undo(); refresh(); };
        addAndMakeVisible (*undoBtn, 0);

        redoBtn = std::make_unique<FooterIconButton> ("Redo", tabler::Icon::redo);
        redoBtn->setTooltip ("Redo last undone change (Ctrl+Shift+Z)");
        redoBtn->onClick = [this] { studio.redo(); refresh(); };
        addAndMakeVisible (*redoBtn, 0);

        // Owner-contained overlay host (always stays above other children when open)
        overlayHost = std::make_unique<OverlayHost> (*this);
        addChildComponent (*overlayHost);

        studio.addListener (this);
        refresh();
        syncControlVisibility();
        if (isShowing())
            startTimerHz (reducedMotion ? 8 : 30);
    }

    MrReverbView::~MrReverbView()
    {
        stopTimer();
        // Always clear temporary Wet solo on editor close
        wetSoloEnabled = false;
        pushWetSoloToEngine();
        studio.removeListener (this);
    }

    // ---------------------------------------------------------------------- Colour tokens (0 hardcoded)
    juce::Colour MrReverbView::tokenAqua() const noexcept { return colour::band5; }
    juce::Colour MrReverbView::tokenBlue() const noexcept { return colour::band3; }
    juce::Colour MrReverbView::tokenGold() const noexcept { return colour::band6; }
    juce::Colour MrReverbView::tokenViolet() const noexcept { return colour::band2; }

    juce::Colour MrReverbView::readableTone (juce::Colour base) const noexcept
    {
        return base.interpolatedWith (colour::text, currentLook().dark ? 0.20f : 0.48f);
    }

    juce::Colour MrReverbView::dialColourForParam (int paramIndex) const noexcept
    {
        switch (paramIndex)
        {
            case dsp::mrReverb::sizeIndex:
            case dsp::mrReverb::attackIndex:
            case dsp::mrReverb::rateIndex:
            case dsp::mrReverb::syncIndex:
            case dsp::mrReverb::modHzIndex:
            case dsp::mrReverb::inputHPIndex:
                return tokenAqua();

            case dsp::mrReverb::dampingIndex:
            case dsp::mrReverb::characterIndex:
            case dsp::mrReverb::earlyWidthIndex:
            case dsp::mrReverb::diffusionIndex:
            case dsp::mrReverb::duckIndex:
            case dsp::mrReverb::recoverIndex:
            case dsp::mrReverb::diffFreqIndex:
            case dsp::mrReverb::diffGainIndex:
                return tokenViolet();

            case dsp::mrReverb::widthIndex:
            case dsp::mrReverb::lowCutIndex:
            case dsp::mrReverb::earlyIndex:
            case dsp::mrReverb::feedbackIndex:
            case dsp::mrReverb::inputLPIndex:
            case dsp::mrReverb::decayLowHzIndex:
            case dsp::mrReverb::decayLowIndex:
            case dsp::mrReverb::decayMidHzIndex:
            case dsp::mrReverb::decayMidIndex:
            case dsp::mrReverb::decayHighHzIndex:
            case dsp::mrReverb::decayHighIndex:
                return tokenBlue();

            case dsp::mrReverb::predelayIndex:
            case dsp::mrReverb::brightIndex:
            case dsp::mrReverb::distanceIndex:
            case dsp::mrReverb::modIndex:
            case dsp::mrReverb::postQIndex:
            case dsp::mrReverb::postLowHzIndex:
            case dsp::mrReverb::postLowIndex:
            case dsp::mrReverb::postMidHzIndex:
            case dsp::mrReverb::postMidIndex:
            case dsp::mrReverb::postHighHzIndex:
            case dsp::mrReverb::postHighIndex:
                return tokenGold();

            case dsp::mrReverb::mixIndex:
            default:
                return colour::accent;
        }
    }

    // ---------------------------------------------------------------------- Layout & Painting
    MrReverbView::LayoutTransform MrReverbView::computeLayout (juce::Rectangle<int> bounds) const noexcept
    {
        LayoutTransform lt;
        lt.ox = static_cast<float> (bounds.getX());
        lt.oy = static_cast<float> (bounds.getY());
        lt.sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (baseWidth);
        lt.sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (baseHeight);
        lt.s  = std::min (lt.sx, lt.sy);
        return lt;
    }

    void MrReverbView::resized()
    {
        const auto bounds = getLocalBounds();
        const float sc = currentScale();
        chrome->layout (bounds, sc);
        const auto lt = computeLayout (bounds);

        // Analyzer top controls
        graphTabs[0]->setBounds (lt.rectI (23.0f, 79.0f, 105.0f, 26.0f));
        graphTabs[1]->setBounds (lt.rectI (134.0f, 79.0f, 99.0f, 26.0f));
        graphTabs[2]->setBounds (lt.rectI (239.0f, 79.0f, 91.0f, 26.0f));
        traceBtn->setBounds     (lt.rectI (513.0f, 79.0f, 68.0f, 26.0f));
        holdBtn->setBounds      (lt.rectI (588.0f, 79.0f, 56.0f, 26.0f));
        wetSoloBtn->setBounds   (lt.rectI (651.0f, 79.0f, 72.0f, 26.0f));
        analyzerCanvas->setBounds (lt.rectI (23.0f, 114.0f, 700.0f, 205.0f));

        // Space card
        spaceDial->setBounds    (lt.rectI (764.0f, 106.0f, 164.0f, 154.0f));
        followBtn->setBounds    (lt.rectI (769.0f, 263.0f, 155.0f, 26.0f));
        decayRateBtn->setBounds (lt.rectI (761.0f, 294.0f, 172.0f, 26.0f));

        // Main controls row (8 dials, x = 71 + 117*k)
        for (size_t k = 0; k < kMainDialIndices.size(); ++k)
        {
            const float cx = 71.0f + 117.0f * static_cast<float> (k);
            if (auto it = dials.find (kMainDialIndices[k]); it != dials.end())
                it->second->setBounds (lt.rectI (cx - 53.0f, 348.0f, 106.0f, 115.0f));
        }

        // Detail pane tabs
        for (int k = 0; k < 4; ++k)
            paneTabs[static_cast<size_t> (k)]->setBounds (lt.rectI (23.0f, 490.0f + static_cast<float> (k) * 28.0f, 119.0f, 24.0f));

        // Detail row dials
        auto placeSix = [&] (const std::array<int, 6>& row)
        {
            for (size_t k = 0; k < row.size(); ++k)
            {
                const float cx = 227.0f + 128.0f * static_cast<float> (k);
                if (auto it = dials.find (row[k]); it != dials.end())
                    it->second->setBounds (lt.rectI (cx - 56.0f, 492.0f, 112.0f, 106.0f));
            }
        };
        placeSix (kRoomRow);
        placeSix (kTimingRow);
        placeSix (kDecayEqRow);
        placeSix (kPostEqRow);

        for (size_t k = 0; k < kFiltersRow.size(); ++k)
        {
            const float cx = 222.0f + 111.0f * static_cast<float> (k);
            if (auto it = dials.find (kFiltersRow[k]); it != dials.end())
                it->second->setBounds (lt.rectI (cx - 52.0f, 492.0f, 104.0f, 106.0f));
        }
        diffusionPlot->setBounds (lt.rectI (735.0f, 497.0f, 196.0f, 95.0f));

        // Footer middle actions (y = 622..648)
        initBtn->setBounds    (lt.rectI (136.0f, 622.0f, 42.0f, 26.0f));
        saveBtn->setBounds    (lt.rectI (182.0f, 622.0f, 64.0f, 26.0f));
        deleteBtn->setBounds  (lt.rectI (250.0f, 622.0f, 54.0f, 26.0f));
        helpBtn->setBounds    (lt.rectI (315.0f, 622.0f, 64.0f, 26.0f));
        lockMixBtn->setBounds (lt.rectI (385.0f, 622.0f, 105.0f, 26.0f));
        undoBtn->setBounds    (lt.rectI (575.0f, 622.0f, 32.0f, 26.0f));
        redoBtn->setBounds    (lt.rectI (611.0f, 622.0f, 32.0f, 26.0f));

        overlayHost->setBounds (bounds);
    }

    void MrReverbView::paint (juce::Graphics& g)
    {
        const auto bounds = getLocalBounds();
        const float sc = currentScale();
        chrome->paint (g, bounds, sc, true);
        const auto lt = computeLayout (bounds);
        const float s = lt.s;

        auto drawPanelBox = [&] (float x, float y, float w, float h)
        {
            const auto r = lt.rectF (x, y, w, h);
            const float rad = std::clamp (10.0f * s, 5.0f, 16.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (r, rad);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.0f);
        };

        // 4 main deck cards
        drawPanelBox (12.0f, 69.0f, 723.0f, 261.0f);   // Analyzer
        drawPanelBox (745.0f, 69.0f, 203.0f, 261.0f);  // Space
        drawPanelBox (12.0f, 340.0f, 936.0f, 132.0f);  // Main controls
        drawPanelBox (12.0f, 482.0f, 936.0f, 126.0f);  // Detail controls

        // Analyzer header legend
        const float legFontH = std::clamp (11.6f * s, 8.0f, 19.0f);
        g.setFont (font (legFontH, Weight::semibold));
        if (graphMode == 0)
        {
            const auto p1 = lt.rectF (357.0f, 92.0f, 18.0f, 2.4f);
            g.setColour (tokenViolet());
            g.drawLine (p1.getX(), p1.getY(), p1.getRight(), p1.getY(), std::max (1.6f, 2.4f * s));
            g.setColour (colour::text);
            g.drawText ("Left", lt.rectI (383.0f, 82.0f, 40.0f, 20.0f), juce::Justification::centredLeft, false);

            const auto p2 = lt.rectF (428.0f, 92.0f, 18.0f, 2.4f);
            g.setColour (tokenAqua());
            g.drawLine (p2.getX(), p2.getY(), p2.getRight(), p2.getY(), std::max (1.6f, 2.4f * s));
            g.setColour (colour::text);
            g.drawText ("Right", lt.rectI (454.0f, 82.0f, 48.0f, 20.0f), juce::Justification::centredLeft, false);
        }
        else
        {
            const auto p1 = lt.rectF (350.0f, 92.0f, 16.0f, 2.4f);
            g.setColour (tokenBlue());
            g.drawLine (p1.getX(), p1.getY(), p1.getRight(), p1.getY(), std::max (1.6f, 2.4f * s));
            g.setColour (colour::text);
            g.drawText ("Time", lt.rectI (373.0f, 82.0f, 44.0f, 20.0f), juce::Justification::centredLeft, false);

            const auto p2 = lt.rectF (421.0f, 92.0f, 16.0f, 2.4f);
            g.setColour (tokenGold());
            g.drawLine (p2.getX(), p2.getY(), p2.getRight(), p2.getY(), std::max (1.6f, 2.4f * s));
            g.setColour (colour::text);
            g.drawText ("Gain", lt.rectI (445.0f, 82.0f, 48.0f, 20.0f), juce::Justification::centredLeft, false);
        }

        // Space card top labels ("SPACE" + "Size linked" / "Manual")
        g.setColour (colour::text);
        g.setFont (font (std::clamp (10.7f * s, 7.5f, 18.0f), Weight::semibold));
        g.drawText ("SPACE", lt.rectI (762.0f, 82.0f, 70.0f, 18.0f), juce::Justification::centredLeft, false);
        const bool linked = cachedParams[dsp::mrReverb::followIndex] >= 0.5f;
        g.setColour (linked ? colour::accent : tokenGold());
        g.setFont (font (std::clamp (11.3f * s, 8.0f, 19.0f), Weight::semibold));
        g.drawText (linked ? "Size linked" : "Manual", lt.rectI (845.0f, 82.0f, 88.0f, 18.0f), juce::Justification::centredRight, false);

        // Main controls vertical group dividers
        g.setColour (colour::hairline);
        for (float x : { 363.0f, 714.0f, 831.0f })
        {
            const auto ln = lt.rectF (x, 353.0f, 1.0f, 105.0f);
            g.drawLine (ln.getX(), ln.getY(), ln.getX(), ln.getBottom(), 1.0f);
        }

        // Detail pane vertical divider
        {
            const auto ln = lt.rectF (154.0f, 494.0f, 1.0f, 102.0f);
            g.drawLine (ln.getX(), ln.getY(), ln.getX(), ln.getBottom(), 1.0f);
        }

        // Footer hairline divider between Delete and Help
        {
            const auto ln = lt.rectF (309.0f, 625.0f, 1.0f, 20.0f);
            g.drawLine (ln.getX(), ln.getY(), ln.getX(), ln.getBottom(), 1.0f);
        }

        // Footer channel or live ducking readout (x = 496..570)
        const bool showDuck = (! bypassed) && (cachedParams[dsp::mrReverb::duckIndex] > 0.001f);
        const float duckDb = previewTelemetry.active ? previewTelemetry.duckDb : liveDuckDb;
        const juce::String midStatus = showDuck
            ? ("Duck " + juce::String (duckDb, 1))
            : channelTag();
        g.setColour (showDuck ? readableTone (tokenAqua()) : colour::textDim);
        g.setFont (font (std::clamp (11.8f * s, 8.0f, 19.0f), Weight::semibold));
        g.drawText (midStatus, lt.rectI (494.0f, 622.0f, 78.0f, 26.0f), juce::Justification::centred, true);

        // Footer OUT peak pill (656, 622, 144, 26)
        const auto outBox = lt.rectF (656.0f, 622.0f, 144.0f, 26.0f);
        const float outRad = std::clamp (5.0f * s, 2.5f, 8.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (outBox, outRad);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (outBox.reduced (0.5f), outRad, 1.0f);

        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (10.8f * s, 7.5f, 18.0f), Weight::semibold));
        g.drawText ("OUT", lt.rectI (666.0f, 622.0f, 36.0f, 26.0f), juce::Justification::centredLeft, false);

        const float pkDb = previewTelemetry.active ? previewTelemetry.outputPeakDb : livePeakDb;
        const juce::String pkStr = pkDb <= -100.0f
            ? ("-" + juce::String::charToString (0x221e) + " dB")
            : ((pkDb > 0.05f ? "+" : "") + juce::String (pkDb, 1) + " dB");
        g.setColour (pkDb > 0.0f ? colour::danger : readableTone (tokenAqua()));
        g.setFont (monoFont (std::clamp (12.4f * s, 8.5f, 20.0f)));
        g.drawText (pkStr, lt.rectI (700.0f, 622.0f, 90.0f, 26.0f), juce::Justification::centredRight, false);
    }

    void MrReverbView::lookAndFeelChanged()
    {
        repaint();
    }

    void MrReverbView::visibilityChanged()
    {
        if (isShowing())
        {
            reducedMotion = setup::reducedMotionEnabled();
            startTimerHz (reducedMotion ? 8 : 30);
        }
        else
        {
            stopTimer();
        }
    }

    bool MrReverbView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey)
        {
            if (isOverlayOpen())
            {
                closeActiveOverlay();
                return true;
            }
            if (isControlsDrawerOpen())
            {
                setControlsDrawerOpen (false);
                return true;
            }
        }
        if (k.getModifiers().isCommandDown() && (k.getKeyCode() == 'Z' || k.getKeyCode() == 'z'))
        {
            if (k.getModifiers().isShiftDown())
                studio.redo();
            else
                studio.undo();
            refresh();
            return true;
        }
        return false;
    }

    // ---------------------------------------------------------------------- Model & Parameter Plumbing
    model::Effect* MrReverbView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrReverbView::effect() const { return studio.project().findEffect (effectId); }

    int MrReverbView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    juce::String MrReverbView::channelTag() const
    {
        const int ch = channel();
        return ch <= 0 ? "Master" : ("Ch " + juce::String (ch));
    }

    double MrReverbView::currentBpm() const noexcept
    {
        if (previewTelemetry.active)
            return previewTelemetry.bpm;
        const double b = studio.project().bpm;
        return (std::isfinite (b) && b >= 20.0 && b <= 400.0) ? b : 120.0;
    }

    double MrReverbView::currentSampleRate() const noexcept
    {
        return liveTelemetry.sampleRate >= 8000.0 ? liveTelemetry.sampleRate : 48000.0;
    }

    void MrReverbView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrReverbView::beginParamGesture (int paramIndex)
    {
        const auto& sp = dsp::mrReverb::specs()[static_cast<size_t> (paramIndex)];
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, true);
    }

    void MrReverbView::endParamGesture (int paramIndex)
    {
        const auto& sp = dsp::mrReverb::specs()[static_cast<size_t> (paramIndex)];
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.id, false);
    }

    void MrReverbView::setParamValue (int paramIndex, float value, bool checkpoint)
    {
        const auto& specs = dsp::mrReverb::specs();
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()) || ! std::isfinite (value))
            return;
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        const float clamped = std::clamp (dsp::choiceCount (sp) > 0 ? std::round (value) : value, sp.min, sp.max);
        edit ([&] (model::Effect& fx)
        {
            fx.params[sp.id] = clamped;
            // Turning Space automatically selects Manual mode; turning Pre-delay returns Sync to Free
            if (paramIndex == dsp::mrReverb::spaceIndex)
                fx.params[specs[dsp::mrReverb::followIndex].id] = 0.0f;
            else if (paramIndex == dsp::mrReverb::predelayIndex)
                fx.params[specs[dsp::mrReverb::syncIndex].id] = 0.0f;
        }, checkpoint);
    }

    void MrReverbView::pushWetSoloToEngine()
    {
        if (const auto* fx = studio.player().builtInEffect (effectId))
            dsp::mrReverb::setWetSolo (*const_cast<dsp::Effect*> (fx), wetSoloEnabled && ! bypassed);
    }

    void MrReverbView::projectChanged()
    {
        refresh();
    }

    void MrReverbView::refresh()
    {
        if (refreshing)
            return;
        const juce::ScopedValueSetter<bool> guard (refreshing, true);

        const auto* e = effect();
        if (e == nullptr)
            return;

        bypassed = e->bypassed;
        if (bypassed && wetSoloEnabled)
        {
            wetSoloEnabled = false;
            pushWetSoloToEngine();
        }

        const auto& specs = dsp::mrReverb::specs();
        for (size_t i = 0; i < specs.size(); ++i)
        {
            const auto it = e->params.find (specs[i].id);
            cachedParams[i] = it != e->params.end()
                ? std::clamp (it->second, specs[i].min, specs[i].max)
                : specs[i].defaultValue;
        }

        chrome->refreshFromModel();

        const bool linked = cachedParams[dsp::mrReverb::followIndex] >= 0.5f;
        followBtn->setActiveState (linked);
        followBtn->setLabel (linked ? ("Follow size  " + juce::String::charToString (0x2713)) : "Follow size");
        decayRateBtn->setRightValueText (formatParamValue (dsp::mrReverb::rateIndex, cachedParams[dsp::mrReverb::rateIndex]));

        deleteBtn->setEnabled (chrome->isCurrentPresetUser());
        undoBtn->setEnabled (studio.canUndo());
        redoBtn->setEnabled (studio.canRedo());

        traceBtn->setActiveState (traceVisible);
        traceBtn->setLabel (graphMode == 0 ? "Taps" : "FFT");
        holdBtn->setActiveState (holdEnabled);
        holdBtn->setLabel (holdEnabled ? "Held" : "Hold");
        wetSoloBtn->setActiveState (wetSoloEnabled);
        lockMixBtn->setActiveState (mixLockEnabled);
        lockMixBtn->setLabel (mixLockEnabled ? "Mix locked" : "Lock mix");

        repaint();
        for (auto& [idx, dial] : dials)
            dial->repaint();
        spaceDial->repaint();
        analyzerCanvas->repaint();
        diffusionPlot->repaint();
    }

    void MrReverbView::syncControlVisibility()
    {
        for (int i = 0; i < 3; ++i)
            graphTabs[static_cast<size_t> (i)]->setActiveState (graphMode == i);
        for (int i = 0; i < 4; ++i)
            paneTabs[static_cast<size_t> (i)]->setActiveState (paneMode == i);

        traceBtn->setLabel (graphMode == 0 ? "Taps" : "FFT");
        traceBtn->setActiveState (traceVisible);

        const int activeRow = (paneMode == 3 && graphMode == 2) ? 4 : paneMode;
        auto setRowVis = [this] (const auto& row, bool vis)
        {
            for (int idx : row)
                if (auto it = dials.find (idx); it != dials.end())
                    it->second->setVisible (vis);
        };
        setRowVis (kRoomRow,    activeRow == 0);
        setRowVis (kTimingRow,  activeRow == 1);
        setRowVis (kFiltersRow, activeRow == 2);
        setRowVis (kDecayEqRow, activeRow == 3);
        setRowVis (kPostEqRow,  activeRow == 4);
        diffusionPlot->setVisible (activeRow == 2);
        analyzerCanvas->repaint();
    }

    void MrReverbView::ensureImpulseTrace() const
    {
        std::ostringstream key;
        key << std::lround (currentBpm() * 10.0) << ':';
        for (int idx : { dsp::mrReverb::sizeIndex, dsp::mrReverb::dampingIndex, dsp::mrReverb::widthIndex,
                         dsp::mrReverb::predelayIndex, dsp::mrReverb::lowCutIndex, dsp::mrReverb::spaceIndex,
                         dsp::mrReverb::followIndex, dsp::mrReverb::rateIndex, dsp::mrReverb::brightIndex,
                         dsp::mrReverb::characterIndex, dsp::mrReverb::distanceIndex, dsp::mrReverb::attackIndex,
                         dsp::mrReverb::earlyIndex, dsp::mrReverb::diffusionIndex, dsp::mrReverb::feedbackIndex,
                         dsp::mrReverb::syncIndex, dsp::mrReverb::earlyWidthIndex, dsp::mrReverb::inputHPIndex,
                         dsp::mrReverb::inputLPIndex, dsp::mrReverb::diffFreqIndex, dsp::mrReverb::diffGainIndex,
                         dsp::mrReverb::decayLowHzIndex, dsp::mrReverb::decayLowIndex,
                         dsp::mrReverb::decayMidHzIndex, dsp::mrReverb::decayMidIndex,
                         dsp::mrReverb::decayHighHzIndex, dsp::mrReverb::decayHighIndex,
                         dsp::mrReverb::postLowHzIndex, dsp::mrReverb::postLowIndex,
                         dsp::mrReverb::postMidHzIndex, dsp::mrReverb::postMidIndex,
                         dsp::mrReverb::postHighHzIndex, dsp::mrReverb::postHighIndex,
                         dsp::mrReverb::postQIndex })
        {
            key << std::lround (static_cast<double> (cachedParams[static_cast<size_t> (idx)]) * 1000.0) << ',';
        }
        const auto nextKey = key.str();
        if (nextKey == cachedTraceKey)
            return;
        cachedTraceKey = nextKey;
        cachedTrace = dsp::mrReverb::computeImpulseTrace (cachedParams, currentBpm(), 48000.0);
    }

    void MrReverbView::updateSpectrumFromTelemetry()
    {
        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            if (dsp::mrReverb::readTelemetry (*fx, liveTelemetry))
            {
                livePeakDb = liveTelemetry.outputPeakLinear > 1.0e-6f
                    ? (20.0f * std::log10 (liveTelemetry.outputPeakLinear))
                    : -120.0f;
                liveDuckDb = liveTelemetry.duckDb;
                if (graphMode != 0 && traceVisible && ! holdEnabled)
                {
                    computeFft129 (liveTelemetry.wetL, liveTelemetry.sampleRate, liveSpecL);
                    computeFft129 (liveTelemetry.wetR, liveTelemetry.sampleRate, liveSpecR);
                }
            }
        }
    }

    void MrReverbView::timerCallback()
    {
        const bool nextReduced = setup::reducedMotionEnabled();
        if (nextReduced != reducedMotion)
        {
            reducedMotion = nextReduced;
            startTimerHz (reducedMotion ? 8 : 30);
        }
        chrome->syncAutomatedValues();
        updateSpectrumFromTelemetry();
        // 30 s covers the longest tail the picture shows; the reflections move only while something is heard
        const bool levelsMoved = levels.update (studio.player().builtInEffect (effectId), studio.player().sampleRateInUse(), 30.0);
        if (! holdEnabled && (graphMode == 0 ? levelsMoved : traceVisible))
            analyzerCanvas->repaint();
        // Repaint footer OUT peak / Duck status area
        const auto lt = computeLayout (getLocalBounds());
        repaint (lt.rectI (490.0f, 620.0f, 316.0f, 32.0f));
    }

    // ---------------------------------------------------------------------- Public View Controls
    void MrReverbView::setGraphView (int mode)
    {
        graphMode = std::clamp (mode, 0, 2);
        paneMode = (graphMode == 0 ? 0 : 3);
        syncControlVisibility();
        repaint();
    }

    void MrReverbView::setDetailPane (int pane)
    {
        paneMode = std::clamp (pane, 0, 3);
        if (paneMode == 3 && graphMode == 0)
            graphMode = 1;
        syncControlVisibility();
        repaint();
    }

    void MrReverbView::setTraceVisible (bool visible)
    {
        traceVisible = visible;
        traceBtn->setActiveState (traceVisible);
        analyzerCanvas->repaint();
    }

    void MrReverbView::setHoldEnabled (bool hold)
    {
        holdEnabled = hold;
        if (holdEnabled)
        {
            ensureImpulseTrace();
            HoldSnapshot snap;
            snap.params = cachedParams;
            snap.preMs = dsp::mrReverb::effectivePreDelayMs (
                cachedParams[dsp::mrReverb::predelayIndex],
                static_cast<int> (std::lround (cachedParams[dsp::mrReverb::syncIndex])),
                currentBpm());
            snap.trace = cachedTrace;
            snap.specL = previewTelemetry.active ? previewTelemetry.specL : liveSpecL;
            snap.specR = previewTelemetry.active ? previewTelemetry.specR : liveSpecR;
            heldSnapshot = std::move (snap);
        }
        else
        {
            heldSnapshot.reset();
        }
        holdBtn->setActiveState (holdEnabled);
        holdBtn->setLabel (holdEnabled ? "Held" : "Hold");
        analyzerCanvas->repaint();
    }

    void MrReverbView::setWetSoloEnabled (bool solo)
    {
        if (bypassed && solo)
            solo = false;
        wetSoloEnabled = solo;
        pushWetSoloToEngine();
        wetSoloBtn->setActiveState (wetSoloEnabled);
        repaint();
    }

    void MrReverbView::setMixLockEnabled (bool locked)
    {
        mixLockEnabled = locked;
        chrome->setMixLockEnabled (mixLockEnabled);
        lockMixBtn->setActiveState (mixLockEnabled);
        lockMixBtn->setLabel (mixLockEnabled ? "Mix locked" : "Lock mix");
        repaint();
    }

    void MrReverbView::setReducedMotion (bool reduced)
    {
        reducedMotion = reduced;
        if (isTimerRunning())
            startTimerHz (reducedMotion ? 8 : 30);
    }

    bool MrReverbView::commitParamText (int paramIndex, const juce::String& text)
    {
        const auto parsed = parseParamText (paramIndex, text);
        if (! parsed.has_value())
            return false;
        setParamValue (paramIndex, *parsed, true);
        return true;
    }

    void MrReverbView::toggleFollowSize()
    {
        const auto& specs = dsp::mrReverb::specs();
        const bool wasLinked = cachedParams[dsp::mrReverb::followIndex] >= 0.5f;
        edit ([&] (model::Effect& fx)
        {
            if (wasLinked)
            {
                const double est = dsp::mrReverb::linkedDecaySeconds (cachedParams[dsp::mrReverb::sizeIndex]);
                fx.params[specs[dsp::mrReverb::spaceIndex].id] = std::clamp (static_cast<float> (std::round (est * 100.0) / 100.0), 0.2f, 12.0f);
                fx.params[specs[dsp::mrReverb::followIndex].id] = 0.0f;
            }
            else
            {
                fx.params[specs[dsp::mrReverb::followIndex].id] = 1.0f;
            }
        }, true);
    }

    void MrReverbView::initBank()
    {
        chrome->initActiveBankToDefault();
        refresh();
    }

    void MrReverbView::openPresetOverlay() { overlayHost->openPresets(); }
    void MrReverbView::openSavePresetOverlay() { overlayHost->openSavePreset(); }
    void MrReverbView::openDeletePresetOverlay() { overlayHost->openDeletePreset(); }
    void MrReverbView::openHelpOverlay() { overlayHost->openHelp(); }
    void MrReverbView::openNumericEntryOverlay (const std::vector<int>& paramIndices) { overlayHost->openNumeric (paramIndices); }
    void MrReverbView::closeActiveOverlay() { overlayHost->close(); }
    bool MrReverbView::isOverlayOpen() const noexcept { return overlayHost->isOpen(); }
    bool MrReverbView::isHelpOverlayOpen() const noexcept { return overlayHost->isOpen() && overlayHost->currentKind() == OverlayHost::Kind::help; }
    bool MrReverbView::isPresetOverlayOpen() const noexcept { return overlayHost->isOpen() && overlayHost->currentKind() == OverlayHost::Kind::presets; }

    juce::Result MrReverbView::saveUserPreset (const juce::String& name)
    {
        const auto trimmed = name.trim();
        if (trimmed.isEmpty())
            return juce::Result::fail ("Choose a non-empty preset name.");
        for (const auto& bp : dsp::builtInPresets (dsp::EffectType::reverb))
            if (trimmed.equalsIgnoreCase (juce::String::fromUTF8 (bp.name.c_str())))
                return juce::Result::fail ("Choose a unique name (cannot overwrite a factory preset).");
        if (trimmed.equalsIgnoreCase ("Default"))
            return juce::Result::fail ("Choose a unique name.");

        effectPresets::UserPreset up;
        up.type = dsp::EffectType::reverb;
        up.name = trimmed;
        up.description = "User preset";
        const auto& specs = dsp::mrReverb::specs();
        for (size_t i = 0; i < specs.size(); ++i)
            up.params[specs[i].id] = cachedParams[i];

        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::reverb);
        const auto res = effectPresets::save (folder, up);
        if (res.wasOk())
        {
            chrome->reloadPresets();
            chrome->recallPreset (trimmed, up.params, true);
            refresh();
        }
        return res;
    }

    bool MrReverbView::deleteCurrentUserPreset()
    {
        if (! chrome->isCurrentPresetUser())
            return false;
        const auto name = chrome->currentUserPresetName();
        if (name.isEmpty())
            return false;
        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::reverb);
        const auto file = effectPresets::fileFor (folder, name);
        const bool removed = file.existsAsFile() && file.deleteFile();
        chrome->reloadPresets();
        refresh();
        return removed;
    }

    void MrReverbView::recallExamplePreset (const juce::String& exampleId)
    {
        const auto& specs = dsp::mrReverb::specs();
        for (const auto& ex : examplePresets())
        {
            if (exampleId.equalsIgnoreCase (ex.id) || exampleId.equalsIgnoreCase (ex.name))
            {
                std::map<std::string, float> m;
                for (size_t i = 0; i < specs.size(); ++i)
                    m[specs[i].id] = ex.values[i];
                chrome->recallPreset (ex.name, m, false);
                refresh();
                return;
            }
        }
    }

    void MrReverbView::selectBank (int bankIndex) { chrome->selectBank (bankIndex); refresh(); }
    void MrReverbView::copyActiveBankToOther() { chrome->copyActiveBankToOther(); refresh(); }
    void MrReverbView::restoreActiveBankToPreset() { chrome->restoreActiveBankToPreset(); refresh(); }
    int MrReverbView::activeBankIndex() const noexcept { return chrome->activeBankIndex(); }
    void MrReverbView::setControlsDrawerOpen (bool open) { chrome->setControlsDrawerOpen (open); }
    bool MrReverbView::isControlsDrawerOpen() const noexcept { return chrome->isControlsDrawerOpen(); }
    int MrReverbView::controlsDrawerParamCount() const noexcept { return chrome->controlsDrawerParamCount(); }
    juce::String MrReverbView::currentPresetLabel() const { return chrome->currentPresetLabel(); }
    bool MrReverbView::isHeaderActiveOn() const noexcept { return chrome->isActiveOn(); }

    void MrReverbView::setPreviewTelemetry (const PreviewTelemetry& preview)
    {
        previewTelemetry = preview;
        cachedTraceKey.clear();
        repaint();
        analyzerCanvas->repaint();
    }

    void MrReverbView::clearPreviewTelemetry()
    {
        previewTelemetry = {};
        cachedTraceKey.clear();
        repaint();
        analyzerCanvas->repaint();
    }

    void MrReverbView::refreshImpulseProbeNow()
    {
        cachedTraceKey.clear();
        ensureImpulseTrace();
        analyzerCanvas->repaint();
    }
}
