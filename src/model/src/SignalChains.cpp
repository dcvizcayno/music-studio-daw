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
        bool addStep (Project& p, int channel, const Step& step, const PluginFinder& findPlugin, Report& report,
                      const std::map<std::string, int>* keys = nullptr)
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
                if (! step.keyRole.empty())
                {
                    const auto role = roles::fromId (step.keyRole);
                    e->keyRole = step.keyRole;
                    e->bypassed = true;
                    const auto chosen = keys != nullptr ? keys->find (step.keyRole) : std::map<std::string, int>::const_iterator {};
                    if (keys != nullptr && chosen != keys->end() && chosen->second != channel
                        && routing::setSidechain (p, channel, id, chosen->second))
                    {
                        if (auto* keyed = p.findEffect (id))
                            keyed->bypassed = step.bypassed || keyed->sidechain <= 0;
                        return true;
                    }
                    addNotice (report, (step.label.empty() ? step.effect : step.label) + " is switched off until you choose the "
                                       + (role ? std::string (roles::info (*role).name) : step.keyRole) + " channel that keys it.");
                }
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
            for (const auto& step : spec->inserts)
                if (! addStep (p, bus, step, findPlugin, report))
                    break;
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

    bool applyChange (Chain& chain, const VariantChange& change, std::string& why)
    {
        using K = VariantChange::Kind;
        const auto count = static_cast<int> (chain.inserts.size());
        const auto exists = [&] (int slot)
        {
            if (slot >= 1 && slot <= count)
                return true;
            why = "there is no slot " + std::to_string (slot);
            return false;
        };
        const auto fits = [&] (size_t steps)
        {
            if (steps <= static_cast<size_t> (MixerChannel::maxEffects))
                return true;
            why = "a chain holds " + std::to_string (MixerChannel::maxEffects) + " effects at most";
            return false;
        };
        const auto at = [&chain] (int slot) { return chain.inserts.begin() + (slot - 1); };
        switch (change.kind)
        {
            case K::editSlot:
                if (! exists (change.slot))
                    return false;
                for (const auto& [id, value] : change.params)
                    at (change.slot)->params[id] = value;
                if (change.on)
                    at (change.slot)->bypassed = ! *change.on;
                return true;
            case K::replaceSlot:
                if (! exists (change.slot) || change.steps.size() != 1)
                    return false;
                *at (change.slot) = change.steps.front();
                return true;
            case K::insertSlot:
                if (change.slot != count + 1 && ! exists (change.slot))
                    return false;
                if (change.steps.size() != 1 || ! fits (chain.inserts.size() + 1))
                    return false;
                chain.inserts.insert (at (change.slot), change.steps.front());
                return true;
            case K::moveSlot:
            {
                if (! exists (change.slot) || ! exists (change.to))
                    return false;
                auto step = std::move (*at (change.slot));
                chain.inserts.erase (at (change.slot));
                chain.inserts.insert (at (change.to), std::move (step));
                return true;
            }
            case K::replaceChain:
                if (! fits (change.steps.size()))
                    return false;
                chain.inserts = change.steps;
                return true;
            case K::setSend:
            {
                auto it = std::find_if (chain.sends.begin(), chain.sends.end(), [&] (const ChainSend& s) { return s.returnId == change.returnId; });
                if (it == chain.sends.end())
                {
                    chain.sends.emplace_back();
                    it = chain.sends.end() - 1;
                    it->returnId = change.returnId;
                }
                it->isThrow = change.silent;
                if (! change.silent)
                    it->levelDb = change.levelDb;
                return true;
            }
            case K::silenceSends:
                for (auto& s : chain.sends)
                    s.isThrow = true;
                return true;
            case K::setPan:  chain.pan = change.pan;   return true;
            case K::setMono: chain.mono = change.mono; return true;
        }
        return false;
    }

    std::optional<Chain> withVariant (const Chain& base, const std::string& variantId, const std::string& choiceId)
    {
        const auto find = [] (const std::vector<Variant>& list, const std::string& id)
        {
            const auto it = std::find_if (list.begin(), list.end(), [&id] (const Variant& v) { return v.id == id; });
            return it == list.end() ? nullptr : &*it;
        };
        const auto* variant = find (base.variants, variantId);
        const auto* choice = variant != nullptr && ! choiceId.empty() ? find (variant->choices, choiceId) : nullptr;
        if (variant == nullptr || (! choiceId.empty() && choice == nullptr))
            return std::nullopt;
        auto chain = base;
        std::string why;
        for (const auto* part : { variant, choice })
            if (part != nullptr)
                for (const auto& change : part->changes)
                    if (! applyChange (chain, change, why))
                        return std::nullopt;
        return chain;
    }

    std::optional<ReturnSpec> withVariant (const ReturnSpec& base, const std::string& variantId, const std::string& choiceId)
    {
        Chain chain;
        chain.inserts = base.inserts;
        chain.variants = base.variants;
        auto changed = withVariant (chain, variantId, choiceId);
        if (! changed)
            return std::nullopt;
        auto out = base;
        out.inserts = std::move (changed->inserts);
        return out;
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

    int factoryChannel (const Project& p, const std::string& factoryId)
    {
        if (! factoryId.empty())
            for (int c = 1; c < static_cast<int> (p.mixer.size()); ++c)
                if (p.mixer[static_cast<size_t> (c)].factoryId == factoryId)
                    return c;
        return -1;
    }

    bool takesFactoryChain (const Project& p, int channel)
    {
        if (! validChannel (p, channel))
            return false;
        const auto& m = p.mixer[static_cast<size_t> (channel)];
        return m.factoryId.empty() && m.factoryChain.empty() && m.effects.empty() && m.channelControlsAtRest()
            && routing::usersOf (p, channel) > 0 && ! fedByAnotherChannel (p, channel);
    }

    namespace
    {
        /** Works on a copy of the song. Any step that fails sets `failure`, and the copy is dropped. */
        struct FactoryPlan
        {
            Project song;
            const ChainSet& set;
            const Options& options;
            const PluginFinder& findPlugin;
            Report report;
            std::string failure;

            MixerChannel& at (int c) { return song.mixer[static_cast<size_t> (c)]; }

            bool fail (std::string why)
            {
                if (failure.empty())
                    failure = std::move (why);
                return false;
            }

            int make (const std::string& factoryId, const std::string& name, const std::vector<Step>& steps)
            {
                const auto c = routing::addBus (song, name);
                if (c < 0)
                {
                    (void) fail ("The mixer has no room for the " + name + " channel, so nothing was changed.");
                    return -1;
                }
                at (c).factoryId = factoryId;
                at (c).autoName = name;   // the app's name, so it says nothing about a role
                report.busesMade.push_back (c);
                return load (c, steps) ? c : -1;
            }

            bool load (int channel, const std::vector<Step>& steps)
            {
                for (const auto& step : steps)
                {
                    if (! addStep (song, channel, step, findPlugin, report, &options.keys))
                        return fail ("The " + at (channel).name + " channel has no room for all its effects, so nothing was changed.");
                }
                return true;
            }

            bool feed (int channel, const std::string& groupId)
            {
                if (groupId.empty())
                    return true;   // the master, where a new channel goes already
                const auto to = group (groupId);
                if (to < 0)
                    return false;
                return routing::setOutput (song, channel, to)
                    || fail (at (channel).name + " cannot feed " + at (to).name + " without making a loop, so nothing was changed.");
            }

            bool send (int channel, int to, float level, bool preFader)
            {
                return routing::addSend (song, channel, to, level, preFader)
                    || fail (at (channel).name + " cannot send to " + at (to).name + " without making a loop, so nothing was changed.");
            }

            // The reader has refused parents and returns that go round, so both walks end.
            int group (const std::string& id)
            {
                const auto factoryId = "bus." + id;
                if (const auto found = factoryChannel (song, factoryId); found > 0)
                    return found;   // as the user left it
                const auto* spec = set.bus (id);
                if (spec == nullptr)
                {
                    (void) fail ("The chains file has no group \"" + id + "\", so nothing was changed.");
                    return -1;
                }
                const auto c = make (factoryId, spec->name, spec->inserts);
                return c > 0 && feed (c, spec->parent) ? c : -1;
            }

            int returnBus (const std::string& id)
            {
                const auto factoryId = "return." + id;
                if (const auto found = factoryChannel (song, factoryId); found > 0)
                    return found;
                const auto* spec = set.returnSpec (id);
                if (spec == nullptr)
                {
                    (void) fail ("The chains file has no return \"" + id + "\", so nothing was changed.");
                    return -1;
                }
                const auto c = make (factoryId, spec->name, spec->inserts);
                if (c < 0 || ! feed (c, spec->parent))
                    return -1;
                if (! spec->feedsInto.empty())
                {
                    const auto next = returnBus (spec->feedsInto);
                    if (next < 0 || ! send (c, next, linear (spec->feedsIntoDb), false))
                        return -1;
                }
                return c;
            }

            static float linear (float db) { return std::clamp (std::pow (10.0f, db / 20.0f), 0.0f, Send::maxLevel); }

            bool addChannel (int channel, const Chain& chain)
            {
                // What the user had set before anything here runs.
                const bool freeOutput = at (channel).output == 0 && at (channel).directOut == 0;
                const bool freeSends = at (channel).sends.empty();
                if (options.loadChains)
                {
                    if (! load (channel, chain.inserts))
                        return false;
                    if (at (channel).pan == 0.0f)
                        at (channel).pan = std::clamp (chain.pan, -1.0f, 1.0f);
                    at (channel).mono = at (channel).mono || chain.mono;
                    if (! chain.id.empty())
                        at (channel).factoryChain = { chain.id, {}, set.revision };
                    report.chained.push_back (channel);
                }
                if (options.routeToBuses && freeOutput && ! chain.bus.empty())
                {
                    if (! feed (channel, busIdFor (song, channel, chain)))
                        return false;
                    report.routed.push_back (channel);
                }
                if (options.loadChains && freeSends)
                    for (const auto& s : chain.sends)
                    {
                        // A personal chain can name a channel of the user's own. Only that is found by name.
                        const auto to = s.returnId.empty() ? channelNamed (song, s.bus) : returnBus (s.returnId);
                        if (to < 0 && s.returnId.empty())
                        {
                            addNotice (report, "No \"" + s.bus + "\" channel yet, so its sends were left out.");
                            continue;
                        }
                        if (to < 0 || ! send (channel, to, s.isThrow ? 0.0f : linear (s.levelDb), s.preFader))
                            return false;
                    }
                return true;
            }
        };
    }

    Report applyFactory (Project& p, const ChainSet& set, const std::vector<int>& channels, Options options, const PluginFinder& findPlugin)
    {
        if (! options.loadChains && ! options.routeToBuses)
            return {};
        // The roles come from the song as it is, not from what this adds to it.
        std::vector<std::pair<int, const Chain*>> work;
        for (const auto channel : channels)
            if (takesFactoryChain (p, channel) && std::none_of (work.begin(), work.end(), [channel] (const auto& w) { return w.first == channel; }))
                if (const auto* chain = set.chainForRole (roles::channelRole (p, channel).role))
                    work.emplace_back (channel, chain);
        if (work.empty())
            return {};

        FactoryPlan plan { p, set, options, findPlugin, {}, {} };
        plan.song.clearListeners();   // nobody hears about a copy that may be dropped
        for (const auto& [channel, chain] : work)
            if (! plan.addChannel (channel, *chain))
            {
                Report refused;
                refused.refused = true;
                refused.notices = { plan.failure };
                return refused;
            }
        if (plan.report.changedSomething())
            p.adopt (std::move (plan.song));
        return std::move (plan.report);
    }

    std::vector<std::string> keysNeeded (const Project& p, const ChainSet& set, const std::vector<int>& channels)
    {
        std::vector<std::string> out;
        for (const auto channel : channels)
            if (takesFactoryChain (p, channel))
                if (const auto* chain = set.chainForRole (roles::channelRole (p, channel).role))
                    for (const auto& step : chain->inserts)
                        if (! step.keyRole.empty() && std::find (out.begin(), out.end(), step.keyRole) == out.end())
                            out.push_back (step.keyRole);
        return out;
    }

    std::vector<int> keyCandidates (const Project& p, const std::string& roleId)
    {
        std::vector<int> out;
        if (const auto role = roles::fromId (roleId))
            for (int c = 1; c < static_cast<int> (p.mixer.size()); ++c)
                if (p.mixer[static_cast<size_t> (c)].factoryId.empty() && roles::channelRole (p, c).role == *role)
                    out.push_back (c);
        return out;
    }

    std::vector<MissingKey> missingKeys (const Project& p)
    {
        std::vector<MissingKey> out;
        for (size_t c = 0; c < p.mixer.size(); ++c)
            for (const auto& e : p.mixer[c].effects)
                if (! e.keyRole.empty() && e.sidechain <= 0)
                    out.push_back ({ static_cast<int> (c), e.id, e.keyRole });
        return out;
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
