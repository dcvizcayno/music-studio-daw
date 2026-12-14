#include "MrToneEqView.h"

#include "EffectEditor.h"
#include "EffectPresetView.h"
#include "../SetupSettings.h"

#include <cmath>
#include <numbers>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr double rotaryStart = juce::MathConstants<double>::pi * 1.25;
        constexpr double rotaryEnd = juce::MathConstants<double>::pi * 2.75;

        juce::Rectangle<int> scaledRect (float ox, float oy, float s, float x, float y, float w, float h)
        {
            return { juce::roundToInt (ox + x * s), juce::roundToInt (oy + y * s),
                     std::max (1, juce::roundToInt (w * s)), std::max (1, juce::roundToInt (h * s)) };
        }

        juce::Rectangle<int> centredBox (float ox, float oy, float s, float cx, float cy, float d)
        {
            const int side = std::max (16, juce::roundToInt (d * s));
            return juce::Rectangle<int> (side, side).withCentre ({ juce::roundToInt (ox + cx * s), juce::roundToInt (oy + cy * s) });
        }
    }

    struct MrToneEqView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrToneEqView& o) : owner (o)
        {
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
            setTooltip ("Drag to resize (50%–200%). Double-click for 100%. Right-click for zoom presets & default size.");
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat().reduced (2.0f);
            g.setColour (hovered || dragging ? colour::accent : colour::lineStrong);
            const float stroke = std::max (1.2f, b.getWidth() * 0.09f);
            for (int i = 0; i < 3; ++i)
            {
                const float frac = 0.25f + static_cast<float> (i) * 0.27f;
                const float x1 = b.getRight() - b.getWidth() * (1.0f - frac);
                const float y1 = b.getBottom();
                const float x2 = b.getRight();
                const float y2 = b.getBottom() - b.getHeight() * (1.0f - frac);
                g.drawLine (x1, y1, x2, y2, stroke);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            dragging = true;
            dragStartScreen = e.getScreenPosition();
            dragStartWidth = owner.getWidth();
            dragStartHeight = owner.getHeight();
            owner.draggingScale = true;
            owner.liveDragScale = owner.currentScale();
            owner.repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const auto delta = e.getScreenPosition() - dragStartScreen;
            const float aspect = static_cast<float> (MrToneEqView::baseWidth) / static_cast<float> (MrToneEqView::baseHeight);
            const float fromW = static_cast<float> (dragStartWidth + delta.x) / static_cast<float> (MrToneEqView::baseWidth);
            const float fromH = static_cast<float> (dragStartHeight + delta.y) * aspect / static_cast<float> (MrToneEqView::baseWidth);
            const float next = MrToneEqView::clampScale (std::abs (delta.x) >= std::abs (delta.y) ? fromW : fromH);
            owner.liveDragScale = next;
            if (owner.onScaleRequested)
                owner.onScaleRequested (next);
            owner.repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging)
            {
                dragging = false;
                owner.draggingScale = false;
                owner.repaint();
            }
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (owner.onScaleRequested)
                owner.onScaleRequested (MrToneEqView::defaultScale);
        }

        MrToneEqView& owner;
        bool hovered = false;
        bool dragging = false;
        juce::Point<int> dragStartScreen;
        int dragStartWidth = MrToneEqView::baseWidth;
        int dragStartHeight = MrToneEqView::baseHeight;
    };

    // ---------------------------------------------------------------------------------
    float MrToneEqView::loadDefaultScale()
    {
        juce::PropertiesFile settings (setup::appSettingsOptions());
        const auto saved = settings.getDoubleValue (setup::key::mrToneDefaultScale, defaultScale);
        return clampScale (static_cast<float> (saved));
    }

    void MrToneEqView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile settings (setup::appSettingsOptions());
        settings.setValue (setup::key::mrToneDefaultScale, static_cast<double> (clampScale (scale)));
        settings.saveIfNeeded();
    }

    void MrToneEqView::resetDefaultScale()
    {
        juce::PropertiesFile settings (setup::appSettingsOptions());
        settings.removeValue (setup::key::mrToneDefaultScale);
        settings.saveIfNeeded();
    }

    MrToneEqView::MrToneEqView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrToneEq);
        const std::array<const char*, 6> tips {
            "Low shelf gain: +/-16 dB active Baxandall low shelf (double-click resets)",
            "Low shelf frequency: 50 Hz to 400 Hz (double-click resets)",
            "High shelf frequency: 3 kHz to 10 kHz (double-click resets)",
            "High shelf gain: +/-16 dB active Baxandall high shelf (double-click resets)",
            "Gain-compensated input drive after input transformer: higher drive overloads the output transformer (double-click resets)",
            "Clean output gain trim after the output transformer (double-click resets)"
        };

        for (size_t i = 0; i < knobs.size(); ++i)
        {
            const auto& spec = specs[i];
            auto knob = std::make_unique<Knob> (spec.min, spec.max, spec.defaultValue);
            if (spec.logarithmic && spec.min > 0.0f)
                knob->setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (spec.min) * spec.max));
            knob->setTooltip (tips[i]);
            knob->onDragStart = [this, paramId = std::string (spec.id)]
            {
                studio.checkpoint();
                studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
            };
            knob->onDragEnd = [this, paramId = std::string (spec.id)]
            {
                studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
            };
            knob->onValueChange = [this, i, paramId = std::string (spec.id)]
            {
                const auto v = static_cast<float> (knobs[i]->getValue());
                edit ([&paramId, v] (model::Effect& e) { e.params[paramId] = v; }, false);
                repaint();
            };
            addAndMakeVisible (*knob);
            knobs[i] = std::move (knob);
        }

        powerButton.setTooltip ("Power / Bypass: toggles Mr Tone EQ in or out of the signal path");
        powerButton.setClickingTogglesState (false);
        powerButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (powerButton);

        presetsButton.setTooltip ("Browse Mr Tone EQ presets, audition on hover, and save your own");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        setSize (baseWidth, baseHeight);
        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrToneEqView::~MrToneEqView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrToneEqView::effect() { return studio.project().findEffect (effectId); }

    int MrToneEqView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrToneEqView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrToneEqView::projectChanged() { refresh(); }

    void MrToneEqView::refresh()
    {
        auto* e = effect();
        if (e == nullptr)
        {
            juce::MessageManager::callAsync ([id = effectId] { EffectEditor::close (id); });
            return;
        }
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrToneEq);
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            const auto it = e->params.find (specs[i].id);
            const float val = it != e->params.end() ? it->second : specs[i].defaultValue;
            if (! knobs[i]->isMouseButtonDown())
                knobs[i]->setValue (val, juce::dontSendNotification);
        }
        bypassed = e->bypassed;
        powerButton.setToggleState (! bypassed, juce::dontSendNotification);
        repaint();
    }

    void MrToneEqView::timerCallback()
    {
        const auto ch = channel();
        if (ch < 0)
            return;
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrToneEq);
        bool moved = false;
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            if (knobs[i]->isMouseButtonDown())
                continue;
            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, specs[i].id))
            {
                if (std::abs (knobs[i]->getValue() - *v) > 1.0e-4)
                {
                    knobs[i]->setValue (*v, juce::dontSendNotification);
                    moved = true;
                }
            }
        }
        if (moved)
            repaint();
    }

    void MrToneEqView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    void MrToneEqView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const int curPct = juce::roundToInt (currentScale() * 100.0f);
        const int defPct = juce::roundToInt (loadDefaultScale() * 100.0f);
        menu.addSectionHeader ("Interface Size (" + juce::String (curPct) + "%)");
        constexpr std::array<int, 6> presets { 50, 75, 100, 125, 150, 200 };
        for (size_t i = 0; i < presets.size(); ++i)
            menu.addItem (static_cast<int> (i + 1), juce::String (presets[i]) + "%", true, std::abs (curPct - presets[i]) <= 2);
        menu.addSeparator();
        menu.addItem (100, "Save current size (" + juce::String (curPct) + "%) as default for new instances");
        menu.addItem (101, "Reset default size to 100% (currently " + juce::String (defPct) + "%)", defPct != 100);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrToneEqView> (this), presets] (int chosen)
                            {
                                if (safe == nullptr || chosen == 0)
                                    return;
                                if (chosen >= 1 && chosen <= static_cast<int> (presets.size()))
                                {
                                    const float target = static_cast<float> (presets[static_cast<size_t> (chosen - 1)]) * 0.01f;
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (target);
                                }
                                else if (chosen == 100)
                                    saveDefaultScale (safe->currentScale());
                                else if (chosen == 101)
                                    resetDefaultScale();
                            });
    }

    void MrToneEqView::drawTickRing (juce::Graphics& g, juce::Rectangle<float> knobBounds, bool bipolar, float scale, bool active) const
    {
        const auto c = knobBounds.getCentre();
        const float outerR = std::min (knobBounds.getWidth(), knobBounds.getHeight()) * 0.5f + 2.5f * scale;
        const float tickLen = std::max (2.0f, 3.5f * scale);
        constexpr int ticks = 11;
        for (int i = 0; i < ticks; ++i)
        {
            const double t = static_cast<double> (i) / static_cast<double> (ticks - 1);
            const double angle = rotaryStart + t * (rotaryEnd - rotaryStart);
            const bool centre = bipolar && i == ticks / 2;
            const bool end = i == 0 || i == ticks - 1;
            const float len = (centre || end) ? tickLen * 1.25f : tickLen * 0.8f;
            const auto p1 = c.getPointOnCircumference (outerR, static_cast<float> (angle));
            const auto p2 = c.getPointOnCircumference (outerR + len, static_cast<float> (angle));
            g.setColour (active ? (centre ? colour::textDim : colour::lineStrong) : colour::hairline);
            g.drawLine ({ p1, p2 }, std::max (1.0f, (centre ? 1.5f : 1.0f) * scale));
        }
    }

    void MrToneEqView::resized()
    {
        const float s = std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                  static_cast<float> (getHeight()) / static_cast<float> (baseHeight));
        const float ox = (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        knobs[dsp::mrToneEq::lowGainIndex]->setBounds (centredBox (ox, oy, s, 76.0f, 92.0f, 70.0f));
        knobs[dsp::mrToneEq::lowFreqIndex]->setBounds (centredBox (ox, oy, s, 184.0f, 92.0f, 54.0f));
        knobs[dsp::mrToneEq::highFreqIndex]->setBounds (centredBox (ox, oy, s, 456.0f, 92.0f, 54.0f));
        knobs[dsp::mrToneEq::highGainIndex]->setBounds (centredBox (ox, oy, s, 564.0f, 92.0f, 70.0f));

        knobs[dsp::mrToneEq::inputIndex]->setBounds (centredBox (ox, oy, s, 286.0f, 128.0f, 40.0f));
        knobs[dsp::mrToneEq::outputIndex]->setBounds (centredBox (ox, oy, s, 354.0f, 128.0f, 40.0f));

        powerButton.setBounds (scaledRect (ox, oy, s, 256.0f, 58.0f, 62.0f, 22.0f));
        presetsButton.setBounds (scaledRect (ox, oy, s, 322.0f, 58.0f, 62.0f, 22.0f));

        const int handleSize = std::max (16, juce::roundToInt (18.0f * s));
        resizeHandle->setBounds (getWidth() - handleSize - 2, getHeight() - handleSize - 2, handleSize, handleSize);
    }

    void MrToneEqView::paint (juce::Graphics& g)
    {
        const float s = std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                  static_cast<float> (getHeight()) / static_cast<float> (baseHeight));
        const float ox = (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;
        const bool active = ! bypassed;
        const auto bounds = getLocalBounds().toFloat();

        // Outer chassis surface (token-only, adapts to every look)
        g.setColour (colour::raised);
        g.fillRoundedRectangle (bounds, size::radius * std::min (1.25f, s));
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (bounds.reduced (0.5f), size::radius * std::min (1.25f, s), 1.0f);

        // Three calm inner cards: Low Frequency | Centre Strip | High Frequency
        const float cardRadius = size::radiusSmall * std::min (1.25f, s);
        const std::array<juce::Rectangle<float>, 3> cards {
            scaledRect (ox, oy, s, 12.0f, 12.0f, 228.0f, 168.0f).toFloat(),
            scaledRect (ox, oy, s, 248.0f, 12.0f, 144.0f, 168.0f).toFloat(),
            scaledRect (ox, oy, s, 400.0f, 12.0f, 228.0f, 168.0f).toFloat()
        };
        for (const auto& card : cards)
        {
            g.setColour (colour::panel);
            g.fillRoundedRectangle (card, cardRadius);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (card.reduced (0.5f), cardRadius, 1.0f);
        }

        const float headerFont = std::max (8.5f, 10.5f * s);
        const float captionFont = std::max (8.0f, 10.0f * s);
        const float valueFont = std::max (8.5f, 10.5f * s);
        const float titleFont = std::max (11.0f, 18.0f * s);
        const auto labelCol = active ? colour::textDim : colour::textFaint;
        const auto valueCol = active ? colour::text : colour::textFaint;

        // Band titles
        g.setColour (labelCol);
        g.setFont (font (headerFont, Weight::semibold));
        g.drawText ("LOW FREQUENCY", scaledRect (ox, oy, s, 18.0f, 16.0f, 216.0f, 16.0f), juce::Justification::centred, true);
        g.drawText ("HIGH FREQUENCY", scaledRect (ox, oy, s, 406.0f, 16.0f, 216.0f, 16.0f), juce::Justification::centred, true);

        // Centre nameplate
        g.setColour (active ? colour::text : colour::textDim);
        g.setFont (displayFont (titleFont));
        g.drawFittedText ("Mr Tone EQ", scaledRect (ox, oy, s, 252.0f, 16.0f, 136.0f, 22.0f), juce::Justification::centred, 1, 0.7f);
        g.setColour (colour::textFaint);
        g.setFont (font (std::max (7.5f, 9.5f * s)));
        g.drawText ("Active Baxandall", scaledRect (ox, oy, s, 252.0f, 38.0f, 136.0f, 13.0f), juce::Justification::centred, true);

        // Tick rings around the four main knobs
        drawTickRing (g, knobs[dsp::mrToneEq::lowGainIndex]->getBounds().toFloat(), true, s, active);
        drawTickRing (g, knobs[dsp::mrToneEq::lowFreqIndex]->getBounds().toFloat(), false, s, active);
        drawTickRing (g, knobs[dsp::mrToneEq::highFreqIndex]->getBounds().toFloat(), false, s, active);
        drawTickRing (g, knobs[dsp::mrToneEq::highGainIndex]->getBounds().toFloat(), true, s, active);

        // Unit captions above the 4 main knobs + IN/OUT labels
        g.setColour (labelCol);
        g.setFont (font (captionFont, Weight::medium));
        g.drawText ("dB", scaledRect (ox, oy, s, 46.0f, 36.0f, 60.0f, 13.0f), juce::Justification::centred, true);
        g.drawText ("Hz", scaledRect (ox, oy, s, 154.0f, 42.0f, 60.0f, 13.0f), juce::Justification::centred, true);
        g.drawText ("kHz", scaledRect (ox, oy, s, 426.0f, 42.0f, 60.0f, 13.0f), juce::Justification::centred, true);
        g.drawText ("dB", scaledRect (ox, oy, s, 534.0f, 36.0f, 60.0f, 13.0f), juce::Justification::centred, true);
        g.drawText ("IN", scaledRect (ox, oy, s, 256.0f, 89.0f, 60.0f, 14.0f), juce::Justification::centred, true);
        g.drawText ("OUT", scaledRect (ox, oy, s, 324.0f, 89.0f, 60.0f, 14.0f), juce::Justification::centred, true);

        // Endpoint markings (-16/+16, 50/400, 3/10) when there is comfortable room
        if (s >= 0.72f)
        {
            g.setColour (colour::textFaint);
            g.setFont (monoFont (std::max (8.0f, 9.0f * s)));
            g.drawText ("-16", scaledRect (ox, oy, s, 24.0f, 125.0f, 28.0f, 12.0f), juce::Justification::centredRight, false);
            g.drawText ("+16", scaledRect (ox, oy, s, 100.0f, 125.0f, 28.0f, 12.0f), juce::Justification::centredLeft, false);
            g.drawText ("50", scaledRect (ox, oy, s, 144.0f, 118.0f, 22.0f, 12.0f), juce::Justification::centredRight, false);
            g.drawText ("400", scaledRect (ox, oy, s, 202.0f, 118.0f, 26.0f, 12.0f), juce::Justification::centredLeft, false);
            g.drawText ("3", scaledRect (ox, oy, s, 418.0f, 118.0f, 20.0f, 12.0f), juce::Justification::centredRight, false);
            g.drawText ("10", scaledRect (ox, oy, s, 474.0f, 118.0f, 22.0f, 12.0f), juce::Justification::centredLeft, false);
            g.drawText ("-16", scaledRect (ox, oy, s, 512.0f, 125.0f, 28.0f, 12.0f), juce::Justification::centredRight, false);
            g.drawText ("+16", scaledRect (ox, oy, s, 588.0f, 125.0f, 28.0f, 12.0f), juce::Justification::centredLeft, false);
        }

        // Live mono value readouts under each knob
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrToneEq);
        g.setColour (valueCol);
        g.setFont (monoFont (valueFont));
        g.drawText (EffectEditor::formatValue (specs[dsp::mrToneEq::lowGainIndex], knobs[dsp::mrToneEq::lowGainIndex]->getValue()),
                    scaledRect (ox, oy, s, 28.0f, 148.0f, 96.0f, 18.0f), juce::Justification::centred, true);
        g.drawText (EffectEditor::formatValue (specs[dsp::mrToneEq::lowFreqIndex], knobs[dsp::mrToneEq::lowFreqIndex]->getValue()),
                    scaledRect (ox, oy, s, 140.0f, 148.0f, 88.0f, 18.0f), juce::Justification::centred, true);
        g.drawText (EffectEditor::formatValue (specs[dsp::mrToneEq::highFreqIndex], knobs[dsp::mrToneEq::highFreqIndex]->getValue()),
                    scaledRect (ox, oy, s, 412.0f, 148.0f, 88.0f, 18.0f), juce::Justification::centred, true);
        g.drawText (EffectEditor::formatValue (specs[dsp::mrToneEq::highGainIndex], knobs[dsp::mrToneEq::highGainIndex]->getValue()),
                    scaledRect (ox, oy, s, 516.0f, 148.0f, 96.0f, 18.0f), juce::Justification::centred, true);

        g.setFont (monoFont (std::max (8.0f, 9.5f * s)));
        g.drawText (EffectEditor::formatValue (specs[dsp::mrToneEq::inputIndex], knobs[dsp::mrToneEq::inputIndex]->getValue()),
                    scaledRect (ox, oy, s, 254.0f, 154.0f, 64.0f, 16.0f), juce::Justification::centred, true);
        g.drawText (EffectEditor::formatValue (specs[dsp::mrToneEq::outputIndex], knobs[dsp::mrToneEq::outputIndex]->getValue()),
                    scaledRect (ox, oy, s, 322.0f, 154.0f, 64.0f, 16.0f), juce::Justification::centred, true);

        // Live scale badge while dragging the corner resize handle
        if (draggingScale)
        {
            const auto badge = juce::Rectangle<int> (getWidth() - 56, getHeight() - 36, 48, 20).toFloat();
            g.setColour (colour::raised);
            g.fillRoundedRectangle (badge, size::radiusSmall);
            g.setColour (colour::accent);
            g.drawRoundedRectangle (badge.reduced (0.5f), size::radiusSmall, 1.0f);
            g.setColour (colour::text);
            g.setFont (monoFont (type::caption));
            g.drawText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%", badge.toNearestInt(), juce::Justification::centred);
        }
    }
}
