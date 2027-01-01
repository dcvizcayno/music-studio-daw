#include <ms/model/NoteShape.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <random>

namespace ms::model::notes
{
    namespace
    {
        constexpr double epsilon = 1.0e-9;
        constexpr double sameStart = 1.0e-3;      // notes this close start together, as in chords()
        constexpr double shortest = 1.0 / 64.0;

        bool isChosen (const std::set<Id>& ids, const Note& n) { return ids.empty() || ids.count (n.id) > 0; }

        /** The first start in a sorted list that is later than `beat`, or nothing. */
        std::optional<double> nextAfter (const std::vector<double>& starts, double beat)
        {
            const auto it = std::upper_bound (starts.begin(), starts.end(), beat + sameStart);
            return it == starts.end() ? std::nullopt : std::optional<double> (*it);
        }

        void moveInTime (Note& n, const NoteShape& s)
        {
            const auto grid = s.gridBeats;
            const auto strength = std::clamp (s.strength, 0.0, 1.0);
            const auto swing = std::clamp (s.swing, 0.5, 0.75);
            if (grid <= 0.0 || (strength <= 0.0 && swing <= 0.5))
                return;
            // A start exactly between two lines goes to the earlier one, so a note swung to 75% still
            // belongs to its own offbeat.
            const auto line = std::max (0.0, std::ceil (n.startBeat / grid - 0.5 - 1.0e-6));
            const bool offbeat = std::fmod (line, 2.0) > 0.5;
            const auto end = n.startBeat + n.lengthBeats;
            auto start = n.startBeat + (line * grid - n.startBeat) * strength;
            if (offbeat)
                start += (swing - 0.5) * 2.0 * grid;
            if (s.endBeat > 0.0)   // the same limit whatever the length, so a chord stays together
                start = std::min (start, std::max (n.startBeat, s.endBeat - std::max (shortest, grid * 0.5)));
            start = std::max (0.0, start);
            // A late offbeat does not run into the next beat when it did not before.
            const auto pairEnd = (line + 1.0) * grid;
            if (offbeat && swing > 0.5 && end <= pairEnd + epsilon)
                n.lengthBeats = std::max (std::min (shortest, n.lengthBeats), std::min (n.lengthBeats, pairEnd - start));
            if (s.endBeat > 0.0 && end <= s.endBeat + epsilon)   // a note that ended inside the pattern still does
                n.lengthBeats = std::min (n.lengthBeats, std::max (std::min (shortest, n.lengthBeats), s.endBeat - start));
            n.startBeat = start;
        }
    }

    int shape (std::vector<Note>& list, const std::set<Id>& ids, const NoteShape& s)
    {
        const auto before = list;

        for (auto& n : list)
            if (isChosen (ids, n))
            {
                if (s.velocityAll)
                    n.velocity = std::clamp (*s.velocityAll, 0.01f, 1.0f);
                if (s.velocityOffset != 0.0f)   // NOLINT: exactly "not moved"
                    n.velocity = std::clamp (n.velocity + s.velocityOffset, 0.01f, 1.0f);
                moveInTime (n, s);
            }

        const auto length = std::clamp (s.length, 0.1, 2.0);
        const auto variation = std::clamp (s.variation, 0.0, 1.0);
        const auto gap = std::max (0.0, s.gapBeats);
        const bool clears = s.stopAtNext || gap > 0.0;
        if (s.untilNext || std::abs (length - 1.0) > epsilon || variation > 0.0 || clears)
        {
            std::vector<double> starts, allStarts;
            std::map<int, std::vector<double>> sameKey;
            for (const auto& n : list)
            {
                allStarts.push_back (n.startBeat);
                sameKey[n.key].push_back (n.startBeat);
                if (isChosen (ids, n))
                    starts.push_back (n.startBeat);
            }
            std::sort (starts.begin(), starts.end());
            if (starts.empty() || starts.back() - starts.front() <= sameStart)
            {
                starts = allStarts;   // one note or one chord: the notes around it say where the next one is
                std::sort (starts.begin(), starts.end());
            }
            for (auto& [key, list2] : sameKey)
                std::sort (list2.begin(), list2.end());

            std::mt19937 rng (s.seed);
            std::uniform_real_distribution<double> unit (0.0, 1.0);
            for (auto& n : list)
            {
                if (! isChosen (ids, n))
                    continue;
                const auto next = nextAfter (starts, n.startBeat);
                const auto own = n.lengthBeats;
                auto l = (s.untilNext && next ? *next - n.startBeat : own) * length;
                if (const auto r = unit (rng); variation > 0.0)
                    l *= 1.0 - variation * r;
                if (clears && next)
                    l = std::min (l, *next - n.startBeat - gap);
                if (l > own)
                {
                    // Growing stops at the next note of the same key (it would cut that one off) and at the pattern's end.
                    if (const auto again = nextAfter (sameKey[n.key], n.startBeat))
                        l = std::min (l, std::max (own, *again - n.startBeat));
                    if (s.endBeat > 0.0)
                        l = std::min (l, std::max (own, s.endBeat - n.startBeat));
                }
                n.lengthBeats = std::max (std::min (shortest, own), l);
            }
        }

        int count = 0;
        for (size_t i = 0; i < list.size(); ++i)
            count += std::abs (list[i].startBeat - before[i].startBeat) > epsilon || std::abs (list[i].lengthBeats - before[i].lengthBeats) > epsilon
                             || list[i].velocity != before[i].velocity ? 1 : 0;   // NOLINT: any change counts
        return count;
    }

    VelocityRange velocityRange (const std::vector<Note>& list, const std::set<Id>& ids) noexcept
    {
        VelocityRange r;
        double sum = 0.0;
        for (const auto& n : list)
        {
            if (! isChosen (ids, n))
                continue;
            r.lowest = r.count == 0 ? n.velocity : std::min (r.lowest, n.velocity);
            r.highest = std::max (r.highest, n.velocity);
            sum += static_cast<double> (n.velocity);
            ++r.count;
        }
        if (r.count > 0)
            r.average = static_cast<float> (sum / r.count);
        return r;
    }
}
