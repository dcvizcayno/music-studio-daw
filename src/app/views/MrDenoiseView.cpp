#include "MrDenoiseView.h"

#include "../SetupSettings.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int legacyBodyW = 580;
        constexpr int legacyTotalH = 248;
        constexpr int legacyHeaderH = 32;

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

        float dbToPlotY (float db, float topY, float botY) noexcept
        {
            const float norm = std::clamp ((db - (-90.0f)) / 90.0f, 0.0f, 1.0f);
            return botY - norm * (botY - topY);
        }
    }

    // -----------------------------------------------------------------------------------------
    float MrDenoiseView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrDenoiseDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrDenoiseView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrDenoiseDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrDenoiseView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrDenoiseDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrDenoiseView::MrDenoiseView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        learnButton.setClickingTogglesState (false);
        learnButton.setTooltip ("Click during a noise-only gap to capture the stationary noise profile; click again to lock and save it");
        learnButton.onClick = [this]
        {
            const bool turningOff = learnButton.getToggleState();
            std::string capturedState;
            if (turningOff)
                if (const auto* fx = studio.player().builtInEffect (effectId))
                    capturedState = fx->saveState();
            edit ([turningOff, capturedState] (model::Effect& e)
            {
                e.params["learn"] = turningOff ? 0.0f : 1.0f;
                if (turningOff && ! capturedState.empty())
                    e.pluginState = model::SharedBlob (capturedState);
            }, true);
        };
        addAndMakeVisible (learnButton);

        resetButton.setTooltip ("Clear the learned noise profile for this instance");
        resetButton.onClick = [this]
        {
            edit ([] (model::Effect& e)
            {
                e.params["learn"] = 0.0f;
                e.pluginState.clear();
            }, true);
        };
        addAndMakeVisible (resetButton);

        noiseOnlyButton.setClickingTogglesState (false);
        noiseOnlyButton.setTooltip ("Audition only the removed noise signal (resets OFF on session reopen)");
        noiseOnlyButton.onClick = [this]
        {
            const float next = noiseOnlyButton.getToggleState() ? 0.0f : 1.0f;
            edit ([next] (model::Effect& e) { e.params["noiseOnly"] = next; }, true);
        };
        addAndMakeVisible (noiseOnlyButton);

        reductionKnob.setTooltip ("Capped maximum noise reduction (0 to 24 dB; 0 dB = unity dry)");
        sensitivityKnob.setTooltip ("Offset relative to learned noise profile (-12 to +12 dB)");
        smoothingKnob.setTooltip ("Spectral and temporal smoothing (reduces musical noise artifacts)");
        outputKnob.setTooltip ("Clean output trim (-12 to +12 dB)");

        wireKnob (reductionKnob,   "reductionDb");
        wireKnob (sensitivityKnob, "sensitivity");
        wireKnob (smoothingKnob,   "smoothing");
        wireKnob (outputKnob,      "outputDb");

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrDenoise, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float next) { MrDenoiseView::saveDefaultScale (next); };
        chrome->onResetDefaultScale = [] { MrDenoiseView::resetDefaultScale(); };
        chrome->attachToHost();

        studio.addListener (this);
        refresh();
        startTimerHz (25);
    }

    MrDenoiseView::~MrDenoiseView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrDenoiseView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    int MrDenoiseView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrDenoiseView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    void MrDenoiseView::wireKnob (ui::Knob& knob, const char* paramId)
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

    void MrDenoiseView::projectChanged()
    {
        refresh();
    }

    void MrDenoiseView::refresh()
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

        const bool isLearning = readParam ("learn", 0.0f) >= 0.5f;
        learnButton.setToggleState (isLearning, juce::dontSendNotification);
        learnButton.setButtonText (isLearning ? "LEARNING..." : "LEARN NOISE");
        noiseOnlyButton.setToggleState (readParam ("noiseOnly", 0.0f) >= 0.5f, juce::dontSendNotification);

        auto setIdle = [&] (ui::Knob& k, const char* id, float def)
        {
            if (! k.isMouseButtonDown())
                k.setValue (readParam (id, def), juce::dontSendNotification);
        };
        setIdle (reductionKnob,   "reductionDb", 12.0f);
        setIdle (sensitivityKnob, "sensitivity", 0.0f);
        setIdle (smoothingKnob,   "smoothing",   0.45f);
        setIdle (outputKnob,      "outputDb",    0.0f);

        const float alpha = bypassed ? 0.45f : 1.0f;
        for (auto* k : { &reductionKnob, &sensitivityKnob, &smoothingKnob, &outputKnob })
            k->setAlpha (alpha);
        learnButton.setAlpha (alpha);
        resetButton.setAlpha (alpha);
        noiseOnlyButton.setAlpha (alpha);
        repaint();
    }

    void MrDenoiseView::timerCallback()
    {
        if (chrome != nullptr)
            chrome->syncAutomatedValues();
        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            tel = dsp::mrDenoise::readTelemetry (*fx);
            repaint();
        }
    }

    void MrDenoiseView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    void MrDenoiseView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->paint (g, getLocalBounds(), cs, true);

        const auto bf = chrome != nullptr
            ? chrome->computeBodyFrame (getLocalBounds(), cs, legacyBodyW, legacyTotalH, legacyHeaderH)
            : PluginChrome::BodyFrame { cs, 0.0f, 0.0f, getLocalBounds() };
        const float s = bf.scale;
        const float ox = bf.ox;
        const float oy = bf.oy;
        const float dimAlpha = bypassed ? 0.45f : 1.0f;

        // Top Spectral Visualizer Card
        auto specCard = scaledRectF (ox, oy, s, 14.0f, 42.0f, 552.0f, 86.0f);
        PluginChrome::paintDeckCard (g, specCard, cs);

        juce::String profStatus;
        if (tel.learning)
            profStatus = "NOISE PROFILE" + middot() + "CAPTURING (" + juce::String (tel.learnedFrames) + " frames)...";
        else if (tel.learned)
        {
            const double sec = static_cast<double> (tel.learnedFrames * dsp::mrDenoise::hopSize) / std::max (1.0, tel.sampleRate);
            profStatus = "NOISE PROFILE" + middot() + "LEARNED (" + juce::String (tel.sampleRate / 1000.0, 1) + " kHz" + middot() + juce::String (sec, 1) + " s)";
        }
        else
            profStatus = "NOISE PROFILE" + middot() + "EMPTY (CLICK LEARN NOISE ON A QUIET GAP)";

        g.setColour ((tel.learning ? colour::danger : tel.learned ? colour::textDim : colour::textFaint).withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::max (6.5f, 9.2f * s), Weight::semibold));
        g.drawFittedText (profStatus, scaledRect (ox, oy, s, 26.0f, 46.0f, 386.0f, 14.0f), juce::Justification::centredLeft, 1, 0.7f);

        const juce::String attenTxt = bypassed ? "0.0 dB (BYP)" : ("ATTEN: " + juce::String (tel.avgAttenuationDb, 1) + " dB");
        g.setColour ((bypassed ? colour::textFaint : colour::success).withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (7.0f, 10.0f * s)));
        g.drawFittedText (attenTxt, scaledRect (ox, oy, s, 418.0f, 46.0f, 136.0f, 14.0f), juce::Justification::centredRight, 1, 0.75f);

        const float pLeft = ox + 26.0f * s;
        const float pRight = ox + 554.0f * s;
        const float pTop = oy + 64.0f * s;
        const float pBot = oy + 114.0f * s;

        g.setColour (colour::hairline.withMultipliedAlpha (dimAlpha));
        g.drawHorizontalLine (juce::roundToInt (pTop + (pBot - pTop) * 0.35f), pLeft, pRight);
        g.drawHorizontalLine (juce::roundToInt (pTop + (pBot - pTop) * 0.70f), pLeft, pRight);

        // Live Spectrum Path
        juce::Path livePath;
        for (int b = 0; b < dsp::mrDenoise::displayBands; ++b)
        {
            const float x = pLeft + (static_cast<float> (b) / static_cast<float> (dsp::mrDenoise::displayBands - 1)) * (pRight - pLeft);
            const float y = dbToPlotY (tel.liveSpectrumDb[static_cast<size_t> (b)], pTop, pBot);
            if (b == 0) livePath.startNewSubPath (x, y);
            else        livePath.lineTo (x, y);
        }
        juce::Path liveFill (livePath);
        liveFill.lineTo (pRight, pBot);
        liveFill.lineTo (pLeft, pBot);
        liveFill.closeSubPath();
        g.setColour (colour::accent.withAlpha (0.20f * dimAlpha));
        g.fillPath (liveFill);
        g.setColour (colour::accent.withMultipliedAlpha (dimAlpha));
        g.strokePath (livePath, juce::PathStrokeType (1.5f));

        // Learned Noise Profile Curve
        if (tel.learned)
        {
            juce::Path profPath;
            for (int b = 0; b < dsp::mrDenoise::displayBands; ++b)
            {
                const float x = pLeft + (static_cast<float> (b) / static_cast<float> (dsp::mrDenoise::displayBands - 1)) * (pRight - pLeft);
                const float y = dbToPlotY (tel.profileSpectrumDb[static_cast<size_t> (b)], pTop, pBot);
                if (b == 0) profPath.startNewSubPath (x, y);
                else        profPath.lineTo (x, y);
            }
            g.setColour (colour::warning.withMultipliedAlpha (dimAlpha));
            g.strokePath (profPath, juce::PathStrokeType (1.8f));
        }

        if (s >= 0.65f)
        {
            g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
            g.setFont (monoFont (std::max (6.5f, 8.5f * s)));
            g.drawFittedText ("60 Hz",  scaledRect (ox, oy, s, 26.0f,  114.0f, 44.0f, 12.0f), juce::Justification::centredLeft, 1);
            g.drawFittedText ("500 Hz", scaledRect (ox, oy, s, 186.0f, 114.0f, 52.0f, 12.0f), juce::Justification::centred, 1);
            g.drawFittedText ("2 kHz",  scaledRect (ox, oy, s, 348.0f, 114.0f, 52.0f, 12.0f), juce::Justification::centred, 1);
            g.drawFittedText ("16 kHz", scaledRect (ox, oy, s, 502.0f, 114.0f, 52.0f, 12.0f), juce::Justification::centredRight, 1);
        }

        // Bottom Left: Noise Profile Capture Card
        auto capCard = scaledRectF (ox, oy, s, 14.0f, 138.0f, 212.0f, 96.0f);
        PluginChrome::paintDeckCard (g, capCard, cs);

        g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::max (6.5f, 9.2f * s), Weight::semibold));
        g.drawFittedText ("NOISE PROFILE CAPTURE", scaledRect (ox, oy, s, 26.0f, 144.0f, 188.0f, 14.0f), juce::Justification::centredLeft, 1, 0.7f);

        // Bottom Right: 4 Spectral Suppression Knobs Card
        auto ctrlCard = scaledRectF (ox, oy, s, 236.0f, 138.0f, 330.0f, 96.0f);
        PluginChrome::paintDeckCard (g, ctrlCard, cs);

        auto drawK = [&] (float cx, const juce::String& lbl, const juce::String& val)
        {
            g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::max (6.5f, 9.2f * s), Weight::semibold));
            g.drawFittedText (lbl, scaledRect (ox, oy, s, cx - 38.0f, 145.0f, 76.0f, 14.0f), juce::Justification::centred, 1, 0.7f);

            PluginChrome::paintKnobReadout (g, scaledRect (ox, oy, s, cx - 34.0f, 210.0f, 68.0f, 18.0f), val, cs);
        };

        const double sens = sensitivityKnob.getValue();
        const double outV = outputKnob.getValue();
        drawK (280.0f, "REDUCTION",   juce::String (reductionKnob.getValue(), 1) + " dB");
        drawK (362.0f, "SENSITIVITY", (sens > 0.05 ? "+" : "") + juce::String (sens, 1) + " dB");
        drawK (444.0f, "SMOOTHING",   juce::String (juce::roundToInt (smoothingKnob.getValue() * 100.0)) + "%");
        drawK (526.0f, "OUTPUT",      (outV > 0.05 ? "+" : "") + juce::String (outV, 1) + " dB");
    }

    void MrDenoiseView::resized()
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->layout (getLocalBounds(), cs);

        const auto bf = chrome != nullptr
            ? chrome->computeBodyFrame (getLocalBounds(), cs, legacyBodyW, legacyTotalH, legacyHeaderH)
            : PluginChrome::BodyFrame { cs, 0.0f, 0.0f, getLocalBounds() };
        const float s = bf.scale;
        const float ox = bf.ox;
        const float oy = bf.oy;

        learnButton.setBounds (scaledRect (ox, oy, s, 26.0f, 162.0f, 118.0f, 28.0f));
        resetButton.setBounds (scaledRect (ox, oy, s, 150.0f, 162.0f, 64.0f, 28.0f));
        noiseOnlyButton.setBounds (scaledRect (ox, oy, s, 26.0f, 196.0f, 188.0f, 26.0f));

        auto place = [&] (ui::Knob& k, float cx)
        {
            k.setBounds (scaledRect (ox, oy, s, cx - 22.0f, 163.0f, 44.0f, 44.0f));
        };
        place (reductionKnob,   280.0f);
        place (sensitivityKnob, 362.0f);
        place (smoothingKnob,   444.0f);
        place (outputKnob,      526.0f);
    }
}
