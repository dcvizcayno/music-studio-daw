#include "ms/model/Project.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <array>
#include <cstring>
#include <limits>
#include <numbers>

namespace ms::model
{
    namespace
    {
        constexpr std::array<std::uint32_t, 10> palette {
            0xff7c5cffu,  // violet
            0xff22c3eeu,  // cyan
            0xff3ddc97u,  // mint
            0xfff5a524u,  // amber
            0xffff5a5fu,  // coral
            0xffe879f9u,  // orchid
            0xff60a5fau,  // sky
            0xffa3e635u,  // lime
            0xfffb923cu,  // tangerine
            0xff94a3b8u   // slate
        };

        constexpr std::array<std::pair<InstrumentKind, const char*>, 13> kindNames { {
            { InstrumentKind::kick, "kick" }, { InstrumentKind::snare, "snare" },
            { InstrumentKind::hat, "hat" },   { InstrumentKind::openHat, "openHat" },
            { InstrumentKind::clap, "clap" }, { InstrumentKind::tom, "tom" },
            { InstrumentKind::synth, "synth" }, { InstrumentKind::plugin, "plugin" },
            { InstrumentKind::soundfont, "soundfont" }, { InstrumentKind::sampler, "sampler" },
            { InstrumentKind::plucked, "plucked" }, { InstrumentKind::mrInstrument, "mrInstrument" },
            { InstrumentKind::drummer, "drummer" } } };
    }

    std::uint32_t paletteColour (int index) noexcept
    {
        const auto n = static_cast<int> (palette.size());
        return palette[static_cast<size_t> (((index % n) + n) % n)];
    }

    std::uint32_t noteGroupColour (int group) noexcept
    {
        // Sixteen hues a step apart round the colour wheel, mid lightness so notes read on
        // the dark and the light looks alike. Index 0 is never drawn (instrument colour).
        static constexpr std::array<std::uint32_t, noteGroups> colours {
            0xff8b93a6, 0xff5fb36b, 0xff3fae9e, 0xff3a9fc4, 0xff4f7fd9, 0xff6f6be0, 0xff9a62d6, 0xffc25cbf,
            0xffd85b8f, 0xffdb5f5f, 0xffd9793f, 0xffd69a35, 0xffc9b538, 0xff9ebb3d, 0xff73b84a, 0xffa58d6b };
        return colours[static_cast<size_t> (((group % noteGroups) + noteGroups) % noteGroups)];
    }

    const char* toString (InstrumentKind k) noexcept
    {
        for (const auto& [kind, name] : kindNames)
            if (kind == k)
                return name;
        return "synth";
    }

    std::optional<InstrumentKind> instrumentKindFromString (const std::string& s) noexcept
    {
        for (const auto& [kind, name] : kindNames)
            if (s == name)
                return kind;
        return std::nullopt;
    }

    const char* panLawName (PanLaw law) noexcept
    {
        switch (law)
        {
            case PanLaw::linear0dB:         return "linear0dB";
            case PanLaw::constantPower3dB:  return "constantPower3dB";
            case PanLaw::compensated4_5dB:  return "compensated4_5dB";
            case PanLaw::equalGain6dB:      return "equalGain6dB";
        }
        return "linear0dB";
    }

    PanLaw panLawFromName (const std::string& s) noexcept
    {
        if (s == "constantPower3dB" || s == "-3dB")   return PanLaw::constantPower3dB;
        if (s == "compensated4_5dB" || s == "-4.5dB") return PanLaw::compensated4_5dB;
        if (s == "equalGain6dB" || s == "-6dB")       return PanLaw::equalGain6dB;
        return PanLaw::linear0dB;
    }

    StereoGain panLawGains (PanLaw law, float volume, float pan) noexcept
    {
        pan = std::clamp (pan, -1.0f, 1.0f);
        switch (law)
        {
            case PanLaw::linear0dB:
                return { volume * std::min (1.0f, 1.0f - pan), volume * std::min (1.0f, 1.0f + pan) };
            case PanLaw::constantPower3dB:
            {
                const double theta = (static_cast<double> (pan) + 1.0) * 0.25 * std::numbers::pi;
                return { volume * static_cast<float> (std::cos (theta)), volume * static_cast<float> (std::sin (theta)) };
            }
            case PanLaw::compensated4_5dB:
            {
                const double theta = (static_cast<double> (pan) + 1.0) * 0.25 * std::numbers::pi;
                const double linL = std::max (0.0, (1.0 - static_cast<double> (pan)) * 0.5);
                const double linR = std::max (0.0, (1.0 + static_cast<double> (pan)) * 0.5);
                return { volume * static_cast<float> (std::sqrt (std::max (0.0, std::cos (theta)) * linL)),
                         volume * static_cast<float> (std::sqrt (std::max (0.0, std::sin (theta)) * linR)) };
            }
            case PanLaw::equalGain6dB:
                return { volume * ((1.0f - pan) * 0.5f), volume * ((1.0f + pan) * 0.5f) };
        }
        return { volume, volume };
    }

    bool MixGraph::hasEdge (int from, int to) const noexcept
    {
        return std::find (edges.begin(), edges.end(), std::pair<int, int> { from, to }) != edges.end();
    }

    namespace
    {
        /** All wanted connections, in a fixed order: per channel its output, sends, then sidechain keys. */
        struct WantedEdge { int from, to; bool keyOnly; };

        std::vector<WantedEdge> wantedEdges (const std::vector<MixerChannel>& mixer)
        {
            const auto n = static_cast<int> (mixer.size());
            std::vector<WantedEdge> out;
            for (int c = 1; c < n; ++c)
            {
                const auto& m = mixer[static_cast<size_t> (c)];
                if (m.directOut == 0 && m.output > 0 && m.output < n && m.output != c)
                    out.push_back ({ c, m.output, false });
                for (const auto& s : m.sends)
                    if (s.target > 0 && s.target < n && s.target != c)
                        out.push_back ({ c, s.target, false });
                for (const auto& e : m.effects)
                    if (e.sidechain > 0 && e.sidechain < n && e.sidechain != c)
                        out.push_back ({ e.sidechain, c, true });
            }
            return out;
        }

        bool reaches (const std::vector<std::vector<int>>& adj, int from, int to)
        {
            std::vector<int> stack { from };
            std::vector<bool> seen (adj.size(), false);
            while (! stack.empty())
            {
                const auto c = stack.back();
                stack.pop_back();
                if (c == to)
                    return true;
                if (seen[static_cast<size_t> (c)])
                    continue;
                seen[static_cast<size_t> (c)] = true;
                for (const auto next : adj[static_cast<size_t> (c)])
                    stack.push_back (next);
            }
            return false;
        }
    }

    bool Project::canRoute (int from, int to) const
    {
        const auto n = static_cast<int> (mixer.size());
        if (from <= 0 || from >= n || to <= 0 || to >= n || from == to)
            return false;
        std::vector<std::vector<int>> adj (static_cast<size_t> (n));
        for (const auto& [a, b] : mixGraph().edges)
            adj[static_cast<size_t> (a)].push_back (b);
        return ! reaches (adj, to, from);
    }

    MixGraph Project::mixGraph() const
    {
        const auto n = static_cast<int> (mixer.size());
        MixGraph g;
        std::vector<std::vector<int>> adj (static_cast<size_t> (std::max (n, 1)));
        std::vector<std::vector<int>> audioAdj (adj.size());   // what is heard: outputs and sends, not keys
        for (const auto& w : wantedEdges (mixer))
        {
            if (! w.keyOnly && g.hasEdge (w.from, w.to))
                audioAdj[static_cast<size_t> (w.from)].push_back (w.to);
            if (g.hasEdge (w.from, w.to) || reaches (adj, w.to, w.from))
                continue;
            adj[static_cast<size_t> (w.from)].push_back (w.to);
            if (! w.keyOnly)
                audioAdj[static_cast<size_t> (w.from)].push_back (w.to);
            g.edges.emplace_back (w.from, w.to);
        }

        // Topological order (depth-first, channel number breaks ties so the order is stable).
        std::vector<int> state (static_cast<size_t> (std::max (n, 1)), 0);
        std::vector<int> post;
        auto visit = [&] (auto&& self, int c) -> void
        {
            state[static_cast<size_t> (c)] = 1;
            auto next = adj[static_cast<size_t> (c)];
            std::sort (next.begin(), next.end());
            for (const auto d : next)
                if (state[static_cast<size_t> (d)] == 0)
                    self (self, d);
            state[static_cast<size_t> (c)] = 2;
            post.push_back (c);
        };
        for (int c = n - 1; c >= 1; --c)
            if (state[static_cast<size_t> (c)] == 0)
                visit (visit, c);
        g.order.assign (post.rbegin(), post.rend());

        // Audibility: mute always wins. With any solo, a channel plays if it is soloed, feeds a
        // soloed channel, or is fed by one (so a soloed track's bus and a soloed bus's sources play).
        // Sidechain keys do not count: a key source stays silent but still keys the effect.
        g.audible.assign (static_cast<size_t> (std::max (n, 1)), true);
        bool anySolo = false;
        for (int c = 1; c < n; ++c)
            anySolo = anySolo || mixer[static_cast<size_t> (c)].solo;
        for (int c = 1; c < n; ++c)
        {
            bool keep = ! anySolo || mixer[static_cast<size_t> (c)].solo;
            for (int s = 1; s < n && ! keep; ++s)
                if (mixer[static_cast<size_t> (s)].solo)
                    keep = reaches (audioAdj, c, s) || reaches (audioAdj, s, c);
            g.audible[static_cast<size_t> (c)] = keep && ! mixer[static_cast<size_t> (c)].muted;
        }
        if (n > 0)
            g.audible[0] = ! mixer[0].muted;
        return g;
    }

    Effect* Project::findEffect (Id effectId, int* channel)
    {
        for (size_t c = 0; c < mixer.size(); ++c)
            for (auto& e : mixer[c].effects)
                if (e.id == effectId)
                {
                    if (channel != nullptr)
                        *channel = static_cast<int> (c);
                    return &e;
                }
        for (auto& t : tracks)
            for (auto& clip : t.clips)
                for (auto& e : clip.effects)
                    if (e.id == effectId)
                    {
                        if (channel != nullptr)
                            *channel = t.mixerChannel;
                        return &e;
                    }
        return nullptr;
    }

    bool isRetiredNativeEffectType (std::string_view type) noexcept
    {
        return type == "mrVocalStudio" || type == "mr_vocal_studio" || type == "native:mr_vocal_studio";
    }

    const char* retiredNativeEffectDisplayName (std::string_view type) noexcept
    {
        return isRetiredNativeEffectType (type) ? "Mr. Vocal Studio (legacy built-in, unavailable)" : nullptr;
    }

    Id Project::addEffect (int channel, std::string type, std::string pluginPath)
    {
        if (pluginPath.empty() && isRetiredNativeEffectType (type))
            return invalidId;
        if (channel < 0 || channel >= static_cast<int> (mixer.size()))
            return invalidId;
        auto& m = mixer[static_cast<size_t> (channel)];
        if (static_cast<int> (m.effects.size()) >= MixerChannel::maxEffects)
            return invalidId;
        Effect e;
        e.id = newId();
        e.type = std::move (type);
        e.pluginPath = std::move (pluginPath);
        if (e.type == "mrAutoPitch")
            e.params["followSongKey"] = 1.0f;   // Follow Song Info ON by default for every new Mr Vocal PitchTune instance
        m.effects.push_back (std::move (e));
        changed();
        return m.effects.back().id;
    }

    Id Project::addClipEffect (Id clipId, std::string type, std::string pluginPath)
    {
        if (pluginPath.empty() && isRetiredNativeEffectType (type))
            return invalidId;
        auto* clip = findClip (clipId);
        if (clip == nullptr || clip->kind != ClipKind::audio)
            return invalidId;
        if (static_cast<int> (clip->effects.size()) >= Clip::maxClipEffects)
            return invalidId;
        Effect e;
        e.id = newId();
        e.type = std::move (type);
        e.pluginPath = std::move (pluginPath);
        if (e.type == "mrAutoPitch")
            e.params["followSongKey"] = 1.0f;
        clip->effects.push_back (std::move (e));
        changed();
        return clip->effects.back().id;
    }

    std::vector<std::string> Project::retiredNativeEffectSlots() const
    {
        std::vector<std::string> out;
        for (size_t c = 0; c < mixer.size(); ++c)
        {
            const auto& ch = mixer[c];
            const std::string chName = ch.name.empty() ? (c == 0 ? "Master" : ("Ch " + std::to_string (c))) : ch.name;
            for (size_t i = 0; i < ch.effects.size(); ++i)
            {
                const auto& fx = ch.effects[i];
                if (! fx.isRetiredNative())
                    continue;
                const auto* label = retiredNativeEffectDisplayName (fx.type);
                out.push_back (chName + " slot " + std::to_string (i + 1) + ": "
                               + (label != nullptr ? std::string (label) : fx.type)
                               + (fx.bypassed ? " [saved bypassed]" : ""));
            }
        }
        for (const auto& track : tracks)
        {
            const std::string trName = track.name.empty() ? "Audio track" : track.name;
            for (const auto& clip : track.clips)
            {
                if (clip.kind != ClipKind::audio)
                    continue;
                for (size_t i = 0; i < clip.effects.size(); ++i)
                {
                    const auto& fx = clip.effects[i];
                    if (! fx.isRetiredNative())
                        continue;
                    const auto* label = retiredNativeEffectDisplayName (fx.type);
                    out.push_back (trName + " clip FX slot " + std::to_string (i + 1) + ": "
                                   + (label != nullptr ? std::string (label) : fx.type)
                                   + (fx.bypassed ? " [saved bypassed]" : ""));
                }
            }
        }
        return out;
    }

    bool Project::removeClipEffect (Id clipId, Id effectId)
    {
        auto* clip = findClip (clipId);
        if (clip == nullptr)
            return false;
        const auto prev = clip->effects.size();
        clip->effects.erase (std::remove_if (clip->effects.begin(), clip->effects.end(),
                                             [effectId] (const Effect& e) { return e.id == effectId; }),
                             clip->effects.end());
        if (clip->effects.size() == prev)
            return false;
        changed();
        return true;
    }

    namespace
    {
        struct Fnv
        {
            std::uint64_t h = 1469598103934665603ull;
            void bytes (const void* p, size_t n)
            {
                const auto* b = static_cast<const unsigned char*> (p);
                for (size_t i = 0; i < n; ++i)
                    h = (h ^ b[i]) * 1099511628211ull;
            }
            template <typename T> void value (T v) { bytes (&v, sizeof (v)); }
            void text (const std::string& s) { value (s.size()); bytes (s.data(), s.size()); }
            /** Rounded, so a value that went through a song file (decimal text) hashes the same. */
            void num (double v) { value (static_cast<long long> (std::llround (v * 1.0e6))); }
        };
    }

    std::uint64_t Project::freezeSignature (const Track& track) const
    {
        Fnv f;
        f.num (bpm);
        if (swing > 0.0)   // only when set, so tracks frozen before ADR-0075 stay frozen
            f.num (swing);
        std::vector<Id> instrumentIds;
        for (const auto& clip : track.clips)
        {
            if (clip.kind != ClipKind::pattern)
                continue;
            if (clip.muted)   // only when set, so tracks frozen before ADR-0064 stay frozen
                f.value (0x6d757465);
            f.num (clip.startBeat);
            f.num (clip.lengthBeats);
            f.num (clip.patternOffsetBeats);
            f.value (clip.patternId);
            const auto* pattern = findPattern (clip.patternId);
            if (pattern == nullptr)
                continue;
            f.value (pattern->lengthSteps);
            for (const auto& [id, lane] : pattern->steps)
            {
                f.value (id);
                f.bytes (lane.data(), lane.size());
                instrumentIds.push_back (id);
            }
            for (const auto& [id, notes] : pattern->notes)
            {
                f.value (id);
                for (const auto& n : notes)
                {
                    f.num (n.startBeat);
                    f.num (n.lengthBeats);
                    f.value (n.key);
                    f.num (n.velocity);
                    if (n.muted)
                        f.value (0x6d757465);
                    if (hasNoteExpression (n))   // only when set, so tracks frozen before ADR-0068 stay frozen
                    {
                        f.num (n.pan); f.num (n.release); f.num (n.finePitch); f.num (n.modX); f.num (n.modY);
                        f.value (static_cast<int> (n.group) | (n.slide ? 0x100 : 0) | (n.porta ? 0x200 : 0));
                    }
                }
                instrumentIds.push_back (id);
            }
            for (const auto& [id, lanes] : pattern->controls)
            {
                for (const auto& [controller, points] : lanes)
                {
                    if (points.empty())
                        continue;   // an empty lane plays nothing and is not saved
                    f.value (id);
                    f.value (controller);
                    for (const auto& pt : points)
                    {
                        f.num (pt.beat);
                        f.num (pt.value);
                    }
                }
            }
        }
        std::sort (instrumentIds.begin(), instrumentIds.end());
        instrumentIds.erase (std::unique (instrumentIds.begin(), instrumentIds.end()), instrumentIds.end());
        for (const auto id : instrumentIds)
            for (const auto& inst : instruments)
                if (inst.id == id)
                {
                    f.value (inst.id);
                    f.value (static_cast<int> (inst.kind));
                    if (swing > 0.0 && inst.swingMix != 1.0f)   // NOLINT: exact default
                        f.num (inst.swingMix);
                    f.text (inst.preset);
                    f.text (inst.pluginPath);   // not pluginState: plugins may re-save it differently after a reload
                    if (inst.kind == InstrumentKind::soundfont)   // only here, so older frozen tracks stay frozen
                    {
                        f.value (inst.bank);
                        f.value (inst.program);
                        f.text (inst.soundFont);
                    }
                    if (inst.kind == InstrumentKind::sampler)
                    {
                        const auto& sm = inst.sampler;
                        f.text (sm.file);
                        f.value (sm.rootKey);
                        f.num (sm.pitch);
                        f.num (sm.attack);
                        f.num (sm.decay);
                        f.num (sm.sustain);
                        f.num (sm.release);
                        f.value (sm.oneShot);
                        f.value (sm.reverse);
                        f.value (sm.cutGroup);
                    }
                    if (inst.kind == InstrumentKind::drummer && inst.drummer)
                    {
                        const bool anySolo = std::any_of (inst.drummer->pads.begin(), inst.drummer->pads.end(), [] (const auto& p) { return p.solo; });
                        for (const auto& p : inst.drummer->pads)
                        {
                            f.value (p.note);
                            f.num (p.volume); f.num (p.pan); f.num (p.pitch);
                            f.value (p.muted || (anySolo && ! p.solo));
                            f.value (p.scaleVolume);
                            f.value (p.cut); f.value (p.cutBy); f.value (p.output);
                            f.value (static_cast<int> (p.layerPlay));
                            for (const auto* e : { &p.volumeEnv, &p.panEnv })
                            {
                                f.value (e->on);
                                f.num (e->attack); f.num (e->decay); f.num (e->sustain); f.num (e->release);
                                f.num (e->attackBend); f.num (e->decayBend); f.num (e->releaseBend); f.num (e->amount);
                            }
                            for (const auto& l : p.layers)
                            {
                                f.text (l.file); f.text (l.sound);
                                f.num (l.volume); f.num (l.pan); f.num (l.tune);
                                f.value (l.reverse); f.value (l.lowVelocity); f.value (l.highVelocity);
                            }
                        }
                    }
                    f.num (inst.volume);
                    f.num (inst.pan);
                    f.value (inst.muted);
                    f.value (inst.mixerChannel);
                }
        return f.h;
    }

    bool Project::playsFrozen (const Track& track) const
    {
        return track.frozen && ! track.frozenStems.empty() && track.frozenSignature == freezeSignature (track);
    }

    bool Track::hasPatternClips() const noexcept
    {
        return std::any_of (clips.begin(), clips.end(), [] (const Clip& c) { return c.kind == ClipKind::pattern; });
    }

    Project::Project()
    {
        mixer.push_back ({ "Master", 1.0f, 0.0f, false, false, {}, {}, 0 });
    }

    Instrument* Project::findInstrument (Id id)
    {
        auto it = std::find_if (instruments.begin(), instruments.end(), [id] (const auto& i) { return i.id == id; });
        return it != instruments.end() ? &*it : nullptr;
    }

    const Instrument* Project::findInstrument (Id id) const
    {
        return const_cast<Project*> (this)->findInstrument (id);
    }

    Pattern* Project::findPattern (Id id)
    {
        auto it = std::find_if (patterns.begin(), patterns.end(), [id] (const auto& p) { return p.id == id; });
        return it != patterns.end() ? &*it : nullptr;
    }

    const Pattern* Project::findPattern (Id id) const
    {
        return const_cast<Project*> (this)->findPattern (id);
    }

    Track* Project::findTrack (Id id)
    {
        auto it = std::find_if (tracks.begin(), tracks.end(), [id] (const auto& t) { return t.id == id; });
        return it != tracks.end() ? &*it : nullptr;
    }

    const Track* Project::findTrack (Id id) const
    {
        auto it = std::find_if (tracks.begin(), tracks.end(), [id] (const auto& t) { return t.id == id; });
        return it != tracks.end() ? &*it : nullptr;
    }

    Clip* Project::findClip (Id clipId, Track** owner)
    {
        for (auto& t : tracks)
            for (auto& c : t.clips)
                if (c.id == clipId)
                {
                    if (owner != nullptr)
                        *owner = &t;
                    return &c;
                }
        return nullptr;
    }

    Id Project::addInstrument (std::string name, InstrumentKind kind, std::string pluginPath)
    {
        Instrument inst;
        inst.id = newId();
        inst.name = std::move (name);
        inst.kind = kind;
        inst.pluginPath = std::move (pluginPath);
        inst.colour = paletteColour (static_cast<int> (instruments.size()));
        if (kind == InstrumentKind::drummer)
            inst.drummer = drummer::makeKit ("studio");

        // Give every instrument its own mixer channel while there is room.
        if (static_cast<int> (mixer.size()) < maxMixerChannels)
        {
            mixer.push_back ({ inst.name, 0.8f, 0.0f, false, false, {}, {}, 0 });
            mixer.back().autoName = inst.name;
            inst.mixerChannel = static_cast<int> (mixer.size()) - 1;
        }
        else
        {
            inst.mixerChannel = 0;
        }

        instruments.push_back (inst);
        changed();
        return inst.id;
    }

    void Project::removeInstrument (Id id)
    {
        instruments.erase (std::remove_if (instruments.begin(), instruments.end(), [id] (const auto& i) { return i.id == id; }),
                           instruments.end());
        for (auto& p : patterns)
        {
            p.steps.erase (id);
            p.notes.erase (id);
            p.controls.erase (id);
        }
        changed();
    }

    Id Project::addPattern (std::string name)
    {
        Pattern p;
        p.id = newId();
        p.name = std::move (name);
        p.colour = paletteColour (static_cast<int> (patterns.size()));
        patterns.push_back (std::move (p));
        changed();
        return patterns.back().id;
    }

    std::string TrackInput::name() const
    {
        if (none())
            return "No input";
        if (channels == 1)
            return "In " + std::to_string (first + 1);
        return "In " + std::to_string (first + 1) + "+" + std::to_string (first + 2);
    }

    bool TrackInput::parse (const std::string& text, TrackInput& out)
    {
        std::string t;
        for (const auto c : text)
            if (! std::isspace (static_cast<unsigned char> (c)))
                t += static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
        if (t.rfind ("in", 0) == 0 && t != "none")
            t = t.substr (2);
        if (t == "none" || t == "noinput" || t == "off" || t == "-")
        {
            out = { 0, 0 };
            return true;
        }

        const auto number = [] (const std::string& s, int& v)
        {
            if (s.empty() || s.size() > 3 || ! std::all_of (s.begin(), s.end(), [] (char c) { return c >= '0' && c <= '9'; }))
                return false;
            v = std::stoi (s);
            return v >= 1 && v <= maxInputs;
        };

        int a = 0, b = 0;
        if (const auto plus = t.find_first_of ("+/-&"); plus != std::string::npos)
        {
            if (! number (t.substr (0, plus), a) || ! number (t.substr (plus + 1), b) || b != a + 1 || b > maxInputs)
                return false;
            out = { a - 1, 2 };
            return true;
        }
        if (! number (t, a))
            return false;
        out = { a - 1, 1 };
        return true;
    }

    void ChannelEq::clamp() noexcept
    {
        auto freq = [] (float& f, float fallback) { f = std::isfinite (f) ? std::clamp (f, minFreq, maxFreq) : fallback; };
        auto gain = [] (float& g) { g = std::isfinite (g) ? std::clamp (g, -maxGainDb, maxGainDb) : 0.0f; };
        freq (lowFreq, 100.0f);
        freq (midFreq, 1000.0f);
        freq (highFreq, 8000.0f);
        gain (lowGain);
        gain (midGain);
        gain (highGain);
        midWidth = std::isfinite (midWidth) ? std::clamp (midWidth, minWidth, maxWidth) : 1.0f;
    }

    const char* mixerDockName (MixerDock d) noexcept
    {
        switch (d)
        {
            case MixerDock::left:   return "left";
            case MixerDock::right:  return "right";
            case MixerDock::middle: break;
        }
        return "middle";
    }

    MixerDock mixerDockFromName (const std::string& name) noexcept
    {
        if (name == "left") return MixerDock::left;
        if (name == "right") return MixerDock::right;
        return MixerDock::middle;
    }

    const char* trackKindName (TrackKind k) noexcept
    {
        switch (k)
        {
            case TrackKind::midi:   return "midi";
            case TrackKind::bus:    return "bus";
            case TrackKind::folder: return "folder";
            case TrackKind::audio:  break;
        }
        return "audio";
    }

    TrackKind trackKindFromName (const std::string& name, TrackKind fallback) noexcept
    {
        if (name == "audio") return TrackKind::audio;
        if (name == "midi") return TrackKind::midi;
        if (name == "bus") return TrackKind::bus;
        if (name == "folder") return TrackKind::folder;
        return fallback;
    }

    Id Project::addTrack (std::string name, TrackKind kind)
    {
        Track t;
        t.id = newId();
        t.name = std::move (name);
        t.kind = kind;
        t.colour = kind == TrackKind::folder ? 0xff8a8f98u : paletteColour (static_cast<int> (tracks.size()) + 3);
        t.mixerChannel = 0;
        tracks.push_back (std::move (t));
        changed();
        return tracks.back().id;
    }

    // Automation ----------------------------------------------------------------------
    float automationValueAt (const std::vector<AutomationPoint>& points, double beat) noexcept
    {
        if (points.empty())
            return 0.0f;
        if (beat <= points.front().beat)
            return points.front().value;
        if (beat >= points.back().beat)
            return points.back().value;

        const auto next = std::upper_bound (points.begin(), points.end(), beat,
                                            [] (double b, const AutomationPoint& p) { return b < p.beat; });
        const auto& b = *next;
        const auto& a = *(next - 1);
        const auto span = b.beat - a.beat;
        if (span <= 0.0)
            return b.value;
        const auto t = static_cast<float> ((beat - a.beat) / span);
        return a.value + (b.value - a.value) * shapeCurve (t, a.curve, a.shape);
    }

    float AutomationLane::valueAt (double beat) const noexcept
    {
        if (! followsSong())
            beat = std::clamp (beat, startBeat, startBeat + lengthBeats);
        return automationValueAt (points, beat);
    }

    float bendCurve (float t, float curve) noexcept
    {
        t = std::clamp (t, 0.0f, 1.0f);
        curve = std::clamp (curve, -1.0f, 1.0f);
        if (std::abs (curve) < 1.0e-4f)
            return t;
        // A power curve: exponent 1/8 to 8, symmetrical for opposite bends.
        return std::pow (t, std::pow (8.0f, curve));
    }

    int automationRepeats (AutomationShape shape, float curve) noexcept
    {
        if (shape != AutomationShape::stairs && shape != AutomationShape::smoothStairs
            && shape != AutomationShape::pulse && shape != AutomationShape::wave)
            return 0;
        return std::clamp (static_cast<int> (std::lround (4.0f * std::pow (8.0f, std::clamp (curve, -1.0f, 1.0f)))), 1, 32);
    }

    float shapeCurve (float t, float curve, AutomationShape shape) noexcept
    {
        if (t <= 0.0f)
            return 0.0f;
        if (t >= 1.0f)
            return 1.0f;
        const auto smoothstep = [] (float x) { return x * x * (3.0f - 2.0f * x); };
        constexpr float pi = 3.14159265358979f;
        const auto n = static_cast<float> (automationRepeats (shape, curve));
        switch (shape)
        {
            case AutomationShape::sCurve:
                return t < 0.5f ? 0.5f * bendCurve (2.0f * t, curve) : 1.0f - 0.5f * bendCurve (2.0f - 2.0f * t, curve);
            case AutomationShape::smooth:   return smoothstep (bendCurve (t, curve));
            case AutomationShape::halfSine: return std::sin (0.5f * pi * bendCurve (t, curve));
            case AutomationShape::hold:     return 0.0f;
            case AutomationShape::stairs:   return std::floor (t * (n + 1.0f)) / (n + 1.0f);
            case AutomationShape::smoothStairs:
            {
                const auto step = std::floor (t * n);
                return (step + smoothstep (std::clamp ((t * n - step) * 2.0f - 0.5f, 0.0f, 1.0f))) / n;
            }
            case AutomationShape::pulse:    return static_cast<int> (t * 2.0f * n) % 2 == 0 ? 0.0f : 1.0f;
            case AutomationShape::wave:     return 0.5f - 0.5f * std::cos (pi * (2.0f * n - 1.0f) * t);
            case AutomationShape::curve:    break;
        }
        return bendCurve (t, curve);
    }

    namespace
    {
        constexpr const char* shapeNames[numAutomationShapes] { "curve", "sCurve", "smooth", "halfSine", "hold", "stairs", "smoothStairs", "pulse", "wave" };
    }

    const char* automationShapeName (AutomationShape s) noexcept
    {
        const auto i = static_cast<int> (s);
        return i >= 0 && i < numAutomationShapes ? shapeNames[i] : shapeNames[0];
    }

    AutomationShape automationShapeFromName (const std::string& name) noexcept
    {
        for (int i = 0; i < numAutomationShapes; ++i)
            if (name == shapeNames[i])
                return static_cast<AutomationShape> (i);
        return AutomationShape::curve;
    }

    std::vector<AutomationPoint> automationSlice (const std::vector<AutomationPoint>& points, double from, double to)
    {
        std::vector<AutomationPoint> out;
        if (points.empty() || to < from)
            return out;
        constexpr double tiny = 1.0e-9;
        const auto add = [&out] (AutomationPoint p)
        {
            const bool same = ! out.empty() && p.beat <= out.back().beat + tiny;
            if (same && out.size() > 1 && std::abs (p.value - out.back().value) > 1.0e-6f)
                out.push_back ({ out.back().beat + 1.0e-4, p.value, p.curve, p.shape });   // a jump: two points on one beat
            else if (same)
                out.back() = { out.back().beat, p.value, p.curve, p.shape };
            else
                out.push_back (p);
        };
        add ({ from, automationValueAt (points, from) });
        for (size_t i = 0; i < points.size(); ++i)
        {
            const auto& a = points[i];
            if (a.beat > to + tiny)
                break;
            const bool last = i + 1 >= points.size();
            const auto end = last ? to : points[i + 1].beat;
            if (end <= from + tiny && ! (last && a.beat >= from - tiny))
                continue;
            const auto u = std::max (a.beat, from), v = std::min (end, to);
            const bool whole = a.beat >= from - tiny && end <= to + tiny;
            const bool straight = a.shape == AutomationShape::curve && std::abs (a.curve) < 1.0e-4f;
            if (last || whole || straight)
            {
                if (a.beat >= from - tiny)
                    add ({ std::max (a.beat, from), a.value, whole || straight ? a.curve : 0.0f, last ? AutomationShape::curve : a.shape });
                continue;
            }
            const auto span = end - a.beat;
            const auto n = automationRepeats (a.shape, a.curve);
            const bool jumps = a.shape == AutomationShape::hold || a.shape == AutomationShape::stairs || a.shape == AutomationShape::pulse;
            if (jumps)
            {
                // Flat pieces: one held point where each begins.
                const int pieces = a.shape == AutomationShape::hold ? 1 : a.shape == AutomationShape::stairs ? n + 1 : 2 * n;
                for (int k = 0; k < pieces; ++k)
                {
                    const auto b0 = a.beat + span * k / pieces, b1 = a.beat + span * (k + 1) / pieces;
                    if (b1 > u + tiny && b0 < v - tiny)
                        add ({ std::max (b0, u), automationValueAt (points, 0.5 * (b0 + b1)), 0.0f, AutomationShape::hold });
                }
                continue;
            }
            const int steps = std::clamp (static_cast<int> (std::ceil ((v - u) * 16.0)), 16 * std::max (1, n), 1024);
            for (int k = 0; k < steps; ++k)
            {
                const auto beat = u + (v - u) * k / steps;
                add ({ beat, automationValueAt (points, beat) });
            }
        }
        if (to > out.back().beat + tiny)
            out.push_back ({ to, automationValueAt (points, to) });
        return out;
    }

    void AutomationLane::cover (double fromBeat, double toBeat) noexcept
    {
        if (followsSong())
            return;
        const auto end = std::max (startBeat + lengthBeats, toBeat);
        startBeat = std::max (0.0, std::min (startBeat, fromBeat));
        lengthBeats = end - startBeat;
    }

    LaneSpan laneSpan (const Project& p, const AutomationLane& l)
    {
        if (! l.followsSong())
            return { l.startBeat, l.startBeat + l.lengthBeats };
        const auto bar = std::max (1.0e-6, p.beatsPerBar());
        const bool anyClips = std::any_of (p.tracks.begin(), p.tracks.end(), [] (const Track& t) { return ! t.clips.empty(); });
        auto end = anyClips ? p.contentEndBeat() : 4.0 * bar;   // an empty song: four bars to draw in
        if (! l.points.empty())
            end = std::max (end, l.points.back().beat);
        return { 0.0, std::ceil (end / bar - 1.0e-6) * bar };
    }

    void setLaneSpan (AutomationLane& l, double from, double to)
    {
        l.startBeat = std::max (0.0, from);
        l.lengthBeats = std::max (0.25, to - l.startBeat);
    }

    void moveLane (const Project& p, AutomationLane& l, double toBeat)
    {
        const auto span = laneSpan (p, l);
        toBeat = std::max (0.0, toBeat);
        const auto by = toBeat - span.from;
        l.startBeat = toBeat;
        l.lengthBeats = span.to - span.from;
        // Unheard points that would fall before the song are cut off there.
        if (! l.points.empty() && l.points.front().beat + by < 0.0)
            l.points = automationSlice (l.points, -by, std::max (-by, l.points.back().beat));
        for (auto& pt : l.points)
            pt.beat += by;
    }

    std::vector<AutomationPoint> thinAutomation (const std::vector<AutomationPoint>& in, float tolerance)
    {
        if (in.size() <= 2)
            return in;
        std::vector<AutomationPoint> out { in.front() };
        size_t anchor = 0;
        for (size_t i = 1; i + 1 < in.size(); ++i)
        {
            // Can the line from the anchor to the next point stand in for every point since the anchor?
            const auto& a = in[anchor];
            const auto& b = in[i + 1];
            bool fits = true;
            for (size_t k = anchor + 1; k <= i && fits; ++k)
            {
                const auto span = b.beat - a.beat;
                const auto t = span > 0.0 ? static_cast<float> ((in[k].beat - a.beat) / span) : 0.0f;
                fits = std::abs (a.value + (b.value - a.value) * t - in[k].value) <= tolerance;
            }
            if (! fits)
            {
                out.push_back (in[i]);
                anchor = i;
            }
        }
        out.push_back (in.back());
        return out;
    }

    const char* automationModeName (AutomationMode m) noexcept
    {
        switch (m)
        {
            case AutomationMode::touch: return "touch";
            case AutomationMode::latch: return "latch";
            case AutomationMode::write: return "write";
            case AutomationMode::off:   return "off";
            case AutomationMode::trim:  return "trim";
            case AutomationMode::read:  break;
        }
        return "read";
    }

    AutomationMode automationModeFromName (const std::string& name) noexcept
    {
        if (name == "touch") return AutomationMode::touch;
        if (name == "latch") return AutomationMode::latch;
        if (name == "write") return AutomationMode::write;
        if (name == "off") return AutomationMode::off;
        if (name == "trim") return AutomationMode::trim;
        return AutomationMode::read;
    }

    void AutomationLane::replaceRange (double fromBeat, double toBeat, const std::vector<AutomationPoint>& pass, bool holdAfter)
    {
        if (toBeat < fromBeat)
            std::swap (fromBeat, toBeat);
        fromBeat = std::max (0.0, fromBeat);
        constexpr double nudge = 1.0 / 64.0;   // a 1/64-beat step back to the old curve
        const bool hadPoints = ! points.empty();
        const auto after = toBeat + nudge;
        const auto oldAfter = hadPoints ? valueAt (after) : 0.0f;
        const auto before = fromBeat - nudge;
        const bool pinBefore = hadPoints && before > 0.0 && points.front().beat < fromBeat;
        const auto oldBefore = pinBefore ? valueAt (before) : 0.0f;

        points.erase (std::remove_if (points.begin(), points.end(),
                                      [&] (const AutomationPoint& p) { return p.beat >= fromBeat - 1.0e-9 && p.beat <= toBeat + 1.0e-9; }),
                      points.end());
        if (holdAfter && hadPoints)
        {
            // Keep the old curve from just after the range: drop what the nudge covers, then pin it.
            points.erase (std::remove_if (points.begin(), points.end(),
                                          [&] (const AutomationPoint& p) { return p.beat > toBeat && p.beat < after; }),
                          points.end());
        }
        if (pinBefore)
        {
            points.erase (std::remove_if (points.begin(), points.end(),
                                          [&] (const AutomationPoint& p) { return p.beat > before && p.beat < fromBeat; }),
                          points.end());
            if (points.size() < maxPoints)
                points.push_back ({ before, oldBefore, 0.0f });
        }
        for (const auto& p : pass)
            if (p.beat >= fromBeat - 1.0e-9 && p.beat <= toBeat + 1.0e-9 && points.size() < maxPoints)
                points.push_back ({ std::clamp (p.beat, fromBeat, toBeat), p.value, p.curve, p.shape });
        if (holdAfter && hadPoints && points.size() < maxPoints)
            points.push_back ({ after, oldAfter, 0.0f });
        sortPoints();
    }

    int AutomationLane::setPoint (AutomationPoint p)
    {
        p.beat = std::max (0.0, p.beat);
        auto it = std::lower_bound (points.begin(), points.end(), p.beat,
                                    [] (const AutomationPoint& q, double b) { return q.beat < b; });
        if (it != points.end() && std::abs (it->beat - p.beat) < 1.0e-9)
        {
            it->value = p.value;
            return static_cast<int> (it - points.begin());
        }
        if (points.size() >= maxPoints)
            return -1;
        it = points.insert (it, p);
        return static_cast<int> (it - points.begin());
    }

    void AutomationLane::sortPoints()
    {
        std::stable_sort (points.begin(), points.end(), [] (const AutomationPoint& a, const AutomationPoint& b) { return a.beat < b.beat; });
    }

    float AutomationClip::valueAt (double beat) const noexcept
    {
        return automationValueAt (points, beat);
    }

    AutomationLane AutomationClip::asLane() const
    {
        AutomationLane lane;
        lane.id = id;
        lane.target = target;
        lane.channel = channel;
        lane.effectId = effectId;
        lane.param = param;
        lane.label = label;
        lane.sendTarget = sendTarget;
        lane.points = points;
        return lane;
    }

    bool AutomationClip::drives (const AutomationLane& lane) const noexcept
    {
        return lane.target == target && lane.channel == channel
            && (target != AutomationTarget::effectParam || (lane.effectId == effectId && lane.param == param))
            && (target != AutomationTarget::sendLevel || lane.sendTarget == sendTarget);
    }

    AutomationClip* Project::findAutomationClip (Id id)
    {
        for (auto& a : automationClips)
            if (a.id == id)
                return &a;
        return nullptr;
    }

    const AutomationClip* Project::findAutomationClip (Id id) const
    {
        return const_cast<Project*> (this)->findAutomationClip (id);
    }

    AutomationLane* Project::findLane (Id laneId)
    {
        for (auto& l : automation)
            if (l.id == laneId)
                return &l;
        return nullptr;
    }

    const AutomationLane* Project::findLane (Id laneId) const
    {
        return const_cast<Project*> (this)->findLane (laneId);
    }

    const AutomationLane* Project::findLaneFor (AutomationTarget target, int channel, Id effectId, const std::string& param, int sendTarget) const
    {
        for (const auto& l : automation)
            if (l.target == target && l.channel == channel
                && (target != AutomationTarget::effectParam || (l.effectId == effectId && l.param == param))
                && (target != AutomationTarget::sendLevel || l.sendTarget == sendTarget))
                return &l;
        return nullptr;
    }

    // Markers ---------------------------------------------------------------------------------
    void Project::sortMarkers()
    {
        std::stable_sort (markers.begin(), markers.end(), [] (const Marker& a, const Marker& b) { return a.beat < b.beat; });
    }

    Id Project::addMarker (double beat, std::string name)
    {
        if (markers.size() >= maxMarkers || ! std::isfinite (beat))
            return invalidId;
        Marker m;
        m.id = newId();
        m.beat = std::max (0.0, beat);
        m.name = std::move (name);
        markers.push_back (std::move (m));
        const auto id = markers.back().id;
        sortMarkers();
        return id;
    }

    Marker* Project::findMarker (Id id)
    {
        for (auto& m : markers)
            if (m.id == id)
                return &m;
        return nullptr;
    }

    void Project::removeMarker (Id id)
    {
        markers.erase (std::remove_if (markers.begin(), markers.end(), [id] (const Marker& m) { return m.id == id; }), markers.end());
    }

    void Project::moveMarker (Id id, double beat)
    {
        if (auto* m = findMarker (id); m != nullptr && std::isfinite (beat))
        {
            m->beat = std::max (0.0, beat);
            sortMarkers();
        }
    }

    const Marker* Project::nextMarker (double beat) const
    {
        for (const auto& m : markers)
            if (m.beat > beat + 1.0e-6)
                return &m;
        return nullptr;
    }

    const Marker* Project::previousMarker (double beat) const
    {
        for (auto it = markers.rbegin(); it != markers.rend(); ++it)
            if (it->beat < beat - 1.0e-6)
                return &*it;
        return nullptr;
    }

    Id Project::addAutomationLane (AutomationTarget target, int channel, Id effectId, std::string param, int sendTarget)
    {
        if (channel < 0 || channel >= static_cast<int> (mixer.size()))
            return invalidId;
        if (target == AutomationTarget::effectParam)
        {
            int owner = -1;
            if (findEffect (effectId, &owner) == nullptr || owner != channel || param.empty())
                return invalidId;
        }
        else if (target == AutomationTarget::sendLevel)
        {
            if (channel <= 0 || sendTarget <= 0 || sendTarget >= static_cast<int> (mixer.size()) || sendTarget == channel)
                return invalidId;
            const auto& sends = mixer[static_cast<size_t> (channel)].sends;
            if (std::none_of (sends.begin(), sends.end(), [sendTarget] (const Send& s) { return s.target == sendTarget; }))
                return invalidId;
        }
        if (const auto* existing = findLaneFor (target, channel, effectId, param, sendTarget))
            return existing->id;
        if (automation.size() >= maxAutomationLanes)
            return invalidId;

        AutomationLane lane;
        lane.id = newId();
        lane.target = target;
        lane.channel = channel;
        if (target == AutomationTarget::effectParam)
        {
            lane.effectId = effectId;
            lane.param = std::move (param);
        }
        else if (target == AutomationTarget::sendLevel)
        {
            lane.sendTarget = sendTarget;
        }
        automation.push_back (std::move (lane));
        changed();
        return automation.back().id;
    }

    void Project::removeAutomationLane (Id laneId)
    {
        const auto before = automation.size();
        automation.erase (std::remove_if (automation.begin(), automation.end(), [laneId] (const AutomationLane& l) { return l.id == laneId; }),
                          automation.end());
        if (automation.size() != before)
            changed();
    }

    void Project::pruneAutomation()
    {
        automation.erase (std::remove_if (automation.begin(), automation.end(), [this] (const AutomationLane& l)
        {
            if (l.channel < 0 || l.channel >= static_cast<int> (mixer.size()))
                return true;
            if (l.target == AutomationTarget::sendLevel)
            {
                if (l.channel <= 0 || l.sendTarget <= 0 || l.sendTarget >= static_cast<int> (mixer.size()))
                    return true;
                const auto& sends = mixer[static_cast<size_t> (l.channel)].sends;
                return std::none_of (sends.begin(), sends.end(), [&l] (const Send& s) { return s.target == l.sendTarget; });
            }
            if (l.target != AutomationTarget::effectParam)
                return false;
            int owner = -1;
            return findEffect (l.effectId, &owner) == nullptr || owner != l.channel;
        }), automation.end());
    }

    // Tempo map ----------------------------------------------------------------------------
    namespace tempo
    {
        double at (double baseBpm, const std::vector<TempoPoint>& points, double beat) noexcept
        {
            auto t = std::clamp (baseBpm, 20.0, 999.0);
            for (const auto& pt : points)
            {
                if (pt.beat > beat + 1.0e-9)
                    break;
                t = std::clamp (pt.bpm, 20.0, 999.0);
            }
            return t;
        }

        double secondsAt (double baseBpm, const std::vector<TempoPoint>& points, double beat) noexcept
        {
            auto t = std::clamp (baseBpm, 20.0, 999.0);
            if (beat <= 0.0)
                return beat * 60.0 / t;
            double seconds = 0.0, from = 0.0;
            for (const auto& pt : points)
            {
                if (pt.beat >= beat)
                    break;
                seconds += (pt.beat - from) * 60.0 / t;
                from = pt.beat;
                t = std::clamp (pt.bpm, 20.0, 999.0);
            }
            return seconds + (beat - from) * 60.0 / t;
        }

        double beatAt (double baseBpm, const std::vector<TempoPoint>& points, double seconds) noexcept
        {
            auto t = std::clamp (baseBpm, 20.0, 999.0);
            if (seconds <= 0.0)
                return seconds * t / 60.0;
            double from = 0.0, elapsed = 0.0;
            for (const auto& pt : points)
            {
                const auto segment = (pt.beat - from) * 60.0 / t;
                if (elapsed + segment >= seconds)
                    break;
                elapsed += segment;
                from = pt.beat;
                t = std::clamp (pt.bpm, 20.0, 999.0);
            }
            return from + (seconds - elapsed) * t / 60.0;
        }

        double nextChangeAfter (const std::vector<TempoPoint>& points, double beat) noexcept
        {
            for (const auto& pt : points)
                if (pt.beat > beat + 1.0e-9)
                    return pt.beat;
            return std::numeric_limits<double>::infinity();
        }
    }

    double Project::tempoAt (double beat) const noexcept { return tempo::at (bpm, tempoPoints, beat); }
    double Project::secondsAt (double beat) const noexcept { return tempo::secondsAt (bpm, tempoPoints, beat); }
    double Project::beatAt (double seconds) const noexcept { return tempo::beatAt (bpm, tempoPoints, seconds); }

    bool Project::setTempoPoint (double beat, double newBpm, bool keepAudioTime)
    {
        if (! (beat > 1.0e-6) || ! std::isfinite (beat) || ! std::isfinite (newBpm))
            return false;
        if (keepAudioTime)
        {
            bool ok = false;
            keepAudioSeconds ([&] { ok = setTempoPoint (beat, newBpm, false); });
            return ok;
        }
        newBpm = std::clamp (newBpm, 20.0, 999.0);
        for (auto& pt : tempoPoints)
            if (std::abs (pt.beat - beat) < 1.0e-6)
            {
                pt.bpm = newBpm;
                changed();
                return true;
            }
        if (tempoPoints.size() >= maxTempoPoints)
            return false;
        tempoPoints.push_back ({ beat, newBpm });
        sortTempoPoints();
        changed();
        return true;
    }

    void Project::setTempo (double newBpm)
    {
        if (! std::isfinite (newBpm))
            return;
        newBpm = std::clamp (newBpm, 20.0, 999.0);
        keepAudioSeconds ([&] { bpm = newBpm; });
        changed();
    }

    void Project::keepAudioSeconds (const std::function<void()>& edit)
    {
        struct Timed { Clip* clip; double seconds, fadeIn, fadeOut; };
        std::vector<Timed> timed;
        for (auto& t : tracks)
            for (auto& c : t.clips)
                if (c.kind == ClipKind::audio && ! (c.sourceBpm > 0.0 && ! c.tempoSourceFile.empty()))
                    timed.push_back ({ &c, secondsBetween (c.startBeat, c.endBeat()),
                                       secondsBetween (c.startBeat, c.startBeat + c.fadeInBeats),
                                       secondsBetween (c.endBeat() - c.fadeOutBeats, c.endBeat()) });

        edit();

        for (auto& t : timed)
        {
            auto& c = *t.clip;
            c.lengthBeats = std::max (1.0e-3, beatsForSeconds (c.startBeat, t.seconds));
            c.fadeInBeats = t.fadeIn > 0.0 ? beatsForSeconds (c.startBeat, t.fadeIn) : 0.0;
            c.fadeOutBeats = t.fadeOut > 0.0 ? c.endBeat() - beatAt (secondsAt (c.endBeat()) - t.fadeOut) : 0.0;
            c.clampFades();
        }
    }

    void Project::removeTempoPoint (size_t index, bool keepAudioTime)
    {
        if (keepAudioTime)
        {
            keepAudioSeconds ([&] { removeTempoPoint (index, false); });
            return;
        }
        if (index < tempoPoints.size())
        {
            tempoPoints.erase (tempoPoints.begin() + static_cast<std::ptrdiff_t> (index));
            changed();
        }
    }

    void Project::sortTempoPoints()
    {
        std::stable_sort (tempoPoints.begin(), tempoPoints.end(), [] (const TempoPoint& a, const TempoPoint& b) { return a.beat < b.beat; });
    }

    void enableTempoMatch (Clip& clip, double sourceBpm) noexcept
    {
        if (clip.kind != ClipKind::audio || clip.audioFile.empty())
            return;
        disableTempoMatch (clip);
        if (sourceBpm < 20.0)
            return;
        clip.tempoSourceFile = clip.audioFile;
        clip.sourceBpm = std::min (999.0, sourceBpm);
        clip.fittedBpm = 0.0;   // still playing the source as it is
    }

    void disableTempoMatch (Clip& clip) noexcept
    {
        if (clip.sourceBpm > 0.0 && ! clip.tempoSourceFile.empty())
        {
            if (clip.fittedBpm > 0.0)
                clip.audioOffsetSeconds = clip.audioOffsetSeconds * clip.fittedBpm / clip.sourceBpm;
            clip.audioFile = clip.tempoSourceFile;
        }
        clip.sourceBpm = clip.fittedBpm = 0.0;
        clip.tempoSourceFile.clear();
    }

    float fadeCurve (FadeShape shape, double t) noexcept
    {
        t = std::clamp (t, 0.0, 1.0);
        switch (shape)
        {
            case FadeShape::fast:   return static_cast<float> (1.0 - (1.0 - t) * (1.0 - t));   // rises quickly, then eases
            case FadeShape::slow:   return static_cast<float> (t * t);                         // stays low, then rises
            case FadeShape::sCurve: return static_cast<float> (0.5 - 0.5 * std::cos (t * 3.14159265358979323846));
            case FadeShape::linear: break;
        }
        return static_cast<float> (t);
    }

    float crossfadeCurve (double t) noexcept
    {
        return static_cast<float> (std::sin (std::clamp (t, 0.0, 1.0) * 1.57079632679489661923));
    }

    const char* fadeShapeName (FadeShape shape) noexcept
    {
        switch (shape)
        {
            case FadeShape::fast:   return "fast";
            case FadeShape::slow:   return "slow";
            case FadeShape::sCurve: return "s-curve";
            case FadeShape::linear: break;
        }
        return "linear";
    }

    FadeShape fadeShapeFromName (const std::string& name) noexcept
    {
        if (name == "fast") return FadeShape::fast;
        if (name == "slow") return FadeShape::slow;
        if (name == "s-curve" || name == "scurve") return FadeShape::sCurve;
        return FadeShape::linear;
    }

    void Clip::clampFades() noexcept
    {
        const auto len = std::max (0.0, lengthBeats);
        fadeInBeats = std::clamp (fadeInBeats, 0.0, len);
        fadeOutBeats = std::clamp (fadeOutBeats, 0.0, len - fadeInBeats);
    }

    Id Project::splitClip (Id clipId, double beat)
    {
        Track* owner = nullptr;
        auto* clip = findClip (clipId, &owner);
        constexpr double minPart = 1.0 / 64.0;   // a 256th note at 4/4: no zero-length slivers
        if (clip == nullptr || beat <= clip->startBeat + minPart || beat >= clip->endBeat() - minPart)
            return invalidId;

        auto right = *clip;
        right.id = newId();
        const auto cut = beat - clip->startBeat;
        right.startBeat = beat;
        right.lengthBeats = clip->endBeat() - beat;
        clip->lengthBeats = cut;

        if (clip->kind == ClipKind::audio)
        {
            right.audioOffsetSeconds += secondsBetween (clip->startBeat, beat);
            clip->fadeOutBeats = 0.0;   // fades stay on the outer edges
            right.fadeInBeats = 0.0;
            clip->clampFades();
            right.clampFades();
        }
        else
        {
            const auto* pattern = findPattern (clip->patternId);
            const auto length = pattern != nullptr ? pattern->lengthBeats() : 0.0;
            right.patternOffsetBeats = length > 0.0 ? std::fmod (clip->patternOffsetBeats + cut, length) : clip->patternOffsetBeats + cut;
        }

        owner->clips.push_back (std::move (right));
        changed();
        return owner->clips.back().id;
    }

    int Project::splitTrackAt (Id trackId, double beat)
    {
        auto* track = findTrack (trackId);
        if (track == nullptr)
            return 0;
        std::vector<Id> crossing;
        for (const auto& c : track->clips)
            if (beat > c.startBeat && beat < c.endBeat())
                crossing.push_back (c.id);
        int split = 0;
        for (const auto id : crossing)
            if (splitClip (id, beat) != invalidId)
                ++split;
        return split;
    }

    bool Project::moveTrack (Id trackId, int newIndex)
    {
        const auto from = trackIndex (trackId);
        if (from < 0 || tracks.empty())
            return false;
        const auto to = std::clamp (newIndex, 0, static_cast<int> (tracks.size()) - 1);
        if (to == from)
            return false;

        auto moving = std::move (tracks[static_cast<size_t> (from)]);
        tracks.erase (tracks.begin() + from);
        tracks.insert (tracks.begin() + to, std::move (moving));
        changed();
        return true;
    }

    int Project::trackIndex (Id trackId) const noexcept
    {
        for (size_t i = 0; i < tracks.size(); ++i)
            if (tracks[i].id == trackId)
                return static_cast<int> (i);
        return -1;
    }

    bool Project::anyTrackSoloed() const noexcept
    {
        return std::any_of (tracks.begin(), tracks.end(), [] (const Track& t) { return t.solo; });
    }

    bool Project::isTrackAudible (const Track& t) const noexcept
    {
        bool muted = false, soloed = false;
        int guard = 0;
        for (const auto* at = &t; at != nullptr && guard++ < 64; at = parentFolder (*at))
        {
            muted = muted || at->muted;
            soloed = soloed || at->solo;
        }
        return ! muted && (soloed || ! anyTrackSoloed());
    }

    const Track* Project::parentFolder (const Track& t) const noexcept
    {
        if (t.folder == invalidId || t.folder == t.id)
            return nullptr;
        const auto* f = findTrack (t.folder);
        return f != nullptr && f->kind == TrackKind::folder ? f : nullptr;
    }

    int Project::trackDepth (const Track& t) const noexcept
    {
        int depth = 0;
        for (const auto* f = parentFolder (t); f != nullptr && depth < 64; f = parentFolder (*f))
            ++depth;
        return depth;
    }

    bool Project::isInside (const Track& t, Id folderId) const noexcept
    {
        int guard = 0;
        for (const auto* f = parentFolder (t); f != nullptr && guard++ < 64; f = parentFolder (*f))
            if (f->id == folderId)
                return true;
        return false;
    }

    bool Project::isTrackShown (const Track& t) const noexcept
    {
        int guard = 0;
        for (const auto* f = parentFolder (t); f != nullptr && guard++ < 64; f = parentFolder (*f))
            if (f->collapsed)
                return false;
        return true;
    }

    int Project::blockEnd (int index) const noexcept
    {
        if (index < 0 || index >= static_cast<int> (tracks.size()))
            return index;
        const auto id = tracks[static_cast<size_t> (index)].id;
        auto end = index + 1;
        while (end < static_cast<int> (tracks.size()) && isInside (tracks[static_cast<size_t> (end)], id))
            ++end;
        return end;
    }

    bool Project::moveTrackBlock (Id trackId, int newIndex)
    {
        const auto from = trackIndex (trackId);
        if (from < 0)
            return false;
        const auto end = blockEnd (from);
        std::vector<Track> block (std::make_move_iterator (tracks.begin() + from), std::make_move_iterator (tracks.begin() + end));
        tracks.erase (tracks.begin() + from, tracks.begin() + end);
        const auto to = std::clamp (newIndex, 0, static_cast<int> (tracks.size()));
        tracks.insert (tracks.begin() + to, std::make_move_iterator (block.begin()), std::make_move_iterator (block.end()));
        changed();
        return to != from;
    }

    bool Project::setTrackFolder (Id trackId, Id folderId)
    {
        auto* t = findTrack (trackId);
        if (t == nullptr)
            return false;
        if (folderId != invalidId)
        {
            const auto* f = findTrack (folderId);
            if (f == nullptr || f->kind != TrackKind::folder || folderId == trackId || isInside (*f, trackId))
                return false;
        }
        const auto oldFolder = t->folder;
        if (oldFolder == folderId)
            return false;

        // Keep folders together: the block goes to the end of its new folder's block (or,
        // leaving for root level, just after the block of the folder it left). Both ends are
        // measured before the track changes folder.
        const auto anchor = folderId != invalidId ? folderId : oldFolder;
        const auto from = trackIndex (trackId);
        const auto blockLength = blockEnd (from) - from;
        auto anchorEnd = anchor != invalidId ? blockEnd (trackIndex (anchor)) : -1;
        t->folder = folderId;
        if (anchorEnd >= 0)
        {
            if (anchorEnd > from)
                anchorEnd -= blockLength;   // counted with the moving block taken out
            moveTrackBlock (trackId, anchorEnd);
        }
        changed();
        return true;
    }

    bool Project::removeTrack (Id trackId)
    {
        const auto index = trackIndex (trackId);
        if (index < 0)
            return false;
        const auto parent = tracks[static_cast<size_t> (index)].folder;
        for (auto& t : tracks)
            if (t.folder == trackId)
                t.folder = parent;   // one level up, clips untouched
        tracks.erase (tracks.begin() + index);
        changed();
        return true;
    }

    void Project::updateTrackKind (Track& t) noexcept
    {
        if (! t.holdsClips() || t.clips.empty())
            return;
        const bool anyPattern = std::any_of (t.clips.begin(), t.clips.end(), [] (const Clip& c) { return c.kind == ClipKind::pattern; });
        const bool anyAudio = std::any_of (t.clips.begin(), t.clips.end(), [] (const Clip& c) { return c.kind == ClipKind::audio; });
        if (t.kind == TrackKind::audio && anyPattern && ! anyAudio)
            t.kind = TrackKind::midi;
        else if (t.kind == TrackKind::midi && anyAudio && ! anyPattern)
            t.kind = TrackKind::audio;
    }

    Id Project::addPatternClip (Id trackId, Id patternId, double startBeat)
    {
        auto* track = findTrack (trackId);
        const auto* pattern = findPattern (patternId);
        if (track == nullptr || pattern == nullptr)
            return invalidId;

        Clip c;
        c.id = newId();
        c.kind = ClipKind::pattern;
        c.patternId = patternId;
        c.startBeat = std::max (0.0, startBeat);
        c.lengthBeats = pattern->lengthBeats();
        track->clips.push_back (c);
        updateTrackKind (*track);
        changed();
        return c.id;
    }

    Id Project::addAudioClip (Id trackId, std::string file, double startBeat, double lengthBeats)
    {
        auto* track = findTrack (trackId);
        if (track == nullptr)
            return invalidId;

        Clip c;
        c.id = newId();
        c.kind = ClipKind::audio;
        c.audioFile = std::move (file);
        c.startBeat = std::max (0.0, startBeat);
        c.lengthBeats = std::max (0.25, lengthBeats);
        track->clips.push_back (c);
        updateTrackKind (*track);
        changed();
        return c.id;
    }

    void Project::removeClip (Id clipId)
    {
        for (auto& t : tracks)
            t.clips.erase (std::remove_if (t.clips.begin(), t.clips.end(), [clipId] (const auto& c) { return c.id == clipId; }),
                           t.clips.end());
        changed();
    }

    void Project::toggleStep (Id patternId, Id instrumentId, int step)
    {
        auto* p = findPattern (patternId);
        if (p == nullptr || step < 0 || step >= p->lengthSteps)
            return;

        auto& lane = p->steps[instrumentId];
        lane.resize (static_cast<size_t> (p->lengthSteps), 0);
        auto& v = lane[static_cast<size_t> (step)];
        v = v > 0 ? 0 : 100;
        changed();
    }

    Id Project::addNote (Id patternId, Id instrumentId, Note note)
    {
        auto* p = findPattern (patternId);
        if (p == nullptr)
            return invalidId;
        note.id = newId();
        p->notes[instrumentId].push_back (note);
        changed();
        return note.id;
    }

    void Project::removeNote (Id patternId, Id instrumentId, Id noteId)
    {
        auto* p = findPattern (patternId);
        if (p == nullptr)
            return;
        auto& v = p->notes[instrumentId];
        v.erase (std::remove_if (v.begin(), v.end(), [noteId] (const auto& n) { return n.id == noteId; }), v.end());
        changed();
    }

    double Project::contentEndBeat() const noexcept
    {
        double end = beatsPerBar();
        for (const auto& t : tracks)
            for (const auto& c : t.clips)
                end = std::max (end, c.startBeat + c.lengthBeats);
        return end;
    }

    void Project::changed()
    {
        ++currentRevision;
        // Copy so a listener may remove itself while being called.
        const auto snapshot = listeners;
        for (const auto& [handle, fn] : snapshot)
            if (fn)
                fn();
    }

    int Project::addListener (std::function<void()> callback)
    {
        const auto handle = nextListener++;
        listeners[handle] = std::move (callback);
        return handle;
    }

    void Project::removeListener (int handle)
    {
        listeners.erase (handle);
    }

    Project Project::createDemo()
    {
        Project p;
        p.bpm = 92.0;
        p.loopEnabled = true;
        p.loopStartBeat = 0.0;
        p.loopEndBeat = 32.0;

        const auto kick  = p.addInstrument ("Kick", InstrumentKind::kick);
        const auto snare = p.addInstrument ("Snare", InstrumentKind::snare);
        const auto clap  = p.addInstrument ("Clap", InstrumentKind::clap);
        const auto hat   = p.addInstrument ("Hi-hat", InstrumentKind::hat);
        const auto ohat  = p.addInstrument ("Open hat", InstrumentKind::openHat);
        const auto bass  = p.addInstrument ("Sub bass", InstrumentKind::synth);
        const auto keys  = p.addInstrument ("Keys", InstrumentKind::synth);
        p.findInstrument (bass)->preset = "bass";
        p.findInstrument (keys)->preset = "keys";

        auto setSteps = [&p] (Id pattern, Id inst, std::initializer_list<int> on, std::uint8_t vel = 100)
        {
            auto* pat = p.findPattern (pattern);
            auto& lane = pat->steps[inst];
            lane.assign (static_cast<size_t> (pat->lengthSteps), 0);
            for (auto s : on)
                lane[static_cast<size_t> (s)] = vel;
        };

        auto addNotes = [&p] (Id pattern, Id inst, std::initializer_list<std::tuple<double, double, int>> notes, float vel = 0.75f)
        {
            for (const auto& [start, len, key] : notes)
                p.addNote (pattern, inst, Note { invalidId, start, len, key, vel });
        };

        // Pattern 1: beat
        const auto beat = p.addPattern ("Beat");
        setSteps (beat, kick, { 0, 7, 10 });
        setSteps (beat, snare, { 4, 12 });
        setSteps (beat, clap, { 12 }, 70);
        setSteps (beat, hat, { 0, 2, 4, 6, 8, 10, 11, 12, 14 }, 70);
        setSteps (beat, ohat, { 15 }, 60);

        // Pattern 2: bass line (one bar, A minor)
        const auto bassline = p.addPattern ("Bassline");
        p.findPattern (bassline)->lengthSteps = 16;
        addNotes (bassline, bass, { { 0.0, 0.75, 33 }, { 1.5, 0.5, 33 }, { 2.0, 0.75, 36 }, { 3.0, 0.5, 31 }, { 3.5, 0.5, 31 } }, 0.85f);

        // Pattern 3: chords (two bars: Am7 - Fmaj7)
        const auto chords = p.addPattern ("Chords");
        p.findPattern (chords)->lengthSteps = 32;
        addNotes (chords, keys, { { 0.0, 3.5, 57 }, { 0.0, 3.5, 60 }, { 0.0, 3.5, 64 }, { 0.0, 3.5, 67 },
                                  { 4.0, 3.5, 53 }, { 4.0, 3.5, 57 }, { 4.0, 3.5, 60 }, { 4.0, 3.5, 64 } }, 0.55f);

        const auto drums = p.addTrack ("Drums");
        const auto bassTrack = p.addTrack ("Bass");
        const auto keysTrack = p.addTrack ("Keys");
        const auto vocals = p.addTrack ("Vocals");

        for (int bar = 0; bar < 8; ++bar)
            p.addPatternClip (drums, beat, bar * 4.0);
        for (int bar = 2; bar < 8; ++bar)
            p.addPatternClip (bassTrack, bassline, bar * 4.0);
        for (int bar = 0; bar < 8; bar += 2)
            p.addPatternClip (keysTrack, chords, bar * 4.0);

        // The demo mixer: a little balance so it sounds good out of the box.
        p.mixer[static_cast<size_t> (p.findInstrument (hat)->mixerChannel)].volume = 0.55f;
        p.mixer[static_cast<size_t> (p.findInstrument (ohat)->mixerChannel)].volume = 0.5f;
        p.mixer[static_cast<size_t> (p.findInstrument (clap)->mixerChannel)].volume = 0.6f;
        p.mixer[static_cast<size_t> (p.findInstrument (keys)->mixerChannel)].volume = 0.55f;
        p.mixer[static_cast<size_t> (p.findInstrument (hat)->mixerChannel)].pan = 0.25f;
        p.mixer[static_cast<size_t> (p.findInstrument (keys)->mixerChannel)].pan = -0.15f;
        p.mixer[0].name = "Master";

        // Show the mixer off: a reverb bus fed by sends, the bass ducking under the kick,
        // gentle glue on the drums and a safety limiter on the master.
        const auto ch = [&p] (Id inst) { return p.findInstrument (inst)->mixerChannel; };
        if (static_cast<int> (p.mixer.size()) < maxMixerChannels)
        {
            p.mixer.push_back ({ "Reverb bus", 1.0f, 0.0f, false, false, {}, {}, 0 });
            const auto bus = static_cast<int> (p.mixer.size()) - 1;
            const auto verb = p.addEffect (bus, "reverb");
            p.findEffect (verb)->params = { { "size", 0.7f }, { "mix", 1.0f }, { "lowCut", 250.0f } };
            p.mixer[static_cast<size_t> (ch (keys))].sends.push_back ({ bus, 0.35f, false });
            p.mixer[static_cast<size_t> (ch (snare))].sends.push_back ({ bus, 0.2f, false });
            p.mixer[static_cast<size_t> (ch (clap))].sends.push_back ({ bus, 0.25f, false });
        }
        const auto duck = p.addEffect (ch (bass), "compressor");
        p.findEffect (duck)->params = { { "threshold", -30.0f }, { "ratio", 6.0f }, { "attack", 2.0f }, { "release", 140.0f } };
        p.findEffect (duck)->sidechain = ch (kick);
        const auto eq = p.addEffect (ch (keys), "eq");
        p.findEffect (eq)->params = { { "lowCut", 180.0f }, { "highGain", 2.0f } };
        // Automation: the keys open up over the first four bars (a high-cut sweep).
        if (const auto sweep = p.addAutomationLane (AutomationTarget::effectParam, ch (keys), eq, "highCut"); sweep != invalidId)
        {
            auto* lane = p.findLane (sweep);
            lane->setPoint ({ 0.0, 1200.0f });
            lane->setPoint ({ 4.0 * p.beatsPerBar(), 18000.0f });
        }
        const auto glue = p.addEffect (0, "compressor");
        p.findEffect (glue)->params = { { "threshold", -12.0f }, { "ratio", 2.0f }, { "attack", 20.0f }, { "release", 200.0f }, { "knee", 8.0f } };
        const auto limiter = p.addEffect (0, "limiter");
        p.findEffect (limiter)->params = { { "ceiling", -1.0f } };

        p.addMarker (0.0, "Intro");
        p.addMarker (4.0 * p.beatsPerBar(), "Verse");

        // The vocal track gets its own strip, ready to record (ADR-0056), after the demo's other channels.
        if (static_cast<int> (p.mixer.size()) < maxMixerChannels)
        {
            p.mixer.push_back ({ "Vocals", 1.0f, 0.0f, false, false, {}, {}, 0 });   // its own strip, ready to record (ADR-0056)
            p.findTrack (vocals)->mixerChannel = static_cast<int> (p.mixer.size()) - 1;
        }
        return p;
    }

    Id Project::addVca (std::string name, std::vector<int> channels)
    {
        if (vcas.size() >= maxVcas)
            return invalidId;
        Vca v;
        v.id = newId();
        v.name = name.empty() ? "VCA " + std::to_string (vcas.size() + 1) : std::move (name);
        const auto maxCh = static_cast<int> (mixer.size());
        for (const auto ch : channels)
            if (ch > 0 && ch < maxCh && std::find (v.channels.begin(), v.channels.end(), ch) == v.channels.end())
                v.channels.push_back (ch);
        vcas.push_back (std::move (v));
        changed();
        return vcas.back().id;
    }

    Vca* Project::findVca (Id id)
    {
        for (auto& v : vcas)
            if (v.id == id)
                return &v;
        return nullptr;
    }

    const Vca* Project::findVca (Id id) const
    {
        for (const auto& v : vcas)
            if (v.id == id)
                return &v;
        return nullptr;
    }

    bool Project::removeVca (Id id)
    {
        const auto it = std::find_if (vcas.begin(), vcas.end(), [id] (const Vca& v) { return v.id == id; });
        if (it == vcas.end())
            return false;
        vcas.erase (it);
        changed();
        return true;
    }

    bool Project::vcaMutesChannel (int channel) const noexcept
    {
        if (channel <= 0)
            return false;
        for (const auto& v : vcas)
            if (v.muted && std::find (v.channels.begin(), v.channels.end(), channel) != v.channels.end())
                return true;
        return false;
    }

    float Project::vcaGainForChannel (int channel) const noexcept
    {
        if (channel <= 0)
            return 1.0f;
        float g = 1.0f;
        for (const auto& v : vcas)
            if (std::find (v.channels.begin(), v.channels.end(), channel) != v.channels.end())
            {
                if (v.muted)
                    return 0.0f;
                g *= std::clamp (v.gain, 0.0f, Vca::maxGain);
            }
        return g;
    }

    // Mix Snapshots (BL-3, ADR-0183) ----------------------------------------------------------
    MixSnapshot* Project::findMixSnapshot (Id id)
    {
        for (auto& s : mixSnapshots)
            if (s.id == id)
                return &s;
        return nullptr;
    }

    const MixSnapshot* Project::findMixSnapshot (Id id) const
    {
        for (const auto& s : mixSnapshots)
            if (s.id == id)
                return &s;
        return nullptr;
    }

    Id captureMixSnapshot (Project& project, const std::string& name)
    {
        if (project.mixSnapshots.size() >= Project::maxMixSnapshots)
            return invalidId;

        MixSnapshot snap;
        snap.id = project.newId();
        snap.name = name.empty() ? ("Snapshot " + std::to_string (project.mixSnapshots.size() + 1)) : name;
        snap.channels.reserve (project.mixer.size());

        for (size_t c = 0; c < project.mixer.size(); ++c)
        {
            const auto& mc = project.mixer[c];
            MixSnapshotChannel sc;
            sc.channel = static_cast<int> (c);
            sc.volume = std::clamp (mc.volume, 0.0f, 1.25f);
            sc.pan = std::clamp (mc.pan, -1.0f, 1.0f);
            sc.muted = mc.muted;
            sc.solo = mc.solo;
            sc.mono = mc.mono;
            sc.effectsOn = mc.effectsOn;
            sc.eq = mc.eq;
            sc.eq.clamp();
            sc.invertPolarity = mc.invertPolarity;
            sc.separation = std::clamp (mc.separation, -1.0f, 1.0f);
            sc.swapSides = mc.swapSides;
            sc.delayMs = std::clamp (mc.delayMs, 0.0f, MixerChannel::maxDelayMs);

            sc.sends.reserve (mc.sends.size());
            for (const auto& sd : mc.sends)
                sc.sends.push_back ({ sd.target, std::clamp (sd.level, 0.0f, Send::maxLevel), sd.preFader, sd.muted, sd.inverted });

            sc.effectBypassed.reserve (mc.effects.size());
            for (const auto& fx : mc.effects)
                sc.effectBypassed.push_back (fx.bypassed);

            snap.channels.push_back (std::move (sc));
        }

        const auto id = snap.id;
        project.mixSnapshots.push_back (std::move (snap));
        project.changed();
        return id;
    }

    bool applyMixSnapshot (Project& project, Id snapshotId)
    {
        const auto* snap = project.findMixSnapshot (snapshotId);
        if (snap == nullptr)
            return false;

        // Copy channel records so mutation cannot alias snapshot storage.
        const auto channels = snap->channels;
        for (const auto& sc : channels)
        {
            if (sc.channel < 0 || sc.channel >= static_cast<int> (project.mixer.size()))
                continue;
            auto& mc = project.mixer[static_cast<size_t> (sc.channel)];
            mc.volume = std::clamp (sc.volume, 0.0f, 1.25f);
            mc.pan = std::clamp (sc.pan, -1.0f, 1.0f);
            mc.muted = sc.muted;
            mc.solo = sc.solo;
            mc.mono = sc.mono;
            mc.effectsOn = sc.effectsOn;
            mc.eq = sc.eq;
            mc.eq.clamp();
            mc.invertPolarity = sc.invertPolarity;
            mc.separation = std::clamp (sc.separation, -1.0f, 1.0f);
            mc.swapSides = sc.swapSides;
            mc.delayMs = std::clamp (sc.delayMs, 0.0f, MixerChannel::maxDelayMs);

            for (auto& sd : mc.sends)
                for (const auto& ss : sc.sends)
                    if (ss.target == sd.target)
                    {
                        sd.level = std::clamp (ss.level, 0.0f, Send::maxLevel);
                        sd.preFader = ss.preFader;
                        sd.muted = ss.muted;
                        sd.inverted = ss.inverted;
                        break;
                    }

            const auto fxCount = std::min (mc.effects.size(), sc.effectBypassed.size());
            for (size_t i = 0; i < fxCount; ++i)
                mc.effects[i].bypassed = sc.effectBypassed[i];
        }

        project.changed();
        return true;
    }
}
