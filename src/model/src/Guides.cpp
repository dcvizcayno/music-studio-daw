#include <ms/model/Guides.h>
#include <ms/model/Beats.h>

#include <ms/model/Roles.h>
#include <ms/model/Frequency.h>
#include <ms/model/Stage.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace ms::model::guides
{
    namespace
    {
        struct Parsed
        {
            std::string_view name, arg;
        };

        Parsed parse (std::string_view check) noexcept
        {
            const auto colon = check.find (':');
            if (colon == std::string_view::npos)
                return { check, {} };
            return { check.substr (0, colon), check.substr (colon + 1) };
        }

        /** A whole decimal number ("90", "92.5"). std::from_chars for double needs macOS 26, so
            this uses strtod on a copy (locale-independent enough for digits and a point). */
        bool parseNumber (std::string_view text, double& out)
        {
            if (text.empty() || text.size() > 32)
                return false;
            const std::string copy (text);
            char* end = nullptr;
            out = std::strtod (copy.c_str(), &end);
            return end == copy.c_str() + copy.size();
        }

        bool channelPlays (const Project& p, int channel)
        {
            for (const auto& t : p.tracks)
                if (t.mixerChannel == channel && ! t.clips.empty())
                    return true;
            for (const auto& i : p.instruments)
                if (i.mixerChannel == channel)
                    return true;
            return false;
        }
    }

    bool isKnownCheck (std::string_view check) noexcept
    {
        const auto [name, arg] = parse (check);
        if (check.empty() || check == "manual" || name == "rolesSet" || name == "songKeySet"
            || name == "stagePlaced" || name == "roomBus" || name == "lowCutsSet"
            || name == "synthEdited" || name == "synthUnison" || name == "synthLfo"
            || name == "beatKickSnare" || name == "beatHats" || name == "beatFeel" || name == "beatBass"
            || name == "beatMelody" || name == "beatSong")
            return arg.empty();
        if (name == "masterHasEffect" || name == "masterLastEffect")
            return ! arg.empty();
        if (name == "hasRole")
            return roles::fromId (arg).has_value();
        if (name == "instrumentKind")
            return instrumentKindFromString (std::string (arg)).has_value();
        if (name == "tempoNot")
        {
            double v = 0.0;
            return parseNumber (arg, v);
        }
        return false;
    }

    std::optional<bool> evaluate (const Project& p, std::string_view check)
    {
        if (check.empty() || check == "manual" || ! isKnownCheck (check))
            return std::nullopt;
        const auto [name, arg] = parse (check);

        if (name == "masterHasEffect" || name == "masterLastEffect")
        {
            if (p.mixer.empty())
                return false;
            const auto& fx = p.mixer.front().effects;
            if (name == "masterLastEffect")
                return ! fx.empty() && fx.back().type == arg && ! fx.back().bypassed;
            return std::any_of (fx.begin(), fx.end(), [&] (const Effect& e) { return e.type == arg && ! e.bypassed; });
        }
        if (name == "hasRole")
        {
            const auto want = roles::fromId (arg);
            for (int c = 1; c < static_cast<int> (p.mixer.size()); ++c)
                if (roles::channelRole (p, c).role == *want)
                    return true;
            return false;
        }
        if (name == "stagePlaced")
        {
            const auto list = stage::stageChannels (p);
            return ! list.empty() && std::all_of (list.begin(), list.end(), [&p] (int c) { return stage::isPlaced (p, c); });
        }
        if (name == "roomBus")
            return stage::roomBus (p) > 0;
        if (name == "lowCutsSet")
            return frequency::lowCutsSet (p);
        if (name == "beatKickSnare") return beats::hasKickAndSnare (p);
        if (name == "beatHats")      return beats::hasHats (p);
        if (name == "beatFeel")      return beats::hasFeel (p);
        if (name == "beatBass")      return beats::hasBassLine (p);
        if (name == "beatMelody")    return beats::hasMelody (p);
        if (name == "beatSong")      return beats::isSong (p);
        if (name == "synthEdited" || name == "synthUnison" || name == "synthLfo")
        {
            for (const auto& i : p.instruments)
            {
                if (i.kind != InstrumentKind::synth || ! i.synth)
                    continue;
                if (name == "synthEdited"
                    || (name == "synthUnison" && i.synth->voices() > 1 && i.synth->unisonDetune > 0.0f)
                    || (name == "synthLfo" && i.synth->lfoDepth > 0.0f && i.synth->lfoGoesTo() != synth::LfoTarget::off))
                    return true;
            }
            return false;
        }
        if (name == "rolesSet")
        {
            bool any = false;
            for (int c = 1; c < static_cast<int> (p.mixer.size()); ++c)
                if (channelPlays (p, c))
                {
                    any = true;
                    if (roles::channelRole (p, c).role == roles::Role::none)
                        return false;
                }
            return any;
        }
        if (name == "songKeySet")
        {
            return ! p.info[SongField::key].empty();
        }
        if (name == "tempoNot")
        {
            double v = 0.0;
            (void) parseNumber (arg, v);
            return std::abs (p.bpm - v) > 0.001;
        }
        if (name == "instrumentKind")
        {
            const auto kind = instrumentKindFromString (std::string (arg));
            return std::any_of (p.instruments.begin(), p.instruments.end(), [&] (const Instrument& i) { return i.kind == *kind; });
        }
        return std::nullopt;
    }

    bool isTicked (const Project& p, const std::string& guide, const std::string& step)
    {
        const auto it = p.guideTicks.find (guide);
        return it != p.guideTicks.end() && std::find (it->second.begin(), it->second.end(), step) != it->second.end();
    }

    bool setTicked (Project& p, const std::string& guide, const std::string& step, bool ticked)
    {
        if (isTicked (p, guide, step) == ticked || guide.empty() || step.empty())
            return false;
        auto& steps = p.guideTicks[guide];
        if (ticked)
            steps.push_back (step);
        else
            steps.erase (std::remove (steps.begin(), steps.end(), step), steps.end());
        if (steps.empty())
            p.guideTicks.erase (guide);
        return true;
    }

    bool isDone (const Project& p, const Guide& g, const Step& s)
    {
        if (const auto result = evaluate (p, s.check); result.has_value() && *result)
            return true;
        return isTicked (p, g.id, s.id);
    }

    int doneCount (const Project& p, const Guide& g)
    {
        return static_cast<int> (std::count_if (g.steps.begin(), g.steps.end(), [&] (const Step& s) { return isDone (p, g, s); }));
    }

    int currentStep (const Project& p, const Guide& g)
    {
        for (size_t i = 0; i < g.steps.size(); ++i)
            if (! isDone (p, g, g.steps[i]))
                return static_cast<int> (i);
        return static_cast<int> (g.steps.size());
    }
}
