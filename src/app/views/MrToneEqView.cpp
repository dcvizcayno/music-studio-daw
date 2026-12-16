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
        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrToneEq, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float sc) { MrToneEqView::saveDefaultScale (sc); };
        chrome->onResetDefaultScale = [this]
        {
            MrToneEqView::resetDefaultScale();
            if (onScaleRequested)
                onScaleRequested (MrToneEqView::defaultScale);
        };
        chrome->attachToHost();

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
            auto knob = std::make_unique<Knob> (spec.min, spec.max, spec.defaultValue, colour::accent);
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
        if (chrome != nullptr)
            chrome->refreshFromModel();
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
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    void MrToneEqView::resized()
    {
        const float cs = currentScale();
        if (chrome == nullptr)
            return;
        chrome->layout (getLocalBounds(), cs);

        const auto bf = chrome->computeBodyFrame (getLocalBounds(), cs, 640, 192, 0);
        const float s = bf.scale, ox = bf.ox, oy = bf.oy;

        knobs[dsp::mrToneEq::lowGainIndex]->setBounds (centredBox (ox, oy, s, 76.0f, 92.0f, 70.0f));
        knobs[dsp::mrToneEq::lowFreqIndex]->setBounds (centredBox (ox, oy, s, 184.0f, 92.0f, 54.0f));
        knobs[dsp::mrToneEq::highFreqIndex]->setBounds (centredBox (ox, oy, s, 456.0f, 92.0f, 54.0f));
        knobs[dsp::mrToneEq::highGainIndex]->setBounds (centredBox (ox, oy, s, 564.0f, 92.0f, 70.0f));

        knobs[dsp::mrToneEq::inputIndex]->setBounds (centredBox (ox, oy, s, 286.0f, 108.0f, 44.0f));
        knobs[dsp::mrToneEq::outputIndex]->setBounds (centredBox (ox, oy, s, 354.0f, 108.0f, 44.0f));
    }

    void MrToneEqView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome == nullptr)
            return;
        chrome->paint (g, getLocalBounds(), cs, true);

        const auto bf = chrome->computeBodyFrame (getLocalBounds(), cs, 640, 192, 0);
        PluginChrome::paintDeckCard (g, bf.content.toFloat(), cs);
        const float s = bf.scale, ox = bf.ox, oy = bf.oy;
        const bool active = ! bypassed;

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
        const auto labelCol = active ? colour::textDim : colour::textFaint;

        g.setColour (labelCol);
        g.setFont (font (headerFont, Weight::semibold));
        g.drawText ("LOW FREQUENCY", scaledRect (ox, oy, s, 18.0f, 16.0f, 216.0f, 16.0f), juce::Justification::centred, true);
        g.drawText ("HIGH FREQUENCY", scaledRect (ox, oy, s, 406.0f, 16.0f, 216.0f, 16.0f), juce::Justification::centred, true);
        g.drawText ("TRANSFORMER I/O", scaledRect (ox, oy, s, 252.0f, 16.0f, 136.0f, 16.0f), juce::Justification::centred, true);

        g.setColour (labelCol);
        g.setFont (font (captionFont, Weight::medium));
        g.drawText ("Low Gain", scaledRect (ox, oy, s, 32.0f, 36.0f, 88.0f, 14.0f), juce::Justification::centred, true);
        g.drawText ("Low Freq", scaledRect (ox, oy, s, 144.0f, 42.0f, 80.0f, 14.0f), juce::Justification::centred, true);
        g.drawText ("High Freq", scaledRect (ox, oy, s, 416.0f, 42.0f, 80.0f, 14.0f), juce::Justification::centred, true);
        g.drawText ("High Gain", scaledRect (ox, oy, s, 520.0f, 36.0f, 88.0f, 14.0f), juce::Justification::centred, true);
        g.drawText ("In Drive", scaledRect (ox, oy, s, 254.0f, 66.0f, 64.0f, 14.0f), juce::Justification::centred, true);
        g.drawText ("Output", scaledRect (ox, oy, s, 322.0f, 66.0f, 64.0f, 14.0f), juce::Justification::centred, true);

        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrToneEq);
        PluginChrome::paintKnobReadout (g, scaledRect (ox, oy, s, 28.0f, 146.0f, 96.0f, 22.0f),
                                        PluginChrome::formatParamValue (specs[dsp::mrToneEq::lowGainIndex], knobs[dsp::mrToneEq::lowGainIndex]->getValue()), cs);
        PluginChrome::paintKnobReadout (g, scaledRect (ox, oy, s, 140.0f, 146.0f, 88.0f, 22.0f),
                                        PluginChrome::formatParamValue (specs[dsp::mrToneEq::lowFreqIndex], knobs[dsp::mrToneEq::lowFreqIndex]->getValue()), cs);
        PluginChrome::paintKnobReadout (g, scaledRect (ox, oy, s, 412.0f, 146.0f, 88.0f, 22.0f),
                                        PluginChrome::formatParamValue (specs[dsp::mrToneEq::highFreqIndex], knobs[dsp::mrToneEq::highFreqIndex]->getValue()), cs);
        PluginChrome::paintKnobReadout (g, scaledRect (ox, oy, s, 516.0f, 146.0f, 96.0f, 22.0f),
                                        PluginChrome::formatParamValue (specs[dsp::mrToneEq::highGainIndex], knobs[dsp::mrToneEq::highGainIndex]->getValue()), cs);
        PluginChrome::paintKnobReadout (g, scaledRect (ox, oy, s, 254.0f, 146.0f, 64.0f, 22.0f),
                                        PluginChrome::formatParamValue (specs[dsp::mrToneEq::inputIndex], knobs[dsp::mrToneEq::inputIndex]->getValue()), cs);
        PluginChrome::paintKnobReadout (g, scaledRect (ox, oy, s, 322.0f, 146.0f, 64.0f, 22.0f),
                                        PluginChrome::formatParamValue (specs[dsp::mrToneEq::outputIndex], knobs[dsp::mrToneEq::outputIndex]->getValue()), cs);
    }
}
