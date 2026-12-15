#include <ms/model/Articulations.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>

namespace ms::model::articulation
{
    const Articulation* Map::find (const std::string& id) const
    {
        const auto it = std::find_if (articulations.begin(), articulations.end(), [&id] (const Articulation& a) { return a.id == id; });
        return it == articulations.end() ? nullptr : &*it;
    }

    const Group* Map::group (const std::string& id) const
    {
        const auto it = std::find_if (groups.begin(), groups.end(), [&id] (const Group& g) { return g.id == id; });
        return it == groups.end() ? nullptr : &*it;
    }

    bool Map::isAddOn (const std::string& id) const
    {
        const auto* a = find (id);
        if (a == nullptr)
            return false;
        const auto* g = group (a->group);
        return g != nullptr && ! g->exclusive;
    }

    const Articulation* resolve (const Map& map, const std::string& id, const std::map<std::string, std::string>& learnt)
    {
        auto current = id;
        for (int hops = 0; hops < 8 && ! current.empty(); ++hops)
        {
            if (const auto* a = map.find (current))
                return a;
            const auto it = learnt.find (current);
            if (it == learnt.end())
                return nullptr;
            current = it->second;
        }
        return nullptr;
    }

    int keyFromName (const std::string& name) noexcept
    {
        if (name.empty())
            return -1;
        static constexpr int base[] { 9, 11, 0, 2, 4, 5, 7 };   // A..G
        const auto letter = static_cast<char> (std::toupper (static_cast<unsigned char> (name[0])));
        if (letter < 'A' || letter > 'G')
            return -1;
        int key = base[letter - 'A'];
        size_t i = 1;
        while (i < name.size() && (name[i] == '#' || name[i] == 'b'))
            key += name[i++] == '#' ? 1 : -1;
        if (i >= name.size())
            return -1;
        bool negative = false;
        if (name[i] == '-') { negative = true; ++i; }
        if (i >= name.size() || ! std::isdigit (static_cast<unsigned char> (name[i])))
            return -1;
        int octave = 0;
        for (; i < name.size(); ++i)
        {
            if (! std::isdigit (static_cast<unsigned char> (name[i])))
                return -1;
            octave = octave * 10 + (name[i] - '0');
        }
        if (negative) octave = -octave;
        const auto midi = (octave + 1) * 12 + key;
        return midi >= 0 && midi <= 127 ? midi : -1;
    }

    namespace
    {
        std::uint8_t clamp7 (int v) noexcept { return static_cast<std::uint8_t> (std::clamp (v, 0, 127)); }

        void emitSteps (std::vector<EventOut>& out, const std::vector<Step>& steps, double beat, std::uint8_t channel)
        {
            const auto ch = static_cast<std::uint8_t> (channel & 0x0f);
            for (const auto& s : steps)
                switch (s.kind)
                {
                    case Step::Kind::cc:
                        out.push_back ({ beat, static_cast<std::uint8_t> (0xb0 | ch), clamp7 (s.number), clamp7 (s.value) });
                        break;
                    case Step::Kind::program:
                        out.push_back ({ beat, static_cast<std::uint8_t> (0xc0 | ch), clamp7 (s.number), 0 });
                        break;
                    case Step::Kind::note:
                        // A key switch: on now, off half the lead later, so it is over before the note.
                        out.push_back ({ beat, static_cast<std::uint8_t> (0x90 | ch), clamp7 (s.number), clamp7 (std::max (1, s.value)) });
                        out.push_back ({ beat + switchLeadBeats * 0.5, static_cast<std::uint8_t> (0x80 | ch), clamp7 (s.number), 0 });
                        break;
                }
        }
    }

    std::vector<EventOut> stateEvents (const Map& map, const State& state, double beat, std::uint8_t channel,
                                       const std::map<std::string, std::string>& learnt)
    {
        std::vector<EventOut> out;
        for (const auto& id : state)
            if (const auto* a = resolve (map, id, learnt))
                emitSteps (out, a->on, beat, a->channel > 0 ? static_cast<std::uint8_t> (a->channel - 1) : channel);
        return out;
    }

    double maxNegativeLookaheadMs (const Map& map) noexcept
    {
        double maxNeg = 0.0;
        for (const auto& a : map.articulations)
            if (a.timingOffsetMs < 0.0)
                maxNeg = std::max (maxNeg, -a.timingOffsetMs);
        return std::clamp (maxNeg, 0.0, 2000.0);
    }

    double requiredPreRollMs (const Map& map, const std::vector<NoteIn>& notes,
                              const std::map<std::string, std::string>& learnt,
                              const std::function<double (double beat)>& beatsPerSecondAt)
    {
        std::vector<NoteIn> sorted = notes;
        std::stable_sort (sorted.begin(), sorted.end(), [] (const NoteIn& a, const NoteIn& b) { return a.on < b.on; });
        std::string technique;
        double maxUnderrunMs = 0.0;
        for (const auto& n : sorted)
        {
            if (! n.wanted.technique.empty())
            {
                const auto* a = resolve (map, n.wanted.technique, learnt);
                technique = (a != nullptr && ! map.isAddOn (a->id)) ? a->id : std::string();
            }
            const auto* tech = technique.empty() ? nullptr : map.find (technique);
            if (tech == nullptr || tech->timingOffsetMs >= 0.0)
                continue;
            const double bps = beatsPerSecondAt ? std::max (1.0e-6, beatsPerSecondAt (n.on)) : 2.0;
            const double availMs = std::max (0.0, (n.on - switchLeadBeats) / bps * 1000.0);
            const double neededMs = -tech->timingOffsetMs - availMs;
            if (neededMs > maxUnderrunMs)
                maxUnderrunMs = neededMs;
        }
        return std::clamp (maxUnderrunMs, 0.0, 2000.0);
    }

    Rendered render (const Map& map, std::vector<NoteIn> notes, const std::map<std::string, std::string>& learnt,
                     const std::function<double (double)>& beatsPerSecondAt,
                     double lookaheadMs)
    {
        Rendered result;
        std::stable_sort (notes.begin(), notes.end(), [] (const NoteIn& a, const NoteIn& b) { return a.on < b.on; });

        std::string technique;                 // the active technique's resolved id
        std::vector<std::string> addOns;       // active add-ons, resolved ids, in the order they came on
        std::set<std::string> warned;
        std::vector<EventOut> switches, musical;

        auto resolved = [&] (const std::string& id) -> const Articulation*
        {
            const auto* a = resolve (map, id, learnt);
            if (a == nullptr && ! id.empty() && warned.insert (id).second)
                result.warnings.push_back ("No articulation in \"" + map.name + "\" plays " + id + "; its notes play without a switch.");
            return a;
        };

        bool first = true;
        for (const auto& n : notes)
        {
            // What this note wants, resolved against the map.
            auto nextTechnique = technique;
            if (! n.wanted.technique.empty())
            {
                const auto* a = resolved (n.wanted.technique);
                nextTechnique = a != nullptr && ! map.isAddOn (a->id) ? a->id : std::string();
            }
            auto nextAddOns = addOns;
            if (n.wanted.addOns)
            {
                nextAddOns.clear();
                for (const auto& id : *n.wanted.addOns)
                    if (const auto* a = resolved (id); a != nullptr && map.isAddOn (a->id)
                        && std::find (nextAddOns.begin(), nextAddOns.end(), a->id) == nextAddOns.end())
                        nextAddOns.push_back (a->id);
            }

            const auto* tech = nextTechnique.empty() ? nullptr : map.find (nextTechnique);
            const auto noteChannel = tech != nullptr && tech->channel > 0 ? static_cast<std::uint8_t> (tech->channel - 1) : n.channel;
            const auto bps = beatsPerSecondAt ? std::max (1.0e-6, beatsPerSecondAt (n.on)) : 2.0;
            const auto offsetMs = (tech != nullptr ? tech->timingOffsetMs : 0.0) + std::max (0.0, lookaheadMs);
            const auto shift = offsetMs * 0.001 * bps;
            const auto on = std::max (switchLeadBeats, n.on + shift);
            const auto switchAt = on - switchLeadBeats;

            const bool changed = first || nextTechnique != technique || nextAddOns != addOns;
            if (changed)
            {
                // Offs first: the technique that ends, then add-ons that end.
                if (nextTechnique != technique && ! technique.empty())
                    if (const auto* old = map.find (technique))
                        emitSteps (switches, old->off, switchAt, old->channel > 0 ? static_cast<std::uint8_t> (old->channel - 1) : noteChannel);
                for (const auto& id : addOns)
                    if (std::find (nextAddOns.begin(), nextAddOns.end(), id) == nextAddOns.end())
                        if (const auto* a = map.find (id))
                            emitSteps (switches, a->off, switchAt, a->channel > 0 ? static_cast<std::uint8_t> (a->channel - 1) : noteChannel);
                // Then ons: a new technique, then new add-ons. The first note sends its whole state.
                if (tech != nullptr && (first || nextTechnique != technique))
                    emitSteps (switches, tech->on, switchAt, noteChannel);
                for (const auto& id : nextAddOns)
                    if (first || std::find (addOns.begin(), addOns.end(), id) == addOns.end())
                        if (const auto* a = map.find (id))
                            emitSteps (switches, a->on, switchAt, a->channel > 0 ? static_cast<std::uint8_t> (a->channel - 1) : noteChannel);

                State state;
                if (! nextTechnique.empty())
                    state.push_back (nextTechnique);
                state.insert (state.end(), nextAddOns.begin(), nextAddOns.end());
                result.checkpoints.emplace_back (n.on, std::move (state));
            }
            technique = nextTechnique;
            addOns = nextAddOns;
            first = false;

            // The note: scaled velocity and length, on its channel, its off on the same channel.
            const auto velocity = std::clamp (n.velocity * (tech != nullptr ? tech->velocityScale : 1.0f), 0.0f, 1.0f);
            const auto length = std::max (0.001, (n.off - n.on) * (tech != nullptr ? tech->lengthPercent / 100.0 : 1.0));
            const auto v7 = static_cast<std::uint8_t> (std::clamp (static_cast<int> (std::lround (velocity * 127.0f)), 1, 127));
            if (n.tag >= 0)
                result.starts.emplace_back (n.tag, on);
            musical.push_back ({ on, static_cast<std::uint8_t> (0x90 | (noteChannel & 0x0f)), clamp7 (n.key), v7 });
            musical.push_back ({ on + length, static_cast<std::uint8_t> (0x80 | (noteChannel & 0x0f)), clamp7 (n.key), n.releaseVelocity });
        }

        // Merge: by beat; on a tie a switch goes first, and a note-off before a note-on of the same key.
        result.events.reserve (switches.size() + musical.size());
        for (auto& e : switches) result.events.push_back (e);
        const auto switchCount = result.events.size();
        for (auto& e : musical) result.events.push_back (e);
        std::vector<size_t> order (result.events.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort (order.begin(), order.end(), [&] (size_t a, size_t b)
        {
            const auto& x = result.events[a];
            const auto& y = result.events[b];
            if (x.beat != y.beat)   // NOLINT: exact ties are what matter here
                return x.beat < y.beat;
            const auto rx = a < switchCount ? 0 : 1, ry = b < switchCount ? 0 : 1;
            if (rx != ry)
                return rx < ry;
            return (x.status & 0xf0) == 0x80 && (y.status & 0xf0) == 0x90;
        });
        std::vector<EventOut> sorted;
        sorted.reserve (order.size());
        for (const auto i : order)
            sorted.push_back (result.events[i]);
        result.events = std::move (sorted);
        return result;
    }
}
