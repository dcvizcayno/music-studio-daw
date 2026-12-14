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
    struct MrToneShaperView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrToneShaperView& o) : owner (o)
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrToneShaperView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrToneShaperView::baseHeight);
            const float next = MrToneShaperView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrToneShaperView::defaultScale);
        }

        MrToneShaperView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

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

        auto toggleBypass = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };

        powerButton.setClickingTogglesState (false);
        powerButton.setTooltip ("Toggle Mr Tone Shaper active or bypassed");
        powerButton.onClick = toggleBypass;
        addAndMakeVisible (powerButton);

        presetsButton.setTooltip ("Browse Mr Tone Shaper presets or save your own");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        ioButton.setClickingTogglesState (false);
        ioButton.setTooltip ("I/O switch (synchronized with host bypass)");
        ioButton.onClick = toggleBypass;
        addAndMakeVisible (ioButton);

        toneKnob.setTooltip ("Broad asymmetric passive high shelf (-10.0 warm to +10.0 airy)");
        bodyKnob.setTooltip ("Passive low-mid body contour (-10.0 clean to +10.0 weighty)");
        outputKnob.setTooltip ("Clean linear output trim (-18.0 to +18.0 dB; 0.0 dB = unity at neutral)");

        wireKnob (toneKnob,   "tone");
        wireKnob (bodyKnob,   "body");
        wireKnob (outputKnob, "outputDb");

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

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
        powerButton.setToggleState (! bypassed, juce::dontSendNotification);
        powerButton.setButtonText (bypassed ? "BYPASSED" : "ACTIVE");

        ioButton.setToggleState (! bypassed, juce::dontSendNotification);
        ioButton.setButtonText (bypassed ? "OUT" : "IN");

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

    void MrToneShaperView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set current size as default for Mr Tone Shaper");
        menu.addItem (1002, "Reset Mr Tone Shaper default size (100%)");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrToneShaperView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrToneShaperView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrToneShaperView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrToneShaperView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrToneShaperView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    void MrToneShaperView::resized()
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        presetsButton.setBounds (scaledRect (ox, oy, s, 344.0f, 6.0f, 62.0f, 20.0f));
        powerButton.setBounds   (scaledRect (ox, oy, s, 414.0f, 6.0f, 74.0f, 20.0f));

        const float cy = 128.0f;
        const float dBig = 56.0f;
        const float dOut = 48.0f;
        toneKnob.setBounds   (scaledRect (ox, oy, s, 92.0f  - dBig * 0.5f, cy - dBig * 0.5f, dBig, dBig));
        bodyKnob.setBounds   (scaledRect (ox, oy, s, 212.0f - dBig * 0.5f, cy - dBig * 0.5f, dBig, dBig));
        outputKnob.setBounds (scaledRect (ox, oy, s, 332.0f - dOut * 0.5f, cy - dOut * 0.5f, dOut, dOut));
        ioButton.setBounds   (scaledRect (ox, oy, s, 404.0f, 122.0f, 56.0f, 26.0f));

        if (resizeHandle != nullptr)
        {
            const int grip = std::max (14, juce::roundToInt (18.0f * s));
            resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
        }
    }

    void MrToneShaperView::paint (juce::Graphics& g)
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
        g.drawText ("Mr Tone Shaper", scaledRect (ox, oy, s, 14.0f, 4.0f, 118.0f, 24.0f), juce::Justification::centredLeft, false);

        g.setColour (colour::textFaint);
        g.setFont (font (10.5f * s, Weight::regular));
        g.drawText ("Linear Passive Tone Shaper" + middot() + "0 smp",
                    scaledRect (ox, oy, s, 130.0f, 4.0f, 206.0f, 24.0f), juce::Justification::centredLeft, true);

        const float bodyAlpha = bypassed ? 0.45f : 1.0f;

        // Main passive faceplate
        const auto plate = scaledRectF (ox, oy, s, 14.0f, 44.0f, 472.0f, 154.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plate, 8.0f * s);
        g.setColour (colour::line);
        g.drawRoundedRectangle (plate, 8.0f * s, 1.0f);

        g.setColour (colour::textFaint.withAlpha (bodyAlpha));
        g.setFont (font (9.2f * s, Weight::semibold));
        g.drawText ("PASSIVE LINEAR NETWORK" + middot() + "NOMINAL 20 dB RECOVERY",
                    scaledRect (ox, oy, s, 24.0f, 52.0f, 452.0f, 16.0f), juce::Justification::centred, false);

        // Dedicated I/O bay
        const auto ioBay = scaledRectF (ox, oy, s, 394.0f, 96.0f, 76.0f, 64.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (ioBay, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (ioBay, 6.0f * s, 1.0f);
        g.setColour (colour::textFaint);
        g.setFont (font (9.0f * s, Weight::semibold));
        g.drawText ("I / O", scaledRect (ox, oy, s, 394.0f, 102.0f, 76.0f, 15.0f), juce::Justification::centred, false);

        const float xs[3] = { 92.0f, 212.0f, 332.0f };
        const char* labels[3] = { "TONE", "BODY", "OUTPUT" };
        const juce::String values[3] = {
            formatSigned (toneKnob.getValue()),
            formatSigned (bodyKnob.getValue()),
            formatSigned (outputKnob.getValue(), " dB")
        };

        for (int i = 0; i < 3; ++i)
        {
            const float labelY = i < 2 ? 78.0f : 82.0f;
            const float valY   = i < 2 ? 162.0f : 158.0f;
            g.setColour (colour::textDim.withAlpha (bodyAlpha));
            g.setFont (font (9.8f * s, Weight::semibold));
            g.drawText (labels[i], scaledRect (ox, oy, s, xs[i] - 42.0f, labelY, 84.0f, 16.0f), juce::Justification::centred, false);

            g.setColour (colour::text.withAlpha (bodyAlpha));
            g.setFont (monoFont (10.2f * s));
            g.drawText (values[i], scaledRect (ox, oy, s, xs[i] - 44.0f, valY, 88.0f, 16.0f), juce::Justification::centred, false);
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
