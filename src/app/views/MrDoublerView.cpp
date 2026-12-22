#include "MrDoublerView.h"

#include "../GuideLibrary.h"
#include "../SetupSettings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <vector>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr float kKnobStartRad = 221.0f * (std::numbers::pi_v<float> / 180.0f); // -139 deg from 12 o'clock
        constexpr float kKnobEndRad   = 499.0f * (std::numbers::pi_v<float> / 180.0f); // +139 deg from 12 o'clock
        constexpr float kKnobArcR     = 32.0f;
        constexpr float kKnobBoxSide  = 88.0f;

        constexpr std::array<const char*, MrDoublerView::numParams> kParamIds {{
            "timeL", "detuneL", "timeR", "detuneR", "drift", "wetHpf", "width", "blend", "monoCheck"
        }};

        constexpr std::array<const char*, MrDoublerView::numKnobs> kKnobLabels {{
            "Time L", "Detune L", "Time R", "Detune R", "Drift", "Wet HPF", "Width", "Blend"
        }};

        constexpr std::array<float, MrDoublerView::numKnobs> kKnobCentersX {{
            74.0f, 182.0f, 310.0f, 418.0f, 546.0f, 656.0f, 773.0f, 884.0f
        }};

        constexpr float kKnobCenterY = 372.0f;

        constexpr std::array<float, MrDoublerView::numParams> kParamDefaults {{
            14.0f, -9.0f, 22.0f, 11.0f, 0.35f, 180.0f, 1.50f, 0.35f, 0.0f
        }};

        constexpr std::array<float, MrDoublerView::numParams> kParamMin {{
            5.0f, -35.0f, 5.0f, -35.0f, 0.0f, 20.0f, 0.0f, 0.0f, 0.0f
        }};

        constexpr std::array<float, MrDoublerView::numParams> kParamMax {{
            40.0f, 35.0f, 40.0f, 35.0f, 1.0f, 600.0f, 2.0f, 1.0f, 1.0f
        }};

        constexpr std::array<int, 19> kHpfGridFreqs {{
            20, 30, 40, 50, 60, 70, 80, 90, 100, 200, 300, 400, 500, 600, 700, 800, 900, 1000, 2000
        }};

        [[nodiscard]] bool isMajorHpfFreq (int f) noexcept
        {
            return f == 20 || f == 100 || f == 500 || f == 2000;
        }

        [[nodiscard]] bool isBipolarParam (int idx) noexcept
        {
            return idx == dsp::mrDoubler::detuneLIndex || idx == dsp::mrDoubler::detuneRIndex;
        }

        [[nodiscard]] bool isPercentParam (int idx) noexcept
        {
            return idx == dsp::mrDoubler::driftIndex
                || idx == dsp::mrDoubler::widthIndex
                || idx == dsp::mrDoubler::blendIndex;
        }

        [[nodiscard]] juce::String utf8Times()
        {
            return juce::String::fromUTF8 ("\xC3\x97");
        }

        [[nodiscard]] juce::Point<float> polarPoint (juce::Point<float> centre, float radius, float angleRadFromTop) noexcept
        {
            return { centre.x + radius * std::sin (angleRadFromTop),
                     centre.y - radius * std::cos (angleRadFromTop) };
        }

        [[nodiscard]] float degToRad (float deg) noexcept
        {
            return deg * (std::numbers::pi_v<float> / 180.0f);
        }

        [[nodiscard]] float hpfPlotLeft() noexcept { return 686.0f; }

        [[nodiscard]] float hpfPlotWidth (bool hasMeter) noexcept
        {
            return hasMeter ? 160.0f : 234.0f;
        }

        [[nodiscard]] float hpfCardWidth (bool hasMeter) noexcept
        {
            return hasMeter ? 229.0f : 303.0f;
        }

        [[nodiscard]] float freqToHpfLogicalX (double freqHz, bool hasMeter) noexcept
        {
            const double clamped = std::clamp (freqHz, 20.0, 2000.0);
            const double norm = std::log10 (clamped / 20.0) / 2.0; // 20 Hz .. 2000 Hz = 2 decades
            return hpfPlotLeft() + static_cast<float> (norm) * hpfPlotWidth (hasMeter);
        }

        [[nodiscard]] float hpfLogicalXToFreq (float lx, bool hasMeter) noexcept
        {
            const double norm = static_cast<double> (lx - hpfPlotLeft()) / static_cast<double> (hpfPlotWidth (hasMeter));
            const double hz = 20.0 * std::pow (10.0, 2.0 * norm);
            return static_cast<float> (std::clamp (hz, 20.0, 600.0));
        }

        [[nodiscard]] float dbToHpfLogicalY (double db) noexcept
        {
            const double clamped = std::max (-25.0, std::min (0.0, db));
            return static_cast<float> (138.0 - 3.5 * clamped);
        }

        [[nodiscard]] double driftLfoMod (int voiceIdx, double timeSec) noexcept
        {
            constexpr double twoPi = 2.0 * std::numbers::pi;
            if (voiceIdx == 0)
                return 0.65 * std::sin (twoPi * (0.17 + 0.23 * timeSec))
                     + 0.35 * std::sin (twoPi * (0.63 + 0.41 * timeSec));
            return 0.65 * std::sin (twoPi * (0.41 + 0.29 * timeSec))
                 + 0.35 * std::sin (twoPi * (0.89 + 0.53 * timeSec));
        }

        [[nodiscard]] std::optional<float> parseParamText (int paramIndex, const juce::String& raw)
        {
            auto s = raw.trim().toLowerCase();
            if (s.isEmpty())
                return std::nullopt;

            if (paramIndex == dsp::mrDoubler::monoCheckIndex)
            {
                if (s == "on" || s == "true" || s == "yes" || s == "1")
                    return 1.0f;
                if (s == "off" || s == "false" || s == "no" || s == "0")
                    return 0.0f;
            }

            if (paramIndex == dsp::mrDoubler::wetHpfIndex && s == "off")
                return 20.0f;

            // Strip common unit suffixes while keeping sign and decimal digits
            s = s.replace ("ms", {})
                 .replace ("ct", {})
                 .replace ("cents", {})
                 .replace ("hz", {})
                 .replace ("%", {})
                 .replace (",", ".")
                 .trim();

            if (s.isEmpty())
                return std::nullopt;

            char* endPtr = nullptr;
            const double parsed = std::strtod (s.toRawUTF8(), &endPtr);
            if (endPtr == s.toRawUTF8() || ! std::isfinite (parsed))
                return std::nullopt;

            double value = parsed;
            if (isPercentParam (paramIndex))
                value *= 0.01;

            const size_t idx = static_cast<size_t> (std::clamp (paramIndex, 0, MrDoublerView::numParams - 1));
            return static_cast<float> (std::clamp (value, static_cast<double> (kParamMin[idx]), static_cast<double> (kParamMax[idx])));
        }

        // Scrollable, Look-token-styled rendering of the built-in mr-doubler guide for the Help dialog.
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

    // =========================================================================
    // Local v5.1 Knob LookAndFeel (scoped strictly to MrDoublerView's 8 knobs)
    // =========================================================================
    struct MrDoublerView::KnobLookAndFeel final : public juce::LookAndFeel_V4
    {
        explicit KnobLookAndFeel (MrDoublerView& o) : owner (o) {}

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                               float startAngle, float endAngle, juce::Slider& s) override
        {
            const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
            const float side = std::min (bounds.getWidth(), bounds.getHeight());
            const float scale = side / kKnobBoxSide;
            const float r = kKnobArcR * scale;
            const auto c = bounds.getCentre();
            const float angle = startAngle + pos * (endAngle - startAngle);
            const int paramIdx = static_cast<int> (s.getProperties().getWithDefault ("doublerParamIdx", 0));

            const auto& lk = currentLook();
            const bool compact = owner.currentScale() < 0.70f;
            const juce::Colour activeCol = owner.semanticColourForParam (paramIdx);
            const juce::Colour dialCol = colour::controlHover;
            const juce::Colour shadeCol = colour::canvas;
            const juce::Colour trackCol = colour::raised.interpolatedWith (colour::text, 0.27f);
            const juce::Colour hairline = owner.cardHairlineColour();
            const juce::Colour strokeCol = owner.controlStrokeColour();

            // 1. Soft drop shadow beneath knob
            {
                const float shR = r + 11.5f * scale;
                const auto shC = c.translated (0.0f, 5.5f * scale);
                juce::ColourGradient shGrad (shadeCol.withAlpha (lk.dark ? 0.85f : 0.32f), shC.x, shC.y,
                                             shadeCol.withAlpha (0.0f), shC.x + shR, shC.y, true);
                g.setGradientFill (shGrad);
                g.fillEllipse (shC.x - shR, shC.y - shR, shR * 2.0f, shR * 2.0f);
            }

            // 2. Dark recessed well behind ring
            const float wellR = r + 2.0f * scale;
            g.setColour (shadeCol);
            g.fillEllipse (c.x - wellR, c.y - wellR, wellR * 2.0f, wellR * 2.0f);
            g.drawEllipse (c.x - wellR, c.y - wellR, wellR * 2.0f, wellR * 2.0f, std::max (0.6f, 1.2f * scale));

            // 3. 30 perimeter tick marks (-139 deg .. +139 deg; compact skips odd minor ticks)
            constexpr int numTicks = 30;
            for (int j = 0; j <= numTicks; ++j)
            {
                const bool major = (j % 5 == 0);
                if (! major && compact && (j % 2 != 0))
                    continue;
                const float frac = static_cast<float> (j) / static_cast<float> (numTicks);
                const float a = startAngle + frac * (endAngle - startAngle);
                const auto p1 = polarPoint (c, r + 5.0f * scale, a);
                const auto p2 = polarPoint (c, r + (major ? 10.0f : 6.5f) * scale, a);
                g.setColour (major ? colour::textDim : strokeCol);
                g.drawLine (p1.x, p1.y, p2.x, p2.y, (major ? 1.65f : 1.1f) * std::max (0.55f, scale));
            }

            // 4. Value track & bipolar/unipolar glow + active arc
            float zeroAngle = startAngle;
            if (isBipolarParam (paramIdx))
                zeroAngle = startAngle + static_cast<float> (s.valueToProportionOfLength (0.0)) * (endAngle - startAngle);

            if (std::abs (angle - zeroAngle) > 0.004f)
            {
                const float a0 = std::min (zeroAngle, angle);
                const float a1 = std::max (zeroAngle, angle);
                const std::array<std::pair<float, float>, 3> glows {{ { 13.0f, 0.05f }, { 8.5f, 0.09f }, { 5.0f, 0.19f } }};
                for (const auto& [gw, ga] : glows)
                {
                    juce::Path gp;
                    gp.addCentredArc (c.x, c.y, r, r, 0.0f, a0, a1, true);
                    g.setColour (activeCol.withAlpha (lk.dark ? ga : ga * 0.55f));
                    g.strokePath (gp, juce::PathStrokeType (std::max (1.5f, gw * scale),
                                                            juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));
                }
            }

            {
                juce::Path bgArc;
                bgArc.addCentredArc (c.x, c.y, r, r, 0.0f, startAngle, endAngle, true);
                g.setColour (trackCol);
                g.strokePath (bgArc, juce::PathStrokeType (std::max (1.6f, 3.3f * scale),
                                                           juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
            }

            if (std::abs (angle - zeroAngle) > 0.004f)
            {
                juce::Path valArc;
                valArc.addCentredArc (c.x, c.y, r, r, 0.0f,
                                      std::min (zeroAngle, angle), std::max (zeroAngle, angle), true);
                g.setColour (activeCol);
                g.strokePath (valArc, juce::PathStrokeType (std::max (1.8f, 3.7f * scale),
                                                            juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));
            }

            // 5. Machined metallic outer ring, recessed batten, concentric grooves, domed face
            const float outerR = std::max (4.0f, r - 3.0f * scale);
            {
                juce::ColourGradient outerGrad (dialCol.interpolatedWith (colour::text, lk.dark ? 0.52f : 0.22f),
                                                c.x, c.y - outerR,
                                                dialCol.interpolatedWith (shadeCol, 0.65f),
                                                c.x, c.y + outerR, false);
                g.setGradientFill (outerGrad);
                g.fillEllipse (c.x - outerR, c.y - outerR, outerR * 2.0f, outerR * 2.0f);
                g.setColour (shadeCol);
                g.drawEllipse (c.x - outerR, c.y - outerR, outerR * 2.0f, outerR * 2.0f, std::max (0.6f, 1.15f * scale));
            }

            const float battenR = std::max (3.5f, r - 5.0f * scale);
            {
                juce::ColourGradient battenGrad (dialCol.interpolatedWith (colour::text, lk.dark ? 0.16f : 0.08f),
                                                 c.x - battenR * 0.1f, c.y - battenR * 0.4f,
                                                 shadeCol,
                                                 c.x + battenR, c.y + battenR, true);
                g.setGradientFill (battenGrad);
                g.fillEllipse (c.x - battenR, c.y - battenR, battenR * 2.0f, battenR * 2.0f);
                g.setColour (shadeCol);
                g.drawEllipse (c.x - battenR, c.y - battenR, battenR * 2.0f, battenR * 2.0f, std::max (0.5f, 1.1f * scale));
            }

            if (! compact)
            {
                g.setColour (shadeCol.interpolatedWith (colour::text, 0.17f));
                for (int j = 0; j < 4; ++j)
                {
                    const float gr = r - (7.0f + static_cast<float> (j) * 1.4f) * scale;
                    if (gr > 2.0f)
                        g.drawEllipse (c.x - gr, c.y - gr, gr * 2.0f, gr * 2.0f, std::max (0.35f, 0.45f * scale));
                }
            }

            const float faceR = std::max (3.0f, r - 13.0f * scale);
            {
                juce::ColourGradient faceGrad (dialCol.interpolatedWith (colour::text, lk.dark ? 0.15f : 0.06f),
                                               c.x - faceR * 0.15f, c.y - faceR * 0.45f,
                                               dialCol.interpolatedWith (shadeCol, 0.45f),
                                               c.x + faceR, c.y + faceR, true);
                g.setGradientFill (faceGrad);
                g.fillEllipse (c.x - faceR, c.y - faceR, faceR * 2.0f, faceR * 2.0f);
                g.setColour (hairline);
                g.drawEllipse (c.x - faceR, c.y - faceR, faceR * 2.0f, faceR * 2.0f, std::max (0.5f, 0.85f * scale));
            }

            // 6. Crisp high-contrast pointer + arc endpoint dot
            {
                const auto p1 = polarPoint (c, r * 0.32f, angle);
                const auto p2 = polarPoint (c, std::max (r * 0.45f, r - 5.0f * scale), angle);
                g.setColour (colour::text);
                g.drawLine (p1.x, p1.y, p2.x, p2.y, std::max (1.4f, 2.7f * scale));
            }

            {
                const auto tip = polarPoint (c, r, angle);
                const float dotR = std::max (1.8f, 3.0f * scale);
                g.setColour (activeCol);
                g.fillEllipse (tip.x - dotR, tip.y - dotR, dotR * 2.0f, dotR * 2.0f);
                g.setColour (shadeCol);
                g.drawEllipse (tip.x - dotR, tip.y - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.6f, 1.1f * scale));
            }

            // 7. Accessible keyboard focus ring
            if (s.hasKeyboardFocus (true))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (bounds.reduced (1.5f), std::max (4.0f, 8.0f * scale), std::max (1.2f, 1.6f * scale));
            }
        }

        MrDoublerView& owner;
    };

    // =========================================================================
    // Custom v5.1 child controls (pure semantic tokens, accessible focus/keys)
    // =========================================================================
    struct MrDoublerView::MonoCheckButton final : public juce::Button
    {
        explicit MonoCheckButton (MrDoublerView& o) : juce::Button ("Mono Check"), owner (o)
        {
            setClickingTogglesState (false);
            setWantsKeyboardFocus (true);
            setTitle ("Mono Check");
            setTooltip ("Fold entire post-Blend output (including dry) to mono without changing Width");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const float s = owner.currentScale();
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);
            const bool on = getToggleState();
            const juce::Colour onFill = owner.amberColour();
            const juce::Colour bg = on ? (down ? onFill.darker (0.12f) : onFill)
                                       : (down ? colour::controlDown : (highlighted ? colour::controlHover : colour::control));
            const juce::Colour border = on ? onFill : owner.controlStrokeColour();
            const juce::Colour fg = on ? textOnColour (onFill) : colour::text;
            const juce::Colour dotCol = on ? textOnColour (onFill) : colour::textDim;

            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (border);
            g.drawRoundedRectangle (r, rad, 1.0f);

            const float dotR = std::clamp (3.6f * s, 2.0f, 6.0f);
            const float dotCx = r.getX() + std::clamp (13.0f * s, 7.0f, 22.0f);
            g.setColour (dotCol);
            g.fillEllipse (dotCx - dotR, r.getCentreY() - dotR, dotR * 2.0f, dotR * 2.0f);

            const float textX = dotCx + dotR + std::clamp (6.0f * s, 3.0f, 10.0f);
            g.setColour (fg);
            g.setFont (font (std::clamp ((s < 0.70f ? 14.0f : 12.6f) * s, 8.5f, 22.0f), Weight::semibold));
            g.drawFittedText ("Mono Check",
                              juce::Rectangle<int> (juce::roundToInt (textX), getLocalBounds().getY(),
                                                    std::max (10, getWidth() - juce::roundToInt (textX) - 4), getHeight()),
                              juce::Justification::centredLeft, 1, 0.75f);

            if (hasKeyboardFocus (true))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (1.0f), rad, 1.5f);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrDoublerView& owner;
    };

    struct MrDoublerView::VoiceSelectButton final : public juce::Button
    {
        VoiceSelectButton (MrDoublerView& o, int idx)
            : juce::Button (idx == 0 ? "Select Left voice" : "Select Right voice"),
              owner (o), voiceIdx (idx)
        {
            setClickingTogglesState (false);
            setWantsKeyboardFocus (true);
            setTitle (idx == 0 ? "Select Voice L" : "Select Voice R");
            setTooltip (idx == 0 ? "Select Left voice target in Time x Detune (never solos or mutes)"
                                 : "Select Right voice target in Time x Detune (never solos or mutes)");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const float s = owner.currentScale();
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);
            const bool selected = (owner.selectedVoice() == voiceIdx);
            const juce::Colour vCol = (voiceIdx == 0) ? owner.leftVoiceColour() : owner.rightVoiceColour();
            const juce::Colour bg = selected ? (down ? vCol.darker (0.12f) : vCol)
                                             : (down ? colour::controlDown : (highlighted ? colour::controlHover : colour::control));
            const juce::Colour border = selected ? vCol : owner.controlStrokeColour();
            const juce::Colour fg = selected ? textOnColour (vCol) : vCol;

            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (border);
            g.drawRoundedRectangle (r, rad, 1.0f);

            g.setColour (fg);
            g.setFont (font (std::clamp (13.5f * s, 9.0f, 22.0f), Weight::semibold));
            g.drawText (voiceIdx == 0 ? "L" : "R", getLocalBounds(), juce::Justification::centred, false);

            if (hasKeyboardFocus (true))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (1.0f), rad, 1.5f);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrDoublerView& owner;
        int voiceIdx = 0;
    };

    struct MrDoublerView::ReadoutButton final : public juce::Button
    {
        ReadoutButton (MrDoublerView& o, int idx)
            : juce::Button (juce::String ("Edit ") + kKnobLabels[static_cast<size_t> (idx)]),
              owner (o), paramIdx (idx)
        {
            setClickingTogglesState (false);
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::IBeamCursor);
            setTitle (juce::String (kKnobLabels[static_cast<size_t> (idx)]) + " value");
            setTooltip ("Click or press Enter to type an exact value");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const float s = owner.currentScale();
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);
            const juce::Colour col = owner.semanticColourForParam (paramIdx);

            g.setColour (down ? colour::control : (highlighted ? colour::canvas.interpolatedWith (colour::controlHover, 0.35f) : colour::canvas));
            g.fillRoundedRectangle (r, rad);
            g.setColour (highlighted || hasKeyboardFocus (true) ? col : owner.cardHairlineColour());
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (true) ? 1.5f : 1.0f);

            const juce::String valueText = MrDoublerView::formatParamValue (paramIdx, owner.cachedParams[static_cast<size_t> (paramIdx)]);
            g.setColour (col);
            g.setFont (monoFont (std::clamp ((s < 0.70f ? 14.5f : 13.8f) * s, 9.0f, 24.0f)));
            g.drawFittedText (valueText, getLocalBounds().reduced (3, 1), juce::Justification::centred, 1, 0.72f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrDoublerView& owner;
        int paramIdx = 0;
    };

    struct MrDoublerView::HelpPillButton final : public juce::Button
    {
        explicit HelpPillButton (MrDoublerView& o) : juce::Button ("Help"), owner (o)
        {
            setClickingTogglesState (false);
            setWantsKeyboardFocus (true);
            setTitle ("Mr Doubler Help");
            setTooltip ("Open the Mr Doubler guide and interaction reference (F1)");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const float s = owner.currentScale();
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);

            g.setColour (down ? colour::controlDown : (highlighted ? colour::controlHover : colour::raised));
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (true) ? colour::accent : owner.controlStrokeColour());
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (true) ? 1.5f : 1.0f);

            // Clean vector info-circle glyph + "Help" label
            const float iconSz = std::clamp (13.0f * s, 9.0f, 18.0f);
            const float iconCx = r.getX() + std::clamp (13.0f * s, 8.0f, 20.0f);
            const float iconCy = r.getCentreY();
            const float ir = iconSz * 0.5f;
            g.setColour (colour::textDim);
            g.drawEllipse (iconCx - ir, iconCy - ir, iconSz, iconSz, std::max (1.0f, 1.4f * s));
            g.fillEllipse (iconCx - 0.9f * s, iconCy - ir * 0.45f - 0.9f * s, 1.8f * s, 1.8f * s);
            g.drawLine (iconCx, iconCy - ir * 0.05f, iconCx, iconCy + ir * 0.52f, std::max (1.0f, 1.4f * s));

            const int textLeft = juce::roundToInt (iconCx + ir + std::clamp (5.0f * s, 3.0f, 8.0f));
            g.setColour (colour::text);
            g.setFont (font (std::clamp (12.5f * s, 9.0f, 18.0f), Weight::medium));
            g.drawFittedText ("Help",
                              juce::Rectangle<int> (textLeft, getLocalBounds().getY(),
                                                    std::max (10, getWidth() - textLeft - 4), getHeight()),
                              juce::Justification::centredLeft, 1, 0.8f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrDoublerView& owner;
    };

    // Interactive horizontal drag & keyboard overlay over Stereo Field (controls Wet Width only)
    struct MrDoublerView::StereoFieldPad final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit StereoFieldPad (MrDoublerView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            setTitle ("Stereo field wet width");
            setTooltip ("Drag horizontally to adjust wet-only Width (0% to 200%). Shift for fine control, double-click to type.");
        }

        void paint (juce::Graphics& g) override
        {
            if (hasKeyboardFocus (true))
            {
                const float s = owner.currentScale();
                g.setColour (colour::accent);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.5f), std::clamp (6.0f * s, 3.0f, 10.0f), 1.5f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                if (owner.chrome != nullptr)
                    owner.chrome->showZoomMenu (e.getScreenPosition());
                return;
            }
            if (! e.mods.isLeftButtonDown())
                return;
            grabKeyboardFocus();
            dragStartX = e.position.x;
            dragStartWidth = owner.cachedParams[dsp::mrDoubler::widthIndex];
            moved = false;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown())
                return;
            const auto bg = owner.computeBodyGeometry();
            const float dxLogical = (e.position.x - dragStartX) / std::max (0.1f, bg.sx);
            if (! moved && std::abs (dxLogical) < 2.0f)
                return;
            if (! moved)
            {
                moved = true;
                owner.studio.checkpoint();
                owner.padGestureActive = true;
                owner.padGestureParam = dsp::mrDoubler::widthIndex;
                owner.padGestureChannel = owner.channel();
                owner.studio.automationGesture (model::AutomationTarget::effectParam,
                                                owner.padGestureChannel, owner.effectId, "width", true);
            }
            const float fine = e.mods.isShiftDown() ? 8.0f : 1.0f;
            const float next = std::clamp (dragStartWidth + dxLogical / (100.0f * fine), 0.0f, 2.0f);
            owner.writeParam (dsp::mrDoubler::widthIndex, next, false);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            finishGesture();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            finishGesture();
            owner.openSingleParamEditor (dsp::mrDoubler::widthIndex, *this);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.openSingleParamEditor (dsp::mrDoubler::widthIndex, *this);
                return true;
            }
            const float step = k.getModifiers().isShiftDown() ? 0.005f : 0.05f;
            if (k == juce::KeyPress::rightKey || k == juce::KeyPress::upKey)
            {
                owner.nudgeParam (dsp::mrDoubler::widthIndex, step);
                return true;
            }
            if (k == juce::KeyPress::leftKey || k == juce::KeyPress::downKey)
            {
                owner.nudgeParam (dsp::mrDoubler::widthIndex, -step);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.nudgeParam (dsp::mrDoubler::widthIndex, -10.0f);
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                owner.nudgeParam (dsp::mrDoubler::widthIndex, 10.0f);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { finishGesture(); repaint(); }

        void finishGesture()
        {
            if (owner.padGestureActive && owner.padGestureParam == dsp::mrDoubler::widthIndex)
            {
                owner.studio.automationGesture (model::AutomationTarget::effectParam,
                                                owner.padGestureChannel, owner.effectId, "width", false);
                owner.padGestureActive = false;
                owner.padGestureParam = -1;
            }
            moved = false;
        }

        MrDoublerView& owner;
        float dragStartX = 0.0f;
        float dragStartWidth = 1.5f;
        bool moved = false;
    };

    // Interactive 2D Time x Detune plane with overlapping-point protection, 1-checkpoint undo, and paired gestures
    struct MrDoublerView::TimeDetunePlane final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit TimeDetunePlane (MrDoublerView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::CrosshairCursor);
            setTitle ("Time and Detune 2D graph");
            setTooltip ("Drag L or R point horizontally for base Time (5 to 40 ms) and vertically for Detune (-35 to +35 ct). Shift for fine control, arrows to nudge, double-click or Enter to type.");
        }

        void paint (juce::Graphics& g) override
        {
            if (hasKeyboardFocus (true))
            {
                const float s = owner.currentScale();
                g.setColour (colour::accent);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.5f), std::clamp (6.0f * s, 3.0f, 10.0f), 1.5f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                if (owner.chrome != nullptr)
                    owner.chrome->showZoomMenu (e.getScreenPosition());
                return;
            }
            if (! e.mods.isLeftButtonDown())
                return;

            grabKeyboardFocus();
            const auto bg = owner.computeBodyGeometry();
            const auto hostPos = e.getEventRelativeTo (&owner).position;
            const float lx = (hostPos.x - bg.ox) / std::max (0.1f, bg.sx);
            const float ly = 78.0f + (hostPos.y - bg.oy) / std::max (0.1f, bg.sy);

            const auto posL = MrDoublerView::voiceLogicalPosition (owner.cachedParams[dsp::mrDoubler::timeLIndex],
                                                                   owner.cachedParams[dsp::mrDoubler::detuneLIndex]);
            const auto posR = MrDoublerView::voiceLogicalPosition (owner.cachedParams[dsp::mrDoubler::timeRIndex],
                                                                   owner.cachedParams[dsp::mrDoubler::detuneRIndex]);
            const float dL = std::hypot (posL.x - lx, posL.y - ly);
            const float dR = std::hypot (posR.x - lx, posR.y - ly);

            // When points coincide (|dL - dR| <= 1 px), keep the currently selected voice on top.
            if (std::min (dL, dR) < 20.0f && std::abs (dL - dR) > 1.0f)
                owner.setSelectedVoice (dL < dR ? 0 : 1);

            dragStartHostPos = hostPos;
            owner.beginGraphDrag (owner.selectedVoice());
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown())
                return;

            const auto bg = owner.computeBodyGeometry();
            const auto hostPos = e.getEventRelativeTo (&owner).position;
            const float dxLogical = (hostPos.x - dragStartHostPos.x) / std::max (0.1f, bg.sx);
            const float dyLogical = (dragStartHostPos.y - hostPos.y) / std::max (0.1f, bg.sy); // Up increases cents

            if (! owner.graphDragMoved && std::hypot (dxLogical, dyLogical) < 2.0f)
                return;

            const float fine = e.mods.isShiftDown() ? 8.0f : 1.0f;
            const float dTimeMs = dxLogical * (35.0f / 270.0f) / fine;
            const float dDetuneCt = dyLogical * (35.0f / 47.0f) / fine;
            owner.updateGraphDragDelta (dTimeMs, dDetuneCt);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            owner.endGraphDrag();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            owner.endGraphDrag();
            owner.openDualVoiceEditor (owner.selectedVoice(), *this);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const int v = owner.selectedVoice();
            const int timeIdx = (v == 0) ? dsp::mrDoubler::timeLIndex : dsp::mrDoubler::timeRIndex;
            const int detIdx  = (v == 0) ? dsp::mrDoubler::detuneLIndex : dsp::mrDoubler::detuneRIndex;

            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.openDualVoiceEditor (v, *this);
                return true;
            }
            const auto ch = k.getTextCharacter();
            if (ch == 'l' || ch == 'L')
            {
                owner.setSelectedVoice (0);
                return true;
            }
            if (ch == 'r' || ch == 'R')
            {
                owner.setSelectedVoice (1);
                return true;
            }
            const float fineDiv = k.getModifiers().isShiftDown() ? 10.0f : 1.0f;
            if (k == juce::KeyPress::leftKey)
            {
                owner.nudgeParam (timeIdx, -0.5f / fineDiv);
                return true;
            }
            if (k == juce::KeyPress::rightKey)
            {
                owner.nudgeParam (timeIdx, 0.5f / fineDiv);
                return true;
            }
            if (k == juce::KeyPress::upKey)
            {
                owner.nudgeParam (detIdx, 1.0f / fineDiv);
                return true;
            }
            if (k == juce::KeyPress::downKey)
            {
                owner.nudgeParam (detIdx, -1.0f / fineDiv);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { owner.endGraphDrag(); repaint(); }

        MrDoublerView& owner;
        juce::Point<float> dragStartHostPos;
    };

    // Interactive horizontal drag & keyboard overlay over Wet HPF plot
    struct MrDoublerView::WetHpfPlot final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit WetHpfPlot (MrDoublerView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            setTitle ("Wet high-pass filter cutoff");
            setTooltip ("Drag horizontally to sweep Wet HPF (20 Hz = Off, up to 600 Hz). Shift for fine control, double-click to type.");
        }

        void paint (juce::Graphics& g) override
        {
            if (hasKeyboardFocus (true))
            {
                const float s = owner.currentScale();
                g.setColour (colour::accent);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.5f), std::clamp (6.0f * s, 3.0f, 10.0f), 1.5f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                if (owner.chrome != nullptr)
                    owner.chrome->showZoomMenu (e.getScreenPosition());
                return;
            }
            if (! e.mods.isLeftButtonDown())
                return;
            grabKeyboardFocus();
            dragStartX = e.position.x;
            dragStartHz = owner.cachedParams[dsp::mrDoubler::wetHpfIndex];
            moved = false;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown())
                return;
            const auto bg = owner.computeBodyGeometry();
            const float dxLogical = (e.position.x - dragStartX) / std::max (0.1f, bg.sx);
            if (! moved && std::abs (dxLogical) < 2.0f)
                return;
            if (! moved)
            {
                moved = true;
                owner.studio.checkpoint();
                owner.padGestureActive = true;
                owner.padGestureParam = dsp::mrDoubler::wetHpfIndex;
                owner.padGestureChannel = owner.channel();
                owner.studio.automationGesture (model::AutomationTarget::effectParam,
                                                owner.padGestureChannel, owner.effectId, "wetHpf", true);
            }
            const float fine = e.mods.isShiftDown() ? 8.0f : 1.0f;
            const float startLx = freqToHpfLogicalX (dragStartHz, owner.insertTelemetryAvailable);
            const float nextHz = hpfLogicalXToFreq (startLx + dxLogical / fine, owner.insertTelemetryAvailable);
            owner.writeParam (dsp::mrDoubler::wetHpfIndex, nextHz, false);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            finishGesture();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            finishGesture();
            owner.openSingleParamEditor (dsp::mrDoubler::wetHpfIndex, *this);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.openSingleParamEditor (dsp::mrDoubler::wetHpfIndex, *this);
                return true;
            }
            const float step = k.getModifiers().isShiftDown() ? 1.0f : 10.0f;
            if (k == juce::KeyPress::rightKey || k == juce::KeyPress::upKey)
            {
                owner.nudgeParam (dsp::mrDoubler::wetHpfIndex, step);
                return true;
            }
            if (k == juce::KeyPress::leftKey || k == juce::KeyPress::downKey)
            {
                owner.nudgeParam (dsp::mrDoubler::wetHpfIndex, -step);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.nudgeParam (dsp::mrDoubler::wetHpfIndex, -1000.0f);
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                owner.nudgeParam (dsp::mrDoubler::wetHpfIndex, 1000.0f);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { finishGesture(); repaint(); }

        void finishGesture()
        {
            if (owner.padGestureActive && owner.padGestureParam == dsp::mrDoubler::wetHpfIndex)
            {
                owner.studio.automationGesture (model::AutomationTarget::effectParam,
                                                owner.padGestureChannel, owner.effectId, "wetHpf", false);
                owner.padGestureActive = false;
                owner.padGestureParam = -1;
            }
            moved = false;
        }

        MrDoublerView& owner;
        float dragStartX = 0.0f;
        float dragStartHz = 180.0f;
        bool moved = false;
    };

    // =========================================================================
    // Static scale persistence & pure DSP / coordinate / formatting helpers
    // =========================================================================
    float MrDoublerView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrDoublerDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrDoublerView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrDoublerDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrDoublerView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrDoublerDefaultScale);
        props.saveIfNeeded();
    }

    double MrDoublerView::computeWetHpfMagnitudeDb (double freqHz, float cutoffHz, double sampleRate) noexcept
    {
        if (cutoffHz <= 20.5f)
            return 0.0;

        const double sr = (std::isfinite (sampleRate) && sampleRate >= 8000.0) ? sampleRate : 48000.0;
        const double fc = std::clamp (static_cast<double> (cutoffHz), 20.0, sr * 0.45);
        const double f  = std::clamp (freqHz, 1.0, sr * 0.49);

        // Exact native RBJ 2nd-order Butterworth high-pass (Q = 1 / sqrt(2)), matching MrDoubler.cpp
        const double wc = 2.0 * std::numbers::pi * fc / sr;
        const double cosWc = std::cos (wc);
        const double alpha = std::sin (wc) / (2.0 * 0.7071067811865476);
        const double a0 = 1.0 + alpha;
        const double b0 = (1.0 + cosWc) * 0.5 / a0;
        const double b1 = -(1.0 + cosWc) / a0;
        const double b2 = b0;
        const double a1 = -2.0 * cosWc / a0;
        const double a2 = (1.0 - alpha) / a0;

        const double w = 2.0 * std::numbers::pi * f / sr;
        const double cw = std::cos (w);
        const double sw = std::sin (w);
        const double c2 = std::cos (2.0 * w);
        const double s2 = std::sin (2.0 * w);

        const double nr = b0 + b1 * cw + b2 * c2;
        const double ni = -b1 * sw - b2 * s2;
        const double dr = 1.0 + a1 * cw + a2 * c2;
        const double di = -a1 * sw - a2 * s2;
        const double mag2 = (nr * nr + ni * ni) / std::max (1.0e-30, dr * dr + di * di);
        return 10.0 * std::log10 (std::max (1.0e-12, mag2));
    }

    juce::Point<float> MrDoublerView::voiceLogicalPosition (float timeMs, float detuneCents) noexcept
    {
        const float t = std::clamp (timeMs, 5.0f, 40.0f);
        const float d = std::clamp (detuneCents, -35.0f, 35.0f);
        return { 337.0f + 270.0f * (t - 5.0f) / 35.0f,
                 179.0f - 47.0f * d / 35.0f };
    }

    float MrDoublerView::stereoHalfAngleDeg (float width, bool monoOn) noexcept
    {
        if (monoOn)
            return 0.0f;
        return std::clamp (width, 0.0f, 2.0f) * 37.5f;
    }

    juce::String MrDoublerView::formatParamValue (int paramIndex, double value)
    {
        switch (paramIndex)
        {
            case dsp::mrDoubler::timeLIndex:
            case dsp::mrDoubler::timeRIndex:
            {
                const double rounded10 = std::round (value * 10.0) / 10.0;
                const int decimals = (std::abs (value - rounded10) > 0.005) ? 2 : 1;
                return juce::String (value, decimals) + " ms";
            }
            case dsp::mrDoubler::detuneLIndex:
            case dsp::mrDoubler::detuneRIndex:
            {
                const double clean = (std::abs (value) < 0.05) ? 0.0 : value;
                const double rounded1 = std::round (clean);
                const bool showFrac = std::abs (clean - rounded1) > 0.05;
                const juce::String sign = (clean > 0.0) ? "+" : "";
                return showFrac ? (sign + juce::String (clean, 1) + " ct")
                                : (sign + juce::String (juce::roundToInt (rounded1)) + " ct");
            }
            case dsp::mrDoubler::driftIndex:
            case dsp::mrDoubler::widthIndex:
            case dsp::mrDoubler::blendIndex:
            {
                const double pct = value * 100.0;
                const double rInt = std::round (pct);
                if (std::abs (pct - rInt) > 0.05)
                    return juce::String (pct, 1) + "%";
                return juce::String (juce::roundToInt (rInt)) + "%";
            }
            case dsp::mrDoubler::wetHpfIndex:
            {
                if (value <= 20.5)
                    return "Off";
                return juce::String (juce::roundToInt (value)) + " Hz";
            }
            case dsp::mrDoubler::monoCheckIndex:
                return value >= 0.5 ? "On" : "Off";
            default:
                return juce::String (value, 2);
        }
    }

    // =========================================================================
    // Semantic colour resolution (100% Look tokens, zero hardcoded hex)
    // =========================================================================
    juce::Colour MrDoublerView::leftVoiceColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return colour::band4.interpolatedWith (colour::band5, currentLook().dark ? 0.42f : 0.12f);
    }

    juce::Colour MrDoublerView::rightVoiceColour() const noexcept
    {
        return bypassed ? colour::textDim : colour::accent;
    }

    juce::Colour MrDoublerView::amberColour() const noexcept
    {
        return bypassed ? colour::textDim : colour::warning;
    }

    juce::Colour MrDoublerView::driftColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return colour::accent.interpolatedWith (colour::text, currentLook().dark ? 0.14f : 0.08f);
    }

    juce::Colour MrDoublerView::semanticColourForParam (int paramIndex) const noexcept
    {
        switch (paramIndex)
        {
            case dsp::mrDoubler::timeLIndex:
            case dsp::mrDoubler::detuneLIndex:
            case dsp::mrDoubler::widthIndex:
                return leftVoiceColour();
            case dsp::mrDoubler::timeRIndex:
            case dsp::mrDoubler::detuneRIndex:
            case dsp::mrDoubler::blendIndex:
                return rightVoiceColour();
            case dsp::mrDoubler::driftIndex:
                return driftColour();
            case dsp::mrDoubler::wetHpfIndex:
            case dsp::mrDoubler::monoCheckIndex:
                return amberColour();
            default:
                return rightVoiceColour();
        }
    }

    juce::Colour MrDoublerView::cardHairlineColour() const noexcept
    {
        return colour::raised.interpolatedWith (colour::text, 0.19f);
    }

    juce::Colour MrDoublerView::controlStrokeColour() const noexcept
    {
        return colour::raised.interpolatedWith (colour::text, 0.27f);
    }

    // =========================================================================
    // Construction / Destruction
    // =========================================================================
    MrDoublerView::MrDoublerView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        knobLnf = std::make_unique<KnobLookAndFeel> (*this);

        // Add all body & footer child components at z-index 0 BEFORE attaching PluginChrome,
        // so PluginChrome's ControlsDrawer always remains cleanly on top when opened.
        auto addBodyChild = [this] (juce::Component& c)
        {
            addChildComponent (c, 0);
            c.setVisible (true);
        };

        monoCheckBtn = std::make_unique<MonoCheckButton> (*this);
        monoCheckBtn->onClick = [this] { toggleMonoCheck(); };
        addBodyChild (*monoCheckBtn);

        selectLBtn = std::make_unique<VoiceSelectButton> (*this, 0);
        selectLBtn->onClick = [this] { setSelectedVoice (0); };
        addBodyChild (*selectLBtn);

        selectRBtn = std::make_unique<VoiceSelectButton> (*this, 1);
        selectRBtn->onClick = [this] { setSelectedVoice (1); };
        addBodyChild (*selectRBtn);

        stereoFieldPad = std::make_unique<StereoFieldPad> (*this);
        addBodyChild (*stereoFieldPad);

        timeDetunePlane = std::make_unique<TimeDetunePlane> (*this);
        addBodyChild (*timeDetunePlane);

        wetHpfPlot = std::make_unique<WetHpfPlot> (*this);
        addBodyChild (*wetHpfPlot);

        helpBtn = std::make_unique<HelpPillButton> (*this);
        helpBtn->onClick = [this] { showHelp(); };
        addBodyChild (*helpBtn);

        const std::array<const char*, numKnobs> tooltips {{
            "Voice L micro-delay (5.0 to 40.0 ms). Drag vertically, Shift for fine, double-click to reset.",
            "Voice L pitch detune (-35 to +35 ct). Drag vertically, Shift for fine, double-click to reset.",
            "Voice R micro-delay (5.0 to 40.0 ms). Drag vertically, Shift for fine, double-click to reset.",
            "Voice R pitch detune (-35 to +35 ct). Drag vertically, Shift for fine, double-click to reset.",
            "Slow deterministic organic delay and pitch drift (0% to 100%).",
            "Wet-only 2nd-order Butterworth high-pass filter (20 Hz = Off, up to 600 Hz). Dry stays unfiltered.",
            "Wet-only mid/side stereo width (0% mono wet pair to 200% wide).",
            "Dry/Wet blend (0% exact dry identity to 100% wet-only return)."
        }};

        knobs[dsp::mrDoubler::wetHpfIndex].setSkewFactorFromMidPoint (std::sqrt (20.0 * 600.0));

        for (int i = 0; i < numKnobs; ++i)
        {
            auto& k = knobs[static_cast<size_t> (i)];
            k.setLookAndFeel (knobLnf.get());
            k.setRotaryParameters (kKnobStartRad, kKnobEndRad, true);
            k.setTitle (kKnobLabels[static_cast<size_t> (i)]);
            k.setTooltip (tooltips[static_cast<size_t> (i)]);
            k.getProperties().set ("doublerParamIdx", i);
            wireKnob (k, i);
            addBodyChild (k);

            auto rb = std::make_unique<ReadoutButton> (*this, i);
            rb->onClick = [this, i] { openSingleParamEditor (i, *readouts[static_cast<size_t> (i)]); };
            addBodyChild (*rb);
            readouts[static_cast<size_t> (i)] = std::move (rb);
        }

        // Attach shared PluginChrome LAST so header/footer controls and ControlsDrawer sit cleanly above body controls
        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrDoubler, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float next) { MrDoublerView::saveDefaultScale (next); };
        chrome->onResetDefaultScale = [] { MrDoublerView::resetDefaultScale(); };
        chrome->attachToHost();

        studio.addListener (this);
        refresh();
        lastTimerMs = juce::Time::getMillisecondCounterHiRes();
        if (isVisible())
            startTimerHz (30);
    }

    MrDoublerView::~MrDoublerView()
    {
        stopTimer();
        endGraphDrag();
        if (stereoFieldPad != nullptr)
            stereoFieldPad->finishGesture();
        if (wetHpfPlot != nullptr)
            wetHpfPlot->finishGesture();
        dismissInlineEditors();
        studio.removeListener (this);
        for (auto& k : knobs)
            k.setLookAndFeel (nullptr);
    }

    // =========================================================================
    // Studio access & parameter mutations
    // =========================================================================
    model::Effect* MrDoublerView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    const model::Effect* MrDoublerView::effect() const
    {
        return studio.project().findEffect (effectId);
    }

    int MrDoublerView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    double MrDoublerView::hostSampleRate() const noexcept
    {
        const double sr = studio.player().sampleRateInUse();
        return (std::isfinite (sr) && sr >= 8000.0) ? sr : 48000.0;
    }

    float MrDoublerView::readParam (int paramIndex) const
    {
        const size_t idx = static_cast<size_t> (std::clamp (paramIndex, 0, numParams - 1));
        if (const auto* e = effect())
            if (const auto it = e->params.find (kParamIds[idx]); it != e->params.end())
                return it->second;
        return kParamDefaults[idx];
    }

    void MrDoublerView::writeParam (int paramIndex, float value, bool checkpoint)
    {
        const size_t idx = static_cast<size_t> (std::clamp (paramIndex, 0, numParams - 1));
        const float clamped = std::clamp (value, kParamMin[idx], kParamMax[idx]);
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            e->params[kParamIds[idx]] = clamped;
            cachedParams[idx] = clamped;
            if (paramIndex < numKnobs && ! knobs[idx].isMouseButtonDown())
                knobs[idx].setValue (clamped, juce::dontSendNotification);
            if (paramIndex == dsp::mrDoubler::monoCheckIndex && monoCheckBtn != nullptr)
                monoCheckBtn->setToggleState (clamped >= 0.5f, juce::dontSendNotification);
            studio.changed();
        }
        repaint();
    }

    void MrDoublerView::writeVoicePair (int voiceIndex, float timeMs, float detuneCt, bool checkpoint)
    {
        const int timeIdx = (voiceIndex == 0) ? dsp::mrDoubler::timeLIndex : dsp::mrDoubler::timeRIndex;
        const int detIdx  = (voiceIndex == 0) ? dsp::mrDoubler::detuneLIndex : dsp::mrDoubler::detuneRIndex;
        const float clampedTime = std::clamp (timeMs, 5.0f, 40.0f);
        const float clampedDet  = std::clamp (detuneCt, -35.0f, 35.0f);

        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            e->params[kParamIds[static_cast<size_t> (timeIdx)]] = clampedTime;
            e->params[kParamIds[static_cast<size_t> (detIdx)]]  = clampedDet;
            cachedParams[static_cast<size_t> (timeIdx)] = clampedTime;
            cachedParams[static_cast<size_t> (detIdx)]  = clampedDet;
            knobs[static_cast<size_t> (timeIdx)].setValue (clampedTime, juce::dontSendNotification);
            knobs[static_cast<size_t> (detIdx)].setValue (clampedDet, juce::dontSendNotification);
            studio.changed();
        }
        repaint();
    }

    void MrDoublerView::nudgeParam (int paramIndex, float delta)
    {
        const size_t idx = static_cast<size_t> (std::clamp (paramIndex, 0, numParams - 1));
        const float cur = cachedParams[idx];
        const float next = std::clamp (cur + delta, kParamMin[idx], kParamMax[idx]);
        if (std::abs (next - cur) < 1.0e-6f)
            return;
        const int ch = channel();
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, kParamIds[idx], true);
        writeParam (paramIndex, next, false);
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, kParamIds[idx], false);
    }

    void MrDoublerView::wireKnob (ui::Knob& knob, int paramIndex)
    {
        const char* paramId = kParamIds[static_cast<size_t> (paramIndex)];
        knob.onDragStart = [this, paramId]
        {
            dismissInlineEditors();
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        knob.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        knob.onValueChange = [this, &knob, paramIndex]
        {
            writeParam (paramIndex, static_cast<float> (knob.getValue()), false);
        };
    }

    // =========================================================================
    // 2D Time x Detune drag gesture lifecycle (1 checkpoint, paired 2-ID gestures)
    // =========================================================================
    void MrDoublerView::beginGraphDrag (int voiceIndex)
    {
        endGraphDrag();
        dismissInlineEditors();
        graphDragVoice = (voiceIndex == 0) ? 0 : 1;
        setSelectedVoice (graphDragVoice);
        const int timeIdx = (graphDragVoice == 0) ? dsp::mrDoubler::timeLIndex : dsp::mrDoubler::timeRIndex;
        const int detIdx  = (graphDragVoice == 0) ? dsp::mrDoubler::detuneLIndex : dsp::mrDoubler::detuneRIndex;
        graphDragStartTime = cachedParams[static_cast<size_t> (timeIdx)];
        graphDragStartDetune = cachedParams[static_cast<size_t> (detIdx)];
        graphDragMoved = false;
        graphGestureActive = false;
    }

    void MrDoublerView::updateGraphDragDelta (float deltaTimeMs, float deltaDetuneCt)
    {
        if (! graphDragMoved)
        {
            graphDragMoved = true;
            const int timeIdx = (graphDragVoice == 0) ? dsp::mrDoubler::timeLIndex : dsp::mrDoubler::timeRIndex;
            const int detIdx  = (graphDragVoice == 0) ? dsp::mrDoubler::detuneLIndex : dsp::mrDoubler::detuneRIndex;
            graphGestureChannel = channel();
            graphGestureTimeId = kParamIds[static_cast<size_t> (timeIdx)];
            graphGestureDetuneId = kParamIds[static_cast<size_t> (detIdx)];

            // Single undo checkpoint + paired automation gestures for both edited parameter IDs
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, graphGestureChannel, effectId, graphGestureTimeId, true);
            studio.automationGesture (model::AutomationTarget::effectParam, graphGestureChannel, effectId, graphGestureDetuneId, true);
            graphGestureActive = true;
        }

        const float nextTime = std::clamp (graphDragStartTime + deltaTimeMs, 5.0f, 40.0f);
        const float nextDet  = std::clamp (graphDragStartDetune + deltaDetuneCt, -35.0f, 35.0f);
        writeVoicePair (graphDragVoice, nextTime, nextDet, false);
    }

    void MrDoublerView::endGraphDrag()
    {
        if (graphGestureActive)
        {
            studio.automationGesture (model::AutomationTarget::effectParam, graphGestureChannel, effectId, graphGestureTimeId, false);
            studio.automationGesture (model::AutomationTarget::effectParam, graphGestureChannel, effectId, graphGestureDetuneId, false);
            graphGestureActive = false;
        }
        graphDragMoved = false;
    }

    // =========================================================================
    // Public interactive actions & verification hooks
    // =========================================================================
    void MrDoublerView::setSelectedVoice (int voiceIndex)
    {
        const int clamped = (voiceIndex == 0) ? 0 : 1;
        if (selectedVoiceIndex == clamped)
            return;
        selectedVoiceIndex = clamped;
        if (selectLBtn != nullptr)
            selectLBtn->repaint();
        if (selectRBtn != nullptr)
            selectRBtn->repaint();
        repaint();
    }

    void MrDoublerView::setInsertTelemetry (float peakL, float peakR)
    {
        const bool layoutChanged = ! insertTelemetryAvailable;
        insertTelemetryAvailable = true;
        insertPeakL = std::isfinite (peakL) ? std::max (0.0f, peakL) : 0.0f;
        insertPeakR = std::isfinite (peakR) ? std::max (0.0f, peakR) : 0.0f;
        if (layoutChanged)
        {
            cachedBgW = 0;
            resized();
        }
        repaint();
    }

    void MrDoublerView::clearInsertTelemetry()
    {
        if (! insertTelemetryAvailable)
            return;
        insertTelemetryAvailable = false;
        insertPeakL = 0.0f;
        insertPeakR = 0.0f;
        cachedBgW = 0;
        resized();
        repaint();
    }

    void MrDoublerView::setReducedMotionOverride (std::optional<bool> state)
    {
        reducedMotionOverride = state;
        repaint();
    }

    bool MrDoublerView::isReducedMotionActive() const noexcept
    {
        if (reducedMotionOverride.has_value())
            return *reducedMotionOverride;
        return setup::reducedMotionEnabled();
    }

    bool MrDoublerView::commitValueText (int paramIndex, const juce::String& text)
    {
        if (paramIndex < 0 || paramIndex >= numParams)
            return false;
        const auto parsed = parseParamText (paramIndex, text);
        if (! parsed.has_value())
            return false;

        const size_t idx = static_cast<size_t> (paramIndex);
        const int ch = channel();
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, kParamIds[idx], true);
        writeParam (paramIndex, *parsed, false);
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, kParamIds[idx], false);
        return true;
    }

    void MrDoublerView::toggleMonoCheck()
    {
        dismissInlineEditors();
        const float next = (cachedParams[dsp::mrDoubler::monoCheckIndex] >= 0.5f) ? 0.0f : 1.0f;
        const int ch = channel();
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, "monoCheck", true);
        writeParam (dsp::mrDoubler::monoCheckIndex, next, false);
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, "monoCheck", false);
    }

    void MrDoublerView::showHelp()
    {
        if (helpWindow() != nullptr)
        {
            helpWindow()->toFront (true);
            return;
        }
        const auto* guide = guides::find ("mr-doubler");
        if (guide == nullptr)
        {
            studio.setMessage ("Mr Doubler: the help guide is not available in this build.");
            return;
        }
        auto content = std::make_unique<HelpContent> (*guide);
        const auto area = activeMonitorArea (this);
        content->setSize (std::max (320, std::min (680, area.getWidth() - 80)),
                          std::max (240, std::min (600, area.getHeight() - 120)));

        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Mr Doubler - Guide & Controls";
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        helpWindow() = launchDialogOnActiveMonitor (o, this);
    }

    std::unique_ptr<juce::Component> MrDoublerView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-doubler");
        if (guide == nullptr)
            return nullptr;
        auto content = std::make_unique<HelpContent> (*guide);
        content->setSize (std::max (240, width), std::max (180, height));
        return content;
    }

    void MrDoublerView::selectBank (int bankIndex)
    {
        if (chrome != nullptr)
            chrome->selectBank (bankIndex);
    }

    void MrDoublerView::copyActiveBankToOther()
    {
        if (chrome != nullptr)
            chrome->copyActiveBankToOther();
    }

    void MrDoublerView::restoreActiveBankToPreset()
    {
        if (chrome != nullptr)
            chrome->restoreActiveBankToPreset();
    }

    int MrDoublerView::activeBankIndex() const noexcept
    {
        return chrome != nullptr ? chrome->activeBankIndex() : 0;
    }

    void MrDoublerView::setControlsDrawerOpen (bool open)
    {
        if (open)
            dismissInlineEditors();
        if (chrome != nullptr)
            chrome->setControlsDrawerOpen (open);
    }

    bool MrDoublerView::isControlsDrawerOpen() const noexcept
    {
        return chrome != nullptr && chrome->isControlsDrawerOpen();
    }

    int MrDoublerView::controlsDrawerParamCount() const noexcept
    {
        return chrome != nullptr ? chrome->controlsDrawerParamCount() : numParams;
    }

    juce::String MrDoublerView::currentPresetLabel() const
    {
        return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default");
    }

    // =========================================================================
    // Direct numeric entry (inline readout editor + dual-voice CallOutBox)
    // =========================================================================
    void MrDoublerView::dismissInlineEditors()
    {
        if (inlineEditor != nullptr)
        {
            removeChildComponent (inlineEditor.get());
            inlineEditor.reset();
        }
        inlineEditorParam = -1;
    }

    void MrDoublerView::openSingleParamEditor (int paramIndex, juce::Component& target)
    {
        if (paramIndex < 0 || paramIndex >= numKnobs)
            return;
        dismissInlineEditors();

        auto ed = std::make_unique<juce::TextEditor>();
        const float s = currentScale();
        ed->setFont (monoFont (std::clamp (13.0f * s, 9.5f, 20.0f)));
        ed->setJustification (juce::Justification::centred);
        ed->setSelectAllWhenFocused (true);

        const float val = cachedParams[static_cast<size_t> (paramIndex)];
        if (isPercentParam (paramIndex))
            ed->setText (juce::String (val * 100.0f, 1), false);
        else if (paramIndex == dsp::mrDoubler::wetHpfIndex && val <= 20.5f)
            ed->setText ("20", false);
        else
            ed->setText (juce::String (val, (paramIndex == dsp::mrDoubler::timeLIndex || paramIndex == dsp::mrDoubler::timeRIndex) ? 2 : 1), false);

        const auto bounds = (paramIndex < numKnobs && readouts[static_cast<size_t> (paramIndex)] != nullptr)
                                ? readouts[static_cast<size_t> (paramIndex)]->getBounds()
                                : target.getBounds().withSizeKeepingCentre (juce::roundToInt (94.0f * s), juce::roundToInt (29.0f * s));
        ed->setBounds (bounds);

        inlineEditorParam = paramIndex;
        auto* rawEd = ed.get();
        ed->onReturnKey = [this, rawEd, paramIndex]
        {
            const auto txt = rawEd->getText();
            dismissInlineEditors();
            (void) commitValueText (paramIndex, txt);
        };
        ed->onEscapeKey = [this] { dismissInlineEditors(); };
        ed->onFocusLost = [this, rawEd, paramIndex]
        {
            if (inlineEditor.get() == rawEd)
            {
                const auto txt = rawEd->getText();
                dismissInlineEditors();
                (void) commitValueText (paramIndex, txt);
            }
        };

        // Keep inline editor visible over readouts while still below PluginChrome's ControlsDrawer
        addAndMakeVisible (*ed);
        ed->toBehind (readouts[0].get()); // harmless anchor; bring just above readout
        ed->setAlwaysOnTop (false);
        ed->toFront (true);
        if (isControlsDrawerOpen())
            setControlsDrawerOpen (false);

        inlineEditor = std::move (ed);
        inlineEditor->grabKeyboardFocus();
        inlineEditor->selectAll();
    }

    void MrDoublerView::openDualVoiceEditor (int voiceIndex, juce::Component& target)
    {
        dismissInlineEditors();
        const int v = (voiceIndex == 0) ? 0 : 1;
        const int timeIdx = (v == 0) ? dsp::mrDoubler::timeLIndex : dsp::mrDoubler::timeRIndex;
        const int detIdx  = (v == 0) ? dsp::mrDoubler::detuneLIndex : dsp::mrDoubler::detuneRIndex;

        struct DualVoiceCallout final : public juce::Component
        {
            DualVoiceCallout (MrDoublerView& o, int voice, float curTime, float curDet)
                : owner (o), voiceIdx (voice)
            {
                heading.setText (voice == 0 ? "Left Voice" : "Right Voice", juce::dontSendNotification);
                heading.setFont (font (14.0f, Weight::semibold));
                heading.setColour (juce::Label::textColourId, colour::text);
                addAndMakeVisible (heading);

                timeLbl.setText ("Time (5 - 40 ms)", juce::dontSendNotification);
                timeLbl.setFont (font (11.5f, Weight::medium));
                timeLbl.setColour (juce::Label::textColourId, colour::textDim);
                addAndMakeVisible (timeLbl);

                timeEd.setFont (monoFont (12.5f));
                timeEd.setText (juce::String (curTime, 2), false);
                timeEd.onReturnKey = [this] { commitAndClose(); };
                timeEd.onEscapeKey = [this] { closeSelf(); };
                addAndMakeVisible (timeEd);

                detLbl.setText ("Detune (-35 to +35 ct)", juce::dontSendNotification);
                detLbl.setFont (font (11.5f, Weight::medium));
                detLbl.setColour (juce::Label::textColourId, colour::textDim);
                addAndMakeVisible (detLbl);

                detEd.setFont (monoFont (12.5f));
                detEd.setText (juce::String (curDet, 1), false);
                detEd.onReturnKey = [this] { commitAndClose(); };
                detEd.onEscapeKey = [this] { closeSelf(); };
                addAndMakeVisible (detEd);

                applyBtn.setButtonText ("Apply");
                applyBtn.onClick = [this] { commitAndClose(); };
                addAndMakeVisible (applyBtn);

                setSize (224, 152);
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::panel);
            }

            void resized() override
            {
                auto area = getLocalBounds().reduced (12);
                heading.setBounds (area.removeFromTop (20));
                area.removeFromTop (6);
                timeLbl.setBounds (area.removeFromTop (16));
                timeEd.setBounds (area.removeFromTop (24));
                area.removeFromTop (6);
                detLbl.setBounds (area.removeFromTop (16));
                detEd.setBounds (area.removeFromTop (24));
                area.removeFromTop (8);
                applyBtn.setBounds (area.removeFromRight (76));
            }

            void commitAndClose()
            {
                const int tIdx = (voiceIdx == 0) ? dsp::mrDoubler::timeLIndex : dsp::mrDoubler::timeRIndex;
                const int dIdx = (voiceIdx == 0) ? dsp::mrDoubler::detuneLIndex : dsp::mrDoubler::detuneRIndex;
                const auto tVal = parseParamText (tIdx, timeEd.getText());
                const auto dVal = parseParamText (dIdx, detEd.getText());
                const float finalT = tVal.value_or (owner.cachedParams[static_cast<size_t> (tIdx)]);
                const float finalD = dVal.value_or (owner.cachedParams[static_cast<size_t> (dIdx)]);

                const int ch = owner.channel();
                owner.studio.checkpoint();
                owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId,
                                                kParamIds[static_cast<size_t> (tIdx)], true);
                owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId,
                                                kParamIds[static_cast<size_t> (dIdx)], true);
                owner.writeVoicePair (voiceIdx, finalT, finalD, false);
                owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId,
                                                kParamIds[static_cast<size_t> (tIdx)], false);
                owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId,
                                                kParamIds[static_cast<size_t> (dIdx)], false);
                closeSelf();
            }

            void closeSelf()
            {
                if (auto* cb = findParentComponentOfClass<juce::CallOutBox>())
                    cb->dismiss();
            }

            MrDoublerView& owner;
            int voiceIdx = 0;
            juce::Label heading, timeLbl, detLbl;
            juce::TextEditor timeEd, detEd;
            juce::TextButton applyBtn;
        };

        auto content = std::make_unique<DualVoiceCallout> (*this, v,
                                                           cachedParams[static_cast<size_t> (timeIdx)],
                                                           cachedParams[static_cast<size_t> (detIdx)]);
        juce::CallOutBox::launchAsynchronously (std::move (content), target.getScreenBounds(), nullptr);
    }

    // =========================================================================
    // Listeners, refresh, timer & visibility lifecycle
    // =========================================================================
    void MrDoublerView::projectChanged()
    {
        refresh();
    }

    void MrDoublerView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        bypassed = e->bypassed;
        if (chrome != nullptr)
            chrome->refreshFromModel();

        const int activeGraphTimeIdx = graphGestureActive
            ? ((graphDragVoice == 0) ? dsp::mrDoubler::timeLIndex : dsp::mrDoubler::timeRIndex)
            : -1;
        const int activeGraphDetIdx = graphGestureActive
            ? ((graphDragVoice == 0) ? dsp::mrDoubler::detuneLIndex : dsp::mrDoubler::detuneRIndex)
            : -1;

        for (int i = 0; i < numParams; ++i)
        {
            if (i == activeGraphTimeIdx || i == activeGraphDetIdx || (padGestureActive && i == padGestureParam))
                continue;
            const float v = readParam (i);
            cachedParams[static_cast<size_t> (i)] = v;
            if (i < numKnobs && ! knobs[static_cast<size_t> (i)].isMouseButtonDown())
                knobs[static_cast<size_t> (i)].setValue (v, juce::dontSendNotification);
        }

        if (monoCheckBtn != nullptr)
            monoCheckBtn->setToggleState (cachedParams[dsp::mrDoubler::monoCheckIndex] >= 0.5f, juce::dontSendNotification);

        repaint();
    }

    void MrDoublerView::timerCallback()
    {
        triggerTimerTickForTest();
    }

    void MrDoublerView::triggerTimerTickForTest()
    {
        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        if (levels.update (studio.player().builtInEffect (effectId), studio.player().sampleRateInUse())
            || (levels.hasBeenLive() && ! insertTelemetryAvailable))
            setInsertTelemetry (levels.outputPeak (0), levels.outputPeak (1));

        bool needsRepaint = doublesSpectrum.update (studio.player().builtInEffect (effectId), studio.player().sampleRateInUse());
        const int ch = channel();

        const int activeGraphTimeIdx = graphGestureActive
            ? ((graphDragVoice == 0) ? dsp::mrDoubler::timeLIndex : dsp::mrDoubler::timeRIndex)
            : -1;
        const int activeGraphDetIdx = graphGestureActive
            ? ((graphDragVoice == 0) ? dsp::mrDoubler::detuneLIndex : dsp::mrDoubler::detuneRIndex)
            : -1;

        if (ch >= 0)
        {
            for (int i = 0; i < numParams; ++i)
            {
                if (i == activeGraphTimeIdx || i == activeGraphDetIdx)
                    continue;
                if (padGestureActive && i == padGestureParam)
                    continue;
                if (i < numKnobs && knobs[static_cast<size_t> (i)].isMouseButtonDown())
                    continue;

                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, kParamIds[static_cast<size_t> (i)]))
                {
                    if (std::abs (cachedParams[static_cast<size_t> (i)] - *v) > 1.0e-4f)
                    {
                        cachedParams[static_cast<size_t> (i)] = *v;
                        if (i < numKnobs)
                            knobs[static_cast<size_t> (i)].setValue (*v, juce::dontSendNotification);
                        else if (monoCheckBtn != nullptr)
                            monoCheckBtn->setToggleState (*v >= 0.5f, juce::dontSendNotification);
                        needsRepaint = true;
                    }
                }
            }
        }

        // Advance illustrative drift ring only when visible, active, drift > 0, and reduced motion is off
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        const double dtSec = std::clamp ((nowMs - lastTimerMs) * 0.001, 0.0, 0.1);
        lastTimerMs = nowMs;

        const bool animateDrift = isVisible()
                               && ! bypassed
                               && cachedParams[dsp::mrDoubler::driftIndex] > 0.001f
                               && ! isReducedMotionActive();
        if (animateDrift && dtSec > 0.0)
        {
            driftPhaseSec += dtSec;
            if (driftPhaseSec > 1.0e5)
                driftPhaseSec = std::fmod (driftPhaseSec, 100.0);
            needsRepaint = true;
        }

        if (needsRepaint)
            repaint();
    }

    void MrDoublerView::visibilityChanged()
    {
        if (isVisible())
        {
            lastTimerMs = juce::Time::getMillisecondCounterHiRes();
            startTimerHz (30);
        }
        else
        {
            stopTimer();
            endGraphDrag();
            if (stereoFieldPad != nullptr)
                stereoFieldPad->finishGesture();
            if (wetHpfPlot != nullptr)
                wetHpfPlot->finishGesture();
            dismissInlineEditors();
        }
    }

    void MrDoublerView::lookAndFeelChanged()
    {
        for (auto& k : knobs)
            k.repaint();
        repaint();
    }

    void MrDoublerView::mouseDown (const juce::MouseEvent& e)
    {
        dismissInlineEditors();
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    bool MrDoublerView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::F1Key)
        {
            showHelp();
            return true;
        }
        return false;
    }

    // =========================================================================
    // Layout & static path caching
    // =========================================================================
    MrDoublerView::BodyGeometry MrDoublerView::computeBodyGeometry() const noexcept
    {
        const float cs = currentScale();
        const auto ca = chrome != nullptr
            ? chrome->contentArea (getLocalBounds(), cs)
            : juce::Rectangle<int> (12, 79, std::max (40, getWidth() - 24), std::max (40, getHeight() - 130));

        BodyGeometry g;
        g.sx = static_cast<float> (ca.getWidth()) / 936.0f;
        g.sy = static_cast<float> (ca.getHeight()) / 378.0f; // logical body y = 78..456 (378 px)
        g.ox = static_cast<float> (ca.getX()) - 12.0f * g.sx;
        g.oy = static_cast<float> (ca.getY());
        g.s  = std::min (g.sx, g.sy);
        return g;
    }

    void MrDoublerView::rebuildStaticPathCache (const BodyGeometry& bg)
    {
        if (cachedBgW == getWidth() && cachedBgH == getHeight() && cachedBgMeter == insertTelemetryAvailable)
            return;

        cachedBgW = getWidth();
        cachedBgH = getHeight();
        cachedBgMeter = insertTelemetryAvailable;

        // 1. Stereo field static semicircular guide (center at logical 150, 227)
        cachedStereoInnerArcs.clear();
        cachedStereoOuterArc.clear();
        cachedStereoInnerSpokes.clear();
        cachedStereoCenterSpoke.clear();
        cachedStereoMinorTicks.clear();
        cachedStereoMajorTicks.clear();

        const juce::Point<float> sc { bg.px (150.0f), bg.py (227.0f) };
        for (int j = 1; j <= 4; ++j)
        {
            const float rad = static_cast<float> (j * 24) * bg.s;
            auto& target = (j == 4) ? cachedStereoOuterArc : cachedStereoInnerArcs;
            target.addCentredArc (sc.x, sc.y, rad, rad, 0.0f, degToRad (-90.0f), degToRad (90.0f), true);
        }
        for (int deg = -90; deg <= 90; deg += 30)
        {
            const float rad = degToRad (static_cast<float> (deg));
            const auto p1 = polarPoint (sc, 3.0f * bg.s, rad);
            const auto p2 = polarPoint (sc, 96.0f * bg.s, rad);
            auto& target = (deg == 0) ? cachedStereoCenterSpoke : cachedStereoInnerSpokes;
            target.startNewSubPath (p1);
            target.lineTo (p2);
        }
        for (int deg = -90; deg <= 90; deg += 5)
        {
            const bool major = (deg % 15 == 0);
            const float rad = degToRad (static_cast<float> (deg));
            const auto p1 = polarPoint (sc, 96.0f * bg.s, rad);
            const auto p2 = polarPoint (sc, (major ? 101.0f : 98.0f) * bg.s, rad);
            auto& target = major ? cachedStereoMajorTicks : cachedStereoMinorTicks;
            target.startNewSubPath (p1);
            target.lineTo (p2);
        }

        // 2. Time x detune static grid (logical x = 337..607, y = 132..226)
        cachedMapGrid.clear();
        cachedMapZeroLine.clear();
        for (int j = 0; j <= 7; ++j)
        {
            const float lx = 337.0f + 270.0f * static_cast<float> (j) / 7.0f;
            cachedMapGrid.startNewSubPath (bg.px (lx), bg.py (132.0f));
            cachedMapGrid.lineTo (bg.px (lx), bg.py (226.0f));
        }
        for (int j = 0; j <= 4; ++j)
        {
            const float ly = 132.0f + 23.5f * static_cast<float> (j);
            auto& target = (j == 2) ? cachedMapZeroLine : cachedMapGrid;
            target.startNewSubPath (bg.px (337.0f), bg.py (ly));
            target.lineTo (bg.px (607.0f), bg.py (ly));
        }

        // 3. Wet HPF static log-frequency & dB grid
        cachedHpfMinorGrid.clear();
        cachedHpfMajorGrid.clear();
        cachedHpfZeroLine.clear();
        const float hpfRight = hpfPlotLeft() + hpfPlotWidth (insertTelemetryAvailable);
        for (int f : kHpfGridFreqs)
        {
            const float lx = freqToHpfLogicalX (static_cast<double> (f), insertTelemetryAvailable);
            auto& target = isMajorHpfFreq (f) ? cachedHpfMajorGrid : cachedHpfMinorGrid;
            target.startNewSubPath (bg.px (lx), bg.py (134.0f));
            target.lineTo (bg.px (lx), bg.py (226.0f));
        }
        for (int j = 0; j <= 3; ++j)
        {
            const float ly = 138.0f + 28.0f * static_cast<float> (j);
            auto& target = (j == 0) ? cachedHpfZeroLine : cachedHpfMajorGrid;
            target.startNewSubPath (bg.px (hpfPlotLeft()), bg.py (ly));
            target.lineTo (bg.px (hpfRight), bg.py (ly));
        }
    }

    void MrDoublerView::resized()
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->layout (getLocalBounds(), cs);

        const auto bg = computeBodyGeometry();
        rebuildStaticPathCache (bg);

        if (monoCheckBtn != nullptr)
            monoCheckBtn->setBounds (bg.rect (148.0f, 94.0f, 121.0f, 26.0f));
        if (selectLBtn != nullptr)
            selectLBtn->setBounds (bg.rect (531.0f, 94.0f, 36.0f, 25.0f));
        if (selectRBtn != nullptr)
            selectRBtn->setBounds (bg.rect (573.0f, 94.0f, 36.0f, 25.0f));

        if (stereoFieldPad != nullptr)
            stereoFieldPad->setBounds (bg.rect (36.0f, 122.0f, 228.0f, 132.0f));
        if (timeDetunePlane != nullptr)
            timeDetunePlane->setBounds (bg.rect (319.0f, 120.0f, 305.0f, 122.0f));
        if (wetHpfPlot != nullptr)
            wetHpfPlot->setBounds (bg.rect (673.0f, 121.0f, hpfPlotWidth (insertTelemetryAvailable) + 22.0f, 115.0f));

        // 8 knobs + editable recessed readouts
        const int boxPx = std::max (24, juce::roundToInt (kKnobBoxSide * bg.s));
        for (int i = 0; i < numKnobs; ++i)
        {
            const float cx = bg.px (kKnobCentersX[static_cast<size_t> (i)]);
            const float cy = bg.py (kKnobCenterY);
            knobs[static_cast<size_t> (i)].setBounds (juce::roundToInt (cx - boxPx * 0.5f),
                                                      juce::roundToInt (cy - boxPx * 0.5f),
                                                      boxPx, boxPx);
            if (readouts[static_cast<size_t> (i)] != nullptr)
                readouts[static_cast<size_t> (i)]->setBounds (bg.rect (kKnobCentersX[static_cast<size_t> (i)] - 47.0f,
                                                                       416.0f, 94.0f, 29.0f));
        }

        // Footer Help pill placed cleanly in the open footer gap left of PluginChrome's "Modulation" label
        if (helpBtn != nullptr)
        {
            const float sx = static_cast<float> (getWidth()) / static_cast<float> (baseWidth);
            const float sy = static_cast<float> (getHeight()) / static_cast<float> (baseHeight);
            const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * sy));
            const int footY = getHeight() - footH - std::max (2, juce::roundToInt (6.0f * sy));
            const int btnH = std::clamp (juce::roundToInt (26.0f * sy), 18, 30);
            const int btnY = footY + (footH - btnH) / 2;
            const int gripSz = std::clamp (juce::roundToInt (20.0f * sy), 14, 24);
            const int zoomW = std::clamp (juce::roundToInt (56.0f * sx), 42, 72);
            const int zoomX = getWidth() - std::max (8, juce::roundToInt (12.0f * sx)) - gripSz - zoomW - 8;
            const int famW = std::clamp (juce::roundToInt (78.0f * sx), 52, 104);
            const int famX = zoomX - famW - 6;
            const int helpW = std::clamp (juce::roundToInt (66.0f * sx), 48, 86);
            const int stateReserve = (cs < 0.70f) ? 8 : std::clamp (juce::roundToInt (104.0f * sx), 74, 130);
            const int helpX = std::max (juce::roundToInt (162.0f * sx), famX - stateReserve - helpW);
            helpBtn->setBounds (helpX, btnY, helpW, btnH);
        }

        if (inlineEditor != nullptr && inlineEditorParam >= 0 && inlineEditorParam < numKnobs
            && readouts[static_cast<size_t> (inlineEditorParam)] != nullptr)
        {
            inlineEditor->setBounds (readouts[static_cast<size_t> (inlineEditorParam)]->getBounds());
        }
    }

    // =========================================================================
    // Paint
    // =========================================================================
    void MrDoublerView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->paint (g, getLocalBounds(), cs, true);

        const auto bg = computeBodyGeometry();
        rebuildStaticPathCache (bg);

        const float s = bg.s;
        const bool compact = (cs < 0.70f);
        const bool dark = currentLook().dark;
        const juce::Colour leftCol = leftVoiceColour();
        const juce::Colour rightCol = rightVoiceColour();
        const juce::Colour goldCol = amberColour();
        const juce::Colour hairline = cardHairlineColour();
        const juce::Colour strokeCol = controlStrokeColour();

        const float timeL   = cachedParams[dsp::mrDoubler::timeLIndex];
        const float detL    = cachedParams[dsp::mrDoubler::detuneLIndex];
        const float timeR   = cachedParams[dsp::mrDoubler::timeRIndex];
        const float detR    = cachedParams[dsp::mrDoubler::detuneRIndex];
        const float drift   = cachedParams[dsp::mrDoubler::driftIndex];
        const float wetHpf  = cachedParams[dsp::mrDoubler::wetHpfIndex];
        const float width   = cachedParams[dsp::mrDoubler::widthIndex];
        const float blend   = cachedParams[dsp::mrDoubler::blendIndex];
        const bool  monoOn  = cachedParams[dsp::mrDoubler::monoCheckIndex] >= 0.5f;

        // ---------------------------------------------------------------------
        // 1. Upper Deck Outer Card (12, 78, 936, 195) + Inner Inset Well Cards
        // ---------------------------------------------------------------------
        {
            const auto outerR = bg.rectF (12.0f, 78.0f, 936.0f, 195.0f);
            const float outerRad = std::clamp (11.0f * s, 5.0f, 16.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (outerR, outerRad);
            g.setColour (hairline);
            g.drawRoundedRectangle (outerR.reduced (0.5f), outerRad, 1.0f);

            const float wellRad = std::clamp (7.0f * s, 3.5f, 11.0f);
            auto paintWell = [&] (float lx, float lw)
            {
                const auto wr = bg.rectF (lx, 87.0f, lw, 177.0f);
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (wr, wellRad);
                g.setColour (hairline);
                g.drawRoundedRectangle (wr.reduced (0.5f), wellRad, 1.0f);
            };
            paintWell (21.0f, 259.0f);
            paintWell (288.0f, 340.0f);
            paintWell (636.0f, hpfCardWidth (insertTelemetryAvailable));
            if (insertTelemetryAvailable)
                paintWell (873.0f, 66.0f);
        }

        const auto titleFont = font (std::clamp ((compact ? 14.5f : 14.0f) * s, 9.5f, 22.0f), Weight::semibold);
        const auto axisFont  = monoFont (std::clamp ((compact ? 11.8f : 11.4f) * s, 7.5f, 18.0f));

        // ---------------------------------------------------------------------
        // 2. Stereo Field (21, 87, 259, 177)
        // ---------------------------------------------------------------------
        {
            g.setColour (colour::text);
            g.setFont (titleFont);
            g.drawText ("Stereo field", bg.rect (35.0f, 94.0f, 112.0f, 24.0f), juce::Justification::centredLeft, false);

            const float strokeW = std::max (0.65f, 1.0f * s);
            g.setColour (hairline);
            g.strokePath (cachedStereoInnerArcs, juce::PathStrokeType (strokeW));
            g.strokePath (cachedStereoInnerSpokes, juce::PathStrokeType (strokeW));
            g.strokePath (cachedStereoMinorTicks, juce::PathStrokeType (std::max (0.55f, 0.9f * s)));

            g.setColour (strokeCol);
            g.strokePath (cachedStereoOuterArc, juce::PathStrokeType (strokeW));
            g.strokePath (cachedStereoCenterSpoke, juce::PathStrokeType (strokeW));

            g.setColour (colour::textDim);
            g.strokePath (cachedStereoMajorTicks, juce::PathStrokeType (std::max (0.6f, 0.9f * s)));

            const juce::Point<float> sc { bg.px (150.0f), bg.py (227.0f) };
            const float halfDeg = stereoHalfAngleDeg (width, monoOn);
            const float wedgeR = 78.0f * s;

            // Shaded wet spread wedge + dual-colour perimeter arc
            if (! monoOn && halfDeg > 0.05f && (blend > 0.0001f || bypassed))
            {
                const float radNeg = degToRad (-halfDeg);
                const float radPos = degToRad (halfDeg);
                juce::Path wedge;
                wedge.startNewSubPath (sc);
                wedge.addCentredArc (sc.x, sc.y, wedgeR, wedgeR, 0.0f, radNeg, radPos, false);
                wedge.closeSubPath();

                juce::ColourGradient wg (leftCol.withAlpha (dark ? 0.17f : 0.13f), sc.x, sc.y - wedgeR,
                                         rightCol.withAlpha (0.04f), sc.x, sc.y, false);
                g.setGradientFill (wg);
                g.fillPath (wedge);

                juce::Path arcL;
                arcL.addCentredArc (sc.x, sc.y, wedgeR, wedgeR, 0.0f, radNeg, 0.0f, true);
                g.setColour (leftCol);
                g.strokePath (arcL, juce::PathStrokeType (std::max (1.0f, 1.6f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

                juce::Path arcR;
                arcR.addCentredArc (sc.x, sc.y, wedgeR, wedgeR, 0.0f, 0.0f, radPos, true);
                g.setColour (rightCol);
                g.strokePath (arcR, juce::PathStrokeType (std::max (1.0f, 1.6f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Dry reference marker (visible unless active AND 100% wet)
            if (bypassed || blend < 0.9999f)
            {
                const auto pStart = polarPoint (sc, 5.0f * s, 0.0f);
                const auto pDry = polarPoint (sc, 88.0f * s, 0.0f);
                g.setColour (colour::text);
                g.drawLine (pStart.x, pStart.y, pDry.x, pDry.y, std::max (0.9f, 1.45f * s));

                const float haloR = 10.0f * s;
                g.setColour (colour::text.withAlpha (0.40f));
                g.drawEllipse (pDry.x - haloR, pDry.y - haloR, haloR * 2.0f, haloR * 2.0f, std::max (0.7f, 1.0f * s));

                const float dryR = 6.5f * s;
                g.setColour (colour::text);
                g.fillEllipse (pDry.x - dryR, pDry.y - dryR, dryR * 2.0f, dryR * 2.0f);
                g.setColour (colour::canvas);
                g.drawEllipse (pDry.x - dryR, pDry.y - dryR, dryR * 2.0f, dryR * 2.0f, std::max (1.0f, 2.0f * s));
            }

            // Wet L and R lettered markers (hidden when bypassed or at 0% Blend; stacked radially near center)
            if (! bypassed && blend > 0.0001f)
            {
                for (int j = 0; j < 2; ++j)
                {
                    const float theta = degToRad ((j == 0 ? -1.0f : 1.0f) * halfDeg);
                    const float markerRad = (halfDeg < 19.0f ? (j == 0 ? 59.0f : 31.0f) : 78.0f) * s;
                    const juce::Colour col = (j == 0) ? leftCol : rightCol;
                    const auto q = polarPoint (sc, markerRad, theta);
                    const auto p0 = polarPoint (sc, 5.0f * s, theta);

                    g.setColour (col);
                    g.drawLine (p0.x, p0.y, q.x, q.y, std::max (1.0f, 1.6f * s));

                    const float softR = 15.0f * s;
                    g.setColour (col.withAlpha (0.12f));
                    g.fillEllipse (q.x - softR, q.y - softR, softR * 2.0f, softR * 2.0f);

                    const float badgeR = 10.5f * s;
                    g.setColour (col);
                    g.fillEllipse (q.x - badgeR, q.y - badgeR, badgeR * 2.0f, badgeR * 2.0f);
                    g.setColour (colour::canvas);
                    g.drawEllipse (q.x - badgeR, q.y - badgeR, badgeR * 2.0f, badgeR * 2.0f, std::max (0.9f, 1.4f * s));

                    g.setColour (textOnColour (col));
                    g.setFont (font (std::clamp (12.0f * s, 8.0f, 20.0f), Weight::semibold));
                    g.drawText (j == 0 ? "L" : "R",
                                juce::Rectangle<float> (q.x - badgeR, q.y - badgeR, badgeR * 2.0f, badgeR * 2.0f),
                                juce::Justification::centred, false);
                }
            }

            // Center pivot dot
            const float pivR = 3.5f * s;
            g.setColour (colour::textDim);
            g.fillEllipse (sc.x - pivR, sc.y - pivR, pivR * 2.0f, pivR * 2.0f);

            // State caption at bottom of Stereo Field card
            const juce::String caption = bypassed ? "Bypassed"
                                       : monoOn ? "Mono output"
                                       : (blend <= 0.0001f) ? "Dry only"
                                       : ("Wet width  " + formatParamValue (dsp::mrDoubler::widthIndex, width));
            g.setColour ((monoOn && ! bypassed) ? goldCol : colour::text);
            g.setFont (font (std::clamp ((compact ? 14.0f : 12.9f) * s, 8.5f, 21.0f), Weight::semibold));
            g.drawFittedText (caption, bg.rect (28.0f, 236.0f, 245.0f, 22.0f), juce::Justification::centred, 1, 0.8f);
        }

        // ---------------------------------------------------------------------
        // 3. Time x Detune 2D Graph (288, 87, 340, 177)
        // ---------------------------------------------------------------------
        {
            g.setColour (colour::text);
            g.setFont (titleFont);
            g.drawText (juce::String ("Time ") + utf8Times() + " detune",
                        bg.rect (302.0f, 94.0f, 220.0f, 24.0f), juce::Justification::centredLeft, false);

            // Static grid & 0 ct horizontal reference line
            g.setColour (hairline);
            g.strokePath (cachedMapGrid, juce::PathStrokeType (std::max (0.6f, 0.85f * s)));
            g.setColour (strokeCol);
            g.strokePath (cachedMapZeroLine, juce::PathStrokeType (std::max (0.8f, 1.2f * s)));

            // Axis labels
            g.setColour (colour::textDim);
            g.setFont (axisFont);
            for (int j = 0; j <= 7; ++j)
            {
                if (j != 0 && (j % 2 == 0))
                    continue;
                const float lx = 337.0f + 270.0f * static_cast<float> (j) / 7.0f;
                const juce::String lbl = juce::String (5 + j * 5) + (j == 7 ? " ms" : "");
                if (j == 7)
                    g.drawText (lbl, bg.rect (lx - 44.0f, 238.0f, 46.0f, 18.0f), juce::Justification::centredRight, false);
                else
                    g.drawText (lbl, bg.rect (lx - 18.0f, 238.0f, 36.0f, 18.0f), juce::Justification::centred, false);
            }
            g.drawText ("+35", bg.rect (292.0f, 124.0f, 36.0f, 16.0f), juce::Justification::centredRight, false);
            g.drawText ("0",   bg.rect (292.0f, 171.0f, 36.0f, 16.0f), juce::Justification::centredRight, false);
            g.drawText ("-35", bg.rect (292.0f, 218.0f, 36.0f, 16.0f), juce::Justification::centredRight, false);
            g.drawText ("ct",  bg.rect (296.0f, 238.0f, 32.0f, 18.0f), juce::Justification::centred, false);

            const auto lp0 = voiceLogicalPosition (timeL, detL);
            const auto lp1 = voiceLogicalPosition (timeR, detR);
            const juce::Point<float> p0 { bg.px (lp0.x), bg.py (lp0.y) };
            const juce::Point<float> p1 { bg.px (lp1.x), bg.py (lp1.y) };
            const float logicalDist = std::hypot (lp1.x - lp0.x, lp1.y - lp0.y);

            // Dashed connector between L and R targets
            {
                const float connDash[] { 3.0f * s, 4.0f * s };
                g.setColour (colour::textDim);
                g.drawDashedLine ({ p0, p1 }, connDash, 2, std::max (0.7f, 1.0f * s));
            }

            // Draw unselected voice first, selected voice on top
            const std::array<int, 2> drawOrder {{ 1 - selectedVoiceIndex, selectedVoiceIndex }};
            const auto mapClip = bg.rectF (322.0f, 120.0f, 304.0f, 119.0f);
            const float dropDash[] { 2.0f * s, 3.0f * s };

            for (int j : drawOrder)
            {
                const bool isSel = (j == selectedVoiceIndex);
                const juce::Point<float> lp = (j == 0) ? lp0 : lp1;
                const juce::Point<float> pt = (j == 0) ? p0 : p1;
                const juce::Colour col = (j == 0) ? leftCol : rightCol;

                // Dashed drop-lines to X and Y axes
                g.setColour (col.withAlpha (0.45f));
                g.drawDashedLine ({ pt.x, bg.py (226.0f), pt.x, pt.y }, dropDash, 2, std::max (0.7f, 1.0f * s));
                g.drawDashedLine ({ bg.px (337.0f), pt.y, pt.x, pt.y }, dropDash, 2, std::max (0.7f, 1.0f * s));

                // When points overlap closely, show unselected voice as a clean small marker under selected badge
                if (logicalDist < 22.0f && ! isSel)
                {
                    const float smallR = 3.4f * s;
                    g.setColour (col);
                    g.fillEllipse (pt.x - smallR, pt.y - smallR, smallR * 2.0f, smallR * 2.0f);
                    g.setColour (colour::canvas);
                    g.drawEllipse (pt.x - smallR, pt.y - smallR, smallR * 2.0f, smallR * 2.0f, std::max (0.6f, 1.0f * s));
                    continue;
                }

                // Drift illustrative ring (suppressed at drift == 0, bypassed, or overlap; static when reduced motion)
                if (drift > 0.001f && ! bypassed && logicalDist >= 22.0f)
                {
                    juce::Graphics::ScopedSaveState clipState (g);
                    g.reduceClipRegion (mapClip.toNearestInt());
                    const double modVal = isReducedMotionActive() ? 0.0 : (driftLfoMod (j, driftPhaseSec) * static_cast<double> (drift));
                    const float dx = static_cast<float> (modVal * 16.97) * bg.sx;
                    const float dy = static_cast<float> (-modVal * 6.04) * bg.sy;
                    const float ringR = (isReducedMotionActive() ? (11.5f + 3.5f * drift) : 14.2f) * s;
                    g.setColour (col.withAlpha (0.65f));
                    g.drawEllipse (pt.x + dx - ringR, pt.y + dy - ringR, ringR * 2.0f, ringR * 2.0f, std::max (0.8f, 1.2f * s));
                }

                // Target glow halo + optional outer selection ring + solid lettered badge
                const float haloR = 16.0f * s;
                g.setColour (col.withAlpha (0.10f));
                g.fillEllipse (pt.x - haloR, pt.y - haloR, haloR * 2.0f, haloR * 2.0f);

                if (isSel)
                {
                    const float selR = 12.5f * s;
                    g.setColour (col);
                    g.drawEllipse (pt.x - selR, pt.y - selR, selR * 2.0f, selR * 2.0f, std::max (0.85f, 1.15f * s));
                }

                const float badgeR = 10.5f * s;
                g.setColour (col);
                g.fillEllipse (pt.x - badgeR, pt.y - badgeR, badgeR * 2.0f, badgeR * 2.0f);
                g.setColour (colour::canvas);
                g.drawEllipse (pt.x - badgeR, pt.y - badgeR, badgeR * 2.0f, badgeR * 2.0f, std::max (1.0f, 1.6f * s));

                g.setColour (textOnColour (col));
                g.setFont (font (std::clamp (12.8f * s, 8.0f, 20.0f), Weight::semibold));
                g.drawText (j == 0 ? "L" : "R",
                            juce::Rectangle<float> (pt.x - badgeR, pt.y - badgeR, badgeR * 2.0f, badgeR * 2.0f),
                            juce::Justification::centred, false);
                juce::ignoreUnused (lp);
            }
        }

        // ---------------------------------------------------------------------
        // 4. Wet HPF Plot (636, 87, 229 or 303, 177)
        // ---------------------------------------------------------------------
        {
            const float hpfW = hpfCardWidth (insertTelemetryAvailable);
            const float plotL = hpfPlotLeft();
            const float plotW = hpfPlotWidth (insertTelemetryAvailable);
            const float plotR = plotL + plotW;

            g.setColour (colour::text);
            g.setFont (titleFont);
            g.drawText ("Wet HPF", bg.rect (649.0f, 94.0f, 100.0f, 24.0f), juce::Justification::centredLeft, false);

            g.setColour (goldCol);
            g.setFont (monoFont (std::clamp ((compact ? 14.0f : 13.5f) * s, 9.0f, 21.0f)));
            g.drawText (formatParamValue (dsp::mrDoubler::wetHpfIndex, wetHpf),
                        bg.rect (636.0f + hpfW - 96.0f, 94.0f, 82.0f, 24.0f),
                        juce::Justification::centredRight, false);

            // Grid lines
            g.setColour (colour::canvas.interpolatedWith (colour::text, 0.07f));
            g.strokePath (cachedHpfMinorGrid, juce::PathStrokeType (std::max (0.6f, 0.9f * s)));
            g.setColour (hairline);
            g.strokePath (cachedHpfMajorGrid, juce::PathStrokeType (std::max (0.65f, 0.95f * s)));
            g.setColour (strokeCol);
            g.strokePath (cachedHpfZeroLine, juce::PathStrokeType (std::max (0.8f, 1.0f * s)));

            // Axis labels
            g.setColour (colour::textDim);
            g.setFont (axisFont);
            for (int f : { 20, 100, 500, 2000 })
            {
                const float lx = freqToHpfLogicalX (static_cast<double> (f), insertTelemetryAvailable);
                const juce::String lbl = (f == 2000) ? "2k" : juce::String (f);
                if (f == 2000)
                    g.drawText (lbl, bg.rect (lx - 30.0f, 238.0f, 32.0f, 18.0f), juce::Justification::centredRight, false);
                else
                    g.drawText (lbl, bg.rect (lx - 18.0f, 238.0f, 36.0f, 18.0f), juce::Justification::centred, false);
            }
            g.drawText ("0 dB", bg.rect (640.0f, 130.0f, 38.0f, 16.0f), juce::Justification::centredRight, false);
            g.drawText ("-8",   bg.rect (640.0f, 158.0f, 38.0f, 16.0f), juce::Justification::centredRight, false);
            g.drawText ("-16",  bg.rect (640.0f, 186.0f, 38.0f, 16.0f), juce::Justification::centredRight, false);
            g.drawText ("-24",  bg.rect (640.0f, 214.0f, 38.0f, 16.0f), juce::Justification::centredRight, false);
            g.drawText ("Hz",   bg.rect (642.0f, 238.0f, 32.0f, 18.0f), juce::Justification::centred, false);

            // Native 2nd-order Butterworth HPF magnitude curve (flat 0 dB when <= 20.5 Hz)
            const double sr = hostSampleRate();
            constexpr int kSteps = 160;
            juce::Path curve;
            for (int j = 0; j <= kSteps; ++j)
            {
                const double norm = static_cast<double> (j) / static_cast<double> (kSteps);
                const double freq = 20.0 * std::pow (10.0, 2.0 * norm);
                const double db = computeWetHpfMagnitudeDb (freq, wetHpf, sr);
                const float px = bg.px (plotL + static_cast<float> (norm) * plotW);
                const float py = bg.py (dbToHpfLogicalY (db));
                if (j == 0)
                    curve.startNewSubPath (px, py);
                else
                    curve.lineTo (px, py);
            }

            // The sound on its way to the doubles, after this filter (ADR-0209)
            if (! bypassed)
                doublesSpectrum.paint (g, juce::Rectangle<float>::leftTopRightBottom (bg.px (plotL), bg.py (132.0f), bg.px (plotR), bg.py (226.0f)),
                                       [&] (double hz) { return bg.px (plotL + static_cast<float> (std::log10 (hz / 20.0) / 2.0) * plotW); },
                                       colour::textDim, std::max (0.8f, 1.0f * s), true,
                                       [&] (double hz) { return computeWetHpfMagnitudeDb (hz, wetHpf, sr); });

            juce::Path fillPath (curve);
            fillPath.lineTo (bg.px (plotR), bg.py (226.0f));
            fillPath.lineTo (bg.px (plotL), bg.py (226.0f));
            fillPath.closeSubPath();

            juce::ColourGradient fillGrad (goldCol.withAlpha (dark ? 0.24f : 0.18f), bg.px (plotL), bg.py (138.0f),
                                           goldCol.withAlpha (0.025f), bg.px (plotL), bg.py (226.0f), false);
            g.setGradientFill (fillGrad);
            g.fillPath (fillPath);

            g.setColour (goldCol.withAlpha (dark ? 0.16f : 0.11f));
            g.strokePath (curve, juce::PathStrokeType (std::max (3.0f, 7.0f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (goldCol);
            g.strokePath (curve, juce::PathStrokeType (std::max (1.3f, 2.25f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // Cutoff handle at ~-3.01 dB when active, or 0 dB / 20 Hz when Off
            const float handleLx = freqToHpfLogicalX (static_cast<double> (wetHpf), insertTelemetryAvailable);
            const double handleDb = computeWetHpfMagnitudeDb (static_cast<double> (wetHpf), wetHpf, sr);
            const float hx = bg.px (handleLx);
            const float hy = bg.py (dbToHpfLogicalY (handleDb));

            const float cutDash[] { 3.0f * s, 4.0f * s };
            g.setColour (goldCol.withAlpha (0.56f));
            g.drawDashedLine ({ hx, hy, hx, bg.py (227.0f) }, cutDash, 2, std::max (0.8f, 1.3f * s));

            const float outerR = 7.8f * s;
            const float innerR = 3.7f * s;
            g.setColour (colour::canvas);
            g.fillEllipse (hx - outerR, hy - outerR, outerR * 2.0f, outerR * 2.0f);
            g.setColour (goldCol);
            g.drawEllipse (hx - outerR, hy - outerR, outerR * 2.0f, outerR * 2.0f, std::max (1.1f, 1.9f * s));
            g.fillEllipse (hx - innerR, hy - innerR, innerR * 2.0f, innerR * 2.0f);
        }

        // ---------------------------------------------------------------------
        // 5. Optional Stereo Output Peak Meter (873, 87, 66, 177)
        //    Only rendered when authoritative post-Blend/post-Mono insert peaks exist.
        // ---------------------------------------------------------------------
        if (insertTelemetryAvailable)
        {
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((compact ? 13.5f : 12.8f) * s, 8.5f, 20.0f), Weight::semibold));
            g.drawText ("OUT", bg.rect (875.0f, 94.0f, 62.0f, 24.0f), juce::Justification::centred, false);

            const std::array<float, 2> peaks {{ bypassed ? 0.0f : insertPeakL, bypassed ? 0.0f : insertPeakR }};
            const float topY = bg.py (122.0f);
            const float botY = bg.py (230.0f);
            const float barTotalH = botY - topY;

            juce::ColourGradient levelGrad (colour::danger, 0.0f, topY, leftCol, 0.0f, botY, false);
            levelGrad.addColour (0.12, goldCol);
            levelGrad.addColour (0.29, rightCol);

            for (int j = 0; j < 2; ++j)
            {
                const float lx = 885.0f + static_cast<float> (j) * 16.0f;
                const auto trackR = bg.rectF (lx, 122.0f, 11.0f, 108.0f);
                g.setColour (colour::panel);
                g.fillRoundedRectangle (trackR, std::max (1.0f, 2.0f * s));
                g.setColour (hairline);
                g.drawRoundedRectangle (trackR, std::max (1.0f, 2.0f * s), 0.9f);

                const float pk = peaks[static_cast<size_t> (j)];
                if (pk > 1.0e-6f)
                {
                    const float dbVal = 20.0f * std::log10 (pk);
                    const float norm = std::clamp ((dbVal + 48.0f) / 54.0f, 0.0f, 1.0f);
                    const float hPx = barTotalH * norm;
                    if (hPx > 0.5f)
                    {
                        g.setGradientFill (levelGrad);
                        g.fillRoundedRectangle (trackR.getX() + 0.5f, botY - hPx, trackR.getWidth() - 1.0f, hPx, std::max (0.5f, 1.0f * s));
                    }
                    if (pk >= 1.0f)
                    {
                        g.setColour (colour::danger);
                        g.fillRect (trackR.getX(), trackR.getY(), trackR.getWidth(), std::max (2.0f, 4.0f * bg.sy));
                    }
                }

                // Segmented 4-px dividers
                g.setColour (colour::canvas);
                for (int k = 1; k < 27; ++k)
                {
                    const float ySep = bg.py (122.0f + static_cast<float> (k * 4));
                    g.drawLine (trackR.getX(), ySep, trackR.getRight(), ySep, std::max (0.6f, 0.95f * s));
                }

                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (11.8f * s, 8.0f, 18.0f), Weight::semibold));
                g.drawText (j == 0 ? "L" : "R", bg.rect (lx - 2.0f, 236.0f, 15.0f, 18.0f), juce::Justification::centred, false);
            }

            // 0 dB tick + label
            g.setColour (colour::danger);
            g.drawLine (bg.px (915.0f), bg.py (134.0f), bg.px (919.0f), bg.py (134.0f), std::max (1.0f, 1.5f * s));
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (10.8f * s, 7.5f, 16.0f), Weight::medium));
            g.drawText ("0", bg.rect (922.0f, 126.0f, 14.0f, 16.0f), juce::Justification::centredLeft, false);
        }

        // ---------------------------------------------------------------------
        // 6. Lower Deck: 3 Grouped Knob Panels (Left Voice, Right Voice, Doubles)
        // ---------------------------------------------------------------------
        struct GroupDef { float x; float w; const char* title; juce::Colour col; };
        const std::array<GroupDef, 3> groups {{
            {  12.0f, 232.0f, "LEFT VOICE",  leftCol  },
            { 252.0f, 224.0f, "RIGHT VOICE", rightCol },
            { 484.0f, 464.0f, "DOUBLES",     goldCol  }
        }};

        const float cardRad = std::clamp (10.0f * s, 5.0f, 14.0f);
        for (const auto& grp : groups)
        {
            const auto gr = bg.rectF (grp.x, 282.0f, grp.w, 174.0f);
            juce::ColourGradient panelGrad (colour::raised.interpolatedWith (colour::text, dark ? 0.045f : 0.015f),
                                            gr.getX(), gr.getY(),
                                            colour::raised.interpolatedWith (colour::canvas, 0.12f),
                                            gr.getX(), gr.getBottom(), false);
            g.setGradientFill (panelGrad);
            g.fillRoundedRectangle (gr, cardRad);
            g.setColour (hairline);
            g.drawRoundedRectangle (gr.reduced (0.5f), cardRad, 1.0f);

            const float midX = grp.x + grp.w * 0.5f;
            const float ruleY = bg.py (301.0f);
            g.setColour (colour::raised.interpolatedWith (grp.col, 0.48f));
            g.drawLine (bg.px (grp.x + 14.0f), ruleY, bg.px (midX - 58.0f), ruleY, std::max (0.8f, 1.0f * s));
            g.drawLine (bg.px (midX + 58.0f), ruleY, bg.px (grp.x + grp.w - 14.0f), ruleY, std::max (0.8f, 1.0f * s));

            g.setColour (grp.col);
            g.setFont (font (std::clamp ((compact ? 13.0f : 12.2f) * s, 8.5f, 20.0f), Weight::semibold));
            g.drawText (grp.title, bg.rect (midX - 60.0f, 290.0f, 120.0f, 22.0f), juce::Justification::centred, false);
        }

        // Knob titles above each rotary
        g.setColour (colour::text);
        g.setFont (font (std::clamp ((compact ? 14.2f : 13.2f) * s, 8.5f, 21.0f), Weight::semibold));
        for (int i = 0; i < numKnobs; ++i)
        {
            const float cx = kKnobCentersX[static_cast<size_t> (i)];
            g.drawFittedText (kKnobLabels[static_cast<size_t> (i)],
                              bg.rect (cx - 48.0f, 310.0f, 96.0f, 20.0f),
                              juce::Justification::centred, 1, 0.8f);
        }

        // ---------------------------------------------------------------------
        // 7. Footer live output state readout (left of PluginChrome "Modulation")
        // ---------------------------------------------------------------------
        if (! compact && helpBtn != nullptr)
        {
            const float sx = static_cast<float> (getWidth()) / static_cast<float> (baseWidth);
            const float sy = static_cast<float> (getHeight()) / static_cast<float> (baseHeight);
            const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * sy));
            const int footY = getHeight() - footH - std::max (2, juce::roundToInt (6.0f * sy));
            const int gripSz = std::clamp (juce::roundToInt (20.0f * sy), 14, 24);
            const int zoomW = std::clamp (juce::roundToInt (56.0f * sx), 42, 72);
            const int zoomX = getWidth() - std::max (8, juce::roundToInt (12.0f * sx)) - gripSz - zoomW - 8;
            const int famW = std::clamp (juce::roundToInt (78.0f * sx), 52, 104);
            const int famX = zoomX - famW - 6;

            const int stateLeft = helpBtn->getRight() + 6;
            const int stateW = famX - stateLeft - 8;
            if (stateW > 36)
            {
                const juce::String stateText = bypassed ? "Bypassed"
                                             : monoOn ? "Mono Check on"
                                             : (blend >= 0.9999f) ? "Wet only"
                                             : (blend <= 0.0001f) ? "Dry only"
                                             : "Stereo";
                g.setColour ((monoOn && ! bypassed) ? goldCol : colour::textDim);
                g.setFont (font (std::clamp (12.0f * cs, 9.0f, 16.0f), Weight::semibold));
                g.drawFittedText (stateText, juce::Rectangle<int> (stateLeft, footY, stateW, footH),
                                  juce::Justification::centredRight, 1, 0.8f);
            }
        }
    }
}
