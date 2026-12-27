#include <Studio.h>
#include <ui/LookAndFeel.h>
#include <views/ArrangementView.h>
#include <views/PianoRollView.h>

#include <ms/model/RecordOver.h>
#include <ms/model/Routing.h>

#include <catch2/generators/catch_generators.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

using namespace ms;
using model::RecordOver;

namespace
{
    /** A MIDI keyboard played into the engine while the app's own Record runs, with a tone at the
        audio input standing in for a microphone (ADR-0219). */
    struct Rig
    {
        static constexpr double rate = 48000.0;
        static constexpr int block = 480;   // 10 ms: 0.02 beats at 120

        juce::ScopedJuceInitialiser_GUI gui;
        ui::StudioLookAndFeel laf;
        juce::File folder { juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-keys-" + juce::Uuid().toString()) };
        app::Studio studio;
        model::Id mic = 0, piano = 0, pianoTrack = 0;
        double phase = 0.0;
        float level = 0.25f;   ///< of the tone at the input

        Rig()
        {
            laf.applyTokens();
            juce::LookAndFeel::setDefaultLookAndFeel (&laf);
            REQUIRE (folder.createDirectory().wasOk());
            auto& song = studio.project();
            song.tracks.clear();
            song.patterns.clear();
            song.bpm = 120.0;
            song.loopEnabled = false;
            mic = model::routing::addRecordTrack (song);
            piano = song.addInstrument ("Mr Ivory", model::InstrumentKind::synth);
            pianoTrack = model::routing::addInstrumentTrack (song, piano, 0.0);
            studio.engine().closeDevice();   // this rig is the only one that runs the engine
            studio.engine().engineProcessor().prepare (rate, block, 2, 2);
            studio.changed();
            REQUIRE (studio.saveTo (folder.getChildFile ("Song.mssong")).ok());
            // What adding an instrument track in the arrangement selects.
            studio.selectTrack (pianoTrack);
            studio.selectInstrument (piano);
            studio.selectClip (track (pianoTrack).clips.front().id);
        }
        ~Rig()
        {
            studio.stop();
            studio.engine().engineProcessor().release();
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
            folder.deleteRecursively();
        }

        const model::Track& track (model::Id id) { return *studio.project().findTrack (id); }

        void run (double beats)
        {
            juce::AudioBuffer<float> in (2, block), out (2, block);
            const auto blocks = static_cast<int> (std::lround (beats * 0.5 * rate / block));
            for (int b = 0; b < blocks; ++b)
            {
                for (int i = 0; i < block; ++i, phase += 440.0 / rate)
                    for (int c = 0; c < 2; ++c)
                        in.setSample (c, i, level * static_cast<float> (std::sin (phase * juce::MathConstants<double>::twoPi)));
                studio.engine().engineProcessor().process (in.getArrayOfReadPointers(), 2, out.getArrayOfWritePointers(), 2, block);
                juce::Thread::sleep (2);   // the disk thread keeps up
            }
        }
        void key (juce::MidiMessage m)
        {
            m.setTimeStamp (juce::Time::getMillisecondCounterHiRes() * 0.001);
            studio.engine().engineProcessor().queueMidi (m);
        }
        /** Four notes, one a beat. */
        void phrase()
        {
            for (const int k : { 60, 64, 67, 72 })
            {
                key (juce::MidiMessage::noteOn (1, k, 0.8f));
                run (0.75);
                key (juce::MidiMessage::noteOff (1, k));
                run (0.25);
            }
        }
        void take()
        {
            studio.toggleRecord();
            REQUIRE (studio.isRecording());
            phrase();
            studio.stop();
            REQUIRE_FALSE (studio.isRecording());
        }

        /** Notes of the piano that a track's clips play. */
        int notesOn (model::Id id)
        {
            int n = 0;
            for (const auto& c : track (id).clips)
                if (c.kind == model::ClipKind::pattern)
                    if (const auto* p = studio.project().findPattern (c.patternId))
                        if (const auto it = p->notes.find (piano); it != p->notes.end())
                            n += static_cast<int> (it->second.size());
            return n;
        }
        int audioOn (model::Id id)
        {
            const auto& clips = track (id).clips;
            return static_cast<int> (std::count_if (clips.begin(), clips.end(), [] (const auto& c) { return c.kind == model::ClipKind::audio; }));
        }
        /** Notes the piano roll would show now. */
        int shownNotes()
        {
            const auto* p = studio.project().findPattern (studio.selectedPattern());
            const auto it = p != nullptr ? p->notes.find (studio.selectedInstrument()) : decltype (p->notes.end()) {};
            return p != nullptr && it != p->notes.end() ? static_cast<int> (it->second.size()) : 0;
        }

        void shoot (const juce::String& name, juce::Component& top, juce::Component& bottom)
        {
            const auto dir = juce::SystemStats::getEnvironmentVariable ("MS_SHOTS", {});
            if (dir.isEmpty())
                return;
            juce::Image all (juce::Image::RGB, top.getWidth(), top.getHeight() + bottom.getHeight(), true);
            {
                juce::Graphics g (all);
                g.drawImageAt (top.createComponentSnapshot (top.getLocalBounds(), true, 1.0f), 0, 0);
                g.drawImageAt (bottom.createComponentSnapshot (bottom.getLocalBounds(), true, 1.0f), 0, top.getHeight());
            }
            const auto target = juce::File (dir).getChildFile (name + ".png");
            target.deleteFile();
            juce::FileOutputStream out (target);
            juce::PNGImageFormat().writeImageToStream (all, out);
        }
    };
}

TEST_CASE ("Notes from a MIDI keyboard land on the instrument's own track", "[app][midirecord]")
{
    Rig r;
    app::ArrangementView arrangement (r.studio);
    arrangement.setSize (1240, 330);
    app::PianoRollView roll (r.studio);
    roll.setSize (1240, 380);

    r.studio.toggleRecord();
    REQUIRE (r.studio.isRecording());
    r.phrase();
    juce::Timer::callPendingTimersSynchronously();
    r.shoot ("keys-recording", arrangement, roll);
    r.studio.stop();
    r.shoot ("keys-recorded", arrangement, roll);

    CHECK (r.notesOn (r.pianoTrack) == 4);
    CHECK (r.notesOn (r.mic) == 0);
    CHECK (r.shownNotes() == 4);
    CHECK (r.audioOn (r.mic) == 1);   // the armed microphone track still records beside it
    CHECK (r.audioOn (r.pianoTrack) == 0);
}

TEST_CASE ("With no microphone track armed, only the notes are recorded, with no audio file", "[app][midirecord]")
{
    Rig r;
    r.studio.project().findTrack (r.mic)->armed = false;
    r.studio.changed();
    r.take();
    CHECK (r.notesOn (r.pianoTrack) == 4);
    CHECK (r.shownNotes() == 4);
    CHECK (r.audioOn (r.mic) == 0);
    CHECK (r.audioOn (r.pianoTrack) == 0);
    CHECK (r.folder.findChildFiles (juce::File::findFiles, true, "*.wav").isEmpty());
    CHECK_FALSE (r.track (r.mic).armed);          // pressing Record did not arm anything
    CHECK_FALSE (r.track (r.pianoTrack).armed);
}

TEST_CASE ("The empty clip of a new instrument track gives way to the recording, and undo brings it back", "[app][midirecord]")
{
    Rig r;
    const auto empty = r.track (r.pianoTrack).clips.front().id;
    r.take();
    REQUIRE (r.track (r.pianoTrack).clips.size() == 1);
    CHECK (r.track (r.pianoTrack).clips.front().id != empty);
    r.studio.undo();
    REQUIRE (r.track (r.pianoTrack).clips.size() == 1);
    CHECK (r.track (r.pianoTrack).clips.front().id == empty);
    CHECK (r.audioOn (r.mic) == 0);   // sound and notes are one undo step
}

TEST_CASE ("The piano roll's Record button starts and stops a recording and shows the notes as they are played", "[app][midirecord]")
{
    Rig r;
    app::PianoRollView roll (r.studio);
    juce::Button* button = nullptr;
    for (auto* c : roll.getChildren())
        if (auto* b = dynamic_cast<juce::Button*> (c); b != nullptr && b->getName() == "Record keyboard")
            button = b;
    REQUIRE (button != nullptr);
    for (const int width : { 700, 1240, 1700 })   // never squeezed out of a narrow dock
    {
        roll.setSize (width, 380);
        CHECK (button->getWidth() >= 24);
        CHECK (button->getRight() <= width);
    }

    button->onClick();
    REQUIRE (r.studio.isRecording());
    r.phrase();
    juce::Thread::sleep (60);
    juce::Timer::callPendingTimersSynchronously();
    CHECK (button->getToggleState());
    CHECK (r.studio.livePreview().midi.size() == 8);
    CHECK (r.studio.livePreview().noteTrackId == r.pianoTrack);
    button->onClick();
    CHECK_FALSE (r.studio.isRecording());
    r.studio.stop();
    CHECK (r.shownNotes() == 4);
}

TEST_CASE ("Several MIDI keyboards record together, on any channel", "[app][midirecord]")
{
    Rig r;
    r.studio.toggleRecord();
    for (int ch = 1; ch <= 4; ++ch)
        r.key (juce::MidiMessage::noteOn (ch, 48 + ch * 5, 0.7f));
    r.run (1.0);
    for (int ch = 1; ch <= 4; ++ch)
        r.key (juce::MidiMessage::noteOff (ch, 48 + ch * 5));
    r.run (0.5);
    r.studio.stop();
    CHECK (r.notesOn (r.pianoTrack) == 4);
}

TEST_CASE ("Loop recording makes takes on each track: sound on one, notes on the other", "[app][midirecord]")
{
    Rig r;
    auto& song = r.studio.project();
    song.loopStartBeat = 0.0;
    song.loopEndBeat = 4.0;
    song.loopEnabled = true;
    r.studio.changed();
    r.studio.toggleRecord();
    r.phrase();
    r.phrase();
    r.run (0.5);
    r.studio.stop();
    REQUIRE (r.track (r.pianoTrack).takeGroups.size() == 1);
    REQUIRE (r.track (r.mic).takeGroups.size() == 1);
    CHECK (r.track (r.pianoTrack).takeGroups.front().takes.size() == 2);
    CHECK (r.notesOn (r.pianoTrack) == 4);   // one pass plays
    CHECK (r.shownNotes() == 4);             // and the piano roll shows it
    CHECK (r.notesOn (r.mic) == 0);
    CHECK (r.audioOn (r.pianoTrack) == 0);
}

TEST_CASE ("Tape and Lanes work on recorded notes", "[app][midirecord][recordover]")
{
    for (const auto mode : { RecordOver::tape, RecordOver::lanes })
    {
        Rig r;
        r.level = 0.0f;   // a silent microphone leaves nothing
        r.studio.setRecordOver (mode);
        r.take();
        r.studio.setPlayhead (0.0);
        r.take();
        CHECK (r.audioOn (r.mic) == 0);
        const auto& t = r.track (r.pianoTrack);
        CHECK (t.takeGroups.size() == (mode == RecordOver::lanes ? 1u : 0u));
        if (mode == RecordOver::lanes)
            CHECK (t.takeGroups.front().takes.size() == 2);
    }
}

TEST_CASE ("The piano roll shows the take that was recorded, played or clicked", "[app][midirecord][takelanes]")
{
    for (const auto mode : { RecordOver::layer, RecordOver::lanes, RecordOver::tape })
    {
        Rig r;
        r.studio.project().findTrack (r.mic)->armed = false;
        auto& song = r.studio.project();
        song.loopStartBeat = 0.0;
        song.loopEndBeat = 4.0;
        song.loopEnabled = true;
        r.studio.changed();
        r.studio.setRecordOver (mode);
        r.studio.toggleRecord();
        r.phrase();                                      // pass 1: four notes
        r.key (juce::MidiMessage::noteOn (1, 50, 0.8f));   // pass 2: one note, played to the end
        r.run (1.0);
        r.key (juce::MidiMessage::noteOff (1, 50));
        r.run (3.5);
        r.studio.stop();
        CHECK (r.shownNotes() > 0);
        if (mode == RecordOver::tape)
            continue;

        REQUIRE (r.track (r.pianoTrack).takeGroups.size() == 1);
        const auto group = r.track (r.pianoTrack).takeGroups.front();
        REQUIRE (group.takes.size() == 2);
        CHECK (r.studio.selectedPattern() == group.takes[1].clips.front().patternId);

        // Play on the other lane, then a look at the first without playing it.
        CHECK (r.studio.useTake (r.pianoTrack, group.id, 0.0, 4.0, group.takes[0].id));
        CHECK (r.studio.selectedPattern() == group.takes[0].clips.front().patternId);
        CHECK (r.shownNotes() == 4);
        const auto comp = r.track (r.pianoTrack).takeGroups.front().comp;
        CHECK (r.studio.showTakeNotes (r.pianoTrack, group.id, group.takes[1].id));
        CHECK (r.shownNotes() == 1);
        CHECK (r.track (r.pianoTrack).takeGroups.front().comp == comp);
    }
}

TEST_CASE ("An instrument that no track plays still records onto the record track", "[app][midirecord]")
{
    Rig r;
    r.piano = r.studio.project().addInstrument ("Loose", model::InstrumentKind::synth);
    r.studio.changed();
    r.studio.selectTrack (r.mic);
    r.studio.selectInstrument (r.piano);
    r.take();
    CHECK (r.notesOn (r.mic) == 4);
    CHECK (r.notesOn (r.pianoTrack) == 0);
}

namespace
{
    /** Pretend keyboards: which are plugged in, held by another program, and open here. */
    struct Desk
    {
        juce::Array<juce::MidiDeviceInfo> plugged { juce::MidiDeviceInfo { "MPK mini play", "mpk" }, juce::MidiDeviceInfo { "M25", "m25" } };
        juce::StringArray heldElsewhere, open;
        int tries = 0;

        explicit Desk (app::Studio& studio)
        {
            studio.availableMidiInputs = [this] { return plugged; };
            studio.midiWatchForTest().isOpen = [this] (const juce::String& id) { return open.contains (id); };
            studio.midiWatchForTest().open = [this] (const juce::String& id)
            {
                ++tries;
                if (! heldElsewhere.contains (id))
                    open.addIfNotAlreadyThere (id);
            };
        }
    };
}

TEST_CASE ("A keyboard another program holds is named, and connects by itself once it is free", "[app][midirecord][midiwatch]")
{
    Rig r;
    Desk desk (r.studio);
    desk.heldElsewhere.add ("mpk");
    r.studio.watchMidiInputs ({});
    CHECK (desk.open == juce::StringArray ("m25"));
    CHECK (r.studio.midiInputWarning().contains ("MPK mini play"));
    CHECK_FALSE (r.studio.midiInputWarning().contains ("M25"));
    CHECK (r.studio.lastMessage().contains ("another program"));

    // A recording that caught nothing says why.
    r.studio.project().findTrack (r.mic)->armed = false;
    r.studio.toggleRecord();
    r.run (1.0);
    r.studio.stop();
    CHECK (r.studio.lastMessage().contains ("Nothing was recorded"));
    CHECK (r.studio.lastMessage().contains ("MPK mini play"));

    app::PianoRollView roll (r.studio);
    roll.setSize (1240, 380);
    app::ArrangementView arrangement (r.studio);
    arrangement.setSize (1240, 330);
    r.shoot ("keyboard-busy", arrangement, roll);

    desk.heldElsewhere.clear();   // the other program closes; the app's own timer notices
    for (int i = 0; i < 80 && ! desk.open.contains ("mpk"); ++i)
    {
        juce::Thread::sleep (50);
        juce::Timer::callPendingTimersSynchronously();
    }
    CHECK (desk.open.contains ("mpk"));
    CHECK (r.studio.midiInputWarning().isEmpty());
    CHECK (r.studio.lastMessage().contains ("connected again"));
}

TEST_CASE ("A keyboard switched off in Setup stays off, a busy one is not forgotten", "[app][midirecord][midiwatch]")
{
    Rig r;
    Desk desk (r.studio);
    desk.heldElsewhere.add ("mpk");
    r.studio.watchMidiInputs (juce::StringArray ("m25"));
    CHECK (desk.open.isEmpty());
    CHECK (r.studio.unwantedMidiInputs() == juce::StringArray ("m25"));   // what is saved: only the user's choice
    CHECK (r.studio.midiInputWanted ("mpk"));

    r.studio.setMidiInputWanted ("mpk", false);
    CHECK (r.studio.midiInputWarning().isEmpty());                        // switched off: nothing to wait for
    r.studio.setMidiInputWanted ("m25", true);
    CHECK (desk.open == juce::StringArray ("m25"));

    r.studio.setMidiInputWanted ("mpk", true);
    CHECK (r.studio.midiInputWarning().isNotEmpty());
    desk.plugged.remove (0);
    r.studio.checkMidiInputs();
    CHECK (r.studio.midiInputWarning().isEmpty());                        // unplugged: not "in use"
}

namespace
{
    /** Drags a clip's right end in the arrangement, as the mouse does. */
    void dragClipEnd (app::ArrangementView& view, double fromBeat, double toBeat, juce::ModifierKeys extra = {})
    {
        const int y = 200;   // the piano track's row: the ruler and one track are above it
        const auto x = [&] (double beat) { return 196 + juce::roundToInt (beat * 22.0); };
        auto* target = view.getComponentAt (x (fromBeat) - 3, y);
        REQUIRE (target != nullptr);
        const auto a = target->getLocalPoint (&view, juce::Point<int> (x (fromBeat) - 3, y)).toFloat();
        const auto b = target->getLocalPoint (&view, juce::Point<int> (x (toBeat), y)).toFloat();
        const auto event = [&] (juce::Point<float> at, bool dragged)
        {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at,
                                     juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier | extra.getRawFlags()),
                                     0.0f, 0.0f, 0.0f, 0.0f, 0.0f, target, target, juce::Time::getCurrentTime(), a, juce::Time::getCurrentTime(), 1, dragged);
        };
        target->mouseDown (event (a, false));
        target->mouseDrag (event (b, true));
        target->mouseUp (event (b, true));
    }
}

TEST_CASE ("Dragging a clip longer makes its piano roll as long", "[app][midirecord][follow]")
{
    Rig r;
    app::ArrangementView arrangement (r.studio);
    arrangement.setSize (1240, 330);
    arrangement.setVisible (true);
    const auto clip = r.track (r.pianoTrack).clips.front();
    REQUIRE (clip.lengthBeats == 4.0);
    const auto bars = [&] { return r.studio.project().findPattern (clip.patternId)->lengthBeats() / 4.0; };

    dragClipEnd (arrangement, 4.0, 32.0);
    CHECK (r.track (r.pianoTrack).clips.front().lengthBeats == 32.0);
    CHECK (bars() == 8.0);
    r.studio.undo();   // one step
    CHECK (r.track (r.pianoTrack).clips.front().lengthBeats == 4.0);
    CHECK (bars() == 1.0);

    model::Note n;
    n.key = 60;
    r.studio.project().addNote (clip.patternId, r.piano, n);
    r.studio.changed();
    dragClipEnd (arrangement, 4.0, 16.0, juce::ModifierKeys::commandModifier);   // Ctrl: repeat it
    CHECK (r.track (r.pianoTrack).clips.front().lengthBeats == 16.0);
    CHECK (bars() == 1.0);
}

TEST_CASE ("Pattern mode keeps recording past the end of the pattern until Stop", "[app][midirecord][follow]")
{
    Rig r;
    const auto id = r.track (r.pianoTrack).clips.front().patternId;
    const auto pattern = [&] () -> const model::Pattern& { return *r.studio.project().findPattern (id); };
    r.studio.selectPattern (id);
    r.studio.setPatternMode (true);

    r.studio.toggleRecord();
    REQUIRE (r.studio.isRecording());
    r.phrase();
    r.phrase();
    r.phrase();                                // three bars into a one bar pattern
    juce::Thread::sleep (60);
    juce::Timer::callPendingTimersSynchronously();
    REQUIRE_FALSE (r.studio.livePreview().midi.empty());
    CHECK (r.studio.livePreview().midi.back().pass == 0);
    CHECK (r.studio.playhead() > 11.0);        // it did not go back to bar 1
    app::ArrangementView arrangement (r.studio);
    arrangement.setSize (1240, 330);
    app::PianoRollView roll (r.studio);
    roll.setSize (1240, 380);
    r.shoot ("pattern-running-on", arrangement, roll);
    r.studio.stop();

    CHECK (pattern().lengthBeats() == 12.0);
    CHECK (r.track (r.pianoTrack).clips.front().lengthBeats == 12.0);
    const auto& notes = pattern().notes.at (r.piano);
    REQUIRE (notes.size() == 12);
    for (size_t i = 0; i < notes.size(); ++i)   // each note once, where it was played
        CHECK (std::abs (notes[i].startBeat - 1.02 * static_cast<double> (i)) < 0.05);   // the rig plays 51 blocks a beat, not 50
    r.shoot ("pattern-runs-on", arrangement, roll);

    r.studio.undo();
    CHECK (pattern().lengthBeats() == 4.0);
    CHECK (r.shownNotes() == 0);

    // The song from the report: a clip stretched to 8 bars over a 1 bar pattern.
    r.studio.project().findTrack (r.pianoTrack)->clips.front().lengthBeats = 32.0;
    r.studio.changed();
    r.studio.toggleRecord();
    CHECK (pattern().lengthBeats() == 32.0);
    r.phrase();
    r.phrase();
    r.studio.stop();
    CHECK (pattern().lengthBeats() == 32.0);
    CHECK (r.shownNotes() == 8);
    CHECK (r.track (r.pianoTrack).clips.front().lengthBeats == 32.0);
}

TEST_CASE ("Loop and add is still there: with the option off, and for rack steps", "[app][midirecord][follow]")
{
    Rig r;
    const auto id = r.track (r.pianoTrack).clips.front().patternId;
    r.studio.selectPattern (id);
    const bool withSteps = GENERATE (false, true);
    if (withSteps)
    {
        r.studio.project().toggleStep (id, r.piano, 0);
        r.studio.changed();
    }
    else
        r.studio.setPatternRunsOn (false);
    r.studio.setPatternMode (true);
    r.studio.toggleRecord();
    r.phrase();
    r.phrase();
    r.studio.stop();
    CHECK (r.studio.project().findPattern (id)->lengthBeats() == 4.0);
    CHECK (r.shownNotes() == 8);

    // Cancel leaves the pattern alone and the loop as it was.
    r.studio.setPatternRunsOn (true);
    r.studio.toggleRecord();
    r.phrase();
    r.studio.cancelRecording();
    CHECK_FALSE (r.studio.isPatternRunningOn());
    CHECK (r.shownNotes() == 8);
}
