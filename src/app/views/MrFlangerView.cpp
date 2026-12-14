#include "MrFlangerView.h"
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

        juce::String formatFeedback (double v)
        {
            const int pct = juce::roundToInt (v * 100.0);
            return (pct > 0 ? "+" : "") + juce::String (pct) + "%";
        }
    }

    // -----------------------------------------------------------------------------------------
    struct MrFlangerView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrFlangerView& o) : owner (o)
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrFlangerView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrFlangerView::baseHeight);
            const float next = MrFlangerView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrFlangerView::defaultScale);
        }

        MrFlangerView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    float MrFlangerView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrFlangerDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrFlangerView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrFlangerDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrFlangerView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrFlangerDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrFlangerView::MrFlangerView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        powerButton.setClickingTogglesState (false);
        powerButton.setTooltip ("Toggle Mr Flanger active or bypassed");
        powerButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (powerButton);

        presetsButton.setTooltip ("Browse Mr Flanger presets or save your own");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        syncButton.setClickingTogglesState (false);
        syncButton.setTooltip ("Sync LFO sweep period to the song tempo");
        syncButton.onClick = [this]
        {
            const float next = syncOn ? 0.0f : 1.0f;
            edit ([next] (model::Effect& e) { e.params["sync"] = next; }, true);
        };
        addAndMakeVisible (syncButton);

        rateKnob.setSkewFactorFromMidPoint (std::sqrt (0.02 * 8.0));
        delayKnob.setSkewFactorFromMidPoint (std::sqrt (0.3 * 12.0));
        syncRateKnob.setRange (0.0, 9.0, 1.0);

        rateKnob.setTooltip ("Free LFO sweep rate (0.02 to 8.0 Hz)");
        syncRateKnob.setTooltip ("Tempo-synced LFO period (1/16 to 8 bars)");
        depthKnob.setTooltip ("LFO modulation depth (0% static comb to 100% full sweep)");
        delayKnob.setTooltip ("Base comb delay time (0.3 to 12.0 ms)");
        feedbackKnob.setTooltip ("Bipolar feedback (-95% hollow metallic to +95% classic jet)");
        phaseKnob.setTooltip ("Right-channel LFO phase offset (0 to 180 degrees)");
        mixKnob.setTooltip ("Dry/Wet mix (0% exact dry to 100% wet)");

        wireKnob (rateKnob,     "rate");
        wireKnob (syncRateKnob, "syncRate");
        wireKnob (depthKnob,    "depth");
        wireKnob (delayKnob,    "delayMs");
        wireKnob (feedbackKnob, "feedback");
        wireKnob (phaseKnob,    "phaseDeg");
        wireKnob (mixKnob,      "mix");

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrFlangerView::~MrFlangerView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrFlangerView::effect() { return studio.project().findEffect (effectId); }

    int MrFlangerView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrFlangerView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrFlangerView::wireKnob (ui::Knob& knob, const char* paramId)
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

    void MrFlangerView::projectChanged()
    {
        refresh();
    }

    void MrFlangerView::refresh()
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

        syncOn = readParam ("sync", 0.0f) >= 0.5f;
        syncButton.setToggleState (syncOn, juce::dontSendNotification);
        syncButton.setButtonText (syncOn ? "SYNC: ON" : "SYNC: OFF");

        auto setIdle = [&] (ui::Knob& k, const char* id, float def)
        {
            if (! k.isMouseButtonDown())
                k.setValue (readParam (id, def), juce::dontSendNotification);
        };
        setIdle (rateKnob,     "rate",     0.35f);
        setIdle (syncRateKnob, "syncRate", 6.0f);
        setIdle (depthKnob,    "depth",    0.65f);
        setIdle (delayKnob,    "delayMs",  2.4f);
        setIdle (feedbackKnob, "feedback", 0.45f);
        setIdle (phaseKnob,    "phaseDeg", 90.0f);
        setIdle (mixKnob,      "mix",      0.50f);

        rateKnob.setVisible (! syncOn);
        syncRateKnob.setVisible (syncOn);

        const float alpha = bypassed ? 0.45f : 1.0f;
        for (auto* k : { &rateKnob, &syncRateKnob, &depthKnob, &delayKnob, &feedbackKnob, &phaseKnob, &mixKnob })
            k->setAlpha (alpha);
        syncButton.setAlpha (alpha);
        repaint();
    }

    void MrFlangerView::timerCallback()
    {
        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            tel = dsp::mrFlanger::readTelemetry (*fx);
            repaint();
        }
    }

    void MrFlangerView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set current size as default for Mr Flanger");
        menu.addItem (1002, "Reset Mr Flanger default size (100%)");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrFlangerView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrFlangerView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrFlangerView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrFlangerView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrFlangerView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    void MrFlangerView::resized()
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        presetsButton.setBounds (scaledRect (ox, oy, s, 384.0f, 6.0f, 62.0f, 20.0f));
        powerButton.setBounds   (scaledRect (ox, oy, s, 454.0f, 6.0f, 74.0f, 20.0f));
        syncButton.setBounds    (scaledRect (ox, oy, s, 444.0f, 54.0f, 72.0f, 24.0f));

        const float knobD = 42.0f;
        const float cy = 154.0f;
        const float xs[6] = { 58.0f, 142.0f, 226.0f, 310.0f, 394.0f, 478.0f };

        rateKnob.setBounds     (scaledRect (ox, oy, s, xs[0] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        syncRateKnob.setBounds (scaledRect (ox, oy, s, xs[0] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        depthKnob.setBounds    (scaledRect (ox, oy, s, xs[1] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        delayKnob.setBounds    (scaledRect (ox, oy, s, xs[2] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        feedbackKnob.setBounds (scaledRect (ox, oy, s, xs[3] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        phaseKnob.setBounds    (scaledRect (ox, oy, s, xs[4] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        mixKnob.setBounds      (scaledRect (ox, oy, s, xs[5] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));

        if (resizeHandle != nullptr)
        {
            const int grip = std::max (14, juce::roundToInt (18.0f * s));
            resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
        }
    }

    void MrFlangerView::paint (juce::Graphics& g)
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
        g.drawText ("Mr Flanger", scaledRect (ox, oy, s, 14.0f, 4.0f, 92.0f, 24.0f), juce::Justification::centredLeft, false);

        g.setColour (colour::textFaint);
        g.setFont (font (10.5f * s, Weight::regular));
        g.drawText ("Modulated Comb Flanger" + middot() + "Bipolar Feedback",
                    scaledRect (ox, oy, s, 102.0f, 4.0f, 272.0f, 24.0f), juce::Justification::centredLeft, true);

        const float bodyAlpha = bypassed ? 0.45f : 1.0f;

        // Top L/R LFO Sweep Visualizer card
        const auto vizCard = scaledRectF (ox, oy, s, 14.0f, 42.0f, 512.0f, 50.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (vizCard, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (vizCard, 6.0f * s, 1.0f);

        const auto plot = scaledRectF (ox, oy, s, 26.0f, 48.0f, 404.0f, 38.0f);
        const float midY = plot.getCentreY();
        const float ampY = (plot.getHeight() * 0.40f) * std::clamp (static_cast<float> (depthKnob.getValue()), 0.08f, 1.0f);
        const float phaseOffRad = static_cast<float> (phaseKnob.getValue()) * (juce::MathConstants<float>::pi / 180.0f);
        const float liveShift = tel.phaseL * juce::MathConstants<float>::twoPi;

        // Center hairline
        g.setColour (colour::hairline.withAlpha (0.8f * bodyAlpha));
        g.drawHorizontalLine (juce::roundToInt (midY), plot.getX(), plot.getRight());

        // Draw L (solid accent) and R (dashed success) LFO sweep trajectories
        juce::Path pathL, pathR;
        constexpr int steps = 72;
        for (int i = 0; i <= steps; ++i)
        {
            const float u = static_cast<float> (i) / static_cast<float> (steps);
            const float x = plot.getX() + u * plot.getWidth();
            const float ang = u * 2.0f * juce::MathConstants<float>::twoPi + liveShift;
            const float yL = midY - std::sin (ang) * ampY;
            const float yR = midY - std::sin (ang + phaseOffRad) * ampY;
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

        g.setColour (colour::accent.withAlpha (0.95f * bodyAlpha));
        g.strokePath (pathL, juce::PathStrokeType (1.9f * s, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        juce::Path dashedR;
        const float dashLens[2] = { 4.5f * s, 3.0f * s };
        juce::PathStrokeType (1.5f * s).createDashedStroke (dashedR, pathR, dashLens, 2);
        g.setColour (colour::success.withAlpha (0.90f * bodyAlpha));
        g.fillPath (dashedR);

        // Live phase marker dots at left origin of the sweep
        const float dotR = 3.2f * s;
        const float dotYL = midY - std::sin (liveShift) * ampY;
        const float dotYR = midY - std::sin (liveShift + phaseOffRad) * ampY;
        g.setColour (colour::accent.withAlpha (bodyAlpha));
        g.fillEllipse (plot.getX() - dotR, dotYL - dotR, dotR * 2.0f, dotR * 2.0f);
        g.setColour (colour::success.withAlpha (bodyAlpha));
        g.fillEllipse (plot.getX() - dotR, dotYR - dotR, dotR * 2.0f, dotR * 2.0f);

        // Bottom control deck
        const auto deck = scaledRectF (ox, oy, s, 14.0f, 102.0f, 512.0f, 102.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (deck, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (deck, 6.0f * s, 1.0f);

        const auto rateText = syncOn
            ? juce::String (dsp::choiceName (dsp::mrFlanger::specs()[dsp::mrFlanger::syncRateIndex],
                                             static_cast<float> (syncRateKnob.getValue())))
            : (juce::String (rateKnob.getValue(), 2) + " Hz");

        const float xs[6] = { 58.0f, 142.0f, 226.0f, 310.0f, 394.0f, 478.0f };
        const char* labels[6] = { "RATE", "DEPTH", "DELAY", "FEEDBACK", "PHASE", "MIX" };
        const juce::String values[6] = {
            rateText,
            juce::String (juce::roundToInt (depthKnob.getValue() * 100.0)) + "%",
            juce::String (delayKnob.getValue(), 1) + " ms",
            formatFeedback (feedbackKnob.getValue()),
            juce::String (juce::roundToInt (phaseKnob.getValue())) + degreeSymbol(),
            juce::String (juce::roundToInt (mixKnob.getValue() * 100.0)) + "%"
        };

        for (int i = 0; i < 6; ++i)
        {
            g.setColour (colour::textDim.withAlpha (bodyAlpha));
            g.setFont (font (9.5f * s, Weight::semibold));
            g.drawText (labels[i], scaledRect (ox, oy, s, xs[i] - 38.0f, 114.0f, 76.0f, 15.0f), juce::Justification::centred, false);

            g.setColour (colour::text.withAlpha (bodyAlpha));
            g.setFont (monoFont (10.0f * s));
            g.drawText (values[i], scaledRect (ox, oy, s, xs[i] - 38.0f, 179.0f, 76.0f, 16.0f), juce::Justification::centred, false);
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
