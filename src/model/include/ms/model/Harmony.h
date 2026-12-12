#pragma once

#include <ms/model/Project.h>
#include <ms/model/Scales.h>

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/** Chords for songwriting (ADR-0070): the chord lane's chords as music theory. A chord is
    written relative to the song key (a scale degree, optionally borrowed from a parallel
    scale or pointing at another degree as its dominant), so the lane keeps its Roman
    numerals when the key changes. This file turns such a chord into intervals and MIDI
    notes (with smooth voice leading), spells its name ("F#m7b5", "C/E") and numeral
    ("bVII", "V7/vi", "ii65"), reads typed chord names, edits the lane and writes parts from
    it. Pure model code, no JUCE. All theory is derived from interval patterns; nothing comes
    from any outside chord database. */
namespace ms::model::harmony
{
    /** The scale a chord's degree is taken from. Each shares the song key's tonic. */
    enum class Borrow
    {
        none = 0,         ///< the key's own scale
        parallel = 1,     ///< natural minor for a major key, major for a minor key
        dorian = 2,
        phrygian = 3,
        lydian = 4,
        mixolydian = 5
    };
    inline constexpr int borrowCount = 6;

    /** The chord's quality. `scale` stacks thirds of its scale, so I is major and ii minor
        in a major key; the others force a quality whatever the scale says. */
    enum class Quality
    {
        scale = 0,
        major = 1,
        minor = 2,
        dominant = 3,       ///< major triad, minor seventh
        diminished = 4,     ///< diminished triad; with a seventh, the fully diminished seventh
        halfDiminished = 5, ///< diminished triad, minor seventh (m7b5)
        augmented = 6,
        minorMajor = 7      ///< minor triad, major seventh
    };
    inline constexpr int qualityCount = 8;

    /** Extra shape: suspensions, added notes, missing notes and altered notes. */
    enum Shape : std::uint16_t
    {
        sus2 = 1 << 0, sus4 = 1 << 1,
        add9 = 1 << 2, add11 = 1 << 3, add6 = 1 << 4,
        no3 = 1 << 5, no5 = 1 << 6,
        flat5 = 1 << 7, sharp5 = 1 << 8,
        flat9 = 1 << 9, sharp9 = 1 << 10, sharp11 = 1 << 11, flat13 = 1 << 12
    };
    inline constexpr std::uint16_t allShapes = (1 << 13) - 1;

    /** How a part written from the chord lane plays the chords. */
    enum class PartStyle
    {
        block = 0,      ///< every chord held for its length, smoothly voiced around middle C
        bassRoots = 1   ///< the chord's bass note (its root, or the slash bass) in the bass register
    };

    /** The scale's semitones above the tonic for a key and a borrowed scale. */
    [[nodiscard]] std::array<int, 7> scaleOf (scale::SongKey, Borrow);
    /** "C minor", "Dorian" and so on, for a key's borrowed scale (the parallel scale is named
        with the key's tonic, e.g. "C minor" for C major). */
    [[nodiscard]] std::string borrowName (scale::SongKey, Borrow);

    /** The chord's root as a pitch class 0..11. */
    [[nodiscard]] int rootOf (const ChordSymbol&, scale::SongKey);

    /** The chord's notes as semitones above its root, lowest first, unique (0 is the root,
        unless no3 or a suspension removes nothing from it; the root is always there). */
    [[nodiscard]] std::vector<int> intervals (const ChordSymbol&, scale::SongKey);

    /** The chord's pitch classes (root first, then upwards). */
    [[nodiscard]] std::vector<int> pitchClasses (const ChordSymbol&, scale::SongKey);

    /** The notes the chord plays. Its root position sits with the root at or just below
        `nearKey` (within an octave). An inversion 1..3 moves that many lowest notes up an
        octave; inversion -1 (automatic) picks, when `previous` holds the notes of the chord
        before, the inversion and octave that move the voices least (and otherwise plays root
        position). A slash bass is added below the chord. Notes are within 0..127, lowest first. */
    [[nodiscard]] std::vector<int> voice (const ChordSymbol&, scale::SongKey, int nearKey = 60,
                                          const std::vector<int>* previous = nullptr);

    /** The chord's name spelled for the key: "C", "Dm7", "Bbmaj9", "F#m7b5", "G7sus4", "C/E".
        Accidentals are written as ASCII b and #. */
    [[nodiscard]] std::string chordName (const ChordSymbol&, scale::SongKey);

    /** The Roman numeral in parts, so a view can draw the figure smaller. */
    struct Numeral
    {
        std::string base;     ///< "bVII", "ii", "vii°", "V", "iiø"; for a secondary chord the "V" part
        std::string figure;   ///< "7", "65", "43", "42", "6", "64", "9"... (empty for a root-position triad)
        std::string extra;    ///< "sus4", "add9" and other shape marks
        std::string target;   ///< "/vi" for a secondary dominant, else empty

        [[nodiscard]] std::string text() const { return base + figure + (extra.empty() ? "" : " " + extra) + target; }
    };
    [[nodiscard]] Numeral numeral (const ChordSymbol&, scale::SongKey);

    /** True when every note of the chord is in the key's own scale. */
    [[nodiscard]] bool inKey (const ChordSymbol&, scale::SongKey);

    /** The colour of a scale degree's chords (0..6), shared by every look like the track
        palette. Our own palette; each colour keeps 4.5:1 against near-black text. */
    [[nodiscard]] std::uint32_t degreeColour (int degree) noexcept;
    /** The colour of a chord: the colour of the degree it is built on (for a secondary
        dominant, the colour of the degree it points to). */
    [[nodiscard]] std::uint32_t chordColour (const ChordSymbol&) noexcept;

    /** A diatonic chord of the key on a degree (0..6) with `notes` notes (3 to 7). */
    [[nodiscard]] ChordSymbol diatonic (int degree, int notes = 3);
    /** A chord of a borrowed scale on a degree. */
    [[nodiscard]] ChordSymbol borrowed (int degree, Borrow, int notes = 3);

    /** Reads a typed chord name ("Cm7/G", "F#m7b5", "Bbadd9", "G7sus4", "Eø", "C+", "C5",
        "D7#9") and writes it relative to the key: a key chord when it is one, else a borrowed
        chord, a secondary dominant, or a chord on a lowered or raised degree. Unicode ♭ ♯ ° ø
        are accepted. Nothing for text that is not a chord. */
    [[nodiscard]] std::optional<ChordSymbol> parseChord (std::string_view, scale::SongKey);

    // ----- The chord lane -----------------------------------------------------------------

    /** The song key the chord lane uses: the song info key, or C major when it has none. */
    [[nodiscard]] scale::SongKey laneKey (const Project&);

    /** Puts a chord on the lane at [beat, beat + length): chords it overlaps are trimmed or
        removed (a chord it lands inside is split around it). The length is at least 1/16 of a
        beat. Returns the new chord's id, or invalidId when the lane is full or the values are
        not finite. Does not call changed(). */
    Id placeChord (Project&, ChordSymbol, double beat, double lengthBeats);
    /** Adds a chord right after the last one on the lane (at beat 0 on an empty lane). */
    Id appendChord (Project&, ChordSymbol, double lengthBeats);
    [[nodiscard]] ChordSymbol* findChord (Project&, Id);
    [[nodiscard]] const ChordSymbol* findChord (const Project&, Id);
    /** The chord sounding at a beat, or nullptr. */
    [[nodiscard]] const ChordSymbol* chordAt (const Project&, double beat);
    /** The chord that ends at or before `beat` closest to it (the chord before a gap or a
        chord), or nullptr. */
    [[nodiscard]] const ChordSymbol* chordBefore (const Project&, double beat);
    bool removeChord (Project&, Id);
    /** Moves or resizes a chord (it then replaces what it lands on, like placeChord). */
    bool setChordTime (Project&, Id, double beat, double lengthBeats);
    /** Splits a chord at a beat inside it. Returns the right half, or invalidId. */
    Id splitChord (Project&, Id, double beat);
    /** The beat where the lane ends (end of the last chord, 0 when empty). */
    [[nodiscard]] double laneEnd (const Project&);

    // ----- Parts written from the chords --------------------------------------------------

    /** The notes of a part for the whole lane (beats are song beats from 0), smoothly voiced. */
    [[nodiscard]] std::vector<Note> partNotes (const Project&, PartStyle, const std::function<Id()>& newId);

    /** A fingerprint of a list of notes (time, length, key, velocity), order independent. */
    [[nodiscard]] std::uint64_t notesSignature (const std::vector<Note>&);

    /** Writes a part for an instrument: the first time, an instrument track (ADR-0062) whose
        pattern starts at bar 1 and holds the part; after that the same pattern is rewritten.
        The pattern is as long as the lane (rounded up to a bar). Returns the pattern, or
        invalidId when the instrument is missing or the lane is empty. Does not call changed(). */
    Id writePart (Project&, Id instrument, PartStyle);

    /** What updateParts() did. */
    struct PartUpdate
    {
        int rewritten = 0;
        std::vector<Id> editedByHand;   ///< patterns left alone because their notes were edited
    };
    /** Rewrites every part whose notes nobody edited since they were written, after a chord
        lane change. Parts whose pattern or instrument is gone are forgotten. With `force`,
        edited parts are rewritten too. Does not call changed(). */
    PartUpdate updateParts (Project&, bool force = false);
}
