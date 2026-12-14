#include "MidiImportDialog.h"

#include <ms/model/GeneralMidi.h>

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int dialogWidth = 640;
        constexpr int introHeight = 84;
        constexpr int rowHeight = 56;
        constexpr int optionsHeight = size::controlHeight + 2 * space::md;
        constexpr int footerHeight = size::controlHeight + 2 * space::lg;
        constexpr int maxVisibleRows = 7;
        constexpr int soundWidth = 260;

        // Sound menu item ids.
        constexpr int autoId = 1;
        constexpr int synthId = 10;     // + preset index
        constexpr int gmId = 2000;      // + program
        constexpr int kitId = 3000;     // + kit program
        constexpr int rackId = 4000;    // + instrument index
        constexpr int pluginId = 5000;  // + catalog index

        const char* const presets[] { "keys", "bass", "lead", "pad" };
        const char* const presetNames[] { "Keys", "Bass synth", "Lead", "Pad" };

        juce::String u (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
    }

    struct MidiImportDialog::Row final : public juce::Component
    {
        explicit Row (const MidiPart& p) : part (p)
        {
            sound.setTitle ("Sound for " + u (p.trackName));
            sound.setTooltip ("The sound this part plays");
            addAndMakeVisible (sound);
        }

        void paint (juce::Graphics& g) override
        {
            auto text = getLocalBounds().withTrimmedRight (soundWidth + space::lg).reduced (0, space::sm);
            g.setColour (colour::text);
            g.setFont (font (type::body, Weight::medium));
            g.drawText (u (part.trackName), text.removeFromTop (text.getHeight() / 2), juce::Justification::bottomLeft, true);
            g.setColour (colour::textDim);
            g.setFont (font (type::label));
            juce::String detail;
            detail << (part.drums() ? juce::String ("Drums (channel 10)") : "Channel " + juce::String (part.channel + 1)) << ", "
                   << part.notes << (part.notes == 1 ? " note" : " notes");
            if (part.lastBeat > part.firstBeat)
            {
                const auto beats = part.lastBeat - part.firstBeat;
                detail << ", about " << juce::String (std::max (1, static_cast<int> (std::ceil (beats / 4.0)))) << " bars";
            }
            g.drawText (detail, text, juce::Justification::topLeft, true);
            g.setColour (colour::hairline);
            g.fillRect (0, getHeight() - 1, getWidth(), 1);
        }

        void resized() override
        {
            sound.setBounds (getLocalBounds().removeFromRight (soundWidth).withSizeKeepingCentre (soundWidth, size::controlHeight));
        }

        MidiPart part;
        juce::ComboBox sound;
    };

    // Window -----------------------------------------------------------------------------------------
    void MidiImportDialog::show (Studio& studio, const juce::File& file, double atBeat, model::Id targetTrack,
                                 std::function<void()> afterImport)
    {
        MidiScan scan;
        if (const auto r = scanMidiFile (file, scan); r.failed())
        {
            studio.setMessage (u (r.message()));
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import failed", u (r.message()));
            return;
        }
        auto* dialog = new MidiImportDialog (studio, file, std::move (scan), atBeat, targetTrack);
        dialog->afterImport = std::move (afterImport);
        juce::DialogWindow::LaunchOptions options;
        options.content.setOwned (dialog);
        options.dialogTitle = "Import MIDI";
        options.dialogBackgroundColour = colour::panel;
        options.useNativeTitleBar = true;
        options.resizable = false;
        options.escapeKeyTriggersCloseButton = true;
        launchDialogOnActiveMonitor (options);   // modal: the song cannot change under the dialog
    }

    MidiImportDialog::MidiImportDialog (Studio& s, const juce::File& f, MidiScan sc, double beat, model::Id target)
        : studio (s), file (f), scan (std::move (sc)), atBeat (beat), targetTrack (target)
    {
        generalMidi = studio.generalMidiAvailable();
        for (const auto& part : scan.parts)
        {
            rows.push_back (std::make_unique<Row> (part));
            fillSounds (rows.back()->sound, part);
            list.addAndMakeVisible (*rows.back());
        }
        viewport.setViewedComponent (&list, false);
        viewport.setScrollBarsShown (true, false);
        addAndMakeVisible (viewport);

        splitToggle.setTooltip ("Off: each part becomes one pattern as long as the part. On: patterns of 16 bars, and silent stretches get none.");
        addAndMakeVisible (splitToggle);

        // Tempo: the file's (taken by default only into an empty arrangement) or the song's.
        if (scan.fileBpm >= 20.0 && scan.fileBpm <= 999.0)
        {
            const auto& song = studio.project();
            const bool empty = std::all_of (song.tracks.begin(), song.tracks.end(), [] (const auto& t) { return t.clips.empty(); });
            tempoBox.addItem ("Tempo: the file's (" + juce::String (scan.fileBpm, 1) + " BPM)", 1);
            tempoBox.addItem ("Tempo: keep the song's (" + juce::String (song.bpm, 1) + " BPM)", 2);
            tempoBox.setSelectedId (empty ? 1 : 2, juce::dontSendNotification);
            tempoBox.setTitle ("Song tempo");
            tempoBox.setTooltip ("The file's tempo changes the song tempo (and takes its tempo changes). Keep the song's: the notes keep their beats and play at the song's tempo.");
            addAndMakeVisible (tempoBox);
        }

        importButton.setLabel ("Import");
        importButton.onClick = [this] { (void) confirm(); };
        addAndMakeVisible (importButton);
        cancelButton.setLabel ("Cancel");
        cancelButton.onClick = [this] { close(); };
        addAndMakeVisible (cancelButton);

        const auto visible = std::min (maxVisibleRows, static_cast<int> (rows.size()));
        setSize (dialogWidth, introHeight + visible * rowHeight + optionsHeight + footerHeight);
        setWantsKeyboardFocus (true);
    }

    MidiImportDialog::~MidiImportDialog() = default;

    void MidiImportDialog::fillSounds (juce::ComboBox& box, const MidiPart& part)
    {
        auto* menu = box.getRootMenu();
        juce::String automatic;
        if (generalMidi)
        {
            const auto bank = part.drums() ? model::gm::drumBank : 0;
            automatic = "From the file: " + u (model::gm::soundName (bank, std::max (0, part.program)));
            if (part.program < 0 && ! part.drums())
                automatic << " (none given)";
        }
        else
            automatic = part.drums() ? "Built-in drum voices" : "Built-in synth (automatic)";
        box.addItem (automatic, autoId);

        box.addSectionHeading ("Built-in synth");
        for (int i = 0; i < 4; ++i)
        {
            box.addItem (presetNames[i], synthId + i);
            specs[synthId + i] = std::string ("synth:") + presets[i];
        }

        if (generalMidi)
        {
            box.addSectionHeading ("General MIDI");
            for (int family = 0; family < 16; ++family)
            {
                juce::PopupMenu sub;
                for (int program = family * 8; program < family * 8 + 8; ++program)
                {
                    sub.addItem (gmId + program, u (model::gm::soundName (0, program)));
                    specs[gmId + program] = "gm:0:" + std::to_string (program);
                }
                menu->addSubMenu (u (std::string (model::gm::familyName (family))), sub);
            }
            juce::PopupMenu kits;
            for (const auto& kit : model::gm::kits())
            {
                kits.addItem (kitId + kit.program, u (model::gm::soundName (model::gm::drumBank, kit.program)));
                specs[kitId + kit.program] = "gm:" + std::to_string (model::gm::drumBank) + ":" + std::to_string (kit.program);
            }
            menu->addSubMenu ("Drum kits", kits);
        }

        const auto& song = studio.project();
        bool rackHeading = false;
        for (size_t i = 0; i < song.instruments.size(); ++i)
        {
            const auto& inst = song.instruments[i];
            if (model::isDrum (inst.kind))
                continue;   // a single drum voice plays one sound
            if (! rackHeading)
                box.addSectionHeading ("In this song's rack");
            rackHeading = true;
            const auto id = rackId + static_cast<int> (i);
            box.addItem (u (inst.name), id);
            specs[id] = "rack:" + std::to_string (inst.id);
        }

        const auto plugins = studio.pluginCatalog().search ({}, true);
        bool pluginHeading = false;
        for (size_t i = 0; i < plugins.size(); ++i)
        {
            if (! studio.isPluginVisibleInPickers (*plugins[i]))
                continue;
            if (! pluginHeading)
                box.addSectionHeading ("Instrument plugins");
            pluginHeading = true;
            const auto id = pluginId + static_cast<int> (i);
            box.addItem (plugins[i]->name + " (" + plugins[i]->format + ")", id);
            specs[id] = "plugin:" + plugins[i]->path.toStdString();
        }
        box.setSelectedId (autoId, juce::dontSendNotification);
    }

    MidiImportOptions MidiImportDialog::currentOptions() const
    {
        MidiImportOptions options;
        options.generalMidi = generalMidi;
        options.splitBars = splitToggle.getToggleState() ? 16 : 0;
        options.targetTrack = targetTrack;
        if (tempoBox.getNumItems() > 0)
            options.tempo = tempoBox.getSelectedId() == 1 ? MidiImportOptions::Tempo::useFile : MidiImportOptions::Tempo::keepSong;
        for (const auto& row : rows)
        {
            const auto it = specs.find (row->sound.getSelectedId());
            options.sounds.push_back (it != specs.end() ? it->second : std::string());
        }
        return options;
    }

    core::Result MidiImportDialog::confirm()
    {
        const auto result = studio.importMidi (file, atBeat, currentOptions());
        if (result.failed())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import failed", u (result.message()));
            return result;
        }
        if (afterImport)
            afterImport();
        close();
        return result;
    }

    bool MidiImportDialog::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::returnKey)
        {
            (void) confirm();
            return true;
        }
        return false;
    }

    void MidiImportDialog::close()
    {
        if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
            window->exitModalState (0);   // the window deletes itself and this dialog
    }

    juce::String MidiImportDialog::targetText() const
    {
        const auto* track = studio.project().findTrack (targetTrack);
        const bool onTrack = scan.parts.size() == 1 && track != nullptr && track->holdsClips()
                          && std::none_of (track->clips.begin(), track->clips.end(), [] (const model::Clip& c) { return c.kind == model::ClipKind::audio; });
        juce::String text;
        text << file.getFileName() << ": " << static_cast<int> (scan.parts.size()) << (scan.parts.size() == 1 ? " part" : " parts") << ", ";
        if (onTrack)
            text << "goes on " << u (track->name);
        else
            text << (scan.parts.size() == 1 ? "goes on a new track" : "each on a new track");
        text << " at bar " << juce::String (static_cast<int> (std::floor (atBeat / std::max (0.25, studio.project().beatsPerBar()))) + 1) << ".";
        return text;
    }

    // Layout and drawing --------------------------------------------------------------------------------
    void MidiImportDialog::resized()
    {
        auto area = getLocalBounds().reduced (space::xl, 0);
        area.removeFromTop (introHeight);
        auto footer = area.removeFromBottom (footerHeight);
        auto options = area.removeFromBottom (optionsHeight);
        viewport.setBounds (area);

        const auto width = area.getWidth() - (static_cast<int> (rows.size()) > maxVisibleRows ? viewport.getScrollBarThickness() + space::xs : 0);
        list.setSize (width, static_cast<int> (rows.size()) * rowHeight);
        for (size_t i = 0; i < rows.size(); ++i)
            rows[i]->setBounds (0, static_cast<int> (i) * rowHeight, width, rowHeight);

        auto optionRow = options.withSizeKeepingCentre (options.getWidth(), size::controlHeight);
        splitToggle.setBounds (optionRow.removeFromLeft (240));
        tempoBox.setBounds (optionRow.removeFromRight (soundWidth));

        footer = footer.reduced (0, space::lg);
        importButton.setBounds (footer.removeFromRight (120));
        footer.removeFromRight (space::sm);
        cancelButton.setBounds (footer.removeFromRight (100));
    }

    void MidiImportDialog::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        auto intro = getLocalBounds().reduced (space::xl, 0).removeFromTop (introHeight).withTrimmedTop (space::lg);
        const auto editorial = currentLook().editorialHeadings;
        g.setColour (colour::text);
        g.setFont (editorial ? displayFont (type::display) : font (type::title, Weight::semibold));
        g.drawText ("Import MIDI", intro.removeFromTop (24), juce::Justification::centredLeft);
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        g.drawText (targetText(), intro.removeFromTop (18), juce::Justification::centredLeft, true);
        g.drawText (generalMidi ? "Choose the sound each part plays. The file's own sound is picked unless you change it."
                                : "Choose the sound each part plays. For General MIDI sounds, put a .sf2 SoundFont in Music/Music Studio/Sounds.",
                    intro.removeFromTop (18), juce::Justification::centredLeft, true);

        auto footer = getLocalBounds().removeFromBottom (footerHeight);
        g.setColour (colour::hairline);
        g.fillRect (0, footer.getY(), getWidth(), 1);
    }
}
