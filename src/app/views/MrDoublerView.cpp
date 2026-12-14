#include "MrDoublerView.h"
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

        juce::String formatCents (double ct)
        {
            const int v = juce::roundToInt (ct);
            return (v > 0 ? "+" : "") + juce::String (v) + " ct";
        }
    }

    // -----------------------------------------------------------------------------------------
    struct MrDoublerView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrDoublerView& o) : owner (o)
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrDoublerView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrDoublerView::baseHeight);
            const float next = MrDoublerView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrDoublerView::defaultScale);
        }

        MrDoublerView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    float MrDoublerView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrDoublerDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrDoublerView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrDoublerDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrDoublerView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrDoublerDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrDoublerView::MrDoublerView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        powerButton.setClickingTogglesState (false);
        powerButton.setTooltip ("Toggle Mr Doubler active or bypassed");
        powerButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (powerButton);

        presetsButton.setTooltip ("Browse Mr Doubler presets or save your own");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        monoCheckButton.setClickingTogglesState (false);
        monoCheckButton.setTooltip ("Fold output to mono to audition phase compatibility");
        monoCheckButton.onClick = [this]
        {
            const float next = monoCheckButton.getToggleState() ? 0.0f : 1.0f;
            edit ([next] (model::Effect& e) { e.params["monoCheck"] = next; }, true);
        };
        addAndMakeVisible (monoCheckButton);

        wetHpfKnob.setSkewFactorFromMidPoint (std::sqrt (20.0 * 600.0));

        timeLKnob.setTooltip ("Voice L micro-delay (5 to 40 ms)");
        detLKnob.setTooltip ("Voice L pitch detune (-35 to +35 cents)");
        timeRKnob.setTooltip ("Voice R micro-delay (5 to 40 ms)");
        detRKnob.setTooltip ("Voice R pitch detune (-35 to +35 cents)");
        driftKnob.setTooltip ("Slow deterministic organic time & pitch drift (0% to 100%)");
        wetHpfKnob.setTooltip ("Wet-only high-pass filter (20 Hz = Off, up to 600 Hz)");
        widthKnob.setTooltip ("Wet-only stereo spread (0% mono to 200% wide)");
        blendKnob.setTooltip ("Dry/Wet blend (0% exact dry to 100% wet return)");

        wireKnob (timeLKnob,  "timeL");
        wireKnob (detLKnob,   "detuneL");
        wireKnob (timeRKnob,  "timeR");
        wireKnob (detRKnob,   "detuneR");
        wireKnob (driftKnob,  "drift");
        wireKnob (wetHpfKnob, "wetHpf");
        wireKnob (widthKnob,  "width");
        wireKnob (blendKnob,  "blend");

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrDoublerView::~MrDoublerView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrDoublerView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    int MrDoublerView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrDoublerView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    void MrDoublerView::wireKnob (ui::Knob& knob, const char* paramId)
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

    void MrDoublerView::projectChanged()
    {
        refresh();
    }

    void MrDoublerView::refresh()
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

        auto setIdle = [&] (ui::Knob& k, const char* id, float def)
        {
            if (! k.isMouseButtonDown())
                k.setValue (readParam (id, def), juce::dontSendNotification);
        };
        setIdle (timeLKnob,  "timeL",   14.0f);
        setIdle (detLKnob,   "detuneL", -9.0f);
        setIdle (timeRKnob,  "timeR",   22.0f);
        setIdle (detRKnob,   "detuneR", 11.0f);
        setIdle (driftKnob,  "drift",   0.35f);
        setIdle (wetHpfKnob, "wetHpf",  180.0f);
        setIdle (widthKnob,  "width",   1.50f);
        setIdle (blendKnob,  "blend",   0.35f);
        monoCheckButton.setToggleState (readParam ("monoCheck", 0.0f) >= 0.5f, juce::dontSendNotification);

        const float alpha = bypassed ? 0.45f : 1.0f;
        for (auto* k : { &timeLKnob, &detLKnob, &timeRKnob, &detRKnob, &driftKnob, &wetHpfKnob, &widthKnob, &blendKnob })
            k->setAlpha (alpha);
        monoCheckButton.setAlpha (alpha);
        repaint();
    }

    void MrDoublerView::timerCallback()
    {
        if (const int ch = channel(); ch >= 0)
        {
            bool changed = false;
            auto follow = [this, ch, &changed] (ui::Knob& k, const char* id)
            {
                if (! k.isMouseButtonDown())
                    if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, id))
                        if (std::fabs (k.getValue() - *v) > 1.0e-4)
                        {
                            k.setValue (*v, juce::dontSendNotification);
                            changed = true;
                        }
            };
            follow (timeLKnob,  "timeL");
            follow (detLKnob,   "detuneL");
            follow (timeRKnob,  "timeR");
            follow (detRKnob,   "detuneR");
            follow (driftKnob,  "drift");
            follow (wetHpfKnob, "wetHpf");
            follow (widthKnob,  "width");
            follow (blendKnob,  "blend");
            if (changed)
                repaint();
        }
    }

    void MrDoublerView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set current size as default for Mr Doubler");
        menu.addItem (1002, "Reset Mr Doubler default size (100%)");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrDoublerView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrDoublerView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrDoublerView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrDoublerView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrDoublerView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    void MrDoublerView::paint (juce::Graphics& g)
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
        g.drawFittedText ("Mr Doubler", scaledRect (ox, oy, s, 14.0f, 6.0f, 92.0f, 20.0f), juce::Justification::centredLeft, 1, 0.75f);

        g.setColour (colour::textFaint);
        g.setFont (font (std::max (7.0f, 10.0f * s)));
        g.drawFittedText ("Dual-Voice Vocal Doubler" + middot() + "Stable Center",
                          scaledRect (ox, oy, s, 106.0f, 7.0f, 278.0f, 18.0f), juce::Justification::centredLeft, 1, 0.7f);

        // Stereo Field Visualizer Card
        auto stageCard = scaledRectF (ox, oy, s, 14.0f, 42.0f, 532.0f, 62.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (stageCard, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (stageCard, size::radius * s, 1.0f);

        const float centerX = ox + 280.0f * s;
        const float centerY = oy + 73.0f * s;
        g.setColour (colour::line.withMultipliedAlpha (dimAlpha));
        const float dashes[] { 3.0f * s, 3.0f * s };
        g.drawDashedLine ({ centerX, oy + 47.0f * s, centerX, oy + 99.0f * s }, dashes, 2, 1.0f);

        const bool monoOn = monoCheckButton.getToggleState();
        const float widthNorm = monoOn ? 0.0f : static_cast<float> (widthKnob.getValue()) * 0.5f;   // 0..1
        const float blendAmt  = static_cast<float> (blendKnob.getValue());
        const float maxOffset = 166.0f * s;
        const float voiceLx   = centerX - maxOffset * std::clamp (widthNorm, 0.0f, 1.0f);
        const float voiceRx   = centerX + maxOffset * std::clamp (widthNorm, 0.0f, 1.0f);
        const float voiceR    = (11.0f + 5.0f * blendAmt) * s;

        auto drawVoice = [&] (float vx, const juce::Colour& col, const juce::String& label, float offsetY)
        {
            g.setColour (col.withAlpha ((0.18f + 0.28f * blendAmt) * dimAlpha));
            g.fillEllipse (vx - voiceR, centerY - voiceR, voiceR * 2.0f, voiceR * 2.0f);
            g.setColour (col.withMultipliedAlpha (dimAlpha));
            g.drawEllipse (vx - voiceR, centerY - voiceR, voiceR * 2.0f, voiceR * 2.0f, 1.4f);

            g.setColour (colour::text.withMultipliedAlpha (dimAlpha));
            g.setFont (monoFont (std::max (6.5f, 9.5f * s)));
            g.drawFittedText (label, juce::Rectangle<int> (juce::roundToInt (vx - 66.0f * s), juce::roundToInt (centerY + offsetY - 9.0f * s),
                                                           juce::roundToInt (132.0f * s), juce::roundToInt (18.0f * s)),
                              juce::Justification::centred, 1, 0.7f);
        };

        const juce::String lblL = "L" + middot() + juce::String (juce::roundToInt (timeLKnob.getValue())) + "ms" + middot() + formatCents (detLKnob.getValue());
        const juce::String lblR = "R" + middot() + juce::String (juce::roundToInt (timeRKnob.getValue())) + "ms" + middot() + formatCents (detRKnob.getValue());
        drawVoice (voiceLx, colour::accent,  lblL, monoOn ? -16.0f * s : 0.0f);
        drawVoice (voiceRx, colour::success, lblR, monoOn ?  16.0f * s : 0.0f);

        // Center DRY badge
        const float dryR = 11.0f * s;
        g.setColour (colour::text.withAlpha (0.88f * dimAlpha));
        g.fillEllipse (centerX - dryR, centerY - dryR, dryR * 2.0f, dryR * 2.0f);
        g.setColour (colour::canvas);
        g.setFont (font (std::max (6.5f, 8.5f * s), Weight::semibold));
        g.drawFittedText ("DRY", juce::Rectangle<int> (juce::roundToInt (centerX - dryR), juce::roundToInt (centerY - dryR),
                                                       juce::roundToInt (dryR * 2.0f), juce::roundToInt (dryR * 2.0f)),
                          juce::Justification::centred, 1);

        // Bottom 8-Knob Card
        auto ctrlCard = scaledRectF (ox, oy, s, 14.0f, 114.0f, 532.0f, 112.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (ctrlCard, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (ctrlCard, size::radius * s, 1.0f);

        auto drawK = [&] (float cx, const juce::String& lbl, const juce::String& val)
        {
            g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::max (6.0f, 9.0f * s), Weight::semibold));
            g.drawFittedText (lbl, scaledRect (ox, oy, s, cx - 32.0f, 123.0f, 64.0f, 14.0f), juce::Justification::centred, 1, 0.7f);

            g.setColour (colour::text.withMultipliedAlpha (dimAlpha));
            g.setFont (monoFont (std::max (6.5f, 9.5f * s)));
            g.drawFittedText (val, scaledRect (ox, oy, s, cx - 32.0f, 198.0f, 64.0f, 16.0f), juce::Justification::centred, 1, 0.7f);
        };

        const double hpf = wetHpfKnob.getValue();
        drawK (54.0f,  "TIME L",  juce::String (timeLKnob.getValue(), 1) + " ms");
        drawK (120.0f, "DET L",   formatCents (detLKnob.getValue()));
        drawK (186.0f, "TIME R",  juce::String (timeRKnob.getValue(), 1) + " ms");
        drawK (252.0f, "DET R",   formatCents (detRKnob.getValue()));
        drawK (318.0f, "DRIFT",   juce::String (juce::roundToInt (driftKnob.getValue() * 100.0)) + "%");
        drawK (382.0f, "WET HPF", hpf <= 20.5 ? "Off" : (juce::String (juce::roundToInt (hpf)) + " Hz"));
        drawK (444.0f, "WIDTH",   juce::String (juce::roundToInt (widthKnob.getValue() * 100.0)) + "%");
        drawK (506.0f, "BLEND",   juce::String (juce::roundToInt (blendKnob.getValue() * 100.0)) + "%");

        if (draggingScale)
        {
            auto badge = scaledRectF (ox, oy, s, 248.0f, 7.0f, 64.0f, 18.0f);
            g.setColour (colour::accent);
            g.fillRoundedRectangle (badge, size::radiusSmall * s);
            g.setColour (colour::onAccent);
            g.setFont (monoFont (std::max (7.5f, 10.5f * s)));
            g.drawFittedText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                              badge.toNearestInt(), juce::Justification::centred, 1);
        }
    }

    void MrDoublerView::resized()
    {
        const float s = currentScale();
        const float drawW = static_cast<float> (baseWidth) * s;
        const float drawH = static_cast<float> (baseHeight) * s;
        const float ox = (static_cast<float> (getWidth()) - drawW) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - drawH) * 0.5f;

        presetsButton.setBounds (scaledRect (ox, oy, s, 404.0f, 6.0f, 62.0f, 20.0f));
        powerButton.setBounds (scaledRect (ox, oy, s, 474.0f, 6.0f, 74.0f, 20.0f));
        monoCheckButton.setBounds (scaledRect (ox, oy, s, 454.0f, 47.0f, 84.0f, 20.0f));

        auto place = [&] (ui::Knob& k, float cx, float sz)
        {
            k.setBounds (scaledRect (ox, oy, s, cx - sz * 0.5f, 168.0f - sz * 0.5f, sz, sz));
        };
        place (timeLKnob,  54.0f,  44.0f);
        place (detLKnob,   120.0f, 44.0f);
        place (timeRKnob,  186.0f, 44.0f);
        place (detRKnob,   252.0f, 44.0f);
        place (driftKnob,  318.0f, 42.0f);
        place (wetHpfKnob, 382.0f, 42.0f);
        place (widthKnob,  444.0f, 42.0f);
        place (blendKnob,  506.0f, 44.0f);

        const int grip = std::max (14, juce::roundToInt (18.0f * s));
        resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
    }
}
