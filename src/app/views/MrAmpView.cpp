#include "MrAmpView.h"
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
    }

    // -----------------------------------------------------------------------------------------
    struct MrAmpView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrAmpView& o) : owner (o)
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrAmpView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrAmpView::baseHeight);
            const float next = MrAmpView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrAmpView::defaultScale);
        }

        MrAmpView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    float MrAmpView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrAmpDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrAmpView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrAmpDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrAmpView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrAmpDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrAmpView::MrAmpView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        powerButton.setClickingTogglesState (false);
        powerButton.setTooltip ("Toggle Mr Amp active or bypassed");
        powerButton.onClick = [this] { edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true); };
        addAndMakeVisible (powerButton);

        presetsButton.setTooltip ("Browse Mr Amp guitar & cab presets or save your own");
        presetsButton.onClick = [this] { EffectPresetView::open (studio, effectId, presetsButton); };
        addAndMakeVisible (presetsButton);

        cleanButton.setClickingTogglesState (false);
        cleanButton.setTooltip ("Clean voicing: high-headroom warm tube clean");
        cleanButton.onClick = [this] { edit ([] (model::Effect& e) { e.params["mode"] = 0.0f; }, true); };
        addAndMakeVisible (cleanButton);

        edgeButton.setClickingTogglesState (false);
        edgeButton.setTooltip ("Edge voicing: touch-sensitive breakup and british crunch");
        edgeButton.onClick = [this] { edit ([] (model::Effect& e) { e.params["mode"] = 1.0f; }, true); };
        addAndMakeVisible (edgeButton);

        drivenButton.setClickingTogglesState (false);
        drivenButton.setTooltip ("Driven voicing: tight multi-stage high-gain lead & rhythm");
        drivenButton.onClick = [this] { edit ([] (model::Effect& e) { e.params["mode"] = 2.0f; }, true); };
        addAndMakeVisible (drivenButton);

        builtInModeButton.setClickingTogglesState (false);
        builtInModeButton.setTooltip ("Use one of the four original built-in speaker cabinet models");
        builtInModeButton.onClick = [this] { edit ([] (model::Effect& e) { e.params["cabMode"] = 0.0f; }, true); };
        addAndMakeVisible (builtInModeButton);

        userIrModeButton.setClickingTogglesState (false);
        userIrModeButton.setTooltip ("Use User Cabinet IR A/B slots (automatically bypasses built-in cab to prevent double processing)");
        userIrModeButton.onClick = [this] { edit ([] (model::Effect& e) { e.params["cabMode"] = 1.0f; }, true); };
        addAndMakeVisible (userIrModeButton);

        cabSelectButton.setClickingTogglesState (false);
        cabSelectButton.setTooltip ("Choose one of 4 original built-in speaker cabinet models");
        cabSelectButton.onClick = [this] { showCabMenu(); };
        addAndMakeVisible (cabSelectButton);

        cabOnButton.setClickingTogglesState (false);
        cabOnButton.setTooltip ("Toggle speaker cabinet section (bypass both built-in cab and User IRs)");
        cabOnButton.onClick = [this]
        {
            const float nextBypass = cabOn ? 1.0f : 0.0f;
            edit ([nextBypass] (model::Effect& e) { e.params["cabBypass"] = nextBypass; }, true);
        };
        addAndMakeVisible (cabOnButton);

        osButton.setClickingTogglesState (false);
        osButton.setTooltip ("Toggle 4x linear-phase oversampling (16 samples APDC) for alias-free high gain");
        osButton.onClick = [this]
        {
            const float nextOs = oversampleOn ? 0.0f : 1.0f;
            edit ([nextOs] (model::Effect& e) { e.params["oversample"] = nextOs; }, true);
        };
        addAndMakeVisible (osButton);

        irSlotAButton.setTooltip ("Load or relink a WAV impulse response for User Cabinet Slot A");
        irSlotAButton.onClick = [this] { browseIrSlot (false); };
        addAndMakeVisible (irSlotAButton);

        irClearAButton.setTooltip ("Clear User Cabinet Slot A");
        irClearAButton.onClick = [this] { clearIrSlot (false); };
        addAndMakeVisible (irClearAButton);

        irSlotBButton.setTooltip ("Load or relink a WAV impulse response for User Cabinet Slot B");
        irSlotBButton.onClick = [this] { browseIrSlot (true); };
        addAndMakeVisible (irSlotBButton);

        irClearBButton.setTooltip ("Clear User Cabinet Slot B");
        irClearBButton.onClick = [this] { clearIrSlot (true); };
        addAndMakeVisible (irClearBButton);

        irAlignButton.setClickingTogglesState (false);
        irAlignButton.setTooltip ("Automatically time-align Slot B to Slot A via cross-correlation to avoid comb filtering");
        irAlignButton.onClick = [this]
        {
            const float nextAlign = irAlignOn ? 0.0f : 1.0f;
            edit ([nextAlign] (model::Effect& e) { e.params["irAlign"] = nextAlign; }, true);
        };
        addAndMakeVisible (irAlignButton);

        irBlendSlider.setRange (0.0, 1.0, 0.01);
        irBlendSlider.setDoubleClickReturnValue (true, 0.5);
        irBlendSlider.setTooltip ("Blend between User IR Slot A (0%) and Slot B (100%)");
        wireSlider (irBlendSlider, "irBlend");

        irTrimSlider.setRange (-18.0, 18.0, 0.1);
        irTrimSlider.setDoubleClickReturnValue (true, 0.0);
        irTrimSlider.setTooltip ("User Cabinet IR output trim (-18 to +18 dB)");
        wireSlider (irTrimSlider, "irTrimDb");

        inputKnob.setTooltip ("Input DI trim (-18 to +18 dB)");
        driveKnob.setTooltip ("Preamp gain / saturation (0% to 100%)");
        bassKnob.setTooltip ("Passive-style Bass tone control (0.0 to 10.0, 5.0 neutral)");
        midKnob.setTooltip ("Passive-style Mid tone control (0.0 to 10.0, 5.0 neutral)");
        trebleKnob.setTooltip ("Passive-style Treble tone control (0.0 to 10.0, 5.0 neutral)");
        presenceKnob.setTooltip ("Power-amp Presence control (0.0 to 10.0, 5.0 neutral)");
        outputKnob.setTooltip ("Post-cabinet calibrated output trim (-24 to +12 dB)");

        wireKnob (inputKnob,    "inputDb");
        wireKnob (driveKnob,    "drive");
        wireKnob (bassKnob,     "bass");
        wireKnob (midKnob,      "mid");
        wireKnob (trebleKnob,   "treble");
        wireKnob (presenceKnob, "presence");
        wireKnob (outputKnob,   "outputDb");

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
    }

    MrAmpView::~MrAmpView()
    {
        studio.removeListener (this);
    }

    model::Effect* MrAmpView::effect() { return studio.project().findEffect (effectId); }

    int MrAmpView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrAmpView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrAmpView::wireKnob (ui::Knob& knob, const char* paramId)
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

    void MrAmpView::wireSlider (juce::Slider& slider, const char* paramId)
    {
        slider.onDragStart = [this, paramId]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        slider.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        slider.onValueChange = [this, &slider, paramId]
        {
            const float v = static_cast<float> (slider.getValue());
            edit ([paramId, v] (model::Effect& e) { e.params[paramId] = v; }, false);
            repaint();
        };
        addAndMakeVisible (slider);
    }

    void MrAmpView::browseIrSlot (bool slotB)
    {
        const auto title = slotB ? "Load Cabinet IR - Slot B (WAV)" : "Load Cabinet IR - Slot A (WAV)";
        irChooser = std::make_unique<juce::FileChooser> (title, studio.userLibraryFolder(), "*.wav");
        irChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                [safe = juce::Component::SafePointer<MrAmpView> (this), slotB] (const juce::FileChooser& fc)
                                {
                                    if (safe == nullptr)
                                        return;
                                    const auto f = fc.getResult();
                                    if (! f.existsAsFile())
                                        return;
                                    const auto path = f.getFullPathName().toStdString();
                                    safe->edit ([slotB, path] (model::Effect& e)
                                    {
                                        if (slotB)
                                            e.irPathB = path;
                                        else
                                            e.irPathA = path;
                                        e.params["cabMode"] = 1.0f;
                                        e.params["cabBypass"] = 0.0f;
                                    }, true);
                                    safe->studio.setMessage ("Loaded Cabinet IR " + juce::String (slotB ? "B: " : "A: ") + f.getFileName());
                                });
    }

    void MrAmpView::clearIrSlot (bool slotB)
    {
        edit ([slotB] (model::Effect& e)
        {
            if (slotB)
                e.irPathB.clear();
            else
                e.irPathA.clear();
        }, true);
    }

    void MrAmpView::showCabMenu()
    {
        juce::PopupMenu menu;
        const auto& spec = dsp::mrAmp::specs()[dsp::mrAmp::cabModelIndex];
        const int count = dsp::choiceCount (spec);
        for (int i = 0; i < count; ++i)
            menu.addItem (i + 1, juce::String (dsp::choiceName (spec, static_cast<float> (i))), true, cabModel == i);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&cabSelectButton),
                            [safe = juce::Component::SafePointer<MrAmpView> (this)] (int result)
                            {
                                if (safe == nullptr || result <= 0)
                                    return;
                                const float nextCab = static_cast<float> (result - 1);
                                safe->edit ([nextCab] (model::Effect& e) { e.params["cabModel"] = nextCab; }, true);
                            });
    }

    void MrAmpView::projectChanged()
    {
        refresh();
    }

    void MrAmpView::refresh()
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

        mode = std::clamp (juce::roundToInt (readParam ("mode", 1.0f)), 0, 2);
        cleanButton.setToggleState  (mode == 0, juce::dontSendNotification);
        edgeButton.setToggleState   (mode == 1, juce::dontSendNotification);
        drivenButton.setToggleState (mode == 2, juce::dontSendNotification);

        cabModel = std::clamp (juce::roundToInt (readParam ("cabModel", 0.0f)), 0, 3);
        const auto cabName = juce::String (dsp::choiceName (dsp::mrAmp::specs()[dsp::mrAmp::cabModelIndex],
                                                            static_cast<float> (cabModel))).toUpperCase();
        cabSelectButton.setButtonText (cabName);
        cabOn = readParam ("cabBypass", 0.0f) < 0.5f;
        userIrMode = readParam ("cabMode", 0.0f) >= 0.5f;
        irAlignOn = readParam ("irAlign", 1.0f) >= 0.5f;

        builtInModeButton.setToggleState (! userIrMode, juce::dontSendNotification);
        userIrModeButton.setToggleState  (userIrMode, juce::dontSendNotification);
        cabSelectButton.setToggleState   (cabOn && ! userIrMode, juce::dontSendNotification);
        cabSelectButton.setEnabled       (! userIrMode);
        cabOnButton.setToggleState       (cabOn, juce::dontSendNotification);
        cabOnButton.setButtonText        (cabOn ? "CAB: ON" : "CAB: OFF");

        oversampleOn = readParam ("oversample", 1.0f) >= 0.5f;
        osButton.setToggleState (oversampleOn, juce::dontSendNotification);
        osButton.setButtonText  (oversampleOn ? "4x OS" : "1x OS");

        auto describeSlot = [] (const std::string& path, const char* prefix, bool& missingOut, juce::String& nameOut)
        {
            missingOut = false;
            if (path.empty())
            {
                nameOut = juce::String (prefix) + ": Load WAV IR...";
                return;
            }
            const juce::File f (juce::String::fromUTF8 (path.c_str()));
            if (! f.existsAsFile())
            {
                missingOut = true;
                nameOut = juce::String (prefix) + ": MISSING (" + f.getFileName() + ") - Relink...";
                return;
            }
            nameOut = juce::String (prefix) + ": " + f.getFileNameWithoutExtension();
        };
        describeSlot (e->irPathA, "A", irMissingA, irNameA);
        describeSlot (e->irPathB, "B", irMissingB, irNameB);
        irSlotAButton.setButtonText (irNameA);
        irSlotBButton.setButtonText (irNameB);
        irClearAButton.setEnabled (! e->irPathA.empty());
        irClearBButton.setEnabled (! e->irPathB.empty());

        irAlignButton.setToggleState (irAlignOn, juce::dontSendNotification);
        irAlignButton.setButtonText  (irAlignOn ? "ALIGN: ON" : "ALIGN: OFF");

        irShiftSamples = 0;
        if (const auto* running = studio.player().builtInEffect (effectId))
            irShiftSamples = dsp::mrAmp::installedBankInfo (*running).alignmentShiftSamples;

        if (! irBlendSlider.isMouseButtonDown())
            irBlendSlider.setValue (readParam ("irBlend", 0.5f), juce::dontSendNotification);
        if (! irTrimSlider.isMouseButtonDown())
            irTrimSlider.setValue (readParam ("irTrimDb", 0.0f), juce::dontSendNotification);

        auto setIdle = [&] (ui::Knob& k, const char* id, float def)
        {
            if (! k.isMouseButtonDown())
                k.setValue (readParam (id, def), juce::dontSendNotification);
        };
        setIdle (inputKnob,    "inputDb",  0.0f);
        setIdle (driveKnob,    "drive",    0.45f);
        setIdle (bassKnob,     "bass",     5.0f);
        setIdle (midKnob,      "mid",      5.0f);
        setIdle (trebleKnob,   "treble",   5.0f);
        setIdle (presenceKnob, "presence", 5.0f);
        setIdle (outputKnob,   "outputDb", 0.0f);

        const float alpha = bypassed ? 0.45f : 1.0f;
        const float irAlpha = bypassed ? 0.45f : (userIrMode && cabOn ? 1.0f : 0.6f);
        for (auto* k : { &inputKnob, &driveKnob, &bassKnob, &midKnob, &trebleKnob, &presenceKnob, &outputKnob })
            k->setAlpha (alpha);
        for (auto* b : { &cleanButton, &edgeButton, &drivenButton, &builtInModeButton, &userIrModeButton,
                         &cabSelectButton, &cabOnButton, &osButton })
            b->setAlpha (alpha);
        for (auto* c : { static_cast<juce::Component*> (&irSlotAButton), static_cast<juce::Component*> (&irClearAButton),
                         static_cast<juce::Component*> (&irSlotBButton), static_cast<juce::Component*> (&irClearBButton),
                         static_cast<juce::Component*> (&irAlignButton), static_cast<juce::Component*> (&irBlendSlider),
                         static_cast<juce::Component*> (&irTrimSlider) })
            c->setAlpha (irAlpha);
        repaint();
    }

    void MrAmpView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set current size as default for Mr Amp");
        menu.addItem (1002, "Reset Mr Amp default size (100%)");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrAmpView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrAmpView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrAmpView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrAmpView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrAmpView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    void MrAmpView::resized()
    {
        const float s = currentScale();
        const float ox = (static_cast<float> (getWidth())  - static_cast<float> (baseWidth)  * s) * 0.5f;
        const float oy = (static_cast<float> (getHeight()) - static_cast<float> (baseHeight) * s) * 0.5f;

        presetsButton.setBounds (scaledRect (ox, oy, s, 484.0f, 6.0f, 62.0f, 20.0f));
        powerButton.setBounds   (scaledRect (ox, oy, s, 554.0f, 6.0f, 74.0f, 20.0f));

        // Row 1: Voicing + Cabinet Mode / Built-in Selector / Bypass / OS
        cleanButton.setBounds       (scaledRect (ox, oy, s, 26.0f,  62.0f, 56.0f, 22.0f));
        edgeButton.setBounds        (scaledRect (ox, oy, s, 86.0f,  62.0f, 54.0f, 22.0f));
        drivenButton.setBounds      (scaledRect (ox, oy, s, 144.0f, 62.0f, 60.0f, 22.0f));
        builtInModeButton.setBounds (scaledRect (ox, oy, s, 224.0f, 62.0f, 64.0f, 22.0f));
        userIrModeButton.setBounds  (scaledRect (ox, oy, s, 292.0f, 62.0f, 62.0f, 22.0f));
        cabSelectButton.setBounds   (scaledRect (ox, oy, s, 360.0f, 62.0f, 114.0f, 22.0f));
        cabOnButton.setBounds       (scaledRect (ox, oy, s, 480.0f, 62.0f, 74.0f, 22.0f));
        osButton.setBounds          (scaledRect (ox, oy, s, 560.0f, 62.0f, 56.0f, 22.0f));

        // Row 2: User Cabinet IR A/B strip
        irSlotAButton.setBounds  (scaledRect (ox, oy, s, 26.0f,  122.0f, 224.0f, 22.0f));
        irClearAButton.setBounds (scaledRect (ox, oy, s, 253.0f, 122.0f, 22.0f,  22.0f));
        irSlotBButton.setBounds  (scaledRect (ox, oy, s, 286.0f, 122.0f, 224.0f, 22.0f));
        irClearBButton.setBounds (scaledRect (ox, oy, s, 513.0f, 122.0f, 22.0f,  22.0f));
        irAlignButton.setBounds  (scaledRect (ox, oy, s, 544.0f, 122.0f, 72.0f,  22.0f));

        irBlendSlider.setBounds  (scaledRect (ox, oy, s, 94.0f,  151.0f, 238.0f, 22.0f));
        irTrimSlider.setBounds   (scaledRect (ox, oy, s, 466.0f, 151.0f, 100.0f, 22.0f));

        // Row 3: 7 Amp Knobs Deck
        const float knobD = 44.0f;
        const float cy = 260.0f;
        const float xs[7] = { 62.0f, 148.0f, 234.0f, 320.0f, 406.0f, 492.0f, 578.0f };

        inputKnob.setBounds    (scaledRect (ox, oy, s, xs[0] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        driveKnob.setBounds    (scaledRect (ox, oy, s, xs[1] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        bassKnob.setBounds     (scaledRect (ox, oy, s, xs[2] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        midKnob.setBounds      (scaledRect (ox, oy, s, xs[3] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        trebleKnob.setBounds   (scaledRect (ox, oy, s, xs[4] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        presenceKnob.setBounds (scaledRect (ox, oy, s, xs[5] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));
        outputKnob.setBounds   (scaledRect (ox, oy, s, xs[6] - knobD * 0.5f, cy - knobD * 0.5f, knobD, knobD));

        if (resizeHandle != nullptr)
        {
            const int grip = std::max (14, juce::roundToInt (18.0f * s));
            resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
        }
    }

    void MrAmpView::paint (juce::Graphics& g)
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
        g.drawText ("Mr Amp", scaledRect (ox, oy, s, 14.0f, 4.0f, 68.0f, 24.0f), juce::Justification::centredLeft, false);

        g.setColour (colour::textFaint);
        g.setFont (font (10.5f * s, Weight::regular));
        const juce::String latText = oversampleOn ? "4x OS" + middot() + "16 smp APDC" : "1x OS" + middot() + "0 smp";
        const juce::String cabText = ! cabOn ? "Cab Bypass" : (userIrMode ? "User IR A/B" : "Built-in Cab");
        g.drawText ("Guitar Amp & Cabinet" + middot() + cabText + middot() + latText,
                    scaledRect (ox, oy, s, 82.0f, 4.0f, 392.0f, 24.0f), juce::Justification::centredLeft, true);

        const float bodyAlpha = bypassed ? 0.45f : 1.0f;

        // Top Mode + Cab Selector Strip
        const auto strip = scaledRectF (ox, oy, s, 14.0f, 42.0f, 612.0f, 52.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (strip, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (strip, 6.0f * s, 1.0f);

        g.setColour (colour::textFaint.withAlpha (bodyAlpha));
        g.setFont (font (9.0f * s, Weight::semibold));
        g.drawText ("VOICING", scaledRect (ox, oy, s, 26.0f, 46.0f, 120.0f, 13.0f), juce::Justification::centredLeft, false);
        g.drawText ("CABINET MODE & BUILT-IN MODELS", scaledRect (ox, oy, s, 224.0f, 46.0f, 340.0f, 13.0f), juce::Justification::centredLeft, false);

        g.setColour (colour::hairline);
        g.drawVerticalLine (juce::roundToInt (ox + 214.0f * s), oy + 48.0f * s, oy + 88.0f * s);

        // Middle User Cabinet IR A/B Strip
        const auto irStrip = scaledRectF (ox, oy, s, 14.0f, 102.0f, 612.0f, 80.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (irStrip, 6.0f * s);
        g.setColour (userIrMode && cabOn ? colour::accent.withAlpha (0.55f) : colour::hairline);
        g.drawRoundedRectangle (irStrip, 6.0f * s, 1.0f);

        const float irAlpha = bypassed ? 0.45f : (userIrMode && cabOn ? 1.0f : 0.6f);
        g.setColour ((irMissingA || irMissingB ? colour::warning : colour::textFaint).withAlpha (bodyAlpha));
        g.setFont (font (9.0f * s, Weight::semibold));
        const juce::String irHeading = (irMissingA || irMissingB)
            ? "USER CABINET IR A/B - MISSING WAV FILE (CLICK SLOT TO RELINK)"
            : (userIrMode ? "USER CABINET IR A/B - ACTIVE (BUILT-IN CAB AUTO-BYPASSED)"
                          : "USER CABINET IR A/B (SWITCH TO USER IR TO ENGAGE)");
        g.drawText (irHeading, scaledRect (ox, oy, s, 26.0f, 106.0f, 450.0f, 13.0f), juce::Justification::centredLeft, true);

        g.setColour (colour::textDim.withAlpha (irAlpha));
        g.setFont (monoFont (9.0f * s));
        const juce::String shiftText = irAlignOn
            ? ("SHIFT: " + juce::String (irShiftSamples >= 0 ? "+" : "") + juce::String (irShiftSamples) + " smp")
            : "ALIGN: OFF";
        g.drawText (shiftText, scaledRect (ox, oy, s, 480.0f, 106.0f, 136.0f, 13.0f), juce::Justification::centredRight, false);

        g.setColour (colour::textDim.withAlpha (irAlpha));
        g.setFont (font (9.0f * s, Weight::semibold));
        g.drawText ("A/B BLEND", scaledRect (ox, oy, s, 26.0f, 154.0f, 64.0f, 16.0f), juce::Justification::centredLeft, false);
        g.drawText ("IR TRIM", scaledRect (ox, oy, s, 412.0f, 154.0f, 52.0f, 16.0f), juce::Justification::centredLeft, false);

        g.setColour (colour::text.withAlpha (irAlpha));
        g.setFont (monoFont (9.5f * s));
        const int blendPct = juce::roundToInt (irBlendSlider.getValue() * 100.0);
        const juce::String blendLabel = blendPct == 0 ? "100% A"
                                      : blendPct == 100 ? "100% B"
                                      : (juce::String (100 - blendPct) + "A / " + juce::String (blendPct) + "B");
        g.drawText (blendLabel, scaledRect (ox, oy, s, 336.0f, 154.0f, 70.0f, 16.0f), juce::Justification::centredLeft, false);
        g.drawText (formatDb (irTrimSlider.getValue()), scaledRect (ox, oy, s, 568.0f, 154.0f, 50.0f, 16.0f), juce::Justification::centredRight, false);

        // Bottom 7 Amp Knobs Deck
        const auto deck = scaledRectF (ox, oy, s, 14.0f, 192.0f, 612.0f, 136.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (deck, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (deck, 6.0f * s, 1.0f);

        const float xs[7] = { 62.0f, 148.0f, 234.0f, 320.0f, 406.0f, 492.0f, 578.0f };
        const char* labels[7] = { "INPUT", "DRIVE", "BASS", "MID", "TREBLE", "PRESENCE", "OUTPUT" };
        const juce::String values[7] = {
            formatDb (inputKnob.getValue()),
            juce::String (juce::roundToInt (driveKnob.getValue() * 100.0)) + "%",
            juce::String (bassKnob.getValue(), 1),
            juce::String (midKnob.getValue(), 1),
            juce::String (trebleKnob.getValue(), 1),
            juce::String (presenceKnob.getValue(), 1),
            formatDb (outputKnob.getValue())
        };

        for (int i = 0; i < 7; ++i)
        {
            g.setColour (colour::textDim.withAlpha (bodyAlpha));
            g.setFont (font (9.5f * s, Weight::semibold));
            g.drawText (labels[i], scaledRect (ox, oy, s, xs[i] - 38.0f, 218.0f, 76.0f, 15.0f), juce::Justification::centred, false);

            g.setColour (colour::text.withAlpha (bodyAlpha));
            g.setFont (monoFont (10.0f * s));
            g.drawText (values[i], scaledRect (ox, oy, s, xs[i] - 40.0f, 288.0f, 80.0f, 16.0f), juce::Justification::centred, false);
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
