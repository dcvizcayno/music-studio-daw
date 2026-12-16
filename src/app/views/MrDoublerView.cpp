#include "MrDoublerView.h"

#include "../SetupSettings.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int legacyBodyW = 560;
        constexpr int legacyTotalH = 240;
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

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrDoubler, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float next) { MrDoublerView::saveDefaultScale (next); };
        chrome->onResetDefaultScale = [] { MrDoublerView::resetDefaultScale(); };
        chrome->attachToHost();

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
        if (chrome != nullptr)
            chrome->refreshFromModel();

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
        if (chrome != nullptr)
            chrome->syncAutomatedValues();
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

    void MrDoublerView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    void MrDoublerView::paint (juce::Graphics& g)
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

        // Stereo Field Visualizer Card
        auto stageCard = scaledRectF (ox, oy, s, 14.0f, 42.0f, 532.0f, 62.0f);
        PluginChrome::paintDeckCard (g, stageCard, cs);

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
        PluginChrome::paintDeckCard (g, ctrlCard, cs);

        auto drawK = [&] (float cx, const juce::String& lbl, const juce::String& val)
        {
            g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::max (6.0f, 9.0f * s), Weight::semibold));
            g.drawFittedText (lbl, scaledRect (ox, oy, s, cx - 32.0f, 123.0f, 64.0f, 14.0f), juce::Justification::centred, 1, 0.7f);

            PluginChrome::paintKnobReadout (g, scaledRect (ox, oy, s, cx - 31.0f, 197.0f, 62.0f, 19.0f), val, cs * 0.92f);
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
    }

    void MrDoublerView::resized()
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
    }
}
