#pragma once

#include <ms/model/Project.h>
#include <ms/model/Scales.h>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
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

    /** How the chord's notes are spread (ADR-0073). Open and drop 2 start from the close
        voicing in the chosen inversion: open raises its second note (and fourth, with five or
        more notes) an octave, drop 2 lowers the second note from the top an octave. */
    enum class Spread
    {
        close = 0,
        open = 1,
        drop2 = 2
    };
    inline constexpr int spreadCount = 3;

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
        position). The chord's spread (close, open, drop 2) applies to every inversion and is
        part of what the automatic choice compares. A slash bass is added below the chord. Notes are within 0..127, lowest first. */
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

    // ----- Key changes (ADR-0074) ---------------------------------------------------------

    /** The key in effect at a beat: the last key change at or before it, else laneKey(). */
    [[nodiscard]] scale::SongKey keyAt (const Project&, double beat);
    /** The key change exactly at a beat (within 1/1000 beat), or nullptr. */
    [[nodiscard]] const KeyChange* keyChangeAt (const Project&, double beat);
    /** Where the stretch of song that is in the key at `beat` ends: the next key change after
        it, or +infinity. */
    [[nodiscard]] double keyRangeEnd (const Project&, double beat);

    /** What happens to the chords after a key change. */
    enum class KeepMode
    {
        shape,   ///< the chords keep their numbers, so their notes move with the key
        sound    ///< the chords keep their notes; their numbers are written again in the new key
    };

    /** Sets the key from a beat on, until the next key change. At beat 0 (or before) it changes
        the song info key; elsewhere it adds a key change or changes the one already there. A
        change to the key that is already in effect there removes the change instead. With
        KeepMode::sound the chords in that stretch are rewritten so they still sound the same.
        False when nothing changed (or the song has maxKeyChanges). Does not call changed(). */
    bool setKeyFrom (Project&, double beat, scale::SongKey, KeepMode);
    /** Removes a key change: its stretch then follows the key before it (KeepMode as above). */
    bool removeKeyChange (Project&, Id, KeepMode);
    /** A chord written in one key, written again so it sounds the same in another (same
        notes, same bass, voicing and inversion kept). */
    [[nodiscard]] ChordSymbol respell (const ChordSymbol&, scale::SongKey from, scale::SongKey to);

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

    // ----- Ideas: what could come next (ADR-0073) -------------------------------------------

    /** Where a chord wants to go: home (tonic), away (predominant) or tension (dominant). Read
        from the root's distance to the tonic, so borrowed chords get the common pop reading
        (bVI away, bVII tension); every secondary dominant is tension. */
    enum class Function
    {
        home = 0,
        away = 1,
        tension = 2
    };
    [[nodiscard]] Function functionOf (const ChordSymbol&, scale::SongKey);
    [[nodiscard]] std::string functionName (Function);

    /** The chord as a key for counting moves between chords: its Roman numeral without figures
        or shape marks ("IV", "bVII", "vii°", "V/vi"). Keys are relative, so songs in different
        keys count together. */
    [[nodiscard]] std::string chordKey (const ChordSymbol&, scale::SongKey);

    /** How often one chord followed another, keyed "from>to" (chordKey values). */
    using PairCounts = std::map<std::string, int>;
    /** Adds the moves of one song's chord lane: each chord followed by the next one when the
        gap between them is shorter than a bar and the two are not the same chord. */
    void countPairs (const Project&, PairCounts&);

    enum class Strength
    {
        strong = 0,   ///< a move that pulls clearly (a fifth down, a resolution, a cadence)
        common = 1,   ///< a natural move inside the key
        colour = 2    ///< a chord from outside the key: borrowed or a secondary dominant
    };
    [[nodiscard]] std::string strengthName (Strength);

    struct Suggestion
    {
        ChordSymbol chord;
        Strength strength = Strength::common;
        std::string reason;    ///< one plain sentence: why this chord works here
        double score = 0.0;
        int yourCount = 0;     ///< how often the move appears in the user's own songs
    };

    /** What the suggestions are for. */
    struct SuggestContext
    {
        const ChordSymbol* before = nullptr;      ///< the chord the new one follows (none: the song's first chord)
        const ChordSymbol* twoBefore = nullptr;   ///< the chord before that
        bool endsSection = false;                 ///< the new chord is the last of a section
        int notes = 3;                            ///< 3 triads, 4 sevenths
        const PairCounts* counts = nullptr;       ///< moves in the user's own songs, or none
    };

    /** Up to `count` chords that could follow, from music theory rules only: the flow of
        functions (home, away, tension, home), root motion (a fifth down strongest, then steps
        and thirds), shared notes, resolutions of secondary dominants, cadences at the end of a
        section, and colour moves (borrowed iv, bVI, bVII, secondary dominants). Moves found in
        the user's own songs rank higher. The list holds the key's own chords first, best first,
        then (when `count` allows) two colour chords. Deterministic. */
    [[nodiscard]] std::vector<Suggestion> suggestNext (scale::SongKey, const SuggestContext&, std::size_t count = 6);

    /** True when a marker sits where a chord at [beat, beat + length) would end, so that chord
        closes a section. */
    [[nodiscard]] bool endsSection (const Project&, double beat, double lengthBeats);

    /** Reads a Roman numeral in the key: "IV", "vi", "bVII", "#iv°", "iiø7", "V7", "Imaj7",
        "V7/vi", "IVsus2", "Iadd9". Upper case is major, lower case minor; a 7 on an upper-case
        numeral is a dominant seventh (write maj7 for a major seventh). Accidentals are counted
        from the key's own scale, as numeral() writes them. Nothing for text that is not one. */
    [[nodiscard]] std::optional<ChordSymbol> parseNumeral (std::string_view, scale::SongKey);

    /** Section tags of a progression. */
    enum ProgressionTag : unsigned
    {
        tagVerse = 1u << 0,
        tagPreChorus = 1u << 1,
        tagChorus = 1u << 2,
        tagBridge = 1u << 3,
        tagTurnaround = 1u << 4
    };

    struct Progression
    {
        std::string name;               ///< named by feel ("Four-chord anthem")
        std::string feel;               ///< one line on what it does
        unsigned tags = 0;              ///< ProgressionTag bits
        std::vector<ChordSymbol> chords;
        bool mine = false;              ///< saved by the user
    };

    /** The built-in progression library for the key's mode (about 30 for major keys, 12 for
        minor keys), written for Music Studio from common practice; nothing comes from any
        outside song database. Chords are triads or sevenths as written. */
    [[nodiscard]] std::vector<Progression> builtinProgressions (scale::SongKey);
    /** The numerals of a progression, space separated ("I V vi IV"). */
    [[nodiscard]] std::string progressionText (const Progression&, scale::SongKey);
    /** How well a progression's first chord follows the context (the suggestion score of that
        chord, higher is better). */
    [[nodiscard]] double progressionFit (const Progression&, scale::SongKey, const SuggestContext&);
}
