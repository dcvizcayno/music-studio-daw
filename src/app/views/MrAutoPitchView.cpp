#include "MrAutoPitchView.h"
#include "EffectPresetView.h"

#include "../SetupSettings.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr std::array<const char*, 12> noteNames {
            "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
        };

        struct PianoKeyGeom { int pc; float x; float w; float h; bool black; };
        constexpr std::array<PianoKeyGeom, 7> whiteKeys {{
            { 0,  24.0f, 32.0f, 54.0f, false },
            { 2,  58.0f, 32.0f, 54.0f, false },
            { 4,  92.0f, 32.0f, 54.0f, false },
            { 5, 126.0f, 32.0f, 54.0f, false },
            { 7, 160.0f, 32.0f, 54.0f, false },
            { 9, 194.0f, 32.0f, 54.0f, false },
            { 11, 228.0f, 32.0f, 54.0f, false }
        }};
        constexpr std::array<PianoKeyGeom, 5> blackKeys {{
            { 1,  46.0f, 22.0f, 32.0f, true },
            { 3,  80.0f, 22.0f, 32.0f, true },
            { 6, 148.0f, 22.0f, 32.0f, true },
            { 8, 182.0f, 22.0f, 32.0f, true },
            { 10, 216.0f, 22.0f, 32.0f, true }
        }};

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

        juce::String midiToName (int midi)
        {
            if (midi < 0 || midi > 127)
                return "--";
            return juce::String (noteNames[static_cast<size_t> (midi % 12)]) + juce::String ((midi / 12) - 1);
        }
    }

    // -----------------------------------------------------------------------------------------
    struct MrAutoPitchView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrAutoPitchView& o) : owner (o)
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrAutoPitchView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrAutoPitchView::baseHeight);
            const float next = MrAutoPitchView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrAutoPitchView::defaultScale);
        }

        MrAutoPitchView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    float MrAutoPitchView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrAutoPitchDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrAutoPitchView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrAutoPitchDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrAutoPitchView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrAutoPitchDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrAutoPitchView::MrAutoPitchView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        powerButton.setClickingTogglesState (false);
        powerButton.setTooltip ("Toggle Mr AutoPitch active or bypassed");
        powerButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (powerButton);

        presetsButton.setTooltip ("Browse Mr AutoPitch presets or save your own");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        for (int i = 0; i < 12; ++i)
            keyBox.addItem (juce::String ("Key: ") + noteNames[static_cast<size_t> (i)], i + 1);
        keyBox.setTooltip ("Song key root for scale snapping");
        keyBox.onChange = [this]
        {
            const int k = std::clamp (keyBox.getSelectedId() - 1, 0, 11);
            edit ([k] (model::Effect& e)
            {
                e.params["key"] = static_cast<float> (k);
                const int sc = e.params.count ("scale") ? static_cast<int> (std::lround (e.params["scale"])) : 1;
                if (sc >= 0 && sc <= 4)
                {
                    const auto m = dsp::mrAutoPitch::scaleMask (k, sc);
                    for (int n = 0; n < 12; ++n)
                        e.params["note" + std::to_string (n)] = ((m & (1u << n)) != 0) ? 1.0f : 0.0f;
                }
            }, true);
        };
        addAndMakeVisible (keyBox);

        const auto& scSpec = dsp::mrAutoPitch::specs()[dsp::mrAutoPitch::scaleIndex];
        for (int i = 0; i < dsp::choiceCount (scSpec); ++i)
            scaleBox.addItem (juce::String::fromUTF8 (dsp::choiceName (scSpec, static_cast<float> (i)).c_str()), i + 1);
        scaleBox.setTooltip ("Scale preset (or click piano keys below for a Custom note mask)");
        scaleBox.onChange = [this]
        {
            const int sc = std::clamp (scaleBox.getSelectedId() - 1, 0, 5);
            edit ([sc] (model::Effect& e)
            {
                e.params["scale"] = static_cast<float> (sc);
                const int k = e.params.count ("key") ? static_cast<int> (std::lround (e.params["key"])) : 0;
                if (sc >= 0 && sc <= 4)
                {
                    const auto m = dsp::mrAutoPitch::scaleMask (k, sc);
                    for (int n = 0; n < 12; ++n)
                        e.params["note" + std::to_string (n)] = ((m & (1u << n)) != 0) ? 1.0f : 0.0f;
                }
            }, true);
        };
        addAndMakeVisible (scaleBox);

        retuneKnob.setSkewFactorFromMidPoint (35.0);
        retuneKnob.setTooltip ("Retune speed (0 ms = Hard Tune, 25-60 ms = natural vocal)");
        strengthKnob.setTooltip ("Correction strength (0% = exact latency-aligned dry)");
        tolKnob.setTooltip ("Pitch tolerance deadband (0-50 ct; preserves natural vibrato)");
        smoothKnob.setTooltip ("Transition smoothing between note changes (0-100%)");
        gateKnob.setTooltip ("Voiced confidence gate (skips breaths and unvoiced sibilants)");
        refKnob.setTooltip ("Local A4 reference frequency (430-450 Hz)");

        wireKnob (retuneKnob,   "retuneMs");
        wireKnob (strengthKnob, "strength");
        wireKnob (tolKnob,      "tolerance");
        wireKnob (smoothKnob,   "smooth");
        wireKnob (gateKnob,     "voicingGate");
        wireKnob (refKnob,      "refHz");

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrAutoPitchView::~MrAutoPitchView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrAutoPitchView::effect()
    {
        return studio.project().findEffect (effectId);
    }

    int MrAutoPitchView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrAutoPitchView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    void MrAutoPitchView::wireKnob (ui::Knob& knob, const char* paramId)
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

    void MrAutoPitchView::projectChanged()
    {
        refresh();
    }

    void MrAutoPitchView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        auto readParam = [e] (const std::string& id, float fallback) -> float
        {
            if (const auto it = e->params.find (id); it != e->params.end())
                return it->second;
            return fallback;
        };

        bypassed = e->bypassed;
        powerButton.setToggleState (! bypassed, juce::dontSendNotification);
        powerButton.setButtonText (bypassed ? "BYPASSED" : "ACTIVE");

        currentKey = std::clamp (static_cast<int> (std::lround (readParam ("key", 0.0f))), 0, 11);
        currentScaleIdx = std::clamp (static_cast<int> (std::lround (readParam ("scale", 1.0f))), 0, 5);
        keyBox.setSelectedId (currentKey + 1, juce::dontSendNotification);
        scaleBox.setSelectedId (currentScaleIdx + 1, juce::dontSendNotification);

        if (currentScaleIdx == 5)
        {
            std::uint16_t m = 0;
            for (int n = 0; n < 12; ++n)
                if (readParam ("note" + std::to_string (n), 1.0f) >= 0.5f)
                    m |= static_cast<std::uint16_t> (1u << n);
            activeMask = m;
        }
        else
            activeMask = dsp::mrAutoPitch::scaleMask (currentKey, currentScaleIdx);

        auto setIdle = [&] (ui::Knob& k, const char* id, float def)
        {
            if (! k.isMouseButtonDown())
                k.setValue (readParam (id, def), juce::dontSendNotification);
        };
        setIdle (retuneKnob,   "retuneMs",    25.0f);
        setIdle (strengthKnob, "strength",    0.85f);
        setIdle (tolKnob,      "tolerance",   8.0f);
        setIdle (smoothKnob,   "smooth",      0.35f);
        setIdle (gateKnob,     "voicingGate", 0.55f);
        setIdle (refKnob,      "refHz",       440.0f);

        const float alpha = bypassed ? 0.45f : 1.0f;
        keyBox.setAlpha (alpha);
        scaleBox.setAlpha (alpha);
        for (auto* k : { &retuneKnob, &strengthKnob, &tolKnob, &smoothKnob, &gateKnob, &refKnob })
            k->setAlpha (alpha);
        repaint();
    }

    void MrAutoPitchView::timerCallback()
    {
        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            const auto next = bypassed ? dsp::mrAutoPitch::Telemetry {} : dsp::mrAutoPitch::readTelemetry (*fx);
            if (next.voiced != tel.voiced
                || std::fabs (next.appliedCents - tel.appliedCents) > 0.1f
                || std::fabs (next.detectedMidi - tel.detectedMidi) > 0.01f
                || next.targetMidi != tel.targetMidi)
            {
                tel = next;
                repaint();
            }
        }
        else if (tel.voiced)
        {
            tel = {};
            repaint();
        }
    }

    int MrAutoPitchView::hitTestKey (juce::Point<int> p) const noexcept
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth()) - static_cast<float> (baseWidth) * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;
        const auto pf = p.toFloat();
        // Check black keys first (on top)
        for (const auto& k : blackKeys)
            if (scaledRectF (ox, oy, s, k.x, 94.0f, k.w, k.h).contains (pf))
                return k.pc;
        for (const auto& k : whiteKeys)
            if (scaledRectF (ox, oy, s, k.x, 94.0f, k.w, k.h).contains (pf))
                return k.pc;
        return -1;
    }

    void MrAutoPitchView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
        {
            showScaleMenu (e.getScreenPosition());
            return;
        }
        const int pc = hitTestKey (e.getPosition());
        if (pc >= 0 && pc < 12)
        {
            const auto prevMask = activeMask;
            edit ([pc, prevMask] (model::Effect& fx)
            {
                fx.params["scale"] = 5.0f;   // Switch to Custom mask
                for (int n = 0; n < 12; ++n)
                {
                    bool on = ((prevMask & static_cast<std::uint16_t> (1u << n)) != 0);
                    if (n == pc)
                        on = ! on;
                    fx.params["note" + std::to_string (n)] = on ? 1.0f : 0.0f;
                }
            }, true);
        }
    }

    void MrAutoPitchView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set current size as default for Mr AutoPitch");
        menu.addItem (1002, "Reset Mr AutoPitch default size (100%)");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrAutoPitchView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrAutoPitchView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrAutoPitchView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrAutoPitchView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrAutoPitchView::paint (juce::Graphics& g)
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
        g.drawFittedText ("Mr AutoPitch", scaledRect (ox, oy, s, 14.0f, 6.0f, 108.0f, 20.0f), juce::Justification::centredLeft, 1, 0.75f);

        g.setColour (colour::textFaint);
        g.setFont (font (std::max (7.0f, 10.0f * s)));
        g.drawFittedText ("Vocal Pitch Correction" + middot() + "YIN + PSOLA" + middot() + "768 smp",
                          scaledRect (ox, oy, s, 122.0f, 7.0f, 340.0f, 18.0f), juce::Justification::centredLeft, 1, 0.7f);

        // Top Left: Key + Scale + 12-Key Allowed Note Keyboard
        auto maskCard = scaledRectF (ox, oy, s, 14.0f, 42.0f, 260.0f, 114.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (maskCard, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (maskCard, size::radius * s, 1.0f);

        g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::max (6.5f, 9.5f * s), Weight::semibold));
        g.drawFittedText ("KEY & SCALE MASK (CLICK KEYS)", scaledRect (ox, oy, s, 24.0f, 47.0f, 240.0f, 14.0f), juce::Justification::centredLeft, 1, 0.7f);

        const int activeTargetPc = (tel.voiced && tel.targetMidi >= 0) ? (tel.targetMidi % 12) : -1;

        for (const auto& k : whiteKeys)
        {
            const bool on = (activeMask & static_cast<std::uint16_t> (1u << k.pc)) != 0;
            const bool hit = (k.pc == activeTargetPc) && ! bypassed;
            auto r = scaledRectF (ox, oy, s, k.x, 94.0f, k.w, k.h);
            g.setColour ((hit ? colour::success : on ? colour::pianoWhite : colour::control).withMultipliedAlpha (dimAlpha));
            g.fillRoundedRectangle (r, 3.0f * s);
            g.setColour (colour::lineStrong.withMultipliedAlpha (dimAlpha));
            g.drawRoundedRectangle (r, 3.0f * s, 1.0f);

            g.setColour ((hit ? colour::onAccent : on ? colour::pianoBlack : colour::textFaint).withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::max (6.5f, 9.5f * s), Weight::semibold));
            g.drawFittedText (noteNames[static_cast<size_t> (k.pc)],
                              scaledRect (ox, oy, s, k.x, 129.0f, k.w, 16.0f), juce::Justification::centred, 1);
        }

        for (const auto& k : blackKeys)
        {
            const bool on = (activeMask & static_cast<std::uint16_t> (1u << k.pc)) != 0;
            const bool hit = (k.pc == activeTargetPc) && ! bypassed;
            auto r = scaledRectF (ox, oy, s, k.x, 94.0f, k.w, k.h);
            g.setColour ((hit ? colour::success : on ? colour::accent : colour::pianoBlack).withMultipliedAlpha (dimAlpha));
            g.fillRoundedRectangle (r, 2.5f * s);
            g.setColour (colour::line.withMultipliedAlpha (dimAlpha));
            g.drawRoundedRectangle (r, 2.5f * s, 1.0f);

            g.setColour ((hit || on ? colour::onAccent : colour::textFaint).withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::max (6.0f, 8.0f * s), Weight::semibold));
            g.drawFittedText (noteNames[static_cast<size_t> (k.pc)],
                              scaledRect (ox, oy, s, k.x, 106.0f, k.w, 14.0f), juce::Justification::centred, 1);
        }

        // Top Right: Live Pitch Tracking & Correction Meter
        auto meterCard = scaledRectF (ox, oy, s, 284.0f, 42.0f, 342.0f, 114.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (meterCard, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (meterCard, size::radius * s, 1.0f);

        g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::max (6.5f, 9.5f * s), Weight::semibold));
        g.drawFittedText ("DETECTED -> TARGET", scaledRect (ox, oy, s, 298.0f, 48.0f, 150.0f, 14.0f), juce::Justification::centredLeft, 1, 0.7f);

        const juce::String statusTxt = bypassed ? "BYPASSED"
                                     : tel.voiced ? ("VOICED" + middot() + juce::String (juce::roundToInt (tel.confidence * 100.0f)) + "%")
                                     : "UNVOICED / IDLE";
        g.setColour ((bypassed || ! tel.voiced ? colour::textFaint : colour::success).withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (6.5f, 9.5f * s)));
        g.drawFittedText (statusTxt, scaledRect (ox, oy, s, 456.0f, 48.0f, 156.0f, 14.0f), juce::Justification::centredRight, 1, 0.7f);

        const int nearestIn = tel.voiced ? static_cast<int> (std::lround (tel.detectedMidi)) : -1;
        const float inCents = tel.voiced ? (tel.detectedMidi - static_cast<float> (nearestIn)) * 100.0f : 0.0f;
        const float outCents = tel.voiced ? ((tel.detectedMidi + tel.appliedCents * 0.01f) - static_cast<float> (tel.targetMidi)) * 100.0f : 0.0f;

        g.setColour ((tel.voiced ? colour::textDim : colour::textFaint).withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (11.0f, 22.0f * s)));
        g.drawFittedText (midiToName (nearestIn), scaledRect (ox, oy, s, 304.0f, 70.0f, 108.0f, 28.0f), juce::Justification::centred, 1);

        g.setColour ((tel.voiced ? colour::warning : colour::textFaint).withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (7.0f, 10.0f * s)));
        const juce::String inCtTxt = tel.voiced ? ((inCents > 0.05f ? "+" : "") + juce::String (inCents, 1) + " ct") : "--";
        g.drawFittedText (inCtTxt, scaledRect (ox, oy, s, 304.0f, 99.0f, 108.0f, 15.0f), juce::Justification::centred, 1);

        g.setColour (colour::accent.withMultipliedAlpha (dimAlpha));
        g.setFont (font (std::max (10.0f, 16.0f * s), Weight::semibold));
        g.drawFittedText ("->", scaledRect (ox, oy, s, 424.0f, 74.0f, 62.0f, 22.0f), juce::Justification::centred, 1);

        g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (6.5f, 9.0f * s)));
        const juce::String corrTxt = tel.voiced ? ((tel.appliedCents > 0.05f ? "+" : "") + juce::String (tel.appliedCents, 1) + " ct") : "0.0 ct";
        g.drawFittedText (corrTxt, scaledRect (ox, oy, s, 412.0f, 99.0f, 86.0f, 15.0f), juce::Justification::centred, 1);

        g.setColour ((tel.voiced ? colour::success : colour::textFaint).withMultipliedAlpha (dimAlpha));
        g.setFont (monoFont (std::max (11.0f, 22.0f * s)));
        g.drawFittedText (midiToName (tel.targetMidi), scaledRect (ox, oy, s, 496.0f, 70.0f, 108.0f, 28.0f), juce::Justification::centred, 1);

        g.setFont (monoFont (std::max (7.0f, 10.0f * s)));
        const juce::String outCtTxt = tel.voiced ? ((outCents > 0.05f ? "+" : "") + juce::String (outCents, 1) + " ct") : "--";
        g.drawFittedText (outCtTxt, scaledRect (ox, oy, s, 496.0f, 99.0f, 108.0f, 15.0f), juce::Justification::centred, 1);

        // Center-zero correction meter (-50 .. 0 .. +50 ct)
        auto corrTrack = scaledRectF (ox, oy, s, 298.0f, 123.0f, 314.0f, 10.0f);
        g.setColour (colour::meterTrack);
        g.fillRoundedRectangle (corrTrack, 5.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (corrTrack, 5.0f * s, 1.0f);

        const float midX = corrTrack.getCentreX();
        g.setColour (colour::lineStrong.withMultipliedAlpha (dimAlpha));
        g.drawVerticalLine (juce::roundToInt (midX), corrTrack.getY() - 2.0f * s, corrTrack.getBottom() + 2.0f * s);

        if (! bypassed && tel.voiced && std::fabs (tel.appliedCents) > 0.1f)
        {
            const float norm = juce::jlimit (-1.0f, 1.0f, tel.appliedCents / 50.0f);
            const float wBar = std::abs (norm) * (corrTrack.getWidth() * 0.5f);
            const float xBar = norm >= 0.0f ? midX : (midX - wBar);
            g.setColour (colour::accent);
            g.fillRoundedRectangle ({ xBar, corrTrack.getY(), std::max (2.0f, wBar), corrTrack.getHeight() }, 4.0f * s);
        }

        if (s >= 0.65f)
        {
            g.setColour (colour::textFaint.withMultipliedAlpha (dimAlpha));
            g.setFont (monoFont (std::max (6.5f, 9.0f * s)));
            g.drawFittedText ("-50 ct", scaledRect (ox, oy, s, 296.0f, 137.0f, 44.0f, 14.0f), juce::Justification::centredLeft, 1);
            g.drawFittedText ("0",      scaledRect (ox, oy, s, 435.0f, 137.0f, 40.0f, 14.0f), juce::Justification::centred, 1);
            g.drawFittedText ("+50 ct", scaledRect (ox, oy, s, 570.0f, 137.0f, 44.0f, 14.0f), juce::Justification::centredRight, 1);
        }

        // Bottom 6-Knob Control Card
        auto ctrlCard = scaledRectF (ox, oy, s, 14.0f, 166.0f, 612.0f, 98.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (ctrlCard, size::radius * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (ctrlCard, size::radius * s, 1.0f);

        auto drawK = [&] (float cx, const juce::String& lbl, const juce::String& val)
        {
            g.setColour (colour::textDim.withMultipliedAlpha (dimAlpha));
            g.setFont (font (std::max (6.5f, 9.5f * s), Weight::semibold));
            g.drawFittedText (lbl, scaledRect (ox, oy, s, cx - 44.0f, 173.0f, 88.0f, 14.0f), juce::Justification::centred, 1, 0.7f);

            g.setColour (colour::text.withMultipliedAlpha (dimAlpha));
            g.setFont (monoFont (std::max (7.0f, 10.0f * s)));
            g.drawFittedText (val, scaledRect (ox, oy, s, cx - 44.0f, 242.0f, 88.0f, 16.0f), juce::Justification::centred, 1, 0.7f);
        };

        drawK (68.0f,  "RETUNE",    juce::String (juce::roundToInt (retuneKnob.getValue())) + " ms");
        drawK (168.0f, "STRENGTH",  juce::String (juce::roundToInt (strengthKnob.getValue() * 100.0)) + "%");
        drawK (268.0f, "TOLERANCE", juce::String (tolKnob.getValue(), 1) + " ct");
        drawK (368.0f, "SMOOTH",    juce::String (juce::roundToInt (smoothKnob.getValue() * 100.0)) + "%");
        drawK (468.0f, "GATE",      juce::String (juce::roundToInt (gateKnob.getValue() * 100.0)) + "%");
        drawK (568.0f, "REF A4",    juce::String (refKnob.getValue(), 1) + " Hz");

        if (draggingScale)
        {
            auto badge = scaledRectF (ox, oy, s, 288.0f, 7.0f, 64.0f, 18.0f);
            g.setColour (colour::accent);
            g.fillRoundedRectangle (badge, size::radiusSmall * s);
            g.setColour (colour::onAccent);
            g.setFont (monoFont (std::max (7.5f, 10.5f * s)));
            g.drawFittedText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                              badge.toNearestInt(), juce::Justification::centred, 1);
        }
    }

    void MrAutoPitchView::resized()
    {
        const float s = currentScale();
        const float drawW = static_cast<float> (baseWidth) * s;
        const float drawH = static_cast<float> (baseHeight) * s;
        const float ox = (static_cast<float> (getWidth()) - drawW) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - drawH) * 0.5f;

        presetsButton.setBounds (scaledRect (ox, oy, s, 484.0f, 6.0f, 62.0f, 20.0f));
        powerButton.setBounds (scaledRect (ox, oy, s, 554.0f, 6.0f, 74.0f, 20.0f));

        keyBox.setBounds (scaledRect (ox, oy, s, 24.0f, 64.0f, 92.0f, 22.0f));
        scaleBox.setBounds (scaledRect (ox, oy, s, 122.0f, 64.0f, 140.0f, 22.0f));

        auto place = [&] (ui::Knob& k, float cx)
        {
            k.setBounds (scaledRect (ox, oy, s, cx - 23.0f, 191.0f, 46.0f, 46.0f));
        };
        place (retuneKnob,   68.0f);
        place (strengthKnob, 168.0f);
        place (tolKnob,      268.0f);
        place (smoothKnob,   368.0f);
        place (gateKnob,     468.0f);
        place (refKnob,      568.0f);

        const int grip = std::max (14, juce::roundToInt (18.0f * s));
        resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
    }
}
