#include "ms/model/Editing.h"
#include "ms/model/Takes.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace ms::model::editing
{
    namespace
    {
        constexpr double eps = 1.0e-9;
        constexpr double minPart = 1.0 / 64.0;

        bool isCompPiece (const Clip& c) noexcept { return c.takeGroup != invalidId; }

        /** Seconds per beat where the clip starts (slip moves contents at that tempo). */
        double secondsPerBeatAt (const Project& p, double beat) noexcept { return 60.0 / p.tempoAt (beat); }
    }

    bool trimTo (const Project& p, Clip& clip, double fromBeat, double toBeat)
    {
        const auto start = std::max (clip.startBeat, fromBeat);
        const auto end = std::min (clip.endBeat(), toBeat);
        if (end - start < minPart)
            return false;

        const auto cutLeft = start - clip.startBeat;
        const auto cutRight = clip.endBeat() - end;
        if (cutLeft > eps)
        {
            if (clip.kind == ClipKind::audio)
            {
                clip.audioOffsetSeconds += p.secondsBetween (clip.startBeat, start);
                clip.fadeInBeats = 0.0;
            }
            else
            {
                const auto* pattern = p.findPattern (clip.patternId);
                const auto length = pattern != nullptr ? pattern->lengthBeats() : 0.0;
                clip.patternOffsetBeats = length > 0.0 ? std::fmod (clip.patternOffsetBeats + cutLeft, length) : clip.patternOffsetBeats + cutLeft;
            }
        }
        if (cutRight > eps && clip.kind == ClipKind::audio)
            clip.fadeOutBeats = 0.0;
        clip.startBeat = start;
        clip.lengthBeats = end - start;
        clip.clampFades();
        return true;
    }

    int splitAtEdges (Project& p, const Range& r)
    {
        if (! r.valid())
            return 0;
        int cuts = 0;
        for (const auto trackId : r.tracks)
            for (const auto edge : { r.fromBeat, r.toBeat })
            {
                auto* track = p.findTrack (trackId);
                if (track == nullptr)
                    break;
                std::vector<Id> crossing;
                for (const auto& c : track->clips)
                    if (! isCompPiece (c) && c.startBeat < edge - eps && c.endBeat() > edge + eps)
                        crossing.push_back (c.id);
                for (const auto id : crossing)
                    if (p.splitClip (id, edge) != invalidId)
                        ++cuts;
            }
        return cuts;
    }

    Clipboard copy (const Project& p, const Range& r)
    {
        Clipboard board;
        if (! r.valid())
            return board;
        board.lengthBeats = r.length();
        for (const auto trackId : r.tracks)
        {
            std::vector<Clip> row;
            const auto it = std::find_if (p.tracks.begin(), p.tracks.end(), [trackId] (const Track& t) { return t.id == trackId; });
            if (it != p.tracks.end())
                for (auto c : it->clips)
                    if (! isCompPiece (c) && trimTo (p, c, r.fromBeat, r.toBeat))
                    {
                        c.startBeat -= r.fromBeat;
                        row.push_back (std::move (c));
                    }
            board.rows.push_back (std::move (row));
        }
        return board;
    }

    int erase (Project& p, const Range& r, bool ripple)
    {
        if (! r.valid())
            return 0;
        int touched = 0;
        for (const auto trackId : r.tracks)
        {
            auto* track = p.findTrack (trackId);
            if (track == nullptr)
                continue;
            std::vector<Clip> kept;
            for (auto& c : track->clips)
            {
                if (isCompPiece (c) || c.endBeat() <= r.fromBeat + eps || c.startBeat >= r.toBeat - eps)
                {
                    kept.push_back (c);
                    continue;
                }
                ++touched;
                // Keep the parts outside the range.
                auto left = c, right = c;
                const bool leftKept = trimTo (p, left, c.startBeat, r.fromBeat);
                if (leftKept)
                    kept.push_back (left);
                if (trimTo (p, right, r.toBeat, c.endBeat()))
                {
                    right.id = leftKept ? p.newId() : c.id;
                    kept.push_back (right);
                }
            }
            if (ripple)
                for (auto& c : kept)
                    if (! isCompPiece (c) && c.startBeat >= r.toBeat - eps)
                        c.startBeat -= r.length();
            track->clips = std::move (kept);
        }
        p.changed();
        return touched;
    }

    std::vector<Id> paste (Project& p, const Clipboard& board, const std::vector<Id>& tracks, double atBeat, bool replace)
    {
        std::vector<Id> added;
        if (board.empty() || tracks.empty())
            return added;
        atBeat = std::max (0.0, atBeat);
        const auto rows = std::min (board.rows.size(), tracks.size());
        Range target { atBeat, atBeat + board.lengthBeats, { tracks.begin(), tracks.begin() + static_cast<std::ptrdiff_t> (rows) } };
        if (replace)
            erase (p, target, false);
        for (size_t i = 0; i < rows; ++i)
        {
            auto* track = p.findTrack (tracks[i]);
            if (track == nullptr || ! track->holdsClips())
                continue;   // folders and bus tracks hold no clips
            for (auto c : board.rows[i])
            {
                if (c.kind == ClipKind::pattern && p.findPattern (c.patternId) == nullptr)
                    continue;   // the pattern was deleted since the copy
                if (c.kind == ClipKind::automation && p.findAutomationClip (c.automationId) == nullptr)
                    continue;
                c.id = p.newId();
                c.startBeat += atBeat;
                track->clips.push_back (c);
                added.push_back (c.id);
            }
            p.updateTrackKind (*track);
        }
        p.changed();
        return added;
    }

    Clipboard copyClips (const Project& p, const std::vector<Id>& clips)
    {
        Clipboard board;
        int firstRow = -1, lastRow = -1;
        double start = 1.0e12, end = 0.0;
        for (size_t i = 0; i < p.tracks.size(); ++i)
            for (const auto& c : p.tracks[i].clips)
                if (! isCompPiece (c) && std::find (clips.begin(), clips.end(), c.id) != clips.end())
                {
                    if (firstRow < 0) firstRow = static_cast<int> (i);
                    lastRow = static_cast<int> (i);
                    start = std::min (start, c.startBeat);
                    end = std::max (end, c.endBeat());
                }
        if (firstRow < 0)
            return board;
        board.lengthBeats = end - start;
        for (int i = firstRow; i <= lastRow; ++i)
        {
            std::vector<Clip> row;
            for (auto c : p.tracks[static_cast<size_t> (i)].clips)
                if (! isCompPiece (c) && std::find (clips.begin(), clips.end(), c.id) != clips.end())
                {
                    c.startBeat -= start;
                    row.push_back (std::move (c));
                }
            board.rows.push_back (std::move (row));
        }
        return board;
    }

    void removeClips (Project& p, const std::vector<Id>& clips, bool ripple)
    {
        const std::set<Id> doomed (clips.begin(), clips.end());
        for (auto& track : p.tracks)
        {
            std::vector<std::pair<double, double>> gaps;   // (end of removed clip, its length)
            std::vector<Clip> kept;
            for (const auto& c : track.clips)
            {
                if (doomed.count (c.id) != 0 && ! isCompPiece (c))
                    gaps.emplace_back (c.endBeat(), c.lengthBeats);
                else
                    kept.push_back (c);
            }
            if (gaps.empty())
                continue;
            if (ripple)
                for (auto& c : kept)
                {
                    if (isCompPiece (c))
                        continue;
                    double shift = 0.0;
                    for (const auto& [end, length] : gaps)
                        if (c.startBeat >= end - eps)
                            shift += length;
                    c.startBeat = std::max (0.0, c.startBeat - shift);
                }
            track.clips = std::move (kept);
        }
        p.changed();
    }

    double nudge (Project& p, const std::vector<Id>& clips, double delta)
    {
        double earliest = 1.0e12;
        std::vector<Clip*> moving;
        for (const auto id : clips)
            if (auto* c = p.findClip (id); c != nullptr && ! isCompPiece (*c))
            {
                moving.push_back (c);
                earliest = std::min (earliest, c->startBeat);
            }
        if (moving.empty())
            return 0.0;
        delta = std::max (delta, -earliest);
        for (auto* c : moving)
            c->startBeat += delta;
        p.changed();
        return delta;
    }

    std::vector<Id> duplicate (Project& p, const std::vector<Id>& clips)
    {
        double start = 1.0e12, end = 0.0;
        std::vector<std::pair<Id, Clip>> copies;   // (track, clip)
        for (auto& track : p.tracks)
            for (const auto& c : track.clips)
                if (! isCompPiece (c) && std::find (clips.begin(), clips.end(), c.id) != clips.end())
                {
                    start = std::min (start, c.startBeat);
                    end = std::max (end, c.endBeat());
                    copies.emplace_back (track.id, c);
                }
        std::vector<Id> added;
        const auto shift = end - start;
        for (auto& [trackId, c] : copies)
        {
            c.id = p.newId();
            c.startBeat += shift;
            p.findTrack (trackId)->clips.push_back (c);
            added.push_back (c.id);
        }
        if (! added.empty())
            p.changed();
        return added;
    }

    std::vector<Id> clipsFrom (const Project& p, double beat)
    {
        std::vector<Id> ids;
        for (const auto& t : p.tracks)
            for (const auto& c : t.clips)
                if (! isCompPiece (c) && c.startBeat >= beat - eps)
                    ids.push_back (c.id);
        return ids;
    }

    std::vector<Id> allClips (const Project& p)
    {
        return clipsFrom (p, 0.0);
    }

    std::vector<Id> tracksBetween (const Project& p, int a, int b)
    {
        std::vector<Id> ids;
        const auto n = static_cast<int> (p.tracks.size());
        a = std::clamp (a, 0, n - 1);
        b = std::clamp (b, 0, n - 1);
        for (int i = std::min (a, b); i <= std::max (a, b) && n > 0; ++i)
            ids.push_back (p.tracks[static_cast<size_t> (i)].id);
        return ids;
    }

    std::vector<Crossfade> autoCrossfades (const std::vector<Clip>& clips)
    {
        std::vector<Crossfade> out (clips.size());
        for (size_t a = 0; a < clips.size(); ++a)
        {
            const auto& first = clips[a];
            if (first.kind != ClipKind::audio || ! first.crossfade)
                continue;
            for (size_t b = 0; b < clips.size(); ++b)
            {
                const auto& second = clips[b];
                if (a == b || second.kind != ClipKind::audio || ! second.crossfade)
                    continue;
                // `second` starts strictly inside `first` and ends after it.
                if (second.startBeat <= first.startBeat + eps || second.startBeat >= first.endBeat() - eps
                    || second.endBeat() <= first.endBeat() + eps)
                    continue;
                const auto overlap = first.endBeat() - second.startBeat;
                out[a].outBeats = std::max (out[a].outBeats, overlap);
                out[b].inBeats = std::max (out[b].inBeats, overlap);
            }
        }
        return out;
    }

    double maxLengthBeats (const Project& p, const Clip& clip, double sourceSeconds)
    {
        if (clip.kind != ClipKind::audio || clip.loop || sourceSeconds <= 0.0)
            return std::numeric_limits<double>::infinity();
        return std::max (minPart, p.beatsForSeconds (clip.startBeat, sourceSeconds - std::max (0.0, clip.audioOffsetSeconds)));
    }

    double trimStart (const Project& p, Clip& clip, double newStart)
    {
        const auto end = clip.endBeat();
        newStart = std::clamp (newStart, 0.0, end - minPart);
        if (clip.kind == ClipKind::audio && ! clip.loop)
            newStart = std::max (newStart, p.beatAt (p.secondsAt (clip.startBeat) - std::max (0.0, clip.audioOffsetSeconds)));
        const auto delta = newStart - clip.startBeat;
        if (std::abs (delta) < eps)
            return clip.startBeat;

        if (clip.kind == ClipKind::audio)
        {
            clip.audioOffsetSeconds += p.secondsBetween (clip.startBeat, newStart);
            if (clip.audioOffsetSeconds < 0.0 && ! clip.loop)
                clip.audioOffsetSeconds = 0.0;
        }
        else
        {
            const auto* pattern = p.findPattern (clip.patternId);
            const auto length = pattern != nullptr ? pattern->lengthBeats() : 0.0;
            if (length > 0.0)
            {
                clip.patternOffsetBeats = std::fmod (clip.patternOffsetBeats + delta, length);
                if (clip.patternOffsetBeats < 0.0)
                    clip.patternOffsetBeats += length;
            }
        }
        clip.startBeat = newStart;
        clip.lengthBeats = end - newStart;
        clip.clampFades();
        return newStart;
    }

    double slip (const Project& p, Clip& clip, double deltaBeats, double sourceSeconds)
    {
        if (clip.kind == ClipKind::audio)
        {
            const auto spb = secondsPerBeatAt (p, clip.startBeat);
            auto offset = clip.audioOffsetSeconds - deltaBeats * spb;
            if (clip.loop && sourceSeconds > 0.0)
            {
                offset = std::fmod (offset, sourceSeconds);
                if (offset < 0.0)
                    offset += sourceSeconds;
            }
            else
            {
                // The clip window has to stay inside the file: [0, file length - clip length].
                const auto most = sourceSeconds > 0.0 ? std::max (0.0, sourceSeconds - p.secondsBetween (clip.startBeat, clip.endBeat()))
                                                      : std::numeric_limits<double>::infinity();
                offset = std::clamp (offset, 0.0, most);
            }
            const auto applied = (clip.audioOffsetSeconds - offset) / spb;
            clip.audioOffsetSeconds = offset;
            return applied;
        }

        const auto* pattern = p.findPattern (clip.patternId);
        const auto length = pattern != nullptr ? pattern->lengthBeats() : 0.0;
        if (length <= 0.0)
            return 0.0;
        auto offset = std::fmod (clip.patternOffsetBeats - deltaBeats, length);
        if (offset < 0.0)
            offset += length;
        clip.patternOffsetBeats = offset;
        return deltaBeats;
    }

    int shiftTrackAudioSeconds (Project& p, Id targetTrackId, double advanceSeconds)
    {
        auto* track = p.findTrack (targetTrackId);
        if (track == nullptr || track->kind != TrackKind::audio)
            return 0;

        auto shiftClip = [&p, advanceSeconds] (Clip& clip) -> bool
        {
            if (clip.kind != ClipKind::audio)
                return false;
            if (std::abs (advanceSeconds) <= 1.0e-12)
                return true;

            const double oldStartSec = p.secondsAt (clip.startBeat);
            const double oldEndSec = p.secondsAt (clip.endBeat());
            const double newStartSec = oldStartSec - advanceSeconds;
            const double newEndSec = std::max (1.0e-4, oldEndSec - advanceSeconds);

            if (newStartSec >= 0.0)
            {
                clip.startBeat = p.beatAt (newStartSec);
                clip.lengthBeats = std::max (minPart, p.beatAt (std::max (newStartSec + 1.0e-4, newEndSec)) - clip.startBeat);
            }
            else
            {
                // Advancing past song start clamps startBeat at 0 and advances audioOffsetSeconds
                // by the clipped head so fileTime(t) = offset + (t - start) shifts by exact advanceSeconds.
                clip.startBeat = 0.0;
                clip.audioOffsetSeconds += (-newStartSec);
                clip.lengthBeats = std::max (minPart, p.beatAt (newEndSec));
            }
            clip.clampFades();
            return true;
        };

        int shifted = 0;
        for (auto& clip : track->clips)
        {
            if (isCompPiece (clip))
                continue;
            if (shiftClip (clip))
                ++shifted;
        }
        for (auto& group : track->takeGroups)
        {
            for (auto& take : group.takes)
                for (auto& clip : take.clips)
                    if (shiftClip (clip))
                        ++shifted;
            rebuildComp (p, targetTrackId, group.id);
        }
        return shifted;
    }

    bool applyPhaseAlignCorrection (Project& p, Id referenceTrackId, Id targetTrackId,
                                    double advanceSeconds, bool invertPolarity)
    {
        if (referenceTrackId == invalidId || targetTrackId == invalidId || referenceTrackId == targetTrackId)
            return false;
        const auto* refTrack = p.findTrack (referenceTrackId);
        auto* tgtTrack = p.findTrack (targetTrackId);
        if (refTrack == nullptr || tgtTrack == nullptr
            || refTrack->kind != TrackKind::audio || tgtTrack->kind != TrackKind::audio)
            return false;

        // Reference track and any linked channels stay strictly fixed; only Target B's clips
        // and its own mixer channel polarity are updated. `delayMs` is never touched so no
        // duplicate delay compensation can accumulate.
        (void) shiftTrackAudioSeconds (p, targetTrackId, advanceSeconds);

        const int ch = tgtTrack->mixerChannel;
        if (ch >= 0 && ch < static_cast<int> (p.mixer.size()))
            p.mixer[static_cast<size_t> (ch)].invertPolarity = invertPolarity;
        return true;
    }
}
