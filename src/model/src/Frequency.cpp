#include <ms/model/Frequency.h>
#include <ms/model/Routing.h>
#include <ms/model/Stage.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace ms::model::frequency
{
    namespace
    {
        using roles::Role;

        struct Entry { Role role; RoleAdvice advice; int priority; };
        // Our own starting points, from common mixing practice. Ranges in Hz.
        const std::array<Entry, 54> table { {
            { Role::none,           { 0,   {},              {},             "" }, 0 },
            { Role::leadVocal,      { 90,  { 150, 1000 },   { 2000, 5000 },  "The words live between 2 and 5 kHz; clear room for them there before boosting anything." }, 10 },
            { Role::backingVocal,   { 150, { 200, 1500 },   { 3000, 8000 },  "Keep backing vocals thinner than the lead: a higher low cut and a little less around 3 kHz." }, 6 },
            { Role::kick,           { 30,  { 40, 100 },     { 2000, 5000 },  "The weight is at 40 to 100 Hz and the click at 2 to 5 kHz; decide with the bass who owns the lowest octave." }, 9 },
            { Role::snare,          { 80,  { 150, 300 },    { 2000, 6000 },  "Body around 200 Hz, crack between 2 and 6 kHz." }, 8 },
            { Role::hiHat,          { 300, { 6000, 14000 }, { 8000, 12000 }, "Nothing useful lives low in a hi-hat; a high low cut keeps it out of the vocal's way." }, 3 },
            { Role::toms,           { 60,  { 80, 300 },     { 3000, 5000 },  "Toms ring in the low mids; the attack sits around 3 to 5 kHz." }, 4 },
            { Role::cymbals,        { 300, { 3000, 16000 }, { 8000, 14000 }, "Cymbals are mostly air; cut the lows and watch harshness around 3 kHz." }, 3 },
            { Role::percussion,     { 150, { 300, 6000 },   { 2000, 8000 },  "Percussion adds rhythm above the drums; keep it out of the low mids." }, 3 },
            { Role::drumBus,        { 25,  { 40, 8000 },    { 2000, 5000 },  "Shape the kit as a whole here; fix single drums on their own channels." }, 7 },
            { Role::bass,           { 30,  { 40, 250 },     { 700, 1500 },   "The notes are heard at 700 Hz to 1.5 kHz, especially on small speakers; the weight is below 250 Hz." }, 9 },
            { Role::sub,            { 25,  { 25, 80 },      { 40, 60 },      "A sub is felt more than heard; keep everything else out of its octave." }, 8 },
            { Role::piano,          { 60,  { 100, 4000 },   { 1000, 4000 },  "A piano covers most of the range; thin its lows when the bass plays." }, 5 },
            { Role::keys,           { 100, { 200, 4000 },   { 1000, 3000 },  "Keys fill the middle; cut lows so they sit above the bass." }, 4 },
            { Role::organ,          { 80,  { 100, 3000 },   { 800, 2500 },   "Organs build up in the low mids; a small dip around 300 Hz often clears the mix." }, 4 },
            { Role::pad,            { 150, { 200, 5000 },   { 1000, 4000 },  "Pads fill space; cut the lows hard so kick and bass stay clear." }, 2 },
            { Role::synthLead,      { 120, { 300, 5000 },   { 1500, 4000 },  "A lead synth competes with the vocal around 2 kHz; let it give way when both play." }, 7 },
            { Role::pluck,          { 150, { 300, 6000 },   { 2000, 6000 },  "Plucks are mostly attack; they need little below 200 Hz." }, 3 },
            { Role::acousticGuitar, { 100, { 150, 5000 },   { 3000, 6000 },  "The body booms around 200 Hz; the strings sparkle at 3 to 6 kHz." }, 5 },
            { Role::electricGuitar, { 90,  { 150, 4000 },   { 1500, 3500 },  "Rhythm guitars crowd the vocal around 2 to 3 kHz; pan them out and dip there if needed." }, 5 },
            { Role::leadGuitar,     { 100, { 300, 5000 },   { 1500, 4000 },  "A lead guitar takes the vocal's place between lines; keep it out of the way while the vocal sings." }, 7 },
            { Role::strings,        { 100, { 200, 6000 },   { 2000, 6000 },  "Strings fill the middle and the top; cut their lows under a busy mix." }, 4 },
            { Role::brass,          { 100, { 200, 5000 },   { 1000, 3000 },  "Brass is loud at 1 to 3 kHz; watch it against the vocal." }, 4 },
            { Role::woodwind,       { 120, { 250, 6000 },   { 1500, 4000 },  "Woodwinds sit with the vocal; give one of them the space at a time." }, 4 },
            { Role::openHat,        { 250, { 5000, 14000 }, { 6000, 10000 }, "An open hat's wash covers the vocal at 2.5 to 5 kHz; a dynamic dip at 6 to 10 kHz tames the sizzle." }, 3 },
            { Role::ride,           { 300, { 3000, 14000 }, { 4000, 6000 },  "The bell pokes out at 1 to 3 kHz; the stick ping sits around 5 kHz." }, 3 },
            { Role::clap,           { 150, { 800, 8000 },   { 1500, 4000 },  "A clap is mostly attack above 1 kHz; soften it a little when it doubles the snare." }, 6 },
            { Role::room,           { 80,  { 100, 8000 },   { 200, 2000 },   "Room mics give the kit size; keep them dark so the cymbal wash stays away from the vocal." }, 3 },
            { Role::synthBass,      { 30,  { 35, 300 },     { 600, 2000 },   "A synth bass carries its notes in its harmonics around 1 kHz; the weight sits below 120 Hz." }, 9 },
            { Role::fx,             { 200, { 300, 10000 },  {},              "Effects and risers rarely need lows; cut them so they never cloud the beat." }, 1 },
            // ADR-0215: more exact roles, each with its broader role's priority.
            { Role::acousticPiano,    { 50,  { 80, 4000 },    { 2000, 5000 },  "Let an exposed piano keep its low strings; thin them only when a bass plays." }, 5 },
            { Role::classicalNylon,   { 80,  { 100, 4000 },   { 2000, 4000 },  "Nylon strings are warm at 200 to 400 Hz and soft on top; add air gently or the nails click." }, 5 },
            { Role::dreadnoughtSteel, { 90,  { 100, 5000 },   { 3000, 6000 },  "A dreadnought booms around 100 to 200 Hz; tame that before you brighten the strum." }, 5 },
            { Role::auditoriumGuitar, { 90,  { 120, 5000 },   { 3000, 6000 },  "An auditorium body is already even; small cuts around 200 Hz are usually enough." }, 5 },
            { Role::concertGuitar,    { 100, { 150, 5000 },   { 2500, 5000 },  "A concert body is light in the lows; keep the finger detail at 2.5 to 5 kHz clear." }, 5 },
            { Role::parlorGuitar,     { 110, { 200, 4500 },   { 1500, 4000 },  "A parlor guitar is mostly middle; check 400 to 900 Hz for a boxy tone in the full mix." }, 5 },
            { Role::mutedGuitar,      { 100, { 150, 3500 },   { 1500, 3000 },  "Muted notes thump around 150 to 250 Hz; keep that clear of the bass and let the pick through." }, 5 },
            { Role::electricGuitarS,  { 90,  { 150, 5000 },   { 2500, 5000 },  "A bright single coil gets glassy at 3 to 5 kHz; dip there when the vocal sings." }, 5 },
            { Role::electricGuitarT,  { 90,  { 150, 5000 },   { 2000, 4000 },  "The bridge pickup bites at 2 to 4 kHz; soften that edge before cutting the body." }, 5 },
            { Role::violins,          { 180, { 200, 8000 },   { 2000, 5000 },  "Violins have nothing useful below 190 Hz; watch the bow's edge at 2 to 5 kHz." }, 4 },
            { Role::cellos,           { 60,  { 65, 4000 },    { 800, 2500 },   "Cellos reach down to 65 Hz and meet the bass there; decide who carries that octave." }, 4 },
            { Role::violas,           { 120, { 130, 5000 },   { 1000, 3000 },  "Violas fill 200 Hz to 1 kHz between violins and cellos; keep that range uncrowded." }, 4 },
            { Role::trumpets,         { 150, { 180, 6000 },   { 2000, 5000 },  "Trumpets cut hardest at 2 to 5 kHz; ease them there when the vocal sings." }, 4 },
            { Role::trombones,        { 70,  { 80, 4000 },    { 500, 2000 },   "Trombones carry weight at 100 to 300 Hz; keep it clear of the bass and guitars." }, 4 },
            { Role::saxophones,       { 90,  { 120, 5000 },   { 1000, 3500 },  "A sax sits right where a voice does; give one of them the 1 to 3 kHz range at a time." }, 4 },
            { Role::flutes,           { 200, { 250, 7000 },   { 2000, 6000 },  "A flute is a clean tone plus breath; the air is at 5 to 9 kHz, and lows are only room noise." }, 4 },
            { Role::clarinets,        { 120, { 150, 5000 },   { 1000, 3000 },  "A clarinet is woody at 200 to 500 Hz and can turn hollow; go easy on cuts there." }, 4 },
            { Role::oboes,            { 200, { 230, 6000 },   { 1000, 3000 },  "An oboe is nasal at 1 to 1.5 kHz; a small dip there helps it blend." }, 4 },
            { Role::bassoons,         { 50,  { 58, 3000 },    { 400, 1200 },   "A bassoon reaches the bass range; keep its lows when it carries the line, thin them when it doubles." }, 4 },
            // ADR-0231: single percussion parts.
            { Role::shaker,           { 400, { 3000, 14000 }, { 5000, 9000 },  "A shaker is all top; cut its lows high and ease 3.5 to 5 kHz so the vocal stays in front." }, 3 },
            { Role::tambourine,       { 300, { 2000, 14000 }, { 6000, 9000 },  "The jingles ring at 6 to 8 kHz; a narrow cut there keeps them bright without tiring the ear." }, 3 },
            { Role::conga,            { 90,  { 150, 4000 },   { 2500, 4000 },  "The body is at 150 to 220 Hz and the slap at 2.5 to 4 kHz; the boxy part is in between." }, 3 },
            { Role::bongo,            { 150, { 250, 5000 },   { 3500, 5000 },  "Bongos sit above the congas; a hollow tone comes from 650 to 900 Hz." }, 3 },
            { Role::snap,             { 300, { 1000, 9000 },  { 1000, 2000 },  "A snap needs some body at 1 to 1.5 kHz; the piercing part is at 3.5 to 5 kHz." }, 6 },
        } };

        const Entry& entryFor (Role r) noexcept
        {
            for (const auto& e : table)
                if (e.role == r)
                    return e;
            return table.front();
        }

        bool validChannel (const Project& p, int c) noexcept { return c > 0 && c < static_cast<int> (p.mixer.size()); }

        // The Studio EQ's bells (bands 2 to 6) and their default frequencies (dsp::studioEq).
        constexpr std::array<double, 5> bellDefaults { 150.0, 350.0, 1000.0, 3000.0, 5000.0 };

        std::string hz (double f)
        {
            char buf[32];
            if (f >= 1000.0)
                std::snprintf (buf, sizeof buf, f >= 10000.0 ? "%.0f kHz" : "%.1f kHz", f / 1000.0);
            else
                std::snprintf (buf, sizeof buf, "%.0f Hz", f);
            std::string s (buf);
            if (const auto at = s.find (".0 kHz"); at != std::string::npos)
                s.erase (at, 2);
            return s;
        }
    }

    const RoleAdvice& advice (roles::Role r) noexcept { return entryFor (r).advice; }
    int priority (roles::Role r) noexcept { return entryFor (r).priority; }

    int studioEqSlot (const Project& p, int channel)
    {
        if (! validChannel (p, channel))
            return -1;
        const auto& fx = p.mixer[static_cast<size_t> (channel)].effects;
        for (size_t i = 0; i < fx.size(); ++i)
            if (fx[i].type == studioEqType)
                return static_cast<int> (i);
        return -1;
    }

    int ensureStudioEq (Project& p, int channel)
    {
        if (const auto slot = studioEqSlot (p, channel); slot >= 0)
            return slot;
        if (! validChannel (p, channel))
            return -1;
        auto& fx = p.mixer[static_cast<size_t> (channel)].effects;
        if (static_cast<int> (fx.size()) >= MixerChannel::maxEffects)
            return -1;
        Effect e;
        e.id = p.newId();
        e.type = studioEqType;
        fx.insert (fx.begin(), e);   // first, so later compression hears the cleaned-up signal
        return 0;
    }

    float lowCutOf (const Project& p, int channel)
    {
        float best = 20.0f;
        if (! validChannel (p, channel))
            return best;
        for (const auto& e : p.mixer[static_cast<size_t> (channel)].effects)
            if (! e.bypassed && (e.type == studioEqType || e.type == "eq"))
                if (const auto it = e.params.find ("lowCut"); it != e.params.end())
                    best = std::max (best, it->second);
        return best;
    }

    bool setLowCut (Project& p, int channel, float hz)
    {
        const auto slot = ensureStudioEq (p, channel);
        if (slot < 0)
            return false;
        p.mixer[static_cast<size_t> (channel)].effects[static_cast<size_t> (slot)].params["lowCut"] = std::clamp (hz, 20.0f, 1000.0f);
        return true;
    }

    std::vector<int> lowCutChannels (const Project& p)
    {
        std::vector<int> out;
        for (const auto c : stage::stageChannels (p))
            if (advice (roles::channelRole (p, c).role).lowCutHz >= 60.0)
                out.push_back (c);
        return out;
    }

    bool lowCutsSet (const Project& p)
    {
        const auto list = lowCutChannels (p);
        return ! list.empty() && std::all_of (list.begin(), list.end(), [&p] (int c)
        {
            return lowCutOf (p, c) >= 0.5 * advice (roles::channelRole (p, c).role).lowCutHz;
        });
    }

    int givesWay (roles::Role a, roles::Role b) noexcept
    {
        const auto pa = priority (a), pb = priority (b);
        return pa == pb ? -1 : (pa < pb ? 0 : 1);
    }

    std::string adviceFor (const Project& p, const Clash& clash)
    {
        if (! validChannel (p, clash.a) || ! validChannel (p, clash.b))
            return {};
        const auto ra = roles::channelRole (p, clash.a).role, rb = roles::channelRole (p, clash.b).role;
        const auto& na = p.mixer[static_cast<size_t> (clash.a)].name;
        const auto& nb = p.mixer[static_cast<size_t> (clash.b)].name;
        const auto centre = std::sqrt (std::max (1.0, clash.band.lowHz) * std::max (1.0, clash.band.highHz));
        const auto lowEnd = clash.band.highHz <= 160.0;
        const auto kickAndBass = (ra == Role::kick && (rb == Role::bass || rb == Role::sub || rb == Role::synthBass))
                              || (rb == Role::kick && (ra == Role::bass || ra == Role::sub || ra == Role::synthBass));
        if (kickAndBass && lowEnd)
            return na + " and " + nb + " share the lowest octave. Let one own it (often the kick around 60 Hz, the bass just above), "
                   "or duck the bass from the kick with a sidechain compressor.";
        const auto way = givesWay (ra, rb);
        if (way < 0)
            return na + " and " + nb + " both fill " + hz (clash.band.lowHz) + " to " + hz (clash.band.highHz)
                   + ". Dip one of them by 2 to 3 dB around " + hz (centre) + ", or move them apart on the Stage.";
        const auto& loser = way == 0 ? na : nb;
        const auto& winner = way == 0 ? nb : na;
        return "Dip " + loser + " by 2 to 3 dB around " + hz (centre) + " so " + winner + " comes through.";
    }

    int applyDip (Project& song, int channel, double hzAt, float gainDb, float q)
    {
        auto p = song;
        const auto slot = ensureStudioEq (p, channel);
        if (slot < 0)
            return -1;
        auto& params = p.mixer[static_cast<size_t> (channel)].effects[static_cast<size_t> (slot)].params;
        auto value = [&params] (const std::string& id, double fallback)
        {
            const auto it = params.find (id);
            return it == params.end() ? fallback : static_cast<double> (it->second);
        };
        int best = -1, bestFree = -1;
        double bestDist = 1.0e9, bestFreeDist = 1.0e9;
        for (int b = 0; b < 5; ++b)
        {
            const auto n = std::to_string (b + 2);
            const auto f = value ("f" + n, bellDefaults[static_cast<size_t> (b)]);
            const auto dist = std::abs (std::log2 (f / std::max (1.0, hzAt)));
            if (dist < bestDist) { bestDist = dist; best = b; }
            if (std::abs (value ("g" + n, 0.0)) < 0.01 && dist < bestFreeDist) { bestFreeDist = dist; bestFree = b; }
        }
        const auto band = bestFree >= 0 ? bestFree : best;
        const auto n = std::to_string (band + 2);
        params["f" + n] = static_cast<float> (std::clamp (hzAt, 20.0, 20000.0));
        params["g" + n] = std::clamp (gainDb, -18.0f, 18.0f);
        params["q" + n] = std::clamp (q, 0.3f, 10.0f);
        song = std::move (p);
        return band + 2;
    }
}
