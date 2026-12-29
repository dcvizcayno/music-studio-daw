#include "DawProjectExportDialog.h"

namespace ms::app
{
    using namespace ui;

    void DawProjectExportDialog::show (Studio& studio, const juce::File& target, bool renderFallbacks,
                                       std::function<void (const Outcome&)> onFinished)
    {
        auto* content = new DawProjectExportDialog (studio, target, std::move (onFinished));
        juce::DialogWindow::LaunchOptions options;
        options.content.setOwned (content);
        options.dialogTitle = "Export DAWproject";
        options.dialogBackgroundColour = colour::panel;
        options.useNativeTitleBar = true;
        options.resizable = false;
        options.escapeKeyTriggersCloseButton = true;
        launchDialogOnActiveMonitor (options);
        content->start (renderFallbacks);
    }

    DawProjectExportDialog::DawProjectExportDialog (Studio& s, const juce::File& file, std::function<void (const Outcome&)> onFinished)
        : studio (s), target (file), finished (std::move (onFinished))
    {
        setOpaque (true);
        fileLabel.setText (target.getFileName(), juce::dontSendNotification);
        fileLabel.setFont (font (type::body, Weight::semibold));
        fileLabel.setTooltip (target.getFullPathName());
        stageLabel.setFont (font (type::label));
        percentLabel.setFont (monoFont (type::body));
        percentLabel.setJustificationType (juce::Justification::centredRight);
        noteLabel.setText ("Cancel stops the export and leaves no file behind.", juce::dontSendNotification);
        noteLabel.setFont (font (type::caption));
        for (auto* l : { &fileLabel, &stageLabel, &percentLabel, &noteLabel })
        {
            l->setBorderSize ({});
            l->setMinimumHorizontalScale (1.0f);
            addAndMakeVisible (*l);
        }

        bar.setPercentageDisplay (false);   // the number is beside the bar
        bar.setTitle ("Export progress");
        addAndMakeVisible (bar);

        cancelButton.onClick = [this] { cancel(); };
        addAndMakeVisible (cancelButton);

        lookAndFeelChanged();
        showProgress (0.0f, "Starting");
        setSize (width, height);
    }

    DawProjectExportDialog::~DawProjectExportDialog()
    {
        if (job != nullptr)   // closed while working: the thread notices, stops and owns all it uses
        {
            job->cancel = true;
            studio.setMessage ("DAWproject export cancelled. No file was written.");
        }
    }

    void DawProjectExportDialog::lookAndFeelChanged()
    {
        fileLabel.setColour (juce::Label::textColourId, colour::text);
        percentLabel.setColour (juce::Label::textColourId, colour::text);
        stageLabel.setColour (juce::Label::textColourId, colour::textDim);
        noteLabel.setColour (juce::Label::textColourId, colour::textDim);
        bar.setColour (juce::ProgressBar::backgroundColourId, colour::control);
        bar.setColour (juce::ProgressBar::foregroundColourId, colour::accent);
    }

    void DawProjectExportDialog::start (bool renderFallbacks)
    {
        if (job != nullptr)
            return;
        studio.player().capturePluginStates (studio.project());   // the copy plays plugins as they sound now
        job = std::make_shared<Job>();
        job->song = studio.project();
        job->outcome.file = target;
        job->options.renderUnsupportedFallbacks = renderFallbacks;
        job->options.pluginPolicy = studio.offlinePluginLoadPolicy();
        job->options.cancel = &job->cancel;
        job->options.progress = [j = job.get()] (float p, const juce::String& stage)
        {
            j->progress = p;
            const juce::ScopedLock lock (j->stageLock);
            j->stage = stage;
        };
        job->renderGuard = studio.beginExternalRenderJob();

        juce::Thread::launch ([work = job]
        {
            work->outcome.result = dawproject::exportDawProject (work->song, work->outcome.file, work->outcome.report, work->options);
            work->renderGuard.release();
            work->done = true;
        });
        startTimerHz (20);
    }

    void DawProjectExportDialog::cancel()
    {
        if (job == nullptr)
            return;
        job->cancel = true;
        cancelButton.setEnabled (false);
        stageLabel.setText ("Cancelling", juce::dontSendNotification);
    }

    void DawProjectExportDialog::showProgress (float progress, const juce::String& stage)
    {
        barValue = static_cast<double> (progress);
        percentLabel.setText (juce::String (static_cast<int> (progress * 100.0f)) + "%", juce::dontSendNotification);
        if (cancelButton.isEnabled())
            stageLabel.setText (stage, juce::dontSendNotification);
    }

    void DawProjectExportDialog::timerCallback()
    {
        if (job == nullptr)
            return;
        juce::String stage;
        {
            const juce::ScopedLock lock (job->stageLock);
            stage = job->stage;
        }
        showProgress (job->progress.load(), stage);
        if (! job->done.load())
            return;

        stopTimer();
        const auto work = std::exchange (job, nullptr);
        const auto callback = finished;
        if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
            window->exitModalState (0);   // deletes this window later, on the message loop
        if (callback)
            callback (work->outcome);
    }

    void DawProjectExportDialog::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        const auto tile = juce::Rectangle<int> (space::lg, space::lg, 40, 40).toFloat();
        g.setColour (colour::raised);
        g.fillRoundedRectangle (tile, 6.0f);
        const auto icon = icons::exportAudio();
        g.setColour (colour::accent);
        g.fillPath (icon, icon.getTransformToScaleToFit (tile.reduced (10.0f), true));
    }

    void DawProjectExportDialog::resized()
    {
        auto area = getLocalBounds().reduced (space::lg);
        auto top = area.removeFromTop (40).withTrimmedLeft (40 + space::md);
        fileLabel.setBounds (top.removeFromTop (20));
        stageLabel.setBounds (top);

        area.removeFromTop (space::md);
        auto row = area.removeFromTop (20);
        percentLabel.setBounds (row.removeFromRight (48));
        bar.setBounds (row.withTrimmedRight (space::sm).withSizeKeepingCentre (row.getWidth() - space::sm, 8));

        auto footer = area.removeFromBottom (32);
        cancelButton.setBounds (footer.removeFromRight (96));
        noteLabel.setBounds (footer.withTrimmedRight (space::sm));
    }
}
