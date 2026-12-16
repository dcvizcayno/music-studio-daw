#include "MrTremoloView.h"

#include "../SetupSettings.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        float evalPreviewWave (int shape, float phase) noexcept
        {
            float p = phase - std::floor (phase);
            if (p < 0.0f) p += 1.0f;
            switch (shape)
            {
                case 1:
                    if (p < 0.25f) return 4.0f * p;
                    if (p < 0.75f) return 2.0f - 4.0f * p;
                    return 4.0f * p - 4.0f;
                case 2:
                    return std::tanh (4.5f * std::sin (juce::MathConstants<float>::twoPi * p)) / std::tanh (4.5f);
                case 3:
                    return p < 0.02f ? (-1.0f + 2.0f * (p / 0.02f)) : (1.0f - 2.0f * p);
                case 0:
                default:
                    return std::sin (juce::MathConstants<float>::twoPi * p);
            }
        }
    }

    float MrTremoloView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrTremoloDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrTremoloView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrTremoloDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrTremoloView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrTremoloDefaultScale);
        props.saveIfNeeded();
    }

    MrTremoloView::MrTremoloView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrTremolo, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float sc) { MrTremoloView::saveDefaultScale (sc); };
        chrome->onResetDefaultScale = [this]
        {
            MrTremoloView::resetDefaultScale();
            if (onScaleRequested)
                onScaleRequested (MrTremoloView::defaultScale);
        };
        chrome->attachToHost();

        modeSelector.setAccentSelected (true);
        modeSelector.setTitle ("Tremolo / AutoPan mode");
        modeSelector.onChange = [this] (int idx)
        {
            const float m = static_cast<float> (juce::jlimit (0, 1, idx));
            edit ([m] (model::Effect& e) { e.params["mode"] = m; }, true);
        };
        addAndMakeVisible (modeSelector);

        syncSwitch.setClickingTogglesState (false);
        syncSwitch.setTitle ("Tempo sync");
        syncSwitch.setTooltip ("Lock modulation cycle to the song tempo and beat grid");
        syncSwitch.onClick = [this]
        {
            const float next = syncOn ? 0.0f : 1.0f;
            edit ([next] (model::Effect& e) { e.params["sync"] = next; }, true);
        };
        addAndMakeVisible (syncSwitch);

        rateKnob.setSkewFactorFromMidPoint (std::sqrt (0.1 * 20.0));
        syncRateKnob.setRange (0.0, 10.0, 1.0);
        shapeKnob.setRange (0.0, 3.0, 1.0);

        rateKnob.setTooltip ("Free LFO frequency (0.1 to 20.0 Hz)");
        syncRateKnob.setTooltip ("Tempo-synced note division (1/32 to 4 bars)");
        depthKnob.setTooltip ("Modulation depth (0% exact dry to 100% full sweep)");
        shapeKnob.setTooltip ("LFO waveform: Sine, Triangle, Soft Square, or Saw");
        phaseKnob.setTooltip ("Stereo / LFO phase offset (0 to 180 degrees)");
        smoothKnob.setTooltip ("Envelope edge smoothing for click-free Square/Saw shapes");
        outputKnob.setTooltip ("Calibrated output trim (-12.0 to +12.0 dB)");

        wireKnob (rateKnob,     "rate");
        wireKnob (syncRateKnob, "syncRate");
        wireKnob (depthKnob,    "depth");
        wireKnob (shapeKnob,    "shape");
        wireKnob (phaseKnob,    "phaseDeg");
        wireKnob (smoothKnob,   "smooth");
        wireKnob (outputKnob,   "outputDb");

        setSize (baseWidth, baseHeight);
        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrTremoloView::~MrTremoloView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrTremoloView::effect() { return studio.project().findEffect (effectId); }

    int MrTremoloView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrTremoloView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrTremoloView::wireKnob (ui::Knob& knob, const char* paramId)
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

    void MrTremoloView::projectChanged() { refresh(); }

    void MrTremoloView::refresh()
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
        mode = std::clamp (juce::roundToInt (readParam ("mode", 0.0f)), 0, 1);
        modeSelector.setSelected (mode, false);

        syncOn = readParam ("sync", 1.0f) >= 0.5f;
        syncSwitch.setToggleState (syncOn, juce::dontSendNotification);

        auto setIdle = [&] (ui::Knob& k, const char* id, float def)
        {
            if (! k.isMouseButtonDown())
                k.setValue (readParam (id, def), juce::dontSendNotification);
        };
        setIdle (rateKnob,     "rate",     2.0f);
        setIdle (syncRateKnob, "syncRate", 4.0f);
        setIdle (depthKnob,    "depth",    0.70f);
        setIdle (shapeKnob,    "shape",    0.0f);
        setIdle (phaseKnob,    "phaseDeg", 0.0f);
        setIdle (smoothKnob,   "smooth",   0.20f);
        setIdle (outputKnob,   "outputDb", 0.0f);

        rateKnob.setVisible (! syncOn);
        syncRateKnob.setVisible (syncOn);

        const float alpha = bypassed ? 0.45f : 1.0f;
        for (auto* k : { &rateKnob, &syncRateKnob, &depthKnob, &shapeKnob, &phaseKnob, &smoothKnob, &outputKnob })
            k->setAlpha (alpha);
        modeSelector.setAlpha (alpha);
        syncSwitch.setAlpha (alpha);
        repaint();
    }

    void MrTremoloView::timerCallback()
    {
        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            tel = dsp::mrTremolo::readTelemetry (*fx);
            if (chrome != nullptr)
                repaint (chrome->upperDeckArea (getLocalBounds(), currentScale()));
        }
    }

    void MrTremoloView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    void MrTremoloView::resized()
    {
        const float s = currentScale();
        if (chrome == nullptr)
            return;
        chrome->layout (getLocalBounds(), s);

        auto upper = chrome->upperDeckArea (getLocalBounds(), s).reduced (std::max (10, juce::roundToInt (16.0f * s)),
                                                                          std::max (8, juce::roundToInt (12.0f * s)));
        auto topBar = upper.removeFromTop (std::max (24, juce::roundToInt (32.0f * s)));
        modeSelector.setBounds (topBar.removeFromLeft (std::max (140, juce::roundToInt (210.0f * s))));
        topBar.removeFromLeft (std::max (8, juce::roundToInt (14.0f * s)));
        syncSwitch.setBounds (topBar.removeFromLeft (std::max (90, juce::roundToInt (140.0f * s))));

        auto lower = chrome->lowerDeckArea (getLocalBounds(), s).reduced (std::max (8, juce::roundToInt (14.0f * s)),
                                                                          std::max (4, juce::roundToInt (8.0f * s)));
        const int cellW = std::max (56, lower.getWidth() / 6);
        const int labelH = std::max (14, juce::roundToInt (20.0f * s));
        const int pillH = std::max (16, juce::roundToInt (24.0f * s));
        auto placeKnob = [&] (int idx, ui::Knob& k)
        {
            auto cell = juce::Rectangle<int> (lower.getX() + idx * cellW, lower.getY(), cellW, lower.getHeight());
            cell.removeFromTop (labelH);
            cell.removeFromBottom (pillH);
            const int d = std::max (36, std::min (std::min (cell.getWidth(), cell.getHeight()) - 2, juce::roundToInt (74.0f * s)));
            k.setBounds (cell.withSizeKeepingCentre (d, d));
        };
        placeKnob (0, rateKnob);
        placeKnob (0, syncRateKnob);
        placeKnob (1, depthKnob);
        placeKnob (2, shapeKnob);
        placeKnob (3, phaseKnob);
        placeKnob (4, smoothKnob);
        placeKnob (5, outputKnob);
    }

    void MrTremoloView::paint (juce::Graphics& g)
    {
        const float s = currentScale();
        if (chrome == nullptr)
            return;

        chrome->paint (g, getLocalBounds(), s, true);
        const float bodyAlpha = bypassed ? 0.45f : 1.0f;

        // Upper deck: mode/sync bar + live L/R modulation waveform plot
        const auto upper = chrome->upperDeckArea (getLocalBounds(), s).toFloat();
        PluginChrome::paintDeckCard (g, upper, s);
        auto inner = upper.reduced (16.0f * s, 12.0f * s);
        auto topBar = inner.removeFromTop (32.0f * s);
        g.setColour (colour::textFaint.withAlpha (bodyAlpha));
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        g.drawText (mode == 1 ? "CONSTANT-POWER (-3 dB) STEREO AUTOPAN" : "STEREO AMPLITUDE MODULATION ENVELOPE",
                    topBar.withTrimmedLeft (364.0f * s), juce::Justification::centredRight, true);

        inner.removeFromTop (10.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (inner, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (inner.reduced (0.5f), 6.0f * s, 1.0f);

        auto plot = inner.reduced (14.0f * s, 10.0f * s);
        const float midY = plot.getCentreY();
        const float ampY = (plot.getHeight() * 0.42f) * std::clamp (static_cast<float> (depthKnob.getValue()), 0.08f, 1.0f);
        const int shape = std::clamp (juce::roundToInt (shapeKnob.getValue()), 0, 3);
        const float phaseOff = static_cast<float> (phaseKnob.getValue()) / 360.0f;

        g.setColour (colour::hairline.withAlpha (0.85f * bodyAlpha));
        g.drawHorizontalLine (juce::roundToInt (midY), plot.getX(), plot.getRight());

        juce::Path pathL, pathR;
        constexpr int steps = 120;
        for (int i = 0; i <= steps; ++i)
        {
            const float u = static_cast<float> (i) / static_cast<float> (steps);
            const float x = plot.getX() + u * plot.getWidth();
            const float p = u * 2.0f + tel.phase;
            const float wL = evalPreviewWave (shape, p);
            const float wR = mode == 1 ? -evalPreviewWave (shape, p + phaseOff) : evalPreviewWave (shape, p + phaseOff);
            const float yL = midY - wL * ampY;
            const float yR = midY - wR * ampY;
            if (i == 0) { pathL.startNewSubPath (x, yL); pathR.startNewSubPath (x, yR); }
            else { pathL.lineTo (x, yL); pathR.lineTo (x, yR); }
        }
        g.setColour (colour::lineStrong.withAlpha (bodyAlpha));
        g.strokePath (pathR, juce::PathStrokeType (std::max (1.4f, 1.8f * s)));
        g.setColour (colour::accent.withAlpha (bodyAlpha));
        g.strokePath (pathL, juce::PathStrokeType (std::max (1.8f, 2.3f * s)));

        // Lower single-row 6-knob deck
        const auto lower = chrome->lowerDeckArea (getLocalBounds(), s);
        PluginChrome::paintDeckCard (g, lower.toFloat(), s);

        auto lowerInner = lower.reduced (std::max (8, juce::roundToInt (14.0f * s)),
                                         std::max (4, juce::roundToInt (8.0f * s)));
        const int cellW = std::max (56, lowerInner.getWidth() / 6);
        const int labelH = std::max (14, juce::roundToInt (20.0f * s));
        const int pillH = std::max (16, juce::roundToInt (24.0f * s));

        const auto& specs = dsp::mrTremolo::specs();
        const juce::String rateVal = syncOn
            ? juce::String (dsp::choiceName (specs[dsp::mrTremolo::syncRateIndex], static_cast<float> (syncRateKnob.getValue())))
            : (juce::String (rateKnob.getValue(), 2) + " Hz");
        const juce::String shapeVal = juce::String (dsp::choiceName (specs[dsp::mrTremolo::shapeIndex], static_cast<float> (shapeKnob.getValue())));
        const double outDb = outputKnob.getValue();
        const char* labels[6] = { syncOn ? "Sync Rate" : "Rate", "Depth", "Shape", "Phase", "Smooth", "Output" };
        const juce::String values[6] = {
            rateVal,
            juce::String (juce::roundToInt (depthKnob.getValue() * 100.0)) + "%",
            shapeVal,
            juce::String (juce::roundToInt (phaseKnob.getValue())) + " deg",
            juce::String (juce::roundToInt (smoothKnob.getValue() * 100.0)) + "%",
            (outDb > 0.05 ? "+" : "") + juce::String (outDb, 1) + " dB"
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
