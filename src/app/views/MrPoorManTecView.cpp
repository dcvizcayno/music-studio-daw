#include "MrPoorManTecView.h"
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
    }

    // -----------------------------------------------------------------------------------------
    struct MrPoorManTecView::RedBypassButton final : public juce::Button
    {
        explicit RedBypassButton (MrPoorManTecView& o) : juce::Button ("BYPASS"), owner (o)
        {
            setTooltip ("Hardware-style BYPASS: red lit = BYPASSED (dry); raised dim = ACTIVE (processing).");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paintButton (juce::Graphics& g, bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override
        {
            const float s = owner.currentScale();
            const auto r = getLocalBounds().toFloat().reduced (1.0f);
            const bool isBypassed = owner.bypassed;

            const auto bg = isBypassed
                ? (shouldDrawButtonAsDown ? colour::danger.darker (0.15f) : colour::danger)
                : (shouldDrawButtonAsDown ? colour::control.darker (0.1f)
                   : (shouldDrawButtonAsHighlighted ? colour::control.brighter (0.08f) : colour::control));

            g.setColour (bg);
            g.fillRoundedRectangle (r, 8.0f * s);
            g.setColour (colour::danger);
            g.drawRoundedRectangle (r, 8.0f * s, (isBypassed ? 2.2f : 1.4f) * s);

            // Indicator jewel dot
            const float dotR = 4.6f * s;
            const float cx = r.getCentreX();
            const float dotY = r.getY() + 17.0f * s;
            g.setColour (isBypassed ? colour::onAccent : colour::danger.withAlpha (0.45f));
            g.fillEllipse (cx - dotR, dotY - dotR, dotR * 2.0f, dotR * 2.0f);

            g.setColour (isBypassed ? colour::onAccent : colour::text);
            g.setFont (font (10.0f * s, Weight::semibold));
            g.drawText ("BYPASS", r.withTrimmedTop (24.0f * s).removeFromTop (15.0f * s).toNearestInt(),
                        juce::Justification::centred, false);

            g.setColour (isBypassed ? colour::onAccent : colour::textDim);
            g.setFont (monoFont (8.2f * s));
            g.drawText (isBypassed ? "BYPASSED (DRY)" : "ACTIVE",
                        r.withTrimmedTop (39.0f * s).removeFromTop (14.0f * s).toNearestInt(),
                        juce::Justification::centred, true);
        }

        MrPoorManTecView& owner;
    };

    // -----------------------------------------------------------------------------------------
    float MrPoorManTecView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrPoorManTecDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrPoorManTecView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrPoorManTecDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrPoorManTecView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrPoorManTecDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrPoorManTecView::MrPoorManTecView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrPoorManTec, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float sc) { MrPoorManTecView::saveDefaultScale (sc); };
        chrome->onResetDefaultScale = [this]
        {
            MrPoorManTecView::resetDefaultScale();
            if (onScaleRequested)
                onScaleRequested (MrPoorManTecView::defaultScale);
        };
        chrome->attachToHost();

        auto toggleBypass = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };

        redBypassButton = std::make_unique<RedBypassButton> (*this);
        redBypassButton->onClick = toggleBypass;
        addAndMakeVisible (*redBypassButton);

        lfFreqKnob.setRange (0.0, 5.0, 1.0);
        hfFreqKnob.setRange (0.0, 6.0, 1.0);

        lfBoostKnob.setTooltip ("Low-frequency passive boost dial (0.0 to 10.0)");
        lfAttenKnob.setTooltip ("Low-frequency passive attenuation dial (0.0 to 10.0; distinct curve from Boost)");
        lfFreqKnob.setTooltip  ("Stepped LF frequency selector: 20, 30, 40, 60, 70, 100 Hz");
        tpDriveKnob.setTooltip ("Line-amp TP Drive above calibrated CAL unity (0.0 CAL to +12.0 dB; no oversampling)");
        outputKnob.setTooltip  ("Clean post-amplifier output trim (-24.0 to +12.0 dB)");
        hfBoostKnob.setTooltip ("High-frequency passive boost dial (0.0 to 10.0)");
        hfAttenKnob.setTooltip ("High-frequency passive attenuation dial (0.0 to 10.0; shares HF Freq selector)");
        hfFreqKnob.setTooltip  ("Shared stepped HF frequency selector: 3, 4, 5, 8, 10, 12, 16 kHz");

        wireKnob (lfBoostKnob, "lfBoost");
        wireKnob (lfAttenKnob, "lfAtten");
        wireKnob (lfFreqKnob,  "lfHz");
        wireKnob (tpDriveKnob, "tpDriveDb");
        wireKnob (outputKnob,  "outputDb");
        wireKnob (hfBoostKnob, "hfBoost");
        wireKnob (hfAttenKnob, "hfAtten");
        wireKnob (hfFreqKnob,  "hfKHz");

        setSize (baseWidth, baseHeight);
        studio.addListener (this);
        refresh();
    }

    MrPoorManTecView::~MrPoorManTecView()
    {
        studio.removeListener (this);
    }

    model::Effect* MrPoorManTecView::effect() { return studio.project().findEffect (effectId); }

    int MrPoorManTecView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrPoorManTecView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrPoorManTecView::wireKnob (ui::Knob& knob, const char* paramId)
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

    void MrPoorManTecView::projectChanged()
    {
        refresh();
    }

    void MrPoorManTecView::refresh()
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

        auto setIdle = [&] (ui::Knob& k, const char* id, float def)
        {
            if (! k.isMouseButtonDown())
                k.setValue (readParam (id, def), juce::dontSendNotification);
        };
        setIdle (lfBoostKnob, "lfBoost",   0.0f);
        setIdle (lfAttenKnob, "lfAtten",   0.0f);
        setIdle (lfFreqKnob,  "lfHz",      3.0f);
        setIdle (tpDriveKnob, "tpDriveDb", 0.0f);
        setIdle (outputKnob,  "outputDb",  0.0f);
        setIdle (hfBoostKnob, "hfBoost",   0.0f);
        setIdle (hfAttenKnob, "hfAtten",   0.0f);
        setIdle (hfFreqKnob,  "hfKHz",     4.0f);

        const float alpha = bypassed ? 0.45f : 1.0f;
        for (auto* k : { &lfBoostKnob, &lfAttenKnob, &lfFreqKnob, &tpDriveKnob, &outputKnob, &hfBoostKnob, &hfAttenKnob, &hfFreqKnob })
            k->setAlpha (alpha);
        if (redBypassButton != nullptr)
            redBypassButton->repaint();
        repaint();
    }

    void MrPoorManTecView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    void MrPoorManTecView::resized()
    {
        const float cs = currentScale();
        if (chrome == nullptr)
            return;
        chrome->layout (getLocalBounds(), cs);

        const auto bf = chrome->computeBodyFrame (getLocalBounds(), cs, 640, 310, 32);
        const float s = bf.scale, ox = bf.ox, oy = bf.oy;

        // Left LF bay
        const float dLarge = 56.0f;
        const float dSel   = 48.0f;
        const float dUtil  = 40.0f;
        lfBoostKnob.setBounds (scaledRect (ox, oy, s, 82.0f  - dLarge * 0.5f, 128.0f - dLarge * 0.5f, dLarge, dLarge));
        lfAttenKnob.setBounds (scaledRect (ox, oy, s, 184.0f - dLarge * 0.5f, 128.0f - dLarge * 0.5f, dLarge, dLarge));
        lfFreqKnob.setBounds  (scaledRect (ox, oy, s, 133.0f - dSel   * 0.5f, 224.0f - dSel   * 0.5f, dSel,   dSel));

        // Center utility bay
        tpDriveKnob.setBounds (scaledRect (ox, oy, s, 288.0f - dUtil * 0.5f, 134.0f - dUtil * 0.5f, dUtil, dUtil));
        outputKnob.setBounds  (scaledRect (ox, oy, s, 352.0f - dUtil * 0.5f, 134.0f - dUtil * 0.5f, dUtil, dUtil));
        if (redBypassButton != nullptr)
            redBypassButton->setBounds (scaledRect (ox, oy, s, 274.0f, 196.0f, 92.0f, 58.0f));

        // Right HF bay
        hfBoostKnob.setBounds (scaledRect (ox, oy, s, 456.0f - dLarge * 0.5f, 128.0f - dLarge * 0.5f, dLarge, dLarge));
        hfAttenKnob.setBounds (scaledRect (ox, oy, s, 558.0f - dLarge * 0.5f, 128.0f - dLarge * 0.5f, dLarge, dLarge));
        hfFreqKnob.setBounds  (scaledRect (ox, oy, s, 507.0f - dSel   * 0.5f, 224.0f - dSel   * 0.5f, dSel,   dSel));
    }

    void MrPoorManTecView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome == nullptr)
            return;
        chrome->paint (g, getLocalBounds(), cs, true);

        const auto bf = chrome->computeBodyFrame (getLocalBounds(), cs, 640, 310, 32);
        PluginChrome::paintDeckCard (g, bf.content.toFloat(), cs);
        const float s = bf.scale, ox = bf.ox, oy = bf.oy;
        const float bodyAlpha = bypassed ? 0.45f : 1.0f;

        // Outer rack faceplate
        const auto plate = scaledRectF (ox, oy, s, 14.0f, 42.0f, 612.0f, 254.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plate, 8.0f * s);
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (plate, 8.0f * s, 1.0f);

        // Left LF section
        const auto lfBay = scaledRectF (ox, oy, s, 26.0f, 56.0f, 214.0f, 226.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (lfBay, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (lfBay, 6.0f * s, 1.0f);

        // Center utility section
        const auto midBay = scaledRectF (ox, oy, s, 252.0f, 56.0f, 136.0f, 226.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (midBay, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (midBay, 6.0f * s, 1.0f);

        // Right HF section
        const auto hfBay = scaledRectF (ox, oy, s, 400.0f, 56.0f, 214.0f, 226.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (hfBay, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (hfBay, 6.0f * s, 1.0f);

        // Section headings
        g.setColour (colour::textDim.withAlpha (bodyAlpha));
        g.setFont (font (9.8f * s, Weight::semibold));
        g.drawText ("LOW FREQUENCY",  scaledRect (ox, oy, s, 26.0f,  62.0f, 214.0f, 16.0f), juce::Justification::centred, false);
        g.drawText ("HIGH FREQUENCY", scaledRect (ox, oy, s, 400.0f, 62.0f, 214.0f, 16.0f), juce::Justification::centred, false);

        g.setColour (colour::text);
        g.setFont (font (10.5f * s, Weight::semibold));
        g.drawText ("Mr PoorMan Tec", scaledRect (ox, oy, s, 252.0f, 62.0f, 136.0f, 15.0f), juce::Justification::centred, false);
        g.setColour (colour::textFaint);
        g.setFont (font (8.2f * s, Weight::regular));
        g.drawText ("Passive Program EQ", scaledRect (ox, oy, s, 252.0f, 76.0f, 136.0f, 13.0f), juce::Justification::centred, false);

        auto drawKnobLabels = [&] (float cx, float labelY, float valY, const juce::String& lbl, const juce::String& val)
        {
            g.setColour (colour::text.withAlpha (bodyAlpha));
            g.setFont (font (9.2f * s, Weight::semibold));
            g.drawText (lbl, scaledRect (ox, oy, s, cx - 44.0f, labelY, 88.0f, 15.0f), juce::Justification::centred, false);
            PluginChrome::paintKnobReadout (g, scaledRect (ox, oy, s, cx - 42.0f, valY, 84.0f, 18.0f), val, cs * 0.88f);
        };

        const auto lfHzTxt = juce::String (dsp::choiceName (dsp::mrPoorManTec::specs()[dsp::mrPoorManTec::lfHzIndex],
                                                            static_cast<float> (lfFreqKnob.getValue())));
        const auto hfHzTxt = juce::String (dsp::choiceName (dsp::mrPoorManTec::specs()[dsp::mrPoorManTec::hfKHzIndex],
                                                            static_cast<float> (hfFreqKnob.getValue())));
        const double tp = tpDriveKnob.getValue();
        const auto tpTxt = tp < 0.05 ? juce::String ("CAL") : ("+" + juce::String (tp, 1) + " dB");
        const double outDb = outputKnob.getValue();
        const auto outTxt = (outDb > 0.05 ? "+" : "") + juce::String (outDb, 1) + " dB";

        drawKnobLabels (82.0f,  84.0f,  159.0f, "LF Boost", juce::String (lfBoostKnob.getValue(), 1));
        drawKnobLabels (184.0f, 84.0f,  159.0f, "LF Atten", juce::String (lfAttenKnob.getValue(), 1));
        drawKnobLabels (133.0f, 184.0f, 252.0f, "LF Freq",  lfHzTxt);

        drawKnobLabels (288.0f, 97.0f,  158.0f, "TP Drive", tpTxt);
        drawKnobLabels (352.0f, 97.0f,  158.0f, "Output",   outTxt);

        drawKnobLabels (456.0f, 84.0f,  159.0f, "HF Boost", juce::String (hfBoostKnob.getValue(), 1));
        drawKnobLabels (558.0f, 84.0f,  159.0f, "HF Atten", juce::String (hfAttenKnob.getValue(), 1));
        drawKnobLabels (507.0f, 184.0f, 252.0f, "HF Freq",  hfHzTxt);
    }
}
