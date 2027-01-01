#include <ms/model/GeneralMidi.h>
#include <ms/model/MrInstruments.h>
#include <ms/model/Roles.h>

#include <cstdio>
#include <map>
#include <sstream>
#include <string>

// The role the owner approved for each entry of the instrument catalog (ADR-0215), by its fixed
// ledger id. tests/fixtures/factory-routing/catalog-roles-approved.tsv holds the same list, row by
// row. N05 (Mr Sampler) is left out on purpose: what is loaded into it decides, so the user does.

namespace ms::model::roles
{
    namespace
    {
        struct Group { Role role; const char* ledgerIds; };
        constexpr Group groups[] {
            { Role::backingVocal,
              "G053 G054 G055 P12" },
            { Role::kick,
              "D35 D36" },
            { Role::snare,
              "D37 D38 D40 P53" },
            { Role::clap,
              "D39" },
            { Role::hiHat,
              "D42 D44" },
            { Role::openHat,
              "D46" },
            { Role::toms,
              "D41 D43 D45 D47 D48 D50 G117 G118" },
            { Role::ride,
              "D51 D53 D59" },
            { Role::cymbals,
              "D49 D52 D55 D57" },
            { Role::percussion,
              "D56 D58 D65 D66 D67 D68 D69 D71 D72 D73 D74 D75 D76 D77 D78 "
              "D79 D80 D81 G048 G113 G114 G115 G116 G119" },
            { Role::shaker,
              "D70" },
            { Role::tambourine,
              "D54" },
            { Role::conga,
              "D62 D63 D64" },
            { Role::bongo,
              "D60 D61" },
            { Role::drumBus,
              "K000 K001 K002 K008 K016 K024 K025 K026 K032 K040 K048 K127 N03 P09 P15 P25 P26" },
            { Role::bass,
              "G033 G034 G035 G036 G037 G038 P03 P48" },
            { Role::sub,
              "P08 P30 P57" },
            { Role::synthBass,
              "G039 G040 P18 P29 P32 P58 P61 P63 P64" },
            { Role::piano,
              "G003 G004 P22" },
            { Role::acousticPiano,
              "G001 G002 N04 P01 P10 P46 P51" },
            { Role::keys,
              "G005 G006 G007 G008 G022 G024 N01 P11 P19 P21 P28" },
            { Role::organ,
              "G017 G018 G019 G020 G021 P24" },
            { Role::pad,
              "G089 G090 G091 G092 G093 G094 G095 G096 P07 P20 P27 P33 P41 P52 P54 P62" },
            { Role::synthLead,
              "G081 G082 G083 G084 G085 G086 G087 G088 P16 P17 P35 P40 P42 P43 P59 P60" },
            { Role::pluck,
              "G009 G010 G011 G012 G013 G014 G015 G016 G047 G105 G106 G107 G108 G109 P14 P31 P36 P38 "
              "P39 P45 P55 P56" },
            { Role::acousticGuitar,
              "G026 N02 P02" },
            { Role::classicalNylon,
              "G025" },
            { Role::electricGuitar,
              "G027 G028 G030 G031 G032 P47" },
            { Role::mutedGuitar,
              "G029" },
            { Role::strings,
              "G044 G045 G046 G049 G050 G051 G052 P04 P13 P23 P49" },
            { Role::violins,
              "G041 G111" },
            { Role::cellos,
              "G043" },
            { Role::violas,
              "G042" },
            { Role::brass,
              "G059 G061 G062 G063 G064 P06" },
            { Role::trumpets,
              "G057 G060" },
            { Role::trombones,
              "G058" },
            { Role::saxophones,
              "G065 G066 G067 G068 P50" },
            { Role::woodwind,
              "G023 G070 G077 G079 G080 G110 G112 P05" },
            { Role::flutes,
              "G073 G074 G075 G076 G078" },
            { Role::clarinets,
              "G072" },
            { Role::oboes,
              "G069" },
            { Role::bassoons,
              "G071" },
            { Role::fx,
              "G056 G097 G098 G099 G100 G101 G102 G103 G104 G120 G121 G122 G123 G124 G125 G126 G127 "
              "G128 K056 P34 P37 P44 P65" },
        };

        const std::map<std::string, Role, std::less<>>& table()
        {
            static const auto map = []
            {
                std::map<std::string, Role, std::less<>> out;
                for (const auto& g : groups)
                {
                    std::istringstream ids (g.ledgerIds);
                    for (std::string id; ids >> id;)
                        out.emplace (id, g.role);
                }
                return out;
            }();
            return map;
        }

        std::string numbered (char letter, int n)
        {
            char text[8];
            std::snprintf (text, sizeof text, "%c%03d", letter, n);
            return text;
        }
    }

    std::optional<Role> catalogRoleFor (std::string_view ledgerId)
    {
        const auto it = table().find (ledgerId);
        return it == table().end() ? std::nullopt : std::optional (it->second);
    }

    std::optional<Role> catalogRole (const Instrument& inst)
    {
        switch (inst.kind)
        {
            case InstrumentKind::mrInstrument:
                if (const auto* def = inst.mrInstrument ? instruments::findLeadByFamily (inst.mrInstrument->familyId) : nullptr)
                    return catalogRoleFor (def->ledgerId);
                return std::nullopt;
            case InstrumentKind::soundfont:
                // The user's own SoundFont can hold anything under a program number.
                if (! inst.soundFont.empty())
                    return std::nullopt;
                if (inst.bank == gm::drumBank)
                    return catalogRoleFor (numbered ('K', inst.program));
                return inst.bank == 0 ? catalogRoleFor (numbered ('G', inst.program + 1)) : std::nullopt;
            // Mr Poly and Mr Pluck are in the catalog with their first sound; other presets go by family.
            case InstrumentKind::synth:   return inst.preset == "keys" ? catalogRoleFor ("N01") : std::nullopt;
            case InstrumentKind::plucked: return inst.preset == "steel" ? catalogRoleFor ("N02") : std::nullopt;
            // One voice of Mr Drums on its own; several on one channel are the whole kit (N03).
            case InstrumentKind::kick:    return Role::kick;
            case InstrumentKind::snare:   return Role::snare;
            case InstrumentKind::clap:    return Role::clap;
            case InstrumentKind::hat:     return inst.preset == "shaker" ? Role::shaker : Role::hiHat;
            case InstrumentKind::openHat: return Role::openHat;
            case InstrumentKind::tom:     return inst.preset == "conga" ? Role::conga : Role::toms;
            case InstrumentKind::drummer: return Role::drumBus;
            default:                      return std::nullopt;
        }
    }
}
