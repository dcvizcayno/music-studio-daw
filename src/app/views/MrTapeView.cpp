#include "MrTapeView.h"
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

        juce::String formatDb (double v)
        {
            return (v > 0.05 ? "+" : "") + juce::String (v, 1) + " dB";
        }
    }

    // -----------------------------------------------------------------------------------------
    struct MrTapeView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrTapeView& o) : owner (o)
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrTapeView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrTapeView::baseHeight);
            const float next = MrTapeView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrTapeView::defaultScale);
        }

        MrTapeView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    float MrTapeView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrTapeDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrTapeView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrTapeDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrTapeView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrTapeDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrTapeView::MrTapeView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        powerButton.setClickingTogglesState (false);
        powerButton.setTooltip ("Toggle Mr Tape active or bypassed");
        powerButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (powerButton);

        presetsButton.setTooltip ("Browse Mr Tape machine presets or save your own");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        speed75Button.setClickingTogglesState (false);
        speed75Button.setTooltip ("7.5 IPS: warm vintage 55 Hz head bump, thicker saturation, softer highs");
        speed75Button.onClick = [this] { edit ([] (model::Effect& e) { e.params["speed"] = 0.0f; }, true); };
        addAndMakeVisible (speed75Button);

        speed15Button.setClickingTogglesState (false);
        speed15Button.setTooltip ("15 IPS: classic studio 85 Hz head bump and balanced musical saturation");
        speed15Button.onClick = [this] { edit ([] (model::Effect& e) { e.params["speed"] = 1.0f; }, true); };
        addAndMakeVisible (speed15Button);

        speed30Button.setClickingTogglesState (false);
        speed30Button.setTooltip ("30 IPS: mastering-grade 120 Hz head bump, highest headroom, open top end");
        speed30Button.onClick = [this] { edit ([] (model::Effect& e) { e.params["speed"] = 2.0f; }, true); };
        addAndMakeVisible (speed30Button);

        noiseButton.setClickingTogglesState (false);
        noiseButton.setTooltip ("Toggle optional analog tape hiss (OFF by default so silent stems stay -inf dBFS)");
        noiseButton.onClick = [this]
        {
            const float next = noiseOn ? 0.0f : 1.0f;
            edit ([next] (model::Effect& e) { e.params["noiseOn"] = next; }, true);
        };
        addAndMakeVisible (noiseButton);

        hfRollKnob.setSkewFactorFromMidPoint (std::sqrt (6000.0 * 20000.0));

        driveKnob.setTooltip ("4x oversampled tape flux saturation drive (0 to +24 dB)");
        bumpKnob.setTooltip ("Magnetic head low-end resonance boost (0 to +6 dB)");
        hfRollKnob.setTooltip ("Smooth tape high-frequency roll-off (6 to 20 kHz)");
        wowKnob.setTooltip ("Deterministic tape Wow & Flutter pitch drift (0% = off)");
        mixKnob.setTooltip ("16-sample latency-aligned Dry/Wet mix (0% exact dry to 100% wet)");
        outputKnob.setTooltip ("Clean post-tape output trim (-18 to +12 dB)");

        wireKnob (driveKnob,  "driveDb");
        wireKnob (bumpKnob,   "bumpDb");
        wireKnob (hfRollKnob, "hfRollHz");
        wireKnob (wowKnob,    "wowFlutter");
        wireKnob (mixKnob,    "mix");
        wireKnob (outputKnob, "outputDb");

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrTapeView::~MrTapeView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrTapeView::effect() { return studio.project().findEffect (effectId); }

    int MrTapeView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrTapeView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrTapeView::wireKnob (ui::Knob& knob, const char* paramId)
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

    void MrTapeView::projectChanged()
    {
        refresh();
    }

    void MrTapeView::refresh()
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

        speed = std::clamp (juce::roundToInt (readParam ("speed", 1.0f)), 0, 2);
        speed75Button.setToggleState (speed == 0, juce::dontSendNotification);
        speed15Button.setToggleState (speed == 1, juce::dontSendNotification);
        speed30Button.setToggleState (speed == 2, juce::dontSendNotification);

        noiseOn = readParam ("noiseOn", 0.0f) >= 0.5f;
        noiseButton.setToggleState (noiseOn, juce::dontSendNotification);
        noiseButton.setButtonText (noiseOn ? "NOISE: ON (-68 dB)" : "NOISE: OFF (SILENT)");

        auto setIdle = [&] (ui::Knob& k, const char* id, float def)
        {
            if (! k.isMouseButtonDown())
                k.setValue (readParam (id, def), juce::dontSendNotification);
        };
        setIdle (driveKnob,  "driveDb",    4.0f);
        setIdle (bumpKnob,   "bumpDb",     1.5f);
        setIdle (hfRollKnob, "hfRollHz",   15000.0f);
        setIdle (wowKnob,    "wowFlutter", 0.0f);
        setIdle (mixKnob,    "mix",        1.0f);
        setIdle (outputKnob, "outputDb",   0.0f);

        const float alpha = bypassed ? 0.45f : 1.0f;
        for (auto* k : { &driveKnob, &bumpKnob, &hfRollKnob, &wowKnob, &mixKnob, &outputKnob })
            k->setAlpha (alpha);
        for (auto* b : { &speed75Button, &speed15Button, &speed30Button, &noiseButton })
            b->setAlpha (alpha);
        repaint();
    }

    void MrTapeView::timerCallback()
    {
        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            auto next = dsp::mrTape::readTelemetry (*fx);
            if (setup::reducedMotionEnabled())
                next.reelAngle = tel.reelAngle;
            if (std::fabs (next.reelAngle - tel.reelAngle) > 0.01f || std::fabs (next.saturation - tel.saturation) > 0.01f)
            {
                tel = next;
                repaint();
            }
        }
    }

    void MrTapeView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set current size as default for Mr Tape");
        menu.addItem (1002, "Reset Mr Tape default size (100%)");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrTapeView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrTapeView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrTapeView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrTapeView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrTapeView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    void MrTapeView::resized()
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        presetsButton.setBounds (scaledRect (ox, oy, s, 424.0f, 6.0f, 62.0f, 20.0f));
        powerButton.setBounds   (scaledRect (ox, oy, s, 494.0f, 6.0f, 74.0f, 20.0f));

        speed75Button.setBounds (scaledRect (ox, oy, s, 154.0f, 67.0f, 68.0f, 24.0f));
        speed15Button.setBounds (scaledRect (ox, oy, s, 228.0f, 67.0f, 68.0f, 24.0f));
        speed30Button.setBounds (scaledRect (ox, oy, s, 302.0f, 67.0f, 68.0f, 24.0f));
        noiseButton.setBounds   (scaledRect (ox, oy, s, 402.0f, 67.0f, 148.0f, 24.0f));

        const float knobD = 44.0f;
        const float cy = 176.0f;
        const float xs[6] = { 62.0f, 152.0f, 242.0f, 332.0f, 422.0f, 512.0f };

        driveKnob.setBounds  (scaledRect (ox, oy, s, xs[0] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        bumpKnob.setBounds   (scaledRect (ox, oy, s, xs[1] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        hfRollKnob.setBounds (scaledRect (ox, oy, s, xs[2] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        wowKnob.setBounds    (scaledRect (ox, oy, s, xs[3] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        mixKnob.setBounds    (scaledRect (ox, oy, s, xs[4] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        outputKnob.setBounds (scaledRect (ox, oy, s, xs[5] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));

        if (resizeHandle != nullptr)
        {
            const int grip = std::max (14, juce::roundToInt (18.0f * s));
            resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
        }
    }

    void MrTapeView::paint (juce::Graphics& g)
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
        g.drawText ("Mr Tape", scaledRect (ox, oy, s, 14.0f, 4.0f, 68.0f, 24.0f), juce::Justification::centredLeft, false);

        g.setColour (colour::textFaint);
        g.setFont (font (10.5f * s, Weight::regular));
        g.drawText ("Magnetic Tape Machine" + middot() + "4x OS" + middot() + "16 smp APDC",
                    scaledRect (ox, oy, s, 82.0f, 4.0f, 332.0f, 24.0f), juce::Justification::centredLeft, true);

        const float bodyAlpha = bypassed ? 0.45f : 1.0f;

        // Top Reel / Speed / Hiss strip
        const auto strip = scaledRectF (ox, oy, s, 14.0f, 42.0f, 552.0f, 70.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (strip, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (strip, 6.0f * s, 1.0f);

        // Stylized animated twin magnetic reels
        const float rOuter = 22.0f * s;
        const float rHub   = 7.0f * s;
        const float ry     = oy + 77.0f * s;
        const float rxL    = ox + 52.0f * s;
        const float rxR    = ox + 114.0f * s;

        g.setColour (colour::warning.withAlpha (0.85f * bodyAlpha));
        g.drawLine (rxL, ry - rOuter, rxR, ry - rOuter, 1.6f * s);

        for (const float rx : { rxL, rxR })
        {
            g.setColour (colour::raised.withAlpha (bodyAlpha));
            g.fillEllipse (rx - rOuter, ry - rOuter, rOuter * 2.0f, rOuter * 2.0f);
            g.setColour (colour::lineStrong.withAlpha (bodyAlpha));
            g.drawEllipse (rx - rOuter, ry - rOuter, rOuter * 2.0f, rOuter * 2.0f, 1.4f * s);

            // 3 rotating reel spokes
            g.setColour (colour::textFaint.withAlpha (0.55f * bodyAlpha));
            for (int sp = 0; sp < 3; ++sp)
            {
                const float ang = tel.reelAngle + static_cast<float> (sp) * (juce::MathConstants<float>::twoPi / 3.0f);
                g.drawLine (rx + std::cos (ang) * rHub, ry + std::sin (ang) * rHub,
                            rx + std::cos (ang) * (rOuter - 3.0f * s), ry + std::sin (ang) * (rOuter - 3.0f * s),
                            1.4f * s);
            }

            g.setColour (colour::panel.withAlpha (bodyAlpha));
            g.fillEllipse (rx - rHub, ry - rHub, rHub * 2.0f, rHub * 2.0f);
            g.setColour (colour::accent.withAlpha (bodyAlpha));
            g.drawEllipse (rx - rHub, ry - rHub, rHub * 2.0f, rHub * 2.0f, 1.4f * s);
        }

        g.setColour (colour::textFaint.withAlpha (bodyAlpha));
        g.setFont (font (9.0f * s, Weight::semibold));
        g.drawText ("TAPE SPEED (HEAD BUMP & HF ROLL-OFF)", scaledRect (ox, oy, s, 154.0f, 48.0f, 224.0f, 14.0f), juce::Justification::centredLeft, false);
        g.drawText ("TAPE HISS (DEFAULT OFF)", scaledRect (ox, oy, s, 402.0f, 48.0f, 150.0f, 14.0f), juce::Justification::centredLeft, false);

        g.setColour (colour::hairline);
        g.drawVerticalLine (juce::roundToInt (ox + 386.0f * s), oy + 48.0f * s, oy + 104.0f * s);

        // Bottom 6 Tape Knobs deck
        const auto deck = scaledRectF (ox, oy, s, 14.0f, 122.0f, 552.0f, 108.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (deck, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (deck, 6.0f * s, 1.0f);

        const double hfHz = hfRollKnob.getValue();
        const auto hfTxt = hfHz >= 19900.0 ? juce::String ("Open") : (juce::String (hfHz / 1000.0, 1) + " kHz");

        const float xs[6] = { 62.0f, 152.0f, 242.0f, 332.0f, 422.0f, 512.0f };
        const char* labels[6] = { "DRIVE", "HEAD BUMP", "HF ROLL", "WOW/FLUT", "MIX", "OUTPUT" };
        const juce::String values[6] = {
            formatDb (driveKnob.getValue()),
            formatDb (bumpKnob.getValue()),
            hfTxt,
            juce::String (juce::roundToInt (wowKnob.getValue() * 100.0)) + "%",
            juce::String (juce::roundToInt (mixKnob.getValue() * 100.0)) + "%",
            formatDb (outputKnob.getValue())
        };

        for (int i = 0; i < 6; ++i)
        {
            g.setColour (colour::textDim.withAlpha (bodyAlpha));
            g.setFont (font (9.2f * s, Weight::semibold));
            g.drawText (labels[i], scaledRect (ox, oy, s, xs[i] - 42.0f, 134.0f, 84.0f, 15.0f), juce::Justification::centred, false);

            g.setColour (colour::text.withAlpha (bodyAlpha));
            g.setFont (monoFont (9.8f * s));
            g.drawText (values[i], scaledRect (ox, oy, s, xs[i] - 42.0f, 203.0f, 84.0f, 16.0f), juce::Justification::centred, false);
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
