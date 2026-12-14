#include "MrDenoiseView.h"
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

        float dbToPlotY (float db, float topY, float botY) noexcept
        {
            const float norm = std::clamp ((db - (-90.0f)) / 90.0f, 0.0f, 1.0f);
            return botY - norm * (botY - topY);
        }
    }

    // -----------------------------------------------------------------------------------------
    struct MrDenoiseView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrDenoiseView& o) : owner (o)
        {
            setTooltip ("Drag to resize (50% - 200%). Double-click resets to 100%. Right-click for zoom menu.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (2.0f);
            g.setColour (hovering || dragging ? colour::accent : colour::textDim.withAlpha (0.65f));
            for (int i = 0; i < 3; ++i)
            {
                const float inset = 2.0f + static_cast<float> (i) * 4.0f;
                g.drawLine (r.getRight() - inset, r.getBottom(), r.getRight(), r.getBottom() - inset, 1.3f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            dragging = true;
            startScale = owner.currentScale();
            startScreen = e.getScreenPosition();
            owner.draggingScale = true;
            owner.liveDragScale = startScale;
            owner.repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const auto delta = e.getScreenPosition() - startScreen;
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrDenoiseView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrDenoiseView::baseHeight);
            const float next = MrDenoiseView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
            owner.liveDragScale = next;
            if (owner.onScaleRequested)
                owner.onScaleRequested (next);
            owner.repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            dragging = false;
            owner.draggingScale = false;
            owner.repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (owner.onScaleRequested)
                owner.onScaleRequested (MrDenoiseView::defaultScale);
        }

        MrDenoiseView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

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

        powerButton.setClickingTogglesState (false);
        powerButton.setTooltip ("Toggle Mr Denoise active or bypassed");
        powerButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (powerButton);

        presetsButton.setTooltip ("Browse Mr Denoise presets or save your own");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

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

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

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
        powerButton.setToggleState (! bypassed, juce::dontSendNotification);
        powerButton.setButtonText (bypassed ? "BYPASSED" : "ACTIVE");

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
        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            tel = dsp::mrDenoise::readTelemetry (*fx);
            repaint();
        }
    }

    void MrDenoiseView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set current size as default for Mr Denoise");
        menu.addItem (1002, "Reset Mr Denoise default size (100%)");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrDenoiseView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrDenoiseView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrDenoiseView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrDenoiseView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrDenoiseView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    void MrDenoiseView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);

        const float s = currentScale();
        const float drawW = static_cast<float> (baseWidth) * s;
        const float drawH = static_cast<float> (baseHeight) * s;
        const float ox = (static_cast<float> (getWidth()) - drawW) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - drawH) * 0.5f;
        const float dimAlpha = bypassed ? 0.45f : 1.0f;

        // Top header bar
        g.setColour (colour::raised);
        g.fillRect (scaledRectF (ox, oy, s, 0.0f, 0.0f, static_cast<float> (baseWidth), 32.0f));
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (oy + 32.0f * s), ox, ox + drawW);

        g.setColour (colour::text);
        g.setFont (font (std::max (8.0f, 13.0f * s), Weight::semibold));
        g.drawFittedText ("Mr Denoise", scaledRect (ox, oy, s, 14.0f, 6.0f, 94.0f, 20.0f), juce::Justification::centredLeft, 1, 0.75f);

        g.setColour (colour::textFaint);
        g.setFont (font (std::max (7.0f, 10.0f * s)));
        g.drawFittedText ("Stationary Spectral Denoiser" + middot() + "STFT 1024 smp",
                          scaledRect (ox, oy, s, 108.0f, 7.0f, 300.0f, 18.0f), juce::Justification::centredLeft, 1, 0.7f);

        // Top Spectral Visualizer Card
        auto specCard = scaledRectF (ox, oy, s, 14.0f, 42.0f, 552.0f, 86.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (specCard, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (specCard, size::radius * s, 1.0f);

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
        g.setColour (colour::raised);
        g.fillRoundedRectangle (capCard, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (capCard, size::radius * s, 1.0f);

        g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::max (6.5f, 9.2f * s), Weight::semibold));
        g.drawFittedText ("NOISE PROFILE CAPTURE", scaledRect (ox, oy, s, 26.0f, 144.0f, 188.0f, 14.0f), juce::Justification::centredLeft, 1, 0.7f);

        // Bottom Right: 4 Spectral Suppression Knobs Card
        auto ctrlCard = scaledRectF (ox, oy, s, 236.0f, 138.0f, 330.0f, 96.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (ctrlCard, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (ctrlCard, size::radius * s, 1.0f);

        auto drawK = [&] (float cx, const juce::String& lbl, const juce::String& val)
        {
            g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::max (6.5f, 9.2f * s), Weight::semibold));
            g.drawFittedText (lbl, scaledRect (ox, oy, s, cx - 38.0f, 145.0f, 76.0f, 14.0f), juce::Justification::centred, 1, 0.7f);

            g.setColour (colour::text.withMultipliedAlpha (dimAlpha));
            g.setFont (monoFont (std::max (7.0f, 9.8f * s)));
            g.drawFittedText (val, scaledRect (ox, oy, s, cx - 38.0f, 212.0f, 76.0f, 16.0f), juce::Justification::centred, 1, 0.7f);
        };

        const double sens = sensitivityKnob.getValue();
        const double outV = outputKnob.getValue();
        drawK (280.0f, "REDUCTION",   juce::String (reductionKnob.getValue(), 1) + " dB");
        drawK (362.0f, "SENSITIVITY", (sens > 0.05 ? "+" : "") + juce::String (sens, 1) + " dB");
        drawK (444.0f, "SMOOTHING",   juce::String (juce::roundToInt (smoothingKnob.getValue() * 100.0)) + "%");
        drawK (526.0f, "OUTPUT",      (outV > 0.05 ? "+" : "") + juce::String (outV, 1) + " dB");

        if (draggingScale)
        {
            auto badge = scaledRectF (ox, oy, s, 258.0f, 7.0f, 64.0f, 18.0f);
            g.setColour (colour::accent);
            g.fillRoundedRectangle (badge, size::radiusSmall * s);
            g.setColour (colour::onAccent);
            g.setFont (monoFont (std::max (7.5f, 10.5f * s)));
            g.drawFittedText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                              badge.toNearestInt(), juce::Justification::centred, 1);
        }
    }

    void MrDenoiseView::resized()
    {
        const float s = currentScale();
        const float drawW = static_cast<float> (baseWidth) * s;
        const float drawH = static_cast<float> (baseHeight) * s;
        const float ox = (static_cast<float> (getWidth()) - drawW) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - drawH) * 0.5f;

        presetsButton.setBounds (scaledRect (ox, oy, s, 424.0f, 6.0f, 62.0f, 20.0f));
        powerButton.setBounds (scaledRect (ox, oy, s, 494.0f, 6.0f, 74.0f, 20.0f));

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

        const int grip = std::max (14, juce::roundToInt (18.0f * s));
        resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
    }
}
