#pragma once

#include "Project.h"

namespace ms::model::patterns
{
    /** True when the pattern plays nothing: no step on, no note, no controller point. */
    [[nodiscard]] bool isEmpty (const Pattern&) noexcept;

    /** The pattern after (direction 1) or before (-1) `current` in the song's list, or
        invalidId at either end (Numpad + and -, ADR-0064). */
    [[nodiscard]] Id neighbour (const Project&, Id current, int direction) noexcept;

    /** FL's "next empty pattern" (F4): the first empty pattern after `current` in the list, or
        a new one named "Pattern N" at the end when none is empty. Calls changed() when it adds. */
    Id nextEmpty (Project&, Id current);

    /** Pattern mode (ADR-0064): a copy of the song that plays only `patternId`, looped from
        beat 0 over its length, on one track. Instruments, mixer, effects and the tempo stay;
        the arrangement's clips, automation, tempo changes and video are left out, as Pattern
        mode plays the pattern and not the song. A missing pattern gives a song with no clips. */
    [[nodiscard]] Project playOnly (const Project&, Id patternId);
}
