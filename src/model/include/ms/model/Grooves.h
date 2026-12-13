#pragma once

#include "Project.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

/** The groove library (ADR-0096): 28 drum grooves in five families, each with an A and a B
    variation and a fill, written as our own step patterns. Putting one in a pattern is an ordinary
    edit (instruments and rack steps), one undo step in the app. */
namespace ms::model::grooves
{
    /** The sounds a groove plays. Each maps to a built-in drum in a style, or to one of the user's
        samples. */
    enum class Voice
    {
        kick, snare, crossStick, clap, closedHat, openHat, pedalHat, ride, crash,
        highTom, lowTom, cowbell, clave, shaker, conga
    };
    [[nodiscard]] const std::vector<Voice>& allVoices();
    [[nodiscard]] const char* voiceName (Voice) noexcept;   ///< "Cross-stick"

    /** One row: a voice and its steps. 'X' accent, 'x' hit, 'o' ghost, '.' rest; spaces are ignored. */
    struct Row
    {
        Voice voice;
        const char* steps;
    };

    struct Groove
    {
        const char* id;
        const char* name;
        const char* family;
        int numerator, denominator;   ///< 4/4, 12/8 (shuffles), 9/8 (jazz waltz), 6/8
        int bpmLow, bpmHigh;          ///< typical tempo, in the song's beats (quarter notes)
        const char* description;
        std::vector<Row> a;           ///< the main groove
        std::vector<Row> b;           ///< changes from A: a row here replaces A's row, "" removes it
        std::vector<Row> fill;        ///< changes from A, the same way
    };

    [[nodiscard]] const std::vector<Groove>& grooves();
    [[nodiscard]] const Groove* findGroove (const std::string& id);
    /** Families in order: "Pop & rock", "Swing & shuffle", "Latin", "Reggae", "Funk". */
    [[nodiscard]] const std::vector<std::string>& families();

    /** A 12/8, 9/8 or 6/8 groove already swings (its triplets are on the grid). */
    [[nodiscard]] inline bool isTriplet (const Groove& g) noexcept { return g.denominator == 8; }
    /** Steps (1/16 notes) in one bar of the groove. */
    [[nodiscard]] int stepsPerBar (const Groove&) noexcept;
    /** Steps in the groove (every row has this many). */
    [[nodiscard]] int lengthOf (const Groove&);

    enum class Variation { a, b, fill, phrase };   ///< phrase = A, A, B, fill
    [[nodiscard]] const char* variationName (Variation) noexcept;

    /** Velocities (0 = rest) per voice for a variation; voices with no hits are left out. */
    struct Grid
    {
        int steps = 0;
        std::vector<std::pair<Voice, std::vector<std::uint8_t>>> rows;
    };
    [[nodiscard]] Grid render (const Groove&, Variation);

    struct Options
    {
        Variation variation = Variation::a;
        bool swung = false;     ///< 4/4 grooves: turn the song's swing on
        double humanise = 0.0;  ///< 0..1: how much hit velocities vary (the same every time for one seed)
        std::uint32_t seed = 1;
        /** A sample path for a voice, or empty for the built-in sound (the app asks the sample library). */
        std::function<std::string (Voice)> sampleFor;
    };

    struct Result
    {
        int instrumentsAdded = 0, stepsWritten = 0;
        std::vector<std::string> samplesUsed;
    };

    /** Writes the groove into the pattern: finds or adds an instrument per voice (by name, then a
        built-in of the right kind), replaces those rows, sets the pattern's length (and its time
        signature for 12/8, 9/8 and 6/8 grooves), and turns on the song swing when asked. Other rows
        keep their steps. Calls changed(). Nothing happens when the pattern is missing. */
    Result apply (Project&, Id patternId, const Groove&, const Options&);

    /** Turns a copy of the song into one that plays only the groove (ADR-0099), for listening
        before putting it in: every existing clip is muted, the groove goes into a new pattern on a
        new track, `repeats` times from beat 0, with the song's instruments, mixer and swing.
        Returns the beats to play (0 when nothing could be made). Never use it on the real song. */
    double makeAudition (Project& copy, const Groove&, const Options&, int repeats = 2);
}
