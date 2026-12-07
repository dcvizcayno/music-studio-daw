#include "ms/model/NoteTools.h"

#include <algorithm>
#include <cmath>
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
}
