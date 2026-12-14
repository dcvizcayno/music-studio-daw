#include "MrMultiCompView.h"
#include "EffectPresetView.h"

#include "../SetupSettings.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr float minPlotHz = 20.0f;
        constexpr float maxPlotHz = 20000.0f;
        constexpr float barBaseX = 20.0f;
        constexpr float barBaseW = 640.0f;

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

        juce::String formatHz (float hz)
        {
            return hz >= 1000.0f ? (juce::String (hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz")
                                 : (juce::String (juce::roundToInt (hz)) + " Hz");
        }

        const juce::Colour& bandColourToken (int b) noexcept
        {
            switch (b)
            {
                case 0:  return colour::band3;
                case 1:  return colour::band5;
                default: return colour::band6;
            }
        }

        struct BandParamIds
        {
            const char* thresh;
            const char* ratio;
            const char* attack;
            const char* release;
            const char* makeup;
            const char* solo;
            const char* on;
            const char* title;
            float defThresh;
            float defRatio;
            float defAtk;
            float defRel;
        };

        constexpr std::array<BandParamIds, 3> bandMeta {{
            { "b1Thresh", "b1Ratio", "b1Attack", "b1Release", "b1Makeup", "b1Solo", "b1On", "LOW BAND",  -20.0f, 3.0f, 20.0f, 140.0f },
            { "b2Thresh", "b2Ratio", "b2Attack", "b2Release", "b2Makeup", "b2Solo", "b2On", "MID BAND",  -18.0f, 2.5f, 12.0f, 100.0f },
            { "b3Thresh", "b3Ratio", "b3Attack", "b3Release", "b3Makeup", "b3Solo", "b3On", "HIGH BAND", -22.0f, 2.0f,  5.0f,  80.0f }
        }};
    }

    // -----------------------------------------------------------------------------------------
    struct MrMultiCompView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrMultiCompView& o) : owner (o)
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrMultiCompView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrMultiCompView::baseHeight);
            const float next = MrMultiCompView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrMultiCompView::defaultScale);
        }

        MrMultiCompView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    float MrMultiCompView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrMultiCompDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrMultiCompView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrMultiCompDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrMultiCompView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrMultiCompDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrMultiCompView::MrMultiCompView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        powerButton.setClickingTogglesState (false);
        powerButton.setTooltip ("Toggle Mr MultiComp active or bypassed");
        powerButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (powerButton);

        presetsButton.setTooltip ("Browse Mr MultiComp presets or save your own");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        outNumber.setCaption ("OUT");
        outNumber.setSuffix (" dB");
        outNumber.setTooltip ("Global output trim (-12 to +12 dB)");
        outNumber.onGestureStart = [this] { studio.checkpoint(); };
        outNumber.onChange = [this] (double v)
        {
            edit ([v] (model::Effect& e) { e.params["output"] = static_cast<float> (v); }, false);
        };
        addAndMakeVisible (outNumber);

        mixNumber.setCaption ("MIX");
        mixNumber.setSuffix ("%");
        mixNumber.setTooltip ("Global wet/dry blend (0% = exact dry)");
        mixNumber.onGestureStart = [this] { studio.checkpoint(); };
        mixNumber.onChange = [this] (double v)
        {
            edit ([v] (model::Effect& e) { e.params["mix"] = static_cast<float> (v * 0.01); }, false);
        };
        addAndMakeVisible (mixNumber);

        for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
        {
            const auto& m = bandMeta[static_cast<size_t> (b)];
            const auto& col = bandColourToken (b);
            auto& w = bands[static_cast<size_t> (b)];

            w.thresh  = std::make_unique<ui::Knob> (-60.0, 0.0, m.defThresh, col);
            w.ratio   = std::make_unique<ui::Knob> (1.0, 20.0, m.defRatio, col);
            w.attack  = std::make_unique<ui::Knob> (0.5, 100.0, m.defAtk, col);
            w.release = std::make_unique<ui::Knob> (10.0, 1000.0, m.defRel, col);
            w.makeup  = std::make_unique<ui::Knob> (-12.0, 18.0, 0.0, col);
            w.solo    = std::make_unique<ui::PillToggle> ("S", colour::warning);
            w.on      = std::make_unique<ui::PillToggle> ("ON", colour::success);

            w.ratio->setSkewFactorFromMidPoint (std::sqrt (1.0 * 20.0));
            w.attack->setSkewFactorFromMidPoint (std::sqrt (0.5 * 100.0));
            w.release->setSkewFactorFromMidPoint (std::sqrt (10.0 * 1000.0));

            w.thresh->setTooltip (juce::String (m.title) + " threshold (-60 to 0 dB)");
            w.ratio->setTooltip (juce::String (m.title) + " ratio (1:1 to 20:1)");
            w.attack->setTooltip (juce::String (m.title) + " attack (0.5 to 100 ms)");
            w.release->setTooltip (juce::String (m.title) + " release (10 to 1000 ms)");
            w.makeup->setTooltip (juce::String (m.title) + " makeup gain (-12 to +18 dB)");
            w.solo->setTooltip ("Solo " + juce::String (m.title));
            w.on->setTooltip ("Enable or bypass " + juce::String (m.title) + " compression");

            wireKnob (*w.thresh,  m.thresh);
            wireKnob (*w.ratio,   m.ratio);
            wireKnob (*w.attack,  m.attack);
            wireKnob (*w.release, m.release);
            wireKnob (*w.makeup,  m.makeup);
            wireToggle (*w.solo,  m.solo);
            wireToggle (*w.on,    m.on);
        }

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrMultiCompView::~MrMultiCompView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrMultiCompView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    int MrMultiCompView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrMultiCompView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    void MrMultiCompView::wireKnob (ui::Knob& knob, const char* paramId)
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

    void MrMultiCompView::wireToggle (ui::PillToggle& btn, const char* paramId)
    {
        btn.setClickingTogglesState (false);
        btn.onClick = [this, &btn, paramId]
        {
            const float next = btn.getToggleState() ? 0.0f : 1.0f;
            edit ([paramId, next] (model::Effect& e) { e.params[paramId] = next; }, true);
        };
        addAndMakeVisible (btn);
    }

    void MrMultiCompView::projectChanged()
    {
        refresh();
    }

    void MrMultiCompView::refresh()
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

        xoverLowHz  = std::clamp (readParam ("xoverLow",  120.0f),  40.0f,  1000.0f);
        xoverHighHz = std::clamp (readParam ("xoverHigh", 2500.0f), 800.0f, 12000.0f);
        if (xoverHighHz < xoverLowHz * 1.5f)
            xoverHighHz = std::min (12000.0f, xoverLowHz * 1.5f);

        if (! outNumber.isEditing())
            outNumber.setValue (readParam ("output", 0.0f), false);
        if (! mixNumber.isEditing())
            mixNumber.setValue (readParam ("mix", 1.0f) * 100.0f, false);

        for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
        {
            const auto& m = bandMeta[static_cast<size_t> (b)];
            auto& w = bands[static_cast<size_t> (b)];
            auto setK = [&] (ui::Knob& k, const char* id, float def)
            {
                if (! k.isMouseButtonDown())
                    k.setValue (readParam (id, def), juce::dontSendNotification);
            };
            setK (*w.thresh,  m.thresh,  m.defThresh);
            setK (*w.ratio,   m.ratio,   m.defRatio);
            setK (*w.attack,  m.attack,  m.defAtk);
            setK (*w.release, m.release, m.defRel);
            setK (*w.makeup,  m.makeup,  0.0f);

            const bool isSolo = readParam (m.solo, 0.0f) >= 0.5f;
            const bool isOn   = readParam (m.on,   1.0f) >= 0.5f;
            w.solo->setToggleState (isSolo, juce::dontSendNotification);
            w.on->setToggleState (isOn, juce::dontSendNotification);
            w.on->setButtonText (isOn ? "ON" : "BYP");

            const float alpha = bypassed ? 0.45f : (isOn ? 1.0f : 0.55f);
            w.thresh->setAlpha (alpha);
            w.ratio->setAlpha (alpha);
            w.attack->setAlpha (alpha);
            w.release->setAlpha (alpha);
            w.makeup->setAlpha (alpha);
            w.solo->setAlpha (bypassed ? 0.45f : 1.0f);
            w.on->setAlpha (bypassed ? 0.45f : 1.0f);
        }
        repaint();
    }

    void MrMultiCompView::timerCallback()
    {
        bool dirty = false;
        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
            {
                const float now = bypassed ? 0.0f : dsp::mrMultiComp::bandGainReductionDb (*fx, b);
                auto& cur = bandGr[static_cast<size_t> (b)];
                const float next = now < cur ? now : cur + (now - cur) * 0.25f;
                const float snapped = std::fabs (next) < 0.02f ? 0.0f : next;
                if (std::fabs (snapped - cur) > 0.01f)
                {
                    cur = snapped;
                    dirty = true;
                }
            }
        }
        else
        {
            for (auto& g : bandGr)
                if (g != 0.0f) { g = 0.0f; dirty = true; }
        }
        if (dirty)
            repaint();
    }

    float MrMultiCompView::freqToBarX (float hz, float ox, float s) const noexcept
    {
        const float clamped = std::clamp (hz, minPlotHz, maxPlotHz);
        const float norm = std::log (clamped / minPlotHz) / std::log (maxPlotHz / minPlotHz);
        return ox + (barBaseX + norm * barBaseW) * s;
    }

    float MrMultiCompView::barXToFreq (float px, float ox, float s) const noexcept
    {
        const float norm = std::clamp (((px - ox) / std::max (0.1f, s) - barBaseX) / barBaseW, 0.0f, 1.0f);
        return minPlotHz * std::pow (maxPlotHz / minPlotHz, norm);
    }

    int MrMultiCompView::hitTestXover (juce::Point<int> p) const noexcept
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;
        const float yTop = oy + 42.0f * s;
        const float yBot = oy + 86.0f * s;
        if (static_cast<float> (p.y) < yTop || static_cast<float> (p.y) > yBot)
            return -1;
        const float hitR = std::max (6.0f, 9.0f * s);
        const float xLow  = freqToBarX (xoverLowHz, ox, s);
        const float xHigh = freqToBarX (xoverHighHz, ox, s);
        const float dLow  = std::fabs (static_cast<float> (p.x) - xLow);
        const float dHigh = std::fabs (static_cast<float> (p.x) - xHigh);
        if (dLow <= hitR && dLow <= dHigh)
            return 0;
        if (dHigh <= hitR)
            return 1;
        return -1;
    }

    void MrMultiCompView::mouseMove (const juce::MouseEvent& e)
    {
        setMouseCursor (hitTestXover (e.getPosition()) >= 0 ? juce::MouseCursor::LeftRightResizeCursor
                                                           : juce::MouseCursor::NormalCursor);
    }

    void MrMultiCompView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
        {
            showScaleMenu (e.getScreenPosition());
            return;
        }
        dragXover = hitTestXover (e.getPosition());
        if (dragXover >= 0)
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId,
                                      dragXover == 0 ? "xoverLow" : "xoverHigh", true);
        }
    }

    void MrMultiCompView::mouseDrag (const juce::MouseEvent& e)
    {
        if (dragXover < 0)
            return;
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;
        const float hz = barXToFreq (static_cast<float> (e.x), ox, s);
        if (dragXover == 0)
        {
            const float clamped = std::clamp (hz, 40.0f, std::min (1000.0f, xoverHighHz / 1.5f));
            edit ([clamped] (model::Effect& fx) { fx.params["xoverLow"] = clamped; }, false);
        }
        else
        {
            const float clamped = std::clamp (hz, std::max (800.0f, xoverLowHz * 1.5f), 12000.0f);
            edit ([clamped] (model::Effect& fx) { fx.params["xoverHigh"] = clamped; }, false);
        }
    }

    void MrMultiCompView::mouseUp (const juce::MouseEvent&)
    {
        if (dragXover >= 0)
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId,
                                      dragXover == 0 ? "xoverLow" : "xoverHigh", false);
            dragXover = -1;
        }
    }

    void MrMultiCompView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        const int hit = hitTestXover (e.getPosition());
        if (hit == 0)
            edit ([] (model::Effect& fx) { fx.params["xoverLow"] = 120.0f; }, true);
        else if (hit == 1)
            edit ([] (model::Effect& fx) { fx.params["xoverHigh"] = 2500.0f; }, true);
    }

    void MrMultiCompView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set current size as default for Mr MultiComp");
        menu.addItem (1002, "Reset Mr MultiComp default size (100%)");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrMultiCompView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrMultiCompView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrMultiCompView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrMultiCompView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrMultiCompView::paint (juce::Graphics& g)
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
        g.drawFittedText ("Mr MultiComp", scaledRect (ox, oy, s, 14.0f, 6.0f, 108.0f, 20.0f), juce::Justification::centredLeft, 1, 0.75f);

        g.setColour (colour::textFaint);
        g.setFont (font (std::max (7.0f, 10.0f * s)));
        g.drawFittedText ("3-Band LR4 Multiband Compressor",
                          scaledRect (ox, oy, s, 122.0f, 7.0f, 210.0f, 18.0f), juce::Justification::centredLeft, 1, 0.7f);

        // Interactive Crossover Bar
        auto barOuter = scaledRectF (ox, oy, s, 14.0f, 42.0f, 652.0f, 44.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (barOuter, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (barOuter, size::radius * s, 1.0f);

        const float xLeft  = ox + barBaseX * s;
        const float xRight = ox + (barBaseX + barBaseW) * s;
        const float xLow   = freqToBarX (xoverLowHz, ox, s);
        const float xHigh  = freqToBarX (xoverHighHz, ox, s);
        const float bandY  = oy + 48.0f * s;
        const float bandH  = 32.0f * s;

        auto drawSegment = [&] (float x0, float x1, const juce::Colour& col, const juce::String& label)
        {
            const juce::Rectangle<float> seg { x0 + 1.5f * s, bandY, std::max (4.0f, x1 - x0 - 3.0f * s), bandH };
            g.setColour (col.withAlpha (0.16f * dimAlpha));
            g.fillRoundedRectangle (seg, 4.0f * s);
            g.setColour (col.withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::max (7.0f, 10.5f * s), Weight::semibold));
            g.drawFittedText (label, seg.toNearestInt().reduced (2, 0), juce::Justification::centred, 1, 0.65f);
        };

        drawSegment (xLeft, xLow,  bandColourToken (0), "LOW"  + middot() + "< " + formatHz (xoverLowHz));
        drawSegment (xLow,  xHigh, bandColourToken (1), "MID"  + middot() + formatHz (xoverLowHz) + " - " + formatHz (xoverHighHz));
        drawSegment (xHigh, xRight, bandColourToken (2), "HIGH" + middot() + "> " + formatHz (xoverHighHz));

        g.setColour (bandColourToken (0).withMultipliedAlpha (dimAlpha));
        g.drawLine (xLow,  oy + 44.0f * s, xLow,  oy + 84.0f * s, std::max (1.5f, 2.2f * s));
        g.setColour (bandColourToken (2).withMultipliedAlpha (dimAlpha));
        g.drawLine (xHigh, oy + 44.0f * s, xHigh, oy + 84.0f * s, std::max (1.5f, 2.2f * s));

        // Three Band Strips
        constexpr std::array<float, 3> stripX { 14.0f, 234.0f, 454.0f };
        for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
        {
            const float bx = stripX[static_cast<size_t> (b)];
            const auto& col = bandColourToken (b);
            const auto& w = bands[static_cast<size_t> (b)];
            const float bandAlpha = bypassed ? 0.45f : (w.on->getToggleState() ? 1.0f : 0.55f);

            auto card = scaledRectF (ox, oy, s, bx, 96.0f, 212.0f, 202.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (card, size::radius * s);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (card, size::radius * s, 1.0f);

            g.setColour (col.withAlpha (bypassed ? 0.35f : 0.90f));
            g.fillRoundedRectangle (scaledRectF (ox, oy, s, bx, 96.0f, 212.0f, 4.0f), 2.0f * s);

            g.setColour (col.withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::max (7.0f, 10.5f * s), Weight::semibold));
            g.drawFittedText (bandMeta[static_cast<size_t> (b)].title,
                              scaledRect (ox, oy, s, bx + 10.0f, 105.0f, 108.0f, 16.0f), juce::Justification::centredLeft, 1, 0.75f);

            // Vertical GR meter on right side of strip
            auto grTrack = scaledRectF (ox, oy, s, bx + 184.0f, 132.0f, 16.0f, 140.0f);
            g.setColour (colour::meterTrack);
            g.fillRoundedRectangle (grTrack, 3.0f * s);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (grTrack, 3.0f * s, 1.0f);

            const float gr = bandGr[static_cast<size_t> (b)];
            if (! bypassed && gr < -0.02f)
            {
                const float norm = juce::jlimit (0.0f, 1.0f, -gr / 18.0f);
                g.setColour (col.withAlpha (0.9f));
                g.fillRoundedRectangle (grTrack.withHeight (grTrack.getHeight() * norm), 2.0f * s);
            }

            g.setColour (colour::textDim.withMultipliedAlpha (bandAlpha));
            g.setFont (monoFont (std::max (6.5f, 8.5f * s)));
            const juce::String grLabel = (! bypassed && gr < -0.05f) ? juce::String (gr, 1) : "0.0";
            g.drawFittedText (grLabel, scaledRect (ox, oy, s, bx + 174.0f, 276.0f, 34.0f, 14.0f), juce::Justification::centred, 1);

            auto drawK = [&] (float cx, float topY, float botY, float wSpan, const juce::String& lbl, const juce::String& val)
            {
                g.setColour (colour::textDim.withMultipliedAlpha (bandAlpha));
                g.setFont (font (std::max (6.0f, 8.8f * s), Weight::semibold));
                g.drawFittedText (lbl, scaledRect (ox, oy, s, cx - wSpan * 0.5f, topY, wSpan, 13.0f), juce::Justification::centred, 1, 0.7f);

                g.setColour (colour::text.withMultipliedAlpha (bandAlpha));
                g.setFont (monoFont (std::max (6.5f, 9.2f * s)));
                g.drawFittedText (val, scaledRect (ox, oy, s, cx - wSpan * 0.5f, botY, wSpan, 14.0f), juce::Justification::centred, 1, 0.7f);
            };

            drawK (bx + 48.0f,  132.0f, 184.0f, 70.0f, "THRESH", juce::String (w.thresh->getValue(), 1) + " dB");
            drawK (bx + 126.0f, 132.0f, 184.0f, 70.0f, "RATIO",  juce::String (w.ratio->getValue(), 1) + ":1");

            const double atk = w.attack->getValue();
            const double rel = w.release->getValue();
            const double mk  = w.makeup->getValue();
            drawK (bx + 36.0f,  212.0f, 260.0f, 52.0f, "ATK",  juce::String (atk, atk < 10.0 ? 1 : 0) + " ms");
            drawK (bx + 92.0f,  212.0f, 260.0f, 52.0f, "REL",  juce::String (juce::roundToInt (rel)) + " ms");
            drawK (bx + 148.0f, 212.0f, 260.0f, 52.0f, "GAIN", (mk > 0.05 ? "+" : "") + juce::String (mk, 1));
        }

        if (draggingScale)
        {
            auto badge = scaledRectF (ox, oy, s, 308.0f, 7.0f, 64.0f, 18.0f);
            g.setColour (colour::accent);
            g.fillRoundedRectangle (badge, size::radiusSmall * s);
            g.setColour (colour::onAccent);
            g.setFont (monoFont (std::max (7.5f, 10.5f * s)));
            g.drawFittedText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                              badge.toNearestInt(), juce::Justification::centred, 1);
        }
    }

    void MrMultiCompView::resized()
    {
        const float s = currentScale();
        const float drawW = static_cast<float> (baseWidth) * s;
        const float drawH = static_cast<float> (baseHeight) * s;
        const float ox = (static_cast<float> (getWidth()) - drawW) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - drawH) * 0.5f;

        outNumber.setBounds (scaledRect (ox, oy, s, 354.0f, 6.0f, 80.0f, 20.0f));
        mixNumber.setBounds (scaledRect (ox, oy, s, 440.0f, 6.0f, 76.0f, 20.0f));
        presetsButton.setBounds (scaledRect (ox, oy, s, 524.0f, 6.0f, 62.0f, 20.0f));
        powerButton.setBounds (scaledRect (ox, oy, s, 594.0f, 6.0f, 74.0f, 20.0f));

        constexpr std::array<float, 3> stripX { 14.0f, 234.0f, 454.0f };
        for (int b = 0; b < dsp::mrMultiComp::numBands; ++b)
        {
            const float bx = stripX[static_cast<size_t> (b)];
            auto& w = bands[static_cast<size_t> (b)];
            w.solo->setBounds (scaledRect (ox, oy, s, bx + 124.0f, 104.0f, 34.0f, 18.0f));
            w.on->setBounds   (scaledRect (ox, oy, s, bx + 164.0f, 104.0f, 38.0f, 18.0f));

            w.thresh->setBounds  (scaledRect (ox, oy, s, bx + 28.0f,  145.0f, 40.0f, 40.0f));
            w.ratio->setBounds   (scaledRect (ox, oy, s, bx + 106.0f, 145.0f, 40.0f, 40.0f));
            w.attack->setBounds  (scaledRect (ox, oy, s, bx + 19.0f,  225.0f, 34.0f, 34.0f));
            w.release->setBounds (scaledRect (ox, oy, s, bx + 75.0f,  225.0f, 34.0f, 34.0f));
            w.makeup->setBounds  (scaledRect (ox, oy, s, bx + 131.0f, 225.0f, 34.0f, 34.0f));
        }

        const int grip = std::max (14, juce::roundToInt (18.0f * s));
        resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
    }
}
