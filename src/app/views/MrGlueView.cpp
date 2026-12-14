#include "MrGlueView.h"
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

        juce::String formatChoice (int paramIdx, double v)
        {
            const auto& specs = dsp::mrGlue::specs();
            if (paramIdx < 0 || paramIdx >= static_cast<int> (specs.size()))
                return {};
            return juce::String::fromUTF8 (dsp::choiceName (specs[static_cast<size_t> (paramIdx)], static_cast<float> (v)).c_str());
        }
    }

    // -----------------------------------------------------------------------------------------
    struct MrGlueView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrGlueView& o) : owner (o)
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrGlueView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrGlueView::baseHeight);
            const float next = MrGlueView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrGlueView::defaultScale);
        }

        MrGlueView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    float MrGlueView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrGlueDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrGlueView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrGlueDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrGlueView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrGlueDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrGlueView::MrGlueView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        powerButton.setClickingTogglesState (false);
        powerButton.setTooltip ("Toggle Mr Glue active or bypassed");
        powerButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (powerButton);

        presetsButton.setTooltip ("Browse Mr Glue presets or save your own");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        keyBox.setTooltip ("Sidechain key: the mixer channel whose level drives compression");
        keyBox.onChange = [this]
        {
            const int key = keyBox.getSelectedId() - 1;
            edit ([key] (model::Effect& e) { e.sidechain = key > 0 ? key : -1; }, true);
        };
        addAndMakeVisible (keyBox);

        ratioKnob.setRange (0.0, 2.0, 1.0);
        attackKnob.setRange (0.0, 5.0, 1.0);
        releaseKnob.setRange (0.0, 4.0, 1.0);
        scHpfKnob.setSkewFactorFromMidPoint (std::sqrt (20.0 * 250.0));

        threshKnob.setTooltip ("Compression threshold (-40 to 0 dB; double-click resets)");
        ratioKnob.setTooltip ("Stepped bus ratio: 2:1, 4:1, or 10:1");
        attackKnob.setTooltip ("Stepped attack time: 0.1, 0.3, 1, 3, 10, or 30 ms");
        releaseKnob.setTooltip ("Stepped release time: 0.1, 0.3, 0.6, 1.2 s, or dual-stage Auto");
        scHpfKnob.setTooltip ("Detector-only Sidechain HPF (20 Hz = Off, up to 250 Hz)");
        makeupKnob.setTooltip ("Makeup gain (0 to +20 dB; double-click resets)");
        mixKnob.setTooltip ("Parallel wet/dry blend (0% to 100%, 0-sample aligned)");

        wireKnob (threshKnob,  "threshold");
        wireKnob (ratioKnob,   "ratio");
        wireKnob (attackKnob,  "attack");
        wireKnob (releaseKnob, "release");
        wireKnob (scHpfKnob,   "scHpf");
        wireKnob (makeupKnob,  "makeup");
        wireKnob (mixKnob,     "mix");

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrGlueView::~MrGlueView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrGlueView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    int MrGlueView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrGlueView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    void MrGlueView::wireKnob (ui::Knob& knob, const char* paramId)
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

    void MrGlueView::projectChanged()
    {
        refresh();
    }

    void MrGlueView::refresh()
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

        auto setIfIdle = [&] (ui::Knob& k, const char* id, float def)
        {
            if (! k.isMouseButtonDown())
                k.setValue (readParam (id, def), juce::dontSendNotification);
        };
        setIfIdle (threshKnob,  "threshold", -12.0f);
        setIfIdle (ratioKnob,   "ratio",     1.0f);
        setIfIdle (attackKnob,  "attack",    4.0f);
        setIfIdle (releaseKnob, "release",   4.0f);
        setIfIdle (scHpfKnob,   "scHpf",     60.0f);
        setIfIdle (makeupKnob,  "makeup",    0.0f);
        setIfIdle (mixKnob,     "mix",       1.0f);

        // Populate sidechain key dropdown
        const int selfCh = channel();
        keyBox.clear (juce::dontSendNotification);
        keyBox.addItem ("Key: Int", 1);
        const auto& mixer = studio.project().mixer;
        for (size_t i = 1; i < mixer.size(); ++i)
        {
            if (static_cast<int> (i) == selfCh)
                continue;
            const auto name = juce::String::fromUTF8 (mixer[i].name.c_str());
            keyBox.addItem ("Ch " + juce::String (static_cast<int> (i)) + (name.isNotEmpty() ? (" " + name) : juce::String()),
                            static_cast<int> (i) + 1);
        }
        keyBox.setSelectedId (e->sidechain > 0 ? (e->sidechain + 1) : 1, juce::dontSendNotification);

        const float alpha = bypassed ? 0.45f : 1.0f;
        for (auto* k : { &threshKnob, &ratioKnob, &attackKnob, &releaseKnob, &scHpfKnob, &makeupKnob, &mixKnob })
            k->setAlpha (alpha);
        keyBox.setAlpha (alpha);
        repaint();
    }

    void MrGlueView::timerCallback()
    {
        if (const int ch = channel(); ch >= 0)
        {
            auto follow = [this, ch] (ui::Knob& k, const char* id)
            {
                if (! k.isMouseButtonDown())
                    if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, id))
                        k.setValue (*v, juce::dontSendNotification);
            };
            follow (threshKnob, "threshold");
            follow (ratioKnob, "ratio");
            follow (attackKnob, "attack");
            follow (releaseKnob, "release");
            follow (scHpfKnob, "scHpf");
            follow (makeupKnob, "makeup");
            follow (mixKnob, "mix");
        }

        float nextGr = 0.0f;
        if (! bypassed)
        {
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                const float now = fx->gainReductionDb();
                nextGr = now < reductionDb ? now : reductionDb + (now - reductionDb) * 0.22f;
                if (std::fabs (nextGr) < 0.02f)
                    nextGr = 0.0f;
            }
        }
        if (std::fabs (nextGr - reductionDb) > 0.01f)
        {
            reductionDb = nextGr;
            repaint();
        }
    }

    void MrGlueView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set current size as default for Mr Glue");
        menu.addItem (1002, "Reset Mr Glue default size (100%)");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrGlueView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrGlueView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrGlueView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrGlueView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrGlueView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    void MrGlueView::paint (juce::Graphics& g)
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
        g.drawFittedText ("Mr Glue", scaledRect (ox, oy, s, 14.0f, 6.0f, 74.0f, 20.0f), juce::Justification::centredLeft, 1, 0.75f);

        g.setColour (colour::textFaint);
        g.setFont (font (std::max (7.0f, 10.0f * s)));
        g.drawFittedText ("Stereo Bus Compressor" + middot() + "Sidechain",
                          scaledRect (ox, oy, s, 86.0f, 7.0f, 224.0f, 18.0f), juce::Justification::centredLeft, 1, 0.7f);

        // Top VU Gain Reduction Meter Card
        auto meterCard = scaledRectF (ox, oy, s, 14.0f, 42.0f, 552.0f, 72.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (meterCard, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (meterCard, size::radius * s, 1.0f);

        g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::max (7.0f, 10.0f * s), Weight::semibold));
        g.drawFittedText ("GAIN REDUCTION", scaledRect (ox, oy, s, 28.0f, 48.0f, 160.0f, 16.0f), juce::Justification::centredLeft, 1, 0.75f);

        const juce::String grTxt = bypassed ? "0.0 dB (BYP)" : (juce::String (reductionDb, 1) + " dB");
        g.setColour ((bypassed ? colour::textFaint : colour::warning).withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (8.0f, 12.5f * s)));
        g.drawFittedText (grTxt, scaledRect (ox, oy, s, 410.0f, 46.0f, 142.0f, 18.0f), juce::Justification::centredRight, 1, 0.75f);

        auto grTrack = scaledRectF (ox, oy, s, 28.0f, 70.0f, 524.0f, 16.0f);
        g.setColour (colour::meterTrack);
        g.fillRoundedRectangle (grTrack, 4.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (grTrack, 4.0f * s, 1.0f);

        if (! bypassed && reductionDb < -0.02f)
        {
            const float norm = juce::jlimit (0.0f, 1.0f, -reductionDb / 20.0f);
            const float fillW = grTrack.getWidth() * norm;
            g.setColour (colour::warning.withAlpha (0.88f));
            g.fillRoundedRectangle (grTrack.withLeft (grTrack.getRight() - fillW), 3.0f * s);
        }

        // Scale ticks: -20, -16, -12, -8, -4, -2, 0 dB
        g.setFont (monoFont (std::max (6.5f, 9.5f * s)));
        for (const int db : { 20, 16, 12, 8, 4, 2, 0 })
        {
            const float tx = grTrack.getX() + (1.0f - static_cast<float> (db) / 20.0f) * grTrack.getWidth();
            g.setColour (colour::lineStrong.withMultipliedAlpha (dimAlpha));
            g.drawVerticalLine (juce::roundToInt (tx), grTrack.getBottom(), grTrack.getBottom() + 5.0f * s);
            if (s >= 0.65f)
            {
                const juce::String lbl = db == 0 ? "0" : ("-" + juce::String (db));
                g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
                g.drawFittedText (lbl, juce::Rectangle<int> (juce::roundToInt (tx - 16.0f * s), juce::roundToInt (oy + 94.0f * s),
                                                             juce::roundToInt (32.0f * s), juce::roundToInt (14.0f * s)),
                                  juce::Justification::centred, 1);
            }
        }

        // Bottom 7-knob control card
        auto ctrlCard = scaledRectF (ox, oy, s, 14.0f, 124.0f, 552.0f, 106.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (ctrlCard, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (ctrlCard, size::radius * s, 1.0f);

        auto drawKnobCell = [&] (float cx, const juce::String& label, const juce::String& value)
        {
            g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::max (6.5f, 9.5f * s), Weight::semibold));
            g.drawFittedText (label, scaledRect (ox, oy, s, cx - 36.0f, 132.0f, 72.0f, 14.0f), juce::Justification::centred, 1, 0.7f);

            g.setColour (colour::text.withMultipliedAlpha (dimAlpha));
            g.setFont (monoFont (std::max (7.0f, 10.0f * s)));
            g.drawFittedText (value, scaledRect (ox, oy, s, cx - 36.0f, 206.0f, 72.0f, 16.0f), juce::Justification::centred, 1, 0.7f);
        };

        const double hpf = scHpfKnob.getValue();
        drawKnobCell (60.0f,  "THRESHOLD", juce::String (threshKnob.getValue(), 1) + " dB");
        drawKnobCell (140.0f, "RATIO",     formatChoice (dsp::mrGlue::ratioIndex, ratioKnob.getValue()));
        drawKnobCell (220.0f, "ATTACK",    formatChoice (dsp::mrGlue::attackIndex, attackKnob.getValue()));
        drawKnobCell (300.0f, "RELEASE",   formatChoice (dsp::mrGlue::releaseIndex, releaseKnob.getValue()));
        drawKnobCell (380.0f, "SC HPF",    hpf <= 20.5 ? "Off" : (juce::String (juce::roundToInt (hpf)) + " Hz"));
        drawKnobCell (460.0f, "MAKEUP",    (makeupKnob.getValue() > 0.05 ? "+" : "") + juce::String (makeupKnob.getValue(), 1) + " dB");
        drawKnobCell (530.0f, "MIX",       juce::String (juce::roundToInt (mixKnob.getValue() * 100.0)) + "%");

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

    void MrGlueView::resized()
    {
        const float s = currentScale();
        const float drawW = static_cast<float> (baseWidth) * s;
        const float drawH = static_cast<float> (baseHeight) * s;
        const float ox = (static_cast<float> (getWidth()) - drawW) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - drawH) * 0.5f;

        keyBox.setBounds (scaledRect (ox, oy, s, 326.0f, 6.0f, 92.0f, 20.0f));
        presetsButton.setBounds (scaledRect (ox, oy, s, 424.0f, 6.0f, 62.0f, 20.0f));
        powerButton.setBounds (scaledRect (ox, oy, s, 494.0f, 6.0f, 74.0f, 20.0f));

        auto placeKnob = [&] (ui::Knob& k, float cx, float sz)
        {
            k.setBounds (scaledRect (ox, oy, s, cx - sz * 0.5f, 176.0f - sz * 0.5f, sz, sz));
        };
        placeKnob (threshKnob,  60.0f,  48.0f);
        placeKnob (ratioKnob,   140.0f, 48.0f);
        placeKnob (attackKnob,  220.0f, 48.0f);
        placeKnob (releaseKnob, 300.0f, 48.0f);
        placeKnob (scHpfKnob,   380.0f, 48.0f);
        placeKnob (makeupKnob,  460.0f, 44.0f);
        placeKnob (mixKnob,     530.0f, 44.0f);

        const int grip = std::max (14, juce::roundToInt (18.0f * s));
        resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
    }
}
