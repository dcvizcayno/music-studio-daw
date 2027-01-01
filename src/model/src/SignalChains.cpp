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
            if (i.mixerChannel == channel
                || (i.drummer && std::any_of (i.drummer->pads.begin(), i.drummer->pads.end(), [channel] (const auto& pad) { return pad.output == channel; })))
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

    namespace
    {
        /** A version of a chain. `origin` gives, for each insert, the slot it had in the chain
            itself (from 1), or 0 for one the variant brought in. */
        struct Version
        {
            Chain chain;
            std::vector<int> origin;
            std::string notes;
        };

        std::optional<Version> versionOf (const Chain& base, const std::string& variantId, const std::string& choiceId)
        {
            Version out { base, {}, {} };
            for (size_t i = 0; i < base.inserts.size(); ++i)
                out.origin.push_back (static_cast<int> (i) + 1);
            if (variantId.empty())
                return out;
            const auto changed = withVariant (base, variantId, choiceId);
            if (! changed)
                return std::nullopt;
            out.chain = *changed;
            const auto play = [&out] (const Variant& v)
            {
                using K = VariantChange::Kind;
                auto& o = out.origin;
                for (const auto& c : v.changes)
                    if (c.kind == K::replaceSlot)
                        o[static_cast<size_t> (c.slot - 1)] = 0;
                    else if (c.kind == K::insertSlot)
                        o.insert (o.begin() + (c.slot - 1), 0);
                    else if (c.kind == K::moveSlot)
                    {
                        const auto slot = o[static_cast<size_t> (c.slot - 1)];
                        o.erase (o.begin() + (c.slot - 1));
                        o.insert (o.begin() + (c.to - 1), slot);
                    }
                    else if (c.kind == K::replaceChain)
                        o.assign (c.steps.size(), 0);
                if (! v.notes.empty())
                    out.notes += (out.notes.empty() ? "" : " ") + v.notes;
            };
            for (const auto& v : base.variants)
                if (v.id == variantId)
                {
                    play (v);
                    for (const auto& c : v.choices)
                        if (c.id == choiceId)
                            play (c);
                }
            return out;
        }

        /** Saved with the song as "variant" or "variant:choice". */
        std::string refOf (const std::string& variantId, const std::string& choiceId)
        {
            return choiceId.empty() ? variantId : variantId + ":" + choiceId;
        }

        std::optional<Version> versionOf (const Chain& base, const std::string& ref)
        {
            const auto colon = ref.find (':');
            return colon == std::string::npos ? versionOf (base, ref, {}) : versionOf (base, ref.substr (0, colon), ref.substr (colon + 1));
        }

        bool sameValue (float a, float b) noexcept { return std::abs (a - b) <= 1.0e-4f * std::max (1.0f, std::abs (b)); }

        std::string nameOf (const EffectFacts& facts, const std::string& effect)
        {
            const auto name = facts.name ? facts.name (effect) : std::string();
            return name.empty() ? effect : name;
        }

        /** True when the effect is still set as the step made it. A setting left out is at its default. */
        bool sameSettings (const Effect& e, const Step& s, const EffectFacts& facts)
        {
            const auto value = [&] (const std::map<std::string, float>& params, const std::string& id) -> std::optional<float>
            {
                if (const auto it = params.find (id); it != params.end())
                    return it->second;
                return facts.defaultValue ? facts.defaultValue (e.type, id) : std::nullopt;
            };
            const auto covers = [&] (const std::map<std::string, float>& ids)
            {
                return std::all_of (ids.begin(), ids.end(), [&] (const auto& entry)
                {
                    const auto a = value (e.params, entry.first), b = value (s.params, entry.first);
                    return a.has_value() == b.has_value() && (! a || sameValue (*a, *b));
                });
            };
            return covers (e.params) && covers (s.params) && e.irPathA.empty() && e.irPathB.empty();
        }

        /** Which step each effect came from (-1 = the user's own), pairing the first, second, ...
            effect of a type with the first, second, ... step of that type. */
        std::vector<int> cameFrom (const std::vector<Effect>& effects, const std::vector<Step>& steps)
        {
            std::vector<int> out;
            std::vector<bool> used (steps.size());
            for (const auto& e : effects)
            {
                out.push_back (-1);
                for (size_t s = 0; s < steps.size(); ++s)
                    if (! used[s] && steps[s].effect == e.type)
                    {
                        used[s] = true;
                        out.back() = static_cast<int> (s);
                        break;
                    }
            }
            return out;
        }

        void listEdits (const std::vector<Effect>& effects, const std::vector<Step>& steps, const std::vector<int>& from,
                        const EffectFacts& facts, std::vector<std::string>& edits)
        {
            int last = -1;
            bool moved = false;
            for (size_t i = 0; i < effects.size(); ++i)
            {
                const auto& e = effects[i];
                const auto label = nameOf (facts, e.type) + " in slot " + std::to_string (i + 1);
                if (from[i] < 0)
                {
                    edits.push_back (label + " is one you added");
                    continue;
                }
                moved = moved || from[i] < last;
                last = std::max (last, from[i]);
                const auto& s = steps[static_cast<size_t> (from[i])];
                if (! sameSettings (e, s, facts))
                    edits.push_back (label + " has settings you changed");
                // A keyed effect goes on and off with its key, which is not an edit.
                const bool bypassed = e.keyRole.empty() ? s.bypassed : (s.bypassed || e.sidechain <= 0);
                if (e.bypassed != bypassed)
                    edits.push_back (label + (e.bypassed ? " is one you turned off" : " is one you turned on"));
                if (e.keyRole.empty() && e.sidechain > 0)
                    edits.push_back (label + " has a key you chose");
            }
            for (size_t s = 0; s < steps.size(); ++s)
                if (std::find (from.begin(), from.end(), static_cast<int> (s)) == from.end())
                    edits.push_back ("You removed " + nameOf (facts, steps[s].effect));
            if (moved)
                edits.push_back ("You changed the order of the effects");
        }

        void listAutomation (const Project& p, const EffectFacts& facts, const std::vector<Effect>& lost, std::vector<std::string>& out)
        {
            const auto say = [&] (Id effect, const std::string& param, const std::string& label)
            {
                for (const auto& e : lost)
                    if (e.id == effect)
                        out.push_back (nameOf (facts, e.type) + ": " + (label.empty() ? param : label));
            };
            for (const auto& l : p.automation)
                if (l.target == AutomationTarget::effectParam)
                    say (l.effectId, l.param, l.label);
            for (const auto& a : p.automationClips)
                if (a.target == AutomationTarget::effectParam)
                    say (a.effectId, a.param, a.label);
        }

        /** Swaps the effects on a channel for another version's. False when they do not fit. */
        bool swapEffects (FactoryPlan& plan, int channel, const Version& from, const Version& to, bool sameChain, bool older,
                          const EffectFacts& facts, SwitchReport& report)
        {
            const auto old = std::move (plan.at (channel).effects);
            plan.at (channel).effects.clear();
            const auto source = cameFrom (old, from.chain.inserts);
            if (older)
                report.edits.push_back ("This chain is from an earlier version of the factory chains, so your changes to it cannot be told apart");
            else
                listEdits (old, from.chain.inserts, source, facts, report.edits);

            auto keys = plan.options.keys;
            for (const auto& e : old)
                if (! e.keyRole.empty() && e.sidechain > 0)
                    (void) keys.emplace (e.keyRole, e.sidechain);   // the key chosen before stays chosen
            std::vector<int> kept;                                  // per new effect: the old one it goes on from
            for (size_t i = 0; i < to.chain.inserts.size(); ++i)
            {
                const auto& step = to.chain.inserts[i];
                const auto count = plan.at (channel).effects.size();
                if (! addStep (plan.song, channel, step, plan.findPlugin, plan.report, &keys))
                    return plan.fail ("The " + plan.at (channel).name + " channel has no room for all its effects, so nothing was changed.");
                if (plan.at (channel).effects.size() == count)
                    continue;   // a retired effect
                auto& made = plan.at (channel).effects.back();
                kept.push_back (-1);
                if (sameChain && to.origin[i] > 0)
                    for (size_t j = 0; j < old.size(); ++j)
                        if (source[j] >= 0 && from.origin[static_cast<size_t> (source[j])] == to.origin[i] && old[j].type == made.type)
                        {
                            made.id = old[j].id;
                            made.windowX = old[j].windowX;
                            made.windowY = old[j].windowY;
                            made.windowScale = old[j].windowScale;
                            kept.back() = static_cast<int> (j);
                        }
                if (! made.keyRole.empty() && made.sidechain <= 0
                    && std::find (report.keys.begin(), report.keys.end(), made.keyRole) == report.keys.end())
                    report.keys.push_back (made.keyRole);
            }
            std::vector<Effect> lost;
            for (size_t j = 0; j < old.size(); ++j)
                if (std::find (kept.begin(), kept.end(), static_cast<int> (j)) == kept.end())
                    lost.push_back (old[j]);
            listAutomation (plan.song, facts, lost, report.automation);

            // A mix snapshot keeps on and off by slot, so its switches follow the effects.
            for (auto& snap : plan.song.mixSnapshots)
                for (auto& sc : snap.channels)
                    if (sc.channel == channel && ! sc.effectBypassed.empty())
                    {
                        const auto was = std::move (sc.effectBypassed);
                        sc.effectBypassed.clear();
                        for (size_t i = 0; i < kept.size(); ++i)
                            sc.effectBypassed.push_back (kept[i] >= 0 && static_cast<size_t> (kept[i]) < was.size() ? was[static_cast<size_t> (kept[i])]
                                                                                                                       : plan.at (channel).effects[i].bypassed);
                    }
            return true;
        }

        /** True when nothing refers to a group or return the app made, and it is still as it was made. */
        bool asMade (const FactoryPlan& plan, int channel, const std::string& name, const std::vector<Step>& steps,
                     const std::string& parent, const std::string& feedsInto, const EffectFacts& facts)
        {
            const auto& p = plan.song;
            const auto& m = p.mixer[static_cast<size_t> (channel)];
            std::vector<std::string> edits;
            listEdits (m.effects, steps, cameFrom (m.effects, steps), facts, edits);
            const auto output = parent.empty() ? 0 : factoryChannel (p, "bus." + parent);
            const bool here = std::any_of (p.automation.begin(), p.automation.end(), [channel] (const auto& a) { return a.channel == channel; })
                || std::any_of (p.automationClips.begin(), p.automationClips.end(), [channel] (const auto& a) { return a.channel == channel; })
                || std::any_of (p.trackGroups.begin(), p.trackGroups.end(), [channel] (const auto& g) { return g.bus == channel; })
                || std::any_of (p.mixSnapshots.begin(), p.mixSnapshots.end(), [channel] (const auto& s)
                   { return std::any_of (s.channels.begin(), s.channels.end(), [channel] (const auto& c) { return c.channel == channel; }); })
                || std::any_of (p.mixer.begin(), p.mixer.end(), [channel] (const auto& c)
                   { return std::any_of (c.effects.begin(), c.effects.end(), [channel] (const auto& e) { return e.sidechain == channel; }); });
            const auto sendsRight = feedsInto.empty() ? m.sends.empty()
                                                      : m.sends.size() == 1 && m.sends[0].target == factoryChannel (p, "return." + feedsInto)
                                                            && ! m.sends[0].preFader && ! m.sends[0].muted && ! m.sends[0].inverted;
            return edits.empty() && ! here && sendsRight && m.name == name && m.factoryChain.empty() && m.output == output && m.directOut == 0
                && m.volume == 1.0f && m.pan == 0.0f && ! m.mono && ! m.muted && ! m.solo && m.role.empty() && m.stageDepth < 0.0f
                && m.channelControlsAtRest() && routing::isUnused (p, channel);
        }

        /** Takes away returns a switch left with no senders, and groups only they fed. One the
            user changed in any way stays. */
        void dropUnused (FactoryPlan& plan, std::vector<std::string> returns, const EffectFacts& facts, int& channel)
        {
            const auto remove = [&] (int c)
            {
                if (! routing::removeChannel (plan.song, c))
                    return false;
                if (c < channel)
                    --channel;
                // The report names channels by number, so it follows the ones that moved down.
                for (auto* list : { &plan.report.chained, &plan.report.routed, &plan.report.busesMade })
                {
                    std::erase (*list, c);
                    for (auto& other : *list)
                        other -= other > c ? 1 : 0;
                }
                return true;
            };
            for (size_t i = 0; i < returns.size(); ++i)
            {
                const auto* spec = plan.set.returnSpec (returns[i]);
                const auto c = factoryChannel (plan.song, "return." + returns[i]);
                if (spec == nullptr || c <= 0 || ! asMade (plan, c, spec->name, spec->inserts, spec->parent, spec->feedsInto, facts) || ! remove (c))
                    continue;
                if (! spec->feedsInto.empty())
                    returns.push_back (spec->feedsInto);
                for (const auto* bus = plan.set.bus (spec->parent); bus != nullptr; bus = plan.set.bus (bus->parent))
                {
                    const auto b = factoryChannel (plan.song, "bus." + bus->id);
                    if (b <= 0 || ! asMade (plan, b, bus->name, bus->inserts, bus->parent, {}, facts) || ! remove (b))
                        break;
                }
            }
        }

        SwitchReport refusedSwitch (std::string why)
        {
            SwitchReport r;
            r.refused = true;
            r.notices = { std::move (why) };
            return r;
        }

        /** Asks, or makes the change. */
        SwitchReport finish (Project& p, FactoryPlan& plan, SwitchReport asked, bool yes)
        {
            if (! yes && (! asked.edits.empty() || ! asked.automation.empty() || ! asked.alsoChanges.empty()))
            {
                asked.needsYes = true;
                return asked;
            }
            plan.song.pruneAutomation();
            static_cast<Report&> (asked) = std::move (plan.report);
            p.adopt (std::move (plan.song));
            return asked;
        }
    }

    SwitchReport switchChain (Project& p, const ChainSet& set, int channel, const ChainPick& pick, bool yes,
                              Options options, const PluginFinder& findPlugin, const EffectFacts& facts)
    {
        if (! validChannel (p, channel) || ! p.mixer[static_cast<size_t> (channel)].factoryId.empty())
            return refusedSwitch ("A chain goes on a track's own channel.");
        const auto byId = [&set] (const std::string& id) -> const Chain*
        {
            const auto it = std::find_if (set.chains.begin(), set.chains.end(), [&id] (const Chain& c) { return ! id.empty() && c.id == id; });
            return it == set.chains.end() ? nullptr : &*it;
        };
        const auto* base = byId (pick.chainId);
        if (base == nullptr)
            return refusedSwitch ("There is no such chain.");
        for (const auto& v : base->variants)
            if (v.id == pick.variantId && ! v.choices.empty() && pick.choiceId.empty())
                return refusedSwitch ("Choose which " + v.name + " first.");
        const auto target = versionOf (*base, pick.variantId, pick.choiceId);
        if (! target)
            return refusedSwitch ("There is no such version of the chain.");

        if (! options.loadChains)
        {
            if (! options.routeToBuses)
                return refusedSwitch ("Choose the chain, the routing or both.");
            FactoryPlan plan { p, set, options, findPlugin, {}, {} };
            plan.song.clearListeners();
            SwitchReport report;
            const auto groupId = busIdFor (plan.song, channel, target->chain);
            const auto was = plan.at (channel).output;
            const auto there = groupId.empty() ? 0 : factoryChannel (plan.song, "bus." + groupId);
            if (plan.at (channel).directOut != 0)
                return refusedSwitch ("This channel has a direct output of its own, so its routing was left alone.");
            if (was == there)
                return refusedSwitch ("This channel already feeds " + plan.at (was).name + ".");
            if (was != 0)
                report.edits.push_back ("The output to " + plan.at (was).name + " is one that is set already");
            if (groupId.empty() ? ! routing::setOutput (plan.song, channel, 0) : ! plan.feed (channel, groupId))
                return refusedSwitch (plan.failure);
            plan.report.routed.push_back (channel);
            return finish (p, plan, std::move (report), yes);
        }

        // What the app put on the channel before. Without that, everything there is the user's.
        const auto ref = p.mixer[static_cast<size_t> (channel)].factoryChain;
        std::optional<Version> now;
        if (const auto* last = byId (ref.chainId); last != nullptr && ref.revision == set.revision)
            now = versionOf (*last, ref.variantId);
        const bool older = ! ref.empty() && ! now;
        const bool sameChain = now && ref.chainId == base->id;
        const Version from = now ? *now : Version {};

        FactoryPlan plan { p, set, options, findPlugin, {}, {} };
        plan.song.clearListeners();
        SwitchReport report;
        report.notes = target->notes;
        if (! swapEffects (plan, channel, from, *target, sameChain, older, facts, report))
            return refusedSwitch (plan.failure);

        const auto wantPan = std::clamp (target->chain.pan, -1.0f, 1.0f);
        if (auto& pan = plan.at (channel).pan; ! sameValue (from.chain.pan, wantPan) || older)
        {
            if (! sameValue (pan, from.chain.pan) && ! sameValue (pan, wantPan))
                report.edits.push_back ("The pan is one you set");
            pan = wantPan;
        }
        if (from.chain.mono != target->chain.mono || older)   // an older chain's own setting is not known here
            plan.at (channel).mono = target->chain.mono;

        std::vector<std::string> unused;
        const bool ownSends = ref.empty() && ! p.mixer[static_cast<size_t> (channel)].sends.empty();
        if (! ownSends)
        {
            const auto wanted = [] (const Chain& c, const std::string& id) -> std::optional<float>
            {
                for (const auto& s : c.sends)
                    if (s.returnId == id)
                        return s.isThrow ? 0.0f : FactoryPlan::linear (s.levelDb);
                return std::nullopt;
            };
            std::vector<std::string> ids;
            for (const auto* chain : { &from.chain, &target->chain })
                for (const auto& s : chain->sends)
                    if (! s.returnId.empty() && std::find (ids.begin(), ids.end(), s.returnId) == ids.end())
                        ids.push_back (s.returnId);
            for (const auto& id : ids)
            {
                const auto was = wanted (from.chain, id), want = wanted (target->chain, id);
                if (was.has_value() == want.has_value() && (! was || sameValue (*was, *want)))
                    continue;   // the two versions agree, so this send is the user's to keep
                const auto to = factoryChannel (plan.song, "return." + id);
                auto& sends = plan.at (channel).sends;
                const auto it = std::find_if (sends.begin(), sends.end(), [to] (const Send& s) { return to > 0 && s.target == to; });
                const bool there = it != sends.end();
                const auto is = [&] (const std::optional<float>& level)
                {
                    return there == level.has_value()
                        && (! there || (sameValue (it->level, *level) && ! it->preFader && ! it->muted && ! it->inverted));
                };
                if (is (want))
                    continue;
                if (! is (was))
                {
                    const auto* spec = set.returnSpec (id);
                    report.edits.push_back ("The send to " + (spec != nullptr ? spec->name : id) + (there ? " is one you set" : " is one you removed"));
                }
                if (want && there)
                    *it = Send { to, *want };
                else if (want)
                {
                    const auto made = plan.returnBus (id);
                    if (made < 0 || ! plan.send (channel, made, *want, false))
                        return refusedSwitch (plan.failure);
                }
                else
                {
                    sends.erase (it);
                    unused.push_back (id);
                    const auto lane = [&] (const auto& a) { return a.target == AutomationTarget::sendLevel && a.channel == channel && a.sendTarget == to; };
                    if (std::any_of (plan.song.automation.begin(), plan.song.automation.end(), lane)
                        || std::any_of (plan.song.automationClips.begin(), plan.song.automationClips.end(), lane))
                        report.automation.push_back ("The send to " + plan.at (to).name);
                }
            }
        }
        // The group, when this is the first chain the channel gets.
        if (ref.empty() && options.routeToBuses && ! target->chain.bus.empty() && plan.at (channel).output == 0 && plan.at (channel).directOut == 0)
        {
            if (! plan.feed (channel, busIdFor (plan.song, channel, target->chain)))
                return refusedSwitch (plan.failure);
            plan.report.routed.push_back (channel);
        }
        plan.at (channel).factoryChain = { base->id, refOf (pick.variantId, pick.choiceId), set.revision };
        plan.song.pruneAutomation();
        dropUnused (plan, unused, facts, channel);
        plan.report.chained.push_back (channel);
        return finish (p, plan, std::move (report), yes);
    }

    SwitchReport switchReturn (Project& p, const ChainSet& set, const std::string& returnId, const std::string& variantId, bool yes,
                               const PluginFinder& findPlugin, const EffectFacts& facts)
    {
        const auto factoryId = "return." + returnId;
        const auto channel = factoryChannel (p, factoryId);
        const auto* spec = set.returnSpec (returnId);
        if (channel < 0 || spec == nullptr)
            return refusedSwitch ("No track sends to that return yet.");
        Chain base;
        base.inserts = spec->inserts;
        base.variants = spec->variants;
        const auto target = versionOf (base, variantId, {});
        if (! target)
            return refusedSwitch ("There is no such version of the return.");
        const auto ref = p.mixer[static_cast<size_t> (channel)].factoryChain;
        const auto now = ref.empty() || ref.revision == set.revision ? versionOf (base, ref.variantId) : std::nullopt;

        const Options options;
        FactoryPlan plan { p, set, options, findPlugin, {}, {} };
        plan.song.clearListeners();
        SwitchReport report;
        report.notes = target->notes;
        for (const auto& m : p.mixer)
            if (std::any_of (m.sends.begin(), m.sends.end(), [channel] (const Send& s) { return s.target == channel; }))
                report.alsoChanges.push_back (m.name);
        if (! swapEffects (plan, channel, now ? *now : Version {}, *target, now.has_value(), ! now, facts, report))
            return refusedSwitch (plan.failure);
        plan.at (channel).factoryChain = variantId.empty() ? FactoryChainRef {} : FactoryChainRef { factoryId, variantId, set.revision };
        plan.report.chained.push_back (channel);
        return finish (p, plan, std::move (report), yes);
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
