#include "ExportDialog.h"

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int rowHeight = 28;
        constexpr int labelWidth = 120;
        constexpr int dialogWidth = 520;
        constexpr int formHeight = 6 * (rowHeight + space::sm) + 2 * (rowHeight + space::xs);
        constexpr int reportHeight = 220;
        constexpr int reportTop = formHeight + rowHeight + 2 * space::lg;   // below the form and the button row

        const double sampleRates[] { 44100.0, 48000.0, 96000.0 };

        void setUpLabel (juce::Label& l, const juce::String& text)
        {
            l.setText (text, juce::dontSendNotification);
            l.setFont (font (type::label, Weight::medium));
            l.setColour (juce::Label::textColourId, colour::textDim);
        }
    }

    void ExportDialog::show (Studio& studio, juce::PropertiesFile* settings)
    {
        juce::DialogWindow::LaunchOptions options;
        options.content.setOwned (new ExportDialog (studio, settings));
        options.dialogTitle = "Export";
        options.dialogBackgroundColour = colour::panel;
        options.useNativeTitleBar = true;
        options.resizable = false;
        options.escapeKeyTriggersCloseButton = true;
        options.launchAsync();
    }

    ExportDialog::ExportDialog (Studio& s, juce::PropertiesFile* props) : studio (s), settings (props), lame (findLame())
    {
        setUpLabel (formatLabel, "Format");
        setUpLabel (depthLabel, "Bit depth");
        setUpLabel (rateLabel, "Sample rate");
        setUpLabel (rangeLabel, "Range");
        setUpLabel (normalizeLabel, "Normalize");
        setUpLabel (targetLabel, "Release target");

        formatBox.addItem ("WAV (lossless)", 1);
        formatBox.addItem ("FLAC (lossless, smaller)", 2);
        formatBox.addItem ("OGG Vorbis (256 kbps)", 3);
        formatBox.addItem (lame.existsAsFile() ? juce::String ("MP3 (320 kbps, LAME)") : juce::String ("MP3 (install LAME to enable)"), 4);
        formatBox.setItemEnabled (4, lame.existsAsFile());

        depthBox.addItem ("16-bit", 16);
        depthBox.addItem ("24-bit", 24);
        depthBox.addItem ("32-bit float", 32);

        rateBox.addItem ("44.1 kHz", 1);
        rateBox.addItem ("48 kHz", 2);
        rateBox.addItem ("96 kHz", 3);

        const auto& song = studio.project();
        const bool hasLoop = song.loopEndBeat > song.loopStartBeat;
        rangeBox.addItem ("Whole song", 1);
        rangeBox.addItem ("Loop range only", 2);
        rangeBox.setItemEnabled (2, hasLoop);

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
        rateBox.setSelectedId (juce::jlimit (1, 3, get ("exportRate", 2)), juce::dontSendNotification);
        rangeBox.setSelectedId (hasLoop && song.loopEnabled ? 2 : 1, juce::dontSendNotification);
        normalizeBox.setSelectedId (juce::jlimit (1, 3, get ("exportNormalize", 1)), juce::dontSendNotification);
        targetBox.setSelectedId (juce::jlimit (1, id, get ("exportTarget", 1)), juce::dontSendNotification);
        ditherToggle.setToggleState (get ("exportDither", 1) != 0, juce::dontSendNotification);
        stemsToggle.setToggleState (false, juce::dontSendNotification);

        for (auto* box : { &formatBox, &depthBox, &rateBox, &rangeBox, &normalizeBox, &targetBox })
            box->onChange = [this] { refreshEnabled(); };
        for (auto* l : { &formatLabel, &depthLabel, &rateLabel, &rangeLabel, &normalizeLabel, &targetLabel })
            addAndMakeVisible (*l);
        for (auto* c : std::initializer_list<juce::Component*> { &formatBox, &depthBox, &rateBox, &rangeBox, &normalizeBox, &targetBox,
                                                                 &ditherToggle, &stemsToggle })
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
        const bool busy = job != nullptr;
        for (auto* c : std::initializer_list<juce::Component*> { &formatBox, &rateBox, &rangeBox, &normalizeBox, &targetBox, &stemsToggle })
            c->setEnabled (! busy);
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
        o.sampleRate = sampleRates[juce::jlimit (0, 2, rateBox.getSelectedId() - 1)];
        const auto& song = studio.project();
        if (rangeBox.getSelectedId() == 2 && song.loopEndBeat > song.loopStartBeat)
        {
            o.fromBeat = song.loopStartBeat;
            o.toBeat = song.loopEndBeat;
        }
        o.dither = ditherToggle.getToggleState();
        o.normalize = normalizeBox.getSelectedId() == 2 ? Normalize::peak : normalizeBox.getSelectedId() == 3 ? Normalize::loudness : Normalize::off;
        o.targetLufs = target().lufs;
        o.ceilingDbtp = target().maxTruePeak;
        o.stems = stemsToggle.getToggleState();
        o.lameExecutable = lame;
        return o;
    }

    void ExportDialog::saveChoices()
    {
        if (settings == nullptr)
            return;
        settings->setValue ("exportFormat", formatBox.getSelectedId());
        settings->setValue ("exportDepth", depthBox.getSelectedId());
        settings->setValue ("exportRate", rateBox.getSelectedId());
        settings->setValue ("exportNormalize", normalizeBox.getSelectedId());
        settings->setValue ("exportTarget", targetBox.getSelectedId());
        settings->setValue ("exportDither", ditherToggle.getToggleState() ? 1 : 0);
        settings->saveIfNeeded();
    }

    void ExportDialog::chooseFileAndStart()
    {
        saveChoices();
        const auto ext = juce::String (extensionFor (format()));
        const auto folder = studio.userLibraryFolder().getChildFile ("Exports");
        folder.createDirectory();
        chooser = std::make_unique<juce::FileChooser> ("Export audio", folder.getChildFile (studio.songTitle() + ext), "*" + ext);
        juce::Component::SafePointer<ExportDialog> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safe, ext] (const juce::FileChooser& fc)
                              {
                                  const auto file = fc.getResult();
                                  if (safe != nullptr && file != juce::File())
                                      safe->start (file.withFileExtension (ext));
                              });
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
        juce::Thread::launch ([work]
        {
            work->result = exportSong (work->song, work->target, work->options, [work] (float p)
            {
                work->progress = p;
                return ! work->cancel.load();
            });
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
            reportLines.add ("Peaks " + db (r.truePeakDbtp) + " dBTP true, " + db (r.samplePeakDbfs) + " dBFS sample");
            if (std::abs (r.gainDb) > 0.05f)
                reportLines.add ("Normalizing gain " + juce::String (r.gainDb > 0 ? "+" : "") + db (r.gainDb) + " dB");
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
        place (normalizeLabel, normalizeBox);
        place (targetLabel, targetBox);
        ditherToggle.setBounds (form.removeFromTop (rowHeight).withTrimmedLeft (labelWidth));
        form.removeFromTop (space::xs);
        stemsToggle.setBounds (form.removeFromTop (rowHeight).withTrimmedLeft (labelWidth));

        // Buttons in their own row under the form, right-aligned.
        auto buttons = getLocalBounds().reduced (space::lg).withTrimmedTop (formHeight + space::lg).removeFromTop (rowHeight);
        exportButton.setBounds (buttons.removeFromRight (120));
        cancelButton.setBounds (exportButton.getBounds());
        revealButton.setBounds (buttons.removeFromRight (120 + space::sm).withTrimmedRight (space::sm));
        progressBar.setBounds (buttons.removeFromRight (160).withTrimmedRight (space::sm).reduced (0, 6));
    }
}
