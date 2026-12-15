#include "RetrospectiveRecordDialog.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        juce::String formatBytes (std::uint64_t bytes)
        {
            if (bytes == 0)
                return "0 MB";
            const double mb = static_cast<double> (bytes) / (1024.0 * 1024.0);
            return juce::String (mb, mb < 10.0 ? 2 : 1) + " MB";
        }

        juce::String formatDuration (double sec)
        {
            if (sec < 60.0)
                return juce::String (sec, 1) + " s";
            const int mins = static_cast<int> (sec / 60.0);
            const double rem = sec - mins * 60.0;
            return juce::String (mins) + "m " + juce::String (rem, 1) + "s";
        }

        juce::String formatBar (double beat, double bpb)
        {
            const double bar = beat / std::max (1.0, bpb) + 1.0;
            return "Bar " + juce::String (bar, 2);
        }

        class RetrospectiveWindow final : public juce::DialogWindow
        {
        public:
            explicit RetrospectiveWindow (Studio& studio)
                : juce::DialogWindow ("Retrospective Record (Input History)", colour::canvas, true)
            {
                setUsingNativeTitleBar (true);
                setResizable (true, true);
                setResizeLimits (620, 460, 1100, 820);
                setContentOwned (new RetrospectiveRecordDialog (studio, [this] { closeButtonPressed(); }), true);
                centreWithSize (700, 520);
                setVisible (true);
            }

            void closeButtonPressed() override { delete this; }
        };
    }

    void RetrospectiveRecordDialog::open (Studio& studio)
    {
        new RetrospectiveWindow (studio);
    }

    RetrospectiveRecordDialog::RetrospectiveRecordDialog (Studio& s, std::function<void()> onClose)
        : studio (s), closeCallback (std::move (onClose))
    {
        enableToggle.setColour (juce::ToggleButton::textColourId, colour::text);
        enableToggle.setTooltip ("Captures only the selected physical input before arming, monitoring, and mix processing. Off by default.");
        enableToggle.onClick = [this]
        {
            auto cfg = studio.inputHistorySettings();
            cfg.enabled = enableToggle.getToggleState();
            studio.setInputHistorySettings (cfg);
            refreshCaptureStatus();
            reloadSnapshot();
        };
        addAndMakeVisible (enableToggle);

        for (auto* lbl : { &inputLabel, &durationLabel, &placementLabel })
        {
            lbl->setFont (font (type::label, Weight::medium));
            lbl->setColour (juce::Label::textColourId, colour::textDim);
            addAndMakeVisible (*lbl);
        }

        inputBox.onChange = [this]
        {
            const int idx = inputBox.getSelectedItemIndex();
            if (idx >= 0 && idx < static_cast<int> (inputChoices.size()))
            {
                auto cfg = studio.inputHistorySettings();
                cfg.firstInput = inputChoices[static_cast<size_t> (idx)].firstInput;
                cfg.numChannels = inputChoices[static_cast<size_t> (idx)].numChannels;
                studio.setInputHistorySettings (cfg);
                refreshCaptureStatus();
                reloadSnapshot();
            }
        };
        addAndMakeVisible (inputBox);

        for (const int sec : { 30, 60, 120, 300 })
            durationBox.addItem (sec < 60 ? juce::String (sec) + " s" : juce::String (sec / 60) + " min", sec);
        durationBox.onChange = [this]
        {
            const int sec = durationBox.getSelectedId();
            if (sec > 0)
            {
                auto cfg = studio.inputHistorySettings();
                cfg.seconds = sec;
                studio.setInputHistorySettings (cfg);
                refreshCaptureStatus();
            }
        };
        addAndMakeVisible (durationBox);

        memoryLabel.setFont (monoFont (type::caption));
        memoryLabel.setColour (juce::Label::textColourId, colour::textDim);
        memoryLabel.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (memoryLabel);

        statusLabel.setFont (font (type::label));
        statusLabel.setColour (juce::Label::textColourId, colour::text);
        addAndMakeVisible (statusLabel);

        refreshButton.onClick = [this] { reloadSnapshot(); };
        addAndMakeVisible (refreshButton);

        clearButton.onClick = [this]
        {
            if (previewActive)
                togglePreview();
            studio.clearInputHistory();
            reloadSnapshot();
            refreshCaptureStatus();
        };
        addAndMakeVisible (clearButton);

        audibleButton.onClick = [this] { applyQuickRange (0); };
        last15Button.onClick = [this] { applyQuickRange (1); };
        last30Button.onClick = [this] { applyQuickRange (2); };
        latestSegmentButton.onClick = [this] { applyQuickRange (3); };
        for (auto* b : { &audibleButton, &last15Button, &last30Button, &latestSegmentButton })
            addAndMakeVisible (*b);

        rangeLabel.setFont (monoFont (type::caption));
        rangeLabel.setColour (juce::Label::textColourId, colour::textDim);
        addAndMakeVisible (rangeLabel);

        placementBox.addItem ("Original timeline position (when continuous)", 1);
        placementBox.addItem ("At playhead", 2);
        placementBox.setSelectedId (1, juce::dontSendNotification);
        placementBox.onChange = [this] { updateRangeReadout(); };
        addAndMakeVisible (placementBox);

        placementDetailLabel.setFont (font (type::caption));
        placementDetailLabel.setColour (juce::Label::textColourId, colour::textDim);
        addAndMakeVisible (placementDetailLabel);

        previewButton.onClick = [this] { togglePreview(); };
        addAndMakeVisible (previewButton);

        recoverButton.setColour (juce::TextButton::buttonColourId, colour::accent);
        recoverButton.setColour (juce::TextButton::textColourOffId, colour::onAccent);
        recoverButton.onClick = [this] { recoverNow(); };
        addAndMakeVisible (recoverButton);

        cancelButton.onClick = [this]
        {
            if (previewActive)
                studio.stopPreview();
            if (closeCallback)
                closeCallback();
        };
        addAndMakeVisible (cancelButton);

        populateInputs();
        refreshCaptureStatus();
        reloadSnapshot();
        studio.addListener (this);
        startTimerHz (5);
    }

    RetrospectiveRecordDialog::~RetrospectiveRecordDialog()
    {
        if (previewActive)
            studio.stopPreview();
        studio.removeListener (this);
    }

    void RetrospectiveRecordDialog::timerCallback()
    {
        if (previewActive && ! studio.isPreviewing())
        {
            previewActive = false;
            previewButton.setButtonText ("Preview");
        }
        refreshCaptureStatus();
    }

    void RetrospectiveRecordDialog::populateInputs()
    {
        inputChoices.clear();
        inputBox.clear (juce::dontSendNotification);
        const auto names = studio.inputNames();
        const int count = std::max (2, static_cast<int> (names.size()));
        for (int i = 0; i < count; ++i)
        {
            const auto n = i < static_cast<int> (names.size())
                               ? juce::String::fromUTF8 (names[static_cast<size_t> (i)].c_str())
                               : "Input " + juce::String (i + 1);
            inputChoices.push_back ({ i, 1, n + " (Mono)" });
        }
        for (int i = 0; i + 1 < count; i += 2)
        {
            const auto n0 = i < static_cast<int> (names.size())
                                ? juce::String::fromUTF8 (names[static_cast<size_t> (i)].c_str())
                                : "Input " + juce::String (i + 1);
            const auto n1 = (i + 1) < static_cast<int> (names.size())
                                ? juce::String::fromUTF8 (names[static_cast<size_t> (i + 1)].c_str())
                                : "Input " + juce::String (i + 2);
            inputChoices.push_back ({ i, 2, n0 + " / " + n1 + " (Stereo)" });
        }

        const auto cfg = studio.inputHistorySettings();
        int selectedIdx = 0;
        for (size_t i = 0; i < inputChoices.size(); ++i)
        {
            inputBox.addItem (inputChoices[i].label, static_cast<int> (i) + 1);
            if (inputChoices[i].firstInput == cfg.firstInput && inputChoices[i].numChannels == cfg.numChannels)
                selectedIdx = static_cast<int> (i);
        }
        if (! inputChoices.empty())
            inputBox.setSelectedItemIndex (selectedIdx, juce::dontSendNotification);
    }

    void RetrospectiveRecordDialog::refreshCaptureStatus()
    {
        const auto cfg = studio.inputHistorySettings();
        enableToggle.setToggleState (cfg.enabled, juce::dontSendNotification);
        durationBox.setSelectedId (cfg.seconds, juce::dontSendNotification);

        const auto dev = studio.engine().deviceStatus();
        const double rate = dev.sampleRate > 0.0 ? dev.sampleRate : 48000.0;
        const auto payloadBytes = dsp::InputHistoryLog::payloadMemoryBytes (rate, cfg.numChannels, static_cast<double> (cfg.seconds));
        const auto boundedBytes = cfg.enabled ? studio.inputHistoryMemoryBytes()
                                              : dsp::InputHistoryLog::estimatedMemoryBytes (rate, cfg.numChannels, static_cast<double> (cfg.seconds));

        memoryLabel.setText (cfg.enabled
                                 ? "RAM: " + formatBytes (payloadBytes) + " audio (" + formatBytes (boundedBytes) + " bounded)"
                                 : "Est. RAM if enabled: " + formatBytes (payloadBytes),
                             juce::dontSendNotification);

        const double held = studio.inputHistorySeconds();
        const bool gaps = studio.inputHistoryHasGaps();
        if (! cfg.enabled)
        {
            statusLabel.setText (juce::String::fromUTF8 ("Off — no microphone samples are retained in memory."), juce::dontSendNotification);
            statusLabel.setColour (juce::Label::textColourId, colour::textDim);
        }
        else if (! studio.isInputHistoryCapturing())
        {
            statusLabel.setText ("Enabled for " + studio.inputHistorySourceLabel() + juce::String::fromUTF8 (" — waiting for active audio input."), juce::dontSendNotification);
            statusLabel.setColour (juce::Label::textColourId, colour::warning);
        }
        else
        {
            juce::String s = "Capturing " + studio.inputHistorySourceLabel() + juce::String::fromUTF8 (" · ")
                             + formatDuration (held) + " / " + formatDuration (static_cast<double> (cfg.seconds)) + " held";
            if (gaps)
                s << juce::String::fromUTF8 (" · Gaps detected (incomplete ranges flagged)");
            statusLabel.setText (s, juce::dontSendNotification);
            statusLabel.setColour (juce::Label::textColourId, gaps ? colour::warning : colour::text);
        }

        clearButton.setEnabled (held > 0.0 || ! snap.empty());
    }

    void RetrospectiveRecordDialog::reloadSnapshot()
    {
        snap = studio.snapshotInputHistory();
        if (snap.empty())
        {
            selStartFrame = 0;
            selEndFrame = 0;
        }
        else
        {
            const auto audible = snap.findAudibleSpan();
            if (audible.last > audible.first)
            {
                selStartFrame = audible.first;
                selEndFrame = audible.last;
            }
            else
            {
                const auto latest = snap.latestContiguousSpan();
                selStartFrame = latest.first;
                selEndFrame = latest.last;
            }
        }
        updateRangeReadout();
        repaint();
    }

    void RetrospectiveRecordDialog::applyQuickRange (int mode)
    {
        if (snap.empty())
            return;
        const auto latest = snap.latestContiguousSpan();
        if (mode == 0)
        {
            const auto a = snap.findAudibleSpan();
            if (a.last > a.first)
            {
                selStartFrame = a.first;
                selEndFrame = a.last;
            }
            else
            {
                selStartFrame = latest.first;
                selEndFrame = latest.last;
            }
        }
        else if (mode == 1 || mode == 2)
        {
            const double sec = (mode == 1 ? 15.0 : 30.0);
            const auto frames = static_cast<std::int64_t> (std::llround (sec * snap.sampleRate));
            selEndFrame = latest.last;
            selStartFrame = std::max (latest.first, latest.last - frames);
        }
        else
        {
            selStartFrame = latest.first;
            selEndFrame = latest.last;
        }
        updateRangeReadout();
        repaint();
    }

    void RetrospectiveRecordDialog::updateRangeReadout()
    {
        const bool hasAudio = ! snap.empty();
        for (auto* b : { &audibleButton, &last15Button, &last30Button, &latestSegmentButton })
            b->setEnabled (hasAudio);

        if (! hasAudio)
        {
            rangeLabel.setText ("No captured audio in snapshot. Enable capture and sing or play, then click Refresh.", juce::dontSendNotification);
            placementDetailLabel.setText ({}, juce::dontSendNotification);
            previewButton.setEnabled (false);
            recoverButton.setEnabled (false);
            return;
        }

        const auto lo = std::min (selStartFrame, selEndFrame);
        const auto hi = std::max (selStartFrame, selEndFrame);
        const auto ex = snap.extractRange (lo, hi);

        const double s0 = static_cast<double> (lo) / snap.sampleRate;
        const double s1 = static_cast<double> (hi) / snap.sampleRate;
        rangeLabel.setText ("Selected: " + formatDuration (s0) + " to " + formatDuration (s1)
                                + " (" + formatDuration (std::max (0.0, s1 - s0)) + ")"
                                + (snap.hasGaps() ? juce::String::fromUTF8 ("  ·  ") + juce::String (static_cast<int> (snap.gaps.size())) + " gap(s) in buffer" : juce::String()),
                            juce::dontSendNotification);

        if (ex.crossesGap || ! ex.valid)
        {
            placementDetailLabel.setColour (juce::Label::textColourId, colour::danger);
            placementDetailLabel.setText (juce::String::fromUTF8 (ex.placementReason.c_str()), juce::dontSendNotification);
            previewButton.setEnabled (false);
            recoverButton.setEnabled (false);
            return;
        }

        const auto bpb = studio.project().beatsPerBar();
        const bool wantOriginal = (placementBox.getSelectedId() == 1) && ex.unambiguousOriginalPlacement;
        placementBox.setItemEnabled (1, ex.unambiguousOriginalPlacement);
        if (! ex.unambiguousOriginalPlacement && placementBox.getSelectedId() == 1)
            placementBox.setSelectedId (2, juce::dontSendNotification);

        placementDetailLabel.setColour (juce::Label::textColourId, colour::textDim);
        if (wantOriginal)
        {
            placementDetailLabel.setText (juce::String::fromUTF8 (ex.placementReason.c_str())
                                              + "  (" + formatBar (std::max (0.0, ex.originalStartBeat), bpb) + ", latency compensated once)",
                                          juce::dontSendNotification);
        }
        else
        {
            placementDetailLabel.setText (juce::String::fromUTF8 (ex.placementReason.c_str())
                                              + "  (Playhead: " + formatBar (std::max (0.0, studio.playhead()), bpb) + ")",
                                          juce::dontSendNotification);
        }

        previewButton.setEnabled (true);
        recoverButton.setEnabled (true);
    }

    void RetrospectiveRecordDialog::togglePreview()
    {
        if (previewActive)
        {
            studio.stopPreview();
            previewActive = false;
            previewButton.setButtonText ("Preview");
            return;
        }
        const auto lo = std::min (selStartFrame, selEndFrame);
        const auto hi = std::max (selStartFrame, selEndFrame);
        const auto ex = snap.extractRange (lo, hi);
        if (! ex.valid || ex.numFrames <= 0 || snap.sampleRate <= 0.0)
            return;

        // Pure in-memory preview: zero disk writes before explicit recovery!
        const int ch = std::clamp (ex.numChannels, 1, 2);
        juce::AudioBuffer<float> buf (ch, static_cast<int> (ex.numFrames));
        std::copy (ex.left.begin(), ex.left.end(), buf.getWritePointer (0));
        if (ch >= 2 && ex.right.size() == ex.left.size())
            std::copy (ex.right.begin(), ex.right.end(), buf.getWritePointer (1));
        studio.previewBuffer (buf, snap.sampleRate, 0.0, 0.0f);
        previewActive = true;
        previewButton.setButtonText ("Stop preview");
    }

    void RetrospectiveRecordDialog::recoverNow()
    {
        if (previewActive)
            togglePreview();

        const auto lo = std::min (selStartFrame, selEndFrame);
        const auto hi = std::max (selStartFrame, selEndFrame);
        const auto place = (placementBox.getSelectedId() == 1)
                               ? Studio::RetrospectivePlacement::originalIfAvailable
                               : Studio::RetrospectivePlacement::playhead;
        const auto res = studio.recoverInputHistoryRange (snap, lo, hi, place);
        if (res.result.failed())
        {
            placementDetailLabel.setColour (juce::Label::textColourId, colour::danger);
            placementDetailLabel.setText (juce::String::fromUTF8 (res.result.message().c_str()), juce::dontSendNotification);
            return;
        }
        if (closeCallback)
            closeCallback();
    }

    std::int64_t RetrospectiveRecordDialog::xToFrame (float x) const noexcept
    {
        if (snap.empty() || waveformArea.getWidth() <= 0)
            return 0;
        const double t = juce::jlimit (0.0, 1.0,
                                       static_cast<double> (x - waveformArea.getX()) / static_cast<double> (waveformArea.getWidth()));
        return static_cast<std::int64_t> (std::llround (t * static_cast<double> (snap.totalFrames)));
    }

    float RetrospectiveRecordDialog::frameToX (std::int64_t frame) const noexcept
    {
        if (snap.empty() || snap.totalFrames <= 0)
            return static_cast<float> (waveformArea.getX());
        const double t = juce::jlimit (0.0, 1.0, static_cast<double> (frame) / static_cast<double> (snap.totalFrames));
        return static_cast<float> (waveformArea.getX()) + static_cast<float> (t * waveformArea.getWidth());
    }

    void RetrospectiveRecordDialog::mouseDown (const juce::MouseEvent& e)
    {
        if (snap.empty() || ! waveformArea.contains (e.getPosition()))
            return;
        draggingSelection = true;
        dragAnchorFrame = xToFrame (static_cast<float> (e.x));
        selStartFrame = dragAnchorFrame;
        selEndFrame = dragAnchorFrame;
        updateRangeReadout();
        repaint();
    }

    void RetrospectiveRecordDialog::mouseDrag (const juce::MouseEvent& e)
    {
        if (! draggingSelection)
            return;
        selEndFrame = xToFrame (static_cast<float> (e.x));
        updateRangeReadout();
        repaint();
    }

    void RetrospectiveRecordDialog::mouseUp (const juce::MouseEvent&)
    {
        if (! draggingSelection)
            return;
        draggingSelection = false;
        if (selEndFrame < selStartFrame)
            std::swap (selStartFrame, selEndFrame);
        if (selEndFrame - selStartFrame < 64)
            applyQuickRange (3);
        else
        {
            updateRangeReadout();
            repaint();
        }
    }

    void RetrospectiveRecordDialog::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);

        auto r = waveformArea.toFloat();
        g.setColour (colour::panel);
        g.fillRoundedRectangle (r, size::radiusSmall);
        g.setColour (colour::line);
        g.drawRoundedRectangle (r.reduced (0.5f), size::radiusSmall, 1.0f);

        if (snap.empty())
        {
            g.setColour (colour::textFaint);
            g.setFont (font (type::body));
            g.drawFittedText ("No retrospective input audio held in RAM.\nEnable capture above to buffer the selected physical input.",
                              waveformArea.reduced (space::lg), juce::Justification::centred, 3);
            return;
        }

        const float midY = r.getCentreY();
        const float halfH = r.getHeight() * 0.44f;
        g.setColour (colour::hairline);
        g.fillRect (r.getX() + 2.0f, midY, r.getWidth() - 4.0f, 1.0f);

        // Draw waveform peaks per pixel across each contiguous segment.
        std::int64_t segOffset = 0;
        const int w = std::max (1, waveformArea.getWidth());
        for (size_t s = 0; s < snap.segments.size(); ++s)
        {
            const auto& seg = snap.segments[s];
            const auto segLen = seg.numFrames();
            const float x0 = frameToX (segOffset);
            const float x1 = frameToX (segOffset + segLen);
            const int px0 = std::max (waveformArea.getX(), static_cast<int> (std::floor (x0)));
            const int px1 = std::min (waveformArea.getRight(), static_cast<int> (std::ceil (x1)));

            g.setColour (colour::accent.withAlpha (0.75f));
            for (int px = px0; px < px1; ++px)
            {
                const auto f0 = std::clamp<std::int64_t> (xToFrame (static_cast<float> (px)) - segOffset, 0, segLen);
                const auto f1 = std::clamp<std::int64_t> (xToFrame (static_cast<float> (px + 1)) - segOffset, f0 + 1, segLen);
                float peak = 0.0f;
                const auto stride = std::max<std::int64_t> (1, (f1 - f0) / 64);
                for (std::int64_t i = f0; i < f1; i += stride)
                {
                    peak = std::max (peak, std::fabs (seg.left[static_cast<size_t> (i)]));
                    if (seg.right.size() == seg.left.size())
                        peak = std::max (peak, std::fabs (seg.right[static_cast<size_t> (i)]));
                }
                const float h = std::max (1.0f, std::min (1.0f, peak) * halfH);
                g.fillRect (static_cast<float> (px), midY - h, 1.0f, h * 2.0f);
            }

            // Draw explicit GAP markers between disconnected segments (never hide discontinuities).
            if (s + 1 < snap.segments.size())
            {
                const float gx = frameToX (segOffset + segLen);
                g.setColour (colour::danger);
                g.fillRect (gx - 1.5f, r.getY() + 2.0f, 3.0f, r.getHeight() - 4.0f);
                g.setFont (font (type::caption - 1.0f, Weight::semibold));
                g.drawText ("GAP", juce::Rectangle<float> (gx - 16.0f, r.getY() + 4.0f, 32.0f, 14.0f),
                            juce::Justification::centred);
            }

            segOffset += segLen;
        }

        // Draw active selection overlay.
        const auto lo = std::min (selStartFrame, selEndFrame);
        const auto hi = std::max (selStartFrame, selEndFrame);
        if (hi > lo)
        {
            const auto ex = snap.extractRange (lo, hi);
            const auto col = ex.crossesGap ? colour::danger : colour::accent;
            const float sx0 = frameToX (lo);
            const float sx1 = frameToX (hi);
            const auto selRect = juce::Rectangle<float> (sx0, r.getY() + 1.0f, std::max (2.0f, sx1 - sx0), r.getHeight() - 2.0f);
            g.setColour (col.withAlpha (0.20f));
            g.fillRect (selRect);
            g.setColour (col);
            g.drawRect (selRect, 1.5f);
        }
        (void) w;
    }

    void RetrospectiveRecordDialog::resized()
    {
        auto b = getLocalBounds().reduced (space::lg);

        enableToggle.setBounds (b.removeFromTop (26));
        b.removeFromTop (space::sm);

        auto row1 = b.removeFromTop (28);
        inputLabel.setBounds (row1.removeFromLeft (46));
        inputBox.setBounds (row1.removeFromLeft (230));
        row1.removeFromLeft (space::md);
        durationLabel.setBounds (row1.removeFromLeft (48));
        durationBox.setBounds (row1.removeFromLeft (90));
        row1.removeFromLeft (space::sm);
        memoryLabel.setBounds (row1);
        b.removeFromTop (space::sm);

        auto statusRow = b.removeFromTop (28);
        clearButton.setBounds (statusRow.removeFromRight (74));
        statusRow.removeFromRight (space::xs);
        refreshButton.setBounds (statusRow.removeFromRight (84));
        statusRow.removeFromRight (space::sm);
        statusLabel.setBounds (statusRow);
        b.removeFromTop (space::md);

        auto quickRow = b.removeFromTop (26);
        for (auto* btn : { &audibleButton, &last15Button, &last30Button, &latestSegmentButton })
        {
            btn->setBounds (quickRow.removeFromLeft (118));
            quickRow.removeFromLeft (space::xs);
        }
        b.removeFromTop (space::sm);

        auto footer = b.removeFromBottom (34);
        cancelButton.setBounds (footer.removeFromRight (92));
        footer.removeFromRight (space::sm);
        recoverButton.setBounds (footer.removeFromRight (146));
        footer.removeFromRight (space::sm);
        previewButton.setBounds (footer.removeFromRight (114));

        b.removeFromBottom (space::sm);
        placementDetailLabel.setBounds (b.removeFromBottom (22));
        b.removeFromBottom (space::xs);
        auto placeRow = b.removeFromBottom (28);
        placementLabel.setBounds (placeRow.removeFromLeft (78));
        placementBox.setBounds (placeRow.removeFromLeft (310));
        b.removeFromBottom (space::sm);
        rangeLabel.setBounds (b.removeFromBottom (20));
        b.removeFromBottom (space::xs);

        waveformArea = b;
    }
}
