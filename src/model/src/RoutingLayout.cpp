#include <ms/model/RoutingLayout.h>

#include <ms/model/Project.h>
#include <ms/model/Roles.h>
#include <ms/model/Routing.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace ms::model
{
    namespace
    {
        constexpr float maxCoord = 100000.0f;

        float clampCoord (float v) noexcept
        {
            if (! std::isfinite (v))
                return 0.0f;
            return std::clamp (v, -maxCoord, maxCoord);
        }

        std::string destinationIdForPair (int pairIndex)
        {
            return pairIndex <= 0 ? std::string ("master") : ("pair:" + std::to_string (pairIndex));
        }

        bool rectsOverlap (float x1, float y1, float w1, float h1,
                           float x2, float y2, float w2, float h2, float pad = 12.0f) noexcept
        {
            return (x1 - pad < x2 + w2) && (x1 + w1 + pad > x2)
                && (y1 - pad < y2 + h2) && (y1 + h1 + pad > y2);
        }
    }

    const char* roleFamilyId (RoutingRoleFamily f) noexcept
    {
        switch (f)
        {
            case RoutingRoleFamily::vocals:     return "vocals";
            case RoutingRoleFamily::guitars:    return "guitars";
            case RoutingRoleFamily::bass:       return "bass";
            case RoutingRoleFamily::drums:      return "drums";
            case RoutingRoleFamily::keysSynths: return "keysSynths";
            case RoutingRoleFamily::orchestral: return "orchestral";
            case RoutingRoleFamily::fxReturns:  return "fxReturns";
            case RoutingRoleFamily::other:      return "other";
        }
        return "other";
    }

    const char* roleFamilyName (RoutingRoleFamily f) noexcept
    {
        switch (f)
        {
            case RoutingRoleFamily::vocals:     return "Vocals";
            case RoutingRoleFamily::guitars:    return "Guitars";
            case RoutingRoleFamily::bass:       return "Bass";
            case RoutingRoleFamily::drums:      return "Drums & Percussion";
            case RoutingRoleFamily::keysSynths: return "Keys & Synths";
            case RoutingRoleFamily::orchestral: return "Orchestral";
            case RoutingRoleFamily::fxReturns:  return "FX & Returns";
            case RoutingRoleFamily::other:      return "Other";
        }
        return "Other";
    }

    RoutingRoleFamily roleFamilyFromId (const std::string& id) noexcept
    {
        if (id == "vocals")     return RoutingRoleFamily::vocals;
        if (id == "guitars")    return RoutingRoleFamily::guitars;
        if (id == "bass")       return RoutingRoleFamily::bass;
        if (id == "drums")      return RoutingRoleFamily::drums;
        if (id == "keysSynths") return RoutingRoleFamily::keysSynths;
        if (id == "orchestral") return RoutingRoleFamily::orchestral;
        if (id == "fxReturns")  return RoutingRoleFamily::fxReturns;
        return RoutingRoleFamily::other;
    }

    RoutingRoleFamily roleFamilyFor (const Project& song, int channel) noexcept
    {
        if (channel <= 0 || channel >= static_cast<int> (song.mixer.size()))
            return RoutingRoleFamily::other;

        const auto cr = roles::channelRole (song, channel);
        // Room mics sit with the drums they belong to in songs on the catalog rules (ADR-0215).
        if (cr.role == roles::Role::room && song.roleRules == RoleRules::catalog)
            return RoutingRoleFamily::drums;
        switch (roles::broadRole (cr.role))
        {
            case roles::Role::leadVocal:
            case roles::Role::backingVocal:
                return RoutingRoleFamily::vocals;

            case roles::Role::acousticGuitar:
            case roles::Role::electricGuitar:
            case roles::Role::leadGuitar:
                return RoutingRoleFamily::guitars;

            case roles::Role::bass:
            case roles::Role::sub:
            case roles::Role::synthBass:
                return RoutingRoleFamily::bass;

            case roles::Role::kick:
            case roles::Role::snare:
            case roles::Role::hiHat:
            case roles::Role::openHat:
            case roles::Role::toms:
            case roles::Role::ride:
            case roles::Role::clap:
            case roles::Role::cymbals:
            case roles::Role::percussion:
            case roles::Role::drumBus:
                return RoutingRoleFamily::drums;

            case roles::Role::piano:
            case roles::Role::keys:
            case roles::Role::organ:
            case roles::Role::pad:
            case roles::Role::synthLead:
            case roles::Role::pluck:
                return RoutingRoleFamily::keysSynths;

            case roles::Role::strings:
            case roles::Role::brass:
            case roles::Role::woodwind:
                return RoutingRoleFamily::orchestral;

            case roles::Role::fx:
            case roles::Role::room:
                return RoutingRoleFamily::fxReturns;

            case roles::Role::none:
            default:
                break;
        }

        // Check if channel acts as a shared FX return (receives sends from multiple channels with no tracks).
        int incomingSends = 0;
        for (size_t c = 1; c < song.mixer.size(); ++c)
            for (const auto& s : song.mixer[c].sends)
                if (s.target == channel)
                    ++incomingSends;
        if (incomingSends >= 1)
        {
            const auto& name = song.mixer[static_cast<size_t> (channel)].name;
            std::string lower = name;
            std::transform (lower.begin(), lower.end(), lower.begin(),
                            [] (unsigned char ch) { return static_cast<char> (std::tolower (ch)); });
            if (lower.find ("return") != std::string::npos || lower.find ("reverb") != std::string::npos
                || lower.find ("delay") != std::string::npos || lower.find ("fx") != std::string::npos)
                return RoutingRoleFamily::fxReturns;
        }
        return RoutingRoleFamily::other;
    }

    void ensureRoutingLayoutKeys (Project& song)
    {
        std::set<std::uint64_t> used;
        std::uint64_t nextKey = 1;
        for (const auto& ch : song.mixer)
        {
            if (ch.routingLayout.layoutKey != 0)
            {
                used.insert (ch.routingLayout.layoutKey);
                nextKey = std::max (nextKey, ch.routingLayout.layoutKey + 1);
            }
        }

        for (size_t i = 0; i < song.mixer.size(); ++i)
        {
            auto& ch = song.mixer[i];
            if (ch.routingLayout.layoutKey == 0 || used.count (ch.routingLayout.layoutKey) == 0)
            {
                while (used.count (nextKey) != 0)
                    ++nextKey;
                ch.routingLayout.layoutKey = nextKey++;
                used.insert (ch.routingLayout.layoutKey);
            }
            // Migrate legacy non-negative graphX/graphY once if routingLayout isn't placed yet.
            if (! ch.routingLayout.placed && ch.graphX >= 0.0f && ch.graphY >= 0.0f
                && std::isfinite (ch.graphX) && std::isfinite (ch.graphY))
            {
                ch.routingLayout.placed = true;
                ch.routingLayout.x = clampCoord (ch.graphX);
                ch.routingLayout.y = clampCoord (ch.graphY);
            }
        }
    }

    RoutingDestinationLayout* findDestinationLayout (RoutingViewState& state, int pairIndex) noexcept
    {
        const int normalized = pairIndex <= 0 ? 0 : pairIndex;
        for (auto& d : state.destinations)
            if (d.pairIndex == normalized)
                return &d;
        return nullptr;
    }

    const RoutingDestinationLayout* findDestinationLayout (const RoutingViewState& state, int pairIndex) noexcept
    {
        const int normalized = pairIndex <= 0 ? 0 : pairIndex;
        for (const auto& d : state.destinations)
            if (d.pairIndex == normalized)
                return &d;
        return nullptr;
    }

    RoutingDestinationLayout& ensureDestinationLayout (RoutingViewState& state, int pairIndex)
    {
        const int normalized = pairIndex <= 0 ? 0 : pairIndex;
        if (auto* existing = findDestinationLayout (state, normalized))
            return *existing;
        RoutingDestinationLayout d;
        d.id = destinationIdForPair (normalized);
        d.pairIndex = normalized;
        d.attached = true;
        state.destinations.push_back (std::move (d));
        return state.destinations.back();
    }

    void sanitizeRoutingLayout (Project& song)
    {
        ensureRoutingLayoutKeys (song);

        auto& view = song.routingView;
        if (! std::isfinite (view.zoom) || view.zoom <= 0.0f)
            view.zoom = 1.0f;
        view.zoom = std::clamp (view.zoom, 0.12f, 2.5f);
        view.centerX = clampCoord (view.centerX);
        view.centerY = clampCoord (view.centerY);
        view.rackX = clampCoord (view.rackX);
        view.rackY = clampCoord (view.rackY);

        // Deduplicate & bound destinations (preserve disconnected pair positions!).
        std::set<int> seenPairs;
        std::vector<RoutingDestinationLayout> cleanDest;
        for (auto& d : view.destinations)
        {
            d.pairIndex = d.pairIndex <= 0 ? 0 : std::clamp (d.pairIndex, 2, 32);
            if (! seenPairs.insert (d.pairIndex).second)
                continue;
            d.id = destinationIdForPair (d.pairIndex);
            d.x = clampCoord (d.x);
            d.y = clampCoord (d.y);
            cleanDest.push_back (d);
        }
        view.destinations = std::move (cleanDest);

        // Valid layout keys
        std::set<std::uint64_t> validKeys;
        for (size_t i = 1; i < song.mixer.size(); ++i)
        {
            auto& rl = song.mixer[i].routingLayout;
            rl.x = clampCoord (rl.x);
            rl.y = clampCoord (rl.y);
            validKeys.insert (rl.layoutKey);
        }

        // Deduplicate groups and prune stale memberKeys
        std::set<std::string> seenGroups;
        std::vector<RoutingVisualGroup> cleanGroups;
        for (auto& g : view.groups)
        {
            if (g.id.empty() || ! seenGroups.insert (g.id).second)
                continue;
            g.x = clampCoord (g.x);
            g.y = clampCoord (g.y);
            std::vector<std::uint64_t> members;
            std::set<std::uint64_t> seenMembers;
            for (const auto k : g.memberKeys)
                if (validKeys.count (k) != 0 && seenMembers.insert (k).second)
                    members.push_back (k);
            g.memberKeys = std::move (members);
            if (! g.memberKeys.empty() || ! g.isAutoFamily)
                cleanGroups.push_back (std::move (g));
        }
        view.groups = std::move (cleanGroups);

        // Clear stale channel visualGroupId references
        for (size_t i = 1; i < song.mixer.size(); ++i)
        {
            auto& rl = song.mixer[i].routingLayout;
            if (! rl.visualGroupId.empty() && seenGroups.count (rl.visualGroupId) == 0)
                rl.visualGroupId.clear();
        }
    }

    ArrangeResult arrangeRoutingLayout (Project& song, const ArrangeOptions& opt)
    {
        ArrangeResult res;
        sanitizeRoutingLayout (song);

        const int n = static_cast<int> (song.mixer.size());
        if (n <= 1)
            return res;

        const auto columns = routing::graphColumns (song);
        int maxCol = 0;
        for (int c = 1; c < n; ++c)
            maxCol = std::max (maxCol, columns[static_cast<size_t> (c)]);

        // Collect locked obstacles first
        struct Box { float x, y, w, h; };
        std::vector<Box> obstacles;
        for (int c = 1; c < n; ++c)
        {
            const auto& rl = song.mixer[static_cast<size_t> (c)].routingLayout;
            if (opt.respectLocks && rl.locked && rl.placed)
            {
                obstacles.push_back ({ rl.x, rl.y, opt.nodeWidth, opt.nodeHeight });
                ++res.preservedLocks;
            }
        }

        // Group unlocked channels by graph column, then sort deterministically by role family / bus / channel index.
        std::map<int, std::vector<int>> byCol;
        for (int c = 1; c < n; ++c)
        {
            const auto& rl = song.mixer[static_cast<size_t> (c)].routingLayout;
            if (opt.respectLocks && rl.locked && rl.placed)
                continue;
            byCol[columns[static_cast<size_t> (c)]].push_back (c);
        }

        for (auto& [col, list] : byCol)
        {
            std::stable_sort (list.begin(), list.end(), [&] (int a, int b)
            {
                const auto& ra = song.mixer[static_cast<size_t> (a)];
                const auto& rb = song.mixer[static_cast<size_t> (b)];
                if (opt.groupByRole)
                {
                    if (ra.routingLayout.visualGroupId != rb.routingLayout.visualGroupId)
                        return ra.routingLayout.visualGroupId < rb.routingLayout.visualGroupId;
                    const int fa = static_cast<int> (roleFamilyFor (song, a));
                    const int fb = static_cast<int> (roleFamilyFor (song, b));
                    if (fa != fb)
                        return fa < fb;
                }
                // Prefer proximity to owning bus over arbitrary channel number
                if (ra.output != rb.output)
                    return ra.output < rb.output;
                return a < b;
            });
        }

        // Width-aware horizontal distribution: compute how many rows fit comfortably in viewportHeight.
        const float usableH = std::max (260.0f, opt.viewportHeight - 2.0f * opt.margin);
        const int maxRowsPerBand = std::max (4, static_cast<int> (std::floor (usableH / opt.rowGap)));
        // Reserve spare horizontal width for tall stacks while keeping sources strictly left of buses.
        float cursorX = opt.margin;
        const float groupHeaderPad = opt.groupByRole ? 28.0f : 0.0f;

        for (int col = 0; col <= maxCol; ++col)
        {
            auto it = byCol.find (col);
            if (it == byCol.end() || it->second.empty())
                continue;
            const auto& list = it->second;
            const int count = static_cast<int> (list.size());
            const int subCols = std::max (1, (count + maxRowsPerBand - 1) / maxRowsPerBand);
            const int rowsPerSubCol = (count + subCols - 1) / subCols;
            res.spreadColumns += subCols;

            for (int i = 0; i < count; ++i)
            {
                const int sc = i / rowsPerSubCol;
                const int r = i % rowsPerSubCol;
                const int ch = list[static_cast<size_t> (i)];

                float x = cursorX + static_cast<float> (sc) * (opt.nodeWidth + 44.0f);
                float y = opt.margin + groupHeaderPad + static_cast<float> (r) * opt.rowGap;

                // Resolve collision against locked obstacles deterministically
                int guard = 0;
                while (guard < 64)
                {
                    bool hit = false;
                    for (const auto& ob : obstacles)
                    {
                        if (rectsOverlap (x, y, opt.nodeWidth, opt.nodeHeight, ob.x, ob.y, ob.w, ob.h, 14.0f))
                        {
                            hit = true;
                            res.lockConstrained = true;
                            y = ob.y + ob.h + 18.0f;
                            break;
                        }
                    }
                    if (! hit)
                        break;
                    ++guard;
                }

                auto& m = song.mixer[static_cast<size_t> (ch)];
                m.routingLayout.placed = true;
                m.routingLayout.x = x;
                m.routingLayout.y = y;
                m.routingLayout.manualPin = false;
                // Keep legacy graphX/graphY synced for non-negative coordinates
                m.graphX = x >= 0.0f ? x : -1.0f;
                m.graphY = y >= 0.0f ? y : -1.0f;
                obstacles.push_back ({ x, y, opt.nodeWidth, opt.nodeHeight });
                ++res.arrangedNodes;
            }

            cursorX += static_cast<float> (subCols - 1) * (opt.nodeWidth + 44.0f) + opt.columnGap;
        }

        // Place output rack on the right (preserving locked rack or locked/detached destinations).
        const float rackX = std::max (cursorX, opt.margin + opt.columnGap);
        const float rackY = opt.margin;
        auto& view = song.routingView;
        if (! (opt.respectLocks && view.rackLocked && view.rackPlaced))
        {
            view.rackPlaced = true;
            view.rackX = rackX;
            view.rackY = rackY;
        }

        std::vector<int> allPairs { 0 };
        for (const int p : opt.devicePairs)
            if (p >= 2 && std::find (allPairs.begin(), allPairs.end(), p) == allPairs.end())
                allPairs.push_back (p);

        float destY = view.rackY + 34.0f;
        for (const int pair : allPairs)
        {
            auto& d = ensureDestinationLayout (view, pair);
            if (opt.respectLocks && d.locked && d.placed)
            {
                ++res.preservedLocks;
                continue;
            }
            if (! d.attached && opt.respectLocks && d.placed)
                continue;
            d.attached = true;
            d.placed = true;
            d.x = view.rackX;
            d.y = destY;
            if (pair == 0)
            {
                song.mixer[0].routingLayout.placed = true;
                song.mixer[0].routingLayout.x = d.x;
                song.mixer[0].routingLayout.y = d.y;
                song.mixer[0].graphX = d.x >= 0.0f ? d.x : -1.0f;
                song.mixer[0].graphY = d.y >= 0.0f ? d.y : -1.0f;
            }
            destY += opt.rowGap;
        }

        return res;
    }

    void resetRoutingPositions (Project& song)
    {
        for (auto& ch : song.mixer)
        {
            ch.graphX = -1.0f;
            ch.graphY = -1.0f;
            ch.routingLayout.placed = false;
            ch.routingLayout.x = 0.0f;
            ch.routingLayout.y = 0.0f;
            ch.routingLayout.manualPin = false;
            ch.routingLayout.locked = false;
            // Preserve ch.role, audio bus connections, AND manually named visual groups!
        }
        auto& view = song.routingView;
        view.rackPlaced = false;
        view.rackLocked = false;
        view.rackX = 0.0f;
        view.rackY = 0.0f;
        for (auto& d : view.destinations)
        {
            d.placed = false;
            d.attached = true;
            d.locked = false;
            d.x = 0.0f;
            d.y = 0.0f;
        }
        for (auto& g : view.groups)
        {
            g.collapsed = false;
            g.locked = false;
        }
    }

    void copyRoutingLayoutOnly (const Project& src, Project& dst, bool preserveCamera)
    {
        const auto prevCam = dst.routingView;
        dst.routingView = src.routingView;
        if (preserveCamera)
        {
            dst.routingView.hasSavedCamera = prevCam.hasSavedCamera;
            dst.routingView.zoom = prevCam.zoom;
            dst.routingView.centerX = prevCam.centerX;
            dst.routingView.centerY = prevCam.centerY;
            dst.routingView.matrixScrollX = prevCam.matrixScrollX;
            dst.routingView.matrixScrollY = prevCam.matrixScrollY;
        }

        std::map<std::uint64_t, const MixerChannel*> byKey;
        for (const auto& ch : src.mixer)
            if (ch.routingLayout.layoutKey != 0)
                byKey[ch.routingLayout.layoutKey] = &ch;

        for (size_t i = 0; i < dst.mixer.size(); ++i)
        {
            auto& dch = dst.mixer[i];
            const MixerChannel* sch = nullptr;
            if (dch.routingLayout.layoutKey != 0)
                if (const auto it = byKey.find (dch.routingLayout.layoutKey); it != byKey.end())
                    sch = it->second;
            if (sch == nullptr && i < src.mixer.size())
                sch = &src.mixer[i];
            if (sch != nullptr)
            {
                dch.graphX = sch->graphX;
                dch.graphY = sch->graphY;
                dch.routingLayout = sch->routingLayout;
            }
        }
    }

    bool routingLayoutsEqual (const Project& a, const Project& b) noexcept
    {
        if (a.mixer.size() != b.mixer.size() || ! (a.routingView == b.routingView))
            return false;
        for (size_t i = 0; i < a.mixer.size(); ++i)
        {
            const auto& ma = a.mixer[i];
            const auto& mb = b.mixer[i];
            if (ma.graphX != mb.graphX || ma.graphY != mb.graphY || ! (ma.routingLayout == mb.routingLayout))
                return false;
        }
        return true;
    }

    bool differsOnlyInRoutingLayout (const Project& a, const Project& b)
    {
        if (a.bpm != b.bpm || a.timeSigNumerator != b.timeSigNumerator || a.timeSigDenominator != b.timeSigDenominator
            || a.swing != b.swing || a.panLaw != b.panLaw || a.loopEnabled != b.loopEnabled
            || a.loopStartBeat != b.loopStartBeat || a.loopEndBeat != b.loopEndBeat
            || ! (a.info == b.info) || a.instruments != b.instruments || a.patterns != b.patterns
            || a.tracks != b.tracks || a.automation != b.automation || a.automationClips != b.automationClips
            || a.trackGroups != b.trackGroups || a.vcas != b.vcas || a.mixSnapshots != b.mixSnapshots
            || a.articulationFallbacks != b.articulationFallbacks || a.looper != b.looper
            || a.markers != b.markers || a.tempoPoints != b.tempoPoints || a.video != b.video
            || a.chords != b.chords || a.chordParts != b.chordParts || a.chordLaneShown != b.chordLaneShown
            || a.arrangementName != b.arrangementName || a.otherArrangements != b.otherArrangements
            || a.arrangementIndex != b.arrangementIndex || a.keyChanges != b.keyChanges
            || a.transpose != b.transpose || a.lyrics != b.lyrics || a.lyricsLaneShown != b.lyricsLaneShown
            || a.guideTicks != b.guideTicks || a.launchSync != b.launchSync
            || a.keepPerformance != b.keepPerformance || a.mixer.size() != b.mixer.size())
            return false;

        for (size_t i = 0; i < a.mixer.size(); ++i)
        {
            auto ca = a.mixer[i];
            auto cb = b.mixer[i];
            ca.graphX = cb.graphX = -1.0f;
            ca.graphY = cb.graphY = -1.0f;
            ca.routingLayout = {};
            cb.routingLayout = {};
            if (! (ca == cb))
                return false;
        }
        return true;
    }

    void RoutingReachability::build (const Project& song, const MixGraph& graph)
    {
        numChannels = static_cast<int> (song.mixer.size());
        reachesMatrix.assign (static_cast<size_t> (std::max (0, numChannels) * std::max (0, numChannels)), 0);
        if (numChannels <= 1)
            return;

        std::vector<std::vector<int>> adj (static_cast<size_t> (numChannels));
        for (const auto& [from, to] : graph.edges)
            if (from >= 0 && from < numChannels && to >= 0 && to < numChannels)
                adj[static_cast<size_t> (from)].push_back (to);

        std::vector<int> stack;
        stack.reserve (static_cast<size_t> (numChannels));
        for (int src = 1; src < numChannels; ++src)
        {
            stack.clear();
            stack.push_back (src);
            auto* row = reachesMatrix.data() + static_cast<size_t> (src) * static_cast<size_t> (numChannels);
            while (! stack.empty())
            {
                const int u = stack.back();
                stack.pop_back();
                for (const int v : adj[static_cast<size_t> (u)])
                {
                    if (v > 0 && row[v] == 0)
                    {
                        row[v] = 1;
                        stack.push_back (v);
                    }
                }
            }
        }
    }

    bool RoutingReachability::reaches (int from, int to) const noexcept
    {
        if (from <= 0 || from >= numChannels || to <= 0 || to >= numChannels)
            return false;
        return reachesMatrix[static_cast<size_t> (from) * static_cast<size_t> (numChannels) + static_cast<size_t> (to)] != 0;
    }

    bool RoutingReachability::canSendTo (const Project& song, int from, int to) const noexcept
    {
        if (from <= 0 || from >= numChannels || to <= 0 || to >= numChannels || from == to)
            return false;
        if (from >= static_cast<int> (song.mixer.size()))
            return false;
        const auto& sends = song.mixer[static_cast<size_t> (from)].sends;
        if (sends.size() >= static_cast<size_t> (MixerChannel::maxSends))
            return false;
        for (const auto& s : sends)
            if (s.target == to)
                return false;
        return ! reaches (to, from);
    }
}
