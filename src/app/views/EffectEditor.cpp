#include "EffectEditor.h"
#include "EffectPresetView.h"
#include "../EffectPresets.h"
#include "../SetupSettings.h"
#include "../ui/TablerIcons.h"
#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Dynamics.h>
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
            if (gateHostMode || filterHostMode || fetHostMode || transientHostMode)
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
            if (gateHostMode || filterHostMode || fetHostMode || transientHostMode)
            {
                if (! spec.toggle && dsp::choiceCount (spec) == 0)
                    knob.setBounds (getLocalBounds());
                else
                    toggle.setVisible (false);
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
        bool fetHostMode = false;
        bool transientHostMode = false;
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

    // =========================================================================
    // Isolated Mr FET v5.1 Presenter (instantiated ONLY for EffectType::fetCompressor)
    // =========================================================================
    namespace
    {
        constexpr int kFetHistoryCap = 121; // 4.0 seconds at 30 Hz + current edge
        constexpr double kFetHistoryWindowSec = 4.0;
        constexpr std::array<int, 8> kFetDialOrder {
            dsp::fet::inputIndex,   dsp::fet::outputIndex,
            dsp::fet::attackIndex,  dsp::fet::releaseIndex, dsp::fet::ratioIndex,
            dsp::fet::keyCutIndex,
            dsp::fet::colourIndex,  dsp::fet::mixIndex
        };
        constexpr std::array<float, 8> kFetDialCenterX {
            64.0f, 161.0f, 267.0f, 364.0f, 461.0f, 571.0f, 677.0f, 774.0f
        };

        [[nodiscard]] juce::String fetUtf8Minus()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92");
        }

        [[nodiscard]] juce::String fetUtf8Micro()
        {
            return juce::String::fromUTF8 ("\xC2\xB5");
        }

        [[nodiscard]] juce::String fetUtf8MidDot()
        {
            return juce::String::fromUTF8 ("\xC2\xB7");
        }

        [[nodiscard]] juce::String fetUtf8Times()
        {
            return juce::String::fromUTF8 ("\xC3\x97");
        }

        [[nodiscard]] juce::Colour fetFieldSurface() noexcept
        {
            return colour::canvas;
        }

        [[nodiscard]] juce::Colour fetHairline() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.19f);
        }

        [[nodiscard]] juce::Colour fetStroke() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.27f);
        }

        [[nodiscard]] juce::Colour fetTealColour() noexcept
        {
            const auto& lk = currentLook();
            if (lk.id == "high-contrast")
                return colour::band4.brighter (0.28f);
            return lk.dark ? colour::band5.interpolatedWith (colour::band4, 0.35f)
                           : colour::band5.darker (0.38f);
        }

        [[nodiscard]] juce::Colour fetReadableColour (juce::Colour c) noexcept
        {
            const auto& lk = currentLook();
            return c.interpolatedWith (colour::text, lk.dark ? 0.20f : 0.42f);
        }

        [[nodiscard]] float fetChooseHistorySpan (float maxDepthDb, float prevSpan) noexcept
        {
            constexpr std::array<float, 5> kSpans { 6.0f, 12.0f, 24.0f, 48.0f, 72.0f };
            float target = 6.0f;
            for (float sp : kSpans)
            {
                if (maxDepthDb <= sp)
                {
                    target = sp;
                    break;
                }
                target = 72.0f;
            }
            if (target >= prevSpan)
                return target;
            // Shrink only with 15% hysteresis below target span to prevent scale jitter
            if (maxDepthDb < target * 0.85f)
                return target;
            return prevSpan;
        }

        [[nodiscard]] bool parseFetNumeric (const juce::String& raw, int paramIdx, double& outVal)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (fetUtf8Minus(), "-");
            if (paramIdx == dsp::fet::keyCutIndex && s == "off")
            {
                outVal = 20.0;
                return true;
            }
            if (paramIdx == dsp::fet::allIndex || paramIdx == dsp::fet::compressIndex)
            {
                if (s == "on" || s == "1" || s == "true") { outVal = 1.0; return true; }
                if (s == "off" || s == "0" || s == "false") { outVal = 0.0; return true; }
                return false;
            }
            const bool isKhz = (paramIdx == dsp::fet::keyCutIndex) && s.endsWith ("khz");
            s = s.replace ("db", "").replace (":1", "").replace ("khz", "").replace ("hz", "")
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
            if (paramIdx == dsp::fet::colourIndex || paramIdx == dsp::fet::mixIndex)
                outVal = val * 0.01;
            else if (isKhz)
                outVal = val * 1000.0;
            else
                outVal = val;
            return true;
        }

        [[nodiscard]] juce::String formatFetDbAxisTick (float v)
        {
            if (std::abs (v) < 1.0e-3f)
                return "0";
            const float rounded = std::round (v);
            if (std::abs (v - rounded) < 0.05f)
                return juce::String (juce::roundToInt (rounded));
            return juce::String (v, 1);
        }
    }

    struct EffectEditor::FetPresenter final
    {
        struct HistoryEntry
        {
            double timeSec = 0.0;
            std::optional<float> rawDb;
            std::optional<float> needleDb;
        };

        struct LayoutFrame
        {
            float sx = 1.0f;
            float sy = 1.0f;
            float s = 1.0f;
            float bodyTop = 79.0f;
            float bodyScaleY = 1.0f;
            int ox = 0;
            int oy = 0;
            bool compact = false;

            [[nodiscard]] float mapX (float lx) const noexcept { return static_cast<float> (ox) + lx * sx; }
            [[nodiscard]] float mapY (float ly) const noexcept { return static_cast<float> (oy) + bodyTop + (ly - 79.0f) * bodyScaleY; }
            [[nodiscard]] float mapW (float lw) const noexcept { return lw * sx; }
            [[nodiscard]] float mapH (float lh) const noexcept { return lh * bodyScaleY; }
            [[nodiscard]] juce::Rectangle<float> rf (float x, float y, float w, float h) const noexcept
            {
                return { mapX (x), mapY (y), mapW (w), mapH (h) };
            }
            [[nodiscard]] juce::Rectangle<int> ri (float x, float y, float w, float h) const noexcept
            {
                return { juce::roundToInt (mapX (x)), juce::roundToInt (mapY (y)),
                         std::max (10, juce::roundToInt (mapW (w))),
                         std::max (10, juce::roundToInt (mapH (h))) };
            }
        };

        static LayoutFrame computeFrame (juce::Rectangle<int> bounds) noexcept
        {
            LayoutFrame f;
            f.ox = bounds.getX();
            f.oy = bounds.getY();
            f.sx = static_cast<float> (bounds.getWidth()) / 960.0f;
            f.sy = static_cast<float> (bounds.getHeight()) / 508.0f;
            f.s = std::min (f.sx, f.sy);
            f.compact = (f.s < 0.70f);

            // Guarantee zero overlap with PluginChrome's 78px header (min 40px) and 44px footer (min 28px) at 50%..200%
            const float chromeHeaderEnd = static_cast<float> (std::max (40, juce::roundToInt (78.0f * f.sy))) + std::max (1.0f, f.sy);
            const float chromeFooterTop = static_cast<float> (bounds.getHeight()
                                                              - std::max (28, juce::roundToInt (44.0f * f.sy))
                                                              - std::max (2, juce::roundToInt (6.0f * f.sy))) - 2.0f;
            const float desiredTop = 79.0f * f.sy;
            const float desiredBot = 457.0f * f.sy;
            if (desiredTop >= chromeHeaderEnd - 1.5f && desiredBot <= chromeFooterTop + 1.5f)
            {
                f.bodyTop = desiredTop;
                f.bodyScaleY = f.sy;
            }
            else
            {
                f.bodyTop = std::max (desiredTop, chromeHeaderEnd);
                const float availH = std::max (60.0f, chromeFooterTop - f.bodyTop);
                f.bodyScaleY = availH / (457.0f - 79.0f);
            }
            return f;
        }

        struct KnobLnf final : public juce::LookAndFeel_V4
        {
            explicit KnobLnf (FetPresenter& p) : presenter (p) {}

            void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                   float startAngle, float endAngle, juce::Slider& s) override
            {
                const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
                const float side = std::min (bounds.getWidth(), bounds.getHeight());
                const float arcR = side * (28.0f / 72.0f);
                const float scale = arcR / 28.0f;
                const auto centre = bounds.getCentre();
                const float angle = startAngle + pos * (endAngle - startAngle);
                const int paramIdx = static_cast<int> (s.getProperties().getWithDefault ("fetParamIndex", 0));
                const bool compact = presenter.owner.currentScale() < 0.70f;
                const bool enabled = presenter.isParamVisuallyActive (paramIdx);

                const auto& lk = currentLook();
                const auto baseCol = presenter.semanticColourForParam (paramIdx);
                const auto activeCol = enabled ? baseCol : colour::panel.interpolatedWith (colour::textDim, 0.69f);
                const juce::Colour dialBase = colour::control.interpolatedWith (colour::text, lk.dark ? 0.04f : -0.02f);
                const juce::Colour shade = colour::canvas.darker (lk.dark ? 0.65f : 0.20f);
                const juce::Colour ringBg = colour::panel.interpolatedWith (colour::text, 0.22f);
                const juce::Colour minorTickCol = colour::panel.interpolatedWith (colour::text, 0.34f);
                const juce::Colour majorTickCol = colour::textDim;

                // 1. Perimeter radial ticks (16 steps at >=70%, 8 major-only at <70%)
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

                // 2. 278-degree track arc + bipolar or unipolar value arc
                const auto& sp = dsp::paramSpecs (dsp::EffectType::fetCompressor)[static_cast<size_t> (paramIdx)];
                const bool bipolar = (sp.min < 0.0f && sp.max > 0.0f);
                const float zeroFrac = bipolar ? ((0.0f - sp.min) / (sp.max - sp.min)) : 0.0f;
                const float zeroAngle = startAngle + zeroFrac * (endAngle - startAngle);

                const float trackStroke = std::max (1.6f, 3.6f * scale);
                const float valStroke   = std::max (1.8f, 4.0f * scale);
                {
                    juce::Path track;
                    track.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
                    g.setColour (ringBg);
                    g.strokePath (track, juce::PathStrokeType (trackStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }
                if (std::abs (angle - zeroAngle) > 0.01f)
                {
                    juce::Path valArc;
                    const float a0 = std::min (zeroAngle, angle);
                    const float a1 = std::max (zeroAngle, angle);
                    valArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, a0, a1, true);
                    g.setColour (activeCol);
                    g.strokePath (valArc, juce::PathStrokeType (valStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }
                if (bipolar)
                {
                    g.setColour (activeCol);
                    g.drawLine ({ centre.getPointOnCircumference (arcR + 4.0f * scale, zeroAngle),
                                  centre.getPointOnCircumference (arcR + 7.2f * scale, zeroAngle) },
                                std::max (1.2f, 2.0f * scale));
                }

                // 3. Drop shadow, alloy bevel, and brushed dome face
                {
                    const float shR = arcR * 0.97f;
                    const auto shC = centre.translated (0.0f, 3.0f * scale);
                    juce::ColourGradient shGrad (shade.withAlpha (lk.dark ? 0.85f : 0.24f), shC.x, shC.y,
                                                 shade.withAlpha (0.0f), shC.x + shR, shC.y, true);
                    g.setGradientFill (shGrad);
                    g.fillEllipse (juce::Rectangle<float> (shR * 2.0f, shR * 2.0f).withCentre (shC));
                }
                {
                    const float outerR = arcR * 0.91f;
                    g.setColour (shade);
                    g.fillEllipse (juce::Rectangle<float> (outerR * 2.0f, outerR * 2.0f).withCentre (centre));

                    const float alloyR = arcR * 0.87f;
                    juce::ColourGradient alloyGrad (dialBase.interpolatedWith (colour::text, 0.65f), centre.x, centre.y - alloyR,
                                                    dialBase.interpolatedWith (colour::text, 0.34f), centre.x, centre.y + alloyR, false);
                    alloyGrad.addColour (0.33, dialBase.interpolatedWith (colour::text, 0.22f));
                    alloyGrad.addColour (0.67, shade);
                    g.setGradientFill (alloyGrad);
                    g.fillEllipse (juce::Rectangle<float> (alloyR * 2.0f, alloyR * 2.0f).withCentre (centre));

                    const float midR = arcR * 0.82f;
                    g.setColour (dialBase);
                    g.fillEllipse (juce::Rectangle<float> (midR * 2.0f, midR * 2.0f).withCentre (centre));

                    const float faceR = arcR * 0.77f;
                    juce::ColourGradient faceGrad (dialBase.brighter (lk.dark ? 0.16f : 0.34f),
                                                   centre.x - faceR * 0.08f, centre.y - faceR * 0.44f,
                                                   dialBase.interpolatedWith (shade, lk.dark ? 0.45f : 0.18f),
                                                   centre.x + faceR * 0.65f, centre.y + faceR * 0.72f, true);
                    faceGrad.addColour (0.50, dialBase);
                    g.setGradientFill (faceGrad);
                    g.fillEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre));
                    g.setColour (shade.withAlpha (0.85f));
                    g.drawEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre), std::max (0.6f, 0.82f * scale));

                    const float rimR = arcR * 0.73f;
                    g.setColour (dialBase.interpolatedWith (colour::text, 0.16f));
                    g.drawEllipse (juce::Rectangle<float> (rimR * 2.0f, rimR * 2.0f).withCentre (centre), std::max (0.5f, 0.85f * scale));

                    if (! compact)
                    {
                        g.setColour (dialBase.interpolatedWith (colour::text, 0.14f).withAlpha (0.35f));
                        for (int j = 0; j < 7; ++j)
                        {
                            const float rr = arcR * (0.22f + static_cast<float> (j) * 0.065f);
                            g.drawEllipse (juce::Rectangle<float> (rr * 2.0f, rr * 2.0f).withCentre (centre), 0.30f * scale);
                        }
                    }
                }

                // 4. High-contrast pointer line + endpoint bead
                {
                    const auto p0 = centre.getPointOnCircumference (arcR * 0.24f, angle);
                    const auto p1 = centre.getPointOnCircumference (arcR * 0.68f, angle);
                    g.setColour (shade.withAlpha (0.92f));
                    g.drawLine ({ p0, p1 }, std::max (2.0f, 4.1f * scale));
                    g.setColour (enabled ? colour::text : colour::textDim);
                    g.drawLine ({ p0, p1 }, std::max (1.4f, 2.9f * scale));

                    const auto dotPt = centre.getPointOnCircumference (arcR, angle);
                    const float dotR = std::max (1.8f, 3.25f * scale);
                    g.setColour (activeCol);
                    g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt));
                    g.setColour (fetFieldSurface());
                    g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt), std::max (0.65f, 1.15f * scale));
                }

                // 5. Keyboard focus ring
                if (s.hasKeyboardFocus (false))
                {
                    const float focusR = arcR + 7.5f * scale;
                    g.setColour (colour::accent);
                    g.drawEllipse (juce::Rectangle<float> (focusR * 2.0f, focusR * 2.0f).withCentre (centre), std::max (1.4f, 1.8f * scale));
                }
            }

            FetPresenter& presenter;
        };

        struct ViewTabs final : public juce::Component, public juce::SettableTooltipClient
        {
            explicit ViewTabs (FetPresenter& p) : presenter (p)
            {
                setWantsKeyboardFocus (true);
                setTitle ("Graph view selector: History or Curve");
                setTooltip ("Switch between Sampled GR History (4 s) and Static Detector Curve (Left/Right or Enter/Space)");
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat();
                const float s = std::min (r.getWidth() / 181.0f, r.getHeight() / 30.0f);
                const bool compact = presenter.owner.currentScale() < 0.70f;
                const float rad = std::clamp (7.0f * s, 3.5f, 12.0f);

                g.setColour (fetFieldSurface());
                g.fillRoundedRectangle (r, rad);
                g.setColour (hasKeyboardFocus (false) ? colour::accent : fetStroke());
                g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

                const bool curve = (presenter.viewMode == 1);
                const float pad = std::max (2.0f, 3.0f * s);
                const float histW = r.getWidth() * (90.0f / 181.0f);
                const float curvX = r.getWidth() * (95.0f / 181.0f);
                const float curvW = r.getWidth() - curvX - pad;
                const auto pillRect = curve
                    ? juce::Rectangle<float> (r.getX() + curvX, r.getY() + pad, std::max (10.0f, curvW), std::max (8.0f, r.getHeight() - 2.0f * pad))
                    : juce::Rectangle<float> (r.getX() + pad, r.getY() + pad, std::max (10.0f, histW), std::max (8.0f, r.getHeight() - 2.0f * pad));
                g.setColour (colour::accent);
                g.fillRoundedRectangle (pillRect, std::clamp (5.0f * s, 2.5f, 9.0f));

                const float fSz = std::clamp ((compact ? 15.2f : 13.0f) * s, 8.5f, 22.0f);
                g.setFont (font (fSz, Weight::semibold));
                const auto histBox = juce::Rectangle<float> (r.getX() + pad, r.getY(), histW, r.getHeight());
                const auto curvBox = juce::Rectangle<float> (r.getX() + curvX, r.getY(), std::max (10.0f, curvW), r.getHeight());
                g.setColour (curve ? colour::textDim : colour::onAccent);
                g.drawFittedText ("History", histBox.toNearestInt(), juce::Justification::centred, 1, 0.72f);
                g.setColour (curve ? colour::onAccent : colour::textDim);
                g.drawFittedText ("Curve", curvBox.toNearestInt(), juce::Justification::centred, 1, 0.72f);
            }

            void focusGained (FocusChangeType) override { repaint(); }
            void focusLost (FocusChangeType) override { repaint(); }

            void mouseDown (const juce::MouseEvent& e) override
            {
                grabKeyboardFocus();
                const float split = static_cast<float> (getWidth()) * (93.0f / 181.0f);
                presenter.setViewMode (e.position.x >= split ? 1 : 0);
            }

            bool keyPressed (const juce::KeyPress& k) override
            {
                if (k == juce::KeyPress::leftKey)
                {
                    presenter.setViewMode (0);
                    return true;
                }
                if (k == juce::KeyPress::rightKey)
                {
                    presenter.setViewMode (1);
                    return true;
                }
                if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
                {
                    presenter.setViewMode (1 - presenter.viewMode);
                    return true;
                }
                return false;
            }

            FetPresenter& presenter;
        };

        struct ValueReadout final : public juce::Component, public juce::SettableTooltipClient
        {
            ValueReadout (FetPresenter& p, int idx) : presenter (p), paramIndex (idx)
            {
                const auto& sp = dsp::paramSpecs (dsp::EffectType::fetCompressor)[static_cast<size_t> (idx)];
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
                const float s = std::min (r.getWidth() / 86.0f, r.getHeight() / 20.0f);
                const float rad = std::clamp (5.0f * s, 2.5f, 9.0f);
                const bool compact = presenter.owner.currentScale() < 0.70f;

                g.setColour (fetFieldSurface());
                g.fillRoundedRectangle (r, rad);
                const bool focused = hasKeyboardFocus (true) || (inlineEditor != nullptr && inlineEditor->isVisible());
                g.setColour (focused ? colour::accent : (hovered ? fetStroke() : fetHairline()));
                g.drawRoundedRectangle (r.reduced (0.5f), rad, focused ? 1.5f : 1.0f);

                if (inlineEditor != nullptr && inlineEditor->isVisible())
                    return;

                const bool active = presenter.isParamVisuallyActive (paramIndex);
                const auto baseCol = presenter.semanticColourForParam (paramIndex);
                const auto ink = active ? fetReadableColour (baseCol)
                                        : colour::text.interpolatedWith (colour::textDim, 0.61f);
                const float fSz = std::clamp ((compact ? (text.length() > 8 ? 13.0f : 14.0f) : 12.6f) * s, 8.0f, 22.0f);
                g.setColour (ink);
                g.setFont (monoFont (fSz));
                g.drawFittedText (text, getLocalBounds().reduced (std::max (2, juce::roundToInt (3.0f * s)), 0),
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

                const float s = std::min (static_cast<float> (getWidth()) / 86.0f, static_cast<float> (getHeight()) / 20.0f);
                inlineEditor->setFont (monoFont (std::clamp (12.2f * s, 8.0f, 19.0f)));
                inlineEditor->setColour (juce::TextEditor::backgroundColourId, fetFieldSurface());
                inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
                inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
                inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
                inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
                inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
                inlineEditor->setBounds (getLocalBounds().reduced (2, 1));

                const double v = presenter.paramValue (paramIndex);
                juce::String initTxt;
                if (paramIndex == dsp::fet::colourIndex || paramIndex == dsp::fet::mixIndex)
                    initTxt = juce::String (std::round (v * 1000.0) * 0.1, std::abs (v * 100.0 - std::round (v * 100.0)) < 0.05 ? 0 : 1);
                else if (paramIndex == dsp::fet::inputIndex || paramIndex == dsp::fet::outputIndex)
                    initTxt = juce::String (v, std::abs (v * 10.0 - std::round (v * 10.0)) < 1.0e-4 ? 1 : 2);
                else if (paramIndex == dsp::fet::attackIndex || paramIndex == dsp::fet::releaseIndex)
                    initTxt = juce::String (v, 2);
                else if (paramIndex == dsp::fet::ratioIndex)
                    initTxt = juce::String (v, 1);
                else
                    initTxt = juce::String (std::round (v * 10.0) * 0.1, std::abs (v - std::round (v)) < 0.05 ? 0 : 1);

                inlineEditor->setText (initTxt, false);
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

            FetPresenter& presenter;
            int paramIndex = 0;
            bool hovered = false;
            juce::String text;
            std::unique_ptr<juce::TextEditor> inlineEditor;
        };

        struct SwitchRow final : public juce::Component, public juce::SettableTooltipClient
        {
            SwitchRow (FetPresenter& p, int idx, juce::String titleStr, juce::String tip)
                : presenter (p), paramIndex (idx)
            {
                setWantsKeyboardFocus (true);
                setTitle (titleStr);
                setTooltip (tip);
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat();
                const float sx = r.getWidth() / 94.0f;
                const float sy = r.getHeight() / 31.0f;
                const float s = std::min (sx, sy);
                const bool compact = presenter.owner.currentScale() < 0.70f;
                const bool on = presenter.paramValue (paramIndex) >= 0.5f;
                const float rad = std::clamp (7.0f * s, 3.5f, 12.0f);

                const auto fill = on
                    ? colour::panel.interpolatedWith (colour::accent, 0.14f)
                    : (hovered ? colour::controlHover : colour::control);
                const auto border = hasKeyboardFocus (false) ? colour::accent : (on ? colour::accent : fetStroke());
                g.setColour (fill);
                g.fillRoundedRectangle (r, rad);
                g.setColour (border);
                g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

                // On / Off label on left
                const auto textRect = juce::Rectangle<float> (r.getX() + 9.0f * sx, r.getY(), 34.0f * sx, r.getHeight());
                g.setColour (on ? fetReadableColour (colour::accent) : colour::textDim);
                g.setFont (font (std::clamp ((compact ? 14.5f : 13.0f) * s, 8.5f, 20.0f), Weight::semibold));
                g.drawFittedText (on ? "On" : "Off", textRect.toNearestInt(), juce::Justification::centredLeft, 1, 0.75f);

                // Moving-thumb pill track on right (logical 45..84, y=6..25 inside 94x31)
                const auto track = juce::Rectangle<float> (r.getX() + 45.0f * sx, r.getY() + 6.0f * sy, 39.0f * sx, 19.0f * sy);
                const float trackRad = track.getHeight() * 0.5f;
                g.setColour (on ? colour::accent : fetFieldSurface());
                g.fillRoundedRectangle (track, trackRad);
                g.setColour (colour::lineStrong);
                g.drawRoundedRectangle (track.reduced (0.5f), trackRad, 1.0f);

                const float thumbR = std::max (3.0f, 6.6f * s);
                const float thumbCx = on ? (track.getRight() - track.getHeight() * 0.5f)
                                         : (track.getX() + track.getHeight() * 0.5f);
                const float thumbCy = track.getCentreY();
                g.setColour (on ? colour::onAccent : colour::textDim);
                g.fillEllipse (thumbCx - thumbR, thumbCy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
            }

            void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
            void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
            void focusGained (FocusChangeType) override { repaint(); }
            void focusLost (FocusChangeType) override { repaint(); }

            void mouseDown (const juce::MouseEvent&) override
            {
                grabKeyboardFocus();
                toggleNow();
            }

            bool keyPressed (const juce::KeyPress& k) override
            {
                if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
                {
                    toggleNow();
                    return true;
                }
                return false;
            }

            void toggleNow()
            {
                const bool next = presenter.paramValue (paramIndex) < 0.5f;
                presenter.setToggleParam (paramIndex, next);
            }

            FetPresenter& presenter;
            int paramIndex = 0;
            bool hovered = false;
        };

        struct GraphPlot final : public juce::Component
        {
            explicit GraphPlot (FetPresenter& p) : presenter (p)
            {
                setInterceptsMouseClicks (false, false);
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat();
                const float sx = r.getWidth() / 596.0f;
                const float sy = r.getHeight() / 168.0f;
                const float s = std::min (sx, sy);
                const bool compact = presenter.owner.currentScale() < 0.70f;
                const float rad = std::clamp (7.0f * s, 3.5f, 12.0f);

                const auto plotBg = fetFieldSurface();
                g.setColour (plotBg);
                g.fillRoundedRectangle (r, rad);
                g.setColour (fetHairline());
                g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.0f);

                // Inner data box: logical (40..584, 14..144) relative to plot box (24, 126, 596, 168)
                const float X = r.getX() + 40.0f * sx;
                const float Y = r.getY() + 14.0f * sy;
                const float W = 544.0f * sx;
                const float H = 130.0f * sy;
                const float bot = Y + H;
                const auto dataClip = juce::Rectangle<float> (X, Y, W, H);

                const auto sea = fetTealColour();
                const auto rose = colour::accent;
                const float axisFontSz = std::clamp ((compact ? 13.0f : 11.4f) * s, 7.5f, 19.0f);

                if (presenter.viewMode == 0)
                {
                    // ---------------- HISTORY VIEW (4-second sampled GR + damped needle) ----------------
                    const float span = presenter.historySpanDb;

                    // Horizontal dB lines: 0 at bottom (j=0) to -span at top (j=4)
                    g.setFont (monoFont (axisFontSz));
                    for (int j = 0; j <= 4; ++j)
                    {
                        const float y = bot - (static_cast<float> (j) * 0.25f) * H;
                        g.setColour (plotBg.interpolatedWith (colour::text, j == 0 ? 0.35f : 0.14f));
                        g.drawLine (X, y, X + W, y, 0.9f);
                        g.setColour (colour::textDim);
                        const float dbVal = -static_cast<float> (j) * span * 0.25f;
                        g.drawText (formatFetDbAxisTick (dbVal),
                                    juce::Rectangle<float> (r.getX() + 2.0f * sx, y - 7.0f * sy, 28.0f * sx, 14.0f * sy),
                                    juce::Justification::centredRight, false);
                    }

                    // Vertical time lines (-4 s .. Now): 16 intervals at >=70%, 4 major intervals at <70%
                    const int vSteps = compact ? 4 : 16;
                    const int vStride = compact ? 1 : 4;
                    g.setFont (font (axisFontSz, Weight::medium));
                    for (int j = 0; j <= vSteps; ++j)
                    {
                        const bool major = (j % vStride == 0);
                        const float frac = static_cast<float> (j) / static_cast<float> (vSteps);
                        const float x = X + frac * W;
                        g.setColour (plotBg.interpolatedWith (colour::text, major ? 0.18f : 0.065f));
                        g.drawLine (x, Y, x, bot, 0.85f);
                        if (major)
                        {
                            const int secIdx = j / vStride; // 0..4
                            const juce::String lbl = (secIdx == 4) ? "Now" : (fetUtf8Minus() + juce::String (4 - secIdx) + " s");
                            const auto just = (secIdx == 0) ? juce::Justification::centredLeft
                                            : (secIdx == 4) ? juce::Justification::centredRight
                                                            : juce::Justification::centred;
                            const float boxW = 40.0f * sx;
                            const float bx = (secIdx == 0) ? x : (secIdx == 4 ? x - boxW : x - boxW * 0.5f);
                            g.setColour (colour::textDim);
                            g.drawText (lbl, juce::Rectangle<float> (bx, bot + 4.0f * sy, boxW, 15.0f * sy), just, false);
                        }
                    }

                    g.setColour (colour::textDim);
                    g.setFont (font (std::clamp ((compact ? 12.5f : 11.0f) * s, 7.5f, 18.0f), Weight::semibold));
                    g.drawText ("dB", juce::Rectangle<float> (r.getX() + 2.0f * sx, bot + 4.0f * sy, 28.0f * sx, 15.0f * sy),
                                juce::Justification::centredRight, false);

                    auto yFromGr = [&] (float grDb) -> float
                    {
                        const float norm = std::clamp (grDb / std::max (1.0f, span), -1.0f, 0.0f);
                        return bot + H * norm;
                    };

                    const bool isBypassed = presenter.bypassed;
                    const bool isCompOn = presenter.isCompressOn();
                    const bool liveTelemetry = presenter.hasTelemetry();

                    if (isBypassed || ! isCompOn)
                    {
                        // Bypass or Amp-only: stale history is cleared; clean flat 0 dB rest line (matches Frames 04 & 06)
                        juce::Graphics::ScopedSaveState clipState (g);
                        g.reduceClipRegion (dataClip.expanded (4.0f, 4.0f).toNearestInt());
                        g.setColour (isBypassed ? colour::textDim.withAlpha (0.65f) : rose);
                        g.drawLine (X, bot, X + W, bot, std::max (1.4f, 2.0f * s));
                        const float dotR = std::max (2.2f, 3.6f * s);
                        g.setColour (isBypassed ? colour::textDim : rose);
                        g.fillEllipse (X + W - dotR, bot - dotR, dotR * 2.0f, dotR * 2.0f);
                        g.setColour (plotBg);
                        g.drawEllipse (X + W - dotR, bot - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.8f, 1.2f * s));
                    }
                    else if (liveTelemetry && presenter.historyCount > 0)
                    {
                        juce::Graphics::ScopedSaveState clipState (g);
                        g.reduceClipRegion (dataClip.expanded (1.0f, 4.0f).toNearestInt());

                        const double nowT = presenter.latestHistoryTimeSec();
                        juce::ColourGradient fillGrad (sea.withAlpha (0.72f), X, Y, sea.withAlpha (0.10f), X, bot, false);

                        // Build contiguous valid segments leaving missing samples strictly empty
                        auto flushSeg = [&] (int sIdx, int eIdx)
                        {
                            if (sIdx < 0 || eIdx < sIdx)
                                return;
                            juce::Path rawPath, areaPath, needlePath;
                            float firstX = X, lastX = X, lastNeedleY = bot;
                            for (int k = sIdx; k <= eIdx; ++k)
                            {
                                const auto& entry = presenter.historyRing[static_cast<size_t> (k)];
                                const double age = std::clamp (nowT - entry.timeSec, 0.0, kFetHistoryWindowSec);
                                const float px = X + W * static_cast<float> (1.0 - age / kFetHistoryWindowSec);
                                const float ry = yFromGr (*entry.rawDb);
                                const float ny = yFromGr (entry.needleDb.value_or (*entry.rawDb));
                                if (k == sIdx)
                                {
                                    firstX = px;
                                    rawPath.startNewSubPath (px, ry);
                                    areaPath.startNewSubPath (px, bot);
                                    areaPath.lineTo (px, ry);
                                    needlePath.startNewSubPath (px, ny);
                                }
                                else
                                {
                                    rawPath.lineTo (px, ry);
                                    areaPath.lineTo (px, ry);
                                    needlePath.lineTo (px, ny);
                                }
                                lastX = px;
                                lastNeedleY = ny;
                            }
                            areaPath.lineTo (lastX, bot);
                            areaPath.lineTo (firstX, bot);
                            areaPath.closeSubPath();

                            if (eIdx > sIdx)
                            {
                                g.setGradientFill (fillGrad);
                                g.fillPath (areaPath);
                                g.setColour (sea);
                                g.strokePath (rawPath, juce::PathStrokeType (std::max (1.1f, 1.6f * s),
                                                                             juce::PathStrokeType::curved,
                                                                             juce::PathStrokeType::rounded));
                                g.setColour (rose);
                                g.strokePath (needlePath, juce::PathStrokeType (std::max (1.4f, 2.1f * s),
                                                                                juce::PathStrokeType::curved,
                                                                                juce::PathStrokeType::rounded));
                            }
                            else
                            {
                                const float ry = yFromGr (*presenter.historyRing[static_cast<size_t> (sIdx)].rawDb);
                                g.setColour (sea);
                                g.fillEllipse (lastX - 2.2f * s, ry - 2.2f * s, 4.4f * s, 4.4f * s);
                            }

                            if (eIdx == presenter.historyCount - 1)
                            {
                                const float dotR = std::max (2.2f, 3.6f * s);
                                g.setColour (rose);
                                g.fillEllipse (lastX - dotR, lastNeedleY - dotR, dotR * 2.0f, dotR * 2.0f);
                                g.setColour (plotBg);
                                g.drawEllipse (lastX - dotR, lastNeedleY - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.8f, 1.2f * s));
                            }
                        };

                        int segStart = -1;
                        for (int i = 0; i < presenter.historyCount; ++i)
                        {
                            const auto& e = presenter.historyRing[static_cast<size_t> (i)];
                            const bool inWindow = (nowT - e.timeSec) <= (kFetHistoryWindowSec + 0.08);
                            const bool valid = inWindow && e.rawDb.has_value();
                            if (valid)
                            {
                                if (segStart < 0)
                                    segStart = i;
                                else
                                {
                                    const double gap = e.timeSec - presenter.historyRing[static_cast<size_t> (i - 1)].timeSec;
                                    if (! setup::reducedMotionEnabled() && gap > 0.35)
                                    {
                                        flushSeg (segStart, i - 1);
                                        segStart = i;
                                    }
                                }
                            }
                            else if (segStart >= 0)
                            {
                                flushSeg (segStart, i - 1);
                                segStart = -1;
                            }
                        }
                        if (segStart >= 0)
                            flushSeg (segStart, presenter.historyCount - 1);
                    }
                }
                else
                {
                    // ---------------- CURVE VIEW (Static Detector Response -60..0 dBFS) ----------------
                    g.setFont (monoFont (axisFontSz));
                    for (int j = 0; j <= 6; ++j)
                    {
                        const float frac = static_cast<float> (j) / 6.0f;
                        const float x = X + frac * W;
                        const float y = bot - frac * H;
                        g.setColour (plotBg.interpolatedWith (colour::text, 0.12f));
                        g.drawLine (x, Y, x, bot, 0.9f);
                        g.drawLine (X, y, X + W, y, 0.9f);

                        if (! compact || (j % 2 == 0))
                        {
                            const int dbVal = -60 + j * 10;
                            const juce::String lbl = (dbVal == 0) ? "0" : juce::String (dbVal);
                            g.setColour (colour::textDim);
                            g.drawText (lbl, juce::Rectangle<float> (r.getX() + 2.0f * sx, y - 7.0f * sy, 28.0f * sx, 14.0f * sy),
                                        juce::Justification::centredRight, false);
                            g.drawText (lbl, juce::Rectangle<float> (x - 18.0f * sx, bot + 4.0f * sy, 36.0f * sx, 15.0f * sy),
                                        juce::Justification::centred, false);
                        }
                    }

                    // Dashed unity guide
                    {
                        const float dash[2] { std::max (2.5f, 4.0f * s), std::max (3.0f, 5.0f * s) };
                        juce::Path unity, stroked;
                        unity.startNewSubPath (X, bot);
                        unity.lineTo (X + W, Y);
                        juce::PathStrokeType (std::max (0.9f, 1.3f * s)).createDashedStroke (stroked, unity, dash, 2);
                        g.setColour (plotBg.interpolatedWith (colour::text, 0.47f));
                        g.fillPath (stroked);
                    }

                    const float ratio = presenter.paramValue (dsp::fet::ratioIndex);
                    const bool allOn = presenter.paramValue (dsp::fet::allIndex) >= 0.5f;
                    const bool compOn = presenter.isCompressOn();
                    const bool byp = presenter.bypassed;

                    juce::Path curve;
                    constexpr int kSteps = 180;
                    for (int i = 0; i <= kSteps; ++i)
                    {
                        const float db = -60.0f + static_cast<float> (i) / 3.0f;
                        const float gr = EffectEditor::fetDetectorLawDb (db, ratio, allOn, compOn, byp);
                        const float outDb = db + gr;
                        const float px = X + W * (static_cast<float> (i) / static_cast<float> (kSteps));
                        const float py = Y - outDb * (H / 60.0f);
                        if (i == 0)
                            curve.startNewSubPath (px, py);
                        else
                            curve.lineTo (px, py);
                    }

                    {
                        juce::Graphics::ScopedSaveState clipState (g);
                        g.reduceClipRegion (dataClip.expanded (2.0f, 3.0f).toNearestInt());
                        g.setColour (byp ? colour::textDim : rose);
                        g.strokePath (curve, juce::PathStrokeType (std::max (1.6f, 2.6f * s),
                                                                   juce::PathStrokeType::curved,
                                                                   juce::PathStrokeType::rounded));
                    }

                    if (! byp && compOn)
                    {
                        const float tx = X + W * (5.0f / 6.0f); // -10 dBFS
                        const float dash[2] { std::max (2.0f, 3.0f * s), std::max (2.5f, 4.0f * s) };
                        juce::Path vline, stroked;
                        vline.startNewSubPath (tx, Y);
                        vline.lineTo (tx, bot);
                        juce::PathStrokeType (std::max (0.85f, 1.1f * s)).createDashedStroke (stroked, vline, dash, 2);
                        g.setColour (sea);
                        g.fillPath (stroked);

                        const float thrOut = dsp::fet::thresholdDb + EffectEditor::fetDetectorLawDb (dsp::fet::thresholdDb, ratio, allOn, compOn, byp);
                        const float ty = Y - thrOut * (H / 60.0f);
                        const float dotR = std::max (2.6f, 4.1f * s);
                        g.setColour (sea);
                        g.fillEllipse (tx - dotR, ty - dotR, dotR * 2.0f, dotR * 2.0f);
                        g.setColour (plotBg);
                        g.drawEllipse (tx - dotR, ty - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.8f, 1.1f * s));
                    }

                    g.setColour (colour::textDim);
                    g.setFont (font (std::clamp ((compact ? 13.5f : 11.8f) * s, 8.0f, 18.0f), Weight::semibold));
                    g.drawText (compact ? ("After GR " + fetUtf8MidDot() + " dBFS") : "After GR  /  dBFS",
                                juce::Rectangle<float> (X + 12.0f * sx, Y + 4.0f * sy, 220.0f * sx, 16.0f * sy),
                                juce::Justification::centredLeft, true);
                    g.drawText (compact ? ("Key " + fetUtf8MidDot() + " dBFS") : "Key after Input & HPF  /  dBFS",
                                juce::Rectangle<float> (X + W - 260.0f * sx, bot - 20.0f * sy, 249.0f * sx, 16.0f * sy),
                                juce::Justification::centredRight, true);
                }
            }

            FetPresenter& presenter;
        };

        struct AnalogGrMeter final : public juce::Component
        {
            explicit AnalogGrMeter (FetPresenter& p) : presenter (p)
            {
                setInterceptsMouseClicks (false, false);
            }

            void invalidateFaceCache() noexcept
            {
                cachedFace = {};
            }

            void ensureFaceCache (int w, int h, bool compact, const juce::String& statusStamp) const
            {
                const juce::String key = currentLook().id + "|" + juce::String (w) + "x" + juce::String (h)
                                       + "|" + (compact ? "C" : "F") + "|" + statusStamp;
                if (cachedFace.isValid() && cachedFaceKey == key)
                    return;

                cachedFaceKey = key;
                cachedFace = juce::Image (juce::Image::ARGB, std::max (1, w), std::max (1, h), true);
                juce::Graphics g (cachedFace);

                const float sx = static_cast<float> (w) / 280.0f;
                const float sy = static_cast<float> (h) / 169.0f;
                const float s = std::min (sx, sy);

                const auto& lk = currentLook();
                const bool hc = (lk.id == "high-contrast");
                const juce::Colour shade = colour::canvas.darker (lk.dark ? 0.55f : 0.16f);

                // Outer bezel frame (280 x 169, rx=9)
                const auto outer = juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (w), static_cast<float> (h));
                g.setColour (shade);
                g.fillRoundedRectangle (outer, std::clamp (9.0f * s, 4.0f, 14.0f));
                g.setColour (fetStroke());
                g.drawRoundedRectangle (outer.reduced (0.5f), std::clamp (9.0f * s, 4.0f, 14.0f), 1.0f);

                // Inner permanent dial face (logical 5, 5, 270, 159, rx=5)
                const auto face = juce::Rectangle<float> (5.0f * sx, 5.0f * sy, 270.0f * sx, 159.0f * sy);
                const float faceRad = std::clamp (5.0f * s, 2.5f, 9.0f);

                const juce::Colour darkInk = hc ? colour::text
                    : colour::pianoBlack.interpolatedWith (colour::warning.darker (0.85f), 0.30f);
                const juce::Colour hotInk = hc ? colour::danger
                    : colour::danger.darker (0.28f);

                if (hc)
                {
                    g.setColour (colour::canvas);
                    g.fillRoundedRectangle (face, faceRad);
                }
                else
                {
                    const juce::Colour paperInner = colour::pianoWhite.brighter (0.90f)
                        .interpolatedWith (colour::warning.brighter (0.88f), 0.24f);
                    const juce::Colour paperMid = colour::pianoWhite.brighter (0.72f)
                        .interpolatedWith (colour::warning.brighter (0.62f), 0.36f);
                    const juce::Colour paperOuter = colour::warning.interpolatedWith (colour::pianoWhite, 0.42f)
                        .brighter (0.14f);
                    juce::ColourGradient paperGrad (paperInner,
                                                    face.getX() + face.getWidth() * 0.48f,
                                                    face.getY() + face.getHeight() * 0.28f,
                                                    paperOuter,
                                                    face.getX() + face.getWidth() * 1.15f,
                                                    face.getY() + face.getHeight() * 1.05f,
                                                    true);
                    paperGrad.addColour (0.50, paperMid);
                    g.setGradientFill (paperGrad);
                    g.fillRoundedRectangle (face, faceRad);
                }

                // Scale geometry relative to outer bezel origin (656, 125):
                // Pivot (796, 277) -> local (140, 152), radius 116
                const float cx = 140.0f * sx;
                const float cy = 152.0f * sy;
                const float arcR = 116.0f * s;
                const float innerR = 110.0f * s;

                {
                    juce::Graphics::ScopedSaveState clipState (g);
                    g.reduceClipRegion (face.toNearestInt());

                    const float a20 = EffectEditor::fetNeedleAngleRadians (-20.0f);
                    const float a15 = EffectEditor::fetNeedleAngleRadians (-15.0f);
                    const float a0  = EffectEditor::fetNeedleAngleRadians (0.0f);

                    {
                        juce::Path redArc;
                        redArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, a20, a15, true);
                        g.setColour (hotInk);
                        g.strokePath (redArc, juce::PathStrokeType (std::max (1.6f, 3.5f * s),
                                                                    juce::PathStrokeType::curved,
                                                                    juce::PathStrokeType::rounded));
                    }
                    {
                        juce::Path mainArc;
                        mainArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, a15, a0, true);
                        g.setColour (darkInk);
                        g.strokePath (mainArc, juce::PathStrokeType (std::max (1.0f, 2.0f * s),
                                                                     juce::PathStrokeType::curved,
                                                                     juce::PathStrokeType::rounded));
                    }
                    {
                        juce::Path subArc;
                        subArc.addCentredArc (cx, cy, innerR, innerR, 0.0f, a20, a0, true);
                        g.setColour (darkInk);
                        g.strokePath (subArc, juce::PathStrokeType (std::max (0.5f, 0.72f * s)));
                    }

                    const juce::Point<float> pivot (cx, cy);
                    g.setFont (font (std::clamp ((compact ? 15.2f : 12.1f) * s, 8.0f, 20.0f), Weight::semibold));
                    for (int j = -20; j <= 0; ++j)
                    {
                        const bool major = compact
                            ? (j == -20 || j == -15 || j == -10 || j == -5 || j == 0)
                            : (j == -20 || j == -15 || j == -10 || j == -7 || j == -5 || j == -2 || j == 0);
                        if (compact && ! major)
                            continue;
                        const float ang = EffectEditor::fetNeedleAngleRadians (static_cast<float> (j));
                        const auto col = (j < -15) ? hotInk : darkInk;
                        const float r0 = (major ? 105.0f : 110.0f) * s;
                        const float r1 = 118.0f * s;
                        g.setColour (col);
                        g.drawLine ({ pivot.getPointOnCircumference (r0, ang),
                                      pivot.getPointOnCircumference (r1, ang) },
                                    std::max (0.75f, (major ? 1.7f : 1.1f) * s));
                        if (major)
                        {
                            const auto lp = pivot.getPointOnCircumference (132.0f * s, ang);
                            const float bw = 34.0f * s;
                            const float bh = 16.0f * s;
                            g.drawText (juce::String (j),
                                        juce::Rectangle<float> (lp.x - bw * 0.5f, lp.y - bh * 0.5f, bw, bh),
                                        juce::Justification::centred, false);
                        }
                    }

                    g.setColour (darkInk);
                    g.setFont (font (std::clamp ((compact ? 21.0f : 19.0f) * s, 10.5f, 32.0f), Weight::semibold));
                    g.drawText ("GR", juce::Rectangle<float> (cx - 40.0f * s, 72.0f * sy, 80.0f * s, 22.0f * sy),
                                juce::Justification::centred, false);

                    g.setFont (font (std::clamp ((compact ? 14.5f : 12.0f) * s, 8.0f, 20.0f), Weight::medium));
                    g.drawText ("dB", juce::Rectangle<float> (cx - 30.0f * s, 95.0f * sy, 60.0f * s, 16.0f * sy),
                                juce::Justification::centred, false);

                    g.setFont (font (std::clamp ((compact ? 13.5f : 11.7f) * s, 7.5f, 18.0f), Weight::semibold));
                    g.drawText (statusStamp,
                                juce::Rectangle<float> (16.0f * sx, 141.0f * sy, 100.0f * sx, 16.0f * sy),
                                juce::Justification::centredLeft, false);
                }
            }

            void paint (juce::Graphics& g) override
            {
                const int w = getWidth(), h = getHeight();
                if (w <= 2 || h <= 2)
                    return;

                const float sx = static_cast<float> (w) / 280.0f;
                const float sy = static_cast<float> (h) / 169.0f;
                const float s = std::min (sx, sy);
                const bool compact = presenter.owner.currentScale() < 0.70f;
                const juce::String stamp = presenter.meterStatusStamp();

                ensureFaceCache (w, h, compact, stamp);
                g.drawImageAt (cachedFace, 0, 0);

                // Moving needle + pivot housing clipped cleanly to inner face
                const auto face = juce::Rectangle<float> (5.0f * sx, 5.0f * sy, 270.0f * sx, 159.0f * sy);
                const float cx = 140.0f * sx;
                const float cy = 152.0f * sy;
                const float needleLen = 121.0f * s;

                const auto& lk = currentLook();
                const bool hc = (lk.id == "high-contrast");
                const juce::Colour darkInk = hc ? colour::text
                    : colour::pianoBlack.interpolatedWith (colour::warning.darker (0.85f), 0.30f);

                const float needleDb = (presenter.bypassed || ! presenter.isCompressOn() || ! presenter.hasTelemetry())
                    ? 0.0f
                    : presenter.currentNeedleDb();
                const float ang = EffectEditor::fetNeedleAngleRadians (needleDb);

                juce::Graphics::ScopedSaveState clipState (g);
                g.reduceClipRegion (face.toNearestInt());

                const juce::Point<float> pivot (cx, cy);
                const auto tip = pivot.getPointOnCircumference (needleLen, ang);

                if (! hc)
                {
                    const auto shOff = juce::Point<float> (1.6f * s, 0.5f * s);
                    g.setColour (colour::pianoBlack.withAlpha (0.18f));
                    g.drawLine ({ pivot + shOff, tip + shOff }, std::max (1.4f, 2.7f * s));
                }
                g.setColour (darkInk);
                g.drawLine ({ pivot, tip }, std::max (1.1f, 1.9f * s));

                // Pivot housing dome (logical 771..821, 266..288 -> local 115..165, 141..163)
                juce::Path dome;
                dome.startNewSubPath (115.0f * sx, 163.0f * sy);
                dome.quadraticTo (117.0f * sx, 141.0f * sy, 133.0f * sx, 141.0f * sy);
                dome.lineTo (147.0f * sx, 141.0f * sy);
                dome.quadraticTo (163.0f * sx, 141.0f * sy, 165.0f * sx, 163.0f * sy);
                dome.closeSubPath();
                g.setColour (darkInk);
                g.fillPath (dome);

                const float rOuter = 6.2f * s;
                const juce::Colour screwBg = hc ? colour::canvas : colour::control.interpolatedWith (colour::text, 0.35f);
                g.setColour (screwBg);
                g.fillEllipse (cx - rOuter, cy - rOuter, rOuter * 2.0f, rOuter * 2.0f);
                g.setColour (darkInk);
                g.drawEllipse (cx - rOuter, cy - rOuter, rOuter * 2.0f, rOuter * 2.0f, std::max (0.8f, 1.2f * s));

                const float rInner = 2.9f * s;
                g.setColour (darkInk);
                g.fillEllipse (cx - rInner, cy - rInner, rInner * 2.0f, rInner * 2.0f);
            }

            FetPresenter& presenter;
            mutable juce::Image cachedFace;
            mutable juce::String cachedFaceKey;
        };

        explicit FetPresenter (EffectEditor& o) : owner (o), knobLnf (*this)
        {
            const float startRad = juce::degreesToRadians (221.0f);
            const float endRad   = juce::degreesToRadians (499.0f);

            for (int i = 0; i < owner.cells.size(); ++i)
            {
                auto* c = owner.cells[i];
                c->fetHostMode = true;
                if (! c->spec.toggle && dsp::choiceCount (c->spec) == 0)
                {
                    c->knob.setRotaryParameters (startRad, endRad, true);
                    c->knob.getProperties().set ("fetParamIndex", c->index);
                    c->knob.setLookAndFeel (&knobLnf);
                    c->knob.setWantsKeyboardFocus (true);
                    if (c->index == dsp::fet::attackIndex || c->index == dsp::fet::releaseIndex)
                        c->knob.setTooltip (juce::String (c->spec.name) + " (1 to 7, 7 is fastest; Shift for precision; double-click resets)");
                    else
                        c->knob.setTooltip (juce::String (c->spec.name) + " (Shift for precision; double-click resets)");
                }
                else
                {
                    c->toggle.setVisible (false);
                }
            }

            viewTabs = std::make_unique<ViewTabs> (*this);
            owner.addAndMakeVisible (*viewTabs);

            graphPlot = std::make_unique<GraphPlot> (*this);
            owner.addAndMakeVisible (*graphPlot);

            analogMeter = std::make_unique<AnalogGrMeter> (*this);
            owner.addAndMakeVisible (*analogMeter);

            for (size_t k = 0; k < kFetDialOrder.size(); ++k)
            {
                const int pIdx = kFetDialOrder[k];
                readouts[k] = std::make_unique<ValueReadout> (*this, pIdx);
                owner.addAndMakeVisible (*readouts[k]);
            }

            compressSwitch = std::make_unique<SwitchRow> (*this, dsp::fet::compressIndex, "Compress",
                                                          "Enable FET gain reduction (Off keeps wet amp colour stage)");
            allSwitch = std::make_unique<SwitchRow> (*this, dsp::fet::allIndex, "All buttons",
                                                     "All buttons mode: 20:1 hard knee, 1.25x reduction and 1.5x colour (preserves stored Ratio)");
            owner.addAndMakeVisible (*compressSwitch);
            owner.addAndMakeVisible (*allSwitch);

            // Logical left-to-right keyboard tab order: Tabs -> 8 dials & readouts -> Compress -> All buttons
            viewTabs->setExplicitFocusOrder (10);
            int order = 20;
            for (size_t k = 0; k < kFetDialOrder.size(); ++k)
            {
                const int pIdx = kFetDialOrder[k];
                if (pIdx < owner.cells.size())
                    owner.cells[pIdx]->knob.setExplicitFocusOrder (order++);
                readouts[k]->setExplicitFocusOrder (order++);
            }
            compressSwitch->setExplicitFocusOrder (order++);
            allSwitch->setExplicitFocusOrder (order++);
        }

        ~FetPresenter()
        {
            for (auto* c : owner.cells)
                c->knob.setLookAndFeel (nullptr);
        }

        [[nodiscard]] float paramValue (int paramIdx) const noexcept
        {
            if (paramIdx >= 0 && paramIdx < owner.cells.size())
            {
                const auto* c = owner.cells[paramIdx];
                if (c->spec.toggle)
                    return owner.readParam (c->spec.id, c->spec.defaultValue);
                return static_cast<float> (c->knob.getValue());
            }
            const auto& specs = dsp::paramSpecs (dsp::EffectType::fetCompressor);
            if (paramIdx >= 0 && paramIdx < static_cast<int> (specs.size()))
                return owner.readParam (specs[static_cast<size_t> (paramIdx)].id,
                                        specs[static_cast<size_t> (paramIdx)].defaultValue);
            return 0.0f;
        }

        [[nodiscard]] bool isCompressOn() const noexcept { return paramValue (dsp::fet::compressIndex) >= 0.5f; }
        [[nodiscard]] bool isAllOn() const noexcept      { return paramValue (dsp::fet::allIndex) >= 0.5f; }

        [[nodiscard]] bool isParamVisuallyActive (int paramIdx) const noexcept
        {
            if (bypassed)
                return false;
            const bool comp = isCompressOn();
            if (paramIdx == dsp::fet::attackIndex || paramIdx == dsp::fet::releaseIndex || paramIdx == dsp::fet::keyCutIndex)
                return comp;
            if (paramIdx == dsp::fet::ratioIndex)
                return comp && ! isAllOn();
            return true;
        }

        [[nodiscard]] juce::Colour semanticColourForParam (int paramIdx) const noexcept
        {
            if (paramIdx == dsp::fet::keyCutIndex)
                return fetTealColour();
            if (paramIdx == dsp::fet::colourIndex)
                return colour::warning;
            return colour::accent;
        }

        [[nodiscard]] juce::String meterStatusStamp() const
        {
            if (bypassed)
                return "BYPASS";
            if (! isCompressOn())
                return "AMP ONLY";
            if (paramValue (dsp::fet::mixIndex) <= 0.0001f)
                return "DRY";
            return "VU";
        }

        [[nodiscard]] juce::String modeLabel() const
        {
            if (bypassed)
                return "Bypassed";
            if (! isCompressOn())
                return "Amp only";
            if (isAllOn())
                return "All buttons";
            return EffectEditor::formatFetParamValue (dsp::fet::ratioIndex, paramValue (dsp::fet::ratioIndex));
        }

        [[nodiscard]] juce::String captionForParam (int paramIdx) const
        {
            switch (paramIdx)
            {
                case dsp::fet::inputIndex:   return "Drive";
                case dsp::fet::outputIndex:  return "Wet trim";
                case dsp::fet::attackIndex:  return EffectEditor::formatFetTimingCaption (paramIdx, paramValue (paramIdx));
                case dsp::fet::releaseIndex: return EffectEditor::formatFetTimingCaption (paramIdx, paramValue (paramIdx));
                case dsp::fet::ratioIndex:   return isAllOn() ? ("All " + fetUtf8MidDot() + " 20:1") : "Variable";
                case dsp::fet::keyCutIndex:  return paramValue (paramIdx) <= 20.5f ? "HPF off" : "Key HPF";
                case dsp::fet::colourIndex:  return isAllOn() ? (fetUtf8Times() + "1.5") : "Amp";
                case dsp::fet::mixIndex:     return paramValue (paramIdx) <= 0.0001f ? "Dry" : "Dry / wet";
                default:                     return {};
            }
        }

        [[nodiscard]] float currentNeedleDb() const noexcept
        {
            if (previewActive && previewNeedleDb.has_value())
                return *previewNeedleDb;
            return dampedNeedleDb;
        }

        [[nodiscard]] bool hasTelemetry() const noexcept
        {
            if (previewActive)
                return previewHasTelemetry;
            return liveHasTelemetry;
        }

        [[nodiscard]] double latestHistoryTimeSec() const noexcept
        {
            return historyCount > 0 ? historyRing[static_cast<size_t> (historyCount - 1)].timeSec : 0.0;
        }

        void setViewMode (int next)
        {
            const int clamped = std::clamp (next, 0, 1);
            if (viewMode == clamped)
                return;
            viewMode = clamped;
            if (viewTabs != nullptr)
                viewTabs->repaint();
            if (graphPlot != nullptr)
                graphPlot->repaint();
            owner.repaint (graphCardBounds());
        }

        void refreshFromModel()
        {
            const auto* e = owner.studio.project().findEffect (owner.effectId);
            const bool nextBypassed = (e != nullptr && e->bypassed);
            const bool nextComp = isCompressOn();
            if ((nextBypassed && ! bypassed) || (! nextComp && lastCompressOn))
                clearHistoryAndNeedle();
            bypassed = nextBypassed;
            lastCompressOn = nextComp;

            for (size_t k = 0; k < kFetDialOrder.size(); ++k)
            {
                const int pIdx = kFetDialOrder[k];
                if (readouts[k] != nullptr)
                    readouts[k]->setText (EffectEditor::formatFetParamValue (pIdx, paramValue (pIdx)));
                if (pIdx < owner.cells.size())
                    owner.cells[pIdx]->knob.repaint();
            }
            if (compressSwitch != nullptr) compressSwitch->repaint();
            if (allSwitch != nullptr)      allSwitch->repaint();
            if (graphPlot != nullptr)      graphPlot->repaint();
            if (analogMeter != nullptr)    analogMeter->repaint();
        }

        void syncReadoutForParam (int paramIdx)
        {
            for (size_t k = 0; k < kFetDialOrder.size(); ++k)
            {
                if (kFetDialOrder[k] == paramIdx && readouts[k] != nullptr)
                {
                    readouts[k]->setText (EffectEditor::formatFetParamValue (paramIdx, paramValue (paramIdx)));
                    break;
                }
            }
            if (paramIdx == dsp::fet::compressIndex || paramIdx == dsp::fet::allIndex)
            {
                if (compressSwitch != nullptr) compressSwitch->repaint();
                if (allSwitch != nullptr)      allSwitch->repaint();
                for (int pIdx : kFetDialOrder)
                    if (pIdx < owner.cells.size())
                        owner.cells[pIdx]->knob.repaint();
            }
            if (viewMode == 1 && graphPlot != nullptr)
                graphPlot->repaint();
            owner.repaint (lowerDeckBounds());
            owner.repaint (graphHeaderBounds());
        }

        void lookAndFeelChanged()
        {
            for (auto* c : owner.cells)
                if (! c->spec.toggle && dsp::choiceCount (c->spec) == 0)
                    c->knob.setLookAndFeel (&knobLnf);
            if (analogMeter != nullptr)
            {
                analogMeter->invalidateFaceCache();
                analogMeter->repaint();
            }
            if (viewTabs != nullptr)       viewTabs->repaint();
            if (graphPlot != nullptr)      graphPlot->repaint();
            if (compressSwitch != nullptr) compressSwitch->repaint();
            if (allSwitch != nullptr)      allSwitch->repaint();
            for (auto& ro : readouts)
                if (ro != nullptr) ro->repaint();
        }

        bool commitValueText (int paramIdx, const juce::String& rawText)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::fetCompressor);
            if (paramIdx < 0 || paramIdx >= static_cast<int> (specs.size()))
                return false;
            double parsed = 0.0;
            if (! parseFetNumeric (rawText, paramIdx, parsed))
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

        void setToggleParam (int paramIdx, bool on)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::fetCompressor);
            if (paramIdx < 0 || paramIdx >= static_cast<int> (specs.size()))
                return;
            const auto& sp = specs[static_cast<size_t> (paramIdx)];
            const float val = on ? 1.0f : 0.0f;
            const int ch = owner.channel();
            owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, true);
            if (auto* e = owner.effect())
                e->params[sp.id] = val;
            owner.studio.changed();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, false);
        }

        void stepParamByKey (int paramIdx, int dir, bool fine)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::fetCompressor);
            if (paramIdx < 0 || paramIdx >= static_cast<int> (specs.size()))
                return;
            const auto& sp = specs[static_cast<size_t> (paramIdx)];
            float delta = 0.1f;
            if (paramIdx == dsp::fet::inputIndex || paramIdx == dsp::fet::outputIndex)
                delta = fine ? 0.05f : 0.5f;
            else if (paramIdx == dsp::fet::attackIndex || paramIdx == dsp::fet::releaseIndex || paramIdx == dsp::fet::ratioIndex)
                delta = fine ? 0.01f : 0.1f;
            else if (paramIdx == dsp::fet::keyCutIndex)
                delta = fine ? 1.0f : 5.0f;
            else if (paramIdx == dsp::fet::colourIndex || paramIdx == dsp::fet::mixIndex)
                delta = fine ? 0.001f : 0.01f;

            const float next = std::clamp (paramValue (paramIdx) + static_cast<float> (dir) * delta, sp.min, sp.max);
            const int ch = owner.channel();
            owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, true);
            if (auto* e = owner.effect())
                e->params[sp.id] = next;
            owner.studio.changed();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, false);
        }

        void recomputeHistorySpan() noexcept
        {
            float maxDepth = std::abs (std::min (0.0f, currentNeedleDb()));
            const double nowT = latestHistoryTimeSec();
            for (int i = 0; i < historyCount; ++i)
            {
                const auto& e = historyRing[static_cast<size_t> (i)];
                if ((nowT - e.timeSec) > (kFetHistoryWindowSec + 0.08))
                    continue;
                if (e.rawDb.has_value())
                    maxDepth = std::max (maxDepth, -std::min (0.0f, *e.rawDb));
                if (e.needleDb.has_value())
                    maxDepth = std::max (maxDepth, -std::min (0.0f, *e.needleDb));
            }
            historySpanDb = fetChooseHistorySpan (maxDepth, historySpanDb);
        }

        void pushHistorySample (std::optional<float> rawGrDb, std::optional<double> timestampSec)
        {
            const double ts = timestampSec.value_or (juce::Time::getMillisecondCounterHiRes() * 0.001);
            std::optional<float> cleanRaw;
            std::optional<float> cleanNeedle;
            if (rawGrDb.has_value() && std::isfinite (*rawGrDb))
            {
                const float g = std::min (0.0f, *rawGrDb);
                if (setup::reducedMotionEnabled() || ! liveHasTelemetry)
                    dampedNeedleDb = g;
                else
                    dampedNeedleDb = (g < dampedNeedleDb) ? g : (dampedNeedleDb + (g - dampedNeedleDb) * 0.2f);
                liveHasTelemetry = true;
                cleanRaw = g;
                cleanNeedle = dampedNeedleDb;
            }
            else
            {
                liveHasTelemetry = false;
                dampedNeedleDb = 0.0f;
            }

            if (historyCount < kFetHistoryCap)
            {
                historyRing[static_cast<size_t> (historyCount++)] = { ts, cleanRaw, cleanNeedle };
            }
            else
            {
                for (int i = 0; i < kFetHistoryCap - 1; ++i)
                    historyRing[static_cast<size_t> (i)] = historyRing[static_cast<size_t> (i + 1)];
                historyRing[kFetHistoryCap - 1] = { ts, cleanRaw, cleanNeedle };
            }

            // Prune entries strictly older than 4s window so valid count stays bounded to observed 4s
            int drop = 0;
            while (drop < historyCount && (ts - historyRing[static_cast<size_t> (drop)].timeSec) > (kFetHistoryWindowSec + 0.05))
                ++drop;
            if (drop > 0)
            {
                for (int i = drop; i < historyCount; ++i)
                    historyRing[static_cast<size_t> (i - drop)] = historyRing[static_cast<size_t> (i)];
                historyCount -= drop;
            }

            recomputeHistorySpan();
            if (viewMode == 0 && graphPlot != nullptr)
                graphPlot->repaint();
            if (analogMeter != nullptr)
                analogMeter->repaint();
            owner.repaint (meterReadingBounds());
        }

        void clearHistoryAndNeedle()
        {
            historyCount = 0;
            dampedNeedleDb = 0.0f;
            historySpanDb = 6.0f;
            if (viewMode == 0 && graphPlot != nullptr)
                graphPlot->repaint();
            if (analogMeter != nullptr)
                analogMeter->repaint();
            owner.repaint (meterReadingBounds());
        }

        [[nodiscard]] int historyValidCount() const noexcept
        {
            int count = 0;
            for (int i = 0; i < historyCount; ++i)
                if (historyRing[static_cast<size_t> (i)].rawDb.has_value())
                    ++count;
            return count;
        }

        void setPreviewState (std::optional<float> needleDb,
                              const std::vector<std::pair<float, float>>& rawAndNeedleTrace,
                              bool hasTel)
        {
            previewActive = true;
            previewHasTelemetry = hasTel;
            previewNeedleDb = needleDb;
            historyCount = 0;
            historySpanDb = 6.0f;
            if (hasTel && ! rawAndNeedleTrace.empty())
            {
                const int n = static_cast<int> (rawAndNeedleTrace.size());
                const int copyCount = std::min (n, kFetHistoryCap);
                const int start = n - copyCount;
                for (int i = 0; i < copyCount; ++i)
                {
                    const double t = static_cast<double> (i) * (kFetHistoryWindowSec / static_cast<double> (std::max (1, copyCount - 1)));
                    const auto [rDb, nDb] = rawAndNeedleTrace[static_cast<size_t> (start + i)];
                    historyRing[static_cast<size_t> (i)] = { t, std::min (0.0f, rDb), std::min (0.0f, nDb) };
                }
                historyCount = copyCount;
            }
            if (hasTel && needleDb.has_value() && std::isfinite (*needleDb))
                dampedNeedleDb = std::min (0.0f, *needleDb);
            else
                dampedNeedleDb = 0.0f;
            recomputeHistorySpan();
            if (graphPlot != nullptr)
                graphPlot->repaint();
            if (analogMeter != nullptr)
                analogMeter->repaint();
            owner.repaint (meterReadingBounds());
        }

        void clearPreviewState()
        {
            previewActive = false;
            previewHasTelemetry = true;
            previewNeedleDb = std::nullopt;
            clearHistoryAndNeedle();
        }

        void onTimerTick (const dsp::Effect* fx, bool isBypassed)
        {
            bypassed = isBypassed;
            const bool compOn = isCompressOn();

            if (fx != lastObservedFxPtr)
            {
                lastObservedFxPtr = fx;
                if (! previewActive)
                {
                    clearHistoryAndNeedle();
                    liveHasTelemetry = false;
                }
            }

            if (previewActive)
                return;

            if (isBypassed || ! compOn)
            {
                liveHasTelemetry = (fx != nullptr);
                if (historyCount > 0 || std::abs (dampedNeedleDb) > 1.0e-4f)
                    clearHistoryAndNeedle();
                return;
            }

            const bool reduced = setup::reducedMotionEnabled();
            if (reduced)
            {
                if (++reducedTickDivider < 8)
                    return;
                reducedTickDivider = 0;
            }
            else
            {
                reducedTickDivider = 0;
            }

            if (fx == nullptr)
            {
                const bool wasValid = liveHasTelemetry || historyCount > 0;
                liveHasTelemetry = false;
                dampedNeedleDb = 0.0f;
                if (wasValid)
                {
                    clearHistoryAndNeedle();
                    owner.repaint (meterReadingBounds());
                }
                return;
            }

            const float now = fx->gainReductionDb();
            if (! std::isfinite (now))
            {
                liveHasTelemetry = false;
                clearHistoryAndNeedle();
                return;
            }

            pushHistorySample (now, std::nullopt);
        }

        [[nodiscard]] juce::Rectangle<int> graphCardBounds() const noexcept
        {
            return computeFrame (owner.getLocalBounds()).ri (12.0f, 79.0f, 620.0f, 225.0f);
        }

        [[nodiscard]] juce::Rectangle<int> graphHeaderBounds() const noexcept
        {
            return computeFrame (owner.getLocalBounds()).ri (210.0f, 84.0f, 416.0f, 38.0f);
        }

        [[nodiscard]] juce::Rectangle<int> meterReadingBounds() const noexcept
        {
            return computeFrame (owner.getLocalBounds()).ri (820.0f, 84.0f, 122.0f, 36.0f);
        }

        [[nodiscard]] juce::Rectangle<int> lowerDeckBounds() const noexcept
        {
            return computeFrame (owner.getLocalBounds()).ri (12.0f, 314.0f, 936.0f, 143.0f);
        }

        void layout (juce::Rectangle<int> bounds, float /*scale*/)
        {
            const auto f = computeFrame (bounds);

            viewTabs->setBounds (f.ri (24.0f, 89.0f, 181.0f, 30.0f));
            graphPlot->setBounds (f.ri (24.0f, 126.0f, 596.0f, 168.0f));
            analogMeter->setBounds (f.ri (656.0f, 125.0f, 280.0f, 169.0f));

            const float dialBoxSz = 72.0f * std::min (f.sx, f.bodyScaleY);
            const int dInt = std::max (28, juce::roundToInt (dialBoxSz));
            for (size_t k = 0; k < kFetDialOrder.size(); ++k)
            {
                const int pIdx = kFetDialOrder[k];
                const float cx = kFetDialCenterX[k];
                if (pIdx < owner.cells.size())
                {
                    owner.cells[pIdx]->setBounds (juce::Rectangle<int> (dInt, dInt)
                                                      .withCentre ({ juce::roundToInt (f.mapX (cx)),
                                                                     juce::roundToInt (f.mapY (377.0f)) }));
                }
                readouts[k]->setBounds (f.ri (cx - 43.0f, 415.0f, 86.0f, 20.0f));
            }

            // Keep hidden toggle Cells out of hit-test area
            for (int toggleIdx : { dsp::fet::allIndex, dsp::fet::compressIndex })
                if (toggleIdx < owner.cells.size())
                    owner.cells[toggleIdx]->setBounds (0, 0, 0, 0);

            compressSwitch->setBounds (f.ri (843.0f, 344.0f, 94.0f, 31.0f));
            allSwitch->setBounds      (f.ri (843.0f, 409.0f, 94.0f, 31.0f));
        }

        void paint (juce::Graphics& g, juce::Rectangle<int> bounds, float /*scale*/) const
        {
            const auto f = computeFrame (bounds);
            const float s = std::min (f.sx, f.bodyScaleY);
            const bool compact = f.compact;
            const auto hair = fetHairline();

            auto drawPanelCard = [&] (juce::Rectangle<float> r, float radLogical)
            {
                const float rad = std::clamp (radLogical * s, 5.0f, 18.0f);
                g.setColour (colour::raised);
                g.fillRoundedRectangle (r, rad);
                g.setColour (hair);
                g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.0f);
            };

            // Upper cards: Graph (12, 79, 620, 225) and Meter (644, 79, 304, 225)
            drawPanelCard (f.rf (12.0f, 79.0f, 620.0f, 225.0f), 11.0f);
            drawPanelCard (f.rf (644.0f, 79.0f, 304.0f, 225.0f), 11.0f);

            // Graph header legend / subtitle + right-aligned mode text
            const auto sea = fetTealColour();
            const auto rose = colour::accent;
            const float hdrY = f.mapY (89.0f);
            const float hdrH = f.mapH (30.0f);
            const float midY = hdrY + hdrH * 0.5f;

            if (viewMode == 0)
            {
                const float lFontSz = std::clamp ((compact ? 14.5f : 12.3f) * s, 8.0f, 19.0f);
                g.setFont (font (lFontSz, Weight::medium));

                g.setColour (sea);
                g.drawLine (f.mapX (223.0f), midY, f.mapX (239.0f), midY, std::max (2.0f, 3.5f * s));
                g.setColour (colour::text);
                g.drawText (compact ? "GR" : "Sampled GR",
                            juce::Rectangle<float> (f.mapX (246.0f), hdrY, f.mapW (86.0f), hdrH),
                            juce::Justification::centredLeft, true);

                g.setColour (rose);
                g.drawLine (f.mapX (336.0f), midY, f.mapX (352.0f), midY, std::max (1.6f, 2.6f * s));
                g.setColour (colour::text);
                g.drawText ("Needle",
                            juce::Rectangle<float> (f.mapX (359.0f), hdrY, f.mapW (80.0f), hdrH),
                            juce::Justification::centredLeft, true);
            }
            else
            {
                const float subSz = std::clamp ((compact ? 14.5f : 12.4f) * s, 8.0f, 19.0f);
                g.setColour (colour::textDim);
                g.setFont (font (subSz, Weight::semibold));
                const juce::String sub = compact
                    ? "Key response"
                    : ("Key response   /   " + fetUtf8Minus() + "10 dBFS threshold");
                g.drawText (sub, juce::Rectangle<float> (f.mapX (223.0f), hdrY, f.mapW (300.0f), hdrH),
                            juce::Justification::centredLeft, true);
            }

            g.setColour (fetReadableColour (rose));
            g.setFont (font (std::clamp ((compact ? 14.8f : 13.0f) * s, 8.5f, 20.0f), Weight::semibold));
            g.drawText (modeLabel(),
                        juce::Rectangle<float> (f.mapX (490.0f), hdrY, f.mapW (124.0f), hdrH),
                        juce::Justification::centredRight, true);

            // Meter header: gauge icon + "Gain reduction" + digital readout
            tabler::draw (g, tabler::Icon::gauge, f.rf (659.0f, 95.0f, 18.0f, 18.0f), colour::accent, 1.8f);
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((compact ? 15.6f : 14.0f) * s, 8.5f, 21.0f), Weight::semibold));
            g.drawText ("Gain reduction", f.rf (684.0f, 91.0f, 142.0f, 26.0f), juce::Justification::centredLeft, true);

            const juce::String grTxt = EffectEditor::formatFetGainReduction (currentNeedleDb(), bypassed, isCompressOn(), hasTelemetry());
            g.setColour (fetReadableColour (rose));
            g.setFont (monoFont (std::clamp ((compact ? 16.5f : 15.8f) * s, 9.0f, 24.0f)));
            g.drawText (grTxt, f.rf (820.0f, 91.0f, 112.0f, 26.0f), juce::Justification::centredRight, false);

            // Lower control deck: 5 grouped cards at y=314, h=143
            drawPanelCard (f.rf ( 12.0f, 314.0f, 201.0f, 143.0f), 10.0f);
            drawPanelCard (f.rf (221.0f, 314.0f, 286.0f, 143.0f), 10.0f);
            drawPanelCard (f.rf (515.0f, 314.0f, 100.0f, 143.0f), 10.0f);
            drawPanelCard (f.rf (623.0f, 314.0f, 201.0f, 143.0f), 10.0f);
            drawPanelCard (f.rf (832.0f, 314.0f, 116.0f, 143.0f), 10.0f);

            // Dial labels (y=335) and secondary captions (y=450)
            const auto& specs = dsp::paramSpecs (dsp::EffectType::fetCompressor);
            const float lblSz = std::clamp ((compact ? 15.0f : 13.4f) * s, 8.5f, 20.0f);
            const float capSz = std::clamp ((compact ? 12.6f : 11.2f) * s, 7.5f, 17.0f);
            for (size_t k = 0; k < kFetDialOrder.size(); ++k)
            {
                const int pIdx = kFetDialOrder[k];
                const float cx = kFetDialCenterX[k];
                const bool active = isParamVisuallyActive (pIdx);

                g.setColour (active ? colour::text : colour::text.interpolatedWith (colour::textDim, 0.54f));
                g.setFont (font (lblSz, Weight::semibold));
                g.drawFittedText (specs[static_cast<size_t> (pIdx)].name,
                                  f.ri (cx - 46.0f, 322.0f, 92.0f, 20.0f),
                                  juce::Justification::centred, 1, 0.78f);

                g.setColour (colour::textDim);
                g.setFont (font (capSz, Weight::medium));
                g.drawFittedText (captionForParam (pIdx),
                                  f.ri (cx - 46.0f, 439.0f, 92.0f, 16.0f),
                                  juce::Justification::centred, 1, 0.78f);
            }

            // Right card switch labels and horizontal divider at y=385
            const float swLblSz = std::clamp ((compact ? 14.5f : 12.8f) * s, 8.0f, 19.0f);
            g.setColour (colour::text);
            g.setFont (font (swLblSz, Weight::semibold));
            g.drawFittedText ("Compress",    f.ri (838.0f, 323.0f, 104.0f, 18.0f), juce::Justification::centred, 1, 0.78f);
            g.drawFittedText ("All buttons", f.ri (838.0f, 389.0f, 104.0f, 18.0f), juce::Justification::centred, 1, 0.78f);

            g.setColour (hair);
            g.drawLine (f.mapX (844.0f), f.mapY (385.0f), f.mapX (936.0f), f.mapY (385.0f), 1.0f);
        }

        EffectEditor& owner;
        KnobLnf knobLnf;
        std::unique_ptr<ViewTabs> viewTabs;
        std::unique_ptr<GraphPlot> graphPlot;
        std::unique_ptr<AnalogGrMeter> analogMeter;
        std::array<std::unique_ptr<ValueReadout>, 8> readouts;
        std::unique_ptr<SwitchRow> compressSwitch;
        std::unique_ptr<SwitchRow> allSwitch;

        int viewMode = 0; // 0 = History, 1 = Curve
        bool bypassed = false;
        bool lastCompressOn = true;

        std::array<HistoryEntry, kFetHistoryCap> historyRing {};
        int historyCount = 0;
        float historySpanDb = 6.0f;
        float dampedNeedleDb = 0.0f;
        bool liveHasTelemetry = false;
        const dsp::Effect* lastObservedFxPtr = nullptr;
        int reducedTickDivider = 0;

        bool previewActive = false;
        bool previewHasTelemetry = true;
        std::optional<float> previewNeedleDb;
    };

    // =================================================================================
    // Mr Opto v5.1 Isolated Presenter (EffectType::optoLeveler ONLY; leaves Mr FET untouched)
    // =================================================================================
    namespace
    {
        constexpr int kOptoHistoryCap = 180; // 6 seconds at 30 Hz UI cadence
        constexpr float kOptoDegToRad = juce::MathConstants<float>::pi / 180.0f;

        [[nodiscard]] bool optoIsHighContrast() noexcept
        {
            return currentLook().id == "high-contrast";
        }

        [[nodiscard]] float optoRelLum (juce::Colour c) noexcept
        {
            auto lin = [] (float ch) noexcept
            {
                return ch <= 0.03928f ? (ch / 12.92f) : std::pow ((ch + 0.055f) / 1.055f, 2.4f);
            };
            return 0.2126f * lin (c.getFloatRed()) + 0.7152f * lin (c.getFloatGreen()) + 0.0722f * lin (c.getFloatBlue());
        }

        [[nodiscard]] float optoContrast (juce::Colour a, juce::Colour b) noexcept
        {
            const float la = optoRelLum (a), lb = optoRelLum (b);
            return (std::max (la, lb) + 0.05f) / (std::min (la, lb) + 0.05f);
        }

        [[nodiscard]] juce::Colour optoReadableOn (juce::Colour fg, juce::Colour bg, float minRatio = 4.5f) noexcept
        {
            if (optoContrast (fg, bg) >= minRatio)
                return fg;
            const juce::Colour target = optoRelLum (bg) < 0.35f ? colour::text : colour::canvas;
            for (int k = 1; k <= 8; ++k)
            {
                const auto cand = fg.interpolatedWith (target, static_cast<float> (k) / 8.0f);
                if (optoContrast (cand, bg) >= minRatio)
                    return cand;
            }
            return optoContrast (colour::text, bg) >= optoContrast (colour::onAccent, bg) ? colour::text : colour::onAccent;
        }

        [[nodiscard]] juce::Point<float> optoPolar (float cx, float cy, float r, float degFromUp) noexcept
        {
            const float rad = (degFromUp - 90.0f) * kOptoDegToRad;
            return { cx + r * std::cos (rad), cy + r * std::sin (rad) };
        }

        void optoDrawArcDeg (juce::Graphics& g, float cx, float cy, float r, float deg0, float deg1, juce::Colour col, float sw)
        {
            if (std::fabs (deg1 - deg0) < 0.05f)
                return;
            juce::Path p;
            p.addCentredArc (cx, cy, r, r, 0.0f, deg0 * kOptoDegToRad, deg1 * kOptoDegToRad, true);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (sw, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        [[nodiscard]] juce::Colour optoSkyBlue (bool onDarkBg) noexcept
        {
            if (onDarkBg)
                return colour::band4.interpolatedWith (colour::text, currentLook().dark ? 0.25f : 0.0f);
            return colour::band4.darker (0.35f);
        }

        [[nodiscard]] juce::Colour optoWarmGold (bool onDarkBg) noexcept
        {
            if (onDarkBg)
                return colour::warning.interpolatedWith (currentLook().dark ? colour::text : colour::panel, 0.22f);
            return colour::warning.darker (0.38f);
        }

        [[nodiscard]] const char* optoDialLabel (int paramIndex) noexcept
        {
            switch (paramIndex)
            {
                case dsp::opto::peakReductionIndex: return "Peak reduction";
                case dsp::opto::gainIndex:          return "Gain";
                case dsp::opto::emphasisIndex:      return "HF emphasis";
                case dsp::opto::keyCutIndex:        return "Key cut";
                case dsp::opto::colourIndex:        return "Colour";
                case dsp::opto::mixIndex:           return "Mix";
                default:                            return "";
            }
        }

        [[nodiscard]] const char* optoDialTooltip (int paramIndex) noexcept
        {
            switch (paramIndex)
            {
                case dsp::opto::peakReductionIndex: return "Optical peak reduction (0-100; Threshold = -0.5 x value). Double-click resets to 40.00.";
                case dsp::opto::gainIndex:          return "Wet makeup gain (0-100; Makeup = 0.5 x (value - 40)). Double-click resets to 40.00.";
                case dsp::opto::emphasisIndex:      return "Detector HF emphasis shelf at 3 kHz (0-100%, up to +12 dB). Double-click resets to 0%.";
                case dsp::opto::keyCutIndex:        return "Detector high-pass filter (20-500 Hz, off at or below 20.5 Hz). Double-click resets to 20 Hz.";
                case dsp::opto::colourIndex:        return "Wet-path tube/optical harmonic colour (0-100%). Double-click resets to 20%.";
                case dsp::opto::mixIndex:           return "Wet/dry blend (0% dry to 100% wet; wet detector still meters at 0%). Double-click resets to 100%.";
                default:                            return "";
            }
        }
    }

    struct EffectEditor::OptoPresenter final
    {
        struct HistorySample
        {
            std::optional<float> rawGrDb;
            std::optional<float> needleGrDb;
        };

        struct OptoDial final : public juce::Component, public juce::SettableTooltipClient
        {
            OptoDial (OptoPresenter& p, int pIdx, bool isLarge)
                : presenter (p), paramIndex (pIdx), large (isLarge)
            {
                const auto& specs = dsp::paramSpecs (dsp::EffectType::optoLeveler);
                if (paramIndex >= 0 && static_cast<size_t> (paramIndex) < specs.size())
                {
                    spec = specs[static_cast<size_t> (paramIndex)];
                    value = spec.defaultValue;
                }
                setWantsKeyboardFocus (true);
                setTitle (optoDialLabel (paramIndex));
                setTooltip (optoDialTooltip (paramIndex));
            }

            void setValue (float v)
            {
                const float clamped = juce::jlimit (spec.min, spec.max, std::isfinite (v) ? v : spec.defaultValue);
                if (std::fabs (value - clamped) > 1.0e-5f)
                {
                    value = clamped;
                    repaint();
                }
            }

            void invalidateCache() { cacheValid = false; }

            [[nodiscard]] float valueToNorm (float v) const noexcept
            {
                if (spec.logarithmic && spec.min > 0.0f && spec.max > spec.min)
                    return juce::jlimit (0.0f, 1.0f, std::log (std::max (spec.min, v) / spec.min) / std::log (spec.max / spec.min));
                return (spec.max > spec.min) ? juce::jlimit (0.0f, 1.0f, (v - spec.min) / (spec.max - spec.min)) : 0.0f;
            }

            [[nodiscard]] float normToValue (float n) const noexcept
            {
                const float f = juce::jlimit (0.0f, 1.0f, n);
                if (spec.logarithmic && spec.min > 0.0f && spec.max > spec.min)
                    return spec.min * std::pow (spec.max / spec.min, f);
                return spec.min + (spec.max - spec.min) * f;
            }

            [[nodiscard]] juce::Rectangle<float> valueFieldRect() const noexcept
            {
                const float w = static_cast<float> (getWidth());
                const float h = static_cast<float> (getHeight());
                if (large)
                {
                    const float sx = w / 150.0f, sy = h / 220.0f;
                    return { (75.0f - 49.5f) * sx, 160.0f * sy, 99.0f * sx, 24.0f * sy };
                }
                const float sx = w / 102.0f, sy = h / 108.0f;
                return { (51.0f - 38.0f) * sx, 85.0f * sy, 76.0f * sx, 20.0f * sy };
            }

            void openInlineEditor()
            {
                if (inlineEditor != nullptr)
                    return;
                inlineEditor = std::make_unique<juce::TextEditor> ("optoValueEdit");
                inlineEditor->setMultiLine (false);
                inlineEditor->setSelectAllWhenFocused (true);
                inlineEditor->setFont (monoFont (std::max (9.0f, (large ? 14.0f : 12.0f) * ui)));
                inlineEditor->setJustification (juce::Justification::centred);
                inlineEditor->setColour (juce::TextEditor::backgroundColourId, colour::canvas);
                inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
                inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
                inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
                inlineEditor->setText (EffectEditor::optoFormatParamValue (paramIndex, value), false);
                inlineEditor->setBounds (valueFieldRect().toNearestInt());

                inlineEditor->onReturnKey = [this]
                {
                    if (inlineEditor == nullptr)
                        return;
                    const auto txt = inlineEditor->getText();
                    presenter.commitValueText (paramIndex, txt);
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

            void rebuildStaticCache()
            {
                const int iw = getWidth(), ih = getHeight();
                if (iw <= 0 || ih <= 0)
                    return;
                staticCache = juce::Image (juce::Image::ARGB, iw, ih, true);
                juce::Graphics g (staticCache);

                const float w = static_cast<float> (iw), h = static_cast<float> (ih);
                const float sx = w / (large ? 150.0f : 102.0f);
                const float sy = h / (large ? 220.0f : 108.0f);
                const float s = 0.5f * (sx + sy);
                const float cx = w * 0.5f;
                const float cy = (large ? 95.0f : 49.0f) * sy;
                const float r = (large ? 46.0f : 25.0f) * s;

                // Title above dial
                g.setColour (colour::text);
                g.setFont (font (std::max (8.5f, (large ? (compactMode ? 17.0f : 15.0f) : (compactMode ? 14.5f : 12.6f)) * s), Weight::semibold));
                g.drawText (optoDialLabel (paramIndex),
                            juce::Rectangle<float> (1.0f, (large ? 4.0f : 1.0f) * sy, w - 2.0f, (large ? 22.0f : 17.0f) * sy).toNearestInt(),
                            juce::Justification::centred, true);

                // Numbered 0, 20, 40, 60, 80, 100 marks for large dials
                if (large)
                {
                    g.setColour (colour::textDim);
                    g.setFont (font (std::max (7.5f, (compactMode ? 13.0f : 11.0f) * s), Weight::regular));
                    for (int j = 0; j <= 5; ++j)
                    {
                        const float deg = -139.0f + 278.0f * static_cast<float> (j) / 5.0f;
                        const auto pt = optoPolar (cx, cy, 64.0f * s, deg);
                        const float bw = 28.0f * s, bh = 14.0f * s;
                        g.drawText (juce::String (j * 20),
                                    juce::Rectangle<float> (pt.x - bw * 0.5f, pt.y - bh * 0.5f, bw, bh).toNearestInt(),
                                    juce::Justification::centred, false);
                    }
                }

                // Ticks
                const int steps = large ? 50 : 20;
                const int majEvery = large ? 10 : 5;
                for (int k = 0; k <= steps; ++k)
                {
                    const bool maj = (k % majEvery) == 0;
                    if (compactMode && ! maj && (k % 2 != 0))
                        continue;
                    const float deg = -139.0f + 278.0f * static_cast<float> (k) / static_cast<float> (steps);
                    const auto p0 = optoPolar (cx, cy, r + 4.0f * s, deg);
                    const auto p1 = optoPolar (cx, cy, r + (maj ? (large ? 9.5f : 7.0f) : 5.5f) * s, deg);
                    g.setColour (maj ? colour::textDim : colour::lineStrong);
                    g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.7f, (maj ? 1.5f : 0.95f) * s));
                }

                // Track arc
                optoDrawArcDeg (g, cx, cy, r, -139.0f, 139.0f, colour::panel.interpolatedWith (colour::text, 0.25f),
                                std::max (1.8f, (large ? 4.2f : 3.5f) * s));

                // Metallic studio knob body (dark cap in both dark & light Looks matching SVG Frames 01-06)
                const juce::Colour darkBase = currentLook().dark ? colour::canvas : colour::text;
                const juce::Colour lightBase = currentLook().dark ? colour::text : colour::panel;
                const juce::Colour shade = darkBase.darker (0.45f);
                const juce::Colour steelHi = darkBase.interpolatedWith (lightBase, 0.56f);
                const juce::Colour steelLo = darkBase.interpolatedWith (lightBase, 0.14f);
                const juce::Colour capTop = darkBase.interpolatedWith (lightBase, 0.24f);
                const juce::Colour capBot = darkBase.darker (0.30f);

                g.setColour (shade.withAlpha (0.40f));
                g.fillEllipse (cx - (r + 1.5f * s), cy + 3.5f * s - (r + 1.5f * s), (r + 1.5f * s) * 2.0f, (r + 1.5f * s) * 2.0f);
                g.setColour (shade);
                g.fillEllipse (cx - r * 0.96f, cy - r * 0.96f, r * 1.92f, r * 1.92f);

                juce::ColourGradient steelGrad (steelHi, cx - r * 0.6f, cy - r * 0.85f, steelLo, cx + r * 0.6f, cy + r * 0.85f, false);
                g.setGradientFill (steelGrad);
                g.fillEllipse (cx - r * 0.90f, cy - r * 0.90f, r * 1.80f, r * 1.80f);

                juce::ColourGradient capGrad (capTop, cx - r * 0.35f, cy - r * 0.55f, capBot, cx + r * 0.55f, cy + r * 0.65f, true);
                g.setGradientFill (capGrad);
                g.fillEllipse (cx - r * 0.84f, cy - r * 0.84f, r * 1.68f, r * 1.68f);

                if (large && ! compactMode)
                {
                    g.setColour (steelHi.withAlpha (0.22f));
                    for (int j = 0; j < 10; ++j)
                    {
                        const float lr = (12.0f + static_cast<float> (j) * 2.4f) * s;
                        g.drawEllipse (cx - lr, cy - lr, lr * 2.0f, lr * 2.0f, std::max (0.35f, 0.4f * s));
                    }
                    g.setColour (shade.withAlpha (0.7f));
                    for (int j = 0; j < 36; ++j)
                    {
                        const auto k0 = optoPolar (cx, cy, r * 0.76f, static_cast<float> (j * 10));
                        const auto k1 = optoPolar (cx, cy, r * 0.82f, static_cast<float> (j * 10));
                        g.drawLine (k0.x, k0.y, k1.x, k1.y, std::max (0.7f, 1.35f * s));
                    }
                    g.setGradientFill (capGrad);
                    g.fillEllipse (cx - r * 0.60f, cy - r * 0.60f, r * 1.20f, r * 1.20f);
                    g.setColour (steelHi.withAlpha (0.35f));
                    g.drawEllipse (cx - r * 0.58f, cy - r * 0.58f, r * 1.16f, r * 1.16f, std::max (0.5f, 0.7f * s));
                }

                cachedLookId = currentLook().id;
                cachedDark = currentLook().dark;
                cachedCompact = compactMode;
                cacheValid = true;
            }

            void paint (juce::Graphics& g) override
            {
                const int iw = getWidth(), ih = getHeight();
                if (iw <= 0 || ih <= 0)
                    return;
                if (! cacheValid || staticCache.getWidth() != iw || staticCache.getHeight() != ih
                    || cachedLookId != currentLook().id || cachedDark != currentLook().dark || cachedCompact != compactMode)
                    rebuildStaticCache();

                g.drawImageAt (staticCache, 0, 0);

                const float w = static_cast<float> (iw), h = static_cast<float> (ih);
                const float sx = w / (large ? 150.0f : 102.0f);
                const float sy = h / (large ? 220.0f : 108.0f);
                const float s = 0.5f * (sx + sy);
                const float cx = w * 0.5f;
                const float cy = (large ? 95.0f : 49.0f) * sy;
                const float r = (large ? 46.0f : 25.0f) * s;

                const float ang = -139.0f + 278.0f * valueToNorm (value);
                const juce::Colour ringCol = bypassed ? colour::textDim : colour::accent;
                const juce::Colour darkBase = currentLook().dark ? colour::canvas : colour::text;
                const juce::Colour lightBase = currentLook().dark ? colour::text : colour::panel;

                optoDrawArcDeg (g, cx, cy, r, -139.0f, ang, ringCol, std::max (1.8f, (large ? 4.2f : 3.5f) * s));

                // Pointer & endpoint dot
                const auto p0 = optoPolar (cx, cy, r * 0.20f, ang);
                const auto p1 = optoPolar (cx, cy, r * 0.78f, ang);
                g.setColour (darkBase.darker (0.45f));
                g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (2.2f, (large ? 5.6f : 4.2f) * s));
                g.setColour (lightBase);
                g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (1.4f, (large ? 3.4f : 2.3f) * s));

                const auto tip = optoPolar (cx, cy, r, ang);
                const float dotR = std::max (1.8f, (large ? 3.5f : 2.8f) * s);
                g.setColour (ringCol);
                g.fillEllipse (tip.x - dotR, tip.y - dotR, dotR * 2.0f, dotR * 2.0f);
                g.setColour (darkBase.darker (0.4f));
                g.drawEllipse (tip.x - dotR, tip.y - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.6f, 1.0f * s));

                // Clickable value field
                const auto vr = valueFieldRect();
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (vr, 5.0f * s);
                g.setColour (hoveringValue ? colour::accent : colour::hairline);
                g.drawRoundedRectangle (vr, 5.0f * s, std::max (0.8f, 1.0f * s));

                if (inlineEditor == nullptr)
                {
                    const juce::String txt = EffectEditor::optoFormatParamValue (paramIndex, value);
                    g.setColour (optoReadableOn (ringCol, colour::canvas, 4.5f));
                    g.setFont (monoFont (std::max (8.0f, (large ? (compactMode ? 17.0f : 15.0f) : (compactMode ? 14.0f : 12.5f)) * s)));
                    g.drawText (txt, vr.toNearestInt(), juce::Justification::centred, false);
                }

                // Read-only converted dB label below large Peak reduction & Gain dials (y=289 logical -> local y=190)
                if (large)
                {
                    const float dbVal = (paramIndex == dsp::opto::peakReductionIndex)
                                            ? dsp::opto::thresholdDb (value)
                                            : dsp::opto::makeupDb (value);
                    const float rDb = std::fabs (dbVal) < 0.05f ? 0.0f : dbVal;
                    const juce::String dbStr = (rDb > 0.0f ? "+" : "") + juce::String (rDb, 1) + " dB";
                    const juce::String fullStr = compactMode
                                                     ? dbStr
                                                     : ((paramIndex == dsp::opto::peakReductionIndex ? "Threshold " : "Makeup ") + dbStr);
                    g.setColour (colour::textDim);
                    g.setFont (font (std::max (8.0f, (compactMode ? 14.5f : 12.0f) * s), Weight::regular));
                    g.drawText (fullStr, juce::Rectangle<float> (2.0f, 190.0f * sy, w - 4.0f, 22.0f * sy).toNearestInt(),
                                juce::Justification::centred, true);
                }

                if (hasKeyboardFocus (true))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.5f), 7.0f * s, std::max (1.2f, 1.8f * s));
                }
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
                if (hoveringValue) { hoveringValue = false; repaint(); }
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
                gestureActive = false;
                dragStartY = e.position.y;
                dragStartNorm = valueToNorm (value);
            }

            void mouseDrag (const juce::MouseEvent& e) override
            {
                if (! dragging)
                    return;
                const float dy = dragStartY - e.position.y;
                if (! gestureActive && std::fabs (dy) < 2.0f)
                    return;
                if (! gestureActive)
                {
                    gestureActive = true;
                    presenter.beginGesture (paramIndex, true);
                }
                const float denom = (e.mods.isShiftDown() ? 1440.0f : 180.0f) * std::max (0.5f, ui);
                const float next = normToValue (dragStartNorm + dy / denom);
                if (std::fabs (next - value) > 1.0e-5f)
                {
                    value = next;
                    presenter.setParam (paramIndex, value);
                    repaint();
                }
            }

            void mouseUp (const juce::MouseEvent&) override
            {
                if (gestureActive)
                    presenter.beginGesture (paramIndex, false);
                dragging = false;
                gestureActive = false;
            }

            void mouseDoubleClick (const juce::MouseEvent& e) override
            {
                if (valueFieldRect().contains (e.position))
                {
                    openInlineEditor();
                    return;
                }
                if (std::fabs (value - spec.defaultValue) > 1.0e-5f)
                {
                    presenter.beginGesture (paramIndex, true);
                    value = spec.defaultValue;
                    presenter.setParam (paramIndex, value);
                    presenter.beginGesture (paramIndex, false);
                    repaint();
                }
            }

            void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
            {
                if (std::fabs (wheel.deltaY) < 1.0e-4f)
                    return;
                const float dir = wheel.deltaY > 0.0f ? 1.0f : -1.0f;
                const float step = e.mods.isShiftDown() ? 0.005f : 0.025f;
                const float next = normToValue (valueToNorm (value) + dir * step);
                if (std::fabs (next - value) > 1.0e-5f)
                {
                    presenter.beginGesture (paramIndex, true);
                    value = next;
                    presenter.setParam (paramIndex, value);
                    presenter.beginGesture (paramIndex, false);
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
                const float step = k.getModifiers().isShiftDown() ? 0.005f : 0.025f;
                float nextNorm = valueToNorm (value);
                bool handled = true;
                if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)        nextNorm += step;
                else if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey) nextNorm -= step;
                else if (k == juce::KeyPress::pageUpKey)                                nextNorm += step * 8.0f;
                else if (k == juce::KeyPress::pageDownKey)                              nextNorm -= step * 8.0f;
                else if (k == juce::KeyPress::homeKey)                                  nextNorm = 0.0f;
                else if (k == juce::KeyPress::endKey)                                   nextNorm = 1.0f;
                else                                                                     handled = false;

                if (! handled)
                    return false;
                const float next = normToValue (nextNorm);
                if (std::fabs (next - value) > 1.0e-5f)
                {
                    presenter.beginGesture (paramIndex, true);
                    value = next;
                    presenter.setParam (paramIndex, value);
                    presenter.beginGesture (paramIndex, false);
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

            OptoPresenter& presenter;
            int paramIndex = 0;
            bool large = false;
            dsp::ParamSpec spec { "", "", "", 0.0f, 1.0f, 0.0f };
            float value = 0.0f;
            float ui = 1.0f;
            bool bypassed = false;
            bool compactMode = false;
            bool dragging = false;
            bool gestureActive = false;
            bool hoveringValue = false;
            float dragStartY = 0.0f;
            float dragStartNorm = 0.0f;
            std::unique_ptr<juce::TextEditor> inlineEditor;
            juce::Image staticCache;
            juce::String cachedLookId;
            bool cachedDark = true;
            bool cachedCompact = false;
            bool cacheValid = false;
        };

        struct ModeToggle final : public juce::Component, public juce::SettableTooltipClient
        {
            explicit ModeToggle (OptoPresenter& p) : presenter (p)
            {
                setWantsKeyboardFocus (true);
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
                setTitle ("Compress or Limit mode");
                setTooltip ("Compress: 3:1 with 10 dB soft knee. Limit: 10:1 with 4 dB knee.");
            }

            void setLimit (bool lim)
            {
                if (limitMode != lim) { limitMode = lim; repaint(); }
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
                const int activeIdx = limitMode ? 1 : 0;
                const auto pill = juce::Rectangle<float> (b.getX() + pad + static_cast<float> (activeIdx) * halfW,
                                                          b.getY() + pad, halfW, b.getHeight() - pad * 2.0f);
                const juce::Colour pillCol = bypassed ? colour::textDim : colour::accent;
                g.setColour (pillCol);
                g.fillRoundedRectangle (pill, 6.0f * s);

                g.setFont (font (std::max (8.5f, (compactMode ? 16.0f : 14.0f) * s), Weight::semibold));
                for (int i = 0; i < 2; ++i)
                {
                    const auto cell = juce::Rectangle<float> (b.getX() + pad + static_cast<float> (i) * halfW, b.getY(), halfW, b.getHeight());
                    const juce::Colour fg = (i == activeIdx)
                                                ? (bypassed ? optoReadableOn (colour::canvas, pillCol, 4.5f) : colour::onAccent)
                                                : colour::text;
                    g.setColour (fg);
                    g.drawText (i == 0 ? "Compress" : "Limit", cell.toNearestInt(), juce::Justification::centred, false);
                }

                if (hasKeyboardFocus (true))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (b.reduced (1.0f), 8.0f * s, std::max (1.2f, 1.8f * s));
                }
            }

            void mouseUp (const juce::MouseEvent& e) override
            {
                if (e.mods.isPopupMenu() || ! getLocalBounds().contains (e.getPosition()))
                    return;
                const bool lim = e.position.x >= static_cast<float> (getWidth()) * 0.5f;
                presenter.setLimitMode (lim);
            }

            bool keyPressed (const juce::KeyPress& k) override
            {
                if (k == juce::KeyPress::leftKey)  { presenter.setLimitMode (false); return true; }
                if (k == juce::KeyPress::rightKey) { presenter.setLimitMode (true); return true; }
                if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
                {
                    presenter.setLimitMode (! limitMode);
                    return true;
                }
                return false;
            }
            void focusGained (FocusChangeType) override { repaint(); }
            void focusLost (FocusChangeType) override { repaint(); }

            OptoPresenter& presenter;
            bool limitMode = false;
            bool bypassed = false;
            bool compactMode = false;
            float ui = 1.0f;
        };

        struct MeterPanel final : public juce::Component
        {
            MeterPanel()
            {
                setInterceptsMouseClicks (false, false);
                setTitle ("Optical gain reduction meter");
            }

            void invalidateCache() { cacheValid = false; repaint(); }

            void setReading (float grDbNow, bool bypassedNow, bool silentNow, bool compactNow)
            {
                const bool staticChanged = (compactMode != compactNow);
                const bool dirty = staticChanged || (bypassed != bypassedNow) || (silent != silentNow)
                                   || (std::fabs (grDb - grDbNow) > 0.02f);
                grDb = grDbNow;
                bypassed = bypassedNow;
                silent = silentNow;
                compactMode = compactNow;
                if (staticChanged)
                    cacheValid = false;
                if (dirty)
                    repaint();
            }

            void rebuildStaticCache()
            {
                const int iw = getWidth(), ih = getHeight();
                if (iw <= 0 || ih <= 0)
                    return;
                staticCache = juce::Image (juce::Image::ARGB, iw, ih, true);
                juce::Graphics g (staticCache);

                // Local coords map logical (270, 87, 420, 175)
                const float sx = static_cast<float> (iw) / 420.0f;
                const float sy = static_cast<float> (ih) / 175.0f;
                const float s = 0.5f * (sx + sy);
                auto mx = [&] (float gx) { return (gx - 270.0f) * sx; };
                auto my = [&] (float gy) { return (gy - 87.0f) * sy; };

                // Always dark instrument glass even on light Looks (Porcelain / Paper Atelier)
                const juce::Colour darkBase = currentLook().dark ? colour::canvas : colour::text;
                const juce::Colour lightBase = currentLook().dark ? colour::text : colour::panel;
                const juce::Colour steelHi = darkBase.interpolatedWith (lightBase, 0.55f);
                const juce::Colour steelLo = darkBase.darker (0.40f);
                const juce::Colour enamelTop = darkBase.interpolatedWith (colour::band4, 0.14f).brighter (0.08f);
                const juce::Colour enamelBot = darkBase.darker (0.45f);
                const juce::Colour iceCol = colour::band4.interpolatedWith (lightBase, 0.36f);
                const juce::Colour warmCol = colour::warning.interpolatedWith (lightBase, 0.28f);

                const auto outer = juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (iw), static_cast<float> (ih));
                juce::ColourGradient bezelGrad (steelHi, 0.0f, 0.0f, steelLo, 0.0f, static_cast<float> (ih), false);
                g.setGradientFill (bezelGrad);
                g.fillRoundedRectangle (outer.reduced (0.5f), 11.0f * s);
                g.setColour (steelLo);
                g.drawRoundedRectangle (outer.reduced (0.5f), 11.0f * s, std::max (0.9f, 1.3f * s));

                g.setColour (enamelBot);
                g.fillRoundedRectangle (juce::Rectangle<float> (2.0f * sx, 2.0f * sy, 416.0f * sx, 171.0f * sy), 9.0f * s);

                const auto glass = juce::Rectangle<float> (6.0f * sx, 6.0f * sy, 408.0f * sx, 163.0f * sy);
                juce::ColourGradient enamelGrad (enamelTop, 0.0f, glass.getY(), enamelBot, 0.0f, glass.getBottom(), false);
                g.setGradientFill (enamelGrad);
                g.fillRoundedRectangle (glass, 7.0f * s);
                g.setColour (enamelTop.brighter (0.22f));
                g.drawRoundedRectangle (glass, 7.0f * s, std::max (0.8f, 1.0f * s));

                // Top glass reflection sheen
                const auto sheen = juce::Rectangle<float> (7.0f * sx, 7.0f * sy, 406.0f * sx, 61.0f * sy);
                juce::ColourGradient sheenGrad (iceCol.withAlpha (0.14f), 0.0f, sheen.getY(),
                                                iceCol.withAlpha (0.0f), 0.0f, sheen.getBottom(), false);
                g.setGradientFill (sheenGrad);
                g.fillRoundedRectangle (sheen, 6.0f * s);

                auto drawEllipticArc = [&] (float rScale, float degA, float degB, juce::Colour col, float sw)
                {
                    juce::Path p;
                    constexpr int kSegs = 64;
                    for (int j = 0; j <= kSegs; ++j)
                    {
                        const float a = degA + (degB - degA) * static_cast<float> (j) / static_cast<float> (kSegs);
                        const auto pt = EffectEditor::optoMeterArcPoint (a, rScale);
                        if (j == 0) p.startNewSubPath (mx (pt.x), my (pt.y));
                        else        p.lineTo (mx (pt.x), my (pt.y));
                    }
                    g.setColour (col);
                    g.strokePath (p, juce::PathStrokeType (sw, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                };

                // Dark shadow groove + blue (-20..-3) & gold (-3..0) scale arcs + inner hairline
                drawEllipticArc (0.978f, -64.0f, 64.0f, enamelBot, std::max (3.5f, 8.5f * s));
                drawEllipticArc (0.980f, -64.0f, 14.0f, iceCol, std::max (2.0f, 4.4f * s));
                drawEllipticArc (0.980f, 16.0f, 64.0f, warmCol, std::max (2.0f, 4.4f * s));
                drawEllipticArc (0.914f, -64.0f, 64.0f, iceCol.withAlpha (0.45f), std::max (0.7f, 1.15f * s));

                // 9 calibrated anchors & sub-ticks
                constexpr std::array<std::pair<int, float>, 9> kMarks {{
                    { -20, -64.0f }, { -15, -49.0f }, { -10, -33.0f }, { -7, -17.0f },
                    { -5, -3.0f },   { -3, 15.0f },   { -2, 29.0f },   { -1, 45.0f }, { 0, 64.0f }
                }};

                g.setFont (monoFont (std::max (8.0f, (compactMode ? 15.0f : 13.0f) * s)));
                for (size_t k = 0; k < kMarks.size(); ++k)
                {
                    const auto [dbMark, deg] = kMarks[k];
                    const auto col = deg < 15.0f ? iceCol : warmCol;
                    if (k > 0)
                    {
                        const float prevDeg = kMarks[k - 1].second;
                        for (int j = 1; j < 5; ++j)
                        {
                            const float z = prevDeg + (deg - prevDeg) * static_cast<float> (j) / 5.0f;
                            const auto a = EffectEditor::optoMeterArcPoint (z, 1.005f);
                            const auto b = EffectEditor::optoMeterArcPoint (z, 1.052f);
                            g.setColour (z < 15.0f ? iceCol : warmCol);
                            g.drawLine (mx (a.x), my (a.y), mx (b.x), my (b.y), std::max (0.6f, 0.95f * s));
                        }
                    }
                    const auto t0 = EffectEditor::optoMeterArcPoint (deg, 0.944f);
                    const auto t1 = EffectEditor::optoMeterArcPoint (deg, 1.097f);
                    g.setColour (col);
                    g.drawLine (mx (t0.x), my (t0.y), mx (t1.x), my (t1.y), std::max (1.1f, 1.85f * s));

                    const auto lp = EffectEditor::optoMeterArcPoint (deg, 1.190f);
                    const juce::String lbl = dbMark == 0 ? juce::String ("0")
                                                         : (juce::String::fromUTF8 ("\xe2\x88\x92") + juce::String (std::abs (dbMark)));
                    const float bw = 38.0f * s, bh = 18.0f * s;
                    g.setColour (lightBase);
                    g.drawText (lbl, juce::Rectangle<float> (mx (lp.x) - bw * 0.5f, my (lp.y) - bh * 0.5f + 2.0f * s, bw, bh).toNearestInt(),
                                juce::Justification::centred, false);
                }

                // Bottom legend separator lines
                g.setColour (iceCol.withAlpha (0.30f));
                g.drawLine (mx (291.0f), my (220.0f), mx (416.0f), my (220.0f), std::max (0.7f, 0.9f * s));
                g.drawLine (mx (557.0f), my (220.0f), mx (669.0f), my (220.0f), std::max (0.7f, 0.9f * s));

                cachedLookId = currentLook().id;
                cachedDark = currentLook().dark;
                cachedCompact = compactMode;
                cacheValid = true;
            }

            void paint (juce::Graphics& g) override
            {
                const int iw = getWidth(), ih = getHeight();
                if (iw <= 0 || ih <= 0)
                    return;
                if (! cacheValid || staticCache.getWidth() != iw || staticCache.getHeight() != ih
                    || cachedLookId != currentLook().id || cachedDark != currentLook().dark || cachedCompact != compactMode)
                    rebuildStaticCache();

                g.drawImageAt (staticCache, 0, 0);

                const float sx = static_cast<float> (iw) / 420.0f;
                const float sy = static_cast<float> (ih) / 175.0f;
                const float s = 0.5f * (sx + sy);
                auto mx = [&] (float gx) { return (gx - 270.0f) * sx; };
                auto my = [&] (float gy) { return (gy - 87.0f) * sy; };

                const juce::Colour darkBase = currentLook().dark ? colour::canvas : colour::text;
                const juce::Colour lightBase = currentLook().dark ? colour::text : colour::panel;
                const juce::Colour iceCol = colour::band4.interpolatedWith (lightBase, 0.36f);
                const juce::Colour warmCol = colour::warning.interpolatedWith (lightBase, 0.28f);
                const juce::Colour ivoryCol = lightBase.interpolatedWith (colour::warning, 0.14f);

                // Bottom-left status label
                const juce::String statusTxt = bypassed ? "BYPASS" : (silent ? "IDLE" : (compactMode ? "GR" : "GAIN REDUCTION"));
                g.setColour (bypassed ? lightBase.withAlpha (0.78f) : iceCol);
                g.setFont (font (std::max (8.5f, (compactMode ? 15.5f : 12.1f) * s), Weight::semibold));
                g.drawText (statusTxt, juce::Rectangle<float> (mx (292.0f), my (226.0f), 145.0f * sx, 24.0f * sy).toNearestInt(),
                            juce::Justification::centredLeft, false);

                // Bottom-right numeric GR readout (preserves digits below -20 dB; avoids -0.0 dB)
                const float displayGr = bypassed ? 0.0f : grDb;
                g.setColour (warmCol);
                g.setFont (monoFont (std::max (10.0f, (compactMode ? 19.5f : 18.5f) * s)));
                g.drawText (EffectEditor::optoFormatGrDb (displayGr),
                            juce::Rectangle<float> (mx (540.0f), my (224.0f), 128.0f * sx, 26.0f * sy).toNearestInt(),
                            juce::Justification::centredRight, false);

                // Needle + shadow + metallic pivot cap clipped to glass window
                {
                    juce::Graphics::ScopedSaveState clip (g);
                    g.reduceClipRegion (juce::Rectangle<float> (6.0f * sx, 6.0f * sy, 408.0f * sx, 163.0f * sy).toNearestInt());

                    const float deg = EffectEditor::optoNeedleAngleDeg (displayGr);
                    const auto tip = EffectEditor::optoMeterArcPoint (deg, 1.079f);

                    juce::Path shPath;
                    shPath.startNewSubPath (mx (479.0f), my (248.0f));
                    shPath.lineTo (mx (tip.x + 1.0f), my (tip.y + 2.0f));
                    shPath.lineTo (mx (483.0f), my (248.0f));
                    shPath.closeSubPath();
                    g.setColour (darkBase.darker (0.55f).withAlpha (0.55f));
                    g.fillPath (shPath);

                    juce::Path needle;
                    needle.startNewSubPath (mx (478.0f), my (246.0f));
                    needle.lineTo (mx (tip.x), my (tip.y));
                    needle.lineTo (mx (482.0f), my (246.0f));
                    needle.closeSubPath();
                    g.setColour (ivoryCol);
                    g.fillPath (needle);
                    g.strokePath (needle, juce::PathStrokeType (std::max (0.8f, 1.1f * s)));

                    const float px = mx (480.0f), py = my (246.0f);
                    const float r12 = 12.0f * s, r8 = 8.0f * s, r5 = 5.4f * s;
                    g.setColour (darkBase.darker (0.45f));
                    g.fillEllipse (px - r12, py - r12, r12 * 2.0f, r12 * 2.0f);
                    g.setColour (iceCol.withAlpha (0.45f));
                    g.drawEllipse (px - r12, py - r12, r12 * 2.0f, r12 * 2.0f, std::max (0.9f, 1.3f * s));
                    g.setColour (darkBase.interpolatedWith (lightBase, 0.42f));
                    g.fillEllipse (px - r8, py - r8, r8 * 2.0f, r8 * 2.0f);
                    g.setColour (darkBase.darker (0.25f));
                    g.fillEllipse (px - r5, py - r5, r5 * 2.0f, r5 * 2.0f);
                }
            }

            void resized() override { cacheValid = false; }

            juce::Image staticCache;
            juce::String cachedLookId;
            bool cachedDark = true;
            bool cachedCompact = false;
            bool cacheValid = false;
            float grDb = 0.0f;
            bool bypassed = false;
            bool silent = true;
            bool compactMode = false;
        };

        struct ViewTabs final : public juce::Component, public juce::SettableTooltipClient
        {
            explicit ViewTabs (OptoPresenter& p) : presenter (p)
            {
                setWantsKeyboardFocus (true);
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
                setTitle ("History or Curve view");
                setTooltip ("Switch between 6-second gain reduction History and static leveling Curve (display only).");
            }

            void paint (juce::Graphics& g) override
            {
                const auto b = getLocalBounds().toFloat();
                const float s = ui;
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (b.reduced (0.5f), 7.0f * s);
                g.setColour (colour::lineStrong);
                g.drawRoundedRectangle (b.reduced (0.5f), 7.0f * s, std::max (0.85f, 1.0f * s));

                const float pad = std::max (2.0f, 3.0f * s);
                const float halfW = (b.getWidth() - pad * 2.0f) * 0.5f;
                const auto pill = juce::Rectangle<float> (b.getX() + pad + static_cast<float> (presenter.viewMode) * halfW,
                                                          b.getY() + pad, halfW, b.getHeight() - pad * 2.0f);
                g.setColour (colour::raised);
                g.fillRoundedRectangle (pill, 5.0f * s);
                g.setColour (colour::lineStrong);
                g.drawRoundedRectangle (pill, 5.0f * s, std::max (0.8f, 1.0f * s));

                const juce::Colour activeFg = optoReadableOn (colour::accent, colour::raised, 4.5f);
                g.setFont (font (std::max (8.5f, (compactMode ? 15.5f : 13.0f) * s), Weight::semibold));
                for (int i = 0; i < 2; ++i)
                {
                    const auto cell = juce::Rectangle<float> (b.getX() + pad + static_cast<float> (i) * halfW, b.getY(), halfW, b.getHeight());
                    g.setColour (presenter.viewMode == i ? activeFg : colour::textDim);
                    g.drawText (i == 0 ? "History" : "Curve", cell.toNearestInt(), juce::Justification::centred, false);
                }

                if (hasKeyboardFocus (true))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (b.reduced (1.0f), 7.0f * s, std::max (1.2f, 1.8f * s));
                }
            }

            void mouseUp (const juce::MouseEvent& e) override
            {
                if (e.mods.isPopupMenu() || ! getLocalBounds().contains (e.getPosition()))
                    return;
                presenter.setViewMode (e.position.x < static_cast<float> (getWidth()) * 0.5f ? 0 : 1);
            }

            bool keyPressed (const juce::KeyPress& k) override
            {
                if (k == juce::KeyPress::leftKey)  { presenter.setViewMode (0); return true; }
                if (k == juce::KeyPress::rightKey) { presenter.setViewMode (1); return true; }
                if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
                {
                    presenter.setViewMode (1 - presenter.viewMode);
                    return true;
                }
                return false;
            }
            void focusGained (FocusChangeType) override { repaint(); }
            void focusLost (FocusChangeType) override { repaint(); }

            OptoPresenter& presenter;
            bool compactMode = false;
            float ui = 1.0f;
        };

        struct PlotPanel final : public juce::Component
        {
            explicit PlotPanel (OptoPresenter& p) : presenter (p)
            {
                setInterceptsMouseClicks (false, false);
                setTitle ("Gain reduction history and leveling curve plot");
            }

            void paint (juce::Graphics& g) override
            {
                const auto b = getLocalBounds().toFloat();
                const float sx = b.getWidth() / 936.0f;
                const float sy = b.getHeight() / 139.0f;
                const float s = 0.5f * (sx + sy);
                auto lx = [&] (float gx) { return (gx - 12.0f) * sx; };
                auto ly = [&] (float gy) { return (gy - 318.0f) * sy; };

                // Card outer frame (12, 318, 936, 139)
                g.setColour (colour::panel);
                g.fillRoundedRectangle (b.reduced (0.5f), 11.0f * s);
                g.setColour (colour::hairline);
                g.drawRoundedRectangle (b.reduced (0.5f), 11.0f * s, std::max (0.9f, 1.0f * s));

                // Inner plot box (23, 359, 914, 92)
                const auto box = juce::Rectangle<float> (lx (23.0f), ly (359.0f), 914.0f * sx, 92.0f * sy);
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (box, 6.0f * s);
                g.setColour (colour::hairline);
                g.drawRoundedRectangle (box, 6.0f * s, std::max (0.8f, 1.0f * s));

                const bool isDark = currentLook().dark;
                const juce::Colour sky = optoSkyBlue (isDark);
                const juce::Colour gold = optoWarmGold (isDark);
                const float px0 = lx (65.0f), px1 = lx (926.0f), py0 = ly (367.0f), py1 = ly (432.0f);
                const float pw = px1 - px0, ph = py1 - py0;

                if (presenter.viewMode == 0)
                {
                    // History header legend & right status
                    g.setColour (sky);
                    g.drawLine (lx (230.0f), ly (340.0f), lx (250.0f), ly (340.0f), std::max (1.8f, 3.0f * s));
                    g.setColour (colour::text);
                    g.setFont (font (std::max (8.5f, (compactMode ? 15.0f : 13.0f) * s), Weight::semibold));
                    g.drawText (compactMode ? "GR" : "Gain reduction",
                                juce::Rectangle<float> (lx (257.0f), ly (328.0f), 118.0f * sx, 24.0f * sy).toNearestInt(),
                                juce::Justification::centredLeft, false);

                    const float nx0 = compactMode ? lx (310.0f) : lx (379.0f);
                    g.setColour (gold);
                    g.drawLine (nx0, ly (340.0f), nx0 + 20.0f * sx, ly (340.0f), std::max (1.5f, 2.2f * s));
                    g.setColour (colour::text);
                    g.drawText ("Needle",
                                juce::Rectangle<float> (nx0 + 27.0f * sx, ly (328.0f), 85.0f * sx, 24.0f * sy).toNearestInt(),
                                juce::Justification::centredLeft, false);

                    const bool dryMix = presenter.paramVal (dsp::opto::mixIndex) < 0.005f;
                    const juce::String rightTxt = presenter.bypassed
                                                      ? juce::String ("Bypassed")
                                                      : (presenter.isSilentState()
                                                             ? juce::String ("Silence")
                                                             : (dryMix ? juce::String::fromUTF8 ("Dry output / Wet path \xc2\xb7 6 s")
                                                                       : juce::String::fromUTF8 ("Wet path \xc2\xb7 6 s")));
                    g.setColour (colour::textDim);
                    g.setFont (font (std::max (8.0f, (compactMode ? 14.5f : 12.5f) * s), Weight::regular));
                    g.drawText (rightTxt, juce::Rectangle<float> (lx (620.0f), ly (328.0f), 305.0f * sx, 24.0f * sy).toNearestInt(),
                                juce::Justification::centredRight, false);

                    // Horizontal grid & Y axis (0 at bottom, -span at top)
                    const float span = presenter.historySpanDb;
                    g.setFont (monoFont (std::max (7.5f, (compactMode ? 12.5f : 11.0f) * s)));
                    for (int j = 0; j <= 4; ++j)
                    {
                        const float y = py1 - ph * static_cast<float> (j) / 4.0f;
                        g.setColour (j == 0 ? colour::lineStrong : colour::hairline);
                        g.drawLine (px0, y, px1, y, std::max (0.6f, 0.85f * s));
                        const int tickVal = -juce::roundToInt (span * static_cast<float> (j) / 4.0f);
                        g.setColour (colour::textDim);
                        g.drawText (juce::String (tickVal),
                                    juce::Rectangle<float> (lx (24.0f), y - 7.0f * sy, 33.0f * sx, 14.0f * sy).toNearestInt(),
                                    juce::Justification::centredRight, false);
                    }
                    g.setColour (colour::textDim);
                    g.drawText ("dB", juce::Rectangle<float> (lx (24.0f), ly (437.0f), 33.0f * sx, 13.0f * sy).toNearestInt(),
                                juce::Justification::centredRight, false);

                    // Vertical time grid (-6s .. Now)
                    for (int j = 0; j <= 6; ++j)
                    {
                        const float x = px0 + pw * static_cast<float> (j) / 6.0f;
                        g.setColour (colour::hairline);
                        g.drawLine (x, py0, x, py1, std::max (0.6f, 0.85f * s));
                        const juce::String xl = (j == 6) ? juce::String ("Now") : (juce::String (j - 6) + "s");
                        const auto just = (j == 6) ? juce::Justification::centredRight
                                                   : (j == 0 ? juce::Justification::centredLeft : juce::Justification::centred);
                        const float rx = (j == 6) ? (x - 42.0f * sx) : (j == 0 ? x : (x - 24.0f * sx));
                        g.setColour (colour::textDim);
                        g.drawText (xl, juce::Rectangle<float> (rx, ly (436.0f), 42.0f * sx, 14.0f * sy).toNearestInt(), just, false);
                    }

                    // Plot blue wet GR fill + stroke, and warm gold needle trace (with real gaps for missing samples!)
                    auto valToY = [&] (float grVal) noexcept
                    {
                        const float norm = juce::jlimit (0.0f, 1.0f, -grVal / std::max (8.0f, span));
                        return py1 - ph * norm;
                    };

                    const int count = presenter.historyCount;
                    if (count > 0)
                    {
                        juce::Path rawLine, needleLine;
                        bool rawOpen = false, needleOpen = false;
                        float segStartX = px0, lastRawX = px0;
                        juce::Path fillSeg;
                        bool fillOpen = false;

                        auto flushFill = [&]
                        {
                            if (! fillOpen)
                                return;
                            fillSeg.lineTo (lastRawX, py1);
                            fillSeg.lineTo (segStartX, py1);
                            fillSeg.closeSubPath();
                            juce::ColourGradient fillGrad (sky.withAlpha (isDark ? 0.60f : 0.42f), 0.0f, py0,
                                                           sky.withAlpha (0.12f), 0.0f, py1, false);
                            g.setGradientFill (fillGrad);
                            g.fillPath (fillSeg);
                            fillSeg.clear();
                            fillOpen = false;
                        };

                        for (int i = 0; i < count; ++i)
                        {
                            const auto& smp = presenter.historyAt (i);
                            const int slotOffset = (kOptoHistoryCap - count) + i;
                            const float x = px0 + pw * static_cast<float> (slotOffset) / static_cast<float> (kOptoHistoryCap - 1);

                            if (smp.rawGrDb.has_value())
                            {
                                const float y = valToY (*smp.rawGrDb);
                                if (! rawOpen)
                                {
                                    rawLine.startNewSubPath (x, y);
                                    rawOpen = true;
                                    fillSeg.startNewSubPath (x, y);
                                    segStartX = x;
                                    fillOpen = true;
                                }
                                else
                                {
                                    rawLine.lineTo (x, y);
                                    fillSeg.lineTo (x, y);
                                }
                                lastRawX = x;
                            }
                            else
                            {
                                rawOpen = false;
                                flushFill();
                            }

                            if (smp.needleGrDb.has_value())
                            {
                                const float y = valToY (*smp.needleGrDb);
                                if (! needleOpen) { needleLine.startNewSubPath (x, y); needleOpen = true; }
                                else              { needleLine.lineTo (x, y); }
                            }
                            else
                            {
                                needleOpen = false;
                            }
                        }
                        flushFill();

                        g.setColour (sky);
                        g.strokePath (rawLine, juce::PathStrokeType (std::max (1.1f, 1.6f * s)));
                        g.setColour (gold);
                        g.strokePath (needleLine, juce::PathStrokeType (std::max (1.2f, 1.75f * s)));

                        // Now dot
                        const float dotY = valToY (presenter.bypassed ? 0.0f : presenter.displayedNeedleGrDb);
                        const float dotR = std::max (2.2f, 3.4f * s);
                        g.setColour (gold);
                        g.fillEllipse (px1 - dotR, dotY - dotR, dotR * 2.0f, dotR * 2.0f);
                        g.setColour (colour::canvas);
                        g.drawEllipse (px1 - dotR, dotY - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.7f, 1.0f * s));
                    }
                }
                else
                {
                    // Curve header title & mode/knee/threshold summary
                    const float pr = presenter.paramVal (dsp::opto::peakReductionIndex);
                    const bool lim = presenter.paramVal (dsp::opto::limitIndex) >= 0.5f;
                    const float thresh = dsp::opto::thresholdDb (pr);
                    const float rT = std::fabs (thresh) < 0.05f ? 0.0f : thresh;

                    g.setColour (colour::text);
                    g.setFont (font (std::max (8.5f, (compactMode ? 15.0f : 13.0f) * s), Weight::semibold));
                    g.drawText (compactMode ? "Detector curve" : "Detector level / After reduction",
                                juce::Rectangle<float> (lx (225.0f), ly (328.0f), 270.0f * sx, 24.0f * sy).toNearestInt(),
                                juce::Justification::centredLeft, false);

                    const juce::String summary = juce::String (lim ? "10:1" : "3:1")
                                                 + juce::String::fromUTF8 (" \xc2\xb7 ")
                                                 + juce::String (lim ? "4 dB knee" : "10 dB knee")
                                                 + juce::String::fromUTF8 (" \xc2\xb7 ")
                                                 + juce::String (rT, 1) + " dB threshold";
                    g.setColour (colour::textDim);
                    g.setFont (font (std::max (8.0f, (compactMode ? 14.0f : 12.6f) * s), Weight::regular));
                    g.drawText (summary, juce::Rectangle<float> (lx (510.0f), ly (328.0f), 415.0f * sx, 24.0f * sy).toNearestInt(),
                                juce::Justification::centredRight, false);

                    // Axes (-60..0 dB)
                    g.setFont (monoFont (std::max (7.5f, (compactMode ? 12.5f : 11.0f) * s)));
                    for (int j = 0; j <= 4; ++j)
                    {
                        const float y = py1 - ph * static_cast<float> (j) / 4.0f;
                        g.setColour (colour::hairline);
                        g.drawLine (px0, y, px1, y, std::max (0.6f, 0.85f * s));
                        g.setColour (colour::textDim);
                        g.drawText (juce::String (-60 + 15 * j),
                                    juce::Rectangle<float> (lx (24.0f), y - 7.0f * sy, 33.0f * sx, 14.0f * sy).toNearestInt(),
                                    juce::Justification::centredRight, false);
                    }
                    g.setColour (colour::textDim);
                    g.drawText ("dB", juce::Rectangle<float> (lx (24.0f), ly (437.0f), 33.0f * sx, 13.0f * sy).toNearestInt(),
                                juce::Justification::centredRight, false);

                    for (int j = 0; j <= 6; ++j)
                    {
                        const float x = px0 + pw * static_cast<float> (j) / 6.0f;
                        g.setColour (colour::hairline);
                        g.drawLine (x, py0, x, py1, std::max (0.6f, 0.85f * s));
                        const auto just = (j == 6) ? juce::Justification::centredRight
                                                   : (j == 0 ? juce::Justification::centredLeft : juce::Justification::centred);
                        const float rx = (j == 6) ? (x - 40.0f * sx) : (j == 0 ? x : (x - 20.0f * sx));
                        g.setColour (colour::textDim);
                        g.drawText (juce::String (-60 + 10 * j),
                                    juce::Rectangle<float> (rx, ly (436.0f), 40.0f * sx, 14.0f * sy).toNearestInt(), just, false);
                    }

                    // Dashed vertical threshold guide
                    const float tx = px1 + pw * (thresh / 60.0f);
                    const float dashLen[2] { std::max (2.0f, 3.5f * s), std::max (2.0f, 3.5f * s) };
                    g.setColour (gold);
                    g.drawDashedLine (juce::Line<float> (tx, py0, tx, py1), dashLen, 2, std::max (1.0f, 1.4f * s));

                    // Unity diagonal line (bright solid dry line in bypass!)
                    g.setColour (presenter.bypassed ? colour::text : colour::lineStrong);
                    g.drawLine (px0, py1, px1, py0, std::max (1.1f, (presenter.bypassed ? 1.8f : 1.35f) * s));

                    // Soft-knee static reduction curve: y = x + target(x)
                    juce::Path curve;
                    constexpr int kSteps = 180;
                    for (int j = 0; j <= kSteps; ++j)
                    {
                        const float levelDb = -60.0f + 60.0f * static_cast<float> (j) / static_cast<float> (kSteps);
                        const float outDb = juce::jlimit (-60.0f, 0.0f, levelDb + EffectEditor::optoStaticReductionDb (levelDb, pr, lim));
                        const float cxPos = px0 + pw * static_cast<float> (j) / static_cast<float> (kSteps);
                        const float cyPos = py0 - ph * (outDb / 60.0f);
                        if (j == 0) curve.startNewSubPath (cxPos, cyPos);
                        else        curve.lineTo (cxPos, cyPos);
                    }

                    if (presenter.bypassed)
                    {
                        juce::Path dashed;
                        const float cdash[2] { std::max (3.0f, 5.0f * s), std::max (2.5f, 4.0f * s) };
                        juce::PathStrokeType (std::max (1.4f, 2.0f * s)).createDashedStroke (dashed, curve, cdash, 2);
                        g.setColour (colour::textDim);
                        g.fillPath (dashed);
                    }
                    else
                    {
                        g.setColour (sky);
                        g.strokePath (curve, juce::PathStrokeType (std::max (1.5f, 2.4f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    }
                }
            }

            OptoPresenter& presenter;
            bool compactMode = false;
        };

        explicit OptoPresenter (EffectEditor& ed) : owner (ed)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::optoLeveler);
            for (size_t i = 0; i < specs.size() && i < params.size(); ++i)
                params[i] = specs[i].defaultValue;

            meterPanel = std::make_unique<MeterPanel>();
            modeToggle = std::make_unique<ModeToggle> (*this);
            plotPanel = std::make_unique<PlotPanel> (*this);
            viewTabs = std::make_unique<ViewTabs> (*this);

            owner.addAndMakeVisible (*meterPanel);
            owner.addAndMakeVisible (*modeToggle);
            owner.addAndMakeVisible (*plotPanel);
            owner.addAndMakeVisible (*viewTabs);

            constexpr std::array<std::pair<int, bool>, 6> kDialDefs {{
                { dsp::opto::peakReductionIndex, true  },
                { dsp::opto::gainIndex,          true  },
                { dsp::opto::emphasisIndex,      false },
                { dsp::opto::keyCutIndex,        false },
                { dsp::opto::colourIndex,        false },
                { dsp::opto::mixIndex,           false }
            }};
            for (size_t i = 0; i < kDialDefs.size(); ++i)
            {
                dials[i] = std::make_unique<OptoDial> (*this, kDialDefs[i].first, kDialDefs[i].second);
                owner.addAndMakeVisible (*dials[i]);
            }
        }

        ~OptoPresenter()
        {
            for (auto& d : dials)
                if (d != nullptr) owner.removeChildComponent (d.get());
            if (viewTabs != nullptr)   owner.removeChildComponent (viewTabs.get());
            if (plotPanel != nullptr)  owner.removeChildComponent (plotPanel.get());
            if (modeToggle != nullptr) owner.removeChildComponent (modeToggle.get());
            if (meterPanel != nullptr) owner.removeChildComponent (meterPanel.get());
        }

        [[nodiscard]] float paramVal (int idx) const noexcept
        {
            return (idx >= 0 && idx < 7) ? params[static_cast<size_t> (idx)] : 0.0f;
        }

        [[nodiscard]] bool isSilentState() const noexcept
        {
            if (bypassed)
                return true;
            if (std::fabs (displayedNeedleGrDb) > 0.04f)
                return false;
            for (int i = 0; i < historyCount; ++i)
            {
                const auto& s = historyAt (i);
                if (s.rawGrDb.has_value() && std::fabs (*s.rawGrDb) > 0.04f)
                    return false;
            }
            return true;
        }

        [[nodiscard]] const HistorySample& historyAt (int logicalIndex) const noexcept
        {
            const int start = (historyHead - historyCount + kOptoHistoryCap) % kOptoHistoryCap;
            return history[static_cast<size_t> ((start + logicalIndex) % kOptoHistoryCap)];
        }

        void pushHistory (std::optional<float> rawGr, std::optional<float> needleGr)
        {
            history[static_cast<size_t> (historyHead)] = { rawGr, needleGr };
            historyHead = (historyHead + 1) % kOptoHistoryCap;
            if (historyCount < kOptoHistoryCap)
                ++historyCount;
            updateHistorySpan();
        }

        void clearHistory()
        {
            history.fill ({});
            historyHead = 0;
            historyCount = 0;
            historySpanDb = 8.0f;
            if (plotPanel != nullptr)
                plotPanel->repaint();
        }

        [[nodiscard]] int historyValidCount() const noexcept
        {
            int n = 0;
            for (int i = 0; i < historyCount; ++i)
                if (historyAt (i).rawGrDb.has_value())
                    ++n;
            return n;
        }

        void updateHistorySpan()
        {
            float peakAbs = 0.0f;
            for (int i = 0; i < historyCount; ++i)
            {
                const auto& s = historyAt (i);
                if (s.rawGrDb.has_value())    peakAbs = std::max (peakAbs, std::fabs (*s.rawGrDb));
                if (s.needleGrDb.has_value()) peakAbs = std::max (peakAbs, std::fabs (*s.needleGrDb));
            }
            const float needed = std::max (8.0f, std::ceil ((peakAbs + 1.0e-4f) / 4.0f) * 4.0f);
            if (needed > historySpanDb)
                historySpanDb = needed;
            else if (needed < historySpanDb - 0.1f)
                historySpanDb = needed;
        }

        void beginGesture (int paramIndex, bool begin)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::optoLeveler);
            if (paramIndex < 0 || static_cast<size_t> (paramIndex) >= specs.size())
                return;
            if (begin)
                owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(),
                                            owner.effectId, specs[static_cast<size_t> (paramIndex)].id, begin);
        }

        void setParam (int paramIndex, float value)
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::optoLeveler);
            if (paramIndex < 0 || static_cast<size_t> (paramIndex) >= specs.size())
                return;
            const auto& sp = specs[static_cast<size_t> (paramIndex)];
            const float clamped = juce::jlimit (sp.min, sp.max, std::isfinite (value) ? value : sp.defaultValue);
            params[static_cast<size_t> (paramIndex)] = clamped;
            owner.edit ([id = std::string (sp.id), clamped] (model::Effect& fx) { fx.params[id] = clamped; }, false);
            if (plotPanel != nullptr)
                plotPanel->repaint();
        }

        void setLimitMode (bool lim)
        {
            const float next = lim ? 1.0f : 0.0f;
            if (std::fabs (params[dsp::opto::limitIndex] - next) < 1.0e-4f)
                return;
            beginGesture (dsp::opto::limitIndex, true);
            setParam (dsp::opto::limitIndex, next);
            beginGesture (dsp::opto::limitIndex, false);
            if (modeToggle != nullptr)
                modeToggle->setLimit (lim);
            if (plotPanel != nullptr)
                plotPanel->repaint();
        }

        bool commitValueText (int paramIndex, const juce::String& text)
        {
            const auto parsed = EffectEditor::optoParseParamText (paramIndex, text);
            if (! parsed.has_value())
                return false;
            if (paramIndex == dsp::opto::limitIndex)
            {
                setLimitMode (*parsed >= 0.5f);
                return true;
            }
            beginGesture (paramIndex, true);
            setParam (paramIndex, *parsed);
            beginGesture (paramIndex, false);
            refreshFromModel();
            return true;
        }

        void setViewMode (int m)
        {
            const int next = (m == 1) ? 1 : 0;
            if (viewMode != next)
            {
                viewMode = next;
                if (viewTabs != nullptr) viewTabs->repaint();
                if (plotPanel != nullptr) plotPanel->repaint();
            }
        }

        void refreshFromModel()
        {
            const auto* e = owner.effect();
            const bool prevBypass = bypassed;
            bypassed = (e != nullptr && e->bypassed);
            const auto& specs = dsp::paramSpecs (dsp::EffectType::optoLeveler);
            for (size_t i = 0; i < specs.size() && i < params.size(); ++i)
            {
                float v = specs[i].defaultValue;
                if (e != nullptr)
                    if (const auto it = e->params.find (specs[i].id); it != e->params.end())
                        v = it->second;
                params[i] = juce::jlimit (specs[i].min, specs[i].max, std::isfinite (v) ? v : specs[i].defaultValue);
            }

            if (bypassed && ! prevBypass)
            {
                displayedNeedleGrDb = 0.0f;
                clearHistory();
            }

            const bool compact = lastScale < 0.70f;
            for (auto& d : dials)
            {
                d->bypassed = bypassed;
                d->compactMode = compact;
                if (! d->dragging)
                    d->setValue (params[static_cast<size_t> (d->paramIndex)]);
                d->repaint();
            }
            modeToggle->bypassed = bypassed;
            modeToggle->compactMode = compact;
            modeToggle->setLimit (params[dsp::opto::limitIndex] >= 0.5f);
            meterPanel->setReading (displayedNeedleGrDb, bypassed, isSilentState(), compact);
            viewTabs->compactMode = compact;
            plotPanel->compactMode = compact;
            plotPanel->repaint();
        }

        void onTimerTick()
        {
            if (const int ch = owner.channel(); ch >= 0)
            {
                const auto& specs = dsp::paramSpecs (dsp::EffectType::optoLeveler);
                bool autoChanged = false;
                for (size_t i = 0; i < specs.size() && i < params.size(); ++i)
                {
                    if (const auto v = owner.studio.automatedValue (model::AutomationTarget::effectParam, ch, owner.effectId, specs[i].id))
                    {
                        const float clamped = juce::jlimit (specs[i].min, specs[i].max, std::isfinite (*v) ? *v : specs[i].defaultValue);
                        if (std::fabs (clamped - params[i]) > 1.0e-4f)
                        {
                            params[i] = clamped;
                            autoChanged = true;
                        }
                    }
                }
                if (autoChanged)
                {
                    for (auto& d : dials)
                        if (! d->dragging) d->setValue (params[static_cast<size_t> (d->paramIndex)]);
                    modeToggle->setLimit (params[dsp::opto::limitIndex] >= 0.5f);
                    if (viewMode == 1 && plotPanel != nullptr)
                        plotPanel->repaint();
                }
            }

            if (previewActive)
                return;

            if (! owner.isShowing())
                return;

            const auto* e = owner.effect();
            const bool isByp = (e != nullptr && e->bypassed);
            bypassed = isByp;

            if (isByp)
            {
                displayedNeedleGrDb = 0.0f;
                if (historyValidCount() > 0)
                    clearHistory();
                meterPanel->setReading (0.0f, true, true, lastScale < 0.70f);
                return;
            }

            const auto* fx = owner.studio.player().builtInEffect (owner.effectId);
            if (fx != lastFxPtr)
            {
                lastFxPtr = fx;
                displayedNeedleGrDb = 0.0f;
                clearHistory();
            }

            if (fx != nullptr)
            {
                const float raw = fx->gainReductionDb();
                if (std::isfinite (raw))
                {
                    const float clampedRaw = std::min (0.0f, raw);
                    if (setup::reducedMotionEnabled())
                        displayedNeedleGrDb = clampedRaw;
                    else
                        displayedNeedleGrDb = (clampedRaw < displayedNeedleGrDb)
                                                  ? clampedRaw
                                                  : (displayedNeedleGrDb + (clampedRaw - displayedNeedleGrDb) * 0.2f);
                    if (std::fabs (displayedNeedleGrDb) < 0.01f && std::fabs (clampedRaw) < 0.01f)
                        displayedNeedleGrDb = 0.0f;
                    pushHistory (clampedRaw, displayedNeedleGrDb);
                }
                else
                {
                    pushHistory (std::nullopt, std::nullopt);
                }
            }
            else
            {
                displayedNeedleGrDb = 0.0f;
                pushHistory (std::nullopt, std::nullopt);
            }

            meterPanel->setReading (displayedNeedleGrDb, false, isSilentState(), lastScale < 0.70f);
            if (viewMode == 0 && plotPanel != nullptr)
                plotPanel->repaint();
        }

        void lookAndFeelChanged()
        {
            if (meterPanel != nullptr) meterPanel->invalidateCache();
            for (auto& d : dials)
                if (d != nullptr) d->invalidateCache();
            if (modeToggle != nullptr) modeToggle->repaint();
            if (viewTabs != nullptr) viewTabs->repaint();
            if (plotPanel != nullptr) plotPanel->repaint();
        }

        void layout (juce::Rectangle<int> bounds, float s)
        {
            lastScale = s;
            const bool compact = s < 0.70f;
            const float ox = (static_cast<float> (bounds.getWidth()) - 960.0f * s) * 0.5f;
            const float oy = (static_cast<float> (bounds.getHeight()) - 508.0f * s) * 0.5f;
            auto R = [&] (float x, float y, float w, float h)
            {
                return juce::Rectangle<int> (juce::roundToInt (ox + x * s),
                                             juce::roundToInt (oy + y * s),
                                             std::max (1, juce::roundToInt (w * s)),
                                             std::max (1, juce::roundToInt (h * s)));
            };

            // Center GR instrument (270, 87, 420, 175) & Mode switch (364, 269, 232, 33)
            meterPanel->setBounds (R (270.0f, 87.0f, 420.0f, 175.0f));
            modeToggle->ui = s; modeToggle->compactMode = compact;
            modeToggle->setBounds (R (364.0f, 269.0f, 232.0f, 33.0f));

            // 6 Dials: Peak reduction (184, 178), Gain (776, 178), HF emphasis (66, 141), Key cut (66, 250), Colour (894, 250), Mix (894, 141)
            auto placeDial = [&] (size_t slot, float cx, float cy, bool large)
            {
                auto& d = *dials[slot];
                d.ui = s;
                d.compactMode = compact;
                if (large)
                    d.setBounds (R (cx - 75.0f, cy - 95.0f, 150.0f, 220.0f));
                else
                    d.setBounds (R (cx - 51.0f, cy - 49.0f, 102.0f, 108.0f));
            };
            placeDial (0, 184.0f, 178.0f, true);
            placeDial (1, 776.0f, 178.0f, true);
            placeDial (2,  66.0f, 141.0f, false);
            placeDial (3,  66.0f, 250.0f, false);
            placeDial (4, 894.0f, 250.0f, false);
            placeDial (5, 894.0f, 141.0f, false);

            // Lower History / Curve strip (12, 318, 936, 139) & view tabs (23, 325, 182, 29)
            plotPanel->compactMode = compact;
            plotPanel->setBounds (R (12.0f, 318.0f, 936.0f, 139.0f));
            viewTabs->ui = s; viewTabs->compactMode = compact;
            viewTabs->setBounds (R (23.0f, 325.0f, 182.0f, 29.0f));

            meterPanel->setReading (displayedNeedleGrDb, bypassed, isSilentState(), compact);
        }

        void paint (juce::Graphics& g, juce::Rectangle<int> bounds, float s) const
        {
            const float ox = (static_cast<float> (bounds.getWidth()) - 960.0f * s) * 0.5f;
            const float oy = (static_cast<float> (bounds.getHeight()) - 508.0f * s) * 0.5f;
            auto RF = [&] (float x, float y, float w, float h)
            {
                return juce::Rectangle<float> (ox + x * s, oy + y * s, w * s, h * s);
            };

            // Upper faceplate card (12, 79, 936, 231) with fine vertical rules at x=117 and x=843
            const auto face = RF (12.0f, 79.0f, 936.0f, 231.0f);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (face, 11.0f * s);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (face.reduced (0.5f), 11.0f * s, std::max (0.9f, 1.0f * s));
            g.drawVerticalLine (juce::roundToInt (ox + 117.0f * s), oy + 97.0f * s, oy + 292.0f * s);
            g.drawVerticalLine (juce::roundToInt (ox + 843.0f * s), oy + 97.0f * s, oy + 292.0f * s);
        }

        EffectEditor& owner;
        std::array<float, 7> params {};
        bool bypassed = false;
        int viewMode = 0; // 0 = History, 1 = Curve
        float lastScale = 1.0f;

        float displayedNeedleGrDb = 0.0f;
        float historySpanDb = 8.0f;
        std::array<HistorySample, kOptoHistoryCap> history {};
        int historyHead = 0;
        int historyCount = 0;
        const dsp::Effect* lastFxPtr = nullptr;
        bool previewActive = false;

        std::unique_ptr<MeterPanel> meterPanel;
        std::unique_ptr<ModeToggle> modeToggle;
        std::unique_ptr<PlotPanel> plotPanel;
        std::unique_ptr<ViewTabs> viewTabs;
        std::array<std::unique_ptr<OptoDial>, 6> dials;
    };

    // =========================================================================
    // Isolated Mr Transient Shaper v5.1 Presenter
    // (instantiated ONLY for EffectType::transientShaper)
    // =========================================================================
    namespace
    {
        constexpr int kTsSampleRate = 48000;
        constexpr int kTsTotalSamples = kTsSampleRate * 2; // 2.0 s reference window
        constexpr int kTsBins = 800;                       // 2.5 ms per bin
        constexpr int kTsSamplesPerBin = kTsTotalSamples / kTsBins;

        [[nodiscard]] juce::String tsUtf8Minus()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92");
        }

        [[nodiscard]] juce::String tsUtf8Infinity()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x9E");
        }

        [[nodiscard]] juce::String tsUtf8MiddleDot()
        {
            return juce::String::fromUTF8 ("\xC2\xB7");
        }

        [[nodiscard]] juce::Colour tsPlotSurface() noexcept
        {
            return colour::canvas;
        }

        [[nodiscard]] juce::Colour tsHairline() noexcept
        {
            return colour::raised.interpolatedWith (colour::text, 0.19f);
        }

        [[nodiscard]] juce::Colour tsStrokeLine() noexcept
        {
            return colour::raised.interpolatedWith (colour::text, 0.27f);
        }

        [[nodiscard]] juce::Colour tsReadableAccent() noexcept
        {
            return colour::accent.interpolatedWith (colour::text, currentLook().dark ? 0.20f : 0.45f);
        }

        [[nodiscard]] juce::Colour tsAttackColour (bool bypassed) noexcept
        {
            if (bypassed)
                return colour::textDim;
            const auto base = colour::band4.interpolatedWith (colour::band5, 0.55f);
            return currentLook().dark ? base.brighter (0.08f) : base.darker (0.22f);
        }

        [[nodiscard]] juce::Colour tsSustainColour (bool bypassed) noexcept
        {
            if (bypassed)
                return colour::textDim;
            const auto base = colour::band6.interpolatedWith (colour::warning, 0.38f);
            return currentLook().dark ? base.brighter (0.08f) : base.darker (0.14f);
        }

        [[nodiscard]] juce::Colour tsOutputColour (bool bypassed) noexcept
        {
            if (bypassed)
                return colour::textDim;
            const auto base = colour::band3.interpolatedWith (colour::band4, 0.48f);
            return currentLook().dark ? base.brighter (0.22f) : base.darker (0.20f);
        }

        [[nodiscard]] juce::Colour tsMixColour (bool bypassed) noexcept
        {
            if (bypassed)
                return colour::textDim;
            return colour::text.interpolatedWith (colour::band3, currentLook().dark ? 0.18f : 0.34f);
        }

        [[nodiscard]] juce::Colour tsWaveformColour() noexcept
        {
            return currentLook().dark
                ? colour::band4.interpolatedWith (colour::text, 0.24f)
                : colour::band4.darker (0.18f);
        }

        [[nodiscard]] juce::Colour tsWetGainColour() noexcept
        {
            const auto base = colour::warning.interpolatedWith (colour::danger, 0.45f);
            return currentLook().dark ? base.brighter (0.04f) : base.darker (0.10f);
        }

        [[nodiscard]] double tsOnePoleCoef (double ms) noexcept
        {
            return 1.0 - std::exp (-1.0 / std::max (1.0, static_cast<double> (kTsSampleRate) * ms * 0.001));
        }

        struct TsAnalysedClip
        {
            std::vector<float> audio;
            std::vector<float> atkGap;
            std::vector<float> susGap;
        };

        [[nodiscard]] const TsAnalysedClip& getTsReferenceClip (int sourceIndex)
        {
            static std::array<TsAnalysedClip, 3> cache;
            static std::array<bool, 3> ready { false, false, false };
            const int idx = std::clamp (sourceIndex, 0, 2);
            if (ready[static_cast<size_t> (idx)])
                return cache[static_cast<size_t> (idx)];

            auto& out = cache[static_cast<size_t> (idx)];
            out.audio.assign (static_cast<size_t> (kTsTotalSamples), 0.0f);
            out.atkGap.assign (static_cast<size_t> (kTsTotalSamples), 0.0f);
            out.susGap.assign (static_cast<size_t> (kTsTotalSamples), 0.0f);

            std::uint32_t seed = 857342u;
            auto noise = [&seed]() noexcept -> double
            {
                seed = seed * 1664525u + 1013904223u;
                return static_cast<double> (seed) / 2147483648.0 - 1.0;
            };

            auto addHit = [&] (double tSec, int kind, double g)
            {
                const int from = static_cast<int> (std::llround (tSec * static_cast<double> (kTsSampleRate)));
                if (from < 0 || from >= kTsTotalSamples)
                    return;
                const double durSec = (kind == 0) ? 0.36 : (kind == 1 ? 0.46 : 0.12);
                const int len = std::min (kTsTotalSamples - from,
                                          static_cast<int> (std::llround (durSec * static_cast<double> (kTsSampleRate))));
                double lp = 0.0, last = 0.0;
                constexpr double tau = 2.0 * std::numbers::pi;
                for (int k = 0; k < len; ++k)
                {
                    const double u = static_cast<double> (k) / static_cast<double> (kTsSampleRate);
                    const double r = noise();
                    const double z = r - last;
                    last = r;
                    lp += 0.48 * (r - lp);
                    double sample = 0.0;
                    if (kind == 0)
                        sample = std::sin (tau * (49.0 * u + 2.9 * (1.0 - std::exp (-u * 52.0)))) * std::exp (-u * 11.0)
                                 + 0.42 * z * std::exp (-u * 600.0);
                    else if (kind == 1)
                        sample = (0.42 * std::sin (tau * 193.0 * u) + 0.22 * std::sin (tau * 329.0 * u)) * std::exp (-u * 19.0)
                                 + 0.75 * (lp + 0.3 * z) * std::exp (-u * 12.0);
                    else
                        sample = 0.72 * z * std::exp (-u * 49.0);
                    const double env = std::min ({ 1.0, static_cast<double> (k) / 26.0, static_cast<double> (len - k) / 390.0 });
                    out.audio[static_cast<size_t> (from + k)] += static_cast<float> (g * sample * env);
                }
            };

            if (idx == 0)
            {
                const std::array<std::pair<double, double>, 6> kicks { {
                    { 0.031, 0.87 }, { 0.389, 0.54 }, { 0.897, 0.65 },
                    { 1.031, 0.92 }, { 1.388, 0.49 }, { 1.802, 0.55 }
                } };
                for (const auto& [t, g] : kicks) addHit (t, 0, g);
                const std::array<std::pair<double, double>, 4> snares { {
                    { 0.534, 1.05 }, { 0.783, 0.26 }, { 1.296, 0.22 }, { 1.534, 0.99 }
                } };
                for (const auto& [t, g] : snares) addHit (t, 1, g);
                for (int j = 0; j < 8; ++j)
                    addHit (0.039 + 0.25 * static_cast<double> (j), 2, (j % 2 != 0) ? 0.32 : 0.19);
            }
            else if (idx == 1)
            {
                addHit (0.04, 1, 1.0);
            }

            float pk = 0.0f;
            for (float v : out.audio)
                pk = std::max (pk, std::fabs (v));
            if (pk > 0.0f)
            {
                const float scale = 0.40f / pk;
                for (float& v : out.audio)
                    v *= scale;
            }

            const double quick = tsOnePoleCoef (0.3);
            const double mid   = tsOnePoleCoef (60.0);
            const double rise  = tsOnePoleCoef (25.0);
            const double fall  = tsOnePoleCoef (400.0);
            double f = 0.0, s = 0.0, h = 0.0;
            for (int j = 0; j < kTsTotalSamples; ++j)
            {
                const double x = std::fabs (static_cast<double> (out.audio[static_cast<size_t> (j)]));
                f += (x - f) * (x > f ? quick : mid);
                s += (x - s) * (x > s ? rise : mid);
                h += (x - h) * (x > h ? quick : fall);
                if (f > 1.0e-5)
                {
                    out.atkGap[static_cast<size_t> (j)] = static_cast<float> (1.5 * std::max (0.0, 20.0 * std::log10 (f / std::max (s, 1.0e-6))));
                    out.susGap[static_cast<size_t> (j)] = static_cast<float> (std::clamp (20.0 * std::log10 (h / f), 0.0, 24.0));
                }
            }

            ready[static_cast<size_t> (idx)] = true;
            return out;
        }

        [[nodiscard]] bool parseTransientNumeric (const juce::String& raw, const char* paramId, double& outStored)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (tsUtf8Minus(), "-");
            s = s.replace ("db", "").replace ("%", "").replace ("+", "").trim();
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

            const std::string_view id (paramId != nullptr ? paramId : "");
            if (id == "output")
                outStored = val;
            else
                outStored = val * 0.01; // Convert percentage (-100..+100 or 0..100) to stored (-1..+1 or 0..1) exactly once
            return true;
        }
    }

    struct EffectEditor::TransientShaperPresenter final
    {
        struct ParamBinding
        {
            const char* id = "";
            int specIndex = -1;
            int cellIndex = -1;
            float cx = 0.0f;
            float cy = 0.0f;
            float arcRadius = 39.0f;
            bool dominant = false;
            bool bipolar = true;
        };

        struct KnobLnf final : public juce::LookAndFeel_V4
        {
            explicit KnobLnf (TransientShaperPresenter& p) : presenter (p) {}

            void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                   float startAngle, float endAngle, juce::Slider& s) override
            {
                const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
                const float side = std::min (bounds.getWidth(), bounds.getHeight());
                const int slot = static_cast<int> (s.getProperties().getWithDefault ("tsVisualSlot", 0));
                const auto& bind = presenter.bindings[static_cast<size_t> (std::clamp (slot, 0, 3))];
                const float arcRatio = static_cast<float> (s.getProperties().getWithDefault ("tsArcRatio", bind.dominant ? (52.0 / 136.0) : (39.0 / 108.0)));
                const float arcR = side * arcRatio;
                const float scale = arcR / bind.arcRadius;
                const auto centre = bounds.getCentre();
                const float angle = startAngle + pos * (endAngle - startAngle);
                const float zeroAngle = bind.bipolar ? (0.5f * (startAngle + endAngle)) : startAngle;
                const auto activeCol = presenter.semanticColourForSlot (slot);
                const bool compact = (presenter.owner.currentScale() < 0.70f);

                const auto& lk = currentLook();
                const juce::Colour plotCol  = tsPlotSurface();
                const juce::Colour panelCol = colour::raised;
                const juce::Colour dialCol  = colour::controlHover;
                const juce::Colour shadeCol = colour::canvas.darker (lk.dark ? 0.45f : 0.16f);
                const juce::Colour trackCol = panelCol.interpolatedWith (colour::text, 0.24f);
                const juce::Colour minorCol = tsStrokeLine();
                const juce::Colour majorCol = colour::textDim;

                // 1. Cast drop shadow + dark outer well
                {
                    const float shR = (bind.arcRadius + 9.0f) * scale;
                    const auto shC = centre.translated (0.0f, 5.0f * scale);
                    juce::ColourGradient shGrad (shadeCol.withAlpha (lk.dark ? 0.86f : 0.24f), shC.x, shC.y,
                                                 shadeCol.withAlpha (0.0f), shC.x + shR, shC.y, true);
                    shGrad.addColour (0.50, shadeCol.withAlpha (lk.dark ? 0.55f : 0.14f));
                    g.setGradientFill (shGrad);
                    g.fillEllipse (juce::Rectangle<float> (shR * 2.0f, shR * 2.0f).withCentre (shC));

                    const float wellR = (bind.arcRadius + 2.0f) * scale;
                    g.setColour (plotCol);
                    g.fillEllipse (juce::Rectangle<float> (wellR * 2.0f, wellR * 2.0f).withCentre (centre));
                    g.setColour (shadeCol.withAlpha (0.85f));
                    g.drawEllipse (juce::Rectangle<float> (wellR * 2.0f, wellR * 2.0f).withCentre (centre), std::max (0.6f, 0.9f * scale));
                }

                // 2. Perimeter radial ticks (60 for Attack/Sustain, 32 for Output/Mix; highlighted along active sweep)
                {
                    const int tickCount = bind.dominant ? 60 : 32;
                    const int majorEvery = bind.dominant ? 5 : 4;
                    const float loA = std::min (zeroAngle, angle);
                    const float hiA = std::max (zeroAngle, angle);
                    const bool hasSweep = std::abs (angle - zeroAngle) > 0.008f;
                    const float totalRad = std::max (0.001f, endAngle - startAngle);
                    for (int k = 0; k <= tickCount; ++k)
                    {
                        const bool major = (k % majorEvery == 0);
                        if (compact && ! major && (k % 2 != 0))
                            continue;
                        const float frac = static_cast<float> (k) / static_cast<float> (tickCount);
                        const float ta = startAngle + frac * totalRad;
                        const bool hi = hasSweep && (ta >= loA - 0.004f) && (ta <= hiA + 0.004f);
                        const float progress = hi ? std::clamp (1.0f - std::abs (ta - angle) / totalRad, 0.0f, 1.0f) : 0.0f;
                        const float degFromZero = std::abs (juce::radiansToDegrees (ta - zeroAngle));
                        const float degFromPtr  = std::abs (juce::radiansToDegrees (ta - angle));
                        const float extra = (hi && bind.dominant && degFromZero > 8.0f)
                            ? std::max (0.0f, 6.0f - 1.5f * degFromPtr / 4.6f)
                            : 0.0f;
                        const float rIn  = arcR + 5.0f * scale;
                        const float rOut = arcR + ((major ? 12.0f : 8.0f) + extra) * scale;
                        const juce::Colour tCol = hi
                            ? panelCol.interpolatedWith (activeCol, 0.60f + progress * 0.40f)
                            : (major ? majorCol : minorCol);
                        g.setColour (tCol);
                        g.drawLine ({ centre.getPointOnCircumference (rIn, ta),
                                      centre.getPointOnCircumference (rOut, ta) },
                                    std::max (0.75f, (major ? 1.9f : 1.25f) * scale));
                    }
                }

                // 3. Track arc, active value arc, and bipolar center zero mark
                {
                    const float trackW = std::max (1.8f, (bind.dominant ? 4.0f : 3.6f) * scale);
                    const float valW   = std::max (2.0f, (bind.dominant ? 4.6f : 4.0f) * scale);
                    juce::Path track;
                    track.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
                    g.setColour (trackCol);
                    g.strokePath (track, juce::PathStrokeType (trackW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

                    if (std::abs (angle - zeroAngle) > 0.008f)
                    {
                        juce::Path valArc;
                        valArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f,
                                              std::min (zeroAngle, angle), std::max (zeroAngle, angle), true);
                        g.setColour (activeCol);
                        g.strokePath (valArc, juce::PathStrokeType (valW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    }

                    if (bind.bipolar)
                    {
                        g.setColour (activeCol);
                        g.drawLine ({ centre.getPointOnCircumference (arcR + 5.0f * scale, zeroAngle),
                                      centre.getPointOnCircumference (arcR + 13.0f * scale, zeroAngle) },
                                    std::max (1.2f, 2.1f * scale));
                    }
                }

                // 4. Outer metallic bevel, dark cap, subtle concentric lathe grooves, and recessed value well
                {
                    const float brassR = arcR * 0.935f;
                    juce::ColourGradient brassGrad (dialCol.interpolatedWith (colour::text, 0.52f), centre.x, centre.y - brassR,
                                                    colour::text.interpolatedWith (dialCol, 0.65f), centre.x, centre.y + brassR, false);
                    brassGrad.addColour (0.33, dialCol);
                    brassGrad.addColour (0.67, shadeCol);
                    g.setGradientFill (brassGrad);
                    g.fillEllipse (juce::Rectangle<float> (brassR * 2.0f, brassR * 2.0f).withCentre (centre));

                    const float capR = arcR * 0.894f;
                    juce::ColourGradient capGrad (dialCol.interpolatedWith (colour::text, lk.dark ? 0.14f : 0.25f),
                                                  centre.x - capR * 0.08f, centre.y - capR * 0.44f,
                                                  plotCol,
                                                  centre.x + capR * 0.65f, centre.y + capR * 0.72f, true);
                    capGrad.addColour (0.50, dialCol.interpolatedWith (plotCol, 0.55f));
                    g.setGradientFill (capGrad);
                    g.fillEllipse (juce::Rectangle<float> (capR * 2.0f, capR * 2.0f).withCentre (centre));
                    g.setColour (shadeCol);
                    g.drawEllipse (juce::Rectangle<float> (capR * 2.0f, capR * 2.0f).withCentre (centre), std::max (0.8f, 1.4f * scale));

                    if (! compact)
                    {
                        g.setColour (plotCol.interpolatedWith (colour::text, 0.16f));
                        for (int k = 0; k < 5; ++k)
                        {
                            const float gr = arcR * (0.72f + 0.034f * static_cast<float> (k));
                            g.drawEllipse (juce::Rectangle<float> (gr * 2.0f, gr * 2.0f).withCentre (centre), std::max (0.3f, 0.35f * scale));
                        }
                    }

                    const float wellInnerR = arcR * 0.70f;
                    g.setColour (plotCol.interpolatedWith (panelCol, 0.46f));
                    g.fillEllipse (juce::Rectangle<float> (wellInnerR * 2.0f, wellInnerR * 2.0f).withCentre (centre));
                    g.setColour (plotCol.interpolatedWith (activeCol, 0.26f));
                    g.drawEllipse (juce::Rectangle<float> (wellInnerR * 2.0f, wellInnerR * 2.0f).withCentre (centre), std::max (0.7f, 1.0f * scale));
                }

                // 5. Pointer notch + glowing arc endpoint dot
                {
                    const auto p0 = centre.getPointOnCircumference (arcR * 0.76f, angle);
                    const auto p1 = centre.getPointOnCircumference (arcR * 0.91f, angle);
                    g.setColour (activeCol);
                    g.drawLine ({ p0, p1 }, std::max (1.6f, 3.2f * scale));

                    const auto dotPt = centre.getPointOnCircumference (arcR, angle);
                    const float glowR = (bind.dominant ? 9.0f : 7.0f) * scale;
                    g.setColour (activeCol.withAlpha (0.16f));
                    g.fillEllipse (juce::Rectangle<float> (glowR * 2.0f, glowR * 2.0f).withCentre (dotPt));

                    const float dotR = std::max (2.0f, (bind.dominant ? 4.3f : 3.6f) * scale);
                    g.setColour (activeCol);
                    g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt));
                    g.setColour (plotCol);
                    g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt), std::max (0.8f, 1.4f * scale));
                }

                // 6. Signed value in dial center
                {
                    const double val = s.getValue();
                    const auto formatted = EffectEditor::formatTransientParamValue (bind.id, val);
                    const float wellDiam = arcR * 1.26f;
                    if (std::string_view (bind.id) == "output")
                    {
                        const auto numPart = formatted.upToFirstOccurrenceOf (" ", false, false);
                        const float numH = std::clamp ((compact ? 17.5f : 16.5f) * scale, 8.5f, 36.0f);
                        g.setColour (activeCol);
                        g.setFont (monoFont (numH));
                        g.drawFittedText (numPart,
                                          juce::Rectangle<float> (centre.x - wellDiam * 0.5f, centre.y - 14.0f * scale, wellDiam, 19.0f * scale).toNearestInt(),
                                          juce::Justification::centred, 1, 0.70f);
                        const float unitH = std::clamp ((compact ? 13.0f : 11.6f) * scale, 7.0f, 24.0f);
                        g.setColour (colour::textDim);
                        g.setFont (font (unitH, Weight::semibold));
                        g.drawFittedText ("dB",
                                          juce::Rectangle<float> (centre.x - wellDiam * 0.5f, centre.y + 4.0f * scale, wellDiam, 15.0f * scale).toNearestInt(),
                                          juce::Justification::centred, 1, 0.80f);
                    }
                    else
                    {
                        const float baseSz = bind.dominant ? (compact ? 22.5f : 21.0f) : (compact ? 17.5f : 16.0f);
                        const float txtH = std::clamp (baseSz * scale, 8.5f, 44.0f);
                        g.setColour (activeCol);
                        g.setFont (monoFont (txtH));
                        g.drawFittedText (formatted,
                                          juce::Rectangle<float> (centre.x - wellDiam * 0.5f, centre.y - wellDiam * 0.35f, wellDiam, wellDiam * 0.70f).toNearestInt(),
                                          juce::Justification::centred, 1, 0.68f);
                    }
                }

                // 7. Keyboard focus ring
                if (s.hasKeyboardFocus (false))
                {
                    const float focusR = arcR + 13.5f * scale;
                    g.setColour (colour::accent);
                    g.drawEllipse (juce::Rectangle<float> (focusR * 2.0f, focusR * 2.0f).withCentre (centre), std::max (1.4f, 1.9f * scale));
                }
            }

            TransientShaperPresenter& presenter;
        };

        struct KnobInputGuard final : public juce::KeyListener, public juce::MouseListener
        {
            KnobInputGuard (TransientShaperPresenter& p, int visualSlot)
                : presenter (p), slot (visualSlot) {}

            bool keyPressed (const juce::KeyPress& k, juce::Component*) override
            {
                if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
                {
                    presenter.openInlineEditor (slot);
                    return true;
                }
                if (k == juce::KeyPress::pageUpKey || k == juce::KeyPress::pageDownKey)
                {
                    const int dir = (k == juce::KeyPress::pageUpKey) ? 10 : -10;
                    presenter.stepParamByKey (slot, dir, k.getModifiers().isShiftDown());
                    return true;
                }
                if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey
                    || k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
                {
                    const int dir = (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey) ? 1 : -1;
                    presenter.stepParamByKey (slot, dir, k.getModifiers().isShiftDown());
                    return true;
                }
                if (k == juce::KeyPress::homeKey || k == juce::KeyPress::endKey)
                {
                    presenter.setParamBoundary (slot, k == juce::KeyPress::endKey);
                    return true;
                }
                if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)
                {
                    presenter.resetParamToDefault (slot);
                    return true;
                }
                return false;
            }

            void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
            {
                if (e.eventComponent == nullptr || ! e.eventComponent->hasKeyboardFocus (false))
                    return; // Respect focus before wheel editing
                if (std::abs (w.deltaY) < 1.0e-4f)
                    return;
                const int dir = w.deltaY > 0.0f ? 1 : -1;
                presenter.stepParamByKey (slot, dir, e.mods.isShiftDown());
            }

            TransientShaperPresenter& presenter;
            int slot = 0;
        };

        struct ViewTabButton final : public juce::Component, public juce::SettableTooltipClient
        {
            ViewTabButton (TransientShaperPresenter& p, int idx, juce::String lbl, juce::String tip)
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
                const float s = presenter.owner.currentScale();
                const float rad = std::clamp (5.0f * s, 2.5f, 9.0f);
                const bool active = (presenter.viewMode == modeIndex);
                const bool focused = hasKeyboardFocus (false);

                if (active)
                {
                    g.setColour (colour::control);
                    g.fillRoundedRectangle (r, rad);
                    g.setColour (focused ? colour::accent : colour::lineStrong);
                    g.drawRoundedRectangle (r.reduced (0.5f), rad, focused ? 1.5f : 1.0f);
                }
                else if (hovered || focused)
                {
                    g.setColour (hovered ? colour::controlHover.withAlpha (0.45f) : colour::control.withAlpha (0.25f));
                    g.fillRoundedRectangle (r, rad);
                    if (focused)
                    {
                        g.setColour (colour::accent);
                        g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.5f);
                    }
                }

                const bool compact = (s < 0.70f);
                g.setColour (active ? tsReadableAccent() : colour::textDim);
                g.setFont (font (std::clamp ((compact ? 15.5f : 13.5f) * s, 8.0f, 24.0f), Weight::semibold));
                g.drawFittedText (label, getLocalBounds().reduced (std::max (2, juce::roundToInt (4.0f * s)), 0),
                                  juce::Justification::centred, 1, 0.75f);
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
                if (k == juce::KeyPress::leftKey || k == juce::KeyPress::rightKey)
                {
                    presenter.setViewMode (1 - modeIndex);
                    return true;
                }
                return false;
            }

            TransientShaperPresenter& presenter;
            int modeIndex = 0;
            juce::String label;
            bool hovered = false;
        };

        struct LabelEditButton final : public juce::Component, public juce::SettableTooltipClient
        {
            LabelEditButton (TransientShaperPresenter& p, int visualSlot, juce::String name)
                : presenter (p), slot (visualSlot), title (std::move (name))
            {
                setWantsKeyboardFocus (true);
                setTitle ("Edit " + title);
                setTooltip ("Click or press Enter to type an exact " + title + " value (Escape cancels, Delete resets)");
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
            }

            void paint (juce::Graphics& g) override
            {
                if (inlineEditor != nullptr && inlineEditor->isVisible())
                    return;
                const auto r = getLocalBounds().toFloat();
                const float s = presenter.owner.currentScale();
                const bool compact = (s < 0.70f);
                const bool focused = hasKeyboardFocus (false);
                if (hovered || focused)
                {
                    const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);
                    g.setColour (colour::controlHover.withAlpha (0.45f));
                    g.fillRoundedRectangle (r.reduced (2.0f, 1.0f), rad);
                    if (focused)
                    {
                        g.setColour (colour::accent);
                        g.drawRoundedRectangle (r.reduced (2.0f, 1.0f), rad, 1.4f);
                    }
                }
                const bool dominant = presenter.bindings[static_cast<size_t> (slot)].dominant;
                const float sz = dominant ? (compact ? 17.5f : 16.0f) : (compact ? 15.5f : 14.5f);
                g.setColour (presenter.semanticColourForSlot (slot));
                g.setFont (font (std::clamp (sz * s, 8.5f, 28.0f), Weight::semibold));
                g.drawFittedText (title, getLocalBounds().reduced (2, 0), juce::Justification::centred, 1, 0.75f);
            }

            void resized() override
            {
                if (inlineEditor != nullptr)
                    inlineEditor->setBounds (getLocalBounds().reduced (4, 1));
            }

            void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
            void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
            void focusGained (FocusChangeType) override { repaint(); }
            void focusLost (FocusChangeType) override { repaint(); }
            void mouseDown (const juce::MouseEvent&) override { beginEditing(); }

            bool keyPressed (const juce::KeyPress& k) override
            {
                if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
                {
                    beginEditing();
                    return true;
                }
                if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)
                {
                    presenter.resetParamToDefault (slot);
                    return true;
                }
                return false;
            }

            void beginEditing()
            {
                if (inlineEditor == nullptr)
                {
                    inlineEditor = std::make_unique<juce::TextEditor>();
                    inlineEditor->setJustification (juce::Justification::centred);
                    inlineEditor->setSelectAllWhenFocused (true);
                    inlineEditor->onReturnKey = [this]
                    {
                        const auto txt = inlineEditor->getText();
                        finishEditing (true, txt);
                    };
                    inlineEditor->onEscapeKey = [this] { finishEditing (false, {}); };
                    inlineEditor->onFocusLost = [this]
                    {
                        if (inlineEditor != nullptr && inlineEditor->isVisible())
                            finishEditing (true, inlineEditor->getText());
                    };
                    addAndMakeVisible (*inlineEditor);
                }
                const float s = presenter.owner.currentScale();
                inlineEditor->setFont (monoFont (std::clamp (13.0f * s, 9.0f, 18.0f)));
                inlineEditor->setColour (juce::TextEditor::backgroundColourId, tsPlotSurface());
                inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
                inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
                inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
                inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
                const auto& bind = presenter.bindings[static_cast<size_t> (slot)];
                inlineEditor->setText (EffectEditor::formatTransientParamValue (bind.id, presenter.paramValueForSlot (slot)), false);
                inlineEditor->setBounds (getLocalBounds().reduced (4, 1));
                inlineEditor->setVisible (true);
                inlineEditor->grabKeyboardFocus();
                inlineEditor->selectAll();
                repaint();
            }

            void finishEditing (bool commit, const juce::String& txt)
            {
                if (inlineEditor != nullptr)
                    inlineEditor->setVisible (false);
                if (commit)
                {
                    const auto& bind = presenter.bindings[static_cast<size_t> (slot)];
                    (void) presenter.commitValueText (bind.id, txt);
                }
                repaint();
            }

            TransientShaperPresenter& presenter;
            int slot = 0;
            juce::String title;
            bool hovered = false;
            std::unique_ptr<juce::TextEditor> inlineEditor;
        };

        struct TransientGraph final : public juce::Component, public juce::SettableTooltipClient
        {
            explicit TransientGraph (TransientShaperPresenter& p) : presenter (p)
            {
                setWantsKeyboardFocus (false);
                setTooltip ("Hover over the chart to inspect a 2.5 ms slice");
            }

            [[nodiscard]] juce::Rectangle<float> chartRect() const noexcept
            {
                // Plot well is (23, 123, 914, 141); chart data is (67..892, 130..242) -> local (44..869, 7..119)
                const float sx = static_cast<float> (getWidth()) / 914.0f;
                const float sy = static_cast<float> (getHeight()) / 141.0f;
                return { 44.0f * sx, 7.0f * sy, 825.0f * sx, 112.0f * sy };
            }

            void invalidatePaths() noexcept
            {
                pathsValid = false;
            }

            void rebuildPathsIfNeeded (const TransientModelResult& data, juce::Rectangle<float> chart)
            {
                if (pathsValid && cachedGen == presenter.dataGeneration
                    && cachedW == getWidth() && cachedH == getHeight())
                    return;

                wavePath.clear();
                gainPath.clear();
                envInPath.clear();
                envOutPath.clear();
                envOutFillPath.clear();
                clipTopX.clear();
                clipBotX.clear();

                const int n = static_cast<int> (data.bins.size());
                if (data.valid && n >= 2)
                {
                    const float x0 = chart.getX();
                    const float w  = chart.getWidth();
                    const float yTop = chart.getY();
                    const float yBot = chart.getBottom();
                    const float yMid = chart.getCentreY();
                    const float halfH = chart.getHeight() * 0.5f;
                    const float fullH = chart.getHeight();

                    auto xAt = [x0, w, n] (int k) noexcept -> float
                    {
                        return x0 + w * static_cast<float> (k) / static_cast<float> (n - 1);
                    };
                    auto ampY = [yMid, halfH] (float v) noexcept -> float
                    {
                        return yMid - halfH * std::clamp (v, -1.0f, 1.0f);
                    };
                    auto gainY = [yMid, halfH] (float db) noexcept -> float
                    {
                        return yMid - halfH * std::clamp (db / 18.0f, -1.0f, 1.0f);
                    };
                    auto envY = [yBot, fullH] (float v) noexcept -> float
                    {
                        return yBot - fullH * std::clamp (v, 0.0f, 1.0f);
                    };

                    // Signed min/max waveform polygon
                    wavePath.preallocateSpace (n * 6 + 4);
                    wavePath.startNewSubPath (xAt (0), ampY (data.bins[0].high));
                    for (int k = 1; k < n; ++k)
                        wavePath.lineTo (xAt (k), ampY (data.bins[static_cast<size_t> (k)].high));
                    for (int k = n - 1; k >= 0; --k)
                        wavePath.lineTo (xAt (k), ampY (data.bins[static_cast<size_t> (k)].low));
                    wavePath.closeSubPath();

                    // Wet shaping gain curve
                    gainPath.preallocateSpace (n * 3);
                    gainPath.startNewSubPath (xAt (0), gainY (data.bins[0].wetGainDb));
                    for (int k = 1; k < n; ++k)
                        gainPath.lineTo (xAt (k), gainY (data.bins[static_cast<size_t> (k)].wetGainDb));

                    // Input & output linear magnitude envelopes
                    envInPath.preallocateSpace (n * 3);
                    envOutPath.preallocateSpace (n * 3);
                    envInPath.startNewSubPath (xAt (0), envY (data.bins[0].envIn));
                    envOutPath.startNewSubPath (xAt (0), envY (data.bins[0].envOut));
                    for (int k = 1; k < n; ++k)
                    {
                        const float px = xAt (k);
                        envInPath.lineTo (px, envY (data.bins[static_cast<size_t> (k)].envIn));
                        envOutPath.lineTo (px, envY (data.bins[static_cast<size_t> (k)].envOut));
                    }

                    envOutFillPath = envOutPath;
                    envOutFillPath.lineTo (xAt (n - 1), yBot);
                    envOutFillPath.lineTo (xAt (0), yBot);
                    envOutFillPath.closeSubPath();

                    if (data.peakLinear > 1.0f)
                    {
                        for (int k = 0; k < n; ++k)
                        {
                            const auto& b = data.bins[static_cast<size_t> (k)];
                            const float px = xAt (k);
                            if (b.high > 1.0f)
                                clipTopX.push_back (px);
                            if (b.low < -1.0f)
                                clipBotX.push_back (px);
                        }
                    }
                    juce::ignoreUnused (yTop);
                }

                cachedGen = presenter.dataGeneration;
                cachedW = getWidth();
                cachedH = getHeight();
                pathsValid = true;
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat();
                const float sx = r.getWidth() / 914.0f;
                const float sy = r.getHeight() / 141.0f;
                const float s = std::min (sx, sy);
                const bool compact = (presenter.owner.currentScale() < 0.70f);
                const float rad = std::clamp (7.0f * s, 3.5f, 12.0f);

                const auto plotCol = tsPlotSurface();
                const auto hairCol = tsHairline();
                g.setColour (plotCol);
                g.fillRoundedRectangle (r, rad);
                g.setColour (hairCol);
                g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.0f);

                const auto chart = chartRect();
                const auto& data = presenter.currentData();
                rebuildPathsIfNeeded (data, chart);

                const bool envView = (presenter.viewMode == 1);
                const float axisFontSz = std::clamp ((compact ? 12.8f : 11.4f) * s, 6.5f, 20.0f);
                const auto axisFont = monoFont (axisFontSz);
                const auto minorGrid = plotCol.interpolatedWith (colour::text, 0.058f);
                const auto majorGrid = plotCol.interpolatedWith (colour::text, 0.14f);
                const auto horizGrid = plotCol.interpolatedWith (colour::text, 0.125f);
                const auto zeroGrid  = plotCol.interpolatedWith (colour::text, 0.40f);

                // 1. Vertical time grid (16 intervals = 0.125s minor, 0.25s major labeled 0.00s..2.00s)
                g.setFont (axisFont);
                for (int k = 0; k <= 16; ++k)
                {
                    const float x = chart.getX() + chart.getWidth() * static_cast<float> (k) / 16.0f;
                    g.setColour ((k % 2 != 0) ? minorGrid : majorGrid);
                    g.drawLine (x, chart.getY(), x, chart.getBottom(), std::max (0.65f, 0.85f * s));
                    if (k % 2 == 0)
                    {
                        const juce::String lbl = juce::String (static_cast<double> (k) / 8.0, 2) + "s";
                        g.setColour (colour::textDim);
                        const float lblW = 46.0f * sx;
                        const float lblY = chart.getBottom() + 2.0f * sy;
                        const float lblH = std::max (8.0f, r.getBottom() - lblY - 1.0f);
                        if (k == 0)
                            g.drawFittedText (lbl, juce::Rectangle<float> (x, lblY, lblW, lblH).toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
                        else if (k == 16)
                            g.drawFittedText (lbl, juce::Rectangle<float> (x - lblW, lblY, lblW, lblH).toNearestInt(), juce::Justification::centredRight, 1, 0.72f);
                        else
                            g.drawFittedText (lbl, juce::Rectangle<float> (x - lblW * 0.5f, lblY, lblW, lblH).toNearestInt(), juce::Justification::centred, 1, 0.72f);
                    }
                }

                // 2. Horizontal grid + left/right axes
                const std::array<juce::String, 5> waveLeftLbls  { "+1", "+.5", "0", tsUtf8Minus() + ".5", tsUtf8Minus() + "1" };
                const std::array<juce::String, 5> waveRightLbls { "+18", "+9", "0", tsUtf8Minus() + "9", tsUtf8Minus() + "18" };
                const std::array<juce::String, 5> envLeftLbls   { "1", "0.75", "0.5", "0.25", "0" };

                for (int j = 0; j <= 4; ++j)
                {
                    const float y = chart.getY() + chart.getHeight() * static_cast<float> (j) / 4.0f;
                    g.setColour ((j == 2 && ! envView) ? zeroGrid : horizGrid);
                    g.drawLine (chart.getX(), y, chart.getRight(), y, std::max (0.65f, 0.85f * s));

                    const float rowH = std::max (9.0f, 14.0f * sy);
                    g.setColour (colour::textDim);
                    g.drawFittedText (envView ? envLeftLbls[static_cast<size_t> (j)] : waveLeftLbls[static_cast<size_t> (j)],
                                      juce::Rectangle<float> (2.0f * sx, y - rowH * 0.5f, 34.0f * sx, rowH).toNearestInt(),
                                      juce::Justification::centredRight, 1, 0.72f);
                    if (! envView)
                    {
                        g.drawFittedText (waveRightLbls[static_cast<size_t> (j)],
                                          juce::Rectangle<float> (chart.getRight() + 8.0f * sx, y - rowH * 0.5f, 35.0f * sx, rowH).toNearestInt(),
                                          juce::Justification::centredLeft, 1, 0.72f);
                    }
                }
                if (! envView)
                {
                    g.setColour (colour::textDim);
                    g.drawFittedText ("dB",
                                      juce::Rectangle<float> (chart.getRight() + 8.0f * sx, chart.getBottom() + 2.0f * sy, 32.0f * sx, std::max (8.0f, r.getBottom() - chart.getBottom() - 2.0f)).toNearestInt(),
                                      juce::Justification::centredLeft, 1, 0.75f);
                }

                // 3. Curves & overshoot clip markers
                if (data.valid && ! data.bins.empty())
                {
                    const auto cyanCol   = tsWaveformColour();
                    const auto orangeCol = tsWetGainColour();
                    const auto goldCol   = tsSustainColour (false);

                    if (! envView)
                    {
                        juce::ColourGradient sigGrad (cyanCol.withAlpha (0.90f), 0.0f, chart.getY(),
                                                      cyanCol.withAlpha (0.95f), 0.0f, chart.getBottom(), false);
                        sigGrad.addColour (0.50, cyanCol.withAlpha (0.42f));
                        g.setGradientFill (sigGrad);
                        g.fillPath (wavePath);
                        g.setColour (cyanCol);
                        g.strokePath (wavePath, juce::PathStrokeType (std::max (0.6f, 0.8f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

                        // Dark halo behind orange wet shaping curve for contrast
                        g.setColour (plotCol.withAlpha (0.55f));
                        g.strokePath (gainPath, juce::PathStrokeType (std::max (2.0f, 3.9f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                        g.setColour (orangeCol);
                        g.strokePath (gainPath, juce::PathStrokeType (std::max (1.2f, 1.95f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

                        // Red overshoot clip markers at top & bottom bounds
                        if (! clipTopX.empty() || ! clipBotX.empty())
                        {
                            g.setColour (colour::danger);
                            const float markW = std::max (1.0f, 1.25f * s);
                            const float markH = std::max (2.0f, 3.2f * sy);
                            for (float px : clipTopX)
                                g.drawLine (px, chart.getY(), px, chart.getY() + markH, markW);
                            for (float px : clipBotX)
                                g.drawLine (px, chart.getBottom() - markH, px, chart.getBottom(), markW);
                        }
                    }
                    else
                    {
                        juce::ColourGradient envGrad (goldCol.withAlpha (0.38f), 0.0f, chart.getY(),
                                                      goldCol.withAlpha (0.035f), 0.0f, chart.getBottom(), false);
                        g.setGradientFill (envGrad);
                        g.fillPath (envOutFillPath);

                        g.setColour (goldCol);
                        g.strokePath (envOutPath, juce::PathStrokeType (std::max (1.3f, 2.25f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

                        // Dashed input envelope at identical scale
                        const float dash[2] { std::max (2.5f, 4.0f * s), std::max (2.5f, 4.0f * s) };
                        juce::Path dashedIn;
                        juce::PathStrokeType (std::max (1.1f, 1.7f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded)
                            .createDashedStroke (dashedIn, envInPath, dash, 2);
                        g.setColour (colour::textDim);
                        g.fillPath (dashedIn);

                        if (! clipTopX.empty() || ! clipBotX.empty())
                        {
                            g.setColour (colour::danger);
                            const float markW = std::max (1.0f, 1.25f * s);
                            const float markH = std::max (2.0f, 3.2f * sy);
                            for (float px : clipTopX)
                                g.drawLine (px, chart.getY(), px, chart.getY() + markH, markW);
                            for (float px : clipBotX)
                                g.drawLine (px, chart.getY(), px, chart.getY() + markH, markW);
                        }
                    }

                    // 4. Hover inspection crosshair + tip circle
                    if (presenter.hoverBin.has_value())
                    {
                        const int n = static_cast<int> (data.bins.size());
                        const int k = std::clamp (*presenter.hoverBin, 0, n - 1);
                        const float px = chart.getX() + chart.getWidth() * static_cast<float> (k) / static_cast<float> (std::max (1, n - 1));
                        const auto& b = data.bins[static_cast<size_t> (k)];
                        const float tipY = envView
                            ? (chart.getBottom() - chart.getHeight() * std::clamp (b.envOut, 0.0f, 1.0f))
                            : (chart.getCentreY() - (chart.getHeight() * 0.5f) * std::clamp (b.wetGainDb / 18.0f, -1.0f, 1.0f));

                        const float dash[2] { std::max (2.0f, 3.0f * s), std::max (2.0f, 3.0f * s) };
                        juce::Path vline, vdash;
                        vline.startNewSubPath (px, chart.getY());
                        vline.lineTo (px, chart.getBottom());
                        juce::PathStrokeType (std::max (0.9f, 1.2f * s)).createDashedStroke (vdash, vline, dash, 2);
                        g.setColour (colour::text);
                        g.fillPath (vdash);

                        const float tipR = std::max (2.5f, 3.7f * s);
                        g.setColour (envView ? goldCol : orangeCol);
                        g.fillEllipse (juce::Rectangle<float> (tipR * 2.0f, tipR * 2.0f).withCentre ({ px, tipY }));
                        g.setColour (plotCol);
                        g.drawEllipse (juce::Rectangle<float> (tipR * 2.0f, tipR * 2.0f).withCentre ({ px, tipY }), std::max (0.8f, 1.2f * s));
                    }
                }
            }

            void mouseMove (const juce::MouseEvent& e) override
            {
                const auto chart = chartRect();
                const auto pos = e.position;
                if (! chart.contains (pos))
                {
                    presenter.setHoverBin (std::nullopt);
                    return;
                }
                const float normX = std::clamp ((pos.x - chart.getX()) / std::max (1.0f, chart.getWidth()), 0.0f, 1.0f);
                const int n = std::max (2, static_cast<int> (presenter.currentData().bins.size()));
                presenter.setHoverBin (juce::roundToInt (normX * static_cast<float> (n - 1)));
            }

            void mouseExit (const juce::MouseEvent&) override
            {
                presenter.setHoverBin (std::nullopt);
            }

            TransientShaperPresenter& presenter;
            juce::Path wavePath, gainPath, envInPath, envOutPath, envOutFillPath;
            std::vector<float> clipTopX, clipBotX;
            std::uint64_t cachedGen = 0;
            int cachedW = 0, cachedH = 0;
            bool pathsValid = false;
        };

        explicit TransientShaperPresenter (EffectEditor& o)
            : owner (o), knobLnf (*this)
        {
            // Visual left-to-right order: Attack (dominant teal), Output (blue), Mix (neutral), Sustain (dominant gold).
            // Bound strictly by parameter ID so registered storage order (attack, sustain, output, mix) is preserved.
            const std::array<std::tuple<const char*, float, float, float, bool, bool>, 4> layoutSpec { {
                { "attack",  160.0f, 369.0f, 52.0f, true,  true  },
                { "output",  398.0f, 369.0f, 39.0f, false, true  },
                { "mix",     562.0f, 369.0f, 39.0f, false, false },
                { "sustain", 800.0f, 369.0f, 52.0f, true,  true  }
            } };

            for (int slot = 0; slot < 4; ++slot)
            {
                auto& b = bindings[static_cast<size_t> (slot)];
                const auto& [id, cx, cy, rad, dom, bip] = layoutSpec[static_cast<size_t> (slot)];
                b.id = id;
                b.specIndex = dsp::paramIndex (dsp::EffectType::transientShaper, id);
                b.cx = cx;
                b.cy = cy;
                b.arcRadius = rad;
                b.dominant = dom;
                b.bipolar = bip;
                b.cellIndex = -1;

                for (int ci = 0; ci < owner.cells.size(); ++ci)
                {
                    if (std::string_view (owner.cells[ci]->spec.id) == id)
                    {
                        b.cellIndex = ci;
                        auto* c = owner.cells[ci];
                        c->transientHostMode = true;
                        c->knob.setRotaryParameters (juce::degreesToRadians (222.0f), juce::degreesToRadians (498.0f), true);
                        c->knob.setMouseDragSensitivity (162);
                        c->knob.setScrollWheelEnabled (false);
                        c->knob.setWantsKeyboardFocus (true);
                        c->knob.getProperties().set ("tsVisualSlot", slot);
                        c->knob.getProperties().set ("tsArcRatio", dom ? (52.0 / 136.0) : (39.0 / 108.0));
                        c->knob.setLookAndFeel (&knobLnf);

                        knobGuards[static_cast<size_t> (slot)] = std::make_unique<KnobInputGuard> (*this, slot);
                        c->knob.addKeyListener (knobGuards[static_cast<size_t> (slot)].get());
                        c->knob.addMouseListener (knobGuards[static_cast<size_t> (slot)].get(), false);

                        const auto origOnChange = c->knob.onValueChange;
                        c->knob.onValueChange = [this, origOnChange]
                        {
                            if (origOnChange)
                                origOnChange();
                            recomputeDisplayDataIfNeeded();
                            if (graph != nullptr)
                                graph->repaint();
                            owner.repaint (displayCardBounds());
                        };

                        labelBtns[static_cast<size_t> (slot)] = std::make_unique<LabelEditButton> (*this, slot, juce::String (c->spec.name));
                        owner.addAndMakeVisible (*labelBtns[static_cast<size_t> (slot)]);
                        break;
                    }
                }
            }

            viewTabs[0] = std::make_unique<ViewTabButton> (*this, 0, "Waveform", "Output waveform and wet shaping gain (display only)");
            viewTabs[1] = std::make_unique<ViewTabButton> (*this, 1, "Envelope", "Compare input and final output envelopes (display only)");
            for (auto& t : viewTabs)
                owner.addAndMakeVisible (*t);

            graph = std::make_unique<TransientGraph> (*this);
            owner.addAndMakeVisible (*graph);

            // Accessible keyboard focus order: Waveform -> Envelope -> Attack -> Output -> Mix -> Sustain
            viewTabs[0]->setExplicitFocusOrder (10);
            viewTabs[1]->setExplicitFocusOrder (11);
            for (int slot = 0; slot < 4; ++slot)
            {
                const int ci = bindings[static_cast<size_t> (slot)].cellIndex;
                if (ci >= 0 && ci < owner.cells.size())
                    owner.cells[ci]->knob.setExplicitFocusOrder (12 + slot * 2);
                if (labelBtns[static_cast<size_t> (slot)] != nullptr)
                    labelBtns[static_cast<size_t> (slot)]->setExplicitFocusOrder (13 + slot * 2);
            }

            recomputeDisplayDataIfNeeded (true);
        }

        ~TransientShaperPresenter()
        {
            for (int slot = 0; slot < 4; ++slot)
            {
                const int ci = bindings[static_cast<size_t> (slot)].cellIndex;
                if (ci >= 0 && ci < owner.cells.size())
                {
                    if (knobGuards[static_cast<size_t> (slot)] != nullptr)
                    {
                        owner.cells[ci]->knob.removeKeyListener (knobGuards[static_cast<size_t> (slot)].get());
                        owner.cells[ci]->knob.removeMouseListener (knobGuards[static_cast<size_t> (slot)].get());
                    }
                    owner.cells[ci]->knob.setLookAndFeel (nullptr);
                }
            }
        }

        [[nodiscard]] juce::Colour semanticColourForSlot (int slot) const noexcept
        {
            if (slot == 0) return tsAttackColour (bypassed);
            if (slot == 1) return tsOutputColour (bypassed);
            if (slot == 2) return tsMixColour (bypassed);
            return tsSustainColour (bypassed);
        }

        [[nodiscard]] int slotForParamId (const char* paramId) const noexcept
        {
            if (paramId == nullptr)
                return -1;
            const std::string_view sv (paramId);
            for (int slot = 0; slot < 4; ++slot)
                if (sv == bindings[static_cast<size_t> (slot)].id)
                    return slot;
            return -1;
        }

        [[nodiscard]] float paramValueForSlot (int slot) const noexcept
        {
            if (slot < 0 || slot >= 4)
                return 0.0f;
            const auto& b = bindings[static_cast<size_t> (slot)];
            if (b.cellIndex >= 0 && b.cellIndex < owner.cells.size())
                return static_cast<float> (owner.cells[b.cellIndex]->knob.getValue());
            const auto& specs = dsp::paramSpecs (dsp::EffectType::transientShaper);
            if (b.specIndex >= 0 && b.specIndex < static_cast<int> (specs.size()))
                return owner.readParam (b.id, specs[static_cast<size_t> (b.specIndex)].defaultValue);
            return 0.0f;
        }

        [[nodiscard]] bool isModelMode() const noexcept
        {
            return displaySource == TransientDisplaySource::modelDrumLoop
                || displaySource == TransientDisplaySource::modelSnareHit
                || displaySource == TransientDisplaySource::modelSilence;
        }

        [[nodiscard]] const TransientModelResult& currentData() const noexcept
        {
            return (displaySource == TransientDisplaySource::measured
                    || displaySource == TransientDisplaySource::unavailable)
                ? measuredData
                : modelData;
        }

        [[nodiscard]] juce::Rectangle<int> displayCardBounds() const noexcept
        {
            const auto b = owner.getLocalBounds();
            const float sx = static_cast<float> (b.getWidth()) / 960.0f;
            const float sy = static_cast<float> (b.getHeight()) / 508.0f;
            return { b.getX() + juce::roundToInt (12.0f * sx),
                     b.getY() + juce::roundToInt (78.0f * sy),
                     std::max (40, juce::roundToInt (936.0f * sx)),
                     std::max (40, juce::roundToInt (195.0f * sy)) };
        }

        void setViewMode (int next)
        {
            const int clamped = std::clamp (next, 0, 1);
            if (viewMode == clamped)
                return;
            viewMode = clamped;
            for (auto& t : viewTabs)
                if (t != nullptr) t->repaint();
            if (graph != nullptr)
                graph->repaint();
            owner.repaint (displayCardBounds());
        }

        void setHoverBin (std::optional<int> bin)
        {
            if (bin.has_value())
            {
                const int maxBin = std::max (0, static_cast<int> (currentData().bins.size()) - 1);
                bin = std::clamp (*bin, 0, maxBin);
            }
            if (hoverBin == bin)
                return;
            hoverBin = bin;
            if (graph != nullptr)
                graph->repaint();
            owner.repaint (displayCardBounds());
        }

        void setPreviewSource (TransientDisplaySource src)
        {
            displaySource = src;
            if (src == TransientDisplaySource::unavailable)
            {
                measuredData = {};
                measuredData.valid = false;
            }
            recomputeDisplayDataIfNeeded (true);
            if (graph != nullptr)
                graph->repaint();
            owner.repaint (displayCardBounds());
        }

        void setMeasuredBins (const std::vector<TransientBin>& bins, float peakLinear, bool valid)
        {
            displaySource = valid ? TransientDisplaySource::measured : TransientDisplaySource::unavailable;
            measuredData.bins = bins;
            measuredData.peakLinear = (valid && std::isfinite (peakLinear)) ? std::max (0.0f, peakLinear) : 0.0f;
            measuredData.peakDb = (measuredData.peakLinear > 0.0f)
                ? (20.0f * std::log10 (measuredData.peakLinear))
                : -std::numeric_limits<float>::infinity();
            measuredData.valid = valid;
            ++dataGeneration;
            if (graph != nullptr)
            {
                graph->invalidatePaths();
                graph->repaint();
            }
            owner.repaint (displayCardBounds());
        }

        void clearMeasuredBins()
        {
            displaySource = TransientDisplaySource::modelDrumLoop;
            measuredData = {};
            recomputeDisplayDataIfNeeded (true);
            if (graph != nullptr)
                graph->repaint();
            owner.repaint (displayCardBounds());
        }

        void openInlineEditor (int slot)
        {
            if (slot >= 0 && slot < 4 && labelBtns[static_cast<size_t> (slot)] != nullptr)
                labelBtns[static_cast<size_t> (slot)]->beginEditing();
        }

        bool commitValueText (const char* paramId, const juce::String& rawText)
        {
            const int slot = slotForParamId (paramId);
            if (slot < 0)
                return false;
            const auto& bind = bindings[static_cast<size_t> (slot)];
            const auto& specs = dsp::paramSpecs (dsp::EffectType::transientShaper);
            if (bind.specIndex < 0 || bind.specIndex >= static_cast<int> (specs.size()))
                return false;
            double stored = 0.0;
            if (! parseTransientNumeric (rawText, bind.id, stored))
                return false;
            const auto& sp = specs[static_cast<size_t> (bind.specIndex)];
            const float clamped = std::clamp (static_cast<float> (stored), sp.min, sp.max);
            const int ch = owner.channel();
            owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, true);
            if (auto* e = owner.effect())
                e->params[sp.id] = clamped;
            owner.studio.changed();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, false);
            return true;
        }

        void resetParamToDefault (int slot)
        {
            if (slot < 0 || slot >= 4)
                return;
            const auto& bind = bindings[static_cast<size_t> (slot)];
            const auto& specs = dsp::paramSpecs (dsp::EffectType::transientShaper);
            if (bind.specIndex < 0 || bind.specIndex >= static_cast<int> (specs.size()))
                return;
            const auto& sp = specs[static_cast<size_t> (bind.specIndex)];
            const int ch = owner.channel();
            owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, true);
            if (auto* e = owner.effect())
                e->params[sp.id] = sp.defaultValue;
            owner.studio.changed();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, false);
        }

        void setParamBoundary (int slot, bool toMax)
        {
            if (slot < 0 || slot >= 4)
                return;
            const auto& bind = bindings[static_cast<size_t> (slot)];
            const auto& specs = dsp::paramSpecs (dsp::EffectType::transientShaper);
            if (bind.specIndex < 0 || bind.specIndex >= static_cast<int> (specs.size()))
                return;
            const auto& sp = specs[static_cast<size_t> (bind.specIndex)];
            const float target = toMax ? sp.max : sp.min;
            const int ch = owner.channel();
            owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, true);
            if (auto* e = owner.effect())
                e->params[sp.id] = target;
            owner.studio.changed();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, false);
        }

        void stepParamByKey (int slot, int dir, bool fine)
        {
            if (slot < 0 || slot >= 4)
                return;
            const auto& bind = bindings[static_cast<size_t> (slot)];
            const auto& specs = dsp::paramSpecs (dsp::EffectType::transientShaper);
            if (bind.specIndex < 0 || bind.specIndex >= static_cast<int> (specs.size()))
                return;
            const auto& sp = specs[static_cast<size_t> (bind.specIndex)];
            const float cur = paramValueForSlot (slot);
            const float step = (std::string_view (bind.id) == "output")
                ? (fine ? 0.01f : 0.1f)
                : (fine ? 0.001f : 0.01f);
            const float next = std::clamp (cur + static_cast<float> (dir) * step, sp.min, sp.max);
            const int ch = owner.channel();
            owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, true);
            if (auto* e = owner.effect())
                e->params[sp.id] = next;
            owner.studio.changed();
            owner.studio.automationGesture (model::AutomationTarget::effectParam, ch, owner.effectId, sp.id, false);
        }

        void recomputeDisplayDataIfNeeded (bool force = false)
        {
            if (displaySource == TransientDisplaySource::measured)
                return;

            const float atk = paramValueForSlot (0);
            const float out = paramValueForSlot (1);
            const float mix = paramValueForSlot (2);
            const float sus = paramValueForSlot (3);
            const bool active = ! bypassed;
            const int srcInt = static_cast<int> (displaySource);

            const bool unchanged = ! force && modelComputed
                && lastActive == active && lastSrc == srcInt
                && std::abs (lastAtk - atk) < 1.0e-5f
                && std::abs (lastSus - sus) < 1.0e-5f
                && std::abs (lastOut - out) < 1.0e-5f
                && std::abs (lastMix - mix) < 1.0e-5f;
            if (unchanged)
                return;

            lastActive = active;
            lastSrc = srcInt;
            lastAtk = atk;
            lastSus = sus;
            lastOut = out;
            lastMix = mix;
            modelComputed = true;

            if (displaySource == TransientDisplaySource::unavailable)
            {
                modelData = {};
                modelData.valid = false;
            }
            else
            {
                modelData = EffectEditor::computeTransientModel (atk, sus, out, mix, active, displaySource);
            }
            ++dataGeneration;
            if (graph != nullptr)
                graph->invalidatePaths();
        }

        void refreshFromModel()
        {
            const auto* e = owner.studio.project().findEffect (owner.effectId);
            bypassed = (e != nullptr && e->bypassed);
            recomputeDisplayDataIfNeeded();
            for (auto& b : labelBtns)
                if (b != nullptr) b->repaint();
            for (auto& t : viewTabs)
                if (t != nullptr) t->repaint();
            if (graph != nullptr)
                graph->repaint();
            owner.repaint (displayCardBounds());
        }

        void lookAndFeelChanged()
        {
            for (int slot = 0; slot < 4; ++slot)
            {
                const int ci = bindings[static_cast<size_t> (slot)].cellIndex;
                if (ci >= 0 && ci < owner.cells.size())
                    owner.cells[ci]->knob.setLookAndFeel (&knobLnf);
                if (labelBtns[static_cast<size_t> (slot)] != nullptr)
                    labelBtns[static_cast<size_t> (slot)]->repaint();
            }
            for (auto& t : viewTabs)
                if (t != nullptr) t->repaint();
            if (graph != nullptr)
                graph->repaint();
        }

        void onTimerSync()
        {
            bool anyChanged = false;
            if (const auto ch = owner.channel(); ch >= 0)
            {
                for (auto* c : owner.cells)
                {
                    if (c->knob.isMouseButtonDown())
                        continue;
                    if (const auto v = owner.studio.automatedValue (model::AutomationTarget::effectParam, ch, owner.effectId, c->spec.id))
                    {
                        if (std::abs (static_cast<float> (c->knob.getValue()) - *v) > 1.0e-5f)
                        {
                            c->setValue (*v);
                            anyChanged = true;
                        }
                    }
                }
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
                recomputeDisplayDataIfNeeded();
                for (auto& b : labelBtns)
                    if (b != nullptr) b->repaint();
                if (graph != nullptr)
                    graph->repaint();
                owner.repaint (displayCardBounds());
            }
        }

        void layout (juce::Rectangle<int> bounds, float /*scale*/)
        {
            const float sx = static_cast<float> (bounds.getWidth()) / 960.0f;
            const float sy = static_cast<float> (bounds.getHeight()) / 508.0f;
            const float s = std::min (sx, sy);

            auto rx = [&] (float x, float y, float w, float h) -> juce::Rectangle<int>
            {
                return { bounds.getX() + juce::roundToInt (x * sx),
                         bounds.getY() + juce::roundToInt (y * sy),
                         std::max (14, juce::roundToInt (w * sx)),
                         std::max (14, juce::roundToInt (h * sy)) };
            };
            auto sqCentered = [&] (float cx, float cy, float sz) -> juce::Rectangle<int>
            {
                const int d = std::max (28, juce::roundToInt (sz * s));
                return juce::Rectangle<int> (d, d).withCentre ({ bounds.getX() + juce::roundToInt (cx * sx),
                                                                 bounds.getY() + juce::roundToInt (cy * sy) });
            };

            // Upper display view tabs (inside segmented track x=23, y=87, w=224, h=30)
            viewTabs[0]->setBounds (rx ( 26.0f,  90.0f, 108.0f, 24.0f));
            viewTabs[1]->setBounds (rx (136.0f,  90.0f, 108.0f, 24.0f));

            // Plot well (x=23, y=123, w=914, h=141)
            graph->setBounds (rx (23.0f, 123.0f, 914.0f, 141.0f));

            // Four dials left-to-right: Attack (160, 369, r=52), Output (398, 369, r=39), Mix (562, 369, r=39), Sustain (800, 369, r=52)
            for (int slot = 0; slot < 4; ++slot)
            {
                const auto& b = bindings[static_cast<size_t> (slot)];
                if (b.cellIndex >= 0 && b.cellIndex < owner.cells.size())
                    owner.cells[b.cellIndex]->setBounds (sqCentered (b.cx, b.cy, b.dominant ? 136.0f : 108.0f));
                if (labelBtns[static_cast<size_t> (slot)] != nullptr)
                    labelBtns[static_cast<size_t> (slot)]->setBounds (rx (b.cx - 58.0f, 430.0f, 116.0f, 24.0f));
            }
        }

        void paint (juce::Graphics& g, juce::Rectangle<int> bounds, float /*scale*/) const
        {
            const float sx = static_cast<float> (bounds.getWidth()) / 960.0f;
            const float sy = static_cast<float> (bounds.getHeight()) / 508.0f;
            const float s = std::min (sx, sy);
            const bool compact = (s < 0.70f);
            auto rf = [&] (float x, float y, float w, float h) -> juce::Rectangle<float>
            {
                return { bounds.getX() + x * sx, bounds.getY() + y * sy, w * sx, h * sy };
            };

            const auto panelCol  = colour::raised;
            const auto hairCol   = tsHairline();
            const auto strokeCol = tsStrokeLine();
            const float cardRad  = std::clamp (11.0f * s, 5.5f, 20.0f);

            // ---------------- UPPER DISPLAY CARD (12, 78, 936, 195) ----------------
            {
                const auto card = rf (12.0f, 78.0f, 936.0f, 195.0f);
                g.setColour (panelCol);
                g.fillRoundedRectangle (card, cardRad);
                g.setColour (hairCol);
                g.drawRoundedRectangle (card.reduced (0.5f), cardRad, 1.0f);
            }

            // Segmented view track (23, 87, 224, 30)
            {
                const auto seg = rf (23.0f, 87.0f, 224.0f, 30.0f);
                const float segRad = std::clamp (7.0f * s, 3.5f, 12.0f);
                g.setColour (tsPlotSurface());
                g.fillRoundedRectangle (seg, segRad);
                g.setColour (strokeCol);
                g.drawRoundedRectangle (seg.reduced (0.5f), segRad, 1.0f);
            }

            const auto& data = currentData();
            const bool envView = (viewMode == 1);
            const float mixVal = paramValueForSlot (2);

            // Legends OR hover probe readout (x = 272..680, y = 87..117)
            if (hoverBin.has_value() && data.valid && ! data.bins.empty())
            {
                const int k = std::clamp (*hoverBin, 0, static_cast<int> (data.bins.size()) - 1);
                const auto& bin = data.bins[static_cast<size_t> (k)];
                auto toDb = [] (float lin) -> juce::String
                {
                    if (lin > 1.0e-6f)
                    {
                        const float db = 20.0f * std::log10 (lin);
                        return (db < 0.0f ? tsUtf8Minus() : juce::String()) + juce::String (std::abs (db), 1);
                    }
                    return tsUtf8Minus() + tsUtf8Infinity();
                };
                juce::String probe = juce::String (static_cast<double> (k) * 2.5, 1) + " ms   ";
                if (envView)
                {
                    probe += "In " + toDb (bin.envIn) + "   Out " + toDb (bin.envOut) + " dBFS";
                }
                else
                {
                    const juce::String gSign = bin.wetGainDb > 0.005f ? "+" : (bin.wetGainDb < -0.005f ? tsUtf8Minus() : juce::String());
                    probe += gSign + juce::String (std::abs (bin.wetGainDb), 2) + " dB wet   "
                          + toDb (std::max (-bin.low, bin.high)) + " dBFS";
                }
                g.setColour (colour::text);
                g.setFont (monoFont (std::clamp ((compact ? 14.2f : 13.0f) * s, 7.5f, 22.0f)));
                g.drawFittedText (probe, rf (272.0f, 88.0f, 408.0f, 28.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
            }
            else
            {
                auto drawKey = [&] (float lx, juce::Colour col, const juce::String& lbl, bool dashed)
                {
                    const float x0 = bounds.getX() + lx * sx;
                    const float ly = bounds.getY() + 102.0f * sy;
                    const float lineW = 20.0f * sx;
                    const float sw = std::max (1.5f, 2.7f * s);
                    if (dashed)
                    {
                        const float dash[2] { std::max (2.5f, 4.0f * s), std::max (2.5f, 4.0f * s) };
                        juce::Path p, dp;
                        p.startNewSubPath (x0, ly);
                        p.lineTo (x0 + lineW, ly);
                        juce::PathStrokeType (sw, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createDashedStroke (dp, p, dash, 2);
                        g.setColour (col);
                        g.fillPath (dp);
                    }
                    else
                    {
                        g.setColour (col);
                        g.drawLine (x0, ly, x0 + lineW, ly, sw);
                    }
                    g.setColour (colour::text);
                    g.setFont (font (std::clamp ((compact ? 14.8f : 13.0f) * s, 7.5f, 22.0f), Weight::semibold));
                    g.drawFittedText (lbl,
                                      juce::Rectangle<float> (x0 + lineW + 8.0f * sx, bounds.getY() + 88.0f * sy, 180.0f * sx, 28.0f * sy).toNearestInt(),
                                      juce::Justification::centredLeft, 1, 0.78f);
                };

                if (envView)
                {
                    drawKey (272.0f, colour::textDim, "Input", true);
                    drawKey (393.0f, tsSustainColour (false), "Output", false);
                }
                else
                {
                    drawKey (272.0f, tsWaveformColour(), "Output", false);
                    const juce::String gainLbl = bypassed
                        ? "Bypassed"
                        : (mixVal <= 0.0001f ? ("Wet gain " + tsUtf8MiddleDot() + " dry mix") : "Wet shaping");
                    drawKey (393.0f, tsWetGainColour(), gainLbl, false);
                }

                // Clear, honest "Model" badge whenever showing modeled UI-only response (never on live measured telemetry)
                if (isModelMode() && ! compact)
                {
                    const auto badge = rf (614.0f, 92.0f, 64.0f, 20.0f);
                    const float brad = std::clamp (5.0f * s, 2.5f, 8.0f);
                    g.setColour (colour::control);
                    g.fillRoundedRectangle (badge, brad);
                    g.setColour (strokeCol);
                    g.drawRoundedRectangle (badge.reduced (0.5f), brad, 1.0f);
                    g.setColour (colour::textDim);
                    g.setFont (font (std::clamp (11.2f * s, 7.5f, 16.0f), Weight::semibold));
                    g.drawFittedText ("Model", badge.toNearestInt(), juce::Justification::centred, 1, 0.80f);
                }
            }

            // Sample peak / Model peak readout (x = 690..930, y = 87..117)
            {
                if (! compact)
                {
                    g.setColour (hairCol);
                    g.drawLine (bounds.getX() + 690.0f * sx, bounds.getY() + 91.0f * sy,
                                bounds.getX() + 690.0f * sx, bounds.getY() + 113.0f * sy, 1.0f);
                    g.setColour (colour::textDim);
                    g.setFont (font (std::clamp (12.6f * s, 8.0f, 20.0f), Weight::semibold));
                    g.drawFittedText (isModelMode() ? "Model peak" : "Sample peak",
                                      rf (704.0f, 88.0f, 92.0f, 28.0f).toNearestInt(),
                                      juce::Justification::centredLeft, 1, 0.78f);
                }
                else
                {
                    g.setColour (colour::textDim);
                    g.setFont (font (std::clamp (14.5f * s, 7.5f, 20.0f), Weight::semibold));
                    g.drawFittedText (isModelMode() ? "Model" : "Peak",
                                      rf (728.0f, 88.0f, 68.0f, 28.0f).toNearestInt(),
                                      juce::Justification::centredRight, 1, 0.78f);
                }

                const bool overFs = data.valid && data.peakLinear > 1.0f;
                const bool hasSig = data.valid && data.peakLinear > 0.0f;
                const juce::Colour dotCol = overFs ? colour::danger : (hasSig ? colour::success : colour::textDim);
                const float dotR = std::max (2.0f, 3.5f * s);
                g.setColour (dotCol);
                g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f)
                                   .withCentre ({ bounds.getX() + 805.0f * sx, bounds.getY() + 102.0f * sy }));

                const auto peakStr = EffectEditor::formatTransientPeakDb (data.peakLinear, data.valid);
                g.setColour (overFs ? colour::danger : colour::text);
                g.setFont (monoFont (std::clamp ((compact ? 15.2f : 14.6f) * s, 8.0f, 26.0f)));
                g.drawFittedText (peakStr, rf (814.0f, 88.0f, 118.0f, 28.0f).toNearestInt(),
                                  juce::Justification::centredRight, 1, 0.75f);
            }

            // ---------------- LOWER CONTROL SURFACE (12, 282, 936, 174) ----------------
            {
                const auto deck = rf (12.0f, 282.0f, 936.0f, 174.0f);
                juce::ColourGradient deckGrad (panelCol.interpolatedWith (colour::text, 0.047f), deck.getX(), deck.getY(),
                                               panelCol.interpolatedWith (colour::panel, 0.45f), deck.getX(), deck.getBottom(), false);
                deckGrad.addColour (0.50, panelCol);
                g.setGradientFill (deckGrad);
                g.fillRoundedRectangle (deck, cardRad);
                g.setColour (hairCol);
                g.drawRoundedRectangle (deck.reduced (0.5f), cardRad, 1.0f);

                // Two subtle dividers (x = 285 and x = 675, y = 302..436)
                g.setColour (hairCol);
                g.drawLine (bounds.getX() + 285.0f * sx, bounds.getY() + 302.0f * sy,
                            bounds.getX() + 285.0f * sx, bounds.getY() + 436.0f * sy, 1.0f);
                g.drawLine (bounds.getX() + 675.0f * sx, bounds.getY() + 302.0f * sy,
                            bounds.getX() + 675.0f * sx, bounds.getY() + 436.0f * sy, 1.0f);
            }

            // Dial perimeter labels (0, -100/+100, -12/+12, Dry/Wet)
            {
                const float lblSz = std::clamp ((compact ? 14.4f : 12.4f) * s, 7.0f, 22.0f);
                g.setFont (font (lblSz, Weight::medium));
                g.setColour (colour::textDim);

                auto drawCentered = [&] (float cx, float cy, const juce::String& txt)
                {
                    g.drawFittedText (txt,
                                      rf (cx - 28.0f, cy - 11.0f, 56.0f, 18.0f).toNearestInt(),
                                      juce::Justification::centred, 1, 0.78f);
                };

                // Attack (160)
                drawCentered (160.0f, 298.0f, "0");
                drawCentered ( 96.0f, 418.0f, tsUtf8Minus() + "100");
                drawCentered (224.0f, 418.0f, "+100");

                // Output (398)
                drawCentered (398.0f, 310.0f, "0");
                drawCentered (350.0f, 418.0f, tsUtf8Minus() + "12");
                drawCentered (446.0f, 418.0f, "+12");

                // Mix (562)
                drawCentered (514.0f, 418.0f, "Dry");
                drawCentered (610.0f, 418.0f, "Wet");

                // Sustain (800)
                drawCentered (800.0f, 298.0f, "0");
                drawCentered (736.0f, 418.0f, tsUtf8Minus() + "100");
                drawCentered (864.0f, 418.0f, "+100");
            }
        }

        EffectEditor& owner;
        KnobLnf knobLnf;
        std::array<ParamBinding, 4> bindings;
        std::array<std::unique_ptr<KnobInputGuard>, 4> knobGuards;
        std::array<std::unique_ptr<LabelEditButton>, 4> labelBtns;
        std::array<std::unique_ptr<ViewTabButton>, 2> viewTabs;
        std::unique_ptr<TransientGraph> graph;

        int viewMode = 0; // 0 = Waveform, 1 = Envelope
        bool bypassed = false;
        std::optional<int> hoverBin;
        TransientDisplaySource displaySource = TransientDisplaySource::modelDrumLoop;
        TransientModelResult modelData;
        TransientModelResult measuredData;
        std::uint64_t dataGeneration = 1;

        bool modelComputed = false;
        bool lastActive = true;
        int lastSrc = -1;
        float lastAtk = 0.0f, lastSus = 0.0f, lastOut = 0.0f, lastMix = 1.0f;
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
        if (fxType == dsp::EffectType::fetCompressor)
        {
            for (size_t idx = 0; idx < specs.size(); ++idx)
                addAndMakeVisible (cells.add (new Cell (*this, static_cast<int> (idx), specs[idx])));
        }
        else if (fxType != dsp::EffectType::optoLeveler)
        {
            const auto primaryIdx = PluginChrome::primaryParamIndices (fxType);
            for (size_t idx : primaryIdx)
                if (idx < specs.size())
                    addAndMakeVisible (cells.add (new Cell (*this, static_cast<int> (idx), specs[idx])));
        }

        if (fxType == dsp::EffectType::gate)
            gatePresenter = std::make_unique<GatePresenter> (*this);
        else if (fxType == dsp::EffectType::filter)
            filterPresenter = std::make_unique<FilterPresenter> (*this);
        else if (fxType == dsp::EffectType::fetCompressor)
            fetPresenter = std::make_unique<FetPresenter> (*this);
        else if (fxType == dsp::EffectType::optoLeveler)
            optoPresenter = std::make_unique<OptoPresenter> (*this);
        else if (fxType == dsp::EffectType::transientShaper)
            transientPresenter = std::make_unique<TransientShaperPresenter> (*this);

        hasReduction = fxType == dsp::EffectType::compressor || fxType == dsp::EffectType::gate || fxType == dsp::EffectType::limiter
                    || fxType == dsp::EffectType::deEsser || fxType == dsp::EffectType::softClipper
                    || fxType == dsp::EffectType::fetCompressor || fxType == dsp::EffectType::optoLeveler
                    || fxType == dsp::EffectType::spaceReverb || fxType == dsp::EffectType::echoDelay;

        baseWidth = standardWidth;
        baseHeight = standardHeight;
        setSize (baseWidth, baseHeight);

        studio.addListener (this);
        refresh();
        if (hasReduction || filterPresenter != nullptr || transientPresenter != nullptr)
            startTimerHz (30);
    }

    EffectEditor::~EffectEditor()
    {
        stopTimer();
        studio.removeListener (this);
        gatePresenter.reset();
        filterPresenter.reset();
        fetPresenter.reset();
        optoPresenter.reset();
        transientPresenter.reset();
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
        if (fetPresenter != nullptr)
            fetPresenter->lookAndFeelChanged();
        if (optoPresenter != nullptr)
            optoPresenter->lookAndFeelChanged();
        if (transientPresenter != nullptr)
            transientPresenter->lookAndFeelChanged();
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

    // ---------------------------------------------------------------------- Mr FET v5.1 public helpers
    void EffectEditor::setFetViewMode (int modeIndex)
    {
        if (fetPresenter != nullptr)
            fetPresenter->setViewMode (modeIndex);
    }

    int EffectEditor::fetViewMode() const noexcept
    {
        return fetPresenter != nullptr ? fetPresenter->viewMode : 0;
    }

    bool EffectEditor::commitFetValueText (int paramIndex, const juce::String& text)
    {
        return fetPresenter != nullptr && fetPresenter->commitValueText (paramIndex, text);
    }

    void EffectEditor::setFetToggleParam (int paramIndex, bool on)
    {
        if (fetPresenter != nullptr)
            fetPresenter->setToggleParam (paramIndex, on);
    }

    void EffectEditor::pushFetHistorySample (std::optional<float> rawGrDb, std::optional<double> timestampSec)
    {
        if (fetPresenter != nullptr)
            fetPresenter->pushHistorySample (rawGrDb, timestampSec);
    }

    void EffectEditor::clearFetHistory()
    {
        if (fetPresenter != nullptr)
            fetPresenter->clearHistoryAndNeedle();
    }

    int EffectEditor::fetHistoryValidCount() const noexcept
    {
        return fetPresenter != nullptr ? fetPresenter->historyValidCount() : 0;
    }

    int EffectEditor::fetHistoryCapacity() const noexcept
    {
        return kFetHistoryCap;
    }

    float EffectEditor::fetHistorySpanDb() const noexcept
    {
        return fetPresenter != nullptr ? fetPresenter->historySpanDb : 6.0f;
    }

    void EffectEditor::setFetPreviewState (std::optional<float> needleDb,
                                           const std::vector<std::pair<float, float>>& rawAndNeedleTrace,
                                           bool hasTelemetry)
    {
        if (fetPresenter != nullptr)
            fetPresenter->setPreviewState (needleDb, rawAndNeedleTrace, hasTelemetry);
    }

    void EffectEditor::clearFetPreviewState()
    {
        if (fetPresenter != nullptr)
            fetPresenter->clearPreviewState();
    }

    float EffectEditor::fetCurrentNeedleDb() const noexcept
    {
        return fetPresenter != nullptr ? fetPresenter->currentNeedleDb() : 0.0f;
    }

    bool EffectEditor::fetHasTelemetry() const noexcept
    {
        return fetPresenter != nullptr && fetPresenter->hasTelemetry();
    }

    float EffectEditor::fetNeedleAngleRadians (float grDb) noexcept
    {
        const float g = std::isfinite (grDb) ? std::clamp (grDb, -20.0f, 0.0f) : 0.0f;
        return 0.82f + 1.64f * (g / 20.0f);
    }

    float EffectEditor::fetDetectorLawDb (float keyDb, float ratio, bool all, bool compress, bool bypassed) noexcept
    {
        if (bypassed || ! compress)
            return 0.0f;
        const float effRatio = all ? 20.0f : std::max (1.0f, ratio);
        const float knee = all ? 0.0f : 3.0f;
        const float over = keyDb - dsp::fet::thresholdDb;
        float gr = 0.0f;
        if (over > knee * 0.5f)
            gr = (1.0f / effRatio - 1.0f) * over;
        else if (knee > 0.0f && over > -knee * 0.5f)
        {
            const float k = over + knee * 0.5f;
            gr = (1.0f / effRatio - 1.0f) * k * k / (2.0f * knee);
        }
        if (all)
            gr *= 1.25f;
        return gr;
    }

    juce::String EffectEditor::formatFetGainReduction (float grDb, bool bypassed, bool compress, bool hasTelemetry)
    {
        if (bypassed || ! compress)
            return "0.0 dB";
        if (! hasTelemetry || ! std::isfinite (grDb))
            return "--";
        if (grDb > -0.05f)
            return "0.0 dB";
        return juce::String (grDb, 1) + " dB";
    }

    juce::String EffectEditor::formatFetParamValue (int paramIndex, double value)
    {
        if (paramIndex == dsp::fet::allIndex || paramIndex == dsp::fet::compressIndex)
            return value >= 0.5 ? "On" : "Off";
        if (paramIndex == dsp::fet::inputIndex || paramIndex == dsp::fet::outputIndex)
        {
            const bool cleanTenth = std::abs (value * 10.0 - std::round (value * 10.0)) < 1.0e-4;
            const juce::String sign = value > 1.0e-4 ? "+" : juce::String();
            const double disp = std::abs (value) < 1.0e-4 ? 0.0 : value;
            return sign + juce::String (disp, cleanTenth ? 1 : 2) + " dB";
        }
        if (paramIndex == dsp::fet::attackIndex || paramIndex == dsp::fet::releaseIndex)
            return juce::String (value, 2);
        if (paramIndex == dsp::fet::ratioIndex)
        {
            const bool cleanTenth = std::abs (value * 10.0 - std::round (value * 10.0)) < 1.0e-4;
            return juce::String (value, cleanTenth ? 1 : 2) + ":1";
        }
        if (paramIndex == dsp::fet::keyCutIndex)
        {
            if (value <= 20.5)
                return "Off";
            const double rounded = std::round (value * 100.0) * 0.01;
            const bool whole = std::abs (rounded - std::round (rounded)) < 0.05;
            return juce::String (rounded, whole ? 0 : 1) + " Hz";
        }
        if (paramIndex == dsp::fet::colourIndex || paramIndex == dsp::fet::mixIndex)
        {
            const double pct = std::round (value * 10000.0) * 0.01;
            const bool whole = std::abs (pct - std::round (pct)) < 0.05;
            return juce::String (pct, whole ? 0 : 1) + "%";
        }
        return juce::String (value, 2);
    }

    juce::String EffectEditor::formatFetTimingCaption (int paramIndex, float dialValue)
    {
        if (paramIndex == dsp::fet::attackIndex)
        {
            const float ms = dsp::fet::attackMs (dialValue);
            return juce::String (juce::roundToInt (ms * 1000.0f)) + " " + fetUtf8Micro() + "s";
        }
        if (paramIndex == dsp::fet::releaseIndex)
        {
            const float ms = dsp::fet::releaseMs (dialValue);
            return juce::String (juce::roundToInt (ms)) + " ms";
        }
        return {};
    }


    // ---------------------------------------------------------------------- Mr Opto v5.1 public helpers
    void EffectEditor::setOptoViewMode (int modeIndex)
    {
        if (optoPresenter != nullptr)
            optoPresenter->setViewMode (modeIndex);
    }

    int EffectEditor::optoViewMode() const noexcept
    {
        return optoPresenter != nullptr ? optoPresenter->viewMode : 0;
    }

    void EffectEditor::setOptoLimitMode (bool limitOn)
    {
        if (optoPresenter != nullptr)
            optoPresenter->setLimitMode (limitOn);
    }

    bool EffectEditor::commitOptoValueText (int paramIndex, const juce::String& text)
    {
        return optoPresenter != nullptr && optoPresenter->commitValueText (paramIndex, text);
    }

    void EffectEditor::pushOptoHistorySample (std::optional<float> rawGrDb, std::optional<float> needleGrDb)
    {
        if (optoPresenter != nullptr)
            optoPresenter->pushHistory (rawGrDb, needleGrDb);
    }

    void EffectEditor::clearOptoHistory()
    {
        if (optoPresenter != nullptr)
            optoPresenter->clearHistory();
    }

    int EffectEditor::optoHistoryValidCount() const noexcept
    {
        return optoPresenter != nullptr ? optoPresenter->historyValidCount() : 0;
    }

    int EffectEditor::optoHistoryCapacity() const noexcept
    {
        return kOptoHistoryCap;
    }

    void EffectEditor::setOptoPreviewMeter (std::optional<float> rawGrDb, std::optional<float> needleGrDb)
    {
        if (optoPresenter == nullptr)
            return;
        optoPresenter->previewActive = true;
        const float needle = needleGrDb.has_value() ? *needleGrDb : (rawGrDb.has_value() ? *rawGrDb : 0.0f);
        optoPresenter->displayedNeedleGrDb = std::isfinite (needle) ? std::min (0.0f, needle) : 0.0f;
        optoPresenter->meterPanel->setReading (optoPresenter->displayedNeedleGrDb, optoPresenter->bypassed,
                                               optoPresenter->isSilentState(), optoPresenter->lastScale < 0.70f);
        if (optoPresenter->plotPanel != nullptr)
            optoPresenter->plotPanel->repaint();
    }

    void EffectEditor::setOptoPreviewHistory (const std::vector<std::optional<float>>& rawSamples,
                                              const std::vector<std::optional<float>>& needleSamples)
    {
        if (optoPresenter == nullptr)
            return;
        optoPresenter->previewActive = true;
        optoPresenter->clearHistory();
        const size_t n = std::max (rawSamples.size(), needleSamples.size());
        for (size_t i = 0; i < n; ++i)
        {
            const auto r = i < rawSamples.size() ? rawSamples[i] : std::nullopt;
            const auto nd = i < needleSamples.size() ? needleSamples[i] : r;
            optoPresenter->pushHistory (r, nd);
        }
        if (! needleSamples.empty() && needleSamples.back().has_value())
            optoPresenter->displayedNeedleGrDb = std::min (0.0f, *needleSamples.back());
        else if (! rawSamples.empty() && rawSamples.back().has_value())
            optoPresenter->displayedNeedleGrDb = std::min (0.0f, *rawSamples.back());
        optoPresenter->meterPanel->setReading (optoPresenter->displayedNeedleGrDb, optoPresenter->bypassed,
                                               optoPresenter->isSilentState(), optoPresenter->lastScale < 0.70f);
        if (optoPresenter->plotPanel != nullptr)
            optoPresenter->plotPanel->repaint();
    }

    void EffectEditor::clearOptoPreview()
    {
        if (optoPresenter != nullptr)
            optoPresenter->previewActive = false;
    }

    float EffectEditor::optoDisplayedGrDb() const noexcept
    {
        return optoPresenter != nullptr ? optoPresenter->displayedNeedleGrDb : 0.0f;
    }

    float EffectEditor::optoNeedleAngleDeg (float grDb) noexcept
    {
        const float x = std::isfinite (grDb) ? juce::jlimit (-20.0f, 0.0f, grDb) : 0.0f;
        constexpr std::array<std::pair<float, float>, 9> kTable {{
            { -20.0f, -64.0f }, { -15.0f, -49.0f }, { -10.0f, -33.0f }, { -7.0f, -17.0f },
            { -5.0f, -3.0f },   { -3.0f, 15.0f },   { -2.0f, 29.0f },   { -1.0f, 45.0f }, { 0.0f, 64.0f }
        }};
        for (size_t i = 1; i < kTable.size(); ++i)
        {
            const auto [a, b] = kTable[i - 1];
            const auto [c, d] = kTable[i];
            if (x <= c)
                return b + (x - a) * (d - b) / (c - a);
        }
        return 64.0f;
    }

    juce::Point<float> EffectEditor::optoMeterArcPoint (float angleDeg, float radiusScale) noexcept
    {
        const float rad = angleDeg * kOptoDegToRad;
        return { 480.0f + 166.0f * radiusScale * std::sin (rad),
                 246.0f - 116.0f * radiusScale * std::cos (rad) };
    }

    float EffectEditor::optoStaticReductionDb (float detectorDb, float peakReduction, bool limitMode) noexcept
    {
        const float thresh = dsp::opto::thresholdDb (peakReduction);
        const float ratio = limitMode ? 10.0f : 3.0f;
        const float knee = limitMode ? 4.0f : 10.0f;
        const float u = detectorDb - thresh;
        const float k = 1.0f / ratio - 1.0f;
        if (u <= -knee * 0.5f)
            return 0.0f;
        if (u <= knee * 0.5f)
        {
            const float t = u + knee * 0.5f;
            return k * t * t / (2.0f * knee);
        }
        return k * u;
    }

    juce::String EffectEditor::optoFormatGrDb (float grDb)
    {
        const float v = std::isfinite (grDb) ? grDb : 0.0f;
        const float r = std::fabs (v) < 0.05f ? 0.0f : v;
        return (r > 0.0f ? "+" : "") + juce::String (r, 1) + " dB";
    }

    juce::String EffectEditor::optoFormatParamValue (int paramIndex, double value)
    {
        const double v = std::isfinite (value) ? value : 0.0;
        switch (paramIndex)
        {
            case dsp::opto::peakReductionIndex:
            case dsp::opto::gainIndex:
                return juce::String (juce::jlimit (0.0, 100.0, v), 2);
            case dsp::opto::limitIndex:
                return v >= 0.5 ? "Limit" : "Compress";
            case dsp::opto::keyCutIndex:
                return juce::String (juce::roundToInt (juce::jlimit (20.0, 500.0, v))) + " Hz";
            case dsp::opto::emphasisIndex:
            case dsp::opto::colourIndex:
            case dsp::opto::mixIndex:
                return juce::String (juce::roundToInt (juce::jlimit (0.0, 1.0, v) * 100.0)) + "%";
            default:
                return juce::String (v, 2);
        }
    }

    std::optional<float> EffectEditor::optoParseParamText (int paramIndex, const juce::String& raw)
    {
        juce::String s = raw.trim().replace (juce::String::fromUTF8 ("\xe2\x88\x92"), "-");
        if (s.isEmpty())
            return std::nullopt;
        const juce::String lower = s.toLowerCase();
        if (paramIndex == dsp::opto::limitIndex)
        {
            if (lower.contains ("lim") || lower == "1" || lower == "on") return 1.0f;
            if (lower.contains ("comp") || lower == "0" || lower == "off") return 0.0f;
            return std::nullopt;
        }
        juce::String cleaned = lower.replace ("hz", "").replace ("db", "").replace ("%", "").trim();
        char* endPtr = nullptr;
        const double parsed = std::strtod (cleaned.toRawUTF8(), &endPtr);
        if (endPtr == cleaned.toRawUTF8() || *endPtr != '\0' || ! std::isfinite (parsed))
            return std::nullopt;
        const auto& specs = dsp::paramSpecs (dsp::EffectType::optoLeveler);
        if (paramIndex < 0 || static_cast<size_t> (paramIndex) >= specs.size())
            return std::nullopt;
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        if (paramIndex == dsp::opto::emphasisIndex || paramIndex == dsp::opto::colourIndex || paramIndex == dsp::opto::mixIndex)
            return juce::jlimit (sp.min, sp.max, static_cast<float> (parsed / 100.0));
        return juce::jlimit (sp.min, sp.max, static_cast<float> (parsed));
    }


    // ---------------------------------------------------------------------- Mr Transient Shaper v5.1 public helpers
    void EffectEditor::setTransientViewMode (int modeIndex)
    {
        if (transientPresenter != nullptr)
            transientPresenter->setViewMode (modeIndex);
    }

    int EffectEditor::transientViewMode() const noexcept
    {
        return transientPresenter != nullptr ? transientPresenter->viewMode : 0;
    }

    bool EffectEditor::transientIsModelMode() const noexcept
    {
        return transientPresenter != nullptr && transientPresenter->isModelMode();
    }

    bool EffectEditor::commitTransientValueText (const char* paramId, const juce::String& text)
    {
        return transientPresenter != nullptr && transientPresenter->commitValueText (paramId, text);
    }

    void EffectEditor::setTransientHoverBin (std::optional<int> binIndex)
    {
        if (transientPresenter != nullptr)
            transientPresenter->setHoverBin (binIndex);
    }

    std::optional<int> EffectEditor::transientHoverBin() const noexcept
    {
        return transientPresenter != nullptr ? transientPresenter->hoverBin : std::nullopt;
    }

    void EffectEditor::setTransientPreviewSource (TransientDisplaySource src)
    {
        if (transientPresenter != nullptr)
            transientPresenter->setPreviewSource (src);
    }

    EffectEditor::TransientDisplaySource EffectEditor::transientDisplaySource() const noexcept
    {
        return transientPresenter != nullptr ? transientPresenter->displaySource : TransientDisplaySource::unavailable;
    }

    void EffectEditor::setTransientMeasuredBins (const std::vector<TransientBin>& bins, float peakLinear, bool valid)
    {
        if (transientPresenter != nullptr)
            transientPresenter->setMeasuredBins (bins, peakLinear, valid);
    }

    void EffectEditor::clearTransientMeasuredBins()
    {
        if (transientPresenter != nullptr)
            transientPresenter->clearMeasuredBins();
    }

    EffectEditor::TransientModelResult EffectEditor::computeTransientModel (float attack,
                                                                            float sustain,
                                                                            float outputDb,
                                                                            float mix,
                                                                            bool active,
                                                                            TransientDisplaySource source)
    {
        TransientModelResult res;
        if (source == TransientDisplaySource::unavailable)
        {
            res.valid = false;
            return res;
        }
        const int srcIdx = (source == TransientDisplaySource::modelSnareHit) ? 1
                         : (source == TransientDisplaySource::modelSilence) ? 2 : 0;
        const auto& clip = getTsReferenceClip (srcIdx);
        const double atkAmt = std::clamp (static_cast<double> (std::isfinite (attack) ? attack : 0.0f), -1.0, 1.0);
        const double susAmt = std::clamp (static_cast<double> (std::isfinite (sustain) ? sustain : 0.0f), -1.0, 1.0);
        const double outDb  = std::clamp (static_cast<double> (std::isfinite (outputDb) ? outputDb : 0.0f), -12.0, 12.0);
        const double mixAmt = active ? std::clamp (static_cast<double> (std::isfinite (mix) ? mix : 1.0f), 0.0, 1.0) : 0.0;
        const double trim   = std::pow (10.0, outDb / 20.0);
        const double alpha  = tsOnePoleCoef (0.5);

        res.bins.resize (static_cast<size_t> (kTsBins));
        double g = 0.0;
        double pk = 0.0;
        double eIn = 0.0;
        double eOut = 0.0;

        for (int k = 0; k < kTsBins; ++k)
        {
            double low = 0.0, high = 0.0, input = 0.0, best = 0.0;
            const int start = k * kTsSamplesPerBin;
            const int end = start + kTsSamplesPerBin;
            for (int i = start; i < end; ++i)
            {
                const size_t idx = static_cast<size_t> (i);
                const double want = std::clamp (static_cast<double> (clip.atkGap[idx]) * atkAmt
                                                + static_cast<double> (clip.susGap[idx]) * susAmt,
                                                -18.0, 18.0);
                g += (want - g) * alpha;
                const double wetLin = std::pow (10.0, g / 20.0);
                const double dry = static_cast<double> (clip.audio[idx]);
                const double y = dry * ((1.0 - mixAmt) + mixAmt * trim * wetLin);
                const double absY = std::fabs (y);
                if (absY > pk) pk = absY;
                const double absIn = std::fabs (dry);
                if (absIn > input) input = absIn;
                if (y < low) low = y;
                if (y > high) high = y;
                const double tr = active ? g : 0.0;
                if (std::fabs (tr) > std::fabs (best))
                    best = tr;
            }
            eIn = std::max (input, eIn * 0.925);
            eOut = std::max ({ -low, high, eOut * 0.925 });
            res.bins[static_cast<size_t> (k)] = {
                static_cast<float> (low),
                static_cast<float> (high),
                static_cast<float> (eIn),
                static_cast<float> (eOut),
                static_cast<float> (best)
            };
        }

        res.peakLinear = static_cast<float> (pk);
        res.peakDb = pk > 0.0 ? static_cast<float> (20.0 * std::log10 (pk)) : -std::numeric_limits<float>::infinity();
        res.valid = true;
        return res;
    }

    juce::String EffectEditor::formatTransientParamValue (const char* paramId, double value)
    {
        const std::string_view id (paramId != nullptr ? paramId : "");
        if (! std::isfinite (value))
            value = 0.0;
        if (id == "output")
        {
            const bool twoDec = std::abs (value * 10.0 - std::round (value * 10.0)) > 1.0e-4;
            const double rounded = twoDec ? (std::round (value * 100.0) / 100.0) : (std::round (value * 10.0) / 10.0);
            const int decimals = twoDec ? 2 : 1;
            if (std::abs (rounded) < 1.0e-5)
                return juce::String (0.0, 1) + " dB";
            const juce::String sign = rounded > 0.0 ? "+" : "-";
            return sign + juce::String (std::abs (rounded), decimals) + " dB";
        }
        if (id == "mix")
        {
            const int pct = juce::roundToInt (std::clamp (value, 0.0, 1.0) * 100.0);
            return juce::String (pct) + "%";
        }
        // attack / sustain: bipolar -100%..+100%
        const int pct = juce::roundToInt (std::clamp (value, -1.0, 1.0) * 100.0);
        if (pct > 0)
            return "+" + juce::String (pct) + "%";
        if (pct < 0)
            return "-" + juce::String (-pct) + "%";
        return "0%";
    }

    juce::String EffectEditor::formatTransientPeakDb (float peakLinear, bool valid)
    {
        if (! valid)
            return "--";
        if (! std::isfinite (peakLinear) || peakLinear <= 0.0f)
            return tsUtf8Minus() + tsUtf8Infinity() + " dBFS";
        const double db = 20.0 * std::log10 (static_cast<double> (peakLinear));
        if (! std::isfinite (db))
            return tsUtf8Minus() + tsUtf8Infinity() + " dBFS";
        const double r = std::round (db * 10.0) / 10.0;
        if (r > 0.0)
            return "+" + juce::String (r, 1) + " dBFS";
        if (r < 0.0)
            return "-" + juce::String (-r, 1) + " dBFS";
        return "0.0 dBFS";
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
        if (fetPresenter != nullptr)
            fetPresenter->refreshFromModel();
        if (optoPresenter != nullptr)
            optoPresenter->refreshFromModel();
        if (transientPresenter != nullptr)
            transientPresenter->refreshFromModel();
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
        if (optoPresenter != nullptr)
        {
            optoPresenter->onTimerTick();
            if (chrome != nullptr)
                chrome->syncAutomatedValues();
            return;
        }
        if (transientPresenter != nullptr)
        {
            transientPresenter->onTimerSync();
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
                    if (fetPresenter != nullptr)
                        fetPresenter->syncReadoutForParam (c->index);
                }

        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        if (fetPresenter != nullptr)
        {
            const auto* e = effect();
            const bool isBypassed = (e != nullptr && e->bypassed);
            const auto* fx = studio.player().builtInEffect (effectId);
            fetPresenter->onTimerTick (fx, isBypassed);
            return;
        }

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
        if (fetPresenter != nullptr)
        {
            fetPresenter->paint (g, getLocalBounds(), uiScale);
            return;
        }
        if (optoPresenter != nullptr)
        {
            optoPresenter->paint (g, getLocalBounds(), uiScale);
            return;
        }
        if (transientPresenter != nullptr)
        {
            transientPresenter->paint (g, getLocalBounds(), uiScale);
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
        if (fetPresenter != nullptr)
        {
            fetPresenter->layout (getLocalBounds(), uiScale);
            return;
        }
        if (optoPresenter != nullptr)
        {
            optoPresenter->layout (getLocalBounds(), uiScale);
            return;
        }
        if (transientPresenter != nullptr)
        {
            transientPresenter->layout (getLocalBounds(), uiScale);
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
