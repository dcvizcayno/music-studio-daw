#pragma once

#include "../SignalChainFile.h"
#include "../Studio.h"
#include "../Theme.h"
#include "../ui/InstrumentIcons.h"

#include <ms/dsp/Effects.h>
#include <ms/model/Arrangements.h>
#include <ms/model/MrInstruments.h>
#include <ms/model/Roles.h>
#include <ms/model/Routing.h>
#include <ms/model/RoutingLayout.h>
#include <ms/model/SignalChains.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

/** What the Lanes mode of the Routing view shows, as plain data. Private to RoutingView: a read-only
    projection of the open song (or of the factory catalog) into rows of cards. Nothing here takes a
    writable Project, so looking at a song can never change it. */
namespace ms::app::lanes
{
    inline constexpr int noChannel = -1;
    inline constexpr int devicePairBase = 1000;   ///< card id of device output pair k = devicePairBase + k

    [[nodiscard]] inline juce::String u8 (const char* s) { return juce::String::fromUTF8 (s); }
    [[nodiscard]] inline juce::String u8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
    [[nodiscard]] inline juce::String arrow() { return u8 (" \xe2\x86\x92 "); }
    [[nodiscard]] inline juce::String dot() { return u8 (" \xc2\xb7 "); }

    [[nodiscard]] inline juce::String twoDigits (int n) { return juce::String (n).paddedLeft ('0', 2); }
    [[nodiscard]] inline juce::String pairName (int pair) { return "Out " + juce::String (pair * 2 - 1) + "/" + juce::String (pair * 2); }

    [[nodiscard]] inline juce::String plural (int n, const char* one, const char* many) { return juce::String (n) + " " + (n == 1 ? one : many); }

    /** Exact zero reads as minus infinity; any level above zero keeps an honest number. */
    [[nodiscard]] inline juce::String levelText (float gain)
    {
        if (gain <= 0.0f || ! std::isfinite (gain))
            return u8 ("\xe2\x88\x92\xe2\x88\x9e dB");
        const float db = juce::Decibels::gainToDecibels (gain, -96.0f);
        if (std::abs (db) < 0.05f)
            return "0.0 dB";
        return (db > 0.0f ? juce::String ("+") : u8 ("\xe2\x88\x92")) + juce::String (std::abs (db), 1) + " dB";
    }

    enum class EdgeKind { output, send, key };

    /** One connection. An output, a send and a detector key between the same two channels stay three edges. */
    struct Edge
    {
        [[nodiscard]] bool operator== (const Edge&) const = default;
        EdgeKind kind = EdgeKind::output;
        int from = 0;
        int to = 0;               ///< a channel, devicePairBase + k, or noChannel for "nowhere"
        int index = 0;            ///< send or effect slot on `from` (sends) or on `to` (keys)
        bool active = true;       ///< false when the engine skips it (a bus kept behind a direct output, a loop)
        float level = 1.0f;
        bool preFader = false, muted = false, inverted = false, automated = false;
    };

    /** One insert slot, in processing order. */
    struct Chip
    {
        [[nodiscard]] bool operator== (const Chip&) const = default;
        juce::String text;        ///< "03 Mr FET"
        bool off = false;
        bool warn = false;        ///< not available, or waiting for its key
    };

    struct Card
    {
        [[nodiscard]] bool operator== (const Card&) const = default;
        int channel = noChannel;
        juce::String number, title, level;
        juce::StringArray lines;          ///< always shown
        juce::String summary;             ///< shown in Compact FX
        std::vector<Chip> chips;          ///< shown when expanded
        juce::String full;                ///< tooltip and accessible text
        bool send = false;                ///< a parallel send, not the main path
        bool inactive = false;
        bool reachesMaster = false;
    };

    struct Row
    {
        [[nodiscard]] bool operator== (const Row&) const = default;
        juce::String id;                  ///< stable while the song is open
        int channel = noChannel;
        juce::String heading;             ///< first row of a group only
        juce::String group;
        bool source = false, muted = false, solo = false;
        juce::String number, title, subtitle;
        juce::String iconId;
        const juce::Colour* colour = &ui::colour::textDim;   ///< a colour token, read when painting so every look applies
        Card inserts;
        std::vector<Card> path;           ///< main destination, then the buses after it
        juce::String pathMore;            ///< buses that did not get a card of their own
        std::vector<Card> sends;
        std::vector<Card> docked;         ///< sends into the shared return card
        std::vector<Chip> sounds;         ///< Routing Library: the catalog entries of a role
        juce::StringArray keywords;       ///< what search reads: never button text
        juce::String accessible;

        [[nodiscard]] bool canExpand() const
        {
            auto has = [] (const Card& c) { return ! c.chips.empty(); };
            return has (inserts) || ! sounds.empty() || std::any_of (path.begin(), path.end(), has)
                || std::any_of (sends.begin(), sends.end(), has);
        }
    };

    struct Projection
    {
        [[nodiscard]] bool operator== (const Projection&) const = default;
        std::vector<Row> rows;            ///< sources first, then every other channel
        std::vector<Edge> edges;
        int channels = 0, sources = 0, inserts = 0, sendCount = 0;
        int dockedReturn = noChannel;
        Card returnCard, master;
        std::vector<Card> hardware;       ///< device pairs in use
        int intoMaster = 0;               ///< channels whose output is the master
        std::vector<juce::String> ids;    ///< row identity per channel
        std::vector<juce::String> names;
    };

    // Colours ------------------------------------------------------------------------------

    [[nodiscard]] inline float luminance (juce::Colour c)
    {
        auto f = [] (float v) { return v <= 0.04045f ? v / 12.92f : std::pow ((v + 0.055f) / 1.055f, 2.4f); };
        return 0.2126f * f (c.getFloatRed()) + 0.7152f * f (c.getFloatGreen()) + 0.0722f * f (c.getFloatBlue());
    }
    [[nodiscard]] inline float contrast (juce::Colour a, juce::Colour b)
    {
        const auto x = luminance (a), y = luminance (b);
        return (std::max (x, y) + 0.05f) / (std::min (x, y) + 0.05f);
    }
    /** `c`, moved toward the look's text colour only as far as it takes to read on `ground`. */
    [[nodiscard]] inline juce::Colour legible (juce::Colour c, juce::Colour ground, float ratio = 4.5f)
    {
        for (int i = 0; i < 10 && contrast (c, ground) < ratio; ++i)
            c = c.interpolatedWith (ui::colour::text, 0.2f);
        return c;
    }

    [[nodiscard]] inline const juce::Colour& familyColourFor (model::RoutingRoleFamily f)
    {
        using R = model::RoutingRoleFamily;
        using F = model::icons::Family;
        switch (f)
        {
            case R::vocals:     return ui::familyColour (F::vocals);
            case R::guitars:    return ui::familyColour (F::guitars);
            case R::bass:       return ui::familyColour (F::bass);
            case R::drums:      return ui::familyColour (F::drums);
            case R::keysSynths: return ui::familyColour (F::keys);
            case R::orchestral: return ui::familyColour (F::strings);
            case R::fxReturns:
            case R::other:      break;
        }
        return ui::colour::textDim;
    }

    // Current song -------------------------------------------------------------------------

    /** What only the running app knows. Both may be empty (then nothing is reported missing). */
    struct Host
    {
        int devicePairs = 1;
        std::function<bool (model::Id)> pluginLoaded;
    };

    [[nodiscard]] inline juce::String channelName (const model::Project& p, int c)
    {
        if (c == 0) return "Master";
        if (c >= devicePairBase) return pairName (c - devicePairBase);
        if (c < 0 || c >= static_cast<int> (p.mixer.size())) return "Missing channel " + juce::String (c);
        const auto n = u8 (p.mixer[static_cast<size_t> (c)].name).trim();
        return n.isNotEmpty() ? n : "Channel " + juce::String (c);
    }

    [[nodiscard]] inline juce::String effectName (const model::Effect& e)
    {
        if (e.isPlugin())
            return juce::File::createFileWithoutCheckingPath (u8 (e.pluginPath)).getFileNameWithoutExtension();
        if (const auto t = dsp::effectTypeFromString (e.type))
            return dsp::displayName (*t);
        return u8 (e.type);
    }

    [[nodiscard]] inline juce::String roleName (const std::string& id)
    {
        if (const auto r = model::roles::fromId (id))
            return model::roles::info (*r).name;
        return u8 (id);
    }

    [[nodiscard]] inline std::set<std::pair<int, int>> automatedSends (const model::Project& p)
    {
        std::set<std::pair<int, int>> out;
        for (const auto& l : p.automation)
            if (l.enabled && ! l.points.empty() && l.target == model::AutomationTarget::sendLevel)
                out.insert ({ l.channel, l.sendTarget });
        for (const auto& c : p.automationClips)
            if (! c.points.empty() && c.target == model::AutomationTarget::sendLevel)
                out.insert ({ c.channel, c.sendTarget });
        return out;
    }

    /** Every connection the song holds, active or not. Channel 0's own device output is not listed. */
    [[nodiscard]] inline std::vector<Edge> edgesOf (const model::Project& p)
    {
        std::vector<Edge> out;
        const auto n = static_cast<int> (p.mixer.size());
        const auto graph = p.mixGraph();
        const std::set<std::pair<int, int>> accepted (graph.edges.begin(), graph.edges.end());
        const auto automated = automatedSends (p);
        for (int c = 1; c < n; ++c)
        {
            const auto& m = p.mixer[static_cast<size_t> (c)];
            Edge bus { .kind = EdgeKind::output, .from = c, .to = m.output };
            bus.active = m.directOut == 0 && (m.output == 0 || accepted.contains ({ c, m.output }));
            if (m.directOut == 0 || m.output != 0)
                out.push_back (bus);
            if (m.directOut != 0)
                out.push_back ({ .kind = EdgeKind::output, .from = c, .to = m.directOut > 0 ? devicePairBase + m.directOut : noChannel });
            for (size_t i = 0; i < m.sends.size(); ++i)
            {
                const auto& s = m.sends[i];
                out.push_back ({ .kind = EdgeKind::send, .from = c, .to = s.target, .index = static_cast<int> (i),
                                 .active = accepted.contains ({ c, s.target }), .level = s.level, .preFader = s.preFader,
                                 .muted = s.muted, .inverted = s.inverted, .automated = automated.contains ({ c, s.target }) });
            }
        }
        for (int c = 0; c < n; ++c)
        {
            const auto& fx = p.mixer[static_cast<size_t> (c)].effects;
            for (size_t i = 0; i < fx.size(); ++i)
                if (fx[i].sidechain >= 0)
                    out.push_back ({ .kind = EdgeKind::key, .from = fx[i].sidechain, .to = c, .index = static_cast<int> (i),
                                     .active = accepted.contains ({ fx[i].sidechain, c }) });
        }
        return out;
    }

    [[nodiscard]] inline juce::String sendText (const Edge& e)
    {
        juce::StringArray t;
        if (! e.active)  t.add ("INACTIVE");
        if (e.muted)     t.add ("MUTED");
        if (e.automated) t.add ("AUTO");
        if (e.preFader)  t.add ("PRE");
        if (e.inverted)  t.add (u8 ("\xc3\x98"));
        t.add (levelText (e.level));
        return t.joinIntoString (" ");
    }

    [[nodiscard]] inline juce::String sendSpoken (const Edge& e)
    {
        juce::String t = e.level <= 0.0f ? juce::String ("minus infinity dB") : levelText (e.level);
        t << (e.preFader ? ", pre-fader" : ", post-fader");
        if (e.muted)     t << ", muted";
        if (e.automated) t << ", automated, stored level shown";
        if (e.inverted)  t << ", polarity inverted";
        if (! e.active)  t << ", inactive";
        return t;
    }

    [[nodiscard]] inline std::vector<Chip> chipsOf (const model::Project& p, int channel, const Host& host)
    {
        std::vector<Chip> out;
        const auto& fx = p.mixer[static_cast<size_t> (channel)].effects;
        for (size_t i = 0; i < fx.size(); ++i)
        {
            const auto& e = fx[i];
            Chip c { twoDigits (static_cast<int> (i) + 1) + " " + effectName (e), e.bypassed, false };
            if (e.isRetiredNative())
                c.text << dot() << "no longer available", c.warn = true;
            else if (e.isPlugin() && host.pluginLoaded && ! host.pluginLoaded (e.id))
                c.text << dot() << "not loaded", c.warn = true;
            if (e.sidechain >= 0)
                c.text << dot() << "key " << twoDigits (e.sidechain);
            else if (! e.keyRole.empty())
                c.text << dot() << "needs a " << roleName (e.keyRole) << " key", c.warn = true;
            out.push_back (std::move (c));
        }
        return out;
    }

    [[nodiscard]] inline juce::String summaryOf (const std::vector<Chip>& chips, bool rackOn, bool channelEq)
    {
        juce::String t = chips.empty() ? juce::String ("No inserts")
                                       : plural (static_cast<int> (chips.size()), "insert", "inserts") + dot()
                                             + juce::String (std::count_if (chips.begin(), chips.end(), [] (const Chip& c) { return c.off; })) + " off";
        if (const auto w = std::count_if (chips.begin(), chips.end(), [] (const Chip& c) { return c.warn; }); w > 0)
            t << dot() << juce::String (w) << " to check";
        if (! rackOn) t << dot() << "all bypassed by the FX switch";
        if (channelEq) t << dot() << "channel EQ";
        return t;
    }

    [[nodiscard]] inline juce::String chipList (const std::vector<Chip>& chips)
    {
        juce::StringArray t;
        for (const auto& c : chips)
            t.add (c.text + (c.off ? " (off)" : ""));
        return t.joinIntoString (arrow());
    }

    /** The one return worth a fixed card: fed by at least three source channels, and by more than any
        other. A tie, or none, docks nothing. Only the topology decides, never a name, number or effect. */
    [[nodiscard]] inline int findSharedReturn (const std::vector<Edge>& edges, const std::vector<bool>& isSource)
    {
        std::map<int, std::set<int>> feeders;
        for (const auto& e : edges)
            if (e.kind == EdgeKind::send && e.to > 0 && e.to < static_cast<int> (isSource.size())
                && isSource[static_cast<size_t> (e.from)] && ! isSource[static_cast<size_t> (e.to)])
                feeders[e.to].insert (e.from);
        int best = noChannel;
        size_t most = 0;
        bool tie = false;
        for (const auto& [to, from] : feeders)
        {
            if (from.size() == most) tie = true;
            if (from.size() > most) { most = from.size(); best = to; tie = false; }
        }
        return most >= 3 && ! tie ? best : noChannel;
    }

    [[nodiscard]] inline Projection projectSong (const model::Project& p, const Host& host)
    {
        Projection out;
        const auto n = static_cast<int> (p.mixer.size());
        out.channels = n;
        if (n == 0)
            return out;
        out.edges = edgesOf (p);

        // Who plays through each channel. Track and instrument ids are kept apart from channel numbers.
        std::vector<juce::StringArray> users (static_cast<size_t> (n));
        std::vector<bool> isSource (static_cast<size_t> (n), false);
        auto use = [&] (int c, const juce::String& what)
        {
            if (c >= 0 && c < n)
            {
                if (c > 0) isSource[static_cast<size_t> (c)] = true;
                users[static_cast<size_t> (c)].addIfNotAlreadyThere (what);
            }
        };
        model::arrangements::forEachTrack (p, [&] (const model::Track& t) { use (t.mixerChannel, "Track " + juce::String (static_cast<juce::int64> (t.id)) + " " + u8 (t.name)); });
        for (const auto& i : p.instruments)
            use (i.mixerChannel, "Instrument " + juce::String (static_cast<juce::int64> (i.id)) + " " + u8 (i.name));
        for (const auto& pad : p.looper.pads)
            if (! pad.audioFile.empty())
                use (pad.mixerChannel, "Looper pad " + u8 (pad.name));

        // Identity: the saved layout key when it is usable, else the position. Never repaired in the song.
        std::map<std::uint64_t, int> keyUse;
        for (const auto& m : p.mixer)
            ++keyUse[m.routingLayout.layoutKey];
        for (int c = 0; c < n; ++c)
        {
            const auto key = p.mixer[static_cast<size_t> (c)].routingLayout.layoutKey;
            out.ids.push_back (c == 0 ? juce::String ("master")
                                      : key != 0 && keyUse[key] == 1 ? "k" + juce::String (static_cast<juce::uint64> (key))
                                                                     : "i" + juce::String (c));
            out.names.push_back (channelName (p, c));
        }

        out.dockedReturn = findSharedReturn (out.edges, isSource);

        std::vector<int> inputs (static_cast<size_t> (n), 0), sendsIn (static_cast<size_t> (n), 0);
        std::vector<const Edge*> mainOut (static_cast<size_t> (n), nullptr), dormant (static_cast<size_t> (n), nullptr);
        std::map<int, int> pairUse;
        for (const auto& e : out.edges)
        {
            if (e.kind == EdgeKind::output)
            {
                const auto from = static_cast<size_t> (e.from);
                const bool overridden = p.mixer[from].directOut != 0 && e.to >= 0 && e.to < devicePairBase;
                (overridden ? dormant : mainOut)[from] = &e;
                if (e.active && e.to > 0 && e.to < n) ++inputs[static_cast<size_t> (e.to)];
                if (e.active && e.to == 0) ++out.intoMaster;
                if (e.to >= devicePairBase) ++pairUse[e.to - devicePairBase];
            }
            else if (e.kind == EdgeKind::send)
            {
                ++out.sendCount;
                if (e.to > 0 && e.to < n) ++sendsIn[static_cast<size_t> (e.to)];
            }
        }

        /** Follows main outputs from `c` to where the sound leaves. The last entry is 0, a device pair or noChannel. */
        auto pathFrom = [&] (int c)
        {
            std::vector<int> path;
            std::set<int> seen { c };
            while (c > 0 && c < n)
            {
                const auto* e = mainOut[static_cast<size_t> (c)];
                c = e == nullptr || ! e->active ? noChannel : e->to;
                path.push_back (c);
                if (! seen.insert (c).second)
                    break;
            }
            return path;
        };
        auto reachesMaster = [&] (int c) { if (c == 0) return true; const auto path = pathFrom (c); return ! path.empty() && path.back() == 0; };
        auto label = [&] (int c) { return c == noChannel ? juce::String ("no output") : c >= devicePairBase ? pairName (c - devicePairBase) : c == 0 ? juce::String ("Master") : twoDigits (c) + " " + channelName (p, c); };

        /** The channel's inserts, its own sends (relays) and its keys, as one card. */
        auto cardFor = [&] (int c, bool relays)
        {
            Card card;
            card.channel = c;
            if (c == noChannel)
            {
                card.title = "No output";
                card.summary = "This channel is set to go nowhere";
                card.full = "No output: this channel is silent except for its sends";
                card.inactive = true;
                return card;
            }
            if (c >= devicePairBase)
            {
                const auto pair = c - devicePairBase;
                const bool there = pair <= host.devicePairs;
                card.number = "HW";
                card.title = pairName (pair);
                card.summary = there ? "Straight to the audio device, past Master" : "This audio device has no such output";
                card.full = card.title + ". " + card.summary;
                card.inactive = ! there;
                return card;
            }
            if (c >= n)
            {
                card.title = channelName (p, c);
                card.inactive = true;
                return card;
            }
            const auto& m = p.mixer[static_cast<size_t> (c)];
            card.number = twoDigits (c);
            card.title = channelName (p, c);
            card.chips = chipsOf (p, c, host);
            card.summary = summaryOf (card.chips, m.effectsOn, m.eq.active());
            card.reachesMaster = reachesMaster (c);
            card.full = card.number + " " + card.title + ". " + card.summary + (card.chips.empty() ? juce::String() : ". " + chipList (card.chips));
            if (! m.effectsOn)
                card.lines.add ("FX switch off: every insert is skipped");
            if (relays)
                for (const auto& e : out.edges)
                    if (e.kind == EdgeKind::send && e.from == c)
                    {
                        const auto line = u8 ("\xe2\x86\xb3 Send to ") + label (e.to) + "  " + sendText (e);
                        card.lines.add (line);
                        card.full << ". Sends on to " << label (e.to) << ", " << sendSpoken (e);
                    }
            return card;
        };

        for (int c = 0; c < n; ++c)
            out.inserts += static_cast<int> (p.mixer[static_cast<size_t> (c)].effects.size());

        // Order: manual visual groups, then role families, then channel number. Then the shared channels.
        struct Place { int section, group, channel; juce::String name; };
        std::vector<Place> places;
        for (int c = 1; c < n; ++c)
        {
            if (c == out.dockedReturn)
                continue;
            if (! isSource[static_cast<size_t> (c)])
            {
                places.push_back ({ 1, 0, c, "Buses and returns" });
                continue;
            }
            const auto& groups = p.routingView.groups;
            const auto& gid = p.mixer[static_cast<size_t> (c)].routingLayout.visualGroupId;
            const auto g = std::find_if (groups.begin(), groups.end(), [&] (const auto& v) { return ! gid.empty() && ! v.isAutoFamily && v.id == gid; });
            if (g != groups.end())
                places.push_back ({ 0, static_cast<int> (g - groups.begin()) - 1000, c, u8 (g->name) });
            else
            {
                const auto family = model::roleFamilyFor (p, c);
                places.push_back ({ 0, static_cast<int> (family), c, model::roleFamilyName (family) });
            }
        }
        std::stable_sort (places.begin(), places.end(), [] (const Place& a, const Place& b)
                          { return std::tie (a.section, a.group, a.channel) < std::tie (b.section, b.group, b.channel); });

        std::map<juce::String, int> groupSize;
        for (const auto& pl : places)
            ++groupSize[juce::String (pl.section) + pl.name];

        for (const auto& pl : places)
        {
            const auto c = pl.channel;
            const auto i = static_cast<size_t> (c);
            const auto& m = p.mixer[i];
            Row r;
            r.id = out.ids[i];
            r.channel = c;
            r.group = pl.name;
            r.source = isSource[i];
            r.muted = m.muted;
            r.solo = m.solo;
            if (out.rows.empty() || out.rows.back().group != pl.name || out.rows.back().source != r.source)
                r.heading = pl.name + dot() + juce::String (groupSize[juce::String (pl.section) + pl.name]);
            r.number = twoDigits (c);
            r.title = channelName (p, c);
            const auto family = model::roleFamilyFor (p, c);
            r.colour = r.source ? &familyColourFor (family) : sendsIn[i] > 0 ? &ui::colour::warning : &ui::colour::textDim;
            const auto icon = model::icons::forChannel (p, c);
            r.iconId = juce::String (std::string (icon.id));

            const auto role = model::roles::channelRole (p, c);
            const auto roleText = role.role == model::roles::Role::none ? juce::String() : juce::String (model::roles::info (role.role).name);
            juce::String kind;
            if (r.source)
                kind = model::chains::sourceOf (p, c) == model::chains::Source::audio ? "Audio channel" : "MIDI channel";
            else if (inputs[i] > 0 && sendsIn[i] > 0) kind = "Bus and return";
            else if (inputs[i] > 0)  kind = "Bus";
            else if (sendsIn[i] > 0) kind = "Return";
            else                     kind = "Nothing plays here";
            r.subtitle = r.source ? (roleText.isNotEmpty() ? roleText : juce::String ("No role yet"))
                                  : inputs[i] + sendsIn[i] == 0 ? juce::String ("No inputs")
                                                                : (inputs[i] > 0 ? plural (inputs[i], "input", "inputs") : juce::String())
                                                                      + (inputs[i] > 0 && sendsIn[i] > 0 ? dot() : juce::String())
                                                                      + (sendsIn[i] > 0 ? plural (sendsIn[i], "send in", "sends in") : juce::String());
            r.subtitle << dot() << (r.source ? kind.upToFirstOccurrenceOf (" ", false, false) : kind);
            if (m.solo)  r.subtitle = "SOLO" + dot() + r.subtitle;
            if (m.muted) r.subtitle = "MUTED" + dot() + r.subtitle;

            r.inserts = cardFor (c, false);

            r.keywords.add (r.number); r.keywords.add (juce::String (c)); r.keywords.add (r.title);
            r.keywords.add (roleText); r.keywords.add (kind); r.keywords.add (pl.name);
            r.keywords.addArray (users[i]);
            for (const auto& e : m.effects)
                r.keywords.add (effectName (e));

            r.accessible = (r.source ? "Lane " : "Shared channel ") + r.number + " " + r.title + ". " + r.subtitle + ". " + r.inserts.summary + ". ";

            const auto path = pathFrom (c);
            if (path.empty())
                r.path.push_back (cardFor (noChannel, false));
            juce::StringArray more;
            for (size_t k = 0; k < path.size(); ++k)
            {
                if (k == 0 || path[k] != 0)
                {
                    if (r.path.size() < 3) r.path.push_back (cardFor (path[k], true));
                    else                   more.add (label (path[k]));
                    if (path[k] >= 0) { r.keywords.add (label (path[k])); r.keywords.add (juce::String (path[k])); }
                }
            }
            if (! more.isEmpty())
                r.pathMore = "then " + more.joinIntoString (arrow());
            if (const auto* d = dormant[i])
                r.path.front().lines.add (label (d->to) + " is assigned but inactive");
            if (const auto* d = mainOut[i]; d != nullptr && ! d->active)
                r.path.front().lines.add ("The output to " + label (d->to) + " would make a loop, so it is skipped");
            {
                juce::StringArray spoken;
                for (const auto c2 : path) spoken.add (label (c2));
                r.accessible << "Output: " << (spoken.isEmpty() ? juce::String ("none") : spoken.joinIntoString (", then ")) << ". ";
            }

            for (const auto& e : out.edges)
            {
                if (e.kind == EdgeKind::send && e.from == c)
                {
                    const bool docked = e.to == out.dockedReturn;
                    auto card = cardFor (e.to, ! docked);
                    card.send = true;
                    card.level = sendText (e);
                    card.inactive = e.muted || ! e.active;
                    card.full = "Send from " + r.number + " " + r.title + " to " + label (e.to) + ": " + sendSpoken (e) + ". " + card.full;
                    r.keywords.add (label (e.to)); r.keywords.add (juce::String (e.to));
                    r.accessible << "Send to " << label (e.to) << ", " << sendSpoken (e) << ". ";
                    (docked ? r.docked : r.sends).push_back (std::move (card));
                }
                else if (e.kind == EdgeKind::key && (e.to == c || e.from == c))
                {
                    const auto& fx = p.mixer[static_cast<size_t> (e.to)].effects[static_cast<size_t> (e.index)];
                    const auto line = e.to == c ? "Key in: " + label (e.from) + arrow() + effectName (fx)
                                                : "Key out: " + effectName (fx) + " on " + label (e.to);
                    r.inserts.lines.add (line + (e.active ? "" : " (inactive)"));
                    r.accessible << line << ". ";
                }
            }
            if (r.source) ++out.sources;
            r.inserts.full = r.accessible + (r.inserts.chips.empty() ? juce::String() : "Inserts in order: " + chipList (r.inserts.chips));
            if (! users[i].isEmpty())
                r.inserts.full << ". Plays: " << users[i].joinIntoString (", ");
            out.rows.push_back (std::move (r));
        }

        out.master = cardFor (0, false);
        out.master.reachesMaster = true;
        for (const auto& e : out.edges)
            if (e.kind == EdgeKind::key && e.to == 0)
                out.master.lines.add ("Key in: " + label (e.from));
        if (out.dockedReturn != noChannel)
        {
            out.returnCard = cardFor (out.dockedReturn, true);
            const auto path = pathFrom (out.dockedReturn);
            if (path.empty() || path.front() != 0)
            {
                juce::StringArray t;
                for (const auto c2 : path) t.add (label (c2));
                out.returnCard.lines.add ("Goes to " + (t.isEmpty() ? juce::String ("no output") : t.joinIntoString (arrow())));
            }
            out.returnCard.full << ". Goes to " << label (path.empty() ? noChannel : path.front());
        }
        for (const auto& [pair, count] : pairUse)
        {
            auto card = cardFor (devicePairBase + pair, false);
            card.level = plural (count, "channel", "channels");
            out.hardware.push_back (std::move (card));
        }
        return out;
    }

    // Routing Library ----------------------------------------------------------------------

    struct LibraryStats { int rows = 0, roles = 0, factoryRoles = 0, previewRoles = 0, sounds = 0, assigned = 0; };

    /** The factory catalog as rows, one per role plus one for the entry that has no role. Built from the
        app's own read-only tables; the three voice roles that do not exist yet are marked as previews. */
    [[nodiscard]] inline std::vector<Row> libraryRows (LibraryStats* stats = nullptr)
    {
        using namespace model;
        const auto& set = signalChains::factory();
        LibraryStats st;
        std::map<roles::Role, std::vector<Chip>> soundsOf;
        std::vector<Chip> unassigned;
        for (const auto& item : instruments::inventory())
        {
            ++st.sounds;
            const auto brand = u8 (item.displayName), name = u8 (item.designation);
            Chip chip { u8 (item.ledgerId) + " " + (brand == "Mr SoundBank" && name.isNotEmpty() ? name : brand), false, false };
            if (const auto role = roles::catalogRoleFor (item.ledgerId); role && *role != roles::Role::none)
            {
                soundsOf[*role].push_back (std::move (chip));
                ++st.assigned;
            }
            else
                unassigned.push_back (std::move (chip));
        }

        auto chips = [] (const std::vector<chains::Step>& steps)
        {
            std::vector<Chip> v;
            for (const auto& s : steps)
            {
                const auto t = dsp::effectTypeFromString (s.effect);
                Chip c { twoDigits (static_cast<int> (v.size()) + 1) + " " + (t ? juce::String (dsp::displayName (*t)) : u8 (s.effect)), s.bypassed, false };
                if (! s.keyRole.empty()) c.text << dot() << "keyed by " << roleName (s.keyRole);
                v.push_back (std::move (c));
            }
            return v;
        };
        auto card = [&] (const juce::String& number, const juce::String& title, std::vector<Chip> fx)
        {
            Card c;
            c.number = number;
            c.title = title;
            c.chips = std::move (fx);
            c.summary = summaryOf (c.chips, true, false);
            c.reachesMaster = true;
            c.full = title + ". " + c.summary + (c.chips.empty() ? juce::String() : ". " + chipList (c.chips));
            return c;
        };
        auto busPath = [&] (Row& r, const std::string& first)
        {
            std::set<std::string> seen;
            for (const auto* b = set.bus (first); b != nullptr && seen.insert (b->id).second; b = b->parent.empty() ? nullptr : set.bus (b->parent))
            {
                if (r.path.size() < 3) r.path.push_back (card ("BUS", u8 (b->name), chips (b->inserts)));
                else                   r.pathMore << (r.pathMore.isEmpty() ? juce::String ("then ") : arrow()) << u8 (b->name);
                r.keywords.add (u8 (b->name));
            }
            if (r.path.empty()) r.path.push_back (card ("00", "Master", {}));
        };
        auto finish = [&] (Row& r, std::vector<Row>& rows)
        {
            for (const auto& c : r.inserts.chips) r.keywords.add (c.text.fromFirstOccurrenceOf (" ", false, false));
            for (const auto& s : r.sounds) r.keywords.add (s.text);
            r.keywords.add (r.title); r.keywords.add (r.group);
            if (rows.empty() || rows.back().group != r.group) r.heading = r.group;
            juce::StringArray to, via;
            for (const auto& c : r.path)  to.add (c.title);
            for (const auto& c : r.sends) via.add (c.title + " " + c.level);
            r.accessible = "Library role " + r.title + ". " + r.subtitle + ". " + r.inserts.summary + ". Path: " + to.joinIntoString (", then ")
                         + ", then Master" + (via.isEmpty() ? juce::String() : ". Sends: " + via.joinIntoString (", ")) + ". Reference only";
            r.inserts.full = r.accessible + ". " + chipList (r.inserts.chips);
            rows.push_back (std::move (r));
        };

        std::vector<Row> rows;
        for (const auto& info : roles::all())
        {
            const auto* chain = set.chainFor (info.id);
            const auto sounds = soundsOf.find (info.role);
            if (chain == nullptr && sounds == soundsOf.end())
                continue;   // an older broad role with no factory chain of its own
            Row r;
            r.id = "role:" + juce::String (info.id);
            r.number = "ROLE";
            r.title = info.name;
            if (sounds != soundsOf.end()) r.sounds = sounds->second;
            r.subtitle = r.sounds.empty() ? juce::String ("Recorded audio") : plural (static_cast<int> (r.sounds.size()), "sound", "sounds");
            const auto icon = icons::forRole (info.role);
            r.iconId = juce::String (std::string (icon.id));
            r.colour = icon.valid() ? &ui::familyColour (icon.family) : &ui::colour::textDim;
            r.inserts = card ({}, r.title, chain != nullptr ? chips (chain->inserts) : std::vector<Chip>());
            r.inserts.lines.add (chain != nullptr && ! chain->name.empty() ? u8 (chain->name) : juce::String ("Role chain"));
            if (chain != nullptr)
            {
                busPath (r, chain->bus);
                r.group = r.path.empty() ? juce::String() : r.path.front().title;
                for (const auto& s : chain->sends)
                {
                    const auto* ret = set.returnSpec (s.returnId);
                    auto c = card ("RTN", ret != nullptr ? u8 (ret->name) : u8 (s.bus), ret != nullptr ? chips (ret->inserts) : std::vector<Chip>());
                    c.send = true;
                    c.level = (s.preFader ? "PRE " : "") + levelText (s.isThrow ? 0.0f : juce::Decibels::decibelsToGain (s.levelDb, -200.0f));
                    if (s.isThrow) c.lines.add ("A throw: silent until you automate it");
                    if (ret != nullptr && ! ret->feedsInto.empty())
                        if (const auto* next = set.returnSpec (ret->feedsInto))
                            c.lines.add (u8 ("\xe2\x86\xb3 Send to ") + u8 (next->name) + "  " + levelText (juce::Decibels::decibelsToGain (ret->feedsIntoDb, -200.0f)));
                    r.keywords.add (c.title);
                    r.sends.push_back (std::move (c));
                }
                ++st.factoryRoles;
            }
            finish (r, rows);
        }

        // The three voice roles of a later stage: described here only, with no role id behind them.
        struct Preview { const char* name; std::array<const char*, 6> fx; };
        static constexpr std::array<Preview, 3> previews { {
            { "Harmonic vocal", { "studioEq", "deEsser", "optoLeveler", "studioEq", "mrSoother", "mrDoubler" } },
            { "Double vocal",   { "studioEq", "deEsser", "fetCompressor", "studioEq", "mrDoubler", "mrSoother" } },
            { "Choir",          { "studioEq", "deEsser", "optoLeveler", "studioEq", "mrGlue", "mrSoother" } } } };
        for (const auto& pv : previews)
        {
            std::vector<chains::Step> steps;
            for (size_t i = 0; i < pv.fx.size(); ++i)
            {
                chains::Step s;
                s.effect = pv.fx[i];
                s.bypassed = i >= 4;
                steps.push_back (std::move (s));
            }
            Row r;
            r.id = "preview:" + juce::String (pv.name);
            r.number = "SOON";
            r.title = pv.name;
            r.subtitle = "Preview only";
            r.group = "Planned voices, not available yet";
            r.colour = &ui::familyColour (icons::Family::vocals);
            r.iconId = juce::String (std::string (icons::forRole (roles::Role::backingVocal).id));
            r.inserts = card ({}, r.title, chips (steps));
            r.inserts.lines.add ("Starting chain to audition later");
            busPath (r, "vocals");
            ++st.previewRoles;
            finish (r, rows);
        }

        if (! unassigned.empty())
        {
            Row r;
            r.id = "unassigned";
            r.number = "NONE";
            r.title = "No role yet";
            r.subtitle = plural (static_cast<int> (unassigned.size()), "sound", "sounds");
            r.group = "Waiting for a role";
            r.colour = &ui::colour::textDim;
            r.sounds = std::move (unassigned);
            r.inserts = card ({}, "Pick a role first", {});
            r.inserts.lines.add ("Its chain depends on what you load");
            r.path.push_back (card ("00", "Master", {}));
            finish (r, rows);
        }
        st.rows = static_cast<int> (rows.size());
        st.roles = st.factoryRoles + st.previewRoles;
        if (stats != nullptr) *stats = st;
        return rows;
    }

    // Search -------------------------------------------------------------------------------

    /** Every word has to match. A word of digits matches a whole number ("8" finds 08, not 1/8 or 18). */
    [[nodiscard]] inline bool matches (const juce::StringArray& keywords, const juce::String& query)
    {
        const auto words = juce::StringArray::fromTokens (query.trim(), " ", "");
        for (const auto& w : words)
        {
            if (w.isEmpty()) continue;
            const bool digits = w.containsOnly ("0123456789");
            const bool hit = std::any_of (keywords.begin(), keywords.end(), [&] (const juce::String& k)
            {
                if (! digits) return k.containsIgnoreCase (w);
                for (const auto& part : juce::StringArray::fromTokens (k, " ", ""))
                    if (part.isNotEmpty() && part.containsOnly ("0123456789") && part.getIntValue() == w.getIntValue())
                        return true;
                return false;
            });
            if (! hit) return false;
        }
        return true;
    }
}
