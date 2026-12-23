#include "MasterView.h"

#include "../Export.h"
#include "../GuideLibrary.h"
#include "../MasterAnalysis.h"

#include <ms/model/Guides.h>

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace mm = model::mastering;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int toolbarHeight = 28;
        constexpr int railHeight = 52;
        constexpr const char* guideId = "mastering";

        juce::String db1 (float v) { return juce::String (v, 1); }

        const model::guides::Guide* masteringGuide() { return guides::find (guideId); }

        juce::Colour statusColour (mm::Status s)
        {
            switch (s)
            {
                case mm::Status::ok:   return colour::success;
                case mm::Status::warn: return colour::warning;
                case mm::Status::fail: return colour::danger;
                default:               return colour::textFaint;
            }
        }

        const juce::Path& statusIcon (mm::Status s)
        {
            static const auto ok = icons::check(), alert = icons::alert(), manual = icons::listen(), none = icons::measure();
            switch (s)
            {
                case mm::Status::ok:     return ok;
                case mm::Status::warn:
                case mm::Status::fail:   return alert;
                case mm::Status::manual: return manual;
                default:                 return none;
            }
        }

        juce::Path stepIcon (const std::string& id)
        {
            if (id == "listen")  return icons::listen();
            if (id == "correct") return icons::correct();
            if (id == "control") return icons::control();
            if (id == "limit")   return icons::limit();
            if (id == "measure") return icons::measure();
            if (id == "verify")  return icons::verify();
            return icons::exportFile();
        }

        /** Captions under each step on the rail, written for this view (the guide holds the long text). */
        juce::String stepCaption (const std::string& id)
        {
            if (id == "listen")  return "level-matched reference";
            if (id == "correct") return "broad EQ, low end";
            if (id == "control") return "gentle glue";
            if (id == "limit")   return "ceiling and last slot";
            if (id == "measure") return "loudness, peaks";
            if (id == "verify")  return "mono, ending, systems";
            return "master and versions";
        }
    }

    // =================================================================================
    struct MasterView::Job
    {
        model::Project song;
        std::atomic<float> progress { 0.0f };
        std::atomic<bool> cancel { false }, done { false };
        bool exporting = false;
        bool matching = false;
        float target = -14.0f, ceiling = -1.0f;   ///< matching only
        mastering::Match match;
        mm::Measure measure;
        juce::String error;
        juce::StringArray lines;   ///< export results
        int generation = 0;
    };

    // =================================================================================
    /** The versions call-out: a toggle per version, then Export. */
    class MasterView::VersionsPanel final : public juce::Component
    {
    public:
        explicit VersionsPanel (MasterView& o) : owner (o)
        {
            for (const auto& v : mm::versions())
            {
                auto* t = toggles.add (new juce::ToggleButton (v.name));
                t->setTooltip (v.description);
                t->setToggleState (v.version == mm::Version::main, juce::dontSendNotification);
                t->onClick = [this] { refresh(); };
                addAndMakeVisible (t);
            }
            exportButton.setColour (juce::TextButton::buttonColourId, colour::accent);
            exportButton.setColour (juce::TextButton::textColourOffId, colour::onAccent);
            exportButton.onClick = [this] { start(); };
            addAndMakeVisible (exportButton);
            setSize (340, 64 + static_cast<int> (mm::versions().size()) * 40 + 48);
            refresh();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::raised);
            auto r = getLocalBounds().reduced (space::lg);
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText ("Export versions", r.removeFromTop (22), juce::Justification::centredLeft);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawText ("24-bit WAV at 48 kHz, one file each, checked against the target.", r.removeFromTop (18), juce::Justification::centredLeft);
            for (size_t i = 0; i < mm::versions().size(); ++i)
            {
                const auto row = toggles[static_cast<int> (i)]->getBounds().translated (28, 18).withHeight (16);
                g.setColour (colour::textFaint);
                g.drawText (mm::versions()[i].description, row, juce::Justification::centredLeft, true);
            }
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (space::lg);
            r.removeFromTop (48);
            for (auto* t : toggles)
                t->setBounds (r.removeFromTop (40).withHeight (20));
            r.removeFromTop (space::sm);
            exportButton.setBounds (r.removeFromTop (size::controlHeight).removeFromRight (120));
        }

    private:
        void refresh()
        {
            exportButton.setEnabled (std::any_of (toggles.begin(), toggles.end(), [] (auto* t) { return t->getToggleState(); }));
        }

        void start()
        {
            std::vector<mm::Version> chosen;
            for (size_t i = 0; i < mm::versions().size(); ++i)
                if (toggles[static_cast<int> (i)]->getToggleState())
                    chosen.push_back (mm::versions()[i].version);
            auto* view = &owner;
            const auto folder = owner.studio.userLibraryFolder().getChildFile ("Exports");
            folder.createDirectory();
            view->chooser = std::make_unique<juce::FileChooser> ("Export versions to a folder", folder);
            juce::Component::SafePointer<MasterView> safe (view);
            view->chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                        [safe, chosen] (const juce::FileChooser& fc)
                                        {
                                            const auto dir = fc.getResult();
                                            if (safe != nullptr && dir.isDirectory())
                                                safe->exportVersions (chosen, dir);
                                        });
            if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
                box->dismiss();
        }

        MasterView& owner;
        juce::OwnedArray<juce::ToggleButton> toggles;
        juce::TextButton exportButton { "Export..." };
    };

    // =================================================================================
    MasterView::MasterView (Studio& s)
        : studio (s),
          targetChoice ([]
          {
              std::vector<Segmented::Item> items;
              for (const auto& t : releaseTargets())
              {
                  const auto name = juce::String (t.name);
                  items.push_back ({ name.upToFirstOccurrenceOf (" (", false, false).upToFirstOccurrenceOf (" master", false, false)
                                         + " " + juce::String (juce::roundToInt (t.lufs)),
                                    {}, "Aim the checks at " + name + ", true peak under " + juce::String (t.maxTruePeak, 1) + " dBTP" });
              }
              return items;
          }()),
          liveCard (s),
          translatePanel (s),
          lastSongGeneration (s.songGeneration())
    {
        targetChoice.onChange = [this] (int)
        {
            liveCard.setTarget (targetLufs());
            repaint();
        };
        addAndMakeVisible (targetChoice);
        liveCard.setTarget (targetLufs());
        addAndMakeVisible (liveCard);

        referenceButton.setTooltip ("Pick a finished song you like the sound of, to compare with (it is never added to your song)");
        referenceButton.onClick = [this]
        {
            if (referenceAudio.getNumSamples() == 0)
            {
                chooseReference();
                return;
            }
            juce::PopupMenu m;
            m.addItem ("Choose another reference...", [this] { chooseReference(); });
            m.addItem ("Remove the reference", [this] { clearReference(); });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&referenceButton));
        };
        refToggle.setClickingTogglesState (true);
        refToggle.setLabel ("Ref");
        refToggle.setTooltip ("Plays the reference at the same loudness as your master, from where the playhead is");
        refToggle.onClick = [this] { playReference (refToggle.getToggleState()); };
        measureButton.setTooltip ("Renders the song through the master chain and measures it (playback is not touched)");
        measureButton.setColour (juce::TextButton::buttonColourId, colour::accent);
        measureButton.setColour (juce::TextButton::textColourOffId, colour::onAccent);
        measureButton.onClick = [this]
        {
            if (job != nullptr && ! job->exporting)
                job->cancel = true;
            else
                measure();
        };
        versionsButton.setTooltip ("Export the master, an instrumental, an a cappella and a mix for mastering in one go");
        versionsButton.onClick = [this] { showVersions(); };
        for (auto* b : std::initializer_list<juce::Component*> { &referenceButton, &refToggle, &measureButton, &versionsButton })
            addAndMakeVisible (b);
        refToggle.setEnabled (false);

        gainLabel.setText ("Gain", juce::dontSendNotification);
        gainLabel.setFont (font (type::label, Weight::medium));
        gainLabel.setColour (juce::Label::textColourId, colour::textDim);
        gainLabel.setBorderSize ({});
        gainBox.setTitle ("Master gain");
        gainBox.setSuffix (" dB");
        gainBox.setTooltip ("Master gain, live while you play: drag, scroll or click to type. Above 0 it pushes into the master's limiter, "
                            "so peaks stay under the ceiling; below 0 it turns the master down");
        gainBox.onGestureStart = [this] { if (mm::masterGainBlocked (studio.project()).empty()) studio.checkpoint(); };
        gainBox.onChange = [this] (double db) { setMasterGain (static_cast<float> (db)); };
        matchButton.setTooltip ("Sets Gain for you: measures the whole song, finds the gain that reaches the target and checks the result. One undo step");
        matchButton.onClick = [this] { matchTarget(); };
        for (auto* c : std::initializer_list<juce::Component*> { &gainLabel, &gainBox, &matchButton })
            addAndMakeVisible (c);
        syncGain();

        openTranslateButton.setTitle ("Open Mr Translate");
        openTranslateButton.setTooltip ("Open Mr Translate to audition your mix or reference on simulated playback devices (monitor only)");
        openTranslateButton.setColour (juce::TextButton::buttonColourId, colour::accent);
        openTranslateButton.setColour (juce::TextButton::textColourOffId, colour::onAccent);
        openTranslateButton.setWantsKeyboardFocus (true);
        openTranslateButton.onClick = [this]
        {
            if (studio.onOpenMrTranslate)
                studio.onOpenMrTranslate();
            else
                openMrTranslate();
        };
        addAndMakeVisible (openTranslateButton);

        translatePanel.onBackToVerify = [this] { closeMrTranslate(); };
        translatePanel.onLoadReference = [this] { chooseReference(); };
        translatePanel.onOpenHelp = [this] { if (onOpenStep) onOpenStep ("verify"); };
        addChildComponent (translatePanel);

        studio.addListener (this);
    }

    MasterView::~MasterView()
    {
        if (translateExpanded)
            translatePanel.exitWorkspace (false);
        studio.removeListener (this);
        if (job != nullptr)
            job->cancel = true;   // the worker owns its own copy of the job
        if (playingReference)
            studio.stopPreview();
    }

    void MasterView::openMrTranslate()
    {
        if (translateExpanded)
        {
            translatePanel.toFront (true);
            translatePanel.grabKeyboardFocus();
            return;
        }
        const bool wasLegacyRef = playingReference;
        if (playingReference)
            playReference (false);

        focusBeforeTranslate = juce::Component::getCurrentlyFocusedComponent();
        translateExpanded = true;
        checkRows.clear();
        hoverStep = -1;

        for (auto* c : std::initializer_list<juce::Component*> {
                 &targetChoice, &referenceButton, &refToggle, &measureButton, &versionsButton, &openTranslateButton, &liveCard, &gainLabel, &gainBox, &matchButton })
            c->setVisible (false);

        translatePanel.setVisible (true);
        translatePanel.enterWorkspace (wasLegacyRef);
        resized();
        translatePanel.toFront (true);
        translatePanel.grabKeyboardFocus();
        if (onTranslateExpandedChanged)
            onTranslateExpandedChanged (true);
        repaint();
    }

    void MasterView::closeMrTranslate()
    {
        if (! translateExpanded)
            return;
        translateExpanded = false;
        translatePanel.exitWorkspace (false);
        translatePanel.setVisible (false);

        for (auto* c : std::initializer_list<juce::Component*> {
                 &targetChoice, &referenceButton, &refToggle, &measureButton, &versionsButton, &openTranslateButton, &liveCard, &gainLabel, &gainBox, &matchButton })
            c->setVisible (true);

        if (onTranslateExpandedChanged)
            onTranslateExpandedChanged (false);
        resized();
        repaint();

        if (focusBeforeTranslate != nullptr && focusBeforeTranslate->isShowing() && focusBeforeTranslate->getWantsKeyboardFocus())
            focusBeforeTranslate->grabKeyboardFocus();
        else if (openTranslateButton.isShowing())
            openTranslateButton.grabKeyboardFocus();
        focusBeforeTranslate = nullptr;
    }

    void MasterView::visibilityChanged()
    {
        if (! isVisible() && translateExpanded)
            closeMrTranslate();
    }

    void MasterView::syncSharedReferenceToStudio()
    {
        if (referenceAudio.getNumSamples() <= 0 || referenceRate <= 0.0)
        {
            studio.clearMasterReference();
            translatePanel.syncReferenceAvailability();
            return;
        }
        auto sharedAudio = std::make_shared<juce::AudioBuffer<float>> (referenceAudio);
        const bool measured = master.valid && reference.valid;
        const float gainDb = measured ? mm::matchGainDb (master, reference) : -3.0f;
        studio.setMasterReference (juce::File(), referenceName, std::move (sharedAudio), referenceRate, gainDb, measured);
        translatePanel.syncReferenceAvailability();
    }

    float MasterView::targetLufs() const
    {
        const auto& t = releaseTargets();
        return t[static_cast<size_t> (juce::jlimit (0, static_cast<int> (t.size()) - 1, targetChoice.getSelected()))].lufs;
    }

    float MasterView::ceilingDbtp() const
    {
        const auto& t = releaseTargets();
        return t[static_cast<size_t> (juce::jlimit (0, static_cast<int> (t.size()) - 1, targetChoice.getSelected()))].maxTruePeak;
    }

    void MasterView::projectChanged()
    {
        const int gen = studio.songGeneration();
        if (gen != lastSongGeneration)
        {
            lastSongGeneration = gen;
            if (translateExpanded)
                closeMrTranslate();
        }
        if (master.valid)
            stale = true;
        editedDuringJob = true;
        syncGain();
        repaint();
    }

    // ---------------------------------------------------------------------------------
    void MasterView::measure()
    {
        if (job != nullptr)
            return;
        studio.player().capturePluginStates (studio.project());
        job = std::make_shared<Job>();
        job->song = studio.project();
        job->generation = ++generation;
        status = "Measuring...";
        measureButton.setButtonText ("Stop");
        auto work = job;
        juce::Thread::launch ([work]
        {
            work->error = mastering::measureSong (work->song, work->measure, &work->cancel,
                                                  [work] (float p) { work->progress = p; });
            work->done = true;
        });
        startTimerHz (15);
        repaint();
    }

    void MasterView::syncGain()
    {
        if (! gainBox.isEditing())
            gainBox.setValue (mm::masterGainDb (studio.project()));
    }

    void MasterView::setMasterGain (float db)
    {
        const auto effectsBefore = studio.project().mixer.empty() ? size_t {} : studio.project().mixer.front().effects.size();
        std::string why;
        if (! mm::setMasterGainDb (studio.project(), db, why))
        {
            status = juce::String::fromUTF8 (why.c_str());
            studio.setMessage (status);
            syncGain();
            repaint();
            return;
        }
        studio.changed();
        if (studio.project().mixer.front().effects.size() != effectsBefore)
            studio.setMessage ("Added a limiter to the master so the extra gain cannot clip");
        status = {};
        repaint();
    }

    void MasterView::matchTarget()
    {
        if (job != nullptr)
            return;
        playReference (false);
        studio.player().capturePluginStates (studio.project());
        job = std::make_shared<Job>();
        job->matching = true;
        job->song = studio.project();
        job->song.clearListeners();   // the worker edits this copy
        job->target = targetLufs();
        job->ceiling = ceilingDbtp();
        job->generation = ++generation;
        editedDuringJob = false;
        status = "Matching...";
        measureButton.setButtonText ("Stop");
        matchButton.setEnabled (false);
        gainBox.setEnabled (false);
        auto work = job;
        juce::Thread::launch ([work]
        {
            work->error = mastering::matchSong (work->song, work->target, work->ceiling, work->match, work->measure, &work->cancel,
                                                [work] (float p) { work->progress = p; });
            work->done = true;
        });
        startTimerHz (15);
        repaint();
    }

    void MasterView::finishMatch (const Job& done)
    {
        if (done.generation != generation)
            return;
        auto say = [this] (const juce::String& text)
        {
            status = text;
            studio.setMessage (text);
            repaint();
        };
        if (done.error.isNotEmpty())
            return say (done.error);

        // The job worked on a copy: do the same to the song, which may have moved on meanwhile.
        const bool edited = editedDuringJob;
        auto next = studio.project();
        next.clearListeners();
        std::string why;
        if (! mm::prepareLimiter (next, done.ceiling, why) || ! mm::setMasterGainDb (next, done.match.gainDb, why))
            return say (juce::String::fromUTF8 (why.c_str()));
        if (! (next.mixer == studio.project().mixer))
        {
            studio.checkpoint();
            (void) mm::prepareLimiter (studio.project(), done.ceiling, why);
            (void) mm::setMasterGainDb (studio.project(), done.match.gainDb, why);
            studio.changed();
        }
        studio.player().resetLoudness();   // the live reading starts over at the new level
        finishMeasure (done.measure, {}, done.generation);
        stale = edited;

        const auto off = done.measure.integratedLufs - done.target;
        const auto& m = done.match;
        const auto gain = juce::String (m.gainDb > 0.0f ? "+" : "") + db1 (m.gainDb) + " dB";
        if (std::abs (off) > 0.5f)
            return say ("Closest possible is " + db1 (done.measure.integratedLufs) + " LUFS at gain " + gain
                        + (off < 0.0f ? ": the limiter cannot give more. Raise the mix or pick a quieter target." : "."));
        say ("Matched: " + db1 (m.startLufs) + " to " + db1 (done.measure.integratedLufs) + " LUFS, gain " + gain
             + (m.lostToLimiting > 2.0f ? ". The limiter works hard here; if it loses punch, lower Gain." : "."));
    }

    void MasterView::waitForMeasure()
    {
        while (job != nullptr)
        {
            if (job->done.load())
                timerCallback();
            else
                juce::Thread::sleep (20);
        }
    }

    void MasterView::timerCallback()
    {
        if (job == nullptr)
        {
            stopTimer();
            return;
        }
        if (! job->done.load())
        {
            status = (job->exporting ? "Exporting... " : job->matching ? "Matching... " : "Measuring... ") + juce::String (juce::roundToInt (job->progress.load() * 100.0f)) + "%";
            repaint();
            return;
        }
        stopTimer();
        const auto finished = job;
        job.reset();
        measureButton.setButtonText ("Measure");
        matchButton.setEnabled (true);
        gainBox.setEnabled (true);
        if (finished->matching)
            return finishMatch (*finished);
        if (finished->exporting)
        {
            status = finished->lines.joinIntoString ("   ");
            repaint();
            return;
        }
        finishMeasure (std::move (finished->measure), finished->error, finished->generation);
    }

    void MasterView::finishMeasure (mm::Measure m, juce::String error, int gen)
    {
        if (gen != generation)
            return;
        if (error.isNotEmpty())
        {
            status = error;
            repaint();
            return;
        }
        master = std::move (m);
        stale = false;
        status = "Measured " + juce::String (master.seconds, 1) + " s through the master chain.";
        if (referenceAudio.getNumSamples() > 0 && reference.valid)
        {
            studio.updateMasterReferenceMatchGain (mm::matchGainDb (master, reference), true);
            translatePanel.syncReferenceAvailability();
        }
        repaint();
    }

    void MasterView::setMeasures (const mm::Measure& m, const mm::Measure& ref, const juce::String& name)
    {
        master = m;
        reference = ref;
        referenceName = name;
        stale = false;
        status = {};
        referenceButton.setButtonText (name.isEmpty() ? juce::String ("Reference...") : "Ref: " + name);
        refToggle.setEnabled (ref.valid && referenceAudio.getNumSamples() > 0);
        repaint();
    }

    // ---------------------------------------------------------------------------------
    void MasterView::chooseReference()
    {
        chooser = std::make_unique<juce::FileChooser> ("Choose a reference track", studio.userLibraryFolder(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
        juce::Component::SafePointer<MasterView> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe] (const juce::FileChooser& fc)
                              {
                                  const auto file = fc.getResult();
                                  if (safe == nullptr || ! file.existsAsFile())
                                      return;
                                  safe->status = safe->setReference (file);
                                  safe->repaint();
                              });
    }

    juce::String MasterView::setReference (const juce::File& file)
    {
        playReference (false);
        mm::Measure m;
        juce::AudioBuffer<float> audio;
        double rate = 0.0;
        if (const auto error = mastering::measureFile (file, m, audio, rate); error.isNotEmpty())
            return error;
        reference = std::move (m);
        referenceAudio = std::move (audio);
        referenceRate = rate;
        referenceName = file.getFileNameWithoutExtension();
        referenceButton.setButtonText ("Ref: " + referenceName);
        refToggle.setEnabled (true);
        syncSharedReferenceToStudio();
        repaint();
        return "Reference: " + file.getFileName() + ", " + db1 (reference.integratedLufs) + " LUFS.";
    }

    void MasterView::clearReference()
    {
        playReference (false);
        reference = {};
        referenceAudio.setSize (0, 0);
        referenceName = {};
        referenceButton.setButtonText ("Reference...");
        refToggle.setEnabled (false);
        studio.clearMasterReference();
        translatePanel.syncReferenceAvailability();
        status = "Reference removed.";
        repaint();
    }

    void MasterView::playReference (bool on)
    {
        if (! on || referenceAudio.getNumSamples() == 0)
        {
            if (playingReference)
                studio.stopPreview();
            playingReference = false;
            refToggle.setToggleState (false, juce::dontSendNotification);
            return;
        }
        // From the same place in time as the playhead, level-matched once the master is measured.
        const auto seconds = studio.project().secondsAt (studio.playhead());
        if (studio.isPlaying())
            studio.togglePlay();
        const auto gain = master.valid ? mm::matchGainDb (master, reference) : -3.0f;
        studio.previewBuffer (referenceAudio, referenceRate, seconds, gain);
        playingReference = true;
        status = master.valid ? "Reference at " + juce::String (gain > 0 ? "+" : "") + db1 (gain) + " dB, as loud as your master."
                              : juce::String ("Reference at -3 dB. Measure the master to match their loudness.");
        repaint();
    }

    // ---------------------------------------------------------------------------------
    void MasterView::showVersions()
    {
        if (job != nullptr)
            return;
        auto panel = std::make_unique<VersionsPanel> (*this);
        juce::CallOutBox::launchAsynchronously (std::move (panel), versionsButton.getScreenBounds(), nullptr);
    }

    void MasterView::exportVersions (std::vector<mm::Version> chosen, const juce::File& folder)
    {
        if (job != nullptr || chosen.empty())
            return;
        playReference (false);
        studio.player().capturePluginStates (studio.project());
        job = std::make_shared<Job>();
        job->exporting = true;
        job->song = studio.project();
        const auto title = juce::File::createLegalFileName (studio.songTitle());
        const auto when = juce::Time::getCurrentTime();   // one time for the whole set
        const auto target = releaseTargets()[static_cast<size_t> (juce::jlimit (0, static_cast<int> (releaseTargets().size()) - 1,
                                                                                targetChoice.getSelected()))];
        auto work = job;
        juce::Thread::launch ([work, chosen, folder, title, target, when]
        {
            int index = 0;
            for (const auto v : chosen)
            {
                if (work->cancel.load())
                    break;
                const auto& info = mm::versions()[static_cast<size_t> (v)];
                auto song = work->song;
                std::string why;
                if (! mm::makeVersion (song, v, why))
                {
                    work->lines.add (juce::String (info.name) + ": " + juce::String::fromUTF8 (why.c_str()));
                    ++index;
                    continue;
                }
                ExportOptions options;
                options.format = ExportFormat::wav;
                options.bitDepth = 24;
                options.sampleRate = 48000.0;
                options.masterEffects = v != mm::Version::forMastering;
                const auto file = stampedExportFile (folder, withoutExportStamp (title) + info.suffix, extensionFor (options.format), when);
                const auto base = static_cast<float> (index) / static_cast<float> (chosen.size());
                const auto result = exportSong (song, file, options, [work, base, n = chosen.size()] (float p)
                {
                    work->progress = base + p / static_cast<float> (n);
                    return ! work->cancel.load();
                });
                if (! result.result.ok())
                    work->lines.add (juce::String (info.name) + ": " + result.result.message());
                else
                {
                    const juce::String metaTag = result.metadataReports.empty()
                        ? juce::String()
                        : " [" + juce::String::fromUTF8 (result.metadataReports.front().summaryText().c_str()) + "]";
                    if (v == mm::Version::forMastering)
                        work->lines.add (file.getFileName() + " (peaks " + db1 (result.report.samplePeakDbfs) + " dBFS)" + metaTag);
                    else
                    {
                        const auto findings = releaseCheck (result.report, target);
                        work->lines.add (file.getFileName() + ": " + db1 (result.report.integratedLufs) + " LUFS, "
                                         + db1 (result.report.truePeakDbtp) + " dBTP"
                                         + (findings.empty() ? juce::String() : ". " + juce::String::fromUTF8 (findings.front().c_str()))
                                         + metaTag);
                    }
                }
                ++index;
            }
            if (work->cancel.load())
                work->lines.add ("Export stopped.");
            work->done = true;
        });
        status = "Exporting...";
        startTimerHz (15);
        repaint();
    }

    // ---------------------------------------------------------------------------------
    void MasterView::resized()
    {
        auto r = getLocalBounds();
        r.removeFromTop (headerBarHeight);
        auto body = r.reduced (space::lg, space::md);
        auto bar = body.removeFromTop (toolbarHeight);
        targetChoice.setBounds (bar.removeFromLeft (std::min (280, bar.getWidth() * 30 / 100)));
        bar.removeFromLeft (space::md);
        gainLabel.setBounds (bar.removeFromLeft (32));
        gainBox.setBounds (bar.removeFromLeft (76));
        bar.removeFromLeft (space::xs);
        matchButton.setBounds (bar.removeFromLeft (92));
        bar.removeFromLeft (space::md);
        referenceButton.setBounds (bar.removeFromLeft (std::min (180, bar.getWidth() / 4)));
        bar.removeFromLeft (space::xs);
        refToggle.setBounds (bar.removeFromLeft (64));
        versionsButton.setBounds (bar.removeFromRight (96));
        bar.removeFromRight (space::xs);
        measureButton.setBounds (bar.removeFromRight (88));

        if (translateExpanded)
        {
            translatePanel.setBounds (getLocalBounds().withTrimmedTop (headerBarHeight));
            return;
        }

        liveCard.setBounds (liveCardBounds());
        const auto checks = checksCardBounds();
        if (checks.getHeight() >= 80 && checks.getWidth() >= 140)
        {
            if (shortColumn())   // beside the heading, so every check keeps a line
            {
                auto headRow = checks.reduced (space::md, space::sm).removeFromTop (24);
                openTranslateButton.setBounds (headRow.removeFromRight (std::min (160, headRow.getWidth() * 60 / 100)));
            }
            else
            {
                auto actionRow = checks.reduced (space::md).removeFromBottom (30);
                openTranslateButton.setBounds (actionRow.removeFromLeft (std::min (192, actionRow.getWidth())));
            }
            openTranslateButton.setVisible (true);
        }
        else
        {
            openTranslateButton.setVisible (false);
        }
    }

    juce::Rectangle<int> MasterView::rightColumnBounds() const
    {
        const auto rail = railArea();
        auto cards = getLocalBounds();
        cards.removeFromTop (rail.getBottom() + space::md);
        cards = cards.withTrimmedLeft (space::lg).withTrimmedRight (space::lg).withTrimmedBottom (space::md);
        if (cards.getHeight() < 80)
            return {};
        const auto w = cards.getWidth();
        const auto checksW = std::min (420, w * 36 / 100);
        return cards.removeFromRight (checksW);
    }

    bool MasterView::shortColumn() const
    {
        constexpr int checksNeeded = 208;   // eight one-line checks with their heading and button
        return rightColumnBounds().getHeight() < LiveLoudnessCard::fullHeight + space::sm + checksNeeded;
    }

    juce::Rectangle<int> MasterView::liveCardBounds() const
    {
        // The notes under the figures give way first when the dock is short, so every check stays visible.
        const auto column = rightColumnBounds();
        return column.withHeight (std::min (column.getHeight(), shortColumn() ? LiveLoudnessCard::compactHeight : LiveLoudnessCard::fullHeight));
    }

    juce::Rectangle<int> MasterView::checksCardBounds() const
    {
        const auto column = rightColumnBounds();
        return column.withTrimmedTop (std::min (column.getHeight(), liveCardBounds().getHeight() + space::sm));
    }

    juce::Rectangle<int> MasterView::railArea() const
    {
        auto r = getLocalBounds();
        r.removeFromTop (headerBarHeight);
        auto body = r.reduced (space::lg, space::md);
        body.removeFromTop (toolbarHeight + space::md);
        return body.removeFromTop (railHeight);
    }

    int MasterView::stepAt (juce::Point<int> p) const
    {
        const auto* guide = masteringGuide();
        const auto rail = railArea();
        if (guide == nullptr || guide->steps.empty() || ! rail.contains (p))
            return -1;
        const auto n = static_cast<int> (guide->steps.size());
        return juce::jlimit (0, n - 1, (p.x - rail.getX()) * n / std::max (1, rail.getWidth()));
    }

    void MasterView::mouseDown (const juce::MouseEvent& e)
    {
        if (translateExpanded)
            return;
        const auto i = stepAt (e.getPosition());
        if (i >= 0 && onOpenStep)
            if (const auto* guide = masteringGuide())
                onOpenStep (guide->steps[static_cast<size_t> (i)].id);
    }

    void MasterView::mouseMove (const juce::MouseEvent& e)
    {
        if (translateExpanded)
            return;
        const auto i = stepAt (e.getPosition());
        if (i != hoverStep)
        {
            hoverStep = i;
            setMouseCursor (i >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
            repaint (railArea());
        }
    }

    juce::String MasterView::getTooltip()
    {
        if (translateExpanded)
            return {};
        const auto p = getMouseXYRelative();
        if (const auto i = stepAt (p); i >= 0)
            if (const auto* guide = masteringGuide())
            {
                const auto& step = guide->steps[static_cast<size_t> (i)];
                return juce::String::fromUTF8 (step.title.c_str()) + " (" + stepCaption (step.id) + "). Click to open it in the Mastering guide.";
            }
        for (const auto& [row, detail] : checkRows)
            if (row.contains (p))
                return detail;
        return {};
    }

    void MasterView::mouseExit (const juce::MouseEvent&)
    {
        if (hoverStep >= 0)
        {
            hoverStep = -1;
            repaint (railArea());
        }
    }

    // ---------------------------------------------------------------------------------
    void MasterView::paint (juce::Graphics& g)
    {
        if (translateExpanded)
        {
            g.fillAll (colour::canvas);
            drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});
            return;
        }
        g.fillAll (colour::panel);
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});

        // Status between the reference and Measure buttons.
        {
            auto line = juce::Rectangle<int> (refToggle.getRight() + space::md, refToggle.getY(),
                                              measureButton.getX() - refToggle.getRight() - space::md * 2, toolbarHeight);
            g.setFont (font (type::caption));
            g.setColour (colour::textDim);
            auto text = status;
            if (text.isEmpty())
                text = stale ? "The song changed since it was measured. Measure again for current numbers."
                             : master.valid ? juce::String() : "Mastering finishes a mix; it does not redo it. Press Measure to start.";
            if (line.getWidth() >= 100)   // results also go to the status bar at the bottom of the window
                g.drawFittedText (text, line, juce::Justification::centredRight, 2, 0.9f);
        }

        const auto rail = railArea();
        paintRail (g, rail);

        auto cards = getLocalBounds();
        cards.removeFromTop (rail.getBottom() + space::md);
        cards = cards.withTrimmedLeft (space::lg).withTrimmedRight (space::lg).withTrimmedBottom (space::md);
        if (cards.getHeight() < 80)
            return;
        const auto w = cards.getWidth();
        const auto loudW = std::min (360, w * 30 / 100);
        auto loud = cards.removeFromLeft (loudW);
        cards.removeFromLeft (space::md);
        cards.removeFromRight (rightColumnBounds().getWidth());
        cards.removeFromRight (space::md);
        paintLoudness (g, loud);
        paintBalance (g, cards);
        if (const auto checksArea = checksCardBounds(); checksArea.getHeight() >= 80)
            paintChecks (g, checksArea);
        else
            checkRows.clear();
    }

    void MasterView::paintRail (juce::Graphics& g, juce::Rectangle<int> area)
    {
        const auto* guide = masteringGuide();
        if (guide == nullptr || guide->steps.empty())
            return;
        const auto& song = studio.project();
        const auto n = static_cast<int> (guide->steps.size());
        const auto current = model::guides::currentStep (song, *guide);
        const auto gap = 8.0f;
        const auto w = (static_cast<float> (area.getWidth()) - gap * static_cast<float> (n - 1)) / static_cast<float> (n);
        for (int i = 0; i < n; ++i)
        {
            const auto& step = guide->steps[static_cast<size_t> (i)];
            const auto done = model::guides::isDone (song, *guide, step);
            const auto cell = juce::Rectangle<float> (static_cast<float> (area.getX()) + static_cast<float> (i) * (w + gap),
                                                      static_cast<float> (area.getY()), w, static_cast<float> (area.getHeight()));
            const bool cur = i == current;
            if (cur)
            {
                drawCard (g, cell, colour::accent, size::radius);
                g.setColour (colour::accentSoft);
                g.fillRoundedRectangle (cell.reduced (1.0f), size::radius);
            }
            else
            {
                drawCard (g, cell, i == hoverStep ? colour::lineStrong : colour::line, size::radius);
            }
            auto inner = cell.reduced (10.0f, 6.0f);
            const auto tone = cur ? colour::accent : done ? colour::success : colour::textDim;
            drawIcon (g, stepIcon (step.id), inner.removeFromLeft (20.0f).withSizeKeepingCentre (18.0f, 18.0f), tone, false);
            inner.removeFromLeft (8.0f);
            // Number (or tick) in the corner.
            auto corner = inner.removeFromRight (16.0f);
            if (done)
                drawIcon (g, icons::check(), corner.withSizeKeepingCentre (12.0f, 12.0f).withY (cell.getY() + 6.0f), colour::success, false);
            else
            {
                g.setColour (colour::textFaint);
                g.setFont (monoFont (type::caption));
                g.drawText (juce::String (i + 1), corner.withHeight (16.0f).withY (cell.getY() + 4.0f).toNearestInt(), juce::Justification::centredRight);
            }
            auto title = inner.removeFromTop (inner.getHeight() / 2.0f);
            if (cell.getWidth() >= 128.0f)   // narrow cells keep the name; the caption is in the tooltip
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::caption));
                g.drawText (stepCaption (step.id), inner.toNearestInt(), juce::Justification::topLeft, true);
            }
            else
            {
                title = title.withHeight (cell.getHeight() - 12.0f).withY (cell.getY() + 6.0f);
            }
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::semibold));
            const auto name = juce::String::fromUTF8 (step.id.c_str());
            g.drawText (name.substring (0, 1).toUpperCase() + name.substring (1), title.toNearestInt(),
                        cell.getWidth() >= 128.0f ? juce::Justification::bottomLeft : juce::Justification::centredLeft, true);
        }
    }

    void MasterView::paintLoudness (juce::Graphics& g, juce::Rectangle<int> area)
    {
        drawCard (g, area.toFloat(), colour::line, size::radius);
        auto r = area.reduced (space::md);
        g.setColour (colour::text);
        g.setFont (font (type::body, Weight::semibold));
        auto head = r.removeFromTop (18);
        g.drawText ("Loudness", head, juce::Justification::centredLeft);
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption));
        g.drawText ("measured on the master", head, juce::Justification::centredRight);
        r.removeFromTop (space::sm);

        const auto target = targetLufs(), ceiling = ceilingDbtp();
        auto numbers = r.removeFromTop (54);
        auto left = numbers.removeFromLeft (numbers.getWidth() / 2);
        auto drawNumber = [&g] (juce::Rectangle<int> box, const juce::String& label, const juce::String& value,
                                const juce::String& unit, const juce::String& note, juce::Colour noteColour)
        {
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText (label.toUpperCase(), box.removeFromTop (14), juce::Justification::centredLeft);
            auto row = box.removeFromTop (26);
            g.setColour (colour::text);
            g.setFont (monoFont (24.0f));
            const auto vw = juce::GlyphArrangement::getStringWidthInt (monoFont (24.0f), value);
            g.drawText (value, row.removeFromLeft (vw + 2), juce::Justification::bottomLeft);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawText (unit, row.withTrimmedLeft (4).withTrimmedBottom (3), juce::Justification::bottomLeft);
            g.setColour (noteColour);
            g.drawText (note, box, juce::Justification::centredLeft, true);
        };
        if (master.valid)
        {
            const auto diff = master.integratedLufs - target;
            drawNumber (left, "Integrated", db1 (master.integratedLufs), "LUFS",
                        std::abs (diff) <= 1.0f ? "on target" : db1 (std::abs (diff)) + (diff > 0 ? " LU over target" : " LU under target"),
                        std::abs (diff) <= 1.0f ? colour::success : colour::textDim);
            const auto over = master.truePeakDbtp > ceiling + 0.05f;
            drawNumber (numbers, "True peak", db1 (master.truePeakDbtp), "dBTP",
                        (over ? "over " : "under ") + db1 (ceiling), over ? colour::danger : colour::success);
        }
        else
        {
            drawNumber (left, "Integrated", "--", "LUFS", "target " + db1 (target), colour::textFaint);
            drawNumber (numbers, "True peak", "--", "dBTP", "ceiling " + db1 (ceiling), colour::textFaint);
        }

        // Short-term loudness across the song, with the target as a dashed line.
        r.removeFromTop (space::sm);
        auto facts = r.removeFromBottom (std::min (54, r.getHeight() / 2));
        auto graph = r.toFloat();
        if (graph.getHeight() > 24.0f)
        {
            drawSunkenField (g, graph);
            const auto lo = target - 18.0f, hi = target + 6.0f;
            auto yOf = [&] (float lufs) { return juce::jmap (juce::jlimit (lo, hi, lufs), lo, hi, graph.getBottom() - 3.0f, graph.getY() + 3.0f); };
            const auto& st = master.shortTerm;
            if (master.valid && st.size() > 1)
            {
                juce::Path line, fill;
                for (size_t i = 0; i < st.size(); ++i)
                {
                    const auto x = graph.getX() + graph.getWidth() * static_cast<float> (i) / static_cast<float> (st.size() - 1);
                    const auto y = yOf (st[i]);
                    if (i == 0) { line.startNewSubPath (x, y); fill.startNewSubPath (x, graph.getBottom()); }
                    line.lineTo (x, y);
                    fill.lineTo (x, y);
                }
                fill.lineTo (graph.getRight(), graph.getBottom());
                fill.closeSubPath();
                g.setColour (colour::meterLow.withAlpha (0.18f));
                g.fillPath (fill);
                g.setColour (colour::meterLow);
                g.strokePath (line, juce::PathStrokeType (1.5f));
            }
            const auto ty = yOf (target);
            const float dashes[] { 4.0f, 4.0f };
            g.setColour (colour::accent);
            g.drawDashedLine (juce::Line<float> (graph.getX() + 2.0f, ty, graph.getRight() - 2.0f, ty), dashes, 2, 1.0f);
            g.setFont (font (type::caption));
            g.drawText (db1 (target) + " target", graph.reduced (6.0f, 2.0f).withHeight (14.0f).withY (ty - 15.0f).toNearestInt(),
                        juce::Justification::centredRight);
            if (! master.valid)
            {
                g.setColour (colour::textFaint);
                g.drawText ("Short-term loudness across the song", graph.toNearestInt(), juce::Justification::centred);
            }
        }

        auto fact = [&g] (juce::Rectangle<int> row, const juce::String& label, const juce::String& value)
        {
            g.setFont (font (type::caption));
            g.setColour (colour::textDim);
            g.drawText (label, row, juce::Justification::centredLeft);
            g.setColour (colour::text);
            g.setFont (monoFont (type::caption));
            g.drawText (value, row, juce::Justification::centredRight);
        };
        facts.removeFromTop (6);
        const auto rowH = facts.getHeight() / 3;
        fact (facts.removeFromTop (rowH), "Loudness range", master.valid ? db1 (master.loudnessRange) + " LU" : "--");
        fact (facts.removeFromTop (rowH), "Peak to loudness (PLR)", master.valid ? db1 (master.plr()) + " dB" : "--");
        fact (facts.removeFromTop (rowH), "Before the master chain",
              master.valid && master.preMasterPeakDbfs > -119.0f ? db1 (master.preMasterPeakDbfs) + " dBFS peak" : "--");
    }

    void MasterView::paintBalance (juce::Graphics& g, juce::Rectangle<int> area)
    {
        drawCard (g, area.toFloat(), colour::line, size::radius);
        auto r = area.reduced (space::md);
        auto head = r.removeFromTop (18);
        g.setColour (colour::text);
        g.setFont (font (type::body, Weight::semibold));
        g.drawText ("Tonal balance", head, juce::Justification::centredLeft);

        // Legend: filled bars are the master, outlines the reference.
        g.setFont (font (type::caption));
        auto legend = head.removeFromRight (180);
        g.setColour (colour::textDim);
        g.drawText ("reference", legend.removeFromRight (56), juce::Justification::centredLeft);
        g.setColour (colour::lineStrong);
        g.drawRect (legend.removeFromRight (16).withSizeKeepingCentre (10, 10), 1);
        legend.removeFromRight (space::sm);
        g.setColour (colour::textDim);
        g.drawText ("your master", legend.removeFromRight (70), juce::Justification::centredLeft);
        g.setColour (colour::textDim);
        g.fillRect (legend.removeFromRight (16).withSizeKeepingCentre (10, 10));

        r.removeFromTop (space::sm);
        auto note = r.removeFromBottom (30);
        auto labels = r.removeFromBottom (18);
        auto plot = r.toFloat();
        const auto& edges = mm::bands();
        const auto n = static_cast<int> (edges.size());
        const auto colW = plot.getWidth() / static_cast<float> (n);
        // Bars show each band's share of the whole, -36..0 dB.
        auto hOf = [&] (float db) { return juce::jmap (juce::jlimit (-36.0f, 0.0f, db), -36.0f, 0.0f, 2.0f, plot.getHeight()); };
        g.setColour (colour::hairline);
        for (int line = 1; line <= 3; ++line)
        {
            const auto y = plot.getBottom() - plot.getHeight() * static_cast<float> (line) / 4.0f;
            g.drawHorizontalLine (juce::roundToInt (y), plot.getX(), plot.getRight());
        }
        for (int b = 0; b < n; ++b)
        {
            const auto col = juce::Rectangle<float> (plot.getX() + colW * static_cast<float> (b), plot.getY(), colW, plot.getHeight()).reduced (colW * 0.18f, 0.0f);
            const auto c = bandColour (b);
            if (master.valid)
            {
                const auto h = hOf (master.bandDb[static_cast<size_t> (b)]);
                g.setColour (c.withAlpha (0.85f));
                g.fillRoundedRectangle (col.withTop (col.getBottom() - h), 3.0f);
            }
            if (reference.valid)
            {
                const auto h = hOf (reference.bandDb[static_cast<size_t> (b)]);
                g.setColour (colour::text);
                g.drawRoundedRectangle (col.withTop (col.getBottom() - h).reduced (0.5f), 3.0f, 1.2f);
            }
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            static const char* shortNames[] { "Sub", "Low", "Lo mid", "Mid", "Hi mid", "Pres.", "Air" };
            g.drawText (colW < 64.0f ? shortNames[b] : edges[static_cast<size_t> (b)].name, labels.withX (juce::roundToInt (plot.getX() + colW * static_cast<float> (b))).withWidth (juce::roundToInt (colW)),
                        juce::Justification::centred, true);
        }
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption));
        const auto text = ! master.valid ? juce::String ("Measure the master to see how its energy spreads from sub to air.")
                        : reference.valid ? "Compared with " + referenceName + " after matching loudness. Small differences are normal: this is a guide, not a target."
                                          : juce::String ("Add a reference track to compare with a song you like.");
        g.drawFittedText (text, note, juce::Justification::centredLeft, 2);
    }

    void MasterView::paintChecks (juce::Graphics& g, juce::Rectangle<int> area)
    {
        drawCard (g, area.toFloat(), colour::line, size::radius);
        const bool tight = shortColumn();
        auto r = area.reduced (space::md, tight ? space::sm : space::md);
        // Reserve footer row below the last systems check for the real focusable Open Mr Translate button
        // (a short column has it beside the heading instead).
        auto translateFooter = r.removeFromBottom (tight ? 0 : 34);
        if (! tight && translateFooter.getWidth() > 212)
        {
            auto hintBox = translateFooter.withTrimmedLeft (200).withTrimmedTop (4);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawFittedText ("Simulate playback devices", hintBox, juce::Justification::centredLeft, 1);
        }

        g.setColour (colour::text);
        g.setFont (font (type::body, Weight::semibold));
        g.drawText ("Checks", r.removeFromTop (tight ? 24 : 18), juce::Justification::centredLeft);
        r.removeFromTop (space::xs);

        auto list = mm::checks (studio.project(), master, targetLufs(), ceilingDbtp());
        // The manual check follows the guide's Verify tick.
        if (const auto* guide = masteringGuide())
            for (auto& c : list)
                if (c.status == mm::Status::manual && model::guides::isTicked (studio.project(), guide->id, "verify"))
                    c = { c.id, c.step, c.title, "Ticked in the Mastering guide.", mm::Status::ok };

        // Full rows show the detail under the title; when they do not fit, rows show the title
        // alone and the detail is the row's tooltip.
        int groups = 0;
        std::string lastStep;
        for (const auto& c : list)
            if (c.step != lastStep)
            {
                lastStep = c.step;
                ++groups;
            }
        const bool compact = r.getHeight() < groups * 16 + static_cast<int> (list.size()) * 44;
        const auto rowH = compact ? juce::jlimit (16, 22, r.getHeight() / std::max (1, static_cast<int> (list.size()))) : 44;
        checkRows.clear();
        g.saveState();
        g.reduceClipRegion (r);
        lastStep.clear();
        for (const auto& c : list)
        {
            const auto stepName = juce::String::fromUTF8 (c.step.c_str());
            if (c.step != lastStep && ! compact)
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::caption, Weight::semibold));
                g.drawText (stepName.toUpperCase(), r.removeFromTop (16), juce::Justification::bottomLeft);
            }
            auto row = r.removeFromTop (rowH);
            if (compact && c.step != lastStep)   // compact rows name their step at the right instead of under a heading
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::caption));
                g.drawText (stepName.substring (0, 1).toUpperCase() + stepName.substring (1), row.removeFromRight (56), juce::Justification::centredRight);
            }
            else if (compact)
                row.removeFromRight (56);
            lastStep = c.step;
            const auto detail = juce::String::fromUTF8 (c.detail.c_str());
            checkRows.emplace_back (row, detail);
            drawIcon (g, statusIcon (c.status), row.removeFromLeft (18).toFloat().withHeight (static_cast<float> (std::min (22, rowH))).withSizeKeepingCentre (14.0f, 14.0f),
                      statusColour (c.status), false);
            row.removeFromLeft (space::sm);
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::medium));
            g.drawText (juce::String::fromUTF8 (c.title.c_str()), row.removeFromTop (20), juce::Justification::centredLeft, true);
            if (! compact)
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::caption));
                g.drawFittedText (detail, row, juce::Justification::topLeft, 2, 0.9f);
            }
        }
        g.restoreState();
    }
}
