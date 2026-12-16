#include "MrToneShaperView.h"
#include "EffectPresetView.h"

#include "../SetupSettings.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        juce::Rectangle<int> scaledRect (float ox, float oy, float s, float x, float y, float w, float h)
        {
            return { juce::roundToInt (ox + x * s), juce::roundToInt (oy + y * s),
                     std::max (1, juce::roundToInt (w * s)), std::max (1, juce::roundToInt (h * s)) };
        }

        juce::Rectangle<float> scaledRectF (float ox, float oy, float s, float x, float y, float w, float h)
        {
            return { ox + x * s, oy + y * s, w * s, h * s };
        }

        juce::String middot()
        {
            return juce::String (" ") + juce::String::charToString (0x00b7) + " ";
        }

        juce::String formatSigned (double v, const char* suffix = "")
        {
            const juce::String sign = v > 0.05 ? "+" : "";
            return sign + juce::String (v, 1) + suffix;
        }
    }

    // -----------------------------------------------------------------------------------------
    float MrToneShaperView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrToneShaperDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrToneShaperView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrToneShaperDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrToneShaperView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrToneShaperDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrToneShaperView::MrToneShaperView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrToneShaper, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float sc) { MrToneShaperView::saveDefaultScale (sc); };
        chrome->onResetDefaultScale = [this]
        {
            MrToneShaperView::resetDefaultScale();
            if (onScaleRequested)
                onScaleRequested (MrToneShaperView::defaultScale);
        };
        chrome->attachToHost();

        auto toggleBypass = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };

        ioSwitch.setClickingTogglesState (false);
        ioSwitch.setTooltip ("I/O switch (synchronized with host bypass)");
        ioSwitch.onClick = toggleBypass;
        addAndMakeVisible (ioSwitch);

        toneKnob.setTooltip ("Broad asymmetric passive high shelf (-10.0 warm to +10.0 airy)");
        bodyKnob.setTooltip ("Passive low-mid body contour (-10.0 clean to +10.0 weighty)");
        outputKnob.setTooltip ("Clean linear output trim (-18.0 to +18.0 dB; 0.0 dB = unity at neutral)");

        wireKnob (toneKnob,   "tone");
        wireKnob (bodyKnob,   "body");
        wireKnob (outputKnob, "outputDb");

        setSize (baseWidth, baseHeight);
        studio.addListener (this);
        refresh();
    }

    MrToneShaperView::~MrToneShaperView()
    {
        studio.removeListener (this);
    }

    model::Effect* MrToneShaperView::effect() { return studio.project().findEffect (effectId); }

    int MrToneShaperView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrToneShaperView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrToneShaperView::wireKnob (ui::Knob& knob, const char* paramId)
    {
        knob.onDragStart = [this, paramId]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        knob.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        knob.onValueChange = [this, &knob, paramId]
        {
            const float v = static_cast<float> (knob.getValue());
            edit ([paramId, v] (model::Effect& e) { e.params[paramId] = v; }, false);
            repaint();
        };
        addAndMakeVisible (knob);
    }

    void MrToneShaperView::projectChanged()
    {
        refresh();
    }

    void MrToneShaperView::refresh()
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
        ioSwitch.setToggleState (! bypassed, juce::dontSendNotification);

        auto setIdle = [&] (ui::Knob& k, const char* id, float def)
        {
            if (! k.isMouseButtonDown())
                k.setValue (readParam (id, def), juce::dontSendNotification);
        };
        setIdle (toneKnob,   "tone",     0.0f);
        setIdle (bodyKnob,   "body",     0.0f);
        setIdle (outputKnob, "outputDb", 0.0f);

        const float alpha = bypassed ? 0.45f : 1.0f;
        for (auto* k : { &toneKnob, &bodyKnob, &outputKnob })
            k->setAlpha (alpha);
        repaint();
    }

    void MrToneShaperView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    void MrToneShaperView::resized()
    {
        const float cs = currentScale();
        if (chrome == nullptr)
            return;
        chrome->layout (getLocalBounds(), cs);

        const auto bf = chrome->computeBodyFrame (getLocalBounds(), cs, 500, 214, 32);
        const float s = bf.scale, ox = bf.ox, oy = bf.oy;

        const float cy = 128.0f;
        const float dBig = 56.0f;
        const float dOut = 48.0f;
        toneKnob.setBounds   (scaledRect (ox, oy, s, 92.0f  - dBig * 0.5f, cy - dBig * 0.5f, dBig, dBig));
        bodyKnob.setBounds   (scaledRect (ox, oy, s, 212.0f - dBig * 0.5f, cy - dBig * 0.5f, dBig, dBig));
        outputKnob.setBounds (scaledRect (ox, oy, s, 332.0f - dOut * 0.5f, cy - dOut * 0.5f, dOut, dOut));
        ioSwitch.setBounds   (scaledRect (ox, oy, s, 398.0f, 120.0f, 68.0f, 26.0f));
    }

    void MrToneShaperView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome == nullptr)
            return;
        chrome->paint (g, getLocalBounds(), cs, true);

        const auto bf = chrome->computeBodyFrame (getLocalBounds(), cs, 500, 214, 32);
        PluginChrome::paintDeckCard (g, bf.content.toFloat(), cs);
        const float s = bf.scale, ox = bf.ox, oy = bf.oy;
        const float bodyAlpha = bypassed ? 0.45f : 1.0f;

        // Main passive faceplate
        const auto plate = scaledRectF (ox, oy, s, 14.0f, 44.0f, 472.0f, 154.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plate, 8.0f * s);
        g.setColour (colour::line);
        g.drawRoundedRectangle (plate, 8.0f * s, 1.0f);

        g.setColour (colour::textFaint.withAlpha (bodyAlpha));
        g.setFont (font (9.2f * s, Weight::semibold));
        g.drawText ("PASSIVE LINEAR NETWORK  |  NOMINAL 20 dB RECOVERY",
                    scaledRect (ox, oy, s, 24.0f, 52.0f, 452.0f, 16.0f), juce::Justification::centred, false);

        // Dedicated I/O bay
        const auto ioBay = scaledRectF (ox, oy, s, 392.0f, 96.0f, 80.0f, 64.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (ioBay, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (ioBay, 6.0f * s, 1.0f);
        g.setColour (colour::textFaint);
        g.setFont (font (9.0f * s, Weight::semibold));
        g.drawText ("I / O", scaledRect (ox, oy, s, 392.0f, 101.0f, 80.0f, 15.0f), juce::Justification::centred, false);

        const float xs[3] = { 92.0f, 212.0f, 332.0f };
        const char* labels[3] = { "Tone", "Body", "Output" };
        const juce::String values[3] = {
            formatSigned (toneKnob.getValue()),
            formatSigned (bodyKnob.getValue()),
            formatSigned (outputKnob.getValue(), " dB")
        };

        for (int i = 0; i < 3; ++i)
        {
            const float labelY = i < 2 ? 78.0f : 82.0f;
            const float valY   = i < 2 ? 162.0f : 160.0f;
            g.setColour (colour::text.withAlpha (bodyAlpha));
            g.setFont (font (10.2f * s, Weight::semibold));
            g.drawText (labels[i], scaledRect (ox, oy, s, xs[i] - 42.0f, labelY, 84.0f, 16.0f), juce::Justification::centred, false);
            PluginChrome::paintKnobReadout (g, scaledRect (ox, oy, s, xs[i] - 44.0f, valY, 88.0f, 18.0f), values[i], cs);
        }
    }
}
