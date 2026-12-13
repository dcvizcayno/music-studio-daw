#pragma once

#include "ViewUtils.h"

#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace ms::app
{
    /** Asks how a MIDI file comes in before it is imported (ADR-0061): the sound each part
        plays (the file's own General MIDI sound, a built-in synth, any General MIDI sound or
        kit, an instrument already in the rack, or an instrument plugin), and whether parts
        are split into 16-bar patterns (off: one pattern per part), and whether the song takes the
        file's tempo (ADR-0089). A file with one part
        dropped on a MIDI track goes on that track. */
    class MidiImportDialog final : public juce::Component
    {
    public:
        MidiImportDialog (Studio&, const juce::File&, MidiScan, double atBeat, model::Id targetTrack);
        ~MidiImportDialog() override;

        /** Reads the file and opens the dialog in a modal window. A file that cannot be read
            shows why instead. `afterImport` runs after a successful import. */
        static void show (Studio&, const juce::File&, double atBeat, model::Id targetTrack, std::function<void()> afterImport = {});

        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;

        /** The options the dialog holds now (tests and screenshots). */
        [[nodiscard]] MidiImportOptions currentOptions() const;
        /** Imports with the current options and closes the window. Returns the result. */
        core::Result confirm();

    private:
        struct Row;
        void fillSounds (juce::ComboBox&, const MidiPart&);
        [[nodiscard]] juce::String targetText() const;
        void close();

        Studio& studio;
        juce::File file;
        MidiScan scan;
        double atBeat;
        model::Id targetTrack;
        bool generalMidi = false;
        std::function<void()> afterImport;

        std::map<int, std::string> specs;   ///< sound menu item id -> MidiImportOptions sound
        std::vector<std::unique_ptr<Row>> rows;
        juce::Component list;
        juce::Viewport viewport;
        ui::PillToggle splitToggle { "Split into 16-bar patterns", ui::colour::accent };
        juce::ComboBox tempoBox;   ///< the file's tempo or the song's (ADR-0089); hidden when the file has none
        ui::IconButton importButton { "Import", ui::icons::plus() };
        ui::IconButton cancelButton { "Cancel", ui::icons::stop() };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiImportDialog)
    };
}
