#include "ms/model/Takes.h"

#include <algorithm>
#include <cmath>

namespace ms::model
{
    namespace
    {
        constexpr double epsilon = 1.0e-6;
        constexpr double minPiece = 1.0 / 64.0;     // no slivers
        constexpr double joinFadeSeconds = 0.005;   // crossfade where two takes meet

        Track* trackOf (Project& song, Id trackId) { return song.findTrack (trackId); }

        void normalise (TakeGroup& g)
        {
            auto& c = g.comp;
            for (auto& s : c)
            {
                s.fromBeat = std::clamp (s.fromBeat, g.fromBeat, g.toBeat);
                s.toBeat = std::clamp (s.toBeat, g.fromBeat, g.toBeat);
            }
            c.erase (std::remove_if (c.begin(), c.end(), [] (const CompSegment& s) { return s.toBeat - s.fromBeat < minPiece; }), c.end());
            std::sort (c.begin(), c.end(), [] (const auto& a, const auto& b) { return a.fromBeat < b.fromBeat; });
            std::vector<CompSegment> merged;
            for (const auto& s : c)
            {
                if (! merged.empty() && merged.back().takeId == s.takeId && s.fromBeat <= merged.back().toBeat + epsilon)
                    merged.back().toBeat = std::max (merged.back().toBeat, s.toBeat);
                else
                    merged.push_back (s);
            }
            c = std::move (merged);
        }
    }

    const Take* TakeGroup::findTake (Id wanted) const noexcept
    {
        for (const auto& t : takes)
            if (t.id == wanted)
                return &t;
        return nullptr;
    }

    std::optional<Clip> clipPart (const Project& song, const Clip& clip, double from, double to)
    {
        const auto start = std::max (from, clip.startBeat);
        const auto end = std::min (to, clip.endBeat());
        if (end - start < minPiece)
            return std::nullopt;

        auto part = clip;
        const auto cut = start - clip.startBeat;
        part.startBeat = start;
        part.lengthBeats = end - start;
        if (clip.kind == ClipKind::audio)
        {
            part.audioOffsetSeconds += song.secondsBetween (clip.startBeat, start);
            if (cut > epsilon)
                part.fadeInBeats = 0.0;
            if (end < clip.endBeat() - epsilon)
                part.fadeOutBeats = 0.0;
            part.clampFades();
        }
        else
        {
            const auto* pattern = song.findPattern (clip.patternId);
            const auto length = pattern != nullptr ? pattern->lengthBeats() : 0.0;
            part.patternOffsetBeats = length > 0.0 ? std::fmod (clip.patternOffsetBeats + cut, length) : clip.patternOffsetBeats + cut;
        }
        return part;
    }

    TakeGroup* findTakeGroup (Project& song, Id trackId, Id groupId)
    {
        if (auto* t = trackOf (song, trackId))
            for (auto& g : t->takeGroups)
                if (g.id == groupId)
                    return &g;
        return nullptr;
    }

    TakeGroup* takeGroupAt (Project& song, Id trackId, double from, double to)
    {
        if (auto* t = trackOf (song, trackId))
            for (auto& g : t->takeGroups)
                if (std::abs (g.fromBeat - from) < 1.0e-3 && std::abs (g.toBeat - to) < 1.0e-3)
                    return &g;
        return nullptr;
    }

    void rebuildComp (Project& song, Id trackId, Id groupId)
    {
        auto* track = trackOf (song, trackId);
        auto* group = findTakeGroup (song, trackId, groupId);
        if (track == nullptr || group == nullptr)
            return;

        auto& clips = track->clips;
        clips.erase (std::remove_if (clips.begin(), clips.end(), [groupId] (const Clip& c) { return c.takeGroup == groupId; }), clips.end());

        const auto fade = joinFadeSeconds * std::max (1.0, song.bpm) / 60.0;
        for (size_t i = 0; i < group->comp.size(); ++i)
        {
            const auto& seg = group->comp[i];
            const auto* take = group->findTake (seg.takeId);
            if (take == nullptr)
                continue;
            for (const auto& source : take->clips)
            {
                auto part = clipPart (song, source, seg.fromBeat, seg.toBeat);
                if (! part)
                    continue;
                part->id = song.newId();
                part->takeGroup = groupId;
                part->sourceTake = take->id;
                if (part->kind == ClipKind::audio)
                {
                    // Short fades where this segment meets another take.
                    if (i > 0 && std::abs (part->startBeat - seg.fromBeat) < epsilon)
                        part->fadeInBeats = std::max (part->fadeInBeats, fade);
                    if (i + 1 < group->comp.size() && std::abs (part->endBeat() - seg.toBeat) < epsilon)
                        part->fadeOutBeats = std::max (part->fadeOutBeats, fade);
                    part->clampFades();
                }
                clips.push_back (std::move (*part));
            }
        }
    }

    Id addTakes (Project& song, Id trackId, double from, double to, std::vector<Take> takes, bool lastIsPartial)
    {
        auto* track = trackOf (song, trackId);
        if (! takes.empty() && takes.back().clips.empty())
            lastIsPartial = false;   // the short pass held nothing: the newest kept take is a full one
        takes.erase (std::remove_if (takes.begin(), takes.end(), [] (const Take& t) { return t.clips.empty(); }), takes.end());
        if (track == nullptr || takes.empty() || to - from < minPiece)
            return invalidId;

        auto* group = takeGroupAt (song, trackId, from, to);
        if (group == nullptr)
        {
            TakeGroup g;
            g.id = song.newId();
            g.fromBeat = from;
            g.toBeat = to;
            track->takeGroups.push_back (std::move (g));
            group = &track->takeGroups.back();
        }
        for (auto& t : takes)
        {
            if (t.id == invalidId)
                t.id = song.newId();
            for (auto& c : t.clips)
            {
                if (c.id == invalidId)
                    c.id = song.newId();
                c.takeGroup = invalidId;
            }
            group->takes.push_back (std::move (t));
        }
        const auto& playing = lastIsPartial && group->takes.size() >= 2 ? group->takes[group->takes.size() - 2] : group->takes.back();
        group->comp = { { group->fromBeat, group->toBeat, playing.id } };
        const auto id = group->id;
        rebuildComp (song, trackId, id);
        song.changed();
        return id;
    }

    AddedTakeResult addTakePreservingComp (Project& song, Id trackId, double from, double to, Take take)
    {
        auto* track = trackOf (song, trackId);
        if (track == nullptr || take.clips.empty() || to - from < minPiece)
            return {};

        TakeGroup* group = nullptr;
        for (auto& g : track->takeGroups)
        {
            if (g.fromBeat < to - epsilon && g.toBeat > from + epsilon)
            {
                group = &g;
                break;
            }
        }

        const bool createdNew = (group == nullptr);
        if (createdNew)
        {
            TakeGroup g;
            g.id = song.newId();
            g.fromBeat = from;
            g.toBeat = to;
            track->takeGroups.push_back (std::move (g));
            group = &track->takeGroups.back();
        }
        else
        {
            group->fromBeat = std::min (group->fromBeat, from);
            group->toBeat = std::max (group->toBeat, to);
        }

        if (take.id == invalidId)
            take.id = song.newId();
        for (auto& c : take.clips)
        {
            if (c.id == invalidId)
                c.id = song.newId();
            c.takeGroup = invalidId;
        }
        const auto takeId = take.id;
        group->takes.push_back (std::move (take));

        if (createdNew || group->comp.empty())
            group->comp = { { from, to, takeId } };

        const auto groupId = group->id;
        rebuildComp (song, trackId, groupId);
        song.changed();
        return { groupId, takeId };
    }

    bool setComp (Project& song, Id trackId, Id groupId, double from, double to, Id takeId)
    {
        auto* group = findTakeGroup (song, trackId, groupId);
        if (group == nullptr || group->findTake (takeId) == nullptr)
            return false;
        from = std::max (from, group->fromBeat);
        to = std::min (to, group->toBeat);
        if (to - from < minPiece)
            return false;

        std::vector<CompSegment> next;
        for (const auto& s : group->comp)
        {
            if (s.toBeat <= from || s.fromBeat >= to)
            {
                next.push_back (s);
                continue;
            }
            if (s.fromBeat < from)
                next.push_back ({ s.fromBeat, from, s.takeId });
            if (s.toBeat > to)
                next.push_back ({ to, s.toBeat, s.takeId });
        }
        next.push_back ({ from, to, takeId });
        group->comp = std::move (next);
        normalise (*group);
        rebuildComp (song, trackId, groupId);
        song.changed();
        return true;
    }

    std::vector<std::pair<double, double>> recordedSpans (const Take& take, double from, double to)
    {
        if (to - from < minPiece)
            return {};
        if (std::none_of (take.clips.begin(), take.clips.end(), [] (const Clip& c) { return c.kind == ClipKind::audio; }))
            return { { from, to } };
        std::vector<std::pair<double, double>> spans;
        for (const auto& c : take.clips)
            if (const auto a = std::max (from, c.startBeat), b = std::min (to, c.endBeat()); b - a >= minPiece)
                spans.push_back ({ a, b });
        std::sort (spans.begin(), spans.end());
        std::vector<std::pair<double, double>> merged;
        for (const auto& s : spans)
        {
            if (! merged.empty() && s.first - merged.back().second < minPiece)
                merged.back().second = std::max (merged.back().second, s.second);
            else
                merged.push_back (s);
        }
        return merged;
    }

    bool setCompWhereRecorded (Project& song, Id trackId, Id groupId, double from, double to, Id takeId)
    {
        const auto* group = findTakeGroup (song, trackId, groupId);
        const auto* take = group != nullptr ? group->findTake (takeId) : nullptr;
        if (take == nullptr)
            return false;
        bool done = false;
        for (const auto& [a, b] : recordedSpans (*take, std::max (from, group->fromBeat), std::min (to, group->toBeat)))
            done = setComp (song, trackId, groupId, a, b, takeId) || done;
        return done;
    }

    namespace
    {
        /** Gives every segment of `gone` to the newest take that covers it, piece by piece. */
        void reassign (std::vector<CompSegment>& comp, const std::vector<Take>& takes, Id gone)
        {
            std::vector<CompSegment> out;
            for (const auto& s : comp)
            {
                if (s.takeId != gone)
                {
                    out.push_back (s);
                    continue;
                }
                std::vector<std::pair<double, double>> open { { s.fromBeat, s.toBeat } };
                for (auto take = takes.rbegin(); take != takes.rend() && ! open.empty(); ++take)
                {
                    std::vector<std::pair<double, double>> rest;
                    for (const auto& [from, to] : open)
                    {
                        auto at = from;
                        for (const auto& [a, b] : recordedSpans (*take, from, to))
                        {
                            if (a - at >= minPiece)
                                rest.push_back ({ at, a });
                            out.push_back ({ a, b, take->id });
                            at = b;
                        }
                        if (to - at >= minPiece)
                            rest.push_back ({ at, to });
                    }
                    open = std::move (rest);
                }
                for (const auto& [a, b] : open)
                    out.push_back ({ a, b, takes.back().id });
            }
            std::sort (out.begin(), out.end(), [] (const auto& a, const auto& b) { return a.fromBeat < b.fromBeat; });
            comp = std::move (out);
        }
    }

    bool deleteTake (Project& song, Id trackId, Id groupId, Id takeId)
    {
        auto* track = trackOf (song, trackId);
        auto* group = findTakeGroup (song, trackId, groupId);
        if (track == nullptr || group == nullptr || group->findTake (takeId) == nullptr)
            return false;

        auto& takes = group->takes;
        takes.erase (std::remove_if (takes.begin(), takes.end(), [takeId] (const Take& t) { return t.id == takeId; }), takes.end());
        if (takes.empty())
        {
            auto& clips = track->clips;
            clips.erase (std::remove_if (clips.begin(), clips.end(), [groupId] (const Clip& c) { return c.takeGroup == groupId; }), clips.end());
            auto& groups = track->takeGroups;
            groups.erase (std::remove_if (groups.begin(), groups.end(), [groupId] (const TakeGroup& g) { return g.id == groupId; }), groups.end());
            song.changed();
            return true;
        }
        reassign (group->comp, takes, takeId);
        group->excludedTakes.erase (std::remove (group->excludedTakes.begin(), group->excludedTakes.end(), takeId),
                                    group->excludedTakes.end());
        for (auto& alt : group->alternateComps)
            reassign (alt.comp, takes, takeId);
        normalise (*group);
        rebuildComp (song, trackId, groupId);
        song.changed();
        return true;
    }

    std::vector<Id> unusedTakes (const TakeGroup& group)
    {
        std::vector<Id> unused;
        for (const auto& t : group.takes)
            if (std::none_of (group.comp.begin(), group.comp.end(), [&t] (const CompSegment& s) { return s.takeId == t.id; }))
                unused.push_back (t.id);
        return unused;
    }

    int deleteUnusedTakes (Project& song, Id trackId, Id groupId)
    {
        const auto* group = findTakeGroup (song, trackId, groupId);
        if (group == nullptr)
            return 0;
        int removed = 0;
        for (const auto id : unusedTakes (*group))
            if (deleteTake (song, trackId, groupId, id))
                ++removed;
        return removed;
    }

    bool flattenTakes (Project& song, Id trackId, Id groupId)
    {
        auto* track = trackOf (song, trackId);
        if (track == nullptr || findTakeGroup (song, trackId, groupId) == nullptr)
            return false;
        for (auto& c : track->clips)
            if (c.takeGroup == groupId)
                c.takeGroup = invalidId;
        auto& groups = track->takeGroups;
        groups.erase (std::remove_if (groups.begin(), groups.end(), [groupId] (const TakeGroup& g) { return g.id == groupId; }), groups.end());
        song.changed();
        return true;
    }

    // ---- Shared Comp Assistant (P3-D02) & Punch Assistant (P3-F02) helpers ----

    bool isRangeLocked (const TakeGroup& group, double from, double to) noexcept
    {
        if (to - from < minPiece)
            return false;
        for (const auto& lock : group.lockedRanges)
            if (lock.fromBeat < to - epsilon && lock.toBeat > from + epsilon)
                return true;
        return false;
    }

    bool toggleCompLock (Project& song, Id trackId, Id groupId, double from, double to)
    {
        auto* group = findTakeGroup (song, trackId, groupId);
        if (group == nullptr)
            return false;
        from = std::clamp (from, group->fromBeat, group->toBeat);
        to = std::clamp (to, group->fromBeat, group->toBeat);
        if (to - from < minPiece)
            return false;

        if (isRangeLocked (*group, from, to))
        {
            auto& locks = group->lockedRanges;
            locks.erase (std::remove_if (locks.begin(), locks.end(), [from, to] (const CompLock& l)
            {
                return l.fromBeat < to - epsilon && l.toBeat > from + epsilon;
            }), locks.end());
        }
        else
        {
            group->lockedRanges.push_back ({ from, to });
            std::sort (group->lockedRanges.begin(), group->lockedRanges.end(),
                       [] (const CompLock& a, const CompLock& b) { return a.fromBeat < b.fromBeat; });
            std::vector<CompLock> merged;
            for (const auto& l : group->lockedRanges)
            {
                if (! merged.empty() && l.fromBeat <= merged.back().toBeat + epsilon)
                    merged.back().toBeat = std::max (merged.back().toBeat, l.toBeat);
                else
                    merged.push_back (l);
            }
            group->lockedRanges = std::move (merged);
        }
        song.changed();
        return true;
    }

    bool isTakeExcluded (const TakeGroup& group, Id takeId) noexcept
    {
        return std::find (group.excludedTakes.begin(), group.excludedTakes.end(), takeId) != group.excludedTakes.end();
    }

    bool setTakeExcluded (Project& song, Id trackId, Id groupId, Id takeId, bool excluded)
    {
        auto* group = findTakeGroup (song, trackId, groupId);
        if (group == nullptr || group->findTake (takeId) == nullptr)
            return false;
        auto& list = group->excludedTakes;
        const auto it = std::find (list.begin(), list.end(), takeId);
        if (excluded)
        {
            if (it == list.end())
            {
                list.push_back (takeId);
                song.changed();
            }
            return true;
        }
        if (it != list.end())
        {
            list.erase (it);
            song.changed();
        }
        return true;
    }

    Id activeCompTakeAt (const TakeGroup& group, double from, double to) noexcept
    {
        const double mid = 0.5 * (from + to);
        for (const auto& seg : group.comp)
            if (mid >= seg.fromBeat - epsilon && mid <= seg.toBeat + epsilon)
                return seg.takeId;
        for (const auto& seg : group.comp)
            if (seg.fromBeat < to - epsilon && seg.toBeat > from + epsilon)
                return seg.takeId;
        return invalidId;
    }

    Id saveAlternateComp (Project& song, Id trackId, Id groupId, std::string name)
    {
        auto* group = findTakeGroup (song, trackId, groupId);
        if (group == nullptr || group->comp.empty())
            return invalidId;
        if (name.empty())
            name = "Comp " + std::to_string (group->alternateComps.size() + 1);
        for (auto& existing : group->alternateComps)
        {
            if (existing.name == name)
            {
                existing.comp = group->comp;
                song.changed();
                return existing.id;
            }
        }
        CompVersion v;
        v.id = song.newId();
        v.name = std::move (name);
        v.comp = group->comp;
        const auto id = v.id;
        group->alternateComps.push_back (std::move (v));
        song.changed();
        return id;
    }

    bool activateAlternateComp (Project& song, Id trackId, Id groupId, Id versionId)
    {
        auto* group = findTakeGroup (song, trackId, groupId);
        if (group == nullptr)
            return false;
        auto it = std::find_if (group->alternateComps.begin(), group->alternateComps.end(),
                                [versionId] (const CompVersion& v) { return v.id == versionId; });
        if (it == group->alternateComps.end())
            return false;

        std::vector<CompSegment> targetComp = it->comp;
        // Preserve current active comp before swapping so A/B comparison stays reversible.
        const bool alreadySaved = std::any_of (group->alternateComps.begin(), group->alternateComps.end(),
                                               [group] (const CompVersion& v) { return v.comp == group->comp; });
        if (! alreadySaved && ! group->comp.empty())
        {
            CompVersion backup;
            backup.id = song.newId();
            backup.name = "Previous comp";
            backup.comp = group->comp;
            group->alternateComps.push_back (std::move (backup));
        }

        group->comp = std::move (targetComp);
        normalise (*group);
        rebuildComp (song, trackId, groupId);
        song.changed();
        return true;
    }

    bool applyCompChoice (Project& song, Id trackId, Id groupId, double from, double to, Id takeId,
                          bool saveAlternate, std::string alternateName)
    {
        auto* group = findTakeGroup (song, trackId, groupId);
        if (group == nullptr || group->findTake (takeId) == nullptr)
            return false;
        from = std::clamp (from, group->fromBeat, group->toBeat);
        to = std::clamp (to, group->fromBeat, group->toBeat);
        if (to - from < minPiece)
            return false;
        if (isRangeLocked (*group, from, to))
            return false;
        if (saveAlternate && ! group->comp.empty())
            (void) saveAlternateComp (song, trackId, groupId, std::move (alternateName));
        return setComp (song, trackId, groupId, from, to, takeId);
    }

    PunchRangeCheck validatePunchRange (const Project& song, const TakeGroup& group,
                                        double from, double to, int preRollBars) noexcept
    {
        PunchRangeCheck out;
        if (! std::isfinite (from) || ! std::isfinite (to))
        {
            out.reason = "Select a valid punch range.";
            return out;
        }
        const double lo = std::max (0.0, from);
        const double hi = std::max (0.0, to);
        if (hi - lo < minPiece)
        {
            out.reason = "Punch selection is empty or too short.";
            return out;
        }
        out.clampedFromBeat = lo;
        out.clampedToBeat = hi;
        const double preBeats = static_cast<double> (std::clamp (preRollBars, 0, 4)) * song.beatsPerBar();
        out.preRollStartBeat = std::max (0.0, lo - preBeats);   // always clamped at project start!

        if (isRangeLocked (group, lo, hi))
        {
            out.overlapsLocked = true;
            out.valid = false;
            out.reason = "Punch range overlaps a locked phrase. Unlock it or adjust handles.";
            return out;
        }

        out.valid = true;
        out.reason = (lo - preBeats < 0.0)
                         ? "Ready (pre-roll clamped to project start). Confirm input and press Record."
                         : "Ready. Confirm input and press Record.";
        return out;
    }
}
