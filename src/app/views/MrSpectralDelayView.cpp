#include "MrSpectralDelayView.h"
#include "EffectPresetView.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace sd = dsp::spectralDelay;

    namespace
    {
        constexpr double minAxisHz = 20.0;
        constexpr double maxAxisHz = 20000.0;

        juce::String fmtHz (double hz)
        {
            if (hz >= 1000.0)
                return juce::String (hz / 1000.0, 2) + " kHz";
            return juce::String (juce::roundToInt (hz)) + " Hz";
        }

        void setupHorizontalSlider (juce::Slider& s, double lo, double hi, double step, double skewMid = 0.0)
        {
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 20);
            s.setRange (lo, hi, step);
            if (skewMid > lo && skewMid < hi)
                s.setSkewFactorFromMidPoint (skewMid);
        }

        void populateSyncBox (juce::ComboBox& box)
        {
            const auto& specs = sd::specs();
            const auto& sp = specs[static_cast<size_t> (sd::pLowSync)];
            const int count = dsp::choiceCount (sp);
            for (int i = 0; i < count; ++i)
                box.addItem (juce::String (dsp::choiceName (sp, static_cast<float> (i))), i + 1);
        }
    }

    MrSpectralDelayView::MrSpectralDelayView (Studio& s, model::Id id)
        : studio (s), effectId (id)
    {
        setOpaque (true);
        setSize (defaultWidth, defaultHeight);

        bypassBtn.setClickingTogglesState (false);
        bypassBtn.onClick = [this]
        {
            if (auto* fx = effect())
            {
                studio.checkpoint();
                if (auto* cur = effect())
                    cur->bypassed = ! cur->bypassed;
                studio.changed();
            }
        };
        addAndMakeVisible (bypassBtn);

        presetsBtn.onClick = [this]
        {
            EffectPresetView::open (studio, effectId, presetsBtn);
        };
        addAndMakeVisible (presetsBtn);

        syncBtn.setClickingTogglesState (true);
        syncBtn.setTooltip ("Switch all 3 frequency regions between free milliseconds and song-tempo beat divisions");
        syncBtn.onClick = [this]
        {
            if (! refreshing)
                setParamVal ("sync", syncBtn.getToggleState() ? 1.0f : 0.0f, true);
        };
        addAndMakeVisible (syncBtn);

        tailBox.addItem ("Tail: Natural Decay", 1);
        tailBox.addItem ("Tail: Clear on Stop", 2);
        tailBox.setTooltip ("Natural Decay lets echoes ring out; Clear on Stop fades and clears delay buffers on stop or seek");
        tailBox.onChange = [this]
        {
            if (! refreshing && tailBox.getSelectedId() > 0)
                setParamVal ("tailPolicy", static_cast<float> (tailBox.getSelectedId() - 1), true);
        };
        addAndMakeVisible (tailBox);

        setupHorizontalSlider (lowMidSlider, 60.0, 1200.0, 1.0, 260.0);
        lowMidSlider.setTextValueSuffix (" Hz");
        lowMidSlider.onDragStart = [this] { studio.checkpoint(); };
        lowMidSlider.onValueChange = [this]
        {
            if (! refreshing)
                setParamVal ("lowMidHz", static_cast<float> (lowMidSlider.getValue()), false);
        };
        addAndMakeVisible (lowMidSlider);

        setupHorizontalSlider (midHighSlider, 1000.0, 12000.0, 10.0, 3200.0);
        midHighSlider.setTextValueSuffix (" Hz");
        midHighSlider.onDragStart = [this] { studio.checkpoint(); };
        midHighSlider.onValueChange = [this]
        {
            if (! refreshing)
                setParamVal ("midHighHz", static_cast<float> (midHighSlider.getValue()), false);
        };
        addAndMakeVisible (midHighSlider);

        setupHorizontalSlider (glideSlider, 5.0, 250.0, 1.0, 45.0);
        glideSlider.setTextValueSuffix (" ms");
        glideSlider.onDragStart = [this] { studio.checkpoint(); };
        glideSlider.onValueChange = [this]
        {
            if (! refreshing)
                setParamVal ("glideMs", static_cast<float> (glideSlider.getValue()), false);
        };
        addAndMakeVisible (glideSlider);

        setupHorizontalSlider (mixSlider, 0.0, 100.0, 1.0);
        mixSlider.setTextValueSuffix (" %");
        mixSlider.onDragStart = [this] { studio.checkpoint(); };
        mixSlider.onValueChange = [this]
        {
            if (! refreshing)
                setParamVal ("mix", static_cast<float> (mixSlider.getValue()), false);
        };
        addAndMakeVisible (mixSlider);

        static constexpr std::array<const char*, 3> msIds   { "lowMs", "midMs", "highMs" };
        static constexpr std::array<const char*, 3> syncIds { "lowSync", "midSync", "highSync" };
        static constexpr std::array<const char*, 3> fbIds   { "lowFb", "midFb", "highFb" };
        static constexpr std::array<const char*, 3> gainIds { "lowGain", "midGain", "highGain" };

        for (size_t i = 0; i < 3; ++i)
        {
            auto& r = regionUi[i];
            setupHorizontalSlider (r.msSlider, 1.0, 2000.0, 1.0, 240.0);
            r.msSlider.setTextValueSuffix (" ms");
            r.msSlider.onDragStart = [this] { studio.checkpoint(); };
            r.msSlider.onValueChange = [this, i]
            {
                if (! refreshing)
                    setParamVal (msIds[i], static_cast<float> (regionUi[i].msSlider.getValue()), false);
            };
            addAndMakeVisible (r.msSlider);

            populateSyncBox (r.syncBox);
            r.syncBox.onChange = [this, i]
            {
                if (! refreshing && regionUi[i].syncBox.getSelectedId() > 0)
                    setParamVal (syncIds[i], static_cast<float> (regionUi[i].syncBox.getSelectedId() - 1), true);
            };
            addAndMakeVisible (r.syncBox);

            setupHorizontalSlider (r.fbSlider, 0.0, 90.0, 1.0);
            r.fbSlider.setTextValueSuffix (" %");
            r.fbSlider.onDragStart = [this] { studio.checkpoint(); };
            r.fbSlider.onValueChange = [this, i]
            {
                if (! refreshing)
                    setParamVal (fbIds[i], static_cast<float> (regionUi[i].fbSlider.getValue()), false);
            };
            addAndMakeVisible (r.fbSlider);

            setupHorizontalSlider (r.gainSlider, -24.0, 12.0, 0.5);
            r.gainSlider.setTextValueSuffix (" dB");
            r.gainSlider.onDragStart = [this] { studio.checkpoint(); };
            r.gainSlider.onValueChange = [this, i]
            {
                if (! refreshing)
                    setParamVal (gainIds[i], static_cast<float> (regionUi[i].gainSlider.getValue()), false);
            };
            addAndMakeVisible (r.gainSlider);
        }

        studio.addListener (this);
        refresh();
    }

    MrSpectralDelayView::~MrSpectralDelayView()
    {
        studio.removeListener (this);
    }

    model::Effect* MrSpectralDelayView::effect()
    {
        for (auto& ch : studio.project().mixer)
            for (auto& fx : ch.effects)
                if (fx.id == effectId)
                    return &fx;
        return nullptr;
    }

    const model::Effect* MrSpectralDelayView::effect() const
    {
        for (const auto& ch : studio.project().mixer)
            for (const auto& fx : ch.effects)
                if (fx.id == effectId)
                    return &fx;
        return nullptr;
    }

    float MrSpectralDelayView::paramVal (const char* id) const
    {
        const auto idx = dsp::paramIndex (dsp::EffectType::mrSpectralDelay, id);
        const auto& specs = sd::specs();
        float def = (idx >= 0 && idx < static_cast<int> (specs.size())) ? specs[static_cast<size_t> (idx)].defaultValue : 0.0f;
        if (const auto* fx = effect())
            if (const auto it = fx->params.find (id); it != fx->params.end())
                return it->second;
        return def;
    }

    void MrSpectralDelayView::setParamVal (const char* id, float value, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* fx = effect())
        {
            const auto idx = dsp::paramIndex (dsp::EffectType::mrSpectralDelay, id);
            if (idx >= 0)
            {
                const auto& sp = sd::specs()[static_cast<size_t> (idx)];
                fx->params[id] = std::clamp (value, sp.min, sp.max);
            }
        }
        studio.changed();
    }

    float MrSpectralDelayView::xForHz (double hz) const noexcept
    {
        const double t = std::log (std::clamp (hz, minAxisHz, maxAxisHz) / minAxisHz) / std::log (maxAxisHz / minAxisHz);
        return canvasRect.getX() + static_cast<float> (t) * canvasRect.getWidth();
    }

    double MrSpectralDelayView::hzForX (float x) const noexcept
    {
        const double t = std::clamp (static_cast<double> ((x - canvasRect.getX()) / std::max (1.0f, canvasRect.getWidth())), 0.0, 1.0);
        return minAxisHz * std::pow (maxAxisHz / minAxisHz, t);
    }

    void MrSpectralDelayView::projectChanged()
    {
        refresh();
    }

    void MrSpectralDelayView::refresh()
    {
        refreshing = true;
        const auto* fx = effect();
        const bool byp = fx != nullptr && fx->bypassed;
        bypassBtn.setButtonText (byp ? "Bypassed" : "Active");
        bypassBtn.setToggleState (! byp, juce::dontSendNotification);

        const bool syncOn = paramVal ("sync") >= 0.5f;
        syncBtn.setToggleState (syncOn, juce::dontSendNotification);
        tailBox.setSelectedId (paramVal ("tailPolicy") >= 0.5f ? 2 : 1, juce::dontSendNotification);

        lowMidSlider.setValue (paramVal ("lowMidHz"), juce::dontSendNotification);
        midHighSlider.setValue (paramVal ("midHighHz"), juce::dontSendNotification);
        glideSlider.setValue (paramVal ("glideMs"), juce::dontSendNotification);
        mixSlider.setValue (paramVal ("mix"), juce::dontSendNotification);

        static constexpr std::array<const char*, 3> msIds   { "lowMs", "midMs", "highMs" };
        static constexpr std::array<const char*, 3> syncIds { "lowSync", "midSync", "highSync" };
        static constexpr std::array<const char*, 3> fbIds   { "lowFb", "midFb", "highFb" };
        static constexpr std::array<const char*, 3> gainIds { "lowGain", "midGain", "highGain" };

        for (size_t i = 0; i < 3; ++i)
        {
            regionUi[i].msSlider.setValue (paramVal (msIds[i]), juce::dontSendNotification);
            regionUi[i].syncBox.setSelectedId (static_cast<int> (std::lround (paramVal (syncIds[i]))) + 1, juce::dontSendNotification);
            regionUi[i].fbSlider.setValue (paramVal (fbIds[i]), juce::dontSendNotification);
            regionUi[i].gainSlider.setValue (paramVal (gainIds[i]), juce::dontSendNotification);
            regionUi[i].msSlider.setVisible (! syncOn);
            regionUi[i].syncBox.setVisible (syncOn);
        }

        refreshing = false;
        repaint();
    }

    void MrSpectralDelayView::resized()
    {
        auto b = getLocalBounds();
        auto hdr = b.removeFromTop (42).reduced (12, 8);
        bypassBtn.setBounds (hdr.removeFromRight (76));
        hdr.removeFromRight (6);
        presetsBtn.setBounds (hdr.removeFromRight (74));
        hdr.removeFromRight (8);
        tailBox.setBounds (hdr.removeFromRight (144));
        hdr.removeFromRight (8);
        syncBtn.setBounds (hdr.removeFromRight (92));

        auto body = b.reduced (12, 10);
        canvasRect = body.removeFromTop (158).toFloat();
        body.removeFromTop (10);

        // Global strip: Low/Mid Hz | Mid/High Hz | Glide | Mix
        auto globalRow = body.removeFromTop (24);
        const int gw = (globalRow.getWidth() - 24) / 4;
        auto placeGlobal = [&] (juce::Slider& sl, bool last = false)
        {
            auto cell = last ? globalRow : globalRow.removeFromLeft (gw);
            if (! last) globalRow.removeFromLeft (8);
            cell.removeFromLeft (54);
            sl.setBounds (cell);
        };
        placeGlobal (lowMidSlider);
        placeGlobal (midHighSlider);
        placeGlobal (glideSlider);
        placeGlobal (mixSlider, true);

        body.removeFromTop (12);

        // Three region columns: LOW | MID | HIGH
        const int colW = (body.getWidth() - 16) / 3;
        for (int i = 0; i < 3; ++i)
        {
            auto col = (i == 2) ? body : body.removeFromLeft (colW);
            if (i < 2) body.removeFromLeft (8);
            auto inner = col.reduced (10, 8);
            inner.removeFromTop (22);   // column title

            auto r1 = inner.removeFromTop (24);
            r1.removeFromLeft (46);
            regionUi[static_cast<size_t> (i)].msSlider.setBounds (r1);
            regionUi[static_cast<size_t> (i)].syncBox.setBounds (r1);

            inner.removeFromTop (10);
            auto r2 = inner.removeFromTop (24);
            r2.removeFromLeft (46);
            regionUi[static_cast<size_t> (i)].fbSlider.setBounds (r2);

            inner.removeFromTop (10);
            auto r3 = inner.removeFromTop (24);
            r3.removeFromLeft (46);
            regionUi[static_cast<size_t> (i)].gainSlider.setBounds (r3);
        }
    }

    void MrSpectralDelayView::mouseDown (const juce::MouseEvent& e)
    {
        const auto pt = e.position;
        if (! canvasRect.contains (pt))
            return;
        const float x1 = xForHz (paramVal ("lowMidHz"));
        const float x2 = xForHz (paramVal ("midHighHz"));
        if (std::fabs (pt.x - x1) <= 9.0f)
            dragCrossover = 1;
        else if (std::fabs (pt.x - x2) <= 9.0f)
            dragCrossover = 2;
        else
            dragCrossover = 0;
        dragCheckpointed = false;
    }

    void MrSpectralDelayView::mouseDrag (const juce::MouseEvent& e)
    {
        if (dragCrossover == 0)
            return;
        if (! dragCheckpointed)
        {
            studio.checkpoint();
            dragCheckpointed = true;
        }
        const double hz = hzForX (e.position.x);
        if (dragCrossover == 1)
            setParamVal ("lowMidHz", static_cast<float> (std::clamp (hz, 60.0, 1200.0)), false);
        else if (dragCrossover == 2)
            setParamVal ("midHighHz", static_cast<float> (std::clamp (hz, 1000.0, 12000.0)), false);
    }

    void MrSpectralDelayView::mouseUp (const juce::MouseEvent&)
    {
        dragCrossover = 0;
        dragCheckpointed = false;
    }

    void MrSpectralDelayView::paint (juce::Graphics& g)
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
        g.drawText ("Mr Spectral Delay", header.reduced (14, 0).withTrimmedRight (420), juce::Justification::centredLeft, true);

        // Spectral 3-region delay canvas
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (canvasRect, 5.0f);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (canvasRect, 5.0f, 1.0f);

        const double lowMid = paramVal ("lowMidHz");
        const double midHigh = paramVal ("midHighHz");
        const float xSplit1 = xForHz (lowMid);
        const float xSplit2 = xForHz (midHigh);
        const bool syncOn = paramVal ("sync") >= 0.5f;
        const double bpm = studio.project().bpm > 0.0 ? studio.project().bpm : 120.0;

        const std::array<juce::Colour, 3> regCols { colour::accent, colour::success, colour::warning };
        const std::array<const char*, 3> regNames { "LOW REGION", "MID REGION", "HIGH REGION" };
        const std::array<float, 4> edges { canvasRect.getX() + 1.0f, xSplit1, xSplit2, canvasRect.getRight() - 1.0f };
        const std::array<double, 3> regionMs {
            sd::regionDelayMs (syncOn, paramVal ("lowMs"),  static_cast<int> (std::lround (paramVal ("lowSync"))),  bpm),
            sd::regionDelayMs (syncOn, paramVal ("midMs"),  static_cast<int> (std::lround (paramVal ("midSync"))),  bpm),
            sd::regionDelayMs (syncOn, paramVal ("highMs"), static_cast<int> (std::lround (paramVal ("highSync"))), bpm)
        };
        const std::array<float, 3> regionFb {
            paramVal ("lowFb") * 0.01f, paramVal ("midFb") * 0.01f, paramVal ("highFb") * 0.01f
        };
        const std::array<float, 3> regionGainDb {
            paramVal ("lowGain"), paramVal ("midGain"), paramVal ("highGain")
        };

        for (size_t i = 0; i < 3; ++i)
        {
            const auto zone = juce::Rectangle<float> (edges[i], canvasRect.getY() + 1.0f,
                                                      std::max (4.0f, edges[i + 1] - edges[i]), canvasRect.getHeight() - 2.0f);
            g.setColour (regCols[i].withAlpha (0.09f));
            g.fillRect (zone);

            // Region title + effective ms readout
            g.setColour (regCols[i]);
            g.setFont (font (10.0f, Weight::semibold));
            g.drawText (regNames[i], zone.reduced (8.0f, 6.0f).removeFromTop (14.0f).toNearestInt(), juce::Justification::centredLeft, true);

            g.setColour (colour::textDim);
            g.setFont (monoFont (10.0f));
            g.drawText (juce::String (juce::roundToInt (regionMs[i])) + " ms  |  " + juce::String (juce::roundToInt (regionFb[i] * 100.0f)) + "% fb",
                        zone.reduced (8.0f, 20.0f).removeFromTop (14.0f).toNearestInt(), juce::Justification::centredLeft, true);

            // Visual delay repeat taps along a 1200 ms vertical/horizontal echo ladder inside each region
            const float gainNorm = std::clamp ((regionGainDb[i] + 24.0f) / 36.0f, 0.0f, 1.0f);
            const auto tapArea = zone.reduced (10.0f, 38.0f).withTrimmedBottom (12.0f);
            if (tapArea.getWidth() > 20.0f && tapArea.getHeight() > 20.0f && gainNorm > 0.02f)
            {
                const float maxVisMs = 1500.0f;
                float amp = gainNorm;
                for (int tap = 1; tap <= 8; ++tap)
                {
                    const float tMs = static_cast<float> (regionMs[i]) * static_cast<float> (tap);
                    if (tMs > maxVisMs || amp < 0.04f)
                        break;
                    const float tx = tapArea.getX() + (tMs / maxVisMs) * tapArea.getWidth();
                    const float barH = amp * tapArea.getHeight();
                    g.setColour (regCols[i].withAlpha (std::clamp (0.28f + amp * 0.65f, 0.15f, 0.95f)));
                    g.fillRoundedRectangle (tx - 2.0f, tapArea.getBottom() - barH, 4.0f, barH, 2.0f);
                    amp *= regionFb[i];
                }
            }
        }

        // Draggable crossover vertical lines & Hz pills
        auto drawSplit = [&] (float x, double hz)
        {
            g.setColour (colour::text);
            g.fillRect (juce::Rectangle<float> (x - 0.75f, canvasRect.getY() + 1.0f, 1.5f, canvasRect.getHeight() - 2.0f));
            g.setColour (colour::panel);
            const auto pill = juce::Rectangle<float> (x - 30.0f, canvasRect.getBottom() - 18.0f, 60.0f, 15.0f);
            g.fillRoundedRectangle (pill, 3.0f);
            g.setColour (colour::line);
            g.drawRoundedRectangle (pill, 3.0f, 1.0f);
            g.setColour (colour::text);
            g.setFont (monoFont (9.0f));
            g.drawText (fmtHz (hz), pill.toNearestInt(), juce::Justification::centred, false);
        };
        drawSplit (xSplit1, lowMid);
        drawSplit (xSplit2, midHigh);

        // Global control labels
        auto body = getLocalBounds().withTrimmedTop (42).reduced (12, 10);
        body.removeFromTop (168);
        auto globalRow = body.removeFromTop (24);
        const int gw = (globalRow.getWidth() - 24) / 4;
        g.setFont (font (10.5f, Weight::medium));
        g.setColour (colour::textDim);
        static constexpr std::array<const char*, 4> gLabels { "Low/Mid", "Mid/Hi", "Glide", "Mix" };
        for (int i = 0; i < 4; ++i)
        {
            auto cell = (i == 3) ? globalRow : globalRow.removeFromLeft (gw);
            if (i < 3) globalRow.removeFromLeft (8);
            g.drawText (gLabels[static_cast<size_t> (i)], cell.removeFromLeft (52), juce::Justification::centredLeft, false);
        }

        body.removeFromTop (12);

        // Three region cards
        const int colW = (body.getWidth() - 16) / 3;
        static constexpr std::array<const char*, 3> colTitles { "LOW BAND", "MID BAND", "HIGH BAND" };
        for (int i = 0; i < 3; ++i)
        {
            auto col = (i == 2) ? body : body.removeFromLeft (colW);
            if (i < 2) body.removeFromLeft (8);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (col.toFloat(), 5.0f);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (col.toFloat(), 5.0f, 1.0f);
            g.setColour (regCols[static_cast<size_t> (i)]);
            g.fillRoundedRectangle (col.toFloat().removeFromTop (3.0f), 2.0f);

            auto inner = col.reduced (10, 8);
            g.setFont (font (10.5f, Weight::semibold));
            g.drawText (colTitles[static_cast<size_t> (i)], inner.removeFromTop (22), juce::Justification::centredLeft, false);

            g.setColour (colour::textDim);
            g.setFont (font (10.0f));
            auto r1 = inner.removeFromTop (24);
            g.drawText (syncOn ? "Sync" : "Time", r1.removeFromLeft (44), juce::Justification::centredLeft, false);
            inner.removeFromTop (10);
            auto r2 = inner.removeFromTop (24);
            g.drawText ("Fdbk", r2.removeFromLeft (44), juce::Justification::centredLeft, false);
            inner.removeFromTop (10);
            auto r3 = inner.removeFromTop (24);
            g.drawText ("Gain", r3.removeFromLeft (44), juce::Justification::centredLeft, false);
        }
    }
}
