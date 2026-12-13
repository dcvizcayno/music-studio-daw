#include <ms/model/TrackGroups.h>

#include <ms/model/Arrangements.h>
#include <ms/model/Routing.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace ms::model::groups
{
    namespace
    {
        bool groupable (const Track& t) noexcept { return t.kind == TrackKind::audio || t.kind == TrackKind::midi; }

        std::string nextName (const Project& p)
        {
            for (int n = 1;; ++n)
            {
                const auto name = "Group " + std::to_string (n);
                const bool used = std::any_of (p.trackGroups.begin(), p.trackGroups.end(), [&name] (const TrackGroup& g) { return g.name == name; })
                               || std::any_of (p.mixer.begin(), p.mixer.end(), [&name] (const MixerChannel& m) { return m.name == name; })
                               || std::any_of (p.tracks.begin(), p.tracks.end(), [&name] (const Track& t) { return t.name == name; });
                if (! used)
                    return name;
            }
        }
    }

    TrackGroup* find (Project& p, Id group) noexcept
    {
        const auto it = std::find_if (p.trackGroups.begin(), p.trackGroups.end(), [group] (const TrackGroup& g) { return g.id == group; });
        return it != p.trackGroups.end() ? &*it : nullptr;
    }

    const TrackGroup* find (const Project& p, Id group) noexcept
    {
        const auto it = std::find_if (p.trackGroups.begin(), p.trackGroups.end(), [group] (const TrackGroup& g) { return g.id == group; });
        return it != p.trackGroups.end() ? &*it : nullptr;
    }

    Id groupOf (const Project& p, Id track) noexcept
    {
        const auto* t = p.findTrack (track);
        return t != nullptr && find (p, t->group) != nullptr ? t->group : invalidId;
    }

    std::vector<Id> members (const Project& p, Id group)
    {
        std::vector<Id> out;
        if (group == invalidId)
            return out;
        for (const auto& t : p.tracks)
            if (t.group == group)
                out.push_back (t.id);
        return out;
    }

    std::vector<int> channelsOf (const Project& p, const Track& t)
    {
        std::vector<int> out;
        const auto add = [&out] (int c)
        {
            if (c > 0 && std::find (out.begin(), out.end(), c) == out.end())
                out.push_back (c);
        };
        if (t.kind == TrackKind::midi)
        {
            for (const auto& clip : t.clips)
                if (clip.kind == ClipKind::pattern)
                    if (const auto* pattern = p.findPattern (clip.patternId))
                    {
                        for (const auto& [inst, notes] : pattern->notes)
                            if (const auto* i = p.findInstrument (inst); i != nullptr && ! notes.empty())
                                add (i->mixerChannel);
                        for (const auto& [inst, steps] : pattern->steps)
                            if (const auto* i = p.findInstrument (inst); i != nullptr
                                && std::any_of (steps.begin(), steps.end(), [] (std::uint8_t v) { return v > 0; }))
                                add (i->mixerChannel);
                    }
        }
        else
            add (t.mixerChannel);
        return out;
    }

    Id create (Project& p, const std::vector<Id>& tracks, const Options& options)
    {
        // Members in song order.
        std::vector<Id> list;
        for (const auto& t : p.tracks)
            if (groupable (t) && std::find (tracks.begin(), tracks.end(), t.id) != tracks.end())
                list.push_back (t.id);
        if (list.size() < 2)
            return invalidId;

        auto test = p;
        TrackGroup group;
        group.id = test.newId();
        group.name = options.name.empty() ? nextName (test) : options.name;
        group.linkControls = options.linkControls;
        group.linkEdits = options.linkEdits;

        for (const auto id : list)
            test.findTrack (id)->group = invalidId;   // leaves the group it was in

        if (options.sum)
        {
            std::vector<int> channels;
            for (const auto id : list)
            {
                auto* t = test.findTrack (id);
                if (t->kind == TrackKind::audio && t->mixerChannel <= 0)
                    (void) routing::giveTrackChannel (test, id);   // a strip of its own to route
                for (const auto c : channelsOf (test, *test.findTrack (id)))
                    if (std::find (channels.begin(), channels.end(), c) == channels.end())
                        channels.push_back (c);
            }
            const auto bus = routing::routeToNewGroup (test, channels);
            if (bus < 0)
                return invalidId;   // the mixer is full, or a route would loop
            test.mixer[static_cast<size_t> (bus)].name = group.name;
            group.bus = bus;
        }

        if (options.fold)
        {
            const auto firstIndex = test.trackIndex (list.front());
            const auto parent = test.findTrack (list.front())->folder;
            const auto folder = test.addTrack (group.name, TrackKind::folder);
            if (parent != invalidId)
                (void) test.setTrackFolder (folder, parent);   // at the first member's level
            (void) test.moveTrackBlock (folder, firstIndex);  // where the first member was
            for (const auto id : list)
                (void) test.setTrackFolder (id, folder);
            group.folder = folder;
        }

        for (const auto id : list)
            test.findTrack (id)->group = group.id;
        test.trackGroups.push_back (group);
        (void) tidy (test);   // groups the members left may now be too small
        p = std::move (test);
        p.changed();
        return group.id;
    }

    bool ungroup (Project& p, Id groupId, bool removeBus)
    {
        const auto* g = find (p, groupId);
        if (g == nullptr)
            return false;
        const auto group = *g;
        arrangements::forEachTrack (p, [groupId] (Track& t)
        {
            if (t.group == groupId)
                t.group = invalidId;
        });
        if (group.folder != invalidId)
            if (const auto* f = p.findTrack (group.folder); f != nullptr && f->kind == TrackKind::folder)
                (void) p.removeTrack (group.folder);   // its tracks move up one level
        p.trackGroups.erase (std::remove_if (p.trackGroups.begin(), p.trackGroups.end(), [groupId] (const TrackGroup& x) { return x.id == groupId; }),
                             p.trackGroups.end());
        if (removeBus && group.bus > 0 && group.bus < static_cast<int> (p.mixer.size()))
        {
            const auto out = p.mixer[static_cast<size_t> (group.bus)].output;
            for (size_t c = 1; c < p.mixer.size(); ++c)
                if (p.mixer[c].output == group.bus)
                    p.mixer[c].output = out == group.bus ? 0 : out;
            (void) routing::removeChannel (p, group.bus);
        }
        p.changed();
        return true;
    }

    int tidy (Project& p)
    {
        std::map<Id, int> count;
        arrangements::forEachTrack (static_cast<const Project&> (p), [&count] (const Track& t)
        {
            if (t.group != invalidId)
                ++count[t.group];
        });
        int removed = 0;
        for (auto it = p.trackGroups.begin(); it != p.trackGroups.end();)
            if (count[it->id] < 2)
            {
                const auto id = it->id;
                arrangements::forEachTrack (p, [id] (Track& t) { if (t.group == id) t.group = invalidId; });
                it = p.trackGroups.erase (it);
                ++removed;
            }
            else
                ++it;
        // Tracks that name a group that no longer exists leave it.
        arrangements::forEachTrack (p, [&p] (Track& t)
        {
            if (t.group != invalidId && find (static_cast<const Project&> (p), t.group) == nullptr)
                t.group = invalidId;
        });
        return removed;
    }

    std::vector<Id> linkedTracks (const Project& p, Id track)
    {
        std::vector<Id> out;
        const auto* t = p.findTrack (track);
        const auto* g = t != nullptr ? find (p, t->group) : nullptr;
        if (g == nullptr || ! g->linkControls)
            return out;
        for (const auto id : members (p, g->id))
            if (id != track)
                out.push_back (id);
        return out;
    }

    void copyFlags (Project& p, Id track)
    {
        const auto* t = p.findTrack (track);
        if (t == nullptr)
            return;
        const auto muted = t->muted, solo = t->solo, armed = t->armed;
        for (const auto id : linkedTracks (p, track))
            if (auto* other = p.findTrack (id))
            {
                other->muted = muted;
                other->solo = solo;
                other->armed = armed;
            }
    }

    int moveLinkedVolume (Project& p, int channel, float oldGain, float newGain)
    {
        if (channel <= 0 || oldGain < 0.0f || newGain < 0.0f || std::abs (newGain - oldGain) < 1.0e-7f)
            return 0;
        constexpr float maxGain = 1.25f;   // the fader's top (MixerChannel::volume)
        std::set<int> moved;
        for (auto& g : p.trackGroups)
        {
            if (! g.linkControls)
                continue;
            std::vector<int> channels;
            for (const auto id : members (p, g.id))
                for (const auto c : channelsOf (p, *p.findTrack (id)))
                    if (c > 0 && c < static_cast<int> (p.mixer.size()))
                        channels.push_back (c);
            if (std::find (channels.begin(), channels.end(), channel) == channels.end())
                continue;
            auto volumeOf = [&p] (int c) -> float& { return p.mixer[static_cast<size_t> (c)].volume; };

            if (newGain <= 0.0f)
            {
                // Down to -inf: remember the balance, then silence every member (audit M8).
                g.parkedLevels.clear();
                for (const auto c : channels)
                    g.parkedLevels[c] = (c == channel ? oldGain : volumeOf (c)) / std::max (oldGain, 1.0e-9f);
                if (oldGain <= 0.0f)
                    g.parkedLevels.clear();   // nothing to remember from silence
            }
            for (const auto c : channels)
            {
                if (c == channel || moved.count (c) > 0)
                    continue;
                auto& v = volumeOf (c);
                if (newGain <= 0.0f)
                    v = 0.0f;
                else if (oldGain <= 0.0f)
                {
                    // Back from -inf: the balance from before, or nothing moves when there is none.
                    const auto it = g.parkedLevels.find (c);
                    const auto self = g.parkedLevels.find (channel);
                    if (it == g.parkedLevels.end() || self == g.parkedLevels.end() || self->second <= 0.0f)
                        continue;
                    v = std::clamp (newGain * it->second / self->second, 0.0f, maxGain);
                }
                else
                    v = std::clamp (v * (newGain / oldGain), 0.0f, maxGain);
                moved.insert (c);
            }
            if (newGain > 0.0f)
                g.parkedLevels.clear();
        }
        return static_cast<int> (moved.size());
    }

    std::vector<Id> linkedEditTracks (const Project& p, Id track)
    {
        const auto* t = p.findTrack (track);
        const auto* g = t != nullptr ? find (p, t->group) : nullptr;
        if (g == nullptr || ! g->linkEdits)
            return t != nullptr ? std::vector<Id> { track } : std::vector<Id> {};
        return members (p, g->id);
    }

    std::vector<Id> withLinkedEdits (const Project& p, const std::vector<Id>& clips)
    {
        std::set<Id> want (clips.begin(), clips.end());
        std::set<Id> add;
        for (const auto& t : p.tracks)
        {
            const auto* g = find (p, t.group);
            if (g == nullptr || ! g->linkEdits)
                continue;
            for (const auto& c : t.clips)
            {
                if (want.count (c.id) == 0)
                    continue;
                for (const auto& other : p.tracks)
                    if (other.group == t.group && other.id != t.id)
                        for (const auto& o : other.clips)
                            if (o.startBeat < c.endBeat() - 1.0e-9 && c.startBeat < o.endBeat() - 1.0e-9)
                                add.insert (o.id);
            }
        }
        std::vector<Id> out;
        for (const auto& t : p.tracks)
            for (const auto& c : t.clips)
                if (want.count (c.id) > 0 || add.count (c.id) > 0)
                    out.push_back (c.id);
        return out;
    }
}
