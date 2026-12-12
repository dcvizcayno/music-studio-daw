#pragma once

#include <ms/model/Project.h>
#include <ms/model/Roles.h>

#include <string>

/** Frequency guide (ADR-0080): where each role lives in the spectrum, a starting low cut, which part
    gives way when two parts fight for the same band, and the edits that put that advice into a
    channel's Studio EQ. The numbers are common starting points to listen from, not rules. */
namespace ms::model::frequency
{
    struct Range
    {
        double lowHz = 0.0, highHz = 0.0;
        [[nodiscard]] bool empty() const noexcept { return highHz <= lowHz; }
    };

    struct RoleAdvice
    {
        double lowCutHz = 0.0;   ///< a starting low cut; 0 = leave the lows alone
        Range home;              ///< where most of the part's energy sits
        Range character;         ///< what makes it recognisable (click, words, crack ...)
        const char* tip = "";    ///< one plain sentence
    };
    [[nodiscard]] const RoleAdvice& advice (roles::Role) noexcept;

    /** How much a role leads the mix (0 none .. 10 lead vocal): the lower one gives way in a clash. */
    [[nodiscard]] int priority (roles::Role) noexcept;

    /** The effect type id of the Studio EQ and its parameter ids, as stored in songs. */
    inline constexpr const char* studioEqType = "studioEq";

    /** Index of the channel's first Studio EQ in its effect slots, or -1. */
    [[nodiscard]] int studioEqSlot (const Project&, int channel);
    /** Adds a Studio EQ in the channel's first slot when it has none. Returns its slot, or -1 for
        the master, a missing channel or full slots. */
    int ensureStudioEq (Project&, int channel);

    /** The low cut the channel has now, from an active Studio EQ or built-in EQ (20 Hz = none). */
    [[nodiscard]] float lowCutOf (const Project&, int channel);
    /** Sets the Studio EQ's low cut (adding the EQ when missing). False when it cannot. */
    bool setLowCut (Project&, int channel, float hz);

    /** Channels whose role wants a low cut of at least 60 Hz and that play something. */
    [[nodiscard]] std::vector<int> lowCutChannels (const Project&);
    /** True when each of them has a low cut of at least half its role's starting point. */
    [[nodiscard]] bool lowCutsSet (const Project&);

    /** Two parts loud in the same band at the same time. */
    struct Clash
    {
        int a = -1, b = -1;   ///< mixer channels
        Range band;
        float amount = 0.0f;  ///< 0 .. 1, how much of the time both are loud there
    };
    /** Which side gives way: 0 for a, 1 for b, -1 when the roles weigh the same. */
    [[nodiscard]] int givesWay (roles::Role a, roles::Role b) noexcept;
    /** Plain advice for a clash, naming the channels. */
    [[nodiscard]] std::string adviceFor (const Project&, const Clash&);

    /** Puts a dip in the channel's Studio EQ (adding it when missing): the free bell nearest the
        frequency (or the nearest bell when none is free) moves there with this gain and Q. Returns
        the Studio EQ band used (2..6), or -1 when it cannot. */
    int applyDip (Project&, int channel, double hz, float gainDb = -3.0f, float q = 1.4f);
}
