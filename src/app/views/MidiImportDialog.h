#pragma once

#include "ViewUtils.h"

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace ms::app
{
    /** Shared MIDI import dialog for Arrangement (File, Browser, Arrangement drop) and Piano Roll
        (MIDI menu, chooser, grid/Browser drop). Computes a live pure MidiImportPlan preview without
        mutating the song until confirmed, preserving legacy Arrangement defaults (Separate tracks,
        16-bar split off, automatic tempo adoption on empty arrangements). */
    class MidiImportDialog final : public juce::Component
    {
    public:
        struct Context
        {
            MidiImportEntry entry = MidiImportEntry::arrangement;
            double anchorBeat = 0.0;
            double cursorBeat = -1.0;   ///< optional Piano Roll cursor/drop beat
            model::Id targetTrack = model::invalidId;
            model::Id targetPattern = model::invalidId;
            model::Id targetInstrument = model::invalidId;
            model::Id targetClip = model::invalidId;
        };

        /** Legacy Arrangement constructor (preserved for existing callers & tests). */
        MidiImportDialog (Studio&, const juce::File&, MidiScan, double atBeat, model::Id targetTrack);
        /** Unified Arrangement / Piano Roll constructor with pre-loaded file bytes. */
        MidiImportDialog (Studio&, const juce::File&, juce::MemoryBlock fileBytes, MidiScan, Context);
        ~MidiImportDialog() override;

        /** Legacy Arrangement modal entry (preserved for existing callers). */
        static void show (Studio&, const juce::File&, double atBeat, model::Id targetTrack, std::function<void()> afterImport = {});

        /** Piano Roll modal entry (chooser, external file drop, Browser midi: drop). */
        static void showForPianoRoll (Studio&, const juce::File&, model::Id patternId, model::Id instrumentId,
                                      model::Id activeClipId, double anchorBeat, double cursorBeat = -1.0,
                                      std::function<void (const MidiImportResult&)> afterImport = {});

        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;

        /** Legacy options snapshot (Arrangement Separate tracks compatibility). */
        [[nodiscard]] MidiImportOptions currentOptions() const;
        /** Full typed request reflecting current dialog controls. */
        [[nodiscard]] MidiImportPlanRequest currentPlanRequest() const;
        /** Latest pure preview plan computed from current controls. */
        [[nodiscard]] const MidiImportPlan& currentPlan() const noexcept { return previewPlan; }

        /** Commits the current validated plan through Studio::importMidiPlan and closes on success. */
        core::Result confirm();

    private:
        struct Row;
        void initUi();
        void fillSounds (juce::ComboBox&, const MidiPart&, bool allowAuto);
        void fillOneInstrumentTargets();
        void rebuildFilterOptions();
        void applyRowFilters();
        void refreshPreview();
        [[nodiscard]] juce::String targetText() const;
        [[nodiscard]] bool isOneInstrumentMode() const noexcept;
        void close();

        Studio& studio;
        juce::File file;
        juce::MemoryBlock fileBytes;
        MidiScan scan;
        Context ctx;
        bool generalMidi = false;
        std::function<void()> afterImportLegacy;
        std::function<void (const MidiImportResult&)> afterImportDetailed;

        std::map<int, std::string> specs;             ///< per-part sound menu item id -> spec
        std::map<int, std::string> oneInstSpecs;      ///< single-destination menu item id -> spec
        std::map<model::MidiPartKey, std::string> partSoundOverrides;
        std::map<model::MidiPartKey, bool> partChecked;
        std::set<int> activeChannelFilters;           ///< empty = all channels; non-empty = filter to these 0..15 channels
        int activeTrackFilter = -1;                   ///< -1 = all source tracks; >=0 = specific sourceTrack

        std::vector<std::unique_ptr<Row>> rows;
        MidiImportPlan previewPlan;

        // Header & mode controls
        juce::ComboBox modeBox;                       ///< Arrangement output mode OR Piano Roll edit mode
        ui::PillToggle copyToggle { "Make independent copy", ui::colour::accent };

        // Selection filter strip
        ui::IconButton allButton { "All", {} };
        ui::IconButton noneButton { "None", {} };
        juce::ComboBox trackFilterBox;
        juce::ComboBox channelFilterBox;

        // Scrollable parts list
        juce::Component list;
        juce::Viewport viewport;

        // Options & policies
        juce::ComboBox oneInstrumentBox;              ///< shown in One-instrument / Piano Roll mode
        juce::ComboBox anchorBox;                     ///< Piano Roll anchor choice
        ui::PillToggle alignToggle { "Align first note", ui::colour::accent };
        ui::PillToggle splitToggle { "Split into 16-bar patterns", ui::colour::accent };
        juce::ComboBox tempoBox;                      ///< Arrangement tempo policy
        ui::PillToggle includeDrumsToggle { "Include Ch 10 drums", ui::colour::accent };
        juce::ComboBox conflictBox;                   ///< shown when multi-source conflicts exist
        juce::ComboBox overflowBox;                   ///< shown when span exceeds 4,096 steps
        juce::ToggleButton confirmReplaceToggle;      ///< explicit confirm for Piano Roll Replace

        // Footer
        juce::Label previewLabel;
        ui::IconButton importButton { "Import", ui::icons::plus() };
        ui::IconButton cancelButton { "Cancel", ui::icons::stop() };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiImportDialog)
    };
}
