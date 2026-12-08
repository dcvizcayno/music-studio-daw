#include <ms/model/Routing.h>

#include <algorithm>
#include <functional>

namespace ms::model::routing
{
    namespace
    {
        bool valid (const Project& p, int c) { return c >= 0 && c < static_cast<int> (p.mixer.size()); }

        int nextNumbered (const Project& p, const std::string& prefix)
        {
            int n = 1;
            for (const auto& m : p.mixer)
                if (m.name.rfind (prefix, 0) == 0)
                    ++n;
            return n;
        }
    }

    int addBus (Project& p, std::string name)
    {
        if (static_cast<int> (p.mixer.size()) >= Project::maxMixerChannels)
            return -1;
        if (name.empty())
            name = "Bus " + std::to_string (nextNumbered (p, "Bus "));
        MixerChannel bus;
        bus.name = std::move (name);
        bus.volume = 1.0f;
        p.mixer.push_back (std::move (bus));
        return static_cast<int> (p.mixer.size()) - 1;
    }

    int addEffectsBus (Project& p, const std::string& effectType, const std::string& displayName)
    {
        const auto bus = addBus (p, displayName + " bus");
        if (bus < 0)
            return -1;
        if (p.addEffect (bus, effectType) == invalidId)
        {
            p.mixer.pop_back();
            return -1;
        }
        p.mixer[static_cast<size_t> (bus)].effects.back().params["mix"] = 1.0f;   // fully wet: the send sets the amount
        return bus;
    }

    bool setOutput (Project& p, int channel, int target)
    {
        if (channel <= 0 || ! valid (p, channel) || ! valid (p, target) || target == channel)
            return false;
        auto& m = p.mixer[static_cast<size_t> (channel)];
        if (target > 0)
        {
            auto test = p;
            test.mixer[static_cast<size_t> (channel)].output = 0;
            test.mixer[static_cast<size_t> (channel)].directOut = 0;
            if (! test.canRoute (channel, target))
                return false;
        }
        m.output = target;
        m.directOut = 0;
        return true;
    }

    bool setDirectOut (Project& p, int channel, int pair)
    {
        if (channel <= 0 || ! valid (p, channel) || pair < -1 || pair > 32)
            return false;
        p.mixer[static_cast<size_t> (channel)].directOut = pair;
        return true;
    }

    bool addSend (Project& p, int channel, int target, float level, bool preFader)
    {
        if (channel <= 0 || target <= 0 || ! valid (p, channel) || ! valid (p, target) || channel == target)
            return false;
        auto& m = p.mixer[static_cast<size_t> (channel)];
        if (m.sends.size() >= static_cast<size_t> (MixerChannel::maxSends))
            return false;
        for (const auto& s : m.sends)
            if (s.target == target)
                return false;
        if (! p.canRoute (channel, target))
            return false;
        Send s;
        s.target = target;
        s.level = std::clamp (level, 0.0f, Send::maxLevel);
        s.preFader = preFader;
        m.sends.push_back (s);
        return true;
    }

    int routeToNewGroup (Project& p, const std::vector<int>& channels)
    {
        std::vector<int> list;
        for (const auto c : channels)
            if (c > 0 && valid (p, c) && std::find (list.begin(), list.end(), c) == list.end())
                list.push_back (c);
        if (list.empty())
            return -1;
        auto test = p;
        const auto bus = addBus (test, "Group " + std::to_string (nextNumbered (p, "Group ")));
        if (bus < 0)
            return -1;
        for (const auto c : list)
            if (! setOutput (test, c, bus))
                return -1;
        p = std::move (test);
        return bus;
    }

    int sendAll (Project& p, const std::vector<int>& channels, int target, float level)
    {
        int added = 0;
        for (const auto c : channels)
            if (addSend (p, c, target, level))
                ++added;
        return added;
    }

    bool canOutputTo (const Project& p, int channel, int target)
    {
        auto test = p;
        return setOutput (test, channel, target);
    }

    bool canSendTo (const Project& p, int channel, int target)
    {
        auto test = p;
        return addSend (test, channel, target, 0.5f);
    }

    bool retargetSend (Project& p, int channel, int sendIndex, int target)
    {
        if (channel <= 0 || ! valid (p, channel))
            return false;
        auto& sends = p.mixer[static_cast<size_t> (channel)].sends;
        if (sendIndex < 0 || sendIndex >= static_cast<int> (sends.size()))
            return false;
        auto test = p;
        auto& testSends = test.mixer[static_cast<size_t> (channel)].sends;
        const auto keep = testSends[static_cast<size_t> (sendIndex)];
        testSends.erase (testSends.begin() + sendIndex);
        if (! addSend (test, channel, target, keep.level, keep.preFader))
            return false;
        // Back into the same slot, with its switches.
        auto moved = testSends.back();
        moved.muted = keep.muted;
        moved.inverted = keep.inverted;
        testSends.pop_back();
        testSends.insert (testSends.begin() + sendIndex, moved);
        p = std::move (test);
        return true;
    }

    bool setSidechain (Project& p, int channel, Id effectId, int key)
    {
        if (channel <= 0 || ! valid (p, channel))
            return false;
        auto& effects = p.mixer[static_cast<size_t> (channel)].effects;
        auto it = std::find_if (effects.begin(), effects.end(), [effectId] (const Effect& e) { return e.id == effectId; });
        if (it == effects.end())
            return false;
        if (key <= 0 || key == channel)
        {
            it->sidechain = -1;
            return true;
        }
        if (! valid (p, key))
            return false;
        auto test = p;
        for (auto& e : test.mixer[static_cast<size_t> (channel)].effects)
            if (e.id == effectId)
                e.sidechain = -1;
        if (! test.canRoute (key, channel))
            return false;
        it->sidechain = key;
        return true;
    }

    std::vector<int> graphColumns (const Project& p)
    {
        const auto n = static_cast<int> (p.mixer.size());
        std::vector<int> depth (static_cast<size_t> (std::max (n, 0)), -1);   // longest chain feeding the channel
        std::vector<std::vector<int>> feeders (depth.size());
        for (const auto& [from, to] : p.mixGraph().edges)
            if (from > 0 && from < n && to > 0 && to < n)
                feeders[static_cast<size_t> (to)].push_back (from);
        // The graph has no cycles (mixGraph drops them), so a plain memoised walk ends.
        std::function<int (int)> walk = [&] (int c) -> int
        {
            auto& d = depth[static_cast<size_t> (c)];
            if (d >= 0)
                return d;
            int best = 0;
            for (const auto f : feeders[static_cast<size_t> (c)])
                best = std::max (best, walk (f) + 1);
            return d = best;
        };
        int last = 0;
        for (int c = 1; c < n; ++c)
            last = std::max (last, walk (c) + 1);
        if (n > 0)
            depth[0] = last;   // the master closes the graph on the right
        return depth;
    }

    int usersOf (const Project& p, int channel)
    {
        int n = 0;
        for (const auto& t : p.tracks)
            if (t.mixerChannel == channel) ++n;
        for (const auto& i : p.instruments)
            if (i.mixerChannel == channel) ++n;
        for (const auto& pad : p.looper.pads)
            if (! pad.audioFile.empty() && pad.mixerChannel == channel) ++n;
        return n;
    }

    bool removeChannel (Project& p, int channel)
    {
        if (channel <= 0 || ! valid (p, channel) || usersOf (p, channel) > 0)
            return false;
        auto shift = [channel] (int& c, int fallback)
        {
            if (c == channel) c = fallback;
            else if (c > channel) --c;
        };
        p.mixer.erase (p.mixer.begin() + channel);
        for (auto& m : p.mixer)
        {
            shift (m.output, 0);
            m.sends.erase (std::remove_if (m.sends.begin(), m.sends.end(), [channel] (const Send& s) { return s.target == channel; }), m.sends.end());
            for (auto& s : m.sends) shift (s.target, 0);
            for (auto& e : m.effects)
                if (e.sidechain > 0) shift (e.sidechain, -1);
        }
        for (auto& t : p.tracks) shift (t.mixerChannel, 0);
        for (auto& i : p.instruments) shift (i.mixerChannel, 0);
        for (auto& pad : p.looper.pads) shift (pad.mixerChannel, 0);
        for (auto& t : p.tracks)
            for (auto& stem : t.frozenStems) shift (stem.channel, 0);
        p.automation.erase (std::remove_if (p.automation.begin(), p.automation.end(), [channel] (const AutomationLane& l) { return l.channel == channel; }),
                            p.automation.end());
        for (auto& l : p.automation) shift (l.channel, 0);
        return true;
    }
}
