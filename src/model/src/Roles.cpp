#include <ms/model/Roles.h>

#include <algorithm>
#include <array>
#include <cctype>

namespace ms::model::roles
{
    namespace
    {
        constexpr std::array<RoleInfo, 53> table { {
            { Role::leadVocal, "leadVocal", "Lead vocal" },
            { Role::backingVocal, "backingVocal", "Backing vocal" },
            { Role::kick, "kick", "Kick" },
            { Role::snare, "snare", "Snare" },
            { Role::clap, "clap", "Clap" },
            { Role::snap, "snap", "Snap", Role::clap },
            { Role::hiHat, "hiHat", "Hi-hat" },
            { Role::openHat, "openHat", "Open hi-hat" },
            { Role::toms, "toms", "Toms" },
            { Role::ride, "ride", "Ride" },
            { Role::cymbals, "cymbals", "Cymbals and overheads" },
            { Role::percussion, "percussion", "Percussion" },
            { Role::shaker, "shaker", "Shaker", Role::percussion },
            { Role::tambourine, "tambourine", "Tambourine", Role::percussion },
            { Role::conga, "conga", "Conga", Role::percussion },
            { Role::bongo, "bongo", "Bongo", Role::percussion },
            { Role::room, "room", "Room mics" },
            { Role::drumBus, "drumBus", "Full drum stem" },
            { Role::bass, "bass", "Bass" },
            { Role::sub, "sub", "Sub or 808" },
            { Role::synthBass, "synthBass", "Synth bass" },
            { Role::piano, "piano", "Piano" },
            { Role::acousticPiano, "acousticPiano", "Acoustic Piano", Role::piano },
            { Role::keys, "keys", "Keys" },
            { Role::organ, "organ", "Organ" },
            { Role::pad, "pad", "Pad" },
            { Role::synthLead, "synthLead", "Synth lead" },
            { Role::pluck, "pluck", "Pluck" },
            { Role::acousticGuitar, "acousticGuitar", "Acoustic guitar" },
            { Role::classicalNylon, "classicalNylon", "Classical nylon", Role::acousticGuitar },
            { Role::dreadnoughtSteel, "dreadnoughtSteel", "Dreadnought steel", Role::acousticGuitar },
            { Role::auditoriumGuitar, "auditoriumGuitar", "Auditorium / Grand Auditorium", Role::acousticGuitar },
            { Role::concertGuitar, "concertGuitar", "Concert / Grand Concert", Role::acousticGuitar },
            { Role::parlorGuitar, "parlorGuitar", "Parlor guitar", Role::acousticGuitar },
            { Role::electricGuitar, "electricGuitar", "Electric guitar" },
            { Role::mutedGuitar, "mutedGuitar", "Electric guitar (Muted)", Role::electricGuitar },
            { Role::electricGuitarS, "electricGuitarS", "Electric guitar (Stratocaster)", Role::electricGuitar },
            { Role::electricGuitarT, "electricGuitarT", "Electric guitar (Telecaster)", Role::electricGuitar },
            { Role::leadGuitar, "leadGuitar", "Lead guitar" },
            { Role::strings, "strings", "Strings" },
            { Role::violins, "violins", "Violins", Role::strings },
            { Role::cellos, "cellos", "Cellos", Role::strings },
            { Role::violas, "violas", "Violas", Role::strings },
            { Role::brass, "brass", "Brass" },
            { Role::trumpets, "trumpets", "Trumpets", Role::brass },
            { Role::trombones, "trombones", "Trombones", Role::brass },
            { Role::saxophones, "saxophones", "Saxophones", Role::brass },
            { Role::woodwind, "woodwind", "Woodwind" },
            { Role::flutes, "flutes", "Flutes", Role::woodwind },
            { Role::clarinets, "clarinets", "Clarinets", Role::woodwind },
            { Role::oboes, "oboes", "Oboes", Role::woodwind },
            { Role::bassoons, "bassoons", "Bassoons", Role::woodwind },
            { Role::fx, "fx", "Effects and risers" },
        } };

        constexpr RoleInfo noneInfo { Role::none, "", "No role" };

        std::string lower (std::string_view s)
        {
            std::string out (s);
            for (auto& c : out)
                c = static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
            return out;
        }

        /** True when `word` appears in `text` as a whole word: letters around it break it,
            digits do not, so "bass" matches "Bass 2" but not "Bassoon", "pad" not "padding",
            and "kick" matches "Kick2" (numbered stems are common). */
        bool hasWord (const std::string& text, std::string_view word)
        {
            for (size_t at = text.find (word); at != std::string::npos; at = text.find (word, at + 1))
            {
                const bool startOk = at == 0 || ! std::isalpha (static_cast<unsigned char> (text[at - 1]));
                const auto end = at + word.size();
                const bool endOk = end >= text.size() || ! std::isalpha (static_cast<unsigned char> (text[end]));
                if (startOk && endOk)
                    return true;
            }
            return false;
        }

        bool hasAny (const std::string& text, std::initializer_list<std::string_view> words)
        {
            return std::any_of (words.begin(), words.end(), [&] (auto w) { return hasWord (text, w); });
        }
    }

    std::span<const RoleInfo> all() noexcept { return table; }

    const RoleInfo& info (Role r) noexcept
    {
        for (const auto& i : table)
            if (i.role == r)
                return i;
        return noneInfo;
    }

    std::optional<Role> fromId (std::string_view id) noexcept
    {
        for (const auto& i : table)
            if (id == i.id)
                return i.role;
        return std::nullopt;
    }

    Role broadRole (Role r) noexcept
    {
        const auto parent = info (r).parent;
        return parent == Role::none ? r : parent;
    }

    static_assert (table.back().role == Role::fx, "fill every row of the role table");

    // The original rules are frozen: songs without a saved role depend on them (ADR-0215).
    // One exception, approved by the owner (ADR-0231): the plurals "shakers" and "tambourines".
    static Role originalGuessFromName (std::string_view name) noexcept
    {
        const auto t = lower (name);
        if (t.empty())
            return Role::none;
        // Most specific first: "lead guitar" before "lead", "backing vocal" before "vocal".
        if (hasAny (t, { "bgv", "bgvs", "backing", "backings", "bv", "bvs", "harmony", "harmonies", "choir", "double", "dbl" })
            && hasAny (t, { "vox", "vocal", "vocals", "voice", "bgv", "bgvs", "bv", "bvs", "harmony", "harmonies", "choir" }))
            return Role::backingVocal;
        if (hasAny (t, { "bgv", "bgvs", "bv", "bvs", "choir" }))
            return Role::backingVocal;
        if (hasAny (t, { "vox", "vocal", "vocals", "voice", "singer", "lead vox", "lv" }))
            return Role::leadVocal;
        if (hasAny (t, { "808", "sub" }))
            return Role::sub;
        if ((hasAny (t, { "synth", "reese", "moog" }) && hasAny (t, { "bass" })) || hasAny (t, { "synthbass", "reese" }))
            return Role::synthBass;
        if (hasAny (t, { "kick", "kik", "bd", "bassdrum" }) || t.find ("bass drum") != std::string::npos)
            return Role::kick;
        if (hasAny (t, { "clap", "claps", "snap", "snaps" }))
            return Role::clap;
        if (hasAny (t, { "snare", "snr", "sd", "rim", "rimshot" }))
            return Role::snare;
        if (hasAny (t, { "ohh", "openhat" }) || (hasAny (t, { "open" }) && hasAny (t, { "hat", "hats", "hh", "hihat", "hi-hat" })))
            return Role::openHat;
        if (hasAny (t, { "hat", "hats", "hihat", "hh", "hi-hat" }) || t.find ("hi hat") != std::string::npos || t.find ("hi-hat") != std::string::npos)
            return Role::hiHat;
        if (hasAny (t, { "tom", "toms", "floor" }))
            return Role::toms;
        if (hasAny (t, { "ride" }))
            return Role::ride;
        if (hasAny (t, { "oh", "overhead", "overheads", "cymbal", "cymbals", "crash", "china", "splash" }))
            return Role::cymbals;
        if (hasAny (t, { "room", "rooms", "amb", "ambience" }) && ! hasAny (t, { "vox", "vocal", "verb", "reverb" }))
            return Role::room;
        if (hasAny (t, { "drums", "drum", "kit", "drumbus", "beat" }))
            return Role::drumBus;
        if (hasAny (t, { "perc", "percussion", "shaker", "shakers", "tamb", "tambourine", "tambourines", "conga", "congas", "bongo", "bongos", "cowbell", "clave" }))
            return Role::percussion;
        if (hasAny (t, { "bass", "bassline", "pbass", "jbass" }))
            return Role::bass;
        // Before the guitars: "Acoustic Grand Piano" and "Electric Piano" are pianos.
        if (hasAny (t, { "piano", "pno", "grand", "rhodes", "wurli", "ep" }))
            return Role::piano;
        if (hasAny (t, { "lead guitar", "solo guitar", "gtr solo", "lead gtr" }) || (hasAny (t, { "lead", "solo" }) && hasAny (t, { "gtr", "guitar" })))
            return Role::leadGuitar;
        if (hasAny (t, { "acoustic", "ac", "acg", "nylon", "ukulele", "uke", "strum" }) || t.find ("ac gtr") != std::string::npos || t.find ("ac_gtr") != std::string::npos)
            return Role::acousticGuitar;
        if (hasAny (t, { "gtr", "guitar", "guitars", "elec", "electric", "rhythm", "egtr", "strat", "tele" }))
            return Role::electricGuitar;
        if (hasAny (t, { "organ", "b3", "hammond" }))
            return Role::organ;
        if (hasAny (t, { "pad", "pads", "atmos", "atmosphere", "drone" }))
            return Role::pad;
        if (hasAny (t, { "pluck", "plucks", "arp", "arps", "harp", "bell", "bells" }))
            return Role::pluck;
        if (hasAny (t, { "lead", "synth lead", "saw", "supersaw" }))
            return Role::synthLead;
        if (hasAny (t, { "keys", "key", "synth", "synths", "keyboard", "poly" }))
            return Role::keys;
        if (hasAny (t, { "strings", "string", "violin", "violins", "viola", "cello", "celli" }))
            return Role::strings;
        if (hasAny (t, { "brass", "horn", "horns", "trumpet", "trombone", "tuba", "sax" }))
            return Role::brass;
        if (hasAny (t, { "flute", "clarinet", "oboe", "bassoon", "woodwind", "woodwinds", "winds" }))
            return Role::woodwind;
        if (hasAny (t, { "fx", "sfx", "riser", "risers", "impact", "sweep", "noise", "whoosh" }))
            return Role::fx;
        return Role::none;
    }

    // The catalog rules only make an original answer more exact ("Violin 1": Strings to Violins)
    // or name a part the original rules did not know ("Oboes").
    static Role refineFromName (std::string_view name, Role guess) noexcept
    {
        const auto t = lower (name);
        const bool guitar = hasAny (t, { "gtr", "gtrs", "guitar", "guitars", "egtr", "acg", "acoustic" });
        const bool piano = hasAny (t, { "piano", "pianos", "pno" });
        // "Grand Auditorium" and "Grand Concert guitar" are guitars, not grand pianos.
        const bool grandGuitar = guess == Role::piano && ! piano && (guitar || hasAny (t, { "grand auditorium", "grand concert" }));
        // "Parlor guitar" and "Classical guitar" name an acoustic body; the original rules call any
        // plain "guitar" electric.
        const bool bodyGuitar = guess == Role::electricGuitar && ! hasAny (t, { "elec", "electric", "egtr" })
                             && hasAny (t, { "classical", "dreadnought", "auditorium", "concert", "parlor", "parlour" });
        const auto base = grandGuitar || bodyGuitar ? Role::acousticGuitar : guess;

        if (base == Role::piano)
            return hasAny (t, { "acoustic", "grand", "upright" }) && ! hasAny (t, { "electric", "rhodes", "wurli", "ep" })
                ? Role::acousticPiano : base;

        Role found = Role::none;
        bool several = false;
        const auto consider = [&] (Role r, bool matches)
        {
            if (! matches || (base != Role::none && base != broadRole (r)))
                return;
            several = several || (found != Role::none && found != r);
            found = r;
        };
        // A body needs a guitar word beside it when the word alone could be a hall or a concert.
        consider (Role::classicalNylon, hasAny (t, { "nylon" }) || (guitar && hasAny (t, { "classical" })));
        consider (Role::dreadnoughtSteel, hasAny (t, { "dreadnought" }));
        consider (Role::auditoriumGuitar, hasAny (t, { "grand auditorium" }) || (guitar && hasAny (t, { "auditorium" })));
        consider (Role::concertGuitar, hasAny (t, { "grand concert" }) || (guitar && hasAny (t, { "concert" })));
        consider (Role::parlorGuitar, guitar && hasAny (t, { "parlor", "parlour" }));
        if (base == Role::electricGuitar)
        {
            consider (Role::electricGuitarS, hasAny (t, { "strat", "stratocaster" }));
            consider (Role::electricGuitarT, hasAny (t, { "tele", "telecaster" }));
            // How it is played decides before which model it is; a model's lead part is a lead guitar.
            if (hasAny (t, { "muted", "palm mute", "palm muted" }))
                return Role::mutedGuitar;
            if (found != Role::none && hasAny (t, { "lead", "solo" }))
                return Role::leadGuitar;
        }
        else if (base == Role::none)
        {
            consider (Role::electricGuitarS, hasAny (t, { "stratocaster" }));
            consider (Role::electricGuitarT, hasAny (t, { "telecaster" }));
        }
        consider (Role::violins, hasAny (t, { "violin", "violins", "fiddle" }));
        consider (Role::violas, hasAny (t, { "viola", "violas" }));
        consider (Role::cellos, hasAny (t, { "cello", "cellos", "celli" }));
        consider (Role::trumpets, hasAny (t, { "trumpet", "trumpets" }));
        consider (Role::trombones, hasAny (t, { "trombone", "trombones" }));
        consider (Role::saxophones, hasAny (t, { "sax", "saxes", "saxophone", "saxophones" }));
        consider (Role::flutes, hasAny (t, { "flute", "flutes", "piccolo", "recorder", "shakuhachi" }));
        consider (Role::clarinets, hasAny (t, { "clarinet", "clarinets" }));
        consider (Role::oboes, hasAny (t, { "oboe", "oboes" }));
        consider (Role::bassoons, hasAny (t, { "bassoon", "bassoons" }));
        consider (Role::shaker, hasAny (t, { "shaker", "shakers" }));
        consider (Role::tambourine, hasAny (t, { "tamb", "tambourine", "tambourines" }));
        consider (Role::conga, hasAny (t, { "conga", "congas" }));
        consider (Role::bongo, hasAny (t, { "bongo", "bongos" }));
        // These have no role of their own, so beside a shaker or a conga they make it a mixed track.
        consider (Role::percussion, hasAny (t, { "cowbell", "clave" }));
        // "Clap and snap" is a layered clap.
        consider (Role::snap, hasAny (t, { "snap", "snaps" }) && ! hasAny (t, { "clap", "claps" }));
        if (several)   // "Violins and violas": the section they share, if the rules know one
            return base;
        return found != Role::none ? found : base;
    }

    Role guessFromName (std::string_view name, RoleRules rules) noexcept
    {
        const auto guess = originalGuessFromName (name);
        return rules == RoleRules::original ? guess : refineFromName (name, guess);
    }

    Role guessFromInstrument (const Instrument& inst, RoleRules rules) noexcept
    {
        if (rules == RoleRules::catalog)
        {
            if (const auto exact = catalogRole (inst))
                return *exact;
            // The original rules leaned on the channel being named after the preset. That name no
            // longer counts, so the sound itself has to say what it is.
            if (inst.kind == InstrumentKind::plucked)
            {
                if (inst.preset == "nylon") return Role::classicalNylon;
                if (inst.preset == "harp")  return Role::pluck;
            }
            if (inst.kind == InstrumentKind::synth)
                if (const auto* preset = synth::findPreset (inst.preset))
                    if (const auto r = guessFromName (preset->name, rules); r != Role::none)
                        return r == Role::bass ? Role::synthBass : r;
        }
        switch (inst.kind)
        {
            case InstrumentKind::kick:    return Role::kick;
            case InstrumentKind::snare:   return Role::snare;
            case InstrumentKind::clap:    return Role::clap;
            case InstrumentKind::hat:     return Role::hiHat;
            case InstrumentKind::openHat: return Role::openHat;
            case InstrumentKind::tom:     return Role::toms;
            case InstrumentKind::synth:
                if (inst.preset == "bass") return Role::synthBass;
                if (inst.preset == "pad")  return Role::pad;
                if (inst.preset == "lead") return Role::synthLead;
                return Role::keys;
            case InstrumentKind::plucked:
                if (inst.preset == "bass") return Role::bass;
                return Role::acousticGuitar;
            case InstrumentKind::mrInstrument:
            {
                const auto* def = inst.mrInstrument ? instruments::findLeadByFamily (inst.mrInstrument->familyId) : nullptr;
                if (def != nullptr)
                {
                    using E = instruments::EditorFamily;
                    switch (def->editor)
                    {
                        case E::concertPiano:     return Role::piano;
                        case E::electricKeys:     return Role::keys;
                        case E::organ:            return Role::organ;
                        case E::acousticGuitar:   return Role::acousticGuitar;
                        case E::electricGuitar:   return Role::electricGuitar;
                        case E::bassGuitar:       return Role::bass;
                        case E::sub808:
                        case E::bassSynth:        return Role::synthBass;
                        case E::drumKit:          return Role::drumBus;
                        case E::percussion:
                        case E::loopSlicer:       return Role::percussion;
                        case E::bowedStrings:
                        case E::orchestralLayers: return Role::strings;
                        case E::pluckedVoices:
                        case E::malletsBells:     return Role::pluck;
                        case E::brass:            return Role::brass;
                        case E::winds:            return Role::woodwind;
                        case E::vocalEnsemble:    return Role::backingVocal;
                        case E::leadSynth:
                        case E::patternSynth:
                        case E::chipSynth:
                        case E::wavetable:        return Role::synthLead;
                        case E::atmospheres:      return Role::pad;
                        case E::soundDesign:      return Role::fx;
                    }
                }
                return guessFromName (inst.name, rules);
            }
            case InstrumentKind::drummer: return Role::drumBus;
            case InstrumentKind::soundfont:
            {
                if (inst.bank == 128) return Role::drumBus;
                const auto p = inst.program;   // General MIDI families of eight
                if (p < 8)   return Role::piano;
                if (p < 16)  return Role::pluck;            // chromatic percussion: bells, mallets
                if (p < 24)  return Role::organ;
                if (p < 26)  return Role::acousticGuitar;
                if (p < 30)  return Role::electricGuitar;
                if (p < 32)  return Role::leadGuitar;       // overdriven and distortion
                if (p < 38)  return Role::bass;
                if (p < 40)  return Role::synthBass;
                if (p < 56)  return Role::strings;          // strings and ensembles (voices 52-54 too)
                if (p < 64)  return Role::brass;
                if (p < 80)  return Role::woodwind;
                if (p < 88)  return Role::synthLead;
                if (p < 96)  return Role::pad;
                if (p < 104) return Role::fx;
                if (p < 112) return Role::pluck;            // ethnic plucked
                if (p < 120) return Role::percussion;
                return Role::fx;
            }
            case InstrumentKind::plugin:
            case InstrumentKind::sampler:
            default:
                return guessFromName (inst.name, rules);
        }
    }

    /** What plays through a channel. One kind of instrument gives its role, several of one family
        the broader role, and different drum voices the whole kit. With `exactOnly`, none unless
        every instrument there is an exact catalog sound. */
    struct Played { Role role = Role::none; bool mixed = false; };
    static Played playedThrough (const Project& project, int channel, bool exactOnly)
    {
        Role found = Role::none;
        bool mixed = false, allDrums = true;
        int count = 0;
        for (const auto& inst : project.instruments)
        {
            if (inst.mixerChannel != channel)
                continue;
            if (exactOnly && ! catalogRole (inst))
                return {};
            const auto r = guessFromInstrument (inst, project.roleRules);
            allDrums = allDrums && isDrum (inst.kind);
            if (r == Role::none)
                continue;
            // Violins with violas are Strings; flutes with violins stay mixed. The original rules
            // never give a role with a parent, so nothing changes for them.
            if (count++ > 0 && r != found)
            {
                if (broadRole (r) == broadRole (found))
                {
                    found = broadRole (r);
                    continue;
                }
                mixed = true;
            }
            found = r;
        }
        if (mixed)
            return { allDrums ? Role::drumBus : Role::none, true };
        return { found, false };
    }

    ChannelRole channelRole (const Project& project, int channel)
    {
        if (channel <= 0 || channel >= static_cast<int> (project.mixer.size()))
            return {};
        const auto& ch = project.mixer[static_cast<size_t> (channel)];
        if (! ch.role.empty())
            if (const auto r = fromId (ch.role))
                return { *r, false };

        const bool catalog = project.roleRules == RoleRules::catalog;
        if (catalog)
            if (const auto exact = playedThrough (project, channel, true); exact.role != Role::none)
                return { exact.role, true };

        if (! catalog || ch.name != ch.autoName)
            if (const auto r = guessFromName (ch.name, project.roleRules); r != Role::none)
                return { r, true };

        if (const auto played = playedThrough (project, channel, false); played.mixed || played.role != Role::none)
            return { played.role, true };

        for (const auto& track : project.tracks)
            if (track.mixerChannel == channel)
                if (const auto r = guessFromName (track.name, project.roleRules); r != Role::none)
                    return { r, true };
        return {};
    }
}
