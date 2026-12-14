#include "ms/model/RhythmEngine.h"

#include "ms/model/Groove.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <map>

namespace ms::model::rhythm
{
    namespace
    {
        using V = grooves::Voice;

        // Deterministic SplitMix64 PRNG so identical Specs produce bit-identical patterns on
        // Windows, Linux and macOS (never relies on libstdc++/MSVC std::uniform_real_distribution).
        struct Rng
        {
            std::uint64_t state;

            explicit Rng (std::uint32_t seed) noexcept
                : state (static_cast<std::uint64_t> (seed) * 0x9e3779b97f4a7c15ull + 0xbf58476d1ce4e5b9ull)
            {}

            std::uint64_t nextU64() noexcept
            {
                std::uint64_t z = (state += 0x9e3779b97f4a7c15ull);
                z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
                z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
                return z ^ (z >> 31);
            }

            double next01() noexcept
            {
                return static_cast<double> (nextU64() >> 11) * (1.0 / 9007199254740992.0);
            }

            double nextSigned() noexcept
            {
                return next01() * 2.0 - 1.0;
            }
        };

        std::uint8_t clampVel (double v) noexcept
        {
            return static_cast<std::uint8_t> (std::clamp (static_cast<int> (std::lround (v)), 1, 127));
        }

        struct BuiltInVoice
        {
            InstrumentKind kind;
            const char* style;
        };

        BuiltInVoice builtInFor (V v) noexcept
        {
            switch (v)
            {
                case V::kick:       return { InstrumentKind::kick, "standard" };
                case V::snare:      return { InstrumentKind::snare, "standard" };
                case V::crossStick: return { InstrumentKind::snare, "rim" };
                case V::clap:       return { InstrumentKind::clap, "" };
                case V::closedHat:  return { InstrumentKind::hat, "standard" };
                case V::openHat:    return { InstrumentKind::openHat, "standard" };
                case V::pedalHat:   return { InstrumentKind::hat, "pedal" };
                case V::ride:       return { InstrumentKind::openHat, "ride" };
                case V::crash:      return { InstrumentKind::openHat, "crash" };
                case V::highTom:    return { InstrumentKind::tom, "high" };
                case V::lowTom:     return { InstrumentKind::tom, "low" };
                case V::cowbell:    return { InstrumentKind::tom, "cowbell" };
                case V::clave:      return { InstrumentKind::tom, "clave" };
                case V::shaker:     return { InstrumentKind::hat, "shaker" };
                case V::conga:      return { InstrumentKind::tom, "conga" };
            }
            return { InstrumentKind::kick, "standard" };
        }

        std::string lowerAscii (std::string_view s)
        {
            std::string out;
            out.reserve (s.size());
            for (char ch : s)
                out.push_back (static_cast<char> (std::tolower (static_cast<unsigned char> (ch))));
            return out;
        }

        Id findInstrumentForVoice (const Project& song, V v)
        {
            const auto targetName = lowerAscii (grooves::voiceName (v));
            for (const auto& inst : song.instruments)
                if (lowerAscii (inst.name) == targetName)
                    return inst.id;

            const auto b = builtInFor (v);
            for (const auto& inst : song.instruments)
            {
                if (inst.kind != b.kind)
                    continue;
                if (b.style[0] == '\0' || inst.preset == b.style || (std::string_view (b.style) == "standard" && inst.preset.empty()))
                    return inst.id;
            }
            return invalidId;
        }

        struct LaneMap
        {
            int steps = 32;
            std::map<V, std::vector<std::uint8_t>> rows;

            void set (V v, int step, double vel)
            {
                if (step < 0 || step >= steps || vel <= 0.0)
                    return;
                auto& lane = rows[v];
                if (lane.empty())
                    lane.assign (static_cast<size_t> (steps), 0);
                lane[static_cast<size_t> (step)] = std::max (lane[static_cast<size_t> (step)], clampVel (vel));
            }

            void clear (V v, int step)
            {
                if (step < 0 || step >= steps)
                    return;
                if (auto it = rows.find (v); it != rows.end())
                    it->second[static_cast<size_t> (step)] = 0;
            }

            std::uint8_t get (V v, int step) const noexcept
            {
                if (step < 0 || step >= steps)
                    return 0;
                if (const auto it = rows.find (v); it != rows.end())
                    return it->second[static_cast<size_t> (step)];
                return 0;
            }
        };

        void addTurnaroundFill (LaneMap& m, Style style, int totalSteps, double complexity, Rng& rng)
        {
            const int fillStart = totalSteps - (complexity > 0.55 ? 8 : 4);
            if (fillStart < 4)
                return;

            // Open up the hats during the fill so the kit breathes like a real drummer.
            for (int s = fillStart; s < totalSteps; ++s)
            {
                m.clear (V::closedHat, s);
                m.clear (V::openHat, s);
                m.clear (V::shaker, s);
            }

            if (style == Style::house)
            {
                // Snare/clap build into the last bar edge.
                for (int s = fillStart; s < totalSteps; s += 2)
                {
                    const double ramp = static_cast<double> (s - fillStart + 1) / static_cast<double> (totalSteps - fillStart);
                    m.set (V::clap, s, 70.0 + 48.0 * ramp);
                    if (s >= totalSteps - 4)
                        m.set (V::snare, s, 78.0 + 42.0 * ramp);
                }
                m.set (V::snare, totalSteps - 1, 118.0);
                return;
            }

            if (style == Style::lofiChill || style == Style::rnb)
            {
                // Tasteful subtle ghost-snare / kick pickup rather than a loud tom roll.
                m.set (V::snare, totalSteps - 4, 96.0);
                m.set (V::snare, totalSteps - 2, 62.0);
                m.set (V::snare, totalSteps - 1, 84.0);
                if (rng.next01() < 0.65)
                    m.set (V::kick, totalSteps - 3, 88.0);
                return;
            }

            // Rock / Pop / Funk / Hip-Hop / Latin / Metal: classic snare -> high tom -> low tom cascade.
            const int len = totalSteps - fillStart;
            for (int i = 0; i < len; ++i)
            {
                const int s = fillStart + i;
                const double frac = static_cast<double> (i) / static_cast<double> (std::max (1, len - 1));
                const bool place = (i == 0 || i == len - 1 || i == len - 2 || (i % 2 == 0) || (complexity > 0.65 && rng.next01() < 0.55));
                if (! place)
                    continue;
                const double vel = 82.0 + 38.0 * frac;
                if (frac < 0.35)
                    m.set (V::snare, s, vel);
                else if (frac < 0.70)
                    m.set (V::highTom, s, vel);
                else
                    m.set (V::lowTom, s, vel);
            }
            // Anchor a subtle kick under the fill exit on heavier styles.
            if (style == Style::metalRock || style == Style::popRock)
                m.set (V::kick, totalSteps - 1, 102.0);
        }
    }

    const std::vector<StyleInfo>& allStyles()
    {
        static const std::vector<StyleInfo> list {
            { Style::popRock,   "pop-rock",   "Pop & Rock",    "Driving backbeat on 2 and 4 with syncopated kick pushes and 8th/16th hats.", 118.0, 0.0,  0.55, 0.35 },
            { Style::hipHop,    "hip-hop",    "Hip-Hop",       "Pocket boom-bap and modern trap syncopations with ghost snares and swung hats.", 92.0,  0.32, 0.50, 0.55 },
            { Style::house,     "house",      "House & Dance", "Four-on-the-floor kick, crisp claps on 2 and 4, off-beat open hats and shakers.", 124.0, 0.12, 0.65, 0.30 },
            { Style::funk,      "funk",       "Funk",          "Tight 16th-note pocket, heavy ghost-snare interplay and syncopated bass drum.",   108.0, 0.18, 0.70, 0.75 },
            { Style::rnb,       "rnb",        "R&B / Soul",    "Laid-back pocket with warm snare ghosts, cross-stick texture and swung hats.",     86.0,  0.40, 0.45, 0.50 },
            { Style::latin,     "latin",      "Latin",         "Clave-anchored Euclidean tresillo kick with shaker and conga pulse.",             104.0, 0.0,  0.60, 0.65 },
            { Style::metalRock, "metal-rock", "Hard Rock",     "High-energy driving double-kick accents, ride/crash punctuation and tom fills.",  136.0, 0.0,  0.75, 0.40 },
            { Style::lofiChill, "lofi-chill", "Lo-Fi Chill",   "Dusty, swung sparse groove with soft rim hits and relaxed velocity dynamics.",     78.0,  0.52, 0.38, 0.45 },
        };
        return list;
    }

    const StyleInfo& styleInfo (Style s) noexcept
    {
        const auto& list = allStyles();
        const auto idx = static_cast<size_t> (s);
        return idx < list.size() ? list[idx] : list.front();
    }

    Style styleById (std::string_view id) noexcept
    {
        for (const auto& info : allStyles())
            if (info.id == id)
                return info.style;
        return Style::popRock;
    }

    std::vector<bool> euclidean (int steps, int pulses, int rotation)
    {
        if (steps <= 0)
            return {};
        pulses = std::clamp (pulses, 0, steps);
        if (pulses == 0)
            return std::vector<bool> (static_cast<size_t> (steps), false);
        if (pulses == steps)
            return std::vector<bool> (static_cast<size_t> (steps), true);

        // Exact Bjorklund algorithm
        std::vector<std::vector<bool>> groups;
        groups.reserve (static_cast<size_t> (steps));
        for (int i = 0; i < pulses; ++i)
            groups.push_back ({ true });
        for (int i = pulses; i < steps; ++i)
            groups.push_back ({ false });

        int front = pulses;
        int back = steps - pulses;
        while (back > 1)
        {
            const int pairs = std::min (front, back);
            for (int i = 0; i < pairs; ++i)
            {
                auto& dst = groups[static_cast<size_t> (i)];
                const auto& src = groups[static_cast<size_t> (groups.size() - 1)];
                dst.insert (dst.end(), src.begin(), src.end());
                groups.pop_back();
            }
            const int remFront = front - pairs;
            const int remBack = back - pairs;
            front = pairs;
            back = remFront > 0 ? remFront : remBack;
        }

        std::vector<bool> flat;
        flat.reserve (static_cast<size_t> (steps));
        for (const auto& g : groups)
            flat.insert (flat.end(), g.begin(), g.end());

        // Apply rotation (positive rotates pulses right)
        const int shift = ((rotation % steps) + steps) % steps;
        if (shift != 0)
            std::rotate (flat.begin(), flat.end() - shift, flat.end());
        return flat;
    }

    const std::vector<std::uint8_t>* RhythmPattern::stepsFor (grooves::Voice v) const noexcept
    {
        for (const auto& [voice, lane] : grid.rows)
            if (voice == v)
                return &lane;
        return nullptr;
    }

    int RhythmPattern::hitCount (grooves::Voice v) const noexcept
    {
        const auto* lane = stepsFor (v);
        if (lane == nullptr)
            return 0;
        return static_cast<int> (std::count_if (lane->begin(), lane->end(), [] (std::uint8_t x) { return x > 0; }));
    }

    int RhythmPattern::totalHits() const noexcept
    {
        int n = 0;
        for (const auto& [voice, lane] : grid.rows)
            n += static_cast<int> (std::count_if (lane.begin(), lane.end(), [] (std::uint8_t x) { return x > 0; }));
        return n;
    }

    RhythmPattern generate (const Spec& rawSpec)
    {
        const auto& info = styleInfo (rawSpec.style);
        const int maxBars = std::max (1, maxPatternSteps / 16);
        const int bars = std::clamp (rawSpec.bars, 1, maxBars);
        const int totalSteps = bars * 16;
        const double density = std::clamp (rawSpec.density, 0.0, 1.0);
        const double syncopation = std::clamp (rawSpec.syncopation, 0.0, 1.0);
        const double complexity = std::clamp (rawSpec.complexity, 0.0, 1.0);
        const double humanize = std::clamp (rawSpec.humanize, 0.0, 1.0);
        const double swing = rawSpec.swing >= 0.0 ? std::clamp (rawSpec.swing, 0.0, 1.0) : info.defaultSwing;

        Rng rng (rawSpec.seed);
        LaneMap m;
        m.steps = totalSteps;

        // Precompute Euclidean rhythms used for Latin / Funk / syncopated percussion layers.
        const auto tresillo = euclidean (16, 6, 0);   // 3+3+2 doubled over 16 steps
        const auto claveEuc = euclidean (16, 5, 0);   // 5-hit son-style distribution

        for (int bar = 0; bar < bars; ++bar)
        {
            const int base = bar * 16;
            const bool isEvenBar = (bar % 2 == 1);
            const bool isLastBar = (bar == bars - 1);

            // Crash punctuation at bar 1 of multi-bar energetic grooves
            if (bar == 0 && bars >= 2 && complexity >= 0.45
                && (rawSpec.style == Style::popRock || rawSpec.style == Style::metalRock || rawSpec.style == Style::house))
                m.set (V::crash, 0, 96.0);

            switch (rawSpec.style)
            {
                case Style::popRock:
                {
                    m.set (V::kick, base + 0, 118.0);
                    m.set (V::kick, base + 8, 108.0);
                    if (density > 0.35)
                        m.set (V::kick, base + 10, 98.0);
                    if (syncopation > 0.40 && (isEvenBar || rng.next01() < syncopation))
                        m.set (V::kick, base + 6, 92.0);
                    if (density > 0.70 && rng.next01() < 0.7)
                        m.set (V::kick, base + 14, 94.0);

                    m.set (V::snare, base + 4, 118.0);
                    m.set (V::snare, base + 12, 120.0);
                    if (complexity > 0.55 && rng.next01() < syncopation)
                        m.set (V::snare, base + 7, 46.0);   // ghost note
                    if (complexity > 0.65 && isEvenBar)
                        m.set (V::snare, base + 15, 50.0);

                    const int hatStep = density > 0.75 ? 1 : 2;
                    for (int s = 0; s < 16; s += hatStep)
                    {
                        const double v = (s % 4 == 0) ? 98.0 : (s % 2 == 0) ? 78.0 : 56.0;
                        m.set (V::closedHat, base + s, v);
                    }
                    if (complexity > 0.35 && isEvenBar)
                    {
                        m.clear (V::closedHat, base + 14);
                        m.set (V::openHat, base + 14, 90.0);
                    }
                    break;
                }

                case Style::hipHop:
                {
                    m.set (V::kick, base + 0, 122.0);
                    m.set (V::kick, base + (syncopation > 0.45 ? 7 : 8), 108.0);
                    if (density > 0.30)
                        m.set (V::kick, base + 10, 104.0);
                    if (syncopation > 0.55 && rng.next01() < 0.75)
                        m.set (V::kick, base + 14, 92.0);
                    if (density > 0.72 && isEvenBar)
                        m.set (V::kick, base + 3, 86.0);

                    m.set (V::snare, base + 4, 118.0);
                    m.set (V::snare, base + 12, 122.0);
                    if (complexity > 0.40)
                        m.set (V::clap, base + 12, 92.0);
                    if (syncopation > 0.45)
                        m.set (V::snare, base + 9, 44.0);
                    if (complexity > 0.60 && rng.next01() < 0.7)
                        m.set (V::snare, base + 15, 48.0);

                    for (int s = 0; s < 16; s += 2)
                        m.set (V::closedHat, base + s, (s % 4 == 0) ? 92.0 : 72.0);
                    // Rapid 16th hat fills at higher density/complexity
                    if (density > 0.55)
                    {
                        const int rollStart = isEvenBar ? 12 : 6;
                        for (int s = rollStart; s < std::min (16, rollStart + 4); ++s)
                            m.set (V::closedHat, base + s, 64.0 + 6.0 * (s - rollStart));
                    }
                    if (complexity > 0.50 && isEvenBar)
                    {
                        m.clear (V::closedHat, base + 14);
                        m.set (V::openHat, base + 14, 86.0);
                    }
                    break;
                }

                case Style::house:
                {
                    // Four-on-the-floor kick
                    for (int s = 0; s < 16; s += 4)
                        m.set (V::kick, base + s, 120.0);
                    if (syncopation > 0.65 && isEvenBar)
                        m.set (V::kick, base + 14, 88.0);

                    m.set (V::clap, base + 4, 114.0);
                    m.set (V::clap, base + 12, 116.0);
                    if (complexity > 0.50)
                    {
                        m.set (V::snare, base + 4, 82.0);
                        m.set (V::snare, base + 12, 86.0);
                    }

                    // Classic off-beat open hats
                    for (int s = 2; s < 16; s += 4)
                        m.set (V::openHat, base + s, 96.0);
                    if (density > 0.40)
                    {
                        for (int s = 0; s < 16; ++s)
                            if (s % 4 != 2 && (density > 0.70 || s % 2 == 0))
                                m.set (V::closedHat, base + s, (s % 4 == 0) ? 62.0 : 72.0);
                    }
                    if (complexity > 0.45)
                        for (int s = 0; s < 16; ++s)
                            m.set (V::shaker, base + s, (s % 4 == 2) ? 74.0 : 42.0);
                    break;
                }

                case Style::funk:
                {
                    m.set (V::kick, base + 0, 120.0);
                    m.set (V::kick, base + 2, density > 0.45 ? 92.0 : 0.0);
                    m.set (V::kick, base + 6, syncopation > 0.30 ? 96.0 : 0.0);
                    m.set (V::kick, base + 10, 108.0);
                    if (syncopation > 0.55 && (isEvenBar || rng.next01() < 0.65))
                        m.set (V::kick, base + 14, 94.0);

                    m.set (V::snare, base + 4, 122.0);
                    m.set (V::snare, base + 12, 120.0);
                    // Funk ghost snare pocket
                    for (int g : { 7, 9, 15 })
                        if (complexity > 0.25 && (syncopation > 0.40 || rng.next01() < complexity))
                            m.set (V::snare, base + g, 42.0 + 10.0 * rng.next01());

                    for (int s = 0; s < 16; ++s)
                    {
                        if (density < 0.45 && (s % 2 == 1))
                            continue;
                        const double v = (s % 4 == 0) ? 98.0 : (s % 2 == 0) ? 76.0 : 52.0;
                        m.set (V::closedHat, base + s, v);
                    }
                    if (complexity > 0.40)
                    {
                        m.clear (V::closedHat, base + 14);
                        m.set (V::openHat, base + 14, 92.0);
                    }
                    break;
                }

                case Style::rnb:
                {
                    m.set (V::kick, base + 0, 114.0);
                    if (syncopation > 0.30)
                        m.set (V::kick, base + 6, 94.0);
                    m.set (V::kick, base + 10, 102.0);
                    if (density > 0.60 && isEvenBar)
                        m.set (V::kick, base + 11, 82.0);

                    m.set (V::snare, base + 4, 110.0);
                    m.set (V::snare, base + 12, 114.0);
                    if (complexity > 0.35)
                        m.set (V::crossStick, base + 4, 78.0);
                    if (syncopation > 0.40)
                        m.set (V::snare, base + 7, 40.0);
                    if (complexity > 0.55)
                        m.set (V::snare, base + 15, 44.0);

                    for (int s = 0; s < 16; s += 2)
                        m.set (V::closedHat, base + s, (s % 4 == 0) ? 84.0 : 62.0);
                    if (density > 0.65 && rng.next01() < 0.7)
                        m.set (V::closedHat, base + 13, 52.0);
                    break;
                }

                case Style::latin:
                {
                    // Euclidean tresillo kick + clave + conga + shaker
                    for (int s = 0; s < 16; ++s)
                    {
                        if (tresillo[static_cast<size_t> (s)] && (s == 0 || s == 3 || s == 6 || s == 8 || s == 11 || density > 0.55))
                            m.set (V::kick, base + s, (s % 8 == 0) ? 114.0 : 94.0);
                        if (claveEuc[static_cast<size_t> (s)])
                            m.set (V::clave, base + s, (s == 0 || s == 6) ? 104.0 : 88.0);
                    }
                    m.set (V::crossStick, base + 4, 96.0);
                    m.set (V::crossStick, base + 12, 98.0);
                    if (density > 0.35)
                        for (int s = 0; s < 16; ++s)
                            if (density > 0.65 || s % 2 == 0)
                                m.set (V::shaker, base + s, (s % 4 == 0) ? 82.0 : 56.0);
                    if (complexity > 0.35)
                    {
                        m.set (V::conga, base + 6, 86.0);
                        m.set (V::conga, base + 14, 92.0);
                        if (syncopation > 0.50)
                            m.set (V::conga, base + 15, 76.0);
                    }
                    break;
                }

                case Style::metalRock:
                {
                    m.set (V::kick, base + 0, 124.0);
                    m.set (V::kick, base + 2, density > 0.50 ? 110.0 : 0.0);
                    m.set (V::kick, base + 8, 122.0);
                    m.set (V::kick, base + 10, 114.0);
                    if (density > 0.65)
                    {
                        m.set (V::kick, base + 6, 108.0);
                        m.set (V::kick, base + 14, 112.0);
                    }
                    if (density > 0.85 && isEvenBar)
                    {
                        m.set (V::kick, base + 1, 104.0);
                        m.set (V::kick, base + 9, 104.0);
                    }
                    m.set (V::snare, base + 4, 126.0);
                    m.set (V::snare, base + 12, 126.0);
                    const V cymbal = complexity > 0.55 ? V::ride : V::closedHat;
                    for (int s = 0; s < 16; s += 2)
                        m.set (cymbal, base + s, (s % 4 == 0) ? 106.0 : 88.0);
                    break;
                }

                case Style::lofiChill:
                {
                    m.set (V::kick, base + 0, 104.0);
                    if (syncopation > 0.30)
                        m.set (V::kick, base + 7, 86.0);
                    if (density > 0.40)
                        m.set (V::kick, base + 10, 92.0);

                    m.set (V::snare, base + 4, 96.0);
                    m.set (V::snare, base + 12, 98.0);
                    if (complexity > 0.35)
                        m.set (V::crossStick, base + 12, 74.0);
                    for (int s = 0; s < 16; s += 2)
                        if (density > 0.30 || s % 4 == 0)
                            m.set (V::closedHat, base + s, (s % 4 == 0) ? 72.0 : 50.0);
                    if (complexity > 0.55 && isEvenBar)
                        m.set (V::shaker, base + 14, 46.0);
                    break;
                }
            }

            // Seeded subtle syncopation variation on non-final bars
            if (! isLastBar && syncopation > 0.45 && rng.next01() < syncopation * 0.45)
            {
                const int extraKick = (rng.nextU64() & 1u) ? 11 : 15;
                if (m.get (V::kick, base + extraKick) == 0)
                    m.set (V::kick, base + extraKick, 82.0 + 14.0 * rng.next01());
            }
        }

        if (rawSpec.turnaroundFill && bars >= 2)
            addTurnaroundFill (m, rawSpec.style, totalSteps, complexity, rng);

        // Deterministic velocity humanization
        if (humanize > 0.0)
        {
            const double spread = humanize * 16.0;
            for (auto& [voice, lane] : m.rows)
                for (int s = 0; s < totalSteps; ++s)
                    if (lane[static_cast<size_t> (s)] > 0)
                    {
                        const double delta = rng.nextSigned() * spread;
                        lane[static_cast<size_t> (s)] = clampVel (static_cast<double> (lane[static_cast<size_t> (s)]) + delta);
                    }
        }

        RhythmPattern out;
        out.style = rawSpec.style;
        out.bars = bars;
        out.steps = totalSteps;
        out.recommendedBpm = info.defaultBpm;
        out.swing = swing;
        out.grid.steps = totalSteps;

        for (const auto voice : grooves::allVoices())
        {
            const auto it = m.rows.find (voice);
            if (it == m.rows.end())
                continue;
            if (std::any_of (it->second.begin(), it->second.end(), [] (std::uint8_t v) { return v > 0; }))
                out.grid.rows.emplace_back (voice, std::move (it->second));
        }
        return out;
    }

    std::vector<RhythmSlot> extractBassSlots (const RhythmPattern& pattern)
    {
        std::vector<int> onsets;
        const auto* kick = pattern.stepsFor (V::kick);
        if (kick != nullptr)
        {
            for (int s = 0; s < pattern.steps && s < static_cast<int> (kick->size()); ++s)
                if ((*kick)[static_cast<size_t> (s)] > 0)
                    onsets.push_back (s);
        }
        // Fallback if a custom pattern had no kicks: anchor on bar downbeats & half-bars.
        if (onsets.empty())
            for (int s = 0; s < pattern.steps; s += 8)
                onsets.push_back (s);

        std::vector<RhythmSlot> slots;
        slots.reserve (onsets.size());
        for (size_t i = 0; i < onsets.size(); ++i)
        {
            const int s = onsets[i];
            const int next = (i + 1 < onsets.size()) ? onsets[i + 1] : pattern.steps;
            const int gapSteps = std::max (1, std::min (8, next - s));
            const double vel = (kick != nullptr && s < static_cast<int> (kick->size()) && (*kick)[static_cast<size_t> (s)] > 0)
                                   ? static_cast<double> ((*kick)[static_cast<size_t> (s)]) / 127.0
                                   : 0.82;
            RhythmSlot slot;
            slot.startBeat = static_cast<double> (s) * beatsPerStep;
            slot.lengthBeats = static_cast<double> (gapSteps) * beatsPerStep * 0.92;
            slot.velocity = static_cast<float> (std::clamp (vel, 0.45, 0.96));
            slot.accent = (s % 16 == 0) || (s % 8 == 0);
            slot.downstroke = true;
            slots.push_back (slot);
        }
        return slots;
    }

    std::vector<RhythmSlot> extractCompSlots (const RhythmPattern& pattern)
    {
        // Style-informed harmonic comping rhythm locked to the bar grid.
        struct HitDef { int step; int lenSteps; float vel; bool accent; bool down; };
        std::vector<HitDef> barPattern;
        switch (pattern.style)
        {
            case Style::popRock:
                barPattern = { { 0, 4, 0.88f, true, true }, { 4, 2, 0.72f, false, false }, { 6, 4, 0.80f, true, true },
                               { 10, 2, 0.70f, false, false }, { 12, 4, 0.82f, false, true } };
                break;
            case Style::house:
                barPattern = { { 0, 3, 0.86f, true, true }, { 3, 3, 0.78f, false, true }, { 6, 4, 0.82f, true, true },
                               { 12, 4, 0.80f, false, true } };
                break;
            case Style::funk:
                barPattern = { { 0, 2, 0.90f, true, true }, { 3, 1, 0.74f, false, false }, { 6, 2, 0.82f, true, true },
                               { 10, 2, 0.78f, false, false }, { 14, 2, 0.80f, true, false } };
                break;
            case Style::latin:
                barPattern = { { 0, 3, 0.88f, true, true }, { 3, 3, 0.78f, false, false }, { 6, 4, 0.84f, true, true },
                               { 10, 3, 0.76f, false, false }, { 13, 3, 0.80f, false, true } };
                break;
            case Style::metalRock:
                barPattern = { { 0, 2, 0.94f, true, true }, { 2, 2, 0.82f, false, true }, { 4, 4, 0.90f, true, true },
                               { 8, 2, 0.92f, true, true }, { 10, 2, 0.84f, false, true }, { 12, 4, 0.90f, true, true } };
                break;
            case Style::hipHop:
            case Style::rnb:
            case Style::lofiChill:
                barPattern = { { 0, 6, 0.80f, true, true }, { 6, 6, 0.72f, false, false }, { 12, 4, 0.74f, false, true } };
                break;
        }

        std::vector<RhythmSlot> slots;
        slots.reserve (barPattern.size() * static_cast<size_t> (pattern.bars));
        for (int bar = 0; bar < pattern.bars; ++bar)
        {
            const int base = bar * 16;
            for (const auto& h : barPattern)
            {
                if (base + h.step >= pattern.steps)
                    break;
                RhythmSlot slot;
                slot.startBeat = static_cast<double> (base + h.step) * beatsPerStep;
                slot.lengthBeats = static_cast<double> (std::min (h.lenSteps, pattern.steps - (base + h.step))) * beatsPerStep;
                slot.velocity = h.vel;
                slot.accent = h.accent;
                slot.downstroke = h.down;
                slots.push_back (slot);
            }
        }
        return slots;
    }

    ApplyResult applyToProject (Project& song, Id patternId, const RhythmPattern& pattern, const ApplyOptions& options)
    {
        ApplyResult result;
        if (song.findPattern (patternId) == nullptr || pattern.steps <= 0)
            return result;

        // Ensure instruments exist first (adding one may reallocate song.instruments).
        std::vector<std::pair<Id, const std::vector<std::uint8_t>*>> writableRows;
        for (const auto& [voice, steps] : pattern.grid.rows)
        {
            if (options.lockedVoices.count (voice) != 0)
            {
                ++result.voicesSkippedLocked;
                continue;
            }
            auto id = findInstrumentForVoice (song, voice);
            if (id == invalidId)
            {
                const auto sample = options.sampleFor ? options.sampleFor (voice) : std::string();
                if (! sample.empty())
                {
                    id = song.addInstrument (grooves::voiceName (voice), InstrumentKind::sampler);
                    if (auto* inst = song.findInstrument (id))
                    {
                        inst->sampler.file = sample;
                        if (voice == V::closedHat || voice == V::openHat || voice == V::pedalHat)
                            inst->sampler.cutGroup = 1;
                    }
                }
                else
                {
                    const auto b = builtInFor (voice);
                    id = song.addInstrument (grooves::voiceName (voice), b.kind);
                    if (auto* inst = song.findInstrument (id))
                        inst->preset = b.style;
                }
                ++result.instrumentsAdded;
            }
            writableRows.emplace_back (id, &steps);
        }

        auto* p = song.findPattern (patternId);
        if (p == nullptr)
            return result;

        p->lengthSteps = std::clamp (pattern.steps, 1, maxPatternSteps);
        for (auto& [inst, lane] : p->steps)
            lane.resize (static_cast<size_t> (p->lengthSteps), 0);

        for (const auto& [id, steps] : writableRows)
        {
            auto& lane = p->steps[id];
            lane.assign (static_cast<size_t> (p->lengthSteps), 0);
            for (size_t s = 0; s < steps->size() && s < lane.size(); ++s)
            {
                lane[s] = (*steps)[s];
                if (lane[s] > 0)
                    ++result.stepsWritten;
            }
        }

        if (options.applySwing)
            song.swing = std::clamp (pattern.swing, 0.0, 1.0);
        if (options.applyBpm)
            song.setTempo (pattern.recommendedBpm);
        song.changed();
        return result;
    }

    double makeAuditionCopy (Project& copy, const RhythmPattern& pattern, const ApplyOptions& options, int repeats)
    {
        for (auto& track : copy.tracks)
            for (auto& clip : track.clips)
                clip.muted = true;
        const auto patId = copy.addPattern ("Rhythm audition");
        (void) applyToProject (copy, patId, pattern, options);
        const auto* pat = copy.findPattern (patId);
        const auto trackId = copy.addTrack ("Rhythm audition", TrackKind::midi);
        if (pat == nullptr || copy.findTrack (trackId) == nullptr)
            return 0.0;
        const double len = pat->lengthBeats();
        for (int i = 0; i < std::max (1, repeats); ++i)
            (void) copy.addPatternClip (trackId, patId, len * i);
        return len * std::max (1, repeats);
    }
}
