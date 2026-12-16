#include "MrVocalRiderView.h"
#include "../SetupSettings.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        [[nodiscard]] juce::File scaleSettingsFile()
        {
            return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                .getChildFile ("Music Studio")
                .getChildFile ("app.settings");
        }

        [[nodiscard]] juce::String formatDb (float db, bool showPlus = true)
        {
            if (std::abs (db) < 0.05f)
                return "0.0 dB";
            return (showPlus && db > 0.0f ? "+" : "") + juce::String (db, 1) + " dB";
        }
    }

    // ---------------------------------------------------------------------------------
    float MrVocalRiderView::loadDefaultScale()
    {
        const auto f = scaleSettingsFile();
        if (! f.existsAsFile())
            return defaultScale;
        const auto parsed = juce::JSON::parse (f.loadFileAsString());
        if (auto* obj = parsed.getDynamicObject())
            if (obj->hasProperty (setup::key::mrVocalRiderDefaultScale))
                return clampScale (static_cast<float> (static_cast<double> (obj->getProperty (setup::key::mrVocalRiderDefaultScale))));
        return defaultScale;
    }

    void MrVocalRiderView::saveDefaultScale (float scale)
    {
        const auto f = scaleSettingsFile();
        f.getParentDirectory().createDirectory();
        auto parsed = f.existsAsFile() ? juce::JSON::parse (f.loadFileAsString()) : juce::var (new juce::DynamicObject());
        if (! parsed.isObject())
            parsed = juce::var (new juce::DynamicObject());
        parsed.getDynamicObject()->setProperty (setup::key::mrVocalRiderDefaultScale, static_cast<double> (clampScale (scale)));
        f.replaceWithText (juce::JSON::toString (parsed, true));
    }

    void MrVocalRiderView::resetDefaultScale()
    {
        saveDefaultScale (defaultScale);
    }

    // ---------------------------------------------------------------------------------
    MrVocalRiderView::MrVocalRiderView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        modeButton.setClickingTogglesState (false);
        modeButton.setTooltip ("Switch between Written Curve (plays committed automation, RT off) and Real-Time Ride (live sidechain riding).");
        modeButton.onClick = [this]
        {
            togglePreview (false);
            edit ([] (model::Effect& fx)
            {
                const bool wasRt = fx.params.count ("mode") && fx.params["mode"] >= 0.5f;
                fx.params["mode"] = wasRt ? 0.0f : 1.0f;
            }, true);
        };
        addAndMakeVisible (modeButton);

        backingBox.setTooltip ("Instrumental reference bus for offline analysis (lead vocal is always excluded).");
        addAndMakeVisible (backingBox);

        analyzeButton.setTooltip ("Analyze the selected region offline against the backing bus without blocking audio.");
        analyzeButton.onClick = [this]
        {
            if (analyzing)
                cancelOfflineAnalysis();
            else
                startOfflineAnalysis();
        };
        addAndMakeVisible (analyzeButton);

        previewButton.setClickingTogglesState (false);
        previewButton.setTooltip ("Audition the analyzed vocal ride curve live without modifying project automation.");
        previewButton.onClick = [this] { togglePreview (! previewOn); };
        addAndMakeVisible (previewButton);

        commitTargetBox.addItem ("Rider Gain lane", 1);
        commitTargetBox.addItem ("Channel Volume lane", 2);
        commitTargetBox.setSelectedId (1, juce::dontSendNotification);
        commitTargetBox.setTooltip ("Choose which automation lane receives the accepted phrase ride curve.");
        addAndMakeVisible (commitTargetBox);

        applyButton.setTooltip ("Write accepted phrases into the chosen editable automation lane (1 Undo step) and disable RT double-riding.");
        applyButton.onClick = [this] { commitAcceptedPhrases(); };
        addAndMakeVisible (applyButton);

        discardButton.setTooltip ("Discard the offline analysis and stop preview without changing the song.");
        discardButton.onClick = [this]
        {
            cancelOfflineAnalysis();
            togglePreview (false);
            analysis = {};
            currentCurve.clear();
            phraseHits.clear();
            statusMessage = "Preview cleared; song untouched.";
            refresh();
        };
        addAndMakeVisible (discardButton);

        smoothingKnob.setSkewFactorFromMidPoint (100.0);
        wireKnob (targetKnob,      "target");
        wireKnob (maxUpKnob,       "maxUp");
        wireKnob (maxDownKnob,     "maxDown");
        wireKnob (sensitivityKnob, "sensitivity");
        wireKnob (smoothingKnob,   "smoothing");
        wireKnob (pauseThreshKnob, "pauseThresh");
        wireKnob (rideGainKnob,    "rideGain");

        breathButton.setClickingTogglesState (false);
        breathButton.setTooltip ("Protect breaths and sibilant inhales from upward gain boosts.");
        breathButton.onClick = [this]
        {
            edit ([] (model::Effect& fx)
            {
                const bool on = ! fx.params.count ("breathProtect") || fx.params["breathProtect"] >= 0.5f;
                fx.params["breathProtect"] = on ? 0.0f : 1.0f;
            }, true);
        };
        addAndMakeVisible (breathButton);

        sidechainBox.setTooltip ("Real-Time sidechain key channel (must not include the lead vocal).");
        sidechainBox.onChange = [this]
        {
            const int chosen = sidechainBox.getSelectedId();
            const int key = chosen >= 100 ? (chosen - 100) : -1;
            edit ([key] (model::Effect& fx) { fx.sidechain = key; }, true);
        };
        addAndMakeVisible (sidechainBox);

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrVocalRider, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next)
        {
            if (onScaleRequested)
                onScaleRequested (next);
            edit ([next] (model::Effect& fx) { fx.windowScale = next; }, false);
        };
        chrome->onSaveDefaultScale = [] (float next) { MrVocalRiderView::saveDefaultScale (next); };
        chrome->onResetDefaultScale = [] { MrVocalRiderView::resetDefaultScale(); };
        chrome->attachToHost();

        const auto range = model::vocalRider::defaultAnalysisRange (studio.project(), channel());
        regionStartBeat = range.first;
        regionEndBeat = range.second;

        studio.addListener (this);
        refreshBackingChoices();
        refreshSidechainChoices();
        refresh();
        startTimerHz (24);
        setSize (baseWidth, baseHeight);
    }

    MrVocalRiderView::~MrVocalRiderView()
    {
        stopTimer();
        cancelOfflineAnalysis();
        studio.clearVocalRiderPreview();
        studio.removeListener (this);
    }

    model::Effect* MrVocalRiderView::effect() { return studio.project().findEffect (effectId); }

    int MrVocalRiderView::channel() const
    {
        int ch = 1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrVocalRiderView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* fx = effect())
            fn (*fx);
        studio.changed();
    }

    void MrVocalRiderView::wireKnob (ui::Knob& knob, const char* paramId)
    {
        knob.setTooltip (juce::String (paramId) + " (double-click resets)");
        knob.onDragStart = [this, paramId]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        knob.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        knob.onValueChange = [this, &knob, paramId]
        {
            const float v = static_cast<float> (knob.getValue());
            edit ([paramId, v] (model::Effect& fx) { fx.params[paramId] = v; }, false);
            repaint();
        };
        addAndMakeVisible (knob);
    }

    dsp::vocalRider::Settings MrVocalRiderView::currentSettings() const
    {
        dsp::vocalRider::Settings s;
        s.targetDb = static_cast<float> (targetKnob.getValue());
        s.maxUpDb = static_cast<float> (maxUpKnob.getValue());
        s.maxDownDb = static_cast<float> (maxDownKnob.getValue());
        s.sensitivity = static_cast<float> (sensitivityKnob.getValue() * 0.01);
        s.smoothingMs = static_cast<float> (smoothingKnob.getValue());
        s.pauseThresholdDb = static_cast<float> (pauseThreshKnob.getValue());
        s.breathProtect = breathButton.getToggleState();
        s.edgeFadeMs = 60.0f;
        return s;
    }

    void MrVocalRiderView::refreshBackingChoices()
    {
        const int prevId = backingBox.getSelectedId();
        backingBox.clear (juce::dontSendNotification);
        backingBox.addItem ("Backing: Auto Instrumental (excl. lead)", 1);
        backingBox.addItem ("Backing: None (Solo voice)", 2);
        const int ch = channel();
        const auto& mixer = studio.project().mixer;
        for (int bus : model::vocalRider::eligibleBackingBuses (studio.project(), ch))
        {
            const auto name = bus < static_cast<int> (mixer.size())
                                  ? juce::String::fromUTF8 (mixer[static_cast<size_t> (bus)].name.c_str())
                                  : juce::String ("Ch " + juce::String (bus));
            backingBox.addItem ("Bus: Ch " + juce::String (bus) + " · " + name, 100 + bus);
        }
        if (prevId > 0 && backingBox.indexOfItemId (prevId) >= 0)
            backingBox.setSelectedId (prevId, juce::dontSendNotification);
        else
            backingBox.setSelectedId (1, juce::dontSendNotification);
    }

    void MrVocalRiderView::refreshSidechainChoices()
    {
        const auto* fx = effect();
        const int curSc = fx != nullptr ? fx->sidechain : -1;
        sidechainBox.clear (juce::dontSendNotification);
        sidechainBox.addItem ("RT Key: Self / Solo", 1);
        const int ch = channel();
        const auto& mixer = studio.project().mixer;
        for (int bus : model::vocalRider::eligibleBackingBuses (studio.project(), ch))
        {
            const auto name = bus < static_cast<int> (mixer.size())
                                  ? juce::String::fromUTF8 (mixer[static_cast<size_t> (bus)].name.c_str())
                                  : juce::String ("Ch " + juce::String (bus));
            sidechainBox.addItem ("RT Key: Ch " + juce::String (bus) + " · " + name, 100 + bus);
        }
        const int wantId = (curSc > 0 && sidechainBox.indexOfItemId (100 + curSc) >= 0) ? (100 + curSc) : 1;
        sidechainBox.setSelectedId (wantId, juce::dontSendNotification);
    }

    void MrVocalRiderView::cancelOfflineAnalysis()
    {
        cancelFlag.store (true, std::memory_order_relaxed);
        ++analysisRev;
        if (worker.joinable())
            worker.join();
        analyzing = false;
        analyzeButton.setButtonText ("Analyze");
    }

    void MrVocalRiderView::startOfflineAnalysis()
    {
        cancelOfflineAnalysis();
        togglePreview (false);

        const int ch = channel();
        const auto range = model::vocalRider::defaultAnalysisRange (studio.project(), ch);
        regionStartBeat = range.first;
        regionEndBeat = range.second;

        vocalRiderOffline::AnalyzeRequest req;
        req.vocalChannel = ch;
        req.riderEffectId = effectId;
        const int backingId = backingBox.getSelectedId();
        req.backingBus = backingId == 2 ? vocalRiderOffline::backingNone
                                        : (backingId >= 100 ? (backingId - 100) : vocalRiderOffline::backingAutoInstrumental);
        req.fromBeat = regionStartBeat;
        req.toBeat = regionEndBeat;
        req.sampleRate = studio.player().sampleRateInUse() > 8000.0 ? studio.player().sampleRateInUse() : 48000.0;
        req.settings = currentSettings();

        auto projectCopy = studio.project();
        const auto myRev = ++analysisRev;
        cancelFlag.store (false, std::memory_order_relaxed);
        analyzing = true;
        analyzeButton.setButtonText ("Cancel...");
        statusMessage = "Analyzing region off the audio thread...";
        repaint();

        juce::Component::SafePointer<MrVocalRiderView> safe (this);
        worker = std::thread ([safe, projectCopy = std::move (projectCopy), req, myRev, cancelPtr = &cancelFlag] () mutable
        {
            auto outcome = vocalRiderOffline::analyzeProject (projectCopy, req, cancelPtr);
            juce::MessageManager::callAsync ([safe, outcome = std::move (outcome), myRev] () mutable
            {
                if (safe == nullptr || safe->analysisRev.load (std::memory_order_relaxed) != myRev)
                    return;
                safe->analyzing = false;
                safe->analyzeButton.setButtonText ("Analyze");
                if (! outcome.status.ok())
                {
                    safe->statusMessage = juce::String::fromUTF8 (outcome.status.message().c_str());
                    safe->refresh();
                    return;
                }
                safe->regionStartBeat = outcome.fromBeat;
                safe->regionEndBeat = outcome.toBeat;
                safe->analysis = std::move (outcome.analysis);
                safe->rebuildCurveAndSyncPreview();
                safe->statusMessage = juce::String (static_cast<int> (safe->analysis.phrases.size()))
                                      + (safe->analysis.phrases.size() == 1 ? " phrase detected" : " phrases detected")
                                      + (safe->analysis.hasActiveBacking ? " against backing bus." : " (solo vocal anchor).");
                safe->refresh();
            });
        });
    }

    void MrVocalRiderView::analyzeSynchronouslyForPreview()
    {
        cancelOfflineAnalysis();
        const int ch = channel();
        const auto range = model::vocalRider::defaultAnalysisRange (studio.project(), ch);
        regionStartBeat = range.first;
        regionEndBeat = range.second;

        vocalRiderOffline::AnalyzeRequest req;
        req.vocalChannel = ch;
        req.riderEffectId = effectId;
        req.backingBus = vocalRiderOffline::backingAutoInstrumental;
        req.fromBeat = regionStartBeat;
        req.toBeat = regionEndBeat;
        req.sampleRate = 48000.0;
        req.settings = currentSettings();

        auto outcome = vocalRiderOffline::analyzeProject (studio.project(), req, nullptr);
        if (outcome.status.ok())
        {
            analysis = std::move (outcome.analysis);
            rebuildCurveAndSyncPreview();
            statusMessage = juce::String (static_cast<int> (analysis.phrases.size()))
                            + " phrases ready · Click any phrase to Accept/Skip.";
        }
        refresh();
    }

    void MrVocalRiderView::rebuildCurveAndSyncPreview()
    {
        if (! analysis.valid)
        {
            currentCurve.clear();
            return;
        }
        currentCurve = dsp::vocalRider::buildCurve (analysis);
        if (previewOn)
        {
            engine::ProjectPlayer::VocalRiderPreview pv;
            pv.effectId = effectId;
            pv.channel = channel();
            pv.points = vocalRiderOffline::curveToAutomationPoints (studio.project(), currentCurve);
            studio.setVocalRiderPreview (std::move (pv));
        }
    }

    void MrVocalRiderView::togglePreview (bool on)
    {
        if (on && (! analysis.valid || currentCurve.empty()))
            on = false;
        previewOn = on;
        previewButton.setToggleState (previewOn, juce::dontSendNotification);
        if (previewOn)
        {
            engine::ProjectPlayer::VocalRiderPreview pv;
            pv.effectId = effectId;
            pv.channel = channel();
            pv.points = vocalRiderOffline::curveToAutomationPoints (studio.project(), currentCurve);
            studio.setVocalRiderPreview (std::move (pv));
            statusMessage = "Previewing offline ride curve (song automation untouched).";
        }
        else
        {
            studio.clearVocalRiderPreview();
        }
        repaint();
    }

    void MrVocalRiderView::commitAcceptedPhrases()
    {
        if (! analysis.valid || currentCurve.empty())
            return;

        const bool toVolume = (commitTargetBox.getSelectedId() == 2);
        const auto target = toVolume ? model::AutomationTarget::volume : model::AutomationTarget::effectParam;
        const std::string param = toVolume ? std::string {} : std::string ("rideGain");
        const int ch = channel();

        const bool hasConflict = model::vocalRider::hasExistingAutomationInRange (
            studio.project(), target, ch, effectId, param, regionStartBeat, regionEndBeat);

        if (! hasConflict)
        {
            performCommit (model::vocalRider::CommitConflictPolicy::mergeAcceptedPhrases);
            return;
        }

        // Never silently replace existing manual automation: ask the user explicitly
        auto* alert = new juce::AlertWindow (
            "Existing automation in region",
            "This lane already has automation in the selected region. How should Mr Vocal Rider apply the accepted phrases?",
            juce::MessageBoxIconType::QuestionIcon);
        alert->addButton ("Merge accepted phrases", 1);
        alert->addButton ("Replace region", 2);
        alert->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        centreWindowOnActiveMonitor (*alert, this);
        alert->enterModalState (true, juce::ModalCallbackFunction::create (
            [safe = juce::Component::SafePointer<MrVocalRiderView> (this)] (int result)
            {
                if (safe == nullptr || result == 0)
                    return;
                safe->performCommit (result == 2 ? model::vocalRider::CommitConflictPolicy::replaceRange
                                                 : model::vocalRider::CommitConflictPolicy::mergeAcceptedPhrases);
            }), true);
    }

    void MrVocalRiderView::performCommit (model::vocalRider::CommitConflictPolicy policy)
    {
        togglePreview (false);
        if (! analysis.valid || currentCurve.empty())
            return;

        const bool toVolume = (commitTargetBox.getSelectedId() == 2);
        model::vocalRider::CommitOptions opts;
        opts.vocalChannel = channel();
        opts.effectId = effectId;
        opts.target = toVolume ? model::AutomationTarget::volume : model::AutomationTarget::effectParam;
        opts.regionStartBeat = regionStartBeat;
        opts.regionEndBeat = regionEndBeat;
        opts.policy = policy;
        opts.acceptedSpans = vocalRiderOffline::acceptedPhraseSpansBeats (studio.project(), analysis);

        const auto beatPts = vocalRiderOffline::curveToBeatPairs (studio.project(), currentCurve);

        studio.checkpoint();
        const auto summary = model::vocalRider::commitRiderCurve (studio.project(), opts, beatPts);
        studio.changed();

        if (summary.skipped)
        {
            statusMessage = "Commit skipped; existing automation kept.";
        }
        else
        {
            statusMessage = "Committed " + juce::String (summary.pointsWritten) + " points to "
                            + (toVolume ? "Channel Volume" : "Rider Gain")
                            + " lane (Written Curve mode active · Ctrl+Z undoes).";
            studio.setMessage (statusMessage);
        }
        refresh();
    }

    void MrVocalRiderView::projectChanged()
    {
        refreshBackingChoices();
        refreshSidechainChoices();
        refresh();
    }

    void MrVocalRiderView::timerCallback()
    {
        if (chrome != nullptr)
            chrome->syncAutomatedValues();
        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            tel = dsp::vocalRider::readTelemetry (*fx);
            repaint();
        }
    }

    void MrVocalRiderView::refresh()
    {
        const auto* fx = effect();
        if (fx == nullptr)
            return;

        auto readParam = [fx] (const char* id, float fallback) -> float
        {
            if (const auto it = fx->params.find (id); it != fx->params.end())
                return it->second;
            return fallback;
        };

        bypassed = fx->bypassed;
        if (chrome != nullptr)
            chrome->refreshFromModel();

        realTimeMode = readParam ("mode", 0.0f) >= 0.5f;
        modeButton.setToggleState (realTimeMode, juce::dontSendNotification);
        modeButton.setButtonText (realTimeMode ? "REAL-TIME RIDE" : "WRITTEN CURVE");

        breathButton.setToggleState (readParam ("breathProtect", 1.0f) >= 0.5f, juce::dontSendNotification);

        auto setIdle = [&] (ui::Knob& k, const char* id, float def)
        {
            if (! k.isMouseButtonDown())
                k.setValue (readParam (id, def), juce::dontSendNotification);
        };
        setIdle (targetKnob,      "target",      0.0f);
        setIdle (maxUpKnob,       "maxUp",       3.0f);
        setIdle (maxDownKnob,     "maxDown",     3.0f);
        setIdle (sensitivityKnob, "sensitivity", 65.0f);
        setIdle (smoothingKnob,   "smoothing",   140.0f);
        setIdle (pauseThreshKnob, "pauseThresh", -42.0f);
        setIdle (rideGainKnob,    "rideGain",    0.0f);

        const bool hasValidCurve = analysis.valid && ! currentCurve.empty();
        previewButton.setEnabled (hasValidCurve && ! analyzing);
        applyButton.setEnabled (hasValidCurve && ! analyzing);
        discardButton.setEnabled ((hasValidCurve || analyzing || previewOn));

        const float alpha = bypassed ? 0.48f : 1.0f;
        for (auto* k : { &targetKnob, &maxUpKnob, &maxDownKnob, &sensitivityKnob, &smoothingKnob, &pauseThreshKnob, &rideGainKnob })
            k->setAlpha (alpha);

        repaint();
    }

    void MrVocalRiderView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
        {
            if (chrome != nullptr)
                chrome->showZoomMenu (e.getScreenPosition());
            return;
        }
        const auto pt = e.position;
        for (const auto& hit : phraseHits)
        {
            if (hit.bounds.contains (pt) && hit.index >= 0 && hit.index < static_cast<int> (analysis.phrases.size()))
            {
                analysis.phrases[static_cast<size_t> (hit.index)].accepted = ! analysis.phrases[static_cast<size_t> (hit.index)].accepted;
                rebuildCurveAndSyncPreview();
                repaint();
                return;
            }
        }
    }

    void MrVocalRiderView::resized()
    {
        const float s = currentScale();
        if (chrome != nullptr)
            chrome->layout (getLocalBounds(), s);

        auto sc = [s] (int v) { return std::max (1, juce::roundToInt (static_cast<float> (v) * s)); };

        auto area = (chrome != nullptr ? chrome->contentArea (getLocalBounds(), s) : getLocalBounds())
                        .reduced (sc (12), sc (6));

        // 1. Offline workflow bar (mode + backing + analyze/preview/commit + region info)
        auto bar = area.removeFromTop (sc (28));
        modeButton.setBounds (bar.removeFromLeft (sc (124)));
        bar.removeFromLeft (sc (6));
        backingBox.setBounds (bar.removeFromLeft (sc (210)));
        bar.removeFromLeft (sc (6));
        analyzeButton.setBounds (bar.removeFromLeft (sc (76)));
        bar.removeFromLeft (sc (6));
        previewButton.setBounds (bar.removeFromLeft (sc (72)));
        bar.removeFromLeft (sc (6));
        commitTargetBox.setBounds (bar.removeFromLeft (sc (136)));
        bar.removeFromLeft (sc (6));
        applyButton.setBounds (bar.removeFromLeft (sc (64)));
        bar.removeFromLeft (sc (6));
        discardButton.setBounds (bar.removeFromLeft (sc (60)));
        bar.removeFromLeft (sc (8));
        regionLabelArea = bar.toFloat();

        area.removeFromTop (sc (8));

        // 2. Phrase & Ride Curve canvas
        const int graphH = std::max (sc (120), juce::roundToInt (static_cast<float> (area.getHeight()) * 0.56f));
        graphArea = area.removeFromTop (graphH).toFloat();

        area.removeFromTop (sc (8));

        // 3. Bottom control strip (7 knobs + right meter/guard column)
        auto bottom = area;
        auto rightCol = bottom.removeFromRight (sc (200));
        rightColArea = rightCol.toFloat();
        bottom.removeFromRight (sc (10));
        bottomDeckArea = bottom.toFloat();

        auto knobsInner = bottom.reduced (sc (8), sc (6));
        const int knobCols = 7;
        const int colW = knobsInner.getWidth() / knobCols;
        ui::Knob* knobs[knobCols] = { &targetKnob, &maxUpKnob, &maxDownKnob, &sensitivityKnob, &smoothingKnob, &pauseThreshKnob, &rideGainKnob };
        const int kSz = std::min (sc (54), std::max (sc (34), knobsInner.getHeight() - sc (44)));
        for (int i = 0; i < knobCols; ++i)
        {
            auto cell = knobsInner.removeFromLeft (colW);
            cell.removeFromTop (sc (18));
            cell.removeFromBottom (sc (22));
            knobs[i]->setBounds (cell.withSizeKeepingCentre (kSz, kSz));
        }

        breathButton.setBounds (rightCol.removeFromTop (sc (24)));
        rightCol.removeFromTop (sc (5));
        sidechainBox.setBounds (rightCol.removeFromTop (sc (24)));
    }

    void MrVocalRiderView::paint (juce::Graphics& g)
    {
        const float s = currentScale();
        auto scf = [s] (float v) { return v * s; };

        if (chrome != nullptr)
            chrome->paint (g, getLocalBounds(), s, true);

        // Region status badge at right of workflow bar
        if (regionLabelArea.getWidth() > scf (40.0f))
        {
            g.setColour (colour::textDim);
            g.setFont (monoFont (scf (10.0f)));
            const int barStart = 1 + static_cast<int> (std::floor (regionStartBeat / 4.0));
            const int barEnd = 1 + static_cast<int> (std::ceil (regionEndBeat / 4.0));
            const auto subText = "Bar " + juce::String (barStart) + "-" + juce::String (barEnd)
                                 + " | " + (realTimeMode ? "RT" : "Curve");
            g.drawFittedText (subText, regionLabelArea.toNearestInt(), juce::Justification::centredRight, 1, 0.7f);
        }

        // Graph canvas background
        PluginChrome::paintDeckCard (g, graphArea, s);

        phraseHits.clear();
        auto plot = graphArea.reduced (scf (10.0f), scf (8.0f));
        auto phraseStrip = plot.removeFromTop (scf (24.0f));
        auto metricsBar = plot.removeFromBottom (scf (20.0f));
        plot.reduce (0.0f, scf (3.0f));

        // Horizontal 0 dB and +-maxUp/maxDown guide lines
        const float maxRange = std::max (4.0f, std::max (static_cast<float> (maxUpKnob.getValue()), static_cast<float> (maxDownKnob.getValue())) + 1.0f);
        auto dbToY = [&] (float db) -> float
        {
            const float norm = 0.5f - (db / (2.0f * maxRange));
            return plot.getY() + std::clamp (norm, 0.0f, 1.0f) * plot.getHeight();
        };

        const float yZero = dbToY (0.0f);
        g.setColour (colour::hairline);
        g.drawHorizontalLine (juce::roundToInt (yZero), plot.getX(), plot.getRight());
        g.setColour (colour::success.withAlpha (0.30f));
        g.drawHorizontalLine (juce::roundToInt (dbToY (static_cast<float> (maxUpKnob.getValue()))), plot.getX(), plot.getRight());
        g.setColour (colour::warning.withAlpha (0.30f));
        g.drawHorizontalLine (juce::roundToInt (dbToY (-static_cast<float> (maxDownKnob.getValue()))), plot.getX(), plot.getRight());

        g.setFont (monoFont (scf (9.5f)));
        g.setColour (colour::textFaint);
        g.drawText ("+" + juce::String (maxUpKnob.getValue(), 1) + " dB",
                    juce::Rectangle<float> (plot.getX(), dbToY (static_cast<float> (maxUpKnob.getValue())) - scf (12.0f), scf (64.0f), scf (12.0f)).toNearestInt(),
                    juce::Justification::centredLeft, false);
        g.drawText ("-" + juce::String (maxDownKnob.getValue(), 1) + " dB",
                    juce::Rectangle<float> (plot.getX(), dbToY (-static_cast<float> (maxDownKnob.getValue())), scf (64.0f), scf (12.0f)).toNearestInt(),
                    juce::Justification::centredLeft, false);

        if (! analysis.valid || analysis.frames.empty())
        {
            g.setColour (colour::textDim);
            g.setFont (font (scf (12.0f)));
            const auto hint = statusMessage.isNotEmpty()
                                  ? statusMessage
                                  : "Pick a lead-free Backing Bus and click Analyze to build an editable phrase ride curve, or switch to Real-Time Ride.";
            g.drawFittedText (hint, plot.reduced (scf (16.0f), scf (8.0f)).toNearestInt(), juce::Justification::centred, 3);
        }
        else
        {
            const double t0 = analysis.regionStartSec;
            const double span = std::max (0.01, analysis.regionEndSec - t0);
            auto timeToX = [&] (double t) -> float
            {
                return plot.getX() + static_cast<float> (std::clamp ((t - t0) / span, 0.0, 1.0)) * plot.getWidth();
            };

            // Shade breath-protected frames softly
            g.setColour (colour::warning.withAlpha (0.14f));
            for (size_t i = 0; i < analysis.frames.size(); ++i)
            {
                if (! analysis.frames[i].isBreath)
                    continue;
                const float x0 = timeToX (analysis.frames[i].timeSec);
                const float x1 = i + 1 < analysis.frames.size() ? timeToX (analysis.frames[i + 1].timeSec) : x0 + 2.0f;
                g.fillRect (juce::Rectangle<float> (x0, plot.getY(), std::max (1.5f, x1 - x0), plot.getHeight()));
            }

            // Phrase pills + subtle accepted shading
            for (size_t i = 0; i < analysis.phrases.size(); ++i)
            {
                const auto& ph = analysis.phrases[i];
                const float x0 = timeToX (ph.startSec);
                const float x1 = std::max (x0 + scf (24.0f), timeToX (ph.endSec));
                if (ph.accepted)
                {
                    g.setColour (colour::accent.withAlpha (0.08f));
                    g.fillRect (juce::Rectangle<float> (x0, plot.getY(), x1 - x0, plot.getHeight()));
                }
                const auto pill = juce::Rectangle<float> (x0, phraseStrip.getY() + scf (2.0f),
                                                          std::min (x1 - x0 - scf (2.0f), scf (78.0f)),
                                                          phraseStrip.getHeight() - scf (4.0f));
                if (pill.getWidth() >= scf (22.0f))
                {
                    phraseHits.push_back ({ static_cast<int> (i), pill });
                    g.setColour (ph.accepted ? colour::accent.withAlpha (0.24f) : colour::control);
                    g.fillRoundedRectangle (pill, scf (4.0f));
                    g.setColour (ph.accepted ? colour::accent : colour::line);
                    g.drawRoundedRectangle (pill, scf (4.0f), 1.0f);
                    g.setColour (ph.accepted ? colour::text : colour::textFaint);
                    g.setFont (monoFont (scf (9.5f)));
                    g.drawText ("P" + juce::String (ph.id) + (ph.accepted ? " ON" : " OFF"),
                                pill.toNearestInt(), juce::Justification::centred, true);
                }
            }

            // Vocal & backing traces mapped to bottom band
            auto levelToY = [&] (float db) -> float
            {
                const float norm = std::clamp ((db + 60.0f) / 60.0f, 0.0f, 1.0f);
                return plot.getBottom() - norm * plot.getHeight() * 0.85f;
            };
            juce::Path vocalPath, musicPath;
            bool vStarted = false, mStarted = false;
            const size_t step = std::max<size_t> (1, analysis.frames.size() / 240);
            for (size_t i = 0; i < analysis.frames.size(); i += step)
            {
                const auto& fr = analysis.frames[i];
                const float x = timeToX (fr.timeSec);
                const float vy = levelToY (fr.vocalDb);
                if (! vStarted) { vocalPath.startNewSubPath (x, vy); vStarted = true; }
                else vocalPath.lineTo (x, vy);

                if (analysis.hasActiveBacking)
                {
                    const float my = levelToY (fr.musicDb);
                    if (! mStarted) { musicPath.startNewSubPath (x, my); mStarted = true; }
                    else musicPath.lineTo (x, my);
                }
            }
            if (analysis.hasActiveBacking)
            {
                g.setColour (colour::band2.withAlpha (0.45f));
                g.strokePath (musicPath, juce::PathStrokeType (1.1f));
            }
            g.setColour (colour::textDim.withAlpha (0.55f));
            g.strokePath (vocalPath, juce::PathStrokeType (1.1f));

            // Ride curve overlay (exact curve that Preview & Apply use)
            if (! currentCurve.empty())
            {
                juce::Path ridePath;
                for (size_t i = 0; i < currentCurve.size(); ++i)
                {
                    const float x = timeToX (currentCurve[i].timeSec);
                    const float y = dbToY (currentCurve[i].gainDb);
                    if (i == 0) ridePath.startNewSubPath (x, y);
                    else ridePath.lineTo (x, y);
                }
                g.setColour (previewOn ? colour::warning : colour::accent);
                g.strokePath (ridePath, juce::PathStrokeType (scf (2.0f)));
            }

            // Metrics summary bar
            g.setColour (colour::textDim);
            g.setFont (monoFont (scf (10.0f)));
            const auto summary = (analysis.hasActiveBacking
                                      ? ("Voice/Music: " + formatDb (analysis.voicedRelDbBefore) + " -> " + formatDb (analysis.voicedRelDbAfter))
                                      : ("Solo Anchor: " + formatDb (analysis.soloAnchorDb, false)))
                                 + "  |  Spread: " + juce::String (analysis.voicedSpreadBeforeDb, 1)
                                 + " -> " + juce::String (analysis.voicedSpreadAfterDb, 1) + " dB"
                                 + "  |  Ride: +" + juce::String (analysis.maxUpAppliedDb, 1)
                                 + " / -" + juce::String (analysis.maxDownAppliedDb, 1) + " dB"
                                 + "  |  Gap lift: " + juce::String (analysis.gapMaxUpwardDb, 2) + " dB";
            g.drawText (summary, metricsBar.toNearestInt(), juce::Justification::centredLeft, true);
        }

        // Bottom knob deck card & live value readouts
        PluginChrome::paintDeckCard (g, bottomDeckArea, s);
        auto bottom = bottomDeckArea.reduced (scf (8.0f), scf (6.0f));
        auto rightCol = rightColArea;

        constexpr int knobCols = 7;
        const char* labels[knobCols] = { "TARGET", "MAX UP", "MAX DOWN", "SENSITIVITY", "SMOOTHING", "PAUSE HOLD", "RIDE GAIN" };
        ui::Knob* knobs[knobCols] = { &targetKnob, &maxUpKnob, &maxDownKnob, &sensitivityKnob, &smoothingKnob, &pauseThreshKnob, &rideGainKnob };
        const float colW = bottom.getWidth() / static_cast<float> (knobCols);

        for (int i = 0; i < knobCols; ++i)
        {
            auto cell = bottom.removeFromLeft (colW);
            g.setColour (colour::textDim);
            g.setFont (font (scf (10.0f), Weight::medium));
            g.drawText (labels[i], cell.removeFromTop (scf (16.0f)).toNearestInt(), juce::Justification::centred, true);

            const float v = static_cast<float> (knobs[i]->getValue());
            juce::String valStr;
            if (i == 0 || i == 6)      valStr = formatDb (v, true);
            else if (i == 1)           valStr = "+" + juce::String (v, 1) + " dB";
            else if (i == 2)           valStr = "-" + juce::String (v, 1) + " dB";
            else if (i == 3)           valStr = juce::String (juce::roundToInt (v)) + "%";
            else if (i == 4)           valStr = juce::String (juce::roundToInt (v)) + " ms";
            else                       valStr = juce::String (v, 0) + " dB";

            PluginChrome::paintKnobReadout (g, cell.removeFromBottom (scf (21.0f)).toNearestInt(), valStr, s);
        }

        // Right column live bipolar ride meter + state badges
        rightCol.removeFromTop (scf (24.0f + 5.0f + 24.0f + 6.0f));
        auto meterCard = rightCol.removeFromTop (scf (54.0f));
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (meterCard, scf (5.0f));
        g.setColour (colour::line);
        g.drawRoundedRectangle (meterCard, scf (5.0f), 1.0f);

        auto mInner = meterCard.reduced (scf (8.0f), scf (5.0f));
        auto mTop = mInner.removeFromTop (scf (16.0f));
        g.setColour (colour::textDim);
        g.setFont (font (scf (9.5f), Weight::medium));
        g.drawText ("LIVE RIDE", mTop.toNearestInt(), juce::Justification::centredLeft, false);
        g.setColour (colour::text);
        g.setFont (monoFont (scf (10.5f)));
        g.drawText (formatDb (tel.appliedGainDb), mTop.toNearestInt(), juce::Justification::centredRight, false);

        auto barRect = mInner.removeFromTop (scf (12.0f)).reduced (0.0f, scf (2.0f));
        g.setColour (colour::control);
        g.fillRoundedRectangle (barRect, scf (3.0f));
        const float midX = barRect.getCentreX();
        const float normGain = std::clamp (tel.appliedGainDb / 12.0f, -1.0f, 1.0f);
        const float halfW = barRect.getWidth() * 0.5f;
        if (normGain >= 0.0f)
        {
            g.setColour (colour::success);
            g.fillRoundedRectangle (midX, barRect.getY(), halfW * normGain, barRect.getHeight(), scf (2.0f));
        }
        else
        {
            g.setColour (colour::warning);
            g.fillRoundedRectangle (midX + halfW * normGain, barRect.getY(), halfW * (-normGain), barRect.getHeight(), scf (2.0f));
        }
        g.setColour (colour::text);
        g.drawVerticalLine (juce::roundToInt (midX), barRect.getY(), barRect.getBottom());

        auto badgeRow = mInner.removeFromBottom (scf (14.0f));
        g.setFont (monoFont (scf (9.0f)));
        const juce::String badge = tel.breathGuarded ? "BREATH GUARD"
                                 : (tel.holdingPause ? "PAUSE HOLD"
                                                     : (tel.realTimeActive ? (tel.hasSidechain ? "RT SIDECHAIN" : "RT SOLO")
                                                                           : "CURVE MODE"));
        g.setColour (tel.breathGuarded ? colour::warning : (tel.holdingPause ? colour::textFaint : colour::accent));
        g.drawText (badge, badgeRow.toNearestInt(), juce::Justification::centredLeft, true);

        if (statusMessage.isNotEmpty())
        {
            g.setColour (colour::textFaint);
            g.setFont (font (scf (9.5f)));
            g.drawText (statusMessage, rightCol.removeFromBottom (scf (16.0f)).toNearestInt(), juce::Justification::centredLeft, true);
        }
    }
}
