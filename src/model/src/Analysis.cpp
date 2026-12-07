#include <ms/model/Analysis.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace ms::model::analysis
{
    namespace
    {
        struct HandState
        {
            double cost = 0.0;
            double left = 48.0, right = 72.0;   // where each hand is (mean pitch of what it last played)
            int from = -1;                      // option index in the previous group
        };

        double handCost (const std::vector<int>& keys, size_t from, size_t to, bool rightHand,
                         double previous, double otherHand, double& centre)
        {
            const auto count = to - from;
            if (count == 0)
            {
                centre = previous;
                return 0.0;
            }
            const auto low = keys[from], high = keys[to - 1];
            const auto span = high - low;
            // Beyond five notes or a major tenth one hand cannot play it: heavy costs, not a
            // refusal, so an unplayable chord still gets the least bad split.
            double cost = std::max (0, span - 12) * 8.0;
            if (count > 5)
                cost += 1000.0 * static_cast<double> (count - 5);
            if (span > 16)
                cost += 1000.0 + (span - 16) * 100.0;
            centre = std::accumulate (keys.begin() + static_cast<std::ptrdiff_t> (from), keys.begin() + static_cast<std::ptrdiff_t> (to), 0.0)
                     / static_cast<double> (count);
            cost += std::abs (centre - previous);
            for (auto i = from; i < to; ++i)
            {
                if (rightHand && keys[i] < 53) cost += (53 - keys[i]) * 3.0;   // right hand far down
                if (! rightHand && keys[i] > 67) cost += (keys[i] - 67) * 3.0; // left hand far up
            }
            // Crossing the other hand where it rests.
            if (rightHand && low < otherHand - 2.0)  cost += (otherHand - 2.0 - low) * 4.0;
            if (! rightHand && high > otherHand + 2.0) cost += (high - otherHand - 2.0) * 4.0;
            return cost;
        }

        struct Template
        {
            const char* quality;
            std::vector<int> tones;
        };

        const std::vector<Template>& templates()
        {
            static const std::vector<Template> t {
                { "", { 0, 4, 7 } },      { "m", { 0, 3, 7 } },        { "dim", { 0, 3, 6 } },     { "aug", { 0, 4, 8 } },
                { "sus2", { 0, 2, 7 } },  { "sus4", { 0, 5, 7 } },     { "7", { 0, 4, 7, 10 } },   { "maj7", { 0, 4, 7, 11 } },
                { "m7", { 0, 3, 7, 10 } },{ "m7b5", { 0, 3, 6, 10 } }, { "dim7", { 0, 3, 6, 9 } }, { "6", { 0, 4, 7, 9 } },
                { "m6", { 0, 3, 7, 9 } },
            };
            return t;
        }

        std::string pcName (int pc, notation::Key key)
        {
            const auto p = notation::spell (60 + ((pc % 12) + 12) % 12, key);
            static constexpr std::array<const char*, 7> letters { "C", "D", "E", "F", "G", "A", "B" };
            std::string name = letters[static_cast<size_t> (p.letter)];
            if (p.accidental > 0) name += std::string (static_cast<size_t> (p.accidental), '#');
            if (p.accidental < 0) name += std::string (static_cast<size_t> (-p.accidental), 'b');
            return name;
        }
    }

    std::vector<bool> splitHands (const std::vector<Note>& notes)
    {
        std::vector<bool> right (notes.size(), true);
        if (notes.empty())
            return right;

        std::vector<size_t> order (notes.size());
        std::iota (order.begin(), order.end(), size_t { 0 });
        std::stable_sort (order.begin(), order.end(), [&notes] (size_t a, size_t b)
        {
            return notes[a].startBeat != notes[b].startBeat ? notes[a].startBeat < notes[b].startBeat : notes[a].key < notes[b].key;
        });

        // Groups of notes that start together (within a 32nd), as indices into `order`.
        std::vector<std::pair<size_t, size_t>> groups;
        for (size_t i = 0; i < order.size();)
        {
            auto j = i + 1;
            while (j < order.size() && notes[order[j]].startBeat - notes[order[i]].startBeat < 0.125)
                ++j;
            groups.emplace_back (i, j);
            i = j;
        }

        // Viterbi over split points: option k of a group gives its k lowest notes to the left hand.
        std::vector<std::vector<HandState>> states (groups.size());
        std::vector<int> keys;
        for (size_t g = 0; g < groups.size(); ++g)
        {
            const auto [from, to] = groups[g];
            keys.clear();
            for (auto i = from; i < to; ++i)
                keys.push_back (notes[order[i]].key);
            const auto n = keys.size();
            auto& options = states[g];
            options.assign (n + 1, HandState {});

            const std::vector<HandState> start { HandState {} };
            const auto& previous = g == 0 ? start : states[g - 1];
            for (size_t k = 0; k <= n; ++k)
            {
                auto& best = options[k];
                best.cost = std::numeric_limits<double>::infinity();
                for (size_t p = 0; p < previous.size(); ++p)
                {
                    const auto& prev = previous[p];
                    double left = 0.0, rightCentre = 0.0;
                    const auto lc = handCost (keys, 0, k, false, prev.left, prev.right, left);
                    const auto rc = handCost (keys, k, n, true, prev.right, prev.left, rightCentre);
                    const auto cost = prev.cost + lc + rc;
                    if (cost < best.cost)
                    {
                        best.cost = cost;
                        best.left = left;
                        best.right = rightCentre;
                        best.from = static_cast<int> (p);
                    }
                }
            }
        }

        // Back-track the cheapest path.
        auto& last = states.back();
        auto k = static_cast<size_t> (std::distance (last.begin(), std::min_element (last.begin(), last.end(),
                                                     [] (const auto& a, const auto& b) { return a.cost < b.cost; })));
        for (size_t g = groups.size(); g-- > 0;)
        {
            const auto [from, to] = groups[g];
            for (auto i = from; i < to; ++i)
                right[order[i]] = i - from >= k;
            const auto back = states[g][k].from;
            k = back >= 0 ? static_cast<size_t> (back) : 0;
        }
        return right;
    }

    Id splitIntoHands (Project& project, Id instrument)
    {
        const auto* source = project.findInstrument (instrument);
        if (source == nullptr || isDrum (source->kind) || (source->kind == InstrumentKind::soundfont && source->bank == 128))
            return invalidId;

        // Decide every pattern first, so nothing changes when there is nothing to split.
        std::vector<std::pair<Pattern*, std::vector<bool>>> plans;
        bool anyLeft = false;
        for (auto& pattern : project.patterns)
        {
            const auto it = pattern.notes.find (instrument);
            if (it == pattern.notes.end() || it->second.empty())
                continue;
            auto hands = splitHands (it->second);
            anyLeft = anyLeft || std::find (hands.begin(), hands.end(), false) != hands.end();
            plans.emplace_back (&pattern, std::move (hands));
        }
        if (! anyLeft)
            return invalidId;

        auto copy = *source;
        copy.id = project.newId();
        copy.name = source->name + " left hand";
        project.instruments.push_back (copy);

        for (auto& [pattern, hands] : plans)
        {
            auto& right = pattern->notes[instrument];
            std::vector<Note> keep, left;
            for (size_t i = 0; i < right.size(); ++i)
                (hands[i] ? keep : left).push_back (right[i]);
            right = std::move (keep);
            if (! left.empty())
            {
                pattern->notes[copy.id] = std::move (left);
                if (const auto c = pattern->controls.find (instrument); c != pattern->controls.end())
                    pattern->controls[copy.id] = c->second;   // both hands keep the pedal and controllers
            }
        }
        project.changed();
        return copy.id;
    }

    Chord detectChord (const std::array<double, 12>& weights, int lowestPc)
    {
        const auto total = std::accumulate (weights.begin(), weights.end(), 0.0);
        if (total <= 0.0)
            return {};

        Chord best;
        double bestScore = -std::numeric_limits<double>::infinity();
        for (int root = 0; root < 12; ++root)
        {
            if (weights[static_cast<size_t> (root)] <= 0.0)
                continue;
            for (const auto& t : templates())
            {
                double inside = 0.0;
                int present = 0;
                std::array<bool, 12> member {};
                for (const auto tone : t.tones)
                {
                    const auto pc = static_cast<size_t> ((root + tone) % 12);
                    member[pc] = true;
                    inside += weights[pc];
                    if (weights[pc] > 0.0)
                        ++present;
                }
                if (present < 2)
                    continue;
                const auto outside = total - inside;
                auto score = inside - 0.6 * outside - 0.12 * total * static_cast<double> (t.tones.size() - 3)
                           - 0.15 * total * static_cast<double> (static_cast<int> (t.tones.size()) - present);
                if (root == lowestPc)
                    score += 0.1 * total;
                if (score > bestScore)
                {
                    bestScore = score;
                    best.root = root;
                    best.quality = t.quality;
                    best.strength = inside / total;
                }
            }
        }
        if (best.valid() && lowestPc >= 0 && lowestPc != best.root)
            best.bass = lowestPc;
        return best;
    }

    std::string chordName (const Chord& c, notation::Key key)
    {
        if (! c.valid())
            return {};
        auto name = pcName (c.root, key) + c.quality;
        if (c.bass >= 0 && c.bass != c.root)
            name += "/" + pcName (c.bass, key);
        return name;
    }

    std::vector<Chord> chordsOver (const std::vector<Note>& notes, double lengthBeats, double windowBeats)
    {
        std::vector<Chord> out;
        if (windowBeats <= 0.0 || lengthBeats <= 0.0)
            return out;
        const auto windows = std::min (static_cast<int> (std::ceil (lengthBeats / windowBeats - 1.0e-9)), 4096);
        for (int w = 0; w < windows; ++w)
        {
            const auto from = w * windowBeats, to = from + windowBeats;
            std::array<double, 12> weights {};
            int lowest = 128;
            for (const auto& n : notes)
            {
                const auto overlap = std::min (to, n.startBeat + n.lengthBeats) - std::max (from, n.startBeat);
                if (overlap <= 1.0e-6 || n.key < 0 || n.key > 127)
                    continue;
                weights[static_cast<size_t> (n.key % 12)] += overlap;
                lowest = std::min (lowest, n.key);
            }
            out.push_back (detectChord (weights, lowest < 128 ? lowest % 12 : -1));
        }
        return out;
    }

    std::string noteName (int key, notation::Key k)
    {
        const auto p = notation::spell (key, k);
        return pcName (key % 12, k) + std::to_string (p.octave);
    }
}
