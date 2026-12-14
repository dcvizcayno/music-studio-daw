#include "MrAmpView.h"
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
    struct MrAmpView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrAmpView& o) : owner (o)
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrAmpView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrAmpView::baseHeight);
            const float next = MrAmpView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrAmpView::defaultScale);
        }

        MrAmpView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    float MrAmpView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrAmpDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrAmpView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrAmpDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrAmpView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrAmpDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrAmpView::MrAmpView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        powerButton.setClickingTogglesState (false);
        powerButton.setTooltip ("Toggle Mr Amp active or bypassed");
        powerButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (powerButton);

        presetsButton.setTooltip ("Browse Mr Amp guitar & cab presets or save your own");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        cleanButton.setClickingTogglesState (false);
        cleanButton.setTooltip ("Clean voicing: high-headroom warm tube clean");
        cleanButton.onClick = [this] { edit ([] (model::Effect& e) { e.params["mode"] = 0.0f; }, true); };
        addAndMakeVisible (cleanButton);

        edgeButton.setClickingTogglesState (false);
        edgeButton.setTooltip ("Edge voicing: touch-sensitive breakup and british crunch");
        edgeButton.onClick = [this] { edit ([] (model::Effect& e) { e.params["mode"] = 1.0f; }, true); };
        addAndMakeVisible (edgeButton);

        drivenButton.setClickingTogglesState (false);
        drivenButton.setTooltip ("Driven voicing: tight multi-stage high-gain lead & rhythm");
        drivenButton.onClick = [this] { edit ([] (model::Effect& e) { e.params["mode"] = 2.0f; }, true); };
        addAndMakeVisible (drivenButton);

        cabSelectButton.setClickingTogglesState (false);
        cabSelectButton.setTooltip ("Choose one of 4 original built-in speaker cabinet models");
        cabSelectButton.onClick = [this] { showCabMenu(); };
        addAndMakeVisible (cabSelectButton);

        cabOnButton.setClickingTogglesState (false);
        cabOnButton.setTooltip ("Toggle built-in speaker cabinet (bypass cab to use external IR loaders)");
        cabOnButton.onClick = [this]
        {
            const float nextBypass = cabOn ? 1.0f : 0.0f;
            edit ([nextBypass] (model::Effect& e) { e.params["cabBypass"] = nextBypass; }, true);
        };
        addAndMakeVisible (cabOnButton);

        osButton.setClickingTogglesState (false);
        osButton.setTooltip ("Toggle 4x linear-phase oversampling (16 samples APDC) for alias-free high gain");
        osButton.onClick = [this]
        {
            const float nextOs = oversampleOn ? 0.0f : 1.0f;
            edit ([nextOs] (model::Effect& e) { e.params["oversample"] = nextOs; }, true);
        };
        addAndMakeVisible (osButton);

        inputKnob.setTooltip ("Input DI trim (-18 to +18 dB)");
        driveKnob.setTooltip ("Preamp gain / saturation (0% to 100%)");
        bassKnob.setTooltip ("Passive-style Bass tone control (0.0 to 10.0, 5.0 neutral)");
        midKnob.setTooltip ("Passive-style Mid tone control (0.0 to 10.0, 5.0 neutral)");
        trebleKnob.setTooltip ("Passive-style Treble tone control (0.0 to 10.0, 5.0 neutral)");
        presenceKnob.setTooltip ("Power-amp Presence control (0.0 to 10.0, 5.0 neutral)");
        outputKnob.setTooltip ("Post-cabinet calibrated output trim (-24 to +12 dB)");

        wireKnob (inputKnob,    "inputDb");
        wireKnob (driveKnob,    "drive");
        wireKnob (bassKnob,     "bass");
        wireKnob (midKnob,      "mid");
        wireKnob (trebleKnob,   "treble");
        wireKnob (presenceKnob, "presence");
        wireKnob (outputKnob,   "outputDb");

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
    }

    MrAmpView::~MrAmpView()
    {
        studio.removeListener (this);
    }

    model::Effect* MrAmpView::effect() { return studio.project().findEffect (effectId); }

    int MrAmpView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrAmpView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrAmpView::wireKnob (ui::Knob& knob, const char* paramId)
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

    void MrAmpView::showCabMenu()
    {
        juce::PopupMenu menu;
        const auto& spec = dsp::mrAmp::specs()[dsp::mrAmp::cabModelIndex];
        const int count = dsp::choiceCount (spec);
        for (int i = 0; i < count; ++i)
            menu.addItem (i + 1, juce::String (dsp::choiceName (spec, static_cast<float> (i))), true, cabModel == i);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&cabSelectButton),
                            [safe = juce::Component::SafePointer<MrAmpView> (this)] (int result)
                            {
                                if (safe == nullptr || result <= 0)
                                    return;
                                const float nextCab = static_cast<float> (result - 1);
                                safe->edit ([nextCab] (model::Effect& e) { e.params["cabModel"] = nextCab; }, true);
                            });
    }

    void MrAmpView::projectChanged()
    {
        refresh();
    }

    void MrAmpView::refresh()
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

        mode = std::clamp (juce::roundToInt (readParam ("mode", 1.0f)), 0, 2);
        cleanButton.setToggleState  (mode == 0, juce::dontSendNotification);
        edgeButton.setToggleState   (mode == 1, juce::dontSendNotification);
        drivenButton.setToggleState (mode == 2, juce::dontSendNotification);

        cabModel = std::clamp (juce::roundToInt (readParam ("cabModel", 0.0f)), 0, 3);
        const auto cabName = juce::String (dsp::choiceName (dsp::mrAmp::specs()[dsp::mrAmp::cabModelIndex],
                                                            static_cast<float> (cabModel))).toUpperCase();
        cabSelectButton.setButtonText (cabName);
        cabOn = readParam ("cabBypass", 0.0f) < 0.5f;
        cabSelectButton.setToggleState (cabOn, juce::dontSendNotification);
        cabOnButton.setToggleState (cabOn, juce::dontSendNotification);
        cabOnButton.setButtonText (cabOn ? "CAB: ON" : "CAB: OFF");

        oversampleOn = readParam ("oversample", 1.0f) >= 0.5f;
        osButton.setToggleState (oversampleOn, juce::dontSendNotification);
        osButton.setButtonText (oversampleOn ? "4x OS: ON" : "4x OS: 1x");

        auto setIdle = [&] (ui::Knob& k, const char* id, float def)
        {
            if (! k.isMouseButtonDown())
                k.setValue (readParam (id, def), juce::dontSendNotification);
        };
        setIdle (inputKnob,    "inputDb",  0.0f);
        setIdle (driveKnob,    "drive",    0.45f);
        setIdle (bassKnob,     "bass",     5.0f);
        setIdle (midKnob,      "mid",      5.0f);
        setIdle (trebleKnob,   "treble",   5.0f);
        setIdle (presenceKnob, "presence", 5.0f);
        setIdle (outputKnob,   "outputDb", 0.0f);

        const float alpha = bypassed ? 0.45f : 1.0f;
        for (auto* k : { &inputKnob, &driveKnob, &bassKnob, &midKnob, &trebleKnob, &presenceKnob, &outputKnob })
            k->setAlpha (alpha);
        for (auto* b : { &cleanButton, &edgeButton, &drivenButton, &cabSelectButton, &cabOnButton, &osButton })
            b->setAlpha (alpha);
        repaint();
    }

    void MrAmpView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set current size as default for Mr Amp");
        menu.addItem (1002, "Reset Mr Amp default size (100%)");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrAmpView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrAmpView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrAmpView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrAmpView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrAmpView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    void MrAmpView::resized()
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        presetsButton.setBounds (scaledRect (ox, oy, s, 464.0f, 6.0f, 62.0f, 20.0f));
        powerButton.setBounds   (scaledRect (ox, oy, s, 534.0f, 6.0f, 74.0f, 20.0f));

        cleanButton.setBounds     (scaledRect (ox, oy, s, 26.0f,  62.0f, 66.0f, 22.0f));
        edgeButton.setBounds      (scaledRect (ox, oy, s, 98.0f,  62.0f, 66.0f, 22.0f));
        drivenButton.setBounds    (scaledRect (ox, oy, s, 170.0f, 62.0f, 70.0f, 22.0f));
        cabSelectButton.setBounds (scaledRect (ox, oy, s, 268.0f, 62.0f, 134.0f, 22.0f));
        cabOnButton.setBounds     (scaledRect (ox, oy, s, 410.0f, 62.0f, 92.0f, 22.0f));
        osButton.setBounds        (scaledRect (ox, oy, s, 510.0f, 62.0f, 86.0f, 22.0f));

        const float knobD = 44.0f;
        const float cy = 174.0f;
        const float xs[7] = { 58.0f, 142.0f, 226.0f, 310.0f, 394.0f, 478.0f, 562.0f };

        inputKnob.setBounds    (scaledRect (ox, oy, s, xs[0] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        driveKnob.setBounds    (scaledRect (ox, oy, s, xs[1] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        bassKnob.setBounds     (scaledRect (ox, oy, s, xs[2] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        midKnob.setBounds      (scaledRect (ox, oy, s, xs[3] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        trebleKnob.setBounds   (scaledRect (ox, oy, s, xs[4] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        presenceKnob.setBounds (scaledRect (ox, oy, s, xs[5] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        outputKnob.setBounds   (scaledRect (ox, oy, s, xs[6] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));

        if (resizeHandle != nullptr)
        {
            const int grip = std::max (14, juce::roundToInt (18.0f * s));
            resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
        }
    }

    void MrAmpView::paint (juce::Graphics& g)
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
        g.drawText ("Mr Amp", scaledRect (ox, oy, s, 14.0f, 4.0f, 68.0f, 24.0f), juce::Justification::centredLeft, false);

        g.setColour (colour::textFaint);
        g.setFont (font (10.5f * s, Weight::regular));
        const juce::String latText = oversampleOn ? "4x OS" + middot() + "16 smp APDC" : "1x OS" + middot() + "0 smp";
        g.drawText ("Guitar Amp & Cabinet" + middot() + latText,
                    scaledRect (ox, oy, s, 82.0f, 4.0f, 368.0f, 24.0f), juce::Justification::centredLeft, true);

        const float bodyAlpha = bypassed ? 0.45f : 1.0f;

        // Top Mode + Cab Selector Strip
        const auto strip = scaledRectF (ox, oy, s, 14.0f, 42.0f, 592.0f, 52.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (strip, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (strip, 6.0f * s, 1.0f);

        g.setColour (colour::textFaint.withAlpha (bodyAlpha));
        g.setFont (font (9.0f * s, Weight::semibold));
        g.drawText ("VOICING", scaledRect (ox, oy, s, 26.0f, 46.0f, 120.0f, 13.0f), juce::Justification::centredLeft, false);
        g.drawText ("CABINET (ORIGINAL BUILT-IN)", scaledRect (ox, oy, s, 268.0f, 46.0f, 240.0f, 13.0f), juce::Justification::centredLeft, false);

        g.setColour (colour::hairline);
        g.drawVerticalLine (juce::roundToInt (ox + 254.0f * s), oy + 48.0f * s, oy + 88.0f * s);

        // Bottom 7 Amp Knobs Deck
        const auto deck = scaledRectF (ox, oy, s, 14.0f, 104.0f, 592.0f, 136.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (deck, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (deck, 6.0f * s, 1.0f);

        const float xs[7] = { 58.0f, 142.0f, 226.0f, 310.0f, 394.0f, 478.0f, 562.0f };
        const char* labels[7] = { "INPUT", "DRIVE", "BASS", "MID", "TREBLE", "PRESENCE", "OUTPUT" };
        const juce::String values[7] = {
            formatDb (inputKnob.getValue()),
            juce::String (juce::roundToInt (driveKnob.getValue() * 100.0)) + "%",
            juce::String (bassKnob.getValue(), 1),
            juce::String (midKnob.getValue(), 1),
            juce::String (trebleKnob.getValue(), 1),
            juce::String (presenceKnob.getValue(), 1),
            formatDb (outputKnob.getValue())
        };

        for (int i = 0; i < 7; ++i)
        {
            g.setColour (colour::textDim.withAlpha (bodyAlpha));
            g.setFont (font (9.5f * s, Weight::semibold));
            g.drawText (labels[i], scaledRect (ox, oy, s, xs[i] - 38.0f, 132.0f, 76.0f, 15.0f), juce::Justification::centred, false);

            g.setColour (colour::text.withAlpha (bodyAlpha));
            g.setFont (monoFont (10.0f * s));
            g.drawText (values[i], scaledRect (ox, oy, s, xs[i] - 40.0f, 202.0f, 80.0f, 16.0f), juce::Justification::centred, false);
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
