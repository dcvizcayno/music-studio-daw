#include "MrGranularView.h"
#include "EffectPresetView.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace gr = dsp::granular;

    namespace
    {
        void setupSlider (juce::Slider& s, double lo, double hi, double step, double skewMid = 0.0)
        {
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 20);
            s.setRange (lo, hi, step);
            if (skewMid > lo && skewMid < hi)
                s.setSkewFactorFromMidPoint (skewMid);
        }
    }

    MrGranularView::MrGranularView (Studio& s, model::Id id)
        : studio (s), effectId (id)
    {
        setOpaque (true);
        setSize (defaultWidth, defaultHeight);

        holdBtn.setClickingTogglesState (true);
        holdBtn.setTooltip ("Freeze the bounded 2.0 s capture ring buffer and persist the held capture with the song");
        holdBtn.onClick = [this]
        {
            if (refreshing)
                return;
            const bool nowHold = holdBtn.getToggleState();
            setParamVal ("hold", nowHold ? 1.0f : 0.0f, true);
            if (nowHold)
                persistCaptureToModel();
        };
        addAndMakeVisible (holdBtn);

        presetsBtn.onClick = [this] { EffectPresetView::open (studio, effectId, presetsBtn); };
        addAndMakeVisible (presetsBtn);

        bypassBtn.setClickingTogglesState (false);
        bypassBtn.onClick = [this]
        {
            if (effect() != nullptr)
            {
                studio.checkpoint();
                if (auto* cur = effect())
                    cur->bypassed = ! cur->bypassed;
                studio.changed();
            }
        };
        addAndMakeVisible (bypassBtn);

        rollSeedBtn.setTooltip ("Choose a new deterministic random seed for repeatable grain scatter");
        rollSeedBtn.onClick = [this]
        {
            const int cur = static_cast<int> (std::lround (paramVal ("seed")));
            const int next = 1 + ((cur * 1103 + 7919) % 9999);
            setParamVal ("seed", static_cast<float> (next), true);
        };
        addAndMakeVisible (rollSeedBtn);

        auto wire = [this] (juce::Slider& sl, const char* id, const char* suffix)
        {
            sl.setTextValueSuffix (suffix);
            sl.onDragStart = [this] { studio.checkpoint(); };
            sl.onValueChange = [this, &sl, id]
            {
                if (! refreshing)
                    setParamVal (id, static_cast<float> (sl.getValue()), false);
            };
            addAndMakeVisible (sl);
        };

        setupSlider (grainSlider, 15.0, 400.0, 1.0, 90.0);
        wire (grainSlider, "grainMs", " ms");

        setupSlider (densitySlider, 1.0, 40.0, 0.5, 10.0);
        wire (densitySlider, "density", " Hz");

        setupSlider (pitchSlider, -24.0, 24.0, 0.5);
        wire (pitchSlider, "pitch", " st");

        setupSlider (positionSlider, 0.0, 100.0, 1.0);
        wire (positionSlider, "position", " %");

        setupSlider (spreadSlider, 0.0, 100.0, 1.0);
        wire (spreadSlider, "spread", " %");

        setupSlider (mixSlider, 0.0, 100.0, 1.0);
        wire (mixSlider, "mix", " %");

        setupSlider (seedSlider, 1.0, 9999.0, 1.0);
        wire (seedSlider, "seed", "");

        studio.addListener (this);
        refresh();
        startTimerHz (20);
    }

    MrGranularView::~MrGranularView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrGranularView::effect()
    {
        for (auto& ch : studio.project().mixer)
            for (auto& fx : ch.effects)
                if (fx.id == effectId)
                    return &fx;
        return nullptr;
    }

    const model::Effect* MrGranularView::effect() const
    {
        for (const auto& ch : studio.project().mixer)
            for (const auto& fx : ch.effects)
                if (fx.id == effectId)
                    return &fx;
        return nullptr;
    }

    float MrGranularView::paramVal (const char* id) const
    {
        const auto idx = dsp::paramIndex (dsp::EffectType::mrGranular, id);
        const auto& specs = gr::specs();
        float def = (idx >= 0 && idx < static_cast<int> (specs.size())) ? specs[static_cast<size_t> (idx)].defaultValue : 0.0f;
        if (const auto* fx = effect())
            if (const auto it = fx->params.find (id); it != fx->params.end())
                return it->second;
        return def;
    }

    void MrGranularView::setParamVal (const char* id, float value, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* fx = effect())
        {
            const auto idx = dsp::paramIndex (dsp::EffectType::mrGranular, id);
            if (idx >= 0)
            {
                const auto& sp = gr::specs()[static_cast<size_t> (idx)];
                fx->params[id] = std::clamp (value, sp.min, sp.max);
            }
        }
        studio.changed();
    }

    void MrGranularView::persistCaptureToModel()
    {
        if (const auto* engineFx = studio.player().builtInEffect (effectId))
        {
            const auto state = engineFx->saveState();
            if (! state.empty())
            {
                if (auto* fx = effect())
                {
                    fx->pluginState = state;
                    studio.changed();
                }
            }
        }
    }

    void MrGranularView::projectChanged()
    {
        refresh();
    }

    void MrGranularView::timerCallback()
    {
        if (usePreviewTel)
            return;
        if (const auto* engineFx = studio.player().builtInEffect (effectId))
        {
            liveTel = gr::telemetry (*engineFx);
            // If Hold is on and the model doesn't yet have the persisted capture snapshot, capture it once.
            if (liveTel.holding && liveTel.hasCapture)
            {
                if (auto* fx = effect(); fx != nullptr && fx->pluginState.empty())
                    persistCaptureToModel();
            }
            repaint();
        }
    }

    void MrGranularView::refresh()
    {
        refreshing = true;
        const auto* fx = effect();
        const bool byp = fx != nullptr && fx->bypassed;
        bypassBtn.setButtonText (byp ? "Bypassed" : "Active");
        bypassBtn.setToggleState (! byp, juce::dontSendNotification);

        const bool holdOn = paramVal ("hold") >= 0.5f;
        holdBtn.setToggleState (holdOn, juce::dontSendNotification);
        holdBtn.setButtonText (holdOn ? "HOLD: FROZEN" : "HOLD (Freeze)");

        grainSlider.setValue (paramVal ("grainMs"), juce::dontSendNotification);
        densitySlider.setValue (paramVal ("density"), juce::dontSendNotification);
        pitchSlider.setValue (paramVal ("pitch"), juce::dontSendNotification);
        positionSlider.setValue (paramVal ("position"), juce::dontSendNotification);
        spreadSlider.setValue (paramVal ("spread"), juce::dontSendNotification);
        mixSlider.setValue (paramVal ("mix"), juce::dontSendNotification);
        seedSlider.setValue (paramVal ("seed"), juce::dontSendNotification);

        refreshing = false;
        repaint();
    }

    void MrGranularView::resized()
    {
        auto b = getLocalBounds();
        auto hdr = b.removeFromTop (42).reduced (12, 8);
        bypassBtn.setBounds (hdr.removeFromRight (76));
        hdr.removeFromRight (6);
        presetsBtn.setBounds (hdr.removeFromRight (74));
        hdr.removeFromRight (8);
        holdBtn.setBounds (hdr.removeFromRight (118));

        auto body = b.reduced (12, 10);
        waveRect = body.removeFromTop (148).toFloat();
        body.removeFromTop (12);

        // Two-column parameter card grid (4 rows x 2 cols)
        const int colW = (body.getWidth() - 12) / 2;
        auto leftCol = body.removeFromLeft (colW).reduced (10, 8);
        body.removeFromLeft (12);
        auto rightCol = body.reduced (10, 8);

        auto placeRow = [] (juce::Rectangle<int>& col, juce::Slider& sl)
        {
            auto r = col.removeFromTop (26);
            r.removeFromLeft (72);
            sl.setBounds (r);
            col.removeFromTop (10);
        };

        placeRow (leftCol, grainSlider);
        placeRow (leftCol, densitySlider);
        placeRow (leftCol, pitchSlider);
        placeRow (leftCol, positionSlider);

        placeRow (rightCol, spreadSlider);
        placeRow (rightCol, mixSlider);

        auto seedRow = rightCol.removeFromTop (26);
        seedRow.removeFromLeft (72);
        rollSeedBtn.setBounds (seedRow.removeFromRight (74));
        seedRow.removeFromRight (6);
        seedSlider.setBounds (seedRow);
    }

    void MrGranularView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);

        // Header bar
        auto header = getLocalBounds().removeFromTop (42);
        g.setColour (colour::raised);
        g.fillRect (header);
        g.setColour (colour::hairline);
        g.drawHorizontalLine (header.getBottom() - 1, 0.0f, static_cast<float> (getWidth()));

        g.setColour (colour::text);
        g.setFont (font (14.0f, Weight::semibold));
        g.drawText ("Mr Granular", header.reduced (14, 0).removeFromLeft (112), juce::Justification::centredLeft, false);

        const auto& tel = usePreviewTel ? previewTel : liveTel;
        const bool holdOn = paramVal ("hold") >= 0.5f;
        const bool missing = holdOn && ! tel.hasCapture;

        juce::String status;
        juce::Colour statusCol = colour::textDim;
        if (missing)
        {
            status = "Capture missing - release Hold to sample audio";
            statusCol = colour::warning;
        }
        else if (holdOn)
        {
            status = "Frozen Capture  |  " + juce::String (tel.capturedSeconds, 1) + " s  |  "
                   + juce::String (tel.activeVoices) + "/" + juce::String (gr::maxVoices) + " voices";
            statusCol = colour::success;
        }
        else
        {
            status = "Live Ring (" + juce::String (tel.bufferSeconds, 1) + " s max)  |  "
                   + juce::String (tel.activeVoices) + "/" + juce::String (gr::maxVoices) + " voices";
            statusCol = colour::accent;
        }
        g.setColour (statusCol);
        g.setFont (monoFont (10.0f));
        g.drawText (status, header.reduced (14, 0).withTrimmedLeft (114).withTrimmedRight (290), juce::Justification::centredLeft, true);

        // Waveform & Grain Cloud Canvas
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (waveRect, 5.0f);
        g.setColour (missing ? colour::warning : (holdOn ? colour::success : colour::hairline));
        g.drawRoundedRectangle (waveRect, 5.0f, (holdOn || missing) ? 1.5f : 1.0f);

        const float midY = waveRect.getCentreY();
        const float halfH = waveRect.getHeight() * 0.40f;
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (midY), waveRect.getX() + 1.0f, waveRect.getRight() - 1.0f);

        // Draw shaded grain read window (Position +- Spread)
        const float posNorm = std::clamp (paramVal ("position") * 0.01f, 0.0f, 1.0f);
        const float spreadNorm = std::clamp (paramVal ("spread") * 0.01f, 0.0f, 1.0f);
        const float centerX = waveRect.getRight() - posNorm * waveRect.getWidth();
        const float halfWinW = std::max (8.0f, spreadNorm * 0.25f * waveRect.getWidth());
        const auto scanRect = juce::Rectangle<float> (std::max (waveRect.getX() + 1.0f, centerX - halfWinW),
                                                      waveRect.getY() + 1.0f,
                                                      std::min (waveRect.getRight() - 1.0f, centerX + halfWinW) - std::max (waveRect.getX() + 1.0f, centerX - halfWinW),
                                                      waveRect.getHeight() - 2.0f);
        const auto accentCol = holdOn ? colour::success : colour::accent;
        g.setColour (accentCol.withAlpha (0.14f));
        g.fillRect (scanRect);
        g.setColour (accentCol.withAlpha (0.85f));
        g.fillRect (juce::Rectangle<float> (centerX - 0.75f, waveRect.getY() + 1.0f, 1.5f, waveRect.getHeight() - 2.0f));

        // 64-bin capture waveform bars
        if (tel.hasCapture)
        {
            const float binW = (waveRect.getWidth() - 12.0f) / static_cast<float> (gr::waveformBins);
            for (int i = 0; i < gr::waveformBins; ++i)
            {
                const float amp = std::clamp (tel.envelope[static_cast<size_t> (i)], 0.0f, 1.0f);
                const float h = std::max (2.0f, amp * halfH * 2.0f);
                const float bx = waveRect.getX() + 6.0f + static_cast<float> (i) * binW;
                const bool inScan = (bx >= scanRect.getX() && bx <= scanRect.getRight());
                g.setColour (inScan ? accentCol.withAlpha (0.90f) : colour::textDim.withAlpha (0.45f));
                g.fillRoundedRectangle (bx, midY - h * 0.5f, std::max (2.0f, binW - 2.0f), h, 1.5f);
            }
        }
        else
        {
            g.setColour (missing ? colour::warning : colour::textDim);
            g.setFont (font (12.0f, missing ? Weight::semibold : Weight::regular));
            g.drawText (missing ? "CAPTURE MISSING - Release HOLD to capture live audio into the 2.0 s ring buffer."
                                : "Play audio through this channel to fill the 2.0 s granular ring buffer, then toggle HOLD to freeze.",
                        waveRect.reduced (16.0f).toNearestInt(), juce::Justification::centred, true);
        }

        // Canvas caption footer
        g.setColour (colour::textFaint);
        g.setFont (monoFont (9.5f));
        g.drawText ("-2.0 s (oldest)", waveRect.reduced (8.0f, 4.0f).removeFromBottom (14.0f).toNearestInt(), juce::Justification::centredLeft, false);
        g.drawText ("0.0 s (latest)", waveRect.reduced (8.0f, 4.0f).removeFromBottom (14.0f).toNearestInt(), juce::Justification::centredRight, false);

        // Two parameter group cards + labels
        auto body = getLocalBounds().withTrimmedTop (42).reduced (12, 10);
        body.removeFromTop (160);
        const int colW = (body.getWidth() - 12) / 2;
        auto leftBox = body.removeFromLeft (colW);
        body.removeFromLeft (12);
        auto rightBox = body;

        for (const auto& box : { leftBox, rightBox })
        {
            g.setColour (colour::raised);
            g.fillRoundedRectangle (box.toFloat(), 5.0f);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (box.toFloat(), 5.0f, 1.0f);
        }

        g.setColour (colour::textDim);
        g.setFont (font (10.5f, Weight::medium));
        auto lc = leftBox.reduced (10, 8);
        for (const char* lbl : { "Grain Size", "Density", "Pitch", "Position" })
        {
            g.drawText (lbl, lc.removeFromTop (26).removeFromLeft (70), juce::Justification::centredLeft, false);
            lc.removeFromTop (10);
        }
        auto rc = rightBox.reduced (10, 8);
        for (const char* lbl : { "Spread", "Mix", "Seed" })
        {
            g.drawText (lbl, rc.removeFromTop (26).removeFromLeft (70), juce::Justification::centredLeft, false);
            rc.removeFromTop (10);
        }
        g.setColour (colour::textFaint);
        g.setFont (font (9.5f));
        g.drawFittedText ("Bounded 16 voices & 2.0 s ring. Identical held capture + seed exports bit-identically.",
                          rc.removeFromTop (32), juce::Justification::topLeft, 2);
    }
}
