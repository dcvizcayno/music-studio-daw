#pragma once

#include "ViewUtils.h"

#include <ms/model/SongInfo.h>

#include <array>
#include <functional>
#include <memory>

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
        juce::String status;
        bool showProblems = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SongInfoDialog)
    };
}
