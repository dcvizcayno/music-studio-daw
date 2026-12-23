#pragma once

// A plain-text picture of what a song's channels resolve to: role, layout family, stage place,
// routing, sends and effects. The factory routing work (ADR-0215) compares it before and after
// each step, so songs made earlier provably keep their roles and routing.

#include <ms/model/Frequency.h>
#include <ms/model/GeneralMidi.h>
#include <ms/model/Mastering.h>
#include <ms/model/MrInstruments.h>
#include <ms/model/Project.h>
#include <ms/model/Roles.h>
#include <ms/model/RoutingLayout.h>
#include <ms/model/Stage.h>

#include <cstdio>
#include <string>

namespace ms::testing
{
    inline std::string number (double v)
    {
        char text[48];
        std::snprintf (text, sizeof (text), "%.4f", v == 0.0 ? 0.0 : v);
        return text;
    }

    inline std::string roleId (model::roles::Role r)
    {
        return r == model::roles::Role::none ? "none" : model::roles::info (r).id;
    }

    /** One line per channel, then one per send and per effect. */
    inline std::string describeSong (const model::Project& p)
    {
        using namespace ms::model;
        std::string out;
        for (int c = 0; c < static_cast<int> (p.mixer.size()); ++c)
        {
            const auto& ch = p.mixer[static_cast<size_t> (c)];
            const auto role = roles::channelRole (p, c);
            const auto place = stage::placementOf (p, c);
            const auto suggested = stage::suggestion (p, c);
            out += "channel " + std::to_string (c) + " | " + ch.name + " | saved=" + (ch.role.empty() ? "-" : ch.role)
                 + " | role=" + roleId (role.role) + (role.guessed ? " guessed" : " chosen")
                 + " | family=" + roleFamilyId (roleFamilyFor (p, c))
                 + " | stage=" + number (place.angle) + "," + number (place.depth)
                 + " | suggested=" + (suggested ? number (suggested->angle) + "," + number (suggested->depth) : "-")
                 + " | lowCut=" + number (frequency::advice (role.role).lowCutHz)
                 + " | vocal=" + (mastering::isVocalChannel (p, c) ? "yes" : "no")
                 + " | out=" + std::to_string (ch.output) + " direct=" + std::to_string (ch.directOut)
                 + " | volume=" + number (ch.volume) + " pan=" + number (ch.pan) + " mono=" + (ch.mono ? "yes" : "no") + "\n";
            for (const auto& s : ch.sends)
                out += "  send " + std::to_string (s.target) + " level=" + number (s.level)
                     + (s.preFader ? " pre" : " post") + (s.muted ? " muted" : "") + (s.inverted ? " inverted" : "") + "\n";
            for (const auto& e : ch.effects)
            {
                out += "  effect " + e.type + (e.isPlugin() ? " <" + e.pluginPath + ">" : "") + (e.bypassed ? " off" : " on") + " key=" + std::to_string (e.sidechain);
                for (const auto& [id, value] : e.params)
                    out += " " + id + "=" + number (value);
                out += "\n";
            }
        }
        return out;
    }

    /** The role each of the 258 catalog entries gets on the channel a new track is given, named
        as the instrument picker names it: "ledgerId<tab>name<tab>role". */
    inline std::string describeCatalogRoles (model::RoleRules rules = model::RoleRules::original)
    {
        using namespace ms::model;
        std::string out;
        for (const auto& row : instruments::inventory())
        {
            Project p;
            p.roleRules = rules;
            std::string name = row.displayName;
            auto kind = InstrumentKind::sampler;
            if (row.scope == instruments::LedgerScope::originalLead)
                kind = InstrumentKind::mrInstrument;
            else if (row.bank >= 0)
            {
                kind = InstrumentKind::soundfont;
                name = gm::soundName (row.bank, row.program);
            }
            else if (row.ledgerId == "N01") { kind = InstrumentKind::synth;   name = "Keys"; }
            else if (row.ledgerId == "N02") { kind = InstrumentKind::plucked; name = row.designation; }
            else if (row.ledgerId == "N03") { kind = InstrumentKind::kick;    name = "Kick"; }

            const auto id = p.addInstrument (name, kind);
            auto* instrument = p.findInstrument (id);
            if (instrument == nullptr)
                continue;
            instrument->bank = row.bank < 0 ? 0 : row.bank;
            instrument->program = row.program < 0 ? 0 : row.program;
            if (kind == InstrumentKind::mrInstrument)
            {
                instrument->preset = row.runtimeId;
                instrument->mrInstrument = instruments::defaultStateForFamily (row.runtimeId);
            }
            out += row.ledgerId + "\t" + name + "\t" + roleId (roles::channelRole (p, instrument->mixerChannel).role) + "\n";
        }
        return out;
    }
}
