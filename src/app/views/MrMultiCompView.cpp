#include "MrMultiCompView.h"

#include "../SetupSettings.h"
#include "../ui/LookAndFeel.h"
#include "../ui/TablerIcons.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr float kKnobStartDeg = 221.0f; // -139 deg from 12 o'clock (278 deg sweep)
        constexpr float kKnobEndDeg   = 499.0f; // +139 deg from 12 o'clock
        constexpr float kMinPlotHz = 20.0f;
        constexpr float kMaxPlotHz = 20000.0f;
        constexpr float kPlotLeftX = 34.0f;
        constexpr float kPlotWidth = 638.0f; // 34..672

        constexpr std::array<const char*, 25> kParamIds {{
            "xoverLow", "xoverHigh",
            "b1Thresh", "b1Ratio", "b1Attack", "b1Release", "b1Makeup", "b1Solo", "b1On",
            "b2Thresh", "b2Ratio", "b2Attack", "b2Release", "b2Makeup", "b2Solo", "b2On",
            "b3Thresh", "b3Ratio", "b3Attack", "b3Release", "b3Makeup", "b3Solo", "b3On",
            "output", "mix"
        }};

        constexpr std::array<float, 25> kParamDefaults {{
            120.0f, 2500.0f,
            -20.0f, 3.0f, 20.0f, 140.0f, 0.0f, 0.0f, 1.0f,
            -18.0f, 2.5f, 12.0f, 100.0f, 0.0f, 0.0f, 1.0f,
            -22.0f, 2.0f,  5.0f,  80.0f, 0.0f, 0.0f, 1.0f,
            0.0f, 1.0f
        }};

        constexpr std::array<const char*, 3> kBandNames {{ "Low", "Mid", "High" }};
        constexpr std::array<float, 3> kCardX {{ 12.0f, 328.0f, 644.0f }};

        [[nodiscard]] juce::String utf8Minus()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92");
        }

        [[nodiscard]] juce::String utf8EnDash()
        {
            return juce::String::fromUTF8 ("\xE2\x80\x93");
        }

        [[nodiscard]] juce::String utf8Middot()
        {
            return juce::String::fromUTF8 ("\xC2\xB7");
        }

        [[nodiscard]] juce::Colour fieldSurface() noexcept
        {
            return colour::canvas;
        }

        [[nodiscard]] juce::Colour cardHairline() noexcept
        {
            return colour::raised.interpolatedWith (colour::text, 0.19f);
        }

        [[nodiscard]] juce::Colour controlStroke() noexcept
        {
            return colour::raised.interpolatedWith (colour::text, 0.27f);
        }

        [[nodiscard]] bool isToggleParam (int idx) noexcept
        {
            return idx == dsp::mrMultiComp::bandSoloIndex (0)
                || idx == dsp::mrMultiComp::bandOnIndex (0)
                || idx == dsp::mrMultiComp::bandSoloIndex (1)
                || idx == dsp::mrMultiComp::bandOnIndex (1)
                || idx == dsp::mrMultiComp::bandSoloIndex (2)
                || idx == dsp::mrMultiComp::bandOnIndex (2);
        }

        [[nodiscard]] bool isBipolarParam (int idx) noexcept
        {
            return idx == dsp::mrMultiComp::outputIndex
                || idx == dsp::mrMultiComp::bandMakeupIndex (0)
                || idx == dsp::mrMultiComp::bandMakeupIndex (1)
                || idx == dsp::mrMultiComp::bandMakeupIndex (2);
        }

        [[nodiscard]] int bandIndexForParam (int idx) noexcept
        {
            if (idx >= 2 && idx < 9)   return 0;
            if (idx >= 9 && idx < 16)  return 1;
            if (idx >= 16 && idx < 23) return 2;
            return -1;
        }

        [[nodiscard]] bool parseNumericInput (const juce::String& raw, int paramIdx, double& outVal)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            const bool isKhz = (paramIdx == dsp::mrMultiComp::xoverLowIndex || paramIdx == dsp::mrMultiComp::xoverHighIndex)
                            && (s.contains ("khz") || (s.endsWith ("k") && ! s.endsWith ("ok")));
            const bool isSeconds = (paramIdx == dsp::mrMultiComp::bandAttackIndex (0)
                                 || paramIdx == dsp::mrMultiComp::bandReleaseIndex (0)
                                 || paramIdx == dsp::mrMultiComp::bandAttackIndex (1)
                                 || paramIdx == dsp::mrMultiComp::bandReleaseIndex (1)
                                 || paramIdx == dsp::mrMultiComp::bandAttackIndex (2)
                                 || paramIdx == dsp::mrMultiComp::bandReleaseIndex (2))
                                && s.endsWith ("s") && ! s.endsWith ("ms");

            s = s.replace ("khz", "").replace ("hz", "").replace ("db", "")
                 .replace ("ms", "").replace (":1", "").replace ("%", "")
                 .replace ("+", "").trim();
            if (isKhz && s.endsWith ("k"))
                s = s.dropLastCharacters (1).trim();
            if (isSeconds && s.endsWith ("s"))
                s = s.dropLastCharacters (1).trim();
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

            if (isKhz)
                outVal = val * 1000.0;
            else if (isSeconds)
                outVal = val * 1000.0;
            else
                outVal = val;
            return true;
        }
    }

    // =========================================================================
    // Local v5.1 Knob LookAndFeel (scoped strictly to MrMultiCompView's 17 knobs)
    // =========================================================================
    struct MrMultiCompView::KnobLookAndFeel final : public juce::LookAndFeel_V4
    {
        explicit KnobLookAndFeel (MrMultiCompView& o) : owner (o) {}

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                               float startAngle, float endAngle, juce::Slider& s) override
        {
            const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
            const float side = std::min (bounds.getWidth(), bounds.getHeight());
            const float logicalArcR = static_cast<float> (s.getProperties().getWithDefault ("mcArcR", 24.0));
            const float logicalBox  = static_cast<float> (s.getProperties().getWithDefault ("mcBoxSide", 64.0));
            const float scale = side / std::max (1.0f, logicalBox);
            const float arcR = logicalArcR * scale;
            const auto centre = bounds.getCentre();
            const float angle = startAngle + pos * (endAngle - startAngle);
            const int paramIdx = static_cast<int> (s.getProperties().getWithDefault ("mcParamIndex", 0));

            const bool enabled = owner.isParamVisuallyEnabled (paramIdx);
            const auto activeCol = owner.semanticColourForParam (paramIdx);
            const auto& lk = currentLook();
            const bool compact = owner.currentScale() < 0.70f;

            const juce::Colour dialBase = colour::controlHover;
            const juce::Colour shade = colour::canvas;
            const juce::Colour ringBg = colour::raised.interpolatedWith (colour::text, 0.22f);
            const juce::Colour minorTickCol = colour::raised.interpolatedWith (colour::text, 0.34f);
            const juce::Colour majorTickCol = colour::textDim;

            // 1. Perimeter radial ticks (16 intervals at full size, 8 below 70%)
            const int steps = compact ? 8 : 16;
            for (int k = 0; k <= steps; ++k)
            {
                const bool major = compact || (k % 4 == 0);
                const float frac = static_cast<float> (k) / static_cast<float> (steps);
                const float ta = startAngle + frac * (endAngle - startAngle);
                const float rIn  = arcR + 4.8f * scale;
                const float rOut = arcR + (major ? 7.0f : 5.3f) * scale;
                g.setColour (major ? majorTickCol : minorTickCol);
                g.drawLine ({ centre.getPointOnCircumference (rIn, ta),
                              centre.getPointOnCircumference (rOut, ta) },
                            std::max (0.65f, (major ? 1.4f : 1.0f) * scale));
            }

            // 2. 278-degree track arc & value arc (bipolar from 0.0 for Output and Makeup)
            const float trackStroke = std::max (1.6f, 3.6f * scale);
            const float valueStroke = std::max (1.8f, 4.0f * scale);
            {
                juce::Path track;
                track.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
                g.setColour (ringBg);
                g.strokePath (track, juce::PathStrokeType (trackStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            float anchorAngle = startAngle;
            if (isBipolarParam (paramIdx))
            {
                const float zeroProp = static_cast<float> (s.valueToProportionOfLength (0.0));
                anchorAngle = startAngle + zeroProp * (endAngle - startAngle);
                // Center zero-detent tick
                const auto z0 = centre.getPointOnCircumference (arcR + 4.0f * scale, anchorAngle);
                const auto z1 = centre.getPointOnCircumference (arcR + 7.0f * scale, anchorAngle);
                g.setColour (activeCol);
                g.drawLine ({ z0, z1 }, std::max (1.2f, 2.0f * scale));
            }

            if (std::abs (angle - anchorAngle) > 0.01f)
            {
                juce::Path valArc;
                valArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f,
                                      std::min (anchorAngle, angle), std::max (anchorAngle, angle), true);
                g.setColour (activeCol);
                g.strokePath (valArc, juce::PathStrokeType (valueStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // 3. Cast shadow, alloy bezel, and radial dome matching SVG
            {
                const float shR = arcR * 0.97f;
                const auto shC = centre.translated (0.0f, 3.0f * scale);
                juce::ColourGradient shGrad (shade.withAlpha (lk.dark ? 0.85f : 0.25f), shC.x, shC.y,
                                             shade.withAlpha (0.0f), shC.x + shR, shC.y, true);
                g.setGradientFill (shGrad);
                g.fillEllipse (juce::Rectangle<float> (shR * 2.0f, shR * 2.0f).withCentre (shC));
            }
            {
                const float outerR = arcR * 0.91f;
                g.setColour (shade);
                g.fillEllipse (juce::Rectangle<float> (outerR * 2.0f, outerR * 2.0f).withCentre (centre));

                const float alloyR = arcR * 0.87f;
                juce::ColourGradient alloyGrad (dialBase.interpolatedWith (colour::text, 0.50f), centre.x, centre.y - alloyR,
                                                dialBase.interpolatedWith (colour::text, 0.30f), centre.x, centre.y + alloyR, false);
                alloyGrad.addColour (0.33, dialBase.interpolatedWith (colour::text, 0.20f));
                alloyGrad.addColour (0.67, shade);
                g.setGradientFill (alloyGrad);
                g.fillEllipse (juce::Rectangle<float> (alloyR * 2.0f, alloyR * 2.0f).withCentre (centre));

                const float midR = arcR * 0.82f;
                g.setColour (dialBase);
                g.fillEllipse (juce::Rectangle<float> (midR * 2.0f, midR * 2.0f).withCentre (centre));

                const float faceR = arcR * 0.77f;
                juce::ColourGradient faceGrad (dialBase.brighter (lk.dark ? 0.16f : 0.30f),
                                               centre.x - faceR * 0.08f, centre.y - faceR * 0.44f,
                                               dialBase.interpolatedWith (shade, lk.dark ? 0.45f : 0.18f),
                                               centre.x + faceR * 0.65f, centre.y + faceR * 0.70f, true);
                faceGrad.addColour (0.50, dialBase);
                g.setGradientFill (faceGrad);
                g.fillEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre));
                g.setColour (shade.withAlpha (0.85f));
                g.drawEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre), std::max (0.6f, 0.82f * scale));

                const float rimR = arcR * 0.73f;
                g.setColour (dialBase.interpolatedWith (colour::text, 0.16f));
                g.drawEllipse (juce::Rectangle<float> (rimR * 2.0f, rimR * 2.0f).withCentre (centre), std::max (0.5f, 0.85f * scale));

                if (! compact && arcR >= 14.0f)
                {
                    g.setColour (dialBase.interpolatedWith (colour::text, 0.14f).withAlpha (0.35f));
                    for (int j = 0; j < 7; ++j)
                    {
                        const float rr = arcR * (0.22f + static_cast<float> (j) * 0.065f);
                        g.drawEllipse (juce::Rectangle<float> (rr * 2.0f, rr * 2.0f).withCentre (centre), 0.30f * scale);
                    }
                }
            }

            // 4. High-contrast pointer line + value-arc endpoint dot
            {
                const auto p0 = centre.getPointOnCircumference (arcR * 0.24f, angle);
                const auto p1 = centre.getPointOnCircumference (arcR * 0.68f, angle);
                g.setColour (shade.withAlpha (0.90f));
                g.drawLine ({ p0, p1 }, std::max (1.8f, 4.1f * scale));
                g.setColour (enabled ? colour::text : colour::textDim);
                g.drawLine ({ p0, p1 }, std::max (1.2f, 2.9f * scale));

                const auto dotPt = centre.getPointOnCircumference (arcR, angle);
                const float dotR = std::max (1.8f, 3.25f * scale);
                g.setColour (activeCol);
                g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt));
                g.setColour (fieldSurface());
                g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt), std::max (0.65f, 1.15f * scale));
            }

            // 5. Keyboard focus ring
            if (s.hasKeyboardFocus (false))
            {
                const float focusR = arcR + 7.5f * scale;
                g.setColour (colour::accent);
                g.drawEllipse (juce::Rectangle<float> (focusR * 2.0f, focusR * 2.0f).withCentre (centre), std::max (1.3f, 1.7f * scale));
            }
        }

    private:
        MrMultiCompView& owner;
    };

    // =========================================================================
    // Accessible Inset Value Readout (click / Enter -> inline numeric entry)
    // =========================================================================
    struct MrMultiCompView::ValueReadout final : public juce::Component, public juce::SettableTooltipClient
    {
        ValueReadout (MrMultiCompView& o, int idx, float refW, float refH)
            : owner (o), paramIndex (idx), logicalW (refW), logicalH (refH)
        {
            const auto& sp = dsp::mrMultiComp::specs()[static_cast<size_t> (idx)];
            setWantsKeyboardFocus (true);
            setTitle (juce::String (sp.name) + " value");
            setTooltip (juce::String (sp.name) + " - click or press Enter to type a value (Escape cancels)");
            setMouseCursor (juce::MouseCursor::IBeamCursor);
        }

        void setDisplayText (const juce::String& t)
        {
            if (text != t)
            {
                text = t;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = std::min (r.getWidth() / logicalW, r.getHeight() / logicalH);
            const float rad = std::clamp (5.0f * s, 2.5f, 9.0f);
            const bool focused = hasKeyboardFocus (true) || (inlineEditor != nullptr && inlineEditor->isVisible());

            const juce::Colour bg = hovered ? fieldSurface().interpolatedWith (colour::controlHover, 0.30f) : fieldSurface();
            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (focused ? colour::accent : (hovered ? controlStroke() : cardHairline()));
            g.drawRoundedRectangle (r, rad, focused ? 1.5f : 1.0f);

            if (inlineEditor != nullptr && inlineEditor->isVisible())
                return;

            const bool isXover = (paramIndex == dsp::mrMultiComp::xoverLowIndex || paramIndex == dsp::mrMultiComp::xoverHighIndex);
            const bool enabled = owner.isParamVisuallyEnabled (paramIndex);
            const auto& lk = currentLook();

            juce::Colour ink = colour::text;
            if (isXover)
            {
                ink = owner.bypassed ? colour::textDim : colour::text;
            }
            else if (enabled)
            {
                const juce::Colour baseCol = owner.semanticColourForParam (paramIndex);
                ink = baseCol.interpolatedWith (colour::text, lk.dark ? 0.22f : 0.48f);
            }
            else
            {
                ink = colour::text.interpolatedWith (colour::textDim, 0.61f);
            }

            const bool compact = owner.currentScale() < 0.70f;
            const float baseFont = isXover ? (compact ? 14.2f : 13.0f) : (compact ? 13.6f : 12.6f);
            g.setColour (ink);
            g.setFont (monoFont (std::clamp (baseFont * s, 7.5f, 24.0f)));
            g.drawFittedText (text, getLocalBounds().reduced (std::max (2, juce::roundToInt (3.0f * s)), 0),
                              juce::Justification::centred, 1, 0.68f);
        }

        void resized() override
        {
            if (inlineEditor != nullptr)
                inlineEditor->setBounds (getLocalBounds().reduced (2, 1));
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent&) override
        {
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

            const float s = std::min (static_cast<float> (getWidth()) / logicalW,
                                      static_cast<float> (getHeight()) / logicalH);
            inlineEditor->setFont (monoFont (std::clamp (12.6f * s, 8.0f, 22.0f)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, fieldSurface());
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
            inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
            inlineEditor->setBounds (getLocalBounds().reduced (2, 1));

            const float cur = owner.currentParamValue (paramIndex);
            juce::String initial;
            if (paramIndex == dsp::mrMultiComp::mixIndex)
                initial = juce::String (juce::roundToInt (cur * 100.0f));
            else if (paramIndex == dsp::mrMultiComp::xoverLowIndex || paramIndex == dsp::mrMultiComp::xoverHighIndex)
                initial = juce::String (juce::roundToInt (cur));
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

    private:
        MrMultiCompView& owner;
        int paramIndex = 0;
        float logicalW = 90.0f;
        float logicalH = 20.0f;
        bool hovered = false;
        juce::String text;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // =========================================================================
    // Band Solo / On Toggle Button (exact v5.1 SVG styling + dot indicator)
    // =========================================================================
    struct MrMultiCompView::BandToggleButton final : public juce::Button
    {
        BandToggleButton (MrMultiCompView& o, int b, bool solo)
            : juce::Button (juce::String (kBandNames[static_cast<size_t> (b)]) + (solo ? " Solo" : " On")),
              owner (o), band (b), isSolo (solo)
        {
            setWantsKeyboardFocus (true);
            setClickingTogglesState (false);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (getName());
            setTooltip (solo ? ("Solo " + juce::String (kBandNames[static_cast<size_t> (b)]) + " band (additive)")
                             : ("Enable or bypass " + juce::String (kBandNames[static_cast<size_t> (b)]) + " compression and makeup"));
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float refW = isSolo ? 56.0f : 68.0f;
            const float s = std::min (r.getWidth() / refW, r.getHeight() / 28.0f);
            const float rad = std::clamp (6.0f * s, 3.0f, 11.0f);
            const bool active = getToggleState();
            const auto& lk = currentLook();
            const juce::Colour bandCol = owner.bandBaseColour (band);
            const juce::Colour bandText = owner.bandReadableColour (band);
            const bool focused = hasKeyboardFocus (false);

            const bool compact = owner.currentScale() < 0.70f;
            const float fontSz = std::clamp ((compact ? 14.0f : 12.5f) * s, 7.5f, 22.0f);

            if (isSolo)
            {
                const juce::Colour activeFill = lk.dark ? bandCol : bandText;
                const juce::Colour bg = active ? activeFill
                                               : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
                g.setColour (bg);
                g.fillRoundedRectangle (r, rad);
                g.setColour (focused ? colour::accent : (active ? bandCol : controlStroke()));
                g.drawRoundedRectangle (r, rad, focused ? 1.6f : 1.0f);

                g.setColour (active ? textOnColour (activeFill) : colour::text);
                g.setFont (font (fontSz, Weight::semibold));
                g.drawFittedText ("Solo", getLocalBounds().reduced (2, 0), juce::Justification::centred, 1, 0.72f);
            }
            else
            {
                const juce::Colour activeBg = colour::raised.interpolatedWith (bandCol, 0.15f);
                const juce::Colour bg = active ? (down ? activeBg.darker (0.08f) : activeBg)
                                               : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
                g.setColour (bg);
                g.fillRoundedRectangle (r, rad);
                g.setColour (focused ? colour::accent : (active ? bandCol : controlStroke()));
                g.drawRoundedRectangle (r, rad, focused ? 1.6f : 1.0f);

                // Leading circular status indicator dot (filled when On, hollow ring when Off)
                const float dotR = std::max (2.0f, 3.6f * s);
                const float dotCx = r.getX() + 13.0f * (r.getWidth() / 68.0f);
                const float dotCy = r.getCentreY();
                const auto dotRect = juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre ({ dotCx, dotCy });
                if (active)
                {
                    g.setColour (bandCol);
                    g.fillEllipse (dotRect);
                }
                g.setColour (active ? bandCol : colour::textDim);
                g.drawEllipse (dotRect, std::max (0.9f, 1.2f * s));

                const auto textRect = juce::Rectangle<float> (dotRect.getRight() + 3.0f * s, r.getY(),
                                                              std::max (8.0f, r.getRight() - dotRect.getRight() - 5.0f * s),
                                                              r.getHeight());
                g.setColour (active ? bandText : colour::textDim);
                g.setFont (font (fontSz, Weight::semibold));
                g.drawFittedText (active ? "On" : "Off", textRect.toNearestInt(), juce::Justification::centred, 1, 0.72f);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                owner.toggleBandSwitch (band, isSolo);
                return true;
            }
            return false;
        }

    private:
        MrMultiCompView& owner;
        int band = 0;
        bool isSolo = false;
    };

    // =========================================================================
    // Draggable & Keyboard-Accessible Crossover Split Handle (32x63 logical hit area)
    // =========================================================================
    struct MrMultiCompView::SplitHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        SplitHandle (MrMultiCompView& o, int idx) : owner (o), splitIdx (idx)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            setTitle (idx == 0 ? "Low / Mid crossover" : "Mid / High crossover");
            setTooltip (idx == 0
                            ? "Drag horizontally to set Low/Mid crossover (40 Hz..1 kHz, Shift for precision, double-click resets to 120 Hz, Escape cancels)"
                            : "Drag horizontally to set Mid/High crossover (800 Hz..12 kHz, Shift for precision, double-click resets to 2.50 kHz, Escape cancels)");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float cx = r.getCentreX();
            const float sy = r.getHeight() / 63.0f;
            const float sx = r.getWidth() / 32.0f;
            const float s = std::min (sx, sy);

            // Vertical line from y=114..173 (relative to handle y=112..175 => 2..61)
            const juce::Colour lineCol = (hovered || dragging || hasKeyboardFocus (false)) ? colour::accent : colour::text;
            g.setColour (lineCol);
            g.drawLine (cx, 2.0f * sy, cx, 61.0f * sy, std::max (1.1f, 1.35f * s));

            // Pill grip thumb (18x24 logical, centered at y=144 => relative y=20..44)
            const float thumbW = std::max (8.0f, 18.0f * sx);
            const float thumbH = std::max (12.0f, 24.0f * sy);
            const auto thumb = juce::Rectangle<float> (cx - thumbW * 0.5f, 20.0f * sy, thumbW, thumbH);
            const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);

            g.setColour (colour::text);
            g.fillRoundedRectangle (thumb, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : fieldSurface());
            g.drawRoundedRectangle (thumb, rad, std::max (1.0f, (hasKeyboardFocus (false) ? 1.8f : 1.2f) * s));

            // Two vertical grip lines inside thumb (x +/- 2, y = 28..36 relative)
            g.setColour (fieldSurface());
            const float dx = std::max (1.2f, 2.0f * sx);
            const float gy0 = 28.0f * sy;
            const float gy1 = 36.0f * sy;
            const float gw = std::max (1.0f, 1.5f * s);
            g.drawLine (cx - dx, gy0, cx - dx, gy1, gw);
            g.drawLine (cx + dx, gy0, cx + dx, gy1, gw);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override
        {
            if (dragging)
            {
                dragging = false;
                owner.endSplitDrag (false);
            }
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.openReadoutEditor (splitIdx);
                return;
            }
            grabKeyboardFocus();
            dragging = true;
            dragStartScreenX = e.getScreenX();
            dragStartLogicalX = freqToLogicalX (splitIdx == 0 ? owner.xoverLowHz : owner.xoverHighHz);
            owner.beginSplitDrag (splitIdx);
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const auto bg = owner.computeBodyGeom();
            const float rawDeltaPx = static_cast<float> (e.getScreenX() - dragStartScreenX);
            const float fineFactor = e.mods.isShiftDown() ? 0.125f : 1.0f;
            const float logicalDelta = (rawDeltaPx / std::max (0.1f, bg.sx)) * fineFactor;
            const float targetHz = logicalXToFreq (dragStartLogicalX + logicalDelta);
            owner.updateSplitDragHz (targetHz);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging)
            {
                dragging = false;
                owner.endSplitDrag (false);
                repaint();
            }
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            dragging = false;
            owner.resetSplitToDefault (splitIdx);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey && dragging)
            {
                dragging = false;
                owner.endSplitDrag (true);
                repaint();
                return true;
            }
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.openReadoutEditor (splitIdx);
                return true;
            }
            if (k == juce::KeyPress::leftKey || k == juce::KeyPress::downKey)
            {
                owner.stepParamByKey (splitIdx, -1, k.getModifiers().isShiftDown());
                return true;
            }
            if (k == juce::KeyPress::rightKey || k == juce::KeyPress::upKey)
            {
                owner.stepParamByKey (splitIdx, +1, k.getModifiers().isShiftDown());
                return true;
            }
            if (k == juce::KeyPress::pageDownKey)
            {
                owner.stepParamByKey (splitIdx, -10, k.getModifiers().isShiftDown());
                return true;
            }
            if (k == juce::KeyPress::pageUpKey)
            {
                owner.stepParamByKey (splitIdx, +10, k.getModifiers().isShiftDown());
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                const float lo = (splitIdx == 0) ? 40.0f : clampManualHighHz (800.0f, owner.xoverLowHz, owner.activeSampleRate());
                owner.commitParam (splitIdx, lo, true);
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                const float hi = (splitIdx == 0) ? clampManualLowHz (1000.0f, owner.xoverHighHz, owner.activeSampleRate())
                                                 : clampManualHighHz (12000.0f, owner.xoverLowHz, owner.activeSampleRate());
                owner.commitParam (splitIdx, hi, true);
                return true;
            }
            return false;
        }

    private:
        MrMultiCompView& owner;
        int splitIdx = 0;
        bool hovered = false;
        bool dragging = false;
        int dragStartScreenX = 0;
        float dragStartLogicalX = 0.0f;
    };

    // =========================================================================
    // Pure Static Math, Mapping & Formatting Helpers
    // =========================================================================
    float MrMultiCompView::freqToLogicalX (float hz) noexcept
    {
        const float clamped = std::clamp (std::isfinite (hz) ? hz : 120.0f, kMinPlotHz, kMaxPlotHz);
        const float norm = std::log10 (clamped / kMinPlotHz) / 3.0f; // log10(20000 / 20) == 3
        return kPlotLeftX + kPlotWidth * norm;
    }

    float MrMultiCompView::logicalXToFreq (float logicalX) noexcept
    {
        const float norm = std::clamp ((logicalX - kPlotLeftX) / kPlotWidth, 0.0f, 1.0f);
        return kMinPlotHz * std::pow (1000.0f, norm);
    }

    std::array<float, 3> MrMultiCompView::schematicBandWeights (float freqHz, float lowHz, float highHz) noexcept
    {
        const double f = std::max (1.0, static_cast<double> (freqHz));
        const double fL = std::max (20.0, static_cast<double> (lowHz));
        const double fH = std::max (fL * 1.05, static_cast<double> (highHz));
        const double rL = f / fL;
        const double rH = f / fH;
        const double low  = 1.0 / (1.0 + rL * rL * rL * rL);
        const double mid  = (1.0 - low) / (1.0 + rH * rH * rH * rH);
        const double high = std::max (0.0, 1.0 - low - mid);
        return { static_cast<float> (low), static_cast<float> (mid), static_cast<float> (high) };
    }

    float MrMultiCompView::clampManualLowHz (float candidateHz, float currentHighHz, double sampleRate) noexcept
    {
        const double sr = (std::isfinite (sampleRate) && sampleRate >= 8000.0) ? sampleRate : 48000.0;
        const double nyqCap = sr * 0.45;
        const double highMax = std::min (12000.0, nyqCap);
        const double safeHigh = std::clamp (static_cast<double> (currentHighHz), 800.0, highMax);
        const double maxLow = std::min ({ 1000.0, nyqCap * 0.5, safeHigh / 1.5 });
        const double v = std::isfinite (candidateHz) ? static_cast<double> (candidateHz) : 120.0;
        return static_cast<float> (std::clamp (v, 40.0, std::max (40.0, maxLow)));
    }

    float MrMultiCompView::clampManualHighHz (float candidateHz, float currentLowHz, double sampleRate) noexcept
    {
        const double sr = (std::isfinite (sampleRate) && sampleRate >= 8000.0) ? sampleRate : 48000.0;
        const double nyqCap = sr * 0.45;
        const double maxHigh = std::min (12000.0, nyqCap);
        const double safeLow = std::clamp (static_cast<double> (currentLowHz), 40.0, std::min (1000.0, nyqCap * 0.5));
        const double minHigh = std::min (maxHigh, std::max (800.0, safeLow * 1.5));
        const double v = std::isfinite (candidateHz) ? static_cast<double> (candidateHz) : 2500.0;
        return static_cast<float> (std::clamp (v, minHigh, maxHigh));
    }

    juce::String MrMultiCompView::formatHz (float hz)
    {
        const float safe = std::isfinite (hz) ? std::max (1.0f, hz) : 120.0f;
        if (safe < 999.5f)
            return juce::String (juce::roundToInt (safe)) + " Hz";
        const int rounded = juce::roundToInt (safe);
        const int decimals = (rounded % 10 == 0) ? 2 : 3;
        return juce::String (static_cast<double> (safe) * 0.001, decimals) + " kHz";
    }

    juce::String MrMultiCompView::formatGrReadout (float grDb, bool isBypassed, bool isBandOn)
    {
        if (isBypassed || ! isBandOn || ! std::isfinite (grDb) || grDb > -0.05f)
            return "0.0";
        return juce::String (grDb, 1);
    }

    float MrMultiCompView::grFillFraction (float grDb, bool isBypassed, bool isBandOn) noexcept
    {
        if (isBypassed || ! isBandOn || ! std::isfinite (grDb) || grDb >= 0.0f)
            return 0.0f;
        return std::clamp (-grDb / 18.0f, 0.0f, 1.0f);
    }

    juce::String MrMultiCompView::formatBandState (bool isBypassed, float mixVal, bool anySolo, bool bandSolo, bool bandOn)
    {
        if (isBypassed)
            return "Bypass";
        if (mixVal <= 0.0005f)
            return "Dry mix";
        if (anySolo && ! bandSolo)
            return "Out of solo";
        if (! bandOn)
            return "Dry band";
        if (bandSolo)
            return "Solo";
        return {};
    }

    // -------------------------------------------------------------------------
    float MrMultiCompView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrMultiCompDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrMultiCompView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrMultiCompDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrMultiCompView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrMultiCompDefaultScale);
        props.saveIfNeeded();
    }

    // =========================================================================
    // Constructor / Destructor
    // =========================================================================
    MrMultiCompView::MrMultiCompView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        knobLnf = std::make_unique<KnobLookAndFeel> (*this);

        // Crossover split handles & exact Hz readouts
        for (int i = 0; i < 2; ++i)
        {
            splitHandles[static_cast<size_t> (i)] = std::make_unique<SplitHandle> (*this, i);
            addAndMakeVisible (*splitHandles[static_cast<size_t> (i)]);

            readouts[static_cast<size_t> (i)] = std::make_unique<ValueReadout> (*this, i, 116.0f, 23.0f);
            addAndMakeVisible (*readouts[static_cast<size_t> (i)]);
        }

        // Global Output & Mix knobs + readouts
        outputKnob.setTitle ("Output");
        outputKnob.setTooltip ("Global wet-path output trim (-12 to +12 dB; double-click resets)");
        outputKnob.getProperties().set ("mcArcR", 24.0);
        outputKnob.getProperties().set ("mcBoxSide", 64.0);
        wireKnob (outputKnob, "output", dsp::mrMultiComp::outputIndex);

        mixKnob.setTitle ("Mix");
        mixKnob.setTooltip ("Parallel wet/dry blend (0% = exact dry, 100% = full wet)");
        mixKnob.getProperties().set ("mcArcR", 24.0);
        mixKnob.getProperties().set ("mcBoxSide", 64.0);
        wireKnob (mixKnob, "mix", dsp::mrMultiComp::mixIndex);

        readouts[dsp::mrMultiComp::outputIndex] = std::make_unique<ValueReadout> (*this, dsp::mrMultiComp::outputIndex, 90.0f, 20.0f);
        readouts[dsp::mrMultiComp::mixIndex]    = std::make_unique<ValueReadout> (*this, dsp::mrMultiComp::mixIndex,    90.0f, 20.0f);
        addAndMakeVisible (*readouts[dsp::mrMultiComp::outputIndex]);
        addAndMakeVisible (*readouts[dsp::mrMultiComp::mixIndex]);

        // Three band cards (Low / Mid / High)
        for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
        {
            const auto& col = (b == 0 ? colour::band3 : (b == 1 ? colour::band5 : colour::band6));
            auto& w = bands[static_cast<size_t> (b)];
            const juce::String bName (kBandNames[static_cast<size_t> (b)]);

            const int iThresh  = dsp::mrMultiComp::bandThreshIndex (b);
            const int iRatio   = dsp::mrMultiComp::bandRatioIndex (b);
            const int iAttack  = dsp::mrMultiComp::bandAttackIndex (b);
            const int iRelease = dsp::mrMultiComp::bandReleaseIndex (b);
            const int iMakeup  = dsp::mrMultiComp::bandMakeupIndex (b);

            w.thresh  = std::make_unique<ui::Knob> (-60.0,   0.0, kParamDefaults[static_cast<size_t> (iThresh)],  col);
            w.ratio   = std::make_unique<ui::Knob> (  1.0,  20.0, kParamDefaults[static_cast<size_t> (iRatio)],   col);
            w.attack  = std::make_unique<ui::Knob> (  0.5, 100.0, kParamDefaults[static_cast<size_t> (iAttack)],  col);
            w.release = std::make_unique<ui::Knob> ( 10.0, 1000.0, kParamDefaults[static_cast<size_t> (iRelease)], col);
            w.makeup  = std::make_unique<ui::Knob> (-12.0,  18.0, 0.0, col);

            w.ratio->setSkewFactorFromMidPoint (std::sqrt (1.0 * 20.0));
            w.attack->setSkewFactorFromMidPoint (std::sqrt (0.5 * 100.0));
            w.release->setSkewFactorFromMidPoint (std::sqrt (10.0 * 1000.0));

            w.thresh->setTitle  (bName + " threshold");
            w.ratio->setTitle   (bName + " ratio");
            w.attack->setTitle  (bName + " attack");
            w.release->setTitle (bName + " release");
            w.makeup->setTitle  (bName + " makeup");

            w.thresh->setTooltip  (bName + " band threshold (-60 to 0 dB; double-click resets)");
            w.ratio->setTooltip   (bName + " band ratio (1:1 to 20:1; double-click resets)");
            w.attack->setTooltip  (bName + " band attack (0.5 to 100 ms; double-click resets)");
            w.release->setTooltip (bName + " band release (10 to 1000 ms; double-click resets)");
            w.makeup->setTooltip  (bName + " band makeup gain (-12 to +18 dB; double-click resets)");

            w.thresh->getProperties().set  ("mcArcR", 25.0); w.thresh->getProperties().set  ("mcBoxSide", 66.0);
            w.ratio->getProperties().set   ("mcArcR", 25.0); w.ratio->getProperties().set   ("mcBoxSide", 66.0);
            w.attack->getProperties().set  ("mcArcR", 19.0); w.attack->getProperties().set  ("mcBoxSide", 54.0);
            w.release->getProperties().set ("mcArcR", 19.0); w.release->getProperties().set ("mcBoxSide", 54.0);
            w.makeup->getProperties().set  ("mcArcR", 19.0); w.makeup->getProperties().set  ("mcBoxSide", 54.0);

            wireKnob (*w.thresh,  kParamIds[static_cast<size_t> (iThresh)],  iThresh);
            wireKnob (*w.ratio,   kParamIds[static_cast<size_t> (iRatio)],   iRatio);
            wireKnob (*w.attack,  kParamIds[static_cast<size_t> (iAttack)],  iAttack);
            wireKnob (*w.release, kParamIds[static_cast<size_t> (iRelease)], iRelease);
            wireKnob (*w.makeup,  kParamIds[static_cast<size_t> (iMakeup)],  iMakeup);

            readouts[static_cast<size_t> (iThresh)]  = std::make_unique<ValueReadout> (*this, iThresh,  90.0f, 20.0f);
            readouts[static_cast<size_t> (iRatio)]   = std::make_unique<ValueReadout> (*this, iRatio,   90.0f, 20.0f);
            readouts[static_cast<size_t> (iAttack)]  = std::make_unique<ValueReadout> (*this, iAttack,  74.0f, 20.0f);
            readouts[static_cast<size_t> (iRelease)] = std::make_unique<ValueReadout> (*this, iRelease, 74.0f, 20.0f);
            readouts[static_cast<size_t> (iMakeup)]  = std::make_unique<ValueReadout> (*this, iMakeup,  74.0f, 20.0f);

            for (int idx : { iThresh, iRatio, iAttack, iRelease, iMakeup })
                addAndMakeVisible (*readouts[static_cast<size_t> (idx)]);

            w.solo = std::make_unique<BandToggleButton> (*this, b, true);
            w.solo->onClick = [this, b] { toggleBandSwitch (b, true); };
            addAndMakeVisible (*w.solo);

            w.on = std::make_unique<BandToggleButton> (*this, b, false);
            w.on->onClick = [this, b] { toggleBandSwitch (b, false); };
            addAndMakeVisible (*w.on);
        }

        // Logical keyboard traversal order: Crossovers -> Global -> Low -> Mid -> High
        int tabOrder = 1;
        splitHandles[0]->setExplicitFocusOrder (tabOrder++);
        readouts[0]->setExplicitFocusOrder (tabOrder++);
        splitHandles[1]->setExplicitFocusOrder (tabOrder++);
        readouts[1]->setExplicitFocusOrder (tabOrder++);
        outputKnob.setExplicitFocusOrder (tabOrder++);
        readouts[dsp::mrMultiComp::outputIndex]->setExplicitFocusOrder (tabOrder++);
        mixKnob.setExplicitFocusOrder (tabOrder++);
        readouts[dsp::mrMultiComp::mixIndex]->setExplicitFocusOrder (tabOrder++);
        for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
        {
            auto& w = bands[static_cast<size_t> (b)];
            w.solo->setExplicitFocusOrder (tabOrder++);
            w.on->setExplicitFocusOrder (tabOrder++);
            w.thresh->setExplicitFocusOrder (tabOrder++);
            readouts[static_cast<size_t> (dsp::mrMultiComp::bandThreshIndex (b))]->setExplicitFocusOrder (tabOrder++);
            w.ratio->setExplicitFocusOrder (tabOrder++);
            readouts[static_cast<size_t> (dsp::mrMultiComp::bandRatioIndex (b))]->setExplicitFocusOrder (tabOrder++);
            w.attack->setExplicitFocusOrder (tabOrder++);
            readouts[static_cast<size_t> (dsp::mrMultiComp::bandAttackIndex (b))]->setExplicitFocusOrder (tabOrder++);
            w.release->setExplicitFocusOrder (tabOrder++);
            readouts[static_cast<size_t> (dsp::mrMultiComp::bandReleaseIndex (b))]->setExplicitFocusOrder (tabOrder++);
            w.makeup->setExplicitFocusOrder (tabOrder++);
            readouts[static_cast<size_t> (dsp::mrMultiComp::bandMakeupIndex (b))]->setExplicitFocusOrder (tabOrder++);
        }

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrMultiComp, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float next) { MrMultiCompView::saveDefaultScale (next); };
        chrome->onResetDefaultScale = [] { MrMultiCompView::resetDefaultScale(); };
        chrome->attachToHost();

        syncKnobLookColours();
        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrMultiCompView::~MrMultiCompView()
    {
        stopTimer();
        studio.removeListener (this);
        outputKnob.setLookAndFeel (nullptr);
        mixKnob.setLookAndFeel (nullptr);
        for (auto& b : bands)
        {
            if (b.thresh)  b.thresh->setLookAndFeel (nullptr);
            if (b.ratio)   b.ratio->setLookAndFeel (nullptr);
            if (b.attack)  b.attack->setLookAndFeel (nullptr);
            if (b.release) b.release->setLookAndFeel (nullptr);
            if (b.makeup)  b.makeup->setLookAndFeel (nullptr);
        }
    }

    // =========================================================================
    // Test / Fixture & Inspection Helpers
    // =========================================================================
    void MrMultiCompView::setPreviewBandGr (std::array<float, dsp::mrMultiComp::numBands> grDb)
    {
        previewBandGr = grDb;
        for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
        {
            const auto bi = static_cast<size_t> (b);
            bandGr[bi] = (bypassed || ! bandOnState[bi]) ? 0.0f : grDb[bi];
        }
        repaint();
    }

    void MrMultiCompView::clearPreviewBandGr()
    {
        previewBandGr.reset();
        bandGr = { 0.0f, 0.0f, 0.0f };
        repaint();
    }

    void MrMultiCompView::setControlsDrawerOpen (bool open)
    {
        if (chrome != nullptr)
            chrome->setControlsDrawerOpen (open);
    }

    bool MrMultiCompView::isControlsDrawerOpen() const noexcept
    {
        return chrome != nullptr && chrome->isControlsDrawerOpen();
    }

    int MrMultiCompView::controlsDrawerParamCount() const noexcept
    {
        return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0;
    }

    juce::String MrMultiCompView::currentPresetLabel() const
    {
        return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default");
    }

    void MrMultiCompView::selectBank (int bankIndex)
    {
        if (chrome != nullptr)
            chrome->selectBank (bankIndex);
    }

    void MrMultiCompView::copyActiveBankToOther()
    {
        if (chrome != nullptr)
            chrome->copyActiveBankToOther();
    }

    void MrMultiCompView::restoreActiveBankToPreset()
    {
        if (chrome != nullptr)
            chrome->restoreActiveBankToPreset();
    }

    float MrMultiCompView::displayedBandGrDb (int band) const noexcept
    {
        if (band < 0 || band >= dsp::mrMultiComp::numBands)
            return 0.0f;
        const auto bi = static_cast<size_t> (band);
        if (bypassed || ! bandOnState[bi])
            return 0.0f;
        return bandGr[bi];
    }

    juce::String MrMultiCompView::bandStateText (int band) const
    {
        if (band < 0 || band >= dsp::mrMultiComp::numBands)
            return {};
        return formatBandState (bypassed, mixCached, anyBandSolo(), isBandSolo (band), isBandOn (band));
    }

    juce::Rectangle<int> MrMultiCompView::splitHandleBounds (int splitIdx) const noexcept
    {
        if (splitIdx < 0 || splitIdx >= 2 || splitHandles[static_cast<size_t> (splitIdx)] == nullptr)
            return {};
        return splitHandles[static_cast<size_t> (splitIdx)]->getBounds();
    }

    juce::Rectangle<int> MrMultiCompView::readoutBounds (int paramIdx) const noexcept
    {
        if (paramIdx < 0 || paramIdx >= 25 || readouts[static_cast<size_t> (paramIdx)] == nullptr)
            return {};
        return readouts[static_cast<size_t> (paramIdx)]->getBounds();
    }

    void MrMultiCompView::triggerTimerTickForTest()
    {
        timerCallback();
    }

    // =========================================================================
    // Semantic Colours, State & Model Plumbing
    // =========================================================================
    double MrMultiCompView::activeSampleRate() const noexcept
    {
        return 48000.0;
    }

    model::Effect* MrMultiCompView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    const model::Effect* MrMultiCompView::effect() const
    {
        return studio.project().findEffect (effectId);
    }

    int MrMultiCompView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrMultiCompView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    juce::Colour MrMultiCompView::bandBaseColour (int band) const noexcept
    {
        switch (band)
        {
            case 0:  return colour::band3;
            case 1:  return colour::band5;
            default: return colour::band6;
        }
    }

    juce::Colour MrMultiCompView::bandReadableColour (int band) const noexcept
    {
        const auto c = bandBaseColour (band);
        return c.interpolatedWith (colour::text, currentLook().dark ? 0.20f : 0.48f);
    }

    bool MrMultiCompView::isBandSolo (int band) const noexcept
    {
        return band >= 0 && band < dsp::mrMultiComp::numBands && bandSoloState[static_cast<size_t> (band)];
    }

    bool MrMultiCompView::isBandOn (int band) const noexcept
    {
        return band >= 0 && band < dsp::mrMultiComp::numBands && bandOnState[static_cast<size_t> (band)];
    }

    bool MrMultiCompView::anyBandSolo() const noexcept
    {
        return bandSoloState[0] || bandSoloState[1] || bandSoloState[2];
    }

    bool MrMultiCompView::isBandEnabled (int band) const noexcept
    {
        if (bypassed || mixCached <= 0.0005f)
            return false;
        const bool included = ! anyBandSolo() || isBandSolo (band);
        return included && isBandOn (band);
    }

    bool MrMultiCompView::isParamVisuallyEnabled (int paramIndex) const noexcept
    {
        if (bypassed)
            return false;
        if (paramIndex == dsp::mrMultiComp::outputIndex)
            return mixCached > 0.0005f;
        if (paramIndex == dsp::mrMultiComp::mixIndex
            || paramIndex == dsp::mrMultiComp::xoverLowIndex
            || paramIndex == dsp::mrMultiComp::xoverHighIndex)
            return true;
        const int b = bandIndexForParam (paramIndex);
        return b >= 0 ? isBandEnabled (b) : true;
    }

    juce::Colour MrMultiCompView::semanticColourForParam (int paramIndex) const noexcept
    {
        if (! isParamVisuallyEnabled (paramIndex))
            return colour::raised.interpolatedWith (colour::textDim, 0.69f);
        const int b = bandIndexForParam (paramIndex);
        if (b >= 0)
            return bandBaseColour (b);
        return colour::accent;
    }

    ui::Knob* MrMultiCompView::knobForParam (int paramIndex) noexcept
    {
        if (paramIndex == dsp::mrMultiComp::outputIndex) return &outputKnob;
        if (paramIndex == dsp::mrMultiComp::mixIndex)    return &mixKnob;
        const int b = bandIndexForParam (paramIndex);
        if (b < 0)
            return nullptr;
        auto& w = bands[static_cast<size_t> (b)];
        const int offset = paramIndex - dsp::mrMultiComp::bandThreshIndex (b);
        switch (offset)
        {
            case 0: return w.thresh.get();
            case 1: return w.ratio.get();
            case 2: return w.attack.get();
            case 3: return w.release.get();
            case 4: return w.makeup.get();
            default: return nullptr;
        }
    }

    const ui::Knob* MrMultiCompView::knobForParam (int paramIndex) const noexcept
    {
        return const_cast<MrMultiCompView*> (this)->knobForParam (paramIndex);
    }

    float MrMultiCompView::currentParamValue (int paramIndex) const noexcept
    {
        if (paramIndex == dsp::mrMultiComp::xoverLowIndex)  return xoverLowHz;
        if (paramIndex == dsp::mrMultiComp::xoverHighIndex) return xoverHighHz;
        if (const auto* k = knobForParam (paramIndex))
            return static_cast<float> (k->getValue());
        if (const auto* e = effect())
        {
            const auto it = e->params.find (kParamIds[static_cast<size_t> (paramIndex)]);
            if (it != e->params.end())
                return it->second;
        }
        return kParamDefaults[static_cast<size_t> (paramIndex)];
    }

    juce::String MrMultiCompView::formatParamReadout (int paramIndex) const
    {
        const float v = currentParamValue (paramIndex);
        if (paramIndex == dsp::mrMultiComp::xoverLowIndex || paramIndex == dsp::mrMultiComp::xoverHighIndex)
            return formatHz (v);
        if (paramIndex == dsp::mrMultiComp::mixIndex)
        {
            const double pct = std::clamp (static_cast<double> (v) * 100.0, 0.0, 100.0);
            const double rounded = std::round (pct * 10.0) * 0.1;
            const bool isInt = std::abs (rounded - std::round (rounded)) < 0.05;
            return juce::String (rounded, isInt ? 0 : 1) + "%";
        }
        if (paramIndex == dsp::mrMultiComp::outputIndex)
        {
            const double r = std::abs (v) < 0.05f ? 0.0 : static_cast<double> (v);
            return (r > 0.0 ? "+" : "") + juce::String (r, 1) + " dB";
        }
        const int b = bandIndexForParam (paramIndex);
        if (b >= 0)
        {
            const int offset = paramIndex - dsp::mrMultiComp::bandThreshIndex (b);
            if (offset == 0) // Threshold
            {
                const double r = std::abs (v) < 0.05f ? 0.0 : static_cast<double> (v);
                return juce::String (r, 1) + " dB";
            }
            if (offset == 1) // Ratio
                return juce::String (static_cast<double> (v), 1) + ":1";
            if (offset == 2 || offset == 3) // Attack / Release
            {
                const double rounded = std::round (static_cast<double> (v) * 10.0) * 0.1;
                const bool isInt = std::abs (rounded - std::round (rounded)) < 0.05;
                return juce::String (rounded, isInt ? 0 : 1) + " ms";
            }
            if (offset == 4) // Makeup
            {
                const double r = std::abs (v) < 0.05f ? 0.0 : static_cast<double> (v);
                return (r > 0.0 ? "+" : "") + juce::String (r, 1) + " dB";
            }
        }
        return {};
    }

    void MrMultiCompView::syncKnobLookColours()
    {
        for (int i = 0; i < 25; ++i)
        {
            if (auto* k = knobForParam (i))
            {
                k->setColour (juce::Slider::rotarySliderFillColourId, semanticColourForParam (i));
                k->repaint();
            }
        }
    }

    void MrMultiCompView::refreshReadouts()
    {
        for (int i = 0; i < 25; ++i)
            if (readouts[static_cast<size_t> (i)] != nullptr)
                readouts[static_cast<size_t> (i)]->setDisplayText (formatParamReadout (i));
    }

    void MrMultiCompView::openReadoutEditor (int paramIndex)
    {
        if (paramIndex >= 0 && paramIndex < 25 && readouts[static_cast<size_t> (paramIndex)] != nullptr)
            readouts[static_cast<size_t> (paramIndex)]->activateEditor();
    }

    void MrMultiCompView::wireKnob (ui::Knob& knob, const char* paramId, int paramIndex)
    {
        knob.getProperties().set ("mcParamIndex", paramIndex);
        knob.setLookAndFeel (knobLnf.get());
        knob.setRotaryParameters (juce::degreesToRadians (kKnobStartDeg),
                                  juce::degreesToRadians (kKnobEndDeg), true);

        knob.onDragStart = [this, paramId]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        knob.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        knob.onValueChange = [this, &knob, paramId, paramIndex]
        {
            const float v = static_cast<float> (knob.getValue());
            if (paramIndex == dsp::mrMultiComp::mixIndex)
                mixCached = v;
            edit ([paramId, v] (model::Effect& e) { e.params[paramId] = v; }, false);
            if (readouts[static_cast<size_t> (paramIndex)] != nullptr)
                readouts[static_cast<size_t> (paramIndex)]->setDisplayText (formatParamReadout (paramIndex));
            if (paramIndex == dsp::mrMultiComp::mixIndex)
                syncKnobLookColours();
            repaint();
        };
        addAndMakeVisible (knob);
    }

    void MrMultiCompView::commitParam (int paramIndex, float rawValue, bool withCheckpoint)
    {
        if (paramIndex < 0 || paramIndex >= 25)
            return;

        const auto& sp = dsp::mrMultiComp::specs()[static_cast<size_t> (paramIndex)];
        float clamped = std::clamp (rawValue, sp.min, sp.max);
        if (paramIndex == dsp::mrMultiComp::xoverLowIndex)
            clamped = clampManualLowHz (rawValue, xoverHighHz, activeSampleRate());
        else if (paramIndex == dsp::mrMultiComp::xoverHighIndex)
            clamped = clampManualHighHz (rawValue, xoverLowHz, activeSampleRate());

        const char* paramId = kParamIds[static_cast<size_t> (paramIndex)];
        const int ch = channel();
        if (withCheckpoint)
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, paramId, true);
        }

        if (paramIndex == dsp::mrMultiComp::xoverLowIndex)
        {
            xoverLowHz = clamped;
            invalidateCrossoverCache();
        }
        else if (paramIndex == dsp::mrMultiComp::xoverHighIndex)
        {
            xoverHighHz = clamped;
            invalidateCrossoverCache();
        }
        else if (auto* k = knobForParam (paramIndex))
        {
            k->setValue (static_cast<double> (clamped), juce::dontSendNotification);
            if (paramIndex == dsp::mrMultiComp::mixIndex)
                mixCached = clamped;
        }

        edit ([paramId, clamped] (model::Effect& e) { e.params[paramId] = clamped; }, false);

        if (withCheckpoint)
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, paramId, false);

        updateSplitHandleBounds();
        syncKnobLookColours();
        refreshReadouts();
        repaint();
    }

    bool MrMultiCompView::commitValueText (int paramIndex, const juce::String& text)
    {
        if (paramIndex < 0 || paramIndex >= 25)
            return false;

        if (isToggleParam (paramIndex))
        {
            const auto t = text.trim().toLowerCase();
            if (t == "on" || t == "1" || t == "true")
            {
                commitParam (paramIndex, 1.0f, true);
                return true;
            }
            if (t == "off" || t == "0" || t == "false")
            {
                commitParam (paramIndex, 0.0f, true);
                return true;
            }
            return false;
        }

        double parsed = 0.0;
        if (! parseNumericInput (text, paramIndex, parsed))
            return false;

        if (paramIndex == dsp::mrMultiComp::mixIndex)
        {
            const bool hasPercent = text.containsChar ('%');
            const double wet = (hasPercent || parsed > 1.0) ? (parsed * 0.01) : parsed;
            commitParam (paramIndex, static_cast<float> (wet), true);
            return true;
        }

        commitParam (paramIndex, static_cast<float> (parsed), true);
        return true;
    }

    void MrMultiCompView::stepParamByKey (int paramIndex, int dir, bool fine)
    {
        if (paramIndex < 0 || paramIndex >= 25 || isToggleParam (paramIndex))
            return;

        const float cur = currentParamValue (paramIndex);
        float step = 0.5f;
        if (paramIndex == dsp::mrMultiComp::xoverLowIndex)
            step = fine ? 1.0f : 5.0f;
        else if (paramIndex == dsp::mrMultiComp::xoverHighIndex)
            step = fine ? 1.0f : 50.0f;
        else if (paramIndex == dsp::mrMultiComp::mixIndex)
            step = fine ? 0.005f : 0.01f;
        else if (paramIndex == dsp::mrMultiComp::outputIndex)
            step = fine ? 0.1f : 0.5f;
        else
        {
            const int b = bandIndexForParam (paramIndex);
            const int offset = paramIndex - dsp::mrMultiComp::bandThreshIndex (b);
            if (offset == 0 || offset == 4)      step = fine ? 0.1f : 0.5f; // Thresh / Makeup
            else if (offset == 1)                step = fine ? 0.1f : 0.5f; // Ratio
            else if (offset == 2 || offset == 3) step = fine ? 0.1f : 1.0f; // Attack / Release
        }

        commitParam (paramIndex, cur + static_cast<float> (dir) * step, true);
    }

    void MrMultiCompView::beginSplitDrag (int splitIdx)
    {
        if (splitIdx < 0 || splitIdx >= 2 || dragXover >= 0)
            return;
        dragXover = splitIdx;
        dragStartHz = (splitIdx == 0) ? xoverLowHz : xoverHighHz;
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId,
                                  splitIdx == 0 ? "xoverLow" : "xoverHigh", true);
    }

    void MrMultiCompView::updateSplitDragHz (float candidateHz)
    {
        if (dragXover < 0 || dragXover >= 2)
            return;
        commitParam (dragXover, candidateHz, false);
    }

    void MrMultiCompView::endSplitDrag (bool cancel)
    {
        if (dragXover < 0)
            return;
        const int idx = dragXover;
        if (cancel)
            commitParam (idx, dragStartHz, false);
        dragXover = -1;
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId,
                                  idx == 0 ? "xoverLow" : "xoverHigh", false);
    }

    void MrMultiCompView::resetSplitToDefault (int splitIdx)
    {
        if (splitIdx == 0)
            commitParam (dsp::mrMultiComp::xoverLowIndex, 120.0f, true);
        else if (splitIdx == 1)
            commitParam (dsp::mrMultiComp::xoverHighIndex, 2500.0f, true);
    }

    void MrMultiCompView::toggleBandSwitch (int band, bool isSoloSwitch)
    {
        if (band < 0 || band >= dsp::mrMultiComp::numBands)
            return;
        const int idx = isSoloSwitch ? dsp::mrMultiComp::bandSoloIndex (band) : dsp::mrMultiComp::bandOnIndex (band);
        const bool cur = isSoloSwitch ? isBandSolo (band) : isBandOn (band);
        const float next = cur ? 0.0f : 1.0f;
        const char* paramId = kParamIds[static_cast<size_t> (idx)];
        const int ch = channel();

        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, paramId, true);
        edit ([paramId, next] (model::Effect& e) { e.params[paramId] = next; }, false);
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, paramId, false);
    }

    // =========================================================================
    // Model Refresh, Look Changes & 30 Hz Meter / Automation Timer
    // =========================================================================
    void MrMultiCompView::lookAndFeelChanged()
    {
        invalidateCrossoverCache();
        syncKnobLookColours();
        for (auto& ro : readouts)
            if (ro != nullptr)
                ro->repaint();
        for (auto& b : bands)
        {
            if (b.solo) b.solo->repaint();
            if (b.on)   b.on->repaint();
        }
        for (auto& h : splitHandles)
            if (h != nullptr)
                h->repaint();
        repaint();
    }

    void MrMultiCompView::projectChanged()
    {
        refresh();
    }

    void MrMultiCompView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        auto readParam = [e] (int idx) -> float
        {
            const auto it = e->params.find (kParamIds[static_cast<size_t> (idx)]);
            return it != e->params.end() ? it->second : kParamDefaults[static_cast<size_t> (idx)];
        };

        bypassed = e->bypassed;
        if (chrome != nullptr)
            chrome->refreshFromModel();

        // Display-only clamping for restored or automated values; NEVER writes back to e->params
        const double nyqCap = activeSampleRate() * 0.45;
        float dispLow  = std::clamp (readParam (dsp::mrMultiComp::xoverLowIndex),  40.0f,  static_cast<float> (std::min (1000.0, nyqCap * 0.5)));
        float dispHigh = std::clamp (readParam (dsp::mrMultiComp::xoverHighIndex), 800.0f, static_cast<float> (std::min (12000.0, nyqCap)));
        if (dispHigh < dispLow * 1.5f)
        {
            dispHigh = std::min (static_cast<float> (std::min (12000.0, nyqCap)), dispLow * 1.5f);
            dispLow  = std::min (dispLow, dispHigh / 1.5f);
        }
        if (std::abs (dispLow - xoverLowHz) > 1.0e-3f || std::abs (dispHigh - xoverHighHz) > 1.0e-3f)
        {
            xoverLowHz = dispLow;
            xoverHighHz = dispHigh;
            invalidateCrossoverCache();
        }

        if (! outputKnob.isMouseButtonDown())
            outputKnob.setValue (readParam (dsp::mrMultiComp::outputIndex), juce::dontSendNotification);
        if (! mixKnob.isMouseButtonDown())
        {
            mixCached = std::clamp (readParam (dsp::mrMultiComp::mixIndex), 0.0f, 1.0f);
            mixKnob.setValue (mixCached, juce::dontSendNotification);
        }

        for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
        {
            const auto bi = static_cast<size_t> (b);
            auto& w = bands[bi];
            auto setK = [&] (ui::Knob& k, int idx)
            {
                if (! k.isMouseButtonDown())
                    k.setValue (readParam (idx), juce::dontSendNotification);
            };
            setK (*w.thresh,  dsp::mrMultiComp::bandThreshIndex (b));
            setK (*w.ratio,   dsp::mrMultiComp::bandRatioIndex (b));
            setK (*w.attack,  dsp::mrMultiComp::bandAttackIndex (b));
            setK (*w.release, dsp::mrMultiComp::bandReleaseIndex (b));
            setK (*w.makeup,  dsp::mrMultiComp::bandMakeupIndex (b));

            const bool isSolo = readParam (dsp::mrMultiComp::bandSoloIndex (b)) >= 0.5f;
            const bool isOn   = readParam (dsp::mrMultiComp::bandOnIndex (b))   >= 0.5f;
            bandSoloState[bi] = isSolo;
            bandOnState[bi]   = isOn;

            w.solo->setToggleState (isSolo, juce::dontSendNotification);
            w.on->setToggleState (isOn, juce::dontSendNotification);
            w.solo->repaint();
            w.on->repaint();
        }

        if (bypassed)
        {
            bandGr = { 0.0f, 0.0f, 0.0f };
        }
        else if (previewBandGr.has_value())
        {
            for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
            {
                const auto bi = static_cast<size_t> (b);
                bandGr[bi] = bandOnState[bi] ? (*previewBandGr)[bi] : 0.0f;
            }
        }
        else
        {
            for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
                if (! bandOnState[static_cast<size_t> (b)])
                    bandGr[static_cast<size_t> (b)] = 0.0f;
        }

        updateSplitHandleBounds();
        syncKnobLookColours();
        refreshReadouts();
        repaint();
    }

    void MrMultiCompView::timerCallback()
    {
        if (spectrum.update (studio.player().builtInEffect (effectId), studio.player().sampleRateInUse()))
            repaint (computeBodyGeom().rect (12.0f, 79.0f, 682.0f, 116.0f));

        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        // Sync automated parameters to UI WITHOUT writing back to host
        bool anyAutoChanged = false;
        bool splitChanged = false;
        if (const int ch = channel(); ch >= 0)
        {
            for (int i = 0; i < 25; ++i)
            {
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, kParamIds[static_cast<size_t> (i)]))
                {
                    if (i == dsp::mrMultiComp::xoverLowIndex && dragXover != 0)
                    {
                        const float next = std::clamp (*v, 40.0f, 1000.0f);
                        if (std::abs (next - xoverLowHz) > 0.05f)
                        {
                            xoverLowHz = next;
                            splitChanged = true;
                            anyAutoChanged = true;
                        }
                    }
                    else if (i == dsp::mrMultiComp::xoverHighIndex && dragXover != 1)
                    {
                        const float next = std::clamp (*v, 800.0f, 12000.0f);
                        if (std::abs (next - xoverHighHz) > 0.05f)
                        {
                            xoverHighHz = next;
                            splitChanged = true;
                            anyAutoChanged = true;
                        }
                    }
                    else if (isToggleParam (i))
                    {
                        const int b = bandIndexForParam (i);
                        const bool isSolo = (i == dsp::mrMultiComp::bandSoloIndex (b));
                        const bool nextState = (*v >= 0.5f);
                        auto& curState = isSolo ? bandSoloState[static_cast<size_t> (b)] : bandOnState[static_cast<size_t> (b)];
                        if (curState != nextState)
                        {
                            curState = nextState;
                            auto& w = bands[static_cast<size_t> (b)];
                            if (isSolo) w.solo->setToggleState (nextState, juce::dontSendNotification);
                            else        w.on->setToggleState (nextState, juce::dontSendNotification);
                            anyAutoChanged = true;
                        }
                    }
                    else if (auto* k = knobForParam (i); k != nullptr && ! k->isMouseButtonDown())
                    {
                        if (std::abs (k->getValue() - static_cast<double> (*v)) > 1.0e-4)
                        {
                            k->setValue (*v, juce::dontSendNotification);
                            if (i == dsp::mrMultiComp::mixIndex)
                                mixCached = std::clamp (*v, 0.0f, 1.0f);
                            anyAutoChanged = true;
                        }
                    }
                }
            }
        }

        if (splitChanged)
        {
            if (xoverHighHz < xoverLowHz * 1.5f)
                xoverHighHz = std::min (12000.0f, xoverLowHz * 1.5f);
            invalidateCrossoverCache();
            updateSplitHandleBounds();
        }
        if (anyAutoChanged)
        {
            syncKnobLookColours();
            refreshReadouts();
            repaint();
        }

        // Meter telemetry update (respects reduced motion at ~4 Hz while retaining scale and signed numbers)
        const bool reducedMotion = setup::reducedMotionEnabled();
        ++reducedMotionTickCount;
        const bool meterStepDue = ! reducedMotion || (reducedMotionTickCount >= 7);
        if (reducedMotion && meterStepDue)
            reducedMotionTickCount = 0;

        if (previewBandGr.has_value())
        {
            bool dirty = false;
            for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
            {
                const auto bi = static_cast<size_t> (b);
                const float target = (bypassed || ! bandOnState[bi]) ? 0.0f : (*previewBandGr)[bi];
                if (std::fabs (target - bandGr[bi]) > 0.005f)
                {
                    bandGr[bi] = target;
                    dirty = true;
                }
            }
            if (dirty)
                repaint();
            return;
        }

        if (! meterStepDue && ! bypassed)
            return;

        bool grDirty = false;
        const auto* fx = (! bypassed) ? studio.player().builtInEffect (effectId) : nullptr;
        if (fx != nullptr)
        {
            for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
            {
                const auto bi = static_cast<size_t> (b);
                const float now = bandOnState[bi] ? dsp::mrMultiComp::bandGainReductionDb (*fx, b) : 0.0f;
                auto& cur = bandGr[bi];
                const float next = reducedMotion
                    ? now
                    : (now < cur ? now : cur + (now - cur) * 0.25f);
                const float snapped = std::fabs (next) < 0.02f ? 0.0f : next;
                if (std::fabs (snapped - cur) > 0.01f)
                {
                    cur = snapped;
                    grDirty = true;
                    if (! cachedGrStripRects[bi].isEmpty())
                        repaint (cachedGrStripRects[bi]);
                }
            }
        }
        else
        {
            for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
            {
                const auto bi = static_cast<size_t> (b);
                if (bandGr[bi] != 0.0f)
                {
                    bandGr[bi] = 0.0f;
                    grDirty = true;
                    if (! cachedGrStripRects[bi].isEmpty())
                        repaint (cachedGrStripRects[bi]);
                }
            }
        }
        if (grDirty && cachedGrStripRects[0].isEmpty())
            repaint();
    }

    void MrMultiCompView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    bool MrMultiCompView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey && dragXover >= 0)
        {
            endSplitDrag (true);
            return true;
        }
        if (k.getModifiers().isCommandDown())
        {
            const auto ch = k.getTextCharacter();
            if (ch == '0' && onScaleRequested)
            {
                onScaleRequested (defaultScale);
                return true;
            }
            if ((ch == '+' || ch == '=') && onScaleRequested)
            {
                onScaleRequested (clampScale (currentScale() + 0.25f));
                return true;
            }
            if ((ch == '-' || ch == '_') && onScaleRequested)
            {
                onScaleRequested (clampScale (currentScale() - 0.25f));
                return true;
            }
        }
        return false;
    }

    // =========================================================================
    // Unified Body Geometry (Single Transform for Paint, Children, Hit Testing)
    // =========================================================================
    MrMultiCompView::BodyGeom MrMultiCompView::computeBodyGeom() const noexcept
    {
        const float cs = currentScale();
        const auto ca = chrome != nullptr
            ? chrome->contentArea (getLocalBounds(), cs)
            : juce::Rectangle<int> (12, 79, std::max (40, getWidth() - 24), std::max (40, getHeight() - 130));

        BodyGeom g;
        g.content = ca;
        g.ox = static_cast<float> (ca.getX());
        g.oy = static_cast<float> (ca.getY());
        g.sx = static_cast<float> (ca.getWidth())  / 936.0f; // 12..948
        g.sy = static_cast<float> (ca.getHeight()) / 378.0f; // 79..457
        g.s  = std::min (g.sx, g.sy);
        return g;
    }

    void MrMultiCompView::updateSplitHandleBounds()
    {
        if (getWidth() <= 0 || getHeight() <= 0)
            return;
        const auto bg = computeBodyGeom();
        const float lxLow  = freqToLogicalX (xoverLowHz);
        const float lxHigh = freqToLogicalX (xoverHighHz);
        if (splitHandles[0] != nullptr)
            splitHandles[0]->setBounds (bg.rect (lxLow - 16.0f, 112.0f, 32.0f, 63.0f));
        if (splitHandles[1] != nullptr)
            splitHandles[1]->setBounds (bg.rect (lxHigh - 16.0f, 112.0f, 32.0f, 63.0f));
    }

    void MrMultiCompView::ensureCrossoverCache (const BodyGeom& bg) const
    {
        if (! xoverCacheDirty
            && std::abs (cachedLowHz - xoverLowHz) < 1.0e-3f
            && std::abs (cachedHighHz - xoverHighHz) < 1.0e-3f
            && std::abs (cachedOx - bg.ox) < 0.05f
            && std::abs (cachedOy - bg.oy) < 0.05f
            && std::abs (cachedSx - bg.sx) < 1.0e-4f
            && std::abs (cachedSy - bg.sy) < 1.0e-4f)
            return;

        cachedLowHz  = xoverLowHz;
        cachedHighHz = xoverHighHz;
        cachedOx     = bg.ox;
        cachedOy     = bg.oy;
        cachedSx     = bg.sx;
        cachedSy     = bg.sy;
        xoverCacheDirty = false;

        constexpr int kSamples = 160;
        const float baseY = bg.py (171.0f);
        const float xStart = bg.px (kPlotLeftX);
        const float xEnd   = bg.px (kPlotLeftX + kPlotWidth);

        for (int b = 0; b < 3; ++b)
        {
            const auto bi = static_cast<size_t> (b);
            cachedCurveLine[bi].clear();
            cachedCurveFill[bi].clear();
            cachedCurveFill[bi].startNewSubPath (xStart, baseY);

            for (int j = 0; j <= kSamples; ++j)
            {
                const float lx = kPlotLeftX + kPlotWidth * (static_cast<float> (j) / static_cast<float> (kSamples));
                const float f = logicalXToFreq (lx);
                const auto w = schematicBandWeights (f, xoverLowHz, xoverHighHz);
                const float px = bg.px (lx);
                const float py = bg.py (170.0f - 52.0f * w[bi]);
                if (j == 0)
                    cachedCurveLine[bi].startNewSubPath (px, py);
                else
                    cachedCurveLine[bi].lineTo (px, py);
                cachedCurveFill[bi].lineTo (px, py);
            }
            cachedCurveFill[bi].lineTo (xEnd, baseY);
            cachedCurveFill[bi].closeSubPath();
        }
    }

    // =========================================================================
    // Paint & Resize
    // =========================================================================
    void MrMultiCompView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->paint (g, getLocalBounds(), cs, true);

        const auto bg = computeBodyGeom();
        const float s = bg.s;
        const bool compact = cs < 0.70f;
        const auto& lk = currentLook();
        const juce::Colour hair = cardHairline();
        const juce::Colour stroke = controlStroke();
        const juce::Colour field = fieldSurface();
        const float cardRad = std::clamp (10.0f * s, 5.0f, 18.0f);

        auto drawCardBox = [&] (const juce::Rectangle<float>& rect)
        {
            if (lk.glow)
            {
                g.setColour (colour::line.withAlpha (0.28f));
                g.drawRoundedRectangle (rect.expanded (1.0f * s), cardRad + 1.0f, 2.0f * s);
            }
            g.setColour (colour::raised);
            g.fillRoundedRectangle (rect, cardRad);
            g.setColour (hair);
            g.drawRoundedRectangle (rect.reduced (0.5f), cardRad, 1.0f);
        };

        // ---------------------------------------------------------------------
        // 1. Crossover Panel (12, 79, 682 x 116)
        // ---------------------------------------------------------------------
        const auto xoverCard = bg.rectF (12.0f, 79.0f, 682.0f, 116.0f);
        drawCardBox (xoverCard);

        // Panel header icon + title
        const float hdrIconSz = std::clamp (17.0f * s, 9.0f, 26.0f);
        tabler::draw (g, tabler::Icon::sliders,
                      juce::Rectangle<float> (hdrIconSz, hdrIconSz).withCentre ({ bg.px (33.0f), bg.py (97.0f) }),
                      bypassed ? colour::textDim : colour::accent, std::max (1.2f, 1.8f * s));

        g.setColour (colour::text);
        g.setFont (font (std::clamp ((compact ? 15.2f : 14.0f) * s, 8.0f, 24.0f), Weight::semibold));
        g.drawFittedText (compact ? "Crossovers" : "LR4 crossovers",
                          bg.rect (49.0f, 86.0f, 145.0f, 22.0f),
                          juce::Justification::centredLeft, 1, 0.72f);

        // Split labels beside editable numeric fields (x290 & x535)
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp ((compact ? 14.2f : 12.5f) * s, 7.5f, 22.0f), Weight::semibold));
        g.drawFittedText ("Low / Mid",  bg.rect (196.0f, 86.0f, 84.0f, 22.0f), juce::Justification::centredRight, 1, 0.72f);
        g.drawFittedText ("Mid / High", bg.rect (416.0f, 86.0f, 109.0f, 22.0f), juce::Justification::centredRight, 1, 0.72f);

        // Plot well (24, 113, 658 x 62)
        const auto plotWell = bg.rectF (24.0f, 113.0f, 658.0f, 62.0f);
        const float plotRad = std::clamp (5.0f * s, 2.5f, 9.0f);
        g.setColour (field);
        g.fillRoundedRectangle (plotWell, plotRad);
        g.setColour (hair);
        g.drawRoundedRectangle (plotWell.reduced (0.5f), plotRad, 1.0f);

        // Logarithmic frequency gridlines & axis labels (20..20k)
        static constexpr std::array<float, 25> kGridFreqs {{
            20.0f, 30.0f, 40.0f, 50.0f, 60.0f, 80.0f, 100.0f, 150.0f, 200.0f,
            300.0f, 400.0f, 500.0f, 600.0f, 800.0f, 1000.0f, 1500.0f, 2000.0f,
            3000.0f, 4000.0f, 5000.0f, 6000.0f, 8000.0f, 10000.0f, 15000.0f, 20000.0f
        }};
        auto isMajorFreq = [compact] (float f) noexcept -> bool
        {
            const int fi = juce::roundToInt (f);
            if (compact)
                return fi == 20 || fi == 100 || fi == 500 || fi == 2000 || fi == 10000 || fi == 20000;
            return fi == 20 || fi == 50 || fi == 100 || fi == 200 || fi == 500
                || fi == 1000 || fi == 2000 || fi == 5000 || fi == 10000 || fi == 20000;
        };

        const juce::Colour majorGridCol = field.interpolatedWith (colour::textDim, 0.29f);
        const juce::Colour minorGridCol = field.interpolatedWith (colour::textDim, 0.11f);
        const float axisFontSz = std::clamp ((compact ? 12.2f : 10.8f) * s, 6.5f, 18.0f);
        g.setFont (font (axisFontSz, Weight::medium));

        for (float f : kGridFreqs)
        {
            const bool major = isMajorFreq (f);
            const float x = bg.px (freqToLogicalX (f));
            if (! compact || major)
            {
                g.setColour (major ? majorGridCol : minorGridCol);
                g.drawLine (x, bg.py (115.0f), x, bg.py (173.0f), std::max (0.7f, 0.9f * s));
            }
            if (major)
            {
                const int fi = juce::roundToInt (f);
                const juce::String lbl = fi >= 1000 ? (juce::String (fi / 1000) + "k") : juce::String (fi);
                g.setColour (colour::textDim);
                g.drawFittedText (lbl,
                                  juce::Rectangle<int> (juce::roundToInt (x - 20.0f * bg.sx),
                                                        juce::roundToInt (bg.py (177.0f)),
                                                        std::max (16, juce::roundToInt (40.0f * bg.sx)),
                                                        std::max (9, juce::roundToInt (16.0f * bg.sy))),
                                  juce::Justification::centred, 1, 0.72f);
            }
        }

        // Dashed midpoint horizontal guide at y=144
        {
            const float dash[2] { std::max (1.5f, 2.0f * s), std::max (2.5f, 4.0f * s) };
            juce::Path midLine, dashed;
            midLine.startNewSubPath (bg.px (kPlotLeftX), bg.py (144.0f));
            midLine.lineTo (bg.px (kPlotLeftX + kPlotWidth), bg.py (144.0f));
            juce::PathStrokeType (std::max (0.65f, 0.8f * s)).createDashedStroke (dashed, midLine, dash, 2);
            g.setColour (field.interpolatedWith (colour::text, 0.18f));
            g.fillPath (dashed);
        }

        // Live output spectrum behind the bands (ADR-0208). The band shapes themselves stay schematic.
        spectrum.paint (g, juce::Rectangle<float>::leftTopRightBottom (bg.px (kPlotLeftX), bg.py (118.0f),
                                                                       bg.px (kPlotLeftX + kPlotWidth), bg.py (171.0f)),
                        [&] (double hz) { return bg.px (freqToLogicalX (static_cast<float> (hz))); },
                        colour::text, std::max (0.8f, 1.0f * s));

        // Schematic LR4 band regions & curves (cached; computed from the crossovers, not from sound)
        ensureCrossoverCache (bg);
        {
            juce::Graphics::ScopedSaveState clipState (g);
            g.reduceClipRegion (plotWell.reduced (1.0f).toNearestInt());

            const float topY = bg.py (118.0f);
            const float botY = bg.py (171.0f);
            for (int b = 0; b < 3; ++b)
            {
                const auto bi = static_cast<size_t> (b);
                const juce::Colour col = bandBaseColour (b);
                const juce::Colour drawCol = bypassed ? colour::textDim : col;
                juce::ColourGradient areaGrad (drawCol.withAlpha (bypassed ? 0.15f : 0.33f), 0.0f, topY,
                                               drawCol.withAlpha (bypassed ? 0.03f : 0.075f), 0.0f, botY, false);
                g.setGradientFill (areaGrad);
                g.fillPath (cachedCurveFill[bi]);

                g.setColour (drawCol);
                g.strokePath (cachedCurveLine[bi],
                              juce::PathStrokeType (std::max (1.3f, 2.1f * s),
                                                    juce::PathStrokeType::curved,
                                                    juce::PathStrokeType::rounded));
            }
        }

        // ---------------------------------------------------------------------
        // 2. Global Output / Mix Panel (706, 79, 242 x 116)
        // ---------------------------------------------------------------------
        const auto globalCard = bg.rectF (706.0f, 79.0f, 242.0f, 116.0f);
        drawCardBox (globalCard);
        g.setColour (hair);
        g.drawLine (bg.px (824.0f), bg.py (94.0f), bg.px (824.0f), bg.py (181.0f), 1.0f);

        const float knobLblSz = std::clamp ((compact ? 14.0f : 12.5f) * s, 7.5f, 22.0f);
        auto drawKnobTitle = [&] (float cx, float topY, const juce::String& label, bool active)
        {
            g.setColour (active ? colour::text : colour::text.interpolatedWith (colour::textDim, 0.54f));
            g.setFont (font (knobLblSz, Weight::semibold));
            g.drawFittedText (label, bg.rect (cx - 48.0f, topY, 96.0f, 18.0f),
                              juce::Justification::centred, 1, 0.72f);
        };
        drawKnobTitle (762.0f, 86.0f, "Output", isParamVisuallyEnabled (dsp::mrMultiComp::outputIndex));
        drawKnobTitle (885.0f, 86.0f, "Mix",    isParamVisuallyEnabled (dsp::mrMultiComp::mixIndex));

        // ---------------------------------------------------------------------
        // 3. Three Band Cards (x=12, 328, 644; y=205; 304 x 252)
        // ---------------------------------------------------------------------
        for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
        {
            const auto bi = static_cast<size_t> (b);
            const float bx = kCardX[bi];
            const juce::Colour bandCol = bandBaseColour (b);
            const juce::Colour readableCol = bandReadableColour (b);
            const bool enabled = isBandEnabled (b);
            const bool on = isBandOn (b);

            const auto card = bg.rectF (bx, 205.0f, 304.0f, 252.0f);
            drawCardBox (card);

            // Tinted band header strip (y = 206..251)
            {
                juce::Graphics::ScopedSaveState hdrClip (g);
                juce::Path clipPath;
                clipPath.addRoundedRectangle (card.reduced (1.0f), std::max (2.0f, cardRad - 1.0f));
                g.reduceClipRegion (clipPath);
                g.setColour (colour::raised.interpolatedWith (bandCol, enabled ? 0.105f : 0.035f));
                g.fillRect (bg.rectF (bx + 1.0f, 206.0f, 302.0f, 45.0f));
            }
            g.setColour (hair);
            g.drawLine (bg.px (bx + 2.0f), bg.py (251.0f), bg.px (bx + 302.0f), bg.py (251.0f), 1.0f);

            // Left vertical accent bar (bx+11, 215, 4x26)
            g.setColour (bypassed ? colour::textDim : bandCol);
            g.fillRoundedRectangle (bg.rectF (bx + 11.0f, 215.0f, 4.0f, 26.0f), std::max (1.0f, 2.0f * s));

            // Band title ("Low" / "Mid" / "High")
            g.setColour (bypassed ? colour::textDim : readableCol);
            g.setFont (font (std::clamp ((compact ? 16.5f : 15.0f) * s, 8.5f, 26.0f), Weight::semibold));
            g.drawFittedText (kBandNames[bi], bg.rect (bx + 23.0f, 211.0f, 64.0f, 20.0f),
                              juce::Justification::centredLeft, 1, 0.72f);

            // Explicit state badge ("Bypass" / "Dry mix" / "Out of solo" / "Dry band" / "Solo")
            const auto stateStr = bandStateText (b);
            if (stateStr.isNotEmpty())
            {
                g.setColour (colour::text);
                g.setFont (font (std::clamp ((compact ? 13.0f : 11.5f) * s, 7.0f, 20.0f), Weight::semibold));
                g.drawFittedText (stateStr, bg.rect (bx + 68.0f, 212.0f, 90.0f, 18.0f),
                                  juce::Justification::centredRight, 1, 0.68f);
            }

            // Live band frequency range subtitle
            juce::String rangeText;
            if (b == 0)      rangeText = "Below " + formatHz (xoverLowHz);
            else if (b == 1) rangeText = formatHz (xoverLowHz) + " " + utf8EnDash() + " " + formatHz (xoverHighHz);
            else             rangeText = "Above " + formatHz (xoverHighHz);

            const float rangeBase = rangeText.length() > 19 ? 11.0f : (compact ? 12.2f : 11.8f);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (rangeBase * s, 6.8f, 19.0f), Weight::medium));
            g.drawFittedText (rangeText, bg.rect (bx + 23.0f, 231.0f, 138.0f, 17.0f),
                              juce::Justification::centredLeft, 1, 0.65f);

            // Five knob titles (Upper row y=254..272, Lower row y=354..372)
            drawKnobTitle (bx +  66.0f, 253.0f, "Threshold", enabled);
            drawKnobTitle (bx + 182.0f, 253.0f, "Ratio",     enabled);
            drawKnobTitle (bx +  45.0f, 355.0f, "Attack",    enabled);
            drawKnobTitle (bx + 125.0f, 355.0f, "Release",   enabled);
            drawKnobTitle (bx + 205.0f, 355.0f, "Makeup",    enabled);

            // Vertical GR Strip (local x = 245..303)
            g.setColour (hair);
            g.drawLine (bg.px (bx + 245.0f), bg.py (261.0f), bg.px (bx + 245.0f), bg.py (445.0f), 1.0f);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp ((compact ? 11.5f : 10.5f) * s, 6.8f, 18.0f), Weight::semibold));
            g.drawFittedText (compact ? "GR" : ("GR " + utf8Middot() + " dB"),
                              bg.rect (bx + 246.0f, 253.0f, 56.0f, 18.0f),
                              juce::Justification::centred, 1, 0.72f);

            // Meter track well (bx+256, 275, 13 x 139)
            const auto grTrack = bg.rectF (bx + 256.0f, 275.0f, 13.0f, 139.0f);
            const float grRad = std::clamp (4.0f * s, 2.0f, 7.0f);
            g.setColour (field);
            g.fillRoundedRectangle (grTrack, grRad);
            g.setColour (hair);
            g.drawRoundedRectangle (grTrack.reduced (0.5f), grRad, 1.0f);

            // Scale ticks 0..18 dB (y = 277 + 7.5 * j)
            const float scaleFontSz = std::clamp ((compact ? 11.4f : 10.4f) * s, 6.5f, 18.0f);
            g.setFont (font (scaleFontSz, Weight::medium));
            for (int j = 0; j <= 18; ++j)
            {
                const bool major = (j % 3 == 0);
                if (compact && ! major)
                    continue;
                const float yy = bg.py (277.0f + 7.5f * static_cast<float> (j));
                g.setColour (major ? colour::textDim : stroke);
                g.drawLine (bg.px (bx + 272.0f), yy,
                            bg.px (bx + (major ? 278.0f : 275.0f)), yy,
                            std::max (0.7f, 1.0f * s));

                if (j % 6 == 0)
                {
                    g.setColour (colour::textDim);
                    g.drawFittedText (juce::String (j),
                                      juce::Rectangle<int> (juce::roundToInt (bg.px (bx + 280.0f)),
                                                            juce::roundToInt (yy - 7.0f * bg.sy),
                                                            std::max (12, juce::roundToInt (21.0f * bg.sx)),
                                                            std::max (9, juce::roundToInt (14.0f * bg.sy))),
                                      juce::Justification::centredLeft, 1, 0.72f);
                }
            }

            // Active top-down GR bar (bx+258, y=277, w=9, maxH=135; bar clamped at 18 dB)
            const float grVal = displayedBandGrDb (b);
            const float fillFrac = grFillFraction (grVal, bypassed, on);
            if (fillFrac > 0.002f)
            {
                const auto barRect = bg.rectF (bx + 258.0f, 277.0f, 9.0f, 135.0f * fillFrac);
                g.setColour (bandCol);
                g.fillRoundedRectangle (barRect, std::clamp (2.0f * s, 1.0f, 4.0f));
            }

            // Signed GR numeric readout (bx+274, y=439 baseline; retains accurate value beyond -18 dB)
            g.setColour ((! bypassed && on) ? readableCol : colour::textDim);
            g.setFont (monoFont (std::clamp ((compact ? 13.5f : 12.5f) * s, 7.5f, 22.0f)));
            g.drawFittedText (formatGrReadout (grVal, bypassed, on),
                              bg.rect (bx + 247.0f, 427.0f, 54.0f, 22.0f),
                              juce::Justification::centred, 1, 0.68f);
        }
    }

    void MrMultiCompView::resized()
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->layout (getLocalBounds(), cs);

        const auto bg = computeBodyGeom();
        invalidateCrossoverCache();

        // Crossover numeric readouts & split handles
        if (readouts[0] != nullptr) readouts[0]->setBounds (bg.rect (290.0f, 85.0f, 116.0f, 23.0f));
        if (readouts[1] != nullptr) readouts[1]->setBounds (bg.rect (535.0f, 85.0f, 116.0f, 23.0f));
        updateSplitHandleBounds();

        // Helper to place a knob centered at (cx, cy) with exact logical box size
        auto placeKnob = [&] (ui::Knob& k, float cx, float cy, float logicalBox)
        {
            const float px = bg.px (cx);
            const float py = bg.py (cy);
            const int side = std::max (20, juce::roundToInt (logicalBox * bg.s));
            k.setBounds (juce::roundToInt (px - static_cast<float> (side) * 0.5f),
                         juce::roundToInt (py - static_cast<float> (side) * 0.5f),
                         side, side);
        };

        // Global Output & Mix (centers 762,133 and 885,133; readouts at y=166, 90x20)
        placeKnob (outputKnob, 762.0f, 133.0f, 64.0f);
        placeKnob (mixKnob,    885.0f, 133.0f, 64.0f);
        if (readouts[dsp::mrMultiComp::outputIndex] != nullptr)
            readouts[dsp::mrMultiComp::outputIndex]->setBounds (bg.rect (717.0f, 166.0f, 90.0f, 20.0f));
        if (readouts[dsp::mrMultiComp::mixIndex] != nullptr)
            readouts[dsp::mrMultiComp::mixIndex]->setBounds (bg.rect (840.0f, 166.0f, 90.0f, 20.0f));

        // Three Band Cards
        for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
        {
            const auto bi = static_cast<size_t> (b);
            const float bx = kCardX[bi];
            auto& w = bands[bi];

            w.solo->setBounds (bg.rect (bx + 166.0f, 214.0f, 56.0f, 28.0f));
            w.on->setBounds   (bg.rect (bx + 227.0f, 214.0f, 68.0f, 28.0f));

            // Upper row: Threshold (bx+66, 300) & Ratio (bx+182, 300), r=25, box=66, readouts y=332 (center 342) 90x20
            placeKnob (*w.thresh, bx +  66.0f, 300.0f, 66.0f);
            placeKnob (*w.ratio,  bx + 182.0f, 300.0f, 66.0f);
            readouts[static_cast<size_t> (dsp::mrMultiComp::bandThreshIndex (b))]->setBounds (bg.rect (bx +  21.0f, 332.0f, 90.0f, 20.0f));
            readouts[static_cast<size_t> (dsp::mrMultiComp::bandRatioIndex (b))]->setBounds  (bg.rect (bx + 137.0f, 332.0f, 90.0f, 20.0f));

            // Lower row: Attack (bx+45, 399), Release (bx+125, 399), Makeup (bx+205, 399), r=19, box=54, readouts y=425 (center 435) 74x20
            placeKnob (*w.attack,  bx +  45.0f, 399.0f, 54.0f);
            placeKnob (*w.release, bx + 125.0f, 399.0f, 54.0f);
            placeKnob (*w.makeup,  bx + 205.0f, 399.0f, 54.0f);
            readouts[static_cast<size_t> (dsp::mrMultiComp::bandAttackIndex (b))]->setBounds  (bg.rect (bx +   8.0f, 425.0f, 74.0f, 20.0f));
            readouts[static_cast<size_t> (dsp::mrMultiComp::bandReleaseIndex (b))]->setBounds (bg.rect (bx +  88.0f, 425.0f, 74.0f, 20.0f));
            readouts[static_cast<size_t> (dsp::mrMultiComp::bandMakeupIndex (b))]->setBounds  (bg.rect (bx + 168.0f, 425.0f, 74.0f, 20.0f));

            cachedGrStripRects[bi] = bg.rect (bx + 245.0f, 255.0f, 59.0f, 198.0f).expanded (2);
        }
    }
}
