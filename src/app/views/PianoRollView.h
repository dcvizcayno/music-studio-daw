#pragma once

#include "ViewUtils.h"

#include <ms/model/NoteTools.h>
#include <ms/model/Scales.h>

#include <functional>
#include <map>
#include <optional>
#include <set>

namespace ms::app
{
    /** Note editor for one instrument in the selected pattern, with a lane below for note
        velocity or a MIDI controller (mod wheel, pitch bend, sustain, any CC), and ghost notes
        from the pattern's other instruments.

        Mouse: click to add, drag to move, drag the right edge to resize, right-drag to
        delete, right-click for the note menu (add, paste, transforms, other instruments),
        Ctrl-drag to select an area, Shift-click to add to the selection, double-click a note
        for its properties, double-right-click a ghost note to edit its instrument, Alt held
        places and moves notes freely (no time or scale snap), Alt+wheel on a note changes the
        lane's property (Ctrl+Alt+wheel finely). Keys: Delete,
        Ctrl+A, Ctrl+C/X/V, Ctrl+D (duplicate), Up/Down (semitone), Shift+Up/Down (octave).
        Musical typing plays the selected instrument from the letter keys (A is C, W is C#,
        Z and X change octave); step record writes each played note (or chord) at the step
        cursor and moves it on by the snap (ADR-0035).

        Song key (ADR-0060): with a key in the song info, the rows of the key's scale are
        lit, its tonic is marked, notes outside the key carry a marker, and scale snap
        (on by default) keeps new, dragged and arrow-moved notes in the key. Alt held while
        adding or dragging places a chromatic note; the Scale button turns snap off. The
        note menu adds the key's chords. Drum kits and drum voices ignore the key.

        Note controls (ADR-0230): a panel beside the keys with sliders for the velocity, time and
        length of the selected notes, or of all notes. It folds to a slim rail. */
    class PianoRollView final : public juce::Component,
                                private Studio::Listener,
                                private juce::ScrollBar::Listener,
                                private juce::Timer
    {
    public:
        explicit PianoRollView (Studio&);
        ~PianoRollView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { patternLabel.setColour (juce::Label::textColourId, ui::colour::textDim); }
        void showInstrument (model::Id);
        /** Shows velocity (-1) or a controller lane (CC number, or model::pitchBendLane) under the notes. */
        void showLane (int laneNumber);
        /** Typing keyboard to piano on or off (FL's Ctrl+T); puts the keys on the note grid. */
        void toggleTyping() { setTyping (! studio.typingKeyboard()); }
        /** FL's step edit (Ctrl+E): played notes go in at the red cursor, one step at a time. */
        void toggleStepRecord() { setStepRecord (! stepRecord); }

        /** Mouse tools (ADR-0064, FL keys P B D T C E Z): draw adds and edits notes, paint adds
            a note on every snap step you drag over, delete erases, mute silences notes without
            removing them, slice cuts notes along a line, select drags a selection box, zoom
            zooms in (right-click zooms out). */
        enum class Tool { draw, paint, erase, mute, slice, select, zoom, stamp };
        void setTool (Tool);
        [[nodiscard]] Tool currentTool() const noexcept { return tool; }

        /** Runs a piano roll tool by its key action (ADR-0068): the quick ones at once, the
            others open their panel with a live preview. False when the action is not a tool. */
        bool runTool (keys::Action);

        /** Opens the Note controls beside the keys, or folds them to a rail (ADR-0230). */
        void showNoteControls (bool open);
        [[nodiscard]] bool noteControlsOpen() const noexcept { return noteControlsWanted; }
        std::function<void (bool open)> onNoteControlsShown;   ///< the user opened or folded them

        /** For screenshots: opens a tool's panel next to the Tools button. */
        /** Screenshots only: while set, tool and note panels are handed to this hook (with the
            area they would point at, in top-level coordinates) instead of opening, then closed. */
        std::function<void (juce::Component& panel, juce::Rectangle<int> anchor)> panelHook;
        void openToolPanelForSnapshot (keys::Action action) { openToolPanel (action); }
        void openNotePropertiesForSnapshot (model::Id note) { showNoteProperties (note); }

    private:
        class Keyboard;
        class Grid;
        class VelocityLane;
        class NoteControls;
        friend class NoteToolPanel;
        friend class NotePropertiesPanel;

        void projectChanged() override;
        void selectionChanged() override;
        void scrollBarMoved (juce::ScrollBar*, double) override;
        void timerCallback() override;
        void updateScrollBars();
        /** Width of the Note controls: open, folded to a rail, or folded because the dock is narrow. */
        [[nodiscard]] int noteControlsWidth() const noexcept;
        void refreshHeader();
        void centreOnNotes();
        void zoomBy (double factor, double anchorBeat);
        /** Quantizes the selected notes (or all) to the snap grid (a 16th when snap is off). */
        void quantize (float strength, bool lengths);
        void showQuantizeMenu();
        /** Quantize, swing and transform items, shared by the Quantize button and the note menu. */
        void addEditItems (juce::PopupMenu&);
        void performEdit (int itemId);
        void showNoteMenu (juce::Point<int> gridPosition, double beat, int key, model::Id noteUnderMouse);
        [[nodiscard]] juce::PopupMenu articulationMenu (const model::articulation::Map&);
        void applyArticulation (int menuItem);
        /** Applies a transform to the selected notes (or all), as one undo step. */
        void transform (const juce::String& what, const std::function<int (std::vector<model::Note>&, const std::set<model::Id>&)>& fn);
        void copySelection (bool cut);
        void paste (double atBeat);
        void setTyping (bool on);
        void setStepRecord (bool on);
        void pollStepRecord();
        /** Follows a recording: the button, the notes as they are played, the view (ADR-0219). */
        void followRecording();
        /** Song beat of the grid's beat 0 while recording. */
        [[nodiscard]] double recordingOrigin() const;
        [[nodiscard]] double stepBeats() const;
        void extendPatternToFit (double endBeat);
        void refreshLaneBox();
        void showScaleMenu();
        /** The song key when it applies to the selected instrument (a pitched one), else nothing. */
        [[nodiscard]] std::optional<model::scale::SongKey> activeKey() const;
        /** A key the user points at, kept in the scale when scale snap is on (and not bypassed). */
        /** The key a placed note snaps to (ADR-0060). With chord snap on and a beat given (pattern
            time), the nearest tone of the chord sounding there instead (ADR-0074). */
        [[nodiscard]] int keyInScale (int key, bool preferUp, bool bypass, double atBeat = -1.0) const;
        /** Song beat where pattern beat 0 lies: from the pattern's earliest clip, or nothing
            when the pattern is not in the arrangement (ADR-0074). */
        [[nodiscard]] std::optional<double> patternSongStart() const;
        /** The chord on the chord lane sounding at a pattern beat, with its key, or nullptr. */
        struct VisibleChord { model::ChordSymbol chord; model::scale::SongKey key; float x0, x1; };
        /** Chords of the lane that fall in the grid's view, in grid x (ADR-0074). */
        [[nodiscard]] std::vector<VisibleChord> visibleChords (int width) const;
        static constexpr int chordStripHeight = 18;
        [[nodiscard]] const model::ChordSymbol* chordAtPatternBeat (double beat, model::scale::SongKey* keyOut = nullptr) const;
        void addChord (double startBeat, int nearKey, int degree, int notes);

        // Piano roll tools (ADR-0068, PianoRollTools.cpp)
        void showToolsMenu();
        void showMidiMenu();
        void showColourMenu();
        void openToolPanel (keys::Action);
        void showNoteProperties (model::Id note);
        void exportMidi();
        void exportPatternMidi();
        void importMidiFromChooser();
        void openMidiImportDialog (const juce::File& file, double anchorBeat);
        void applyColourToSelection();
        void selectByColour();
        void cycleLane (int direction);
        void stampAt (double beat, int key);
        void refreshColourButton();
        void repaintNotes();
        void presentPanel (std::unique_ptr<juce::Component> panel, juce::Rectangle<int> anchor);
        juce::Component* gridComponent() const noexcept;
        /** A new note drawn now: the current note colour, slide and portamento switches applied. */
        [[nodiscard]] model::Note newNote (double start, double length, int key, float velocity = 0.8f) const;
        /** The span tools work on: the whole bars of the selected notes, or the whole pattern. */
        [[nodiscard]] std::pair<double, double> toolRange() const;
        /** The note property the lane edits, or nothing for a controller lane. */
        [[nodiscard]] std::optional<model::notes::Property> laneProperty() const;
        /** The grid step for tools: the snap, or a 16th when snap is off. */
        [[nodiscard]] double toolGrid() const;

        [[nodiscard]] model::Pattern* pattern() const;
        /** Beats in a bar of the pattern's meter (its own or the song's, ADR-0075). */
        [[nodiscard]] double barBeats() const;
        [[nodiscard]] std::vector<model::Note>* notes() const;  ///< of the selected instrument, or nullptr
        [[nodiscard]] double beatToX (double beat) const noexcept { return (beat - viewStart) * pxPerBeat; }
        [[nodiscard]] double xToBeat (double x) const noexcept { return viewStart + x / pxPerBeat; }
        [[nodiscard]] int keyToY (int key) const noexcept { return (127 - key) * rowHeight - scrollY; }
        [[nodiscard]] int yToKey (int y) const noexcept { return juce::jlimit (0, 127, 127 - (y + scrollY) / rowHeight); }

        Studio& studio;
        Snap snap = Snap::sixteenth;
        double pxPerBeat = 96.0;
        double viewStart = 0.0;
        int scrollY = 0;
        int rowHeight = 14;
        double lastLength = 0.5;
        std::set<model::Id> selection;
        model::Id shownInstrument = model::invalidId;
        model::Id shownPattern = model::invalidId;

        int lane = -1;   ///< bottom lane: -1 - property for a note property (-1 velocity), else a controller
        std::vector<model::Note> noteClipboard;   ///< starts relative to the first copied note
        double pasteBeat = 0.0;                   ///< where the last click in the grid was (snapped)
        std::set<model::Id> hiddenGhosts;         ///< other instruments whose notes are not drawn
        bool stepRecord = false;
        double stepCursor = 0.0;
        bool scaleSnap = true;                    ///< keep placed notes in the song key (ADR-0060)
        bool chordSnap = false;                   ///< with scaleSnap: the tones of the chord sounding there (ADR-0074)
        bool chordStrip = true;                   ///< show the chord lane's chords over the grid (ADR-0074)
        Tool tool = Tool::draw;
        juce::ComboBox toolBox;
        bool scaleRows = true;                    ///< light the key's rows
        juce::ComboBox snapBox, instrumentBox, laneBox;
        ui::IconButton scaleButton { "Scale", ui::icons::magnet() };
        ui::IconButton quantizeButton { "Quantize", ui::icons::quantize() };
        ui::IconButton typingButton { "Musical typing", ui::icons::keys() };
        ui::IconButton recordButton { "Record keyboard", ui::icons::record(), ui::colour::record };
        ui::IconButton stepButton { "Step record", ui::icons::record(), ui::colour::record };
        ui::IconButton toolsButton { "Tools", ui::icons::noteTools() };
        ui::IconButton midiButton { "MIDI", ui::icons::keys() };
        ui::IconButton colourButton { "Note colour", ui::icons::noteColour() };
        int noteGroup = 0;                        ///< colour of new notes (0..15)
        bool drawSlides = false, drawPorta = false;   ///< new notes are slide or portamento notes
        int stampShape = 0;                       ///< index into notes::chordShapes(); -1 key triad, -2 key seventh
        bool stampTopDown = false, stampOnce = false;
        std::unique_ptr<juce::FileChooser> midiChooser;
        juce::Label patternLabel;
        std::unique_ptr<Keyboard> keyboard;
        std::unique_ptr<Grid> grid;
        std::unique_ptr<VelocityLane> velocity;
        std::unique_ptr<NoteControls> noteControls;
        bool noteControlsWanted = true;
        bool secondRow = false;   ///< Note controls folded and no room in the header: a second row takes the rest (ADR-0230)
        juce::ScrollBar hScroll { false }, vScroll { true };
        double lastPlayheadX = -1.0;
        bool updatingHeader = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PianoRollView)
    };
}
