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
        juce::String formatDb (double v)
        {
            return (v > 0.05 ? "+" : "") + juce::String (v, 1) + " dB";
        }
    }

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

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrAmp, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next)
        {
            if (onScaleRequested)
                onScaleRequested (next);
        };
        chrome->onSaveDefaultScale = [] (float sc) { MrAmpView::saveDefaultScale (sc); };
        chrome->onResetDefaultScale = [this]
        {
            MrAmpView::resetDefaultScale();
            if (onScaleRequested)
                onScaleRequested (MrAmpView::defaultScale);
        };
        chrome->attachToHost();

        voicingSelector.setAccentSelected (true);
        voicingSelector.setTitle ("Amp voicing");
        voicingSelector.onChange = [this] (int idx)
        {
            const float m = static_cast<float> (juce::jlimit (0, 2, idx));
            edit ([m] (model::Effect& e) { e.params["mode"] = m; }, true);
        };
        addAndMakeVisible (voicingSelector);

        cabModeSelector.setAccentSelected (true);
        cabModeSelector.setTitle ("Cabinet mode");
        cabModeSelector.onChange = [this] (int idx)
        {
            const float m = static_cast<float> (juce::jlimit (0, 1, idx));
            edit ([m] (model::Effect& e) { e.params["cabMode"] = m; }, true);
        };
        addAndMakeVisible (cabModeSelector);

        cabSelectButton.setTitle ("Built-in cabinet model");
        cabSelectButton.setTooltip ("Choose one of 4 original built-in speaker cabinet models");
        cabSelectButton.onClick = [this] { showCabMenu(); };
        addAndMakeVisible (cabSelectButton);

        cabOnSwitch.setClickingTogglesState (false);
        cabOnSwitch.setTitle ("Cabinet active");
        cabOnSwitch.setTooltip ("Toggle speaker cabinet section (bypass both built-in cab and User IRs)");
        cabOnSwitch.onClick = [this]
        {
            const float nextBypass = cabOn ? 1.0f : 0.0f;
            edit ([nextBypass] (model::Effect& e) { e.params["cabBypass"] = nextBypass; }, true);
        };
        addAndMakeVisible (cabOnSwitch);

        osSwitch.setClickingTogglesState (false);
        osSwitch.setTitle ("4x oversampling");
        osSwitch.setTooltip ("Toggle 4x linear-phase oversampling (16 samples APDC) for alias-free high gain");
        osSwitch.onClick = [this]
        {
            const float nextOs = oversampleOn ? 0.0f : 1.0f;
            edit ([nextOs] (model::Effect& e) { e.params["oversample"] = nextOs; }, true);
        };
        addAndMakeVisible (osSwitch);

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

        irAlignSwitch.setClickingTogglesState (false);
        irAlignSwitch.setTitle ("Auto align IR slots");
        irAlignSwitch.setTooltip ("Automatically time-align Slot B to Slot A via cross-correlation");
        irAlignSwitch.onClick = [this]
        {
            const float nextAlign = irAlignOn ? 0.0f : 1.0f;
            edit ([nextAlign] (model::Effect& e) { e.params["irAlign"] = nextAlign; }, true);
        };
        addAndMakeVisible (irAlignSwitch);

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

        setSize (baseWidth, baseHeight);
        studio.addListener (this);
        refresh();
    }

    MrAmpView::~MrAmpView()
    {
        studio.removeListener (this);
    }

    void MrAmpView::setControlsDrawerOpen (bool open) { if (chrome != nullptr) chrome->setControlsDrawerOpen (open); }
    bool MrAmpView::isControlsDrawerOpen() const noexcept { return chrome != nullptr && chrome->isControlsDrawerOpen(); }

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

    void MrAmpView::projectChanged() { refresh(); }

    void MrAmpView::refresh()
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
        mode = std::clamp (juce::roundToInt (readParam ("mode", 1.0f)), 0, 2);
        voicingSelector.setSelected (mode, false);

        cabModel = std::clamp (juce::roundToInt (readParam ("cabModel", 0.0f)), 0, 3);
        const auto cabName = juce::String (dsp::choiceName (dsp::mrAmp::specs()[dsp::mrAmp::cabModelIndex],
                                                            static_cast<float> (cabModel)));
        cabSelectButton.setButtonText (cabName);
        cabOn = readParam ("cabBypass", 0.0f) < 0.5f;
        userIrMode = readParam ("cabMode", 0.0f) >= 0.5f;
        irAlignOn = readParam ("irAlign", 1.0f) >= 0.5f;

        cabModeSelector.setSelected (userIrMode ? 1 : 0, false);
        cabSelectButton.setEnabled (! userIrMode);
        cabOnSwitch.setToggleState (cabOn, juce::dontSendNotification);

        oversampleOn = readParam ("oversample", 1.0f) >= 0.5f;
        osSwitch.setToggleState (oversampleOn, juce::dontSendNotification);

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
                nameOut = juce::String (prefix) + ": MISSING (" + f.getFileName() + ")";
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
        irAlignSwitch.setToggleState (irAlignOn, juce::dontSendNotification);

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
        const float irAlpha = bypassed ? 0.45f : (userIrMode && cabOn ? 1.0f : 0.65f);
        for (auto* k : { &inputKnob, &driveKnob, &bassKnob, &midKnob, &trebleKnob, &presenceKnob, &outputKnob })
            k->setAlpha (alpha);
        voicingSelector.setAlpha (alpha);
        cabModeSelector.setAlpha (alpha);
        cabSelectButton.setAlpha (alpha);
        cabOnSwitch.setAlpha (alpha);
        osSwitch.setAlpha (alpha);
        for (auto* c : { static_cast<juce::Component*> (&irSlotAButton), static_cast<juce::Component*> (&irClearAButton),
                         static_cast<juce::Component*> (&irSlotBButton), static_cast<juce::Component*> (&irClearBButton),
                         static_cast<juce::Component*> (&irAlignSwitch), static_cast<juce::Component*> (&irBlendSlider),
                         static_cast<juce::Component*> (&irTrimSlider) })
            c->setAlpha (irAlpha);
        repaint();
    }

    void MrAmpView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    void MrAmpView::paintCabinetCurve (juce::Graphics& g, juce::Rectangle<float> area, float s) const
    {
        auto hdr = area.removeFromTop (18.0f * s);
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (11.0f * s, 8.5f, 13.0f), Weight::semibold));
        const juce::String cabStatus = ! cabOn ? "CABINET BYPASSED (TONE STACK ONLY)"
                                     : userIrMode ? "CABINET RESPONSE  (USER IR A/B)"
                                                  : ("CABINET RESPONSE  (" + cabSelectButton.getButtonText().toUpperCase() + ")");
        g.drawText (cabStatus, hdr, juce::Justification::centredLeft, true);

        area.removeFromTop (4.0f * s);
        auto plot = area.withTrimmedLeft (30.0f * s).withTrimmedRight (6.0f * s).withTrimmedBottom (16.0f * s);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plot, 6.0f * s);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (plot.reduced (0.5f), 6.0f * s, 1.0f);

        auto freqToX = [&] (double hz) -> float
        {
            const double norm = std::log10 (std::clamp (hz, 20.0, 20000.0) / 20.0) / 3.0;
            return plot.getX() + static_cast<float> (norm) * plot.getWidth();
        };
        auto dbToY = [&] (double db) -> float
        {
            const double norm = (18.0 - std::clamp (db, -24.0, 18.0)) / 42.0;
            return plot.getY() + static_cast<float> (norm) * plot.getHeight();
        };

        g.setFont (monoFont (std::clamp (9.0f * s, 7.5f, 11.0f)));
        for (double db : { 12.0, 0.0, -12.0 })
        {
            const float y = dbToY (db);
            g.setColour (std::abs (db) < 0.1 ? colour::lineStrong : colour::hairline);
            g.drawHorizontalLine (juce::roundToInt (y), plot.getX() + 1.0f, plot.getRight() - 1.0f);
            g.setColour (colour::textFaint);
            g.drawText (juce::String (static_cast<int> (db)), juce::Rectangle<float> (area.getX(), y - 6.0f * s, 26.0f * s, 12.0f * s), juce::Justification::centredRight);
        }
        const std::pair<double, const char*> freqs[] = { { 50.0, "50" }, { 200.0, "200" }, { 1000.0, "1k" }, { 4000.0, "4k" }, { 10000.0, "10k" } };
        for (const auto& [hz, lbl] : freqs)
        {
            const float x = freqToX (hz);
            g.setColour (colour::hairline);
            g.drawVerticalLine (juce::roundToInt (x), plot.getY() + 1.0f, plot.getBottom() - 1.0f);
            g.setColour (colour::textFaint);
            g.drawText (lbl, juce::Rectangle<float> (x - 16.0f * s, plot.getBottom() + 1.0f * s, 32.0f * s, 14.0f * s), juce::Justification::centred);
        }

        // Compute real parameter-driven tone-stack + built-in cabinet frequency response
        const float bassDb = static_cast<float> (bassKnob.getValue() - 5.0) * 1.8f;
        const float midDb = static_cast<float> (midKnob.getValue() - 5.0) * 1.8f;
        const float trebleDb = static_cast<float> (trebleKnob.getValue() - 5.0) * 1.8f;
        const float presDb = static_cast<float> (presenceKnob.getValue() - 5.0) * 1.2f;

        // Built-in cab resonance & roll-off parameters per cabinet model (1x12 Open, 2x12 Tweed, 4x12 Vintage, 4x12 Tight)
        const float cabHp[4]   = { 95.0f,  85.0f,  72.0f,  82.0f };
        const float cabLp[4]   = { 4800.0f, 4400.0f, 5200.0f, 5600.0f };
        const float cabResF[4] = { 135.0f, 120.0f, 105.0f, 118.0f };
        const float cabResG[4] = { 2.8f,   3.4f,   4.2f,   3.0f };
        const int cm = std::clamp (cabModel, 0, 3);

        juce::Path curve, fill;
        const float zeroY = dbToY (0.0);
        constexpr int samples = 140;
        for (int i = 0; i <= samples; ++i)
        {
            const double t = static_cast<double> (i) / static_cast<double> (samples);
            const double hz = 20.0 * std::pow (1000.0, t);
            double db = PluginChrome::computeEqMagnitudeDb (hz,
                                                            cabOn ? cabHp[cm] : 20.0f,
                                                            bassDb + (cabOn ? cabResG[cm] * 0.5f : 0.0f),
                                                            750.0f,
                                                            midDb + (mode == 2 ? -1.5f : (mode == 1 ? 1.0f : 0.0f)),
                                                            1.1f,
                                                            trebleDb + presDb * 0.6f,
                                                            cabOn ? cabLp[cm] : 20000.0f);
            if (cabOn && ! userIrMode)
            {
                const double resDist = std::log2 (hz / static_cast<double> (cabResF[cm]));
                db += static_cast<double> (cabResG[cm]) * std::exp (-resDist * resDist * 6.0);
                const double coneDist = std::log2 (hz / 2600.0);
                db += (cm == 3 ? 2.4 : 1.5) * std::exp (-coneDist * coneDist * 5.0);
            }
            const float px = plot.getX() + static_cast<float> (t) * plot.getWidth();
            const float py = dbToY (db);
            if (i == 0)
            {
                curve.startNewSubPath (px, py);
                fill.startNewSubPath (px, zeroY);
                fill.lineTo (px, py);
            }
            else
            {
                curve.lineTo (px, py);
                fill.lineTo (px, py);
            }
        }
        fill.lineTo (plot.getRight(), zeroY);
        fill.closeSubPath();

        {
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (plot.toNearestInt());
            g.setColour (colour::accentSoft);
            g.fillPath (fill);
            g.setColour (colour::accent);
            g.strokePath (curve, juce::PathStrokeType (std::max (1.6f, 2.2f * s)));
        }
    }

    void MrAmpView::resized()
    {
        const float s = currentScale();
        if (chrome == nullptr)
            return;
        chrome->layout (getLocalBounds(), s);

        // Upper deck: left 48% Cabinet Response plot, right 52% Amp Voicing + Cabinet + User IR A/B controls
        auto upper = chrome->upperDeckArea (getLocalBounds(), s).reduced (std::max (8, juce::roundToInt (14.0f * s)),
                                                                          std::max (6, juce::roundToInt (10.0f * s)));
        const int rightW = std::max (220, juce::roundToInt (static_cast<float> (upper.getWidth()) * 0.52f));
        auto rightCol = upper.removeFromRight (rightW);

        const int rowH = std::max (20, juce::roundToInt (30.0f * s));
        const int gap = std::max (4, juce::roundToInt (8.0f * s));

        // Row 1: Voicing segmented + 4x OS switch
        auto r1 = rightCol.removeFromTop (rowH);
        const int osW = std::max (66, juce::roundToInt (92.0f * s));
        osSwitch.setBounds (r1.removeFromRight (osW));
        r1.removeFromRight (gap);
        voicingSelector.setBounds (r1);
        rightCol.removeFromTop (gap);

        // Row 2: Cab Mode (Built-in | User IR) + Cab Model selector + Cab On switch
        auto r2 = rightCol.removeFromTop (rowH);
        const int cabOnW = std::max (66, juce::roundToInt (86.0f * s));
        cabOnSwitch.setBounds (r2.removeFromRight (cabOnW));
        r2.removeFromRight (gap);
        const int cabSelW = std::max (90, juce::roundToInt (126.0f * s));
        cabSelectButton.setBounds (r2.removeFromRight (cabSelW));
        r2.removeFromRight (gap);
        cabModeSelector.setBounds (r2);
        rightCol.removeFromTop (gap + std::max (10, juce::roundToInt (14.0f * s))); // label room for User IR A/B

        // Row 3: User IR Slot A + Clear + Slot B + Clear
        auto r3 = rightCol.removeFromTop (std::max (18, juce::roundToInt (26.0f * s)));
        const int clearW = std::max (20, juce::roundToInt (24.0f * s));
        const int halfSlot = (r3.getWidth() - gap) / 2;
        auto slotA = r3.removeFromLeft (halfSlot);
        irClearAButton.setBounds (slotA.removeFromRight (clearW));
        slotA.removeFromRight (2);
        irSlotAButton.setBounds (slotA);
        r3.removeFromLeft (gap);
        irClearBButton.setBounds (r3.removeFromRight (clearW));
        r3.removeFromRight (2);
        irSlotBButton.setBounds (r3);
        rightCol.removeFromTop (gap);

        // Row 4: IR Blend slider + IR Trim slider + Align switch
        auto r4 = rightCol.removeFromTop (std::max (18, juce::roundToInt (26.0f * s)));
        const int alignW = std::max (66, juce::roundToInt (86.0f * s));
        irAlignSwitch.setBounds (r4.removeFromRight (alignW));
        r4.removeFromRight (gap);
        const int trimW = std::max (70, juce::roundToInt (110.0f * s));
        irTrimSlider.setBounds (r4.removeFromRight (trimW));
        r4.removeFromRight (gap);
        irBlendSlider.setBounds (r4);

        // Lower deck: single horizontal row of 7 v5 amp knobs
        auto lower = chrome->lowerDeckArea (getLocalBounds(), s).reduced (std::max (8, juce::roundToInt (14.0f * s)),
                                                                          std::max (4, juce::roundToInt (8.0f * s)));
        ui::Knob* knobs[7] = { &inputKnob, &driveKnob, &bassKnob, &midKnob, &trebleKnob, &presenceKnob, &outputKnob };
        const int cellW = std::max (56, lower.getWidth() / 7);
        const int labelH = std::max (14, juce::roundToInt (20.0f * s));
        const int pillH = std::max (16, juce::roundToInt (24.0f * s));
        for (int i = 0; i < 7; ++i)
        {
            auto cell = juce::Rectangle<int> (lower.getX() + i * cellW, lower.getY(), cellW, lower.getHeight());
            cell.removeFromTop (labelH);
            cell.removeFromBottom (pillH);
            const int d = std::max (36, std::min (std::min (cell.getWidth(), cell.getHeight()) - 2, juce::roundToInt (72.0f * s)));
            knobs[i]->setBounds (cell.withSizeKeepingCentre (d, d));
        }
    }

    void MrAmpView::paint (juce::Graphics& g)
    {
        const float s = currentScale();
        if (chrome == nullptr)
            return;

        chrome->paint (g, getLocalBounds(), s, true);

        const auto upper = chrome->upperDeckArea (getLocalBounds(), s).toFloat();
        PluginChrome::paintDeckCard (g, upper, s);
        const auto upperInner = upper.reduced (14.0f * s, 10.0f * s);
        const float rightW = std::max (220.0f, upperInner.getWidth() * 0.52f);
        auto curveArea = upperInner.withTrimmedRight (rightW + 14.0f * s);
        paintCabinetCurve (g, curveArea, s);

        // User IR A/B section caption & Blend/Trim readout in upper right
        auto rightX = upperInner.getRight() - rightW;
        const int irHeaderY = irSlotAButton.getY() - std::max (13, juce::roundToInt (15.0f * s));
        g.setColour ((irMissingA || irMissingB) ? colour::warning : colour::textFaint);
        g.setFont (font (std::clamp (10.5f * s, 8.0f, 12.5f), Weight::semibold));
        const juce::String irTitle = (irMissingA || irMissingB)
            ? "USER IR A/B - MISSING WAV (CLICK SLOT TO RELINK)"
            : (userIrMode ? "USER CABINET IR A/B (ACTIVE)" : "USER CABINET IR A/B");
        g.drawText (irTitle, juce::Rectangle<int> (juce::roundToInt (rightX), irHeaderY, juce::roundToInt (rightW * 0.68f), 14),
                    juce::Justification::centredLeft, true);

        g.setColour (colour::textDim);
        g.setFont (monoFont (std::clamp (10.0f * s, 8.0f, 12.0f)));
        const int blendPct = juce::roundToInt (irBlendSlider.getValue() * 100.0);
        const juce::String irMeta = "A/B " + juce::String (100 - blendPct) + "/" + juce::String (blendPct)
                                  + "  |  " + formatDb (irTrimSlider.getValue())
                                  + (irAlignOn ? ("  |  " + juce::String (irShiftSamples) + " smp") : "");
        g.drawText (irMeta, juce::Rectangle<int> (juce::roundToInt (rightX), irBlendSlider.getBottom() + 2, juce::roundToInt (rightW), 16),
                    juce::Justification::centredLeft, true);

        // Lower single-row 7-knob control deck
        const auto lower = chrome->lowerDeckArea (getLocalBounds(), s);
        PluginChrome::paintDeckCard (g, lower.toFloat(), s);

        auto lowerInner = lower.reduced (std::max (8, juce::roundToInt (14.0f * s)),
                                         std::max (4, juce::roundToInt (8.0f * s)));
        const int cellW = std::max (56, lowerInner.getWidth() / 7);
        const int labelH = std::max (14, juce::roundToInt (20.0f * s));
        const int pillH = std::max (16, juce::roundToInt (24.0f * s));

        const char* labels[7] = { "Input", "Drive", "Bass", "Mid", "Treble", "Presence", "Output" };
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
            auto cell = juce::Rectangle<int> (lowerInner.getX() + i * cellW, lowerInner.getY(), cellW, lowerInner.getHeight());
            g.setColour (colour::text);
            g.setFont (font (std::clamp (13.5f * s, 9.5f, 16.0f), Weight::semibold));
            g.drawText (labels[i], cell.removeFromTop (labelH), juce::Justification::centred, true);
            PluginChrome::paintKnobReadout (g, cell.removeFromBottom (pillH), values[i], s);
        }
    }
}
