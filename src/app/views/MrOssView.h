#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrOss.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ms::app
{
    /** Native JUCE v5.1 editor for "Mr OSS" (Variable-mu limiting amplifier, ADR-0188).
        Preserves the exact 840 x 430 logical client area with 50%-200% aspect-locked scaling,
        all 14 parameter IDs/ranges/curves, 21 read-only factory presets + user .mseffect
        presets, Undo-safe A/B compare & directional copy, single bidirectional Power <->
        host bypass path, live 30 Hz telemetry & non-linear GR VU ballistics (with High
        Contrast flat meter variant), real external sidechain routing & missing-key safety,
        clickable header identity & 1x/4x oversampling selector with 0/16 sample latency
        readout, editable numeric readouts, and an inline 14-parameter Controls drawer. */
    class MrOssView final : public juce::Component,
                            private Studio::Listener,
                            private juce::Timer
    {
    public:
        MrOssView (Studio&, model::Id effectId);
        ~MrOssView() override;

        static constexpr int baseWidth = 840;
        static constexpr int baseHeight = 430;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;

        [[nodiscard]] static float clampScale (float s) noexcept
        {
            return juce::jlimit (minScale, maxScale, std::isfinite (s) ? s : defaultScale);
        }

        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        /** Exact non-linear GR dB -> [0..1] VU scale mapping (-20 dB = 0.0, 0 dB = 1.0). */
        [[nodiscard]] static float vuNormForGrDb (float grDb) noexcept;

        /** Called when the user drags the bottom-right corner handle or chooses a zoom level. */
        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        // Public control / verification hooks (zero synthetic data; bound to real model & telemetry)
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;

        void selectBank (int bankIndex);
        [[nodiscard]] int activeBankIndex() const noexcept { return activeAbSlot; }
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();

        bool applyFactoryPresetByName (const juce::String& name);
        [[nodiscard]] juce::String currentPresetDisplayText() const;
        [[nodiscard]] bool isDeleteUserPresetEnabled() const noexcept;
        [[nodiscard]] bool commitNumericValueText (const char* paramId, const juce::String& text);

        void triggerPowerToggle();
        void triggerInterstageToggle();
        void triggerExtScToggle();
        void triggerOversampleToggle();
        void triggerInit();

        [[nodiscard]] juce::String meterReadoutText() const;
        [[nodiscard]] juce::String detectorStatusText() const;
        [[nodiscard]] int displayedLatencySamples() const noexcept { return oversample4x ? 16 : 0; }
        [[nodiscard]] bool isEffectivelyBypassed() const noexcept { return bypassed; }
        [[nodiscard]] bool hasSupportedHelpGuide() const noexcept { return helpGuideAvailable; }

        /** Feeds real observed telemetry from an offline dsp::Effect instance during headless tests. */
        void applyObservedTelemetry (const dsp::mrOss::Telemetry& t, bool snapBallistics = false);

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct ResizeHandle;
        struct IdentityButton;
        struct IconPillButton;
        struct PresetSelectorButton;
        struct AbSegmentedControl;
        struct SwitchPillControl;
        struct OversampleSegmentedControl;
        struct FooterTextButton;
        struct RotaryDialControl;
        struct ValuePillButton;
        struct ControlsDrawer;
        struct KeyBoxLnf;

        struct PresetEntry
        {
            juce::String name;
            juce::String group;
            bool isFactory = true;
            std::vector<float> values;
            juce::File file;
        };

        void projectChanged() override;
        void libraryChanged() override;
        void timerCallback() override;
        void refresh();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] juce::String channelContextLabel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);

        void wireDial (RotaryDialControl&, ValuePillButton&, const char* paramId);
        void togglePower();
        void toggleBoolParam (const char* paramId, float defaultVal);
        void setOversampling (bool enable4x);
        void toggleOversampling();

        // Preset bar & categorized popup menu
        void reloadPresets();
        void syncPresetSelection (const model::Effect&);
        void showCategorizedPresetMenu();
        void applyPreset (int index);
        void stepPreset (int delta);
        void resetToInit();
        void restoreLoadedPresetInActiveBank();
        void askToSaveUserPreset();
        void askToDeleteUserPreset();
        void showRatioPopupMenu();
        void showInlineEditor (const char* paramId, ValuePillButton& anchor);
        void dismissInlineEditor (bool commit);

        // Undo-safe A/B compare & copy
        void captureActiveSlot (const model::Effect&);
        void switchAbSlot (int targetSlot);
        void copyAbSlot();

        // Toast, Help & Zoom menus
        void showToast (const juce::String& message);
        void showScaleMenu (juce::Point<int> screenPoint);
        void openHelpGuideIfAvailable();

        // Pure vector v5.1 painting helpers
        void paintHeader (juce::Graphics&, float ox, float oy, float s) const;
        void paintPanels (juce::Graphics&, float ox, float oy, float s) const;
        void paintAnalogVuMeter (juce::Graphics&, juce::Rectangle<float> bezel, float s) const;
        void paintDialScalesAndLabels (juce::Graphics&, float ox, float oy, float s) const;
        void paintDetectorAndSignalLabels (juce::Graphics&, float ox, float oy, float s) const;
        void paintFooter (juce::Graphics&, float ox, float oy, float s) const;
        void paintOverlays (juce::Graphics&, float ox, float oy, float s) const;

        [[nodiscard]] juce::String formatParamValue (const char* paramId, double val, bool verbose) const;
        [[nodiscard]] bool hasValidSidechainKey() const noexcept;
        [[nodiscard]] juce::Colour mainAccentColour() const noexcept;
        [[nodiscard]] juce::Colour detectorAccentColour() const noexcept;

        Studio& studio;
        model::Id effectId;

        // Header controls (y: 0..52)
        std::unique_ptr<IdentityButton> identityBtn;
        std::unique_ptr<IconPillButton> prevPresetBtn;
        std::unique_ptr<PresetSelectorButton> presetMenuBtn;
        std::unique_ptr<IconPillButton> nextPresetBtn;
        std::unique_ptr<IconPillButton> restorePresetBtn;
        std::unique_ptr<AbSegmentedControl> abSegment;
        std::unique_ptr<IconPillButton> copyAbBtn;
        std::unique_ptr<SwitchPillControl> headerActiveSwitch;

        // Amplifier panel controls (y: 62..224)
        std::unique_ptr<RotaryDialControl> inputKnob;
        std::unique_ptr<RotaryDialControl> ratioKnob;
        std::unique_ptr<RotaryDialControl> attackKnob;
        std::unique_ptr<RotaryDialControl> releaseKnob;
        std::unique_ptr<RotaryDialControl> outputKnob;
        std::unique_ptr<ValuePillButton> inputPill;
        std::unique_ptr<ValuePillButton> ratioPill;
        std::unique_ptr<ValuePillButton> attackPill;
        std::unique_ptr<ValuePillButton> releasePill;
        std::unique_ptr<ValuePillButton> outputPill;

        // Detector panel controls (x: 12..515, y: 234..382)
        std::unique_ptr<SwitchPillControl> extScSwitch;
        std::unique_ptr<KeyBoxLnf> keyBoxLnf;
        juce::ComboBox keyBox;
        std::unique_ptr<RotaryDialControl> hpfKnob;
        std::unique_ptr<RotaryDialControl> midFreqKnob;
        std::unique_ptr<RotaryDialControl> midGainKnob;
        std::unique_ptr<RotaryDialControl> hfKnob;
        std::unique_ptr<ValuePillButton> hpfPill;
        std::unique_ptr<ValuePillButton> midFreqPill;
        std::unique_ptr<ValuePillButton> midGainPill;
        std::unique_ptr<ValuePillButton> hfPill;

        // Signal panel controls (x: 525..828, y: 234..382)
        std::unique_ptr<SwitchPillControl> powerSwitch;
        std::unique_ptr<SwitchPillControl> interstageSwitch;
        std::unique_ptr<OversampleSegmentedControl> osSegment;
        std::unique_ptr<RotaryDialControl> mixKnob;
        std::unique_ptr<ValuePillButton> mixPill;

        // Footer controls (y: 390..430)
        std::unique_ptr<FooterTextButton> controlsBtn;
        std::unique_ptr<FooterTextButton> initBtn;
        std::unique_ptr<FooterTextButton> saveBtn;
        std::unique_ptr<FooterTextButton> deleteBtn;
        std::unique_ptr<FooterTextButton> helpBtn;
        std::unique_ptr<FooterTextButton> sizeMenuBtn;
        std::unique_ptr<ResizeHandle> resizeHandle;

        // Inline numeric value editor & All-14 Controls drawer
        std::unique_ptr<juce::TextEditor> inlineEditor;
        const char* inlineParamId = nullptr;
        std::unique_ptr<ControlsDrawer> controlsDrawer;
        bool controlsDrawerOpen = false;
        bool helpGuideAvailable = false;

        // Synced hardware state
        bool bypassed = false;
        bool interstageIn = true;
        bool extScOn = false;
        bool oversample4x = false;
        int sidechainChannel = -1;
        bool sidechainRouteValid = false;
        juce::String sidechainName;

        // 30 Hz lock-free telemetry & smoothed analog VU ballistics
        dsp::mrOss::Telemetry telemetry {};
        float meterGrDb = 0.0f;
        float meterHfDb = 0.0f;

        // Preset state
        std::vector<PresetEntry> presets;
        int activePresetIndex = -1;
        int lastLoadedPresetIndex = 0;
        bool presetDirty = false;
        std::array<int, 2> abPresetIndex { 0, 0 };

        // Undo-safe A/B compare state
        std::array<std::map<std::string, float>, 2> abSlots;
        std::array<bool, 2> abBypassed { false, false };
        int activeAbSlot = 0;
        bool abInitialized = false;

        // Live floating drag readout tooltip state
        juce::String activeDragLabel;
        juce::String activeDragValue;
        juce::Point<float> activeDragAnchor;
        bool showingDragTip = false;
        bool dragFineMode = false;

        // Non-blocking oversampling / scale toast state (~1.8 s at 30 Hz = 54 ticks)
        juce::String toastText;
        int toastTicksRemaining = 0;

        // Corner resize state
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrOssView)
    };
}
