#include "ms/model/Grooves.h"

#include "ms/model/DrumStyles.h"
#include "ms/model/Groove.h"

#include <algorithm>
#include <cmath>

namespace ms::model::grooves
{
    namespace
    {
        using V = Voice;

        // Our own step patterns, written from the rhythms themselves. Rows: X accent, x hit, o ghost.
        // 4/4: 16 steps a bar. 12/8: 24 (a beat is 6 steps, a triplet 2). 9/8: 18. 6/8: 12.
        const std::vector<Groove>& table()
        {
            static const std::vector<Groove> list {
                // ---- Pop & rock
                { "money", "Money beat", "Pop & rock", 4, 4, 80, 140, "The plain rock and pop beat: kick on 1 and 3, snare on 2 and 4, eighth hats.",
                  { { V::kick, "x... .... x.x. ...." }, { V::snare, ".... X... .... X..." }, { V::closedHat, "x.x. x.x. x.x. x.x." } },
                  { { V::kick, "x... .... x... ..x." }, { V::closedHat, "x.x. x.x. x.x. x..." }, { V::openHat, ".... .... .... ..x." } },
                  { { V::kick, "x... .... x... ...." }, { V::snare, ".... X... xx.. ...." }, { V::closedHat, "x.x. x.x. .... ...." },
                    { V::highTom, ".... .... ..xx ...." }, { V::lowTom, ".... .... .... xxXx" } } },
                { "fourFloor", "Four on the floor", "Pop & rock", 4, 4, 110, 130, "A kick on every beat, clap on 2 and 4, hats on the offbeats. Dance and disco.",
                  { { V::kick, "x... x... x... x..." }, { V::clap, ".... X... .... X..." }, { V::closedHat, "..x. ..x. ..x. ..x." } },
                  { { V::closedHat, "..x. ..x. ..x. ...." }, { V::openHat, ".... .... .... ..x." }, { V::shaker, "xoxo xoxo xoxo xoxo" } },
                  { { V::clap, ".... X... x.x. xxXX" }, { V::closedHat, "..x. ..x. .... ...." } } },
                { "train", "Train beat", "Pop & rock", 4, 4, 100, 160, "Running snare sixteenths with the backbeat accented. Country and roots rock.",
                  { { V::kick, "x... .... x... ...." }, { V::snare, "oooo Xooo oooo Xooo" } },
                  { { V::kick, "x... ..x. x... ...." }, { V::snare, "oooo Xooo oooo XoXo" } },
                  { { V::snare, "oooo Xooo xxxx XXXX" } } },
                { "soulBackbeat", "Soul backbeat", "Pop & rock", 4, 4, 85, 115, "A backbeat with ghost notes and a syncopated kick. Soul and R&B.",
                  { { V::kick, "x... ...x ..x. ...." }, { V::snare, ".... X..o .o.. X..o" }, { V::closedHat, "x.x. x.x. x.x. x.x." } },
                  { { V::kick, "x.x. ...x ..x. ...." }, { V::snare, ".... X..o .... X.o." } },
                  { { V::kick, "x... ...x .... ...." }, { V::snare, ".... X..o .xxx XXXX" }, { V::closedHat, "x.x. x.x. x... ...." } } },
                { "claveRock", "Clave rock", "Pop & rock", 4, 4, 95, 125, "A rock beat whose kick follows the son clave.",
                  { { V::kick, "x..x ..x. ..x. ...." }, { V::snare, ".... X... .... X..." }, { V::closedHat, "x.x. x.x. x.x. x.x." },
                    { V::clave, "x..x ..x. ..x. x..." } },
                  { { V::kick, "x..x ..x. ..x. ..x." }, { V::closedHat, "x.x. x.x. x.x. x..." }, { V::openHat, ".... .... .... ..x." } },
                  { { V::kick, "x..x ..x. .... ...." }, { V::snare, ".... X... xxx. xxxX" }, { V::clave, "x..x ..x. .... ...." } } },
                { "march", "March", "Pop & rock", 4, 4, 100, 130, "Snare rolls and accents over a steady kick.",
                  { { V::kick, "x... x... x... x..." }, { V::snare, "X.oo x.o. X.oo x.o." } },
                  { { V::snare, "X.o. xoxo X.o. X.xx" } },
                  { { V::kick, "x... .... x... ...." }, { V::snare, "Xoxo Xoxo xxxx XXXX" } } },

                // ---- Swing & shuffle (12/8 and 9/8: the triplets are on the grid)
                { "mediumSwing", "Medium swing", "Swing & shuffle", 12, 8, 150, 210, "The jazz ride pattern with the hi-hat foot on 2 and 4 and a light kick.",
                  { { V::ride, "x... ..x. ..x. x... ..x. ..x." }, { V::pedalHat, ".... ..x. .... .... ..x. ...." },
                    { V::kick, "o... ..o. .... o... ..o. ...." }, { V::snare, ".... .... o... .... .... o..." } },
                  { { V::snare, "..o. .... ..o. .... o... ..o." } },
                  { { V::snare, ".... ..x. x.x. x.x. x.xX xXxX" }, { V::ride, "x... ..x. .... .... .... ...." } } },
                { "fastSwing", "Fast swing", "Swing & shuffle", 12, 8, 220, 320, "Quarter notes on the ride for fast tempos, foot on 2 and 4.",
                  { { V::ride, "x... ..x. .... x... ..x. ...." }, { V::pedalHat, ".... ..x. .... .... ..x. ...." },
                    { V::snare, ".... .... o... .... .... ...." } },
                  { { V::ride, "x... ..x. ..x. x... ..x. ...." }, { V::snare, ".... .... .... .... o... o..." } },
                  { { V::snare, ".... .... .... x.x. x.x. XxX." }, { V::kick, ".... .... .... .... .... ..x." } } },
                { "jazzWaltz", "Jazz waltz", "Swing & shuffle", 9, 8, 120, 200, "Swing in three: ride on every beat with a skip, foot on 2 and 3.",
                  { { V::ride, "x... ..x. ..x. x... .." }, { V::pedalHat, ".... ..x. .... x... .." }, { V::kick, "o... .... .... .... .." } },
                  { { V::snare, ".... .... o... ..o. .." } },
                  { { V::snare, ".... ..x. x.x. xXxX xX" } } },
                { "halfTimeShuffle", "Half-time shuffle", "Swing & shuffle", 12, 8, 130, 170, "A shuffled hat with ghost notes and the snare on 3.",
                  { { V::closedHat, "X.o. x.X. o.x. X.o. x.X. o.x." }, { V::snare, "..o. ..o. .... X... ..o. ..o." },
                    { V::kick, "x... .... x... .... .... x.x." } },
                  { { V::kick, "x... ..x. .... .... x... ...." }, { V::snare, "..o. .... ..o. X... ..o. o.o." } },
                  { { V::snare, "..o. ..o. .... X.x. x.x. XxXx" }, { V::closedHat, "X.o. x.X. o.x. .... .... ...." } } },
                { "texasShuffle", "Texas shuffle", "Swing & shuffle", 12, 8, 150, 220, "A driving shuffle on the ride with a backbeat. Blues and roots rock.",
                  { { V::ride, "x... x.x. ..x. x... x.x. ..x." }, { V::snare, ".... ..X. .... .... ..X. ...." },
                    { V::kick, "x... .... .... x... .... ...." } },
                  { { V::closedHat, "x... x.x. ..x. x... x.x. ..x." }, { V::ride, "" } },
                  { { V::snare, ".... X... .... x.x. x.x. XxXx" } } },

                // ---- Latin
                { "bossaNova", "Bossa nova", "Latin", 4, 4, 120, 150, "Cross-stick on the bossa clave, a dotted kick and straight eighths.",
                  { { V::crossStick, "x..x ..x. ..x. .x.." }, { V::kick, "x..x x..x x..x x..x" }, { V::ride, "x.x. x.x. x.x. x.x." },
                    { V::pedalHat, ".... x... .... x..." } },
                  { { V::crossStick, "..x. .x.. .x.. x..." } },
                  { { V::crossStick, "x..x ..x. .... ...." }, { V::snare, ".... .... x.x. xxxx" } } },
                { "samba", "Samba", "Latin", 4, 4, 90, 110, "Busy sixteenths on the hat, a pushed kick and the partido alto on the cross-stick.",
                  { { V::kick, "o..X o..X o..X o..X" }, { V::closedHat, "Xoox Xoox Xoox Xoox" }, { V::crossStick, "x..x ..x. ..x. .x.." } },
                  { { V::crossStick, "..x. .x.. x..x ..x." }, { V::shaker, "Xoox Xoox Xoox Xoox" }, { V::closedHat, "" } },
                  { { V::snare, ".... .... xxxx XXXX" }, { V::crossStick, "x..x ..x. .... ...." } } },
                { "baiao", "Baião", "Latin", 4, 4, 90, 130, "A dotted kick figure with an open and closed triangle-like hat.",
                  { { V::kick, "x..x .... x..x ...." }, { V::closedHat, "x.xx x.xx x.xx x.xx" }, { V::crossStick, ".... x... .... x..x" } },
                  { { V::kick, "x..x ..x. x..x ...." }, { V::openHat, ".x.. .x.. .x.. .x.." }, { V::closedHat, "x.x. x.x. x.x. x.x." } },
                  { { V::snare, ".... .... x.xx XxXX" }, { V::crossStick, ".... x... .... ...." } } },
                { "chaCha", "Cha-cha", "Latin", 4, 4, 110, 130, "Cowbell on the beat, the cha-cha step on the conga, a shaker.",
                  { { V::cowbell, "X... x... X... x..." }, { V::conga, ".... ..x. .... xx.." }, { V::shaker, "x.x. x.x. x.x. x.x." },
                    { V::kick, "x... .... x... ...." } },
                  { { V::cowbell, "X.x. x... X.x. x.x." }, { V::conga, "..x. ..x. ..x. xx.." } },
                  { { V::conga, ".... .... xx.x xxXX" }, { V::cowbell, "X... x... .... ...." } } },
                { "mambo", "Mambo", "Latin", 4, 4, 160, 210, "The mambo bell over the son clave, with tumbao congas.",
                  { { V::cowbell, "X.x. xx.x X.xx .x.x" }, { V::clave, "x..x ..x. ..x. x..." }, { V::conga, ".... ..xx .... ..xx" },
                    { V::kick, "...x .... ...x ...." } },
                  { { V::clave, "..x. x... x..x ..x." } },
                  { { V::conga, ".... .... xxxx xXxX" }, { V::cowbell, "X.x. xx.x .... ...." } } },
                { "bolero", "Bolero", "Latin", 4, 4, 70, 100, "A slow romantic groove: soft cross-stick, shaker eighths and a conga figure.",
                  { { V::kick, "x... .... x... ...." }, { V::crossStick, ".... x... .... x..." }, { V::shaker, "x.x. x.x. x.x. x.x." },
                    { V::conga, "x... x.xx x... x.xx" } },
                  { { V::conga, "x..x x.xx x..x xxxx" } },
                  { { V::conga, "x... x.xx xxxx XxXX" }, { V::crossStick, ".... x... .... ...." } } },
                { "sixEightBell", "6/8 bell", "Latin", 6, 8, 90, 140, "The twelve-pulse bell over a kick on each beat. Afro-Cuban and West African feels.",
                  { { V::cowbell, "x.x. xx.x .x.x" }, { V::kick, "x... ..x. ...." }, { V::conga, ".... x... ..x." }, { V::shaker, "Xoxo xoXo xoxo" } },
                  { { V::conga, "..x. x... x.x." } },
                  { { V::conga, ".... x.x. xxXX" }, { V::cowbell, "x.x. xx.. ...." } } },
                { "songo", "Songo", "Latin", 4, 4, 160, 200, "A Cuban kit groove: cascara on the bell, a busy snare and an off-beat kick.",
                  { { V::cowbell, "x.xx .x.x x.xx .x.x" }, { V::snare, "..o. x..o .ox. ..ox" }, { V::kick, "...x .... ...x ...." },
                    { V::pedalHat, "x... x... x... x..." } },
                  { { V::kick, "...x ..x. ...x ...." }, { V::snare, "..o. x..o ..x. .oxo" } },
                  { { V::snare, "..o. x..o xxxx XxXx" }, { V::lowTom, ".... .... .... x..X" } } },
                { "soca", "Soca", "Latin", 4, 4, 140, 170, "Four on the floor with a syncopated snare and open offbeat hats. Carnival music.",
                  { { V::kick, "x... x... x... x..." }, { V::snare, "...x ..x. ...x ..x." }, { V::openHat, "..x. ..x. ..x. ..x." } },
                  { { V::snare, "...x ..x. .x.x ..x." }, { V::cowbell, "x.x. x.x. x.x. x.x." } },
                  { { V::snare, "...x ..x. xxxx XXXX" }, { V::openHat, "..x. ..x. .... ...." } } },
                { "rumba", "Ballroom rumba", "Latin", 4, 4, 96, 112, "A slow, smooth rumba: rumba clave, shaker and a conga answer.",
                  { { V::clave, "x..x ...x ..x. x..." }, { V::shaker, "x.xx x.xx x.xx x.xx" }, { V::conga, ".... ..xx .... ..xx" },
                    { V::kick, "x... .... x... ...." } },
                  { { V::conga, "..x. ..xx ..x. ..xx" } },
                  { { V::conga, ".... ..xx xxxx XxXX" }, { V::clave, "x..x ...x .... ...." } } },

                // ---- Reggae
                { "oneDrop", "One drop", "Reggae", 4, 4, 65, 85, "Kick and cross-stick together on beat 3 only; the first beat stays empty.",
                  { { V::kick, ".... .... X... ...." }, { V::crossStick, ".... .... X... ...." }, { V::closedHat, "x.x. x.x. x.x. x.x." } },
                  { { V::closedHat, "x.xx x.xx x.xx x.xx" }, { V::openHat, ".... .... .... ..x." } },
                  { { V::snare, ".... x... ..x. xxxx" }, { V::crossStick, ".... .... .... ...." } } },
                { "rockers", "Rockers", "Reggae", 4, 4, 70, 90, "Kick on 1 and 3, cross-stick on 2 and 4, hats on the offbeats.",
                  { { V::kick, "x... .... x... ...." }, { V::crossStick, ".... x... .... x..." }, { V::closedHat, "..x. ..x. ..x. ..x." } },
                  { { V::closedHat, "..xx ..xx ..xx ..x." }, { V::openHat, ".... .... .... ...x" } },
                  { { V::snare, ".... .... x.xx XXXX" }, { V::crossStick, ".... x... .... ...." } } },
                { "steppers", "Steppers", "Reggae", 4, 4, 70, 90, "A kick on every beat with the snare on 3. Dub and roots.",
                  { { V::kick, "x... x... x... x..." }, { V::snare, ".... .... X... ...." }, { V::closedHat, "x.x. x.x. x.x. x.x." } },
                  { { V::crossStick, ".... x... .... x..." }, { V::closedHat, "x.xx x.xx x.xx x.xx" } },
                  { { V::snare, ".... .... X... xxXX" }, { V::highTom, ".... .... ..x. ...." } } },

                // ---- Funk
                { "slowFunk", "Slow funk", "Funk", 4, 4, 80, 100, "Sixteenth hats, ghost notes and a syncopated kick.",
                  { { V::kick, "x..x .... ..x. ...." }, { V::snare, ".... X..o .o.. X..o" }, { V::closedHat, "Xoxo Xoxo Xoxo Xoxo" } },
                  { { V::kick, "x..x .... ..x. .x.." }, { V::snare, ".o.. X..o .o.o X..." } },
                  { { V::snare, ".... X..o .xxx XxXx" }, { V::closedHat, "Xoxo Xoxo .... ...." } } },
                { "mediumFunk", "Medium funk", "Funk", 4, 4, 95, 115, "A tight funk groove with an open hat lift at the end of the bar.",
                  { { V::kick, "x.x. .... ..x. .x.." }, { V::snare, ".... X..o .o.. X.o." }, { V::closedHat, "x.x. x.x. x.x. x..." },
                    { V::openHat, ".... .... .... ..x." } },
                  { { V::kick, "x.x. ...x ..x. ...." }, { V::snare, ".o.. X..o .o.o X..o" } },
                  { { V::snare, ".... X..o xxoo xxXX" }, { V::openHat, "" } } },
                { "goGo", "Go-go", "Funk", 4, 4, 90, 110, "A swinging pocket with cowbell and congas carrying the beat.",
                  { { V::kick, "x... ..x. x... ..x." }, { V::snare, ".... x..o .... x..o" }, { V::cowbell, "x... x.x. ..x. x..." },
                    { V::conga, "..x. x..x ..x. x..x" }, { V::closedHat, "x.x. x.x. x.x. x.x." } },
                  { { V::cowbell, "x.x. x.x. ..x. x.x." }, { V::conga, "..xx x..x ..xx x..x" } },
                  { { V::conga, "..x. x..x xxxx xXxX" }, { V::snare, ".... x..o .... ...." } } },
                { "fatback", "Fatback", "Funk", 4, 4, 90, 110, "Driving sixteenth hats over a pushed kick and a hard backbeat.",
                  { { V::kick, "x.x. .... ..x. x..." }, { V::snare, ".... X... .... X..." }, { V::closedHat, "Xxxx Xxxx Xxxx Xxxx" } },
                  { { V::kick, "x.x. ...x ..x. x..." }, { V::snare, ".... X... ..o. X..o" } },
                  { { V::snare, ".... X... xxxx XXXX" }, { V::closedHat, "Xxxx Xxxx .... ...." } } },
            };
            return list;
        }

        int countSteps (const char* s)
        {
            int n = 0;
            for (const char* c = s; *c != 0; ++c)
                n += *c == ' ' ? 0 : 1;
            return n;
        }

        std::uint8_t velocityOf (char c)
        {
            return c == 'X' ? 120 : c == 'x' ? 100 : c == 'o' ? 52 : 0;
        }

        std::vector<std::uint8_t> parse (const char* s)
        {
            std::vector<std::uint8_t> out;
            for (const char* c = s; *c != 0; ++c)
                if (*c != ' ')
                    out.push_back (velocityOf (*c));
            return out;
        }

        /** A's rows with a variation's changes laid over them. */
        std::vector<std::pair<Voice, std::vector<std::uint8_t>>> merged (const Groove& g, Variation v)
        {
            std::vector<std::pair<Voice, std::vector<std::uint8_t>>> rows;
            for (const auto& r : g.a)
                rows.emplace_back (r.voice, parse (r.steps));
            const auto* changes = v == Variation::b ? &g.b : v == Variation::fill ? &g.fill : nullptr;
            if (changes != nullptr)
                for (const auto& r : *changes)
                {
                    auto it = std::find_if (rows.begin(), rows.end(), [&] (const auto& row) { return row.first == r.voice; });
                    auto steps = parse (r.steps);
                    if (it != rows.end())
                        it->second = std::move (steps);
                    else
                        rows.emplace_back (r.voice, std::move (steps));
                }
            return rows;
        }

        struct Sound
        {
            InstrumentKind kind;
            const char* style;
        };

        Sound builtInFor (Voice v)
        {
            switch (v)
            {
                case V::kick:       return { InstrumentKind::kick, "standard" };
                case V::snare:      return { InstrumentKind::snare, "standard" };
                case V::crossStick: return { InstrumentKind::snare, "rim" };
                case V::clap:       return { InstrumentKind::clap, "standard" };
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

        /** The style an instrument plays: its preset when it names a style of its kind, else standard. */
        std::string styleOf (const Instrument& i)
        {
            return drums::findStyle (i.kind, i.preset) != nullptr ? i.preset : std::string ("standard");
        }

        Id findInstrument (const Project& song, Voice v)
        {
            const std::string name = voiceName (v);
            for (const auto& i : song.instruments)
                if (i.name == name)
                    return i.id;
            // A built-in drum of the right kind and style (a starter kit's "Kick", say).
            const auto want = builtInFor (v);
            for (const auto& i : song.instruments)
                if (i.kind == want.kind && styleOf (i) == want.style)
                    return i.id;
            return invalidId;
        }

        std::uint32_t mix (std::uint32_t x)
        {
            x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
            return x;
        }
    }

    const std::vector<Voice>& allVoices()
    {
        static const std::vector<Voice> list { V::kick, V::snare, V::crossStick, V::clap, V::closedHat, V::openHat, V::pedalHat,
                                               V::ride, V::crash, V::highTom, V::lowTom, V::cowbell, V::clave, V::shaker, V::conga };
        return list;
    }

    const char* voiceName (Voice v) noexcept
    {
        switch (v)
        {
            case V::kick:       return "Kick";
            case V::snare:      return "Snare";
            case V::crossStick: return "Cross-stick";
            case V::clap:       return "Clap";
            case V::closedHat:  return "Closed hat";
            case V::openHat:    return "Open hat";
            case V::pedalHat:   return "Pedal hat";
            case V::ride:       return "Ride";
            case V::crash:      return "Crash";
            case V::highTom:    return "High tom";
            case V::lowTom:     return "Low tom";
            case V::cowbell:    return "Cowbell";
            case V::clave:      return "Clave";
            case V::shaker:     return "Shaker";
            case V::conga:      return "Conga";
        }
        return "Drum";
    }

    const std::vector<Groove>& grooves() { return table(); }

    const Groove* findGroove (const std::string& id)
    {
        for (const auto& g : table())
            if (id == g.id)
                return &g;
        return nullptr;
    }

    const std::vector<std::string>& families()
    {
        static const std::vector<std::string> list = []
        {
            std::vector<std::string> out;
            for (const auto& g : table())
                if (std::find (out.begin(), out.end(), g.family) == out.end())
                    out.emplace_back (g.family);
            return out;
        }();
        return list;
    }

    int stepsPerBar (const Groove& g) noexcept
    {
        return groove::stepsPerBar ({ g.numerator, g.denominator });
    }

    int lengthOf (const Groove& g)
    {
        return g.a.empty() ? 0 : countSteps (g.a.front().steps);
    }

    const char* variationName (Variation v) noexcept
    {
        switch (v)
        {
            case Variation::a:      return "A";
            case Variation::b:      return "B";
            case Variation::fill:   return "Fill";
            case Variation::phrase: return "A A B Fill";
        }
        return "A";
    }

    Grid render (const Groove& g, Variation v)
    {
        Grid grid;
        const int len = lengthOf (g);
        if (v != Variation::phrase)
        {
            grid.steps = len;
            for (auto& row : merged (g, v))
                if (std::any_of (row.second.begin(), row.second.end(), [] (auto s) { return s > 0; }))
                    grid.rows.push_back (std::move (row));
            return grid;
        }
        // A, A, B, fill, one after the other.
        grid.steps = len * 4;
        const Variation parts[] { Variation::a, Variation::a, Variation::b, Variation::fill };
        for (int part = 0; part < 4; ++part)
            for (const auto& [voice, steps] : merged (g, parts[part]))
            {
                auto it = std::find_if (grid.rows.begin(), grid.rows.end(), [voice = voice] (const auto& r) { return r.first == voice; });
                if (it == grid.rows.end())
                {
                    grid.rows.emplace_back (voice, std::vector<std::uint8_t> (static_cast<size_t> (grid.steps), 0));
                    it = std::prev (grid.rows.end());
                }
                for (size_t s = 0; s < steps.size(); ++s)
                    it->second[static_cast<size_t> (part * len) + s] = steps[s];
            }
        grid.rows.erase (std::remove_if (grid.rows.begin(), grid.rows.end(),
                                         [] (const auto& r) { return std::none_of (r.second.begin(), r.second.end(), [] (auto s) { return s > 0; }); }),
                         grid.rows.end());
        return grid;
    }

    Result apply (Project& song, Id patternId, const Groove& g, const Options& options)
    {
        Result result;
        if (song.findPattern (patternId) == nullptr)
            return result;

        const auto grid = render (g, options.variation);
        const groove::Meter meter = isTriplet (g) ? groove::Meter { g.numerator, g.denominator } : groove::Meter { 0, 0 };
        (void) groove::setPatternMeter (song, patternId, meter);

        // Instruments first: adding one can move the song's storage.
        std::vector<std::pair<Id, const std::vector<std::uint8_t>*>> rows;
        for (const auto& [voice, steps] : grid.rows)
        {
            auto id = findInstrument (song, voice);
            if (id == invalidId)
            {
                const auto sample = options.sampleFor ? options.sampleFor (voice) : std::string();
                if (! sample.empty())
                {
                    id = song.addInstrument (voiceName (voice), InstrumentKind::sampler);
                    auto* inst = song.findInstrument (id);
                    inst->sampler.file = sample;
                    if (voice == V::closedHat || voice == V::openHat || voice == V::pedalHat)
                        inst->sampler.cutGroup = 1;   // hats choke each other
                    result.samplesUsed.push_back (sample);
                }
                else
                {
                    const auto sound = builtInFor (voice);
                    id = song.addInstrument (voiceName (voice), sound.kind);
                    song.findInstrument (id)->preset = sound.style;
                }
                ++result.instrumentsAdded;
            }
            rows.emplace_back (id, &steps);
        }

        auto* p = song.findPattern (patternId);
        p->lengthSteps = std::clamp (grid.steps, 1, maxPatternSteps);
        for (auto& [inst, lane] : p->steps)
            lane.resize (static_cast<size_t> (p->lengthSteps), 0);
        const auto spread = std::clamp (options.humanise, 0.0, 1.0) * 18.0;
        for (const auto& [id, steps] : rows)
        {
            auto& lane = p->steps[id];
            lane.assign (static_cast<size_t> (p->lengthSteps), 0);
            for (size_t s = 0; s < steps->size() && s < lane.size(); ++s)
            {
                int v = (*steps)[s];
                if (v == 0)
                    continue;
                if (spread > 0.0)
                {
                    const auto h = mix (options.seed * 2654435761u ^ static_cast<std::uint32_t> (id) * 40503u ^ static_cast<std::uint32_t> (s));
                    const double unit = static_cast<double> (h % 2001u) / 1000.0 - 1.0;
                    v += static_cast<int> (std::lround (unit * spread));
                }
                lane[s] = static_cast<std::uint8_t> (std::clamp (v, 1, 127));
                ++result.stepsWritten;
            }
        }
        if (options.swung && ! isTriplet (g))
            song.swing = std::max (song.swing, 0.5);
        song.changed();
        return result;
    }

    double makeAudition (Project& song, const Groove& g, const Options& options, int repeats)
    {
        for (auto& track : song.tracks)
            for (auto& clip : track.clips)
                clip.muted = true;
        const auto pattern = song.addPattern ("Groove audition");
        (void) apply (song, pattern, g, options);
        const auto* p = song.findPattern (pattern);
        const auto track = song.addTrack ("Groove audition", TrackKind::midi);
        if (p == nullptr || song.findTrack (track) == nullptr)
            return 0.0;
        const auto length = p->lengthBeats();
        for (int i = 0; i < std::max (1, repeats); ++i)
            (void) song.addPatternClip (track, pattern, length * i);
        return length * std::max (1, repeats);
    }
}
