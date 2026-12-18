#include <ms/model/VocalRiderModel.h>

#include <algorithm>
#include <cmath>
#include <queue>
#include <set>

namespace ms::model::vocalRider
{
    namespace
    {
        [[nodiscard]] std::set<int> downstreamChannels (const Project& project, int sourceChannel)
        {
            std::set<int> visited;
            const int n = static_cast<int> (project.mixer.size());
            if (sourceChannel <= 0 || sourceChannel >= n)
                return visited;

            std::queue<int> q;
            q.push (sourceChannel);
            visited.insert (sourceChannel);

            while (! q.empty())
            {
                const int cur = q.front();
                q.pop();
                if (cur <= 0 || cur >= n)
                    continue;
                const auto& ch = project.mixer[static_cast<size_t> (cur)];
                if (ch.directOut == 0 && ch.output > 0 && ch.output < n && visited.insert (ch.output).second)
                    q.push (ch.output);
                for (const auto& s : ch.sends)
                {
                    if (! s.muted && s.level > 0.0f && s.target > 0 && s.target < n
                        && visited.insert (s.target).second)
                        q.push (s.target);
                }
            }
            return visited;
        }

        [[nodiscard]] bool beatInsideAnySpan (double beat, const std::vector<PhraseSpan>& spans, double margin = 1.0e-5) noexcept
        {
            for (const auto& s : spans)
                if (beat >= s.startBeat - margin && beat <= s.endBeat + margin)
                    return true;
            return false;
        }

        [[nodiscard]] float evaluatePairsDb (const std::vector<std::pair<double, float>>& pts, double beat) noexcept
        {
            if (pts.empty())
                return 0.0f;
            if (beat <= pts.front().first)
                return pts.front().second;
            if (beat >= pts.back().first)
                return pts.back().second;
            auto it = std::lower_bound (pts.begin(), pts.end(), beat,
                                        [] (const auto& p, double b) { return p.first < b; });
            if (it == pts.begin())
                return it->second;
            const auto& hi = *it;
            const auto& lo = *(it - 1);
            const double span = hi.first - lo.first;
            if (span <= 1.0e-9)
                return hi.second;
            const float u = static_cast<float> ((beat - lo.first) / span);
            return lo.second + u * (hi.second - lo.second);
        }

        void sortAndDedupePoints (std::vector<AutomationPoint>& pts)
        {
            std::stable_sort (pts.begin(), pts.end(), [] (const auto& a, const auto& b) { return a.beat < b.beat; });
            std::vector<AutomationPoint> cleaned;
            cleaned.reserve (pts.size());
            for (const auto& p : pts)
            {
                if (! cleaned.empty() && std::abs (cleaned.back().beat - p.beat) < 1.0e-5)
                    cleaned.back() = p;
                else
                    cleaned.push_back (p);
            }
            pts = std::move (cleaned);
        }
    }

    std::vector<int> eligibleBackingBuses (const Project& project, int vocalChannel)
    {
        std::vector<int> out;
        const int n = static_cast<int> (project.mixer.size());
        const auto excluded = downstreamChannels (project, vocalChannel);
        for (int c = 1; c < n; ++c)
            if (excluded.find (c) == excluded.end())
                out.push_back (c);
        return out;
    }

    bool isBackingBusLeadFree (const Project& project, int vocalChannel, int candidateBus)
    {
        const int n = static_cast<int> (project.mixer.size());
        if (candidateBus <= 0 || candidateBus >= n || candidateBus == vocalChannel)
            return false;
        const auto excluded = downstreamChannels (project, vocalChannel);
        return excluded.find (candidateBus) == excluded.end();
    }

    bool hasExistingAutomationInRange (const Project& project, AutomationTarget target,
                                       int channel, Id effectId, const std::string& param,
                                       double startBeat, double endBeat)
    {
        const auto* lane = project.findLaneFor (target, channel,
                                                target == AutomationTarget::effectParam ? effectId : invalidId,
                                                target == AutomationTarget::effectParam ? param : std::string {});
        if (lane == nullptr || lane->points.empty())
            return false;

        for (const auto& pt : lane->points)
            if (pt.beat >= startBeat - 1.0e-5 && pt.beat <= endBeat + 1.0e-5)
                return true;

        // Also treat a non-flat segment crossing the region as existing automation
        const float vStart = automationValueAt (lane->points, startBeat);
        const float vEnd = automationValueAt (lane->points, endBeat);
        const float neutral = target == AutomationTarget::effectParam
                                  ? 0.0f
                                  : (channel >= 0 && channel < static_cast<int> (project.mixer.size())
                                         ? project.mixer[static_cast<size_t> (channel)].volume
                                         : 0.8f);
        return std::abs (vStart - vEnd) > 1.0e-3f || std::abs (vStart - neutral) > 1.0e-3f;
    }

    CommitSummary commitRiderCurve (Project& project, const CommitOptions& options,
                                    const std::vector<std::pair<double, float>>& beatGainDbPoints)
    {
        CommitSummary summary;
        if (options.vocalChannel < 0 || options.vocalChannel >= static_cast<int> (project.mixer.size())
            || options.regionEndBeat <= options.regionStartBeat + 1.0e-6
            || beatGainDbPoints.empty())
            return summary;

        const bool isEffectLane = (options.target == AutomationTarget::effectParam);
        const std::string paramName = isEffectLane ? "rideGain" : std::string {};
        const Id targetFxId = isEffectLane ? options.effectId : invalidId;

        summary.hadConflict = hasExistingAutomationInRange (project, options.target, options.vocalChannel,
                                                            targetFxId, paramName,
                                                            options.regionStartBeat, options.regionEndBeat);

        if (summary.hadConflict && options.policy == CommitConflictPolicy::keepExisting)
        {
            summary.skipped = true;
            return summary;
        }

        const Id laneId = project.addAutomationLane (options.target, options.vocalChannel, targetFxId, paramName);
        auto* lane = project.findLane (laneId);
        if (lane == nullptr)
            return summary;

        summary.laneId = laneId;
        lane->enabled = true;
        lane->mode = AutomationMode::read;

        const float channelVol = project.mixer[static_cast<size_t> (options.vocalChannel)].volume;
        const auto existingPts = lane->points;
        const bool hadExistingPoints = ! existingPts.empty();

        auto baseValueAt = [&] (double beat) -> float
        {
            if (hadExistingPoints)
                return automationValueAt (existingPts, beat);
            return isEffectLane ? 0.0f : channelVol;
        };

        auto toLaneValue = [&] (double beat, float gainDb) -> float
        {
            const float clampedDb = std::clamp (gainDb, -12.0f, 12.0f);
            if (isEffectLane)
                return clampedDb;
            const float base = baseValueAt (beat);
            const float scaled = base * std::pow (10.0f, clampedDb * 0.05f);
            return std::clamp (scaled, 0.0f, 1.25f);
        };

        const bool usePhraseMerge = (options.policy == CommitConflictPolicy::mergeAcceptedPhrases
                                     && ! options.acceptedSpans.empty()
                                     && hadExistingPoints);

        std::vector<AutomationPoint> merged;
        merged.reserve (existingPts.size() + beatGainDbPoints.size() + 8);

        // 1. Keep existing points outside the overwritten spans (never silently discard surrounding manual automation)
        for (const auto& pt : existingPts)
        {
            const bool insideRegion = (pt.beat >= options.regionStartBeat - 1.0e-5
                                       && pt.beat <= options.regionEndBeat + 1.0e-5);
            if (! insideRegion)
            {
                merged.push_back (pt);
            }
            else if (usePhraseMerge && ! beatInsideAnySpan (pt.beat, options.acceptedSpans))
            {
                merged.push_back (pt);
            }
        }

        // 2. Preserve boundary anchors immediately outside the region when replacing a range with existing points
        constexpr double kEdgeEps = 1.0e-3;
        if (! usePhraseMerge)
        {
            if (hadExistingPoints && options.regionStartBeat > kEdgeEps)
                merged.push_back ({ options.regionStartBeat - kEdgeEps, baseValueAt (options.regionStartBeat - kEdgeEps), 0.0f });
            if (hadExistingPoints)
                merged.push_back ({ options.regionEndBeat + kEdgeEps, baseValueAt (options.regionEndBeat + kEdgeEps), 0.0f });
        }
        else
        {
            // Preserve boundary anchors around each accepted phrase span
            for (const auto& sp : options.acceptedSpans)
            {
                if (sp.startBeat > kEdgeEps)
                    merged.push_back ({ sp.startBeat - kEdgeEps, baseValueAt (sp.startBeat - kEdgeEps), 0.0f });
                merged.push_back ({ sp.endBeat + kEdgeEps, baseValueAt (sp.endBeat + kEdgeEps), 0.0f });
            }
        }

        // 3. Insert new rider curve points
        int written = 0;
        for (const auto& [beat, gainDb] : beatGainDbPoints)
        {
            if (beat < options.regionStartBeat - 1.0e-5 || beat > options.regionEndBeat + 1.0e-5)
                continue;
            if (usePhraseMerge && ! beatInsideAnySpan (beat, options.acceptedSpans))
                continue;
            merged.push_back ({ beat, toLaneValue (beat, gainDb), 0.0f });
            ++written;
        }

        // Ensure exact phrase endpoints are written when merging specific phrases
        if (usePhraseMerge)
        {
            for (const auto& sp : options.acceptedSpans)
            {
                const float gStart = evaluatePairsDb (beatGainDbPoints, sp.startBeat);
                const float gEnd = evaluatePairsDb (beatGainDbPoints, sp.endBeat);
                merged.push_back ({ sp.startBeat, toLaneValue (sp.startBeat, gStart), 0.0f });
                merged.push_back ({ sp.endBeat, toLaneValue (sp.endBeat, gEnd), 0.0f });
                written += 2;
            }
        }

        sortAndDedupePoints (merged);
        lane->points = std::move (merged);
        summary.pointsWritten = written;

        // 4. Prevent double application: automatically switch Mr Vocal Rider to Written Curve (RT off).
        //    If committed to Channel Volume, also zero out rideGain and disable any previously active
        //    rideGain automation lane on this insert so the insert passes unity without double-riding.
        if (options.effectId != invalidId)
        {
            if (auto* fx = project.findEffect (options.effectId))
            {
                if (fx->type == "mrVocalRider")
                {
                    fx->params["mode"] = 0.0f; // Written Curve (RT off)
                    if (! isEffectLane)
                    {
                        fx->params["rideGain"] = 0.0f;
                        if (const auto* prevRide = project.findLaneFor (AutomationTarget::effectParam,
                                                                        options.vocalChannel,
                                                                        options.effectId,
                                                                        "rideGain"))
                        {
                            if (auto* mutRide = project.findLane (prevRide->id); mutRide != nullptr && mutRide->enabled)
                            {
                                mutRide->enabled = false;
                                summary.disabledPreviousRideLane = true;
                            }
                        }
                    }
                    summary.switchedToWrittenMode = true;
                }
            }
        }

        return summary;
    }

    std::pair<double, double> defaultAnalysisRange (const Project& project, int vocalChannel)
    {
        if (project.loopEnabled && project.loopEndBeat > project.loopStartBeat + 0.05)
            return { project.loopStartBeat, project.loopEndBeat };

        double start = 1.0e12;
        double end = 0.0;
        for (const auto& tr : project.tracks)
        {
            if (tr.mixerChannel != vocalChannel)
                continue;
            for (const auto& clip : tr.clips)
            {
                if (clip.muted || clip.lengthBeats <= 0.0)
                    continue;
                start = std::min (start, clip.startBeat);
                end = std::max (end, clip.startBeat + clip.lengthBeats);
            }
        }
        if (end > start + 0.05)
            return { start, end };
        return { 0.0, 16.0 };
    }
}
