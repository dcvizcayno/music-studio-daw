#include "ms/model/Patterns.h"
#include "ms/model/Arrangements.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <set>

namespace ms::model::patterns
{
    bool isEmpty (const Pattern& p) noexcept
    {
        for (const auto& [instrument, lane] : p.steps)
            if (std::any_of (lane.begin(), lane.end(), [] (std::uint8_t v) { return v != 0; }))
                return false;
        for (const auto& [instrument, notes] : p.notes)
            if (! notes.empty())
                return false;
        for (const auto& [instrument, lanes] : p.controls)
            for (const auto& [lane, points] : lanes)
                if (! points.empty())
                    return false;
        return true;
    }

    Id neighbour (const Project& song, Id current, int direction) noexcept
    {
        const auto& list = song.patterns;
        const auto it = std::find_if (list.begin(), list.end(), [current] (const Pattern& p) { return p.id == current; });
        if (it == list.end())
            return list.empty() ? invalidId : list.front().id;
        const auto index = static_cast<long> (it - list.begin()) + (direction >= 0 ? 1 : -1);
        if (index < 0 || index >= static_cast<long> (list.size()))
            return invalidId;
        return list[static_cast<size_t> (index)].id;
    }

    Id nextEmpty (Project& song, Id current)
    {
        const auto& list = song.patterns;
        const auto it = std::find_if (list.begin(), list.end(), [current] (const Pattern& p) { return p.id == current; });
        for (auto next = it == list.end() ? list.begin() : std::next (it); next != list.end(); ++next)
            if (isEmpty (*next))
                return next->id;

        std::set<std::string> names;
        for (const auto& p : list)
            names.insert (p.name);
        auto number = list.size() + 1;
        while (names.count ("Pattern " + std::to_string (number)) > 0)
            ++number;
        return song.addPattern ("Pattern " + std::to_string (number));
    }

    namespace
    {
        void setSteps (Pattern& p, int steps)
        {
            p.lengthSteps = std::clamp (steps, 1, maxPatternSteps);
            for (auto& [inst, lane] : p.steps)
                lane.resize (static_cast<size_t> (p.lengthSteps), 0);
        }
    }

    bool hasSteps (const Pattern& p) noexcept
    {
        for (const auto& [inst, lane] : p.steps)
            for (const auto v : lane)
                if (v != 0)
                    return true;
        return false;
    }

    bool followLength (Project& song, Id patternId, double beats)
    {
        auto* p = song.findPattern (patternId);
        if (p == nullptr || ! std::isfinite (beats) || beats <= 0.0 || hasSteps (*p))
            return false;
        const auto wanted = std::ceil (beats / beatsPerStep - 1.0e-6);
        const auto old = p->lengthSteps;
        if (isEmpty (*p))
        {
            setSteps (*p, static_cast<int> (std::min (wanted, static_cast<double> (maxPatternSteps))));
            return p->lengthSteps != old;
        }
        if (old <= 0 || wanted <= old)
            return false;
        const auto repeats = std::ceil (wanted / old);
        if (repeats * old > maxPatternSteps)
            return false;

        const auto length = p->lengthBeats();
        const auto count = static_cast<int> (repeats);
        for (auto& [inst, list] : p->notes)
        {
            const auto first = list;
            for (auto& n : list)
            {
                if (n.startBeat >= length)
                    n.muted = true;   // never heard until now
                else
                    n.lengthBeats = std::min (n.lengthBeats, length - n.startBeat);
            }
            for (int r = 1; r < count; ++r)
                for (auto n : first)
                    if (n.startBeat < length)
                    {
                        n.id = song.newId();
                        n.lengthBeats = std::min (n.lengthBeats, length - n.startBeat);
                        n.startBeat += r * length;
                        list.push_back (n);
                    }
            std::stable_sort (list.begin(), list.end(), [] (const Note& a, const Note& b) { return a.startBeat < b.startBeat; });
        }
        for (auto& [inst, lanes] : p->controls)
            for (auto& [cc, points] : lanes)
            {
                std::erase_if (points, [length] (const ControlPoint& c) { return c.beat >= length; });
                const auto first = points;
                for (int r = 1; r < count; ++r)
                    for (auto c : first)
                    {
                        c.beat += r * length;
                        points.push_back (c);
                    }
            }
        setSteps (*p, old * count);
        return true;
    }

    void growForRecording (Project& song, Id patternId, double lastStart, double lastEnd)
    {
        auto* p = song.findPattern (patternId);
        if (p == nullptr)
            return;
        const auto bar = p->timeSigNumerator > 0 && p->timeSigDenominator > 0 ? 4.0 * p->timeSigNumerator / p->timeSigDenominator
                                                                             : song.beatsPerBar();
        // A last note let go a hair into the next bar does not add an empty bar.
        const auto bars = std::max (std::floor (lastStart / bar + 1.0e-9) + 1.0, std::ceil ((lastEnd - 0.25) / bar - 1.0e-9));
        const auto steps = static_cast<int> (std::min (std::ceil (bars * bar / beatsPerStep - 1.0e-6), static_cast<double> (maxPatternSteps)));
        if (steps <= p->lengthSteps)
            return;
        setSteps (*p, steps);

        Clip* only = nullptr;
        Track* on = nullptr;
        int uses = 0;
        for (auto& t : song.tracks)
        {
            for (auto& c : t.clips)
                if (c.kind == ClipKind::pattern && c.patternId == patternId)
                {
                    ++uses;
                    only = &c;
                    on = &t;
                }
            for (const auto& g : t.takeGroups)
                for (const auto& take : g.takes)
                    for (const auto& c : take.clips)
                        if (c.kind == ClipKind::pattern && c.patternId == patternId)
                            uses += 2;   // the comp decides what plays
        }
        if (uses != 1 || only->patternOffsetBeats != 0.0)
            return;
        auto end = only->startBeat + p->lengthBeats();
        for (const auto& c : on->clips)
            if (c.id != only->id && c.startBeat >= only->endBeat() - 1.0e-6)
                end = std::min (end, c.startBeat);
        only->lengthBeats = std::max (only->lengthBeats, end - only->startBeat);
    }

    Project playOnly (const Project& song, Id patternId)
    {
        Project out = song;
        out.clearListeners();
        out.tracks.clear();
        out.automation.clear();
        out.tempoPoints.clear();
        out.video.reset();
        out.markers.clear();

        const auto* pattern = song.findPattern (patternId);
        if (pattern == nullptr)
            return out;

        Track track;
        track.id = out.newId();
        track.name = "Pattern mode";
        track.kind = TrackKind::midi;
        track.mixerChannel = 0;
        Clip clip;
        clip.id = out.newId();
        clip.kind = ClipKind::pattern;
        clip.patternId = patternId;
        clip.startBeat = 0.0;
        clip.lengthBeats = pattern->lengthBeats();
        track.clips.push_back (clip);
        out.tracks.push_back (std::move (track));

        out.loopEnabled = true;
        out.loopStartBeat = 0.0;
        out.loopEndBeat = pattern->lengthBeats();
        return out;
    }

    Id trackPlaying (const Project& song, Id patternId, Id preferred) noexcept
    {
        const auto plays = [patternId] (const Track& t)
        {
            return std::any_of (t.clips.begin(), t.clips.end(), [patternId] (const Clip& c)
            {
                return c.kind == ClipKind::pattern && c.patternId == patternId;
            });
        };
        if (patternId == invalidId)
            return invalidId;
        if (const auto* t = song.findTrack (preferred); t != nullptr && plays (*t))
            return preferred;
        for (const auto& t : song.tracks)
            if (plays (t))
                return t.id;
        return invalidId;
    }

    Id instrumentWithNotes (const Project& song, Id patternId, Id preferred) noexcept
    {
        const auto* p = song.findPattern (patternId);
        if (p == nullptr)
            return invalidId;
        const auto hasNotes = [p] (Id instrument)
        {
            const auto it = p->notes.find (instrument);
            return it != p->notes.end() && ! it->second.empty();
        };
        if (preferred != invalidId && hasNotes (preferred))
            return preferred;
        for (const auto& i : song.instruments)
            if (hasNotes (i.id))
                return i.id;
        return invalidId;
    }

    // ------------------------------------------------------------ Membership (ADR-0204)

    bool hasData (const Pattern& p, Id instrument) noexcept
    {
        if (const auto it = p.steps.find (instrument); it != p.steps.end())
            if (std::any_of (it->second.begin(), it->second.end(), [] (std::uint8_t v) { return v != 0; }))
                return true;
        if (const auto it = p.notes.find (instrument); it != p.notes.end() && ! it->second.empty())
            return true;
        if (const auto it = p.controls.find (instrument); it != p.controls.end())
            for (const auto& [lane, points] : it->second)
                if (! points.empty())
                    return true;
        return false;
    }

    std::vector<Id> visibleInstruments (const Project& song, Id patternId)
    {
        std::vector<Id> out;
        const auto* p = song.findPattern (patternId);
        if (p == nullptr)
            return out;
        const std::set<Id> members = p->members ? std::set<Id> (p->members->begin(), p->members->end()) : std::set<Id> {};
        for (const auto& inst : song.instruments)
            if (! p->members || members.count (inst.id) > 0 || hasData (*p, inst.id))
                out.push_back (inst.id);
        return out;
    }

    int materialiseLegacy (Project& song, Id except)
    {
        int changed = 0;
        for (auto& p : song.patterns)
        {
            if (p.members)
                continue;
            std::vector<Id> ids;
            for (const auto& inst : song.instruments)
                if (inst.id != except || hasData (p, inst.id))
                    ids.push_back (inst.id);
            p.members = std::move (ids);
            ++changed;
        }
        return changed;
    }

    bool addMember (Project& song, Id patternId, Id instrument)
    {
        auto* p = song.findPattern (patternId);
        if (p == nullptr || song.findInstrument (instrument) == nullptr)
            return false;
        if (! p->members)
            (void) materialiseLegacy (song, instrument);
        p = song.findPattern (patternId);
        if (std::find (p->members->begin(), p->members->end(), instrument) != p->members->end())
            return false;
        p->members->push_back (instrument);
        return true;
    }

    RemoveResult removeMember (Project& song, Id patternId, Id instrument)
    {
        auto* p = song.findPattern (patternId);
        if (p == nullptr || song.findInstrument (instrument) == nullptr)
            return RemoveResult::missing;
        if (hasData (*p, instrument))
            return RemoveResult::hasData;
        if (! p->members)
            (void) materialiseLegacy (song);
        p = song.findPattern (patternId);
        auto& m = *p->members;
        const auto before = m.size();
        m.erase (std::remove (m.begin(), m.end(), instrument), m.end());
        return m.size() == before ? RemoveResult::notMember : RemoveResult::removed;
    }

    std::string moveRows (Project& song, Id from, Id to, const std::vector<Id>& ids)
    {
        auto* src = song.findPattern (from);
        auto* dst = song.findPattern (to);
        if (! src || ! dst || from == to || ids.empty())
            return "Choose another pattern and at least one instrument.";
        const auto visible = visibleInstruments (song, from);
        const std::set<Id> unique (ids.begin(), ids.end());
        for (const auto id : unique)
        {
            if (std::find (visible.begin(), visible.end(), id) == visible.end())
                return "Select instruments in the current pattern.";
            if (hasData (*dst, id))
                return "The destination already has music for a selected instrument. Nothing moved.";
            for (const auto& a : song.lyricAlignments)
                if (a.instrument == id && a.pattern == from && a.clip != invalidId)
                    return "Detach the clip-specific lyric alignment before moving this row.";
        }
        (void) materialiseLegacy (song);
        for (const auto id : unique)
        {
            if (hasData (*src, id))
                dst->lengthSteps = std::max (dst->lengthSteps, src->lengthSteps);
            auto transfer = [id] (auto& source, auto& target)
            {
                if (auto node = source.extract (id); ! node.empty())
                {
                    target.erase (id);
                    target.insert (std::move (node));
                }
            };
            transfer (src->steps, dst->steps);
            transfer (src->notes, dst->notes);
            transfer (src->controls, dst->controls);
            (void) addMember (song, to, id);
            (void) removeMember (song, from, id);
            for (auto& part : song.chordParts)
                if (part.instrument == id && part.pattern == from) part.pattern = to;
            for (auto& a : song.lyricAlignments)
                if (a.instrument == id && a.pattern == from) a.pattern = to;
        }
        return {};
    }

    std::string deletePattern (Project& song, Id id, int confirmedClips)
    {
        if (song.patterns.size() <= 1 || ! song.findPattern (id))
            return "Keep at least one pattern.";
        auto matches = [id] (const Clip& c) { return c.kind == ClipKind::pattern && c.patternId == id; };
        int regular = 0;
        for (const auto& track : song.tracks)
            for (const auto& clip : track.clips)
                if (matches (clip) && clip.takeGroup == invalidId) ++regular;
        if (regular != confirmedClips || regular != arrangements::patternUses (song, id))
            return "Check other arrangements, launcher slots and takes before deleting this pattern.";
        for (auto& track : song.tracks)
            std::erase_if (track.clips, matches);
        arrangements::forEachTrack (song, [id] (Track& t)
        {
            if (t.lockedPattern == id) t.lockedPattern = invalidId;
        });
        std::erase_if (song.chordParts, [id] (const auto& part) { return part.pattern == id; });
        std::erase_if (song.lyricAlignments, [id] (const auto& a) { return a.pattern == id; });
        std::erase_if (song.patterns, [id] (const auto& p) { return p.id == id; });
        return {};
    }

    Id addEmptyPattern (Project& song, std::string name)
    {
        if (name.empty())
            name = "Pattern " + std::to_string (song.patterns.size() + 1);
        const auto id = song.addPattern (std::move (name));
        if (auto* p = song.findPattern (id))
            p->members = std::vector<Id> {};
        return id;
    }

    Id clonePattern (Project& song, Id patternId)
    {
        const auto* src = song.findPattern (patternId);
        if (src == nullptr)
            return invalidId;
        Pattern copy = *src;
        copy.id = song.newId();
        for (auto& [inst, notes] : copy.notes)
            for (auto& n : notes)
                n.id = song.newId();
        // "<name> #2", the next free number.
        std::string base = src->name;
        if (const auto hash = base.rfind (" #"); hash != std::string::npos
            && hash + 2 < base.size() && std::all_of (base.begin() + static_cast<long> (hash) + 2, base.end(), [] (char c) { return c >= '0' && c <= '9'; }))
            base = base.substr (0, hash);
        for (int n = 2;; ++n)
        {
            const auto candidate = base + " #" + std::to_string (n);
            if (std::none_of (song.patterns.begin(), song.patterns.end(), [&] (const Pattern& p) { return p.name == candidate; }))
            {
                copy.name = candidate;
                break;
            }
        }
        const auto it = std::find_if (song.patterns.begin(), song.patterns.end(), [patternId] (const Pattern& p) { return p.id == patternId; });
        const auto id = copy.id;
        song.patterns.insert (std::next (it), std::move (copy));
        return id;
    }

    // ------------------------------------------------------------ Role families (ADR-0204)

    const char* familyId (RoleFamily f) noexcept
    {
        switch (f)
        {
            case RoleFamily::drums:  return "drums";
            case RoleFamily::bass:   return "bass";
            case RoleFamily::keys:   return "keys";
            case RoleFamily::guitar: return "guitar";
            case RoleFamily::vocals: return "vocals";
            case RoleFamily::other:  return "other";
            case RoleFamily::none:   break;
        }
        return "";
    }

    const char* familyName (RoleFamily f) noexcept
    {
        switch (f)
        {
            case RoleFamily::drums:  return "Drums";
            case RoleFamily::bass:   return "Bass";
            case RoleFamily::keys:   return "Keys";
            case RoleFamily::guitar: return "Guitar";
            case RoleFamily::vocals: return "Vocals";
            case RoleFamily::other:  return "Other";
            case RoleFamily::none:   break;
        }
        return "None";
    }

    const char* familyPatternName (RoleFamily f) noexcept
    {
        switch (f)
        {
            case RoleFamily::drums:  return "Drums";
            case RoleFamily::bass:   return "Bass";
            case RoleFamily::keys:   return "Keys and Pianos";
            case RoleFamily::guitar: return "Guitars";
            case RoleFamily::vocals: return "Vocals";
            case RoleFamily::other:  return "Other";
            case RoleFamily::none:   break;
        }
        return "";
    }

    RoleFamily familyFromId (std::string_view id) noexcept
    {
        for (const auto f : { RoleFamily::drums, RoleFamily::bass, RoleFamily::keys, RoleFamily::guitar, RoleFamily::vocals, RoleFamily::other })
            if (id == familyId (f))
                return f;
        return RoleFamily::none;
    }

    RoleFamily familyOf (roles::Role r) noexcept
    {
        using R = roles::Role;
        switch (roles::broadRole (r))
        {
            case R::kick: case R::snare: case R::hiHat: case R::openHat: case R::toms: case R::cymbals: case R::ride:
            case R::clap: case R::percussion: case R::drumBus: case R::room:
                return RoleFamily::drums;
            case R::bass: case R::sub: case R::synthBass:
                return RoleFamily::bass;
            case R::piano: case R::keys: case R::organ:
                return RoleFamily::keys;
            case R::acousticGuitar: case R::electricGuitar: case R::leadGuitar:
                return RoleFamily::guitar;
            case R::leadVocal: case R::backingVocal:
                return RoleFamily::vocals;
            case R::pad: case R::synthLead: case R::pluck: case R::strings: case R::brass: case R::woodwind: case R::fx:
                return RoleFamily::other;
            case R::none:
                break;
        }
        return RoleFamily::none;
    }

    RoleFamily soundFamily (const Instrument& inst, RoleRules rules) noexcept
    {
        // Ambiguous groups (pads, leads, strings ...) count as no clear family, so they never redirect.
        auto clear = [] (RoleFamily f) { return f == RoleFamily::other ? RoleFamily::none : f; };
        if (inst.kind != InstrumentKind::plugin && inst.kind != InstrumentKind::sampler)
            if (const auto f = clear (familyOf (roles::guessFromInstrument (inst, rules))); f != RoleFamily::none)
                return f;
        return clear (familyOf (roles::guessFromName (inst.name, rules)));
    }

    DestinationCheck checkDestination (const Project& song, Id targetPattern, RoleFamily sound)
    {
        DestinationCheck c;
        c.sound = sound;
        const auto* target = song.findPattern (targetPattern);
        c.target = target != nullptr ? familyFromId (target->role) : RoleFamily::none;
        if (sound == RoleFamily::none || sound == RoleFamily::other || c.target == RoleFamily::none || c.target == sound)
            return c;
        c.verdict = DestinationCheck::Verdict::mismatch;
        for (const auto& p : song.patterns)
            if (familyFromId (p.role) == sound)
                c.suggestions.push_back (p.id);
        return c;
    }

    std::string mismatchText (std::string_view soundName, const DestinationCheck& c)
    {
        std::string family = familyName (c.sound);
        for (auto& ch : family)
            ch = static_cast<char> (std::tolower (static_cast<unsigned char> (ch)));
        return std::string (soundName) + " is a " + family + " sound. You selected " + familyName (c.target) + ".";
    }
}
