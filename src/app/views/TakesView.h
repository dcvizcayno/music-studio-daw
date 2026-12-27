#pragma once

#include "ViewUtils.h"

#include <ms/dsp/CompAnalysis.h>

#include <vector>

namespace ms::app
{
    /** The take editor (extended with P3-D02 Comp Assistant & P3-F02 Punch Assistant):
        one Takes panel, one phrase selection, one set of locks, shared evidence between both
        assistants, while manual swipe comping and punching stay available independently. */
    class TakesView final : public juce::Component,
                            private Studio::Listener,
                            private juce::Timer
    {
    public:
        explicit TakesView (Studio&);
        ~TakesView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;

        /** Height of one take lane, also used by the comp lane. */
        static constexpr int laneHeight = 44;

    private:
        void projectChanged() override { refresh(); }
        void selectionChanged() override { refresh(); }
        void transportChanged() override { updateAssistantUi(); repaint(); }
        void refresh();
        void timerCallback() override;
        void showTakeMenu (size_t takeIndex);
        void showGroupMenu();

        // Comp Assistant (P3-D02) & Punch Assistant (P3-F02)
        void analyzeCurrentGroup();
        void refreshSuggestionsForPhrases();
        void updateAssistantUi();
        void auditionPhraseAB (bool forceComparePunch);
        void toggleSelectedPhraseLock();
        void applySelectedPhrase();
        void stagePunchFromSelection();
        void renderAuditionSlice (double fromBeat, double toBeat, model::Id overrideTakeId);

        [[nodiscard]] model::Track* track() const;
        [[nodiscard]] model::TakeGroup* group() const;
        [[nodiscard]] juce::Rectangle<int> phraseStripArea() const;
        [[nodiscard]] juce::Rectangle<int> lanesArea() const;
        [[nodiscard]] juce::Rectangle<int> namesArea() const;
        [[nodiscard]] double xToBeat (float x) const;
        [[nodiscard]] float beatToX (double beat) const;
        /** -1 for the comp lane, otherwise the take index; -2 outside the lanes. */
        [[nodiscard]] int laneAt (int y) const;
        [[nodiscard]] juce::Colour takeColour (size_t index) const;
        void applyComp (double from, double to, size_t takeIndex);

        Studio& studio;
        Snap snap = Snap::beat;
        model::Id groupId = model::invalidId;
        juce::ComboBox snapBox, groupBox, altCompBox;
        juce::Label trackLabel;
        juce::TextButton analyzeButton { "Analyze takes" };
        juce::TextButton vocalAlignButton { "Vocal Align..." };
        ui::IconButton flattenButton { "Flatten comp: keep the comp as ordinary clips and remove the takes", ui::icons::takes() };
        juce::String emptyText;

        // Shared Comp Assistant & Punch Assistant footer controls (shown when a TakeGroup exists)
        juce::Label compSummaryLabel;
        juce::TextButton auditionABButton { "Audition A/B" };
        juce::TextButton lockPhraseButton { "Lock" };
        juce::TextButton excludeTakeButton { "Exclude" };
        juce::TextButton usePhraseButton { "Use phrase" };
        juce::TextButton punchPhraseButton { "Punch this phrase" };

        juce::Label punchStatusLabel;
        juce::ComboBox punchInputBox;
        juce::ComboBox punchPreRollBox;
        juce::ComboBox punchCountInBox;
        juce::TextButton punchRecordButton { "Record punch" };
        juce::TextButton punchCompareButton { "Compare" };
        juce::TextButton punchRetryButton { "Retry" };
        juce::TextButton punchKeepButton { "Keep" };
        juce::TextButton punchCancelButton { "Cancel" };

        // Immutable-snapshot analysis cache (discarded whenever group/takes change)
        model::Id analyzedGroupId = model::invalidId;
        size_t analyzedTakeCount = 0;
        std::vector<dsp::CompTakeSnapshot> takeSnapshots;
        double snapshotSampleRate = 48000.0;
        double snapshotBpm = 120.0;
        std::vector<dsp::CompPhraseRange> phrases;
        std::vector<dsp::CompPhraseSuggestion> suggestions;
        int selectedPhraseIndex = 0;
        bool auditionPlayingAlternate = false;

        // Interactive dragging state (swipe comp, phrase boundary drag, or punch handle drag)
        enum class DragMode { none, swipe, phraseBoundary, punchStart, punchEnd };
        DragMode dragMode = DragMode::none;
        int dragLane = -2;
        int dragBoundaryIndex = -1;
        double dragFrom = 0.0, dragTo = 0.0;
        double lastPlayhead = -1.0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TakesView)
    };
}
