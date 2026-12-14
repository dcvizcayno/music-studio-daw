#pragma once

#include <ms/model/Project.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/** The song key as music theory (ADR-0060): the major and natural minor scales, which piano
    keys belong to a key, snapping a pitch into the key, moving notes by scale steps, moving
    notes from one key to another and the seven chords each key is built from. The key is
    the Key field of the song info (ADR-0058), written the way songKeys() lists it ("C",
    "Bb", "C#m", "Ebm"). Pure model code, no JUCE.

    Scales come from their interval patterns, not from a lookup table of note names:
    major is whole, whole, half, whole, whole, whole, half (0 2 4 5 7 9 11 semitones above
    the tonic) and natural minor is whole, half, whole, whole, half, whole, whole
    (0 2 3 5 7 8 10). */
namespace ms::model::scale
{
    /** The scale of a key. Major and minor (natural minor, Aeolian) come first and keep
        their values; the other eight were added with the key wheel (ADR-0074). */
    enum class Mode
    {
        major = 0,
        minor = 1,
        harmonicMinor = 2,
        melodicMinor = 3,      ///< the ascending (jazz) melodic minor
        dorian = 4,
        phrygian = 5,
        lydian = 6,
        mixolydian = 7,
        locrian = 8,
        phrygianDominant = 9   ///< the fifth mode of harmonic minor
    };
    inline constexpr int modeCount = 10;

    /** "Major", "Minor", "Harmonic minor", "Dorian"... */
    [[nodiscard]] std::string modeName (Mode);
    /** One line on how the mode sounds, for menus and tooltips. */
    [[nodiscard]] std::string modeMood (Mode);
    /** True when the mode's third is minor (minor, harmonic and melodic minor, Dorian,
        Phrygian, Locrian). */
    [[nodiscard]] bool hasMinorThird (Mode) noexcept;

    struct SongKey
    {
        int tonic = 0;           ///< pitch class 0 (C) .. 11 (B)
        Mode mode = Mode::major;

        [[nodiscard]] bool operator== (const SongKey&) const = default;
    };

    /** Semitones above the tonic of the seven scale degrees. */
    [[nodiscard]] const std::array<int, 7>& intervals (Mode) noexcept;

    /** 12-bit pitch-class bitmask (bit 0 = C .. bit 11 = B) for `key`, derived directly from
        `intervals(key->mode)`. Returns 0x0FFF (all 12 pitch classes / Chromatic) when `key` is unset. */
    [[nodiscard]] std::uint16_t pitchClassMask (std::optional<SongKey> key) noexcept;

    /** Reads a key as musicians write it: a letter A to G, an optional # or b (also the
        Unicode sharp and flat signs), and "m" or "min" for minor; "maj", "major" and "minor"
        written out are accepted too. Case is ignored except that "M" alone means major.
        Nothing for an empty or unknown text. */
    [[nodiscard]] std::optional<SongKey> parseSongKey (std::string_view);

    /** The key written as songKeys() lists it, e.g. "Eb", "C#m" or "D Dorian". */
    [[nodiscard]] std::string songKeyText (SongKey);

    /** "C major", "F# minor", "D Dorian", "A harmonic minor". */
    [[nodiscard]] std::string songKeyName (SongKey);

    /** The key signature as a position on the circle of fifths (-6 flats .. 6 sharps). A
        mode of the major scale takes its parent major key's signature (D Dorian has none);
        harmonic and melodic minor take the natural minor's (their raised notes are written as
        accidentals); Phrygian dominant takes the signature of the minor key it comes from. */
    [[nodiscard]] int keySignatureFifths (SongKey) noexcept;

    /** A pitch class (0..11) spelled for the key: flats in flat keys, sharps otherwise. */
    [[nodiscard]] std::string pitchClassName (int pitchClass, SongKey);

    /** True when the MIDI note's pitch class is one of the key's seven. */
    [[nodiscard]] bool inKey (int midiKey, SongKey) noexcept;

    /** True for the key's tonic (any octave). */
    [[nodiscard]] bool isTonic (int midiKey, SongKey) noexcept;

    /** The scale degree 0..6 of a note in the key, or -1 when it is outside the key. */
    [[nodiscard]] int degreeOf (int midiKey, SongKey) noexcept;

    /** The nearest note in the key, kept within 0..127. A note in the key is returned as it
        is. A note outside the key always sits a semitone from two key notes; `preferUp`
        chooses between them (true: the one above, as when dragging upward). */
    [[nodiscard]] int snapToKey (int midiKey, SongKey, bool preferUp = false) noexcept;

    /** Moves a note by whole scale steps (positive up). A note outside the key first moves
        to its neighbour in the key in that direction, which counts as one step. Stays
        within 0..127: a step that would leave the range keeps the note where it is. */
    [[nodiscard]] int stepInKey (int midiKey, SongKey, int steps) noexcept;

    /** Moves a note from one key to another: up or down to the new tonic, whichever is
        nearer (up on a tie), and between major and minor each scale degree goes to the same
        degree of the new scale, so a melody keeps its shape. Notes outside the old key move
        with the tonic only. Kept within 0..127 by octaves. */
    [[nodiscard]] int moveToKey (int midiKey, SongKey from, SongKey to) noexcept;

    /** The chord built on a scale degree (0..6) by stacking the key's own thirds: three notes
        for a triad, four for a seventh chord. `rootMidi` is a note of that degree, or of
        another pitch whose nearest key note below is used. Notes kept within 0..127 by
        octaves, lowest first. */
    [[nodiscard]] std::vector<int> chordOnDegree (int degree, SongKey, int nearMidi, int notes = 3);

    /** The name of that chord in the key, e.g. "Dm", "Bdim", "G7", "Fmaj7", "Bm7b5". */
    [[nodiscard]] std::string chordNameOnDegree (int degree, SongKey, int notes = 3);

    /** The Roman numeral of that chord: upper case for major, lower case for minor,
        "°" for diminished, e.g. "ii", "V7", "vii°". */
    [[nodiscard]] std::string romanNumeral (int degree, SongKey, int notes = 3);

    /** The song's key from its song info, or nothing when the song has no key yet. */
    [[nodiscard]] std::optional<SongKey> songKeyOf (const Project&);

    /** True when an instrument plays pitches (not a drum voice or a drum kit), so its notes
        belong to the key. Plugin instruments count as pitched. */
    [[nodiscard]] bool isPitched (const Project&, Id instrument);

    /** Moves every note of every pitched instrument in every pattern from one key to
        another (moveToKey) and sets the song info key to `to`. Returns how many notes
        changed pitch. Drum notes stay where they are. */
    int moveSongToKey (Project&, SongKey from, SongKey to);
}
