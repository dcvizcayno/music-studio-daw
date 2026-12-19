#include "PlayableInstrumentView.h"
#include "InstrumentBrand.h"

#include <algorithm>
#include <cmath>
#include <mutex>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int mapMinKey = 24;   // C1
        constexpr int mapMaxKey = 96;   // C7

        juce::String keyLabel (int midiKey)
        {
            return juce::MidiMessage::getMidiNoteName (std::clamp (midiKey, 0, 127), true, true, 4);
        }

        void populateKeyBox (juce::ComboBox& box)
        {
            box.clear (juce::dontSendNotification);
            for (int k = 0; k <= 127; ++k)
                box.addItem (keyLabel (k) + " (" + juce::String (k) + ")", k + 1);
        }

        juce::String formatBytes (std::int64_t bytes)
        {
            if (bytes >= 1024LL * 1024)
                return juce::String (static_cast<double> (bytes) / (1024.0 * 1024.0), 1) + " MB";
            return juce::String (std::max<std::int64_t> (1, bytes / 1024)) + " KB";
        }
    }

    struct PlayableInstrumentView::CaptureThread final : public juce::Thread
    {
        CaptureThread (model::Project songCopy,
                       model::Id srcId,
                       juce::String srcName,
                       playableInstrument::AutoSampleConfig cfg,
                       juce::File folder,
                       std::atomic<bool>& cancelFlag,
                       std::function<bool (const std::string&)> blockedFn)
            : juce::Thread ("Auto-sample instrument"),
              song (std::move (songCopy)),
              sourceId (srcId),
              sourceName (std::move (srcName)),
              config (std::move (cfg)),
              outDir (std::move (folder)),
              cancel (cancelFlag),
              isBlocked (std::move (blockedFn))
        {
        }

        void run() override
        {
            bool wasCancelled = false;
            model::SamplerSettings settings;
            const auto res = playableInstrument::captureInstrument (
                song, sourceId, config, outDir, settings, &wasCancelled,
                [this] (int doneSteps, int totalSteps, const juce::String& msg)
                {
                    const std::lock_guard<std::mutex> g (mu);
                    progress = totalSteps > 0 ? static_cast<double> (doneSteps) / static_cast<double> (totalSteps) : 0.0;
                    status = msg;
                },
                &cancel, isBlocked);

            const std::lock_guard<std::mutex> g (mu);
            resultOk = res.ok();
            cancelled = wasCancelled;
            errorMsg = juce::String::fromUTF8 (res.message().c_str());
            captured = std::move (settings);
            finished.store (true);
        }

        model::Project song;
        model::Id sourceId = model::invalidId;
        juce::String sourceName;
        playableInstrument::AutoSampleConfig config;
        juce::File outDir;
        std::atomic<bool>& cancel;
        std::function<bool (const std::string&)> isBlocked;

        mutable std::mutex mu;
        double progress = 0.0;
        juce::String status = "Preparing auto-sampler...";
        bool resultOk = false;
        bool cancelled = false;
        juce::String errorMsg;
        model::SamplerSettings captured;
        std::atomic<bool> finished { false };
    };

    PlayableInstrumentView::PlayableInstrumentView (Studio& s, model::Id id)
        : studio (s), instrumentId (id)
    {
        setOpaque (true);
        setSize (defaultWidth, defaultHeight);

        loadPkgBtn.setTooltip ("Load a portable .msinstrument package into a new rack sampler");
        loadPkgBtn.onClick = [this] { loadPortablePackage(); };
        addAndMakeVisible (loadPkgBtn);

        savePkgBtn.setTooltip ("Save this playable instrument as a portable .msinstrument package");
        savePkgBtn.onClick = [this] { savePortablePackage(); };
        addAndMakeVisible (savePkgBtn);

        addZoneBtn.setTooltip ("Add a WAV sample zone to the key/velocity map");
        addZoneBtn.onClick = [this] { addZoneFromFile(); };
        addAndMakeVisible (addZoneBtn);

        removeZoneBtn.setTooltip ("Remove the selected zone");
        removeZoneBtn.onClick = [this] { removeSelectedZone(); };
        addAndMakeVisible (removeZoneBtn);

        populateKeyBox (rootKeyBox);
        populateKeyBox (lowKeyBox);
        populateKeyBox (highKeyBox);
        rootKeyBox.onChange = [this] { applyZoneEdit ([this] (model::SamplerZone& z) { z.rootKey = std::clamp (rootKeyBox.getSelectedId() - 1, 0, 127); }); };
        lowKeyBox.onChange = [this]
        {
            applyZoneEdit ([this] (model::SamplerZone& z)
            {
                z.lowKey = std::clamp (lowKeyBox.getSelectedId() - 1, 0, 127);
                if (z.highKey < z.lowKey) z.highKey = z.lowKey;
            });
        };
        highKeyBox.onChange = [this]
        {
            applyZoneEdit ([this] (model::SamplerZone& z)
            {
                z.highKey = std::clamp (highKeyBox.getSelectedId() - 1, 0, 127);
                if (z.lowKey > z.highKey) z.lowKey = z.highKey;
            });
        };
        addAndMakeVisible (rootKeyBox);
        addAndMakeVisible (lowKeyBox);
        addAndMakeVisible (highKeyBox);

        lowVelSlider.setRange (1, 127, 1);
        lowVelSlider.onValueChange = [this]
        {
            applyZoneEdit ([this] (model::SamplerZone& z)
            {
                z.lowVelocity = std::clamp (static_cast<int> (lowVelSlider.getValue()), 1, 127);
                if (z.highVelocity < z.lowVelocity) z.highVelocity = z.lowVelocity;
            });
        };
        highVelSlider.setRange (1, 127, 1);
        highVelSlider.onValueChange = [this]
        {
            applyZoneEdit ([this] (model::SamplerZone& z)
            {
                z.highVelocity = std::clamp (static_cast<int> (highVelSlider.getValue()), 1, 127);
                if (z.lowVelocity > z.highVelocity) z.lowVelocity = z.highVelocity;
            });
        };
        addAndMakeVisible (lowVelSlider);
        addAndMakeVisible (highVelSlider);

        rrGroupBox.addItem ("RR Off", 1);
        for (int g = 1; g <= 4; ++g)
            rrGroupBox.addItem ("RR Grp " + juce::String (g), g + 1);
        rrGroupBox.onChange = [this] { applyZoneEdit ([this] (model::SamplerZone& z) { z.roundRobinGroup = std::max (0, rrGroupBox.getSelectedId() - 1); }); };
        addAndMakeVisible (rrGroupBox);

        releaseToggle.setClickingTogglesState (false);
        releaseToggle.setTooltip ("Trigger this zone on note-off (or sustain pedal release) instead of note-on");
        releaseToggle.onClick = [this] { applyZoneEdit ([] (model::SamplerZone& z) { z.releaseTrigger = ! z.releaseTrigger; }); };
        addAndMakeVisible (releaseToggle);

        gainSlider.setRange (-24.0, 12.0, 0.5);
        gainSlider.setTextValueSuffix (" dB");
        gainSlider.onValueChange = [this] { applyZoneEdit ([this] (model::SamplerZone& z) { z.gainDb = static_cast<float> (gainSlider.getValue()); }); };
        addAndMakeVisible (gainSlider);

        // Auto-sample controls
        addAndMakeVisible (sourceInstBox);
        populateKeyBox (capLowKeyBox);
        populateKeyBox (capHighKeyBox);
        capLowKeyBox.setSelectedId (36 + 1, juce::dontSendNotification);   // C2
        capHighKeyBox.setSelectedId (72 + 1, juce::dontSendNotification);  // C5
        capLowKeyBox.onChange = [this] { updateEstimateLabel(); };
        capHighKeyBox.onChange = [this] { updateEstimateLabel(); };
        addAndMakeVisible (capLowKeyBox);
        addAndMakeVisible (capHighKeyBox);

        capStepBox.addItem ("3 st (m3)", 3);
        capStepBox.addItem ("6 st (Tritone)", 6);
        capStepBox.addItem ("12 st (Octave)", 12);
        capStepBox.setSelectedId (6, juce::dontSendNotification);
        capStepBox.onChange = [this] { updateEstimateLabel(); };
        addAndMakeVisible (capStepBox);

        capVelLayersBox.addItem ("1 Vel Layer", 1);
        capVelLayersBox.addItem ("2 Vel (Soft/Hard)", 2);
        capVelLayersBox.addItem ("3 Vel Layers", 3);
        capVelLayersBox.setSelectedId (2, juce::dontSendNotification);
        capVelLayersBox.onChange = [this] { updateEstimateLabel(); };
        addAndMakeVisible (capVelLayersBox);

        capRrBox.addItem ("1 Take (No RR)", 1);
        capRrBox.addItem ("2 Round Robins", 2);
        capRrBox.addItem ("3 Round Robins", 3);
        capRrBox.setSelectedId (2, juce::dontSendNotification);
        capRrBox.onChange = [this] { updateEstimateLabel(); };
        addAndMakeVisible (capRrBox);

        capReleaseToggle.setClickingTogglesState (true);
        capReleaseToggle.setToggleState (true, juce::dontSendNotification);
        capReleaseToggle.onClick = [this] { updateEstimateLabel(); };
        addAndMakeVisible (capReleaseToggle);

        captureBtn.onClick = [this] { startAutoCapture(); };
        cancelCaptureBtn.onClick = [this] { cancelAutoCapture(); };
        cancelCaptureBtn.setEnabled (false);
        addAndMakeVisible (captureBtn);
        addAndMakeVisible (cancelCaptureBtn);

        studio.addListener (this);
        refresh();
        startTimer (100);
    }

    PlayableInstrumentView::~PlayableInstrumentView()
    {
        stopTimer();
        studio.removeListener (this);
        cancelAutoCapture();
    }

    model::Instrument* PlayableInstrumentView::targetInstrument()
    {
        return studio.project().findInstrument (instrumentId);
    }

    const model::Instrument* PlayableInstrumentView::targetInstrument() const
    {
        return studio.project().findInstrument (instrumentId);
    }

    playableInstrument::AutoSampleConfig PlayableInstrumentView::currentConfig() const
    {
        playableInstrument::AutoSampleConfig cfg;
        cfg.lowKey = std::clamp (capLowKeyBox.getSelectedId() - 1, 0, 127);
        cfg.highKey = std::clamp (capHighKeyBox.getSelectedId() - 1, cfg.lowKey, 127);
        cfg.keyStep = std::max (1, capStepBox.getSelectedId());
        const int layers = std::clamp (capVelLayersBox.getSelectedId(), 1, 3);
        if (layers == 1)      cfg.velocities = { 100 };
        else if (layers == 2) cfg.velocities = { 55, 115 };
        else                  cfg.velocities = { 42, 85, 122 };
        cfg.roundRobins = std::clamp (capRrBox.getSelectedId(), 1, 3);
        cfg.captureRelease = capReleaseToggle.getToggleState();
        return cfg;
    }

    void PlayableInstrumentView::updateEstimateLabel()
    {
        const auto est = playableInstrument::estimateCapture (currentConfig());
        estimateText = "Estimated: " + juce::String (est.totalFiles) + " WAV samples ("
                     + juce::String (est.rootKeys) + " keys x " + juce::String (est.velocityLayers) + " vel x "
                     + juce::String (est.roundRobins) + " RR"
                     + (capReleaseToggle.getToggleState() ? " + release" : "") + ")  |  "
                     + formatBytes (est.estimatedBytes);
        repaint();
    }

    void PlayableInstrumentView::projectChanged()
    {
        refresh();
    }

    void PlayableInstrumentView::refresh()
    {
        const auto prevSource = sourceInstBox.getSelectedId();
        sourceInstBox.clear (juce::dontSendNotification);
        int idx = 1;
        for (const auto& inst : studio.project().instruments)
        {
            sourceInstBox.addItem (juce::String::fromUTF8 (inst.name.c_str()), idx++);
        }
        if (prevSource > 0 && prevSource <= sourceInstBox.getNumItems())
            sourceInstBox.setSelectedId (prevSource, juce::dontSendNotification);
        else if (sourceInstBox.getNumItems() > 0)
            sourceInstBox.setSelectedId (1, juce::dontSendNotification);

        const auto* inst = targetInstrument();
        if (inst != nullptr && inst->kind == model::InstrumentKind::sampler)
        {
            const int n = static_cast<int> (inst->sampler.zones.size());
            if (selectedZone >= n)
                selectedZone = n - 1;
            if (selectedZone < 0 && n > 0)
                selectedZone = 0;
        }
        else
        {
            selectedZone = -1;
        }

        const bool hasSampler = inst != nullptr && inst->kind == model::InstrumentKind::sampler;
        addZoneBtn.setEnabled (hasSampler);
        savePkgBtn.setEnabled (hasSampler && (! inst->sampler.zones.empty() || ! inst->sampler.file.empty()));
        syncZoneInspector();
        updateEstimateLabel();
        repaint();
    }

    void PlayableInstrumentView::syncZoneInspector()
    {
        const auto* inst = targetInstrument();
        const bool valid = inst != nullptr && inst->kind == model::InstrumentKind::sampler
                        && selectedZone >= 0 && selectedZone < static_cast<int> (inst->sampler.zones.size());

        removeZoneBtn.setEnabled (valid);
        rootKeyBox.setEnabled (valid);
        lowKeyBox.setEnabled (valid);
        highKeyBox.setEnabled (valid);
        lowVelSlider.setEnabled (valid);
        highVelSlider.setEnabled (valid);
        rrGroupBox.setEnabled (valid);
        releaseToggle.setEnabled (valid);
        gainSlider.setEnabled (valid);

        if (! valid)
            return;

        const auto& z = inst->sampler.zones[static_cast<size_t> (selectedZone)];
        rootKeyBox.setSelectedId (z.rootKey + 1, juce::dontSendNotification);
        lowKeyBox.setSelectedId (z.lowKey + 1, juce::dontSendNotification);
        highKeyBox.setSelectedId (z.highKey + 1, juce::dontSendNotification);
        lowVelSlider.setValue (z.lowVelocity, juce::dontSendNotification);
        highVelSlider.setValue (z.highVelocity, juce::dontSendNotification);
        rrGroupBox.setSelectedId (std::clamp (z.roundRobinGroup, 0, 4) + 1, juce::dontSendNotification);
        releaseToggle.setToggleState (z.releaseTrigger, juce::dontSendNotification);
        gainSlider.setValue (z.gainDb, juce::dontSendNotification);
    }

    void PlayableInstrumentView::applyZoneEdit (const std::function<void (model::SamplerZone&)>& fn)
    {
        auto* inst = targetInstrument();
        if (inst == nullptr || inst->kind != model::InstrumentKind::sampler
            || selectedZone < 0 || selectedZone >= static_cast<int> (inst->sampler.zones.size()))
            return;
        studio.checkpoint();
        if (auto* cur = targetInstrument(); cur != nullptr && selectedZone < static_cast<int> (cur->sampler.zones.size()))
            fn (cur->sampler.zones[static_cast<size_t> (selectedZone)]);
        studio.changed();
    }

    void PlayableInstrumentView::addZoneFromFile()
    {
        chooser = std::make_unique<juce::FileChooser> ("Add Sample Zone (WAV)", studio.userLibraryFolder(), "*.wav;*.aif;*.flac");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe = juce::Component::SafePointer<PlayableInstrumentView> (this)] (const juce::FileChooser& fc)
                              {
                                  if (safe == nullptr)
                                      return;
                                  const auto f = fc.getResult();
                                  if (! f.existsAsFile())
                                      return;
                                  auto* inst = safe->targetInstrument();
                                  if (inst == nullptr || inst->kind != model::InstrumentKind::sampler)
                                      return;
                                  safe->studio.checkpoint();
                                  if (auto* cur = safe->targetInstrument())
                                  {
                                      model::SamplerZone z;
                                      z.file = f.getFullPathName().toStdString();
                                      z.rootKey = 60;
                                      z.lowKey = 48;
                                      z.highKey = 72;
                                      z.lowVelocity = 1;
                                      z.highVelocity = 127;
                                      cur->sampler.oneShot = false;
                                      cur->sampler.zones.push_back (std::move (z));
                                      if (cur->sampler.file.empty())
                                          cur->sampler.file = f.getFullPathName().toStdString();
                                      safe->selectedZone = static_cast<int> (cur->sampler.zones.size()) - 1;
                                  }
                                  safe->studio.changed();
                              });
    }

    void PlayableInstrumentView::removeSelectedZone()
    {
        auto* inst = targetInstrument();
        if (inst == nullptr || inst->kind != model::InstrumentKind::sampler
            || selectedZone < 0 || selectedZone >= static_cast<int> (inst->sampler.zones.size()))
            return;
        studio.checkpoint();
        if (auto* cur = targetInstrument(); cur != nullptr && selectedZone < static_cast<int> (cur->sampler.zones.size()))
        {
            cur->sampler.zones.erase (cur->sampler.zones.begin() + selectedZone);
            selectedZone = std::min (selectedZone, static_cast<int> (cur->sampler.zones.size()) - 1);
        }
        studio.changed();
    }

    void PlayableInstrumentView::savePortablePackage()
    {
        const auto* inst = targetInstrument();
        if (inst == nullptr || inst->kind != model::InstrumentKind::sampler)
            return;
        const auto defaultDir = studio.userLibraryFolder().getChildFile ("Instruments");
        (void) defaultDir.createDirectory();
        const auto defaultName = juce::File::createLegalFileName (juce::String::fromUTF8 (inst->name.c_str()))
                               + playableInstrument::packageExtension;
        chooser = std::make_unique<juce::FileChooser> ("Save Playable Instrument (.msinstrument)",
                                                       defaultDir.getChildFile (defaultName),
                                                       juce::String ("*") + playableInstrument::packageExtension);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safe = juce::Component::SafePointer<PlayableInstrumentView> (this)] (const juce::FileChooser& fc)
                              {
                                  if (safe == nullptr)
                                      return;
                                  const auto dest = fc.getResult();
                                  if (dest == juce::File())
                                      return;
                                  const auto* cur = safe->targetInstrument();
                                  if (cur == nullptr)
                                      return;
                                  const auto r = playableInstrument::savePackage (cur->name, cur->sampler, dest);
                                  if (r.failed())
                                      juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                                              "Could not save instrument package",
                                                                              juce::String::fromUTF8 (r.message().c_str()));
                                  else
                                      safe->studio.setMessage ("Saved portable instrument: " + dest.getFileName());
                              });
    }

    void PlayableInstrumentView::loadPortablePackage()
    {
        const auto defaultDir = studio.userLibraryFolder().getChildFile ("Instruments");
        chooser = std::make_unique<juce::FileChooser> ("Load Playable Instrument (.msinstrument)",
                                                       defaultDir.isDirectory() ? defaultDir : studio.userLibraryFolder(),
                                                       juce::String ("*") + playableInstrument::packageExtension);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe = juce::Component::SafePointer<PlayableInstrumentView> (this)] (const juce::FileChooser& fc)
                              {
                                  if (safe == nullptr)
                                      return;
                                  const auto pkg = fc.getResult();
                                  if (! pkg.existsAsFile())
                                      return;
                                  const auto extractDir = safe->studio.userLibraryFolder().getChildFile ("Instruments")
                                      .getChildFile (juce::File::createLegalFileName (pkg.getFileNameWithoutExtension()));
                                  std::string name;
                                  model::SamplerSettings loaded;
                                  const auto r = playableInstrument::loadPackage (pkg, extractDir, name, loaded);
                                  if (r.failed())
                                  {
                                      juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                                              "Could not load instrument package",
                                                                              juce::String::fromUTF8 (r.message().c_str()));
                                      return;
                                  }
                                  safe->studio.checkpoint();
                                  const auto newId = safe->studio.project().addInstrument (name, model::InstrumentKind::sampler);
                                  if (auto* inst = safe->studio.project().findInstrument (newId))
                                      inst->sampler = std::move (loaded);
                                  safe->instrumentId = newId;
                                  safe->selectedZone = 0;
                                  safe->studio.selectInstrument (newId);
                                  safe->studio.changed();
                                  safe->studio.setMessage ("Loaded playable instrument: " + juce::String::fromUTF8 (name.c_str()));
                              });
    }

    void PlayableInstrumentView::startAutoCapture()
    {
        if (captureThread != nullptr)
            return;
        const int sel = sourceInstBox.getSelectedId() - 1;
        const auto& insts = studio.project().instruments;
        if (sel < 0 || sel >= static_cast<int> (insts.size()))
            return;

        const auto& src = insts[static_cast<size_t> (sel)];
        auto isBlocked = [this] (const std::string& path) -> bool
        {
            const auto p = juce::String::fromUTF8 (path.c_str());
            const auto* cat = studio.pluginCatalog().find (p);
            const auto sid = cat != nullptr ? cat->stableId : juce::String();
            return studio.pluginPolicy().isQuarantined (p, sid) || studio.pluginPolicy().isDisabled (p, sid);
        };
        if (const auto err = playableInstrument::checkCapturePermitted (studio.project(), src.id, isBlocked); ! err.empty())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Auto-sample blocked",
                                                    juce::String::fromUTF8 (err.c_str()));
            return;
        }

        const auto cfg = currentConfig();
        const auto outDir = studio.userLibraryFolder().getChildFile ("Instruments")
            .getChildFile (juce::File::createLegalFileName (juce::String::fromUTF8 (src.name.c_str()) + "_Sampled_"
                                                            + juce::Time::getCurrentTime().formatted ("%Y%m%d_%H%M%S")));

        captureCancel.store (false);
        captureProgress = 0.0;
        captureStatusText = "Starting auto-sample capture...";
        captureBtn.setEnabled (false);
        cancelCaptureBtn.setEnabled (true);

        auto copy = studio.project();
        copy.clearListeners();
        captureThread = std::make_unique<CaptureThread> (
            std::move (copy), src.id, juce::String::fromUTF8 (src.name.c_str()), cfg, outDir, captureCancel, isBlocked);
        captureThread->startThread (juce::Thread::Priority::low);
        repaint();
    }

    void PlayableInstrumentView::cancelAutoCapture()
    {
        captureCancel.store (true);
        if (captureThread != nullptr)
        {
            captureThread->stopThread (5000);
            captureThread.reset();
        }
        captureBtn.setEnabled (true);
        cancelCaptureBtn.setEnabled (false);
        captureStatusText = "Auto-sample cancelled. Existing instruments unchanged.";
        captureProgress = 0.0;
        repaint();
    }

    void PlayableInstrumentView::timerCallback()
    {
        if (captureThread == nullptr)
            return;

        {
            const std::lock_guard<std::mutex> g (captureThread->mu);
            captureProgress = captureThread->progress;
            captureStatusText = captureThread->status;
        }

        if (captureThread->finished.load())
        {
            auto done = std::move (captureThread);
            done->stopThread (2000);
            captureBtn.setEnabled (true);
            cancelCaptureBtn.setEnabled (false);

            if (done->resultOk && ! done->cancelled)
            {
                studio.checkpoint();
                const auto newName = (done->sourceName + " (Sampled)").toStdString();
                const auto newId = studio.project().addInstrument (newName, model::InstrumentKind::sampler);
                if (auto* inst = studio.project().findInstrument (newId))
                    inst->sampler = std::move (done->captured);
                instrumentId = newId;
                selectedZone = 0;
                studio.selectInstrument (newId);
                studio.changed();
                captureStatusText = "Created playable instrument: " + juce::String::fromUTF8 (newName.c_str());
                studio.setMessage (captureStatusText);
            }
            else if (done->cancelled)
            {
                captureStatusText = "Auto-sample cancelled. Existing instruments unchanged.";
            }
            else
            {
                captureStatusText = "Capture failed: " + done->errorMsg;
            }
        }
        repaint();
    }

    void PlayableInstrumentView::mouseDown (const juce::MouseEvent& e)
    {
        const auto* inst = targetInstrument();
        if (inst == nullptr || inst->kind != model::InstrumentKind::sampler)
            return;

        const auto& zones = inst->sampler.zones;
        const auto pt = e.getPosition();

        auto keyToX = [this] (int k) -> float
        {
            const float frac = static_cast<float> (std::clamp (k, mapMinKey, mapMaxKey) - mapMinKey)
                             / static_cast<float> (mapMaxKey - mapMinKey);
            return static_cast<float> (mapBounds.getX()) + frac * static_cast<float> (mapBounds.getWidth());
        };
        auto velToY = [this] (int v) -> float
        {
            const float frac = 1.0f - static_cast<float> (std::clamp (v, 1, 127) - 1) / 126.0f;
            return static_cast<float> (mapBounds.getY()) + frac * static_cast<float> (mapBounds.getHeight());
        };

        for (int i = static_cast<int> (zones.size()) - 1; i >= 0; --i)
        {
            const auto& z = zones[static_cast<size_t> (i)];
            const float x1 = keyToX (z.lowKey);
            const float x2 = std::max (x1 + 8.0f, keyToX (z.highKey + 1));
            juce::Rectangle<float> box;
            if (z.releaseTrigger)
                box = { x1, static_cast<float> (releaseStripBounds.getY()), x2 - x1, static_cast<float> (releaseStripBounds.getHeight()) };
            else
            {
                const float yTop = velToY (z.highVelocity);
                const float yBot = std::max (yTop + 12.0f, velToY (z.lowVelocity));
                box = { x1, yTop, x2 - x1, yBot - yTop };
            }
            if (box.contains (pt.toFloat()))
            {
                selectedZone = i;
                syncZoneInspector();
                repaint();
                return;
            }
        }
    }

    void PlayableInstrumentView::resized()
    {
        auto r = getLocalBounds();
        auto header = r.removeFromTop (42).reduced (14, 8);
        savePkgBtn.setBounds (header.removeFromRight (156));
        header.removeFromRight (8);
        loadPkgBtn.setBounds (header.removeFromRight (156));

        auto body = r.reduced (14, 8);
        mapBounds = body.removeFromTop (196);
        body.removeFromTop (4);
        releaseStripBounds = body.removeFromTop (24);
        body.removeFromTop (10);

        // Zone inspector rows (72 px)
        auto insp = body.removeFromTop (74).reduced (8, 6);
        auto row1 = insp.removeFromTop (24);
        addZoneBtn.setBounds (row1.removeFromLeft (104));
        row1.removeFromLeft (6);
        removeZoneBtn.setBounds (row1.removeFromLeft (72));
        row1.removeFromLeft (12);
        rootKeyBox.setBounds (row1.removeFromLeft (110));
        row1.removeFromLeft (8);
        lowKeyBox.setBounds (row1.removeFromLeft (110));
        row1.removeFromLeft (8);
        highKeyBox.setBounds (row1.removeFromLeft (110));
        row1.removeFromLeft (8);
        rrGroupBox.setBounds (row1.removeFromLeft (92));
        row1.removeFromLeft (8);
        releaseToggle.setBounds (row1.removeFromLeft (82));

        insp.removeFromTop (10);
        auto row2 = insp.removeFromTop (24);
        row2.removeFromLeft (62);
        lowVelSlider.setBounds (row2.removeFromLeft (116));
        row2.removeFromLeft (68);
        highVelSlider.setBounds (row2.removeFromLeft (116));
        row2.removeFromLeft (56);
        gainSlider.setBounds (row2.removeFromLeft (180));

        body.removeFromTop (10);

        // Auto-sample panel
        auto cap = body.reduced (8, 8);
        cap.removeFromTop (18);
        auto cRow1 = cap.removeFromTop (24);
        sourceInstBox.setBounds (cRow1.removeFromLeft (140));
        cRow1.removeFromLeft (6);
        capLowKeyBox.setBounds (cRow1.removeFromLeft (86));
        cRow1.removeFromLeft (6);
        capHighKeyBox.setBounds (cRow1.removeFromLeft (86));
        cRow1.removeFromLeft (6);
        capStepBox.setBounds (cRow1.removeFromLeft (104));
        cRow1.removeFromLeft (6);
        capVelLayersBox.setBounds (cRow1.removeFromLeft (124));
        cRow1.removeFromLeft (6);
        capRrBox.setBounds (cRow1.removeFromLeft (108));
        cRow1.removeFromLeft (6);
        capReleaseToggle.setBounds (cRow1);

        cap.removeFromTop (10);
        auto cRow2 = cap.removeFromTop (26);
        cancelCaptureBtn.setBounds (cRow2.removeFromRight (80));
        cRow2.removeFromRight (8);
        captureBtn.setBounds (cRow2.removeFromRight (200));
    }

    void PlayableInstrumentView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);

        // Header
        auto header = getLocalBounds().removeFromTop (42);
        g.setColour (colour::raised);
        g.fillRect (header);
        g.setColour (colour::hairline);
        g.drawHorizontalLine (header.getBottom() - 1, 0.0f, static_cast<float> (getWidth()));

        const auto* inst = targetInstrument();
        const juce::String instTitle = inst != nullptr ? juce::String::fromUTF8 (inst->name.c_str()) : juce::String ("No Sampler Selected");
        g.setColour (colour::text);
        g.setFont (font (13.5f, Weight::semibold));
        g.drawText (juce::String (instrumentBrand::sampler) + "  -  " + instTitle, header.reduced (14, 0).withTrimmedRight (340),
                    juce::Justification::centredLeft, true);

        // 2D Key & Velocity Grid
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (mapBounds.toFloat(), 5.0f);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (mapBounds.toFloat(), 5.0f, 1.0f);

        auto keyToX = [this] (int k) -> float
        {
            const float frac = static_cast<float> (std::clamp (k, mapMinKey, mapMaxKey) - mapMinKey)
                             / static_cast<float> (mapMaxKey - mapMinKey);
            return static_cast<float> (mapBounds.getX()) + frac * static_cast<float> (mapBounds.getWidth());
        };
        auto velToY = [this] (int v) -> float
        {
            const float frac = 1.0f - static_cast<float> (std::clamp (v, 1, 127) - 1) / 126.0f;
            return static_cast<float> (mapBounds.getY()) + frac * static_cast<float> (mapBounds.getHeight());
        };

        // Octave grid lines & velocity guide lines
        g.setFont (monoFont (9.0f));
        for (int k = mapMinKey; k <= mapMaxKey; k += 12)
        {
            const float x = keyToX (k);
            g.setColour (colour::hairline);
            g.drawVerticalLine (juce::roundToInt (x), static_cast<float> (mapBounds.getY()), static_cast<float> (mapBounds.getBottom()));
            g.setColour (colour::textFaint);
            g.drawText (keyLabel (k), juce::roundToInt (x) + 3, mapBounds.getBottom() - 15, 36, 13, juce::Justification::centredLeft, false);
        }
        for (const int v : { 32, 64, 96 })
        {
            const float y = velToY (v);
            g.setColour (colour::hairline.withAlpha (0.5f));
            g.drawHorizontalLine (juce::roundToInt (y), static_cast<float> (mapBounds.getX()), static_cast<float> (mapBounds.getRight()));
            g.setColour (colour::textFaint);
            g.drawText ("v" + juce::String (v), mapBounds.getX() + 4, juce::roundToInt (y) - 12, 30, 12, juce::Justification::centredLeft, false);
        }

        // Release-trigger strip
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (releaseStripBounds.toFloat(), 4.0f);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (releaseStripBounds.toFloat(), 4.0f, 1.0f);
        g.setColour (colour::textFaint);
        g.setFont (font (9.0f, Weight::semibold));
        g.drawText ("RELEASE LAYERS", releaseStripBounds.reduced (8, 0), juce::Justification::centredRight, false);

        // Draw zones
        if (inst != nullptr && inst->kind == model::InstrumentKind::sampler)
        {
            const auto& zones = inst->sampler.zones;
            for (int i = 0; i < static_cast<int> (zones.size()); ++i)
            {
                const auto& z = zones[static_cast<size_t> (i)];
                const float x1 = keyToX (z.lowKey);
                const float x2 = std::max (x1 + 10.0f, keyToX (z.highKey + 1));
                juce::Rectangle<float> box;
                juce::Colour fillCol = z.releaseTrigger ? colour::success : (z.roundRobinGroup > 0 ? colour::warning : colour::accent);
                if (z.releaseTrigger)
                    box = { x1 + 1.0f, static_cast<float> (releaseStripBounds.getY()) + 2.0f, x2 - x1 - 2.0f, static_cast<float> (releaseStripBounds.getHeight()) - 4.0f };
                else
                {
                    const float yTop = velToY (z.highVelocity);
                    const float yBot = std::max (yTop + 14.0f, velToY (z.lowVelocity));
                    box = { x1 + 1.0f, yTop + 1.0f, x2 - x1 - 2.0f, yBot - yTop - 2.0f };
                }

                const bool sel = (i == selectedZone);
                g.setColour (fillCol.withAlpha (sel ? 0.36f : 0.20f));
                g.fillRoundedRectangle (box, 3.0f);
                g.setColour (sel ? colour::text : fillCol.withAlpha (0.85f));
                g.drawRoundedRectangle (box, 3.0f, sel ? 1.5f : 1.0f);

                const juce::String tag = keyLabel (z.rootKey)
                    + (z.releaseTrigger ? " REL" : (z.roundRobinGroup > 0 ? (" RR" + juce::String (z.roundRobinGroup)) : ""));
                g.setColour (colour::text);
                g.setFont (monoFont (9.0f));
                g.drawText (tag, box.reduced (4.0f, 1.0f).toNearestInt(), juce::Justification::centredLeft, true);
            }

            if (zones.empty())
            {
                g.setColour (colour::textDim);
                g.setFont (font (12.0f));
                g.drawText ("No zones mapped yet. Click '+ Add Zone...' or run Auto-Sample below to create a multi-layer playable instrument.",
                            mapBounds.reduced (20), juce::Justification::centred, true);
            }
        }

        // Zone inspector container & labels
        const auto inspRect = juce::Rectangle<int> (14, releaseStripBounds.getBottom() + 10, getWidth() - 28, 74);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (inspRect.toFloat(), 5.0f);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (inspRect.toFloat(), 5.0f, 1.0f);

        g.setColour (colour::textDim);
        g.setFont (font (10.5f, Weight::medium));
        const int r2y = inspRect.getY() + 40;
        g.drawText ("Low Vel",  inspRect.getX() + 10,  r2y, 58, 22, juce::Justification::centredLeft, false);
        g.drawText ("High Vel", inspRect.getX() + 188, r2y, 64, 22, juce::Justification::centredLeft, false);
        g.drawText ("Gain",     inspRect.getX() + 372, r2y, 44, 22, juce::Justification::centredLeft, false);

        // Auto-sample section container
        const auto capRect = juce::Rectangle<int> (14, inspRect.getBottom() + 10, getWidth() - 28, getHeight() - inspRect.getBottom() - 22);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (capRect.toFloat(), 5.0f);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (capRect.toFloat(), 5.0f, 1.0f);

        g.setColour (colour::textFaint);
        g.setFont (font (9.5f, Weight::semibold));
        g.drawText ("AUTOMATIC INSTRUMENT SAMPLING (PERMITTED RACK INSTRUMENTS)", capRect.reduced (10, 6).removeFromTop (14),
                    juce::Justification::centredLeft, false);

        // Estimate & status + progress bar
        g.setColour (colour::textDim);
        g.setFont (monoFont (10.5f));
        g.drawText (estimateText, capRect.getX() + 10, capRect.getY() + 56, capRect.getWidth() - 310, 22,
                    juce::Justification::centredLeft, true);

        const auto progRect = juce::Rectangle<float> (static_cast<float> (capRect.getX() + 10),
                                                      static_cast<float> (capRect.getBottom() - 28),
                                                      static_cast<float> (capRect.getWidth() - 20), 6.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (progRect, 3.0f);
        if (captureProgress > 0.0)
        {
            g.setColour (colour::accent);
            g.fillRoundedRectangle (progRect.withWidth (progRect.getWidth() * static_cast<float> (std::clamp (captureProgress, 0.0, 1.0))), 3.0f);
        }
        g.setColour (colour::textDim);
        g.setFont (font (10.5f));
        g.drawText (captureStatusText.isNotEmpty() ? captureStatusText : "Ready. Auto-sampling creates a new standalone sampler instrument without altering existing ones.",
                    capRect.getX() + 10, capRect.getBottom() - 20, capRect.getWidth() - 20, 16,
                    juce::Justification::centredLeft, true);
    }
}
