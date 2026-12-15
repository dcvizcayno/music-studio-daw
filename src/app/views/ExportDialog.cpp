#include "ExportDialog.h"

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int rowHeight = 28;
        constexpr int labelWidth = 120;
        constexpr int dialogWidth = 520;
        constexpr int formHeight = 9 * (rowHeight + space::sm) + 3 * (rowHeight + space::xs);
        constexpr int reportHeight = 240;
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
        formatBox.setSelectedId (juce::jlimit (1, 4, get ("exportFormat", 1)), juce::dontSendNotification);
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
        exportButton.setTooltip ("Choose where to save, then render (Ctrl+E opens this dialog)");
        exportButton.onClick = [this] { chooseFileAndStart(); };
        cancelButton.setLabel ("Cancel");
        cancelButton.setFlat (true);
        cancelButton.onClick = [this] { if (job != nullptr) job->cancel = true; };
        revealButton.setLabel ("Show file");
        revealButton.setFlat (true);
        revealButton.onClick = [this] { if (lastFile.exists()) lastFile.revealToUser(); };
        addAndMakeVisible (exportButton);
        addChildComponent (cancelButton);
        addChildComponent (revealButton);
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
        const bool lossless = f == ExportFormat::wav || f == ExportFormat::flac;
        depthBox.setEnabled (lossless);
        depthBox.setItemEnabled (32, f == ExportFormat::wav);
        if (f == ExportFormat::flac && depthBox.getSelectedId() == 32)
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
        cancelButton.setVisible (busy);
        progressBar.setVisible (busy);
        revealButton.setVisible (! busy && lastFile.exists());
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
            safe->chooser = std::make_unique<juce::FileChooser> ("Export audio", folder.getChildFile (juce::File::createLegalFileName (safe->studio.songTitle()) + ext), "*" + ext);
            safe->chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                        [safe, ext] (const juce::FileChooser& fc)
                                        {
                                            const auto file = fc.getResult();
                                            if (safe != nullptr && file != juce::File())
                                                safe->start (file.withFileExtension (ext));
                                        });
        };

        if (const auto skipped = studio.skippedThirdPartySlots(); ! skipped.isEmpty())
        {
            juce::String msg = "This song has " + juce::String (skipped.size())
                               + " third-party plugin slot(s) currently skipped or bypassed:\n\n";
            for (int i = 0; i < std::min (6, skipped.size()); ++i)
                msg << "  - " << skipped[i] << "\n";
            if (skipped.size() > 6)
                msg << "  - ... and " << (skipped.size() - 6) << " more\n";
            msg << "\nExporting now will render those slots dry (their saved settings stay intact in the song). Export anyway?";
            juce::AlertWindow::showAsync (juce::MessageBoxOptions::makeOptionsOkCancel (
                                              juce::MessageBoxIconType::WarningIcon,
                                              "Skipped third-party plugins", msg, "Export anyway", "Cancel", this),
                                          [launchChooser] (int r) { if (r == 1) launchChooser(); });
            return;
        }
        launchChooser();
    }

    void ExportDialog::start (const juce::File& file)
    {
        if (job != nullptr)
            return;
        studio.player().capturePluginStates (studio.project());   // the copy plays plugins as they sound now
        job = std::make_shared<Job>();
        job->target = file;
        job->options = currentOptions();
        job->song = studio.project();
        reportLines.clear();
        findings.clear();
        progressValue = 0.0;
        refreshEnabled();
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
        reportLines.clear();
        findings.clear();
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
            const auto& info = finished->song.info;
            reportLines.add (info.empty() ? juce::String ("No song info to tag the file with (File > Song info)")
                           : model::isSongInfoComplete (info) ? juce::String ("Tagged with the song info")
                                                              : juce::String ("Tagged with the song info so far (File > Song info to finish it)"));
            for (const auto& f : releaseCheck (r, target()))
                findings.add (juce::String::fromUTF8 (f.c_str()));
            studio.setMessage ("Exported " + lastFile.getFileName() + ", " + db (r.integratedLufs) + " LUFS, " + db (r.truePeakDbtp) + " dBTP");
        }
        else
        {
            findings.add (juce::String::fromUTF8 (finished->result.result.message().c_str()));
        }
        refreshEnabled();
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
            g.drawFittedText (job != nullptr ? juce::String ("Rendering...")
                                             : juce::String ("After exporting, the loudness, peaks and clipping are checked against the release target here."),
                              inner, juce::Justification::topLeft, 3);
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

        // Buttons in their own row under the form, right-aligned.
        auto buttons = getLocalBounds().reduced (space::lg).withTrimmedTop (formHeight + space::lg).removeFromTop (rowHeight);
        exportButton.setBounds (buttons.removeFromRight (120));
        cancelButton.setBounds (exportButton.getBounds());
        revealButton.setBounds (buttons.removeFromRight (120 + space::sm).withTrimmedRight (space::sm));
        progressBar.setBounds (buttons.removeFromRight (160).withTrimmedRight (space::sm).reduced (0, 6));
    }
}
