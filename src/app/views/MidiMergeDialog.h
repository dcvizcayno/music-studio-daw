#pragma once

#include "ViewUtils.h"

#include <ms/model/MidiMerge.h>

#include <functional>
#include <vector>

namespace ms::app
{
    /** Modal dialog for Arrangement -> Merge MIDI Clips... (MG-01..MG-05).
        Previews exact source counts, output span, destination track, instrument mode, conflicts,
        exclusions and source disposition using model::planClipMerge before mutating the song. */
    class MidiMergeDialog final : public juce::Component
    {
    public:
        MidiMergeDialog (Studio&, std::vector<model::Id> clipIds,
                         std::function<void (const model::ClipMergeResult&, bool openPianoRoll)> onMerged = {});
        ~MidiMergeDialog() override = default;

        static void show (Studio&, std::vector<model::Id> clipIds,
                          std::function<void (const model::ClipMergeResult&, bool openPianoRoll)> onMerged = {});

        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;

        [[nodiscard]] model::ClipMergeRequest currentRequest() const;
        [[nodiscard]] const model::ClipMergePlan& currentPlan() const noexcept { return previewPlan; }
        core::Result confirm (bool openInPianoRoll = false);

    private:
        void refreshPreview();
        void close();

        Studio& studio;
        std::vector<model::Id> clipIds;
        std::function<void (const model::ClipMergeResult&, bool openPianoRoll)> onMerged;
        model::ClipMergePlan previewPlan;

        std::vector<model::Id> eligibleTrackIds;
        std::vector<model::Id> rackInstrumentIds;

        juce::Label nameLabel { {}, "Merged name" };
        juce::TextEditor nameEditor;

        juce::Label modeLabel { {}, "Instruments" };
        juce::ComboBox modeBox;
        juce::ComboBox targetInstBox;
        ui::PillToggle includeDrumsToggle { "Include drum notes", ui::colour::accent };

        juce::Label trackLabel { {}, "Destination track" };
        juce::ComboBox trackBox;

        juce::Label sourceLabel { {}, "Original clips" };
        juce::ComboBox sourcePolicyBox;

        juce::ComboBox conflictBox;
        juce::ComboBox overflowBox;

        juce::TextEditor summaryView;
        ui::IconButton mergeAndOpenButton { "Merge & Open Piano Roll", ui::icons::keys() };
        ui::IconButton mergeButton { "Merge", ui::icons::plus() };
        ui::IconButton cancelButton { "Cancel", ui::icons::stop() };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiMergeDialog)
    };
}
