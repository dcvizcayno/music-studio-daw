#include <ms/model/SignalChains.h>

#include <ms/model/Arrangements.h>
#include <ms/model/Roles.h>
#include <ms/model/Routing.h>

#include <algorithm>
#include <cmath>

namespace ms::model::chains
{
    namespace
    {
        bool validChannel (const Project& p, int c) noexcept { return c > 0 && c < static_cast<int> (p.mixer.size()); }

        int channelNamed (const Project& p, const std::string& name)
        {
            for (int c = 1; c < static_cast<int> (p.mixer.size()); ++c)
                if (p.mixer[static_cast<size_t> (c)].name == name)
                    return c;
            return -1;
        }

        bool fedByAnotherChannel (const Project& p, int channel)
        {
            for (int c = 1; c < static_cast<int> (p.mixer.size()); ++c)
            {
                const auto& m = p.mixer[static_cast<size_t> (c)];
                if (c != channel && (m.output == channel || std::any_of (m.sends.begin(), m.sends.end(), [channel] (const Send& s) { return s.target == channel; })))
                    return true;
            }
            return false;
        }

        void addNotice (Report& r, std::string text)
        {
            if (std::find (r.notices.begin(), r.notices.end(), text) == r.notices.end())
                r.notices.push_back (std::move (text));
        }

        /** Adds one step; false when the channel is full. */
        bool addStep (Project& p, int channel, const Step& step, const PluginFinder& findPlugin, Report& report)
        {
            if (step.isRetiredNative())
            {
                const auto* label = retiredNativeEffectDisplayName (step.effect);
                addNotice (report, std::string (label != nullptr ? label : step.effect)
                                   + " is retired and was not instantiated; replace manually if needed.");
                return true;
            }
            if (! step.plugin.empty())
            {
                const auto path = findPlugin ? findPlugin (step.plugin) : std::string();
                if (! path.empty())
                    return p.addEffect (channel, "plugin", path) != invalidId;
                addNotice (report, step.plugin + " is not installed: " + (step.label.empty() ? step.effect : step.label)
                                   + " uses the built-in effect instead.");
            }
            const auto id = p.addEffect (channel, step.effect);
            if (id == invalidId)
                return false;
            if (auto* e = p.findEffect (id))
            {
                e->params = step.params;
                e->bypassed = step.bypassed;
            }
            return true;
        }

        /** The default bus with that id: an existing channel of its name, or a new one with its
            inserts. -1 when the mixer is full or the set has no such bus. */
        int busChannel (Project& p, const ChainSet& set, const std::string& id, const PluginFinder& findPlugin, Report& report)
        {
            const auto* spec = set.bus (id);
            if (spec == nullptr || spec->name.empty())
                return -1;
            if (const auto existing = channelNamed (p, spec->name); existing > 0)
                return existing;
            const auto bus = routing::addBus (p, spec->name);
            if (bus < 0)
            {
                addNotice (report, "The mixer is full, so the " + spec->name + " could not be made.");
                return -1;
            }
            for (const auto& step : spec->inserts)
                if (! addStep (p, bus, step, findPlugin, report))
                    break;
            report.busesMade.push_back (bus);
            return bus;
        }
    }

    namespace
    {
        /** The return bus for a ReturnSpec: an existing channel of its name, or a new one with its
            insert, plus its send on into another return. -1 when unknown or the mixer is full. */
        int returnChannel (Project& p, const ChainSet& set, const std::string& id, const PluginFinder& findPlugin, Report& report, int depth = 0)
        {
            const auto* spec = set.returnSpec (id);
            if (spec == nullptr || spec->name.empty() || depth > 2)
                return -1;
            if (const auto existing = channelNamed (p, spec->name); existing > 0)
                return existing;
            const auto bus = routing::addBus (p, spec->name);
            if (bus < 0)
            {
                addNotice (report, "The mixer is full, so the " + spec->name + " return could not be made.");
                return -1;
            }
            (void) addStep (p, bus, spec->insert, findPlugin, report);
            report.busesMade.push_back (bus);
            if (! spec->feedsInto.empty())
            {
                const auto next = returnChannel (p, set, spec->feedsInto, findPlugin, report, depth + 1);
                if (next > 0 && next != bus)
                {
                    const auto level = std::clamp (std::pow (10.0f, spec->feedsIntoDb / 20.0f), 0.0f, Send::maxLevel);
                    (void) routing::addSend (p, bus, next, level, false);
                }
            }
            return bus;
        }
    }

    const ReturnSpec* ChainSet::returnSpec (const std::string& id) const
    {
        const auto it = std::find_if (returns.begin(), returns.end(), [&id] (const ReturnSpec& r) { return r.id == id; });
        return it == returns.end() ? nullptr : &*it;
    }

    const Chain* ChainSet::chainForRole (roles::Role role) const
    {
        if (role == roles::Role::none)
            return nullptr;
        const auto* own = chainFor (roles::info (role).id);
        return own != nullptr ? own : chainFor (roles::info (roles::broadRole (role)).id);
    }

    const Chain* ChainSet::chainFor (const std::string& roleId) const
    {
        const auto it = std::find_if (chains.begin(), chains.end(), [&roleId] (const Chain& c) { return c.role == roleId; });
        return it == chains.end() ? nullptr : &*it;
    }

    const BusSpec* ChainSet::bus (const std::string& id) const
    {
        const auto it = std::find_if (buses.begin(), buses.end(), [&id] (const BusSpec& b) { return b.id == id; });
        return it == buses.end() ? nullptr : &*it;
    }

    Source sourceOf (const Project& p, int channel)
    {
        bool audio = false, midi = false;
        arrangements::forEachTrack (p, [&] (const Track& t)
        {
            if (t.mixerChannel != channel)
                return;
            if (t.kind == TrackKind::audio) audio = true;
            else if (t.kind == TrackKind::midi) midi = true;
        });
        for (const auto& i : p.instruments)
            if (i.mixerChannel == channel)
                midi = true;
        for (const auto& pad : p.looper.pads)
            if (! pad.audioFile.empty() && pad.mixerChannel == channel)
                audio = true;
        return audio ? Source::audio : midi ? Source::midi : Source::none;
    }

    bool untouched (const Project& p, int channel)
    {
        if (! validChannel (p, channel))
            return false;
        const auto& m = p.mixer[static_cast<size_t> (channel)];
        return m.effects.empty() && m.sends.empty() && m.output == 0 && m.directOut == 0
            && ! m.mono && m.channelControlsAtRest()
            && routing::usersOf (p, channel) > 0 && ! fedByAnotherChannel (p, channel);
    }

    std::string busIdFor (const Project& p, int channel, const Chain& chain)
    {
        if (chain.bus != instrumentsBus)
            return chain.bus;
        return sourceOf (p, channel) == Source::audio ? "instrumentsAudio" : "instrumentsMidi";
    }

    Report apply (Project& p, const ChainSet& set, const std::vector<int>& channels, Options options, const PluginFinder& findPlugin)
    {
        Report report;
        if (! options.loadChains && ! options.routeToBuses)
            return report;
        for (const auto channel : channels)
        {
            if (! untouched (p, channel))
                continue;
            const auto role = roles::channelRole (p, channel).role;
            if (role == roles::Role::none)
                continue;
            const auto* chain = set.chainForRole (role);
            if (chain == nullptr)
                continue;

            if (options.loadChains)
            {
                bool added = false;
                for (const auto& step : chain->inserts)
                {
                    if (! addStep (p, channel, step, findPlugin, report))
                        break;
                    added = true;
                }
                auto& m = p.mixer[static_cast<size_t> (channel)];
                if (m.pan == 0.0f)
                    m.pan = std::clamp (chain->pan, -1.0f, 1.0f);
                m.mono = m.mono || chain->mono;
                for (const auto& send : chain->sends)
                {
                    if (! send.returnId.empty())
                    {
                        const auto target = returnChannel (p, set, send.returnId, findPlugin, report);
                        if (target > 0)
                        {
                            const auto level = send.isThrow ? 0.0f : std::clamp (std::pow (10.0f, send.levelDb / 20.0f), 0.0f, Send::maxLevel);
                            (void) routing::addSend (p, channel, target, level, send.preFader);
                        }
                        continue;
                    }
                    const auto target = channelNamed (p, send.bus);
                    if (target < 0)
                    {
                        addNotice (report, "No \"" + send.bus + "\" channel yet, so its sends were left out. Make the bus and run the chains again on new channels.");
                        continue;
                    }
                    const auto level = std::clamp (std::pow (10.0f, send.levelDb / 20.0f), 0.0f, Send::maxLevel);
                    (void) routing::addSend (p, channel, target, level, send.preFader);
                }
                if (added)
                    report.chained.push_back (channel);
            }

            if (options.routeToBuses && ! chain->bus.empty())
            {
                const auto bus = busChannel (p, set, busIdFor (p, channel, *chain), findPlugin, report);
                if (bus > 0 && bus != channel && routing::setOutput (p, channel, bus))
                    report.routed.push_back (channel);
            }
        }
        return report;
    }

    Report applyAll (Project& p, const ChainSet& set, Options options, const PluginFinder& findPlugin)
    {
        std::vector<int> all;
        for (int c = 1; c < static_cast<int> (p.mixer.size()); ++c)
            all.push_back (c);
        return apply (p, set, all, options, findPlugin);
    }

    float trimGain (float rmsDb, float targetDb) noexcept
    {
        if (! std::isfinite (rmsDb) || rmsDb < -90.0f)
            return 1.0f;
        return std::pow (10.0f, std::clamp (targetDb - rmsDb, -24.0f, 24.0f) / 20.0f);
    }

    float activeTrimGain (const float* const* channels, int numChannels, int numFrames,
                          double sampleRate, float targetDb, float peakCeilingDb) noexcept
    {
        if (channels == nullptr || numChannels <= 0 || numFrames <= 0)
            return 1.0f;

        const auto rate = sampleRate > 0.0 ? sampleRate : 48000.0;
        const auto blockFrames = std::max (1, static_cast<int> (std::lround (rate * 0.1)));   // 100 ms analysis windows
        constexpr double gateMeanSquare = 1.0e-5;   // -50 dBFS absolute activity gate

        double activeSum = 0.0;
        int activeBlocks = 0;
        float peakAbs = 0.0f;

        for (int start = 0; start < numFrames; start += blockFrames)
        {
            const auto n = std::min (blockFrames, numFrames - start);
            double blockSum = 0.0;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const auto* x = channels[ch];
                if (x == nullptr)
                    continue;
                for (int i = 0; i < n; ++i)
                {
                    const auto s = x[start + i];
                    if (! std::isfinite (s))
                        continue;
                    peakAbs = std::max (peakAbs, std::fabs (s));
                    blockSum += static_cast<double> (s) * s;
                }
            }
            const auto blockMs = blockSum / static_cast<double> (std::max (1, n * numChannels));
            if (blockMs >= gateMeanSquare)
            {
                activeSum += blockMs;
                ++activeBlocks;
            }
        }

        if (activeBlocks == 0 || peakAbs <= 1.0e-6f)
            return 1.0f;

        const auto activeRmsDb = static_cast<float> (10.0 * std::log10 (activeSum / static_cast<double> (activeBlocks)));
        auto gain = trimGain (activeRmsDb, targetDb);
        const auto ceilingLinear = std::pow (10.0f, peakCeilingDb / 20.0f);
        gain = std::min (gain, ceilingLinear / peakAbs);
        return std::clamp (gain, 0.0f, 4.0f);
    }

    std::vector<Step> stepsFrom (const Project& p, int channel, int* pluginsLeftOut)
    {
        std::vector<Step> steps;
        int plugins = 0;
        if (channel >= 0 && channel < static_cast<int> (p.mixer.size()))
            for (const auto& e : p.mixer[static_cast<size_t> (channel)].effects)
            {
                if (! e.pluginPath.empty() || e.type.empty() || e.type == "plugin")
                {
                    ++plugins;
                    continue;
                }
                Step s;
                s.effect = e.type;
                s.params = e.params;
                s.bypassed = e.bypassed;
                if (e.isRetiredNative())
                {
                    s.pluginState = e.pluginState.str();
                    s.unknownFieldsJson = e.unknownFieldsJson;
                }
                steps.push_back (std::move (s));
            }
        if (pluginsLeftOut != nullptr)
            *pluginsLeftOut = plugins;
        return steps;
    }
}
