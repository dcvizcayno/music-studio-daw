#pragma once

#include "Project.h"

#include <deque>
#include <optional>

/** Timing tools from FL plan step 7 (ADR-0075): main swing, tap tempo and a pattern's own
    time signature. */
namespace ms::model::groove
{
    /** At swing 1 and channel mix 1, every second step plays this many steps late. */
    inline constexpr double maxSwingSteps = 0.5;

    /** How late rack step `step` (0-based, 1/16 steps) plays under the song's swing and the
        channel's mix, in beats. Even steps (the 1st, 3rd...) never move. */
    [[nodiscard]] double stepDelayBeats (int step, double songSwing, double channelMix) noexcept;

    struct Meter
    {
        int numerator = 4, denominator = 4;
        [[nodiscard]] bool operator== (const Meter&) const = default;
    };

    /** True for the meters a pattern or song can have: 1..32 over 2, 4, 8 or 16. */
    [[nodiscard]] bool isValid (Meter) noexcept;
    /** The pattern's own meter when it has one, else the song's. */
    [[nodiscard]] Meter meterOf (const Project&, const Pattern&) noexcept;
    /** True when the pattern has a time signature of its own. */
    [[nodiscard]] bool hasOwnMeter (const Pattern&) noexcept;
    /** 1/16 steps in one bar: 16 in 4/4, 12 in 3/4 and 6/8, 14 in 7/8. */
    [[nodiscard]] int stepsPerBar (Meter) noexcept;
    /** Steps the rack draws as one group: a quarter note (4) in x/4, a dotted quarter (6) in
        compound x/8 (6/8, 9/8, 12/8), an eighth (2) in other x/8, and so on. */
    [[nodiscard]] int stepsPerGroup (Meter) noexcept;
    /** Beats (quarter notes) in one bar. */
    [[nodiscard]] double beatsPerBar (Meter) noexcept;

    /** Gives the pattern its own time signature (or follows the song again with {0, 0}) and
        rounds its length up to whole bars of the new meter, at most maxPatternSteps. Calls
        changed(). False when nothing changed, the pattern is missing or the meter is not valid. */
    bool setPatternMeter (Project&, Id patternId, Meter);

    /** Tap tempo (FL's tempo tapper): the tempo from the times of the last taps. A pause
        longer than `resetAfterSeconds` starts again. Uses up to the last 8 taps. */
    class TapTempo
    {
    public:
        static constexpr double resetAfterSeconds = 2.0;
        static constexpr size_t maxTaps = 8;

        /** Records a tap at `seconds` (any steady clock). Returns the tempo (20..999 BPM,
            rounded to 0.1) once there are two taps or more. */
        std::optional<double> tap (double seconds);
        void reset() noexcept { taps.clear(); }
        [[nodiscard]] size_t count() const noexcept { return taps.size(); }
        [[nodiscard]] std::optional<double> bpm() const;

    private:
        std::deque<double> taps;
    };
}
