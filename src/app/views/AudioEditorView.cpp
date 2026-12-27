#include "AudioEditorView.h"
#include "TempoImportDialog.h"

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int toolbarHeight = 36;
        constexpr int spectralBarHeight = 34;
        constexpr int freqAxisWidth = 52;
        constexpr int rulerHeight = 20;
        constexpr int footerHeight = 22;
        constexpr double minViewSeconds = 0.01;

        /** A step for ruler ticks that leaves at least `minPixels` between labels. */
        double rulerStep (double secondsPerPixel, double minPixels)
        {
            for (const auto step : { 0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0 })
                if (step / secondsPerPixel >= minPixels)
                    return step;
            return 600.0;
        }

        juce::String timeText (double seconds, double step)
        {
            if (step >= 1.0)
                return formatSeconds (seconds).upToLastOccurrenceOf (".", false, false);
            return step >= 0.1 ? juce::String (seconds, 1) + " s" : juce::String (seconds, 3) + " s";
        }
    }

    AudioEditorView::AudioEditorView (Studio& s) : studio (s)
    {
        setWantsKeyboardFocus (true);

        clipLabel.setFont (font (type::label, Weight::medium));
        clipLabel.setColour (juce::Label::textColourId, colour::textDim);
        clipLabel.setMinimumHorizontalScale (0.8f);
        addAndMakeVisible (clipLabel);

        const auto setup = [this] (juce::TextButton& b, const juce::String& tip, std::function<void()> action)
        {
            b.setTooltip (tip);
            b.onClick = std::move (action);
            b.setWantsKeyboardFocus (false);
            addAndMakeVisible (b);
        };
        setup (cutButton, "Copy the selection, then delete it (Ctrl+X)", [this] { cut(); });
        setup (copyButton, "Copy the selection (Ctrl+C)", [this] { copy(); });
        setup (pasteButton, "Insert the copied audio at the cursor (Ctrl+V)", [this] { paste(); });
        setup (deleteButton, "Delete the selection; later audio moves up (Delete)", [this] { run (AudioEdit::remove); });
        setup (silenceButton, "Replace the selection with silence, keeping the timing", [this] { run (AudioEdit::silence); });
        setup (cropButton, "Keep only the selection", [this] { run (AudioEdit::crop); });
        setup (fadeInButton, "Fade the selection up from silence", [this] { run (AudioEdit::fadeIn); });
        setup (fadeOutButton, "Fade the selection down to silence", [this] { run (AudioEdit::fadeOut); });
        setup (normalizeButton, "Raise or lower the selection so its loudest peak hits a level", [this] { showNormalizeMenu(); });
        setup (reverseButton, "Play the selection backwards", [this] { run (AudioEdit::reverse); });
        setup (invertButton, "Flip the polarity of the selection (fixes a mic that cancels another)", [this] { run (AudioEdit::invert); });
        setup (gainButton, "Make the selection louder or quieter", [this] { showGainMenu(); });
        setup (fitButton, "Show the whole clip (double-click selects it all)", [this] { zoomToFit(); repaint(); });
        setup (processButton, "Insert silence, swap channels, mix to mono, remove DC offset, crossfade a join", [this] { showProcessMenu(); });
        setup (clipButton, "Clip gain, baking, reverse, loop and tempo matching", [this] { showClipMenu(); });
        setup (playButton, "Play from the cursor or the selection start; again to stop (Space plays the song)", [this] { togglePlay(); });
        setup (splitButton, "Left and right: show left and right as separate lanes", [this]
        {
            splitChannels = ! splitChannels;
            splitButton.setToggleState (splitChannels, juce::dontSendNotification);
            repaint();
        });
        splitButton.setClickingTogglesState (false);

        setup (spectralButton, "Toggle zoomable Spectrogram & Spectral Repair (F02)", [this]
        {
            spectralMode = ! spectralMode;
            if (spectralMode)
            {
                if (deReverbMode) { deReverbMode = false; deReverbButton.setToggleState (false, juce::dontSendNotification); stopDeReverbPreview(); }
                if (mouthMode)    { mouthMode = false;    mouthButton.setToggleState (false, juce::dontSendNotification);    stopMouthPreview(); }
            }
            spectralButton.setToggleState (spectralMode, juce::dontSendNotification);
            if (! spectralMode)
                stopSpectralPreview();
            resized();
            updateButtons();
            repaint();
        });
        spectralButton.setClickingTogglesState (false);

        setup (deReverbButton, "Toggle Mr DeReverb room-tail reduction panel (F04)", [this]
        {
            deReverbMode = ! deReverbMode;
            if (deReverbMode)
            {
                if (spectralMode) { spectralMode = false; spectralButton.setToggleState (false, juce::dontSendNotification); stopSpectralPreview(); }
                if (mouthMode)    { mouthMode = false;    mouthButton.setToggleState (false, juce::dontSendNotification);    stopMouthPreview(); }
            }
            deReverbButton.setToggleState (deReverbMode, juce::dontSendNotification);
            if (! deReverbMode)
                stopDeReverbPreview();
            else
                estimateDeReverb();
            resized();
            updateButtons();
            repaint();
        });
        deReverbButton.setClickingTogglesState (false);

        setup (mouthButton, "Toggle Mouth Click & Plosive Repair review panel (F05)", [this]
        {
            mouthMode = ! mouthMode;
            if (mouthMode)
            {
                if (spectralMode) { spectralMode = false; spectralButton.setToggleState (false, juce::dontSendNotification); stopSpectralPreview(); }
                if (deReverbMode) { deReverbMode = false; deReverbButton.setToggleState (false, juce::dontSendNotification); stopDeReverbPreview(); }
            }
            mouthButton.setToggleState (mouthMode, juce::dontSendNotification);
            if (! mouthMode)
                stopMouthPreview();
            else
                scanMouthEvents();
            resized();
            updateButtons();
            repaint();
        });
        mouthButton.setClickingTogglesState (false);

        setup (mouthScanBtn, "Scan clip for suspected mouth clicks and P/B plosives", [this] { scanMouthEvents(); });
        setup (mouthPrevEvBtn, "Select previous detected click/plosive marker", [this]
        {
            if (! mouthEvents.empty())
                selectMouthEvent (selectedMouthIdx <= 0 ? static_cast<int> (mouthEvents.size()) - 1 : selectedMouthIdx - 1);
        });
        setup (mouthNextEvBtn, "Select next detected click/plosive marker", [this]
        {
            if (! mouthEvents.empty())
                selectMouthEvent ((selectedMouthIdx + 1) % static_cast<int> (mouthEvents.size()));
        });
        setup (mouthToggleBtn, "Accept or skip/reject the currently selected marker (rejected events stay untouched)", [this]
        {
            toggleCurrentMouthEventAccepted();
        });
        setup (mouthPreviewBtn, "Preview before/after repair for accepted markers (original recording untouched)", [this]
        {
            if (mouthPreviewActive && ! mouthPreviewRemoved)
                stopMouthPreview();
            else
                previewMouthRepair (false);
        });
        setup (mouthRemBtn, "Audition ONLY the removed click/plosive artifacts (dry - processed)", [this]
        {
            if (mouthPreviewActive && mouthPreviewRemoved)
                stopMouthPreview();
            else
                previewMouthRepair (true);
        });
        setup (mouthApplyOneBtn, "Repair only the currently selected marker (1 Undo step)", [this] { applyMouthRepair (true); });
        setup (mouthApplyAllBtn, "Repair all accepted markers together in 1 single Undo step", [this] { applyMouthRepair (false); });

        for (const int pct : { 25, 40, 50, 65, 80, 100 })
            deRevRedBox.addItem ("Reduction: " + juce::String (pct) + "%", pct);
        deRevRedBox.setSelectedId (50, juce::dontSendNotification); // Conservative 50% default
        deRevRedBox.setTooltip ("Room tail reduction strength (defaults conservative; dry/uncertain material stays unchanged)");
        deRevRedBox.onChange = [this] { stopDeReverbPreview(); };
        deRevRedBox.setWantsKeyboardFocus (false);
        addAndMakeVisible (deRevRedBox);

        for (const int pct : { 0, 15, 30, 50, 75 })
            deRevDryBox.addItem ("Dry blend: " + juce::String (pct) + "%", pct + 1);
        deRevDryBox.setSelectedId (16, juce::dontSendNotification); // 15% default dry blend
        deRevDryBox.setTooltip ("Dry blend: dry signal blended back for natural room cohesion");
        deRevDryBox.onChange = [this] { stopDeReverbPreview(); };
        deRevDryBox.setWantsKeyboardFocus (false);
        addAndMakeVisible (deRevDryBox);

        setup (deRevEstBtn, "Estimate room decay (RT60) on the selected range or clip", [this] { estimateDeReverb(); });
        setup (deRevPrevBtn, "Preview Mr DeReverb before applying (original recording untouched)", [this]
        {
            if (deReverbPreviewActive && ! deReverbPreviewRemoved)
                stopDeReverbPreview();
            else
                previewDeReverb (false);
        });
        setup (deRevRemBtn, "Audition ONLY the removed room tail (dry - processed)", [this]
        {
            if (deReverbPreviewActive && deReverbPreviewRemoved)
                stopDeReverbPreview();
            else
                previewDeReverb (true);
        });
        setup (deRevApplyBtn, "Apply Mr DeReverb non-destructively (new WAV, 1-step Undo)", [this] { applyDeReverb(); });

        specToolBox.addItem ("Select: Rect", 1);
        specToolBox.addItem ("Select: Freehand", 2);
        specToolBox.setSelectedId (1, juce::dontSendNotification);
        specToolBox.setTooltip ("Spectral selection: draw a rectangular or freehand time-frequency selection on the spectrogram");
        specToolBox.onChange = [this]
        {
            specTool = specToolBox.getSelectedId() == 2 ? dsp::spectralRepair::SelectionShape::freehand
                                                        : dsp::spectralRepair::SelectionShape::rectangle;
        };
        specToolBox.setWantsKeyboardFocus (false);
        addAndMakeVisible (specToolBox);

        specOpBox.addItem ("Op: Attenuate", 1);
        specOpBox.addItem ("Op: Isolate", 2);
        specOpBox.addItem ("Op: Repair (Interpolate)", 3);
        specOpBox.setSelectedId (1, juce::dontSendNotification);
        specOpBox.setTooltip ("Repair mode: attenuate reduces selected bins; Isolate keeps them; Repair interpolates from clean neighbors");
        specOpBox.onChange = [this] { stopSpectralPreview(); updateButtons(); };
        specOpBox.setWantsKeyboardFocus (false);
        addAndMakeVisible (specOpBox);

        specAttenBox.addItem ("Amount: -6 dB", 6);
        specAttenBox.addItem ("Amount: -12 dB", 12);
        specAttenBox.addItem ("Amount: -24 dB", 24);
        specAttenBox.addItem ("Amount: -36 dB", 36);
        specAttenBox.addItem ("Amount: -48 dB", 48);
        specAttenBox.setSelectedId (24, juce::dontSendNotification);
        specAttenBox.setTooltip ("Reduction: attenuation depth for Attenuate / Isolate");
        specAttenBox.onChange = [this] { stopSpectralPreview(); };
        specAttenBox.setWantsKeyboardFocus (false);
        addAndMakeVisible (specAttenBox);

        specFeatherBox.addItem ("Feather: 0 ms", 1);
        specFeatherBox.addItem ("Feather: 12 ms", 12);
        specFeatherBox.addItem ("Feather: 30 ms", 30);
        specFeatherBox.addItem ("Feather: 60 ms", 60);
        specFeatherBox.setSelectedId (12, juce::dontSendNotification);
        specFeatherBox.setTooltip ("Edge feather: smooth time & frequency edge feathering to prevent boundary clicks");
        specFeatherBox.onChange = [this] { stopSpectralPreview(); repaint(); };
        specFeatherBox.setWantsKeyboardFocus (false);
        addAndMakeVisible (specFeatherBox);

        setup (specPreviewBtn, "Preview the spectral operation before applying (original audio stays untouched)", [this]
        {
            if (specPreviewActive && ! specPreviewRemoved)
                stopSpectralPreview();
            else
                previewSpectral (false);
        });
        setup (specRemovedBtn, "Monitor ONLY the sound being removed (delta audition)", [this]
        {
            if (specPreviewActive && specPreviewRemoved)
                stopSpectralPreview();
            else
                previewSpectral (true);
        });
        setup (specApplyBtn, "Apply the spectral repair non-destructively (new WAV, 1-step Undo)", [this] { applySpectral(); });
        setup (specClearBtn, "Clear spectral selection and stop preview", [this] { clearSpectralSelection(); });

        snapBox.addItem ("Snap: off", 1);
        snapBox.addItem ("Snap: 1/4 beat", 2);
        snapBox.addItem ("Snap: 1/2 beat", 3);
        snapBox.addItem ("Snap: beat", 4);
        snapBox.addItem ("Snap: bar", 5);
        snapBox.setSelectedId (1, juce::dontSendNotification);
        snapBox.setTooltip ("Snap to grid: snap the selection to the song's grid (hold Alt to drag freely)");
        snapBox.setWantsKeyboardFocus (false);
        addAndMakeVisible (snapBox);

        curveBox.addItem ("Curve: smooth", 1);
        curveBox.addItem ("Curve: linear", 2);
        curveBox.addItem ("Curve: fast", 3);
        curveBox.addItem ("Curve: slow", 4);
        curveBox.setSelectedId (1, juce::dontSendNotification);
        curveBox.setTooltip ("Fade shape: shape of Fade in and Fade out");
        curveBox.onChange = [this]
        {
            static constexpr FadeCurve curves[] { FadeCurve::smooth, FadeCurve::linear, FadeCurve::fast, FadeCurve::slow };
            curve = curves[juce::jlimit (0, 3, curveBox.getSelectedId() - 1)];
        };
        curveBox.setWantsKeyboardFocus (false);
        addAndMakeVisible (curveBox);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    AudioEditorView::~AudioEditorView()
    {
        stopSpectralPreview();
        stopDeReverbPreview();
        stopMouthPreview();
        studio.removeListener (this);
    }

    model::Clip* AudioEditorView::clip() const
    {
        auto* c = studio.project().findClip (clipId);
        return c != nullptr && c->kind == model::ClipKind::audio ? c : nullptr;
    }

    double AudioEditorView::clipSeconds() const
    {
        const auto* c = clip();
        return c != nullptr ? studio.project().secondsBetween (c->startBeat, c->endBeat()) : 0.0;
    }

    void AudioEditorView::refresh()
    {
        // Follow the arrangement's selection when it is an audio clip.
        const auto selected = studio.selectedClip();
        if (const auto* c = studio.project().findClip (selected); c != nullptr && c->kind == model::ClipKind::audio && selected != clipId)
        {
            clipId = selected;
            selFrom = selTo = anchor = 0.0;
            zoomToFit();
        }

        const auto* c = clip();
        // Invalidate stale spectral selection automatically if clip's audioFile changed
        if (c == nullptr || (! specSelSourceFile.empty() && specSelSourceFile != c->audioFile))
        {
            stopSpectralPreview();
            specSelLowHz = specSelHighHz = 0.0f;
            specPolygon.clear();
            specSelSourceFile.clear();
            specSelRevision = 0;
        }
        if (c == nullptr || (! deReverbEstimateFile.empty() && deReverbEstimateFile != c->audioFile))
        {
            stopDeReverbPreview();
            deReverbEstimate = {};
            deReverbEstimateFile.clear();
            deReverbStatus.clear();
        }
        if (c == nullptr || (! mouthScanFile.empty() && mouthScanFile != c->audioFile))
        {
            stopMouthPreview();
            mouthEvents.clear();
            mouthScanFile.clear();
            selectedMouthIdx = -1;
            mouthStatus.clear();
        }
        const auto length = clipSeconds();
        selFrom = juce::jlimit (0.0, length, selFrom);
        selTo = juce::jlimit (0.0, length, selTo);
        if (viewStart + viewLength > length + 1.0e-9)
        {
            viewLength = std::min (viewLength, std::max (minViewSeconds, length));
            viewStart = std::max (0.0, length - viewLength);
        }

        if (c != nullptr)
        {
            model::Track* owner = nullptr;
            (void) studio.project().findClip (clipId, &owner);
            const auto file = juce::File (juce::String::fromUTF8 (c->audioFile.c_str()));
            updateFileInfo();
            const auto bpm = c->sourceBpm > 0.0 ? juce::String (c->sourceBpm, 1) + " BPM, matched to " + juce::String (studio.project().tempoAt (c->startBeat), 1)
                                                : juce::String (studio.project().tempoAt (c->startBeat), 1) + " BPM";
            const auto shownFile = c->sourceBpm > 0.0 ? juce::File (juce::String::fromUTF8 (c->tempoSourceFile.c_str())) : file;
            clipLabel.setText ((owner != nullptr ? juce::String::fromUTF8 (owner->name.c_str()) + "  /  " : juce::String())
                                   + shownFile.getFileName()
                                   + (fileInfo.isNotEmpty() ? "   " + fileInfo : juce::String())
                                   + "   " + bpm + ", " + juce::String (c->lengthBeats, 2) + " beats, " + formatSeconds (clipSeconds())
                                   + (c->loop ? ", loops" : ""),
                               juce::dontSendNotification);
            clipLabel.setTooltip ("File " + file.getFullPathName() + (fileSeconds > 0.0 ? "\nFile length " + juce::String (fileSeconds, 3) + " s" : juce::String()));
        }
        else
        {
            clipLabel.setText ("No audio clip", juce::dontSendNotification);
        }
        emptyText = "Double-click an audio clip in the arrangement (or right-click it and choose Edit audio) to edit its sound here.";
        if (c != nullptr && c->takeGroup != model::invalidId)
            emptyText = "This clip is part of a comp. Flatten its takes in the Takes tab before editing the audio.";
        updateButtons();
        repaint();
    }

    void AudioEditorView::updateButtons()
    {
        const auto* c = clip();
        const bool editable = c != nullptr && c->takeGroup == model::invalidId;
        const bool range = editable && hasRange();
        for (auto* b : { &cutButton, &copyButton, &deleteButton, &silenceButton, &cropButton, &fadeInButton, &fadeOutButton,
                         &normalizeButton, &reverseButton, &invertButton, &gainButton })
            b->setEnabled (range);
        pasteButton.setEnabled (editable && studio.canPasteAudio());
        fitButton.setEnabled (c != nullptr);
        curveBox.setEnabled (range);
        processButton.setEnabled (editable);
        clipButton.setEnabled (editable);
        for (auto* comp : std::initializer_list<juce::Component*> { &cutButton, &copyButton, &pasteButton, &deleteButton, &silenceButton,
                                                                    &cropButton, &fadeInButton, &fadeOutButton, &normalizeButton,
                                                                    &reverseButton, &invertButton, &gainButton, &fitButton, &curveBox,
                                                                    &processButton, &clipButton, &playButton, &splitButton, &spectralButton, &deReverbButton, &mouthButton, &snapBox })
            comp->setVisible (c != nullptr);

        const bool showSpec = (c != nullptr && spectralMode);
        const bool hasSpecSel = editable && hasSpectralSelection();
        for (auto* comp : std::initializer_list<juce::Component*> { &specToolBox, &specOpBox, &specAttenBox, &specFeatherBox,
                                                                    &specPreviewBtn, &specRemovedBtn, &specApplyBtn, &specClearBtn })
            comp->setVisible (showSpec);
        specAttenBox.setEnabled (showSpec && specOpBox.getSelectedId() != 3);
        specPreviewBtn.setEnabled (showSpec && hasSpecSel);
        specRemovedBtn.setEnabled (showSpec && hasSpecSel);
        specApplyBtn.setEnabled (showSpec && hasSpecSel);
        specClearBtn.setEnabled (showSpec && (hasSpecSel || specPreviewActive));
        specPreviewBtn.setButtonText (specPreviewActive && ! specPreviewRemoved ? "Stop Prev" : "Preview");
        specRemovedBtn.setButtonText (specPreviewActive && specPreviewRemoved ? "Stop Rem" : "Removed");

        const bool showDeRev = (c != nullptr && deReverbMode);
        for (auto* comp : std::initializer_list<juce::Component*> { &deRevRedBox, &deRevDryBox, &deRevEstBtn,
                                                                    &deRevPrevBtn, &deRevRemBtn, &deRevApplyBtn })
            comp->setVisible (showDeRev);
        deRevEstBtn.setEnabled (showDeRev && editable);
        deRevPrevBtn.setEnabled (showDeRev && editable);
        deRevRemBtn.setEnabled (showDeRev && editable);
        deRevApplyBtn.setEnabled (showDeRev && editable);
        deRevPrevBtn.setButtonText (deReverbPreviewActive && ! deReverbPreviewRemoved ? "Stop Prev" : "Preview");
        deRevRemBtn.setButtonText (deReverbPreviewActive && deReverbPreviewRemoved ? "Stop Rem" : "Removed");

        const bool showMouth = (c != nullptr && mouthMode);
        int acceptedCount = 0;
        for (const auto& ev : mouthEvents)
            if (ev.accepted) ++acceptedCount;
        const bool hasSelEv = selectedMouthIdx >= 0 && selectedMouthIdx < static_cast<int> (mouthEvents.size());
        for (auto* comp : std::initializer_list<juce::Component*> { &mouthScanBtn, &mouthPrevEvBtn, &mouthNextEvBtn, &mouthToggleBtn,
                                                                    &mouthPreviewBtn, &mouthRemBtn, &mouthApplyOneBtn, &mouthApplyAllBtn })
            comp->setVisible (showMouth);
        mouthScanBtn.setEnabled (showMouth && editable);
        mouthPrevEvBtn.setEnabled (showMouth && ! mouthEvents.empty());
        mouthNextEvBtn.setEnabled (showMouth && ! mouthEvents.empty());
        mouthToggleBtn.setEnabled (showMouth && hasSelEv);
        mouthToggleBtn.setButtonText (hasSelEv && mouthEvents[static_cast<size_t> (selectedMouthIdx)].accepted ? "Skip" : "Accept");
        mouthPreviewBtn.setEnabled (showMouth && editable && acceptedCount > 0);
        mouthRemBtn.setEnabled (showMouth && editable && acceptedCount > 0);
        mouthApplyOneBtn.setEnabled (showMouth && editable && hasSelEv);
        mouthApplyAllBtn.setEnabled (showMouth && editable && acceptedCount > 0);
        mouthPreviewBtn.setButtonText (mouthPreviewActive && ! mouthPreviewRemoved ? "Stop Prev" : "Preview");
        mouthRemBtn.setButtonText (mouthPreviewActive && mouthPreviewRemoved ? "Stop Rem" : "Removed");
        mouthApplyAllBtn.setButtonText ("Apply (" + juce::String (acceptedCount) + ")");
    }

    bool AudioEditorView::hasSpectralSelection() const noexcept
    {
        const auto* c = clip();
        if (c == nullptr || (! specSelSourceFile.empty() && specSelSourceFile != c->audioFile))
            return false;
        if (specTool == dsp::spectralRepair::SelectionShape::freehand && specPolygon.size() >= 3)
            return true;
        return hasRange() && std::abs (specSelHighHz - specSelLowHz) > 5.0f;
    }

    void AudioEditorView::openSpectralRepairForPreview (double fromSeconds, double toSeconds, float lowHz, float highHz)
    {
        spectralMode = true;
        spectralButton.setToggleState (true, juce::dontSendNotification);
        specTool = dsp::spectralRepair::SelectionShape::rectangle;
        specToolBox.setSelectedId (1, juce::dontSendNotification);
        selFrom = std::min (fromSeconds, toSeconds);
        selTo = std::max (fromSeconds, toSeconds);
        specSelLowHz = std::min (lowHz, highHz);
        specSelHighHz = std::max (lowHz, highHz);
        specPolygon.clear();
        if (const auto* c = clip())
        {
            specSelSourceFile = c->audioFile;
            specSelRevision = studio.project().revision();
        }
        specStatus = "Rect " + juce::String (selFrom, 2) + "-" + juce::String (selTo, 2) + " s | "
                     + juce::String (juce::roundToInt (specSelLowHz)) + "-" + juce::String (juce::roundToInt (specSelHighHz)) + " Hz";
        resized();
        rebuildSpectrogramImage();
        updateButtons();
        repaint();
    }

    bool AudioEditorView::hasRange() const noexcept
    {
        return std::abs (selTo - selFrom) > 1.0e-4;
    }

    void AudioEditorView::setSelection (double fromSeconds, double toSeconds)
    {
        selFrom = std::min (fromSeconds, toSeconds);
        selTo = std::max (fromSeconds, toSeconds);
        anchor = selFrom;
        refresh();
    }

    void AudioEditorView::zoomToFit()
    {
        viewStart = 0.0;
        viewLength = std::max (minViewSeconds, clipSeconds());
        specMinHz = 40.0f;
        specMaxHz = 20000.0f;
    }

    juce::Rectangle<int> AudioEditorView::toolbarArea() const
    {
        return getLocalBounds().withTrimmedTop (headerBarHeight).removeFromTop (toolbarHeight);
    }

    juce::Rectangle<int> AudioEditorView::spectralBarArea() const
    {
        if (! spectralMode)
            return {};
        return getLocalBounds().withTrimmedTop (headerBarHeight + toolbarHeight).removeFromTop (spectralBarHeight);
    }

    juce::Rectangle<int> AudioEditorView::freqAxisArea() const
    {
        if (! spectralMode)
            return {};
        const auto top = headerBarHeight + toolbarHeight + spectralBarHeight + rulerHeight;
        return getLocalBounds().withTrimmedTop (top).withTrimmedBottom (footerHeight)
                               .reduced (space::lg, 0).removeFromLeft (freqAxisWidth);
    }

    juce::Rectangle<int> AudioEditorView::deReverbBarArea() const
    {
        if (! deReverbMode)
            return {};
        return getLocalBounds().withTrimmedTop (headerBarHeight + toolbarHeight).removeFromTop (spectralBarHeight);
    }

    juce::Rectangle<int> AudioEditorView::mouthBarArea() const
    {
        if (! mouthMode)
            return {};
        return getLocalBounds().withTrimmedTop (headerBarHeight + toolbarHeight).removeFromTop (spectralBarHeight);
    }

    juce::Rectangle<int> AudioEditorView::waveArea() const
    {
        const auto extraTop = (spectralMode || deReverbMode || mouthMode) ? spectralBarHeight : 0;
        auto r = getLocalBounds().withTrimmedTop (headerBarHeight + toolbarHeight + extraTop + rulerHeight)
                                 .withTrimmedBottom (footerHeight)
                                 .reduced (space::lg, 0);
        if (spectralMode)
            r.removeFromLeft (freqAxisWidth);
        return r;
    }

    float AudioEditorView::yToHz (float y) const
    {
        const auto area = waveArea();
        const float normY = (y - static_cast<float> (area.getY())) / static_cast<float> (std::max (1, area.getHeight()));
        return dsp::spectralRepair::normYToHz (normY, specMinHz, specMaxHz);
    }

    float AudioEditorView::hzToY (float hz) const
    {
        const auto area = waveArea();
        const float normY = dsp::spectralRepair::hzToNormY (hz, specMinHz, specMaxHz);
        return static_cast<float> (area.getY()) + normY * static_cast<float> (area.getHeight());
    }

    double AudioEditorView::xToSeconds (float x) const
    {
        const auto area = waveArea();
        const auto t = (x - static_cast<float> (area.getX())) / static_cast<float> (std::max (1, area.getWidth()));
        return juce::jlimit (0.0, clipSeconds(), viewStart + static_cast<double> (t) * viewLength);
    }

    float AudioEditorView::secondsToX (double seconds) const
    {
        const auto area = waveArea();
        return static_cast<float> (area.getX()) + static_cast<float> ((seconds - viewStart) / viewLength) * static_cast<float> (area.getWidth());
    }

    void AudioEditorView::timerCallback()
    {
        playButton.setButtonText (studio.isPlaying() ? "Stop" : "Play");
        const auto beat = studio.playhead();
        if (isShowing() && clip() != nullptr && std::abs (beat - lastPlayhead) > 1.0e-4)
        {
            lastPlayhead = beat;
            repaint();
        }
    }

    void AudioEditorView::paint (juce::Graphics& g)
    {
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});
        const auto* c = clip();
        if (c == nullptr || c->takeGroup != model::invalidId)
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::body));
            g.drawFittedText (emptyText, getLocalBounds().withTrimmedTop (headerBarHeight).reduced (space::xl), juce::Justification::centred, 3);
            return;
        }

        auto& song = studio.project();
        const auto area = waveArea();
        const auto areaF = area.toFloat();
        const auto length = clipSeconds();

        g.setColour (colour::hairline);
        g.fillRect (toolbarArea().removeFromBottom (1));

        // Ruler: time from the clip's start.
        const auto ruler = juce::Rectangle<int> (area.getX(), area.getY() - rulerHeight, area.getWidth(), rulerHeight);
        const auto step = rulerStep (viewLength / std::max (1, area.getWidth()), 72.0);
        g.setFont (monoFont (type::caption));
        for (auto t = std::ceil (viewStart / step) * step; t <= viewStart + viewLength; t += step)
        {
            const auto x = secondsToX (t);
            g.setColour (colour::gridBar);
            g.fillRect (x, static_cast<float> (ruler.getBottom() - 6), 1.0f, 6.0f);
            g.setColour (colour::gridBeat);
            g.fillRect (x, areaF.getY(), 1.0f, areaF.getHeight());
            g.setColour (colour::textFaint);
            g.drawText (timeText (t, step), juce::Rectangle<float> (x + 3.0f, static_cast<float> (ruler.getY()), 70.0f, static_cast<float> (rulerHeight - 4)),
                        juce::Justification::centredLeft);
        }

        // The waveform or zoomable spectrogram (F02, ADR-0153).
        model::Track* owner = nullptr;
        (void) song.findClip (clipId, &owner);
        const auto tint = owner != nullptr ? contentColour (owner->colour) : colour::accent;
        g.setColour (colour::raised);
        g.fillRect (area);

        if (spectralMode)
        {
            g.setColour (colour::hairline);
            g.fillRect (spectralBarArea().removeFromBottom (1));

            // Draw logarithmic frequency axis along left edge
            const auto fAxis = freqAxisArea();
            g.setColour (colour::panel);
            g.fillRect (fAxis);
            g.setColour (colour::hairline);
            g.drawVerticalLine (fAxis.getRight() - 1, static_cast<float> (fAxis.getY()), static_cast<float> (fAxis.getBottom()));
            g.setFont (monoFont (type::caption));
            for (const float hz : { 50.0f, 100.0f, 250.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f })
            {
                if (hz < specMinHz * 1.02f || hz > specMaxHz * 0.98f)
                    continue;
                const float y = hzToY (hz);
                g.setColour (colour::gridBar.withAlpha (0.45f));
                g.drawHorizontalLine (juce::roundToInt (y), areaF.getX(), areaF.getRight());
                g.setColour (colour::textFaint);
                const auto lbl = hz >= 1000.0f ? juce::String (hz / 1000.0f, hz >= 10000.0f ? 0 : 1) + "k"
                                               : juce::String (juce::roundToInt (hz));
                g.drawText (lbl, juce::Rectangle<int> (fAxis.getX(), juce::roundToInt (y) - 7, fAxis.getWidth() - 6, 14),
                            juce::Justification::centredRight, false);
            }

            rebuildSpectrogramImage();
            if (specImage.isValid())
                g.drawImage (specImage, areaF, juce::RectanglePlacement::stretchToFit);

            // Draw spectral selection (Rect or Freehand polygon)
            if (specTool == dsp::spectralRepair::SelectionShape::freehand && specPolygon.size() >= 2)
            {
                juce::Path polyPath;
                for (size_t i = 0; i < specPolygon.size(); ++i)
                {
                    const float px = secondsToX (specPolygon[i].first);
                    const float py = hzToY (specPolygon[i].second);
                    if (i == 0) polyPath.startNewSubPath (px, py);
                    else polyPath.lineTo (px, py);
                }
                if (specPolygon.size() >= 3)
                    polyPath.closeSubPath();
                g.setColour ((specPreviewRemoved ? colour::warning : colour::accent).withAlpha (0.24f));
                g.fillPath (polyPath);
                g.setColour (specPreviewRemoved ? colour::warning : colour::accent);
                g.strokePath (polyPath, juce::PathStrokeType (1.8f));
            }
            else if (hasRange() && std::abs (specSelHighHz - specSelLowHz) > 5.0f)
            {
                const float x0 = std::clamp (secondsToX (selFrom), areaF.getX(), areaF.getRight());
                const float x1 = std::clamp (secondsToX (selTo), areaF.getX(), areaF.getRight());
                const float yTop = std::clamp (hzToY (specSelHighHz), areaF.getY(), areaF.getBottom());
                const float yBot = std::clamp (hzToY (specSelLowHz), areaF.getY(), areaF.getBottom());
                const auto rect = juce::Rectangle<float> (std::min (x0, x1), std::min (yTop, yBot),
                                                          std::max (2.0f, std::abs (x1 - x0)),
                                                          std::max (2.0f, std::abs (yBot - yTop)));
                g.setColour ((specPreviewRemoved ? colour::warning : colour::accent).withAlpha (0.22f));
                g.fillRect (rect);
                g.setColour (specPreviewRemoved ? colour::warning : colour::accent);
                g.drawRect (rect, 1.8f);
            }
        }
        else
        {
            g.setColour (colour::hairline);
            if (! splitChannels)
                g.fillRect (areaF.getX(), areaF.getCentreY(), areaF.getWidth(), 1.0f);

            if (const auto asset = studio.player().loadAudio (c->audioFile))
            {
                auto view = *c;
                view.audioOffsetSeconds = c->audioOffsetSeconds + viewStart;
                view.lengthBeats = viewLength * song.tempoAt (c->startBeat) / 60.0;
                view.gain = 1.0f;
                if (splitChannels && asset->buffer.getNumChannels() > 1)
                    drawChannels (g, *c, areaF, tint);
                else
                {
                    WaveformOptions wf;
                    wf.applyEnvelope = false;
                    wf.showClipCaps = false;
                    wf.splitStereo = false;
                    drawWaveform (g, *asset, view, song.tempoAt (c->startBeat), areaF.reduced (0.0f, 6.0f), tint, wf);
                }

                // Past the end of the recording: nothing plays there.
                const auto fileEnd = asset->lengthSeconds() - c->audioOffsetSeconds;
                if (! c->loop && fileEnd < viewStart + viewLength)
                {
                    const auto x = std::max (areaF.getX(), secondsToX (fileEnd));
                    g.setColour (colour::canvas.withAlpha (0.6f));
                    g.fillRect (juce::Rectangle<float> (x, areaF.getY(), areaF.getRight() - x, areaF.getHeight()));
                }
            }
            else
            {
                g.setColour (colour::warning);
                g.setFont (font (type::body));
                g.drawFittedText ("The recording for this clip is missing.", area.reduced (space::lg), juce::Justification::centred, 2);
            }

            // F05 · Mouth Click & Plosive separate markers on waveform
            if (mouthMode && ! mouthEvents.empty() && mouthScanSampleRate > 0.0)
            {
                for (size_t i = 0; i < mouthEvents.size(); ++i)
                {
                    const auto& ev = mouthEvents[i];
                    const double t0 = static_cast<double> (ev.startSample) / mouthScanSampleRate - c->audioOffsetSeconds;
                    const double t1 = static_cast<double> (ev.endSample) / mouthScanSampleRate - c->audioOffsetSeconds;
                    const float x0 = secondsToX (t0);
                    const float x1 = std::max (x0 + 6.0f, secondsToX (t1));
                    if (x1 < areaF.getX() || x0 > areaF.getRight())
                        continue;

                    const bool isClick = ev.kind == dsp::mouthRepair::EventKind::mouthClick;
                    const bool isSel = static_cast<int> (i) == selectedMouthIdx;
                    const juce::Colour baseCol = isClick ? juce::Colour (0xff38bdf8) : colour::warning;
                    const float alpha = ev.accepted ? (isSel ? 0.32f : 0.18f) : 0.07f;

                    const auto spanRect = juce::Rectangle<float> (std::max (areaF.getX(), x0), areaF.getY(),
                                                                  std::max (6.0f, std::min (areaF.getRight(), x1) - std::max (areaF.getX(), x0)),
                                                                  areaF.getHeight());
                    g.setColour (baseCol.withAlpha (alpha));
                    g.fillRect (spanRect);
                    g.setColour (baseCol.withAlpha (ev.accepted ? (isSel ? 1.0f : 0.75f) : 0.35f));
                    g.drawRect (spanRect, isSel ? 2.0f : 1.0f);

                    // Distinct C (Click) / P (Plosive) pill tag at top of marker
                    const auto tagRect = juce::Rectangle<float> (spanRect.getX(), areaF.getY() + 3.0f, 36.0f, 16.0f);
                    g.setColour (ev.accepted ? baseCol : colour::control);
                    g.fillRoundedRectangle (tagRect, 3.0f);
                    g.setColour (ev.accepted ? juce::Colours::black : colour::textDim);
                    g.setFont (monoFont (10.5f));
                    g.drawText (isClick ? (ev.accepted ? "CLK" : "skip") : (ev.accepted ? "PLO" : "skip"),
                                tagRect.toNearestInt(), juce::Justification::centred, false);
                }
            }

            // Selection or cursor.
            if (hasRange())
            {
                const auto x0 = std::max (areaF.getX(), secondsToX (selFrom));
                const auto x1 = std::min (areaF.getRight(), secondsToX (selTo));
                if (x1 > x0)
                {
                    g.setColour (colour::accentSoft);
                    g.fillRect (juce::Rectangle<float> (x0, areaF.getY(), x1 - x0, areaF.getHeight()));
                }
                g.setColour (colour::accent);
                for (const auto x : { secondsToX (selFrom), secondsToX (selTo) })
                    if (x >= areaF.getX() && x <= areaF.getRight())
                        g.fillRect (x - 0.5f, areaF.getY(), 1.5f, areaF.getHeight());
            }
            else
            {
                const auto x = secondsToX (selFrom);
                if (x >= areaF.getX() && x <= areaF.getRight())
                {
                    g.setColour (colour::accent);
                    g.fillRect (x - 0.5f, areaF.getY(), 1.5f, areaF.getHeight());
                    g.fillRect (x - 4.0f, areaF.getY(), 8.0f, 2.0f);
                }
            }
        }

        // The song's playhead while it is inside this clip.
        const auto playSeconds = song.secondsBetween (c->startBeat, studio.playhead());
        if (playSeconds >= viewStart && playSeconds <= viewStart + viewLength && playSeconds <= length)
        {
            g.setColour (colour::playhead);
            g.fillRect (secondsToX (playSeconds), static_cast<float> (ruler.getY()), 1.5f, areaF.getBottom() - static_cast<float> (ruler.getY()));
        }

        if (deReverbMode)
        {
            const auto dbar = deReverbBarArea();
            g.setColour (colour::panel);
            g.fillRect (dbar);
            g.setColour (colour::hairline);
            g.fillRect (dbar.withTop (dbar.getBottom() - 1));

            // Draw decay estimate badge on the right side of the Mr DeReverb bar
            auto badge = dbar.reduced (space::lg, 4);
            badge.removeFromLeft (610);
            if (badge.getWidth() > 80)
            {
                const bool wet = ! deReverbEstimate.isDryOrUncertain;
                g.setColour (wet ? colour::success.withAlpha (0.16f) : colour::control);
                g.fillRoundedRectangle (badge.toFloat(), 5.0f);
                g.setColour (wet ? colour::success : colour::textDim);
                g.setFont (monoFont (type::caption));
                const juce::String badgeText = deReverbEstimate.summary.empty()
                                                   ? juce::String ("Click Estimate to measure room decay (RT60)")
                                                   : juce::String::fromUTF8 (deReverbEstimate.summary.c_str());
                g.drawText (badgeText, badge.reduced (8, 0), juce::Justification::centredLeft, true);
            }
        }

        if (mouthMode)
        {
            const auto mbar = mouthBarArea();
            g.setColour (colour::panel);
            g.fillRect (mbar);
            g.setColour (colour::hairline);
            g.fillRect (mbar.withTop (mbar.getBottom() - 1));

            auto badge = mbar.reduced (space::lg, 4);
            badge.removeFromLeft (648);
            if (badge.getWidth() > 80)
            {
                g.setColour (colour::control);
                g.fillRoundedRectangle (badge.toFloat(), 5.0f);
                g.setColour (colour::textDim);
                g.setFont (monoFont (type::caption));
                const juce::String txt = mouthStatus.isEmpty()
                                             ? juce::String ("Click Scan to mark clicks (CLK) & plosives (PLO)")
                                             : mouthStatus;
                g.drawText (txt, badge.reduced (8, 0), juce::Justification::centredLeft, true);
            }
        }

        // Footer: what is selected, and how to use it.
        auto footer = getLocalBounds().removeFromBottom (footerHeight).reduced (space::lg, 0);
        g.setFont (monoFont (type::caption));
        g.setColour (colour::textDim);
        const auto info = (spectralMode && specStatus.isNotEmpty())
                              ? specStatus
                              : ((deReverbMode && deReverbStatus.isNotEmpty())
                                     ? deReverbStatus
                                     : ((mouthMode && mouthStatus.isNotEmpty())
                                            ? mouthStatus
                                            : (hasRange() ? "Selection " + formatSeconds (selFrom) + " to " + formatSeconds (selTo)
                                                                + "  (" + juce::String (selTo - selFrom, 3) + " s)"
                                                          : "Cursor " + formatSeconds (selFrom) + "   Clip " + formatSeconds (length))));
        g.drawText (info, footer, juce::Justification::centredLeft);
        g.setFont (font (type::caption));
        g.setColour (colour::textFaint);
        g.drawText (spectralMode
                        ? "Drag to select time & frequency. Ctrl+wheel zooms time, Shift+wheel zooms Hz. Preview or monitor Removed before Apply."
                        : (deReverbMode
                               ? "Mr DeReverb estimates post-syllable decay (RT60). Dry/uncertain takes stay unchanged by default. Preview or Removed before Apply."
                               : (mouthMode
                                      ? "CLK = mouth click (interpolated), PLO = P/B plosive (localized LF cut). Breaths & pick attacks preserved. 1-step Undo."
                                      : "Drag to select. Ctrl+wheel zooms. Edits keep the original recording, so Undo restores it.")),
                    footer, juce::Justification::centredRight);
    }

    void AudioEditorView::resized()
    {
        auto bar = getLocalBounds().removeFromTop (headerBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (dockTabsWidthFor (getWidth()) + 28);
        fitButton.setBounds (bar.removeFromRight (56));
        bar.removeFromRight (space::xs);
        mouthButton.setBounds (bar.removeFromRight (64));
        bar.removeFromRight (space::xs);
        deReverbButton.setBounds (bar.removeFromRight (78));
        bar.removeFromRight (space::xs);
        spectralButton.setBounds (bar.removeFromRight (76));
        bar.removeFromRight (space::xs);
        splitButton.setBounds (bar.removeFromRight (48));
        bar.removeFromRight (space::xs);
        snapBox.setBounds (bar.removeFromRight (136));
        bar.removeFromRight (space::xs);
        playButton.setBounds (bar.removeFromRight (56));
        bar.removeFromRight (space::sm);
        clipLabel.setBounds (bar);

        auto tools = toolbarArea().reduced (space::lg, 4);
        const auto place = [&tools] (juce::Component& comp, int width)
        {
            comp.setBounds (tools.removeFromLeft (width));
            tools.removeFromLeft (space::xs);
        };
        const auto gap = [&tools] { tools.removeFromLeft (space::md); };
        place (cutButton, 52);
        place (copyButton, 56);
        place (pasteButton, 58);
        place (deleteButton, 62);
        gap();
        place (silenceButton, 68);
        place (cropButton, 54);
        gap();
        place (fadeInButton, 66);
        place (fadeOutButton, 74);
        place (curveBox, 128);
        gap();
        place (normalizeButton, 86);
        place (gainButton, 54);
        place (reverseButton, 70);
        place (invertButton, 62);
        gap();
        place (processButton, 78);
        place (clipButton, 56);

        if (spectralMode)
        {
            auto sbar = spectralBarArea().reduced (space::lg, 4);
            const auto placeS = [&sbar] (juce::Component& comp, int width)
            {
                comp.setBounds (sbar.removeFromLeft (width));
                sbar.removeFromLeft (space::xs);
            };
            placeS (specToolBox, 132);
            placeS (specOpBox, 176);
            placeS (specAttenBox, 126);
            placeS (specFeatherBox, 118);
            sbar.removeFromLeft (space::sm);
            placeS (specPreviewBtn, 76);
            placeS (specRemovedBtn, 80);
            placeS (specApplyBtn, 64);
            placeS (specClearBtn, 56);
        }
        else if (deReverbMode)
        {
            auto dbar = deReverbBarArea().reduced (space::lg, 4);
            const auto placeD = [&dbar] (juce::Component& comp, int width)
            {
                comp.setBounds (dbar.removeFromLeft (width));
                dbar.removeFromLeft (space::xs);
            };
            placeD (deRevRedBox, 134);
            placeD (deRevDryBox, 134);
            dbar.removeFromLeft (space::xs);
            placeD (deRevEstBtn, 76);
            placeD (deRevPrevBtn, 76);
            placeD (deRevRemBtn, 80);
            placeD (deRevApplyBtn, 66);
        }
        else if (mouthMode)
        {
            auto mbar = mouthBarArea().reduced (space::lg, 4);
            const auto placeM = [&mbar] (juce::Component& comp, int width)
            {
                comp.setBounds (mbar.removeFromLeft (width));
                mbar.removeFromLeft (space::xs);
            };
            placeM (mouthScanBtn, 56);
            placeM (mouthPrevEvBtn, 52);
            placeM (mouthNextEvBtn, 52);
            placeM (mouthToggleBtn, 64);
            mbar.removeFromLeft (space::xs);
            placeM (mouthPreviewBtn, 76);
            placeM (mouthRemBtn, 78);
            placeM (mouthApplyOneBtn, 86);
            placeM (mouthApplyAllBtn, 94);
        }
    }

    void AudioEditorView::mouseDown (const juce::MouseEvent& e)
    {
        grabKeyboardFocus();
        if (clip() == nullptr || ! waveArea().expanded (0, rulerHeight).contains (e.getPosition()))
            return;
        if (e.mods.isPopupMenu())
        {
            juce::PopupMenu m;
            const bool range = hasRange();
            m.addItem (1, "Cut", range);
            m.addItem (2, "Copy", range);
            m.addItem (3, "Paste", studio.canPasteAudio());
            m.addItem (4, "Delete", range);
            m.addSeparator();
            m.addItem (5, "Silence", range);
            m.addItem (6, "Crop to selection", range);
            m.addItem (7, "Fade in", range);
            m.addItem (8, "Fade out", range);
            m.addItem (9, "Normalize to -1 dB", range);
            m.addItem (10, "Reverse", range);
            m.addItem (11, "Invert polarity", range);
            m.addSeparator();
            m.addItem (12, "Select all");
            m.showMenuAsync (juce::PopupMenu::Options(), [safe = juce::Component::SafePointer<AudioEditorView> (this)] (int r)
            {
                if (safe == nullptr || r == 0)
                    return;
                auto& v = *safe;
                switch (r)
                {
                    case 1: v.cut(); break;
                    case 2: v.copy(); break;
                    case 3: v.paste(); break;
                    case 4: v.run (AudioEdit::remove); break;
                    case 5: v.run (AudioEdit::silence); break;
                    case 6: v.run (AudioEdit::crop); break;
                    case 7: v.run (AudioEdit::fadeIn); break;
                    case 8: v.run (AudioEdit::fadeOut); break;
                    case 9: v.run (AudioEdit::normalize, -1.0f); break;
                    case 10: v.run (AudioEdit::reverse); break;
                    case 11: v.run (AudioEdit::invert); break;
                    case 12: v.setSelection (0.0, v.clipSeconds()); break;
                    default: break;
                }
            });
            return;
        }

        const auto t = e.mods.isAltDown() ? xToSeconds (static_cast<float> (e.x)) : snapped (xToSeconds (static_cast<float> (e.x)));
        if (spectralMode)
        {
            stopSpectralPreview();
            const float hz = yToHz (static_cast<float> (e.y));
            if (const auto* c = clip())
            {
                specSelSourceFile = c->audioFile;
                specSelRevision = studio.project().revision();
            }
            if (specTool == dsp::spectralRepair::SelectionShape::freehand)
            {
                specPolygon.clear();
                specPolygon.emplace_back (t, hz);
                anchor = selFrom = selTo = t;
                specAnchorHz = specSelLowHz = specSelHighHz = hz;
            }
            else
            {
                anchor = selFrom = selTo = t;
                specAnchorHz = specSelLowHz = specSelHighHz = hz;
                specPolygon.clear();
            }
        }
        else if (e.mods.isShiftDown())
        {
            selFrom = std::min (anchor, t);
            selTo = std::max (anchor, t);
        }
        else
        {
            anchor = selFrom = selTo = t;
        }
        dragging = true;
        updateButtons();
        repaint();
    }

    void AudioEditorView::mouseDrag (const juce::MouseEvent& e)
    {
        if (! dragging)
            return;
        const auto t = e.mods.isAltDown() ? xToSeconds (static_cast<float> (e.x)) : snapped (xToSeconds (static_cast<float> (e.x)));
        if (spectralMode)
        {
            const float hz = yToHz (static_cast<float> (e.y));
            if (specTool == dsp::spectralRepair::SelectionShape::freehand)
            {
                if (specPolygon.empty() || std::abs (specPolygon.back().first - t) > 0.002
                    || std::abs (specPolygon.back().second - hz) > 15.0f)
                    specPolygon.emplace_back (t, hz);
                selFrom = std::min (selFrom, t);
                selTo = std::max (selTo, t);
                specSelLowHz = std::min (specSelLowHz, hz);
                specSelHighHz = std::max (specSelHighHz, hz);
                specStatus = "Freehand " + juce::String (static_cast<int> (specPolygon.size())) + " pts | "
                             + juce::String (selFrom, 2) + "-" + juce::String (selTo, 2) + " s";
            }
            else
            {
                selFrom = std::min (anchor, t);
                selTo = std::max (anchor, t);
                specSelLowHz = std::min (specAnchorHz, hz);
                specSelHighHz = std::max (specAnchorHz, hz);
                specStatus = "Rect " + juce::String (selFrom, 2) + "-" + juce::String (selTo, 2) + " s | "
                             + juce::String (juce::roundToInt (specSelLowHz)) + "-" + juce::String (juce::roundToInt (specSelHighHz)) + " Hz";
            }
        }
        else
        {
            selFrom = std::min (anchor, t);
            selTo = std::max (anchor, t);
        }
        updateButtons();
        repaint();
    }

    void AudioEditorView::mouseUp (const juce::MouseEvent& e)
    {
        if (! dragging)
            return;
        dragging = false;
        // A plain click also moves the song's playhead there, so Space plays from it.
        if (! hasRange() && ! e.mods.isShiftDown())
            if (const auto* c = clip())
                studio.setPlayhead (studio.project().beatsForSeconds (c->startBeat, selFrom) + c->startBeat);
    }

    void AudioEditorView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (clip() != nullptr && waveArea().contains (e.getPosition()))
            setSelection (0.0, clipSeconds());
    }

    void AudioEditorView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        const auto length = clipSeconds();
        if (length <= 0.0)
            return;
        if (spectralMode && e.mods.isShiftDown())
        {
            const float centerHz = yToHz (static_cast<float> (e.y));
            const float factor = w.deltaY > 0 ? 0.8f : 1.25f;
            const float loLog = std::log2 (specMinHz);
            const float hiLog = std::log2 (specMaxHz);
            const float cLog = std::log2 (std::clamp (centerHz, specMinHz, specMaxHz));
            const float span = std::clamp ((hiLog - loLog) * factor, 1.0f, std::log2 (20000.0f / 40.0f));
            const float frac = (cLog - loLog) / std::max (0.01f, hiLog - loLog);
            float nLo = std::clamp (cLog - frac * span, std::log2 (40.0f), std::log2 (20000.0f) - span);
            specMinHz = std::pow (2.0f, nLo);
            specMaxHz = std::pow (2.0f, nLo + span);
            repaint();
            return;
        }
        if (e.mods.isCommandDown() || e.mods.isCtrlDown())
        {
            const auto at = xToSeconds (static_cast<float> (e.x));
            const auto factor = w.deltaY > 0 ? 1.0 / 1.25 : 1.25;
            const auto newLength = juce::jlimit (minViewSeconds, std::max (minViewSeconds, length), viewLength * factor);
            viewStart = juce::jlimit (0.0, std::max (0.0, length - newLength), at - (at - viewStart) * newLength / viewLength);
            viewLength = newLength;
        }
        else
        {
            const auto delta = (std::abs (w.deltaX) > std::abs (w.deltaY) ? -w.deltaX : -w.deltaY) * viewLength * 0.25;
            viewStart = juce::jlimit (0.0, std::max (0.0, length - viewLength), viewStart + delta);
        }
        repaint();
    }

    bool AudioEditorView::keyPressed (const juce::KeyPress& key)
    {
        if (studio.typingKey (key))   // the typing keyboard plays in every view (ADR-0072)
            return true;
        if (clip() == nullptr)
            return false;
        const auto cmd = juce::ModifierKeys::commandModifier;
        if (key == juce::KeyPress ('x', cmd, 0)) { cut(); return true; }
        if (key == juce::KeyPress ('c', cmd, 0)) { copy(); return true; }
        if (key == juce::KeyPress ('v', cmd, 0)) { paste(); return true; }
        if (key == juce::KeyPress ('a', cmd, 0)) { setSelection (0.0, clipSeconds()); return true; }
        if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
        {
            if (hasRange())
                run (AudioEdit::remove);
            return true;
        }
        if (key == juce::KeyPress::escapeKey)
        {
            selTo = selFrom;
            updateButtons();
            repaint();
            return true;
        }
        return false;
    }

    void AudioEditorView::run (AudioEdit op, float amount)
    {
        const auto* c = clip();
        if (c == nullptr || ! hasRange())
            return;
        AudioEditRequest r;
        r.op = op;
        r.fromSeconds = c->audioOffsetSeconds + selFrom;
        r.toSeconds = c->audioOffsetSeconds + selTo;
        r.curve = curve;
        if (op == AudioEdit::normalize)
            r.normalizeDb = amount;
        if (op == AudioEdit::gain)
            r.gainDb = amount;
        submit (r);
    }

    void AudioEditorView::runOnSelectionOrClip (AudioEdit op)
    {
        const auto* c = clip();
        if (c == nullptr)
            return;
        AudioEditRequest r;
        r.op = op;
        r.fromSeconds = c->audioOffsetSeconds + (hasRange() ? selFrom : 0.0);
        r.toSeconds = c->audioOffsetSeconds + (hasRange() ? selTo : clipSeconds());
        submit (r);
    }

    void AudioEditorView::submit (const AudioEditRequest& request)
    {
        const auto* c = clip();
        if (c == nullptr)
            return;
        const auto from = std::min (request.fromSeconds, request.toSeconds) - c->audioOffsetSeconds;
        const auto to = std::max (request.fromSeconds, request.toSeconds) - c->audioOffsetSeconds;
        const auto others = keepsLength (request.op) ? studio.otherClipsUsingFile (clipId) : 0;
        if (others == 0)
        {
            if (studio.editAudio (clipId, request).ok())
                after (request, from, to);
            return;
        }

        // The file is shared: say so, and let the user choose how far the edit reaches.
        auto options = juce::MessageBoxOptions::makeOptionsYesNoCancel (
            juce::MessageBoxIconType::NoIcon, "This recording is used by other clips",
            juce::String (others) + (others == 1 ? " other clip plays" : " other clips play") + " the same recording. "
                + editName (request.op) + " can change every clip that plays it, or only this one.\n\n"
                + "Either way the original file is kept, so Undo brings it back.",
            "Every clip", "This clip only", "Cancel", this);
        juce::Component::SafePointer<AudioEditorView> safe (this);
        const auto id = clipId;
        juce::AlertWindow::showAsync (options, [safe, request, id, from, to] (int result)
        {
            if (safe == nullptr || result == 0 || safe->clipId != id)
                return;
            if (safe->studio.editAudio (id, request, result == 1).ok())
                safe->after (request, from, to);
        });
    }

    void AudioEditorView::after (const AudioEditRequest& request, double from, double to)
    {
        const auto op = request.op;
        if (op == AudioEdit::insertSilence)
        {
            setSelection (from, std::min (clipSeconds(), from + request.insertSeconds));   // the new silence
            return;
        }
        if (op == AudioEdit::remove)
            setSelection (from, from);
        else if (op == AudioEdit::crop)
        {
            zoomToFit();
            setSelection (0.0, to - from);
        }
    }

    void AudioEditorView::cut()
    {
        const auto* c = clip();
        if (c == nullptr || ! hasRange())
            return;
        const auto from = selFrom;
        if (studio.cutAudio (clipId, c->audioOffsetSeconds + selFrom, c->audioOffsetSeconds + selTo).ok())
            setSelection (from, from);
    }

    void AudioEditorView::copy()
    {
        const auto* c = clip();
        if (c == nullptr || ! hasRange())
            return;
        (void) studio.copyAudio (clipId, c->audioOffsetSeconds + selFrom, c->audioOffsetSeconds + selTo);
        updateButtons();
    }

    void AudioEditorView::paste()
    {
        const auto* c = clip();
        if (c == nullptr || ! studio.canPasteAudio())
            return;
        const auto at = std::min (selFrom, selTo);
        const auto length = studio.audioClipboardSeconds();
        if (studio.pasteAudio (clipId, c->audioOffsetSeconds + at).ok())
            setSelection (at, at + length);   // the pasted audio, ready to move on or undo
    }

    void AudioEditorView::showNormalizeMenu()
    {
        juce::PopupMenu m;
        m.addSectionHeader ("Loudest peak becomes");
        for (const int db : { 0, -1, -3, -6, -12 })
            m.addItem (100 + db, juce::String (db) + " dB" + (db == -1 ? "  (safe for most uses)" : ""));
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (normalizeButton),
                         [safe = juce::Component::SafePointer<AudioEditorView> (this)] (int r)
                         {
                             if (safe != nullptr && r != 0)
                                 safe->run (AudioEdit::normalize, static_cast<float> (r - 100));
                         });
    }

    void AudioEditorView::showGainMenu()
    {
        juce::PopupMenu m;
        for (const int db : { 6, 3, 1, -1, -3, -6, -12 })
            m.addItem (100 + db, (db > 0 ? "+" : "") + juce::String (db) + " dB");
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (gainButton),
                         [safe = juce::Component::SafePointer<AudioEditorView> (this)] (int r)
                         {
                             if (safe != nullptr && r != 0)
                                 safe->run (AudioEdit::gain, static_cast<float> (r - 100));
                         });
    }

    void AudioEditorView::showProcessMenu()
    {
        const auto* c = clip();
        if (c == nullptr)
            return;
        const auto scope = hasRange() ? juce::String (" (selection)") : juce::String (" (whole clip)");
        juce::PopupMenu silence;
        if (hasRange())
            silence.addItem (200, "As long as the selection (" + juce::String (selTo - selFrom, 3) + " s)");
        for (const auto ms : { 100, 250, 500, 1000, 2000 })
            silence.addItem (200 + ms, juce::String (ms / 1000.0, ms < 1000 ? 2 : 0) + " s");
        juce::PopupMenu crossfade;
        for (const auto ms : { 5, 10, 20, 50 })
            crossfade.addItem (100 + ms, juce::String (ms) + " ms");

        juce::PopupMenu m;
        m.addSubMenu ("Insert silence at the cursor", silence);
        m.addItem (1, "Swap channels" + scope);
        m.addItem (2, "Mix to mono" + scope);
        m.addItem (3, "Remove DC offset" + scope);
        m.addSubMenu ("Crossfade at the cursor", crossfade, ! hasRange());
        m.addSeparator();
        m.addItem (4, "Mr DeReverb (Room Tail Reduction)...");
        m.addItem (5, "Mouth Click & Plosive Repair...");
        juce::Component::SafePointer<AudioEditorView> safe (this);
        const auto range = selTo - selFrom;
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (processButton), [safe, range] (int r)
        {
            if (safe == nullptr || r == 0)
                return;
            auto& v = *safe;
            const auto* cl = v.clip();
            if (cl == nullptr)
                return;
            if (r == 1) { v.runOnSelectionOrClip (AudioEdit::swapChannels); return; }
            if (r == 2) { v.runOnSelectionOrClip (AudioEdit::mixToMono); return; }
            if (r == 3) { v.runOnSelectionOrClip (AudioEdit::removeDc); return; }
            if (r == 4)
            {
                if (v.spectralMode)
                {
                    v.spectralMode = false;
                    v.spectralButton.setToggleState (false, juce::dontSendNotification);
                    v.stopSpectralPreview();
                }
                v.deReverbMode = true;
                v.deReverbButton.setToggleState (true, juce::dontSendNotification);
                v.estimateDeReverb();
                v.resized();
                v.updateButtons();
                v.repaint();
                return;
            }
            if (r == 5)
            {
                v.openMouthRepairForPreview();
                return;
            }
            AudioEditRequest req;
            req.fromSeconds = req.toSeconds = cl->audioOffsetSeconds + std::min (v.selFrom, v.selTo);
            if (r >= 100 && r < 200)
            {
                req.op = AudioEdit::crossfadeAt;
                req.crossfadeSeconds = (r - 100) / 1000.0;
            }
            else
            {
                req.op = AudioEdit::insertSilence;
                req.insertSeconds = r == 200 ? range : (r - 200) / 1000.0;
            }
            v.submit (req);
        });
    }

    void AudioEditorView::showClipMenu()
    {
        const auto* c = clip();
        if (c == nullptr)
            return;
        juce::PopupMenu normalize;
        for (const int db : { 0, -1, -3, -6, -12 })
            normalize.addItem (300 - db, juce::String (db) + " dB");
        juce::PopupMenu m;
        m.addSectionHeader ("Clip settings (the file is not changed)");
        m.addSubMenu ("Normalize clip gain so the peak is", normalize);
        m.addItem (2, "Loop the recording", true, c->loop);
        m.addSectionHeader ("Write into a new file");
        m.addItem (3, "Bake clip gain (" + juce::String (juce::Decibels::gainToDecibels (c->gain, -100.0f), 1) + " dB)",
                   std::abs (c->gain - 1.0f) > 1.0e-6f);
        m.addItem (4, "Bake fades", c->fadeInBeats > 0.0 || c->fadeOutBeats > 0.0);
        m.addItem (5, "Reverse the whole clip");
        m.addSeparator();
        m.addItem (9, "Open in Mr Vocal PitchTune...");
        m.addItem (10, "Harmony Builder...");
        m.addSectionHeader ("Tempo");
        m.addItem (8, "Detect tempo...");
        if (c->sourceBpm > 0.0)
        {
            m.addItem (6, "Match song tempo (recording at " + juce::String (c->sourceBpm, 2) + " BPM)", true, true);
            m.addItem (7, "Change the recording's tempo...");
        }
        else
        {
            // Likely tempos from the recording's length in whole bars.
            juce::PopupMenu guesses;
            const auto beatsPerBar = studio.project().beatsPerBar();
            if (fileSeconds > 0.0)
                for (const int bars : { 1, 2, 4, 8, 16 })
                    if (const auto bpm = bars * beatsPerBar * 60.0 / fileSeconds; bpm >= 60.0 && bpm <= 200.0)
                        guesses.addItem (400 + bars, juce::String (bpm, 2) + " BPM (" + juce::String (bars) + (bars == 1 ? " bar)" : " bars)"));
            guesses.addItem (7, "Type the tempo...");
            m.addSubMenu ("Match song tempo: the recording is at", guesses);
        }
        juce::Component::SafePointer<AudioEditorView> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (clipButton), [safe] (int r)
        {
            if (safe == nullptr || r == 0)
                return;
            auto& v = *safe;
            const auto* cl = v.clip();
            if (cl == nullptr)
                return;
            if (r >= 288 && r <= 300)
                (void) v.studio.normalizeClipGain (v.clipId, static_cast<float> (300 - r));
            else if (r == 2)
                v.studio.setClipLoop (v.clipId, ! cl->loop);
            else if (r == 3)
                (void) v.studio.bakeClip (v.clipId, BakeWhat::gain);
            else if (r == 4)
                (void) v.studio.bakeClip (v.clipId, BakeWhat::fades);
            else if (r == 5)
            {
                AudioEditRequest req;
                req.op = AudioEdit::reverse;
                req.fromSeconds = cl->audioOffsetSeconds;
                req.toSeconds = cl->audioOffsetSeconds + v.clipSeconds();
                v.submit (req);
            }
            else if (r == 6)
                (void) v.studio.setClipSourceTempo (v.clipId, 0.0);
            else if (r == 7)
                v.askSourceTempo();
            else if (r == 8)
            {
                const auto source = cl->sourceBpm > 0.0 && ! cl->tempoSourceFile.empty() ? cl->tempoSourceFile : cl->audioFile;
                TempoImportDialog::detectAndOffer (v.studio, v.clipId, v.studio.player().loadAudio (source), true);
            }
            else if (r == 9)
            {
                if (v.studio.onOpenVocalPitchEditor)
                    v.studio.onOpenVocalPitchEditor (v.clipId, model::invalidId);
            }
            else if (r == 10)
            {
                if (v.studio.onOpenVocalHarmonyBuilder)
                    v.studio.onOpenVocalHarmonyBuilder (v.clipId);
            }
            else if (r > 400 && r <= 416 && v.fileSeconds > 0.0)
                (void) v.studio.setClipSourceTempo (v.clipId, (r - 400) * v.studio.project().beatsPerBar() * 60.0 / v.fileSeconds);
        });
    }

    void AudioEditorView::askSourceTempo()
    {
        const auto* c = clip();
        if (c == nullptr)
            return;
        auto* w = new juce::AlertWindow ("Recording tempo",
                                         "The tempo the recording was played at (20 to 999 BPM). The clip is stretched to the "
                                         "song tempo with its pitch kept, and follows later tempo changes.",
                                         juce::MessageBoxIconType::NoIcon, this);
        w->addTextEditor ("bpm", juce::String (c->sourceBpm > 0.0 ? c->sourceBpm : studio.project().tempoAt (c->startBeat), 2));
        w->addButton ("Match", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<AudioEditorView> safe (this);
        const auto id = clipId;
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, id] (int result)
        {
            if (safe == nullptr || result != 1)
                return;
            const auto text = w->getTextEditorContents ("bpm").trim();
            if (text.isEmpty() || ! text.containsOnly ("0123456789."))
            {
                safe->studio.setMessage ("The tempo must be a number, such as 120 or 92.5.");
                return;
            }
            (void) safe->studio.setClipSourceTempo (id, text.getDoubleValue());
        }), true);
    }

    void AudioEditorView::togglePlay()
    {
        const auto* c = clip();
        if (c == nullptr)
            return;
        if (! studio.isPlaying())
        {
            auto& song = studio.project();
            const auto from = std::min (selFrom, selTo);
            studio.setPlayhead (c->startBeat + song.beatsForSeconds (c->startBeat, from));
        }
        studio.togglePlay();
        playButton.setButtonText (studio.isPlaying() ? "Stop" : "Play");
    }

    double AudioEditorView::snapped (double seconds) const
    {
        const auto* c = clip();
        const auto choice = snapBox.getSelectedId();
        if (c == nullptr || choice <= 1)
            return seconds;
        auto& song = studio.project();
        const auto grid = choice == 2 ? 0.25 : choice == 3 ? 0.5 : choice == 4 ? 1.0 : song.beatsPerBar();
        // Snap on the song's grid (bars count from the song start), then back to clip time.
        const auto beat = c->startBeat + song.beatsForSeconds (c->startBeat, seconds);
        const auto snappedBeat = std::round (beat / grid) * grid;
        return juce::jlimit (0.0, clipSeconds(), song.secondsBetween (c->startBeat, juce::jlimit (c->startBeat, c->endBeat(), snappedBeat)));
    }

    void AudioEditorView::updateFileInfo()
    {
        const auto* c = clip();
        if (c == nullptr || c->audioFile == infoFile)
            return;
        infoFile = c->audioFile;
        fileInfo = {};
        fileSeconds = 0.0;
        const auto describe = [this] (const std::string& path, bool lengthOnly)
        {
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (juce::File (juce::String::fromUTF8 (path.c_str()))));
            if (reader == nullptr || reader->sampleRate <= 0.0)
                return;
            fileSeconds = static_cast<double> (reader->lengthInSamples) / reader->sampleRate;
            if (lengthOnly)
                return;
            const auto khz = reader->sampleRate / 1000.0;
            fileInfo = reader->getFormatName().upToFirstOccurrenceOf (" ", false, false).toUpperCase() + ", "
                     + juce::String (khz, std::abs (khz - std::round (khz)) < 1.0e-3 ? 0 : 1) + " kHz, "
                     + juce::String (static_cast<int> (reader->bitsPerSample)) + (reader->usesFloatingPointData ? "-bit float, " : "-bit, ")
                     + (reader->numChannels == 1 ? "mono" : reader->numChannels == 2 ? "stereo" : juce::String (static_cast<int> (reader->numChannels)) + " channels");
        };
        describe (c->audioFile, false);
        if (c->sourceBpm > 0.0 && ! c->tempoSourceFile.empty())
            describe (c->tempoSourceFile, true);   // tempo guesses use the recording's own length
    }

    void AudioEditorView::drawChannels (juce::Graphics& g, const model::Clip& c, juce::Rectangle<float> area, juce::Colour tint) const
    {
        const auto asset = studio.player().loadAudio (c.audioFile);
        if (asset == nullptr || asset->buffer.getNumChannels() < 2 || asset->sampleRate <= 0.0)
            return;
        const auto& buffer = asset->buffer;
        const auto total = buffer.getNumSamples();
        const auto lanes = area.reduced (0.0f, 4.0f);
        const auto laneHeight = lanes.getHeight() / 2.0f;
        const auto width = static_cast<int> (area.getWidth());
        const auto secondsPerPixel = viewLength / std::max (1, width);
        for (int ch = 0; ch < 2; ++ch)
        {
            const auto lane = juce::Rectangle<float> (lanes.getX(), lanes.getY() + ch * laneHeight, lanes.getWidth(), laneHeight).reduced (0.0f, 3.0f);
            g.setColour (colour::hairline);
            g.fillRect (lane.getX(), lane.getCentreY(), lane.getWidth(), 1.0f);
            if (ch == 1)
                g.fillRect (lane.getX(), lane.getY() - 3.0f, lane.getWidth(), 1.0f);
            g.setColour (colour::textFaint);
            g.setFont (monoFont (type::caption));
            g.drawText (ch == 0 ? "L" : "R", juce::Rectangle<float> (lane.getX() + 4.0f, lane.getY(), 16.0f, 14.0f), juce::Justification::centredLeft);

            g.setColour (tint.brighter (0.5f).withAlpha (0.85f));
            const auto* data = buffer.getReadPointer (ch);
            const auto half = lane.getHeight() * 0.5f;
            for (int px = 0; px < width; ++px)
            {
                auto t0 = c.audioOffsetSeconds + viewStart + px * secondsPerPixel;
                if (c.loop && asset->lengthSeconds() > 0.0)
                    t0 = std::fmod (t0, asset->lengthSeconds());
                const auto s0 = static_cast<int> (t0 * asset->sampleRate);
                if (s0 >= total)
                    break;
                const auto s1 = std::min (total, std::max (s0 + 1, static_cast<int> ((t0 + secondsPerPixel) * asset->sampleRate)));
                const auto stride = std::max (1, (s1 - s0) / 256);   // enough points per pixel to catch peaks
                float lo = 0.0f, hi = 0.0f;
                for (int i = s0; i < s1; i += stride)
                {
                    lo = std::min (lo, data[i]);
                    hi = std::max (hi, data[i]);
                }
                const auto x = area.getX() + static_cast<float> (px);
                g.fillRect (x, lane.getCentreY() - std::min (1.0f, hi) * half, 1.0f,
                            std::max (1.0f, (std::min (1.0f, hi) - std::max (-1.0f, lo)) * half));
            }
        }
    }

    // F02 · Spectral Repair helpers (ADR-0153) ----------------------------------------
    void AudioEditorView::rebuildSpectrogramImage()
    {
        const auto* c = clip();
        const auto area = waveArea();
        if (c == nullptr || area.getWidth() < 8 || area.getHeight() < 8)
            return;

        const int imgW = std::min (512, std::max (64, area.getWidth() / 2));
        const int imgH = std::min (256, std::max (48, area.getHeight() / 2));
        const auto lookId = currentLook().id;
        if (specImage.isValid() && specCacheFile == c->audioFile
            && std::abs (specCacheStart - viewStart) < 1.0e-5
            && std::abs (specCacheLength - viewLength) < 1.0e-5
            && std::abs (specCacheMinHz - specMinHz) < 0.5f
            && std::abs (specCacheMaxHz - specMaxHz) < 0.5f
            && specCacheW == imgW && specCacheH == imgH && specCacheLookId == lookId)
            return;

        const auto asset = studio.player().loadAudio (c->audioFile);
        if (asset == nullptr || asset->buffer.getNumSamples() <= 0)
        {
            specImage = {};
            return;
        }

        const auto* l = asset->buffer.getReadPointer (0);
        const auto* r = asset->buffer.getNumChannels() > 1 ? asset->buffer.getReadPointer (1) : nullptr;
        const auto grid = dsp::spectralRepair::computeSpectrogram (
            l, r, asset->buffer.getNumSamples(), asset->sampleRate,
            c->audioOffsetSeconds + viewStart, c->audioOffsetSeconds + viewStart + viewLength,
            specMinHz, specMaxHz, imgW, imgH);

        if (grid.db.empty())
        {
            specImage = {};
            return;
        }

        // Theme-derived 5-stop spectrogram colour ramp (follows every look in docs/DESIGN.md)
        const juce::Colour stops[5] {
            colour::canvas,
            colour::band1.interpolatedWith (colour::canvas, 0.35f),
            colour::accent,
            colour::warning,
            colour::text
        };

        specImage = juce::Image (juce::Image::RGB, imgW, imgH, false);
        juce::Image::BitmapData bmp (specImage, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < imgH; ++y)
        {
            for (int x = 0; x < imgW; ++x)
            {
                const float db = grid.db[static_cast<size_t> (y) * static_cast<size_t> (imgW) + static_cast<size_t> (x)];
                const float t = std::clamp ((db + 84.0f) / 78.0f, 0.0f, 1.0f);
                const float scaled = t * 4.0f;
                const int idx = std::clamp (static_cast<int> (std::floor (scaled)), 0, 3);
                const float frac = scaled - static_cast<float> (idx);
                bmp.setPixelColour (x, y, stops[idx].interpolatedWith (stops[idx + 1], frac));
            }
        }

        specCacheFile = c->audioFile;
        specCacheStart = viewStart;
        specCacheLength = viewLength;
        specCacheMinHz = specMinHz;
        specCacheMaxHz = specMaxHz;
        specCacheW = imgW;
        specCacheH = imgH;
        specCacheLookId = lookId;
    }

    dsp::spectralRepair::Request AudioEditorView::buildSpectralRequest (dsp::spectralRepair::Operation opOverride, bool useOverride) const
    {
        dsp::spectralRepair::Request req;
        const int opId = specOpBox.getSelectedId();
        const auto primaryOp = opId == 2 ? dsp::spectralRepair::Operation::isolate
                             : (opId == 3 ? dsp::spectralRepair::Operation::repairInterpolate
                                          : dsp::spectralRepair::Operation::attenuate);
        req.operation = useOverride ? opOverride : primaryOp;
        req.monitorTarget = primaryOp;
        req.attenuationDb = static_cast<float> (std::max (6, specAttenBox.getSelectedId()));

        const int fId = specFeatherBox.getSelectedId();
        req.selection.featherTimeMs = fId <= 1 ? 0.0f : static_cast<float> (fId);
        req.selection.featherOctaves = fId <= 1 ? 0.0f : (fId <= 12 ? 0.15f : (fId <= 30 ? 0.25f : 0.40f));
        req.selection.shape = specTool;
        req.selection.sourceFile = specSelSourceFile;
        req.selection.sourceRevision = specSelRevision;
        req.expectedRevision = studio.project().revision();

        if (const auto* c = clip())
        {
            req.expectedSourceFile = c->audioFile;
            const double off = c->audioOffsetSeconds;
            req.selection.startSec = off + std::min (selFrom, selTo);
            req.selection.endSec = off + std::max (selFrom, selTo);
            req.selection.lowHz = std::min (specSelLowHz, specSelHighHz);
            req.selection.highHz = std::max (specSelLowHz, specSelHighHz);
            req.selection.polygon.clear();
            for (const auto& [pt, phz] : specPolygon)
                req.selection.polygon.emplace_back (off + pt, phz);
        }
        return req;
    }

    void AudioEditorView::stopSpectralPreview()
    {
        if (specPreviewActive)
        {
            specPreviewActive = false;
            specPreviewRemoved = false;
            studio.clearPitchTuneAudition();
            if (specPreviewFile.existsAsFile())
                specPreviewFile.deleteFile();
            specPreviewFile = juce::File();
            updateButtons();
            repaint();
        }
    }

    void AudioEditorView::previewSpectral (bool removedOnly)
    {
        const auto* c = clip();
        if (c == nullptr || ! hasSpectralSelection())
        {
            specStatus = "Select a time-frequency region on the spectrogram first.";
            repaint();
            return;
        }
        stopSpectralPreview();

        const auto req = buildSpectralRequest (dsp::spectralRepair::Operation::removedSound, removedOnly);
        juce::AudioBuffer<float> audio;
        double rate = 0.0;
        const juce::File srcFile (juce::String::fromUTF8 (c->audioFile.c_str()));
        if (auto r = readAudioFile (srcFile, audio, rate); ! r.ok())
        {
            specStatus = juce::String::fromUTF8 (r.message().c_str());
            repaint();
            return;
        }

        juce::AudioBuffer<float> processed;
        dsp::spectralRepair::Report rep;
        if (auto r = applySpectralRepair (audio, rate, req, processed, &rep); ! r.ok())
        {
            specStatus = juce::String::fromUTF8 (r.message().c_str());
            repaint();
            return;
        }

        specPreviewFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getNonexistentChildFile ("ms_spectral_preview", ".wav", false);
        if (auto r = writeFloatWav (specPreviewFile, processed, rate); ! r.ok())
        {
            specStatus = juce::String::fromUTF8 (r.message().c_str());
            repaint();
            return;
        }

        specPreviewActive = true;
        specPreviewRemoved = removedOnly;
        engine::ProjectPlayer::PitchTuneAudition aud;
        aud.clipId = clipId;
        aud.fileOverride = specPreviewFile.getFullPathName().toStdString();
        studio.setPitchTuneAudition (std::move (aud));
        specStatus = (removedOnly ? "Monitoring REMOVED sound" : "Previewing repair")
                     + juce::String (" | Atten ") + juce::String (rep.selectedAttenuationDb, 1) + " dB"
                     + " | Edge step " + juce::String (rep.boundaryStepDb, 1) + " dB";
        updateButtons();
        repaint();
    }

    void AudioEditorView::applySpectral()
    {
        const auto* c = clip();
        if (c == nullptr || ! hasSpectralSelection())
        {
            specStatus = "Select a time-frequency region on the spectrogram first.";
            repaint();
            return;
        }
        stopSpectralPreview();
        const auto req = buildSpectralRequest (dsp::spectralRepair::Operation::attenuate, false);
        dsp::spectralRepair::Report rep;
        const auto res = studio.applySpectralRepair (clipId, req, false, &rep);
        if (! res.ok())
        {
            specStatus = juce::String::fromUTF8 (res.message().c_str());
            repaint();
            return;
        }
        specStatus = juce::String::fromUTF8 (spectralOperationLabel (req).c_str())
                     + " applied | Atten " + juce::String (rep.selectedAttenuationDb, 1) + " dB (Ctrl+Z undoes)";
        specCacheFile.clear();
        specSelLowHz = specSelHighHz = 0.0f;
        specPolygon.clear();
        specSelSourceFile.clear();
        specSelRevision = 0;
        refresh();
    }

    void AudioEditorView::clearSpectralSelection()
    {
        stopSpectralPreview();
        selTo = selFrom;
        specSelLowHz = specSelHighHz = 0.0f;
        specPolygon.clear();
        specSelSourceFile.clear();
        specSelRevision = 0;
        specStatus.clear();
        updateButtons();
        repaint();
    }

    // F04 · Room Tail Reduction — Mr DeReverb helpers (ADR-0155) -----------------------
    void AudioEditorView::openDeReverbForPreview()
    {
        if (spectralMode)
        {
            spectralMode = false;
            spectralButton.setToggleState (false, juce::dontSendNotification);
            stopSpectralPreview();
        }
        deReverbMode = true;
        deReverbButton.setToggleState (true, juce::dontSendNotification);
        estimateDeReverb();
        resized();
        updateButtons();
        repaint();
    }

    dsp::deReverb::Request AudioEditorView::buildDeReverbRequest (bool removedOnly) const
    {
        dsp::deReverb::Request req;
        req.reduction = static_cast<float> (std::max (0, deRevRedBox.getSelectedId())) / 100.0f;
        req.dryBlend  = static_cast<float> (std::max (0, deRevDryBox.getSelectedId() - 1)) / 100.0f;
        req.removedOnly = removedOnly;

        const auto* c = clip();
        if (c != nullptr)
        {
            const juce::File srcFile (juce::String::fromUTF8 (c->audioFile.c_str()));
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            if (auto reader = std::unique_ptr<juce::AudioFormatReader> (fm.createReaderFor (srcFile)))
            {
                const double sr = reader->sampleRate > 0.0 ? reader->sampleRate : 48000.0;
                if (hasRange())
                {
                    req.fromSample = static_cast<int> (std::floor ((c->audioOffsetSeconds + std::min (selFrom, selTo)) * sr));
                    req.toSample   = static_cast<int> (std::ceil  ((c->audioOffsetSeconds + std::max (selFrom, selTo)) * sr));
                }
                else
                {
                    req.fromSample = static_cast<int> (std::floor (c->audioOffsetSeconds * sr));
                    req.toSample   = static_cast<int> (std::ceil  ((c->audioOffsetSeconds + clipSeconds()) * sr));
                }
            }
        }
        return req;
    }

    void AudioEditorView::estimateDeReverb()
    {
        const auto* c = clip();
        if (c == nullptr)
            return;
        juce::AudioBuffer<float> audio;
        double rate = 0.0;
        const juce::File srcFile (juce::String::fromUTF8 (c->audioFile.c_str()));
        if (auto r = readAudioFile (srcFile, audio, rate); ! r.ok())
        {
            deReverbStatus = juce::String::fromUTF8 (r.message().c_str());
            repaint();
            return;
        }
        const auto req = buildDeReverbRequest (false);
        std::vector<const float*> ptrs (static_cast<size_t> (audio.getNumChannels()));
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            ptrs[static_cast<size_t> (ch)] = audio.getReadPointer (ch);
        deReverbEstimate = dsp::deReverb::estimateDecay (ptrs, audio.getNumSamples(), rate, req.fromSample, req.toSample);
        deReverbEstimateFile = c->audioFile;
        deReverbStatus = juce::String::fromUTF8 (deReverbEstimate.summary.c_str());
        repaint();
    }

    void AudioEditorView::stopDeReverbPreview()
    {
        if (deReverbPreviewActive)
        {
            deReverbPreviewActive = false;
            deReverbPreviewRemoved = false;
            studio.clearPitchTuneAudition();
            if (deReverbPreviewFile.existsAsFile())
                deReverbPreviewFile.deleteFile();
            deReverbPreviewFile = juce::File();
            updateButtons();
            repaint();
        }
    }

    void AudioEditorView::previewDeReverb (bool removedOnly)
    {
        const auto* c = clip();
        if (c == nullptr)
            return;
        stopDeReverbPreview();

        juce::AudioBuffer<float> audio;
        double rate = 0.0;
        const juce::File srcFile (juce::String::fromUTF8 (c->audioFile.c_str()));
        if (auto r = readAudioFile (srcFile, audio, rate); ! r.ok())
        {
            deReverbStatus = juce::String::fromUTF8 (r.message().c_str());
            repaint();
            return;
        }

        const auto req = buildDeReverbRequest (removedOnly);
        juce::AudioBuffer<float> processed;
        dsp::deReverb::Report rep;
        if (auto r = ms::app::applyDeReverb (audio, rate, req, processed, &rep); ! r.ok())
        {
            deReverbStatus = juce::String::fromUTF8 (r.message().c_str());
            repaint();
            return;
        }
        deReverbEstimate = rep.estimate;
        deReverbEstimateFile = c->audioFile;

        deReverbPreviewFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getNonexistentChildFile ("ms_dereverb_preview", ".wav", false);
        if (auto r = writeFloatWav (deReverbPreviewFile, processed, rate); ! r.ok())
        {
            deReverbStatus = juce::String::fromUTF8 (r.message().c_str());
            repaint();
            return;
        }

        deReverbPreviewActive = true;
        deReverbPreviewRemoved = removedOnly;
        engine::ProjectPlayer::PitchTuneAudition aud;
        aud.clipId = clipId;
        aud.fileOverride = deReverbPreviewFile.getFullPathName().toStdString();
        studio.setPitchTuneAudition (std::move (aud));
        deReverbStatus = (removedOnly ? "Monitoring REMOVED room tail" : "Previewing Mr DeReverb")
                         + juce::String (" | Avg tail atten ") + juce::String (rep.avgTailAttenDb, 1) + " dB";
        updateButtons();
        repaint();
    }

    void AudioEditorView::applyDeReverb()
    {
        const auto* c = clip();
        if (c == nullptr)
            return;
        stopDeReverbPreview();
        const auto req = buildDeReverbRequest (false);
        dsp::deReverb::Report rep;
        const auto res = studio.applyDeReverb (clipId, req, false, &rep);
        if (! res.ok())
        {
            deReverbStatus = juce::String::fromUTF8 (res.message().c_str());
            repaint();
            return;
        }
        deReverbEstimate = rep.estimate;
        deReverbStatus = juce::String::fromUTF8 (deReverbOperationLabel (req).c_str())
                         + " applied | Avg tail atten " + juce::String (rep.avgTailAttenDb, 1) + " dB (Ctrl+Z undoes)";
        refresh();
    }

    // F05 · Mouth Click & Plosive Repair helpers (ADR-0156) ---------------------------
    void AudioEditorView::openMouthRepairForPreview()
    {
        if (spectralMode)
        {
            spectralMode = false;
            spectralButton.setToggleState (false, juce::dontSendNotification);
            stopSpectralPreview();
        }
        if (deReverbMode)
        {
            deReverbMode = false;
            deReverbButton.setToggleState (false, juce::dontSendNotification);
            stopDeReverbPreview();
        }
        mouthMode = true;
        mouthButton.setToggleState (true, juce::dontSendNotification);
        zoomToFit();
        scanMouthEvents();
        resized();
        updateButtons();
        repaint();
    }

    void AudioEditorView::scanMouthEvents()
    {
        const auto* c = clip();
        if (c == nullptr)
            return;
        stopMouthPreview();

        juce::AudioBuffer<float> audio;
        double rate = 0.0;
        const juce::File srcFile (juce::String::fromUTF8 (c->audioFile.c_str()));
        if (auto r = readAudioFile (srcFile, audio, rate); ! r.ok())
        {
            mouthStatus = juce::String::fromUTF8 (r.message().c_str());
            repaint();
            return;
        }

        dsp::mouthRepair::DetectOptions opts;
        opts.fromSample = static_cast<int> (std::floor (c->audioOffsetSeconds * rate));
        opts.toSample   = static_cast<int> (std::ceil  ((c->audioOffsetSeconds + clipSeconds()) * rate));
        std::vector<const float*> ptrs (static_cast<size_t> (audio.getNumChannels()));
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            ptrs[static_cast<size_t> (ch)] = audio.getReadPointer (ch);

        mouthEvents = dsp::mouthRepair::detect (ptrs, audio.getNumSamples(), rate, opts);
        mouthScanSampleRate = rate;
        mouthScanFile = c->audioFile;
        selectedMouthIdx = mouthEvents.empty() ? -1 : 0;

        int clicks = 0, plosives = 0;
        for (const auto& ev : mouthEvents)
        {
            if (ev.kind == dsp::mouthRepair::EventKind::mouthClick) ++clicks;
            else ++plosives;
        }
        mouthStatus = juce::String (clicks) + (clicks == 1 ? " click, " : " clicks, ")
                      + juce::String (plosives) + (plosives == 1 ? " plosive" : " plosives")
                      + (mouthEvents.empty() ? " (clean)" : " | review Prev/Next & Skip/Accept");
        updateButtons();
        repaint();
    }

    void AudioEditorView::selectMouthEvent (int index)
    {
        if (index < 0 || index >= static_cast<int> (mouthEvents.size()))
            return;
        selectedMouthIdx = index;
        const auto* c = clip();
        if (c != nullptr && mouthScanSampleRate > 0.0)
        {
            const auto& ev = mouthEvents[static_cast<size_t> (index)];
            const double t0 = std::max (0.0, static_cast<double> (ev.startSample) / mouthScanSampleRate - c->audioOffsetSeconds);
            const double t1 = std::min (clipSeconds(), static_cast<double> (ev.endSample) / mouthScanSampleRate - c->audioOffsetSeconds);
            selFrom = t0;
            selTo = t1;
            const juce::String kind = ev.kind == dsp::mouthRepair::EventKind::mouthClick ? "Click" : "Plosive";
            mouthStatus = "#" + juce::String (index + 1) + "/" + juce::String (static_cast<int> (mouthEvents.size()))
                          + " " + kind + " @ " + juce::String (t0, 3) + " s ("
                          + (ev.accepted ? "Accepted" : "Skipped") + ")";
        }
        updateButtons();
        repaint();
    }

    void AudioEditorView::toggleCurrentMouthEventAccepted()
    {
        if (selectedMouthIdx < 0 || selectedMouthIdx >= static_cast<int> (mouthEvents.size()))
            return;
        stopMouthPreview();
        mouthEvents[static_cast<size_t> (selectedMouthIdx)].accepted = ! mouthEvents[static_cast<size_t> (selectedMouthIdx)].accepted;
        selectMouthEvent (selectedMouthIdx);
    }

    void AudioEditorView::stopMouthPreview()
    {
        if (mouthPreviewActive)
        {
            mouthPreviewActive = false;
            mouthPreviewRemoved = false;
            studio.clearPitchTuneAudition();
            if (mouthPreviewFile.existsAsFile())
                mouthPreviewFile.deleteFile();
            mouthPreviewFile = juce::File();
            updateButtons();
            repaint();
        }
    }

    void AudioEditorView::previewMouthRepair (bool removedOnly)
    {
        const auto* c = clip();
        if (c == nullptr || mouthEvents.empty())
            return;
        stopMouthPreview();

        juce::AudioBuffer<float> audio;
        double rate = 0.0;
        const juce::File srcFile (juce::String::fromUTF8 (c->audioFile.c_str()));
        if (auto r = readAudioFile (srcFile, audio, rate); ! r.ok())
        {
            mouthStatus = juce::String::fromUTF8 (r.message().c_str());
            repaint();
            return;
        }

        dsp::mouthRepair::ApplyRequest req;
        req.events = mouthEvents;
        req.removedOnly = removedOnly;

        juce::AudioBuffer<float> processed;
        dsp::mouthRepair::ApplyReport rep;
        if (auto r = ms::app::applyMouthRepair (audio, rate, req, processed, &rep); ! r.ok())
        {
            mouthStatus = juce::String::fromUTF8 (r.message().c_str());
            repaint();
            return;
        }

        mouthPreviewFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                               .getNonexistentChildFile ("ms_mouth_preview", ".wav", false);
        if (auto r = writeFloatWav (mouthPreviewFile, processed, rate); ! r.ok())
        {
            mouthStatus = juce::String::fromUTF8 (r.message().c_str());
            repaint();
            return;
        }

        mouthPreviewActive = true;
        mouthPreviewRemoved = removedOnly;
        engine::ProjectPlayer::PitchTuneAudition aud;
        aud.clipId = clipId;
        aud.fileOverride = mouthPreviewFile.getFullPathName().toStdString();
        studio.setPitchTuneAudition (std::move (aud));
        mouthStatus = (removedOnly ? "Monitoring REMOVED clicks/plosives" : "Previewing accepted repairs")
                      + juce::String (" (") + juce::String (rep.clicksRepaired) + " clicks, "
                      + juce::String (rep.plosivesRepaired) + " plosives, "
                      + juce::String (rep.eventsSkipped) + " skipped)";
        updateButtons();
        repaint();
    }

    void AudioEditorView::applyMouthRepair (bool selectedOnly)
    {
        const auto* c = clip();
        if (c == nullptr || mouthEvents.empty())
            return;
        stopMouthPreview();

        dsp::mouthRepair::ApplyRequest req;
        if (selectedOnly)
        {
            if (selectedMouthIdx < 0 || selectedMouthIdx >= static_cast<int> (mouthEvents.size()))
                return;
            auto ev = mouthEvents[static_cast<size_t> (selectedMouthIdx)];
            ev.accepted = true;
            req.events.push_back (ev);
        }
        else
        {
            req.events = mouthEvents;
        }

        dsp::mouthRepair::ApplyReport rep;
        const auto res = studio.applyMouthRepair (clipId, req, false, &rep);
        if (! res.ok())
        {
            mouthStatus = juce::String::fromUTF8 (res.message().c_str());
            repaint();
            return;
        }
        mouthEvents.clear();
        selectedMouthIdx = -1;
        mouthStatus = juce::String::fromUTF8 (mouthRepairOperationLabel (rep).c_str())
                      + " applied (" + juce::String (rep.eventsSkipped) + " skipped | 1-step Ctrl+Z undoes)";
        refresh();
    }
}
