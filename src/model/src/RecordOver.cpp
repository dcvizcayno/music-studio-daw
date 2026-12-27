#include "ms/model/RecordOver.h"

#include <algorithm>
#include <utility>

namespace ms::model
{
    namespace
    {
        constexpr double minPiece = 1.0 / 64.0;     // as in Takes.cpp: no slivers
        constexpr double joinFadeSeconds = 0.005;

        bool overlaps (double aFrom, double aTo, double bFrom, double bTo) noexcept
        {
            return std::min (aTo, bTo) - std::max (aFrom, bFrom) >= minPiece;
        }

        bool sameKind (const Clip& c, const std::vector<Clip>& recorded)
        {
            return std::any_of (recorded.begin(), recorded.end(), [&c] (const Clip& r) { return r.kind == c.kind; });
        }

        /** An ordinary clip the recording meets: same kind, and not built from a take group. */
        bool isPlain (const Clip& c, const std::vector<Clip>& recorded)
        {
            return c.takeGroup == invalidId && c.kind != ClipKind::automation && sameKind (c, recorded);
        }

        /** Comp segments with [from, to) given to `takeId` (invalidId: left open). */
        std::vector<CompSegment> withSegment (const std::vector<CompSegment>& comp, double from, double to, Id takeId)
        {
            std::vector<CompSegment> out;
            for (const auto& s : comp)
            {
                if (s.toBeat <= from || s.fromBeat >= to)
                {
                    out.push_back (s);
                    continue;
                }
                if (from - s.fromBeat >= minPiece)
                    out.push_back ({ s.fromBeat, from, s.takeId });
                if (s.toBeat - to >= minPiece)
                    out.push_back ({ to, s.toBeat, s.takeId });
            }
            if (takeId != invalidId && to - from >= minPiece)
                out.push_back ({ from, to, takeId });
            std::sort (out.begin(), out.end(), [] (const auto& a, const auto& b) { return a.fromBeat < b.fromBeat; });

            std::vector<CompSegment> merged;
            for (const auto& s : out)
            {
                if (! merged.empty() && merged.back().takeId == s.takeId && s.fromBeat <= merged.back().toBeat + 1.0e-6)
                    merged.back().toBeat = std::max (merged.back().toBeat, s.toBeat);
                else
                    merged.push_back (s);
            }
            return merged;
        }

        /** [from, to) without the locked ranges. */
        std::vector<std::pair<double, double>> unlocked (const std::vector<CompLock>& locks, double from, double to)
        {
            std::vector<std::pair<double, double>> spans { { from, to } };
            for (const auto& l : locks)
            {
                std::vector<std::pair<double, double>> next;
                for (const auto& [a, b] : spans)
                {
                    if (l.toBeat <= a || l.fromBeat >= b)
                    {
                        next.push_back ({ a, b });
                        continue;
                    }
                    if (l.fromBeat - a >= minPiece)
                        next.push_back ({ a, l.fromBeat });
                    if (b - l.toBeat >= minPiece)
                        next.push_back ({ l.toBeat, b });
                }
                spans = std::move (next);
            }
            return spans;
        }

        /** What the group plays in [from, to) of a kind that was not recorded. The new take
            carries it, so choosing an audio take does not silence notes in the same group. */
        void carryOtherKinds (const Project& song, const Track& track, Id groupId, double from, double to,
                              const std::vector<Clip>& recorded, std::vector<Clip>& into)
        {
            for (const auto& c : track.clips)
                if (c.takeGroup == groupId && ! sameKind (c, recorded))
                    if (auto part = clipPart (song, c, from, to))
                        into.push_back (std::move (*part));
        }

        /** Gives a take and its clips ids, and makes them ordinary take material. */
        void adopt (Project& song, Take& take)
        {
            if (take.id == invalidId)
                take.id = song.newId();
            for (auto& c : take.clips)
            {
                c.id = song.newId();
                c.takeGroup = c.sourceTake = c.group = invalidId;
            }
        }

        std::vector<Clip> cutTo (const Project& song, const std::vector<Clip>& clips, double from, double to)
        {
            std::vector<Clip> out;
            for (const auto& c : clips)
                if (auto part = clipPart (song, c, from, to))
                    out.push_back (std::move (*part));
            return out;
        }

        void fadeEdge (Clip& c, bool in, double beats)
        {
            if (c.kind != ClipKind::audio)
                return;
            auto& fade = in ? c.fadeInBeats : c.fadeOutBeats;
            fade = std::max (fade, beats);
            c.clampFades();
        }
    }

    const char* recordOverName (RecordOver mode) noexcept
    {
        switch (mode)
        {
            case RecordOver::tape:  return "tape";
            case RecordOver::lanes: return "lanes";
            case RecordOver::layer: break;
        }
        return "layer";
    }

    RecordOver recordOverFromName (const std::string& name) noexcept
    {
        return name == "tape" ? RecordOver::tape : name == "lanes" ? RecordOver::lanes : RecordOver::layer;
    }

    bool recordsOver (const Project& song, Id trackId, double from, double to, const std::vector<Clip>& recorded)
    {
        const auto* track = song.findTrack (trackId);
        if (track == nullptr)
            return false;
        return std::any_of (track->clips.begin(), track->clips.end(), [&] (const Clip& c)
                            { return ! c.muted && isPlain (c, recorded) && overlaps (c.startBeat, c.endBeat(), from, to); })
            || std::any_of (track->takeGroups.begin(), track->takeGroups.end(), [&] (const TakeGroup& g)
                            { return overlaps (g.fromBeat, g.toBeat, from, to); });
    }

    int takesOver (const Project& song, Id trackId, double from, double to)
    {
        size_t count = 0;
        if (const auto* track = song.findTrack (trackId))
            for (const auto& g : track->takeGroups)
                if (overlaps (g.fromBeat, g.toBeat, from, to))
                    count += g.takes.size();
        return static_cast<int> (count);
    }

    bool recordTape (Project& song, Id trackId, double from, double to, const std::vector<Clip>& recorded)
    {
        auto* track = song.findTrack (trackId);
        if (track == nullptr || recorded.empty() || to - from < minPiece)
            return false;
        if (cutTo (song, recorded, from, to).empty())
            return false;
        const auto fade = song.beatsForSeconds (from, joinFadeSeconds);

        // Ordinary clips: keep what lies before and after the recording.
        std::vector<Clip> kept;
        bool cutBefore = false, cutAfter = false;
        for (const auto& c : track->clips)
        {
            if (! isPlain (c, recorded) || ! overlaps (c.startBeat, c.endBeat(), from, to))
            {
                kept.push_back (c);
                continue;
            }
            auto left = clipPart (song, c, c.startBeat, from);
            auto right = clipPart (song, c, to, c.endBeat());
            if (left)
            {
                fadeEdge (*left, false, fade);
                kept.push_back (std::move (*left));
                cutBefore = true;
            }
            if (right)
            {
                if (left)
                    right->id = song.newId();
                fadeEdge (*right, true, fade);
                kept.push_back (std::move (*right));
                cutAfter = true;
            }
        }
        track->clips = std::move (kept);

        // Take groups: the recording is one more take there, playing in the range. The groups'
        // clips are rebuilt from their comps, so cutting those clips would not last.
        std::vector<std::pair<double, double>> open { { from, to } };
        std::vector<Id> touched;
        for (auto& g : track->takeGroups)
        {
            const auto a = std::max (from, g.fromBeat), b = std::min (to, g.toBeat);
            if (b - a < minPiece)
                continue;
            Take take;
            take.name = "Tape " + std::to_string (g.takes.size() + 1);
            take.clips = cutTo (song, recorded, a, b);
            carryOtherKinds (song, *track, g.id, a, b, recorded, take.clips);
            adopt (song, take);
            g.comp = withSegment (g.comp, a, b, take.id);
            g.takes.push_back (std::move (take));
            touched.push_back (g.id);

            std::vector<std::pair<double, double>> rest;
            for (const auto& [x, y] : open)
            {
                if (std::min (a, y) - x >= minPiece)
                    rest.push_back ({ x, std::min (a, y) });
                if (y - std::max (b, x) >= minPiece)
                    rest.push_back ({ std::max (b, x), y });
            }
            open = std::move (rest);
        }

        // Everywhere else it is an ordinary clip.
        for (const auto& [a, b] : open)
            for (auto& c : cutTo (song, recorded, a, b))
            {
                c.id = song.newId();
                c.takeGroup = c.sourceTake = invalidId;
                if (cutBefore && std::abs (c.startBeat - from) < 1.0e-6)
                    fadeEdge (c, true, fade);
                if (cutAfter && std::abs (c.endBeat() - to) < 1.0e-6)
                    fadeEdge (c, false, fade);
                track->clips.push_back (std::move (c));
            }
        for (const auto id : touched)
            rebuildComp (song, trackId, id);
        song.updateTrackKind (*song.findTrack (trackId));
        song.changed();
        return true;
    }

    AddedTakeResult recordLanes (Project& song, Id trackId, double from, double to, std::vector<Take> takes, bool lastIsPartial)
    {
        auto* track = song.findTrack (trackId);
        if (! takes.empty() && takes.back().clips.empty())
            lastIsPartial = false;   // the short pass held nothing
        takes.erase (std::remove_if (takes.begin(), takes.end(), [] (const Take& t) { return t.clips.empty(); }), takes.end());
        if (track == nullptr || takes.empty() || to - from < minPiece)
            return {};

        std::vector<Clip> recorded;   // only their kinds matter from here on
        for (const auto& t : takes)
            recorded.insert (recorded.end(), t.clips.begin(), t.clips.end());

        // The range grows over every clip and group it meets, until it meets no more.
        double lo = from, hi = to;
        std::vector<bool> takesClip (track->clips.size(), false), takesGroup (track->takeGroups.size(), false);
        for (bool grew = true; grew;)
        {
            grew = false;
            for (size_t i = 0; i < track->clips.size(); ++i)
            {
                const auto& c = track->clips[i];
                if (takesClip[i] || c.muted || ! isPlain (c, recorded) || ! overlaps (c.startBeat, c.endBeat(), lo, hi))
                    continue;
                takesClip[i] = grew = true;
                lo = std::min (lo, c.startBeat);
                hi = std::max (hi, c.endBeat());
            }
            for (size_t i = 0; i < track->takeGroups.size(); ++i)
            {
                const auto& g = track->takeGroups[i];
                if (takesGroup[i] || ! overlaps (g.fromBeat, g.toBeat, lo, hi))
                    continue;
                takesGroup[i] = grew = true;
                lo = std::min (lo, g.fromBeat);
                hi = std::max (hi, g.toBeat);
            }
        }

        TakeGroup merged;
        std::vector<Id> joined;
        for (size_t i = 0; i < track->takeGroups.size(); ++i)
        {
            if (! takesGroup[i])
                continue;
            auto& g = track->takeGroups[i];
            joined.push_back (g.id);
            if (merged.id == invalidId)
                merged.id = g.id;   // the first group stays itself, so an open Takes tab stays on it
            auto append = [] (auto& to_, const auto& more) { to_.insert (to_.end(), more.begin(), more.end()); };
            append (merged.takes, g.takes);
            append (merged.comp, g.comp);
            append (merged.lockedRanges, g.lockedRanges);
            append (merged.excludedTakes, g.excludedTakes);
            append (merged.alternateComps, g.alternateComps);
        }
        std::sort (merged.comp.begin(), merged.comp.end(), [] (const auto& a, const auto& b) { return a.fromBeat < b.fromBeat; });
        std::sort (merged.lockedRanges.begin(), merged.lockedRanges.end(), [] (const auto& a, const auto& b) { return a.fromBeat < b.fromBeat; });
        if (merged.id == invalidId)
            merged.id = song.newId();
        merged.fromBeat = lo;
        merged.toBeat = hi;

        // The clips that were there become one take that sounds as they did.
        Take original;
        std::vector<std::pair<double, double>> originalSpans;
        for (size_t i = 0; i < track->clips.size(); ++i)
            if (takesClip[i])
            {
                original.clips.push_back (track->clips[i]);
                originalSpans.push_back ({ track->clips[i].startBeat, track->clips[i].endBeat() });
            }
        if (! original.clips.empty())
        {
            std::sort (originalSpans.begin(), originalSpans.end());
            std::vector<std::pair<double, double>> spans;
            for (const auto& s : originalSpans)
            {
                if (! spans.empty() && s.first <= spans.back().second + 1.0e-6)
                    spans.back().second = std::max (spans.back().second, s.second);
                else
                    spans.push_back (s);
            }
            // Where such a clip lay over a comp both were heard, so the take holds both.
            for (const auto& c : track->clips)
                if (c.takeGroup != invalidId && std::find (joined.begin(), joined.end(), c.takeGroup) != joined.end())
                    for (const auto& [a, b] : spans)
                        if (auto part = clipPart (song, c, a, b))
                            original.clips.push_back (std::move (*part));
            original.name = "Original";
            adopt (song, original);
            for (const auto& [a, b] : spans)
                merged.comp = withSegment (merged.comp, a, b, original.id);
            merged.takes.insert (joined.empty() ? merged.takes.begin() : merged.takes.end(), original);
        }

        // Saved comps cover the wider range too: outside their own bars they play what plays now.
        for (auto& alt : merged.alternateComps)
        {
            auto filled = merged.comp;
            for (const auto& s : alt.comp)
                filled = withSegment (filled, s.fromBeat, s.toBeat, s.takeId);
            alt.comp = std::move (filled);
        }

        const auto playing = lastIsPartial && takes.size() >= 2 ? takes.size() - 2 : takes.size() - 1;
        Id playingId = invalidId;
        for (size_t i = 0; i < takes.size(); ++i)
        {
            auto& t = takes[i];
            t.clips = cutTo (song, t.clips, from, to);
            if (t.clips.empty())
                continue;
            for (const auto id : joined)
                carryOtherKinds (song, *track, id, from, to, recorded, t.clips);
            adopt (song, t);
            if (i <= playing)
                playingId = t.id;
            merged.takes.push_back (std::move (t));
        }
        if (playingId == invalidId)
            return {};
        for (const auto& [a, b] : unlocked (merged.lockedRanges, from, to))
            merged.comp = withSegment (merged.comp, a, b, playingId);

        // Swap the old clips and groups for the one group.
        std::vector<Clip> kept;
        for (size_t i = 0; i < track->clips.size(); ++i)
            if (! takesClip[i] && std::find (joined.begin(), joined.end(), track->clips[i].takeGroup) == joined.end())
                kept.push_back (std::move (track->clips[i]));
        track->clips = std::move (kept);
        auto& groups = track->takeGroups;
        groups.erase (std::remove_if (groups.begin(), groups.end(), [&joined] (const TakeGroup& g)
                                      { return std::find (joined.begin(), joined.end(), g.id) != joined.end(); }), groups.end());
        const auto groupId = merged.id;
        groups.push_back (std::move (merged));
        rebuildComp (song, trackId, groupId);
        song.updateTrackKind (*song.findTrack (trackId));
        song.changed();
        return { groupId, playingId };
    }
}
