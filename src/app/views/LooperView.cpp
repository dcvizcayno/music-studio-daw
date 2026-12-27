#include "LooperView.h"

namespace ms::app
{
    using namespace ui;
    using PadState = engine::ProjectPlayer::PadState;
    using Phase = engine::ProjectPlayer::LoopRecordPhase;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int footerHeight = 24;
        constexpr std::array<int, 5> lengthChoices { 1, 2, 4, 8, 16 };
        const juce::String padKeys ("1234567890qwerty");    // pads 1-10 on the digits, 11-16 below
        const juce::String shiftedDigits ("!@#$%^&*()");      // Shift+digit on a US layout
        const juce::String groupNames (" ABCD");

        juce::String barsText (double beats, double beatsPerBar)
        {
            const auto bars = beats / beatsPerBar;
            const auto whole = std::abs (bars - std::round (bars)) < 1.0e-6;
            const auto text = whole ? juce::String (static_cast<int> (std::round (bars))) : juce::String (bars, 2);
            return text + (whole && std::round (bars) == 1.0 ? " bar" : " bars");
        }
    }

    LooperView::LooperView (Studio& s) : studio (s), launcher (s)
    {
        setWantsKeyboardFocus (true);

        for (auto* label : { &lengthLabel, &quantizeLabel })
        {
            label->setFont (font (type::caption));
            label->setColour (juce::Label::textColourId, colour::textDim);
            label->setJustificationType (juce::Justification::centredRight);
            addAndMakeVisible (*label);
        }
        lengthLabel.setText ("Record", juce::dontSendNotification);
        quantizeLabel.setText ("Launch", juce::dontSendNotification);

        for (const auto bars : lengthChoices)
            lengthBox.addItem (juce::String (bars) + (bars == 1 ? " bar" : " bars"), bars);
        lengthBox.addItem ("Free", 100);
        lengthBox.setTooltip ("Loop length: length of a new loop recording. Free: it runs until you press the pad again, then closes on the next bar");
        lengthBox.onChange = [this] { const auto id = lengthBox.getSelectedId(); studio.looperSetRecordBars (id == 100 ? 0 : id); };
        addAndMakeVisible (lengthBox);

        quantizeBox.addItem ("Next bar", 1);
        quantizeBox.addItem ("Next beat", 2);
        quantizeBox.addItem ("At once", 3);
        quantizeBox.addItem ("Loop start", 4);
        quantizeBox.setTooltip ("Launch timing: when a pad starts or stops after you press it. Loop start waits for the longest playing loop to come round. "
                                "A press just after the point still counts for it");
        quantizeBox.onChange = [this]
        {
            const auto id = quantizeBox.getSelectedId();
            studio.looperSetQuantize (id == 2 ? model::LaunchQuantize::beat : id == 3 ? model::LaunchQuantize::off
                                    : id == 4 ? model::LaunchQuantize::loop : model::LaunchQuantize::bar);
        };
        addAndMakeVisible (quantizeBox);

        stopAllButton.setLabel ("Stop all");
        stopAllButton.onClick = [this] { studio.looperStopAll(); };
        addAndMakeVisible (stopAllButton);

        bankButton.setClickingTogglesState (false);
        bankButton.onClick = [this] { studio.looperSetBankSize (visiblePads() == 8 ? 16 : 8); };
        addAndMakeVisible (bankButton);

        hearButton.setClickingTogglesState (false);
        hearButton.setLabel ("Hear input");
        hearButton.onClick = [this] { studio.looperSetHearInput (! studio.project().looper.hearInput); };
        addAndMakeVisible (hearButton);

        optionsButton.onClick = [this] { showOptionsMenu(); };
        addAndMakeVisible (optionsButton);

        clipsButton.setLabel ("Clips");
        clipsButton.onClick = [this] { showClips (true); };
        addAndMakeVisible (clipsButton);
        launcher.onShowPads = [this] { showClips (false); };
        addChildComponent (launcher);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    LooperView::~LooperView()
    {
        studio.removeListener (this);
    }

    void LooperView::refresh()
    {
        const auto& looper = studio.project().looper;
        lengthBox.setSelectedId (looper.recordBars, juce::dontSendNotification);
        if (lengthBox.getSelectedId() == 0)
            lengthBox.setText (juce::String (looper.recordBars) + " bars", juce::dontSendNotification);
        if (looper.recordBars <= 0)
            lengthBox.setSelectedId (100, juce::dontSendNotification);
        quantizeBox.setSelectedId (looper.quantize == model::LaunchQuantize::beat ? 2 : looper.quantize == model::LaunchQuantize::off ? 3
                                 : looper.quantize == model::LaunchQuantize::loop ? 4 : 1,
                                   juce::dontSendNotification);
        bankButton.setLabel (juce::String (visiblePads()) + " pads");
        hearButton.setToggleState (looper.hearInput, juce::dontSendNotification);
        optionsButton.setToggleState (looper.firstLoopSetsTempo || ! looper.capturePerformance, juce::dontSendNotification);
        repaint();
    }

    void LooperView::timerCallback()
    {
        if (! isShowing())
            return;
        if (++blinkCounter >= 8)
        {
            blinkCounter = 0;
            blink = ! blink;
        }
        meterLevel = std::max (studio.looperInputLevel(), meterLevel * 0.85f);
        repaint();
    }

    int LooperView::visiblePads() const
    {
        return studio.project().looper.bankSize == 8 ? 8 : model::Looper::numPads;
    }

    int LooperView::padForKey (const juce::KeyPress& key)
    {
        const auto c = juce::CharacterFunctions::toLowerCase (key.getTextCharacter());
        if (const auto shifted = shiftedDigits.indexOfChar (c); shifted >= 0)
            return shifted;
        if (auto pad = padKeys.indexOfChar (c); pad >= 0)
            return pad;
        const auto code = key.getKeyCode();   // some layouts report Shift+digit as the digit's key code only
        if (code >= '0' && code <= '9')
            return code == '0' ? 9 : code - '1';
        return -1;
    }

    juce::Rectangle<int> LooperView::padBounds (int pad) const
    {
        const auto cols = columns();
        if (pad < 0 || pad >= visiblePads())
            return {};
        const auto area = getLocalBounds().withTrimmedTop (headerBarHeight).withTrimmedBottom (footerHeight).reduced (space::lg, space::md);
        const auto rows = (visiblePads() + cols - 1) / cols;
        const auto cellW = (area.getWidth() - space::sm * (cols - 1)) / cols;
        const auto cellH = std::max (24, (area.getHeight() - space::sm * (rows - 1)) / rows);
        const auto col = pad % cols, row = pad / cols;
        return { area.getX() + col * (cellW + space::sm), area.getY() + row * (cellH + space::sm), cellW, cellH };
    }

    int LooperView::padAt (juce::Point<int> p) const
    {
        for (int i = 0; i < visiblePads(); ++i)
            if (padBounds (i).contains (p))
                return i;
        return -1;
    }

    void LooperView::paint (juce::Graphics& g)
    {
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});
        for (int i = 0; i < visiblePads(); ++i)
            paintPad (g, i);

        // The input meter, under Hear input: it shows the input whether or not you hear it.
        {
            const auto b = hearButton.getBounds().toFloat();
            auto meter = juce::Rectangle<float> (b.getX() + 4.0f, b.getBottom() + 1.0f, b.getWidth() - 8.0f, 2.0f);
            g.setColour (colour::line);
            g.fillRect (meter);
            const auto db = juce::Decibels::gainToDecibels (meterLevel, -60.0f);
            const auto fraction = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
            g.setColour (meterLevel >= 0.99f ? colour::record : colour::accent);
            g.fillRect (meter.withWidth (meter.getWidth() * fraction));
        }

        auto footer = getLocalBounds().removeFromBottom (footerHeight).reduced (space::lg, 0);
        g.setFont (font (type::caption));
        g.setColour (colour::textFaint);
        juce::String help ("Click an empty pad to record. Click to start or stop, Shift+click to overdub, right-click for groups, one-shot and layers. "
                           "Keys 1-9 and 0");
        help << (visiblePads() > 10 ? ", Q-Y" : "") << " press pads, Esc stops all.";
        if (studio.project().looper.capturePerformance)
            help << " Stopping writes what played to tracks.";
        g.drawText (help, footer, juce::Justification::centredLeft, true);
    }

    void LooperView::paintPad (juce::Graphics& g, int pad)
    {
        const auto& song = studio.project();
        const auto& slot = song.looper.pads[static_cast<size_t> (pad)];
        auto& player = studio.player();
        const auto state = player.looperPadState (pad);
        const auto phase = player.looperRecordPhase();
        const bool recordingHere = player.looperRecordPad() == pad && phase != Phase::none && phase != Phase::cancelled;
        const bool armed = recordingHere && phase == Phase::armed;
        const bool capturing = recordingHere && (phase == Phase::recording || phase == Phase::tail);
        const bool playing = state == PadState::playing || state == PadState::queuedStop;
        const bool queued = state == PadState::queuedPlay || state == PadState::queuedStop;

        const auto r = padBounds (pad).toFloat();
        if (r.isEmpty())
            return;
        const auto radiusPx = size::radius;

        // Surface
        auto fill = slot.empty() ? colour::panel : colour::raised;
        if (pad == hoverPad || pad == dropPad)
            fill = colour::controlHover;
        g.setColour (fill);
        g.fillRoundedRectangle (r, radiusPx);
        if (playing)
        {
            g.setColour (colour::accentSoft);
            g.fillRoundedRectangle (r, radiusPx);
        }

        // Progress along the bottom edge: the loop's position, or the recording's.
        const auto progress = capturing ? player.looperRecordProgress() : playing ? player.looperPadProgress (pad) : 0.0f;
        if (progress > 0.0f)
        {
            auto bar = r.reduced (radiusPx * 0.5f, 0).removeFromBottom (3.0f).translated (0, -2.0f);
            g.setColour (capturing ? colour::record : colour::accent);
            g.fillRect (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, progress)));
        }

        // Outline: record colour while recording (blinking while armed), accent while playing.
        auto outline = colour::line;
        auto thickness = 1.0f;
        if (capturing || (armed && blink))       { outline = colour::record; thickness = 2.0f; }
        else if (armed)                          { outline = colour::line; }
        else if (playing && ! (queued && blink)) { outline = colour::accent; thickness = 2.0f; }
        else if (queued && blink)                { outline = colour::accent; thickness = 1.0f; }
        if (pad == dropPad)                      { outline = colour::accent; thickness = 2.0f; }
        g.setColour (outline);
        g.drawRoundedRectangle (r.reduced (thickness * 0.5f), radiusPx, thickness);

        // Text
        auto inner = r.reduced (static_cast<float> (space::sm), static_cast<float> (space::xs + 2)).toNearestInt();
        auto top = inner.removeFromTop (16);
        g.setFont (monoFont (type::caption));
        g.setColour (colour::textFaint);
        g.drawText (padKeys.substring (pad, pad + 1).toUpperCase(), top.removeFromRight (14), juce::Justification::centredRight);
        juce::String badges;   // group, one-shot and layers, beside the key
        if (slot.group > 0)
            badges << groupNames.substring (slot.group, slot.group + 1);
        if (slot.oneShot)
            badges << (badges.isEmpty() ? "" : " ") << "1x";
        if (! slot.undoLayers.empty())
            badges << (badges.isEmpty() ? "" : " ") << "L" << juce::String (static_cast<int> (slot.undoLayers.size()) + 1);
        if (badges.isNotEmpty())
        {
            g.setColour (colour::textDim);
            g.drawText (badges, top.removeFromRight (juce::GlyphArrangement::getStringWidthInt (monoFont (type::caption), badges) + space::sm),
                        juce::Justification::centredRight);
        }

        g.setFont (font (type::label, Weight::medium));
        g.setColour (slot.empty() && ! recordingHere ? colour::textDim : colour::text);
        const auto name = slot.name.empty() ? "Pad " + juce::String (pad + 1) : juce::String::fromUTF8 (slot.name.c_str());
        g.drawText (name, top, juce::Justification::centredLeft, true);

        g.setFont (font (type::caption));
        juce::String detail;
        if (armed)
            detail = player.looperRecordIsOverdub() ? "Overdub waits for the loop start" : "Recording from the next bar";
        else if (capturing)
            detail = player.looperRecordIsOverdub() ? "Overdubbing"
                   : player.looperRecordIsOpen() ? "Recording: press to close" : "Recording";
        else if (slot.empty())
            detail = "Empty: click to record";
        else
        {
            detail = barsText (slot.lengthBeats, song.beatsPerBar());
            if (state == PadState::queuedPlay)       detail << "  starting";
            else if (state == PadState::queuedStop)  detail << "  stopping";
            if (slot.mixerChannel > 0 && slot.mixerChannel < static_cast<int> (song.mixer.size()))
                detail << "  to " << juce::String::fromUTF8 (song.mixer[static_cast<size_t> (slot.mixerChannel)].name.c_str());
        }
        g.setColour (capturing || armed ? colour::record : colour::textDim);
        if (inner.getHeight() >= 14)
            g.drawText (detail, inner.removeFromTop (16), juce::Justification::centredLeft, true);
    }

    void LooperView::showClips (bool show)
    {
        launcher.setVisible (show);
        if (show)
            launcher.grabKeyboardFocus();
        else
            grabKeyboardFocus();
    }

    void LooperView::resized()
    {
        launcher.setBounds (getLocalBounds());
        auto bar = getLocalBounds().removeFromTop (headerBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (dockTabsWidthFor (getWidth()) + 28);
        optionsButton.setBounds (bar.removeFromRight (bar.getHeight()));
        bar.removeFromRight (space::xs);
        clipsButton.setBounds (bar.removeFromRight (72));
        bar.removeFromRight (space::xs);
        stopAllButton.setBounds (bar.removeFromRight (84));
        bar.removeFromRight (space::xs);
        hearButton.setBounds (bar.removeFromRight (104));
        bar.removeFromRight (space::xs);
        bankButton.setBounds (bar.removeFromRight (84));
        bar.removeFromRight (space::md);
        quantizeBox.setBounds (bar.removeFromRight (104));
        bar.removeFromRight (space::xs);
        quantizeLabel.setBounds (bar.removeFromRight (48));
        bar.removeFromRight (space::md);
        lengthBox.setBounds (bar.removeFromRight (86));
        bar.removeFromRight (space::xs);
        lengthLabel.setBounds (bar.removeFromRight (48));
    }

    void LooperView::mouseDown (const juce::MouseEvent& e)
    {
        grabKeyboardFocus();
        const auto pad = padAt (e.getPosition());
        if (pad < 0)
            return;
        lastPad = pad;
        if (e.mods.isPopupMenu())
            showPadMenu (pad);
        else if (e.mods.isShiftDown())
            studio.looperOverdub (pad);
        else
            studio.looperPress (pad);
        repaint();
    }

    void LooperView::mouseMove (const juce::MouseEvent& e)
    {
        const auto pad = padAt (e.getPosition());
        if (pad != hoverPad)
        {
            hoverPad = pad;
            repaint();
        }
    }

    void LooperView::mouseExit (const juce::MouseEvent&)
    {
        hoverPad = -1;
        repaint();
    }

    bool LooperView::keyPressed (const juce::KeyPress& key)
    {
        const auto mods = key.getModifiers();
        if (key == juce::KeyPress::escapeKey)
        {
            studio.looperStopAll();
            return true;
        }
        if (mods.isCommandDown() && ! mods.isAltDown() && lastPad >= 0)
        {
            // Layers first; with none to undo the song's own undo takes the key.
            const auto code = juce::CharacterFunctions::toLowerCase (static_cast<juce::juce_wchar> (key.getKeyCode()));
            if (code == 'z' && ! mods.isShiftDown())
                return studio.looperUndoLayer (lastPad);
            if (code == 'y' || (code == 'z' && mods.isShiftDown()))
                return studio.looperRedoLayer (lastPad);
            return false;
        }
        if (mods.isCommandDown() || mods.isAltDown())
            return false;
        const auto pad = padForKey (key);
        if (pad < 0 || pad >= visiblePads())
            return false;
        lastPad = pad;
        if (key.getModifiers().isShiftDown())
            studio.looperOverdub (pad);
        else
            studio.looperPress (pad);
        repaint();
        return true;
    }

    void LooperView::showPadMenu (int pad)
    {
        const auto& song = studio.project();
        const auto& slot = song.looper.pads[static_cast<size_t> (pad)];
        const bool full = ! slot.empty();

        juce::PopupMenu menu;
        menu.addSectionHeader (slot.name.empty() ? "Pad " + juce::String (pad + 1) : juce::String::fromUTF8 (slot.name.c_str()));
        menu.addItem (1, full ? "Record a new loop (replaces this one)" : "Record a loop");
        menu.addItem (2, "Overdub", full);
        menu.addItem (3, "Load audio file...");
        menu.addSeparator();

        juce::PopupMenu channels;
        for (size_t c = 0; c < song.mixer.size(); ++c)
            channels.addItem (100 + static_cast<int> (c), juce::String::fromUTF8 (song.mixer[c].name.c_str()), true,
                              slot.mixerChannel == static_cast<int> (c));
        menu.addSubMenu ("Mixer channel", channels, full);

        juce::PopupMenu levels;
        constexpr std::array<float, 6> dbs { 6.0f, 3.0f, 0.0f, -3.0f, -6.0f, -12.0f };
        for (size_t i = 0; i < dbs.size(); ++i)
        {
            const auto gain = juce::Decibels::decibelsToGain (dbs[i]);
            levels.addItem (200 + static_cast<int> (i), (dbs[i] > 0.0f ? "+" : "") + juce::String (dbs[i], 0) + " dB", true,
                            std::abs (slot.gain - gain) < 0.01f);
        }
        menu.addSubMenu ("Level", levels, full);
        menu.addItem (4, "Rename...", full);
        menu.addSeparator();
        juce::PopupMenu groups;
        groups.addItem (300, "None", true, slot.group == 0);
        for (int gi = 1; gi <= model::LooperPad::numGroups; ++gi)
            groups.addItem (300 + gi, "Group " + groupNames.substring (gi, gi + 1), true, slot.group == gi);
        menu.addSubMenu ("Group (one pad of a group plays at a time)", groups);
        menu.addItem (7, "One-shot (plays once)", true, slot.oneShot);
        menu.addItem (8, "Undo layer", ! slot.undoLayers.empty());
        menu.addItem (9, "Redo layer", ! slot.redoLayers.empty());
        menu.addSeparator();
        menu.addItem (5, "Copy to the arrangement", full);
        menu.addItem (6, "Clear pad", full || ! slot.name.empty());

        juce::Component::SafePointer<LooperView> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (padBounds (pad))),
                            [safe, pad] (int result)
        {
            if (safe == nullptr || result == 0)
                return;
            auto& s = safe->studio;
            if (result == 1)      s.looperRecord (pad);
            else if (result == 2) s.looperOverdub (pad);
            else if (result == 3)
            {
                safe->chooser = std::make_unique<juce::FileChooser> ("Load audio onto the pad", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
                safe->chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                            [safe, pad] (const juce::FileChooser& fc)
                                            {
                                                if (safe != nullptr && fc.getResult().existsAsFile())
                                                    safe->loadFile (pad, fc.getResult());
                                            });
            }
            else if (result == 4)
            {
                auto* window = new juce::AlertWindow ("Rename pad", {}, juce::MessageBoxIconType::NoIcon, safe.getComponent());
                const auto& current = s.project().looper.pads[static_cast<size_t> (pad)].name;
                window->addTextEditor ("name", juce::String::fromUTF8 (current.c_str()));
                window->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
                window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                window->enterModalState (true, juce::ModalCallbackFunction::create ([safe, pad, window] (int r)
                {
                    if (safe != nullptr && r == 1)
                        safe->studio.looperRename (pad, window->getTextEditorContents ("name").trim().toStdString());
                }), true);
            }
            else if (result == 5) s.looperToArrangement (pad);
            else if (result == 6) s.looperClear (pad);
            else if (result == 7) s.looperSetOneShot (pad, ! s.project().looper.pads[static_cast<size_t> (pad)].oneShot);
            else if (result == 8) s.looperUndoLayer (pad);
            else if (result == 9) s.looperRedoLayer (pad);
            else if (result >= 300) s.looperSetGroup (pad, result - 300);
            else if (result >= 200) s.looperSetGain (pad, juce::Decibels::decibelsToGain (std::array<float, 6> { 6.0f, 3.0f, 0.0f, -3.0f, -6.0f, -12.0f }[static_cast<size_t> (result - 200)]));
            else if (result >= 100) s.looperSetChannel (pad, result - 100);
        });
    }

    void LooperView::showOptionsMenu()
    {
        const auto& looper = studio.project().looper;
        juce::PopupMenu menu;
        menu.addItem (1, "First loop sets the tempo (records at once, press again to close)", true, looper.firstLoopSetsTempo);
        menu.addItem (2, "Write performances to tracks when the transport stops", true, looper.capturePerformance);
        juce::Component::SafePointer<LooperView> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&optionsButton), [safe] (int result)
        {
            if (safe == nullptr || result == 0)
                return;
            const auto& lo = safe->studio.project().looper;
            if (result == 1)      safe->studio.looperSetFirstLoopSetsTempo (! lo.firstLoopSetsTempo);
            else if (result == 2) safe->studio.looperSetCapturePerformance (! lo.capturePerformance);
        });
    }

    void LooperView::loadFile (int pad, const juce::File& file)
    {
        if (const auto r = studio.looperLoadFile (pad, file); r.failed())
            studio.setMessage ("Cannot load " + file.getFileName() + ": " + juce::String::fromUTF8 (r.message().c_str()));
    }

    // Drag and drop: audio from the browser or from the file manager.
    bool LooperView::isInterestedInDragSource (const SourceDetails& d) { return drag::kindOf (d.description) == "audio"; }

    void LooperView::itemDragMove (const SourceDetails& d)
    {
        dropPad = padAt (d.localPosition.toInt());
        repaint();
    }

    void LooperView::itemDragExit (const SourceDetails&)
    {
        dropPad = -1;
        repaint();
    }

    void LooperView::itemDropped (const SourceDetails& d)
    {
        const auto pad = padAt (d.localPosition.toInt());
        dropPad = -1;
        if (pad >= 0)
            loadFile (pad, juce::File (drag::payloadOf (d.description)));
        repaint();
    }

    bool LooperView::isInterestedInFileDrag (const juce::StringArray& files)
    {
        for (const auto& f : files)
            if (isAudioFile (juce::File (f)))
                return true;
        return false;
    }

    void LooperView::fileDragMove (const juce::StringArray&, int x, int y)
    {
        dropPad = padAt ({ x, y });
        repaint();
    }

    void LooperView::fileDragExit (const juce::StringArray&)
    {
        dropPad = -1;
        repaint();
    }

    void LooperView::filesDropped (const juce::StringArray& files, int x, int y)
    {
        dropPad = -1;
        auto pad = padAt ({ x, y });
        for (const auto& f : files)
        {
            if (pad < 0 || pad >= visiblePads())
                break;
            if (isAudioFile (juce::File (f)))
                loadFile (pad++, juce::File (f));   // several files fill the following pads
        }
        repaint();
    }
}
