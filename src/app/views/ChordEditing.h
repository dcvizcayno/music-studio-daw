#pragma once

#include "ViewUtils.h"

#include <ms/model/Harmony.h>

/** Chord lane edits shared by the arrangement's chord lane and the Chords tab (ADR-0070).
    Every function that changes the song takes one undo step, rewrites the parts written from
    the chords (unless they were edited by hand) and tells the views. */
namespace ms::app::chords
{
    /** Where a new chord goes: right after the selected chord, else at the playhead rounded
        down to the beat (after the last chord when the playhead is inside one). */
    [[nodiscard]] double insertBeat (Studio&);

    /** The place the Chords tab works at (ADR-0074): the selected chord's start, else
        insertBeat(). */
    [[nodiscard]] double workingBeat (Studio&);
    /** The key in effect at workingBeat(): chords chosen in the tab are written in it. */
    [[nodiscard]] model::scale::SongKey workingKey (Studio&);

    /** What a chord added now would follow (ADR-0073): the chord before insertBeat() (none when
        the lane is empty there or a gap of a bar or more comes first), the one before that, and
        whether a marker closes a section where the new chord would end. */
    struct NextContext
    {
        const model::ChordSymbol* before = nullptr;
        const model::ChordSymbol* twoBefore = nullptr;
        bool endsSection = false;
        double beat = 0.0;
    };
    [[nodiscard]] NextContext nextContext (Studio&);

    /** Adds chords one after another from insertBeat(), each `lengthBeats` long, as one undo
        step, and selects the last. */
    model::Id addChords (Studio&, const std::vector<model::ChordSymbol>&, double lengthBeats);

    /** Lengthens (+1) or shortens (-1) the selected chord by a beat (by halves below a beat),
        never past the next chord. False when nothing changed. */
    bool nudgeLength (Studio&, int direction);
    /** Cycles the selected chord's inversion: automatic, root, 1st, 2nd (3rd with a seventh). */
    bool cycleInversion (Studio&);

    /** Adds a chord at insertBeat() (replacing what it lands on) and selects it. */
    model::Id addChord (Studio&, model::ChordSymbol, double lengthBeats);
    /** Puts a chord at an exact place (double-click on the lane) and selects it. */
    model::Id addChordAt (Studio&, model::ChordSymbol, double beat, double lengthBeats);
    /** Changes what the selected chord is (keeps its place and length). False with no selection. */
    bool replaceSelected (Studio&, model::ChordSymbol);
    /** Edits the selected chord in place. False with no selection. */
    bool editSelected (Studio&, const std::function<void (model::ChordSymbol&)>&);
    bool removeSelected (Studio&);
    bool moveChord (Studio&, model::Id, double beat, double lengthBeats, bool takeUndoStep);
    bool split (Studio&, model::Id, double beat);
    /** Copies the chord to right after itself. */
    model::Id duplicate (Studio&, model::Id);
    /** Shows or hides the chord lane (saved with the song, not an undo step). */
    void setLaneShown (Studio&, bool);

    /** Rewrites the chord parts and calls changed(). Call after editing project().chords. */
    void finishEdit (Studio&);

    /** The instrument chords are heard on: the first chord part's instrument, else the selected
        instrument when it plays pitches, else the first pitched instrument in the rack. */
    [[nodiscard]] model::Id auditionInstrument (Studio&);
    /** Plays a chord for a moment on auditionInstrument() (nothing when there is none). */
    void audition (Studio&, const model::ChordSymbol&);

    /** Asks for an instrument (the rack's instruments or a new one) and writes a part on it.
        One undo step. */
    void makePart (Studio&, juce::Component* menuTarget, model::harmony::PartStyle);

    /** Length of a new chord in beats, chosen in the Chords tab; 0 means one bar. */
    [[nodiscard]] double& newChordBeats() noexcept;
    [[nodiscard]] double newChordLength (const Studio&);

    /** The chord keys shared by the lane and the Chords tab: 1 to 7 add the degree's chord,
        Shift adds its seventh, Alt the chord borrowed from the parallel scale; [ and ] shorten
        and lengthen the selected chord, I cycles its inversion; Delete and Backspace remove the
        selected chord; Enter plays it; Esc clears the selection. True
        when the key was one of these. */
    bool handleKey (Studio&, const juce::KeyPress&);

    /** Draws a chord as a block in its degree colour: the numeral in the display face (figure
        raised and smaller), the name under it, stripes when the chord leaves the key, and an
        accent ring when selected. Used by the lane and the Chords tab's pads. */
    void paintChord (juce::Graphics&, juce::Rectangle<float>, const model::ChordSymbol&, model::scale::SongKey,
                     bool selected, float numeralHeight);

    /** The chord's numeral and name for screens: e.g. "V7/vi" and "E7". */
    [[nodiscard]] juce::String numeralText (const model::ChordSymbol&, model::scale::SongKey);
}
