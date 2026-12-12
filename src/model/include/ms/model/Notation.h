#pragma once

#include <ms/model/Project.h>

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

/** Sheet music from piano-roll notes (ADR-0024): key detection, pitch spelling, and a
    one-voice-per-staff layout of notes, chords, rests and ties on a grand staff. Pure
    model code, so it is tested without a UI; the score view only draws what this returns. */
namespace ms::model::notation
{
    /** A key signature as a position on the circle of fifths: -7 (seven flats) .. 7 (seven sharps). */
    struct Key
    {
        int fifths = 0;
        bool minor = false;

        [[nodiscard]] bool operator== (const Key&) const = default;
    };

    /** The key name, e.g. "E minor" or "B flat major". */
    [[nodiscard]] std::string keyName (Key);

    /** The most likely key of the notes (Krumhansl-Kessler profiles weighted by duration).
        C major when there are no notes. Keys stay within six sharps or flats. */
    [[nodiscard]] Key detectKey (const std::vector<Note>&);

    /** A written pitch: a letter (0 = C .. 6 = B) in an octave, with an accidental. */
    struct Pitch
    {
        int key = 60;          ///< MIDI note number
        int letter = 0;        ///< 0 C, 1 D, 2 E, 3 F, 4 G, 5 A, 6 B
        int octave = 4;        ///< scientific: middle C is C4
        int accidental = 0;    ///< -2 double flat .. 2 double sharp
        int source = -1;       ///< index of the note it came from in layout()'s input (-1 = none)

        /** Diatonic steps from C0, so one staff position per step. */
        [[nodiscard]] int diatonic() const noexcept { return octave * 7 + letter; }
    };

    /** Spells a MIDI key in a key: scale notes as the key writes them, other notes as sharps
        in sharp keys (and C major) and as flats in flat keys. `preference` overrides that
        for notes outside the key: 1 = sharp, -1 = flat. */
    [[nodiscard]] Pitch spell (int midiKey, Key, int preference = 0);

    /** Sheet-music articulations, as bits of Note::articulations (ADR-0038). */
    enum Articulation : std::uint8_t
    {
        staccato = 1, tenuto = 2, accent = 4, marcato = 8, fermata = 16, staccatissimo = 32
    };
    static constexpr std::array<Articulation, 6> allArticulations { staccato, tenuto, accent, marcato, fermata, staccatissimo };
    [[nodiscard]] const char* articulationName (Articulation) noexcept;

    /** Accidental edits on a note as it is written in `key`: sharp raises it a semitone and
        writes it with a sharp, flat lowers it and writes a flat, natural moves it to its
        letter without an accidental. False when the result would leave the MIDI range. */
    enum class AccidentalEdit { sharp, flat, natural };
    bool applyAccidental (Note&, AccidentalEdit, Key, bool preferFlats = false);

    /** The accidental the key signature gives a letter (-1, 0 or 1). */
    [[nodiscard]] int signatureAccidental (Key, int letter) noexcept;

    enum class Staff { treble = 0, bass = 1 };

    /** Staff position: 0 is the bottom line, 1 the space above it, and so on (8 is the top line). */
    [[nodiscard]] int staffPosition (const Pitch&, Staff) noexcept;

    /** One note, chord or rest on a staff. Lengths are in sixteenths of a quarter-note beat
        (a quarter note is 4): 1, 2, 3, 4, 6, 8, 12 or 16. Longer notes are split into tied parts. */
    struct Event
    {
        int bar = 0;                  ///< 0-based
        int position = 0;             ///< in sixteenths from the bar start
        int sixteenths = 4;
        bool rest = false;
        std::vector<Pitch> pitches;   ///< low to high (empty for a rest)
        std::vector<int> shownAccidental;   ///< per pitch: the accidental to print, or 99 for none
        bool tiedToNext = false;      ///< every pitch continues into the next event
        std::uint8_t articulations = 0;   ///< marks of the notes that start here (none on tied continuations)

        [[nodiscard]] bool dotted() const noexcept { return sixteenths == 3 || sixteenths == 6 || sixteenths == 12; }
        /** The undotted value: 1, 2, 4, 8 or 16 sixteenths. */
        [[nodiscard]] int baseValue() const noexcept { return dotted() ? sixteenths * 2 / 3 : sixteenths; }
    };

    static constexpr int noAccidental = 99;

    /** Every piano-roll note an instrument plays in the arrangement, at song positions
        (pattern clips repeat and trim their pattern as playback does), sorted by start. */
    struct NoteOrigin
    {
        Id pattern = invalidId;
        size_t index = 0;   ///< in the pattern's note list for the instrument
    };
    [[nodiscard]] std::vector<Note> arrangedNotes (const Project&, Id instrument, std::vector<NoteOrigin>* origins = nullptr);

    struct Options
    {
        Key key {};
        bool autoKey = true;   ///< detect the key from the notes (overrides `key`)
        int splitKey = 60;     ///< notes at or above go to the treble staff (when no hand list)
        bool preferFlats = false;   ///< notes outside the key are written as flats (unless a note says otherwise)
        /** Optional: one entry per note, true = right hand (treble). Overrides splitKey. */
        std::vector<bool> rightHand;
        /** Key changes as (0-based bar, key), sorted by bar, all after bar 0 (ADR-0074). Notes
            from that bar on are spelled in the new key. Ignored with autoKey. */
        std::vector<std::pair<int, Key>> keyChanges;
    };

    struct Score
    {
        Key key {};
        int timeSigNumerator = 4;
        int timeSigDenominator = 4;
        int bars = 1;
        int sixteenthsPerBar = 16;
        std::array<std::vector<Event>, 2> staves;   ///< [treble, bass], in time order, filling every bar
        std::vector<std::pair<int, Key>> keyChanges;   ///< (bar, key), sorted, after bar 0 (ADR-0074)
        std::map<int, std::string> keyLabels;          ///< optional names printed at key changes (e.g. "D Dorian")

        /** The key signature in effect in a bar. */
        [[nodiscard]] Key keyAtBar (int bar) const noexcept
        {
            auto k = key;
            for (const auto& [b, change] : keyChanges)
            {
                if (b > bar) break;
                k = change;
            }
            return k;
        }
        /** True when a key change starts at this bar. */
        [[nodiscard]] bool keyChangesAt (int bar) const noexcept
        {
            for (const auto& [b, change] : keyChanges)
                if (b == bar) return true;
            return false;
        }
    };

    /** Lays the notes out on a grand staff over `lengthBeats` (at least one bar). Starts and
        ends snap to sixteenths; a note cut by a later one on the same staff ends there (one
        voice per staff); gaps become rests. */
    [[nodiscard]] Score layout (const std::vector<Note>&, int timeSigNumerator, int timeSigDenominator,
                                double lengthBeats, const Options& = {});
}
