#include "MrTremoloView.h"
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

        juce::String degreeSymbol()
        {
            return juce::String::charToString (0x00b0);
        }

        float evalPreviewWave (int shape, float phase) noexcept
        {
            float p = phase - std::floor (phase);
            if (p < 0.0f) p += 1.0f;
            switch (shape)
            {
                case 1:
                    if (p < 0.25f) return 4.0f * p;
                    if (p < 0.75f) return 2.0f - 4.0f * p;
                    return 4.0f * p - 4.0f;
                case 2:
                    return std::tanh (4.5f * std::sin (juce::MathConstants<float>::twoPi * p)) / std::tanh (4.5f);
                case 3:
                    return p < 0.02f ? (-1.0f + 2.0f * (p / 0.02f)) : (1.0f - 2.0f * p);
                case 0:
                default:
                    return std::sin (juce::MathConstants<float>::twoPi * p);
            }
        }
    }

    // -----------------------------------------------------------------------------------------
    struct MrTremoloView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrTremoloView& o) : owner (o)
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrTremoloView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrTremoloView::baseHeight);
            const float next = MrTremoloView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrTremoloView::defaultScale);
        }

        MrTremoloView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    float MrTremoloView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrTremoloDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrTremoloView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrTremoloDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrTremoloView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrTremoloDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrTremoloView::MrTremoloView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        powerButton.setClickingTogglesState (false);
        powerButton.setTooltip ("Toggle Mr Tremolo active or bypassed");
        powerButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (powerButton);

        presetsButton.setTooltip ("Browse Mr Tremolo / AutoPan presets or save your own");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        tremoloButton.setClickingTogglesState (false);
        tremoloButton.setTooltip ("Tremolo mode: stereo amplitude modulation");
        tremoloButton.onClick = [this] { edit ([] (model::Effect& e) { e.params["mode"] = 0.0f; }, true); };
        addAndMakeVisible (tremoloButton);

        autoPanButton.setClickingTogglesState (false);
        autoPanButton.setTooltip ("AutoPan mode: constant-power (-3 dB) stereo panning");
        autoPanButton.onClick = [this] { edit ([] (model::Effect& e) { e.params["mode"] = 1.0f; }, true); };
        addAndMakeVisible (autoPanButton);

        syncButton.setClickingTogglesState (false);
        syncButton.setTooltip ("Lock modulation cycle to the song tempo and beat grid");
        syncButton.onClick = [this]
        {
            const float next = syncOn ? 0.0f : 1.0f;
            edit ([next] (model::Effect& e) { e.params["sync"] = next; }, true);
        };
        addAndMakeVisible (syncButton);

        rateKnob.setSkewFactorFromMidPoint (std::sqrt (0.1 * 20.0));
        syncRateKnob.setRange (0.0, 10.0, 1.0);
        shapeKnob.setRange (0.0, 3.0, 1.0);

        rateKnob.setTooltip ("Free LFO frequency (0.1 to 20.0 Hz)");
        syncRateKnob.setTooltip ("Tempo-synced note division (1/32 to 4 bars)");
        depthKnob.setTooltip ("Modulation depth (0% exact dry to 100% full sweep)");
        shapeKnob.setTooltip ("LFO waveform: Sine, Triangle, Soft Square, or Saw");
        phaseKnob.setTooltip ("Stereo / LFO phase offset (0 to 180 degrees)");
        smoothKnob.setTooltip ("Envelope edge smoothing for click-free Square/Saw shapes");
        outputKnob.setTooltip ("Calibrated output trim (-12.0 to +12.0 dB)");

        wireKnob (rateKnob,     "rate");
        wireKnob (syncRateKnob, "syncRate");
        wireKnob (depthKnob,    "depth");
        wireKnob (shapeKnob,    "shape");
        wireKnob (phaseKnob,    "phaseDeg");
        wireKnob (smoothKnob,   "smooth");
        wireKnob (outputKnob,   "outputDb");

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrTremoloView::~MrTremoloView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrTremoloView::effect() { return studio.project().findEffect (effectId); }

    int MrTremoloView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrTremoloView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrTremoloView::wireKnob (ui::Knob& knob, const char* paramId)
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

    void MrTremoloView::projectChanged()
    {
        refresh();
    }

    void MrTremoloView::refresh()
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

        mode = std::clamp (juce::roundToInt (readParam ("mode", 0.0f)), 0, 1);
        tremoloButton.setToggleState (mode == 0, juce::dontSendNotification);
        autoPanButton.setToggleState (mode == 1, juce::dontSendNotification);

        syncOn = readParam ("sync", 1.0f) >= 0.5f;
        syncButton.setToggleState (syncOn, juce::dontSendNotification);

        auto setIdle = [&] (ui::Knob& k, const char* id, float def)
        {
            if (! k.isMouseButtonDown())
                k.setValue (readParam (id, def), juce::dontSendNotification);
        };
        setIdle (rateKnob,     "rate",     2.0f);
        setIdle (syncRateKnob, "syncRate", 4.0f);
        setIdle (depthKnob,    "depth",    0.70f);
        setIdle (shapeKnob,    "shape",    0.0f);
        setIdle (phaseKnob,    "phaseDeg", 0.0f);
        setIdle (smoothKnob,   "smooth",   0.20f);
        setIdle (outputKnob,   "outputDb", 0.0f);

        rateKnob.setVisible (! syncOn);
        syncRateKnob.setVisible (syncOn);

        const float alpha = bypassed ? 0.45f : 1.0f;
        for (auto* k : { &rateKnob, &syncRateKnob, &depthKnob, &shapeKnob, &phaseKnob, &smoothKnob, &outputKnob })
            k->setAlpha (alpha);
        tremoloButton.setAlpha (alpha);
        autoPanButton.setAlpha (alpha);
        syncButton.setAlpha (alpha);
        repaint();
    }

    void MrTremoloView::timerCallback()
    {
        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            tel = dsp::mrTremolo::readTelemetry (*fx);
            repaint();
        }
    }

    void MrTremoloView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set current size as default for Mr Tremolo");
        menu.addItem (1002, "Reset Mr Tremolo default size (100%)");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrTremoloView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrTremoloView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrTremoloView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrTremoloView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrTremoloView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    void MrTremoloView::resized()
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        presetsButton.setBounds (scaledRect (ox, oy, s, 404.0f, 6.0f, 62.0f, 20.0f));
        powerButton.setBounds   (scaledRect (ox, oy, s, 474.0f, 6.0f, 74.0f, 20.0f));

        tremoloButton.setBounds (scaledRect (ox, oy, s, 24.0f,  52.0f, 84.0f, 24.0f));
        autoPanButton.setBounds (scaledRect (ox, oy, s, 114.0f, 52.0f, 84.0f, 24.0f));
        syncButton.setBounds    (scaledRect (ox, oy, s, 210.0f, 52.0f, 54.0f, 24.0f));

        const float cy = 160.0f;
        const float dStd = 42.0f;
        const float dOut = 38.0f;
        const float xs[6] = { 62.0f, 156.0f, 250.0f, 344.0f, 438.0f, 512.0f };

        rateKnob.setBounds     (scaledRect (ox, oy, s, xs[0] - dStd * 0.5f, cy - dStd * 0.5f, dStd, dStd));
        syncRateKnob.setBounds (scaledRect (ox, oy, s, xs[0] - dStd * 0.5f, cy - dStd * 0.5f, dStd, dStd));
        depthKnob.setBounds    (scaledRect (ox, oy, s, xs[1] - dStd * 0.5f, cy - dStd * 0.5f, dStd, dStd));
        shapeKnob.setBounds    (scaledRect (ox, oy, s, xs[2] - dStd * 0.5f, cy - dStd * 0.5f, dStd, dStd));
        phaseKnob.setBounds    (scaledRect (ox, oy, s, xs[3] - dStd * 0.5f, cy - dStd * 0.5f, dStd, dStd));
        smoothKnob.setBounds   (scaledRect (ox, oy, s, xs[4] - dStd * 0.5f, cy - dStd * 0.5f, dStd, dStd));
        outputKnob.setBounds   (scaledRect (ox, oy, s, xs[5] - dOut * 0.5f, cy - dOut * 0.5f, dOut, dOut));

        if (resizeHandle != nullptr)
        {
            const int grip = std::max (14, juce::roundToInt (18.0f * s));
            resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
        }
    }

    void MrTremoloView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);

        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        // Header bar
        const auto header = scaledRectF (ox, oy, s, 0.0f, 0.0f, static_cast<float> (baseWidth), 32.0f);
        g.setColour (colour::raised);
        g.fillRect (header);
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (header.getBottom()), header.getX(), header.getRight());

        g.setColour (colour::text);
        g.setFont (font (13.0f * s, Weight::semibold));
        g.drawText ("Mr Tremolo", scaledRect (ox, oy, s, 14.0f, 4.0f, 92.0f, 24.0f), juce::Justification::centredLeft, false);

        g.setColour (colour::textFaint);
        g.setFont (font (10.5f * s, Weight::regular));
        g.drawText ("Shared LFO" + middot() + "Tremolo & AutoPan (-3 dB Law)",
                    scaledRect (ox, oy, s, 102.0f, 4.0f, 292.0f, 24.0f), juce::Justification::centredLeft, true);

        const float bodyAlpha = bypassed ? 0.45f : 1.0f;

        // Top Mode + Envelope strip
        const auto strip = scaledRectF (ox, oy, s, 14.0f, 42.0f, 532.0f, 56.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (strip, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (strip, 6.0f * s, 1.0f);

        const auto plot = scaledRectF (ox, oy, s, 282.0f, 47.0f, 252.0f, 34.0f);
        const float midY = plot.getCentreY();
        const float ampY = (plot.getHeight() * 0.42f) * std::clamp (static_cast<float> (depthKnob.getValue()), 0.08f, 1.0f);
        const int shape = std::clamp (juce::roundToInt (shapeKnob.getValue()), 0, 3);
        const float phaseOff = static_cast<float> (phaseKnob.getValue()) / 360.0f;

        g.setColour (colour::hairline.withAlpha (0.8f * bodyAlpha));
        g.drawHorizontalLine (juce::roundToInt (midY), plot.getX(), plot.getRight());

        juce::Path pathL, pathR;
        constexpr int steps = 64;
        for (int i = 0; i <= steps; ++i)
        {
            const float u = static_cast<float> (i) / static_cast<float> (steps);
            const float x = plot.getX() + u * plot.getWidth();
            const float p = u * 2.0f + tel.phase;
            const float wL = evalPreviewWave (shape, p);
            const float wR = mode == 1 ? -evalPreviewWave (shape, p + phaseOff) : evalPreviewWave (shape, p + phaseOff);
            const float yL = midY - wL * ampY;
            const float yR = midY - wR * ampY;
            if (i == 0)
            {
                pathL.startNewSubPath (x, yL);
                pathR.startNewSubPath (x, yR);
            }
            else
            {
                pathL.lineTo (x, yL);
                pathR.lineTo (x, yR);
            }
        }

        const auto primaryCol = mode == 1 ? colour::success : colour::accent;
        g.setColour (primaryCol.withAlpha (0.95f * bodyAlpha));
        g.strokePath (pathL, juce::PathStrokeType (1.8f * s, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        if (mode == 1 || phaseKnob.getValue() > 1.0)
        {
            juce::Path dashedR;
            const float dashLens[2] = { 4.0f * s, 2.5f * s };
            juce::PathStrokeType (1.4f * s).createDashedStroke (dashedR, pathR, dashLens, 2);
            g.setColour (colour::warning.withAlpha (0.85f * bodyAlpha));
            g.fillPath (dashedR);
        }

        const auto rateText = syncOn
            ? juce::String (dsp::choiceName (dsp::mrTremolo::specs()[dsp::mrTremolo::syncRateIndex],
                                             static_cast<float> (syncRateKnob.getValue())))
            : (juce::String (rateKnob.getValue(), 2) + " Hz");

        g.setColour (colour::textFaint.withAlpha (bodyAlpha));
        g.setFont (monoFont (8.8f * s));
        g.drawText ((mode == 1 ? juce::String ("AUTOPAN -3 dB LAW") : juce::String ("L / R MODULATION ENVELOPE"))
                        + middot() + rateText + (syncOn ? " SYNC" : ""),
                    scaledRect (ox, oy, s, 282.0f, 82.0f, 254.0f, 13.0f), juce::Justification::centredLeft, true);

        // Bottom 6-knob deck
        const auto deck = scaledRectF (ox, oy, s, 14.0f, 108.0f, 532.0f, 104.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (deck, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (deck, 6.0f * s, 1.0f);

        const auto shapeText = juce::String (dsp::choiceName (dsp::mrTremolo::specs()[dsp::mrTremolo::shapeIndex],
                                                              static_cast<float> (shapeKnob.getValue())));
        const double outDb = outputKnob.getValue();
        const auto outText = (outDb > 0.05 ? "+" : "") + juce::String (outDb, 1) + " dB";

        const float xs[6] = { 62.0f, 156.0f, 250.0f, 344.0f, 438.0f, 512.0f };
        const char* labels[6] = { "RATE", "DEPTH", "SHAPE", "PHASE", "SMOOTH", "OUTPUT" };
        const juce::String values[6] = {
            rateText,
            juce::String (juce::roundToInt (depthKnob.getValue() * 100.0)) + "%",
            shapeText,
            juce::String (juce::roundToInt (phaseKnob.getValue())) + degreeSymbol(),
            juce::String (juce::roundToInt (smoothKnob.getValue() * 100.0)) + "%",
            outText
        };

        for (int i = 0; i < 6; ++i)
        {
            g.setColour (colour::textDim.withAlpha (bodyAlpha));
            g.setFont (font (9.5f * s, Weight::semibold));
            g.drawText (labels[i], scaledRect (ox, oy, s, xs[i] - 40.0f, 118.0f, 80.0f, 15.0f), juce::Justification::centred, false);

            g.setColour (colour::text.withAlpha (bodyAlpha));
            g.setFont (monoFont (9.8f * s));
            g.drawText (values[i], scaledRect (ox, oy, s, xs[i] - 42.0f, 186.0f, 84.0f, 16.0f), juce::Justification::centred, true);
        }

        if (draggingScale)
        {
            const auto badge = scaledRectF (ox, oy, s, baseWidth - 78.0f, baseHeight - 26.0f, 54.0f, 18.0f);
            g.setColour (colour::control);
            g.fillRoundedRectangle (badge, 4.0f * s);
            g.setColour (colour::accent);
            g.drawRoundedRectangle (badge, 4.0f * s, 1.0f);
            g.setColour (colour::text);
            g.setFont (monoFont (9.5f * s));
            g.drawText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%", badge.toNearestInt(), juce::Justification::centred, false);
        }
    }
}
