#pragma once

#include <ms/model/Project.h>
#include <ms/model/Scales.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ms::model
{
    /** Piano roll transforms (ADR-0035). Each works on the notes of `list` whose id is in
        `ids` (all notes when `ids` is empty), leaves the others alone and returns how many
        notes it changed. They do not call changed(): the caller takes the undo step. */
    namespace notes
    {
        /** Moves notes by semitones. Refuses (returns -1, nothing moved) when any would
            leave 0..127, so a chord keeps its shape. */
        int transpose (std::vector<Note>& list, const std::set<Id>& ids, int semitones);

        /** Mirrors the notes in time inside the span they cover: the last note comes first.
            Lengths are kept. */
        int reverse (std::vector<Note>& list, const std::set<Id>& ids);

        /** Each note lasts until the next later start among the chosen notes; notes of a
            chord end together. The last notes keep their length. */
        int legato (std::vector<Note>& list, const std::set<Id>& ids);

        /** Swing on a grid (0.5 = eighths): notes starting on an offbeat of the grid move to
            `amount` of the way through their pair (0.5 straight, 0.6667 triplet feel,
            0.75 hard). Downbeats and the order of notes stay. amount is clamped to 0.5..0.75. */
        int swing (std::vector<Note>& list, const std::set<Id>& ids, double gridBeats, double amount);

        /** Random nudges within the bounds: start by up to +-timingBeats (never before 0),
            velocity by up to +-velocityAmount (kept in 0.01..1). Same seed, same result. */
        int humanize (std::vector<Note>& list, const std::set<Id>& ids, double timingBeats, float velocityAmount, std::uint32_t seed);

        // FL-style piano roll tools (ADR-0068). Behaviour follows the public FL Studio manual's
        // descriptions; the parameters and their names are Music Studio's own. Tools that add
        // notes take `newId` for the new notes' ids (Project::newId).
        using IdSource = std::function<Id()>;

        /** Per-note properties a lane, Scale levels, Randomize or LFO can edit, as 0..1 values. */
        enum class Property { velocity, pan, release, finePitch, modX, modY };
        inline constexpr int propertyCount = 6;
        [[nodiscard]] const char* propertyName (Property) noexcept;   ///< "Velocity", "Pan", "Release", "Fine pitch", "Mod X", "Mod Y"
        [[nodiscard]] float propertyDefault (Property) noexcept;      ///< 0.8 for velocity, 0.5 for the others
        [[nodiscard]] float get (const Note&, Property) noexcept;
        void set (Note&, Property, float value) noexcept;              ///< clamped (velocity to 0.01..1, others 0..1)
        /** The value as people read it: "100" (velocity 0..127), "L 40%", "+35 ct", "64". */
        [[nodiscard]] std::string propertyText (Property, float value);

        /** Notes of the chosen set that start together (within 1/1000 beat), earliest first; each
            chord lists indices into `list`, lowest key first. Single notes are chords of one. */
        [[nodiscard]] std::vector<std::vector<size_t>> chords (const std::vector<Note>& list, const std::set<Id>& ids);

        /** Quick chop and the chopper: cuts every chosen note into pieces whose lengths follow
            `rhythm` (beats, repeated; one value = even pieces). `absolute` cuts on the pattern's
            grid from beat 0 (the rhythm repeats from there), otherwise from each note's own start.
            Pieces shorter than 1/128 beat are not made. Returns how many notes were added. */
        int chop (std::vector<Note>& list, const std::set<Id>& ids, const std::vector<double>& rhythm, bool absolute, const IdSource& newId);

        /** Joins chosen notes of the same key and group that touch or overlap into one note
            (the first keeps its properties). Returns how many notes were joined away. */
        int glue (std::vector<Note>& list, const std::set<Id>& ids);

        /** Flips chosen notes upside down (vertical: the highest becomes the lowest, mirrored
            round the middle of their range) or back to front (horizontal: reverse()). */
        int flip (std::vector<Note>& list, const std::set<Id>& ids, bool vertical);

        /** Moves chosen notes by `steps` grid steps, wrapping round inside the whole bars they
            span: what leaves the end comes back at the start (FL's rotate). */
        int rotate (std::vector<Note>& list, const std::set<Id>& ids, double gridBeats, int steps, double beatsPerBar);

        /** A set of pitches to write in: a tonic and a scale. */
        enum class ScaleKind { major, minor, majorPentatonic, minorPentatonic, blues, harmonicMinor, dorian, chromatic };
        [[nodiscard]] const char* scaleKindName (ScaleKind) noexcept;
        [[nodiscard]] const std::vector<int>& scaleIntervals (ScaleKind);
        inline constexpr int scaleKindCount = 8;

        struct RandomizeSettings
        {
            // Pattern: writes new notes over [fromBeat, toBeat) instead of the chosen notes there.
            bool generate = true;
            int tonic = 0;                         ///< pitch class 0..11
            ScaleKind scale = ScaleKind::major;
            int octave = 4;                        ///< lowest octave (C4 = 60)
            int octaves = 1;                       ///< octave span 1..4
            double lengthBeats = 0.25;             ///< the grid and note length
            double variation = 0.0;                ///< -1 shorter .. 0 none .. 1 longer (lengths vary up to x4)
            double population = 0.5;               ///< 0..1 chance of a note on each grid step
            int stack = 1;                         ///< notes per step 1..4
            bool mergeSame = false;                ///< joins neighbouring notes of the same key
            double fromBeat = 0.0, toBeat = 4.0;
            std::uint32_t seed = 1;
            // Levels: nudges the properties of the chosen (or new) notes.
            bool levels = false;
            float amount[propertyCount] {};        ///< -1..1 per Property, 0 leaves it
            bool bipolar = true;                   ///< values move both ways, not only the wheel's way
            bool resetFirst = false;               ///< start from the default instead of the note's value
            std::uint32_t levelSeed = 1;
        };
        /** FL's randomize: random notes in a scale, and/or random levels. Same seeds, same result.
            Returns how many notes were written or changed. */
        int randomize (std::vector<Note>& list, const std::set<Id>& ids, const RandomizeSettings&, const IdSource& newId);

        struct ArpSettings
        {
            enum class Direction { up, down, upDown, downUp, random, asPlayed };
            Direction direction = Direction::up;
            double stepBeats = 0.25;               ///< one arpeggio note per step
            int octaves = 1;                       ///< range 1..4
            double gate = 0.9;                     ///< 0.05..1 of the step each note sounds
            bool untilChordEnds = true;            ///< true: runs while any note of the chord holds; false: until the first ends
            std::uint32_t seed = 1;                ///< for random
        };
        /** Turns each chord of the chosen notes (two or more notes that start together, or one note
            when octaves > 1) into an arpeggio over the chord's length. Returns notes written. */
        int arpeggiate (std::vector<Note>& list, const std::set<Id>& ids, const ArpSettings&, const IdSource& newId);

        struct StrumSettings
        {
            double timeBeats = 0.0625;             ///< spread of a chord's starts; negative strums down (high note first)
            double tension = 0.0;                  ///< -1..1: positive speeds the strum up as it goes, negative slows it
            float velocityStep = 0.0f;             ///< -1..1: positive lowers each later note's velocity, negative raises it
            double velocityTension = 0.0;
            bool preserveEnd = false;              ///< keep the original ends (later notes get shorter)
            double endBeats = 0.0;                 ///< also shifts the ends by up to this (negative earlier)
            double endTension = 0.0;
            bool alternate = false;                ///< every other chord strums the other way
        };
        /** Offsets the notes of each chord (two or more starting together) in time and velocity like
            a strummed guitar. Returns notes moved. */
        int strum (std::vector<Note>& list, const std::set<Id>& ids, const StrumSettings&);

        struct FlamSettings
        {
            double timeBeats = 1.0 / 32.0;         ///< how far before the note the grace hit is
            float velocity = 0.6f;                 ///< of the note's own velocity
            bool before = true;                    ///< grace note before the beat (false: on it, the note moves later)
        };
        /** Adds a quick extra hit before each chosen note. Returns notes added. */
        int flam (std::vector<Note>& list, const std::set<Id>& ids, const FlamSettings&, const IdSource& newId);

        struct LimitSettings
        {
            int low = 48, high = 72;               ///< the key range kept, inclusive
            bool wrap = false;                     ///< false: notes outside move by octaves to the nearest fit; true: to the lowest octave in range
            std::optional<scale::SongKey> key;     ///< also moves notes into this key
            int snapDirection = 0;                 ///< for notes a semitone off the key: 0 down, 1 up, 2 alternate
        };
        /** Keeps the chosen notes within a key range (and a key). Returns notes moved. */
        int limit (std::vector<Note>& list, const std::set<Id>& ids, const LimitSettings&);

        struct LevelSettings
        {
            Property property = Property::velocity;
            float multiply = 1.0f;                 ///< 0..2
            float offset = 0.0f;                   ///< -1..1
            float tension = 0.0f;                  ///< -1..1: bends the curve (positive lifts quiet values)
            bool invert = false;                   ///< mirrors the values first (loud becomes soft)
        };
        /** Scale levels: multiplies, offsets, curves or inverts one property of the chosen notes. */
        int scaleLevels (std::vector<Note>& list, const std::set<Id>& ids, const LevelSettings&);

        struct LfoSettings
        {
            enum class Shape { sine, triangle, square, saw };
            Shape shape = Shape::sine;
            float value = 0.5f, range = 0.5f;      ///< centre and full swing at the start (0..1)
            double periodBeats = 1.0;              ///< one cycle, at the start
            bool toEnd = false;                    ///< glide to the end values over the range
            float endValue = 0.5f, endRange = 0.5f;
            double endPeriodBeats = 1.0;
            float phase = 0.0f;                    ///< 0..1 of a cycle
            double fromBeat = 0.0, toBeat = 4.0;
        };
        /** The LFO's value at a beat inside its range (0..1). */
        [[nodiscard]] float lfoValue (const LfoSettings&, double beat) noexcept;
        /** Controller points of the LFO every `stepBeats` over its range. */
        [[nodiscard]] std::vector<ControlPoint> lfoPoints (const LfoSettings&, double stepBeats);
        /** Sets one property of each chosen note in the range from the LFO at the note's start. */
        int lfoNotes (std::vector<Note>& list, const std::set<Id>& ids, Property, const LfoSettings&);

        /** A chord shape for the stamp tool: semitones above its root. */
        struct ChordShape
        {
            const char* name;
            std::vector<int> intervals;
        };
        /** Major, minor, 5, sus2, sus4, dim, aug, 6, m6, 7, maj7, m7, m7b5, dim7, add9, 9, maj9, m9, 11, 13. */
        [[nodiscard]] const std::vector<ChordShape>& chordShapes();
        /** The keys of a shape placed at a clicked key: as its root, or (topDown) as its top note. */
        [[nodiscard]] std::vector<int> stampKeys (const ChordShape&, int clickedKey, bool topDown);

        /** A chord progression as scale degrees 0..6 of the song key ("I V vi IV" is 0 4 5 3). */
        struct Progression
        {
            const char* name;
            std::vector<int> degrees;
        };
        [[nodiscard]] const std::vector<Progression>& progressions();

        struct ProgressionSettings
        {
            std::vector<int> degrees { 0, 4, 5, 3 };
            double fromBeat = 0.0;
            double chordBeats = 4.0;               ///< each chord's length
            int notes = 3;                         ///< 3 triads, 4 sevenths, 5 ninths
            int nearKey = 60;                      ///< the first chord's root sits near this key
            bool voiceLead = true;                 ///< later chords take the inversion nearest the one before
            bool bass = false;                     ///< adds each chord's root an octave below
            float velocity = 0.8f;
        };
        /** The chords of a progression in a key, written from fromBeat (notes, not added to a list). */
        [[nodiscard]] std::vector<Note> progression (scale::SongKey, const ProgressionSettings&, const IdSource& newId);

        struct RiffSettings
        {
            std::vector<int> degrees { 0, 4, 5, 3 };   ///< the chords the riff follows
            double fromBeat = 0.0;
            double chordBeats = 4.0;
            double stepBeats = 0.25;
            double density = 0.6;                  ///< 0..1 chance of a note on a step
            int octave = 5;                        ///< the riff sits from this octave's tonic up
            double chordToneBias = 0.7;            ///< chance a strong step lands on a chord tone
            std::uint32_t seed = 1;
        };
        /** A melodic riff in the key over a progression: chord tones on strong steps, mostly
            stepwise motion in between. Same seed, same riff. */
        [[nodiscard]] std::vector<Note> riff (scale::SongKey, const RiffSettings&, const IdSource& newId);
    }
}
