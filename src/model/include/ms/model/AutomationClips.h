#pragma once

#include <functional>

#include "Project.h"

#include <optional>
#include <string>
#include <vector>

/** Automation clips (ADR-0085, FL's automation clips): curves for one mixer control placed on
    tracks as clips, so each arrangement can automate differently and a curve moves, repeats
    and copies with the music. Pure model code: the caller takes the undo checkpoint.

    How they play with lanes (`Project::automation`): while an automation clip of a control is
    under the playhead, its curve sets the control; between clips the control follows that
    control's lane when it has one, and otherwise holds the value the last clip ended on (before
    the first clip, the first clip's starting value). Muted clips, and clips on muted tracks,
    do not play. Where two clips of one control overlap, the later one takes over. */
namespace ms::model::autoclips
{
    /** Adds a curve (points kept inside [0, lengthBeats] and sorted; at least one point: a
        curve without points gets `fallback` at 0). invalidId when the song holds
        maxAutomationClips. Calls changed(). */
    Id create (Project&, const AutomationLane& control, std::string name, double lengthBeats,
               std::vector<AutomationPoint> points, float fallback = 0.0f);

    /** A clip of the curve on `trackId` at `startBeat`, as long as the curve. invalidId when the
        track or curve is missing or the track holds no clips (bus, folder). Calls changed(). */
    Id place (Project&, Id trackId, Id curveId, double startBeat);

    /** The track automation clips of `name` go on: an existing track of that name that holds
        clips, else a new audio track at the end. */
    Id trackNamed (Project&, const std::string& name);

    /** Turns a lane into a curve and one clip that plays it where the lane had points (from the
        bar of its first point to the bar after its last), on `trackId`, and removes the lane.
        Returns the clip, or invalidId when the lane has no points or the song is full. Calls
        changed(). */
    Id fromLane (Project&, Id laneId, Id trackId, const std::string& name);

    /** Gives an automation clip a curve of its own (a copy named "<name> 2"...). Returns the new
        curve, or invalidId when the clip is not an automation clip. Calls changed(). */
    Id makeUnique (Project&, Id clipId);

    /** How many clips in every arrangement play the curve. */
    [[nodiscard]] int uses (const Project&, Id curveId);

    /** `base`, or `base 2`, `base 3`... so no two curves share a name. */
    [[nodiscard]] std::string uniqueName (const Project&, const std::string& base);

    /** Removes curves no clip in any arrangement plays. Returns how many went. */
    int removeUnused (Project&);

    /** The curve an automation clip plays, or nullptr. */
    [[nodiscard]] const AutomationClip* curveOf (const Project&, const Clip&);

    /** The value an automation clip gives at a song beat inside it. */
    [[nodiscard]] float clipValueAt (const AutomationClip&, const Clip&, double songBeat) noexcept;

    /** The lane the engine plays for one control: the control's lane with the shown
        arrangement's automation clips written into it (see the rules above), or the lane
        unchanged when no clip drives the control. A control with clips and no lane gets a lane
        of its own whose id is the first curve's id. `control` names the control; its points are
        the lane's own (empty when it has none). Nothing when neither has anything to play. */
    [[nodiscard]] std::optional<AutomationLane> effectiveLane (const Project&, const AutomationLane& control, bool hasLane);

    /** Every lane the engine plays: effectiveLane() for each lane and each control that only
        clips drive. Disabled lanes keep their clips playing but not their own points. */
    /** Looks up a built-in effect parameter's range for a lane (nothing for other lanes). */
    using ParamRangeFor = std::function<std::optional<ParamRange> (const AutomationLane&)>;
    /** With `rangeFor`, built-in effect parameter lanes in Trim mode are trimmed too (ADR-0099). */
    [[nodiscard]] std::vector<AutomationLane> effectiveLanes (const Project&, const ParamRangeFor& rangeFor = {});

    /** The step used to make a jump between a clip and what comes before or after it. */
    inline constexpr double edge = 1.0e-4;
}
