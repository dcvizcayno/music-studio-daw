#include "MrGlueView.h"

#include "../SetupSettings.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int legacyBodyW = 580;
        constexpr int legacyTotalH = 244;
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

        juce::String formatChoice (int paramIdx, double v)
        {
            const auto& specs = dsp::mrGlue::specs();
            if (paramIdx < 0 || paramIdx >= static_cast<int> (specs.size()))
                return {};
            return juce::String::fromUTF8 (dsp::choiceName (specs[static_cast<size_t> (paramIdx)], static_cast<float> (v)).c_str());
        }
    }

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

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrGlue, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float next) { MrGlueView::saveDefaultScale (next); };
        chrome->onResetDefaultScale = [] { MrGlueView::resetDefaultScale(); };
        chrome->attachToHost();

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
        if (chrome != nullptr)
            chrome->refreshFromModel();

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

        const float alpha = bypassed ? 0.45f : 1.0f;
        for (auto* k : { &threshKnob, &ratioKnob, &attackKnob, &releaseKnob, &scHpfKnob, &makeupKnob, &mixKnob })
            k->setAlpha (alpha);
        repaint();
    }

    void MrGlueView::timerCallback()
    {
        if (chrome != nullptr)
            chrome->syncAutomatedValues();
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

    void MrGlueView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    void MrGlueView::paint (juce::Graphics& g)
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

        // Top VU Gain Reduction Meter Card
        auto meterCard = scaledRectF (ox, oy, s, 14.0f, 42.0f, 552.0f, 72.0f);
        PluginChrome::paintDeckCard (g, meterCard, cs);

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
        PluginChrome::paintDeckCard (g, ctrlCard, cs);

        auto drawKnobCell = [&] (float cx, const juce::String& label, const juce::String& value)
        {
            g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::max (6.5f, 9.5f * s), Weight::semibold));
            g.drawFittedText (label, scaledRect (ox, oy, s, cx - 36.0f, 132.0f, 72.0f, 14.0f), juce::Justification::centred, 1, 0.7f);

            PluginChrome::paintKnobReadout (g, scaledRect (ox, oy, s, cx - 35.0f, 204.0f, 70.0f, 19.0f), value, cs);
        };

        const double hpf = scHpfKnob.getValue();
        drawKnobCell (60.0f,  "THRESHOLD", juce::String (threshKnob.getValue(), 1) + " dB");
        drawKnobCell (140.0f, "RATIO",     formatChoice (dsp::mrGlue::ratioIndex, ratioKnob.getValue()));
        drawKnobCell (220.0f, "ATTACK",    formatChoice (dsp::mrGlue::attackIndex, attackKnob.getValue()));
        drawKnobCell (300.0f, "RELEASE",   formatChoice (dsp::mrGlue::releaseIndex, releaseKnob.getValue()));
        drawKnobCell (380.0f, "SC HPF",    hpf <= 20.5 ? "Off" : (juce::String (juce::roundToInt (hpf)) + " Hz"));
        drawKnobCell (460.0f, "MAKEUP",    (makeupKnob.getValue() > 0.05 ? "+" : "") + juce::String (makeupKnob.getValue(), 1) + " dB");
        drawKnobCell (530.0f, "MIX",       juce::String (juce::roundToInt (mixKnob.getValue() * 100.0)) + "%");
    }

    void MrGlueView::resized()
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

        auto placeKnob = [&] (ui::Knob& k, float cx, float sz)
        {
            k.setBounds (scaledRect (ox, oy, s, cx - sz * 0.5f, 175.0f - sz * 0.5f, sz, sz));
        };
        placeKnob (threshKnob,  60.0f,  48.0f);
        placeKnob (ratioKnob,   140.0f, 48.0f);
        placeKnob (attackKnob,  220.0f, 48.0f);
        placeKnob (releaseKnob, 300.0f, 48.0f);
        placeKnob (scHpfKnob,   380.0f, 48.0f);
        placeKnob (makeupKnob,  460.0f, 44.0f);
        placeKnob (mixKnob,     530.0f, 44.0f);
    }
}
