#include "ExportDialog.h"
#include "SongInfoDialog.h"

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int rowHeight = 28;
        constexpr int labelWidth = 120;
        constexpr int dialogWidth = 560;
        constexpr int formHeight = 9 * (rowHeight + space::sm) + 3 * (rowHeight + space::xs);
        constexpr int reportHeight = 250;
        constexpr int detailsHeight = 140;
        constexpr int reportTop = formHeight + rowHeight + 2 * space::lg;   // below the form and the button row

        const int sampleRates[] { 44100, 48000, 88200, 96000 };

        void setUpLabel (juce::Label& l, const juce::String& text)
        {
            l.setText (text, juce::dontSendNotification);
            l.setFont (font (type::label, Weight::medium));
            l.setColour (juce::Label::textColourId, colour::textDim);
        }
    }

    void ExportDialog::show (Studio& studio, juce::PropertiesFile* settings, std::optional<std::pair<double, double>> selection)
    {
        juce::DialogWindow::LaunchOptions options;
        options.content.setOwned (new ExportDialog (studio, settings, selection));
        options.dialogTitle = "Export";
        options.dialogBackgroundColour = colour::panel;
        options.useNativeTitleBar = true;
        options.resizable = false;
        options.escapeKeyTriggersCloseButton = true;
        launchDialogOnActiveMonitor (options);
    }

    ExportDialog::ExportDialog (Studio& s, juce::PropertiesFile* props, std::optional<std::pair<double, double>> sel)
        : studio (s), settings (props), lame (findLame()), selection (sel)
    {
        if (selection && selection->second - selection->first <= 1.0e-9)
            selection.reset();
        setUpLabel (formatLabel, "Format");
        setUpLabel (depthLabel, "Bit depth");
        setUpLabel (rateLabel, "Sample rate");
        setUpLabel (rangeLabel, "Range");
        setUpLabel (tailLabel, "Tail");
        setUpLabel (normalizeLabel, "Normalize");
        setUpLabel (targetLabel, "Release target");
        setUpLabel (stemsLabel, "Stems");
        setUpLabel (namesLabel, "Stem names");

        formatBox.addItem ("WAV (lossless)", 1);
        formatBox.addItem ("FLAC (lossless, smaller)", 2);
        formatBox.addItem ("OGG Vorbis (256 kbps)", 3);
        formatBox.addItem (lame.existsAsFile() ? juce::String ("MP3 (320 kbps, LAME)") : juce::String ("MP3 (install LAME to enable)"), 4);
        formatBox.setItemEnabled (4, lame.existsAsFile());
        formatBox.addItem ("AIFF (lossless)", 5);

        depthBox.addItem ("16-bit", 16);
        depthBox.addItem ("24-bit", 24);
        depthBox.addItem ("32-bit float", 32);

        for (const auto hz : sampleRates)
            rateBox.addItem (juce::String (hz / 1000.0, hz % 1000 == 0 ? 0 : 1) + " kHz", hz);

        const auto& song = studio.project();
        const bool hasLoop = song.loopEndBeat > song.loopStartBeat;
        rangeBox.addItem ("Whole song", 1);
        rangeBox.addItem ("Loop range only", 2);
        rangeBox.setItemEnabled (2, hasLoop);
        rangeBox.addItem (selection ? "Time selection (bars " + formatPosition (selection->first, song.beatsPerBar()).upToFirstOccurrenceOf (".", false, false)
                                          + " to " + formatPosition (selection->second, song.beatsPerBar()).upToFirstOccurrenceOf (".", false, false) + ")"
                                    : juce::String ("Time selection (select a range first)"), 3);
        rangeBox.setItemEnabled (3, selection.has_value());

        // FL's tail choices (ADR-0075), with user-selectable tail length (up to SpaceReverb's 12 s decay).
        tailBox.addItem ("Leave the ring-out", 1);
        tailBox.addItem ("Wrap the ring-out onto the start (seamless loops)", 2);
        tailBox.addItem ("Cut at the end", 3);
        tailBox.setTooltip ("What happens to reverb and releases after the range. Wrap keeps the file exactly the range long "
                            "and mixes the ring-out back onto its start, so it loops without a gap or a click");
        for (const int secs : { 1, 2, 4, 6, 8, 12 })
            tailLengthBox.addItem (juce::String (secs) + " s", secs);
        tailLengthBox.setTooltip ("How long reverbs and instrument releases ring out after the range");

        stemsBox.addItem ("None", 1);
        stemsBox.addItem ("Each track", 2);
        stemsBox.addItem ("Each bus feeding the master", 3);
        stemsBox.setTooltip ("Extra files next to the mix. Bus stems add up to the mix when the master has no effects on them.");
        namesEditor.setTooltip ("Stem file names. Tokens: {project} {n} {name} {kind} {bpm} {date}");
        namesEditor.setFont (monoFont (type::label));
        namesEditor.setIndents (8, 7);

        normalizeBox.addItem ("Off (as mixed)", 1);
        normalizeBox.addItem ("Peak to -1 dBTP", 2);
        normalizeBox.addItem ("Loudness to the target", 3);

        int id = 0;
        for (const auto& t : releaseTargets())
            targetBox.addItem (t.name, ++id);
        targetBox.setTooltip ("What the Release Check compares the export with, and the level \"Loudness to the target\" aims for");

        // Remembered choices.
        auto get = [this] (const char* key, int fallback) { return settings != nullptr ? settings->getIntValue (key, fallback) : fallback; };
        formatBox.setSelectedId (juce::jlimit (1, 5, get ("exportFormat", 1)), juce::dontSendNotification);
        if (! formatBox.isItemEnabled (formatBox.getSelectedId()))
            formatBox.setSelectedId (1, juce::dontSendNotification);
        depthBox.setSelectedId (get ("exportDepth", 24), juce::dontSendNotification);
        if (depthBox.getSelectedId() == 0)
            depthBox.setSelectedId (24, juce::dontSendNotification);
        rateBox.setSelectedId (get ("exportRateHz", 48000), juce::dontSendNotification);
        if (rateBox.getSelectedId() == 0)
            rateBox.setSelectedId (48000, juce::dontSendNotification);
        rangeBox.setSelectedId (selection ? 3 : hasLoop && song.loopEnabled ? 2 : 1, juce::dontSendNotification);
        stemsBox.setSelectedId (juce::jlimit (1, 3, get ("exportStems", 1)), juce::dontSendNotification);
        tailBox.setSelectedId (juce::jlimit (1, 3, get ("exportTail", 1)), juce::dontSendNotification);
        tailLengthBox.setSelectedId (get ("exportTailSeconds", 2), juce::dontSendNotification);
        if (tailLengthBox.getSelectedId() == 0)
            tailLengthBox.setSelectedId (2, juce::dontSendNotification);
        namesEditor.setText (settings != nullptr ? settings->getValue ("exportStemNames", "{project} - {name}") : juce::String ("{project} - {name}"), false);
        masterMixToggle.setToggleState (get ("exportMasterFx", 1) != 0, juce::dontSendNotification);
        masterStemsToggle.setToggleState (get ("exportMasterFxStems", 0) != 0, juce::dontSendNotification);
        masterStemsToggle.setTooltip ("Off keeps stems clean of master processing, so they add up to the mix before mastering");
        normalizeBox.setSelectedId (juce::jlimit (1, 3, get ("exportNormalize", 1)), juce::dontSendNotification);
        targetBox.setSelectedId (juce::jlimit (1, id, get ("exportTarget", 1)), juce::dontSendNotification);
        ditherToggle.setToggleState (get ("exportDither", 1) != 0, juce::dontSendNotification);

        for (auto* box : { &formatBox, &depthBox, &rateBox, &rangeBox, &tailBox, &tailLengthBox, &normalizeBox, &targetBox, &stemsBox })
            box->onChange = [this] { refreshEnabled(); };
        for (auto* l : { &formatLabel, &depthLabel, &rateLabel, &rangeLabel, &tailLabel, &normalizeLabel, &targetLabel, &stemsLabel, &namesLabel })
            addAndMakeVisible (*l);
        for (auto* c : std::initializer_list<juce::Component*> { &formatBox, &depthBox, &rateBox, &rangeBox, &tailBox, &tailLengthBox, &normalizeBox, &targetBox,
                                                                 &stemsBox, &namesEditor, &ditherToggle, &masterMixToggle, &masterStemsToggle })
            addAndMakeVisible (*c);

        exportButton.setLabel ("Export...");
        exportButton.setTooltip ("Choose where to save, then render (Ctrl+E opens this dialog). The file name ends with the date and time");
        exportButton.onClick = [this] { chooseFileAndStart(); };
        cancelButton.setLabel ("Cancel");
        cancelButton.setFlat (true);
        cancelButton.onClick = [this] { if (job != nullptr) job->cancel = true; };
        revealButton.setLabel ("Show file");
        revealButton.setFlat (true);
        revealButton.onClick = [this] { if (lastFile.exists()) lastFile.revealToUser(); };
        editSongInfoButton.setTooltip ("Edit Song title, Author and credits before exporting");
        editSongInfoButton.onClick = [this] { openSongInfo(); };
        metadataDetailsButton.setTooltip ("Show per-file verified tags, comment-fallback credits and any mismatches");
        metadataDetailsButton.onClick = [this]
        {
            showMetadataDetails = ! showMetadataDetails;
            updateMetadataDetailsVisibility();
        };
        saveUnverifiedButton.setTooltip ("Export audio to a separate copy without overwriting any existing master");
        saveUnverifiedButton.onClick = [this] { saveUnverifiedCopy(); };

        metadataDetailsEditor.setMultiLine (true, true);
        metadataDetailsEditor.setReadOnly (true);
        metadataDetailsEditor.setScrollbarsShown (true);
        metadataDetailsEditor.setFont (monoFont (type::caption));
        metadataDetailsEditor.setColour (juce::TextEditor::backgroundColourId, colour::panel);
        metadataDetailsEditor.setColour (juce::TextEditor::textColourId, colour::textDim);
        metadataDetailsEditor.setColour (juce::TextEditor::outlineColourId, colour::line);

        for (auto* b : { &editSongInfoButton, &metadataDetailsButton, &saveUnverifiedButton })
        {
            b->setColour (juce::TextButton::buttonColourId, colour::control);
            b->setColour (juce::TextButton::textColourOffId, colour::text);
        }

        addAndMakeVisible (exportButton);
        addAndMakeVisible (editSongInfoButton);
        addChildComponent (cancelButton);
        addChildComponent (revealButton);
        addChildComponent (metadataDetailsButton);
        addChildComponent (saveUnverifiedButton);
        addChildComponent (metadataDetailsEditor);
        addChildComponent (progressBar);

        refreshEnabled();
        setSize (dialogWidth, reportTop + reportHeight + 2 * space::lg);
    }

    ExportDialog::~ExportDialog()
    {
        if (job != nullptr)
            job->cancel = true;   // the thread notices and stops; it owns its copy of everything
        saveChoices();
    }

    ExportFormat ExportDialog::format() const
    {
        switch (formatBox.getSelectedId())
        {
            case 2:  return ExportFormat::flac;
            case 3:  return ExportFormat::ogg;
            case 4:  return ExportFormat::mp3;
            case 5:  return ExportFormat::aiff;
            default: return ExportFormat::wav;
        }
    }

    const ReleaseTarget& ExportDialog::target() const
    {
        const auto& list = releaseTargets();
        return list[static_cast<size_t> (juce::jlimit (0, static_cast<int> (list.size()) - 1, targetBox.getSelectedId() - 1))];
    }

    void ExportDialog::refreshEnabled()
    {
        const auto f = format();
        const bool lossless = f == ExportFormat::wav || f == ExportFormat::flac || f == ExportFormat::aiff;
        depthBox.setEnabled (lossless);
        depthBox.setItemEnabled (32, f == ExportFormat::wav);
        if ((f == ExportFormat::flac || f == ExportFormat::aiff) && depthBox.getSelectedId() == 32)
            depthBox.setSelectedId (24, juce::dontSendNotification);
        ditherToggle.setEnabled (lossless && depthBox.getSelectedId() != 32);
        // MP3 holds at most 48 kHz: offer only the rates it can write, never resample silently.
        for (const int hz : { 88200, 96000 })
            rateBox.setItemEnabled (hz, f != ExportFormat::mp3);
        if (f == ExportFormat::mp3 && rateBox.getSelectedId() > 48000)
            rateBox.setSelectedId (48000, juce::dontSendNotification);
        const bool busy = job != nullptr;
        for (auto* c : std::initializer_list<juce::Component*> { &formatBox, &rateBox, &rangeBox, &tailBox, &normalizeBox, &targetBox, &stemsBox,
                                                                 &masterMixToggle })
            c->setEnabled (! busy);
        tailLengthBox.setEnabled (! busy && tailBox.getSelectedId() != 3);
        const bool stems = stemsBox.getSelectedId() > 1;
        namesEditor.setEnabled (! busy && stems);
        masterStemsToggle.setEnabled (! busy && stems);
        if (busy)
        {
            depthBox.setEnabled (false);
            ditherToggle.setEnabled (false);
        }
        exportButton.setVisible (! busy);
        editSongInfoButton.setEnabled (! busy);
        cancelButton.setVisible (busy);
        progressBar.setVisible (busy);
        revealButton.setVisible (! busy && lastFile.exists());
        metadataDetailsButton.setVisible (! busy && metadataDetailsEditor.getText().isNotEmpty());
        saveUnverifiedButton.setVisible (! busy && lastMetadataVerificationFailed && lastFailedTarget != juce::File());
    }

    ExportOptions ExportDialog::currentOptions() const
    {
        ExportOptions o;
        o.format = format();
        o.bitDepth = depthBox.getSelectedId() > 0 ? depthBox.getSelectedId() : 24;
        o.sampleRate = rateBox.getSelectedId() > 0 ? static_cast<double> (rateBox.getSelectedId()) : 48000.0;
        const auto& song = studio.project();
        if (rangeBox.getSelectedId() == 2 && song.loopEndBeat > song.loopStartBeat)
        {
            o.fromBeat = song.loopStartBeat;
            o.toBeat = song.loopEndBeat;
        }
        else if (rangeBox.getSelectedId() == 3 && selection)
        {
            o.fromBeat = selection->first;
            o.toBeat = selection->second;
        }
        o.tail = tailBox.getSelectedId() == 2 ? TailMode::wrap : tailBox.getSelectedId() == 3 ? TailMode::cut : TailMode::leave;
        o.tailSeconds = tailLengthBox.getSelectedId() > 0 ? static_cast<double> (tailLengthBox.getSelectedId()) : 2.0;
        o.dither = ditherToggle.getToggleState();
        o.normalize = normalizeBox.getSelectedId() == 2 ? Normalize::peak : normalizeBox.getSelectedId() == 3 ? Normalize::loudness : Normalize::off;
        o.targetLufs = target().lufs;
        o.ceilingDbtp = target().maxTruePeak;
        o.stems = stemsBox.getSelectedId() == 2 ? StemMode::tracks : stemsBox.getSelectedId() == 3 ? StemMode::buses : StemMode::none;
        o.stemNames = namesEditor.getText().toStdString();
        o.masterEffects = masterMixToggle.getToggleState();
        o.masterEffectsOnStems = masterStemsToggle.getToggleState();
        o.lameExecutable = lame;
        o.pluginPolicy = studio.offlinePluginLoadPolicy();
        return o;
    }

    void ExportDialog::saveChoices()
    {
        if (settings == nullptr)
            return;
        settings->setValue ("exportFormat", formatBox.getSelectedId());
        settings->setValue ("exportDepth", depthBox.getSelectedId());
        settings->setValue ("exportRateHz", rateBox.getSelectedId());
        settings->setValue ("exportStems", stemsBox.getSelectedId());
        settings->setValue ("exportTail", tailBox.getSelectedId());
        settings->setValue ("exportTailSeconds", tailLengthBox.getSelectedId());
        settings->setValue ("exportStemNames", namesEditor.getText());
        settings->setValue ("exportMasterFx", masterMixToggle.getToggleState() ? 1 : 0);
        settings->setValue ("exportMasterFxStems", masterStemsToggle.getToggleState() ? 1 : 0);
        settings->setValue ("exportNormalize", normalizeBox.getSelectedId());
        settings->setValue ("exportTarget", targetBox.getSelectedId());
        settings->setValue ("exportDither", ditherToggle.getToggleState() ? 1 : 0);
        settings->saveIfNeeded();
    }

    void ExportDialog::chooseFileAndStart()
    {
        saveChoices();
        auto launchChooser = [safe = juce::Component::SafePointer<ExportDialog> (this)]
        {
            if (safe == nullptr)
                return;
            const auto ext = juce::String (extensionFor (safe->format()));
            const auto folder = safe->studio.userLibraryFolder().getChildFile ("Exports");
            folder.createDirectory();
            safe->chooser = std::make_unique<juce::FileChooser> ("Export audio",
                stampedExportFile (folder, withoutExportStamp (juce::File::createLegalFileName (safe->studio.songTitle())), ext, juce::Time::getCurrentTime()), "*" + ext);
            safe->chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                        [safe, ext] (const juce::FileChooser& fc)
                                        {
                                            const auto file = fc.getResult();
                                            if (safe != nullptr && file != juce::File())
                                                safe->start (stampedExportChoice (file, ext, juce::Time::getCurrentTime()));
                                        });
        };

        const auto retired = studio.retiredEffectSlots();
        const auto skipped = studio.skippedThirdPartySlots();
        if (! retired.isEmpty() || ! skipped.isEmpty())
        {
            juce::String msg;
            if (! retired.isEmpty())
            {
                msg << "This song contains " << retired.size()
                    << " inactive legacy built-in effect slot(s):\n\n";
                for (int i = 0; i < std::min (6, retired.size()); ++i)
                    msg << "  - " << retired[i] << "\n";
                if (retired.size() > 6)
                    msg << "  - ... and " << (retired.size() - 6) << " more\n";
                if (! skipped.isEmpty())
                    msg << "\n";
            }
            if (! skipped.isEmpty())
            {
                msg << "This song has " << skipped.size()
                    << " third-party plugin slot(s) currently skipped or bypassed:\n\n";
                for (int i = 0; i < std::min (6, skipped.size()); ++i)
                    msg << "  - " << skipped[i] << "\n";
                if (skipped.size() > 6)
                    msg << "  - ... and " << (skipped.size() - 6) << " more\n";
            }
            msg << "\nExporting now will render those slots dry and audio may differ (their saved settings stay intact in the song). Export anyway?";
            const juce::String title = ! retired.isEmpty()
                                           ? (! skipped.isEmpty() ? "Inactive legacy effects and skipped plugins"
                                                                  : "Inactive legacy built-in effects")
                                           : "Skipped third-party plugins";
            juce::AlertWindow::showAsync (juce::MessageBoxOptions::makeOptionsOkCancel (
                                              juce::MessageBoxIconType::WarningIcon,
                                              title, msg, "Export anyway", "Cancel", this),
                                          [launchChooser] (int r) { if (r == 1) launchChooser(); });
            return;
        }
        launchChooser();
    }

    void ExportDialog::openSongInfo()
    {
        SongInfoDialog::show (studio, settings, SongInfoDialog::Mode::edit);
        repaint();
    }

    void ExportDialog::updateMetadataDetailsVisibility()
    {
        metadataDetailsButton.setButtonText (showMetadataDetails ? "Hide details" : "Metadata details");
        metadataDetailsEditor.setVisible (showMetadataDetails && metadataDetailsEditor.getText().isNotEmpty());
        const int extra = metadataDetailsEditor.isVisible() ? (detailsHeight + space::sm) : 0;
        setSize (dialogWidth, reportTop + reportHeight + extra + 2 * space::lg);
        if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
            w->setContentComponentSize (getWidth(), getHeight());
        resized();
        repaint();
    }

    void ExportDialog::saveUnverifiedCopy()
    {
        if (lastFailedTarget == juce::File())
            return;
        const auto ext = juce::String (extensionFor (format()));
        const auto name = withoutExportStamp (lastFailedTarget.getFileNameWithoutExtension()) + " (unverified)";
        start (stampedExportFile (lastFailedTarget.getParentDirectory(), name, ext, juce::Time::getCurrentTime()), true);
    }

    void ExportDialog::start (const juce::File& file, bool allowUnverifiedWrite)
    {
        if (job != nullptr)
            return;
        studio.player().capturePluginStates (studio.project());   // the copy plays plugins as they sound now
        job = std::make_shared<Job>();
        job->target = file;
        job->options = currentOptions();
        job->options.allowUnverifiedWrite = allowUnverifiedWrite;
        job->song = studio.project();
        reportLines.clear();
        findings.clear();
        lastMetadataVerificationFailed = false;
        showMetadataDetails = false;
        metadataDetailsEditor.clear();
        metadataDetailsEditor.setVisible (false);
        progressValue = 0.0;
        refreshEnabled();
        setSize (dialogWidth, reportTop + reportHeight + 2 * space::lg);
        if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
            w->setContentComponentSize (getWidth(), getHeight());
        resized();
        repaint();

        auto work = job;
        work->renderGuard = studio.beginExternalRenderJob();
        juce::Thread::launch ([work]
        {
            work->result = exportSong (work->song, work->target, work->options, [work] (float p)
            {
                work->progress = p;
                return ! work->cancel.load();
            });
            work->renderGuard.release();
            work->done = true;
        });
        startTimerHz (20);
    }

    void ExportDialog::timerCallback()
    {
        if (job == nullptr)
        {
            stopTimer();
            return;
        }
        progressValue = static_cast<double> (job->progress.load());
        if (! job->done.load())
            return;

        stopTimer();
        const auto finished = job;
        job.reset();
        lastOk = finished->result.result.ok();
        lastMetadataVerificationFailed = finished->result.metadataVerificationFailed;
        if (lastMetadataVerificationFailed)
            lastFailedTarget = finished->target;
        reportLines.clear();
        findings.clear();

        // Build per-file verified metadata details from actual bytes read back from each file.
        juce::String detailsText;
        for (const auto& rep : finished->result.metadataReports)
            detailsText << juce::String::fromUTF8 (rep.detailedText().c_str());
        metadataDetailsEditor.setText (detailsText.trimEnd(), false);

        if (lastOk)
        {
            const auto& r = finished->result.report;
            lastFile = finished->result.files.front();
            auto db = [] (float v) { return juce::String (v, 1); };
            reportLines.add (lastFile.getFileName() + (finished->result.files.size() > 1
                                ? "  and " + juce::String (static_cast<int> (finished->result.files.size()) - 1) + " stems" : juce::String()));
            reportLines.add ("Length " + juce::String (r.seconds, 1) + " s");
            reportLines.add ("Loudness " + db (r.integratedLufs) + " LUFS integrated, " + db (r.maxShortTermLufs) + " LUFS short-term max");
            reportLines.add ("Loudness range " + db (r.loudnessRange) + " LU");
            reportLines.add ("Peaks " + db (r.truePeakDbtp) + " dBTP true, " + db (r.samplePeakDbfs) + " dBFS sample");
            if (std::abs (r.gainDb) > 0.05f)
                reportLines.add ("Normalizing gain " + juce::String (r.gainDb > 0 ? "+" : "") + db (r.gainDb) + " dB");

            // Truthful metadata status read back from the actual exported file(s), never guessed from project state.
            const auto overall = finished->result.overallMetadataStatus();
            juce::String metaLine;
            switch (overall)
            {
                case MetadataVerificationStatus::verified:
                    metaLine = "Metadata verified";
                    break;
                case MetadataVerificationStatus::verifiedWithCommentFallback:
                    metaLine = "Some credits stored in Comments";
                    break;
                case MetadataVerificationStatus::incomplete:
                    metaLine = "Metadata incomplete (click Metadata details)";
                    break;
                case MetadataVerificationStatus::unverified:
                    metaLine = "Metadata unverified (click Metadata details)";
                    break;
                case MetadataVerificationStatus::noSongInfo:
                    metaLine = "No Song Info supplied (click Edit Song Info...)";
                    break;
            }
            if (finished->result.metadataReports.size() > 1 && overall != MetadataVerificationStatus::noSongInfo)
                metaLine << " (" << static_cast<int> (finished->result.metadataReports.size()) << " files checked)";
            reportLines.add (metaLine);

            for (const auto& f : releaseCheck (r, target()))
                findings.add (juce::String::fromUTF8 (f.c_str()));
            studio.setMessage ("Exported " + lastFile.getFileName() + ", " + db (r.integratedLufs) + " LUFS, "
                               + db (r.truePeakDbtp) + juce::String::fromUTF8 (" dBTP \xc2\xb7 ") + metaLine);
        }
        else
        {
            if (! finished->result.metadataReports.empty())
            {
                const auto& rep = finished->result.metadataReports.back();
                reportLines.add (juce::String::fromUTF8 (rep.summaryText().c_str()) + ": " + rep.file.getFileName());
            }
            findings.add (juce::String::fromUTF8 (finished->result.result.message().c_str()));
        }
        refreshEnabled();
        resized();
        repaint();
    }

    void ExportDialog::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        auto area = getLocalBounds().withTrimmedTop (space::lg + reportTop).reduced (space::lg, 0).withTrimmedBottom (space::lg);

        g.setColour (colour::raised);
        g.fillRoundedRectangle (area.toFloat(), 6.0f);
        auto inner = area.reduced (space::md);

        g.setFont (font (type::label, Weight::semibold));
        g.setColour (colour::textDim);
        g.drawText ("RELEASE CHECK", inner.removeFromTop (18), juce::Justification::centredLeft);
        inner.removeFromTop (space::xs);

        if (reportLines.isEmpty() && findings.isEmpty())
        {
            g.setFont (font (type::body));
            g.setColour (colour::textFaint);
            const auto& info = studio.project().info;
            const bool missingCore = model::cleanSongText (info[model::SongField::title]).empty()
                                  || model::cleanSongText (info[model::SongField::author]).empty();
            const juce::String prompt = job != nullptr
                ? juce::String ("Rendering and verifying exported metadata...")
                : missingCore
                    ? juce::String ("Song title or Author is empty. Click Edit Song Info... before exporting so your credits travel with the finished audio.")
                    : juce::String ("After exporting, loudness, peaks, clipping and embedded Song Info tags are verified from the exported files here.");
            g.drawFittedText (prompt, inner, juce::Justification::topLeft, 3);
            return;
        }

        g.setFont (monoFont (type::label));
        g.setColour (colour::text);
        for (const auto& line : reportLines)
            g.drawText (line, inner.removeFromTop (18), juce::Justification::centredLeft, true);
        inner.removeFromTop (space::sm);

        g.setFont (font (type::body));
        for (const auto& f : findings)
        {
            const bool good = lastOk && f.startsWith ("Ready");
            auto row = inner.removeFromTop (36);
            g.setColour (good ? colour::success : lastOk ? colour::warning : colour::danger);
            g.fillEllipse (static_cast<float> (row.getX()) + 1.0f, static_cast<float> (row.getY()) + 6.0f, 7.0f, 7.0f);
            g.setColour (colour::text);
            g.drawFittedText (f, row.withTrimmedLeft (16), juce::Justification::topLeft, 2);
        }
    }

    void ExportDialog::resized()
    {
        auto area = getLocalBounds().reduced (space::lg);
        auto form = area.removeFromTop (formHeight);
        auto row = [&form] { auto r = form.removeFromTop (rowHeight); form.removeFromTop (space::sm); return r; };

        auto place = [&] (juce::Label& l, juce::ComboBox& b)
        {
            auto r = row();
            l.setBounds (r.removeFromLeft (labelWidth));
            b.setBounds (r);
        };
        place (formatLabel, formatBox);
        place (depthLabel, depthBox);
        place (rateLabel, rateBox);
        place (rangeLabel, rangeBox);
        {
            auto r = row();
            tailLabel.setBounds (r.removeFromLeft (labelWidth));
            tailLengthBox.setBounds (r.removeFromRight (88));
            r.removeFromRight (space::sm);
            tailBox.setBounds (r);
        }
        place (normalizeLabel, normalizeBox);
        place (targetLabel, targetBox);
        place (stemsLabel, stemsBox);
        {
            auto r = row();
            namesLabel.setBounds (r.removeFromLeft (labelWidth));
            namesEditor.setBounds (r);
        }
        for (auto* t : { &ditherToggle, &masterMixToggle, &masterStemsToggle })
        {
            t->setBounds (form.removeFromTop (rowHeight).withTrimmedLeft (labelWidth));
            form.removeFromTop (space::xs);
        }

        // Buttons in their own row under the form.
        auto buttons = getLocalBounds().reduced (space::lg).withTrimmedTop (formHeight + space::lg).removeFromTop (rowHeight);
        editSongInfoButton.setBounds (buttons.removeFromLeft (118));
        buttons.removeFromLeft (space::xs);
        exportButton.setBounds (buttons.removeFromRight (110));
        cancelButton.setBounds (exportButton.getBounds());
        revealButton.setBounds (buttons.removeFromRight (96 + space::xs).withTrimmedRight (space::xs));
        if (saveUnverifiedButton.isVisible())
            saveUnverifiedButton.setBounds (buttons.removeFromRight (152 + space::xs).withTrimmedRight (space::xs));
        else if (metadataDetailsButton.isVisible())
            metadataDetailsButton.setBounds (buttons.removeFromRight (118 + space::xs).withTrimmedRight (space::xs));
        progressBar.setBounds (buttons.removeFromRight (140).withTrimmedRight (space::xs).reduced (0, 6));

        if (metadataDetailsEditor.isVisible())
        {
            auto detailArea = getLocalBounds().reduced (space::lg).removeFromBottom (detailsHeight);
            metadataDetailsEditor.setBounds (detailArea);
        }
    }
}
