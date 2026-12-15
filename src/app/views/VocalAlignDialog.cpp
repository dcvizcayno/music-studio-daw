#include "VocalAlignDialog.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        class VocalAlignWindow final : public juce::DialogWindow
        {
        public:
            VocalAlignWindow (Studio& studio, model::Id initialLead, double fromBeat, double toBeat)
                : juce::DialogWindow ("Vocal Align (Lead to Doubles)", colour::canvas, true)
            {
                setUsingNativeTitleBar (true);
                setResizable (true, true);
                setResizeLimits (700, 540, 1180, 860);
                setContentOwned (new VocalAlignDialog (studio, initialLead, fromBeat, toBeat,
                                                       [this] { closeButtonPressed(); }), true);
                centreWithSize (780, 590);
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
            double sq = 0.0;
            for (int c = 0; c < ch; ++c)
            {
                const auto* p = buf.getReadPointer (c);
                for (int i = 0; i < n; ++i)
                    sq += static_cast<double> (p[i]) * static_cast<double> (p[i]);
            }
            return std::sqrt (sq / static_cast<double> (ch * n));
        }
    }

    void VocalAlignDialog::open (Studio& studio, model::Id initialLeadTrack, double initialFromBeat, double initialToBeat)
    {
        new VocalAlignWindow (studio, initialLeadTrack, initialFromBeat, initialToBeat);
    }

    VocalAlignDialog::VocalAlignDialog (Studio& s, model::Id initialLeadTrack,
                                        double initialFromBeat, double initialToBeat,
                                        std::function<void()> onClose)
        : studio (s), closeCallback (std::move (onClose))
    {
        for (auto* lbl : { &leadLabel, &inspectLabel, &rangeLabel, &strengthLabel })
        {
            lbl->setFont (font (type::label, Weight::medium));
            lbl->setColour (juce::Label::textColourId, colour::textDim);
            addAndMakeVisible (*lbl);
        }

        leadBox.onChange = [this]
        {
            stopPreview();
            const auto lead = selectedLeadId();
            for (auto& t : tracks)
            {
                if (t.id == lead)
                    t.checkedAsDouble = false;
                t.analyzed = false;
            }
            inspectDoubleBox.clear (juce::dontSendNotification);
            int id = 1;
            int selectId = 0;
            for (const auto& t : tracks)
            {
                if (t.id == lead)
                    continue;
                inspectDoubleBox.addItem (t.name, id);
                if (t.id == inspectedDoubleId || selectId == 0)
                    selectId = id;
                ++id;
            }
            if (selectId > 0)
            {
                inspectDoubleBox.setSelectedId (selectId, juce::dontSendNotification);
                int idx = 0;
                for (const auto& t : tracks)
                {
                    if (t.id == lead) continue;
                    if (++idx == selectId) { inspectedDoubleId = t.id; break; }
                }
            }
            else
            {
                inspectedDoubleId = model::invalidId;
            }
            updateReadouts();
            repaint();
        };
        addAndMakeVisible (leadBox);

        inspectDoubleBox.onChange = [this]
        {
            stopPreview();
            const int chosen = inspectDoubleBox.getSelectedId();
            const auto lead = selectedLeadId();
            int idx = 0;
            for (const auto& t : tracks)
            {
                if (t.id == lead) continue;
                if (++idx == chosen) { inspectedDoubleId = t.id; break; }
            }
            updateReadouts();
            repaint();
        };
        addAndMakeVisible (inspectDoubleBox);

        selectAllDoublesButton.setTooltip ("Checks every audio track other than the Lead as a double target.");
        selectAllDoublesButton.onClick = [this]
        {
            const auto lead = selectedLeadId();
            for (auto& t : tracks)
                t.checkedAsDouble = (t.id != lead);
            updateReadouts();
            repaint();
        };
        addAndMakeVisible (selectAllDoublesButton);

        for (auto* sl : { &fromBeatSlider, &toBeatSlider })
        {
            sl->setSliderStyle (juce::Slider::LinearHorizontal);
            sl->setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            sl->onValueChange = [this]
            {
                if (toBeatSlider.getValue() < fromBeatSlider.getValue() + 0.25)
                    toBeatSlider.setValue (fromBeatSlider.getValue() + 0.25, juce::dontSendNotification);
                updateReadouts();
            };
            addAndMakeVisible (*sl);
        }

        rangeReadout.setFont (monoFont (type::caption));
        rangeReadout.setColour (juce::Label::textColourId, colour::text);
        addAndMakeVisible (rangeReadout);

        analyzeButton.setTooltip ("Analyzes phrase starts, consonants, missing words, and breaths off the audio thread without changing the song.");
        analyzeButton.onClick = [this] { runAnalysis(); };
        addAndMakeVisible (analyzeButton);

        protectBreathsToggle.setColour (juce::ToggleButton::textColourId, colour::text);
        protectBreathsToggle.setToggleState (true, juce::dontSendNotification);
        protectBreathsToggle.setTooltip ("Keeps detected unvoiced breath spans at 1:1 local speed so breaths remain natural.");
        protectBreathsToggle.onClick = [this] { repaint(); };
        addAndMakeVisible (protectBreathsToggle);

        clearManualButton.onClick = [this] { clearManualAnchors(); };
        addAndMakeVisible (clearManualButton);

        statusLabel.setFont (font (type::body, Weight::medium));
        statusLabel.setColour (juce::Label::textColourId, colour::text);
        addAndMakeVisible (statusLabel);

        strengthSlider.setSliderStyle (juce::Slider::LinearHorizontal);
        strengthSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        strengthSlider.setRange (0.0, 100.0, 1.0);
        strengthSlider.setDoubleClickReturnValue (true, 100.0);
        strengthSlider.setValue (100.0, juce::dontSendNotification);
        strengthSlider.setTooltip ("0% keeps original double timing; 100% aligns confident matched phrases tightly to the Lead.");
        strengthSlider.onValueChange = [this]
        {
            updateReadouts();
            repaint();
            if (previewState == PreviewState::aligned)
                startPreview (true);
        };
        addAndMakeVisible (strengthSlider);

        strengthReadout.setFont (monoFont (type::caption));
        strengthReadout.setColour (juce::Label::textColourId, colour::text);
        addAndMakeVisible (strengthReadout);

        playOriginalButton.setTooltip ("Audition Lead + original Double in memory (zero disk writes).");
        playOriginalButton.onClick = [this] { startPreview (false); };
        addAndMakeVisible (playOriginalButton);

        playAlignedButton.setTooltip ("Audition Lead + pitch-preserved aligned Double at matched RMS level.");
        playAlignedButton.onClick = [this] { startPreview (true); };
        addAndMakeVisible (playAlignedButton);

        stopPreviewButton.onClick = [this] { stopPreview(); };
        addAndMakeVisible (stopPreviewButton);

        applyButton.setTooltip ("Renders aligned audio for all checked Double tracks into non-destructive WAV copies as one undo step. Lead stays untouched.");
        applyButton.onClick = [this] { applyNow(); };
        addAndMakeVisible (applyButton);

        closeButton.onClick = [this]
        {
            stopPreview();
            if (closeCallback)
                closeCallback();
        };
        addAndMakeVisible (closeButton);

        populateTracks (initialLeadTrack);
        initRange (initialFromBeat, initialToBeat);
        updateReadouts();
    }

    VocalAlignDialog::~VocalAlignDialog()
    {
        stopPreview();
    }

    void VocalAlignDialog::populateTracks (model::Id preferredLead)
    {
        tracks.clear();
        leadBox.clear (juce::dontSendNotification);

        const auto& song = studio.project();
        int itemId = 1;
        int leadSelectId = 1;
        for (const auto& t : song.tracks)
        {
            if (t.kind != model::TrackKind::audio)
                continue;
            TrackItem item;
            item.id = t.id;
            item.name = t.name.empty() ? ("Audio Track " + juce::String (itemId))
                                       : juce::String::fromUTF8 (t.name.c_str());
            tracks.push_back (std::move (item));
            leadBox.addItem (tracks.back().name, itemId);
            if (preferredLead != model::invalidId && t.id == preferredLead)
                leadSelectId = itemId;
            ++itemId;
        }

        if (tracks.empty())
        {
            leadBox.addItem ("No audio tracks in song", 1);
            leadBox.setSelectedId (1, juce::dontSendNotification);
            return;
        }

        leadBox.setSelectedId (leadSelectId, juce::dontSendNotification);
        const auto leadId = selectedLeadId();
        bool checkedFirst = false;
        for (auto& t : tracks)
        {
            if (t.id != leadId && ! checkedFirst)
            {
                t.checkedAsDouble = true;
                inspectedDoubleId = t.id;
                checkedFirst = true;
            }
        }
        leadBox.onChange();
    }

    void VocalAlignDialog::initRange (double fromBeat, double toBeat)
    {
        const auto& song = studio.project();
        double maxBeat = 16.0;
        for (const auto& t : song.tracks)
            for (const auto& c : t.clips)
                maxBeat = std::max (maxBeat, c.endBeat());

        fromBeatSlider.setRange (0.0, std::max (4.0, maxBeat - 0.25), 0.25);
        toBeatSlider.setRange (0.25, std::max (4.0, maxBeat), 0.25);

        if (toBeat > fromBeat + 0.1)
        {
            fromBeatSlider.setValue (std::clamp (fromBeat, 0.0, maxBeat), juce::dontSendNotification);
            toBeatSlider.setValue (std::clamp (toBeat, fromBeat + 0.25, maxBeat), juce::dontSendNotification);
        }
        else if (song.loopEnabled && song.loopEndBeat > song.loopStartBeat + 0.25)
        {
            fromBeatSlider.setValue (song.loopStartBeat, juce::dontSendNotification);
            toBeatSlider.setValue (song.loopEndBeat, juce::dontSendNotification);
        }
        else
        {
            fromBeatSlider.setValue (0.0, juce::dontSendNotification);
            toBeatSlider.setValue (std::min (maxBeat, 16.0), juce::dontSendNotification);
        }
    }

    model::Id VocalAlignDialog::selectedLeadId() const noexcept
    {
        const int idx = leadBox.getSelectedItemIndex();
        if (idx >= 0 && idx < static_cast<int> (tracks.size()))
            return tracks[static_cast<size_t> (idx)].id;
        return model::invalidId;
    }

    VocalAlignDialog::TrackItem* VocalAlignDialog::inspectedDouble() noexcept
    {
        for (auto& t : tracks)
            if (t.id == inspectedDoubleId)
                return &t;
        return nullptr;
    }

    const VocalAlignDialog::TrackItem* VocalAlignDialog::inspectedDouble() const noexcept
    {
        for (const auto& t : tracks)
            if (t.id == inspectedDoubleId)
                return &t;
        return nullptr;
    }

    std::vector<dsp::VocalAlignAnchor> VocalAlignDialog::combinedAnchors (const TrackItem& item) const
    {
        std::vector<dsp::VocalAlignAnchor> out;
        // Manual anchors override nearby automatic anchors (within 35 ms).
        for (const auto& autoA : item.analysis.anchors)
        {
            const bool overridden = std::any_of (item.manualAnchors.begin(), item.manualAnchors.end(),
                                                 [&] (const dsp::VocalAlignAnchor& m)
                                                 {
                                                     return std::abs (m.leadTimeSec - autoA.leadTimeSec) < 0.035;
                                                 });
            if (! overridden)
                out.push_back (autoA);
        }
        for (const auto& m : item.manualAnchors)
            out.push_back (m);
        return out;
    }

    bool VocalAlignDialog::extractTrackAudio (model::Id trackId, double fromBeat, double toBeat,
                                              double& sampleRateOut, juce::AudioBuffer<float>& stereoOut,
                                              std::vector<float>& monoOut) const
    {
        const auto& song = studio.project();
        const auto* tr = song.findTrack (trackId);
        if (tr == nullptr || toBeat <= fromBeat + 1.0e-6)
            return false;

        const double devSr = studio.engine().deviceStatus().sampleRate;
        double sr = devSr >= 8000.0 ? devSr : 48000.0;
        for (const auto& c : tr->clips)
        {
            if (c.kind != model::ClipKind::audio) continue;
            if (const auto asset = studio.player().loadAudio (c.audioFile))
                if (asset->sampleRate >= 8000.0) { sr = asset->sampleRate; break; }
        }
        sampleRateOut = sr;

        const double winStartSec = song.secondsAt (fromBeat);
        const double winEndSec = song.secondsAt (toBeat);
        const double winLenSec = winEndSec - winStartSec;
        if (winLenSec <= 0.01)
            return false;

        const int totalFrames = std::max (64, static_cast<int> (std::llround (winLenSec * sr)));
        stereoOut.setSize (2, totalFrames);
        stereoOut.clear();
        monoOut.assign (static_cast<size_t> (totalFrames), 0.0f);

        for (const auto& clip : tr->clips)
        {
            if (clip.kind != model::ClipKind::audio || clip.muted)
                continue;
            const auto asset = studio.player().loadAudio (clip.audioFile);
            if (asset == nullptr || asset->buffer.getNumSamples() <= 0 || asset->sampleRate < 8000.0)
                continue;

            const double clipStartSec = song.secondsAt (clip.startBeat);
            const double clipEndSec = song.secondsAt (clip.endBeat());
            const double ovStart = std::max (winStartSec, clipStartSec);
            const double ovEnd = std::min (winEndSec, clipEndSec);
            if (ovEnd <= ovStart)
                continue;

            const auto dstStart = static_cast<std::int64_t> (std::llround ((ovStart - winStartSec) * sr));
            const auto copyFrames = static_cast<std::int64_t> (std::llround ((ovEnd - ovStart) * sr));
            const double srcBaseSec = clip.audioOffsetSeconds + (ovStart - clipStartSec);
            const int srcCh = asset->buffer.getNumChannels();
            const int srcN = asset->buffer.getNumSamples();

            auto* dstL = stereoOut.getWritePointer (0);
            auto* dstR = stereoOut.getWritePointer (1);
            for (std::int64_t i = 0; i < copyFrames; ++i)
            {
                const auto di = dstStart + i;
                if (di < 0 || di >= totalFrames) continue;
                const double srcSec = srcBaseSec + static_cast<double> (i) / sr;
                const auto si = static_cast<std::int64_t> (std::llround (srcSec * asset->sampleRate));
                if (si < 0 || si >= srcN) continue;
                const float l = asset->buffer.getSample (0, static_cast<int> (si)) * clip.gain;
                const float r = (srcCh >= 2 ? asset->buffer.getSample (1, static_cast<int> (si)) * clip.gain : l);
                dstL[di] += l;
                dstR[di] += r;
                monoOut[static_cast<size_t> (di)] += 0.5f * (l + r);
            }
        }
        return true;
    }

    void VocalAlignDialog::runAnalysis()
    {
        stopPreview();
        const auto leadId = selectedLeadId();
        const double fBeat = fromBeatSlider.getValue();
        const double tBeat = toBeatSlider.getValue();

        juce::AudioBuffer<float> leadStereo;
        if (! extractTrackAudio (leadId, fBeat, tBeat, activeSampleRate, leadStereo, cachedLeadMono))
        {
            statusLabel.setText ("Select a valid Lead vocal track and non-empty beat range.", juce::dontSendNotification);
            return;
        }
        activeDurationSec = static_cast<double> (cachedLeadMono.size()) / activeSampleRate;

        dsp::VocalAlignOptions opts;
        opts.protectBreaths = protectBreathsToggle.getToggleState();
        opts.strength = strengthSlider.getValue() * 0.01;

        int analyzedCount = 0;
        for (auto& t : tracks)
        {
            if (t.id == leadId || (! t.checkedAsDouble && t.id != inspectedDoubleId))
                continue;
            juce::AudioBuffer<float> dblStereo;
            double dblSr = activeSampleRate;
            if (! extractTrackAudio (t.id, fBeat, tBeat, dblSr, dblStereo, t.snapshotMono))
                continue;
            t.analysis = dsp::analyzeVocalAlign (cachedLeadMono, t.snapshotMono, activeSampleRate, opts);
            t.analyzed = true;
            ++analyzedCount;
        }

        if (analyzedCount == 0)
            statusLabel.setText ("Check at least one Double track to analyze.", juce::dontSendNotification);
        updateReadouts();
        repaint();
    }

    void VocalAlignDialog::startPreview (bool aligned)
    {
        const auto* dbl = inspectedDouble();
        if (dbl == nullptr)
            return;
        if (! dbl->analyzed || cachedLeadMono.empty())
            runAnalysis();
        dbl = inspectedDouble();
        if (dbl == nullptr || ! dbl->analyzed || cachedLeadMono.empty() || dbl->snapshotMono.empty())
            return;

        const int n = static_cast<int> (std::min (cachedLeadMono.size(), dbl->snapshotMono.size()));
        if (n < 64)
            return;

        std::vector<float> dblToPlay = dbl->snapshotMono;
        if (aligned)
        {
            dsp::VocalAlignOptions opts;
            opts.strength = strengthSlider.getValue() * 0.01;
            opts.protectBreaths = protectBreathsToggle.getToggleState();
            const auto tmap = dsp::buildMonotonicTimeMap (activeDurationSec, combinedAnchors (*dbl),
                                                          dbl->analysis.protectedBreaths, opts);
            dblToPlay.assign (static_cast<size_t> (n), 0.0f);
            (void) dsp::renderVocalAlign (dbl->snapshotMono.data(), nullptr, n, activeSampleRate,
                                          tmap, dblToPlay.data(), nullptr, nullptr);
        }

        juce::AudioBuffer<float> mix (2, n);
        auto* outL = mix.getWritePointer (0);
        auto* outR = mix.getWritePointer (1);
        for (int i = 0; i < n; ++i)
        {
            // Center Lead + aligned Double cleanly so timing tightness is immediately audible.
            const float m = 0.5f * (cachedLeadMono[static_cast<size_t> (i)] + dblToPlay[static_cast<size_t> (i)]);
            outL[i] = m;
            outR[i] = m;
        }

        // Level-match preview to avoid loudness bias.
        const double rms = computeRms (mix);
        if (rms > 1.0e-5)
        {
            const float peak = mix.getMagnitude (0, n);
            if (peak > 0.92f)
                mix.applyGain (0.92f / peak);
        }

        previewState = aligned ? PreviewState::aligned : PreviewState::original;
        studio.previewBuffer (mix, activeSampleRate, 0.0, 0.0f);
        updateReadouts();
    }

    void VocalAlignDialog::stopPreview()
    {
        if (previewState != PreviewState::stopped)
        {
            studio.stopPreview();
            previewState = PreviewState::stopped;
            updateReadouts();
        }
    }

    void VocalAlignDialog::applyNow()
    {
        stopPreview();
        const auto leadId = selectedLeadId();
        const double fBeat = fromBeatSlider.getValue();
        const double tBeat = toBeatSlider.getValue();

        // Ensure every checked double is analyzed before rendering.
        bool anyUnanalyzed = false;
        for (const auto& t : tracks)
            if (t.id != leadId && t.checkedAsDouble && ! t.analyzed)
                anyUnanalyzed = true;
        if (anyUnanalyzed || cachedLeadMono.empty())
            runAnalysis();

        dsp::VocalAlignOptions opts;
        opts.strength = strengthSlider.getValue() * 0.01;
        opts.protectBreaths = protectBreathsToggle.getToggleState();

        std::vector<Studio::VocalAlignRenderTarget> targets;
        for (const auto& t : tracks)
        {
            if (t.id == leadId || ! t.checkedAsDouble)
                continue;

            juce::AudioBuffer<float> srcStereo;
            std::vector<float> srcMono;
            double sr = activeSampleRate;
            if (! extractTrackAudio (t.id, fBeat, tBeat, sr, srcStereo, srcMono))
                continue;

            const double dur = static_cast<double> (srcStereo.getNumSamples()) / sr;
            const auto tmap = dsp::buildMonotonicTimeMap (dur, combinedAnchors (t),
                                                          t.analysis.protectedBreaths, opts);

            Studio::VocalAlignRenderTarget target;
            target.doubleTrackId = t.id;
            target.sampleRate = sr;
            target.fromBeat = fBeat;
            target.toBeat = tBeat;
            target.strength = opts.strength;
            target.alignedBuffer.setSize (2, srcStereo.getNumSamples());

            if (! dsp::renderVocalAlign (srcStereo.getReadPointer (0), srcStereo.getReadPointer (1),
                                         srcStereo.getNumSamples(), sr, tmap,
                                         target.alignedBuffer.getWritePointer (0),
                                         target.alignedBuffer.getWritePointer (1), nullptr))
            {
                statusLabel.setText ("Vocal Align render failed on " + t.name + ".", juce::dontSendNotification);
                return;
            }
            targets.push_back (std::move (target));
        }

        const auto res = studio.applyVocalAlign (leadId, targets);
        if (res.failed())
        {
            statusLabel.setText (juce::String::fromUTF8 (res.message().c_str()), juce::dontSendNotification);
            return;
        }
        statusLabel.setText ("Applied Vocal Align to " + juce::String (static_cast<int> (targets.size()))
                             + (targets.size() == 1 ? " double" : " doubles")
                             + " (1 undo step; Lead & original WAVs preserved).",
                             juce::dontSendNotification);
    }

    void VocalAlignDialog::clearManualAnchors()
    {
        if (auto* d = inspectedDouble())
        {
            d->manualAnchors.clear();
            updateReadouts();
            repaint();
        }
    }

    double VocalAlignDialog::xToTimeSec (float x) const noexcept
    {
        if (anchorLaneArea.getWidth() <= 1 || activeDurationSec <= 0.0)
            return 0.0;
        const double u = std::clamp (static_cast<double> (x - anchorLaneArea.getX()) / static_cast<double> (anchorLaneArea.getWidth()), 0.0, 1.0);
        return u * activeDurationSec;
    }

    float VocalAlignDialog::timeSecToX (double t) const noexcept
    {
        if (activeDurationSec <= 0.0)
            return static_cast<float> (anchorLaneArea.getX());
        const double u = std::clamp (t / activeDurationSec, 0.0, 1.0);
        return static_cast<float> (anchorLaneArea.getX()) + static_cast<float> (u * anchorLaneArea.getWidth());
    }

    void VocalAlignDialog::mouseDown (const juce::MouseEvent& e)
    {
        // Click in doubles checklist toggles checked state for multi-double batch alignment.
        if (doublesListArea.contains (e.getPosition()))
        {
            const auto lead = selectedLeadId();
            int row = 0;
            const int rowH = 22;
            for (auto& t : tracks)
            {
                if (t.id == lead) continue;
                const auto r = juce::Rectangle<int> (doublesListArea.getX(), doublesListArea.getY() + row * rowH,
                                                     doublesListArea.getWidth(), rowH);
                if (r.contains (e.getPosition()))
                {
                    t.checkedAsDouble = ! t.checkedAsDouble;
                    inspectedDoubleId = t.id;
                    int boxIdx = 1;
                    for (const auto& q : tracks)
                    {
                        if (q.id == lead) continue;
                        if (q.id == t.id) { inspectDoubleBox.setSelectedId (boxIdx, juce::dontSendNotification); break; }
                        ++boxIdx;
                    }
                    updateReadouts();
                    repaint();
                    return;
                }
                ++row;
            }
            return;
        }

        // Click in anchor lane adds or drags a manual anchor (doubleTimeSec -> leadTimeSec).
        if (anchorLaneArea.contains (e.getPosition()))
        {
            auto* dbl = inspectedDouble();
            if (dbl == nullptr || activeDurationSec <= 0.05)
                return;
            const double tSec = xToTimeSec (static_cast<float> (e.x));
            // Hit-test existing manual anchor
            for (size_t i = 0; i < dbl->manualAnchors.size(); ++i)
            {
                if (std::abs (timeSecToX (dbl->manualAnchors[i].leadTimeSec) - static_cast<float> (e.x)) <= 8.0f)
                {
                    if (e.mods.isPopupMenu())
                    {
                        dbl->manualAnchors.erase (dbl->manualAnchors.begin() + static_cast<std::ptrdiff_t> (i));
                        updateReadouts();
                        repaint();
                        return;
                    }
                    draggingManual = true;
                    draggedManualIndex = static_cast<int> (i);
                    return;
                }
            }
            // Create new manual anchor anchored at doubleTimeSec = tSec; dragging moves leadTimeSec!
            dsp::VocalAlignAnchor m;
            m.leadTimeSec = tSec;
            m.doubleTimeSec = tSec;
            m.timingErrorMs = 0.0;
            m.confidence = 1.0;
            m.status = dsp::VocalAlignAnchorStatus::manual;
            m.isManual = true;
            m.label = "Manual";
            dbl->manualAnchors.push_back (m);
            draggingManual = true;
            draggedManualIndex = static_cast<int> (dbl->manualAnchors.size()) - 1;
            updateReadouts();
            repaint();
        }
    }

    void VocalAlignDialog::mouseDrag (const juce::MouseEvent& e)
    {
        if (! draggingManual)
            return;
        auto* dbl = inspectedDouble();
        if (dbl == nullptr || draggedManualIndex < 0 || draggedManualIndex >= static_cast<int> (dbl->manualAnchors.size()))
            return;
        auto& m = dbl->manualAnchors[static_cast<size_t> (draggedManualIndex)];
        const double targetLead = xToTimeSec (static_cast<float> (e.x));
        // Clamp manual anchor within +-180 ms of source position so extreme drags stay bounded.
        m.leadTimeSec = std::clamp (targetLead, std::max (0.0, m.doubleTimeSec - 0.18),
                                    std::min (activeDurationSec, m.doubleTimeSec + 0.18));
        m.timingErrorMs = (m.doubleTimeSec - m.leadTimeSec) * 1000.0;
        updateReadouts();
        repaint();
    }

    void VocalAlignDialog::mouseUp (const juce::MouseEvent&)
    {
        draggingManual = false;
        draggedManualIndex = -1;
    }

    void VocalAlignDialog::updateReadouts()
    {
        const double bpb = std::max (1.0, studio.project().beatsPerBar());
        const double fB = fromBeatSlider.getValue();
        const double tB = toBeatSlider.getValue();
        rangeReadout.setText ("Bar " + juce::String (fB / bpb + 1.0, 1) + " - " + juce::String (tB / bpb + 1.0, 1),
                              juce::dontSendNotification);
        strengthReadout.setText (juce::String (static_cast<int> (std::llround (strengthSlider.getValue()))) + "%",
                                 juce::dontSendNotification);

        const auto lead = selectedLeadId();
        int checkedCount = 0;
        for (const auto& t : tracks)
            if (t.id != lead && t.checkedAsDouble)
                ++checkedCount;

        const bool valid = (lead != model::invalidId && tracks.size() >= 2);
        analyzeButton.setEnabled (valid);
        playOriginalButton.setEnabled (valid && inspectedDouble() != nullptr);
        playAlignedButton.setEnabled (valid && inspectedDouble() != nullptr);
        stopPreviewButton.setEnabled (previewState != PreviewState::stopped);
        applyButton.setEnabled (valid && checkedCount > 0);
        applyButton.setButtonText (checkedCount > 1 ? ("Apply to " + juce::String (checkedCount) + " doubles")
                                                    : "Apply to checked");

        if (! valid)
        {
            statusLabel.setColour (juce::Label::textColourId, colour::warning);
            statusLabel.setText ("Add a Lead audio track and at least one Double audio track.", juce::dontSendNotification);
            return;
        }

        const auto* dbl = inspectedDouble();
        if (dbl == nullptr || ! dbl->analyzed)
        {
            statusLabel.setColour (juce::Label::textColourId, colour::text);
            statusLabel.setText ("Ready. Click Analyze to detect phrase timing differences, breaths, and missing words.", juce::dontSendNotification);
            return;
        }

        statusLabel.setColour (juce::Label::textColourId, colour::text);
        juce::String text = dbl->name + ": " + juce::String::fromUTF8 (dbl->analysis.summary.c_str());
        if (dbl->analysis.matchedCount > 0)
            text += "  Median offset: " + juce::String (dbl->analysis.medianAbsErrorMs, 1) + " ms";
        if (! dbl->manualAnchors.empty())
            text += "  |  " + juce::String (static_cast<int> (dbl->manualAnchors.size())) + " manual anchor(s)";
        statusLabel.setText (text, juce::dontSendNotification);
    }

    void VocalAlignDialog::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);

        // Doubles multi-select checklist box
        if (! doublesListArea.isEmpty())
        {
            g.setColour (colour::panel);
            g.fillRoundedRectangle (doublesListArea.toFloat(), 4.0f);
            g.setColour (colour::line);
            g.drawRoundedRectangle (doublesListArea.toFloat(), 4.0f, 1.0f);

            const auto lead = selectedLeadId();
            int row = 0;
            const int rowH = 22;
            g.setFont (font (type::caption));
            for (const auto& t : tracks)
            {
                if (t.id == lead) continue;
                const auto r = juce::Rectangle<int> (doublesListArea.getX() + 6, doublesListArea.getY() + row * rowH,
                                                     doublesListArea.getWidth() - 12, rowH);
                if (r.getBottom() > doublesListArea.getBottom()) break;
                g.setColour (t.id == inspectedDoubleId ? colour::accent : colour::text);
                const juce::String mark = t.checkedAsDouble ? "[x] " : "[ ] ";
                g.drawText (mark + t.name + (t.analyzed ? (" (" + juce::String (t.analysis.matchedCount) + " matched)") : ""),
                            r, juce::Justification::centredLeft, true);
                ++row;
            }
        }

        // Anchor & timing-difference visualization lane
        if (! anchorLaneArea.isEmpty())
        {
            auto box = anchorLaneArea.toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (box, 4.0f);
            g.setColour (colour::line);
            g.drawRoundedRectangle (box, 4.0f, 1.0f);

            const float midY = box.getCentreY();
            g.setColour (colour::hairline);
            g.drawHorizontalLine (static_cast<int> (midY), box.getX() + 4.0f, box.getRight() - 4.0f);

            g.setFont (font (type::caption));
            g.setColour (colour::textFaint);
            g.drawText ("Lead (fixed)", box.withHeight (18.0f).reduced (6, 0).toNearestInt(), juce::Justification::centredLeft);
            g.drawText ("Double (click/drag to add manual anchor; right-click removes)",
                        box.withY (box.getBottom() - 18.0f).withHeight (18.0f).reduced (6, 0).toNearestInt(),
                        juce::Justification::centredLeft);

            const auto* dbl = inspectedDouble();
            if (dbl != nullptr && dbl->analyzed && activeDurationSec > 0.01)
            {
                // Draw protected breath bands
                if (protectBreathsToggle.getToggleState())
                {
                    for (const auto& br : dbl->analysis.protectedBreaths)
                    {
                        const float x0 = timeSecToX (br.startSec);
                        const float x1 = timeSecToX (br.endSec);
                        g.setColour (colour::warning.withAlpha (0.20f));
                        g.fillRect (x0, box.getY() + 18.0f, std::max (2.0f, x1 - x0), box.getHeight() - 36.0f);
                    }
                }

                // Draw matched / unforced / manual anchor connectors
                for (const auto& a : combinedAnchors (*dbl))
                {
                    const float xLead = timeSecToX (a.leadTimeSec);
                    const float xDbl = timeSecToX (a.doubleTimeSec);
                    if (a.status == dsp::VocalAlignAnchorStatus::missingWord
                        || a.status == dsp::VocalAlignAnchorStatus::uncertain)
                    {
                        g.setColour (colour::warning);
                        g.drawVerticalLine (static_cast<int> (xLead), box.getY() + 20.0f, box.getBottom() - 20.0f);
                        continue;
                    }
                    const auto col = a.isManual ? colour::accent : colour::success;
                    g.setColour (col);
                    g.drawLine (xLead, box.getY() + 24.0f, xDbl, box.getBottom() - 24.0f, a.isManual ? 2.2f : 1.5f);
                    g.fillEllipse (xLead - 3.5f, box.getY() + 20.5f, 7.0f, 7.0f);
                    g.fillEllipse (xDbl - 3.5f, box.getBottom() - 27.5f, 7.0f, 7.0f);
                }
            }
        }
    }

    void VocalAlignDialog::resized()
    {
        auto r = getLocalBounds().reduced (16);

        // Row 1: Lead & Inspected Double
        auto row1 = r.removeFromTop (28);
        leadLabel.setBounds (row1.removeFromLeft (120));
        leadBox.setBounds (row1.removeFromLeft (175));
        row1.removeFromLeft (14);
        inspectLabel.setBounds (row1.removeFromLeft (105));
        selectAllDoublesButton.setBounds (row1.removeFromRight (96));
        row1.removeFromRight (8);
        inspectDoubleBox.setBounds (row1);
        r.removeFromTop (10);

        // Row 2: Beat selection + Analyze
        auto row2 = r.removeFromTop (28);
        rangeLabel.setBounds (row2.removeFromLeft (120));
        analyzeButton.setBounds (row2.removeFromRight (96));
        row2.removeFromRight (8);
        rangeReadout.setBounds (row2.removeFromRight (115));
        const int half = row2.getWidth() / 2;
        fromBeatSlider.setBounds (row2.removeFromLeft (half).reduced (2, 0));
        toBeatSlider.setBounds (row2.reduced (2, 0));
        r.removeFromTop (10);

        // Row 3: Breath protection + Clear manual
        auto row3 = r.removeFromTop (24);
        clearManualButton.setBounds (row3.removeFromRight (148));
        protectBreathsToggle.setBounds (row3);
        r.removeFromTop (8);

        statusLabel.setBounds (r.removeFromTop (22));
        r.removeFromTop (8);

        // Middle area: Doubles multi-select checklist (left) + Anchor timeline (right)
        auto mid = r.removeFromTop (220);
        doublesListArea = mid.removeFromLeft (205);
        mid.removeFromLeft (12);
        anchorLaneArea = mid;
        r.removeFromTop (12);

        // Strength slider
        auto rowStr = r.removeFromTop (26);
        strengthLabel.setBounds (rowStr.removeFromLeft (110));
        strengthReadout.setBounds (rowStr.removeFromRight (52));
        strengthSlider.setBounds (rowStr.reduced (6, 0));
        r.removeFromTop (10);

        // Preview A/B row
        auto rowPrev = r.removeFromTop (30);
        playOriginalButton.setBounds (rowPrev.removeFromLeft (160));
        rowPrev.removeFromLeft (8);
        playAlignedButton.setBounds (rowPrev.removeFromLeft (160));
        rowPrev.removeFromLeft (8);
        stopPreviewButton.setBounds (rowPrev.removeFromLeft (80));

        // Bottom bar
        auto bottom = r.removeFromBottom (32);
        closeButton.setBounds (bottom.removeFromRight (88));
        bottom.removeFromRight (8);
        applyButton.setBounds (bottom.removeFromRight (150));
    }
}
