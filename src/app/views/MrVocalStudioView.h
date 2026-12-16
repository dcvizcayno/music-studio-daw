#pragma once

#include "ViewUtils.h"

#include <ms/dsp/Effects.h>
#include <ms/dsp/MrVocalStudio.h>
#include <ms/dsp/MrVocalStudioAnalysis.h>

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ms::app
{
    /** Native scalable 6-workspace editor for Mr. Vocal Studio (ADR-0194).
        980x560 vector chassis scalable 50%..200% with aspect-locked bottom-right handle.
        Pure design-token rendering (uses ui::colour tokens exclusively).
        All 6 workspaces (Vocal Desk, Quick Mix, Signal Rack, Reference Match, Moments,
        Preset Library) share one canonical rack state, preset, A/B bank and undo history. */
    class MrVocalStudioView final : public juce::Component,
                                    public juce::TooltipClient,
                                    private Studio::Listener,
                                    private juce::Timer
    {
    public:
        MrVocalStudioView (Studio&, model::Id effectId);
        ~MrVocalStudioView() override;

        static constexpr int baseWidth = 980;
        static constexpr int baseHeight = 560;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;
        static constexpr float compactBelow = 0.75f;

        [[nodiscard]] static float clampScale (float s) noexcept
        {
            return juce::jlimit (minScale, maxScale, std::isfinite (s) ? s : defaultScale);
        }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }
        [[nodiscard]] bool isCompact() const noexcept { return currentScale() < compactBelow - 0.004f; }

        // Test & screenshot hooks
        void setWorkspace (int workspaceIndex);          ///< 0..5
        void setMacroBank (int bankIndex);               ///< 0 Primary, 1 Creative
        void setReducedMotion (bool reduced);
        void setPreviewTelemetry (bool on);
        void selectRackSlot (int index);

        [[nodiscard]] static std::unique_ptr<juce::Component> createHelpContent (int width, int height);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void lookAndFeelChanged() override;
        juce::String getTooltip() override;

    private:
        enum class HitKind { button, tab, dial, slider, stageRow, momentCard, presetRow, filterItem };
        enum class Action
        {
            none, prevPreset, nextPreset, presetMenu, restorePreset, savePreset,
            slotA, slotB, copyAb, undo, redo, toggleTracking, toggleFollowKey,
            togglePower, sizeMenu, help, selectWorkspace, selectMacroBank,
            runAnalyze, runKeyFinder, toggleLevelMatch, applyProposal, cancelProposal,
            qmToggle, qmSolo, qmOpenRack,
            stageSelect, stageBypass, stageSolo, stageLink, stageLock, stageUp, stageDown,
            stageAdd, stageRemove, stageDuplicate, stagePresets, openSoother,
            refRun, refToggleItem, refAccept, refCancel, refRestore,
            momentSelect, momentApply,
            libFilter, libCollection, libPresetLoad, libPresetStar, libSaveCopy, libExport, libImport,
            clipReset, toggleCeiling, paramDial, childParamSlider
        };

        struct Hit
        {
            juce::Rectangle<float> r;
            HitKind kind = HitKind::button;
            Action act = Action::none;
            int arg = 0;
            int param = -1;
            juce::String text, subtext, tip, keyStr;
            bool on = false, enabled = true, accent = false;
        };

        struct ResizeHandle;

        void projectChanged() override;
        void timerCallback() override;
        void syncFromModel();
        void pushRackStateToModel (bool checkpoint);

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] dsp::Effect* liveEffect() const;
        [[nodiscard]] float paramVal (int index) const noexcept;
        void setOuterParam (int index, float value, bool checkpoint);

        // Actions
        void applyPresetByIndex (int idx);
        void stepPreset (int delta);
        void showPresetPopup();
        void showScaleMenu();
        void toggleFullScreen();
        void showHelp();
        void showAddStageMenu();
        void showStagePresetMenu (int slotIdx);
        void runLocalAnalysisDemo();
        void runReferenceMatchDemo();
        void executeHit (const Hit& h);
        void toggleFavourite (const juce::String& id);
        [[nodiscard]] bool isFavourite (const juce::String& id) const;

        // Layout & Painting (design coordinates 980 x 560)
        [[nodiscard]] juce::Point<float> toDesign (juce::Point<float> p) const noexcept;
        void rebuildHits();
        void paintHeader (juce::Graphics&);
        void paintTabs (juce::Graphics&);
        void paintVocalDesk (juce::Graphics&, juce::Rectangle<float> body);
        void paintQuickMix (juce::Graphics&, juce::Rectangle<float> body);
        void paintSignalRack (juce::Graphics&, juce::Rectangle<float> body);
        void paintReferenceMatch (juce::Graphics&, juce::Rectangle<float> body);
        void paintMoments (juce::Graphics&, juce::Rectangle<float> body);
        void paintPresetLibrary (juce::Graphics&, juce::Rectangle<float> body);
        void paintMacroStrip (juce::Graphics&, juce::Rectangle<float> strip);
        void paintDial (juce::Graphics&, const Hit& h, bool hovered);
        void paintHitControl (juce::Graphics&, const Hit& h, bool hovered);

        [[nodiscard]] juce::String formatParamValue (int paramIdx, float v) const;
        [[nodiscard]] std::vector<int> filteredPresetIndices() const;

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool reducedMotion = false;
        bool previewTelemetry = false;
        int workspace = 0;         ///< 0..5
        int macroBank = 0;         ///< 0 Primary, 1 Creative
        int activeAb = 0;          ///< 0 A, 1 B
        int selectedSlot = 4;      ///< Default selected stage in Signal Rack: Mr FET
        int selectedMoment = 0;
        int libRoleFilter = 0;     ///< 0 All, 1..N groups
        int libCollectionFilter = -1; ///< -1 All, 0..4 signature collections
        int libScrollOffset = 0;
        int rackScrollOffset = 0;

        std::array<float, dsp::mrVocalStudio::paramCount> values {};
        dsp::mrVocalStudio::RackState rackState;
        dsp::mrVocalStudio::Telemetry tel;
        std::string soloId;

        // Cached analysis & reference match state for interactive workspaces
        dsp::mrVocalStudio::VocalTakeAnalysis lastAnalysis;
        dsp::mrVocalStudio::AudioKeyAnalysis lastKeyAnalysis;
        dsp::mrVocalStudio::ReferenceMatchReport lastMatchReport;
        bool hasPendingProposal = false;
        juce::String statusLine;
        juce::String activePresetName = "Init Clean";

        std::vector<Hit> hits;
        int hoverHit = -1;
        int dragHit = -1;
        float dragStartY = 0.0f;
        float dragStartVal = 0.0f;
        float dragChildMin = 0.0f, dragChildMax = 1.0f;
        juce::String dragChildParamId;

        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrVocalStudioView)
    };
}
