#include "MidiImportDialog.h"

#include <ms/model/GeneralMidi.h>
#include <ms/model/Groove.h>

#include <algorithm>
#include <cmath>
#include <set>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int dialogWidth = 740;
        constexpr int headerHeight = 104;
        constexpr int filterBarHeight = 36;
        constexpr int rowHeight = 52;
        constexpr int optionsHeight = 112;
        constexpr int footerHeight = 96;
        constexpr int maxVisibleRows = 6;
        constexpr int soundWidth = 240;

        constexpr int autoId = 1;
        constexpr int synthId = 10;
        constexpr int gmId = 2000;
        constexpr int kitId = 3000;
        constexpr int rackId = 4000;
        constexpr int pluginId = 5000;

        const char* const presets[] { "keys", "bass", "lead", "pad" };
        const char* const presetNames[] { "Keys", "Bass synth", "Lead", "Pad" };

        juce::String u (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

        double effectiveBeatsPerBar (const model::Project& song, model::Id patternId) noexcept
        {
            if (const auto* pat = song.findPattern (patternId))
            {
                const auto m = model::groove::meterOf (song, *pat);
                return std::max (0.25, model::groove::beatsPerBar (m));
            }
            return std::max (0.25, song.beatsPerBar());
        }
    }

    struct MidiImportDialog::Row final : public juce::Component
    {
        Row (const MidiPart& p, double bpb, std::function<void()> onChange)
            : part (p), beatsPerBar (std::max (0.25, bpb))
        {
            include.setToggleState (true, juce::dontSendNotification);
            include.setTitle ("Include " + u (p.trackName));
            include.onClick = [onChange] { if (onChange) onChange(); };
            addAndMakeVisible (include);

            sound.setTitle ("Sound for " + u (p.trackName));
            sound.setTooltip ("The sound this part plays");
            sound.onChange = [onChange] { if (onChange) onChange(); };
            addAndMakeVisible (sound);
        }

        void setShowSound (bool show)
        {
            if (showSound != show)
            {
                showSound = show;
                sound.setVisible (show);
                resized();
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            auto text = getLocalBounds().withTrimmedLeft (32).withTrimmedRight (showSound ? soundWidth + space::md : space::sm).reduced (0, space::xs);
            g.setColour (include.getToggleState() ? colour::text : colour::textDim);
            g.setFont (font (type::body, Weight::medium));
            juce::String title;
            title << "T" << (part.sourceTrack + 1) << " · " << u (part.trackName);
            g.drawText (title, text.removeFromTop (text.getHeight() / 2), juce::Justification::bottomLeft, true);

            g.setColour (colour::textDim);
            g.setFont (font (type::label));
            const int startBar = static_cast<int> (std::floor (part.firstBeat / beatsPerBar + 1.0e-9)) + 1;
            const double durBeats = std::max (0.0, part.lastBeat - part.firstBeat);
            const int durBars = std::max (1, static_cast<int> (std::ceil (durBeats / beatsPerBar - 1.0e-9)));
            juce::String detail;
            detail << (part.drums() ? juce::String ("Drums (Ch 10)") : "Ch " + juce::String (part.channel + 1))
                   << " · " << part.notes << (part.notes == 1 ? " note" : " notes")
                   << " · bar " << startBar
                   << " (" << durBars << (durBars == 1 ? " bar)" : " bars)");
            g.drawText (detail, text, juce::Justification::topLeft, true);

            g.setColour (colour::hairline);
            g.fillRect (0, getHeight() - 1, getWidth(), 1);
        }

        void resized() override
        {
            auto b = getLocalBounds();
            include.setBounds (b.removeFromLeft (28).withSizeKeepingCentre (24, 24));
            if (showSound)
                sound.setBounds (b.removeFromRight (soundWidth).withSizeKeepingCentre (soundWidth, size::controlHeight));
        }

        MidiPart part;
        double beatsPerBar = 4.0;
        bool showSound = true;
        juce::ToggleButton include;
        juce::ComboBox sound;
    };

    // Modal launchers --------------------------------------------------------------------------------
    void MidiImportDialog::show (Studio& studio, const juce::File& file, double atBeat, model::Id targetTrack,
                                 std::function<void()> afterImport)
    {
        if (! isMidiFileExtension (file))
        {
            const juce::String msg = "Only .mid and .midi files can be imported as MIDI.";
            studio.setMessage (msg);
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import failed", msg);
            return;
        }
        juce::MemoryBlock bytes;
        if (! file.existsAsFile() || ! file.loadFileAsData (bytes))
        {
            const juce::String msg = "Could not read " + file.getFullPathName();
            studio.setMessage (msg);
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import failed", msg);
            return;
        }
        MidiScan scan;
        if (const auto r = scanMidiData (bytes.getData(), bytes.getSize(), file.getFileNameWithoutExtension().toStdString(), scan); r.failed())
        {
            studio.setMessage (u (r.message()));
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import failed", u (r.message()));
            return;
        }
        Context ctx;
        ctx.entry = MidiImportEntry::arrangement;
        ctx.anchorBeat = std::max (0.0, atBeat);
        ctx.targetTrack = targetTrack;
        auto* dialog = new MidiImportDialog (studio, file, std::move (bytes), std::move (scan), ctx);
        dialog->afterImportLegacy = std::move (afterImport);
        juce::DialogWindow::LaunchOptions options;
        options.content.setOwned (dialog);
        options.dialogTitle = "Import MIDI";
        options.dialogBackgroundColour = colour::panel;
        options.useNativeTitleBar = true;
        options.resizable = false;
        options.escapeKeyTriggersCloseButton = true;
        launchDialogOnActiveMonitor (options);
    }

    void MidiImportDialog::showForPianoRoll (Studio& studio, const juce::File& file, model::Id patternId,
                                             model::Id instrumentId, model::Id activeClipId,
                                             double anchorBeat, double cursorBeat,
                                             std::function<void (const MidiImportResult&)> afterImport)
    {
        if (! isMidiFileExtension (file))
        {
            const juce::String msg = "Only .mid and .midi files can be imported into the Piano Roll.";
            studio.setMessage (msg);
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import failed", msg);
            return;
        }
        juce::MemoryBlock bytes;
        if (! file.existsAsFile() || ! file.loadFileAsData (bytes))
        {
            const juce::String msg = "Could not read " + file.getFullPathName();
            studio.setMessage (msg);
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import failed", msg);
            return;
        }
        MidiScan scan;
        if (const auto r = scanMidiData (bytes.getData(), bytes.getSize(), file.getFileNameWithoutExtension().toStdString(), scan); r.failed())
        {
            studio.setMessage (u (r.message()));
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import failed", u (r.message()));
            return;
        }
        Context ctx;
        ctx.entry = MidiImportEntry::pianoRoll;
        ctx.anchorBeat = std::max (0.0, anchorBeat);
        ctx.cursorBeat = cursorBeat;
        ctx.targetPattern = patternId;
        ctx.targetInstrument = instrumentId;
        ctx.targetClip = activeClipId;
        auto* dialog = new MidiImportDialog (studio, file, std::move (bytes), std::move (scan), ctx);
        dialog->afterImportDetailed = std::move (afterImport);
        juce::DialogWindow::LaunchOptions options;
        options.content.setOwned (dialog);
        options.dialogTitle = "Import MIDI into Piano Roll";
        options.dialogBackgroundColour = colour::panel;
        options.useNativeTitleBar = true;
        options.resizable = false;
        options.escapeKeyTriggersCloseButton = true;
        launchDialogOnActiveMonitor (options);
    }

    MidiImportDialog::MidiImportDialog (Studio& s, const juce::File& f, MidiScan sc, double beat, model::Id target)
        : studio (s), file (f), scan (std::move (sc))
    {
        ctx.entry = MidiImportEntry::arrangement;
        ctx.anchorBeat = std::max (0.0, beat);
        ctx.targetTrack = target;
        if (file.existsAsFile())
            (void) file.loadFileAsData (fileBytes);
        initUi();
    }

    MidiImportDialog::MidiImportDialog (Studio& s, const juce::File& f, juce::MemoryBlock bytes, MidiScan sc, Context c)
        : studio (s), file (f), fileBytes (std::move (bytes)), scan (std::move (sc)), ctx (c)
    {
        initUi();
    }

    MidiImportDialog::~MidiImportDialog() = default;

    void MidiImportDialog::initUi()
    {
        generalMidi = studio.generalMidiAvailable();
        const auto& song = studio.project();
        const double bpb = effectiveBeatsPerBar (song, ctx.targetPattern);

        // Mode box
        if (ctx.entry == MidiImportEntry::arrangement)
        {
            modeBox.addItem ("Separate tracks (default)", 1);
            modeBox.addItem ("One clip · Keep instruments", 2);
            modeBox.addItem ("One clip · One instrument", 3);
            modeBox.setSelectedId (1, juce::dontSendNotification);
            modeBox.setTitle ("Import output mode");
        }
        else
        {
            modeBox.addItem ("Blend into selected instrument", 1);
            modeBox.addItem ("Replace instrument contents", 2);
            modeBox.addItem ("New pattern (no Arrangement track)", 3);
            modeBox.setSelectedId (ctx.targetPattern == model::invalidId ? 3 : 1, juce::dontSendNotification);
            modeBox.setTitle ("Piano Roll edit mode");
        }
        modeBox.onChange = [this] { refreshPreview(); resized(); repaint(); };
        addAndMakeVisible (modeBox);

        copyToggle.setTooltip ("Duplicate the shared pattern and remap only the active clip before editing");
        copyToggle.onClick = [this] { refreshPreview(); };
        if (ctx.entry == MidiImportEntry::pianoRoll)
        {
            const int refs = model::countPatternReferences (song, ctx.targetPattern);
            copyToggle.setToggleState (refs > 1, juce::dontSendNotification);
            addAndMakeVisible (copyToggle);
        }

        // Filter strip
        allButton.setLabel ("All");
        allButton.onClick = [this]
        {
            for (auto& r : rows)
                if (r->isVisible())
                {
                    r->include.setToggleState (true, juce::dontSendNotification);
                    partChecked[r->part.key] = true;
                }
            refreshPreview();
        };
        addAndMakeVisible (allButton);

        noneButton.setLabel ("None");
        noneButton.onClick = [this]
        {
            for (auto& r : rows)
                if (r->isVisible())
                {
                    r->include.setToggleState (false, juce::dontSendNotification);
                    partChecked[r->part.key] = false;
                }
            refreshPreview();
        };
        addAndMakeVisible (noneButton);

        trackFilterBox.setTitle ("Filter by source track");
        trackFilterBox.onChange = [this]
        {
            const int id = trackFilterBox.getSelectedId();
            activeTrackFilter = (id <= 1) ? -1 : (id - 100);
            applyRowFilters();
            refreshPreview();
        };
        addAndMakeVisible (trackFilterBox);

        channelFilterBox.setTitle ("Filter by MIDI channel");
        channelFilterBox.onChange = [this]
        {
            activeChannelFilters.clear();
            const int id = channelFilterBox.getSelectedId();
            if (id >= 100)
                activeChannelFilters.insert (id - 100);
            applyRowFilters();
            refreshPreview();
        };
        addAndMakeVisible (channelFilterBox);

        // Build part rows keyed by MidiPartKey
        for (const auto& part : scan.parts)
        {
            partChecked[part.key] = true;
            auto row = std::make_unique<Row> (part, bpb, [this, key = part.key]
            {
                for (auto& r : rows)
                {
                    if (r->part.key == key)
                    {
                        partChecked[key] = r->include.getToggleState();
                        if (const auto it = specs.find (r->sound.getSelectedId()); it != specs.end())
                            partSoundOverrides[key] = it->second;
                        else
                            partSoundOverrides.erase (key);
                        break;
                    }
                }
                refreshPreview();
            });
            fillSounds (row->sound, part, true);
            list.addAndMakeVisible (*row);
            rows.push_back (std::move (row));
        }
        rebuildFilterOptions();

        viewport.setViewedComponent (&list, false);
        viewport.setScrollBarsShown (true, false);
        addAndMakeVisible (viewport);

        // Single-destination instrument picker (for One instrument / Piano Roll)
        oneInstrumentBox.setTitle ("Destination instrument");
        oneInstrumentBox.onChange = [this] { refreshPreview(); };
        fillOneInstrumentTargets();
        addChildComponent (oneInstrumentBox);

        // Anchor box (Piano Roll)
        if (ctx.entry == MidiImportEntry::pianoRoll)
        {
            anchorBox.addItem ("Anchor: Pattern start (bar 1)", 1);
            if (ctx.anchorBeat > 1.0e-6)
            {
                const int barNum = static_cast<int> (std::floor (ctx.anchorBeat / bpb + 1.0e-9)) + 1;
                anchorBox.addItem ("Anchor: Drop position (bar " + juce::String (barNum) + ", beat " + juce::String (ctx.anchorBeat, 2) + ")", 2);
                anchorBox.setSelectedId (2, juce::dontSendNotification);
            }
            else if (ctx.cursorBeat > 1.0e-6)
            {
                const int barNum = static_cast<int> (std::floor (ctx.cursorBeat / bpb + 1.0e-9)) + 1;
                anchorBox.addItem ("Anchor: Pattern cursor (bar " + juce::String (barNum) + ")", 3);
                anchorBox.setSelectedId (1, juce::dontSendNotification);
            }
            else
            {
                anchorBox.setSelectedId (1, juce::dontSendNotification);
            }
            anchorBox.setTitle ("Import anchor");
            anchorBox.onChange = [this] { refreshPreview(); };
            addAndMakeVisible (anchorBox);
        }

        alignToggle.setTooltip ("Shift all included parts together so the earliest selected note lands on the anchor");
        alignToggle.onClick = [this] { refreshPreview(); };
        addAndMakeVisible (alignToggle);

        splitToggle.setTooltip ("Separate tracks only. Off: one pattern per part. On: 16-bar patterns, skipping silent stretches.");
        splitToggle.onClick = [this] { refreshPreview(); };
        addChildComponent (splitToggle);

        if (ctx.entry == MidiImportEntry::arrangement && scan.fileBpm >= 20.0 && scan.fileBpm <= 999.0)
        {
            const bool empty = std::all_of (song.tracks.begin(), song.tracks.end(), [] (const auto& t) { return t.clips.empty(); });
            tempoBox.addItem ("Tempo: file's (" + juce::String (scan.fileBpm, 1) + " BPM)", 1);
            tempoBox.addItem ("Tempo: keep song's (" + juce::String (song.bpm, 1) + " BPM)", 2);
            tempoBox.setSelectedId (empty ? 1 : 2, juce::dontSendNotification);
            tempoBox.setTitle ("Song tempo");
            tempoBox.onChange = [this] { refreshPreview(); };
            addAndMakeVisible (tempoBox);
        }

        includeDrumsToggle.setTooltip ("For pitched targets, channel 10 drum notes start unchecked so drum pitches are not silently sent to a pitched instrument.");
        includeDrumsToggle.setToggleState (false, juce::dontSendNotification);
        includeDrumsToggle.onClick = [this] { refreshPreview(); };
        addChildComponent (includeDrumsToggle);

        conflictBox.addItem ("Conflicts: Keep first source's lane", 1);
        conflictBox.addItem ("Conflicts: Keep second source's lane", 2);
        conflictBox.addItem ("Conflicts: Notes only (skip conflicting lanes)", 3);
        conflictBox.setSelectedId (1, juce::dontSendNotification);
        conflictBox.setTitle ("Controller conflict resolution");
        conflictBox.onChange = [this] { refreshPreview(); };
        addChildComponent (conflictBox);

        overflowBox.addItem ("Over 4,096 steps: Do not import (Cancel)", 1);
        overflowBox.addItem (ctx.entry == MidiImportEntry::pianoRoll
                                 ? "Over 4,096 steps: Split into sequential patterns"
                                 : "Over 4,096 steps: Split into sequential clips", 2);
        overflowBox.setSelectedId (1, juce::dontSendNotification);
        overflowBox.setTitle ("Overflow handling");
        overflowBox.onChange = [this] { refreshPreview(); };
        addChildComponent (overflowBox);

        confirmReplaceToggle.setButtonText ("Confirm clearing existing instrument notes, steps & controllers");
        confirmReplaceToggle.onClick = [this] { refreshPreview(); };
        addChildComponent (confirmReplaceToggle);

        previewLabel.setJustificationType (juce::Justification::centredLeft);
        previewLabel.setFont (font (type::label));
        previewLabel.setColour (juce::Label::textColourId, colour::textDim);
        previewLabel.setMinimumHorizontalScale (0.85f);
        addAndMakeVisible (previewLabel);

        importButton.setLabel ("Import");
        importButton.onClick = [this] { (void) confirm(); };
        addAndMakeVisible (importButton);

        cancelButton.setLabel ("Cancel");
        cancelButton.onClick = [this] { close(); };
        addAndMakeVisible (cancelButton);

        const int visible = std::clamp (static_cast<int> (rows.size()), 2, maxVisibleRows);
        setSize (dialogWidth, headerHeight + filterBarHeight + visible * rowHeight + optionsHeight + footerHeight);
        setWantsKeyboardFocus (true);

        applyRowFilters();
        refreshPreview();
    }

    bool MidiImportDialog::isOneInstrumentMode() const noexcept
    {
        return ctx.entry == MidiImportEntry::pianoRoll || modeBox.getSelectedId() == 3;
    }

    void MidiImportDialog::rebuildFilterOptions()
    {
        trackFilterBox.clear (juce::dontSendNotification);
        trackFilterBox.addItem ("All tracks", 1);
        std::set<int> tracks;
        std::set<int> channels;
        for (const auto& p : scan.parts)
        {
            tracks.insert (p.sourceTrack);
            channels.insert (p.channel);
        }
        for (const int t : tracks)
            trackFilterBox.addItem ("Track " + juce::String (t + 1), 100 + t);
        trackFilterBox.setSelectedId (1, juce::dontSendNotification);

        channelFilterBox.clear (juce::dontSendNotification);
        channelFilterBox.addItem ("All channels", 1);
        for (const int ch : channels)
            channelFilterBox.addItem (ch == 9 ? "Ch 10 (Drums)" : ("Ch " + juce::String (ch + 1)), 100 + ch);
        channelFilterBox.setSelectedId (1, juce::dontSendNotification);
    }

    void MidiImportDialog::applyRowFilters()
    {
        const bool showPerPartSound = ! isOneInstrumentMode();
        int visibleIndex = 0;
        const int listW = std::max (200, viewport.getWidth() - viewport.getScrollBarThickness() - space::xs);
        for (auto& r : rows)
        {
            const bool trackOk = (activeTrackFilter < 0 || r->part.sourceTrack == activeTrackFilter);
            const bool chanOk = activeChannelFilters.empty() || activeChannelFilters.count (r->part.channel) != 0;
            const bool vis = trackOk && chanOk;
            r->setVisible (vis);
            r->setShowSound (showPerPartSound);
            if (vis)
            {
                r->setBounds (0, visibleIndex * rowHeight, listW, rowHeight);
                ++visibleIndex;
            }
        }
        list.setSize (listW, std::max (rowHeight, visibleIndex * rowHeight));
    }

    void MidiImportDialog::fillOneInstrumentTargets()
    {
        oneInstrumentBox.clear (juce::dontSendNotification);
        oneInstSpecs.clear();
        const auto& song = studio.project();
        int selectedMenuId = 0;

        for (size_t i = 0; i < song.instruments.size(); ++i)
        {
            const auto& inst = song.instruments[i];
            if (model::isDrum (inst.kind))
                continue;
            const int id = rackId + static_cast<int> (i);
            oneInstrumentBox.addItem ("Rack: " + u (inst.name), id);
            oneInstSpecs[id] = "rack:" + std::to_string (inst.id);
            if (inst.id == ctx.targetInstrument)
                selectedMenuId = id;
        }

        oneInstrumentBox.addSectionHeading ("Create new instrument");
        for (int i = 0; i < 4; ++i)
        {
            const int id = synthId + i;
            oneInstrumentBox.addItem ("New synth: " + juce::String (presetNames[i]), id);
            oneInstSpecs[id] = std::string ("synth:") + presets[i];
        }
        if (generalMidi)
        {
            oneInstrumentBox.addItem ("New GM: Acoustic Grand Piano", gmId);
            oneInstSpecs[gmId] = "gm:0:0";
            oneInstrumentBox.addItem ("New GM: Standard Drum Kit", kitId);
            oneInstSpecs[kitId] = "gm:" + std::to_string (model::gm::drumBank) + ":0";
        }

        if (selectedMenuId != 0)
            oneInstrumentBox.setSelectedId (selectedMenuId, juce::dontSendNotification);
        else if (oneInstrumentBox.getNumItems() > 0)
            oneInstrumentBox.setSelectedItemIndex (0, juce::dontSendNotification);
    }

    void MidiImportDialog::fillSounds (juce::ComboBox& box, const MidiPart& part, bool allowAuto)
    {
        auto* menu = box.getRootMenu();
        if (allowAuto)
        {
            juce::String automatic;
            if (generalMidi)
            {
                const auto bank = part.drums() ? model::gm::drumBank : 0;
                automatic = "From file: " + u (model::gm::soundName (bank, std::max (0, part.program)));
                if (part.program < 0 && ! part.drums())
                    automatic << " (default)";
            }
            else
                automatic = part.drums() ? "Built-in drum voices" : "Built-in synth (auto)";
            box.addItem (automatic, autoId);
        }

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
                continue;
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

    MidiImportPlanRequest MidiImportDialog::currentPlanRequest() const
    {
        MidiImportPlanRequest req;
        req.entry = ctx.entry;
        req.generalMidi = generalMidi;
        req.alignFirstNote = alignToggle.getToggleState();
        req.targetTrackId = ctx.targetTrack;
        req.targetPatternId = ctx.targetPattern;
        req.targetClipId = ctx.targetClip;
        req.partSounds = partSoundOverrides;
        req.includeDrumsInPitched = includeDrumsToggle.getToggleState();
        req.confirmReplaceInstrument = confirmReplaceToggle.getToggleState();

        if (ctx.entry == MidiImportEntry::arrangement)
        {
            req.anchorBeat = ctx.anchorBeat;
            const int m = modeBox.getSelectedId();
            req.outputMode = m == 2 ? model::MidiOutputMode::oneClipKeepInstruments
                           : m == 3 ? model::MidiOutputMode::oneClipOneInstrument
                                    : model::MidiOutputMode::separateTracks;
            req.splitBars = (req.outputMode == model::MidiOutputMode::separateTracks && splitToggle.getToggleState()) ? 16 : 0;
            if (tempoBox.getNumItems() > 0)
                req.tempo = tempoBox.getSelectedId() == 1 ? MidiImportOptions::Tempo::useFile : MidiImportOptions::Tempo::keepSong;
        }
        else
        {
            const int aid = anchorBox.getSelectedId();
            req.anchorBeat = aid == 2 ? ctx.anchorBeat : (aid == 3 ? std::max (0.0, ctx.cursorBeat) : 0.0);
            const int em = modeBox.getSelectedId();
            req.patternEditMode = em == 2 ? model::PatternEditMode::replaceInstrument
                                : em == 3 ? model::PatternEditMode::newPattern
                                          : model::PatternEditMode::blend;
            req.makeIndependentCopy = (req.patternEditMode != model::PatternEditMode::newPattern) && copyToggle.getToggleState();
            req.tempo = MidiImportOptions::Tempo::keepSong;
        }

        if (isOneInstrumentMode())
        {
            const auto it = oneInstSpecs.find (oneInstrumentBox.getSelectedId());
            if (it != oneInstSpecs.end())
            {
                const juce::String sp (it->second);
                if (sp.startsWith ("rack:"))
                    req.targetInstrumentId = static_cast<model::Id> (sp.fromFirstOccurrenceOf ("rack:", false, false).getLargeIntValue());
                else
                {
                    req.targetInstrumentId = model::invalidId;
                    req.oneInstrumentSoundSpec = it->second;
                }
            }
        }

        // Effective selection = intersection of checked rows and visible (filtered) rows.
        req.usePartFilter = true;
        for (const auto& r : rows)
        {
            const bool checked = partChecked.count (r->part.key) ? partChecked.at (r->part.key) : true;
            if (r->isVisible() && checked)
                req.selectedParts.push_back (r->part.key);
        }

        const int cid = conflictBox.getSelectedId();
        req.conflictPolicy = cid == 2 ? model::ConflictResolution::keepSourceIndex
                           : cid == 3 ? model::ConflictResolution::notesOnly
                                      : model::ConflictResolution::keepFirst;
        req.preferredConflictSource = cid == 2 ? 1 : 0;

        req.overflowPolicy = overflowBox.getSelectedId() == 2 ? model::OverflowPolicy::splitSequential
                                                              : model::OverflowPolicy::reject;
        return req;
    }

    void MidiImportDialog::refreshPreview()
    {
        const auto req = currentPlanRequest();
        previewPlan = {};
        if (fileBytes.getSize() > 0)
            (void) planMidiImportData (fileBytes.getData(), fileBytes.getSize(),
                                       file.getFileNameWithoutExtension().toStdString(),
                                       studio.project(), req, previewPlan);

        const bool oneInst = isOneInstrumentMode();
        const bool isSep = (ctx.entry == MidiImportEntry::arrangement && req.outputMode == model::MidiOutputMode::separateTracks);
        const bool hasDrumsInSelection = std::any_of (scan.parts.begin(), scan.parts.end(), [] (const MidiPart& p) { return p.drums(); });

        oneInstrumentBox.setVisible (oneInst);
        splitToggle.setVisible (isSep);
        includeDrumsToggle.setVisible (oneInst && hasDrumsInSelection);
        conflictBox.setVisible (! previewPlan.conflicts.empty());
        overflowBox.setVisible (previewPlan.exceedsPatternLimit);
        const bool needsReplaceConfirm = (ctx.entry == MidiImportEntry::pianoRoll
                                          && req.patternEditMode == model::PatternEditMode::replaceInstrument
                                          && (previewPlan.existingNotesToReplace > 0
                                              || previewPlan.existingStepsToReplace > 0
                                              || previewPlan.existingControlsToReplace > 0));
        confirmReplaceToggle.setVisible (needsReplaceConfirm);
        if (needsReplaceConfirm)
        {
            confirmReplaceToggle.setButtonText ("Confirm clearing " + juce::String (previewPlan.existingNotesToReplace) + " notes, "
                                                + juce::String (previewPlan.existingStepsToReplace) + " steps, "
                                                + juce::String (previewPlan.existingControlsToReplace) + " controls");
        }
        copyToggle.setVisible (ctx.entry == MidiImportEntry::pianoRoll && req.patternEditMode != model::PatternEditMode::newPattern);

        // Build exact preview text
        juce::String summary;
        const double bpb = effectiveBeatsPerBar (studio.project(), ctx.targetPattern);
        const int startBar = static_cast<int> (std::floor (previewPlan.startBeat / bpb + 1.0e-9)) + 1;
        const int endBar = std::max (startBar, static_cast<int> (std::ceil (previewPlan.endBeat / bpb - 1.0e-9)));

        if (! previewPlan.blockers.empty())
        {
            summary = "Blocked: " + u (previewPlan.blockers.front());
            previewLabel.setColour (juce::Label::textColourId, colour::warning);
        }
        else
        {
            summary << previewPlan.totalNotes << " notes";
            if (previewPlan.totalControlPoints > 0)
                summary << ", " << previewPlan.totalControlPoints << " controls";
            summary << " · " << u (previewPlan.destinationSummary)
                    << " (bars " << startBar << "–" << endBar << ")";
            if (previewPlan.excludedDrumNotes > 0)
                summary << " · " << previewPlan.excludedDrumNotes << " drum notes excluded";
            if (! previewPlan.warnings.empty())
                summary << "\nNote: " << u (previewPlan.warnings.front());
            previewLabel.setColour (juce::Label::textColourId, previewPlan.warnings.empty() ? colour::textDim : colour::text);
        }
        previewLabel.setText (summary, juce::dontSendNotification);

        if (ctx.entry == MidiImportEntry::pianoRoll)
        {
            const int em = modeBox.getSelectedId();
            importButton.setLabel (em == 2 ? "Replace" : (em == 3 ? "New Pattern" : "Blend"));
        }
        else
            importButton.setLabel ("Import");

        importButton.setEnabled (previewPlan.valid);
        applyRowFilters();
        resized();
        repaint();
    }

    MidiImportOptions MidiImportDialog::currentOptions() const
    {
        MidiImportOptions options;
        options.generalMidi = generalMidi;
        options.splitBars = (modeBox.getSelectedId() == 1 && splitToggle.getToggleState()) ? 16 : 0;
        options.targetTrack = ctx.targetTrack;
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
        refreshPreview();
        if (! previewPlan.valid)
        {
            const auto msg = previewPlan.blockers.empty() ? "Import is not valid." : previewPlan.blockers.front();
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import blocked", u (msg));
            return core::Result::failure (msg);
        }

        MidiImportResult detailed;
        const auto result = studio.importMidiPlan (file, previewPlan, currentPlanRequest(), &detailed);
        if (result.failed())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import failed", u (result.message()));
            return result;
        }
        if (afterImportDetailed)
            afterImportDetailed (detailed);
        if (afterImportLegacy)
            afterImportLegacy();
        close();
        return result;
    }

    bool MidiImportDialog::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::returnKey && importButton.isEnabled())
        {
            (void) confirm();
            return true;
        }
        if (key == juce::KeyPress::escapeKey)
        {
            close();
            return true;
        }
        return false;
    }

    void MidiImportDialog::close()
    {
        if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
            window->exitModalState (0);
    }

    juce::String MidiImportDialog::targetText() const
    {
        juce::String text;
        text << file.getFileName() << " (" << static_cast<int> (scan.parts.size())
             << (scan.parts.size() == 1 ? " part)" : " parts)")
             << " · " << u (previewPlan.destinationSummary);
        return text;
    }

    void MidiImportDialog::resized()
    {
        auto area = getLocalBounds().reduced (space::lg, 0);
        auto header = area.removeFromTop (headerHeight);
        auto modeRow = header.removeFromBottom (size::controlHeight + space::sm).reduced (0, space::xs);
        modeBox.setBounds (modeRow.removeFromLeft (280));
        if (copyToggle.isVisible())
        {
            modeRow.removeFromLeft (space::sm);
            copyToggle.setBounds (modeRow.removeFromLeft (200));
        }

        auto filterRow = area.removeFromTop (filterBarHeight).reduced (0, space::xs);
        allButton.setBounds (filterRow.removeFromLeft (54));
        filterRow.removeFromLeft (space::xs);
        noneButton.setBounds (filterRow.removeFromLeft (64));
        filterRow.removeFromLeft (space::sm);
        trackFilterBox.setBounds (filterRow.removeFromLeft (150));
        filterRow.removeFromLeft (space::sm);
        channelFilterBox.setBounds (filterRow.removeFromLeft (150));

        auto footer = area.removeFromBottom (footerHeight);
        auto options = area.removeFromBottom (optionsHeight).reduced (0, space::xs);
        viewport.setBounds (area);

        const int listW = std::max (200, area.getWidth() - viewport.getScrollBarThickness() - space::xs);
        int visibleCount = 0;
        for (auto& r : rows)
        {
            if (r->isVisible())
            {
                r->setBounds (0, visibleCount * rowHeight, listW, rowHeight);
                ++visibleCount;
            }
        }
        list.setSize (listW, std::max (rowHeight, visibleCount * rowHeight));

        // Options row 1: primary destination / anchor / tempo / split
        auto optRow1 = options.removeFromTop (size::controlHeight);
        if (oneInstrumentBox.isVisible())
        {
            oneInstrumentBox.setBounds (optRow1.removeFromLeft (240));
            optRow1.removeFromLeft (space::sm);
        }
        if (anchorBox.isVisible())
        {
            anchorBox.setBounds (optRow1.removeFromLeft (230));
            optRow1.removeFromLeft (space::sm);
        }
        if (splitToggle.isVisible())
        {
            splitToggle.setBounds (optRow1.removeFromLeft (220));
            optRow1.removeFromLeft (space::sm);
        }
        if (tempoBox.isVisible())
            tempoBox.setBounds (optRow1.removeFromRight (230));

        options.removeFromTop (space::xs);
        // Options row 2: Align first note + Include drums + Conflict / Overflow
        auto optRow2 = options.removeFromTop (size::controlHeight);
        alignToggle.setBounds (optRow2.removeFromLeft (145));
        if (includeDrumsToggle.isVisible())
        {
            optRow2.removeFromLeft (space::sm);
            includeDrumsToggle.setBounds (optRow2.removeFromLeft (180));
        }
        if (conflictBox.isVisible())
        {
            optRow2.removeFromLeft (space::sm);
            conflictBox.setBounds (optRow2.removeFromLeft (260));
        }
        if (overflowBox.isVisible())
            overflowBox.setBounds (optRow2.removeFromRight (260));

        if (confirmReplaceToggle.isVisible())
        {
            options.removeFromTop (space::xs);
            confirmReplaceToggle.setBounds (options.removeFromTop (24));
        }

        // Footer: preview label + Import / Cancel buttons
        auto footerInner = footer.reduced (0, space::sm);
        auto btnRow = footerInner.removeFromBottom (size::controlHeight);
        importButton.setBounds (btnRow.removeFromRight (132));
        btnRow.removeFromRight (space::sm);
        cancelButton.setBounds (btnRow.removeFromRight (96));
        previewLabel.setBounds (footerInner);
    }

    void MidiImportDialog::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        auto intro = getLocalBounds().reduced (space::lg, 0).removeFromTop (headerHeight - size::controlHeight - space::sm).withTrimmedTop (space::md);
        const auto editorial = currentLook().editorialHeadings;
        g.setColour (colour::text);
        g.setFont (editorial ? displayFont (type::display) : font (type::title, Weight::semibold));
        g.drawText (ctx.entry == MidiImportEntry::pianoRoll ? "Import MIDI into Piano Roll" : "Import MIDI",
                    intro.removeFromTop (24), juce::Justification::centredLeft);
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        g.drawText (targetText(), intro.removeFromTop (18), juce::Justification::centredLeft, true);

        const int footerY = getHeight() - footerHeight;
        g.setColour (colour::hairline);
        g.fillRect (0, footerY, getWidth(), 1);
    }
}
