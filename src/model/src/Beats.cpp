#include <ms/model/Beats.h>
#include <ms/model/Roles.h>
#include <ms/model/Scales.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>

namespace ms::model::beats
{
    namespace
    {
        using roles::Role;

        bool plays (const Instrument& i, Part part)
        {
            switch (part)
            {
                case Part::kick:    return i.kind == InstrumentKind::kick;
                case Part::snare:   return i.kind == InstrumentKind::snare;
                case Part::clap:    return i.kind == InstrumentKind::clap;
                case Part::hat:     return i.kind == InstrumentKind::hat;
                case Part::openHat: return i.kind == InstrumentKind::openHat;
                case Part::bass:    break;
            }
            return false;
        }

        /** The role set on the instrument's own mixer channel, else the one its name or sound suggests. */
        Role roleOf (const Project& song, const Instrument& i)
        {
            if (i.mixerChannel > 0 && i.mixerChannel < static_cast<int> (song.mixer.size()))
            {
                const auto& set = song.mixer[static_cast<size_t> (i.mixerChannel)].role;
                if (const auto r = roles::fromId (set); ! set.empty() && r)
                    return *r;
            }
            return roles::guessFromInstrument (i, song.roleRules);
        }

        bool isBass (const Project& song, const Instrument& i)
        {
            if (isDrum (i.kind))
                return false;
            const auto r = roleOf (song, i);
            return r == Role::bass || r == Role::sub || r == Role::synthBass;
        }

        void markBass (Project& song, Id id)
        {
            if (auto* inst = song.findInstrument (id))
            {
                inst->preset = "bass";
                if (inst->mixerChannel > 0 && inst->mixerChannel < static_cast<int> (song.mixer.size()))
                    song.mixer[static_cast<size_t> (inst->mixerChannel)].role = "bass";
            }
        }

        enum class Group { drums, hats, bass, melody };

        Group groupOf (const Project& song, const Instrument& i)
        {
            if (i.kind == InstrumentKind::hat || i.kind == InstrumentKind::openHat)
                return Group::hats;
            if (isDrum (i.kind))
                return Group::drums;
            if (isBass (song, i))
                return Group::bass;
            switch (roleOf (song, i))
            {
                case Role::hiHat: case Role::openHat: case Role::ride: case Role::cymbals: return Group::hats;
                case Role::kick: case Role::snare: case Role::clap: case Role::toms: case Role::percussion: case Role::shaker: case Role::tambourine:
                case Role::conga: case Role::bongo: case Role::snap: case Role::room: case Role::drumBus: return Group::drums;
                default: return Group::melody;
            }
        }

        std::vector<std::uint8_t>& lane (Pattern& p, Id instrument)
        {
            auto& l = p.steps[instrument];
            l.resize (static_cast<size_t> (std::max (0, p.lengthSteps)), 0);
            return l;
        }

        int count (const std::vector<std::uint8_t>& l)
        {
            return static_cast<int> (std::count_if (l.begin(), l.end(), [] (std::uint8_t v) { return v > 0; }));
        }

        int stepsOf (const Pattern& p, Id instrument)
        {
            const auto it = p.steps.find (instrument);
            return it == p.steps.end() ? 0 : count (it->second);
        }

        /** A small, repeatable number in [-spread, spread] for one step. */
        int jitter (Id pattern, Id instrument, int step, int spread)
        {
            if (spread <= 0)
                return 0;
            std::uint64_t h = 1469598103934665603ull;
            for (const auto v : { static_cast<std::uint64_t> (pattern), static_cast<std::uint64_t> (instrument), static_cast<std::uint64_t> (step) })
            {
                h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
                h *= 1099511628211ull;
            }
            return static_cast<int> (h % static_cast<std::uint64_t> (2 * spread + 1)) - spread;
        }

        scale::SongKey songKey (const Project& song)
        {
            if (const auto k = scale::parseSongKey (song.info[SongField::key]))
                return *k;
            return { 0, scale::Mode::minor };
        }
    }

    Id find (const Project& song, Part part)
    {
        for (const auto& i : song.instruments)
            if (part == Part::bass ? isBass (song, i) : plays (i, part))
                return i.id;
        return invalidId;
    }

    int addStarterKit (Project& song)
    {
        struct Wanted { Part part; const char* name; InstrumentKind kind; };
        constexpr Wanted kit[] { { Part::kick, "Kick", InstrumentKind::kick },
                                 { Part::snare, "Snare", InstrumentKind::snare },
                                 { Part::clap, "Clap", InstrumentKind::clap },
                                 { Part::hat, "Closed hat", InstrumentKind::hat },
                                 { Part::openHat, "Open hat", InstrumentKind::openHat },
                                 { Part::bass, "808 bass", InstrumentKind::synth } };
        int added = 0;
        for (const auto& w : kit)
        {
            if (find (song, w.part) != invalidId)
                continue;
            const auto id = song.addInstrument (w.name, w.kind);
            if (w.kind == InstrumentKind::synth)
                markBass (song, id);
            ++added;
        }
        if (added > 0)
            song.changed();
        return added;
    }

    int placeBackbeat (Project& song, Id patternId)
    {
        auto* p = song.findPattern (patternId);
        if (p == nullptr)
            return 0;
        int rows = 0;
        auto write = [&] (Id instrument, std::initializer_list<int> beatSteps)
        {
            if (instrument == invalidId || stepsOf (*p, instrument) > 0)
                return;
            auto& l = lane (*p, instrument);
            for (int bar = 0; bar * 16 < p->lengthSteps; ++bar)
                for (const auto s : beatSteps)
                    if (bar * 16 + s < p->lengthSteps)
                        l[static_cast<size_t> (bar * 16 + s)] = 100;
            ++rows;
        };
        write (find (song, Part::kick), { 0, 8, 10 });
        auto snare = find (song, Part::snare);
        write (snare != invalidId ? snare : find (song, Part::clap), { 4, 12 });
        if (rows > 0)
            song.changed();
        return rows;
    }

    int fillEighths (Project& song, Id patternId)
    {
        auto* p = song.findPattern (patternId);
        const auto hat = find (song, Part::hat);
        if (p == nullptr || hat == invalidId)
            return 0;
        auto& l = lane (*p, hat);
        int set = 0;
        for (size_t s = 0; s < l.size(); s += 2)
            if (l[s] == 0)
            {
                l[s] = s % 4 == 0 ? 100 : 72;
                ++set;
            }
        if (set > 0)
            song.changed();
        return set;
    }

    const std::vector<Feel>& feels()
    {
        static const std::vector<Feel> list {
            { "straight", "Straight", 0.0, 0, 0 },
            { "laidBack", "Laid back", 0.35, 10, 22 },
            { "bouncy", "Bouncy", 0.15, 6, 34 } };
        return list;
    }

    const Feel* findFeel (std::string_view id) noexcept
    {
        for (const auto& f : feels())
            if (id == f.id)
                return &f;
        return nullptr;
    }

    int applyFeel (Project& song, Id patternId, const Feel& feel, bool hatsOnly)
    {
        auto* p = song.findPattern (patternId);
        if (p == nullptr)
            return 0;
        int changed = 0;
        for (auto& [instrument, l] : p->steps)
        {
            const auto* inst = song.findInstrument (instrument);
            if (inst == nullptr || groupOf (song, *inst) == Group::melody || groupOf (song, *inst) == Group::bass
                || (hatsOnly && groupOf (song, *inst) != Group::hats))
                continue;
            for (size_t s = 0; s < l.size(); ++s)
            {
                if (l[s] == 0)
                    continue;
                const auto step = static_cast<int> (s);
                const int base = step % 4 == 0 ? 104 : step % 2 == 0 ? 104 - feel.offbeatDrop / 2 : 104 - feel.offbeatDrop;
                const auto v = static_cast<std::uint8_t> (std::clamp (base + jitter (patternId, instrument, step, feel.velocitySpread), 1, 127));
                if (v != l[s])
                {
                    l[s] = v;
                    ++changed;
                }
            }
        }
        const bool swingChanged = std::abs (song.swing - feel.swing) > 1e-9;
        song.swing = feel.swing;
        if (changed > 0 || swingChanged)
            song.changed();
        return changed;
    }

    int bassFromKick (Project& song, Id patternId)
    {
        auto* p = song.findPattern (patternId);
        const auto kick = find (song, Part::kick);
        if (p == nullptr || kick == invalidId || stepsOf (*p, kick) == 0)
            return 0;
        auto bass = find (song, Part::bass);
        if (bass == invalidId)
        {
            bass = song.addInstrument ("808 bass", InstrumentKind::synth);
            markBass (song, bass);
            p = song.findPattern (patternId);
        }
        const auto key = songKey (song);
        int root = 36 + key.tonic;   // C2 and up: keep the line between E1 and E2
        if (root > 40)
            root -= 12;

        const auto& kicks = lane (*p, kick);
        std::vector<int> hits;
        for (size_t s = 0; s < kicks.size(); ++s)
            if (kicks[s] > 0)
                hits.push_back (static_cast<int> (s));

        auto& notes = p->notes[bass];
        notes.clear();
        for (size_t n = 0; n < hits.size(); ++n)
        {
            const int next = n + 1 < hits.size() ? hits[n + 1] : p->lengthSteps;
            Note note;
            note.startBeat = hits[n] * beatsPerStep;
            note.lengthBeats = std::clamp (next - hits[n], 1, 4) * beatsPerStep;
            note.key = root;
            note.velocity = std::clamp (kicks[static_cast<size_t> (hits[n])] / 127.0f, 0.3f, 1.0f);
            (void) song.addNote (patternId, bass, note);
            p = song.findPattern (patternId);
        }
        song.changed();
        return static_cast<int> (hits.size());
    }

    const std::vector<Section>& songShape()
    {
        static const std::vector<Section> shape {
            { "Intro", 8, false, true, false, true },
            { "A", 16, true, true, true, false },
            { "B", 16, true, true, true, true },
            { "Break", 8, false, false, false, true },
            { "A", 16, true, true, true, true },
            { "Outro", 8, false, true, false, true } };
        return shape;
    }

    BuildResult buildSong (Project& song, Id patternId, double startBeat)
    {
        BuildResult result;
        const auto* source = song.findPattern (patternId);
        if (source == nullptr || source->lengthBeats() <= 0.0)
            return result;
        const Pattern loop = *source;   // copied: adding patterns can move it

        constexpr const char* groupNames[] { "Drums", "Hats", "Bass", "Melody" };
        Id groupPattern[4] {};
        for (int g = 0; g < 4; ++g)
        {
            Pattern part;
            for (const auto& [instrument, l] : loop.steps)
                if (const auto* inst = song.findInstrument (instrument); inst != nullptr && static_cast<int> (groupOf (song, *inst)) == g && count (l) > 0)
                    part.steps[instrument] = l;
            for (const auto& [instrument, n] : loop.notes)
                if (const auto* inst = song.findInstrument (instrument); inst != nullptr && static_cast<int> (groupOf (song, *inst)) == g && ! n.empty())
                    part.notes[instrument] = n;
            if (part.steps.empty() && part.notes.empty())
                continue;
            for (const auto& [instrument, c] : loop.controls)
                if (part.steps.count (instrument) != 0 || part.notes.count (instrument) != 0)
                    part.controls[instrument] = c;
            const auto id = song.addPattern (loop.name + " " + groupNames[g]);
            auto* made = song.findPattern (id);
            if (made == nullptr)
                continue;
            part.id = id;
            part.name = made->name;
            part.colour = made->colour;
            part.lengthSteps = loop.lengthSteps;
            part.timeSigNumerator = loop.timeSigNumerator;
            part.timeSigDenominator = loop.timeSigDenominator;
            *made = std::move (part);
            groupPattern[g] = id;
        }

        const auto barBeats = song.beatsPerBar();
        for (int g = 0; g < 4; ++g)
        {
            if (groupPattern[g] == invalidId)
                continue;
            const auto track = song.addTrack (groupNames[g]);
            ++result.tracks;
            auto at = startBeat;
            for (const auto& section : songShape())
            {
                const auto length = section.bars * barBeats;
                const bool on = g == 0 ? section.drums : g == 1 ? section.hats : g == 2 ? section.bass : section.melody;
                if (on)
                {
                    // One clip per section: a pattern clip longer than its pattern repeats it.
                    const auto clipId = song.addPatternClip (track, groupPattern[g], at);
                    if (auto* t = song.findTrack (track))
                        for (auto& c : t->clips)
                            if (c.id == clipId)
                                c.lengthBeats = length;
                    ++result.clips;
                }
                at += length;
            }
            result.endBeat = at;
        }
        if (result.tracks > 0)
        {
            auto at = startBeat;
            for (const auto& section : songShape())
            {
                (void) song.addMarker (at, section.name);
                at += section.bars * barBeats;
            }
        }
        song.changed();
        return result;
    }

    bool hasKickAndSnare (const Project& song)
    {
        const auto kick = find (song, Part::kick);
        const auto snare = find (song, Part::snare), clap = find (song, Part::clap);
        for (const auto& p : song.patterns)
            if (kick != invalidId && stepsOf (p, kick) >= 2 && ((snare != invalidId && stepsOf (p, snare) > 0) || (clap != invalidId && stepsOf (p, clap) > 0)))
                return true;
        return false;
    }

    bool hasHats (const Project& song)
    {
        for (const auto& p : song.patterns)
            for (const auto& [instrument, l] : p.steps)
                if (const auto* inst = song.findInstrument (instrument); inst != nullptr && groupOf (song, *inst) == Group::hats && count (l) >= 6)
                    return true;
        return false;
    }

    bool hasFeel (const Project& song)
    {
        if (song.swing > 0.0)
            return true;
        for (const auto& p : song.patterns)
            for (const auto& [instrument, l] : p.steps)
                if (const auto* inst = song.findInstrument (instrument); inst != nullptr && groupOf (song, *inst) == Group::hats)
                {
                    std::set<std::uint8_t> values;
                    for (const auto v : l)
                        if (v > 0)
                            values.insert (v);
                    if (values.size() >= 3)
                        return true;
                }
        return false;
    }

    bool hasBassLine (const Project& song)
    {
        const auto kick = find (song, Part::kick);
        if (kick == invalidId)
            return false;
        for (const auto& p : song.patterns)
        {
            if (stepsOf (p, kick) == 0)
                continue;
            for (const auto& [instrument, n] : p.notes)
                if (const auto* inst = song.findInstrument (instrument); inst != nullptr && isBass (song, *inst) && ! n.empty())
                    return true;
        }
        return false;
    }

    bool hasMelody (const Project& song)
    {
        for (const auto& t : song.tracks)
            for (const auto& c : t.clips)
                if (c.kind == ClipKind::audio)
                    return true;
        for (const auto& p : song.patterns)
            for (const auto& [instrument, n] : p.notes)
                if (const auto* inst = song.findInstrument (instrument); inst != nullptr && ! n.empty() && groupOf (song, *inst) == Group::melody)
                    return true;
        return false;
    }

    bool isSong (const Project& song)
    {
        double end = 0.0;
        for (const auto& t : song.tracks)
            for (const auto& c : t.clips)
                end = std::max (end, c.endBeat());
        return end >= 32.0 * song.beatsPerBar() - 1e-9;
    }
}
