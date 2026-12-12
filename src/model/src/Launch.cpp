#include <ms/model/Launch.h>
#include <ms/model/Editing.h>

#include <algorithm>
#include <cmath>

namespace ms::model::launch
{
    namespace
    {
        constexpr double eps = 1.0e-6;
        constexpr double minPass = 0.0625;   // a 1/64 note at 4/4: shorter clips are not repeated
        constexpr int maxPassesPerCall = 512;

        bool validSlot (int slot) noexcept { return slot >= 0 && slot < slotCount; }

        bool sameSource (const Clip& a, const Clip& b) noexcept
        {
            if (a.kind != b.kind || std::abs (a.lengthBeats - b.lengthBeats) > eps)
                return false;
            if (a.kind == ClipKind::pattern)
                return a.patternId == b.patternId && std::abs (a.patternOffsetBeats - b.patternOffsetBeats) < eps;
            return a.audioFile == b.audioFile && std::abs (a.audioOffsetSeconds - b.audioOffsetSeconds) < 1.0e-6;
        }

        bool isCopy (const Playing& pl, Id clipId)
        {
            return std::find (pl.copies.begin(), pl.copies.end(), clipId) != pl.copies.end();
        }

        /** Sets aside what the track holds in [from, to) and writes one copy of the slot clip there. */
        void writePass (Project& p, Track& track, Playing& pl, const Clip& source, double from, double to)
        {
            std::vector<Clip> kept;
            for (auto& c : track.clips)
            {
                if (isCopy (pl, c.id) || c.endBeat() <= from + eps || c.startBeat >= to - eps)
                {
                    kept.push_back (c);
                    continue;
                }
                auto inside = c, left = c, right = c;
                if (editing::trimTo (p, inside, from, to))
                    pl.covered.push_back (inside);
                const bool leftKept = editing::trimTo (p, left, c.startBeat, from);
                if (leftKept)
                    kept.push_back (left);
                if (editing::trimTo (p, right, to, c.endBeat()))
                {
                    right.id = leftKept ? p.newId() : c.id;
                    kept.push_back (right);
                }
            }
            auto copy = source;
            copy.id = p.newId();
            copy.startBeat = from;
            copy.group = pl.group;
            copy.takeGroup = copy.sourceTake = invalidId;
            if (to - from < source.lengthBeats - eps)
                (void) editing::trimTo (p, copy, from, to);
            kept.push_back (copy);
            pl.copies.push_back (copy.id);
            std::stable_sort (kept.begin(), kept.end(), [] (const Clip& a, const Clip& b) { return a.startBeat < b.startBeat; });
            track.clips = std::move (kept);
        }

        /** Cuts the copies at `at` and gives back the covered clips after it. What stays before
            `at` is kept in `pl` so a discard can still undo it. */
        void cutAt (Project& p, Playing& pl, double at)
        {
            auto* track = p.findTrack (pl.track);
            if (track == nullptr)
                return;
            std::vector<Clip> kept;
            std::vector<Id> copiesLeft;
            for (auto& c : track->clips)
            {
                if (! isCopy (pl, c.id))
                {
                    kept.push_back (c);
                    continue;
                }
                if (c.startBeat >= at - eps)
                    continue;
                if (c.endBeat() > at + eps && ! editing::trimTo (p, c, c.startBeat, at))
                    continue;
                kept.push_back (c);
                copiesLeft.push_back (c.id);
            }
            std::vector<Clip> before;
            for (const auto& c : pl.covered)
            {
                auto early = c, late = c;
                if (editing::trimTo (p, early, c.startBeat, at))
                    before.push_back (early);
                if (editing::trimTo (p, late, at, c.endBeat()))
                {
                    late.id = p.newId();
                    kept.push_back (late);
                }
            }
            std::stable_sort (kept.begin(), kept.end(), [] (const Clip& a, const Clip& b) { return a.startBeat < b.startBeat; });
            track->clips = std::move (kept);
            pl.copies = std::move (copiesLeft);
            pl.covered = std::move (before);
            pl.written = std::min (pl.written, std::max (at, pl.start));
        }

        void takeBack (Project& p, Playing& pl)
        {
            cutAt (p, pl, pl.start);   // removes every copy and returns everything covered
        }
    }

    double beatsPerBar (const Project& p) noexcept
    {
        const auto num = std::max (1, p.timeSigNumerator);
        const auto den = std::max (1, p.timeSigDenominator);
        return num * 4.0 / den;
    }

    double nextPoint (const Project& p, double beat, LaunchQuantize sync, double minAheadBeats) noexcept
    {
        const auto earliest = std::max (0.0, beat + std::max (0.0, minAheadBeats));
        if (sync == LaunchQuantize::off)
            return earliest;
        const auto step = sync == LaunchQuantize::beat ? 1.0 : beatsPerBar (p);
        return std::ceil (earliest / step - 1.0e-9) * step;
    }

    bool canHold (const Project& p, const Clip& c) noexcept
    {
        if (c.takeGroup != invalidId || c.lengthBeats < minPass)
            return false;
        if (c.kind == ClipKind::pattern)
            return p.findPattern (c.patternId) != nullptr;
        return c.kind == ClipKind::audio && ! c.audioFile.empty();
    }

    bool setSlot (Project& p, Id trackId, int slot, const Clip& clip)
    {
        auto* track = p.findTrack (trackId);
        if (track == nullptr || ! track->holdsClips() || ! validSlot (slot) || ! canHold (p, clip))
            return false;
        auto c = clip;
        c.id = p.newId();
        c.startBeat = 0.0;
        c.group = c.takeGroup = c.sourceTake = invalidId;
        c.muted = false;
        track->launchSlots[slot] = c;
        return true;
    }

    bool clearSlot (Project& p, Id trackId, int slot)
    {
        auto* track = p.findTrack (trackId);
        return track != nullptr && track->launchSlots.erase (slot) > 0;
    }

    int fillSlots (Project& p)
    {
        int filled = 0;
        for (auto& track : p.tracks)
        {
            if (! track.holdsClips())
                continue;
            auto clips = track.clips;
            std::stable_sort (clips.begin(), clips.end(), [] (const Clip& a, const Clip& b) { return a.startBeat < b.startBeat; });
            for (const auto& c : clips)
            {
                if (! canHold (p, c))
                    continue;
                const bool known = std::any_of (track.launchSlots.begin(), track.launchSlots.end(),
                                                [&c] (const auto& s) { return sameSource (s.second, c); });
                if (known)
                    continue;
                int slot = 0;
                while (slot < slotCount && track.launchSlots.count (slot) > 0)
                    ++slot;
                if (slot >= slotCount)
                    break;
                if (setSlot (p, track.id, slot, c))
                    ++filled;
            }
        }
        return filled;
    }

    const Playing* Session::on (Id track) const noexcept
    {
        for (const auto& pl : playing)
            if (pl.track == track)
                return &pl;
        return nullptr;
    }

    bool start (Project& p, Session& s, Id trackId, int slot, double at)
    {
        const auto* track = p.findTrack (trackId);
        if (track == nullptr || track->launchSlots.count (slot) == 0)
            return false;
        (void) stop (p, s, trackId, at);
        Playing pl;
        pl.track = trackId;
        pl.slot = slot;
        pl.start = pl.written = std::max (0.0, at);
        pl.group = p.newId();
        s.playing.push_back (std::move (pl));
        (void) extend (p, s, at + eps);
        return true;
    }

    bool stop (Project& p, Session& s, Id trackId, double at)
    {
        const auto it = std::find_if (s.playing.begin(), s.playing.end(), [trackId] (const Playing& pl) { return pl.track == trackId; });
        if (it == s.playing.end())
            return false;
        cutAt (p, *it, std::max (at, it->start));
        s.stopped.push_back (std::move (*it));
        s.playing.erase (it);
        return true;
    }

    int extend (Project& p, Session& s, double untilBeat)
    {
        int written = 0;
        for (auto& pl : s.playing)
        {
            auto* track = p.findTrack (pl.track);
            if (track == nullptr)
                continue;
            const auto slot = track->launchSlots.find (pl.slot);
            if (slot == track->launchSlots.end() || slot->second.lengthBeats < minPass)
                continue;
            const auto source = slot->second;
            for (int i = 0; i < maxPassesPerCall && pl.written < untilBeat; ++i)
            {
                const auto from = pl.written;
                const auto to = from + source.lengthBeats;
                writePass (p, *track, pl, source, from, to);
                pl.written = to;
                ++written;
            }
        }
        return written;
    }

    void finish (Session& s) noexcept
    {
        s.playing.clear();
        s.stopped.clear();
    }

    void discard (Project& p, Session& s)
    {
        for (auto it = s.playing.rbegin(); it != s.playing.rend(); ++it)
            takeBack (p, *it);
        for (auto it = s.stopped.rbegin(); it != s.stopped.rend(); ++it)
            takeBack (p, *it);
        finish (s);
    }
}
