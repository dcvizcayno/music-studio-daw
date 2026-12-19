#pragma once

#include "ViewUtils.h"

#include <ms/model/Lyrics.h>
#include <ms/model/SongInfo.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>

namespace ms::app
{
    /** The song info form (ADR-0058): title, author, release type, key, recording date and
        every credit, all required. Opens for File > New song, where confirming replaces the
        song with an empty or demo song carrying the info, and for File > Song info, where it
        edits the info of the open song as one undo step.

        Names entered last time are offered again (app settings, "songInfoDefaults"), and
        "Fill empty credits" copies the songwriter's name into every empty credit, so a song
        written and produced by one person takes a title, a key and one click. */
    class SongInfoDialog final : public juce::Component
    {
    public:
        enum class Mode { newSong, edit };

        SongInfoDialog (Studio&, juce::PropertiesFile* settings, Mode);
        ~SongInfoDialog() override;

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;

        /** Opens the form in a modal window. `beforeNewSong` runs just before a new song
            replaces the old one (for closing plugin windows). */
        static void show (Studio&, juce::PropertiesFile* settings, Mode, std::function<void()> beforeNewSong = {});

        /** The values the form holds now (for tests and screenshots). */
        [[nodiscard]] model::SongInfo currentInfo() const;
        void setInfo (const model::SongInfo&);
        /** Fills the empty credits with the songwriter's name. */
        void fillEmptyCredits();
        /** Checks the form; when complete, applies it and closes the window. */
        bool confirm();

        /** Starting tempo in the form's draft (ADR-0202); committed on Save/Create only. */
        [[nodiscard]] double draftBpm() const noexcept { return bpmBox.getValue(); }
        void setDraftBpm (double bpm);
        /** The Album tag preview text, from model::albumTag (the export uses the same function). */
        [[nodiscard]] juce::String albumPreviewText() const;

        // Lyrics tab (ADR-0203) ------------------------------------------------------------------
        enum class Tab { info = 0, lyrics = 1 };
        void showTab (Tab);
        [[nodiscard]] Tab currentTab() const noexcept { return tab; }
        /** The lyrics sheet in the draft (unsaved edits included). */
        [[nodiscard]] juce::String draftSheet() const { return sheetLocked() ? lastSheetText : sheetEditor.getText(); }
        /** Types into the draft through the same gate as the editor: refused while locked. */
        bool setDraftSheet (const juce::String&);

        // Align to melody (ADR-0206) -------------------------------------------------------------
        /** Instruments with notes in the selected pattern, the melody candidates. */
        [[nodiscard]] std::vector<model::Id> alignCandidates() const;
        /** The preview for aligning the saved sheet (from sheet line `fromLine`) to an
            instrument's notes in the selected pattern: counts and the first pairs. Changes nothing. */
        [[nodiscard]] juce::String alignmentPreviewText (model::Id instrument, int fromLine) const;
        /** Stores that alignment as one undo step. False when the draft sheet is not saved yet or
            there is nothing to align. */
        bool applyAlignment (model::Id instrument, int fromLine);
        /** Opens the Align to melody preview window. */
        void showAlignDialog();
        [[nodiscard]] bool sheetLocked() const noexcept;
        /** Lock or unlock (Edit: one undo step on the song; New song: part of the draft). */
        void setSheetLocked (bool);
        /** Copies the draft sheet to the clipboard (allowed while locked). */
        void copySheet();
        /** Builds the placement preview from the draft; Apply places it (one undo step). */
        void previewPlacement();
        bool applyPlacement();
        [[nodiscard]] const std::optional<model::lyrics::PlacementPlan>& placementPreview() const noexcept { return plan; }
        [[nodiscard]] juce::String placementSummary() const;
        [[nodiscard]] juce::TextEditor& sheetTextEditor() noexcept { return sheetEditor; }

        /** Remembered defaults: author, release type and every credit from the last confirmed form. */
        [[nodiscard]] static model::SongInfo rememberedDefaults (juce::PropertiesFile*);
        static void remember (juce::PropertiesFile*, const model::SongInfo&);

    private:
        struct Field
        {
            model::SongField id {};
            juce::Rectangle<int> area;   ///< label row and control
            juce::Component* control = nullptr;
        };

        void addField (model::SongField, juce::Component&);
        void layoutGroup (juce::Rectangle<int>& area, model::SongFieldGroup, juce::Rectangle<int>& header);
        void refreshStatus();
        [[nodiscard]] juce::String dateText() const;
        void setDate (const std::string& iso);
        void close();

        Studio& studio;
        juce::PropertiesFile* settings;
        Mode mode;
        std::function<void()> beforeNewSong;

        std::array<juce::TextEditor, model::songFieldCount> editors;   ///< text and person fields use theirs
        juce::ComboBox releaseBox, keyBox, monthBox, dayBox, yearBox, startBox;
        juce::Array<juce::File> templates;   ///< the user's templates offered under Start from (ADR-0075)
        static constexpr int firstTemplateId = 100;
        juce::Component dateRow;
        ui::IconButton fillButton { "Fill empty credits", ui::icons::pen() };
        ui::IconButton todayButton { "Today", ui::icons::history() };
        ui::IconButton confirmButton { "Create song", ui::icons::plus() };
        ui::IconButton cancelButton { "Cancel", ui::icons::stop() };

        std::vector<Field> fields;
        juce::Rectangle<int> songHeader, creditsHeader, performersHeader, startArea, bpmArea, previewArea;

        // Starting BPM (ADR-0202): the same validated Project::setTempo as the transport.
        ui::DragNumber bpmBox { 20.0, 999.0, 0.1, 1 };
        ui::IconButton bpmDown { "Slower", ui::icons::minus() };
        ui::IconButton bpmUp { "Faster", ui::icons::plus() };
        juce::Component bpmRow;
        void updateConditionalFields();
        void setInfoControlsVisible (bool);
        void refreshLyricsControls();

        Tab tab = Tab::info;
        ui::Segmented tabs { { { "Song info", {}, "Title, credits, performers and tempo" },
                               { "Lyrics", {}, "The lyrics sheet: lock it, copy it, place it on the lyrics lane" } } };
        juce::TextEditor sheetEditor;
        juce::String lastSheetText;   ///< what the gate last accepted (restored if a locked edit slips through)
        bool draftLocked = false;     ///< New song only: the lock to apply after the song is made
        ui::IconButton lockButton { "Lock", ui::icons::check() };
        ui::IconButton copyButton { "Copy", ui::icons::details() };
        ui::IconButton placeButton { "Place on lyrics lane...", ui::icons::lyrics() };
        ui::IconButton applyPlaceButton { "Apply placement", ui::icons::check() };
        ui::IconButton alignButton { "Align to melody...", ui::icons::score() };
        ui::IconButton useTimedButton { "Use timed lyrics as sheet", ui::icons::history() };
        juce::ComboBox barsBox;
        ui::DragNumber startBarBox { 1.0, 999.0, 1.0, 0 };
        std::optional<model::lyrics::PlacementPlan> plan;
        juce::Rectangle<int> sheetArea, lyricsInfoArea, previewTextArea, startBarLabel, barsLabel;
        juce::String status;
        bool showProblems = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SongInfoDialog)
    };
}
