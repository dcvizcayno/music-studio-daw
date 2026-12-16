#include "MrTunerView.h"

#include "../SetupSettings.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int legacyBodyW = 480;
        constexpr int legacyTotalH = 236;
        constexpr int legacyHeaderH = 34;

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
    }

    // -----------------------------------------------------------------------------------------
    float MrTunerView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrTunerDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrTunerView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrTunerDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrTunerView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrTunerDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrTunerView::MrTunerView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        refNumber.setSuffix (" Hz");
        refNumber.setValue (440.0, false);
        refNumber.setTooltip ("Local A4 reference pitch (430.0 - 450.0 Hz). Double-click to type or reset; does not alter project tuning.");
        refNumber.onGestureStart = [this]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "refHz", true);
        };
        refNumber.onChange = [this] (double v)
        {
            const float clamped = std::clamp (static_cast<float> (v), 430.0f, 450.0f);
            refHz = clamped;
            edit ([clamped] (model::Effect& e) { e.params["refHz"] = clamped; }, false);
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "refHz", false);
            repaint();
        };
        addAndMakeVisible (refNumber);

        refDownButton.setTooltip ("Lower A4 reference by 0.5 Hz (Shift: 1.0 Hz)");
        refDownButton.onClick = [this]
        {
            const float step = juce::ModifierKeys::currentModifiers.isShiftDown() ? 1.0f : 0.5f;
            const float next = std::clamp (std::round ((refHz - step) * 10.0f) / 10.0f, 430.0f, 450.0f);
            edit ([next] (model::Effect& e) { e.params["refHz"] = next; }, true);
        };
        addAndMakeVisible (refDownButton);

        refUpButton.setTooltip ("Raise A4 reference by 0.5 Hz (Shift: 1.0 Hz)");
        refUpButton.onClick = [this]
        {
            const float step = juce::ModifierKeys::currentModifiers.isShiftDown() ? 1.0f : 0.5f;
            const float next = std::clamp (std::round ((refHz + step) * 10.0f) / 10.0f, 430.0f, 450.0f);
            edit ([next] (model::Effect& e) { e.params["refHz"] = next; }, true);
        };
        addAndMakeVisible (refUpButton);

        muteButton.setTooltip ("Mute output silently while tuning (5 ms click-free fade; dry passthrough when off)");
        muteButton.setClickingTogglesState (false);
        muteButton.onClick = [this]
        {
            const float next = muted ? 0.0f : 1.0f;
            edit ([next] (model::Effect& e) { e.params["mute"] = next; }, true);
        };
        addAndMakeVisible (muteButton);

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrTuner, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float next) { MrTunerView::saveDefaultScale (next); };
        chrome->onResetDefaultScale = [] { MrTunerView::resetDefaultScale(); };
        chrome->attachToHost();

        detector.prepare (48000.0);
        preparedRate = 48000.0;
        analysisBuffer.assign (static_cast<size_t> (detector.windowSize()), 0.0f);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrTunerView::~MrTunerView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrTunerView::effect()
    {
        for (auto& ch : studio.project().mixer)
            for (auto& e : ch.effects)
                if (e.id == effectId)
                    return &e;
        return nullptr;
    }

    int MrTunerView::channel() const
    {
        const auto& mixer = studio.project().mixer;
        for (size_t c = 0; c < mixer.size(); ++c)
            for (const auto& e : mixer[c].effects)
                if (e.id == effectId)
                    return static_cast<int> (c);
        return 0;
    }

    void MrTunerView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    void MrTunerView::projectChanged()
    {
        refresh();
    }

    void MrTunerView::refresh()
    {
        auto* e = effect();
        if (e == nullptr)
            return;

        bypassed = e->bypassed;
        if (chrome != nullptr)
            chrome->refreshFromModel();

        const auto refIt = e->params.find ("refHz");
        refHz = refIt != e->params.end() ? std::clamp (refIt->second, 430.0f, 450.0f) : 440.0f;
        if (! refNumber.isEditing())
            refNumber.setValue (static_cast<double> (refHz), false);

        const auto muteIt = e->params.find ("mute");
        muted = muteIt != e->params.end() && muteIt->second >= 0.5f;
        muteButton.setToggleState (muted, juce::dontSendNotification);
        muteButton.setButtonText (muted ? "MUTED" : "MUTE");

        repaint();
    }

    void MrTunerView::timerCallback()
    {
        if (chrome != nullptr)
            chrome->syncAutomatedValues();
        if (bypassed)
        {
            if (reading.valid)
            {
                reading = {};
                repaint();
            }
            return;
        }

        const auto* fx = studio.player().builtInEffect (effectId);
        if (fx == nullptr)
        {
            if (reading.valid)
            {
                reading = {};
                repaint();
            }
            return;
        }

        const auto written = dsp::mrTuner::samplesWritten (*fx);
        if (written == lastSamplesSeen)
        {
            // Clear stale reading after ~250 ms (8 ticks @ 30 Hz) of no incoming audio
            if (++idleTicks >= 8 && reading.valid)
            {
                reading = {};
                repaint();
            }
            return;
        }

        lastSamplesSeen = written;
        idleTicks = 0;

        const double sr = dsp::mrTuner::sampleRateOf (*fx);
        if (std::abs (sr - preparedRate) > 1.0 && sr >= 22050.0)
        {
            detector.prepare (sr);
            preparedRate = sr;
            analysisBuffer.assign (static_cast<size_t> (detector.windowSize()), 0.0f);
        }

        const int want = detector.windowSize();
        if (static_cast<int> (analysisBuffer.size()) < want)
            analysisBuffer.assign (static_cast<size_t> (want), 0.0f);

        const int got = dsp::mrTuner::readInput (*fx, analysisBuffer.data(), want);
        if (got < want / 2)
        {
            if (reading.valid)
            {
                reading = {};
                repaint();
            }
            return;
        }

        const auto next = detector.analyze (analysisBuffer.data(), got, static_cast<double> (refHz));
        reading = next;
        repaint();
    }

    void MrTunerView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    void MrTunerView::paint (juce::Graphics& g)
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

        // Main meter surface (44..166 logical Y)
        auto meterBox = scaledRectF (ox, oy, s, 14.0f, 44.0f, 452.0f, 122.0f);
        PluginChrome::paintDeckCard (g, meterBox, cs);

        const bool activeSignal = ! bypassed && reading.valid;
        const bool inTune = activeSignal && std::abs (reading.cents) <= 2.0;
        const bool isFlat = activeSignal && reading.cents < -2.0;
        const bool isSharp = activeSignal && reading.cents > 2.0;

        const juce::Colour stateCol = bypassed ? colour::textFaint
            : ! activeSignal ? colour::textFaint
            : inTune ? colour::success
            : (std::abs (reading.cents) <= 10.0 ? colour::warning : colour::danger);
        const float dimAlpha = bypassed ? 0.48f : 1.0f;

        // Direction row (non-color text + chevrons)
        g.setFont (font (std::max (7.5f, 11.0f * s), Weight::semibold));
        g.setColour ((isFlat ? colour::warning : colour::textFaint).withMultipliedAlpha (isFlat ? dimAlpha : 0.35f * dimAlpha));
        g.drawFittedText ("< FLAT", scaledRect (ox, oy, s, 26.0f, 50.0f, 80.0f, 16.0f), juce::Justification::centredLeft, 1, 0.7f);

        const juce::String dirText = bypassed ? "BYPASSED" + middot() + "DRY"
            : ! activeSignal ? "NO SIGNAL"
            : inTune ? "IN TUNE"
            : isFlat ? "< TUNE UP (FLAT)"
            : "TUNE DOWN (SHARP) >";
        g.setColour (stateCol.withMultipliedAlpha (dimAlpha));
        g.drawFittedText (dirText, scaledRect (ox, oy, s, 120.0f, 50.0f, 240.0f, 16.0f), juce::Justification::centred, 1, 0.7f);

        g.setColour ((isSharp ? colour::warning : colour::textFaint).withMultipliedAlpha (isSharp ? dimAlpha : 0.35f * dimAlpha));
        g.drawFittedText ("SHARP >", scaledRect (ox, oy, s, 374.0f, 50.0f, 80.0f, 16.0f), juce::Justification::centredRight, 1, 0.7f);

        // Center large note + octave + Hz + signed cents
        const juce::String hzText = activeSignal ? (juce::String (reading.frequencyHz, 2) + " Hz") : "-- Hz";
        g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (7.5f, 12.0f * s)));
        g.drawFittedText (hzText, scaledRect (ox, oy, s, 26.0f, 76.0f, 134.0f, 22.0f), juce::Justification::centredRight, 1, 0.7f);

        const juce::String noteText = activeSignal ? (juce::String (reading.noteName) + juce::String (reading.octave)) : "--";
        g.setColour ((activeSignal ? colour::text : colour::textFaint).withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::max (14.0f, 34.0f * s), Weight::semibold));
        g.drawFittedText (noteText, scaledRect (ox, oy, s, 170.0f, 67.0f, 140.0f, 38.0f), juce::Justification::centred, 1, 0.7f);

        const juce::String centsText = activeSignal
            ? ((reading.cents > 0.05 ? "+" : "") + juce::String (reading.cents, 1) + " ct")
            : "Listening...";
        g.setColour (stateCol.withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (7.5f, 12.5f * s)));
        g.drawFittedText (centsText, scaledRect (ox, oy, s, 320.0f, 76.0f, 134.0f, 22.0f), juce::Justification::centredLeft, 1, 0.7f);

        // Center-zero cents track & ticks
        auto track = scaledRectF (ox, oy, s, 46.0f, 110.0f, 388.0f, 12.0f);
        g.setColour (colour::meterTrack);
        g.fillRoundedRectangle (track, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (track, 6.0f * s, 1.0f);

        // +/-2 ct green target zone at center
        auto targetZone = scaledRectF (ox, oy, s, 232.0f, 110.0f, 16.0f, 12.0f);
        g.setColour (colour::success.withAlpha (0.28f * dimAlpha));
        g.fillRect (targetZone);

        const float centerX = ox + 240.0f * s;
        const float halfSpan = 190.0f * s;
        const float midY = oy + 116.0f * s;

        g.setFont (monoFont (std::max (6.5f, 9.5f * s)));
        for (int c = -50; c <= 50; c += 5)
        {
            const float tx = centerX + (static_cast<float> (c) / 50.0f) * halfSpan;
            const bool isZero = (c == 0);
            const bool isMajor = (c % 25 == 0);
            const float halfTick = (isZero ? 11.0f : isMajor ? 7.5f : 4.5f) * s;
            g.setColour ((isZero ? colour::success : isMajor ? colour::textDim : colour::lineStrong).withMultipliedAlpha (dimAlpha));
            g.drawLine (tx, midY - halfTick, tx, midY + halfTick, (isZero ? 2.2f : isMajor ? 1.4f : 1.0f) * std::max (0.7f, s));

            if (isMajor && s >= 0.65f)
            {
                const juce::String lbl = c > 0 ? ("+" + juce::String (c)) : juce::String (c);
                g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
                g.drawFittedText (lbl, juce::Rectangle<int> (juce::roundToInt (tx - 18.0f * s), juce::roundToInt (oy + 128.0f * s),
                                                             juce::roundToInt (36.0f * s), juce::roundToInt (13.0f * s)),
                                  juce::Justification::centred, 1, 0.7f);
            }
        }

        // Active needle & pointer indicator
        if (activeSignal)
        {
            const float clampedCents = static_cast<float> (std::clamp (reading.cents, -50.0, 50.0));
            const float nx = centerX + (clampedCents / 50.0f) * halfSpan;
            g.setColour (stateCol.withAlpha (0.55f));
            g.drawLine (centerX, midY, nx, midY, std::max (2.0f, 4.5f * s));

            juce::Path tri;
            tri.addTriangle (nx, oy + 104.0f * s, nx - 5.0f * s, oy + 112.0f * s, nx + 5.0f * s, oy + 112.0f * s);
            g.setColour (stateCol);
            g.fillPath (tri);

            const float rDot = std::max (2.5f, 4.5f * s);
            g.fillEllipse (nx - rDot, midY - rDot, rDot * 2.0f, rDot * 2.0f);
            g.setColour (colour::canvas);
            g.drawEllipse (nx - rDot, midY - rDot, rDot * 2.0f, rDot * 2.0f, std::max (0.8f, 1.3f * s));
        }

        // Confidence strip at bottom of meter box
        const float conf = activeSignal ? std::clamp (reading.confidence, 0.0f, 1.0f) : 0.0f;
        g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::max (6.5f, 9.5f * s), Weight::semibold));
        g.drawFittedText ("CONFIDENCE", scaledRect (ox, oy, s, 26.0f, 146.0f, 74.0f, 14.0f), juce::Justification::centredLeft, 1, 0.7f);

        auto confTrack = scaledRectF (ox, oy, s, 102.0f, 150.0f, 282.0f, 6.0f);
        g.setColour (colour::meterTrack);
        g.fillRoundedRectangle (confTrack, 3.0f * s);
        if (conf > 0.01f)
        {
            g.setColour ((conf > 0.7f ? colour::accent : colour::textDim).withMultipliedAlpha (dimAlpha));
            g.fillRoundedRectangle (confTrack.withWidth (confTrack.getWidth() * conf), 3.0f * s);
        }
        g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (6.5f, 9.5f * s)));
        g.drawFittedText (activeSignal ? (juce::String (juce::roundToInt (conf * 100.0f)) + "%") : "0% (silence)",
                          scaledRect (ox, oy, s, 388.0f, 146.0f, 68.0f, 14.0f), juce::Justification::centredRight, 1, 0.7f);

        // Bottom control cards: A4 Reference card + Latency card
        auto refCard = scaledRectF (ox, oy, s, 14.0f, 176.0f, 198.0f, 44.0f);
        PluginChrome::paintDeckCard (g, refCard, cs);
        if (hasKeyboardFocus (true))
        {
            g.setColour (colour::accent);
            g.drawRoundedRectangle (refCard, 12.0f * cs, 1.5f);
        }
        g.setColour (colour::textFaint);
        g.setFont (font (std::max (6.5f, 9.5f * s), Weight::semibold));
        g.drawFittedText ("A4 REFERENCE (LOCAL)", scaledRect (ox, oy, s, 24.0f, 180.0f, 128.0f, 13.0f), juce::Justification::centredLeft, 1, 0.7f);

        auto latCard = scaledRectF (ox, oy, s, 342.0f, 176.0f, 110.0f, 44.0f);
        PluginChrome::paintDeckCard (g, latCard, cs);
        g.setColour (colour::textFaint);
        g.setFont (font (std::max (6.5f, 9.5f * s), Weight::semibold));
        g.drawFittedText ("LATENCY", scaledRect (ox, oy, s, 352.0f, 181.0f, 88.0f, 13.0f), juce::Justification::centredLeft, 1, 0.7f);
        g.setColour (colour::textDim);
        g.setFont (monoFont (std::max (7.5f, 11.5f * s)));
        g.drawFittedText (muted ? ("0 smp" + middot() + "Muted") : ("0 smp" + middot() + "Dry"),
                          scaledRect (ox, oy, s, 352.0f, 197.0f, 94.0f, 18.0f), juce::Justification::centredLeft, 1, 0.7f);
    }

    void MrTunerView::resized()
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

        refNumber.setBounds (scaledRect (ox, oy, s, 22.0f, 194.0f, 120.0f, 22.0f));
        refDownButton.setBounds (scaledRect (ox, oy, s, 148.0f, 188.0f, 26.0f, 24.0f));
        refUpButton.setBounds (scaledRect (ox, oy, s, 178.0f, 188.0f, 26.0f, 24.0f));

        muteButton.setBounds (scaledRect (ox, oy, s, 222.0f, 176.0f, 110.0f, 44.0f));
    }
}
