#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** Retrospective Record dialog (P3-F01): opt-in physical input ring buffer controls,
        memory estimate, gap-aware waveform range picker, in-memory preview, placement choice
        (original timeline vs playhead), and explicit one-undo recovery into a new take. */
    class RetrospectiveRecordDialog final : public juce::Component,
                                            private Studio::Listener,
                                            private juce::Timer
    {
    public:
        explicit RetrospectiveRecordDialog (Studio&, std::function<void()> onClose = {});
        ~RetrospectiveRecordDialog() override;

        static void open (Studio&);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

    private:
        void transportChanged() override { refreshCaptureStatus(); }
        void timerCallback() override;

        void populateInputs();
        void refreshCaptureStatus();
        void reloadSnapshot();
        void updateRangeReadout();
        void applyQuickRange (int mode);
        void togglePreview();
        void recoverNow();

        [[nodiscard]] std::int64_t xToFrame (float x) const noexcept;
        [[nodiscard]] float frameToX (std::int64_t frame) const noexcept;

        Studio& studio;
        std::function<void()> closeCallback;

        juce::ToggleButton enableToggle { "Capture selected physical input in RAM (off by default)" };
        juce::Label inputLabel { {}, "Input" };
        juce::ComboBox inputBox;
        juce::Label durationLabel { {}, "Retain" };
        juce::ComboBox durationBox;
        juce::Label memoryLabel;
        juce::Label statusLabel;

        juce::TextButton refreshButton { "Refresh" };
        juce::TextButton clearButton { "Clear" };

        juce::TextButton audibleButton { "Audible phrase" };
        juce::TextButton last15Button { "Last 15 s" };
        juce::TextButton last30Button { "Last 30 s" };
        juce::TextButton latestSegmentButton { "Latest continuous" };

        juce::Rectangle<int> waveformArea;
        juce::Label rangeLabel;
        juce::Label placementLabel { {}, "Placement" };
        juce::ComboBox placementBox;
        juce::Label placementDetailLabel;

        juce::TextButton previewButton { "Preview" };
        juce::TextButton recoverButton { "Recover as Take" };
        juce::TextButton cancelButton { "Cancel" };

        struct InputChoice
        {
            int firstInput = 0;
            int numChannels = 1;
            juce::String label;
        };
        std::vector<InputChoice> inputChoices;

        dsp::InputHistorySnapshot snap;
        std::int64_t selStartFrame = 0;
        std::int64_t selEndFrame = 0;
        bool draggingSelection = false;
        std::int64_t dragAnchorFrame = 0;
        bool previewActive = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RetrospectiveRecordDialog)
    };
}
