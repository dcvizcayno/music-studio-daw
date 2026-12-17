#include "EffectEditor.h"
#include "EffectPresetView.h"
#include "../EffectPresets.h"
#include "../SetupSettings.h"
#include "../ui/TablerIcons.h"
#include <ms/dsp/BuiltInPresets.h>
#include "MrAmpView.h"
#include "MrAutoPitchView.h"
#include "MrBritieView.h"
#include "MrMachinistView.h"
#include "MrBossView.h"
#include "MrLovendorView.h"
#include "MrFabPiView.h"
#include "MrSootherView.h"
#include "MrVocalStudioView.h"
#include "MrComperoView.h"
#include "MrDenoiseView.h"
#include "MrDiodeCrushView.h"
#include "MrDoublerView.h"
#include "MrEchoDelayView.h"
#include "MrFlangerView.h"
#include "MrGlueView.h"
#include "MrGranularView.h"
#include "MrLimiterView.h"
#include "MrMuCompView.h"
#include "MrMultiCompView.h"
#include "MrOssView.h"
#include "MrPoorManTecView.h"
#include "MrSolidEqView.h"
#include "MrSpectralDelayView.h"
#include "MrTapeView.h"
#include "MrToneEqView.h"
#include "MrToneShaperView.h"
#include "MrTremoloView.h"
#include "MrTunerView.h"
#include "MrUtilityView.h"
#include "MrVocalRiderView.h"
#include "StudioEqView.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdlib>
#include <map>
#include <numbers>
#include <optional>

namespace ms::app
{
    using namespace ui;

    struct EffectEditor::Cell final : public juce::Component
    {
        Cell (EffectEditor& o, int idx, const dsp::ParamSpec& s)
            : owner (o), index (idx), spec (s), knob (s.min, s.max, s.defaultValue, colour::accent), toggle ("On", "Off", colour::accent)
        {
            if (dsp::choiceCount (spec) > 0)
            {
                for (int i = 0; i < dsp::choiceCount (spec); ++i)
                    choice.addItem (juce::String::fromUTF8 (dsp::choiceName (spec, static_cast<float> (i)).c_str()), i + 1);
                choice.setTitle (spec.name);
                choice.setTooltip (spec.name);
                choice.onChange = [this]
                {
                    const auto next = static_cast<float> (choice.getSelectedId() - 1);
                    if (next >= 0.0f)
                        owner.edit ([this, next] (model::Effect& e) { e.params[spec.id] = next; }, true);
                };
                addAndMakeVisible (choice);
            }
            else if (spec.toggle)
            {
                toggle.setTitle (spec.name);
                toggle.setTooltip (juce::String (spec.name) + " (Space or Enter toggles)");
                toggle.setClickingTogglesState (false);
                toggle.onClick = [this]
                {
                    const auto next = toggle.getToggleState() ? 0.0f : 1.0f;
                    owner.edit ([this, next] (model::Effect& e) { e.params[spec.id] = next; }, true);
                };
                addAndMakeVisible (toggle);
            }
            else
            {
                if (spec.logarithmic && spec.min > 0.0f)
                    knob.setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (spec.min) * spec.max));
                knob.setTitle (spec.name);
                knob.setTooltip (juce::String (spec.name) + " (double-click resets)");
                knob.onDragStart = [this]
                {
                    owner.studio.checkpoint();
                    owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, spec.id, true);
                };
                knob.onDragEnd = [this]
                {
                    owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, spec.id, false);
                };
                knob.onValueChange = [this]
                {
                    const auto v = static_cast<float> (knob.getValue());
                    owner.edit ([this, v] (model::Effect& e) { e.params[spec.id] = v; }, false);
                    owner.repaint();
                    repaint();
                };
                addAndMakeVisible (knob);
            }
        }

        void setValue (float v)
        {
            if (dsp::choiceCount (spec) > 0)
                choice.setSelectedId (juce::roundToInt (v) + 1, juce::dontSendNotification);
            else if (spec.toggle)
                toggle.setToggleState (v >= 0.5f, juce::dontSendNotification);
            else if (! knob.isMouseButtonDown())
                knob.setValue (v, juce::dontSendNotification);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            if (gateHostMode || filterHostMode)
                return;
            const float s = owner.currentScale();
            auto r = getLocalBounds();
            const int labelH = std::max (14, juce::roundToInt (20.0f * s));
            g.setColour (colour::text);
            g.setFont (font (std::clamp (13.5f * s, 9.5f, 16.0f), Weight::semibold));
            g.drawText (spec.name, r.removeFromTop (labelH), juce::Justification::centred, true);

            if (! spec.toggle && dsp::choiceCount (spec) == 0)
            {
                const int pillH = std::max (16, juce::roundToInt (24.0f * s));
                PluginChrome::paintKnobReadout (g, r.removeFromBottom (pillH), formatValue (spec, knob.getValue()), s);
            }
        }

        void resized() override
        {
            if (gateHostMode || filterHostMode)
            {
                knob.setBounds (getLocalBounds());
                return;
            }
            const float s = owner.currentScale();
            auto r = getLocalBounds();
            r.removeFromTop (std::max (14, juce::roundToInt (20.0f * s)));
            r.removeFromBottom (std::max (16, juce::roundToInt (24.0f * s)));
            if (dsp::choiceCount (spec) > 0)
                choice.setBounds (r.withSizeKeepingCentre (std::min (r.getWidth() - 8, juce::roundToInt (120.0f * s)),
                                                           std::clamp (juce::roundToInt (28.0f * s), 20, 34)));
            else if (spec.toggle)
                toggle.setBounds (r.withSizeKeepingCentre (std::min (r.getWidth() - 6, juce::roundToInt (86.0f * s)),
                                                           std::clamp (juce::roundToInt (26.0f * s), 18, 32)));
            else
            {
                const int d = std::max (36, std::min (std::min (r.getWidth(), r.getHeight()) - 2, juce::roundToInt (74.0f * s)));
                knob.setBounds (r.withSizeKeepingCentre (d, d));
            }
        }

        EffectEditor& owner;
        int index;
        dsp::ParamSpec spec;
        Knob knob;
        PillSwitch toggle;
        juce::ComboBox choice;
        bool gateHostMode = false;
        bool filterHostMode = false;
    };

    // =========================================================================
    // Isolated Mr Gate v5.1 Presenter (instantiated ONLY for EffectType::gate)
    // =========================================================================
    namespace
    {
        constexpr int kGateThresholdIdx = 0;
        constexpr int kGateAttackIdx    = 1;
        constexpr int kGateHoldIdx      = 2;
        constexpr int kGateReleaseIdx   = 3;
        constexpr int kGateRangeIdx     = 4;
        constexpr int kGateHistoryCap   = 120;

        [[nodiscard]] juce::String gateUtf8Minus()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92");
        }

        [[nodiscard]] juce::Colour gateFieldSurface() noexcept
        {
            return colour::canvas.interpolatedWith (colour::meterTrack, 0.42f);
        }

        [[nodiscard]] juce::Colour gateSectionHairline() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.17f);
        }

        [[nodiscard]] juce::Colour gateStrokeLine() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.26f);
        }

        [[nodiscard]] bool parseGateNumeric (const juce::String& raw, int paramIdx, double& outVal)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (gateUtf8Minus(), "-");
            const bool isSeconds = (paramIdx == kGateAttackIdx || paramIdx == kGateHoldIdx || paramIdx == kGateReleaseIdx)
                                && s.endsWith ("s") && ! s.endsWith ("ms");
            s = s.replace ("db", "").replace ("ms", "").replace ("s", "").replace ("+", "").trim();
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
            outVal = isSeconds ? (val * 1000.0) : val;
            return true;
        }
    }

    struct EffectEditor::GatePresenter final
    {
        struct KnobLnf final : public juce::LookAndFeel_V4
        {
            explicit KnobLnf (GatePresenter& p) : presenter (p) {}

            void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                   float startAngle, float endAngle, juce::Slider& s) override
            {
                const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
                const float side = std::min (bounds.getWidth(), bounds.getHeight());
                const float arcRatio = static_cast<float> (s.getProperties().getWithDefault ("gateArcRatio", 0.387));
                const float arcR = side * arcRatio;
                const float scale = arcR / 40.0f; // normalize geometry relative to r=40
                const auto centre = bounds.getCentre();
                const float angle = startAngle + pos * (endAngle - startAngle);
                const int paramIdx = static_cast<int> (s.getProperties().getWithDefault ("gateParamIndex", 0));
                const auto activeCol = presenter.semanticColourForParam (paramIdx);

                const auto& lk = currentLook();
                const juce::Colour dialBase = colour::control.interpolatedWith (colour::text, lk.dark ? 0.035f : -0.02f);
                const juce::Colour shade = colour::canvas.darker (lk.dark ? 0.65f : 0.22f);
                const juce::Colour ringBg = colour::panel.interpolatedWith (colour::text, 0.24f);
                const juce::Colour minorTickCol = gateStrokeLine();
                const juce::Colour majorTickCol = colour::textDim;

                // 1. Perimeter radial ticks (32 intervals at full size; reduced density at compact sizes)
                const int totalTicks = side < 62.0f ? 8 : 32;
                const int majorStride = side < 62.0f ? 2 : 4;
                for (int k = 0; k <= totalTicks; ++k)
                {
                    const bool major = (k % majorStride == 0);
                    const float frac = static_cast<float> (k) / static_cast<float> (totalTicks);
                    const float ta = startAngle + frac * (endAngle - startAngle);
                    const float rIn  = arcR + 4.8f * scale;
                    const float rOut = arcR + (major ? 9.2f : 6.8f) * scale;
                    g.setColour (major ? majorTickCol : minorTickCol);
                    g.drawLine ({ centre.getPointOnCircumference (rIn, ta),
                                  centre.getPointOnCircumference (rOut, ta) },
                                std::max (0.7f, (major ? 1.45f : 0.95f) * scale));
                }

                // 2. 278-degree track arc and active value arc
                const float arcStroke = std::max (1.9f, 4.0f * scale);
                {
                    juce::Path track;
                    track.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
                    g.setColour (ringBg);
                    g.strokePath (track, juce::PathStrokeType (arcStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }
                if (std::abs (angle - startAngle) > 0.01f)
                {
                    juce::Path valArc;
                    valArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, angle, true);
                    g.setColour (activeCol);
                    g.strokePath (valArc, juce::PathStrokeType (arcStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }

                // 3. Cast shadow, metallic bevel, and radial dome
                {
                    const float shR = arcR * 0.93f;
                    const auto shC = centre.translated (0.0f, 2.8f * scale);
                    juce::ColourGradient shGrad (shade.withAlpha (lk.dark ? 0.80f : 0.26f), shC.x, shC.y,
                                                 shade.withAlpha (0.0f), shC.x + shR, shC.y, true);
                    g.setGradientFill (shGrad);
                    g.fillEllipse (juce::Rectangle<float> (shR * 2.0f, shR * 2.0f).withCentre (shC));
                }
                {
                    const float outerR = arcR * 0.89f;
                    g.setColour (shade);
                    g.fillEllipse (juce::Rectangle<float> (outerR * 2.0f, outerR * 2.0f).withCentre (centre));

                    const float alloyR = arcR * 0.865f;
                    juce::ColourGradient alloyGrad (dialBase.interpolatedWith (colour::text, 0.36f), centre.x, centre.y - alloyR,
                                                    dialBase.interpolatedWith (colour::text, 0.22f), centre.x, centre.y + alloyR, false);
                    alloyGrad.addColour (0.35, dialBase.interpolatedWith (colour::text, 0.08f));
                    alloyGrad.addColour (0.68, dialBase.interpolatedWith (shade, 0.50f));
                    g.setGradientFill (alloyGrad);
                    g.fillEllipse (juce::Rectangle<float> (alloyR * 2.0f, alloyR * 2.0f).withCentre (centre));

                    const float midR = arcR * 0.82f;
                    g.setColour (dialBase);
                    g.fillEllipse (juce::Rectangle<float> (midR * 2.0f, midR * 2.0f).withCentre (centre));

                    const float faceR = arcR * 0.77f;
                    juce::ColourGradient faceGrad (dialBase.brighter (lk.dark ? 0.14f : 0.35f),
                                                   centre.x - faceR * 0.12f, centre.y - faceR * 0.44f,
                                                   dialBase.interpolatedWith (shade, lk.dark ? 0.45f : 0.18f),
                                                   centre.x + faceR * 0.65f, centre.y + faceR * 0.72f, true);
                    faceGrad.addColour (0.50, dialBase);
                    g.setGradientFill (faceGrad);
                    g.fillEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre));
                    g.setColour (shade.withAlpha (0.85f));
                    g.drawEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre), std::max (0.6f, 0.8f * scale));

                    const float rimR = arcR * 0.73f;
                    g.setColour (dialBase.interpolatedWith (colour::text, 0.12f));
                    g.drawEllipse (juce::Rectangle<float> (rimR * 2.0f, rimR * 2.0f).withCentre (centre), std::max (0.5f, 0.8f * scale));

                    if (side >= 66.0f)
                    {
                        g.setColour (dialBase.interpolatedWith (colour::text, 0.13f).withAlpha (0.32f));
                        for (int j = 0; j < 6; ++j)
                        {
                            const float rr = arcR * (0.28f + static_cast<float> (j) * 0.065f);
                            g.drawEllipse (juce::Rectangle<float> (rr * 2.0f, rr * 2.0f).withCentre (centre), 0.35f * scale);
                        }
                    }
                }

                // 4. High-contrast pointer line + value-arc endpoint dot
                {
                    const auto p0 = centre.getPointOnCircumference (arcR * 0.25f, angle);
                    const auto p1 = centre.getPointOnCircumference (arcR * 0.67f, angle);
                    g.setColour (shade.withAlpha (0.9f));
                    g.drawLine ({ p0, p1 }, std::max (1.9f, 3.8f * scale));
                    g.setColour (colour::text);
                    g.drawLine ({ p0, p1 }, std::max (1.3f, 2.5f * scale));

                    const auto dotPt = centre.getPointOnCircumference (arcR, angle);
                    const float dotR = std::max (1.9f, 3.1f * scale);
                    g.setColour (activeCol);
                    g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt));
                    g.setColour (gateFieldSurface());
                    g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt), std::max (0.65f, 0.95f * scale));
                }

                // 5. Keyboard focus ring
                if (s.hasKeyboardFocus (false))
                {
                    const float focusR = arcR + 10.5f * scale;
                    g.setColour (colour::accent);
                    g.drawEllipse (juce::Rectangle<float> (focusR * 2.0f, focusR * 2.0f).withCentre (centre), std::max (1.4f, 1.8f * scale));
                }
            }

            GatePresenter& presenter;
        };

        struct ViewTabButton final : public juce::Component, public juce::SettableTooltipClient
        {
            ViewTabButton (GatePresenter& p, int idx, juce::String lbl, juce::String tip)
                : presenter (p), modeIndex (idx), label (std::move (lbl))
            {
                setWantsKeyboardFocus (true);
                setTitle (label + " view");
                setTooltip (tip);
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat();
                const float s = std::min (r.getHeight() / 30.0f, r.getWidth() / 85.0f);
                const float rad = std::clamp (7.0f * s, 3.5f, 11.0f);
                const bool active = (presenter.viewMode == modeIndex);

                g.setColour (active ? colour::accent : (hovered ? colour::controlHover : colour::control));
                g.fillRoundedRectangle (r, rad);
                g.setColour (hasKeyboardFocus (false) ? colour::accent : (active ? colour::accent : colour::line));
                g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

                const juce::Colour ink = active ? colour::onAccent : colour::textDim;
                const float iconSz = std::clamp (13.0f * s, 8.0f, 18.0f);
                const float padL = std::max (5.0f, 9.0f * s);
                const auto iconBox = juce::Rectangle<float> (r.getX() + padL, r.getCentreY() - iconSz * 0.5f, iconSz, iconSz);

                // Lightweight vector glyph per view matching the v5.1 SVG tabs
                g.setColour (ink);
                juce::Path glyph;
                const float ix = iconBox.getX(), iy = iconBox.getY(), iw = iconBox.getWidth(), ih = iconBox.getHeight();
                if (modeIndex == 0)
                {
                    // Envelope waveform glyph
                    glyph.startNewSubPath (ix + iw * 0.08f, iy + ih * 0.72f);
                    glyph.lineTo (ix + iw * 0.28f, iy + ih * 0.24f);
                    glyph.lineTo (ix + iw * 0.50f, iy + ih * 0.60f);
                    glyph.lineTo (ix + iw * 0.70f, iy + ih * 0.34f);
                    glyph.lineTo (ix + iw * 0.92f, iy + ih * 0.72f);
                }
                else if (modeIndex == 1)
                {
                    // Transfer step curve glyph
                    glyph.startNewSubPath (ix + iw * 0.12f, iy + ih * 0.84f);
                    glyph.lineTo (ix + iw * 0.44f, iy + ih * 0.84f);
                    glyph.lineTo (ix + iw * 0.54f, iy + ih * 0.46f);
                    glyph.lineTo (ix + iw * 0.88f, iy + ih * 0.16f);
                }
                else
                {
                    // History clock/trace glyph
                    glyph.addEllipse (ix + iw * 0.12f, iy + ih * 0.12f, iw * 0.76f, ih * 0.76f);
                    glyph.startNewSubPath (ix + iw * 0.50f, iy + ih * 0.30f);
                    glyph.lineTo (ix + iw * 0.50f, iy + ih * 0.52f);
                    glyph.lineTo (ix + iw * 0.68f, iy + ih * 0.62f);
                }
                g.strokePath (glyph, juce::PathStrokeType (std::max (1.1f, 1.5f * s),
                                                           juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));

                g.setFont (font (std::clamp (12.2f * s, 8.0f, 18.0f), Weight::semibold));
                const auto textBox = juce::Rectangle<float> (iconBox.getRight() + std::max (3.0f, 5.0f * s), r.getY(),
                                                             std::max (10.0f, r.getRight() - iconBox.getRight() - padL), r.getHeight());
                g.drawFittedText (label, textBox.toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
            }

            void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
            void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
            void focusGained (FocusChangeType) override { repaint(); }
            void focusLost (FocusChangeType) override { repaint(); }

            void mouseDown (const juce::MouseEvent&) override
            {
                grabKeyboardFocus();
                presenter.setViewMode (modeIndex);
            }

            bool keyPressed (const juce::KeyPress& k) override
            {
                if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
                {
                    presenter.setViewMode (modeIndex);
                    return true;
                }
                if (k == juce::KeyPress::leftKey)
                {
                    presenter.setViewMode ((modeIndex + 2) % 3);
                    return true;
                }
                if (k == juce::KeyPress::rightKey)
                {
                    presenter.setViewMode ((modeIndex + 1) % 3);
                    return true;
                }
                return false;
            }

            GatePresenter& presenter;
            int modeIndex = 0;
            juce::String label;
            bool hovered = false;
        };

        struct ValueReadout final : public juce::Component, public juce::SettableTooltipClient
        {
            ValueReadout (GatePresenter& p, int idx) : presenter (p), paramIndex (idx)
            {
                const auto& sp = dsp::paramSpecs (dsp::EffectType::gate)[static_cast<size_t> (idx)];
                setWantsKeyboardFocus (true);
                setTitle (juce::String (sp.name) + " value");
                setTooltip (juce::String (sp.name) + " - click or press Enter to type a value (Escape cancels)");
                setMouseCursor (juce::MouseCursor::IBeamCursor);
            }

            void setText (const juce::String& t)
            {
                if (text != t)
                {
                    text = t;
                    repaint();
                }
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat();
                const float s = std::min (r.getWidth() / 96.0f, r.getHeight() / 26.0f);
                const float rad = std::clamp (7.0f * s, 3.5f, 11.0f);

                g.setColour (gateFieldSurface());
                g.fillRoundedRectangle (r, rad);
                const bool focused = hasKeyboardFocus (true) || (inlineEditor != nullptr && inlineEditor->isVisible());
                g.setColour (focused ? colour::accent : (hovered ? gateStrokeLine() : colour::line));
                g.drawRoundedRectangle (r.reduced (0.5f), rad, focused ? 1.5f : 1.0f);

                if (inlineEditor != nullptr && inlineEditor->isVisible())
                    return;

                const auto& lk = currentLook();
                const auto baseCol = presenter.semanticColourForParam (paramIndex);
                const auto ink = presenter.bypassed
                    ? colour::textDim
                    : baseCol.interpolatedWith (colour::text, lk.dark ? 0.30f : 0.14f);

                g.setColour (ink);
                g.setFont (monoFont (std::clamp (13.6f * s, 8.5f, 21.0f)));
                g.drawFittedText (text, getLocalBounds().reduced (std::max (2, juce::roundToInt (4.0f * s)), 0),
                                  juce::Justification::centred, 1, 0.72f);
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
                    presenter.stepParamByKey (paramIndex, +1, k.getModifiers().isShiftDown());
                    return true;
                }
                if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
                {
                    presenter.stepParamByKey (paramIndex, -1, k.getModifiers().isShiftDown());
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
                        (void) presenter.commitValueText (paramIndex, entered);
                    };
                    inlineEditor->onEscapeKey = [this] { dismissEditor(); };
                    inlineEditor->onFocusLost = [this]
                    {
                        if (inlineEditor != nullptr && inlineEditor->isVisible())
                        {
                            const auto entered = inlineEditor->getText();
                            dismissEditor();
                            (void) presenter.commitValueText (paramIndex, entered);
                        }
                    };
                    addChildComponent (*inlineEditor);
                }

                const float s = std::min (static_cast<float> (getWidth()) / 96.0f, static_cast<float> (getHeight()) / 26.0f);
                inlineEditor->setFont (monoFont (std::clamp (13.0f * s, 8.5f, 20.0f)));
                inlineEditor->setColour (juce::TextEditor::backgroundColourId, gateFieldSurface());
                inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
                inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
                inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
                inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
                inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
                inlineEditor->setBounds (getLocalBounds().reduced (2, 1));

                const double curVal = presenter.paramValue (paramIndex);
                const bool oneDec = (paramIndex == kGateThresholdIdx || paramIndex == kGateRangeIdx || curVal < 10.0);
                inlineEditor->setText (juce::String (curVal, oneDec ? 1 : 0), false);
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

            GatePresenter& presenter;
            int paramIndex = 0;
            bool hovered = false;
            juce::String text;
            std::unique_ptr<juce::TextEditor> inlineEditor;
        };

        struct GateGraph final : public juce::Component, public juce::SettableTooltipClient
        {
            explicit GateGraph (GatePresenter& p) : presenter (p)
            {
                setWantsKeyboardFocus (true);
                updateAccessibility();
            }

            void updateAccessibility()
            {
                if (presenter.viewMode == 0)
                {
                    setTitle ("Envelope example graph");
                    setDescription ("Illustrative gate response example. Drag vertically to adjust Threshold; Escape cancels.");
                    setTooltip ("Example gate response - drag vertically to adjust Threshold (Escape cancels)");
                    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
                }
                else if (presenter.viewMode == 1)
                {
                    setTitle ("Transfer curve graph");
                    setDescription ("Steady-state self-keyed transfer response. Drag horizontally to adjust Threshold; Escape cancels.");
                    setTooltip ("Steady-state transfer curve - drag horizontally to adjust Threshold (Escape cancels)");
                    setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
                }
                else
                {
                    setTitle ("Gain reduction history graph");
                    setDescription ("Recent measured gain reduction history. Drag vertically to adjust Range; Escape cancels.");
                    setTooltip ("Gain reduction history - drag vertically to adjust Range (Escape cancels)");
                    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
                }
            }

            [[nodiscard]] juce::Rectangle<float> chartBounds() const noexcept
            {
                const auto r = getLocalBounds().toFloat();
                const float sx = r.getWidth() / 436.0f;
                const float sy = r.getHeight() / 275.0f;
                return { 37.0f * sx, 18.0f * sy, std::max (20.0f, 384.0f * sx), std::max (20.0f, 228.0f * sy) };
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat();
                const float sx = r.getWidth() / 436.0f;
                const float sy = r.getHeight() / 275.0f;
                const float s = std::min (sx, sy);
                const float rad = std::clamp (10.0f * s, 5.0f, 16.0f);

                const auto field = gateFieldSurface();
                const auto gridCol = field.interpolatedWith (colour::text, 0.11f);
                const auto zeroCol = field.interpolatedWith (colour::text, 0.24f);
                const auto accentCol = presenter.bypassed ? colour::textDim : colour::accent;
                const auto gainCol = presenter.bypassed ? colour::textDim : colour::band4;
                const auto keyCol = presenter.bypassed ? colour::textDim : colour::band3;

                g.setColour (field);
                g.fillRoundedRectangle (r, rad);
                g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
                g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

                const auto chart = chartBounds();
                const float X = chart.getX(), Y = chart.getY(), W = chart.getWidth(), H = chart.getHeight();
                const float bot = chart.getBottom();
                const float tickFontSz = std::clamp (10.5f * s, 7.0f, 15.0f);

                if (presenter.viewMode == 0)
                {
                    // ---------------- VIEW 0: ENVELOPE (Illustrative Example) ----------------
                    g.setFont (monoFont (tickFontSz));
                    for (int db = 0; db >= -80; db -= 20)
                    {
                        if (s < 0.65f && (db == -20 || db == -60))
                            continue;
                        const float y = Y + (static_cast<float> (-db) / 80.0f) * H;
                        g.setColour (db == 0 ? zeroCol : gridCol);
                        g.drawLine (X, y, X + W, y, 1.0f);
                        g.setColour (colour::textFaint);
                        const juce::String lbl = db == 0 ? "0" : (gateUtf8Minus() + juce::String (-db));
                        g.drawText (lbl, juce::Rectangle<float> (2.0f * sx, y - 7.0f * sy, X - 7.0f * sx, 14.0f * sy),
                                    juce::Justification::centredRight, false);
                    }
                    for (int sec = 0; sec <= 4; ++sec)
                    {
                        const float x = X + (static_cast<float> (sec) / 4.0f) * W;
                        g.setColour (gridCol);
                        g.drawLine (x, Y, x, bot, 1.0f);
                        g.setColour (colour::textFaint);
                        const auto just = sec == 0 ? juce::Justification::centredLeft
                                        : sec == 4 ? juce::Justification::centredRight
                                                   : juce::Justification::centred;
                        g.drawText (juce::String (sec) + "s",
                                    juce::Rectangle<float> (x - (sec == 0 ? 0.0f : sec == 4 ? 26.0f * sx : 14.0f * sx),
                                                            bot + 4.0f * sy, 28.0f * sx, 15.0f * sy),
                                    just, false);
                    }

                    presenter.ensureExampleCache();
                    const auto& keyPts = presenter.exampleKeyDb;
                    const auto& gainPts = presenter.exampleGainDb;
                    const int n = static_cast<int> (keyPts.size());
                    if (n >= 2)
                    {
                        auto yDb = [&] (float db) -> float
                        {
                            return Y + (std::clamp (-db, 0.0f, 80.0f) / 80.0f) * H;
                        };
                        juce::Path keyLine, keyFill, gainLine, gainFill;
                        keyFill.startNewSubPath (X, bot);
                        gainFill.startNewSubPath (X, bot);
                        for (int i = 0; i < n; ++i)
                        {
                            const float x = X + (static_cast<float> (i) / static_cast<float> (n - 1)) * W;
                            const float ky = yDb (keyPts[static_cast<size_t> (i)]);
                            const float gy = yDb (gainPts[static_cast<size_t> (i)]);
                            if (i == 0)
                            {
                                keyLine.startNewSubPath (x, ky);
                                gainLine.startNewSubPath (x, gy);
                            }
                            else
                            {
                                keyLine.lineTo (x, ky);
                                gainLine.lineTo (x, gy);
                            }
                            keyFill.lineTo (x, ky);
                            gainFill.lineTo (x, gy);
                        }
                        keyFill.lineTo (X + W, bot);
                        keyFill.closeSubPath();
                        gainFill.lineTo (X + W, bot);
                        gainFill.closeSubPath();

                        {
                            juce::Graphics::ScopedSaveState clipState (g);
                            g.reduceClipRegion (chart.toNearestInt());
                            g.setColour (keyCol.withAlpha (presenter.bypassed ? 0.08f : 0.17f));
                            g.fillPath (keyFill);
                            g.setColour (keyCol.withAlpha (presenter.bypassed ? 0.30f : 0.62f));
                            g.strokePath (keyLine, juce::PathStrokeType (std::max (1.0f, 1.3f * s)));

                            g.setColour (gainCol.withAlpha (presenter.bypassed ? 0.07f : 0.14f));
                            g.fillPath (gainFill);
                            g.setColour (gainCol);
                            g.strokePath (gainLine, juce::PathStrokeType (std::max (1.4f, 2.2f * s),
                                                                          juce::PathStrokeType::curved,
                                                                          juce::PathStrokeType::rounded));
                        }
                    }

                    // Dashed horizontal Threshold line + endpoint handles
                    const float thr = presenter.paramValue (kGateThresholdIdx);
                    const float thrY = Y + (std::clamp (-thr, 0.0f, 80.0f) / 80.0f) * H;
                    const float dash[2] { std::max (3.0f, 5.0f * s), std::max (2.5f, 4.0f * s) };
                    juce::Path dashed;
                    dashed.startNewSubPath (X, thrY);
                    dashed.lineTo (X + W, thrY);
                    juce::Path stroked;
                    juce::PathStrokeType (std::max (1.3f, 1.8f * s)).createDashedStroke (stroked, dashed, dash, 2);
                    g.setColour (accentCol);
                    g.fillPath (stroked);

                    const float dotR = std::max (2.6f, 4.1f * s);
                    for (float dx : { X, X + W })
                    {
                        g.setColour (accentCol);
                        g.fillEllipse (dx - dotR, thrY - dotR, dotR * 2.0f, dotR * 2.0f);
                        g.setColour (field);
                        g.drawEllipse (dx - dotR, thrY - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.9f, 1.4f * s));
                    }
                }
                else if (presenter.viewMode == 1)
                {
                    // ---------------- VIEW 1: TRANSFER (Steady-State Self-Keyed) ----------------
                    g.setFont (monoFont (tickFontSz));
                    for (int db = 0; db >= -160; db -= 40)
                    {
                        if (s < 0.65f && (db == -40 || db == -120))
                            continue;
                        const float y = Y + (static_cast<float> (-db) / 160.0f) * H;
                        g.setColour (db == 0 ? zeroCol : gridCol);
                        g.drawLine (X, y, X + W, y, 1.0f);
                        g.setColour (colour::textFaint);
                        const juce::String lbl = db == 0 ? "0" : (gateUtf8Minus() + juce::String (-db));
                        g.drawText (lbl, juce::Rectangle<float> (1.0f * sx, y - 7.0f * sy, X - 6.0f * sx, 14.0f * sy),
                                    juce::Justification::centredRight, false);
                    }
                    for (int db = -80; db <= 0; db += 20)
                    {
                        if (s < 0.65f && (db == -60 || db == -20))
                            continue;
                        const float x = X + (static_cast<float> (db + 80) / 80.0f) * W;
                        g.setColour (db == 0 ? zeroCol : gridCol);
                        g.drawLine (x, Y, x, bot, 1.0f);
                        g.setColour (colour::textFaint);
                        const juce::String lbl = db == 0 ? "0" : (gateUtf8Minus() + juce::String (-db));
                        const auto just = db == -80 ? juce::Justification::centredLeft
                                        : db == 0   ? juce::Justification::centredRight
                                                    : juce::Justification::centred;
                        g.drawText (lbl, juce::Rectangle<float> (x - (db == -80 ? 0.0f : db == 0 ? 24.0f * sx : 16.0f * sx),
                                                                 bot + 4.0f * sy, 32.0f * sx, 15.0f * sy),
                                    just, false);
                    }

                    auto xIn  = [&] (float db) -> float { return X + (std::clamp (db + 80.0f, 0.0f, 80.0f) / 80.0f) * W; };
                    auto yOut = [&] (float db) -> float { return Y + (std::clamp (-db, 0.0f, 160.0f) / 160.0f) * H; };

                    const float thr = presenter.paramValue (kGateThresholdIdx);
                    const float rng = presenter.paramValue (kGateRangeIdx);
                    const float tx = xIn (thr);

                    // 1:1 unity reference (dashed)
                    {
                        const float dash[2] { std::max (2.5f, 4.0f * s), std::max (2.5f, 4.0f * s) };
                        juce::Path unity;
                        unity.startNewSubPath (xIn (-80.0f), yOut (-80.0f));
                        unity.lineTo (xIn (0.0f), yOut (0.0f));
                        juce::Path stroked;
                        juce::PathStrokeType (std::max (0.9f, 1.2f * s)).createDashedStroke (stroked, unity, dash, 2);
                        g.setColour (gateStrokeLine());
                        g.fillPath (stroked);
                    }

                    // Shaded attenuation region + closed branch below Threshold
                    if (thr > -79.95f)
                    {
                        const float closedStartY = yOut (EffectEditor::gateTransferOutputDb (-80.0f, thr, rng));
                        const float closedEndY   = yOut (thr + rng);
                        if (rng < -0.05f)
                        {
                            juce::Path shadePoly;
                            shadePoly.startNewSubPath (xIn (-80.0f), yOut (-80.0f));
                            shadePoly.lineTo (tx, yOut (thr));
                            shadePoly.lineTo (tx, closedEndY);
                            shadePoly.lineTo (xIn (-80.0f), closedStartY);
                            shadePoly.closeSubPath();
                            g.setColour (gainCol.withAlpha (presenter.bypassed ? 0.07f : 0.14f));
                            g.fillPath (shadePoly);
                        }
                        g.setColour (gainCol);
                        g.drawLine (xIn (-80.0f), closedStartY, tx, closedEndY, std::max (1.6f, 2.5f * s));
                    }

                    // Open branch at/above Threshold (output = input)
                    g.setColour (presenter.bypassed ? colour::textDim : colour::text);
                    g.drawLine (tx, yOut (thr), xIn (0.0f), yOut (0.0f), std::max (1.6f, 2.5f * s));

                    // Dashed vertical Threshold line
                    {
                        const float dash[2] { std::max (3.0f, 5.0f * s), std::max (2.5f, 4.0f * s) };
                        juce::Path vline;
                        vline.startNewSubPath (tx, Y);
                        vline.lineTo (tx, bot);
                        juce::Path stroked;
                        juce::PathStrokeType (std::max (1.2f, 1.7f * s)).createDashedStroke (stroked, vline, dash, 2);
                        g.setColour (accentCol);
                        g.fillPath (stroked);
                    }

                    // Discontinuity endpoints: hollow circle on closed side, filled circle on open side
                    const float dotR = std::max (2.8f, 4.4f * s);
                    if (rng < -0.05f)
                    {
                        const float cy = yOut (thr + rng);
                        g.setColour (field);
                        g.fillEllipse (tx - dotR, cy - dotR, dotR * 2.0f, dotR * 2.0f);
                        g.setColour (gainCol);
                        g.drawEllipse (tx - dotR, cy - dotR, dotR * 2.0f, dotR * 2.0f, std::max (1.3f, 2.0f * s));
                    }
                    {
                        const float oy = yOut (thr);
                        g.setColour (accentCol);
                        g.fillEllipse (tx - dotR, oy - dotR, dotR * 2.0f, dotR * 2.0f);
                        g.setColour (field);
                        g.drawEllipse (tx - dotR, oy - dotR, dotR * 2.0f, dotR * 2.0f, std::max (1.0f, 1.5f * s));
                    }

                    // Subtle self-keyed note when external sidechain Key is routed
                    if (presenter.hasExternalKey() && s >= 0.65f)
                    {
                        g.setColour (colour::textFaint);
                        g.setFont (font (std::clamp (10.0f * s, 7.5f, 13.0f), Weight::medium));
                        g.drawText ("Self-keyed guide",
                                    juce::Rectangle<float> (X + W - 116.0f * sx, Y + 4.0f * sy, 112.0f * sx, 14.0f * sy),
                                    juce::Justification::centredRight, true);
                    }
                }
                else
                {
                    // ---------------- VIEW 2: HISTORY (120-sample measured GR ring) ----------------
                    g.setFont (monoFont (tickFontSz));
                    for (int db = 0; db >= -80; db -= 20)
                    {
                        if (s < 0.65f && (db == -20 || db == -60))
                            continue;
                        const float y = Y + (static_cast<float> (-db) / 80.0f) * H;
                        g.setColour (db == 0 ? zeroCol : gridCol);
                        g.drawLine (X, y, X + W, y, 1.0f);
                        g.setColour (colour::textFaint);
                        const juce::String lbl = db == 0 ? "0" : (gateUtf8Minus() + juce::String (-db));
                        g.drawText (lbl, juce::Rectangle<float> (2.0f * sx, y - 7.0f * sy, X - 7.0f * sx, 14.0f * sy),
                                    juce::Justification::centredRight, false);
                    }
                    const bool reduced = setup::reducedMotionEnabled();
                    const juce::String xLabels[5] {
                        gateUtf8Minus() + "4s", gateUtf8Minus() + "3s", gateUtf8Minus() + "2s",
                        gateUtf8Minus() + "1s", reduced ? "Paused" : "Now"
                    };
                    for (int i = 0; i < 5; ++i)
                    {
                        const float x = X + (static_cast<float> (i) / 4.0f) * W;
                        g.setColour (gridCol);
                        g.drawLine (x, Y, x, bot, 1.0f);
                        g.setColour (colour::textFaint);
                        const auto just = i == 0 ? juce::Justification::centredLeft
                                        : i == 4 ? juce::Justification::centredRight
                                                 : juce::Justification::centred;
                        g.drawText (xLabels[i],
                                    juce::Rectangle<float> (x - (i == 0 ? 0.0f : i == 4 ? 38.0f * sx : 18.0f * sx),
                                                            bot + 4.0f * sy, 40.0f * sx, 15.0f * sy),
                                    just, false);
                    }

                    auto yDb = [&] (float db) -> float
                    {
                        return Y + (std::clamp (-db, 0.0f, 80.0f) / 80.0f) * H;
                    };

                    // Plot valid measured history spans; leave missing samples strictly blank
                    const auto& ring = presenter.historyRing;
                    bool anyValid = false;
                    {
                        juce::Graphics::ScopedSaveState clipState (g);
                        g.reduceClipRegion (chart.toNearestInt());

                        if (reduced)
                        {
                            // Calm static summary under Reduced Motion: show latest valid sample as a flat bar
                            std::optional<float> latest;
                            for (int i = kGateHistoryCap - 1; i >= 0; --i)
                            {
                                if (ring[static_cast<size_t> (i)].has_value())
                                {
                                    latest = ring[static_cast<size_t> (i)];
                                    break;
                                }
                            }
                            if (latest.has_value())
                            {
                                anyValid = true;
                                const float ly = yDb (*latest);
                                g.setColour (gainCol.withAlpha (0.16f));
                                g.fillRect (juce::Rectangle<float> (X, Y, W, std::max (0.0f, ly - Y)));
                                g.setColour (gainCol);
                                g.drawLine (X, ly, X + W, ly, std::max (1.4f, 2.1f * s));
                            }
                        }
                        else
                        {
                            int segStart = -1;
                            auto flushSegment = [&] (int startIdx, int endIdx)
                            {
                                if (startIdx < 0 || endIdx < startIdx)
                                    return;
                                anyValid = true;
                                juce::Path line, fill;
                                const float x0 = X + (static_cast<float> (startIdx) / static_cast<float> (kGateHistoryCap - 1)) * W;
                                fill.startNewSubPath (x0, Y);
                                for (int k = startIdx; k <= endIdx; ++k)
                                {
                                    const float x = X + (static_cast<float> (k) / static_cast<float> (kGateHistoryCap - 1)) * W;
                                    const float y = yDb (*ring[static_cast<size_t> (k)]);
                                    if (k == startIdx)
                                        line.startNewSubPath (x, y);
                                    else
                                        line.lineTo (x, y);
                                    fill.lineTo (x, y);
                                }
                                const float xEnd = X + (static_cast<float> (endIdx) / static_cast<float> (kGateHistoryCap - 1)) * W;
                                fill.lineTo (xEnd, Y);
                                fill.closeSubPath();

                                if (endIdx > startIdx)
                                {
                                    g.setColour (gainCol.withAlpha (presenter.bypassed ? 0.08f : 0.22f));
                                    g.fillPath (fill);
                                    g.setColour (gainCol);
                                    g.strokePath (line, juce::PathStrokeType (std::max (1.4f, 2.2f * s),
                                                                              juce::PathStrokeType::curved,
                                                                              juce::PathStrokeType::rounded));
                                }
                                else
                                {
                                    const float y0 = yDb (*ring[static_cast<size_t> (startIdx)]);
                                    g.setColour (gainCol);
                                    g.fillEllipse (x0 - 2.0f * s, y0 - 2.0f * s, 4.0f * s, 4.0f * s);
                                }
                            };

                            for (int i = 0; i < kGateHistoryCap; ++i)
                            {
                                if (ring[static_cast<size_t> (i)].has_value())
                                {
                                    if (segStart < 0)
                                        segStart = i;
                                }
                                else if (segStart >= 0)
                                {
                                    flushSegment (segStart, i - 1);
                                    segStart = -1;
                                }
                            }
                            if (segStart >= 0)
                                flushSegment (segStart, kGateHistoryCap - 1);
                        }
                    }

                    // Dashed horizontal Range line + left endpoint circle
                    const float rng = presenter.paramValue (kGateRangeIdx);
                    const float rngY = yDb (rng);
                    {
                        const float dash[2] { std::max (3.0f, 5.0f * s), std::max (2.5f, 4.0f * s) };
                        juce::Path dashed;
                        dashed.startNewSubPath (X, rngY);
                        dashed.lineTo (X + W, rngY);
                        juce::Path stroked;
                        juce::PathStrokeType (std::max (1.2f, 1.7f * s)).createDashedStroke (stroked, dashed, dash, 2);
                        g.setColour (accentCol);
                        g.fillPath (stroked);

                        const float dotR = std::max (2.6f, 4.1f * s);
                        g.setColour (accentCol);
                        g.fillEllipse (X - dotR, rngY - dotR, dotR * 2.0f, dotR * 2.0f);
                        g.setColour (field);
                        g.drawEllipse (X - dotR, rngY - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.9f, 1.4f * s));
                    }

                    if (! anyValid && s >= 0.65f)
                    {
                        g.setColour (colour::textFaint);
                        g.setFont (font (std::clamp (11.5f * s, 8.5f, 14.0f), Weight::medium));
                        g.drawText (presenter.bypassed ? "Bypassed" : "Waiting for audio telemetry",
                                    chart, juce::Justification::centred, true);
                    }
                }
            }

            void focusGained (FocusChangeType) override { repaint(); }
            void focusLost (FocusChangeType) override { repaint(); }

            void mouseDown (const juce::MouseEvent& ev) override
            {
                grabKeyboardFocus();
                presenter.beginGraphDrag();
                applyPointer (ev.position);
            }

            void mouseDrag (const juce::MouseEvent& ev) override
            {
                if (presenter.graphDragging)
                    applyPointer (ev.position);
            }

            void mouseUp (const juce::MouseEvent&) override
            {
                if (presenter.graphDragging)
                    presenter.endGraphDrag (false);
            }

            bool keyPressed (const juce::KeyPress& k) override
            {
                if (k == juce::KeyPress::escapeKey && presenter.graphDragging)
                {
                    presenter.endGraphDrag (true);
                    return true;
                }
                const bool fine = k.getModifiers().isShiftDown();
                if (presenter.viewMode == 0)
                {
                    if (k == juce::KeyPress::upKey)   { presenter.stepParamByKey (kGateThresholdIdx, +1, fine); return true; }
                    if (k == juce::KeyPress::downKey) { presenter.stepParamByKey (kGateThresholdIdx, -1, fine); return true; }
                }
                else if (presenter.viewMode == 1)
                {
                    if (k == juce::KeyPress::rightKey || k == juce::KeyPress::upKey)   { presenter.stepParamByKey (kGateThresholdIdx, +1, fine); return true; }
                    if (k == juce::KeyPress::leftKey  || k == juce::KeyPress::downKey) { presenter.stepParamByKey (kGateThresholdIdx, -1, fine); return true; }
                }
                else
                {
                    if (k == juce::KeyPress::upKey)   { presenter.stepParamByKey (kGateRangeIdx, +1, fine); return true; }
                    if (k == juce::KeyPress::downKey) { presenter.stepParamByKey (kGateRangeIdx, -1, fine); return true; }
                }
                return false;
            }

            void applyPointer (juce::Point<float> pt)
            {
                const auto c = chartBounds();
                const float nx = std::clamp ((pt.x - c.getX()) / std::max (1.0f, c.getWidth()), 0.0f, 1.0f);
                const float ny = std::clamp ((pt.y - c.getY()) / std::max (1.0f, c.getHeight()), 0.0f, 1.0f);
                presenter.updateGraphDrag (nx, ny);
            }

            GatePresenter& presenter;
        };

        explicit GatePresenter (EffectEditor& o) : owner (o), knobLnf (*this)
        {
            const std::array<double, 5> arcRatios {
                48.0 / 124.0, // Threshold: r=48 in 124x124
                31.0 /  84.0, // Attack:    r=31 in 84x84
                31.0 /  84.0, // Hold:      r=31 in 84x84
                31.0 /  84.0, // Release:   r=31 in 84x84
                35.0 /  92.0  // Range:     r=35 in 92x92
            };
            const float startRad = juce::degreesToRadians (221.0f);
            const float endRad   = juce::degreesToRadians (499.0f);

            for (int i = 0; i < 5 && i < owner.cells.size(); ++i)
            {
                auto* c = owner.cells[i];
                c->gateHostMode = true;
                c->knob.setRotaryParameters (startRad, endRad, true);
                c->knob.getProperties().set ("gateParamIndex", i);
                c->knob.getProperties().set ("gateArcRatio", arcRatios[static_cast<size_t> (i)]);
                c->knob.setLookAndFeel (&knobLnf);
                c->knob.setWantsKeyboardFocus (true);
            }

            viewTabs[0] = std::make_unique<ViewTabButton> (*this, 0, "Envelope", "Illustrative envelope response (Example) - drag Threshold vertically");
            viewTabs[1] = std::make_unique<ViewTabButton> (*this, 1, "Transfer", "Steady-state self-keyed transfer curve - drag Threshold horizontally");
            viewTabs[2] = std::make_unique<ViewTabButton> (*this, 2, "History",  "Recent measured gain reduction history - drag Range vertically");
            for (auto& tab : viewTabs)
                owner.addAndMakeVisible (*tab);

            graph = std::make_unique<GateGraph> (*this);
            owner.addAndMakeVisible (*graph);

            for (int i = 0; i < 5; ++i)
            {
                readouts[static_cast<size_t> (i)] = std::make_unique<ValueReadout> (*this, i);
                owner.addAndMakeVisible (*readouts[static_cast<size_t> (i)]);
            }

            // Explicit logical keyboard focus order: Left (Threshold, Range) -> Center (Tabs, Graph) -> Right (Attack, Hold, Release)
            if (owner.cells.size() >= 5)
            {
                owner.cells[kGateThresholdIdx]->knob.setExplicitFocusOrder (10);
                readouts[kGateThresholdIdx]->setExplicitFocusOrder (11);
                owner.cells[kGateRangeIdx]->knob.setExplicitFocusOrder (12);
                readouts[kGateRangeIdx]->setExplicitFocusOrder (13);
                viewTabs[0]->setExplicitFocusOrder (14);
                viewTabs[1]->setExplicitFocusOrder (15);
                viewTabs[2]->setExplicitFocusOrder (16);
                graph->setExplicitFocusOrder (17);
                owner.cells[kGateAttackIdx]->knob.setExplicitFocusOrder (18);
                readouts[kGateAttackIdx]->setExplicitFocusOrder (19);
                owner.cells[kGateHoldIdx]->knob.setExplicitFocusOrder (20);
                readouts[kGateHoldIdx]->setExplicitFocusOrder (21);
                owner.cells[kGateReleaseIdx]->knob.setExplicitFocusOrder (22);
                readouts[kGateReleaseIdx]->setExplicitFocusOrder (23);
            }
        }

        ~GatePresenter()
        {
            for (auto* c : owner.cells)
                c->knob.setLookAndFeel (nullptr);
        }

        [[nodiscard]] juce::Colour semanticColourForParam (int paramIdx) const noexcept
        {
            if (bypassed)
                return colour::textDim;
            if (paramIdx == kGateThresholdIdx)
                return colour::accent;
            if (paramIdx == kGateRangeIdx)
                return colour::band4;
            return colour::band2; // Attack, Hold, Release
        }

        [[nodiscard]] float paramValue (int paramIdx) const noexcept
        {
            if (paramIdx >= 0 && paramIdx < owner.cells.size())
                return static_cast<float> (owner.cells[paramIdx]->knob.getValue());
            const auto& specs = dsp::paramSpecs (dsp::EffectType::gate);
            if (paramIdx >= 0 && paramIdx < static_cast<int> (specs.size()))
                return owner.readParam (specs[static_cast<size_t> (paramIdx)].id, specs[static_cast<size_t> (paramIdx)].defaultValue);
            return 0.0f;
        }

        [[nodiscard]] bool hasExternalKey() const noexcept
        {
            if (const auto* e = owner.studio.project().findEffect (owner.effectId))
                return e->sidechain > 0;
            return false;
        }

        void setViewMode (int next)
        {
            const int clamped = std::clamp (next, 0, 2);
            if (viewMode == clamped)
                return;
            if (graphDragging)
                endGraphDrag (false);
            viewMode = clamped;
            if (graph != nullptr)
            {
                graph->updateAccessibility();
                graph->repaint();
            }
            for (auto& tab : viewTabs)
                if (tab != nullptr)
                    tab->repaint();
            owner.repaint (visualBounds());
        }

        void refreshFromModel()
        {
            const auto* e = owner.studio.project().findEffect (owner.effectId);
            bypassed = (e != nullptr && e->bypassed);
            for (int i = 0; i < 5; ++i)
                if (readouts[static_cast<size_t> (i)] != nullptr)
                    readouts[static_cast<size_t> (i)]->setText (EffectEditor::formatGateParamValue (i, paramValue (i)));
            if (graph != nullptr)
                graph->repaint();
        }

        void lookAndFeelChanged()
        {
            for (auto* c : owner.cells)
                c->knob.setLookAndFeel (&knobLnf);
            for (auto& tab : viewTabs)
                if (tab != nullptr) tab->repaint();
            for (auto& ro : readouts)
                if (ro != nullptr) ro->repaint();
            if (graph != nullptr)
                graph->repaint();
        }

        void syncReadoutForParam (int idx)
        {
            if (idx >= 0 && idx < 5 && readouts[static_cast<size_t> (idx)] != nullptr)
                readouts[static_cast<size_t> (idx)]->setText (EffectEditor::formatGateParamValue (idx, paramValue (idx)));
            if (graph != nullptr)
                graph->repaint();
        }

        bool commitValueText (int paramIdx, const juce::String& rawText)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::gate);
            if (paramIdx < 0 || paramIdx >= static_cast<int> (specs.size()))
                return false;
            double parsed = 0.0;
            if (! parseGateNumeric (rawText, paramIdx, parsed))
                return false;
            const auto& sp = specs[static_cast<size_t> (paramIdx)];
            const float clamped = std::clamp (static_cast<float> (parsed), sp.min, sp.max);
            const int ch = owner.channel();
            owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, true);
            if (auto* e = owner.effect())
                e->params[sp.id] = clamped;
            owner.studio.changed();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, false);
            return true;
        }

        void stepParamByKey (int paramIdx, int dir, bool fine)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::gate);
            if (paramIdx < 0 || paramIdx >= static_cast<int> (specs.size()))
                return;
            const auto& sp = specs[static_cast<size_t> (paramIdx)];
            float delta = 1.0f;
            if (paramIdx == kGateThresholdIdx || paramIdx == kGateRangeIdx)
                delta = fine ? 0.1f : 1.0f;
            else if (paramIdx == kGateAttackIdx)
                delta = fine ? 0.1f : 0.5f;
            else if (paramIdx == kGateHoldIdx)
                delta = fine ? 1.0f : 5.0f;
            else
                delta = fine ? 1.0f : 10.0f;

            const float next = std::clamp (paramValue (paramIdx) + static_cast<float> (dir) * delta, sp.min, sp.max);
            const int ch = owner.channel();
            owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, true);
            if (auto* e = owner.effect())
                e->params[sp.id] = next;
            owner.studio.changed();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, false);
        }

        void beginGraphDrag()
        {
            if (graphDragging)
                return;
            graphDragParamIdx = (viewMode == 2) ? kGateRangeIdx : kGateThresholdIdx;
            graphDragStartVal = paramValue (graphDragParamIdx);
            graphDragging = true;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::gate)[static_cast<size_t> (graphDragParamIdx)];
            owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, sp.id, true);
        }

        void updateGraphDrag (float normX, float normY)
        {
            if (! graphDragging)
                return;
            const float cx = std::clamp (normX, 0.0f, 1.0f);
            const float cy = std::clamp (normY, 0.0f, 1.0f);
            float rawVal = 0.0f;
            if (viewMode == 1)
                rawVal = -80.0f + 80.0f * cx; // Transfer: horizontal Threshold (-80..0 dB)
            else
                rawVal = -80.0f * cy;         // Envelope (Threshold) / History (Range): vertical (0..-80 dB)
            const float snapped = std::round (rawVal * 10.0f) * 0.1f;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::gate)[static_cast<size_t> (graphDragParamIdx)];
            const float clamped = std::clamp (snapped, sp.min, sp.max);
            owner.edit ([id = sp.id, clamped] (model::Effect& e) { e.params[id] = clamped; }, false);
        }

        void endGraphDrag (bool cancel)
        {
            if (! graphDragging)
                return;
            const int pIdx = graphDragParamIdx;
            const float restoreVal = graphDragStartVal;
            graphDragging = false;
            const auto& sp = dsp::paramSpecs (dsp::EffectType::gate)[static_cast<size_t> (pIdx)];
            if (cancel)
                owner.edit ([id = sp.id, restoreVal] (model::Effect& e) { e.params[id] = restoreVal; }, false);
            owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, sp.id, false);
        }

        void pushHistorySample (std::optional<float> sampleDb)
        {
            if (sampleDb.has_value() && ! std::isfinite (*sampleDb))
                sampleDb = std::nullopt;
            for (int i = 0; i < kGateHistoryCap - 1; ++i)
                historyRing[static_cast<size_t> (i)] = historyRing[static_cast<size_t> (i + 1)];
            historyRing[kGateHistoryCap - 1] = sampleDb;
            if (viewMode == 2 && graph != nullptr)
                graph->repaint();
        }

        void clearHistory()
        {
            historyRing.fill (std::nullopt);
            if (viewMode == 2 && graph != nullptr)
                graph->repaint();
        }

        [[nodiscard]] int historyValidCount() const noexcept
        {
            int count = 0;
            for (const auto& v : historyRing)
                if (v.has_value())
                    ++count;
            return count;
        }

        void onTimerTick (float grDb, bool hasLive, bool isBypassed)
        {
            bypassed = isBypassed;
            if (! previewHistoryOverride)
            {
                if (! setup::reducedMotionEnabled())
                    pushHistorySample ((! isBypassed && hasLive) ? std::optional<float> (grDb) : std::nullopt);
                else if (! isBypassed && hasLive)
                    historyRing[kGateHistoryCap - 1] = grDb;
            }
        }

        // Deterministic off-audio-thread 4-second drum fixture matching Mr-Gate-v5.1.html example()
        void ensureExampleCache() const
        {
            const std::array<float, 5> cur {
                paramValue (kGateThresholdIdx),
                paramValue (kGateAttackIdx),
                paramValue (kGateHoldIdx),
                paramValue (kGateReleaseIdx),
                paramValue (kGateRangeIdx)
            };
            if (exampleCacheValid && cur == cachedExampleParams)
                return;
            cachedExampleParams = cur;
            exampleCacheValid = true;

            const float thrLin = std::pow (10.0f, cur[0] / 20.0f);
            const float rngLin = std::pow (10.0f, cur[4] / 20.0f);
            constexpr float dt = 0.5f; // ms
            constexpr int N = 8000;    // 4000 ms
            constexpr int bins = 800;  // 10 steps per bin -> 5 ms per point
            const float envC = 1.0f - std::exp (-dt / 5.0f);
            const float atkC = 1.0f - std::exp (-dt / std::max (0.1f, cur[1]));
            const float relC = 1.0f - std::exp (-dt / std::max (5.0f, cur[3]));
            const int holdSteps = juce::roundToInt (cur[2] / dt);

            struct Hit { float tMs, peakDb, decayMs; };
            constexpr Hit hits[5] {
                {  110.0f,  -8.0f, 260.0f },
                {  980.0f, -17.0f, 205.0f },
                { 1570.0f, -39.0f, 140.0f },
                { 1990.0f,  -6.0f, 300.0f },
                { 2590.0f, -13.0f, 170.0f }
            };

            exampleKeyDb.assign (bins, -80.0f);
            exampleGainDb.assign (bins, cur[4]);

            float env = 0.0f;
            float gain = rngLin;
            int holdLeft = 0;

            for (int i = 0; i < N; ++i)
            {
                const float t = static_cast<float> (i) * dt;
                float peak = std::pow (10.0f, -55.0f / 20.0f) * (0.85f + 0.15f * std::sin (t * 0.017f));
                for (const auto& h : hits)
                {
                    const float d = t - h.tMs;
                    if (d >= 0.0f && d < h.decayMs * 6.0f)
                        peak = std::max (peak, std::pow (10.0f, h.peakDb / 20.0f) * std::exp (-d / h.decayMs));
                }
                env = peak > env ? peak : (env + (peak - env) * envC);
                if (env >= thrLin)
                    holdLeft = holdSteps;
                else if (holdLeft > 0)
                    --holdLeft;
                const bool open = (env >= thrLin) || (holdLeft > 0);
                const float target = open ? 1.0f : rngLin;
                gain += (target - gain) * (target > gain ? atkC : relC);

                if (i % 10 == 0)
                {
                    const size_t b = static_cast<size_t> (i / 10);
                    exampleKeyDb[b]  = std::max (-80.0f, 20.0f * std::log10 (std::max (1.0e-5f, env)));
                    exampleGainDb[b] = std::max (-80.0f, 20.0f * std::log10 (std::max (1.0e-5f, gain)));
                }
            }
        }

        [[nodiscard]] juce::Rectangle<int> visualBounds() const noexcept
        {
            const auto b = owner.getLocalBounds();
            const float sx = static_cast<float> (b.getWidth()) / 960.0f;
            const float sy = static_cast<float> (b.getHeight()) / 508.0f;
            return { b.getX() + juce::roundToInt (206.0f * sx),
                     b.getY() + juce::roundToInt (79.0f * sy),
                     std::max (40, juce::roundToInt (540.0f * sx)),
                     std::max (40, juce::roundToInt (377.0f * sy)) };
        }

        void layout (juce::Rectangle<int> bounds, float /*scale*/)
        {
            const float sx = static_cast<float> (bounds.getWidth()) / 960.0f;
            const float sy = static_cast<float> (bounds.getHeight()) / 508.0f;
            auto rx = [&] (float x, float y, float w, float h) -> juce::Rectangle<int>
            {
                return { bounds.getX() + juce::roundToInt (x * sx),
                         bounds.getY() + juce::roundToInt (y * sy),
                         std::max (14, juce::roundToInt (w * sx)),
                         std::max (14, juce::roundToInt (h * sy)) };
            };
            auto sqCentered = [&] (float cx, float cy, float size) -> juce::Rectangle<int>
            {
                const int d = std::max (28, juce::roundToInt (size * std::min (sx, sy)));
                return juce::Rectangle<int> (d, d).withCentre ({ bounds.getX() + juce::roundToInt (cx * sx),
                                                                 bounds.getY() + juce::roundToInt (cy * sy) });
            };

            // Left column (GATE): Threshold (large r=48) & Range (secondary r=35)
            if (owner.cells.size() >= 5)
            {
                owner.cells[kGateThresholdIdx]->setBounds (sqCentered (106.0f, 199.0f, 124.0f));
                owner.cells[kGateRangeIdx]->setBounds     (sqCentered (106.0f, 365.0f,  92.0f));
                owner.cells[kGateAttackIdx]->setBounds    (sqCentered (804.0f, 174.0f,  84.0f));
                owner.cells[kGateHoldIdx]->setBounds      (sqCentered (804.0f, 284.0f,  84.0f));
                owner.cells[kGateReleaseIdx]->setBounds   (sqCentered (804.0f, 394.0f,  84.0f));
            }

            readouts[kGateThresholdIdx]->setBounds (rx ( 51.0f, 262.0f, 110.0f, 26.0f));
            readouts[kGateRangeIdx]->setBounds     (rx ( 51.0f, 415.0f, 110.0f, 26.0f));
            readouts[kGateAttackIdx]->setBounds    (rx (845.0f, 176.0f,  86.0f, 26.0f));
            readouts[kGateHoldIdx]->setBounds      (rx (845.0f, 286.0f,  86.0f, 26.0f));
            readouts[kGateReleaseIdx]->setBounds   (rx (845.0f, 396.0f,  86.0f, 26.0f));

            // Center column: View switcher tabs + Interactive Graph
            viewTabs[0]->setBounds (rx (218.0f, 90.0f, 99.0f, 30.0f));
            viewTabs[1]->setBounds (rx (323.0f, 90.0f, 90.0f, 30.0f));
            viewTabs[2]->setBounds (rx (419.0f, 90.0f, 85.0f, 30.0f));
            graph->setBounds       (rx (218.0f, 131.0f, 436.0f, 275.0f));
        }

        void paint (juce::Graphics& g, juce::Rectangle<int> bounds, float /*scale*/) const
        {
            const float sx = static_cast<float> (bounds.getWidth()) / 960.0f;
            const float sy = static_cast<float> (bounds.getHeight()) / 508.0f;
            const float s = std::min (sx, sy);
            auto rf = [&] (float x, float y, float w, float h) -> juce::Rectangle<float>
            {
                return { bounds.getX() + x * sx, bounds.getY() + y * sy, w * sx, h * sy };
            };

            const float cardRad = std::clamp (14.0f * s, 6.0f, 20.0f);
            auto drawCard = [&] (juce::Rectangle<float> r)
            {
                g.setColour (colour::raised);
                g.fillRoundedRectangle (r, cardRad);
                g.setColour (colour::hairline);
                g.drawRoundedRectangle (r.reduced (0.5f), cardRad, 1.0f);
            };

            const auto leftCard   = rf ( 16.0f, 79.0f, 180.0f, 377.0f);
            const auto centerCard = rf (206.0f, 79.0f, 540.0f, 377.0f);
            const auto rightCard  = rf (756.0f, 79.0f, 188.0f, 377.0f);
            drawCard (leftCard);
            drawCard (centerCard);
            drawCard (rightCard);

            const auto accentCol = bypassed ? colour::textDim : colour::accent;
            const auto timingCol = bypassed ? colour::textDim : colour::band2;
            const auto gainCol   = bypassed ? colour::textDim : colour::band4;
            const auto keyCol    = bypassed ? colour::textDim : colour::band3;

            // ---------------- LEFT CARD: GATE ----------------
            g.setColour (accentCol);
            g.fillRoundedRectangle (rf (32.0f, 97.0f, 20.0f, 3.0f), 1.5f * s);
            tabler::draw (g, tabler::Icon::gauge, rf (60.0f, 91.0f, 14.0f, 14.0f), accentCol, 1.7f);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.5f * s, 8.0f, 16.0f), Weight::semibold));
            g.drawText ("GATE", rf (81.0f, 89.0f, 90.0f, 18.0f), juce::Justification::centredLeft, true);

            g.setColour (colour::text);
            g.setFont (font (std::clamp (13.5f * s, 9.0f, 20.0f), Weight::semibold));
            g.drawText ("Threshold", rf (24.0f, 122.0f, 164.0f, 22.0f), juce::Justification::centred, true);

            g.setColour (gateSectionHairline());
            g.drawLine (bounds.getX() + 32.0f * sx, bounds.getY() + 298.0f * sy,
                        bounds.getX() + 180.0f * sx, bounds.getY() + 298.0f * sy, 1.0f);

            g.setColour (colour::text);
            g.drawText ("Range", rf (24.0f, 304.0f, 164.0f, 22.0f), juce::Justification::centred, true);

            // ---------------- RIGHT CARD: TIMING ----------------
            g.setColour (timingCol);
            g.fillRoundedRectangle (rf (772.0f, 97.0f, 20.0f, 3.0f), 1.5f * s);
            tabler::draw (g, tabler::Icon::waveform, rf (800.0f, 91.0f, 14.0f, 14.0f), timingCol, 1.7f);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.5f * s, 8.0f, 16.0f), Weight::semibold));
            g.drawText ("TIMING", rf (821.0f, 89.0f, 96.0f, 18.0f), juce::Justification::centredLeft, true);

            g.setColour (gateSectionHairline());
            for (float divY : { 230.0f, 340.0f })
                g.drawLine (bounds.getX() + 772.0f * sx, bounds.getY() + divY * sy,
                            bounds.getX() + 928.0f * sx, bounds.getY() + divY * sy, 1.0f);

            g.setColour (colour::text);
            g.setFont (font (std::clamp (13.5f * s, 9.0f, 20.0f), Weight::semibold));
            g.drawText ("Attack",  rf (845.0f, 152.0f, 86.0f, 20.0f), juce::Justification::centred, true);
            g.drawText ("Hold",    rf (845.0f, 262.0f, 86.0f, 20.0f), juce::Justification::centred, true);
            g.drawText ("Release", rf (845.0f, 372.0f, 86.0f, 20.0f), juce::Justification::centred, true);

            // ---------------- CENTER CARD: STATUS, LEGEND & VERTICAL GR METER ----------------
            const bool hasTelemetry = previewMeterOverride.has_value() || owner.hasValidReduction;
            const float activeDb = previewMeterOverride.has_value() ? *previewMeterOverride : owner.reductionDb;

            // Status dot + label (explicitly "Example" in Envelope, "Static" in Transfer, "Live"/"Reduced"/"Waiting" in History)
            juce::String statusLabel;
            juce::Colour statusDot = colour::textDim;
            if (bypassed)
            {
                statusLabel = "Bypassed";
                statusDot = colour::textDim;
            }
            else if (viewMode == 0)
            {
                statusLabel = "Example";
                statusDot = gainCol;
            }
            else if (viewMode == 1)
            {
                statusLabel = "Static";
                statusDot = colour::textDim;
            }
            else
            {
                if (setup::reducedMotionEnabled())
                {
                    statusLabel = "Reduced";
                    statusDot = colour::textDim;
                }
                else if (hasTelemetry || historyValidCount() > 0)
                {
                    statusLabel = "Live";
                    statusDot = gainCol;
                }
                else
                {
                    statusLabel = "Waiting";
                    statusDot = colour::textDim;
                }
            }
            {
                const auto f = font (std::clamp (11.5f * s, 8.0f, 16.0f), Weight::semibold);
                const float tw = juce::GlyphArrangement::getStringWidth (f, statusLabel);
                const float rightEdge = bounds.getX() + 650.0f * sx;
                const float cy = bounds.getY() + 105.0f * sy;
                const float dotR = std::max (2.4f, 3.6f * s);
                const float textX = rightEdge - tw;
                const float dotX = textX - std::max (6.0f, 9.0f * s);
                g.setColour (statusDot);
                g.fillEllipse (dotX - dotR, cy - dotR, dotR * 2.0f, dotR * 2.0f);
                g.setColour (colour::textDim);
                g.setFont (f);
                g.drawText (statusLabel, juce::Rectangle<float> (textX - 2.0f, cy - 10.0f * sy, tw + 6.0f, 20.0f * sy),
                            juce::Justification::centredLeft, false);
            }

            // Meter header "GR / dB"
            g.setColour (colour::textDim);
            g.setFont (monoFont (std::clamp (11.0f * s, 7.5f, 15.0f)));
            g.drawText ("GR / dB", rf (656.0f, 93.0f, 84.0f, 24.0f), juce::Justification::centred, true);

            // Legend row below plot (y = 416..444)
            {
                const float ly = bounds.getY() + 430.0f * sy;
                float lx = bounds.getX() + 220.0f * sx;
                const auto legFont = font (std::clamp (11.5f * s, 7.5f, 15.5f), Weight::medium);
                g.setFont (legFont);
                auto drawSwatch = [&] (const juce::String& name, juce::Colour col, bool dashed)
                {
                    const float swW = std::max (10.0f, 14.0f * sx);
                    if (dashed)
                    {
                        const float d[2] { std::max (2.5f, 3.5f * s), std::max (2.0f, 2.5f * s) };
                        juce::Path p;
                        p.startNewSubPath (lx, ly);
                        p.lineTo (lx + swW, ly);
                        juce::Path sp;
                        juce::PathStrokeType (std::max (1.4f, 2.0f * s)).createDashedStroke (sp, p, d, 2);
                        g.setColour (col);
                        g.fillPath (sp);
                    }
                    else
                    {
                        g.setColour (col);
                        g.drawLine (lx, ly, lx + swW, ly, std::max (1.6f, 2.4f * s));
                    }
                    lx += swW + std::max (4.0f, 6.0f * sx);
                    const float w = juce::GlyphArrangement::getStringWidth (legFont, name) + 4.0f;
                    g.setColour (colour::textDim);
                    g.drawText (name, juce::Rectangle<float> (lx, ly - 9.0f * sy, w, 18.0f * sy),
                                juce::Justification::centredLeft, false);
                    lx += w + std::max (8.0f, 12.0f * sx);
                };

                if (viewMode == 0)
                {
                    drawSwatch ("Key level", keyCol, false);
                    drawSwatch ("Threshold", accentCol, true);
                    drawSwatch ("Gate gain", gainCol, false);
                }
                else if (viewMode == 1)
                {
                    drawSwatch ("Closed", gainCol, false);
                    drawSwatch ("Threshold", accentCol, true);
                    drawSwatch ("Open", bypassed ? colour::textDim : colour::text, false);
                }
                else
                {
                    drawSwatch ("Gain reduction", gainCol, false);
                    drawSwatch ("Range", accentCol, true);
                }

                // Right-aligned interaction hint (if room permits)
                const juce::String hint = viewMode == 2 ? "Drag range" : "Drag threshold";
                const float hintRight = bounds.getX() + 652.0f * sx;
                if (hintRight - lx > 66.0f * sx)
                {
                    g.setColour (colour::textFaint);
                    g.setFont (font (std::clamp (11.0f * s, 7.5f, 14.5f), Weight::medium));
                    g.drawText (hint, juce::Rectangle<float> (lx, ly - 9.0f * sy, hintRight - lx, 18.0f * sy),
                                juce::Justification::centredRight, true);
                }
            }

            // Vertical Gain Reduction Meter Well (662, 131, 72 x 275)
            {
                const auto well = rf (662.0f, 131.0f, 72.0f, 275.0f);
                const float wellRad = std::clamp (10.0f * s, 5.0f, 16.0f);
                g.setColour (gateFieldSurface());
                g.fillRoundedRectangle (well, wellRad);
                g.setColour (colour::line);
                g.drawRoundedRectangle (well.reduced (0.5f), wellRad, 1.0f);

                const auto track = rf (675.0f, 149.0f, 21.0f, 228.0f);
                const float trackRad = std::clamp (4.0f * s, 2.0f, 7.0f);
                g.setColour (colour::meterTrack);
                g.fillRoundedRectangle (track, trackRad);

                const float fillFrac = (! bypassed && hasTelemetry) ? EffectEditor::gateMeterFillFraction (activeDb) : 0.0f;
                if (fillFrac > 0.0005f)
                {
                    juce::Graphics::ScopedSaveState clipState (g);
                    juce::Path trackClip;
                    trackClip.addRoundedRectangle (track, trackRad);
                    g.reduceClipRegion (trackClip);

                    const float fillH = track.getHeight() * fillFrac;
                    juce::ColourGradient fillGrad (gainCol, track.getCentreX(), track.getY(),
                                                   accentCol, track.getCentreX(), track.getBottom(), false);
                    g.setGradientFill (fillGrad);
                    g.fillRect (juce::Rectangle<float> (track.getX(), track.getY(), track.getWidth(), fillH));
                }

                // 40 subtle horizontal segment dividers across meter track
                const int segs = s < 0.7f ? 20 : 40;
                g.setColour (gateFieldSurface().withAlpha (0.58f));
                for (int i = 1; i < segs; ++i)
                {
                    const float y = track.getY() + (static_cast<float> (i) / static_cast<float> (segs)) * track.getHeight();
                    g.drawLine (track.getX(), y, track.getRight(), y, std::max (0.6f, 0.9f * s));
                }

                g.setColour (colour::line);
                g.drawRoundedRectangle (track.reduced (0.5f), trackRad, 1.0f);

                // Scale ticks 0..-80 dB every 10 dB (20 dB steps at compact scale)
                g.setFont (monoFont (std::clamp (9.8f * s, 6.8f, 14.0f)));
                const int stepDb = s < 0.72f ? 20 : 10;
                for (int db = 0; db <= 80; db += stepDb)
                {
                    const float y = track.getY() + (static_cast<float> (db) / 80.0f) * track.getHeight();
                    g.setColour (db == 0 ? gateStrokeLine() : colour::line);
                    g.drawLine (bounds.getX() + 699.0f * sx, y, bounds.getX() + 703.0f * sx, y, 1.0f);
                    g.setColour (colour::textFaint);
                    g.drawText (juce::String (db),
                                juce::Rectangle<float> (bounds.getX() + 705.0f * sx, y - 6.0f * sy, 26.0f * sx, 12.0f * sy),
                                juce::Justification::centredLeft, false);
                }

                // Numeric GR readout pill (657, 416, 82 x 28)
                const auto grPill = rf (657.0f, 416.0f, 82.0f, 28.0f);
                const float pillRad = std::clamp (7.0f * s, 3.5f, 11.0f);
                g.setColour (gateFieldSurface());
                g.fillRoundedRectangle (grPill, pillRad);
                const bool overRange = (! bypassed && hasTelemetry && std::isfinite (activeDb) && activeDb < -80.0f);
                g.setColour (overRange ? colour::warning : colour::line);
                g.drawRoundedRectangle (grPill.reduced (0.5f), pillRad, overRange ? 1.3f : 1.0f);

                const auto grText = EffectEditor::formatGateGainReduction (activeDb, bypassed, hasTelemetry);
                const auto& lk = currentLook();
                const juce::Colour grInk = (bypassed || ! hasTelemetry)
                    ? colour::textDim
                    : overRange ? colour::warning
                                : gainCol.interpolatedWith (colour::text, lk.dark ? 0.30f : 0.14f);
                g.setColour (grInk);
                g.setFont (monoFont (std::clamp (13.0f * s, 8.0f, 19.0f)));
                g.drawFittedText (grText, grPill.reduced (3.0f * s, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.72f);
            }
        }

        EffectEditor& owner;
        KnobLnf knobLnf;
        std::array<std::unique_ptr<ViewTabButton>, 3> viewTabs;
        std::unique_ptr<GateGraph> graph;
        std::array<std::unique_ptr<ValueReadout>, 5> readouts;

        int viewMode = 0; // 0 = Envelope (Example), 1 = Transfer (Static), 2 = History (Live)
        bool bypassed = false;
        bool graphDragging = false;
        int graphDragParamIdx = kGateThresholdIdx;
        float graphDragStartVal = -50.0f;

        std::array<std::optional<float>, kGateHistoryCap> historyRing {};
        std::optional<float> previewMeterOverride;
        bool previewHistoryOverride = false;

        mutable bool exampleCacheValid = false;
        mutable std::array<float, 5> cachedExampleParams {};
        mutable std::vector<float> exampleKeyDb;
        mutable std::vector<float> exampleGainDb;
    };

    // =========================================================================
    // Isolated Mr Low-pass filter v5.1 Presenter (ONLY for EffectType::filter)
    // =========================================================================
    namespace
    {
        constexpr int kFilterCutoffIdx    = 0;
        constexpr int kFilterResonanceIdx = 1;
        constexpr int kFilterSteepIdx     = 2;
        constexpr int kFilterMixIdx       = 3;

        [[nodiscard]] juce::String filterUtf8Minus()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92");
        }

        [[nodiscard]] juce::Colour filterFieldSurface() noexcept
        {
            return colour::canvas.interpolatedWith (colour::meterTrack, 0.42f);
        }

        [[nodiscard]] juce::Colour filterSectionHairline() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.17f);
        }

        [[nodiscard]] juce::Colour filterStrokeLine() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.26f);
        }

        [[nodiscard]] juce::Colour filterSignalColour (bool bypassed) noexcept
        {
            if (bypassed)
                return colour::textDim;
            const auto& lk = currentLook();
            return lk.dark ? colour::band6 : colour::band6.interpolatedWith (colour::text, 0.50f);
        }

        [[nodiscard]] juce::Colour filterCyanColour (bool bypassed) noexcept
        {
            if (bypassed)
                return colour::textDim;
            const auto& lk = currentLook();
            return lk.dark ? colour::band4 : colour::band4.interpolatedWith (colour::text, 0.42f);
        }

        [[nodiscard]] juce::Colour filterMintColour (bool bypassed) noexcept
        {
            if (bypassed)
                return colour::textDim;
            const auto& lk = currentLook();
            return lk.dark ? colour::band5 : colour::band5.interpolatedWith (colour::text, 0.32f);
        }

        [[nodiscard]] bool parseFilterNumeric (const juce::String& raw, int paramIdx, double& outVal)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (filterUtf8Minus(), "-");
            if (s.isEmpty())
                return false;

            if (paramIdx == kFilterSteepIdx)
            {
                if (s == "12" || s.startsWith ("12")) { outVal = 0.0; return true; }
                if (s == "24" || s.startsWith ("24")) { outVal = 1.0; return true; }
                return false;
            }

            bool isKhz = false;
            if (paramIdx == kFilterCutoffIdx)
            {
                if (s.endsWith ("khz"))
                {
                    isKhz = true;
                    s = s.dropLastCharacters (3).trim();
                }
                else if (s.endsWith ("hz"))
                {
                    s = s.dropLastCharacters (2).trim();
                }
                else if (s.endsWith ("k"))
                {
                    isKhz = true;
                    s = s.dropLastCharacters (1).trim();
                }
            }
            else if (paramIdx == kFilterResonanceIdx)
            {
                if (s.startsWith ("q"))
                    s = s.substring (1).trim();
            }
            else if (paramIdx == kFilterMixIdx)
            {
                if (s.endsWith ("%"))
                    s = s.dropLastCharacters (1).trim();
            }

            s = s.replace ("+", "").trim();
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

            if (paramIdx == kFilterCutoffIdx)
                outVal = isKhz ? (val * 1000.0) : val;
            else if (paramIdx == kFilterMixIdx)
                outVal = val / 100.0;
            else
                outVal = val;
            return true;
        }

        [[nodiscard]] juce::String formatFilterEditableValue (int paramIdx, double val)
        {
            if (paramIdx == kFilterCutoffIdx)
            {
                const double rounded = std::round (val * 100.0) / 100.0;
                if (std::abs (rounded - std::round (rounded)) < 0.005)
                    return juce::String (juce::roundToInt (rounded));
                return juce::String (rounded, 2);
            }
            if (paramIdx == kFilterResonanceIdx)
            {
                // Preserve full stored precision (e.g. 0.7071) so editing does not quantize Q
                auto s = juce::String (val, 4);
                while (s.containsChar ('.') && s.endsWithChar ('0') && s.length() - s.indexOfChar ('.') > 3)
                    s = s.dropLastCharacters (1);
                return s;
            }
            if (paramIdx == kFilterMixIdx)
                return juce::String (juce::roundToInt (val * 100.0));
            return val >= 0.5 ? "24" : "12";
        }
    }

    struct EffectEditor::FilterPresenter final
    {
        struct KnobLnf final : public juce::LookAndFeel_V4
        {
            explicit KnobLnf (FilterPresenter& p) : presenter (p) {}

            void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                   float startAngle, float endAngle, juce::Slider& s) override
            {
                const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
                const float side = std::min (bounds.getWidth(), bounds.getHeight());
                const float arcRatio = static_cast<float> (s.getProperties().getWithDefault ("filterArcRatio", 37.0 / 98.0));
                const float arcR = side * arcRatio;
                const float scale = arcR / 40.0f;
                const auto centre = bounds.getCentre();
                const float angle = startAngle + pos * (endAngle - startAngle);
                const int paramIdx = static_cast<int> (s.getProperties().getWithDefault ("filterParamIndex", 0));
                const auto activeCol = presenter.semanticColourForParam (paramIdx);

                const auto& lk = currentLook();
                const juce::Colour dialBase = colour::control.interpolatedWith (colour::text, lk.dark ? 0.035f : -0.02f);
                const juce::Colour shade = colour::canvas.darker (lk.dark ? 0.65f : 0.22f);
                const juce::Colour ringBg = colour::panel.interpolatedWith (colour::text, 0.23f);
                const juce::Colour minorTickCol = filterStrokeLine();
                const juce::Colour majorTickCol = colour::textDim;

                // 1. Perimeter radial ticks (32 intervals at full size, 8 at compact size)
                const int totalTicks = side < 60.0f ? 8 : 32;
                const int majorStride = side < 60.0f ? 2 : 4;
                for (int k = 0; k <= totalTicks; ++k)
                {
                    const bool major = (k % majorStride == 0);
                    const float frac = static_cast<float> (k) / static_cast<float> (totalTicks);
                    const float ta = startAngle + frac * (endAngle - startAngle);
                    const float rIn  = arcR + 4.3f * scale;
                    const float rOut = arcR + (major ? 9.5f : 6.4f) * scale;
                    g.setColour (major ? majorTickCol : minorTickCol);
                    g.drawLine ({ centre.getPointOnCircumference (rIn, ta),
                                  centre.getPointOnCircumference (rOut, ta) },
                                std::max (0.7f, (major ? 1.5f : 1.0f) * scale));
                }

                // 2. 278-degree track arc and active value arc
                const float arcStroke = std::max (1.9f, 4.0f * scale);
                {
                    juce::Path track;
                    track.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
                    g.setColour (ringBg);
                    g.strokePath (track, juce::PathStrokeType (arcStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }
                if (std::abs (angle - startAngle) > 0.01f)
                {
                    juce::Path valArc;
                    valArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, angle, true);
                    g.setColour (activeCol);
                    g.strokePath (valArc, juce::PathStrokeType (arcStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }

                // 3. Cast shadow, alloy bevel, radial face dome, subtle concentric grooves
                {
                    const float shR = arcR * 0.95f;
                    const auto shC = centre.translated (0.0f, 3.0f * scale);
                    juce::ColourGradient shGrad (shade.withAlpha (lk.dark ? 0.85f : 0.25f), shC.x, shC.y,
                                                 shade.withAlpha (0.0f), shC.x + shR, shC.y, true);
                    g.setGradientFill (shGrad);
                    g.fillEllipse (juce::Rectangle<float> (shR * 2.0f, shR * 2.0f).withCentre (shC));
                }
                {
                    const float outerR = arcR * 0.90f;
                    g.setColour (shade);
                    g.fillEllipse (juce::Rectangle<float> (outerR * 2.0f, outerR * 2.0f).withCentre (centre));

                    const float alloyR = arcR * 0.87f;
                    juce::ColourGradient alloyGrad (dialBase.interpolatedWith (colour::text, 0.39f), centre.x, centre.y - alloyR,
                                                    dialBase.interpolatedWith (colour::text, 0.24f), centre.x, centre.y + alloyR, false);
                    alloyGrad.addColour (0.33, dialBase.interpolatedWith (colour::text, 0.08f));
                    alloyGrad.addColour (0.67, dialBase.interpolatedWith (shade, 0.50f));
                    g.setGradientFill (alloyGrad);
                    g.fillEllipse (juce::Rectangle<float> (alloyR * 2.0f, alloyR * 2.0f).withCentre (centre));

                    const float midR = arcR * 0.82f;
                    g.setColour (dialBase);
                    g.fillEllipse (juce::Rectangle<float> (midR * 2.0f, midR * 2.0f).withCentre (centre));

                    const float faceR = arcR * 0.77f;
                    juce::ColourGradient faceGrad (dialBase.brighter (lk.dark ? 0.15f : 0.35f),
                                                   centre.x - faceR * 0.10f, centre.y - faceR * 0.44f,
                                                   dialBase.interpolatedWith (shade, lk.dark ? 0.45f : 0.18f),
                                                   centre.x + faceR * 0.65f, centre.y + faceR * 0.72f, true);
                    faceGrad.addColour (0.50, dialBase);
                    g.setGradientFill (faceGrad);
                    g.fillEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre));
                    g.setColour (shade.withAlpha (0.85f));
                    g.drawEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre), std::max (0.6f, 0.8f * scale));

                    const float rimR = arcR * 0.73f;
                    g.setColour (dialBase.interpolatedWith (colour::text, 0.12f));
                    g.drawEllipse (juce::Rectangle<float> (rimR * 2.0f, rimR * 2.0f).withCentre (centre), std::max (0.5f, 0.9f * scale));

                    if (side >= 66.0f)
                    {
                        g.setColour (dialBase.interpolatedWith (colour::text, 0.13f).withAlpha (0.32f));
                        for (int j = 0; j < 9; ++j)
                        {
                            const float rr = (10.0f + static_cast<float> (j) * 2.0f) * scale;
                            g.drawEllipse (juce::Rectangle<float> (rr * 2.0f, rr * 2.0f).withCentre (centre), 0.30f * scale);
                        }
                    }
                }

                // 4. High-contrast pointer line + value-arc endpoint dot
                {
                    const auto p0 = centre.getPointOnCircumference (arcR * 0.24f, angle);
                    const auto p1 = centre.getPointOnCircumference (arcR * 0.68f, angle);
                    g.setColour (shade.withAlpha (0.92f));
                    g.drawLine ({ p0, p1 }, std::max (1.9f, 4.0f * scale));
                    g.setColour (colour::text);
                    g.drawLine ({ p0, p1 }, std::max (1.3f, 2.8f * scale));

                    const auto dotPt = centre.getPointOnCircumference (arcR, angle);
                    const float dotR = std::max (1.9f, 3.25f * scale);
                    g.setColour (activeCol);
                    g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt));
                    g.setColour (filterFieldSurface());
                    g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt), std::max (0.65f, 1.1f * scale));
                }

                // 5. Keyboard focus ring
                if (s.hasKeyboardFocus (false))
                {
                    const float focusR = arcR + 10.5f * scale;
                    g.setColour (colour::accent);
                    g.drawEllipse (juce::Rectangle<float> (focusR * 2.0f, focusR * 2.0f).withCentre (centre), std::max (1.4f, 1.8f * scale));
                }
            }

            FilterPresenter& presenter;
        };

        struct ViewTabButton final : public juce::Component, public juce::SettableTooltipClient
        {
            ViewTabButton (FilterPresenter& p, int idx, juce::String lbl, juce::String tip)
                : presenter (p), modeIndex (idx), label (std::move (lbl))
            {
                setWantsKeyboardFocus (true);
                setTitle ("Display " + label);
                setTooltip (tip);
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat();
                const float s = std::min (r.getHeight() / 28.0f, r.getWidth() / 56.0f);
                const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);
                const bool active = (presenter.viewMode == modeIndex);

                const auto activeFill = colour::panel.interpolatedWith (colour::accent, 0.145f);
                g.setColour (active ? activeFill : (hovered ? colour::controlHover : colour::raised));
                g.fillRoundedRectangle (r, rad);
                const bool focused = hasKeyboardFocus (false);
                g.setColour (focused ? colour::accent : (active ? colour::accent : filterSectionHairline()));
                g.drawRoundedRectangle (r.reduced (0.5f), rad, (focused || active) ? 1.35f : 1.0f);

                g.setColour (active ? colour::accent : colour::text);
                g.setFont (font (std::clamp (12.5f * s, 8.0f, 18.0f), Weight::semibold));
                g.drawFittedText (label, getLocalBounds().reduced (std::max (2, juce::roundToInt (4.0f * s)), 0),
                                  juce::Justification::centred, 1, 0.72f);
            }

            void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
            void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
            void focusGained (FocusChangeType) override { repaint(); }
            void focusLost (FocusChangeType) override { repaint(); }

            void mouseDown (const juce::MouseEvent&) override
            {
                grabKeyboardFocus();
                presenter.setViewMode (modeIndex);
            }

            bool keyPressed (const juce::KeyPress& k) override
            {
                if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
                {
                    presenter.setViewMode (modeIndex);
                    return true;
                }
                if (k == juce::KeyPress::leftKey)
                {
                    presenter.setViewMode ((modeIndex + 2) % 3);
                    return true;
                }
                if (k == juce::KeyPress::rightKey)
                {
                    presenter.setViewMode ((modeIndex + 1) % 3);
                    return true;
                }
                return false;
            }

            FilterPresenter& presenter;
            int modeIndex = 0;
            juce::String label;
            bool hovered = false;
        };

        struct SlopeOptionButton final : public juce::Component, public juce::SettableTooltipClient
        {
            SlopeOptionButton (FilterPresenter& p, bool steepOpt)
                : presenter (p), isSteepOption (steepOpt)
            {
                setWantsKeyboardFocus (true);
                setTitle (isSteepOption ? "24 dB per octave" : "12 dB per octave");
                setDescription (isSteepOption ? "Steep 24 dB per octave two-stage low-pass slope"
                                              : "Standard 12 dB per octave single-stage low-pass slope");
                setTooltip (isSteepOption ? "24 dB/oct (two cascaded filter stages)"
                                          : "12 dB/oct (single resonant biquad stage)");
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat();
                const float sx = r.getWidth() / 94.0f;
                const float sy = r.getHeight() / 58.0f;
                const float s = std::min (sx, sy);
                const float rad = std::clamp (7.0f * s, 3.5f, 12.0f);

                const bool steepActive = presenter.paramValue (kFilterSteepIdx) >= 0.5f;
                const bool selected = (steepActive == isSteepOption);
                const auto accentCol = presenter.bypassed ? colour::textDim : colour::accent;
                const auto fillCol = selected
                    ? colour::panel.interpolatedWith (accentCol, 0.115f)
                    : (hovered ? colour::controlHover : filterFieldSurface());
                const auto borderCol = hasKeyboardFocus (false)
                    ? colour::accent
                    : (selected ? accentCol : filterStrokeLine());
                const auto inkCol = selected ? accentCol : colour::text;

                g.setColour (fillCol);
                g.fillRoundedRectangle (r, rad);
                g.setColour (borderCol);
                g.drawRoundedRectangle (r.reduced (0.5f), rad, (selected || hasKeyboardFocus (false)) ? 1.45f : 1.0f);

                // Distinct low-pass roll-off vector glyph (exact SVG paths scaled to button bounds)
                // 12 dB/oct: M26 14 h15 q6 0 10 3 l19 10  (gentler roll-off)
                // 24 dB/oct: M26 14 h15 q6 0 10 3 l7 10   (steeper roll-off)
                juce::Path glyph;
                const float gx0 = r.getX() + 26.0f * sx;
                const float gy0 = r.getY() + 14.0f * sy;
                glyph.startNewSubPath (gx0, gy0);
                glyph.lineTo (gx0 + 15.0f * sx, gy0);
                glyph.quadraticTo (gx0 + 21.0f * sx, gy0, gx0 + 25.0f * sx, gy0 + 3.0f * sy);
                glyph.lineTo (gx0 + (isSteepOption ? 32.0f : 44.0f) * sx, gy0 + 13.0f * sy);
                g.setColour (inkCol);
                g.strokePath (glyph, juce::PathStrokeType (std::max (1.3f, 2.1f * s),
                                                           juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));

                g.setFont (font (std::clamp (14.5f * s, 9.0f, 22.0f), Weight::semibold));
                g.drawFittedText (isSteepOption ? "24" : "12",
                                  juce::Rectangle<float> (r.getX(), r.getY() + 31.0f * sy, r.getWidth(), 22.0f * sy).toNearestInt(),
                                  juce::Justification::centred, 1, 0.75f);
            }

            void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
            void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
            void focusGained (FocusChangeType) override { repaint(); }
            void focusLost (FocusChangeType) override { repaint(); }

            void mouseDown (const juce::MouseEvent&) override
            {
                grabKeyboardFocus();
                presenter.setSlope (isSteepOption);
            }

            bool keyPressed (const juce::KeyPress& k) override
            {
                if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
                {
                    presenter.setSlope (isSteepOption);
                    return true;
                }
                if (k == juce::KeyPress::leftKey)
                {
                    presenter.setSlope (false);
                    return true;
                }
                if (k == juce::KeyPress::rightKey)
                {
                    presenter.setSlope (true);
                    return true;
                }
                return false;
            }

            FilterPresenter& presenter;
            bool isSteepOption = false;
            bool hovered = false;
        };

        struct ValueReadout final : public juce::Component, public juce::SettableTooltipClient
        {
            ValueReadout (FilterPresenter& p, int idx) : presenter (p), paramIndex (idx)
            {
                const auto& sp = dsp::paramSpecs (dsp::EffectType::filter)[static_cast<size_t> (idx)];
                setWantsKeyboardFocus (true);
                const juce::String unitSuffix = idx == kFilterCutoffIdx ? " (Hz)"
                                              : idx == kFilterResonanceIdx ? " (Q)"
                                              : idx == kFilterMixIdx ? " (%)"
                                                                     : "";
                setTitle (juce::String (sp.name) + " value" + unitSuffix);
                setTooltip (juce::String (sp.name) + " - click or press Enter to type a value (Escape cancels, Delete resets)");
                setMouseCursor (juce::MouseCursor::IBeamCursor);
            }

            void setText (const juce::String& t)
            {
                if (text != t)
                {
                    text = t;
                    repaint();
                }
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat();
                const float s = std::min (r.getWidth() / 97.0f, r.getHeight() / 31.0f);
                const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);

                g.setColour (filterFieldSurface());
                g.fillRoundedRectangle (r, rad);
                const bool focused = hasKeyboardFocus (true) || (inlineEditor != nullptr && inlineEditor->isVisible());
                g.setColour (focused ? colour::accent : (hovered ? filterStrokeLine() : filterSectionHairline()));
                g.drawRoundedRectangle (r.reduced (0.5f), rad, focused ? 1.5f : 1.0f);

                if (inlineEditor != nullptr && inlineEditor->isVisible())
                    return;

                const auto& lk = currentLook();
                const auto baseCol = presenter.semanticColourForParam (paramIndex);
                const auto ink = presenter.bypassed
                    ? colour::textDim
                    : baseCol.interpolatedWith (colour::text, lk.dark ? 0.28f : 0.14f);

                g.setColour (ink);
                g.setFont (monoFont (std::clamp (14.2f * s, 8.5f, 22.0f)));
                g.drawFittedText (text, getLocalBounds().reduced (std::max (2, juce::roundToInt (4.0f * s)), 0),
                                  juce::Justification::centred, 1, 0.72f);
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
                if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)
                {
                    presenter.resetParamToDefault (paramIndex);
                    return true;
                }
                if (k == juce::KeyPress::homeKey)
                {
                    presenter.setParamBoundary (paramIndex, false);
                    return true;
                }
                if (k == juce::KeyPress::endKey)
                {
                    presenter.setParamBoundary (paramIndex, true);
                    return true;
                }
                if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
                {
                    presenter.stepParamByKey (paramIndex, +1, k.getModifiers().isShiftDown());
                    return true;
                }
                if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
                {
                    presenter.stepParamByKey (paramIndex, -1, k.getModifiers().isShiftDown());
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
                        (void) presenter.commitValueText (paramIndex, entered);
                    };
                    inlineEditor->onEscapeKey = [this] { dismissEditor(); };
                    inlineEditor->onFocusLost = [this]
                    {
                        if (inlineEditor != nullptr && inlineEditor->isVisible())
                        {
                            const auto entered = inlineEditor->getText();
                            dismissEditor();
                            (void) presenter.commitValueText (paramIndex, entered);
                        }
                    };
                    addChildComponent (*inlineEditor);
                }

                const float s = std::min (static_cast<float> (getWidth()) / 97.0f, static_cast<float> (getHeight()) / 31.0f);
                inlineEditor->setFont (monoFont (std::clamp (13.6f * s, 8.5f, 20.0f)));
                inlineEditor->setColour (juce::TextEditor::backgroundColourId, filterFieldSurface());
                inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
                inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
                inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
                inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
                inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
                inlineEditor->setBounds (getLocalBounds().reduced (2, 1));

                const double curVal = presenter.paramValue (paramIndex);
                inlineEditor->setText (formatFilterEditableValue (paramIndex, curVal), false);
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

            FilterPresenter& presenter;
            int paramIndex = 0;
            bool hovered = false;
            juce::String text;
            std::unique_ptr<juce::TextEditor> inlineEditor;
        };

        struct FilterGraph final : public juce::Component, public juce::SettableTooltipClient
        {
            explicit FilterGraph (FilterPresenter& p) : presenter (p)
            {
                setWantsKeyboardFocus (true);
                setTitle ("Frequency response graph");
                setDescription ("Logarithmic low-pass frequency response from 20 Hz to 20 kHz. Drag horizontally for Cutoff, vertically for Resonance. Shift for fine adjustment, Escape cancels, hover to probe.");
                setTooltip ("Drag horizontally for Cutoff, vertically for Resonance (Shift for fine, Escape cancels, hover to probe)");
                setMouseCursor (juce::MouseCursor::CrosshairCursor);
            }

            // Plot coordinate area inside well (well is 28,122,904x197; plot is 70,135,838x162 => local 42,13,838x162)
            [[nodiscard]] juce::Rectangle<float> plotBounds() const noexcept
            {
                const auto r = getLocalBounds().toFloat();
                const float sx = r.getWidth() / 904.0f;
                const float sy = r.getHeight() / 197.0f;
                return { 42.0f * sx, 13.0f * sy, std::max (20.0f, 838.0f * sx), std::max (20.0f, 162.0f * sy) };
            }

            [[nodiscard]] float freqToX (double hz, juce::Rectangle<float> plot) const noexcept
            {
                return plot.getX() + static_cast<float> (EffectEditor::filterHzToNormX (hz)) * plot.getWidth();
            }

            [[nodiscard]] float dbToYUnclamped (double db, juce::Rectangle<float> plot) const noexcept
            {
                // Guard only against -infinity; NEVER clamp to -48 so viewport clipping leaves no false flat tail
                const double finiteDb = std::isfinite (db) ? std::max (-240.0, db) : -240.0;
                return plot.getY() + static_cast<float> ((24.0 - finiteDb) / 72.0) * plot.getHeight();
            }

            void invalidateCurveCache() noexcept { curveCacheValid = false; }
            void invalidateAllCaches() noexcept { gridCacheValid = false; curveCacheValid = false; }

            void ensureGridCache (juce::Rectangle<float> plot, float s) const
            {
                const bool compact = s < 0.72f;
                if (gridCacheValid
                    && std::abs (cachedGridPlot.getX() - plot.getX()) < 0.05f
                    && std::abs (cachedGridPlot.getY() - plot.getY()) < 0.05f
                    && std::abs (cachedGridPlot.getWidth() - plot.getWidth()) < 0.05f
                    && std::abs (cachedGridPlot.getHeight() - plot.getHeight()) < 0.05f
                    && cachedGridCompact == compact)
                    return;

                cachedGridPlot = plot;
                cachedGridCompact = compact;
                gridCacheValid = true;
                majorGridPath.clear();
                minorGridPath.clear();
                zeroLinePath.clear();

                const float X = plot.getX(), Y = plot.getY(), bottom = plot.getBottom(), right = plot.getRight();

                // Vertical log-frequency grid lines (20 Hz..20 kHz)
                for (int decade = 1; decade <= 3; ++decade)
                {
                    const double base = std::pow (10.0, static_cast<double> (decade));
                    for (int mult = 1; mult <= 9; ++mult)
                    {
                        const double f = base * static_cast<double> (mult);
                        if (f < 20.0)
                            continue;
                        const bool major = (mult == 1 || mult == 2 || mult == 5);
                        if (! major && compact)
                            continue;
                        const float x = freqToX (f, plot);
                        auto& target = major ? majorGridPath : minorGridPath;
                        target.startNewSubPath (x, Y);
                        target.lineTo (x, bottom);
                    }
                }
                majorGridPath.startNewSubPath (right, Y);
                majorGridPath.lineTo (right, bottom);

                // Horizontal dB grid lines (+24 down to -48 every 6 dB; 0 dB emphasized)
                for (int db = 24; db >= -48; db -= 6)
                {
                    const bool isZero = (db == 0);
                    const bool major = (db % 12 == 0);
                    if (! major && compact)
                        continue;
                    const float y = dbToYUnclamped (static_cast<double> (db), plot);
                    auto& target = isZero ? zeroLinePath : (major ? majorGridPath : minorGridPath);
                    target.startNewSubPath (X, y);
                    target.lineTo (right, y);
                }
            }

            void ensureCurveCache (juce::Rectangle<float> plot, float s) const
            {
                const double cutoff = presenter.paramValue (kFilterCutoffIdx);
                const double reso   = presenter.paramValue (kFilterResonanceIdx);
                const bool steep    = presenter.paramValue (kFilterSteepIdx) >= 0.5f;
                const double mix    = presenter.paramValue (kFilterMixIdx);
                const double sr     = presenter.effectiveSampleRate();
                const bool byp      = presenter.bypassed;

                if (curveCacheValid
                    && std::abs (cachedCutoff - cutoff) < 1.0e-6
                    && std::abs (cachedReso - reso) < 1.0e-6
                    && cachedSteep == steep
                    && std::abs (cachedMix - mix) < 1.0e-6
                    && std::abs (cachedSr - sr) < 1.0e-3
                    && cachedBypassed == byp
                    && std::abs (cachedCurveScale - s) < 0.005f
                    && std::abs (cachedCurvePlot.getX() - plot.getX()) < 0.05f
                    && std::abs (cachedCurvePlot.getY() - plot.getY()) < 0.05f
                    && std::abs (cachedCurvePlot.getWidth() - plot.getWidth()) < 0.05f
                    && std::abs (cachedCurvePlot.getHeight() - plot.getHeight()) < 0.05f)
                    return;

                cachedCutoff = cutoff;
                cachedReso = reso;
                cachedSteep = steep;
                cachedMix = mix;
                cachedSr = sr;
                cachedBypassed = byp;
                cachedCurveScale = s;
                cachedCurvePlot = plot;
                curveCacheValid = true;

                outputLinePath.clear();
                outputFillPath.clear();
                wetLinePath.clear();
                wetFillPath.clear();
                wetDashedPath.clear();
                guideDashedPath.clear();

                const double nyquistSafe = sr * 0.45;
                cachedEffectiveCutoff = std::clamp (cutoff, 20.0, std::max (20.0, nyquistSafe));
                const float X = plot.getX(), W = plot.getWidth(), bottom = plot.getBottom();
                const float fcx = freqToX (cachedEffectiveCutoff, plot);

                // Base 640 log-spaced columns + dense local refinement around cutoff & blend notch region
                std::vector<float> xs;
                xs.reserve (860);
                constexpr int baseSteps = 640;
                for (int i = 0; i <= baseSteps; ++i)
                    xs.push_back (X + W * (static_cast<float> (i) / static_cast<float> (baseSteps)));

                xs.push_back (fcx);
                for (int n = -70; n <= 70; ++n)
                {
                    const float rx = fcx + static_cast<float> (n) * (W / 838.0f) * 0.25f;
                    if (rx > X && rx < X + W)
                        xs.push_back (rx);
                }
                if (mix > 0.001 && mix < 0.999)
                {
                    // Additional sampling across the phase-cancellation notch zone [0.7*Fc .. 3.0*Fc]
                    const float notchL = freqToX (std::max (20.0, cachedEffectiveCutoff * 0.7), plot);
                    const float notchR = freqToX (std::min (20000.0, cachedEffectiveCutoff * 3.0), plot);
                    for (int k = 1; k < 64; ++k)
                    {
                        const float rx = notchL + (notchR - notchL) * (static_cast<float> (k) / 64.0f);
                        if (rx > X && rx < X + W)
                            xs.push_back (rx);
                    }
                }
                std::sort (xs.begin(), xs.end());

                const double maxPlotFreq = sr * 0.4995; // Skip frequencies at/above Nyquist if Fs is unusually low
                bool started = false;
                float lastValidX = X;
                float prevX = -1.0e9f;

                for (float px : xs)
                {
                    if (px - prevX < 0.05f)
                        continue;
                    prevX = px;
                    const double normX = std::clamp (static_cast<double> (px - X) / std::max (1.0, static_cast<double> (W)), 0.0, 1.0);
                    const double hz = EffectEditor::filterNormXToHz (normX);
                    if (hz >= maxPlotFreq)
                        break;

                    const auto resp = byp
                        ? FilterResponsePoint { 0.0, 0.0, cachedEffectiveCutoff }
                        : EffectEditor::computeFilterResponse (hz, cutoff, reso, steep, mix, sr);
                    const float outY = dbToYUnclamped (resp.outDb, plot);
                    const float wetY = dbToYUnclamped (resp.wetDb, plot);

                    if (! started)
                    {
                        outputLinePath.startNewSubPath (px, outY);
                        outputFillPath.startNewSubPath (px, bottom);
                        outputFillPath.lineTo (px, outY);
                        wetLinePath.startNewSubPath (px, wetY);
                        wetFillPath.startNewSubPath (px, bottom);
                        wetFillPath.lineTo (px, wetY);
                        started = true;
                    }
                    else
                    {
                        outputLinePath.lineTo (px, outY);
                        outputFillPath.lineTo (px, outY);
                        wetLinePath.lineTo (px, wetY);
                        wetFillPath.lineTo (px, wetY);
                    }
                    lastValidX = px;
                }

                if (started)
                {
                    outputFillPath.lineTo (lastValidX, bottom);
                    outputFillPath.closeSubPath();
                    wetFillPath.lineTo (lastValidX, bottom);
                    wetFillPath.closeSubPath();
                }

                // Precompute dashed paths once per curve invalidation (zero dashed stroke tessellation per paint)
                {
                    const float guideDash[2] { std::max (2.5f, 3.0f * s), std::max (2.5f, 4.0f * s) };
                    juce::Path guide;
                    guide.startNewSubPath (fcx, plot.getY());
                    guide.lineTo (fcx, bottom);
                    juce::PathStrokeType (std::max (0.9f, 1.15f * s)).createDashedStroke (guideDashedPath, guide, guideDash, 2);
                }
                if (started && ! byp)
                {
                    const float wetDash[2] { std::max (3.5f, 5.0f * s), std::max (3.5f, 5.0f * s) };
                    juce::PathStrokeType (std::max (1.2f, 1.65f * s),
                                          juce::PathStrokeType::curved,
                                          juce::PathStrokeType::rounded)
                        .createDashedStroke (wetDashedPath, wetLinePath, wetDash, 2);
                }
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat();
                const float sx = r.getWidth() / 904.0f;
                const float sy = r.getHeight() / 197.0f;
                const float s = std::min (sx, sy);
                const float rad = std::clamp (7.0f * s, 3.5f, 12.0f);

                const auto field = filterFieldSurface();
                const auto gridCol = field.interpolatedWith (colour::text, 0.122f);
                const auto subgridCol = field.interpolatedWith (colour::text, 0.055f);
                const auto zeroCol = filterStrokeLine();
                const auto signalCol = filterSignalColour (presenter.bypassed);
                const auto cyanCol = filterCyanColour (presenter.bypassed);

                // Plot well frame
                g.setColour (field);
                g.fillRoundedRectangle (r, rad);
                const bool focused = hasKeyboardFocus (false);
                g.setColour (focused ? colour::accent : colour::line);
                g.drawRoundedRectangle (r.reduced (0.5f), rad, focused ? 1.6f : 1.0f);

                const auto plot = plotBounds();
                const float X = plot.getX(), Y = plot.getY(), bottom = plot.getBottom();

                ensureGridCache (plot, s);
                ensureCurveCache (plot, s);

                // Draw cached static grid paths
                g.setColour (subgridCol);
                g.strokePath (minorGridPath, juce::PathStrokeType (1.0f));
                g.setColour (gridCol);
                g.strokePath (majorGridPath, juce::PathStrokeType (1.0f));
                g.setColour (zeroCol);
                g.strokePath (zeroLinePath, juce::PathStrokeType (std::max (1.0f, 1.2f * s)));

                // Left dB axis labels (+24, +12, 0, -12, -24, -36, -48; omit odd steps at compact scale)
                const float tickFontSz = std::clamp (11.0f * s, 7.2f, 16.0f);
                g.setFont (monoFont (tickFontSz));
                const bool compactTicks = s < 0.65f;
                for (int db = 24; db >= -48; db -= 12)
                {
                    if (compactTicks && (db == 12 || db == -12 || db == -36))
                        continue;
                    const float y = dbToYUnclamped (static_cast<double> (db), plot);
                    g.setColour (db == 0 ? colour::text : colour::textDim);
                    const juce::String lbl = db > 0 ? ("+" + juce::String (db))
                                           : db < 0 ? (filterUtf8Minus() + juce::String (-db))
                                                    : "0";
                    g.drawText (lbl, juce::Rectangle<float> (1.0f * sx, y - 7.5f * sy, X - 11.0f * sx, 15.0f * sy),
                                juce::Justification::centredRight, false);
                }

                // Bottom log-frequency labels (20..20k Hz; drop minor labels at compact scale to prevent overlap)
                const std::array<double, 13> xTicks {
                    20.0, 30.0, 50.0, 100.0, 200.0, 300.0, 500.0, 1000.0, 2000.0, 3000.0, 5000.0, 10000.0, 20000.0
                };
                g.setColour (colour::textDim);
                for (double f : xTicks)
                {
                    if (s < 0.72f && (f == 30.0 || f == 300.0 || f == 3000.0))
                        continue;
                    if (s < 0.56f && (f == 50.0 || f == 200.0 || f == 2000.0 || f == 5000.0))
                        continue;
                    const float x = freqToX (f, plot);
                    const juce::String lbl = (f >= 20000.0) ? "20k Hz"
                                           : (f >= 1000.0)  ? (juce::String (juce::roundToInt (f / 1000.0)) + "k")
                                                            : juce::String (juce::roundToInt (f));
                    const bool isLeft = (f <= 20.5);
                    const bool isRight = (f >= 19999.5);
                    const auto just = isLeft ? juce::Justification::centredLeft
                                    : isRight ? juce::Justification::centredRight
                                              : juce::Justification::centred;
                    const float bw = isRight ? 54.0f * sx : 34.0f * sx;
                    const float bx = isLeft ? x : (isRight ? (x - bw) : (x - bw * 0.5f));
                    g.drawText (lbl, juce::Rectangle<float> (bx, bottom + 4.0f * sy, bw, 15.0f * sy), just, false);
                }

                const double reqCutoff = presenter.paramValue (kFilterCutoffIdx);
                const double fc = cachedEffectiveCutoff;
                const float fcx = freqToX (fc, plot);
                const bool wetOnly = (presenter.viewMode == 1);
                const bool bothMode = (presenter.viewMode == 2);

                // Clipped curves, gradients, cutoff guide line, and hover probe
                {
                    juce::Graphics::ScopedSaveState clipState (g);
                    g.reduceClipRegion (plot.toNearestInt());

                    const auto& mainFill = wetOnly ? wetFillPath : outputFillPath;
                    const auto& mainLine = wetOnly ? wetLinePath : outputLinePath;
                    const auto mainCol = wetOnly ? cyanCol : signalCol;

                    // Vertical fill gradient under principal response curve
                    juce::ColourGradient fillGrad (mainCol.withAlpha (wetOnly ? 0.23f : 0.26f), plot.getCentreX(), Y,
                                                   mainCol.withAlpha (0.012f), plot.getCentreX(), bottom, false);
                    fillGrad.addColour (0.50, mainCol.withAlpha (wetOnly ? 0.08f : 0.095f));
                    g.setGradientFill (fillGrad);
                    g.fillPath (mainFill);

                    // If requested cutoff exceeds 0.45 * Fs (e.g. 20 kHz at 44.1 kHz), show subtle requested marker
                    if (reqCutoff > fc + 0.5)
                    {
                        const float reqX = freqToX (reqCutoff, plot);
                        if (std::abs (reqX - fcx) >= 1.5f)
                        {
                            g.setColour (colour::textDim.withAlpha (0.45f));
                            g.drawLine (reqX, Y, reqX, bottom, 1.0f);
                        }
                    }

                    // Dashed vertical effective cutoff guide line (cached)
                    g.setColour (cyanCol.withAlpha (0.75f));
                    g.fillPath (guideDashedPath);

                    // Principal response trace (Output in Output/Both; Wet in Wet)
                    g.setColour (mainCol);
                    g.strokePath (mainLine, juce::PathStrokeType (std::max (1.6f, 2.5f * s),
                                                                  juce::PathStrokeType::curved,
                                                                  juce::PathStrokeType::rounded));

                    // In Both mode (when active), overlay cached dashed cyan Wet curve
                    if (bothMode && ! presenter.bypassed)
                    {
                        g.setColour (cyanCol);
                        g.fillPath (wetDashedPath);
                    }

                    // Hover probe hairline & dot (drawn inside clip so clipped curves stay clean)
                    if (presenter.hoverProbeHz.has_value() && ! presenter.graphDragging)
                    {
                        const double pf = *presenter.hoverProbeHz;
                        const double sr = presenter.effectiveSampleRate();
                        if (pf < sr * 0.4995)
                        {
                            const float xp = freqToX (pf, plot);
                            const auto pr = presenter.bypassed
                                ? FilterResponsePoint { 0.0, 0.0, fc }
                                : EffectEditor::computeFilterResponse (pf, reqCutoff,
                                                                       presenter.paramValue (kFilterResonanceIdx),
                                                                       presenter.paramValue (kFilterSteepIdx) >= 0.5f,
                                                                       presenter.paramValue (kFilterMixIdx), sr);
                            const float yp = dbToYUnclamped (wetOnly ? pr.wetDb : pr.outDb, plot);
                            g.setColour (colour::textDim.withAlpha (0.80f));
                            g.drawLine (xp, Y, xp, bottom, 1.0f);
                            const float prR = std::max (2.6f, 4.1f * s);
                            g.setColour (colour::text);
                            g.fillEllipse (xp - prR, yp - prR, prR * 2.0f, prR * 2.0f);
                            g.setColour (field);
                            g.drawEllipse (xp - prR, yp - prR, prR * 2.0f, prR * 2.0f, std::max (1.0f, 1.5f * s));
                        }
                    }
                }

                // Single draggable cutoff node (clamped vertically to plot bounds so it stays visible & grabbable)
                const auto atFc = presenter.bypassed
                    ? FilterResponsePoint { 0.0, 0.0, fc }
                    : EffectEditor::computeFilterResponse (fc, reqCutoff,
                                                           presenter.paramValue (kFilterResonanceIdx),
                                                           presenter.paramValue (kFilterSteepIdx) >= 0.5f,
                                                           presenter.paramValue (kFilterMixIdx),
                                                           presenter.effectiveSampleRate());
                const float nodeY = std::clamp (dbToYUnclamped (wetOnly ? atFc.wetDb : atFc.outDb, plot), Y, bottom);

                const float haloR = std::max (7.5f, 13.0f * s);
                const float ringR = std::max (4.8f, 8.3f * s);
                const float coreR = std::max (2.0f, 3.3f * s);
                g.setColour (field.interpolatedWith (cyanCol, 0.20f));
                g.fillEllipse (fcx - haloR, nodeY - haloR, haloR * 2.0f, haloR * 2.0f);
                g.setColour (cyanCol);
                g.fillEllipse (fcx - ringR, nodeY - ringR, ringR * 2.0f, ringR * 2.0f);
                g.setColour (field);
                g.drawEllipse (fcx - ringR, nodeY - ringR, ringR * 2.0f, ringR * 2.0f, std::max (1.2f, 2.0f * s));
                g.fillEllipse (fcx - coreR, nodeY - coreR, coreR * 2.0f, coreR * 2.0f);

                // Nearby cutoff frequency badge (mirrors left/right at boundaries and vertically clear of node)
                const float tagW = std::max (56.0f, 102.0f * sx);
                const float tagH = std::max (16.0f, 24.0f * sy);
                const float marginX = 12.0f * sx;
                float tagX = (fcx > X + tagW + marginX + 4.0f * sx) ? (fcx - tagW - marginX) : (fcx + marginX);
                tagX = std::clamp (tagX, X + 4.0f * sx, plot.getRight() - tagW - 4.0f * sx);
                const float tagY = (nodeY > Y + 91.0f * sy) ? (Y + 10.0f * sy) : (bottom - tagH - 14.0f * sy);
                const juce::Rectangle<float> tagRect (tagX, tagY, tagW, tagH);
                const float tagRad = std::clamp (6.0f * s, 3.0f, 10.0f);

                g.setColour (field.interpolatedWith (cyanCol, 0.11f));
                g.fillRoundedRectangle (tagRect, tagRad);
                g.setColour (field.interpolatedWith (cyanCol, 0.50f));
                g.drawRoundedRectangle (tagRect.reduced (0.5f), tagRad, 1.0f);

                g.setColour (cyanCol.interpolatedWith (colour::text, 0.34f));
                g.setFont (monoFont (std::clamp (12.3f * s, 8.0f, 17.5f)));
                g.drawFittedText (EffectEditor::formatFilterFrequency (fc), tagRect.reduced (4.0f * s, 0.0f).toNearestInt(),
                                  juce::Justification::centred, 1, 0.72f);
            }

            void focusGained (FocusChangeType) override { repaint(); }
            void focusLost (FocusChangeType) override { repaint(); }

            void mouseMove (const juce::MouseEvent& ev) override
            {
                if (presenter.graphDragging)
                    return;
                const auto plot = plotBounds();
                if (plot.contains (ev.position))
                {
                    const double nx = std::clamp (static_cast<double> (ev.position.x - plot.getX()) / std::max (1.0, static_cast<double> (plot.getWidth())), 0.0, 1.0);
                    presenter.setHoverProbeHz (EffectEditor::filterNormXToHz (nx));
                }
                else
                {
                    presenter.setHoverProbeHz (std::nullopt);
                }
            }

            void mouseExit (const juce::MouseEvent&) override
            {
                if (! presenter.graphDragging)
                    presenter.setHoverProbeHz (std::nullopt);
            }

            void mouseDown (const juce::MouseEvent& ev) override
            {
                if (! ev.mods.isLeftButtonDown())
                    return;
                grabKeyboardFocus();
                const auto plot = plotBounds();
                const float nx = std::clamp ((ev.position.x - plot.getX()) / std::max (1.0f, plot.getWidth()), 0.0f, 1.0f);
                const float ny = std::clamp ((ev.position.y - plot.getY()) / std::max (1.0f, plot.getHeight()), 0.0f, 1.0f);
                presenter.beginGraphDrag (nx, ny, ev.mods.isShiftDown());
            }

            void mouseDrag (const juce::MouseEvent& ev) override
            {
                if (! presenter.graphDragging)
                    return;
                const auto plot = plotBounds();
                const float nx = (ev.position.x - plot.getX()) / std::max (1.0f, plot.getWidth());
                const float ny = (ev.position.y - plot.getY()) / std::max (1.0f, plot.getHeight());
                presenter.updateGraphDrag (nx, ny);
            }

            void mouseUp (const juce::MouseEvent&) override
            {
                if (presenter.graphDragging)
                    presenter.endGraphDrag (false);
            }

            bool keyPressed (const juce::KeyPress& k) override
            {
                if (k == juce::KeyPress::escapeKey && presenter.graphDragging)
                {
                    presenter.endGraphDrag (true);
                    return true;
                }
                const bool fine = k.getModifiers().isShiftDown();
                if (k == juce::KeyPress::leftKey)  { presenter.stepParamByKey (kFilterCutoffIdx, -1, fine); return true; }
                if (k == juce::KeyPress::rightKey) { presenter.stepParamByKey (kFilterCutoffIdx, +1, fine); return true; }
                if (k == juce::KeyPress::upKey)    { presenter.stepParamByKey (kFilterResonanceIdx, +1, fine); return true; }
                if (k == juce::KeyPress::downKey)  { presenter.stepParamByKey (kFilterResonanceIdx, -1, fine); return true; }
                if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
                {
                    if (presenter.readouts[kFilterCutoffIdx] != nullptr)
                        presenter.readouts[kFilterCutoffIdx]->activateEditor();
                    return true;
                }
                if (k == juce::KeyPress::deleteKey)
                {
                    presenter.resetParamToDefault (kFilterCutoffIdx);
                    presenter.resetParamToDefault (kFilterResonanceIdx);
                    return true;
                }
                return false;
            }

            FilterPresenter& presenter;

            mutable bool gridCacheValid = false;
            mutable juce::Rectangle<float> cachedGridPlot {};
            mutable bool cachedGridCompact = false;
            mutable juce::Path majorGridPath, minorGridPath, zeroLinePath;

            mutable bool curveCacheValid = false;
            mutable double cachedCutoff = -1.0, cachedReso = -1.0, cachedMix = -1.0, cachedSr = -1.0;
            mutable double cachedEffectiveCutoff = 20000.0;
            mutable bool cachedSteep = false, cachedBypassed = false;
            mutable float cachedCurveScale = -1.0f;
            mutable juce::Rectangle<float> cachedCurvePlot {};
            mutable juce::Path outputLinePath, outputFillPath, wetLinePath, wetFillPath, wetDashedPath, guideDashedPath;
        };

        explicit FilterPresenter (EffectEditor& o) : owner (o), knobLnf (*this)
        {
            const float startRad = juce::degreesToRadians (221.0f);
            const float endRad   = juce::degreesToRadians (499.0f);

            for (int i = 0; i < 4 && i < owner.cells.size(); ++i)
            {
                auto* c = owner.cells[i];
                c->filterHostMode = true;
                if (i == kFilterSteepIdx)
                {
                    // Replaced by two mutually exclusive 12 / 24 dB/oct buttons
                    c->setVisible (false);
                    continue;
                }
                c->knob.setRotaryParameters (startRad, endRad, true);
                c->knob.getProperties().set ("filterParamIndex", i);
                c->knob.getProperties().set ("filterArcRatio", 37.0 / 98.0);
                c->knob.setLookAndFeel (&knobLnf);
                c->knob.setWantsKeyboardFocus (true);
            }

            viewTabs[0] = std::make_unique<ViewTabButton> (*this, 0, "Output", "Show combined dry/wet output frequency response");
            viewTabs[1] = std::make_unique<ViewTabButton> (*this, 1, "Wet",    "Isolate wet filter response visually (display only)");
            viewTabs[2] = std::make_unique<ViewTabButton> (*this, 2, "Both",   "Overlay solid output and dashed wet filter curves (display only)");
            for (auto& tab : viewTabs)
                owner.addAndMakeVisible (*tab);

            graph = std::make_unique<FilterGraph> (*this);
            owner.addAndMakeVisible (*graph);

            slopeBtns[0] = std::make_unique<SlopeOptionButton> (*this, false);
            slopeBtns[1] = std::make_unique<SlopeOptionButton> (*this, true);
            owner.addAndMakeVisible (*slopeBtns[0]);
            owner.addAndMakeVisible (*slopeBtns[1]);

            for (int idx : { kFilterCutoffIdx, kFilterResonanceIdx, kFilterMixIdx })
            {
                readouts[static_cast<size_t> (idx)] = std::make_unique<ValueReadout> (*this, idx);
                owner.addAndMakeVisible (*readouts[static_cast<size_t> (idx)]);
            }

            // Explicit accessible tab order: View tabs -> Graph -> Cutoff -> Resonance -> Slope 12/24 -> Mix
            viewTabs[0]->setExplicitFocusOrder (10);
            viewTabs[1]->setExplicitFocusOrder (11);
            viewTabs[2]->setExplicitFocusOrder (12);
            graph->setExplicitFocusOrder (13);
            if (owner.cells.size() >= 4)
            {
                owner.cells[kFilterCutoffIdx]->knob.setExplicitFocusOrder (14);
                readouts[kFilterCutoffIdx]->setExplicitFocusOrder (15);
                owner.cells[kFilterResonanceIdx]->knob.setExplicitFocusOrder (16);
                readouts[kFilterResonanceIdx]->setExplicitFocusOrder (17);
                slopeBtns[0]->setExplicitFocusOrder (18);
                slopeBtns[1]->setExplicitFocusOrder (19);
                owner.cells[kFilterMixIdx]->knob.setExplicitFocusOrder (20);
                readouts[kFilterMixIdx]->setExplicitFocusOrder (21);
            }
        }

        ~FilterPresenter()
        {
            for (auto* c : owner.cells)
                c->knob.setLookAndFeel (nullptr);
        }

        [[nodiscard]] double effectiveSampleRate() const noexcept
        {
            if (previewSampleRateOverride.has_value() && std::isfinite (*previewSampleRateOverride) && *previewSampleRateOverride > 100.0)
                return *previewSampleRateOverride;
            const double sr = owner.studio.player().sampleRateInUse();
            return (std::isfinite (sr) && sr > 100.0) ? sr : 48000.0;
        }

        [[nodiscard]] juce::Colour semanticColourForParam (int paramIdx) const noexcept
        {
            if (bypassed)
                return colour::textDim;
            if (paramIdx == kFilterCutoffIdx)
                return filterCyanColour (false);
            if (paramIdx == kFilterMixIdx)
                return filterMintColour (false);
            return colour::accent; // Resonance & Slope
        }

        [[nodiscard]] float paramValue (int paramIdx) const noexcept
        {
            if (paramIdx == kFilterSteepIdx && kFilterSteepIdx < owner.cells.size())
                return owner.cells[kFilterSteepIdx]->toggle.getToggleState() ? 1.0f : 0.0f;
            if (paramIdx >= 0 && paramIdx < owner.cells.size())
                return static_cast<float> (owner.cells[paramIdx]->knob.getValue());
            const auto& specs = dsp::paramSpecs (dsp::EffectType::filter);
            if (paramIdx >= 0 && paramIdx < static_cast<int> (specs.size()))
                return owner.readParam (specs[static_cast<size_t> (paramIdx)].id, specs[static_cast<size_t> (paramIdx)].defaultValue);
            return 0.0f;
        }

        [[nodiscard]] juce::Rectangle<int> responsePanelBounds() const noexcept
        {
            const auto b = owner.getLocalBounds();
            const float sx = static_cast<float> (b.getWidth()) / 960.0f;
            const float sy = static_cast<float> (b.getHeight()) / 508.0f;
            return { b.getX() + juce::roundToInt (16.0f * sx),
                     b.getY() + juce::roundToInt (79.0f * sy),
                     std::max (40, juce::roundToInt (928.0f * sx)),
                     std::max (40, juce::roundToInt (251.0f * sy)) };
        }

        void setViewMode (int next)
        {
            const int clamped = std::clamp (next, 0, 2);
            if (viewMode == clamped)
                return;
            viewMode = clamped;
            for (auto& tab : viewTabs)
                if (tab != nullptr)
                    tab->repaint();
            if (graph != nullptr)
                graph->repaint();
            owner.repaint (responsePanelBounds());
        }

        void setHoverProbeHz (std::optional<double> freqHz)
        {
            if (freqHz.has_value())
                freqHz = std::clamp (*freqHz, 20.0, 20000.0);
            const bool same = (! hoverProbeHz.has_value() && ! freqHz.has_value())
                           || (hoverProbeHz.has_value() && freqHz.has_value() && std::abs (*hoverProbeHz - *freqHz) < 0.05);
            if (same)
                return;
            hoverProbeHz = freqHz;
            if (graph != nullptr)
                graph->repaint();
            owner.repaint (responsePanelBounds());
        }

        void setSlope (bool steep24)
        {
            const bool curSteep = paramValue (kFilterSteepIdx) >= 0.5f;
            if (curSteep == steep24)
                return; // Selecting an already-active slope is a strict no-op
            const float nextVal = steep24 ? 1.0f : 0.0f;
            const int ch = owner.channel();
            owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, "steep", true);
            if (auto* e = owner.effect())
                e->params["steep"] = nextVal;
            owner.studio.changed();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, "steep", false);
        }

        void refreshFromModel()
        {
            const auto* e = owner.studio.project().findEffect (owner.effectId);
            bypassed = (e != nullptr && e->bypassed);
            for (int idx : { kFilterCutoffIdx, kFilterResonanceIdx, kFilterMixIdx })
                if (readouts[static_cast<size_t> (idx)] != nullptr)
                    readouts[static_cast<size_t> (idx)]->setText (EffectEditor::formatFilterParamValue (idx, paramValue (idx)));
            for (auto& sb : slopeBtns)
                if (sb != nullptr)
                    sb->repaint();
            if (graph != nullptr)
            {
                graph->invalidateCurveCache();
                graph->repaint();
            }
            owner.repaint (responsePanelBounds());
        }

        void lookAndFeelChanged()
        {
            for (int idx : { kFilterCutoffIdx, kFilterResonanceIdx, kFilterMixIdx })
                if (idx < owner.cells.size())
                    owner.cells[idx]->knob.setLookAndFeel (&knobLnf);
            for (auto& tab : viewTabs)
                if (tab != nullptr) tab->repaint();
            for (auto& sb : slopeBtns)
                if (sb != nullptr) sb->repaint();
            for (auto& ro : readouts)
                if (ro != nullptr) ro->repaint();
            if (graph != nullptr)
            {
                graph->invalidateAllCaches();
                graph->repaint();
            }
        }

        void onTimerSync()
        {
            // Never overwrite a live graph drag or knob drag!
            if (graphDragging)
                return;

            bool anyChanged = false;
            if (const auto ch = owner.channel(); ch >= 0)
            {
                for (auto* c : owner.cells)
                {
                    if (c->index != kFilterSteepIdx && c->knob.isMouseButtonDown())
                        continue;
                    if (const auto v = owner.studio.automatedValue (model::AutomationTarget::effectParam, ch, owner.effectId, c->spec.id))
                    {
                        const float cur = (c->index == kFilterSteepIdx)
                            ? (c->toggle.getToggleState() ? 1.0f : 0.0f)
                            : static_cast<float> (c->knob.getValue());
                        if (std::abs (cur - *v) > 1.0e-5f)
                        {
                            c->setValue (*v);
                            if (c->index != kFilterSteepIdx && readouts[static_cast<size_t> (c->index)] != nullptr)
                                readouts[static_cast<size_t> (c->index)]->setText (EffectEditor::formatFilterParamValue (c->index, *v));
                            anyChanged = true;
                        }
                    }
                }
            }

            const double sr = effectiveSampleRate();
            if (std::abs (sr - lastObservedSr) > 0.5)
            {
                lastObservedSr = sr;
                anyChanged = true;
            }
            const auto* e = owner.studio.project().findEffect (owner.effectId);
            const bool curByp = (e != nullptr && e->bypassed);
            if (curByp != bypassed)
            {
                bypassed = curByp;
                anyChanged = true;
            }

            if (anyChanged)
            {
                for (auto& sb : slopeBtns)
                    if (sb != nullptr) sb->repaint();
                if (graph != nullptr)
                {
                    graph->invalidateCurveCache();
                    graph->repaint();
                }
                owner.repaint (responsePanelBounds());
            }
        }

        bool commitValueText (int paramIdx, const juce::String& rawText)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::filter);
            if (paramIdx < 0 || paramIdx >= static_cast<int> (specs.size()))
                return false;
            double parsed = 0.0;
            if (! parseFilterNumeric (rawText, paramIdx, parsed))
                return false;
            if (paramIdx == kFilterSteepIdx)
            {
                setSlope (parsed >= 0.5);
                return true;
            }
            const auto& sp = specs[static_cast<size_t> (paramIdx)];
            const float clamped = std::clamp (static_cast<float> (parsed), sp.min, sp.max);
            const int ch = owner.channel();
            owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, true);
            if (auto* e = owner.effect())
                e->params[sp.id] = clamped;
            owner.studio.changed();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, false);
            return true;
        }

        void resetParamToDefault (int paramIdx)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::filter);
            if (paramIdx < 0 || paramIdx >= static_cast<int> (specs.size()))
                return;
            const auto& sp = specs[static_cast<size_t> (paramIdx)];
            const int ch = owner.channel();
            owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, true);
            if (auto* e = owner.effect())
                e->params[sp.id] = sp.defaultValue;
            owner.studio.changed();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, false);
        }

        void setParamBoundary (int paramIdx, bool toMax)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::filter);
            if (paramIdx < 0 || paramIdx >= static_cast<int> (specs.size()))
                return;
            const auto& sp = specs[static_cast<size_t> (paramIdx)];
            const float target = toMax ? sp.max : sp.min;
            const int ch = owner.channel();
            owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, true);
            if (auto* e = owner.effect())
                e->params[sp.id] = target;
            owner.studio.changed();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, false);
        }

        void stepParamByKey (int paramIdx, int dir, bool fine)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::filter);
            if (paramIdx < 0 || paramIdx >= static_cast<int> (specs.size()))
                return;
            if (paramIdx == kFilterSteepIdx)
            {
                setSlope (dir > 0);
                return;
            }
            const auto& sp = specs[static_cast<size_t> (paramIdx)];
            const float cur = paramValue (paramIdx);
            float inc = 0.01f;
            if (paramIdx == kFilterCutoffIdx)
                inc = fine ? 1.0f : std::max (1.0f, std::round (cur * 0.02f));
            else if (paramIdx == kFilterResonanceIdx)
                inc = fine ? 0.001f : 0.01f;
            else if (paramIdx == kFilterMixIdx)
                inc = fine ? 0.01f : 0.05f;

            const float next = std::clamp (cur + static_cast<float> (dir) * inc, sp.min, sp.max);
            const int ch = owner.channel();
            owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, true);
            if (auto* e = owner.effect())
                e->params[sp.id] = next;
            owner.studio.changed();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, false);
        }

        void beginGraphDrag (float normX, float normY, bool fine)
        {
            if (graphDragging)
                return;
            hoverProbeHz = std::nullopt;
            dragStartCutoff = paramValue (kFilterCutoffIdx);
            dragStartResonance = paramValue (kFilterResonanceIdx);
            dragStartNormX = std::clamp (normX, 0.0f, 1.0f);
            dragStartNormY = std::clamp (normY, 0.0f, 1.0f);
            dragFine = fine;
            dragCutoffGestureActive = false;
            dragResoGestureActive = false;

            const double sr = effectiveSampleRate();
            const double effFc = std::clamp (static_cast<double> (dragStartCutoff), 20.0, std::max (20.0, sr * 0.45));
            const double nodeNormX = EffectEditor::filterHzToNormX (effFc);
            const double plotW = (graph != nullptr) ? std::max (1.0, static_cast<double> (graph->plotBounds().getWidth())) : 838.0;
            dragStartedOnNode = (std::abs (static_cast<double> (dragStartNormX) - nodeNormX) * plotW) < 14.0;
            dragClickFreq = EffectEditor::filterNormXToHz (dragStartNormX);
            graphDragging = true;

            // Single undo checkpoint for the entire gesture
            owner.studio.checkpoint();

            // Down on an empty part of the plot immediately sets cutoff (never jumps Q!)
            if (! dragStartedOnNode && ! dragFine)
            {
                const float nextCutoff = std::clamp (static_cast<float> (dragClickFreq), 20.0f, 20000.0f);
                if (std::abs (nextCutoff - dragStartCutoff) > 1.0e-4f)
                {
                    dragCutoffGestureActive = true;
                    owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(), owner.effectId, "cutoff", true);
                    owner.edit ([nextCutoff] (model::Effect& e) { e.params["cutoff"] = nextCutoff; }, false);
                }
            }
        }

        void updateGraphDrag (float normX, float normY)
        {
            if (! graphDragging)
                return;
            const double fineScale = dragFine ? 0.2 : 1.0;
            const double dx = static_cast<double> (normX - dragStartNormX);
            const double dy = static_cast<double> (dragStartNormY - normY); // Upward increases Q

            const double baseFreq = (dragStartedOnNode || dragFine)
                ? static_cast<double> (dragStartCutoff)
                : dragClickFreq;
            const float nextCutoff = std::clamp (static_cast<float> (baseFreq * std::pow (1000.0, dx * fineScale)), 20.0f, 20000.0f);

            const bool vertMoved = std::abs (dy) > 0.008;
            const float nextReso = vertMoved
                ? std::clamp (static_cast<float> (static_cast<double> (dragStartResonance) * std::pow (20.0, dy * fineScale * 1.7)), 0.5f, 10.0f)
                : dragStartResonance;

            const int ch = owner.channel();
            const bool cutoffDiffers = std::abs (nextCutoff - dragStartCutoff) > 1.0e-4f;
            const bool resoDiffers = vertMoved && std::abs (nextReso - dragStartResonance) > 1.0e-5f;

            if (cutoffDiffers && ! dragCutoffGestureActive)
            {
                dragCutoffGestureActive = true;
                owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, "cutoff", true);
            }
            if (resoDiffers && ! dragResoGestureActive)
            {
                dragResoGestureActive = true;
                owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, "resonance", true);
            }

            const bool writeCutoff = dragCutoffGestureActive;
            const bool writeReso = dragResoGestureActive;
            if (writeCutoff || writeReso)
            {
                owner.edit ([writeCutoff, writeReso, nextCutoff, nextReso] (model::Effect& e)
                {
                    if (writeCutoff) e.params["cutoff"] = nextCutoff;
                    if (writeReso)   e.params["resonance"] = nextReso;
                }, false);
            }
        }

        void endGraphDrag (bool cancel)
        {
            if (! graphDragging)
                return;
            const bool restoreCutoff = cancel && dragCutoffGestureActive;
            const bool restoreReso = cancel && dragResoGestureActive;
            const float oldCutoff = dragStartCutoff;
            const float oldReso = dragStartResonance;
            const bool endCutoff = dragCutoffGestureActive;
            const bool endReso = dragResoGestureActive;

            graphDragging = false;
            dragCutoffGestureActive = false;
            dragResoGestureActive = false;

            if (restoreCutoff || restoreReso)
            {
                owner.edit ([restoreCutoff, restoreReso, oldCutoff, oldReso] (model::Effect& e)
                {
                    if (restoreCutoff) e.params["cutoff"] = oldCutoff;
                    if (restoreReso)   e.params["resonance"] = oldReso;
                }, false);
            }
            const int ch = owner.channel();
            if (endCutoff)
                owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, "cutoff", false);
            if (endReso)
                owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, "resonance", false);
        }

        void layout (juce::Rectangle<int> bounds, float /*scale*/)
        {
            const float sx = static_cast<float> (bounds.getWidth()) / 960.0f;
            const float sy = static_cast<float> (bounds.getHeight()) / 508.0f;
            auto rx = [&] (float x, float y, float w, float h) -> juce::Rectangle<int>
            {
                return { bounds.getX() + juce::roundToInt (x * sx),
                         bounds.getY() + juce::roundToInt (y * sy),
                         std::max (14, juce::roundToInt (w * sx)),
                         std::max (14, juce::roundToInt (h * sy)) };
            };
            auto sqCentered = [&] (float cx, float cy, float size) -> juce::Rectangle<int>
            {
                const int d = std::max (28, juce::roundToInt (size * std::min (sx, sy)));
                return juce::Rectangle<int> (d, d).withCentre ({ bounds.getX() + juce::roundToInt (cx * sx),
                                                                 bounds.getY() + juce::roundToInt (cy * sy) });
            };

            // Upper response panel tabs & plot well
            viewTabs[0]->setBounds (rx (735.0f, 87.0f, 70.0f, 28.0f));
            viewTabs[1]->setBounds (rx (810.0f, 87.0f, 56.0f, 28.0f));
            viewTabs[2]->setBounds (rx (871.0f, 87.0f, 58.0f, 28.0f));
            graph->setBounds       (rx ( 28.0f, 122.0f, 904.0f, 197.0f));

            // Lower deck rotary knobs (centered at x = cardLeft + 56, y = 396; arcR = 37 inside 98x98)
            if (owner.cells.size() >= 4)
            {
                owner.cells[kFilterCutoffIdx]->setBounds    (sqCentered ( 72.0f, 396.0f, 98.0f));
                owner.cells[kFilterResonanceIdx]->setBounds (sqCentered (314.0f, 396.0f, 98.0f));
                owner.cells[kFilterMixIdx]->setBounds       (sqCentered (778.0f, 396.0f, 98.0f));
            }

            // Readout pills
            readouts[kFilterCutoffIdx]->setBounds    (rx (127.0f, 382.0f, 107.0f, 31.0f));
            readouts[kFilterResonanceIdx]->setBounds (rx (369.0f, 382.0f,  97.0f, 31.0f));
            readouts[kFilterMixIdx]->setBounds       (rx (833.0f, 382.0f,  97.0f, 31.0f));

            // Slope 12 / 24 dB/oct buttons
            slopeBtns[0]->setBounds (rx (505.0f, 380.0f, 94.0f, 58.0f));
            slopeBtns[1]->setBounds (rx (603.0f, 380.0f, 94.0f, 58.0f));
        }

        void paint (juce::Graphics& g, juce::Rectangle<int> bounds, float /*scale*/) const
        {
            const float sx = static_cast<float> (bounds.getWidth()) / 960.0f;
            const float sy = static_cast<float> (bounds.getHeight()) / 508.0f;
            const float s = std::min (sx, sy);
            auto rf = [&] (float x, float y, float w, float h) -> juce::Rectangle<float>
            {
                return { bounds.getX() + x * sx, bounds.getY() + y * sy, w * sx, h * sy };
            };

            const auto& lk = currentLook();
            const float cardRad = std::clamp ((static_cast<float> (lk.radius) + 3.0f) * s, 5.5f, 20.0f);
            const auto hairCol = filterSectionHairline();
            auto drawCard = [&] (juce::Rectangle<float> r)
            {
                g.setColour (colour::panel);
                g.fillRoundedRectangle (r, cardRad);
                g.setColour (hairCol);
                g.drawRoundedRectangle (r.reduced (0.5f), cardRad, 1.0f);
            };

            // Upper response panel card (16, 79, 928 x 251)
            drawCard (rf (16.0f, 79.0f, 928.0f, 251.0f));

            // Lower four control cards (y = 340, h = 116)
            drawCard (rf ( 16.0f, 340.0f, 232.0f, 116.0f)); // Cutoff
            drawCard (rf (258.0f, 340.0f, 222.0f, 116.0f)); // Resonance
            drawCard (rf (490.0f, 340.0f, 222.0f, 116.0f)); // Slope
            drawCard (rf (722.0f, 340.0f, 222.0f, 116.0f)); // Mix

            const auto signalCol = filterSignalColour (bypassed);
            const auto cyanCol   = filterCyanColour (bypassed);

            // ---------------- UPPER PANEL HEADER ----------------
            // Section title: FREQUENCY RESPONSE
            {
                auto titleFont = font (std::clamp (11.8f * s, 8.0f, 16.5f), Weight::semibold);
                titleFont.setExtraKerningFactor (0.06f);
                g.setFont (titleFont);
                g.setColour (colour::textDim.interpolatedWith (colour::text, 0.60f));
                g.drawText ("FREQUENCY RESPONSE", rf (33.0f, 90.0f, 184.0f, 22.0f), juce::Justification::centredLeft, true);
            }

            // Trace key legend (x = 224..410)
            {
                auto drawLegend = [&] (float lx, juce::Colour col, const juce::String& lbl, bool dashed)
                {
                    const float x0 = bounds.getX() + lx * sx;
                    const float ly = bounds.getY() + 101.0f * sy;
                    const float lineW = 20.0f * sx;
                    if (dashed)
                    {
                        const float dash[2] { std::max (2.5f, 4.0f * s), std::max (2.5f, 4.0f * s) };
                        juce::Path p;
                        p.startNewSubPath (x0, ly);
                        p.lineTo (x0 + lineW, ly);
                        juce::Path sp;
                        juce::PathStrokeType (std::max (1.5f, 2.3f * s)).createDashedStroke (sp, p, dash, 2);
                        g.setColour (col);
                        g.fillPath (sp);
                    }
                    else
                    {
                        g.setColour (col);
                        g.drawLine (x0, ly, x0 + lineW, ly, std::max (1.5f, 2.3f * s));
                    }
                    g.setColour (colour::text);
                    g.setFont (font (std::clamp (12.0f * s, 8.0f, 16.5f), Weight::semibold));
                    g.drawText (lbl, juce::Rectangle<float> (x0 + lineW + 6.0f * sx, bounds.getY() + 90.0f * sy, 66.0f * sx, 22.0f * sy),
                                juce::Justification::centredLeft, true);
                };

                if (bypassed)
                {
                    drawLegend (224.0f, colour::textDim, "Bypass", false);
                }
                else
                {
                    if (viewMode != 1)
                        drawLegend (224.0f, signalCol, "Output", false);
                    if (viewMode != 0)
                        drawLegend (viewMode == 2 ? 309.0f : 224.0f, cyanCol, "Wet", viewMode == 2);
                }
            }

            // Probe / At cutoff numeric readout (x = 435..700)
            {
                const double reqCutoff = paramValue (kFilterCutoffIdx);
                const double sr = effectiveSampleRate();
                const double fc = std::clamp (reqCutoff, 20.0, std::max (20.0, sr * 0.45));
                const bool isProbe = hoverProbeHz.has_value() && ! graphDragging;
                const double fq = isProbe ? *hoverProbeHz : fc;
                const auto resp = bypassed
                    ? FilterResponsePoint { 0.0, 0.0, fc }
                    : EffectEditor::computeFilterResponse (fq, reqCutoff,
                                                           paramValue (kFilterResonanceIdx),
                                                           paramValue (kFilterSteepIdx) >= 0.5f,
                                                           paramValue (kFilterMixIdx), sr);
                const double shownDb = bypassed ? 0.0 : (viewMode == 1 ? resp.wetDb : resp.outDb);

                if (s >= 0.60f)
                {
                    const juce::String modeLabel = isProbe
                        ? "Probe"
                        : ((reqCutoff > fc + 0.5) ? "Eff. cutoff" : "At cutoff");
                    g.setColour (colour::textDim);
                    g.setFont (font (std::clamp (12.0f * s, 8.0f, 16.5f), Weight::medium));
                    g.drawText (modeLabel, rf (435.0f, 90.0f, 92.0f, 22.0f), juce::Justification::centredLeft, true);
                }

                g.setColour (colour::text);
                g.setFont (monoFont (std::clamp (13.0f * s, 8.5f, 18.0f)));
                g.drawFittedText (EffectEditor::formatFilterFrequency (fq), rf (516.0f, 90.0f, 85.0f, 22.0f).toNearestInt(),
                                  juce::Justification::centredRight, 1, 0.72f);

                g.setColour (viewMode == 1 ? cyanCol : signalCol);
                g.setFont (monoFont (std::clamp (13.0f * s, 8.5f, 18.0f)));
                g.drawFittedText (EffectEditor::formatFilterGainDb (shownDb), rf (612.0f, 90.0f, 88.0f, 22.0f).toNearestInt(),
                                  juce::Justification::centredRight, 1, 0.72f);
            }

            // Vertical hairline separator before view tabs (x = 719, y = 92..111)
            g.setColour (hairCol);
            g.drawLine (bounds.getX() + 719.0f * sx, bounds.getY() + 92.0f * sy,
                        bounds.getX() + 719.0f * sx, bounds.getY() + 111.0f * sy, 1.0f);

            // ---------------- LOWER DECK LABELS & LIMITS ----------------
            auto drawKnobCardText = [&] (float left, float cardW, const char* title, const char* lowLbl, const char* highLbl)
            {
                const float px = left + 111.0f;
                const float pw = cardW - 125.0f;
                g.setColour (colour::text);
                g.setFont (font (std::clamp (14.0f * s, 9.0f, 20.0f), Weight::semibold));
                g.drawText (title, rf (px, 357.0f, pw, 20.0f), juce::Justification::centredLeft, true);

                if (s >= 0.58f)
                {
                    g.setColour (colour::textDim);
                    g.setFont (font (std::clamp (11.3f * s, 7.5f, 15.5f), Weight::medium));
                    g.drawText (lowLbl,  rf (px, 420.0f, pw * 0.55f, 18.0f), juce::Justification::centredLeft, true);
                    g.drawText (highLbl, rf (px + pw * 0.45f, 420.0f, pw * 0.55f, 18.0f), juce::Justification::centredRight, true);
                }
            };

            drawKnobCardText ( 16.0f, 232.0f, "Cutoff",    "20 Hz", "20 kHz");
            drawKnobCardText (258.0f, 222.0f, "Resonance", "0.50",  "10.00");
            drawKnobCardText (722.0f, 222.0f, "Mix",       "Dry",   "Wet");

            // Slope card header ("Slope" left, "dB/oct" right)
            g.setColour (colour::text);
            g.setFont (font (std::clamp (14.0f * s, 9.0f, 20.0f), Weight::semibold));
            g.drawText ("Slope", rf (506.0f, 353.0f, 100.0f, 20.0f), juce::Justification::centredLeft, true);
            g.setColour (colour::textDim);
            g.setFont (monoFont (std::clamp (11.7f * s, 7.5f, 16.0f)));
            g.drawText ("dB/oct", rf (612.0f, 353.0f, 84.0f, 20.0f), juce::Justification::centredRight, true);
        }

        EffectEditor& owner;
        KnobLnf knobLnf;
        std::array<std::unique_ptr<ViewTabButton>, 3> viewTabs;
        std::unique_ptr<FilterGraph> graph;
        std::array<std::unique_ptr<SlopeOptionButton>, 2> slopeBtns;
        std::array<std::unique_ptr<ValueReadout>, 4> readouts; // slots 0, 1, 3 used

        int viewMode = 0; // 0 = Output, 1 = Wet, 2 = Both
        bool bypassed = false;
        std::optional<double> hoverProbeHz;
        std::optional<double> previewSampleRateOverride;
        double lastObservedSr = 48000.0;

        bool graphDragging = false;
        bool dragStartedOnNode = false;
        bool dragFine = false;
        bool dragCutoffGestureActive = false;
        bool dragResoGestureActive = false;
        float dragStartCutoff = 20000.0f;
        float dragStartResonance = 0.7071f;
        float dragStartNormX = 0.5f;
        float dragStartNormY = 0.5f;
        double dragClickFreq = 1000.0;
    };

    // ---------------------------------------------------------------------------------
    EffectEditor::EffectEditor (Studio& s, model::Id id) : studio (s), effectId (id), fxType (dsp::EffectType::eq)
    {
        if (auto* e = effect())
            if (const auto t = dsp::effectTypeFromString (e->type))
                fxType = *t;

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, fxType, standardWidth, standardHeight);
        chrome->onScaleRequested = [this] (float next)
        {
            if (onScaleRequested)
                onScaleRequested (next);
        };
        chrome->attachToHost();

        const auto& specs = dsp::paramSpecs (fxType);
        const auto primaryIdx = PluginChrome::primaryParamIndices (fxType);
        for (size_t idx : primaryIdx)
            if (idx < specs.size())
                addAndMakeVisible (cells.add (new Cell (*this, static_cast<int> (idx), specs[idx])));

        if (fxType == dsp::EffectType::gate)
            gatePresenter = std::make_unique<GatePresenter> (*this);
        else if (fxType == dsp::EffectType::filter)
            filterPresenter = std::make_unique<FilterPresenter> (*this);

        hasReduction = fxType == dsp::EffectType::compressor || fxType == dsp::EffectType::gate || fxType == dsp::EffectType::limiter
                    || fxType == dsp::EffectType::deEsser || fxType == dsp::EffectType::softClipper
                    || fxType == dsp::EffectType::fetCompressor || fxType == dsp::EffectType::optoLeveler
                    || fxType == dsp::EffectType::spaceReverb || fxType == dsp::EffectType::echoDelay;

        baseWidth = standardWidth;
        baseHeight = standardHeight;
        setSize (baseWidth, baseHeight);

        studio.addListener (this);
        refresh();
        if (hasReduction || filterPresenter != nullptr)
            startTimerHz (30);
    }

    EffectEditor::~EffectEditor()
    {
        stopTimer();
        studio.removeListener (this);
        gatePresenter.reset();
        filterPresenter.reset();
    }

    namespace
    {
        struct WindowResizeSpec
        {
            bool resizable = false;
            int minWidth = 0, minHeight = 0, maxWidth = 4096, maxHeight = 4096;
            double fixedAspect = 0.0;
            int scaleBaseWidth = 0, scaleBaseHeight = 0;
        };

        /** Constrains the *content* area of a DocumentWindow (excluding native OS title bar and
            window frame) to a fixed aspect ratio and min/max size (ADR-0124). Using JUCE's default
            setFixedAspectRatio on a native-title-bar DocumentWindow counts the OS title bar as part
            of the aspect height and slices the bottom off compact horizontal editors like MrTone EQ. */
        class ContentAspectConstrainer final : public juce::ComponentBoundsConstrainer
        {
        public:
            explicit ContentAspectConstrainer (juce::DocumentWindow& w) : window (w) {}

            void checkBounds (juce::Rectangle<int>& bounds, const juce::Rectangle<int>& prev,
                              const juce::Rectangle<int>& limits,
                              bool isTop, bool isLeft, bool isBottom, bool isRight) override
            {
                const auto peerFrame = window.getPeer() != nullptr ? window.getPeer()->getFrameSize() : juce::BorderSize<int>();
                const auto contentBorder = window.getContentComponentBorder();
                const juce::BorderSize<int> frame (peerFrame.getTop() + contentBorder.getTop(),
                                                   peerFrame.getLeft() + contentBorder.getLeft(),
                                                   peerFrame.getBottom() + contentBorder.getBottom(),
                                                   peerFrame.getRight() + contentBorder.getRight());
                auto inner = frame.subtractedFrom (bounds);
                const auto innerPrev = frame.subtractedFrom (prev);
                const auto innerLimits = frame.subtractedFrom (limits);
                juce::ComponentBoundsConstrainer::checkBounds (inner, innerPrev, innerLimits, isTop, isLeft, isBottom, isRight);
                bounds = frame.addedTo (inner);
            }

        private:
            juce::DocumentWindow& window;
        };

        /** A built-in effect's editor window (ADR-0088). It remembers where it was in the effect,
            and for scalable editors (ADR-0123) remembers its GUI scale too, so the song reopens it
            at the same place and size and duplicating the effect carries the scale over. */
        class EffectWindow final : public juce::DocumentWindow
        {
        public:
            EffectWindow (Studio& s, model::Id id, const juce::String& title, std::unique_ptr<juce::Component> content, WindowResizeSpec spec)
                : juce::DocumentWindow (title, colour::panel, juce::DocumentWindow::closeButton),
                  studio (s), effectId (id), resizeSpec (spec), aspectConstrainer (*this)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (content.release(), true);
                setResizable (resizeSpec.resizable, false);
                if (resizeSpec.resizable)
                {
                    if (resizeSpec.fixedAspect > 0.0)
                    {
                        aspectConstrainer.setSizeLimits (resizeSpec.minWidth, resizeSpec.minHeight, resizeSpec.maxWidth, resizeSpec.maxHeight);
                        aspectConstrainer.setFixedAspectRatio (resizeSpec.fixedAspect);
                        setConstrainer (&aspectConstrainer);
                    }
                    else
                        setResizeLimits (resizeSpec.minWidth, resizeSpec.minHeight, resizeSpec.maxWidth, resizeSpec.maxHeight);
                }
                setAlwaysOnTop (true);
            }

            void applyScale (float scale)
            {
                if (resizeSpec.scaleBaseWidth <= 0 || resizeSpec.scaleBaseHeight <= 0)
                    return;
                const float clamped = MrToneEqView::clampScale (scale);
                const int w = juce::roundToInt (static_cast<float> (resizeSpec.scaleBaseWidth) * clamped);
                const int h = juce::roundToInt (static_cast<float> (resizeSpec.scaleBaseHeight) * clamped);
                applyingScale = true;
                const auto border = getContentComponentBorder();
                setSize (w + border.getLeftAndRight(), h + border.getTopAndBottom());
                applyingScale = false;
                if (auto* e = studio.project().findEffect (effectId))
                    e->windowScale = clamped;   // a view size: no undo step
            }

            void closeButtonPressed() override;
            void moved() override
            {
                juce::DocumentWindow::moved();
                if (auto* e = studio.project().findEffect (effectId); e != nullptr && isVisible())
                {
                    e->windowX = getX();   // a view position: no undo step
                    e->windowY = getY();
                }
            }

            void resized() override
            {
                juce::DocumentWindow::resized();
                if (applyingScale || resizeSpec.scaleBaseWidth <= 0 || ! isVisible())
                    return;
                if (auto* content = getContentComponent())
                    if (auto* e = studio.project().findEffect (effectId))
                        e->windowScale = MrToneEqView::clampScale (static_cast<float> (content->getWidth()) / static_cast<float> (resizeSpec.scaleBaseWidth));
            }

            Studio& studio;
            const model::Id effectId;
            const WindowResizeSpec resizeSpec;
            ContentAspectConstrainer aspectConstrainer;
            bool applyingScale = false;
        };

        std::map<model::Id, std::unique_ptr<EffectWindow>>& effectWindows()
        {
            static std::map<model::Id, std::unique_ptr<EffectWindow>> w;
            return w;
        }

        /** Takes a window out of the list and deletes it after the current callback. */
        void closeLater (model::Id id)
        {
            EffectPresetView::close (id);
            auto& all = effectWindows();
            const auto it = all.find (id);
            if (it == all.end())
                return;
            auto owned = std::shared_ptr<EffectWindow> (it->second.release());
            all.erase (it);
            owned->setVisible (false);
            juce::MessageManager::callAsync ([owned] {});
        }

        void EffectWindow::closeButtonPressed() { closeLater (effectId); }
    }

    void EffectEditor::open (Studio& studio, model::Id effectId, juce::Component& anchor)
    {
        int ch = -1;
        const auto* e = studio.project().findEffect (effectId, &ch);
        if (e == nullptr)
            return;
        if (e->isPlugin())
        {
            const juce::File pluginFile (juce::String::fromUTF8 (e->pluginPath.c_str()));
            showPluginEditor (studio.player().effectPlugin (effectId), pluginFile.getFileNameWithoutExtension(), &studio, pluginFile.getFullPathName());
            return;
        }
        const auto type = dsp::effectTypeFromString (e->type);
        if (! type)
            return;
        auto& all = effectWindows();
        if (const auto it = all.find (effectId); it != all.end())
        {
            it->second->setVisible (true);
            it->second->toFront (true);
            return;
        }
        const auto& mixer = studio.project().mixer;
        const auto where = ch == 0 ? juce::String ("Master")
                                   : "Ch " + juce::String (ch) + (ch > 0 && ch < static_cast<int> (mixer.size())
                                                                      ? "  " + juce::String::fromUTF8 (mixer[static_cast<size_t> (ch)].name.c_str()) : juce::String());
        const auto wx = e->windowX, wy = e->windowY;
        const auto savedScale = e->windowScale;
        // Studio EQ opens its curve window (ADR-0107), MrTone EQ its scalable Baxandall editor
        // (ADR-0123), and every other built-in effect its parameter card.
        std::unique_ptr<juce::Component> content;
        WindowResizeSpec resizeSpec;
        std::function<void (EffectWindow*)> bindScaleCallback;
        auto makeScalable = [&] (auto viewPtr)
        {
            using ViewT = typename decltype (viewPtr)::element_type;
            auto* raw = viewPtr.get();
            const float initialScale = savedScale > 0.0f ? ViewT::clampScale (savedScale) : ViewT::loadDefaultScale();
            raw->setSize (juce::roundToInt (static_cast<float> (ViewT::baseWidth) * initialScale),
                          juce::roundToInt (static_cast<float> (ViewT::baseHeight) * initialScale));
            content = std::move (viewPtr);
            resizeSpec.resizable = true;
            resizeSpec.minWidth = juce::roundToInt (static_cast<float> (ViewT::baseWidth) * ViewT::minScale);
            resizeSpec.minHeight = juce::roundToInt (static_cast<float> (ViewT::baseHeight) * ViewT::minScale);
            resizeSpec.maxWidth = juce::roundToInt (static_cast<float> (ViewT::baseWidth) * ViewT::maxScale);
            resizeSpec.maxHeight = juce::roundToInt (static_cast<float> (ViewT::baseHeight) * ViewT::maxScale);
            resizeSpec.fixedAspect = static_cast<double> (ViewT::baseWidth) / static_cast<double> (ViewT::baseHeight);
            resizeSpec.scaleBaseWidth = ViewT::baseWidth;
            resizeSpec.scaleBaseHeight = ViewT::baseHeight;
            bindScaleCallback = [raw] (EffectWindow* winPtr)
            {
                raw->onScaleRequested = [winPtr] (float sc) { winPtr->applyScale (sc); };
            };
        };
        if (*type == dsp::EffectType::studioEq)
        {
            content = std::make_unique<StudioEqView> (studio, effectId);
            content->setSize (StudioEqView::defaultWidth, StudioEqView::defaultHeight);
            resizeSpec.resizable = true;
            resizeSpec.minWidth = StudioEqView::minWidth;
            resizeSpec.minHeight = StudioEqView::minHeight;
        }
        else if (*type == dsp::EffectType::mrToneEq)
            makeScalable (std::make_unique<MrToneEqView> (studio, effectId));
        else if (*type == dsp::EffectType::mrTuner)
            makeScalable (std::make_unique<MrTunerView> (studio, effectId));
        else if (*type == dsp::EffectType::mrUtility)
            makeScalable (std::make_unique<MrUtilityView> (studio, effectId));
        else if (*type == dsp::EffectType::mrGlue)
            makeScalable (std::make_unique<MrGlueView> (studio, effectId));
        else if (*type == dsp::EffectType::limiter)
            makeScalable (std::make_unique<MrLimiterView> (studio, effectId));
        else if (*type == dsp::EffectType::mrMuComp)
            makeScalable (std::make_unique<MrMuCompView> (studio, effectId));
        else if (*type == dsp::EffectType::mrMachinist)
            makeScalable (std::make_unique<MrMachinistView> (studio, effectId));
        else if (*type == dsp::EffectType::mrBoss)
            makeScalable (std::make_unique<MrBossView> (studio, effectId));
        else if (*type == dsp::EffectType::mrLovendor)
            makeScalable (std::make_unique<MrLovendorView> (studio, effectId));
        else if (*type == dsp::EffectType::mrFabPi)
            makeScalable (std::make_unique<MrFabPiView> (studio, effectId));
        else if (*type == dsp::EffectType::mrSoother)
            makeScalable (std::make_unique<MrSootherView> (studio, effectId));
        else if (*type == dsp::EffectType::mrVocalStudio)
            makeScalable (std::make_unique<MrVocalStudioView> (studio, effectId));
        else if (*type == dsp::EffectType::mrBritie)
            makeScalable (std::make_unique<MrBritieView> (studio, effectId));
        else if (*type == dsp::EffectType::mrDiodeCrush)
            makeScalable (std::make_unique<MrDiodeCrushView> (studio, effectId));
        else if (*type == dsp::EffectType::mrCompero)
            makeScalable (std::make_unique<MrComperoView> (studio, effectId));
        else if (*type == dsp::EffectType::mrOss)
            makeScalable (std::make_unique<MrOssView> (studio, effectId));
        else if (*type == dsp::EffectType::mrMultiComp)
            makeScalable (std::make_unique<MrMultiCompView> (studio, effectId));
        else if (*type == dsp::EffectType::mrDoubler)
            makeScalable (std::make_unique<MrDoublerView> (studio, effectId));
        else if (*type == dsp::EffectType::echoDelay)
            makeScalable (std::make_unique<MrEchoDelayView> (studio, effectId));
        else if (*type == dsp::EffectType::mrAutoPitch)
            makeScalable (std::make_unique<MrAutoPitchView> (studio, effectId));
        else if (*type == dsp::EffectType::mrDenoise)
            makeScalable (std::make_unique<MrDenoiseView> (studio, effectId));
        else if (*type == dsp::EffectType::mrFlanger)
            makeScalable (std::make_unique<MrFlangerView> (studio, effectId));
        else if (*type == dsp::EffectType::mrTremolo)
            makeScalable (std::make_unique<MrTremoloView> (studio, effectId));
        else if (*type == dsp::EffectType::mrAmp)
            makeScalable (std::make_unique<MrAmpView> (studio, effectId));
        else if (*type == dsp::EffectType::mrToneShaper)
            makeScalable (std::make_unique<MrToneShaperView> (studio, effectId));
        else if (*type == dsp::EffectType::mrPoorManTec)
            makeScalable (std::make_unique<MrPoorManTecView> (studio, effectId));
        else if (*type == dsp::EffectType::mrSolidEq)
            makeScalable (std::make_unique<MrSolidEqView> (studio, effectId));
        else if (*type == dsp::EffectType::mrTape)
            makeScalable (std::make_unique<MrTapeView> (studio, effectId));
        else if (*type == dsp::EffectType::mrVocalRider)
            makeScalable (std::make_unique<MrVocalRiderView> (studio, effectId));
        else if (*type == dsp::EffectType::mrSpectralDelay)
        {
            content = std::make_unique<MrSpectralDelayView> (studio, effectId);
            content->setSize (MrSpectralDelayView::defaultWidth, MrSpectralDelayView::defaultHeight);
            resizeSpec.resizable = true;
            resizeSpec.minWidth = MrSpectralDelayView::minWidth;
            resizeSpec.minHeight = MrSpectralDelayView::minHeight;
        }
        else if (*type == dsp::EffectType::mrGranular)
        {
            content = std::make_unique<MrGranularView> (studio, effectId);
            content->setSize (MrGranularView::defaultWidth, MrGranularView::defaultHeight);
            resizeSpec.resizable = true;
            resizeSpec.minWidth = MrGranularView::minWidth;
            resizeSpec.minHeight = MrGranularView::minHeight;
        }
        else
        {
            auto ed = std::make_unique<EffectEditor> (studio, effectId);
            auto* raw = ed.get();
            const int bw = raw->getWidth(), bh = raw->getHeight();
            const float initialScale = savedScale > 0.0f ? EffectEditor::clampScale (savedScale) : EffectEditor::defaultScale;
            raw->setSize (juce::roundToInt (static_cast<float> (bw) * initialScale),
                          juce::roundToInt (static_cast<float> (bh) * initialScale));
            content = std::move (ed);
            resizeSpec.resizable = true;
            resizeSpec.minWidth = juce::roundToInt (static_cast<float> (bw) * EffectEditor::minScale);
            resizeSpec.minHeight = juce::roundToInt (static_cast<float> (bh) * EffectEditor::minScale);
            resizeSpec.maxWidth = juce::roundToInt (static_cast<float> (bw) * EffectEditor::maxScale);
            resizeSpec.maxHeight = juce::roundToInt (static_cast<float> (bh) * EffectEditor::maxScale);
            resizeSpec.fixedAspect = static_cast<double> (bw) / static_cast<double> (std::max (1, bh));
            resizeSpec.scaleBaseWidth = bw;
            resizeSpec.scaleBaseHeight = bh;
            bindScaleCallback = [raw] (EffectWindow* winPtr)
            {
                raw->onScaleRequested = [winPtr] (float sc) { winPtr->applyScale (sc); };
            };
        }
        auto window = std::make_unique<EffectWindow> (studio, effectId, juce::String (dsp::displayName (*type)) + "  " + juce::String::charToString (0x00b7) + "  " + where,
                                                      std::move (content), resizeSpec);
        if (bindScaleCallback)
            bindScaleCallback (window.get());
        const auto area = activeMonitorArea (&anchor);
        if (wx >= 0 && wy >= 0 && area.contains (wx + 40, wy + 20))
        {
            juce::Point<int> at { wx, wy };
            // When opening a duplicated effect whose window position matches an already-open editor,
            // nudge it diagonally so both windows stay visible.
            for (const auto& [otherId, otherWin] : all)
                if (otherWin != nullptr && std::abs (otherWin->getX() - at.x) < 12 && std::abs (otherWin->getY() - at.y) < 12)
                    at += { 28, 28 };
            window->setTopLeftPosition (juce::jlimit (area.getX(), std::max (area.getX(), area.getRight() - window->getWidth()), at.x),
                                        juce::jlimit (area.getY(), std::max (area.getY(), area.getBottom() - window->getHeight()), at.y));
        }
        else
            centreWindowOnActiveMonitor (*window, &anchor, static_cast<int> (all.size()));
        window->setVisible (true);
        window->toFront (true);
        all[effectId] = std::move (window);
    }

    void EffectEditor::close (model::Id effectId)
    {
        closeLater (effectId);
    }

    void EffectEditor::closeAll()
    {
        EffectPresetView::closeAll();
        effectWindows().clear();
    }

    std::vector<model::Id> EffectEditor::openEffects()
    {
        std::vector<model::Id> out;
        for (const auto& [id, w] : effectWindows())
            out.push_back (id);
        return out;
    }

    model::Effect* EffectEditor::effect() { return studio.project().findEffect (effectId); }

    int EffectEditor::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    float EffectEditor::readParam (const char* id, float fallback) const
    {
        if (const auto* e = studio.project().findEffect (effectId))
            if (const auto it = e->params.find (id); it != e->params.end())
                return it->second;
        return fallback;
    }

    void EffectEditor::selectBank (int bankIndex) { if (chrome != nullptr) chrome->selectBank (bankIndex); }
    void EffectEditor::copyActiveBankToOther() { if (chrome != nullptr) chrome->copyActiveBankToOther(); }
    void EffectEditor::restoreActiveBankToPreset() { if (chrome != nullptr) chrome->restoreActiveBankToPreset(); }
    int EffectEditor::activeBankIndex() const noexcept { return chrome != nullptr ? chrome->activeBankIndex() : 0; }
    void EffectEditor::setControlsDrawerOpen (bool open) { if (chrome != nullptr) chrome->setControlsDrawerOpen (open); }
    bool EffectEditor::isControlsDrawerOpen() const noexcept { return chrome != nullptr && chrome->isControlsDrawerOpen(); }
    int EffectEditor::controlsDrawerParamCount() const noexcept { return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0; }
    juce::String EffectEditor::currentPresetLabel() const { return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default"); }

    void EffectEditor::lookAndFeelChanged()
    {
        if (gatePresenter != nullptr)
            gatePresenter->lookAndFeelChanged();
        if (filterPresenter != nullptr)
            filterPresenter->lookAndFeelChanged();
        repaint();
    }

    // ---------------------------------------------------------------------- Mr Gate v5.1 public helpers
    void EffectEditor::setGateViewMode (int modeIndex)
    {
        if (gatePresenter != nullptr)
            gatePresenter->setViewMode (modeIndex);
    }

    int EffectEditor::gateViewMode() const noexcept
    {
        return gatePresenter != nullptr ? gatePresenter->viewMode : 0;
    }

    bool EffectEditor::commitGateValueText (int paramIndex, const juce::String& text)
    {
        return gatePresenter != nullptr && gatePresenter->commitValueText (paramIndex, text);
    }

    void EffectEditor::beginGateGraphDrag()
    {
        if (gatePresenter != nullptr)
            gatePresenter->beginGraphDrag();
    }

    void EffectEditor::updateGateGraphDrag (float normX, float normY)
    {
        if (gatePresenter != nullptr)
            gatePresenter->updateGraphDrag (normX, normY);
    }

    void EffectEditor::endGateGraphDrag (bool cancel)
    {
        if (gatePresenter != nullptr)
            gatePresenter->endGraphDrag (cancel);
    }

    bool EffectEditor::isGateGraphDragging() const noexcept
    {
        return gatePresenter != nullptr && gatePresenter->graphDragging;
    }

    void EffectEditor::pushGateHistorySample (std::optional<float> grDb)
    {
        if (gatePresenter != nullptr)
            gatePresenter->pushHistorySample (grDb);
    }

    void EffectEditor::clearGateHistory()
    {
        if (gatePresenter != nullptr)
            gatePresenter->clearHistory();
    }

    int EffectEditor::gateHistoryValidCount() const noexcept
    {
        return gatePresenter != nullptr ? gatePresenter->historyValidCount() : 0;
    }

    int EffectEditor::gateHistoryCapacity() const noexcept
    {
        return kGateHistoryCap;
    }

    void EffectEditor::setGatePreviewMeterDb (std::optional<float> grDb)
    {
        if (gatePresenter != nullptr)
        {
            gatePresenter->previewMeterOverride = grDb;
            repaint (gatePresenter->visualBounds());
        }
    }

    void EffectEditor::setGatePreviewHistory (const std::vector<std::optional<float>>& samples)
    {
        if (gatePresenter == nullptr)
            return;
        gatePresenter->previewHistoryOverride = ! samples.empty();
        gatePresenter->historyRing.fill (std::nullopt);
        const int n = static_cast<int> (samples.size());
        const int copyCount = std::min (n, kGateHistoryCap);
        const int srcStart = n - copyCount;
        const int dstStart = kGateHistoryCap - copyCount;
        for (int i = 0; i < copyCount; ++i)
            gatePresenter->historyRing[static_cast<size_t> (dstStart + i)] = samples[static_cast<size_t> (srcStart + i)];
        if (gatePresenter->graph != nullptr)
            gatePresenter->graph->repaint();
        repaint (gatePresenter->visualBounds());
    }

    float EffectEditor::gateMeterFillFraction (float grDb) noexcept
    {
        if (! std::isfinite (grDb))
            return 0.0f;
        return std::clamp (-grDb / 80.0f, 0.0f, 1.0f);
    }

    float EffectEditor::gateTransferOutputDb (float inputDb, float thresholdDb, float rangeDb) noexcept
    {
        return inputDb < thresholdDb ? (inputDb + rangeDb) : inputDb;
    }

    juce::String EffectEditor::formatGateGainReduction (float grDb, bool bypassed, bool hasTelemetry)
    {
        if (bypassed)
            return "BYPASS";
        if (! hasTelemetry || ! std::isfinite (grDb))
            return "--";
        if (std::abs (grDb) < 0.05f)
            return "0.0 dB";
        return (grDb < 0.0f ? gateUtf8Minus() : juce::String()) + juce::String (std::abs (grDb), 1) + " dB";
    }

    juce::String EffectEditor::formatGateParamValue (int paramIndex, double value)
    {
        if (paramIndex == kGateThresholdIdx || paramIndex == kGateRangeIdx)
        {
            if (std::abs (value) < 0.05)
                return "0.0 dB";
            return (value < 0.0 ? gateUtf8Minus() : juce::String()) + juce::String (std::abs (value), 1) + " dB";
        }
        return juce::String (value, value < 10.0 ? 1 : 0) + " ms";
    }

    // ---------------------------------------------------------------------- Mr Low-pass filter v5.1 public helpers
    void EffectEditor::setFilterViewMode (int modeIndex)
    {
        if (filterPresenter != nullptr)
            filterPresenter->setViewMode (modeIndex);
    }

    int EffectEditor::filterViewMode() const noexcept
    {
        return filterPresenter != nullptr ? filterPresenter->viewMode : 0;
    }

    void EffectEditor::setFilterSlope (bool steep24)
    {
        if (filterPresenter != nullptr)
            filterPresenter->setSlope (steep24);
    }

    bool EffectEditor::commitFilterValueText (int paramIndex, const juce::String& text)
    {
        return filterPresenter != nullptr && filterPresenter->commitValueText (paramIndex, text);
    }

    void EffectEditor::setFilterHoverProbeHz (std::optional<double> freqHz)
    {
        if (filterPresenter != nullptr)
            filterPresenter->setHoverProbeHz (freqHz);
    }

    std::optional<double> EffectEditor::filterHoverProbeHz() const noexcept
    {
        return filterPresenter != nullptr ? filterPresenter->hoverProbeHz : std::nullopt;
    }

    void EffectEditor::beginFilterGraphDrag (float normX, float normY, bool fine)
    {
        if (filterPresenter != nullptr)
            filterPresenter->beginGraphDrag (normX, normY, fine);
    }

    void EffectEditor::updateFilterGraphDrag (float normX, float normY)
    {
        if (filterPresenter != nullptr)
            filterPresenter->updateGraphDrag (normX, normY);
    }

    void EffectEditor::endFilterGraphDrag (bool cancel)
    {
        if (filterPresenter != nullptr)
            filterPresenter->endGraphDrag (cancel);
    }

    bool EffectEditor::isFilterGraphDragging() const noexcept
    {
        return filterPresenter != nullptr && filterPresenter->graphDragging;
    }

    void EffectEditor::setFilterPreviewSampleRate (std::optional<double> sampleRateHz)
    {
        if (filterPresenter == nullptr)
            return;
        filterPresenter->previewSampleRateOverride = sampleRateHz;
        filterPresenter->lastObservedSr = filterPresenter->effectiveSampleRate();
        if (filterPresenter->graph != nullptr)
        {
            filterPresenter->graph->invalidateCurveCache();
            filterPresenter->graph->repaint();
        }
        repaint (filterPresenter->responsePanelBounds());
    }

    double EffectEditor::filterEffectiveSampleRate() const noexcept
    {
        return filterPresenter != nullptr ? filterPresenter->effectiveSampleRate() : 48000.0;
    }

    EffectEditor::FilterResponsePoint EffectEditor::computeFilterResponse (
        double freqHz, double cutoffHz, double resonance, bool steep24, double mix, double sampleRate) noexcept
    {
        const double fs = (std::isfinite (sampleRate) && sampleRate > 100.0) ? sampleRate : 48000.0;
        const double nyquistSafe = fs * 0.45;
        const double fc = std::clamp (std::isfinite (cutoffHz) ? cutoffHz : 20000.0, 20.0, std::max (20.0, nyquistSafe));
        const double qTotal = std::clamp (std::isfinite (resonance) ? resonance : 0.7071, 0.5, 10.0);
        const double qStage = steep24 ? std::sqrt (qTotal) : qTotal;
        const double m = std::clamp (std::isfinite (mix) ? mix : 1.0, 0.0, 1.0);

        const double w0 = 2.0 * std::numbers::pi * fc / fs;
        const double c = std::cos (w0);
        const double alpha = std::sin (w0) / (2.0 * qStage);
        const double a0 = 1.0 + alpha;
        const double b0 = ((1.0 - c) * 0.5) / a0;
        const double b1 = (1.0 - c) / a0;
        const double b2 = b0;
        const double a1 = (-2.0 * c) / a0;
        const double a2 = (1.0 - alpha) / a0;

        const double f = std::clamp (std::isfinite (freqHz) ? freqHz : fc, 1.0, fs * 0.499999);
        const double w = 2.0 * std::numbers::pi * f / fs;
        const std::complex<double> z1 (std::cos (w), -std::sin (w));
        const std::complex<double> z2 (std::cos (2.0 * w), -std::sin (2.0 * w));
        const std::complex<double> num = b0 + b1 * z1 + b2 * z2;
        const std::complex<double> den = 1.0 + a1 * z1 + a2 * z2;
        const std::complex<double> h1 = num / den;
        const std::complex<double> hWet = steep24 ? (h1 * h1) : h1;
        const std::complex<double> hOut = std::complex<double> (1.0 - m, 0.0) + m * hWet;

        auto toDb = [] (const std::complex<double>& h) noexcept -> double
        {
            return 20.0 * std::log10 (std::max (1.0e-18, std::abs (h)));
        };
        return { toDb (hWet), toDb (hOut), fc };
    }

    double EffectEditor::filterNormXToHz (double normX) noexcept
    {
        return 20.0 * std::pow (1000.0, std::clamp (normX, 0.0, 1.0));
    }

    double EffectEditor::filterHzToNormX (double hz) noexcept
    {
        return std::log10 (std::clamp (hz, 20.0, 20000.0) / 20.0) / 3.0;
    }

    juce::String EffectEditor::formatFilterFrequency (double hz)
    {
        if (hz >= 1000.0)
            return juce::String (std::round (hz / 10.0) / 100.0, 2) + " kHz";
        return juce::String (juce::roundToInt (hz)) + " Hz";
    }

    juce::String EffectEditor::formatFilterGainDb (double db)
    {
        if (! std::isfinite (db))
            return "0.0 dB";
        const juce::String sign = db > 0.049 ? "+" : (db < -0.049 ? filterUtf8Minus() : juce::String());
        return sign + juce::String (std::abs (db), 1) + " dB";
    }

    juce::String EffectEditor::formatFilterParamValue (int paramIndex, double value)
    {
        if (paramIndex == kFilterCutoffIdx)
            return formatFilterFrequency (value);
        if (paramIndex == kFilterResonanceIdx)
            return juce::String (value, 2);
        if (paramIndex == kFilterSteepIdx)
            return value >= 0.5 ? "24 dB/oct" : "12 dB/oct";
        return juce::String (juce::roundToInt (value * 100.0)) + "%";
    }

    void EffectEditor::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())   // the checkpoint may have copied the song; look the effect up again
            fn (*e);
        studio.changed();
    }

    void EffectEditor::refresh()
    {
        auto* e = effect();
        if (e == nullptr)
        {
            juce::MessageManager::callAsync ([id = effectId] { closeLater (id); });
            return;
        }
        for (auto* c : cells)
        {
            const auto it = e->params.find (c->spec.id);
            c->setValue (it != e->params.end() ? it->second : c->spec.defaultValue);
        }
        if (chrome != nullptr)
            chrome->refreshFromModel();
        if (gatePresenter != nullptr)
            gatePresenter->refreshFromModel();
        if (filterPresenter != nullptr)
            filterPresenter->refreshFromModel();
        repaint();
    }

    void EffectEditor::projectChanged() { refresh(); }

    void EffectEditor::timerCallback()
    {
        if (filterPresenter != nullptr)
        {
            filterPresenter->onTimerSync();
            if (chrome != nullptr)
                chrome->syncAutomatedValues();
            return;
        }

        if (const auto ch = channel(); ch >= 0)
            for (auto* c : cells)
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, c->spec.id))
                {
                    c->setValue (*v);
                    if (gatePresenter != nullptr)
                        gatePresenter->syncReadoutForParam (c->index);
                }

        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        if (gatePresenter != nullptr)
        {
            const auto* e = effect();
            const bool isBypassed = (e != nullptr && e->bypassed);
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                const float now = fx->gainReductionDb();
                if (isBypassed)
                {
                    reductionDb = 0.0f;
                    hasValidReduction = true;
                }
                else if (std::isfinite (now))
                {
                    if (setup::reducedMotionEnabled() || ! hasValidReduction)
                        reductionDb = now;
                    else
                        reductionDb = now < reductionDb ? now : reductionDb + (now - reductionDb) * 0.2f;
                    hasValidReduction = true;
                }
                else
                {
                    reductionDb = 0.0f;
                    hasValidReduction = false;
                }
            }
            else
            {
                reductionDb = 0.0f;
                hasValidReduction = false;
            }
            gatePresenter->onTimerTick (reductionDb, hasValidReduction, isBypassed);
            repaint (gatePresenter->visualBounds());
            return;
        }

        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            const auto now = fx->gainReductionDb();
            if (setup::reducedMotionEnabled())
                reductionDb = now;
            else
                reductionDb = now < reductionDb ? now : reductionDb + (now - reductionDb) * 0.2f;
        }
        else
            reductionDb = 0.0f;

        if (chrome != nullptr)
            repaint (chrome->upperDeckArea (getLocalBounds(), uiScale));
    }

    juce::String EffectEditor::formatValue (const dsp::ParamSpec& s, double v)
    {
        return PluginChrome::formatParamValue (s, v);
    }

    // ---------------------------------------------------------------------- Parameter-driven DSP visualizations
    void EffectEditor::paintEqVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        const float lowCut = readParam ("lowCut", 20.0f);
        const float lowGain = readParam ("lowGain", 0.0f);
        const float midFreq = readParam ("midFreq", 1000.0f);
        const float midGain = readParam ("midGain", 0.0f);
        const float midQ = readParam ("midQ", 1.0f);
        const float highGain = readParam ("highGain", 0.0f);
        const float highCut = readParam ("highCut", 20000.0f);

        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText ("FREQUENCY RESPONSE  (20 Hz - 20 kHz)", hdr.removeFromLeft (hdr.getWidth() * 0.65f), juce::Justification::centredLeft);
        g.setFont (monoFont (std::clamp (10.5f * s, 8.0f, 12.5f)));
        g.drawText ("Mid Q: " + juce::String (midQ, 2), hdr, juce::Justification::centredRight);

        inner.removeFromTop (4.0f * s);
        auto plot = inner.withTrimmedLeft (34.0f * s).withTrimmedRight (10.0f * s).withTrimmedBottom (18.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plot, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (plot.reduced (0.5f), 6.0f * s, 1.0f);

        auto freqToX = [&] (double hz) -> float
        {
            const double norm = std::log10 (std::clamp (hz, 20.0, 20000.0) / 20.0) / 3.0;
            return plot.getX() + static_cast<float> (norm) * plot.getWidth();
        };
        auto dbToY = [&] (double db) -> float
        {
            const double norm = 0.5 - std::clamp (db, -18.0, 18.0) / 36.0;
            return plot.getY() + static_cast<float> (norm) * plot.getHeight();
        };

        // dB grid lines
        g.setFont (monoFont (std::clamp (9.5f * s, 7.5f, 11.5f)));
        for (double db : { 12.0, 6.0, 0.0, -6.0, -12.0 })
        {
            const float y = dbToY (db);
            g.setColour (std::abs (db) < 0.1 ? colour::lineStrong : colour::hairline);
            g.drawHorizontalLine (juce::roundToInt (y), plot.getX() + 1.0f, plot.getRight() - 1.0f);
            g.setColour (colour::textFaint);
            const juce::String lbl = (db > 0 ? "+" : "") + juce::String (static_cast<int> (db));
            g.drawText (lbl, juce::Rectangle<float> (inner.getX(), y - 7.0f * s, 30.0f * s, 14.0f * s), juce::Justification::centredRight);
        }

        // Frequency vertical grid lines
        const std::pair<double, const char*> freqs[] = {
            { 20.0, "20" }, { 100.0, "100" }, { 500.0, "500" }, { 2000.0, "2k" }, { 10000.0, "10k" }, { 20000.0, "20k" }
        };
        for (const auto& [hz, lbl] : freqs)
        {
            const float x = freqToX (hz);
            g.setColour (colour::hairline);
            g.drawVerticalLine (juce::roundToInt (x), plot.getY() + 1.0f, plot.getBottom() - 1.0f);
            g.setColour (colour::textFaint);
            g.drawText (lbl, juce::Rectangle<float> (x - 18.0f * s, plot.getBottom() + 2.0f * s, 36.0f * s, 14.0f * s), juce::Justification::centred);
        }

        // Real computed combined biquad magnitude curve
        juce::Path curve, fill;
        const float zeroY = dbToY (0.0);
        constexpr int samples = 160;
        for (int i = 0; i <= samples; ++i)
        {
            const double t = static_cast<double> (i) / static_cast<double> (samples);
            const double hz = 20.0 * std::pow (1000.0, t);
            const double db = PluginChrome::computeEqMagnitudeDb (hz, lowCut, lowGain, midFreq, midGain, midQ, highGain, highCut);
            const float px = plot.getX() + static_cast<float> (t) * plot.getWidth();
            const float py = dbToY (db);
            if (i == 0)
            {
                curve.startNewSubPath (px, py);
                fill.startNewSubPath (px, zeroY);
                fill.lineTo (px, py);
            }
            else
            {
                curve.lineTo (px, py);
                fill.lineTo (px, py);
            }
        }
        fill.lineTo (plot.getRight(), zeroY);
        fill.closeSubPath();

        {
            juce::Graphics::ScopedSaveState clipState (g);
            g.reduceClipRegion (plot.toNearestInt());
            g.setColour (colour::accentSoft);
            g.fillPath (fill);
            g.setColour (colour::accent);
            g.strokePath (curve, juce::PathStrokeType (std::max (1.6f, 2.2f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Marked band dots (Low, Mid, High) stroked in colour::accent with colour::canvas fill
        auto drawBandDot = [&] (double hz, double db)
        {
            const float cx = freqToX (hz);
            const float cy = dbToY (db);
            const float r = std::clamp (5.0f * s, 3.5f, 7.0f);
            g.setColour (colour::canvas);
            g.fillEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f);
            g.setColour (colour::accent);
            g.drawEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f, std::max (1.5f, 2.0f * s));
        };
        drawBandDot (120.0, PluginChrome::computeEqMagnitudeDb (120.0, lowCut, lowGain, midFreq, midGain, midQ, highGain, highCut));
        drawBandDot (midFreq, PluginChrome::computeEqMagnitudeDb (midFreq, lowCut, lowGain, midFreq, midGain, midQ, highGain, highCut));
        drawBandDot (8000.0, PluginChrome::computeEqMagnitudeDb (8000.0, lowCut, lowGain, midFreq, midGain, midQ, highGain, highCut));
    }

    void EffectEditor::paintFilterVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        const float cutoff = readParam ("cutoff", 20000.0f);
        const float reso = readParam ("resonance", 0.7071f);
        const bool steep = readParam ("steep", 0.0f) >= 0.5f;

        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText ("LOW-PASS FILTER RESPONSE", hdr.removeFromLeft (hdr.getWidth() * 0.65f), juce::Justification::centredLeft);
        g.setFont (monoFont (std::clamp (10.5f * s, 8.0f, 12.5f)));
        g.drawText (steep ? "24 dB/oct" : "12 dB/oct", hdr, juce::Justification::centredRight);

        inner.removeFromTop (4.0f * s);
        auto plot = inner.withTrimmedLeft (34.0f * s).withTrimmedRight (10.0f * s).withTrimmedBottom (18.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plot, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (plot.reduced (0.5f), 6.0f * s, 1.0f);

        auto freqToX = [&] (double hz) -> float
        {
            const double norm = std::log10 (std::clamp (hz, 20.0, 20000.0) / 20.0) / 3.0;
            return plot.getX() + static_cast<float> (norm) * plot.getWidth();
        };
        auto dbToY = [&] (double db) -> float
        {
            const double norm = (18.0 - std::clamp (db, -36.0, 18.0)) / 54.0;
            return plot.getY() + static_cast<float> (norm) * plot.getHeight();
        };

        g.setFont (monoFont (std::clamp (9.5f * s, 7.5f, 11.5f)));
        for (double db : { 12.0, 0.0, -12.0, -24.0 })
        {
            const float y = dbToY (db);
            g.setColour (std::abs (db) < 0.1 ? colour::lineStrong : colour::hairline);
            g.drawHorizontalLine (juce::roundToInt (y), plot.getX() + 1.0f, plot.getRight() - 1.0f);
            g.setColour (colour::textFaint);
            g.drawText (juce::String (static_cast<int> (db)), juce::Rectangle<float> (inner.getX(), y - 7.0f * s, 30.0f * s, 14.0f * s), juce::Justification::centredRight);
        }

        const std::pair<double, const char*> freqs[] = {
            { 20.0, "20" }, { 100.0, "100" }, { 500.0, "500" }, { 2000.0, "2k" }, { 10000.0, "10k" }, { 20000.0, "20k" }
        };
        for (const auto& [hz, lbl] : freqs)
        {
            const float x = freqToX (hz);
            g.setColour (colour::hairline);
            g.drawVerticalLine (juce::roundToInt (x), plot.getY() + 1.0f, plot.getBottom() - 1.0f);
            g.setColour (colour::textFaint);
            g.drawText (lbl, juce::Rectangle<float> (x - 18.0f * s, plot.getBottom() + 2.0f * s, 36.0f * s, 14.0f * s), juce::Justification::centred);
        }

        juce::Path curve;
        constexpr int samples = 160;
        for (int i = 0; i <= samples; ++i)
        {
            const double t = static_cast<double> (i) / static_cast<double> (samples);
            const double hz = 20.0 * std::pow (1000.0, t);
            const double db = PluginChrome::computeFilterMagnitudeDb (hz, cutoff, reso, steep);
            const float px = plot.getX() + static_cast<float> (t) * plot.getWidth();
            const float py = dbToY (db);
            if (i == 0) curve.startNewSubPath (px, py); else curve.lineTo (px, py);
        }
        {
            juce::Graphics::ScopedSaveState clipState (g);
            g.reduceClipRegion (plot.toNearestInt());
            g.setColour (colour::accent);
            g.strokePath (curve, juce::PathStrokeType (std::max (1.6f, 2.2f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        const float cx = freqToX (cutoff);
        const float cy = dbToY (PluginChrome::computeFilterMagnitudeDb (cutoff, cutoff, reso, steep));
        const float r = std::clamp (5.0f * s, 3.5f, 7.0f);
        g.setColour (colour::canvas);
        g.fillEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f);
        g.setColour (colour::accent);
        g.drawEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f, 2.0f);
    }

    void EffectEditor::paintDynamicsVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        const char* title = fxType == dsp::EffectType::gate            ? "GATE TRANSFER CURVE + GAIN REDUCTION"
                          : fxType == dsp::EffectType::limiter         ? "TRUE-PEAK LIMITER CEILING + GAIN REDUCTION"
                          : fxType == dsp::EffectType::deEsser         ? "SIBILANCE DETECTOR BAND + GAIN REDUCTION"
                          : fxType == dsp::EffectType::softClipper     ? "SOFT CLIPPER TRANSFER CURVE + REDUCTION"
                          : fxType == dsp::EffectType::transientShaper ? "TRANSIENT ATTACK / SUSTAIN ENVELOPE"
                                                                       : "DYNAMICS TRANSFER CURVE + GAIN REDUCTION";
        g.drawText (title, hdr, juce::Justification::centredLeft);

        inner.removeFromTop (4.0f * s);
        auto meterCol = inner.removeFromRight (std::max (120.0f * s, inner.getWidth() * 0.28f));
        inner.removeFromRight (12.0f * s);

        // Left: parameter-driven curve plot
        auto plot = inner;
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plot, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (plot.reduced (0.5f), 6.0f * s, 1.0f);

        // 1:1 unity reference line
        g.setColour (colour::hairline);
        g.drawLine (plot.getX() + 6.0f, plot.getBottom() - 6.0f, plot.getRight() - 6.0f, plot.getY() + 6.0f, 1.0f);

        juce::Path curve;
        constexpr int pts = 120;
        for (int i = 0; i <= pts; ++i)
        {
            const float t = static_cast<float> (i) / static_cast<float> (pts);
            float xNorm = t;
            float yNorm = t;
            if (fxType == dsp::EffectType::transientShaper)
            {
                const float atk = readParam ("attack", 0.0f);
                const float sus = readParam ("sustain", 0.0f);
                const float baseEnv = std::exp (-t * 4.2f) * (1.0f - std::exp (-t * 45.0f));
                const float attackBoost = std::exp (-std::pow ((t - 0.08f) / 0.07f, 2.0f)) * atk * 0.42f;
                const float sustainBoost = std::exp (-std::pow ((t - 0.45f) / 0.28f, 2.0f)) * sus * 0.32f;
                yNorm = std::clamp (baseEnv * 0.95f + attackBoost + sustainBoost, 0.02f, 0.96f);
            }
            else if (fxType == dsp::EffectType::deEsser)
            {
                const float freq = readParam ("freq", 6500.0f);
                const float range = readParam ("range", -8.0f);
                const bool wide = readParam ("wide", 0.0f) >= 0.5f;
                const double hz = 20.0 * std::pow (1000.0, static_cast<double> (t));
                const double weight = wide ? 1.0 : (1.0 / (1.0 + std::pow (static_cast<double> (freq) / std::max (20.0, hz), 4.0)));
                const double cutDb = static_cast<double> (range) * weight;
                yNorm = static_cast<float> (std::clamp (0.78 + cutDb / 30.0, 0.08, 0.92));
            }
            else
            {
                const float inDb = -60.0f + t * 60.0f;
                float outDb = inDb;
                if (fxType == dsp::EffectType::compressor)
                {
                    const float thr = readParam ("threshold", -18.0f);
                    const float ratio = std::max (1.0f, readParam ("ratio", 4.0f));
                    const float knee = std::max (0.0f, readParam ("knee", 6.0f));
                    const float makeup = readParam ("makeup", 0.0f);
                    if (knee > 0.1f && std::abs (inDb - thr) < knee * 0.5f)
                    {
                        const float diff = inDb - thr + knee * 0.5f;
                        outDb = inDb + (1.0f / ratio - 1.0f) * diff * diff / (2.0f * knee);
                    }
                    else if (inDb > thr)
                    {
                        outDb = thr + (inDb - thr) / ratio;
                    }
                    outDb += makeup;
                }
                else if (fxType == dsp::EffectType::gate)
                {
                    const float thr = readParam ("threshold", -50.0f);
                    const float range = readParam ("range", -60.0f);
                    if (inDb < thr)
                        outDb = std::max (inDb + range, thr - (thr - inDb) * 4.0f);
                }
                else if (fxType == dsp::EffectType::limiter)
                {
                    const float ceil = readParam ("ceiling", -1.0f);
                    const float gain = readParam ("gain", 0.0f);
                    outDb = std::min (ceil, inDb + gain);
                }
                else if (fxType == dsp::EffectType::softClipper)
                {
                    const float drive = readParam ("drive", 0.0f);
                    const float ceil = readParam ("ceiling", -0.3f);
                    const float soft = readParam ("softness", 0.5f);
                    const float driven = inDb + drive;
                    const float kneeStart = ceil - soft * 10.0f;
                    if (driven <= kneeStart) outDb = driven;
                    else outDb = kneeStart + (ceil - kneeStart) * std::tanh ((driven - kneeStart) / std::max (0.5f, ceil - kneeStart));
                }
                yNorm = std::clamp ((outDb + 60.0f) / 60.0f, 0.0f, 1.0f);
            }
            const float px = plot.getX() + 6.0f + xNorm * (plot.getWidth() - 12.0f);
            const float py = plot.getBottom() - 6.0f - yNorm * (plot.getHeight() - 12.0f);
            if (i == 0) curve.startNewSubPath (px, py); else curve.lineTo (px, py);
        }
        g.setColour (colour::accent);
        g.strokePath (curve, juce::PathStrokeType (std::max (1.6f, 2.2f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Right: live Gain Reduction meter card
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (meterCol, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (meterCol.reduced (0.5f), 6.0f * s, 1.0f);

        auto mr = meterCol.reduced (10.0f * s, 8.0f * s);
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText (fxType == dsp::EffectType::transientShaper ? "OUTPUT / MIX" : "GAIN REDUCTION",
                    mr.removeFromTop (16.0f * s), juce::Justification::centredLeft);

        g.setColour (colour::accent);
        g.setFont (monoFont (std::clamp (20.0f * s, 13.0f, 26.0f)));
        const juce::String grText = fxType == dsp::EffectType::transientShaper
            ? PluginChrome::formatParamValue (dsp::paramSpecs (fxType)[2], readParam ("output", 0.0f))
            : (juce::String (reductionDb, 1) + " dB");
        g.drawText (grText, mr.removeFromTop (32.0f * s), juce::Justification::centredLeft);

        mr.removeFromTop (8.0f * s);
        auto bar = mr.removeFromTop (14.0f * s);
        g.setColour (colour::meterTrack);
        g.fillRoundedRectangle (bar, 4.0f * s);
        const float amount = juce::jlimit (0.0f, 1.0f, -reductionDb / 24.0f);
        if (amount > 0.005f)
        {
            g.setColour (colour::accent);
            g.fillRoundedRectangle (bar.withLeft (bar.getRight() - bar.getWidth() * amount), 4.0f * s);
        }
        mr.removeFromTop (6.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (monoFont (std::clamp (9.5f * s, 7.5f, 11.5f)));
        g.drawText ("-24 dB", mr.withWidth (mr.getWidth() * 0.5f), juce::Justification::topLeft);
        g.drawText ("0 dB", mr.withLeft (mr.getCentreX()), juce::Justification::topRight);
    }

    void EffectEditor::paintAnalogVuVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText (fxType == dsp::EffectType::fetCompressor ? "FET GAIN REDUCTION VU + LEVELING CURVE" : "OPTO GAIN REDUCTION VU + LEVELING CURVE",
                    hdr, juce::Justification::centredLeft);

        inner.removeFromTop (4.0f * s);
        auto vuArea = inner.removeFromRight (inner.getWidth() * 0.56f);
        inner.removeFromRight (12.0f * s);

        // Left: leveling transfer curve
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (inner, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (inner.reduced (0.5f), 6.0f * s, 1.0f);
        g.setColour (colour::hairline);
        g.drawLine (inner.getX() + 6.0f, inner.getBottom() - 6.0f, inner.getRight() - 6.0f, inner.getY() + 6.0f, 1.0f);

        const float driveAmt = fxType == dsp::EffectType::fetCompressor
            ? (readParam ("input", 0.0f) / 36.0f)
            : (readParam ("peakReduction", 0.3f));
        const float ratioScale = fxType == dsp::EffectType::fetCompressor ? (0.35f + 0.5f * std::clamp (driveAmt, 0.0f, 1.0f)) : (0.25f + 0.55f * driveAmt);
        juce::Path lvl;
        for (int i = 0; i <= 80; ++i)
        {
            const float t = static_cast<float> (i) / 80.0f;
            const float y = t < 0.35f ? t : (0.35f + (t - 0.35f) * (1.0f - ratioScale));
            const float px = inner.getX() + 6.0f + t * (inner.getWidth() - 12.0f);
            const float py = inner.getBottom() - 6.0f - std::clamp (y, 0.0f, 1.0f) * (inner.getHeight() - 12.0f);
            if (i == 0) lvl.startNewSubPath (px, py); else lvl.lineTo (px, py);
        }
        g.setColour (colour::accent);
        g.strokePath (lvl, juce::PathStrokeType (std::max (1.6f, 2.2f * s)));

        // Right: crisp high-contrast tokenized analog GR VU needle meter
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (vuArea, 8.0f * s);
        g.setColour (colour::line);
        g.drawRoundedRectangle (vuArea.reduced (0.5f), 8.0f * s, 1.0f);

        const auto pivot = juce::Point<float> (vuArea.getCentreX(), vuArea.getBottom() - 14.0f * s);
        const float arcR = std::min (vuArea.getWidth() * 0.44f, vuArea.getHeight() * 0.74f);
        const float startA = -0.82f;
        const float endA = 0.82f;

        juce::Path scaleArc;
        scaleArc.addCentredArc (pivot.x, pivot.y, arcR, arcR, 0.0f, startA, endA, true);
        g.setColour (colour::lineStrong);
        g.strokePath (scaleArc, juce::PathStrokeType (1.5f * s));

        g.setFont (monoFont (std::clamp (9.5f * s, 7.5f, 11.5f)));
        const std::pair<float, const char*> marks[] = {
            { 0.0f, "-20" }, { 0.25f, "-10" }, { 0.5f, "-5" }, { 0.75f, "-2" }, { 1.0f, "0" }
        };
        for (const auto& [frac, lbl] : marks)
        {
            const float a = startA + frac * (endA - startA);
            g.setColour (colour::textDim);
            g.drawLine ({ pivot.getPointOnCircumference (arcR - 6.0f * s, a),
                          pivot.getPointOnCircumference (arcR + 3.0f * s, a) }, 1.4f);
            const auto pt = pivot.getPointOnCircumference (arcR - 18.0f * s, a);
            g.drawText (lbl, juce::Rectangle<float> (pt.x - 16.0f * s, pt.y - 7.0f * s, 32.0f * s, 14.0f * s), juce::Justification::centred);
        }

        // Needle driven by real measured reductionDb (0 dB rests on right, deeper GR swings left)
        const float grNorm = juce::jlimit (0.0f, 1.0f, 1.0f + reductionDb / 20.0f);
        const float needleA = startA + grNorm * (endA - startA);
        g.setColour (colour::accent);
        g.drawLine ({ pivot, pivot.getPointOnCircumference (arcR + 2.0f * s, needleA) }, std::max (1.6f, 2.2f * s));
        g.setColour (colour::control);
        g.fillEllipse (pivot.x - 6.0f * s, pivot.y - 6.0f * s, 12.0f * s, 12.0f * s);
        g.setColour (colour::lineStrong);
        g.drawEllipse (pivot.x - 6.0f * s, pivot.y - 6.0f * s, 12.0f * s, 12.0f * s, 1.2f);

        g.setColour (colour::accent);
        g.setFont (monoFont (std::clamp (12.0f * s, 9.0f, 14.5f)));
        g.drawText ("GR " + juce::String (reductionDb, 1) + " dB",
                    juce::Rectangle<float> (vuArea.getX() + 10.0f * s, vuArea.getBottom() - 24.0f * s, vuArea.getWidth() - 20.0f * s, 18.0f * s),
                    juce::Justification::centredRight);
    }

    void EffectEditor::paintReverbVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        const float sizeOrDecay = fxType == dsp::EffectType::spaceReverb ? readParam ("decay", 2.0f) / 10.0f : readParam ("size", 0.6f);
        const float predelay = readParam ("predelay", 10.0f);
        const float damping = readParam ("damping", 0.5f);

        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText ("REVERB DECAY ENVELOPE + EARLY REFLECTIONS", hdr, juce::Justification::centredLeft);

        inner.removeFromTop (4.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (inner, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (inner.reduced (0.5f), 6.0f * s, 1.0f);

        auto plot = inner.reduced (10.0f * s, 8.0f * s);
        const float preFrac = std::clamp (predelay / 200.0f, 0.0f, 0.25f);
        const float tailStart = plot.getX() + preFrac * plot.getWidth();

        // Deterministic early reflection impulses
        g.setColour (colour::lineStrong);
        for (int i = 0; i < 6; ++i)
        {
            const float ex = tailStart + (static_cast<float> (i) * 0.032f) * plot.getWidth();
            const float eh = plot.getHeight() * (0.78f - static_cast<float> (i) * 0.08f);
            g.drawLine (ex, plot.getBottom(), ex, plot.getBottom() - eh, 1.5f);
        }

        // Exponential decay curve shaped by size/decay & damping
        juce::Path env, fill;
        const float decayRate = 1.6f + (1.0f - std::clamp (sizeOrDecay, 0.05f, 1.0f)) * 4.5f + damping * 1.4f;
        fill.startNewSubPath (tailStart, plot.getBottom());
        for (int i = 0; i <= 100; ++i)
        {
            const float t = static_cast<float> (i) / 100.0f;
            const float px = tailStart + t * (plot.getRight() - tailStart);
            const float amp = std::exp (-t * decayRate);
            const float py = plot.getBottom() - amp * plot.getHeight() * 0.9f;
            if (i == 0) env.startNewSubPath (px, py); else env.lineTo (px, py);
            fill.lineTo (px, py);
        }
        fill.lineTo (plot.getRight(), plot.getBottom());
        fill.closeSubPath();
        g.setColour (colour::accentSoft);
        g.fillPath (fill);
        g.setColour (colour::accent);
        g.strokePath (env, juce::PathStrokeType (std::max (1.6f, 2.2f * s)));
    }

    void EffectEditor::paintDelayVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        const float fb = std::clamp (readParam ("feedback", 0.35f), 0.0f, 0.95f);
        const float timeVal = readParam ("time", 0.5f);
        const bool pingPong = readParam ("pingPong", 0.0f) >= 0.5f || (fxType == dsp::EffectType::echoDelay && juce::roundToInt (readParam ("mode", 0.0f)) == 2);

        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText (pingPong ? "REPEAT TAP TIMELINE (PING-PONG L/R)" : "REPEAT TAP IMPULSE TIMELINE", hdr, juce::Justification::centredLeft);

        inner.removeFromTop (4.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (inner, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (inner.reduced (0.5f), 6.0f * s, 1.0f);

        auto plot = inner.reduced (14.0f * s, 12.0f * s);
        const float midY = plot.getCentreY();
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (midY), plot.getX(), plot.getRight());

        const int taps = 10;
        const float spacing = std::clamp (0.055f + timeVal * 0.035f, 0.06f, 0.11f) * plot.getWidth();
        for (int i = 0; i < taps; ++i)
        {
            const float x = plot.getX() + static_cast<float> (i) * spacing;
            if (x > plot.getRight() - 4.0f)
                break;
            const float amp = (i == 0) ? 1.0f : std::pow (std::max (0.05f, fb), static_cast<float> (i));
            const float h = amp * plot.getHeight() * 0.44f;
            const bool up = ! pingPong || (i % 2 == 0);
            g.setColour (i == 0 ? colour::text : colour::accent);
            g.drawLine (x, midY, x, up ? (midY - h) : (midY + h), std::max (2.0f, 3.0f * s));
            g.fillEllipse (x - 3.0f * s, (up ? (midY - h) : (midY + h)) - 3.0f * s, 6.0f * s, 6.0f * s);
        }
    }

    void EffectEditor::paintModulationVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText (fxType == dsp::EffectType::phaser ? "PHASER SWEPT NOTCH RESPONSE" : "CHORUS DUAL-VOICE MODULATION",
                    hdr, juce::Justification::centredLeft);

        inner.removeFromTop (4.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (inner, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (inner.reduced (0.5f), 6.0f * s, 1.0f);

        auto plot = inner.reduced (12.0f * s, 10.0f * s);
        juce::Path p1, p2;
        if (fxType == dsp::EffectType::phaser)
        {
            const float centre = readParam ("centre", 700.0f);
            const float depth = readParam ("depth", 0.7f);
            const float fb = readParam ("feedback", 0.5f);
            const double cLog = std::log10 (std::clamp (static_cast<double> (centre), 100.0, 4000.0) / 20.0) / 3.0;
            for (int i = 0; i <= 140; ++i)
            {
                const float t = static_cast<float> (i) / 140.0f;
                const double dist = (t - cLog) * 14.0;
                const double notches = std::cos (dist * juce::MathConstants<double>::pi * 0.85) * (0.45 + 0.5 * depth) * (0.5 + 0.5 * fb);
                const float px = plot.getX() + t * plot.getWidth();
                const float py = plot.getCentreY() - static_cast<float> (notches) * plot.getHeight() * 0.42f;
                if (i == 0) p1.startNewSubPath (px, py); else p1.lineTo (px, py);
            }
            g.setColour (colour::accent);
            g.strokePath (p1, juce::PathStrokeType (std::max (1.6f, 2.2f * s)));
        }
        else
        {
            const float rate = readParam ("rate", 0.8f);
            const float depth = readParam ("depth", 3.0f) / 10.0f;
            const float cycles = 1.2f + std::clamp (rate, 0.05f, 5.0f) * 0.65f;
            for (int i = 0; i <= 120; ++i)
            {
                const float t = static_cast<float> (i) / 120.0f;
                const float px = plot.getX() + t * plot.getWidth();
                const float y1 = plot.getCentreY() - std::sin (t * cycles * 2.0f * juce::MathConstants<float>::pi) * depth * plot.getHeight() * 0.38f;
                const float y2 = plot.getCentreY() - std::cos (t * cycles * 2.0f * juce::MathConstants<float>::pi) * depth * plot.getHeight() * 0.38f;
                if (i == 0) { p1.startNewSubPath (px, y1); p2.startNewSubPath (px, y2); }
                else { p1.lineTo (px, y1); p2.lineTo (px, y2); }
            }
            g.setColour (colour::lineStrong);
            g.strokePath (p2, juce::PathStrokeType (std::max (1.4f, 1.8f * s)));
            g.setColour (colour::accent);
            g.strokePath (p1, juce::PathStrokeType (std::max (1.6f, 2.2f * s)));
        }
    }

    void EffectEditor::paintSaturatorVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        const float driveDb = readParam ("drive", 6.0f);
        const float driveLin = std::pow (10.0f, driveDb / 20.0f);
        const bool os4x = readParam ("oversample", 1.0f) >= 0.5f;

        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText ("WAVESHAPER TRANSFER CURVE", hdr.removeFromLeft (hdr.getWidth() * 0.65f), juce::Justification::centredLeft);
        g.setFont (monoFont (std::clamp (10.5f * s, 8.0f, 12.5f)));
        g.drawText (os4x ? "4x OS Active" : "1x Direct", hdr, juce::Justification::centredRight);

        inner.removeFromTop (4.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (inner, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (inner.reduced (0.5f), 6.0f * s, 1.0f);

        auto plot = inner.reduced (16.0f * s, 10.0f * s);
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (plot.getCentreY()), plot.getX(), plot.getRight());
        g.drawVerticalLine (juce::roundToInt (plot.getCentreX()), plot.getY(), plot.getBottom());

        juce::Path curve;
        for (int i = 0; i <= 120; ++i)
        {
            const float x = -1.0f + 2.0f * static_cast<float> (i) / 120.0f;
            const float y = std::tanh (x * driveLin) / std::max (0.2f, std::tanh (driveLin));
            const float px = plot.getCentreX() + x * plot.getWidth() * 0.46f;
            const float py = plot.getCentreY() - y * plot.getHeight() * 0.44f;
            if (i == 0) curve.startNewSubPath (px, py); else curve.lineTo (px, py);
        }
        g.setColour (colour::accent);
        g.strokePath (curve, juce::PathStrokeType (std::max (1.6f, 2.2f * s)));
    }

    void EffectEditor::paintPitchVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float s) const
    {
        const float semi = readParam ("semitones", 0.0f);
        const float fine = readParam ("fine", 0.0f);
        const float totalSt = semi + fine * 0.01f;
        const double ratio = std::pow (2.0, static_cast<double> (totalSt) / 12.0);

        auto hdr = inner.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText ("PITCH INTERVAL + RATIO", hdr, juce::Justification::centredLeft);

        inner.removeFromTop (4.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (inner, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (inner.reduced (0.5f), 6.0f * s, 1.0f);

        auto plot = inner.reduced (18.0f * s, 12.0f * s);
        g.setColour (colour::accent);
        g.setFont (monoFont (std::clamp (26.0f * s, 16.0f, 34.0f)));
        const juce::String intervalStr = (totalSt >= 0.0f ? "+" : "") + juce::String (totalSt, 2) + " st   (" + juce::String (ratio, 3) + "x)";
        g.drawText (intervalStr, plot.removeFromTop (44.0f * s), juce::Justification::centred);

        auto track = plot.withSizeKeepingCentre (plot.getWidth() * 0.85f, 10.0f * s);
        g.setColour (colour::meterTrack);
        g.fillRoundedRectangle (track, 5.0f * s);
        const float midX = track.getCentreX();
        const float targetX = track.getX() + std::clamp ((totalSt + 24.0f) / 48.0f, 0.0f, 1.0f) * track.getWidth();
        g.setColour (colour::accent);
        g.fillRoundedRectangle (juce::Rectangle<float> (std::min (midX, targetX), track.getY(), std::max (4.0f, std::abs (targetX - midX)), track.getHeight()), 4.0f * s);
    }

    void EffectEditor::paintVisualizationDeck (juce::Graphics& g, juce::Rectangle<float> deck, float s) const
    {
        PluginChrome::paintDeckCard (g, deck, s);
        const auto inner = deck.reduced (14.0f * s, 10.0f * s);
        switch (fxType)
        {
            case dsp::EffectType::eq:
                paintEqVisualization (g, inner, s);
                break;
            case dsp::EffectType::filter:
                paintFilterVisualization (g, inner, s);
                break;
            case dsp::EffectType::fetCompressor:
            case dsp::EffectType::optoLeveler:
                paintAnalogVuVisualization (g, inner, s);
                break;
            case dsp::EffectType::compressor:
            case dsp::EffectType::gate:
            case dsp::EffectType::limiter:
            case dsp::EffectType::deEsser:
            case dsp::EffectType::softClipper:
            case dsp::EffectType::transientShaper:
                paintDynamicsVisualization (g, inner, s);
                break;
            case dsp::EffectType::reverb:
            case dsp::EffectType::spaceReverb:
                paintReverbVisualization (g, inner, s);
                break;
            case dsp::EffectType::delay:
            case dsp::EffectType::echoDelay:
                paintDelayVisualization (g, inner, s);
                break;
            case dsp::EffectType::chorus:
            case dsp::EffectType::phaser:
                paintModulationVisualization (g, inner, s);
                break;
            case dsp::EffectType::saturator:
                paintSaturatorVisualization (g, inner, s);
                break;
            case dsp::EffectType::pitchShift:
                paintPitchVisualization (g, inner, s);
                break;
            default:
                paintEqVisualization (g, inner, s);
                break;
        }
    }

    void EffectEditor::paint (juce::Graphics& g)
    {
        if (chrome == nullptr)
            return;
        chrome->paint (g, getLocalBounds(), uiScale, true);

        if (gatePresenter != nullptr)
        {
            gatePresenter->paint (g, getLocalBounds(), uiScale);
            return;
        }
        if (filterPresenter != nullptr)
        {
            filterPresenter->paint (g, getLocalBounds(), uiScale);
            return;
        }

        const auto upper = chrome->upperDeckArea (getLocalBounds(), uiScale).toFloat();
        paintVisualizationDeck (g, upper, uiScale);

        const auto lower = chrome->lowerDeckArea (getLocalBounds(), uiScale).toFloat();
        PluginChrome::paintDeckCard (g, lower, uiScale);
    }

    void EffectEditor::resized()
    {
        if (baseWidth > 0)
            uiScale = clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                            static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));

        if (chrome == nullptr)
            return;
        chrome->layout (getLocalBounds(), uiScale);

        if (gatePresenter != nullptr)
        {
            gatePresenter->layout (getLocalBounds(), uiScale);
            return;
        }
        if (filterPresenter != nullptr)
        {
            filterPresenter->layout (getLocalBounds(), uiScale);
            return;
        }

        // Lower single-row control deck: up to 6 evenly spaced primary controls in ONE horizontal row
        const auto lower = chrome->lowerDeckArea (getLocalBounds(), uiScale).reduced (std::max (8, juce::roundToInt (14.0f * uiScale)),
                                                                                      std::max (4, juce::roundToInt (8.0f * uiScale)));
        const int count = cells.size();
        if (count > 0)
        {
            const int cellW = std::max (56, lower.getWidth() / count);
            for (int i = 0; i < count; ++i)
                cells[i]->setBounds (lower.getX() + i * cellW, lower.getY(), cellW, lower.getHeight());
        }
    }
}
