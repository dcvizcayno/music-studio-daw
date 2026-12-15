#include <ms/model/AutomationClips.h>
#include <ms/model/Arrangements.h>
#include <ms/model/TrackGroups.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

namespace ms::model::autoclips
{
    namespace
    {
        void tidy (std::vector<AutomationPoint>& points, double length)
        {
            for (auto& pt : points)
                pt.beat = std::clamp (pt.beat, 0.0, std::max (0.0, length));
            std::stable_sort (points.begin(), points.end(), [] (const AutomationPoint& a, const AutomationPoint& b) { return a.beat < b.beat; });
            if (points.size() > AutomationClip::maxPoints)
                points.resize (AutomationClip::maxPoints);
        }

        /** The bend of the curve's segment that holds `beat` (0 outside the points). */
        float bendAt (const std::vector<AutomationPoint>& points, double beat) noexcept
        {
            const auto next = std::upper_bound (points.begin(), points.end(), beat,
                                                [] (double b, const AutomationPoint& p) { return b < p.beat; });
            if (next == points.begin() || next == points.end())
                return 0.0f;
            return (next - 1)->curve;
        }

        struct Instance
        {
            double start = 0.0, end = 0.0;
            const AutomationClip* curve = nullptr;
            const Clip* clip = nullptr;
        };

        std::vector<Instance> instancesFor (const Project& p, const AutomationLane& control)
        {
            std::vector<Instance> out;
            for (const auto& t : p.tracks)
            {
                if (! t.holdsClips() || ! p.isTrackAudible (t))
                    continue;
                for (const auto& c : t.clips)
                {
                    if (c.kind != ClipKind::automation || c.muted || c.lengthBeats <= 2.0 * edge)
                        continue;
                    const auto* curve = p.findAutomationClip (c.automationId);
                    if (curve == nullptr || curve->points.empty() || ! curve->drives (control))
                        continue;
                    out.push_back ({ c.startBeat, c.endBeat(), curve, &c });
                }
            }
            std::stable_sort (out.begin(), out.end(), [] (const Instance& a, const Instance& b) { return a.start < b.start; });
            return out;
        }

        void push (std::vector<AutomationPoint>& pts, double beat, float value, float curve = 0.0f)
        {
            if (! pts.empty() && beat <= pts.back().beat + 1.0e-9)
                return;
            pts.push_back ({ beat, value, curve });
        }

        bool sameControl (const AutomationLane& a, const AutomationLane& b)
        {
            return a.target == b.target && a.channel == b.channel
                && (a.target != AutomationTarget::effectParam || (a.effectId == b.effectId && a.param == b.param))
                && (a.target != AutomationTarget::sendLevel || a.sendTarget == b.sendTarget);
        }
    }

    Id create (Project& p, const AutomationLane& control, std::string name, double lengthBeats,
               std::vector<AutomationPoint> points, float fallback)
    {
        if (p.automationClips.size() >= Project::maxAutomationClips)
            return invalidId;
        AutomationClip a;
        a.id = p.newId();
        a.name = uniqueName (p, name.empty() ? std::string ("Automation") : name);
        a.target = control.target;
        a.channel = control.channel;
        a.effectId = control.effectId;
        a.param = control.param;
        a.label = control.label;
        a.sendTarget = control.sendTarget;
        a.lengthBeats = std::max (0.25, lengthBeats);
        a.points = std::move (points);
        tidy (a.points, a.lengthBeats);
        if (a.points.empty())
            a.points.push_back ({ 0.0, fallback, 0.0f });
        p.automationClips.push_back (std::move (a));
        p.changed();
        return p.automationClips.back().id;
    }

    Id place (Project& p, Id trackId, Id curveId, double startBeat)
    {
        auto* track = p.findTrack (trackId);
        const auto* curve = p.findAutomationClip (curveId);
        if (track == nullptr || curve == nullptr || ! track->holdsClips())
            return invalidId;
        Clip c;
        c.id = p.newId();
        c.kind = ClipKind::automation;
        c.automationId = curveId;
        c.startBeat = std::max (0.0, startBeat);
        c.lengthBeats = curve->lengthBeats;
        track->clips.push_back (c);
        p.changed();
        return c.id;
    }

    Id trackNamed (Project& p, const std::string& name)
    {
        for (const auto& t : p.tracks)
            if (t.name == name && t.holdsClips())
                return t.id;
        const auto id = p.addTrack (name, TrackKind::audio);
        if (auto* t = p.findTrack (id))
            t->colour = 0xff8a8f98u;   // automation tracks are neutral; the clips carry the curve
        return id;
    }

    Id fromLane (Project& p, Id laneId, Id trackId, const std::string& name)
    {
        const auto* lane = p.findLane (laneId);
        if (lane == nullptr || lane->points.empty())
            return invalidId;
        const auto bar = std::max (1.0e-6, p.beatsPerBar());
        const auto from = std::floor (lane->points.front().beat / bar + 1.0e-9) * bar;
        auto to = std::ceil (lane->points.back().beat / bar - 1.0e-9) * bar;
        if (to <= from + 1.0e-9)
            to = from + bar;
        auto points = lane->points;
        for (auto& pt : points)
            pt.beat -= from;
        const auto control = *lane;
        const auto curve = create (p, control, name, to - from, std::move (points));
        if (curve == invalidId)
            return invalidId;
        const auto clip = place (p, trackId, curve, from);
        if (clip == invalidId)
        {
            p.automationClips.pop_back();
            return invalidId;
        }
        p.removeAutomationLane (laneId);
        p.changed();
        return clip;
    }

    Id makeUnique (Project& p, Id clipId)
    {
        auto* clip = p.findClip (clipId);
        if (clip == nullptr || clip->kind != ClipKind::automation || p.automationClips.size() >= Project::maxAutomationClips)
            return invalidId;
        const auto* curve = p.findAutomationClip (clip->automationId);
        if (curve == nullptr)
            return invalidId;
        auto copy = *curve;
        copy.id = p.newId();
        copy.name = uniqueName (p, curve->name);
        clip->automationId = copy.id;
        p.automationClips.push_back (std::move (copy));
        p.changed();
        return p.automationClips.back().id;
    }

    int uses (const Project& p, Id curveId)
    {
        int n = 0;
        arrangements::forEachTrack (p, [&n, curveId] (const Track& t)
        {
            for (const auto& c : t.clips)
                if (c.kind == ClipKind::automation && c.automationId == curveId)
                    ++n;
        });
        return n;
    }

    std::string uniqueName (const Project& p, const std::string& base)
    {
        auto taken = [&p] (const std::string& n)
        {
            return std::any_of (p.automationClips.begin(), p.automationClips.end(), [&n] (const AutomationClip& a) { return a.name == n; });
        };
        if (! taken (base))
            return base;
        for (int n = 2;; ++n)
            if (const auto name = base + " " + std::to_string (n); ! taken (name))
                return name;
    }

    int removeUnused (Project& p)
    {
        std::set<Id> used;
        arrangements::forEachTrack (p, [&used] (const Track& t)
        {
            for (const auto& c : t.clips)
                if (c.kind == ClipKind::automation)
                    used.insert (c.automationId);
        });
        const auto before = p.automationClips.size();
        p.automationClips.erase (std::remove_if (p.automationClips.begin(), p.automationClips.end(),
                                                 [&used] (const AutomationClip& a) { return used.count (a.id) == 0; }),
                                 p.automationClips.end());
        const auto removed = static_cast<int> (before - p.automationClips.size());
        if (removed > 0)
            p.changed();
        return removed;
    }

    const AutomationClip* curveOf (const Project& p, const Clip& c)
    {
        return c.kind == ClipKind::automation ? p.findAutomationClip (c.automationId) : nullptr;
    }

    float clipValueAt (const AutomationClip& curve, const Clip& c, double songBeat) noexcept
    {
        return curve.valueAt (c.patternOffsetBeats + (songBeat - c.startBeat));
    }

    std::optional<AutomationLane> effectiveLane (const Project& p, const AutomationLane& control, bool hasLane)
    {
        const auto instances = instancesFor (p, control);
        const bool base = hasLane && control.enabled && control.mode != AutomationMode::off && ! control.points.empty();
        if (instances.empty())
        {
            if (base)
                return control;
            return std::nullopt;
        }

        AutomationLane out = control;
        out.points.clear();
        out.enabled = true;
        if (! hasLane)
        {
            out.id = instances.front().curve->id;
            out.mode = AutomationMode::read;
        }
        auto& pts = out.points;
        auto baseAt = [&control] (double beat) { return control.valueAt (beat); };

        double cursor = -std::numeric_limits<double>::infinity();
        float last = 0.0f;
        for (size_t i = 0; i < instances.size(); ++i)
        {
            const auto& in = instances[i];
            const auto s = std::max (in.start, cursor);
            auto e = in.end;
            if (i + 1 < instances.size())
                e = std::min (e, instances[i + 1].start);   // the later clip takes over
            if (e - s < 2.0 * edge)
                continue;

            // The stretch before this clip: the lane, or the last clip's value held.
            const bool gap = ! std::isfinite (cursor) || s - cursor > 2.0 * edge;
            if (gap && base)
            {
                if (std::isfinite (cursor))
                    push (pts, cursor, baseAt (cursor), 0.0f);
                for (const auto& pt : control.points)
                    if (pt.beat > cursor + edge && pt.beat < s - edge)
                        push (pts, pt.beat, pt.value, pt.curve);
                push (pts, s - edge, baseAt (s - edge), 0.0f);
            }
            else if (gap && std::isfinite (cursor))
            {
                push (pts, s - edge, last, 0.0f);
            }

            // The clip itself.
            const auto& curve = *in.curve;
            const auto offset = in.clip->patternOffsetBeats - in.clip->startBeat;   // song beat + offset = curve beat
            push (pts, s, clipValueAt (curve, *in.clip, s), bendAt (curve.points, s + offset));
            for (const auto& pt : curve.points)
            {
                const auto at = pt.beat - offset;
                if (at > s + edge && at < e - edge)
                    push (pts, at, pt.value, pt.curve);
            }
            push (pts, e - edge, clipValueAt (curve, *in.clip, e - edge), 0.0f);
            last = clipValueAt (curve, *in.clip, e);   // what holds after it
            cursor = e;
        }

        if (! base && std::isfinite (cursor))
            push (pts, cursor, last, 0.0f);   // the value the last clip ended on holds
        if (base && std::isfinite (cursor))
        {
            push (pts, cursor, baseAt (cursor), 0.0f);
            for (const auto& pt : control.points)
                if (pt.beat > cursor + edge)
                    push (pts, pt.beat, pt.value, pt.curve);
        }
        if (pts.empty())
            return base ? std::optional<AutomationLane> (control) : std::nullopt;
        return out;
    }

    std::vector<AutomationLane> effectiveLanes (const Project& p, const ParamRangeFor& rangeFor)
    {
        std::vector<AutomationLane> out;
        std::vector<AutomationLane> seen;
        for (const auto& lane : p.automation)
        {
            seen.push_back (lane);
            if (auto l = effectiveLane (p, lane, true))
            {
                const auto range = rangeFor ? rangeFor (lane) : std::nullopt;
                const auto* r = range ? &*range : nullptr;
                if (lane.trim != 0.0f && lane.mode != AutomationMode::off && canTrim (lane, r))
                    for (auto& pt : l->points)
                        pt.value = trimmed (lane, pt.value, r);   // Trim (ADR-0091): the whole curve, points untouched
                out.push_back (std::move (*l));
            }
        }
        if (p.automationClips.empty())
            return out;
        for (const auto& curve : p.automationClips)
        {
            auto control = curve.asLane();
            control.points.clear();
            if (std::any_of (seen.begin(), seen.end(), [&control] (const AutomationLane& l) { return sameControl (l, control); }))
                continue;
            seen.push_back (control);
            if (auto l = effectiveLane (p, control, false))
                out.push_back (std::move (*l));
        }
        return out;
    }
}

namespace ms::model
{
    namespace
    {
        bool isPluginParam (const AutomationLane& l) noexcept
        {
            return l.target == AutomationTarget::effectParam && l.param.rfind ("plugin:", 0) == 0;
        }
    }

    namespace
    {
        bool isBuiltInParam (const AutomationLane& l) noexcept
        {
            return l.target == AutomationTarget::effectParam && ! l.param.empty() && ! isPluginParam (l);
        }

        bool usableRange (const ParamRange* r) noexcept
        {
            return r != nullptr && r->max > r->min && (! r->logarithmic || r->min > 0.0f);
        }
    }

    bool canTrim (const AutomationLane& l, const ParamRange* range) noexcept
    {
        return l.target == AutomationTarget::volume || l.target == AutomationTarget::pan
            || l.target == AutomationTarget::sendLevel || isPluginParam (l)
            || (isBuiltInParam (l) && usableRange (range));
    }

    float trimmed (const AutomationLane& l, float v, const ParamRange* range) noexcept
    {
        if (l.trim == 0.0f || ! canTrim (l, range))
            return v;
        if (l.target == AutomationTarget::volume)
            return std::clamp (v * std::pow (10.0f, std::clamp (l.trim, -AutomationLane::maxTrimDb, AutomationLane::maxTrimDb) / 20.0f), 0.0f, 1.25f);
        if (l.target == AutomationTarget::sendLevel)
            return std::clamp (v * std::pow (10.0f, std::clamp (l.trim, -AutomationLane::maxTrimDb, AutomationLane::maxTrimDb) / 20.0f), 0.0f, Send::maxLevel);
        if (l.target == AutomationTarget::pan)
            return std::clamp (v + l.trim, -1.0f, 1.0f);
        if (isBuiltInParam (l))
        {
            const auto share = std::clamp (l.trim, -1.0f, 1.0f);
            if (range->logarithmic)
                return std::clamp (std::max (v, range->min) * std::pow (range->max / range->min, share), range->min, range->max);
            return std::clamp (v + share * (range->max - range->min), range->min, range->max);
        }
        return std::clamp (v + l.trim, 0.0f, 1.0f);
    }

    float trimFor (const AutomationLane& l, float curveValue, float wanted, const ParamRange* range) noexcept
    {
        if (! canTrim (l, range))
            return 0.0f;
        if (l.target == AutomationTarget::volume || l.target == AutomationTarget::sendLevel)
        {
            if (curveValue <= 1.0e-6f || wanted <= 1.0e-6f)
                return wanted <= 1.0e-6f ? -AutomationLane::maxTrimDb : l.trim;
            return std::clamp (20.0f * std::log10 (wanted / curveValue), -AutomationLane::maxTrimDb, AutomationLane::maxTrimDb);
        }
        if (isBuiltInParam (l))
        {
            if (range->logarithmic)
            {
                const auto from = std::max (curveValue, range->min), to = std::max (wanted, range->min);
                return std::clamp (std::log (to / from) / std::log (range->max / range->min), -1.0f, 1.0f);
            }
            return std::clamp ((wanted - curveValue) / (range->max - range->min), -1.0f, 1.0f);
        }
        const auto limit = l.target == AutomationTarget::pan ? 2.0f : 1.0f;
        return std::clamp (wanted - curveValue, -limit, limit);
    }

    std::vector<int> laneOwners (const Project& p)
    {
        // Channel -> first track (song order) that plays through it.
        std::map<int, int> owner;
        for (size_t i = 0; i < p.tracks.size(); ++i)
        {
            const auto& t = p.tracks[i];
            if (t.kind != TrackKind::audio && t.kind != TrackKind::midi)
                continue;
            for (const auto c : groups::channelsOf (p, t))
                owner.try_emplace (c, static_cast<int> (i));
        }
        std::vector<int> out;
        out.reserve (p.automation.size());
        for (const auto& lane : p.automation)
        {
            const auto it = owner.find (lane.channel);
            out.push_back (lane.channel > 0 && it != owner.end() ? it->second : -1);
        }
        return out;
    }
}
