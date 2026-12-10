#include "MixTools.h"

#include <ms/model/GeneralMidi.h>
#include <ms/model/Routing.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace ms::assistant::mixtools
{
    namespace
    {
        using juce::var;

        var obj() { return var (new juce::DynamicObject()); }
        void put (var& o, const juce::Identifier& k, const var& v) { o.getDynamicObject()->setProperty (k, v); }
        juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
        bool isNumber (const var& v) { return v.isInt() || v.isInt64() || v.isDouble(); }
        float dbToGain (double db) { return static_cast<float> (std::pow (10.0, db / 20.0)); }
        double gainToDb (float g) { return 20.0 * std::log10 (std::max (1.0e-6, static_cast<double> (g))); }
        double r1 (double v) { return std::round (v * 10.0) / 10.0; }

        constexpr float maxFader = 1.25f;

        // ------------------------------------------------------------------ input
        struct In
        {
            const var& v;
            juce::String error;

            bool has (const char* k) const { return v.isObject() && v.hasProperty (k) && ! v[k].isVoid(); }

            std::optional<double> number (const char* k, double lo, double hi, bool required = false)
            {
                if (! has (k)) { if (required) fail (juce::String ("missing '") + k + "'"); return std::nullopt; }
                const auto& x = v[k];
                if (! isNumber (x) || ! std::isfinite (static_cast<double> (x)) || static_cast<double> (x) < lo || static_cast<double> (x) > hi)
                {
                    fail (juce::String ("'") + k + "' must be a number from " + juce::String (lo) + " to " + juce::String (hi));
                    return std::nullopt;
                }
                return static_cast<double> (x);
            }

            std::optional<juce::String> text (const char* k, const juce::StringArray& allowed, bool required = false)
            {
                if (! has (k)) { if (required) fail (juce::String ("missing '") + k + "'"); return std::nullopt; }
                const auto t = v[k].toString().trim().toLowerCase();
                if (! allowed.isEmpty() && ! allowed.contains (t))
                {
                    fail (juce::String ("'") + k + "' must be one of " + allowed.joinIntoString (", "));
                    return std::nullopt;
                }
                if (t.length() > 60) { fail (juce::String ("'") + k + "' is too long"); return std::nullopt; }
                return t;
            }

            std::optional<model::Id> id (const char* k, bool required = false)
            {
                if (! has (k)) { if (required) fail (juce::String ("missing '") + k + "'"); return std::nullopt; }
                const auto t = v[k].toString();
                if (! t.containsOnly ("0123456789")) { fail (juce::String ("'") + k + "' must be an id"); return std::nullopt; }
                return static_cast<model::Id> (t.getLargeIntValue());
            }

            void fail (const juce::String& e) { if (error.isEmpty()) error = e; }
            bool ok() const { return error.isEmpty(); }
        };

        juce::String channelName (const model::Project& p, int c)
        {
            if (c == 0) return "Master";
            const auto& n = p.mixer[static_cast<size_t> (c)].name;
            return n.empty() ? "channel " + juce::String (c) : utf8 (n);
        }

        /** The mixer channels a track's sound goes through first: its own channel for audio,
            the channels of the instruments its pattern clips play for MIDI. */
        std::vector<int> channelsOf (const model::Project& p, const model::Track& t)
        {
            std::set<int> out;
            for (const auto& c : t.clips)
            {
                if (c.kind == model::ClipKind::audio)
                    out.insert (t.mixerChannel);
                else if (const auto* pat = p.findPattern (c.patternId))
                {
                    for (const auto& [inst, notes] : pat->notes)
                        if (! notes.empty())
                            if (const auto* i = p.findInstrument (inst)) out.insert (i->mixerChannel);
                    for (const auto& [inst, lane] : pat->steps)
                        if (std::any_of (lane.begin(), lane.end(), [] (auto s) { return s > 0; }))
                            if (const auto* i = p.findInstrument (inst)) out.insert (i->mixerChannel);
                }
            }
            if (out.empty() && t.kind != model::TrackKind::folder)
                out.insert (t.mixerChannel);
            std::vector<int> v (out.begin(), out.end());
            v.erase (std::remove_if (v.begin(), v.end(), [&p] (int c) { return c < 0 || c >= static_cast<int> (p.mixer.size()); }), v.end());
            return v;
        }

        /** The one channel a goal applies to: `channel`, or the track's channel. */
        std::optional<int> targetChannel (const model::Project& p, In& in)
        {
            if (in.has ("channel"))
            {
                const auto c = in.number ("channel", 0, model::Project::maxMixerChannels - 1);
                if (! c) return std::nullopt;
                if (static_cast<int> (*c) >= static_cast<int> (p.mixer.size())) { in.fail ("that channel does not exist"); return std::nullopt; }
                return static_cast<int> (*c);
            }
            const auto tid = in.id ("track_id");
            if (! tid) { in.fail ("give 'track_id' or 'channel'"); return std::nullopt; }
            const auto* t = p.findTrack (*tid);
            if (t == nullptr) { in.fail ("no track with that id"); return std::nullopt; }
            const auto chans = channelsOf (p, *t);
            if (chans.empty()) { in.fail ("that track has no mixer channel"); return std::nullopt; }
            if (chans.size() > 1) { in.fail ("that track plays through several channels (" + juce::String (static_cast<int> (chans.size())) + "); give 'channel'"); return std::nullopt; }
            if (chans.front() == 0) { in.fail ("that track plays straight into the master; give it its own mixer channel first"); return std::nullopt; }
            return chans.front();
        }

        /** The first effect of `type` on the channel, added when missing. nullptr when full. */
        model::Effect* effectOn (model::Project& p, int channel, const char* type, bool& added)
        {
            added = false;
            for (auto& e : p.mixer[static_cast<size_t> (channel)].effects)
                if (e.type == type) return &e;
            if (static_cast<int> (p.mixer[static_cast<size_t> (channel)].effects.size()) >= model::MixerChannel::maxEffects)
                return nullptr;
            const auto id = p.addEffect (channel, type);
            added = true;
            return p.findEffect (id);
        }

        var describeEffect (const model::Effect& e)
        {
            auto o = obj();
            put (o, "effect_id", juce::String (static_cast<juce::int64> (e.id)));
            put (o, "type", utf8 (e.type));
            auto params = obj();
            for (const auto& [k, v] : e.params)
                put (params, juce::Identifier (utf8 (k)), r1 (v));
            put (o, "params", params);
            if (e.bypassed) put (o, "bypassed", true);
            return o;
        }

        ToolResult setParams (model::Project& p, int channel, const char* type, const std::map<std::string, float>& params,
                              juce::Array<var>& changed, juce::StringArray& words)
        {
            bool added = false;
            auto* e = effectOn (p, channel, type, added);
            if (e == nullptr)
                return ToolResult::failure (channelName (p, channel) + " already has " + juce::String (model::MixerChannel::maxEffects) + " effects; remove one first");
            for (const auto& [k, v] : params) e->params[k] = v;
            e->bypassed = false;
            changed.add (describeEffect (*e));
            words.add ((added ? "added " : "set ") + juce::String (type));
            return ToolResult::success ({}, {});
        }

        // ------------------------------------------------------------------ goals
        ToolResult applyPreset (model::Project& p, In& in)
        {
            const juce::StringArray presets { "vocal_clarity", "warm_vocal", "punchy_drums", "tight_bass", "bright_keys", "clean_guitar", "smooth_pad" };
            const auto preset = in.text ("preset", presets, true);
            const auto ch = targetChannel (p, in);
            if (! in.ok() || ! preset || ! ch) return ToolResult::failure (in.error);

            using M = std::map<std::string, float>;
            M eq, comp;
            if (*preset == "vocal_clarity")      { eq = { { "lowCut", 100 }, { "midFreq", 300 }, { "midGain", -3 }, { "midQ", 1.2f }, { "highGain", 3 } };
                                                   comp = { { "threshold", -20 }, { "ratio", 3 }, { "attack", 10 }, { "release", 120 }, { "makeup", 3 } }; }
            else if (*preset == "warm_vocal")    { eq = { { "lowCut", 80 }, { "lowGain", 1.5f }, { "midFreq", 3000 }, { "midGain", -1.5f }, { "highGain", -1 } };
                                                   comp = { { "threshold", -18 }, { "ratio", 2.5f }, { "attack", 20 }, { "release", 160 }, { "makeup", 2 } }; }
            else if (*preset == "punchy_drums")  { eq = { { "lowCut", 30 }, { "lowGain", 2 }, { "midFreq", 400 }, { "midGain", -3 }, { "highGain", 2 } };
                                                   comp = { { "threshold", -16 }, { "ratio", 4 }, { "attack", 25 }, { "release", 80 }, { "makeup", 3 } }; }
            else if (*preset == "tight_bass")    { eq = { { "lowCut", 35 }, { "lowGain", 1 }, { "midFreq", 250 }, { "midGain", -2 }, { "highCut", 6000 } };
                                                   comp = { { "threshold", -20 }, { "ratio", 5 }, { "attack", 8 }, { "release", 100 }, { "makeup", 4 } }; }
            else if (*preset == "bright_keys")   { eq = { { "lowCut", 120 }, { "midFreq", 500 }, { "midGain", -2 }, { "highGain", 2.5f } }; }
            else if (*preset == "clean_guitar")  { eq = { { "lowCut", 90 }, { "midFreq", 800 }, { "midGain", -2 }, { "highGain", 1.5f }, { "highCut", 12000 } };
                                                   comp = { { "threshold", -18 }, { "ratio", 2.5f }, { "attack", 15 }, { "release", 150 }, { "makeup", 2 } }; }
            else                                 { eq = { { "lowCut", 150 }, { "midFreq", 2500 }, { "midGain", -2 }, { "highGain", -2 }, { "highCut", 14000 } }; }

            juce::Array<var> changed;
            juce::StringArray words;
            if (auto r = setParams (p, *ch, "eq", eq, changed, words); ! r.ok) return r;
            if (! comp.empty())
                if (auto r = setParams (p, *ch, "compressor", comp, changed, words); ! r.ok) return r;
            p.changed();
            auto o = obj();
            put (o, "channel", *ch);
            put (o, "effects", changed);
            return ToolResult::success (o, channelName (p, *ch) + ": " + preset->replace ("_", " ") + " (" + words.joinIntoString (", ") + ")");
        }

        ToolResult setDynamics (model::Project& p, In& in)
        {
            const auto goal = in.text ("goal", { "tighter", "gentler", "natural" }, true);
            const auto amount = in.number ("amount", 0.0, 1.0).value_or (0.5);
            const auto ch = targetChannel (p, in);
            if (! in.ok() || ! goal || ! ch) return ToolResult::failure (in.error);

            const auto a = static_cast<float> (amount);
            juce::Array<var> changed;
            juce::StringArray words;
            if (*goal == "natural")
            {
                for (auto& e : p.mixer[static_cast<size_t> (*ch)].effects)
                    if (e.type == "compressor") { e.bypassed = true; changed.add (describeEffect (e)); }
                if (changed.isEmpty()) return ToolResult::failure ("there is no compressor on " + channelName (p, *ch) + " to relax");
                p.changed();
                auto o = obj();
                put (o, "effects", changed);
                return ToolResult::success (o, channelName (p, *ch) + ": compression bypassed (natural dynamics)");
            }
            const std::map<std::string, float> params = *goal == "tighter"
                ? std::map<std::string, float> { { "ratio", 2.0f + 6.0f * a }, { "threshold", -10.0f - 20.0f * a }, { "attack", 15.0f - 12.0f * a },
                                                 { "release", 120.0f - 60.0f * a }, { "knee", 4.0f }, { "makeup", 2.0f + 6.0f * a }, { "mix", 1.0f } }
                : std::map<std::string, float> { { "ratio", 1.5f + 1.0f * a }, { "threshold", -8.0f - 10.0f * a }, { "attack", 30.0f },
                                                 { "release", 200.0f }, { "knee", 10.0f }, { "makeup", 1.0f + 2.0f * a }, { "mix", 1.0f } };
            if (auto r = setParams (p, *ch, "compressor", params, changed, words); ! r.ok) return r;
            p.changed();
            auto o = obj();
            put (o, "effects", changed);
            return ToolResult::success (o, channelName (p, *ch) + ": " + *goal + " dynamics (" + words.joinIntoString (", ") + ", ratio "
                                               + juce::String (params.at ("ratio"), 1) + ":1)");
        }

        ToolResult setReverbSpace (model::Project& p, In& in)
        {
            const auto character = in.text ("character", { "room", "roomy", "hall", "plate", "ambient" }, true);
            const auto amount = in.number ("amount", 0.0, 1.0, true);
            const auto ch = targetChannel (p, in);
            if (! in.ok() || ! character || ! amount || ! ch) return ToolResult::failure (in.error);

            struct Shape { float size, damping, predelay, lowCut, width; const char* name; };
            const std::map<juce::String, Shape> shapes {
                { "room",    { 0.35f, 0.6f, 5.0f, 200.0f, 0.8f, "Room" } },
                { "roomy",   { 0.5f, 0.5f, 12.0f, 180.0f, 1.0f, "Room" } },
                { "hall",    { 0.85f, 0.4f, 30.0f, 150.0f, 1.0f, "Hall" } },
                { "plate",   { 0.6f, 0.2f, 10.0f, 250.0f, 1.0f, "Plate" } },
                { "ambient", { 0.95f, 0.3f, 40.0f, 200.0f, 1.0f, "Ambient" } } };
            const auto& shape = shapes.at (*character);
            const auto busName = juce::String (shape.name) + " reverb bus";   // addEffectsBus appends " bus"

            int bus = -1;
            for (size_t c = 1; c < p.mixer.size(); ++c)
                if (utf8 (p.mixer[c].name).equalsIgnoreCase (busName)) bus = static_cast<int> (c);
            const bool created = bus < 0;
            if (created)
            {
                bus = model::routing::addEffectsBus (p, "reverb", (juce::String (shape.name) + " reverb").toStdString());
                if (bus < 0) return ToolResult::failure ("the mixer is full (" + juce::String (model::Project::maxMixerChannels - 1) + " channels plus the master)");
            }
            if (bus == *ch) return ToolResult::failure ("that is the reverb bus itself");
            for (auto& e : p.mixer[static_cast<size_t> (bus)].effects)
                if (e.type == "reverb")
                {
                    e.params["size"] = shape.size;
                    e.params["damping"] = shape.damping;
                    e.params["predelay"] = shape.predelay;
                    e.params["lowCut"] = shape.lowCut;
                    e.params["width"] = shape.width;
                    e.params["mix"] = 1.0f;   // a send bus is fully wet
                }

            const auto level = std::clamp (static_cast<float> (*amount), 0.0f, 1.0f);
            auto& sends = p.mixer[static_cast<size_t> (*ch)].sends;
            auto it = std::find_if (sends.begin(), sends.end(), [bus] (const model::Send& s) { return s.target == bus; });
            if (it != sends.end())
                it->level = level;
            else if (! model::routing::addSend (p, *ch, bus, level))
                return ToolResult::failure ("could not add a send from " + channelName (p, *ch) + " (four sends already, or it would loop)");
            p.changed();

            auto o = obj();
            put (o, "bus_channel", bus);
            put (o, "send_level_db", r1 (gainToDb (level)));
            put (o, "reverb_size", shape.size);
            return ToolResult::success (o, channelName (p, *ch) + ": " + *character + " reverb at " + juce::String (*amount, 2) + " (send "
                                               + juce::String (r1 (gainToDb (level))) + " dB to " + busName + (created ? ", new bus" : "") + ")");
        }

        ToolResult setBusGlue (model::Project& p, In& in)
        {
            const auto amount = in.number ("amount", 0.0, 1.0, true);
            const auto ch = in.number ("channel", 0, model::Project::maxMixerChannels - 1, true);
            if (! in.ok() || ! amount || ! ch) return ToolResult::failure (in.error);
            const auto c = static_cast<int> (*ch);
            if (c >= static_cast<int> (p.mixer.size())) return ToolResult::failure ("that channel does not exist");
            const auto a = static_cast<float> (*amount);
            juce::Array<var> changed;
            juce::StringArray words;
            const std::map<std::string, float> params { { "ratio", 1.5f + 2.5f * a }, { "threshold", -6.0f - 14.0f * a }, { "attack", 30.0f },
                                                        { "release", 200.0f }, { "knee", 6.0f }, { "makeup", 1.0f + 3.0f * a }, { "mix", 1.0f } };
            if (auto r = setParams (p, c, "compressor", params, changed, words); ! r.ok) return r;
            p.changed();
            auto o = obj();
            put (o, "effects", changed);
            juce::String note;
            if (c > 0 && model::routing::usersOf (p, c) == 0
                && std::none_of (p.mixer.begin(), p.mixer.end(), [c] (const model::MixerChannel& m) { return m.output == c; }))
                note = " (nothing is routed into this channel yet)";
            return ToolResult::success (o, channelName (p, c) + ": bus glue at " + juce::String (*amount, 2) + ", ratio "
                                               + juce::String (params.at ("ratio"), 1) + ":1" + note);
        }

        ToolResult setMasterProfile (model::Project& p, In& in)
        {
            const auto profile = in.text ("profile", { "streaming_balanced", "loud", "dynamic", "broadcast", "off" }, true);
            if (! in.ok() || ! profile) return ToolResult::failure (in.error);
            juce::Array<var> changed;
            juce::StringArray words;
            if (*profile == "off")
            {
                for (auto& e : p.mixer[0].effects)
                    if (e.type == "compressor" || e.type == "limiter") { e.bypassed = true; changed.add (describeEffect (e)); }
                p.changed();
                auto o = obj();
                put (o, "effects", changed);
                return ToolResult::success (o, "Master: profile off (compressor and limiter bypassed)");
            }
            struct Profile { float lufs, ceiling, ratio, threshold, gain; };
            const std::map<juce::String, Profile> profiles {
                { "streaming_balanced", { -14.0f, -1.0f, 2.0f, -14.0f, 2.0f } },
                { "loud",               { -9.0f, -0.5f, 3.0f, -12.0f, 6.0f } },
                { "dynamic",            { -18.0f, -1.0f, 1.5f, -10.0f, 0.0f } },
                { "broadcast",          { -23.0f, -1.0f, 2.0f, -18.0f, 0.0f } } };
            const auto& pr = profiles.at (*profile);
            if (auto r = setParams (p, 0, "eq", { { "lowCut", 25.0f } }, changed, words); ! r.ok) return r;
            if (auto r = setParams (p, 0, "compressor", { { "ratio", pr.ratio }, { "threshold", pr.threshold }, { "attack", 30.0f },
                                                          { "release", 150.0f }, { "knee", 6.0f }, { "mix", 1.0f } }, changed, words); ! r.ok) return r;
            if (auto r = setParams (p, 0, "limiter", { { "ceiling", pr.ceiling }, { "gain", pr.gain }, { "release", 60.0f } }, changed, words); ! r.ok) return r;
            // The limiter belongs last in the chain.
            auto& fx = p.mixer[0].effects;
            std::stable_partition (fx.begin(), fx.end(), [] (const model::Effect& e) { return e.type != "limiter"; });
            p.changed();
            auto o = obj();
            put (o, "effects", changed);
            put (o, "target_lufs", pr.lufs);
            put (o, "ceiling_dbtp", pr.ceiling);
            put (o, "note", "Export with loudness normalising to land exactly on the target; analyze_levels shows where the mix sits now.");
            return ToolResult::success (o, "Master: " + profile->replace ("_", " ") + " profile (" + juce::String (pr.lufs, 0) + " LUFS target, ceiling "
                                               + juce::String (pr.ceiling, 1) + " dBTP)");
        }

        ToolResult adjustTrackLevel (model::Project& p, In& in)
        {
            const auto tid = in.id ("track_id", true);
            const auto change = in.number ("change_db", -60.0, 24.0, true);
            if (! in.ok()) return ToolResult::failure (in.error);
            const auto* t = p.findTrack (*tid);
            if (t == nullptr) return ToolResult::failure ("no track with that id");

            juce::StringArray moved;
            bool limited = false;
            const auto apply = [&] (float& gain, const juce::String& what)
            {
                const auto wanted = gain * dbToGain (*change);
                gain = std::clamp (wanted, 0.0f, maxFader);
                limited = limited || std::abs (gain - wanted) > 1.0e-4f;
                moved.add (what + " to " + juce::String (r1 (gainToDb (gain))) + " dB");
            };
            if (t->kind == model::TrackKind::audio || t->kind == model::TrackKind::bus)
            {
                if (t->mixerChannel <= 0) return ToolResult::failure ("this track plays straight into the master; give it its own channel first");
                apply (p.mixer[static_cast<size_t> (t->mixerChannel)].volume, channelName (p, t->mixerChannel));
            }
            else
            {
                std::set<model::Id> instruments;
                for (const auto& c : t->clips)
                    if (const auto* pat = p.findPattern (c.patternId); pat != nullptr && c.kind == model::ClipKind::pattern)
                    {
                        for (const auto& [inst, notes] : pat->notes) if (! notes.empty()) instruments.insert (inst);
                        for (const auto& [inst, lane] : pat->steps) instruments.insert (inst);
                    }
                if (instruments.empty()) return ToolResult::failure ("this track has nothing playing on it yet");
                for (const auto id : instruments)
                    if (auto* inst = p.findInstrument (id))
                        apply (inst->volume, "'" + utf8 (inst->name) + "'");
            }
            p.changed();
            auto o = obj();
            put (o, "change_db", *change);
            if (limited) put (o, "note", "a fader reached its limit (+1.9 dB or silence), so the change is smaller than asked");
            return ToolResult::success (o, "'" + utf8 (t->name) + "' " + (*change >= 0 ? "+" : "") + juce::String (r1 (*change)) + " dB: "
                                               + moved.joinIntoString (", "));
        }

        // ------------------------------------------------------------------ roles
        struct RolePlan
        {
            std::map<juce::String, std::vector<int>> channels;   // role -> channels to route
            std::map<juce::String, juce::StringArray> tracks;    // role -> track names
            juce::StringArray skipped;                            // with reasons
        };

        RolePlan planRoles (const model::Project& p)
        {
            RolePlan plan;
            std::map<int, juce::String> owner;   // channel -> role already planned
            for (const auto& t : p.tracks)
            {
                if (t.kind == model::TrackKind::folder || t.kind == model::TrackKind::bus)
                    continue;
                const auto role = roleOf (p, t);
                const auto name = utf8 (t.name);
                if (role.isEmpty()) { plan.skipped.add (name + ": role unclear from its name"); continue; }
                const auto chans = channelsOf (p, t);
                if (chans.empty()) { plan.skipped.add (name + ": no mixer channel"); continue; }
                bool ok = true;
                for (const auto c : chans)
                {
                    if (c == 0) { plan.skipped.add (name + ": plays straight into the master (give it its own channel)"); ok = false; break; }
                    if (auto it = owner.find (c); it != owner.end() && it->second != role)
                    {
                        plan.skipped.add (name + ": shares " + channelName (p, c) + " with a " + it->second + " track");
                        ok = false;
                        break;
                    }
                }
                if (! ok) continue;
                for (const auto c : chans)
                {
                    owner[c] = role;
                    auto& list = plan.channels[role];
                    if (std::find (list.begin(), list.end(), c) == list.end()) list.push_back (c);
                }
                plan.tracks[role].add (name);
            }
            return plan;
        }

        int findBus (const model::Project& p, const juce::String& name)
        {
            for (size_t c = 1; c < p.mixer.size(); ++c)
                if (utf8 (p.mixer[c].name).equalsIgnoreCase (name)) return static_cast<int> (c);
            return -1;
        }

        var describePlan (const model::Project& p, const RolePlan& plan, bool forPreview)
        {
            auto o = obj();
            juce::Array<var> roles;
            for (const auto& [role, chans] : plan.channels)
            {
                auto r = obj();
                const auto bus = role + " bus";
                put (r, "role", role);
                put (r, "bus", bus);
                put (r, forPreview ? "bus_exists" : "bus_channel", forPreview ? var (findBus (p, bus) > 0) : var (findBus (p, bus)));
                juce::Array<var> names;
                for (const auto c : chans) names.add (channelName (p, c));
                put (r, "channels", names);
                put (r, "tracks", plan.tracks.at (role).joinIntoString (", "));
                roles.add (r);
            }
            put (o, "roles", roles);
            if (! plan.skipped.isEmpty()) put (o, "left_alone", plan.skipped.joinIntoString ("; "));
            return o;
        }

        ToolResult suggestRoles (model::Project& p, In&)
        {
            auto o = obj();
            juce::Array<var> list;
            for (const auto& t : p.tracks)
            {
                if (t.kind == model::TrackKind::folder || t.kind == model::TrackKind::bus) continue;
                auto r = obj();
                put (r, "track_id", juce::String (static_cast<juce::int64> (t.id)));
                put (r, "track", utf8 (t.name));
                const auto role = roleOf (p, t);
                put (r, "role", role.isEmpty() ? var ("unclear") : var (role));
                list.add (r);
            }
            put (o, "tracks", list);
            put (o, "plan", describePlan (p, planRoles (p), true));
            return ToolResult::success (o, {});
        }

        ToolResult createRoleBuses (model::Project& p, In& in)
        {
            juce::StringArray only;
            if (in.has ("roles"))
            {
                const auto* arr = in.v["roles"].getArray();
                if (arr == nullptr) return ToolResult::failure ("'roles' must be a list such as [\"Drums\", \"Vocals\"]");
                for (const auto& r : *arr) only.add (r.toString().trim());
            }
            const auto plan = planRoles (p);
            if (plan.channels.empty()) return ToolResult::failure ("no track has a clear role; name tracks like Kick, Bass, Lead Vocal, Guitar, Keys");

            juce::StringArray done;
            for (const auto& [role, chans] : plan.channels)
            {
                if (! only.isEmpty() && ! only.contains (role, true)) continue;
                const auto busName = role + " bus";
                auto bus = findBus (p, busName);
                if (bus < 0)
                {
                    bus = model::routing::addBus (p, busName.toStdString());
                    if (bus < 0) return ToolResult::failure ("the mixer is full (" + juce::String (model::Project::maxMixerChannels - 1) + " channels plus the master)" + "; " + done.joinIntoString ("; "));
                }
                int routed = 0;
                for (const auto c : chans)
                    if (c != bus && (p.mixer[static_cast<size_t> (c)].output == bus || model::routing::setOutput (p, c, bus)))
                        ++routed;
                done.add (busName + " <- " + juce::String (routed) + (routed == 1 ? " channel" : " channels"));
            }
            if (done.isEmpty()) return ToolResult::failure ("none of those roles has tracks");
            p.changed();
            auto o = describePlan (p, plan, false);
            return ToolResult::success (o, "Role buses: " + done.joinIntoString ("; "));
        }

        // ------------------------------------------------------------------ stages
        int countMixDifferences (const model::Project& a, const model::Project& b)
        {
            int n = static_cast<int> (std::max (a.mixer.size(), b.mixer.size()) - std::min (a.mixer.size(), b.mixer.size()));
            for (size_t c = 0; c < std::min (a.mixer.size(), b.mixer.size()); ++c)
            {
                const auto& x = a.mixer[c];
                const auto& y = b.mixer[c];
                if (std::abs (x.volume - y.volume) > 1.0e-4f || std::abs (x.pan - y.pan) > 1.0e-4f || x.output != y.output || x.muted != y.muted
                    || x.mono != y.mono || x.sends.size() != y.sends.size() || x.effects.size() != y.effects.size() || x.name != y.name)
                    ++n;
                else
                    for (size_t e = 0; e < x.effects.size(); ++e)
                        if (x.effects[e].params != y.effects[e].params || x.effects[e].bypassed != y.effects[e].bypassed) { ++n; break; }
            }
            for (const auto& i : a.instruments)
                if (const auto* j = b.findInstrument (i.id); j != nullptr && (std::abs (i.volume - j->volume) > 1.0e-4f || i.mixerChannel != j->mixerChannel))
                    ++n;
            return n;
        }

        ToolResult mixStage (model::Project& p, In& in, StudioHost* host)
        {
            if (host == nullptr) return ToolResult::failure ("this tool needs the running app");
            const auto action = in.text ("action", { "start", "commit", "revert", "list" }, true);
            if (! in.ok() || ! action) return ToolResult::failure (in.error);
            auto& stages = host->mixStages();

            const auto listing = [&stages]
            {
                juce::Array<var> list;
                for (size_t i = 0; i < stages.size(); ++i)
                {
                    auto s = obj();
                    put (s, "stage", static_cast<int> (i + 1));
                    put (s, "label", stages[i].label);
                    put (s, "state", stages[i].committed ? "committed" : "open");
                    if (stages[i].summary.isNotEmpty()) put (s, "changes", stages[i].summary);
                    list.add (s);
                }
                auto o = obj();
                put (o, "stages", list);
                return o;
            };

            if (*action == "list")
                return ToolResult::success (listing(), {});

            if (*action == "start")
            {
                auto label = in.has ("label") ? in.v["label"].toString().trim().substring (0, 60) : juce::String();
                if (label.isEmpty()) label = "Stage " + juce::String (static_cast<int> (stages.size()) + 1);
                if (! stages.empty() && ! stages.back().committed)
                {
                    const auto n = countMixDifferences (p, stages.back().before);
                    stages.back().committed = true;
                    stages.back().summary = juce::String (n) + (n == 1 ? " mix change" : " mix changes");
                }
                MixStage s;
                s.label = label;
                s.startedAt = juce::Time::currentTimeMillis();
                s.before = p;
                s.before.clearListeners();
                stages.push_back (std::move (s));
                if (stages.size() > 20) stages.erase (stages.begin());
                return ToolResult::success (listing(), {});
            }

            if (stages.empty()) return ToolResult::failure ("no mix stage yet; start one before making changes");

            if (*action == "commit")
            {
                auto& s = stages.back();
                if (s.committed) return ToolResult::failure ("the last stage is already committed; start a new one");
                const auto n = countMixDifferences (p, s.before);
                s.committed = true;
                s.summary = juce::String (n) + (n == 1 ? " mix change" : " mix changes");
                return ToolResult::success (listing(), {});
            }

            // revert: put the mix back to where the last stage started, and forget that stage.
            const auto s = std::move (stages.back());
            stages.pop_back();
            const auto n = countMixDifferences (p, s.before);
            restoreMix (p, s.before);
            p.changed();
            auto o = listing();
            put (o, "reverted", s.label);
            put (o, "mix_changes_undone", n);
            return ToolResult::success (o, "Reverted mix stage '" + s.label + "' (" + juce::String (n) + (n == 1 ? " change)" : " changes)"));
        }

        // ------------------------------------------------------------------ registry
        var prop (const char* type, const char* text)
        {
            auto o = obj();
            put (o, "type", type);
            put (o, "description", text);
            return o;
        }

        var choice (const juce::StringArray& values, const char* text)
        {
            auto o = prop ("string", text);
            juce::Array<var> e;
            for (const auto& v : values) e.add (v);
            put (o, "enum", e);
            return o;
        }

        var schema (std::initializer_list<std::pair<const char*, var>> props, std::initializer_list<const char*> required = {})
        {
            auto o = obj();
            put (o, "type", "object");
            auto ps = obj();
            for (const auto& [k, v] : props) put (ps, k, v);
            put (o, "properties", ps);
            juce::Array<var> r;   // always present, like the other tools' schemas
            for (const auto* k : required) r.add (k);
            put (o, "required", r);
            return o;
        }

        using Handler = ToolResult (*) (model::Project&, In&, StudioHost*);
        struct Entry { ToolSpec spec; Handler handler; };

        const std::vector<Entry>& entries()
        {
            static const std::vector<Entry> list = [] {
                const auto track = prop ("integer", "Track id: the goal applies to the channel it plays through.");
                const auto channel = prop ("integer", "Mixer channel instead of a track (0 = master).");
                auto rolesProp = prop ("array", "Only these roles (Drums, Bass, Vocals, Guitars, Keys, FX). Default all.");
                put (rolesProp, "items", prop ("string", "A role."));
                ToolSpec stage { "mix_stage", "Mix stages, so a set of mix changes can be taken back as one: 'start' (with a label) before a set of changes, "
                                              "'commit' after it, 'revert' to put the mix back to where the last stage started (notes and clips stay), 'list'.",
                                 schema ({ { "action", choice ({ "start", "commit", "revert", "list" }, "What to do.") },
                                           { "label", prop ("string", "For start: a short name, e.g. 'Role buses'.") } }, { "action" }) };
                stage.needsHost = true;
                ToolSpec suggest { "suggest_roles", "Read-only: the role of each track (Drums, Bass, Vocals, Guitars, Keys, FX) from its name and sound, "
                                                    "and the role buses create_role_buses would make and which channels it would route. Changes nothing.",
                                   schema ({}), false };
                return std::vector<Entry> {
                    { { "apply_mix_preset", "Shape a track or channel for a goal with its EQ and compressor inserts (added if missing, else adjusted): "
                                            "vocal_clarity, warm_vocal, punchy_drums, tight_bass, bright_keys, clean_guitar, smooth_pad.",
                        schema ({ { "track_id", track }, { "channel", channel },
                                  { "preset", choice ({ "vocal_clarity", "warm_vocal", "punchy_drums", "tight_bass", "bright_keys", "clean_guitar", "smooth_pad" }, "The goal.") } },
                                { "preset" }) }, [] (model::Project& p, In& in, StudioHost*) { return applyPreset (p, in); } },
                    { { "set_dynamics", "Tighter (more, faster compression), gentler (light, slow) or natural (compression bypassed) dynamics on a track or channel.",
                        schema ({ { "track_id", track }, { "channel", channel },
                                  { "goal", choice ({ "tighter", "gentler", "natural" }, "Direction.") },
                                  { "amount", prop ("number", "0..1, how far. Default 0.5.") } }, { "goal" }) },
                      [] (model::Project& p, In& in, StudioHost*) { return setDynamics (p, in); } },
                    { { "set_reverb_space", "Put a track or channel in a reverb space: a send (level = amount, 1 = unity) to a shared reverb bus of that character, made if missing.",
                        schema ({ { "track_id", track }, { "channel", channel },
                                  { "character", choice ({ "room", "roomy", "hall", "plate", "ambient" }, "The space.") },
                                  { "amount", prop ("number", "0..1 send level; 0.25 is a light touch.") } }, { "character", "amount" }) },
                      [] (model::Project& p, In& in, StudioHost*) { return setReverbSpace (p, in); } },
                    { { "set_bus_glue", "Glue a bus (or any channel) with gentle compression: amount 0..1 sets ratio 1.5..4 and threshold -6..-20 dB, slow attack.",
                        schema ({ { "channel", prop ("integer", "The bus channel.") },
                                  { "amount", prop ("number", "0..1; 0.25 is gentle.") } }, { "channel", "amount" }) },
                      [] (model::Project& p, In& in, StudioHost*) { return setBusGlue (p, in); } },
                    { { "set_master_profile", "Set up the master chain (low cut EQ, compressor, limiter last) for a delivery profile: streaming_balanced (-14 LUFS, -1 dBTP), "
                                              "loud (-9), dynamic (-18), broadcast (-23), or off (bypass compressor and limiter).",
                        schema ({ { "profile", choice ({ "streaming_balanced", "loud", "dynamic", "broadcast", "off" }, "The profile.") } }, { "profile" }) },
                      [] (model::Project& p, In& in, StudioHost*) { return setMasterProfile (p, in); } },
                    { { "adjust_track_level", "Raise or lower a track by some dB: its channel fader for audio, its instruments' levels for MIDI.",
                        schema ({ { "track_id", prop ("integer", "Track id.") },
                                  { "change_db", prop ("number", "-60..+24 dB; faders stop at +1.9 dB.") } }, { "track_id", "change_db" }) },
                      [] (model::Project& p, In& in, StudioHost*) { return adjustTrackLevel (p, in); } },
                    { suggest, [] (model::Project& p, In& in, StudioHost*) { return suggestRoles (p, in); } },
                    { { "create_role_buses", "Make a bus per role (Drums bus, Bass bus, Vocals bus...) and route each track's channel to its role's bus by its name and sound. "
                                             "Tracks with an unclear role, or sharing a channel with another role, are left alone and listed.",
                        schema ({ { "roles", rolesProp } }) }, [] (model::Project& p, In& in, StudioHost*) { return createRoleBuses (p, in); } },
                    { stage, [] (model::Project& p, In& in, StudioHost* h) { return mixStage (p, in, h); } },
                };
            }();
            return list;
        }
    }

    juce::String roleOf (const model::Project& p, const model::Track& t)
    {
        juce::StringArray words;
        const auto addWords = [&words] (const std::string& text)
        {
            juce::StringArray w;
            w.addTokens (utf8 (text).toLowerCase(), " -_.()[]/0123456789", "");
            for (const auto& s : w) if (s.isNotEmpty()) words.add (s);
            words.add (utf8 (text).toLowerCase());   // whole name, for multi-word keys
        };
        addWords (t.name);

        bool drumSounds = false;
        for (const auto& c : t.clips)
            if (const auto* pat = p.findPattern (c.patternId); pat != nullptr && c.kind == model::ClipKind::pattern)
            {
                std::set<model::Id> used;
                for (const auto& [i, n] : pat->notes) if (! n.empty()) used.insert (i);
                for (const auto& [i, l] : pat->steps) used.insert (i);
                for (const auto id : used)
                    if (const auto* inst = p.findInstrument (id))
                    {
                        addWords (inst->name);
                        drumSounds = drumSounds || inst->bank == model::gm::drumBank || model::isDrum (inst->kind);
                    }
            }

        const auto any = [&words] (std::initializer_list<const char*> keys, bool prefix)
        {
            for (const auto& w : words)
                for (const auto* k : keys)
                    if (prefix ? w.startsWith (k) : w == k) return true;
            return false;
        };
        // Order matters: "bass drum" is drums, "vocal bass" is still vocals.
        if (any ({ "vocal", "vox", "voice", "choir", "harmon", "adlib", "singer", "lead vocal", "backing" }, true) || any ({ "bv", "bvs", "lv" }, false))
            return "Vocals";
        if (drumSounds || any ({ "kick", "snare", "hihat", "hi-hat", "drum", "tom", "cymbal", "crash", "ride", "overhead", "perc", "clap",
                                 "shaker", "tamb", "rim", "cowbell", "conga", "bongo", "breakbeat" }, true)
            || any ({ "bd", "sn", "hh", "hat", "hats", "oh", "kit" }, false))
            return "Drums";
        if (any ({ "bass", "808" }, true) || any ({ "sub" }, false))
            return "Bass";
        if (any ({ "guitar", "gtr", "acoustic", "strat", "tele", "ukulele", "banjo", "mandolin" }, true))
            return "Guitars";
        if (any ({ "key", "piano", "rhodes", "organ", "synth", "pad", "epiano", "wurli", "clav", "string", "harp", "bell", "lead", "pluck", "arp" }, true))
            return "Keys";
        if (any ({ "fx", "sfx", "riser", "impact", "sweep", "noise", "whoosh", "drone" }, true))
            return "FX";
        return {};
    }

    void restoreMix (model::Project& p, const model::Project& before)
    {
        p.mixer = before.mixer;
        const auto channels = static_cast<int> (p.mixer.size());
        const auto valid = [channels] (int c) { return c >= 0 && c < channels; };

        for (auto& t : p.tracks)
            if (const auto* old = before.findTrack (t.id))
                t.mixerChannel = old->mixerChannel;
        // Bus tracks for channels that no longer exist go; other tracks fall back to channel 1.
        p.tracks.erase (std::remove_if (p.tracks.begin(), p.tracks.end(), [&] (const model::Track& t)
                                        { return t.kind == model::TrackKind::bus && ! valid (t.mixerChannel); }),
                        p.tracks.end());
        for (auto& t : p.tracks)
            if (! valid (t.mixerChannel)) t.mixerChannel = std::min (1, channels - 1);

        for (auto& i : p.instruments)
        {
            if (const auto* old = before.findInstrument (i.id))
            {
                i.mixerChannel = old->mixerChannel;
                i.volume = old->volume;
                i.pan = old->pan;
            }
            if (! valid (i.mixerChannel)) i.mixerChannel = std::min (1, channels - 1);
        }
        for (auto& pad : p.looper.pads)
            if (! valid (pad.mixerChannel)) pad.mixerChannel = 0;
        p.automation.erase (std::remove_if (p.automation.begin(), p.automation.end(), [&] (const model::AutomationLane& l)
                                            { return ! valid (l.channel) || (l.effectId != model::invalidId && p.findEffect (l.effectId) == nullptr); }),
                            p.automation.end());
    }

    const std::vector<ToolSpec>& specs()
    {
        static const std::vector<ToolSpec> list = [] {
            std::vector<ToolSpec> s;
            for (const auto& e : entries()) s.push_back (e.spec);
            return s;
        }();
        return list;
    }

    std::optional<ToolResult> run (model::Project& p, const juce::String& name, const juce::var& input, StudioHost* host)
    {
        for (const auto& e : entries())
        {
            if (e.spec.name != name)
                continue;
            if (! input.isVoid() && ! input.isObject())
                return ToolResult::failure ("input must be a JSON object");
            const var empty (new juce::DynamicObject());
            In in { input.isVoid() ? empty : input, {} };
            try
            {
                return e.handler (p, in, host);
            }
            catch (const std::exception& ex)
            {
                return ToolResult::failure (juce::String ("internal error: ") + ex.what());
            }
        }
        return std::nullopt;
    }
}
