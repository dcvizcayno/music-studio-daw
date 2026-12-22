#include "MrFlangerView.h"

#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../ui/TablerIcons.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;
    namespace mf = dsp::mrFlanger;

    namespace
    {
        constexpr float kKnobStartDeg = 221.0f; // -139 deg from 12 o'clock (278 deg travel)
        constexpr float kKnobEndDeg   = 499.0f; // +139 deg from 12 o'clock
        constexpr float kHalfSweepDeg = 139.0f;
        constexpr double kMinDelayMs  = 0.15;
        constexpr double kMaxDelayMs  = 22.0;   // Matches MrFlanger.cpp: maxDelayMs(24.0) - 2.0
        constexpr double kMaxExcursionCapMs = 8.0;

        constexpr const char* kParamIds[8] {
            "rate", "sync", "syncRate", "depth", "delayMs", "feedback", "phaseDeg", "mix"
        };

        constexpr const char* kSyncDivisionNames[10] {
            "1/16", "1/8T", "1/8", "1/8.", "1/4", "1/2", "1 bar", "2 bars", "4 bars", "8 bars"
        };

        [[nodiscard]] juce::String utf8Degree()
        {
            return juce::String::fromUTF8 ("\xC2\xB0");
        }

        [[nodiscard]] juce::String utf8Minus()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92");
        }

        [[nodiscard]] juce::String utf8Infinity()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x9E");
        }

        [[nodiscard]] juce::String utf8Middot()
        {
            return juce::String::fromUTF8 (" \xC2\xB7 ");
        }

        [[nodiscard]] float degToRad (float deg) noexcept
        {
            return deg * (std::numbers::pi_v<float> / 180.0f);
        }

        [[nodiscard]] juce::Point<float> polarPoint (juce::Point<float> c, float r, float degFromTop) noexcept
        {
            const float rad = degToRad (degFromTop);
            return { c.x + r * std::sin (rad), c.y - r * std::cos (rad) };
        }

        [[nodiscard]] juce::Colour plotSurface() noexcept
        {
            return currentLook().dark
                ? colour::canvas.interpolatedWith (colour::meterTrack, 0.50f)
                : colour::canvas.interpolatedWith (colour::raised, 0.45f);
        }

        [[nodiscard]] juce::Colour cardHairline() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.19f);
        }

        [[nodiscard]] juce::Colour strokeLine() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.27f);
        }

        [[nodiscard]] juce::Colour onPillText (juce::Colour bg) noexcept
        {
            return bg.getPerceivedBrightness() > 0.52f ? colour::onContent : colour::pianoWhite;
        }

        [[nodiscard]] juce::String formatTrimmed (double v, int maxDecimals)
        {
            juce::String s (v, maxDecimals);
            if (s.containsChar ('.'))
            {
                while (s.endsWithChar ('0'))
                    s = s.dropLastCharacters (1);
                if (s.endsWithChar ('.'))
                    s = s.dropLastCharacters (1);
            }
            if (s == "-0")
                s = "0";
            return s;
        }

        [[nodiscard]] double linearToDb (float peak) noexcept
        {
            return peak > 1.0e-6f ? (20.0 * std::log10 (static_cast<double> (peak))) : -120.0;
        }

        [[nodiscard]] juce::String formatPeakDb (double db)
        {
            if (db <= -119.99)
                return utf8Minus() + utf8Infinity();
            const double rounded = std::abs (db) < 0.05 ? 0.0 : db;
            const juce::String prefix = rounded >= 0.05 ? "+" : (rounded <= -0.05 ? utf8Minus() : "");
            return prefix + juce::String (std::abs (rounded), 1);
        }

        [[nodiscard]] const juce::Path& infoCircleIconPath()
        {
            static const juce::Path p = []
            {
                juce::Path path;
                path.addEllipse (3.0f, 3.0f, 18.0f, 18.0f);
                path.startNewSubPath (12.0f, 8.8f);
                path.lineTo (12.0f, 9.2f);
                path.startNewSubPath (11.0f, 12.0f);
                path.lineTo (12.0f, 12.0f);
                path.lineTo (12.0f, 16.0f);
                path.lineTo (13.2f, 16.0f);
                return path;
            }();
            return p;
        }

        void drawVectorIcon24 (juce::Graphics& g, const juce::Path& iconPath, juce::Rectangle<float> box,
                               juce::Colour c, float strokeWidth)
        {
            const float side = std::min (box.getWidth(), box.getHeight());
            const float sc = side / 24.0f;
            const float ox = box.getCentreX() - side * 0.5f;
            const float oy = box.getCentreY() - side * 0.5f;
            g.setColour (c);
            g.strokePath (iconPath,
                          juce::PathStrokeType (strokeWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded),
                          juce::AffineTransform::scale (sc).translated (ox, oy));
        }

        void drawArcSegment (juce::Graphics& g, juce::Point<float> c, float r,
                             float startDegFromTop, float endDegFromTop,
                             juce::Colour col, float strokeWidth)
        {
            if (std::abs (endDegFromTop - startDegFromTop) < 0.05f || r <= 1.0f)
                return;
            juce::Path p;
            p.addCentredArc (c.x, c.y, r, r, 0.0f, degToRad (startDegFromTop), degToRad (endDegFromTop), true);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        /** Scrollable, token-styled rendering of the built-in mr-flanger Help guide. */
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

        struct KnobEnterKeyListener final : public juce::KeyListener
        {
            explicit KnobEnterKeyListener (std::function<void (juce::Component*)> onEnter)
                : callback (std::move (onEnter)) {}

            bool keyPressed (const juce::KeyPress& k, juce::Component* originating) override
            {
                if (k == juce::KeyPress::returnKey && callback)
                {
                    callback (originating);
                    return true;
                }
                return false;
            }

            std::function<void (juce::Component*)> callback;
        };

        juce::Component::SafePointer<juce::DialogWindow>& helpWindow()
        {
            static juce::Component::SafePointer<juce::DialogWindow> w;
            return w;
        }
    }

    // =========================================================================================
    // Local v5.1 Layered Rotary Dial LookAndFeel (scoped strictly to MrFlangerView's 7 knobs)
    // =========================================================================================
    struct MrFlangerView::KnobLookAndFeel final : public juce::LookAndFeel_V4
    {
        explicit KnobLookAndFeel (MrFlangerView& o) : owner (o) {}

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                               float /*startAngle*/, float /*endAngle*/, juce::Slider& s) override
        {
            const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
            const float side = std::min (bounds.getWidth(), bounds.getHeight());
            const int paramIdx = static_cast<int> (s.getProperties().getWithDefault ("mfParamIndex", mf::rateIndex));
            const bool isBig = static_cast<bool> (s.getProperties().getWithDefault ("mfBigDial", false));
            const float baseRingR = isBig ? 55.0f : 31.0f;
            const float baseHalf  = isBig ? 68.0f : 43.0f;
            const float sc = side / std::max (1.0f, 2.0f * baseHalf);

            const auto c = bounds.getCentre();
            const float r = baseRingR * sc;
            const bool smallZoom = owner.currentScale() < 0.70f;
            const bool dark = currentLook().dark;
            const bool isFocused = s.hasKeyboardFocus (true) || owner.focusOverrideParam == paramIdx;
            const bool isBipolar = (paramIdx == mf::feedbackIndex);
            const bool isChoice = (paramIdx == mf::syncRateIndex);

            const float angleDeg = -kHalfSweepDeg + 2.0f * kHalfSweepDeg * std::clamp (pos, 0.0f, 1.0f);
            const float zeroDeg = isBipolar ? 0.0f : -kHalfSweepDeg;
            const auto col = owner.paramColour (paramIdx);
            const auto plotBg = plotSurface();
            const auto shade = dark ? colour::canvas.darker (0.35f) : colour::lineStrong.withAlpha (0.35f);
            const auto dialBase = colour::control;

            // Soft drop shadow
            {
                const float shR = (baseRingR + 10.0f) * sc;
                juce::ColourGradient sh (shade.withAlpha (dark ? 0.78f : 0.20f), c.x, c.y + 4.0f * sc,
                                         shade.withAlpha (0.0f), c.x, c.y + 4.0f * sc + shR, true);
                g.setGradientFill (sh);
                g.fillEllipse (c.x - shR, c.y + 4.0f * sc - shR, shR * 2.0f, shR * 2.0f);
            }

            // Recessed backing ring
            {
                const float backR = (baseRingR + 2.0f) * sc;
                g.setColour (plotBg);
                g.fillEllipse (c.x - backR, c.y - backR, backR * 2.0f, backR * 2.0f);
                g.setColour (shade.withAlpha (0.8f));
                g.drawEllipse (c.x - backR, c.y - backR, backR * 2.0f, backR * 2.0f, std::max (0.8f, 1.2f * sc));
            }

            // Perimeter ticks
            const int tickCount = isChoice ? 9 : (isBig ? 50 : 30);
            for (int i = 0; i <= tickCount; ++i)
            {
                const bool major = isChoice || (i % 5 == 0);
                if (! major && smallZoom && (i % 2 != 0))
                    continue;
                const float deg = -kHalfSweepDeg + (2.0f * kHalfSweepDeg) * (static_cast<float> (i) / static_cast<float> (tickCount));
                const auto p0 = polarPoint (c, (baseRingR + 5.0f) * sc, deg);
                const auto p1 = polarPoint (c, (baseRingR + (major ? 10.0f : 6.5f)) * sc, deg);
                g.setColour (major ? colour::textDim : strokeLine());
                g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.7f, (major ? 1.65f : 1.1f) * sc));
            }

            // Soft glow halo around active arc
            if (! owner.bypassed)
            {
                drawArcSegment (g, c, r, zeroDeg, angleDeg, col.withAlpha (0.06f), std::max (2.0f, 13.0f * sc));
                drawArcSegment (g, c, r, zeroDeg, angleDeg, col.withAlpha (0.12f), std::max (1.6f, 8.5f * sc));
                drawArcSegment (g, c, r, zeroDeg, angleDeg, col.withAlpha (0.22f), std::max (1.2f, 5.0f * sc));
            }

            // Base arc track + active value arc
            drawArcSegment (g, c, r, -kHalfSweepDeg, kHalfSweepDeg, strokeLine(), std::max (1.5f, (isBig ? 4.5f : 3.2f) * sc));
            drawArcSegment (g, c, r, zeroDeg, angleDeg, col, std::max (1.8f, (isBig ? 4.9f : 3.6f) * sc));

            // Outer metallic bezel
            {
                const float outerR = (baseRingR - 3.0f) * sc;
                juce::ColourGradient bezel (dialBase.interpolatedWith (colour::text, dark ? 0.42f : 0.08f), c.x, c.y - outerR,
                                            dialBase.interpolatedWith (colour::canvas, 0.55f), c.x, c.y + outerR, false);
                g.setGradientFill (bezel);
                g.fillEllipse (c.x - outerR, c.y - outerR, outerR * 2.0f, outerR * 2.0f);
                g.setColour (shade.withAlpha (0.85f));
                g.drawEllipse (c.x - outerR, c.y - outerR, outerR * 2.0f, outerR * 2.0f, std::max (0.8f, 1.1f * sc));
            }

            // Inner recessed batten + subtle machined concentric grooves
            {
                const float batR = (baseRingR - 5.0f) * sc;
                juce::ColourGradient bat (dialBase.interpolatedWith (colour::text, dark ? 0.14f : 0.04f),
                                          c.x - batR * 0.15f, c.y - batR * 0.35f,
                                          plotBg, c.x, c.y + batR, true);
                g.setGradientFill (bat);
                g.fillEllipse (c.x - batR, c.y - batR, batR * 2.0f, batR * 2.0f);
                g.setColour (plotBg);
                g.drawEllipse (c.x - batR, c.y - batR, batR * 2.0f, batR * 2.0f, std::max (0.7f, 1.0f * sc));

                const int grooves = isBig ? 6 : 3;
                g.setColour (plotBg.interpolatedWith (colour::text, 0.14f).withAlpha (0.55f));
                for (int i = 0; i < grooves; ++i)
                {
                    const float gr = (baseRingR - 7.0f - static_cast<float> (i) * 1.6f) * sc;
                    if (gr > 4.0f)
                        g.drawEllipse (c.x - gr, c.y - gr, gr * 2.0f, gr * 2.0f, std::max (0.4f, 0.5f * sc));
                }
            }

            // Center cap face
            {
                const float capR = (baseRingR - (isBig ? 18.0f : 13.0f)) * sc;
                juce::ColourGradient cap (dialBase.interpolatedWith (colour::pianoWhite, dark ? 0.14f : 0.55f),
                                          c.x - capR * 0.12f, c.y - capR * 0.42f,
                                          dialBase.interpolatedWith (colour::canvas, dark ? 0.48f : 0.16f),
                                          c.x, c.y + capR, true);
                g.setGradientFill (cap);
                g.fillEllipse (c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f);
                g.setColour (cardHairline());
                g.drawEllipse (c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f, std::max (0.7f, 0.9f * sc));
            }

            // Pointer needle + tip dot on arc
            {
                const auto pIn = polarPoint (c, (isBig ? (baseRingR - 15.0f) : (baseRingR * 0.35f)) * sc, angleDeg);
                const auto pOut = polarPoint (c, (baseRingR - 5.0f) * sc, angleDeg);
                g.setColour (colour::text);
                g.drawLine (pIn.x, pIn.y, pOut.x, pOut.y, std::max (1.5f, (isBig ? 3.0f : 2.6f) * sc));

                const auto tip = polarPoint (c, r, angleDeg);
                const float dotR = std::max (1.8f, (isBig ? 3.7f : 2.9f) * sc);
                g.setColour (col);
                g.fillEllipse (tip.x - dotR, tip.y - dotR, dotR * 2.0f, dotR * 2.0f);
                g.setColour (plotBg);
                g.drawEllipse (tip.x - dotR, tip.y - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.7f, 1.1f * sc));
            }

            // Main dial internal readout (Rate / Division / Feedback)
            if (isBig)
            {
                juce::String primary;
                juce::String unit;
                if (paramIdx == mf::rateIndex)
                {
                    primary = juce::String (owner.paramRate, 2);
                    unit = "Hz";
                }
                else if (paramIdx == mf::syncRateIndex)
                {
                    const int idx = std::clamp (owner.paramSyncChoice, 0, 9);
                    primary = kSyncDivisionNames[idx];
                    unit = "cycle";
                }
                else
                {
                    primary = MrFlangerView::formatParamValue (mf::feedbackIndex, owner.paramFeedback);
                }

                const float capD = (baseRingR - 19.0f) * 2.0f * sc;
                const float maxTextH = (unit.isEmpty() ? 22.0f : 21.0f) * sc;
                const float adaptiveH = std::min (maxTextH, (104.0f / static_cast<float> (std::max (3, primary.length()))) * sc);
                g.setColour (col);
                g.setFont (monoFont (std::max (9.0f, adaptiveH)));
                const auto primaryRect = juce::Rectangle<float> (c.x - capD * 0.5f,
                                                                 c.y + (unit.isEmpty() ? -12.0f : -16.0f) * sc,
                                                                 capD, 24.0f * sc);
                g.drawFittedText (primary, primaryRect.toNearestInt(), juce::Justification::centred, 1, 0.72f);

                if (unit.isNotEmpty())
                {
                    g.setColour (colour::textDim);
                    g.setFont (font (std::max (7.5f, 12.0f * sc), Weight::medium));
                    const auto unitRect = juce::Rectangle<float> (c.x - capD * 0.45f, c.y + 8.0f * sc, capD * 0.9f, 16.0f * sc);
                    g.drawText (unit, unitRect.toNearestInt(), juce::Justification::centred, false);
                }
            }

            // Keyboard focus ring
            if (isFocused)
            {
                const float fR = (baseRingR + 11.5f) * sc;
                g.setColour (colour::accent);
                g.drawEllipse (c.x - fR, c.y - fR, fR * 2.0f, fR * 2.0f, std::max (1.4f, 1.8f * sc));
            }
        }

        MrFlangerView& owner;
    };

    // =========================================================================================
    // Free / Sync Mode Segmented Control (Left Bank)
    // =========================================================================================
    struct MrFlangerView::ModeSegmented final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ModeSegmented (MrFlangerView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Tempo Sync Mode");
            setTooltip ("Switch between Free rate (Hz) and Tempo Sync divisions while preserving both values");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float sc = owner.currentScale();
            const float rad = std::clamp (7.0f * sc, 4.0f, 10.0f);
            const float innerRad = std::clamp (5.0f * sc, 3.0f, 8.0f);

            g.setColour (plotSurface());
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : strokeLine());
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const auto inner = r.reduced (std::max (2.0f, 2.5f * sc));
            const float halfW = inner.getWidth() * 0.5f;
            const auto leftCell = inner.withWidth (halfW);
            const auto rightCell = inner.withLeft (inner.getX() + halfW);

            const auto activeFill = colour::accent;
            const auto activeCell = owner.syncOn ? rightCell : leftCell;
            g.setColour (activeFill);
            g.fillRoundedRectangle (activeCell, innerRad);

            const float fs = std::clamp ((sc < 0.70f ? 14.2f : 13.2f) * sc, 8.5f, 22.0f);
            g.setFont (font (fs, Weight::semibold));
            g.setColour (! owner.syncOn ? onPillText (activeFill) : colour::textDim);
            g.drawFittedText ("Free", leftCell.toNearestInt(), juce::Justification::centred, 1, 0.78f);
            g.setColour (owner.syncOn ? onPillText (activeFill) : colour::textDim);
            g.drawFittedText ("Sync", rightCell.toNearestInt(), juce::Justification::centred, 1, 0.78f);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            const bool wantSync = e.position.x >= static_cast<float> (getWidth()) * 0.5f;
            owner.setSyncMode (wantSync);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey)
            {
                owner.setSyncMode (false);
                return true;
            }
            if (k == juce::KeyPress::rightKey)
            {
                owner.setSyncMode (true);
                return true;
            }
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                owner.setSyncMode (! owner.syncOn);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrFlangerView& owner;
    };

    // =========================================================================================
    // Negative / Positive Bipolar Feedback Sign Selector (Right Bank)
    // =========================================================================================
    struct MrFlangerView::SignSegmented final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit SignSegmented (MrFlangerView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Feedback Polarity");
            setTooltip ("Flip Feedback sign while preserving magnitude. At 0%, both signs stay unselected because zero has no polarity.");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float sc = owner.currentScale();
            const float rad = std::clamp (7.0f * sc, 4.0f, 10.0f);
            const float innerRad = std::clamp (5.0f * sc, 3.0f, 8.0f);

            g.setColour (plotSurface());
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : strokeLine());
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const auto inner = r.reduced (std::max (2.0f, 2.5f * sc));
            const float halfW = inner.getWidth() * 0.5f;
            const auto negCell = inner.withWidth (halfW);
            const auto posCell = inner.withLeft (inner.getX() + halfW);

            const int sign = std::abs (owner.paramFeedback) <= 1.0e-4f ? 0 : (owner.paramFeedback > 0.0f ? 1 : -1);
            const auto negFill = owner.negativeColour();
            const auto posFill = owner.secondaryColour();

            if (sign < 0)
            {
                g.setColour (negFill);
                g.fillRoundedRectangle (negCell, innerRad);
            }
            else if (sign > 0)
            {
                g.setColour (posFill);
                g.fillRoundedRectangle (posCell, innerRad);
            }

            const float fs = std::clamp ((sc < 0.70f ? 14.0f : 13.0f) * sc, 8.0f, 22.0f);
            g.setFont (font (fs, Weight::semibold));
            g.setColour (sign < 0 ? onPillText (negFill) : colour::textDim);
            g.drawFittedText ("Negative", negCell.toNearestInt(), juce::Justification::centred, 1, 0.72f);
            g.setColour (sign > 0 ? onPillText (posFill) : colour::textDim);
            g.drawFittedText ("Positive", posCell.toNearestInt(), juce::Justification::centred, 1, 0.72f);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            const bool wantPositive = e.position.x >= static_cast<float> (getWidth()) * 0.5f;
            owner.applyFeedbackSign (wantPositive);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey)
            {
                owner.applyFeedbackSign (false);
                return true;
            }
            if (k == juce::KeyPress::rightKey)
            {
                owner.applyFeedbackSign (true);
                return true;
            }
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                owner.applyFeedbackSign (owner.paramFeedback <= 0.0f);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrFlangerView& owner;
    };

    // =========================================================================================
    // Sweep / X/Y View Selector (Center LFO Header, Editor-Only)
    // =========================================================================================
    struct MrFlangerView::ViewSegmented final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ViewSegmented (MrFlangerView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Stereo LFO View");
            setTooltip ("Toggle between Sweep (delay over one cycle) and X/Y (left vs right LFO modulation geometry)");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float sc = owner.currentScale();
            const float rad = std::clamp (6.0f * sc, 3.5f, 9.0f);
            const float innerRad = std::clamp (4.5f * sc, 2.5f, 7.0f);

            g.setColour (colour::raised);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : strokeLine());
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const auto inner = r.reduced (std::max (1.5f, 2.0f * sc));
            const float sweepW = inner.getWidth() * 0.555f;
            const auto sweepCell = inner.withWidth (sweepW);
            const auto xyCell = inner.withLeft (inner.getX() + sweepW);

            const auto activeFill = colour::accent;
            g.setColour (activeFill);
            g.fillRoundedRectangle (owner.xyMode ? xyCell : sweepCell, innerRad);

            const float fs = std::clamp ((sc < 0.70f ? 14.0f : 12.8f) * sc, 8.0f, 21.0f);
            g.setFont (font (fs, Weight::semibold));
            g.setColour (! owner.xyMode ? onPillText (activeFill) : colour::text);
            g.drawFittedText ("Sweep", sweepCell.toNearestInt(), juce::Justification::centred, 1, 0.76f);
            g.setColour (owner.xyMode ? onPillText (activeFill) : colour::text);
            g.drawFittedText ("X/Y", xyCell.toNearestInt(), juce::Justification::centred, 1, 0.76f);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            const bool wantXy = e.position.x >= static_cast<float> (getWidth()) * 0.555f;
            owner.setXyMode (wantXy);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey)
            {
                owner.setXyMode (false);
                return true;
            }
            if (k == juce::KeyPress::rightKey)
            {
                owner.setXyMode (true);
                return true;
            }
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                owner.setXyMode (! owner.xyMode);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrFlangerView& owner;
    };

    // =========================================================================================
    // Clickable Main Dial Label Button (opens precise numeric or division entry)
    // =========================================================================================
    struct MrFlangerView::MainLabelButton final : public juce::Button
    {
        MainLabelButton (MrFlangerView& o, bool isFeedbackLabel)
            : juce::Button (isFeedbackLabel ? "Edit Feedback" : "Edit Rate"),
              owner (o),
              feedbackLabel (isFeedbackLabel)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTooltip (isFeedbackLabel
                            ? "Click or press Enter to type exact Feedback percentage (-95 to +95)"
                            : "Click or press Enter to type exact Rate (Hz) or Sync Division");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool /*down*/) override
        {
            const auto r = getLocalBounds().toFloat();
            const float sc = owner.currentScale();
            if (highlighted || hasKeyboardFocus (false))
            {
                g.setColour (colour::controlHover.withAlpha (0.45f));
                g.fillRoundedRectangle (r.reduced (1.0f), std::clamp (5.0f * sc, 3.0f, 7.0f));
                if (hasKeyboardFocus (false))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (r.reduced (1.0f), std::clamp (5.0f * sc, 3.0f, 7.0f), 1.4f);
                }
            }
            const juce::String labelText = feedbackLabel ? "Feedback" : (owner.syncOn ? "Division" : "Rate");
            const float fs = std::clamp ((sc < 0.70f ? 16.5f : 15.2f) * sc, 9.5f, 26.0f);
            g.setColour (colour::text);
            g.setFont (font (fs, Weight::semibold));
            g.drawFittedText (labelText, getLocalBounds(), juce::Justification::centred, 1, 0.80f);
        }

        void clicked() override
        {
            const int pIdx = feedbackLabel ? mf::feedbackIndex : (owner.syncOn ? mf::syncRateIndex : mf::rateIndex);
            owner.openInlineEditorForParam (pIdx, getBounds());
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrFlangerView& owner;
        bool feedbackLabel = false;
    };

    // =========================================================================================
    // Editable Secondary Value Readout Field (Depth / Delay / Phase / Mix)
    // =========================================================================================
    struct MrFlangerView::ValueReadout final : public juce::Component, public juce::SettableTooltipClient
    {
        ValueReadout (MrFlangerView& o, int pIdx) : owner (o), paramIndex (pIdx)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::IBeamCursor);
            setTitle ("Edit " + juce::String (dsp::paramSpecs (dsp::EffectType::mrFlanger)[static_cast<size_t> (pIdx)].name));
            setTooltip ("Click or press Enter to type an exact value");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float sc = owner.currentScale();
            const float rad = std::clamp (6.0f * sc, 3.5f, 9.0f);

            g.setColour (plotSurface());
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : (hovered ? strokeLine() : cardHairline()));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            double val = 0.0;
            if (paramIndex == mf::depthIndex)       val = owner.paramDepth;
            else if (paramIndex == mf::delayIndex)  val = owner.paramDelayMs;
            else if (paramIndex == mf::phaseIndex)  val = owner.paramPhaseDeg;
            else if (paramIndex == mf::mixIndex)    val = owner.paramMix;

            const auto text = MrFlangerView::formatParamValue (paramIndex, val);
            const float fs = std::clamp ((sc < 0.70f ? 14.5f : 13.6f) * sc, 8.5f, 24.0f);
            g.setColour (owner.paramColour (paramIndex));
            g.setFont (monoFont (fs));
            g.drawFittedText (text, getLocalBounds().reduced (3, 1), juce::Justification::centred, 1, 0.72f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered = false; repaint(); }

        void mouseDown (const juce::MouseEvent&) override
        {
            grabKeyboardFocus();
            owner.openInlineEditorForParam (paramIndex, getBounds());
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.openInlineEditorForParam (paramIndex, getBounds());
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrFlangerView& owner;
        int paramIndex = 0;
        bool hovered = false;
    };

    // =========================================================================================
    // Center Stereo LFO Display (Sweep & X/Y + Conditional Stereo IN/OUT Peak Meter Wells)
    // =========================================================================================
    struct MrFlangerView::LfoDisplay final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit LfoDisplay (MrFlangerView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::CrosshairCursor);
            setTitle ("Stereo LFO Display");
            setTooltip ("Sweep or X/Y modulation display. Drag horizontally or use Left/Right arrows to inspect L/R delay values locally without altering the LFO; press Escape or double-click to return to live.");
        }

        void invalidateCache() noexcept { cacheValid = false; }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            if (b.getWidth() < 20.0f || b.getHeight() < 20.0f)
                return;

            const float sx = b.getWidth() / 488.0f;
            const float sy = b.getHeight() / 362.0f;
            const float sc = std::min (sx, sy);
            const bool smallZoom = owner.currentScale() < 0.70f;
            const bool showMeters = owner.insertTel.hasPeaks;

            // Map SVG logical coords (relative to inner box origin 236, 86) into local component bounds
            auto lx = [sx] (float x) noexcept { return (x - 236.0f) * sx; };
            auto ly = [sy] (float y) noexcept { return (y - 86.0f) * sy; };
            auto lrect = [&] (float x, float y, float w, float h) noexcept
            {
                return juce::Rectangle<float> (lx (x), ly (y), w * sx, h * sy);
            };

            const auto plotBg = plotSurface();
            const auto hair = cardHairline();
            const auto stroke = strokeLine();
            const auto acc = owner.accentColour();
            const auto cyn = owner.secondaryColour();
            const auto rad = std::clamp (8.0f * sc, 4.0f, 12.0f);

            // Inner dark plot chassis
            g.setColour (plotBg);
            g.fillRoundedRectangle (b.reduced (0.5f), rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : hair);
            g.drawRoundedRectangle (b.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            // Conditional Stereo IN / OUT Peak Meter Wells (ONLY when authoritative insert peaks are available)
            if (showMeters)
            {
                paintMeterWell (g, 264.0f, "IN", owner.insertTel.inPeakL, owner.insertTel.inPeakR, sx, sy, sc, smallZoom);
                paintMeterWell (g, 696.0f, "OUT", owner.insertTel.outPeakL, owner.insertTel.outPeakR, sx, sy, sc, smallZoom);

                g.setColour (hair);
                g.drawLine (lx (291.0f), ly (98.0f), lx (291.0f), ly (435.0f), std::max (0.8f, 1.0f * sc));
                g.drawLine (lx (669.0f), ly (98.0f), lx (669.0f), ly (435.0f), std::max (0.8f, 1.0f * sc));
            }

            // Header: "Stereo LFO" title + effective frequency Hz readout
            const float hdrLeft = showMeters ? 304.0f : 254.0f;
            const float rateRight = showMeters ? 496.0f : 548.0f;
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((smallZoom ? 16.5f : 15.0f) * sc, 9.5f, 24.0f), Weight::semibold));
            g.drawText ("Stereo LFO", lrect (hdrLeft, 95.0f, 126.0f, 28.0f).toNearestInt(), juce::Justification::centredLeft, false);

            const double effHz = MrFlangerView::computeEffectiveRateHz (owner.syncOn, owner.paramRate, owner.paramSyncChoice, owner.hostBpm());
            const double cycSec = 1.0 / std::max (0.001, effHz);
            if (! smallZoom)
            {
                g.setColour (acc);
                g.setFont (monoFont (std::clamp (12.5f * sc, 8.5f, 20.0f)));
                g.drawText (MrFlangerView::formatRateHzCompact (effHz),
                            lrect (rateRight - 108.0f, 95.0f, 108.0f, 28.0f).toNearestInt(),
                            juce::Justification::centredRight, false);
            }

            // Active plot geometry
            const float pLeft  = showMeters ? 333.0f : 294.0f;
            const float pRight = showMeters ? 657.0f : 706.0f;
            const float pTop   = 148.0f;
            const float pBot   = 336.0f;
            const float pMidY  = 242.0f;
            const float ampPx  = 83.0f;
            const float xyCx   = showMeters ? 495.0f : 480.0f;
            const float xyCy   = 242.0f;
            const float xyR    = 89.0f;

            const double baseDelay = static_cast<double> (owner.paramDelayMs);
            const double depth = static_cast<double> (owner.paramDepth);
            const double phaseDeg = static_cast<double> (owner.paramPhaseDeg);
            const double maxSpan = MrFlangerView::computeMaxSpanMs (baseDelay);
            const float ph = owner.displayedPhase01();

            rebuildPathsIfNeeded (b.getWidth(), b.getHeight(), showMeters, pLeft, pRight, pMidY, ampPx, xyCx, xyCy, xyR, sx, sy, sc);

            const float axisFs = std::clamp ((smallZoom ? 12.2f : 11.2f) * sc, 7.5f, 19.0f);
            const auto axisFont = monoFont (axisFs);
            const auto subtleGrid = plotBg.interpolatedWith (colour::text, 0.09f);

            if (! owner.xyMode)
            {
                // Vertical time grid (8 subdivisions) + cycle time ticks
                for (int j = 0; j <= 8; ++j)
                {
                    const float u = static_cast<float> (j) / 8.0f;
                    const float gx = lx (pLeft + (pRight - pLeft) * u);
                    g.setColour ((j % 2 != 0) ? subtleGrid : hair);
                    g.drawLine (gx, ly (pTop), gx, ly (pBot), std::max (0.7f, 0.95f * sc));

                    if (j % 2 == 0)
                    {
                        const juce::String label = formatTrimmed (cycSec * static_cast<double> (u), 3) + (j == 8 ? "s" : "");
                        g.setColour (colour::textDim);
                        g.setFont (axisFont);
                        const auto just = (j == 0) ? juce::Justification::centredLeft
                                        : (j == 8) ? juce::Justification::centredRight
                                                   : juce::Justification::centred;
                        const float boxW = 58.0f * sx;
                        const float boxX = (j == 0) ? gx : (j == 8 ? (gx - boxW) : (gx - boxW * 0.5f));
                        g.drawText (label, juce::Rectangle<float> (boxX, ly (346.0f), boxW, 20.0f * sy).toNearestInt(), just, false);
                    }
                }

                // Horizontal delay grid (8 subdivisions) + max / base / min labels
                for (int j = 0; j <= 8; ++j)
                {
                    const float gy = ly (pMidY + ampPx * static_cast<float> (j - 4) / 4.0f);
                    g.setColour (j == 4 ? stroke : ((j % 2 != 0) ? subtleGrid : hair));
                    g.drawLine (lx (pLeft), gy, lx (pRight), gy, std::max (0.7f, 1.0f * sc));

                    if (j % 4 == 0)
                    {
                        const double msVal = baseDelay + (1.0 - static_cast<double> (j) / 4.0) * maxSpan;
                        g.setColour (colour::textDim);
                        g.setFont (axisFont);
                        g.drawText (formatTrimmed (msVal, 2),
                                    juce::Rectangle<float> (lx (pLeft - 46.0f), gy - 9.0f * sy, 39.0f * sx, 18.0f * sy).toNearestInt(),
                                    juce::Justification::centredRight, false);
                    }
                }
                g.setColour (colour::textDim);
                g.setFont (axisFont);
                g.drawText ("ms",
                            juce::Rectangle<float> (lx (pLeft - 42.0f), ly (346.0f), 35.0f * sx, 20.0f * sy).toNearestInt(),
                            juce::Justification::centredRight, false);

                // Translucent curve washes (L then R)
                {
                    juce::ColourGradient washL (acc.withAlpha (0.18f), 0.0f, ly (pMidY - ampPx),
                                                acc.withAlpha (0.015f), 0.0f, ly (pMidY + ampPx), false);
                    g.setGradientFill (washL);
                    g.fillPath (cachedWashL);

                    juce::ColourGradient washR (cyn.withAlpha (0.18f), 0.0f, ly (pMidY - ampPx),
                                                cyn.withAlpha (0.015f), 0.0f, ly (pMidY + ampPx), false);
                    g.setGradientFill (washR);
                    g.fillPath (cachedWashR);
                }

                // Soft outer glows + crisp traces (L solid accent, R dashed cyan)
                if (! owner.bypassed)
                {
                    g.setColour (acc.withAlpha (0.12f));
                    g.strokePath (cachedPathL, juce::PathStrokeType (std::max (3.0f, 7.0f * sc), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    g.setColour (cyn.withAlpha (0.12f));
                    g.strokePath (cachedPathR, juce::PathStrokeType (std::max (3.0f, 7.0f * sc), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }

                g.setColour (acc);
                g.strokePath (cachedPathL, juce::PathStrokeType (std::max (1.5f, 2.7f * sc), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setColour (cyn);
                g.fillPath (cachedDashedR);

                // Playhead / local inspection marker
                const float phX = lx (pLeft + (pRight - pLeft) * ph);
                const float phYL = ly (pMidY - ampPx * static_cast<float> (depth * std::sin (2.0 * std::numbers::pi * static_cast<double> (ph))));
                const float phYR = ly (pMidY - ampPx * static_cast<float> (depth * std::sin (2.0 * std::numbers::pi * (static_cast<double> (ph) + phaseDeg / 360.0))));

                g.setColour (colour::text.withAlpha (0.50f));
                g.drawLine (phX, ly (pTop - 2.0f), phX, ly (pBot + 2.0f), std::max (0.8f, 1.1f * sc));

                const float rL = std::max (3.2f, 6.2f * sc);
                const float rR = std::max (2.4f, 4.4f * sc);
                g.setColour (acc);
                g.fillEllipse (phX - rL, phYL - rL, rL * 2.0f, rL * 2.0f);
                g.setColour (plotBg);
                g.drawEllipse (phX - rL, phYL - rL, rL * 2.0f, rL * 2.0f, std::max (1.0f, 1.7f * sc));

                g.setColour (cyn);
                g.fillEllipse (phX - rR, phYR - rR, rR * 2.0f, rR * 2.0f);
                g.setColour (plotBg);
                g.drawEllipse (phX - rR, phYR - rR, rR * 2.0f, rR * 2.0f, std::max (0.9f, 1.5f * sc));
            }
            else
            {
                // X/Y Modulation Geometry View (equal L & R units, center = base delay)
                const float cxPx = lx (xyCx);
                const float cyPx = ly (xyCy);
                const float rPx = xyR * sc; // true square aspect regardless of subtle height compression

                for (int j = -2; j <= 2; ++j)
                {
                    const float off = rPx * 0.5f * static_cast<float> (j);
                    g.setColour (j == 0 ? stroke : hair);
                    g.drawLine (cxPx + off, cyPx - rPx, cxPx + off, cyPx + rPx, std::max (0.7f, 1.0f * sc));
                    g.drawLine (cxPx - rPx, cyPx + off, cxPx + rPx, cyPx + off, std::max (0.7f, 1.0f * sc));
                }
                g.setColour (stroke);
                g.drawEllipse (cxPx - rPx, cyPx - rPx, rPx * 2.0f, rPx * 2.0f, std::max (0.8f, 1.0f * sc));
                g.setColour (hair);
                g.drawEllipse (cxPx - rPx * 0.5f, cyPx - rPx * 0.5f, rPx, rPx, std::max (0.7f, 0.9f * sc));

                // X/Y Axis labels
                g.setColour (cyn);
                g.setFont (font (std::clamp (13.8f * sc, 9.0f, 22.0f), Weight::semibold));
                g.drawText ("R", juce::Rectangle<float> (cxPx - rPx - 46.0f * sx, cyPx - rPx * 0.68f, 32.0f * sx, 18.0f * sy).toNearestInt(),
                            juce::Justification::centredRight, false);
                g.setColour (colour::textDim);
                g.setFont (axisFont);
                g.drawText ("ms", juce::Rectangle<float> (cxPx - rPx - 46.0f * sx, cyPx - rPx * 0.48f, 32.0f * sx, 16.0f * sy).toNearestInt(),
                            juce::Justification::centredRight, false);
                g.drawText (formatTrimmed (baseDelay, 2),
                            juce::Rectangle<float> (cxPx - rPx - 52.0f * sx, cyPx - 9.0f * sy, 38.0f * sx, 18.0f * sy).toNearestInt(),
                            juce::Justification::centredRight, false);

                const float botLabelY = cyPx + rPx + 8.0f * sy;
                g.drawText (formatTrimmed (baseDelay - maxSpan, 2),
                            juce::Rectangle<float> (cxPx - rPx - 20.0f * sx, botLabelY, 44.0f * sx, 18.0f * sy).toNearestInt(),
                            juce::Justification::centred, false);
                g.drawText (formatTrimmed (baseDelay + maxSpan, 2),
                            juce::Rectangle<float> (cxPx + rPx - 24.0f * sx, botLabelY, 48.0f * sx, 18.0f * sy).toNearestInt(),
                            juce::Justification::centred, false);
                g.setColour (acc);
                g.setFont (font (std::clamp (12.8f * sc, 8.5f, 20.0f), Weight::semibold));
                g.drawText ("L (ms)", juce::Rectangle<float> (cxPx - 40.0f * sx, botLabelY, 80.0f * sx, 18.0f * sy).toNearestInt(),
                            juce::Justification::centred, false);

                // X/Y Locus curve (or crisp center dot when Depth == 0%)
                if (depth < 1.0e-4)
                {
                    const float pR = std::max (2.5f, 4.0f * sc);
                    g.setColour (acc);
                    g.fillEllipse (cxPx - pR, cyPx - pR, pR * 2.0f, pR * 2.0f);
                }
                else
                {
                    juce::ColourGradient xyWash (cyn.withAlpha (0.16f), cxPx, cyPx - rPx,
                                                 cyn.withAlpha (0.015f), cxPx, cyPx + rPx, false);
                    g.setGradientFill (xyWash);
                    g.fillPath (cachedXyPath);

                    juce::ColourGradient xyGrad (acc, cxPx - rPx, cyPx, cyn, cxPx + rPx, cyPx, false);
                    g.setGradientFill (xyGrad);
                    g.strokePath (cachedXyPath, juce::PathStrokeType (std::max (1.6f, 2.6f * sc), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }

                // Live / local-inspection marker on X/Y locus
                const auto pt = MrFlangerView::computeXyNormalized (depth, phaseDeg, static_cast<double> (ph));
                const float mx = cxPx + rPx * static_cast<float> (pt.x);
                const float my = cyPx - rPx * static_cast<float> (pt.y);
                const float haloR = std::max (5.0f, 10.5f * sc);
                const float dotR = std::max (2.8f, 5.5f * sc);
                g.setColour (colour::text.withAlpha (0.16f));
                g.fillEllipse (mx - haloR, my - haloR, haloR * 2.0f, haloR * 2.0f);
                g.setColour (colour::text);
                g.fillEllipse (mx - dotR, my - dotR, dotR * 2.0f, dotR * 2.0f);
                g.setColour (plotBg);
                g.drawEllipse (mx - dotR, my - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.9f, 1.5f * sc));
            }

            // Bottom live delay & phase readout strip
            const float stripLeft = showMeters ? 304.0f : 254.0f;
            const float stripRight = showMeters ? 656.0f : 706.0f;
            g.setColour (hair);
            g.drawLine (lx (stripLeft), ly (377.0f), lx (stripRight), ly (377.0f), std::max (0.8f, 1.0f * sc));

            const bool useDirectTel = (owner.testTelemetryActive || owner.hasLiveTelemetry)
                                      && ! owner.inspectPhase.has_value()
                                      && ! owner.reducedMotion;
            const double dispDelayL = useDirectTel
                ? static_cast<double> (owner.tel.delayMsL)
                : MrFlangerView::computeChannelDelayMs (baseDelay, depth, phaseDeg, 0, static_cast<double> (ph));
            const double dispDelayR = useDirectTel
                ? static_cast<double> (owner.tel.delayMsR)
                : MrFlangerView::computeChannelDelayMs (baseDelay, depth, phaseDeg, 1, static_cast<double> (ph));

            const float leftColX  = showMeters ? 371.0f : 340.0f;
            const float midColX   = 480.0f;
            const float rightColX = showMeters ? 589.0f : 620.0f;

            const float capFs = std::clamp ((smallZoom ? 13.0f : 11.6f) * sc, 7.5f, 19.0f);
            const float valFs = std::clamp ((smallZoom ? 19.0f : 20.5f) * sc, 11.0f, 34.0f);

            // LEFT swatch + label + delay ms
            g.setColour (acc);
            g.drawLine (lx (leftColX - 46.0f), ly (394.0f), lx (leftColX - 24.0f), ly (394.0f), std::max (1.5f, 2.5f * sc));
            g.setColour (colour::textDim);
            g.setFont (font (capFs, Weight::semibold));
            g.drawText ("LEFT", lrect (leftColX - 18.0f, 385.0f, 64.0f, 18.0f).toNearestInt(), juce::Justification::centredLeft, false);
            g.setColour (acc);
            g.setFont (monoFont (valFs));
            g.drawFittedText (juce::String (dispDelayL, 2) + " ms",
                              lrect (leftColX - 66.0f, 405.0f, 132.0f, 32.0f).toNearestInt(),
                              juce::Justification::centred, 1, 0.72f);

            // PHASE label + deg
            g.setColour (colour::textDim);
            g.setFont (font (capFs, Weight::semibold));
            g.drawText ("PHASE", lrect (midColX - 38.0f, 385.0f, 76.0f, 18.0f).toNearestInt(), juce::Justification::centred, false);
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((smallZoom ? 16.5f : 16.0f) * sc, 10.0f, 26.0f), Weight::semibold));
            g.drawText (MrFlangerView::formatParamValue (mf::phaseIndex, phaseDeg),
                        lrect (midColX - 42.0f, 407.0f, 84.0f, 28.0f).toNearestInt(),
                        juce::Justification::centred, false);

            // RIGHT dashed swatch + label + delay ms
            {
                juce::Path dashSwatch, stroked;
                dashSwatch.startNewSubPath (lx (rightColX - 48.0f), ly (394.0f));
                dashSwatch.lineTo (lx (rightColX - 24.0f), ly (394.0f));
                const float dl[2] { std::max (2.0f, 5.0f * sc), std::max (1.5f, 3.5f * sc) };
                juce::PathStrokeType (std::max (1.5f, 2.5f * sc)).createDashedStroke (stroked, dashSwatch, dl, 2);
                g.setColour (cyn);
                g.fillPath (stroked);
            }
            g.setColour (colour::textDim);
            g.setFont (font (capFs, Weight::semibold));
            g.drawText ("RIGHT", lrect (rightColX - 18.0f, 385.0f, 66.0f, 18.0f).toNearestInt(), juce::Justification::centredLeft, false);
            g.setColour (cyn);
            g.setFont (monoFont (valFs));
            g.drawFittedText (juce::String (dispDelayR, 2) + " ms",
                              lrect (rightColX - 66.0f, 405.0f, 132.0f, 32.0f).toNearestInt(),
                              juce::Justification::centred, 1, 0.72f);
        }

        void paintMeterWell (juce::Graphics& g, float centerX, const char* title,
                             float peakL, float peakR,
                             float sx, float sy, float sc, bool smallZoom) const
        {
            auto lx = [sx] (float x) noexcept { return (x - 236.0f) * sx; };
            auto ly = [sy] (float y) noexcept { return (y - 86.0f) * sy; };
            auto lrect = [&] (float x, float y, float w, float h) noexcept
            {
                return juce::Rectangle<float> (lx (x), ly (y), w * sx, h * sy);
            };

            const auto plotBg = plotSurface();
            const auto hair = cardHairline();
            const float peaks[2] { peakL, peakR };

            g.setColour (colour::text);
            g.setFont (font (std::clamp ((smallZoom ? 14.0f : 12.8f) * sc, 8.5f, 21.0f), Weight::semibold));
            g.drawText (title, lrect (centerX - 24.0f, 99.0f, 48.0f, 20.0f).toNearestInt(), juce::Justification::centred, false);

            // Gradient from top (danger) -> warning -> accent -> cyan at bottom
            const float barTop = ly (137.0f);
            const float barBot = ly (353.0f);
            const float barTotalH = barBot - barTop;
            juce::ColourGradient grad (colour::danger, 0.0f, barTop, owner.secondaryColour(), 0.0f, barBot, false);
            grad.addColour (0.12, owner.negativeColour());
            grad.addColour (0.29, colour::accent);

            for (int i = 0; i < 2; ++i)
            {
                const float bx = lx (centerX - 14.0f + 16.0f * static_cast<float> (i));
                const float bw = 12.0f * sx;
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (bx, barTop, bw, barTotalH, std::max (1.0f, 2.0f * sc));
                g.setColour (hair);
                g.drawRoundedRectangle (bx, barTop, bw, barTotalH, std::max (1.0f, 2.0f * sc), std::max (0.6f, 0.9f * sc));

                const double pkDb = linearToDb (peaks[i]);
                const float norm = static_cast<float> (std::clamp ((pkDb + 48.0) / 54.0, 0.0, 1.0));
                const float fillH = barTotalH * norm;
                if (fillH > 0.5f)
                {
                    g.setGradientFill (grad);
                    g.fillRoundedRectangle (bx, barBot - fillH, bw, fillH, std::max (0.5f, 1.0f * sc));
                }

                // 36 segmented LED dividers
                g.setColour (plotBg);
                for (int seg = 1; seg < 36; ++seg)
                {
                    const float segY = barTop + barTotalH * (static_cast<float> (seg) / 36.0f);
                    g.drawLine (bx, segY, bx + bw, segY, std::max (0.7f, 1.2f * sc));
                }

                // Peak cap bar
                if (fillH > 0.5f)
                {
                    const bool over = peaks[i] > 1.0f;
                    g.setColour (over ? colour::danger : colour::text);
                    g.drawLine (bx - 1.0f * sx, barBot - fillH, bx + bw + 1.0f * sx, barBot - fillH, std::max (1.0f, 1.6f * sc));
                }

                // L / R channel label
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp ((smallZoom ? 12.2f : 11.4f) * sc, 7.5f, 18.0f), Weight::semibold));
                g.drawText (i == 0 ? "L" : "R",
                            juce::Rectangle<float> (bx - 2.0f, ly (358.0f), bw + 4.0f, 18.0f * sy).toNearestInt(),
                            juce::Justification::centred, false);
            }

            // Red 0 dBFS ticks at y = 161
            const float zeroY = ly (161.0f);
            g.setColour (colour::danger);
            g.drawLine (lx (centerX - 20.0f), zeroY, lx (centerX - 16.0f), zeroY, std::max (1.2f, 2.0f * sc));
            g.drawLine (lx (centerX + 16.0f), zeroY, lx (centerX + 20.0f), zeroY, std::max (1.2f, 2.0f * sc));

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (10.2f * sc, 7.0f, 16.0f), Weight::medium));
            g.drawText ("0", lrect (centerX + 14.0f, 143.0f, 14.0f, 14.0f).toNearestInt(), juce::Justification::centred, false);
            g.drawText ("peak", lrect (centerX - 24.0f, 380.0f, 48.0f, 16.0f).toNearestInt(), juce::Justification::centred, false);

            const float maxPeak = std::max (peakL, peakR);
            const double maxDb = linearToDb (maxPeak);
            g.setColour (maxPeak > 1.0f ? colour::danger : colour::text);
            g.setFont (monoFont (std::clamp (12.6f * sc, 8.0f, 20.0f)));
            g.drawFittedText (formatPeakDb (maxDb), lrect (centerX - 26.0f, 396.0f, 52.0f, 18.0f).toNearestInt(),
                              juce::Justification::centred, 1, 0.72f);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (10.8f * sc, 7.0f, 17.0f), Weight::medium));
            g.drawText ("dBFS", lrect (centerX - 24.0f, 415.0f, 48.0f, 16.0f).toNearestInt(), juce::Justification::centred, false);
        }

        void rebuildPathsIfNeeded (float w, float h, bool showMeters,
                                   float pLeft, float pRight, float pMidY, float ampPx,
                                   float xyCx, float xyCy, float xyR,
                                   float sx, float sy, float sc)
        {
            if (cacheValid
                && std::abs (cachedW - w) < 0.25f
                && std::abs (cachedH - h) < 0.25f
                && cachedShowMeters == showMeters
                && cachedXyMode == owner.xyMode
                && std::abs (cachedDepth - owner.paramDepth) < 1.0e-5f
                && std::abs (cachedPhaseDeg - owner.paramPhaseDeg) < 1.0e-4f)
            {
                return;
            }

            cacheValid = true;
            cachedW = w;
            cachedH = h;
            cachedShowMeters = showMeters;
            cachedXyMode = owner.xyMode;
            cachedDepth = owner.paramDepth;
            cachedPhaseDeg = owner.paramPhaseDeg;

            auto lx = [sx] (float x) noexcept { return (x - 236.0f) * sx; };
            auto ly = [sy] (float y) noexcept { return (y - 86.0f) * sy; };

            const double depth = static_cast<double> (owner.paramDepth);
            const double phaseOff = static_cast<double> (owner.paramPhaseDeg) / 360.0;

            cachedPathL.clear();
            cachedPathR.clear();
            cachedWashL.clear();
            cachedWashR.clear();
            cachedDashedR.clear();
            cachedXyPath.clear();

            if (! owner.xyMode)
            {
                constexpr int steps = 192;
                for (int i = 0; i <= steps; ++i)
                {
                    const double u = static_cast<double> (i) / static_cast<double> (steps);
                    const float x = lx (pLeft + (pRight - pLeft) * static_cast<float> (u));
                    const float yL = ly (pMidY - ampPx * static_cast<float> (depth * std::sin (2.0 * std::numbers::pi * u)));
                    const float yR = ly (pMidY - ampPx * static_cast<float> (depth * std::sin (2.0 * std::numbers::pi * (u + phaseOff))));
                    if (i == 0)
                    {
                        cachedPathL.startNewSubPath (x, yL);
                        cachedPathR.startNewSubPath (x, yR);
                    }
                    else
                    {
                        cachedPathL.lineTo (x, yL);
                        cachedPathR.lineTo (x, yR);
                    }
                }
                cachedWashL = cachedPathL;
                cachedWashL.lineTo (lx (pRight), ly (pMidY));
                cachedWashL.lineTo (lx (pLeft), ly (pMidY));
                cachedWashL.closeSubPath();

                cachedWashR = cachedPathR;
                cachedWashR.lineTo (lx (pRight), ly (pMidY));
                cachedWashR.lineTo (lx (pLeft), ly (pMidY));
                cachedWashR.closeSubPath();

                const float dashes[2] { std::max (3.0f, 8.0f * sc), std::max (2.0f, 4.0f * sc) };
                juce::PathStrokeType (std::max (1.3f, 2.35f * sc), juce::PathStrokeType::curved, juce::PathStrokeType::rounded)
                    .createDashedStroke (cachedDashedR, cachedPathR, dashes, 2);
            }
            else
            {
                const float cxPx = lx (xyCx);
                const float cyPx = ly (xyCy);
                const float rPx = xyR * sc;
                constexpr int steps = 200;
                for (int i = 0; i <= steps; ++i)
                {
                    const double u = static_cast<double> (i) / static_cast<double> (steps);
                    const auto pt = MrFlangerView::computeXyNormalized (depth, static_cast<double> (owner.paramPhaseDeg), u);
                    const float x = cxPx + rPx * static_cast<float> (pt.x);
                    const float y = cyPx - rPx * static_cast<float> (pt.y);
                    if (i == 0)
                        cachedXyPath.startNewSubPath (x, y);
                    else
                        cachedXyPath.lineTo (x, y);
                }
            }
        }

        void updateScrubFromX (float localX)
        {
            const float sx = static_cast<float> (std::max (1, getWidth())) / 488.0f;
            const bool showMeters = owner.insertTel.hasPeaks;
            const float pLeft  = ((showMeters ? 333.0f : 294.0f) - 236.0f) * sx;
            const float pRight = ((showMeters ? 657.0f : 706.0f) - 236.0f) * sx;
            const float u = std::clamp ((localX - pLeft) / std::max (1.0f, pRight - pLeft), 0.0f, 1.0f);
            owner.inspectPhase = u;
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.mouseDown (e.getEventRelativeTo (&owner));
                return;
            }
            grabKeyboardFocus();
            updateScrubFromX (e.position.x);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! e.mods.isPopupMenu())
                updateScrubFromX (e.position.x);
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            owner.inspectPhase.reset();
            repaint();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.inspectPhase.reset();
                repaint();
                return true;
            }
            const float step = k.getModifiers().isShiftDown() ? (1.0f / 360.0f) : (15.0f / 360.0f);
            const float cur = owner.displayedPhase01();
            if (k == juce::KeyPress::homeKey)
            {
                owner.inspectPhase = 0.0f;
                repaint();
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                owner.inspectPhase = 1.0f;
                repaint();
                return true;
            }
            if (k == juce::KeyPress::leftKey)
            {
                owner.inspectPhase = std::clamp (cur - step, 0.0f, 1.0f);
                repaint();
                return true;
            }
            if (k == juce::KeyPress::rightKey)
            {
                owner.inspectPhase = std::clamp (cur + step, 0.0f, 1.0f);
                repaint();
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrFlangerView& owner;
        bool cacheValid = false;
        float cachedW = 0.0f;
        float cachedH = 0.0f;
        bool cachedShowMeters = false;
        bool cachedXyMode = false;
        float cachedDepth = -1.0f;
        float cachedPhaseDeg = -1.0f;
        juce::Path cachedPathL;
        juce::Path cachedPathR;
        juce::Path cachedWashL;
        juce::Path cachedWashR;
        juce::Path cachedDashedR;
        juce::Path cachedXyPath;
    };

    // =========================================================================================
    // Accessible Footer Help Button (opens non-modal mr-flanger guide dialog)
    // =========================================================================================
    struct MrFlangerView::HelpButton final : public juce::Button
    {
        explicit HelpButton (MrFlangerView& o) : juce::Button ("Help"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Mr Flanger Help");
            setTooltip ("Open the Mr Flanger guide (Sweep, X/Y, stereo phase, feedback sign, and tempo sync)");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float sc = owner.currentScale();
            const float rad = std::clamp (6.0f * sc, 3.0f, 8.0f);
            const bool compact = sc < 0.70f;

            if (highlighted || down || hasKeyboardFocus (false))
            {
                g.setColour (down ? colour::controlDown : colour::controlHover);
                g.fillRoundedRectangle (r, rad);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r, rad, 1.6f);
            }
            else if (highlighted)
            {
                g.setColour (colour::line);
                g.drawRoundedRectangle (r, rad, 1.0f);
            }

            if (compact)
            {
                const float iconSz = std::clamp (r.getHeight() * 0.62f, 10.0f, 18.0f);
                drawVectorIcon24 (g, infoCircleIconPath(), r.withSizeKeepingCentre (iconSz, iconSz), colour::text, 1.8f);
                return;
            }

            auto inner = r.reduced (std::max (4.0f, 6.0f * sc), 1.0f);
            const float iconSz = std::clamp (15.5f * sc, 10.0f, 22.0f);
            drawVectorIcon24 (g, infoCircleIconPath(),
                              inner.removeFromLeft (iconSz).withSizeKeepingCentre (iconSz, iconSz),
                              colour::textDim, 1.75f);
            inner.removeFromLeft (std::max (3.0f, 4.0f * sc));
            g.setColour (colour::text);
            g.setFont (font (std::clamp (12.8f * sc, 9.0f, 18.0f), Weight::semibold));
            g.drawFittedText ("Help", inner.toNearestInt(), juce::Justification::centredLeft, 1, 0.78f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrFlangerView& owner;
    };

    // =========================================================================================
    // Static Pure Math, Formatting & Scale Persistence Helpers
    // =========================================================================================
    float MrFlangerView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrFlangerDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrFlangerView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrFlangerDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrFlangerView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrFlangerDefaultScale);
        props.saveIfNeeded();
    }

    double MrFlangerView::clampHostBpm (double bpm) noexcept
    {
        const double valid = (std::isfinite (bpm) && bpm > 0.0) ? bpm : 120.0;
        return std::clamp (valid, 20.0, 300.0);
    }

    double MrFlangerView::computeEffectiveRateHz (bool sync, float freeRateHz, int syncChoiceIndex, double hostBpmVal) noexcept
    {
        if (! sync)
            return std::clamp (static_cast<double> (freeRateHz), 0.02, 8.0);
        const double safeBpm = clampHostBpm (hostBpmVal);
        const double beats = mf::syncChoiceBeats (std::clamp (syncChoiceIndex, 0, 9));
        const double periodSec = (60.0 / safeBpm) * beats;
        return std::clamp (1.0 / std::max (0.01, periodSec), 0.01, 20.0);
    }

    double MrFlangerView::computeCycleSeconds (bool sync, float freeRateHz, int syncChoiceIndex, double hostBpmVal) noexcept
    {
        return 1.0 / std::max (0.001, computeEffectiveRateHz (sync, freeRateHz, syncChoiceIndex, hostBpmVal));
    }

    double MrFlangerView::computeMaxSpanMs (double baseDelayMs) noexcept
    {
        return std::max (0.0, std::min (baseDelayMs - kMinDelayMs, kMaxExcursionCapMs));
    }

    double MrFlangerView::computeChannelDelayMs (double baseDelayMs, double depth, double phaseDeg, int channelIndex, double cyclePhase01) noexcept
    {
        const double excursion = std::clamp (depth, 0.0, 1.0) * computeMaxSpanMs (baseDelayMs);
        const double p = cyclePhase01 + (channelIndex == 1 ? (phaseDeg / 360.0) : 0.0);
        return std::clamp (baseDelayMs + excursion * std::sin (2.0 * std::numbers::pi * p), kMinDelayMs, kMaxDelayMs);
    }

    juce::Point<double> MrFlangerView::computeXyNormalized (double depth, double phaseDeg, double cyclePhase01) noexcept
    {
        const double d = std::clamp (depth, 0.0, 1.0);
        const double x = d * std::sin (2.0 * std::numbers::pi * cyclePhase01);
        const double y = d * std::sin (2.0 * std::numbers::pi * (cyclePhase01 + phaseDeg / 360.0));
        return { x, y };
    }

    juce::String MrFlangerView::formatParamValue (int paramIndex, double value)
    {
        switch (paramIndex)
        {
            case mf::rateIndex:
                return juce::String (std::clamp (value, 0.02, 8.0), 2) + " Hz";
            case mf::syncIndex:
                return value >= 0.5 ? "Sync" : "Free";
            case mf::syncRateIndex:
                return kSyncDivisionNames[std::clamp (juce::roundToInt (value), 0, 9)];
            case mf::depthIndex:
                return formatTrimmed (std::clamp (value, 0.0, 1.0) * 100.0, 1) + "%";
            case mf::delayIndex:
            {
                const double cl = std::clamp (value, 0.3, 12.0);
                const bool oneDec = std::abs (cl * 10.0 - std::round (cl * 10.0)) < 0.005;
                return juce::String (cl, oneDec ? 1 : 2) + " ms";
            }
            case mf::feedbackIndex:
            {
                const double pct = std::round (std::clamp (value, -0.95, 0.95) * 100.0);
                if (std::abs (pct) < 0.5)
                    return "0%";
                return (pct > 0.0 ? "+" : utf8Minus()) + juce::String (static_cast<int> (std::abs (pct))) + "%";
            }
            case mf::phaseIndex:
                return formatTrimmed (std::clamp (value, 0.0, 180.0), 1) + utf8Degree();
            case mf::mixIndex:
                return formatTrimmed (std::clamp (value, 0.0, 1.0) * 100.0, 1) + "%";
            default:
                return juce::String (value, 2);
        }
    }

    juce::String MrFlangerView::formatCycleDuration (double seconds)
    {
        if (seconds < 0.1)
            return formatTrimmed (seconds * 1000.0, 1) + " ms";
        return formatTrimmed (seconds, 3) + " s";
    }

    juce::String MrFlangerView::formatRateHzCompact (double hz)
    {
        return formatTrimmed (hz, 3) + " Hz";
    }

    // =========================================================================================
    // Constructor & Destructor
    // =========================================================================================
    MrFlangerView::MrFlangerView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        knobLnf = std::make_unique<KnobLookAndFeel> (*this);
        knobKeyListener = std::make_unique<KnobEnterKeyListener> ([this] (juce::Component* comp)
        {
            if (comp == nullptr)
                return;
            const int pIdx = static_cast<int> (comp->getProperties().getWithDefault ("mfParamIndex", -1));
            if (pIdx < 0)
                return;
            juce::Rectangle<int> anchor = comp->getBounds();
            if (pIdx == mf::rateIndex || pIdx == mf::syncRateIndex)
                anchor = rateLabelBtn->getBounds();
            else if (pIdx == mf::feedbackIndex)
                anchor = feedbackLabelBtn->getBounds();
            else if (pIdx == mf::depthIndex)
                anchor = depthReadout->getBounds();
            else if (pIdx == mf::delayIndex)
                anchor = delayReadout->getBounds();
            else if (pIdx == mf::phaseIndex)
                anchor = phaseReadout->getBounds();
            else if (pIdx == mf::mixIndex)
                anchor = mixReadout->getBounds();
            openInlineEditorForParam (pIdx, anchor);
        });

        // Add ALL body controls BEFORE PluginChrome::attachToHost() so ControlsDrawer stays on top
        modeSegmented = std::make_unique<ModeSegmented> (*this);
        addAndMakeVisible (*modeSegmented);

        signSegmented = std::make_unique<SignSegmented> (*this);
        addAndMakeVisible (*signSegmented);

        lfoDisplay = std::make_unique<LfoDisplay> (*this);
        addAndMakeVisible (*lfoDisplay);

        viewSegmented = std::make_unique<ViewSegmented> (*this);
        addAndMakeVisible (*viewSegmented);

        rateKnob.setSkewFactorFromMidPoint (std::sqrt (0.02 * 8.0));
        delayKnob.setSkewFactorFromMidPoint (std::sqrt (0.3 * 12.0));
        syncRateKnob.setRange (0.0, 9.0, 1.0);

        rateKnob.setTitle ("Rate");
        syncRateKnob.setTitle ("Division");
        depthKnob.setTitle ("Depth");
        delayKnob.setTitle ("Delay");
        feedbackKnob.setTitle ("Feedback");
        phaseKnob.setTitle ("Stereo Phase");
        mixKnob.setTitle ("Mix");

        rateKnob.setTooltip ("Free LFO sweep rate (0.02 to 8.00 Hz). Drag vertically, Shift for fine control, double-click to reset.");
        syncRateKnob.setTooltip ("Tempo-synced LFO division (1/16 to 8 bars; T = triplet, dot = dotted).");
        depthKnob.setTooltip ("LFO modulation depth (0% flat static comb to 100% full sweep).");
        delayKnob.setTooltip ("Base comb delay time (0.3 to 12.0 ms).");
        feedbackKnob.setTooltip ("Bipolar feedback (-95% hollow negative comb to +95% classic positive jet).");
        phaseKnob.setTooltip ("Right-channel LFO phase offset (0 to 180 degrees).");
        mixKnob.setTooltip ("Dry/Wet mix (0% exact dry passthrough to 100% delayed-only wet).");

        rateKnob.getProperties().set ("mfBigDial", true);
        syncRateKnob.getProperties().set ("mfBigDial", true);
        feedbackKnob.getProperties().set ("mfBigDial", true);

        wireKnob (rateKnob,     mf::rateIndex,     "rate");
        wireKnob (syncRateKnob, mf::syncRateIndex, "syncRate");
        wireKnob (depthKnob,    mf::depthIndex,    "depth");
        wireKnob (delayKnob,    mf::delayIndex,    "delayMs");
        wireKnob (feedbackKnob, mf::feedbackIndex, "feedback");
        wireKnob (phaseKnob,    mf::phaseIndex,    "phaseDeg");
        wireKnob (mixKnob,      mf::mixIndex,      "mix");

        rateLabelBtn = std::make_unique<MainLabelButton> (*this, false);
        addAndMakeVisible (*rateLabelBtn);

        feedbackLabelBtn = std::make_unique<MainLabelButton> (*this, true);
        addAndMakeVisible (*feedbackLabelBtn);

        depthReadout = std::make_unique<ValueReadout> (*this, mf::depthIndex);
        delayReadout = std::make_unique<ValueReadout> (*this, mf::delayIndex);
        phaseReadout = std::make_unique<ValueReadout> (*this, mf::phaseIndex);
        mixReadout   = std::make_unique<ValueReadout> (*this, mf::mixIndex);
        addAndMakeVisible (*depthReadout);
        addAndMakeVisible (*delayReadout);
        addAndMakeVisible (*phaseReadout);
        addAndMakeVisible (*mixReadout);

        helpBtn = std::make_unique<HelpButton> (*this);
        helpBtn->onClick = [this] { showHelp(); };
        addAndMakeVisible (*helpBtn);

        // Explicit keyboard focus order across Left Bank -> Center LFO -> Right Bank -> Help
        modeSegmented->setExplicitFocusOrder (10);
        rateKnob.setExplicitFocusOrder (11);
        syncRateKnob.setExplicitFocusOrder (11);
        rateLabelBtn->setExplicitFocusOrder (12);
        depthKnob.setExplicitFocusOrder (13);
        depthReadout->setExplicitFocusOrder (14);
        delayKnob.setExplicitFocusOrder (15);
        delayReadout->setExplicitFocusOrder (16);
        viewSegmented->setExplicitFocusOrder (17);
        lfoDisplay->setExplicitFocusOrder (18);
        signSegmented->setExplicitFocusOrder (19);
        feedbackKnob.setExplicitFocusOrder (20);
        feedbackLabelBtn->setExplicitFocusOrder (21);
        phaseKnob.setExplicitFocusOrder (22);
        phaseReadout->setExplicitFocusOrder (23);
        mixKnob.setExplicitFocusOrder (24);
        mixReadout->setExplicitFocusOrder (25);
        helpBtn->setExplicitFocusOrder (26);

        // Attach shared PluginChrome LAST so its ControlsDrawer always renders above body controls
        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrFlanger, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float next) { MrFlangerView::saveDefaultScale (next); };
        chrome->onResetDefaultScale = [this]
        {
            MrFlangerView::resetDefaultScale();
            if (onScaleRequested)
                onScaleRequested (MrFlangerView::defaultScale);
        };
        chrome->attachToHost();

        setSize (baseWidth, baseHeight);
        studio.addListener (this);
        refresh();
        updateTimerState();
    }

    MrFlangerView::~MrFlangerView()
    {
        endActiveGesture();
        closeInlineEditor (false);
        stopTimer();
        studio.removeListener (this);
        for (auto* k : { &rateKnob, &syncRateKnob, &depthKnob, &delayKnob, &feedbackKnob, &phaseKnob, &mixKnob })
        {
            if (knobKeyListener != nullptr)
                k->removeKeyListener (knobKeyListener.get());
            k->setLookAndFeel (nullptr);
        }
    }

    // =========================================================================================
    // Semantic Look Colours (Zero Hardcoded Hex)
    // =========================================================================================
    juce::Colour MrFlangerView::mutedColour() const noexcept
    {
        return colour::panel.interpolatedWith (colour::textDim, 0.72f);
    }

    juce::Colour MrFlangerView::accentColour() const noexcept
    {
        return bypassed ? mutedColour() : colour::accent;
    }

    juce::Colour MrFlangerView::secondaryColour() const noexcept
    {
        if (bypassed)
            return mutedColour();
        if (currentLook().dark)
            return colour::band4.interpolatedWith (colour::success, 0.35f).interpolatedWith (colour::text, 0.14f);
        return colour::band4.interpolatedWith (colour::accent, 0.38f).darker (0.22f);
    }

    juce::Colour MrFlangerView::negativeColour() const noexcept
    {
        if (bypassed)
            return mutedColour();
        if (currentLook().dark)
            return colour::warning.interpolatedWith (colour::text, 0.22f);
        return colour::warning.darker (0.22f);
    }

    juce::Colour MrFlangerView::feedbackColour() const noexcept
    {
        if (bypassed)
            return mutedColour();
        if (std::abs (paramFeedback) <= 1.0e-4f)
            return colour::textDim;
        return paramFeedback < 0.0f ? negativeColour() : secondaryColour();
    }

    juce::Colour MrFlangerView::paramColour (int paramIndex) const noexcept
    {
        switch (paramIndex)
        {
            case mf::feedbackIndex:
                return feedbackColour();
            case mf::delayIndex:
            case mf::phaseIndex:
                return secondaryColour();
            default:
                return accentColour();
        }
    }

    // =========================================================================================
    // Model Access, Gesture Management & Parameter Wiring
    // =========================================================================================
    model::Effect* MrFlangerView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrFlangerView::effect() const { return studio.project().findEffect (effectId); }

    int MrFlangerView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    double MrFlangerView::hostBpm() const noexcept
    {
        return clampHostBpm (studio.project().bpm);
    }

    void MrFlangerView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrFlangerView::beginGestureFor (const char* paramId)
    {
        if (activeGestureParamId != nullptr)
            endActiveGesture();
        activeGestureParamId = paramId;
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
    }

    void MrFlangerView::endActiveGesture()
    {
        if (activeGestureParamId != nullptr)
        {
            const char* id = activeGestureParamId;
            activeGestureParamId = nullptr;
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, id, false);
        }
    }

    void MrFlangerView::setParamWithGesture (const char* paramId, float value)
    {
        if (effect() == nullptr)
            return;
        endActiveGesture();
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        if (auto* e = effect())
            e->params[paramId] = value;
        studio.changed();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
    }

    void MrFlangerView::wireKnob (ui::Knob& knob, int paramIndex, const char* paramId)
    {
        knob.setLookAndFeel (knobLnf.get());
        knob.setRotaryParameters (degToRad (kKnobStartDeg), degToRad (kKnobEndDeg), true);
        knob.getProperties().set ("mfParamIndex", paramIndex);
        knob.setWantsKeyboardFocus (true);
        if (knobKeyListener != nullptr)
            knob.addKeyListener (knobKeyListener.get());

        knob.onDragStart = [this, paramId]
        {
            closeInlineEditor (true);
            beginGestureFor (paramId);
        };
        knob.onDragEnd = [this]
        {
            endActiveGesture();
        };
        knob.onValueChange = [this, &knob, paramId]
        {
            const float v = static_cast<float> (knob.getValue());
            edit ([paramId, v] (model::Effect& e) { e.params[paramId] = v; }, false);
        };
        addAndMakeVisible (knob);
    }

    // =========================================================================================
    // High-Level Editor Actions (Mode, Sign, View, Inline Entry, Help)
    // =========================================================================================
    void MrFlangerView::setSyncMode (bool wantSync)
    {
        if (wantSync == syncOn)
            return;
        // Release any active rate/division gesture cleanly before hiding the inactive control
        if (activeGestureParamId != nullptr
            && (std::string_view (activeGestureParamId) == "rate"
                || std::string_view (activeGestureParamId) == "syncRate"))
        {
            endActiveGesture();
        }
        closeInlineEditor (false);
        setParamWithGesture ("sync", wantSync ? 1.0f : 0.0f);
    }

    void MrFlangerView::applyFeedbackSign (bool positive)
    {
        if (std::abs (paramFeedback) <= 1.0e-4f)
        {
            // Zero has no polarity; do not invent an arbitrary feedback amount
            studio.setMessage ("Mr Flanger: turn Feedback away from 0% to choose a sign.");
            return;
        }
        const float target = positive ? std::abs (paramFeedback) : -std::abs (paramFeedback);
        if (std::abs (target - paramFeedback) <= 1.0e-5f)
            return;
        setParamWithGesture ("feedback", target);
    }

    void MrFlangerView::setXyMode (bool xy)
    {
        if (xyMode == xy)
            return;
        xyMode = xy;
        if (lfoDisplay != nullptr)
            lfoDisplay->invalidateCache();
        if (viewSegmented != nullptr)
            viewSegmented->repaint();
        repaint();
    }

    bool MrFlangerView::commitValueText (int paramIndex, const juce::String& rawText)
    {
        const auto trimmed = rawText.trim();
        if (trimmed.isEmpty() || paramIndex < 0 || paramIndex >= 8)
            return false;

        if (paramIndex == mf::syncIndex)
        {
            const auto low = trimmed.toLowerCase();
            if (low == "sync" || low == "on" || low == "1" || low == "true")
            {
                setSyncMode (true);
                return true;
            }
            if (low == "free" || low == "off" || low == "0" || low == "false")
            {
                setSyncMode (false);
                return true;
            }
            return false;
        }

        if (paramIndex == mf::syncRateIndex)
        {
            const auto low = trimmed.toLowerCase();
            for (int i = 0; i < 10; ++i)
            {
                if (low == juce::String (kSyncDivisionNames[i]).toLowerCase())
                {
                    setParamWithGesture ("syncRate", static_cast<float> (i));
                    return true;
                }
            }
            // Accept integer index 0..9 as fallback
            char* endPtr = nullptr;
            const long idx = std::strtol (trimmed.toRawUTF8(), &endPtr, 10);
            if (endPtr != trimmed.toRawUTF8() && *endPtr == '\0' && idx >= 0 && idx <= 9)
            {
                setParamWithGesture ("syncRate", static_cast<float> (idx));
                return true;
            }
            return false;
        }

        // Parse numeric value (tolerate Unicode minus, trailing units like Hz, ms, %, deg)
        auto normalized = trimmed.replace (utf8Minus(), "-").replace (",", ".");
        char* endPtr = nullptr;
        const double parsed = std::strtod (normalized.toRawUTF8(), &endPtr);
        if (endPtr == normalized.toRawUTF8() || ! std::isfinite (parsed))
            return false;

        float val = static_cast<float> (parsed);
        switch (paramIndex)
        {
            case mf::rateIndex:     val = std::clamp (val, 0.02f, 8.0f); break;
            case mf::depthIndex:    val = std::clamp (val / 100.0f, 0.0f, 1.0f); break;
            case mf::delayIndex:    val = std::clamp (val, 0.3f, 12.0f); break;
            case mf::feedbackIndex: val = std::clamp (val / 100.0f, -0.95f, 0.95f); break;
            case mf::phaseIndex:    val = std::clamp (val, 0.0f, 180.0f); break;
            case mf::mixIndex:      val = std::clamp (val / 100.0f, 0.0f, 1.0f); break;
            default: return false;
        }

        setParamWithGesture (kParamIds[paramIndex], val);
        return true;
    }

    void MrFlangerView::openInlineEditorForParam (int paramIndex, juce::Rectangle<int> anchorBounds)
    {
        closeInlineEditor (false);
        if (paramIndex < 0 || paramIndex >= 8)
            return;

        if (paramIndex == mf::syncRateIndex)
        {
            // Division choice popup menu anchored cleanly to the Division label
            juce::PopupMenu menu;
            for (int i = 0; i < 10; ++i)
            {
                menu.addItem (kSyncDivisionNames[i], true, i == paramSyncChoice,
                              [this, i] { setParamWithGesture ("syncRate", static_cast<float> (i)); });
            }
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this)
                                    .withTargetScreenArea (localAreaToGlobal (anchorBounds)));
            return;
        }

        inlineEditParamIndex = paramIndex;
        inlineEditor = std::make_unique<juce::TextEditor> ("InlineValueEditor");
        inlineEditor->setMultiLine (false);
        inlineEditor->setReturnKeyStartsNewLine (false);
        inlineEditor->setJustification (juce::Justification::centred);
        inlineEditor->setFont (monoFont (std::clamp (13.0f * currentScale(), 9.0f, 22.0f)));
        inlineEditor->setColour (juce::TextEditor::backgroundColourId, plotSurface());
        inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
        inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
        inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);

        double curVal = 0.0;
        switch (paramIndex)
        {
            case mf::rateIndex:     curVal = paramRate; break;
            case mf::depthIndex:    curVal = paramDepth * 100.0; break;
            case mf::delayIndex:    curVal = paramDelayMs; break;
            case mf::feedbackIndex: curVal = paramFeedback * 100.0; break;
            case mf::phaseIndex:    curVal = paramPhaseDeg; break;
            case mf::mixIndex:      curVal = paramMix * 100.0; break;
            default: break;
        }
        inlineEditor->setText (formatTrimmed (curVal, 2), false);
        inlineEditor->selectAll();
        inlineEditor->setBounds (anchorBounds.expanded (2, 1));
        inlineEditor->onReturnKey = [this] { closeInlineEditor (true); };
        inlineEditor->onEscapeKey = [this] { closeInlineEditor (false); };
        inlineEditor->onFocusLost = [this] { closeInlineEditor (true); };

        addAndMakeVisible (*inlineEditor);
        inlineEditor->grabKeyboardFocus();
    }

    void MrFlangerView::closeInlineEditor (bool commit)
    {
        if (closingInlineEditor || inlineEditor == nullptr)
            return;
        closingInlineEditor = true;
        const int idx = inlineEditParamIndex;
        const auto text = inlineEditor->getText();
        inlineEditParamIndex = -1;
        removeChildComponent (inlineEditor.get());
        inlineEditor.reset();
        if (commit && idx >= 0)
            (void) commitValueText (idx, text);
        closingInlineEditor = false;
    }

    // =========================================================================================
    // Telemetry, Visibility, Timer & State Synchronization
    // =========================================================================================
    void MrFlangerView::setInsertTelemetry (const InsertTelemetry& t)
    {
        const bool layoutChanged = (insertTel.hasPeaks != t.hasPeaks);
        insertTel = t;
        if (lfoDisplay != nullptr)
            lfoDisplay->invalidateCache();
        if (layoutChanged)
            resized();
        repaint();
    }

    void MrFlangerView::clearInsertTelemetry()
    {
        setInsertTelemetry (InsertTelemetry {});
    }

    void MrFlangerView::setTelemetryForTest (const dsp::mrFlanger::Telemetry& t)
    {
        testTelemetryActive = true;
        tel = t;
        repaint();
    }

    void MrFlangerView::clearTelemetryForTest()
    {
        testTelemetryActive = false;
        repaint();
    }

    void MrFlangerView::setInspectPhaseForTest (std::optional<float> phase01)
    {
        if (phase01.has_value())
            inspectPhase = std::clamp (*phase01, 0.0f, 1.0f);
        else
            inspectPhase.reset();
        repaint();
    }

    float MrFlangerView::displayedPhase01() const noexcept
    {
        if (inspectPhase.has_value())
            return *inspectPhase;
        if (reducedMotion)
            return 0.125f;
        if (testTelemetryActive || hasLiveTelemetry)
        {
            float p = tel.phaseL - std::floor (tel.phaseL);
            if (! std::isfinite (p))
                p = 0.0f;
            return std::clamp (p, 0.0f, 1.0f);
        }
        return 0.125f;
    }

    void MrFlangerView::setReducedMotionForTest (bool stationary)
    {
        reducedMotion = stationary;
        repaint();
    }

    void MrFlangerView::syncAutomationNow()
    {
        if (chrome != nullptr)
            chrome->syncAutomatedValues();
    }

    void MrFlangerView::visibilityChanged()
    {
        updateTimerState();
    }

    void MrFlangerView::parentHierarchyChanged()
    {
        updateTimerState();
    }

    void MrFlangerView::updateTimerState()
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

    void MrFlangerView::projectChanged()
    {
        refresh();
    }

    void MrFlangerView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        auto readParam = [e] (const char* id, float fallback) -> float
        {
            if (const auto it = e->params.find (id); it != e->params.end())
                return it->second;
            return fallback;
        };

        bypassed = e->bypassed;
        if (chrome != nullptr)
            chrome->refreshFromModel();

        const bool nextSync = readParam ("sync", 0.0f) >= 0.5f;
        if (nextSync != syncOn)
        {
            if (activeGestureParamId != nullptr
                && (std::string_view (activeGestureParamId) == "rate"
                    || std::string_view (activeGestureParamId) == "syncRate"))
            {
                endActiveGesture();
            }
            syncOn = nextSync;
        }

        paramRate       = std::clamp (readParam ("rate", 0.35f), 0.02f, 8.0f);
        paramSyncChoice = std::clamp (juce::roundToInt (readParam ("syncRate", 6.0f)), 0, 9);
        paramDepth      = std::clamp (readParam ("depth", 0.65f), 0.0f, 1.0f);
        paramDelayMs    = std::clamp (readParam ("delayMs", 2.4f), 0.3f, 12.0f);
        paramFeedback   = std::clamp (readParam ("feedback", 0.45f), -0.95f, 0.95f);
        paramPhaseDeg   = std::clamp (readParam ("phaseDeg", 90.0f), 0.0f, 180.0f);
        paramMix        = std::clamp (readParam ("mix", 0.50f), 0.0f, 1.0f);
        lastKnownBpm    = hostBpm();

        auto setIdle = [] (ui::Knob& k, double v)
        {
            if (! k.isMouseButtonDown())
                k.setValue (v, juce::dontSendNotification);
        };
        setIdle (rateKnob,     paramRate);
        setIdle (syncRateKnob, static_cast<double> (paramSyncChoice));
        setIdle (depthKnob,    paramDepth);
        setIdle (delayKnob,    paramDelayMs);
        setIdle (feedbackKnob, paramFeedback);
        setIdle (phaseKnob,    paramPhaseDeg);
        setIdle (mixKnob,      paramMix);

        rateKnob.setVisible (! syncOn);
        syncRateKnob.setVisible (syncOn);

        if (lfoDisplay != nullptr)
            lfoDisplay->invalidateCache();
        repaint();
    }

    void MrFlangerView::timerCallback()
    {
        if (! isVisible())
        {
            stopTimer();
            return;
        }
        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        if (levels.update (studio.player().builtInEffect (effectId), studio.player().sampleRateInUse())
            || (levels.hasBeenLive() && ! insertTel.hasPeaks))
            setInsertTelemetry ({ true, levels.inputPeak (0), levels.inputPeak (1), levels.outputPeak (0), levels.outputPeak (1) });

        bool needsRepaint = false;
        const double curBpm = hostBpm();
        if (std::abs (curBpm - lastKnownBpm) > 1.0e-3)
        {
            lastKnownBpm = curBpm;
            needsRepaint = true;
        }

        if (! testTelemetryActive && ! reducedMotion)
        {
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                const auto next = mf::readTelemetry (*fx);
                if (! hasLiveTelemetry
                    || std::abs (next.phaseL - tel.phaseL) > 1.0e-4f
                    || std::abs (next.delayMsL - tel.delayMsL) > 1.0e-3f
                    || std::abs (next.delayMsR - tel.delayMsR) > 1.0e-3f
                    || std::abs (next.rateHz - tel.rateHz) > 1.0e-4f)
                {
                    tel = next;
                    hasLiveTelemetry = true;
                    needsRepaint = true;
                }
            }
        }

        if (needsRepaint && lfoDisplay != nullptr)
        {
            lfoDisplay->repaint();
            repaint();
        }
    }

    void MrFlangerView::lookAndFeelChanged()
    {
        if (lfoDisplay != nullptr)
            lfoDisplay->invalidateCache();
        repaint();
    }

    void MrFlangerView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    // =========================================================================================
    // Chrome, Help & Test Accessors
    // =========================================================================================
    bool MrFlangerView::isHeaderActiveOn() const noexcept { return chrome != nullptr && chrome->isActiveOn(); }
    void MrFlangerView::selectBank (int bankIndex) { if (chrome != nullptr) chrome->selectBank (bankIndex); }
    void MrFlangerView::copyActiveBankToOther() { if (chrome != nullptr) chrome->copyActiveBankToOther(); }
    void MrFlangerView::restoreActiveBankToPreset() { if (chrome != nullptr) chrome->restoreActiveBankToPreset(); }
    int MrFlangerView::activeBankIndex() const noexcept { return chrome != nullptr ? chrome->activeBankIndex() : 0; }
    void MrFlangerView::setControlsDrawerOpen (bool open) { if (chrome != nullptr) chrome->setControlsDrawerOpen (open); }
    bool MrFlangerView::isControlsDrawerOpen() const noexcept { return chrome != nullptr && chrome->isControlsDrawerOpen(); }
    int MrFlangerView::controlsDrawerParamCount() const noexcept { return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0; }
    juce::String MrFlangerView::currentPresetLabel() const { return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default"); }

    void MrFlangerView::focusRateKnobForTest() { focusOverrideParam = syncOn ? mf::syncRateIndex : mf::rateIndex; repaint(); }
    void MrFlangerView::focusFeedbackKnobForTest() { focusOverrideParam = mf::feedbackIndex; repaint(); }
    void MrFlangerView::clearFocusOverrideForTest() { focusOverrideParam = -1; repaint(); }
    juce::Rectangle<int> MrFlangerView::plotBounds() const noexcept { return lfoDisplay != nullptr ? lfoDisplay->getBounds() : juce::Rectangle<int>(); }
    juce::Rectangle<int> MrFlangerView::helpButtonBounds() const noexcept { return helpBtn != nullptr ? helpBtn->getBounds() : juce::Rectangle<int>(); }

    std::unique_ptr<juce::Component> MrFlangerView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-flanger");
        if (guide == nullptr)
            return nullptr;
        auto content = std::make_unique<HelpContent> (*guide);
        content->setSize (width, height);
        return content;
    }

    void MrFlangerView::showHelp()
    {
        if (helpWindow() != nullptr)
        {
            helpWindow()->toFront (true);
            return;
        }
        const auto* guide = guides::find ("mr-flanger");
        if (guide == nullptr)
        {
            studio.setMessage ("Mr Flanger: the help guide is not available in this build.");
            return;
        }
        auto content = std::make_unique<HelpContent> (*guide);
        const auto area = activeMonitorArea (this);
        content->setSize (std::max (320, std::min (720, area.getWidth() - 80)),
                          std::max (240, std::min (640, area.getHeight() - 120)));

        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Mr Flanger - Help";
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.componentToCentreAround = this;
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        helpWindow() = o.launchAsync();
    }

    // =========================================================================================
    // Unified Layout Transform (960x508 artboard, 50%..200% scale, zero footer collision)
    // =========================================================================================
    MrFlangerView::LayoutTransform MrFlangerView::computeLayout (juce::Rectangle<int> bounds) const noexcept
    {
        LayoutTransform lt;
        lt.ox = static_cast<float> (bounds.getX());
        lt.oy = static_cast<float> (bounds.getY());
        lt.sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (baseWidth);
        lt.sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (baseHeight);
        lt.s  = std::min (lt.sx, lt.sy);

        const float rawTop = 78.0f * lt.sy;
        const float rawBot = 456.0f * lt.sy;

        // Match PluginChrome's exact footer button top so body cards never collide at 50% scale
        const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * lt.sy));
        const int footY = bounds.getHeight() - footH - std::max (2, juce::roundToInt (6.0f * lt.sy));
        const int btnH  = std::clamp (juce::roundToInt (30.0f * lt.sy), 20, 34);
        const int footBtnTop = footY + (footH - btnH) / 2;

        const float safeBot = std::min (rawBot, static_cast<float> (footBtnTop - 3));
        lt.bodyTop = rawTop;
        lt.bodyScaleY = std::max (0.1f, (safeBot - rawTop) / (456.0f - 78.0f));
        return lt;
    }

    void MrFlangerView::resized()
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->layout (getLocalBounds(), cs);

        const auto lt = computeLayout (getLocalBounds());

        // Left bank controls
        modeSegmented->setBounds (lt.bodyRect (24.0f, 92.0f, 184.0f, 34.0f));

        auto knobBox = [&] (float cx, float cy, float halfBox) -> juce::Rectangle<int>
        {
            const float px = lt.mapX (cx);
            const float py = lt.mapY (cy);
            const float rPx = halfBox * std::min (lt.sx, lt.bodyScaleY);
            return { juce::roundToInt (px - rPx), juce::roundToInt (py - rPx),
                     std::max (16, juce::roundToInt (rPx * 2.0f)),
                     std::max (16, juce::roundToInt (rPx * 2.0f)) };
        };

        const auto mainLeftBox = knobBox (116.0f, 207.0f, 68.0f);
        rateKnob.setBounds (mainLeftBox);
        syncRateKnob.setBounds (mainLeftBox);
        rateLabelBtn->setBounds (lt.bodyRect (40.0f, 274.0f, 152.0f, 24.0f));

        depthKnob.setBounds (knobBox (68.0f, 366.0f, 43.0f));
        delayKnob.setBounds (knobBox (164.0f, 366.0f, 43.0f));
        depthReadout->setBounds (lt.bodyRect (25.0f, 415.0f, 86.0f, 29.0f));
        delayReadout->setBounds (lt.bodyRect (121.0f, 415.0f, 86.0f, 29.0f));

        // Center Stereo LFO panel
        lfoDisplay->setBounds (lt.bodyRect (236.0f, 86.0f, 488.0f, 362.0f));
        const float viewX = insertTel.hasPeaks ? 509.0f : 561.0f;
        viewSegmented->setBounds (lt.bodyRect (viewX, 95.0f, 149.0f, 28.0f));

        // Right bank controls
        signSegmented->setBounds (lt.bodyRect (752.0f, 92.0f, 184.0f, 34.0f));
        feedbackKnob.setBounds (knobBox (844.0f, 207.0f, 68.0f));
        feedbackLabelBtn->setBounds (lt.bodyRect (768.0f, 274.0f, 152.0f, 24.0f));

        phaseKnob.setBounds (knobBox (796.0f, 366.0f, 43.0f));
        mixKnob.setBounds (knobBox (892.0f, 366.0f, 43.0f));
        phaseReadout->setBounds (lt.bodyRect (753.0f, 415.0f, 86.0f, 29.0f));
        mixReadout->setBounds (lt.bodyRect (849.0f, 415.0f, 86.0f, 29.0f));

        // Footer Help button (positioned cleanly in the open middle gap of PluginChrome's footer)
        const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * lt.sy));
        const int footY = getHeight() - footH - std::max (2, juce::roundToInt (6.0f * lt.sy));
        const int btnH = std::clamp (juce::roundToInt (28.0f * lt.sy), 18, 32);
        const int btnY = footY + (footH - btnH) / 2;
        const bool compact = cs < 0.70f;
        const int helpW = compact ? std::max (22, juce::roundToInt (28.0f * lt.sx))
                                  : std::clamp (juce::roundToInt (68.0f * lt.sx), 48, 120);
        const int helpX = compact ? juce::roundToInt (516.0f * lt.sx)
                                  : juce::roundToInt (442.0f * lt.sx);
        helpBtn->setBounds (helpX, btnY, helpW, btnH);

        if (lfoDisplay != nullptr)
            lfoDisplay->invalidateCache();
    }

    // =========================================================================================
    // Faceplate Painting
    // =========================================================================================
    void MrFlangerView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->paint (g, getLocalBounds(), cs, true);

        const auto lt = computeLayout (getLocalBounds());
        const float sc = std::min (lt.sx, lt.bodyScaleY);
        const float cardRad = std::clamp (11.0f * sc, 5.5f, 16.0f);
        const auto hair = cardHairline();
        const bool smallZoom = cs < 0.70f;

        // Paint Left Bank, Center LFO Container, and Right Bank cards
        auto paintBankCard = [&] (float lx, float ly, float lw, float lh, bool brushed)
        {
            const auto r = lt.bodyRectF (lx, ly, lw, lh);
            if (brushed)
            {
                juce::ColourGradient grad (colour::panel.interpolatedWith (colour::text, 0.045f), r.getX(), r.getY(),
                                           colour::panel.interpolatedWith (colour::canvas, 0.14f), r.getX(), r.getBottom(), false);
                g.setGradientFill (grad);
            }
            else
            {
                g.setColour (colour::panel);
            }
            g.fillRoundedRectangle (r, cardRad);
            g.setColour (hair);
            g.drawRoundedRectangle (r.reduced (0.5f), cardRad, 1.0f);
        };

        paintBankCard (12.0f,  78.0f, 208.0f, 378.0f, true);
        paintBankCard (228.0f, 78.0f, 504.0f, 378.0f, false);
        paintBankCard (740.0f, 78.0f, 208.0f, 378.0f, true);

        // Internal horizontal bank dividers at y = 306
        g.setColour (hair);
        g.drawLine (lt.mapX (28.0f),  lt.mapY (306.0f), lt.mapX (204.0f), lt.mapY (306.0f), std::max (0.8f, 1.0f * sc));
        g.drawLine (lt.mapX (756.0f), lt.mapY (306.0f), lt.mapX (932.0f), lt.mapY (306.0f), std::max (0.8f, 1.0f * sc));

        // Bipolar Feedback "-" and "+" polarity marks around the main right dial
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (16.0f * sc, 10.0f, 26.0f), Weight::semibold));
        g.drawText (utf8Minus(), lt.bodyRect (844.0f - 81.0f, 252.0f, 24.0f, 22.0f), juce::Justification::centred, false);
        g.drawText ("+",         lt.bodyRect (844.0f + 57.0f, 252.0f, 24.0f, 22.0f), juce::Justification::centred, false);

        // Secondary knob labels (Depth, Delay, Phase, Mix)
        g.setColour (colour::text);
        g.setFont (font (std::clamp ((smallZoom ? 15.0f : 13.8f) * sc, 8.5f, 22.0f), Weight::semibold));
        g.drawFittedText ("Depth", lt.bodyRect (25.0f,  396.0f, 86.0f, 18.0f), juce::Justification::centred, 1, 0.78f);
        g.drawFittedText ("Delay", lt.bodyRect (121.0f, 396.0f, 86.0f, 18.0f), juce::Justification::centred, 1, 0.78f);
        g.drawFittedText ("Phase", lt.bodyRect (753.0f, 396.0f, 86.0f, 18.0f), juce::Justification::centred, 1, 0.78f);
        g.drawFittedText ("Mix",   lt.bodyRect (849.0f, 396.0f, 86.0f, 18.0f), juce::Justification::centred, 1, 0.78f);

        // Footer Cycle / Sync BPM / Bypassed readout (in open middle-right gap, hidden below 70% scale)
        if (! smallZoom)
        {
            const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * lt.sy));
            const int footY = getHeight() - footH - std::max (2, juce::roundToInt (6.0f * lt.sy));
            const double cycSec = computeCycleSeconds (syncOn, paramRate, paramSyncChoice, hostBpm());
            juce::String status;
            if (bypassed)
                status = "Bypassed";
            else if (syncOn)
                status = formatTrimmed (hostBpm(), 1) + " BPM" + utf8Middot() + formatCycleDuration (cycSec);
            else
                status = "Cycle " + formatCycleDuration (cycSec);

            const int leftX = helpBtn != nullptr ? (helpBtn->getRight() + 8) : juce::roundToInt (520.0f * lt.sx);
            const int rightX = juce::roundToInt (774.0f * lt.sx);
            if (rightX > leftX + 40)
            {
                g.setColour (colour::textDim);
                g.setFont (monoFont (std::clamp (12.0f * cs, 8.5f, 19.0f)));
                g.drawFittedText (status,
                                  juce::Rectangle<int> (leftX, footY, rightX - leftX, footH),
                                  juce::Justification::centredRight, 1, 0.75f);
            }
        }
    }
}
