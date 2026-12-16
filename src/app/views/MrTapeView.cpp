#include "MrTapeView.h"

#include "../SetupSettings.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        juce::String formatDb (double v)
        {
            return (v > 0.05 ? "+" : "") + juce::String (v, 1) + " dB";
        }
    }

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

    MrTapeView::MrTapeView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrTape, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float sc) { MrTapeView::saveDefaultScale (sc); };
        chrome->onResetDefaultScale = [this]
        {
            MrTapeView::resetDefaultScale();
            if (onScaleRequested)
                onScaleRequested (MrTapeView::defaultScale);
        };
        chrome->attachToHost();

        speedSelector.setAccentSelected (true);
        speedSelector.setTitle ("Tape speed (IPS)");
        speedSelector.onChange = [this] (int idx)
        {
            const float sp = static_cast<float> (juce::jlimit (0, 2, idx));
            edit ([sp] (model::Effect& e) { e.params["speed"] = sp; }, true);
        };
        addAndMakeVisible (speedSelector);

        noiseSwitch.setClickingTogglesState (false);
        noiseSwitch.setTitle ("Analog tape hiss");
        noiseSwitch.setTooltip ("Toggle optional analog tape hiss (OFF by default so silent stems stay -inf dBFS)");
        noiseSwitch.onClick = [this]
        {
            const float next = noiseOn ? 0.0f : 1.0f;
            edit ([next] (model::Effect& e) { e.params["noiseOn"] = next; }, true);
        };
        addAndMakeVisible (noiseSwitch);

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

        setSize (baseWidth, baseHeight);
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

    void MrTapeView::projectChanged() { refresh(); }

    void MrTapeView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        if (chrome != nullptr)
            chrome->refreshFromModel();

        auto readParam = [e] (const char* id, float fallback) -> float
        {
            if (const auto it = e->params.find (id); it != e->params.end())
                return it->second;
            return fallback;
        };

        bypassed = e->bypassed;
        speed = std::clamp (juce::roundToInt (readParam ("speed", 1.0f)), 0, 2);
        speedSelector.setSelected (speed, false);

        noiseOn = readParam ("noiseOn", 0.0f) >= 0.5f;
        noiseSwitch.setToggleState (noiseOn, juce::dontSendNotification);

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
        speedSelector.setAlpha (alpha);
        noiseSwitch.setAlpha (alpha);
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
                if (chrome != nullptr)
                    repaint (chrome->upperDeckArea (getLocalBounds(), currentScale()));
            }
        }
    }

    void MrTapeView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    void MrTapeView::resized()
    {
        const float s = currentScale();
        if (chrome == nullptr)
            return;
        chrome->layout (getLocalBounds(), s);

        // Upper deck: left 55% twin magnetic tape reels, right 45% speed selector + hiss toggle
        auto upper = chrome->upperDeckArea (getLocalBounds(), s).reduced (std::max (10, juce::roundToInt (18.0f * s)),
                                                                          std::max (8, juce::roundToInt (14.0f * s)));
        auto rightCol = upper.removeFromRight (std::max (200, juce::roundToInt (static_cast<float> (upper.getWidth()) * 0.44f)));
        rightCol.removeFromTop (std::max (20, juce::roundToInt (32.0f * s)));
        speedSelector.setBounds (rightCol.removeFromTop (std::max (24, juce::roundToInt (36.0f * s))));
        rightCol.removeFromTop (std::max (18, juce::roundToInt (28.0f * s)));
        noiseSwitch.setBounds (rightCol.removeFromTop (std::max (24, juce::roundToInt (30.0f * s))).withWidth (std::min (rightCol.getWidth(), juce::roundToInt (220.0f * s))));

        // Lower deck: single row of 6 v5 knobs
        auto lower = chrome->lowerDeckArea (getLocalBounds(), s).reduced (std::max (8, juce::roundToInt (14.0f * s)),
                                                                          std::max (4, juce::roundToInt (8.0f * s)));
        ui::Knob* knobs[6] = { &driveKnob, &bumpKnob, &hfRollKnob, &wowKnob, &mixKnob, &outputKnob };
        const int cellW = std::max (56, lower.getWidth() / 6);
        const int labelH = std::max (14, juce::roundToInt (20.0f * s));
        const int pillH = std::max (16, juce::roundToInt (24.0f * s));
        for (int i = 0; i < 6; ++i)
        {
            auto cell = juce::Rectangle<int> (lower.getX() + i * cellW, lower.getY(), cellW, lower.getHeight());
            cell.removeFromTop (labelH);
            cell.removeFromBottom (pillH);
            const int d = std::max (36, std::min (std::min (cell.getWidth(), cell.getHeight()) - 2, juce::roundToInt (74.0f * s)));
            knobs[i]->setBounds (cell.withSizeKeepingCentre (d, d));
        }
    }

    void MrTapeView::paint (juce::Graphics& g)
    {
        const float s = currentScale();
        if (chrome == nullptr)
            return;

        chrome->paint (g, getLocalBounds(), s, true);
        const float bodyAlpha = bypassed ? 0.45f : 1.0f;

        // Upper deck: twin animated magnetic tape reels + tape transport controls
        const auto upper = chrome->upperDeckArea (getLocalBounds(), s).toFloat();
        PluginChrome::paintDeckCard (g, upper, s);
        auto inner = upper.reduced (18.0f * s, 14.0f * s);
        const float rightW = std::max (200.0f, inner.getWidth() * 0.44f);
        auto reelsBox = inner.withTrimmedRight (rightW + 18.0f * s);

        g.setColour (colour::canvas);
        g.fillRoundedRectangle (reelsBox, 8.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (reelsBox.reduced (0.5f), 8.0f * s, 1.0f);

        // Twin magnetic reels rotating at real tel.reelAngle (1.6 / 3.2 / 6.4 rad/s)
        const float rOuter = std::min (reelsBox.getHeight() * 0.38f, reelsBox.getWidth() * 0.19f);
        const float rHub = rOuter * 0.30f;
        const float ry = reelsBox.getCentreY() + 4.0f * s;
        const float rxL = reelsBox.getX() + reelsBox.getWidth() * 0.28f;
        const float rxR = reelsBox.getX() + reelsBox.getWidth() * 0.72f;

        g.setColour (colour::textFaint.withAlpha (bodyAlpha));
        g.setFont (font (std::clamp (10.5f * s, 8.0f, 12.5f), Weight::semibold));
        const char* speedLbl = speed == 0 ? "7.5 IPS  (55 Hz BUMP)" : speed == 1 ? "15 IPS  (85 Hz BUMP)" : "30 IPS  (120 Hz BUMP)";
        g.drawText (juce::String ("MAGNETIC TAPE TRANSPORT  |  ") + speedLbl,
                    reelsBox.reduced (12.0f * s, 6.0f * s).removeFromTop (16.0f * s), juce::Justification::centredLeft);

        // Tape bridge connecting reels
        g.setColour (colour::accent.withAlpha (0.85f * bodyAlpha));
        g.drawLine (rxL, ry - rOuter, rxR, ry - rOuter, std::max (1.6f, 2.2f * s));
        g.setColour (colour::lineStrong.withAlpha (bodyAlpha));
        g.drawLine (rxL, ry + rOuter, rxR, ry + rOuter, std::max (1.2f, 1.5f * s));

        for (const float rx : { rxL, rxR })
        {
            g.setColour (colour::raised.withAlpha (bodyAlpha));
            g.fillEllipse (rx - rOuter, ry - rOuter, rOuter * 2.0f, rOuter * 2.0f);
            g.setColour (colour::lineStrong.withAlpha (bodyAlpha));
            g.drawEllipse (rx - rOuter, ry - rOuter, rOuter * 2.0f, rOuter * 2.0f, 1.8f * s);

            // 3 rotating reel spokes
            g.setColour (colour::textDim.withAlpha (0.65f * bodyAlpha));
            for (int sp = 0; sp < 3; ++sp)
            {
                const float ang = tel.reelAngle + static_cast<float> (sp) * (juce::MathConstants<float>::twoPi / 3.0f);
                g.drawLine (rx + std::cos (ang) * rHub, ry + std::sin (ang) * rHub,
                            rx + std::cos (ang) * (rOuter - 4.0f * s), ry + std::sin (ang) * (rOuter - 4.0f * s),
                            std::max (1.5f, 2.0f * s));
            }

            g.setColour (colour::panel.withAlpha (bodyAlpha));
            g.fillEllipse (rx - rHub, ry - rHub, rHub * 2.0f, rHub * 2.0f);
            g.setColour (colour::accent.withAlpha (bodyAlpha));
            g.drawEllipse (rx - rHub, ry - rHub, rHub * 2.0f, rHub * 2.0f, 1.8f * s);
        }

        // Right column labels
        const float rxText = inner.getRight() - rightW;
        g.setColour (colour::textFaint.withAlpha (bodyAlpha));
        g.setFont (font (std::clamp (10.5f * s, 8.0f, 12.5f), Weight::semibold));
        g.drawText ("TAPE SPEED (HEAD BUMP & HF ROLL-OFF)",
                    juce::Rectangle<int> (juce::roundToInt (rxText), speedSelector.getY() - std::max (16, juce::roundToInt (20.0f * s)),
                                          juce::roundToInt (rightW), 16),
                    juce::Justification::centredLeft);
        g.drawText ("ANALOG TAPE HISS (SILENT BY DEFAULT)",
                    juce::Rectangle<int> (juce::roundToInt (rxText), noiseSwitch.getY() - std::max (16, juce::roundToInt (20.0f * s)),
                                          juce::roundToInt (rightW), 16),
                    juce::Justification::centredLeft);

        // Saturation bar at bottom of right column
        auto satBar = juce::Rectangle<float> (rxText, static_cast<float> (noiseSwitch.getBottom()) + 18.0f * s, rightW, 10.0f * s);
        g.setColour (colour::textFaint.withAlpha (bodyAlpha));
        g.drawText ("FLUX SATURATION  (4x OS / 16 smp APDC)",
                    juce::Rectangle<int> (juce::roundToInt (rxText), juce::roundToInt (satBar.getY() - 16.0f * s), juce::roundToInt (rightW), 14),
                    juce::Justification::centredLeft);
        g.setColour (colour::meterTrack);
        g.fillRoundedRectangle (satBar, 4.0f * s);
        const float satAmt = std::clamp (tel.saturation, 0.0f, 1.0f);
        if (satAmt > 0.01f)
        {
            g.setColour (colour::accent);
            g.fillRoundedRectangle (satBar.withWidth (satBar.getWidth() * satAmt), 4.0f * s);
        }

        // Lower single-row 6-knob deck
        const auto lower = chrome->lowerDeckArea (getLocalBounds(), s);
        PluginChrome::paintDeckCard (g, lower.toFloat(), s);

        auto lowerInner = lower.reduced (std::max (8, juce::roundToInt (14.0f * s)),
                                         std::max (4, juce::roundToInt (8.0f * s)));
        const int cellW = std::max (56, lowerInner.getWidth() / 6);
        const int labelH = std::max (14, juce::roundToInt (20.0f * s));
        const int pillH = std::max (16, juce::roundToInt (24.0f * s));

        const char* labels[6] = { "Drive", "Head Bump", "HF Roll", "Wow / Flut", "Mix", "Output" };
        const juce::String values[6] = {
            formatDb (driveKnob.getValue()),
            formatDb (bumpKnob.getValue()),
            juce::String (hfRollKnob.getValue() / 1000.0, 1) + " kHz",
            juce::String (juce::roundToInt (wowKnob.getValue() * 100.0)) + "%",
            juce::String (juce::roundToInt (mixKnob.getValue() * 100.0)) + "%",
            formatDb (outputKnob.getValue())
        };

        for (int i = 0; i < 6; ++i)
        {
            auto cell = juce::Rectangle<int> (lowerInner.getX() + i * cellW, lowerInner.getY(), cellW, lowerInner.getHeight());
            g.setColour (colour::text.withAlpha (bodyAlpha));
            g.setFont (font (std::clamp (13.5f * s, 9.5f, 16.0f), Weight::semibold));
            g.drawText (labels[i], cell.removeFromTop (labelH), juce::Justification::centred, true);
            PluginChrome::paintKnobReadout (g, cell.removeFromBottom (pillH), values[i], s);
        }
    }
}
