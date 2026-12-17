#include "MrGranularView.h"

#include "../ui/TablerIcons.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <string>

namespace ms::app
{
    using namespace ui;
    namespace gr = dsp::granular;

    namespace
    {
        constexpr const char* kParamIds[8] {
            "hold", "grainMs", "density", "pitch", "position", "spread", "mix", "seed"
        };

        [[nodiscard]] juce::String utf8Minus()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92");
        }

        [[nodiscard]] juce::Colour fieldSurface() noexcept
        {
            return colour::canvas.interpolatedWith (colour::meterTrack, 0.42f);
        }

        [[nodiscard]] juce::Colour sectionHairline() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.17f);
        }

        [[nodiscard]] juce::Colour strokeLine() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, 0.26f);
        }

        [[nodiscard]] bool parseGranularNumeric (const juce::String& raw, double& outVal)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            s = s.replace ("ms", "").replace ("hz", "").replace ("st", "").replace ("%", "").replace ("+", "").trim();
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
            outVal = val;
            return true;
        }

        struct BodyMetrics
        {
            juce::Rectangle<int> content;
            float ox = 0.0f, oy = 0.0f, sx = 1.0f, sy = 1.0f, s = 1.0f;

            [[nodiscard]] juce::Rectangle<float> rf (float x, float y, float w, float h) const noexcept
            {
                // Logical coordinates (16..944, 79..456) mapped directly inside PluginChrome::contentArea
                const float lx = (x - 16.0f) / 928.0f;
                const float ly = (y - 79.0f) / 377.0f;
                const float lw = w / 928.0f;
                const float lh = h / 377.0f;
                return { ox + lx * content.getWidth(),
                         oy + ly * content.getHeight(),
                         lw * content.getWidth(),
                         lh * content.getHeight() };
            }

            [[nodiscard]] juce::Rectangle<int> ri (float x, float y, float w, float h) const noexcept
            {
                const auto r = rf (x, y, w, h);
                return { juce::roundToInt (r.getX()),
                         juce::roundToInt (r.getY()),
                         std::max (12, juce::roundToInt (r.getWidth())),
                         std::max (12, juce::roundToInt (r.getHeight())) };
            }

            [[nodiscard]] juce::Rectangle<int> sqCentered (float cx, float cy, float size) const noexcept
            {
                const float lx = (cx - 16.0f) / 928.0f;
                const float ly = (cy - 79.0f) / 377.0f;
                const int d = std::max (26, juce::roundToInt (size * s));
                return juce::Rectangle<int> (d, d).withCentre ({
                    juce::roundToInt (ox + lx * content.getWidth()),
                    juce::roundToInt (oy + ly * content.getHeight()) });
            }
        };

        [[nodiscard]] BodyMetrics computeBodyMetrics (juce::Rectangle<int> bounds, const PluginChrome* chrome, float cs) noexcept
        {
            BodyMetrics m;
            if (chrome != nullptr)
            {
                auto area = chrome->contentArea (bounds, cs);
                const int insetX = std::max (2, juce::roundToInt (4.0f * cs));
                area = area.withTrimmedLeft (insetX).withTrimmedRight (insetX);
                m.content = area;
            }
            else
            {
                m.content = bounds.reduced (16, 79);
            }
            m.ox = static_cast<float> (m.content.getX());
            m.oy = static_cast<float> (m.content.getY());
            m.sx = static_cast<float> (m.content.getWidth()) / 928.0f;
            m.sy = static_cast<float> (m.content.getHeight()) / 377.0f;
            m.s  = std::min (m.sx, m.sy);
            return m;
        }
    }

    // =========================================================================
    // Local v5.1 Knob LookAndFeel (pure semantic tokens, bipolar Pitch arc)
    // =========================================================================
    struct MrGranularView::KnobLookAndFeel final : public juce::LookAndFeel_V4
    {
        explicit KnobLookAndFeel (MrGranularView& o) : owner (o) {}

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                               float startAngle, float endAngle, juce::Slider& s) override
        {
            const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
            const float side = std::min (bounds.getWidth(), bounds.getHeight());
            const float arcR = side * (31.0f / 80.0f);
            const float scale = arcR / 31.0f;
            const auto centre = bounds.getCentre();
            const float angle = startAngle + pos * (endAngle - startAngle);
            const int paramIdx = static_cast<int> (s.getProperties().getWithDefault ("granParamIndex", 1));
            const bool bipolar = (paramIdx == gr::pPitch);
            const auto activeCol = owner.semanticColourForParam (paramIdx);

            const auto& lk = currentLook();
            const juce::Colour dialBase = colour::control.interpolatedWith (colour::text, lk.dark ? 0.035f : -0.02f);
            const juce::Colour shade = colour::canvas.darker (lk.dark ? 0.65f : 0.22f);
            const juce::Colour ringBg = colour::panel.interpolatedWith (colour::text, 0.24f);
            const juce::Colour minorTickCol = strokeLine();
            const juce::Colour majorTickCol = colour::textDim;

            // 1. 28 radial perimeter ticks (reduced at compact scales)
            const int totalTicks = side < 54.0f ? 8 : 28;
            const int majorStride = side < 54.0f ? 2 : 4;
            for (int k = 0; k <= totalTicks; ++k)
            {
                const bool major = (k % majorStride == 0);
                const float frac = static_cast<float> (k) / static_cast<float> (totalTicks);
                const float ta = startAngle + frac * (endAngle - startAngle);
                const float rIn  = arcR + 3.0f * scale;
                const float rOut = arcR + (major ? 7.0f : 5.0f) * scale;
                g.setColour (major ? majorTickCol : minorTickCol);
                g.drawLine ({ centre.getPointOnCircumference (rIn, ta),
                              centre.getPointOnCircumference (rOut, ta) },
                            std::max (0.65f, (major ? 1.4f : 0.95f) * scale));
            }

            // 2. 278-degree track arc and value arc (bipolar from 12 o'clock for Pitch)
            const float arcStroke = std::max (1.7f, 3.6f * scale);
            {
                juce::Path track;
                track.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
                g.setColour (ringBg);
                g.strokePath (track, juce::PathStrokeType (arcStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            const float originAngle = bipolar ? (0.5f * (startAngle + endAngle)) : startAngle;
            if (std::abs (angle - originAngle) > 0.01f)
            {
                juce::Path valArc;
                valArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f,
                                      std::min (originAngle, angle), std::max (originAngle, angle), true);
                g.setColour (activeCol);
                g.strokePath (valArc, juce::PathStrokeType (arcStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // 3. Cast shadow, metallic bevel & radial dome
            {
                const float shR = arcR * 0.96f;
                const auto shC = centre.translated (0.0f, 2.8f * scale);
                juce::ColourGradient shGrad (shade.withAlpha (lk.dark ? 0.80f : 0.24f), shC.x, shC.y,
                                             shade.withAlpha (0.0f), shC.x + shR, shC.y, true);
                g.setGradientFill (shGrad);
                g.fillEllipse (juce::Rectangle<float> (shR * 2.0f, shR * 2.0f).withCentre (shC));
            }
            {
                const float outerR = arcR * 0.87f;
                g.setColour (shade);
                g.fillEllipse (juce::Rectangle<float> (outerR * 2.0f, outerR * 2.0f).withCentre (centre));

                const float bevelR = arcR * 0.83f;
                juce::ColourGradient bevelGrad (dialBase.interpolatedWith (colour::text, 0.36f), centre.x, centre.y - bevelR,
                                                dialBase.interpolatedWith (colour::text, 0.20f), centre.x, centre.y + bevelR, false);
                bevelGrad.addColour (0.35, dialBase.interpolatedWith (colour::text, 0.08f));
                bevelGrad.addColour (0.68, dialBase.interpolatedWith (shade, 0.52f));
                g.setGradientFill (bevelGrad);
                g.fillEllipse (juce::Rectangle<float> (bevelR * 2.0f, bevelR * 2.0f).withCentre (centre));

                const float faceR = arcR * 0.74f;
                juce::ColourGradient faceGrad (dialBase.brighter (lk.dark ? 0.14f : 0.32f),
                                               centre.x - faceR * 0.12f, centre.y - faceR * 0.44f,
                                               dialBase.interpolatedWith (shade, lk.dark ? 0.45f : 0.18f),
                                               centre.x + faceR * 0.65f, centre.y + faceR * 0.72f, true);
                faceGrad.addColour (0.50, dialBase);
                g.setGradientFill (faceGrad);
                g.fillEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre));
                g.setColour (shade.withAlpha (0.85f));
                g.drawEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre), std::max (0.6f, 0.8f * scale));

                const float rimR = arcR * 0.70f;
                g.setColour (dialBase.interpolatedWith (colour::text, 0.12f));
                g.drawEllipse (juce::Rectangle<float> (rimR * 2.0f, rimR * 2.0f).withCentre (centre), std::max (0.5f, 0.8f * scale));
            }

            // 4. High-contrast pointer line & arc endpoint dot
            {
                const auto p0 = centre.getPointOnCircumference (arcR * 0.27f, angle);
                const auto p1 = centre.getPointOnCircumference (arcR * 0.65f, angle);
                g.setColour (shade.withAlpha (0.90f));
                g.drawLine ({ p0, p1 }, std::max (1.7f, 3.6f * scale));
                g.setColour (colour::text);
                g.drawLine ({ p0, p1 }, std::max (1.2f, 2.5f * scale));

                const auto dotPt = centre.getPointOnCircumference (arcR, angle);
                const float dotR = std::max (1.6f, 2.45f * scale);
                g.setColour (activeCol);
                g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt));
            }

            // 5. Keyboard focus ring
            if (s.hasKeyboardFocus (false))
            {
                const float focusR = arcR + 8.5f * scale;
                g.setColour (colour::accent);
                g.drawEllipse (juce::Rectangle<float> (focusR * 2.0f, focusR * 2.0f).withCentre (centre), std::max (1.4f, 1.8f * scale));
            }
        }

        MrGranularView& owner;
    };

    // =========================================================================
    // Hold / Release Button (lock / lockOpen icon + non-color text distinction)
    // =========================================================================
    struct MrGranularView::HoldButton final : public juce::Button
    {
        explicit HoldButton (MrGranularView& o) : juce::Button ("Hold"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Capture Hold");
            setTooltip ("Freeze the bounded 2.0 s capture ring buffer while grains continue playing (Space/Enter toggles)");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = std::min (r.getWidth() / 126.0f, r.getHeight() / 31.0f);
            const float rad = std::clamp (7.0f * s, 3.5f, 11.0f);
            const bool hold = owner.paramVal ("hold") >= 0.5f;
            const auto stCol = owner.stateAccentColour();

            const auto bg = hold
                ? (down ? stCol.darker (0.14f) : stCol)
                : (down ? colour::controlDown : (highlighted ? colour::controlHover : colour::raised));
            const auto border = hasKeyboardFocus (false) ? colour::accent : (hold ? stCol : strokeLine());
            const auto ink = hold ? colour::onAccent : colour::text;

            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (border);
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const float iconSz = std::clamp (16.5f * s, 10.0f, 22.0f);
            const float iconX = r.getX() + std::max (7.0f, 12.0f * s);
            const auto iconBox = juce::Rectangle<float> (iconX, r.getCentreY() - iconSz * 0.5f, iconSz, iconSz);
            tabler::draw (g, hold ? tabler::Icon::lock : tabler::Icon::lockOpen, iconBox, ink, 1.8f);

            g.setColour (ink);
            g.setFont (font (std::clamp (13.4f * s, 8.5f, 19.0f), Weight::semibold));
            const auto textBox = juce::Rectangle<float> (iconBox.getRight() + 4.0f * s, r.getY(),
                                                         std::max (14.0f, r.getRight() - iconBox.getRight() - 8.0f * s),
                                                         r.getHeight());
            g.drawFittedText (hold ? "Release" : "Hold", textBox.toNearestInt(), juce::Justification::centred, 1, 0.72f);
        }

        MrGranularView& owner;
    };

    // =========================================================================
    // New Seed Button (deterministic LCG roll without altering capture)
    // =========================================================================
    struct MrGranularView::NewSeedButton final : public juce::Button
    {
        explicit NewSeedButton (MrGranularView& o) : juce::Button ("New Seed"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("New Seed");
            setTooltip ("Roll a new deterministic random seed without altering the captured buffer");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = std::min (r.getWidth() / 108.0f, r.getHeight() / 31.0f);
            const float rad = std::clamp (6.0f * s, 3.5f, 10.0f);

            const auto bg = down ? colour::controlDown : (highlighted ? colour::controlHover : colour::raised);
            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : strokeLine());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const float iconSz = std::clamp (15.5f * s, 9.5f, 20.0f);
            const float iconX = r.getX() + std::max (6.0f, 10.0f * s);
            const auto iconBox = juce::Rectangle<float> (iconX, r.getCentreY() - iconSz * 0.5f, iconSz, iconSz);
            tabler::draw (g, tabler::Icon::refresh, iconBox, colour::text, 1.8f);

            g.setColour (colour::text);
            g.setFont (font (std::clamp (12.8f * s, 8.2f, 18.0f), Weight::semibold));
            const auto textBox = juce::Rectangle<float> (iconBox.getRight() + 3.0f * s, r.getY(),
                                                         std::max (14.0f, r.getRight() - iconBox.getRight() - 6.0f * s),
                                                         r.getHeight());
            g.drawFittedText ("New Seed", textBox.toNearestInt(), juce::Justification::centred, 1, 0.72f);
        }

        MrGranularView& owner;
    };

    // =========================================================================
    // Accessible Direct-Entry Value Readout Pill (knobs + Seed)
    // =========================================================================
    struct MrGranularView::ValueReadout final : public juce::Component, public juce::SettableTooltipClient
    {
        ValueReadout (MrGranularView& o, int idx) : owner (o), paramIndex (idx)
        {
            const auto& sp = gr::specs()[static_cast<size_t> (idx)];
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
            const bool isSeed = (paramIndex == gr::pSeed);
            const float s = std::min (r.getWidth() / (isSeed ? 72.0f : 92.0f), r.getHeight() / (isSeed ? 31.0f : 26.0f));
            const float rad = std::clamp (6.0f * s, 3.5f, 10.0f);

            g.setColour (fieldSurface());
            g.fillRoundedRectangle (r, rad);
            const bool focused = hasKeyboardFocus (true) || (inlineEditor != nullptr && inlineEditor->isVisible());
            g.setColour (focused ? colour::accent : (hovered || isSeed ? strokeLine() : sectionHairline()));
            g.drawRoundedRectangle (r.reduced (0.5f), rad, focused ? 1.5f : 1.0f);

            if (inlineEditor != nullptr && inlineEditor->isVisible())
                return;

            const auto& lk = currentLook();
            const auto baseCol = owner.semanticColourForParam (paramIndex);
            const auto ink = owner.bypassed
                ? colour::textDim
                : baseCol.interpolatedWith (colour::text, lk.dark ? 0.24f : 0.14f);

            g.setColour (ink);
            g.setFont (monoFont (std::clamp ((isSeed ? 14.0f : 13.4f) * s, 8.2f, 20.5f)));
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

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            dismissEditor();
            const auto& sp = gr::specs()[static_cast<size_t> (paramIndex)];
            owner.setParamVal (sp.id, sp.defaultValue, true);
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

            const float s = std::min (static_cast<float> (getWidth()) / 86.0f, static_cast<float> (getHeight()) / 26.0f);
            inlineEditor->setFont (monoFont (std::clamp (13.0f * s, 8.5f, 19.5f)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, fieldSurface());
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
            inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
            inlineEditor->setBounds (getLocalBounds().reduced (2, 1));

            const float curVal = owner.paramVal (kParamIds[paramIndex]);
            const bool oneDec = (paramIndex == gr::pDensity || paramIndex == gr::pPitch);
            inlineEditor->setText (oneDec ? juce::String (curVal, 1) : juce::String (juce::roundToInt (curVal)), false);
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

        MrGranularView& owner;
        int paramIndex = 1;
        bool hovered = false;
        juce::String text;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // =========================================================================
    // Interactive 64-Bin Mirrored Capture Waveform & Scan Window
    // =========================================================================
    struct MrGranularView::CaptureCanvas final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit CaptureCanvas (MrGranularView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Capture waveform and grain scan window");
            setDescription ("Drag horizontally to adjust Position (0% right, 100% left). Shift-drag to adjust Spread. Escape cancels.");
            setTooltip ("Drag horizontally to set Position; Shift-drag to set Spread (Escape cancels)");
        }

        [[nodiscard]] juce::Rectangle<float> plotBounds() const noexcept
        {
            // Local well is (28, 123, 635 x 160); SVG plot is (40, 132, 611 x 126) -> local (12, 9, 611 x 126)
            const auto r = getLocalBounds().toFloat();
            const float sx = r.getWidth() / 635.0f;
            const float sy = r.getHeight() / 160.0f;
            return { 12.0f * sx, 9.0f * sy, std::max (20.0f, 611.0f * sx), std::max (16.0f, 126.0f * sy) };
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float sx = r.getWidth() / 635.0f;
            const float sy = r.getHeight() / 160.0f;
            const float s = std::min (sx, sy);
            const float rad = std::clamp (currentLook().radius * s, 4.0f, 12.0f);

            const auto field = fieldSurface();
            const auto gridMajor = field.interpolatedWith (colour::text, 0.13f);
            const auto gridMinor = field.interpolatedWith (colour::text, 0.054f);
            const auto gridHoriz = field.interpolatedWith (colour::text, 0.068f);

            g.setColour (field);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const auto plot = plotBounds();
            const float X = plot.getX(), Y = plot.getY(), W = plot.getWidth(), H = plot.getHeight();
            const float cy = plot.getCentreY();
            const float halfH = H * (57.0f / 126.0f);

            // 1. Vertical time grid (16 subdivisions, major every 4) & horizontal reference lines
            for (int i = 0; i <= 16; ++i)
            {
                const bool major = (i % 4 == 0);
                if (! major && s < 0.70f)
                    continue;
                const float gx = X + (static_cast<float> (i) / 16.0f) * W;
                g.setColour (major ? gridMajor : gridMinor);
                g.drawLine (gx, Y, gx, plot.getBottom(), 1.0f);
            }
            for (int j : { -1, 0, 1 })
            {
                const float gy = cy + static_cast<float> (j) * (H * 0.246f);
                g.setColour (j == 0 ? strokeLine() : gridHoriz);
                g.drawLine (X, gy, X + W, gy, 1.0f);
            }

            const auto& tel = owner.activeTelemetry();
            const bool hold = owner.paramVal ("hold") >= 0.5f;
            const bool hasAudio = tel.hasCapture;
            const bool missing = hold && ! hasAudio;
            const float spanSec = (hasAudio && tel.capturedSeconds > 0.05f)
                ? std::clamp (tel.capturedSeconds, 0.1f, std::max (0.1f, tel.bufferSeconds))
                : std::max (0.1f, tel.bufferSeconds);

            // 2. Bottom time axis labels (maps partial captures to their actual duration!)
            g.setFont (monoFont (std::clamp (11.0f * s, 7.2f, 15.0f)));
            for (int i = 0; i <= 4; ++i)
            {
                if (s < 0.70f && (i == 1 || i == 3))
                    continue;
                const float tx = X + (static_cast<float> (i) / 4.0f) * W;
                const float secBack = spanSec * (1.0f - static_cast<float> (i) * 0.25f);
                const juce::String lbl = (i == 4) ? juce::String ("0 s")
                                                  : (utf8Minus() + juce::String (secBack, 1) + " s");
                const auto just = i == 0 ? juce::Justification::centredLeft
                                : i == 4 ? juce::Justification::centredRight
                                         : juce::Justification::centred;
                const float boxW = 48.0f * sx;
                const float boxX = i == 0 ? tx : (i == 4 ? tx - boxW : tx - boxW * 0.5f);
                g.setColour (colour::textDim);
                g.drawText (lbl, juce::Rectangle<float> (boxX, plot.getBottom() + 4.0f * sy, boxW, 15.0f * sy), just, false);
            }

            if (hasAudio)
            {
                const auto upperCol = owner.waveUpperColour();
                const auto lowerCol = owner.waveLowerColour();
                const auto stateCol = owner.stateAccentColour();

                // 3. Mirrored 64-bin capture envelope (bin 0 oldest left -> bin 63 newest right)
                auto buildWave = [&] (float sign, juce::Colour strokeCol, juce::Colour gradTop, juce::Colour gradBot)
                {
                    juce::Path fill, edge;
                    fill.startNewSubPath (X, cy);
                    const float y0 = cy + sign * std::clamp (tel.envelope[0], 0.0f, 1.0f) * halfH;
                    edge.startNewSubPath (X, y0);
                    fill.lineTo (X, y0);

                    for (int k = 0; k < gr::waveformBins; ++k)
                    {
                        const float amp = std::clamp (tel.envelope[static_cast<size_t> (k)], 0.0f, 1.0f);
                        const float px = X + ((static_cast<float> (k) + 0.5f) / static_cast<float> (gr::waveformBins)) * W;
                        const float py = cy + sign * amp * halfH;
                        edge.lineTo (px, py);
                        fill.lineTo (px, py);
                    }
                    const float yLast = cy + sign * std::clamp (tel.envelope[gr::waveformBins - 1], 0.0f, 1.0f) * halfH;
                    edge.lineTo (X + W, yLast);
                    fill.lineTo (X + W, yLast);
                    fill.lineTo (X + W, cy);
                    fill.closeSubPath();

                    juce::ColourGradient grad (gradTop, X, cy - halfH, gradBot, X, cy + halfH, false);
                    g.setGradientFill (grad);
                    g.fillPath (fill);

                    g.setColour (strokeCol);
                    g.strokePath (edge, juce::PathStrokeType (std::max (1.0f, 1.25f * s),
                                                              juce::PathStrokeType::curved,
                                                              juce::PathStrokeType::rounded));
                };

                {
                    juce::Graphics::ScopedSaveState clipState (g);
                    g.reduceClipRegion (plot.toNearestInt());

                    buildWave (-1.0f, upperCol, upperCol.withAlpha (0.84f), upperCol.withAlpha (0.28f));
                    buildWave (+1.0f, lowerCol, lowerCol.withAlpha (0.28f), lowerCol.withAlpha (0.86f));

                    // Subtle vertical bin ribs + crisp baseline separator
                    g.setColour (field.withAlpha (0.60f));
                    for (int k = 0; k < gr::waveformBins; ++k)
                    {
                        const float amp = std::clamp (tel.envelope[static_cast<size_t> (k)], 0.0f, 1.0f);
                        const float px = X + ((static_cast<float> (k) + 0.5f) / static_cast<float> (gr::waveformBins)) * W;
                        g.drawLine (px, cy - amp * halfH, px, cy + amp * halfH, std::max (0.8f, 1.4f * s));
                    }
                    g.setColour (field);
                    g.drawLine (X, cy, X + W, cy, std::max (1.0f, 1.4f * s));
                }

                // 4. Shaded Grain Scan Selection Region (Position center + Spread half-span)
                const auto sel = MrGranularView::computeScanSelection (owner.paramVal ("position"), owner.paramVal ("spread"));
                const float cx = X + sel.centerNorm * W;
                const float lo = X + sel.leftNorm * W;
                const float hi = X + sel.rightNorm * W;

                if (hi - lo > 0.5f)
                {
                    g.setColour (stateCol.withAlpha (0.12f));
                    g.fillRoundedRectangle (juce::Rectangle<float> (lo, Y + 1.0f, hi - lo, H - 1.0f), 2.0f * s);

                    const float dash[2] { std::max (2.0f, 3.0f * s), std::max (2.5f, 4.0f * s) };
                    for (float ex : { lo, hi })
                    {
                        juce::Path vline;
                        vline.startNewSubPath (ex, Y + 1.0f);
                        vline.lineTo (ex, plot.getBottom());
                        juce::Path stroked;
                        juce::PathStrokeType (std::max (1.0f, 1.2f * s)).createDashedStroke (stroked, vline, dash, 2);
                        g.setColour (stateCol);
                        g.fillPath (stroked);

                        // Side edge grip pills centered on baseline
                        const float gw = std::max (2.5f, 4.0f * s);
                        const float gh = std::max (8.0f, 14.0f * sy);
                        g.fillRoundedRectangle (ex - gw * 0.5f, cy - gh * 0.5f, gw, gh, gw * 0.5f);
                    }
                    g.setColour (stateCol);
                    g.drawLine (lo, Y + 1.0f, hi, Y + 1.0f, std::max (1.0f, 1.3f * s));
                    g.drawLine (lo, plot.getBottom(), hi, plot.getBottom(), std::max (1.0f, 1.3f * s));
                }

                // Independent center marker line + top triangle + baseline dot
                g.setColour (colour::text);
                g.drawLine (cx, Y + 1.0f, cx, plot.getBottom(), std::max (1.1f, 1.35f * s));

                juce::Path tri;
                const float tw = std::max (3.5f, 5.0f * s);
                const float th = std::max (4.0f, 6.0f * s);
                tri.startNewSubPath (cx - tw, Y + 1.0f);
                tri.lineTo (cx + tw, Y + 1.0f);
                tri.lineTo (cx, Y + 1.0f + th);
                tri.closeSubPath();
                g.fillPath (tri);

                const float dr = std::max (2.2f, 3.2f * s);
                g.fillEllipse (cx - dr, cy - dr, dr * 2.0f, dr * 2.0f);
                g.setColour (field);
                g.drawEllipse (cx - dr, cy - dr, dr * 2.0f, dr * 2.0f, std::max (0.8f, 1.0f * s));
            }
            else
            {
                // Empty / Missing capture inset card
                const auto msgBox = juce::Rectangle<float> (93.0f * sx, 42.0f * sy, 449.0f * sx, 66.0f * sy);
                const float mRad = std::clamp (9.0f * s, 5.0f, 14.0f);
                g.setColour (colour::raised);
                g.fillRoundedRectangle (msgBox, mRad);
                g.setColour (missing ? colour::warning : sectionHairline());
                g.drawRoundedRectangle (msgBox.reduced (0.5f), mRad, 1.0f);

                g.setColour (missing ? colour::warning : colour::text);
                g.setFont (font (std::clamp (14.5f * s, 9.5f, 20.0f), Weight::semibold));
                g.drawText (missing ? "Capture missing" : "Waiting for audio",
                            msgBox.withTrimmedTop (8.0f * sy).removeFromTop (24.0f * sy).toNearestInt(),
                            juce::Justification::centred, true);

                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (12.0f * s, 8.2f, 16.0f), Weight::medium));
                g.drawText (missing ? "Release Hold to capture the next incoming signal."
                                    : "Play audio through this channel to fill the ring.",
                            msgBox.withTrimmedTop (32.0f * sy).removeFromTop (24.0f * sy).toNearestInt(),
                            juce::Justification::centred, true);
            }
        }

        void mouseMove (const juce::MouseEvent&) override
        {
            setMouseCursor (owner.activeTelemetry().hasCapture
                                ? juce::MouseCursor::LeftRightResizeCursor
                                : juce::MouseCursor::NormalCursor);
        }

        void mouseDown (const juce::MouseEvent& ev) override
        {
            grabKeyboardFocus();
            if (! owner.activeTelemetry().hasCapture)
                return;
            owner.beginWaveDrag (ev.mods.isShiftDown());
            applyPointer (ev.position.x);
        }

        void mouseDrag (const juce::MouseEvent& ev) override
        {
            if (owner.isWaveDragging())
                applyPointer (ev.position.x);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (owner.isWaveDragging())
                owner.endWaveDrag (false);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey && owner.isWaveDragging())
            {
                owner.endWaveDrag (true);
                return true;
            }
            const bool shift = k.getModifiers().isShiftDown();
            if (k == juce::KeyPress::leftKey)
            {
                owner.stepParamByKey (shift ? gr::pSpread : gr::pPosition, shift ? -1 : +1, false);
                return true;
            }
            if (k == juce::KeyPress::rightKey)
            {
                owner.stepParamByKey (shift ? gr::pSpread : gr::pPosition, shift ? +1 : -1, false);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void applyPointer (float localX)
        {
            const auto p = plotBounds();
            const float normX = std::clamp ((localX - p.getX()) / std::max (1.0f, p.getWidth()), 0.0f, 1.0f);
            owner.updateWaveDrag (normX);
        }

        MrGranularView& owner;
    };

    // =========================================================================
    // Read-Only Normalized Hann Grain Window Plot
    // =========================================================================
    struct MrGranularView::GrainWindowPlot final : public juce::Component
    {
        explicit GrainWindowPlot (MrGranularView& o) : owner (o)
        {
            setInterceptsMouseClicks (false, false);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float sx = r.getWidth() / 230.0f;
            const float sy = r.getHeight() / 78.0f;
            const float s = std::min (sx, sy);
            const float rad = std::clamp (7.0f * s, 4.0f, 11.0f);

            const auto field = fieldSurface();
            const auto gridCol = field.interpolatedWith (colour::text, 0.13f);
            const auto mintCol = owner.mintColour();

            g.setColour (field);
            g.fillRoundedRectangle (r, rad);
            g.setColour (colour::line);
            g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.0f);

            const float gX = 11.0f * sx;
            const float gW = 208.0f * sx;
            const float topY = 10.0f * sy;
            const float baseY = 62.0f * sy;
            const float ampH = 47.0f * sy;

            g.setColour (gridCol);
            for (float frac : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
                g.drawLine (gX + frac * gW, topY, gX + frac * gW, baseY, 1.0f);
            g.drawLine (gX, baseY - ampH * 0.5f, gX + gW, baseY - ampH * 0.5f, 1.0f);
            g.drawLine (gX, baseY, gX + gW, baseY, 1.0f);

            juce::Path curve, fill;
            constexpr int N = 64;
            fill.startNewSubPath (gX, baseY);
            for (int i = 0; i <= N; ++i)
            {
                const float u = static_cast<float> (i) / static_cast<float> (N);
                const float hann = 0.5f * (1.0f - std::cos (2.0f * juce::MathConstants<float>::pi * u));
                const float px = gX + u * gW;
                const float py = baseY - hann * ampH;
                if (i == 0) curve.startNewSubPath (px, py);
                else        curve.lineTo (px, py);
                fill.lineTo (px, py);
            }
            fill.lineTo (gX + gW, baseY);
            fill.closeSubPath();

            juce::ColourGradient grad (mintCol.withAlpha (0.36f), gX, baseY - ampH,
                                       mintCol.withAlpha (0.04f), gX, baseY, false);
            g.setGradientFill (grad);
            g.fillPath (fill);

            g.setColour (mintCol);
            g.strokePath (curve, juce::PathStrokeType (std::max (1.3f, 2.0f * s),
                                                       juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));

            const float dotR = std::max (2.0f, 3.0f * s);
            for (float u : { 0.0f, 0.5f, 1.0f })
            {
                const float hann = 0.5f * (1.0f - std::cos (2.0f * juce::MathConstants<float>::pi * u));
                const float dx = gX + u * gW;
                const float dy = baseY - hann * ampH;
                g.setColour (mintCol);
                g.fillEllipse (dx - dotR, dy - dotR, dotR * 2.0f, dotR * 2.0f);
                g.setColour (field);
                g.drawEllipse (dx - dotR, dy - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.8f, 1.0f * s));
            }
        }

        MrGranularView& owner;
    };

    // =========================================================================
    // Static Pure Helpers
    // =========================================================================
    MrGranularView::ScanSelection MrGranularView::computeScanSelection (float positionPct, float spreadPct) noexcept
    {
        const float c = 1.0f - std::clamp (positionPct, 0.0f, 100.0f) * 0.01f;
        const float half = 0.25f * std::clamp (spreadPct, 0.0f, 100.0f) * 0.01f;
        return { c, std::max (0.0f, c - half), std::min (1.0f, c + half) };
    }

    int MrGranularView::nextDeterministicSeed (int currentSeed) noexcept
    {
        return 1 + ((std::max (1, currentSeed) * 1103 + 7919) % 9999);
    }

    juce::String MrGranularView::formatParamValue (int paramIndex, double value)
    {
        switch (paramIndex)
        {
            case gr::pGrainMs:
                return juce::String (juce::roundToInt (value)) + " ms";
            case gr::pDensity:
                return juce::String (value, 1) + " Hz";
            case gr::pPitch:
            {
                if (std::abs (value) < 0.05)
                    return "0.0 st";
                return (value > 0.0 ? juce::String ("+") : utf8Minus()) + juce::String (std::abs (value), 1) + " st";
            }
            case gr::pPosition:
            case gr::pSpread:
            case gr::pMix:
                return juce::String (juce::roundToInt (value)) + "%";
            case gr::pSeed:
                return juce::String (juce::roundToInt (std::clamp (value, 1.0, 9999.0)));
            case gr::pHold:
                return value >= 0.5 ? "Frozen" : "Live";
            default:
                return juce::String (value, 1);
        }
    }

    // =========================================================================
    // Constructor & Destructor (Chrome attached BEFORE setSize & explicit layout!)
    // =========================================================================
    MrGranularView::MrGranularView (Studio& s, model::Id id)
        : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        knobLnf = std::make_unique<KnobLookAndFeel> (*this);

        // 1. Create and attach shared PluginChrome FIRST so resized() never runs with chrome == nullptr
        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrGranular, defaultWidth, defaultHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->attachToHost();

        // 2. Construct and attach all body components
        holdBtn = std::make_unique<HoldButton> (*this);
        holdBtn->onClick = [this] { toggleHold(); };
        addAndMakeVisible (*holdBtn);

        rollSeedBtn = std::make_unique<NewSeedButton> (*this);
        rollSeedBtn->onClick = [this] { rollNewSeed(); };
        addAndMakeVisible (*rollSeedBtn);

        captureCanvas = std::make_unique<CaptureCanvas> (*this);
        addAndMakeVisible (*captureCanvas);

        windowPlot = std::make_unique<GrainWindowPlot> (*this);
        addAndMakeVisible (*windowPlot);

        grainKnob.setRange    (15.0,  400.0, 1.0);
        densityKnob.setRange  ( 1.0,   40.0, 0.5);
        pitchKnob.setRange    (-24.0,  24.0, 0.5);
        positionKnob.setRange ( 0.0,  100.0, 1.0);
        spreadKnob.setRange   ( 0.0,  100.0, 1.0);
        mixKnob.setRange      ( 0.0,  100.0, 1.0);

        grainKnob.setTooltip    ("Grain duration (15 to 400 ms; double-click resets to 90 ms)");
        densityKnob.setTooltip  ("Grain trigger density (1.0 to 40.0 Hz; double-click resets to 12.0 Hz)");
        pitchKnob.setTooltip    ("Grain playback pitch shift (-24.0 to +24.0 st; double-click resets to 0.0 st)");
        positionKnob.setTooltip ("Scan offset back from newest audio (0% latest to 100% oldest)");
        spreadKnob.setTooltip   ("Random scatter range around scan Position (0% to 100%)");
        mixKnob.setTooltip      ("Dry/wet granular cloud mix (0% to 100%)");

        wireKnob (grainKnob,    gr::pGrainMs,  "grainMs",  90.0);
        wireKnob (densityKnob,  gr::pDensity,  "density",  10.0);
        wireKnob (pitchKnob,    gr::pPitch,    "pitch",     0.0);
        wireKnob (positionKnob, gr::pPosition, "position",  0.0);
        wireKnob (spreadKnob,   gr::pSpread,   "spread",    0.0);
        wireKnob (mixKnob,      gr::pMix,      "mix",       0.0);

        for (int i = gr::pGrainMs; i <= gr::pSeed; ++i)
        {
            readouts[static_cast<size_t> (i)] = std::make_unique<ValueReadout> (*this, i);
            addAndMakeVisible (*readouts[static_cast<size_t> (i)]);
        }

        // Logical keyboard focus order
        holdBtn->setExplicitFocusOrder (10);
        captureCanvas->setExplicitFocusOrder (11);
        readouts[gr::pSeed]->setExplicitFocusOrder (12);
        rollSeedBtn->setExplicitFocusOrder (13);
        grainKnob.setExplicitFocusOrder (14);
        readouts[gr::pGrainMs]->setExplicitFocusOrder (15);
        densityKnob.setExplicitFocusOrder (16);
        readouts[gr::pDensity]->setExplicitFocusOrder (17);
        pitchKnob.setExplicitFocusOrder (18);
        readouts[gr::pPitch]->setExplicitFocusOrder (19);
        positionKnob.setExplicitFocusOrder (20);
        readouts[gr::pPosition]->setExplicitFocusOrder (21);
        spreadKnob.setExplicitFocusOrder (22);
        readouts[gr::pSpread]->setExplicitFocusOrder (23);
        mixKnob.setExplicitFocusOrder (24);
        readouts[gr::pMix]->setExplicitFocusOrder (25);

        // 3. Set size AFTER all children and PluginChrome are attached, and explicitly execute one complete layout
        setSize (defaultWidth, defaultHeight);
        resized();

        studio.addListener (this);
        refresh();
        startTimerHz (20);
    }

    MrGranularView::~MrGranularView()
    {
        stopTimer();
        studio.removeListener (this);
        for (int i = gr::pGrainMs; i <= gr::pMix; ++i)
            if (auto* k = knobForParam (i))
                k->setLookAndFeel (nullptr);
    }

    // =========================================================================
    // Model, Telemetry & Semantic Colour Helpers
    // =========================================================================
    model::Effect* MrGranularView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    const model::Effect* MrGranularView::effect() const
    {
        return studio.project().findEffect (effectId);
    }

    int MrGranularView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    const gr::Telemetry& MrGranularView::activeTelemetry() const noexcept
    {
        return usePreviewTel ? previewTel : liveTel;
    }

    void MrGranularView::setPreviewTelemetry (const gr::Telemetry& t)
    {
        previewTel = t;
        usePreviewTel = true;
        if (captureCanvas != nullptr)
            captureCanvas->repaint();
        repaint();
    }

    juce::Colour MrGranularView::movementColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return currentLook().dark ? colour::band2 : colour::band2.interpolatedWith (colour::text, 0.25f);
    }

    juce::Colour MrGranularView::mintColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return currentLook().dark ? colour::band5 : colour::band5.interpolatedWith (colour::text, 0.32f);
    }

    juce::Colour MrGranularView::stateAccentColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        const bool hold = paramVal ("hold") >= 0.5f;
        const bool missing = hold && ! activeTelemetry().hasCapture;
        if (missing)
            return currentLook().dark ? colour::band6 : colour::band6.interpolatedWith (colour::text, 0.32f);
        if (hold)
            return mintColour();
        return colour::accent;
    }

    juce::Colour MrGranularView::waveUpperColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return colour::accent.interpolatedWith (movementColour(), 0.38f);
    }

    juce::Colour MrGranularView::waveLowerColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        const auto blue = currentLook().dark ? colour::band3 : colour::band3.interpolatedWith (colour::text, 0.20f);
        return blue.interpolatedWith (movementColour(), 0.23f);
    }

    juce::Colour MrGranularView::semanticColourForParam (int paramIndex) const noexcept
    {
        if (bypassed)
            return colour::textDim;
        if (paramIndex == gr::pPosition || paramIndex == gr::pSpread)
            return movementColour();
        if (paramIndex == gr::pMix)
            return mintColour();
        return colour::accent; // Grain Size, Density, Pitch, Seed
    }

    ui::Knob* MrGranularView::knobForParam (int paramIndex) noexcept
    {
        switch (paramIndex)
        {
            case gr::pGrainMs:  return &grainKnob;
            case gr::pDensity:  return &densityKnob;
            case gr::pPitch:    return &pitchKnob;
            case gr::pPosition: return &positionKnob;
            case gr::pSpread:   return &spreadKnob;
            case gr::pMix:      return &mixKnob;
            default:            return nullptr;
        }
    }

    float MrGranularView::paramVal (const char* id) const
    {
        const auto idx = dsp::paramIndex (dsp::EffectType::mrGranular, id);
        const auto& specs = gr::specs();
        float def = (idx >= 0 && idx < static_cast<int> (specs.size())) ? specs[static_cast<size_t> (idx)].defaultValue : 0.0f;
        if (const auto* fx = effect())
            if (const auto it = fx->params.find (id); it != fx->params.end())
                return it->second;
        return def;
    }

    void MrGranularView::setParamVal (const char* id, float value, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* fx = effect())
        {
            const auto idx = dsp::paramIndex (dsp::EffectType::mrGranular, id);
            if (idx >= 0)
            {
                const auto& sp = gr::specs()[static_cast<size_t> (idx)];
                fx->params[id] = std::clamp (value, sp.min, sp.max);
            }
        }
        studio.changed();
    }

    void MrGranularView::wireKnob (ui::Knob& knob, int paramIndex, const char* paramId, double skewMid)
    {
        const float startRad = juce::degreesToRadians (221.0f);
        const float endRad   = juce::degreesToRadians (499.0f);
        knob.setRotaryParameters (startRad, endRad, true);
        if (skewMid > knob.getMinimum() && skewMid < knob.getMaximum())
            knob.setSkewFactorFromMidPoint (skewMid);
        knob.getProperties().set ("granParamIndex", paramIndex);
        knob.setLookAndFeel (knobLnf.get());
        knob.setWantsKeyboardFocus (true);
        knob.setTitle (gr::specs()[static_cast<size_t> (paramIndex)].name);

        knob.onDragStart = [this, paramId]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        knob.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        knob.onValueChange = [this, &knob, paramIndex, paramId]
        {
            if (refreshing)
                return;
            setParamVal (paramId, static_cast<float> (knob.getValue()), false);
            syncReadoutText (paramIndex);
            if (captureCanvas != nullptr && (paramIndex == gr::pPosition || paramIndex == gr::pSpread))
                captureCanvas->repaint();
            repaint();
        };
        addAndMakeVisible (knob);
    }

    void MrGranularView::toggleHold()
    {
        if (refreshing)
            return;
        const bool nextHold = paramVal ("hold") < 0.5f;
        const int ch = channel();
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, "hold", true);
        if (auto* fx = effect())
            fx->params["hold"] = nextHold ? 1.0f : 0.0f;
        studio.changed();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, "hold", false);
        if (nextHold)
            persistCaptureToModel();
    }

    void MrGranularView::rollNewSeed()
    {
        const int cur = static_cast<int> (std::lround (paramVal ("seed")));
        const int next = nextDeterministicSeed (cur);
        const int ch = channel();
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, "seed", true);
        if (auto* fx = effect())
            fx->params["seed"] = static_cast<float> (next);
        studio.changed();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, "seed", false);
    }

    bool MrGranularView::commitValueText (int paramIndex, const juce::String& text)
    {
        if (paramIndex < gr::pGrainMs || paramIndex > gr::pSeed)
            return false;
        double parsed = 0.0;
        if (! parseGranularNumeric (text, parsed))
            return false;
        const auto& sp = gr::specs()[static_cast<size_t> (paramIndex)];
        float clamped = std::clamp (static_cast<float> (parsed), sp.min, sp.max);
        if (paramIndex == gr::pSeed)
            clamped = static_cast<float> (juce::roundToInt (clamped));
        const int ch = channel();
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, sp.id, true);
        if (auto* fx = effect())
            fx->params[sp.id] = clamped;
        studio.changed();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, sp.id, false);
        return true;
    }

    void MrGranularView::stepParamByKey (int paramIndex, int dir, bool fine)
    {
        if (paramIndex < gr::pGrainMs || paramIndex > gr::pSeed)
            return;
        const auto& sp = gr::specs()[static_cast<size_t> (paramIndex)];
        float step = 1.0f;
        if (paramIndex == gr::pDensity || paramIndex == gr::pPitch)
            step = fine ? 0.5f : 1.0f;
        else if (paramIndex == gr::pGrainMs)
            step = fine ? 1.0f : 5.0f;
        else if (paramIndex == gr::pSeed)
            step = fine ? 1.0f : 10.0f;
        else
            step = fine ? 1.0f : 5.0f;

        const float next = std::clamp (paramVal (sp.id) + static_cast<float> (dir) * step, sp.min, sp.max);
        const int ch = channel();
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, sp.id, true);
        if (auto* fx = effect())
            fx->params[sp.id] = next;
        studio.changed();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, sp.id, false);
    }

    void MrGranularView::beginWaveDrag (bool shiftForSpread)
    {
        if (waveDragParam >= 0 || ! activeTelemetry().hasCapture)
            return;
        waveDragParam = shiftForSpread ? gr::pSpread : gr::pPosition;
        waveDragStartVal = paramVal (kParamIds[waveDragParam]);
        waveDragCenterNorm = 1.0f - std::clamp (paramVal ("position"), 0.0f, 100.0f) * 0.01f;
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, kParamIds[waveDragParam], true);
    }

    void MrGranularView::updateWaveDrag (float normX)
    {
        if (waveDragParam < 0)
            return;
        const float nx = std::clamp (normX, 0.0f, 1.0f);
        float nextVal = 0.0f;
        if (waveDragParam == gr::pSpread)
            nextVal = std::round (std::clamp (400.0f * std::abs (nx - waveDragCenterNorm), 0.0f, 100.0f));
        else
            nextVal = std::round (100.0f * (1.0f - nx));
        setParamVal (kParamIds[waveDragParam], nextVal, false);
    }

    void MrGranularView::endWaveDrag (bool cancel)
    {
        if (waveDragParam < 0)
            return;
        const int pIdx = waveDragParam;
        const float restoreVal = waveDragStartVal;
        waveDragParam = -1;
        if (cancel)
            setParamVal (kParamIds[pIdx], restoreVal, false);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, kParamIds[pIdx], false);
    }

    void MrGranularView::persistCaptureToModel()
    {
        if (const auto* engineFx = studio.player().builtInEffect (effectId))
        {
            const auto state = engineFx->saveState();
            if (! state.empty())
            {
                if (auto* fx = effect())
                {
                    fx->pluginState = state;
                    studio.changed();
                }
            }
        }
    }

    void MrGranularView::selectBank (int bankIndex) { if (chrome != nullptr) chrome->selectBank (bankIndex); }
    void MrGranularView::copyActiveBankToOther() { if (chrome != nullptr) chrome->copyActiveBankToOther(); }
    void MrGranularView::restoreActiveBankToPreset() { if (chrome != nullptr) chrome->restoreActiveBankToPreset(); }
    int MrGranularView::activeBankIndex() const noexcept { return chrome != nullptr ? chrome->activeBankIndex() : 0; }
    void MrGranularView::setControlsDrawerOpen (bool open) { if (chrome != nullptr) chrome->setControlsDrawerOpen (open); }
    bool MrGranularView::isControlsDrawerOpen() const noexcept { return chrome != nullptr && chrome->isControlsDrawerOpen(); }
    int MrGranularView::controlsDrawerParamCount() const noexcept { return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0; }
    juce::String MrGranularView::currentPresetLabel() const { return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default"); }

    juce::Rectangle<int> MrGranularView::holdButtonBounds() const noexcept
    {
        return holdBtn != nullptr ? holdBtn->getBounds() : juce::Rectangle<int>();
    }

    juce::Rectangle<int> MrGranularView::captureCardBounds() const noexcept
    {
        return computeBodyMetrics (getLocalBounds(), chrome.get(), currentScale()).ri (16.0f, 79.0f, 659.0f, 216.0f);
    }

    juce::Rectangle<int> MrGranularView::contentAreaBounds() const noexcept
    {
        return chrome != nullptr ? chrome->contentArea (getLocalBounds(), currentScale()) : getLocalBounds();
    }

    void MrGranularView::syncReadoutText (int paramIndex)
    {
        if (paramIndex >= gr::pGrainMs && paramIndex <= gr::pSeed && readouts[static_cast<size_t> (paramIndex)] != nullptr)
        {
            const double val = (knobForParam (paramIndex) != nullptr)
                ? knobForParam (paramIndex)->getValue()
                : static_cast<double> (paramVal (kParamIds[paramIndex]));
            readouts[static_cast<size_t> (paramIndex)]->setText (formatParamValue (paramIndex, val));
        }
    }

    void MrGranularView::projectChanged()
    {
        refresh();
    }

    void MrGranularView::timerCallback()
    {
        if (const auto ch = channel(); ch >= 0)
        {
            for (int i = gr::pGrainMs; i <= gr::pMix; ++i)
            {
                auto* k = knobForParam (i);
                if (k == nullptr || k->isMouseButtonDown() || waveDragParam == i)
                    continue;
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, kParamIds[i]))
                {
                    if (std::abs (static_cast<double> (*v) - k->getValue()) > 1.0e-4)
                    {
                        refreshing = true;
                        k->setValue (*v, juce::dontSendNotification);
                        refreshing = false;
                        syncReadoutText (i);
                        if (captureCanvas != nullptr && (i == gr::pPosition || i == gr::pSpread))
                            captureCanvas->repaint();
                    }
                }
            }
        }

        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        if (usePreviewTel)
            return;

        if (const auto* engineFx = studio.player().builtInEffect (effectId))
        {
            liveTel = gr::telemetry (*engineFx);
            if (liveTel.holding && liveTel.hasCapture)
            {
                if (auto* fx = effect(); fx != nullptr && fx->pluginState.empty())
                    persistCaptureToModel();
            }
            if (captureCanvas != nullptr)
                captureCanvas->repaint();
            repaint (captureCardBounds());
        }
    }

    void MrGranularView::refresh()
    {
        refreshing = true;
        if (const auto* fx = effect())
            bypassed = fx->bypassed;
        if (chrome != nullptr)
            chrome->refreshFromModel();

        for (int i = gr::pGrainMs; i <= gr::pMix; ++i)
        {
            if (auto* k = knobForParam (i); k != nullptr && ! k->isMouseButtonDown() && waveDragParam != i)
                k->setValue (paramVal (kParamIds[i]), juce::dontSendNotification);
            syncReadoutText (i);
        }
        syncReadoutText (gr::pSeed);

        refreshing = false;
        if (holdBtn != nullptr)       holdBtn->repaint();
        if (rollSeedBtn != nullptr)   rollSeedBtn->repaint();
        if (captureCanvas != nullptr) captureCanvas->repaint();
        if (windowPlot != nullptr)    windowPlot->repaint();
        repaint();
    }

    void MrGranularView::lookAndFeelChanged()
    {
        for (int i = gr::pGrainMs; i <= gr::pMix; ++i)
            if (auto* k = knobForParam (i))
                k->setLookAndFeel (knobLnf.get());
        for (auto& ro : readouts)
            if (ro != nullptr) ro->repaint();
        if (holdBtn != nullptr)       holdBtn->repaint();
        if (rollSeedBtn != nullptr)   rollSeedBtn->repaint();
        if (captureCanvas != nullptr) captureCanvas->repaint();
        if (windowPlot != nullptr)    windowPlot->repaint();
        repaint();
    }

    void MrGranularView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    // =========================================================================
    // Unified 960x508 Layout & Paint (derived strictly from PluginChrome::contentArea)
    // =========================================================================
    void MrGranularView::resized()
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->layout (getLocalBounds(), cs);

        const auto m = computeBodyMetrics (getLocalBounds(), chrome.get(), cs);

        if (holdBtn != nullptr)       holdBtn->setBounds       (m.ri (536.0f,  86.0f, 126.0f,  31.0f));
        if (captureCanvas != nullptr) captureCanvas->setBounds (m.ri ( 28.0f, 123.0f, 635.0f, 160.0f));
        if (windowPlot != nullptr)    windowPlot->setBounds    (m.ri (700.0f, 118.0f, 230.0f,  78.0f));
        if (readouts[gr::pSeed] != nullptr)
            readouts[gr::pSeed]->setBounds (m.ri (743.0f, 240.0f, 72.0f, 31.0f));
        if (rollSeedBtn != nullptr)   rollSeedBtn->setBounds   (m.ri (822.0f, 240.0f, 108.0f,  31.0f));

        struct KnobSlot { int idx; float cx; };
        constexpr KnobSlot slots[6] {
            { gr::pGrainMs,   92.0f },
            { gr::pDensity,  240.0f },
            { gr::pPitch,    388.0f },
            { gr::pPosition, 551.0f },
            { gr::pSpread,   698.0f },
            { gr::pMix,      864.0f }
        };
        for (const auto& sl : slots)
        {
            if (auto* k = knobForParam (sl.idx))
                k->setBounds (m.sqCentered (sl.cx, 388.0f, 78.0f));
            if (readouts[static_cast<size_t> (sl.idx)] != nullptr)
                readouts[static_cast<size_t> (sl.idx)]->setBounds (m.ri (sl.cx - 46.0f, 424.0f, 92.0f, 26.0f));
        }
    }

    void MrGranularView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->paint (g, getLocalBounds(), cs, true);

        const auto m = computeBodyMetrics (getLocalBounds(), chrome.get(), cs);
        const float s = m.s;
        const float cardRad = std::clamp ((currentLook().radius + 3.0f) * s, 5.0f, 16.0f);

        auto drawCard = [&] (juce::Rectangle<float> r)
        {
            g.setColour (colour::raised);
            g.fillRoundedRectangle (r, cardRad);
            g.setColour (sectionHairline());
            g.drawRoundedRectangle (r.reduced (0.5f), cardRad, 1.0f);
        };

        const auto& tel = activeTelemetry();
        const bool hold = paramVal ("hold") >= 0.5f;
        const bool hasAudio = tel.hasCapture;
        const bool missing = hold && ! hasAudio;
        const auto stateCol = stateAccentColour();
        const auto mintCol  = mintColour();
        const auto movCol   = movementColour();
        const auto accentCol = bypassed ? colour::textDim : colour::accent;

        // ---------------- 1. UPPER-LEFT CAPTURE CARD (16, 79, 659 x 216) ----------------
        drawCard (m.rf (16.0f, 79.0f, 659.0f, 216.0f));

        // Status indicator halo + dot + text
        {
            const auto dotArea = m.rf (29.0f, 94.0f, 14.0f, 14.0f);
            const auto c = dotArea.getCentre();
            const float haloR = std::max (4.5f, 7.0f * s);
            const float coreR = std::max (2.4f, 3.6f * s);
            g.setColour (colour::panel.interpolatedWith (stateCol, 0.22f));
            g.fillEllipse (c.x - haloR, c.y - haloR, haloR * 2.0f, haloR * 2.0f);
            g.setColour (stateCol);
            g.fillEllipse (c.x - coreR, c.y - coreR, coreR * 2.0f, coreR * 2.0f);

            const juce::String statusText = bypassed ? "Bypassed"
                                          : missing  ? "Capture missing"
                                          : hold     ? "Frozen capture"
                                          : hasAudio ? "Live ring"
                                                     : "Waiting for input";
            g.setColour (colour::text);
            g.setFont (font (std::clamp (13.8f * s, 8.8f, 19.5f), Weight::semibold));
            g.drawFittedText (statusText, m.ri (50.0f, 91.0f, 128.0f, 22.0f), juce::Justification::centredLeft, 1, 0.72f);

            // Actual captured duration readout
            const float shownSec = hasAudio ? std::clamp (tel.capturedSeconds, 0.0f, tel.bufferSeconds) : 0.0f;
            g.setColour (colour::textDim);
            g.setFont (monoFont (std::clamp (12.0f * s, 7.8f, 16.5f)));
            g.drawText (juce::String (shownSec, 1) + " s", m.ri (180.0f, 92.0f, 52.0f, 20.0f),
                        juce::Justification::centredLeft, true);

            // 16-segment active voice meter
            const int activeVoices = bypassed ? 0 : std::clamp (tel.activeVoices, 0, gr::maxVoices);
            const auto unlitCol = colour::panel.interpolatedWith (colour::text, 0.15f);
            for (int i = 0; i < gr::maxVoices; ++i)
            {
                const auto seg = m.rf (294.0f + static_cast<float> (i) * 7.7f, 95.0f, 5.3f, 13.0f);
                g.setColour (i < activeVoices ? mintCol : unlitCol);
                g.fillRoundedRectangle (seg, std::clamp (1.6f * s, 1.0f, 3.0f));
            }

            const juce::String voiceLbl = s < 0.72f
                ? (juce::String (activeVoices) + "/16")
                : (juce::String (activeVoices) + " / 16 voices");
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (12.0f * s, 7.8f, 16.0f), Weight::medium));
            g.drawFittedText (voiceLbl, m.ri (425.0f, 92.0f, 105.0f, 20.0f), juce::Justification::centredLeft, 1, 0.72f);
        }

        // ---------------- 2. UPPER-RIGHT GRAIN WINDOW CARD (686, 79, 258 x 216) ----------------
        drawCard (m.rf (686.0f, 79.0f, 258.0f, 216.0f));

        g.setColour (colour::text);
        g.setFont (font (std::clamp (11.5f * s, 7.8f, 16.0f), Weight::semibold));
        g.drawText ("GRAIN WINDOW", m.ri (701.0f, 91.0f, 140.0f, 20.0f), juce::Justification::centredLeft, true);

        g.setColour (mintCol);
        g.setFont (monoFont (std::clamp (12.0f * s, 8.0f, 16.5f)));
        g.drawText (formatParamValue (gr::pGrainMs, grainKnob.getValue()),
                    m.ri (846.0f, 91.0f, 82.0f, 20.0f), juce::Justification::centredRight, true);

        const double nominalMs = 1000.0 / std::max (1.0, densityKnob.getValue());
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (11.8f * s, 7.8f, 16.0f), Weight::medium));
        g.drawText (s < 0.72f ? "Interval" : "Nominal interval",
                    m.ri (701.0f, 202.0f, 130.0f, 20.0f), juce::Justification::centredLeft, true);

        g.setColour (colour::text);
        g.setFont (monoFont (std::clamp (12.4f * s, 8.0f, 16.5f)));
        g.drawText (juce::String (nominalMs, 1) + " ms",
                    m.ri (834.0f, 202.0f, 94.0f, 20.0f), juce::Justification::centredRight, true);

        {
            const auto div = m.rf (700.0f, 226.0f, 230.0f, 1.0f);
            g.setColour (sectionHairline());
            g.drawLine (div.getX(), div.getY(), div.getRight(), div.getY(), 1.0f);
        }

        g.setColour (colour::text);
        g.setFont (font (std::clamp (13.0f * s, 8.5f, 18.0f), Weight::semibold));
        g.drawText ("Seed", m.ri (701.0f, 244.0f, 42.0f, 24.0f), juce::Justification::centredLeft, true);

        // ---------------- 3. LOWER THREE GROUP CARDS (y = 305, h = 151) ----------------
        struct GroupDef { float x, w, lineStartOffset; const char* title; juce::Colour col; };
        const GroupDef groups[3] {
            {  16.0f, 449.0f,  91.0f, "GRAINS",   accentCol },
            { 475.0f, 299.0f, 121.0f, "MOVEMENT", movCol    },
            { 784.0f, 160.0f,  96.0f, "OUTPUT",   mintCol   }
        };
        for (const auto& grDef : groups)
        {
            drawCard (m.rf (grDef.x, 305.0f, grDef.w, 151.0f));
            g.setColour (grDef.col);
            g.fillRoundedRectangle (m.rf (grDef.x + 15.0f, 318.0f, 3.0f, 11.0f), 1.5f * s);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.5f * s, 7.6f, 16.0f), Weight::semibold));
            g.drawText (grDef.title, m.ri (grDef.x + 26.0f, 314.0f, grDef.lineStartOffset - 26.0f, 19.0f),
                        juce::Justification::centredLeft, true);
            const auto hl = m.rf (grDef.x + grDef.lineStartOffset, 323.0f,
                                  std::max (4.0f, grDef.w - grDef.lineStartOffset - 15.0f), 1.0f);
            g.setColour (sectionHairline());
            g.drawLine (hl.getX(), hl.getY(), hl.getRight(), hl.getY(), 1.0f);
        }

        // 6 Knob labels aligned at baseline y=348
        struct LabelSlot { float cx; const char* name; };
        constexpr LabelSlot labels[6] {
            {  92.0f, "Grain Size" },
            { 240.0f, "Density"    },
            { 388.0f, "Pitch"      },
            { 551.0f, "Position"   },
            { 698.0f, "Spread"     },
            { 864.0f, "Mix"        }
        };
        g.setColour (colour::text);
        g.setFont (font (std::clamp (13.4f * s, 8.6f, 19.0f), Weight::semibold));
        for (const auto& lb : labels)
            g.drawText (lb.name, m.ri (lb.cx - 48.0f, 334.0f, 96.0f, 20.0f), juce::Justification::centred, true);
    }
}
