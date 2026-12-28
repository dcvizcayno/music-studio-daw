#include <ms/model/Routing.h>
#include <ms/model/TrackGroups.h>
#include <ms/model/Arrangements.h>

#include <algorithm>
#include <cctype>
#include <cmath>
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

    Id copyEffect (Project& p, int channel, int from, int to)
    {
        if (channel < 0 || channel >= static_cast<int> (p.mixer.size()))
            return invalidId;
        auto& fx = p.mixer[static_cast<size_t> (channel)].effects;
        const auto n = static_cast<int> (fx.size());
        if (from < 0 || from >= n || to < 0 || to > n || n >= MixerChannel::maxEffects)
            return invalidId;
        auto copy = fx[static_cast<size_t> (from)];
        copy.id = p.newId();
        const auto id = copy.id;
        fx.insert (fx.begin() + to, std::move (copy));
        p.changed();
        return id;
    }

    bool setOutput (Project& p, int channel, int target)
    {
        if (channel <= 0 || ! valid (p, channel) || ! valid (p, target) || target == channel)
            return false;
        auto& m = p.mixer[static_cast<size_t> (channel)];
        if (target > 0)
        {
            // Zero-copy cycle check: a simple path from target to channel never traverses channel's outgoing edges.
            if (! p.canRoute (channel, target))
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
        if (channel <= 0 || ! valid (p, channel) || ! valid (p, target) || target == channel)
            return false;
        return target == 0 || p.canRoute (channel, target);
    }

    bool canSendTo (const Project& p, int channel, int target)
    {
        if (channel <= 0 || target <= 0 || ! valid (p, channel) || ! valid (p, target) || channel == target)
            return false;
        const auto& m = p.mixer[static_cast<size_t> (channel)];
        if (m.sends.size() >= static_cast<size_t> (MixerChannel::maxSends))
            return false;
        for (const auto& s : m.sends)
            if (s.target == target)
                return false;
        return p.canRoute (channel, target);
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
        for (auto& l : test.automation)
            if (l.target == AutomationTarget::sendLevel && l.channel == channel && l.sendTarget == keep.target)
                l.sendTarget = target;
        for (auto& a : test.automationClips)
            if (a.target == AutomationTarget::sendLevel && a.channel == channel && a.sendTarget == keep.target)
                a.sendTarget = target;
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
        const bool waiting = ! it->keyRole.empty() && it->sidechain <= 0;
        if (key <= 0 || key == channel)
        {
            it->sidechain = -1;
            if (! it->keyRole.empty())
                it->bypassed = true;   // ADR-0215: off without the key it was made for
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
        if (waiting)
            it->bypassed = false;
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

    /** Mr Drummer's pads can play through channels of their own (ADR-0226). */
    static bool padsPlayThrough (const Instrument& i, int channel)
    {
        return i.drummer && std::any_of (i.drummer->pads.begin(), i.drummer->pads.end(), [channel] (const auto& pad) { return pad.output == channel; });
    }

    int usersOf (const Project& p, int channel)
    {
        int n = 0;
        arrangements::forEachTrack (p, [&n, channel] (const Track& t) { if (t.mixerChannel == channel) ++n; });
        for (const auto& i : p.instruments)
            if (i.mixerChannel == channel || padsPlayThrough (i, channel)) ++n;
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
            {
                if (e.sidechain == channel && ! e.keyRole.empty())
                    e.bypassed = true;   // its key is gone (ADR-0215)
                if (e.sidechain > 0) shift (e.sidechain, -1);
            }
        }
        arrangements::forEachTrack (p, [&shift] (Track& t)
        {
            shift (t.mixerChannel, 0);
            for (auto& stem : t.frozenStems) shift (stem.channel, 0);
        });
        for (auto& i : p.instruments)
        {
            shift (i.mixerChannel, 0);
            if (i.drummer)
                for (auto& pad : i.drummer->pads) shift (pad.output, drummer::ownOutput);
        }
        for (auto& pad : p.looper.pads) shift (pad.mixerChannel, 0);
        p.automation.erase (std::remove_if (p.automation.begin(), p.automation.end(), [channel] (const AutomationLane& l)
        {
            return l.channel == channel || (l.target == AutomationTarget::sendLevel && l.sendTarget == channel);
        }), p.automation.end());
        for (auto& l : p.automation)
        {
            shift (l.channel, 0);
            if (l.target == AutomationTarget::sendLevel)
                shift (l.sendTarget, -1);
        }
        for (auto& a : p.automationClips)
        {
            shift (a.channel, -1);   // its clips stay but drive nothing
            if (a.target == AutomationTarget::sendLevel)
            {
                if (a.sendTarget == channel)
                {
                    a.channel = -1;
                    a.sendTarget = -1;
                }
                else
                    shift (a.sendTarget, -1);
            }
        }
        for (auto& g : p.trackGroups) shift (g.bus, -1);          // a group whose bus went no longer sums
        for (auto& snap : p.mixSnapshots)
        {
            snap.channels.erase (std::remove_if (snap.channels.begin(), snap.channels.end(),
                                                 [channel] (const MixSnapshotChannel& sc) { return sc.channel == channel; }),
                                 snap.channels.end());
            for (auto& sc : snap.channels)
            {
                shift (sc.channel, 0);
                sc.sends.erase (std::remove_if (sc.sends.begin(), sc.sends.end(),
                                                [channel] (const MixSnapshotSend& ss) { return ss.target == channel; }),
                                sc.sends.end());
                for (auto& ss : sc.sends)
                    shift (ss.target, 0);
            }
        }
        return true;
    }

    bool moveChannel (Project& p, int channel, int newIndex)
    {
        const auto n = static_cast<int> (p.mixer.size());
        if (channel <= 0 || channel >= n || newIndex <= 0 || newIndex >= n || newIndex == channel)
            return false;
        // Old channel number -> new one: the moved channel lands at newIndex, those between shift by one.
        auto remap = [channel, newIndex] (int c) noexcept
        {
            if (c == channel) return newIndex;
            if (channel < newIndex && c > channel && c <= newIndex) return c - 1;
            if (newIndex < channel && c >= newIndex && c < channel) return c + 1;
            return c;
        };
        auto fix = [&remap] (int& c) { if (c > 0) c = remap (c); };

        auto moved = std::move (p.mixer[static_cast<size_t> (channel)]);
        p.mixer.erase (p.mixer.begin() + channel);
        p.mixer.insert (p.mixer.begin() + newIndex, std::move (moved));
        for (auto& m : p.mixer)
        {
            fix (m.output);
            for (auto& s : m.sends) fix (s.target);
            for (auto& e : m.effects) fix (e.sidechain);
        }
        arrangements::forEachTrack (p, [&fix] (Track& t)
        {
            fix (t.mixerChannel);
            for (auto& stem : t.frozenStems) fix (stem.channel);
        });
        for (auto& g : p.trackGroups) fix (g.bus);
        for (auto& i : p.instruments)
        {
            fix (i.mixerChannel);
            if (i.drummer)
                for (auto& pad : i.drummer->pads) fix (pad.output);
        }
        for (auto& pad : p.looper.pads) fix (pad.mixerChannel);
        for (auto& l : p.automation)
        {
            fix (l.channel);
            if (l.target == AutomationTarget::sendLevel)
                fix (l.sendTarget);
        }
        for (auto& a : p.automationClips)
        {
            fix (a.channel);
            if (a.target == AutomationTarget::sendLevel)
                fix (a.sendTarget);
        }
        for (auto& snap : p.mixSnapshots)
            for (auto& sc : snap.channels)
            {
                fix (sc.channel);
                for (auto& ss : sc.sends)
                    fix (ss.target);
            }
        return true;
    }

    bool canMoveChannels (const Project& p, const std::vector<int>& channels, int direction)
    {
        const auto n = static_cast<int> (p.mixer.size());
        bool any = false;
        for (const auto c : channels)
        {
            if (c <= 0)
                continue;
            if (c >= n || c + direction <= 0 || c + direction >= n)
                return false;
            any = true;
        }
        return any && (direction == 1 || direction == -1);
    }

    bool moveChannels (Project& p, std::vector<int> channels, int direction)
    {
        if (! canMoveChannels (p, channels, direction))
            return false;
        // The one in front goes first, so no selected channel steps over another.
        std::sort (channels.begin(), channels.end());
        channels.erase (std::unique (channels.begin(), channels.end()), channels.end());
        if (direction > 0)
            std::reverse (channels.begin(), channels.end());
        for (const auto c : channels)
            if (c > 0)
                moveChannel (p, c, c + direction);
        return true;
    }

    bool applyChannelState (Project& p, int channel, MixerChannel state)
    {
        if (! valid (p, channel))
            return false;
        auto& m = p.mixer[static_cast<size_t> (channel)];
        if (! state.name.empty() && channel > 0)
            m.name = std::move (state.name);
        m.volume = state.volume;
        m.pan = state.pan;
        m.mono = state.mono;
        m.effectsOn = state.effectsOn;
        m.eq = state.eq;
        m.eq.clamp();
        m.invertPolarity = state.invertPolarity;
        m.separation = std::clamp (state.separation, -1.0f, 1.0f);
        m.swapSides = state.swapSides;
        m.delayMs = std::clamp (state.delayMs, 0.0f, MixerChannel::maxDelayMs);
        m.factoryChain = {};   // another sound: no longer the factory chain (ADR-0215)
        m.effects.clear();
        for (auto& e : state.effects)
        {
            if (static_cast<int> (m.effects.size()) >= MixerChannel::maxEffects)
                break;
            e.id = p.newId();
            e.sidechain = -1;
            if (! e.keyRole.empty())
                e.bypassed = true;
            m.effects.push_back (std::move (e));
        }
        p.pruneAutomation();
        return true;
    }

    int DelayCompensation::totalDelay() const noexcept
    {
        int sum = 0;
        for (const auto d : outputDelay) sum += d;
        for (const auto& sends : sendDelay)
            for (const auto d : sends) sum += d;
        for (const auto& scs : sidechainDelay)
            for (const auto d : scs) sum += d;
        return sum;
    }

    DelayCompensation delayCompensation (const Project& p, const MixGraph& graph, const std::vector<int>& latency,
                                         const std::vector<std::vector<int>>& effectLatencies)
    {
        const auto n = static_cast<int> (p.mixer.size());
        DelayCompensation dc;
        dc.arrival.assign (static_cast<size_t> (std::max (n, 1)), 0);
        dc.outputDelay.assign (dc.arrival.size(), 0);
        dc.sendDelay.resize (dc.arrival.size());
        dc.sidechainDelay.resize (dc.arrival.size());
        if (n == 0)
            return dc;

        auto own = [&latency] (int c) { return c < static_cast<int> (latency.size()) ? std::max (0, latency[static_cast<size_t> (c)]) : 0; };
        // Cumulative latency already on channel c's signal before insert slot `slotIdx` runs:
        // instrument latency (if any) plus every active insert ahead of `slotIdx`.
        auto upstreamAt = [&] (int c, size_t slotIdx) -> int
        {
            if (static_cast<size_t> (c) >= effectLatencies.size())
                return 0;
            const auto& slots = effectLatencies[static_cast<size_t> (c)];
            int fxSum = 0, before = 0;
            for (size_t i = 0; i < slots.size(); ++i)
            {
                const auto l = std::max (0, slots[i]);
                fxSum += l;
                if (i < slotIdx)
                    before += l;
            }
            const auto instLat = std::max (0, own (c) - fxSum);
            return instLat + before;
        };
        auto activeSidechainKey = [&] (int c, const Effect& fx) -> int
        {
            const auto& m = p.mixer[static_cast<size_t> (c)];
            if (fx.bypassed || ! m.effectsOn || fx.sidechain <= 0 || fx.sidechain >= n || fx.sidechain == c)
                return -1;
            return (c == 0 || graph.hasEdge (fx.sidechain, c)) ? fx.sidechain : -1;
        };
        // Where each channel's output goes, as the player plays it: a bus it may feed, else the master.
        auto outputOf = [&] (int c) -> int
        {
            const auto& m = p.mixer[static_cast<size_t> (c)];
            if (m.directOut != 0)
                return -1;
            return graph.hasEdge (c, m.output) ? m.output : 0;
        };

        // Sources (including sidechain keys) precede the channels they feed in graph.order, so one pass settles arrivals.
        auto alignSidechains = [&] (int c)
        {
            const auto& effects = p.mixer[static_cast<size_t> (c)].effects;
            for (size_t k = 0; k < effects.size(); ++k)
                if (const auto key = activeSidechainKey (c, effects[k]); key > 0)
                {
                    const auto keyReady = dc.arrival[static_cast<size_t> (key)] + own (key);
                    const auto neededArrival = keyReady - upstreamAt (c, k);
                    if (neededArrival > dc.arrival[static_cast<size_t> (c)])
                        dc.arrival[static_cast<size_t> (c)] = neededArrival;
                }
        };
        auto feed = [&] (int from, int to) { auto& a = dc.arrival[static_cast<size_t> (to)]; a = std::max (a, dc.arrival[static_cast<size_t> (from)] + own (from)); };
        for (const auto c : graph.order)
        {
            if (c <= 0 || c >= n)
                continue;
            alignSidechains (c);
            if (const auto out = outputOf (c); out >= 0)
                feed (c, out);
            for (const auto& s : p.mixer[static_cast<size_t> (c)].sends)
                if (s.target > 0 && s.target < n && graph.hasEdge (c, s.target))
                    feed (c, s.target);
        }
        alignSidechains (0);

        for (int c = 0; c < n; ++c)
        {
            const auto ready = dc.arrival[static_cast<size_t> (c)] + own (c);
            if (c > 0)
            {
                if (const auto out = outputOf (c); out >= 0)
                    dc.outputDelay[static_cast<size_t> (c)] = dc.arrival[static_cast<size_t> (out)] - ready;
                const auto& sends = p.mixer[static_cast<size_t> (c)].sends;
                auto& delays = dc.sendDelay[static_cast<size_t> (c)];
                delays.assign (sends.size(), 0);
                for (size_t i = 0; i < sends.size(); ++i)
                    if (sends[i].target > 0 && sends[i].target < n && graph.hasEdge (c, sends[i].target))
                        delays[i] = dc.arrival[static_cast<size_t> (sends[i].target)] - ready;
            }
            const auto& effects = p.mixer[static_cast<size_t> (c)].effects;
            auto& scDelays = dc.sidechainDelay[static_cast<size_t> (c)];
            scDelays.assign (effects.size(), 0);
            for (size_t k = 0; k < effects.size(); ++k)
                if (const auto key = activeSidechainKey (c, effects[k]); key > 0)
                {
                    const auto keyReady = dc.arrival[static_cast<size_t> (key)] + own (key);
                    const auto targetAtSlot = dc.arrival[static_cast<size_t> (c)] + upstreamAt (c, k);
                    scDelays[k] = std::max (0, targetAtSlot - keyReady);
                }
        }
        dc.masterLatency = dc.arrival[0] + own (0);
        return dc;
    }

    // Tracks and their channels (ADR-0056) ---------------------------------------------
    bool isUnused (const Project& p, int channel)
    {
        if (channel <= 0 || ! valid (p, channel) || usersOf (p, channel) > 0)
            return false;
        for (size_t c = 0; c < p.mixer.size(); ++c)
        {
            if (static_cast<int> (c) == channel)
                continue;
            const auto& m = p.mixer[c];
            if (c > 0 && m.output == channel && m.directOut == 0)
                return false;
            for (const auto& s : m.sends)
                if (s.target == channel)
                    return false;
            // A sidechain key alone does not keep a channel: with nothing playing through it,
            // it only keys from silence. removeChannel() hands the effect back its own signal.
        }
        return true;
    }

    bool removeChannelIfUnused (Project& p, int channel)
    {
        return isUnused (p, channel) && removeChannel (p, channel);
    }

    int giveTrackChannel (Project& p, Id trackId)
    {
        auto* t = p.findTrack (trackId);
        if (t == nullptr || t->kind != TrackKind::audio || t->mixerChannel != 0
            || static_cast<int> (p.mixer.size()) >= Project::maxMixerChannels)
            return -1;
        MixerChannel m;
        m.name = m.autoName = t->name;
        m.volume = 1.0f;   // unity: the track sounds as it did straight into the master
        p.mixer.push_back (std::move (m));
        t->mixerChannel = static_cast<int> (p.mixer.size()) - 1;
        return t->mixerChannel;
    }

    Id emptyTemplateTrack (const Project& p)
    {
        for (const auto& t : p.tracks)
        {
            if (t.kind != TrackKind::audio || ! t.clips.empty() || ! t.takeGroups.empty() || t.armed
                || t.mixerChannel <= 0 || t.mixerChannel >= static_cast<int> (p.mixer.size()))
                continue;
            const auto& n = t.name;
            const bool templateName = n.size() > 6 && n.compare (0, 6, "Audio ") == 0
                                   && std::all_of (n.begin() + 6, n.end(), [] (char c) { return c >= '0' && c <= '9'; });
            if (! templateName || p.mixer[static_cast<size_t> (t.mixerChannel)].name != n)
                continue;
            if (usersOf (p, t.mixerChannel) == 1)
                return t.id;
        }
        return invalidId;
    }

    int giveEveryTrackAChannel (Project& p)
    {
        int n = 0;
        std::vector<Id> ids;
        for (const auto& t : p.tracks)
            ids.push_back (t.id);
        for (const auto id : ids)
            n += giveTrackChannel (p, id) > 0 ? 1 : 0;
        return n;
    }

    bool renameTrack (Project& p, Id trackId, const std::string& name)
    {
        auto* t = p.findTrack (trackId);
        if (t == nullptr)
            return false;
        t->name = name;
        const auto ch = t->mixerChannel;
        if (ch > 0 && valid (p, ch) && usersOf (p, ch) == 1 && ! name.empty())
            p.mixer[static_cast<size_t> (ch)].name = name;
        return true;
    }

    bool hasDefaultName (const Track& t)
    {
        const auto& n = t.name;
        if (n.empty() || n == "Track")
            return true;
        for (const std::string prefix : { "Audio ", "MIDI ", "Track " })
            if (n.size() > prefix.size() && n.compare (0, prefix.size(), prefix) == 0
                && std::all_of (n.begin() + static_cast<std::ptrdiff_t> (prefix.size()), n.end(), [] (char c) { return c >= '0' && c <= '9'; }))
                return true;
        return false;
    }

    std::string trackNameForFile (const std::string& fileStem)
    {
        auto isSpace = [] (char c) { return c == ' ' || c == '\t'; };
        auto isDigit = [] (char c) { return c >= '0' && c <= '9'; };
        auto trim = [&] (std::string& s)
        {
            while (! s.empty() && isSpace (s.front())) s.erase (s.begin());
            while (! s.empty() && isSpace (s.back())) s.pop_back();
        };

        std::string s = fileStem;
        std::replace (s.begin(), s.end(), '_', ' ');
        trim (s);

        // A leading track number (up to 3 digits) and a separator: "07 Vocals", "7 - Vocals", "07.Vocals".
        size_t i = 0;
        while (i < s.size() && isDigit (s[i]))
            ++i;
        if (i > 0 && i <= 3 && i < s.size() && (isSpace (s[i]) || s[i] == '-' || s[i] == '.'))
        {
            auto rest = s.substr (i);
            while (! rest.empty() && (isSpace (rest.front()) || rest.front() == '-' || rest.front() == '.'))
                rest.erase (rest.begin());
            if (! rest.empty())
                s = rest;
        }

        // A trailing copy number or " copy": "Synth edit(2)", "Bass (3)", "Lead copy".
        for (bool again = true; again;)
        {
            again = false;
            if (s.size() > 2 && s.back() == ')')
            {
                const auto open = s.rfind ('(');
                if (open != std::string::npos && open > 0 && open + 2 < s.size()
                    && std::all_of (s.begin() + static_cast<std::ptrdiff_t> (open + 1), s.end() - 1, isDigit))
                {
                    s.resize (open);
                    trim (s);
                    again = true;
                }
            }
            if (s.size() > 5)
            {
                auto lower = s.substr (s.size() - 5);
                std::transform (lower.begin(), lower.end(), lower.begin(), [] (unsigned char c) { return static_cast<char> (std::tolower (c)); });
                if (lower == " copy")
                {
                    s.resize (s.size() - 5);
                    trim (s);
                    again = true;
                }
            }
        }

        if (s.empty())
            s = fileStem;
        if (s.size() > 60)
        {
            size_t cut = 60;
            while (cut > 0 && (static_cast<unsigned char> (s[cut]) & 0xc0) == 0x80)   // not inside a UTF-8 character
                --cut;
            s.resize (cut);
        }
        return s;
    }

    bool nameTrackAfterFile (Project& p, Id trackId, const std::string& fileStem)
    {
        const auto* t = p.findTrack (trackId);
        if (t == nullptr || ! hasDefaultName (*t))
            return false;
        const auto name = trackNameForFile (fileStem);
        if (name.empty() || name == t->name)
            return false;
        return renameTrack (p, trackId, name);
    }

    namespace
    {
        /** Instruments with steps, notes or controllers in the pattern. */
        void instrumentsIn (const Pattern& pattern, std::vector<Id>& out)
        {
            auto add = [&out] (Id id) { if (std::find (out.begin(), out.end(), id) == out.end()) out.push_back (id); };
            for (const auto& [id, steps] : pattern.steps)
                if (std::any_of (steps.begin(), steps.end(), [] (std::uint8_t v) { return v > 0; }))
                    add (id);
            for (const auto& [id, notes] : pattern.notes)
                if (! notes.empty())
                    add (id);
            for (const auto& [id, lanes] : pattern.controls)
                for (const auto& [lane, points] : lanes)
                    if (! points.empty())
                        add (id);
        }

        std::vector<Id> instrumentsPlayedBy (const Project& p, const Track& t)
        {
            std::vector<Id> ids;
            for (const auto& c : t.clips)
                if (c.kind == ClipKind::pattern)
                    if (const auto* pattern = p.findPattern (c.patternId))
                        instrumentsIn (*pattern, ids);
            return ids;
        }

        /** instrumentsPlayedBy() plus instruments bound to the track's patterns with no notes
            yet (an instrument track's pattern before anything is written in it). */
        std::vector<Id> instrumentsBoundTo (const Project& p, const Track& t)
        {
            auto ids = instrumentsPlayedBy (p, t);
            for (const auto& c : t.clips)
                if (c.kind == ClipKind::pattern)
                    if (const auto* pattern = p.findPattern (c.patternId))
                        for (const auto& [id, notes] : pattern->notes)
                            if (std::find (ids.begin(), ids.end(), id) == ids.end())
                                ids.push_back (id);
            return ids;
        }

        void removeChannelsIfUnused (Project& p, std::vector<int> channels, int& removed)
        {
            // Highest first: removing a channel renumbers the ones above it.
            std::sort (channels.begin(), channels.end(), std::greater<>());
            channels.erase (std::unique (channels.begin(), channels.end()), channels.end());
            for (const auto ch : channels)
                if (removeChannelIfUnused (p, ch))
                    ++removed;
        }
    }

    TrackRemoval removeTrack (Project& p, Id trackId)
    {
        TrackRemoval r;
        const auto* t = p.findTrack (trackId);
        if (t == nullptr)
            return r;

        std::vector<int> channels;
        if (t->mixerChannel > 0)
            channels.push_back (t->mixerChannel);

        // Instruments only this track plays (or is bound to, ADR-0062). One that no track plays
        // at all (still being written in the rack) is not this track's to take.
        auto candidates = instrumentsBoundTo (p, *t);
        // Tracks of the other arrangements (ADR-0072) count too: they share the rack.
        arrangements::forEachTrack (p, [&] (const Track& other)
        {
            if (other.id == trackId)
                return;
            const auto played = instrumentsBoundTo (p, other);
            candidates.erase (std::remove_if (candidates.begin(), candidates.end(),
                                              [&played] (Id id) { return std::find (played.begin(), played.end(), id) != played.end(); }),
                              candidates.end());
        });

        // ... and one with notes in a pattern this track does not place stays too (rack work).
        std::vector<Id> ownPatterns;
        for (const auto& c : t->clips)
            if (c.kind == ClipKind::pattern)
                ownPatterns.push_back (c.patternId);
        for (const auto& pattern : p.patterns)
        {
            if (std::find (ownPatterns.begin(), ownPatterns.end(), pattern.id) != ownPatterns.end())
                continue;
            std::vector<Id> inPattern;
            instrumentsIn (pattern, inPattern);
            candidates.erase (std::remove_if (candidates.begin(), candidates.end(),
                                              [&inPattern] (Id id) { return std::find (inPattern.begin(), inPattern.end(), id) != inPattern.end(); }),
                              candidates.end());
        }

        if (! p.removeTrack (trackId))   // calls changed(); the rest below is one edit with it
            return r;
        r.removed = true;

        for (const auto id : candidates)
            if (const auto* inst = p.findInstrument (id))
            {
                r.instruments.push_back (inst->name);
                if (inst->mixerChannel > 0)
                    channels.push_back (inst->mixerChannel);
                p.removeInstrument (id);
            }
        removeChannelsIfUnused (p, channels, r.channels);
        p.pruneAutomation();
        (void) groups::tidy (p);   // a group left with one track is no group (ADR-0090)
        return r;
    }

    Id addInstrumentTrack (Project& p, Id instrumentId, double atBeat)
    {
        const auto* inst = p.findInstrument (instrumentId);
        if (inst == nullptr)
            return invalidId;
        const auto name = inst->name;
        const auto colour = inst->colour;

        const auto patternId = p.addPattern (name);
        auto* pattern = p.findPattern (patternId);
        pattern->lengthSteps = std::max (1, static_cast<int> (std::lround (p.beatsPerBar() / beatsPerStep)));
        pattern->colour = colour;
        pattern->notes[instrumentId];   // binds the instrument before any note is written

        const auto trackId = p.addTrack (name, TrackKind::midi);
        p.findTrack (trackId)->colour = colour;
        (void) p.addPatternClip (trackId, patternId, atBeat);
        return trackId;
    }

    Id trackInstrument (const Project& p, Id trackId)
    {
        const auto* t = p.findTrack (trackId);
        if (t == nullptr)
            return invalidId;
        const auto bound = instrumentsBoundTo (p, *t);
        return bound.size() == 1 && p.findInstrument (bound.front()) != nullptr ? bound.front() : invalidId;
    }

    bool removeInstrument (Project& p, Id instrumentId)
    {
        const auto* inst = p.findInstrument (instrumentId);
        if (inst == nullptr)
            return false;
        std::vector<int> channels;
        if (inst->mixerChannel > 0)
            channels.push_back (inst->mixerChannel);
        if (inst->drummer)
            for (const auto& pad : inst->drummer->pads)
                if (pad.output > 0 && std::find (channels.begin(), channels.end(), pad.output) == channels.end())
                    channels.push_back (pad.output);
        p.removeInstrument (instrumentId);
        int removed = 0;
        if (! channels.empty())
            removeChannelsIfUnused (p, channels, removed);
        return removed > 0;
    }

    Id addRecordTrack (Project& p)
    {
        int count = 1;
        for (const auto& t : p.tracks)
            count += t.recordTrack ? 1 : 0;
        const auto id = p.addTrack ("Record " + std::to_string (count), TrackKind::audio);
        if (auto* t = p.findTrack (id))
        {
            t->recordTrack = true;
            t->armed = true;
            t->monitor = InputMonitor::armed;
            t->colour = 0xffe5484du;   // the record colour; the user can change it like any track's
        }
        (void) giveTrackChannel (p, id);
        return id;
    }

    Id recordTarget (const Project& p, Id selected)
    {
        if (const auto* s = p.findTrack (selected); s != nullptr && s->recordTrack && s->armed)
            return selected;
        const auto first = [&p] (auto&& wanted)
        {
            const auto it = std::find_if (p.tracks.begin(), p.tracks.end(), wanted);
            return it != p.tracks.end() ? it->id : invalidId;
        };
        for (const auto id : { first ([] (const Track& t) { return t.recordTrack && t.armed; }),
                               first ([] (const Track& t) { return t.recordTrack; }),
                               first ([] (const Track& t) { return t.armed; }) })
            if (id != invalidId)
                return id;
        return p.findTrack (selected) != nullptr ? selected : invalidId;
    }

    Id noteTarget (const Project& p, Id selected, Id instrument, Id audioTarget)
    {
        if (const auto* s = p.findTrack (selected); s != nullptr && s->kind == TrackKind::midi)
        {
            const auto bound = instrumentsBoundTo (p, *s);
            if (bound.empty() || std::find (bound.begin(), bound.end(), instrument) != bound.end())
                return selected;
        }
        for (const auto& t : p.tracks)
            if (t.kind == TrackKind::midi && trackInstrument (p, t.id) == instrument)
                return t.id;
        return audioTarget;
    }
}
