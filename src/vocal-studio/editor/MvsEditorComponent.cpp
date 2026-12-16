#include "MvsEditorComponent.h"

#include <MvsBinaryData.h>
#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace ms::mvs::ui
{
    namespace
    {
        constexpr std::array<const char*, 6> kWorkspaceNames {
            "Vocal Desk", "Quick Mix", "Signal Rack", "Reference Match", "Moments", "Preset Library"
        };

        constexpr std::array<const char*, 6> kPrimaryMacroNames {
            "Warmth", "Presence", "Air", "Comp", "De-Esser", "Drive"
        };
        constexpr std::array<int, 6> kPrimaryMacroIndices {
            ms::dsp::mrVocalStudio::macroWarmthIndex,
            ms::dsp::mrVocalStudio::macroPresenceIndex,
            ms::dsp::mrVocalStudio::macroAirIndex,
            ms::dsp::mrVocalStudio::macroCompIndex,
            ms::dsp::mrVocalStudio::macroDeEsserIndex,
            ms::dsp::mrVocalStudio::macroDriveIndex
        };

        constexpr std::array<const char*, 6> kCreativeMacroNames {
            "Tune", "Width", "Space", "Punch", "Motion", "Mix"
        };
        constexpr std::array<int, 6> kCreativeMacroIndices {
            ms::dsp::mrVocalStudio::macroTuneIndex,
            ms::dsp::mrVocalStudio::macroWidthIndex,
            ms::dsp::mrVocalStudio::macroSpaceIndex,
            ms::dsp::mrVocalStudio::macroPunchIndex,
            ms::dsp::mrVocalStudio::macroMotionIndex,
            ms::dsp::mrVocalStudio::macroMixIndex
        };

        constexpr std::array<const char*, 12> kKeyNames {
            "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
        };

        constexpr std::array<const char*, 6> kScaleNames {
            "Chromatic", "Major", "Minor", "Dorian", "Pentatonic Major", "Pentatonic Minor"
        };

        float dbToMeterNorm (float db) noexcept
        {
            return std::clamp ((db + 60.0f) / 60.0f, 0.0f, 1.0f);
        }

        void configureRotary (juce::Slider& s, double minV, double maxV, double defV, const juce::String& suffix)
        {
            s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, 16);
            s.setRange (minV, maxV, (maxV - minV) > 20.0 ? 0.5 : 0.1);
            s.setDoubleClickReturnValue (true, defV);
            s.setTextValueSuffix (suffix);
        }

        void configureLinear (juce::Slider& s, double minV, double maxV, double defV, const juce::String& suffix)
        {
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 58, 18);
            s.setRange (minV, maxV, (maxV - minV) > 20.0 ? 0.5 : 0.1);
            s.setDoubleClickReturnValue (true, defV);
            s.setTextValueSuffix (suffix);
        }
    }

    // ==============================================================================
    // ResizeHandle
    // ==============================================================================
    void MvsEditorComponent::ResizeHandle::paint (juce::Graphics& g)
    {
        const auto& l = currentLook();
        g.setColour (l.textDim.withAlpha (0.7f));
        const float w = static_cast<float> (getWidth());
        const float h = static_cast<float> (getHeight());
        for (int i = 0; i < 3; ++i)
        {
            const float off = 4.0f + static_cast<float> (i) * 4.0f;
            g.drawLine (w - off, h - 2.0f, w - 2.0f, h - off, 1.4f);
        }
    }

    void MvsEditorComponent::ResizeHandle::mouseDown (const juce::MouseEvent& e)
    {
        dragStartScreen = e.getScreenPosition();
    }

    void MvsEditorComponent::ResizeHandle::mouseDrag (const juce::MouseEvent& e)
    {
        if (onDragDelta)
            onDragDelta (e.getScreenPosition() - dragStartScreen);
        dragStartScreen = e.getScreenPosition();
    }

    void MvsEditorComponent::ResizeHandle::mouseDoubleClick (const juce::MouseEvent&)
    {
        if (onDoubleClickReset)
            onDoubleClickReset();
    }

    // ==============================================================================
    // MvsEditorComponent
    // ==============================================================================
    MvsEditorComponent::MvsEditorComponent (MvsHostBridge& bridge)
        : host (bridge)
    {
        setLookAndFeel (&lookAndFeel);
        setWantsKeyboardFocus (true);
        loadGuideJson();

        // ---- Header controls ---------------------------------------------------------
        bypassBtn.setClickingTogglesState (true);
        bypassBtn.setTooltip ("Global delay-aligned bypass (Shortcut: B)");
        bypassBtn.onClick = [this]
        {
            if (suppressCallbacks) return;
            const bool bypassed = ! bypassBtn.getToggleState();
            host.setBypassed (bypassed);
            bypassBtn.setButtonText (bypassed ? "Bypassed" : "Active");
        };
        addAndMakeVisible (bypassBtn);

        trackingBtn.setClickingTogglesState (true);
        trackingBtn.setTooltip ("Switch between Mixing (full quality) and Tracking (low-latency causal path)");
        trackingBtn.onClick = [this]
        {
            if (suppressCallbacks) return;
            const float v = trackingBtn.getToggleState() ? 1.0f : 0.0f;
            host.setOuterParam (ms::dsp::mrVocalStudio::trackingModeIndex, v);
            trackingBtn.setButtonText (v > 0.5f ? "Tracking" : "Mixing");
        };
        addAndMakeVisible (trackingBtn);

        slotABtn.setTooltip ("Switch to A snapshot (Shift+Click captures A)");
        slotABtn.onClick = [this]
        {
            if (juce::ModifierKeys::currentModifiers.isShiftDown())
                host.captureAbSlot (0);
            else
                host.switchAbSlot (0);
            refreshFromHost();
        };
        addAndMakeVisible (slotABtn);

        slotBBtn.setTooltip ("Switch to B snapshot (Shift+Click captures B)");
        slotBBtn.onClick = [this]
        {
            if (juce::ModifierKeys::currentModifiers.isShiftDown())
                host.captureAbSlot (1);
            else
                host.switchAbSlot (1);
            refreshFromHost();
        };
        addAndMakeVisible (slotBBtn);

        levelMatchBtn.setClickingTogglesState (true);
        levelMatchBtn.setTooltip ("Level-matched audition (+/- 6 dB bounded)");
        levelMatchBtn.onClick = [this]
        {
            if (suppressCallbacks) return;
            host.setOuterParam (ms::dsp::mrVocalStudio::levelMatchAuditionIndex,
                                levelMatchBtn.getToggleState() ? 1.0f : 0.0f);
        };
        addAndMakeVisible (levelMatchBtn);

        const auto& looks = allLooks();
        for (int i = 0; i < static_cast<int> (looks.size()); ++i)
            lookBox.addItem (looks[static_cast<size_t> (i)].name, i + 1);
        lookBox.setSelectedId (currentLookIndex() + 1, juce::dontSendNotification);
        lookBox.setTooltip ("Switch between 14 built-in Looks");
        lookBox.onChange = [this]
        {
            setCurrentLook (lookBox.getSelectedId() - 1);
            applyLookChange();
        };
        addAndMakeVisible (lookBox);

        zoomBox.addItem ("50%", 50);
        zoomBox.addItem ("75%", 75);
        zoomBox.addItem ("100%", 100);
        zoomBox.addItem ("125%", 125);
        zoomBox.addItem ("150%", 150);
        zoomBox.addItem ("200%", 200);
        zoomBox.setSelectedId (100, juce::dontSendNotification);
        zoomBox.setTooltip ("UI Zoom (50% to 200%)");
        zoomBox.onChange = [this]
        {
            const float s = static_cast<float> (zoomBox.getSelectedId()) * 0.01f;
            setScaleFactor (s);
            if (onRequestResize)
                onRequestResize (static_cast<int> (std::lround (baseWidth * uiScale)),
                                 static_cast<int> (std::lround (baseHeight * uiScale)));
        };
        addAndMakeVisible (zoomBox);

        reducedMotionBtn.setClickingTogglesState (true);
        reducedMotionBtn.setTooltip ("Toggle reduced motion for meter animations");
        reducedMotionBtn.onClick = [this]
        {
            reducedMotion = reducedMotionBtn.getToggleState();
            reducedMotionBtn.setButtonText (reducedMotion ? "Reduced" : "Motion");
        };
        addAndMakeVisible (reducedMotionBtn);

        helpBtn.setTooltip ("Open built-in Mr. Vocal Studio guide");
        helpBtn.onClick = [this] { openHelpOverlay (! helpVisible); };
        addAndMakeVisible (helpBtn);

        // ---- Workspace tabs ----------------------------------------------------------
        for (int i = 0; i < 6; ++i)
        {
            auto& btn = workspaceTabs[static_cast<size_t> (i)];
            btn.setButtonText (kWorkspaceNames[static_cast<size_t> (i)]);
            btn.setClickingTogglesState (false);
            btn.setTooltip ("Open " + juce::String (kWorkspaceNames[static_cast<size_t> (i)]) + " (Shortcut: " + juce::String (i + 1) + ")");
            btn.onClick = [this, i] { selectWorkspace (i); };
            addAndMakeVisible (btn);
        }

        // ---- Bottom 6-knob Macro Bar -------------------------------------------------
        bankPrimaryBtn.onClick = [this]
        {
            currentMacroBank = 0;
            bankPrimaryBtn.setToggleState (true, juce::dontSendNotification);
            bankCreativeBtn.setToggleState (false, juce::dontSendNotification);
            syncMacroKnobsFromHost();
        };
        bankCreativeBtn.onClick = [this]
        {
            currentMacroBank = 1;
            bankPrimaryBtn.setToggleState (false, juce::dontSendNotification);
            bankCreativeBtn.setToggleState (true, juce::dontSendNotification);
            syncMacroKnobsFromHost();
        };
        bankPrimaryBtn.setToggleState (true, juce::dontSendNotification);
        addAndMakeVisible (bankPrimaryBtn);
        addAndMakeVisible (bankCreativeBtn);

        for (int i = 0; i < 6; ++i)
        {
            auto& s = macroSliders[static_cast<size_t> (i)];
            configureRotary (s, 0.0, 100.0, 0.0, "%");
            s.onDragStart = [this, i]
            {
                const int idx = (currentMacroBank == 0) ? kPrimaryMacroIndices[static_cast<size_t> (i)]
                                                        : kCreativeMacroIndices[static_cast<size_t> (i)];
                host.beginParamGesture (idx);
            };
            s.onDragEnd = [this, i]
            {
                const int idx = (currentMacroBank == 0) ? kPrimaryMacroIndices[static_cast<size_t> (i)]
                                                        : kCreativeMacroIndices[static_cast<size_t> (i)];
                host.endParamGesture (idx);
            };
            s.onValueChange = [this, i]
            {
                if (suppressCallbacks) return;
                const int idx = (currentMacroBank == 0) ? kPrimaryMacroIndices[static_cast<size_t> (i)]
                                                        : kCreativeMacroIndices[static_cast<size_t> (i)];
                host.setOuterParam (idx, static_cast<float> (macroSliders[static_cast<size_t> (i)].getValue()));
            };
            addAndMakeVisible (s);

            auto& lbl = macroLabels[static_cast<size_t> (i)];
            lbl.setJustificationType (juce::Justification::centred);
            lbl.setFont (font (11.5f, FontWeight::medium));
            addAndMakeVisible (lbl);
        }

        clipResetBtn.setTooltip ("Click to reset clip indicators");
        clipResetBtn.onClick = [this] { host.resetClip(); };
        addAndMakeVisible (clipResetBtn);

        // ---- Workspace 0: Vocal Desk -------------------------------------------------
        addChildComponent (deskPanel);
        analyzeBtn.setTooltip ("Analyze captured vocal audio locally (zero cloud)");
        analyzeBtn.onClick = [this] { host.triggerAnalyze(); };
        deskPanel.addAndMakeVisible (analyzeBtn);

        keyFinderBtn.setTooltip ("Detect vocal/backing key locally via Chroma analysis");
        keyFinderBtn.onClick = [this] { host.triggerKeyFinder(); };
        deskPanel.addAndMakeVisible (keyFinderBtn);

        applyAnalysisBtn.setTooltip ("Apply latest Smart Vocal Analyze proposal at Analyzer Mix");
        applyAnalysisBtn.onClick = [this]
        {
            ms::dsp::mrVocalStudio::AnalysisApplySelection sel {};
            const float mix01 = host.getOuterParam (ms::dsp::mrVocalStudio::analyzerMixIndex) * 0.01f;
            host.applyTakeAnalysis (mix01, sel);
            refreshFromHost();
        };
        deskPanel.addAndMakeVisible (applyAnalysisBtn);

        configureLinear (analyzerMixSlider, 0.0, 100.0, 100.0, "%");
        analyzerMixSlider.onValueChange = [this]
        {
            if (! suppressCallbacks)
                host.setOuterParam (ms::dsp::mrVocalStudio::analyzerMixIndex, static_cast<float> (analyzerMixSlider.getValue()));
        };
        deskPanel.addAndMakeVisible (analyzerMixSlider);
        deskPanel.addAndMakeVisible (analyzerMixLabel);

        configureLinear (inputTrimSlider, -24.0, 24.0, 0.0, " dB");
        inputTrimSlider.onValueChange = [this]
        {
            if (! suppressCallbacks)
                host.setOuterParam (ms::dsp::mrVocalStudio::inputTrimDbIndex, static_cast<float> (inputTrimSlider.getValue()));
        };
        deskPanel.addAndMakeVisible (inputTrimSlider);
        deskPanel.addAndMakeVisible (inputTrimLabel);

        configureLinear (outputTrimSlider, -24.0, 24.0, 0.0, " dB");
        outputTrimSlider.onValueChange = [this]
        {
            if (! suppressCallbacks)
                host.setOuterParam (ms::dsp::mrVocalStudio::outputTrimDbIndex, static_cast<float> (outputTrimSlider.getValue()));
        };
        deskPanel.addAndMakeVisible (outputTrimSlider);
        deskPanel.addAndMakeVisible (outputTrimLabel);

        configureLinear (stabilizerSlider, 0.0, 100.0, 0.0, "%");
        stabilizerSlider.onValueChange = [this]
        {
            if (! suppressCallbacks)
                host.setOuterParam (ms::dsp::mrVocalStudio::stabilizerStrengthIndex, static_cast<float> (stabilizerSlider.getValue()));
        };
        deskPanel.addAndMakeVisible (stabilizerSlider);
        deskPanel.addAndMakeVisible (stabilizerLabel);

        configureLinear (breathSlider, 0.0, 24.0, 0.0, " dB");
        breathSlider.onValueChange = [this]
        {
            if (! suppressCallbacks)
                host.setOuterParam (ms::dsp::mrVocalStudio::breathAttenDbIndex, static_cast<float> (breathSlider.getValue()));
        };
        deskPanel.addAndMakeVisible (breathSlider);
        deskPanel.addAndMakeVisible (breathLabel);

        followKeyBtn.onClick = [this]
        {
            if (! suppressCallbacks)
                host.setOuterParam (ms::dsp::mrVocalStudio::followSongKeyIndex, followKeyBtn.getToggleState() ? 1.0f : 0.0f);
        };
        deskPanel.addAndMakeVisible (followKeyBtn);

        for (int i = 0; i < 12; ++i)
            manualKeyBox.addItem (kKeyNames[static_cast<size_t> (i)], i + 1);
        manualKeyBox.onChange = [this]
        {
            if (! suppressCallbacks)
                host.setOuterParam (ms::dsp::mrVocalStudio::manualKeyIndex, static_cast<float> (manualKeyBox.getSelectedId() - 1));
        };
        deskPanel.addAndMakeVisible (manualKeyBox);

        for (int i = 0; i < 6; ++i)
            manualScaleBox.addItem (kScaleNames[static_cast<size_t> (i)], i + 1);
        manualScaleBox.onChange = [this]
        {
            if (! suppressCallbacks)
                host.setOuterParam (ms::dsp::mrVocalStudio::manualScaleIndex, static_cast<float> (manualScaleBox.getSelectedId() - 1));
        };
        deskPanel.addAndMakeVisible (manualScaleBox);

        registerBox.addItem ("Register: Auto", 1);
        registerBox.addItem ("Register: Low", 2);
        registerBox.addItem ("Register: Mid", 3);
        registerBox.addItem ("Register: High", 4);
        registerBox.onChange = [this]
        {
            if (! suppressCallbacks)
                host.setOuterParam (ms::dsp::mrVocalStudio::voiceRegisterIndex, static_cast<float> (registerBox.getSelectedId() - 1));
        };
        deskPanel.addAndMakeVisible (registerBox);

        ceilingBtn.onClick = [this]
        {
            if (! suppressCallbacks)
                host.setOuterParam (ms::dsp::mrVocalStudio::ceilingEnabledIndex, ceilingBtn.getToggleState() ? 1.0f : 0.0f);
        };
        deskPanel.addAndMakeVisible (ceilingBtn);

        configureLinear (ceilingDbSlider, -6.0, 0.0, -1.0, " dB");
        ceilingDbSlider.onValueChange = [this]
        {
            if (! suppressCallbacks)
                host.setOuterParam (ms::dsp::mrVocalStudio::ceilingDbIndex, static_cast<float> (ceilingDbSlider.getValue()));
        };
        deskPanel.addAndMakeVisible (ceilingDbSlider);

        analysisSummaryLabel.setJustificationType (juce::Justification::topLeft);
        analysisSummaryLabel.setFont (font (12.0f, FontWeight::regular));
        analysisSummaryLabel.setText ("Ready. Play or record vocal audio, then click Smart Vocal Analyze or Smart Key Finder.",
                                      juce::dontSendNotification);
        deskPanel.addAndMakeVisible (analysisSummaryLabel);

        // ---- Workspace 1: Quick Mix --------------------------------------------------
        addChildComponent (quickMixPanel);
        auto setupQmSlider = [this] (juce::Slider& s, int paramIdx, const juce::String& suffix)
        {
            configureLinear (s, 0.0, 100.0, 0.0, suffix);
            s.onValueChange = [this, &s, paramIdx]
            {
                if (! suppressCallbacks)
                    host.setOuterParam (paramIdx, static_cast<float> (s.getValue()));
            };
            quickMixPanel.addAndMakeVisible (s);
        };
        setupQmSlider (qmCompSlider, ms::dsp::mrVocalStudio::macroCompIndex, "%");
        setupQmSlider (qmDriveSlider, ms::dsp::mrVocalStudio::macroDriveIndex, "%");
        setupQmSlider (qmWarmthSlider, ms::dsp::mrVocalStudio::macroWarmthIndex, "%");
        setupQmSlider (qmPresenceSlider, ms::dsp::mrVocalStudio::macroPresenceIndex, "%");
        setupQmSlider (qmAirSlider, ms::dsp::mrVocalStudio::macroAirIndex, "%");
        setupQmSlider (qmSpaceSlider, ms::dsp::mrVocalStudio::macroSpaceIndex, "%");
        setupQmSlider (qmWidthSlider, ms::dsp::mrVocalStudio::macroWidthIndex, "%");
        setupQmSlider (qmSwellSlider, ms::dsp::mrVocalStudio::swellAmountIndex, "%");
        setupQmSlider (qmMotionSlider, ms::dsp::mrVocalStudio::macroMotionIndex, "%");

        configureLinear (qmSootherDepthSlider, 0.0, 100.0, 44.0, "%");
        qmSootherDepthSlider.onValueChange = [this]
        {
            if (suppressCallbacks) return;
            for (const auto& c : cachedRackState.children)
                if (c.effectType == "mrSoother")
                    host.setChildParam (c.childId, "depth", static_cast<float> (qmSootherDepthSlider.getValue()));
        };
        quickMixPanel.addAndMakeVisible (qmSootherDepthSlider);

        qmSootherEnableBtn.onClick = [this]
        {
            if (suppressCallbacks) return;
            for (const auto& c : cachedRackState.children)
                if (c.effectType == "mrSoother")
                    host.setChildBypass (c.childId, ! qmSootherEnableBtn.getToggleState());
            refreshFromHost();
        };
        quickMixPanel.addAndMakeVisible (qmSootherEnableBtn);

        qmSootherDeltaBtn.setClickingTogglesState (true);
        qmSootherDeltaBtn.setTooltip ("Temporary Delta audition on Mr. Soother child (never saved)");
        qmSootherDeltaBtn.onClick = [this]
        {
            for (const auto& c : cachedRackState.children)
                if (c.effectType == "mrSoother")
                    host.setSootherAudition (c.childId,
                                             qmSootherDeltaBtn.getToggleState()
                                                 ? ms::dsp::mrSoother::AuditionMode::delta
                                                 : ms::dsp::mrSoother::AuditionMode::normal);
        };
        quickMixPanel.addAndMakeVisible (qmSootherDeltaBtn);

        qmOpenDynBtn.onClick   = [this] { selectWorkspace (2); };
        qmOpenToneBtn.onClick  = [this] { selectWorkspace (2); };
        qmOpenSpaceBtn.onClick = [this] { selectWorkspace (2); };
        qmOpenSfxBtn.onClick   = [this] { selectWorkspace (2); };
        quickMixPanel.addAndMakeVisible (qmOpenDynBtn);
        quickMixPanel.addAndMakeVisible (qmOpenToneBtn);
        quickMixPanel.addAndMakeVisible (qmOpenSpaceBtn);
        quickMixPanel.addAndMakeVisible (qmOpenSfxBtn);

        // ---- Workspace 2: Signal Rack ------------------------------------------------
        addChildComponent (rackPanel);
        rackViewport.setViewedComponent (&rackListContent, false);
        rackPanel.addAndMakeVisible (rackViewport);

        int stageItemId = 1;
        for (auto et : ms::dsp::allEffectTypes)
        {
            const char* tid = ms::dsp::toString (et);
            if (ms::dsp::mrVocalStudio::isAllowedChildType (tid))
                addStageBox.addItem (ms::dsp::displayName (et), stageItemId++);
        }
        addStageBox.setSelectedId (1, juce::dontSendNotification);
        rackPanel.addAndMakeVisible (addStageBox);

        addStageBtn.onClick = [this]
        {
            int idx = 1;
            const int chosen = addStageBox.getSelectedId();
            for (auto et : ms::dsp::allEffectTypes)
            {
                const char* tid = ms::dsp::toString (et);
                if (! ms::dsp::mrVocalStudio::isAllowedChildType (tid))
                    continue;
                if (idx == chosen)
                {
                    const auto newId = host.insertChild (tid);
                    if (! newId.empty())
                        selectedChildId = newId;
                    refreshFromHost();
                    break;
                }
                ++idx;
            }
        };
        rackPanel.addAndMakeVisible (addStageBtn);

        clearSoloBtn.onClick = [this]
        {
            host.setSoloChild ("");
            refreshFromHost();
        };
        rackPanel.addAndMakeVisible (clearSoloBtn);

        rackPanel.addAndMakeVisible (childInspectorPanel);
        childInspectorTitle.setFont (font (13.0f, FontWeight::semibold));
        childInspectorPanel.addAndMakeVisible (childInspectorTitle);

        const auto& sootherPresets = ms::dsp::builtInPresets (ms::dsp::EffectType::mrSoother);
        for (int i = 0; i < static_cast<int> (sootherPresets.size()); ++i)
            sootherPresetBox.addItem (sootherPresets[static_cast<size_t> (i)].name, i + 1);
        sootherPresetBox.setTextWhenNothingSelected ("Mr. Soother Presets (44)...");
        sootherPresetBox.onChange = [this]
        {
            const int sel = sootherPresetBox.getSelectedId() - 1;
            const auto& sp = ms::dsp::builtInPresets (ms::dsp::EffectType::mrSoother);
            if (sel >= 0 && sel < static_cast<int> (sp.size()) && ! selectedChildId.empty())
            {
                host.applyChildPreset (selectedChildId, sp[static_cast<size_t> (sel)].id);
                refreshFromHost();
            }
        };
        childInspectorPanel.addAndMakeVisible (sootherPresetBox);

        for (int i = 0; i < assignSlotCount; ++i)
            assignSlotBox.addItem ("Host Assign " + juce::String (i + 1), i + 1);
        assignSlotBox.setSelectedId (1, juce::dontSendNotification);
        childInspectorPanel.addAndMakeVisible (assignSlotBox);
        childInspectorPanel.addAndMakeVisible (assignParamBox);

        assignBindBtn.onClick = [this]
        {
            const int slot = assignSlotBox.getSelectedId() - 1;
            const auto pText = assignParamBox.getText().toStdString();
            if (slot >= 0 && slot < assignSlotCount && ! selectedChildId.empty() && ! pText.empty())
            {
                AssignableBinding b;
                b.childId = selectedChildId;
                b.paramId = pText;
                b.minValue = 0.0f;
                b.maxValue = 1.0f;
                // Find real param range from DSP spec
                for (const auto& c : cachedRackState.children)
                {
                    if (c.childId == selectedChildId)
                    {
                        if (auto et = ms::dsp::effectTypeFromString (c.effectType))
                        {
                            const int pIdx = ms::dsp::paramIndex (*et, pText);
                            if (pIdx >= 0)
                            {
                                const auto& sp = ms::dsp::paramSpecs (*et)[static_cast<size_t> (pIdx)];
                                b.minValue = sp.min;
                                b.maxValue = sp.max;
                            }
                        }
                        break;
                    }
                }
                host.setAssignableBinding (slot, b);
                assignStatusLabel.setText ("Bound Assign " + juce::String (slot + 1) + " -> " + juce::String (selectedChildId) + "." + juce::String (pText),
                                           juce::dontSendNotification);
            }
        };
        childInspectorPanel.addAndMakeVisible (assignBindBtn);

        assignClearBtn.onClick = [this]
        {
            const int slot = assignSlotBox.getSelectedId() - 1;
            if (slot >= 0 && slot < assignSlotCount)
            {
                host.clearAssignableBinding (slot);
                assignStatusLabel.setText ("Cleared Assign " + juce::String (slot + 1), juce::dontSendNotification);
            }
        };
        childInspectorPanel.addAndMakeVisible (assignClearBtn);
        assignStatusLabel.setFont (font (11.0f, FontWeight::regular));
        childInspectorPanel.addAndMakeVisible (assignStatusLabel);

        // ---- Workspace 3: Reference Match --------------------------------------------
        addChildComponent (refPanel);
        loadRefBtn.onClick = [this]
        {
            activeFileChooser = std::make_unique<juce::FileChooser> ("Select Reference Vocal (WAV/AIFF)", juce::File {}, "*.wav;*.aif;*.aiff");
            activeFileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [this] (const juce::FileChooser& fc)
                {
                    const auto file = fc.getResult();
                    if (! file.existsAsFile()) return;
                    juce::AudioFormatManager fm;
                    fm.registerBasicFormats();
                    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
                    if (! reader || reader->lengthInSamples <= 0) return;
                    const int maxFrames = static_cast<int> (std::min<juce::int64> (reader->lengthInSamples, static_cast<juce::int64> (reader->sampleRate * 20.0)));
                    juce::AudioBuffer<float> buf (2, maxFrames);
                    buf.clear();
                    reader->read (&buf, 0, maxFrames, 0, true, true);
                    loadedRefL.assign (buf.getReadPointer (0), buf.getReadPointer (0) + maxFrames);
                    loadedRefR.assign (buf.getReadPointer (1), buf.getReadPointer (1) + maxFrames);
                    loadedRefSr = reader->sampleRate;
                    refFileLabel.setText ("Reference: " + file.getFileName() + " (" + juce::String (maxFrames / loadedRefSr, 1) + "s)",
                                          juce::dontSendNotification);
                });
        };
        refPanel.addAndMakeVisible (loadRefBtn);

        runRefBtn.onClick = [this]
        {
            if (loadedRefL.empty())
            {
                refReportView.setText ("Load a local WAV/AIFF reference vocal first.");
                return;
            }
            ms::dsp::mrVocalStudio::ReferenceMatchOptions opt {};
            opt.matchStrength01 = static_cast<float> (matchStrengthSlider.getValue()) * 0.01f;
            opt.includeTone = refToneToggle.getToggleState();
            opt.includeDynamics = refDynToggle.getToggleState();
            opt.includeSibilance = refSibToggle.getToggleState();
            opt.includeReverb = refRevToggle.getToggleState();
            opt.includeDelay = refDelToggle.getToggleState();
            opt.allowSootherAdjust = refSootherToggle.getToggleState();
            host.triggerReferenceMatch (loadedRefL, loadedRefR, loadedRefSr, opt);
            refReportView.setText ("Running Full-Chain Reference Match locally...");
        };
        refPanel.addAndMakeVisible (runRefBtn);

        refBeforeAfterBtn.onClick = [this]
        {
            refAuditionAfter = ! refAuditionAfter;
            refBeforeAfterBtn.setButtonText (refAuditionAfter ? "Audition: After" : "Audition: Before");
            if (refAuditionAfter)
                host.applyReferenceMatch (static_cast<float> (matchStrengthSlider.getValue()) * 0.01f);
            else
                host.restoreReferenceMatch();
            refreshFromHost();
        };
        refPanel.addAndMakeVisible (refBeforeAfterBtn);

        applyRefBtn.onClick = [this]
        {
            host.applyReferenceMatch (static_cast<float> (matchStrengthSlider.getValue()) * 0.01f);
            refreshFromHost();
        };
        refPanel.addAndMakeVisible (applyRefBtn);

        restoreRefBtn.onClick = [this]
        {
            host.restoreReferenceMatch();
            refreshFromHost();
        };
        refPanel.addAndMakeVisible (restoreRefBtn);

        configureLinear (matchStrengthSlider, 0.0, 100.0, 100.0, "%");
        matchStrengthSlider.onValueChange = [this]
        {
            if (! suppressCallbacks)
                host.setOuterParam (ms::dsp::mrVocalStudio::matchStrengthIndex, static_cast<float> (matchStrengthSlider.getValue()));
        };
        refPanel.addAndMakeVisible (matchStrengthSlider);
        refPanel.addAndMakeVisible (matchStrengthLabel);

        refToneToggle.setToggleState (true, juce::dontSendNotification);
        refDynToggle.setToggleState (true, juce::dontSendNotification);
        refSibToggle.setToggleState (true, juce::dontSendNotification);
        refRevToggle.setToggleState (true, juce::dontSendNotification);
        refDelToggle.setToggleState (true, juce::dontSendNotification);
        refSootherToggle.setToggleState (false, juce::dontSendNotification);
        refPanel.addAndMakeVisible (refToneToggle);
        refPanel.addAndMakeVisible (refDynToggle);
        refPanel.addAndMakeVisible (refSibToggle);
        refPanel.addAndMakeVisible (refRevToggle);
        refPanel.addAndMakeVisible (refDelToggle);
        refPanel.addAndMakeVisible (refSootherToggle);

        refFileLabel.setText ("No reference file loaded (measurements only; reference audio is never saved).", juce::dontSendNotification);
        refPanel.addAndMakeVisible (refFileLabel);

        refReportView.setMultiLine (true);
        refReportView.setReadOnly (true);
        refReportView.setFont (monoFont (11.5f));
        refReportView.setText ("Load a reference vocal WAV/AIFF and click Run Reference Match.");
        refPanel.addAndMakeVisible (refReportView);

        // ---- Workspace 4: Moments (12 actions) ---------------------------------------
        addChildComponent (momentsPanel);
        const auto caps = host.capabilities();
        momentsHeaderLabel.setText (
            caps.isStandalone
                ? "Timing Source: Standalone Selection / Playhead (12 Non-Destructive Vocal Moments)"
                : "Timing Source: Host Transport / Moment Trigger Parameter (12 Vocal Moments)",
            juce::dontSendNotification);
        momentsHeaderLabel.setFont (font (12.5f, FontWeight::semibold));
        momentsPanel.addAndMakeVisible (momentsHeaderLabel);

        const auto& moments = ms::dsp::mrVocalStudio::allMoments();
        for (int i = 0; i < ms::dsp::mrVocalStudio::momentCount; ++i)
        {
            auto& btn = momentButtons[static_cast<size_t> (i)];
            btn.setButtonText (moments[static_cast<size_t> (i)].name);
            btn.setTooltip (moments[static_cast<size_t> (i)].description);
            btn.onClick = [this, i]
            {
                const auto& m = ms::dsp::mrVocalStudio::allMoments()[static_cast<size_t> (i)];
                host.triggerMoment (m.kind);
                momentDetailLabel.setText (juce::String ("Triggered: ") + m.name + " - " + m.description,
                                           juce::dontSendNotification);
            };
            momentsPanel.addAndMakeVisible (btn);
        }
        momentDetailLabel.setText ("Click any Moment to trigger or audition it.", juce::dontSendNotification);
        momentsPanel.addAndMakeVisible (momentDetailLabel);

        // ---- Workspace 5: Preset Library (111 factory + Init + .mvpreset IO) ---------
        addChildComponent (presetPanel);
        presetSearchBox.setTextToShowWhenEmpty ("Search 111 factory presets...", currentLook().textFaint);
        presetSearchBox.onTextChange = [this] { rebuildPresetList(); };
        presetPanel.addAndMakeVisible (presetSearchBox);

        presetGroupBox.addItem ("All Groups", 1);
        std::set<std::string> groups;
        for (const auto& p : ms::dsp::builtInPresets (ms::dsp::EffectType::mrVocalStudio))
            if (! p.group.empty())
                groups.insert (p.group);
        int gId = 2;
        for (const auto& g : groups)
            presetGroupBox.addItem (g, gId++);
        presetGroupBox.setSelectedId (1, juce::dontSendNotification);
        presetGroupBox.onChange = [this] { rebuildPresetList(); };
        presetPanel.addAndMakeVisible (presetGroupBox);

        presetFavOnlyBtn.onClick = [this] { rebuildPresetList(); };
        presetPanel.addAndMakeVisible (presetFavOnlyBtn);

        initPresetBtn.onClick = [this]
        {
            host.loadInitPreset();
            selectedPresetId = "init";
            presetInfoLabel.setText ("Loaded Init (unity-gain dry baseline).", juce::dontSendNotification);
            refreshFromHost();
        };
        presetPanel.addAndMakeVisible (initPresetBtn);

        toggleFavBtn.onClick = [this]
        {
            if (selectedPresetId.empty()) return;
            if (favoritePresetIds.count (selectedPresetId))
                favoritePresetIds.erase (selectedPresetId);
            else
                favoritePresetIds.insert (selectedPresetId);
            rebuildPresetList();
        };
        presetPanel.addAndMakeVisible (toggleFavBtn);

        importPresetBtn.onClick = [this]
        {
            activeFileChooser = std::make_unique<juce::FileChooser> ("Import Portable Preset (.mvpreset)", juce::File {}, "*.mvpreset");
            activeFileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [this] (const juce::FileChooser& fc)
                {
                    const auto file = fc.getResult();
                    if (! file.existsAsFile()) return;
                    PresetFileData data;
                    std::string err;
                    if (loadPresetFile (std::filesystem::path (file.getFullPathName().toStdString()), data, &err)
                        && host.importPresetData (data, &err))
                    {
                        presetInfoLabel.setText ("Imported: " + juce::String (data.name), juce::dontSendNotification);
                        refreshFromHost();
                    }
                    else
                    {
                        presetInfoLabel.setText ("Import failed: " + juce::String (err), juce::dontSendNotification);
                    }
                });
        };
        presetPanel.addAndMakeVisible (importPresetBtn);

        exportPresetBtn.onClick = [this]
        {
            activeFileChooser = std::make_unique<juce::FileChooser> ("Export Portable Preset (.mvpreset)", juce::File {}, "*.mvpreset");
            activeFileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [this] (const juce::FileChooser& fc)
                {
                    auto file = fc.getResult();
                    if (file == juce::File {}) return;
                    if (! file.hasFileExtension (".mvpreset"))
                        file = file.withFileExtension (".mvpreset");
                    const auto data = host.exportPresetData (file.getFileNameWithoutExtension().toStdString(), "Lead Vocal", "User");
                    std::string err;
                    if (savePresetFile (std::filesystem::path (file.getFullPathName().toStdString()), data, &err))
                        presetInfoLabel.setText ("Exported: " + file.getFileName(), juce::dontSendNotification);
                    else
                        presetInfoLabel.setText ("Export failed: " + juce::String (err), juce::dontSendNotification);
                });
        };
        presetPanel.addAndMakeVisible (exportPresetBtn);

        presetInfoLabel.setText ("111 factory presets available offline.", juce::dontSendNotification);
        presetPanel.addAndMakeVisible (presetInfoLabel);
        presetViewport.setViewedComponent (&presetListContent, false);
        presetPanel.addAndMakeVisible (presetViewport);

        // ---- Help Overlay ------------------------------------------------------------
        addChildComponent (helpOverlay);
        helpCloseBtn.onClick = [this] { openHelpOverlay (false); };
        helpOverlay.addAndMakeVisible (helpCloseBtn);
        helpTextView.setMultiLine (true);
        helpTextView.setReadOnly (true);
        helpTextView.setFont (font (12.5f, FontWeight::regular));
        helpTextView.setText (guideContent);
        helpOverlay.addAndMakeVisible (helpTextView);

        // ---- Resize Handle -----------------------------------------------------------
        resizeHandle.setTooltip ("Drag to resize (50%..200%); double-click to reset to 100%");
        resizeHandle.onDragDelta = [this] (juce::Point<int> delta)
        {
            const float newW = std::clamp (static_cast<float> (getWidth() + delta.x), baseWidth * minScale, baseWidth * maxScale);
            const float s = std::clamp (newW / static_cast<float> (baseWidth), minScale, maxScale);
            setScaleFactor (s);
            if (onRequestResize)
                onRequestResize (static_cast<int> (std::lround (baseWidth * uiScale)),
                                 static_cast<int> (std::lround (baseHeight * uiScale)));
        };
        resizeHandle.onDoubleClickReset = [this]
        {
            setScaleFactor (1.0f);
            zoomBox.setSelectedId (100, juce::dontSendNotification);
            if (onRequestResize)
                onRequestResize (baseWidth, baseHeight);
        };
        addAndMakeVisible (resizeHandle);

        selectWorkspace (0);
        rebuildPresetList();
        refreshFromHost();
        startTimerHz (30);
    }

    MvsEditorComponent::~MvsEditorComponent()
    {
        stopTimer();
        setLookAndFeel (nullptr);
    }

    void MvsEditorComponent::setScaleFactor (float newScale)
    {
        uiScale = std::clamp (newScale, minScale, maxScale);
        resized();
        repaint();
    }

    void MvsEditorComponent::selectWorkspace (int index)
    {
        currentWorkspace = std::clamp (index, 0, 5);
        for (int i = 0; i < 6; ++i)
            workspaceTabs[static_cast<size_t> (i)].setToggleState (i == currentWorkspace, juce::dontSendNotification);
        syncWorkspaceVisibility();
        if (currentWorkspace == 2)
            rebuildRackRows();
        resized();
        repaint();
    }

    void MvsEditorComponent::syncWorkspaceVisibility()
    {
        deskPanel.setVisible (currentWorkspace == 0 && ! helpVisible);
        quickMixPanel.setVisible (currentWorkspace == 1 && ! helpVisible);
        rackPanel.setVisible (currentWorkspace == 2 && ! helpVisible);
        refPanel.setVisible (currentWorkspace == 3 && ! helpVisible);
        momentsPanel.setVisible (currentWorkspace == 4 && ! helpVisible);
        presetPanel.setVisible (currentWorkspace == 5 && ! helpVisible);
        helpOverlay.setVisible (helpVisible);
    }

    void MvsEditorComponent::openHelpOverlay (bool show)
    {
        helpVisible = show;
        syncWorkspaceVisibility();
        resized();
        repaint();
    }

    void MvsEditorComponent::loadGuideJson()
    {
        const juce::String raw (MvsBinaryData::mrvocalstudio_json, static_cast<size_t> (MvsBinaryData::mrvocalstudio_jsonSize));
        const auto parsed = juce::JSON::parse (raw);
        juce::String formatted;
        if (auto* obj = parsed.getDynamicObject())
        {
            formatted << obj->getProperty ("title").toString() << "\n\n";
            formatted << obj->getProperty ("summary").toString() << "\n\n";
            if (auto* steps = obj->getProperty ("steps").getArray())
            {
                int idx = 1;
                for (const auto& step : *steps)
                {
                    if (auto* so = step.getDynamicObject())
                    {
                        formatted << juce::String (idx++) << ". " << so->getProperty ("title").toString() << "\n";
                        formatted << so->getProperty ("body").toString() << "\n";
                        const auto hint = so->getProperty ("hint").toString();
                        if (hint.isNotEmpty())
                            formatted << "Hint: " << hint << "\n";
                        formatted << "\n";
                    }
                }
            }
        }
        else
        {
            formatted = "Mr. Vocal Studio Guide (embedded JSON).";
        }
        guideContent = formatted;
    }

    void MvsEditorComponent::applyLookChange()
    {
        lookAndFeel.syncWithCurrentLook();
        sendLookAndFeelChange();
        repaint();
    }

    void MvsEditorComponent::syncMacroKnobsFromHost()
    {
        suppressCallbacks = true;
        const auto& names   = (currentMacroBank == 0) ? kPrimaryMacroNames   : kCreativeMacroNames;
        const auto& indices = (currentMacroBank == 0) ? kPrimaryMacroIndices : kCreativeMacroIndices;
        for (int i = 0; i < 6; ++i)
        {
            macroLabels[static_cast<size_t> (i)].setText (names[static_cast<size_t> (i)], juce::dontSendNotification);
            macroSliders[static_cast<size_t> (i)].setValue (host.getOuterParam (indices[static_cast<size_t> (i)]),
                                                            juce::dontSendNotification);
        }
        suppressCallbacks = false;
    }

    void MvsEditorComponent::refreshFromHost()
    {
        suppressCallbacks = true;

        const bool bypassed = host.isBypassed();
        bypassBtn.setToggleState (! bypassed, juce::dontSendNotification);
        bypassBtn.setButtonText (bypassed ? "Bypassed" : "Active");

        const bool tracking = host.getOuterParam (ms::dsp::mrVocalStudio::trackingModeIndex) > 0.5f;
        trackingBtn.setToggleState (tracking, juce::dontSendNotification);
        trackingBtn.setButtonText (tracking ? "Tracking" : "Mixing");

        levelMatchBtn.setToggleState (host.getOuterParam (ms::dsp::mrVocalStudio::levelMatchAuditionIndex) > 0.5f,
                                      juce::dontSendNotification);

        inputTrimSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::inputTrimDbIndex), juce::dontSendNotification);
        outputTrimSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::outputTrimDbIndex), juce::dontSendNotification);
        analyzerMixSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::analyzerMixIndex), juce::dontSendNotification);
        stabilizerSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::stabilizerStrengthIndex), juce::dontSendNotification);
        breathSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::breathAttenDbIndex), juce::dontSendNotification);
        followKeyBtn.setToggleState (host.getOuterParam (ms::dsp::mrVocalStudio::followSongKeyIndex) > 0.5f, juce::dontSendNotification);
        manualKeyBox.setSelectedId (static_cast<int> (std::lround (host.getOuterParam (ms::dsp::mrVocalStudio::manualKeyIndex))) + 1,
                                    juce::dontSendNotification);
        manualScaleBox.setSelectedId (static_cast<int> (std::lround (host.getOuterParam (ms::dsp::mrVocalStudio::manualScaleIndex))) + 1,
                                      juce::dontSendNotification);
        registerBox.setSelectedId (static_cast<int> (std::lround (host.getOuterParam (ms::dsp::mrVocalStudio::voiceRegisterIndex))) + 1,
                                   juce::dontSendNotification);
        ceilingBtn.setToggleState (host.getOuterParam (ms::dsp::mrVocalStudio::ceilingEnabledIndex) > 0.5f, juce::dontSendNotification);
        ceilingDbSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::ceilingDbIndex), juce::dontSendNotification);

        qmCompSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::macroCompIndex), juce::dontSendNotification);
        qmDriveSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::macroDriveIndex), juce::dontSendNotification);
        qmWarmthSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::macroWarmthIndex), juce::dontSendNotification);
        qmPresenceSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::macroPresenceIndex), juce::dontSendNotification);
        qmAirSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::macroAirIndex), juce::dontSendNotification);
        qmSpaceSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::macroSpaceIndex), juce::dontSendNotification);
        qmWidthSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::macroWidthIndex), juce::dontSendNotification);
        qmSwellSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::swellAmountIndex), juce::dontSendNotification);
        qmMotionSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::macroMotionIndex), juce::dontSendNotification);
        matchStrengthSlider.setValue (host.getOuterParam (ms::dsp::mrVocalStudio::matchStrengthIndex), juce::dontSendNotification);

        cachedRackState = host.readRackState();
        for (const auto& c : cachedRackState.children)
        {
            if (c.effectType == "mrSoother")
            {
                qmSootherEnableBtn.setToggleState (! c.bypassed, juce::dontSendNotification);
                if (auto d = host.getChildParam (c.childId, "depth"))
                    qmSootherDepthSlider.setValue (*d, juce::dontSendNotification);
                break;
            }
        }

        suppressCallbacks = false;
        syncMacroKnobsFromHost();
        if (currentWorkspace == 2)
            rebuildRackRows();
    }

    void MvsEditorComponent::rebuildRackRows()
    {
        rackRows.clear();
        rackListContent.removeAllChildren();
        cachedRackState = host.readRackState();
        const auto soloId = host.soloChildId();

        if (selectedChildId.empty() && ! cachedRackState.children.empty())
            selectedChildId = cachedRackState.children.front().childId;

        const int rowH = 30;
        const int count = static_cast<int> (cachedRackState.children.size());
        rackListContent.setSize (std::max (420, rackViewport.getWidth() - 14), std::max (200, count * (rowH + 4) + 8));

        for (int i = 0; i < count; ++i)
        {
            const auto& c = cachedRackState.children[static_cast<size_t> (i)];
            RackRowWidgets row;
            row.childId = c.childId;

            row.selectBtn = std::make_unique<juce::TextButton> (
                juce::String (i + 1).paddedLeft ('0', 2) + " " + juce::String (c.label.empty() ? c.effectType : c.label));
            row.selectBtn->setToggleState (c.childId == selectedChildId, juce::dontSendNotification);
            row.selectBtn->onClick = [this, cid = c.childId]
            {
                selectedChildId = cid;
                rebuildRackRows();
            };

            row.powerBtn = std::make_unique<juce::TextButton> (c.bypassed ? "Off" : "On");
            row.powerBtn->setToggleState (! c.bypassed, juce::dontSendNotification);
            row.powerBtn->onClick = [this, cid = c.childId, wasByp = c.bypassed]
            {
                host.setChildBypass (cid, ! wasByp);
                rebuildRackRows();
            };

            row.soloBtn = std::make_unique<juce::TextButton> ("S");
            row.soloBtn->setToggleState (soloId == c.childId, juce::dontSendNotification);
            row.soloBtn->onClick = [this, cid = c.childId, isSolo = (soloId == c.childId)]
            {
                host.setSoloChild (isSolo ? "" : cid);
                rebuildRackRows();
            };

            row.linkBtn = std::make_unique<juce::TextButton> ("Lnk");
            row.linkBtn->setToggleState (c.macroLinked, juce::dontSendNotification);
            row.linkBtn->onClick = [this, cid = c.childId, wasLnk = c.macroLinked]
            {
                host.setChildMacroLinked (cid, ! wasLnk);
                rebuildRackRows();
            };

            row.lockBtn = std::make_unique<juce::TextButton> ("Lck");
            row.lockBtn->setToggleState (c.locked, juce::dontSendNotification);
            row.lockBtn->onClick = [this, cid = c.childId, wasLck = c.locked]
            {
                host.setChildLocked (cid, ! wasLck);
                rebuildRackRows();
            };

            row.upBtn = std::make_unique<juce::TextButton> ("^");
            row.upBtn->setEnabled (i > 0);
            row.upBtn->onClick = [this, cid = c.childId, i]
            {
                host.moveChild (cid, i - 1);
                rebuildRackRows();
            };

            row.downBtn = std::make_unique<juce::TextButton> ("v");
            row.downBtn->setEnabled (i + 1 < count);
            row.downBtn->onClick = [this, cid = c.childId, i]
            {
                host.moveChild (cid, i + 1);
                rebuildRackRows();
            };

            row.removeBtn = std::make_unique<juce::TextButton> ("X");
            row.removeBtn->onClick = [this, cid = c.childId]
            {
                host.removeChild (cid);
                if (selectedChildId == cid) selectedChildId.clear();
                rebuildRackRows();
            };

            const int y = 4 + i * (rowH + 4);
            int x = 4;
            const int totalW = rackListContent.getWidth() - 8;
            const int controlsW = 42 + 28 + 38 + 38 + 26 + 26 + 26 + 18;
            const int nameW = std::max (120, totalW - controlsW);

            row.selectBtn->setBounds (x, y, nameW, rowH); x += nameW + 3;
            row.powerBtn->setBounds  (x, y, 40, rowH);    x += 43;
            row.soloBtn->setBounds   (x, y, 26, rowH);    x += 29;
            row.linkBtn->setBounds   (x, y, 36, rowH);    x += 39;
            row.lockBtn->setBounds   (x, y, 36, rowH);    x += 39;
            row.upBtn->setBounds     (x, y, 24, rowH);    x += 27;
            row.downBtn->setBounds   (x, y, 24, rowH);    x += 27;
            row.removeBtn->setBounds (x, y, 24, rowH);

            rackListContent.addAndMakeVisible (*row.selectBtn);
            rackListContent.addAndMakeVisible (*row.powerBtn);
            rackListContent.addAndMakeVisible (*row.soloBtn);
            rackListContent.addAndMakeVisible (*row.linkBtn);
            rackListContent.addAndMakeVisible (*row.lockBtn);
            rackListContent.addAndMakeVisible (*row.upBtn);
            rackListContent.addAndMakeVisible (*row.downBtn);
            rackListContent.addAndMakeVisible (*row.removeBtn);

            rackRows.push_back (std::move (row));
        }

        rebuildChildInspector();
    }

    void MvsEditorComponent::rebuildChildInspector()
    {
        for (auto& cp : childParamControls)
        {
            childInspectorPanel.removeChildComponent (cp.label.get());
            childInspectorPanel.removeChildComponent (cp.slider.get());
        }
        childParamControls.clear();
        assignParamBox.clear (juce::dontSendNotification);

        const ms::dsp::mrVocalStudio::ChildNodeSpec* selected = nullptr;
        for (const auto& c : cachedRackState.children)
        {
            if (c.childId == selectedChildId)
            {
                selected = &c;
                break;
            }
        }

        if (selected == nullptr)
        {
            childInspectorTitle.setText ("Select a stage to inspect", juce::dontSendNotification);
            sootherPresetBox.setVisible (false);
            return;
        }

        childInspectorTitle.setText (juce::String (selected->label) + " (" + juce::String (selected->effectType) + ")",
                                     juce::dontSendNotification);
        sootherPresetBox.setVisible (selected->effectType == "mrSoother");

        if (auto et = ms::dsp::effectTypeFromString (selected->effectType))
        {
            const auto& specs = ms::dsp::paramSpecs (*et);
            const int maxShown = std::min<int> (8, static_cast<int> (specs.size()));
            for (int i = 0; i < static_cast<int> (specs.size()); ++i)
                assignParamBox.addItem (specs[static_cast<size_t> (i)].id, i + 1);
            if (assignParamBox.getNumItems() > 0)
                assignParamBox.setSelectedId (1, juce::dontSendNotification);

            for (int i = 0; i < maxShown; ++i)
            {
                const auto& sp = specs[static_cast<size_t> (i)];
                ChildParamControl ctrl;
                ctrl.paramId = sp.id;
                ctrl.label = std::make_unique<juce::Label> (juce::String {}, juce::String (sp.name));
                ctrl.label->setFont (font (11.0f, FontWeight::regular));
                ctrl.slider = std::make_unique<juce::Slider>();
                configureLinear (*ctrl.slider, sp.min, sp.max, sp.defaultValue,
                                 sp.unit && sp.unit[0] ? juce::String (" ") + sp.unit : juce::String {});
                const auto cur = host.getChildParam (selected->childId, sp.id);
                ctrl.slider->setValue (cur.value_or (sp.defaultValue), juce::dontSendNotification);
                ctrl.slider->onValueChange = [this, cid = selected->childId, pid = std::string (sp.id), sl = ctrl.slider.get()]
                {
                    if (! suppressCallbacks)
                        host.setChildParam (cid, pid, static_cast<float> (sl->getValue()));
                };
                childInspectorPanel.addAndMakeVisible (*ctrl.label);
                childInspectorPanel.addAndMakeVisible (*ctrl.slider);
                childParamControls.push_back (std::move (ctrl));
            }
        }
        resized();
    }

    void MvsEditorComponent::rebuildPresetList()
    {
        presetButtons.clear();
        presetListContent.removeAllChildren();

        const auto query = presetSearchBox.getText().trim().toLowerCase();
        const auto selectedGroup = presetGroupBox.getSelectedId() > 1 ? presetGroupBox.getText() : juce::String {};
        const bool favOnly = presetFavOnlyBtn.getToggleState();

        const auto& allPresets = ms::dsp::builtInPresets (ms::dsp::EffectType::mrVocalStudio);
        std::vector<const ms::dsp::BuiltInPreset*> filtered;
        filtered.reserve (allPresets.size());

        for (const auto& p : allPresets)
        {
            if (favOnly && favoritePresetIds.count (p.id) == 0)
                continue;
            if (selectedGroup.isNotEmpty() && selectedGroup != juce::String (p.group))
                continue;
            if (query.isNotEmpty())
            {
                const juce::String hay = (juce::String (p.name) + " " + p.group + " " + p.description).toLowerCase();
                if (! hay.contains (query))
                    continue;
            }
            filtered.push_back (&p);
        }

        const int cols = 3;
        const int rowH = 34;
        const int rows = (static_cast<int> (filtered.size()) + cols - 1) / cols;
        const int contentW = std::max (400, presetViewport.getWidth() - 14);
        presetListContent.setSize (contentW, std::max (180, rows * (rowH + 6) + 8));
        const int colW = (contentW - (cols + 1) * 6) / cols;

        for (int i = 0; i < static_cast<int> (filtered.size()); ++i)
        {
            const auto* p = filtered[static_cast<size_t> (i)];
            const bool isFav = favoritePresetIds.count (p->id) > 0;
            auto btn = std::make_unique<juce::TextButton> ((isFav ? "* " : "") + juce::String (p->name));
            btn->setTooltip (juce::String (p->group) + ": " + juce::String (p->description));
            btn->setToggleState (p->id == selectedPresetId, juce::dontSendNotification);
            btn->onClick = [this, pid = p->id, pname = p->name, pdesc = p->description]
            {
                if (host.loadFactoryPreset (pid))
                {
                    selectedPresetId = pid;
                    presetInfoLabel.setText (juce::String (pname) + " - " + juce::String (pdesc), juce::dontSendNotification);
                    refreshFromHost();
                    rebuildPresetList();
                }
            };
            const int r = i / cols;
            const int c = i % cols;
            btn->setBounds (6 + c * (colW + 6), 4 + r * (rowH + 6), colW, rowH);
            presetListContent.addAndMakeVisible (*btn);
            presetButtons.push_back (std::move (btn));
        }
    }

    void MvsEditorComponent::timerCallback()
    {
        telemetry = host.readTelemetry();
        clipResetBtn.setToggleState (telemetry.clipL || telemetry.clipR, juce::dontSendNotification);

        // Update Vocal Desk analysis/key readouts if new results arrived
        if (currentWorkspace == 0)
        {
            juce::String summary;
            if (host.isAnalysisBusy())
            {
                summary = "Analyzing audio locally on background worker...";
            }
            else
            {
                if (const auto ta = host.lastTakeAnalysis())
                {
                    if (ta->valid)
                    {
                        summary << "Take Analysis: RMS " << juce::String (ta->activeRmsDb, 1) << " dBFS, "
                                << "Proposed Trim " << juce::String (ta->proposedInputTrimDb, 1) << " dB, "
                                << "Cuts: " << juce::String (static_cast<int> (ta->correctiveCuts.size()));
                        if (ta->sibilanceDetected)
                            summary << ", Sibilance @ " << juce::String (ta->sibilanceFreqHz, 0) << " Hz";
                        summary << "\n";
                    }
                    else if (! ta->rejectionReason.empty())
                    {
                        summary << "Analyze: " << juce::String (ta->rejectionReason) << "\n";
                    }
                }
                if (const auto ka = host.lastKeyAnalysis())
                {
                    if (ka->valid && ! ka->candidates.empty())
                    {
                        const auto& best = ka->candidates.front();
                        summary << "Detected Key: " << juce::String (best.name)
                                << " (" << juce::String (best.confidence * 100.0f, 0) << "% conf)";
                    }
                    else if (! ka->notice.empty())
                    {
                        summary << "Key Finder: " << juce::String (ka->notice);
                    }
                }
            }
            if (summary.isNotEmpty())
                analysisSummaryLabel.setText (summary, juce::dontSendNotification);
        }
        else if (currentWorkspace == 3)
        {
            if (const auto rep = host.lastReferenceReport())
            {
                if (rep->valid)
                {
                    juce::String txt;
                    txt << "Loudness diff (ref - user): " << juce::String (rep->loudnessDiffLu, 1) << " LU\n";
                    txt << "--- How Close ---\n";
                    for (const auto& row : rep->howClose)
                        txt << row.dimension << ": " << ms::dsp::mrVocalStudio::matchVerdictLabel (row.verdict)
                            << " (before " << juce::String (row.beforeDistance, 2)
                            << " -> after " << juce::String (row.afterDistance, 2) << ")\n";
                    txt << "--- What Changes ---\n";
                    for (const auto& ch : rep->whatChanges)
                        txt << "[" << ch.section << "] " << ch.label << ": "
                            << juce::String (ch.beforeValue, 1) << " -> " << juce::String (ch.proposedValue, 1)
                            << " " << ch.unit << "\n";
                    if (refReportView.getText() != txt)
                        refReportView.setText (txt, false);
                }
            }
        }

        if (! reducedMotion)
            repaint();
    }

    bool MvsEditorComponent::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::escapeKey && helpVisible)
        {
            openHelpOverlay (false);
            return true;
        }
        const auto ch = key.getTextCharacter();
        if (ch >= '1' && ch <= '6')
        {
            selectWorkspace (static_cast<int> (ch - '1'));
            return true;
        }
        if (ch == 'b' || ch == 'B')
        {
            host.setBypassed (! host.isBypassed());
            refreshFromHost();
            return true;
        }
        if (key == juce::KeyPress::spaceKey && host.capabilities().isStandalone)
        {
            host.standalonePlayToggle();
            return true;
        }
        return false;
    }

    void MvsEditorComponent::paint (juce::Graphics& g)
    {
        const auto& l = currentLook();
        g.fillAll (l.canvas);

        const int w = getWidth();
        const int h = getHeight();
        const int headerH = 44;
        const int tabH = 30;
        const int macroH = 114;

        // Header bar background
        g.setColour (l.panel);
        g.fillRect (0, 0, w, headerH);
        g.setColour (l.hairline);
        g.fillRect (0, headerH - 1, w, 1);

        // Product Title
        g.setColour (l.text);
        g.setFont (l.editorialHeadings ? displayFont (20.0f) : font (15.5f, FontWeight::semibold));
        g.drawText (productName, 12, 0, 175, headerH, juce::Justification::centredLeft);

        // Tab strip background
        g.setColour (l.raised);
        g.fillRect (0, headerH, w, tabH);
        g.setColour (l.hairline);
        g.fillRect (0, headerH + tabH - 1, w, 1);

        // Bottom Macro bar background
        const int macroY = h - macroH;
        g.setColour (l.panel);
        g.fillRect (0, macroY, w, macroH);
        g.setColour (l.hairline);
        g.fillRect (0, macroY, w, 1);

        // Real-time stereo VU meters on the right of the macro bar
        const int meterX = w - 118;
        const int meterY = macroY + 14;
        const int meterH = macroH - 28;
        const int barW = 10;

        auto drawMeter = [&] (int x, float db)
        {
            g.setColour (l.meterTrack);
            g.fillRoundedRectangle (static_cast<float> (x), static_cast<float> (meterY),
                                    static_cast<float> (barW), static_cast<float> (meterH), 3.0f);
            const float norm = dbToMeterNorm (db);
            const float fillH = norm * static_cast<float> (meterH);
            if (fillH > 1.0f)
            {
                const juce::Colour col = (db > -3.0f) ? l.meterHigh : (db > -12.0f ? l.meterMid : l.meterLow);
                g.setColour (col);
                g.fillRoundedRectangle (static_cast<float> (x),
                                        static_cast<float> (meterY + meterH) - fillH,
                                        static_cast<float> (barW), fillH, 3.0f);
            }
        };

        drawMeter (meterX,      telemetry.inputVuDbL);
        drawMeter (meterX + 12, telemetry.inputVuDbR);
        drawMeter (meterX + 34, telemetry.outputVuDbL);
        drawMeter (meterX + 46, telemetry.outputVuDbR);

        g.setColour (l.textDim);
        g.setFont (monoFont (9.5f));
        g.drawText ("IN",  meterX,      macroY + 2, 24, 12, juce::Justification::centred);
        g.drawText ("OUT", meterX + 32, macroY + 2, 26, 12, juce::Justification::centred);

        // Vocal Desk live pitch / latency / waveform panel
        if (currentWorkspace == 0 && ! helpVisible)
        {
            const auto scopeArea = juce::Rectangle<int> (16, headerH + tabH + 12, w - 32, 96);
            g.setColour (l.raised);
            g.fillRoundedRectangle (scopeArea.toFloat(), l.radius);
            g.setColour (l.line);
            g.drawRoundedRectangle (scopeArea.toFloat(), l.radius, 1.0f);

            // Draw live output waveform from telemetry
            juce::Path wave;
            const float sx = static_cast<float> (scopeArea.getX() + 10);
            const float sw = static_cast<float> (scopeArea.getWidth() - 20);
            const float midY = static_cast<float> (scopeArea.getCentreY());
            const float amp = static_cast<float> (scopeArea.getHeight()) * 0.36f;
            for (int i = 0; i < ms::dsp::mrVocalStudio::waveformPoints; ++i)
            {
                const float x = sx + (static_cast<float> (i) / static_cast<float> (ms::dsp::mrVocalStudio::waveformPoints - 1)) * sw;
                const float y = midY - std::clamp (telemetry.outputWave[static_cast<size_t> (i)], -1.0f, 1.0f) * amp;
                if (i == 0) wave.startNewSubPath (x, y);
                else        wave.lineTo (x, y);
            }
            g.setColour (l.accent);
            g.strokePath (wave, juce::PathStrokeType (1.8f));

            // Telemetry text overlay
            g.setColour (l.textDim);
            g.setFont (monoFont (11.0f));
            juce::String info;
            info << "Latency: " << juce::String (telemetry.totalLatencyMs, 1) << " ms ("
                 << telemetry.totalLatencySamples << " smp)  |  ";
            if (telemetry.voiced && telemetry.detectedPitchHz > 20.0f)
                info << "Pitch: " << juce::String (telemetry.detectedPitchHz, 1) << " Hz";
            else
                info << "Pitch: --";
            info << "  |  Breath GR: " << juce::String (telemetry.breathReductionDb, 1) << " dB";
            if (telemetry.trackingActive)
                info << "  |  TRACKING";
            g.drawText (info, scopeArea.reduced (10, 6), juce::Justification::topLeft);
        }

        // Quick Mix card outlines
        if (currentWorkspace == 1 && ! helpVisible)
        {
            const auto content = juce::Rectangle<int> (12, headerH + tabH + 8, w - 24, h - headerH - tabH - macroH - 16);
            const int cardW = (content.getWidth() - 18) / 4;
            constexpr std::array<const char*, 4> cardTitles { "Dynamics", "Tone + Mr. Soother", "Space", "SFX" };
            for (int i = 0; i < 4; ++i)
            {
                const auto card = juce::Rectangle<int> (content.getX() + i * (cardW + 6), content.getY(), cardW, content.getHeight());
                g.setColour (l.raised);
                g.fillRoundedRectangle (card.toFloat(), l.radius);
                g.setColour (l.line);
                g.drawRoundedRectangle (card.toFloat(), l.radius, 1.0f);
                g.setColour (l.text);
                g.setFont (font (13.0f, FontWeight::semibold));
                g.drawText (cardTitles[static_cast<size_t> (i)], card.reduced (10, 8), juce::Justification::topLeft);
            }
        }
    }

    void MvsEditorComponent::resized()
    {
        const int w = getWidth();
        const int h = getHeight();
        const int headerH = 44;
        const int tabH = 30;
        const int macroH = 114;

        // Header layout
        int hx = 190;
        bypassBtn.setBounds     (hx, 9, 68, 26); hx += 74;
        trackingBtn.setBounds   (hx, 9, 72, 26); hx += 78;
        slotABtn.setBounds      (hx, 9, 28, 26); hx += 32;
        slotBBtn.setBounds      (hx, 9, 28, 26); hx += 36;
        levelMatchBtn.setBounds (hx, 9, 76, 26);

        int rx = w - 10;
        helpBtn.setBounds (rx - 28, 9, 28, 26); rx -= 34;
        reducedMotionBtn.setBounds (rx - 64, 9, 64, 26); rx -= 70;
        zoomBox.setBounds (rx - 74, 9, 74, 26); rx -= 80;
        lookBox.setBounds (rx - 142, 9, 142, 26);

        // Workspace tabs
        const int tabW = std::max (80, (w - 24) / 6);
        for (int i = 0; i < 6; ++i)
            workspaceTabs[static_cast<size_t> (i)].setBounds (12 + i * tabW, headerH + 3, tabW - 4, tabH - 6);

        // Content area
        const auto content = juce::Rectangle<int> (12, headerH + tabH + 8, w - 24, std::max (120, h - headerH - tabH - macroH - 16));
        deskPanel.setBounds (content);
        quickMixPanel.setBounds (content);
        rackPanel.setBounds (content);
        refPanel.setBounds (content);
        momentsPanel.setBounds (content);
        presetPanel.setBounds (content);
        helpOverlay.setBounds (content);

        // Workspace 0: Vocal Desk layout
        {
            const int cw = deskPanel.getWidth();
            int y = 110;
            analyzeBtn.setBounds (4, y, 165, 28);
            keyFinderBtn.setBounds (177, y, 145, 28);
            applyAnalysisBtn.setBounds (330, y, 130, 28);
            analyzerMixLabel.setBounds (470, y + 4, 90, 20);
            analyzerMixSlider.setBounds (560, y + 2, std::max (120, cw - 570), 24);
            y += 38;

            const int colW = (cw - 24) / 2;
            inputTrimLabel.setBounds (4, y, 86, 22);
            inputTrimSlider.setBounds (92, y, colW - 96, 24);
            outputTrimLabel.setBounds (colW + 16, y, 86, 22);
            outputTrimSlider.setBounds (colW + 104, y, colW - 108, 24);
            y += 30;

            stabilizerLabel.setBounds (4, y, 86, 22);
            stabilizerSlider.setBounds (92, y, colW - 96, 24);
            breathLabel.setBounds (colW + 16, y, 86, 22);
            breathSlider.setBounds (colW + 104, y, colW - 108, 24);
            y += 34;

            followKeyBtn.setBounds (4, y, 135, 24);
            manualKeyBox.setBounds (144, y, 70, 24);
            manualScaleBox.setBounds (220, y, 150, 24);
            registerBox.setBounds (378, y, 136, 24);
            ceilingBtn.setBounds (522, y, 80, 24);
            ceilingDbSlider.setBounds (604, y, std::max (110, cw - 610), 24);
            y += 32;

            analysisSummaryLabel.setBounds (4, y, cw - 8, std::max (40, deskPanel.getHeight() - y - 4));
        }

        // Workspace 1: Quick Mix layout
        {
            const int cw = quickMixPanel.getWidth();
            const int ch = quickMixPanel.getHeight();
            const int cardW = (cw - 18) / 4;
            auto layoutCard = [&] (int idx, juce::TextButton& openBtn)
            {
                const int x = idx * (cardW + 6) + 10;
                const int innerW = cardW - 20;
                openBtn.setBounds (x, ch - 34, innerW, 24);
                return juce::Rectangle<int> (x, 36, innerW, ch - 78);
            };

            const auto c0 = layoutCard (0, qmOpenDynBtn);
            qmCompSlider.setBounds  (c0.getX(), c0.getY() + 10, c0.getWidth(), 26);
            qmDriveSlider.setBounds (c0.getX(), c0.getY() + 48, c0.getWidth(), 26);

            const auto c1 = layoutCard (1, qmOpenToneBtn);
            qmWarmthSlider.setBounds       (c1.getX(), c1.getY() + 6,   c1.getWidth(), 24);
            qmPresenceSlider.setBounds     (c1.getX(), c1.getY() + 36,  c1.getWidth(), 24);
            qmAirSlider.setBounds          (c1.getX(), c1.getY() + 66,  c1.getWidth(), 24);
            qmSootherEnableBtn.setBounds   (c1.getX(), c1.getY() + 100, c1.getWidth() - 62, 24);
            qmSootherDeltaBtn.setBounds    (c1.getRight() - 58, c1.getY() + 100, 58, 24);
            qmSootherDepthSlider.setBounds (c1.getX(), c1.getY() + 130, c1.getWidth(), 24);

            const auto c2 = layoutCard (2, qmOpenSpaceBtn);
            qmSpaceSlider.setBounds (c2.getX(), c2.getY() + 10, c2.getWidth(), 26);
            qmWidthSlider.setBounds (c2.getX(), c2.getY() + 48, c2.getWidth(), 26);

            const auto c3 = layoutCard (3, qmOpenSfxBtn);
            qmSwellSlider.setBounds  (c3.getX(), c3.getY() + 10, c3.getWidth(), 26);
            qmMotionSlider.setBounds (c3.getX(), c3.getY() + 48, c3.getWidth(), 26);
        }

        // Workspace 2: Signal Rack layout
        {
            const int cw = rackPanel.getWidth();
            const int ch = rackPanel.getHeight();
            const int leftW = static_cast<int> (cw * 0.56f);
            addStageBox.setBounds (0, 0, 210, 26);
            addStageBtn.setBounds (216, 0, 100, 26);
            clearSoloBtn.setBounds (322, 0, 90, 26);
            rackViewport.setBounds (0, 32, leftW, ch - 32);

            childInspectorPanel.setBounds (leftW + 10, 0, cw - leftW - 10, ch);
            const int iw = childInspectorPanel.getWidth();
            childInspectorTitle.setBounds (4, 2, iw - 8, 24);
            int iy = 30;
            if (sootherPresetBox.isVisible())
            {
                sootherPresetBox.setBounds (4, iy, iw - 8, 24);
                iy += 30;
            }
            for (auto& cp : childParamControls)
            {
                cp.label->setBounds (4, iy, 105, 22);
                cp.slider->setBounds (112, iy, std::max (80, iw - 116), 22);
                iy += 25;
            }
            const int ay = std::max (iy + 6, ch - 62);
            assignSlotBox.setBounds (4, ay, 118, 24);
            assignParamBox.setBounds (126, ay, std::max (80, iw - 266), 24);
            assignBindBtn.setBounds (iw - 134, ay, 66, 24);
            assignClearBtn.setBounds (iw - 64, ay, 60, 24);
            assignStatusLabel.setBounds (4, ay + 28, iw - 8, 20);
        }

        // Workspace 3: Reference Match layout
        {
            const int cw = refPanel.getWidth();
            const int ch = refPanel.getHeight();
            loadRefBtn.setBounds (0, 0, 185, 26);
            runRefBtn.setBounds (191, 0, 148, 26);
            refBeforeAfterBtn.setBounds (345, 0, 120, 26);
            applyRefBtn.setBounds (471, 0, 96, 26);
            restoreRefBtn.setBounds (573, 0, 126, 26);

            matchStrengthLabel.setBounds (0, 34, 100, 22);
            matchStrengthSlider.setBounds (102, 34, 220, 24);
            refToneToggle.setBounds (332, 34, 65, 24);
            refDynToggle.setBounds (400, 34, 88, 24);
            refSibToggle.setBounds (490, 34, 88, 24);
            refRevToggle.setBounds (580, 34, 76, 24);
            refDelToggle.setBounds (658, 34, 70, 24);
            refSootherToggle.setBounds (730, 34, 118, 24);

            refFileLabel.setBounds (0, 62, cw, 20);
            refReportView.setBounds (0, 86, cw, std::max (80, ch - 86));
        }

        // Workspace 4: Moments layout
        {
            const int cw = momentsPanel.getWidth();
            const int ch = momentsPanel.getHeight();
            momentsHeaderLabel.setBounds (0, 0, cw, 24);
            const int cols = 4;
            const int rows = 3;
            const int btnW = (cw - (cols - 1) * 8) / cols;
            const int btnH = std::max (42, (ch - 64 - (rows - 1) * 8) / rows);
            for (int i = 0; i < ms::dsp::mrVocalStudio::momentCount; ++i)
            {
                const int r = i / cols;
                const int c = i % cols;
                momentButtons[static_cast<size_t> (i)].setBounds (c * (btnW + 8), 32 + r * (btnH + 8), btnW, btnH);
            }
            momentDetailLabel.setBounds (0, ch - 24, cw, 22);
        }

        // Workspace 5: Preset Library layout
        {
            const int cw = presetPanel.getWidth();
            const int ch = presetPanel.getHeight();
            presetSearchBox.setBounds (0, 0, 210, 26);
            presetGroupBox.setBounds (216, 0, 150, 26);
            presetFavOnlyBtn.setBounds (372, 0, 86, 26);
            initPresetBtn.setBounds (464, 0, 54, 26);
            toggleFavBtn.setBounds (524, 0, 54, 26);
            importPresetBtn.setBounds (cw - 248, 0, 120, 26);
            exportPresetBtn.setBounds (cw - 122, 0, 122, 26);

            presetInfoLabel.setBounds (0, 30, cw, 20);
            presetViewport.setBounds (0, 54, cw, std::max (80, ch - 54));
        }

        // Help Overlay layout
        {
            const int cw = helpOverlay.getWidth();
            const int ch = helpOverlay.getHeight();
            helpCloseBtn.setBounds (cw - 110, 0, 110, 26);
            helpTextView.setBounds (0, 32, cw, std::max (80, ch - 32));
        }

        // Bottom Macro Bar layout
        const int macroY = h - macroH;
        bankPrimaryBtn.setBounds  (12, macroY + 18, 78, 28);
        bankCreativeBtn.setBounds (12, macroY + 54, 78, 28);

        const int knobsStartX = 104;
        const int knobsEndX = w - 130;
        const int slotW = std::max (64, (knobsEndX - knobsStartX) / 6);
        for (int i = 0; i < 6; ++i)
        {
            const int kx = knobsStartX + i * slotW;
            macroLabels[static_cast<size_t> (i)].setBounds (kx, macroY + 4, slotW - 4, 16);
            macroSliders[static_cast<size_t> (i)].setBounds (kx, macroY + 20, slotW - 4, macroH - 24);
        }

        clipResetBtn.setBounds (w - 52, macroY + 18, 42, 24);
        resizeHandle.setBounds (w - 18, h - 18, 18, 18);
    }
}
