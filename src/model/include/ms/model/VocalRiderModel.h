#pragma once

#include <ms/model/Project.h>

#include <string>
#include <utility>
#include <vector>

/** Pure C++20 model helpers for F01 - Mr Vocal Rider (ADR-0152):
    - Eligible instrumental backing-bus discovery (strictly excluding the lead channel and any bus fed by it)
    - Non-destructive automation overlap detection and phrase-level commit into an editable gain envelope
    - Automatic double-application prevention when committing an offline ride curve. */
namespace ms::model::vocalRider
{
    enum class CommitConflictPolicy
    {
        mergeAcceptedPhrases, ///< Replace only points inside accepted phrase spans; preserve surrounding manual points
        replaceRange,         ///< Replace all points inside [regionStartBeat, regionEndBeat]; preserve points outside
        keepExisting          ///< Abort commit without modifying existing automation
    };

    struct PhraseSpan
    {
        double startBeat = 0.0;
        double endBeat   = 0.0;
    };

    struct CommitOptions
    {
        int vocalChannel                  = 1;
        Id effectId                       = invalidId;
        AutomationTarget target           = AutomationTarget::effectParam; ///< effectParam ("rideGain") or volume
        double regionStartBeat            = 0.0;
        double regionEndBeat              = 0.0;
        CommitConflictPolicy policy       = CommitConflictPolicy::mergeAcceptedPhrases;
        std::vector<PhraseSpan> acceptedSpans; ///< Beat spans of accepted phrases (used by mergeAcceptedPhrases)
    };

    struct CommitSummary
    {
        Id laneId                   = invalidId;
        int pointsWritten           = 0;
        bool hadConflict            = false;
        bool switchedToWrittenMode  = false;
        bool disabledPreviousRideLane = false;
        bool skipped                = false;
    };

    /** Returns every mixer channel c > 0 that is neither `vocalChannel` nor fed (directly or
        transitively via outputs or sends) by `vocalChannel`, guaranteeing lead exclusion. */
    [[nodiscard]] std::vector<int> eligibleBackingBuses (const Project& project, int vocalChannel);

    /** True when `candidateBus` is strictly free of signal from `vocalChannel` (and != vocalChannel). */
    [[nodiscard]] bool isBackingBusLeadFree (const Project& project, int vocalChannel, int candidateBus);

    /** Returns true if an existing automation lane for the target already has points inside
        [startBeat, endBeat] (so the UI can ask the user rather than silently replacing edits). */
    [[nodiscard]] bool hasExistingAutomationInRange (const Project& project, AutomationTarget target,
                                                     int channel, Id effectId, const std::string& param,
                                                     double startBeat, double endBeat);

    /** Commits a beat-indexed gain curve (in dB, e.g. from vocalRider::buildCurve mapped via
        Project::beatAt) into an editable automation lane without silently wiping surrounding edits.
        Automatically switches Mr Vocal Rider to Written Curve mode (mode = 0) to prevent double
        application; when committing to Channel Volume, also resets rideGain = 0 dB. */
    CommitSummary commitRiderCurve (Project& project, const CommitOptions& options,
                                    const std::vector<std::pair<double, float>>& beatGainDbPoints);

    /** Computes a default analysis beat range for `vocalChannel`: the arrangement's loop range
        when active and valid, else the union of all clips routed to `vocalChannel`, else [0, 16]. */
    [[nodiscard]] std::pair<double, double> defaultAnalysisRange (const Project& project, int vocalChannel);
}
