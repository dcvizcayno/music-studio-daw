#include "ms/model/NoteTools.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <random>

namespace ms::model::notes
{
    namespace
    {
        bool chosen (const std::set<Id>& ids, const Note& n) { return ids.empty() || ids.count (n.id) > 0; }
        constexpr double epsilon = 1.0e-9;
    }

    int transpose (std::vector<Note>& list, const std::set<Id>& ids, int semitones)
    {
        int count = 0;
        for (const auto& n : list)
            if (chosen (ids, n))
            {
                if (n.key + semitones < 0 || n.key + semitones > 127)
                    return -1;
                ++count;
            }
        if (semitones == 0)
            return 0;
        for (auto& n : list)
            if (chosen (ids, n))
                n.key += semitones;
        return count;
    }

    int reverse (std::vector<Note>& list, const std::set<Id>& ids)
    {
        double from = 1.0e18, to = -1.0e18;
        int count = 0;
        for (const auto& n : list)
            if (chosen (ids, n))
            {
                from = std::min (from, n.startBeat);
                to = std::max (to, n.startBeat + n.lengthBeats);
                ++count;
            }
        if (count < 2)
            return 0;
        for (auto& n : list)
            if (chosen (ids, n))
                n.startBeat = std::max (0.0, from + to - (n.startBeat + n.lengthBeats));
        return count;
    }

    int legato (std::vector<Note>& list, const std::set<Id>& ids)
    {
        std::vector<double> starts;
        for (const auto& n : list)
            if (chosen (ids, n))
                starts.push_back (n.startBeat);
        std::sort (starts.begin(), starts.end());
        int count = 0;
        for (auto& n : list)
        {
            if (! chosen (ids, n))
                continue;
            const auto next = std::upper_bound (starts.begin(), starts.end(), n.startBeat + epsilon);
            if (next == starts.end())
                continue;
            const auto length = *next - n.startBeat;
            if (std::abs (length - n.lengthBeats) > epsilon)
            {
                n.lengthBeats = length;
                ++count;
            }
        }
        return count;
    }

    int swing (std::vector<Note>& list, const std::set<Id>& ids, double gridBeats, double amount)
    {
        if (gridBeats <= 0.0)
            return 0;
        amount = std::clamp (amount, 0.5, 0.75);
        const auto pair = 2.0 * gridBeats;
        const auto tolerance = gridBeats * 0.02;
        int count = 0;
        for (auto& n : list)
        {
            if (! chosen (ids, n))
                continue;
            const auto pairStart = std::floor ((n.startBeat + tolerance) / pair) * pair;
            const auto inPair = n.startBeat - pairStart;
            if (std::abs (inPair - gridBeats) > tolerance)
                continue;   // only notes on the offbeat (straight position) swing
            const auto target = pairStart + amount * pair;
            if (std::abs (target - n.startBeat) > epsilon)
            {
                // Keep the end where it was when the note would otherwise overlap its pair's end.
                const auto end = n.startBeat + n.lengthBeats;
                n.startBeat = target;
                if (end <= pairStart + pair + epsilon)
                    n.lengthBeats = std::max (1.0 / 64.0, std::min (n.lengthBeats, pairStart + pair - target));
                ++count;
            }
        }
        return count;
    }

    int humanize (std::vector<Note>& list, const std::set<Id>& ids, double timingBeats, float velocityAmount, std::uint32_t seed)
    {
        std::mt19937 rng (seed);
        std::uniform_real_distribution<double> unit (-1.0, 1.0);
        timingBeats = std::max (0.0, timingBeats);
        velocityAmount = std::max (0.0f, velocityAmount);
        int count = 0;
        for (auto& n : list)
        {
            if (! chosen (ids, n))
                continue;
            const auto dt = unit (rng) * timingBeats;
            const auto dv = static_cast<float> (unit (rng)) * velocityAmount;
            n.startBeat = std::max (0.0, n.startBeat + dt);
            n.velocity = std::clamp (n.velocity + dv, 0.01f, 1.0f);
            ++count;
        }
        return count;
    }

    // FL-style tools (ADR-0068) -------------------------------------------------------------
    namespace
    {
        constexpr double minPiece = 1.0 / 128.0;
        constexpr double chordTolerance = 1.0e-3;

        double clampUnit (double v) { return std::clamp (v, 0.0, 1.0); }

        /** Shapes 0..1 by a tension of -1..1: 0 is straight, positive bunches the early part up (it
            accelerates), negative the late part. */
        double shaped (double f, double tension)
        {
            f = clampUnit (f);
            tension = std::clamp (tension, -1.0, 1.0);
            if (std::abs (tension) < 1.0e-6)
                return f;
            const auto exponent = 1.0 + 3.0 * std::abs (tension);
            return tension > 0.0 ? 1.0 - std::pow (1.0 - f, exponent) : std::pow (f, exponent);
        }

        void removeIds (std::vector<Note>& list, const std::set<Id>& gone)
        {
            list.erase (std::remove_if (list.begin(), list.end(), [&gone] (const Note& n) { return gone.count (n.id) > 0; }), list.end());
        }
    }

    const char* propertyName (Property p) noexcept
    {
        switch (p)
        {
            case Property::velocity:  return "Velocity";
            case Property::pan:       return "Pan";
            case Property::release:   return "Release";
            case Property::finePitch: return "Fine pitch";
            case Property::modX:      return "Mod X";
            case Property::modY:      return "Mod Y";
        }
        return "Velocity";
    }

    float propertyDefault (Property p) noexcept { return p == Property::velocity ? 0.8f : 0.5f; }

    float get (const Note& n, Property p) noexcept
    {
        switch (p)
        {
            case Property::velocity:  return n.velocity;
            case Property::pan:       return n.pan;
            case Property::release:   return n.release;
            case Property::finePitch: return n.finePitch;
            case Property::modX:      return n.modX;
            case Property::modY:      return n.modY;
        }
        return n.velocity;
    }

    void set (Note& n, Property p, float v) noexcept
    {
        v = std::clamp (v, 0.0f, 1.0f);
        switch (p)
        {
            case Property::velocity:  n.velocity = std::max (0.01f, v); break;
            case Property::pan:       n.pan = v; break;
            case Property::release:   n.release = v; break;
            case Property::finePitch: n.finePitch = v; break;
            case Property::modX:      n.modX = v; break;
            case Property::modY:      n.modY = v; break;
        }
    }

    std::string propertyText (Property p, float v)
    {
        v = std::clamp (v, 0.0f, 1.0f);
        switch (p)
        {
            case Property::pan:
            {
                const auto pct = static_cast<int> (std::lround ((v - 0.5f) * 200.0f));
                return pct == 0 ? std::string ("centre") : (pct < 0 ? "L " + std::to_string (-pct) : "R " + std::to_string (pct)) + "%";
            }
            case Property::finePitch:
            {
                const auto cents = static_cast<int> (std::lround ((v - 0.5f) * 200.0f));
                return (cents > 0 ? "+" : "") + std::to_string (cents) + " ct";
            }
            case Property::modX: case Property::modY:
            {
                const auto pct = static_cast<int> (std::lround ((v - 0.5f) * 200.0f));
                return (pct > 0 ? "+" : "") + std::to_string (pct) + "%";
            }
            case Property::velocity: case Property::release:
                break;
        }
        return std::to_string (static_cast<int> (std::lround (v * 127.0f)));
    }

    std::vector<std::vector<size_t>> chords (const std::vector<Note>& list, const std::set<Id>& ids)
    {
        std::vector<size_t> order;
        for (size_t i = 0; i < list.size(); ++i)
            if (chosen (ids, list[i]))
                order.push_back (i);
        std::stable_sort (order.begin(), order.end(), [&list] (size_t a, size_t b)
        {
            if (std::abs (list[a].startBeat - list[b].startBeat) > chordTolerance)
                return list[a].startBeat < list[b].startBeat;
            return list[a].key < list[b].key;
        });
        std::vector<std::vector<size_t>> out;
        for (const auto i : order)
        {
            if (out.empty() || std::abs (list[out.back().front()].startBeat - list[i].startBeat) > chordTolerance)
                out.emplace_back();
            out.back().push_back (i);
        }
        return out;
    }

    int chop (std::vector<Note>& list, const std::set<Id>& ids, const std::vector<double>& rhythm, bool absolute, const IdSource& newId)
    {
        std::vector<double> pieces;
        for (const auto r : rhythm)
            if (r >= minPiece)
                pieces.push_back (r);
        if (pieces.empty())
            return 0;
        const auto cycle = std::accumulate (pieces.begin(), pieces.end(), 0.0);

        std::vector<Note> added;
        for (auto& n : list)
        {
            if (! chosen (ids, n))
                continue;
            const auto end = n.startBeat + n.lengthBeats;
            // Cut points: the rhythm laid from 0 (absolute) or from the note's start.
            const auto origin = absolute ? std::floor (n.startBeat / cycle) * cycle : n.startBeat;
            std::vector<double> cuts;
            double at = origin;
            for (size_t i = 0; at < end - minPiece && cuts.size() < 4096; ++i)
            {
                at += pieces[i % pieces.size()];
                if (at > n.startBeat + minPiece && at < end - minPiece)
                    cuts.push_back (at);
            }
            if (cuts.empty())
                continue;
            const auto original = n;
            n.lengthBeats = cuts.front() - n.startBeat;
            for (size_t c = 0; c < cuts.size(); ++c)
            {
                auto piece = original;
                piece.id = newId();
                piece.startBeat = cuts[c];
                piece.lengthBeats = (c + 1 < cuts.size() ? cuts[c + 1] : end) - cuts[c];
                piece.slide = false;   // a slide stays one gesture: only the first piece keeps it
                added.push_back (piece);
            }
        }
        list.insert (list.end(), added.begin(), added.end());
        return static_cast<int> (added.size());
    }

    int glue (std::vector<Note>& list, const std::set<Id>& ids)
    {
        std::map<std::pair<int, int>, std::vector<size_t>> byKey;
        for (size_t i = 0; i < list.size(); ++i)
            if (chosen (ids, list[i]) && ! list[i].slide)
                byKey[{ list[i].key, list[i].group }].push_back (i);
        std::set<Id> gone;
        for (auto& [key, indices] : byKey)
        {
            std::sort (indices.begin(), indices.end(), [&list] (size_t a, size_t b) { return list[a].startBeat < list[b].startBeat; });
            size_t keep = indices.front();
            for (size_t k = 1; k < indices.size(); ++k)
            {
                auto& first = list[keep];
                const auto& next = list[indices[k]];
                const auto firstEnd = first.startBeat + first.lengthBeats;
                if (next.startBeat <= firstEnd + 1.0e-6)
                {
                    first.lengthBeats = std::max (firstEnd, next.startBeat + next.lengthBeats) - first.startBeat;
                    gone.insert (next.id);
                }
                else
                    keep = indices[k];
            }
        }
        removeIds (list, gone);
        return static_cast<int> (gone.size());
    }

    int flip (std::vector<Note>& list, const std::set<Id>& ids, bool vertical)
    {
        if (! vertical)
            return reverse (list, ids);
        int lo = 127, hi = 0, count = 0;
        for (const auto& n : list)
            if (chosen (ids, n))
            {
                lo = std::min (lo, n.key);
                hi = std::max (hi, n.key);
                ++count;
            }
        if (count == 0 || lo == hi)
            return 0;
        for (auto& n : list)
            if (chosen (ids, n))
                n.key = lo + hi - n.key;
        return count;
    }

    int rotate (std::vector<Note>& list, const std::set<Id>& ids, double gridBeats, int steps, double beatsPerBar)
    {
        if (gridBeats <= 0.0 || steps == 0 || beatsPerBar <= 0.0)
            return 0;
        double from = 1.0e18, to = -1.0e18;
        int count = 0;
        for (const auto& n : list)
            if (chosen (ids, n))
            {
                from = std::min (from, n.startBeat);
                to = std::max (to, n.startBeat + std::max (n.lengthBeats, 1.0e-6));
                ++count;
            }
        if (count == 0)
            return 0;
        // The whole bars the notes cover.
        const auto regionStart = std::floor (from / beatsPerBar + 1.0e-9) * beatsPerBar;
        const auto regionEnd = std::max (regionStart + beatsPerBar, std::ceil (to / beatsPerBar - 1.0e-9) * beatsPerBar);
        const auto span = regionEnd - regionStart;
        const auto shift = gridBeats * static_cast<double> (steps);
        for (auto& n : list)
            if (chosen (ids, n))
            {
                auto offset = std::fmod (n.startBeat - regionStart + shift, span);
                if (offset < 0.0)
                    offset += span;
                if (span - offset < 1.0e-9)
                    offset = 0.0;
                n.startBeat = regionStart + offset;
            }
        return count;
    }

    const char* scaleKindName (ScaleKind k) noexcept
    {
        switch (k)
        {
            case ScaleKind::major:           return "Major";
            case ScaleKind::minor:           return "Natural minor";
            case ScaleKind::majorPentatonic: return "Major pentatonic";
            case ScaleKind::minorPentatonic: return "Minor pentatonic";
            case ScaleKind::blues:           return "Blues";
            case ScaleKind::harmonicMinor:   return "Harmonic minor";
            case ScaleKind::dorian:          return "Dorian";
            case ScaleKind::chromatic:       return "Chromatic";
        }
        return "Major";
    }

    const std::vector<int>& scaleIntervals (ScaleKind k)
    {
        static const std::vector<int> major { 0, 2, 4, 5, 7, 9, 11 }, minor { 0, 2, 3, 5, 7, 8, 10 },
            majorPenta { 0, 2, 4, 7, 9 }, minorPenta { 0, 3, 5, 7, 10 }, blues { 0, 3, 5, 6, 7, 10 },
            harmonic { 0, 2, 3, 5, 7, 8, 11 }, dorian { 0, 2, 3, 5, 7, 9, 10 }, chromatic { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
        switch (k)
        {
            case ScaleKind::major:           return major;
            case ScaleKind::minor:           return minor;
            case ScaleKind::majorPentatonic: return majorPenta;
            case ScaleKind::minorPentatonic: return minorPenta;
            case ScaleKind::blues:           return blues;
            case ScaleKind::harmonicMinor:   return harmonic;
            case ScaleKind::dorian:          return dorian;
            case ScaleKind::chromatic:       return chromatic;
        }
        return major;
    }

    int randomize (std::vector<Note>& list, const std::set<Id>& ids, const RandomizeSettings& s, const IdSource& newId)
    {
        int count = 0;
        std::set<Id> targets;   // the notes the levels apply to
        if (s.generate && s.toBeat > s.fromBeat && s.lengthBeats >= minPiece)
        {
            // Clear the chosen notes in the range, then write new ones on the grid.
            std::set<Id> gone;
            for (const auto& n : list)
                if (chosen (ids, n) && n.startBeat >= s.fromBeat - 1.0e-9 && n.startBeat < s.toBeat - 1.0e-9)
                    gone.insert (n.id);
            removeIds (list, gone);

            std::vector<int> pool;
            const auto base = std::clamp (s.octave + 1, 0, 10) * 12 + std::clamp (s.tonic, 0, 11);
            for (int o = 0; o < std::clamp (s.octaves, 1, 4); ++o)
                for (const auto i : scaleIntervals (s.scale))
                    if (const auto k = base + o * 12 + i; k >= 0 && k <= 127)
                        pool.push_back (k);
            if (pool.empty())
                return 0;

            std::mt19937 rng (s.seed);
            std::uniform_real_distribution<double> unit (0.0, 1.0);
            const auto population = clampUnit (s.population);
            const auto variation = std::clamp (s.variation, -1.0, 1.0);
            const auto stack = std::clamp (s.stack, 1, 4);
            std::vector<Note> made;
            for (double at = s.fromBeat; at < s.toBeat - 1.0e-9; at += s.lengthBeats)
            {
                if (unit (rng) >= population)
                    continue;
                // Lengths vary by whole grid steps (up to 4x longer, or down to a quarter).
                auto length = s.lengthBeats;
                if (std::abs (variation) > 1.0e-6)
                {
                    const auto r = unit (rng) * std::abs (variation);
                    length = variation > 0.0 ? s.lengthBeats * std::round (1.0 + r * 3.0) : s.lengthBeats / std::round (1.0 + r * 3.0);
                }
                length = std::min (length, s.toBeat - at);
                std::set<int> used;
                for (int k = 0; k < stack && static_cast<int> (used.size()) < static_cast<int> (pool.size()); ++k)
                {
                    int key = pool[static_cast<size_t> (unit (rng) * static_cast<double> (pool.size())) % pool.size()];
                    for (int guard = 0; used.count (key) > 0 && guard < 16; ++guard)
                        key = pool[static_cast<size_t> (unit (rng) * static_cast<double> (pool.size())) % pool.size()];
                    if (! used.insert (key).second)
                        continue;
                    Note n;
                    n.id = newId();
                    n.startBeat = at;
                    n.lengthBeats = length;
                    n.key = key;
                    n.velocity = 0.8f;
                    made.push_back (n);
                }
            }
            std::set<Id> madeIds;
            for (const auto& n : made)
                madeIds.insert (n.id);
            list.insert (list.end(), made.begin(), made.end());
            if (s.mergeSame)
            {
                glue (list, madeIds);
                std::set<Id> alive;
                for (const auto& n : list)
                    if (madeIds.count (n.id) > 0)
                        alive.insert (n.id);
                madeIds = std::move (alive);
            }
            count += static_cast<int> (madeIds.size());
            targets = madeIds;
        }
        else
        {
            for (const auto& n : list)
                if (chosen (ids, n))
                    targets.insert (n.id);
        }

        if (s.levels)
        {
            std::mt19937 rng (s.levelSeed);
            std::uniform_real_distribution<float> unit (0.0f, 1.0f);
            int changedLevels = 0;
            for (auto& n : list)
            {
                if (targets.count (n.id) == 0)
                    continue;
                bool touched = false;
                for (int p = 0; p < propertyCount; ++p)
                {
                    const auto amount = std::clamp (s.amount[p], -1.0f, 1.0f);
                    const auto r = unit (rng);   // drawn for every property, so one wheel never changes another's result
                    if (std::abs (amount) < 1.0e-4f)
                        continue;
                    const auto prop = static_cast<Property> (p);
                    const auto start = s.resetFirst ? propertyDefault (prop) : get (n, prop);
                    const auto delta = s.bipolar ? (r * 2.0f - 1.0f) * std::abs (amount) : r * amount;
                    set (n, prop, start + delta);
                    touched = true;
                }
                if (touched)
                    ++changedLevels;
            }
            if (! s.generate)
                count = changedLevels;
        }
        return count;
    }

    int arpeggiate (std::vector<Note>& list, const std::set<Id>& ids, const ArpSettings& s, const IdSource& newId)
    {
        if (s.stepBeats < minPiece)
            return 0;
        const auto octaves = std::clamp (s.octaves, 1, 4);
        const auto gate = std::clamp (s.gate, 0.05, 1.0);
        std::mt19937 rng (s.seed);
        std::set<Id> gone;
        std::vector<Note> made;
        for (const auto& chord : chords (list, ids))
        {
            if (chord.size() < 2 && octaves < 2)
                continue;
            const auto start = list[chord.front()].startBeat;
            double end = s.untilChordEnds ? 0.0 : 1.0e18;
            for (const auto i : chord)
                end = s.untilChordEnds ? std::max (end, start + list[i].lengthBeats) : std::min (end, start + list[i].lengthBeats);
            // The pitches in order: the chord (lowest first, or as listed) over the octave range.
            std::vector<size_t> source (chord.begin(), chord.end());
            if (s.direction == ArpSettings::Direction::asPlayed)
                std::sort (source.begin(), source.end());   // the order the notes were written in
            std::vector<std::pair<int, size_t>> up;   // key, source note
            for (int o = 0; o < octaves; ++o)
                for (const auto i : source)
                    if (const auto k = list[i].key + 12 * o; k <= 127)
                        up.emplace_back (k, i);
            if (up.empty())
                continue;
            std::vector<std::pair<int, size_t>> seq;
            using D = ArpSettings::Direction;
            switch (s.direction)
            {
                case D::up: case D::asPlayed: case D::random: seq = up; break;
                case D::down: seq.assign (up.rbegin(), up.rend()); break;
                case D::upDown:
                    seq = up;
                    for (size_t i = up.size() >= 2 ? up.size() - 2 : 0; i >= 1 && up.size() > 2; --i)
                        seq.push_back (up[i]);
                    break;
                case D::downUp:
                    seq.assign (up.rbegin(), up.rend());
                    for (size_t i = 1; i + 1 < up.size(); ++i)
                        seq.push_back (up[i]);
                    break;
            }
            size_t step = 0;
            for (double at = start; at < end - minPiece; at += s.stepBeats, ++step)
            {
                const auto& pick = s.direction == D::random ? seq[std::uniform_int_distribution<size_t> (0, seq.size() - 1) (rng)]
                                                            : seq[step % seq.size()];
                auto n = list[pick.second];
                n.id = newId();
                n.key = pick.first;
                n.startBeat = at;
                n.lengthBeats = std::max (minPiece, std::min (s.stepBeats * gate, end - at));
                n.slide = false;
                made.push_back (n);
            }
            for (const auto i : chord)
                gone.insert (list[i].id);
        }
        removeIds (list, gone);
        list.insert (list.end(), made.begin(), made.end());
        return static_cast<int> (made.size());
    }

    int strum (std::vector<Note>& list, const std::set<Id>& ids, const StrumSettings& s)
    {
        int count = 0, chordIndex = 0;
        for (const auto& chord : chords (list, ids))
        {
            if (chord.size() < 2)
                continue;   // single notes do not count for alternating either
            bool down = s.timeBeats < 0.0;
            if (s.alternate && (chordIndex % 2) == 1)
                down = ! down;
            ++chordIndex;
            std::vector<size_t> order (chord.begin(), chord.end());   // lowest key first
            if (down)
                std::reverse (order.begin(), order.end());
            const auto last = static_cast<double> (order.size() - 1);
            for (size_t k = 0; k < order.size(); ++k)
            {
                auto& n = list[order[k]];
                const auto f = static_cast<double> (k) / last;
                const auto offset = std::abs (s.timeBeats) * shaped (f, s.tension);
                const auto end = n.startBeat + n.lengthBeats;
                n.startBeat += offset;
                auto newEnd = s.preserveEnd ? end : end + offset;
                newEnd += s.endBeats * shaped (f, s.endTension);
                n.lengthBeats = std::max (minPiece, newEnd - n.startBeat);
                const auto v = static_cast<float> (shaped (f, s.velocityTension)) * std::clamp (s.velocityStep, -1.0f, 1.0f);
                n.velocity = std::clamp (n.velocity * (1.0f - v), 0.01f, 1.0f);
                if (offset > 1.0e-9 || std::abs (v) > 1.0e-6 || std::abs (s.endBeats) > 1.0e-9)
                    ++count;
            }
        }
        return count;
    }

    int flam (std::vector<Note>& list, const std::set<Id>& ids, const FlamSettings& s, const IdSource& newId)
    {
        const auto time = std::max (minPiece, s.timeBeats);
        std::vector<Note> made;
        for (auto& n : list)
        {
            if (! chosen (ids, n) || n.slide)
                continue;
            auto grace = n;
            grace.id = newId();
            grace.velocity = std::clamp (n.velocity * std::clamp (s.velocity, 0.0f, 1.0f), 0.01f, 1.0f);
            grace.lengthBeats = time;
            grace.porta = false;
            if (s.before)
            {
                if (n.startBeat < time - 1.0e-9)
                    continue;   // no room before the pattern start
                grace.startBeat = n.startBeat - time;
            }
            else
            {
                if (n.lengthBeats <= time + minPiece)
                    continue;
                n.startBeat += time;
                n.lengthBeats -= time;
            }
            made.push_back (grace);
        }
        list.insert (list.end(), made.begin(), made.end());
        return static_cast<int> (made.size());
    }

    int limit (std::vector<Note>& list, const std::set<Id>& ids, const LimitSettings& s)
    {
        const auto low = std::clamp (std::min (s.low, s.high), 0, 127), high = std::clamp (std::max (s.low, s.high), 0, 127);
        int count = 0, alternate = 0;
        for (auto& n : list)
        {
            if (! chosen (ids, n))
                continue;
            auto key = n.key;
            if (s.key && ! scale::inKey (key, *s.key))
            {
                const bool up = s.snapDirection == 1 || (s.snapDirection == 2 && (alternate++ % 2) == 1);
                key = scale::snapToKey (key, *s.key, up);
            }
            if (s.wrap)
            {
                // The lowest octave of the range that holds this pitch class.
                auto k = low + (((key - low) % 12) + 12) % 12;
                if (k <= high)
                    key = k;
            }
            else
            {
                while (key > high && key - 12 >= 0)
                    key -= 12;
                while (key < low && key + 12 <= 127)
                    key += 12;
            }
            key = std::clamp (key, low, high);   // a range narrower than an octave may still miss the pitch class
            if (key != n.key)
            {
                n.key = key;
                ++count;
            }
        }
        return count;
    }

    int scaleLevels (std::vector<Note>& list, const std::set<Id>& ids, const LevelSettings& s)
    {
        int count = 0;
        const auto tension = std::clamp (s.tension, -1.0f, 1.0f);
        const auto exponent = std::pow (4.0f, -tension);   // tension 1: v^0.25 lifts quiet values; -1: v^4
        for (auto& n : list)
        {
            if (! chosen (ids, n))
                continue;
            auto v = get (n, s.property);
            if (s.invert)
                v = 1.0f - v;
            v = std::pow (std::clamp (v, 0.0f, 1.0f), exponent);
            v = v * std::clamp (s.multiply, 0.0f, 2.0f) + std::clamp (s.offset, -1.0f, 1.0f);
            const auto before = get (n, s.property);
            set (n, s.property, v);
            if (std::abs (get (n, s.property) - before) > 1.0e-6f)
                ++count;
        }
        return count;
    }

    namespace
    {
        float wave (LfoSettings::Shape shape, double phase) noexcept
        {
            phase -= std::floor (phase);
            switch (shape)
            {
                case LfoSettings::Shape::sine:     return static_cast<float> (std::sin (phase * 2.0 * 3.14159265358979));
                case LfoSettings::Shape::triangle: return static_cast<float> (phase < 0.25 ? phase * 4.0 : phase < 0.75 ? 2.0 - phase * 4.0 : phase * 4.0 - 4.0);
                case LfoSettings::Shape::square:   return phase < 0.5 ? 1.0f : -1.0f;
                case LfoSettings::Shape::saw:      return static_cast<float> (phase * 2.0 - 1.0);
            }
            return 0.0f;
        }

        /** Cycles completed between fromBeat and beat, with the period gliding to the end period. */
        double lfoCycles (const LfoSettings& s, double beat) noexcept
        {
            const auto span = std::max (1.0e-9, s.toBeat - s.fromBeat);
            const auto p0 = std::max (1.0 / 64.0, s.periodBeats);
            const auto p1 = s.toEnd ? std::max (1.0 / 64.0, s.endPeriodBeats) : p0;
            const auto x = std::clamp (beat - s.fromBeat, 0.0, span);
            if (std::abs (p1 - p0) < 1.0e-9)
                return x / p0;
            // Frequency glides linearly from 1/p0 to 1/p1: the integral of it.
            const auto f0 = 1.0 / p0, f1 = 1.0 / p1;
            return f0 * x + (f1 - f0) * x * x / (2.0 * span);
        }
    }

    float lfoValue (const LfoSettings& s, double beat) noexcept
    {
        const auto span = std::max (1.0e-9, s.toBeat - s.fromBeat);
        const auto t = static_cast<float> (std::clamp ((beat - s.fromBeat) / span, 0.0, 1.0));
        const auto centre = s.toEnd ? s.value + (s.endValue - s.value) * t : s.value;
        const auto range = s.toEnd ? s.range + (s.endRange - s.range) * t : s.range;
        const auto w = wave (s.shape, lfoCycles (s, beat) + static_cast<double> (s.phase));
        return std::clamp (centre + 0.5f * range * w, 0.0f, 1.0f);
    }

    std::vector<ControlPoint> lfoPoints (const LfoSettings& s, double stepBeats)
    {
        std::vector<ControlPoint> out;
        if (stepBeats <= 0.0 || s.toBeat <= s.fromBeat)
            return out;
        for (double b = s.fromBeat; b < s.toBeat - 1.0e-9 && out.size() < 100000; b += stepBeats)
            out.push_back ({ b, lfoValue (s, b) });
        return out;
    }

    int lfoNotes (std::vector<Note>& list, const std::set<Id>& ids, Property p, const LfoSettings& s)
    {
        int count = 0;
        for (auto& n : list)
            if (chosen (ids, n) && n.startBeat >= s.fromBeat - 1.0e-9 && n.startBeat < s.toBeat - 1.0e-9)
            {
                set (n, p, lfoValue (s, n.startBeat));
                ++count;
            }
        return count;
    }

    const std::vector<ChordShape>& chordShapes()
    {
        static const std::vector<ChordShape> shapes {
            { "Major", { 0, 4, 7 } }, { "Minor", { 0, 3, 7 } }, { "Power (5)", { 0, 7, 12 } }, { "Sus2", { 0, 2, 7 } },
            { "Sus4", { 0, 5, 7 } }, { "Diminished", { 0, 3, 6 } }, { "Augmented", { 0, 4, 8 } }, { "6", { 0, 4, 7, 9 } },
            { "Minor 6", { 0, 3, 7, 9 } }, { "7", { 0, 4, 7, 10 } }, { "Major 7", { 0, 4, 7, 11 } }, { "Minor 7", { 0, 3, 7, 10 } },
            { "Minor 7 flat 5", { 0, 3, 6, 10 } }, { "Diminished 7", { 0, 3, 6, 9 } }, { "Add 9", { 0, 4, 7, 14 } },
            { "9", { 0, 4, 7, 10, 14 } }, { "Major 9", { 0, 4, 7, 11, 14 } }, { "Minor 9", { 0, 3, 7, 10, 14 } },
            { "11", { 0, 4, 7, 10, 14, 17 } }, { "13", { 0, 4, 7, 10, 14, 21 } } };
        return shapes;
    }

    std::vector<int> stampKeys (const ChordShape& shape, int clickedKey, bool topDown)
    {
        std::vector<int> out;
        if (shape.intervals.empty())
            return out;
        const auto root = topDown ? clickedKey - shape.intervals.back() : clickedKey;
        for (const auto i : shape.intervals)
        {
            auto k = root + i;
            while (k < 0) k += 12;
            while (k > 127) k -= 12;
            if (std::find (out.begin(), out.end(), k) == out.end())
                out.push_back (k);
        }
        std::sort (out.begin(), out.end());
        return out;
    }

    const std::vector<Progression>& progressions()
    {
        // Degrees work in major and minor alike: in a minor key 0 5 2 6 is i VI III VII.
        static const std::vector<Progression> list {
            { "I V vi IV", { 0, 4, 5, 3 } }, { "vi IV I V", { 5, 3, 0, 4 } }, { "I vi IV V", { 0, 5, 3, 4 } },
            { "I IV V IV", { 0, 3, 4, 3 } }, { "ii V I I", { 1, 4, 0, 0 } }, { "I IV vi V", { 0, 3, 5, 4 } },
            { "I iii IV V", { 0, 2, 3, 4 } }, { "IV I V vi", { 3, 0, 4, 5 } }, { "i VI III VII (minor)", { 0, 5, 2, 6 } },
            { "i iv v i (minor)", { 0, 3, 4, 0 } }, { "i VII VI VII (minor)", { 0, 6, 5, 6 } }, { "i iv VII III (minor)", { 0, 3, 6, 2 } } };
        return list;
    }

    std::vector<Note> progression (scale::SongKey key, const ProgressionSettings& s, const IdSource& newId)
    {
        std::vector<Note> out;
        if (s.degrees.empty() || s.chordBeats < minPiece)
            return out;
        const auto count = std::clamp (s.notes, 3, 5);
        std::vector<int> previous;
        double at = s.fromBeat;
        for (const auto degree : s.degrees)
        {
            const auto d = ((degree % 7) + 7) % 7;
            auto chord = scale::chordOnDegree (d, key, s.nearKey, count);
            if (s.voiceLead && ! previous.empty())
            {
                // Try each inversion (and octave) and keep the one whose notes move least.
                const auto centre = std::accumulate (previous.begin(), previous.end(), 0) / static_cast<int> (previous.size());
                std::vector<int> best = chord;
                int bestCost = 1 << 30;
                auto candidate = chord;
                for (size_t inv = 0; inv < chord.size(); ++inv)
                {
                    for (int shift = -24; shift <= 24; shift += 12)
                    {
                        std::vector<int> c;
                        for (const auto k : candidate)
                            c.push_back (k + shift);
                        if (c.front() < 0 || c.back() > 127)
                            continue;
                        int cost = 0;
                        for (size_t i = 0; i < c.size(); ++i)
                            cost += std::abs (c[i] - (i < previous.size() ? previous[i] : previous.back()));
                        const auto mid = std::accumulate (c.begin(), c.end(), 0) / static_cast<int> (c.size());
                        cost += std::abs (mid - centre);
                        if (cost < bestCost)
                        {
                            bestCost = cost;
                            best = c;
                        }
                    }
                    // Next inversion: the lowest note up an octave.
                    std::rotate (candidate.begin(), candidate.begin() + 1, candidate.end());
                    candidate.back() += 12;
                }
                chord = best;
            }
            std::sort (chord.begin(), chord.end());
            previous = chord;
            for (const auto k : chord)
            {
                Note n;
                n.id = newId();
                n.startBeat = at;
                n.lengthBeats = s.chordBeats;
                n.key = std::clamp (k, 0, 127);
                n.velocity = s.velocity;
                out.push_back (n);
            }
            if (s.bass)
            {
                // The chord's root, an octave below its lowest note.
                const auto rootPc = (key.tonic + scale::intervals (key.mode)[static_cast<size_t> (d)]) % 12;
                auto bass = chord.front() - 12;
                while (((bass % 12) + 12) % 12 != rootPc)
                    --bass;
                if (bass >= 0)
                {
                    Note n;
                    n.id = newId();
                    n.startBeat = at;
                    n.lengthBeats = s.chordBeats;
                    n.key = bass;
                    n.velocity = s.velocity;
                    out.push_back (n);
                }
            }
            at += s.chordBeats;
        }
        return out;
    }

    std::vector<Note> riff (scale::SongKey key, const RiffSettings& s, const IdSource& newId)
    {
        std::vector<Note> out;
        if (s.degrees.empty() || s.chordBeats < minPiece || s.stepBeats < minPiece)
            return out;
        std::mt19937 rng (s.seed);
        std::uniform_real_distribution<double> unit (0.0, 1.0);
        const auto base = std::clamp (s.octave + 1, 0, 9) * 12 + key.tonic;
        // The key's notes over two octaves from the riff's tonic.
        std::vector<int> pool;
        for (int o = 0; o < 2; ++o)
            for (const auto i : scale::intervals (key.mode))
                if (const auto k = base + o * 12 + i; k <= 127)
                    pool.push_back (k);
        if (pool.empty())
            return out;
        size_t at = pool.size() / 3;   // start low in the range
        const auto total = s.chordBeats * static_cast<double> (s.degrees.size());
        const auto stepsPerBeat = std::max (1.0, std::round (1.0 / s.stepBeats));
        for (double b = 0.0; b < total - 1.0e-9; b += s.stepBeats)
        {
            const auto stepIndex = static_cast<long> (std::llround (b / s.stepBeats));
            const bool strong = std::abs (b - std::round (b)) < 1.0e-6;   // on a beat
            if (unit (rng) >= (strong ? std::min (1.0, s.density + 0.25) : s.density))
                continue;
            const auto degree = ((s.degrees[static_cast<size_t> (b / s.chordBeats) % s.degrees.size()] % 7) + 7) % 7;
            if (strong && unit (rng) < s.chordToneBias)
            {
                // Nearest chord tone (root, third or fifth of the chord on this degree).
                const int tones[] { degree, (degree + 2) % 7, (degree + 4) % 7 };
                size_t best = at;
                int bestDistance = 1 << 30;
                for (size_t i = 0; i < pool.size(); ++i)
                    for (const auto t : tones)
                        if (static_cast<int> (i % 7) == t && std::abs (static_cast<int> (i) - static_cast<int> (at)) < bestDistance)
                        {
                            bestDistance = std::abs (static_cast<int> (i) - static_cast<int> (at));
                            best = i;
                        }
                at = best;
            }
            else
            {
                // Mostly steps, sometimes a leap of a third.
                const auto r = unit (rng);
                const int move = r < 0.35 ? -1 : r < 0.7 ? 1 : r < 0.85 ? -2 : 2;
                at = static_cast<size_t> (std::clamp (static_cast<int> (at) + move, 0, static_cast<int> (pool.size()) - 1));
            }
            Note n;
            n.id = newId();
            n.startBeat = s.fromBeat + b;
            n.lengthBeats = s.stepBeats;
            n.key = pool[at];
            n.velocity = strong ? 0.85f : (stepIndex % static_cast<long> (stepsPerBeat) == static_cast<long> (stepsPerBeat) / 2 ? 0.72f : 0.62f);
            out.push_back (n);
        }
        return out;
    }
}
