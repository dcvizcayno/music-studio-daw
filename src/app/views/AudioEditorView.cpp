#include "AudioEditorView.h"
#include "TempoImportDialog.h"

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int toolbarHeight = 36;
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
        setup (splitButton, "Show left and right as separate lanes", [this]
        {
            splitChannels = ! splitChannels;
            splitButton.setToggleState (splitChannels, juce::dontSendNotification);
            repaint();
        });
        splitButton.setClickingTogglesState (false);

        snapBox.addItem ("Snap: off", 1);
        snapBox.addItem ("Snap: 1/4 beat", 2);
        snapBox.addItem ("Snap: 1/2 beat", 3);
        snapBox.addItem ("Snap: beat", 4);
        snapBox.addItem ("Snap: bar", 5);
        snapBox.setSelectedId (1, juce::dontSendNotification);
        snapBox.setTooltip ("Snap the selection to the song's grid (hold Alt to drag freely)");
        snapBox.setWantsKeyboardFocus (false);
        addAndMakeVisible (snapBox);

        curveBox.addItem ("Curve: smooth", 1);
        curveBox.addItem ("Curve: linear", 2);
        curveBox.addItem ("Curve: fast", 3);
        curveBox.addItem ("Curve: slow", 4);
        curveBox.setSelectedId (1, juce::dontSendNotification);
        curveBox.setTooltip ("Shape of Fade in and Fade out");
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
                                                                    &processButton, &clipButton, &playButton, &splitButton, &snapBox })
            comp->setVisible (c != nullptr);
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
    }

    juce::Rectangle<int> AudioEditorView::toolbarArea() const
    {
        return getLocalBounds().withTrimmedTop (headerBarHeight).removeFromTop (toolbarHeight);
    }

    juce::Rectangle<int> AudioEditorView::waveArea() const
    {
        return getLocalBounds().withTrimmedTop (headerBarHeight + toolbarHeight + rulerHeight)
                               .withTrimmedBottom (footerHeight)
                               .reduced (space::lg, 0);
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

        // The waveform (the file as it is, before clip gain and clip fades).
        model::Track* owner = nullptr;
        (void) song.findClip (clipId, &owner);
        const auto tint = owner != nullptr ? contentColour (owner->colour) : colour::accent;
        g.setColour (colour::raised);
        g.fillRect (area);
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

        // The song's playhead while it is inside this clip.
        const auto playSeconds = song.secondsBetween (c->startBeat, studio.playhead());
        if (playSeconds >= viewStart && playSeconds <= viewStart + viewLength && playSeconds <= length)
        {
            g.setColour (colour::playhead);
            g.fillRect (secondsToX (playSeconds), static_cast<float> (ruler.getY()), 1.5f, areaF.getBottom() - static_cast<float> (ruler.getY()));
        }

        // Footer: what is selected, and how to use it.
        auto footer = getLocalBounds().removeFromBottom (footerHeight).reduced (space::lg, 0);
        g.setFont (monoFont (type::caption));
        g.setColour (colour::textDim);
        const auto info = hasRange() ? "Selection " + formatSeconds (selFrom) + " to " + formatSeconds (selTo)
                                           + "  (" + juce::String (selTo - selFrom, 3) + " s)"
                                     : "Cursor " + formatSeconds (selFrom) + "   Clip " + formatSeconds (length);
        g.drawText (info, footer, juce::Justification::centredLeft);
        g.setFont (font (type::caption));
        g.setColour (colour::textFaint);
        g.drawText ("Drag to select. Ctrl+wheel zooms. Edits keep the original recording, so Undo restores it.",
                    footer, juce::Justification::centredRight);
    }

    void AudioEditorView::resized()
    {
        auto bar = getLocalBounds().removeFromTop (headerBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (dockTabsWidthFor (getWidth()) + 28);
        fitButton.setBounds (bar.removeFromRight (56));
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
        if (e.mods.isShiftDown())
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
        selFrom = std::min (anchor, t);
        selTo = std::max (anchor, t);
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
}
