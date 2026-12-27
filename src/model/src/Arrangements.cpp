#include <ms/model/Arrangements.h>
#include <ms/model/TrackGroups.h>
#include <ms/model/Editing.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>

namespace ms::model::arrangements
{
    namespace
    {
        Arrangement takeShown (Project& p)
        {
            Arrangement a;
            a.name = std::move (p.arrangementName);
            a.tracks = std::move (p.tracks);
            a.markers = std::move (p.markers);
            a.loopEnabled = p.loopEnabled;
            a.loopStartBeat = p.loopStartBeat;
            a.loopEndBeat = p.loopEndBeat;
            p.tracks.clear();
            p.markers.clear();
            return a;
        }

        void show (Project& p, Arrangement&& a)
        {
            p.arrangementName = std::move (a.name);
            p.tracks = std::move (a.tracks);
            p.markers = std::move (a.markers);
            p.loopEnabled = a.loopEnabled;
            p.loopStartBeat = a.loopStartBeat;
            p.loopEndBeat = a.loopEndBeat;

            // While it was stored the shared parts may have changed (a pattern or channel removed
            // by an edit that only saw the shown arrangement): keep what it points at valid.
            const auto channels = static_cast<int> (p.mixer.size());
            for (auto& t : p.tracks)
            {
                if (t.mixerChannel < 0 || t.mixerChannel >= channels)
                    t.mixerChannel = 0;
                t.clips.erase (std::remove_if (t.clips.begin(), t.clips.end(), [&p] (const Clip& c)
                                               { return (c.kind == ClipKind::pattern && p.findPattern (c.patternId) == nullptr)
                                                      || (c.kind == ClipKind::automation && p.findAutomationClip (c.automationId) == nullptr); }),
                               t.clips.end());
                if (t.lockedPattern != invalidId && p.findPattern (t.lockedPattern) == nullptr)
                    t.lockedPattern = invalidId;
            }
        }

        /** Gives tracks, clips, takes and markers fresh ids, keeping folder links and clip groups. */
        void freshIds (Project& p, std::vector<Track>& tracks, std::vector<Marker>& markers)
        {
            std::map<Id, Id> trackIds, groupIds;
            for (auto& t : tracks)
            {
                const auto id = p.newId();
                trackIds[t.id] = id;
                t.id = id;
            }
            auto clipIds = [&p, &groupIds] (Clip& c)
            {
                c.id = p.newId();
                if (c.group != invalidId)
                {
                    auto [it, added] = groupIds.try_emplace (c.group, invalidId);
                    if (added)
                        it->second = p.newId();
                    c.group = it->second;
                }
            };
            for (auto& t : tracks)
            {
                if (const auto it = trackIds.find (t.folder); it != trackIds.end())
                    t.folder = it->second;
                for (auto& c : t.clips)
                    clipIds (c);
                std::map<Id, Id> takeIds;
                for (auto& g : t.takeGroups)
                {
                    const auto groupId = p.newId();
                    for (auto& take : g.takes)
                    {
                        const auto takeId = p.newId();
                        takeIds[take.id] = takeId;
                        take.id = takeId;
                        for (auto& c : take.clips)
                            clipIds (c);
                    }
                    for (auto& seg : g.comp)
                        if (const auto it = takeIds.find (seg.takeId); it != takeIds.end())
                            seg.takeId = it->second;
                    for (auto& c : t.clips)
                        if (c.takeGroup == g.id)
                        {
                            c.takeGroup = groupId;
                            if (const auto it = takeIds.find (c.sourceTake); it != takeIds.end())
                                c.sourceTake = it->second;
                        }
                    g.id = groupId;
                }
            }
            for (auto& m : markers)
                m.id = p.newId();
        }

        Clip* findIn (Project& p, Id clipId)
        {
            return p.findClip (clipId);
        }

        /** The clip a track holds most: a pattern clip by pattern, an audio clip by file. */
        const Clip* mostCommon (const Track& t)
        {
            const Clip* best = nullptr;
            int bestCount = 0;
            for (const auto& c : t.clips)
            {
                if (c.takeGroup != invalidId || c.kind == ClipKind::automation)
                    continue;
                int n = 0;
                for (const auto& o : t.clips)
                    if (o.kind == c.kind && o.takeGroup == invalidId
                        && (c.kind == ClipKind::pattern ? o.patternId == c.patternId : o.audioFile == c.audioFile))
                        ++n;
                if (n > bestCount)
                {
                    best = &c;
                    bestCount = n;
                }
            }
            return best;
        }

        bool hasContent (const Pattern& p, Id instrument)
        {
            if (const auto it = p.steps.find (instrument); it != p.steps.end())
                if (std::any_of (it->second.begin(), it->second.end(), [] (std::uint8_t v) { return v > 0; }))
                    return true;
            if (const auto it = p.notes.find (instrument); it != p.notes.end() && ! it->second.empty())
                return true;
            if (const auto it = p.controls.find (instrument); it != p.controls.end())
                for (const auto& [lane, points] : it->second)
                    if (! points.empty())
                        return true;
            return false;
        }
    }

    int count (const Project& p) noexcept
    {
        return static_cast<int> (p.otherArrangements.size()) + 1;
    }

    std::vector<std::string> names (const Project& p)
    {
        std::vector<std::string> out;
        for (const auto& a : p.otherArrangements)
            out.push_back (a.name);
        const auto at = std::clamp (p.arrangementIndex, 0, static_cast<int> (out.size()));
        out.insert (out.begin() + at, p.arrangementName);
        return out;
    }

    std::string uniqueName (const Project& p, const std::string& base)
    {
        const auto all = names (p);
        auto taken = [&all] (const std::string& n) { return std::find (all.begin(), all.end(), n) != all.end(); };
        if (! base.empty() && ! taken (base))
            return base;
        const auto stem = base.empty() ? std::string ("Arrangement") : base;
        for (int n = 2;; ++n)
            if (const auto name = stem + " " + std::to_string (n); ! taken (name))
                return name;
    }

    bool switchTo (Project& p, int index)
    {
        const auto shown = std::clamp (p.arrangementIndex, 0, static_cast<int> (p.otherArrangements.size()));
        if (index < 0 || index >= count (p) || index == shown)
            return false;
        auto& list = p.otherArrangements;
        list.insert (list.begin() + shown, takeShown (p));
        auto next = std::move (list[static_cast<size_t> (index)]);
        list.erase (list.begin() + index);
        show (p, std::move (next));
        p.arrangementIndex = index;
        p.changed();
        return true;
    }

    int add (Project& p, std::string name, bool clone)
    {
        if (static_cast<size_t> (count (p)) >= Project::maxArrangements)
            return -1;

        Arrangement made;
        made.tracks = p.tracks;
        made.loopEnabled = p.loopEnabled;
        made.loopStartBeat = p.loopStartBeat;
        made.loopEndBeat = p.loopEndBeat;
        if (clone)
        {
            made.markers = p.markers;
        }
        else
        {
            for (auto& t : made.tracks)
            {
                t.clips.clear();
                t.takeGroups.clear();
                t.frozen = false;
                t.frozenSignature = 0;
                t.frozenStems.clear();
                t.armed = false;
            }
        }
        freshIds (p, made.tracks, made.markers);
        made.name = uniqueName (p, name.empty() && clone ? p.arrangementName : name);

        // Store the shown one, then show the new one at the end of the list.
        const auto shown = std::clamp (p.arrangementIndex, 0, static_cast<int> (p.otherArrangements.size()));
        p.otherArrangements.insert (p.otherArrangements.begin() + shown, takeShown (p));
        show (p, std::move (made));
        p.arrangementIndex = static_cast<int> (p.otherArrangements.size());
        p.changed();
        return p.arrangementIndex;
    }

    bool rename (Project& p, int index, std::string name)
    {
        if (name.empty() || index < 0 || index >= count (p))
            return false;
        const auto shown = std::clamp (p.arrangementIndex, 0, static_cast<int> (p.otherArrangements.size()));
        if (index == shown)
            p.arrangementName = std::move (name);
        else
            p.otherArrangements[static_cast<size_t> (index > shown ? index - 1 : index)].name = std::move (name);
        p.changed();
        return true;
    }

    bool remove (Project& p, int index)
    {
        if (count (p) <= 1 || index < 0 || index >= count (p))
            return false;
        const auto shown = std::clamp (p.arrangementIndex, 0, static_cast<int> (p.otherArrangements.size()));
        if (index == shown)
        {
            // Show the neighbour in its place; the shown arrangement is simply dropped.
            const auto neighbour = index < static_cast<int> (p.otherArrangements.size()) ? index : index - 1;
            auto next = std::move (p.otherArrangements[static_cast<size_t> (neighbour)]);
            p.otherArrangements.erase (p.otherArrangements.begin() + neighbour);
            show (p, std::move (next));
            p.arrangementIndex = neighbour;
        }
        else
        {
            p.otherArrangements.erase (p.otherArrangements.begin() + (index > shown ? index - 1 : index));
            if (index < shown)
                --p.arrangementIndex;
        }
        p.changed();
        return true;
    }

    // ---- Merging ------------------------------------------------------------------------------

    namespace
    {
        const Arrangement* storedAt (const Project& p, int index)
        {
            const auto shown = std::clamp (p.arrangementIndex, 0, static_cast<int> (p.otherArrangements.size()));
            if (index < 0 || index >= count (p) || index == shown)
                return nullptr;
            return &p.otherArrangements[static_cast<size_t> (index > shown ? index - 1 : index)];
        }

        double lastClipEnd (const std::vector<Track>& tracks)
        {
            double end = 0.0;
            for (const auto& t : tracks)
                for (const auto& c : t.clips)
                    end = std::max (end, c.endBeat());
            return end;
        }

        double roundUpToBar (const Project& p, double beat)
        {
            const auto bar = std::max (1.0e-6, p.beatsPerBar());
            return std::ceil (beat / bar - 1.0e-9) * bar;
        }

        bool sameContentKind (const Track& a, const Track& b)
        {
            if (a.holdsClips() || b.holdsClips())
                return a.holdsClips() && b.holdsClips();
            return a.kind == b.kind;
        }

        /** Moves everything on a track that starts at or after `at` right by `by` beats. */
        void shiftFrom (Track& t, double at, double by)
        {
            constexpr double eps = 1.0e-9;
            for (auto& c : t.clips)
                if (c.startBeat >= at - eps)
                    c.startBeat += by;
            for (auto& g : t.takeGroups)
            {
                if (g.fromBeat < at - eps)
                    continue;
                g.fromBeat += by;
                g.toBeat += by;
                for (auto& seg : g.comp)
                {
                    seg.fromBeat += by;
                    seg.toBeat += by;
                }
                for (auto& take : g.takes)
                    for (auto& c : take.clips)
                        c.startBeat += by;
            }
        }
    }

    double mergeLength (const Project& p, int source)
    {
        const auto* a = storedAt (p, source);
        return a == nullptr ? 0.0 : roundUpToBar (p, lastClipEnd (a->tracks));
    }

    MergeResult merge (Project& p, const MergeOptions& o)
    {
        MergeResult result;
        const auto* stored = storedAt (p, o.source);
        if (stored == nullptr)
            return result;
        const auto length = mergeLength (p, o.source);
        if (length <= 0.0)
            return result;

        // A copy with ids of its own, so the source stays exactly as it was.
        auto incoming = stored->tracks;
        auto markers = stored->markers;
        freshIds (p, incoming, markers);
        for (auto& t : incoming)
        {
            t.takeGroups.clear();
            t.clips.erase (std::remove_if (t.clips.begin(), t.clips.end(), [&p] (const Clip& c)
                                           { return (c.kind == ClipKind::pattern && p.findPattern (c.patternId) == nullptr)
                                                      || (c.kind == ClipKind::automation && p.findAutomationClip (c.automationId) == nullptr); }),
                           t.clips.end());
            for (auto& c : t.clips)
            {
                c.takeGroup = invalidId;
                c.sourceTake = invalidId;
            }
        }

        double at = 0.0;
        if (o.at == MergeAt::playhead)
            at = std::max (0.0, o.playheadBeat);
        else if (o.at == MergeAt::end)
            at = roundUpToBar (p, lastClipEnd (p.tracks));

        std::vector<Id> existing;
        for (const auto& t : p.tracks)
            existing.push_back (t.id);

        if (o.mode == MergeMode::insert)
        {
            editing::Range r { at, at + 1.0e-6, existing };
            for (const auto id : existing)
                if (auto* t = p.findTrack (id))
                    for (const auto& c : t->clips)
                        r.toBeat = std::max (r.toBeat, c.endBeat() + 1.0);
            editing::splitAtEdges (p, r);
            for (auto& t : p.tracks)
                shiftFrom (t, at, length);
            for (auto& m : p.markers)
                if (m.beat >= at - 1.0e-9)
                    m.beat += length;
        }
        else if (o.mode == MergeMode::replace)
        {
            editing::erase (p, editing::Range { at, at + length, existing }, false);
        }

        // Each incoming track finds its partner by name, or comes in as a new track.
        std::map<Id, Id> partner;   // incoming track -> shown track
        std::set<Id> taken;
        const auto channels = static_cast<int> (p.mixer.size());
        for (auto& in : incoming)
        {
            Id match = invalidId;
            for (const auto id : existing)
                if (const auto* t = p.findTrack (id); t != nullptr && taken.count (id) == 0 && t->name == in.name
                    && sameContentKind (*t, in))
                {
                    match = id;
                    break;
                }
            if (match == invalidId)
            {
                Track made = in;
                made.clips.clear();
                made.frozen = false;
                made.frozenSignature = 0;
                made.frozenStems.clear();
                made.armed = false;
                made.solo = false;
                made.contentLock = false;
                made.lockedPattern = invalidId;
                made.lockedAudio.clear();
                if (made.mixerChannel < 0 || made.mixerChannel >= channels)
                    made.mixerChannel = 0;
                const auto folder = partner.find (in.folder);
                made.folder = invalidId;
                p.tracks.push_back (std::move (made));
                match = in.id;
                ++result.newTracks;
                if (folder != partner.end())
                    p.setTrackFolder (match, folder->second);
            }
            taken.insert (match);
            partner[in.id] = match;
        }

        for (auto& in : incoming)
        {
            auto* dest = p.findTrack (partner[in.id]);
            if (dest == nullptr || ! dest->holdsClips())
                continue;
            for (auto c : in.clips)
            {
                c.startBeat += at;
                dest->clips.push_back (std::move (c));
                ++result.clips;
            }
            std::stable_sort (dest->clips.begin(), dest->clips.end(),
                              [] (const Clip& a, const Clip& b) { return a.startBeat < b.startBeat; });
            p.updateTrackKind (*dest);
        }

        for (const auto& m : markers)
            if (m.beat < length + 1.0e-9 && p.addMarker (at + m.beat, m.name) != invalidId)
                ++result.markers;

        result.merged = true;
        result.fromBeat = at;
        result.toBeat = at + length;
        p.changed();
        return result;
    }

    void forEachTrack (Project& p, const std::function<void (Track&)>& fn)
    {
        for (auto& t : p.tracks)
            fn (t);
        for (auto& a : p.otherArrangements)
            for (auto& t : a.tracks)
                fn (t);
    }

    void forEachTrack (const Project& p, const std::function<void (const Track&)>& fn)
    {
        for (const auto& t : p.tracks)
            fn (t);
        for (const auto& a : p.otherArrangements)
            for (const auto& t : a.tracks)
                fn (t);
    }

    // ---- Clip groups ------------------------------------------------------------------------

    Id group (Project& p, const std::vector<Id>& clips)
    {
        std::vector<Clip*> members;
        for (const auto id : clips)
            if (auto* c = findIn (p, id); c != nullptr && c->takeGroup == invalidId
                && std::find (members.begin(), members.end(), c) == members.end())
                members.push_back (c);
        if (members.size() < 2)
            return invalidId;
        const auto g = p.newId();
        for (auto* c : members)
            c->group = g;
        p.changed();
        return g;
    }

    int ungroup (Project& p, const std::vector<Id>& clips)
    {
        std::set<Id> groups;
        for (const auto id : clips)
            if (const auto* c = findIn (p, id); c != nullptr && c->group != invalidId)
                groups.insert (c->group);
        int n = 0;
        for (auto& t : p.tracks)
            for (auto& c : t.clips)
                if (c.group != invalidId && groups.count (c.group) > 0)
                {
                    c.group = invalidId;
                    ++n;
                }
        if (n > 0)
            p.changed();
        return n;
    }

    std::vector<Id> withGroups (const Project& p, const std::vector<Id>& seeds)
    {
        const auto clips = groups::withLinkedEdits (p, seeds);   // track groups that link edits (ADR-0090)
        std::set<Id> want (clips.begin(), clips.end());
        std::set<Id> groups;
        for (const auto& t : p.tracks)
            for (const auto& c : t.clips)
                if (want.count (c.id) > 0 && c.group != invalidId)
                    groups.insert (c.group);
        std::vector<Id> out;
        for (const auto& t : p.tracks)
            for (const auto& c : t.clips)
                if (want.count (c.id) > 0 || (c.group != invalidId && groups.count (c.group) > 0))
                    out.push_back (c.id);
        return out;
    }

    void regroupCopies (Project& p, const std::vector<Id>& copies)
    {
        std::map<Id, Id> fresh;
        for (const auto id : copies)
            if (auto* c = findIn (p, id); c != nullptr && c->group != invalidId)
            {
                auto [it, added] = fresh.try_emplace (c->group, invalidId);
                if (added)
                    it->second = p.newId();
                c->group = it->second;
            }
        // A copy that is alone in its new group is no group at all.
        std::map<Id, int> sizes;
        for (const auto id : copies)
            if (const auto* c = findIn (p, id); c != nullptr && c->group != invalidId)
                ++sizes[c->group];
        for (const auto id : copies)
            if (auto* c = findIn (p, id); c != nullptr && c->group != invalidId && sizes[c->group] < 2)
                c->group = invalidId;
    }

    // ---- Lock to content -------------------------------------------------------------------

    bool setContentLock (Project& p, Id trackId, bool on)
    {
        auto* t = p.findTrack (trackId);
        if (t == nullptr || ! t->holdsClips())
            return false;
        t->contentLock = on;
        t->lockedPattern = invalidId;
        t->lockedAudio.clear();
        if (on)
            if (const auto* c = mostCommon (*t))
            {
                if (c->kind == ClipKind::pattern)
                    t->lockedPattern = c->patternId;
                else
                    t->lockedAudio = c->audioFile;
            }
        p.changed();
        return true;
    }

    std::optional<Clip> lockedContent (Project& p, Id trackId)
    {
        auto* t = p.findTrack (trackId);
        if (t == nullptr || ! t->contentLock)
            return std::nullopt;
        if (t->lockedPattern == invalidId && t->lockedAudio.empty())
            if (const auto* c = mostCommon (*t))
            {
                if (c->kind == ClipKind::pattern)
                    t->lockedPattern = c->patternId;
                else
                    t->lockedAudio = c->audioFile;
            }

        Clip out;
        if (t->lockedPattern != invalidId)
        {
            const auto* pattern = p.findPattern (t->lockedPattern);
            if (pattern == nullptr)
                return std::nullopt;
            out.kind = ClipKind::pattern;
            out.patternId = pattern->id;
            out.lengthBeats = pattern->lengthBeats();
            return out;
        }
        if (! t->lockedAudio.empty())
        {
            out.kind = ClipKind::audio;
            out.audioFile = t->lockedAudio;
            out.lengthBeats = 0.0;   // the caller measures the file
            for (const auto& c : t->clips)
                if (c.kind == ClipKind::audio && c.audioFile == t->lockedAudio)
                {
                    out = c;   // a clip already here gives the length, gain and fades
                    out.id = invalidId;
                    out.group = invalidId;
                    break;
                }
            return out;
        }
        return std::nullopt;
    }

    // ---- Split by channel ------------------------------------------------------------------

    Split splitByChannel (Project& p, Id patternId)
    {
        Split out;
        const auto* source = p.findPattern (patternId);
        if (source == nullptr)
            return out;

        std::vector<Id> playing;
        for (const auto& inst : p.instruments)
            if (hasContent (*source, inst.id))
                playing.push_back (inst.id);
        if (playing.size() < 2)
            return out;

        const auto sourceName = source->name;
        const auto length = source->lengthSteps;
        for (const auto instId : playing)
        {
            const auto* inst = p.findInstrument (instId);
            const auto id = p.addPattern (sourceName + " - " + inst->name);
            auto* made = p.findPattern (id);
            const auto* src = p.findPattern (patternId);   // addPattern may move the list
            made->lengthSteps = length;
            made->colour = inst->colour;
            if (const auto it = src->steps.find (instId); it != src->steps.end())
                made->steps[instId] = it->second;
            if (const auto it = src->notes.find (instId); it != src->notes.end())
                made->notes[instId] = it->second;
            if (const auto it = src->controls.find (instId); it != src->controls.end())
                made->controls[instId] = it->second;
            for (auto& [inst2, notes] : made->notes)
                for (auto& n : notes)
                    n.id = p.newId();
            out.patterns.push_back (id);
        }

        // Every track that places the pattern gets one track per extra instrument under it.
        std::vector<Id> placing;
        for (const auto& t : p.tracks)
            if (std::any_of (t.clips.begin(), t.clips.end(),
                             [patternId] (const Clip& c) { return c.kind == ClipKind::pattern && c.patternId == patternId && c.takeGroup == invalidId; }))
                placing.push_back (t.id);

        for (const auto trackId : placing)
        {
            std::vector<Id> lanes { trackId };
            auto insertAt = p.blockEnd (p.trackIndex (trackId));
            for (size_t k = 1; k < playing.size(); ++k)
            {
                const auto* inst = p.findInstrument (playing[k]);
                const auto id = p.addTrack (inst->name, TrackKind::midi);
                auto* added = p.findTrack (id);
                added->colour = inst->colour;
                added->folder = p.findTrack (trackId)->folder;
                p.moveTrackBlock (id, insertAt++);
                lanes.push_back (id);
                out.tracks.push_back (id);
            }

            auto& clips = p.findTrack (trackId)->clips;
            std::vector<Clip> replaced;
            for (auto it = clips.begin(); it != clips.end();)
                if (it->kind == ClipKind::pattern && it->patternId == patternId && it->takeGroup == invalidId)
                {
                    replaced.push_back (*it);
                    it = clips.erase (it);
                }
                else
                {
                    ++it;
                }

            for (const auto& old : replaced)
            {
                for (size_t k = 0; k < playing.size(); ++k)
                {
                    auto c = old;
                    c.id = p.newId();
                    c.patternId = out.patterns[k];
                    c.colour = 0;
                    c.group = invalidId;
                    p.findTrack (lanes[k])->clips.push_back (c);
                }
                ++out.clips;
            }
            for (const auto id : lanes)
                p.updateTrackKind (*p.findTrack (id));
        }
        p.changed();
        return out;
    }

    // ---- The picker panel ------------------------------------------------------------------

    int patternUses (const Project& p, Id patternId)
    {
        int n = 0;
        auto count = [&n, patternId] (const Clip& c)
        {
            if (c.kind == ClipKind::pattern && c.patternId == patternId)
                ++n;
        };
        forEachTrack (p, [&count] (const Track& t)
        {
            for (const auto& c : t.clips)
                count (c);
            for (const auto& slot : t.launchSlots)   // launcher slots keep their patterns (ADR-0086)
                count (slot.second);
            for (const auto& g : t.takeGroups)
                for (const auto& take : g.takes)
                    for (const auto& c : take.clips)
                        count (c);
        });
        return n;
    }

    std::vector<std::string> removeUnusedPatterns (Project& p, Id keep)
    {
        std::vector<std::string> removed;
        const auto first = p.patterns.empty() ? invalidId : p.patterns.front().id;
        std::vector<Id> drop;
        for (const auto& pattern : p.patterns)
            if (pattern.id != keep && pattern.id != first && patternUses (p, pattern.id) == 0
                && std::none_of (p.chordParts.begin(), p.chordParts.end(), [&pattern] (const ChordPart& part) { return part.pattern == pattern.id; }))
                drop.push_back (pattern.id);   // parts written from the chord lane stay (ADR-0070)
        for (const auto id : drop)
        {
            const auto it = std::find_if (p.patterns.begin(), p.patterns.end(), [id] (const Pattern& x) { return x.id == id; });
            removed.push_back (it->name);
            p.patterns.erase (it);
        }
        forEachTrack (p, [&drop] (Track& t)
        {
            if (std::find (drop.begin(), drop.end(), t.lockedPattern) != drop.end())
                t.lockedPattern = invalidId;
        });
        if (! removed.empty())
            p.changed();
        return removed;
    }

    std::vector<std::string> audioFiles (const Project& p)
    {
        std::vector<std::string> out;
        for (const auto& t : p.tracks)
            for (const auto& c : t.clips)
                if (c.kind == ClipKind::audio && ! c.audioFile.empty()
                    && std::find (out.begin(), out.end(), c.audioFile) == out.end())
                    out.push_back (c.audioFile);
        return out;
    }

    // ---- Consolidate -----------------------------------------------------------------------

    Span span (const Project& p, const std::vector<Id>& clips)
    {
        Span s { 0.0, 0.0 };
        bool any = false;
        for (const auto& t : p.tracks)
            for (const auto& c : t.clips)
                if (std::find (clips.begin(), clips.end(), c.id) != clips.end())
                {
                    s.fromBeat = any ? std::min (s.fromBeat, c.startBeat) : c.startBeat;
                    s.toBeat = any ? std::max (s.toBeat, c.endBeat()) : c.endBeat();
                    any = true;
                }
        return s;
    }

    Project onlyClips (const Project& p, const std::vector<Id>& clips)
    {
        auto copy = p;
        copy.clearListeners();
        for (auto& t : copy.tracks)
        {
            t.clips.erase (std::remove_if (t.clips.begin(), t.clips.end(),
                                           [&clips] (const Clip& c) { return std::find (clips.begin(), clips.end(), c.id) == clips.end(); }),
                           t.clips.end());
            t.takeGroups.clear();
            t.muted = false;   // the selection decides, not the track's mute
            t.solo = false;
            t.monitor = InputMonitor::off;
            t.frozen = false;   // play the clips themselves, not a freeze of the whole track
            t.frozenStems.clear();
        }
        for (auto& c : copy.tracks)
            for (auto& clip : c.clips)
                clip.muted = false;
        copy.looper = {};
        copy.otherArrangements.clear();
        return copy;
    }

    // ---- Interactive Song Map (BL-4, ADR-0184) -------------------------------------------

    namespace
    {
        constexpr double sectionEps = 1.0e-6;

        struct CapturedClip
        {
            Clip clip;
            bool wasTrimmed = false;
        };

        struct CapturedChord
        {
            ChordSymbol chord;
            bool wasTrimmed = false;
        };

        struct CapturedLyric
        {
            LyricLine lyric;
            bool wasTrimmed = false;
        };

        struct SectionSnapshot
        {
            double lengthBeats = 0.0;
            std::map<Id, std::vector<CapturedClip>> trackClips;
            std::vector<CapturedChord> chords;
            std::vector<CapturedLyric> lyrics;
            std::vector<TempoPoint> tempoPoints;
            std::vector<KeyChange> keyChanges;
            std::vector<Marker> markers;
            std::map<Id, std::vector<AutomationPoint>> automationPoints;
        };

        void splitTrackClipsAtBeat (Project& p, Id trackId, double beat)
        {
            auto* track = p.findTrack (trackId);
            if (track == nullptr || ! track->holdsClips())
                return;
            std::vector<Id> crossing;
            for (const auto& c : track->clips)
                if (c.takeGroup == invalidId && c.startBeat < beat - sectionEps && c.endBeat() > beat + sectionEps)
                    crossing.push_back (c.id);
            for (const auto id : crossing)
                (void) p.splitClip (id, beat);
        }

        SectionSnapshot captureSection (const Project& p, double fromBeat, double toBeat)
        {
            SectionSnapshot snap;
            snap.lengthBeats = toBeat - fromBeat;

            for (const auto& t : p.tracks)
            {
                if (! t.holdsClips())
                    continue;
                std::vector<CapturedClip> clips;
                for (const auto& c : t.clips)
                {
                    if (c.takeGroup != invalidId)
                        continue;
                    if (c.endBeat() <= fromBeat + sectionEps || c.startBeat >= toBeat - sectionEps)
                        continue;
                    Clip copy = c;
                    const bool trimmed = (c.startBeat < fromBeat - sectionEps) || (c.endBeat() > toBeat + sectionEps);
                    if (! editing::trimTo (p, copy, fromBeat, toBeat))
                        continue;
                    copy.startBeat = std::max (0.0, copy.startBeat - fromBeat);
                    copy.takeGroup = invalidId;
                    copy.sourceTake = invalidId;
                    clips.push_back ({ std::move (copy), trimmed });
                }
                if (! clips.empty())
                    snap.trackClips.emplace (t.id, std::move (clips));
            }

            for (const auto& c : p.chords)
            {
                const auto end = c.beat + c.lengthBeats;
                if (end <= fromBeat + sectionEps || c.beat >= toBeat - sectionEps)
                    continue;
                const auto s = std::max (c.beat, fromBeat);
                const auto e = std::min (end, toBeat);
                if (e - s <= sectionEps)
                    continue;
                ChordSymbol copy = c;
                const bool trimmed = (c.beat < fromBeat - sectionEps) || (end > toBeat + sectionEps);
                copy.beat = std::max (0.0, s - fromBeat);
                copy.lengthBeats = e - s;
                snap.chords.push_back ({ std::move (copy), trimmed });
            }

            for (const auto& l : p.lyrics)
            {
                const auto end = l.beat + l.lengthBeats;
                if (end <= fromBeat + sectionEps || l.beat >= toBeat - sectionEps)
                    continue;
                const auto s = std::max (l.beat, fromBeat);
                const auto e = std::min (end, toBeat);
                if (e - s <= sectionEps)
                    continue;
                LyricLine copy = l;
                const bool trimmed = (l.beat < fromBeat - sectionEps) || (end > toBeat + sectionEps);
                copy.beat = std::max (0.0, s - fromBeat);
                copy.lengthBeats = e - s;
                snap.lyrics.push_back ({ std::move (copy), trimmed });
            }

            if (! p.tempoPoints.empty() && fromBeat <= sectionEps)
                snap.tempoPoints.push_back (TempoPoint { 0.0, p.bpm });
            for (const auto& tp : p.tempoPoints)
                if (tp.beat >= fromBeat - sectionEps && tp.beat < toBeat - sectionEps)
                    snap.tempoPoints.push_back (TempoPoint { std::max (0.0, tp.beat - fromBeat), tp.bpm });

            for (const auto& kc : p.keyChanges)
                if (kc.beat >= fromBeat - sectionEps && kc.beat < toBeat - sectionEps)
                {
                    KeyChange copy = kc;
                    copy.beat = std::max (0.0, kc.beat - fromBeat);
                    snap.keyChanges.push_back (std::move (copy));
                }

            for (const auto& m : p.markers)
                if (m.beat >= fromBeat - sectionEps && m.beat < toBeat - sectionEps)
                {
                    Marker copy = m;
                    copy.beat = std::max (0.0, m.beat - fromBeat);
                    snap.markers.push_back (std::move (copy));
                }

            for (const auto& lane : p.automation)
            {
                std::vector<AutomationPoint> pts;
                for (const auto& pt : lane.points)
                    if (pt.beat >= fromBeat - sectionEps && pt.beat < toBeat - sectionEps)
                    {
                        AutomationPoint copy = pt;
                        copy.beat = std::max (0.0, pt.beat - fromBeat);
                        pts.push_back (copy);
                    }
                if (! pts.empty())
                    snap.automationPoints.emplace (lane.id, std::move (pts));
            }

            return snap;
        }

        void openTimeGap (Project& p, double atBeat, double gapLen)
        {
            std::vector<Id> trackIds;
            trackIds.reserve (p.tracks.size());
            for (const auto& t : p.tracks)
                trackIds.push_back (t.id);
            for (const auto id : trackIds)
                splitTrackClipsAtBeat (p, id, atBeat);
            for (auto& t : p.tracks)
                shiftFrom (t, atBeat, gapLen);

            // Chords: split any crossing atBeat, then shift >= atBeat right by gapLen.
            std::vector<ChordSymbol> nextChords;
            nextChords.reserve (p.chords.size() + 1);
            for (const auto& c : p.chords)
            {
                const auto end = c.beat + c.lengthBeats;
                if (c.beat < atBeat - sectionEps && end > atBeat + sectionEps)
                {
                    ChordSymbol left = c;
                    left.lengthBeats = atBeat - c.beat;
                    nextChords.push_back (std::move (left));
                    if (nextChords.size() < Project::maxChords)
                    {
                        ChordSymbol right = c;
                        right.id = p.newId();
                        right.beat = atBeat + gapLen;
                        right.lengthBeats = end - atBeat;
                        nextChords.push_back (std::move (right));
                    }
                }
                else
                {
                    ChordSymbol copy = c;
                    if (copy.beat >= atBeat - sectionEps)
                        copy.beat += gapLen;
                    nextChords.push_back (std::move (copy));
                }
            }
            p.chords = std::move (nextChords);

            // Lyrics: split any crossing atBeat, then shift >= atBeat right by gapLen.
            std::vector<LyricLine> nextLyrics;
            nextLyrics.reserve (p.lyrics.size() + 1);
            for (const auto& l : p.lyrics)
            {
                const auto end = l.beat + l.lengthBeats;
                if (l.beat < atBeat - sectionEps && end > atBeat + sectionEps)
                {
                    LyricLine left = l;
                    left.lengthBeats = atBeat - l.beat;
                    nextLyrics.push_back (std::move (left));
                    if (nextLyrics.size() < Project::maxLyricLines)
                    {
                        LyricLine right = l;
                        right.id = p.newId();
                        right.beat = atBeat + gapLen;
                        right.lengthBeats = end - atBeat;
                        nextLyrics.push_back (std::move (right));
                    }
                }
                else
                {
                    LyricLine copy = l;
                    if (copy.beat >= atBeat - sectionEps)
                        copy.beat += gapLen;
                    nextLyrics.push_back (std::move (copy));
                }
            }
            p.lyrics = std::move (nextLyrics);

            // Tempo points: if opening at beat 0 while tempo changes exist, carry base bpm forward.
            if (atBeat <= sectionEps && ! p.tempoPoints.empty() && p.tempoPoints.size() < Project::maxTempoPoints)
                p.tempoPoints.insert (p.tempoPoints.begin(), TempoPoint { 0.0, p.bpm });
            for (auto& tp : p.tempoPoints)
                if (tp.beat >= atBeat - sectionEps)
                    tp.beat += gapLen;

            for (auto& kc : p.keyChanges)
                if (kc.beat >= atBeat - sectionEps)
                    kc.beat += gapLen;

            for (auto& m : p.markers)
                if (m.beat >= atBeat - sectionEps)
                    m.beat += gapLen;

            for (auto& lane : p.automation)
            {
                for (auto& pt : lane.points)
                    if (pt.beat >= atBeat - sectionEps)
                        pt.beat += gapLen;
                if (! lane.followsSong())   // a resized lane moves or stretches with the song (ADR-0222)
                {
                    if (lane.startBeat >= atBeat - sectionEps && lane.startBeat > sectionEps)
                        lane.startBeat += gapLen;
                    else if (lane.startBeat + lane.lengthBeats > atBeat + sectionEps)
                        lane.lengthBeats += gapLen;
                }
            }
        }

        void closeTimeRange (Project& p, double fromBeat, double toBeat)
        {
            const auto len = toBeat - fromBeat;

            std::vector<Id> trackIds;
            trackIds.reserve (p.tracks.size());
            for (const auto& t : p.tracks)
                trackIds.push_back (t.id);
            for (const auto id : trackIds)
            {
                splitTrackClipsAtBeat (p, id, fromBeat);
                splitTrackClipsAtBeat (p, id, toBeat);
            }

            for (auto& t : p.tracks)
            {
                t.clips.erase (std::remove_if (t.clips.begin(), t.clips.end(),
                                               [fromBeat, toBeat] (const Clip& c)
                                               {
                                                   return c.takeGroup == invalidId
                                                       && c.startBeat >= fromBeat - sectionEps
                                                       && c.startBeat < toBeat - sectionEps;
                                               }),
                               t.clips.end());
                for (auto& c : t.clips)
                    if (c.startBeat >= toBeat - sectionEps)
                        c.startBeat = std::max (0.0, c.startBeat - len);

                t.takeGroups.erase (std::remove_if (t.takeGroups.begin(), t.takeGroups.end(),
                                                    [fromBeat, toBeat] (const TakeGroup& g)
                                                    {
                                                        return g.fromBeat >= fromBeat - sectionEps
                                                            && g.toBeat <= toBeat + sectionEps;
                                                    }),
                                    t.takeGroups.end());
                for (auto& g : t.takeGroups)
                {
                    if (g.fromBeat < toBeat - sectionEps)
                        continue;
                    g.fromBeat = std::max (0.0, g.fromBeat - len);
                    g.toBeat = std::max (g.fromBeat, g.toBeat - len);
                    for (auto& seg : g.comp)
                    {
                        seg.fromBeat = std::max (0.0, seg.fromBeat - len);
                        seg.toBeat = std::max (seg.fromBeat, seg.toBeat - len);
                    }
                    for (auto& take : g.takes)
                        for (auto& c : take.clips)
                            c.startBeat = std::max (0.0, c.startBeat - len);
                }
            }

            // Chords: erase interior, trim edges, shift downstream left by len.
            std::vector<ChordSymbol> nextChords;
            nextChords.reserve (p.chords.size());
            for (const auto& c : p.chords)
            {
                const auto end = c.beat + c.lengthBeats;
                if (end <= fromBeat + sectionEps)
                {
                    nextChords.push_back (c);
                }
                else if (c.beat >= toBeat - sectionEps)
                {
                    ChordSymbol copy = c;
                    copy.beat = std::max (0.0, copy.beat - len);
                    nextChords.push_back (std::move (copy));
                }
                else
                {
                    const bool hasLeft = c.beat < fromBeat - sectionEps;
                    const bool hasRight = end > toBeat + sectionEps;
                    if (hasLeft)
                    {
                        ChordSymbol left = c;
                        left.lengthBeats = fromBeat - c.beat;
                        nextChords.push_back (std::move (left));
                    }
                    if (hasRight && nextChords.size() < Project::maxChords)
                    {
                        ChordSymbol right = c;
                        if (hasLeft)
                            right.id = p.newId();
                        right.beat = fromBeat;
                        right.lengthBeats = end - toBeat;
                        nextChords.push_back (std::move (right));
                    }
                }
            }
            p.chords = std::move (nextChords);

            // Lyrics: erase interior, trim edges, shift downstream left by len.
            std::vector<LyricLine> nextLyrics;
            nextLyrics.reserve (p.lyrics.size());
            for (const auto& l : p.lyrics)
            {
                const auto end = l.beat + l.lengthBeats;
                if (end <= fromBeat + sectionEps)
                {
                    nextLyrics.push_back (l);
                }
                else if (l.beat >= toBeat - sectionEps)
                {
                    LyricLine copy = l;
                    copy.beat = std::max (0.0, copy.beat - len);
                    nextLyrics.push_back (std::move (copy));
                }
                else
                {
                    const bool hasLeft = l.beat < fromBeat - sectionEps;
                    const bool hasRight = end > toBeat + sectionEps;
                    if (hasLeft)
                    {
                        LyricLine left = l;
                        left.lengthBeats = fromBeat - l.beat;
                        nextLyrics.push_back (std::move (left));
                    }
                    if (hasRight && nextLyrics.size() < Project::maxLyricLines)
                    {
                        LyricLine right = l;
                        if (hasLeft)
                            right.id = p.newId();
                        right.beat = fromBeat;
                        right.lengthBeats = end - toBeat;
                        nextLyrics.push_back (std::move (right));
                    }
                }
            }
            p.lyrics = std::move (nextLyrics);

            // Tempo points: remove inside [fromBeat, toBeat), shift >= toBeat left; a point landing on beat 0 updates p.bpm.
            std::vector<TempoPoint> nextTempo;
            nextTempo.reserve (p.tempoPoints.size());
            for (const auto& tp : p.tempoPoints)
            {
                if (tp.beat >= fromBeat - sectionEps && tp.beat < toBeat - sectionEps)
                    continue;
                TempoPoint copy = tp;
                if (copy.beat >= toBeat - sectionEps)
                    copy.beat = std::max (0.0, copy.beat - len);
                if (copy.beat <= sectionEps)
                    p.bpm = std::clamp (copy.bpm, 20.0, 999.0);
                else
                    nextTempo.push_back (copy);
            }
            p.tempoPoints = std::move (nextTempo);

            // Key changes: remove inside [fromBeat, toBeat), shift >= toBeat left, keep invariant beat > 0.
            std::vector<KeyChange> nextKeys;
            nextKeys.reserve (p.keyChanges.size());
            for (const auto& kc : p.keyChanges)
            {
                if (kc.beat >= fromBeat - sectionEps && kc.beat < toBeat - sectionEps)
                    continue;
                KeyChange copy = kc;
                if (copy.beat >= toBeat - sectionEps)
                    copy.beat = std::max (0.0, copy.beat - len);
                if (copy.beat > sectionEps)
                    nextKeys.push_back (std::move (copy));
            }
            p.keyChanges = std::move (nextKeys);

            // Markers
            p.markers.erase (std::remove_if (p.markers.begin(), p.markers.end(),
                                             [fromBeat, toBeat] (const Marker& m)
                                             { return m.beat >= fromBeat - sectionEps && m.beat < toBeat - sectionEps; }),
                             p.markers.end());
            for (auto& m : p.markers)
                if (m.beat >= toBeat - sectionEps)
                    m.beat = std::max (0.0, m.beat - len);

            // Automation lanes
            for (auto& lane : p.automation)
            {
                lane.points.erase (std::remove_if (lane.points.begin(), lane.points.end(),
                                                   [fromBeat, toBeat] (const AutomationPoint& pt)
                                                   { return pt.beat >= fromBeat - sectionEps && pt.beat < toBeat - sectionEps; }),
                                   lane.points.end());
                for (auto& pt : lane.points)
                    if (pt.beat >= toBeat - sectionEps)
                        pt.beat = std::max (0.0, pt.beat - len);
                if (! lane.followsSong())
                {
                    const auto closed = [fromBeat, toBeat, len] (double b) { return b >= toBeat ? b - len : std::min (b, fromBeat); };
                    const auto from = closed (lane.startBeat), to = closed (lane.startBeat + lane.lengthBeats);
                    setLaneSpan (lane, from, to);
                }
            }
        }

        void pasteSection (Project& p, const SectionSnapshot& snap, double atBeat, bool freshItemIds)
        {
            std::vector<Id> insertedClipIds;
            for (const auto& [trackId, clips] : snap.trackClips)
            {
                auto* track = p.findTrack (trackId);
                if (track == nullptr || ! track->holdsClips())
                    continue;
                for (const auto& entry : clips)
                {
                    Clip c = entry.clip;
                    if (freshItemIds || entry.wasTrimmed || c.id == invalidId)
                        c.id = p.newId();
                    c.startBeat = std::max (0.0, atBeat + c.startBeat);
                    insertedClipIds.push_back (c.id);
                    track->clips.push_back (std::move (c));
                }
                std::stable_sort (track->clips.begin(), track->clips.end(),
                                  [] (const Clip& a, const Clip& b) { return a.startBeat < b.startBeat; });
                p.updateTrackKind (*track);
            }
            if (freshItemIds && ! insertedClipIds.empty())
                regroupCopies (p, insertedClipIds);

            for (const auto& entry : snap.chords)
            {
                if (p.chords.size() >= Project::maxChords)
                    break;
                ChordSymbol c = entry.chord;
                if (freshItemIds || entry.wasTrimmed || c.id == invalidId)
                    c.id = p.newId();
                c.beat = std::max (0.0, atBeat + c.beat);
                p.chords.push_back (std::move (c));
            }
            std::stable_sort (p.chords.begin(), p.chords.end(),
                              [] (const ChordSymbol& a, const ChordSymbol& b) { return a.beat < b.beat; });

            for (const auto& entry : snap.lyrics)
            {
                if (p.lyrics.size() >= Project::maxLyricLines)
                    break;
                LyricLine l = entry.lyric;
                if (freshItemIds || entry.wasTrimmed || l.id == invalidId)
                    l.id = p.newId();
                l.beat = std::max (0.0, atBeat + l.beat);
                p.lyrics.push_back (std::move (l));
            }
            std::stable_sort (p.lyrics.begin(), p.lyrics.end(),
                              [] (const LyricLine& a, const LyricLine& b) { return a.beat < b.beat; });

            for (const auto& tp : snap.tempoPoints)
            {
                const auto dest = std::max (0.0, atBeat + tp.beat);
                const auto clampedBpm = std::clamp (tp.bpm, 20.0, 999.0);
                if (dest <= sectionEps)
                {
                    p.bpm = clampedBpm;
                }
                else
                {
                    auto it = std::find_if (p.tempoPoints.begin(), p.tempoPoints.end(),
                                            [dest] (const TempoPoint& x) { return std::abs (x.beat - dest) <= sectionEps; });
                    if (it != p.tempoPoints.end())
                        it->bpm = clampedBpm;
                    else if (p.tempoPoints.size() < Project::maxTempoPoints)
                        p.tempoPoints.push_back (TempoPoint { dest, clampedBpm });
                }
            }
            p.sortTempoPoints();
            // Remove redundant leading/duplicate tempo points that match the preceding tempo.
            {
                std::vector<TempoPoint> dedup;
                double curBpm = p.bpm;
                for (const auto& tp : p.tempoPoints)
                {
                    if (tp.beat <= sectionEps)
                        continue;
                    if (! dedup.empty() && std::abs (dedup.back().beat - tp.beat) <= sectionEps)
                    {
                        dedup.back().bpm = tp.bpm;
                        curBpm = tp.bpm;
                        continue;
                    }
                    if (std::abs (tp.bpm - curBpm) > 1.0e-6)
                    {
                        dedup.push_back (tp);
                        curBpm = tp.bpm;
                    }
                }
                p.tempoPoints = std::move (dedup);
            }

            for (const auto& kc : snap.keyChanges)
            {
                const auto dest = std::max (0.0, atBeat + kc.beat);
                if (dest <= sectionEps || p.keyChanges.size() >= Project::maxKeyChanges)
                    continue;
                KeyChange copy = kc;
                if (freshItemIds || copy.id == invalidId)
                    copy.id = p.newId();
                copy.beat = dest;
                p.keyChanges.push_back (std::move (copy));
            }
            std::stable_sort (p.keyChanges.begin(), p.keyChanges.end(),
                              [] (const KeyChange& a, const KeyChange& b) { return a.beat < b.beat; });

            for (const auto& m : snap.markers)
            {
                if (p.markers.size() >= Project::maxMarkers)
                    break;
                Marker copy = m;
                if (freshItemIds || copy.id == invalidId)
                    copy.id = p.newId();
                copy.beat = std::max (0.0, atBeat + copy.beat);
                p.markers.push_back (std::move (copy));
            }
            p.sortMarkers();

            for (const auto& [laneId, pts] : snap.automationPoints)
            {
                auto* lane = p.findLane (laneId);
                if (lane == nullptr)
                    continue;
                for (const auto& pt : pts)
                {
                    if (lane->points.size() >= AutomationLane::maxPoints)
                        break;
                    AutomationPoint copy = pt;
                    copy.beat = std::max (0.0, atBeat + copy.beat);
                    lane->points.push_back (copy);
                }
                lane->sortPoints();
            }
        }
    }

    std::vector<SongSection> songSections (const Project& p)
    {
        if (p.markers.empty())
            return {};

        auto sorted = p.markers;
        std::stable_sort (sorted.begin(), sorted.end(),
                          [] (const Marker& a, const Marker& b) { return a.beat < b.beat; });

        std::vector<Marker> uniqueMarkers;
        uniqueMarkers.reserve (sorted.size());
        for (const auto& m : sorted)
        {
            if (! std::isfinite (m.beat))
                continue;
            if (! uniqueMarkers.empty() && std::abs (m.beat - uniqueMarkers.back().beat) <= sectionEps)
                continue;
            uniqueMarkers.push_back (m);
        }
        if (uniqueMarkers.empty())
            return {};

        const auto bpb = std::max (1.0e-6, p.beatsPerBar());
        double songEnd = p.contentEndBeat();
        for (const auto& c : p.chords)
            songEnd = std::max (songEnd, c.beat + c.lengthBeats);
        for (const auto& l : p.lyrics)
            songEnd = std::max (songEnd, l.beat + l.lengthBeats);
        for (const auto& tp : p.tempoPoints)
            songEnd = std::max (songEnd, tp.beat + bpb);
        for (const auto& lane : p.automation)
            for (const auto& pt : lane.points)
                songEnd = std::max (songEnd, pt.beat);
        songEnd = roundUpToBar (p, songEnd);
        songEnd = std::max (songEnd, uniqueMarkers.back().beat + bpb);

        std::vector<SongSection> out;
        out.reserve (uniqueMarkers.size());
        for (size_t i = 0; i < uniqueMarkers.size(); ++i)
        {
            SongSection s;
            s.index = static_cast<int> (i);
            s.name = uniqueMarkers[i].name.empty() ? ("Section " + std::to_string (i + 1)) : uniqueMarkers[i].name;
            s.startBeat = std::max (0.0, uniqueMarkers[i].beat);
            s.endBeat = (i + 1 < uniqueMarkers.size()) ? std::max (s.startBeat, uniqueMarkers[i + 1].beat) : songEnd;
            out.push_back (std::move (s));
        }
        return out;
    }

    bool duplicateSection (Project& p, double fromBeat, double toBeat, double insertAtBeat)
    {
        if (! std::isfinite (fromBeat) || ! std::isfinite (toBeat) || ! std::isfinite (insertAtBeat))
            return false;
        if (fromBeat < -sectionEps || insertAtBeat < -sectionEps || toBeat - fromBeat <= sectionEps)
            return false;
        fromBeat = std::max (0.0, fromBeat);
        insertAtBeat = std::max (0.0, insertAtBeat);

        const auto snap = captureSection (p, fromBeat, toBeat);
        openTimeGap (p, insertAtBeat, snap.lengthBeats);
        pasteSection (p, snap, insertAtBeat, true);
        p.changed();
        return true;
    }

    bool moveSection (Project& p, double fromBeat, double toBeat, double destBeat)
    {
        if (! std::isfinite (fromBeat) || ! std::isfinite (toBeat) || ! std::isfinite (destBeat))
            return false;
        if (fromBeat < -sectionEps || destBeat < -sectionEps || toBeat - fromBeat <= sectionEps)
            return false;
        fromBeat = std::max (0.0, fromBeat);
        destBeat = std::max (0.0, destBeat);

        // Dropping onto the section's own span or edges is a no-op.
        if (destBeat >= fromBeat - sectionEps && destBeat <= toBeat + sectionEps)
            return false;

        const auto len = toBeat - fromBeat;
        const auto insertAt = std::max (0.0, destBeat > toBeat ? destBeat - len : destBeat);
        if (std::abs (insertAt - fromBeat) <= sectionEps)
            return false;

        const auto snap = captureSection (p, fromBeat, toBeat);
        closeTimeRange (p, fromBeat, toBeat);
        openTimeGap (p, insertAt, len);
        pasteSection (p, snap, insertAt, false);
        p.changed();
        return true;
    }
}
