#include "PhaseAlignDialog.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        class PhaseAlignWindow final : public juce::DialogWindow
        {
        public:
            PhaseAlignWindow (Studio& studio, model::Id initialReferenceTrack)
                : juce::DialogWindow ("Phase Align (Two Microphones)", colour::canvas, true)
            {
                setUsingNativeTitleBar (true);
                setResizable (true, true);
                setResizeLimits (640, 480, 1020, 760);
                setContentOwned (new PhaseAlignDialog (studio, initialReferenceTrack, [this] { closeButtonPressed(); }), true);
                centreWithSize (700, 520);
                setVisible (true);
            }

            void closeButtonPressed() override { delete this; }
        };

        double computeRms (const juce::AudioBuffer<float>& buf) noexcept
        {
            const int ch = buf.getNumChannels();
            const int n = buf.getNumSamples();
            if (ch <= 0 || n <= 0)
                return 0.0;
            double sum = 0.0;
            for (int c = 0; c < ch; ++c)
            {
                const auto* p = buf.getReadPointer (c);
                for (int i = 0; i < n; ++i)
                    sum += static_cast<double> (p[i]) * static_cast<double> (p[i]);
            }
            return std::sqrt (sum / static_cast<double> (ch * n));
        }

        double trackAudioEndSeconds (const model::Project& song, const model::Track& track) noexcept
        {
            double endSec = 0.0;
            for (const auto& c : track.clips)
                if (c.kind == model::ClipKind::audio)
                    endSec = std::max (endSec, song.secondsAt (c.endBeat()));
            return endSec;
        }
    }

    void PhaseAlignDialog::open (Studio& studio, model::Id initialReferenceTrack)
    {
        new PhaseAlignWindow (studio, initialReferenceTrack);
    }

    PhaseAlignDialog::PhaseAlignDialog (Studio& s, model::Id initialReferenceTrack, std::function<void()> onClose)
        : studio (s), closeCallback (std::move (onClose))
    {
        for (auto* lbl : { &refLabel, &targetLabel, &windowLabel, &shiftLabel })
        {
            lbl->setFont (font (type::label, Weight::medium));
            lbl->setColour (juce::Label::textColourId, colour::textDim);
            addAndMakeVisible (*lbl);
        }

        refBox.onChange = [this]
        {
            stopAudition();
            hasAnalysis = false;
            autoDetectRepresentativeWindow();
            updateReadouts();
            repaint();
        };
        addAndMakeVisible (refBox);

        targetBox.onChange = [this]
        {
            stopAudition();
            hasAnalysis = false;
            hasAppliedInSession = false;
            captureBaselineForCurrentTarget();
            autoDetectRepresentativeWindow();
            updateReadouts();
            repaint();
        };
        addAndMakeVisible (targetBox);

        windowStartSlider.setSliderStyle (juce::Slider::LinearHorizontal);
        windowStartSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        windowStartSlider.setRange (0.0, 60.0, 0.05);
        windowStartSlider.setValue (0.0, juce::dontSendNotification);
        windowStartSlider.onValueChange = [this] { updateReadouts(); };
        addAndMakeVisible (windowStartSlider);

        windowStartReadout.setFont (monoFont (type::caption));
        windowStartReadout.setColour (juce::Label::textColourId, colour::text);
        addAndMakeVisible (windowStartReadout);

        windowLengthSlider.setSliderStyle (juce::Slider::LinearHorizontal);
        windowLengthSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        windowLengthSlider.setRange (0.25, 4.0, 0.05);
        windowLengthSlider.setValue (1.5, juce::dontSendNotification);
        windowLengthSlider.onValueChange = [this] { updateReadouts(); };
        addAndMakeVisible (windowLengthSlider);

        windowLengthReadout.setFont (monoFont (type::caption));
        windowLengthReadout.setColour (juce::Label::textColourId, colour::text);
        addAndMakeVisible (windowLengthReadout);

        autoWindowButton.setTooltip ("Centers the representative window on the loudest overlapping region of A and B.");
        autoWindowButton.onClick = [this] { autoDetectRepresentativeWindow(); updateReadouts(); };
        addAndMakeVisible (autoWindowButton);

        signLegendLabel.setFont (font (type::caption));
        signLegendLabel.setColour (juce::Label::textColourId, colour::textDim);
        signLegendLabel.setText ("Sign: + samples advances Target B earlier (if B arrives 48 samples late at 48 kHz, advance B by +48 / +1.00 ms); - samples delays Target B later. Reference A stays fixed.",
                                 juce::dontSendNotification);
        addAndMakeVisible (signLegendLabel);

        analyzeButton.setTooltip ("Runs signed-lag normalized cross-correlation over the representative window without modifying the song.");
        analyzeButton.onClick = [this] { runAnalysis(); };
        addAndMakeVisible (analyzeButton);

        statusLabel.setFont (font (type::body, Weight::medium));
        statusLabel.setColour (juce::Label::textColourId, colour::text);
        addAndMakeVisible (statusLabel);

        metricsLabel.setFont (monoFont (type::caption));
        metricsLabel.setColour (juce::Label::textColourId, colour::textDim);
        addAndMakeVisible (metricsLabel);

        shiftSlider.setSliderStyle (juce::Slider::LinearHorizontal);
        shiftSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        shiftSlider.setRange (-2048.0, 2048.0, 1.0);
        shiftSlider.setDoubleClickReturnValue (true, 0.0);
        shiftSlider.setValue (0.0, juce::dontSendNotification);
        shiftSlider.setTooltip ("Manual fixed shift for Target B in samples. Positive advances B earlier; negative delays B later.");
        shiftSlider.onValueChange = [this]
        {
            updateReadouts();
            if (auditionState == AuditionState::aligned)
                startAudition (true);
        };
        addAndMakeVisible (shiftSlider);

        shiftMsLabel.setFont (monoFont (type::caption));
        shiftMsLabel.setColour (juce::Label::textColourId, colour::text);
        addAndMakeVisible (shiftMsLabel);

        invertToggle.setColour (juce::ToggleButton::textColourId, colour::text);
        invertToggle.setTooltip ("Flips Target B polarity (180 deg) independently from the timing shift.");
        invertToggle.onClick = [this]
        {
            updateReadouts();
            if (auditionState == AuditionState::aligned)
                startAudition (true);
        };
        addAndMakeVisible (invertToggle);

        monoModeToggle.setColour (juce::ToggleButton::textColourId, colour::text);
        monoModeToggle.setToggleState (true, juce::dontSendNotification);
        monoModeToggle.setTooltip ("Mono sums Reference A and Target B to reveal phase cancellation immediately. Turn off to audition in stereo (A left, B right).");
        monoModeToggle.onClick = [this]
        {
            if (auditionState != AuditionState::stopped)
                startAudition (auditionState == AuditionState::aligned);
        };
        addAndMakeVisible (monoModeToggle);

        playOriginalButton.setTooltip ("Audition Reference A + unshifted Target B at matched RMS level.");
        playOriginalButton.onClick = [this] { startAudition (false); };
        addAndMakeVisible (playOriginalButton);

        playAlignedButton.setTooltip ("Audition Reference A + shifted/inverted Target B at matched RMS level.");
        playAlignedButton.onClick = [this] { startAudition (true); };
        addAndMakeVisible (playAlignedButton);

        stopPreviewButton.onClick = [this] { stopAudition(); };
        addAndMakeVisible (stopPreviewButton);

        applyButton.setTooltip ("Applies the fixed shift and polarity to Target B as one reversible undo step. Reference A stays fixed.");
        applyButton.onClick = [this] { applyNow(); };
        addAndMakeVisible (applyButton);

        resetButton.setTooltip ("Resets Shift to 0 and Polarity to normal, restoring Target B if already applied.");
        resetButton.onClick = [this] { resetNow(); };
        addAndMakeVisible (resetButton);

        closeButton.onClick = [this]
        {
            stopAudition();
            if (closeCallback)
                closeCallback();
        };
        addAndMakeVisible (closeButton);

        populateTracks (initialReferenceTrack);
        captureBaselineForCurrentTarget();
        autoDetectRepresentativeWindow();
        updateReadouts();
    }

    PhaseAlignDialog::~PhaseAlignDialog()
    {
        stopAudition();
    }

    void PhaseAlignDialog::populateTracks (model::Id preferredRef)
    {
        audioTracks.clear();
        refBox.clear (juce::dontSendNotification);
        targetBox.clear (juce::dontSendNotification);

        const auto& song = studio.project();
        int itemId = 1;
        int refSelectId = 1;
        for (const auto& t : song.tracks)
        {
            if (t.kind != model::TrackKind::audio)
                continue;
            const juce::String name = t.name.empty() ? ("Audio Track " + juce::String (itemId))
                                                     : juce::String::fromUTF8 (t.name.c_str());
            audioTracks.push_back ({ t.id, name });
            refBox.addItem (name, itemId);
            targetBox.addItem (name, itemId);
            if (preferredRef != model::invalidId && t.id == preferredRef)
                refSelectId = itemId;
            ++itemId;
        }

        if (audioTracks.empty())
        {
            refBox.addItem ("No audio tracks in song", 1);
            targetBox.addItem ("No audio tracks in song", 1);
            refBox.setSelectedId (1, juce::dontSendNotification);
            targetBox.setSelectedId (1, juce::dontSendNotification);
            return;
        }

        refBox.setSelectedId (refSelectId, juce::dontSendNotification);
        int targetSelectId = (audioTracks.size() >= 2) ? (refSelectId == 1 ? 2 : 1) : 1;
        targetBox.setSelectedId (targetSelectId, juce::dontSendNotification);
    }

    model::Id PhaseAlignDialog::selectedRefTrackId() const noexcept
    {
        const int idx = refBox.getSelectedItemIndex();
        if (idx >= 0 && idx < static_cast<int> (audioTracks.size()))
            return audioTracks[static_cast<size_t> (idx)].id;
        return model::invalidId;
    }

    model::Id PhaseAlignDialog::selectedTargetTrackId() const noexcept
    {
        const int idx = targetBox.getSelectedItemIndex();
        if (idx >= 0 && idx < static_cast<int> (audioTracks.size()))
            return audioTracks[static_cast<size_t> (idx)].id;
        return model::invalidId;
    }

    void PhaseAlignDialog::captureBaselineForCurrentTarget()
    {
        targetBaseline = studio.capturePhaseAlignBaseline (selectedTargetTrackId());
        if (targetBaseline.valid)
        {
            shiftSlider.setValue (0.0, juce::dontSendNotification);
            invertToggle.setToggleState (targetBaseline.invertPolarity, juce::dontSendNotification);
        }
    }

    void PhaseAlignDialog::autoDetectRepresentativeWindow()
    {
        const auto& song = studio.project();
        const auto* ref = song.findTrack (selectedRefTrackId());
        const auto* tgt = song.findTrack (selectedTargetTrackId());
        if (ref == nullptr || tgt == nullptr)
            return;

        double refStart = 1.0e9, refEnd = 0.0;
        for (const auto& c : ref->clips)
            if (c.kind == model::ClipKind::audio)
            {
                refStart = std::min (refStart, song.secondsAt (c.startBeat));
                refEnd = std::max (refEnd, song.secondsAt (c.endBeat()));
            }
        double tgtStart = 1.0e9, tgtEnd = 0.0;
        for (const auto& c : tgt->clips)
            if (c.kind == model::ClipKind::audio)
            {
                tgtStart = std::min (tgtStart, song.secondsAt (c.startBeat));
                tgtEnd = std::max (tgtEnd, song.secondsAt (c.endBeat()));
            }

        const double maxSpan = std::max ({ 4.0, trackAudioEndSeconds (song, *ref), trackAudioEndSeconds (song, *tgt) });
        windowStartSlider.setRange (0.0, std::max (0.5, maxSpan), 0.05);

        const double ovStart = std::max (refStart, tgtStart);
        const double ovEnd = std::min (refEnd, tgtEnd);
        if (ovEnd > ovStart + 0.1)
        {
            const double len = std::clamp (ovEnd - ovStart, 0.25, 2.0);
            const double start = std::clamp (ovStart, 0.0, std::max (0.0, maxSpan - len));
            windowStartSlider.setValue (start, juce::dontSendNotification);
            windowLengthSlider.setValue (len, juce::dontSendNotification);
        }
        else
        {
            windowStartSlider.setValue (0.0, juce::dontSendNotification);
            windowLengthSlider.setValue (1.5, juce::dontSendNotification);
        }
    }

    bool PhaseAlignDialog::extractWindowSnapshots (std::vector<float>& refMono,
                                                   std::vector<float>& tgtMono,
                                                   double& sampleRateOut) const
    {
        refMono.clear();
        tgtMono.clear();
        const auto& song = studio.project();
        const auto* refTrack = song.findTrack (selectedRefTrackId());
        const auto* tgtTrack = song.findTrack (selectedTargetTrackId());
        if (refTrack == nullptr || tgtTrack == nullptr || refTrack->id == tgtTrack->id)
            return false;

        const double devSr = studio.engine().deviceStatus().sampleRate;
        double sr = devSr >= 8000.0 ? devSr : 48000.0;
        for (const auto* tr : { refTrack, tgtTrack })
        {
            for (const auto& c : tr->clips)
            {
                if (c.kind != model::ClipKind::audio)
                    continue;
                if (const auto asset = studio.player().loadAudio (c.audioFile))
                {
                    if (asset->sampleRate >= 8000.0)
                    {
                        sr = asset->sampleRate;
                        break;
                    }
                }
            }
        }
        sampleRateOut = sr;

        const double winStartSec = windowStartSlider.getValue();
        const double winLenSec = std::clamp (windowLengthSlider.getValue(), 0.25, 4.0);
        const auto totalFrames = static_cast<size_t> (std::max<std::int64_t> (256, static_cast<std::int64_t> (std::llround (winLenSec * sr))));
        refMono.assign (totalFrames, 0.0f);
        tgtMono.assign (totalFrames, 0.0f);

        auto renderTrack = [&] (const model::Track& tr, std::vector<float>& dst, bool applyPolarity)
        {
            float pol = 1.0f;
            if (applyPolarity && tr.mixerChannel >= 0 && tr.mixerChannel < static_cast<int> (song.mixer.size()))
                pol = song.mixer[static_cast<size_t> (tr.mixerChannel)].invertPolarity ? -1.0f : 1.0f;

            for (const auto& clip : tr.clips)
            {
                if (clip.kind != model::ClipKind::audio || clip.muted)
                    continue;
                const auto asset = studio.player().loadAudio (clip.audioFile);
                if (asset == nullptr || asset->buffer.getNumSamples() <= 0 || asset->sampleRate < 8000.0)
                    continue;

                const double clipStartSec = song.secondsAt (clip.startBeat);
                const double clipEndSec = song.secondsAt (clip.endBeat());
                const double ovStart = std::max (winStartSec, clipStartSec);
                const double ovEnd = std::min (winStartSec + winLenSec, clipEndSec);
                if (ovEnd <= ovStart)
                    continue;

                const auto dstStart = static_cast<std::int64_t> (std::llround ((ovStart - winStartSec) * sr));
                const auto copyFrames = static_cast<std::int64_t> (std::llround ((ovEnd - ovStart) * sr));
                const double srcBaseSec = clip.audioOffsetSeconds + (ovStart - clipStartSec);
                const int srcCh = asset->buffer.getNumChannels();
                const int srcSamples = asset->buffer.getNumSamples();
                const float gain = clip.gain * pol;

                for (std::int64_t i = 0; i < copyFrames; ++i)
                {
                    const auto di = dstStart + i;
                    if (di < 0 || di >= static_cast<std::int64_t> (totalFrames))
                        continue;
                    const double srcSec = srcBaseSec + static_cast<double> (i) / sr;
                    const auto si = static_cast<std::int64_t> (std::llround (srcSec * asset->sampleRate));
                    if (si < 0 || si >= srcSamples)
                        continue;
                    float v = asset->buffer.getSample (0, static_cast<int> (si));
                    if (srcCh >= 2)
                        v = 0.5f * (v + asset->buffer.getSample (1, static_cast<int> (si)));
                    dst[static_cast<size_t> (di)] += v * gain;
                }
            }
        };

        renderTrack (*refTrack, refMono, true);
        // For Target B, analyze the baseline (un-inverted) audio so polarity detection reflects the raw pair.
        renderTrack (*tgtTrack, tgtMono, false);
        return true;
    }

    void PhaseAlignDialog::runAnalysis()
    {
        stopAudition();
        if (! extractWindowSnapshots (cachedRefMono, cachedTgtMono, activeSampleRate))
        {
            hasAnalysis = false;
            statusLabel.setText ("Select two distinct audio tracks containing overlapping audio.", juce::dontSendNotification);
            metricsLabel.setText ({}, juce::dontSendNotification);
            repaint();
            return;
        }

        const double maxLagMs = 20.0;
        lastResult = dsp::analyzePhaseAlign (cachedRefMono, cachedTgtMono, activeSampleRate, maxLagMs);
        hasAnalysis = true;

        const int maxLagSamples = std::max (256, static_cast<int> (std::llround (maxLagMs * 0.001 * activeSampleRate)));
        shiftSlider.setRange (-static_cast<double> (maxLagSamples), static_cast<double> (maxLagSamples), 1.0);

        // Only populate proposed shift/polarity when confident! Uncertain material receives zero auto-change.
        if (lastResult.confident)
        {
            shiftSlider.setValue (static_cast<double> (lastResult.suggestedShiftSamples), juce::dontSendNotification);
            invertToggle.setToggleState (lastResult.invertPolarity, juce::dontSendNotification);
        }

        updateReadouts();
        repaint();
    }

    void PhaseAlignDialog::startAudition (bool aligned)
    {
        if (cachedRefMono.empty() || cachedTgtMono.empty())
        {
            if (! extractWindowSnapshots (cachedRefMono, cachedTgtMono, activeSampleRate))
                return;
        }

        const int n = static_cast<int> (std::min (cachedRefMono.size(), cachedTgtMono.size()));
        if (n < 64)
            return;

        const bool monoSum = monoModeToggle.getToggleState();
        const int shift = static_cast<int> (std::llround (shiftSlider.getValue()));
        const float inv = invertToggle.getToggleState() ? -1.0f : 1.0f;

        auto renderMix = [&] (int s, float polarity) -> juce::AudioBuffer<float>
        {
            juce::AudioBuffer<float> buf (2, n);
            auto* outL = buf.getWritePointer (0);
            auto* outR = buf.getWritePointer (1);
            for (int i = 0; i < n; ++i)
            {
                const float a = cachedRefMono[static_cast<size_t> (i)];
                const int ti = i + s;   // +s advances Target B earlier
                const float b = (ti >= 0 && ti < n) ? cachedTgtMono[static_cast<size_t> (ti)] * polarity : 0.0f;
                if (monoSum)
                {
                    const float m = 0.5f * (a + b);
                    outL[i] = m;
                    outR[i] = m;
                }
                else
                {
                    outL[i] = a;
                    outR[i] = b;
                }
            }
            return buf;
        };

        auto origBuf = renderMix (0, 1.0f);
        auto alignedBuf = renderMix (shift, inv);

        // Match RMS loudness between Original (A) and Aligned (B) so louder never biases the ear.
        const double rmsOrig = computeRms (origBuf);
        const double rmsAlgn = computeRms (alignedBuf);
        if (aligned && rmsOrig > 1.0e-5 && rmsAlgn > 1.0e-5)
        {
            const float scale = std::clamp (static_cast<float> (rmsOrig / rmsAlgn), 0.25f, 2.0f);
            alignedBuf.applyGain (scale);
            // Guard against clipping after level matching.
            const float peak = alignedBuf.getMagnitude (0, n);
            if (peak > 0.95f)
                alignedBuf.applyGain (0.95f / peak);
        }

        auditionState = aligned ? AuditionState::aligned : AuditionState::original;
        studio.previewBuffer (aligned ? alignedBuf : origBuf, activeSampleRate, 0.0, 0.0f);
        updateReadouts();
    }

    void PhaseAlignDialog::stopAudition()
    {
        if (auditionState != AuditionState::stopped)
        {
            studio.stopPreview();
            auditionState = AuditionState::stopped;
            updateReadouts();
        }
    }

    void PhaseAlignDialog::applyNow()
    {
        stopAudition();
        const auto refId = selectedRefTrackId();
        const auto tgtId = selectedTargetTrackId();
        if (refId == model::invalidId || tgtId == model::invalidId || refId == tgtId)
        {
            statusLabel.setText ("Select two different audio tracks before applying.", juce::dontSendNotification);
            return;
        }
        const int shift = static_cast<int> (std::llround (shiftSlider.getValue()));
        const bool inv = invertToggle.getToggleState();
        const auto res = studio.applyPhaseAlign (refId, tgtId, shift, activeSampleRate, inv, &targetBaseline);
        if (res.failed())
        {
            statusLabel.setText (juce::String::fromUTF8 (res.message().c_str()), juce::dontSendNotification);
            return;
        }
        hasAppliedInSession = true;
        statusLabel.setText ("Applied to Target B (1 undo step). Reference A stayed fixed.", juce::dontSendNotification);
        updateReadouts();
    }

    void PhaseAlignDialog::resetNow()
    {
        stopAudition();
        shiftSlider.setValue (0.0, juce::dontSendNotification);
        invertToggle.setToggleState (targetBaseline.valid ? targetBaseline.invertPolarity : false, juce::dontSendNotification);
        if (hasAppliedInSession && targetBaseline.valid)
        {
            const auto res = studio.resetPhaseAlign (targetBaseline);
            hasAppliedInSession = false;
            if (res.ok())
                statusLabel.setText ("Reset Target B to pre-align baseline (1 undo step).", juce::dontSendNotification);
        }
        else
        {
            statusLabel.setText ("Controls reset to 0 samples, normal polarity.", juce::dontSendNotification);
        }
        updateReadouts();
        repaint();
    }

    void PhaseAlignDialog::updateReadouts()
    {
        windowStartReadout.setText ("Start " + juce::String (windowStartSlider.getValue(), 2) + " s", juce::dontSendNotification);
        windowLengthReadout.setText ("Len " + juce::String (windowLengthSlider.getValue(), 2) + " s", juce::dontSendNotification);

        const int shift = static_cast<int> (std::llround (shiftSlider.getValue()));
        const double ms = static_cast<double> (shift) * 1000.0 / std::max (8000.0, activeSampleRate);
        const juce::String signPrefix = shift > 0 ? "+" : "";
        shiftMsLabel.setText (signPrefix + juce::String (shift) + " smp (" + signPrefix + juce::String (ms, 2) + " ms)",
                              juce::dontSendNotification);

        const bool validPair = selectedRefTrackId() != model::invalidId
                               && selectedTargetTrackId() != model::invalidId
                               && selectedRefTrackId() != selectedTargetTrackId();
        analyzeButton.setEnabled (validPair);
        playOriginalButton.setEnabled (validPair);
        playAlignedButton.setEnabled (validPair);
        applyButton.setEnabled (validPair);
        stopPreviewButton.setEnabled (auditionState != AuditionState::stopped);

        if (! validPair)
        {
            statusLabel.setColour (juce::Label::textColourId, colour::warning);
            statusLabel.setText ("Add or select two different audio tracks (Reference A and Target B).", juce::dontSendNotification);
            metricsLabel.setText ({}, juce::dontSendNotification);
            return;
        }

        if (! hasAnalysis)
        {
            statusLabel.setColour (juce::Label::textColourId, colour::text);
            statusLabel.setText ("Ready. Click Analyze to measure phase/time offset, or audition manually in Mono A/B.", juce::dontSendNotification);
            metricsLabel.setText ("Sample rate: " + juce::String (activeSampleRate / 1000.0, 1) + " kHz", juce::dontSendNotification);
            return;
        }

        if (lastResult.confident)
        {
            statusLabel.setColour (juce::Label::textColourId, colour::text);
            statusLabel.setText (juce::String::fromUTF8 (lastResult.explanation.c_str()), juce::dontSendNotification);
            const juce::String sPref = lastResult.suggestedShiftSamples > 0 ? "+" : "";
            metricsLabel.setText (
                "Suggested: " + sPref + juce::String (lastResult.suggestedShiftSamples) + " smp ("
                + sPref + juce::String (lastResult.suggestedShiftMs, 2) + " ms)  |  Polarity: "
                + (lastResult.invertPolarity ? "Invert (180 deg)" : "Normal")
                + "  |  Confidence: " + juce::String (static_cast<int> (std::llround (lastResult.confidence * 100.0))) + "%"
                + "  |  Corr: " + juce::String (lastResult.correlationBefore, 2) + " -> " + juce::String (lastResult.correlationAfter, 2),
                juce::dontSendNotification);
        }
        else
        {
            statusLabel.setColour (juce::Label::textColourId, colour::warning);
            statusLabel.setText (juce::String::fromUTF8 (dsp::phaseAlignStatusText (lastResult.status))
                                 + " - " + juce::String::fromUTF8 (lastResult.explanation.c_str()),
                                 juce::dontSendNotification);
            metricsLabel.setText (
                "Confidence: " + juce::String (static_cast<int> (std::llround (lastResult.confidence * 100.0))) + "%"
                + "  |  Corr at lag 0: " + juce::String (lastResult.correlationBefore, 2)
                + "  |  Automatic shift withheld (adjust manually by ear if desired)",
                juce::dontSendNotification);
        }
    }

    void PhaseAlignDialog::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);

        if (! correlationBarArea.isEmpty())
        {
            auto bar = correlationBarArea.toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (bar, 4.0f);
            g.setColour (colour::line);
            g.drawRoundedRectangle (bar, 4.0f, 1.0f);

            const float midX = bar.getCentreX();
            g.setColour (colour::textFaint);
            g.drawVerticalLine (static_cast<int> (midX), bar.getY() + 2.0f, bar.getBottom() - 2.0f);

            if (hasAnalysis)
            {
                auto drawMarker = [&] (double corr, juce::Colour c, float yOff, float h)
                {
                    const float norm = static_cast<float> (std::clamp (corr, -1.0, 1.0));
                    const float x1 = midX;
                    const float x2 = midX + norm * (bar.getWidth() * 0.48f);
                    g.setColour (c);
                    g.fillRoundedRectangle (std::min (x1, x2), bar.getY() + yOff,
                                            std::max (3.0f, std::abs (x2 - x1)), h, 2.0f);
                };
                drawMarker (lastResult.correlationBefore, colour::textDim.withAlpha (0.6f), 4.0f, 8.0f);
                drawMarker (lastResult.correlationAfter, lastResult.confident ? colour::accent : colour::warning, 14.0f, 10.0f);
            }

            g.setFont (font (type::caption));
            g.setColour (colour::textFaint);
            g.drawText ("-1.0 (out of phase)", bar.reduced (6, 0).toNearestInt(), juce::Justification::centredLeft);
            g.drawText ("0", bar.toNearestInt(), juce::Justification::centred);
            g.drawText ("+1.0 (in phase)", bar.reduced (6, 0).toNearestInt(), juce::Justification::centredRight);
        }
    }

    void PhaseAlignDialog::resized()
    {
        auto r = getLocalBounds().reduced (16);

        // Row 1: Reference A & Target B
        auto row1 = r.removeFromTop (28);
        refLabel.setBounds (row1.removeFromLeft (150));
        refBox.setBounds (row1.removeFromLeft (170));
        row1.removeFromLeft (16);
        targetLabel.setBounds (row1.removeFromLeft (150));
        targetBox.setBounds (row1);
        r.removeFromTop (10);

        // Row 2: Representative window
        auto row2 = r.removeFromTop (28);
        windowLabel.setBounds (row2.removeFromLeft (150));
        windowStartSlider.setBounds (row2.removeFromLeft (120));
        windowStartReadout.setBounds (row2.removeFromLeft (90));
        windowLengthSlider.setBounds (row2.removeFromLeft (100));
        windowLengthReadout.setBounds (row2.removeFromLeft (80));
        autoWindowButton.setBounds (row2.removeFromRight (96));
        r.removeFromTop (8);

        // Row 3: Sign legend + Analyze
        auto row3 = r.removeFromTop (36);
        analyzeButton.setBounds (row3.removeFromRight (100).reduced (0, 3));
        row3.removeFromRight (10);
        signLegendLabel.setBounds (row3);
        r.removeFromTop (10);

        // Row 4: Diagnostic status & metrics
        statusLabel.setBounds (r.removeFromTop (24));
        metricsLabel.setBounds (r.removeFromTop (22));
        r.removeFromTop (6);
        correlationBarArea = r.removeFromTop (28);
        r.removeFromTop (14);

        // Row 5: Manual Shift & Polarity
        auto row5 = r.removeFromTop (28);
        shiftLabel.setBounds (row5.removeFromLeft (120));
        shiftMsLabel.setBounds (row5.removeFromRight (160));
        shiftSlider.setBounds (row5.reduced (6, 0));
        r.removeFromTop (8);
        invertToggle.setBounds (r.removeFromTop (24));
        r.removeFromTop (12);

        // Row 6: Mono A/B audition
        monoModeToggle.setBounds (r.removeFromTop (24));
        r.removeFromTop (6);
        auto row6 = r.removeFromTop (30);
        playOriginalButton.setBounds (row6.removeFromLeft (145));
        row6.removeFromLeft (8);
        playAlignedButton.setBounds (row6.removeFromLeft (145));
        row6.removeFromLeft (8);
        stopPreviewButton.setBounds (row6.removeFromLeft (80));

        // Bottom bar: Apply / Reset / Close
        auto bottom = r.removeFromBottom (32);
        closeButton.setBounds (bottom.removeFromRight (88));
        bottom.removeFromRight (8);
        resetButton.setBounds (bottom.removeFromRight (88));
        bottom.removeFromRight (8);
        applyButton.setBounds (bottom.removeFromRight (110));
    }
}
