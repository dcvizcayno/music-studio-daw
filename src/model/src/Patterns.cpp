#include "ms/model/Patterns.h"

#include <algorithm>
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
}
