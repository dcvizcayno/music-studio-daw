#pragma once

#include "MvsHostBridge.h"
#include "MvsTheme.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>
#include <set>
#include <vector>

namespace ms::mvs::ui
{
    /** Shared 6-workspace scalable JUCE editor used by both MrVocalStudioPlugin and MrVocalStudioApp.
        Base design size: 980 x 560, supports 50%..200% zoom, all 14 Looks, keyboard navigation,
        accessible tooltips, reduced motion, and real-time DSP telemetry. */
    class MvsEditorComponent : public juce::Component,
                               private juce::Timer
    {
    public:
        static constexpr int baseWidth  = 980;
        static constexpr int baseHeight = 560;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;

        explicit MvsEditorComponent (MvsHostBridge& bridge);
        ~MvsEditorComponent() override;

        void setScaleFactor (float newScale);
        [[nodiscard]] float scaleFactor() const noexcept { return uiScale; }

        /** Optional callback invoked when the user drags or resets the bottom-right resize handle. */
        std::function<void (int newWidth, int newHeight)> onRequestResize;

        void selectWorkspace (int index);
        [[nodiscard]] int activeWorkspace() const noexcept { return currentWorkspace; }

        void setReducedMotion (bool enabled) noexcept { reducedMotion = enabled; }
        [[nodiscard]] bool isReducedMotion() const noexcept { return reducedMotion; }

        void refreshFromHost();

        void paint (juce::Graphics& g) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress& key) override;

    private:
        void timerCallback() override;
        void applyLookChange();
        void syncMacroKnobsFromHost();
        void syncWorkspaceVisibility();
        void rebuildRackRows();
        void rebuildPresetList();
        void rebuildChildInspector();
        void openHelpOverlay (bool show);
        void loadGuideJson();

        MvsHostBridge& host;
        MvsLookAndFeel lookAndFeel;
        juce::TooltipWindow tooltipWindow { this, 500 };

        float uiScale = 1.0f;
        int currentWorkspace = 0; // 0..5
        int currentMacroBank = 0; // 0 Primary, 1 Creative
        bool reducedMotion = false;
        bool suppressCallbacks = false;
        bool helpVisible = false;

        ms::dsp::mrVocalStudio::Telemetry telemetry {};
        ms::dsp::mrVocalStudio::RackState cachedRackState {};
        std::string selectedChildId;

        // ---- Header controls -----------------------------------------------------------------
        juce::TextButton bypassBtn { "Active" };
        juce::TextButton trackingBtn { "Mixing" };
        juce::TextButton slotABtn { "A" };
        juce::TextButton slotBBtn { "B" };
        juce::TextButton levelMatchBtn { "Lvl Match" };
        juce::ComboBox lookBox;
        juce::ComboBox zoomBox;
        juce::TextButton reducedMotionBtn { "Motion" };
        juce::TextButton helpBtn { "?" };

        // ---- Workspace tab buttons (6 workspaces) --------------------------------------------
        std::array<juce::TextButton, 6> workspaceTabs;

        // ---- Bottom persistent 6-knob Macro Bar ----------------------------------------------
        juce::TextButton bankPrimaryBtn { "Primary" };
        juce::TextButton bankCreativeBtn { "Creative" };
        std::array<juce::Slider, 6> macroSliders;
        std::array<juce::Label, 6> macroLabels;
        juce::TextButton clipResetBtn { "CLIP" };

        // ---- Workspace 0: Vocal Desk ---------------------------------------------------------
        juce::Component deskPanel;
        juce::TextButton analyzeBtn { "Smart Vocal Analyze" };
        juce::TextButton keyFinderBtn { "Smart Key Finder" };
        juce::TextButton applyAnalysisBtn { "Apply Analysis" };
        juce::Slider analyzerMixSlider;
        juce::Label analyzerMixLabel { {}, "Analyzer Mix" };
        juce::Slider inputTrimSlider;
        juce::Label inputTrimLabel { {}, "In Trim" };
        juce::Slider outputTrimSlider;
        juce::Label outputTrimLabel { {}, "Out Trim" };
        juce::Slider stabilizerSlider;
        juce::Label stabilizerLabel { {}, "Stabilizer" };
        juce::Slider breathSlider;
        juce::Label breathLabel { {}, "Breath Atten" };
        juce::ToggleButton followKeyBtn { "Follow Song Key" };
        juce::ComboBox manualKeyBox;
        juce::ComboBox manualScaleBox;
        juce::ComboBox registerBox;
        juce::ToggleButton ceilingBtn { "Ceiling" };
        juce::Slider ceilingDbSlider;
        juce::Label analysisSummaryLabel;

        // ---- Workspace 1: Quick Mix ----------------------------------------------------------
        juce::Component quickMixPanel;
        juce::Slider qmCompSlider, qmDriveSlider, qmWarmthSlider, qmPresenceSlider, qmAirSlider;
        juce::Slider qmSootherDepthSlider, qmSpaceSlider, qmWidthSlider, qmSwellSlider, qmMotionSlider;
        juce::ToggleButton qmSootherEnableBtn { "Mr. Soother Active" };
        juce::TextButton qmSootherDeltaBtn { "Delta" };
        juce::TextButton qmOpenDynBtn { "Open in Rack" };
        juce::TextButton qmOpenToneBtn { "Open in Rack" };
        juce::TextButton qmOpenSpaceBtn { "Open in Rack" };
        juce::TextButton qmOpenSfxBtn { "Open in Rack" };

        // ---- Workspace 2: Signal Rack (16 slots + child inspector + 44 Soother presets + Assign)
        juce::Component rackPanel;
        juce::Viewport rackViewport;
        juce::Component rackListContent;
        juce::ComboBox addStageBox;
        juce::TextButton addStageBtn { "+ Add Stage" };
        juce::TextButton clearSoloBtn { "Clear Solo" };
        juce::Component childInspectorPanel;
        juce::Label childInspectorTitle;
        juce::ComboBox sootherPresetBox;
        juce::ComboBox assignSlotBox;
        juce::ComboBox assignParamBox;
        juce::TextButton assignBindBtn { "Bind Slot" };
        juce::TextButton assignClearBtn { "Unbind" };
        juce::Label assignStatusLabel;
        struct ChildParamControl
        {
            std::string paramId;
            std::unique_ptr<juce::Label> label;
            std::unique_ptr<juce::Slider> slider;
        };
        std::vector<ChildParamControl> childParamControls;

        struct RackRowWidgets
        {
            std::string childId;
            std::unique_ptr<juce::TextButton> selectBtn;
            std::unique_ptr<juce::TextButton> powerBtn;
            std::unique_ptr<juce::TextButton> soloBtn;
            std::unique_ptr<juce::TextButton> linkBtn;
            std::unique_ptr<juce::TextButton> lockBtn;
            std::unique_ptr<juce::TextButton> upBtn;
            std::unique_ptr<juce::TextButton> downBtn;
            std::unique_ptr<juce::TextButton> removeBtn;
        };
        std::vector<RackRowWidgets> rackRows;

        // ---- Workspace 3: Reference Match ----------------------------------------------------
        juce::Component refPanel;
        juce::TextButton loadRefBtn { "Load Reference WAV/AIFF..." };
        juce::TextButton runRefBtn { "Run Reference Match" };
        juce::TextButton refBeforeAfterBtn { "Audition: After" };
        juce::TextButton applyRefBtn { "Apply Match" };
        juce::TextButton restoreRefBtn { "Restore Previous" };
        juce::Slider matchStrengthSlider;
        juce::Label matchStrengthLabel { {}, "Match Strength" };
        juce::ToggleButton refToneToggle { "Tone" };
        juce::ToggleButton refDynToggle { "Dynamics" };
        juce::ToggleButton refSibToggle { "Sibilance" };
        juce::ToggleButton refRevToggle { "Reverb" };
        juce::ToggleButton refDelToggle { "Delay" };
        juce::ToggleButton refSootherToggle { "Allow Soother" };
        juce::Label refFileLabel;
        juce::TextEditor refReportView;
        std::vector<float> loadedRefL;
        std::vector<float> loadedRefR;
        double loadedRefSr = 48000.0;
        bool refAuditionAfter = true;

        // ---- Workspace 4: Moments (12 actions) -----------------------------------------------
        juce::Component momentsPanel;
        juce::Label momentsHeaderLabel;
        std::array<juce::TextButton, ms::dsp::mrVocalStudio::momentCount> momentButtons;
        juce::Label momentDetailLabel;

        // ---- Workspace 5: Preset Library (111 factory + Init + search/role/favorites/io) -----
        juce::Component presetPanel;
        juce::TextEditor presetSearchBox;
        juce::ComboBox presetGroupBox;
        juce::ToggleButton presetFavOnlyBtn { "Favorites" };
        juce::TextButton initPresetBtn { "Init" };
        juce::TextButton importPresetBtn { "Import .mvpreset" };
        juce::TextButton exportPresetBtn { "Export .mvpreset" };
        juce::TextButton toggleFavBtn { "Star" };
        juce::Label presetInfoLabel;
        juce::Viewport presetViewport;
        juce::Component presetListContent;
        std::vector<std::unique_ptr<juce::TextButton>> presetButtons;
        std::set<std::string> favoritePresetIds;
        std::string selectedPresetId;

        // ---- Help Overlay (embedded mr-vocal-studio.json) ------------------------------------
        juce::Component helpOverlay;
        juce::TextButton helpCloseBtn { "Close Guide" };
        juce::TextEditor helpTextView;
        juce::String guideContent;

        // ---- Bottom-right resize handle (drag to scale 50%..200%, double-click to reset) -----
        class ResizeHandle : public juce::Component,
                             public juce::SettableTooltipClient
        {
        public:
            std::function<void (juce::Point<int>)> onDragDelta;
            std::function<void()> onDoubleClickReset;
            void paint (juce::Graphics& g) override;
            void mouseDown (const juce::MouseEvent& e) override;
            void mouseDrag (const juce::MouseEvent& e) override;
            void mouseDoubleClick (const juce::MouseEvent&) override;
        private:
            juce::Point<int> dragStartScreen;
        };
        ResizeHandle resizeHandle;
        std::unique_ptr<juce::FileChooser> activeFileChooser;
    };
}
