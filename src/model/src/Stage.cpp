#include <ms/model/Stage.h>

#include <ms/model/Roles.h>
#include <ms/model/Routing.h>

#include <algorithm>
#include <cmath>
#include <map>

namespace ms::model::stage
{
    namespace
    {
        float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }

        bool validChannel (const Project& p, int c) noexcept
        {
            return c > 0 && c < static_cast<int> (p.mixer.size());
        }

        Send* sendTo (MixerChannel& m, int target)
        {
            const auto it = std::find_if (m.sends.begin(), m.sends.end(), [target] (const Send& s) { return s.target == target; });
            return it == m.sends.end() ? nullptr : &*it;
        }

        struct Typical { roles::Role role; float angle, depth; };
        // Distinct spots, so a full band placed by role does not crowd itself.
        constexpr Typical typical[] {
            { roles::Role::leadVocal, 0.0f, 0.0f },        { roles::Role::backingVocal, -0.55f, 0.3f },
            { roles::Role::kick, 0.0f, 0.1f },             { roles::Role::snare, 0.0f, 0.2f },
            { roles::Role::hiHat, 0.35f, 0.3f },           { roles::Role::toms, -0.35f, 0.3f },
            { roles::Role::cymbals, -0.15f, 0.5f },        { roles::Role::percussion, 0.55f, 0.55f },
            { roles::Role::drumBus, 0.0f, 0.2f },          { roles::Role::bass, 0.0f, 0.1f },
            { roles::Role::sub, 0.0f, 0.05f },             { roles::Role::piano, -0.3f, 0.45f },
            { roles::Role::keys, 0.3f, 0.55f },            { roles::Role::organ, -0.5f, 0.6f },
            { roles::Role::pad, 0.0f, 0.85f },             { roles::Role::synthLead, 0.2f, 0.15f },
            { roles::Role::pluck, 0.6f, 0.35f },           { roles::Role::acousticGuitar, -0.7f, 0.35f },
            { roles::Role::electricGuitar, 0.75f, 0.35f }, { roles::Role::leadGuitar, -0.25f, 0.2f },
            { roles::Role::strings, -0.6f, 0.75f },        { roles::Role::brass, 0.5f, 0.7f },
            { roles::Role::woodwind, 0.15f, 0.68f },       { roles::Role::fx, 0.85f, 0.85f },
            { roles::Role::openHat, 0.5f, 0.4f },          { roles::Role::ride, -0.45f, 0.45f },
            { roles::Role::clap, -0.15f, 0.25f },          { roles::Role::room, 0.0f, 0.9f },
            { roles::Role::synthBass, 0.0f, 0.12f },
            // ADR-0215: the orchestra in its usual seats, the guitars around their broader role.
            { roles::Role::acousticPiano, -0.3f, 0.4f },
            { roles::Role::classicalNylon, -0.55f, 0.4f },   { roles::Role::dreadnoughtSteel, -0.8f, 0.3f },
            { roles::Role::auditoriumGuitar, -0.65f, 0.25f }, { roles::Role::concertGuitar, -0.5f, 0.25f },
            { roles::Role::parlorGuitar, -0.85f, 0.45f },    { roles::Role::mutedGuitar, 0.55f, 0.45f },
            { roles::Role::electricGuitarS, 0.8f, 0.3f },    { roles::Role::electricGuitarT, 0.6f, 0.2f },
            { roles::Role::violins, -0.65f, 0.6f },          { roles::Role::violas, 0.3f, 0.62f },
            { roles::Role::cellos, 0.6f, 0.6f },             { roles::Role::trumpets, 0.45f, 0.8f },
            { roles::Role::trombones, 0.7f, 0.8f },          { roles::Role::saxophones, -0.4f, 0.5f },
            { roles::Role::flutes, -0.15f, 0.65f },          { roles::Role::oboes, 0.1f, 0.65f },
            { roles::Role::clarinets, -0.15f, 0.82f },       { roles::Role::bassoons, 0.1f, 0.82f },
            // ADR-0231: percussion on the sides its chains pan to.
            { roles::Role::shaker, 0.35f, 0.5f },            { roles::Role::tambourine, -0.35f, 0.58f },
            { roles::Role::conga, -0.25f, 0.42f },           { roles::Role::bongo, 0.2f, 0.4f },
            { roles::Role::snap, 0.15f, 0.25f },
        };

        bool crowds (Placement a, Placement b) noexcept
        {
            if (std::abs (a.angle) < 0.05f && std::abs (b.angle) < 0.05f)
                return false;   // the centre is shared on purpose (kick, bass, snare, lead vocal)
            return std::abs (a.angle - b.angle) < 0.12f && std::abs (a.depth - b.depth) < 0.15f;
        }
    }

    float roomSendLevel (float depth) noexcept
    {
        const auto d = std::clamp (depth, 0.0f, 1.0f);
        return dbToGain (roomSendFrontDb + (roomSendBackDb - roomSendFrontDb) * d);
    }

    Placement placementOf (const Project& p, int channel)
    {
        if (! validChannel (p, channel))
            return {};
        const auto& m = p.mixer[static_cast<size_t> (channel)];
        return { std::clamp (m.pan, -1.0f, 1.0f), std::clamp (m.stageDepth, 0.0f, 1.0f) };
    }

    bool isPlaced (const Project& p, int channel)
    {
        return validChannel (p, channel) && p.mixer[static_cast<size_t> (channel)].stageDepth >= 0.0f;
    }

    std::vector<int> stageChannels (const Project& p)
    {
        std::vector<int> out;
        const auto room = roomBus (p);
        for (int c = 1; c < static_cast<int> (p.mixer.size()); ++c)
            if (c != room && routing::usersOf (p, c) > 0)
                out.push_back (c);
        return out;
    }

    int roomBus (const Project& p)
    {
        for (int c = 1; c < static_cast<int> (p.mixer.size()); ++c)
        {
            const auto& m = p.mixer[static_cast<size_t> (c)];
            if (m.name == "Room bus" && ! m.effects.empty() && m.effects.front().type == "reverb")
                return c;
        }
        return -1;
    }

    int ensureRoomBus (Project& p)
    {
        if (const auto c = roomBus (p); c > 0)
            return c;
        const auto bus = routing::addEffectsBus (p, "reverb", "Room");
        if (bus > 0)
        {
            // A small, slightly dark room that sits behind the mix rather than on top of it.
            auto& fx = p.mixer[static_cast<size_t> (bus)].effects.front().params;
            fx["size"] = 0.45f;
            fx["damping"] = 0.6f;
            fx["predelay"] = 15.0f;
            fx["lowCut"] = 250.0f;
        }
        return bus;
    }

    bool place (Project& song, int channel, Placement where)
    {
        if (! validChannel (song, channel))
            return false;
        auto p = song;
        auto& m = p.mixer[static_cast<size_t> (channel)];
        const auto angle = std::clamp (where.angle, -1.0f, 1.0f);
        const auto depth = std::clamp (where.depth, 0.0f, 1.0f);
        const auto before = std::max (0.0f, m.stageDepth);

        m.pan = angle;
        m.volume = std::clamp (m.volume * dbToGain (levelPerDepthDb * (depth - before)), 0.0f, 1.25f);
        m.eq.highFreq = shelfFreqHz;
        m.eq.highGain = shelfPerDepthDb * depth;
        m.stageDepth = depth;

        const auto needsRoom = depth > 0.02f || sendTo (m, roomBus (p)) != nullptr;
        if (needsRoom)
        {
            const auto room = ensureRoomBus (p);
            if (room < 0 || room == channel)
                return false;
            auto& mc = p.mixer[static_cast<size_t> (channel)];   // ensureRoomBus may have grown the mixer
            if (auto* s = sendTo (mc, room))
                s->level = roomSendLevel (depth);
            else if (! routing::addSend (p, channel, room, roomSendLevel (depth)))
                return false;
        }
        song = std::move (p);
        return true;
    }

    std::optional<Placement> suggestion (const Project& p, int channel)
    {
        const auto role = roles::channelRole (p, channel).role;
        for (const auto& t : typical)
            if (t.role == role)
                return Placement { t.angle, t.depth };
        return std::nullopt;
    }

    int placeAll (Project& p)
    {
        int placed = 0;
        std::vector<Placement> taken;
        for (const auto c : stageChannels (p))
        {
            const auto first = suggestion (p, c);
            if (! first)
                continue;
            // A spot someone already holds: try the mirror side, then a little further out and back.
            auto where = *first;
            auto free = [&taken] (Placement w)
            {
                return std::none_of (taken.begin(), taken.end(), [w] (Placement t) { return crowds (w, t); });
            };
            const auto centred = std::abs (where.angle) < 0.05f;
            for (int step = 0; step < 12 && ! free (where); ++step)
            {
                const auto side = step % 2 == 0 ? -1.0f : 1.0f;
                const auto out = 0.18f * static_cast<float> (step / 2 + (centred ? 1 : 0));
                where.angle = std::clamp (side * (std::abs (first->angle) + out), -1.0f, 1.0f);
                where.depth = std::clamp (first->depth + 0.08f * static_cast<float> (step / 2), 0.0f, 1.0f);
            }
            if (place (p, c, where))
            {
                taken.push_back (where);
                ++placed;
            }
        }
        return placed;
    }

    std::vector<Crowd> crowded (const Project& p)
    {
        std::vector<Crowd> out;
        const auto list = stageChannels (p);
        for (size_t i = 0; i < list.size(); ++i)
            for (size_t j = i + 1; j < list.size(); ++j)
            {
                if (! isPlaced (p, list[i]) || ! isPlaced (p, list[j]))
                    continue;
                if (crowds (placementOf (p, list[i]), placementOf (p, list[j])))
                    out.push_back ({ list[i], list[j] });
            }
        return out;
    }

    Template capture (const Project& p, std::string name)
    {
        Template t;
        t.name = std::move (name);
        for (const auto c : stageChannels (p))
        {
            if (! isPlaced (p, c))
                continue;
            const auto role = roles::channelRole (p, c).role;
            if (role != roles::Role::none)
                t.places.push_back ({ roles::info (role).id, placementOf (p, c) });
        }
        return t;
    }

    Template defaultTemplate()
    {
        Template t;
        t.name = "Default";
        for (const auto& entry : typical)
            t.places.push_back ({ roles::info (entry.role).id, { entry.angle, entry.depth } });
        return t;
    }

    int applyTemplate (Project& p, const Template& t)
    {
        auto copy = p;
        std::map<std::string, int> used;
        int placed = 0;
        for (const auto c : stageChannels (copy))
        {
            const auto role = roles::channelRole (copy, c).role;
            if (role == roles::Role::none)
                continue;
            const std::string id = roles::info (role).id;
            std::vector<Placement> spots;
            for (const auto& tp : t.places)
                if (tp.role == id)
                    spots.push_back (tp.place);
            if (spots.empty())
                continue;
            const auto k = used[id]++;
            auto where = spots[static_cast<size_t> (std::min<int> (k, static_cast<int> (spots.size()) - 1))];
            if (k >= static_cast<int> (spots.size()) && (k - static_cast<int> (spots.size())) % 2 == 0)
                where.angle = -where.angle;   // extra channels of a role: mirrored, then the same side again
            if (! place (copy, c, { std::clamp (where.angle, -1.0f, 1.0f), std::clamp (where.depth, 0.0f, 1.0f) }))
                return 0;
            ++placed;
        }
        if (placed > 0)
            p = std::move (copy);
        return placed;
    }
}
