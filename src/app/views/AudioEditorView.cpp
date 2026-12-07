#include "AudioEditorView.h"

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
            clipLabel.setText ((owner != nullptr ? juce::String::fromUTF8 (owner->name.c_str()) + "  /  " : juce::String())
                                   + file.getFileNameWithoutExtension(),
                               juce::dontSendNotification);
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
        for (auto* comp : std::initializer_list<juce::Component*> { &cutButton, &copyButton, &pasteButton, &deleteButton, &silenceButton,
                                                                    &cropButton, &fadeInButton, &fadeOutButton, &normalizeButton,
                                                                    &reverseButton, &invertButton, &gainButton, &fitButton, &curveBox })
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
        g.fillRect (areaF.getX(), areaF.getCentreY(), areaF.getWidth(), 1.0f);

        if (const auto asset = studio.player().loadAudio (c->audioFile))
        {
            auto view = *c;
            view.audioOffsetSeconds = c->audioOffsetSeconds + viewStart;
            view.lengthBeats = viewLength * song.tempoAt (c->startBeat) / 60.0;
            view.gain = 1.0f;
            drawWaveform (g, *asset, view, song.tempoAt (c->startBeat), areaF.reduced (0.0f, 6.0f), tint);

            // Past the end of the recording: nothing plays there.
            const auto fileEnd = asset->lengthSeconds() - c->audioOffsetSeconds;
            if (fileEnd < viewStart + viewLength)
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
        bar.removeFromLeft (dockTabsWidth + 28);
        fitButton.setBounds (bar.removeFromRight (56));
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

        const auto t = xToSeconds (static_cast<float> (e.x));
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
        const auto t = xToSeconds (static_cast<float> (e.x));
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

        const auto from = selFrom, to = selTo;
        if (! studio.editAudio (clipId, r).ok())
            return;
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
}
