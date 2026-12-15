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
        for (auto& s : group->comp)
            if (s.takeId == takeId)
                s.takeId = takes.back().id;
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
}
