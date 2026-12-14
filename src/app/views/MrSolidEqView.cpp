#include "MrSolidEqView.h"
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

        juce::String formatDb (double v)
        {
            return (v > 0.05 ? "+" : "") + juce::String (v, 1) + " dB";
        }

        juce::String formatFreq (double hz)
        {
            if (hz >= 1000.0)
                return juce::String (hz / 1000.0, hz >= 10000.0 ? 1 : 2) + " kHz";
            return juce::String (juce::roundToInt (hz)) + " Hz";
        }
    }

    // -----------------------------------------------------------------------------------------
    struct MrSolidEqView::MrOsLogoButton final : public juce::Button
    {
        explicit MrOsLogoButton (MrSolidEqView& o) : juce::Button ("Mr 4x OS"), owner (o)
        {
            setTooltip ("Original Mr Logo Switch: click to toggle 1x (0 smp) / 4x Oversampling (16 smp APDC).");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const float s = owner.currentScale();
            const auto r = getLocalBounds().toFloat().reduced (1.0f);
            const bool is4x = owner.oversampleOn;
            const float alpha = owner.bypassed ? 0.45f : 1.0f;

            const auto fillCol = is4x
                ? colour::danger.withAlpha ((down ? 0.28f : (highlighted ? 0.24f : 0.18f)) * alpha)
                : (down ? colour::control.darker (0.1f) : (highlighted ? colour::control.brighter (0.06f) : colour::control)).withAlpha (alpha);
            const auto strokeCol = (is4x ? colour::danger : colour::lineStrong).withAlpha (alpha);

            g.setColour (fillCol);
            g.fillRoundedRectangle (r, 6.0f * s);
            g.setColour (strokeCol);
            g.drawRoundedRectangle (r, 6.0f * s, (is4x ? 1.6f : 1.1f) * s);

            // Original Mr logo mark on the left
            g.setColour ((is4x ? colour::danger : colour::textDim).withAlpha (alpha));
            g.setFont (font (16.5f * s, Weight::semibold));
            g.drawText ("Mr", r.withWidth (48.0f * s).toNearestInt(), juce::Justification::centred, false);

            // Mode & APDC text on the right (never relies on color alone)
            auto rightArea = r.withTrimmedLeft (46.0f * s).reduced (4.0f * s, 5.0f * s);
            g.setColour (colour::text.withAlpha (alpha));
            g.setFont (font (10.0f * s, Weight::semibold));
            g.drawText (is4x ? "4x OS ON" : "1x OS",
                        rightArea.removeFromTop (rightArea.getHeight() * 0.54f).toNearestInt(),
                        juce::Justification::centred, false);

            g.setColour (colour::textDim.withAlpha (alpha));
            g.setFont (monoFont (8.4f * s));
            g.drawText (is4x ? "16 smp APDC" : "0 smp", rightArea.toNearestInt(), juce::Justification::centred, false);
        }

        MrSolidEqView& owner;
    };

    // -----------------------------------------------------------------------------------------
    struct MrSolidEqView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrSolidEqView& o) : owner (o)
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrSolidEqView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrSolidEqView::baseHeight);
            const float next = MrSolidEqView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrSolidEqView::defaultScale);
        }

        MrSolidEqView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    float MrSolidEqView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrSolidEqDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrSolidEqView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrSolidEqDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrSolidEqView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrSolidEqDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrSolidEqView::MrSolidEqView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        powerButton.setClickingTogglesState (false);
        powerButton.setTooltip ("Toggle Mr Solid-EQ active or bypassed");
        powerButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (powerButton);

        presetsButton.setTooltip ("Browse Mr Solid-EQ console presets or save your own");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        brownButton.setClickingTogglesState (false);
        brownButton.setTooltip ("Brown curve mode: broad musical console shelves & proportional-Q bells");
        brownButton.onClick = [this] { edit ([] (model::Effect& e) { e.params["mode"] = 0.0f; }, true); };
        addAndMakeVisible (brownButton);

        blackButton.setClickingTogglesState (false);
        blackButton.setTooltip ("Black curve mode: tighter, punchier console shelves & steeper proportional-Q");
        blackButton.onClick = [this] { edit ([] (model::Effect& e) { e.params["mode"] = 1.0f; }, true); };
        addAndMakeVisible (blackButton);

        lfBellButton.setClickingTogglesState (false);
        lfBellButton.setTooltip ("Switch LF band between Shelf and Bell mode");
        lfBellButton.onClick = [this]
        {
            const float next = lfBellOn ? 0.0f : 1.0f;
            edit ([next] (model::Effect& e) { e.params["lfBell"] = next; }, true);
        };
        addAndMakeVisible (lfBellButton);

        hfBellButton.setClickingTogglesState (false);
        hfBellButton.setTooltip ("Switch HF band between Shelf and Bell mode");
        hfBellButton.onClick = [this]
        {
            const float next = hfBellOn ? 0.0f : 1.0f;
            edit ([next] (model::Effect& e) { e.params["hfBell"] = next; }, true);
        };
        addAndMakeVisible (hfBellButton);

        mrLogoOsButton = std::make_unique<MrOsLogoButton> (*this);
        mrLogoOsButton->onClick = [this]
        {
            const float next = oversampleOn ? 0.0f : 1.0f;
            edit ([next] (model::Effect& e) { e.params["oversample"] = next; }, true);
        };
        addAndMakeVisible (*mrLogoOsButton);

        hpfKnob.setSkewFactorFromMidPoint (std::sqrt (20.0 * 350.0));
        lpfKnob.setSkewFactorFromMidPoint (std::sqrt (3000.0 * 20000.0));
        lfFreqKnob.setSkewFactorFromMidPoint (std::sqrt (30.0 * 450.0));
        lmfFreqKnob.setSkewFactorFromMidPoint (std::sqrt (200.0 * 2500.0));
        lmfQKnob.setSkewFactorFromMidPoint (std::sqrt (0.4 * 4.0));
        hmfFreqKnob.setSkewFactorFromMidPoint (std::sqrt (600.0 * 7000.0));
        hmfQKnob.setSkewFactorFromMidPoint (std::sqrt (0.4 * 4.0));
        hfFreqKnob.setSkewFactorFromMidPoint (std::sqrt (1500.0 * 16000.0));

        hpfKnob.setTooltip ("18 dB/oct console high-pass filter (20 Hz = Off up to 350 Hz)");
        lpfKnob.setTooltip ("12 dB/oct console low-pass filter (3 kHz to 20 kHz = Off)");
        driveKnob.setTooltip ("Gain-compensated console analog input drive (0 to +18 dB)");
        outputKnob.setTooltip ("Clean output trim (-18 to +18 dB)");
        lfGainKnob.setTooltip ("LF Band gain (-15 to +15 dB)");
        lfFreqKnob.setTooltip ("LF Band frequency (30 to 450 Hz)");
        lmfGainKnob.setTooltip ("LMF Band gain (-15 to +15 dB)");
        lmfFreqKnob.setTooltip ("LMF Band frequency (200 to 2500 Hz)");
        lmfQKnob.setTooltip ("LMF Band Q factor (0.4 to 4.0)");
        hmfGainKnob.setTooltip ("HMF Band gain (-15 to +15 dB)");
        hmfFreqKnob.setTooltip ("HMF Band frequency (600 to 7000 Hz)");
        hmfQKnob.setTooltip ("HMF Band Q factor (0.4 to 4.0)");
        hfGainKnob.setTooltip ("HF Band gain (-15 to +15 dB)");
        hfFreqKnob.setTooltip ("HF Band frequency (1.5 to 16 kHz)");

        wireKnob (hpfKnob,     "hpfHz");
        wireKnob (lpfKnob,     "lpfHz");
        wireKnob (driveKnob,   "driveDb");
        wireKnob (outputKnob,  "outputDb");
        wireKnob (lfGainKnob,  "lfGain");
        wireKnob (lfFreqKnob,  "lfFreq");
        wireKnob (lmfGainKnob, "lmfGain");
        wireKnob (lmfFreqKnob, "lmfFreq");
        wireKnob (lmfQKnob,    "lmfQ");
        wireKnob (hmfGainKnob, "hmfGain");
        wireKnob (hmfFreqKnob, "hmfFreq");
        wireKnob (hmfQKnob,    "hmfQ");
        wireKnob (hfGainKnob,  "hfGain");
        wireKnob (hfFreqKnob,  "hfFreq");

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
    }

    MrSolidEqView::~MrSolidEqView()
    {
        studio.removeListener (this);
    }

    model::Effect* MrSolidEqView::effect() { return studio.project().findEffect (effectId); }

    int MrSolidEqView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrSolidEqView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrSolidEqView::wireKnob (ui::Knob& knob, const char* paramId)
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

    void MrSolidEqView::projectChanged()
    {
        refresh();
    }

    void MrSolidEqView::refresh()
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

        blackMode = readParam ("mode", 0.0f) >= 0.5f;
        brownButton.setToggleState (! blackMode, juce::dontSendNotification);
        blackButton.setToggleState (blackMode, juce::dontSendNotification);

        lfBellOn = readParam ("lfBell", 0.0f) >= 0.5f;
        lfBellButton.setToggleState (lfBellOn, juce::dontSendNotification);
        lfBellButton.setButtonText (lfBellOn ? "BELL" : "SHELF");

        hfBellOn = readParam ("hfBell", 0.0f) >= 0.5f;
        hfBellButton.setToggleState (hfBellOn, juce::dontSendNotification);
        hfBellButton.setButtonText (hfBellOn ? "BELL" : "SHELF");

        oversampleOn = readParam ("oversample", 0.0f) >= 0.5f;

        auto setIdle = [&] (ui::Knob& k, const char* id, float def)
        {
            if (! k.isMouseButtonDown())
                k.setValue (readParam (id, def), juce::dontSendNotification);
        };
        setIdle (hpfKnob,     "hpfHz",   20.0f);
        setIdle (lpfKnob,     "lpfHz",   20000.0f);
        setIdle (driveKnob,   "driveDb", 0.0f);
        setIdle (outputKnob,  "outputDb", 0.0f);
        setIdle (lfGainKnob,  "lfGain",  0.0f);
        setIdle (lfFreqKnob,  "lfFreq",  80.0f);
        setIdle (lmfGainKnob, "lmfGain", 0.0f);
        setIdle (lmfFreqKnob, "lmfFreq", 500.0f);
        setIdle (lmfQKnob,    "lmfQ",    1.2f);
        setIdle (hmfGainKnob, "hmfGain", 0.0f);
        setIdle (hmfFreqKnob, "hmfFreq", 2500.0f);
        setIdle (hmfQKnob,    "hmfQ",    1.2f);
        setIdle (hfGainKnob,  "hfGain",  0.0f);
        setIdle (hfFreqKnob,  "hfFreq",  10000.0f);

        const float alpha = bypassed ? 0.45f : 1.0f;
        for (auto* k : { &hpfKnob, &lpfKnob, &driveKnob, &outputKnob,
                         &lfGainKnob, &lfFreqKnob, &lmfGainKnob, &lmfFreqKnob, &lmfQKnob,
                         &hmfGainKnob, &hmfFreqKnob, &hmfQKnob, &hfGainKnob, &hfFreqKnob })
            k->setAlpha (alpha);
        for (auto* b : { &brownButton, &blackButton, &lfBellButton, &hfBellButton })
            b->setAlpha (alpha);
        if (mrLogoOsButton != nullptr)
            mrLogoOsButton->repaint();
        repaint();
    }

    void MrSolidEqView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set current size as default for Mr Solid-EQ");
        menu.addItem (1002, "Reset Mr Solid-EQ default size (100%)");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrSolidEqView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrSolidEqView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrSolidEqView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrSolidEqView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrSolidEqView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    void MrSolidEqView::resized()
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        presetsButton.setBounds (scaledRect (ox, oy, s, 524.0f, 6.0f, 62.0f, 20.0f));
        powerButton.setBounds   (scaledRect (ox, oy, s, 594.0f, 6.0f, 74.0f, 20.0f));

        // Top mode / filter / drive / Mr logo 4x OS strip
        brownButton.setBounds (scaledRect (ox, oy, s, 24.0f,  52.0f, 74.0f, 22.0f));
        blackButton.setBounds (scaledRect (ox, oy, s, 104.0f, 52.0f, 74.0f, 22.0f));

        const float dTop = 32.0f;
        const float topY = 73.0f;
        hpfKnob.setBounds    (scaledRect (ox, oy, s, 236.0f - dTop * 0.5f, topY - dTop * 0.5f, dTop, dTop));
        lpfKnob.setBounds    (scaledRect (ox, oy, s, 310.0f - dTop * 0.5f, topY - dTop * 0.5f, dTop, dTop));
        driveKnob.setBounds  (scaledRect (ox, oy, s, 392.0f - dTop * 0.5f, topY - dTop * 0.5f, dTop, dTop));
        outputKnob.setBounds (scaledRect (ox, oy, s, 470.0f - dTop * 0.5f, topY - dTop * 0.5f, dTop, dTop));

        if (mrLogoOsButton != nullptr)
            mrLogoOsButton->setBounds (scaledRect (ox, oy, s, 526.0f, 48.0f, 130.0f, 50.0f));

        // 4 equal band columns: x = 14, 180, 346, 512 (width 154)
        const float bx[4] = { 14.0f, 180.0f, 346.0f, 512.0f };
        const float dGain = 42.0f;
        const float dSub  = 34.0f;

        lfGainKnob.setBounds   (scaledRect (ox, oy, s, bx[0] + 77.0f  - dGain * 0.5f, 174.0f - dGain * 0.5f, dGain, dGain));
        lfFreqKnob.setBounds   (scaledRect (ox, oy, s, bx[0] + 42.0f  - dSub  * 0.5f, 246.0f - dSub  * 0.5f, dSub,  dSub));
        lfBellButton.setBounds (scaledRect (ox, oy, s, bx[0] + 86.0f, 236.0f, 56.0f, 22.0f));

        lmfGainKnob.setBounds  (scaledRect (ox, oy, s, bx[1] + 77.0f  - dGain * 0.5f, 174.0f - dGain * 0.5f, dGain, dGain));
        lmfFreqKnob.setBounds  (scaledRect (ox, oy, s, bx[1] + 42.0f  - dSub  * 0.5f, 246.0f - dSub  * 0.5f, dSub,  dSub));
        lmfQKnob.setBounds     (scaledRect (ox, oy, s, bx[1] + 114.0f - dSub  * 0.5f, 246.0f - dSub  * 0.5f, dSub,  dSub));

        hmfGainKnob.setBounds  (scaledRect (ox, oy, s, bx[2] + 77.0f  - dGain * 0.5f, 174.0f - dGain * 0.5f, dGain, dGain));
        hmfFreqKnob.setBounds  (scaledRect (ox, oy, s, bx[2] + 42.0f  - dSub  * 0.5f, 246.0f - dSub  * 0.5f, dSub,  dSub));
        hmfQKnob.setBounds     (scaledRect (ox, oy, s, bx[2] + 114.0f - dSub  * 0.5f, 246.0f - dSub  * 0.5f, dSub,  dSub));

        hfGainKnob.setBounds   (scaledRect (ox, oy, s, bx[3] + 77.0f  - dGain * 0.5f, 174.0f - dGain * 0.5f, dGain, dGain));
        hfFreqKnob.setBounds   (scaledRect (ox, oy, s, bx[3] + 42.0f  - dSub  * 0.5f, 246.0f - dSub  * 0.5f, dSub,  dSub));
        hfBellButton.setBounds (scaledRect (ox, oy, s, bx[3] + 86.0f, 236.0f, 56.0f, 22.0f));

        if (resizeHandle != nullptr)
        {
            const int grip = std::max (14, juce::roundToInt (18.0f * s));
            resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
        }
    }

    void MrSolidEqView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);

        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        // Header bar
        const auto header = scaledRectF (ox, oy, s, 0.0f, 0.0f, static_cast<float> (baseWidth), 32.0f);
        g.setColour (colour::raised);
        g.fillRect (header);
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (header.getBottom()), header.getX(), header.getRight());

        g.setColour (colour::text);
        g.setFont (font (13.0f * s, Weight::semibold));
        g.drawText ("Mr Solid-EQ", scaledRect (ox, oy, s, 14.0f, 4.0f, 94.0f, 24.0f), juce::Justification::centredLeft, false);

        g.setColour (colour::textFaint);
        g.setFont (font (10.5f * s, Weight::regular));
        g.drawText ("4-Band Console EQ" + middot() + "Brown / Black" + middot() + "1x / 4x OS",
                    scaledRect (ox, oy, s, 106.0f, 4.0f, 400.0f, 24.0f), juce::Justification::centredLeft, true);

        const float bodyAlpha = bypassed ? 0.45f : 1.0f;

        // Top control strip
        const auto strip = scaledRectF (ox, oy, s, 14.0f, 42.0f, 652.0f, 62.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (strip, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (strip, 6.0f * s, 1.0f);

        g.setColour (colour::textFaint.withAlpha (bodyAlpha));
        g.setFont (monoFont (8.5f * s));
        g.drawText (blackMode ? "CURVE: BLACK (SURGICAL)" : "CURVE: BROWN (MUSICAL)",
                    scaledRect (ox, oy, s, 24.0f, 80.0f, 168.0f, 16.0f), juce::Justification::centredLeft, false);

        auto drawCompactKnob = [&] (float cx, const char* lbl, const juce::String& val)
        {
            g.setColour (colour::textDim.withAlpha (bodyAlpha));
            g.setFont (font (8.6f * s, Weight::semibold));
            g.drawText (lbl, scaledRect (ox, oy, s, cx - 34.0f, 44.0f, 68.0f, 13.0f), juce::Justification::centred, false);

            g.setColour (colour::text.withAlpha (bodyAlpha));
            g.setFont (monoFont (8.8f * s));
            g.drawText (val, scaledRect (ox, oy, s, cx - 34.0f, 90.0f, 68.0f, 13.0f), juce::Justification::centred, false);
        };

        const auto hpfTxt = hpfKnob.getValue() <= 20.5 ? juce::String ("Off") : formatFreq (hpfKnob.getValue());
        const auto lpfTxt = lpfKnob.getValue() >= 19900.0 ? juce::String ("Off") : formatFreq (lpfKnob.getValue());
        drawCompactKnob (236.0f, "HPF",    hpfTxt);
        drawCompactKnob (310.0f, "LPF",    lpfTxt);
        drawCompactKnob (392.0f, "DRIVE",  formatDb (driveKnob.getValue()));
        drawCompactKnob (470.0f, "OUTPUT", formatDb (outputKnob.getValue()));

        // 4 equal band columns
        struct BandDesc
        {
            const char* name;
            juce::Colour col;
            float x;
            double gain;
            double freq;
            bool isShelfBand;
            double q;
        };
        const BandDesc descs[4] = {
            { "LF BAND",  colour::band3, 14.0f,  lfGainKnob.getValue(),  lfFreqKnob.getValue(),  true,  0.0 },
            { "LMF BAND", colour::band5, 180.0f, lmfGainKnob.getValue(), lmfFreqKnob.getValue(), false, lmfQKnob.getValue() },
            { "HMF BAND", colour::band6, 346.0f, hmfGainKnob.getValue(), hmfFreqKnob.getValue(), false, hmfQKnob.getValue() },
            { "HF BAND",  colour::band7, 512.0f, hfGainKnob.getValue(),  hfFreqKnob.getValue(),  true,  0.0 }
        };

        for (const auto& b : descs)
        {
            const auto card = scaledRectF (ox, oy, s, b.x, 114.0f, 154.0f, 178.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (card, 6.0f * s);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (card, 6.0f * s, 1.0f);

            const auto bar = scaledRectF (ox, oy, s, b.x, 114.0f, 154.0f, 4.0f);
            g.setColour (b.col.withAlpha (bypassed ? 0.35f : 0.90f));
            g.fillRoundedRectangle (bar, 2.0f * s);

            g.setColour (b.col.withAlpha (bodyAlpha));
            g.setFont (font (10.0f * s, Weight::semibold));
            g.drawText (b.name, scaledRect (ox, oy, s, b.x + 10.0f, 122.0f, 134.0f, 16.0f), juce::Justification::centredLeft, false);

            // GAIN label & value
            g.setColour (colour::textDim.withAlpha (bodyAlpha));
            g.setFont (font (8.8f * s, Weight::semibold));
            g.drawText ("GAIN", scaledRect (ox, oy, s, b.x + 37.0f, 139.0f, 80.0f, 13.0f), juce::Justification::centred, false);

            g.setColour (colour::text.withAlpha (bodyAlpha));
            g.setFont (monoFont (9.8f * s));
            g.drawText (formatDb (b.gain), scaledRect (ox, oy, s, b.x + 37.0f, 198.0f, 80.0f, 15.0f), juce::Justification::centred, false);

            // FREQ label & value
            g.setColour (colour::textDim.withAlpha (bodyAlpha));
            g.setFont (font (8.6f * s, Weight::semibold));
            g.drawText ("FREQ", scaledRect (ox, oy, s, b.x + 8.0f, 215.0f, 68.0f, 13.0f), juce::Justification::centred, false);

            g.setColour (colour::text.withAlpha (bodyAlpha));
            g.setFont (monoFont (9.2f * s));
            g.drawText (formatFreq (b.freq), scaledRect (ox, oy, s, b.x + 6.0f, 267.0f, 72.0f, 15.0f), juce::Justification::centred, false);

            if (b.isShelfBand)
            {
                g.setColour (colour::textDim.withAlpha (bodyAlpha));
                g.setFont (font (8.6f * s, Weight::semibold));
                g.drawText ("SHAPE", scaledRect (ox, oy, s, b.x + 82.0f, 215.0f, 64.0f, 13.0f), juce::Justification::centred, false);
            }
            else
            {
                g.setColour (colour::textDim.withAlpha (bodyAlpha));
                g.setFont (font (8.6f * s, Weight::semibold));
                g.drawText ("Q", scaledRect (ox, oy, s, b.x + 80.0f, 215.0f, 68.0f, 13.0f), juce::Justification::centred, false);

                g.setColour (colour::text.withAlpha (bodyAlpha));
                g.setFont (monoFont (9.2f * s));
                g.drawText ("Q " + juce::String (b.q, 2), scaledRect (ox, oy, s, b.x + 80.0f, 267.0f, 68.0f, 15.0f), juce::Justification::centred, false);
            }
        }

        if (draggingScale)
        {
            const auto badge = scaledRectF (ox, oy, s, baseWidth - 78.0f, baseHeight - 26.0f, 54.0f, 18.0f);
            g.setColour (colour::control);
            g.fillRoundedRectangle (badge, 4.0f * s);
            g.setColour (colour::accent);
            g.drawRoundedRectangle (badge, 4.0f * s, 1.0f);
            g.setColour (colour::text);
            g.setFont (monoFont (9.5f * s));
            g.drawText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%", badge.toNearestInt(), juce::Justification::centred, false);
        }
    }
}
