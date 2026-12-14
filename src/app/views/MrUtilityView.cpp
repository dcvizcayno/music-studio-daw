#include "MrUtilityView.h"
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

        juce::String formatTrim (double db)
        {
            return (db > 0.05 ? "+" : "") + juce::String (db, 1) + " dB";
        }

        juce::String formatWidth (double w)
        {
            return juce::String (juce::roundToInt (w * 100.0)) + "%";
        }

        juce::String formatBalance (double b)
        {
            const int pct = juce::roundToInt (b * 100.0);
            if (pct == 0)
                return "C";
            return pct < 0 ? ("L" + juce::String (-pct)) : ("R" + juce::String (pct));
        }
    }

    // -----------------------------------------------------------------------------------------
    struct MrUtilityView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrUtilityView& o) : owner (o)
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrUtilityView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrUtilityView::baseHeight);
            const float next = MrUtilityView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrUtilityView::defaultScale);
        }

        MrUtilityView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    float MrUtilityView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrUtilityDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrUtilityView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrUtilityDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrUtilityView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrUtilityDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrUtilityView::MrUtilityView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        powerButton.setClickingTogglesState (false);
        powerButton.setTooltip ("Toggle Mr Utility active or bypassed");
        powerButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (powerButton);

        presetsButton.setTooltip ("Browse Mr Utility presets or save your own");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        trimKnob.setTooltip ("Calibrated output trim (-36.0 to +36.0 dB; double-click resets to 0.0 dB)");
        widthKnob.setTooltip ("Mid/Side stereo width (0% mono, 100% unity, 200% wide; double-click resets to 100%)");
        balanceKnob.setTooltip ("Stereo balance (L100 to R100; double-click resets to Center)");
        wireKnob (trimKnob, "gainDb");
        wireKnob (widthKnob, "width");
        wireKnob (balanceKnob, "balance");

        invLButton.setTooltip ("Invert left channel polarity (click-free 5 ms ramp)");
        invRButton.setTooltip ("Invert right channel polarity (click-free 5 ms ramp)");
        monoButton.setTooltip ("Collapse stereo signal to mono (Mid only)");
        swapButton.setTooltip ("Swap left and right channels (click-free 5 ms ramp)");
        wireToggle (invLButton, "invertL");
        wireToggle (invRButton, "invertR");
        wireToggle (monoButton, "mono");
        wireToggle (swapButton, "swapLR");

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrUtilityView::~MrUtilityView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrUtilityView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    int MrUtilityView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrUtilityView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    void MrUtilityView::wireKnob (ui::Knob& knob, const char* paramId)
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

    void MrUtilityView::wireToggle (ui::PillToggle& btn, const char* paramId)
    {
        btn.setClickingTogglesState (false);
        btn.onClick = [this, &btn, paramId]
        {
            const float next = btn.getToggleState() ? 0.0f : 1.0f;
            edit ([paramId, next] (model::Effect& e) { e.params[paramId] = next; }, true);
        };
        addAndMakeVisible (btn);
    }

    void MrUtilityView::projectChanged()
    {
        refresh();
    }

    void MrUtilityView::refresh()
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

        if (! trimKnob.isMouseButtonDown())
            trimKnob.setValue (readParam ("gainDb", 0.0f), juce::dontSendNotification);
        if (! widthKnob.isMouseButtonDown())
            widthKnob.setValue (readParam ("width", 1.0f), juce::dontSendNotification);
        if (! balanceKnob.isMouseButtonDown())
            balanceKnob.setValue (readParam ("balance", 0.0f), juce::dontSendNotification);

        invLButton.setToggleState (readParam ("invertL", 0.0f) >= 0.5f, juce::dontSendNotification);
        invRButton.setToggleState (readParam ("invertR", 0.0f) >= 0.5f, juce::dontSendNotification);
        monoButton.setToggleState (readParam ("mono", 0.0f) >= 0.5f, juce::dontSendNotification);
        swapButton.setToggleState (readParam ("swapLR", 0.0f) >= 0.5f, juce::dontSendNotification);

        const float alpha = bypassed ? 0.45f : 1.0f;
        trimKnob.setAlpha (alpha);
        widthKnob.setAlpha (monoButton.getToggleState() ? 0.4f : alpha);
        balanceKnob.setAlpha (alpha);
        invLButton.setAlpha (alpha);
        invRButton.setAlpha (alpha);
        monoButton.setAlpha (alpha);
        swapButton.setAlpha (alpha);
        repaint();
    }

    void MrUtilityView::timerCallback()
    {
        if (const int ch = channel(); ch >= 0)
        {
            auto follow = [this, ch] (ui::Knob& k, const char* id)
            {
                if (! k.isMouseButtonDown())
                    if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, id))
                        k.setValue (*v, juce::dontSendNotification);
            };
            follow (trimKnob, "gainDb");
            follow (widthKnob, "width");
            follow (balanceKnob, "balance");
        }

        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            const bool active = (! bypassed) && dsp::mrUtility::hasSignal (*fx);
            const float nextCorr = active ? dsp::mrUtility::correlation (*fx) : 0.0f;
            if (active != hasSignal || std::fabs (nextCorr - correlation) > 0.005f)
            {
                hasSignal = active;
                correlation = nextCorr;
                repaint();
            }
        }
        else if (hasSignal)
        {
            hasSignal = false;
            correlation = 0.0f;
            repaint();
        }
    }

    void MrUtilityView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set current size as default for Mr Utility");
        menu.addItem (1002, "Reset Mr Utility default size (100%)");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrUtilityView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrUtilityView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrUtilityView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrUtilityView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrUtilityView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    void MrUtilityView::paint (juce::Graphics& g)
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
        g.drawFittedText ("Mr Utility", scaledRect (ox, oy, s, 14.0f, 6.0f, 92.0f, 20.0f), juce::Justification::centredLeft, 1, 0.75f);

        g.setColour (colour::textFaint);
        g.setFont (font (std::max (7.0f, 10.5f * s)));
        g.drawFittedText ("Gain" + middot() + "Stereo Width" + middot() + "Phase",
                          scaledRect (ox, oy, s, 104.0f, 7.0f, 210.0f, 18.0f), juce::Justification::centredLeft, 1, 0.7f);

        // Left knob section card
        auto leftCard = scaledRectF (ox, oy, s, 14.0f, 44.0f, 286.0f, 144.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (leftCard, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (leftCard, size::radius * s, 1.0f);

        auto drawKnobLabels = [&] (float cx, const juce::String& label, const juce::String& value, float alpha)
        {
            g.setColour (colour::textDim.withMultipliedAlpha (alpha));
            g.setFont (font (std::max (7.0f, 10.0f * s), Weight::semibold));
            g.drawFittedText (label, scaledRect (ox, oy, s, cx - 42.0f, 62.0f, 84.0f, 16.0f), juce::Justification::centred, 1, 0.75f);

            g.setColour (colour::text.withMultipliedAlpha (alpha));
            g.setFont (monoFont (std::max (7.5f, 10.5f * s)));
            g.drawFittedText (value, scaledRect (ox, oy, s, cx - 42.0f, 148.0f, 84.0f, 18.0f), juce::Justification::centred, 1, 0.75f);
        };

        drawKnobLabels (66.0f, "TRIM", formatTrim (trimKnob.getValue()), dimAlpha);
        drawKnobLabels (156.0f, "WIDTH", monoButton.getToggleState() ? "MONO" : formatWidth (widthKnob.getValue()),
                        monoButton.getToggleState() ? 0.45f : dimAlpha);
        drawKnobLabels (246.0f, "BALANCE", formatBalance (balanceKnob.getValue()), dimAlpha);

        // Right Phase & Channel + Correlation card
        auto rightCard = scaledRectF (ox, oy, s, 310.0f, 44.0f, 176.0f, 144.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (rightCard, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (rightCard, size::radius * s, 1.0f);

        g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::max (6.5f, 9.5f * s), Weight::semibold));
        g.drawFittedText ("PHASE & CHANNEL", scaledRect (ox, oy, s, 322.0f, 50.0f, 152.0f, 14.0f), juce::Justification::centredLeft, 1, 0.75f);

        // Live Correlation Meter
        g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::max (6.5f, 9.5f * s), Weight::semibold));
        g.drawFittedText ("CORRELATION", scaledRect (ox, oy, s, 322.0f, 132.0f, 92.0f, 14.0f), juce::Justification::centredLeft, 1, 0.75f);

        const auto corrCol = ! hasSignal ? colour::textFaint
                           : correlation >= 0.2f ? colour::success
                           : correlation >= -0.2f ? colour::warning
                           : colour::danger;

        const juce::String corrText = hasSignal
            ? ((correlation > 0.005f ? "+" : "") + juce::String (correlation, 2))
            : "--";
        g.setColour (corrCol.withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (7.0f, 10.0f * s)));
        g.drawFittedText (corrText, scaledRect (ox, oy, s, 414.0f, 132.0f, 60.0f, 14.0f), juce::Justification::centredRight, 1, 0.75f);

        auto track = scaledRectF (ox, oy, s, 322.0f, 150.0f, 152.0f, 8.0f);
        g.setColour (colour::meterTrack);
        g.fillRoundedRectangle (track, 4.0f * s);
        const float midX = track.getCentreX();
        g.setColour (colour::lineStrong);
        g.drawVerticalLine (juce::roundToInt (midX), track.getY() - 2.0f * s, track.getBottom() + 2.0f * s);

        if (hasSignal)
        {
            const float halfW = track.getWidth() * 0.5f;
            const float barW = std::abs (correlation) * halfW;
            const float bx = correlation >= 0.0f ? midX : (midX - barW);
            g.setColour (corrCol.withMultipliedAlpha (dimAlpha));
            g.fillRoundedRectangle ({ bx, track.getY(), std::max (2.0f, barW), track.getHeight() }, 3.0f * s);
        }

        if (s >= 0.65f)
        {
            g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
            g.setFont (monoFont (std::max (6.5f, 9.0f * s)));
            g.drawFittedText ("-1", scaledRect (ox, oy, s, 320.0f, 162.0f, 24.0f, 13.0f), juce::Justification::centredLeft, 1);
            g.drawFittedText ("0",  scaledRect (ox, oy, s, 386.0f, 162.0f, 24.0f, 13.0f), juce::Justification::centred, 1);
            g.drawFittedText ("+1", scaledRect (ox, oy, s, 452.0f, 162.0f, 24.0f, 13.0f), juce::Justification::centredRight, 1);
        }

        if (draggingScale)
        {
            auto badge = scaledRectF (ox, oy, s, 218.0f, 7.0f, 64.0f, 18.0f);
            g.setColour (colour::accent);
            g.fillRoundedRectangle (badge, size::radiusSmall * s);
            g.setColour (colour::onAccent);
            g.setFont (monoFont (std::max (7.5f, 10.5f * s)));
            g.drawFittedText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                              badge.toNearestInt(), juce::Justification::centred, 1);
        }
    }

    void MrUtilityView::resized()
    {
        const float s = currentScale();
        const float drawW = static_cast<float> (baseWidth) * s;
        const float drawH = static_cast<float> (baseHeight) * s;
        const float ox = (static_cast<float> (getWidth()) - drawW) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - drawH) * 0.5f;

        presetsButton.setBounds (scaledRect (ox, oy, s, 344.0f, 6.0f, 62.0f, 20.0f));
        powerButton.setBounds (scaledRect (ox, oy, s, 414.0f, 6.0f, 74.0f, 20.0f));

        trimKnob.setBounds (scaledRect (ox, oy, s, 38.0f, 84.0f, 56.0f, 56.0f));
        widthKnob.setBounds (scaledRect (ox, oy, s, 128.0f, 84.0f, 56.0f, 56.0f));
        balanceKnob.setBounds (scaledRect (ox, oy, s, 218.0f, 84.0f, 56.0f, 56.0f));

        invLButton.setBounds (scaledRect (ox, oy, s, 322.0f, 69.0f, 72.0f, 24.0f));
        invRButton.setBounds (scaledRect (ox, oy, s, 402.0f, 69.0f, 72.0f, 24.0f));
        monoButton.setBounds (scaledRect (ox, oy, s, 322.0f, 100.0f, 72.0f, 24.0f));
        swapButton.setBounds (scaledRect (ox, oy, s, 402.0f, 100.0f, 72.0f, 24.0f));

        const int grip = std::max (14, juce::roundToInt (18.0f * s));
        resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
    }
}
