#pragma once

#include <ms/model/Takes.h>

#include <string>
#include <vector>

namespace ms::model
{
    /** What recording over existing material does (ADR-0218, an app setting). Audio only ever
        meets audio and notes only meet notes: recording a vocal never touches a MIDI part. */
    enum class RecordOver
    {
        layer,   ///< the new clip lies on top and both play; punch and loop make takes (as before ADR-0218)
        tape,    ///< the new recording replaces what it covers, and nothing else
        lanes    ///< everything is kept as takes; the new one plays where it was recorded
    };
    [[nodiscard]] const char* recordOverName (RecordOver) noexcept;   ///< "layer", "tape", "lanes"
    [[nodiscard]] RecordOver recordOverFromName (const std::string&) noexcept;   ///< unknown names: layer

    /** True when [from, to) of the track holds clips, or a take group, that `recorded` would meet. */
    [[nodiscard]] bool recordsOver (const Project&, Id trackId, double from, double to, const std::vector<Clip>& recorded);

    /** How many takes the track's groups that overlap [from, to) hold, to number the next one. */
    [[nodiscard]] int takesOver (const Project&, Id trackId, double from, double to);

    /** Tape: `recorded` replaces what plays in [from, to). Clips crossing an edge are cut there,
        with short fades so the joins do not click. Where a take group lies in the range, the
        recording joins it as a take that plays there: its other takes are never erased. Audio
        files are never deleted. Calls changed(). Returns false when nothing was placed. */
    bool recordTape (Project&, Id trackId, double from, double to, const std::vector<Clip>& recorded);

    /** Lanes: adds `takes`, recorded over [from, to), beside what is there.

        Unmuted clips they meet become a take called "Original", and take groups they meet are
        joined into one, so a track never has two groups over the same bars. The newest take
        (or the one before it, with `lastIsPartial`) plays in [from, to), except in locked
        ranges; everywhere else the track sounds as it did. Calls changed().
        Returns the group and the take that plays ({ invalidId, invalidId } if nothing was added). */
    AddedTakeResult recordLanes (Project&, Id trackId, double from, double to, std::vector<Take> takes, bool lastIsPartial = false);
}
