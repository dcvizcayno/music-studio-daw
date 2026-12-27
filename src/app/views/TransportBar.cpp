#include "TransportBar.h"
#include "KeyPanel.h"
#include "RetrospectiveRecordDialog.h"

#include <ms/model/Groove.h>

#include <array>
#include <cmath>
#include <utility>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        /** FL's tempo tapper (ADR-0075): click Tap, or press any key while it is open, on each
            beat. From the second tap the song takes the tapped tempo, as one undo step. */
        class TapTempoPanel final : public juce::Component
        {
        public:
            explicit TapTempoPanel (Studio& s) : studio (s)
            {
                tapButton.setLabel ("Tap");
                tapButton.setTooltip ("Click on each beat, or press any key");
                tapButton.onClick = [this] { tap(); };
                tapButton.setWantsKeyboardFocus (false);
                addAndMakeVisible (tapButton);
                setWantsKeyboardFocus (true);
                setSize (220, 120);
            }

            void parentHierarchyChanged() override { if (isShowing()) grabKeyboardFocus(); }

            bool keyPressed (const juce::KeyPress& k) override
            {
                if (k == juce::KeyPress::escapeKey)
                    return false;   // closes the call-out
                tap();
                return true;
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::raised);
                auto r = getLocalBounds().reduced (space::md);
                g.setColour (colour::textDim);
                g.setFont (font (type::label, Weight::medium));
                g.drawText ("Tap tempo", r.removeFromTop (18), juce::Justification::centredLeft);
                g.setColour (colour::text);
                g.setFont (monoFont (type::display));
                const auto bpm = tapper.bpm();
                g.drawText (bpm ? juce::String (*bpm, 1) + " BPM" : juce::String ("Tap the beat"), r.removeFromTop (30),
                            juce::Justification::centredLeft);
                g.setColour (colour::textFaint);
                g.setFont (font (type::caption));
                g.drawText (tapper.count() == 0 ? juce::String ("A 2 second pause starts again")
                                                : juce::String (static_cast<int> (tapper.count())) + (tapper.count() == 1 ? " tap" : " taps"),
                            r.removeFromTop (16), juce::Justification::centredLeft);
            }

            void resized() override
            {
                tapButton.setBounds (getLocalBounds().reduced (space::md).removeFromBottom (32).removeFromRight (96));
            }

            /** Screenshots: taps at fixed times, without touching the song. */
            void showTaps (std::initializer_list<double> times)
            {
                for (const auto t : times)
                    (void) tapper.tap (t);
                repaint();
            }

        private:
            void tap()
            {
                const auto restarted = tapper.count() == 0
                    || juce::Time::getMillisecondCounterHiRes() / 1000.0 - lastTap > model::groove::TapTempo::resetAfterSeconds;
                lastTap = juce::Time::getMillisecondCounterHiRes() / 1000.0;
                if (restarted)
                    checkpointed = false;
                if (const auto bpm = tapper.tap (lastTap))
                {
                    if (! checkpointed)
                    {
                        studio.checkpoint();   // one undo step per run of taps
                        checkpointed = true;
                    }
                    studio.project().setTempo (*bpm);
                    studio.changed();
                }
                repaint();
            }

            Studio& studio;
            model::groove::TapTempo tapper;
            double lastTap = 0.0;
            bool checkpointed = false;
            ui::IconButton tapButton { "Tap", ui::icons::metronome() };
        };
    }

    TransportBar::TransportBar (Studio& s) : studio (s)
    {
        for (auto* b : { &newButton, &openButton, &saveButton, &exportButton, &undoButton, &redoButton, &settingsButton, &browserButton, &assistantButton, &guidesButton, &lookButton })
            b->setFlat (true);
        exportButton.onClick = [this] { if (onExport) onExport(); };

        newButton.onClick = [this] { if (onNew) onNew(); };
        openButton.onClick = [this] { if (onOpen) onOpen(); };
        saveButton.onClick = [this] { if (onSave) onSave(); };
        undoButton.onClick = [this] { studio.undo(); };
        redoButton.onClick = [this] { studio.redo(); };
        settingsButton.onClick = [this] { if (onSettings) onSettings(); };
        browserButton.onClick = [this] { if (onToggleBrowser) onToggleBrowser(); };
        browserButton.setClickingTogglesState (false);
        assistantButton.onClick = [this] { if (onToggleAssistant) onToggleAssistant(); };
        assistantButton.setClickingTogglesState (false);
        guidesButton.onClick = [this] { if (onToggleGuides) onToggleGuides(); };
        guidesButton.setClickingTogglesState (false);
        lookButton.onClick = [this] { if (onPickLook) onPickLook(); };

        startButton.onClick = [this] { studio.setPlayhead (studio.project().loopEnabled ? studio.project().loopStartBeat : 0.0); };
        stopButton.onClick = [this] { studio.stop(); };
        playButton.onClick = [this] { studio.togglePlay(); };
        recordButton.onClick = [this] { studio.toggleRecord(); };
        loopButton.onClick = [this] { studio.toggleLoop(); };
        metronomeButton.onClick = [this] { studio.toggleMetronome(); };
        modeButton.setClickingTogglesState (false);
        modeButton.onClick = [this] { studio.toggleSongPatternMode(); };
        recordOptionsButton.setClickingTogglesState (false);
        recordOptionsButton.onClick = [this] { showRecordOptions(); };

        for (auto* b : { &newButton, &openButton, &saveButton, &exportButton, &undoButton, &redoButton, &startButton, &stopButton, &playButton,
                         &recordButton, &modeButton, &loopButton, &metronomeButton, &recordOptionsButton, &settingsButton, &browserButton, &assistantButton, &guidesButton, &lookButton })
            addAndMakeVisible (*b);

        tempo.setCaption ("Tempo");
        tempo.setSuffix ("");
        tempo.setTooltip ("Tempo in BPM: click to type a value (Enter sets it), or drag up and down (Shift for fine steps)");
        tempo.onGestureStart = [this] { studio.checkpoint(); };
        tempo.onChange = [this] (double bpm)
        {
            studio.project().setTempo (bpm);   // audio clips keep their length in seconds
            studio.changed();
        };
        tempo.onRightClick = [this] { showTempoMenu(); };
        addAndMakeVisible (tempo);

        transpose.setCaption ("Transpose");
        transpose.setTooltip ("Transpose song: plays every pitched instrument higher or lower by semitones (drums and audio stay). "
                              "The notes themselves do not change. Double-click to type; 0 is off");
        transpose.onGestureStart = [this] { studio.checkpoint(); };
        transpose.onChange = [this] (double v)
        {
            const auto t = std::clamp (static_cast<int> (std::lround (v)), -model::Project::maxTranspose, model::Project::maxTranspose);
            if (t == studio.project().transpose)
                return;
            studio.project().transpose = t;
            studio.changed();
            studio.setMessage (t == 0 ? juce::String ("Transpose off") : "Transpose " + juce::String (t > 0 ? "+" : "") + juce::String (t)
                                                                           + " semitones (playback and export; notes unchanged)");
        };
        addAndMakeVisible (transpose);

        swing.setCaption ("Swing");
        swing.setSuffix ("%");
        swing.setTooltip ("Main swing: every second 1/16 step of the rack plays late (0% is straight). Each channel's "
                          "swing mix sets how much of it the channel gets. Click to type, or drag");
        swing.onGestureStart = [this] { studio.checkpoint(); };
        swing.onChange = [this] (double percent)
        {
            studio.project().swing = juce::jlimit (0.0, 1.0, percent / 100.0);
            studio.changed();
        };
        addAndMakeVisible (swing);
        addAndMakeVisible (outputMeter);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    TransportBar::~TransportBar()
    {
        studio.removeListener (this);
    }

    void TransportBar::refresh()
    {
        playButton.setToggleState (studio.isPlaying(), juce::dontSendNotification);
        recordButton.setToggleState (studio.isRecording(), juce::dontSendNotification);
        loopButton.setToggleState (studio.project().loopEnabled, juce::dontSendNotification);
        metronomeButton.setToggleState (studio.player().metronome(), juce::dontSendNotification);

        // Pattern or Song mode (ADR-0064), and every tooltip with the current layout's keys.
        const auto layout = studio.keyLayout();
        const auto g = keys::Scope::global;
        using A = keys::Action;
        modeButton.setToggleState (studio.patternMode(), juce::dontSendNotification);
        modeButton.setLabel (studio.patternMode() ? "Pattern" : "Song");
        modeButton.setIcon (studio.patternMode() ? ui::icons::steps() : ui::icons::arrange());
        modeButton.setTooltip (keys::withKey (studio.patternMode() ? "Pattern mode: Play loops the selected pattern. Click for Song mode"
                                                                   : "Song mode: Play runs the arrangement. Click for Pattern mode",
                                              layout, g, A::songPatternMode));
        newButton.setTooltip (keys::withKey ("New song", layout, g, A::newSong));
        saveButton.setTooltip (keys::withKey ("Save song", layout, g, A::save));
        exportButton.setTooltip (keys::withKey ("Export audio", layout, g, A::exportDialog));
        undoButton.setTooltip (keys::withKey ("Undo", layout, g, A::undo));
        redoButton.setTooltip (keys::withKey ("Redo", layout, g, A::redo));
        playButton.setTooltip (keys::withKey ("Play / stop", layout, g, A::play));
        recordButton.setTooltip (keys::withKey (studio.recordOver() == model::RecordOver::tape  ? "Record onto the armed track. Tape: replaces what it covers"
                                                : studio.recordOver() == model::RecordOver::lanes ? "Record onto the armed track. Lanes: keeps every take"
                                                                                                  : "Record onto the armed track", layout, g, A::record));
        loopButton.setTooltip (keys::withKey ("Loop", layout, g, A::loop));
        metronomeButton.setTooltip (keys::withKey ("Metronome", layout, g, A::metronome));
        browserButton.setTooltip (keys::withKey ("Show or hide the browser", layout, g, A::browser));
        stopButton.setTooltip ("Stop. Press again to return to the start and silence stuck notes (MIDI panic, "
                               + keys::keyFor (layout, g, A::panic) + ")");
        recordOptionsButton.setToggleState (studio.punchEnabled() || studio.countIn() != model::CountIn::off || studio.inputHistorySettings().enabled
                                                || studio.recordOver() != model::RecordOver::layer,
                                            juce::dontSendNotification);
        {
            juce::String tip = "Recording options: count-in, recording over clips (Layer, Tape or Lanes), punch, pre-roll and post-roll, offset, retrospective input history, score log, audio logger, cancel";
            if (studio.countIn() != model::CountIn::off)
                tip << ". Count-in: " << model::countInName (studio.countIn());
            if (studio.recordOver() != model::RecordOver::layer)
                tip << (studio.recordOver() == model::RecordOver::tape ? ". Tape: recording replaces what it covers"
                                                                       : ". Lanes: recording keeps every take");
            if (studio.punchEnabled())
                tip << ". Punch is on (records only inside the range, " << studio.preRollBars() << " bar pre-roll, "
                    << studio.postRollBars() << " bar post-roll)";
            if (studio.inputHistorySettings().enabled)
                tip << ". Input history ON: " << studio.inputHistorySourceLabel()
                    << " (" << juce::String (studio.inputHistorySeconds(), 1) << " s held)";
            if (studio.recordOffsetMs() != 0.0)
                tip << ". Offset " << juce::String (studio.recordOffsetMs(), 1) << " ms";
            recordOptionsButton.setTooltip (tip);
        }
        if (studio.inputHistorySettings().enabled == inputHistoryArea.isEmpty())
            resized();
        undoButton.setEnabled (studio.canUndo());
        redoButton.setEnabled (studio.canRedo());
        tempo.setValue (studio.project().bpm);
        transpose.setValue (studio.project().transpose);
        transpose.setSuffix (studio.project().transpose > 0 ? " st" : studio.project().transpose < 0 ? " st" : "");
        swing.setValue (studio.project().swing * 100.0);
        repaint();
    }

    void TransportBar::projectChanged()   { refresh(); }
    void TransportBar::transportChanged() { refresh(); }

    void TransportBar::timerCallback()
    {
        const auto& song = studio.project();
        const auto beat = studio.playhead();
        const auto newPosition = formatPosition (beat, song.beatsPerBar());
        const auto newTime = formatSeconds (song.secondsAt (beat));
        if (newPosition != positionText || newTime != timeText)
        {
            positionText = newPosition;
            timeText = newTime;
            repaint (positionArea);
        }

        const auto peak = studio.engine().outputPeak();
        outputMeter.setLevels (peak.left, peak.right);

        audioBytes = studio.engine().projectPlayer().audioMemoryBytes();
        const auto physical = static_cast<std::int64_t> (juce::SystemStats::getMemorySizeInMegabytes()) * 1024 * 1024;
        if (const auto high = physical > 0 && audioBytes > physical / 2; high != memoryHigh)
        {
            memoryHigh = high;
            repaint (cpuArea);
        }

        // Output guard (ADR-0122): flag a trip on the meter for 30 seconds.
        if (const auto trips = studio.engine().outputGuardTrips(); trips != guardTrips)
        {
            guardTrips = trips;
            lastGuardTrip = juce::Time::getCurrentTime();
        }
        if (const auto show = guardTrips > 0 && juce::Time::getCurrentTime() - lastGuardTrip < juce::RelativeTime::seconds (30.0);
            show != guardShown)
        {
            guardShown = show;
            repaint (cpuArea);
        }

        const auto newCpu = studio.engine().cpuLoad();
        if (std::abs (newCpu - cpu) > 0.005)
        {
            cpu = newCpu;
            repaint (cpuArea);
        }

        if (playButton.getToggleState() != studio.isPlaying())
            refresh();
    }

    void TransportBar::paint (juce::Graphics& g)
    {
        g.fillAll (colour::raised);
        g.setColour (colour::hairline);
        g.fillRect (0, getHeight() - 1, getWidth(), 1);

        // Brand mark and song title
        auto mark = titleArea.withSizeKeepingCentre (26, 26).toFloat();
        juce::ColourGradient grad (colour::accent, mark.getX(), mark.getY(), colour::solo, mark.getRight(), mark.getBottom(), false);
        g.setGradientFill (grad);
        g.fillRoundedRectangle (mark, 7.0f);
        juce::Path wave;
        wave.startNewSubPath (mark.getX() + 6.0f, mark.getCentreY());
        wave.cubicTo (mark.getX() + 10.0f, mark.getY() + 5.0f, mark.getX() + 13.0f, mark.getBottom() - 5.0f, mark.getCentreX() + 2.0f, mark.getCentreY());
        wave.cubicTo (mark.getCentreX() + 5.0f, mark.getY() + 8.0f, mark.getRight() - 7.0f, mark.getY() + 9.0f, mark.getRight() - 5.0f, mark.getCentreY());
        g.setColour (colour::canvas);
        g.strokePath (wave, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        auto title = songNameArea;
        if (hovered == 1)
        {
            g.setColour (colour::controlHover);
            g.fillRoundedRectangle (title.toFloat().reduced (-4.0f, 6.0f), size::radiusSmall);
        }
        g.setColour (colour::text);
        g.setFont (font (type::body, Weight::semibold));
        g.drawText (studio.songTitle(), title.withTrimmedBottom (getHeight() / 2 - 2).withTrimmedTop (9), juce::Justification::bottomLeft, true);
        g.setColour (studio.isDirty() ? colour::warning : colour::textFaint);
        g.setFont (font (type::caption));
        const auto autosaved = studio.lastAutosave();
        const auto state = ! studio.isDirty() ? (studio.file() == juce::File() ? juce::String ("Not saved yet") : juce::String ("Saved"))
                         : autosaved.toMilliseconds() > 0 ? "Unsaved, autosaved " + autosaved.formatted ("%H:%M")
                                                          : juce::String ("Unsaved changes");
        g.drawText (state,
                    title.withTrimmedTop (getHeight() / 2 + 1), juce::Justification::topLeft, true);

        // Position display
        auto lcd = positionArea.toFloat();
        drawSunkenField (g, lcd);
        auto content = lcd.reduced (10.0f, 4.0f);
        g.setColour (studio.isRecording() ? colour::record : colour::text);
        g.setFont (monoFont (type::display));
        g.drawText (positionText, content.removeFromLeft (118.0f), juce::Justification::centredLeft);
        g.setColour (colour::textDim);
        g.setFont (monoFont (type::label));
        if (content.getWidth() >= 56.0f)   // a narrow window keeps the bars and drops the minutes
            g.drawText (timeText, content, juce::Justification::centredRight);

        // Time signature
        auto sig = signatureArea.toFloat();
        drawSunkenField (g, sig);
        auto sigContent = sig.reduced (8.0f, 2.0f);
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption - 1.0f, Weight::semibold));
        g.drawText ("METER", sigContent.removeFromTop (12.0f), juce::Justification::centredLeft);
        g.setColour (colour::text);
        g.setFont (monoFont (15.0f));
        g.drawText (juce::String (studio.project().timeSigNumerator) + "/" + juce::String (studio.project().timeSigDenominator),
                    sigContent, juce::Justification::centredLeft);

        // Song key (ADR-0060)
        auto keyR = keyArea.toFloat();
        drawSunkenField (g, keyR);
        if (hovered == 2)
        {
            g.setColour (colour::accent.withAlpha (0.6f));
            g.drawRoundedRectangle (keyR.reduced (0.5f), size::radiusSmall, 1.0f);
        }
        auto keyContent = keyR.reduced (8.0f, 2.0f);
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption - 1.0f, Weight::semibold));
        const auto t = studio.project().transpose;
        g.drawText (t == 0 ? juce::String ("KEY") : "KEY  " + juce::String (t > 0 ? "+" : "") + juce::String (t) + " ST",
                    keyContent.removeFromTop (12.0f), juce::Justification::centredLeft);
        if (const auto k = studio.songKey())
        {
            g.setColour (colour::text);
            g.setFont (monoFont (15.0f));
            g.drawFittedText (juce::String (model::scale::songKeyText (*k)), keyContent.toNearestInt(), juce::Justification::centredLeft, 1, 0.6f);
        }
        else
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::label));
            g.drawText ("Set", keyContent, juce::Justification::centredLeft);
        }

        // CPU
        auto cpuR = cpuArea.toFloat();
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption - 1.0f, Weight::semibold));
        {
            auto caption = cpuR.removeFromTop (cpuR.getHeight() * 0.5f);
            g.drawText ("CPU", caption, juce::Justification::bottomLeft);
            if (guardShown || memoryHigh)
            {
                // The output guard outranks the RAM warning: it means sound was cut.
                const juce::String mark = guardShown ? "Guard" : "RAM";
                // "RAM" in body text (it must stay readable in the light looks) behind a warning dot,
                // a UI mark that needs only 3:1. The tooltip says what it means.
                const auto font = g.getCurrentFont();
                const auto width = juce::GlyphArrangement::getStringWidth (font, mark);
                g.setColour (colour::text);
                g.drawText (mark, caption, juce::Justification::bottomRight);
                const auto dot = 5.0f;
                g.setColour (guardShown ? colour::danger : colour::warning);
                g.fillEllipse (caption.getRight() - width - dot - 3.0f, caption.getBottom() - font.getHeight() * 0.5f - dot * 0.5f, dot, dot);
            }
        }
        auto barArea = cpuR.removeFromTop (6.0f).withTrimmedTop (2.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (barArea, 2.0f);
        g.setColour (cpu > 0.8 ? colour::danger : cpu > 0.5 ? colour::warning : colour::success);
        g.fillRoundedRectangle (barArea.withWidth (barArea.getWidth() * static_cast<float> (juce::jlimit (0.02, 1.0, cpu))), 2.0f);
        g.setColour (colour::textDim);
        g.setFont (monoFont (type::caption));
        g.drawText (juce::String (juce::roundToInt (cpu * 100.0)) + "%", cpuR, juce::Justification::centredLeft);

        // Persistent Retrospective Record capture indicator (P3-F01): visible even when transport is stopped.
        if (studio.inputHistorySettings().enabled && ! inputHistoryArea.isEmpty())
        {
            const auto pill = inputHistoryArea.toFloat();
            const bool gaps = studio.inputHistoryHasGaps();
            const bool active = studio.isInputHistoryCapturing();
            const auto badgeCol = gaps ? colour::warning : (active ? colour::record : colour::textFaint);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (pill, size::radiusSmall);
            g.setColour (badgeCol);
            g.drawRoundedRectangle (pill.reduced (0.5f), size::radiusSmall, 1.25f);
            g.fillEllipse (pill.getX() + 6.0f, pill.getCentreY() - 3.5f, 7.0f, 7.0f);

            const int secs = static_cast<int> (std::floor (studio.inputHistorySeconds()));
            juce::String label = "MIC " + juce::String (secs) + "s";
            if (gaps)
                label << "!";
            g.setColour (colour::text);
            g.setFont (monoFont (type::caption - 1.0f));
            g.drawText (label, pill.withTrimmedLeft (15.0f).withTrimmedRight (4.0f), juce::Justification::centredLeft, false);
        }
    }

    void TransportBar::resized()
    {
        auto r = getLocalBounds().reduced (space::md, 10);
        titleArea = r.removeFromLeft (28);
        songNameArea = juce::Rectangle<int> (titleArea.getRight() + 10, 0, 170, getHeight());
        r.removeFromLeft (180);

        const int b = r.getHeight();
        for (auto* button : { &newButton, &openButton, &saveButton, &exportButton })
            button->setBounds (r.removeFromLeft (b - 4));
        r.removeFromLeft (space::sm);
        for (auto* button : { &undoButton, &redoButton })
            button->setBounds (r.removeFromLeft (b - 4));

        const bool showInputPill = studio.inputHistorySettings().enabled;
        auto right = r.removeFromRight ((showInputPill ? 330 : 250) + b);
        settingsButton.setBounds (right.removeFromRight (b - 4));
        right.removeFromRight (space::xs);
        lookButton.setBounds (right.removeFromRight (b - 4));
        right.removeFromRight (space::xs);
        assistantButton.setBounds (right.removeFromRight (b - 4));
        right.removeFromRight (space::xs);
        guidesButton.setBounds (right.removeFromRight (b - 4));
        right.removeFromRight (space::xs);
        browserButton.setBounds (right.removeFromRight (b - 4));
        right.removeFromRight (space::md);
        outputMeter.setBounds (right.removeFromRight (16).withTrimmedTop (-4).withTrimmedBottom (-4));
        right.removeFromRight (space::md);
        cpuArea = right.removeFromRight (64);
        if (showInputPill)
        {
            right.removeFromRight (space::xs);
            inputHistoryArea = right.removeFromRight (74).reduced (0, 6);
        }
        else
        {
            inputHistoryArea = {};
        }

        // Centre cluster
        const int clusterWidth = 7 * (b + 2) + 76 + 12 + 200 + 8 + 84 + 8 + 68 + 8 + 64 + 8 + 80 + 8 + 76;
        // In a narrow window the position field gives way first (down to the bars alone), then
        // the transpose field hides (ADR-0074).
        const auto extra = std::max (0, clusterWidth - r.getWidth());
        const auto positionWidth = std::max (124, 200 - extra);
        const bool showTranspose = extra <= 200 - 124;
        auto cluster = r.withSizeKeepingCentre (std::min (clusterWidth, r.getWidth()), r.getHeight());
        startButton.setBounds (cluster.removeFromLeft (b)); cluster.removeFromLeft (2);
        stopButton.setBounds (cluster.removeFromLeft (b)); cluster.removeFromLeft (2);
        playButton.setBounds (cluster.removeFromLeft (b + 8)); cluster.removeFromLeft (2);
        recordButton.setBounds (cluster.removeFromLeft (b)); cluster.removeFromLeft (8);
        modeButton.setBounds (cluster.removeFromLeft (72)); cluster.removeFromLeft (4);
        loopButton.setBounds (cluster.removeFromLeft (b)); cluster.removeFromLeft (2);
        metronomeButton.setBounds (cluster.removeFromLeft (b)); cluster.removeFromLeft (2);
        recordOptionsButton.setBounds (cluster.removeFromLeft (b)); cluster.removeFromLeft (12);
        positionArea = cluster.removeFromLeft (positionWidth);
        cluster.removeFromLeft (8);
        tempo.setBounds (cluster.removeFromLeft (84));
        cluster.removeFromLeft (8);
        swing.setBounds (cluster.removeFromLeft (68));
        cluster.removeFromLeft (8);
        signatureArea = cluster.removeFromLeft (64);
        cluster.removeFromLeft (8);
        keyArea = cluster.removeFromLeft (80);
        cluster.removeFromLeft (8);
        transpose.setVisible (showTranspose);
        transpose.setBounds (cluster.removeFromLeft (76));
    }

    void TransportBar::openRetrospectiveRecord()
    {
        RetrospectiveRecordDialog::open (studio);
    }

    void TransportBar::saveAudioLogAs()
    {
        const auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                               .getChildFile (juce::File::createLegalFileName (studio.songTitle() + " audio log") + ".wav");
        logChooser = std::make_unique<juce::FileChooser> ("Save the audio log", start, "*.wav");
        juce::Component::SafePointer<TransportBar> safe (this);
        logChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                 [safe] (const juce::FileChooser& fc)
                                 {
                                     const auto file = fc.getResult();
                                     if (safe != nullptr && file != juce::File())
                                         (void) safe->studio.saveAudioLog (10.0, false, file.withFileExtension (".wav"));
                                 });
    }

    void TransportBar::showRecordOptions()
    {
        juce::PopupMenu m;
        m.addSectionHeader ("Count-in (clicks before recording from a stop)");
        for (const auto c : { model::CountIn::off, model::CountIn::oneBeat, model::CountIn::twoBeats,
                              model::CountIn::oneBar, model::CountIn::twoBars, model::CountIn::fourBars })
        {
            const auto name = juce::String (model::countInName (c));
            m.addItem (100 + static_cast<int> (c), c == model::CountIn::off ? juce::String ("Off") : name, true, studio.countIn() == c);
        }
        m.addSeparator();
        m.addSectionHeader ("When you record over clips");
        m.addItem (20, "Layer: the old and the new both play", true, studio.recordOver() == model::RecordOver::layer);
        m.addItem (21, "Tape: the new replaces what it covers", true, studio.recordOver() == model::RecordOver::tape);
        m.addItem (22, "Lanes: keep every take, play the newest", true, studio.recordOver() == model::RecordOver::lanes);
        m.addSeparator();
        m.addItem (23, "Pattern mode: keep recording until I stop (off: loop and add)", true, studio.patternRunsOn());
        m.addSeparator();
        m.addItem (1, "Punch in and out at the range (turns Loop off)", true, studio.punchEnabled());
        juce::PopupMenu pre, post;
        for (int bars = 0; bars <= 4; ++bars)
        {
            const auto label = bars == 0 ? juce::String ("None") : juce::String (bars) + (bars == 1 ? " bar" : " bars");
            pre.addItem (200 + bars, label, true, studio.preRollBars() == bars);
            post.addItem (300 + bars, label, true, studio.postRollBars() == bars);
        }
        m.addSubMenu ("Pre-roll before the punch-in", pre);
        m.addSubMenu ("Post-roll after the punch-out (then stop)", post);
        m.addSeparator();
        m.addItem (2, "Recording offset: " + juce::String (studio.recordOffsetMs(), 1) + " ms...");

        // FL recording workflows (ADR-0072)
        m.addSeparator();
        const auto filter = studio.recordFilter();
        m.addSectionHeader ("Record filter (what pressing Record records)");
        m.addItem (3, "Audio", true, filter.audio);
        m.addItem (4, "Notes", true, filter.notes);
        juce::PopupMenu quantize;
        const std::array<std::pair<double, const char*>, 7> grids { { { 0.0, "Off" }, { 1.0, "1/4" }, { 0.5, "1/8" }, { 0.25, "1/16" },
                                                         { 0.125, "1/32" }, { 1.0 / 3.0, "1/8 triplet" }, { 1.0 / 6.0, "1/16 triplet" } } };
        for (int i = 0; i < static_cast<int> (grids.size()); ++i)
            quantize.addItem (400 + i, grids[static_cast<size_t> (i)].second, true, std::abs (studio.inputQuantize() - grids[static_cast<size_t> (i)].first) < 1.0e-9);
        m.addSubMenu ("Input quantize (recorded notes snap to)", quantize);
        juce::PopupMenu log;
        const int minutes[] = { 2, 5, 10, 20, 30 };
        const auto logged = studio.scoreLogLength();
        for (const auto mins : minutes)
            log.addItem (500 + mins, "Dump the last " + juce::String (mins) + " minutes into the selected pattern", logged > 0.0);
        log.addSeparator();
        log.addItem (6, "Clear the score log", logged > 0.0);
        m.addSubMenu ("Score log (every note you played, kept 30 minutes)", log);
        {
            // Retrospective physical-input history (P3-F01): independent from master Audio logger and MIDI score log.
            const auto cfg = studio.inputHistorySettings();
            const double held = studio.inputHistorySeconds();
            const auto dev = studio.engine().deviceStatus();
            const double rate = dev.sampleRate > 0.0 ? dev.sampleRate : 48000.0;
            juce::PopupMenu retro;
            retro.addItem (800, "Capture selected input in RAM (off by default)", true, cfg.enabled);
            retro.addItem (801, "Recover last... (" + studio.inputHistorySourceLabel() + ")");
            retro.addItem (802, "Clear input history", held > 0.0);
            retro.addSeparator();
            juce::PopupMenu dur;
            for (const int sec : { 30, 60, 120, 300 })
            {
                const double mb = static_cast<double> (dsp::InputHistoryLog::payloadMemoryBytes (rate, cfg.numChannels, static_cast<double> (sec))) / (1024.0 * 1024.0);
                const auto label = (sec < 60 ? juce::String (sec) + " s" : juce::String (sec / 60) + " min")
                                   + " (~" + juce::String (mb, mb < 10.0 ? 1 : 0) + " MB)";
                dur.addItem (810 + sec, label, true, cfg.seconds == sec);
            }
            retro.addSubMenu ("Retained duration", dur);
            juce::String title = "Retrospective input history (";
            if (! cfg.enabled)
                title << "off";
            else
                title << juce::String (held, 1) << " s held" << (studio.inputHistoryHasGaps() ? ", gaps" : "");
            title << ")";
            m.addSubMenu (title, retro);
        }
        {
            // Audio logger (ADR-0084): the last minutes of the master, in memory only.
            const auto logger = studio.audioLogger();
            const auto held = studio.audioLogSeconds();
            juce::PopupMenu audioLog;
            audioLog.addItem (7, "Keep the last minutes of the master in memory", true, logger.on);
            juce::PopupMenu lengths;
            for (const auto mins : { 1, 2, 5, 10 })
                lengths.addItem (600 + mins, juce::String (mins) + (mins == 1 ? " minute" : " minutes") + " (about "
                                     + juce::String (juce::roundToInt (mins * 60.0 * 48000.0 * 2.0 * 4.0 / 1.0e6)) + " MB at 48 kHz)",
                                 true, logger.minutes == mins);
            audioLog.addSubMenu ("Length", lengths, logger.on);
            audioLog.addItem (8, "Capture before the master effects and fader", logger.on, logger.beforeEffects);
            audioLog.addItem (9, "Capture after the master effects and fader", logger.on, ! logger.beforeEffects);
            audioLog.addSeparator();
            for (const auto mins : { 1, 2, 5, 10 })
                if (mins <= logger.minutes)
                    audioLog.addItem (700 + mins, "Put the last " + (mins == 1 ? juce::String ("minute") : juce::String (mins) + " minutes")
                                                      + " on a new track", held > 0.0);
            audioLog.addItem (10, "Save everything it holds as a WAV file...", held > 0.0);
            audioLog.addItem (11, "Clear the audio log", held > 0.0);
            m.addSubMenu ("Audio logger (" + (held > 0.0 ? juce::String (held / 60.0, 1) + " min held" : juce::String ("empty")) + ")", audioLog);
        }
        m.addItem (5, "Cancel recording (keeps nothing)", studio.isRecording());

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&recordOptionsButton), [this, grids] (int r)
        {
            if (r == 800)
            {
                auto cfg = studio.inputHistorySettings();
                cfg.enabled = ! cfg.enabled;
                studio.setInputHistorySettings (cfg);
                return;
            }
            if (r == 801)
            {
                openRetrospectiveRecord();
                return;
            }
            if (r == 802)
            {
                studio.clearInputHistory();
                return;
            }
            if (r >= 810)
            {
                auto cfg = studio.inputHistorySettings();
                cfg.seconds = r - 810;
                studio.setInputHistorySettings (cfg);
                return;
            }
            if (r >= 700)
            {
                (void) studio.saveAudioLog (static_cast<double> (r - 700), true);
                return;
            }
            if (r >= 600)
            {
                auto logger = studio.audioLogger();
                logger.minutes = r - 600;
                studio.setAudioLogger (logger);
                return;
            }
            if (r >= 7 && r <= 11)
            {
                auto logger = studio.audioLogger();
                if (r == 7) { logger.on = ! logger.on; studio.setAudioLogger (logger); }
                else if (r == 8 || r == 9) { logger.beforeEffects = r == 8; studio.setAudioLogger (logger); }
                else if (r == 11) studio.clearAudioLog();
                else saveAudioLogAs();
                return;
            }
            if (r >= 500)
            {
                studio.dumpScoreLog (static_cast<double> (r - 500));
                return;
            }
            if (r >= 400)
            {
                studio.setInputQuantize (grids[static_cast<size_t> (r - 400)].first);
                return;
            }
            if (r >= 3 && r <= 6)
            {
                auto f = studio.recordFilter();
                if (r == 3) { f.audio = ! f.audio; studio.setRecordFilter (f); }
                else if (r == 4) { f.notes = ! f.notes; studio.setRecordFilter (f); }
                else if (r == 5) studio.cancelRecording();
                else studio.clearScoreLog();
                return;
            }
            if (r >= 300)
                studio.setPunchRolls (studio.preRollBars(), r - 300);
            else if (r >= 200)
                studio.setPunchRolls (r - 200, studio.postRollBars());
            else if (r >= 100)
                studio.setCountIn (static_cast<model::CountIn> (r - 100));
            else if (r >= 20 && r <= 22)
                studio.setRecordOver (r == 21 ? model::RecordOver::tape : r == 22 ? model::RecordOver::lanes : model::RecordOver::layer);
            else if (r == 23)
                studio.setPatternRunsOn (! studio.patternRunsOn());
            else if (r == 1)
                studio.togglePunch();
            else if (r == 2)
            {
                askRecordOffset();
                return;
            }
            else
                return;
            if (onRecordOptionsChanged)
                onRecordOptionsChanged();
        });
    }

    void TransportBar::askRecordOffset()
    {
        auto* w = new juce::AlertWindow ("Recording offset",
                                         "Milliseconds, -500 to 500. Positive values move new recordings earlier, "
                                         "negative values later. Use it when recordings land late or early after "
                                         "the latency the audio driver reports.",
                                         juce::MessageBoxIconType::NoIcon, this);
        w->addTextEditor ("ms", juce::String (studio.recordOffsetMs(), 1));
        w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<TransportBar> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int result)
        {
            if (safe == nullptr || result != 1)
                return;
            const auto text = w->getTextEditorContents ("ms").trim();
            if (! text.containsOnly ("-+0123456789.") || text.isEmpty())
            {
                safe->studio.setMessage ("The recording offset must be a number of milliseconds.");
                return;
            }
            safe->studio.setRecordOffsetMs (text.getDoubleValue());
            safe->studio.setMessage ("Recording offset " + juce::String (safe->studio.recordOffsetMs(), 1) + " ms");
            if (safe->onRecordOptionsChanged)
                safe->onRecordOptionsChanged();
        }), true);
    }

    void TransportBar::mouseDown (const juce::MouseEvent& e)
    {
        if (signatureArea.contains (e.getPosition()))
        {
            juce::PopupMenu m;
            const std::pair<int, int> sigs[] { { 4, 4 }, { 3, 4 }, { 2, 4 }, { 5, 4 }, { 6, 8 }, { 7, 8 }, { 12, 8 } };
            int id = 1;
            for (const auto& [n, d] : sigs)
                m.addItem (id++, juce::String (n) + "/" + juce::String (d), true,
                           studio.project().timeSigNumerator == n && studio.project().timeSigDenominator == d);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (signatureArea)), [this, sigs] (int r)
            {
                if (r <= 0)
                    return;
                studio.checkpoint();
                studio.project().timeSigNumerator = sigs[r - 1].first;
                studio.project().timeSigDenominator = sigs[r - 1].second;
                studio.changed();
            });
        }
        else if (keyArea.contains (e.getPosition()))
        {
            showKeyMenu();
        }
        else if (songNameArea.contains (e.getPosition()))
        {
            if (onSongInfo)
                onSongInfo();
        }
        else if (studio.inputHistorySettings().enabled && inputHistoryArea.contains (e.getPosition()))
        {
            openRetrospectiveRecord();
        }
        else if (positionArea.contains (e.getPosition()))
        {
            studio.setPlayhead (0.0);
        }
    }

    void TransportBar::mouseMove (const juce::MouseEvent& e)
    {
        const auto p = e.getPosition();
        const int now = songNameArea.contains (p) ? 1 : keyArea.contains (p) ? 2 : signatureArea.contains (p) ? 3 : 0;
        setMouseCursor (now != 0 || positionArea.contains (p)
                            || (studio.inputHistorySettings().enabled && inputHistoryArea.contains (p))
                            ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        if (now != hovered)
        {
            hovered = now;
            repaint();
        }
    }

    void TransportBar::mouseExit (const juce::MouseEvent&)
    {
        if (hovered != 0)
        {
            hovered = 0;
            repaint();
        }
    }

    juce::String TransportBar::getTooltip()
    {
        const auto p = getMouseXYRelative();
        if (songNameArea.contains (p))
            return "Song info: title, credits, key and recording date. Click to edit";
        if (keyArea.contains (p))
        {
            const auto k = studio.songKey();
            return (k ? "Key: " + juce::String (model::scale::songKeyName (*k)) + ". " : juce::String ("No key yet. "))
                 + "Click to change it. The piano roll shows and snaps to its scale";
        }
        if (signatureArea.contains (p))
            return "Time signature: click to change";
        if (positionArea.contains (p))
            return "Position in bars, beats and ticks, and in minutes. Click to go to the start";
        if (cpuArea.contains (p))
        {
            const auto gb = static_cast<double> (audioBytes) / (1024.0 * 1024.0 * 1024.0);
            const auto size = gb >= 1.0 ? juce::String (gb, 1) + " GB"
                                        : juce::String (juce::roundToInt (gb * 1024.0)) + " MB";
            const auto ram = juce::String (juce::roundToInt (juce::SystemStats::getMemorySizeInMegabytes() / 1024.0)) + " GB";
            const auto streamed = static_cast<double> (studio.engine().projectPlayer().audioStreamedBytes()) / (1024.0 * 1024.0 * 1024.0);
            const auto fromDisk = streamed <= 0.0 ? juce::String()
                                : ". Long files (" + (streamed >= 1.0 ? juce::String (streamed, 1) + " GB" : juce::String (juce::roundToInt (streamed * 1024.0)) + " MB")
                                  + ") play from disk and use memory only while they play";
            const auto guard = guardTrips == 0 ? juce::String()
                             : "Output guard: cut the sound " + juce::String (guardTrips) + (guardTrips == 1 ? " time" : " times")
                               + " (last at " + lastGuardTrip.formatted ("%H:%M:%S")
                               + ") because something produced broken or extreme audio. It protects your speakers and comes back by itself; "
                                 "check the effect or plug-in you changed last.\n";
            return guard + "Audio engine load: " + juce::String (juce::roundToInt (cpu * 100.0)) + "%. The song's audio uses "
                 + size + " of memory (this computer has " + ram + ")" + fromDisk
                 + (memoryHigh ? ". That is over half of it, so close other programs if playback stutters" : juce::String());
        }
        return {};
    }

    void TransportBar::showTempoMenu()
    {
        juce::PopupMenu m;
        const auto bpm = studio.project().bpm;
        m.addItem (1, "Tap tempo...");
        m.addSeparator();
        m.addItem (2, "Double (" + juce::String (std::min (999.0, bpm * 2.0), 1) + " BPM)", bpm * 2.0 <= 999.0);
        m.addItem (3, "Halve (" + juce::String (std::max (20.0, bpm / 2.0), 1) + " BPM)", bpm / 2.0 >= 20.0);
        m.addItem (4, "Round to " + juce::String (std::round (bpm)) + " BPM", std::abs (bpm - std::round (bpm)) > 1.0e-6);
        juce::Component::SafePointer<TransportBar> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&tempo), [safe] (int r)
        {
            if (safe == nullptr || r <= 0)
                return;
            if (r == 1)
            {
                safe->showTapTempo();
                return;
            }
            auto& st = safe->studio;
            const auto now = st.project().bpm;
            st.checkpoint();
            st.project().setTempo (r == 2 ? now * 2.0 : r == 3 ? now / 2.0 : std::round (now));
            st.changed();
        });
    }

    std::unique_ptr<juce::Component> TransportBar::tapTempoForSnapshot()
    {
        auto panel = std::make_unique<TapTempoPanel> (studio);
        panel->showTaps ({ 0.0, 0.5, 1.0 });
        return panel;
    }

    void TransportBar::showTapTempo()
    {
        auto panel = std::make_unique<TapTempoPanel> (studio);
        juce::CallOutBox::launchAsynchronously (std::move (panel), tempo.getScreenBounds(), nullptr);
    }

    void TransportBar::showKeyMenu()
    {
        using model::scale::Mode;
        using model::scale::SongKey;
        const auto current = studio.songKey();
        constexpr int majorBase = 1, minorBase = 13, moveBase = 100, clearId = 200, infoId = 201, panelId = 202, transposeBase = 300;

        // Majors and minors side by side, each in circle-of-semitones order.
        juce::PopupMenu m;
        m.addSectionHeader ("Major");
        for (int t = 0; t < 12; ++t)
        {
            const SongKey k { t, Mode::major };
            m.addItem (majorBase + t, juce::String (model::scale::songKeyText (k)), true, current == k);
        }
        m.addColumnBreak();
        m.addSectionHeader ("Minor");
        for (int t = 0; t < 12; ++t)
        {
            const SongKey k { t, Mode::minor };
            m.addItem (minorBase + t, juce::String (model::scale::songKeyText (k)), true, current == k);
        }
        m.addColumnBreak();
        m.addSectionHeader ("Notes");
        juce::PopupMenu move;
        for (int i = 0; i < 24; ++i)
        {
            const SongKey k { i % 12, i < 12 ? Mode::major : Mode::minor };
            if (i == 12)
                move.addColumnBreak();
            move.addItem (moveBase + i, juce::String (model::scale::songKeyName (k)), current.has_value() && current != k);
        }
        m.addSubMenu ("Change key and move the notes", move, current.has_value());
        m.addItem (panelId, "Other scales and key changes...");
        juce::PopupMenu shift;
        for (int t = model::Project::maxTranspose; t >= -model::Project::maxTranspose; --t)
            shift.addItem (transposeBase + t, t == 0 ? juce::String ("Off") : juce::String (t > 0 ? "+" : "") + juce::String (t) + " semitones",
                           true, studio.project().transpose == t);
        m.addSubMenu ("Transpose playback (notes stay)", shift);
        m.addItem (clearId, "No key (turns scale snap off)", current.has_value());
        m.addSeparator();
        m.addItem (infoId, "Song info...");

        juce::Component::SafePointer<TransportBar> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (keyArea)), [safe] (int r)
        {
            if (safe == nullptr || r <= 0)
                return;
            auto& st = safe->studio;
            if (r >= moveBase && r < moveBase + 24)
            {
                const SongKey to { (r - moveBase) % 12, r - moveBase < 12 ? Mode::major : Mode::minor };
                const auto moved = st.moveSongToKey (to);
                st.setMessage ("Key " + juce::String (model::scale::songKeyName (to)) + ": moved " + juce::String (moved)
                                   + (moved == 1 ? " note" : " notes") + " (drums stay). Undo puts them back.");
            }
            else if (r >= majorBase && r < minorBase + 12)
            {
                const SongKey k { (r - majorBase) % 12, r < minorBase ? Mode::major : Mode::minor };
                st.setSongKey (k);
                st.setMessage ("Key " + juce::String (model::scale::songKeyName (k))
                                   + ". Notes stay where they are; notes outside the key are marked in the piano roll.");
            }
            else if (r == clearId)
            {
                st.setSongKey (std::nullopt);
                st.setMessage ("The song has no key now");
            }
            else if (r >= transposeBase - model::Project::maxTranspose && r <= transposeBase + model::Project::maxTranspose)
            {
                st.checkpoint();
                safe->transpose.setValue (r - transposeBase, true);
            }
            else if (r == panelId)
            {
                KeyPanel::open (st, *safe, safe->keyArea, 0.0);
            }
            else if (r == infoId && safe->onSongInfo)
            {
                safe->onSongInfo();
            }
        });
    }
}
